# 参与 HMH OS · Contributing

先看 [许可](LICENSE)。提交改动前请确认你有权按项目现有条款贡献代码，保留第三方声明。不要提交密码、设备序列号、固件、内核二进制、个人磁盘或真实浏览记录。

## 三个小实验

1. **检查鼠标坐标**。选择与屏幕比例不同的逻辑分辨率。在四角、Dock 图标和电源按钮处测试。记录实际命中位置、分辨率和黑边宽度。入口为 [main_linux.c](gui/main_linux.c)。
2. **比较色深**。用相同壁纸分别观察 RGB565 和 32 位画面，说明哪些位置出现明显色带。若改动颜色转换，请附同一分辨率下的前后截图，避免扩大整屏缓存。
3. **检查内存回落**。按 [测量说明](docs/measurements.md) 采样，连续打开和关闭时钟十次，再等五秒比较 RSS。注意区分暂时的快照开销和持续增长。

## 提交改动

- 一次修改聚焦一个问题。写明复现步骤、预期结果和实测结果。
- 运行 `make check`。涉及启动、设备或输入时，另做一次隔离虚拟机测试。
- 图形变更注明语言、逻辑分辨率和色深。不要用固定整图哈希判断按当前日期绘制的时钟。
- 反馈硬件时使用 [测试记录模板](.github/ISSUE_TEMPLATE/hardware.md)。无须修改主机分区。

## English

Run `make check` on x86-64 Linux. For display or boot changes, also exercise the guest in isolation. Attach before/after screenshots at the same resolution, describe the backend and distinguish emulation from real hardware. Please keep reports free of identifying information and only contribute code you have permission to share under the applicable license.
