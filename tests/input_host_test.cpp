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
 * Host test of the single input dispatcher (drivers/input.cpp): routing of virtio-input and USB events to the shell key queue
 * or to the GUI sink, mode hotkeys, wheel scrolling, queue overflow, batching, re-entrancy. The device drivers and the console
 * are replaced by stubs. Built with sanitizers by linux/build.sh.
 */

#include "../drivers/input.cpp"
#include <cstdio>
#include <cstdlib>
#include <deque>

static int g_checks, g_failed;
#define CHECK(c)                                                                          \
    do                                                                                    \
    {                                                                                     \
        ++g_checks;                                                                       \
        if (!(c))                                                                         \
        {                                                                                 \
            ++g_failed;                                                                   \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);            \
        }                                                                                 \
    } while (0)
#define CHECK_EQ(a, b)                                                                    \
    do                                                                                    \
    {                                                                                     \
        long long va_ = (long long)(a), vb_ = (long long)(b);                             \
        ++g_checks;                                                                       \
        if (va_ != vb_)                                                                   \
        {                                                                                 \
            ++g_failed;                                                                   \
            std::fprintf(stderr, "FAIL %s:%d: %s == %s (%lld vs %lld)\n", __FILE__, __LINE__, #a, #b, va_, vb_); \
        }                                                                                 \
    } while (0)

/* ---- stubs ------------------------------------------------------------------------------------------------------------------ */
static std::deque<RioInputEvent> g_virtio;
static std::deque<char> g_usb;
static int g_poll_calls, g_scroll_pages, g_scroll_lines, g_snaps;
static int g_reenter_result = -1;

int virtio_input_poll(RioInputEvent* ev)
{
    ++g_poll_calls;
    if (g_virtio.empty()) return 0;
    *ev = g_virtio.front();
    g_virtio.pop_front();
    return 1;
}
int usb_try_get_key(char* out)
{
    if (g_usb.empty()) return 0;
    *out = g_usb.front();
    g_usb.pop_front();
    return 1;
}
void console_scroll_pages(int pages) { g_scroll_pages += pages; }
void console_scroll_lines(int lines) { g_scroll_lines += lines; }
void console_snap_to_bottom() { ++g_snaps; }

static RioInputEvent kev(int key)
{
    RioInputEvent e = {};
    e.kind = RIO_INPUT_KEY;
    e.key = (char)key;
    return e;
}
static RioInputEvent pev(int x, int y, int pressed)
{
    RioInputEvent e = {};
    e.kind = RIO_INPUT_POINTER;
    e.x = x;
    e.y = y;
    e.pressed = (uint32_t)pressed;
    return e;
}
static RioInputEvent sev(int d)
{
    RioInputEvent e = {};
    e.kind = RIO_INPUT_SCROLL;
    e.scroll = d;
    return e;
}

/* a sink that records everything */
static int s_keys[512], s_nkeys;
static int s_px[512], s_py[512], s_pp[512], s_npointer;
static int s_scroll_sum, s_nscroll;
static int s_reenter;
static void sink_key(int k)
{
    if (s_nkeys < 512) s_keys[s_nkeys++] = k;
    if (s_reenter) g_reenter_result = input_pump();       /* a callback must not recurse into the pump */
}
static void sink_pointer(int x, int y, int p)
{
    if (s_npointer < 512) { s_px[s_npointer] = x; s_py[s_npointer] = y; s_pp[s_npointer] = p; ++s_npointer; }
}
static void sink_scroll(int d) { s_scroll_sum += d; ++s_nscroll; }
static const InputSink k_sink = {sink_key, sink_pointer, sink_scroll};

static void reset_all()
{
    input_set_sink(0);
    input_flush();
    g_virtio.clear();
    g_usb.clear();
    g_poll_calls = g_scroll_pages = g_scroll_lines = g_snaps = 0;
    s_nkeys = s_npointer = s_scroll_sum = s_nscroll = s_reenter = 0;
    g_reenter_result = -1;
    char c;
    while (input_key_pop(&c)) {}
    input_take_hotkey();
}

static void test_shell_mode()
{
    reset_all();
    CHECK(!input_sink_active());
    CHECK_EQ(input_pump(), 0);
    CHECK(!input_key_pending());
    char c = 0;
    CHECK(!input_key_pop(&c) && !input_key_pop(0));
    g_virtio.push_back(kev('h'));
    g_virtio.push_back(kev('i'));
    g_usb.push_back('!');
    g_usb.push_back('\n');
    g_usb.push_back(8);
    CHECK_EQ(input_pump(), 5);
    CHECK(input_key_pending());
    const char want[] = {'h', 'i', '!', '\n', 8};
    for (int i = 0; i < 5; ++i)
    {
        CHECK(input_key_pop(&c));
        CHECK_EQ(c, want[i]);
    }
    CHECK(!input_key_pending());
    CHECK(g_snaps >= 5);                                      /* typing returns the console view to the bottom */
    /* every byte value that is a plain key reaches the shell, editing keys and hotkeys do not */
    for (int k = 1; k < 0x80; ++k) g_virtio.push_back(kev(k));
    input_pump();
    input_pump();
    int n = 0;
    while (input_key_pop(&c)) ++n;
    CHECK_EQ(n, 127);                                         /* the queue holds INPUT_KEYQ - 1 keys; none lost below that */
    reset_all();
    g_virtio.push_back(kev(INPUT_KEY_UP));                    /* arrows are shell keys (history, cursor) */
    g_virtio.push_back(kev(INPUT_KEY_DOWN));
    g_virtio.push_back(kev(INPUT_KEY_LEFT));
    g_virtio.push_back(kev(INPUT_KEY_RIGHT));
    input_pump();
    for (int k = INPUT_KEY_UP; k <= INPUT_KEY_RIGHT; ++k) { CHECK(input_key_pop(&c)); CHECK_EQ((unsigned char)c, k); }
    g_virtio.push_back(kev(INPUT_KEY_HOME));                  /* editing keys are not for the shell */
    g_virtio.push_back(kev(INPUT_KEY_END));
    g_virtio.push_back(kev(INPUT_KEY_DELETE));
    g_virtio.push_back(kev(0xFE));
    input_pump();
    CHECK(!input_key_pending());
    /* PgUp / PgDn scroll the console and are not queued */
    g_virtio.push_back(kev(INPUT_KEY_PGUP));
    g_virtio.push_back(kev(INPUT_KEY_PGUP));
    g_virtio.push_back(kev(INPUT_KEY_PGDN));
    g_usb.push_back((char)INPUT_KEY_PGUP);
    input_pump();
    CHECK_EQ(g_scroll_pages, 2);
    CHECK(!input_key_pending());
    /* the wheel scrolls the console three lines per notch, up = older output */
    g_virtio.push_back(sev(2));
    g_virtio.push_back(sev(-1));
    input_pump();
    CHECK_EQ(g_scroll_lines, 3);
    /* the pointer is dropped without a sink (and counted) */
    g_virtio.push_back(pev(100, 100, 1));
    input_pump();
    CHECK(!input_key_pending());
    /* the DEL byte of a USB Delete key is a normal key for the shell */
    g_usb.push_back(0x7F);
    input_pump();
    CHECK(input_key_pop(&c));
    CHECK_EQ((unsigned char)c, 0x7F);
    /* unknown event kinds are ignored */
    RioInputEvent junk = {};
    junk.kind = 99;
    g_virtio.push_back(junk);
    junk.kind = RIO_INPUT_NONE;
    g_virtio.push_back(junk);
    CHECK_EQ(input_pump(), 2);
    CHECK(!input_key_pending());
}

static void test_hotkeys()
{
    reset_all();
    CHECK_EQ(input_take_hotkey(), 0);
    g_virtio.push_back(kev(INPUT_KEY_VT_GUI));
    g_virtio.push_back(kev('a'));
    input_pump();
    CHECK_EQ(input_take_hotkey(), INPUT_KEY_VT_GUI);
    CHECK_EQ(input_take_hotkey(), 0);                          /* reading clears it */
    char c;
    CHECK(input_key_pop(&c) && c == 'a' && !input_key_pending());     /* the hotkey itself never reaches the shell */
    g_usb.push_back((char)INPUT_KEY_VT_TERMINAL);                     /* USB keyboards produce the same codes */
    input_pump();
    CHECK_EQ(input_take_hotkey(), INPUT_KEY_VT_TERMINAL);
    /* the last one wins */
    g_virtio.push_back(kev(INPUT_KEY_VT_TERMINAL));
    g_virtio.push_back(kev(INPUT_KEY_VT_GUI));
    input_pump();
    CHECK_EQ(input_take_hotkey(), INPUT_KEY_VT_GUI);
    /* hotkeys work in GUI mode too and are not forwarded to the sink */
    input_set_sink(&k_sink);
    g_virtio.push_back(kev(INPUT_KEY_VT_TERMINAL));
    input_pump();
    CHECK_EQ(input_take_hotkey(), INPUT_KEY_VT_TERMINAL);
    CHECK_EQ(s_nkeys, 0);
    /* flush drops a pending hotkey */
    g_virtio.push_back(kev(INPUT_KEY_VT_GUI));
    input_pump();
    input_flush();
    CHECK_EQ(input_take_hotkey(), 0);
    InputStats st;
    input_get_stats(&st);
    CHECK(st.hotkeys >= 4);
    input_get_stats(0);                                        /* null tolerated */
}

static void test_sink()
{
    reset_all();
    char c;
    g_virtio.push_back(kev('q'));
    input_pump();
    CHECK(input_key_pending());
    input_set_sink(&k_sink);                                   /* switching to the GUI drops the keys typed for the shell */
    CHECK(input_sink_active());
    CHECK(!input_key_pending() && !input_key_pop(&c));
    g_virtio.push_back(kev('a'));
    g_virtio.push_back(kev(INPUT_KEY_UP));
    g_virtio.push_back(kev(INPUT_KEY_PGUP));                   /* the GUI gets paging keys too */
    g_virtio.push_back(kev(INPUT_KEY_HOME));
    g_virtio.push_back(pev(16000, 8000, 1));
    g_virtio.push_back(pev(16001, 8001, 7));                   /* any non-zero press is 1 */
    g_virtio.push_back(pev(0, 32767, 0));
    g_virtio.push_back(sev(2));
    g_virtio.push_back(sev(-5));
    g_usb.push_back('z');
    g_usb.push_back(0x7F);                                     /* USB Delete -> the editing key */
    g_usb.push_back('\n');
    input_pump();
    CHECK_EQ(s_nkeys, 7);
    const int keys[7] = {'a', INPUT_KEY_UP, INPUT_KEY_PGUP, INPUT_KEY_HOME, 'z', INPUT_KEY_DELETE, '\n'};
    for (int i = 0; i < 7 && i < s_nkeys; ++i) CHECK_EQ(s_keys[i], keys[i]);
    CHECK_EQ(s_npointer, 3);
    CHECK(s_px[0] == 16000 && s_py[0] == 8000 && s_pp[0] == 1);
    CHECK(s_pp[1] == 1 && s_pp[2] == 0 && s_px[2] == 0 && s_py[2] == 32767);
    CHECK_EQ(s_nscroll, 2);
    CHECK_EQ(s_scroll_sum, -3);                                /* raw notches, no line conversion */
    CHECK(!input_key_pending());                               /* nothing reached the shell */
    CHECK_EQ(g_scroll_lines, 0);
    CHECK_EQ(g_scroll_pages, 0);
    /* back to the shell */
    input_set_sink(0);
    CHECK(!input_sink_active());
    g_virtio.push_back(kev('b'));
    input_pump();
    CHECK(input_key_pop(&c) && c == 'b');
    /* a sink with missing members drops those kinds of events */
    static const InputSink partial = {0, 0, sink_scroll};
    input_set_sink(&partial);
    int before = s_nscroll;
    g_virtio.push_back(kev('x'));
    g_virtio.push_back(pev(1, 2, 1));
    g_virtio.push_back(sev(1));
    g_usb.push_back('y');
    input_pump();
    CHECK_EQ(s_nscroll, before + 1);
    CHECK(!input_key_pending());
    static const InputSink empty = {0, 0, 0};
    input_set_sink(&empty);
    g_virtio.push_back(kev('x'));
    g_virtio.push_back(pev(1, 2, 1));
    g_virtio.push_back(sev(1));
    input_pump();
    CHECK(!input_key_pending());
    /* the same sink again does not flush */
    input_set_sink(0);
    g_virtio.push_back(kev('k'));
    input_pump();
    input_set_sink(0);
    CHECK(input_key_pending());
}

static void test_reentrancy_and_batching()
{
    reset_all();
    input_set_sink(&k_sink);
    s_reenter = 1;
    g_virtio.push_back(kev('a'));
    g_virtio.push_back(kev('b'));
    CHECK_EQ(input_pump(), 2);
    CHECK_EQ(g_reenter_result, 0);                             /* the nested call did nothing */
    CHECK_EQ(s_nkeys, 2);
    s_reenter = 0;
    reset_all();
    /* a flood is handled in bounded batches, nothing is lost */
    for (int i = 0; i < 300; ++i) g_virtio.push_back(sev(1));
    input_set_sink(&k_sink);
    int total = 0, calls = 0;
    int h;
    while ((h = input_pump()) > 0 && calls < 20)
    {
        CHECK(h <= 64 + 64);
        total += h;
        ++calls;
    }
    CHECK_EQ(total, 300);
    CHECK(calls >= 5);
    CHECK_EQ(s_scroll_sum, 300);
    /* USB keys are batched too */
    reset_all();
    for (int i = 0; i < 150; ++i) g_usb.push_back('a');
    input_set_sink(&k_sink);
    total = 0;
    calls = 0;
    while ((h = input_pump()) > 0 && calls < 20)
    {
        total += h;
        ++calls;
    }
    CHECK_EQ(total, 150);
    CHECK_EQ(s_nkeys, 150);
}

static void test_queue_overflow()
{
    reset_all();
    InputStats before;
    input_get_stats(&before);
    for (int i = 0; i < 400; ++i) g_virtio.push_back(kev('a' + i % 26));
    for (int i = 0; i < 8; ++i) input_pump();
    InputStats after;
    input_get_stats(&after);
    char c;
    int n = 0;
    while (input_key_pop(&c))
    {
        CHECK_EQ(c, 'a' + n % 26);                              /* the first keys survive in order, the rest are dropped */
        ++n;
    }
    CHECK_EQ(n, 127);
    CHECK_EQ((long long)(after.dropped_keys - before.dropped_keys), 400 - 127);
    CHECK(!input_key_pending());
    /* the queue is usable again after it was full */
    g_virtio.push_back(kev('Z'));
    input_pump();
    CHECK(input_key_pop(&c) && c == 'Z');
    /* wrap around the ring many times */
    for (int round = 0; round < 50; ++round)
    {
        for (int i = 0; i < 100; ++i) g_virtio.push_back(kev(33 + (i + round) % 90));
        input_pump();
        input_pump();
        for (int i = 0; i < 100; ++i)
        {
            CHECK(input_key_pop(&c));
            if (c != 33 + (i + round) % 90) { CHECK(0); break; }
        }
        CHECK(!input_key_pending());
    }
}

static void test_fuzz()
{
    reset_all();
    uint32_t r = 0xABCDEF01u;
    auto rnd = [&r]() { r ^= r << 13; r ^= r >> 17; r ^= r << 5; return r; };
    for (int it = 0; it < 20000; ++it)
    {
        switch (rnd() % 8)
        {
        case 0: g_virtio.push_back(kev((int)(rnd() & 255))); break;
        case 1: g_virtio.push_back(pev((int)(rnd() % 40000) - 3000, (int)(rnd() % 40000) - 3000, (int)(rnd() & 3))); break;
        case 2: g_virtio.push_back(sev((int)(rnd() % 21) - 10)); break;
        case 3: g_usb.push_back((char)(rnd() & 255)); break;
        case 4: input_set_sink((rnd() & 1) ? &k_sink : 0); break;
        case 5:
        {
            char c;
            for (int k = (int)(rnd() % 8); k > 0; --k) (void)input_key_pop(&c);
            break;
        }
        case 6: (void)input_take_hotkey(); break;
        default: input_pump(); break;
        }
        s_nkeys = s_npointer = 0;                                /* the recorders are small: keep them from filling up */
    }
    while (input_pump() > 0) {}
    char c;
    int n = 0;
    while (input_key_pop(&c)) ++n;
    CHECK(n <= 127);
    CHECK(!input_key_pending());
}

int main()
{
    test_shell_mode();
    test_hotkeys();
    test_sink();
    test_reentrancy_and_batching();
    test_queue_overflow();
    test_fuzz();
    std::printf("input host test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
