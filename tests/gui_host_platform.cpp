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
int last_y0, last_y1;
unsigned long long present_rows;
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
int no_display;

void set_frame_buffer(int w, int h)
{
    free(fb_mem);
    fb_w = w;
    fb_h = h;
    fb_mem = (uint32_t*)calloc((size_t)w * (size_t)h, 4);
}

uint32_t* frame_buffer() { return fb_mem; }

void reset()
{
    now_ms = 1000;
    present_calls = 0;
    present_rows = 0;
    fail_alloc_after = -1;
    alloc_calls = 0;
    peak_bytes = live_bytes;
    term_ok = 1;
    terminal_requested = 0;
    last_term_key = 0;
    no_display = 0;
    if (!fb_mem) set_frame_buffer(1024, 768);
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

void plat_present(int y0, int y1)
{
    ++host::present_calls;
    host::last_y0 = y0;
    host::last_y1 = y1;
    host::present_rows += (unsigned long long)(y1 - y0);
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

void plat_term_key(int key) { host::last_term_key = key; }
void plat_term_scroll(int lines) { (void)lines; }
void plat_term_resize(int cols, int rows)
{
    host::term_cols = cols;
    host::term_rows = rows;
}

void plat_sysinfo(PlatSysInfo* info)
{
    memset(info, 0, sizeof(*info));
    strcpy(info->kernel, "MyKernel 1.15.1 aarch64");
    strcpy(info->cpu, "cortex-a72");
    strcpy(info->gpu, "virtio-gpu 1024x768");
    strcpy(info->net, "virtio-net");
    info->cpus = 4;
    info->ram_total_kb = 131072;
    info->ram_free_kb = 90000;
    info->uptime_s = 321;
    info->fb_w = host::fb_w;
    info->fb_h = host::fb_h;
    info->tz_minutes = 420;
    info->has_sound = 0;
}

void plat_request_terminal_mode() { host::terminal_requested = 1; }

}   // namespace gui
