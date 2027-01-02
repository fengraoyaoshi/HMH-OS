# HMH OS

A small x86-64 Linux desktop with a software compositor, glass controls and a window manager written in C. Boot it from a single live ISO or render the desktop to a file on Linux.

**[Download 0.3.6 for x86-64](https://github.com/fengraoyaoshi/HMH-OS/releases/download/v0.3.6/HMH-OS-0.3.6-x86_64.iso)** · [Checksums and sources](https://github.com/fengraoyaoshi/HMH-OS/releases/tag/v0.3.6) · [Architecture](docs/architecture-en.md) · [中文概要](#中文概要)

![HMH OS live desktop with Clock, Calendar, Files, Reader, Settings, Apps, Downloads and a compact Dock](docs/desktop.png)

## Power at the left end of the Dock

Select **H** to shut down or restart. Press **Esc** or click outside to dismiss the menu. In fullscreen, move the pointer to the bottom edge, then choose **H → Exit fullscreen**. The menu follows the H button as background apps expand the Dock.

![The H button and power menu on the live desktop](docs/power.png)

## Start with the desktop

Double-click **readme.txt** to open the bilingual quick start in Reader. Close or minimize the windows and press the **backtick key** (`` ` ``, below Esc on a US keyboard) to open **Command**. Try `pwd`, `ls /data` or `uname -a`. The key keeps its usual meaning in other apps.

![BusyBox running in Command on the live desktop](docs/command.png)

Command launches BusyBox sh on a local pseudo-terminal as UID 1000 in `/data/Documents`. Use the arrow keys for shell history, Ctrl+C to interrupt, Page Up and Page Down to review output and Alt+F4 to close. The 256-line buffer exists only while the window is open. This compact terminal supports basic ASCII commands and a subset of terminal control sequences. Use xterm from Apps for complex full-screen programs.

## Configure the desktop

The **System** page links to Display, Storage and Network. Check the badge in the upper right before saving work. With a data disk, the desktop remembers language, appearance, render size, frame limit and pointer settings across boots. A live session keeps changes until shutdown.

![System overview with disk space, network address and render resolution](docs/settings035.png)

Press **P** inside Settings. Left and Right adjust relative mouse speed from 50% to 200%, **C** changes cursor size, **R** reverses scrolling and **0** resets pointer preferences. Absolute tablet coordinates stay aligned in QEMU. Press **D** for display settings. On a new 2K VM, the desktop starts at native resolution. Saved settings take precedence on later boots.

The Linux event loop now waits on evdev, shell output and monotonic frame deadlines using `ppoll`. Relative motion keeps fractional counts per device. A batch of adjacent movement reports updates the pointer before any click or scroll is delivered. The compositor keeps a clipped background patch for both cursor sizes.

## Find an app by what it does

Open **Apps**, press **F2** and type `word processor` or `libreoffice`. Press **Enter** to search the signed Alpine package indexes. The first search downloads the indexes to your data disk. After that you can browse cached results offline. Choose **Installed** to see what you can open now.

![Searching for LibreOffice on an offline QEMU guest](docs/catalog.png)

## Install Writer and reopen a document after reboot

Open **Apps → LibreOffice Writer → Install**. The desktop fetches the signed Alpine Linux packages, resolves dependencies and shows progress. When **Open** appears, start Writer and save a document. After restarting, double-click the document in **Files**. The installed application and its profile stay on your data disk.

![LibreOffice Writer opening a saved ODT from Files in the offline QEMU guest](docs/writer.png)

- **Windows** — put the [launcher](https://github.com/fengraoyaoshi/HMH-OS/releases/download/v0.3.6/HMH-OS-0.3.6-Windows.exe) next to the ISO. Install 64-bit QEMU with GTK. The launcher creates a growing 4 GiB virtual disk once and reuses it across sessions.
- **Linux and other VM hosts** — start with the [blank QCOW2 disk](https://github.com/fengraoyaoshi/HMH-OS/releases/download/v0.3.6/HMH-OS-0.3.6-blank.qcow2). For USB or bare metal use a separate marked ext4 data volume. [Setup, backups and recovery](docs/apps.md#choose-your-data-volume).
- **Storage and compatibility** — check for **Saved on disk** in Apps. The ISO alone starts in RAM. The first Writer installation used about 1.5 GiB including fonts, dependencies and cache. The installer targets Alpine 3.22 x86_64. Windows applications, Android packages, DEB and RPM are unsupported.

![Writer and Calc installed alongside six more suggested applications](docs/apps.png)

**Upgrading from 0.3.3, 0.3.4 or 0.3.5?** Shut down the VM and back up `%LOCALAPPDATA%\HMH-OS\HMH-Data.qcow2`. Start the new launcher with its matching ISO. It will reuse the existing disk. Leave the blank disk images alone. [Install, recover space and manage running apps](docs/apps.md).

## Download files

Open **Downloads** from the Dock, enter a direct file URL and press **Enter**. To check connectivity without typing, click **Get release checksums** in the empty window. The wired network configures itself over DHCP. With the QEMU command below, the guest can use the host's connection even when the host uses Wi-Fi.

![Three transfers in HMH Downloads. One has finished, one is downloading and one is waiting](docs/downloads.png)

- Track bytes, speed and progress while you work in another window. Pause, resume or retry individual files. Closing Downloads leaves the queue running.
- Choose **Open folder** to inspect `/data/Downloads`. Completed transfers persist with a data disk. Choose **Install** on an Alpine `.apk` to start verification. Downloads never runs a file automatically.
- **On Windows**, put the optional [VM launcher](https://github.com/fengraoyaoshi/HMH-OS/releases/download/v0.3.6/HMH-OS-0.3.6-Windows.exe) beside the ISO. With 64-bit QEMU in `Program Files\qemu`, double-click the launcher, paste a URL and choose **Send link**. Review the link inside HMH OS, then click **Download**.

[Downloads guide and implementation](docs/downloads.md) · [Windows launcher source](tools/windows/Live.cs)

## Native 2K

On a 2560 × 1440 output, Auto now renders all 2560 × 1440 pixels. In 0.3.0, Auto could render at 1280 × 720 and then enlarge the result. On a 3840 × 2160 output, Auto still uses a 1920 × 1080 desktop.

Open **Settings → Display** to compare **Panel** (active output) with **Render** (desktop pixels). If Panel already shows 2560 × 1440, select **2K Native** for a 1:1 image. In 0.3.0 the same control is called **Native**. If Panel itself shows 1280 × 720, try the second boot entry. The firmware or graphics driver must offer the higher mode.

[See both resolution readings in the 2K VM](docs/qhd.png)

## Desktop features

- **Windows stay alive in the background.** Minimize an application to keep its state, use the extra task buttons to restore it, or press Alt+Tab. The Dock grows with the task list.
- **Fullscreen uses the whole screen.** Move the pointer to the bottom edge to slide the Dock into view. Leave the Dock to retract it.
- **Smaller updates during motion.** The compositor saves the area beneath a moving transition, redraws only affected icons and reuses a settled window when a drag begins. Settings can animate over other windows without repainting them.
- **The browser is a separate project.** The stock live system contains Clock, Calendar, Files, Reader, Downloads, Apps and Settings. Manual opens in Reader. [HMH-Wave](https://github.com/fengraoyaoshi/HMH-Wave) builds an optional browser edition in its own directory. The stock ISO includes neither Wave nor Chromium.

![Settings in front of Clock, with a running task in the Dock](docs/settings-stack.png)

## Boot the QEMU demo

Download the ISO and `SHA256SUMS` from the same release. Check the digest before booting. On Windows use `Get-FileHash .\HMH-OS-0.3.6-x86_64.iso -Algorithm SHA256`. On Linux run the following commands in the download directory.

```sh
sha256sum -c --ignore-missing SHA256SUMS
qemu-system-x86_64 -m 512M -smp 2 -nic user,model=virtio-net-pci -vga virtio \
  -device virtio-tablet-pci -boot d -cdrom HMH-OS-0.3.6-x86_64.iso
```

This command starts a RAM-only live preview. It starts without a disk, does not install itself, and loses session files on shutdown. Leave valuable writable disks detached. The desktop runs as root. Use an isolated VM. The first menu entry requests 2K on QEMU VirtIO. To advertise QHD explicitly, replace `-vga virtio` with `-vga none -device virtio-vga,xres=2560,yres=1440`. The second entry also requests 2K on supported physical DRM outputs. Use **Compatibility display** if the screen stays blank.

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
| Search packages or install the exact name | F2, then Enter or Ctrl+Enter |
| Switch Linux windows or toggle maximization | Ctrl+F9 or Ctrl+F10 |
| Return from a Linux program to Apps | Ctrl+F12 |
| Keyboard pointer | F8 |

## Build and test

The host preview requires a C compiler, GNU make, Python 3 and libjpeg development files. On Debian or Ubuntu install `build-essential python3 libjpeg-dev`.

```sh
make -j2 check desktop-test compose-test
# The preview writes build/home.ppm and build/clock.ppm.
make -j2 ASM=0 check desktop-test
```

For a live ISO, add Go 1.22 or later, a CA certificate bundle, a static libjpeg archive, Alpine apk-tools-static, musl X11 and Xtst development files, cpio, gzip, GRUB tools and modules for both platforms, xorriso and mtools. Supply a compatible x86-64 kernel and a static BusyBox with init, sh and applet installation enabled. The [release build guide](docs/build-live.md) describes the source bundle and exact configuration.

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

点击任务栏最左侧的 **H** 可关机或重启。按 **Esc** 或点击菜单外部即可取消。全屏时，把鼠标移到屏幕底边，选择 **H → 退出全屏**。

![中文版全屏电源菜单](docs/power-zh.png)

双击桌面的 **readme.txt** 查看快速入门。关闭或最小化所有窗口后，按 Esc 下方的反引号键打开 **Command**。它使用普通用户身份运行 BusyBox，默认目录为 `/data/Documents`。按 Ctrl+C 中断当前命令，按 Alt+F4 关闭。终端主要支持 ASCII 文本。

在设置中按 **P** 打开指针页面，用左右键调整鼠标速度，按 C 放大光标，按 R 反向滚动，按 0 恢复默认。按 **D** 调节渲染尺寸和帧率。有数据盘时，重启会恢复这些设置和外观。

HMH OS 是一个基于 Linux 的轻量桌面实验。0.3.6 提供可启动的 x86-64 [Live ISO](https://github.com/fengraoyaoshi/HMH-OS/releases/tag/v0.3.6)，支持窗口堆叠、后台保活、最小化、动态任务栏和触底呼出的全屏 Dock。[Wave](https://github.com/fengraoyaoshi/HMH-Wave) 已独立，默认镜像不含浏览器。

**从 Dock 打开「应用」**，在 LibreOffice Writer 旁点击「安装」。看到「已启用持久化」时，应用、用户配置、已完成的下载和文档会保存在数据盘上。首次安装 Writer 含依赖和缓存约占 1.5 GiB。文档保存到 Documents 后，重启即可从「文件」打开。[虚拟机与实体机数据盘说明](docs/apps.md#中文概要)。

按 **F2** 输入软件包名或英文关键词，回车搜索。下载中可以取消，失败后按 **F5** 重试。按 **Ctrl+F9** 切换 Linux 窗口，**Ctrl+F10** 最大化，**Ctrl+F12** 返回应用列表。卸载前先保存文档，再结束会话。Windows 从 0.3.3 升级时只需更换启动器和 ISO，请保留原有数据盘。

**从 Dock 打开「下载」**，输入文件直链，按回车开始。支持后台排队、进度与速度显示、暂停、重试和有条件的断点续传。下载目录为 `/data/Downloads`。支持在完成后点「安装」处理 Alpine 3.22 x86_64 官方签名软件包，不支持安卓 APK、DEB 或 RPM。Windows 用户可以把[可选启动器](https://github.com/fengraoyaoshi/HMH-OS/releases/download/v0.3.6/HMH-OS-0.3.6-Windows.exe)放在 ISO 旁边，安装好 64 位 QEMU 后双击启动器，粘贴并发送链接，在虚拟机内确认下载。

![下载管理器](docs/downloads-zh.png)

0.3.1 修复了 2K 屏幕在自动模式下只按 1280×720 绘制的问题。打开「设置 → 显示」，确认输出和渲染分辨率均为 2560×1440。旧版用户若输出已是 2K，可直接选「原生」。若输出本身只有 1280×720，请尝试新版启动菜单第二项，能否切到 2K 取决于固件或驱动提供的模式。

建议先用虚拟机体验。启动器会自动创建并复用 4 GiB 的虚拟数据盘。单独启动 ISO 且没有专用数据盘时，关机后临时文件会消失。有线网卡默认使用 DHCP，公开镜像未打包无线固件和 Wi-Fi 连接服务。写入 U 盘会覆盖目标盘，请事先备份并核对盘符。可查看[中文架构说明](docs/architecture.md)和[构建指南](docs/build-live.md)。
