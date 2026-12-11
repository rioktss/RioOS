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

#include "gui/platform.h"
#include "gui_host.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * The fake machine the GUI host tests run on: heap, a controllable clock, the asset blob read from gui/assets/gui_assets.bin,
 * a 1024 x 768 frame buffer and a scripted RioOS terminal.
 */

namespace gui
{
namespace host
{
uint32_t now_ms = 1000;
int fb_w = 1024, fb_h = 768;
static uint32_t* fb_mem;
static unsigned char* blob;
static unsigned long blob_size;
unsigned present_calls;
int last_x0, last_x1, last_y0, last_y1;
unsigned long long present_rows;
unsigned long long present_px;
int fail_alloc_after = -1;            /* make plat_alloc fail after that many calls (-1: never) */
int alloc_calls;
long live_allocs;
long long live_bytes, peak_bytes;
PlatTime time_now = {2026, 9, 11, 5, 13, 0, 0};
int term_ok = 1;
uint32_t term_gen = 1;
int term_cols = 80, term_rows = 24;
int terminal_requested;
int last_term_key;
int term_key_n, term_keys[64];
int no_display;
char prefs_data[4096];
int prefs_len = -1;
int prefs_fail;
unsigned prefs_write_calls, prefs_read_calls;
int tz_set = 420;
unsigned tz_set_calls;
int web_ready = 1, web_queue_ms = 100, web_run_ms = 300, web_hold, web_busy, web_start_rc;
unsigned web_starts, web_cancels, web_releases, web_abandons;
char web_last_url[1100];
char web_urls[16][1100];
int audio_present;
int doom_state, doom_start_rc, doom_end_after, doom_menu, doom_level, doom_builtin, doom_step_ret, doom_key_n, kbd_present;
char doom_message[200];
unsigned doom_starts, doom_stops, doom_steps, doom_resyncs;
uint32_t doom_tics;
int doom_keys[512];
unsigned char doom_frame[320 * 200];
uint32_t doom_palette[256];
uint8_t kbd_held[32], kbd_pressed[32];
int audio_open_now;
unsigned audio_opens, audio_closes, audio_writes;
unsigned long long audio_frames;
int audio_peak;
int audio_rate = 44100, audio_channels = 2, audio_period = 1024;
int audio_capture_n;
short audio_capture[1 << 18];
static uint32_t audio_busy_until;      /* fake clock time at which everything handed over has been played */

void prefs_clear()
{
    prefs_len = -1;
    prefs_data[0] = 0;
    prefs_fail = 0;
    prefs_write_calls = prefs_read_calls = 0;
}

void audio_reset()
{
    audio_opens = audio_closes = audio_writes = 0;
    audio_frames = 0;
    audio_peak = 0;
    audio_capture_n = 0;
    audio_busy_until = 0;
}

int audio_zero_crossings(int from, int to)
{
    int n = 0;
    if (to > audio_capture_n) to = audio_capture_n;
    for (int i = from + 1; i < to; ++i)
        if ((audio_capture[i - 1] < 0) != (audio_capture[i] < 0)) ++n;
    return n;
}

void set_frame_buffer(int w, int h)
{
    free(fb_mem);
    fb_w = w;
    fb_h = h;
    fb_mem = (uint32_t*)calloc((size_t)w * (size_t)h, 4);
}

uint32_t* frame_buffer() { return fb_mem; }

void doom_reset()
{
    doom_state = 0;
    doom_start_rc = 0;
    doom_message[0] = 0;
    doom_starts = doom_stops = doom_steps = doom_resyncs = 0;
    doom_step_ret = 1;
    doom_end_after = 0;
    doom_menu = doom_level = 0;
    doom_builtin = 1;
    doom_tics = 0;
    doom_key_n = 0;
    for (int i = 0; i < 320 * 200; ++i) doom_frame[i] = (unsigned char)(i % 320 < 160 ? 1 : 2);
    for (int i = 0; i < 256; ++i) doom_palette[i] = 0xFF000000u | ((uint32_t)i << 16) | ((uint32_t)(255 - i) << 8) | (uint32_t)(i / 2);
    kbd_present = 0;
    for (int i = 0; i < 32; ++i) kbd_held[i] = kbd_pressed[i] = 0;
}

void kbd_press(int code)
{
    kbd_held[code >> 3] = (uint8_t)(kbd_held[code >> 3] | (1 << (code & 7)));
    kbd_pressed[code >> 3] = (uint8_t)(kbd_pressed[code >> 3] | (1 << (code & 7)));
}

void kbd_release(int code) { kbd_held[code >> 3] = (uint8_t)(kbd_held[code >> 3] & ~(1 << (code & 7))); }

int doom_key_down_count(int key)
{
    int n = 0;
    for (int i = 0; i < doom_key_n && i < 512; ++i)
        if (doom_keys[i] == ((key << 1) | 1)) ++n;
    return n;
}

int doom_key_up_count(int key)
{
    int n = 0;
    for (int i = 0; i < doom_key_n && i < 512; ++i)
        if (doom_keys[i] == (key << 1)) ++n;
    return n;
}

void reset()
{
    now_ms = 1000;
    web_reset();
    doom_reset();
    present_calls = 0;
    present_rows = 0;
    present_px = 0;
    fail_alloc_after = -1;
    alloc_calls = 0;
    peak_bytes = live_bytes;
    term_ok = 1;
    terminal_requested = 0;
    last_term_key = 0;
    term_key_n = 0;
    no_display = 0;
    prefs_clear();
    tz_set = 420;
    tz_set_calls = 0;
    audio_open_now = 0;
    audio_reset();
    if (!fb_mem) set_frame_buffer(1024, 768);
    fs_reset();
}

int load_assets(const char* path)
{
    FILE* f = fopen(path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    free(blob);
    blob = (unsigned char*)malloc((size_t)n);
    if (!blob || fread(blob, 1, (size_t)n, f) != (size_t)n)
    {
        fclose(f);
        return -1;
    }
    fclose(f);
    blob_size = (unsigned long)n;
    return 0;
}

unsigned char* blob_data() { return blob; }
unsigned long blob_len() { return blob_size; }
void drop_assets()
{
    free(blob);
    blob = 0;
    blob_size = 0;
}
}   // namespace host

void* plat_alloc(unsigned long bytes)
{
    ++host::alloc_calls;
    if (host::fail_alloc_after >= 0 && host::alloc_calls > host::fail_alloc_after) return 0;
    unsigned char* p = (unsigned char*)calloc(1, (bytes ? bytes : 1) + 16);
    if (!p) return 0;
    ++host::live_allocs;
    memcpy(p, &bytes, sizeof(bytes));
    host::live_bytes += (long long)bytes;
    if (host::live_bytes > host::peak_bytes) host::peak_bytes = host::live_bytes;
    return p + 16;
}

void plat_free(void* p)
{
    if (!p) return;
    unsigned char* base = (unsigned char*)p - 16;
    unsigned long bytes;
    memcpy(&bytes, base, sizeof(bytes));
    --host::live_allocs;
    host::live_bytes -= (long long)bytes;
    free(base);
}

uint32_t plat_millis() { return host::now_ms; }

/* the work clock runs a millisecond per 32 readings, so that time slicing is visible although the fake clock only moves between frames */
uint32_t plat_busy_ms()
{
    static unsigned long long reads;
    return host::now_ms + (uint32_t)(++reads >> 5);
}

uint32_t plat_random()
{
    static uint32_t s = 2463534242u;
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}

void plat_time(PlatTime* t) { *t = host::time_now; }

int plat_assets(const void** b, unsigned long* size)
{
    if (!host::blob) return 0;
    *b = host::blob;
    *size = host::blob_size;
    return 1;
}

int plat_fb(uint32_t** px, int* w, int* h, int* stride)
{
    if (host::no_display || !host::fb_mem) return 0;
    *px = host::fb_mem;
    *w = host::fb_w;
    *h = host::fb_h;
    *stride = host::fb_w;
    return 1;
}

void plat_present(int x0, int y0, int x1, int y1)
{
    ++host::present_calls;
    host::last_x0 = x0;
    host::last_x1 = x1;
    host::last_y0 = y0;
    host::last_y1 = y1;
    host::present_rows += (unsigned long long)(y1 - y0);
    host::present_px += (unsigned long long)(y1 - y0) * (unsigned long long)(x1 - x0);
}

int plat_term_info(PlatTermInfo* info)
{
    if (!host::term_ok) return -1;
    info->cols = host::term_cols;
    info->rows = host::term_rows;
    info->cursor_row = 1;
    info->cursor_col = 8;
    info->cursor_visible = 1;
    info->scroll_offset = 0;
    info->scrollback_lines = 0;
    info->generation = host::term_gen;
    return 0;
}

uint16_t plat_term_cell(int row, int col)
{
    static const char* const lines[] = {"RioOS shell (host test)", "rioos# _"};
    const char* l = row >= 0 && row < 2 ? lines[row] : "";
    int n = (int)strlen(l);
    unsigned ch = col >= 0 && col < n ? (unsigned char)l[col] : ' ';
    return (uint16_t)((0x07u << 8) | ch);
}

void plat_term_key(int key)
{
    host::last_term_key = key;
    if (host::term_key_n < 64) host::term_keys[host::term_key_n] = key;
    ++host::term_key_n;
}
void plat_term_scroll(int lines) { (void)lines; }
void plat_term_resize(int cols, int rows)
{
    host::term_cols = cols;
    host::term_rows = rows;
}

void plat_sysinfo(PlatSysInfo* info)
{
    memset(info, 0, sizeof(*info));
    strcpy(info->kernel, "MyKernel 1.20.0 aarch64");
    strcpy(info->cpu, "cortex-a72");
    strcpy(info->gpu, "virtio-gpu 1024x768");
    strcpy(info->net, "virtio-net");
    info->cpus = 4;
    info->ram_total_kb = 131072;
    info->ram_free_kb = 90000;
    info->uptime_s = 321;
    info->fb_w = host::fb_w;
    info->fb_h = host::fb_h;
    info->tz_minutes = host::tz_set;
    info->has_sound = host::audio_present;
}


/* ---- the fake VFS ---- */
namespace host
{
int fs_ro, fs_io_fail;
unsigned fs_mutations, fs_list_calls, fs_read_calls;
char fs_last_removed[192];

namespace
{
const int FN_MAX = 720;
struct FNode
{
    int used;
    char name[64];
    int parent;
    int type;
    uint32_t mode, uid, gid;
    uint64_t mtime;
    uint64_t size;
    unsigned char* data;
    char target[96];
};
FNode fn[FN_MAX];

long long days_from_civil(long long y, unsigned m, unsigned d)
{
    y -= m <= 2;
    long long era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (long long)doe - 719468;
}

uint64_t now_epoch()
{
    /* time_now is local time (UTC+7 here, see plat_sysinfo), the file system keeps UTC */
    return (uint64_t)(days_from_civil(time_now.year, (unsigned)time_now.month, (unsigned)time_now.day) * 86400 + time_now.hour * 3600 +
                      time_now.minute * 60 + time_now.second - 420 * 60);
}

int fn_new(const char* name, int parent, int type, uint32_t mode)
{
    for (int i = 0; i < FN_MAX; ++i)
        if (!fn[i].used)
        {
            memset(&fn[i], 0, sizeof(fn[i]));
            fn[i].used = 1;
            strncpy(fn[i].name, name, 63);
            fn[i].parent = parent;
            fn[i].type = type;
            fn[i].mode = mode;
            fn[i].mtime = now_epoch();
            return i;
        }
    return -1;
}

int fn_child(int dir, const char* name, int len)
{
    for (int i = 0; i < FN_MAX; ++i)
        if (fn[i].used && fn[i].parent == dir && (int)strlen(fn[i].name) == len && memcmp(fn[i].name, name, (size_t)len) == 0) return i;
    return -1;
}

/* walks `path` from the root; every component but (when !follow_last) the last follows links; -2 not found, -20 not a directory */
int fn_walk(const char* path, int follow_last, int depth)
{
    if (depth > 8) return -2;
    int cur = 0;
    const char* p = path;
    while (*p == '/') ++p;
    while (*p)
    {
        const char* e = p;
        while (*e && *e != '/') ++e;
        int len = (int)(e - p);
        const char* rest = e;
        while (*rest == '/') ++rest;
        int last = *rest == 0;
        if (len == 1 && p[0] == '.') { p = rest; continue; }
        if (len == 2 && p[0] == '.' && p[1] == '.') { cur = fn[cur].parent < 0 ? 0 : fn[cur].parent; p = rest; continue; }
        if (fn[cur].type != PFS_DIR) return -20;
        int c = fn_child(cur, p, len);
        if (c < 0) return -2;
        if (fn[c].type == PFS_LINK && (!last || follow_last))
        {
            char buf[256];
            if (fn[c].target[0] == '/') snprintf(buf, sizeof(buf), "%s", fn[c].target);
            else
            {
                /* relative to the directory holding the link */
                char dirp[192];
                dirp[0] = 0;
                int chain[16], n = 0, x = fn[c].parent;
                while (x > 0 && n < 16) { chain[n++] = x; x = fn[x].parent; }
                for (int k = n - 1; k >= 0; --k) { strcat(dirp, "/"); strcat(dirp, fn[chain[k]].name); }
                snprintf(buf, sizeof(buf), "%s/%s", dirp, fn[c].target);
            }
            c = fn_walk(buf, 1, depth + 1);
            if (c < 0) return c;
        }
        cur = c;
        p = rest;
    }
    return cur;
}

/* splits "/a/b/c" into the folder node of "/a/b" and the name "c" (normalised: no trailing slash) */
int fn_split(const char* path, char* name, int cap)
{
    char tmp[256];
    snprintf(tmp, sizeof(tmp), "%s", path);
    int n = (int)strlen(tmp);
    while (n > 1 && tmp[n - 1] == '/') tmp[--n] = 0;
    char* slash = strrchr(tmp, '/');
    if (!slash) return -22;
    snprintf(name, (size_t)cap, "%s", slash + 1);
    if (slash == tmp) return 0;
    *slash = 0;
    return fn_walk(tmp, 1, 0);
}

int fn_mut_check(int dir)
{
    if (fs_ro) return PFS_E_ROFS;
    if (fn[dir].type != PFS_DIR) return PFS_E_NOTDIR;
    if ((fn[dir].mode & 0200) == 0) return PFS_E_PERM;
    if (fs_io_fail > 0) { --fs_io_fail; return PFS_E_IO; }
    return 0;
}

void fn_free_tree(int id)
{
    for (int i = 0; i < FN_MAX; ++i)
        if (fn[i].used && fn[i].parent == id && i != id) fn_free_tree(i);
    free(fn[id].data);
    memset(&fn[id], 0, sizeof(fn[id]));
}

int fn_is_under(int node, int anc)
{
    for (int x = node; x >= 0; x = fn[x].parent)
    {
        if (x == anc) return 1;
        if (x == 0) break;
    }
    return 0;
}

void fn_text(int id, const char* text)
{
    free(fn[id].data);
    size_t n = strlen(text);
    fn[id].data = (unsigned char*)malloc(n + 1);
    memcpy(fn[id].data, text, n + 1);
    fn[id].size = n;
}

int fn_add_dir(const char* name, int parent, uint32_t mode) { return fn_new(name, parent, PFS_DIR, mode); }
int fn_add_file(const char* name, int parent, const char* text, uint32_t mode)
{
    int id = fn_new(name, parent, PFS_FILE, mode);
    if (id >= 0) fn_text(id, text);
    return id;
}
int fn_add_bin(const char* name, int parent, int n, unsigned seed)
{
    int id = fn_new(name, parent, PFS_FILE, 0644);
    if (id < 0) return id;
    fn[id].data = (unsigned char*)malloc((size_t)n + 1);
    for (int i = 0; i < n; ++i)
    {
        seed = seed * 1103515245u + 12345u;
        fn[id].data[i] = (unsigned char)((i % 7 == 0) ? 0 : (seed >> 16));
    }
    fn[id].size = (uint64_t)n;
    return id;
}
int fn_add_link(const char* name, int parent, const char* target)
{
    int id = fn_new(name, parent, PFS_LINK, 0777);
    if (id >= 0) snprintf(fn[id].target, sizeof(fn[id].target), "%s", target);
    return id;
}
}   // namespace

void fs_reset()
{
    for (int i = 0; i < FN_MAX; ++i)
        if (fn[i].used) free(fn[i].data);
    memset(fn, 0, sizeof(fn));
    fs_ro = fs_io_fail = 0;
    fs_mutations = fs_list_calls = fs_read_calls = 0;
    fs_last_removed[0] = 0;
    fn[0].used = 1;
    fn[0].type = PFS_DIR;
    fn[0].mode = 0755;
    fn[0].parent = -1;
    fn[0].mtime = 1757000000;
    int bin = fn_add_dir("bin", 0, 0755);
    fn_add_bin("ls", bin, 4096, 1);
    fn_add_bin("cat", bin, 2048, 2);
    fn_add_bin("sh", bin, 8192, 3);
    int etc = fn_add_dir("etc", 0, 0755);
    fn_add_file("hostname", etc, "rioos\n", 0644);
    fn_add_file("motd", etc, "Selamat datang di RioOS\nSemoga harimu menyenangkan.\n", 0644);
    fn_add_file("passwd", etc, "root:x:0:0:root:/root:/bin/sh\n", 0600);
    int home = fn_add_dir("home", 0, 0755);
    int rio = fn_add_dir("rio", home, 0755);
    fn[rio].uid = fn[rio].gid = 1000;
    fn_add_file("catatan.txt", rio,
                "Catatan RioOS\n"
                "=============\n"
                "\n"
                "Baris pendek.\n"
                "\tBaris dengan tab di depan.\n"
                "Ini baris yang sangat panjang sekali supaya tampilan harus membungkusnya ke baris berikutnya di layar: 0123456789 0123456789 0123456789 0123456789 selesai.\n"
                "Aksen: caf\xc3\xa9 \xe2\x82\xac 5\n"
                "Baris 8\nBaris 9\nBaris 10\nBaris 11\nBaris 12\nBaris 13\nBaris 14\nBaris 15\nBaris 16\nBaris 17\nBaris 18\nBaris 19\nBaris 20\n"
                "Baris 21\nBaris 22\nBaris 23\nBaris 24\nBaris 25\nBaris 26\nBaris 27\nBaris 28\nBaris 29\nBaris 30\nBaris terakhir tanpa newline",
                0644);
    fn_add_file("todo.md", rio, "# Todo\n- [x] keyboard layar\n- [ ] app Files\n", 0644);
    fn_add_file(".profile", rio, "export PS1='$ '\n", 0644);
    fn_add_file("kosong.txt", rio, "", 0644);
    int foto = fn_add_dir("foto", rio, 0755);
    fn_add_bin("a.png", foto, 900, 11);
    fn_add_bin("b.png", foto, 1500, 12);
    fn_add_bin("c.jpg", foto, 2600, 13);
    fn_add_bin("data.bin", rio, 300, 7);
    int log = fn_new("besar.log", rio, PFS_FILE, 0644);
    {
        const int N = 70000;
        fn[log].data = (unsigned char*)malloc(N + 1);
        for (int i = 0; i < N; ++i) fn[log].data[i] = (i % 40 == 39) ? '\n' : (unsigned char)('a' + (i % 26));
        fn[log].size = N;
    }
    int iso = fn_new("raksasa.iso", rio, PFS_FILE, 0644);
    fn[iso].size = 2u * 1024 * 1024;
    fn_add_link("tautan", rio, "/etc");
    fn_add_link("pintas", rio, "/etc/hostname");
    fn_add_link("rusak", rio, "/nope");
    fn_add_dir("tmp", 0, 01777);
    int big = fn_add_dir("big", 0, 0755);
    for (int i = 0; i < 420; ++i)
    {
        char nm[32];
        snprintf(nm, sizeof(nm), "f%03d.txt", i);
        fn_add_file(nm, big, "0123456789", 0644);
    }
    int locked = fn_add_dir("locked", 0, 0);
    fn_add_file("rahasia", locked, "x", 0600);
    int prot = fn_add_dir("protected", 0, 0555);
    fn_add_file("tetap.txt", prot, "tidak boleh dihapus\n", 0644);
}

int fs_exists(const char* path) { return fn_walk(path, 1, 0) >= 0; }
int fs_kind(const char* path)
{
    int id = fn_walk(path, 0, 0);
    return id < 0 ? -1 : fn[id].type;
}
long long fs_size_of(const char* path)
{
    int id = fn_walk(path, 0, 0);
    return id < 0 ? -1 : (long long)fn[id].size;
}
int fs_child_total(const char* path)
{
    int id = fn_walk(path, 1, 0);
    if (id < 0 || fn[id].type != PFS_DIR) return -1;
    int n = 0;
    for (int i = 0; i < FN_MAX; ++i)
        if (fn[i].used && fn[i].parent == id && i != id) ++n;
    return n;
}
void fs_poke(const char* path, int type, const char* text)
{
    char name[64];
    int dir = fn_split(path, name, (int)sizeof(name));
    if (dir < 0) return;
    int id = fn_child(dir, name, (int)strlen(name));
    if (id < 0) id = fn_new(name, dir, type, type == PFS_DIR ? 0755 : 0644);
    if (id >= 0 && type == PFS_FILE) fn_text(id, text ? text : "");
}
}   // namespace host

int plat_fs_list(const char* path, PlatFsEntry* out, int cap, int* total)
{
    using namespace host;
    ++fs_list_calls;
    *total = 0;
    int dir = fn_walk(path, 1, 0);
    if (dir < 0) return PFS_E_NOENT;
    if (fn[dir].type != PFS_DIR) return PFS_E_NOTDIR;
    if ((fn[dir].mode & 0400) == 0) return PFS_E_PERM;
    int n = 0, all = 0;
    for (int i = 0; i < FN_MAX; ++i)
    {
        if (!fn[i].used || fn[i].parent != dir || i == dir) continue;
        ++all;
        if (n >= cap) continue;
        PlatFsEntry& e = out[n++];
        memset(&e, 0, sizeof(e));
        strncpy(e.name, fn[i].name, 63);
        e.type = (uint8_t)fn[i].type;
        if (fn[i].type == PFS_DIR)
        {
            int c = 0;
            for (int k = 0; k < FN_MAX; ++k)
                if (fn[k].used && fn[k].parent == i && k != i) ++c;
            e.items = (uint32_t)c;
        }
        else if (fn[i].type == PFS_FILE)
            e.size = fn[i].size;
        else
        {
            char full[256];
            snprintf(full, sizeof(full), "%s%s%s", path, path[strlen(path) - 1] == '/' ? "" : "/", fn[i].name);
            int t = fn_walk(full, 1, 0);
            e.link_dir = t >= 0 && fn[t].type == PFS_DIR;
        }
    }
    *total = all;
    return n;
}

int plat_fs_stat(const char* path, PlatFsStat* st)
{
    using namespace host;
    int id = fn_walk(path, 0, 0);
    if (id < 0) return PFS_E_NOENT;
    memset(st, 0, sizeof(*st));
    st->type = fn[id].type;
    st->mode = fn[id].mode & 0777u;
    st->uid = fn[id].uid;
    st->gid = fn[id].gid;
    st->size = fn[id].size;
    st->mtime = fn[id].mtime;
    if (fn[id].type == PFS_DIR)
        for (int k = 0; k < FN_MAX; ++k)
            if (fn[k].used && fn[k].parent == id && k != id) ++st->items;
    if (fn[id].type == PFS_LINK) snprintf(st->target, sizeof(st->target), "%s", fn[id].target);
    return 0;
}

int plat_fs_read(const char* path, uint8_t* buf, int cap, int* n, uint64_t* total)
{
    using namespace host;
    ++fs_read_calls;
    *n = 0;
    *total = 0;
    int id = fn_walk(path, 1, 0);
    if (id < 0) return PFS_E_NOENT;
    if (fn[id].type == PFS_DIR) return PFS_E_ISDIR;
    if (fn[id].size > (1u << 20)) return PFS_E_FBIG;
    *total = fn[id].size;
    int take = fn[id].size > (uint64_t)cap ? cap : (int)fn[id].size;
    if (take > 0 && fn[id].data) memcpy(buf, fn[id].data, (size_t)take);
    *n = take;
    return 0;
}

static int host_create(const char* path, int type)
{
    using namespace host;
    char name[64];
    int dir = fn_split(path, name, (int)sizeof(name));
    if (dir < 0) return dir == -2 ? PFS_E_NOENT : dir;
    if (!name[0] || strcmp(name, ".") == 0 || strcmp(name, "..") == 0) return PFS_E_INVAL;
    if (fn_child(dir, name, (int)strlen(name)) >= 0) return PFS_E_EXIST;
    int r = fn_mut_check(dir);
    if (r) return r;
    if (fn_new(name, dir, type, type == PFS_DIR ? 0755 : 0644) < 0) return PFS_E_IO;
    ++fs_mutations;
    return 0;
}

int plat_fs_mkdir(const char* path) { return host_create(path, PFS_DIR); }
int plat_fs_create(const char* path) { return host_create(path, PFS_FILE); }

int plat_fs_rename(const char* from, const char* to)
{
    using namespace host;
    int src = fn_walk(from, 0, 0);
    if (src < 0) return PFS_E_NOENT;
    if (src == 0) return PFS_E_INVAL;
    char name[64];
    int dir = fn_split(to, name, (int)sizeof(name));
    if (dir < 0) return dir == -2 ? PFS_E_NOENT : dir;
    if (!name[0] || strcmp(name, ".") == 0 || strcmp(name, "..") == 0) return PFS_E_INVAL;
    if (fn_child(dir, name, (int)strlen(name)) >= 0) return PFS_E_EXIST;
    if (fn_is_under(dir, src)) return PFS_E_INVAL;
    int r = fn_mut_check(fn[src].parent);
    if (r) return r;
    r = fn_mut_check(dir);
    if (r) return r;
    memset(fn[src].name, 0, sizeof(fn[src].name));
    strncpy(fn[src].name, name, 63);
    fn[src].parent = dir;
    ++fs_mutations;
    return 0;
}

int plat_fs_remove(const char* path)
{
    using namespace host;
    int id = fn_walk(path, 0, 0);
    if (id < 0) return PFS_E_NOENT;
    if (id == 0) return PFS_E_INVAL;
    int r = fn_mut_check(fn[id].parent);
    if (r) return r;
    snprintf(fs_last_removed, sizeof(fs_last_removed), "%s", path);
    fn_free_tree(id);
    ++fs_mutations;
    return 0;
}

void plat_fs_space(uint64_t* total_bytes, uint64_t* used_bytes)
{
    using namespace host;
    uint64_t used = 1u << 20;
    for (int i = 0; i < FN_MAX; ++i)
        if (fn[i].used && fn[i].type == PFS_FILE) used += (fn[i].size + 511) / 512 * 512;
    *total_bytes = 64ull << 20;
    *used_bytes = used;
}

int plat_prefs_read(char* buf, int cap)
{
    ++host::prefs_read_calls;
    if (host::prefs_len < 0) return 0;
    if (host::prefs_len > cap - 1) return -2;
    memcpy(buf, host::prefs_data, (size_t)host::prefs_len);
    buf[host::prefs_len] = 0;
    return host::prefs_len;
}

int plat_prefs_write(const char* data, int len)
{
    ++host::prefs_write_calls;
    if (host::prefs_fail) return -2;
    if (len < 0 || len >= (int)sizeof(host::prefs_data)) return -1;
    memcpy(host::prefs_data, data, (size_t)len);
    host::prefs_data[len] = 0;
    host::prefs_len = len;
    return 0;
}

void plat_set_tz_minutes(int minutes)
{
    host::tz_set = minutes;
    ++host::tz_set_calls;
}

int plat_audio_open(uint32_t* rate, int* channels, int* period_frames)
{
    if (!host::audio_present) return -1;
    if (host::audio_open_now) return -3;
    host::audio_open_now = 1;
    ++host::audio_opens;
    host::audio_busy_until = host::now_ms;
    *rate = (uint32_t)host::audio_rate;
    *channels = host::audio_channels;
    *period_frames = host::audio_period;
    return 0;
}

static int audio_inflight()
{
    int32_t left = (int32_t)(host::audio_busy_until - host::now_ms);
    if (left <= 0) return 0;
    int period_ms = host::audio_period * 1000 / host::audio_rate;
    if (period_ms < 1) period_ms = 1;
    return (left + period_ms - 1) / period_ms;
}

int plat_audio_free()
{
    if (!host::audio_open_now) return -1;
    int f = 4 - audio_inflight();
    return f < 0 ? 0 : f;
}

int plat_audio_write(const int16_t* pcm, int frames)
{
    if (!host::audio_open_now) return -1;
    if (frames <= 0 || frames > host::audio_period) return -2;
    if (plat_audio_free() == 0) return 1;
    int period_ms = frames * 1000 / host::audio_rate;
    if (period_ms < 1) period_ms = 1;
    if ((int32_t)(host::audio_busy_until - host::now_ms) < 0) host::audio_busy_until = host::now_ms;
    host::audio_busy_until += (uint32_t)period_ms;
    ++host::audio_writes;
    host::audio_frames += (unsigned long long)frames;
    for (int i = 0; i < frames; ++i)
    {
        int v = pcm[i * host::audio_channels];
        if (host::audio_capture_n < (1 << 18)) host::audio_capture[host::audio_capture_n++] = (short)v;
        if (v < 0) v = -v;
        if (v > host::audio_peak) host::audio_peak = v;
    }
    return 0;
}

void plat_audio_close()
{
    if (!host::audio_open_now) return;
    host::audio_open_now = 0;
    ++host::audio_closes;
}

int plat_doom_start()
{
    ++host::doom_starts;
    if (host::doom_start_rc != 0)
    {
        host::doom_state = DOOM_ERROR;
        if (!host::doom_message[0]) strcpy(host::doom_message, "fake start failure");
        return -1;
    }
    host::doom_state = DOOM_RUNNING;
    host::doom_message[0] = 0;
    host::doom_tics = 0;
    return 0;
}

void plat_doom_stop()
{
    ++host::doom_stops;
    if (host::doom_state == DOOM_RUNNING) host::doom_state = DOOM_OFF;
}

int plat_doom_step()
{
    if (host::doom_state != DOOM_RUNNING) return 0;
    ++host::doom_steps;
    ++host::doom_tics;
    if (host::doom_end_after > 0 && --host::doom_end_after == 0)
    {
        host::doom_state = DOOM_ENDED;
        return 1;
    }
    if (host::doom_end_after < 0 && ++host::doom_end_after == 0)
    {
        host::doom_state = DOOM_ERROR;
        strcpy(host::doom_message, "fake engine error");
        return 1;
    }
    return host::doom_step_ret;
}

void plat_doom_info(PlatDoomInfo* info)
{
    info->state = host::doom_state;
    info->frames = host::doom_steps;
    info->tics = host::doom_tics;
    info->in_level = host::doom_level;
    info->menu_open = host::doom_menu;
    info->builtin_wad = host::doom_builtin;
    strcpy(info->wad, "freedoom1.wad");
    strcpy(info->message, host::doom_message);
    info->heap_free = 4u << 20;
    info->heap_size = 14u << 20;
}

const uint8_t* plat_doom_frame() { return host::doom_frame; }
const uint32_t* plat_doom_palette() { return host::doom_palette; }

void plat_doom_key(int doomkey, int down)
{
    if (host::doom_state != DOOM_RUNNING) return;
    if (host::doom_key_n < 512) host::doom_keys[host::doom_key_n] = (doomkey << 1) | (down ? 1 : 0);
    ++host::doom_key_n;
}

void plat_doom_resync() { ++host::doom_resyncs; }

int plat_keys_poll(uint8_t held[32], uint8_t pressed[32])
{
    if (!host::kbd_present) return 0;
    for (int i = 0; i < 32; ++i)
    {
        held[i] = host::kbd_held[i];
        pressed[i] = host::kbd_pressed[i];
        host::kbd_pressed[i] = 0;
    }
    return 1;
}

void plat_request_terminal_mode() { host::terminal_requested = 1; }

}   // namespace gui

/* ---- the fake web (plat_web_*) ------------------------------------------------------------------------------------------------------ */
namespace gui
{
namespace host
{
namespace
{
struct WebRule
{
    char url[1100];
    int status, error;
    char ctype[64], charset[24], message[96], final_url[1100];
    char* body;
    int len;
};
const int MAX_RULES = 40;
WebRule g_rules[MAX_RULES];
int g_nrules;
int g_state;                       /* PW_* */
uint32_t g_t0, g_cancel_t;
int g_cancelled, g_abandoned, g_rule;
web::FetchResult g_result;
}

static void copy_str(char* dst, int cap, const char* src)
{
    int n = 0;
    while (src && src[n] && n < cap - 1)
    {
        dst[n] = src[n];
        ++n;
    }
    dst[n] = 0;
}

static void web_drop_result()
{
    web::fetch_result_free(&g_result);
    g_result = web::FetchResult();
}

void web_reset()
{
    for (int i = 0; i < g_nrules; ++i) free(g_rules[i].body);
    g_nrules = 0;
    memset(g_rules, 0, sizeof(g_rules));
    web_drop_result();
    g_state = PW_IDLE;
    g_cancelled = g_abandoned = 0;
    g_rule = -1;
    web_ready = 1;
    web_queue_ms = 100;
    web_run_ms = 300;
    web_hold = web_busy = web_start_rc = 0;
    web_starts = web_cancels = web_releases = web_abandons = 0;
    web_last_url[0] = 0;
    memset(web_urls, 0, sizeof(web_urls));
}

static WebRule* web_slot(const char* url)
{
    for (int i = 0; i < g_nrules; ++i)
        if (!strcmp(g_rules[i].url, url)) return &g_rules[i];
    if (g_nrules >= MAX_RULES) return 0;
    return &g_rules[g_nrules++];
}

void web_page_bytes(const char* url, int status, const char* ctype, const void* body, int len)
{
    WebRule* r = web_slot(url);
    if (!r) return;
    free(r->body);
    memset(r, 0, sizeof(*r));
    copy_str(r->url, (int)sizeof(r->url), url);
    copy_str(r->ctype, (int)sizeof(r->ctype), ctype);
    r->status = status;
    r->body = (char*)malloc((size_t)len + 1);
    memcpy(r->body, body, (size_t)len);
    r->body[len] = 0;
    r->len = len;
}

void web_page(const char* url, int status, const char* ctype, const char* body, int error, const char* message, const char* final_url, const char* charset)
{
    web_page_bytes(url, status, ctype, body, (int)strlen(body));
    WebRule* r = web_slot(url);
    r->error = error;
    copy_str(r->message, (int)sizeof(r->message), message);
    copy_str(r->final_url, (int)sizeof(r->final_url), final_url ? final_url : "");
    copy_str(r->charset, (int)sizeof(r->charset), charset);
}

static void web_finish()
{
    web_drop_result();
    web::FetchResult& r = g_result;
    if (g_cancelled)
    {
        r.error = web::E_CANCEL;
        copy_str(r.message, (int)sizeof(r.message), "dihentikan");
    }
    else if (g_rule < 0)
    {
        r.error = web::E_RESOLVE;
        copy_str(r.message, (int)sizeof(r.message), "nama tidak ditemukan");
    }
    else
    {
        const WebRule& w = g_rules[g_rule];
        r.error = w.error;
        copy_str(r.message, (int)sizeof(r.message), w.message);
        r.status = w.status;
        copy_str(r.url, (int)sizeof(r.url), w.final_url[0] ? w.final_url : w.url);
        copy_str(r.ctype, (int)sizeof(r.ctype), w.ctype);
        copy_str(r.charset, (int)sizeof(r.charset), w.charset);
        if (w.len > 0)
        {
            r.body = (uint8_t*)plat_alloc((unsigned long)w.len + 1);
            if (r.body)
            {
                memcpy(r.body, w.body, (size_t)w.len);
                r.body_len = w.len;
            }
            else
            {
                r.error = web::E_NOMEM;
                copy_str(r.message, (int)sizeof(r.message), "memori habis");
            }
        }
    }
    g_state = PW_DONE;
    if (g_abandoned)
    {
        web_drop_result();
        g_state = PW_IDLE;
    }
}

static void web_advance()
{
    if (g_state == PW_QUEUED && (int32_t)(now_ms - g_t0) >= web_queue_ms) g_state = PW_RUNNING;
    if (g_state == PW_RUNNING)
    {
        if (g_cancelled)
        {
            if ((int32_t)(now_ms - g_cancel_t) >= 250) web_finish();
        }
        else if (!web_hold && (int32_t)(now_ms - g_t0) >= web_queue_ms + web_run_ms) web_finish();
    }
}
}
}

namespace gui
{
int plat_web_ready() { return host::web_ready; }

int plat_web_start(const char* url)
{
    if (host::g_state != PW_IDLE) return -1;
    if (host::web_busy > 0)
    {
        --host::web_busy;
        return -1;
    }
    if (host::web_start_rc) return host::web_start_rc;
    if (host::web_starts < 16) host::copy_str(host::web_urls[host::web_starts], (int)sizeof(host::web_urls[0]), url);
    ++host::web_starts;
    host::copy_str(host::web_last_url, (int)sizeof(host::web_last_url), url);
    host::g_state = PW_QUEUED;
    host::g_t0 = host::now_ms;
    host::g_cancelled = host::g_abandoned = 0;
    host::g_rule = -1;
    for (int i = 0; i < host::g_nrules; ++i)
        if (!strcmp(host::g_rules[i].url, url)) host::g_rule = i;
    return 0;
}

void plat_web_cancel()
{
    ++host::web_cancels;
    if (host::g_state == PW_QUEUED) host::g_state = PW_IDLE;
    else if (host::g_state == PW_RUNNING && !host::g_cancelled)
    {
        host::g_cancelled = 1;
        host::g_cancel_t = host::now_ms;
    }
}

int plat_web_state()
{
    host::web_advance();
    return host::g_state;
}

void plat_web_progress(int* phase, long long* bytes)
{
    *phase = web::PH_IDLE;
    *bytes = 0;
    if (host::g_state != PW_RUNNING) return;
    int el = (int)(host::now_ms - host::g_t0) - host::web_queue_ms;
    int run = host::web_run_ms > 0 ? host::web_run_ms : 1;
    int step = el * 6 / run;
    static const int ph[7] = {web::PH_RESOLVE, web::PH_CONNECT, web::PH_TLS, web::PH_SEND, web::PH_WAIT, web::PH_BODY, web::PH_BODY};
    *phase = ph[step < 0 ? 0 : (step > 6 ? 6 : step)];
    if (*phase == web::PH_BODY && host::g_rule >= 0) *bytes = host::g_rules[host::g_rule].len / 2;
}

const web::FetchResult* plat_web_result()
{
    host::web_advance();
    return host::g_state == PW_DONE ? &host::g_result : 0;
}

void plat_web_release()
{
    if (host::g_state != PW_DONE) return;
    host::web_drop_result();
    host::g_state = PW_IDLE;
    ++host::web_releases;
}

void plat_web_abandon()
{
    ++host::web_abandons;
    if (host::g_state == PW_QUEUED) host::g_state = PW_IDLE;
    else if (host::g_state == PW_RUNNING)
    {
        host::g_abandoned = 1;
        if (!host::g_cancelled)
        {
            host::g_cancelled = 1;
            host::g_cancel_t = host::now_ms;
        }
    }
    else if (host::g_state == PW_DONE) plat_web_release();
}

}   // namespace gui
