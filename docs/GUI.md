# Native GUI (v1.20.0)

RioOS can show a **phone-style desktop** (loading screen, lock screen, home screen, Phone, Messages, Clock, Settings, a
Terminal app and a **Files app** for the kernel's file system, with an **on-screen keyboard** so everything works by touch or
mouse alone; since 1.17.0 with **real alarm sounds, working Settings and a GUI that keeps running during long shell commands**; since 1.18.0 with a **touch screen** that works in Termux:X11 and other touch windows; since 1.19.0 with **Doom**, a portrait game with touch controls; since 1.20.0 with **Browser**, a small web browser for http:// and https:// pages) in the QEMU window. It is a port of the RioOS V3 web prototype (`RIOOS V3/index.html`, `style.css`, `script.js`),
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
| Frame buffer (`drivers/fb.cpp`) | ramfb or virtio-gpu, 1024x768 XRGB, `fb_present_area()` flushes only the dirty rectangle (1.18.1; `fb_present_rows()` for the text console) | **yes: the one and only GPU path** | - | - | low |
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
 QEMU window  <-- virtio-gpu 2D (or ramfb) <-- fb_present_area(x0,y0,x1,y1)     drivers/fb.cpp, virtio_gpu.cpp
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
| `gui/components` | reusable widgets | `ui.cpp` (text, text field, buttons, avatars, icons), `status_bar.cpp`, `navigation.cpp` (home pill), `osk.cpp` (on-screen keyboard) |
| `gui/desktop` | the shell of the phone | `loading.cpp`, `lockscreen.cpp`, `home.cpp`, `launcher.cpp` (opens/closes apps, open/close animation), `notification.cpp` |
| `gui/apps` | applications | `phone.cpp`, `messages.cpp`, `clock.cpp`, `settings.cpp`, `terminal.cpp`, `files.cpp`, `placeholder.cpp` |
| `gui/assets` | blob linked into the kernel | `gui_assets.bin` (fonts, icons, images), `gui_assets.S` |
| `include/gui` | headers | `gui.h` (public API used by the kernel), `platform.h` (what the GUI needs from the kernel), `gfx.h`, `animation.h`, `font.h`, `assets.h`, `ui.h`, `internal.h`, `assets_gen.h` (generated ids) |

`platform.h` also declares the **VFS hooks** of the Files app (`plat_fs_list/stat/read/mkdir/create/rename/remove/space`);
`gui/core/platform_kernel.cpp` maps them onto the kernel's file system calls (`fs_get_child`, `fs_lstat_path`, `fs_read_file`,
`fs_mkdir`, `fs_touch`, `fs_rename`, `fs_rm`, `fs_rm_recursive`, `fs_total/used_sectors`), and the host tests answer them from a fake file tree.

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
  rows to the frame buffer, then calls `plat_present(x0, y0, x1, y1)` (-> `fb_present_area()`) **once per frame** for the bounding rectangle of what changed
  (columns and rows; before 1.18.1 whole rows, i.e. up to twice the pixels because the 512-wide viewport sits in a 1024-wide frame buffer). An idle screen presents
  nothing; a full flush happens only after a mode switch or `comp_force_full()`. Cache maintenance stays in the fb driver.
* **No blocking per frame:** the only device call is the existing polled virtio-gpu flush of the dirty rectangle (`virtio_gpu_flush_area()`: transfer-to-host of that rectangle, then resource flush of it).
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

### Touch screen (1.18.0, input mode in 1.18.1)

A window of QEMU that is touched hands the fingers to a **multi-touch** input device and to nothing else; the tablet that carries the mouse never sees them, which is why a phone screen did nothing before 1.18.0.
`RIOOS_TOUCH_MODE=native` (the default only for GTK on Wayland) therefore adds `-device virtio-multitouch-device` (QEMU 8.1 or newer) and the virtio-input driver
recognises it **by what it reports** (the position range of `ABS_MT_POSITION_X/Y`), not by its name.
**On X11 (Termux:X11, Linux desktops) the default is `pointer` since 1.18.1:** QEMU's GTK window uses the X11 touch id as the slot number and accepts 0-9 only, X11 hands out growing ids (89, 101, ...), so with `native` every touch after the first ten is rejected
(`qemu: warning: Unexpected touch slot number: 89 >= 10`) and the flood of warnings can stall QEMU on a slow terminal. `pointer` sets `GDK_CORE_DEVICE_EVENTS=1` (GTK 3 then uses plain core pointer events and the X server's own touch-to-pointer emulation) and adds no touch device;
the launch scripts also filter QEMU's stderr. See [BUILD_AND_RUN.md](./BUILD_AND_RUN.md), *Touch screen*.

* **First finger = the pointer.** The state machine is `include/touch_mt.h` (header only, so the host test runs the very same code as the driver): slot and
  tracking id decide when a contact starts and ends, the first contact becomes press / move / release at 0..32767 like the tablet, further fingers are
  tracked but ignored until the first one is lifted; when it is lifted the pointer is released at once (the other fingers do not take over), and the next new
  contact starts a new gesture. Everything the GUI knows (taps, drags, flicks, edge swipes, the lock-screen swipe, sliders, the on-screen keyboard) therefore works with a finger
  unchanged, because it receives the same `pointer(x, y, pressed)` events as from the mouse.
* **QEMU quirks handled:** QEMU sends `BTN_TOUCH = 1` for every contact frame and never `BTN_TOUCH = 0`; the driver ignores `BTN_TOUCH` on touch screens and on the tablet (it would otherwise
  look like a button held down for ever). QEMU also sends mouse buttons and the wheel to whichever input device it activated *last*, which can be the touch screen
  (it depends on the order of the devices): the driver passes buttons, the wheel and their `SYN` that arrive on the touch screen on to the mouse, so click and wheel work with either order
  (both orders are tested).
* Touch events from a real touch screen that also sends `ABS_X/ABS_Y` copies of the first contact are handled the same way (those axes are ignored).
* Boot log: `VirtIO input: touch screen ready.`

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

### On-screen keyboard (1.16.0)

`gui/components/osk.cpp`. The keyboard is a **system overlay**, not part of any app: it is drawn after the application window and
below the control centre, the lock screen and the navigation bar, and it sends ordinary `EV_KEY` events to the app in front. A text
field therefore needs no touch code of its own: it works with the keyboard layar exactly as with the physical keyboard (both keep
working side by side).

| Item | Behaviour |
|---|---|
| Who asks | an app calls `app_keyboard_show(mode, focus_rect)` when a field gets the focus and `app_keyboard_hide()` when it loses it. Used by Phone (contact search), Messages (search, message field, new message), Settings (search), Clock (alarm time and label, timer fields), Files (rename / new name dialog) and Terminal (a tap in the window, or the keyboard button in its header, toggles the terminal layout) |
| Layouts | letters (3 pages: letters, numbers + symbols, more symbols), number pad (clock fields) and the **terminal** layout: the letter layout plus an extra row with `Esc`, `Tab`, a sticky `Ctrl` and the four arrow keys (the panel is 40 px taller) |
| Keys | a key acts when the finger is **lifted** on it; sliding to a neighbour key moves the highlight. `Backspace` and the arrows act on press and repeat while held (420 ms delay, then every 55 ms). `Shift`: one tap = next letter capital, a quick second tap = caps lock. A preview bubble shows the pressed character. `Enter` and `Space` as usual; the handle at the top edge hides the panel |
| Placement | the panel slides up from the bottom (240 ms in, 170 ms out) and ends at the top of the navigation strip, so the home pill stays reachable. The app window is **panned up** (`adjustPan`) by exactly as much as is needed to keep the focused field visible |
| Switch | Settings -> **Keyboard layar** (default on) turns the overlay off; with it off the apps keep only the physical keyboard, as in 1.15 |
| Gestures | a touch that starts on the keyboard belongs to the keyboard until the finger is lifted, so typing never scrolls or swipes the app behind it; the home pill (navigation strip) stays free, and closing an app hides its keyboard |

### Files app (1.16.0)

`gui/apps/files.cpp`, the sixth tile of the home screen. It browses the **real VFS** through the same calls the shell uses
(`ls`, `cat`, `mkdir`, `touch`, `mv`, `rm`), so everything that the shell does to a file shows up here and the other way round.

* **Browse:** folder list (folders first, then files; sort by name or size from the menu), navigation with the back arrow (the title is the folder, the line below it the
  full path), a **storage card** at the root (used / total of the kernel disk), an item count on folders, file sizes, symbolic links with a
  link icon (a link to a folder opens it; `Tautan ke ...` shows the target), "Folder kosong" / "Hanya ada file tersembunyi" placeholders.
  Hidden entries (names starting with `.`) are off by default; the menu switches them on.
* **Open:** a text file opens in a viewer (wrapped, monospaced, scrollable), a binary file as a **hex dump** (offset, hex, ASCII). The viewer
  shows the first 64 KB (`Tampilan dipotong: ...` says so); a file above 1 MiB is not opened (`File lebih dari 1 MB`).
* **Rename / delete / info:** every row has a `⋮` button (there is no long press on a touch screen) that opens a bottom sheet: **Buka**, **Ubah
  nama**, **Hapus**, **Info**. Rename asks for the new name in a dialog with the on-screen keyboard (the old name is filled in, caret at the end; existing names
  are refused with `Nama sudah dipakai`, empty names, names with `/` and names above 63 bytes are refused). Delete asks `Hapus item?` first; a
  folder is removed **with everything in it** (the dialog says how many items). Deleting a link removes the link, never its target. Info shows kind, location, size, owner (uid / gid),
  permission bits, modification time (the kernel's UTC epoch shown in the GUI time zone, `tz`) and the link target.
* **Create:** the `+` button makes a **new folder** or **new file** (an empty file), also named in a dialog.
* **Errors are the kernel's:** the GUI runs with the permissions of the logged-in shell user (`user`, uid 1000), so for example `/` is not
  writable and the dialog says `Izin ditolak`; a read-only file system says `Sistem file hanya-baca`; `Operasi gagal` covers the rest. A short
  toast confirms a successful action (`Nama diubah`, `Dihapus`, `Folder dibuat`, `File dibuat`).
* **Menu (header):** Segarkan (refresh), sort by name / size, show / hide hidden files, Info folder.
* **Input:** touch / mouse (tap, drag to scroll with flick, wheel) and the physical keyboard (Up / Down / PgUp / PgDn / Home / End scroll, Esc or Backspace go up one folder or close the viewer, Enter and Esc in dialogs).
* Nothing is cached between openings except the current folder, the sort order and the hidden switch; the listing is read again every time the window
  opens and after every change.

### Doom app (1.19.0)

Seventh icon in the grid (dark red, "DOOM"; after Terminal and Files). The game is **doomgeneric** (the Doom source port, GPL-2) running **inside the kernel** with a small C library of its
own (`games/doom/libc/`, `games/doom/rioos/`), and the data are the free **Freedoom Phase 1** (BSD 3-clause) that is linked into the kernel image (29 MB). The licences are
kept apart, see [`games/doom/NOTICE.md`](../games/doom/NOTICE.md) and [THIRD_PARTY_NOTICES.md](./THIRD_PARTY_NOTICES.md).

**Portrait, on purpose.** The GUI viewport is 512x768, so the app does not rotate: the picture is **512x384** (the engine's 320x200 scaled 8/5 sideways and 1.92 vertically)
at the top and the **touch controls fill the lower half** (y 424-768). Everything is one window of the normal GUI: the title bar shows `DOOM`, the WAD in use and the frame
rate, the **X** at the top right closes the window (the game keeps its state), a swipe up from the bottom goes home as in every app.

| Control | Effect |
|---|---|
| **Stick** (lower left, drag the knob) | walk forward / back and turn left / right; far out = run |
| **TEMBAK** (fire) | Ctrl (hold = keep firing) |
| **AKSI** | Space: open doors, switches, lifts |
| **< Senjata / Senjata >** | previous / next weapon (`[` and `]` in the engine) |
| **OK / Y / N** | Enter / `y` / `n` for the menu and the "really quit?" question |
| chips **AUTO, LARI, GESER, PETA, MENU** | latches: auto fire, run, strafe (stick sideways = side step), the automap (Tab) and the Doom menu (Esc) |
| **the picture itself** | touch = fire, drag sideways = turn (more than 28 px from where the finger landed); not while the menu is open |

Keyboard (virtio or USB, Doom's default keys): arrows move and turn, `,` `.` strafe, Ctrl fire, Space use (in the menu Space and `,` `.` are the typed characters), Shift run, Alt + left / right strafes, `1`-`9` weapons, `[` `]` previous / next weapon, Tab map, Esc menu, Enter / `y` / `n`
in the menu, F1-F12 as in Doom (F2 save, F3 load, F6 quick save, F9 quick load). A key reaches the game for at least 60 ms and at least one game tic, so a quick tap is never lost.
Keys held when the window is closed or the GUI stops are released.

**Life cycle.** Opening the app shows "Memuat game..." and starts the engine after ~0.65 s (starting blocks the GUI for ~1-2 s: the engine's data are restored and the 29 MB
WAD is indexed). Closing the window (X or swipe) **keeps the game** where it was; opening it again resumes without catching up the time that passed. Choosing *Quit game* in the Doom menu
(or an engine error such as a missing level) shows "Game selesai" / "Doom tidak bisa jalan" with a **Main lagi / Coba lagi** button (Enter does the same). Leaving GUI mode (`display terminal`, `stopgui`)
stops the engine and gives the memory back; `display gui` and Doom start again from the start. The engine runs one game tic (35 per second) per GUI frame that is due, so Doom never holds the
shell thread longer than a tic and the rest of the GUI stays responsive.

**Files.** Doom's own folder is `~/games/doom` (`/home/<user>/games/doom`, `/root/games/doom` for root; the GUI acts as the logged-in user, who cannot create folders in `/`). *Save game*
writes `doomsav0.dsg` ... there (Doom names them itself; the menu offers "SAVE n" because a touch screen has no keyboard); *Load game* reads them back. **A WAD of your own put in that folder wins over the built-in one**
(`doom2.wad`, `doom.wad`, `doom1.wad`, `plutonia.wad`, `tnt.wad`, `freedoom2.wad`, `freedoom1.wad`, `freedm.wad`, `chex.wad`, `hacx.wad`, in that order; a file shorter than a WAD header is skipped); commercial WADs are not included. **The disk of RioOS is 16 MB with about 9 MB free**, so a WAD of your own must be small: the shareware `doom1.wad` (~4 MB) fits, `doom.wad` / `doom2.wad` (12-15 MB) do not. Only the main WAD (IWAD) is used, no extra PWADs. A WAD that the engine rejects shows the error screen with the engine's message.

**Memory.** The engine gets a private heap of 14 MB (10 MB when memory is short) that is returned when the game stops; its static data (352 KB, gathered by the linker in `.doom_state`) are saved once and
restored at every start. **The kernel now needs 256 MiB of RAM** (`-m 256M`; the run scripts default to it, `RIOOS_MEM` changes it): the image grew by the 29 MB WAD.
`display status` shows a `Doom:` line (state, WAD, heap, frames).

### Browser app (1.20.0)

Eighth icon in the grid (teal, "www"; after Doom). A **minimal web browser**: it opens `http://` and `https://` pages, follows links, goes back and forward,
and shows the text of a page with headings, lists, quotes, code blocks, rules, simple tables and links. It is original code (no WebKit, no library): the engine
is `gui/web/` (URL parsing, an HTTP/1.1 client, an HTML tokenizer + layout) and runs the same on the host (`tests/web_host_test.cpp`) and in the kernel.

| Part | What it does |
|---|---|
| Toolbar | back, forward, home (the `about:home` page), the **address field** (two lines: page title and address; touch it to type) and **reload / stop** (the ring turns into an X while a page loads). A thin progress bar under it and a status chip ("Mencari alamat server...", "Menyambung...", "Jabat tangan TLS...", "Mengunduh ...") |
| Address field | `Enter` opens it. A text with a scheme (`http://`, `https://`, `file://`, `about:`) is opened as it is; `host/path` without a scheme is `http://host/path`; **text with spaces that is not an address is searched** on `https://lite.duckduckgo.com/lite/?q=...` (spaces become `+`, other characters `%XX`). A typed key on the page starts the edit too |
| Page | drag / flick or the wheel scroll; **tap a link** (colour #8AB4F8, underlined) to open it; arrows, PgUp / PgDn, Space, Home / End scroll; Backspace = back; Esc = stop; `#fragment` links jump inside the page (an unknown fragment shows a toast and does nothing). The scroll position of every history entry is remembered (24 entries) |
| Network | **HTTP/1.1** (`Connection: close`, `Accept-Encoding: identity`), **chunked** bodies, bodies without a length (end at close), up to **8 redirects** (301/302/303/307/308, also to another host or scheme), `<meta http-equiv="refresh">` (up to 10 s, 3 in a row, replaces the entry). **HTTPS is TLS 1.3 with the certificate chain and host name checked** against `/etc/ssl/certs.pem` (+ `certs add`), the same trust store as `httpsget`. Page size is cut at **2 MiB** (toast "Halaman dipotong") |
| Content | `text/html` is laid out; `text/plain` and files with a text extension are shown as text; other types ("tidak didukung") and images are **not** shown. UTF-8 and windows-1252 / ISO-8859-1; characters the built-in fonts do not have are folded to plain letters where there is an obvious one (curly quotes, dashes, accented Latin letters, `€` -> `EUR`) and become `?` otherwise |
| `file:///` | folder listings (up to 400 entries, tap to open) and files up to 1 MiB (text or HTML by extension) of the kernel's file system, as the logged-in user |
| `about:` | `about:home` (a few sites that work without JavaScript, the file system, help), `about:help` (usage and limits), `about:blank` |
| Errors | a message page with a short explanation and a hint: no network ("jalankan dhcp"), name not found, connection refused / timed out, TLS or certificate failure, too many redirects, broken answer, not enough memory. HTTP status >= 400 shows the body of the answer with a toast ("HTTP 404 - Tidak ditemukan"), or a message page when the answer has no body |

**How a page is loaded.** A network call blocks, and the GUI must not nest inside itself, so the load runs as a **deferred job**: the app queues it (`web::job_start`,
`net/web_job.cpp`), the shell runs it at its idle point (right after the prompt, `display_run_deferred()` in `kernel/display_mode.cpp`) and keeps the GUI frames going while it waits for the
network (the pump hooks of 1.17.0). Consequences you can see: **the serial console / shell is busy while a page is loading** (keys typed meanwhile run after it ends); if the shell is
busy with a long command (`sleep 30`) the page says "Menunggu shell (sedang sibuk)..." and starts when the shell is free; **stop** (Esc, or the X in the toolbar) cancels a queued or running load
within a fraction of a second; closing the app or leaving GUI mode abandons it. Time limits: DNS 4 s, connect 6 s, no data for 15 s, 90 s per page. The page is laid out in **time slices of 6 ms per frame**,
so a big page (hundreds of KB) keeps the GUI responsive while it fills in, and a page that is too large for the layout limits (4 MiB of text, 250 000 text runs, 120 000 lines, 8 192 links) is cut instead of failing.

**Diagnostics.** `display browser` prints the state of the app on the shell (address, title, status, toast, loading / layout / done, lines, links, history, scroll, the job state);
`display browser text [n]` prints the first `n` laid-out lines of the page; `display browser find TEXT` prints the window position of the first text run that holds `TEXT` (the QEMU tests use it to tap links).
`display status` has a `Deferred:` line (queued jobs, jobs run, idle checks).

**Not in the first version.** No **CSS** (every page looks the same: one column, the built-in fonts), no **JavaScript**, **no images** (the `alt` text is shown), no **forms** (inputs are not drawn, so no login and no search box on a page; searching is done from the address field), no
**cookies**, no frames, no downloads, no tabs, no bookmarks, no **gzip** (`Accept-Encoding: identity`: a server that insists on compressing fails), no **TLS 1.2** (a server that does not speak TLS 1.3 fails with a TLS message), no proxy, no print and no find in page. Modern sites that are made of JavaScript show little or nothing; sites that serve plain HTML (the home page lists some) work. Real internet sites were **not** tried from the build machine (it has no open network):
the HTTP and HTTPS paths were tested against local servers on a real TAP network in QEMU (see the tests below), which is not the same as every server on the internet.

### Settings that work (1.17.0)

Dark mode, brightness, the three volumes, wallpaper, time zone and the other switches are stored in a text file per user,
`~/.config/rioos/gui.conf` (for the shell user `user`: `/home/user/.config/rioos/gui.conf`, for root `/root/.config/rioos/gui.conf`), and
applied again at the next GUI start. The file is plain `key=value` text (`dark`, `brightness`, `volume_media`, `volume_alarm`, `volume_ring`, `wifi`,
`data`, `hotspot`, `bluetooth`, `vibration`, `saver`, `keyboard`, `wallpaper`, `tz=auto|<minutes>`, `alarms=N` and one `alarm=HH:MM 0|1 label` line per alarm); the reader
accepts anything (unknown keys, bad numbers, missing or duplicated lines, a 1 MB file full of garbage) and clamps every value, so a damaged or hand-edited file
can never stop the GUI. A change is written 700 ms after the last touch (one write for a whole slider drag), nothing is rewritten when the content
did not change, a failed write is retried after 5 s, and leaving GUI mode flushes it. The write is one transaction of the journaled file system.

| Setting | What it does |
|---|---|
| Mode gelap (Layar) | **Off = light theme.** The apps paint dark colours; the compositor converts every painted rectangle into a second window surface with the CSS filter `invert(1) hue-rotate(180deg)` (lightness turns around, hues stay) and shows that one. Only application windows go light; the home screen, lock screen, control centre and on-screen keyboard stay dark, as on the phone this imitates. Wallpaper previews are inverted in advance so they show their real colours |
| Kecerahan (Layar) | **Software dimming**: the frame buffer copy multiplies every channel by `64 + 192 * level / 100` over 256, so level 0 is a quarter of the light (the screen never goes black and cannot be lost) and nothing is recomposed. QEMU has no backlight, so this is the only honest brightness |
| Wallpaper | six wallpapers (the original image and five generated ones) in a 3 x 2 grid with live previews; the choice replaces the wallpaper at once |
| Zona waktu (Sistem) | 16 fixed zones from UTC-12 to UTC+14 and "Ikuti sistem" (the zone given by the machine or by `tz`, which is remembered and restored); sets the GUI clock, the Clock app, the alarms and Files time stamps |
| Suara & getaran | three volumes (media, alarm, ring); dragging one plays a preview (ding, alarm beep, ring-back tone) at that volume when a sound device exists |
| Wi-Fi, data, hotspot, Bluetooth, vibration, battery saver | the **choice is stored and shown, nothing more**: QEMU's `virt` machine has no radios, motor or battery, and the pages say so |

### Alarm, timer and sound (1.17.0)

`gui/core/sound.cpp` synthesises the GUI sounds sample by sample (sine with an optional second harmonic, a 4 ms attack and 8 ms release against clicks,
peak 12000 of 32767 at volume 100, gain = volume squared) and feeds them to the non-blocking PCM stream of the virtio-sound driver one period at a time
from `sound_tick()` (every GUI frame; nothing waits for the sound card). The stream is opened when a sound starts and closed 250 ms after the last one, so the
shell's `sound` command works whenever the GUI is quiet. Without a sound card (no `RIOOS_SOUND=...`, see [DEVICES.md](./DEVICES.md)) everything else
still works and the sliders only store the value.

| Sound | Pattern |
|---|---|
| Alarm | four beeps of 1046 Hz, 120 ms with 80 ms gaps, then silence to 1.5 s, looping until stopped |
| Timer | three beeps of 1319 Hz, 90 ms, then silence to 1.5 s, looping |
| Ring-back tone (Phone, while a call is being made) | 425 Hz, 1 s on / 3 s off, played for the first 1.1 s of the call |
| Slider preview | 660 Hz 120 ms then 880 Hz 300 ms, fading out |

A more important sound is never cut off by a less important one (alarm > timer > ring-back > preview).

**Clock service** (`gui/apps/clock.cpp`, runs every frame whether or not the Clock window is open): an enabled alarm rings when the minute of the GUI clock reaches its
time, including on the lock screen. The check uses the minute of the day, so a jump of the clock (setting the time, a time zone change) neither rings old alarms nor
skips the current one; a gap of up to five minutes (the GUI was busy) is caught up, a larger one is ignored. The ring screen is an overlay above everything with the
alarm label and time: Berhenti (Esc, Enter, Space) stops it, Tunda (S, Tab, Down) snoozes it for 5 minutes, and it stops by itself after 60 s. A running timer rings
"Timer selesai" the same way (Berhenti only), also with the Clock app closed. The three sample alarms of the prototype (07:00 "Bangun pagi" and 21:00 "Tidur" on,
12:30 off) are still the default list, so **they now ring**; switch them off in the Clock app (alarms are saved in `gui.conf`).

### The GUI during long shell commands (1.17.0)

The GUI is drawn by `display_idle()` on the shell thread (see *Display modes and ownership*), so a long command used to freeze the Terminal app.
`include/idle_hook.h` now lets low-level code run the same pump without knowing about displays: `console_putc()` calls it every 256 characters of output,
`net_poll_once()` at its start (ping, DNS, TLS and download waits) and the `sleep` command in its loop. The pump has guards (not inside an interrupt, not while
the display mode is being switched, not re-entered, at most one frame every 8 ms). `display status` prints the **longest gap between two GUI frames**
(`display resetstats` zeroes it); `tests/qemu_gui_v117.py` runs `sleep 3`, `ping` to a silent address, `seq 1 20000` and `find /` and requires every gap
to stay below 400 ms (measured: about 20 ms). Ctrl+C breaks the running command from the serial console, the virtio/USB keyboard and the GUI Terminal alike.

### Render caches (1.17.0)

The home screen was the most expensive thing the GUI draws (blurred shadows of the dock and of the closed control centre, and the icons, redone every frame
of a page swipe). A shadow or icon that has not changed since the previous frame is now kept as a small premultiplied sprite (`ShadowSprite` in `gfx.h`,
`IconSprite` in `home.cpp`) and blitted; the first draw with new arguments is direct and the second builds the sprite, so animations never pay for one. The sprites are
pixel for pixel what the direct draw produces (a host test compares the whole screen with and without them) and are freed with the compositor.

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
* **Clock:** tabs Jam (clock face, big digital time, date), **Alarm** (list with switches and a "Tambah alarm" dialog, up to 20; **they ring since 1.17.0**, with snooze, and are saved),
  **Timer** (progress ring, 1/5/10/15 minute chips, Mulai/Jeda/Reset; rings when it ends) and **Stopwatch** (mm:ss.cc, Putaran, up to 64 laps).
* **Settings:** Jaringan & internet, Perangkat tersambung, Layar, Suara & getaran, Baterai, Sistem, Tentang ponsel, Wallpaper and Zona waktu pages
  with a working search filter. **Since 1.17.0 dark mode (light theme), brightness (software dimming), the three volumes, wallpaper and time zone really work and are saved to disk**;
  the radio / battery switches only store the choice (see *Settings that work*).
* **Terminal:** the kernel shell inside the phone (an addition; the prototype has no terminal), as a fifth icon in the grid.
* **Files:** (1.16.0) browse the kernel's VFS, open text / binary files, rename, delete (folders with their content), info, new folder / new file, storage card; sixth icon in the grid.
* **Doom:** (1.19.0) the Doom engine with the free Freedoom data, portrait with a touch stick, fire / use / weapon buttons and latches; menu, new game, save / load, automap, resume after closing the window; seventh icon in the grid.
* **Browser:** (1.20.0) a minimal web browser: http / https (TLS 1.3, certificates checked), links, history, redirects, `file:///`, text layout without CSS / JavaScript / images; eighth icon in the grid (see *Browser app*).
* **On-screen keyboard:** (1.16.0) letters / numbers / symbols, number pad and a terminal layout; Phone, Messages, Settings, Clock, Files and Terminal can be used completely by touch or mouse. Settings -> Keyboard layar switches it off.
* Pointer, wheel and keyboard on virtio devices and USB; **a touch screen (1.18.0)**: the first finger is the pointer, so tap / drag / swipe / sliders / on-screen keyboard work with a finger in Termux:X11 (1.18.1: as a pointer on X11); switching modes any number of times; fallbacks: ramfb instead of virtio-gpu, and no display.

## 4. Differences from the RioOS V3 prototype (honest list)

* The prototype's web fonts are not in the package, so the GUI uses **Roboto** (the page's body font), weights snapped to 300/400/500/700,
  **Poppins Bold** where the page uses Paytone One, and **Material Design Icons** where it uses Material Icons. The four `placehold.co` tiles are reproduced
  procedurally. Text therefore matches closely but not pixel for pixel.
* Unlike the prototype (where sliders and alarms are decoration), 1.17.0 makes dark mode, brightness, volumes, wallpaper, time zone and alarms real. The light theme is a filter on the application windows only (home, lock screen, control centre and keyboard stay dark).
* Messages bubbles fade but do not scale; the "Pesan baru" alert is a small dialog; the chat input is focused automatically.
* Clock: page transitions omit the 0.99/0.95 scale, the time field is 24 h text without a picker, Roboto replaces the monospace face, at most 20 alarms and 64 laps.
* Control centre backdrop blur is isotropic; the dock has no backdrop blur.
* Battery is simulated (starts at 75-89 %, moves by +-1 now and then, stays within 42..100); signal and Wi-Fi icons are fixed.
* Re-entering GUI mode restarts at the loading screen and lock screen.

## 5. Not working / limits

* Since 1.17.0 the GUI keeps running during long shell commands that print, wait on the network or `sleep` (pump hooks in the console, `net_poll_once` and `sleep`).
  A built-in command that computes for a long time **without printing, using the network or sleeping** (and the waits inside block device drivers) still holds the
  shell thread, so the GUI stops until it returns. (Interrupt-driven rendering would need locking changes in the shell and was rejected as unsafe.)
* **Clock / Settings:** the Alarm tab can add and switch alarms but has **no edit or delete** (as in the prototype; switch an alarm off, or remove its `alarm=` line from `gui.conf` while the GUI is stopped); Wi-Fi, mobile data, hotspot, Bluetooth, vibration and battery saver
  only store the choice; the brightness is a software dimming of the QEMU window, not a backlight. Alarms and the timer ring only **while GUI mode runs** (not in
  `terminal` or `serial` mode, and not while the machine is off); a sound needs a sound card (`RIOOS_SOUND=...`).
* **Touch (1.18.0):** one finger only (the first contact is the pointer; a second finger is ignored, so no pinch, no two-finger scroll, no multi-touch gestures), no pressure / stylus / hover,
  no long-press menu. On X11 (Termux:X11) the finger is a plain pointer (`RIOOS_TOUCH_MODE=pointer`, 1.18.1; in Termux:X11 *Simulated touchscreen* is the safest input mode, see BUILD_AND_RUN.md); `native` (raw multi-touch, QEMU 8.1+ `virtio-multitouch-device`) is for Wayland and
  was verified here only by feeding the event frames through QMP: a real phone screen and Termux:X11 itself were not tried on hardware (the 1.18.0 freeze was found that way: by a user on a phone), and the SDL backend sends mouse events, so it never needed this.
  A **Raspberry Pi touch screen** (DSI / USB HID touch panels on real hardware) is not supported yet: there is no driver for it (the USB HID code handles absolute pointers, not multi-touch reports).
* **Doom (1.19.0):** **no sound or music** (the engine runs without audio); **Doom's own settings (screen size, mouse and key bindings, ...) are not saved between starts** - the engine's config file code is disabled in the source it comes from (only the savegames are kept); one finger only, so you cannot walk and fire with two fingers at the same time: use the **AUTO** chip (auto fire) or let the stick finger fire through the picture; starting the engine blocks the GUI for ~1-2 s; **needs 256 MiB RAM**; the frame rate is whatever QEMU TCG gives (about 34 fps measured here, the game itself is capped at 35); no multiplayer / network game; **it was tested on QEMU (touch fed through QMP and the host GUI test), not on a real phone screen**; the WAD can't be changed without a rebuild except by putting a small one (under ~9 MB, the free space of the 16 MB disk) in `~/games/doom`; **a user WAD was tested only with broken / tiny files** (the order of names, the error screen) because no small valid IWAD was available here - the shareware `doom1.wad` itself was **not** run; Freedoom is not the commercial Doom (other maps, other graphics).
* **Browser (1.20.0):** text only: no CSS, JavaScript, images, forms, cookies, gzip or TLS 1.2; pages are cut at 2 MiB; **the shell is busy while a page loads** (it runs the load; typed keys wait); real internet sites were not tried from the build machine (only local HTTP / HTTPS servers); not tried on a phone screen.
* The console model is not reflowed when the Terminal app resizes it; long lines are clipped in the app window.
* 2D only: no 3D/virgl, no hardware cursor, no resolution change (fixed 1024x768 scanout), QEMU `virt` only; real hardware was not tested.
* **On-screen keyboard:** US letter layout only; no input method, emoji, swipe typing, auto-correct, key sound or long-press accent popups. It
  **pans** the window up instead of resizing it (Android `adjustPan`), so on a short page (for example a chat with two messages) the content that
  is above the focused field is moved off the screen while the keyboard is shown and returns when it is hidden. The keyboard is a single-touch
  device like the rest of the GUI (no two-finger chords; Shift and Ctrl are toggles).
* **Files:** the viewer shows the first 64 KB of a file and does not open files above 1 MiB (the kernel reads the whole file before the GUI can cut it);
  400 entries are shown per folder (the header says `Menampilkan 400 dari N item`); names are limited to 63 bytes; **no copy, move or paste, no
  multi-select, no drag and drop, no search, no editing of file contents** (use `nano` in the Terminal app), no symbolic-link creation. The GUI acts with
  the permissions of the shell user (`user`), so system folders are read-only for it, as in the shell. Time stamps are the kernel's UTC seconds shown in
  the GUI time zone (`tz`), and the kernel's RTC is the only clock.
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
| Frame cost (1.17.0, host `-O2`, `tests/gui_bench.sh`) | page swipe on the home screen **3018 us -> 1040 us per frame** (-66 %), the "home" gesture 1631 -> 592 us, thanks to the shadow and icon sprites; an idle frame costs under 1 us. Under QEMU (`tests/qemu_perf.py`, pointer dragging on the home screen) the host CPU per GUI frame went from 1.70 ms to 1.17 ms (-31 %) |
| Boot / idle / latency (1.17.0, QEMU TCG, median of 3) | prompt after ~0.4 s, idle 1.3-1.8 % of a host core (terminal and GUI), `echo` round trip 4-5 ms, `seq 1 20000` 0.2-0.3 s; none of them changed between 1.16.0 and 1.17.0 |
| Kernel image growth | about 1.9 MB (asset blob) + GUI code; **1.19.0: +29 MB** (the Freedoom WAD) + the engine (~1 MB) + 41 MB of bss, so RAM is 256 MiB |
| Idle CPU | a static screen does no drawing (`gui_frame()` only checks events and the clock). Since 1.15.1 the shell thread sleeps in `wfi` between ticks when nothing else is ready (see [ARCHITECTURE.md](./ARCHITECTURE.md), *Idle*): QEMU shows about 1-2 % of one host core on the lock and home screens and in the text modes, about 4 % with the stopwatch running (it redraws every frame). Before 1.15.1 the idle loop polled with `yield` and QEMU showed 100 % of a core in every mode, `serial` included. The GUI is polled once per tick, so frames come at up to ~100 per second |

## 7. Files

New: everything under `gui/` and `include/gui/`, `drivers/input.cpp`, `drivers/fwcfg.cpp`, `kernel/display_mode.cpp`, `include/input.h`,
`include/fwcfg.h`, `include/display_mode.h`, `linux|termux|macos/run-gui.sh`, `windows/run-gui.ps1`, `tools/gen_gui_assets.py`,
`tools/build_ref_iconfont.py`, `tools/gui_ref_shot.py`, `tools/gui_compare.py`, `tools/gui_host_build.sh`, `tests/gui_host_test.cpp`,
`tests/gui_host_platform.cpp` (fake machine incl. a fake file tree), `tests/gui_host.h`, `tests/gui_shot_*.cpp`, `tests/input_host_test.cpp`, `tests/qemu_gui.py`, `tests/qemu_gui_lib.py`, this document.

1.16.0 adds `gui/components/osk.cpp`, `gui/apps/files.cpp`, the VFS hooks in `include/gui/platform.h` + `gui/core/platform_kernel.cpp`, the keyboard hooks in
`gui/core/gui_event.cpp`, `gui/core/compositor.cpp`, `gui/desktop/launcher.cpp` and the apps, a Files tile in `gui/desktop/home.cpp`, new icons in
`tools/gen_gui_assets.py` / `gui/assets/gui_assets.bin` / `include/gui/assets_gen.h` (folder, file kinds, trash, pencil, info, link, plus, hard disk, ...), and no kernel file outside `gui/`
except `include/version.h` (the file system API that the Files app calls already existed and is unchanged).

1.17.0 adds `gui/core/sound.cpp`, `gui/core/prefs.cpp` (the settings file and the time zone table), `gui/desktop/ringer.cpp` (ring screen), `gui/graphics/wallpaper.cpp`
(previews), `include/idle_hook.h`, `tests/gui_host_v117.inc`, `tests/qemu_gui_v117.py`, `tests/qemu_perf.py`, `tests/gui_bench.cpp` + `tests/gui_bench.sh`; and changes
`gui/apps/{clock,settings,phone}.cpp`, `gui/graphics/{compositor,gfx}.cpp` (light theme, dimming, shadow sprites), `gui/desktop/{home,notification}.cpp` (sprites),
`drivers/virtio_snd.cpp` (non-blocking stream API), `drivers/{console,input,keyboard,uart}.cpp`, `net/netstack.cpp`, `kernel/{commands,display_mode,interrupt}.cpp`
(pump hooks, Ctrl+C, `display resetstats`), `include/types.h` (`int16_t`), `include/version.h` (1.17.0).

1.18.0 adds `include/touch_mt.h` (the multi-touch state machine, header only), `tests/touch_host_test.cpp`, `tests/qemu_gui_touch.py`, the `-device virtio-multitouch-device` lines in
the `run-gui` / `run-terminal` scripts (`termux/`, `linux/`, `macos/`, `windows/`), and changes `drivers/virtio_input.cpp` (touch screen detection, contact handling, routing of mouse
buttons and the wheel that QEMU sends to the touch device, event queue 8 -> 64 buffers, the swapped `BTN_GEAR_UP` / `BTN_GEAR_DOWN` codes), `tests/qemu_gui_lib.py` (finger helpers, `RIOOS_TEST_TOUCH`),
`linux/build.sh`, `include/version.h` (1.18.0). The GUI itself (`gui/`) is unchanged: it receives the same pointer events as from the mouse.

1.20.0 adds the Browser: `gui/apps/browser.cpp` (the app), `gui/web/` (`web_url.cpp`, `web_http.cpp`, `web_html.cpp`, `web_chars.cpp`; the engine, portable), `include/web.h`, `net/web_job.cpp` + `include/web_job.h` (the kernel side of the
network job: DNS, TCP, TLS 1.3), `display_defer()` / `display_run_deferred()` (`include/display_mode.h`, `kernel/display_mode.cpp`, called from the shell's idle point in `kernel/shell.cpp`), the `plat_web_*` / `plat_busy_ms()` calls of `include/gui/platform.h` (`gui/core/platform_kernel.cpp`),
`app_browser` (`include/gui/gui.h`, `include/gui/internal.h`, `gui/desktop/home.cpp`: the grid has 8 icons and the dock starts at index 8; `gui/core/gui.cpp`: `browser_app_shutdown()`), the `display browser` command, `linux/build.sh` (module list, `web_host_test`), `include/version.h` (1.20.0).
**It also fixes a bug of the serial driver** (`drivers/uart.cpp`): a key typed while a command or a deferred job ran was queued by the job-key poller, but `uart_getc()` read the hardware FIFO only, so `uart_has_data()` stayed true while `uart_getc()` waited
for another key, and the shell never came back to its idle point (deferred jobs and anything else that runs there did not start); `uart_getc()` now takes the queued keys first, so type-ahead runs after the command.

1.19.0 adds Doom: `gui/apps/doom.cpp` (the app), `games/doom/` (the engine `engine/`, the C library `libc/`, the platform layer `rioos/`: `rio_doom.c`, `doom_host.cpp`, `doom_wad.S`, `rlibc_*.c`, `rio_jmp.S`; `COPYING`, `NOTICE.md`, `wad/`), the `.doom_state` section in the linker script, `plat_doom_*` and `plat_keys_poll` in `gui/core/platform_kernel.cpp` + `include/gui/platform.h`,
`app_doom` (`include/gui/gui.h`, `include/gui/internal.h`, `gui/desktop/home.cpp`, `gui/core/gui.cpp`), the `Doom:` line of `display status` (`kernel/display_mode.cpp`), `RIOOS_RAM_SIZE` 256 MiB (`include/memory.h`, `memory/mmu.cpp`, `memory/memory.cpp`), `RIOOS_MEM` default 256M in every run script, `linux/build.sh` (step 5c: engine + libc), tests (`tests/gui_host_v119.inc`, fake engine in `tests/gui_host_platform.cpp`, session `doom` in `tests/qemu_gui.py`), `include/version.h` (1.19.0).

1.18.1 fixes the freeze of the touch screen in Termux:X11 and cuts the cost of a frame on the host: the `run-gui` / `run-terminal` scripts (`termux/`, `linux/`, `macos/`, `windows/`) get `RIOOS_TOUCH_MODE`
(`pointer` on X11, see above), `RIOOS_ZOOM`, `RIOOS_GL` and a stderr filter; the platform call `plat_present()` now takes a rectangle (`include/gui/platform.h`, `gui/core/platform_kernel.cpp`, `gui/graphics/compositor.cpp`),
`fb_present_area()` (`drivers/fb.cpp`, `include/fb.h`) and `virtio_gpu_flush_area()` / `virtio_gpu_flush_pixels()` (`drivers/virtio_gpu.cpp`) send and flush only that rectangle, and `fbinfo` prints the frame buffer address and
the pixels sent so far. New tests: `tests/run_scripts_test.sh` (launcher scripts against a fake QEMU, run by `linux/build.sh`), `tests/qemu_gui_flush.py`, rectangle checks in `tests/gui_host_test.cpp` (1:1 and scaled frame buffers),
`tests/gui_host_platform.cpp` (`plat_present` with a rectangle), `include/version.h` (1.18.1).

Changed (minimal edits, no file deleted): `drivers/console.cpp` + `include/console.h` (attach/detach/headless/resize/cell access),
`drivers/virtio_input.cpp` + `drivers/usb.cpp` (hotkeys, Delete/Home/End codes, single reader), `drivers/keyboard.cpp` + `include/keyboard.h`
(dispatcher, `keyboard_inject`), `kernel/kernel.cpp` (display init), `kernel/interrupt.cpp`, `process/thread.cpp`, `process/task.cpp`
(idle hooks), `boot/boot.S` (stack), `kernel/commands.cpp` + `kernel/shell.cpp` (`display`, `startgui`, `stopgui`, `tz`, help),
`kernel/version.cpp` + `include/version.h` (1.15.0, 1.15.1 for the idle change, 1.16.0 for the on-screen keyboard and Files, 1.17.0 for sound, settings and the pump hooks), `linux/build.sh` (module list, host tests), `tests/qemu_regression.py`,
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
| `tests/qemu_gui.py` (sessions `gui apps modes terminal fallback usb osk files doom doomwad`) | real QEMU boots with virtio-gpu: boot into GUI, lock/unlock, every app, clicking, typing, mode switching by hotkey and shell command, Terminal app against the real shell, ramfb fallback, no-display boot, USB keyboard + tablet; **`osk`** (15 checks, real shell): the keyboard slides up in the Terminal app, panel colour and key labels, a command typed by taps only runs in the shell, Backspace and Shift, the handle hides it; the Settings search field raises it and typing filters the list; Messages pans the input bar above it, the typed text shows and a message typed by taps is sent; GUI still running, stack peak below half, no dropped keys (Phone, Clock and the Settings switch are covered by the host tests); **`files`** (29 checks): browse `/`, folders, links, viewer (text and hex), sheet, info, rename by on-screen keyboard taps, new folder / new file, delete of file, link and folder with content, link target kept, `Izin ditolak` at `/`, reopen, no leaks, shell still healthy; screenshots are written as PNG and checked by pixel assertions |
| `tests/web_host_test.cpp` (ASan + UBSan, run by `linux/build.sh`) | 1.20.0: the web engine without the kernel: URL parse / resolve / normalise, character folding, the incremental HTTP parser (status line, headers, chunked, close-delimited, byte-by-byte feeding), `fetch()` with a fake transport (redirects, errors, cancel, limits), the HTML layout (one go vs 1 ms time slices must give the same lines, invariants after every test), fuzzing (random bytes, prefixes, mutations, deep nesting), size limits and a failing-allocation sweep: **24203 checks** |
| `tests/gui_host_v120.inc` (part of `gui_host_test.cpp`) | 1.20.0: the Browser app against a fake web (`plat_web_*`): icon and layout, loading and the status chip, address field and search, back / forward / reload / stop, links and fragments, redirects and meta refresh, errors, `file:///`, scrolling, big pages in time slices, failing allocations |
| `tests/qemu_browser.py` (sessions `nonet main tls`, **real kernel on a TAP network**) | 1.20.0: Browser against a local Python HTTP server and `tests/tls_multi_server.py` (TLS 1.3): home page, the error page without a network, a typed address, tapping links by their position, history, fragments, redirects and a redirect loop, chunked and close-delimited bodies, 404 with / without a body, text/plain, binary content, meta refresh, a 500 KB page and a 3 MiB page (cut at 2 MiB), stop by Esc and by the toolbar button (the connection is closed), closing the app during a load, a busy shell (the page waits and loads), type-ahead, refused connection, DNS failure, search, `file:///`; HTTPS with and without the CA, self-signed, expired, TLS to a plain HTTP port. Needs root, `/dev/net/tun` and python `cryptography`; chained into `qemu_regression.py` (skip with `RIOOS_SKIP_BROWSERTESTS=1`) |
| `tests/gui_host_v119.inc` (part of `gui_host_test.cpp`) | 1.19.0: the Doom app against a fake engine: the icon opens it, layout, loading and start, the picture mapping (palette, 8/5 scaling), every button, the stick (walk, run, strafe, dead zone, one finger only), latches, aim by dragging the picture, menu behaviour, Esc / X / Enter rules, close and resume, end of game and restart, engine error, key release when the window closes or the GUI stops, no stuck keys under a random-touch fuzz, no leaks |
| `tests/doom_libc_host_test.c` (run by `linux/build.sh`) | 1.19.0: the small C library of the Doom port (heap, printf / sscanf, string, ctype, number functions, qsort) against the host's C library: 442195 checks; it found a real bug (`%#x` of 0) |
| `tests/qemu_gui.py` session `doomwad` (10 checks, real kernel) | 1.19.0: a file in `~/games/doom` wins over the built-in WAD (a broken `doom1.wad` gives the error screen with the engine's message and a **Coba lagi** button), `doom2.wad` is chosen before `doom1.wad`, a file shorter than a WAD header is skipped, Freedoom runs after the broken files are removed, no CPU exception |
| `tests/qemu_gui.py` session `doom` (45 checks, real engine) | 1.19.0: Doom starts from the icon in real QEMU (256 MiB), title / menu pixels, new game, the stick moves the player, fire, the latches, close and reopen resumes, save and load (F2 / F3) with a file in `~/games/doom`, quit and *Main lagi*, leaving GUI mode frees the heap, restart after a GUI restart, GUI and shell still healthy, fps shown |
| `tests/touch_host_test.cpp` (ASan + UBSan, run by `linux/build.sh`) | 1.18.0: the multi-touch state machine of `include/touch_mt.h` with frames shaped like QEMU's GTK window sends them (tap, drag, re-tap, two and ten fingers, the first finger lifted first, out-of-range slots and values, a 4.8-million-event fuzz) |
| `tests/qemu_gui_touch.py` (sessions `detect finger mixed`) | 1.18.0, real QEMU with `virtio-multitouch-device`, fingers fed through QMP the way the GTK window feeds them: boot message, swipe-to-unlock, tap, the second finger ignored, the first finger released while another is down, no stuck press, a finger dragging the brightness slider, ten random fingers, mouse + fingers + wheel with the touch device before and after the tablet |
| `tests/run_scripts_test.sh` (run by `linux/build.sh`) | 1.18.1: the six `run-gui.sh` / `run-terminal.sh` launchers against a fake QEMU: touch mode (`auto`, `pointer`, `native`, `off`, `RIOOS_TOUCH=0`, X11 / Wayland / SDL / Cocoa), `RIOOS_ZOOM`, `RIOOS_GL`, the stderr filter (a 20000-line warning flood becomes one note, other messages and stdout pass), QEMU's exit status, a bad mode is refused (208 checks) |
| `tests/qemu_gui_flush.py` (sessions `fidelity economy ramfb`) | 1.18.1, real QEMU: after unlock, apps, wheel scrolling, the brightness slider (whole-picture dimming), control centre, Terminal and a burst of swipes, the picture QEMU shows (`screendump`, guest stopped) equals the guest frame buffer read from guest memory (`pmemsave`) pixel for pixel - with virtio-gpu and with ramfb; the pixels sent per flush stay inside the viewport and idle sends nothing |
| `tests/gui_host_v117.inc` (part of `gui_host_test.cpp`) | 1.17.0: settings file format and a fuzz of it, time zone table, persistence (debounce, one write per drag, no rewrite of the same content, restart reads it back), light theme and dimming pixel by pixel, wallpapers and previews in both themes, synthesised sound (frequency, envelope, volume, priority, device vanishing mid-sound), the alarm service (minute detection, catch-up, snooze, clock jumps, no sound card, ring screen), timer ring, Phone ring-back tone, every Settings page, **render caches (the screen with and without sprites is identical)**, no leaks |
| `tests/qemu_gui_v117.py` (sessions `pump ctrlc persist sound`) | real QEMU: GUI frame gaps during `sleep`, `ping`, `seq 1 20000`, `find /`; Ctrl+C from serial, virtio keyboard and the GUI Terminal; dark mode, brightness, wallpaper and time zone survive a reboot with the same disk image and the file reads back; the alarm and timer reach a virtio-sound device (QEMU `wav` capture: frequencies, burst pattern, volume as amplitude, stop on Berhenti, ring on the lock screen) |
| `tests/qemu_perf.py`, `tests/gui_bench.sh` (developer) | boot / idle CPU / latency / throughput / GUI cost per frame on QEMU for two builds side by side, and the host cost of a GUI frame per scenario (`bash tests/gui_bench.sh prof` prints a gprof profile) |
| `tests/qemu_regression.py`, `qemu_devices.py`, `qemu_net_tests.py` | the 1.14 regression suites (the GUI sessions are chained into `qemu_regression.py`; skip with `RIOOS_SKIP_GUITESTS=1`) |
| `tools/gui_ref_shot.py` + `tools/gui_compare.py` (developer) | renders the original page in headless Chromium at the same scale and reports the mean pixel difference per screen (lock 0.74, home 0.94, control centre 8.96, placeholder 0.17, Phone 0.48, Settings 1.73, Messages 0.55/0.35, Clock 0.38, on a 0-255 scale) |

Test results for this release (build, host tests, QEMU sessions, regression) are in `tests/TEST_MATRIX.md`, Round 19 (1.20.0); Round 18 is 1.19.0, Round 17 is 1.18.1, Round 16 is 1.18.0, Round 15 is 1.17.0, Round 14 is 1.16.0 and Round 12 the 1.15.0 GUI release.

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
| ![Files, root](img/gui/40_files_root.png) | ![Files, folder](img/gui/41_files_folder.png) | ![Files, viewer](img/gui/42_files_viewer.png) |
| Files, storage root | Files, a folder | Files, text viewer |
| ![Files, sheet](img/gui/43_files_sheet.png) | ![Files, info](img/gui/44_files_info.png) | ![Files, rename](img/gui/45_files_rename_osk.png) |
| Files, row menu | Files, Info | Files, rename with the on-screen keyboard |
| ![Files, delete](img/gui/46_files_delete.png) | ![Files, permission denied](img/gui/47_files_permission.png) | ![Terminal with keyboard](img/gui/50_osk_terminal.png) |
| Files, delete confirmation | Files, `Izin ditolak` at `/` | Terminal app with the on-screen keyboard |
| ![Settings with keyboard](img/gui/51_osk_settings.png) | ![Messages with keyboard](img/gui/52_osk_messages.png) | |
| Settings search with the keyboard | Messages, chat with the keyboard | |

## 10. Safe development

Regenerate assets only with `tools/gen_gui_assets.py` (needs the RioOS V3 package, Pillow, the fonts named in the script).
For a quick look without QEMU: `tools/gui_host_build.sh out tests/gui_shot_app.cpp` builds the GUI for the host and writes PPM screenshots.
Add a screen or app by implementing the `App` struct (`title, open, close, paint, event, tick`) in `gui/apps/`, adding the object to
`GUI_MODULES` in `linux/build.sh`, and an icon entry in `gui/desktop/launcher.cpp`.
