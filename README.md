# RioOS


<p align="center">
  <strong>RioOS — ARM64/AArch64 Bare-Metal Operating System</strong><br>
  Built around the custom MyKernel kernel and designed to boot on QEMU <code>virt</code>.
</p>

<p align="center">
  <a href="https://github.com/rioktss/RioOS">Repository</a> ·
  <a href="./docs/BUILD_AND_RUN.md">Build &amp; Run</a> ·
  <a href="./docs/ARCHITECTURE.md">Architecture</a> ·
  <a href="./docs/LEARN.md">Learning Guide</a> ·
  <a href="./docs/ROADMAP.md">Roadmap</a>
</p>

[![Architecture](https://img.shields.io/badge/architecture-ARM64%20%2F%20AArch64-informational)](https://github.com/rioktss/RioOS)
[![Target](https://img.shields.io/badge/target-QEMU%20virt-success)](https://www.qemu.org/)
[![License](https://img.shields.io/badge/license-MIT-blue)](./docs/LICENSE)
[![Status](https://img.shields.io/badge/status-work%20in%20progress-orange)](#project-status)


# RioOS Preview

![RioOS Preview](docs/img/view.jpg)

*RioOS running on QEMU system aarch64*


## About RioOS

RioOS is an educational **bare-metal ARM64/AArch64 operating-system project**. It boots the custom MyKernel kernel directly in QEMU rather than running as a Linux application. The host operating system supplies the compiler, linker, tests, and QEMU; the guest kernel is freestanding C++17 plus assembly.

**Current source baseline: v1.21.2 (`rioos.iso` hardening: `tools/mkiso.py` refuses a `kernel.elf` that is not a complete AArch64 ELF - e.g. one whose first bytes are zero after an interrupted link - and checks the finished image by reading the files back out of it; the loader prints the first bytes it found) on top of v1.21.1 (a build fix found by the first GitHub Actions run: the runner's newer clang rejects a function with a `float` in its signature under `-mgeneral-regs-only`, so the unused `M_GetFloatVariable()` of the Doom engine was removed) on top of v1.21.0 (**rioos.iso**: `linux/build-iso.sh` combines `build/kernel.elf` and `storage/disk.img` into one UEFI-bootable CD image, `rioos.iso`, and QEMU boots RioOS from that file alone - UEFI firmware, an own small loader (`boot/uefi/loader.c`) and a RAM-disk root file system (a live session: changes are lost at power-off, unless a disk is attached); the CI workflow builds it, boots it in QEMU and publishes it as a GitHub release asset; see [docs/BUILD_AND_RUN.md](docs/BUILD_AND_RUN.md), *Boot from rioos.iso*; tested on QEMU TCG with EDK II only, not on real hardware) on top of v1.20.0 (**Browser**: a minimal web browser app in the GUI - `http://` and `https://` pages (TLS 1.3, certificates checked), links, history, redirects, `file:///`, text layout of headings / lists / quotes / code / tables; **no CSS, JavaScript, images, forms, cookies, gzip or TLS 1.2**; the page loads as a job of the shell, so the serial console is busy while it loads; tested against local servers, not against the real internet; see [docs/GUI.md](docs/GUI.md), *Browser app*; also fixes a serial-driver bug that stopped the shell's idle loop after a key typed during a command) on top of v1.19.0 (**Doom**: a portrait Doom app in the GUI - touch stick, fire / use / weapon buttons, savegames, the free Freedoom data built in or a small WAD of your own (< ~9 MB, the disk is 16 MB) in `~/games/doom`; the kernel now needs **256 MiB RAM**; no sound yet; engine GPL-2, data BSD 3-clause, see [`games/doom/NOTICE.md`](./games/doom/NOTICE.md)) on top of v1.18.1 (fixes the **touch freeze in Termux:X11**: QEMU's GTK window rejects X11 touch ids >= 10, so the run scripts now use `RIOOS_TOUCH_MODE=pointer` on X11, filter QEMU's warning flood and send only the changed rectangle to the window; new `RIOOS_ZOOM=off` / `RIOOS_GL=1` display options) on top of v1.18.0 (a **touch screen**: a finger taps, drags and swipes like the mouse - `virtio-multitouch` driver support) on top of v1.17.0 (**alarms, the timer and the Phone ring-back tone are audible** through the virtio-sound driver, **Settings that work** - dark mode, brightness, volumes, wallpaper and time zone are saved to disk - and a **GUI that keeps running during long shell commands**, plus a faster home screen) on top of v1.16.0 (an **on-screen keyboard** so the whole GUI works by touch or mouse, and a **Files app** that browses, opens, renames, deletes and creates files and folders on the kernel's file system) on top of v1.15.1 (the idle CPU is now ~1-2 % of a host core instead of 100 %: the kernel sleeps in `wfi` when nothing is ready) and v1.15.0 — a native phone-style GUI and Linux-like display modes (`serial` / `terminal` / `gui`, switch with Ctrl+Alt+F1/F2); run it with `bash linux/run-gui.sh`. See [docs/GUI.md](docs/GUI.md). Since v1.14.0 — preemptive multitasking: several ELF programs run concurrently on up to 8 CPUs (real-time + fair scheduler, priorities, CPU affinity, 1:1 threads with per-task kernel stacks, futex/pthread synchronisation). See [docs/MULTITASKING.md](docs/MULTITASKING.md).** RioOS is under active development. Host-side tests and release checks cover many subsystems, but a successful build is not a substitute for testing the QEMU window on the target machine.

## Quick start

Install a Clang/LLVM toolchain that supports `--target=aarch64-none-elf`, Python 3, and `qemu-system-aarch64`. Then run the scripts for your host platform from the repository root. Every script resolves the repository root automatically, so the current working directory does not affect source/output paths.

### Linux

```bash
bash linux/build.sh
bash linux/run.sh             # Serial shell in the current terminal
bash linux/run-terminal.sh    # Shell in a QEMU window (mouse-wheel scrollback)
bash linux/run-gui.sh         # Native phone-style GUI in a QEMU window (Ctrl+Alt+F1 = terminal, Ctrl+Alt+F2 = GUI)
bash linux/build-iso.sh       # build/rioos.iso: kernel + disk image in ONE UEFI-bootable image (1.21.0)
bash linux/run-iso.sh         # boot from build/rioos.iso only (needs UEFI firmware, e.g. qemu-efi-aarch64); RIOOS_GUI=1 for a window
```

The same `rioos.iso` is published by the CI workflow in the GitHub release (`latest` for every push to the default branch, `<tag>` for tags `v*`): download it and boot it with `bash linux/run-iso.sh rioos.iso` or the QEMU command in the release notes.

### Termux on Android

```bash
bash termux/build.sh
bash termux/run.sh
bash termux/run-terminal.sh
bash termux/run-gui.sh
```

For a graphical window, start **Termux:X11** first and use a QEMU build with SDL or GTK support. You can select the SDL backend with `RIOOS_DISPLAY=sdl bash termux/run-terminal.sh`.

### macOS

```bash
bash macos/build.sh
bash macos/run.sh
bash macos/run-terminal.sh
bash macos/run-gui.sh
```

The macOS window runners default to QEMU's `cocoa` display backend. Set `RIOOS_DISPLAY=sdl` if your QEMU installation uses SDL instead. Your LLVM/Clang must support the bare-metal AArch64 target; Apple's default Clang alone may not provide the full required toolchain.

### Windows PowerShell

```powershell
.\windows\build.ps1
.\windows\run.ps1             # Serial shell
.\windows\run-terminal.ps1    # Shell in a QEMU window (mouse-wheel scrollback)
.\windows\run-gui.ps1         # Native GUI in a QEMU window
```

All platform folders contain the same four entry points: `build`, `run`, `run-terminal` and `run-gui`. Windows uses PowerShell `.ps1` scripts; Linux, Termux, and macOS use Bash `.sh` scripts.

## Build options

Pass these flags to the platform's build script:

| Option | Result |
|---|---|
| `--clean` | Remove generated compiler objects and host-test executables before rebuilding. The persistent `storage/disk.img` is not automatically deleted. |
| `--verbose` / `-v` | Show detailed compiler commands/output. |
| `--run` | Build and test, then start the default serial/headless QEMU runner (`run`), not the QEMU window. |
| `--help` / `-h` | Print the available options. |

Examples:

```bash
bash linux/build.sh --clean
bash linux/build.sh --verbose
bash linux/build.sh --run
```

```powershell
.\windows\build.ps1 --clean
.\windows\build.ps1 --verbose
.\windows\build.ps1 --run
```

To customize QEMU or tool paths, use the existing environment overrides such as `CLANG`, `CXX`, `LD`, `PYTHON`, `QEMU`, `RIOOS_MEM`, `RIOOS_CPU`, and `RIOOS_DISPLAY`. More details and troubleshooting are in [`docs/BUILD_AND_RUN.md`](./docs/BUILD_AND_RUN.md) and [`docs/PORTABLE_BUILD.md`](./docs/PORTABLE_BUILD.md).

## What is included

- **AArch64 boot and exceptions:** custom boot path, exception vectors, fault reporting, and GIC support for the QEMU `virt` machine.
- **Memory:** MMU setup, page allocation, and memory diagnostics.
- **Processes and threads:** PID-owned EL0 page tables and physical frames, a guarded 64 KiB user stack, ELF loading into per-process memory, retained EL0 exception/register frames, system calls, and cooperative kernel-thread context switching. A 100 Hz timer IRQ preempts concurrently running EL0 processes (one kernel thread + private address space each); fork/exec/wait/exit, signals, background jobs and ELF pipelines are supported. See [`docs/EXTENDED_FEATURES.md`](./docs/EXTENDED_FEATURES.md).
- **File descriptors and IPC:** bounded per-process descriptor tables, standard streams, `open/read/write/close/seek`, `dup/dup2`, and bounded non-blocking kernel pipes.
- **Filesystem and storage:** custom filesystem/VFS and a persistent disk image attached through VirtIO block.
- **Networking:** VirtIO-Net with Ethernet, ARP/IPv4/ICMP, owner-scoped UDP/DNS, and a bounded outbound TCP client. The `httpget <host> [path]` command tests real plain-HTTP access through QEMU user networking; it now also has a DHCP client, a TCP server (`httpd`, listen/accept syscalls) and IPv6 link-local NDP/ICMPv6 (`ping6`). HTTPS/TLS is not included.
- **Shell:** environment expansion, `export`/`unset`, basic filesystem commands, and in-memory `cat`/`echo` pipelines to `grep`/`wc`.
- **Terminal window:** QEMU `ramfb`/virtio-gpu text terminal (DejaVu Sans Mono, Linux-console palette, 2000-line scrollback, mouse-wheel / Shift+PageUp scrolling).
- **Native GUI (v1.15.0, extended in v1.16.0, v1.17.0, v1.18.0, v1.18.1, v1.19.0 and v1.20.0):** a phone-style desktop written in freestanding C++17 inside the kernel - loading screen, lock screen, home screen, control centre, Phone, Messages, Clock (clock, alarms, timer, stopwatch), Settings, a Terminal app that runs the real shell, and (1.16.0) a **Files app** for the kernel's file system (browse, open text / hex, rename, delete, new folder / file, info) with an **on-screen keyboard** (letters, symbols, number pad, terminal row; Settings -> Keyboard layar) so that every app works by touch or mouse alone, and (1.17.0) **working Settings saved in `~/.config/rioos/gui.conf`** (dark / light theme, brightness, volumes, wallpaper, time zone) and **audible alarms / timer** (`RIOOS_SOUND=...`) and (1.18.0 / 1.18.1) a **touch screen** (the first finger works like the mouse; on X11 / Termux:X11 it is a plain pointer - choose *Simulated touchscreen* in Termux:X11 if a tap does nothing; `RIOOS_TOUCH_MODE=native` = raw multi-touch, needs QEMU 8.1+) - and (1.19.0) **Doom** (portrait, touch controls; Freedoom Phase 1 built in, a small WAD of your own in `~/games/doom`; needs 256 MiB RAM; no sound) and (1.20.0) **Browser** (a minimal text web browser: http / https, links, history, `file:///`; no CSS / JavaScript / images / forms) - drawn by an own software renderer into the existing frame buffer, with dirty-rectangle updates. A port of the RioOS V3 web prototype; the GUI itself uses no web browser, WebView or third-party library (the Browser app is own code too). Like Linux, RioOS has **display modes** (`serial`, `terminal`, `gui`) that you switch with `Ctrl+Alt+F1/F2` or the `display` command. See [`docs/GUI.md`](./docs/GUI.md).
- **Input:** the window runners attach VirtIO keyboard and tablet devices (the tablet delivers the wheel without a mouse grab); optional USB keyboard/tablet. One input dispatcher routes events to the shell or to the GUI. UART remains available in every mode.
- **Validation:** host-side regression tests, release verification, and a GitHub Actions CI workflow.

## Choosing a run mode

| Entry point | What opens |
|---|---|
| `run` | The original serial shell in a headless QEMU session; use the host terminal for input/output. |
| `run-terminal` | The same shell shown in a **QEMU window** by the kernel's framebuffer terminal: black background, DejaVu Sans Mono, scroll with the mouse wheel. The serial console also stays on the host terminal. |
| `run-gui` | A **QEMU window** (virtio-gpu) that boots into the native GUI. Inside the guest, `Ctrl+Alt+F1` switches to the text terminal and `Ctrl+Alt+F2` back to the GUI (`display terminal`, `display gui`, `display serial` from the shell); `RIOOS_MODE=terminal` starts in text mode. |

The old pixel UI, launcher and `.rpk` apps stay removed; the GUI (1.15.0, 1.16.0) is a new, native one. All modes run the same RioOS shell (not GNU Bash). In the window, type with the keyboard, scroll history with the **mouse wheel** (or **Shift+PageUp/PageDown**); any key or new output returns to the bottom. See [`docs/TERMINAL.md`](./docs/TERMINAL.md).

## Project layout

```text
RioOS/
├── README.md                 # Main project overview and quick start
├── gui/                      # native GUI: core, graphics, components, desktop, apps, assets
├── linux/                    # build.sh, run.sh, run-terminal.sh, run-gui.sh
├── termux/                   # Android/Termux Bash entry points
├── macos/                    # macOS Bash entry points
├── windows/                  # build.ps1, run.ps1, run-terminal.ps1, run-gui.ps1
├── boot/ drivers/ include/   # Boot code, device drivers, public headers
├── kernel/ memory/ process/  # Kernel, memory manager, scheduler/process code
├── fs/ net/ userspace/       # Filesystem, network stack, bundled userspace
├── tools/                    # Font generator for the terminal
├── tests/                    # Host regression tests and release checks
├── docs/                     # Architecture, build, development, and feature guides
├── build/                    # Generated compiler outputs
└── storage/                  # Persistent virtual disk image and user data
```

## Known scope and limitations

RioOS is an experimental learning project, not a replacement for Linux/BSD or a ready-to-use general-purpose OS. QEMU display backends and input devices vary by host package. Secondary CPUs are released via PSCI but only run offloaded jobs (the scheduler stays on CPU0); USB/HID, virtio-gpu, virtio-sound and virtio-9p are QEMU-tested only (see `docs/DEVICES.md` for the limits; no real hardware was tested); and a QEMU visual/input session should be tested locally when changing the renderer or runners. Read the feature-specific guides for exact implementation status and tests.

## Documentation

- [`docs/BUILD_AND_RUN.md`](./docs/BUILD_AND_RUN.md) — dependencies, commands, platform setup, and troubleshooting.
- [`docs/PORTABLE_BUILD.md`](./docs/PORTABLE_BUILD.md) — build-system details and environment overrides.
- [`docs/ARCHITECTURE.md`](./docs/ARCHITECTURE.md) — kernel architecture and subsystem relationships.
- [`docs/TERMINAL.md`](./docs/TERMINAL.md) — the QEMU window terminal (font, scrollback, input).
- [`docs/TIMER_IRQ.md`](./docs/TIMER_IRQ.md) — the live timer IRQ, including while EL0 programs run.
- [`docs/DEVELOPMENT.md`](./docs/DEVELOPMENT.md) — development workflow and safe changes.
- [`docs/LEARN.md`](./docs/LEARN.md) — guided learning path.
- [`docs/ROADMAP.md`](./docs/ROADMAP.md) — planned work.
- [`docs/P5_PROCESS_ISOLATION.md`](./docs/P5_PROCESS_ISOLATION.md) — P5 address spaces, page ownership, context frames, and limitations.
- [`docs/EXTENDED_FEATURES.md`](./docs/EXTENDED_FEATURES.md) — preemptive multitasking, processes, memory, libc/dl, journal/symlinks, accounts, scripting, PCI/NVMe/AHCI, DHCP/TCP server/IPv6, SMP.
- [`docs/DEVICES.md`](./docs/DEVICES.md) — USB HID (hubs, hot-plug, mouse/tablet), virtio-gpu, virtio-sound, virtio-9p: usage, run-script switches, limits.
- [`docs/FAQ.md`](./docs/FAQ.md) — common questions.
- [`tests/TEST_MATRIX.md`](./tests/TEST_MATRIX.md) — general test matrix.
- [`docs/TEST_MATRIX_P5.md`](./docs/TEST_MATRIX_P5.md) — P5-specific verification matrix.

## License

RioOS is released under the [MIT License](./docs/LICENSE).

---
