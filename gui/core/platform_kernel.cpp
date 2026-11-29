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
#include "fb.h"
#include "keyboard.h"
#include "memory.h"
#include "netstack.h"
#include "page_alloc.h"
#include "random.h"
#include "rtc.h"
#include "smp.h"
#include "timer.h"
#include "version.h"
#include "virtio_net.h"
#include "virtio_snd.h"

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

void plat_present(int y0, int y1)
{
    fb_present_rows(y0, y1);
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

void plat_request_terminal_mode()
{
    display_request(DISPLAY_MODE_TERMINAL);
}

}   /* namespace gui */
