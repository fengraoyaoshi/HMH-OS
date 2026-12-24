# Third-party materials

[MITNC-1.0](LICENSE) from [the-shop/mitnc](https://github.com/the-shop/mitnc) applies to original HMH work. The custom identifier used here is `LicenseRef-MITNC-1.0`. The components below retain their own terms.

## Files included in this tree

| Component | Material | Source and notices |
| --- | --- | --- |
| Noto Sans SC | Desktop masks in `gui/shell_type.inc` and `gui/ui_type.inc`, Wave metrics and coverage in `gui/wave_type.inc` and `assets/fonts/wave-han.bin` | [Google Fonts](https://github.com/google/fonts/tree/main/ofl/notosanssc) · [SIL OFL 1.1](gui/OFL.txt) |
| Noto Naskh Arabic | Selected glyphs in `gui/wave_type.inc` | [Google Fonts](https://github.com/google/fonts/tree/main/ofl/notonaskharabic) · [SIL OFL 1.1](assets/licenses/noto-naskh/OFL.txt) |
| Linux 6.12.119 | Reference configuration in `configs/`. Supply a kernel binary for the guest. | [Linux COPYING](https://github.com/torvalds/linux/blob/master/COPYING) |
| License texts | Copies used by the media packager | [FFmpeg](assets/licenses/ffmpeg/COPYING.LGPLv2.1) · [QuickJS](assets/licenses/quickjs/LICENSE) · [dav1d](assets/licenses/dav1d/COPYING) |

The calibration film, poster, stereo audio test, vector illustration, example pages and subtitles under [assets/wave](assets/wave/) were prepared for this project. The six-second film uses programmatically drawn frames. The nonmusical drop sound was generated with the Sound plugin, timed and panned left, right and center. The Opus file exposes the same test without video. The [desktop tour](docs/tour.mp4) records a QEMU session of this system. Its audio is the corresponding HDA capture aligned to the screen recording with one fixed offset.

## External build inputs

The repository provides build recipes. The media packager links libraries or copies runtime files from an Alpine build environment. Review the actual package versions and license texts in that environment when preparing a distribution.

| Component | How it is used | Upstream |
| --- | --- | --- |
| FFmpeg 8.1.4 | The [minimal configuration](scripts/ffmpeg-min.sh) builds shared libraries. The worker links libavformat, libavcodec, libavutil, libswscale and libswresample. | [Source archive](https://ffmpeg.org/releases/ffmpeg-8.1.4.tar.xz) · [LGPL 2.1](assets/licenses/ffmpeg/COPYING.LGPLv2.1) |
| dav1d | AV1 decoding, installed as a system library. The included notice comes from 1.5.1. | [BSD notice](https://github.com/videolan/dav1d/blob/1.5.1/COPYING) |
| QuickJS 2026-06-04 | Static interpreter library linked into `hmh-js`. The page API adapter in `js/dom.js` belongs to Wave. | [Source archive](https://bellard.org/quickjs/quickjs-2026-06-04.tar.xz) · [MIT](assets/licenses/quickjs/LICENSE) |
| curl, TLS libraries and CA bundle | HTTP, certificate verification and trust roots from the build environment | [curl license](https://curl.se/docs/copyright.html) · [Alpine packages](https://pkgs.alpinelinux.org/) |
| ALSA lib | PCM output, mixer initialization and configuration data | [ALSA project](https://www.alsa-project.org/) · [COPYING](https://github.com/alsa-project/alsa-lib/blob/master/COPYING) |
| libjpeg-turbo | JPEG support in the desktop | [Licenses](https://github.com/libjpeg-turbo/libjpeg-turbo/blob/main/LICENSE.md) |
| BusyBox | User-supplied static executable for initramfs | [BusyBox license](https://busybox.net/license.html) |
| GNU Unifont | Optional desktop font conversion path, upstream archive supplied separately | [GNU Unifont](https://unifoundry.com/unifont/) |

[wave-deps.sh](scripts/wave-deps.sh) and [quickjs-mini.sh](scripts/quickjs-mini.sh) pin the two source archives by SHA-256. [install-wave.sh](scripts/install-wave.sh) stages the worker, its shared dependencies and the included notices. A packaged guest also contains the C runtime, compression libraries and transitive dependencies. The short list above is a development guide. Check license, notice, source and relinking requirements for the actual binaries, fonts and firmware before redistributing an image.

## Rebuilding font data

The default preview generates its small CJK index from the checked-in desktop masks. For wider coverage use `python3 scripts/make-cjk-font.py /path/to/unifont-16.0.04.tar.gz`. To regenerate the Noto resources, install Pillow and supply the two variable fonts.

```sh
python3 scripts/make-shell-type.py /path/to/NotoSansSC-VF.ttf
python3 scripts/wave-type.py /path/to/NotoSansSC-VF.ttf /path/to/NotoNaskhArabic.ttf
python3 scripts/wave-cjk.py /path/to/NotoSansSC-VF.ttf
```

| Font input | SHA-256 used for Wave |
| --- | --- |
| Noto Sans SC | `a3041811a78c361b1de50f953c805e0244951c21c5bd412f7232ef0d899af0da` |
| Noto Naskh Arabic | `67b5a525a661b607971fbd3f96a81b89d3a768e74534fca84f18ac97e6fab72f` |

The Han atlas is a separate 2-bit file. `wave-type.py` also generates the joining table and reads labels from the browser code. Run it after adding a control that needs a new character. The rasterizer version can affect exact masks.

## 中文概要

MITNC-1.0 适用于 HMH 的原创部分。字体、内核、BusyBox、QuickJS、FFmpeg、dav1d 和系统共享库保留各自许可。示例视频使用程序绘制的画面和 Sound 生成的水滴音效，按左、右、中测试声道。构建脚本会校验 FFmpeg 和 QuickJS 源码包。分发镜像前请按实际二进制、字体和固件核对许可、源码与声明要求。
