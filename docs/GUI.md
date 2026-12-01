# Native GUI (v1.15.0)

RioOS can show a **phone-style desktop** (loading screen, lock screen, home screen, Phone, Messages, Clock, Settings and a
Terminal app) in the QEMU window. It is a port of the RioOS V3 web prototype (`RIOOS V3/index.html`, `style.css`, `script.js`),
written as **freestanding C++17 inside the kernel**: no HTML, CSS, JavaScript, browser, WebView, Node, Electron, Qt, SDL, X11,
Wayland, Linux userland or third-party library is involved. The GUI draws with its own software renderer into the frame buffer
that the kernel already owns.

Like Linux, the machine has **display modes** and you can switch between them while it runs:

| Mode | What the QEMU window shows | Serial shell |
|---|---|---|
| `serial` | nothing is drawn | works |
| `terminal` | the text console (as in 1.14) | works |
| `gui` | the native GUI | works |

```bash
bash linux/build.sh
bash linux/run-gui.sh                  # GUI at boot            (termux/ macos/ run-gui.sh, windows\run-gui.ps1)
bash linux/run-terminal.sh             # text terminal, as before
bash linux/run.sh                      # serial only, as before
RIOOS_MODE=terminal bash linux/run-gui.sh   # window starts in text mode, switch with Ctrl+Alt+F2
```

Switching inside the guest:

| How | Effect |
|---|---|
| `Ctrl+Alt+F1` (or `Ctrl+Shift+F1`) | text terminal |
| `Ctrl+Alt+F2` (or `Ctrl+Shift+F2`) | GUI |
| shell: `display terminal`, `display gui`, `display serial`, `display status` | same, plus status |
| shell: `startgui`, `stopgui` | = `display gui`, `display terminal` |
| shell: `tz +07:00` (also `tz 7`, `tz -5`, `tz 330`) | time zone of the GUI clock (the RTC itself stays UTC) |

The hotkeys are produced by the virtio-keyboard and USB keyboard drivers (`F1`/`F2` with Ctrl+Alt or Ctrl+Shift, because some host
window systems grab Ctrl+Alt). The UART shell works in every mode, also when there is no display at all (a boot without a display
device stays on the serial shell and `display gui` answers that no display exists).

---

## 1. Audit of the existing kernel (before any GUI code)

| Subsystem | State before the GUI | Usable directly | Must be integrated | Must be created | Risk |
|---|---|---|---|---|---|
| Boot, exception vectors, MMU | `boot/boot.S`, 4 KB-granule tables; device memory 0x09000000-0x0A000000 mapped (UART, GIC, fw_cfg at 0x09020000, RTC) | yes | boot stack raised to 64 KB (the shell thread runs the GUI frame on it) | - | low: the stack is the only thing that grew; measured peak 7.9 KB |
| Heap (`kmalloc`/`kcalloc`/`kfree`) | first fit, zero fill | yes | GUI allocates only through `plat_alloc` (bounded: ~7.6 MB, see section 6) | - | low: failures are handled (host test injects them) |
| Timer / GIC | 100 Hz tick, `timer_millis()` | yes | frame pacing is clock based (tweens use the 100 Hz clock) | - | none |
| Scheduler, processes, syscalls, VFS, FS, net | BKL, up to 8 CPUs | not touched | - | - | none: the GUI never takes a lock the shell does not take |
| Frame buffer (`drivers/fb.cpp`) | ramfb or virtio-gpu, 1024x768 XRGB, `fb_present_rows()` flushes only dirty rows | **yes: the one and only GPU path** | - | - | low |
| virtio-gpu (`drivers/virtio_gpu.cpp`) | 2D scanout, transfer-to-host + flush of a rectangle | yes (no second GPU driver was written) | - | - | low: polled, 500 ms timeout per command |
| Text console (`drivers/console.cpp`) | drew straight on the frame buffer | partly | `console_attach_display/detach_display/start_headless/resize/generation/cell` so the GUI can own the screen and the Terminal app can read the cell model | - | medium: output must still be parsed while detached |
| Input (`virtio_input.cpp`, `usb.cpp`, `keyboard.cpp`) | each consumer polled devices on its own | key translation, HID parsing | all device polling now goes through **one dispatcher** (`drivers/input.cpp`) | dispatcher, sink API, hotkeys | medium: two readers would steal events |
| Shell (`kernel/shell.cpp`) | runs on thread 0 | yes | idle hooks call `display_idle()` (interrupt idle, `sleep`, foreground-wait) | - | low |
| RTC, RNG | `rtc_get_epoch()`, DRBG | yes | wall clock (+ `tz`) and the simulated battery | - | none |
| fw_cfg | only used by ramfb | - | - | tiny reader (`drivers/fwcfg.cpp`): boot mode + time zone | low |
| Display mode state | none | - | - | `kernel/display_mode.cpp`: SERIAL / TERMINAL / GUI | medium: console and GUI must never both draw |
| Software renderer, fonts, icons, images, animation, widgets, apps | none | - | - | everything under `gui/` | the bulk of the work |

### Subsystem map

```
 QEMU window  <-- virtio-gpu 2D (or ramfb) <-- fb_present_rows(y0,y1)          drivers/fb.cpp, virtio_gpu.cpp
                                                   ^
        text console (terminal mode)  ------------+   draws only while attached           drivers/console.cpp
        GUI compositor (gui mode)     ------------+   draws only while the GUI is active   gui/graphics/compositor.cpp

 virtio-keyboard / tablet --\
 USB keyboard / tablet -----+--> input_pump() --+--> shell key queue   (terminal / serial mode)   drivers/input.cpp
 UART ----------------------/(direct to shell)  +--> InputSink -> gui_input_*  (GUI mode)

 shell thread (thread 0) --> interrupt_idle / sleep / foreground wait --> display_idle()   kernel/display_mode.cpp
        display_idle: input_pump, hotkeys -> mode switch, and in GUI mode one gui_frame() (at most every 8 ms)
```

---

## 2. Architecture

### Layers (`gui/`)

| Directory | Purpose | Files |
|---|---|---|
| `gui/core` | lifecycle, screen state machine, events, shared state, kernel platform glue | `gui.cpp` (start/stop/frame, public API), `gui_manager.cpp` (loading -> lock -> home, control centre, notification, transitions), `gui_event.cpp` (pointer/key/wheel dispatch, gestures, drag ownership), `gui_state.cpp` (time, date, battery), `platform_kernel.cpp` (the only file that touches kernel APIs) |
| `gui/graphics` | software renderer and compositor | `gfx.cpp` (anti-aliased rounded rectangles, circles, arcs, capsules, shadows, blur, blits), `font.cpp`, `image.cpp` (asset blob loader and validation), `animation.cpp` (tweens, easing, scroller), `compositor.cpp` (scene -> dirty rectangles -> frame buffer rows) |
| `gui/components` | reusable widgets | `ui.cpp` (text, text field, buttons, avatars, icons), `status_bar.cpp`, `navigation.cpp` (home pill) |
| `gui/desktop` | the shell of the phone | `loading.cpp`, `lockscreen.cpp`, `home.cpp`, `launcher.cpp` (opens/closes apps, open/close animation), `notification.cpp` |
| `gui/apps` | applications | `phone.cpp`, `messages.cpp`, `clock.cpp`, `settings.cpp`, `terminal.cpp`, `placeholder.cpp` |
| `gui/assets` | blob linked into the kernel | `gui_assets.bin` (fonts, icons, images), `gui_assets.S` |
| `include/gui` | headers | `gui.h` (public API used by the kernel), `platform.h` (what the GUI needs from the kernel), `gfx.h`, `animation.h`, `font.h`, `assets.h`, `ui.h`, `internal.h`, `assets_gen.h` (generated ids) |

Kernel side: `drivers/input.cpp` (dispatcher), `drivers/fwcfg.cpp`, `kernel/display_mode.cpp` (mode state machine and `display_idle()`),
`include/input.h`, `include/fwcfg.h`, `include/display_mode.h`.

### Rendering

* **Logical size 720x1080 css px** (the size of the web prototype). It is scaled by 32/45 to a **512x768 viewport** that is
  centred in the 1024x768 frame buffer (letterbox bars left and right). Other frame buffer sizes keep the aspect ratio with
  fixed-point scaling and black bars (host-tested for 12 sizes).
* All geometry is **Q6 fixed point** (1/64 px) and colours are **premultiplied ARGB**. There is no floating point in the GUI
  (the kernel is built with `-mgeneral-regs-only`); sine, arctangent, square root, cubic Bezier and Gaussian CDF are integer code.
* **Scene -> compositor.** Screens and apps describe what they show in a `Scene` (positions, opacity, scale, blur). The compositor
  renders it into a back buffer, **diffs it with the previous frame**, keeps a small list of dirty rectangles and copies only those
  rows to the frame buffer, then calls `fb_present_rows()` **once per frame** for the rows that changed. An idle screen presents
  nothing; a full flush happens only after a mode switch or `comp_force_full()`. Cache maintenance stays in the fb driver.
* **No blocking per frame:** the only device call is the existing polled virtio-gpu flush of the dirty rows.
* **Animations** are `Tween`s evaluated against the 100 Hz clock (`plat_millis()`), with the easing curves of the prototype (iOS-like
  curve, css `ease`/`ease-out`, spring). A slow frame skips ahead instead of slowing the animation. `gui_frame()` returns 1 while
  anything is animating; when it returns 0 the screen is static and a frame costs only the event and clock checks.
* No interrupt is masked to render; the frame runs on the shell thread inside the idle hook, with interrupts enabled.

### Input

`input_pump()` is the **only reader** of `virtio_input_poll()` and `usb_try_get_key()`. In terminal/serial mode events go to the
shell key queue (and the wheel / PgUp / PgDn scroll the console); in GUI mode `input_set_sink()` routes keys, pointer
(normalised 0..32767) and wheel to `gui_input_*`. Mode hotkeys are always handled by the dispatcher. UART bytes bypass it, so
serial input always reaches the shell. Switching mode flushes the shell key queue so no stray keys leak across.

The GUI maps the pointer (physical -> viewport -> css), turns raw events into gestures (tap, drag, flick velocity, edge swipes), and decides who owns a drag (lock screen, control centre, app, scroller, home pill) so that one gesture never triggers
two things.

### Display modes and ownership

`kernel/display_mode.cpp` owns the mode. Entering the GUI: `console_detach_display()` (the console keeps parsing output into its model
but draws nothing), `gui_start()`, `input_set_sink()`. If `gui_start()` fails (no assets, no memory, no display) the console is
attached again and the reason is printed. Leaving: `gui_stop()` (frees every allocation), sink removed, console re-attached and
repainted. `console_start()` and every other text-output path check the attach flag, so **nothing ever draws over the GUI**.
Serial mode clears the frame buffer and draws nothing. `fw_cfg` entries `opt/rioos/display` (`serial|terminal|gui`) and
`opt/rioos/tz` (minutes east of UTC) are read once at boot; without a display the kernel stays on the serial shell.

### Terminal app

The Terminal app is a window onto the **real kernel shell** (not an emulation): it shows the console's cell model
(`console_cell`, `console_generation`), resizes the model to 62x42 cells while open (`console_resize`; closing restores the full
screen geometry), and forwards keys to the shell through `keyboard_inject()`, so history, tab completion, `nano`, pipelines and
programs behave exactly as on the serial console. The wheel scrolls the scrollback. If the console model is not available the app
says so and forwards nothing.

### Assets

Only assets of the RioOS V3 package are used: its images (`1.jpg` wallpaper, `dialer.png`, `messages.png`, `clock.png`,
`setting.png`) and the glyphs/icons its page draws. `tools/gen_gui_assets.py` (developer tool, **not run by the build**) rasterises them
into `gui/assets/gui_assets.bin` (1.8 MB: 33 font faces (size x weight) as A8 glyph tables with kerning, 48 A8 icons, 5 images) and
`include/gui/assets_gen.h`. The blob is linked into the kernel by `gui_assets.S` (`.incbin`) and checked at start-up (magic,
version, bounds of every table, 32-bit checksum); a damaged blob is rejected with a message instead of crashing. Licences:
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

### Safety rules that the code follows

* Nothing in MMU, page allocator, heap, GIC, timer, vectors, scheduler, syscalls, FS, virtio transport, UART or shell semantics was
  changed. Kernel files touched: see the list in section 7.
* Every allocation is checked, bounded and freed by `gui_stop()` (the host test leaks nothing, also when every allocation point
  fails in turn). Every buffer index is clamped; every renderer primitive clips against the surface and the clip rectangle.
* No recursion into the input pump from a sink callback. The GUI adds no loop of its own: it runs one rate-limited frame per call of the shell's idle hook, and a static screen does no drawing.

---

## 3. What works

* **Loading screen -> lock screen -> home screen -> apps**, with the animations, blur, glow and gestures of the prototype:
  swipe up to unlock (Enter / Space / Up also unlock), swipe down from the top for the control centre, swipe up from the bottom pill to
  go home, double tap on home to lock, a notification banner, status bar with clock, simulated battery, fixed signal and Wi-Fi icons.
* **Phone:** tabs Keypad, Terakhir (recents, rows are callable) and Kontak (contacts); digits, backspace, call screen with timer; keyboard input.
* **Messages:** conversation list, chat with bubbles, text input with caret, send, new message dialog, scrolling.
* **Clock:** tabs Jam (clock face, big digital time, date), **Alarm** (list with switches, add/edit/delete, up to 20; like the
  prototype they never ring), **Timer** (progress ring, 1/5/10/15 minute chips, Mulai/Jeda/Reset) and **Stopwatch** (mm:ss.cc, Putaran, up to 64 laps).
* **Settings:** Jaringan & internet, Perangkat tersambung, Layar, Suara & getaran, Baterai, Sistem, Tentang ponsel and Wallpaper pages
  with a working search filter; toggles and sliders are visual only (as in the prototype).
* **Terminal:** the kernel shell inside the phone (an addition; the prototype has no terminal), as a fifth icon in the grid.
* Pointer, wheel and keyboard on virtio devices and USB; switching modes any number of times; fallbacks: ramfb instead of virtio-gpu, and no display.

## 4. Differences from the RioOS V3 prototype (honest list)

* The prototype's web fonts are not in the package, so the GUI uses **Roboto** (the page's body font), weights snapped to 300/400/500/700,
  **Poppins Bold** where the page uses Paytone One, and **Material Design Icons** where it uses Material Icons. The four `placehold.co` tiles are reproduced
  procedurally. Text therefore matches closely but not pixel for pixel.
* Settings sliders, brightness, volume and dark mode are visual only. Alarms never ring, as in the prototype.
* Messages bubbles fade but do not scale; the "Pesan baru" alert is a small dialog; the chat input is focused automatically.
* Clock: page transitions omit the 0.99/0.95 scale, the time field is 24 h text without a picker, Roboto replaces the monospace face, at most 20 alarms and 64 laps.
* Control centre backdrop blur is isotropic; the dock has no backdrop blur.
* Battery is simulated (starts at 75-89 %, moves by +-1 now and then, stays within 42..100); signal and Wi-Fi icons are fixed.
* No on-screen keyboard (physical or serial keyboards only).
* Re-entering GUI mode restarts at the loading screen and lock screen.

## 5. Not working / limits

* The GUI is **frozen while a long non-idle shell command runs** on the shell thread (only idle, `sleep` and foreground waits call
  `display_idle()`); switch to the serial console or wait. (Interrupt-driven rendering would need locking changes in the shell and was
  rejected as unsafe.)
* The console model is not reflowed when the Terminal app resizes it; long lines are clipped in the app window.
* 2D only: no 3D/virgl, no hardware cursor, no resolution change (fixed 1024x768 scanout), QEMU `virt` only; real hardware was not tested.
* QEMU user networking is untested in the GUI test sessions because the QEMU build used for them has no slirp.
* Rendering is single threaded on the boot CPU. Under QEMU TCG an animated full-screen frame costs several times more than on a
  host CPU, so animations skip frames (they stay on time) instead of staying smooth; idle screens cost nothing.

---

## 6. Memory and CPU

| Item | Value |
|---|---|
| GUI heap (live, after start) | about 7.6 MB (measured in the host test): full-viewport surfaces (512x768 ARGB, 1.5 MB each) for the back buffer, previous frame, windows and transitions, plus decoded images; fonts and icons are read straight from the linked blob |
| Boot stack | 64 KB (was 16 KB); measured peak with the GUI running: 7.9 KB |
| Frame time under QEMU TCG (2 shared host cores) | `display status` after opening/closing apps: 3743 frames, 1362 of them animating, slowest frame 80 ms; static screens present nothing |
| Kernel image growth | about 1.9 MB (asset blob) + GUI code |
| Idle CPU | a static screen does no drawing (`gui_frame()` only checks events and the clock). Since 1.15.1 the shell thread sleeps in `wfi` between ticks when nothing else is ready (see [ARCHITECTURE.md](./ARCHITECTURE.md), *Idle*): QEMU shows about 1-2 % of one host core on the lock and home screens and in the text modes, about 4 % with the stopwatch running (it redraws every frame). Before 1.15.1 the idle loop polled with `yield` and QEMU showed 100 % of a core in every mode, `serial` included. The GUI is polled once per tick, so frames come at up to ~100 per second |

## 7. Files

New: everything under `gui/` and `include/gui/`, `drivers/input.cpp`, `drivers/fwcfg.cpp`, `kernel/display_mode.cpp`, `include/input.h`,
`include/fwcfg.h`, `include/display_mode.h`, `linux|termux|macos/run-gui.sh`, `windows/run-gui.ps1`, `tools/gen_gui_assets.py`,
`tools/build_ref_iconfont.py`, `tools/gui_ref_shot.py`, `tools/gui_compare.py`, `tools/gui_host_build.sh`, `tests/gui_host_test.cpp`,
`tests/gui_host_platform.cpp`, `tests/gui_host.h`, `tests/gui_shot_*.cpp`, `tests/input_host_test.cpp`, `tests/qemu_gui.py`, `tests/qemu_gui_lib.py`, this document.

Changed (minimal edits, no file deleted): `drivers/console.cpp` + `include/console.h` (attach/detach/headless/resize/cell access),
`drivers/virtio_input.cpp` + `drivers/usb.cpp` (hotkeys, Delete/Home/End codes, single reader), `drivers/keyboard.cpp` + `include/keyboard.h`
(dispatcher, `keyboard_inject`), `kernel/kernel.cpp` (display init), `kernel/interrupt.cpp`, `process/thread.cpp`, `process/task.cpp`
(idle hooks), `boot/boot.S` (stack), `kernel/commands.cpp` + `kernel/shell.cpp` (`display`, `startgui`, `stopgui`, `tz`, help),
`kernel/version.cpp` + `include/version.h` (1.15.0, 1.15.1 for the idle change), `linux/build.sh` (module list, host tests), `tests/qemu_regression.py`,
`tests/console_host_test.cpp`, docs. Existing scripts `run.sh` and `run-terminal.sh` are unchanged in behaviour.

## 8. Build

`bash linux/build.sh` compiles the GUI with the kernel's flags
(`--target=aarch64-none-elf -ffreestanding -fno-exceptions -fno-rtti -nostdinc++ -std=c++17 -O1 -Wall -Wextra -Werror -mgeneral-regs-only`),
links `gui_assets.o`, then runs the host tests below. The `termux`, `macos` and `windows` scripts delegate to the same sources
(the module list lives only in `linux/build.sh`).

## 9. Tests

| Test | What it covers |
|---|---|
| `tests/gui_host_test.cpp` (run by `linux/build.sh`, ASan + UBSan) | integer maths, rectangles, colour blending, viewport scaling (12 frame buffer sizes, pointer round trips, letterbox), renderer coverage and **clipping against guard bands** (6000 random draws of every primitive), blur, UTF-8, text wrap/ellipsis, fonts, **damaged asset blobs** (checksum, table corruption fuzz), tweens, scroller, text field, clock/date text, compositor dirty rectangles and present counts, gestures, every app, Terminal available/unavailable, three random-input fuzz runs, allocation-failure injection (gui_start survives every failing allocation point; runtime failures), leak check |
| `tests/input_host_test.cpp` (ASan + UBSan) | dispatcher: shell queue vs GUI sink, USB/virtio ordering, hotkeys, wheel, overflow, batching, re-entrancy, fuzz |
| `tests/console_host_test.cpp` | existing console tests + detach/attach/resize/headless |
| `tests/qemu_gui.py` (sessions `gui apps modes terminal fallback usb`) | real QEMU boots with virtio-gpu: boot into GUI, lock/unlock, every app, clicking, typing, mode switching by hotkey and shell command, Terminal app against the real shell, ramfb fallback, no-display boot, USB keyboard + tablet; screenshots are written as PNG and checked by pixel assertions |
| `tests/qemu_regression.py`, `qemu_devices.py`, `qemu_net_tests.py` | the 1.14 regression suites (the GUI sessions are chained into `qemu_regression.py`; skip with `RIOOS_SKIP_GUITESTS=1`) |
| `tools/gui_ref_shot.py` + `tools/gui_compare.py` (developer) | renders the original page in headless Chromium at the same scale and reports the mean pixel difference per screen (lock 0.74, home 0.94, control centre 8.96, placeholder 0.17, Phone 0.48, Settings 1.73, Messages 0.55/0.35, Clock 0.38, on a 0-255 scale) |

Test results for this release (build, host tests, QEMU sessions, regression) are in `tests/TEST_MATRIX.md`, Round 12.

### Screenshots

Taken from real QEMU runs (`tests/qemu_gui.py`, virtio-gpu, 1024x768 window). The 512x768 viewport is centred; the rest is letterbox.

| | | |
|---|---|---|
| ![Lock screen](img/gui/01_lock.png) | ![Home](img/gui/02_home.png) | ![Phone](img/gui/13_phone_digits.png) |
| Lock screen | Home | Phone |
| ![Messages](img/gui/11_messages.png) | ![Settings](img/gui/11_settings.png) | ![Settings, Sistem](img/gui/15_settings_sistem.png) |
| Messages | Settings | Settings, Sistem page |
| ![Clock](img/gui/14_clock_jam.png) | ![Alarm](img/gui/14_clock_alarm.png) | ![Timer](img/gui/14_clock_timer.png) |
| Clock, Jam | Clock, Alarm | Clock, Timer |
| ![Stopwatch](img/gui/14_clock_stopwatch_lap.png) | ![Terminal app](img/gui/21_terminal_echo.png) | ![Text terminal mode](img/gui/30_text.png) |
| Clock, Stopwatch with laps | Terminal app (real shell) | Text terminal mode (`Ctrl+Alt+F1`) |

## 10. Safe development

Regenerate assets only with `tools/gen_gui_assets.py` (needs the RioOS V3 package, Pillow, the fonts named in the script).
For a quick look without QEMU: `tools/gui_host_build.sh out tests/gui_shot_app.cpp` builds the GUI for the host and writes PPM screenshots.
Add a screen or app by implementing the `App` struct (`title, open, close, paint, event, tick`) in `gui/apps/`, adding the object to
`GUI_MODULES` in `linux/build.sh`, and an icon entry in `gui/desktop/launcher.cpp`.
