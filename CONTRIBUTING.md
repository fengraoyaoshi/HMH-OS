# Contributing to HMH OS

A useful first contribution is a hardware report that another person can repeat. A successful boot on an unusual display adapter is worth documenting, especially if you can include the backend, bit depth and resolution.

[Report a configuration](https://github.com/fengraoyaoshi/HMH-OS/issues/new?template=hardware.md) · [Build the demo](README.md#boot-the-qemu-demo) · [Read the renderer](docs/architecture-en.md)

## Three experiments to try

### 1. Check where a click lands

Choose a logical resolution with a different aspect ratio from the physical display. Move the pointer to each corner, then try the Dock and power button. Include the physical mode, logical size, black bar widths and where the pointer landed. Start in [main_linux.c](gui/main_linux.c) if you want to follow the coordinate transform.

### 2. Compare gradients at two color depths

Keep the same wallpaper and resolution. Capture a 16-bit RGB565 frame and a 32-bit frame. Mark where color banding becomes distracting. For a proposed change to the conversion code, include the same region before and after and note any new buffer allocations.

### 3. Track memory after closing a window

Record the desktop process RSS, open and close Clock ten times, then wait five seconds and repeat the measurement. Compare it to a control run that stays idle for the same duration. A temporary peak during animation and an upward trend across cycles have different causes. See the [measurement procedure](docs/measurements.md).

## Before submitting a change

- Keep the patch focused. Describe how to reproduce the issue, what you expected and what you observed.
- Run `make check desktop-test` with the default assembly path and again with `ASM=0`. See [the comparison procedure](docs/performance.md).
- For browser patches, run `make browser-test paint-test`. For network or playlist changes, include `make http-extended` with the FFmpeg CLI available. For rate or clock changes, run `make rate-test`. Use the bundled nonmusical calibration material.
- Test boot, input and display changes in an isolated guest as well. Include a minimal page for layout issues. A trace from the I overlay helps distinguish decoding from drawing.
- For visual changes include the language, resolution, color depth and screenshots. Clock and Calendar depend on the current date and time, so a fixed image hash is a poor regression test.
- Only contribute work you can share under the [applicable terms](LICENSE). Preserve [third-party notices](THIRD_PARTY.md).
- Remove account names, serial numbers, MAC addresses, SSIDs and credentials from logs. Leave firmware, disk images and kernel binaries out of patches.

## 中文概要

欢迎用中文或英文提交硬件记录。请说明版本、启动方式、分辨率、色深和复现步骤，先删除日志中的个人信息。提交代码前运行 `make check`，涉及启动和输入的改动还需在隔离虚拟机中测试。[硬件反馈模板](.github/ISSUE_TEMPLATE/hardware.md)
