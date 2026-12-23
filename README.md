# HMH OS

**一个面向 x86-64 老电脑的轻量 Linux 桌面实验。** 用 C 直接绘制窗口、图标和文字，通过 DRM/KMS 或 framebuffer 显示画面。首个公开版本提供桌面源码、无窗口预览工具和可在 QEMU 中启动的最小系统。

[![Desktop preview](https://github.com/fengraoyaoshi/HMH-OS/actions/workflows/preview.yml/badge.svg)](https://github.com/fengraoyaoshi/HMH-OS/actions/workflows/preview.yml) · [MITNC-1.0](LICENSE) · [第三方组件](THIRD_PARTY.md)

**[English guide](docs/architecture-en.md)** · **[渲染与启动详解](docs/architecture.md)** · **[内存测量与硬件验证](docs/measurements.md)** · [参与测试](CONTRIBUTING.md)

A tiny Linux desktop in C for older x86-64 PCs. Render it headlessly with `make check`, or boot it in an offline QEMU guest. No X server or Wayland compositor required.

![HMH OS 公开版在 QEMU 中启动后的桌面](docs/qemu.png)

## 从哪开始

| 你想做什么 | 入口 |
| --- | --- |
| 先看效果 | [时钟](docs/clock.png) · [开发版玻璃电源菜单](docs/desktop.png) |
| 在 Linux 上跑起来 | [生成两张桌面快照](#在-linux-上预览) · [启动虚拟机](#从源码启动) |
| 看懂每一帧 | [一次点击的完整路径](docs/architecture.md) · [输入和显示驱动](gui/main_linux.c) |
| 检查「不到 40 MB」的口径 | [开发版实测原始数值与复测方法](docs/measurements.md) |
| 有老电脑或不同的显示设备 | [提交硬件测试记录](https://github.com/fengraoyaoshi/HMH-OS/issues/new?template=hardware.md) |

## 三个值得看的地方

- [窗口和绘制](gui/gui.c) 实现圆角、文字混合和窗口合成。窗口只保留四角需要恢复的像素。
- [动画](gui/motion.inc) 用时间和速度计算 Dock 放大、窗口展开与收回。过渡结束后释放整屏缓存。
- [显示与输入](gui/main_linux.c) 负责 Linux 显示后端、键盘和鼠标。对照 [主机预览入口](gui/main_host.c) 可以在不启动虚拟机的情况下调试布局。

![时钟应用](docs/clock.png)

## 在 Linux 上预览

```sh
git clone https://github.com/fengraoyaoshi/HMH-OS.git
cd HMH-OS
```

需要 x86-64 Linux、C 编译器、GNU Make、Python 3 和 libjpeg 开发包。Debian 或 Ubuntu 可执行下列命令。

```sh
sudo apt install build-essential python3 libjpeg-dev
make check
```

检查会分别渲染桌面和时钟，验证图像大小、像素变化和两帧的差异。结果位于 `build/home.ppm` 和 `build/clock.ppm`。也可以单独预览日历。

```sh
./build/gui-host --app calendar --lang zh --w 1024 --h 768 --out build --snap calendar
```

## 从源码启动

建议在一次性 Alpine Linux 3.22 x86-64 虚拟机中构建。需要静态 libjpeg、静态 BusyBox、cpio、gzip 和 QEMU。另备一个支持 initramfs、VESA framebuffer、evdev 和串口的 x86-64 Linux 内核。开发时使用 Linux 6.12.119，配置见 [内核配置](configs/linux-6.12.119.config)。

```sh
apk add build-base linux-headers libjpeg-turbo-dev libjpeg-turbo-static python3 cpio gzip busybox-static qemu-system-x86_64
make run BUSYBOX=/bin/busybox.static KERNEL=/path/to/bzImage
```

将路径换成本机文件。若系统的 BusyBox 路径不同，使用 `apk info -L busybox-static` 查看。只打包时执行 `make initramfs BUSYBOX=/path/to/static-busybox`。启动脚本需要 BusyBox 的 init、sh、mount 和安装软链接功能。QEMU 默认分配 256 MiB 内存，无网络、无宿主机磁盘。

## 当前边界

公开预览版可启动桌面，运行时钟、日历、文件管理和阅读器等基础界面。文件保存在内存中，重启会丢失。串口可直接进入 root shell，仅用于隔离实验。请勿在生产环境或存有重要数据的设备上直接运行。

仓库包含 Web、Wi-Fi 和蓝牙前端代码。Chromium、无线固件、配套守护进程和完整安装器均未打包。这些入口在预览版中无法提供完整功能。

开发版另有一套双分区磁盘镜像，大小 98.57 MB。在分配 256 MiB 的 QEMU 中，UEFI 1280×800 空闲时按 MemTotal 减 MemAvailable 测得 34.65 MB。该值仅对应开发版的一次采样，未计入外置 Chromium，不能当作最低内存要求。公开版使用内存根文件系统，资源占用需单独测量。

![开发版电源菜单](docs/desktop.png)

## English overview

HMH OS is an experimental x86-64 Linux desktop written in C. It renders to DRM/KMS or a framebuffer. Use `make check` to render two PPM snapshots, or supply a static BusyBox and Linux kernel to boot the minimal, offline QEMU demo. The demo runs as root with volatile storage. It omits proprietary firmware, Chromium and the persistent disk installer.

## 参与项目

最需要的是能复现的硬件记录，尤其是 16 位色深下的渐变、非原生分辨率下的鼠标位置，以及关闭窗口后内存能否回落。[贡献指南](CONTRIBUTING.md) 里有三个可以直接动手的实验。如果项目帮你用上了旧电脑，欢迎点 Star，或把测试结果留给下一位使用同款硬件的人。

## 许可

项目原创部分采用 [MIT + NO CLAUDE（MITNC-1.0）](LICENSE)。该许可对特定主体设有限制，其他使用者可在条款范围内商用。项目按源码可用方式发布。上游组件各自保留原许可。
