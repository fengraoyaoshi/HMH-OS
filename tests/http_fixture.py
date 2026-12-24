"""Serve only known media fixtures on loopback while the real helper runs.

Pass a fixture directory made by scripts/test-streams.sh for extra range and
sliding-window playlist coverage. The basic test uses just the bundled media.
"""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import urlsplit
from contextlib import contextmanager
from threading import Thread
import os
import gzip
import mimetypes
import re
import subprocess
import sys

base = Path("assets/wave")
extras = Path(sys.argv[1]) if len(sys.argv) == 2 else None
requests = []
visits = []
reloaded = 0

class Origin(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *args):
        pass

    def do_GET(self):
        global reloaded
        visits.append(self.path)
        path = urlsplit(self.path).path
        if path in ("/again", "/blocked", "/jump", "/jump.mp4", "/other.js"):
            target = {
                "/again": "/again", "/blocked": "file:///data/test",
                "/jump": "studio.html", "/jump.mp4": "ripple.mp4",
                "/other.js": f"http://localhost:{self.server.server_port}/studio.js"
            }[path]
            self.send_response(302)
            self.send_header("Location", target)
            self.send_header("Content-Length", 0)
            self.end_headers()
            return
        name = path.lstrip("/")
        mime = mimetypes.guess_type(name)[0] or "application/octet-stream"
        encoding = None
        if path == "/interactive":
            data = b"""<!doctype html><title>Starting</title>
                <style>main{max-width:620px;margin:0 auto}header{display:flex;
                justify-content:space-between;align-items:center}
                section{display:grid;grid-template-columns:2fr 1fr;gap:12px}
                #a{background:#d6edff;padding:10px}#b{background:#d0f4ea;padding:10px}</style>
                <main><header><b>Wave</b><i>Local integration check</i></header>
                <section><div id=a>Waiting</div><div id=b>Pending</div></section>
                <form action='/echo'><input name='q' type=search><button>Send</button></form>
                <video controls><source src='/missing.mp4'><source src='ripple.mp4'>
                <track kind='captions' src='stereo.vtt' default></video>
                </main><script src='/other.js'></script><script>
                const blocked = async url => {
                  try {await fetch(url);return false;} catch(e){return true;}
                };
                async function test() {
                  const [r,local,redirect,large] = await Promise.all([
                    fetch('info.json'), blocked('file:///data/a.txt'),
                    blocked('/other.js'), blocked('/long')
                  ]);
                  const data=await r.clone().json();
                  const more=await fetch('/no-such-json');
                  const bad=await blocked('http://localhost:1/invalid');
                  if (!r.ok || (await r.json()).label!=='Browser' || !local ||
                       !redirect || !large || !bad || more.status!==404 || more.ok ||
                       !r.bodyUsed || !r.url.endsWith('info.json')) {document.title='Failed';return;}
                  document.querySelector('#a').textContent=data.label;
                  setTimeout(()=>{document.querySelector('#b').textContent='Ready';
                    document.title='Passed';},40);
                }
                test();
                </script>"""
            mime = "text/html"
        elif path == "/info.json":
            data = gzip.compress(b'{"label":"Browser"}')
            encoding = "gzip"
            mime = "application/json"
        elif path == "/echo":
            data = b"<title>Received</title><p>Query received</p>"
            mime = "text/html"
        elif path == "/packed":
            data = gzip.compress(b"<title>Compressed</title><p>UTF-8</p>")
            encoding = "gzip"
            mime = "text/html"
        elif path == "/long":
            data = b"X" * (1024 * 1024 + 1)
        elif path == "/broken.mp4":
            data = (base / "ripple.mp4").read_bytes()
        elif path == "/live.m3u8" and extras:
            # Start at 0..2. Each reload exposes just one new segment, then
            # advertises ENDLIST. A sequence bug duplicates or skips frames.
            start = min(reloaded, 3)
            playlist = ["#EXTM3U", "#EXT-X-VERSION:3", "#EXT-X-TARGETDURATION:1",
                        f"#EXT-X-MEDIA-SEQUENCE:{start}"]
            for i in range(start, start+3):
                playlist += ["#EXTINF:1.0,", f"hls/ts{i}.ts"]
            if start == 3:
                playlist += ["#EXT-X-ENDLIST"]
            reloaded += 1
            data = ("\n".join(playlist)+"\n").encode()
            mime = "application/vnd.apple.mpegurl"
        elif path == "/budget.m3u8":
            data = (b"#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=1500000,RESOLUTION=960x540\nnever.m3u8\n"
                    b"#EXT-X-STREAM-INF:BANDWIDTH=500000,RESOLUTION=640x360\nhls/ts.m3u8\n")
        elif path in ("/private.mpd","/growing.mpd","/huge.mpd","/file.mpd","/bad.xml.mpd"):
            data = {
                "/private.mpd": b'<MPD><Period><ContentProtection /></Period></MPD>',
                "/growing.mpd": b'<MPD type="dynamic"><Period /></MPD>',
                "/huge.mpd": (b'<MPD><Period><AdaptationSet contentType="video"><Representation id="0">'
                              b'<SegmentTemplate media="p$Number$.m4s"><SegmentTimeline>'
                              b'<S d="1" r="999999999"/></SegmentTimeline></SegmentTemplate>'
                              b'</Representation></AdaptationSet></Period></MPD>'),
                "/file.mpd": (b'<MPD mediaPresentationDuration="PT6.0S"><BaseURL>file:///data/</BaseURL>'
                              b'<Period><AdaptationSet contentType="video"><Representation id="0">'
                              b'<SegmentTemplate duration="1" media="p$Number$.m4s"/>'
                              b'</Representation></AdaptationSet></Period></MPD>'),
                "/bad.xml.mpd": b'<!DOCTYPE mpd><MPD><Period></MPD>'
            }[path]
            mime = "application/dash+xml"
        elif extras and path == "/timeline.mpd":
            text = (extras / "dash-time/index.mpd").read_text()
            text = text.replace("<Period ", "<BaseURL>dash-time/</BaseURL><Period ",1)
            text = text.replace('r="5"', 'r="-1"',1)
            data = text.encode()
            mime = "application/dash+xml"
        elif path == "/empty":
            data = b""
        elif path == "/local-audio.m3u8":
            data = (b'#EXTM3U\n#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID="a",URI="file:///data/sound"\n'
                    b'#EXT-X-STREAM-INF:BANDWIDTH=500000,AUDIO="a"\nnever.m3u8\n')
        elif path == "/bad-key.m3u8":
            data = (b"#EXTM3U\n#EXT-X-KEY:METHOD=AES-128,URI=\"missing\"\n"
                    b"#EXTINF:1.0,\nforbidden.ts\n#EXT-X-ENDLIST\n")
        elif path == "/local.m3u8":
            data = b"#EXTM3U\n#EXTINF:1.0,\nfile:///data/test.ts\n#EXT-X-ENDLIST\n"
        elif name in ("studio.html", "studio.js", "stereo.vtt", "ripple.srt", "cover.jpg", "channels.opus", "ripple.mp4"):
            data = (base / name).read_bytes()
        elif extras and re.fullmatch(r"(hls/[\w-]+\.(?:m3u8|ts|m4s|mp4)|dash-[a-z]+/[\w-]+\.(?:mpd|m4s)|stereo\.wav|large\.mp4)", name):
            data = (extras / name).read_bytes()
        else:
            self.send_error(404)
            return
        n = len(data)
        byte_range = self.headers.get("Range", "")
        match = re.fullmatch(r"bytes=(\d+)-(\d*)", byte_range)
        if match:
            start = int(match[1])
            end = min(int(match[2]), n-1) if match[2] else n-1
            if start > end:
                self.send_error(416)
                return
            self.send_response(206)
            offset = start + (path == "/broken.mp4")
            self.send_header("Content-Range", f"bytes {offset}-{end}/{n}")
            data = data[start:end+1]
        else:
            self.send_response(200)
        requests.append((path, byte_range))
        self.send_header("Content-Type", mime)
        self.send_header("Accept-Ranges", "bytes")
        self.send_header("Content-Length", len(data))
        if encoding:
            self.send_header("Content-Encoding", encoding)
        self.end_headers()
        try:
            self.wfile.write(data)
        except (BrokenPipeError, ConnectionResetError):
            self.close_connection = True

class Server(ThreadingHTTPServer):
    def handle_error(self, req, addr):
        if not isinstance(sys.exc_info()[1], (ConnectionResetError, BrokenPipeError)):
            super().handle_error(req, addr)

@contextmanager
def fixture():
    with Server(("127.0.0.1", 0), Origin) as http:
        t = Thread(target=http.serve_forever, daemon=True)
        t.start()
        try:
            yield f"http://127.0.0.1:{http.server_port}/"
        finally:
            http.shutdown()
            t.join()

def probe(*urls,budget=None):
    result = subprocess.run(["build/stream-test", *urls], text=True,
                            env={**os.environ,"WAVE_TEST_KIB":str(budget)} if budget else None,
                            stdout=subprocess.PIPE, timeout=len(urls)*32)
    print(result.stdout, flush=True)
    result.check_returncode()
    return result.stdout

with fixture() as url:
    page = probe("@"+url+"packed", "@"+url+"jump",
                 "!@"+url+"blocked", "!@"+url+"again", "!@"+url+"long",
                 "!@"+url+"missing-page", "!"+url+"broken.mp4",
                 "!"+url+"bad-key.m3u8", "!"+url+"local.m3u8", "!"+url+"local-audio.m3u8")
    assert "/never.m3u8" not in visits
    damaged = probe(*["!"+url+p+".mpd" for p in ("private","growing","huge","file","bad.xml")])
    assert "Protected DASH" in damaged and "Live DASH" in damaged
    assert "Not enough memory" in probe("!"+url+"ripple.mp4",budget=7680)
    assert "bytes=37 " in page
    video = probe(url+"jump.mp4", "+"+url+"ripple.mp4")
    assert "seek=1" in video and "frames=180/180" in video
    assert ("/ripple.mp4", "bytes=0-") in requests
    if extras:
        wav = probe("+"+url+"stereo.wav", "+"+url+"large.mp4")
        assert any(p == "/large.mp4" and re.match(r"bytes=[1-9]", r) for p,r in requests)
        video = probe(url+"hls/single.m3u8", url+"live.m3u8", url+"hls/fmp4.m3u8")
        assert video.count("frames=180/180") == 3
        assert reloaded == 4, reloaded
        for container in ("ts", "fmp4"):
            pair = url+"hls/pair-"+container+".m3u8"
            result = probe(pair, "+"+pair)
            assert "frames=180/180" in result and "seek=1" in result
            assert int(re.search(r"pcm=(\d+)", result)[1]) >= 286000
            assert "/hls/audio-"+container+".m3u8" in visits
            assert "/hls/unused.m3u8" not in visits
        result = probe(url+"budget.m3u8",budget=10800)
        assert "frames=180/180" in result and "/never.m3u8" not in visits
        for kind in ("timeline","numbers","list","time"):
            mpd = url+"dash-"+kind+"/index.mpd" if kind!="time" else url+"timeline.mpd"
            result = probe(mpd, "+"+mpd)
            assert "frames=180/180" in result and "seek=1" in result
            assert int(re.search(r"pcm=(\d+)", result)[1]) >= 285000
        assert any(p == "/hls/single.ts" and r.startswith("bytes=0-") and
                   len(r)>8 for p,r in requests)
    subprocess.run(["build/wave-test", "--web", url+"interactive"], check=True, timeout=30)
    assert "/studio.js" not in visits and "/missing.mp4" in visits
    assert "/echo?q=hello+%26+world" in visits, visits
    subprocess.run(["build/wave-test", "--js", url+"studio.html"], check=True, timeout=35)
    print("PASS: loopback requests", len(requests), "ranges", sum(bool(r) for _,r in requests),
          "live playlist fetches", reloaded)
