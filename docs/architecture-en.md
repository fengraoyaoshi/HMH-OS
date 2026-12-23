# One click, one frame

[Home](../README.md) · [中文实现详解](architecture.md) · [Measurement tables](measurements.md)

HMH OS is an experiment in making an x86-64 Linux desktop small enough to study from input to scanout. A single C program owns the desktop, application callbacks and software renderer. The public demo boots from an initramfs and can also render snapshots without booting Linux in a VM.

## Two ways to run it

For a quick look on Debian or Ubuntu, install `build-essential python3 libjpeg-dev` and run `make check`. Open `build/home.ppm` and `build/clock.ppm`. The check reads both PPM headers, verifies payload sizes and pixel range, and rejects identical frames. It does not measure frame rate.

To boot the desktop, build on x86-64 Linux with static libjpeg, Python 3, cpio and gzip. Supply a static BusyBox with init, sh and applet installation support, plus an x86-64 Linux kernel with framebuffer and input support. See the [reference config](../configs/linux-6.12.119.config).

```sh
make run BUSYBOX=/path/to/static-busybox KERNEL=/path/to/bzImage
```

The [packaging script](../scripts/rootfs.sh) assembles a newc archive. [PID 1](../system/init) mounts the virtual filesystems and executes BusyBox init. The default guest has no disk or network, runs as root and exposes an unauthenticated debugging shell on the serial console. Keep it isolated. All guest files are volatile.

## Follow a click on Clock

1. [main_linux.c](../gui/main_linux.c) polls Linux input devices. It maps pointer coordinates to the logical canvas and emits an event. The [host harness](../gui/main_host.c) can instead replay scripted clicks.
2. [gui_event and wm_open](../gui/gui.c) resolve the Dock hit against the [app registry](../gui/apps.c). Opening an app closes the previous one. Only one client is live. An outgoing snapshot can remain visible during the transition.
3. The [clock](../gui/app_clock.c) supplies callbacks for initialization, drawing, events, ticks and cleanup. Its canvas origin is relative to the client area. A blocking callback stalls the desktop because the apps share the event loop.
4. [motion.inc](../gui/motion.inc) advances a damped spring for hover effects and separate timed curves for opening and closing. The spring carries velocity across pointer reversals. A 50 ms cap on each integration step limits jumps after a stall.
5. [gui_frame](../gui/gui.c) paints the background, active window or snapshot, Dock, power menu and pointer in that order. The normal desktop still receives periodic ticks. Animation requests shorten the next poll timeout.
6. [fb_present](../gui/main_linux.c) copies rows directly when the target is 32-bit at native size. Other paths scale and convert to 24-bit or RGB565. KMS tries a page flip, with a modeset fallback. If KMS initialization fails the desktop can use fbdev.

## Where the glass comes from

The wallpaper is generated procedurally on a half-resolution grid. A smaller blurred copy supplies background samples. [The lens routine](../gui/liquid.inc) estimates a rounded rectangle’s edge normal, offsets samples near the perimeter, then blends highlights and shading. This approximation avoids reblurring a full desktop per frame. It cannot reproduce arbitrary live content behind each overlapping surface.

[Font generation](../scripts/make-shell-type.py) packs antialiased glyph masks ahead of time. Ordinary UI text uses fixed cells and 4-bit coverage. Desktop labels use individual glyph advances. The default build includes a subset of Chinese glyphs. A separate Unifont conversion script can extend coverage locally.

## Numbers and limits

The development disk image is 94 MiB. A 256 MiB QEMU guest running that disk reported 34.65 MB at idle with a 1280×800 framebuffer, using `(MemTotal − MemAvailable) × 1024` bytes. This excludes memory already reserved before MemTotal is reported. It is a sample from a different boot layout, not a minimum RAM requirement for this demo.

For comparable numbers, report the commit, boot layout, kernel, virtual or physical CPU, RAM, display backend, resolution, color depth and raw meminfo lines. Keep the same mode across trials. [See the complete measurements](measurements.md).

The optional Web client uses an external Chromium process, the DevTools protocol and JPEG frames. The demo ships without Chromium, wireless firmware or network services. Rendering a clock in QEMU does not establish hardware video decoding or cloud gaming performance.
