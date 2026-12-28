# Measuring the desktop

[Home](../README.md) · [Frame pipeline](architecture-en.md) · [Browser design](https://github.com/fengraoyaoshi/HMH-Wave/blob/main/docs/wave.md) · [Reproduce the tests](#reproduce-the-tests)

The measurements below are development runs in QEMU 11.1 on a Core i9-13900F with Windows Hypervisor Platform acceleration. The compiler ran in an x86-64 Alpine 3.22 guest. The guest did not have a physical GPU or sound card. These development runs predate the project split. The stock 0.3.0 image has one fewer pinned icon and does not ship the media workers.

## Which work moved to assembly?

The window policy is written in C. The local VM can use the optional virtio-gpu patch below. Small hot loops have a C reference and a hand-written System V x86-64 implementation using SSE2. Their callers handle short spans and tails. The build switch `ASM=0` selects the C implementations for these loops. Third-party codec libraries have their own CPU dispatch.

| Code | Work |
| --- | --- |
| [rows_x86.S](../gui/rows_x86.S) | Eleven entry points cover tint, crossfade, RGB565 packing and expansion, horizontal resampling, vertical interpolation and composition, BGR24 packing, glyph coverage, limited-range YUV420 conversion, 2× scanout and linear gradients. |

### 2560 × 1440 composition and damage replay

Run `make compose-test` to replay 1,016 steps with a fixed wall clock. [The test](../tests/compose.c) applies only the announced rectangles to a separate display buffer and compares every pixel against the RAM canvas after each draw. An unannounced change fails the test. A second run forces a redraw at pickup and compares the digests with the cached path. The digests in `build/compose.txt` sample the image every step and cover every pixel every fifth step. To time composition without display reconstruction, use `TZ=UTC ./build/compose-test` from the repository root.

Before separating the projects, three alternating runs of the previous and optimized desktop produced the following median elapsed times. Each row covers the entire named phase of the same replay. The test uses a 10 ms simulated clock increment and times only the call to `gui_frame`. The output excludes host presentation and input latency.

| Phase | Draws | Previous (ms) | Optimized (ms) | Full draws before → after |
| --- | ---: | ---: | ---: | ---: |
| Desktop icons | 126 | 1249.37 | 534.31 | 126 → 1 |
| Dock sweep | 128 | 282.76 | 246.08 | 0 → 0 |
| Open Clock and Calendar | 54 | 799.81 | 195.66 | 54 → 4 |
| Two minimize and restore cycles | 98 | 1956.17 | 391.43 | 98 → 8 |
| Pick up Calendar by its title | 1 | 36.60 | 24.06 | 1 → 1 |
| Drag and release | 101 | 71.52 | 67.48 | 1 → 1 |
| Two Settings page transitions above both windows | 72 | 2949.03 | 631.42 | 72 → 2 |

The [compositor](../gui/compose.inc) restores the previous window footprint before each zoom step. The source and the temporary background together use at most one screen of pixel storage. Larger windows fall back to regular composition with just a source image. Settings can repaint its opaque client independently when the scene is stable. A moving window reuses its settled pixels at pickup, excludes its outer shadow, and returns to ordinary composition on release. The existing continuous drag path performed about the same in both builds.

### Desktop replay

[The replay](../tests/desktop.c) drives the GUI through 206 steps at 1024 × 640. It fixes the visible clock, sends pointer and timer events and runs transitions, including a trip to the power menu. It measures time in `gui_frame`. It excludes event dispatch, verification, the framebuffer driver and display refresh. Every step checks whether the pixels can be reconstructed from the reported damage, then emits a frame hash.

## Reproduce the tests

```sh
make -j2 check desktop-test compose-test
cp build/replay.txt build/replay-sse2.txt
make -j2 ASM=0 check desktop-test
cmp build/replay-sse2.txt build/replay.txt
make bench
```

The desktop and display tests use fixed inputs. Host load affects timings. [Wave](https://github.com/fengraoyaoshi/HMH-Wave) maintains the media and script tests.

## Virtual display test

For Linux 6.12.119 the [virtio-gpu patch](../configs/virtio-damage-6.12.119.patch) recomputes the decision to ignore damage rectangles on each atomic update. Changing the backing framebuffer still requires a full upload. When the backing framebuffer stays the same, the driver can forward the requested region. A successful dirty-framebuffer ioctl alone does not establish the transfer size.

To build a separate VM kernel from the matching Linux source archive, use an empty build directory and set `HMH` to the absolute path of this checkout. The Alpine build used GCC, musl headers, binutils, make, patch, flex, bison, perl, bc, xz, OpenSSL and libelf development headers.

```sh
tar xf linux-6.12.119.tar.xz
cd linux-6.12.119
cp "$HMH/configs/linux-6.12.119.config" .config
patch -p1 < "$HMH/configs/virtio-damage-6.12.119.patch"
make olddefconfig
make -j4 bzImage
```

Pass `arch/x86/boot/bzImage` to QEMU with `-kernel`. Add `-d trace:virtio_gpu_cmd_res_flush -D video.log` to check the actual rectangles received by QEMU. Move the pointer above a stationary window, then drag by the title bar. The log should show small pointer updates, larger moving-window regions and full updates when the scene is rebuilt. Run `make desktop-test` to check bounds, motion reversals and agreement between mapped and buffered rendering.

For host measurements, keep the guest at 2560×1440 and the client area at the same size across runs. Inject absolute positions along a triangular path at up to 120 reports per second for four seconds. Record how often a horizontal line through the moving window changes on the host. In a separate step test, time the interval from sending each input to observing the new position on the host. Report the sample count, median and 95th percentile. These measurements include the VM and host display software. They do not measure the physical mouse, scanout or light emitted by the panel.
