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
Memory        : 128M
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

**Touch screen (1.18.0).** The GUI and terminal window scripts add `-device virtio-multitouch-device` (QEMU 8.1+) so that a touch screen works: the first finger is the pointer (tap, drag, swipe, sliders, on-screen keyboard); `RIOOS_TOUCH=0` leaves the device out.
In **Termux:X11** open its preferences and set the touchscreen input mode to **Direct touch** (the other modes make Termux:X11 send mouse events: *Trackpad* moves a pointer like a laptop touchpad, which is the awkward behaviour of earlier versions; a mouse
always worked). QEMU's GTK window (the default of `termux/run-gui.sh`) then receives real touch events and RioOS reacts to them. The SDL window (`RIOOS_DISPLAY=sdl`) turns touches into mouse events by itself. A second finger is ignored (no pinch, no two-finger scroll).

## 10. Build outputs

After a successful build, the important generated files are:

```text
build/kernel.elf
build/user_init.elf
build/nano.elf
build/calc.elf
storage/disk.img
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
RIOOS_MEM=128M
RIOOS_CPU=cortex-a72
```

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
5. Compile the kernel modules
6. Link build/kernel.elf
7. Inspect/verify the kernel ELF
8. Run host-side tests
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
