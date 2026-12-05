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

#include "input.h"
#include "virtio_input.h"
#include "usb.h"
#include "console.h"

#define INPUT_KEYQ          128U
#define INPUT_BATCH         64U
#define WHEEL_LINES_PER_NOTCH 3

static uint8_t keyq[INPUT_KEYQ];
static uint32_t kq_head = 0, kq_tail = 0;
static const InputSink* sink = 0;
static int hotkey = 0;
static int in_pump = 0;
static InputStats stats;

static void key_push(uint8_t c)
{
    uint32_t next = (kq_head + 1U) % INPUT_KEYQ;
    if (next == kq_tail) { ++stats.dropped_keys; return; }
    keyq[kq_head] = c;
    kq_head = next;
}

static void dispatch_key(int key)
{
    key &= 0xFF;
    ++stats.keys;
    if (key == INPUT_KEY_VT_TERMINAL || key == INPUT_KEY_VT_GUI)
    {
        hotkey = key;
        ++stats.hotkeys;
        return;
    }
    if (sink)
    {
        /* the Delete key of a USB keyboard arrives as DEL (0x7F); the GUI wants the editing key */
        if (sink->key) sink->key(key == 0x7F ? INPUT_KEY_DELETE : key);
        return;
    }
    if (key == INPUT_KEY_PGUP) { console_scroll_pages(1); return; }      /* PgUp / PgDn scroll the console */
    if (key == INPUT_KEY_PGDN) { console_scroll_pages(-1); return; }
    if (key >= INPUT_KEY_HOME) return;                                   /* editing keys / hotkeys: not for the shell */
    console_snap_to_bottom();
    key_push((uint8_t)key);
}

static void dispatch_event(const RioInputEvent& ev)
{
    switch (ev.kind)
    {
        case RIO_INPUT_KEY:
            dispatch_key((unsigned char)ev.key);
            break;
        case RIO_INPUT_SCROLL:
            ++stats.scroll;
            if (sink) { if (sink->scroll) sink->scroll(ev.scroll); }
            else console_scroll_lines(ev.scroll * WHEEL_LINES_PER_NOTCH);   /* positive = wheel up = older output */
            break;
        case RIO_INPUT_POINTER:
            ++stats.pointer;
            if (sink && sink->pointer) sink->pointer(ev.x, ev.y, ev.pressed != 0 ? 1 : 0);
            break;
        default:
            break;
    }
}

void input_set_sink(const InputSink* s)
{
    if (sink != s) input_flush();
    sink = s;
}

int input_sink_active() { return sink != 0; }

int input_pump()
{
    if (in_pump) return 0;      /* a sink callback must never poll again */
    in_pump = 1;
    int handled = 0;
    RioInputEvent ev;
    for (uint32_t i = 0; i < INPUT_BATCH; ++i)
    {
        if (!virtio_input_poll(&ev)) break;
        ++handled;
        dispatch_event(ev);
    }
    char c = 0;
    for (uint32_t i = 0; i < INPUT_BATCH; ++i)
    {
        if (!usb_try_get_key(&c)) break;
        ++handled;
        dispatch_key((unsigned char)c);
    }
    in_pump = 0;
    return handled;
}

int input_key_pending() { return kq_head != kq_tail; }

int input_key_pop(char* out)
{
    if (!out || kq_head == kq_tail) return 0;
    *out = (char)keyq[kq_tail];
    kq_tail = (kq_tail + 1U) % INPUT_KEYQ;
    return 1;
}

void input_key_filter(int (*filter)(int))
{
    if (!filter) return;
    uint32_t n = (kq_head + INPUT_KEYQ - kq_tail) % INPUT_KEYQ;
    for (; n > 0; --n)                  /* rotate the queue once: order is kept, filtered keys are dropped */
    {
        uint8_t c = keyq[kq_tail];
        kq_tail = (kq_tail + 1U) % INPUT_KEYQ;
        if (filter(c)) continue;
        keyq[kq_head] = c;
        kq_head = (kq_head + 1U) % INPUT_KEYQ;
    }
}

int input_take_hotkey()
{
    int h = hotkey;
    hotkey = 0;
    return h;
}

void input_flush()
{
    kq_head = kq_tail = 0;
    hotkey = 0;
}

void input_get_stats(InputStats* out)
{
    if (out) *out = stats;
}
