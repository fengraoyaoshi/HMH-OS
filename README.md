# HMH OS

**A small x86-64 Linux desktop with a software renderer and a browser built for it.** Open the compass, press Space and follow a water drop from the left channel to the right. The page, the subtitles, the video controls and the translucent window all end up in the same pixel buffer.

[![Desktop preview](https://github.com/fengraoyaoshi/HMH-OS/actions/workflows/preview.yml/badge.svg)](https://github.com/fengraoyaoshi/HMH-OS/actions/workflows/preview.yml) · [20-second tour](docs/tour.mp4) · [Run it](#try-it-on-linux) · [Wave internals](docs/wave.md) · [Measurements](docs/performance.md) · [Apache-2.0](LICENSE) · [中文概要](#中文概要)

[![Settings showing the wallpaper through a glass sidebar, a selected category and two system information cards](docs/glass.png)](docs/glass.mp4)

[Watch the 8-second Settings replay](docs/glass.mp4) · [See the Wave player](docs/wave.png)

The replay runs the desktop event loop at 1024 × 640 with a fixed clock and sample system information. Watch the highlight change direction when a second key arrives mid-transition. The [glass renderer](gui/liquid.inc) samples a blurred copy of the wallpaper across each panel and bends the image near its edges. It runs entirely on the CPU.

HMH OS is an experiment in how far a CPU-rendered desktop can go on a small machine. The desktop reads Linux input events, draws glass panels, text and animation in C, and presents through DRM/KMS or fbdev. Fourteen hand-written x86-64 SSE2 routines handle the most repetitive work. A C path runs the same tests.

**Wave** is the built-in browser. Its HTML reader, CSS cascade, layout, paint, event bridge, media controls, playlist readers and playback scheduler live in this repository. It uses QuickJS for JavaScript, libcurl for HTTP and TLS, FFmpeg libraries and dav1d for multimedia, and ALSA for sound. It runs without Chromium, WebKit, X11 or a Wayland compositor.

| A question you can test | Where to start |
| --- | --- |
| Can I draw the desktop without booting Linux in a VM? | `make check desktop-test` produces two snapshots and a 206-frame replay. |
| Do the assembly loops change the result? | [Compare the C and SSE2 runs](docs/performance.md#reproduce-the-tests) and check the complete frame trace. |
| Can a page control a real movie? | [Wave Studio](assets/wave/studio.html) uses HTML, CSS, JavaScript and two caption tracks. |
| How do pages share a small memory budget? | [Sleeping tabs](gui/wave_tabs.inc) keep navigation state. Only the foreground page owns a live document and player. |
| How much of the web works? | See the [compatibility table](docs/wave.md#compatibility). This is an experimental engine for simple pages, local applications and clear media. |

## Try it on Linux

On an x86-64 Debian or Ubuntu host, start with the renderer. These tests run without a display server or VM.

```sh
sudo apt install git build-essential python3 libjpeg-dev
git clone https://github.com/fengraoyaoshi/HMH-OS.git
cd HMH-OS
make check desktop-test
```

Open `build/home.ppm` and `build/clock.ppm`. The tests also exercise HTML and CSS, caption parsing, color conversion, audio gain, orientation, scanout and the cross-process frame queue. The host executable draws snapshots and exits. The Wi-Fi and Bluetooth checks use temporary files and a fake command launcher.

```sh
./build/gui-host --app calendar --lang en --w 1024 --h 768 --out build --snap calendar
./build/gui-host --app none --lang zh --w 1280 --h 800 --out build --snap desktop-zh
make bench
```

![HMH desktop with eight app icons, a clock and a floating Dock running on a 1024 by 768 display in QEMU](docs/qemu.png)

### Explore the glass desktop

In a booted guest, open **Settings → Display** and compare the panel and render sizes. Auto renders a 3840 × 2160 panel at 1920 × 1080. Press **5** to use native resolution or **6** to return to Auto. Press **F8** on Linux to see detected keyboards and pointers, move the cursor with the arrow keys and click with Enter. Esc exits keyboard control.

To reproduce the [Settings replay](tests/settings.c) after `make desktop-test`, install the FFmpeg command-line tools and run the following from the repository root. The command encodes 246 frames at 30 fps. The replay tests animation and clipping independently of display refresh.

```sh
TZ=UTC ./build/settings-test 1024 640 frames | \
  ffmpeg -v error -f rawvideo -pix_fmt bgra -s 1024x640 -r 30 -i - \
  -c:v libx264 -crf 16 -pix_fmt yuv420p -movflags +faststart -an build/glass.mp4
```

## Boot the QEMU demo

Use an x86-64 Linux kernel with built-in initramfs, devtmpfs, evdev, framebuffer and serial support. [The reference config](configs/linux-6.12.119.config) is for Linux 6.12.119. Supply a static BusyBox with `init`, `sh`, `mount` and `--install -s`. The media demo also needs audio, networking, memfd and seccomp filter support in the kernel.

The following guest packaging commands target **Alpine Linux 3.22 x86-64**. Substitute your actual kernel and BusyBox paths. Use `apk info -L busybox-static` to find the executable.

```sh
apk add build-base linux-headers libjpeg-turbo-dev libjpeg-turbo-static \
  python3 cpio gzip busybox-static qemu-system-x86_64
export BUSYBOX=/path/to/busybox.static KERNEL=/path/to/bzImage
make run
```

`make run` starts a desktop-only guest with 256 MiB of RAM, no network and no media workers. `make initramfs` just packages `build/rootfs.cpio.gz`. Use the next build for video, audio and JavaScript.

### Build the media edition

```sh
apk add nasm xz zlib-dev curl curl-dev ca-certificates alsa-lib-dev dav1d-dev pkgconf
make wave-deps
make -j3 check desktop-test browser-test paint-test
make media-initramfs
make run-media
```

`make wave-deps` verifies pinned FFmpeg and QuickJS archives and builds them in `build/deps`. Set `WAVE_SOURCE_CACHE` to a directory containing the two archives for an offline build. Use separate invocations for dependency setup and the targets that link those libraries. Both packaging targets write the same archive name.

`make run-media` attaches a virtual NIC behind QEMU user networking, starts DHCP and records the guest's output-only HDA device to **`build/output.wav`** at 48 kHz. For live speakers, replace the WAV backend in the [QEMU command](Makefile) with a playback backend available on your host, keeping `id=wave`. The public guest uses RAM for storage.

> **Use a disposable VM.** The preview has a privileged desktop and an unauthenticated serial shell. Keep personal disks detached. Use trusted content and avoid credentials. The worker restrictions are experimental.

### Open your own clip offline

After `make media-initramfs`, run the included Python 3.10+ launcher with your kernel. It starts Wave directly in a 384 MiB QEMU guest, with no network. Supply just a video, an audio file or a picture. The second command also supplies subtitles.

```sh
python3 scripts/wave-vm.py --kernel "$KERNEL" path/to/movie.mp4
python3 scripts/wave-vm.py --kernel "$KERNEL" assets/wave/ripple.mp4 --captions assets/wave/ripple.srt
```

The launcher copies only the selected inputs into a temporary directory. QEMU presents that directory as a read-only virtual FAT volume. The guest mounts it with `nodev,nosuid,noexec`. Input size is limited to 480 MiB for this convenience feature. The normal data volume on a provisioned development disk is independent of this limit. Keep the input trusted.

For a windowless regression test, `make guest-test` boots the media guest twice. It plays the calibration movie through the home page and through the read-only volume. The test checks changes inside the video rectangle and the order, separation and spacing of all three stereo events. The frames, virtual HDA recording and JSON reports remain in `build/guest-tests/`.

### Try these three pages

1. Open **Wave** on the Dock. Press **Space** to play the six-second MP4. Use **I** to compare decoded and painted frames and check audio underruns, **F** for fullscreen and **A** to cycle audio devices. Click **1x** for playback speeds from 0.5× to 2×.
2. Open **Studio**. Click **Play**, **Jump to 3s** and **Mute**. Press **V** to switch between English WebVTT and Chinese SubRip captions. Each change goes through the same player as ordinary pages.
3. Open **Field notes** and find `harbor` with **Ctrl+F**. Try **Ctrl+T**, then **Ctrl+Tab** to switch back. **Audio lab** uses a Canvas 2D timeline driven by a real Opus track.

![Field notes, a local article with a vector harbor illustration and responsive type laid out by Wave](docs/field.png)

## Read the implementation

| Layer | Useful entry points |
| --- | --- |
| Input, scene and motion | [One click, one frame](docs/architecture-en.md) · [Linux backend](gui/main_linux.c) · [Springs and snapshots](gui/motion.inc) |
| Pixels and presentation | [C reference loops](gui/pixels.c) · [SSE2](gui/rows_x86.S) · [Per-buffer damage](gui/scanout.c) |
| Web documents | [HTML](gui/wave_html.c) · [CSS](gui/wave_css.c) · [Layout](gui/wave_layout.c) · [Paint](gui/wave_paint.c) · [SVG](gui/wave_svg.c) |
| Scripted pages | [DOM adapter](js/dom.js) · [Worker](js/main.c) · [Event bridge](gui/wave_events.inc) · [Canvas](gui/wave_canvas.c) |
| Streaming | [HTTP and AVIO](media/input.c) · [HLS](media/playlist.c) · [DASH](media/dash.inc) · [A/V clock](media/player.c) · [ALSA](media/audio.c) |
| Testing | [Replays and memory](docs/performance.md) · [Browser integration](tests/wave_ui.c) · [Loopback streaming server](tests/http_fixture.py) |

## What the measurements mean

A separate development image fits the kernel, drivers, firmware, desktop, browser and media runtime in **94 MiB (98,566,144 bytes)**. Its compact layout keeps the system filesystem on disk. Across [three BIOS boots](docs/wave-memory.csv) with 96 MiB and 1024 × 768 RGB565 output, the median was **23.96 MiB** at idle and **37.26 MiB** while playing the bundled 640 × 360 MP4.

Those numbers use `MemTotal − MemAvailable` and exclude memory already reserved before Linux reports `MemTotal`. The VM still needs additional physical memory to boot. The public preview unpacks into RAM, so its readings differ. Higher resolutions, GPU buffers and larger pages can exceed 40 MiB. [Read the test conditions and limitations](docs/performance.md).

This repository contains the desktop, Wave, test assets, a reference kernel configuration and a minimal guest packager. The development disk, firmware, kernel binary and USB provisioning tools are separate. Older hardware still needs a working display path. A virtual CPU test cannot establish physical GPU, Wi-Fi or audio compatibility.

## Contribute

[Report a hardware result](https://github.com/fengraoyaoshi/HMH-OS/issues/new?template=hardware.md) or share a minimal HTML page that exposes a rendering issue. Include the build, resolution, color depth and expected result. The [contribution guide](CONTRIBUTING.md) lists small reproducible experiments.

## License

The [HMH OS authors](NOTICE) license the original HMH OS code, including Wave, under the [Apache License, Version 2.0](LICENSE) (`Apache-2.0`). Third-party code, fonts and libraries retain [their own licenses](THIRD_PARTY.md).

## 中文概要

HMH OS 是面向 x86-64 电脑的实验性 Linux 桌面。窗口、玻璃效果、文字和动画通过 CPU 绘制，14 个 SSE2 汇编函数加速像素、音频和视频处理。Wave 自研网页解析、布局、绘制和音视频调度，使用 QuickJS、FFmpeg、dav1d、libcurl 和 ALSA。

[观看设置动效](docs/glass.mp4)。侧栏、选中项和卡片共享模糊壁纸缓存，圆角边缘单独计算折射。进入「设置 → 显示」后按 5 切换原生分辨率，按 6 恢复自动缩放。Linux 下按 F8 可用方向键移动光标，回车点击，Esc 退出。

运行 `make check desktop-test` 可以先看桌面。完整网页和音视频体验请按上面的 Alpine 步骤构建 `make run-media`。也可用 `python3 scripts/wave-vm.py --kernel "$KERNEL" 视频.mp4` 离线试播自己的文件。按空格播放，I 查看帧数，F 全屏，C 开关字幕，V 换字幕轨。网络演示只适合可信内容，当前不支持 DRM、MSE、WebRTC、WebGL 或云原神。

94 MiB 是独立开发磁盘的总大小。公开仓库提供源码和最小启动包构建脚本，内核与固件需自行准备。96 MiB BIOS 虚拟机三次启动的桌面占用中位数为 23.96 MiB，播放短片为 37.26 MiB。内核预留另计，40 MiB 不能视作启动要求或全部场景的占用上限。

HMH OS 和 Wave 的原创代码采用 [Apache-2.0](LICENSE) 许可。第三方代码、字体和库保留[各自的许可](THIRD_PARTY.md)。

[中文桌面架构](docs/architecture.md) · [浏览器设计](docs/wave.md) · [性能与内存实测](docs/performance.md) · [硬件反馈](.github/ISSUE_TEMPLATE/hardware.md)
