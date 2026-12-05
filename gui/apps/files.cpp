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
#include "gui/internal.h"
#include "gui/assets.h"
#include "gui/platform.h"

/*
 * Files app: browses the kernel's file system (VFS) with the same calls the shell uses. A folder list with a storage card at the
 * root, a viewer for text files (wrapped, monospaced) and binary files (hex dump), and the actions Open, Rename, Delete, Info,
 * New folder and New file. Rename / new folder / new file ask for the name in a dialog that works with the on-screen keyboard;
 * Delete asks for a confirmation. Everything is touch / mouse friendly (a ⋮ button on every row instead of a long press) and also
 * works from the physical keyboard. Hidden entries (names starting with ".") are off by default.
 *
 * Nothing is cached across opening the window except the folder, the sort order and the "hidden" switch; the listing is read again
 * every time the window opens and after every change.
 */

namespace gui {

namespace
{
#define CSS(v) GUI_L6(v)
#define VWQ (512 * 64)
#define VHQ (768 * 64)

const Color C_WIN = 0xFF1A1A1Au;
const Color C_BG = 0xFF101314u;
const Color C_CARD = 0xFF1E2023u;
const Color C_CARD2 = 0xFF222527u;
const Color C_ACC = 0xFFA8C7FAu;
const Color C_ON_ACC = 0xFF062E6Fu;
const Color C_TEXT = 0xFFE3E3E3u;
const Color C_MUTED = 0xFF8A918Fu;
const Color C_DIM = 0xFF5F6368u;
const Color C_HICON = 0xFFC4C7C5u;
const Color C_WHITE = 0xFFFFFFFFu;
const Color C_PRESS = 0xFF17191Cu;
const Color C_TRACK = 0xFF2E3134u;
const Color C_DANGER = 0xFFF2B8B5u;
const Color C_ON_DANGER = 0xFF601410u;
const Color C_TOAST = 0xFF303336u;

constexpr int LH(int px) { return ((px * 60800 + 32768) >> 16) + ((px * 16000 + 32768) >> 16); }
constexpr int L12 = LH(12), L13 = LH(13), L14 = LH(14), L15 = LH(15), L16 = LH(16), L20 = LH(20);

/* geometry (css px of the 720 x 1080 page) */
constexpr int HEAD_H = 57;
constexpr int ROW_H = 68;
constexpr int STORE_H = 104;             /* the storage card block at the root */
constexpr int SHEET_ROW = 60;
constexpr int NENT = 400;                /* entries shown per folder */
constexpr int PATH_MAX = 192;

/* viewer */
constexpr int VMAX = 65536;              /* bytes of a file that are shown */
constexpr int MAX_VROWS = 8192;
constexpr int COLS = 62;                 /* monospaced columns (8 px each) */
constexpr int VX0 = 8;
constexpr int VROW_PX = 18;
constexpr int VTOP_PX = 8;

enum { OV_NONE = 0, OV_SHEET, OV_DIALOG };
enum { DK_RENAME = 1, DK_NEWDIR, DK_NEWFILE, DK_DELETE, DK_INFO, DK_ERROR };
enum { A_OPEN = 1, A_RENAME, A_DELETE, A_INFO, A_NEWDIR, A_NEWFILE, A_HIDDEN, A_SORT, A_REFRESH, A_DIRINFO };
enum { K_DIR = 0, K_LINK, K_TEXT, K_CODE, K_IMG, K_BIN };

enum
{
    H_NONE = 0,
    H_BACK,
    H_MENU,
    H_FAB,
    H_LIST,
    H_BODY,
    H_SCRIM,
    H_DLG_OK,
    H_DLG_CANCEL,
    H_DLG_FIELD,
    H_SHEET = 20,                        /* + item */
    H_ROW = 100,                         /* + visible row */
    H_ROWMENU = 600                      /* + visible row */
};

struct VRow
{
    uint32_t off, len;
};

/* ---- state ---------------------------------------------------------------------------------------------------------- */
int s_inited;
char s_path[PATH_MAX] = "/";
PlatFsEntry s_ent[NENT];
int s_nent, s_total;
int s_vis[NENT], s_nvis;
int s_show_hidden, s_sort;               /* sort: 0 name, 1 size */
uint64_t s_sp_total, s_sp_used;
Scroller s_sc, s_vsc;
int s_hist[24], s_hist_n;                /* scroll positions of the folders above */
int s_page;                              /* 0 list, 1 viewer */
int s_press, s_press_in;

/* viewer */
char s_vpath[PATH_MAX];
char s_vname[64];
uint8_t* s_vdata;
VRow* s_vrows;
int s_vlen, s_vnrows, s_vhex, s_vcut;
uint64_t s_vtotal;

/* the entry the sheet / dialog is about */
char s_tgt_path[PATH_MAX];
char s_tgt_name[64];
int s_tgt_idx;                           /* index in s_ent, -1 when it is not a list entry */

/* overlays */
int s_ov;
uint32_t s_ov_t;
char s_sh_title[64];
int s_sh_n, s_sh_act[4], s_sh_icon[4];
char s_sh_label[4][48];
int s_sh_danger[4];
int s_dk;
TextField s_tf;
char s_dmsg[200];
char s_derr[64];
int s_caret_on;
uint32_t s_caret_t;
int s_in;                                /* info rows */
char s_ilabel[8][16];
char s_ival[8][100];

/* toast / flash */
char s_toast[64];
int s_toast_on;
uint32_t s_toast_t;
char s_flash_name[64];
int s_flash_on;
uint32_t s_flash_t;

/* ---- helpers --------------------------------------------------------------------------------------------------------- */
Color alpha(Color c, int a256) { return color_scale(c, (uint32_t)clampi(a256, 0, 255)); }

void fillr(Surface& s, const Rect& c, int x, int y, int w, int h, Color col)
{
    Rect r = rect_make(q6_round(x), q6_round(y), q6_round(x + w) - q6_round(x), q6_round(y + h) - q6_round(y));
    r = rect_intersect(r, c);
    if (!rect_empty(r)) fill_rect(s, r, col, 0);
}

int hit_q6(int x, int y, int w, int h, int px, int py)
{
    int X = px * 64 + 32, Y = py * 64 + 32;
    return X >= x && X < x + w && Y >= y && Y < y + h;
}

int at_root() { return s_path[0] == '/' && s_path[1] == 0; }

const char* base_of(const char* p)
{
    const char* b = p;
    for (const char* q = p; *q; ++q)
        if (*q == '/' && q[1]) b = q + 1;
    return b;
}

void path_parent(char* p)
{
    int n = ui_len(p);
    while (n > 1 && p[n - 1] == '/') p[--n] = 0;
    while (n > 1 && p[n - 1] != '/') --n;
    if (n > 1) --n;                                       /* drop the slash before the name */
    p[n] = 0;
    if (n == 0)
    {
        p[0] = '/';
        p[1] = 0;
    }
}

int path_join(char* out, int cap, const char* dir, const char* name)
{
    out[0] = 0;
    ui_append(out, cap, dir);
    int n = ui_len(out);
    if (n == 0 || out[n - 1] != '/') n = ui_append(out, cap, "/");
    n = ui_append(out, cap, name);
    return n >= PATH_MAX - 2 ? -1 : 0;
}

char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

int name_cmp(const char* a, const char* b)
{
    while (*a && *b)
    {
        char x = lower(*a), y = lower(*b);
        if (x != y) return x < y ? -1 : 1;
        ++a;
        ++b;
    }
    if (*a != *b) return *a ? 1 : -1;
    return 0;
}

int is_dirish(const PlatFsEntry& e) { return e.type == PFS_DIR || (e.type == PFS_LINK && e.link_dir); }

int ext_in(const char* name, const char* list)
{
    const char* dot = 0;
    for (const char* q = name; *q; ++q)
        if (*q == '.') dot = q;
    if (!dot || dot == name || !dot[1]) return 0;
    ++dot;
    const char* l = list;
    while (*l)
    {
        const char* d = dot;
        while (*l && *l != ' ' && *d && lower(*d) == *l)
        {
            ++l;
            ++d;
        }
        if ((*l == ' ' || *l == 0) && *d == 0) return 1;
        while (*l && *l != ' ') ++l;
        while (*l == ' ') ++l;
    }
    return 0;
}

int kind_of(const PlatFsEntry& e)
{
    if (e.type == PFS_DIR) return K_DIR;
    if (e.type == PFS_LINK) return K_LINK;
    if (ext_in(e.name, "c h cpp hpp cc py sh js json xml html css s asm rs go")) return K_CODE;
    if (ext_in(e.name, "png jpg jpeg gif bmp svg webp ico")) return K_IMG;
    if (ext_in(e.name, "bin iso img o elf so zip tar gz a ko")) return K_BIN;
    return K_TEXT;
}

void kind_style(int k, int* icon, Color* col)
{
    switch (k)
    {
    case K_DIR: *icon = I_FOLDER_24; *col = 0xFFA8C7FAu; break;
    case K_LINK: *icon = I_LINK_24; *col = 0xFF7FD6E8u; break;
    case K_CODE: *icon = I_FILE_CODE_24; *col = 0xFF8CE99Au; break;
    case K_IMG: *icon = I_FILE_IMAGE_24; *col = 0xFFE599F7u; break;
    case K_BIN: *icon = I_FILE_BIN_24; *col = 0xFFFFC27Au; break;
    default: *icon = I_FILE_24; *col = 0xFFC4C7C5u; break;
    }
}

const char* err_text(int r)
{
    switch (r)
    {
    case PFS_E_PERM: return "Izin ditolak";
    case PFS_E_ROFS: return "Sistem file hanya-baca";
    case PFS_E_BUSY: return "Titik mount sedang dipakai";
    case PFS_E_EXIST: return "Nama sudah dipakai";
    case PFS_E_NOENT: return "Tidak ditemukan";
    case PFS_E_NOTDIR: return "Bukan folder";
    case PFS_E_ISDIR: return "Ini folder";
    case PFS_E_INVAL: return "Nama atau operasi tidak valid";
    case PFS_E_FBIG: return "File lebih dari 1 MB";
    default: return "Operasi gagal";
    }
}

void append_u64(char* dst, int cap, uint64_t v)
{
    char tmp[24];
    int n = 0;
    if (v == 0) tmp[n++] = '0';
    while (v && n < 23)
    {
        tmp[n++] = (char)('0' + (int)(v % 10));
        v /= 10;
    }
    char rev[24];
    for (int i = 0; i < n; ++i) rev[i] = tmp[n - 1 - i];
    rev[n] = 0;
    ui_append(dst, cap, rev);
}

/* 1,5 KB / 2,0 MB / 512 B */
void fmt_size(char* out, int cap, uint64_t n)
{
    out[0] = 0;
    if (n < 1024)
    {
        append_u64(out, cap, n);
        ui_append(out, cap, " B");
        return;
    }
    const char* unit;
    uint64_t div;
    if (n < (1ull << 20)) { unit = " KB"; div = 1ull << 10; }
    else if (n < (1ull << 30)) { unit = " MB"; div = 1ull << 20; }
    else { unit = " GB"; div = 1ull << 30; }
    uint64_t t = n * 10 / div;
    append_u64(out, cap, t / 10);
    ui_append(out, cap, ",");
    append_u64(out, cap, t % 10);
    ui_append(out, cap, unit);
}

/* 1.234.567 */
void fmt_grouped(char* out, int cap, uint64_t n)
{
    char d[24];
    d[0] = 0;
    append_u64(d, 24, n);
    int len = ui_len(d);
    out[0] = 0;
    int pos = 0;
    for (int i = 0; i < len && pos < cap - 2; ++i)
    {
        if (i && (len - i) % 3 == 0) out[pos++] = '.';
        out[pos++] = d[i];
    }
    out[pos] = 0;
}

void fmt_date(char* out, int cap, uint64_t epoch)
{
    out[0] = 0;
    if (epoch == 0)
    {
        ui_append(out, cap, "-");
        return;
    }
    PlatSysInfo si;
    plat_sysinfo(&si);
    long long t = (long long)epoch + (long long)si.tz_minutes * 60;
    long long days = t / 86400;
    long long rem = t % 86400;
    if (rem < 0)
    {
        rem += 86400;
        --days;
    }
    long long z = days + 719468;
    long long era = (z >= 0 ? z : z - 146096) / 146097;
    long long doe = z - era * 146097;
    long long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    long long y = yoe + era * 400;
    long long doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    long long mp = (5 * doy + 2) / 153;
    long long d = doy - (153 * mp + 2) / 5 + 1;
    long long m = mp < 10 ? mp + 3 : mp - 9;
    if (m <= 2) ++y;
    static const char* const mon[12] = {"Jan", "Feb", "Mar", "Apr", "Mei", "Jun", "Jul", "Agu", "Sep", "Okt", "Nov", "Des"};
    ui_append_int(out, cap, (int)d, 0);
    ui_append(out, cap, " ");
    ui_append(out, cap, mon[(m - 1) % 12]);
    ui_append(out, cap, " ");
    ui_append_int(out, cap, (int)y, 0);
    ui_append(out, cap, ", ");
    ui_append_int(out, cap, (int)(rem / 3600), 2);
    ui_append(out, cap, ":");
    ui_append_int(out, cap, (int)(rem % 3600 / 60), 2);
}

void fmt_mode(char* out, int cap, uint32_t mode)
{
    out[0] = 0;
    char b[10];
    for (int i = 0; i < 9; ++i)
    {
        int bit = 8 - i;
        b[i] = (mode >> bit) & 1 ? "rwx"[i % 3] : '-';
    }
    b[9] = 0;
    ui_append(out, cap, b);
    ui_append(out, cap, " (");
    ui_append_int(out, cap, (int)((mode >> 6) & 7), 0);
    ui_append_int(out, cap, (int)((mode >> 3) & 7), 0);
    ui_append_int(out, cap, (int)(mode & 7), 0);
    ui_append(out, cap, ")");
}

/* ---- toast / flash ---------------------------------------------------------------------------------------------------- */
constexpr int TOAST_MS = 2200;
constexpr int FLASH_MS = 1400;

Rect toast_rect()
{
    int w = ui_text_width(F400_14, s_toast, 0) + CSS(48);
    int x = (VWQ - w) / 2;
    return ui_rect_q6(x - 64, CSS(944) - 64, w + 128, CSS(44) + 128);
}

void show_toast(const char* msg)
{
    ui_copy(s_toast, (int)sizeof(s_toast), msg);
    s_toast_on = 1;
    s_toast_t = gui_now();
    app_invalidate(toast_rect());
}

int toast_alpha(uint32_t now)
{
    int el = (int)(now - s_toast_t);
    if (el < 0) el = 0;
    if (el < 150) return el * 255 / 150;
    if (el > TOAST_MS - 250) return clampi((TOAST_MS - el) * 255 / 250, 0, 255);
    return 255;
}

/* ---- the listing ------------------------------------------------------------------------------------------------------- */
int before(const PlatFsEntry& a, const PlatFsEntry& b)
{
    int da = is_dirish(a), db = is_dirish(b);
    if (da != db) return da;
    if (s_sort == 1 && !da && a.size != b.size) return a.size > b.size;
    int c = name_cmp(a.name, b.name);
    if (c) return c < 0;
    return ui_eq(a.name, b.name) ? 0 : 1;
}

void refilter()
{
    s_nvis = 0;
    for (int i = 0; i < s_nent; ++i)
    {
        if (!s_show_hidden && s_ent[i].name[0] == '.') continue;
        int j = s_nvis++;
        while (j > 0 && before(s_ent[i], s_ent[s_vis[j - 1]]))
        {
            s_vis[j] = s_vis[j - 1];
            --j;
        }
        s_vis[j] = i;
    }
}

int list_extra_h() { return (s_total > s_nent ? CSS(40) : 0); }
int rows_origin() { return CSS(HEAD_H) + (at_root() ? CSS(STORE_H) : CSS(8)) - s_sc.pos; }
int list_content_h() { return (at_root() ? CSS(STORE_H) : CSS(8)) + s_nvis * CSS(ROW_H) + list_extra_h() + CSS(100); }
void list_update_scroll() { scroller_set_max(&s_sc, list_content_h() - (VHQ - CSS(HEAD_H))); }

int load_dir(const char* path)
{
    int total = 0;
    int r = plat_fs_list(path, s_ent, NENT, &total);
    if (r < 0) return r;
    s_nent = r;
    s_total = total;
    return 0;
}

void reload()
{
    int r;
    for (;;)
    {
        r = load_dir(s_path);
        if (r >= 0) break;
        if (r == PFS_E_NOENT && !at_root())
        {
            path_parent(s_path);                          /* the folder is gone: go up to one that exists */
            if (s_hist_n > 0) --s_hist_n;
            continue;
        }
        break;
    }
    if (r < 0)
    {
        s_nent = s_total = 0;
        show_toast(err_text(r));
    }
    plat_fs_space(&s_sp_total, &s_sp_used);
    refilter();
    list_update_scroll();
}

/* scrolls the list so that the visible row k can be seen */
void reveal_row(int k)
{
    int top = k * CSS(ROW_H) + (at_root() ? CSS(STORE_H) : CSS(8));
    int view = VHQ - CSS(HEAD_H);
    int p = s_sc.pos;
    if (top < p) p = top;
    else if (top + CSS(ROW_H) > p + view) p = top + CSS(ROW_H) - view;
    s_sc.pos = clampi(p, 0, s_sc.max);
    s_sc.vel = 0;
}

void flash_name(const char* name)
{
    for (int k = 0; k < s_nvis; ++k)
        if (ui_eq(s_ent[s_vis[k]].name, name))
        {
            reveal_row(k);
            ui_copy(s_flash_name, (int)sizeof(s_flash_name), name);
            s_flash_on = 1;
            s_flash_t = gui_now();
            return;
        }
}

/* ---- viewer ------------------------------------------------------------------------------------------------------------- */
void viewer_free()
{
    if (s_vdata) plat_free(s_vdata);
    if (s_vrows) plat_free(s_vrows);
    s_vdata = 0;
    s_vrows = 0;
    s_vlen = s_vnrows = 0;
}

/* one source character of a text file: bytes used, the character drawn (0 = nothing) and the columns it covers */
void text_step(const uint8_t* p, int avail, int col, int* adv, char* ch, int* w)
{
    uint8_t c = p[0];
    *adv = 1;
    *w = 1;
    *ch = '.';
    if (c == '\t')
    {
        *ch = ' ';
        *w = 4 - (col & 3);
        return;
    }
    if (c == '\r')
    {
        *ch = 0;
        *w = 0;
        return;
    }
    if (c >= 32 && c < 127)
    {
        *ch = (char)c;
        return;
    }
    int need = c >= 0xC2 && c <= 0xDF ? 1 : (c >= 0xE0 && c <= 0xEF ? 2 : (c >= 0xF0 && c <= 0xF4 ? 3 : 0));
    if (need && avail > need)
    {
        int ok = 1;
        for (int i = 0; i < need; ++i)
            if ((p[1 + i] & 0xC0) != 0x80) ok = 0;
        if (ok)
        {
            *adv = need + 1;
            *ch = '?';
        }
    }
}

int looks_binary()
{
    int n = s_vlen < 4096 ? s_vlen : 4096;
    for (int i = 0; i < n; ++i)
    {
        uint8_t c = s_vdata[i];
        if (c == 0 || c == 127 || (c < 32 && c != '\t' && c != '\n' && c != '\r' && c != 12)) return 1;
    }
    return 0;
}

void push_row(int* n, int start, int len)
{
    s_vrows[*n].off = (uint32_t)start;
    s_vrows[*n].len = (uint32_t)len;
    ++*n;
}

void build_rows()
{
    s_vcut = 0;
    if (s_vhex)
    {
        s_vnrows = (s_vlen + 7) / 8;
        return;
    }
    int n = 0, i = 0, start = 0, col = 0;
    while (i < s_vlen)
    {
        if (n >= MAX_VROWS)
        {
            s_vcut = 1;
            break;
        }
        if (s_vdata[i] == '\n')
        {
            push_row(&n, start, i - start);
            ++i;
            start = i;
            col = 0;
            continue;
        }
        int adv, w;
        char ch;
        text_step(s_vdata + i, s_vlen - i, col, &adv, &ch, &w);
        if (col + w > COLS && col > 0)
        {
            push_row(&n, start, i - start);
            start = i;
            col = 0;
            continue;
        }
        col += w;
        i += adv;
    }
    if (!s_vcut && start < s_vlen) push_row(&n, start, s_vlen - start);
    s_vnrows = n;
}

void text_row_string(const VRow& r, char* out)
{
    int col = 0, n = 0;
    uint32_t i = r.off, end = r.off + r.len;
    while (i < end && n < COLS)
    {
        int adv, w;
        char ch;
        text_step(s_vdata + i, s_vlen - (int)i, col, &adv, &ch, &w);
        i += (uint32_t)adv;
        for (int k = 0; k < w && n < COLS; ++k) out[n++] = ch;
        col += w;
    }
    out[n] = 0;
}

void hex_row_strings(int k, char* off, char* hex, char* asc)
{
    static const char D[] = "0123456789ABCDEF";
    int base = k * 8;
    off[0] = D[(base >> 12) & 15];
    off[1] = D[(base >> 8) & 15];
    off[2] = D[(base >> 4) & 15];
    off[3] = D[base & 15];
    off[4] = 0;
    int h = 0, a = 0;
    asc[a++] = '|';
    for (int i = 0; i < 8; ++i)
    {
        if (base + i < s_vlen)
        {
            uint8_t c = s_vdata[base + i];
            hex[h++] = D[c >> 4];
            hex[h++] = D[c & 15];
            asc[a++] = c >= 32 && c < 127 ? (char)c : '.';
        }
        else
        {
            hex[h++] = ' ';
            hex[h++] = ' ';
            asc[a++] = ' ';
        }
        if (i < 7) hex[h++] = ' ';
    }
    hex[h] = 0;
    asc[a++] = '|';
    asc[a] = 0;
}

int viewer_note() { return s_vtotal > (uint64_t)s_vlen || s_vcut; }
int viewer_content_h() { return q6(VTOP_PX + s_vnrows * VROW_PX + (viewer_note() ? 40 : 0) + 24); }
void viewer_update_scroll() { scroller_set_max(&s_vsc, viewer_content_h() - (VHQ - CSS(HEAD_H))); }

void error_dialog(const char* what, const char* name, int r);

int viewer_open(const char* path, const char* name)
{
    viewer_free();
    s_vdata = (uint8_t*)plat_alloc(VMAX);
    s_vrows = (VRow*)plat_alloc((unsigned long)MAX_VROWS * sizeof(VRow));
    if (!s_vdata || !s_vrows)
    {
        viewer_free();
        error_dialog("Tidak bisa membuka", name, -1000);
        return -1;
    }
    int n = 0;
    uint64_t total = 0;
    int r = plat_fs_read(path, s_vdata, VMAX, &n, &total);
    if (r < 0)
    {
        viewer_free();
        error_dialog("Tidak bisa membuka", name, r);
        return r;
    }
    s_vlen = n;
    s_vtotal = total;
    s_vhex = looks_binary();
    build_rows();
    ui_copy(s_vpath, (int)sizeof(s_vpath), path);
    ui_copy(s_vname, (int)sizeof(s_vname), name);
    scroller_init(&s_vsc);
    viewer_update_scroll();
    s_page = 1;
    return 0;
}

void viewer_close()
{
    viewer_free();
    s_page = 0;
    app_invalidate_all();
}

/* ---- overlays ----------------------------------------------------------------------------------------------------------- */
int dlg_has_field() { return s_dk == DK_RENAME || s_dk == DK_NEWDIR || s_dk == DK_NEWFILE; }
int dlg_has_cancel() { return s_dk != DK_INFO && s_dk != DK_ERROR; }

struct Geo
{
    int x, y, w, h;
};

Geo dlg_geo()
{
    Geo g;
    g.w = CSS(600);
    switch (s_dk)
    {
    case DK_DELETE:
    case DK_ERROR:
    {
        int lines = ui_text_lines(F400_14, g.w - CSS(56), s_dmsg);
        g.h = CSS(66 + 4 + 16 + 44 + 24) + clampi(lines, 1, 5) * CSS(20);
        break;
    }
    case DK_INFO: g.h = CSS(66 + 8 + 44 + 24) + s_in * CSS(34); break;
    default: g.h = CSS(228); break;
    }
    g.x = (VWQ - g.w) / 2;
    g.y = dlg_has_field() ? CSS(110) : (VHQ - g.h) / 2 - CSS(40);
    return g;
}

Rect dlg_field_rect()
{
    Geo g = dlg_geo();
    return ui_rect_q6(g.x + CSS(24), g.y + CSS(72), g.w - CSS(48), CSS(52));
}

void dlg_buttons(const Geo& g, int* okx, int* cx, int* by, int* bw, int* bh)
{
    *bw = CSS(96);
    *bh = CSS(44);
    *okx = g.x + g.w - CSS(24) - *bw;
    *cx = *okx - CSS(8) - *bw;
    *by = g.y + g.h - CSS(24) - *bh;
}

int sheet_h() { return CSS(56 + s_sh_n * SHEET_ROW + 44); }

void sheet_clear()
{
    s_sh_n = 0;
}

void sheet_add(int act, int icon, const char* label, int danger)
{
    if (s_sh_n >= 4) return;
    s_sh_act[s_sh_n] = act;
    s_sh_icon[s_sh_n] = icon;
    s_sh_danger[s_sh_n] = danger;
    ui_copy(s_sh_label[s_sh_n], (int)sizeof(s_sh_label[0]), label);
    ++s_sh_n;
}

void overlay_open(int kind)
{
    s_ov = kind;
    s_ov_t = gui_now();
    app_set_backdrop(0);
    app_invalidate_all();
}

void overlay_close()
{
    s_ov = OV_NONE;
    s_dk = 0;
    app_keyboard_hide();
    app_set_backdrop(0);
    app_invalidate_all();
}

int overlay_fade(uint32_t now)
{
    int el = (int)(now - s_ov_t);
    return el >= 150 ? 255 : (el < 0 ? 0 : el * 255 / 150);
}

void show_field_keyboard() { app_keyboard_show(KB_TEXT, dlg_field_rect()); }

int set_target_entry(int idx)
{
    if (path_join(s_tgt_path, PATH_MAX, s_path, s_ent[idx].name) != 0)
    {
        show_toast("Path terlalu panjang");
        return -1;
    }
    ui_copy(s_tgt_name, (int)sizeof(s_tgt_name), s_ent[idx].name);
    s_tgt_idx = idx;
    return 0;
}

void set_target_viewer()
{
    ui_copy(s_tgt_path, PATH_MAX, s_vpath);
    ui_copy(s_tgt_name, (int)sizeof(s_tgt_name), s_vname);
    s_tgt_idx = -1;
}

void set_target_dir()
{
    ui_copy(s_tgt_path, PATH_MAX, s_path);
    ui_copy(s_tgt_name, (int)sizeof(s_tgt_name), at_root() ? "/" : base_of(s_path));
    s_tgt_idx = -1;
}

void info_row(const char* label, const char* value)
{
    if (s_in >= 8) return;
    ui_copy(s_ilabel[s_in], (int)sizeof(s_ilabel[0]), label);
    ui_copy(s_ival[s_in], (int)sizeof(s_ival[0]), value);
    ++s_in;
}

void build_info()
{
    s_in = 0;
    PlatFsStat st;
    if (plat_fs_stat(s_tgt_path, &st) != 0)
    {
        info_row("Nama", s_tgt_name);
        info_row("Status", "Tidak ditemukan");
        return;
    }
    char b[100];
    info_row("Nama", s_tgt_name);
    info_row("Jenis", st.type == PFS_DIR ? "Folder" : (st.type == PFS_LINK ? "Tautan simbolik" : "File"));
    {
        char loc[PATH_MAX];
        ui_copy(loc, PATH_MAX, s_tgt_path);
        if (loc[0] == '/' && loc[1] == 0) ui_copy(b, (int)sizeof(b), "-");
        else
        {
            path_parent(loc);
            ui_copy(b, (int)sizeof(b), loc);
        }
        info_row("Lokasi", b);
    }
    if (st.type == PFS_DIR)
    {
        b[0] = 0;
        ui_append_int(b, (int)sizeof(b), (int)st.items, 0);
        ui_append(b, (int)sizeof(b), " item");
        info_row("Isi", b);
    }
    else if (st.type == PFS_FILE)
    {
        char g[40], h[24];
        fmt_grouped(g, (int)sizeof(g), st.size);
        fmt_size(h, (int)sizeof(h), st.size);
        b[0] = 0;
        ui_append(b, (int)sizeof(b), g);
        ui_append(b, (int)sizeof(b), " byte (");
        ui_append(b, (int)sizeof(b), h);
        ui_append(b, (int)sizeof(b), ")");
        info_row("Ukuran", b);
    }
    else
        info_row("Tautan ke", st.target);
    fmt_mode(b, (int)sizeof(b), st.mode);
    info_row("Izin", b);
    if (st.uid == 0 && st.gid == 0) ui_copy(b, (int)sizeof(b), "root");
    else
    {
        b[0] = 0;
        ui_append(b, (int)sizeof(b), "uid ");
        ui_append_int(b, (int)sizeof(b), (int)st.uid, 0);
        ui_append(b, (int)sizeof(b), " / gid ");
        ui_append_int(b, (int)sizeof(b), (int)st.gid, 0);
    }
    info_row("Pemilik", b);
    fmt_date(b, (int)sizeof(b), st.mtime);
    info_row("Diubah", b);
}

void error_dialog(const char* what, const char* name, int r)
{
    s_dmsg[0] = 0;
    ui_append(s_dmsg, (int)sizeof(s_dmsg), what);
    ui_append(s_dmsg, (int)sizeof(s_dmsg), " \"");
    ui_append(s_dmsg, (int)sizeof(s_dmsg), name);
    ui_append(s_dmsg, (int)sizeof(s_dmsg), "\": ");
    ui_append(s_dmsg, (int)sizeof(s_dmsg), r == -1000 ? "Memori tidak cukup" : err_text(r));
    s_dk = DK_ERROR;
    app_keyboard_hide();
    overlay_open(OV_DIALOG);
}

void dialog_open(int kind)
{
    s_dk = kind;
    s_derr[0] = 0;
    tf_init(&s_tf, 63);
    s_caret_on = 1;
    s_caret_t = gui_now();
    switch (kind)
    {
    case DK_RENAME:
        ui_copy(s_tf.text, (int)sizeof(s_tf.text), s_tgt_name);
        s_tf.len = s_tf.caret = ui_len(s_tf.text);
        break;
    case DK_DELETE:
    {
        PlatFsStat st;
        s_dmsg[0] = 0;
        if (plat_fs_stat(s_tgt_path, &st) == 0 && st.type == PFS_DIR)
        {
            ui_append(s_dmsg, (int)sizeof(s_dmsg), "Folder \"");
            ui_append(s_dmsg, (int)sizeof(s_dmsg), s_tgt_name);
            ui_append(s_dmsg, (int)sizeof(s_dmsg), "\" dan seluruh isinya (");
            ui_append_int(s_dmsg, (int)sizeof(s_dmsg), (int)st.items, 0);
            ui_append(s_dmsg, (int)sizeof(s_dmsg), " item) akan dihapus permanen.");
        }
        else
        {
            ui_append(s_dmsg, (int)sizeof(s_dmsg), "\"");
            ui_append(s_dmsg, (int)sizeof(s_dmsg), s_tgt_name);
            ui_append(s_dmsg, (int)sizeof(s_dmsg), "\" akan dihapus permanen.");
        }
        break;
    }
    case DK_INFO: build_info(); break;
    default: break;
    }
    overlay_open(OV_DIALOG);
    if (dlg_has_field()) show_field_keyboard();
    else app_keyboard_hide();
}

/* a valid name: not empty, no slash, not "." / "..", at most 63 bytes; trimmed. 0 = ok, else a message */
const char* check_name(const char* raw, char* out, int cap)
{
    int a = 0, n = ui_len(raw);
    while (a < n && raw[a] == ' ') ++a;
    while (n > a && raw[n - 1] == ' ') --n;
    if (n <= a) return "Nama tidak boleh kosong";
    if (n - a > 63 || n - a >= cap) return "Nama terlalu panjang (maks 63)";
    int m = 0;
    for (int i = a; i < n; ++i)
    {
        if (raw[i] == '/') return "Nama tidak boleh memuat /";
        out[m++] = raw[i];
    }
    out[m] = 0;
    if (ui_eq(out, ".") || ui_eq(out, "..")) return "Nama tidak valid";
    return 0;
}

void dialog_ok()
{
    switch (s_dk)
    {
    case DK_RENAME:
    case DK_NEWDIR:
    case DK_NEWFILE:
    {
        char name[64];
        const char* bad = check_name(s_tf.text, name, (int)sizeof(name));
        if (bad)
        {
            ui_copy(s_derr, (int)sizeof(s_derr), bad);
            app_invalidate_all();
            return;
        }
        char np[PATH_MAX];
        int r;
        if (s_dk == DK_RENAME)
        {
            if (ui_eq(name, s_tgt_name))
            {
                overlay_close();
                return;
            }
            char dir[PATH_MAX];
            ui_copy(dir, PATH_MAX, s_tgt_path);
            path_parent(dir);
            if (path_join(np, PATH_MAX, dir, name) != 0)
            {
                ui_copy(s_derr, (int)sizeof(s_derr), "Path terlalu panjang");
                app_invalidate_all();
                return;
            }
            r = plat_fs_rename(s_tgt_path, np);
        }
        else
        {
            if (path_join(np, PATH_MAX, s_path, name) != 0)
            {
                ui_copy(s_derr, (int)sizeof(s_derr), "Path terlalu panjang");
                app_invalidate_all();
                return;
            }
            r = s_dk == DK_NEWDIR ? plat_fs_mkdir(np) : plat_fs_create(np);
        }
        if (r < 0)
        {
            ui_copy(s_derr, (int)sizeof(s_derr), err_text(r));
            app_invalidate_all();
            return;
        }
        int was = s_dk;
        overlay_close();
        if (was == DK_RENAME && s_page == 1)
        {
            ui_copy(s_vpath, (int)sizeof(s_vpath), np);
            ui_copy(s_vname, (int)sizeof(s_vname), name);
        }
        reload();
        if (s_page == 0) flash_name(name);
        show_toast(was == DK_RENAME ? "Nama diubah" : (was == DK_NEWDIR ? "Folder dibuat" : "File dibuat"));
        return;
    }
    case DK_DELETE:
    {
        int r = plat_fs_remove(s_tgt_path);
        if (r < 0)
        {
            error_dialog("Tidak bisa menghapus", s_tgt_name, r);
            return;
        }
        overlay_close();
        if (s_page == 1) viewer_close();
        reload();
        show_toast("Dihapus");
        return;
    }
    default:
        overlay_close();
        return;
    }
}

/* ---- navigation ----------------------------------------------------------------------------------------------------------- */
void enter_dir(const char* name)
{
    char np[PATH_MAX];
    if (path_join(np, PATH_MAX, s_path, name) != 0)
    {
        show_toast("Path terlalu panjang");
        return;
    }
    int keep_n = s_nent, keep_t = s_total;
    int r = load_dir(np);
    if (r < 0)
    {
        s_nent = keep_n;
        s_total = keep_t;
        error_dialog("Tidak bisa membuka", name, r);
        return;
    }
    if (s_hist_n < 24) s_hist[s_hist_n++] = s_sc.pos;
    ui_copy(s_path, PATH_MAX, np);
    plat_fs_space(&s_sp_total, &s_sp_used);
    refilter();
    scroller_init(&s_sc);
    list_update_scroll();
    app_invalidate_all();
}

void go_up()
{
    if (at_root()) return;
    char np[PATH_MAX];
    ui_copy(np, PATH_MAX, s_path);
    path_parent(np);
    int keep_n = s_nent, keep_t = s_total;
    int r = load_dir(np);
    if (r < 0)
    {
        s_nent = keep_n;
        s_total = keep_t;
        error_dialog("Tidak bisa membuka", at_root() ? "/" : base_of(np), r);
        return;
    }
    ui_copy(s_path, PATH_MAX, np);
    plat_fs_space(&s_sp_total, &s_sp_used);
    refilter();
    scroller_init(&s_sc);
    list_update_scroll();
    if (s_hist_n > 0) s_sc.pos = clampi(s_hist[--s_hist_n], 0, s_sc.max);
    app_invalidate_all();
}

void open_entry(int idx)
{
    if (idx < 0 || idx >= s_nent) return;
    const PlatFsEntry& e = s_ent[idx];
    if (is_dirish(e))
    {
        enter_dir(e.name);
        return;
    }
    char p[PATH_MAX];
    if (path_join(p, PATH_MAX, s_path, e.name) != 0)
    {
        show_toast("Path terlalu panjang");
        return;
    }
    if (viewer_open(p, e.name) == 0) app_invalidate_all();
}

void open_new_sheet()
{
    sheet_clear();
    ui_copy(s_sh_title, (int)sizeof(s_sh_title), "Buat baru");
    sheet_add(A_NEWDIR, I_FOLDER_PLUS_24, "Folder baru", 0);
    sheet_add(A_NEWFILE, I_FILE_24, "File baru", 0);
    overlay_open(OV_SHEET);
}

void open_menu_sheet()
{
    sheet_clear();
    ui_copy(s_sh_title, (int)sizeof(s_sh_title), "Menu");
    sheet_add(A_HIDDEN, I_FOLDER_OPEN_24, s_show_hidden ? "Sembunyikan file tersembunyi" : "Tampilkan file tersembunyi", 0);
    sheet_add(A_SORT, I_ARROW_DOWN_24, s_sort ? "Urutkan menurut nama" : "Urutkan menurut ukuran", 0);
    sheet_add(A_REFRESH, I_HISTORY_24, "Segarkan", 0);
    sheet_add(A_DIRINFO, I_INFO_24, "Info folder", 0);
    overlay_open(OV_SHEET);
}

void open_item_sheet(int idx)
{
    if (set_target_entry(idx) != 0) return;
    sheet_clear();
    ui_copy(s_sh_title, (int)sizeof(s_sh_title), s_tgt_name);
    sheet_add(A_OPEN, I_FOLDER_OPEN_24, "Buka", 0);
    sheet_add(A_RENAME, I_PENCIL_24, "Ubah nama", 0);
    sheet_add(A_DELETE, I_TRASH_24, "Hapus", 1);
    sheet_add(A_INFO, I_INFO_24, "Info", 0);
    overlay_open(OV_SHEET);
}

void open_view_sheet()
{
    set_target_viewer();
    sheet_clear();
    ui_copy(s_sh_title, (int)sizeof(s_sh_title), s_vname);
    sheet_add(A_RENAME, I_PENCIL_24, "Ubah nama", 0);
    sheet_add(A_DELETE, I_TRASH_24, "Hapus", 1);
    sheet_add(A_INFO, I_INFO_24, "Info", 0);
    overlay_open(OV_SHEET);
}

void sheet_act(int act)
{
    int idx = s_tgt_idx;
    s_ov = OV_NONE;
    app_invalidate_all();
    switch (act)
    {
    case A_OPEN: open_entry(idx); break;
    case A_RENAME: dialog_open(DK_RENAME); break;
    case A_DELETE: dialog_open(DK_DELETE); break;
    case A_INFO: dialog_open(DK_INFO); break;
    case A_NEWDIR: dialog_open(DK_NEWDIR); break;
    case A_NEWFILE: dialog_open(DK_NEWFILE); break;
    case A_HIDDEN:
        s_show_hidden = !s_show_hidden;
        refilter();
        list_update_scroll();
        show_toast(s_show_hidden ? "File tersembunyi ditampilkan" : "File tersembunyi disembunyikan");
        break;
    case A_SORT:
        s_sort = !s_sort;
        refilter();
        show_toast(s_sort ? "Diurutkan menurut ukuran" : "Diurutkan menurut nama");
        break;
    case A_REFRESH:
        reload();
        show_toast("Disegarkan");
        break;
    case A_DIRINFO:
        set_target_dir();
        dialog_open(DK_INFO);
        break;
    default: break;
    }
}

/* ---- painting -------------------------------------------------------------------------------------------------------------- */
void paint_header(Surface& s, const Rect& c, const char* title, const char* sub, int back_dim)
{
    fillr(s, c, 0, 0, VWQ, CSS(HEAD_H), C_BG);
    fillr(s, c, 0, CSS(HEAD_H - 1), VWQ, CSS(1), C_CARD);
    if (s_press == H_BACK && s_press_in) ui_fill(s, &c, CSS(2), CSS(6), CSS(44), CSS(44), CSS(22), C_CARD);
    if (s_press == H_MENU && s_press_in) ui_fill(s, &c, CSS(670), CSS(6), CSS(44), CSS(44), CSS(22), C_CARD);
    ui_icon_center(s, &c, I_ARROW_LEFT_24, CSS(24), CSS(28), back_dim ? C_DIM : C_HICON);
    int ny = CSS(11) + CSS(1) / 2;
    ui_text_fit(s, &c, F500_16, FF_ROBOTO, CSS(60), ny, CSS(L16), CSS(600), title, C_WHITE);
    ui_text_fit(s, &c, F400_12, FF_ROBOTO, CSS(60), ny + CSS(L16), CSS(L12), CSS(600), sub, C_MUTED);
    ui_icon_center(s, &c, I_DOTS_VERTICAL_24, CSS(692), CSS(28), C_HICON);
}

void paint_storage(Surface& s, const Rect& c, int y)
{
    int x = CSS(16), w = CSS(688), h = CSS(88);
    ui_fill(s, &c, x, y, w, h, CSS(22), C_CARD);
    ui_fill(s, &c, x + CSS(16), y + CSS(14), CSS(44), CSS(44), CSS(22), color_mix(C_CARD, C_ACC, 38));
    ui_icon_center(s, &c, I_HARDDISK_22, x + CSS(38), y + CSS(36), C_ACC);
    ui_text(s, &c, F500_16, FF_ROBOTO, x + CSS(76), y + CSS(14), CSS(L16), "Penyimpanan", C_WHITE, 0);
    char a[24], b[24], t[72];
    fmt_size(a, (int)sizeof(a), s_sp_used);
    fmt_size(b, (int)sizeof(b), s_sp_total);
    t[0] = 0;
    ui_append(t, (int)sizeof(t), a);
    ui_append(t, (int)sizeof(t), " terpakai dari ");
    ui_append(t, (int)sizeof(t), b);
    ui_text_fit(s, &c, F400_13, FF_ROBOTO, x + CSS(76), y + CSS(14 + L16 + 3), CSS(L13), w - CSS(92), t, C_MUTED);
    int bx = x + CSS(16), bw = w - CSS(32), by = y + h - CSS(20);
    ui_fill(s, &c, bx, by, bw, CSS(6), CSS(3), C_TRACK);
    if (s_sp_total)
    {
        long long fw = (long long)bw * (long long)(s_sp_used > s_sp_total ? s_sp_total : s_sp_used) / (long long)s_sp_total;
        if (fw < CSS(6) && s_sp_used) fw = CSS(6);
        if (fw > 0) ui_fill(s, &c, bx, by, (int)fw, CSS(6), CSS(3), C_ACC);
    }
}

void paint_row(Surface& s, const Rect& c, int k, int y, uint32_t now)
{
    const PlatFsEntry& e = s_ent[s_vis[k]];
    int h = CSS(ROW_H);
    if (s_press == H_ROW + k && s_press_in) ui_fill(s, &c, 0, y, VWQ, h, 0, C_PRESS);
    if (s_flash_on && ui_eq(e.name, s_flash_name))
    {
        int el = (int)(now - s_flash_t);
        int a = el >= FLASH_MS ? 0 : 255 - el * 255 / FLASH_MS;
        if (a > 0) ui_fill(s, &c, 0, y, VWQ, h, 0, alpha(rgbp(168, 199, 250, 22), a));
    }
    int kind = kind_of(e), icon;
    Color col;
    kind_style(kind, &icon, &col);
    int cy = y + h / 2;
    ui_fill(s, &c, CSS(16), cy - CSS(22), CSS(44), CSS(44), CSS(14), color_mix(C_WIN, col, 38));
    ui_icon_center(s, &c, icon, CSS(38), cy, col);
    int blk = CSS(L16 + 3 + L13);
    int ty = y + (h - blk) / 2;
    ui_text_fit(s, &c, F500_16, FF_ROBOTO, CSS(76), ty, CSS(L16), CSS(656 - 76), e.name, e.name[0] == '.' ? C_MUTED : C_WHITE);
    char sub[40];
    sub[0] = 0;
    if (e.type == PFS_DIR)
    {
        if (e.items == 0) ui_append(sub, (int)sizeof(sub), "Kosong");
        else
        {
            ui_append_int(sub, (int)sizeof(sub), (int)e.items, 0);
            ui_append(sub, (int)sizeof(sub), " item");
        }
    }
    else if (e.type == PFS_LINK)
        ui_append(sub, (int)sizeof(sub), e.link_dir ? "Tautan ke folder" : "Tautan");
    else
        fmt_size(sub, (int)sizeof(sub), e.size);
    ui_text_fit(s, &c, F400_13, FF_ROBOTO, CSS(76), ty + CSS(L16 + 3), CSS(L13), CSS(656 - 76), sub, C_MUTED);
    if (s_press == H_ROWMENU + k && s_press_in) ui_fill(s, &c, CSS(664), cy - CSS(22), CSS(44), CSS(44), CSS(22), C_CARD);
    ui_icon_center(s, &c, I_DOTS_VERTICAL_24, CSS(686), cy, C_MUTED);
    fillr(s, c, CSS(76), y + h - CSS(1), CSS(644), CSS(1), C_CARD);
}

void paint_list(Surface& s, const Rect& c, uint32_t now)
{
    char title[70], sub[PATH_MAX + 24];
    ui_copy(title, (int)sizeof(title), at_root() ? "Penyimpanan" : base_of(s_path));
    sub[0] = 0;
    ui_append_int(sub, (int)sizeof(sub), s_nvis, 0);
    ui_append(sub, (int)sizeof(sub), " item  ·  ");
    ui_append(sub, (int)sizeof(sub), s_path);
    paint_header(s, c, title, sub, at_root());
    Rect lc = rect_intersect(c, rect_make(0, q6_floor(CSS(HEAD_H)), 512, 768 - q6_floor(CSS(HEAD_H))));
    if (!rect_empty(lc))
    {
        int y0 = rows_origin();
        if (at_root()) paint_storage(s, lc, CSS(HEAD_H) + CSS(8) - s_sc.pos);
        if (s_nvis == 0)
        {
            int cy = CSS(HEAD_H) + (at_root() ? CSS(STORE_H) : 0) + CSS(150) - s_sc.pos;
            ui_icon_center(s, &lc, I_FOLDER_OUTLINE_40, CSS(360), cy, C_DIM);
            ui_text_center(s, &lc, F500_16, FF_ROBOTO, 0, VWQ, cy + CSS(40), CSS(L16), s_total ? "Hanya ada file tersembunyi" : "Folder kosong", C_HICON, 0);
            ui_text_center(s, &lc, F400_13, FF_ROBOTO, 0, VWQ, cy + CSS(40 + L16 + 6), CSS(L13), "Ketuk + untuk membuat file atau folder", C_MUTED, 0);
        }
        for (int k = 0; k < s_nvis; ++k)
        {
            int y = y0 + k * CSS(ROW_H);
            if (y + CSS(ROW_H) < q6(lc.y) || y > q6(lc.y + lc.h)) continue;
            paint_row(s, lc, k, y, now);
        }
        if (s_total > s_nent)
        {
            char t[60];
            t[0] = 0;
            ui_append(t, (int)sizeof(t), "Menampilkan ");
            ui_append_int(t, (int)sizeof(t), s_nent, 0);
            ui_append(t, (int)sizeof(t), " dari ");
            ui_append_int(t, (int)sizeof(t), s_total, 0);
            ui_append(t, (int)sizeof(t), " item");
            ui_text_center(s, &lc, F400_12, FF_ROBOTO, 0, VWQ, y0 + s_nvis * CSS(ROW_H) + CSS(12), CSS(L12), t, C_MUTED, 0);
        }
    }
    ui_shadow(s, &c, CSS(642), CSS(998), CSS(60), CSS(60), CSS(20), 0, CSS(8), CSS(24), rgbp(0, 0, 0, 45));
    ui_fill(s, &c, CSS(642), CSS(998), CSS(60), CSS(60), CSS(20), C_ACC);
    ui_icon_center(s, &c, I_PLUS_32, CSS(672), CSS(1028), C_ON_ACC);
}

void paint_viewer(Surface& s, const Rect& c)
{
    char sub[96];
    fmt_size(sub, (int)sizeof(sub), s_vtotal);
    ui_append(sub, (int)sizeof(sub), s_vhex ? "  ·  biner (hex)" : "  ·  teks");
    paint_header(s, c, s_vname, sub, 0);
    Rect bc = rect_intersect(c, rect_make(0, q6_floor(CSS(HEAD_H)), 512, 768 - q6_floor(CSS(HEAD_H))));
    if (rect_empty(bc)) return;
    if (s_vlen == 0)
    {
        ui_text_center(s, &bc, F500_16, FF_ROBOTO, 0, VWQ, CSS(HEAD_H) + CSS(150), CSS(L16), "File kosong", C_HICON, 0);
        return;
    }
    int y0 = CSS(HEAD_H) + q6(VTOP_PX) - s_vsc.pos;
    int pitch = q6(VROW_PX);
    int k0 = (q6(bc.y) - y0) / pitch;
    if (k0 < 0) k0 = 0;
    for (int k = k0; k < s_vnrows; ++k)
    {
        int y = y0 + k * pitch;
        if (y > q6(bc.y + bc.h)) break;
        if (y + pitch < q6(bc.y)) continue;
        if (s_vhex)
        {
            char off[8], hex[32], asc[16];
            hex_row_strings(k, off, hex, asc);
            ui_text(s, &bc, F_MONO, FF_ROBOTO, q6(VX0), y, q6(16), off, C_MUTED, 0);
            ui_text(s, &bc, F_MONO, FF_ROBOTO, q6(VX0 + 6 * 8), y, q6(16), hex, C_TEXT, 0);
            ui_text(s, &bc, F_MONO, FF_ROBOTO, q6(VX0 + 31 * 8), y, q6(16), asc, C_MUTED, 0);
        }
        else
        {
            char row[COLS + 2];
            text_row_string(s_vrows[k], row);
            if (row[0]) ui_text(s, &bc, F_MONO, FF_ROBOTO, q6(VX0), y, q6(16), row, C_TEXT, 0);
        }
    }
    if (viewer_note())
    {
        char t[96], n[24];
        t[0] = 0;
        ui_append(t, (int)sizeof(t), "Tampilan dipotong: ");
        fmt_size(n, (int)sizeof(n), (uint64_t)s_vlen);
        ui_append(t, (int)sizeof(t), n);
        ui_append(t, (int)sizeof(t), " pertama");
        ui_text_center(s, &bc, F400_12, FF_ROBOTO, 0, VWQ, y0 + s_vnrows * pitch + q6(10), CSS(L12), t, C_MUTED, 0);
    }
}

void paint_sheet(Surface& s, const Rect& c, uint32_t now)
{
    int el = (int)(now - s_ov_t);
    if (el < 0) el = 0;
    int p = el >= 220 ? 65536 : ease_apply(EASE_OUT, el * 65536 / 220);
    int a = el >= 150 ? 255 : el * 255 / 150;
    ui_fill(s, &c, 0, 0, VWQ, VHQ, 0, alpha(rgbp(0, 0, 0, 55), a));
    int h = sheet_h();
    int y = VHQ - h + (int)((long long)h * (65536 - p) >> 16);
    ui_fill(s, &c, 0, y, VWQ, h + CSS(40), CSS(28), C_CARD);
    ui_fill(s, &c, CSS(342), y + CSS(10), CSS(36), CSS(4), CSS(2), 0xFF444746u);
    ui_text_fit(s, &c, F500_16, FF_ROBOTO, CSS(28), y + CSS(24), CSS(L16), CSS(664), s_sh_title, C_WHITE);
    for (int i = 0; i < s_sh_n; ++i)
    {
        int ry = y + CSS(56 + i * SHEET_ROW);
        if (s_press == H_SHEET + i && s_press_in) ui_fill(s, &c, 0, ry, VWQ, CSS(SHEET_ROW), 0, C_PRESS);
        Color col = s_sh_danger[i] ? C_DANGER : C_HICON;
        ui_icon_center(s, &c, s_sh_icon[i], CSS(52), ry + CSS(SHEET_ROW) / 2, col);
        ui_text(s, &c, F400_16, FF_ROBOTO, CSS(88), ry + (CSS(SHEET_ROW) - CSS(L16)) / 2, CSS(L16), s_sh_label[i], s_sh_danger[i] ? C_DANGER : C_TEXT, 0);
    }
}

void paint_dialog(Surface& s, const Rect& c, uint32_t now)
{
    int a = overlay_fade(now);
    ui_fill(s, &c, 0, 0, VWQ, VHQ, 0, alpha(rgbp(0, 0, 0, 55), a));
    Geo g = dlg_geo();
    ui_fill(s, &c, g.x, g.y, g.w, g.h, CSS(28), alpha(C_CARD, a));
    const char* title = "";
    const char* okl = "OK";
    switch (s_dk)
    {
    case DK_RENAME: title = "Ubah nama"; okl = "Simpan"; break;
    case DK_NEWDIR: title = "Folder baru"; okl = "Buat"; break;
    case DK_NEWFILE: title = "File baru"; okl = "Buat"; break;
    case DK_DELETE: title = "Hapus item?"; okl = "Hapus"; break;
    case DK_INFO: title = "Info"; okl = "Tutup"; break;
    default: title = "Gagal"; okl = "OK"; break;
    }
    ui_text(s, &c, F500_20, FF_ROBOTO, g.x + CSS(28), g.y + CSS(26), CSS(L20), title, alpha(C_WHITE, a), 0);
    if (dlg_has_field())
    {
        int fx = g.x + CSS(24), fy = g.y + CSS(72), fw = g.w - CSS(48), fh = CSS(52);
        ui_fill(s, &c, fx, fy, fw, fh, CSS(14), alpha(C_CARD2, a));
        ui_border(s, &c, fx, fy, fw, fh, CSS(14), CSS(2), alpha(C_ACC, a));
        tf_paint(&s_tf, s, &c, F400_15, FF_ROBOTO, fx + CSS(16), fy + (fh - CSS(L15)) / 2, CSS(L15), fw - CSS(32), alpha(C_WHITE, a), C_MUTED,
                 s_dk == DK_NEWDIR ? "Nama folder" : (s_dk == DK_NEWFILE ? "Nama file" : "Nama baru"), 1, s_caret_on);
        if (s_derr[0]) ui_text_fit(s, &c, F400_13, FF_ROBOTO, fx + CSS(4), fy + fh + CSS(8), CSS(L13), fw - CSS(8), s_derr, alpha(C_DANGER, a));
    }
    else if (s_dk == DK_INFO)
    {
        for (int i = 0; i < s_in; ++i)
        {
            int ry = g.y + CSS(66) + i * CSS(34);
            ui_text(s, &c, F400_13, FF_ROBOTO, g.x + CSS(28), ry + (CSS(34) - CSS(L13)) / 2, CSS(L13), s_ilabel[i], alpha(C_MUTED, a), 0);
            ui_text_fit(s, &c, F400_14, FF_ROBOTO, g.x + CSS(28 + 112), ry + (CSS(34) - CSS(L14)) / 2, CSS(L14), g.w - CSS(56 + 112), s_ival[i],
                        alpha(C_WHITE, a));
        }
    }
    else
        ui_text_wrap(s, &c, F400_14, FF_ROBOTO, g.x + CSS(28), g.y + CSS(66), CSS(20), g.w - CSS(56), s_dmsg, alpha(C_HICON, a), 5);
    int okx, cx, by, bw, bh;
    dlg_buttons(g, &okx, &cx, &by, &bw, &bh);
    int danger = s_dk == DK_DELETE;
    Color bg = danger ? C_DANGER : C_ACC, fg = danger ? C_ON_DANGER : C_ON_ACC;
    if (s_press == H_DLG_OK && s_press_in) bg = color_mix(bg, fg, 40);
    ui_fill(s, &c, okx, by, bw, bh, bh / 2, alpha(bg, a));
    ui_text_center(s, &c, F500_14, FF_ROBOTO, okx, bw, by + (bh - CSS(L14)) / 2, CSS(L14), okl, alpha(fg, a), 0);
    if (dlg_has_cancel())
    {
        if (s_press == H_DLG_CANCEL && s_press_in) ui_fill(s, &c, cx, by, bw, bh, bh / 2, alpha(C_CARD2, a));
        ui_text_center(s, &c, F500_14, FF_ROBOTO, cx, bw, by + (bh - CSS(L14)) / 2, CSS(L14), "Batal", alpha(C_ACC, a), 0);
    }
}

void paint_toast(Surface& s, const Rect& c, uint32_t now)
{
    int a = toast_alpha(now);
    if (a <= 0) return;
    int w = ui_text_width(F400_14, s_toast, 0) + CSS(48), h = CSS(44);
    int x = (VWQ - w) / 2, y = CSS(944);
    ui_fill(s, &c, x, y, w, h, h / 2, alpha(C_TOAST, a));
    ui_text_center(s, &c, F400_14, FF_ROBOTO, x, w, y + (h - CSS(L14)) / 2, CSS(L14), s_toast, alpha(C_WHITE, a), 0);
}

void paint(Surface& win, const Rect& clip)
{
    Rect c = rect_intersect(clip, surface_bounds(win));
    if (rect_empty(c)) return;
    uint32_t now = gui_now();
    fill_rect(win, c, C_WIN, 0);
    if (s_page == 0) paint_list(win, c, now);
    else paint_viewer(win, c);
    if (s_toast_on) paint_toast(win, c, now);
    if (s_ov == OV_SHEET) paint_sheet(win, c, now);
    else if (s_ov == OV_DIALOG) paint_dialog(win, c, now);
}

/* ---- input ------------------------------------------------------------------------------------------------------------------ */
int hit(int px, int py)
{
    if (s_ov == OV_DIALOG)
    {
        Geo g = dlg_geo();
        int okx, cx, by, bw, bh;
        dlg_buttons(g, &okx, &cx, &by, &bw, &bh);
        if (hit_q6(okx, by, bw, bh, px, py)) return H_DLG_OK;
        if (dlg_has_cancel() && hit_q6(cx, by, bw, bh, px, py)) return H_DLG_CANCEL;
        if (dlg_has_field())
        {
            Rect f = dlg_field_rect();
            if (hit_q6(q6(f.x), q6(f.y), q6(f.w), q6(f.h), px, py)) return H_DLG_FIELD;
        }
        return H_NONE;
    }
    if (s_ov == OV_SHEET)
    {
        int top = VHQ - sheet_h();
        if (py * 64 + 32 < top) return H_SCRIM;
        for (int i = 0; i < s_sh_n; ++i)
            if (hit_q6(0, top + CSS(56 + i * SHEET_ROW), VWQ, CSS(SHEET_ROW), px, py)) return H_SHEET + i;
        return H_NONE;
    }
    if (hit_q6(CSS(2), CSS(6), CSS(44), CSS(44), px, py)) return H_BACK;
    if (hit_q6(CSS(670), CSS(6), CSS(44), CSS(44), px, py)) return H_MENU;
    if (s_page == 0)
    {
        if (hit_q6(CSS(642), CSS(998), CSS(60), CSS(60), px, py)) return H_FAB;
        int Y = py * 64 + 32;
        if (Y >= CSS(HEAD_H))
        {
            int y0 = rows_origin();
            if (Y >= y0)
            {
                int k = (Y - y0) / CSS(ROW_H);
                if (k < s_nvis) return px * 64 + 32 >= CSS(660) ? H_ROWMENU + k : H_ROW + k;
            }
            return H_LIST;
        }
        return H_NONE;
    }
    if (py * 64 >= CSS(HEAD_H)) return H_BODY;
    return H_NONE;
}

Scroller* cur_sc() { return s_page == 0 ? &s_sc : &s_vsc; }

int is_scroll_id(int id) { return id == H_LIST || id == H_BODY || (id >= H_ROW && id < H_ROW + NENT) || (id >= H_ROWMENU && id < H_ROWMENU + NENT); }

void activate(int id)
{
    if (id >= H_SHEET && id < H_SHEET + 4)
    {
        if (id - H_SHEET < s_sh_n) sheet_act(s_sh_act[id - H_SHEET]);
        return;
    }
    if (id >= H_ROWMENU && id < H_ROWMENU + NENT)
    {
        if (id - H_ROWMENU < s_nvis) open_item_sheet(s_vis[id - H_ROWMENU]);
        return;
    }
    if (id >= H_ROW && id < H_ROW + NENT)
    {
        if (id - H_ROW < s_nvis) open_entry(s_vis[id - H_ROW]);
        return;
    }
    switch (id)
    {
    case H_BACK:
        if (s_page == 1) viewer_close();
        else go_up();
        break;
    case H_MENU:
        if (s_page == 1) open_view_sheet();
        else open_menu_sheet();
        break;
    case H_FAB: open_new_sheet(); break;
    case H_SCRIM: overlay_close(); break;
    case H_DLG_OK: dialog_ok(); break;
    case H_DLG_CANCEL: overlay_close(); break;
    case H_DLG_FIELD:
        s_caret_on = 1;
        s_caret_t = gui_now();
        show_field_keyboard();
        app_invalidate_all();
        break;
    default: break;
    }
}

int scroll_key(int key)
{
    Scroller* sc = cur_sc();
    int step = s_page == 0 ? CSS(ROW_H) : q6(3 * VROW_PX);
    int page = VHQ - CSS(HEAD_H) - step;
    int d;
    switch (key)
    {
    case KEY_UP: d = -step; break;
    case KEY_DOWN: d = step; break;
    case KEY_PGUP: d = -page; break;
    case KEY_PGDN: d = page; break;
    case KEY_HOME: d = -sc->pos; break;
    case KEY_END: d = sc->max - sc->pos; break;
    default: return 0;
    }
    int np = clampi(sc->pos + d, 0, sc->max);
    if (np != sc->pos)
    {
        sc->pos = np;
        sc->vel = 0;
        app_invalidate_all();
    }
    return 1;
}

int on_key(int key, uint32_t now)
{
    if (s_ov == OV_DIALOG)
    {
        if (key == KEY_ENTER)
        {
            dialog_ok();
            return 1;
        }
        if (key == KEY_ESC)
        {
            overlay_close();
            return 1;
        }
        if (dlg_has_field() && tf_key(&s_tf, key))
        {
            s_derr[0] = 0;
            s_caret_on = 1;
            s_caret_t = now;
            app_invalidate_all();
        }
        return 1;
    }
    if (s_ov == OV_SHEET)
    {
        if (key == KEY_ESC) overlay_close();
        return 1;
    }
    if (key == KEY_ESC || key == KEY_BACKSPACE)
    {
        if (s_page == 1)
        {
            viewer_close();
            return 1;
        }
        if (!at_root())
        {
            go_up();
            return 1;
        }
        return key == KEY_BACKSPACE;
    }
    return scroll_key(key);
}

int on_event(const Event& e)
{
    uint32_t now = e.time;
    switch (e.type)
    {
    case EV_KEY:
        return on_key(e.key, now);
    case EV_SCROLL:
        if (s_ov == OV_NONE && scroller_wheel(cur_sc(), e.scroll)) app_invalidate_all();
        return 1;
    case EV_POINTER_DOWN:
        s_press = hit(e.x, e.y);
        s_press_in = 1;
        if (is_scroll_id(s_press)) scroller_down(cur_sc(), e.y, now);
        app_invalidate_all();
        return 1;
    case EV_POINTER_MOVE:
    {
        if (s_press == H_NONE) return 1;
        Scroller* sc = cur_sc();
        if (is_scroll_id(s_press) && sc->dragging)
        {
            if (scroller_move(sc, e.y, now)) app_invalidate_all();
            int in = !scroller_was_drag(sc);
            if (in != s_press_in)
            {
                s_press_in = in;
                app_invalidate_all();
            }
            return 1;
        }
        int in = hit(e.x, e.y) == s_press;
        if (in != s_press_in)
        {
            s_press_in = in;
            app_invalidate_all();
        }
        return 1;
    }
    case EV_POINTER_UP:
    {
        int id = s_press, in = s_press_in;
        s_press = H_NONE;
        s_press_in = 0;
        Scroller* sc = cur_sc();
        int drag = 0;
        if (sc->dragging)
        {
            drag = scroller_was_drag(sc);
            scroller_up(sc, now);
        }
        app_invalidate_all();
        if (id == H_NONE || drag) return 1;
        if (is_scroll_id(id))
        {
            if (id != H_LIST && id != H_BODY && hit(e.x, e.y) == id) activate(id);
            return 1;
        }
        if (in && hit(e.x, e.y) == id) activate(id);
        return 1;
    }
    case EV_POINTER_CANCEL:
        s_press = H_NONE;
        s_press_in = 0;
        cur_sc()->dragging = 0;
        app_invalidate_all();
        return 1;
    default:
        return 0;
    }
}

void init_state()
{
    s_inited = 1;
    s_path[0] = '/';
    s_path[1] = 0;
    s_show_hidden = 0;
    s_sort = 0;
    scroller_init(&s_sc);
    scroller_init(&s_vsc);
    tf_init(&s_tf, 63);
}

void on_open()
{
    if (!s_inited) init_state();
    s_press = H_NONE;
    s_press_in = 0;
    s_ov = OV_NONE;
    s_dk = 0;
    s_toast_on = 0;
    s_flash_on = 0;
    app_keyboard_hide();
    app_set_backdrop(0);
    viewer_free();
    s_page = 0;
    s_sc.dragging = s_vsc.dragging = 0;
    reload();
    app_invalidate_all();
}

void on_close()
{
    viewer_free();
    s_page = 0;
    s_ov = OV_NONE;
    s_dk = 0;
    s_press = H_NONE;
    s_toast_on = 0;
}

int on_tick(uint32_t now)
{
    int changed = 0;
    if (s_ov == OV_DIALOG && dlg_has_field() && (int32_t)(now - s_caret_t) >= 530)
    {
        s_caret_t = now;
        s_caret_on = !s_caret_on;
        app_invalidate(dlg_field_rect());
        changed = 1;
    }
    if (s_ov != OV_NONE && (int)(now - s_ov_t) < 260)
    {
        app_invalidate_all();
        changed = 1;
    }
    app_set_backdrop(s_ov != OV_NONE ? overlay_fade(now) : 0);
    if (s_toast_on)
    {
        if ((int)(now - s_toast_t) >= TOAST_MS) s_toast_on = 0;
        app_invalidate(toast_rect());
        changed = 1;
    }
    if (s_flash_on)
    {
        if ((int)(now - s_flash_t) >= FLASH_MS) s_flash_on = 0;
        app_invalidate_all();
        changed = 1;
    }
    if (scroller_tick(cur_sc(), now))
    {
        app_invalidate_all();
        changed = 1;
    }
    return changed;
}
}   // namespace

const App app_files = {"Files", on_open, on_close, paint, on_event, on_tick};

/* ---- test hooks ---- */
void files_test_info(FilesTestInfo* o)
{
    char* z = (char*)o;
    for (unsigned i = 0; i < sizeof(*o); ++i) z[i] = 0;
    ui_copy(o->path, (int)sizeof(o->path), s_path);
    o->page = s_page;
    o->nvis = s_nvis;
    o->ntotal = s_total;
    o->overlay = s_ov;
    o->dialog = s_ov == OV_DIALOG ? s_dk : 0;
    o->sheet_n = s_ov == OV_SHEET ? s_sh_n : 0;
    o->lscroll = s_sc.pos;
    o->lmax = s_sc.max;
    o->vscroll = s_vsc.pos;
    o->vmax = s_vsc.max;
    if (s_ov == OV_DIALOG)
    {
        Geo g = dlg_geo();
        o->dlg_x = q6_floor(g.x);
        o->dlg_y = q6_floor(g.y);
        o->dlg_w = q6_floor(g.w);
        o->dlg_h = q6_floor(g.h);
        ui_copy(o->field, (int)sizeof(o->field), s_tf.text);
        ui_copy(o->err, (int)sizeof(o->err), s_derr);
        ui_copy(o->dmsg, (int)sizeof(o->dmsg), s_dmsg);
    }
    if (s_toast_on) ui_copy(o->toast, (int)sizeof(o->toast), s_toast);
    o->toast_on = s_toast_on;
    o->vlen = s_vlen;
    o->vrows = s_vnrows;
    o->vhex = s_vhex;
    o->hidden = s_show_hidden;
    o->sort = s_sort;
    o->nin = s_in;
    for (int i = 0; i < s_in; ++i) ui_copy(o->iv[i], (int)sizeof(o->iv[0]), s_ival[i]);
}

int files_test_row(int k, char* name, int cap, int* type)
{
    if (k < 0 || k >= s_nvis) return 0;
    ui_copy(name, cap, s_ent[s_vis[k]].name);
    *type = s_ent[s_vis[k]].type;
    return 1;
}

}   // namespace gui
