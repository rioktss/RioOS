# Build and Run RioOS

This guide explains how to build RioOS, boot it in QEMU, and troubleshoot common environment problems.

RioOS is a bare-metal ARM64/AArch64 project. Your host operating system provides the compiler, build tools, and QEMU; the kernel itself runs as the guest software.

## 1. Requirements

The build expects these commands to be available in `PATH`:

```text
clang
clang++
ld.lld
python3 (or python)
qemu-system-aarch64
```

The compiler must support:

```text
--target=aarch64-none-elf
```

Check your environment:

```bash
clang --version
clang++ --version
ld.lld --version
python3 --version
qemu-system-aarch64 --version
```

## 2. Clone the repository

```bash
git clone https://github.com/rioktss/RioOS.git
cd RioOS
```

## 3. Linux / WSL

Linux and WSL use the scripts in `linux/`. From the repository root:

```bash
chmod +x linux/*.sh
./linux/build.sh
./linux/run.sh
```

Build and immediately boot the serial/headless runner:

```bash
./linux/build.sh --run
```

For the shell in a QEMU window (mouse-wheel scrollback), use `./linux/run-terminal.sh`; for the native GUI, use `./linux/run-gui.sh` (see [GUI.md](./GUI.md)).

## 4. Arch Linux

Install the main dependencies:

```bash
sudo pacman -Syu
sudo pacman -S clang lld python qemu-desktop
```

Then build:

```bash
bash linux/build.sh
bash linux/run.sh
```

## 5. Debian / Ubuntu

Install the equivalent LLVM/Clang, LLD, Python 3, and QEMU packages provided by your distribution.

Verify:

```bash
clang --version
clang++ --version
ld.lld --version
python3 --version
qemu-system-aarch64 --version
```

Then:

```bash
chmod +x linux/*.sh
./linux/build.sh
./linux/run.sh
```

## 6. Termux / Android

Termux can be used as a development host when the required compiler, linker, Python, and QEMU packages are available in the user's environment.

After installing the dependencies:

```bash
clang --version
clang++ --version
ld.lld --version
python3 --version
qemu-system-aarch64 --version
```

Then run the Termux-specific entry points:

```bash
bash termux/build.sh
bash termux/run.sh
```

For the shell window, use `bash termux/run-terminal.sh`. Start Termux:X11 first for graphical windows and use a QEMU build with SDL or GTK support. If QEMU cannot access the expected acceleration features on a particular Android device, software emulation may still be possible but can be slower or unavailable depending on the Termux/QEMU build.

## 7. macOS

Use the scripts in `macos/`. Ensure that the installed LLVM/Clang supports `--target=aarch64-none-elf`, and install Python 3 and QEMU. The macOS window runners default to QEMU's `cocoa` backend; set `RIOOS_DISPLAY=sdl` if your QEMU build uses SDL instead.

```bash
bash macos/build.sh
bash macos/run.sh
bash macos/run-terminal.sh
```

## 8. Windows PowerShell

Install LLVM/Clang, LLD, Python 3, and QEMU. Ensure their executable directories are available in `PATH`.

Build:

```powershell
.\windows\build.ps1
```

Build and run:

```powershell
.\windows\build.ps1 --run
```

Run separately:

```powershell
.\windows\run.ps1
```

Optional:

```powershell
.\windows\build.ps1 --verbose
.\windows\build.ps1 --clean
```

## 9. QEMU configuration

The default Unix and PowerShell runners use these important settings:

```text
Machine       : virt
GIC           : v2
CPU           : cortex-a72
Memory        : 256M
Console       : nographic
Kernel        : build/kernel.elf
Disk          : storage/disk.img
Storage       : virtio-blk-device
Network       : virtio-net-device + user networking
```

The source of truth is the runner script itself:

- [`linux/run.sh`](../linux/run.sh)
- [`windows/run.ps1`](../windows/run.ps1)

To open the native GUI in a QEMU window, use `linux/run-gui.sh` (`termux/`, `macos/` `run-gui.sh`, `windows/run-gui.ps1`; virtio-gpu, `RIOOS_GPU=ramfb` for the fallback; `Ctrl+Alt+F1` / `Ctrl+Alt+F2` switch between text terminal and GUI). To open the RioOS shell in a QEMU window, use `linux/run-terminal.sh` on Linux/WSL, `termux/run-terminal.sh` on Termux:X11, `macos/run-terminal.sh` on macOS, or `windows/run-terminal.ps1` in PowerShell. Linux and Termux can select SDL with `RIOOS_DISPLAY=sdl` when GTK is unavailable; macOS defaults to Cocoa and can select SDL. The window needs `ramfb` plus VirtIO keyboard/tablet devices (the scripts check for them). The `run` script stays the serial-console option in the host terminal.

**Touch screen (1.18.0; input mode reworked in 1.18.1).** `RIOOS_TOUCH_MODE` selects how fingers reach RioOS:

| `RIOOS_TOUCH_MODE` | What the script does | When |
|---|---|---|
| `auto` (default) | `pointer` for a GTK window on X11 (Termux:X11, a Linux desktop), `native` for GTK on Wayland, `off` for SDL / Cocoa / Windows | always a safe choice |
| `pointer` | a finger acts as the mouse: `GDK_CORE_DEVICE_EVENTS=1` makes QEMU's GTK window use plain pointer events; no touch device is added | the X11 default |
| `native` | adds `-device virtio-multitouch-device` (QEMU 8.1+): raw multi-touch, the first finger is the pointer | Wayland; **stops working after about ten touches on X11** |
| `off` | no touch device, no GTK setting (`RIOOS_TOUCH=0` is the older spelling) | |

**Why `pointer` on X11 (the freeze of 1.18.0).** QEMU's GTK window uses the X11 touch id as the slot number of the touch device and accepts the slots 0-9 only. X11 hands out ever growing ids (Termux:X11 printed `Unexpected touch slot number: 89 >= 10` ... `101 >= 10`),
so the first touches worked and after about ten of them every touch was rejected - and each rejection is a line on the terminal, which can stall QEMU itself. 1.18.1 avoids touch ids altogether (`pointer`) and also filters QEMU's stderr (see below).

In **Termux:X11** open its preferences, *Input*, touchscreen input mode: **Simulated touchscreen** is the most compatible choice (a tap is a left click, a long tap holds the button for dragging, two-finger swipes scroll). *Direct touch* should work too with `pointer`
(the X server turns the first finger into a pointer), but that depends on Termux:X11 and was not tested here; *Trackpad* moves a pointer like a laptop touchpad. The SDL window (`RIOOS_DISPLAY=sdl`) turns touches into mouse events by itself. A second finger is ignored.

**Speed of the window (1.18.1).** What the scripts and the kernel do about lag, and what you can switch on:

- QEMU's stderr goes through a filter in the script (a pipe): a terminal that cannot keep up (Termux) no longer makes QEMU wait for it; the touch warning above is shown once as a note, all other messages pass unchanged, and QEMU's exit status is kept.
- The kernel sends only the changed **rectangle** to the host window (columns and rows, 1.18.1; before, full-width rows), so the host copies, scales and paints half of the pixels or less (a scroll in Settings now sends about 24 Kpixels per flush on average instead of up to 786).
- `RIOOS_ZOOM=off` (GTK): show the picture at its own size (1024x768) instead of scaling it to the window; the scaling is done by the host CPU, which is the most expensive part on a phone. In Termux:X11 set the display resolution (preferences, *Display*)
  to 1024x768 as well: Android then scales it on the GPU for free.
- `RIOOS_GL=1` (GTK or SDL): draw the window with OpenGL, so the host GPU scales and shows the picture. Experimental: it needs a QEMU built with OpenGL support and a working GL driver (QEMU stops with `OpenGL support is disabled` otherwise: start again without it).
- **Not possible:** a real 3D / GPU acceleration of RioOS itself (virgl needs a 3D driver in the guest; RioOS draws with its own software renderer, which costs 0.3 ms of host CPU per frame here). The guest cannot use the phone's GPU; the host-side options above are what helps.

## 9b. Boot from rioos.iso (1.21.0)

`rioos.iso` is the kernel **and** its disk image in one file. QEMU boots it with nothing else: no `-kernel`, no disk image.

```bash
bash linux/build.sh            # build/kernel.elf + storage/disk.img (as always)
bash linux/build-iso.sh        # -> build/rioos.iso   (needs clang, lld-link and python3 only)
bash linux/run-iso.sh          # serial console;  RIOOS_GUI=1 bash linux/run-iso.sh  for the GUI window
```

or, without the script (this is the whole command; the firmware file is the only extra, UEFI needs one):

```bash
qemu-system-aarch64 -M virt,gic-version=2,virtualization=on -cpu cortex-a72 -m 256M -nographic \
  -bios /usr/share/qemu-efi-aarch64/QEMU_EFI.fd \
  -drive if=none,id=cd0,media=cdrom,format=raw,readonly=on,file=build/rioos.iso \
  -device virtio-scsi-pci -device scsi-cd,drive=cd0 -device virtio-rng-device
```

Firmware: Debian / Ubuntu `qemu-efi-aarch64` (`/usr/share/qemu-efi-aarch64/QEMU_EFI.fd`), Arch `edk2-aarch64`, QEMU's own `share/qemu/edk2-aarch64-code.fd`; `RIOOS_FW=<file>` picks one for `run-iso.sh` (it also looks in the usual places). Keep `virtualization=on` and `-m 256M`: the kernel talks PSCI over `smc` and is built for 256 MiB, as with `-kernel`.
The CD must be a **SCSI / USB CD**, not a virtio-blk disk: a virtio-blk disk is what the kernel would try to use as its root disk.

**What is inside.** `rioos.iso` is an ISO 9660 image with one El Torito UEFI boot entry. The boot image is a FAT16 volume with `EFI/BOOT/BOOTAA64.EFI` (the loader, `boot/uefi/loader.c`), `RIOOS/KERNEL.ELF` (= `build/kernel.elf`) and `RIOOS/DISK.IMG` (= `storage/disk.img`). `tools/mkiso.py` writes it (standard library only, reproducible: the same inputs give the same bytes), so neither xorriso nor mtools is needed.

**What happens at boot.** The firmware finds `BOOTAA64.EFI` on the CD and starts it. The loader reads `KERNEL.ELF` and `DISK.IMG` into free memory, leaves the firmware (`ExitBootServices`), copies the kernel segments to their link address (`0x40100000`), puts a boot-info block, a copy of the device tree and the disk image right behind the kernel image (`include/bootinfo.h`), switches the caches and the MMU off and jumps to the kernel with `x0` = device tree, `x1` = `"RIOSBOOT"`, `x2` = the boot-info block. The kernel moves the start of its heap behind that block and uses the disk image as the **RAM-disk root device** (`drivers/storage.cpp`, backend 4). A `-kernel` start is unchanged (it leaves `x1` = 0).

**A live session.** The root file system is a copy in RAM: everything you change is lost at power-off (`mount` says `live (RAM disk from rioos.iso ...)`). To keep data, attach a disk that already holds a RioOS file system, e.g. a copy of `storage/disk.img`:

```bash
cp storage/disk.img mydisk.img
RIOOS_DISK=mydisk.img bash linux/run-iso.sh        # mydisk.img becomes "/" and keeps your changes
```

A virtio-blk disk with a RioOS file system wins over the RAM disk; a blank image is ignored (the RAM disk is used and the blank disk stays untouched).

**GitHub Actions and the release.** `.github/workflows/ci.yml` does a clean build with all host tests, builds `rioos.iso`, boots it in QEMU (`tests/iso_smoke.py`, the job fails if it does not reach the shell) and keeps it as a workflow artifact. It then publishes `rioos.iso` and `rioos.iso.sha256` as release assets: a push of a tag `v*` creates the release `<tag>`; a push to the default branch replaces the rolling pre-release `latest`. Pull requests and other branches only build and test. The release job needs the repository setting *Actions > General > Workflow permissions* to allow the job's `contents: write` (the default for personal repositories; organisations may restrict it).

Limits (1.21.0): AArch64 / QEMU `virt` only (the kernel's devices are QEMU's); the image is **not** a hybrid disk image (it boots as a CD, not from a USB stick written with `dd`); the RAM disk and the kernel must fit the 256 MiB the kernel is built for; the loader was tested with EDK II on QEMU TCG (caches are not modelled there, so the cache maintenance before the jump is untested on real hardware).

## 10. Build outputs

After a successful build, the important generated files are:

```text
build/kernel.elf
build/user_init.elf
build/nano.elf
build/calc.elf
storage/disk.img
build/rioos.iso            (bash linux/build-iso.sh, 1.21.0: UEFI loader + kernel + disk image)
build/uefi/BOOTAA64.EFI    (the loader inside it)
```

Not every optional userspace artifact is guaranteed to exist in every future revision; consult `linux/build.sh` for the current build flow.

## 11. Environment overrides

The build scripts support tool overrides through environment variables.

Example:

```bash
CLANG=/path/to/clang \
CXX=/path/to/clang++ \
LD=/path/to/ld.lld \
QEMU=/path/to/qemu-system-aarch64 \
./linux/build.sh
```

`linux/build.sh` builds `input_host_test` and `gui_host_test` with AddressSanitizer + UBSan when the compiler ships the sanitizer runtime;
otherwise it prints `note: sanitizers unavailable ...` and builds them without (the tests still run). The default `clang++` on a stock Ubuntu
has no ASan runtime unless `libclang-rt-dev` is installed. Do **not** set `CXX=g++` for `build.sh`: the kernel is compiled with clang-only flags and the build fails with GCC.
To run the GUI host test under ASan + UBSan on such a machine, compile the host-test sources by hand with `g++ -std=c++17 -O1 -fsanitize=address,undefined -DHOST_TEST -iquote include -Itests`
(`tests/gui_host_platform.cpp`, every `gui/*/*.cpp` except `gui/core/platform_kernel.cpp`, `tests/gui_host_test.cpp`) and run it with `gui/assets/gui_assets.bin` as its argument (this is how the 1.17.0 release was checked: 75620 checks, 0 failed; `bash tests/gui_bench.sh` prints the host cost of a GUI frame per scenario and `python3 tests/qemu_perf.py` the QEMU boot / idle / latency / frame numbers of a build).

The QEMU runners also support:

```bash
RIOOS_MEM=256M
RIOOS_CPU=cortex-a72
```

**1.19.0: 256M is the minimum.** The kernel image is ~73 MB (it contains the 29 MB Freedoom WAD of the Doom app) and the Doom engine takes a 14 MB heap while it runs, so QEMU must be started with `-m 256M` or more. Less is **not supported**: the memory map is built for 256 MiB (`RIOOS_RAM_SIZE` in `include/memory.h`), so with `-m 128M` the kernel still reaches the shell but treats memory that QEMU does not have as RAM. The run scripts of this package default to 256M; more than 256M works but RioOS uses only the first 256 MiB.

Example:

```bash
RIOOS_MEM=256M RIOOS_CPU=cortex-a72 ./linux/run.sh
```

## 12. What the build script does

At a high level, `linux/build.sh` performs these stages:

```text
1. Build userspace programs
2. Build the host filesystem formatter/tools
3. Prepare storage/disk.img
4. Compile boot and exception entry code
5. Compile the kernel modules (5c: the Doom engine and its C library, build/doom/; 1.20.0: `net/web_job.cpp` and the Browser app / web engine in the GUI sources)
6. Link build/kernel.elf
7. Inspect/verify the kernel ELF
8. Run host-side tests (the web engine `web_host_test`, the GUI host test, ... in 1.20.0)
9. Run release verification
```

The build intentionally separates host tools/tests from the freestanding ARM64 kernel.

## 13. First boot

When QEMU starts, RioOS uses the serial console. A typical boot ends at an interactive shell prompt similar to:

```text
MyKernel initialization complete.
Welcome to MyKernel!
Type 'help' to get started.

[home@RioOS ]$
```

Start with:

```text
help
version
mem
ls
pwd
ps
sched
```

The available command set may change as RioOS evolves.

## 14. Troubleshooting

### `RioOS loader: KERNEL.ELF is not a little-endian AArch64 ELF64 failed, status 0x8000000000000001`

The `RIOOS/KERNEL.ELF` on the ISO does not start with `7f 45 4c 46` (the loader prints the first 8 bytes it found; a file of zeros is a kernel link that did not finish). Since 1.21.2 `build-iso.sh` refuses to pack such a file. Rebuild from scratch and check:

```
bash linux/build.sh --clean && bash linux/build-iso.sh
file build/kernel.elf            # ELF 64-bit LSB executable, ARM aarch64
head -c 4 build/kernel.elf | od -An -tx1     # 7f 45 4c 46
```

On Termux/Android a link can be killed for lack of memory or storage (`ld.lld` maps the whole output file first); build in the home directory (`~`), not on shared storage (`/sdcard`), keep 2 GB free, and run the build again. If it still happens, send `ls -l build/kernel.elf` and `sha256sum build/kernel.elf`.

### `qemu-system-aarch64: command not found`

Install QEMU for your platform or point `QEMU` at the executable:

```bash
QEMU=/custom/path/qemu-system-aarch64 ./linux/run.sh
```

### `clang: command not found`

Install LLVM/Clang and make sure `clang` and `clang++` are in `PATH`.

### `ld.lld: command not found`

Install the LLVM LLD package and verify:

```bash
ld.lld --version
```

### `build/kernel.elf not found`

Run the build first:

```bash
./linux/build.sh
```

### `rioos.iso` does not boot / `no UEFI firmware`

`bash linux/run-iso.sh` needs a UEFI firmware file for AArch64 (`qemu-efi-aarch64`, `edk2-aarch64`, or QEMU's `edk2-aarch64-code.fd`; `RIOOS_FW=<file>`). The firmware prints a lot before the loader ("RioOS UEFI loader") appears - give it a few seconds. If the loader says `kernel window is not free` or `... is not in the firmware memory map`, the machine has less than 256 MiB of RAM at `0x40000000` (use `-m 256M` on `-M virt`). Without `virtualization=on` the kernel stops with an exception in `smp_boot_secondaries` (this is also true for `-kernel`).

### `storage/disk.img not found`

Run the build first. The build system creates and prepares the persistent disk image when needed.

### Build succeeds but QEMU behaves differently

QEMU version, host platform, terminal handling, and acceleration support can affect runtime behaviour. Compare your environment against the QEMU configuration documented above and reproduce the problem from a clean build when possible.

## 15. Cleaning generated output

On Unix-like systems:

```bash
./linux/build.sh --clean
```

On Windows:

```powershell
.\windows\build.ps1 --clean
```

Cleaning removes generated build/test artifacts; it is separate from the source tree.

## P0 hardening release

The 1.6.1 build includes process-manager and logical scheduler regression tests, stricter ELF load-segment/page-permission validation, and syscall pointer-scan overflow guards. Normal boot keeps timer IRQ disabled. Review [P0_HARDENING.md](./P0_HARDENING.md) for verified scope and known scheduler limits.


## P1 descriptor and pipes release (v1.7.0)

Version 1.7.0 adds process-PID-scoped descriptor tables, shared open-file descriptions for `dup`/`dup2`, and a bounded non-blocking kernel pipe syscall. Run `bash linux/build.sh` to execute the new host regressions. See [P1_FD_PIPES.md](./P1_FD_PIPES.md) for behavior and limitations. This does not add `fork()`/`wait()` or concurrent EL0 process execution; timer IRQ remains disabled at boot.

## P2 filesystem and permissions (v1.8.0)

The filesystem persists owner UID/GID in unused inode metadata bytes and migrates older images without changing their inode size. Standard user identity is UID/GID `1000`; root is UID/GID `0`. The development root password is `123` (embedded demo credential; not production security).

New commands: `stat <path>`, `chown <uid> <gid> <path>` (root only), and `truncate <path> <size>` (up to 262144 bytes; extension is zero-filled). `chmod` now requires file ownership or root. File reads/writes, parent-directory mutations, path traversal, and ELF execution check mode bits. `diskread`, `diskwrite`, and `diskflush` require root.

P2 userspace syscall helpers are `user_fs_stat`, `user_fs_truncate`, and `user_fs_chmod` in `include/user_api.h`. Run `bash linux/build.sh --clean` to rebuild and execute filesystem permission/migration and syscall regression tests. The kernel still uses a single global shell credential context, so this is educational access control rather than a hardened multi-user security boundary. Timer IRQ stays off at boot.

## P3 networking (UDP/DNS and outbound TCP)

The networking stack retains owner-PID-scoped UDP handles, IPv4/UDP validation, DNS A-record queries and their EL0 syscall helpers, and adds four bounded outbound TCP client sockets with ACK-based send, receive buffering, close handling, and userspace syscall helpers. The `httpget <hostname> [path]` command fetches up to 4096 bytes from a **plain HTTP** service on port 80. The default DNS address is `10.0.2.3` for QEMU user-mode networking. HTTPS/TLS is not implemented. See [P3 networking notes](./P3_NETWORKING.md) for API use and limits.

Run `bash linux/build.sh --clean` for the AArch64 clean build and host regressions. On a machine with `qemu-system-aarch64`, run `net`, `ping 10.0.2.2`, `nslookup example.com`, and `httpget neverssl.com /`. Host tests use a fake NIC/peer and are not a replacement for the real QEMU runtime test. DHCP, IPv6, IP fragment reassembly, full TCP congestion/reassembly, and TLS remain out of scope; timer IRQ stays disabled at boot.


## P4 SMP/driver foundations (v1.10.0)

Run `bash linux/build.sh --clean` (or `.\windows\build.ps1 --clean` in PowerShell) to build the new SMP and framebuffer host regressions alongside the existing suite. There are 14 host-test executables. The release check verifies SMP stays disabled, the framebuffer host test is present, VirtIO-Net RX buffers are bounded, and timer IRQ has not been enabled in the normal boot path.

After launching QEMU on a host with `qemu-system-aarch64`, try `smp` and `fbinfo`. `smp` should report one online CPU and disabled SMP. `fbinfo` explains that the software framebuffer is not yet connected to a QEMU display; the UART remains the interactive console. Keep timer IRQ disabled during ordinary boot.


## Terminal window and timer IRQ (v1.13.0)

`run.sh` / `run.ps1` start RioOS in the host terminal. `run-terminal.sh` / `run-terminal.ps1` start it in a QEMU window (GTK or SDL; Cocoa on macOS) with `-device ramfb`, `virtio-keyboard-device` and `virtio-tablet-device`: the kernel draws the shell with a DejaVu Sans Mono terminal font and you scroll history with the mouse wheel (or Shift+PageUp/PageDown). The old pixel UI and `.rpk` packages are gone; since 1.15.0 `run-gui.sh` shows a new native GUI (see [GUI.md](./GUI.md)). Details: [TERMINAL.md](./TERMINAL.md).

The timer IRQ is active (100 Hz) at boot and while EL0 programs run: try `irq status` and `irq selftest`. Details: [TIMER_IRQ.md](./TIMER_IRQ.md).
