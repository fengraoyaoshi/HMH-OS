# HMH OS

A small x86-64 Linux desktop with a software compositor, glass controls and a window manager written in C. Boot it from a single live ISO or render the desktop to a file on Linux.

**[Download 0.3.2 for x86-64](https://github.com/fengraoyaoshi/HMH-OS/releases/download/v0.3.2/HMH-OS-0.3.2-x86_64.iso)** · [Checksums and sources](https://github.com/fengraoyaoshi/HMH-OS/releases/tag/v0.3.2) · [Architecture](docs/architecture-en.md) · [中文概要](#中文概要)

![HMH OS live desktop with Clock, Calendar, Files, Reader, Settings, Downloads and a compact Dock](docs/desktop.png)

## Download files in 0.3.2

Open **Downloads** from the Dock, enter a direct file URL and press **Enter**. To check connectivity without typing, click **Get release checksums** in the empty window. The wired network configures itself over DHCP. With the QEMU command below, the guest can use the host's connection even when the host uses Wi-Fi.

![Three transfers in HMH Downloads. One has finished, one is downloading and one is waiting](docs/downloads.png)

- Track bytes, speed and progress while you work in another window. Pause, resume or retry individual files. Closing Downloads leaves the queue running.
- Choose **Open folder** to inspect `/data/Downloads`. Files stay in RAM until restart. Downloads saves packages without installing or executing them.
- **On Windows**, put the optional [VM launcher](https://github.com/fengraoyaoshi/HMH-OS/releases/download/v0.3.2/HMH-OS-0.3.2-Windows.exe) beside the ISO. With 64-bit QEMU in `Program Files\qemu`, double-click the launcher, paste a URL and choose **Send link**. Review the link inside HMH OS, then click **Download**.

[Downloads guide and implementation](docs/downloads.md) · [Windows launcher source](tools/windows/Live.cs)

## Native 2K

On a 2560 × 1440 output, Auto now renders all 2560 × 1440 pixels. In 0.3.0, Auto could render at 1280 × 720 and then enlarge the result. On a 3840 × 2160 output, Auto still uses a 1920 × 1080 desktop.

Open **Settings → Display** to compare **Panel** (active output) with **Render** (desktop pixels). If Panel already shows 2560 × 1440, select **2K Native** for a 1:1 image. In 0.3.0 the same control is called **Native**. If Panel itself shows 1280 × 720, try the second boot entry. The firmware or graphics driver must offer the higher mode.

[See both resolution readings in the 2K VM](docs/qhd.png)

## Desktop features

- **Windows stay alive in the background.** Minimize an application to keep its state, use the extra task buttons to restore it, or press Alt+Tab. The Dock grows with the task list.
- **Fullscreen uses the whole screen.** Move the pointer to the bottom edge to slide the Dock into view. Leave the Dock to retract it.
- **Smaller updates during motion.** The compositor saves the area beneath a moving transition, redraws only affected icons and reuses a settled window when a drag begins. Settings can animate over other windows without repainting them.
- **The browser is a separate project.** The stock live system contains Clock, Calendar, Files, Reader, Downloads and Settings. Manual and Data are shortcuts. [HMH-Wave](https://github.com/fengraoyaoshi/HMH-Wave) builds an optional browser edition in its own directory. The stock ISO includes neither Wave nor Chromium.

![Settings in front of Clock, with a running task in the Dock](docs/settings-stack.png)

## Boot the QEMU demo

Download the ISO and `SHA256SUMS` from the same release. Check the digest before booting. On Windows use `Get-FileHash .\HMH-OS-0.3.2-x86_64.iso -Algorithm SHA256`. On Linux run the following commands in the download directory.

```sh
sha256sum -c --ignore-missing SHA256SUMS
qemu-system-x86_64 -m 512M -smp 2 -nic user,model=virtio-net-pci -vga virtio \
  -device virtio-tablet-pci -boot d -cdrom HMH-OS-0.3.2-x86_64.iso
```

This is a RAM-only live preview. It starts without a disk, does not install itself, and loses session files on shutdown. Leave valuable writable disks detached. The desktop runs as root. Use an isolated VM. The first menu entry requests 2K on QEMU VirtIO. To advertise QHD explicitly, replace `-vga virtio` with `-vga none -device virtio-vga,xres=2560,yres=1440`. The second entry also requests 2K on supported physical DRM outputs. Use **Compatibility display** if the screen stays blank.

The hybrid ISO supports BIOS and x86-64 UEFI with Secure Boot off. If writing to a spare USB drive, use raw image mode and verify the target first. This overwrites the selected drive. The public build uses the reference kernel and a minimal userspace. Wireless firmware, Wi-Fi connection services, Bluetooth utilities, persistent storage and proprietary graphics drivers are outside this live image. The kernel config alone does not establish hardware compatibility.

| Action | Input |
| --- | --- |
| Open a program | Double-click a desktop icon or click a pinned Dock icon |
| Move or maximize | Drag or double-click the title bar |
| Minimize | Alt+M, F9 or the amber control |
| Restore or switch | Click a task or press Alt+Tab |
| Fullscreen | F11, then Esc to leave |
| Close | Alt+F4 |
| Select the link or open the Downloads folder | Ctrl+L or Ctrl+O in Downloads |
| Keyboard pointer | F8 |

## Build and test

The host preview requires a C compiler, GNU make, Python 3 and libjpeg development files. On Debian or Ubuntu install `build-essential python3 libjpeg-dev`.

```sh
make -j2 check desktop-test compose-test
# The preview writes build/home.ppm and build/clock.ppm.
make -j2 ASM=0 check desktop-test
```

For a live ISO, add Go 1.22 or later, a CA certificate bundle, a static libjpeg archive, cpio, gzip, GRUB tools and modules for both platforms, xorriso and mtools. Supply a compatible x86-64 kernel and a static BusyBox with init, sh and applet installation enabled. The [release build guide](docs/build-live.md) describes the source bundle and exact configuration.

```sh
make -j4 iso KERNEL=/path/to/bzImage BUSYBOX=/path/to/busybox
# Output is build/hmh-os.iso
```

## Follow a frame

1. [Linux input](gui/linux_input.inc) turns evdev reports into pointer and key events. [The window manager](gui/windows.inc) tracks the foreground, the minimized set and the stacking order.
2. [Motion](gui/motion.inc) advances the springs using elapsed time. [The glass renderer](gui/liquid.inc) samples a reduced wallpaper blur, applies refraction near curved edges and caches the icon rasters at recently used sizes.
3. [Composition](gui/compose.inc) restores covered pixels, paints the next window position and reports damage. The cursor has a separate saved patch. [Scanout](gui/scanout.c) tracks changes across display buffers. The [optional kernel patch](configs/virtio-damage-6.12.119.patch) forwards small updates to VirtIO.
4. [The 2K replay](tests/compose.c) reconstructs the display from damage rectangles over 1,016 steps. It checks every drawn pixel and compares the cached pickup path with a forced redraw. [Performance notes](docs/performance.md) distinguish composition time from physical display latency.

[Contributing](CONTRIBUTING.md) · [Hardware reports](https://github.com/fengraoyaoshi/HMH-OS/issues/new?template=hardware.md) · [Apache-2.0](LICENSE) · [Third-party notices](THIRD_PARTY.md)

## 中文概要

HMH OS 是一个基于 Linux 的轻量桌面实验。0.3.2 提供可启动的 x86-64 [Live ISO](https://github.com/fengraoyaoshi/HMH-OS/releases/tag/v0.3.2)，支持窗口堆叠、后台保活、最小化、动态任务栏和触底呼出的全屏 Dock。[Wave](https://github.com/fengraoyaoshi/HMH-Wave) 已独立，默认镜像不含浏览器。

**从 Dock 打开「下载」**，输入文件直链，按回车开始。支持后台排队、进度与速度显示、暂停、重试和有条件的断点续传。下载文件保存在 `/data/Downloads`，重启后清空，不会自动安装。Windows 用户可以把[可选启动器](https://github.com/fengraoyaoshi/HMH-OS/releases/download/v0.3.2/HMH-OS-0.3.2-Windows.exe)放在 ISO 旁边，安装好 64 位 QEMU 后双击启动器，粘贴并发送链接，在虚拟机内确认下载。

![下载管理器](docs/downloads-zh.png)

0.3.1 修复了 2K 屏幕在自动模式下只按 1280×720 绘制的问题。打开「设置 → 显示」，确认输出和渲染分辨率均为 2560×1440。旧版用户若输出已是 2K，可直接选「原生」。若输出本身只有 1280×720，请尝试新版启动菜单第二项，能否切到 2K 取决于固件或驱动提供的模式。

建议先用虚拟机体验。系统运行在内存中，关机后文件会消失。有线网卡默认使用 DHCP，公开镜像未打包无线固件和 Wi-Fi 连接服务。写入 U 盘会覆盖目标盘，请事先备份并核对盘符。可查看[中文架构说明](docs/architecture.md)和[构建指南](docs/build-live.md)。
