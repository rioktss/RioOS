# RioOS / MyKernel v1.9.0 P3 Test Matrix

## Automated in the release environment

- AArch64 kernel clean build with `-Wall -Wextra -Werror`
- User ELF clean build
- Kernel link with `ld.lld`
- No unresolved kernel ELF symbols
- Exception vector table exactly 2048 bytes and 2048-byte aligned
- Persistent filesystem host create/write/read/remount/delete test
- VFS host test (`tests/vfs_host_test.cpp`): writable `/home/user` startup, user can save there while root remains protected, `ls <dir>` with sizes, cwd path, `rm .` keeps cwd valid, VFS recursive remove path
- Filesystem host test also covers `fs_rename` (mv), mkdir-p, recursive remove, hidden files/default modes, UID/GID persistence/migration, owner/group/other permission denial, stat metadata, truncate zero-fill, and rejection of a corrupt `UINT64_MAX` inode size
- Network host test (`tests/net_host_test.cpp`): IPv4 parsing, ARP neighbor learning, UDP owner isolation/checksums, DNS A lookup, and TCP handshake/send/receive/FIN with a fake peer
- File-descriptor host test (`tests/fd_host_test.cpp`): read/write/seek/append/truncate, access modes, per-PID table isolation, shared offsets across `dup`/`dup2`, pipe transfer/ring semantics, non-blocking empty reads, EOF, and `EPIPE`
- Process manager host test (`tests/process_host_test.cpp`): valid states, bounded EL0 metadata, unique RUNNING record, protected built-ins, zombie/exit-code lifecycle, and refusing to destroy a running process
- Scheduler/process integration host test (`tests/scheduler_process_host_test.cpp`): logical-current selection, removal/cleanup, zombie compaction, and fallback selection
- Doom C library host test (`tests/doom_libc_host_test.c`, run by `linux/build.sh`): the port's malloc / printf / sscanf / string / ctype / number / qsort functions against the host's C library.
- Framebuffer terminal host test (`console_host_test`): ANSI handling, scrollback, wheel/page scrolling, snap-to-bottom, font anti-aliasing, hostile escape sequences.
- Disk image/superblock static verification
- ELF AArch64/LOAD/W+X/entry-permission static verification; loader rejects files with no execute bit even under root
- ZIP integrity verification

## Required on the user's Termux/QEMU host

- Full QEMU boot and visual/input verification (not run in the build container unless `qemu-system-aarch64` is available): `linux/run-terminal.sh` - type, scroll with the mouse wheel, run `nano`/`calc`, check `irq status` ticks while a program runs.
- `selftest` command
- `threads` followed by `thread-demo` (cooperative switching only; the 100 Hz tick keeps running)
- `fds` and `syscall fd` (open/write/seek/read/close/dup/pipe smoke tests); userspace wrapper execution still requires QEMU validation
- `export DEMO=ok`, `echo $DEMO`, `unset DEMO`, `echo $DEMO`
- `cat /etc/example | wc -l` against an existing file (or create a test file first)
- `disk` command
- `mmu` and `level` commands
- `exec /bin/init.elf`
- `nano test.txt` at the default `/home/user` prompt and in `/storage/home`: type, Ctrl+S, Ctrl+X, then `cat test.txt` in the same directory; a write to system-owned `/` should report permission denied unless logged in as root
- `cp a.txt b.txt`, `cp a.txt /storage/home`, `mv b.txt c.txt`, `mv c.txt /storage/home`, `ls /storage`; prompt shows the current directory
- `nano` with no argument prints usage; `nano <directory>` is refused
- `net` and `ping 10.0.2.2`
- `nslookup example.com` and `httpget neverssl.com /` to test real DNS and outbound plain HTTP
- Create a file under `/storage/home`, reboot QEMU, and confirm it remains

The release does not claim these QEMU runtime checks were executed inside
the release build container when `qemu-system-aarch64` is unavailable.


## P1 known limitations

- Generic pipes are kernel primitives, but the shell pipeline parser still uses its existing in-memory command path; arbitrary ELF-to-ELF pipelines are not yet wired up.
- `fork()`, `wait()`, descriptor inheritance, and concurrent user ELF processes are not implemented. They require per-process EL0 address spaces and a real process context switch.
- Pipe I/O is deliberately non-blocking; full/empty conditions return negative errno-like values rather than suspending a thread.
- The timer IRQ is active (100 Hz) during these tests; `irq selftest` restores it afterwards.


## P2 known limitations

- The root password `123` is compiled into the source for this development release. It only protects casual shell switching and is not secure against someone with the binary/source.
- Credentials are global to the current shell/syscall path, not stored in independent process credential structures; concurrent processes are not supported.
- The on-disk inode layout remains v1 and uses reserved bytes for UID/GID/tag. The migration path is regression-tested with host tests but still requires a real QEMU persistent-disk boot test.
- Full durability under sudden power loss, journaled transactions, symlinks/inodes beyond the current table, and open-file unlink semantics remain unimplemented.


## P3 networking limitations

- UDP handles use their own owner-PID-scoped namespace; they are not ordinary file descriptors yet.
- UDP receive and DNS lookup are polling-based. There is no IRQ-driven receive path.
- DNS supports A records only and uses a configured static DNS server (default `10.0.2.3`).
- TCP is a bounded outbound client: no passive listen/accept, congestion control, MSS negotiation, or out-of-order reassembly. HTTPS/TLS is not implemented; `httpget` is plain HTTP on port 80.
- DHCP, IPv6, fragment reassembly, and ARP cache expiry are not implemented.
- Actual QEMU networking tests (`ping 10.0.2.2`, `nslookup example.com`, `httpget neverssl.com /`) must be run outside the host-test environment.


## Extended release (preemptive EL0, processes, security, FS journal, drivers, network, SMP)

Host tests added to the build: `sha_host_test` (SHA-256, HMAC-SHA256, PBKDF2 vectors).

QEMU regression: `QEMU_BIOS=<pc-bios> python3 tests/qemu_regression.py [qemu-system-aarch64]` (34 checks, throw-away disk copy):
- session 1: `ktest` (28 checks: fork/COW, exec, wait, pipes, signals, mmap/brk/demand paging, privilege separation), `dltest` (dlopen/dlsym), shell scripting (`if/for/while/let/$?`), symlinks, remount ro/rw, journal, accounts (`su`, `useradd`, `/etc/passwd` PBKDF2 hashes)
- session 1b: reboot after `jtest` (journal commit without apply) must replay the transaction
- session 2: `-smp 4` secondary cores and `smp test`
- session 3: PCIe enumeration, NVMe and AHCI self-tests, root filesystem on NVMe
- session 4: DHCP, TCP server (`httpd`), IPv6 NDP/ICMPv6, ping against `tests/qemu_fake_peer.py` (needs QEMU `-netdev dgram`)

Round 2: host test `tls_host_test` (RFC 7748 X25519 vectors, NIST AES-GCM cases 2 and 4, RFC 5869 HKDF extract); QEMU sessions added:
- session 5: redirects, wildcards, `$()`, functions, `/tmp` volatility, `free`, >64 inodes
- session 6: xHCI + usb-kbd + usb-mouse via the QEMU monitor (`sendkey`, `mouse_move`)
- session 7: `tests/qemu_fake_peer2.py` TCP server (HTTP, echo, RST) and relay to `tests/tls_test_server.py` (real OpenSSL TLS 1.3): `dhcp renew`, `wget`, `nc`, `httpsget`, `wget https://`
- session 8 (round 3): multi-mount VFS with a second NVMe and AHCI disk, tmpfs, `mkfs`, `mount/umount/df`, cross-mount `mv`/`cp`, busy checks, persistence across reboot
- session 7 extended: IPv6 `udp6 send`, `nc` and `nc -z` over v6, `nc -l` accepting a v6 client

Round 5: host tests `softfloat_host_test` (bit-exact vs hardware), `libm_host_test`, `deflate_host_test` (vs zlib) run from build.sh; QEMU sessions added:
- session 11: `case`/`until`, echo quoting, `cat` pipe, Tab completion of arguments, `diff` (normal/-u/-q/-s/errors), `vi` (insert, yank/put, undo, search, `:s`, `:w`, `.`, `ZZ`, `-R`), new help/man entries
- session 12: gzip/gunzip/zcat and tar (tar + tgz) exchanged with host Python through a FAT32 image (both directions)
- session 13: `pkg` (build/update/search/install with dependency/verify/owner/remove protection) and `cc` (`tests/cprog/*.c`: language features, argv, runtime faults, compile errors, `-c -S -o -x`, scanf, step limit)
- libctest expects 54/54

Round 6: host syscall test extended for syscalls 60-64; QEMU session added:
- session 14: cross-mount symlinks (absolute/relative, directories, pwd), `stat/-L`, `find -type l`, `readlink -f`, `realpath`, `cp -P`, tar symlinks; `lntest` (15 userspace symlink checks); `proctest` (46 checks: fork/wait, execve with argv[0]/env, popen/system/posix_spawn, signal handlers/masks/alarm/pause/kill/SIGCHLD, exec handler reset, FD_CLOEXEC, shared anonymous and file mmap incl. cross-process visibility and write-back)

Round 7: QEMU session added:
- session 15: `thrtest` (31 pthread checks: create/join, mutex, cond, rwlock, barrier, semaphores, keys, cancel, pthread_kill, deadlock), `sigtest` (36 checks: siginfo, SA_RESTART, sigaltstack, SEGV handler, sigqueue, sigwait, itimer, nanosleep, setjmp), shell fixes (`$?`, `| read`, `usb selftest`)
- every one of the 152 shell commands was run in QEMU by hand (see regression sessions 1-15 for the automated part)

Round 8: host tests `crypto_host_test` (86 vectors from python `cryptography`), `x509_host_test` (85 checks, generated PKI), `tls_host_test`; `tests/qemu_net_tests.py` (needs root, /dev/net/tun, python `cryptography`, libssh; run by qemu_regression.py) attaches the guest to a TAP bridge and talks to real services:
- tls: unknown CA, `-k`, `--cacert`, `certs add`, RSA-PSS and ECDSA servers, self-signed, wrong root, expired leaf, curl
- ssh: exec/exit status/stderr, three host-key types, wrong password, known_hosts, StrictHostKeyChecking, `-R`, interactive shell, scp up/down/-r/700 KB/missing file
- httpd: python http.client (keep-alive, HEAD, Range, listing, redirects, 400/404/405, traversal, 700 KB file); ftpd: python ftplib (per-user permissions, PASV and active mode, anonymous, `-d` jail, 300 KB transfer)
- pkg: remote add/list/remove, update, install with dependency, upgrade from a second remote, sha256 mismatch rejected, missing index, HTTPS refused without CA / accepted after `certs add` / `-k`, `mkindex`


Round 9: `fs_crash_test` (6185 simulated power-loss points on write-through and volatile-cache disks, plus corruption repair), `sshkey_host_test`, Ed25519 signing vectors in `crypto_host_test`; `qemu_net_tests.py` pkg session extended (signed index, untrusted key, rollback, tampered package, detached signatures, policy) and ssh session extended (ssh-keygen, public-key login without password, fallback to password, `-i`, key permission check); regression session 16 (`rng`, seed file persisting across boots, `fsck: clean` after create/rename/rm -r, `ssh-keygen`).

Round 11: host test `fs9p_host_test` (9p mirror layer against an in-memory 9P server; run by build.sh, an ASan/UBSan run was done by hand); `tests/qemu_devices.py` (also run from `qemu_regression.py`; sessions skip when QEMU lacks the device):
- usb: xHCI with a 2-tier hub tree + keyboard + mouse + tablet (QMP `input-send-event` for absolute/relative/wheel), hot-plug/unplug on hub and root ports, hub removal, key layer (Shift, Caps Lock, keypad, history, key repeat), no transfer errors
- gpu: virtio-gpu scanout checked with `screendump` (1024x768, text pixels present), flush counter, no-display fallback
- sound: virtio-sound with the `wav` audio backend: beep, WAV files (44.1/22.05/48 kHz, 8-bit/odd-rate/4-channel/garbage/empty/missing rejected), the captured host WAV has the right duration and is not silent
- 9p: virtfs share: read, write, mkdir, rename, symlink, chmod, 1.2 MiB round trip byte-exact, `rm -r`, host-side changes visible in the guest, read-only mount, bad tag / bad mount point, host verification of everything the guest wrote


Round 12 (v1.15.0, native GUI and display modes, see [../docs/GUI.md](../docs/GUI.md)):
- host `gui_host_test` (68068 checks, ASan + UBSan when the compiler has the runtime, e.g. `CXX=g++`; with the default `clang++` that lacks it build.sh builds without sanitizers and the result is the same; run by build.sh): integer maths against libm, rectangle/colour/scale helpers (720x1080 -> 512x768), renderer coverage and **clipping of every primitive against guard bands** (6000 random draws), blur, UTF-8, text wrap and ellipsis, all fonts/icons/images, **damaged asset blobs** (checksum, table-corruption fuzz: 853 rejected, 347 accepted and drawn safely, no leak), tweens (32-bit clock wrap), scroller, text field, date/clock/battery text, lifecycle (start/stop/restart, no display, no assets), 12 frame buffer sizes with letterbox and pointer round trips, compositor dirty rectangles and present counts, gestures (unlock, icons, home, control centre, letterbox touches, hostile pointer values), every app (Terminal available/unavailable, Clock lap/alarm caps, random input in Phone/Messages/Settings), three random-input fuzz runs, allocation-failure injection (gui_start at every failing point, runtime failures), live-heap bound (7.7 MB) and zero leaks
- host `input_host_test` (5267 checks, ASan + UBSan, same rule): single input dispatcher - shell queue vs GUI sink, USB/virtio ordering, hotkeys, wheel, queue overflow, batching, re-entrancy, fuzz; `console_host_test` extended with detach/attach/resize/headless
- `tests/qemu_gui.py` (92 checks; chained into `qemu_regression.py`, skip with `RIOOS_SKIP_GUITESTS=1`; screenshots checked by pixel assertions and written as PNG to `$GUI_SHOTS`): boot into the GUI from fw_cfg on virtio-gpu, lock/unlock, home, every app (Phone keypad, Messages, Clock tabs with stopwatch/timer/alarm, Settings pages, placeholder, Terminal), Terminal app against the real shell (echo, history, scrollback, serial still works), mode switching by hotkey and by `display`/`startgui`/`stopgui`, repeated switching, ramfb fallback, no-display boot (GUI refused with a reason, serial shell works), unknown fw_cfg value, USB keyboard + tablet in GUI mode
- full `qemu_regression.py` of 1.15.0: 787 checks, 0 failed (device tests 49, GUI tests 92, network tests 138; the 9p sessions are skipped because the QEMU used has no virtfs)

Round 13 (v1.15.1, idle with wfi, see [../docs/ARCHITECTURE.md](../docs/ARCHITECTURE.md), *Idle*):
- `tests/qemu_idle.py` (55 checks; chained into `qemu_regression.py`, skip with `RIOOS_SKIP_IDLETESTS=1`): host CPU time of the QEMU process from `/proc/<pid>/stat` in `serial`, `terminal` and `gui` mode and while `sleep` runs, a foreground program waits for a key (`nano`) or a password prompt is open: 1.0-1.7 % of a host core (5 % with the program polling for keys; the same kernel before 1.15.1: ~100 %); command round trip and paste speed unchanged (a 150-character paste takes 0.1 s, as before); `sleep 2` takes 2.1 s; three background `spin` tasks all progress and finish while the shell is idle-sleeping, and the shell answers within 50 ms while one spins; `irq stagec 1` (1 Hz tick) and `irq off` (no tick) leave the shell responsive and `irq on` goes back to ~1 % idle, `irq selftest` passes; GUI polled at ~98 frames/s, running stopwatch 3 % of a core; `-smp 2` idle 1.7 %.
- host tests unchanged (`build.sh`: gui_host_test 68068/0, input_host_test 5267/0, console_host_test PASS; `thread_idle_wait`, `interrupt_idle_hold` and the poll throttle live in kernel-only files that no host test compiles, they are covered by the QEMU sessions).
- full `qemu_regression.py` of 1.15.1: sessions 1-16 508 checks plus device tests 49, GUI tests 92 and network tests 138 = 787, 0 failed, plus the 55 idle checks (run as separate commands, 0 failed).
- Not covered: real hardware (wfi behaviour on a physical board), QEMU with KVM/HVF acceleration (only TCG was used), idle behaviour with a USB keyboard being typed continuously.

Round 14 (v1.16.0, on-screen keyboard and Files app, see [../docs/GUI.md](../docs/GUI.md)):
- `linux/build.sh`: kernel and tools compile with `-Wall -Wextra -Werror`, `build success`.
- host tests (g++ with AddressSanitizer + UBSan, `tests/gui_host_test.cpp`): **68614 checks, 0 failed** (was 68068). New groups: `test_osk` (layouts and pages, Shift and caps lock, Ctrl, key repeat, hide handle,
  adjustPan, the Settings switch, touch ownership, Terminal / Settings / Messages / Phone / Clock fields) and `test_files` on a fake file tree (listing and sorting, hidden switch, links, viewer text / hex /
  truncation, row sheet, info, rename incl. refused names, new folder / file, delete of file / link / folder with content, error mapping, scrolling, physical keys, no leaks with the app closed). `input_host_test` 5267/0, `console_host_test` PASS.
- `tests/qemu_gui.py` on the real kernel: sessions `osk` **15/15** and `files` **29/29**; the whole script **136 checks, 0 failed** (was 92); screenshots checked by pixel assertions and by eye.
- full `qemu_regression.py` of 1.16.0 (`QEMU_BIOS` pointing at the locally built QEMU): sessions 1-16 508 checks + device tests 49 + GUI tests 136 + idle tests 55 + network tests 138 =
  **886 checks, 0 failed** (1.15.1: 787 + 55 = 842, so +44 = the 15 + 29 new GUI checks).
- Not covered: real hardware and touch screens (the GUI was tested with the virtio tablet pointer), non-US key layouts, Files on a second mounted file system, files above 1 MiB in the GUI (refused by design, covered by the host test only), QEMU with KVM/HVF acceleration.

Round 15 (v1.17.0, sound, working Settings, responsive GUI, render caches, see [../docs/GUI.md](../docs/GUI.md)):
- `linux/build.sh`: kernel and tools compile with `-Wall -Wextra -Werror`, `build success`.
- host tests (g++ with AddressSanitizer + UBSan, `tests/gui_host_test.cpp`): **75620 checks, 0 failed** (was 68614). New groups in `tests/gui_host_v117.inc`: settings file format and fuzz, time zone table, persistence (debounce, one write per slider drag,
  unchanged content not rewritten, restart reads everything back), light theme and dimming pixel by pixel, wallpapers and previews in both themes, synthesised sound (frequency, envelope, volume, priority, device vanishing),
  alarm service (minute detection, catch-up, snooze, clock jumps, no sound card, ring screen), timer ring, Phone ring-back tone, every Settings page, render caches (the whole screen identical with and without sprites; a one-pixel
  placement error in either sprite kind makes it fail), no leaks. `input_host_test` and `console_host_test` pass.
- `tests/qemu_gui_v117.py` on the real kernel: sessions `pump` (GUI frame gaps during `sleep 3`, `ping`, `seq 1 20000`, `find /` stay around 20 ms, limit 400 ms; shell stack peak below 60 %), `ctrlc` (serial, virtio keyboard, GUI Terminal),
  `persist` (15 checks: dark mode, brightness, wallpaper and time zone survive a reboot with the same disk image, the file is `/home/user/.config/rioos/gui.conf`), `sound` (19 checks: virtio-sound `wav` capture, burst pattern and frequencies of the alarm / timer /
  ring-back tone, volume as amplitude, stop on Berhenti, ring on the lock screen): **50 checks, 0 failed**.
- full `qemu_regression.py` of 1.17.0 (`QEMU_BIOS` pointing at the locally built QEMU): sessions 1-16 508 checks + device tests 49 + GUI tests 136 + v1.17 tests 50 + idle tests 55 + network tests 138 =
  **936 checks, 0 failed** (1.16.0: 886, so +50 = the new QEMU checks), run in 1 h 49 min.
- Measured (not pass / fail), 1.16.0 against 1.17.0 on the same machine: boot to prompt ~0.4 s, idle 1.3-1.8 % of a host core, `echo` round trip 4-5 ms, `seq 1 20000` 0.2-0.3 s - unchanged. GUI frame cost: home screen page swipe 3018 -> 1040 us per frame (host `-O2`,
  `tests/gui_bench.sh`), "home" gesture 1631 -> 592 us; QEMU host CPU per GUI frame while the pointer drags on the home screen 1.70 -> 1.17 ms (`tests/qemu_perf.py`, median of 3 boots).
- Not covered: real hardware and a real sound card (only QEMU's `wav` capture and the null device were used; a host audio driver such as `pa` was not exercised), several user accounts writing their own `gui.conf`, alarms across a real midnight / DST change (the clock-jump logic is covered by the host tests), QEMU with KVM/HVF acceleration.

Round 16 (v1.18.0, touch screen for Termux:X11 and other touch windows, see [../docs/GUI.md](../docs/GUI.md), *Touch screen*):
- `linux/build.sh`: kernel and tools compile with `-Wall -Wextra -Werror`, `build success`.
- host tests (g++ with AddressSanitizer + UBSan): new `tests/touch_host_test.cpp` (the state machine of `include/touch_mt.h`, frames shaped like QEMU's GTK window sends them: tap, drag, re-tap, two fingers, the first finger lifted first, ten slots, out-of-range slots / values / garbage, fuzz): **4800238 checks, 0 failed**;
  `gui_host_test` 75620 (unchanged), `input_host_test` 5267, `console_host_test` pass.
- `tests/qemu_gui_touch.py` on the real kernel (fingers fed through QMP exactly like QEMU's GTK window: every active slot re-sent in each frame, `BTN_TOUCH` never released): sessions `detect` (boot message; without the device nothing changes and the mouse works; device before the tablet),
  `finger` (swipe-to-unlock, tap opens an app, the second finger's swipe and tap are ignored, the first finger released while a second is down still taps, no stuck press: hovering after a tap does not unlock, a finger drag on the brightness slider dims and brightens the screen,
  240 random events over ten fingers and a clean tap afterwards), `mixed` (mouse unlock / click / drag and finger tap / swipe alternate, the Terminal wheel scrolls up and down, three rounds of alternating clicks and taps leave the home screen intact; **device after the tablet and before it**): **41 checks, 0 failed**.
- the existing GUI suites with the touch device present: `qemu_gui.py` with the mouse and the device before the tablet (`RIOOS_TEST_TOUCH=first`): 136 checks, 0 failed; the whole `qemu_gui.py` by finger alone (`RIOOS_TEST_TOUCH=only`, every tap and drag of the suite is a finger, including the on-screen keyboard typing and the Files app): 136, 0 failed;
  `qemu_gui_v117.py` by finger alone, device after and before the tablet (`only`, `first-only`): 50 checks, 0 failed each time.
- bugs found by these tests and fixed: the virtio-input event queue had 8 buffers, so QEMU dropped every frame with more events (a second finger's frames, and with them the first finger's release) - now 64; `BTN_GEAR_UP` / `BTN_GEAR_DOWN` had their codes swapped (the wheel scrolled the wrong way when QEMU delivered it through
  the touch device); mouse buttons and the wheel QEMU routes to the touch device are handed to the mouse.
- full `qemu_regression.py` of 1.18.0 (`QEMU_BIOS` pointing at the locally built QEMU): sessions 1-16 508 checks + device tests 49 + GUI tests 136 + v1.17 tests 50 + **v1.18 touch tests 41** + idle tests 55 + network tests 138 = **977 checks, 0 failed** (1.17.0: 936, so +41), run in about 2 h.
- Not covered: **a real phone and Termux:X11 itself** (the event frames that QEMU's GTK window produces were replayed through QMP; whether Termux:X11 in *Direct touch* mode delivers XInput2 touch events to GTK was not tested here), the SDL window (it sends mouse events, no device needed), a real touch panel (Raspberry Pi DSI / USB HID: no driver yet),
  two-finger gestures (only the first finger counts), the PowerShell scripts (`windows/*.ps1`, the device lines are checked by reading only), QEMU older than 8.1 (no `virtio-multitouch-device`: the scripts print a note and the mouse still works).


Round 17 (v1.18.1, fix of the touch freeze in Termux:X11, `RIOOS_TOUCH_MODE`, rectangle flush, display options; see [../docs/BUILD_AND_RUN.md](../docs/BUILD_AND_RUN.md), *Touch screen*, and [../docs/GUI.md](../docs/GUI.md)):
- **What went wrong in 1.18.0 and why Round 16 did not see it:** a user on a phone (Termux:X11, *Direct touch*) reported that the first touches worked and then every touch died, with `qemu: warning: Unexpected touch slot number: 89 >= 10` ... `101 >= 10` in the terminal and a very laggy window.
  QEMU's GTK window (`ui/gtk.c`) uses the X11 touch id as the multi-touch slot number and `console_handle_touch_event` accepts the slots 0-9 only; X11 hands out ever growing ids. The QMP replay of Round 16 used the slot numbers 0-9 directly, so it could not show it, and each rejection is a line
  on the terminal, which can stall QEMU itself on a slow terminal. Fix: `RIOOS_TOUCH_MODE=auto` is `pointer` on X11 (`GDK_CORE_DEVICE_EVENTS=1`, no touch device), QEMU's stderr goes through a filter in the scripts, `native` stays for Wayland.
- `linux/build.sh`: `-Wall -Wextra -Werror`, `build success`; it now also runs `tests/run_scripts_test.sh`.
- `tests/run_scripts_test.sh` (new; the six `run-gui.sh` / `run-terminal.sh` launchers of `termux/`, `linux/`, `macos/` against a fake QEMU): touch mode on X11 / Wayland / SDL / Cocoa, `native`, `off`, `RIOOS_TOUCH=0`, a bad mode is refused and QEMU is not started, `RIOOS_ZOOM`, `RIOOS_GL`, a 300-line and a 20000-line warning flood
  becomes one note while other stderr lines and stdout pass unchanged, QEMU's exit status is kept, the Termux hint appears in the Termux scripts only: **208 checks, 0 failed** (the same test against the 1.18.0 scripts fails 98 checks, so it does test the change).
- host tests (g++ with AddressSanitizer + UBSan): `gui_host_test` with the rectangle flush (a small invalidation presents exactly that rectangle - columns and rows -, two rectangles one bounding box, a full present is the whole frame buffer, scaled frame buffers stay inside the viewport box, `plat_present` always inside the frame buffer):
  0 failed; `touch_host_test` 4800238, `input_host_test`, `console_host_test` unchanged.
- `tests/qemu_gui_flush.py` on the real kernel (new): `fidelity` - after the lock screen, unlock, Settings, wheel scrolling, Settings > Layar, the brightness slider (the whole picture dims), the Clock app, the control centre, the Terminal app with output and a burst of swipes, the picture QEMU shows (`screendump` of the virtio-gpu scanout,
  guest stopped with `stop`) equals the guest frame buffer read from guest memory with `pmemsave` pixel for pixel outside the 80-row status bar (the clock): 0 differing pixels in every one of 15 comparisons, with virtio-gpu and again with ramfb; `economy` - idle sends nothing, app open / close animations and page swipes send on average
  about 30 Kpixels per flush (1.18.0: full-width rows, up to 786 Kpixels), never more than the 393 Kpixels of the viewport per flush: **40 checks, 0 failed** (an earlier workload of the economy session was not deterministic - the Settings list fits the screen and cannot scroll - and was replaced by open / close animations; 5 runs in a row pass).
- `tests/qemu_perf.py` (headless, no display backend): 0.27 ms of host CPU per GUI frame in the dark Settings scroll and 0.23 ms in the light one, 98 fps - **unchanged by the flush change** (the saving is in the display window: fewer pixels to copy, scale and paint, which a headless QEMU does not do; it could not be measured here).
- the existing suites unchanged: `qemu_gui.py` 136, `qemu_gui_v117.py` 50, `qemu_gui_touch.py` 41, `qemu_idle.py` 55, `qemu_devices.py` 49 (the 9p part is skipped: this QEMU has no virtfs), `qemu_net_tests.py` 138 (real TAP, TLS, ssh, ftp, pkg), sessions 1-16 508 - all 0 failed.
- full `qemu_regression.py` of 1.18.1 (`QEMU_BIOS` pointing at the locally built QEMU), run in parts because the background run was stopped by a pause of the machine after the touch tests: sessions 1-16 508 + device 49 + GUI 136 + v1.17 50 + v1.18 touch 41 + **v1.18.1 flush 40 + launcher scripts 208** + idle 55 + network 138 = **1225 checks, 0 failed** (1.18.0: 977, so +248).
- Not covered: **a real phone and Termux:X11 itself** (it was not reproduced here either: no GTK / X server with touch is available in this environment; the cause is established from QEMU's source and the user's log, the fix from GTK's `GDK_CORE_DEVICE_EVENTS` and the launch scripts' behaviour against a fake QEMU). Whether Termux:X11 in *Direct touch* mode turns the first finger into a pointer for GTK
  without touch events depends on Termux:X11 (*Simulated touchscreen* needs none of that and is the documented safe choice); `RIOOS_GL=1` and `RIOOS_ZOOM=off` could not be run (the local QEMU has neither GTK nor OpenGL; only the arguments are tested); the lag on a phone could not be measured; the PowerShell scripts (`windows/*.ps1`) were changed by reading only (no PowerShell here);
  the text console (boot messages) still flushes whole rows.

Round 18 (v1.19.0, **Doom**: a portrait Doom app in the GUI with touch controls, the doomgeneric engine and the free Freedoom data inside the kernel, RAM 256 MiB; see [../docs/GUI.md](../docs/GUI.md), *Doom app*, [../docs/ARCHITECTURE.md](../docs/ARCHITECTURE.md), *Doom*, and [../games/doom/NOTICE.md](../games/doom/NOTICE.md)):
- **The request:** "add the game Doom, and go landscape or portrait when entering Doom, whichever, keep it simple". Decision: **portrait** (the GUI viewport is 512x768): a 512x384 picture at the top, touch controls below.
- `linux/build.sh`: kernel and port C `-Wall -Wextra -Werror`, the engine `-O2 -w` (third-party), `build success`, GUI / input / touch / Doom-libc host tests run inside the build.
- **`tests/doom_libc_host_test.c` (new): 442195 checks, 0 failed** (also clean under valgrind; the sanitizer runtimes are not available in this environment, `build.sh` builds with them when they exist): the library's heap (60000 random malloc / calloc / realloc / free with content checks, the block chain, everything coalesces again), printf against the host (fixed and 20000 random integer formats, truncation,
  return values), sscanf, strings / ctype / strtol / atoi / rand / qsort / bsearch. **It found one real bug:** `printf("%#x", 0)` printed `0x0` (C: `0`) - fixed in `rlibc_fmt.c`. Known and left: a `%f` conversion prints `?` (the engine has no floating point).
- host tests: `gui_host_test` **75909 checks, 0 failed** (the Doom app against a fake engine: `tests/gui_host_v119.inc`; built without sanitizers here), `input_host_test` 5267, `touch_host_test` 4800238, `console_host_test` PASS - all 0 failed.
- **`tests/qemu_gui.py` session `doom` (new, 45 checks, the real engine in QEMU)** and **session `doomwad` (new, 10 checks)**: the icon opens the app, the loading screen, the engine starts on the built-in Freedoom, drawing frames (about 34 frames per second measured under QEMU TCG here; the engine itself is capped at 35 tics), real picture (many colours), controls drawn, letterbox black, the engine fits the shell stack, menu, new game, F2 save (a `.dsg` file in
  `~/games/doom`), the stick walks, TEMBAK fires (ammo counter changes), AUTO keeps firing, MENU / OK / stick in the menu, X closes (game stays, does not run while closed) and reopening continues, F10 Y quit -> end screen -> **Main lagi** -> second run, F3 loads the first run's save, leaving GUI mode stops the engine and returns its heap, Doom starts again after a GUI restart, no CPU exception; `doomwad`: a file in
  `~/games/doom` wins over the built-in WAD (a broken `doom1.wad` -> error screen with the engine's message), `doom2.wad` before `doom1.wad`, a file shorter than a WAD header is skipped, Freedoom runs again after the files are removed. **`qemu_gui.py` is now 191 checks (1.18.1: 136).**
- **Real bugs the QEMU tests found while the feature was built (all fixed):** "Not enough memory to start Doom" - the kernel image grew to ~73 MB, so **RAM is 256 MiB** now (`RIOOS_RAM_SIZE`, all run scripts, `-m 256M` in every QEMU test); the savegame could not be written because the GUI runs as the logged-in user who cannot create folders in `/` - the game folder is `~/games/doom` and is created on demand;
  the engine could start while the window was closing (a guard in the app's tick); the fake engine's end-of-game counter in the host test; timing and region assumptions in the new tests.
- the existing QEMU suites after the 256 MiB / new icon change: all green (see the totals below); `qemu_gui.py` sessions `gui apps terminal modes fallback usb osk files` unchanged and passing.
- full `qemu_regression.py` of 1.19.0 (`QEMU_BIOS` pointing at the locally built QEMU): sessions 1-16 508 + device 49 + GUI **191** (+55: `doom` 45, `doomwad` 10) + v1.17 50 + v1.18 touch 41 + v1.18.1 flush 40 + launcher scripts 208 + idle 55 + network 138 = **1280 checks, 0 failed** (1.18.1: 1225, so +55). The first run of this regression was cut off by a pause of the machine during session 15 (sessions 1-15 had passed, 0 failed) and was started again from the beginning on the same kernel; the figures are from the complete second run.
- Not covered: **a real phone / Termux:X11 / Raspberry Pi** (everything above is QEMU TCG, touch fed through QMP and the host GUI test); **sound and music** (not implemented); **Doom's own settings are not saved** (the engine's config code is compiled out upstream; savegames are); **only Freedoom Phase 1 was run** - a user WAD was tested only with broken and tiny files (no small valid IWAD was available, and `doom.wad` / `doom2.wad` do not fit the 16 MB disk with ~9 MB free);
  one finger only (the GUI takes the first finger), so walking and firing together needs the AUTO chip; starting the engine blocks the GUI for ~1-2 s; long play sessions (hours) and every Freedoom map were not played through; the 256 MiB requirement means older run commands with `-m 128M` are not supported.

Round 19 (v1.20.0, **Browser**: a minimal web browser app in the GUI - http / https (TLS 1.3, certificates checked), links, history, redirects, `file:///`, text layout without CSS / JavaScript / images; see [../docs/GUI.md](../docs/GUI.md), *Browser app*, and [../docs/ARCHITECTURE.md](../docs/ARCHITECTURE.md), *Browser*):
- **The request:** "how about making a browser, named Browser, minimal first". Decision: an own small engine (URL, HTTP/1.1 client, HTML reader + layout) and an app; the page load is a **deferred job** that the shell runs at its idle point (a blocking network call must not nest inside a GUI frame).
- `linux/build.sh`: kernel, GUI and the web engine `-Wall -Wextra -Werror` (engine also `-pedantic`), `build success`; `web_host_test`, `gui_host_test` and the older host tests run inside the build.
- **`tests/web_host_test.cpp` (new): 24203 checks, 0 failed under ASan + UBSan** (g++ here; `build.sh` falls back to no sanitizers when clang's runtime is missing): URL parse / resolve / normalise, character folding, the HTTP parser fed whole, byte by byte and in random slices (chunked with extensions and trailers, close-delimited, bad framing), `fetch()` over a fake transport (redirects and loops, errors, cancel,
  body cap), the HTML layout (**one go and 1 ms time slices must give identical lines**, invariants after every case), fuzzing (3000 random documents, every prefix, mutations, deep nesting), size limits (130 000 `<br>`, 300 000 runs, 9 000 links) and a failing-allocation sweep. A deliberately injected bug (`st == 301` -> `3010`) was detected, so the suite is not vacuous.
  **It found real bugs while the engine was written (fixed):** a text run left unterminated when the 4 MiB pool was full (strlen past the end: pool writes now reserve first, then write); the marker position of an implicit list item.
- **`tests/gui_host_v120.inc` (new, part of `gui_host_test`): the Browser app against a fake web** (icons and layout, loading and the status chip, address field and search, back / forward / reload / stop, links, fragments, redirects, meta refresh, errors, `file:///`, scrolling, big pages in time slices, failing allocations): `gui_host_test` **76355 checks, 0 failed under ASan + UBSan** (1.19.0: 75909); the icon indexes of the older tests moved (the grid has 8 icons, the dock starts at 8).
  Other host tests unchanged: `input_host_test`, `touch_host_test`, `console_host_test`, `doom_libc_host_test` all pass inside `build.sh`.
- **`tests/qemu_browser.py` (new, 105 checks, the real kernel on a TAP network)**, sessions `nonet` (no network card: `about:` pages, `file:///` folders and files, the error page asking for `dhcp`, back / home buttons), `main` (a local Python HTTP server) and `tls` (`tests/tls_multi_server.py`): tapping links by position (`display browser find`), history, fragments, redirect and redirect loop, chunked and close-delimited bodies,
  404 with and without a body, text/plain, binary content, meta refresh, a 500 KB page and a 3 MiB page cut at 2 MiB, **stop** by Esc and by the toolbar button (the guest closes the connection within seconds, the old page stays), **closing the app during a load** (the shell answers at once, the connection is closed, the app opens again), **a busy shell** (nothing is requested during `sleep`, the page loads right after), type-ahead,
  refused connection, DNS failure, search words, an address without a scheme, request headers (Host, User-Agent, `Accept-Encoding: identity`, `Connection: close`), pixel checks (link colour, the Browser tile), HTTPS refused without the CA, loads after `certs add`, a relative link keeps scheme and port, self-signed and expired certificates refused, TLS to a plain HTTP port gives an error page; no kernel fault on the serial console.
- **Full `tests/qemu_regression.py`: 1385 checks, 0 failed** (core, devices 49, GUI 191, v1.17 50, touch 41, flush 40, launcher scripts 208, idle 55, net 138, **Browser 105**), with the version string `Mykernel 1.20.0`. Run it with the locally built QEMU as the argument.
- **Real bugs the QEMU tests found (all fixed):** (1) **`uart_getc()` hung the shell's idle loop** after a key was typed while a command or a deferred job ran: the job-key poller queued the key, `uart_has_data()` stayed true, but `uart_getc()` read only the hardware FIFO and waited for the next real key, so the shell never came back to its idle point (deferred jobs did not start; type-ahead was lost). `uart_getc()` takes the queued keys first now (a pre-existing bug since the job-key poller; found because a page load never started after typing during `sleep`);
  (2) test assumptions (a network that is already up at boot, history indexes counted from `about:home`, the shell being blocked during a job so the state can only be read after it).
- Added for diagnosing: `display browser`, `display browser text [n]`, `display browser find TEXT`, and a `Deferred:` line in `display status`.
- Not covered: **real internet sites** (the build machine has no open network: only local HTTP / HTTPS servers were used, so a server that behaves differently - TLS 1.2 only, gzip only, very slow, unusual redirects - was not seen), **a phone screen / Termux:X11**, HTTP/2, IPv6, very large pages beyond the 2 MiB cap, fonts for scripts other than Latin.

Round 20 (v1.21.0, **rioos.iso**: kernel + disk image in one UEFI-bootable CD image, booted by QEMU with firmware and nothing else; a RAM-disk root backend; CI that builds, boots and publishes the image; see [../docs/BUILD_AND_RUN.md](../docs/BUILD_AND_RUN.md), *Boot from rioos.iso*, and [../docs/ARCHITECTURE.md](../docs/ARCHITECTURE.md), *UEFI boot and the RAM-disk root*):
- **The request:** edit `ci.yml` so that the build's `kernel.elf` and `disk.img` are combined in `rioos.iso`, QEMU boots with `rioos.iso` only, and `rioos.iso` is in the release. QEMU `virt` on AArch64 boots an ISO only through UEFI firmware, and the kernel is an ELF linked at a fixed address, so this needed a loader and a RAM-disk root as well as the workflow: `boot/uefi/loader.c` (own PE/COFF UEFI application, clang + lld-link, no EDK II headers), `tools/mkiso.py` (ISO 9660 + El Torito + FAT16 written in Python: the build machine has no xorriso / mtools, and the image is reproducible), `linux/build-iso.sh`, `linux/run-iso.sh`, `include/bootinfo.h`, `kernel/bootinfo.cpp`, `boot/boot.S` (hand-off in `x1` / `x2`), `memory/memory.cpp` (heap behind the reserved range), `drivers/storage.cpp` (backend `BK_RAM`, an attached MyFS disk wins), `.github/workflows/ci.yml`.
- `linux/build.sh`: `build success` with the new module (`-Wall -Wextra -Werror`); the loader is built with `-Wall -Wextra -Werror` too; all host tests inside the build unchanged and passing.
- **`tests/qemu_iso.py` (new, 37 checks):** `image` (the ISO read back by an independent parser: volume descriptor and size, El Torito record, catalog checksum and UEFI platform, bootable entry, the FAT16 volume, `BOOTAA64.EFI` is a PE image, **`KERNEL.ELF` and `DISK.IMG` byte-identical (sha256) to `build/kernel.elf` and `storage/disk.img`**, two builds give the same bytes, a disk image that is not a multiple of 512 is refused), `main` (EDK II -> loader -> kernel -> shell with **nothing but the ISO attached**; `Storage: root disk is the RAM disk loaded from rioos.iso`, `mount` says live, write + read a file, the applications from the image are present, a user program runs, virtio-gpu GUI running with a non-blank screen, `poweroff` ends QEMU), `smp` (4 CPUs released over PSCI after a firmware boot), `persist` (an attached MyFS disk becomes "/" and receives the writes), `blank` (a blank attached disk is ignored), `bad` (a fake `KERNEL.ELF` is refused by the loader, the kernel does not start). `tests/iso_smoke.py` is the CI gate (loader -> kernel -> RAM-disk root -> prompt).
- **Full `tests/qemu_regression.py`: 1422 checks** (the 1385 of 1.20.0 + ISO 37), the `-kernel` path unchanged. Two checks failed in the full run and both were looked at: (1) `fastfetch` still expected the version string `Mykernel 1.20.0` - the test now expects 1.21.0 (checked by a `-kernel` boot: `Mykernel 1.21.0`); (2) `idle lock screen (6 s): little is sent` measured 946 Kpixels against a limit of 800 once during the 50-minute full run - the same session run alone gives **`tests/qemu_gui_flush.py`: 40 checks, 0 failed** (a timing-sensitive check; the GUI code did not change).
- **Findings while building it (all fixed):** EDK II refuses `AllocatePages(AllocateAddress)` over a range that spans several memory-map entries and already owns pages inside the kernel window (its own pool at `0x44000000`), so the loader stages the files in free memory and copies them in place after `ExitBootServices`; EDK II on QEMU `virt` publishes no DTB table when it prefers ACPI (the loader falls back to the tree QEMU leaves at `0x40000000`, then to nothing: the kernel scans the virtio-mmio window); the kernel did not start at EL1 - this is **not** new: with `-kernel` and without `virtualization=on` it stops in `smp_boot_secondaries` too (PSCI over `smc`), so the ISO needs `virtualization=on` like all run scripts.
- Not covered: **real hardware** and **any other firmware than EDK II** (QEMU TCG does not model caches: the clean / invalidate and the MMU switch-off before the jump are untested where they matter), **a run of the GitHub Actions workflow itself** (the build machine cannot reach GitHub: the YAML was parsed, the release step was run against a fake `gh` and the smoke test against the local QEMU; the package versions of `ubuntu-latest` and the repository's *Workflow permissions* setting are not known here), booting the image from a USB stick (no hybrid GPT), a persistent ISO session, memory sizes other than 256 MiB.

Round 20b (v1.21.1, the first real GitHub Actions run of the new `ci.yml`): the job stopped in `build.sh` step 5c with `games/doom/engine/m_config.c: error: 'M_GetFloatVariable' requires 'float' type support, but ABI 'aapcs' does not support it` - the runner's clang is newer than the clang 18 used here and rejects a **function definition with `float` in its signature** under `-mgeneral-regs-only` (the kernel uses no floating point; `build.sh` already probes soft-float flag sets for the user libc for the same reason). The function was unused (no callers, always returned 0) and was removed from `m_config.c` / `m_config.h`; no other function with a `float` / `double` signature exists in the engine, the Doom port or the kernel sources (grep). The loader build no longer uses `-Werror` unless `LOADER_WERROR=1` (a new warning of a newer compiler must not block a release).
- Re-run here (clang 18.1.3): full `linux/build.sh` `build success`; `qemu_gui.py modes doom doomwad` (83 checks, 0 failed); `qemu_iso.py` 37 checks, 0 failed; `iso_smoke.py` OK; `qemu_browser.py nonet` 10 checks, 0 failed. The remaining sessions of the regression are unaffected by the change (an unused function and the version string); the full 1422-check regression was run on 1.21.0.
- Not covered: **the newer clang itself** - it is not installed here, so the fix was derived from the error text and a source search, not reproduced; steps 6-8 of `build.sh` and the ISO steps have not run on the runner yet (the first run stopped at step 5c).


Round 20c (v1.21.2, report: "KERNEL.ELF inside rioos.iso is data, not ELF - first ~3 MB zero, loader says `KERNEL.ELF is not a little-endian AArch64 ELF64`"): the loader message is exactly what the ELF check does with a file that does not start with `7f 45 4c 46`. Here `build/kernel.elf` was valid and the ISO copy sha256-identical (also after `build.sh --clean`), so the damaged file could not be reproduced; the zero-filled head matches a **link that did not finish** (lld sizes and maps the output file first, so a killed linker, a full disk or a phantom-process kill on Android leaves a file of full size with zeros where nothing was written yet). `mkiso.py` copied whatever was in `build/kernel.elf`. Changes: (1) `mkiso.py` checks the kernel before it is packed - ELF magic, class, endianness, machine 183, program headers and every PT_LOAD inside the file, entry point inside a segment, code segment not all zero, section header table and `.shstrtab` present (written last by the linker) - and stops with `rebuild with: bash linux/build.sh --clean`; (2) each input is read twice and compared (a file that is still being written is refused), and what was checked is what is stored; (3) the finished image is read back (ISO -> El Torito -> FAT16) and every file compared with its input, then the written file is re-read and hashed; the output name appears only after that; (4) `build-iso.sh` stops early when `kernel.elf` does not start with `7f454c46`; (5) the loader prints the first 8 bytes it found and a rebuild hint.
- Re-run here: `build.sh --clean` (3m15s) `build success`; `file build/kernel.elf` = ELF 64-bit LSB executable, ARM aarch64; first 4 bytes `7f 45 4c 46`; KERNEL.ELF extracted from `build/rioos.iso` with the independent reader of `qemu_iso.py` = same size (32790904), header and sha256 as `build/kernel.elf`; `qemu_iso.py` 43 checks (new: zero head, truncated, zero tail refused) and `iso_smoke.py` see the results below.
- Not covered: Termux / Android, the reporter's real files, other linkers or clang versions; the cause on the reporter's machine is a hypothesis (incomplete link), not proven.
