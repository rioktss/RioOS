# RioOS Architecture

RioOS is intentionally organized as a small collection of cooperating kernel subsystems. The implementation is written mostly in freestanding C++ with AArch64 Assembly for the lowest-level entry and context-switch paths.

## Design goals

RioOS currently aims to be:

1. small enough to study,
2. explicit about hardware boundaries,
3. easy to boot in QEMU,
4. testable from the host where practical, and
5. useful as a learning reference for OS development.

## System overview

```text
                         ┌─────────────────────┐
                         │      QEMU virt       │
                         │     ARM64 machine    │
                         └──────────┬──────────┘
                                    │
                  ┌─────────────────┼─────────────────┐
                  │                 │                 │
                CPU              Memory            Devices
                  │                 │                 │
                  ▼                 ▼                 ▼
             ┌────────┐      ┌────────────┐     ┌────────────┐
             │  Boot  │─────▶│  MyKernel  │◀────│  Drivers   │
             └────────┘      └─────┬──────┘     └────────────┘
                                   │
             ┌─────────────────────┼──────────────────────┐
             │                     │                      │
             ▼                     ▼                      ▼
          Processes             Filesystem             Syscalls
             │                     │                      │
             ▼                     ▼                      ▼
        Scheduler /           VFS + Storage        ELF / Userspace
        Threads / ELF            │                      │
             │                   ▼                      │
             │              VirtIO block               │
             │                                          │
             └───────────────────┬──────────────────────┘
                                 ▼
                            User programs
```

## Boot path

At a high level, the boot flow is:

```text
QEMU loads kernel
      │
      ▼
boot/boot.S
      │
      ▼
AArch64 early setup
      │
      ├── stack / CPU setup
      ├── early console support
      └── transfer to kernel entry
      │
      ▼
kernel/kernel.cpp
      │
      ▼
subsystem initialization
      │
      ├── memory / MMU
      ├── UART
      ├── filesystem / storage
      ├── interrupts / timer
      ├── processes / scheduler
      ├── network / VirtIO
      └── shell
      │
      ▼
interactive RioOS shell
```

The exact initialization order can change as the kernel evolves. The authoritative implementation is the source tree.

## Cooperative threads and interrupt policy

`process/thread.cpp` and `process/ctx_switch.S` implement a small AArch64 cooperative thread facility. A thread gives up the CPU explicitly through `thread_yield()`, and the context switch saves/restores the AAPCS64 callee-saved register set and stack pointer. `thread-demo` exercises this path without unmasking CPU IRQs or enabling timer interrupts.

This must not be confused with complete preemptive multitasking: the process table scheduler is still primarily process metadata/policy, and the current EL0 execution path runs one user program synchronously. The periodic timer IRQ (100 Hz) is active from boot but only counts scheduler ticks; preemptive switching is not enabled.

## AArch64 exception and interrupt model

Low-level exception entry is implemented in Assembly and connected to C++ exception/interrupt handling.

Relevant locations include:

```text
boot/exceptions.S
kernel/exceptions.cpp
kernel/interrupt.cpp
kernel/timer.cpp
include/exceptions.h
include/interrupt.h
include/timer.h
```

RioOS targets a QEMU `virt` machine configured with GICv2 and a Generic Timer. This allows the project to experiment with hardware-style interrupt delivery without requiring physical ARM hardware.

## Memory management

Memory-related code is split into focused components:

```text
memory/mmu.cpp
memory/memory.cpp
memory/page_alloc.cpp
include/mmu.h
include/memory.h
include/page_alloc.h
```

The build is freestanding: the kernel is not linked against a normal host C++ runtime.

The project uses the AArch64 bare-metal target:

```text
--target=aarch64-none-elf
```

and builds the kernel with options suitable for a freestanding environment, including disabled C++ exceptions/RTTI and no host standard library.

## Processes, threads, and scheduling

Process-related code is grouped under `process/`:

```text
process/process.cpp
process/thread.cpp
process/scheduler.cpp
process/sched_policy.cpp
process/elf.cpp
process/ctx_switch.S
process/user_entry.S
```

Conceptually:

```text
Process
  ├── address-space / execution state
  ├── threads
  └── scheduling state
          │
          ▼
      Scheduler
          │
          ▼
   context switching
```

The scheduler is an active development area, so the implementation details should be treated as evolving rather than frozen ABI.

## System calls and userspace

The syscall interface is represented by the syscall layer in the kernel and corresponding userspace support. File-descriptor syscalls (`open`, `close`, `read`, `write`, `seek`) share a bounded kernel descriptor table; descriptors 0/1/2 map to polled UART input and UART output/error. User pointers are validated before buffer access. Since EL0 programs still run one at a time, the table is reset on each userspace entry/return and is not yet a separate table per process.

A simplified path looks like:

```text
User program
    │
    ▼
userspace interface
    │
    ▼
AArch64 exception / syscall entry
    │
    ▼
kernel/syscall.cpp
    │
    ▼
validated kernel operation
    │
    ▼
return to userspace
```

ELF loading is handled by the process/ELF subsystem. Bundled userspace programs are built as AArch64 ELF artifacts by `linux/build.sh` and copied into the filesystem image.

## Filesystem and storage

Filesystem code is separated into filesystem primitives and the virtual filesystem layer:

```text
fs/fs.cpp
fs/vfs.cpp
fs/mkfs_myfs.cpp
include/fs.h
include/vfs.h
```

Storage is exposed through the VirtIO block device path:

```text
QEMU disk
   │
   ▼
VirtIO block
   │
   ▼
storage/ / block driver
   │
   ▼
filesystem
   │
   ▼
VFS
   │
   ▼
shell / userspace-facing file operations
```

The persistent image used by the default runner is:

```text
storage/disk.img
```

## Networking

The network side is organized around the VirtIO network device and a small network stack:

```text
QEMU user networking
        │
        ▼
VirtIO net device
        │
        ▼
drivers/virtio_net.cpp
        │
        ▼
net/netstack.cpp
```

The current networking code is intentionally small and is supported by host-side parser tests.

## Drivers

Hardware-facing code lives primarily under `drivers/`:

```text
uart.cpp
keyboard.cpp
storage.cpp
virtio_mmio.cpp
virtio_blk.cpp
virtio_net.cpp
fb.cpp
font.cpp
console.cpp
virtio_gpu.cpp
virtio_input.cpp
usb.cpp
input.cpp        (single input dispatcher, v1.15.0)
fwcfg.cpp        (fw_cfg reader: boot display mode and time zone, v1.15.0)
```

This separation makes it easier to reason about the boundary between generic kernel services and QEMU/virtio-specific hardware interfaces.

## Host tools and tests

Not everything in the repository runs inside the bare-metal kernel.

Some utilities and tests intentionally compile for the host machine. This gives fast feedback for filesystem, VFS, networking, memory helpers, syscalls, diagnostics, and scheduler policy without booting QEMU for every small change.

The release verification script additionally checks static properties of the kernel image and release artifacts.

See [`../tests/TEST_MATRIX.md`](../tests/TEST_MATRIX.md).

## Source-to-subsystem map

| Question | Start here |
|---|---|
| How does the machine boot? | `boot/`, `boot/boot.S` |
| Where is the kernel entry/init logic? | `kernel/kernel.cpp` |
| How are exceptions handled? | `boot/exceptions.S`, `kernel/exceptions.cpp` |
| How do interrupts work? | `kernel/interrupt.cpp`, `kernel/timer.cpp` |
| How is memory managed? | `memory/`, `include/memory.h`, `include/mmu.h` |
| Where are processes/threads? | `process/` |
| Where is scheduling implemented? | `process/scheduler.cpp`, `process/sched_policy.cpp` |
| Where are syscalls? | `kernel/syscall.cpp`, `include/syscall.h` |
| Where are file descriptors? | `kernel/fd.cpp`, `include/fd.h`, `include/user_api.h` |
| How are ELF programs loaded? | `process/elf.cpp` |
| Where is the filesystem? | `fs/` |
| Where are block/network drivers? | `drivers/virtio_*.cpp`, `drivers/storage.cpp` |
| How are user programs built? | `userspace/`, `linux/build.sh` |
| How is the kernel linked? | `boot/linker.ld` |
| How is QEMU launched? | `linux/run.sh`, `windows/run.ps1`; the GUI window: `linux/run-gui.sh`, `windows/run-gui.ps1` |
| Where is the GUI? | `gui/` (core, graphics, components, desktop, apps, assets), `include/gui/`, [GUI.md](./GUI.md) |
| Who owns the screen and the input devices? | `kernel/display_mode.cpp` (SERIAL / TERMINAL / GUI), `drivers/input.cpp` (single dispatcher) |

## Architectural philosophy

RioOS deliberately keeps the layers visible:

```text
hardware / QEMU
      ↓
drivers + interrupt entry
      ↓
kernel services
      ↓
processes + filesystem + networking
      ↓
syscalls
      ↓
userspace
```

This makes the project useful for learning because the path from a virtual device to a shell command is traceable in the repository.

## P0 hardening baseline

See [P0_HARDENING.md](./P0_HARDENING.md) for the safety invariants, verification steps, timer policy, and explicit process-scheduler limitations in version 1.6.1.


## CPU and framebuffer status (v1.10.0)

The P4 SMP API reads `MPIDR_EL1.Aff0` for diagnostics and provides atomic spinlock primitives. The production state remains one online CPU; secondary CPUs are not launched and the locks are groundwork, not evidence that all existing drivers are SMP-safe. Timer IRQ remains disabled in normal boot.

The framebuffer driver is a bounded software RAM surface at the address reserved by the memory layout. It supports text glyphs, background clearing, and row scrolling, but the default `-nographic` QEMU runner does not connect this RAM to a display device. UART remains the supported interactive console until a real display backend is implemented and tested.


## Terminal window and live timer IRQ (v1.13.0)

`drivers/fb.cpp` only owns the 1024x768 XRGB8888 surface and its QEMU `ramfb` hand-off through `fw_cfg` DMA. `drivers/console.cpp` is a VT100-subset text terminal with a 2000-line scrollback ring and a lazy cell-diff renderer; `uart_putc()` mirrors every byte into it once active, so the QEMU window shows exactly what the serial shell shows. Mouse-wheel/PageUp events from the VirtIO input driver call `console_scroll_lines()`. There is no GUI layer. See [TERMINAL.md](./TERMINAL.md).

The generic timer runs as a 100 Hz periodic system tick from boot; EL0 is entered with the I-bit clear and the lower-EL IRQ vector saves/restores a full frame. See [TIMER_IRQ.md](./TIMER_IRQ.md).


## Preemptive multitasking (v1.14.0)

Timer IRQ preempts EL0; every task (process main thread or user thread) owns a 32 KiB kernel stack and is switched by `thread.cpp` under the big kernel lock; `process/sched_policy.cpp` implements the real-time/fair/idle classes (host-testable) and `process/scheduler.cpp` the per-CPU run queues with affinity and IPI kicks. See [MULTITASKING.md](./MULTITASKING.md).


## Idle: wfi instead of polling (v1.15.1)

Input (virtio-input, USB, UART), the GUI and the network are polled, not interrupt driven, and until 1.15.0 the shell thread polled them in a
`yield` loop, so QEMU used 100 % of a host core even at an empty prompt. `thread_idle_wait(yield_first, until_ms)` (`process/thread.cpp`) is now the one
idle step of the shell thread's wait loops (`interrupt_idle()` at the prompt and in `keyboard_getc`, the foreground-program wait, `sleep`, a
script `read`, password prompts, the shell-side `thread_sleep_ms`):

1. other tasks come first (`schedule(SCHED_HOW_IDLE_YIELD)`);
2. if nothing was switched to, the run queue is empty, the scheduler is single-CPU, IRQs were on and `interrupt_tick_alive()` (periodic timer at
   50 Hz or more, its GIC line enabled) holds, the CPU sleeps in `wfi` **with IRQs still masked** (a pending interrupt ends `wfi` at once and
   is taken afterwards, so no wake-up is lost). The timer is first armed for the earliest of the next sleeping thread, the caller's own deadline
   and the 100 Hz tick, so a user thread's 1 ms sleep or `sleep 2` still ends on time;
3. in every other state (SMP: `smp_idle_wait()` already sleeps; `irq off`, `irq stagec 1`, one-shot timer, masked IRQs) it falls back to the old polling,
   so an experiment with the tick can never hang or slow the shell.

Input hold-off: the UART hands a pasted line to the guest one byte at a time (the next byte arrives only after the previous one was read), so
sleeping a tick after every byte would make a paste cost 10 ms per character. Every byte read from the UART therefore calls `interrupt_idle_hold(30)`;
while that hold is active `thread_idle_wait()` does not sleep and the console poll throttle below does not engage, i.e. the kernel polls at full speed
for 30 ms after the last byte and goes back to `wfi` after that (a 150-character paste takes 0.1 s, as before).

Consequences: polled devices are looked at once per tick, i.e. at most 10 ms late; the GUI runs at up to ~100 frames per second; busy
tasks never lose CPU to the sleeping shell (it sleeps only when the run queue is empty). A user program that polls the console with empty `read`s in a
loop (`nano`, `calc`) is throttled by `console_poll_throttle()` in `kernel/syscall.cpp`: after 16 empty reads in a row (and 30 ms without UART input) every further one sleeps 4 ms.
Code that spins for a polled device inside a command (network waits, `ping`, DHCP) is unchanged on purpose: it needs sub-tick polling and runs
only while the command does.

## Native GUI and display modes (v1.15.0)

The QEMU window can show either the text console or a **native phone-style GUI** that is part of the kernel (`gui/`, freestanding C++17,
own software renderer, no third-party code). Both draw into the one frame buffer that `drivers/fb.cpp` already owns
(`ramfb` or virtio-gpu 2D, flushed with `fb_present_area()` - the changed rectangle - since 1.18.1; `fb_present_rows()` for the text console); no second GPU path exists. `kernel/display_mode.cpp` owns the **display mode**
(`serial`, `terminal`, `gui`) and guarantees that only one of console and GUI draws: entering the GUI detaches the console (it keeps
its text model for the Terminal app), leaving repaints it. `drivers/input.cpp` is the single reader of virtio-input and USB events and routes
them to the shell key queue or to the GUI (`input_set_sink`); the mode hotkeys (Ctrl+Alt+F1/F2) are handled there. The GUI is driven
from the shell thread's idle hooks (`display_idle()` at most every 8 ms, 100 Hz timer clock for animations), so no interrupt is masked
to render and the UART shell keeps working in every mode. The compositor diffs scenes and flushes dirty rows only.
Design, audit table, memory use, limits and tests: [GUI.md](./GUI.md).

## On-screen keyboard and Files app (v1.16.0)

Both live entirely inside `gui/` and add no kernel behaviour outside it.

**On-screen keyboard** (`gui/components/osk.cpp`). It is a *system overlay* of the GUI compositor, not part of any app: it is drawn after the app
window and below the control centre, lock screen and navigation bar, and it hands what is tapped to the app in front as ordinary `EV_KEY` events
(through the same `on_event` that the physical keyboard uses), so a text field needs no touch-specific code. An app asks with `app_keyboard_show(mode,
focus_rect)` (mode: text / number / terminal) and releases with `app_keyboard_hide()`; the system slides the panel in and pans the window up by just
enough to keep `focus_rect` visible (adjustPan, so no app is relaid out). Touches that start on the panel are owned by it until the finger lifts
(`gui_event.cpp` drag ownership), key repeat (Backspace, arrows) is driven by `osk_update(now)` from the frame, and the overlay can be switched off in
Settings (`app_keyboard_set_enabled`). The keyboard has no allocation of its own (fixed key tables); while it is hidden it draws nothing.

**Files app** (`gui/apps/files.cpp`) and the **VFS hooks**. The GUI must not call kernel file system code directly (the host tests run the GUI
off target), so `include/gui/platform.h` has a small VFS interface - `plat_fs_list`, `plat_fs_stat`, `plat_fs_read`, `plat_fs_mkdir`, `plat_fs_create`,
`plat_fs_rename`, `plat_fs_remove`, `plat_fs_space` with errno-style results (`PFS_E_*`). `gui/core/platform_kernel.cpp` implements them on the kernel
file system API (`fs_resolve`, `fs_get_child(_count)`, `fs_lstat_path`, `fs_read_file`, `fs_mkdir`, `fs_touch`, `fs_rename`, `fs_rm`, `fs_rm_recursive`,
`fs_total_sectors` / `fs_used_sectors`) and `tests/gui_host_platform.cpp` implements them on a fake tree. Because the GUI runs on the shell thread it acts
with the logged-in shell user's permissions, so the VFS permission checks, journal and read-only handling apply exactly as for `mv` and `rm`; the app only
maps the error codes to messages. Reads allocate a temporary buffer of at most 1 MiB (larger files are refused with `PFS_E_FBIG`) with `plat_alloc` and
free it before returning; the listing is capped at 400 entries and folders are re-read after every change. Details, limits and tests: [GUI.md](./GUI.md).

## Sound, settings and the pump hook (v1.17.0)

**Sound.** `drivers/virtio_snd.cpp` gained a non-blocking stream API (`snd_stream_open/write/free_slots/close`: four 4 KiB slots; the free-slot call returns -1 when there is no stream or the queue broke, so a vanished device is noticed). The GUI reaches it through `plat_audio_*` in `include/gui/platform.h`; `gui/core/sound.cpp` synthesises the four GUI sounds into `int16_t` periods and writes as many as the device has free from `sound_tick()` once per frame, so rendering never waits for audio. The shell's `sound` command and the GUI share the device: the GUI opens the stream only while it plays and closes it 250 ms after the last write.

**Settings.** `gui/core/prefs.cpp` owns `g_prefs` (all user choices, including the alarm list), a tolerant text parser / serialiser for `~/.config/rioos/gui.conf` and the time zone table. Reading and writing go through `plat_prefs_read/write`, implemented on the kernel file system with the shell user's home (journaled `fs_write_data`). Writes are debounced (700 ms), skipped when the serialised text did not change, retried after 5 s when they fail, and flushed in `gui_stop()`. Dark mode is a compositor stage (`g_win` -> `g_win_light` per painted rectangle, CSS invert + hue-rotate in integer maths), brightness a multiply in the frame-buffer copy (no recomposition), the time zone goes to the kernel through `display_set_tz_minutes`.

**Pump hook.** `include/idle_hook.h` is a one-function-pointer indirection (`pump_hook_set`, `pump_hook_run`) installed by `display_boot()` with `display_idle`. Console output (every 256 characters), `net_poll_once()` and the `sleep` command call `pump_hook_run()`, so the GUI is drawn while a long command is running although it is still the same thread. `display_idle()` refuses to run in an interrupt (`interrupt_in_irq()`), during a mode switch or re-entered, and is rate limited to one frame per 8 ms. Host tests never install a hook. Ctrl+C reaches a running command from three sources through one filter: `uart_poll_job_keys` -> `keyboard_poll_job_keys` -> `input_key_filter`.

**Render caches.** A shadow (`ShadowSprite`) or home icon (`IconSprite`) that was drawn with the same arguments in the previous frame is kept as a premultiplied sprite and blitted; see [GUI.md](./GUI.md), *Render caches*.

## Rectangle flush (v1.18.1)

`plat_present(x0, y0, x1, y1)` (`include/gui/platform.h`) receives the bounding rectangle of everything the compositor copied into the frame buffer in this frame (one call per frame; a mode switch or `comp_force_full()` presents the whole frame buffer).
The kernel platform forwards it to `fb_present_area()`, which cleans the data cache for those rows / columns only and, with virtio-gpu, calls `virtio_gpu_flush_area()`: one `TRANSFER_TO_HOST_2D` with `r = {x, y, w, h}` and `offset = (y * width + x) * 4`
(the host walks the rows with the resource stride) and one `RESOURCE_FLUSH` of the same rectangle. A request that arrives while a flush runs (IRQ or another CPU) is merged into the bounding box and sent by the running one. The host window therefore copies, scales and paints
only the changed part: the 512-wide viewport in the 1024-wide frame buffer used to cost twice the pixels because whole rows were sent. `virtio_gpu_flush_pixels()` counts the pixels sent (`fbinfo`).

## UEFI boot and the RAM-disk root (v1.21.0)

Until 1.20.0 the only way to start the kernel was QEMU's `-kernel build/kernel.elf` (the ELF is loaded at `0x40100000`, the device tree sits at `0x40000000`, the root disk is a virtio-blk device). 1.21.0 adds a second way, a single bootable image, `rioos.iso`:

```
firmware (EDK II) -> EFI/BOOT/BOOTAA64.EFI (boot/uefi/loader.c) -> kernel entry (boot/boot.S) -> kernel_main -> storage_init: RAM-disk root
```

- **Image** (`tools/mkiso.py`, `linux/build-iso.sh`): ISO 9660 + one El Torito entry (platform `0xEF`, no emulation) -> a FAT16 volume holding `EFI/BOOT/BOOTAA64.EFI`, `RIOOS/KERNEL.ELF`, `RIOOS/DISK.IMG`. Written by the Python tool itself (no xorriso, no mtools), byte-for-byte reproducible. The loader is a PE/COFF application built with `clang --target=aarch64-unknown-windows` + `lld-link` from `boot/uefi/loader.c` and a minimal `boot/uefi/efi.h` (no gnu-efi / EDK II headers).
- **Loader.** (1) Reads the ELF program headers; every `PT_LOAD` must lie in `0x40000000-0x50000000` with `vaddr == paddr`. (2) EDK II may own pages inside the kernel's window (boot-services data such as its pool), so nothing is written there while boot services live: the segments, `DISK.IMG` and the device tree go into **staging buffers** in free memory outside the window. (3) The window is checked against the memory map (free, loader and boot-services memory only; runtime services, ACPI or MMIO inside it is an error). (4) `ExitBootServices`. (5) Window zeroed (BSS), segments copied to their link addresses, boot-info block + device-tree copy + RAM disk placed right behind the kernel image (`__heap_start`), data cache cleaned and invalidated by VA for the kernel, the reserved range and the loader image. (6) At EL2 `HCR_EL2` is set to RW only and `SCTLR_EL2/EL1` lose M, A, C, I, WXN, EE; at EL1 `SCTLR_EL1` the same; the timers are stopped, DAIF masked, the instruction cache invalidated; jump with `x0` = device tree, `x1` = `0x52494F53424F4F54` ("RIOSBOOT"), `x2` = `RiosBootInfo*`.
- **Device tree.** EDK II on QEMU `virt` publishes no DTB table when it prefers ACPI, but QEMU still leaves the tree at `0x40000000`; the loader takes the firmware table when there is one, else that copy, else hands over nothing (the kernel then scans the virtio-mmio window `0x0a000000...`, as it does for any unreadable tree). Either way `boot_dtb_ptr` points into the reserved range, which the heap never touches.
- **Kernel side.** `boot/boot.S` keeps `x0` / `x2` only when `x1` is the magic (a `-kernel` start has `x1 = 0`, so that path is exactly as before) and stores `boot_dtb_ptr` / `boot_info_ptr` (`kernel/bootinfo.cpp` validates the block: magic, version, check word, every address inside RAM). `memory_init()` starts the heap behind `reserved_end`. `drivers/storage.cpp` has a fifth backend, **BK_RAM**: sectors are copied from / to the RAM disk; it is chosen when the boot-info has a RAM disk and no attached virtio-blk / NVMe / AHCI disk already holds a MyFS superblock (so an attached, formatted disk makes the session persistent; a blank one is ignored). `mount` shows `RAM disk from rioos.iso` and `live`.
- **What stays as it was:** the kernel is still linked at `0x40100000` for 256 MiB of RAM, with PSCI over `smc` (so `virtualization=on`, as in all run scripts); the firmware's own devices are not used: the kernel resets and drives virtio / GIC / timer itself.
- **Not covered:** real hardware (cache maintenance and the MMU switch-off were exercised only on QEMU TCG, which does not model caches), Secure Boot, a hybrid MBR / GPT so that the image can be written to a USB stick, ACPI, EFI runtime services (they are not called), persistence of the RAM disk.

Tests: `tests/qemu_iso.py` (image structure parsed back, reproducible build, boot, SMP, attached disks, broken kernel), `tests/iso_smoke.py` (the CI gate). Details for users: [BUILD_AND_RUN.md](./BUILD_AND_RUN.md), *Boot from rioos.iso*.

## Browser (v1.20.0)

`gui/apps/browser.cpp` is the app; the engine it uses (`gui/web/`, interface `include/web.h`) is portable C++17 with no kernel dependency except `gui::plat_alloc` / `plat_free`, so `tests/web_host_test.cpp` runs it on the host with ASan + UBSan.

- **URL** (`web_url.cpp`): parse (http, https, file, about), resolve a reference against a base (RFC 3986 dot segments, query, fragment), normalise, `url_from_input()` for the address field. No heap use beyond fixed buffers (`URL_MAX` 1024).
- **HTTP** (`web_http.cpp`): an incremental HTTP/1.1 response parser (status line, headers, `Content-Length`, chunked with extensions and trailers, close-delimited) fed byte by byte or in any slicing, and `fetch()`: request, redirects (8; 301/302/303/307/308), body cap 2 MiB, over a small `Transport` interface
  (`connect / send / recv / close / cancelled / now / progress`). Only `Content-Encoding: identity` is understood; anything else is an error page, not garbage on the screen.
- **HTML** (`web_html.cpp`): a **resumable** tokenizer + layout. `doc_feed()` takes bytes as they arrive, `doc_layout(budget)` runs for a time budget and returns, so the app lays a big page out over several frames (6 ms each, measured with `plat_busy_ms()`). The output is a list of **lines of styled runs** (font, link id, margin, quote depth,
  list markers) in pools with fixed caps (4 MiB of text, 250 000 runs, 120 000 lines, 8 192 links, 1 024 anchors), so a hostile page can only make the document stop growing (`limit_hit`), never exhaust memory. Every pool write reserves first, then writes (an allocation failure leaves the document consistent: `tests/web_host_test.cpp` fails each allocation in turn).
  `web_chars.cpp` maps characters to what the built-in fonts have (entities, UTF-8, windows-1252).
- **The network job** (`net/web_job.cpp`, `include/web_job.h`): the kernel `Transport`: DNS (4 s), TCP connect (6 s), TLS 1.3 (`tls_set_verify(1)`, host name check, trust store of `certs`), receive in slices of 250 ms so a stop is seen quickly; idle limit 15 s, total 90 s. States `IDLE / QUEUED / RUNNING / DONE`; cancel of a queued job is immediate, of a running one a flag the transport checks.
- **Why a deferred job.** Network calls block and pump the GUI (`net_poll_once -> pump_hook_run -> display_idle`), and a GUI frame must not nest inside a GUI frame. The app only calls `plat_web_start()`; the job is queued with `display_defer()` and run by the **shell thread at its idle point** (`display_run_deferred()` in `shell()` when no key is waiting; it refuses
  to run inside a frame, an IRQ, a mode switch or another job). While it waits for the network the GUI keeps drawing through the pump hooks. The price is that the shell is busy meanwhile. `browser_app_shutdown()` (GUI teardown) abandons a running job.
- **The app** (`gui/apps/browser.cpp`): `tick()` pumps the job (start when the shell is free, progress chip, result -> document, redirect / refresh handling), feeds the layout, paints the visible lines, handles taps (links, toolbar, address field), keys and history (24 entries with scroll). Fonts: the GUI's own (body 18, bold, headings 22 / 36, mono, small).
- **Diagnostics:** `display browser`, `display browser text [n]`, `display browser find TEXT` (`gui_browser_info()` etc. in `include/gui/gui.h`); the QEMU tests read the page with them.
- **Serial driver fix:** `uart_getc()` now takes the keys queued by `uart_poll_job_keys()` before reading the hardware FIFO (before, a key typed during a command left `uart_has_data()` true while `uart_getc()` waited for the next key, and the shell's idle point - where deferred jobs run - was never reached again).

Tests: `tests/web_host_test.cpp`, `tests/gui_host_v120.inc` (with the fake `plat_web_*` in `tests/gui_host_platform.cpp`), `tests/qemu_browser.py`. Details for users: [GUI.md](./GUI.md), *Browser app*.

## Doom (v1.19.0)

`games/doom/` holds a complete game, and the GUI app `gui/apps/doom.cpp` drives it. Licences are kept apart (engine GPL-2, data BSD 3-clause, RioOS code MIT): `games/doom/NOTICE.md`.

**The engine runs inside the kernel, as a cooperative task of the GUI.** `games/doom/engine/` is doomgeneric (C, compiled `-O2 -w`: third-party code); `games/doom/rioos/` is our platform layer and a small freestanding C library
(`rlibc_mem.c` malloc, `rlibc_fmt.c` printf / sscanf without floating point, `rlibc_str.c` string and ctype functions, `rlibc_io.c` stdio and file functions on top of kernel services, plain C compiled `-Wall -Wextra -Werror`);
`doom_host.cpp` implements the kernel services (`rio_host_*`: allocation, time, log, the game folder). Nothing in the library uses floating point or system calls, so it fits the kernel's `-mgeneral-regs-only` rule.

- **Stepping.** The engine never loops on its own. The app calls `rio_doom_step()` once per GUI frame; it runs `doomgeneric_Tick()` once when a game tic (1/35 s) is due (`I_GetTime` is driven by the kernel timer) and returns. The engine's own wait loop is never entered, so the
  shell thread is never held for more than one tic. `D_ResyncTiming()` forgets the time that passed while the window was closed.
- **State.** The linker script (`boot/linker.ld`) gathers the engine's `.data` / `.bss` into the section `.doom_state` (352 KB, `__doom_state_start/end`). `rio_doom_start()` snapshots it once before the first start and restores it before every later one, which is how
  the game can be left and entered again with global state exactly as at the first run.
- **exit() and I_Error().** They `rio_longjmp()` (`rio_jmp.S`, saves and restores the callee-saved registers; pairs with `rio_setjmp()`) back to `rio_doom_start()` / `rio_doom_step()`, record "ended" or the error text (what the engine wrote to stderr), and the app shows the end screen.
- **Memory.** A private heap of 14 MB (fallback 10 MB, one block taken with `plat_alloc` / `rio_host_alloc`) is the engine's malloc; it is given back when the game stops, which `rio_heap_check()` and the QEMU test verify. The picture is `DG_ScreenBuffer`
  (320x200, palette indices; the app converts with the palette while scaling to 512x384).
- **Data.** `games/doom/rioos/doom_wad.S` `.incbin`s `games/doom/wad/freedoom1.wad` (29 MB) into the kernel image; the engine opens the WAD through `rlibc_io.c`, which maps the file name to either a WAD in `~/games/doom` (loaded with `fs_read_file` into a heap block, tried first,
  the IWAD names in the order `doom2 doom doom1 plutonia tnt freedoom2 freedoom1 freedm chex hacx`) or the built-in image (its data stay in the kernel image: never copied as a whole, never freed, read-only). Savegames go through `fs_write_data` to `~/games/doom` (the GUI acts as the logged-in user,
  who cannot create folders in `/`). doomgeneric's config file code is compiled out upstream (`#if ORIGCODE`), so Doom's own settings are not saved.
- **Input.** `plat_keys_poll()` reads the raw virtio-keyboard state (`virtio_input_keys_poll`: held keys and keys pressed since the last poll). Every Doom key has several sources (physical key, stick, buttons, aim, latch, tap); a key is "down" while any source holds it, is held for
  at least 60 ms and at least one engine tic (a quick tap is never lost), and is released only when all sources let go. Weapon switching is edge-triggered in the engine, fire and use are polled (hold at least one tic).
- **RAM.** The kernel image is about 73 MB (29 MB WAD, 41 MB bss including 17 MB of 9p cache), so `RIOOS_RAM_SIZE` (`include/memory.h`) is **256 MiB** since 1.19.0 (the MMU's L3 tables are derived from it; QEMU must run with `-m 256M`, the run scripts do). The heap
  spans RAM up to the guard; the page pool (48 MB) is carved from it at boot.

Tests: `tests/gui_host_v119.inc` (the app against a fake engine in `tests/gui_host_platform.cpp`), the `doom` session of `tests/qemu_gui.py` (the real engine in QEMU). Details for users: [GUI.md](./GUI.md), *Doom app*.

## Touch screen (v1.18.0)

`include/touch_mt.h` is a small header-only state machine (`TouchMt`, `touch_mt_feed`) fed with the raw `virtio_input_event` stream of a multi-touch device: `ABS_MT_SLOT` selects a slot, `ABS_MT_TRACKING_ID >= 0` starts a contact and `-1` ends it,
`ABS_MT_POSITION_X/Y` move it, and the `SYN_REPORT` that closes the frame emits one pointer event (x, y, pressed) if the **primary** contact changed. The primary contact is the first one that started while none was active; other contacts are tracked
(so that their end is understood) but never move the pointer; when the primary ends the pointer is released at its last position and the others stay ignored until a new contact starts. Coordinates are normalised to 0..32767 from the axis range
the device reports, so the result looks exactly like the tablet's and the GUI needs nothing new.

`drivers/virtio_input.cpp` decides whether a device is a touch screen from its `EV_ABS` configuration, ignores `BTN_TOUCH` / `ABS_X` / `ABS_Y` on it, and passes the mouse buttons, the wheel and their `SYN` that QEMU routes to it (QEMU sends buttons to
the input handler activated last) on to the mouse device. The event queue has 64 buffers because QEMU discards a whole frame that does not fit.
