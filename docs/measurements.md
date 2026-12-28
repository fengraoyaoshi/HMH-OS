# Memory, disk size and hardware testing

> Historical desktop-only baseline. The Wave build has a different memory profile. See [current results](https://github.com/fengraoyaoshi/HMH-OS/blob/723d538/docs/performance.md).


[Home](../README.md) · [Renderer design](architecture-en.md) · [Raw CSV](memory.csv)

## What does the public preview use?

Three independent cold boots produced a median **30.52 MB** estimate at the desktop. The guest had 256 MiB of RAM. Use the table to compare runs with the same boot path, resolution and timing.

| Phase | Boot 1 | Boot 2 | Boot 3 | Median | Median GUI VmRSS |
| --- | ---: | ---: | ---: | ---: | ---: |
| Desktop | 32.91 MB | 28.25 MB | 30.52 MB | 30.52 MB | 4,888 KiB |
| Clock open | 31.00 MB | 29.99 MB | 28.14 MB | 29.99 MB | 5,032 KiB |
| Clock closed | 27.48 MB | 26.12 MB | 26.45 MB | 26.45 MB | 5,032 KiB |

Why does the guest sometimes report less used memory after opening Clock? The system estimate includes everything happening in the guest during startup. Meanwhile, the GUI process grew by 144 KiB in each run. We sampled at successive times and did not run a time-matched control. These readings cannot isolate the memory cost of opening Clock or capture allocations that were freed before sampling.

### Reproduce the experiment

The public demo used Linux `6.12.119-hmh`, an x86-64 Q35 machine under QEMU TCG, two virtual CPUs, 256 MiB of RAM, standard VGA and a USB tablet. The guest reported `backend=fbdev` and `1024×768` at 16 bpp. The shell and desktop came from the [public preview sources](https://github.com/fengraoyaoshi/HMH-OS/tree/7a7d2c5).

Build the [initramfs](../README.md#boot-the-qemu-demo) first. The following invocation spells out the CPU and machine choices so they do not depend on local QEMU defaults. Substitute your kernel path.

```sh
qemu-system-x86_64 -accel tcg -machine q35 -cpu Opteron_G1,-pni,-cx16 \
  -smp 2 -m 256M -no-reboot -nic none -vga std \
  -device qemu-xhci -device usb-tablet -serial stdio \
  -kernel /path/to/bzImage -initrd build/rootfs.cpio.gz \
  -append 'console=ttyS0 console=tty0 vga=0x317 quiet'
```

1. When the serial console prints `gui: render`, press Enter to activate the guest shell. Take the first reading after five seconds.
2. Click Clock in the Dock. Wait five seconds and repeat the reading.
3. Close Clock. Wait five seconds and take the final reading.
4. Exit the VM and repeat twice from a cold boot. Keep all nine rows. Shorter or longer waits can materially affect the result.

Run these commands **inside the guest** for each reading.

```sh
head -3 /proc/meminfo
grep '^VmRSS' /proc/$(pidof hmh-gui)/status
```

### Check the arithmetic

Linux reports these values in units of 1,024 bytes. This page uses decimal MB for the system estimate and KiB for the process reading. In trial 1 at the desktop, `MemTotal` was 213,736 KiB and `MemAvailable` was 181,600 KiB.

```text
(213736 − 181600) × 1024 = 32,907,264 bytes = 32.91 MB
```

`MemAvailable` estimates how much memory can be made available to programs without swapping. Memory reserved before the kernel reports `MemTotal` is outside the calculation. Do not add process RSS to the system estimate. The guest also requires space to boot and decompress its root filesystem. A minimum bootable RAM figure would require a separate experiment.

Recompute all three medians from the [CSV](memory.csv) in the repository root.

```sh
python3 - <<'PY'
import csv, statistics
with open("docs/memory.csv", newline="") as f:
    rows = list(csv.DictReader(f))
for phase in ("home", "clock", "closed"):
    group = [r for r in rows if r["phase"] == phase]
    mb = [(int(r["mem_total_kib"]) - int(r["mem_available_kib"])) * 1024 / 1e6
          for r in group]
    print(phase, round(statistics.median(mb), 2), "MB")
PY
```

## Where the renderer spends memory

These are pixel capacities for a **1280 × 800** canvas. They exclude alignment, metadata, apps, fonts, driver buffers and temporary snapshots. A reserved static array may have fewer pages resident than its capacity suggests.

| Object | Calculation | Bytes |
| --- | --- | ---: |
| Full logical canvas | 1280 × 800 × 4 | 4,096,000 |
| Half-resolution wallpaper including interpolation boundary | 641 × 401 × 4 | 1,028,164 |
| Blurred wallpaper | 320 × 200 × 4 | 256,000 |
| Four saved corners | 4 × 15 × 15 × 4 | 3,600 |
| Pixel capacity of all icon cache slots | 8 × 3 × 112 × 112 × 4 | 1,204,224 |

Two full-size background images would take 8,192,000 bytes. The two sampled grids take 1,284,164 bytes. The tradeoff is visible on fine background detail. The procedural wallpaper mostly contains smooth gradients, which makes it a good candidate for interpolation.

## Separate development disk

The development image uses a 1 MiB boot and alignment area, a 43 MiB FAT32 partition and a 50 MiB read-only ext4 partition. Together they occupy **98,566,144 bytes**. The boot archive contains early firmware and tools. The loader checks the system volume against a SHA-256 digest before mounting it and discards early copies. That check detects mismatched partitions. It does not authenticate the boot chain.

These are single observations using four virtual CPUs, 256 MiB of RAM, fbdev, no swap and no network. The image and its persistent installer are outside the public preview.

| Boot mode | Phase | MemTotal (KiB) | MemAvailable (KiB) | Estimate |
| --- | --- | ---: | ---: | ---: |
| UEFI 1280 × 800 | Desktop | 207220 | 173380 | 34.65 MB |
| UEFI 1280 × 800 | Clock open | 207220 | 171148 | 36.94 MB |
| BIOS 1024 × 768 | Desktop | 213260 | 178940 | 35.14 MB |
| BIOS 1024 × 768 | Clock open | 213260 | 176388 | 37.76 MB |

## Hardware coverage

An additional development run booted through emulated USB 2.0 on a single K8-class virtual CPU without SSE3. We observed the desktop and Clock. The emulated display used standard VGA. Physical Athlon 64 machines, AGP chipsets and GeForce FX 5200 boards still need independent testing.

[Share a hardware result](https://github.com/fengraoyaoshi/HMH-OS/issues/new?template=hardware.md) with the backend, resolution, color depth, boot method and relevant log lines. Remove personal identifiers first.

## 中文概要

公开版三次冷启动的桌面空闲估算中位数为 30.52 MB。数据来自 256 MiB 的 QEMU 虚拟机，不代表最低内存要求。开发版使用双分区磁盘，启动方式和内存占用不同。[查看中文说明](measurements-zh.md) · [原始数据](memory.csv)
