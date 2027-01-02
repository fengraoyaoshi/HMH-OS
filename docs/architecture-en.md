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

The [packaging script](../scripts/rootfs.sh) assembles a newc archive. [PID 1](../system/init) mounts the virtual filesystems and executes BusyBox init. The Windows launcher attaches a dedicated data disk. The bare ISO can run without one. BusyBox starts wired DHCP in the background. The desktop runs as root and logs diagnostics to the serial console without starting a login shell. [Downloads](downloads.md) launches a separate unprivileged worker only when needed. The [storage probe](../system/storage) mounts a marked ext4 volume for apps and user data. Without one, user files are volatile. See the [package and X11 paths](apps.md#data-layout-and-execution).

## Follow a click on Clock

1. [main_linux.c](../gui/main_linux.c) polls Linux input devices. It maps pointer coordinates to the logical canvas and emits an event. The [host harness](../gui/main_host.c) can instead replay scripted clicks.
2. [gui_event and wm_open](../gui/gui.c) resolve the Dock hit against the [app registry](../gui/apps.c). Opening another app leaves previous clients alive. The [window stack](../gui/windows.inc) keeps a single foreground client, with minimized entries at the back.
3. The [clock](../gui/app_clock.c) supplies callbacks for initialization, drawing, events, ticks and cleanup. Its canvas origin is relative to the client area. A blocking callback stalls the desktop because the apps share the event loop.
4. [motion.inc](../gui/motion.inc) advances a damped spring for hover effects and separate timed curves for opening and closing. The spring carries velocity across pointer reversals. A 50 ms cap on each integration step limits jumps after a stall.
5. [gui_frame](../gui/gui.c) paints the background, visible windows from back to front, transition snapshots, Dock, power menu and pointer in that order. The normal desktop still receives periodic ticks. Animation requests shorten the next poll timeout.
6. [fb_present](../gui/main_linux.c) copies rows directly when the target is 32-bit at native size. Other paths scale and convert to 24-bit or RGB565. KMS tries a page flip, with a modeset fallback. If KMS initialization fails the desktop can use fbdev.

## The callback boundary

The [App structure](../gui/gui.h) defines five callbacks and an opaque state pointer. [apps.c](../gui/apps.c) registers seven applications. Files opens `/data/Documents` and Manual passes `/usr/share/hmh/manual.txt` to Reader. Apps hosts both the package library and the on-demand Linux desktop.

| Callback | Responsibility |
| --- | --- |
| `init` | Allocate session state and establish a drawable initial view. |
| `event` | Handle input in client coordinates. Call `wm_invalidate()` when the visible state changes. |
| `tick` | Advance timers using the supplied timestamp. The interval can vary. |
| `draw` | Paint inside the client's clip rectangle. Keep blocking I/O out of the drawing path. |
| `close` | Release session data after the window manager has taken its closing snapshot. |

A client draws at logical coordinates starting at (0, 0). The canvas adds its origin, checks the clip rectangle and locates a pixel at `y × width + x`. A shared address space keeps the interface small, but it also means a client memory error can take down the whole desktop.

## When does a frame happen?

The Linux loop uses `poll` to wait for input. The normal desktop tick interval is 250 ms. A tick advances client timers. A changed minute, a dirty client or an explicit invalidation requests a repaint. Linux watches the input directory for hotplug events and falls back to a one-second rescan when the watch is unavailable. During an animation, the next drawing deadline shortens that wait. An active Web client gets a shorter tick interval so network processing can continue while the pointer is still.

At a nominal 60 Hz, integer division gives a 16 ms interval. If drawing and waiting for a page flip already took 11 ms, the remaining budget is about 5 ms. A missed deadline can reduce the wait to zero. The loop submits pixels only when `gui_frame` reports a new frame. This scheduling policy sets a target. Actual delivery depends on display synchronization, drawing cost and memory bandwidth.

## Motion under changing input

Hover state stores both position and velocity. In [approach](../gui/motion.inc), let `d` be position minus target, `v` the current velocity and `dt` the elapsed time in seconds. The next error follows a damped oscillator.

```text
a = (v + 23d) / 15
d_next = exp(-23dt) × (d cos(15dt) + a sin(15dt))
x_next = target + d_next
```

When the pointer moves away halfway through a lift, the target changes but the old velocity carries over. A step is capped at 50 ms to limit jumps after stalls. The spring snaps to rest when the absolute position error drops below 0.003 and absolute speed falls below 0.07. Repeated long stalls therefore stretch the motion in wall-clock time.

Opening takes 268 ms with a short acceleration and a longer deceleration. Closing uses a 212 ms cubic smoothstep. The [Settings page](../gui/settings_view.inc) slides its content into place over 205 ms. The sidebar selection follows a separate damped spring for up to 390 ms. A change of target preserves the current position and carries over a bounded velocity. The reflection after a button release fades within 380 ms. Desktop icons appear over 340 ms with a 24 ms offset per grid step. During a window transition the client can retain its normal layout while the compositor scales a snapshot. After the transition, the temporary pixel buffer is released.

## Where the glass comes from

The wallpaper is generated procedurally on a half-resolution grid. A blurred copy at one quarter of each dimension supplies background samples. [wm_glass](../gui/liquid.inc) interpolates the flat interior in four-pixel spans. Within a band up to ten pixels wide it estimates the rounded edge normal, shifts samples along that normal and blends in detail from the sharper wallpaper. The squared falloff brings the displacement to zero at the inner edge of the band. This approximation avoids reblurring a full desktop per frame. It cannot reproduce arbitrary live content behind each overlapping surface.

[Font generation](../scripts/make-shell-type.py) packs antialiased glyph masks ahead of time. Ordinary UI text uses fixed cells and 4-bit coverage. Desktop labels use individual glyph advances. The default build includes a subset of Chinese glyphs. A separate Unifont conversion script can extend coverage locally.

The Dock crest follows a separate spring from the icons. Each column contributes height and slope to the upper edge, the sampling displacement and the reflected highlight. The crest settles in place when the pointer leaves. Page changes offset the blurred wallpaper once per scanline. Labels are drawn after the glass, and the hit regions stay fixed.

### Reducing repeated work

The icon cache has three slots per tile, each with space for 112 × 112 pixels. A changed size invalidates the relevant slot. Clock and Calendar also track time or date. Hover animation may change an icon's size every frame, so the cache is most effective once motion settles.

A rounded window only needs the wallpaper pixels that would show through at its corners. The renderer keeps four 15 × 15 patches, draws the client and restores the outside pixels. This optimization addresses corner masking. A transition may still require a complete snapshot.

## From canvas to scanout

The Linux backend uses kernel ioctls to enumerate connectors and modes, choose a CRTC and allocate CPU-writable dumb buffers. A successful page flip makes the completed buffer visible. If the driver fails to deliver flip events, the backend can fall back to a blocking modeset. A failure to initialize KMS sends the renderer to fbdev.

When the display and canvas differ in size, the presentation code fits the image inside the display, centers it and precomputes a horizontal column map. The destination row stride comes from the device. At 24 bpp the presenter writes B, G and R bytes. At 16 bpp it packs five red, six green and five blue bits. The 32-bit native-size path can copy complete rows.

## How the optional Wave build displays video

The screen buffer belongs to the window manager. An idle desktop can move a pointer by restoring the saved patch under the old cursor and redrawing its new patch. An inline movie invalidates a larger rectangle. The compositor clips to the media box, replays drawing within that clip and redraws the cursor. Changes to window geometry, menus or an animation trigger a full composite. A [test](https://github.com/fengraoyaoshi/HMH-Wave/blob/main/tests/wave_ui.c) compares both paths byte for byte.

A page flip can select a different buffer on the next frame. [The presenter](../gui/scanout.c) keeps separate damage histories for the two destinations, merges outstanding regions and handles repeated use of the same destination. It also maps logical damage to scaled pixels using the same sampling rule as a full repaint.

On native, tightly packed XRGB8888 KMS surfaces, an opaque fullscreen video can draw straight into the current back buffer when the driver allows it. Graphics devices requesting a RAM shadow, different pitches, scaling, fbdev and failed flip events retain the ordinary path. The first normal frame after direct playback repaints the shadow. The CPU still performs composition and video color conversion.

## Numbers and limits

See [the current tests and measurement procedure](performance.md). The earlier [desktop-only measurements](measurements.md) used a different build. Compare runs with the same boot layout, RAM, backend, physical resolution, logical resolution and bit depth.

[Wave](https://github.com/fengraoyaoshi/HMH-Wave/blob/main/docs/wave.md) parses and paints its own pages. It starts separate workers for I/O, codecs and JavaScript. The main build excludes the historical DevTools client. A clear video URL exercises a different set of interfaces from a cloud gaming service.

## 中文概要

桌面从 Linux 输入事件开始，用 C 完成布局、窗口与动效，SSE2 加速像素处理。视频播放时，窗口管理器按区域重绘，并为两个显示缓冲分别记录变化。满足条件的全屏视频可直接画到 KMS 后缓冲。[中文桌面详解](architecture.md) · [Wave 浏览器](https://github.com/fengraoyaoshi/HMH-Wave/blob/main/docs/wave.md) · [实测与限制](performance.md)

## Window stacking and VM display

Each app owns one window. Drag its title bar to move it or double-click to maximize within the desktop. Yellow or **Alt+M** minimizes, green or **F11** enters fullscreen, and red or **Alt+F4** closes. **Alt+Tab** cycles through running apps. Clicking the active Dock icon minimizes its window. Clicking again restores it.

The [Dock](../gui/taskbar.inc) expands to show background clients with a green dot and minimized clients with an amber dash. On narrow displays the running indicators stay under the pinned icons. Fullscreen gives the app the entire canvas. Move the pointer to the last row of pixels to slide the Dock over the content. Move above the Dock to retract it. Select the H at the left end of the Dock to shut down, restart or exit fullscreen. The overlay uses a saved strip of pixels to redraw the moving glass without resizing the client.

Hidden windows keep their state and receive ticks. The compositor filters their invalidations, drains media notifications and restores the foreground context before dispatching input. Each window remembers its own fullscreen state. Run `make window-test` for the [lifecycle, pointer and screen-edge tests](../tests/windows.c).

The local QEMU launcher requests a 2560×1440 virtio-vga display and passes `hmh.vm=2k video=Virtual-1:2560x1440@60e`. The guest renders at native resolution while the host window can scale independently. The live ISO also tries QHD on smaller virtual outputs. Physical DRM connectors keep the preferred mode unless the second boot entry requests QHD. The firmware framebuffer can only use modes offered by the boot environment. The VM requests 120 UI updates per second. The mode line and the host monitor frequency are separate from this scheduling target.

During a title drag, the window manager first captures the background and a window snapshot. On a packed virtual display, subsequent moves restore the newly exposed strips and copy the window into the mapped surface. Button release rebuilds the scene, including any changes since capture. Hardware outside the VM, scaled modes and unavailable damage ioctls use buffered rendering. See [the virtual display test](performance.md#virtual-display-test).
