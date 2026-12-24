# Wave browser internals

Wave opens with a short stereo calibration movie. The home page is an HTML string in [wave_pages.inc](../gui/wave_pages.inc). It goes through the same parser, cascade, layout and paint code as a document read from disk or delivered by HTTP. The three pages under [assets/wave](../assets/wave/) demonstrate external scripts, SVG, captions, layout and Canvas.

![The Studio page after changing to a Chinese subtitle track while paused](subtitles.png)

## A request from address bar to pixels

```mermaid
flowchart TD
  A[Address or link] --> B[Resolve URL and origin]
  B --> C[Document worker]
  C --> D[HTML tree and CSS rules]
  D --> E[Layout and hit boxes]
  E --> F[Paint clipped display list]
  F --> G[Software canvas]
  G --> H[KMS or framebuffer]
  D --> I[QuickJS worker]
  I --> J[Validated DOM and media commands]
  J --> E
  J --> K[Media worker]
  B --> K
  K --> L[Frame slots]
  L --> F
  K --> M[ALSA output]
```

1. [app_wave.c](../gui/app_wave.c) coordinates navigation. [wave_url.c](../gui/wave_url.c) resolves relative paths, dot components and fragment links. Recognized direct files become documents with a single media or image element. Unknown URLs can also acquire a media type from their HTTP response.
2. [wave_ipc.c](../gui/wave_ipc.c) opens a size-sealed memory file and starts a worker. The desktop opens a permitted local file by walking directory descriptors and passes only that descriptor. The loader handles network requests in the child. Page work never waits for a blocking socket read in the window manager.
3. [wave_html.c](../gui/wave_html.c) decodes entities and builds a bounded node tree. It resolves links, media sources, posters, stylesheets and scripts. A document arena owns small objects. Larger display lists, bitmaps and caption tables have separate lifetimes.
4. The [CSS reader](../gui/wave_css.c) and [selector matcher](../gui/wave_selector.inc) compute styles. [Custom properties](../gui/wave_vars.inc) follow inherited bindings and have bounded fallback expansion. [Layout](../gui/wave_layout.c) emits clipped boxes for text, controls, vectors and media. The same boxes drive pointer hits, keyboard focus and [find in page](../gui/wave_find.c).
5. [Paint](../gui/wave_paint.c) works in the desktop's native canvas. [SVG](../gui/wave_svg.c) and [Canvas 2D](../gui/wave_canvas.c) share geometry code. The renderer uses baked glyph coverage and a separate, memory-mapped Han atlas. The script worker cannot send a raw drawing pointer.
6. The window manager knows when only a movie or its clock changed. It clips the update to the media region when geometry and overlays permit. A full repaint follows layout changes. [Scanout](../gui/scanout.c) tracks the prior contents of each output buffer.

## Compatibility

These are implemented subsets. A successful sample page establishes the features it actually exercises.

| Area | Implemented and exercised | Important limits |
| --- | --- | --- |
| Documents | UTF-8, entities, headings, lists, links, anchors, preformatted text, images, simple tables, buttons, disclosure elements and GET forms | No full HTML tree correction algorithm, frames, uploads or credential manager |
| CSS | Basic cascade, compound and child selectors, attribute tests, selected pseudo-classes, inherited variables, viewport queries, two to four stop linear gradients, flex wrapping, grid columns and gaps | No general CSS engine, arbitrary positioning, browser extension APIs or CSS animation timeline |
| Type | Proportional glyphs, common Latin, Greek, Cyrillic, Chinese basic block, kana, limited Arabic joining and RTL runs | Partial text shaping, no complete Unicode bidirectional algorithm, system IME or web fonts |
| Graphics | JPEG, PNG, WebP, BMP, a still frame of GIF, AVIF, responsive `picture` and `srcset` selection, a subset of SVG paths and Canvas 2D | No animated image timeline, WebGL, general SVG filter graph or GPU compositing |
| Interaction | Links, history, find across inline nodes, field editing, eight sleeping tabs, 32 explicit bookmarks, zoom and keyboard navigation | The active page is reloaded on tab restore. JS heap state and unsubmitted form text can disappear. |
| JavaScript | Classic scripts, selected DOM queries and mutations, click and media events, timers, animation callbacks, JSON and a small same-origin `fetch` | No full browser DOM, module loader, service workers, arbitrary XHR, persistent web storage or complete networking APIs |
| Audio and video | Direct resources, `source` alternatives, controls, volume, pause, seek, track switching, output device switching and display-matrix orientation | One active player. Decoding is on the CPU. A codec, container or profile outside the selected build can fail. |
| Streaming | HTTP ranges, progressive downloads, unencrypted HLS and a static MPEG-DASH subset with separate audio and video streams | No EME/DRM, MSE, WebRTC, encrypted segments, general adaptive switching or cloud gaming support |

## A page you can modify

With the media build, save a UTF-8 file in the same permitted directory as a video and captions. Open it with Ctrl+L. Set `src` to your local file names. [Studio](../assets/wave/studio.html) and its [script](../assets/wave/studio.js) contain a complete example.

```html
<!doctype html>
<title>Local player</title>
<style>
  body { background:#edf4fe; color:#152b49 }
  main { max-width:640px; margin:0 auto }
  video { width:100%; border-radius:12px }
</style>
<main>
  <video id="film" src="ripple.mp4" controls>
    <track kind="captions" src="stereo.vtt" srclang="en" default>
  </video>
  <button type="button" id="play">Play</button>
  <span id="time"></span>
</main>
<script>
  const film = document.getElementById("film");
  document.getElementById("play").onclick = () => film.play();
  film.ontimeupdate = () => {
    document.getElementById("time").textContent = film.currentTime.toFixed(1);
  };
</script>
```

To serve the included pages to a QEMU guest using default user networking, use a dedicated host directory. From the checkout, run `python3 -m http.server 8000 --bind 127.0.0.1 --directory assets/wave`. In the guest try `http://10.0.2.2:8000/studio.html`. Stop the server after the test. The automated loopback test also exercises range reads, error responses, redirects, external CSS, a fallback video and a small JSON response.

## Script boundary

The desktop and interpreter exchange a [bounded snapshot and command stream](../gui/wave_script.h). [js/dom.js](../js/dom.js) implements the browser API adapter. Edit that source and run `python3 scripts/embed-dom.py` to refresh the embedded C data. The [fragment parser](../js/fragment.c) reuses the HTML reader for supported DOM insertion operations.

- [QuickJS](https://bellard.org/quickjs/quickjs.html) evaluates JavaScript in `hmh-js`. The worker has a 12 MiB interpreter allocation limit, a 512 KiB stack limit, an initial time budget and a shorter per-event budget. The VM interrupts long loops and caps pending promise jobs.
- The Linux guest drops worker privileges and the [script process](../js/restrict.c) installs a seccomp filter after closing its descriptors. It has no direct HTTP, audio or general file API. The desktop checks returned operations, node identifiers and lengths.
- [The event bridge](../gui/wave_events.inc) ties script-initiated playback to a click. Page code can observe dimensions, time, duration, volume, readiness, errors and `getVideoPlaybackQuality()`. The values reflect Wave's own pipeline.
- A script can request a same-origin HTTP(S) GET. The bridge checks the origin again on redirects, accepts at most four outstanding requests and 32 per page, and limits each response to 64 KiB. The implementation supports text and JSON consumers. It does not implement the full Fetch standard.
- A canvas uses a backing store with a longest side of at most 512 pixels and a 2 MiB document-wide budget. Try [scope.js](../assets/wave/scope.js) to see playback position drawn from a real audio element.

**Trust model.** The media worker needs broader access to networking, libraries and audio. The window manager still parses page content as a privileged process in the demo. The protections above limit particular operations. They have not been audited as a security boundary for arbitrary internet content. Avoid secrets, sensitive networks and untrusted documents.

## A frame's lifetime

[The resource reader](../media/input.c) uses libcurl, certificate verification and an explicit redirect policy. A 512 KiB circular buffer feeds a 32 KiB AVIO buffer. FFmpeg is built with its network layer and URL protocols disabled. The demuxer receives callbacks for reads and seeks. Local playback uses a previously opened regular file. The HTTP reader can reopen with a byte range for seeks and checks the server's response.

[The packet reader](../media/demux.c) runs apart from the presentation clock. This matters for fragmented MP4, where packets may arrive grouped by track. Compressed queues have packet, byte and duration limits. The [player](../media/player.c) orders separate tracks by normalized timestamps, handles preroll on seeks, checks the output device's queued delay and feeds 48 kHz stereo PCM to [ALSA](../media/audio.c). The PCM path also computes a peak for the audio display.

Each [frame slot](../gui/wave_wire.h) has dimensions, presentation time, format and a seek generation. The producer fills the slot before publishing a monotonically increasing counter. The consumer borrows the latest available frame and pins it while painting. It releases the previous slot after accepting the replacement. Frames from older seek generations are discarded. A paused preview or the final frame can be retained outside the worker's mapping.

The ordinary queue has three slots, the low-memory profile two. Sparse mappings commit pages on use. Common 8-bit limited-range 4:2:0 frames stay planar through IPC and convert directly into visible rows. The paint code selects BT.601 or BT.709 coefficients. Other supported inputs use libswscale. A viewport request lets the decoder worker downscale for inline display. A fullscreen change updates that request without downloading the movie again.

## Changing speed without resampling the whole soundtrack

The player maintains an anchor in media milliseconds and one in monotonic wall time. On a speed change it samples the current position before changing the slope of that clock. Seeking resets the time-stretch history. The normal 1× route goes straight from the existing PCM converter to the device.

The sound card and the monotonic timer can advance at slightly different rates. Wave asks ALSA to prime 1,920 stereo frames, then compares the next packet timestamp with the current media clock and the number of milliseconds waiting on the device. [The clock correction](../media/play_clock.h) converts media time to wall time at the selected speed. It ignores errors within 5 ms, avoids applying the same correction twice on a partial write and caps the adjustment to 3 ms backwards or 4 ms forwards per block. Large jumps follow the separate discontinuity path. The [clock test](../tests/play_clock.c) simulates both directions of drift, jitter and seven playback rates.

The **I** display counts frames handed to ALSA and `-EPIPE` underruns observed while writing. A zero count means Wave observed no such write failures. A virtual HDA controller, the host sound API or a physical output stage may still introduce latency or lose samples downstream.

For 0.5× through 2× in quarter-speed steps, [tempo.c](../media/tempo.c) uses waveform-similarity overlap-add. Each 15 ms output hop has a nominal source position calculated from the **total** number of frames emitted. A small search either side of that position aligns a 10 ms overlap using normalized cross-correlation. Both channels use the same shift. The nominal clock never accumulates those local alignment offsets.

[The SSE2 routine](../media/tempo_x86.S) shifts signed samples before pairwise multiply-add to cover the negative extreme, then sign-extends the pair sums into 64-bit accumulators. Both versions run [the numeric checks](../tests/tempo.c) with different input packet sizes. The implementation aims to preserve pitch. Short transients and extreme rates can still produce audible artifacts. For background on the method, see [Driedger and Müller's review](https://www.mdpi.com/2076-3417/6/2/57).

The on-screen rate cycles in steps of 0.25. A page can set the same rates through `video.playbackRate` and observe `ratechange`. The bridge rounds positive requests to supported values.

## Playlists and captions

- [HLS](../media/playlist.c) handles master selection, MPEG-TS, fragmented MP4, initialization maps, explicit and implied byte ranges, a sliding live list and separate audio rendition groups. Selection takes estimated memory into account. A seek starts at the relevant segment and decodes to the target.
- [DASH](../media/dash.inc) covers clear, static, single-period presentations using `BaseURL`, `SegmentTemplate` with number or time substitutions, `SegmentTimeline` and `SegmentList`. Audio and video may have different segment boundaries. Each representation gets its own reader.
- A video can reference up to eight same-origin text tracks. The [caption parser](../gui/wave_vtt.c) handles UTF-8 WebVTT and SubRip files up to 512 KiB and 4,096 cues. It reduces cue markup to text, sorts by start time, and uses a running maximum end time to find overlapping cues after a seek.
- Direct local video checks for matching `.vtt` and `.srt` files beside the movie. Network videos do not trigger sibling probes. Press **C** to hide or show captions, **V** to select a track, **[** or **]** to shift the captions by 100 ms, and backslash to reset.

## Limits that matter when porting a page

| Resource | Limit | Source |
| --- | ---: | --- |
| URL storage including terminator | 2,048 bytes | [URL](../gui/wave_url.h) |
| Document body | 1 MiB | [Media IPC](../gui/wave_wire.h) |
| HTML nodes / nesting / layout boxes | 8,192 / 48 / 24,576 | [Document](../gui/wave_doc.h) |
| CSS rules / linked sheets / assets | 192 / 4 / 48 | [Document](../gui/wave_doc.h) |
| Document arena | 4 MiB | [Document](../gui/wave_doc.h) |
| Script snapshot nodes / script sources | 256 / 8 | [Script IPC](../gui/wave_script.h) |
| Script source / single command value | 128 KiB / 2,048 bytes | [Script IPC](../gui/wave_script.h) |
| Output frame | 1,920 × 1,080 | [Media IPC](../gui/wave_wire.h) |
| Playlist body / parts | 256 KiB / 4,096 | [Playlists](../media/playlist.c) |

These independent caps are neither a single reservation nor a guarantee about total memory. Decode reference pictures, GPU surfaces, image caches, shared mappings and the filesystem have different owners. See [memory measurements](performance.md).

## Keyboard reference

| Task | Keys |
| --- | --- |
| Address, history and reload | Ctrl+L, Alt+Left/Right, F5 or Ctrl+R |
| Find and repeat | Ctrl+F, Enter or F3, Shift+Enter for previous, Esc to leave |
| Edit a field inside Wave | Ctrl+A, Ctrl+C, Ctrl+X, Ctrl+V |
| Tabs | Ctrl+T, Ctrl+W, Ctrl+Tab, Ctrl+Shift+Tab, Ctrl+1 through Ctrl+9, Ctrl+click |
| Bookmarks | Ctrl+D toggles the current URL, Ctrl+B shows saved items |
| Zoom and help | Ctrl+plus, Ctrl+minus, Ctrl+0, F1 |
| Playback | Space, Left/Right for five seconds, F and Esc for video fullscreen |
| Playback speed | Minus or plus for 0.25× steps, 0 for normal, or click the 1x control |
| Volume, output and counters | Shift+Up/Down, M, A, I |

Only explicit bookmarks are saved, including the complete URL and title. Avoid bookmarking links containing private tokens. When `/data` is a real mounted volume the list is stored in `/data/.hmh-wave-bookmarks`. In the public RAM preview and on a read-only data volume it lasts only until Wave closes.

## Design references

Wave implements selected behavior from the [HTML media model](https://html.spec.whatwg.org/multipage/media.html), [CSS Images](https://www.w3.org/TR/css-images-3/), [SVG implementation notes](https://www.w3.org/TR/SVG2/implnote.html) and [WebVTT](https://www.w3.org/TR/webvtt1/). The playlist reader follows selected parts of [RFC 8216](https://www.rfc-editor.org/rfc/rfc8216.html) and the [DASH-IF timing model](https://dashif.org/Guidelines-TimingModel/). The display-matrix reader uses [FFmpeg's matrix layout](https://ffmpeg.org/doxygen/8.0/group__lavu__video__display.html).

## 中文概要

Wave 自己负责网页解析、样式、排版、绘制、脚本接口、媒体调度、HLS 和静态 DASH 清单。JavaScript 解释器、音视频编解码、HTTP 与声音输出使用已有库。主页、互动播放器、图文页和 Canvas 音频测试都能离线运行。

本地视频旁可放同名 UTF-8 的 VTT 或 SRT 字幕。C 开关字幕，V 切换语言，方括号微调时间。按 I 查看解码与绘制帧数。减号、加号调整速度，0 恢复原速。支持八个休眠标签和手动收藏。只建议在隔离环境中打开可信内容。页面规模、API 和解码格式均有限制，暂不适合复杂商业站点和云游戏。
