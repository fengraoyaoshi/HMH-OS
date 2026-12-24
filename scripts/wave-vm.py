#!/usr/bin/env python3
"""Open Wave in a disposable offline guest, or check the actual HDA path."""
import argparse
import array
import json
import os
from pathlib import Path
import queue
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import time
import wave

ROOT = Path(__file__).resolve().parents[1]
FORMATS = set("""mp4 m4v webm mkv mov avi ts mpg wav mp3 m4a ogg aac flac opus
                 oga avif png jpg jpeg webp gif bmp""".split())
MEDIA_LIMIT = 480 * 1024 * 1024
DEFAULT_QEMU = "qemu-system-x86_64"


def executable(name):
    found = shutil.which(name)
    if not found and sys.platform == "win32" and name == DEFAULT_QEMU:
        candidate = Path(os.environ.get("ProgramFiles", "C:/Program Files")) / "qemu" / (name + ".exe")
        if candidate.is_file():
            found = candidate
    if not found:
        raise ValueError("QEMU was not found. Supply --qemu with the executable path.")
    return str(Path(found).resolve())


def stage(directory, media, captions):
    """Give the VM a small private folder. Never export the source directory."""
    if media is None:
        if captions:
            raise ValueError("A subtitle file needs a video.")
        return "home"
    inputs = [(media, FORMATS)]
    if captions:
        inputs.append((captions, {"vtt", "srt"}))
    total = 0
    for src, allow in inputs:
        if src.suffix.lower().lstrip(".") not in allow:
            raise ValueError("Unsupported file type: " + src.suffix)
        if not src.is_file() or not src.stat().st_size:
            raise ValueError("Expected a nonempty regular file: " + str(src))
        total += src.stat().st_size
    if total > MEDIA_LIMIT:
        raise ValueError("The VM preview accepts up to 480 MiB. Use the system data partition for larger files.")
    directory.mkdir(mode=0o700)
    for src, _ in inputs:
        # Copy bytes only. No host symlinks, filesystem metadata or sibling files.
        with src.open("rb") as source, (directory / ("clip" + src.suffix.lower())).open("xb") as sink:
            shutil.copyfileobj(source, sink, 1024 * 1024)
    return "/data/clip" + media.suffix.lower()


def audio_backend(qemu, requested):
    if requested != "auto":
        return requested
    options = subprocess.run([qemu, "-audiodev", "help"], stdout=subprocess.PIPE,
                             stderr=subprocess.STDOUT, text=True, errors="replace", timeout=10)
    available = {s.strip().split()[0] for s in options.stdout.splitlines() if s.strip()}
    for driver in ("dsound", "coreaudio", "pipewire", "pa", "sdl", "alsa"):
        if driver in available:
            return driver
    print("No playback backend found. Running silently.", file=sys.stderr)
    return "none"


def qemu_arguments(args, directory):
    qemu = executable(args.qemu)
    kernel = args.kernel.resolve(strict=True)
    initrd = args.initrd.resolve(strict=True)
    target = stage(directory / "input", args.file, args.captions)
    driver = "wav" if args.check else audio_backend(qemu, args.audio)
    backend = driver + ",id=hmh,out.frequency=48000"
    if args.check:
        backend += ",path=output.wav"
    accel = args.accel
    if accel == "auto":
        if sys.platform == "win32":
            accel = "whpx"
        elif os.access("/dev/kvm", os.R_OK | os.W_OK):
            accel = "kvm"
        else:
            accel = "tcg"
    command = [qemu, "-name", "HMH OS - Wave", "-machine", "q35", "-accel", accel,
               "-m", "384M", "-smp", "2", "-vga", "std", "-nic", "none", "-no-reboot",
               "-serial", "file:serial.log", "-device", "qemu-xhci", "-device", "usb-tablet",
               "-audiodev", backend, "-device", "intel-hda", "-device", "hda-output,audiodev=hmh",
               "-kernel", str(kernel), "-initrd", str(initrd)]
    if args.accel == "auto" and accel != "tcg":
        command += ["-accel", "tcg"]
    boot = "console=ttyS0,115200 console=tty0 vga=0x317 quiet loglevel=3 hmh.wave=" + target
    if args.file:
        command += ["-drive", "file=fat:ro:input,if=virtio,format=raw,readonly=on"]
        boot += " hmh.media=1"
    if args.check:
        command += ["-display", "none", "-qmp", "stdio"]
    return command + ["-append", boot]


class Monitor:
    """QMP over private pipes. Time out if the guest or monitor gets stuck."""
    def __init__(self, process):
        self.process = process
        self.messages = queue.Queue()
        threading.Thread(target=self.listen, daemon=True).start()
        self.call("qmp_capabilities")

    def listen(self):
        try:
            for line in self.process.stdout:
                if line.startswith(b"{"):
                    self.messages.put(json.loads(line))
        finally:
            self.messages.put(None)

    def call(self, action, **arguments):
        data = {"execute": action, "arguments": arguments}
        self.process.stdin.write(json.dumps(data).encode("ascii") + b"\n")
        self.process.stdin.flush()
        until = time.monotonic() + 15
        while True:
            try:
                message = self.messages.get(timeout=max(0.01, until - time.monotonic()))
            except queue.Empty:
                raise TimeoutError("No QMP reply to " + action) from None
            if message is None:
                raise RuntimeError("QEMU stopped during " + action)
            if "error" in message:
                raise RuntimeError(str(message["error"]))
            if "return" in message:
                return message["return"]


def read_frame(path):
    with path.open("rb") as src:
        if src.readline().strip() != b"P6":
            raise ValueError("Expected a PPM screenshot")
        dims = src.readline()
        while dims.startswith(b"#"):
            dims = src.readline()
        w, h = map(int, dims.split())
        if src.readline().strip() != b"255":
            raise ValueError("Unexpected pixel depth")
        raw = src.read()
    if len(raw) != 3 * w * h or w < 640 or h < 480:
        raise ValueError("Unexpected screenshot size")
    # Ignore the address bar, title, Dock, clock, control bar and mouse edges.
    return b"".join(raw[3*(y*w+w//3):3*(y*w+2*w//3)] for y in range(h//3, h//2))


def check_capture(folder):
    regions = [read_frame(folder / name) for name in ("left.ppm", "right.ppm", "center.ppm")]
    changes = [sum(abs(a-b) >= 15 for a,b in zip(r,s)) for r,s in zip(regions, regions[1:])]
    if min(changes) < 500:
        raise ValueError("The video region did not change at both intervals")
    path = folder / "output.wav"
    # Some QEMU versions leave RIFF sizes at zero after QMP quit.
    size = path.stat().st_size
    with path.open("r+b") as f:
        header = f.read(44)
        if header[:4] == b"RIFF" and header[36:40] == b"data" and 44 < size < 2**32:
            f.seek(4)
            f.write(struct.pack("<I", size-8))
            f.seek(40)
            f.write(struct.pack("<I", size-44))
    with wave.open(str(path), "rb") as wav:
        if (wav.getframerate(), wav.getnchannels(), wav.getsampwidth()) != (48000, 2, 2):
            raise ValueError("Expected 48 kHz stereo PCM16")
        events = []
        step = 0
        last = -10
        while True:
            samples = array.array("h", wav.readframes(2400))
            if not samples:
                break
            if sys.byteorder != "little":
                samples.byteswap()
            peaks = [max(map(abs, samples[ch::2])) for ch in (0, 1)]
            if max(peaks) > 600:
                if step-last >= 6:
                    events.append([step, *peaks])
                else:
                    for channel, peak in enumerate(peaks, start=1):
                        events[-1][channel] = max(events[-1][channel], peak)
                last = step
            step += 1
    if len(events) != 3:
        raise ValueError("Expected three distinct audio events, got " + str(events))
    a,b,c = events
    if not (a[1] > 5*a[2] and b[2] > 5*b[1] and min(c[1:]) > 0.7*max(c[1:])):
        raise ValueError("Wrong stereo order: " + str(events))
    if not all(24 <= x <= 55 for x in (b[0]-a[0], c[0]-b[0])):
        raise ValueError("Unexpected spacing between the drops: " + str(events))
    print("PASS: moving video, 48 kHz HDA stereo, left/right/center peaks", [e[1:] for e in events])
    return {"changed_channels": changes, "audio_rate": 48000,
            "events": [{"offset_seconds": t/20, "peaks": [l, r]} for t,l,r in events]}


def exercise(command, folder, local):
    logfile = folder / "serial.log"
    with (folder / "qemu.log").open("wb") as errors, subprocess.Popen(
            command, cwd=folder, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=errors) as process:
        try:
            monitor = Monitor(process)
            until = time.monotonic() + 80
            while True:
                log = logfile.read_bytes() if logfile.exists() else b""
                if b"gui: Wave preview ready" in log:
                    break
                if b"Kernel panic" in log or process.poll() is not None or time.monotonic() > until:
                    raise RuntimeError("The guest did not start Wave. See serial.log and qemu.log.")
                time.sleep(0.05)
            if local:
                if b"Wave media: read-only" not in log:
                    raise RuntimeError("Could not mount the virtual media disk")
            else:
                time.sleep(2)
                monitor.call("send-key", keys=[{"type": "qcode", "data": "spc"}])
            start = time.monotonic()
            for delay, name in [(0.95, "left.ppm"), (2.92, "right.ppm"), (4.8, "center.ppm")]:
                time.sleep(max(0, start + delay - time.monotonic()))
                monitor.call("screendump", filename=name)
            time.sleep(2.6)
            monitor.call("quit")
            if process.wait(timeout=10):
                raise RuntimeError("QEMU failed. See qemu.log.")
        finally:
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=4)
                except subprocess.TimeoutExpired:
                    process.kill()
    report = check_capture(folder)
    (folder / "result.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("file", nargs="?", type=Path, help="one local video, audio file or picture")
    parser.add_argument("--captions", type=Path, help="optional UTF-8 .vtt or .srt file")
    parser.add_argument("--kernel", type=Path, default=Path(os.getenv("KERNEL") or ROOT / "build/bzImage"))
    parser.add_argument("--initrd", type=Path, default=ROOT / "build/rootfs.cpio.gz")
    parser.add_argument("--accel", choices=("auto","whpx","kvm","tcg"), default="auto")
    parser.add_argument("--qemu", default=DEFAULT_QEMU)
    parser.add_argument("--audio", default="auto", choices=("auto","dsound","sdl","alsa","pa","pipewire","none"))
    parser.add_argument("--check", action="store_true", help="test the bundled calibration film without a window")
    parser.add_argument("--output", type=Path, default=ROOT / "build/guest-tests")
    args = parser.parse_args()
    if args.check:
        if args.file and args.file.name.lower() != "ripple.mp4":
            parser.error("--check expects the bundled ripple.mp4 or no input. Omit --check to play a personal file.")
        args.output.mkdir(parents=True, exist_ok=True)
        folder = Path(tempfile.mkdtemp(prefix="wave-", dir=args.output))
        print("Guest evidence:", folder, flush=True)
        try:
            exercise(qemu_arguments(args, folder), folder, args.file is not None)
        finally:
            # The report keeps the actual captured frames and audio, never the input copies.
            if (folder / "input").is_dir():
                shutil.rmtree(folder / "input")
        return 0
    with tempfile.TemporaryDirectory(prefix="hmh-wave-") as work:
        command = qemu_arguments(args, Path(work))
        print("Offline Wave preview. Space toggles playback. F switches fullscreen.", flush=True)
        return subprocess.call(command, cwd=work)


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, RuntimeError, ValueError, wave.Error) as exc:
        sys.exit("Wave VM: " + str(exc))
