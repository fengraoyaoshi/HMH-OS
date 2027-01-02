# Third-party materials

The [Apache License, Version 2.0](LICENSE) (SPDX identifier `Apache-2.0`) covers the original work of the [HMH OS authors](NOTICE). The third-party components listed below retain their own terms.

## Files included in this tree

| Component | Material | Source and notices |
| --- | --- | --- |
| Noto Sans SC | Desktop masks in `gui/shell_type.inc` and `gui/ui_type.inc`, shared text masks in `gui/text_masks.inc` and `assets/fonts/han.bin` | [Google Fonts](https://github.com/google/fonts/tree/main/ofl/notosanssc) · [SIL OFL 1.1](gui/OFL.txt) |
| Noto Naskh Arabic | Selected glyphs in `gui/text_masks.inc` | [Google Fonts](https://github.com/google/fonts/tree/main/ofl/notonaskharabic) · [SIL OFL 1.1](assets/licenses/noto-naskh/OFL.txt) |
| Linux 6.12.119 | Reference configuration and [optional virtio-gpu fix](configs/virtio-damage-6.12.119.patch). The patch includes the original driver notice. The bootable release includes the patched kernel. | [Linux COPYING](https://github.com/torvalds/linux/blob/master/COPYING) |
| Alpine apk-tools 2.14.15 | Static installer and package verification | [GPL-2.0-only](assets/licenses/apk-tools/LICENSE) · [Alpine public repository keys](assets/alpine-keys/) |
| OpenSSL 3.5.10 and zlib 1.4 | Linked into Alpine's apk.static | [OpenSSL](assets/licenses/openssl/LICENSE) · [zlib](assets/licenses/zlib/LICENSE) |
| Go 1.27.5 | Runtime and standard library linked into the download worker | [BSD notices](assets/licenses/go/) · [Go sources](https://go.dev/dl/) |
| Mozilla CA certificates | Alpine ca-certificates-bundle 20261020-r0 used by the HTTPS client | [Mozilla CA certificate program](https://www.mozilla.org/en-US/about/governance/policies/security-group/certs/) · [MPL 2.0](assets/licenses/mozilla/MPL-2.0.txt) |
| BusyBox 1.36.1 | Static shell, init and utilities | [GPL-2.0](assets/licenses/busybox/LICENSE) |
| GRUB 2.12-r7 | BIOS and UEFI bootloader, Alpine package | [GPL-3.0](assets/licenses/grub/COPYING) |
| musl 1.2.5 | C runtime for the static userspace | [Copyright notices](assets/licenses/musl/COPYRIGHT) |
| libjpeg-turbo 3.1.0 | JPEG support for the file viewer | [Notices](assets/licenses/libjpeg-turbo/LICENSE.md) · [IJG](assets/licenses/libjpeg-turbo/README.ijg) |

This software is based in part on the work of the Independent JPEG Group.

## Live release

The [0.3.5 release](https://github.com/fengraoyaoshi/HMH-OS/releases/tag/v0.3.5) includes a separate corresponding source archive with the kernel, BusyBox and GRUB inputs, configurations, Alpine patches and build instructions. The archive also provides the apk-tools, OpenSSL and zlib sources and Alpine recipes in `apk-static-inputs`. The X11 input helper loads libX11 and libXtst from the separately installed Linux environment. LibreOffice, its fonts, Xvfb, Openbox and other optional Alpine packages are downloaded on demand under their respective licenses. No installed application filesystem is distributed. The ISO contains the license texts under /licenses, including the [Linux terms](assets/licenses/linux/COPYING). The source checkout also includes the kernel configuration and optional display patch. The regular desktop does not require browser libraries.

## Rebuilding font data

The default preview generates its small CJK index from the checked-in desktop masks. For wider coverage use `python3 scripts/make-cjk-font.py /path/to/unifont-16.0.04.tar.gz`. To regenerate the Noto resources, install Pillow and supply the two variable fonts.

```sh
python3 scripts/make-shell-type.py /path/to/NotoSansSC-VF.ttf
python3 scripts/text-masks.py /path/to/NotoSansSC-VF.ttf /path/to/NotoNaskhArabic.ttf
python3 scripts/han.py /path/to/NotoSansSC-VF.ttf
```

| Font input | SHA-256 used for the atlas |
| --- | --- |
| Noto Sans SC | `a3041811a78c361b1de50f953c805e0244951c21c5bd412f7232ef0d899af0da` |
| Noto Naskh Arabic | `67b5a525a661b607971fbd3f96a81b89d3a768e74534fca84f18ac97e6fab72f` |

The desktop maps the separate Han atlas on demand. The rasterizer version can affect exact masks.

## 中文概要

原创代码使用 Apache-2.0。内核、引导器、BusyBox、字体和运行库保留各自许可。对应源码与配置随正式镜像在同一版本页面提供。
