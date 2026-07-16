# STM32MP1 Yocto "Graphics Demo"

## About

This is the second demo in this repo, targeting the same **STM32MP157F‑DK2** board and built on the same minimal `core-image-base` image as the [hello world demo](hello_world.md) — no X11, no Wayland, no Qt.

Instead of printing to the console, this app talks straight to the kernel's **DRM/KMS** driver (`stm32-ltdc` + DSI panel driver, already built into the BSP kernel) and takes over the whole display, and reads touch events straight from the touchscreen's **evdev** node (no libinput/Xorg in the way either). It renders a small **vending machine UI**: a grid of product buttons you tap on the DSI panel's touchscreen. Tapping an in-stock item shows a short "dispensing" animation and decrements its stock counter; tapping an empty one flashes "SOLD OUT". It's intentionally simple — no compositor, no window system, no font library — just a raw pixel buffer with a hand-rolled bitmap font, scanned out directly to the panel.

It starts automatically at boot via a sysvinit script, same as `helloworld`.

Layers used (same as the hello world demo, plus this app's own layer):
- **poky** (Yocto core, branch `scarthgap` = Yocto 5.0 LTS)
- **meta-openembedded** (`meta-oe`, `meta-python`, `meta-perl` — dependencies)
- **meta-st-stm32mp-oss** — ST's open-source-only BSP layer, machine `stm32mp15-disco-oss`
- **meta-helloworld** — the first demo's application layer
- **meta-graphicsdemo** — this demo's application layer, containing the `gfxdemo` recipe

---

## How it works

`core-image-base` with this BSP doesn't enable `CONFIG_DRM_FBDEV_EMULATION`, so there's no `/dev/fb0`. What the kernel does expose is `/dev/dri/card0` (the DRM device for the on-board DSI panel via `stm32-ltdc`). `gfxdemo` uses `libdrm` to:

1. Scan `/dev/dri/card*` for the device with a connected connector and use its native display mode (see the troubleshooting note below on why this isn't just `/dev/dri/card0`).
2. Allocate *two* "dumb" buffers sized to that mode and `mmap` both.
3. Draw the first frame, then scan it out full-screen with `drmModeSetCrtc` — this is the only step that needs a display server elsewhere; here `gfxdemo` owns the display exclusively.
4. Loop: draw the UI (background, product grid, status footer) into the buffer *not* currently on screen, submit it with `drmModePageFlip`, and block until the kernel's page-flip event confirms it's actually been swapped in at vblank before drawing the next frame. Poll the touchscreen for new taps and update the vending-machine state machine each iteration too.

Using a single shared buffer here (as the very first version of this demo did) would have the CPU rewriting pixels the display controller is simultaneously scanning out, which shows up as visible tearing — a "sweep" wiping down the screen as the redraw races the scanout. Double-buffering with `drmModePageFlip` (rather than repeated `drmModeSetCrtc` calls, which are a full modeset, not a cheap buffer swap) avoids that: the panel only ever displays a complete, finished frame.

For touch input, `gfxdemo` scans `/dev/input/event*` at startup for the first device that exposes absolute X/Y axes (`ABS_MT_POSITION_X/Y` or the single-touch `ABS_X/Y`), reads its reported coordinate range via `EVIOCGABS`, and thereafter reads raw `input_event` structs from it non-blockingly each frame — no `libinput`, no display server needed to receive touch events, same philosophy as the DRM output side. A rising edge on `BTN_TOUCH` (or a valid `ABS_MT_TRACKING_ID`) is treated as a tap and hit-tested against the product grid. If no touch device is found, `gfxdemo` logs a warning and keeps rendering a non-interactive UI rather than exiting.

All on-screen text (product IDs, prices, stock counts, status messages) is drawn with a small hand-rolled 5x7 bitmap font baked into the source, since this image has no text-rendering library available.

On exit (SIGINT/SIGTERM) it restores whatever mode was previously set on the CRTC.

`gfxdemo` depends on `libdrm` at build time (`DEPENDS`) and run time (`RDEPENDS`); the recipe pulls in `libdrm`'s headers via `pkg-config` in `do_compile`. Touch input uses only `<linux/input.h>`, part of the standard kernel/libc headers already present in every recipe's sysroot, so no extra dependency is needed for that.

---

## How to build

Follow the same environment setup as the [hello world demo](hello_world.md#2-set-up-the-build-environment) — this demo's layer, `meta-graphicsdemo`, is already registered in [build/conf/bblayers.conf](../build/conf/bblayers.conf).

Build the `graphics_demo` image — an alias image recipe (`layers/meta-graphicsdemo/recipes-images/images/graphics_demo_1.0.bb`) that `require`s `core-image-base.bb` and appends the `gfxdemo` app:

```bash
bitbake graphics_demo
```

This gives you a `core-image-base`-derived image with just `gfxdemo` installed — it doesn't pull in `helloworld`. There's a separate `hello_world` alias for that demo (see [hello_world.md](hello_world.md)), and bare `core-image-base` still builds with neither app if you want the untouched base image.

---

## How to flash and run

Flashing is the same as the [hello world demo](hello_world.md#how-to-flash), but point at the `graphics_demo` image:

```bash
python3 scripts/flash_sd.py --image-name graphics_demo
```

Boot the board (SD boot mode) — the DSI panel should show the "VENDING MACHINE" product grid within a couple seconds of the kernel bringing up the display, before or around the same time the login prompt appears on the serial console. Tap a product tile on the touchscreen: an in-stock item shows "DISPENSING <id>" then "TAKE YOUR ITEM" and its stock count goes down by one; an empty one (starts with `A3` pre-set to 0 stock) flashes "SOLD OUT" in red.

To run it manually instead (e.g. after `stop`ping the init script), from the console:

```bash
/etc/init.d/gfxdemo.sh stop   # stop the boot-started instance
gfxdemo                       # run in foreground, Ctrl-C to quit
```

---

## Key files and their location

| Path | Purpose |
|---|---|
| [layers/meta-graphicsdemo/](../layers/meta-graphicsdemo/) | Custom application layer for this demo |
| [layers/meta-graphicsdemo/recipes-example/gfxdemo/gfxdemo_1.0.bb](../layers/meta-graphicsdemo/recipes-example/gfxdemo/gfxdemo_1.0.bb) | BitBake recipe: compiles `gfxdemo.c` against `libdrm`, installs the binary to `/usr/bin/gfxdemo`, registers the sysvinit start-up script |
| [layers/meta-graphicsdemo/recipes-example/gfxdemo/files/gfxdemo.c](../layers/meta-graphicsdemo/recipes-example/gfxdemo/files/gfxdemo.c) | The C source — DRM/KMS full-screen output, raw evdev touch input, and the vending machine UI/state machine |
| [layers/meta-graphicsdemo/recipes-example/gfxdemo/files/gfxdemo.sh](../layers/meta-graphicsdemo/recipes-example/gfxdemo/files/gfxdemo.sh) | sysvinit init script that starts `gfxdemo` in the background at boot and stops it by PID |
| [layers/meta-graphicsdemo/recipes-images/images/graphics_demo_1.0.bb](../layers/meta-graphicsdemo/recipes-images/images/graphics_demo_1.0.bb) | Image alias recipe: `require`s `core-image-base.bb` and appends `gfxdemo`, so `bitbake graphics_demo` builds this demo directly |
| [build/conf/bblayers.conf](../build/conf/bblayers.conf) | List of layers included in the build, now including `meta-graphicsdemo` |

---

## Troubleshooting notes

- **Nothing shows on the panel / `gfxdemo: no connected display found`**: check `dmesg` for `stm32-ltdc`/`stm32-dsi`/`orisetech,otm8009a` probe errors — the panel driver (`CONFIG_DRM_PANEL_ORISETECH_OTM8009A`) is built as a kernel module and needs to autoload via udev; if it didn't, `modprobe panel-orisetech-otm8009a` manually and re-run `gfxdemo`.
- **Nothing but the bootloader splash / STM32 logo stays on screen, and the app isn't in `ps` output**: the SoC exposes more than one DRM device under `/dev/dri/` — the `etnaviv` GPU (no display output) and the LTDC/DSI display controller (`stm`) — and card numbering between them isn't guaranteed (`dmesg | grep -i drm` will show which is which, e.g. `Initialized etnaviv ... on minor 0` vs `Initialized stm ... on minor 1`). `gfxdemo` scans every `/dev/dri/cardN` for one with a connected connector rather than assuming `card0`, precisely because of this. If it still can't find one, check the panel/DSI driver chain probed at all (see the next item) — and note the boot init script redirects `gfxdemo`'s output to `/dev/null`, so run it manually (`/etc/init.d/gfxdemo.sh stop; gfxdemo`) to see the actual error instead of guessing from a silent failure.
- **`open /dev/dri/card0: No such file or directory`**: no DRM device node was created at all — usually means the LTDC/DSI/panel driver chain didn't probe. Check `dmesg | grep -i drm`.
- **UI is drawn but tapping does nothing / `gfxdemo: no touchscreen input device found`**: `gfxdemo` didn't find an `/dev/input/eventX` node exposing `ABS_X`/`ABS_Y` (or `ABS_MT_POSITION_X/Y`). Check the touch controller probed with `dmesg | grep -i -e touch -e ft6\|ft5`, and confirm a device shows up with `cat /proc/bus/input/devices` or by running `gfxdemo` after `stop`ping the init script and watching for the warning on the console.
- **Taps register on the wrong tile / coordinates feel offset**: `gfxdemo` linearly maps the touch controller's reported `min`/`max` range onto the panel's pixel resolution; it doesn't account for the touch panel being mounted rotated or mirrored relative to the display. If that's the case here, the fix is a fixed coordinate transform in `poll_touch()`/`map_x()`/`map_y()` in `gfxdemo.c`, not a driver config issue.
- Adding heavier graphics stacks (Wayland/Weston, Qt) is deliberately out of scope for this demo, in keeping with the minimal `core-image-base` philosophy of this repo — see the [hello world demo's troubleshooting notes](hello_world.md#troubleshooting-notes) for why `core-image-minimal` and `systemd` aren't used here either.
