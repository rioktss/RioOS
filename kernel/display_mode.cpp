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

#include "display_mode.h"
#include "console.h"
#include "fb.h"
#include "fwcfg.h"
#include "input.h"
#include "idle_hook.h"
#include "interrupt.h"
#include "timer.h"
#include "thread.h"
#include "uart.h"
#include "gui/gui.h"
#include "../games/doom/rioos/rio_doom.h"

/* the Terminal app resizes the console to its window; this is what it starts with when no GUI ran yet */
#define HEADLESS_COLS 80
#define HEADLESS_ROWS 24
#define FRAME_INTERVAL_MS 8U

extern "C" char __stack_bottom[];
extern "C" char __stack_top[];
#define STACK_PATTERN 0xA5A5A5A5A5A5A5A5ULL

static int g_mode = DISPLAY_MODE_SERIAL;
static int g_pending = -1;
static int g_in_idle = 0;
static int g_switching = 0;                 /* display_set_mode() is running: no frame, no nested switch */
static uint64_t g_last_frame_ms = 0;        /* time of the previous GUI frame (0: none since the GUI started) */
static int g_tz_minutes = 0;
static const char* g_error = "";
static uint64_t g_last_ms = 0;
static DisplayStats g_stats;

static void gui_key(int key) { gui::gui_input_key(key); }
static void gui_pointer(int x, int y, int pressed) { gui::gui_input_pointer(x, y, pressed); }
static void gui_scroll(int delta) { gui::gui_input_scroll(delta); }

static const InputSink gui_sink = { gui_key, gui_pointer, gui_scroll };

int display_mode() { return g_mode; }

const char* display_mode_name(int mode)
{
    switch (mode)
    {
        case DISPLAY_MODE_SERIAL: return "serial";
        case DISPLAY_MODE_TERMINAL: return "terminal";
        case DISPLAY_MODE_GUI: return "gui";
        default: return "?";
    }
}

static int name_equal(const char* a, const char* b)
{
    while (*a && *b) { if (*a != *b) return 0; ++a; ++b; }
    return *a == *b;
}

int display_mode_from_name(const char* name)
{
    if (!name) return -1;
    for (int m = 0; m <= DISPLAY_MODE_GUI; ++m)
        if (name_equal(name, display_mode_name(m))) return m;
    return -1;
}

const char* display_error() { return g_error; }
int display_tz_minutes() { return g_tz_minutes; }

void display_set_tz_minutes(int minutes)
{
    if (minutes < -14 * 60) minutes = -14 * 60;
    if (minutes > 14 * 60) minutes = 14 * 60;
    g_tz_minutes = minutes;
}

void display_get_stats(DisplayStats* out)
{
    if (out) *out = g_stats;
}

/* The shell thread runs on the boot stack (and the GUI frame loop runs on the shell thread): paint the unused part once, so
   `display status` can report how deep the stack ever got. */
static void stack_paint()
{
    uint64_t sp;
    asm volatile("mov %0, sp" : "=r"(sp));
    uint64_t lo = (uint64_t)__stack_bottom;
    uint64_t hi = (sp - 1024ULL) & ~7ULL;
    if (hi <= lo || hi > (uint64_t)__stack_top) return;
    for (uint64_t p = lo; p < hi; p += 8) *(volatile uint64_t*)p = STACK_PATTERN;
}

static uint64_t stack_peak()
{
    uint64_t lo = (uint64_t)__stack_bottom, top = (uint64_t)__stack_top;
    uint64_t p = lo;
    while (p < top && *(volatile uint64_t*)p == STACK_PATTERN) p += 8;
    return top - p;
}

void display_boot()
{
    stack_paint();
    pump_hook_set(display_idle);
    if (fb_has_display() && console_start() == 0)
    {
        g_mode = DISPLAY_MODE_TERMINAL;
        uart_puts_serial_only("Console: framebuffer terminal active (mouse wheel / Shift+PageUp scroll).\r\n");
    }
    else
        g_mode = DISPLAY_MODE_SERIAL;
}

static int leave_gui()
{
    if (g_mode != DISPLAY_MODE_GUI) return 0;
    gui::gui_stop();
    input_set_sink(0);
    g_mode = DISPLAY_MODE_TERMINAL;      /* until the caller decides; the console is detached */
    return 0;
}

static int display_set_mode_impl(int mode)
{
    g_error = "";
    if (mode < DISPLAY_MODE_SERIAL || mode > DISPLAY_MODE_GUI) { g_error = "unknown display mode"; return -1; }
    if (mode == g_mode) return 0;

    if (mode == DISPLAY_MODE_GUI)
    {
        if (!fb_has_display()) { g_error = "no display (UART only); start QEMU with -device virtio-gpu-device"; return -1; }
        if (!console_active() && console_start_headless(HEADLESS_COLS, HEADLESS_ROWS) != 0) { g_error = "console start failed"; return -1; }
        console_detach_display();
        if (gui::gui_start() != 0)
        {
            g_error = gui::gui_error();
            if (g_mode != DISPLAY_MODE_SERIAL) console_attach_display();
            return -1;
        }
        input_set_sink(&gui_sink);
        g_mode = DISPLAY_MODE_GUI;
        ++g_stats.switches;
        return 0;
    }

    leave_gui();
    if (mode == DISPLAY_MODE_TERMINAL)
    {
        if (!fb_has_display()) { g_error = "no display (UART only)"; g_mode = DISPLAY_MODE_SERIAL; return -1; }
        if (!console_active() && console_start() != 0) { g_error = "console start failed"; g_mode = DISPLAY_MODE_SERIAL; return -1; }
        if (console_attach_display() != 0) { g_error = "frame buffer not available"; g_mode = DISPLAY_MODE_SERIAL; return -1; }
        g_mode = DISPLAY_MODE_TERMINAL;
    }
    else
    {
        /* serial only: nothing is drawn any more, the model keeps recording for a later switch back */
        console_detach_display();
        if (fb_has_display())
        {
            fb_clear(0x00000000U);
            fb_present();
        }
        g_mode = DISPLAY_MODE_SERIAL;
    }
    ++g_stats.switches;
    return 0;
}

int display_set_mode(int mode)
{
    if (g_switching) { g_error = "a display switch is already running"; return -1; }
    g_switching = 1;
    g_last_frame_ms = 0;
    int rc = display_set_mode_impl(mode);
    g_switching = 0;
    return rc;
}

void display_request(int mode)
{
    if (mode >= DISPLAY_MODE_SERIAL && mode <= DISPLAY_MODE_GUI) g_pending = mode;
}

void display_boot_finish()
{
    char buf[40];
    if (fwcfg_read_file("opt/rioos/tz", buf, (int)sizeof(buf)) > 0)
    {
        int i = 0, neg = 0, v = 0;
        if (buf[i] == '-') { neg = 1; ++i; }
        else if (buf[i] == '+') ++i;
        while (buf[i] >= '0' && buf[i] <= '9' && v < 100000) { v = v * 10 + (buf[i] - '0'); ++i; }
        display_set_tz_minutes(neg ? -v : v);
    }
    int n = fwcfg_read_file("opt/rioos/display", buf, (int)sizeof(buf));
    if (n <= 0) return;
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r' || buf[n - 1] == ' ')) buf[--n] = 0;
    int want = display_mode_from_name(buf);
    if (want < 0)
    {
        uart_puts("Display: ignoring unknown opt/rioos/display value '");
        uart_puts(buf);
        uart_puts("'.\r\n");
        return;
    }
    if (want != g_mode && display_set_mode(want) != 0)
    {
        uart_puts("Display: cannot start ");
        uart_puts(display_mode_name(want));
        uart_puts(" mode: ");
        uart_puts(display_error());
        uart_puts("\r\n");
    }
}

void display_pump() { display_idle(); }

#define DEFER_MAX 4
static display_job_fn g_deferred[DEFER_MAX];
static int g_deferred_running = 0;

int display_defer(display_job_fn fn)
{
    if (!fn) return -1;
    for (int i = 0; i < DEFER_MAX; ++i)
        if (g_deferred[i] == fn) return 0;
    for (int i = 0; i < DEFER_MAX; ++i)
        if (!g_deferred[i])
        {
            g_deferred[i] = fn;
            return 0;
        }
    return -1;
}

static uint32_t g_def_calls, g_def_ran, g_def_skip, g_def_why;

void display_run_deferred()
{
    ++g_def_calls;
    if (g_deferred_running || g_in_idle || g_switching) { ++g_def_skip; g_def_why = 1; return; }     /* never inside a GUI frame, a switch or another job */
    if (interrupt_in_irq() || thread_current() != 0) { ++g_def_skip; g_def_why = 2; return; }
    g_deferred_running = 1;
    while (g_deferred[0])
    {
        ++g_def_ran;
        display_job_fn fn = g_deferred[0];
        for (int i = 0; i + 1 < DEFER_MAX; ++i) g_deferred[i] = g_deferred[i + 1];
        g_deferred[DEFER_MAX - 1] = 0;
        fn();
    }
    g_deferred_running = 0;
}

void display_idle()
{
    if (g_in_idle || g_switching) return;
    if (interrupt_in_irq()) return;                    /* never from an interrupt handler */
    if (thread_current() != 0) return;                 /* only the shell thread drives the screen */
    if (!fb_has_display()) return;
    uint64_t now = timer_millis();
    if (now - g_last_ms < FRAME_INTERVAL_MS) return;
    g_last_ms = now;
    g_in_idle = 1;

    input_pump();
    int hk = input_take_hotkey();
    if (hk == INPUT_KEY_VT_TERMINAL) g_pending = DISPLAY_MODE_TERMINAL;
    else if (hk == INPUT_KEY_VT_GUI) g_pending = DISPLAY_MODE_GUI;
    if (g_pending >= 0)
    {
        int want = g_pending;
        g_pending = -1;
        if (want != g_mode && display_set_mode(want) != 0)
        {
            uart_puts("Display: switch to ");
            uart_puts(display_mode_name(want));
            uart_puts(" failed: ");
            uart_puts(display_error());
            uart_puts("\r\n");
        }
    }
    if (g_mode == DISPLAY_MODE_GUI)
    {
        if (!gui::gui_active()) display_set_mode(DISPLAY_MODE_TERMINAL);
        else
        {
            uint64_t t0 = timer_millis();
            if (g_last_frame_ms && t0 - g_last_frame_ms > g_stats.max_gap_ms) g_stats.max_gap_ms = (uint32_t)(t0 - g_last_frame_ms);
            g_last_frame_ms = t0;
            int busy = gui::gui_frame();
            uint32_t dt = (uint32_t)(timer_millis() - t0);
            ++g_stats.frames;
            if (busy) ++g_stats.busy_frames;
            g_stats.last_frame_ms = dt;
            if (dt > g_stats.max_frame_ms) g_stats.max_frame_ms = dt;
        }
    }
    else
        g_last_frame_ms = 0;
    g_in_idle = 0;
}

/* ---------------------------------------------------------------- shell commands ---------------------------------- */

static void put_u(uint64_t v)
{
    char tmp[24];
    int n = 0;
    if (v == 0) tmp[n++] = '0';
    while (v > 0 && n < 23) { tmp[n++] = (char)('0' + (int)(v % 10U)); v /= 10U; }
    while (n > 0) uart_putc(tmp[--n]);
}

static void put_tz(int minutes)
{
    uart_puts("UTC");
    int m = minutes < 0 ? -minutes : minutes;
    uart_putc(minutes < 0 ? '-' : '+');
    if (m / 60 < 10) uart_putc('0');
    put_u((uint64_t)(m / 60));
    uart_putc(':');
    if (m % 60 < 10) uart_putc('0');
    put_u((uint64_t)(m % 60));
}

static void display_status()
{
    uart_puts("Display mode : "); uart_puts(display_mode_name(g_mode)); uart_puts("\r\n");
    uart_puts("Frame buffer : ");
    if (fb_has_display())
    {
        uart_puts(fb_backend_name()); uart_putc(' ');
        put_u((uint64_t)fb_get_width()); uart_putc('x'); put_u((uint64_t)fb_get_height());
    }
    else uart_puts("none (UART only)");
    uart_puts("\r\nConsole      : ");
    if (console_active())
    {
        put_u((uint64_t)console_columns()); uart_putc('x'); put_u((uint64_t)console_rows());
        uart_puts(console_display_attached() ? " cells, drawn on the frame buffer" : " cells, model only (not drawn)");
    }
    else uart_puts("inactive");
    uart_puts("\r\nGUI          : ");
    if (gui::gui_active())
    {
        uart_puts("running, frames "); put_u(g_stats.frames);
        uart_puts(" (busy "); put_u(g_stats.busy_frames);
        uart_puts("), last "); put_u(g_stats.last_frame_ms);
        uart_puts(" ms, slowest "); put_u(g_stats.max_frame_ms); uart_puts(" ms, longest gap "); put_u(g_stats.max_gap_ms); uart_puts(" ms");
    }
    else uart_puts("stopped");
    uart_puts("\r\nDoom         : ");
    switch (rio_doom_state())
    {
    case RIO_DOOM_RUNNING:
        uart_puts("running ("); uart_puts(rio_doom_wad_name()); uart_puts(rio_doom_wad_builtin() ? ", built in" : ", from ~/games/doom");
        uart_puts("), frames "); put_u(rio_doom_frames());
        uart_puts(", tics "); put_u(rio_doom_tics());
        uart_puts(", level "); uart_puts(rio_doom_in_level() ? "yes" : "no");
        uart_puts(", menu "); uart_puts(rio_doom_menu_open() ? "yes" : "no");
        uart_puts(", heap free "); put_u(rio_doom_heap_free() / 1024U);
        uart_puts(" of "); put_u(rio_doom_heap_size() / 1024U); uart_puts(" KB");
        break;
    case RIO_DOOM_ENDED: uart_puts("ended"); break;
    case RIO_DOOM_ERROR: uart_puts("error: "); uart_puts(rio_doom_message()); break;
    default: uart_puts("off"); break;
    }
    InputStats is;
    input_get_stats(&is);
    uart_puts("\r\nInput        : keys "); put_u(is.keys);
    uart_puts(", pointer events "); put_u(is.pointer);
    uart_puts(", wheel "); put_u(is.scroll);
    uart_puts(", hotkeys "); put_u(is.hotkeys);
    uart_puts(", dropped keys "); put_u(is.dropped_keys);
    {
        int q = 0;
        for (int i = 0; i < DEFER_MAX; ++i) q += g_deferred[i] ? 1 : 0;
        uart_puts("\r\nDeferred     : queued "); put_u((uint64_t)q);
        uart_puts(", jobs run "); put_u(g_def_ran);
        uart_puts(", idle checks "); put_u(g_def_calls);
        uart_puts(", skipped "); put_u(g_def_skip);
        uart_puts(" (last reason "); put_u(g_def_why); uart_puts(")");
    }
    uart_puts("\r\nShell stack  : peak "); put_u(stack_peak());
    uart_puts(" of "); put_u((uint64_t)(__stack_top - __stack_bottom)); uart_puts(" bytes");
    uart_puts("\r\nTime zone    : "); put_tz(g_tz_minutes);
    uart_puts("\r\nSwitch       : display terminal | gui | serial   (Ctrl+Alt+F1 text, Ctrl+Alt+F2 GUI)\r\n");
}

void command_display(const char* argument)
{
    const char* p = argument ? argument : "";
    while (*p == ' ' || *p == '\t') ++p;
    char word[16];
    int n = 0;
    while (*p && *p != ' ' && *p != '\t' && n < 15) word[n++] = *p++;
    word[n] = 0;
    if (n == 0 || name_equal(word, "status")) { display_status(); return; }
    if (name_equal(word, "help") || name_equal(word, "-h") || name_equal(word, "--help"))
    {
        uart_puts("usage: display [status|terminal|gui|serial|resetstats|browser]\r\n"
                  "  terminal  text console on the screen     gui     native GUI on the screen (Terminal app = this shell)\r\n"
                  "  serial    nothing on the screen          status  current mode, frame buffer, GUI and input counters\r\n"
                  "  resetstats  zero the slowest frame / longest gap counters of `display status`\r\n"
                  "  browser     state of the Browser app (page, history, loading);  browser text [n]  the first n laid-out lines;  browser find TEXT  window position of TEXT\r\n"
                  "  also: startgui (= display gui), stopgui (= display terminal), Ctrl+Alt+F1 / Ctrl+Alt+F2\r\n");
        return;
    }
    if (name_equal(word, "browser"))
    {
        while (*p == ' ' || *p == '\t') ++p;
        char buf[1400];
        if (*p == 't')            /* display browser text [lines]: the text of the page as laid out */
        {
            while (*p && *p != ' ' && *p != '\t') ++p;
            while (*p == ' ' || *p == '\t') ++p;
            int want = 0;
            while (*p >= '0' && *p <= '9' && want < 1000) want = want * 10 + (*p++ - '0');
            if (want <= 0) want = 40;
            if (want > 400) want = 400;
            int shown = 0;
            for (int i = 0; i < want && gui::gui_browser_text_line(i, buf, 400); ++i)
            {
                uart_puts("browser line "); put_u((uint64_t)i); uart_puts(": "); uart_puts(buf); uart_puts("\r\n");
                ++shown;
            }
            if (shown == 0) uart_puts("browser: no page\r\n");
            return;
        }
        if (*p == 'f')            /* display browser find TEXT: where on the window the text is (x y), to tap a link */
        {
            while (*p && *p != ' ' && *p != '\t') ++p;
            while (*p == ' ' || *p == '\t') ++p;
            int x = 0, y = 0;
            if (*p && gui::gui_browser_find(p, &x, &y))
            {
                uart_puts("browser find: "); put_u((uint64_t)x); uart_puts(" "); put_u((uint64_t)(y < 0 ? 0 : y)); uart_puts("\r\n");
            }
            else uart_puts("browser find: none\r\n");
            return;
        }
        if (gui::gui_browser_info(buf, (int)sizeof(buf)) == 0) uart_puts("browser: not opened yet\r\n");
        else { uart_puts("browser: "); uart_puts(buf); uart_puts("\r\n"); }
        return;
    }
    if (name_equal(word, "resetstats"))
    {
        g_stats.max_frame_ms = 0;
        g_stats.max_gap_ms = 0;
        g_last_frame_ms = 0;
        uart_puts("display: slowest frame and longest gap reset\r\n");
        return;
    }
    int want = display_mode_from_name(word);
    if (want < 0)
    {
        uart_puts("display: unknown mode '"); uart_puts(word); uart_puts("' (try: display help)\r\n");
        return;
    }
    if (want == g_mode)
    {
        uart_puts("display: already in "); uart_puts(display_mode_name(want)); uart_puts(" mode\r\n");
        return;
    }
    if (display_set_mode(want) != 0)
    {
        uart_puts("display: cannot switch to "); uart_puts(display_mode_name(want)); uart_puts(": "); uart_puts(display_error()); uart_puts("\r\n");
        return;
    }
    uart_puts("display: "); uart_puts(display_mode_name(want)); uart_puts(" mode\r\n");
}

void command_tz(const char* argument)
{
    const char* p = argument ? argument : "";
    while (*p == ' ' || *p == '\t') ++p;
    if (!*p)
    {
        uart_puts("time zone of the GUI clock: "); put_tz(g_tz_minutes);
        uart_puts("   (the RTC and `date` stay in UTC; usage: tz +07:00 | tz 7 | tz -5 | tz 330 minutes)\r\n");
        return;
    }
    int neg = 0;
    if (*p == '-') { neg = 1; ++p; }
    else if (*p == '+') ++p;
    int a = 0, digits = 0;
    while (*p >= '0' && *p <= '9' && a < 100000) { a = a * 10 + (*p - '0'); ++p; ++digits; }
    int minutes = 0;
    int ok = digits > 0;
    if (ok && *p == ':')
    {
        ++p;
        int b = 0, bd = 0;
        while (*p >= '0' && *p <= '9' && b < 1000) { b = b * 10 + (*p - '0'); ++p; ++bd; }
        if (bd == 0 || b > 59) ok = 0;
        minutes = a * 60 + b;
    }
    else minutes = a <= 14 ? a * 60 : a;               /* "7" is hours, "420" is minutes */
    while (*p == ' ' || *p == '\t') ++p;
    if (!ok || *p || minutes > 14 * 60)
    {
        uart_puts("tz: usage: tz [+HH:MM | -HH:MM | hours | minutes]   (range UTC-14:00 .. UTC+14:00)\r\n");
        return;
    }
    display_set_tz_minutes(neg ? -minutes : minutes);
    uart_puts("time zone of the GUI clock: "); put_tz(g_tz_minutes); uart_puts("\r\n");
}
