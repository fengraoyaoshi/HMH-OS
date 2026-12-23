# Third-party materials

The project uses the [MITNC-1.0 license](LICENSE) from [the-shop/mitnc](https://github.com/the-shop/mitnc) for original HMH OS work. Its custom SPDX identifier is `LicenseRef-MITNC-1.0`.

| Component | What the repository includes | License or source |
| --- | --- | --- |
| Noto Sans SC | `gui/shell_type.inc` and `gui/ui_type.inc` contain glyph masks used to produce the UI fonts. | [SIL OFL 1.1](gui/OFL.txt) · [Google Fonts](https://github.com/google/fonts/tree/main/ofl/notosanssc) |
| Linux | Reference configuration only. Supply your own kernel. | [Linux COPYING](https://github.com/torvalds/linux/blob/master/COPYING) |
| BusyBox | Supply a static executable when packaging the guest. | [BusyBox License](https://busybox.net/license.html) |
| libjpeg-turbo | Provided by the build environment. | [Upstream licenses](https://github.com/libjpeg-turbo/libjpeg-turbo/blob/main/LICENSE.md) |
| GNU Unifont | Optional conversion script. The upstream font is distributed separately. | [GNU Unifont](https://unifoundry.com/unifont/) |

## Regenerating fonts

The default target builds a small CJK index from the Noto glyphs in this tree. To extend coverage locally, run `python3 scripts/make-cjk-font.py /path/to/unifont-16.0.04.tar.gz`. To regenerate the Noto masks, install Pillow and run `python3 scripts/make-shell-type.py /path/to/NotoSansSC-VF.ttf`.

Before distributing a guest image, review the terms and source distribution requirements of the kernel, BusyBox, fonts, statically linked libraries and any firmware you add.

## 中文概要

MITNC-1.0 适用于 HMH OS 原创部分。字形、内核、BusyBox 和第三方库保留各自许可。分发镜像前请单独核对相应条款和源码提供要求。
