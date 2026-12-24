# Measuring the desktop and Wave

[Home](../README.md) · [Frame pipeline](architecture-en.md) · [Browser design](wave.md) · [Reproduce the tests](#reproduce-the-tests)

The measurements below are development runs in QEMU 11.1 on a Core i9-13900F with Windows Hypervisor Platform acceleration. The compiler ran in an x86-64 Alpine 3.22 guest. The guest did not have a physical GPU or sound card. The per-loop benchmarks, full desktop replay and movie presentation tests answer different questions.

## Which work moved to assembly?

The Linux kernel, drivers and window policy keep their existing implementations. Small hot loops have a C reference and a hand-written System V x86-64 implementation using SSE2. Their callers handle short spans and tails. The build switch `ASM=0` selects the C implementations for these loops. Third-party codec libraries have their own CPU dispatch.

| Code | Work |
| --- | --- |
| [rows_x86.S](../gui/rows_x86.S) | Eleven entry points cover tint, crossfade, RGB565 packing and expansion, horizontal resampling, vertical interpolation and composition, BGR24 packing, glyph coverage, limited-range YUV420 conversion, 2× scanout and linear gradients. |
| [gain_x86.S](../media/gain_x86.S) | Scale signed PCM samples by the volume setting. |
| [orient_x86.S](../media/orient_x86.S) | Transpose image tiles for rotated video. |
| [tempo_x86.S](../media/tempo_x86.S) | Accumulate a signed correlation score when matching audio windows at non-unit playback speeds. |

### Desktop replay

[The replay](../tests/desktop.c) drives the GUI through 206 steps at 1024 × 640. It fixes the visible clock, sends pointer and timer events and runs transitions, including a trip to the power menu. It measures time in `gui_frame`. It excludes event dispatch, verification, the framebuffer driver and display refresh. Every step checks whether the pixels can be reconstructed from the reported damage, then emits a frame hash.

For the historical comparison we matched the older desktop label, icon accent and tooltip in the test copies. This isolated rendering work from the visible change to Wave. Each trial compared all three traces byte for byte. Execution order alternated between trials. The release build keeps the new Wave name and has its own C versus SSE2 comparison.

| Renderer | Trial 1 | Trial 2 | Trial 3 | Trial 4 | Trial 5 | Median drawing time |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Earlier C desktop | 1,213.7 | 1,244.2 | 1,266.5 | 1,266.4 | 1,177.7 | **1,244.2 ms** |
| New algorithms, C | 727.1 | 774.3 | 773.6 | 806.9 | 762.0 | **773.6 ms** |
| New algorithms, SSE2 | 725.0 | 827.9 | 668.6 | 649.4 | 660.7 | **668.6 ms** |

The full change reduced median drawing time by **46.3%**. Enabling assembly in the new renderer reduced it by **13.6%** relative to the new C median. The new renderer handled 34 steps by updating only the old and new cursor rectangles. These totals cannot predict monitor frame rate.

### Redrawing a movie

At 1024 × 768, 240 software redraws of a 600 × 383 video area took 122 ms with clipping and 901 ms with whole-window redraws in one SSE2 run. The paint test compares 36 partial compositions with the full window manager and exercises 12 native fullscreen frames, black bars, controls and restoration of the desktop.

[Scanout](../gui/scanout.c) records damage separately for each output buffer. A buffer skipped for one update still owes that update on its next presentation. When the damage list overflows, the next use repairs the full buffer. The test covers 5,760 combinations of buffer rotation, depth and scaling.

An optional fullscreen path draws directly into a matching XRGB KMS back buffer when the driver reports no preference for shadow rendering. The next ordinary desktop frame requires a full repair. Set `HMH_SHADOW=1` in the GUI environment to force the shadow path during comparisons.

### Selected microbenchmarks

These single runs use 1280 × 800 buffers. A loop's throughput is only one part of frame time. The workload, memory hierarchy, compiler and VM scheduling matter.

| Operation | C, ms/pass | SSE2, ms/pass |
| --- | ---: | ---: |
| Solid tint | 2.306 | 0.256 |
| RGB565 packing | 1.210 | 0.294 |
| Glyph coverage | 3.494 | 0.584 |
| YUV420 conversion | 8.979 | 0.625 |
| Linear gradient | 1.759 | 0.535 |

The numeric tests exercise all 16,777,216 single-channel alpha combinations, 33,554,432 YCbCr inputs across two matrices and all 65,536 signed 16-bit PCM samples at 101 volume levels. Other tests cover narrow and odd spans, aliasing, guard bytes, rotated images, negative strides and different audio packet boundaries. A concurrent queue test transfers 16,384 frames through two- and three-slot layouts.

## Video, sound and streaming

The bundled [movie](../assets/wave/ripple.mp4) is a six-second 640 × 360, 30 fps H.264/AAC stereo calibration clip. The separate [Opus file](../assets/wave/channels.opus) plays the same left, right and center events. For end-to-end tests a QEMU Intel HDA output device recorded the ALSA stream at 48 kHz. We checked for distinct left, right and centered events in the resulting PCM. This tests routing through a virtual device. It cannot establish analog output quality or physical audio latency.

The rate test ran the full MP4 through the media worker with the ALSA null sink. All seven runs delivered all 180 frames to the test consumer. This test measures the player's clock. It does not include desktop composition.

| Speed | 0.5× | 0.75× | 1× | 1.25× | 1.5× | 1.75× | 2× |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Elapsed, ms | 12,049 | 8,038 | 6,043 | 4,828 | 4,032 | 3,467 | 3,024 |

The loopback HTTP test used **264 requests**, including 250 byte-range requests and four live playlist fetches in one run. It exercises progressive files, playlists, independent audio and video tracks, seek, redirects and resource limits. The extended test remuxes the local sample into clear MPEG-TS, fragmented MP4 and static DASH variants. Counts can vary with buffering.

### 1080p60 stress test

We upscaled the same short sample to 1920 × 1080 and doubled its frame rate. This is a simple, repetitive synthetic workload. It does not represent a high-motion game stream. A four-vCPU Q35 guest with 384 MiB, a RAM-backed development image, virtio-vga at 1920 × 1080 and an HDA device played it over local HTTP. We recorded the on-screen **I** counters after five consecutive fullscreen plays.

| Path | Pass 1 | Pass 2 | Pass 3 | Pass 4 | Pass 5 | Painted / decoded |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Shadow buffer | 360 | 360 | 360 | 360 | 360 | 1,800 / 1,800 |
| Native KMS back buffer | 359 | 360 | 360 | 360 | 360 | 1,799 / 1,800 |

Both inline passes painted 360 of 360 frames. The native path saves a full-frame copy under specific conditions. These runs show no steady frame-count advantage. A paint counter cannot measure scanout timing, physical display refresh, network jitter on a remote service or input latency. Wave lacks WebRTC, MSE and DRM support.

We repeated the test on the final 94 MiB disk with the same virtual display. Five fullscreen passes painted **359, 360, 360, 360 and 360** frames. The first pass reported one ALSA underrun and the others reported zero. In a separate run with concurrent guest tests, switching from inline to fullscreen during playback painted **353 of 360** frames with one underrun. These runs use different transitions and workloads, so they do not isolate a cause.

### A one-minute check

The test joined ten copies of the supplied movie and encoded a continuous AAC track from the same stereo calibration material. A 192 MiB preview guest fetched the file over local HTTP. In the earlier player, ALSA reported a different device start time at each of four checkpoints. With [bounded clock correction](../media/play_clock.h) the start time stayed constant at 1, 10, 30 and 53 seconds. The UI reported 1,800 painted frames, 1,800 decoded, 2,880,512 PCM frames submitted and zero write underruns.

We detected all 30 channel events in the QEMU HDA file. This particular WAV lasted 59.67 seconds. A separate test recorded PCM inside the guest with the ALSA file plugin feeding the same virtual card. The guest file held 11,522,048 bytes, exactly 2,880,512 stereo PCM16 frames. We found 30 distinct drop events. All 27 intervals between corresponding events in adjacent repetitions were exactly 288,000 samples per channel, or six seconds. The WAV backend has its own timing, so these results cannot certify sample-accurate synchronization at physical speakers. The test also runs a one-minute model of each of 91 playback-speed and clock-drift combinations in `make clock-test`.

The final 128 MiB BIOS disk guest also reported 1,800 of 1,800 frames with no skipped frames or reported PCM underruns. Its HDA recording contained 30 events and lasted 59.53 seconds. The guest's `/proc/asound` start timestamp stayed fixed across all four samples.

![Wave after a continuous one-minute HTTP playback with the decoded, painted, skipped, PCM and ALSA underrun counters visible](minute.png)

## Disk layout and memory

The compact development image is **98,566,144 bytes** (94 MiB, 98.57 decimal MB). It contains a 1 MiB boot area, 36 MiB FAT32 boot volume and 57 MiB read-only ext4 system volume. The optional writable data partition on a larger USB drive is additional. The open repository packages an initramfs and omits this disk layout, kernel binaries and device firmware.

### Final disk image

The three-run series below uses the disk with SHA-256 `530e038f91b1d9595b46cafb01b30be7568eeed6076b9988d8e6a0be169a9ccf`. The tests booted fresh QEMU snapshots and read the guest's serial console. Each 96 MiB run used standard VGA at 1024 × 768 RGB565. The playback sample came shortly after starting the included movie. The final column follows both the video and the separate Opus playback. [The raw CSV](wave-memory.csv) includes the original KiB counters.

| Trial | Desktop | Wave home | Playing MP4 | After closing Wave |
| --- | ---: | ---: | ---: | ---: |
| BIOS 1 | 24.28 | 34.36 | 37.98 | 27.86 |
| BIOS 2 | 23.94 | 35.41 | 37.26 | 27.57 |
| BIOS 3 | 23.96 | 35.62 | 37.15 | 27.56 |
| **Median, MiB** | **23.96** | **35.41** | **37.26** | **27.57** |

The final 256 MiB UEFI test with 1280 × 800 XRGB output recorded 32.90 MiB at idle and 46.93 MiB during playback. In the 96 MiB BIOS trials `MemTotal` was 51,760 KiB. The 40 MiB target is sensitive to both the memory accounting rule and the display path.

### Earlier comparisons

The values below are individual serial-console samples from compact disk builds during development. Divide `MemTotal − MemAvailable` from `/proc/meminfo` by 1024 for MiB. The playback column shows a recorded sample during the clip. These are neither process RSS measurements nor high-water marks.

| Guest / display | Idle | Playback | Workload |
| --- | ---: | ---: | --- |
| 96 MiB BIOS, 1024 × 768 RGB565 | 24.04 MiB | 33.63 MiB | Bundled MP4 |
| 96 MiB BIOS, 1024 × 768 RGB565 | 24.93 MiB | 33.03 MiB | Short AV1 variant |
| 128 MiB virtio GPU, 1280 × 800 KMS | 39.54 MiB | 49.23 MiB | Bundled MP4 |
| 128 MiB virtio GPU, 1280 × 800 fbdev, `hmh.eco=1` | 30.96 MiB | 38.29 MiB | Bundled MP4 |
| Same low-memory setting, fullscreen controls | 30.54 MiB | 40.69 MiB | Fullscreen transition |

Linux reports `MemTotal` after reservations. For example, one 128 MiB boot reported only 84,428 KiB there. The machine must still provide the reserved memory. The RAM preview also retains files in memory. A 96 MiB guest can decline a 1080p decode to keep the desktop responsive. A 128 MiB UEFI test exhausted bootloader memory. Use at least 256 MiB for the UEFI demo and 384 MiB for RAM-based media tests. There is **no 40 MiB system-wide guarantee**.

We also tried a single-vCPU TCG PC with `-cpu Opteron_G1,-pni,-cx16`, 256 MiB, standard VGA and HDA. One boot of the final disk stopped during Linux IO-APIC timer initialization. Retrying the default entry worked. The GRUB **legacy timer** entry (`noapic`) also reached the desktop and played both MP4 and Opus. An earlier multiprocessor Q35 emulation had timer trouble too. These results cannot certify a real Athlon, motherboard or graphics card.

## Reproduce the tests

Start with the [build instructions](../README.md#try-it-on-linux). The first group needs no media libraries. The replay writes time to stderr and deterministic hashes to a separate file. Run the configurations in sequence in the same checkout.

```sh
make -j2 check desktop-test
cp build/replay.txt build/replay-sse2.txt
make -j2 ASM=0 check desktop-test
cmp build/replay-sse2.txt build/replay.txt
make ASM=1 bench
```

For the second group, install the Alpine dependencies in the [media build instructions](../README.md#build-the-media-edition), plus an FFmpeg command-line tool for the extended HTTP fixtures. The pinned build only makes the libraries.

```sh
make wave-deps
make -j3 browser-test paint-test
make rate-test
make http-test
make http-extended
# With KERNEL, BUSYBOX and QEMU installed
make guest-test
```

`make radio-test` redirects radio state and scan files into a temporary test directory and substitutes a fake launcher. It verifies late interface discovery, empty results, retry and repeated state reads under a 32-descriptor limit, without operating a real radio. The test runs as part of `make check`.

For the 1080p input, use a separate FFmpeg CLI with x264 support and the checked-in clip.

```sh
ffmpeg -i assets/wave/ripple.mp4 -vf scale=1920:1080:flags=lanczos,fps=60 \
  -c:v libx264 -crf 20 -g 60 -threads 3 -preset veryfast -c:a copy \
  -movflags +faststart build/fullhd.mp4
```

Serve only a directory of test files to your isolated guest. Play one inline pass, then five uninterrupted fullscreen passes. Record the frame counters, display configuration and any audio dropouts. Compare multiple trials on the same boot path with similar host load. The exact timings above are specific to the development machine.

## 中文概要

同样的 206 帧桌面回放，旧版、优化后纯 C、优化后 SSE2 的五次中位绘制时间为 1,244.2、773.6 和 668.6 毫秒。全套改动减少约 46.3% 的绘制时间，其中汇编相对优化后纯 C 减少约 13.6%。这个测试不包含显示刷新。

94 MiB 最终开发磁盘在 96 MiB BIOS 虚拟机上，按 `MemTotal − MemAvailable` 计算的三次启动中位数为桌面 23.96 MiB、播放内置样片 37.26 MiB。内核预留不在这个指标里，显存、分辨率、全屏切换和大页面均会改变占用。公开的内存启动包也有不同开销。

1080p60 用低复杂度样片放大并重复帧测试。五次全屏分别绘制了 1,800 和 1,799 帧，两个模式均解码 1,800 帧。虚拟声卡录音验证了左、右、中央声道。结果不能推断真实显示刷新率、实体硬件兼容性或云游戏表现。

最终磁盘另做了五次全屏连播，合计绘制 1,799 / 1,800 帧，首次出现一次音频欠载。并行运行其他虚拟机且在播放中切换全屏时，有一轮绘制 353 / 360 帧并出现一次欠载。模拟早期 Opteron 的默认启动遇到过一次 IO-APIC 定时器错误，重试默认项和改选 GRUB 的 legacy timer 均成功进入桌面并播放 MP4 和 Opus。
