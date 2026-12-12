# RioOS FAQ

## Is RioOS a real operating system?

Yes. RioOS is a bare-metal operating-system project with its own kernel, boot path, memory management, process support, filesystem, system-call layer, userspace loading, and device/interrupt work. It is still a work in progress and is not intended to replace mature production operating systems.

## What is MyKernel?

**MyKernel** is the kernel inside the RioOS project. RioOS is the name of the overall operating system project; MyKernel is the kernel component.

## Is RioOS Linux-based?

No. The kernel is built as a freestanding AArch64 target and runs directly as the guest kernel in QEMU. The host machine only provides development tools and the emulator.

## Is it really bare metal if it runs in QEMU?

Yes, in the OS-development sense used by this project. RioOS runs without a host operating-system kernel underneath it inside the guest. QEMU provides the virtual machine hardware.

## Why ARM64?

ARM64/AArch64 is a modern architecture with a clear exception-level model and widely used virtualization/emulation support. QEMU also provides a convenient `virt` machine for experimentation.

## Can I run RioOS on a physical ARM64 board?

Not as a guaranteed drop-in target today. The repository is currently designed around QEMU's ARM64 `virt` machine and its virtual devices. Porting to real hardware would require hardware-specific work.

## Why C++ instead of only C?

RioOS is built with freestanding C++ and AArch64 Assembly. C++ features are used selectively; the project disables normal runtime features such as exceptions and RTTI and does not rely on a host C++ standard library.

## Where should I start reading the source?

Start with:

```text
boot/boot.S
boot/linker.ld
kernel/kernel.cpp
```

Then continue through memory, interrupts, processes, filesystem, and userspace. [`docs/LEARN.md`](./LEARN.md) gives a suggested order.

## Can I learn OS development from RioOS?

Yes. The repository is intentionally shared as a learning and experimentation project. It is best used together with AArch64 documentation, QEMU documentation, and operating-system literature.

## Does RioOS guarantee every feature listed in the README is production-stable?

No. RioOS is explicitly a work in progress. Some subsystems are implemented and tested while others are actively being hardened or expanded.

## How can I contribute without knowing kernel programming yet?

Documentation, tests, diagrams, reproducibility notes, and bug reports are valuable contributions. You do not need to start by changing interrupt handlers or context-switch code.

## Who made RioOS?

RioOS is an open-source project by **Rio / rioktss**, developed in Indonesia and published publicly for the broader developer community.

## Does RioOS have a GUI?

Yes, since 1.15.0: a native phone-style GUI written inside the kernel (software renderer, no browser or libraries). Start it with `bash linux/run-gui.sh`; inside the guest `Ctrl+Alt+F1` shows the text terminal and `Ctrl+Alt+F2` the GUI, like virtual consoles on Linux. See [GUI.md](./GUI.md). `run.sh` and `run-terminal.sh` work as before.

## Can I use the GUI without a physical keyboard?

Yes, since 1.16.0. When a text field is touched or clicked, an on-screen keyboard slides up (letters, symbols, a number pad for the clock and a terminal
layout with Esc / Tab / Ctrl / arrows). Phone, Messages, Settings, Clock, Files and the Terminal app work completely with the mouse or touch. It can be
switched off in Settings -> Keyboard layar, and the physical keyboard keeps working at the same time. Limits (US letter layout only, no emoji or swipe typing,
the window pans instead of resizing): [GUI.md](./GUI.md).

## Is there a file manager?

Yes, since 1.16.0: the **Files** tile of the GUI browses the kernel's real file system, opens text files (and a hex dump for binary ones), renames and deletes
files, links and folders, shows info and creates folders and files. It works with the permissions of the shell user, so system folders are read-only, exactly
like in the shell. Copy / move / paste and editing contents are not there yet (use `cp`, `mv`, `nano` in the Terminal app). See [GUI.md](./GUI.md).

## Do the alarms ring? Does the volume do anything?

Yes, since 1.17.0, **if the machine has a sound card**: start QEMU with `RIOOS_SOUND=pa` (or `alsa`, `sdl`, `coreaudio`, `dsound`, or `wav` to record a file) so that `virtio-sound` exists, see [DEVICES.md](./DEVICES.md). An enabled alarm rings when the clock reaches its minute (also on the lock screen), with a stop and a 5 minute snooze button; a finished timer rings too; the Phone app plays a ring-back tone; the sliders in Settings -> Suara set the volume of media / alarm / ring and play a short preview. Alarms and timers only ring while the GUI mode is running, and the three sample alarms of the prototype (07:00 and 21:00 on, 12:30 off) are in the list by default. Without a sound card everything works silently. See [GUI.md](./GUI.md), *Alarm, timer and sound*.

## Are the Settings real? Where are they saved?

Since 1.17.0 dark mode (a light theme for the application windows), brightness (software dimming of the window), the three volumes, wallpaper and time zone work, and they are saved in `~/.config/rioos/gui.conf` of the shell user (`/home/user/.config/rioos/gui.conf`), so they are still there after a reboot (use the same disk image). The file is plain text; a damaged one is clamped or ignored, never fatal. Wi-Fi, mobile data, hotspot, Bluetooth, vibration and battery saver only remember the switch: QEMU's `virt` machine has none of those devices. See [GUI.md](./GUI.md), *Settings that work*.

## Does the GUI freeze during a long shell command?

Not any more for commands that print, wait on the network or `sleep` (since 1.17.0, the console, the network wait loop and `sleep` run the GUI too, and `display status` shows the longest gap between two frames). Ctrl+C breaks such a command from the serial console, the keyboard or the Terminal app. A built-in command that computes silently for a long time still holds the shell thread, and the GUI stops until it ends. See [GUI.md](./GUI.md), *The GUI during long shell commands*.

## Does the touch screen work (Termux:X11, a phone, a touch laptop)?

Yes, since 1.18.0: a finger taps, drags, swipes and scrolls like the mouse, and the on-screen keyboard works. 1.18.0 had a bug on X11 (Termux:X11): QEMU's GTK window accepts the touch ids 0-9 only and X11 numbers touches without limit, so after about ten touches
every touch was rejected ("Unexpected touch slot number: 89 >= 10"), the screen looked frozen and the warnings flooded the terminal. **1.18.1** starts in `RIOOS_TOUCH_MODE=pointer` on X11 (the finger is the mouse, no touch ids involved) and filters the warning.
In Termux:X11 choose *Simulated touchscreen* in its input preferences if a tap does nothing in *Direct touch*. `RIOOS_TOUCH_MODE=native` gives raw multi-touch (fine on Wayland, limited to ~10 touches on X11). Only the first finger counts (no pinch / two-finger gestures).
Tested here: the event frames of the GTK window replayed through QMP and the launch scripts against a fake QEMU - **not on a phone** (see [BUILD_AND_RUN.md](./BUILD_AND_RUN.md), *Touch screen*). A **Raspberry Pi touch screen** is not supported yet (that needs a driver for the DSI touch controller or USB HID touch reports on real hardware).

## RioOS is laggy in Termux:X11 / on a phone. What helps?

In order: (1) 1.18.1 or newer (QEMU's warning flood is filtered; only changed rectangles are sent to the window). (2) `RIOOS_ZOOM=off bash termux/run-gui.sh` and set the Termux:X11 display resolution to 1024x768 (no scaling on the CPU).
(3) Try `RIOOS_GL=1` (OpenGL window, experimental). (4) `RIOOS_DISPLAY=sdl` if your QEMU has SDL. (5) A smaller `RIOOS_MEM` does not help. RioOS runs in QEMU's CPU emulator (TCG) on a phone - there is no KVM in Termux - so everything is slower than on a PC; the GUI's own drawing costs about 0.3 ms of host CPU per frame.
A real GPU (3D) acceleration is not possible: RioOS draws with a software renderer and has no 3D driver for virgl.

## How do I boot RioOS from a single ISO?

Since 1.21.0: `bash linux/build.sh && bash linux/build-iso.sh` makes `build/rioos.iso` (kernel + disk image + a UEFI loader), and `bash linux/run-iso.sh` boots it in QEMU with nothing else attached - no `-kernel`, no disk file. QEMU needs a UEFI firmware file for that (Debian / Ubuntu: `apt install qemu-efi-aarch64`; the script finds it, or set `RIOOS_FW=<file>`). The CI workflow builds the same file and publishes it in the GitHub release (`latest`, and one per tag `v*`): download `rioos.iso` and run `bash linux/run-iso.sh rioos.iso`.
The system you get is a **live session**: "/" is a copy of the disk image in RAM, so files you create are gone after `poweroff`. To keep them, make a copy of `storage/disk.img` and attach it: `RIOOS_DISK=mydisk.img bash linux/run-iso.sh` - a disk that already holds a RioOS file system is used as "/" instead of the RAM disk. Details and limits (QEMU only, no USB-stick image, tested on EDK II): [BUILD_AND_RUN.md](./BUILD_AND_RUN.md), *Boot from rioos.iso*.

## Is there a web browser?

Yes, since 1.20.0: the **eighth icon** of the GUI home screen ("www", teal) is **Browser**, a minimal one. Type an address (or words to search on DuckDuckGo Lite) in the address field, tap links, go back / forward, reload or stop. It opens
`http://` and `https://` pages (HTTPS is TLS 1.3 with the certificate and the host name checked against `/etc/ssl/certs.pem`; add your own CA with `certs add file.pem`), follows redirects, and shows `file:///` folders and files of RioOS itself.
It shows **text**: headings, paragraphs, lists, quotes, code, simple tables and links - **no CSS, no JavaScript, no images, no forms (so no logging in), no cookies, no gzip and no TLS 1.2**, so a modern site made of JavaScript shows little or nothing,
and a server that only speaks TLS 1.2 or insists on compression fails with a message. Sites that serve plain HTML work (the home page lists a few). Two things you will notice: **the serial console is busy while a page loads** (the load runs in the shell; keys typed meanwhile run
afterwards) and it needs the network (DHCP runs by itself at boot; if the page says "jaringan belum siap" run `dhcp` in the Terminal). It was tested against local HTTP / HTTPS servers on QEMU, **not against the real internet or on a phone**. Details: [GUI.md](./GUI.md), *Browser app*.

## Can I play Doom?

Yes, since 1.19.0: the seventh icon of the GUI home screen starts **Doom**. It is **portrait**: the 512x384 picture at the top, a stick, **TEMBAK** (fire), **AKSI** (use), weapon buttons and latches (auto fire, run, strafe, map, menu) below; touching the picture also fires and
dragging sideways turns. A physical keyboard works with Doom's default keys. The data are the free **Freedoom Phase 1** (not the commercial Doom); a WAD of your own in `~/games/doom` (`doom1.wad`, ...) is used instead - but the disk is 16 MB with ~9 MB free, so only small WADs fit (the shareware `doom1.wad` yes, `doom.wad` / `doom2.wad` no), and it was not tried with a real Doom WAD here. Savegames are kept there. Details: [GUI.md](./GUI.md), *Doom app*.

Limits: **no sound or music**; Doom's own settings are **not saved** between starts (savegames are); one finger only (use the AUTO chip to walk and fire); RioOS now needs **256 MiB of RAM** (`RIOOS_MEM`, default 256M in the run scripts); starting the engine blocks the GUI for ~1-2 s;
tested on QEMU, **not on a phone**. Licences: the engine is GPL-2, Freedoom is BSD 3-clause, RioOS is MIT ([`games/doom/NOTICE.md`](../games/doom/NOTICE.md)).

## Why does RioOS need 256 MiB of RAM now?

The kernel image grew to ~73 MB in 1.19.0 (the 29 MB Freedoom WAD is linked in, plus 41 MB of static buffers) and Doom takes a 14 MB heap while it runs. Run QEMU with `-m 256M` (the scripts do; `RIOOS_MEM=256M`). Less is **not supported**: the kernel's memory map is built for 256 MiB (it still reaches the shell with `-m 128M`, but it then treats memory that QEMU does not have as RAM, so a large allocation can fault) and Doom reports "Not enough memory to start Doom" when its heap does not fit.

## Does QEMU keep a CPU core busy while RioOS is idle?

Not since 1.15.1. Earlier versions polled their input devices in a loop and QEMU showed 100 % of one host core even at an empty prompt (in every mode, `serial` included).
Now the kernel sleeps in `wfi` whenever nothing is ready and wakes on the 100 Hz timer (or earlier, for a sleeping program), so an idle guest costs about 1-2 % of a core.
A program that is really computing (`spin`) still uses 100 %, as it should. Details: [ARCHITECTURE.md](./ARCHITECTURE.md), *Idle*.

## Where is the repository?

<https://github.com/rioktss/RioOS>
