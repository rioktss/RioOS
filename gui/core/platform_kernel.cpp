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

/*
 * The GUI's view of the kernel (include/gui/platform.h): memory, time, the frame buffer, the console cells for the
 * Terminal app and the facts the Settings app shows. Everything here is a thin wrapper over existing kernel services;
 * no second GPU driver, no second input reader, no second console.
 */

#include "gui/platform.h"
#include "console.h"
#include "display_mode.h"
#include "fs.h"
#include "fb.h"
#include "keyboard.h"
#include "memory.h"
#include "netstack.h"
#include "page_alloc.h"
#include "random.h"
#include "security.h"
#include "rtc.h"
#include "smp.h"
#include "timer.h"
#include "version.h"
#include "web_job.h"
#include "virtio_input.h"
#include "virtio_net.h"
#include "virtio_snd.h"
#include "../../games/doom/rioos/rio_doom.h"

extern "C" const uint8_t gui_assets_start[];
extern "C" const uint8_t gui_assets_end[];

namespace gui {

void* plat_alloc(unsigned long bytes)
{
    if (bytes == 0) return 0;
    return kcalloc(1, (uint64_t)bytes);          /* zero filled, 16 byte aligned; 0 on failure */
}

void plat_free(void* p)
{
    kfree(p);
}

uint32_t plat_millis()
{
    return (uint32_t)timer_millis();
}

uint32_t plat_busy_ms() { return plat_millis(); }

uint32_t plat_random()
{
    uint32_t v = 0;
    random_get((uint8_t*)&v, sizeof(v));
    return v;
}

/* civil date from days since 1970-01-01 (proleptic Gregorian) */
static void civil_from_days(int64_t z, int* y, int* m, int* d)
{
    z += 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    int64_t doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t yy = yoe + era * 400;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int64_t mp = (5 * doy + 2) / 153;
    int64_t dd = doy - (153 * mp + 2) / 5 + 1;
    int64_t mm = mp < 10 ? mp + 3 : mp - 9;
    *y = (int)(mm <= 2 ? yy + 1 : yy);
    *m = (int)mm;
    *d = (int)dd;
}

void plat_time(PlatTime* t)
{
    int64_t local = (int64_t)rtc_get_epoch() + (int64_t)display_tz_minutes() * 60;
    if (local < 0) local = 0;
    int64_t days = local / 86400;
    int64_t secs = local % 86400;
    civil_from_days(days, &t->year, &t->month, &t->day);
    t->weekday = (int)((days + 4) % 7);          /* 1970-01-01 was a Thursday */
    t->hour = (int)(secs / 3600);
    t->minute = (int)((secs / 60) % 60);
    t->second = (int)(secs % 60);
}

int plat_assets(const void** blob, unsigned long* size)
{
    unsigned long n = (unsigned long)(gui_assets_end - gui_assets_start);
    if (n == 0) return 0;
    *blob = gui_assets_start;
    *size = n;
    return 1;
}

int plat_fb(uint32_t** px, int* w, int* h, int* stride)
{
    if (!fb_has_display() || !fb_is_ready()) return 0;
    uint32_t* p = fb_buffer();
    if (!p) return 0;
    *px = p;
    *w = fb_get_width();
    *h = fb_get_height();
    *stride = fb_stride_pixels();
    return 1;
}

void plat_present(int x0, int y0, int x1, int y1)
{
    fb_present_area(x0, y0, x1, y1);
}

int plat_term_info(PlatTermInfo* info)
{
    if (!console_active()) return -1;
    info->cols = console_columns();
    info->rows = console_rows();
    int visible = console_cursor_info(&info->cursor_row, &info->cursor_col);
    info->cursor_visible = visible;
    info->scroll_offset = console_scroll_offset();
    info->scrollback_lines = console_scrollback_lines();
    info->generation = console_generation();
    return 0;
}

uint16_t plat_term_cell(int row, int col)
{
    return console_cell_at(row, col);
}

void plat_term_key(int key)
{
    /* what the shell understands: control codes, ASCII and the arrow keys; Delete behaves like a USB Delete (DEL) */
    if (key == 0x88) key = 0x7F;
    if (key < 0 || key > 255) return;
    if (key >= 0x84) return;                     /* PgUp / PgDn / Home / End are handled by the app or dropped */
    console_snap_to_bottom();
    keyboard_inject(key);
}

void plat_term_scroll(int lines)
{
    if (lines != 0 && console_active()) console_scroll_lines(lines);
}

void plat_term_resize(int cols, int rows)
{
    if (!console_active()) return;
    if (cols <= 0 || rows <= 0) console_fb_geometry(&cols, &rows);     /* 0, 0: the full-screen geometry again */
    console_resize(cols, rows);
}

static void copy_str(char* dst, int cap, const char* src)
{
    int i = 0;
    while (src[i] && i < cap - 1) { dst[i] = src[i]; ++i; }
    dst[i] = 0;
}

void plat_sysinfo(PlatSysInfo* info)
{
    copy_str(info->kernel, (int)sizeof(info->kernel), "MyKernel " MYKERNEL_VERSION_STRING " aarch64");
    version_cpu_name(info->cpu, (int)sizeof(info->cpu));
    const char* backend = fb_backend_name();
    copy_str(info->gpu, (int)sizeof(info->gpu),
             backend[0] == 'v' ? "virtio-gpu (2D)" : backend[0] == 'r' ? "QEMU ramfb" : "none");
    copy_str(info->net, (int)sizeof(info->net),
             net_ready() ? "virtio-net" : virtio_net_present() ? "virtio-net (down)" : "none");
    info->cpus = (int)smp_online_cpu_count();
    PageStats pages;
    page_alloc_get_stats(&pages);
    uint64_t total = memory_total();
    uint64_t free_bytes = pages.free_pages * PAGE_SIZE_BYTES + heap_free();
    if (free_bytes > total) free_bytes = total;
    info->ram_total_kb = (unsigned)(total / 1024);
    info->ram_free_kb = (unsigned)(free_bytes / 1024);
    info->uptime_s = (unsigned)timer_seconds();
    info->fb_w = fb_get_width();
    info->fb_h = fb_get_height();
    info->tz_minutes = display_tz_minutes();
    info->has_sound = snd_present();
}

/* ---- the VFS ---- */
namespace
{
int fs_err(int r)
{
    switch (r)
    {
    case -13: return PFS_E_PERM;
    case -30: return PFS_E_ROFS;
    case -16: return PFS_E_BUSY;
    case -1: return PFS_E_NOENT;
    case -2: return PFS_E_EXIST;
    case -3: return PFS_E_INVAL;          /* the root */
    case -5: return PFS_E_INVAL;          /* bad destination */
    case -4: return PFS_E_INVAL;          /* into itself */
    default: return PFS_E_IO;
    }
}

int pfs_type(int t) { return t == FS_DIR ? PFS_DIR : (t == FS_SYMLINK ? PFS_LINK : PFS_FILE); }

int join_path(char* out, int cap, const char* dir, const char* name)
{
    int n = 0;
    while (dir[n] && n < cap - 1) { out[n] = dir[n]; ++n; }
    if (n == 0 || out[n - 1] != '/') { if (n < cap - 1) out[n++] = '/'; }
    for (int i = 0; name[i]; ++i)
    {
        if (n >= cap - 1) return -1;
        out[n++] = name[i];
    }
    out[n] = 0;
    return 0;
}
}   // namespace

int plat_fs_list(const char* path, PlatFsEntry* out, int cap, int* total)
{
    *total = 0;
    int root = fs_get_root();
    int dir = fs_resolve(path, root);
    if (dir < 0) return PFS_E_NOENT;
    if (fs_get_type(dir) != FS_DIR) return PFS_E_NOTDIR;
    if (fs_check_access(dir, FS_ACCESS_READ) != 0) return PFS_E_PERM;
    int count = fs_get_child_count(dir);
    int n = 0;
    *total = count;
    for (int i = 0; i < count && n < cap; ++i)
    {
        int child = fs_get_child(dir, i);
        if (child < 0) continue;
        PlatFsEntry& e = out[n++];
        copy_str(e.name, (int)sizeof(e.name), fs_get_name(child));
        int t = fs_get_type(child);
        e.type = (uint8_t)pfs_type(t);
        e.link_dir = 0;
        e.pad = 0;
        e.items = 0;
        e.size = 0;
        if (t == FS_DIR)
            e.items = (uint32_t)fs_get_child_count(child);
        else if (t == FS_SYMLINK)
        {
            char full[192];
            FsStat st;
            if (join_path(full, (int)sizeof(full), path, e.name) == 0 && fs_stat_path(full, root, &st) == 0 && st.type == FS_DIR) e.link_dir = 1;
        }
        else
            e.size = fs_file_size(child);
    }
    return n;
}

int plat_fs_stat(const char* path, PlatFsStat* st)
{
    int root = fs_get_root();
    FsStat s;
    if (fs_lstat_path(path, root, &s) != 0) return PFS_E_NOENT;
    st->type = pfs_type((int)s.type);
    st->mode = s.mode & 0777u;
    st->uid = s.uid;
    st->gid = s.gid;
    st->size = s.size;
    st->mtime = s.mtime;
    st->items = 0;
    st->target[0] = 0;
    if (s.type == FS_DIR)
    {
        int id = fs_resolve(path, root);
        if (id >= 0) st->items = (uint32_t)fs_get_child_count(id);
    }
    else if (s.type == FS_SYMLINK)
    {
        if (fs_readlink(path, root, st->target, (int)sizeof(st->target)) < 0) st->target[0] = 0;
    }
    return 0;
}

int plat_fs_read(const char* path, uint8_t* buf, int cap, int* n, uint64_t* total)
{
    *n = 0;
    *total = 0;
    int root = fs_get_root();
    FsStat s;
    if (fs_stat_path(path, root, &s) != 0) return PFS_E_NOENT;
    if (s.type == FS_DIR) return PFS_E_ISDIR;
    if (s.type != FS_FILE) return PFS_E_INVAL;
    if (s.size > (1ull << 20)) return PFS_E_FBIG;
    *total = s.size;
    if (s.size == 0) return 0;
    uint8_t* tmp = (uint8_t*)plat_alloc((unsigned long)s.size);
    if (!tmp) return PFS_E_IO;
    uint64_t got = 0;
    int r = fs_read_file(path, root, tmp, s.size, &got);
    if (r != 0)
    {
        plat_free(tmp);
        return r == -13 ? PFS_E_PERM : PFS_E_IO;
    }
    int take = got > (uint64_t)cap ? cap : (int)got;
    for (int i = 0; i < take; ++i) buf[i] = tmp[i];
    plat_free(tmp);
    *n = take;
    *total = got;
    return 0;
}

int plat_fs_mkdir(const char* path)
{
    int root = fs_get_root();
    if (fs_resolve_nofollow(path, root) >= 0) return PFS_E_EXIST;
    int r = fs_mkdir(path, root);
    return r >= 0 ? 0 : fs_err(r);
}

int plat_fs_create(const char* path)
{
    int root = fs_get_root();
    if (fs_resolve_nofollow(path, root) >= 0) return PFS_E_EXIST;
    int r = fs_touch(path, root);
    return r >= 0 ? 0 : fs_err(r);
}

int plat_fs_rename(const char* from, const char* to)
{
    int root = fs_get_root();
    if (fs_resolve_nofollow(to, root) >= 0) return PFS_E_EXIST;
    int r = fs_rename(from, to, root);
    return r == 0 ? 0 : fs_err(r);
}

int plat_fs_remove(const char* path)
{
    int root = fs_get_root();
    FsStat s;
    if (fs_lstat_path(path, root, &s) != 0) return PFS_E_NOENT;
    int r = s.type == FS_DIR ? fs_rm_recursive(path, root) : fs_rm(path, root);
    return r == 0 ? 0 : fs_err(r);
}

void plat_fs_space(uint64_t* total_bytes, uint64_t* used_bytes)
{
    *total_bytes = fs_total_sectors() * 512ull;
    *used_bytes = fs_used_sectors() * 512ull;
}

/* ---- settings file ---- */
namespace
{
/* root keeps its settings in /root, everybody else in /home/<name> */
int prefs_path(char* out, int cap, int dir_only)
{
    const char* u = security_username();
    char home[64];
    int n = 0;
    if (!u || !u[0] || (u[0] == 'r' && u[1] == 'o' && u[2] == 'o' && u[3] == 't' && !u[4]))
    {
        const char* r = "/root";
        while (r[n]) { home[n] = r[n]; ++n; }
    }
    else
    {
        const char* r = "/home/";
        while (r[n]) { home[n] = r[n]; ++n; }
        for (int i = 0; u[i] && n < 40; ++i) home[n++] = u[i];
    }
    home[n] = 0;
    const char* tail = dir_only ? "/.config/rioos" : "/.config/rioos/gui.conf";
    int m = 0;
    while (home[m] && m < cap - 1) { out[m] = home[m]; ++m; }
    for (int i = 0; tail[i] && m < cap - 1; ++i) out[m++] = tail[i];
    out[m] = 0;
    return m;
}
}   // namespace

int plat_prefs_read(char* buf, int cap)
{
    if (cap < 2) return -1;
    char path[128];
    prefs_path(path, (int)sizeof(path), 0);
    int root = fs_get_root();
    FsStat st;
    if (fs_stat_path(path, root, &st) != 0) return 0;
    if (st.type != FS_FILE) return -1;
    if (st.size == 0) return 0;
    if (st.size > (uint64_t)(cap - 1)) return -2;
    uint64_t got = 0;
    int r = fs_read_file(path, root, (uint8_t*)buf, (uint64_t)(cap - 1), &got);
    if (r != 0) return -3;
    buf[got] = 0;
    return (int)got;
}

int plat_prefs_write(const char* data, int len)
{
    if (len < 0) return -1;
    char dir[128], path[128];
    prefs_path(dir, (int)sizeof(dir), 1);
    prefs_path(path, (int)sizeof(path), 0);
    int root = fs_get_root();
    if (fs_resolve(dir, root) < 0 && fs_mkdir_p(dir, root) < 0) return -1;
    return fs_write_data(path, root, (const uint8_t*)data, (uint64_t)len) == 0 ? 0 : -2;
}

void plat_set_tz_minutes(int minutes)
{
    display_set_tz_minutes(minutes);
}

/* ---- sound ---- */
int plat_audio_open(uint32_t* rate, int* channels, int* period_frames)
{
    if (!snd_present()) return -1;
    static const uint32_t rates[2] = {44100U, 48000U};
    for (int i = 0; i < 2; ++i)
        for (uint32_t ch = 2; ch >= 1; --ch)
            if (snd_stream_open(rates[i], ch) == SND_OK)
            {
                *rate = rates[i];
                *channels = (int)ch;
                *period_frames = (int)snd_stream_period_frames();
                return 0;
            }
    return -2;
}

int plat_audio_free() { return snd_stream_free_slots(); }

int plat_audio_write(const int16_t* pcm, int frames)
{
    int rc = snd_stream_write(pcm, (uint32_t)frames);
    if (rc == SND_OK) return 0;
    return rc == SND_E_BUSY ? 1 : -1;
}

void plat_audio_close() { snd_stream_close(); }

int plat_web_ready() { return web::job_net_ready(); }
int plat_web_start(const char* url) { return web::job_start(url); }
void plat_web_cancel() { web::job_cancel(); }
int plat_web_state() { return web::job_state(); }
void plat_web_progress(int* phase, long long* bytes) { web::job_progress(phase, bytes); }
const web::FetchResult* plat_web_result() { return web::job_result(); }
void plat_web_release() { web::job_release(); }
void plat_web_abandon() { web::job_abandon(); }

int plat_doom_start() { return rio_doom_start(); }
void plat_doom_stop() { rio_doom_stop(); }
int plat_doom_step() { return rio_doom_step(); }

static void copy_text(char* dst, int cap, const char* src)
{
    int n = 0;
    while (src && src[n] && n < cap - 1) { dst[n] = src[n]; ++n; }
    dst[n] = 0;
}

void plat_doom_info(PlatDoomInfo* info)
{
    info->state = rio_doom_state();
    info->frames = rio_doom_frames();
    info->tics = rio_doom_tics();
    info->in_level = rio_doom_in_level();
    info->menu_open = rio_doom_menu_open();
    info->builtin_wad = rio_doom_wad_builtin();
    copy_text(info->wad, (int)sizeof(info->wad), rio_doom_wad_name());
    copy_text(info->message, (int)sizeof(info->message), rio_doom_message());
    info->heap_free = rio_doom_heap_free();
    info->heap_size = rio_doom_heap_size();
}

const uint8_t* plat_doom_frame() { return rio_doom_frame(); }
const uint32_t* plat_doom_palette() { return rio_doom_palette(); }
void plat_doom_key(int doomkey, int down) { rio_doom_key(doomkey, down); }
void plat_doom_resync() { rio_doom_resync(); }
int plat_keys_poll(uint8_t held[32], uint8_t pressed[32]) { return virtio_input_keys_poll(held, pressed); }

void plat_request_terminal_mode()
{
    display_request(DISPLAY_MODE_TERMINAL);
}

}   /* namespace gui */
