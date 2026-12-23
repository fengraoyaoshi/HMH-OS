# 来源与许可范围

仓库根目录的 [MITNC-1.0](LICENSE) 适用于项目原创部分。采用 [the-shop/mitnc](https://github.com/the-shop/mitnc) 的模板，使用项目作者集体署名。自定义 SPDX 标识为 `LicenseRef-MITNC-1.0`。

| 组件 | 仓库中的内容 | 许可或来源 |
| --- | --- | --- |
| Noto Sans SC | `gui/shell_type.inc`、`gui/ui_type.inc` 中的字形数据及从它们生成的字形 | [SIL OFL 1.1](gui/OFL.txt) · [Google Fonts](https://github.com/google/fonts/tree/main/ofl/notosanssc) |
| Linux | 仅提供构建配置，未捆绑内核源码或二进制 | [Linux COPYING](https://github.com/torvalds/linux/blob/master/COPYING) |
| BusyBox | 由构建者提供，未捆绑 | [BusyBox License](https://busybox.net/license.html) |
| libjpeg-turbo | 由构建环境提供 | [上游许可说明](https://github.com/libjpeg-turbo/libjpeg-turbo/blob/main/LICENSE.md) |
| GNU Unifont | 可选的本地转换脚本，未分发上游字库 | [GNU Unifont](https://unifoundry.com/unifont/) |

默认 `make` 从仓库内的 Noto 字形生成界面需要的中文字形索引。扩展中文字库可用 `python3 scripts/make-cjk-font.py /path/to/unifont-16.0.04.tar.gz`。重新生成 Noto 字形请安装 Pillow 并执行 `python3 scripts/make-shell-type.py /path/to/NotoSansSC-VF.ttf`。

发布自己编译的镜像前请单独核对所包含的内核、BusyBox、字体、静态库和固件的许可及对应源码要求。
