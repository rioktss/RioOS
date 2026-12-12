# RioOS Roadmap

RioOS is a long-term learning project. The roadmap is directional rather than a promise of specific release dates.

## P5 — Per-process userspace isolation (v1.12.0)

Implemented in this source baseline:

- PID-keyed EL0 address spaces with private page-table roots and private L3 tables for the executable image and stack ranges.
- Physical frames allocated for mapped ELF load segments and a private 64 KiB userspace stack; the lower stack region is left unmapped as a guard.
- ELF segment data is copied through kernel aliases into owned frames rather than writing to a shared fixed virtual image.
- Address-space activation/deactivation switches TTBR0_EL1 and invalidates stale translation state.
- PCB support to save and restore the 31 general-purpose registers, ELR, SPSR, and EL0 stack pointer at exception boundaries.
- User mappings and stack backing frames are released when the process finishes or loading fails.

Deferred at the time of P5 (done in 1.14.0, see [MULTITASKING.md](./MULTITASKING.md)): per-task kernel stacks, safe resume from IRQ/syscall exit and timer preemption.

## Near-term goals

### Kernel stability

- harden interrupt and timer paths
- extend cooperative kernel threads toward validated preemption only after IRQ/input safety tests
- implement scheduler-driven resume of saved EL0 exception frames on per-process kernel stacks before claiming process-level multitasking
- improve exception and fault diagnostics
- increase regression-test coverage

### Filesystem and storage

- strengthen VFS edge-case handling
- expand filesystem tests
- document on-disk structures
- improve recovery/error reporting

### Userspace

- complete pipe integration into the shell and arbitrary userspace process pipelines
- connect retained EL0 CPU contexts to a validated process scheduler and exception-return switch path
- add descriptor inheritance through `fork()` only after real process context switching is available
- expand the small userspace toolset
- improve the userspace API documentation
- make ELF loading diagnostics easier to understand

## P1 descriptor and pipe baseline (v1.7.0)

Implemented in this increment:

- descriptor tables keyed by process PID, with separate local descriptor numbers
- shared open-file descriptions and shared offsets for `dup`/`dup2`
- bounded non-blocking kernel pipes exposed through syscalls and userspace helpers
- host regression tests for PID isolation, duplicate descriptors, EOF, `EAGAIN`-style results, and `EPIPE`-style errors

Not implemented in this increment: real `fork()`/`wait()` or concurrent ELF processes. The current user runner enters one shared EL0 virtual window synchronously; adding process syscalls without independent address spaces and saved CPU contexts would falsely imply functionality and risk kernel integrity.


## P2 filesystem and permission baseline (v1.8.0)

Implemented in this increment:

- persistent UID/GID metadata stored in unused inode reserved bytes without changing the 128-byte inode layout
- conservative migration of legacy metadata: system-tree entries become root-owned, while entries inside `/home/user` and `/storage/home` become UID/GID 1000
- central owner/group/other permission checks for path traversal, file reads/writes, create/delete/rename, `chmod`, and `chown`
- `stat`, `chown`, and bounded `truncate` shell commands
- `SYS_FS_STAT`, `SYS_FS_TRUNCATE`, and `SYS_FS_CHMOD` plus userspace helpers
- executable permission required by the ELF loader; raw-disk reads/writes/cache flush require root
- regression tests for denied access, owner chmod, metadata persistence/migration, truncate zero-fill, and syscall credential restoration

The root password `123` is a development/demo credential embedded in source; it is not suitable for a security-sensitive deployment. This educational OS still has a single global shell role rather than separate per-process credential structures. Timer IRQ remains disabled during normal boot.

## Medium-term goals

### Hardware and drivers

- improve VirtIO robustness
- expand device support where useful to the educational goals
- make driver boundaries clearer

### Networking

- add TCP state machine, retransmission, connection teardown, and socket lifecycle tests
- add ARP cache expiry and safer neighbor update policy
- consider DHCP/configuration after UDP/DNS runtime validation
- add more deterministic host/QEMU tests
- document the packet path from device to shell/API

### Tooling

- improve repeatable QEMU testing
- document reproducible development environments
- make build failures easier to diagnose

## Long-term direction

RioOS should become a compact but meaningful ARM64 teaching operating system where a new developer can go from:

```text
boot.S
  ↓
CPU + exceptions
  ↓
MMU + memory
  ↓
interrupts + timer
  ↓
processes + scheduler
  ↓
syscalls
  ↓
filesystem + devices
  ↓
ELF userspace
  ↓
shell and applications
```

and understand the complete path.

## What will not change

The project's educational character is important. RioOS does not need to become a giant kernel to be successful.

The preferred direction is:

- understandable code over unnecessary complexity
- reproducible builds over opaque tooling
- tests over guesswork
- documentation alongside implementation
- small, reviewable subsystems

## Community-driven roadmap

Ideas, bug reports, documentation improvements, tests, and thoughtful pull requests are welcome. The roadmap can change as contributors discover better ways to teach and implement the system.


## P3 networking baseline (v1.9.0)

Implemented in this increment:

- bounded owner-PID-scoped UDP socket handles with bind, sendto, recvfrom, close, and per-process cleanup
- IPv4 header validation, fragment rejection (reassembly is not implemented), UDP length/checksum validation, and UDP transmit checksums
- receive queues are bounded; full queues drop newest datagrams and track drops internally; timeout is polling-based
- DNS A-record queries over UDP with QNAME validation, compressed-name bounds/loop handling, response ID/source checks, configurable DNS server, and QEMU's default `10.0.2.3` resolver
- UDP and DNS syscall wrappers for EL0 with userspace pointer validation
- shell commands `ifconfig`, `nslookup`, `httpget` (plain HTTP over outbound TCP), and root-only `dnsserver <ipv4>`
- outbound TCP connect/send/receive/close API and syscall wrappers for EL0
- host tests exercise ARP neighbor learning, malformed IPv4 rejection, UDP send/receive and DNS, TCP handshake/ACK/data/FIN, and owner isolation

Still limited: TCP is a bounded client only (no listen/accept, congestion control, options negotiation, or out-of-order reassembly); HTTPS/TLS is not implemented; UDP/TCP handles are separate from file descriptors; DNS resolves A records only; configuration is static (QEMU user-net default); IPv4 fragments are rejected; and real QEMU packet exchange must still be tested on a host with `qemu-system-aarch64`. No timer IRQ is enabled by default.


## P4 SMP, driver and framebuffer foundations (v1.10.0)

Implemented in this increment:

- CPU Affinity-0 reporting and an explicit one-online-CPU/SMP-disabled contract
- atomic acquire/release spinlock and try-lock primitives, documented as groundwork only
- framebuffer surface bounds handling, clearing of glyph background pixels, cursor clamping, and text-row scrolling
- host framebuffer tests using a caller-supplied RAM surface (no fixed physical address touched by host tests)
- VirtIO-Net RX descriptor length checks, no silent frame truncation, and buffer recycling for rejected but validly indexed packets
- `smp` and `fbinfo` shell diagnostics
- GitHub Actions CI for clean build, host regression tests, and release verification

Not implemented: secondary CPU release, per-CPU stacks/state, interrupt routing for multiple CPUs, system-wide SMP locking, general USB/HID input, a full desktop window manager, dynamic RPK execution, or timer preemption. Do not enable SMP by editing only the online CPU count; the boot and driver invariants must be completed together.


## Terminal window and live timer IRQ (v1.13.0)

- Removed the pixel UI (`ui/`, `apps/*.rpk`, `assets/`, `run-ui` scripts, UI docs and tests).
- Added a framebuffer text terminal (`drivers/console.cpp`) with DejaVu Sans Mono, Linux-console colours, ANSI handling, 2000-line scrollback and mouse-wheel / Shift+PageUp scrolling; `run-terminal` shows only the shell in the QEMU window.
- Enabled the 100 Hz timer IRQ at boot and while EL0 programs run (`SPSR 0x340`); it only counts ticks - preemptive process switching is still deferred.
- Still needs a runtime acceptance run on `qemu-system-aarch64`.



## Preemptive multitasking (v1.14.0)

- Timer-driven preemption of EL0 on every CPU; several ELF programs run concurrently.
- Scheduler: `SCHED_FIFO`/`SCHED_RR` (1..99, 95 % throttle), weighted-vruntime `SCHED_OTHER`/`SCHED_BATCH`, `SCHED_IDLE`, nice, per-task CPU affinity, priority inheritance.
- 1:1 threads with per-task 32 KiB kernel stacks and guard pages, TLS, futex (PI, robust, requeue, bitset), pthread/semaphore library, cancellation.
- Fixed-size tables (processes, run queue, descriptors, pipes, sockets, ...) replaced by dynamic ones; `poll`/`qsort` limits removed.
- Remaining architectural limits: big kernel lock, <= 8 CPUs, 256 MiB RAM, QEMU-only testing. Details: [MULTITASKING.md](./MULTITASKING.md).


## Idle with wfi (v1.15.1)

- The shell thread sleeps in `wfi` when nothing is ready (single CPU): idle QEMU uses ~1-2 % of a host core instead of 100 % in `serial`, `terminal` and `gui`
  mode; polled devices are served once per 100 Hz tick or at the next sleeper's deadline. Details: [ARCHITECTURE.md](./ARCHITECTURE.md), *Idle*.
- Tests: `tests/qemu_idle.py` (host CPU of the QEMU process per mode and per wait, command latency, `sleep` accuracy, background tasks, `irq off` /
  `irq stagec 1`, GUI frame rate), chained into `qemu_regression.py` (skip with `RIOOS_SKIP_IDLETESTS=1`).
- Not done: interrupt-driven input (virtio-input / UART / USB IRQs) so that the wake-up is event-driven instead of tick-driven; busy-wait loops inside
  network commands still spin while the command runs.

## Native GUI and display modes (v1.15.0)

- New native GUI (`gui/`): freestanding C++17 port of the RioOS V3 web prototype - loading, lock and home screens, control centre,
  notification banner, Phone, Messages, Clock (clock, alarm, timer, stopwatch), Settings and a Terminal app that drives the real shell.
- Own software renderer (anti-aliased shapes, blur, shadows, fonts, icons) and a dirty-rectangle compositor on the existing frame buffer
  (ramfb / virtio-gpu 2D); assets from the RioOS V3 package are embedded in the kernel image.
- Display modes `serial` / `terminal` / `gui`, switched with `Ctrl+Alt+F1/F2` or `display`; boot mode from fw_cfg (`run-gui` scripts); GUI never
  draws over the console and the UART shell always works.
- One input dispatcher for virtio-input and USB keyboards and tablets.
- Host tests with sanitizers for the renderer, scaling, asset validation, gestures, apps, compositor, input dispatcher and allocation failures;
  QEMU sessions with screenshot checks. See [GUI.md](./GUI.md).
- Not done: interrupt-driven rendering (since 1.17.0 the GUI no longer pauses during long commands that print, use the network or sleep, but still does during silent computation), GPU acceleration, other
  resolutions, real hardware. (The on-screen keyboard was done in 1.16.0.)

## On-screen keyboard and Files app (v1.16.0)

- **On-screen keyboard:** a system overlay with letters (3 pages), number pad and terminal layouts (Esc / Tab / Ctrl / arrows), Shift and caps lock,
  key repeat, preview bubble, adjustPan placement and a Settings switch; Phone, Messages, Settings, Clock, Files and Terminal now work fully by touch
  or mouse.
- **Files app:** browse the real VFS, text viewer and hex dump, rename, delete (files, links, folders with their content), info, new folder / new file,
  storage card, hidden-file switch and sort; kernel errors (`Izin ditolak`, read-only file system, name in use) are shown as they are. New VFS hooks in
  `include/gui/platform.h`, implemented on the kernel file system API.
- Tests: host tests (68614 checks, ASan + UBSan), `tests/qemu_gui.py` sessions `osk` and `files` on the real kernel, chained into `qemu_regression.py`.
  See [GUI.md](./GUI.md) and `tests/TEST_MATRIX.md`, Round 14.
- Not done: copy / move / paste, multi-select, search and file editing in Files; images in the viewer; input methods, emoji and swipe typing on the keyboard;
  resizing instead of panning the window; two-finger input.

## Sound, working Settings, responsive GUI (v1.17.0)

- **Alarms and timer ring** through the virtio-sound driver (synthesised beeps, volume as amplitude), with a ring screen (stop / snooze), on the lock screen too; the Phone app plays a ring-back tone.
- **Settings that work:** dark mode (light theme for the application windows), brightness (software dimming), three volumes with a preview sound, wallpaper (six, with previews), time zone (16 zones + follow the system); saved to `~/.config/rioos/gui.conf` and restored at the next start, alarms included.
- **The GUI keeps running** during long shell commands that print, wait on the network or `sleep` (pump hooks), and Ctrl+C breaks them from the serial console, the keyboard and the GUI Terminal.
- **Optimisation, measured:** shadow and icon sprites cut a home screen swipe frame from 3.0 ms to 1.0 ms (host) and the QEMU host CPU per frame while dragging from 1.70 ms to 1.17 ms; boot (~0.4 s), idle (1-2 % of a core) and command latency (~5 ms) were already low and did not change.
- Tests: host tests (75620 checks, ASan + UBSan), `tests/qemu_gui_v117.py` on the real kernel, chained into `qemu_regression.py`. See [GUI.md](./GUI.md) and `tests/TEST_MATRIX.md`, Round 15.
- Not done: Wi-Fi / Bluetooth / mobile data / battery as real devices (QEMU `virt` has none), a real backlight, edit or delete of alarms, per-app volume, alarms while GUI mode is off (`terminal`, `serial`), a Settings page for the sound card (rate, device), light theme for the home and lock screens.

## rioos.iso (v1.21.0)

- **Done:** `build/rioos.iso`: `build/kernel.elf` + `storage/disk.img` + a small UEFI loader in one El Torito CD image that boots in QEMU `virt` with UEFI firmware and nothing else attached (`linux/build-iso.sh`, `linux/run-iso.sh`, `tools/mkiso.py`, `boot/uefi/`); a **RAM-disk root backend** in the kernel (a live session; an attached formatted disk takes over and persists); `.github/workflows/ci.yml` builds and boots the image and **publishes it as a GitHub release asset** (rolling `latest` on the default branch, `<tag>` on tags `v*`).
- Tests: `tests/qemu_iso.py` (37 checks), `tests/iso_smoke.py` (the CI gate), chained into `tests/qemu_regression.py`.
- Not done: **real hardware** (only QEMU TCG with EDK II was tried), an image that can also be written to a USB stick (hybrid GPT), a **persistent** ISO session (an overlay on an attached disk), booting at EL1 (the kernel's PSCI-over-`smc` needs `virtualization=on`), memory sizes other than 256 MiB, Secure Boot, other firmware than EDK II (U-Boot EFI, Apple, ...).

## Browser (v1.20.0)

- **Done:** a **Browser** app in the GUI (eighth icon): URL parser, an HTTP/1.1 client (chunked, close-delimited bodies, 8 redirects, meta refresh), HTTPS over the kernel's TLS 1.3 with certificate and host name checks, an HTML reader that lays a page out as styled text
  (headings, paragraphs, lists, quotes, code, simple tables, rules, links, anchors, image alt text; UTF-8 and windows-1252), `file:///` folders and files, `about:` pages, history of 24 pages with scroll positions, stop / reload, address field with search (DuckDuckGo Lite), error pages in Indonesian.
  Loading is a **deferred job** that the shell runs at its idle point while the GUI keeps drawing; the layout is time-sliced (6 ms per frame). The engine is portable (`gui/web/`, `include/web.h`) and tested on the host.
  Also fixed: `uart_getc()` hung the shell's idle loop after a key was typed while a command ran (the key was queued but never read).
- Tests: `tests/web_host_test.cpp` (the engine, 24203 checks, ASan + UBSan), `tests/gui_host_v120.inc` (the app against a fake web), `tests/qemu_browser.py` (the real kernel on a TAP network against local HTTP / HTTPS servers), chained into `qemu_regression.py`. See `tests/TEST_MATRIX.md`, Round 19.
- Not done: **CSS** (colours, fonts, layout), **JavaScript**, **images**, **forms** and POST (no login), **cookies**, **gzip / deflate** (needs an inflate), **TLS 1.2** (many servers still need it), tabs, bookmarks, downloads, find in page, text selection / copy, a proxy,
  loading in the background without holding the serial console (a kernel thread for the job), a trial on the real internet and on a phone screen. A real browser (a JavaScript engine and a CSS layout) is a project of its own.

## Doom (v1.19.0)

- **Done:** a Doom app in the GUI: the doomgeneric engine (GPL-2) runs inside the kernel as a cooperative task (one game tic per GUI frame, `.doom_state` snapshot so it can be left and entered again, exit() / I_Error() by `rio_longjmp`), with its own small C library
  (`games/doom/libc`, `games/doom/rioos`, no floating point) and the free Freedoom Phase 1 data linked into the kernel image (29 MB; a WAD in `~/games/doom` wins). **Portrait** layout (512x384 picture + touch controls): stick, fire, use, weapon buttons, latches (auto fire, run, strafe, map, menu),
  aim by dragging the picture; keyboard with Doom's default keys; save / load; the game survives closing the window; "Game selesai" / error screen with a restart button; leaving GUI mode gives the memory back. RAM is **256 MiB** from now on (`RIOOS_MEM`).
- Tests: `tests/gui_host_v119.inc` (the app against a fake engine; `gui_host_test` 75909 checks, 0 failed), `tests/doom_libc_host_test.c` (the port's C library against the host's: 442195 checks, one real bug found and fixed), the `doom` (45 checks) and `doomwad` (10 checks) sessions of `tests/qemu_gui.py` (the real engine in QEMU). See [GUI.md](./GUI.md) and `tests/TEST_MATRIX.md`, Round 18.
- Not done: **sound and music** (the engine has no audio backend; the kernel has `virtio-sound` streams that could carry the effects), saving Doom's own settings (the config code is disabled in doomgeneric), two-finger play (the GUI takes one finger only), a landscape / rotated layout,
  multiplayer, other games, loading a WAD from the GUI (today: copy it to `~/games/doom` and start Doom again) and a bigger disk (the file system is fixed at 16 MB, so `doom.wad` / `doom2.wad` do not fit), a trial on a real phone screen.

## Touch screen (v1.18.0) and display speed (v1.18.1)

- **v1.18.1 (fix):** on X11 (Termux:X11) QEMU's GTK window rejects touch ids >= 10, so touches died after about ten of them and the warnings flooded the terminal. The launch scripts now default to `RIOOS_TOUCH_MODE=pointer` on X11 (`GDK_CORE_DEVICE_EVENTS=1`, no touch device),
  filter QEMU's stderr, and offer `RIOOS_ZOOM=off` / `RIOOS_GL=1`; the kernel flushes only the changed rectangle (columns and rows) to the host window. Tests: `tests/run_scripts_test.sh`, `tests/qemu_gui_flush.py`.
- **Not done / ideas:** a guest that follows the host window size (virtio-gpu display info / EDID: no host scaling at all), several rectangles per frame instead of their bounding box, a text-console flush by rectangle, a virgl 3D path (needs a guest 3D driver: out of scope for the software renderer),
  an LD_PRELOAD or QEMU patch that maps GTK touch ids to slots 0-9 so that `native` works on X11 too.

- **Done:** a touch screen in QEMU windows that send touch events (GTK on Wayland; on X11 since 1.18.1 as a plain pointer): `virtio-multitouch-device` is added by the run scripts in `native` mode, the virtio-input driver turns the first contact into
  the pointer (`include/touch_mt.h`), mouse buttons and the wheel keep working with both input devices present (in both device orders), the event queue grew from 8 to 64 buffers (QEMU drops frames that do not fit), and the swapped `BTN_GEAR_UP` / `BTN_GEAR_DOWN` codes were fixed.
- Tests: `tests/touch_host_test.cpp` (state machine, ASan + UBSan, fuzz), `tests/qemu_gui_touch.py` (41 checks on the real kernel), and `tests/qemu_gui.py` / `tests/qemu_gui_v117.py` run by finger alone (`RIOOS_TEST_TOUCH=only`) and with the touch device before the tablet (`RIOOS_TEST_TOUCH=first`).
- **Next (Raspberry Pi):** a driver for the real touch panel: the official 7" DSI display (FT5x06 controller over I2C, needs an I2C driver and the Pi's interrupt / mailbox setup) and USB HID touch screens (multi-touch report parsing in `drivers/usb_*`; today only absolute pointers are handled). Both reuse `touch_mt.h`.
- Not done: more than one finger (pinch, two-finger scroll, edge gestures with several fingers), long-press, pressure / stylus, palm rejection, kinetic scrolling tuned for a finger, touch-aware layout (bigger hit targets) - the GUI treats a finger exactly like the mouse.
