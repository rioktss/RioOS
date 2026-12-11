/*
 * MIT License
 *
 * Copyright (c) 2026 Rio okta kusuma
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files, to deal in the Software
 * without restriction, including without limitation the rights to use, copy,
 * modify, merge, publish, distribute, sublicense, and/or sell copies of the
 * Software, and to permit persons to whom the Software is furnished to do so,
 * subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */
#include "gui/ui.h"
#include "gui/assets.h"
#include "gui/platform.h"
#include "gui/internal.h"
#include "web.h"

/*
 * Browser app: a small web browser for text. It opens http:// and https:// pages (HTTP/1.1, TLS 1.3 with certificate checks), local
 * files (file:///), and its own pages (about:home, about:help, error pages). The page is read by the web engine (gui/web, shared with the
 * host tests) into styled lines of text: headings, paragraphs, lists, quotes, preformatted blocks, tables as rows, rules and links. There is
 * no CSS, no script, no image, no form and no cookie. The window shows the layout while it is still being made, a page at a time slice per
 * GUI frame, so a big page never freezes the screen.
 *
 *   toolbar     y 0..50      back, forward, home, the address field (title and address; touch it to type; Enter opens, a text with
 *                            spaces is searched), reload / stop
 *   page        y 51..768    drag or wheel to scroll, tap a link to follow it, Space / PgDn / arrows from a keyboard
 *
 * The network is never touched inside a GUI frame: plat_web_start queues the fetch, the kernel runs it at the shell's idle point (see
 * include/web_job.h), and this app polls plat_web_state from its tick. History keeps the scroll position of every page.
 */

namespace gui {

namespace
{
#define VWQ (512 * 64)

const Color C_WIN = 0xFF1A1A1Au;
const Color C_BG = 0xFF101314u;
const Color C_CARD = 0xFF1E2023u;
const Color C_FIELD_ON = 0xFF2A2D31u;
const Color C_ACC = 0xFFA8C7FAu;
const Color C_TEXT = 0xFFE3E3E3u;
const Color C_WHITE = 0xFFFFFFFFu;
const Color C_MUTED = 0xFF8A918Fu;
const Color C_DIM = 0xFF5F6368u;
const Color C_HICON = 0xFFC4C7C5u;
const Color C_LINK = 0xFF8AB4F8u;
const Color C_RULE = 0xFF3C4043u;
const Color C_QUOTE = 0xFF5F6368u;
const Color C_TOAST = 0xFF303336u;
const Color C_PROG = 0xFF8AB4F8u;
const Color C_HTTP = 0xFFFDD663u;
const Color C_HTTPS = 0xFF81C995u;

/* geometry (viewport px) */
constexpr int TB_H = 50;
constexpr int PAGE_Y = TB_H + 1;
constexpr int PAGE_H = 768 - PAGE_Y;
constexpr int PAD_BOTTOM = 64;
constexpr int MARGIN = 12;
constexpr int FIELD_X = 122, FIELD_Y = 8, FIELD_W = 344, FIELD_H = 34;
constexpr int BTN_BACK_X = 23, BTN_FWD_X = 61, BTN_HOME_X = 99, BTN_RELOAD_X = 489, BTN_Y = 25;
constexpr int TAP_TOL = 5;

constexpr int HIST_MAX = 24;
constexpr int BODY_MAX = 2 << 20;
constexpr int LAYOUT_SLICE_MS = 6;
constexpr int TOAST_MS = 2400;
constexpr int REFRESH_CHAIN_MAX = 3;

enum { H_NONE = 0, H_BACK, H_FWD, H_HOME, H_FIELD, H_RELOAD, H_PAGE };
enum { NAV_PUSH = 0, NAV_HIST, NAV_RELOAD, NAV_REPLACE };
enum { KIND_HTML = 0, KIND_TEXT = 1 };

struct HistEntry
{
    char url[web::URL_MAX];
    int scroll;                                  /* Q6 */
};

struct Nav
{
    char url[web::URL_MAX];
    int mode;
    int hist;
    int scroll;                                  /* Q6, -1: none */
};

/* ---- state ---------------------------------------------------------------------------------------------------------------- */
HistEntry s_hist[HIST_MAX];
int s_hn, s_hi;
char s_url[web::URL_MAX];                        /* the page that is shown */
char s_title[96];
web::Doc* s_doc;
uint8_t* s_body;
int s_body_len;
Scroller s_sc;
TextField s_tf;
int s_edit, s_sel_all, s_caret_on;
uint32_t s_caret_t;

Nav s_nav;                                       /* the navigation in progress */
int s_want;                                      /* the job is not started yet */
int s_job_owned;                                 /* a job of ours is queued / running */
int s_gen, s_job_gen;                            /* a navigation or a stop bumps s_gen; a job of an older one is dropped */
uint32_t s_job_t0;
int s_layout_on;                                 /* the page is still being laid out */
int s_loading;
int s_prog, s_prog_target;                       /* per mille */
uint32_t s_prog_t;
int s_restore;                                   /* Q6 scroll to restore once the page is long enough, -1 none */
char s_anchor[96];
int s_anchor_pending;
uint32_t s_refresh_at;
char s_refresh_url[web::URL_MAX];
int s_refresh_chain;

int s_press, s_press_in, s_press_link = -1;
char s_toast[72];
int s_toast_on;
uint32_t s_toast_t;
int s_inited;

/* ---- text helpers ---------------------------------------------------------------------------------------------------------- */
Color alpha(Color c, int a256) { return color_scale(c, (uint32_t)clampi(a256, 0, 255)); }

int font_of(int style)
{
    switch (style)
    {
    case web::WS_BOLD: return F700_19;
    case web::WS_H1: return F700_36;
    case web::WS_H2: return F700_22;
    case web::WS_H3: return F700_19;
    case web::WS_MONO: return F_MONO;
    case web::WS_SMALL: return F400_14;
    default: return F400_18;
    }
}

int style_lh(int style)
{
    int lh = ui_line_height(font_of(style), FF_ROBOTO);
    return style == web::WS_MONO ? lh : lh + lh / 5;
}

int w_measure(void*, int style, const char* s, int len)
{
    char buf[264];
    int total = 0;
    int font = font_of(style);
    while (len > 0)
    {
        int n = len > 256 ? 256 : len;
        if (n < len)
            while (n > 1 && ((unsigned char)s[n] & 0xC0) == 0x80) --n;
        for (int i = 0; i < n; ++i) buf[i] = s[i];
        buf[n] = 0;
        total += ui_text_width(font, buf, 0);
        s += n;
        len -= n;
    }
    return total;
}

void w_metrics(void*, int style, int* lh, int* base)
{
    int h = style_lh(style);
    *lh = h;
    *base = ui_baseline(font_get(font_of(style)), FF_ROBOTO, 0, h);
}

uint32_t w_now(void*) { return plat_busy_ms(); }

web::LayoutEnv make_env()
{
    web::LayoutEnv e;
    e.ctx = 0;
    e.width = VWQ;
    e.margin = MARGIN * 64;
    e.measure = w_measure;
    e.metrics = w_metrics;
    e.now = w_now;
    return e;
}

int slen(const char* s) { return ui_len(s); }

/* a growing text for the pages the app makes itself */
struct Sb
{
    char* p;
    int n, cap;
};

int sb_init(Sb* b, int cap)
{
    b->p = (char*)plat_alloc((unsigned long)cap + 1);
    b->n = 0;
    b->cap = b->p ? cap : 0;
    return b->p != 0;
}

void sb_addn(Sb* b, const char* s, int len)
{
    for (int i = 0; i < len && b->n < b->cap; ++i) b->p[b->n++] = s[i];
}

void sb_add(Sb* b, const char* s) { sb_addn(b, s, slen(s)); }

void sb_esc(Sb* b, const char* s)
{
    for (; *s; ++s)
    {
        if (*s == '&') sb_add(b, "&amp;");
        else if (*s == '<') sb_add(b, "&lt;");
        else if (*s == '>') sb_add(b, "&gt;");
        else if (*s == '"') sb_add(b, "&quot;");
        else sb_addn(b, s, 1);
    }
}

/* a file name or path for an address: everything that could end or split it is written as %XX */
void sb_path_enc(Sb* b, const char* s)
{
    static const char hex[] = "0123456789ABCDEF";
    for (; *s; ++s)
    {
        unsigned char c = (unsigned char)*s;
        int plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_' || c == '~' ||
                    c == '/';
        if (plain) sb_addn(b, s, 1);
        else
        {
            char t[3] = {'%', hex[c >> 4], hex[c & 15]};
            sb_addn(b, t, 3);
        }
    }
}

void sb_num(Sb* b, uint64_t v)
{
    char t[24];
    int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 23)
    {
        t[n++] = (char)('0' + (int)(v % 10));
        v /= 10;
    }
    while (n > 0) sb_addn(b, &t[--n], 1);
}

void fmt_size(char* out, int cap, uint64_t v)
{
    out[0] = 0;
    if (v < 1024)
    {
        ui_append_int(out, cap, (int)v, 0);
        ui_append(out, cap, " B");
        return;
    }
    const char* unit = " KB";
    uint64_t whole = v / 1024, rest = (v % 1024) * 10 / 1024;
    if (whole >= 1024)
    {
        unit = " MB";
        rest = (whole % 1024) * 10 / 1024;
        whole /= 1024;
    }
    ui_append_int(out, cap, (int)whole, 0);
    ui_append(out, cap, ".");
    ui_append_int(out, cap, (int)rest, 0);
    ui_append(out, cap, unit);
}

void show_toast(const char* msg)
{
    ui_copy(s_toast, (int)sizeof(s_toast), msg);
    s_toast_on = 1;
    s_toast_t = gui_now();
    app_invalidate(rect_make(0, 690, 512, 54));
}

Rect field_rect() { return rect_make(FIELD_X, FIELD_Y, FIELD_W, FIELD_H); }
Rect page_rect() { return rect_make(0, PAGE_Y, 512, PAGE_H); }
Rect toolbar_rect() { return rect_make(0, 0, 512, PAGE_Y + 3); }

void inv_page() { app_invalidate(page_rect()); }
void inv_toolbar() { app_invalidate(toolbar_rect()); }

/* ---- documents ---------------------------------------------------------------------------------------------------------------- */
void free_doc()
{
    if (s_doc) web::doc_free(s_doc);
    s_doc = 0;
    if (s_body) plat_free(s_body);
    s_body = 0;
    s_body_len = 0;
    s_layout_on = 0;
}

int doc_total_q6() { return s_doc ? web::doc_height(s_doc) : 0; }

void update_scroll_max()
{
    int total = doc_total_q6() + PAD_BOTTOM * 64;
    scroller_set_max(&s_sc, total - PAGE_H * 64);
}

int scroll_to(int y_q6)
{
    int np = clampi(y_q6, 0, s_sc.max);
    s_sc.vel = 0;
    if (np == s_sc.pos) return 0;
    s_sc.pos = np;
    inv_page();
    return 1;
}

int is_http(const char* url) { return url[0] == 'h' && url[1] == 't' && url[2] == 't' && url[3] == 'p'; }

/* what the address line shows: https:// is left out, http:// stays (it is the warning) */
void display_url(char* out, int cap)
{
    const char* u = s_url;
    if (u[0] == 'h' && u[1] == 't' && u[2] == 't' && u[3] == 'p' && u[4] == 's' && u[5] == ':' && u[6] == '/' && u[7] == '/') u += 8;
    ui_copy(out, cap, u);
}

void display_title(char* out, int cap)
{
    if (s_title[0])
    {
        ui_copy(out, cap, s_title);
        return;
    }
    if (ui_eq(s_url, "about:home")) ui_copy(out, cap, "Beranda");
    else if (ui_eq(s_url, "about:help")) ui_copy(out, cap, "Bantuan");
    else
    {
        web::Url u;
        if (s_url[0] && web::url_parse(s_url, &u) == 0 && u.host[0]) ui_copy(out, cap, u.host);
        else if (s_url[0]) ui_copy(out, cap, s_url);
        else ui_copy(out, cap, "Browser");
    }
}

/* ---- pages the app makes itself ----------------------------------------------------------------------------------------------- */
const char* k_home_html =
    "<h1>Browser</h1>"
    "<p>Peramban teks yang sederhana untuk RioOS. Ketik alamat atau kata pencarian di kolom atas, atau pilih salah satu di bawah.</p>"
    "<h3>Coba buka</h3>"
    "<ul>"
    "<li><a href=\"https://example.com/\">example.com</a> &ndash; halaman contoh yang kecil</li>"
    "<li><a href=\"http://info.cern.ch/\">info.cern.ch</a> &ndash; situs web pertama (HTTP biasa)</li>"
    "<li><a href=\"https://text.npr.org/\">text.npr.org</a> &ndash; berita dalam bentuk teks</li>"
    "<li><a href=\"https://lite.cnn.com/\">lite.cnn.com</a> &ndash; berita ringan</li>"
    "<li><a href=\"https://news.ycombinator.com/\">news.ycombinator.com</a></li>"
    "<li><a href=\"https://lite.duckduckgo.com/lite/\">lite.duckduckgo.com</a> &ndash; pencarian</li>"
    "</ul>"
    "<h3>Di perangkat ini</h3>"
    "<ul>"
    "<li><a href=\"file:///\">file:///</a> &ndash; berkas RioOS</li>"
    "<li><a href=\"about:help\">about:help</a> &ndash; bantuan dan batasan</li>"
    "</ul>"
    "<hr><p><small>Perlu jaringan? Buka Terminal dan jalankan <code>dhcp</code>.</small></p>";

const char* k_help_html =
    "<h1>Bantuan</h1>"
    "<h3>Memakai</h3>"
    "<ul>"
    "<li>Sentuh kolom alamat untuk mengetik. Enter membuka alamatnya; teks dengan spasi dicari di DuckDuckGo.</li>"
    "<li>Geser untuk menggulir, ketuk tautan untuk membukanya. Panah, PgUp, PgDn, Home, End dan Spasi dari keyboard juga bisa.</li>"
    "<li>Tombol panah kiri / kanan: mundur dan maju (posisi gulir halaman diingat). Tombol rumah: beranda. Tombol kanan: muat ulang, atau hentikan saat memuat.</li>"
    "</ul>"
    "<h3>Yang didukung</h3>"
    "<ul>"
    "<li>http:// dan https:// (HTTP/1.1, TLS 1.3 dengan pemeriksaan sertifikat), pengalihan, file:///, about:</li>"
    "<li>Judul, paragraf, daftar, kutipan, blok kode, tabel (sel sejajar satu baris), garis, tautan dan jangkar (#bagian)</li>"
    "<li>UTF-8 dan windows-1252 / ISO-8859-1; huruf di luar font diganti ?</li>"
    "</ul>"
    "<h3>Yang tidak ada</h3>"
    "<ul>"
    "<li>Tanpa CSS, JavaScript, gambar (teks alt ditampilkan), formulir, cookie, dan unduhan</li>"
    "<li>Tanpa kompresi (gzip) dan tanpa TLS 1.2; situs yang mewajibkannya akan gagal dibuka</li>"
    "<li>Halaman dibatasi sekitar 2 MiB</li>"
    "</ul>"
    "<h3>Sertifikat</h3>"
    "<p>Server dipercaya bila sertifikatnya dikeluarkan CA di <code>/etc/ssl/certs.pem</code>. Tambahkan CA sendiri di Terminal dengan <code>certs add berkas.pem</code> (perlu root).</p>"
    "<hr><p><a href=\"about:home\">Ke beranda</a></p>";

const char* status_name(int st)
{
    switch (st)
    {
    case 400: return "Permintaan salah";
    case 401: return "Perlu login";
    case 403: return "Dilarang";
    case 404: return "Tidak ditemukan";
    case 405: return "Metode tidak boleh";
    case 408: return "Waktu habis";
    case 410: return "Sudah dihapus";
    case 429: return "Terlalu banyak permintaan";
    case 500: return "Galat server";
    case 502: return "Gateway buruk";
    case 503: return "Layanan tidak tersedia";
    case 504: return "Gateway habis waktu";
    default: return "";
    }
}

const char* error_hint(int code)
{
    switch (code)
    {
    case web::E_NONET: return "Jaringan belum siap. Buka Terminal dan jalankan dhcp, lalu muat ulang.";
    case web::E_RESOLVE: return "Periksa ejaan alamatnya dan pengaturan DNS.";
    case web::E_CONNECT: return "Server menolak sambungan atau tidak menjawab. Periksa alamat dan port.";
    case web::E_TLS: return "Jabat tangan TLS atau pemeriksaan sertifikat gagal. Browser hanya mendukung TLS 1.3; CA tambahan bisa dipasang dengan certs add.";
    case web::E_TIMEOUT: return "Server berhenti menjawab. Coba muat ulang.";
    case web::E_ENCODING: return "Server mengirim data terkompresi; browser ini belum bisa membukanya.";
    default: return "Coba muat ulang dengan tombol di kanan atas.";
    }
}

/* ---- loading a document into the window ------------------------------------------------------------------------------------------- */
void remember_scroll()
{
    if (s_hn > 0 && s_hi >= 0 && s_hi < s_hn) s_hist[s_hi].scroll = s_sc.pos;
}

void clear_refresh()
{
    s_refresh_at = 0;
    s_refresh_url[0] = 0;
}

void history_commit(const char* url, int mode, int hist)
{
    if (mode == NAV_HIST && hist >= 0 && hist < s_hn)
    {
        s_hi = hist;
        ui_copy(s_hist[s_hi].url, (int)sizeof(s_hist[s_hi].url), url);
        return;
    }
    if ((mode == NAV_RELOAD || mode == NAV_REPLACE) && s_hn > 0)
    {
        ui_copy(s_hist[s_hi].url, (int)sizeof(s_hist[s_hi].url), url);
        return;
    }
    s_hn = s_hi + 1 < s_hn ? s_hi + 1 : s_hn;               /* what was forward of the current page is dropped */
    if (s_hn == 0) s_hi = -1;
    if (s_hn >= HIST_MAX)
    {
        for (int i = 1; i < s_hn; ++i) s_hist[i - 1] = s_hist[i];
        --s_hn;
    }
    s_hi = s_hn++;
    ui_copy(s_hist[s_hi].url, (int)sizeof(s_hist[s_hi].url), url);
    s_hist[s_hi].scroll = 0;
}

/* takes the body (a plat_alloc'ed buffer with a spare zero byte after len); 0 on success */
int show_page(const char* final_url, int mode, int hist, int scroll, int kind, uint8_t* body, int len, const char* charset, const char* base)
{
    free_doc();
    web::LayoutEnv env = make_env();
    web::Doc* d = web::doc_new(&env);
    if (!d)
    {
        plat_free(body);
        return -1;
    }
    s_doc = d;
    s_body = body;
    s_body_len = len;
    if (kind == KIND_TEXT) web::doc_begin_text(d, body, len, charset ? charset : "");
    else web::doc_begin_html(d, body, len, charset ? charset : "", base ? base : final_url);
    history_commit(final_url, mode, hist);
    ui_copy(s_url, (int)sizeof(s_url), final_url);
    s_title[0] = 0;
    scroller_init(&s_sc);
    s_restore = (mode == NAV_HIST || mode == NAV_RELOAD) && scroll > 0 ? scroll : -1;
    const char* frag = web::url_fragment(final_url);
    ui_copy(s_anchor, (int)sizeof(s_anchor), frag ? frag : "");
    s_anchor_pending = frag && frag[0] && s_restore < 0;
    s_layout_on = 1;
    clear_refresh();
    s_press_link = -1;
    if (s_edit) { s_edit = 0; app_keyboard_hide(); }
    app_invalidate_all();
    return 0;
}

uint8_t* copy_body(const uint8_t* src, int len)
{
    uint8_t* b = (uint8_t*)plat_alloc((unsigned long)len + 1);
    if (!b) return 0;
    for (int i = 0; i < len; ++i) b[i] = src[i];
    return b;
}

/* a page of our own: html is copied */
int show_html(const char* url, int mode, int hist, int scroll, const char* html, const char* base)
{
    int n = slen(html);
    uint8_t* b = copy_body((const uint8_t*)html, n);
    if (!b) return -1;
    return show_page(url, mode, hist, scroll, KIND_HTML, b, n, "utf-8", base);
}

int show_sb(const char* url, int mode, int hist, int scroll, Sb* sb, const char* base)
{
    return show_page(url, mode, hist, scroll, KIND_HTML, (uint8_t*)sb->p, sb->n, "utf-8", base);
}

void show_error(const char* url, int mode, int hist, int scroll, int code, const char* detail)
{
    Sb b;
    if (!sb_init(&b, 8192)) return;
    sb_add(&b, "<h2>Tidak bisa membuka halaman</h2><p><b>");
    sb_esc(&b, url);
    sb_add(&b, "</b></p><p>");
    sb_esc(&b, web::error_text(code));
    if (detail && detail[0])
    {
        sb_add(&b, " (");
        sb_esc(&b, detail);
        sb_add(&b, ")");
    }
    sb_add(&b, "</p><p>");
    sb_esc(&b, error_hint(code));
    sb_add(&b, "</p><hr><p><a href=\"about:home\">Ke beranda</a></p>");
    if (show_sb(url, mode, hist, scroll, &b, "about:error") != 0) show_toast("Memori habis");
}

void show_message(const char* url, int mode, int hist, int scroll, const char* title, const char* text)
{
    Sb b;
    if (!sb_init(&b, 4096)) return;
    sb_add(&b, "<h2>");
    sb_esc(&b, title);
    sb_add(&b, "</h2><p><b>");
    sb_esc(&b, url);
    sb_add(&b, "</b></p><p>");
    sb_esc(&b, text);
    sb_add(&b, "</p><hr><p><a href=\"about:home\">Ke beranda</a></p>");
    if (show_sb(url, mode, hist, scroll, &b, "about:error") != 0) show_toast("Memori habis");
}

/* ---- file:// ------------------------------------------------------------------------------------------------------------------ */
int ends_with_ci(const char* s, const char* suffix)
{
    int n = slen(s), m = slen(suffix);
    if (m > n) return 0;
    return ui_contains_ci(s + n - m, suffix) && ui_len(s + n - m) == m;
}

void file_listing(const char* url, const char* path, int mode, int hist, int scroll)
{
    static PlatFsEntry ent[400];
    int total = 0;
    int n = plat_fs_list(path, ent, 400, &total);
    if (n < 0)
    {
        show_message(url, mode, hist, scroll, "Tidak bisa membuka folder", n == PFS_E_NOENT ? "Folder tidak ditemukan." : (n == PFS_E_PERM ? "Tidak boleh dibuka." : "Gagal membaca folder."));
        return;
    }
    Sb b;
    if (!sb_init(&b, 160 * 1024)) return;
    sb_add(&b, "<h2>");
    sb_esc(&b, path);
    sb_add(&b, "</h2><p>");
    sb_num(&b, (uint64_t)total);
    sb_add(&b, " item</p>");
    if (!(path[0] == '/' && path[1] == 0))
    {
        char parent[256];
        ui_copy(parent, (int)sizeof(parent), path);
        int len = slen(parent);
        while (len > 1 && parent[len - 1] == '/') parent[--len] = 0;
        while (len > 1 && parent[len - 1] != '/') parent[--len] = 0;
        if (len > 1) parent[len - 1] = 0;
        sb_add(&b, "<p><a href=\"file://");
        sb_path_enc(&b, parent[0] ? parent : "/");
        sb_add(&b, "\">.. (naik)</a></p>");
    }
    sb_add(&b, "<ul>");
    for (int i = 0; i < n; ++i)
    {
        const PlatFsEntry& e = ent[i];
        int dir = e.type == PFS_DIR || (e.type == PFS_LINK && e.link_dir);
        sb_add(&b, "<li><a href=\"file://");
        char full[300];
        ui_copy(full, (int)sizeof(full), path);
        int fl = slen(full);
        if (fl == 0 || full[fl - 1] != '/') ui_append(full, (int)sizeof(full), "/");
        ui_append(full, (int)sizeof(full), e.name);
        sb_path_enc(&b, full);
        sb_add(&b, "\">");
        sb_esc(&b, e.name);
        if (dir) sb_add(&b, "/");
        sb_add(&b, "</a>");
        if (!dir)
        {
            char sz[24];
            fmt_size(sz, (int)sizeof(sz), e.size);
            sb_add(&b, " &ndash; ");
            sb_add(&b, sz);
        }
        sb_add(&b, "</li>");
    }
    sb_add(&b, "</ul>");
    if (total > n) sb_add(&b, "<p><small>Daftar dipotong: hanya 400 item pertama.</small></p>");
    if (show_sb(url, mode, hist, scroll, &b, url) != 0) show_toast("Memori habis");
}

void load_file(const char* url, int mode, int hist, int scroll)
{
    web::Url u;
    char path[512];
    if (web::url_parse(url, &u) != 0 || web::url_file_path(u.path, path, (int)sizeof(path)) != 0)
    {
        show_error(url, mode, hist, scroll, web::E_URL, "");
        return;
    }
    PlatFsStat st;
    int r = plat_fs_stat(path, &st);
    if (r < 0)
    {
        show_message(url, mode, hist, scroll, "Tidak bisa membuka berkas", r == PFS_E_NOENT ? "Berkas tidak ditemukan." : (r == PFS_E_PERM ? "Tidak boleh dibuka." : "Gagal membaca berkas."));
        return;
    }
    if (st.type == PFS_DIR)
    {
        file_listing(url, path, mode, hist, scroll);
        return;
    }
    uint8_t* buf = (uint8_t*)plat_alloc((unsigned long)BODY_MAX / 2 + 1);
    if (!buf)
    {
        show_error(url, mode, hist, scroll, web::E_NOMEM, "");
        return;
    }
    int got = 0;
    uint64_t total = 0;
    r = plat_fs_read(path, buf, BODY_MAX / 2, &got, &total);
    if (r < 0)
    {
        plat_free(buf);
        show_message(url, mode, hist, scroll, "Tidak bisa membuka berkas", r == PFS_E_FBIG ? "Berkas terlalu besar (maksimal 1 MiB)." : (r == PFS_E_PERM ? "Tidak boleh dibuka." : "Gagal membaca berkas."));
        return;
    }
    int html = ends_with_ci(path, ".html") || ends_with_ci(path, ".htm") || ends_with_ci(path, ".xhtml");
    if (show_page(url, mode, hist, scroll, html ? KIND_HTML : KIND_TEXT, buf, got, "", url) != 0) show_toast("Memori habis");
    else if ((uint64_t)got < total) show_toast("Berkas dipotong (terlalu besar)");
}

/* ---- navigation ------------------------------------------------------------------------------------------------------------------ */
int same_document(const char* url)
{
    if (!s_doc || !s_url[0]) return 0;
    char a[web::URL_MAX], b[web::URL_MAX];
    ui_copy(a, (int)sizeof(a), s_url);
    ui_copy(b, (int)sizeof(b), url);
    web::url_strip_fragment(a);
    web::url_strip_fragment(b);
    return ui_eq(a, b);
}

void cancel_job()
{
    ++s_gen;
    s_want = 0;
    if (s_job_owned) plat_web_cancel();
    s_loading = 0;
    s_layout_on = s_layout_on && s_doc && !web::doc_done(s_doc);
    clear_refresh();
}

/* the text after '#' of a link on the page that is shown: jump there */
void jump_fragment(const char* url, int mode)
{
    const char* frag = web::url_fragment(url);
    int y = 0;
    if (frag && frag[0] && web::doc_anchor(s_doc, frag, &y)) scroll_to(y);
    else if (!frag || !frag[0] || ui_eq(frag, "top")) scroll_to(0);
    else if (!web::doc_done(s_doc))
    {
        ui_copy(s_anchor, (int)sizeof(s_anchor), frag);          /* the part may still come */
        s_anchor_pending = 1;
    }
    else
    {
        show_toast("Bagian itu tidak ada di halaman");           /* nothing happens, as in other browsers the page stays */
        return;
    }
    history_commit(url, mode, -1);
    ui_copy(s_url, (int)sizeof(s_url), url);
    s_hist[s_hi].scroll = s_sc.pos;
    inv_toolbar();
}

void load_about(const char* name, int mode, int hist, int scroll)
{
    char url[40] = "about:";
    ui_append(url, (int)sizeof(url), name);
    if (ui_eq(name, "home")) show_html(url, mode, hist, scroll, k_home_html, "about:home");
    else if (ui_eq(name, "help")) show_html(url, mode, hist, scroll, k_help_html, "about:help");
    else if (ui_eq(name, "blank")) show_html(url, mode, hist, scroll, "", "about:blank");
    else show_message(url, mode, hist, scroll, "Halaman tidak dikenal", "Alamat about: ini tidak ada.");
}

void navigate(const char* url, int mode, int hist, int scroll)
{
    if (mode != NAV_REPLACE) s_refresh_chain = 0;
    remember_scroll();
    cancel_job();
    ui_copy(s_nav.url, (int)sizeof(s_nav.url), url);
    s_nav.mode = mode;
    s_nav.hist = hist;
    s_nav.scroll = scroll;
    web::Url u;
    int rc = web::url_parse(url, &u);
    if (rc != 0)
    {
        show_toast(web::error_text(rc));
        return;
    }
    if (mode == NAV_PUSH && web::url_fragment(url) && same_document(url))
    {
        jump_fragment(url, mode);
        return;
    }
    if (u.scheme == web::SCH_ABOUT)
    {
        load_about(u.path, mode, hist, scroll);
        return;
    }
    if (u.scheme == web::SCH_FILE)
    {
        load_file(url, mode, hist, scroll);
        return;
    }
    if (!plat_web_ready())
    {
        show_error(url, mode, hist, scroll, web::E_NONET, "");
        return;
    }
    s_want = 1;
    s_loading = 1;
    s_job_t0 = gui_now();
    s_prog = 30;
    s_prog_target = 80;
    s_prog_t = gui_now();
    inv_toolbar();
}

void go_home() { navigate("about:home", NAV_PUSH, -1, 0); }

void go_back()
{
    if (s_hi <= 0 || s_hn == 0) return;
    int i = s_hi - 1;
    navigate(s_hist[i].url, NAV_HIST, i, s_hist[i].scroll);
}

void go_forward()
{
    if (s_hi + 1 >= s_hn) return;
    int i = s_hi + 1;
    navigate(s_hist[i].url, NAV_HIST, i, s_hist[i].scroll);
}

void reload_page()
{
    if (!s_url[0]) return;
    char u[web::URL_MAX];
    ui_copy(u, (int)sizeof(u), s_url);
    web::url_strip_fragment(u);
    navigate(u, NAV_RELOAD, -1, s_sc.pos);
}

void stop_loading()
{
    int was = s_loading || s_layout_on;
    cancel_job();
    s_layout_on = 0;
    s_loading = 0;
    if (was) show_toast("Dihentikan");
    inv_toolbar();
    inv_page();
}

/* an address typed or tapped: http / https / file / about are opened, the rest only reported */
void open_link(const char* url)
{
    web::Url u;
    int rc = web::url_parse(url, &u);
    if (rc == web::E_SCHEME)
    {
        char t[72] = "Tidak didukung: ";
        const char* c = url;
        int n = slen(t);
        while (*c && *c != ':' && n < 40) t[n++] = *c++;
        t[n] = 0;
        show_toast(t);
        return;
    }
    if (rc != 0)
    {
        show_toast(web::error_text(rc));
        return;
    }
    navigate(url, NAV_PUSH, -1, 0);
}

/* what was typed in the address field */
void submit_input()
{
    char text[sizeof(s_tf.text)];
    ui_copy(text, (int)sizeof(text), s_tf.text);
    int a = 0, n = slen(text);
    while (a < n && (text[a] == ' ' || text[a] == '\t')) ++a;
    while (n > a && (text[n - 1] == ' ' || text[n - 1] == '\t')) --n;
    text[n] = 0;
    const char* t = text + a;
    s_edit = 0;
    s_sel_all = 0;
    app_keyboard_hide();
    inv_toolbar();
    if (!t[0]) return;
    char out[web::URL_MAX];
    int rc = web::url_from_input(t, out, (int)sizeof(out));
    if (rc == web::E_URL)
    {
        int spaces = 0;
        for (const char* c = t; *c; ++c)
            if (*c == ' ') spaces = 1;
        if (spaces)
        {
            static const char hex[] = "0123456789ABCDEF";
            char q[web::URL_MAX] = "https://lite.duckduckgo.com/lite/?q=";
            int len = slen(q);
            for (const char* c = t; *c && len < (int)sizeof(q) - 4; ++c)
            {
                unsigned char ch = (unsigned char)*c;
                if (ch == ' ') q[len++] = '+';
                else if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '.' || ch == '_' || ch == '~')
                    q[len++] = (char)ch;
                else
                {
                    q[len++] = '%';
                    q[len++] = hex[ch >> 4];
                    q[len++] = hex[ch & 15];
                }
            }
            q[len] = 0;
            navigate(q, NAV_PUSH, -1, 0);
            return;
        }
    }
    if (rc != 0)
    {
        show_toast(web::error_text(rc));
        return;
    }
    navigate(out, NAV_PUSH, -1, 0);
}

void begin_edit(int select_all)
{
    s_edit = 1;
    s_sel_all = select_all;
    tf_clear(&s_tf);
    if (select_all && slen(s_url) < s_tf.max)
    {
        ui_copy(s_tf.text, (int)sizeof(s_tf.text), s_url);
        s_tf.len = slen(s_tf.text);
        s_tf.caret = s_tf.len;
    }
    else if (select_all) s_sel_all = 0;
    s_caret_on = 1;
    s_caret_t = gui_now();
    app_keyboard_show(KB_TEXT, field_rect());
    inv_toolbar();
}

void end_edit()
{
    if (!s_edit) return;
    s_edit = 0;
    s_sel_all = 0;
    app_keyboard_hide();
    inv_toolbar();
}

/* ---- the fetch ------------------------------------------------------------------------------------------------------------------ */
int is_texty(const char* ct)
{
    if (!ct[0]) return 1;
    if (ct[0] == 't' && ct[1] == 'e' && ct[2] == 'x' && ct[3] == 't' && ct[4] == '/') return 1;
    return ui_contains_ci(ct, "json") || ui_contains_ci(ct, "xml") || ui_contains_ci(ct, "javascript") || ui_contains_ci(ct, "x-sh");
}

int is_html(const char* ct)
{
    if (!ct[0]) return 1;
    return ui_eq(ct, "text/html") || ui_eq(ct, "application/xhtml+xml");
}

void consume_result()
{
    const web::FetchResult* r = plat_web_result();
    if (!r) return;
    const Nav n = s_nav;
    s_loading = 0;
    if (r->error != web::E_OK)
    {
        if (r->error == web::E_CANCEL) return;
        show_error(n.url, n.mode, n.hist, n.scroll, r->error, r->message);
        return;
    }
    char url[web::URL_MAX];
    ui_copy(url, (int)sizeof(url), r->url[0] ? r->url : n.url);
    if (!web::url_fragment(url))
    {
        const char* f = web::url_fragment(n.url);
        if (f && f[0] && slen(url) + slen(f) + 2 < (int)sizeof(url))
        {
            ui_append(url, (int)sizeof(url), "#");
            ui_append(url, (int)sizeof(url), f);
        }
    }
    if (r->status >= 400 && r->body_len == 0)
    {
        char t[96] = "Server menjawab ";
        ui_append_int(t, (int)sizeof(t), r->status, 0);
        const char* nm = status_name(r->status);
        if (nm[0])
        {
            ui_append(t, (int)sizeof(t), " ");
            ui_append(t, (int)sizeof(t), nm);
        }
        ui_append(t, (int)sizeof(t), ".");
        show_message(url, n.mode, n.hist, n.scroll, "Halaman tidak tersedia", t);
        return;
    }
    if (!is_texty(r->ctype))
    {
        char t[160] = "Jenis konten ";
        ui_append(t, (int)sizeof(t), r->ctype);
        ui_append(t, (int)sizeof(t), " (");
        char sz[24];
        fmt_size(sz, (int)sizeof(sz), (uint64_t)r->body_len);
        ui_append(t, (int)sizeof(t), sz);
        ui_append(t, (int)sizeof(t), ") belum bisa ditampilkan; browser ini hanya membuka teks dan HTML.");
        show_message(url, n.mode, n.hist, n.scroll, "Jenis berkas tidak didukung", t);
        return;
    }
    uint8_t* b = copy_body(r->body, r->body_len);
    if (!b)
    {
        show_error(url, n.mode, n.hist, n.scroll, web::E_NOMEM, "");
        return;
    }
    int ok = show_page(url, n.mode, n.hist, n.scroll, is_html(r->ctype) ? KIND_HTML : KIND_TEXT, b, r->body_len, r->charset, url);
    if (ok != 0)
    {
        show_error(url, n.mode, n.hist, n.scroll, web::E_NOMEM, "");
        return;
    }
    if (r->status >= 400)
    {
        char t[40] = "HTTP ";
        ui_append_int(t, (int)sizeof(t), r->status, 0);
        const char* nm = status_name(r->status);
        if (nm[0])
        {
            ui_append(t, (int)sizeof(t), " - ");
            ui_append(t, (int)sizeof(t), nm);
        }
        show_toast(t);
    }
    else if (r->truncated) show_toast("Halaman dipotong (terlalu besar)");
    else if (r->incomplete) show_toast("Koneksi terputus sebelum halaman selesai");
}

int tick_job(uint32_t now)
{
    int changed = 0;
    int st = plat_web_state();
    if (s_job_owned)
    {
        if (st == PW_IDLE) s_job_owned = 0;
        else if (st == PW_DONE)
        {
            s_job_owned = 0;
            if (s_job_gen == s_gen) consume_result();
            plat_web_release();
            changed = 1;
        }
    }
    else if (st == PW_DONE)
    {
        plat_web_release();                            /* what an earlier visit to this window left behind */
    }
    if (!s_job_owned && s_want)
    {
        char req[web::URL_MAX];                          /* the fragment is not part of the request */
        ui_copy(req, (int)sizeof(req), s_nav.url);
        web::url_strip_fragment(req);
        int rc = plat_web_start(req);
        if (rc == 0)
        {
            s_job_owned = 1;
            s_job_gen = s_gen;
            s_job_t0 = now;
            s_want = 0;
        }
        else if (rc == -2)
        {
            s_want = 0;
            s_loading = 0;
            show_error(s_nav.url, s_nav.mode, s_nav.hist, s_nav.scroll, web::E_NOMEM, "");
            changed = 1;
        }
    }
    return changed;
}

/* status line of the loading chip; 0 when there is nothing to say */
int status_text(char* out, int cap)
{
    out[0] = 0;
    if (s_loading)
    {
        int st = plat_web_state();
        int phase = 0;
        long long bytes = 0;
        plat_web_progress(&phase, &bytes);
        if (s_want || st == PW_QUEUED)
        {
            ui_copy(out, cap, (int)(gui_now() - s_job_t0) > 1500 ? "Menunggu shell (sedang sibuk)..." : "Menunggu...");
            return 1;
        }
        switch (phase)
        {
        case web::PH_RESOLVE: ui_copy(out, cap, "Mencari alamat server..."); break;
        case web::PH_CONNECT: ui_copy(out, cap, "Menyambung..."); break;
        case web::PH_TLS: ui_copy(out, cap, "Jabat tangan TLS..."); break;
        case web::PH_SEND: ui_copy(out, cap, "Mengirim permintaan..."); break;
        case web::PH_BODY:
        {
            ui_copy(out, cap, "Mengunduh ");
            char sz[24];
            fmt_size(sz, (int)sizeof(sz), (uint64_t)bytes);
            ui_append(out, cap, sz);
            break;
        }
        default: ui_copy(out, cap, "Menunggu jawaban..."); break;
        }
        return 1;
    }
    if (s_layout_on)
    {
        ui_copy(out, cap, "Menata halaman...");
        return 1;
    }
    return 0;
}

int progress_target()
{
    if (s_loading)
    {
        int st = plat_web_state();
        int phase = 0;
        long long bytes = 0;
        plat_web_progress(&phase, &bytes);
        if (s_want || st == PW_QUEUED) return 60;
        switch (phase)
        {
        case web::PH_RESOLVE: return 120;
        case web::PH_CONNECT: return 200;
        case web::PH_TLS: return 300;
        case web::PH_SEND: return 380;
        case web::PH_BODY:
        {
            long long k = bytes / 1024;
            int extra = (int)(450 - 450 * 64 / (64 + (k > 4000 ? 4000 : k)));
            return 450 + extra;
        }
        default: return 420;
        }
    }
    if (s_layout_on) return 950;
    return 1000;
}

/* ---- painting ------------------------------------------------------------------------------------------------------------------- */
int link_at(int px, int py)
{
    if (!s_doc || py < PAGE_Y) return -1;
    return web::doc_hit(s_doc, px * 64 + 32, (py - PAGE_Y) * 64 + 32 + s_sc.pos, TAP_TOL * 64);
}

Color run_color(const web::Run* r)
{
    if (r->flags & web::RF_LINK) return C_LINK;
    if (r->flags & web::RF_MUTED) return C_MUTED;
    switch (r->style)
    {
    case web::WS_H1:
    case web::WS_H2:
    case web::WS_H3:
    case web::WS_BOLD: return C_WHITE;
    case web::WS_SMALL: return C_MUTED;
    default: return C_TEXT;
    }
}

void paint_line(Surface& win, const Rect& cc, const web::Line* ln, int y)
{
    if (ln->kind == web::LN_RULE)
    {
        ui_fill(win, &cc, ln->x0, y + ln->h / 2, ln->x1 - ln->x0, 64, 0, C_RULE);
        return;
    }
    for (int q = 1; q <= ln->quote && q <= 8; ++q) ui_fill(win, &cc, (MARGIN + (q - 1) * 14 + 2) * 64, y, 3 * 64, ln->h, 0, C_QUOTE);
    for (int k = 0; k < ln->count; ++k)
    {
        const web::Run* r = web::doc_run(s_doc, ln->first + k);
        if (!r) break;
        int font = font_of(r->style);
        int lh = style_lh(r->style);
        int top = y + r->dy;
        if (r->link >= 0 && r->link == s_press_link) ui_fill(win, &cc, r->x - 64, top, r->w + 128, lh, 3 * 64, rgbp(138, 180, 248, 26));
        ui_text(win, &cc, font, FF_ROBOTO, r->x, top, lh, web::doc_text(s_doc, r->off), run_color(r), 0);
        if (r->flags & web::RF_LINK)
        {
            int base = ui_baseline(font_get(font), FF_ROBOTO, 0, lh);
            ui_fill(win, &cc, r->x, top + base + 2 * 64, r->w, 64, 0, C_LINK);
        }
    }
}

void paint_scrollbar(Surface& win, const Rect& cc)
{
    if (s_sc.max <= 0) return;
    int total = (s_sc.max >> 6) + PAGE_H;
    int th = PAGE_H * PAGE_H / total;
    if (th < 28) th = 28;
    if (th > PAGE_H) th = PAGE_H;
    int span = PAGE_H - th;
    int ty = PAGE_Y + (int)((long long)span * s_sc.pos / s_sc.max);
    ui_fill(win, &cc, 508 * 64, ty * 64, 3 * 64, th * 64, 64 + 64 / 2, rgbp(255, 255, 255, 22));
}

void paint_page(Surface& win, const Rect& c)
{
    Rect cc = rect_intersect(c, page_rect());
    if (rect_empty(cc)) return;
    fill_rect(win, cc, C_WIN, 0);
    if (!s_doc) return;
    int pos = s_sc.pos;
    int top0 = PAGE_Y * 64 - pos;
    int first_y = pos + (cc.y - PAGE_Y) * 64;
    int last_y = pos + (cc.y + cc.h - PAGE_Y) * 64;
    int n = web::doc_line_count(s_doc);
    for (int i = web::doc_first_line_at(s_doc, first_y); i < n; ++i)
    {
        const web::Line* ln = web::doc_line(s_doc, i);
        if (!ln || ln->y >= last_y) break;
        paint_line(win, cc, ln, top0 + ln->y);
    }
    paint_scrollbar(win, cc);
}

/* the house: the roof, the walls */
void paint_home_icon(Surface& win, const Rect& c, int cx, int cy, Color col)
{
    int w = 2 * 64 - 20;
    int x = cx * 64, y = cy * 64;
    fill_capsule(win, x - 9 * 64, y - 1 * 64, x, y - 9 * 64, w, col, &c);
    fill_capsule(win, x, y - 9 * 64, x + 9 * 64, y - 1 * 64, w, col, &c);
    fill_capsule(win, x - 6 * 64, y - 2 * 64, x - 6 * 64, y + 8 * 64, w, col, &c);
    fill_capsule(win, x + 6 * 64, y - 2 * 64, x + 6 * 64, y + 8 * 64, w, col, &c);
    fill_capsule(win, x - 6 * 64, y + 8 * 64, x + 6 * 64, y + 8 * 64, w, col, &c);
}

/* the reload arrow: a ring that is open at the top with an arrowhead at its end */
void paint_reload_icon(Surface& win, const Rect& c, int cx, int cy, Color col)
{
    const int R = 7 * 64;
    int x = cx * 64, y = cy * 64;
    int a0 = 65536 * 12 / 100, a1 = 65536 * 92 / 100;
    fill_arc(win, x, y, R - 64 - 20, R + 64 + 20, a0, a1, col, &c);
    int s = sin_q16(a1), co = cos_q16(a1);
    int px = x + (int)((long long)R * s >> 16), py = y - (int)((long long)R * co >> 16);
    int tx = co, ty = s;                                  /* clockwise tangent (Q16) */
    int ux = s, uy = -co;                                 /* outward (Q16) */
    int tipx = px + (int)((long long)5 * 64 * tx >> 16), tipy = py + (int)((long long)5 * 64 * ty >> 16);
    int b1x = px - (int)((long long)1 * 64 * tx >> 16) + (int)((long long)9 * 32 * ux >> 16);
    int b1y = py - (int)((long long)1 * 64 * ty >> 16) + (int)((long long)9 * 32 * uy >> 16);
    int b2x = px - (int)((long long)1 * 64 * tx >> 16) - (int)((long long)9 * 32 * ux >> 16);
    int b2y = py - (int)((long long)1 * 64 * ty >> 16) - (int)((long long)9 * 32 * uy >> 16);
    int w = 2 * 64 - 20;
    fill_capsule(win, tipx, tipy, b1x, b1y, w, col, &c);
    fill_capsule(win, tipx, tipy, b2x, b2y, w, col, &c);
    fill_capsule(win, b1x, b1y, b2x, b2y, w, col, &c);
}

void paint_button_bg(Surface& win, const Rect& c, int id, int cx)
{
    if (s_press == id && s_press_in) ui_fill(win, &c, (cx - 19) * 64, (BTN_Y - 19) * 64, 38 * 64, 38 * 64, 19 * 64, C_CARD);
}

void paint_toolbar(Surface& win, const Rect& c)
{
    Rect t = rect_intersect(c, rect_make(0, 0, 512, TB_H + 1));
    if (rect_empty(t)) return;
    fill_rect(win, rect_intersect(t, rect_make(0, 0, 512, TB_H)), C_BG, 0);
    Rect sep = rect_intersect(t, rect_make(0, TB_H, 512, 1));
    if (!rect_empty(sep)) fill_rect(win, sep, C_CARD, 0);
    paint_button_bg(win, c, H_BACK, BTN_BACK_X);
    paint_button_bg(win, c, H_FWD, BTN_FWD_X);
    paint_button_bg(win, c, H_HOME, BTN_HOME_X);
    paint_button_bg(win, c, H_RELOAD, BTN_RELOAD_X);
    ui_icon_center(win, &c, I_ARROW_LEFT_24, BTN_BACK_X * 64, BTN_Y * 64, s_hi > 0 ? C_HICON : C_DIM);
    ui_icon_center(win, &c, I_ARROW_RIGHT_24, BTN_FWD_X * 64, BTN_Y * 64, s_hi + 1 < s_hn ? C_HICON : C_DIM);
    paint_home_icon(win, c, BTN_HOME_X, BTN_Y, C_HICON);
    if (s_loading || s_layout_on) ui_icon_center(win, &c, I_CLOSE_24, BTN_RELOAD_X * 64, BTN_Y * 64, C_HICON);
    else paint_reload_icon(win, c, BTN_RELOAD_X, BTN_Y, C_HICON);

    int fx = FIELD_X * 64, fy = FIELD_Y * 64, fw = FIELD_W * 64, fh = FIELD_H * 64;
    ui_fill(win, &c, fx, fy, fw, fh, fh / 2, s_edit ? C_FIELD_ON : C_CARD);
    if (s_edit) ui_border(win, &c, fx, fy, fw, fh, fh / 2, 64, C_ACC);
    int tx = fx + 14 * 64, tw = fw - 28 * 64;
    if (s_edit)
    {
        int lh = ui_line_height(F400_14, FF_ROBOTO);
        int top = fy + (fh - lh) / 2;
        if (s_sel_all && s_tf.len > 0)
        {
            int w = ui_text_width(F400_14, s_tf.text, 0);
            if (w > tw) w = tw;
            ui_fill(win, &c, tx, top, w, lh, 2 * 64, rgbp(168, 199, 250, 34));
        }
        tf_paint(&s_tf, win, &c, F400_14, FF_ROBOTO, tx, top, lh, tw, C_TEXT, C_MUTED, "Cari atau ketik alamat", 1, s_caret_on);
        return;
    }
    char title[120], url[web::URL_MAX];
    display_title(title, (int)sizeof(title));
    display_url(url, (int)sizeof(url));
    int l1 = ui_line_height(F500_13, FF_ROBOTO), l2 = ui_line_height(F400_12, FF_ROBOTO);
    int top = fy + (fh - (l1 + l2)) / 2;
    ui_text_fit(win, &c, F500_13, FF_ROBOTO, tx, top, l1, tw, title, C_WHITE);
    Color uc = is_http(s_url) ? C_HTTP : (s_url[0] == 'h' ? C_HTTPS : C_MUTED);
    ui_text_fit(win, &c, F400_12, FF_ROBOTO, tx, top + l1, l2, tw, url, uc);
}

void paint_progress(Surface& win, const Rect& c)
{
    if (!(s_loading || s_layout_on)) return;
    Rect r = rect_intersect(c, rect_make(0, TB_H, 512, 3));
    if (rect_empty(r)) return;
    int w = 512 * s_prog / 1000;
    if (w < 6) w = 6;
    fill_rect(win, rect_intersect(r, rect_make(0, TB_H, 512, 3)), C_CARD, 0);
    fill_rect(win, rect_intersect(r, rect_make(0, TB_H, w, 3)), C_PROG, 0);
}

int toast_alpha(uint32_t now)
{
    int el = (int)(now - s_toast_t);
    if (el < 0) el = 0;
    if (el < 150) return el * 255 / 150;
    if (el > TOAST_MS - 250) return clampi((TOAST_MS - el) * 255 / 250, 0, 255);
    return 255;
}

void paint_chip(Surface& win, const Rect& c, const char* text, int a)
{
    int w = ui_text_width(F400_13, text, 0) + 32 * 64, h = 30 * 64;
    int x = (VWQ - w) / 2, y = 700 * 64;
    ui_fill(win, &c, x, y, w, h, h / 2, alpha(C_TOAST, a));
    int lh = ui_line_height(F400_13, FF_ROBOTO);
    ui_text_center(win, &c, F400_13, FF_ROBOTO, x, w, y + (h - lh) / 2, lh, text, alpha(C_WHITE, a), 0);
}

void paint(Surface& win, const Rect& clip)
{
    Rect c = rect_intersect(clip, surface_bounds(win));
    if (rect_empty(c)) return;
    uint32_t now = gui_now();
    paint_page(win, c);
    paint_toolbar(win, c);
    paint_progress(win, c);
    char st[64];
    if (s_toast_on) paint_chip(win, c, s_toast, toast_alpha(now));
    else if (status_text(st, (int)sizeof(st))) paint_chip(win, c, st, 255);
}

/* ---- input ------------------------------------------------------------------------------------------------------------------------ */
int hit(int px, int py)
{
    if (py < TB_H)
    {
        if (px < 42) return H_BACK;
        if (px < 80) return H_FWD;
        if (px < 118) return H_HOME;
        if (px >= 470) return H_RELOAD;
        if (px >= FIELD_X && px < FIELD_X + FIELD_W && py >= FIELD_Y - 2 && py < FIELD_Y + FIELD_H + 2) return H_FIELD;
        return H_NONE;
    }
    return H_PAGE;
}

void activate(int id)
{
    switch (id)
    {
    case H_BACK: go_back(); break;
    case H_FWD: go_forward(); break;
    case H_HOME: go_home(); break;
    case H_FIELD: begin_edit(1); break;
    case H_RELOAD:
        if (s_loading || s_layout_on) stop_loading();
        else reload_page();
        break;
    default: break;
    }
}

void scroll_by(int px)
{
    if (scroll_to(s_sc.pos + px * 64)) inv_page();
}

int on_key(int key)
{
    if (s_edit)
    {
        if (key == KEY_ENTER) submit_input();
        else if (key == KEY_ESC) end_edit();
        else
        {
            int printable = (key >= 32 && key < 127) || key == KEY_BACKSPACE || key == KEY_DELETE;
            if (s_sel_all && printable)
            {
                if (key == KEY_BACKSPACE || key == KEY_DELETE)
                {
                    tf_clear(&s_tf);
                    s_sel_all = 0;
                    inv_toolbar();
                    return 1;
                }
                tf_clear(&s_tf);
            }
            s_sel_all = 0;
            tf_key(&s_tf, key);
            s_caret_on = 1;
            s_caret_t = gui_now();
            inv_toolbar();
        }
        return 1;
    }
    switch (key)
    {
    case KEY_UP: scroll_by(-48); return 1;
    case KEY_DOWN: scroll_by(48); return 1;
    case KEY_PGUP: scroll_by(-(PAGE_H - 48)); return 1;
    case KEY_PGDN:
    case ' ': scroll_by(PAGE_H - 48); return 1;
    case KEY_HOME: scroll_to(0); return 1;
    case KEY_END: scroll_to(s_sc.max); return 1;
    case KEY_BACKSPACE: go_back(); return 1;
    case KEY_ESC:
        if (s_loading || s_layout_on) stop_loading();
        return 1;
    case KEY_ENTER: begin_edit(1); return 1;
    default: break;
    }
    if (key > 32 && key < 127)
    {
        begin_edit(0);
        on_key(key);
        return 1;
    }
    return 0;
}

int on_event(const Event& e)
{
    switch (e.type)
    {
    case EV_KEY: return on_key(e.key);
    case EV_SCROLL:
        if (scroller_wheel(&s_sc, e.scroll)) inv_page();
        return 1;
    case EV_POINTER_DOWN:
    {
        s_press = hit(e.x, e.y);
        s_press_in = 1;
        if (s_press == H_PAGE)
        {
            scroller_down(&s_sc, e.y, e.time);
            s_press_link = link_at(e.x, e.y);
            if (s_press_link >= 0) inv_page();
        }
        else inv_toolbar();
        return 1;
    }
    case EV_POINTER_MOVE:
    {
        if (s_press == H_NONE) return 1;
        if (s_press == H_PAGE)
        {
            if (s_sc.dragging && scroller_move(&s_sc, e.y, e.time)) inv_page();
            if (s_press_link >= 0 && scroller_was_drag(&s_sc))
            {
                s_press_link = -1;
                inv_page();
            }
            return 1;
        }
        int in = hit(e.x, e.y) == s_press;
        if (in != s_press_in)
        {
            s_press_in = in;
            inv_toolbar();
        }
        return 1;
    }
    case EV_POINTER_UP:
    {
        int id = s_press, in = s_press_in;
        s_press = H_NONE;
        s_press_in = 0;
        int link = s_press_link;
        s_press_link = -1;
        if (id == H_PAGE)
        {
            int drag = scroller_was_drag(&s_sc);
            scroller_up(&s_sc, e.time);
            if (link >= 0) inv_page();
            if (!drag)
            {
                int l = link_at(e.x, e.y);
                if (l >= 0)
                {
                    char url[web::URL_MAX];
                    ui_copy(url, (int)sizeof(url), web::doc_link_url(s_doc, l));
                    end_edit();
                    open_link(url);
                }
                else if (s_edit) end_edit();
            }
            return 1;
        }
        inv_toolbar();
        if (id != H_NONE && in && hit(e.x, e.y) == id) activate(id);
        return 1;
    }
    case EV_POINTER_CANCEL:
        s_press = H_NONE;
        s_press_in = 0;
        if (s_press_link >= 0) inv_page();
        s_press_link = -1;
        s_sc.dragging = 0;
        inv_toolbar();
        return 1;
    default: return 0;
    }
}

/* ---- life cycle --------------------------------------------------------------------------------------------------------------------- */
void on_open()
{
    if (!s_inited)
    {
        tf_init(&s_tf, 150);
        s_inited = 1;
    }
    free_doc();
    s_hn = 0;
    s_hi = -1;
    s_url[0] = 0;
    s_title[0] = 0;
    s_edit = s_sel_all = 0;
    s_want = s_job_owned = s_loading = 0;
    s_press = H_NONE;
    s_press_in = 0;
    s_press_link = -1;
    s_toast_on = 0;
    s_restore = -1;
    s_anchor_pending = 0;
    s_prog = 0;
    s_refresh_chain = 0;
    clear_refresh();
    scroller_init(&s_sc);
    app_keyboard_hide();
    go_home();
    app_invalidate_all();
}

void on_close()
{
    ++s_gen;
    s_want = 0;
    s_job_owned = 0;
    s_loading = 0;
    plat_web_abandon();
    free_doc();
    s_hn = 0;
    s_hi = -1;
    s_url[0] = 0;
    s_edit = s_sel_all = 0;
    s_press = H_NONE;
    s_toast_on = 0;
    clear_refresh();
}

char s_chip[64];

void layout_done()
{
    s_layout_on = 0;
    int delay = 0;
    const char* ru = web::doc_refresh_url(s_doc, &delay);
    if (ru && ru[0] && delay <= 10 && s_refresh_chain < REFRESH_CHAIN_MAX)
    {
        ui_copy(s_refresh_url, (int)sizeof(s_refresh_url), ru);
        uint32_t at = gui_now() + (uint32_t)(delay < 1 ? 1 : delay) * 1000u;
        s_refresh_at = at ? at : 1;
    }
}

int on_tick(uint32_t now)
{
    int changed = 0;
    if (tick_job(now)) changed = 1;
    if (s_doc && s_layout_on)
    {
        int done = web::doc_step(s_doc, LAYOUT_SLICE_MS);
        update_scroll_max();
        if (s_restore >= 0 && (done || doc_total_q6() + PAD_BOTTOM * 64 - PAGE_H * 64 >= s_restore))
        {
            s_sc.pos = clampi(s_restore, 0, s_sc.max);
            s_restore = -1;
        }
        if (s_anchor_pending)
        {
            int y = 0;
            if (web::doc_anchor(s_doc, s_anchor, &y))
            {
                s_sc.pos = clampi(y, 0, s_sc.max);
                s_anchor_pending = 0;
            }
            else if (done) s_anchor_pending = 0;
        }
        const char* t = web::doc_title(s_doc);
        if (!ui_eq(t, s_title))
        {
            ui_copy(s_title, (int)sizeof(s_title), t);
            inv_toolbar();
        }
        inv_page();
        if (done) layout_done();
        changed = 1;
    }
    if (s_refresh_at && (int32_t)(now - s_refresh_at) >= 0)
    {
        char u[web::URL_MAX];
        ui_copy(u, (int)sizeof(u), s_refresh_url);
        clear_refresh();
        ++s_refresh_chain;
        int chain = s_refresh_chain;
        navigate(u, NAV_REPLACE, -1, 0);
        s_refresh_chain = chain;
        changed = 1;
    }
    /* the progress bar */
    if (s_loading || s_layout_on)
    {
        int tgt = progress_target();
        int old = 512 * s_prog / 1000;
        if (s_prog < tgt) s_prog += (tgt - s_prog + 3) / 4;
        if (s_prog > 980) s_prog = 980;
        if (512 * s_prog / 1000 != old)
        {
            app_invalidate(rect_make(0, TB_H, 512, 3));
            changed = 1;
        }
    }
    else s_prog = 0;
    /* the status chip follows the phase */
    char st[64];
    if (!status_text(st, (int)sizeof(st))) st[0] = 0;
    if (!ui_eq(st, s_chip))
    {
        ui_copy(s_chip, (int)sizeof(s_chip), st);
        app_invalidate(rect_make(0, 696, 512, 48));
        inv_toolbar();
        changed = 1;
    }
    if (s_toast_on && (int)(now - s_toast_t) >= TOAST_MS)
    {
        s_toast_on = 0;
        app_invalidate(rect_make(0, 696, 512, 48));
        changed = 1;
    }
    else if (s_toast_on) app_invalidate(rect_make(0, 696, 512, 48));
    if (s_edit && (int32_t)(now - s_caret_t) >= 530)
    {
        s_caret_t = now;
        s_caret_on = !s_caret_on;
        app_invalidate(field_rect());
        changed = 1;
    }
    if (scroller_tick(&s_sc, now))
    {
        inv_page();
        changed = 1;
    }
    return changed;
}
}   // namespace

const App app_browser = {"Browser", on_open, on_close, paint, on_event, on_tick};

void browser_app_shutdown()
{
    if (!s_inited) return;
    on_close();
}

/* ---- test hooks ---- */
void browser_test_info(BrowserTestInfo* o)
{
    char* z = (char*)o;
    for (unsigned i = 0; i < sizeof(*o); ++i) z[i] = 0;
    ui_copy(o->url, (int)sizeof(o->url), s_url);
    ui_copy(o->title, (int)sizeof(o->title), s_title);
    o->loading = s_loading;
    o->layout = s_layout_on;
    o->hist_n = s_hn;
    o->hist_i = s_hi;
    o->scroll = s_sc.pos;
    o->scroll_max = s_sc.max;
    o->lines = s_doc ? web::doc_line_count(s_doc) : 0;
    o->links = s_doc ? web::doc_link_count(s_doc) : 0;
    o->height = doc_total_q6();
    o->editing = s_edit;
    o->sel_all = s_sel_all;
    o->toast_on = s_toast_on;
    if (s_toast_on) ui_copy(o->toast, (int)sizeof(o->toast), s_toast);
    ui_copy(o->field, (int)sizeof(o->field), s_tf.text);
    status_text(o->status, (int)sizeof(o->status));
    o->job_owned = s_job_owned;
    o->want = s_want;
    o->progress = s_prog;
    o->refresh_pending = s_refresh_at != 0;
    o->done = s_doc ? web::doc_done(s_doc) : 0;
    o->limit_hit = s_doc ? web::doc_limit_hit(s_doc) : 0;
}

int browser_test_line(int i, char* out, int cap)
{
    out[0] = 0;
    if (!s_doc || i < 0 || i >= web::doc_line_count(s_doc)) return 0;
    const web::Line* ln = web::doc_line(s_doc, i);
    if (ln->kind == web::LN_RULE)
    {
        ui_copy(out, cap, "----");
        return 1;
    }
    int n = 0, pe = 0;
    for (int k = 0; k < ln->count; ++k)
    {
        const web::Run* r = web::doc_run(s_doc, ln->first + k);
        if (k && r->x - pe >= 2 * 64 && n < cap - 1) out[n++] = ' ';
        const char* t = web::doc_text(s_doc, r->off);
        while (*t && n < cap - 1) out[n++] = *t++;
        pe = r->x + r->w;
    }
    out[n] = 0;
    return 1;
}

int browser_test_find(const char* text, int* x, int* y)
{
    if (!s_doc) return 0;
    int n = web::doc_line_count(s_doc);
    for (int i = 0; i < n; ++i)
    {
        const web::Line* ln = web::doc_line(s_doc, i);
        for (int k = 0; k < ln->count; ++k)
        {
            const web::Run* r = web::doc_run(s_doc, ln->first + k);
            if (!ui_contains_ci(web::doc_text(s_doc, r->off), text)) continue;
            *x = (r->x + r->w / 2) >> 6;
            *y = PAGE_Y + ((ln->y + r->dy + style_lh(r->style) / 2 - s_sc.pos) >> 6);
            return 1;
        }
    }
    return 0;
}

/* ---- diagnostics for the shell: `display browser` / `display browser text` (the QEMU tests read the page this way) ---- */
int gui_browser_info(char* out, int cap)
{
    if (cap < 2) return 0;
    out[0] = 0;
    if (!s_doc && !s_url[0]) return 0;
    BrowserTestInfo i;
    browser_test_info(&i);
    int n = 0;
    n = ui_append(out, cap, "url=");
    n = ui_append(out, cap, i.url);
    n = ui_append(out, cap, " | title=");
    n = ui_append(out, cap, i.title);
    n = ui_append(out, cap, " | status=");
    n = ui_append(out, cap, i.status);
    n = ui_append(out, cap, " | toast=");
    n = ui_append(out, cap, i.toast_on ? i.toast : "");
    n = ui_append(out, cap, " | loading=");
    n = ui_append_int(out, cap, i.loading, 0);
    n = ui_append(out, cap, " layout=");
    n = ui_append_int(out, cap, i.layout, 0);
    n = ui_append(out, cap, " done=");
    n = ui_append_int(out, cap, i.done, 0);
    n = ui_append(out, cap, " limit=");
    n = ui_append_int(out, cap, i.limit_hit, 0);
    n = ui_append(out, cap, " lines=");
    n = ui_append_int(out, cap, i.lines, 0);
    n = ui_append(out, cap, " links=");
    n = ui_append_int(out, cap, i.links, 0);
    n = ui_append(out, cap, " hist=");
    n = ui_append_int(out, cap, i.hist_i, 0);
    n = ui_append(out, cap, "/");
    n = ui_append_int(out, cap, i.hist_n, 0);
    n = ui_append(out, cap, " scroll=");
    n = ui_append_int(out, cap, i.scroll, 0);
    n = ui_append(out, cap, "/");
    n = ui_append_int(out, cap, i.scroll_max, 0);
    n = ui_append(out, cap, " editing=");
    n = ui_append_int(out, cap, i.editing, 0);
    n = ui_append(out, cap, " refresh=");
    n = ui_append_int(out, cap, i.refresh_pending, 0);
    n = ui_append(out, cap, " job=");
    n = ui_append_int(out, cap, plat_web_state(), 0);
    n = ui_append(out, cap, " want=");
    n = ui_append_int(out, cap, i.want, 0);
    n = ui_append(out, cap, " owned=");
    n = ui_append_int(out, cap, i.job_owned, 0);
    return n;
}

int gui_browser_text_line(int i, char* out, int cap)
{
    return browser_test_line(i, out, cap);
}

int gui_browser_find(const char* text, int* x, int* y)
{
    return browser_test_find(text, x, y);
}

}   // namespace gui
