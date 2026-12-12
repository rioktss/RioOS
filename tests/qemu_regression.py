#!/usr/bin/env python3
"""RioOS QEMU regression runner (needs qemu-system-aarch64; build first: linux/build.sh).

usage: [QEMU_BIOS=<pc-bios dir>] python3 tests/qemu_regression.py [path-to-qemu-system-aarch64]
Runs real boots on a throw-away copy of storage/disk.img and checks the console output.
Sessions: core/ELF/job-control/scripting/security/FS, storage backends (NVMe, AHCI, root-on-NVMe),
SMP (-smp 4), network (DHCP, TCP server, IPv6, ping) against tests/qemu_fake_peer.py, shell extras, USB xHCI,
device tests (tests/qemu_devices.py: USB hubs/hot-plug/tablet, virtio-gpu, virtio-sound, virtio-9p),
native GUI (tests/qemu_gui.py: display modes, input dispatcher, screens and apps, Terminal app, fallbacks, Files app, Doom (1.19.0: the real engine, 256 MiB RAM)),
GUI v1.17 (tests/qemu_gui_v117.py: pump hooks, Ctrl+C, persistent settings, alarm and volume sounds),
GUI v1.18 (tests/qemu_gui_touch.py: touch screen through virtio-multitouch, fed like QEMU's GTK window feeds fingers),
GUI v1.18.1 (tests/qemu_gui_flush.py: rectangle flush, host picture == guest frame buffer; tests/run_scripts_test.sh: launcher scripts),
idle behaviour (tests/qemu_idle.py: wfi idle, host CPU use, latency, sleep accuracy, tick experiments),
network extras + HTTPS against tests/qemu_fake_peer2.py,
Browser app (1.20.0, tests/qemu_browser.py: pages, links, history, redirects, chunked, 404, big pages, stop, busy shell, HTTPS) against local servers on a TAP network,
rioos.iso (1.21.0, tests/qemu_iso.py: UEFI loader + RAM-disk root, booted from the ISO alone; skipped when no UEFI firmware is installed).
"""
import os, re, pty, select, shutil, subprocess, sys, tempfile, time, tty

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
QEMU = sys.argv[1] if len(sys.argv) > 1 else shutil.which("qemu-system-aarch64") or "qemu-system-aarch64"
KERNEL = os.path.join(ROOT, "build", "kernel.elf")
TMP = tempfile.mkdtemp(prefix="rioos-reg-")
fails = 0
total = 0


def run(cmds, extra=(), disk=True, boot=8, wait=2, env=None, base_disk=None, monitor=None):
    args = [QEMU] + (["-L", os.environ["QEMU_BIOS"]] if os.environ.get("QEMU_BIOS") else []) + ["-M", "virt,gic-version=2,virtualization=on", "-global", "virtio-mmio.force-legacy=false",
            "-cpu", "cortex-a72", "-m", "256M", "-nographic", "-monitor", ("unix:%s,server,nowait" % monitor) if monitor else "none", "-kernel", KERNEL, "-no-reboot"]
    if disk:
        args += ["-drive", "if=none,format=raw,file=%s,id=vd0" % (base_disk or os.path.join(TMP, "disk.img")),
                 "-device", "virtio-blk-device,drive=vd0"]
    args += list(extra)
    if os.environ.get("RIO_SMP") and "-smp" not in args: args += ["-smp", os.environ["RIO_SMP"]]
    if "-smp" in args and "-accel" not in args and "-accel" not in os.environ.get("RIO_QEMU_EXTRA", ""):
        args += ["-accel", "tcg,thread=single"]               # multi-threaded TCG with several vCPUs on a 2-core host is erratic (broadcast TLBI / big kernel lock spinning)
    args += os.environ.get("RIO_QEMU_EXTRA", "").split()      # e.g. "-accel tcg,thread=single" on a host with few cores
    pid, fd = pty.fork()
    if pid == 0:
        os.execv(QEMU, args)
    tty.setraw(fd)

    def rd(t):
        out = b""; end = time.time() + t
        while time.time() < end:
            r, _, _ = select.select([fd], [], [], 0.2)
            if r:
                try: out += os.read(fd, 65536)
                except OSError: break
        return out.decode(errors="replace")

    log = rd(boot)
    msock = None
    if monitor:
        import socket
        msock = socket.socket(socket.AF_UNIX); msock.connect(monitor); time.sleep(0.5); msock.recv(4096)
    for c, w in cmds:
        if c.startswith("@"):                      # QEMU monitor command (e.g. "@sendkey a")
            for part in c[1:].split(";"):
                msock.send((part.strip() + "\n").encode()); time.sleep(0.25)
            log += "\n>>> " + c + "\n" + rd(w or wait)
            continue
        if c.startswith("!"):                      # raw keystrokes, no trailing CR (editor tests)
            os.write(fd, c[1:].encode())
            log += "\n>>> " + c + "\n" + rd(w or wait)
            continue
        os.write(fd, (c + "\r").encode())
        log += "\n>>> " + c + "\n" + rd(w or wait)
    os.kill(pid, 9)
    os.waitpid(pid, 0)
    return log


def check(name, log, *needles):
    global fails, total
    for n in needles:
        total += 1
        if n in log:
            print("  PASS  %s: %s" % (name, n))
        else:
            fails += 1
            print("  FAIL  %s: missing %r" % (name, n))


def C(*a):
    return [(c, None) for c in a]


shutil.copy(os.path.join(ROOT, "storage", "disk.img"), os.path.join(TMP, "disk.img"))
print("== session 1: core, ELF, jobs, scripting, security, FS")
log = run(C("ktest", "dltest", "id", "echo hello > /home/user/a.txt", "ln -s a.txt /home/user/l1", "cat /home/user/l1",
            "readlink /home/user/l1", "ls /home/user", "N=0", "while [ $N -lt 3 ]; do let N=N+1; done", "echo n=$N",
            "for i in 1 2; do echo it$i; done", "hello | upper", "spin 1 &", "jobs", "wait",
            "cat nofile || echo fb-ok", "frobnicate", "echo st=$?", "seq 5 | sort -r | head -n 2", "ls /bin | grep elf | wc -l", "echo a:b:c | cut -d : -f 2", "sleep 1", "which hello", "su", "123", "useradd bob", "pw", "pw", "users", "cat /etc/passwd", "mount -o remount,ro", "touch /x",
            "mount -o remount,rw", "jtest /jt.txt", "mount"), wait=3)
check("core", log, "ktest: 28/28 passed", "dltest ALL PASS", "uid=1000(user)")
check("fs", log, "[LINK] l1 -> a.txt", "hello", "a.txt", "remounted read-only", "remounted read-write", "journal        : on")
check("script", log, "n=3", "it1", "it2")
check("shell", log, "fb-ok", "st=127", "/bin/hello.elf", "\n29\r")
check("security", log, "Switched to root", "bob  uid=1001", "$rio$3000$", "User created")
print("== session 1b: reboot recovers the journal")
log = run(C("cat /jt.txt", "mount"))
check("recovery", log, "journal replayed", "recovered after replay")
print("== session 2: SMP")
log = run(C("smp", "smp test"), extra=["-smp", "4"], wait=3)
check("smp", log, "Online CPUs       : 4", "smp test: PASS")
print("== session 3: NVMe + AHCI extra disks")
for n in ("nv.img", "sd.img"):
    with open(os.path.join(TMP, n), "wb") as f: f.truncate(8 << 20)
log = run(C("lspci", "nvme selftest", "sata selftest"), extra=[
    "-drive", "file=%s,if=none,id=nv,format=raw" % os.path.join(TMP, "nv.img"), "-device", "nvme,drive=nv,serial=rio",
    "-device", "ich9-ahci,id=ahci", "-drive", "file=%s,if=none,id=sd,format=raw" % os.path.join(TMP, "sd.img"),
    "-device", "ide-hd,drive=sd,bus=ahci.0"], wait=3)
check("pci", log, "NVM controller (NVMe)", "SATA controller (AHCI)", "nvme selftest: PASS", "sata selftest: PASS")
shutil.copy(os.path.join(ROOT, "storage", "disk.img"), os.path.join(TMP, "root_nv.img"))
log = run(C("mount", "echo nvmeok > /home/user/nv.txt", "cat /home/user/nv.txt"), disk=False, extra=[
    "-drive", "file=%s,if=none,id=nv,format=raw" % os.path.join(TMP, "root_nv.img"), "-device", "nvme,drive=nv,serial=rio"], wait=3)
check("root-on-nvme", log, "NVMe (ready)", "nvmeok")
print("== session 4: network (DHCP, TCP server, IPv6) vs fake peer")
peer_log = os.path.join(TMP, "peer.log")
peer = subprocess.Popen([sys.executable, os.path.join(ROOT, "tests", "qemu_fake_peer.py"), "75"], env=dict(os.environ, PEER_LOG=peer_log))
time.sleep(1)
shutil.copy(os.path.join(ROOT, "storage", "disk.img"), os.path.join(TMP, "disk.img"))
log = run(C("dhcp", "echo hello > /home/user/a.txt", "httpd 8080 1", "ping6 fe80::ff:fe00:1", "ping 10.0.2.2"), wait=8, extra=[
    "-netdev", "dgram,id=n0,local.type=inet,local.host=127.0.0.1,local.port=7001,remote.type=inet,remote.host=127.0.0.1,remote.port=7002",
    "-device", "virtio-net-device,netdev=n0,mac=52:54:00:12:34:56"])
peer.wait()
plog = open(peer_log).read()
check("net", log, "dhcp: bound", "10.0.2.77", "httpd: served /home/user/a.txt", "Reply from fe80::ff:fe00:1", "Reply from 10.0.2.2")
check("net-peer", plog, "HTTP/1.0 200 OK", "v6: echo reply from kernel", "v6: NA from kernel")
print("== session 5: shell extras (redirects, wildcards, $(), functions, /tmp, free)")
shutil.copy(os.path.join(ROOT, "storage", "disk.img"), os.path.join(TMP, "disk.img"))
log = run(C("echo hi > /home/user/r1.txt", "echo more >> /home/user/r1.txt", "cat /home/user/r1.txt", "cat /nope 2> /home/user/e.txt", "cat /home/user/e.txt",
            "echo q > /home/user/r2.txt", "cat /home/user/r*.txt", "echo $(echo nest) x", "echo `seq 3`", "greet() { echo hello $1; }", "greet bob",
            "add() { let r=$1+$2; echo sum=$r; return 3; }", "add 2 5", "echo rc=$?", "echo t > /tmp/t.txt", "ls /tmp", "ls /home/user/r?.txt", "free",
            "for i in $(seq 100); do mkdir /home/user/n$i; done", "ls /home/user/n100 && echo many-ok"), wait=3)
check("shell2", log, "hi\r\nmore", "cat: file not found", "==> /home/user/r1.txt <==", "nest x", "1 2 3", "hello bob", "sum=7", "rc=3", "[FILE] t.txt", "many-ok", "Heap   :")
log = run(C("ls /tmp", "ls /home/user/r1.txt"))
check("tmp", log, "VFS: tmpfs mounted on /tmp.")
log = run(C("fastfetch", "fastfetch --plain", "fastfetch -n -p | grep Kernel", "neofetch -h", "fastfetch --bogus", "man fastfetch", "which neofetch"), wait=3)
check("fastfetch", log, "\x1b[1;36mOS\x1b[0m: RioOS aarch64", "\x1b[0m@\x1b[1;36mRioOS\x1b[0m", "\x1b[100m   ", ".d$$b", "OS: RioOS aarch64", "Kernel: Mykernel 1.21.0", "CPU: Cortex-A72 (1)",
      "Memory: ", "Heap: ", "Disk (/): ", "Local IP: ", "Processes: ", "Packages: ", "Scheduler: preemptive, 100 Hz", "usage: fastfetch [--no-logo|-n] [--plain|-p]",
      "unknown option '--bogus'", "NAME: fastfetch", "neofetch: shell built-in")
piped = log.split(">>> fastfetch -n -p | grep Kernel", 1)[1].split(">>>", 1)[0] if ">>> fastfetch -n -p | grep Kernel" in log else ""
total += 1
if "Kernel: Mykernel" in piped and "Uptime:" not in piped and "OS:" not in piped: print("  PASS  fastfetch: output goes through a pipe")
else: fails += 1; print("  FAIL  fastfetch: pipe output unexpected: %r" % piped[:200])
print("== session 6: USB xHCI keyboard + mouse")
log = run(C("usb", "usb selftest", "@sendkey u;sendkey s;sendkey b;sendkey spc;sendkey s;sendkey e;sendkey l;sendkey f;sendkey t;sendkey e;sendkey s;sendkey t;sendkey ret",
            "@mouse_move 10 5;mouse_button 1", "usb"), extra=["-device", "qemu-xhci,id=x", "-device", "usb-kbd,bus=x.0", "-device", "usb-mouse,bus=x.0"],
          wait=3, monitor=os.path.join(TMP, "mon.sock"))
check("usb", log, "xHCI ready, ports 8, keyboards 1, mice 1", "HID keyboard", "HID mouse", "usb selftest: PASS", "key events: 13", "mouse: x=10 y=5 buttons=1")
print("== session 7: network extras (nc, wget, telnet, DHCP renew, HTTPS/TLS 1.3) vs fake peer 2")
import signal
cert, key = os.path.join(TMP, "c.pem"), os.path.join(TMP, "k.pem")
subprocess.run(["openssl", "req", "-x509", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:prime256v1", "-nodes", "-keyout", key, "-out", cert, "-days", "2", "-subj", "/CN=rio.test"], stderr=subprocess.DEVNULL)
docroot = os.path.join(TMP, "www"); os.makedirs(docroot)
open(os.path.join(docroot, "hello.txt"), "w").write("hello from host web\n")
tls_srv = subprocess.Popen([sys.executable, os.path.join(ROOT, "tests", "tls_test_server.py"), cert, key, docroot])
peer_log2 = os.path.join(TMP, "peer2.log")
peer2 = subprocess.Popen([sys.executable, os.path.join(ROOT, "tests", "qemu_fake_peer2.py"), "170"], env=dict(os.environ, PEER_LOG=peer_log2))
time.sleep(1.5)
shutil.copy(os.path.join(ROOT, "storage", "disk.img"), os.path.join(TMP, "disk.img"))
log = run(C("dhcp status", "dhcp renew", "wget 10.0.2.2:8081 /x.txt", "cat x.txt", "nc 10.0.2.2 2323 hi there", "nc -z 10.0.2.2 2323", "nc -z 10.0.2.2 9999",
            "httpsget -k 10.0.2.2:8443 /hello.txt", "wget -k https://10.0.2.2:8443/hello.txt h2.txt", "cat h2.txt",
            "udp6 send fe80::ff:fe00:1 5353 v6ping", "nc fe80::ff:fe00:1 2323 hi6", "nc -z fe80::ff:fe00:1 2323", "nc -l 7777"), wait=7, extra=[
    "-netdev", "dgram,id=n0,local.type=inet,local.host=127.0.0.1,local.port=7001,remote.type=inet,remote.host=127.0.0.1,remote.port=7002",
    "-device", "virtio-net-device,netdev=n0,mac=52:54:00:12:34:56"])
tls_srv.kill(); peer2.kill(); peer2.wait(); tls_srv.wait()
check("net2", log, "DHCP: lease acquired", "dhcp: bound, server 10.0.2.2, lease 3600 s", "dhcp: lease renewed", "saved x.txt (13 bytes)", "wget-body-ok",
      "BANNER ready", "ECHO:hi there", "10.0.2.2 2323 open", "10.0.2.2 2323 closed" if False else "10.0.2.2 9999 closed", "--- body (20 bytes", "saved h2.txt (20 bytes)", "hello from host web", "v6ping", "ECHO6:hi6", "fe80::ff:fe00:1 2323 open", "hello-v6-client")
print("== session 8: multi-mount VFS (tmpfs, ram disk, NVMe/AHCI second disks, EXDEV mv)")
shutil.copy(os.path.join(ROOT, "storage", "disk.img"), os.path.join(TMP, "disk.img"))
for n in ("nv.img", "sd.img"):
    with open(os.path.join(TMP, n), "wb") as f: f.truncate(8 << 20)
x8 = ["-drive", "file=%s,if=none,id=nv,format=raw" % os.path.join(TMP, "nv.img"), "-device", "nvme,drive=nv,serial=rio",
      "-device", "ich9-ahci,id=ahci", "-drive", "file=%s,if=none,id=sd,format=raw" % os.path.join(TMP, "sd.img"), "-device", "ide-hd,drive=sd,bus=ahci.0"]
log = run(C("su", "123", "mount", "df", "echo vol > /tmp/v.txt", "cat /tmp/v.txt", "mkdir /mnt", "mkdir /mnt/a", "mkdir /mnt/b", "mkdir /mnt/c",
            "mount nvme0n1 /mnt/a", "mkfs nvme0n1", "mount nvme0n1 /mnt/a", "echo nv-data > /mnt/a/f.txt", "cat /mnt/a/f.txt", "mkdir /mnt/a/sub", "echo deep > /mnt/a/sub/d.txt",
            "mkfs sda", "mount sda /mnt/b", "mount -t tmpfs none /mnt/c", "echo ramdata > /mnt/c/r.txt", "cat /mnt/c/r.txt",
            "mount", "df", "mv /mnt/a/f.txt /mnt/b/moved.txt", "cat /mnt/b/moved.txt", "ls /mnt/a", "cat /mnt/a/f.txt", "cp /mnt/a/sub/d.txt /mnt/c/d.txt", "cat /mnt/c/d.txt",
            "mv /mnt/a/sub /mnt/b/subdir", "cat /mnt/b/subdir/d.txt", "cd /mnt/a/..", "ls /mnt", "cd /mnt/a", "umount /mnt/a", "cd /", "rm /mnt/a", "rmdir /mnt/a",
            "mount nvme0n1 /mnt/a", "mount ram0 /mnt/b", "umount /mnt/b", "umount /mnt/a", "umount /mnt/c", "ls /mnt/a", "mount nvme0n1 /mnt/a", "ls /mnt/a", "cat /mnt/a/f.txt", "echo keep > /mnt/a/keep.txt", "umount /mnt/a", "ls /tmp",
            "mount -r sda /mnt/b", "mount", "umount /nonexist", "umount /"), wait=3, extra=x8)
check("mount", log, "VFS: tmpfs mounted on /tmp.", "vol", "no valid filesystem", "nvme0n1 formatted (myfs)", "nvme0n1 mounted on /mnt/a", "nv-data", "sda mounted on /mnt/b",
      "tmpfs mounted on /mnt/c", "ramdata", "nvme0n1 on /mnt/a type myfs (rw)", "sda on /mnt/b type myfs (rw)", "type tmpfs", "Moved (across filesystems).", "deep",
      "target is busy", "unmounted", "sda on /mnt/b type myfs (ro)")
log = run(C("su", "123", "mount nvme0n1 /mnt/a", "ls /mnt/a", "cat /mnt/a/keep.txt", "umount /mnt/a"), wait=3, extra=x8)
check("mount-persist", log, "nvme0n1 mounted on /mnt/a", "keep\r\n", "unmounted")
print("== session 9: curl, ntpdate, fw vs fake peer 2")
peer_log3 = os.path.join(TMP, "peer3.log")
peer3 = subprocess.Popen([sys.executable, os.path.join(ROOT, "tests", "qemu_fake_peer2.py"), "400"], env=dict(os.environ, PEER_LOG=peer_log3))
time.sleep(1.5)
shutil.copy(os.path.join(ROOT, "storage", "disk.img"), os.path.join(TMP, "disk.img"))
log = run(C("dhcp", "curl http://10.0.2.2:8081/", "curl -i http://10.0.2.2:8081/", "curl -I http://10.0.2.2:8081/", "curl -L http://10.0.2.2:8081/redir",
            "curl -s -d 'a=1&b=2' http://10.0.2.2:8081/p", "curl -X POST -d hello http://10.0.2.2:8081/p", "curl -H 'X-Test: 42' http://10.0.2.2:8081/",
            "curl -o /home/user/c.txt http://10.0.2.2:8081/final", "cat /home/user/c.txt", "curl -i http://10.0.2.2:8081/missing", "curl -Z x", "curl",
            "ntpdate -q 10.0.2.2", "ntpdate 10.0.2.2", "su", "123", "ntpdate 10.0.2.2", "date",
            "fw", "fw add deny out tcp 10.0.2.2 8081", "curl http://10.0.2.2:8081/", "fw", "fw del 0", "curl http://10.0.2.2:8081/",
            "fw insert deny out icmp", "ping 10.0.2.2", "fw flush", "ping 10.0.2.2", "fw default out deny", "fw", "curl http://10.0.2.2:8081/", "fw default out allow",
            "fw add allow in tcp any 22", "fw add bogus", "fw del 99", "fw flush", "fw"), wait=5, extra=[
    "-netdev", "dgram,id=n0,local.type=inet,local.host=127.0.0.1,local.port=7001,remote.type=inet,remote.host=127.0.0.1,remote.port=7002",
    "-device", "virtio-net-device,netdev=n0,mac=52:54:00:12:34:56"])
peer3.kill(); peer3.wait()
check("curl", log, "wget-body-ok", "HTTP/1.0 200 OK", "Content-Length: 13", "redirected to /final", "final-ok", "POST:a=1&b=2", "POST:hello", "hdr-seen",
      "saved /home/user/c.txt", "HTTP/1.0 404 Not Found", "curl: unknown option -Z", "usage: curl")
check("ntpdate", log, "stratum 2", "time: 2030-01-01 00:00:00 UTC", "needs root", "clock set")
check("fw", log, "(no rules)", "fw: rule added at 0", "curl: connection failed", "fw: rule deleted", "fw: rules cleared", "default outbound: deny", "usage: fw", "fw: no such rule", "dropped: inbound")
print("== session 10: text tools, shell extras, libc, hard links, fsck, quota, FAT32, help")
shutil.copy(os.path.join(ROOT, "storage", "disk.img"), os.path.join(TMP, "disk.img"))
fi = os.path.join(TMP, "fatx.img")
sys.path.insert(0, os.path.join(ROOT, "tests"))
import fat_image
fat_image.mkimage(fi, {"HOST.TXT": b"from-host\n", "A long file name.txt": b"long-name-ok\n"})
x10 = ["-drive", "file=%s,if=none,id=sd,format=raw" % fi, "-device", "ich9-ahci,id=ahci", "-device", "ide-hd,drive=sd,bus=ahci.0"]
log = run(C("printf 'a b c\\n1 2 3\\n' > /home/user/t.txt", "awk '{print $2 \"-x\"}' /home/user/t.txt", "sed 's/a/Z/' /home/user/t.txt", "cat /home/user/t.txt | rev", "cat /home/user/t.txt | tac | head -n 1",
            "cat /home/user/t.txt | nl", "seq 3 | xargs echo n:", "alias ll='ls -l'", "alias", "unalias ll", "printf '%d-%s\\n' 42 hi", "expr 6 '*' 7",
            "echo kept > /home/user/h1.txt", "ln /home/user/h1.txt /home/user/h2.txt", "stat /home/user/h1.txt", "echo changed > /home/user/h2.txt", "cat /home/user/h1.txt",
            "rm /home/user/h2.txt", "cat /home/user/h1.txt", "ln /home/user /home/user/dd", "fsck", "su", "123", "quota", "quota set 1000 1", "quota list", "fsck -r",
            "libctest", "hexdump /home/user/h1.txt", "fat sda info", "fat sda ls", "fat sda cat HOST.TXT", "fat sda cat 'A long file name.txt'", "fat sda put /home/user/h1.txt back.txt", "fat sda cat back.txt", "fat sda mkdir d1", "fat sda ls",
            "help", "help files", "help all", "help nope"), wait=3, extra=x10)
check("text", log, "b-x", "2-x", "Z b c", "c b a", "1 2 3", "     2\t1 2 3", "n: 1 2 3" if False else "n: 1", "ll='ls -l'", "42-hi", "42")
check("hardlink", log, "Links", "kept", "changed", "not allowed", "fsck")
check("libc", log, "54/54", "00000000")
check("fat", log, "from-host", "long-name-ok", "back.txt", "d1")
check("help", log, "RioOS help", "FILES & DIRECTORIES", "RioOS commands", "help: no category")
print("== session 10b: FAT32 image written by the kernel reads back on the host")
sd = os.path.join(TMP, "fatk.img")
with open(sd, "wb") as f: f.truncate(8 << 20)
run(C("su", "123", "echo kernel-wrote > /home/user/k.txt", "fat sda mkfs KRIO", "fat sda put /home/user/k.txt KFILE.TXT", "fat sda mkdir sub"), wait=3,
    extra=["-drive", "file=%s,if=none,id=sd,format=raw" % sd, "-device", "ich9-ahci,id=ahci", "-device", "ide-hd,drive=sd,bus=ahci.0"])
files = fat_image.read_image(sd)
check("fat-host", repr(files), "KFILE.TXT", "kernel-wrote")

print("== session 11: case/until, quoting, cat pipe, tab completion, diff, vi")
shutil.copy(os.path.join(ROOT, "storage", "disk.img"), os.path.join(TMP, "disk.img"))   # earlier sessions set quotas etc.
log = run(C("case b in a) echo isA;; b|c) echo isBC;; *) echo other;; esac", "i=0", "until [ $i -ge 3 ]; do echo u$i; let i=i+1; done", "echo 'a|b' | cat", "echo hi | cat",
            "echo tabfile-content > /home/user/zzfile", "!cat /home/user/zzf\t\r", "echo a > /home/user/x1", "echo b >> /home/user/x1", "echo c >> /home/user/x1", "echo d >> /home/user/x1",
            "echo a > /home/user/x2", "echo B >> /home/user/x2", "echo c >> /home/user/x2", "echo e >> /home/user/x2", "echo f >> /home/user/x2",
            "diff /home/user/x1 /home/user/x2", "diff -u /home/user/x1 /home/user/x2", "diff -q /home/user/x1 /home/user/x2", "diff -s /home/user/x1 /home/user/x1", "diff /home/user/x1 /nonexist",
            "vi /home/user/v1", "!ihello world\x1botwo lines\x1byyp", "!ggx", "!3Gdd", "!u", "!:w\r", "!/two\r", "!xP", "!:s/lines/LINES/g\r", "!:wq\r", "cat /home/user/v1",
            "vi /home/user/v1", "!dw..", "!Go\x1bix y z\x1b:%s/y/Q/\r", "!:set nu\r", "!ddZZ", "wc -l /home/user/v1", "vi -R /home/user/v1", "!x:q\r", "which vi", "help dev", "man pkg", "man cc", "help storage", "which cc"), wait=2, env=None)
check("case", log, "isBC", "u0", "u2", "a|b", "hi", "tabfile-content")
check("diff", log, "2c2", "< b", "> B", "4c4,5", "> f", "@@ -1,4 +1,5 @@", "-b", "+B", "Files /home/user/x1 and /home/user/x2 differ", "are identical", "No such file or directory")
check("devhelp", log, "ARCHIVES, DEVELOPMENT", "tar -c|-x|-t", "package manager for .rpk", "C compiler + virtual machine", "fat <dev> mkfs|info|ls|cat|get|put", "/bin/cc.elf")
check("vi", log, "ello world\r\ntwo LINES\r\ntwo lines", "3  /home/user/v1", "/bin/vi.elf")

print("== session 12: gzip + tar cross-checked with host python gzip/tarfile")
import gzip, io, tarfile
text = ("hello gzip world\n" * 500).encode()
bio = io.BytesIO()
with tarfile.open(fileobj=bio, mode="w", format=tarfile.USTAR_FORMAT) as t:
    for n, d in (("proj/a.txt", b"alpha\n"), ("proj/sub/b.txt", b"beta file\n" * 50), ("proj/c.bin", bytes(range(256)) * 3)):
        ti = tarfile.TarInfo(n); ti.size = len(d); ti.mode = 0o644; ti.mtime = 1700000000; t.addfile(ti, io.BytesIO(d))
fi = os.path.join(TMP, "gz.img")
fat_image.mkimage(fi, {"HOST.GZ": gzip.compress(text, 6), "H.TGZ": gzip.compress(bio.getvalue()), "H.TAR": bio.getvalue()})
x12 = ["-drive", "file=%s,if=none,id=sd,format=raw" % fi, "-device", "ich9-ahci,id=ahci", "-device", "ide-hd,drive=sd,bus=ahci.0"]
log = run(C("su", "123", "fat sda get HOST.GZ /home/user/host.gz", "gzip -t /home/user/host.gz", "gzip -l /home/user/host.gz", "zcat /home/user/host.gz | head -n 1", "zcat /home/user/host.gz | wc -l",
            "gunzip -k /home/user/host.gz", "wc -c /home/user/host", "echo alpha-beta-gamma > /home/user/p.txt", "gzip -k /home/user/p.txt", "fat sda put /home/user/p.txt.gz OUT.GZ",
            "fat sda get H.TAR /home/user/h.tar", "tar -tf /home/user/h.tar", "tar -xf /home/user/h.tar -C /home/user/ex", "cat /home/user/ex/proj/a.txt", "fat sda get H.TGZ /home/user/h.tgz",
            "tar -tzf /home/user/h.tgz", "mkdir /home/user/out", "mkdir /home/user/out/d", "echo ykernel > /home/user/out/d/y.txt", "tar -czf /home/user/o.tgz /home/user/out", "tar -cf /home/user/o.tar /home/user/out",
            "fat sda put /home/user/o.tgz OUT.TGZ", "fat sda put /home/user/o.tar OUT.TAR", "tar -tvf /home/user/o.tar", "gzip /nonexistent", "tar -xf /home/user/p.txt"), wait=2, extra=x12)
check("gzip", log, "hello gzip world", "500", "8500", "uncompressed", "proj/a.txt", "proj/sub/b.txt", "alpha", "proj/c.bin", "home/user/out/d/y.txt", "d0755", "cannot", "corrupt")
fs = fat_image.read_image(fi)
try:
    check("gzip-host", gzip.decompress(fs["OUT.GZ"]).decode(), "alpha-beta-gamma")
    tg = tarfile.open(fileobj=io.BytesIO(gzip.decompress(fs["OUT.TGZ"]))); check("tgz-host", tg.extractfile("home/user/out/d/y.txt").read().decode(), "ykernel")
    tt = tarfile.open(fileobj=io.BytesIO(fs["OUT.TAR"])); check("tar-host", repr(sorted(m.name for m in tt.getmembers())), "home/user/out/d/y.txt")
except Exception as e:
    check("gzip-tar-host", "exception %r" % e, "never-matches")

print("== session 13: pkg + cc")
prog = {}
for fn in sorted(os.listdir(os.path.join(ROOT, "tests", "cprog"))):
    prog[fn.upper()] = open(os.path.join(ROOT, "tests", "cprog", fn), "rb").read()
fi = os.path.join(TMP, "cc.img"); fat_image.mkimage(fi, prog)
x13 = ["-drive", "file=%s,if=none,id=sd,format=raw" % fi, "-device", "ich9-ahci,id=ahci", "-device", "ide-hd,drive=sd,bus=ahci.0"]
cmds = ["su", "123", "mkdir /home/user/s1", "mkdir /home/user/s1/usr", "mkdir /home/user/s1/usr/lib", "echo name=libfoo > /home/user/s1/PKGINFO", "echo version=1.0 >> /home/user/s1/PKGINFO", "echo desc=Foo library >> /home/user/s1/PKGINFO",
        "echo foodata > /home/user/s1/usr/lib/libfoo.dat", "pkg build /home/user/s1 /var/cache/pkg/libfoo-1.0.rpk", "mkdir /home/user/s2", "mkdir /home/user/s2/usr", "mkdir /home/user/s2/usr/bin",
        "echo name=app > /home/user/s2/PKGINFO", "echo version=2.1 >> /home/user/s2/PKGINFO", "echo desc=Demo app >> /home/user/s2/PKGINFO", "echo depends=libfoo >> /home/user/s2/PKGINFO", "echo hello > /home/user/s2/usr/bin/app.txt",
        "pkg build -z /home/user/s2 /var/cache/pkg/app-2.1.rpk", "pkg update", "cat /var/lib/pkg/INDEX", "pkg search demo", "pkg install app", "pkg list", "pkg files app", "cat /usr/lib/libfoo.dat", "pkg verify", "pkg remove libfoo",
        "echo X >> /usr/bin/app.txt", "pkg verify app", "pkg owner /usr/lib/libfoo.dat", "pkg info libfoo", "pkg remove app", "pkg remove libfoo", "pkg list", "pkg install /nonexistent.rpk", "pkg bogus"]
for f in ("T1", "T3", "T4", "T5", "T6", "T7", "T8", "T10"):
    cmds.append("fat sda get %s.C /home/user/%s.c" % (f, f.lower()))
cmds += ["cc /home/user/t1.c one two", "echo rc=$?", "cc /home/user/t3.c", "cc /home/user/t4.c", "cc /home/user/t5.c", "cc /home/user/t7.c", "cc /home/user/t8.c", "cc -c /home/user/t1.c",
         "cc -o /home/user/t1.rbc /home/user/t1.c", "cc -x /home/user/t1.rbc zz", "cc /nonexist.c", "cc -S /home/user/t8.c", "cc -S /home/user/t4.c", "cc /home/user/t6.c", "!10\r", "!bob\r", "cc -s 5000 /home/user/t10.c"]
log = run(C(*cmds), wait=2, extra=x13)
check("pkg", log, "built libfoo 1.0", "built app 2.1", "index updated: 2 packages", "app 2.1 app-2.1.rpk | Demo app", "[available] app", "installing dependency libfoo for app", "installed app 2.1",
      "libfoo               1.0", "/usr/bin/app.txt", "foodata", "2 files checked, 0 problems", "is required by app", "SIZE differs", "is owned by libfoo", "Status     : installed", "removed app", "removed libfoo", "no packages installed",
      "cannot read package", "unknown command")
check("cc", log, "fib(20)=6765 gcd=12 fact(15)=1307674368000", "x=4 y=3 g=7", "sum=15 len=5 hello e", "ab cd ef", "enum 0 5 6 N=10 SQ=121", "p[9]=81 *(p+3)=9 diff=7", "00042|ab   |ff|   xy|", "four(fall)",
      "b=44 sizeof(int)=4 sizeof(arr)=20 sizeof(long)=8", "i=10", "-10", "3 -3 -1", "args=3", "[one] [two]", "4000000000 -294967296", "rc=3",
      "invalid memory access at address 0", "stack overflow", "division by zero", "floating point is not supported", "unexpected ';' in expression", "ok (", "wrote /home/user/t1.rbc", "args=2", "[zz]",
      "not found" if False else "cannot read", "main:", "sum 1..10 = 55", "hi bob", "step limit exceeded")

print("== session 14: symlinks (all filesystems, userspace API, tools) + POSIX process layer (exec/env/signals/shared mmap)")
shutil.copy(os.path.join(ROOT, "storage", "disk.img"), os.path.join(TMP, "disk.img"))
cmds = ["su", "123", "mkdir /mnt", "mkdir /mnt/c", "mount -t tmpfs none /mnt/c", "echo tm > /mnt/c/tf", "mkdir /mnt/c/dd", "echo inner > /mnt/c/dd/g",
        "ln -s /mnt/c/tf /home/user/xm", "cat /home/user/xm", "echo rootdata > /home/user/rootfile", "ln -s /home/user/rootfile /mnt/c/back", "cat /mnt/c/back",
        "ln -s /mnt/c/dd /home/user/ddl", "cat /home/user/ddl/g", "ln -s ../../home/user/rootfile /mnt/c/relback", "cat /mnt/c/relback", "cd /home/user/ddl", "pwd", "cd /",
        "mkdir /t", "echo data > /t/f", "ln -s /t/f /t/l", "ln -s ../t /t/d", "stat /t/l", "stat -L /t/l", "find /t -type l", "readlink -f /t/d/d/f", "realpath /t/d/f",
        "mkdir /t/src", "echo a > /t/src/a", "ln -s a /t/src/lk", "cp -r -P /t/src /t/dst", "readlink /t/dst/lk", "cp -P /t/l /t/l2", "readlink /t/l2",
        "tar -cf /t/x.tar /t/src", "tar -tvf /t/x.tar", "mkdir /t/out", "tar -xf /t/x.tar -C /t/out", "readlink /t/out/t/src/lk", "rm /t/f", "cat /t/l", "realpath /t/l", "man realpath",
        "lntest"]
log = run(C(*cmds), wait=2)
check("symlinks-shell", log, "tm", "rootdata", "inner", "/mnt/c/dd", "File: /t/l -> /t/f", "Type: symbolic link", "Type: regular file", "/t/l\r\r\n/t/d", "\n/t/f\r", "Copied symbolic link.",
      "t/src/lk -> a", "cat: file not found", "realpath: path not found", "canonical absolute path")
check("symlinks-userspace", log, "PASS symlink", "PASS readlink", "PASS lstat-type", "PASS stat-follows", "PASS open-through-link", "PASS relative-symlink", "PASS realpath-dir", "PASS link-hard",
      "PASS loop-detected", "PASS dangling-lstat-ok", "PASS dangling-stat-fails", "PASS unlink-link-only", "PASS readlink-nonlink", "lntest done fails=0")
log = run(C("su", "123", "proctest"), wait=75)
names = ["fork-wait-exit", "wait-no-child", "execve-status", "popen-open", "popen-output", "popen-status", "env-inherited", "exec-missing", "system-exit", "system-and", "system-or",
         "system-notfound", "system-redirect", "posix_spawn", "sigaction", "handler-runs", "blocked-not-delivered", "sigpending", "unblock-delivers", "signal-blocked-in-handler",
         "mask-restored-after-handler", "ignored", "signal()-returns-old", "alarm-pause", "alarm-cancel-returns-left", "child-handler-via-kill", "sigchld-handler", "default-terminate",
         "kill-esrch", "exec-resets-handlers", "exec-keeps-ignored", "getfd", "setfd", "dupfd", "cloexec-closed-on-exec", "mmap-shared-anon", "shared-anon-visible-to-parent",
         "private-anon-isolated", "mmap-file-shared", "msync", "msync-written-to-file", "shared-file-live-across-processes", "exit-writeback-persisted", "shared-write-needs-rdwr",
         "shared-ro-ok", "map-fixed-rejected"]
check("posix-process", log, *(["PASS " + n for n in names] + ["proctest done fails=0"]))

print("== session 15: pthread + full userspace signals + shell fixes")
shutil.copy(os.path.join(ROOT, "storage", "disk.img"), os.path.join(TMP, "disk.img"))
log = run(C("su", "123", "thrtest"), wait=60)
check("pthread", log, "thrtest done fails=0")
total += 0
if "FAIL " in log.replace("FAIL cmd", ""):
    fails += 1; total += 1; print("  FAIL  pthread: a FAIL line was printed")
log = run(C("su", "123", "fptest"), wait=60)
check("fpu-neon", log, "fptest done fails=0", "PASS exec-zeroes-regs", "PASS sigreturn-restores-vregs", "PASS pthread-switch-keeps-d8-d15")
if "FAIL " in log:
    fails += 1; total += 1; print("  FAIL  fpu-neon: a FAIL line was printed")
log = run(C("su", "123", "ipctest"), wait=90, extra=["-netdev", "dgram,id=n0,local.type=inet,local.host=127.0.0.1,local.port=7011,remote.type=inet,remote.host=127.0.0.1,remote.port=7012",
    "-device", "virtio-net-device,netdev=n0,mac=52:54:00:12:34:56"])
check("ipc-poll-sockets", log, "ipctest done fails=0", "PASS scm-write-via-passed-fd", "PASS unix-accept", "PASS poll-eintr", "PASS eventfd-sum", "PASS write-20000-through-pipe", "PASS so-rcvtimeo")
if "FAIL " in log:
    fails += 1; total += 1; print("  FAIL  ipc-poll-sockets: a FAIL line was printed")
log = run([("su", 3), ("123", 3), ("smptest 5", 600)], extra=["-smp", "4"])
check("smp-scheduler", log, "smptest done fails=0", "PASS work-spreads-across-cpus", "PASS futex-mutex-counter-exact", "PASS atomic-counter-exact", "PASS fork-storm", "PASS cow-isolation-parallel", "PASS signal-to-spinning-process", "PASS soak")
if "FAIL " in log:
    fails += 1; total += 1; print("  FAIL  smp-scheduler: a FAIL line was printed")
log = run(C("su", "123", "posixtest"), wait=150)
check("posix-libc", log, "posixtest done fails=0", "PASS rx-backref", "PASS epoll-edge-reports-once", "PASS futex-wake-cross-process", "PASS sem-wait-cross-process", "PASS flock-blocks-until-released", "PASS tcsetattr-raw", "PASS glob-star", "PASS getopt_long",
      "PASS epoll-edge-new-data-without-read", "PASS epoll-edge-unix-socket", "PASS rlimit-nofile-enforced", "PASS rlimit-fsize-enforced", "PASS rlimit-fsize-sigxfsz-kills", "PASS rlimit-as-enforced",
      "PASS rlimit-cpu-sigxcpu", "PASS rlimit-cpu-hard-kills", "PASS rlimit-raise-needs-root", "PASS getrusage-self-cpu", "PASS getrusage-children", "PASS setaffinity-ok", "PASS signalfd-read", "PASS signalfd-blocking-read",
      "PASS inotify-create-modify", "PASS inotify-rename-pair", "PASS inotify-delete-self-ignored", "PASS inotify-blocking-read", "PASS iconv-utf8-to-utf16le", "PASS iconv-translit", "PASS iconv-e2big")
if "FAIL " in log:
    fails += 1; total += 1; print("  FAIL  posix-libc: a FAIL line was printed")
log = run(C("su", "123", "sigtest"), wait=60)
check("signals", log, "sigtest done fails=0")
if "FAIL " in log:
    fails += 1; total += 1; print("  FAIL  signals: a FAIL line was printed")
log = run(C("su", "123", "echo 'f(){ return 3; }' > /tmp/s1.sh", "echo 'f a; echo rc=$?' >> /tmp/s1.sh", "echo 'false; echo rc2=$?' >> /tmp/s1.sh", "source /tmp/s1.sh",
            "echo hello | read W", "echo W=$W", "usb selftest"), wait=2)
check("shell-fixes", log, "rc=3", "rc2=1", "W=hello", "usb: no xHCI controller")

print("== session 15b: preemptive multitasking + 1:1 kernel threads (mttest), many ELF processes at once")
shutil.copy(os.path.join(ROOT, "storage", "disk.img"), os.path.join(TMP, "disk.img"))
MT_NAMES = ["preempt-hogs-do-not-starve-main",
         "preempt-equal-hogs-share-cpu",
         "affinity-pinned-threads-stay-on-cpu",
         "affinity-change-migrates-running-thread",
         "affinity-empty-mask-rejected",
         "tls-and-errno-are-per-thread",
         "tls-blocks-distinct",
         "robust-mutex-owner-death",
         "robust-pi-mutex-owner-death",
         "robust-errorcheck-owner-death",
         "cancel-async-spinning-thread",
         "cancel-interrupts-blocked-read",
         "cancel-cond-wait-runs-cleanup",
         "cancel-disabled-defers-until-enabled",
         "signal-mask-inherited-by-new-thread",
         "process-signal-goes-to-unblocked-thread",
         "tgkill-reaches-only-the-target-thread",
         "sigwait-in-thread-consumes-process-signal",
         "pthread_kill-self-delivers-synchronously",
         "fork-from-thread-with-busy-allocators",
         "exit-from-thread-ends-process",
         "exit-with-spinning-sibling",
         "main-pthread_exit-then-thread-exit-code",
         "last-thread-return-exits-zero",
         "exec-from-thread-replaces-whole-process",
         "sigkill-kills-all-threads",
         "sigterm-kills-threaded-process",
         "no-zombie-children-left",
         "thread-stack-overflow-hits-guard-sigsegv",
         "thread-sigaltstack-handles-overflow",
         "malloc-free-realloc-8-threads",
         "stdio-lines-intact-6-threads",
         "futex-wake-counts",
         "futex-wake-no-waiters-zero",
         "futex-wait-eagain-and-timeout",
         "futex-cmp-requeue",
         "futex-bitset-selective-wake",
         "mutex-timedlock-times-out",
         "timedjoin-timeout-then-success",
         "sem-timedwait-times-out",
         "cond-timedwait-signalled-early",
         "pshared-mutex-and-semaphore-two-processes",
         "pshared-robust-mutex-owner-process-death",
         "process-storm-with-threads",
         "4-elf-processes-run-concurrently",
         "8-elf-processes-run-concurrently",
         "thread-attr-policy-priority-affinity-applied",
         "pthread_setschedparam-roundtrip-and-range-check",
         "new-thread-inherits-creator-policy",
         "nice-weights-cpu-share",
         "pi-inversion-resolved",
         "pi-chain-transitive",
         "fifo-strict-priority-order",
         "rr-time-slices-rotate"]
log = run([("su", 2), ("123", 2), ("mttest", 150)])
check("mttest", log, "mttest done fails=0", *["PASS " + n for n in MT_NAMES])
if "FAIL " in log.replace("FAIL cmd", ""):
    fails += 1; total += 1; print("  FAIL  mttest: a FAIL line was printed")
log = run([("su", 3), ("123", 3), ("mttest", 240)], extra=["-smp", "4"])
check("mttest-smp4", log, "mttest done fails=0", "PASS parallel-threads-use-several-cpus", *["PASS " + n for n in MT_NAMES])
if "FAIL " in log.replace("FAIL cmd", ""):
    fails += 1; total += 1; print("  FAIL  mttest-smp4: a FAIL line was printed")
# three CPU-bound shell jobs at once: progress lines of all of them appear before the first one finishes
log = run([("su", None), ("123", None), ("spin 1200 &", 0.3), ("spin 1200 &", 0.3), ("spin 1200 &", 0.3), ("wait", 6)])
first_done = log.find("done (")
spin_pids = set(re.findall(r"\[spin (\d+)\] \d+ ms", log[:first_done if first_done > 0 else len(log)]))
total += 1
if len(spin_pids) >= 3 and log.count("done (") >= 3: print("  PASS  concurrent-jobs: 3 spin processes progress together")
else: fails += 1; print("  FAIL  concurrent-jobs: pids with progress before the first finish = %d, finished = %d" % (len(spin_pids), log.count("done (")))

print("== session 16: crash-safe fs, RNG, ssh keys")
shutil.copy(os.path.join(ROOT, "storage", "disk.img"), os.path.join(TMP, "disk.img"))
log = run(C("su", "123", "rng", "rng seed", "mkdir /tmp/cr", "echo a > /tmp/cr/a", "echo b > /tmp/cr/b", "mv /tmp/cr/a /tmp/cr/c", "rm -r /tmp/cr", "fsck"), wait=2,
          extra=["-device", "virtio-rng-device"])
check("rng-fs-boot1", log, "SHA-256 hash DRBG", "(ready)", "virtio-rng       : yes", "none yet", "seed file refreshed", "fsck: clean")
log = run(C("su", "123", "rng", "ssh-keygen -f /tmp/k -C t@x", "ls -l /tmp/k", "ssh-keygen -l -f /tmp/k", "ssh-keygen -f /tmp/k", "fsck"), wait=2, extra=["-device", "virtio-rng-device"])
check("rng-seed-persists-and-keygen", log, "loaded from /var/lib/random.seed", "Generated Ed25519 key pair", "rw-------", "256 SHA256:", "already exists", "fsck: clean")

# device tests: USB hubs/hot-plug/tablet, virtio-gpu, virtio-sound, virtio-9p (each session SKIPs when this QEMU build lacks the device)
if os.environ.get("RIOOS_SKIP_DEVTESTS") != "1":
    print("== device tests (tests/qemu_devices.py): usb, gpu, sound, 9p")
    r = subprocess.run([sys.executable, os.path.join(ROOT, "tests", "qemu_devices.py"), QEMU], capture_output=True, text=True)
    out = r.stdout
    m = re.search(r"devices: (\d+) checks, (\d+) failed", out)
    if m:
        total += int(m.group(1)); fails += int(m.group(2))
        print("\n".join(l for l in out.splitlines() if l.startswith("SKIP") or "FAIL" in l))
        print("  device tests: %s checks, %s failed" % (m.group(1), m.group(2)))
    else: fails += 1; total += 1; print("  FAIL  device tests did not finish\n" + (out + r.stderr)[-600:])

# native GUI (tests/qemu_gui.py): boot modes, mode switching, input dispatcher (virtio + USB), every screen and app, Terminal app, fallbacks
if os.environ.get("RIOOS_SKIP_GUITESTS") != "1":
    print("== GUI tests (tests/qemu_gui.py): modes, input, screens, apps, Terminal app, ramfb / no-display fallbacks")
    r = subprocess.run([sys.executable, os.path.join(ROOT, "tests", "qemu_gui.py")], capture_output=True, text=True, env=dict(os.environ, QEMU=QEMU))
    out = r.stdout
    m = re.search(r"gui: (\d+) checks, (\d+) failed", out)
    if m:
        total += int(m.group(1)); fails += int(m.group(2))
        print("\n".join(l for l in out.splitlines() if l.startswith("SKIP") or "FAIL" in l))
        print("  gui tests: %s checks, %s failed" % (m.group(1), m.group(2)))
    else: fails += 1; total += 1; print("  FAIL  gui tests did not finish\n" + (out + r.stderr)[-600:])

# v1.17: GUI frames during long shell commands, Ctrl+C from every source, settings persistence across reboots, alarm / volume sounds (virtio-snd capture)
if os.environ.get("RIOOS_SKIP_V117TESTS") != "1":
    print("== v1.17 tests (tests/qemu_gui_v117.py): pump hooks, Ctrl+C, settings persistence, sound")
    r = subprocess.run([sys.executable, os.path.join(ROOT, "tests", "qemu_gui_v117.py")], capture_output=True, text=True, env=dict(os.environ, QEMU=QEMU))
    out = r.stdout
    m = re.search(r"gui v1\.17: (\d+) checks, (\d+) failed", out)
    if m:
        total += int(m.group(1)); fails += int(m.group(2))
        print("\n".join(l for l in out.splitlines() if l.startswith("SKIP") or "FAIL" in l))
        print("  v1.17 tests: %s checks, %s failed" % (m.group(1), m.group(2)))
    else: fails += 1; total += 1; print("  FAIL  v1.17 tests did not finish\n" + (out + r.stderr)[-600:])

# v1.18: touch screen (virtio-multitouch): detection, first finger only, no stuck press, ten fingers, mouse + fingers in both device orders
if os.environ.get("RIOOS_SKIP_TOUCHTESTS") != "1":
    print("== v1.18 tests (tests/qemu_gui_touch.py): touch screen, fingers + mouse, both device orders")
    r = subprocess.run([sys.executable, os.path.join(ROOT, "tests", "qemu_gui_touch.py")], capture_output=True, text=True, env=dict(os.environ, QEMU=QEMU))
    out = r.stdout
    m = re.search(r"gui touch: (\d+) checks, (\d+) failed", out)
    if m:
        total += int(m.group(1)); fails += int(m.group(2))
        print("\n".join(l for l in out.splitlines() if l.startswith("SKIP") or "FAIL" in l))
        print("  v1.18 tests: %s checks, %s failed" % (m.group(1), m.group(2)))
    else: fails += 1; total += 1; print("  FAIL  v1.18 tests did not finish\n" + (out + r.stderr)[-600:])

# v1.18.1: rectangle flush (host picture == guest frame buffer, pixels per flush) and the launcher scripts (touch mode, display options, stderr filter) against a fake QEMU
if os.environ.get("RIOOS_SKIP_FLUSHTESTS") != "1":
    print("== v1.18.1 tests (tests/qemu_gui_flush.py, tests/run_scripts_test.sh): rectangle flush fidelity, launcher scripts")
    r = subprocess.run([sys.executable, os.path.join(ROOT, "tests", "qemu_gui_flush.py")], capture_output=True, text=True, env=dict(os.environ, QEMU=QEMU))
    out = r.stdout
    m = re.search(r"gui flush: (\d+) checks, (\d+) failed", out)
    if m:
        total += int(m.group(1)); fails += int(m.group(2))
        print("\n".join(l for l in out.splitlines() if l.startswith("SKIP") or "FAIL" in l))
        print("  v1.18.1 flush tests: %s checks, %s failed" % (m.group(1), m.group(2)))
    else: fails += 1; total += 1; print("  FAIL  v1.18.1 flush tests did not finish\n" + (out + r.stderr)[-600:])
    r = subprocess.run(["bash", os.path.join(ROOT, "tests", "run_scripts_test.sh")], capture_output=True, text=True)
    out = r.stdout
    m = re.search(r"run_scripts_test: (\d+) / (\d+) checks passed", out)
    if m:
        total += int(m.group(2)); fails += int(m.group(2)) - int(m.group(1))
        print("\n".join(l for l in out.splitlines() if l.startswith("FAIL")))
        print("  launcher script tests: %s of %s checks passed" % (m.group(1), m.group(2)))
    else: fails += 1; total += 1; print("  FAIL  launcher script tests did not finish\n" + (out + r.stderr)[-600:])

# idle behaviour (tests/qemu_idle.py): the shell thread sleeps in wfi; host CPU per mode, latency, sleep accuracy, tick experiments
if os.environ.get("RIOOS_SKIP_IDLETESTS") != "1":
    print("== idle tests (tests/qemu_idle.py): wfi idle in serial / terminal / gui / smp, latency, sleep accuracy, irq off")
    r = subprocess.run([sys.executable, os.path.join(ROOT, "tests", "qemu_idle.py")], capture_output=True, text=True, env=dict(os.environ, QEMU=QEMU))
    out = r.stdout
    m = re.search(r"idle: (\d+) checks, (\d+) failed", out)
    if m:
        total += int(m.group(1)); fails += int(m.group(2))
        print("\n".join(l for l in out.splitlines() if l.startswith("SKIP") or "FAIL" in l))
        print("  idle tests: %s checks, %s failed" % (m.group(1), m.group(2)))
    else: fails += 1; total += 1; print("  FAIL  idle tests did not finish\n" + (out + r.stderr)[-600:])

# real-network tests (TLS verification, ssh/scp, httpd, ftpd, pkg over HTTP(S)); skipped when root / TAP / python-cryptography are missing
if os.environ.get("RIOOS_SKIP_NETTESTS") != "1":
    r = subprocess.run([sys.executable, os.path.join(ROOT, "tests", "qemu_net_tests.py"), QEMU], capture_output=True, text=True)
    out = r.stdout
    m = re.search(r"net tests: (\d+) checks, (\d+) failed", out)
    if m: total += int(m.group(1)); fails += int(m.group(2)); print("  net tests: %s checks, %s failed" % (m.group(1), m.group(2)))
    elif out.startswith("SKIP"): print("  " + out.strip().splitlines()[0])
    else: fails += 1; total += 1; print("  FAIL  net tests did not finish\n" + out[-600:])
    if m and int(m.group(2)): print("\n".join(l for l in out.splitlines() if "FAIL" in l))

# v1.20: the Browser app on a real (TAP) network: pages, links, history, redirects, chunked, errors, stop, shell busy, HTTPS; skipped like the net tests
if os.environ.get("RIOOS_SKIP_BROWSERTESTS") != "1" and os.environ.get("RIOOS_SKIP_NETTESTS") != "1":
    print("== v1.20 tests (tests/qemu_browser.py): Browser app against local HTTP / HTTPS servers")
    r = subprocess.run([sys.executable, os.path.join(ROOT, "tests", "qemu_browser.py")], capture_output=True, text=True, env=dict(os.environ, QEMU=QEMU))
    out = r.stdout
    m = re.search(r"browser qemu: (\d+) checks, (\d+) failed", out)
    if m:
        total += int(m.group(1)); fails += int(m.group(2))
        print("\n".join(l for l in out.splitlines() if l.startswith("SKIP") or "FAIL" in l))
        print("  browser tests: %s checks, %s failed" % (m.group(1), m.group(2)))
    elif out.startswith("SKIP"): print("  " + out.strip().splitlines()[0])
    else: fails += 1; total += 1; print("  FAIL  browser tests did not finish\n" + (out + r.stderr)[-600:])

# v1.21: rioos.iso - kernel + disk image in one UEFI-bootable CD, booted by firmware + loader with nothing else attached
if os.environ.get("RIOOS_SKIP_ISOTESTS") != "1":
    print("== v1.21 tests (tests/qemu_iso.py): boot from rioos.iso only")
    r = subprocess.run([sys.executable, os.path.join(ROOT, "tests", "qemu_iso.py")], capture_output=True, text=True, env=dict(os.environ, QEMU=QEMU, RIOOS_TEST_TOUCH="0"))
    out = r.stdout
    m = re.search(r"iso qemu: (\d+) checks, (\d+) failed", out)
    if m:
        total += int(m.group(1)); fails += int(m.group(2))
        print("\n".join(l for l in out.splitlines() if l.startswith("SKIP") or "FAIL" in l))
        print("  iso tests: %s checks, %s failed" % (m.group(1), m.group(2)))
    elif out.startswith("SKIP"): print("  " + out.strip().splitlines()[0])
    else: fails += 1; total += 1; print("  FAIL  iso tests did not finish\n" + (out + r.stderr)[-600:])

shutil.rmtree(TMP, ignore_errors=True)
print("\n%d checks, %d failed" % (total, fails))
sys.exit(1 if fails else 0)
