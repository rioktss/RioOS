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
 * Facts the screens show: clock, Indonesian date, battery. The battery is simulated like in the reference page when the browser
 * has no battery API: it starts at 75..89 %, and every 5 seconds it moves by one percent with a probability of one in four,
 * staying between 42 and 100 %.
 */

namespace gui {

Info g_info;
Scene g_scene;

namespace
{
const char* const k_weekday[7] = {"Minggu", "Senin", "Selasa", "Rabu", "Kamis", "Jumat", "Sabtu"};
const char* const k_month[12] = {"Jan", "Feb", "Mar", "Apr", "Mei", "Jun", "Jul", "Agu", "Sep", "Okt", "Nov", "Des"};

uint32_t g_last_batt_step;
uint32_t g_batt_t0;
int g_batt_from_q8;
int g_batt_to_q8;
int g_batt_anim;
int g_last_minute = -1;
int g_last_day = -1;

int clamp_level(int v) { return clampi(v, 42, 100); }

void set_pct()
{
    g_info.pct[0] = 0;
    ui_append_int(g_info.pct, (int)sizeof(g_info.pct), g_info.batt, 0);
    ui_append(g_info.pct, (int)sizeof(g_info.pct), "%");
}

void set_time_text(const PlatTime& t)
{
    g_info.time[0] = 0;
    ui_append_int(g_info.time, (int)sizeof(g_info.time), t.hour, 2);
    ui_append(g_info.time, (int)sizeof(g_info.time), ":");
    ui_append_int(g_info.time, (int)sizeof(g_info.time), t.minute, 2);
    g_info.date[0] = 0;
    int wd = clampi(t.weekday, 0, 6);
    int mo = clampi(t.month - 1, 0, 11);
    ui_append(g_info.date, (int)sizeof(g_info.date), k_weekday[wd]);
    ui_append(g_info.date, (int)sizeof(g_info.date), ", ");
    ui_append_int(g_info.date, (int)sizeof(g_info.date), t.day, 0);
    ui_append(g_info.date, (int)sizeof(g_info.date), " ");
    ui_append(g_info.date, (int)sizeof(g_info.date), k_month[mo]);
    ui_append(g_info.date, (int)sizeof(g_info.date), " ");
    ui_append_int(g_info.date, (int)sizeof(g_info.date), t.year, 0);
}
}   // namespace

void scene_reset(Scene* s)
{
    char* p = (char*)s;
    for (unsigned i = 0; i < sizeof(Scene); ++i) p[i] = 0;
    s->logo_scale = Q16_ONE;
    s->logo_op = Q16_ONE;
    s->home_scale = Q16_ONE;
    s->home_op = 255;
    s->grid_op = s->dock_op = 255;
    s->dock_scale = Q16_ONE;
    for (int i = 0; i < NUM_ICONS; ++i)
    {
        s->icon_op[i] = 255;
        s->icon_scale[i] = Q16_ONE;
    }
    s->app.sx = s->app.sy = Q16_ONE;
    s->app.op = Q16_ONE;
    s->nav_op = 255;
    s->lock_op = 255;
}

void state_init(uint32_t now)
{
    PlatTime t;
    plat_time(&t);
    set_time_text(t);
    g_last_minute = t.minute;
    g_last_day = t.day;
    g_info.batt = 75 + (int)(plat_random() % 15u);
    g_info.batt_draw = g_info.batt * 256;
    g_batt_to_q8 = g_info.batt_draw;
    g_batt_from_q8 = g_info.batt_draw;
    g_batt_anim = 0;
    g_last_batt_step = now;
    set_pct();
}

int state_update(uint32_t now)
{
    int changed = 0;
    PlatTime t;
    plat_time(&t);
    if (t.minute != g_last_minute || t.day != g_last_day)
    {
        g_last_minute = t.minute;
        g_last_day = t.day;
        set_time_text(t);
        changed |= 1;
    }
    if ((uint32_t)(now - g_last_batt_step) >= 5000u)
    {
        g_last_batt_step += 5000u;
        if ((uint32_t)(now - g_last_batt_step) >= 5000u) g_last_batt_step = now;
        if ((plat_random() & 3u) == 0)
        {
            int nl = clamp_level(g_info.batt + ((plat_random() & 1u) ? 1 : -1));
            if (nl != g_info.batt)
            {
                g_batt_from_q8 = g_info.batt_draw;
                g_info.batt = nl;
                g_batt_to_q8 = nl * 256;
                g_batt_t0 = now;
                g_batt_anim = 1;
                set_pct();
                changed |= 2;
            }
        }
    }
    if (g_batt_anim)
    {
        /* width .55s cubic-bezier(.22,1,.36,1) */
        int p = (int)(((now - g_batt_t0) * 65536u) / 550u);
        if (p >= 65536 || (int)(now - g_batt_t0) < 0)
        {
            g_info.batt_draw = g_batt_to_q8;
            g_batt_anim = 0;
        }
        else
        {
            int e = ease_apply(EASE_OUT, p);
            g_info.batt_draw = lerp_q16(g_batt_from_q8, g_batt_to_q8, e);
        }
        changed |= 2;
    }
    return changed;
}

int app_battery_percent() { return g_info.batt; }

}   // namespace gui
