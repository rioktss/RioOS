# MIT License
#
# Copyright (c) 2026 Rio okta kusuma
#
# Permission is hereby granted, free of charge, to any person obtaining a copy
# of this software and associated documentation files, to deal in the Software
# without restriction, including without limitation the rights to use, copy,
# modify, merge, publish, distribute, sublicense, and/or sell copies of the
# Software, and to permit persons to whom the Software is furnished to do so,
# subject to the following conditions:
#
# The above copyright notice and this permission notice shall be included in all
# copies or substantial portions of the Software.
#
# THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
# IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
# FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
# AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
# LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
# OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
# SOFTWARE.

"""RioOS v1.20.0 Browser on QEMU with a real (TAP bridged) network. The guest browses pages served by a local Python server
(HTTP) and tls_multi_server.py (HTTPS, TLS 1.3): links, back / forward, redirects, chunked bodies, 404 pages, big pages,
stop (Esc and the toolbar button), a busy shell, errors (no network, refused connection, DNS), non-HTML content, meta refresh,
file:/// pages, closing the app while a page loads. The page state is read through the shell (`display browser`,
`display browser text`, `display browser find`); input goes in as taps and key presses through QEMU (virtio tablet / keyboard).
needs: root, /dev/net/tun, python 'cryptography' (for tests/gen_pki.py), build/kernel.elf, storage/disk.img
usage: python3 tests/qemu_browser.py [session ...]       sessions: nonet main tls
Prints PASS/FAIL lines and a final 'browser qemu: N checks, M failed' line (exit 1 on any FAIL)."""
import http.server, os, re, select, shutil, socket, subprocess, sys, tempfile, threading, time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from qemu_gui_lib import Guest, ROOT  # noqa: E402

HOST = "10.0.2.2"
PORT = 8097
BASE = "http://%s:%d" % (HOST, PORT)
KERNEL = os.path.join(ROOT, "build", "kernel.elf")
SHOTS = os.environ.get("GUI_SHOTS") or tempfile.mkdtemp(prefix="rioos-browser-shots-")
os.makedirs(SHOTS, exist_ok=True)
ONLY = [a for a in sys.argv[1:] if a in ("main", "tls", "nonet")]
fails = 0
total = 0
procs = []
NET = ["-netdev", "dgram,id=n0,local.type=inet,local.host=127.0.0.1,local.port=7001,remote.type=inet,remote.host=127.0.0.1,remote.port=7002",
       "-device", "virtio-net-device,netdev=n0,mac=52:54:00:12:34:56"]
VX = 256                                                        # the 512 x 768 viewport inside the 1024 x 768 frame buffer
BROWSER_ICON = (685, 455)
BTN_BACK, BTN_FWD, BTN_HOME, BTN_RELOAD, FIELD = (VX + 23, 25), (VX + 61, 25), (VX + 99, 25), (VX + 489, 25), (VX + 290, 25)


def ok(name, cond, detail=""):
    global fails, total
    total += 1
    if cond: print("  PASS  %s" % name)
    else:
        fails += 1
        print("  FAIL  %s %s" % (name, str(detail)[-400:]))


def skip(msg):
    print("SKIP: " + msg)
    sys.exit(0)


# ---------------------------------------------------------------------------------------------------------------------------------
# the web server of the host: what the guest browser talks to
# ---------------------------------------------------------------------------------------------------------------------------------
LOG = []                    # (path, headers) of every request, in order
EVENTS = []                 # (name, time) server side events (a client that went away ...)
WWW = ""
LOCK = threading.Lock()

CHUNKS = [b"<html><head><ti", b"tle>Chunk Uji</title></head><body><h1>Potongan</h1><p>po", b"tongan satu, lalu potong", b"an dua &amp; tiga.</p>",
          b"<p><a href=\"/index.html\">KembaliIndex</a></p></body></html>"]


def index_html():
    links = [("/page2.html", "LinkDua"), ("/redir", "LinkRedir"), ("/chunked", "LinkChunk"), ("/missing", "LinkHilang"), ("/gone", "LinkKosong"),
             ("/big.html", "LinkBesar"), ("/slow", "LinkLambat"), ("/bin", "LinkBin"), ("/plain.txt", "LinkTeks"), ("/refresh.html", "LinkRefresh"),
             ("/loop", "LinkLoop"), ("/huge.html", "LinkRaksasa"), ("/closedelim", "LinkTutup"), ("#bawah", "LinkBawah")]
    body = "".join("<a href=\"%s\">%s</a><br>" % l for l in links)
    filler = "".join("<p>Baris isi nomor %d, supaya halaman cukup panjang untuk digulir ke bawah.</p>" % i for i in range(70))
    return ("<html><head><title>Beranda Uji</title></head><body><h1>Selamat datang</h1>"
            "<p>Paragraf awal dengan <b>tebal</b> dan <i>miring</i> &amp; entitas &copy;.</p><p>%s</p>%s<h2 id=\"bawah\">Bagian bawah</h2><p>Akhir halaman.</p></body></html>"
            % (body, filler)).encode()


INDEX = index_html()
INDEX_LINKS = INDEX.count(b"<a ")


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *a, **k): pass

    def reply(self, code, body, ctype="text/html; charset=utf-8", extra=()):
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        for k, v in extra: self.send_header(k, v)
        self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        path = self.path
        with LOCK: LOG.append((path, dict(self.headers)))
        try: self.route(path)
        except OSError: pass
        self.close_connection = True

    def route(self, path):
        if path in ("/", "/index.html"): return self.reply(200, INDEX)
        if path == "/page2.html":
            return self.reply(200, b"<html><head><title>Halaman Dua</title></head><body><h1>Dua</h1><p>Ini halaman kedua.</p><p><a href=\"/index.html\">LinkIndex</a></p></body></html>")
        if path == "/redir": return self.reply(302, b"", extra=[("Location", "/page2.html")])
        if path == "/loop": return self.reply(302, b"", extra=[("Location", "/loop")])
        if path == "/missing": return self.reply(404, b"<html><head><title>Hilang</title></head><body><h1>Tidak ada</h1><p>Berkas tidak ada di server.</p></body></html>")
        if path == "/gone": return self.reply(404, b"")
        if path == "/chunked":
            self.send_response(200); self.send_header("Content-Type", "text/html"); self.send_header("Transfer-Encoding", "chunked"); self.send_header("Connection", "close"); self.end_headers()
            for c in CHUNKS:
                self.wfile.write(b"%x;ext=1\r\n" % len(c) + c + b"\r\n"); self.wfile.flush(); time.sleep(0.15)
            self.wfile.write(b"0\r\nX-Trailer: 1\r\n\r\n"); self.wfile.flush()
            return
        if path == "/closedelim":
            self.send_response(200); self.send_header("Content-Type", "text/html"); self.send_header("Connection", "close"); self.end_headers()
            self.wfile.write(b"<html><head><title>Tanpa Panjang</title></head><body><p>badan sampai koneksi ditutup</p></body></html>")
            return
        if path == "/big.html":
            rows = "".join("<p>Baris besar nomor %d berisi kalimat yang agak panjang supaya terbungkus beberapa kali di layar.</p>\n" % i for i in range(4500))
            return self.reply(200, ("<html><head><title>Halaman Besar</title></head><body><h1>Besar</h1>%s<h2>Ujung</h2></body></html>" % rows).encode())
        if path == "/huge.html":
            row = b"<p>Baris raksasa untuk menguji batas ukuran badan halaman dua mebibyte, diulang terus.</p>\n"
            n = (3 << 20) // len(row)
            self.send_response(200); self.send_header("Content-Type", "text/html"); self.send_header("Content-Length", str(n * len(row) + 60)); self.send_header("Connection", "close"); self.end_headers()
            self.wfile.write(b"<html><head><title>Raksasa</title></head><body>\n")
            blk = row * 200
            left = n
            while left > 0:
                k = min(left, 200); self.wfile.write(blk[:k * len(row)]); left -= k
            self.wfile.write(b"</body></html>")
            return
        if path == "/slow":
            self.send_response(200); self.send_header("Content-Type", "text/html"); self.send_header("Content-Length", "100000"); self.send_header("Connection", "close"); self.end_headers()
            self.wfile.write(b"<html><head><title>Lambat</title></head><body><p>mulai</p>"); self.wfile.flush()
            end = time.time() + 40
            while time.time() < end:
                r, _, _ = select.select([self.connection], [], [], 0.3)
                if r:
                    try: d = self.connection.recv(1, socket.MSG_PEEK)
                    except OSError: d = b""
                    if d == b"":
                        with LOCK: EVENTS.append(("slow-closed", time.time()))
                        return
            return
        if path == "/bin": return self.reply(200, b"ABC\x00\x01\x02", "application/octet-stream")
        if path == "/plain.txt": return self.reply(200, b"teks biasa baris satu\nbaris dua <b>bukan tag</b>\n\tbaris tiga bertab\n", "text/plain; charset=utf-8")
        if path == "/refresh.html":
            return self.reply(200, b"<html><head><title>Segera Pindah</title><meta http-equiv=\"refresh\" content=\"1;url=/page2.html\"></head><body><p>akan pindah</p></body></html>")
        # everything else: files of the shared www directory (CA certificates, the HTTPS pages)
        f = os.path.join(WWW, path.lstrip("/").split("?")[0])
        if os.path.isfile(f) and ".." not in path:
            ctype = "text/html" if f.endswith(".html") else "application/octet-stream"
            return self.reply(200, open(f, "rb").read(), ctype)
        return self.reply(404, b"nope", "text/plain")


def reqs(path):
    with LOCK: return [h for p, h in LOG if p == path]


def req_paths():
    with LOCK: return [p for p, _ in LOG]


# ---------------------------------------------------------------------------------------------------------------------------------
# guest side helpers
# ---------------------------------------------------------------------------------------------------------------------------------
INFO_RE = re.compile(r"browser: url=(.*?) \| title=(.*?) \| status=(.*?) \| toast=(.*?) \| loading=(\d+) layout=(\d+) done=(\d+) limit=(\d+) lines=(\d+) links=(\d+) "
                     r"hist=(-?\d+)/(\d+) scroll=(-?\d+)/(-?\d+) editing=(\d+) refresh=(\d+)(?: job=(-?\d+) want=(\d+) owned=(\d+))?")
KEYS = ("url", "title", "status", "toast", "loading", "layout", "done", "limit", "lines", "links", "hi", "hn", "scroll", "smax", "editing", "refresh", "job", "want", "owned")


def info(g, wait=0.7, tries=6):
    """the state line of `display browser` (the shell answers after a running command / job, so it is read until it shows up)"""
    out = g.type("display browser", wait)
    for _ in range(tries):
        m = None
        for m_ in INFO_RE.finditer(out): m = m_
        if m:
            d = dict(zip(KEYS, m.groups()))
            for k in KEYS[4:]: d[k] = int(d[k]) if d[k] is not None else -1
            return d
        if "browser: not opened" in out: return {"url": "", "title": "", "status": "", "toast": "", "loading": 0, "layout": 0, "done": 0, "limit": 0, "lines": 0, "links": 0,
                                                 "hi": -1, "hn": 0, "scroll": 0, "smax": 0, "editing": 0, "refresh": 0, "unopened": 1}
        out += g.read(0.8)
    return None


def page_text(g, n=400):
    out = g.type("display browser text %d" % n, 1.4)
    out += g.read(0.6)
    lines = {}
    for m in re.finditer(r"browser line (\d+): (.*)", out.replace("\r", "")): lines[int(m.group(1))] = m.group(2)
    return [lines[i] for i in sorted(lines)]


def find(g, text):
    out = g.type("display browser find " + text, 0.9)
    m = re.search(r"browser find: (\d+) (\d+)", out)
    if not m:
        out += g.read(0.8); m = re.search(r"browser find: (\d+) (\d+)", out)
    return (int(m.group(1)), int(m.group(2))) if m else None


def wait_for(g, pred, timeout=30, poll=0.7):
    """poll `display browser` until pred(info) is true; returns (info, every toast seen on the way)"""
    end = time.time() + timeout
    toasts = []
    last = None
    while time.time() < end:
        i = info(g, poll)
        if i is None: continue
        last = i
        if i["toast"] and i["toast"] not in toasts: toasts.append(i["toast"])
        if pred(i): return i, toasts
    return last, toasts


def idle(i): return i["loading"] == 0 and i["layout"] == 0 and i["done"] == 1


def loaded(url_end=None, title=None):
    return lambda i: idle(i) and (url_end is None or i["url"].split("#")[0].endswith(url_end)) and (title is None or i["title"] == title)


def tap_link(g, text):
    p = find(g, text)
    if not p: return False
    g.tap(VX + p[0], p[1])
    return True


def back_to_index(g):
    g.tap(*BTN_BACK)
    i, _ = wait_for(g, loaded("/index.html"), 40)
    g.key("home"); time.sleep(0.7)                                # the history keeps the scroll position: the links are at the top
    return i


def navigate(g, url, settle=0.6):
    g.tap(*FIELD); time.sleep(0.7)
    g.text(url); g.key("ret"); time.sleep(settle)


def boot(extra_wait=2.0, **kw):
    g = Guest(display="gui", usernet=False, extra=NET, **kw)
    g.read(9)
    g.connect()
    time.sleep(extra_wait)
    g.drag(512, 720, 512, 150)                                   # unlock
    time.sleep(1.6)
    return g


def open_browser(g):
    g.tap(*BROWSER_ICON)
    time.sleep(2.4)


def dhcp(g):
    g.type("su", 1.5); g.type("123", 1.5)
    out = g.type("dhcp", 5.0)
    return "10.0.2.77" in out or "10.0.2.77" in g.read(3.0), out


def count_color(g, name, x0, y0, x1, y1, target, tol=18):
    w, h, px = g.shot(os.path.join(SHOTS, name + ".png"))
    n = 0
    for y in range(y0, y1, 2):
        row = (y * w + x0) * 3
        for x in range(x0, x1, 2):
            o = row + (x - x0) * 3
            if abs(px[o] - target[0]) <= tol and abs(px[o + 1] - target[1]) <= tol and abs(px[o + 2] - target[2]) <= tol: n += 1
    return n


def serial_clean(g, name):
    low = g.log.lower()
    bad = [w for w in ("panic", "data abort", "instruction abort", "unhandled exception", "synchronous exception", "stack smash") if w in low]
    ok("%s: no kernel fault on the serial console" % name, not bad, str(bad))


# ---------------------------------------------------------------------------------------------------------------------------------
def session_main():
    print("== main: HTTP pages, links, history, redirects, chunked, 404, big page, stop, errors, shell busy, file://, closing while loading")
    g = boot()
    try:
        i = info(g)
        ok("before the app is opened `display browser` says so", i is not None and i.get("unopened") == 1, i)
        open_browser(g)
        i, _ = wait_for(g, lambda i: i["done"] == 1, 15)
        ok("Browser icon opens the app on about:home", i is not None and i["url"] == "about:home" and i["links"] == 8, i)
        ok("home page has its lines", i is not None and i["lines"] >= 8, i)
        n_link = count_color(g, "m00_home", VX, 60, VX + 512, 700, (0x8A, 0xB4, 0xF8))
        ok("home page: link coloured pixels are on the screen (%d)" % n_link, n_link > 60)

        # --- network up
        got_ip, out = dhcp(g)
        ok("dhcp gets 10.0.2.77", got_ip, out[-200:])
        navigate(g, BASE + "/index.html")
        i, _ = wait_for(g, loaded("/index.html", "Beranda Uji"), 40)
        ok("a typed address loads the page (title Beranda Uji)", i is not None and i["title"] == "Beranda Uji" and i["url"] == BASE + "/index.html", i)
        ok("page: %d links as in the html" % INDEX_LINKS, i is not None and i["links"] == INDEX_LINKS, i)
        h0 = i["hi"] if i else 0
        ok("page: laid out lines and scrollable", i is not None and i["lines"] > 60 and i["smax"] > 500, i)
        h = (reqs("/index.html") or [{}])[-1]
        ok("request: Host header", h.get("Host") == "%s:%d" % (HOST, PORT), h)
        ok("request: User-Agent names RioOS", "RioOS" in h.get("User-Agent", ""), h)
        ok("request: Accept-Encoding identity, Connection close", h.get("Accept-Encoding") == "identity" and h.get("Connection") == "close", h)
        txt = page_text(g, 80)
        joined = "\n".join(txt)
        ok("text: heading, entity and styled words", "Selamat datang" in joined and "tebal" in joined and "miring" in joined and "&" in joined, joined[:300])
        ok("text: the link texts are there", all(w in joined for w in ("LinkDua", "LinkRedir", "LinkChunk", "LinkBawah")), joined[:500])
        n_link = count_color(g, "m01_index", VX, 60, VX + 512, 700, (0x8A, 0xB4, 0xF8))
        ok("screen: links drawn in the link colour (%d px)" % n_link, n_link > 150)

        # --- follow a link by tapping it
        ok("tap on LinkDua", tap_link(g, "LinkDua"))
        i, _ = wait_for(g, loaded("/page2.html", "Halaman Dua"), 30)
        ok("link: page 2 loaded (title, url)", i is not None and i["title"] == "Halaman Dua" and i["url"] == BASE + "/page2.html", i)
        ok("link: one entry more, at the end", i is not None and i["hi"] == h0 + 1 and i["hn"] == h0 + 2, (h0, i))
        ok("link: text of page 2", "Ini halaman kedua" in " ".join(page_text(g, 20)), page_text(g, 20))
        g.tap(*BTN_BACK)
        i, _ = wait_for(g, loaded("/index.html", "Beranda Uji"), 30)
        ok("back: index again, one step back in the history", i is not None and i["hi"] == h0 and i["hn"] == h0 + 2 and i["scroll"] == 0, (h0, i))
        g.tap(*BTN_FWD)
        i, _ = wait_for(g, loaded("/page2.html", "Halaman Dua"), 30)
        ok("forward: page 2 again", i is not None and i["hi"] == h0 + 1 and i["hn"] == h0 + 2, (h0, i))
        ok("tap on LinkIndex in page 2", tap_link(g, "LinkIndex"))
        i, _ = wait_for(g, loaded("/index.html", "Beranda Uji"), 30)
        ok("link back to the index: history grows", i is not None and i["hn"] == h0 + 3 and i["hi"] == h0 + 2, (h0, i))

        # --- scrolling and same-page anchors
        n0 = len(reqs("/index.html"))
        g.key("end"); time.sleep(0.9)
        i = info(g)
        ok("End key scrolls to the bottom", i is not None and i["smax"] > 0 and i["scroll"] == i["smax"], i)
        g.key("home"); time.sleep(0.9)
        g.key("pgdn"); time.sleep(0.9)
        i = info(g)
        ok("Page Down scrolls one page", i is not None and i["scroll"] > 300, i)
        g.key("home"); time.sleep(0.9)
        ok("tap on LinkBawah (fragment)", tap_link(g, "LinkBawah"))
        time.sleep(1.0)
        i = info(g)
        ok("fragment: url keeps #bawah, the page scrolled down", i is not None and i["url"].endswith("#bawah") and i["scroll"] > 300, i)
        ok("fragment: no new request", len(reqs("/index.html")) == n0, (n0, len(reqs("/index.html"))))
        g.key("home"); time.sleep(0.6)

        # --- redirect
        ok("tap on LinkRedir", tap_link(g, "LinkRedir"))
        i, _ = wait_for(g, loaded("/page2.html", "Halaman Dua"), 30)
        ok("redirect: ends on /page2.html with the new address", i is not None and i["url"] == BASE + "/page2.html", i)
        ok("redirect: server saw /redir and then /page2.html", "/redir" in req_paths() and req_paths().index("/redir") < len(req_paths()) - 1, req_paths())

        # --- chunked
        back_to_index(g)
        ok("tap on LinkChunk", tap_link(g, "LinkChunk"))
        i, _ = wait_for(g, loaded("/chunked", "Chunk Uji"), 30)
        t = " ".join(page_text(g, 30))
        ok("chunked: title and body joined across the chunk boundaries", i is not None and i["title"] == "Chunk Uji" and "potongan satu" in t and "potongan dua" in t and "& tiga" in t, (i, t))

        # --- 404 with a body, 404 without
        back_to_index(g)
        ok("tap on LinkHilang", tap_link(g, "LinkHilang"))
        i, toasts = wait_for(g, lambda i: idle(i) and i["url"].endswith("/missing"), 30, 0.5)
        t = " ".join(page_text(g, 30)).lower()
        ok("404 with a body: toast says HTTP 404", any("404" in x for x in toasts), toasts)
        ok("404 with a body: the body of the error page is shown", "tidak ada" in t, t)
        back_to_index(g)
        ok("tap on LinkKosong", tap_link(g, "LinkKosong"))
        i, toasts = wait_for(g, lambda i: idle(i) and i["url"].endswith("/gone"), 30, 0.5)
        t = " ".join(page_text(g, 30))
        ok("404 without a body: a message page naming the status", "404" in t, t)
        back_to_index(g)

        # --- body ended by closing the connection
        ok("tap on LinkTutup", tap_link(g, "LinkTutup"))
        i, _ = wait_for(g, loaded("/closedelim", "Tanpa Panjang"), 30)
        ok("body without length (ends when the server closes)", i is not None and i["title"] == "Tanpa Panjang" and "sampai koneksi ditutup" in " ".join(page_text(g, 10)), i)
        back_to_index(g)

        # --- redirect loop
        ok("tap on LinkLoop", tap_link(g, "LinkLoop"))
        i, _ = wait_for(g, lambda i: idle(i) and i["url"].endswith("/loop"), 60)
        t = " ".join(page_text(g, 30)).lower()
        ok("redirect loop: stops with an error page", "pengalihan" in t, t)
        ok("redirect loop: at most 9 requests were made", len(reqs("/loop")) <= 9, len(reqs("/loop")))
        back_to_index(g)

        # --- non HTML content
        ok("tap on LinkBin", tap_link(g, "LinkBin"))
        i, _ = wait_for(g, lambda i: idle(i) and i["url"].endswith("/bin"), 30)
        t = " ".join(page_text(g, 30)).lower()
        ok("binary content type: 'not supported' message", "tidak didukung" in t, t)
        back_to_index(g)
        ok("tap on LinkTeks", tap_link(g, "LinkTeks"))
        i, _ = wait_for(g, lambda i: idle(i) and i["url"].endswith("/plain.txt"), 30)
        txt = page_text(g, 30)
        j = "\n".join(txt)
        ok("text/plain shown as text (tags are not interpreted)", "teks biasa baris satu" in j and "<b>bukan tag</b>" in j and "baris tiga bertab" in j, j)
        back_to_index(g)

        # --- meta refresh
        ok("tap on LinkRefresh", tap_link(g, "LinkRefresh"))
        i, _ = wait_for(g, loaded("/page2.html", "Halaman Dua"), 30)
        ok("meta refresh: moved on to page 2 by itself", i is not None and i["url"] == BASE + "/page2.html", i)
        i = back_to_index(g)
        ok("meta refresh: back leads to the index (the refresh replaced its own entry)", i is not None and i["title"] == "Beranda Uji", i)

        # --- big page
        ok("tap on LinkBesar", tap_link(g, "LinkBesar"))
        i, _ = wait_for(g, loaded("/big.html", "Halaman Besar"), 150, 1.0)
        ok("big page (~500 KB) fully loaded and laid out", i is not None and i["lines"] > 4500 and i["limit"] == 0, i)
        g.key("end"); time.sleep(1.2)
        i = info(g)
        ok("big page: End scrolls to the very end", i is not None and i["smax"] > 100000 and i["scroll"] == i["smax"], i)
        t = " ".join(page_text(g, 5))
        g.key("home"); time.sleep(0.8)
        back_to_index(g)

        # --- stop: the Esc key, then the toolbar button. The job runs inside the shell: the serial console answers again only when it ended,
        #     so a stop shows as "answers soon after the key" (the server keeps the connection silent: a job nobody stops lasts ~15 s more)
        for how in ("esc", "button"):
            before = len([e for e in EVENTS if e[0] == "slow-closed"])
            i0 = info(g)
            ok("tap on LinkLambat (%s)" % how, tap_link(g, "LinkLambat"))
            t_tap = time.time()
            time.sleep(4.5)
            if how == "esc": g.key("esc")
            else: g.tap(*BTN_RELOAD)
            t_stop = time.time()
            i, _ = wait_for(g, lambda i: i["loading"] == 0, 30, 0.5)
            dt = time.time() - t_stop
            ok("slow page (%s): stopped, the shell answered %.1f s after the stop" % (how, dt), i is not None and i["loading"] == 0 and dt < 9, (dt, i))
            end = time.time() + 10
            while time.time() < end and len([e for e in EVENTS if e[0] == "slow-closed"]) <= before: time.sleep(0.2)
            ev = [e for e in EVENTS if e[0] == "slow-closed"]
            ok("slow page (%s): the guest closed the connection %.1f s after the stop" % (how, (ev[-1][1] - t_stop) if len(ev) > before else -1),
               len(ev) > before and ev[-1][1] - t_stop < 8, EVENTS)
            ok("slow page (%s): the old page is still there, no new history entry" % how, i is not None and i0 is not None and i["title"] == "Beranda Uji" and i["url"] == i0["url"] and i["hn"] == i0["hn"] and i["hi"] == i0["hi"], (i0, i))
            ok("slow page (%s): not stopped by a timeout (the request reached the server)" % how, len(reqs("/slow")) >= (1 if how == "esc" else 2), len(reqs("/slow")))
            i = info(g)
            if i and i["url"].endswith("/slow"): back_to_index(g)
            g.key("home"); time.sleep(0.6)

        # --- the address field: typed address, refused connection, DNS error, search
        navigate(g, "http://%s:8096/" % HOST)
        i, _ = wait_for(g, lambda i: idle(i) and ":8096" in i["url"], 40)
        t = " ".join(page_text(g, 30)).lower()
        ok("refused connection: message page", "menolak" in t or "koneksi" in t, t)
        navigate(g, "kata uji")
        i, _ = wait_for(g, lambda i: idle(i) and "duckduckgo" in i["url"], 60)
        ok("search words go to the search page address (q=kata+uji)", i is not None and "q=kata+uji" in i["url"], i)
        t = " ".join(page_text(g, 30)).lower()
        ok("DNS failure: message page", "nama" in t or "alamat" in t, t)
        navigate(g, "%s:%d/page2.html" % (HOST, PORT))                  # no scheme: http:// is assumed
        i, _ = wait_for(g, loaded("/page2.html", "Halaman Dua"), 40)
        ok("address without a scheme is read as http://", i is not None and i["url"] == BASE + "/page2.html", i)

        # --- keys typed while a command runs are executed afterwards (the shell used to hang in uart_getc with them queued)
        g.type("sleep 3", 0.3)
        os.write(g.fd, b"echo typeahead-ok\r")
        ok("type-ahead: a line typed during `sleep` runs afterwards", g.wait_for("echo typeahead-ok\r\r\ntypeahead-ok", 12), g.log[-300:])

        # --- the shell is busy: the page waits for it and then loads
        n0 = len(reqs("/index.html"))
        g.type("sleep 24", 0.4)
        t_busy = time.time()
        navigate(g, BASE + "/index.html", 0.3)
        time.sleep(3.0)
        ok("busy shell: nothing is requested while the shell runs a command", len(reqs("/index.html")) == n0 and time.time() - t_busy < 22, (n0, len(reqs("/index.html"))))
        i, _ = wait_for(g, loaded("/index.html", "Beranda Uji"), 70)
        ok("busy shell: the page loads as soon as the shell is free", i is not None and i["title"] == "Beranda Uji" and len(reqs("/index.html")) == n0 + 1, (i, n0, len(reqs("/index.html"))))
        ok("busy shell: that was after the command ended", time.time() - t_busy > 23, time.time() - t_busy)

        # --- a 3 MiB page: cut at the body limit
        navigate(g, BASE + "/index.html")
        wait_for(g, loaded("/index.html"), 40)
        ok("tap on LinkRaksasa", tap_link(g, "LinkRaksasa"))
        i, toasts = wait_for(g, lambda i: idle(i) and i["url"].endswith("/huge.html"), 240, 1.0)
        ok("3 MiB page: cut at the body limit (toast), still usable", i is not None and any("dipotong" in x for x in toasts) and i["lines"] > 10000, (i, toasts))
        g.key("end"); time.sleep(1.5)
        i = info(g)
        ok("3 MiB page: scrolls to the end", i is not None and i["scroll"] == i["smax"] and i["smax"] > 0, i)
        g.key("home"); time.sleep(0.5)

        # --- closing the app while a page is loading
        navigate(g, BASE + "/index.html")
        wait_for(g, loaded("/index.html"), 40)
        g.key("home"); time.sleep(0.6)
        before = len([e for e in EVENTS if e[0] == "slow-closed"])
        ok("tap on LinkLambat (close test)", tap_link(g, "LinkLambat"))
        time.sleep(4.0)
        t_close = time.time()
        g.drag(512, 765, 512, 300, steps=8); time.sleep(1.6)           # home gesture: the app goes away with the job running
        os.write(g.fd, b"echo alive-after-close\r")
        ok("closing while loading: the shell answers again at once (%.1f s)" % (time.time() - t_close), g.wait_for("alive-after-close", 20) and time.time() - t_close < 14, g.log[-300:])
        end = time.time() + 10
        while time.time() < end and len([e for e in EVENTS if e[0] == "slow-closed"]) <= before: time.sleep(0.2)
        ev = [e for e in EVENTS if e[0] == "slow-closed"]
        ok("closing while loading: the connection is closed", len(ev) > before and ev[-1][1] - t_close < 12, EVENTS)
        n_tile = count_color(g, "m09_home_again", VX, 100, VX + 512, 700, (0x00, 0x89, 0x7B), 12)
        ok("closing while loading: back on the home screen (Browser tile visible: %d px)" % n_tile, n_tile > 100)
        open_browser(g)
        i, _ = wait_for(g, lambda i: i["done"] == 1, 15)
        ok("the app opens again afterwards and shows a page, nothing loading", i is not None and i["lines"] > 0 and i["loading"] == 0 and i["want"] <= 0, i)
        navigate(g, BASE + "/page2.html")
        i, _ = wait_for(g, loaded("/page2.html", "Halaman Dua"), 40)
        ok("a new page loads after the aborted one", i is not None and i["title"] == "Halaman Dua", i)
        st = g.type("display status", 1.5)
        ok("display status still works and the GUI is running", "GUI          : running" in st, st[-300:])
        serial_clean(g, "main")
    finally:
        g.close()


# ---------------------------------------------------------------------------------------------------------------------------------
def session_nonet():
    print("== nonet: a guest without a network card: about: pages, file:///, the error page that asks for dhcp")
    g = Guest(display="gui", usernet=False)
    try:
        g.read(9); g.connect(); time.sleep(2.0)
        g.drag(512, 720, 512, 150); time.sleep(1.6)
        open_browser(g)
        i, _ = wait_for(g, lambda i: i["done"] == 1, 15)
        ok("home page: 8 links", i is not None and i["url"] == "about:home" and i["links"] == 8, i)
        navigate(g, BASE + "/index.html")
        i, _ = wait_for(g, lambda i: idle(i) and "10.0.2.2" in i["url"], 25)
        t = " ".join(page_text(g, 60)).lower()
        ok("no network: an error page that tells to run dhcp", i is not None and "dhcp" in t, t[-300:])
        ok("no network: the address stays, nothing is loading", i is not None and i["url"].startswith(BASE) and i["loading"] == 0 and i["want"] <= 0, i)
        navigate(g, "about:help")
        i, _ = wait_for(g, lambda i: idle(i) and i["url"] == "about:help", 20)
        t = " ".join(page_text(g, 60))
        ok("about:help is a page with text", i is not None and i["lines"] > 8 and "TLS 1.3" in t, (i, t[:200]))
        navigate(g, "file:///")
        i, _ = wait_for(g, lambda i: idle(i) and i["url"].startswith("file:///"), 30)
        t = " ".join(page_text(g, 40))
        ok("file:/// lists the directory with links", i is not None and i["links"] >= 3 and "home" in t.lower(), (i, t))
        if tap_link(g, "home"):
            i, _ = wait_for(g, lambda i: idle(i) and i["url"].startswith("file:///home"), 20)
            ok("tap on a folder opens it", i is not None and i["url"].startswith("file:///home"), i)
        navigate(g, "file:///no/such/folder")
        i, _ = wait_for(g, lambda i: idle(i) and "no/such" in i["url"], 30)
        t = " ".join(page_text(g, 30)).lower()
        ok("file:// missing folder: message page", "tidak" in t, t)
        navigate(g, "http://10.0.2.2:%d/" % PORT)
        i, _ = wait_for(g, lambda i: idle(i) and "10.0.2.2" in i["url"], 25)
        g.tap(*BTN_BACK)
        i, _ = wait_for(g, lambda i: idle(i) and i["url"].startswith("file:///no/such"), 20)
        ok("back works over message pages", i is not None and "no/such" in i["url"], i)
        g.tap(*BTN_HOME)
        i, _ = wait_for(g, lambda i: idle(i) and i["url"] == "about:home", 20)
        ok("home button leads to about:home", i is not None and i["url"] == "about:home" and i["links"] == 8, i)
        serial_clean(g, "nonet")
    finally:
        g.close()


# ---------------------------------------------------------------------------------------------------------------------------------
def session_tls():
    print("== tls: https pages with certificate checking (TLS 1.3 server of tests/tls_multi_server.py)")
    g = boot()
    try:
        got_ip, out = dhcp(g)
        ok("dhcp gets 10.0.2.77", got_ip, out[-200:])
        out = g.type("wget %s/rsa_root.pem rsa_root.pem" % BASE, 4.0)
        open_browser(g)
        wait_for(g, lambda i: i["done"] == 1, 15)
        S = "https://%s:18441" % HOST
        navigate(g, S + "/https_index.html")
        i, _ = wait_for(g, lambda i: idle(i) and ":18441" in i["url"], 60)
        t = " ".join(page_text(g, 30)).lower()
        ok("https: a CA that is not trusted is refused with a TLS message", i is not None and ("tls" in t or "sertifikat" in t) and "aman uji" not in t, (i, t))
        ok("https: the page of the refused server is not shown", i is not None and i["title"] != "Aman Uji", i)
        out = g.type("certs add rsa_root.pem", 3.0)
        ok("certs add accepts the test root", "added 1 certificate" in out, out[-200:])
        g.tap(*BTN_RELOAD)
        i, _ = wait_for(g, loaded("/https_index.html", "Aman Uji"), 60)
        ok("https: after certs add the page loads (title Aman Uji)", i is not None and i["title"] == "Aman Uji" and i["url"] == S + "/https_index.html", i)
        t = " ".join(page_text(g, 30))
        ok("https: text of the page", "Halaman aman" in t, t)
        ok("https: tap on LinkAman", tap_link(g, "LinkAman"))
        i, _ = wait_for(g, lambda i: idle(i) and i["url"].endswith("/hello.txt"), 40)
        t = " ".join(page_text(g, 10))
        ok("https: relative link keeps scheme and port, text/plain shown", i is not None and i["url"] == S + "/hello.txt" and "secure hello" in t, (i, t))
        g.tap(*BTN_BACK)
        i, _ = wait_for(g, loaded("/https_index.html", "Aman Uji"), 40)
        ok("https: back works", i is not None and i["title"] == "Aman Uji", i)
        navigate(g, "https://%s:18449/hello.txt" % HOST)                   # self signed
        i, _ = wait_for(g, lambda i: idle(i) and ":18449" in i["url"], 60)
        t = " ".join(page_text(g, 30)).lower()
        ok("https: self-signed server refused", "secure hello" not in t and ("tls" in t or "sertifikat" in t), t)
        navigate(g, "https://%s:18447/hello.txt" % HOST)                   # expired
        i, _ = wait_for(g, lambda i: idle(i) and ":18447" in i["url"], 60)
        t = " ".join(page_text(g, 30)).lower()
        ok("https: expired certificate refused", "secure hello" not in t and ("tls" in t or "sertifikat" in t), t)
        navigate(g, "https://%s:%d/" % (HOST, PORT))                       # TLS to a plain HTTP port
        i, _ = wait_for(g, lambda i: idle(i) and ":%d" % PORT in i["url"], 60)
        t = " ".join(page_text(g, 30)).lower()
        ok("https to a plain http port: an error page, no crash", i is not None and "selamat datang" not in t, t)
        navigate(g, S + "/https_index.html")
        i, _ = wait_for(g, loaded("/https_index.html", "Aman Uji"), 60)
        ok("https: loads again after the failures", i is not None and i["title"] == "Aman Uji", i)
        serial_clean(g, "tls")
    finally:
        g.close()


# ---------------------------------------------------------------------------------------------------------------------------------
def setup():
    """TAP bridge, HTTPS server and the HTTP server of the host; returns the function that stops them"""
    global WWW
    tmp = tempfile.mkdtemp(prefix="rioos-browser-")
    pki = os.path.join(tmp, "pki"); WWW = os.path.join(tmp, "www"); os.makedirs(WWW)
    subprocess.check_call([sys.executable, os.path.join(ROOT, "tests", "gen_pki.py"), pki], stdout=subprocess.DEVNULL)
    for t in ("rsa", "other", "expired"): shutil.copy("%s/%s_root.pem" % (pki, t), WWW)
    open(os.path.join(WWW, "hello.txt"), "w").write("secure hello\n")
    open(os.path.join(WWW, "https_index.html"), "w").write("<html><head><title>Aman Uji</title></head><body><h1>Aman</h1><p>Halaman aman lewat TLS 1.3.</p>"
                                                       "<p><a href=\"hello.txt\">LinkAman</a></p></body></html>")
    bridge = subprocess.Popen([sys.executable, os.path.join(ROOT, "tests", "qemu_tap_bridge.py")], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL); procs.append(bridge)
    time.sleep(1.5)
    if bridge.poll() is not None: skip("cannot create the TAP bridge")
    procs.append(subprocess.Popen([sys.executable, os.path.join(ROOT, "tests", "tls_multi_server.py"), pki, WWW], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL))
    srv = http.server.ThreadingHTTPServer((HOST, PORT), Handler)
    srv.daemon_threads = True
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    time.sleep(3)

    def stop():
        srv.shutdown()
        for p in procs:
            try: p.kill()
            except Exception: pass
    return stop


def main():
    if os.geteuid() != 0 or not os.path.exists("/dev/net/tun"): skip("needs root and /dev/net/tun")
    try: import cryptography  # noqa: F401
    except ImportError: skip("python 'cryptography' missing")
    if not os.path.exists(KERNEL) or not os.path.exists(os.path.join(ROOT, "storage", "disk.img")): skip("build first")
    stop = setup()
    try:
        for name, fn in (("nonet", session_nonet), ("main", session_main), ("tls", session_tls)):
            if ONLY and name not in ONLY: continue
            fn()
    finally:
        stop()
    print("browser qemu: %d checks, %d failed   (screenshots: %s)" % (total, fails, SHOTS))
    sys.exit(1 if fails else 0)


if __name__ == "__main__":
    main()
