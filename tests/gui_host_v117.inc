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
 * Host tests of v1.17.0 (included by gui_host_test.cpp after its helpers): the settings file (format, clamping, damaged files,
 * fuzzing, debounce, write failures, restart), dark mode / brightness / wallpapers / time zones, the sound synthesiser against the
 * fake sound card, the alarm / timer service with the ring screen (minute detection, snooze, timeout, jumps of the clock, input
 * capture, no sound device), the Phone ring-back tone and the Settings pages that drive all of it.
 */

/* ---- helpers --------------------------------------------------------------------------------------------------------- */
static uint32_t fb_at(int vx, int vy)                          /* the frame buffer pixel of viewport (vx, vy), 0xRRGGBB */
{
    uint32_t* px;
    int w, h, st;
    if (!plat_fb(&px, &w, &h, &st)) return 0;
    return px[(long long)vy * st + vx + 256] & 0xFFFFFFu;
}

static uint32_t light_expect(uint32_t p)                       /* CSS invert(1) hue-rotate(180deg) as the compositor does it */
{
    int r = 255 - (int)((p >> 16) & 255), g = 255 - (int)((p >> 8) & 255), b = 255 - (int)(p & 255);
    int nr = (-147 * r + 366 * g + 37 * b) >> 8;
    int ng = (109 * r + 110 * g + 37 * b) >> 8;
    int nb = (109 * r + 366 * g - 219 * b) >> 8;
    return ((uint32_t)clampi(nr, 0, 255) << 16) | ((uint32_t)clampi(ng, 0, 255) << 8) | (uint32_t)clampi(nb, 0, 255);
}

static uint32_t dim_expect(uint32_t p, int level)
{
    uint32_t d = (uint32_t)(64 + (192 * level + 50) / 100);
    return ((((p >> 16) & 255) * d >> 8) << 16) | ((((p >> 8) & 255) * d >> 8) << 8) | (((p & 255) * d >> 8));
}

static int file_has(const char* s) { return host::prefs_len >= 0 && strstr(host::prefs_data, s) != 0; }

static void set_clock(int h, int m, int s)
{
    host::time_now.hour = h;
    host::time_now.minute = m;
    host::time_now.second = s;
}

static int css_x(int css) { return css * 512 / 720; }          /* css 720 x 1080 -> viewport 512 x 768 */
static int css_y(int css) { return css * 768 / 1080; }

static int slider_x(int pct) { return 15 + 477 * pct / 100; }  /* Settings sliders: track from x 15 to 492, 70 px wide thumb ignored */

/* the stretch of the audio captured since the last audio_reset(): peak, and sign changes in [from, to) */
static int cap_peak(int from, int to)
{
    int pk = 0;
    if (to > host::audio_capture_n) to = host::audio_capture_n;
    for (int i = from; i < to; ++i) pk = absi(host::audio_capture[i]) > pk ? absi(host::audio_capture[i]) : pk;
    return pk;
}

static void open_settings_page(int row_y)                       /* Settings, then the page whose row is at viewport y */
{
    open_icon(ICON_SETTINGS);
    for (int guard = 0; guard < 4 && settings_test_page() >= 0; ++guard)      /* Settings keeps its page while closed */
    {
        tap(17, 20);
        settle(700);
    }
    tap(256, row_y);
    settle(700);
}

static void settings_back()
{
    tap(17, 20);
    settle(700);
}

/* ---- the settings file: format ------------------------------------------------------------------------------------------ */
static int prefs_equal(const Prefs& a, const Prefs& b)
{
    if (a.dark != b.dark || a.brightness != b.brightness || a.vol_media != b.vol_media || a.vol_alarm != b.vol_alarm ||
        a.vol_ring != b.vol_ring || a.wifi != b.wifi || a.data != b.data || a.hotspot != b.hotspot || a.bt != b.bt ||
        a.vib != b.vib || a.saver != b.saver || a.osk != b.osk || a.wallpaper != b.wallpaper || a.tz_mode != b.tz_mode ||
        a.nalarm != b.nalarm)
        return 0;
    if (a.tz_mode == TZ_FIXED && a.tz_minutes != b.tz_minutes) return 0;
    for (int i = 0; i < a.nalarm; ++i)
        if (a.alarm[i].h != b.alarm[i].h || a.alarm[i].m != b.alarm[i].m || a.alarm[i].on != b.alarm[i].on ||
            strcmp(a.alarm[i].label, b.alarm[i].label) != 0)
            return 0;
    return 1;
}

static int prefs_sane(const Prefs& p)
{
    if (p.dark < 0 || p.dark > 1 || p.brightness < 0 || p.brightness > 100) return 0;
    if (p.vol_media < 0 || p.vol_media > 100 || p.vol_alarm < 0 || p.vol_alarm > 100 || p.vol_ring < 0 || p.vol_ring > 100) return 0;
    if (p.wallpaper < 0 || p.wallpaper >= WALL_COUNT) return 0;
    if (p.tz_mode != TZ_AUTO && p.tz_mode != TZ_FIXED) return 0;
    if (p.tz_minutes < -840 || p.tz_minutes > 840) return 0;
    if (p.nalarm < 0 || p.nalarm > PREF_MAX_ALARMS) return 0;
    for (int i = 0; i < p.nalarm; ++i)
    {
        const AlarmRec& a = p.alarm[i];
        if (a.h < 0 || a.h > 23 || a.m < 0 || a.m > 59 || a.on < 0 || a.on > 1) return 0;
        int n = 0;
        while (a.label[n] && n < (int)sizeof(a.label)) ++n;
        if (n > PREF_LBL_MAX) return 0;
        for (int k = 0; k < n; ++k)
            if ((unsigned char)a.label[k] < 32 || (unsigned char)a.label[k] >= 127) return 0;
    }
    return 1;
}

static void test_prefs_format()
{
    Prefs d;
    prefs_defaults(&d);
    CHECK_EQ(d.dark, 1);
    CHECK_EQ(d.brightness, 100);
    CHECK_EQ(d.vol_media, 70);
    CHECK_EQ(d.vol_alarm, 80);
    CHECK_EQ(d.vol_ring, 50);
    CHECK_EQ(d.wifi, 1);
    CHECK_EQ(d.vib, 1);
    CHECK_EQ(d.osk, 1);
    CHECK_EQ(d.wallpaper, 0);
    CHECK_EQ(d.tz_mode, TZ_AUTO);
    CHECK_EQ(d.nalarm, 3);
    CHECK(d.alarm[0].h == 7 && d.alarm[0].m == 0 && d.alarm[0].on == 1 && strcmp(d.alarm[0].label, "Bangun pagi") == 0);
    CHECK(d.alarm[1].h == 12 && d.alarm[1].m == 30 && d.alarm[1].on == 0);
    CHECK(d.alarm[2].h == 21 && d.alarm[2].m == 0 && d.alarm[2].on == 1);
    CHECK(prefs_sane(d));

    /* every field survives serialize -> parse, and the text is stable */
    Prefs p = d;
    p.dark = 0; p.brightness = 37; p.vol_media = 11; p.vol_alarm = 22; p.vol_ring = 33;
    p.wifi = 0; p.data = 1; p.hotspot = 1; p.bt = 1; p.vib = 0; p.saver = 1; p.osk = 0;
    p.wallpaper = 5; p.tz_mode = TZ_FIXED; p.tz_minutes = -210;
    p.nalarm = 4;
    p.alarm[3].h = 23; p.alarm[3].m = 59; p.alarm[3].on = 1;
    strcpy(p.alarm[3].label, "Rapat tim: lantai 3 (a=b)");
    char text[3072], text2[3072];
    int n = prefs_serialize(p, text, sizeof(text));
    CHECK(n > 100 && n < 1000);
    CHECK_EQ((int)strlen(text), n);
    CHECK(strstr(text, "dark=0\n") && strstr(text, "brightness=37\n") && strstr(text, "wallpaper=5\n"));
    CHECK(strstr(text, "tz=-210\n") && strstr(text, "alarms=4\n"));
    CHECK(strstr(text, "alarm=23:59 1 Rapat tim: lantai 3 (a=b)\n"));
    Prefs q;
    prefs_defaults(&q);
    prefs_parse(text, &q);
    CHECK(prefs_equal(p, q));
    int n2 = prefs_serialize(q, text2, sizeof(text2));
    CHECK(n2 == n && strcmp(text, text2) == 0);
    p.tz_mode = TZ_AUTO;
    prefs_serialize(p, text, sizeof(text));
    CHECK(strstr(text, "tz=auto\n") != 0);
    prefs_defaults(&q);
    q.tz_mode = TZ_FIXED;
    prefs_parse(text, &q);
    CHECK_EQ(q.tz_mode, TZ_AUTO);

    /* a cap that is too small: truncated, still a C string */
    for (int cap = 1; cap < 80; cap += 7)
    {
        char small[80];
        memset(small, 'Z', sizeof(small));
        int r = prefs_serialize(d, small, cap);
        CHECK(r <= cap - 1 && small[r] == 0);
    }

    /* clamping and tolerance */
    prefs_defaults(&q);
    prefs_parse("brightness=500\nvolume_media=-20\nvolume_alarm=abc\nvolume_ring= 7\nwallpaper=99\ntz=99999\ndark=7\nwifi=0\n", &q);
    CHECK_EQ(q.brightness, 100);
    CHECK_EQ(q.vol_media, 0);
    CHECK_EQ(q.vol_alarm, 80);                    /* not a number: unchanged */
    CHECK_EQ(q.vol_ring, 50);                     /* a leading space is not a number */
    CHECK_EQ(q.wallpaper, WALL_COUNT - 1);
    CHECK(q.tz_mode == TZ_FIXED && q.tz_minutes == 840);
    CHECK_EQ(q.dark, 1);
    CHECK_EQ(q.wifi, 0);
    prefs_defaults(&q);
    prefs_parse("brightness=-5\nwallpaper=-3\ntz=-99999\n", &q);
    CHECK_EQ(q.brightness, 0);
    CHECK_EQ(q.wallpaper, 0);
    CHECK_EQ(q.tz_minutes, -840);
    prefs_defaults(&q);
    prefs_parse("tz=garbage\n", &q);
    CHECK_EQ(q.tz_mode, TZ_AUTO);
    prefs_defaults(&q);
    prefs_parse("# comment\n\n   \nunknown_key=5\n=5\nnoequals\nbrightness=40\r\nvolume_media=15 \t\r\nfuture_setting=yes\n", &q);
    CHECK_EQ(q.brightness, 40);
    CHECK_EQ(q.vol_media, 15);
    CHECK(prefs_sane(q));
    prefs_defaults(&q);
    prefs_parse("brightnessX=3\nbright=3\nbrightness2=3\n", &q);              /* keys must match exactly */
    CHECK_EQ(q.brightness, 100);
    prefs_defaults(&q);
    prefs_parse("", &q);
    CHECK(prefs_equal(d, q));
    prefs_parse("no newline at the end brightness=3", &q);
    CHECK(prefs_equal(d, q));
    prefs_parse("brightness=61", &q);                                         /* the last line needs no newline */
    CHECK_EQ(q.brightness, 61);

    /* alarms: the list of the file replaces the samples; bad lines are skipped; limits hold */
    prefs_defaults(&q);
    prefs_parse("alarm=06:00 1 ignored: no alarms= line before\n", &q);
    CHECK_EQ(q.nalarm, 3);
    prefs_defaults(&q);
    prefs_parse("alarms=0\n", &q);
    CHECK_EQ(q.nalarm, 0);                                                    /* the user removed them all */
    prefs_defaults(&q);
    prefs_parse("alarms=3\nalarm=05:30 1 Lari\nalarm=24:00 1 bad hour\nalarm=12:60 1 bad minute\nalarm=7:5 0 short\nalarm=08:00 2 bad flag\n"
                "alarm=08:00 1\nalarm=09:15 0 \nalarm=x\nalarm=10:10 1 caf\xc3\xa9 \x01tab\n",
                &q);
    CHECK_EQ(q.nalarm, 5);
    CHECK(q.alarm[0].h == 5 && q.alarm[0].m == 30 && q.alarm[0].on == 1 && strcmp(q.alarm[0].label, "Lari") == 0);
    CHECK(q.alarm[1].h == 7 && q.alarm[1].m == 5 && q.alarm[1].on == 0 && strcmp(q.alarm[1].label, "short") == 0);
    CHECK(q.alarm[2].h == 8 && q.alarm[2].m == 0 && q.alarm[2].on == 1 && q.alarm[2].label[0] == 0);
    CHECK(q.alarm[3].h == 9 && q.alarm[3].m == 15 && q.alarm[3].on == 0);
    CHECK(strcmp(q.alarm[4].label, "caf tab") == 0);                          /* non printable and non ASCII bytes are dropped */
    CHECK(prefs_sane(q));
    {
        char big[4096];
        int bn = 0;
        bn += snprintf(big + bn, sizeof(big) - (size_t)bn, "alarms=99\n");
        for (int i = 0; i < 60; ++i) bn += snprintf(big + bn, sizeof(big) - (size_t)bn, "alarm=%02d:%02d 1 n%d\n", i % 24, i % 60, i);
        prefs_defaults(&q);
        prefs_parse(big, &q);
        CHECK_EQ(q.nalarm, PREF_MAX_ALARMS);
        CHECK(prefs_sane(q));
        char longlabel[400];
        snprintf(longlabel, sizeof(longlabel), "alarms=1\nalarm=01:02 1 ");
        size_t ll = strlen(longlabel);
        for (int i = 0; i < 300; ++i) longlabel[ll++] = 'L';
        longlabel[ll] = 0;
        prefs_defaults(&q);
        prefs_parse(longlabel, &q);
        CHECK_EQ(q.nalarm, 1);
        CHECK(strlen(q.alarm[0].label) <= PREF_LBL_MAX);
        CHECK(prefs_sane(q));
        /* a 40 character label (the limit of the Clock text field) survives a round trip */
        prefs_defaults(&q);
        q.nalarm = 1;
        q.alarm[0].h = 1; q.alarm[0].m = 2; q.alarm[0].on = 1;
        for (int i = 0; i < PREF_LBL_MAX; ++i) q.alarm[0].label[i] = (char)('a' + i % 26);
        q.alarm[0].label[PREF_LBL_MAX] = 0;
        char t3[3072];
        prefs_serialize(q, t3, sizeof(t3));
        Prefs r;
        prefs_defaults(&r);
        prefs_parse(t3, &r);
        CHECK(prefs_equal(q, r));
    }
}

static void test_prefs_fuzz()
{
    Prefs d;
    prefs_defaults(&d);
    char text[3072];
    int n = prefs_serialize(d, text, sizeof(text));
    CHECK(n > 0);
    uint32_t keep = g_rng;
    g_rng = 0x5EED1234u;
    for (int it = 0; it < 6000; ++it)
    {
        char buf[600];
        int len = 0;
        int mode = it % 4;
        if (mode == 0)                                          /* pure noise */
        {
            len = rnd_range(0, 400);
            for (int i = 0; i < len; ++i) buf[i] = (char)rnd_range(1, 255);
        }
        else if (mode == 1)                                     /* printable noise with newlines and equals signs */
        {
            len = rnd_range(0, 500);
            const char alpha[] = "abcdefghijklmnopqrstuvwxyz_=0123456789:- \n\r#";
            for (int i = 0; i < len; ++i) buf[i] = alpha[rnd() % (sizeof(alpha) - 1)];
        }
        else                                                    /* a valid file with random damage */
        {
            len = n < 590 ? n : 590;
            memcpy(buf, text, (size_t)len);
            int dmg = rnd_range(1, mode == 2 ? 4 : 30);
            for (int k = 0; k < dmg; ++k)
            {
                int at = rnd_range(0, len - 1);
                int op = rnd() % 3;
                if (op == 0) buf[at] = (char)rnd_range(1, 255);
                else if (op == 1 && len < 590) { memmove(buf + at + 1, buf + at, (size_t)(len - at)); buf[at] = "=\n:9- "[rnd() % 6]; ++len; }
                else if (len > 1) { memmove(buf + at, buf + at + 1, (size_t)(len - at - 1)); --len; }
            }
        }
        buf[len] = 0;
        Prefs q;
        prefs_defaults(&q);
        prefs_parse(buf, &q);
        if (!prefs_sane(q))
        {
            CHECK(prefs_sane(q));
            break;
        }
        /* whatever came out can be written and read again unchanged */
        char t2[3072];
        prefs_serialize(q, t2, sizeof(t2));
        Prefs r;
        prefs_defaults(&r);
        prefs_parse(t2, &r);
        if (!prefs_equal(q, r))
        {
            CHECK(prefs_equal(q, r));
            break;
        }
    }
    g_rng = keep;
    CHECK(1);
}

static void test_tz_table()
{
    CHECK_EQ(TZ_COUNT, 17);
    CHECK_EQ(tz_zone_index(TZ_AUTO, 540), 0);
    CHECK_EQ(tz_zone_index(TZ_FIXED, 123), 0);                  /* unknown offset: shown as "Ikuti sistem" */
    int seen_jakarta = 0;
    for (int i = 1; i < TZ_COUNT; ++i)
    {
        int m = tz_zone_minutes(i);
        CHECK(m >= -840 && m <= 840);
        CHECK(tz_zone_name(i)[0] != 0);
        CHECK_EQ(tz_zone_index(TZ_FIXED, m), i);
        if (i > 1) CHECK(m > tz_zone_minutes(i - 1));           /* sorted from west to east */
        for (int j = 1; j < i; ++j) CHECK(strcmp(tz_zone_name(i), tz_zone_name(j)) != 0);
        if (m == 420) seen_jakarta = i;
    }
    CHECK(seen_jakarta > 0 && strstr(tz_zone_name(seen_jakarta), "Jakarta") != 0);
    CHECK_EQ(tz_zone_minutes(0), 0);
    CHECK_EQ(tz_zone_minutes(TZ_COUNT), 0);
    CHECK(strcmp(tz_zone_name(0), "Ikuti sistem") == 0);
}

/* ---- the settings file: with the GUI running ---------------------------------------------------------------------------- */
static void test_prefs_persistence()
{
    CHECK_EQ(start_gui(), 0);
    wait_ms(4000);
    CHECK(prefs_equal(g_prefs, [] { static Prefs d; prefs_defaults(&d); return d; }()));
    CHECK_EQ(comp_light(), 0);
    CHECK_EQ(comp_brightness(), 100);
    CHECK_EQ(host::prefs_len, -1);                              /* nothing is written until something changes */
    CHECK_EQ(host::prefs_write_calls, 0u);
    unlock();

    /* dark mode switch on the Layar page: applied at once, written a moment later */
    open_settings_page(212);
    tap(479, 125);
    CHECK_EQ(g_prefs.dark, 0);
    CHECK_EQ(comp_light(), 1);
    CHECK(prefs_dirty());
    CHECK_EQ(host::prefs_write_calls, 0u);
    frames(320);
    CHECK_EQ(host::prefs_write_calls, 0u);                      /* debounced */
    frames(700);
    CHECK_EQ(host::prefs_write_calls, 1u);
    CHECK(!prefs_dirty());
    CHECK(file_has("dark=0\n"));
    CHECK(file_has("alarms=3\n") && file_has("alarm=07:00 1 Bangun pagi\n"));

    /* a slider drag is one write, not one per step; the dimming follows the finger */
    drag(slider_x(100), 82, slider_x(25), 82, 12);
    CHECK(g_prefs.brightness >= 20 && g_prefs.brightness <= 30);
    CHECK_EQ(comp_brightness(), g_prefs.brightness);
    frames(1200);
    CHECK_EQ(host::prefs_write_calls, 2u);
    {
        char want[40];
        snprintf(want, sizeof(want), "brightness=%d\n", g_prefs.brightness);
        CHECK(file_has(want));
    }
    int bsaved = g_prefs.brightness;

    /* the same value again: nothing is rewritten */
    prefs_changed(host::now_ms);
    frames(1200);
    CHECK_EQ(host::prefs_write_calls, 2u);
    CHECK(!prefs_dirty());

    /* a restart reads it all back and applies it */
    gui_stop();
    CHECK_EQ(gui_start(), 0);
    CHECK_EQ(g_prefs.dark, 0);
    CHECK_EQ(g_prefs.brightness, bsaved);
    CHECK_EQ(comp_light(), 1);
    CHECK_EQ(comp_brightness(), bsaved);
    wait_ms(4000);

    /* stopping the GUI writes what is still pending */
    g_prefs.vol_media = 33;
    prefs_changed(host::now_ms);
    unsigned w0 = host::prefs_write_calls;
    gui_stop();
    CHECK_EQ(host::prefs_write_calls, w0 + 1);
    CHECK(file_has("volume_media=33\n"));
    CHECK_EQ(gui_start(), 0);
    CHECK_EQ(g_prefs.vol_media, 33);
    wait_ms(4000);

    /* the disk refuses: the settings keep working, a retry comes every five seconds, and it is written once the disk allows it */
    unsigned f0 = prefs_write_failures();
    host::prefs_fail = 1;
    g_prefs.vol_ring = 12;
    prefs_changed(host::now_ms);
    frames(900);
    CHECK_EQ(prefs_write_failures(), f0 + 1);
    CHECK(!file_has("volume_ring=12\n"));
    CHECK(prefs_dirty());
    frames(2000);
    CHECK_EQ(prefs_write_failures(), f0 + 1);                   /* not before five seconds */
    frames(4000);
    CHECK_EQ(prefs_write_failures(), f0 + 2);
    host::prefs_fail = 0;
    frames(6000);
    CHECK(file_has("volume_ring=12\n"));
    CHECK(!prefs_dirty());
    CHECK_EQ(g_frame_bad, 0);

    /* alarms are part of the file */
    g_prefs.alarm[1].on = 1;
    prefs_changed(host::now_ms);
    frames(1000);
    CHECK(file_has("alarm=12:30 1 Makan siang\n"));
    gui_stop();
    CHECK_EQ(gui_start(), 0);
    CHECK(g_prefs.alarm[1].on == 1 && g_prefs.nalarm == 3);
    wait_ms(4000);

    /* damaged files never stop the GUI */
    gui_stop();
    {
        const char junk[] = "\x01\x02garbage\xff\xfe\nbrightness=abc\ndark=\n=\n\n====\nwallpaper=2\nalarms=zzz\nalarm=\n";
        memcpy(host::prefs_data, junk, sizeof(junk));
        host::prefs_len = (int)sizeof(junk) - 1;
    }
    CHECK_EQ(gui_start(), 0);
    CHECK_EQ(g_prefs.wallpaper, 2);                             /* the one line that made sense */
    CHECK_EQ(g_prefs.brightness, 100);
    CHECK(prefs_sane(g_prefs));
    wait_ms(4000);
    gui_stop();
    memset(host::prefs_data, 'x', 3500);                        /* far bigger than any settings file: ignored, defaults */
    host::prefs_data[3500] = 0;
    host::prefs_len = 3500;
    CHECK_EQ(gui_start(), 0);
    CHECK_EQ(g_prefs.wallpaper, 0);
    CHECK_EQ(g_prefs.nalarm, 3);
    wait_ms(1000);
    gui_stop();
    host::prefs_len = -1;
    CHECK_EQ(gui_start(), 0);                                   /* no file at all */
    CHECK(prefs_equal(g_prefs, [] { static Prefs d; prefs_defaults(&d); return d; }()));
    wait_ms(1000);

    /* time zone: chosen, applied to the kernel, kept over a restart, and handed back when set to "follow the system" */
    g_prefs.tz_mode = TZ_FIXED;
    g_prefs.tz_minutes = 540;
    tz_apply();
    CHECK_EQ(host::tz_set, 540);
    CHECK_EQ(tz_system_minutes(), 420);                         /* what the machine had before */
    prefs_changed(host::now_ms);
    gui_stop();
    CHECK(file_has("tz=540\n"));
    host::tz_set = 420;                                         /* a new boot: the kernel starts with its own zone again */
    unsigned tc = host::tz_set_calls;
    CHECK_EQ(gui_start(), 0);
    CHECK_EQ(g_prefs.tz_mode, TZ_FIXED);
    CHECK_EQ(host::tz_set, 540);
    CHECK(host::tz_set_calls > tc);
    g_prefs.tz_mode = TZ_AUTO;
    tz_apply();
    CHECK_EQ(host::tz_set, 420);
    tz_apply();                                                 /* nothing more to hand back */
    unsigned tc2 = host::tz_set_calls;
    tz_apply();
    CHECK_EQ(host::tz_set_calls, tc2);
    prefs_changed(host::now_ms);
    stop_gui();
}

/* ---- dark mode / light application windows, dimming, wallpapers ------------------------------------------------------------ */
static void test_theme_and_dimming()
{
    CHECK_EQ(start_gui(), 0);
    wait_ms(4000);
    unlock();
    /* the pictures of the home screen do not depend on the theme */
    uint32_t home0[4], home1[4];
    const int hx[4] = {40, 250, 460, 256}, hy[4] = {120, 300, 560, 700};
    for (int i = 0; i < 4; ++i) home0[i] = fb_at(hx[i], hy[i]);
    comp_set_light(1);
    frames(200);
    CHECK_EQ(comp_light(), 1);
    for (int i = 0; i < 4; ++i) home1[i] = fb_at(hx[i], hy[i]);
    CHECK(memcmp(home0, home1, sizeof(home0)) == 0);
    CHECK_EQ(comp_light_window_up(), 0);
    comp_set_light(0);
    frames(100);

    /* an application window: every pixel is converted, exactly as CSS invert(1) hue-rotate(180deg) does it */
    open_icon(ICON_SETTINGS);
    const int px_[6] = {30, 256, 480, 100, 300, 400}, py_[6] = {400, 700, 600, 740, 420, 650};
    uint32_t dark[6];
    for (int i = 0; i < 6; ++i) dark[i] = fb_at(px_[i], py_[i]);
    unsigned lp1 = comp_light_pixels();
    comp_set_light(1);
    frames(300);
    CHECK_EQ(comp_light_window_up(), 1);                        /* the navigation pill turns dark over a light window */
    CHECK(comp_light_pixels() >= lp1 + 100000);
    for (int i = 0; i < 6; ++i) CHECK_EQ(fb_at(px_[i], py_[i]), light_expect(dark[i]));
    CHECK(light_expect(dark[1]) != dark[1]);
    uint32_t bg = fb_at(256, 700);
    CHECK((bg >> 16) > 180 && ((bg >> 8) & 255) > 180 && (bg & 255) > 180);          /* a light window is light */
    /* back to dark: the original pixels again */
    comp_set_light(0);
    frames(300);
    CHECK_EQ(comp_light_window_up(), 0);
    for (int i = 0; i < 6; ++i) CHECK_EQ(fb_at(px_[i], py_[i]), dark[i]);
    /* an app opened while light is converted from its first frame */
    comp_set_light(1);
    go_home();
    open_icon(ICON_CLOCK);
    CHECK_EQ(comp_light_window_up(), 1);
    uint32_t cbg = fb_at(256, 700);
    CHECK((cbg >> 16) > 180);
    go_home();
    CHECK_EQ(comp_light_window_up(), 0);

    /* every app opens and paints in the light theme without trouble */
    for (int icon = ICON_TERMINAL; icon <= ICON_SETTINGS; ++icon)
    {
        open_icon(icon);
        frames(400);
        gui_input_key('a');
        frames(200);
        go_home();
    }
    comp_set_light(0);

    /* brightness: software dimming of every pixel, at once and without repainting the scene */
    open_icon(ICON_SETTINGS);
    uint32_t full[6];
    for (int i = 0; i < 6; ++i) full[i] = fb_at(px_[i], py_[i]);
    unsigned pc0 = comp_present_count();
    const int levels[] = {50, 0, 25, 77, 100};
    for (unsigned li = 0; li < sizeof(levels) / sizeof(levels[0]); ++li)
    {
        comp_set_brightness(levels[li]);
        frames(64);
        CHECK_EQ(comp_brightness(), levels[li]);
        for (int i = 0; i < 6; ++i) CHECK_EQ(fb_at(px_[i], py_[i]), dim_expect(full[i], levels[li]));
    }
    CHECK(comp_present_count() > pc0);
    comp_set_brightness(-40);
    CHECK_EQ(comp_brightness(), 0);
    comp_set_brightness(900);
    CHECK_EQ(comp_brightness(), 100);
    comp_set_brightness(50);
    frames(64);
    /* dimming and the light theme together: dimming of the converted pixel */
    comp_set_light(1);
    frames(300);
    for (int i = 0; i < 6; ++i) CHECK_EQ(fb_at(px_[i], py_[i]), dim_expect(light_expect(full[i]), 50));
    /* new content is dimmed too (open and close an app, scroll) */
    go_home();
    open_icon(ICON_CLOCK);
    CHECK(fb_at(256, 700) != 0 && (fb_at(256, 700) >> 16) < 200);                 /* a light window, dimmed to 62 % */
    go_home();
    comp_set_light(0);
    comp_set_brightness(100);
    frames(300);
    for (int i = 0; i < 4; ++i) CHECK_EQ(fb_at(hx[i], hy[i]), home0[i]);
    stop_gui();
}

static uint32_t surface_hash(const Surface* s)
{
    uint32_t h = 2166136261u;
    for (int y = 0; y < s->h; y += 7)
        for (int x = 0; x < s->w; x += 5)
        {
            h ^= s->px[(long long)y * s->stride + x];
            h *= 16777619u;
        }
    return h;
}

static void test_wallpapers()
{
    CHECK_EQ(start_gui(), 0);
    wait_ms(4000);
    uint32_t hash[WALL_COUNT];
    for (int i = 0; i < WALL_COUNT; ++i)
    {
        CHECK_EQ(wallpaper_select(i), 0);
        const Surface* s = wallpaper_surface();
        CHECK(s != 0 && s->px != 0);
        if (!s || !s->px) continue;
        if (i > 0) CHECK(s->opaque && s->w == GUI_VIEW_W && s->h == GUI_VIEW_H);
        hash[i] = surface_hash(s);
        CHECK(strlen(wallpaper_name(i)) > 2);
        if (i > 0)                                               /* the picture is opaque everywhere */
            for (int k = 0; k < 40; ++k)
                CHECK_EQ(s->px[(long long)rnd_range(0, s->h - 1) * s->stride + rnd_range(0, s->w - 1)] >> 24, 0xFFu);
    }
    for (int i = 0; i < WALL_COUNT; ++i)
        for (int j = i + 1; j < WALL_COUNT; ++j) CHECK(hash[i] != hash[j]);
    for (int i = 1; i < WALL_COUNT; ++i)                         /* deterministic: the same picture every time */
    {
        CHECK_EQ(wallpaper_select(i), 0);
        CHECK_EQ(surface_hash(wallpaper_surface()), hash[i]);
        CHECK_EQ(wallpaper_select(0), 0);
        CHECK_EQ(wallpaper_select(i), 0);
        CHECK_EQ(surface_hash(wallpaper_surface()), hash[i]);
    }
    CHECK(strcmp(wallpaper_name(-1), "?") == 0 && strcmp(wallpaper_name(WALL_COUNT), "?") == 0);
    CHECK(wallpaper_select(-1) != 0);
    CHECK(wallpaper_select(WALL_COUNT) != 0);
    CHECK_EQ(surface_hash(wallpaper_surface()), hash[WALL_COUNT - 1]);   /* unchanged by the refused choices */

    /* out of memory while making a wallpaper: the old one stays */
    CHECK_EQ(wallpaper_select(1), 0);
    host::alloc_calls = 0;
    host::fail_alloc_after = 0;
    CHECK(wallpaper_select(3) != 0);
    host::fail_alloc_after = -1;
    CHECK_EQ(surface_hash(wallpaper_surface()), hash[1]);

    /* home screen and lock screen follow the choice */
    CHECK_EQ(wallpaper_select(4), 0);
    g_prefs.wallpaper = 4;
    comp_wallpaper_changed();
    frames(300);
    uint32_t sunset = fb_at(200, 600);
    CHECK_EQ(wallpaper_select(5), 0);
    g_prefs.wallpaper = 5;
    comp_wallpaper_changed();
    frames(300);
    CHECK(fb_at(200, 600) != sunset);
    unlock();
    uint32_t home_a = fb_at(60, 700);
    CHECK_EQ(wallpaper_select(2), 0);
    g_prefs.wallpaper = 2;
    comp_wallpaper_changed();
    frames(300);
    CHECK(fb_at(60, 700) != home_a);

    /* previews: drawn in both themes, rebuilt after a theme change, the same when the theme is back */
    Surface s = surface_alloc(100, 140);
    CHECK(s.px != 0);
    if (s.px)
    {
        Rect clip = surface_bounds(s);
        uint32_t dk[WALL_COUNT], lt[WALL_COUNT];
        for (int pass = 0; pass < 3; ++pass)
        {
            comp_set_light(pass == 1);
            for (int i = 0; i < WALL_COUNT; ++i)
            {
                for (int k = 0; k < s.h * s.stride; ++k) s.px[k] = 0;
                wallpaper_draw_thumb(s, &clip, i, C6(10), C6(10), C6(80), C6(120), C6(14));
                CHECK((s.px[70 * s.stride + 50] >> 24) == 0xFFu);                  /* the middle is opaque */
                CHECK((s.px[8 * s.stride + 8] >> 24) < 0xFFu);                     /* the corner is rounded off (the box starts at css 10 = 7.1 px) */
                CHECK_EQ(s.px[3 * s.stride + 3], 0u);                               /* nothing outside */
                uint32_t h = surface_hash(&s);
                if (pass == 0) dk[i] = h;
                else if (pass == 1) lt[i] = h;
                else CHECK_EQ(h, dk[i]);
            }
        }
        for (int i = 0; i < WALL_COUNT; ++i) CHECK(dk[i] != lt[i]);
        surface_free(&s);
    }
    comp_set_light(0);

    /* the inverse conversion is the inverse: light(inverse(c)) = c for colours the conversion can reach */
    for (int i = 0; i < 3000; ++i)
    {
        uint32_t c = ((uint32_t)rnd_range(100, 156) << 16) | ((uint32_t)rnd_range(100, 156) << 8) | (uint32_t)rnd_range(100, 156);
        uint32_t inv = comp_light_inverse_px(c);
        CHECK_EQ(inv >> 24, 0xFFu);
        uint32_t back = light_expect(inv & 0xFFFFFFu);
        CHECK(absi((int)(back >> 16) - (int)(c >> 16)) <= 6 && absi((int)((back >> 8) & 255) - (int)((c >> 8) & 255)) <= 6 &&
              absi((int)(back & 255) - (int)(c & 255)) <= 6);
    }
    CHECK_EQ(comp_light_inverse_px(0x000000u) & 0xFFFFFFu, 0xFFFFFFu);        /* black -> white to paint, so that it turns black */
    CHECK_EQ(comp_light_inverse_px(0xFFFFFFu) & 0xFFFFFFu, 0x000000u);
    stop_gui();
}

/* ---- sound ----------------------------------------------------------------------------------------------------------- */
static void test_sound()
{
    host::audio_present = 1;
    CHECK_EQ(start_gui(), 0);
    CHECK_EQ(sound_present(), 1);
    wait_ms(4000);
    CHECK_EQ(sound_playing(), SOUND_NONE);
    CHECK_EQ(host::audio_opens, 0u);                            /* the device is only opened when there is something to play */

    /* the alarm: four 1046 Hz beeps of 120 ms, volume 80 -> gain 0.64 of a 12000 peak */
    host::audio_reset();
    CHECK_EQ(sound_play(SOUND_ALARM, 80, 0), 1);
    CHECK_EQ(sound_playing(), SOUND_ALARM);
    CHECK_EQ(host::audio_opens, 1u);
    CHECK_EQ(host::audio_open_now, 1);
    CHECK(sound_stream_open());
    frames(400);
    CHECK(host::audio_capture_n > 44100 / 4);
    CHECK_EQ(host::audio_rate, 44100);
    int pk = host::audio_peak;
    CHECK(pk >= 7000 && pk <= 7700);
    /* the first beep: 120 ms = 5292 frames, 1046 Hz -> about 2 * 1046 * 0.1 s zero crossings in its middle 100 ms */
    int zc = host::audio_zero_crossings(441, 441 + 4410);
    CHECK(zc >= 200 && zc <= 218);
    /* the pause after the first beep (120..200 ms) is silent */
    CHECK_EQ(cap_peak(5292 + 600, 5292 + 3300), 0);
    frames(1400);
    CHECK_EQ(sound_playing(), SOUND_NONE);                      /* the pattern is over (1500 ms) */
    CHECK(sound_frames_mixed() >= 44100 * 3 / 2);
    frames(400);
    CHECK_EQ(host::audio_closes, 1u);                           /* the stream is closed 250 ms after the last sound */
    CHECK(!sound_stream_open());
    CHECK_EQ(host::audio_open_now, 0);

    /* the volume is the amplitude (gain = volume squared) */
    int peaks[3];
    const int vols[3] = {100, 50, 10};
    for (int i = 0; i < 3; ++i)
    {
        host::audio_reset();
        CHECK_EQ(sound_play(SOUND_ALARM, vols[i], 0), 1);
        frames(800);
        peaks[i] = host::audio_peak;
        sound_stop(SOUND_NONE);
        frames(400);
    }
    CHECK(peaks[0] >= 11000 && peaks[0] <= 12000);
    CHECK_NEAR(peaks[1] * 4, peaks[0], peaks[0] / 12);
    CHECK_NEAR(peaks[2] * 100, peaks[0], peaks[0] / 6);
    host::audio_reset();
    CHECK_EQ(sound_play(SOUND_ALARM, 0, 0), 1);                  /* volume 0 plays silence */
    frames(600);
    CHECK_EQ(host::audio_peak, 0);
    sound_stop(SOUND_NONE);
    frames(400);
    host::audio_reset();
    CHECK_EQ(sound_play(SOUND_ALARM, 500, 0), 1);                /* out of range is clamped */
    frames(300);
    CHECK(host::audio_peak <= 12000);
    sound_stop(SOUND_NONE);
    frames(400);

    /* priority: a more important sound is not interrupted; the same or a higher one takes over; stopping another id does nothing */
    CHECK_EQ(sound_play(SOUND_ALARM, 60, 1), 1);
    frames(200);
    CHECK_EQ(sound_play(SOUND_DING, 60, 0), 0);
    CHECK_EQ(sound_play(SOUND_RINGBACK, 60, 1), 0);
    CHECK_EQ(sound_playing(), SOUND_ALARM);
    sound_stop(SOUND_RINGBACK);
    CHECK_EQ(sound_playing(), SOUND_ALARM);
    frames(3200);                                                /* a loop goes on and on */
    CHECK_EQ(sound_playing(), SOUND_ALARM);
    unsigned long long m0 = sound_frames_mixed();
    frames(2000);
    CHECK_NEAR(sound_frames_mixed() - m0, 44100 * 2, 44100 / 3);   /* in real time: 44100 frames per second */
    sound_stop(SOUND_ALARM);
    CHECK_EQ(sound_playing(), SOUND_NONE);
    frames(400);
    CHECK(!sound_stream_open());
    CHECK_EQ(sound_play(SOUND_RINGBACK, 50, 1), 1);
    CHECK_EQ(sound_play(SOUND_TIMER, 50, 1), 1);                 /* higher: takes over */
    CHECK_EQ(sound_playing(), SOUND_TIMER);
    sound_stop(SOUND_NONE);
    frames(400);

    /* a restart inside the 250 ms grace reuses the open stream */
    host::audio_reset();
    CHECK_EQ(sound_play(SOUND_DING, 70, 0), 1);
    frames(450);
    CHECK_EQ(sound_playing(), SOUND_NONE);
    CHECK(sound_stream_open());
    unsigned opens = host::audio_opens;
    CHECK_EQ(sound_play(SOUND_DING, 70, 0), 1);
    CHECK_EQ(host::audio_opens, opens);
    frames(1200);
    CHECK(!sound_stream_open());
    /* ding: a rising two note sound (660 Hz then 880 Hz) that dies away */
    host::audio_reset();
    CHECK_EQ(sound_play(SOUND_DING, 100, 0), 1);
    frames(800);
    int zc1 = host::audio_zero_crossings(100, 100 + 2205);                  /* 50 ms inside the first note (120 ms) */
    int zc2 = host::audio_zero_crossings(5292 + 2205, 5292 + 2205 + 4410);   /* 100 ms inside the second */
    CHECK(zc1 >= 2 * 660 * 50 / 1000 - 6 && zc1 <= 2 * 660 * 50 / 1000 + 6);
    CHECK(zc2 >= 2 * 880 * 100 / 1000 - 12 && zc2 <= 2 * 880 * 100 / 1000 + 12);
    CHECK(cap_peak(5292 + 12000, 5292 + 13000) < cap_peak(5292, 5292 + 1000));    /* the decay */
    frames(600);

    /* the ring-back tone: 425 Hz, one second on; played once it lasts about 1.1 s */
    host::audio_reset();
    CHECK_EQ(sound_play(SOUND_RINGBACK, 50, 0), 1);
    frames(1500);
    CHECK_EQ(sound_playing(), SOUND_NONE);
    CHECK_NEAR(host::audio_capture_n, 44100 * 11 / 10, 44100 / 5);
    int rz = host::audio_zero_crossings(4410, 4410 + 22050);
    CHECK_NEAR(rz, 2 * 425 / 2, 8);
    frames(400);

    /* the sound card goes away while playing: no crash, the next sound opens it again */
    CHECK_EQ(sound_play(SOUND_ALARM, 70, 1), 1);
    frames(100);
    host::audio_open_now = 0;                                    /* plat_audio_write now fails */
    frames(200);
    CHECK_EQ(sound_playing(), SOUND_NONE);
    CHECK(!sound_stream_open());
    CHECK_EQ(sound_play(SOUND_ALARM, 70, 0), 1);
    frames(200);
    sound_stop(SOUND_NONE);
    frames(400);

    /* the card is busy (another program has the stream): refused, nothing breaks */
    host::audio_open_now = 1;
    CHECK_EQ(sound_play(SOUND_ALARM, 70, 0), 0);
    CHECK_EQ(sound_playing(), SOUND_NONE);
    host::audio_open_now = 0;
    /* a card with unusable parameters is closed again */
    int period = host::audio_period;
    host::audio_period = 100000;
    CHECK_EQ(sound_play(SOUND_ALARM, 70, 0), 0);
    CHECK_EQ(host::audio_open_now, 0);
    host::audio_period = period;
    int chans = host::audio_channels;
    host::audio_channels = 1;                                    /* mono works */
    host::audio_reset();
    CHECK_EQ(sound_play(SOUND_ALARM, 80, 0), 1);
    frames(300);
    CHECK(host::audio_peak >= 7000);
    sound_stop(SOUND_NONE);
    frames(400);
    host::audio_channels = chans;
    int rate = host::audio_rate;
    host::audio_rate = 48000;                                    /* and so does 48 kHz (the beep keeps its pitch) */
    host::audio_reset();
    CHECK_EQ(sound_play(SOUND_ALARM, 80, 0), 1);
    frames(300);
    int z48 = host::audio_zero_crossings(480, 480 + 4800);
    CHECK(z48 >= 200 && z48 <= 218);
    sound_stop(SOUND_NONE);
    frames(400);
    host::audio_rate = rate;
    CHECK_EQ(sound_play(SOUND_NONE, 50, 0), 0);                  /* invalid ids */
    CHECK_EQ(sound_play(99, 50, 0), 0);
    CHECK_EQ(sound_play(-1, 50, 0), 0);

    /* stopping the GUI silences and closes */
    CHECK_EQ(sound_play(SOUND_ALARM, 70, 1), 1);
    frames(100);
    gui_stop();
    CHECK_EQ(host::audio_open_now, 0);
    CHECK_EQ(sound_playing(), SOUND_NONE);

    /* no sound card at all */
    host::audio_present = 0;
    CHECK_EQ(gui_start(), 0);
    CHECK_EQ(sound_present(), 0);
    CHECK_EQ(sound_play(SOUND_ALARM, 80, 0), 0);
    CHECK_EQ(sound_playing(), SOUND_NONE);
    host::audio_reset();
    CHECK_EQ(sound_play(SOUND_DING, 70, 0), 0);
    frames(200);
    CHECK_EQ(host::audio_opens, 0u);
    wait_ms(1000);
    stop_gui();
}

/* ---- alarms, timer and the ring screen -------------------------------------------------------------------------------------- */
static void ring_button_tap(int btn)                              /* 1 Tunda, 2 Berhenti (an alarm) */
{
    tap(css_x(btn == 1 ? 198 : 522), css_y(908));
}

static void test_alarm_service()
{
    host::audio_present = 1;
    CHECK_EQ(start_gui(), 0);
    wait_ms(4000);
    set_clock(6, 59, 50);
    frames(500);
    CHECK_EQ(ringer_active(), 0);
    unsigned st0 = ringer_starts();

    /* it rings at 07:00 even on the lock screen: the screen, the sound, the volume of the alarm slider */
    uint32_t before = fb_at(256, 384);
    set_clock(7, 0, 0);
    frames(400);
    CHECK_EQ(ringer_active(), 1);
    CHECK_EQ(ringer_starts(), st0 + 1);
    CHECK_EQ(sound_playing(), SOUND_ALARM);
    CHECK(g_scene.ring_op > 200);
    CHECK(host::audio_peak > 7000 || host::audio_capture_n > 0);
    CHECK(fb_at(256, 384) != before || fb_at(256, 300) != 0);
    frames(2000);
    CHECK(host::audio_peak >= 7000 && host::audio_peak <= 7700);       /* vol_alarm = 80 */
    CHECK(sound_stream_open());
    CHECK(ringer_busy());
    CHECK(gui_frame() != 0);
    /* the pulsing circle is repainted, nothing else in the frame needs painting for it */
    frames(900);
    set_clock(7, 0, 30);                                              /* the same minute: not a second ring */
    frames(300);
    CHECK_EQ(ringer_starts(), st0 + 1);

    /* the ring screen takes every input: taps and swipes do not reach the lock screen below */
    int scr = manager_screen();
    drag(256, 600, 256, 120, 8);
    frames(300);
    CHECK_EQ(manager_screen(), scr);
    CHECK_EQ(ringer_active(), 1);
    gui_input_key('a');
    gui_input_key(KEY_UP);
    frames(100);
    CHECK_EQ(ringer_active(), 1);
    tap(256, 100);
    CHECK_EQ(ringer_active(), 1);

    /* Esc: the screen fades out, the sound stops at once, the stream closes a moment later */
    gui_input_key(KEY_ESC);
    frames(32);
    CHECK_EQ(sound_playing(), SOUND_NONE);
    frames(400);
    CHECK_EQ(ringer_active(), 0);
    CHECK_EQ(g_scene.ring_op, 0);
    frames(400);
    CHECK(!sound_stream_open());
    unlock();
    CHECK_EQ(manager_screen(), SCR_HOME);

    /* a pressed button only works when the finger is let go on it */
    set_clock(20, 59, 59);
    frames(300);
    set_clock(21, 0, 0);
    frames(300);
    CHECK_EQ(ringer_active(), 1);
    CHECK_EQ(ringer_button_at(css_x(198), css_y(908)), 1);
    CHECK_EQ(ringer_button_at(css_x(522), css_y(908)), 2);
    CHECK_EQ(ringer_button_at(css_x(360), css_y(300)), 0);
    ptr(css_x(522), css_y(908), 1);
    frames(100);
    CHECK_EQ(g_scene.ring_press, 2);
    ptr(css_x(100), css_y(300), 1);                                   /* slides off the button */
    frames(48);
    ptr(css_x(100), css_y(300), 0);
    frames(100);
    CHECK_EQ(ringer_active(), 1);
    CHECK_EQ(g_scene.ring_press, 0);

    /* Tunda: silent now, rings again five minutes (of the system clock) later with the same label */
    ring_button_tap(1);
    frames(400);
    CHECK_EQ(ringer_active(), 0);
    CHECK_EQ(sound_playing(), SOUND_NONE);
    unsigned st1 = ringer_starts();
    host::now_ms += 290000;                                           /* 4 min 50 s */
    frames(64);
    CHECK_EQ(ringer_active(), 0);
    host::now_ms += 15000;
    frames(200);
    CHECK_EQ(ringer_active(), 1);
    CHECK_EQ(ringer_starts(), st1 + 1);
    CHECK_EQ(sound_playing(), SOUND_ALARM);
    /* snoozing twice is fine; Berhenti ends it for good */
    gui_input_key('s');
    frames(400);
    CHECK_EQ(ringer_active(), 0);
    host::now_ms += 301000;
    frames(200);
    CHECK_EQ(ringer_active(), 1);
    ring_button_tap(2);
    frames(400);
    CHECK_EQ(ringer_active(), 0);
    host::now_ms += 700000;
    frames(200);
    CHECK_EQ(ringer_active(), 0);                                     /* stopped: no more snoozing */

    /* nobody answers: it falls silent after a minute and does not come back */
    set_clock(20, 59, 59);
    frames(300);
    set_clock(21, 0, 0);
    frames(300);
    CHECK_EQ(ringer_active(), 1);
    host::now_ms += 59000;
    frames(48);
    CHECK_EQ(ringer_active(), 1);
    host::now_ms += 1500;
    frames(400);
    CHECK_EQ(ringer_active(), 0);
    CHECK_EQ(sound_playing(), SOUND_NONE);
    host::now_ms += 700000;
    frames(200);
    CHECK_EQ(ringer_active(), 0);

    /* an alarm that is switched off stays quiet */
    g_prefs.alarm[0].on = 0;
    set_clock(6, 59, 59);
    frames(300);
    set_clock(7, 0, 0);
    frames(400);
    CHECK_EQ(ringer_active(), 0);
    g_prefs.alarm[0].on = 1;

    /* a clock that jumps (a time zone change, a clock set by hand) rings nothing; a short gap is caught up */
    set_clock(18, 0, 0);
    frames(300);
    set_clock(22, 0, 0);
    frames(400);
    CHECK_EQ(ringer_active(), 0);
    set_clock(2, 0, 0);                                               /* backwards */
    frames(400);
    CHECK_EQ(ringer_active(), 0);
    set_clock(20, 57, 0);
    frames(300);
    set_clock(21, 6, 0);                                              /* nine minutes missed: too old */
    frames(400);
    CHECK_EQ(ringer_active(), 0);
    set_clock(20, 57, 0);
    frames(300);
    set_clock(21, 2, 0);                                              /* five minutes: still rings */
    frames(400);
    CHECK_EQ(ringer_active(), 1);
    gui_input_key(KEY_ENTER);
    frames(500);
    CHECK_EQ(ringer_active(), 0);
    /* midnight */
    g_prefs.alarm[2].h = 0;
    g_prefs.alarm[2].m = 0;
    host::time_now.day = 12;
    set_clock(23, 59, 30);
    frames(300);
    host::time_now.day = 13;
    set_clock(0, 0, 0);
    frames(400);
    CHECK_EQ(ringer_active(), 1);
    gui_input_key(KEY_ESC);
    frames(500);

    /* two alarms in the same minute: one screen; another one while ringing is counted as missed */
    g_prefs.alarm[1].h = 7; g_prefs.alarm[1].m = 0; g_prefs.alarm[1].on = 1;
    g_prefs.alarm[2].h = 7; g_prefs.alarm[2].m = 1; g_prefs.alarm[2].on = 1;
    set_clock(6, 59, 59);
    frames(300);
    unsigned st2 = ringer_starts();
    unsigned miss0 = clock_missed_rings();
    set_clock(7, 0, 0);
    frames(400);
    CHECK_EQ(ringer_starts(), st2 + 1);
    CHECK_EQ(ringer_active(), 1);
    set_clock(7, 1, 0);
    frames(400);
    CHECK_EQ(ringer_starts(), st2 + 1);
    CHECK_EQ(clock_missed_rings(), miss0 + 1);
    gui_input_key(KEY_ESC);
    frames(500);
    CHECK_EQ(ringer_active(), 0);
    CHECK_EQ(g_frame_bad, 0);
    stop_gui();
    host::time_now = PlatTime{2026, 9, 11, 5, 13, 0, 0};
}

static void test_alarm_no_sound_card_and_edges()
{
    host::audio_present = 0;
    CHECK_EQ(start_gui(), 0);
    wait_ms(4000);
    unlock();
    set_clock(6, 59, 59);
    frames(300);
    set_clock(7, 0, 0);
    frames(400);
    CHECK_EQ(ringer_active(), 1);                                     /* the screen still shows */
    CHECK_EQ(sound_playing(), SOUND_NONE);
    CHECK_EQ(host::audio_opens, 0u);
    CHECK(g_scene.ring_op > 200);
    /* it is on top of an app and of the home screen: taps on the icons below do nothing */
    Rect b = icon_box_q6(ICON_SETTINGS);
    tap(q6_floor(b.x + b.w / 2), q6_floor(b.y + b.h / 2));
    frames(300);
    CHECK_EQ(manager_screen(), SCR_HOME);
    gui_input_key(KEY_ENTER);
    frames(500);
    CHECK_EQ(ringer_active(), 0);
    /* ringer_start refuses while one is showing, accepts again after it has gone */
    CHECK_EQ(ringer_start(RING_ALARM, "09:00", "Satu", host::now_ms), 1);
    CHECK_EQ(ringer_start(RING_TIMER, "05:00", "Dua", host::now_ms), 0);
    gui_input_key(' ');
    frames(500);
    CHECK_EQ(ringer_start(RING_TIMER, "05:00", "", host::now_ms), 1);
    CHECK_EQ(ringer_button_at(css_x(198), css_y(908)), 0);            /* a timer has one button, in the middle */
    CHECK_EQ(ringer_button_at(css_x(360), css_y(908)), 2);
    gui_input_key('s');                                               /* nothing to snooze */
    frames(100);
    CHECK_EQ(ringer_active(), 1);
    gui_input_key(KEY_ESC);
    frames(500);
    CHECK_EQ(ringer_active(), 0);
    /* odd texts do not break the drawing */
    char longtext[200];
    memset(longtext, 'W', sizeof(longtext) - 1);
    longtext[sizeof(longtext) - 1] = 0;
    CHECK_EQ(ringer_start(RING_ALARM, longtext, longtext, host::now_ms), 1);
    frames(400);
    CHECK_EQ(ringer_start(RING_ALARM, 0, 0, host::now_ms), 0);
    gui_input_key(KEY_ESC);
    frames(500);
    /* the GUI stops while ringing */
    CHECK_EQ(ringer_start(RING_ALARM, "09:00", "Stop", host::now_ms), 1);
    frames(100);
    gui_stop();
    CHECK_EQ(ringer_active(), 0);
    CHECK_EQ(g_scene.ring_op, 0);
    CHECK_EQ(gui_start(), 0);
    CHECK_EQ(ringer_active(), 0);
    wait_ms(3000);
    stop_gui();
}

static void test_timer_ring()
{
    host::audio_present = 1;
    CHECK_EQ(start_gui(), 0);
    wait_ms(4000);
    unlock();
    /* Clock -> Timer -> 1 minute -> Mulai, then leave the app: the service finishes the count */
    open_icon(ICON_CLOCK);
    tap(320, 735);
    settle(600);
    tap(164, 292);
    settle(300);
    tap(295, 353);
    settle(300);
    go_home();
    unsigned st0 = ringer_starts();
    host::now_ms += 30000;
    frames(200);
    CHECK_EQ(ringer_active(), 0);
    host::now_ms += 31000;
    frames(400);
    CHECK_EQ(ringer_active(), 1);
    CHECK_EQ(ringer_starts(), st0 + 1);
    CHECK_EQ(sound_playing(), SOUND_TIMER);
    CHECK_EQ(ringer_button_at(css_x(360), css_y(908)), 2);
    CHECK_EQ(ringer_button_at(css_x(198), css_y(908)), 0);
    frames(1500);
    CHECK(host::audio_peak >= 7000);
    gui_input_key(KEY_ENTER);
    frames(600);
    CHECK_EQ(ringer_active(), 0);
    CHECK_EQ(sound_playing(), SOUND_NONE);
    host::now_ms += 120000;
    frames(200);
    CHECK_EQ(ringer_active(), 0);                                     /* the timer was stopped and reset */
    /* with the window open the app steps the timer and the same ring comes */
    open_icon(ICON_CLOCK);
    tap(164, 292);
    settle(300);
    tap(295, 353);
    settle(300);
    host::now_ms += 60500;
    frames(400);
    CHECK_EQ(ringer_active(), 1);
    CHECK_EQ(ringer_starts(), st0 + 2);
    gui_input_key(KEY_ESC);
    frames(600);
    CHECK_EQ(ringer_active(), 0);
    CHECK_EQ(g_frame_bad, 0);
    stop_gui();
}


/* ---- the render caches (dock / Control Center shadows, home icons): the same pixels as drawing directly ---------------------------------- */
static uint32_t fb_hash(int x0, int y0, int x1, int y1)
{
    uint32_t h = 2166136261u;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) h = (h ^ fb_at(x, y)) * 16777619u;
    return h;
}

static uint32_t page_hash()                                        /* the whole screen but the status row (it shows the time) */
{
    return fb_hash(0, 64, 512, 768) ^ (fb_hash(0, 44, 512, 64) * 31u);
}

static void test_render_caches()
{
    CHECK_EQ(start_gui(), 0);
    wait_ms(4000);
    unlock();
    frames(40);
    CHECK(shadow_sprite_hits() > 0);                                  /* the closed Control Center shadow and the dock shadow */
    CHECK(home_icon_sprite_hits() > 0);
    uint32_t cached = page_hash();
    unsigned hits0 = shadow_sprite_hits(), ihits0 = home_icon_sprite_hits();

    /* no sprite left: one full frame is drawn the direct way (the sprites need two frames with the same arguments) */
    shadow_sprites_free();
    home_cache_free();
    comp_home_snapshot_free();
    unsigned pres0 = comp_present_count();
    comp_invalidate_all();
    frames(16);                                                       /* frames() takes milliseconds: one frame */
    CHECK(comp_present_count() > pres0);
    CHECK_EQ(shadow_sprite_hits(), hits0);
    CHECK_EQ(home_icon_sprite_hits(), ihits0);
    uint32_t direct = page_hash();
    CHECK_EQ(direct, cached);

    /* built again, blitted again, still the same pixels */
    for (int i = 0; i < 4; ++i)
    {
        comp_home_snapshot_free();
        comp_invalidate_all();
        frames(16);
    }
    CHECK(shadow_sprite_hits() > hits0);
    CHECK(home_icon_sprite_hits() > ihits0);
    CHECK_EQ(page_hash(), cached);

    /* an animation (the dock fades while an app opens) never uses a stale sprite: the picture after it is the one of a fresh start */
    open_icon(ICON_CLOCK);
    go_home();
    frames(40);
    CHECK_EQ(page_hash(), cached);

    /* pulling the Control Center down and up again leaves the closed shadow as it was */
    drag(256, 2, 256, 500, 12);
    settle(600);
    drag(256, 480, 256, 5, 12);
    settle(900);
    frames(40);
    CHECK_EQ(page_hash(), cached);

    /* the sprites are returned with the GUI */
    gui_stop();
    CHECK_EQ(host::live_allocs, 0);
    host::drop_assets();
}

/* ---- Phone ring-back tone ---------------------------------------------------------------------------------------------------- */
static void test_phone_ringback()
{
    host::audio_present = 1;
    CHECK_EQ(start_gui(), 0);
    wait_ms(4000);
    unlock();
    open_icon(ICON_PHONE);
    tap(85, 730);                                                     /* the Keypad tab: the app keeps the tab it was left on */
    settle(500);
    tap(193, 291);
    tap(255, 345);
    tap(318, 399);
    settle(300);
    host::audio_reset();
    tap(256, 675);                                                    /* the green call button */
    frames(100);
    CHECK_EQ(sound_playing(), SOUND_RINGBACK);
    CHECK(sound_stream_open());
    frames(1500);
    CHECK(host::audio_peak >= 2200 && host::audio_peak <= 3900);     /* volume 50 -> gain 0.25 */
    frames(1600);                                                     /* "answered" after 2.8 s: the tone is gone */
    CHECK_EQ(sound_playing(), SOUND_NONE);
    stop_gui();
    /* leaving the app (or hanging up) while it rings ends the tone */
    CHECK_EQ(start_gui(), 0);
    wait_ms(4000);
    unlock();
    open_icon(ICON_PHONE);
    tap(85, 730);                                                     /* the Keypad tab: the app keeps the tab it was left on */
    settle(500);
    tap(193, 291);
    tap(255, 345);
    settle(300);
    tap(256, 675);
    frames(200);
    CHECK_EQ(sound_playing(), SOUND_RINGBACK);
    go_home();
    CHECK_EQ(sound_playing(), SOUND_NONE);
    stop_gui();
    /* without a sound card the call works without a sound */
    host::audio_present = 0;
    CHECK_EQ(start_gui(), 0);
    wait_ms(4000);
    unlock();
    open_icon(ICON_PHONE);
    tap(85, 730);                                                     /* the Keypad tab: the app keeps the tab it was left on */
    settle(500);
    tap(193, 291);
    tap(255, 345);
    settle(300);
    tap(256, 675);
    frames(3500);
    CHECK_EQ(sound_playing(), SOUND_NONE);
    CHECK_EQ(host::audio_opens, 0u);
    stop_gui();
}

/* ---- the Settings pages that drive all this ---------------------------------------------------------------------------------------- */
static void test_settings_pages()
{
    host::audio_present = 1;
    CHECK_EQ(start_gui(), 0);
    wait_ms(4000);
    unlock();

    /* Suara & getaran: the sliders are the volumes; letting go plays the matching sound at the new volume */
    open_settings_page(263);
    host::audio_reset();
    tap(slider_x(40), 82);                                            /* media */
    CHECK(g_prefs.vol_media >= 36 && g_prefs.vol_media <= 44);
    CHECK(host::audio_opens >= 1);
    CHECK(sound_frames_mixed() > 0);
    CHECK(host::audio_peak > 0);
    frames(900);
    int ding_peak = host::audio_peak;
    int expect_ding = g_prefs.vol_media * g_prefs.vol_media * 12000 / 10000;
    CHECK(ding_peak <= expect_ding + 100 && ding_peak >= expect_ding / 2);
    host::audio_reset();
    tap(slider_x(100), 135);                                          /* alarm */
    CHECK_EQ(g_prefs.vol_alarm, 100);
    frames(200);
    CHECK(sound_playing() == SOUND_ALARM || host::audio_peak > 0);
    frames(1600);
    CHECK(host::audio_peak >= 11000 && host::audio_peak <= 12000);
    CHECK_EQ(sound_playing(), SOUND_NONE);                            /* the preview plays once */
    host::audio_reset();
    tap(slider_x(20), 189);                                           /* ring */
    CHECK(g_prefs.vol_ring >= 16 && g_prefs.vol_ring <= 24);
    frames(1400);
    CHECK(host::audio_peak > 0 && host::audio_peak <= g_prefs.vol_ring * g_prefs.vol_ring * 12000 / 10000 + 100);
    CHECK_EQ(sound_playing(), SOUND_NONE);
    frames(900);
    CHECK(file_has("volume_alarm=100\n"));
    CHECK(file_has("volume_media="));
    /* a drag across the track keeps changing the value and plays once, at the end */
    host::audio_reset();
    ptr(slider_x(10), 82, 1);
    frames(32);
    for (int i = 1; i <= 10; ++i)
    {
        ptr(slider_x(10 + 9 * i), 82, 1);
        frames(16);
    }
    CHECK_EQ(host::audio_opens, 0u);                                  /* nothing while the finger is down */
    ptr(slider_x(100), 82, 0);
    frames(100);
    CHECK_EQ(g_prefs.vol_media, 100);
    CHECK(host::audio_opens >= 1);
    frames(900);
    settings_back();
    /* the main page no longer shows sliders; the Layar page has brightness, and no sound for it */
    tap(256, 212);
    settle(700);
    host::audio_reset();
    drag(slider_x(100), 82, slider_x(60), 82, 6);
    CHECK(g_prefs.brightness >= 55 && g_prefs.brightness <= 65);
    CHECK_EQ(host::audio_opens, 0u);
    CHECK_EQ(comp_brightness(), g_prefs.brightness);
    /* dark mode off and on again */
    tap(479, 125);
    CHECK_EQ(g_prefs.dark, 0);
    CHECK_EQ(comp_light(), 1);
    tap(479, 125);
    CHECK_EQ(g_prefs.dark, 1);
    CHECK_EQ(comp_light(), 0);

    /* Wallpaper page: a grid of previews; touching one makes it the wallpaper of the lock screen and the home screen */
    tap(256, 178);
    settle(700);
    uint32_t prev_hash = surface_hash(wallpaper_surface());
    for (int i = 0; i < WALL_COUNT; ++i)
    {
        int idx = (i * 5 + 2) % WALL_COUNT;                           /* a different order than the grid */
        tap(96 + 160 * (idx % 3), 168 + 233 * (idx / 3));
        settle(300);
        CHECK_EQ(g_prefs.wallpaper, idx);
        CHECK(wallpaper_surface() != 0 && wallpaper_surface()->px != 0);
        uint32_t hh = surface_hash(wallpaper_surface());
        CHECK(hh != prev_hash);
        prev_hash = hh;
    }
    tap(96 + 160 * 1, 168);                                           /* Fajar */
    settle(300);
    CHECK_EQ(g_prefs.wallpaper, 1);
    uint32_t h1 = surface_hash(wallpaper_surface());
    tap(96 + 160 * 2, 168 + 233);                                     /* Aurora */
    settle(300);
    CHECK_EQ(g_prefs.wallpaper, 5);
    CHECK(surface_hash(wallpaper_surface()) != h1);
    /* out of memory: the choice is refused and the old wallpaper stays */
    host::alloc_calls = 0;
    host::fail_alloc_after = 0;
    tap(96 + 160 * 0, 168 + 233);                                     /* Hutan */
    settle(300);
    host::fail_alloc_after = -1;
    CHECK_EQ(g_prefs.wallpaper, 5);
    frames(1500);
    CHECK(file_has("wallpaper=5\n"));
    settings_back();
    settings_back();

    /* Sistem -> Zona waktu: seventeen rows, the zone reaches the kernel and the file */
    tap(256, 365);
    settle(700);
    tap(256, 478);
    settle(700);
    CHECK_EQ(g_prefs.tz_mode, TZ_AUTO);
    tap(256, 61 + 40 * 14 - 2);                                       /* Jayapura (WIT) */
    settle(300);
    CHECK_EQ(g_prefs.tz_mode, TZ_FIXED);
    CHECK_EQ(g_prefs.tz_minutes, 540);
    CHECK_EQ(host::tz_set, 540);
    tap(256, 61 + 40 * 5);                                            /* London (UTC) */
    settle(300);
    CHECK_EQ(g_prefs.tz_minutes, 0);
    CHECK_EQ(host::tz_set, 0);
    tap(256, 61 + 40 * 12 - 1);                                       /* Jakarta (WIB) */
    settle(300);
    CHECK_EQ(g_prefs.tz_minutes, 420);
    tap(256, 61);                                                     /* Ikuti sistem */
    settle(300);
    CHECK_EQ(g_prefs.tz_mode, TZ_AUTO);
    CHECK_EQ(host::tz_set, 420);
    tap(256, 61 + 40 * 14 - 2);
    settle(300);
    frames(1500);
    CHECK(file_has("tz=540\n"));
    CHECK_EQ(g_frame_bad, 0);
    gui_stop();

    /* the file still reads back after the last stop; the zone is back to the machine's own for the next test */
    CHECK_EQ(gui_start(), 0);
    CHECK_EQ(g_prefs.tz_mode, TZ_FIXED);
    CHECK_EQ(g_prefs.wallpaper, 5);
    g_prefs.tz_mode = TZ_AUTO;
    tz_apply();
    CHECK_EQ(host::tz_set, 420);
    stop_gui();

    /* no sound card: the sliders are not offered, and moving nothing changes nothing */
    host::audio_present = 0;
    CHECK_EQ(start_gui(), 0);
    wait_ms(4000);
    unlock();
    open_settings_page(263);
    int vm = g_prefs.vol_media, va = g_prefs.vol_alarm, vr = g_prefs.vol_ring;
    tap(slider_x(10), 82);
    tap(slider_x(10), 135);
    tap(slider_x(10), 189);
    CHECK(g_prefs.vol_media == vm && g_prefs.vol_alarm == va && g_prefs.vol_ring == vr);
    CHECK_EQ(host::audio_opens, 0u);
    stop_gui();
}
