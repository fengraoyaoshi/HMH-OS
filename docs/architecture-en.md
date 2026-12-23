# One click, one frame

[Home](../README.md) · [Measurement tables](measurements.md)

HMH OS is an experiment in making an x86-64 Linux desktop small enough to study from input to scanout. A single C program owns the desktop, application callbacks and software renderer. The public demo boots from an initramfs and can also render snapshots without booting Linux in a VM.

```mermaid
flowchart LR
  E[Linux evdev] --> Q[gui_event]
  T[Host script] --> Q
  Q --> W[Window manager]
  W --> A[App callbacks]
  A --> C[Canvas]
  W --> C
  C --> P[PPM snapshot]
  C --> F[fb_present]
  F --> K[DRM / KMS]
  F --> B[fbdev]
```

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

## The callback boundary

The [App structure](../gui/gui.h) defines five callbacks and an opaque state pointer. [apps.c](../gui/apps.c) registers six applications. Two extra desktop icons pass paths to existing applications. Data opens Files at `/data`, and Manual passes `/usr/share/hmh/manual.txt` to Reader. The latter file is absent from the minimal guest.

| Callback | Responsibility |
| --- | --- |
| `init` | Allocate session state and establish a drawable initial view. |
| `event` | Handle input in client coordinates. Call `wm_invalidate()` when the visible state changes. |
| `tick` | Advance timers using the supplied timestamp. The interval can vary. |
| `draw` | Paint inside the client's clip rectangle. Keep blocking I/O out of the drawing path. |
| `close` | Release session data after the window manager has taken its closing snapshot. |

A client draws at logical coordinates starting at (0, 0). The canvas adds its origin, checks the clip rectangle and locates a pixel at `y × width + x`. A shared address space keeps the interface small, but it also means a client memory error can take down the whole desktop.

## When does a frame happen?

The Linux loop uses `poll` to wait for input. Ordinary desktop waits are bounded at 120 ms and the normal tick threshold is 250 ms. During an animation, the next drawing deadline shortens that wait. An active Web client gets a shorter tick interval so network processing can continue while the pointer is still.

At a nominal 60 Hz, integer division gives a 16 ms interval. If drawing and waiting for a page flip already took 11 ms, the remaining budget is about 5 ms. A missed deadline can reduce the wait to zero. The loop submits pixels only when `gui_frame` reports a new frame. This scheduling policy sets a target. Actual delivery depends on display synchronization, drawing cost and memory bandwidth.

## Motion under changing input

Hover state stores both position and velocity. In [approach](../gui/motion.inc), let `d` be position minus target, `v` the current velocity and `dt` the elapsed time in seconds. The next error follows a damped oscillator.

```text
a = (v + 23d) / 15
d_next = exp(-23dt) × (d cos(15dt) + a sin(15dt))
x_next = target + d_next
```

When the pointer moves away halfway through a lift, the target changes but the old velocity carries over. A step is capped at 50 ms to limit jumps after stalls. The spring snaps to rest when the absolute position error drops below 0.003 and absolute speed falls below 0.07. Repeated long stalls therefore stretch the motion in wall-clock time.

Opening uses a 300 ms quartic ease-out. Closing uses a 235 ms cubic smoothstep. Desktop icons appear over 340 ms with a 24 ms offset per grid step. During a window transition the client can retain its normal layout while the compositor scales a snapshot. After the transition, the temporary pixel buffer is released.

## Where the glass comes from

The wallpaper is generated procedurally on a half-resolution grid. A smaller blurred copy supplies background samples. [The lens routine](../gui/liquid.inc) estimates a rounded rectangle’s edge normal, offsets samples near the perimeter, then blends highlights and shading. This approximation avoids reblurring a full desktop per frame. It cannot reproduce arbitrary live content behind each overlapping surface.

[Font generation](../scripts/make-shell-type.py) packs antialiased glyph masks ahead of time. Ordinary UI text uses fixed cells and 4-bit coverage. Desktop labels use individual glyph advances. The default build includes a subset of Chinese glyphs. A separate Unifont conversion script can extend coverage locally.

### Reducing repeated work

The icon cache has three slots per tile, each with space for 112 × 112 pixels. A changed size invalidates the relevant slot. Clock and Calendar also track time or date. Hover animation may change an icon's size every frame, so the cache is most effective once motion settles.

A rounded window only needs the wallpaper pixels that would show through at its corners. The renderer keeps four 15 × 15 patches, draws the client and restores the outside pixels. This optimization addresses corner masking. A transition may still require a complete snapshot.

## From canvas to scanout

The Linux backend uses kernel ioctls to enumerate connectors and modes, choose a CRTC and allocate CPU-writable dumb buffers. A successful page flip makes the completed buffer visible. If the driver fails to deliver flip events, the backend can fall back to a blocking modeset. A failure to initialize KMS sends the renderer to fbdev.

When the display and canvas differ in size, the presentation code fits the image inside the display, centers it and precomputes a horizontal column map. The destination row stride comes from the device. At 24 bpp the presenter writes B, G and R bytes. At 16 bpp it packs five red, six green and five blue bits. The 32-bit native-size path can copy complete rows.

## Numbers and limits

The [public guest experiments](measurements.md) cover three cold boots, including the initial desktop, opening Clock and closing the window. The median initial reading was 30.52 MB.

The development disk image is 94 MiB. A 256 MiB QEMU guest running that disk reported 34.65 MB at idle with a 1280×800 framebuffer, using `(MemTotal − MemAvailable) × 1024` bytes. This excludes memory already reserved before MemTotal is reported. That separate boot layout needs its own memory budget.

For comparable numbers, report the commit, boot layout, kernel, virtual or physical CPU, RAM, display backend, resolution, color depth and raw meminfo lines. Keep the same mode across trials. [See the complete measurements](measurements.md).

The optional Web client uses an external Chromium process, the DevTools protocol and JPEG frames. The demo ships without Chromium, wireless firmware or network services. Rendering a clock in QEMU does not establish hardware video decoding or cloud gaming performance.

## 中文概要

桌面和主机预览共用一套 C 绘制逻辑。输入事件经窗口管理器分发，应用在逻辑画布上绘制，Linux 后端负责缩放、色深转换与显示。玻璃效果采样预先模糊的壁纸，弹簧动画在鼠标反向移动时保留速度。[阅读完整中文架构说明](architecture.md)
