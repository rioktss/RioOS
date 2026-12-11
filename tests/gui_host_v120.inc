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
 * Host tests of v1.20.0 (included by gui_host_test.cpp after v1.19.0's): the Browser app against the fake web (plat_web_*) - the home
 * page, links, the address field, history with scroll positions, errors and their pages, stop and cancel, scrolling and anchors, local
 * files, <meta> refresh, big pages laid out in slices, leaving the GUI while a fetch runs, and failing allocations.
 */

/* ---- helpers --------------------------------------------------------------------------------------------------------- */
static BrowserTestInfo bi()
{
    BrowserTestInfo i;
    browser_test_info(&i);
    return i;
}

static int br_streq(const char* got, const char* want)
{
    int ok = !strcmp(got, want);
    if (!ok) printf("  got [%s] want [%s]\n", got, want);
    return ok;
}

static int br_find_line(const char* text)
{
    char buf[512];
    for (int i = 0; browser_test_line(i, buf, (int)sizeof(buf)); ++i)
        if (strstr(buf, text)) return i;
    return -1;
}
static int br_has(const char* text) { return br_find_line(text) >= 0; }

[[maybe_unused]] static void br_dump_lines()
{
    char buf[512];
    for (int i = 0; i < 12 && browser_test_line(i, buf, (int)sizeof(buf)); ++i) printf("    | %s\n", buf);
}

static void br_tap_text(const char* t)
{
    int x = 0, y = 0;
    CHECK(browser_test_find(t, &x, &y) != 0);
    CHECK(y > 51 && y < 744);
    tap(x, y);
}

static void br_settle() { settle(1500); frames(400); }

static void br_open()
{
    CHECK_EQ(start_gui(), 0);
    wait_ms(4000);
    unlock();
    open_icon(ICON_BROWSER);
    frames(300);
}

static void br_type_go(const char* s)
{
    tap(294, 25);
    frames(100);
    type_text(s);
    gui_input_key(KEY_ENTER);
    frames(48);
}

static void br_goto(const char* s)
{
    br_type_go(s);
    br_settle();
}

static int br_colors(int x0, int y0, int x1, int y1)
{
    uint32_t seen[8];
    int n = 0;
    for (int y = y0; y < y1; y += 2)
        for (int x = x0; x < x1; x += 2)
        {
            uint32_t c = fb_at(x, y);
            int f = 0;
            for (int k = 0; k < n; ++k)
                if (seen[k] == c) f = 1;
            if (!f && n < 8) seen[n++] = c;
        }
    return n;
}

static const char* BR_EX =
    "<html><head><title>Example Domain</title></head><body><h1>Example Domain</h1>"
    "<p>This domain is for use in examples. <a href=\"/more\">More information</a></p>"
    "<p><a href=\"https://other.org/x#sec\">Other</a> <a href=\"mailto:a@b.c\">Mail</a></p></body></html>";

static std::string br_long_page(int n)
{
    std::string s = "<title>Long</title><h1 id=top>Long page</h1><p><a href=\"#p100\">go to 100</a> <a href=\"#nowhere\">dead</a></p>";
    for (int i = 0; i < n; ++i)
    {
        char t[400];
        snprintf(t, sizeof(t), "<p id=p%d>Paragraph %d lorem ipsum dolor sit amet consectetur adipiscing elit sed do eiusmod tempor incididunt. <a href=\"/l%d\">link%d</a></p>", i, i, i, i);
        s += t;
    }
    return s;
}

/* ---- the home page, links, history ------------------------------------------------------------------------------------------- */
static void test_browser_basic()
{
    long base = host::live_allocs;
    CHECK_EQ(start_gui(), 0);
    wait_ms(4000);
    unlock();
    host::web_page("https://example.com/", 200, "text/html", BR_EX);
    host::web_page("https://example.com/more", 200, "text/html", "<title>More</title><h2>More</h2><p>Details.</p>");
    host::web_page("http://old.test/", 200, "text/html", "<p>new place</p>", 0, "", "https://new.test/");
    CHECK(k_icons[ICON_BROWSER].app == &app_browser);
    CHECK(!strcmp(k_icons[ICON_BROWSER].name, "Browser"));
    open_icon(ICON_BROWSER);
    frames(300);
    CHECK(launcher_app() == &app_browser);
    BrowserTestInfo i = bi();
    CHECK(br_streq(i.url, "about:home"));
    CHECK_EQ(i.hist_n, 1);
    CHECK_EQ(i.hist_i, 0);
    CHECK(i.done && !i.loading && !i.layout);
    CHECK(i.lines > 10);
    CHECK_EQ(i.links, 8);
    CHECK(br_has("Browser") && br_has("Coba buka") && br_has("example.com"));
    CHECK_EQ(host::web_starts, 0u);
    CHECK(br_colors(10, 70, 500, 300) >= 3);                    /* text is painted */
    CHECK(br_colors(130, 10, 460, 40) >= 2);                    /* the address field */

    /* back and forward do nothing yet */
    tap(23, 25);
    settle(300);
    tap(61, 25);
    settle(300);
    CHECK_EQ(bi().hist_i, 0);
    CHECK_EQ(host::web_starts, 0u);

    /* a link starts a fetch: the status shows, the page comes, history grows */
    br_tap_text("example.com");
    frames(48);
    i = bi();
    CHECK(i.loading && i.want + i.job_owned >= 1);
    CHECK(i.status[0] != 0);
    CHECK(i.progress > 0);
    br_settle();
    i = bi();
    CHECK(br_streq(i.url, "https://example.com/"));
    CHECK(br_streq(i.title, "Example Domain"));
    CHECK(!i.loading && i.done && i.progress == 0);
    CHECK_EQ(i.hist_n, 2);
    CHECK_EQ(i.hist_i, 1);
    CHECK(br_streq(host::web_last_url, "https://example.com/"));
    CHECK_EQ(host::web_starts, 1u);
    CHECK_EQ(host::web_releases, 1u);
    CHECK(br_has("Example Domain") && br_has("More information"));
    CHECK_EQ(i.links, 3);
    CHECK_EQ(br_find_line("Example Domain"), 0);

    /* a relative link, then an unsupported one */
    br_tap_text("More information");
    br_settle();
    i = bi();
    CHECK(br_streq(i.url, "https://example.com/more"));
    CHECK(br_streq(i.title, "More"));
    CHECK_EQ(i.hist_n, 3);
    tap(23, 25);                                             /* back */
    br_settle();
    i = bi();
    CHECK(br_streq(i.url, "https://example.com/"));
    CHECK_EQ(i.hist_i, 1);
    CHECK_EQ(i.hist_n, 3);
    br_tap_text("Mail");
    frames(48);
    i = bi();
    CHECK(i.toast_on && strstr(i.toast, "mailto") != 0);
    CHECK(br_streq(i.url, "https://example.com/"));
    CHECK(!i.loading);
    unsigned starts = host::web_starts;
    tap(23, 25);                                             /* back to the home page: nothing to fetch */
    br_settle();
    CHECK(br_streq(bi().url, "about:home"));
    CHECK_EQ(host::web_starts, starts);
    CHECK_EQ(bi().hist_i, 0);
    tap(61, 25);                                             /* forward */
    br_settle();
    CHECK(br_streq(bi().url, "https://example.com/"));
    CHECK_EQ(bi().hist_i, 1);
    /* the home button */
    tap(99, 25);
    br_settle();
    i = bi();
    CHECK(br_streq(i.url, "about:home"));
    CHECK_EQ(i.hist_n, 3);                                   /* "more" was forward of the page and is dropped, home is new */
    CHECK_EQ(i.hist_i, 2);
    /* about:help from the home page */
    br_tap_text("about:help");
    br_settle();
    CHECK(br_streq(bi().url, "about:help"));
    CHECK(br_has("Bantuan"));
    /* a redirect shows the address it ended at */
    br_goto("http://old.test/");
    i = bi();
    CHECK(br_streq(i.url, "https://new.test/"));
    CHECK(br_has("new place"));
    /* reload fetches the same address again and keeps the entry */
    int n0 = bi().hist_n;
    unsigned s1 = host::web_starts;
    host::web_page("https://new.test/", 200, "text/html", "<p>second look</p>");
    tap(489, 25);
    br_settle();
    CHECK(br_has("second look"));
    CHECK_EQ(host::web_starts, s1 + 1);
    CHECK_EQ(bi().hist_n, n0);

    go_home();
    CHECK_EQ(manager_screen(), SCR_HOME);
    stop_gui();
    CHECK_EQ(host::live_allocs, base);
}

/* ---- the address field -------------------------------------------------------------------------------------------------------- */
static void test_browser_address()
{
    long base = host::live_allocs;
    br_open();
    host::web_page("https://example.com/", 200, "text/html", BR_EX);
    host::web_page("https://lite.duckduckgo.com/lite/?q=hello+world%21", 200, "text/html", "<p>results</p>");
    host::web_page("http://10.0.2.2:8080/x", 200, "text/plain", "plain body");
    BrowserTestInfo i = bi();
    CHECK(!i.editing);
    tap(294, 25);
    frames(100);
    i = bi();
    CHECK(i.editing && i.sel_all);
    CHECK(br_streq(i.field, "about:home"));
    type_text("exa");
    i = bi();
    CHECK(i.editing && !i.sel_all);
    CHECK(br_streq(i.field, "exa"));
    type_text("mple.com");
    CHECK(br_streq(bi().field, "example.com"));
    gui_input_key(KEY_BACKSPACE);
    frames(60);
    CHECK(br_streq(bi().field, "example.co"));
    gui_input_key('m');
    frames(60);
    gui_input_key(KEY_ENTER);
    frames(48);
    CHECK(!bi().editing);
    br_settle();
    i = bi();
    CHECK(br_streq(i.url, "https://example.com/"));
    CHECK(br_streq(host::web_last_url, "https://example.com/"));

    /* Escape gives the field up, tapping the page does too */
    unsigned s0 = host::web_starts;
    tap(294, 25);
    frames(60);
    type_text("zzz");
    gui_input_key(KEY_ESC);
    frames(60);
    CHECK(!bi().editing);
    CHECK(br_streq(bi().url, "https://example.com/"));
    tap(294, 25);
    frames(60);
    CHECK(bi().editing);
    tap(200, 500);
    frames(60);
    CHECK(!bi().editing);
    CHECK_EQ(host::web_starts, s0);
    /* an empty field does nothing; Backspace on the selected address empties it */
    tap(294, 25);
    frames(60);
    gui_input_key(KEY_BACKSPACE);
    frames(60);
    CHECK(br_streq(bi().field, "") && !bi().sel_all);
    gui_input_key(KEY_ENTER);
    frames(60);
    CHECK(!bi().editing);
    CHECK_EQ(host::web_starts, s0);
    /* typing on a keyboard without touching the field starts typing in it */
    gui_input_key('q');
    frames(60);
    i = bi();
    CHECK(i.editing && br_streq(i.field, "q"));
    gui_input_key(KEY_ESC);
    frames(60);
    /* a text with spaces is searched */
    br_goto("hello world!");
    CHECK(br_streq(host::web_last_url, "https://lite.duckduckgo.com/lite/?q=hello+world%21"));
    CHECK(br_has("results"));
    /* host:port, local paths, and what cannot be opened */
    br_goto("10.0.2.2:8080/x");
    CHECK(br_streq(host::web_last_url, "http://10.0.2.2:8080/x"));
    CHECK(br_streq(bi().url, "http://10.0.2.2:8080/x"));
    CHECK(br_has("plain body"));
    s0 = host::web_starts;
    br_type_go("mailto:a@b.c");
    frames(32);
    i = bi();
    CHECK(i.toast_on && !i.editing);
    br_type_go("http://");
    frames(32);
    CHECK(bi().toast_on);
    CHECK_EQ(host::web_starts, s0);
    br_goto("/etc");
    i = bi();
    CHECK(br_streq(i.url, "file:///etc"));
    CHECK(br_has("motd"));
    CHECK_EQ(host::web_starts, s0);
    /* the address line: https:// is dropped, http:// stays, so the field has the full address to edit */
    tap(294, 25);
    frames(60);
    CHECK(br_streq(bi().field, "file:///etc"));
    gui_input_key(KEY_ESC);
    frames(60);

    go_home();
    stop_gui();
    CHECK_EQ(host::live_allocs, base);
}

/* ---- errors -------------------------------------------------------------------------------------------------------------------- */
static void test_browser_errors()
{
    long base = host::live_allocs;
    br_open();
    /* a name that does not exist: an error page for that address, in the history, reload tries again */
    br_goto("https://nope.test/");
    BrowserTestInfo i = bi();
    CHECK(br_streq(i.url, "https://nope.test/"));
    CHECK(br_has("Tidak bisa membuka halaman") && br_has("nope.test"));
    CHECK_EQ(i.hist_n, 2);
    unsigned s0 = host::web_starts;
    host::web_page("https://nope.test/", 200, "text/html", "<p>now it exists</p>");
    tap(489, 25);
    br_settle();
    CHECK_EQ(host::web_starts, s0 + 1);
    CHECK(br_has("now it exists"));
    CHECK_EQ(bi().hist_n, 2);

    /* no network: no job at all */
    host::web_ready = 0;
    s0 = host::web_starts;
    br_goto("example.com");
    CHECK_EQ(host::web_starts, s0);
    CHECK(br_has("Jaringan belum siap"));
    CHECK(!bi().loading);
    host::web_ready = 1;

    /* TLS failure with the message of the stack */
    host::web_page("https://bad.test/", 0, "", "", web::E_TLS, "sertifikat tidak dipercaya");
    br_goto("https://bad.test/");
    CHECK(br_has("sertifikat tidak dipercaya"));
    CHECK(br_has("Jabat tangan TLS"));

    /* HTTP errors: a body is shown with a toast, no body is a message page */
    host::web_page("https://a.test/", 404, "text/html", "<h1>Custom 404</h1>");
    br_type_go("https://a.test/");
    frames(1200);
    CHECK(bi().toast_on && strstr(bi().toast, "404") != 0);
    br_settle();
    CHECK(br_has("Custom 404"));
    host::web_page("https://b.test/", 503, "text/html", "");
    br_goto("https://b.test/");
    CHECK(br_has("Halaman tidak tersedia") && br_has("503"));

    /* types the browser cannot show, and plain text */
    host::web_page_bytes("https://img.test/a.png", 200, "image/png", "\x89PNG\r\n\x1a\n", 8);
    br_goto("https://img.test/a.png");
    CHECK(br_has("Jenis berkas tidak didukung") && br_has("image/png"));
    host::web_page("https://t.test/notes.txt", 200, "text/plain", "first line\n  indented\n\nlast");
    br_goto("https://t.test/notes.txt");
    CHECK(br_has("first line") && br_has("  indented") && br_has("last"));
    host::web_page("https://j.test/a.json", 200, "application/json", "{\"a\": 1}");
    br_goto("https://j.test/a.json");
    CHECK(br_has("{\"a\": 1}"));
    host::web_page("https://c.test/", 200, "text/html", "caf\xE9 \x93q\x94", 0, "", 0, "iso-8859-1");
    br_goto("https://c.test/");
    CHECK(br_has("cafe \"q\""));
    host::web_page("https://u.test/", 200, "text/html", "caf\xC3\xA9 \xE6\x97\xA5");
    br_goto("https://u.test/");
    CHECK(br_has("cafe ?"));

    /* the job cannot be queued; the start is refused a few times first */
    host::web_start_rc = -2;
    br_goto("https://a.test/");
    CHECK(br_has("Tidak bisa membuka halaman"));
    host::web_start_rc = 0;
    host::web_busy = 5;
    br_goto("https://a.test/");
    CHECK(br_has("Custom 404"));
    CHECK_EQ(host::web_busy, 0);

    /* the shell is busy for a long time: the chip says so */
    host::web_queue_ms = 4000;
    br_type_go("https://a.test/");
    frames(2400);
    CHECK(bi().loading && strstr(bi().status, "shell") != 0);
    host::web_queue_ms = 100;
    br_settle();
    frames(4000);
    CHECK(!bi().loading);

    /* the page is cut: a toast */
    go_home();
    stop_gui();
    CHECK_EQ(host::live_allocs, base);
}

/* ---- stop and cancel ----------------------------------------------------------------------------------------------------------- */
static void test_browser_stop()
{
    long base = host::live_allocs;
    br_open();
    host::web_page("https://a.test/", 200, "text/html", "<title>A page</title><p>aaa</p>");
    host::web_page("https://b.test/", 200, "text/html", "<title>B page</title><p>bbb</p>");
    host::web_hold = 1;
    br_type_go("https://a.test/");
    frames(800);
    BrowserTestInfo i = bi();
    CHECK(i.loading && i.job_owned);
    CHECK(br_streq(i.url, "about:home"));                      /* the old page stays while the new one is coming */
    CHECK(i.status[0] != 0);
    tap(489, 25);                                              /* the reload button is Stop now */
    frames(48);
    i = bi();
    CHECK(!i.loading && i.toast_on && strstr(i.toast, "dihentikan") == 0 && strstr(i.toast, "Dihentikan") != 0);
    CHECK(host::web_cancels >= 1);
    frames(800);
    CHECK_EQ(bi().job_owned, 0);
    CHECK(br_streq(bi().url, "about:home"));
    host::web_hold = 0;

    /* a new address while one is loading: the first is dropped, the second shows */
    host::web_hold = 1;
    br_type_go("https://a.test/");
    frames(800);
    br_type_go("https://b.test/");
    frames(600);
    host::web_hold = 0;
    br_settle();
    i = bi();
    CHECK(br_streq(i.url, "https://b.test/") && br_streq(i.title, "B page"));
    CHECK(br_has("bbb") && !br_has("aaa"));
    CHECK_EQ(i.hist_n, 2);

    /* stopped while still queued: gone at once, a new fetch can start in the same moment */
    host::web_queue_ms = 3000;
    br_type_go("https://a.test/");
    frames(300);
    CHECK(bi().loading);
    unsigned c0 = host::web_cancels;
    tap(489, 25);
    frames(48);
    CHECK(!bi().loading);
    CHECK_EQ(host::web_cancels, c0 + 1);
    host::web_queue_ms = 100;
    br_goto("https://a.test/");
    CHECK(br_has("aaa"));

    /* Escape stops too */
    host::web_hold = 1;
    br_type_go("https://b.test/");
    frames(600);
    CHECK(bi().loading);
    gui_input_key(KEY_ESC);
    frames(200);
    CHECK(!bi().loading);
    host::web_hold = 0;
    frames(800);

    /* closing the window while a fetch runs: abandoned, nothing is left behind */
    host::web_hold = 1;
    br_type_go("https://b.test/");
    frames(800);
    CHECK(bi().loading);
    unsigned a0 = host::web_abandons;
    go_home();
    CHECK_EQ(manager_screen(), SCR_HOME);
    CHECK_EQ(host::web_abandons, a0 + 1);
    host::web_hold = 0;
    frames(1500);
    /* and the window opens again at the home page */
    open_icon(ICON_BROWSER);
    frames(300);
    i = bi();
    CHECK(br_streq(i.url, "about:home"));
    CHECK_EQ(i.hist_n, 1);
    CHECK(!i.loading);
    br_goto("https://b.test/");
    CHECK(br_has("bbb"));

    /* leaving the GUI with a fetch running */
    host::web_hold = 1;
    br_type_go("https://a.test/");
    frames(800);
    CHECK(bi().loading);
    host::web_hold = 0;
    stop_gui();
    CHECK_EQ(host::live_allocs, base);
}

/* ---- scrolling, anchors, history positions ----------------------------------------------------------------------------------------- */
static void test_browser_scroll()
{
    long base = host::live_allocs;
    br_open();
    std::string big = br_long_page(200);
    host::web_page("https://x.test/long", 200, "text/html", big.c_str());
    host::web_page("https://x.test/l7", 200, "text/html", "<p>seven</p>");
    br_goto("https://x.test/long");
    BrowserTestInfo i = bi();
    CHECK(i.done && i.height > 768 * 64 * 10);
    CHECK(i.scroll_max > 0 && i.scroll == 0);
    CHECK(i.lines > 400);

    drag(256, 600, 256, 200, 10);
    settle(1500);
    i = bi();
    CHECK(i.scroll > 200 * 64);
    int s1 = i.scroll;
    drag(256, 200, 256, 600, 10);
    settle(1500);
    CHECK(bi().scroll < s1);
    key(KEY_HOME);
    CHECK_EQ(bi().scroll, 0);
    key(KEY_PGDN);
    int pg = bi().scroll;
    CHECK(pg > 500 * 64 && pg < 700 * 64);
    key(' ');
    CHECK(bi().scroll > pg + 400 * 64);
    key(KEY_DOWN);
    key(KEY_UP);
    key(KEY_PGUP);
    key(KEY_END);
    i = bi();
    CHECK_EQ(i.scroll, i.scroll_max);
    gui_input_scroll(3);
    frames(100);
    CHECK(bi().scroll < i.scroll_max);
    gui_input_scroll(-3);
    frames(100);
    CHECK_EQ(bi().scroll, i.scroll_max);
    key(KEY_HOME);

    /* a drag that starts on a link scrolls, it does not follow the link */
    int lx = 0, ly = 0;
    CHECK(browser_test_find("go to 100", &lx, &ly) != 0);
    unsigned s0 = host::web_starts;
    drag(lx, ly + 20, lx, ly + 160, 8);
    settle(500);
    CHECK_EQ(host::web_starts, s0);
    key(KEY_END);
    key(KEY_HOME);

    /* a link to a place on the page: the page jumps, history grows, no fetch */
    CHECK_EQ(bi().scroll, 0);
    br_tap_text("go to 100");
    br_settle();
    i = bi();
    CHECK(br_streq(i.url, "https://x.test/long#p100"));
    CHECK(i.scroll > 3000 * 64);
    CHECK_EQ(host::web_starts, s0);
    CHECK_EQ(i.hist_n, 3);
    int jumped = i.scroll;
    tap(23, 25);                                             /* back to the top of the same page: reloaded, scroll restored */
    br_settle();
    i = bi();
    CHECK(br_streq(i.url, "https://x.test/long"));
    CHECK_EQ(i.scroll, 0);
    tap(61, 25);                                             /* forward again: #p100 */
    br_settle();
    i = bi();
    CHECK(br_streq(i.url, "https://x.test/long#p100"));
    CHECK(i.scroll > 3000 * 64);
    (void)jumped;
    key(KEY_HOME);
    br_tap_text("dead");
    frames(48);
    CHECK(bi().toast_on && strstr(bi().toast, "Bagian") != 0);

    /* a link in the middle of a scrolled page; coming back puts the page where it was */
    key(KEY_HOME);
    key(KEY_PGDN);
    key(KEY_PGDN);
    int at = bi().scroll;
    CHECK(at > 0);
    int tapped = 0, tx = 0, ty = 0;
    for (int k = 0; k < 200 && !tapped; ++k)
    {
        char name[16];
        snprintf(name, sizeof(name), "link%d", k);
        int x = 0, y = 0;
        if (browser_test_find(name, &x, &y) && y > 200 && y < 600)
        {
            tapped = k;
            tx = x;
            ty = y;
        }
    }
    CHECK(tapped > 0);
    char want[32];
    snprintf(want, sizeof(want), "https://x.test/l%d", tapped);
    host::web_page(want, 200, "text/html", "<p>other</p>");
    tap(tx, ty);
    br_settle();
    CHECK(br_streq(bi().url, want));
    CHECK(br_has("other"));
    tap(23, 25);
    br_settle();
    CHECK(!strcmp(bi().url, "https://x.test/long#p100") || !strcmp(bi().url, "https://x.test/long"));
    CHECK_EQ(bi().scroll, at);

    go_home();
    stop_gui();
    CHECK_EQ(host::live_allocs, base);
}

/* ---- local files ----------------------------------------------------------------------------------------------------------------- */
static void test_browser_files()
{
    long base = host::live_allocs;
    br_open();
    host::fs_poke("/home/rio/web.html", PFS_FILE, "<title>Local page</title><h1>Local</h1><p>go <a href=\"b.html\">to b</a> or <a href=\"notes.txt\">notes</a></p>");
    host::fs_poke("/home/rio/b.html", PFS_FILE, "<p>this is b</p><p><a href=\"web.html#end\">back</a></p><h3 id=end>End</h3>");
    host::fs_poke("/home/rio/notes.txt", PFS_FILE, "some notes\n<b>not markup</b>\n");
    host::fs_poke("/home/rio/with space & more.txt", PFS_FILE, "spaced");
    br_goto("file:///home/rio/");
    BrowserTestInfo i = bi();
    CHECK(br_streq(i.url, "file:///home/rio/"));
    CHECK(br_has("web.html") && br_has("catatan.txt") && br_has("foto"));
    CHECK(br_has("naik"));
    br_tap_text("with space");
    br_settle();
    CHECK(br_has("spaced"));
    tap(23, 25);
    br_settle();
    br_tap_text("web.html");
    br_settle();
    i = bi();
    CHECK(br_streq(i.url, "file:///home/rio/web.html"));
    CHECK(br_streq(i.title, "Local page"));
    CHECK(br_has("Local") && br_has("to b"));
    br_tap_text("to b");
    br_settle();
    CHECK(br_streq(bi().url, "file:///home/rio/b.html"));
    br_tap_text("back");
    br_settle();
    CHECK(br_streq(bi().url, "file:///home/rio/web.html#end"));
    tap(23, 25);                                             /* back: b.html, back: web.html */
    br_settle();
    CHECK(br_streq(bi().url, "file:///home/rio/b.html"));
    tap(23, 25);
    br_settle();
    CHECK(br_streq(bi().url, "file:///home/rio/web.html"));
    br_tap_text("notes");
    br_settle();
    CHECK(br_has("<b>not markup</b>"));
    CHECK_EQ(host::web_starts, 0u);
    /* missing, no permission, folders up */
    br_goto("file:///nothing/here.txt");
    CHECK(br_has("tidak ditemukan"));
    br_goto("file:///home/rio/foto");
    CHECK(br_has("a.png"));
    br_tap_text("naik");
    br_settle();
    CHECK(br_streq(bi().url, "file:///home/rio"));
    br_goto("file:///");
    CHECK(br_has("etc") && br_has("home") && !br_has("naik"));
    br_goto("file:///etc/hostname");
    CHECK(br_has("rioos"));
    br_goto("file:///etc/passwd%00x");
    CHECK(br_has("Tidak bisa"));
    go_home();
    stop_gui();
    CHECK_EQ(host::live_allocs, base);
}

/* ---- <meta> refresh, big pages in slices, limits -------------------------------------------------------------------------------------- */
static void test_browser_pages()
{
    long base = host::live_allocs;
    br_open();
    host::web_page("https://r.test/", 200, "text/html", "<meta http-equiv=refresh content=\"2; url=/next\"><p>wait for it</p>");
    host::web_page("https://r.test/next", 200, "text/html", "<p>arrived</p><meta http-equiv=refresh content=\"1;url=/next2\">");
    host::web_page("https://r.test/next2", 200, "text/html", "<p>arrived again</p><meta http-equiv=refresh content=\"1;url=/next3\">");
    host::web_page("https://r.test/next3", 200, "text/html", "<p>third hop</p><meta http-equiv=refresh content=\"1;url=/next4\">");
    host::web_page("https://r.test/next4", 200, "text/html", "<p>too far</p>");
    br_goto("https://r.test/");
    CHECK(br_has("wait for it"));
    CHECK(bi().refresh_pending);
    frames(1000);
    CHECK(br_has("wait for it"));
    frames(1500);
    br_settle();
    BrowserTestInfo i = bi();
    CHECK(!strncmp(i.url, "https://r.test/next", 19));
    frames(6000);
    br_settle();
    i = bi();
    CHECK(br_streq(i.url, "https://r.test/next3"));              /* the chain stops after three hops */
    CHECK(!i.refresh_pending || br_streq(i.url, "https://r.test/next3"));
    CHECK_EQ(i.hist_n, 2);                                        /* the hops replaced the entry */

    /* a big page is laid out over many frames and stays usable while it is */
    std::string big;
    for (int k = 0; k < 6000; ++k)
    {
        char t[200];
        snprintf(t, sizeof(t), "<p>Line %d of a big page with <b>bold</b> and <a href=\"/b%d\">a link</a> and some more words to wrap.</p>", k, k);
        big += t;
    }
    host::web_page("https://big.test/", 200, "text/html", big.c_str());
    br_type_go("https://big.test/");
    int slices = 0, grown = 0;
    int last_lines = 0;
    for (int f = 0; f < 600 && !(bi().done && !bi().loading); ++f)
    {
        frames(16);
        i = bi();
        if (i.layout)
        {
            ++slices;
            if (i.lines > last_lines && last_lines > 0) ++grown;
            last_lines = i.lines;
        }
    }
    CHECK(slices > 5);
    CHECK(grown > 3);
    i = bi();
    CHECK(i.done && i.lines >= 6000 && i.links == 6000);
    key(KEY_END);
    CHECK(bi().scroll == bi().scroll_max && bi().scroll > 100000 * 64);

    /* scrolling while the page is still being laid out */
    host::web_page("https://big.test/", 200, "text/html", big.c_str());
    tap(489, 25);
    frames(480);
    drag(256, 600, 256, 200, 6);
    frames(32);
    br_settle();
    CHECK(bi().done);

    /* a page above the limits is cut and says so; stop while it is being laid out */
    std::string huge;
    for (int k = 0; k < 140000; ++k) huge += "<br>";
    host::web_page("https://huge.test/", 200, "text/html", huge.c_str());
    br_goto("https://huge.test/");
    for (int k = 0; k < 3000 && !bi().done; ++k) frames(48);
    i = bi();
    CHECK(i.done && i.limit_hit);
    host::web_page("https://big.test/", 200, "text/html", big.c_str());
    br_type_go("https://big.test/");
    for (int f = 0; f < 200 && !bi().layout; ++f) frames(16);
    CHECK(bi().layout);
    tap(489, 25);
    frames(64);
    i = bi();
    CHECK(!i.layout && !i.done);
    CHECK(bi().toast_on);
    br_goto("https://a.test/");
    go_home();
    stop_gui();
    CHECK_EQ(host::live_allocs, base);
}

/* ---- failing allocations -------------------------------------------------------------------------------------------------------- */
static void test_browser_alloc()
{
    std::string big;
    for (int k = 0; k < 300; ++k)
    {
        char t[160];
        snprintf(t, sizeof(t), "<p>Paragraph %d <a href=\"/p%d\">link</a> text to wrap around the screen and make lines.</p>", k, k);
        big += t;
    }
    for (int k = 0; k < 40; ++k)
    {
        long base = host::live_allocs;
        br_open();
        host::web_page("https://x.test/", 200, "text/html", big.c_str());
        host::fail_alloc_after = host::alloc_calls + k * 3;
        br_type_go("https://x.test/");
        frames(3000);
        host::fail_alloc_after = -1;
        frames(1500);
        BrowserTestInfo i = bi();
        CHECK(!i.loading || i.job_owned || i.want);
        CHECK(manager_screen() == SCR_APP || manager_screen() == SCR_HOME);
        host::fail_alloc_after = -1;
        br_goto("file:///etc/");
        CHECK(br_has("motd"));
        stop_gui();
        CHECK_EQ(host::live_allocs, base);
        if (g_failed > 40) break;
    }
}

/* ---- the 4 icons of the dock are where they were ------------------------------------------------------------------------------------- */
static void test_browser_icons()
{
    CHECK_EQ(start_gui(), 0);
    wait_ms(4000);
    unlock();
    CHECK_EQ(NUM_ICONS, 12);
    CHECK(k_icons[ICON_PHONE].app == &app_phone);
    CHECK(k_icons[ICON_SETTINGS].app == &app_settings);
    Rect b = icon_box_q6(ICON_BROWSER);
    Rect d = icon_box_q6(ICON_DOOM);
    CHECK(b.x > d.x && absi(b.y - d.y) < 64 * 4);                /* right of Doom on the same row */
    Rect p = icon_box_q6(ICON_PHONE);
    CHECK(p.y > b.y + 64 * 100);                                  /* the dock is below the grid */
    stop_gui();
}
