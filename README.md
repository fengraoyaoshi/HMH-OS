# HMH OS

**A small Linux desktop for older x86-64 PCs, drawn in C.** The CPU paints the wallpaper, glass panels, text and window transitions. Linux puts the pixels on screen through DRM/KMS or the framebuffer. The desktop runs without X11 or a Wayland compositor.

[![Desktop preview](https://github.com/fengraoyaoshi/HMH-OS/actions/workflows/preview.yml/badge.svg)](https://github.com/fengraoyaoshi/HMH-OS/actions/workflows/preview.yml) · [Try it](#try-it-on-linux) · [Architecture](docs/architecture-en.md) · [Memory measurements](docs/measurements.md) · [MITNC-1.0](LICENSE) · [中文概要](#中文概要)

![HMH OS running in QEMU at 1024 by 768, with a two-row app grid, a large clock and a floating Dock](docs/qemu.png)

How much of a desktop can you build with a pixel buffer, a Linux input loop and a handful of C callbacks? HMH OS explores that question on hardware where every full-screen copy matters. At 1280 × 800, one extra 32-bit image costs 4,096,000 bytes. Restoring just the four rounded corners of a window takes 3,600 bytes.

The **public preview** gives you two ways to explore the same renderer. Generate images on a Linux host to experiment with the code, or boot an isolated QEMU guest to test input, display modes and the desktop itself.

## Try it on Linux

On an x86-64 Debian or Ubuntu host, install the build tools and render two frames. This path needs no VM, display server or administrator privileges after package installation.

```sh
sudo apt install git build-essential python3 libjpeg-dev
git clone https://github.com/fengraoyaoshi/HMH-OS.git
cd HMH-OS
make check
```

Look for `Desktop and clock render checks passed`. Open `build/home.ppm` and `build/clock.ppm` in a PPM viewer. The test checks the image headers, payload sizes and pixel variation, then verifies that the two frames differ. It runs on every push and pull request.

To render a different app or language, reuse the same executable.

```sh
./build/gui-host --app calendar --lang en --w 1024 --h 768 --out build --snap calendar
./build/gui-host --app none --lang zh --w 1280 --h 800 --out build --snap desktop-zh
```

The host harness writes snapshots and exits. For an interactive desktop, use the guest below.

## Boot the QEMU demo

You supply a **static x86-64 BusyBox** and a **Linux kernel** with initramfs, framebuffer, evdev and serial support built in. The [reference configuration](configs/linux-6.12.119.config) comes from Linux 6.12.119. The build also needs a C toolchain, static libjpeg, Python 3, cpio and gzip.

On Alpine Linux 3.22 x86-64, the build dependencies and emulator can be installed with the following command.

```sh
apk add build-base linux-headers libjpeg-turbo-dev libjpeg-turbo-static python3 cpio gzip busybox-static qemu-system-x86_64
apk info -L busybox-static
```

Substitute your local paths. BusyBox must include `sh`, `init`, `mount` and support for `--install -s`.

```sh
make run BUSYBOX=/path/to/static-busybox KERNEL=/path/to/bzImage
```

The build packs `build/rootfs.cpio.gz` and starts QEMU with 256 MiB of RAM. To build the archive alone, run `make initramfs BUSYBOX=/path/to/static-busybox`.

> **Keep the guest isolated.** The demo runs as root and offers an unauthenticated serial shell. The default command attaches no network interface or host disk. Files in the guest disappear on reboot.

Click **Clock** on the Dock, move the pointer across the other icons, then close the window. The same interaction is traced in [One click, one frame](docs/architecture-en.md).

![Clock in the public QEMU guest, showing the analog dial and digital clock side by side](docs/clock.png)

## How the desktop works

| Question | Implementation |
| --- | --- |
| How does a click reach an app? | [Linux input](gui/main_linux.c) maps the pointer to logical coordinates. The [window manager](gui/gui.c) resolves the hit and dispatches callbacks to one active app. |
| Where does the glass effect come from? | [The lens routine](gui/liquid.inc) offsets samples from a small blurred wallpaper and adds edge highlights. |
| Why can the Dock reverse direction smoothly? | [The animation code](gui/motion.inc) preserves spring velocity when the hover target changes. Window transitions reuse snapshots until the animation finishes. |
| How does text stay small? | [The font generator](scripts/make-shell-type.py) packs coverage masks ahead of time. The [default CJK subset](scripts/builtin-cjk.py) covers the interface. |
| What happens on a 16-bit display? | [The presentation path](gui/main_linux.c) converts the 32-bit canvas to RGB565 while respecting the device’s row stride. |

[Read the architecture guide](docs/architecture-en.md) for the event loop, animation equations, buffer lifetimes and display fallback paths.

## What fits in memory?

In three cold boots of the **public preview**, the median idle memory estimate was **30.52 MB** (28.25–32.91 MB). Each QEMU guest had 256 MiB of RAM and a 1024 × 768, 16-bit framebuffer. We sampled five seconds after the first render log and calculated the difference between Linux’s `MemTotal` and `MemAvailable`. The GUI process itself reported a median resident size of 4,888 KiB.

The **development disk** uses a separate read-only system partition. That image occupies 94 MiB (98.57 MB) and one UEFI run reported 34.65 MB at idle. The public demo keeps its root filesystem in RAM. These figures describe different builds, and neither establishes a minimum RAM requirement.

[See raw readings, units and the reproduction procedure](docs/measurements.md).

<details>
<summary>Development build screenshot · power menu and glass controls</summary>

![The development build with a translucent power panel and separate Shut down, Reboot and Cancel controls](docs/desktop.png)

</details>

## What ships today

The preview includes the desktop, clock, calendar, file manager, reader and settings UI. The host preview uses simulated file data. The guest uses its temporary filesystem.

The repository also contains client code for Web, Wi-Fi and Bluetooth. Chromium, wireless firmware, companion services, the full manual and the persistent disk installer are outside this preview. A visible icon alone does not establish that its external runtime is present.

## Help test older PCs

The most useful reports include the display backend, resolution, color depth and exact steps. A working configuration is as useful as a failure. We are especially interested in color banding on RGB565 displays and pointer alignment when the logical and physical resolutions differ.

[Report a hardware result](https://github.com/fengraoyaoshi/HMH-OS/issues/new?template=hardware.md) · [Try a small experiment](CONTRIBUTING.md) · [Browse the source](gui/)

## License

Original HMH OS material is available under [MIT + NO CLAUDE (MITNC-1.0)](LICENSE). The license excludes specific parties. This is a source-available project. [Third-party components](THIRD_PARTY.md) retain their own licenses.

---

## 中文概要

HMH OS 是为老款 x86-64 电脑设计的轻量 Linux 桌面实验。界面由 C 语言软件渲染，通过 DRM/KMS 或 framebuffer 显示。运行 `make check` 可以生成桌面与时钟截图，准备好静态 BusyBox 和 Linux 内核后，还可以用 `make run` 启动 QEMU 体验版。

公开版在 256 MiB 内存、1024 × 768 分辨率的 QEMU 中冷启动三次，桌面空闲内存估算中位数为 30.52 MB。它使用内存文件系统，重启后数据会丢失，未打包 Chromium、无线固件和完整安装器。94 MiB 磁盘镜像和 34.65 MB 空闲读数来自另一套开发版。欢迎提交老电脑实测记录。

[中文架构详解](docs/architecture.md) · [中文测量说明](docs/measurements-zh.md) · [反馈硬件兼容性](https://github.com/fengraoyaoshi/HMH-OS/issues/new?template=hardware.md)
