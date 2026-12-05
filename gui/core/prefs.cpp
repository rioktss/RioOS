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

/*
 * The settings of the GUI (dark mode, brightness, volumes, switches, wallpaper, time zone) and the alarms of the Clock app, kept in
 * one small text file per user on the kernel's persistent disk (plat_prefs_*; the kernel: ~/.config/rioos/gui.conf). The file is
 * plain "key=value" lines, so it can be read and edited from the shell. Every change is written a moment after the last one (a
 * slider being dragged does not write at every step), and again when the GUI stops. A file that is missing, damaged or from a
 * newer version never stops the GUI: unknown lines are skipped and every value is clamped.
 */

namespace gui {

Prefs g_prefs;

namespace
{
const int SAVE_DELAY_MS = 700;
const int RETRY_MS = 5000;
const int FILE_CAP = 3072;

int s_dirty;
uint32_t s_dirty_t;
uint32_t s_retry_t;
unsigned s_writes, s_failures;
char s_last[FILE_CAP];            /* what the disk holds (as far as we know) */
int s_last_len = -1;
int s_sys_tz;                     /* the machine's own zone, noted before the GUI applied a chosen one */
int s_tz_applied;                 /* the kernel runs on a zone chosen in Settings (s_sys_tz holds the one it replaced) */

struct Zone
{
    int minutes;
    const char* name;
};
/* index 0 is "follow the system" and has no entry here */
const Zone k_zone[TZ_COUNT - 1] = {
    {-600, "Honolulu"},        {-480, "Los Angeles"},       {-300, "New York"},       {-180, "Sao Paulo"},
    {0, "London (UTC)"},       {60, "Berlin, Paris"},       {120, "Kairo"},           {180, "Moskwa"},
    {210, "Teheran"},          {240, "Dubai"},              {330, "New Delhi"},       {420, "Jakarta (WIB)"},
    {480, "Makassar (WITA)"},  {540, "Jayapura (WIT)"},     {600, "Sydney"},          {720, "Auckland"},
};

int is_digit(char c) { return c >= '0' && c <= '9'; }

int parse_int(const char* s, int* out)
{
    int neg = 0, n = 0, v = 0;
    if (s[n] == '-') { neg = 1; ++n; }
    else if (s[n] == '+') ++n;
    if (!is_digit(s[n])) return 0;
    while (is_digit(s[n]))
    {
        if (v < 100000) v = v * 10 + (s[n] - '0');
        ++n;
    }
    *out = neg ? -v : v;
    return 1;
}

int key_is(const char* line, int klen, const char* key)
{
    int i = 0;
    while (key[i])
    {
        if (i >= klen || line[i] != key[i]) return 0;
        ++i;
    }
    return i == klen;
}

void put(char* out, int cap, int* n, const char* s)
{
    for (int i = 0; s[i] && *n < cap - 1; ++i) out[(*n)++] = s[i];
    out[*n] = 0;
}

void put_int(char* out, int cap, int* n, int v, int digits)
{
    char tmp[16];
    tmp[0] = 0;
    if (v < 0)
    {
        put(out, cap, n, "-");
        v = -v;
    }
    ui_append_int(tmp, (int)sizeof(tmp), v, digits);
    put(out, cap, n, tmp);
}

void put_kv(char* out, int cap, int* n, const char* key, int v)
{
    put(out, cap, n, key);
    put(out, cap, n, "=");
    put_int(out, cap, n, v, 1);
    put(out, cap, n, "\n");
}
}   // namespace

void prefs_defaults(Prefs* p)
{
    p->dark = 1;
    p->brightness = 100;
    p->vol_media = 70;
    p->vol_alarm = 80;
    p->vol_ring = 50;
    p->wifi = 1;
    p->data = 0;
    p->hotspot = 0;
    p->bt = 0;
    p->vib = 1;
    p->saver = 0;
    p->osk = 1;
    p->wallpaper = 0;
    p->tz_mode = TZ_AUTO;
    p->tz_minutes = 0;
    p->nalarm = 3;
    static const int h[3] = {7, 12, 21};
    static const int m[3] = {0, 30, 0};
    static const int on[3] = {1, 0, 1};
    static const char* const lb[3] = {"Bangun pagi", "Makan siang", "Tidur"};
    for (int i = 0; i < PREF_MAX_ALARMS; ++i)
    {
        AlarmRec& a = p->alarm[i];
        a.h = a.m = a.on = 0;
        a.label[0] = 0;
        if (i < 3)
        {
            a.h = h[i];
            a.m = m[i];
            a.on = on[i];
            ui_copy(a.label, (int)sizeof(a.label), lb[i]);
        }
    }
}

int prefs_serialize(const Prefs& p, char* out, int cap)
{
    int n = 0;
    out[0] = 0;
    put(out, cap, &n, "# RioOS GUI settings. Written by Setelan and Jam; unknown lines are ignored.\n");
    put_kv(out, cap, &n, "dark", p.dark ? 1 : 0);
    put_kv(out, cap, &n, "brightness", p.brightness);
    put_kv(out, cap, &n, "volume_media", p.vol_media);
    put_kv(out, cap, &n, "volume_alarm", p.vol_alarm);
    put_kv(out, cap, &n, "volume_ring", p.vol_ring);
    put_kv(out, cap, &n, "wifi", p.wifi);
    put_kv(out, cap, &n, "data", p.data);
    put_kv(out, cap, &n, "hotspot", p.hotspot);
    put_kv(out, cap, &n, "bluetooth", p.bt);
    put_kv(out, cap, &n, "vibration", p.vib);
    put_kv(out, cap, &n, "saver", p.saver);
    put_kv(out, cap, &n, "keyboard", p.osk);
    put_kv(out, cap, &n, "wallpaper", p.wallpaper);
    if (p.tz_mode == TZ_FIXED)
        put_kv(out, cap, &n, "tz", p.tz_minutes);
    else
        put(out, cap, &n, "tz=auto\n");
    put_kv(out, cap, &n, "alarms", p.nalarm);
    for (int i = 0; i < p.nalarm && i < PREF_MAX_ALARMS; ++i)
    {
        const AlarmRec& a = p.alarm[i];
        put(out, cap, &n, "alarm=");
        put_int(out, cap, &n, a.h, 2);
        put(out, cap, &n, ":");
        put_int(out, cap, &n, a.m, 2);
        put(out, cap, &n, a.on ? " 1 " : " 0 ");
        put(out, cap, &n, a.label);
        put(out, cap, &n, "\n");
    }
    return n;
}

void prefs_parse(const char* text, Prefs* p)
{
    int i = 0;
    int in_alarms = 0;
    int alarms_seen = 0;
    while (text[i])
    {
        int ls = i;
        while (text[i] && text[i] != '\n') ++i;
        int le = i;
        if (text[i] == '\n') ++i;
        while (le > ls && (text[le - 1] == '\r' || text[le - 1] == ' ' || text[le - 1] == '\t')) --le;
        if (le <= ls || text[ls] == '#') continue;
        const char* line = text + ls;
        int len = le - ls;
        int eq = 0;
        while (eq < len && line[eq] != '=') ++eq;
        if (eq == 0 || eq >= len) continue;
        int klen = eq;
        char val[96];
        int vl = 0;
        for (int k = eq + 1; k < len && vl < (int)sizeof(val) - 1; ++k) val[vl++] = line[k];
        val[vl] = 0;
        int v;
#define KEY(name) key_is(line, klen, name)
        if (KEY("dark") && parse_int(val, &v)) p->dark = v ? 1 : 0;
        else if (KEY("brightness") && parse_int(val, &v)) p->brightness = clampi(v, 0, 100);
        else if (KEY("volume_media") && parse_int(val, &v)) p->vol_media = clampi(v, 0, 100);
        else if (KEY("volume_alarm") && parse_int(val, &v)) p->vol_alarm = clampi(v, 0, 100);
        else if (KEY("volume_ring") && parse_int(val, &v)) p->vol_ring = clampi(v, 0, 100);
        else if (KEY("wifi") && parse_int(val, &v)) p->wifi = v ? 1 : 0;
        else if (KEY("data") && parse_int(val, &v)) p->data = v ? 1 : 0;
        else if (KEY("hotspot") && parse_int(val, &v)) p->hotspot = v ? 1 : 0;
        else if (KEY("bluetooth") && parse_int(val, &v)) p->bt = v ? 1 : 0;
        else if (KEY("vibration") && parse_int(val, &v)) p->vib = v ? 1 : 0;
        else if (KEY("saver") && parse_int(val, &v)) p->saver = v ? 1 : 0;
        else if (KEY("keyboard") && parse_int(val, &v)) p->osk = v ? 1 : 0;
        else if (KEY("wallpaper") && parse_int(val, &v)) p->wallpaper = clampi(v, 0, WALL_COUNT - 1);
        else if (KEY("tz"))
        {
            if (parse_int(val, &v))
            {
                p->tz_mode = TZ_FIXED;
                p->tz_minutes = clampi(v, -14 * 60, 14 * 60);
            }
            else
                p->tz_mode = TZ_AUTO;
        }
        else if (KEY("alarms"))
        {
            /* the list in the file replaces the built-in samples (it may be empty: the user deleted them all) */
            if (!alarms_seen)
            {
                p->nalarm = 0;
                alarms_seen = 1;
            }
            in_alarms = 1;
        }
        else if (KEY("alarm") && in_alarms && p->nalarm < PREF_MAX_ALARMS)
        {
            /* HH:MM on label */
            int h = -1, m = -1, on = 0, k = 0;
            if (is_digit(val[k]))
            {
                h = 0;
                while (is_digit(val[k]) && h < 100) h = h * 10 + (val[k++] - '0');
            }
            if (h >= 0 && val[k] == ':' && is_digit(val[k + 1]))
            {
                ++k;
                m = 0;
                while (is_digit(val[k]) && m < 100) m = m * 10 + (val[k++] - '0');
            }
            if (h >= 0 && h <= 23 && m >= 0 && m <= 59 && val[k] == ' ' && (val[k + 1] == '0' || val[k + 1] == '1'))
            {
                on = val[k + 1] == '1';
                k += 2;
                if (val[k] == ' ') ++k;
                AlarmRec& a = p->alarm[p->nalarm++];
                a.h = h;
                a.m = m;
                a.on = on;
                int o = 0;
                for (; val[k] && o < PREF_LBL_MAX; ++k)
                    if ((unsigned char)val[k] >= 32 && (unsigned char)val[k] < 127) a.label[o++] = val[k];
                a.label[o] = 0;
            }
        }
#undef KEY
    }
}

/* ---- time zones ---- */
int tz_zone_minutes(int idx) { return idx >= 1 && idx < TZ_COUNT ? k_zone[idx - 1].minutes : 0; }
const char* tz_zone_name(int idx) { return idx >= 1 && idx < TZ_COUNT ? k_zone[idx - 1].name : "Ikuti sistem"; }

int tz_zone_index(int mode, int minutes)
{
    if (mode != TZ_FIXED) return 0;
    for (int i = 1; i < TZ_COUNT; ++i)
        if (k_zone[i - 1].minutes == minutes) return i;
    return 0;
}

int tz_system_minutes()
{
    if (s_tz_applied) return s_sys_tz;
    PlatSysInfo si;
    plat_sysinfo(&si);
    return si.tz_minutes;
}

void tz_apply()
{
    if (g_prefs.tz_mode == TZ_FIXED)
    {
        if (!s_tz_applied)
        {
            s_sys_tz = tz_system_minutes();
            s_tz_applied = 1;
        }
        plat_set_tz_minutes(g_prefs.tz_minutes);
    }
    else if (s_tz_applied)
    {
        s_tz_applied = 0;
        plat_set_tz_minutes(s_sys_tz);
    }
}

/* ---- loading / saving ---- */
void prefs_load()
{
    prefs_defaults(&g_prefs);
    char* buf = (char*)plat_alloc(FILE_CAP);
    s_last_len = -1;
    s_dirty = 0;
    if (buf)
    {
        int n = plat_prefs_read(buf, FILE_CAP);
        if (n > 0)
        {
            prefs_parse(buf, &g_prefs);
            for (int i = 0; i < n && i < FILE_CAP - 1; ++i) s_last[i] = buf[i];
            s_last_len = n;
        }
        plat_free(buf);
    }
    tz_apply();
}

void prefs_apply()
{
    comp_set_light(!g_prefs.dark);
    comp_set_brightness(g_prefs.brightness);
    wallpaper_select(g_prefs.wallpaper);
}

void prefs_changed(uint32_t now)
{
    s_dirty = 1;
    s_dirty_t = now;
}

int prefs_dirty() { return s_dirty; }
unsigned prefs_writes() { return s_writes; }
unsigned prefs_write_failures() { return s_failures; }

static void save_now(uint32_t now)
{
    char* buf = (char*)plat_alloc(FILE_CAP);
    if (!buf)
    {
        s_retry_t = now;
        return;
    }
    int n = prefs_serialize(g_prefs, buf, FILE_CAP);
    int same = n == s_last_len;
    for (int i = 0; same && i < n; ++i)
        if (buf[i] != s_last[i]) same = 0;
    if (same)
    {
        s_dirty = 0;
        plat_free(buf);
        return;
    }
    if (plat_prefs_write(buf, n) == 0)
    {
        for (int i = 0; i < n && i < FILE_CAP - 1; ++i) s_last[i] = buf[i];
        s_last_len = n;
        s_dirty = 0;
        ++s_writes;
    }
    else
    {
        ++s_failures;                 /* disk full, read-only or no permission: the settings still work, they just are not kept */
        s_retry_t = now + RETRY_MS;
        s_dirty_t = s_retry_t - SAVE_DELAY_MS;
    }
    plat_free(buf);
}

void prefs_tick(uint32_t now)
{
    if (!s_dirty) return;
    if ((int32_t)(now - s_dirty_t) < SAVE_DELAY_MS) return;
    save_now(now);
}

void prefs_flush()
{
    if (s_dirty) save_now(plat_millis());
}

}   // namespace gui
