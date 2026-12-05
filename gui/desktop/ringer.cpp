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
 * The screen of a ringing alarm or timer. It sits above every other layer (lock screen, loading, applications), dims what is below
 * it, shows the time and the label in front of a pulsing circle and has two buttons: "Tunda 5 mnt" (snooze, alarms only) and
 * "Berhenti". The sound is started with the screen and stopped with it. Enter / Space / Esc stop, S / Tab / Down snooze. Nobody
 * answering for a minute silences it (the alarm counts as missed).
 */

namespace gui {

namespace
{
const int FADE_IN_MS = 220;
const int FADE_OUT_MS = 160;
const int TIMEOUT_MS = 60000;
const int PULSE_MS = 1500;

struct Ring
{
    int active;
    int kind;
    int closing;
    int snoozed;
    int timed_out;
    uint32_t t0, t_close;
    int press;
    int serial;
    char time[12];
    char label[PREF_LBL_MAX + 8];
} R;

unsigned s_starts;

const Color C_ACCENT = 0xFFA8C7FAu;
const Color C_ON_ACCENT = 0xFF062E6Fu;

Rect btn_box_q6(int btn)
{
    /* css 720 x 1080: two 300 x 96 pills at y = 860 (an alarm), or one centred (a timer) */
    int x = R.kind == RING_ALARM ? (btn == 1 ? 48 : 372) : 210;
    return rect_make(C6(x), C6(860), C6(300), C6(96));
}

int circle_cx() { return C6(360); }
int circle_cy() { return C6(400); }
}   // namespace

void ringer_init()
{
    char* p = (char*)&R;
    for (unsigned i = 0; i < sizeof(R); ++i) p[i] = 0;
}

unsigned ringer_starts() { return s_starts; }
int ringer_active() { return R.active; }

int ringer_start(int kind, const char* time_text, const char* label, uint32_t now)
{
    if (R.active && !R.closing) return 0;
    R.active = 1;
    R.closing = 0;
    R.snoozed = R.timed_out = 0;
    R.kind = kind == RING_TIMER ? RING_TIMER : RING_ALARM;
    R.t0 = now;
    R.press = 0;
    ++R.serial;
    R.time[0] = 0;
    ui_copy(R.time, (int)sizeof(R.time), time_text ? time_text : "");
    R.label[0] = 0;
    ui_copy(R.label, (int)sizeof(R.label), label && label[0] ? label : (R.kind == RING_ALARM ? "Alarm" : "Timer selesai"));
    ++s_starts;
    sound_play(R.kind == RING_ALARM ? SOUND_ALARM : SOUND_TIMER, g_prefs.vol_alarm, 1);
    g_scene.ring_op = 1;
    return 1;
}

static void finish(uint32_t now, int snooze, int timed_out)
{
    if (!R.active || R.closing) return;
    R.closing = 1;
    R.snoozed = snooze;
    R.timed_out = timed_out;
    R.t_close = now;
    R.press = 0;
    ++R.serial;
    sound_stop(SOUND_NONE);
    clock_ring_closed(R.kind, snooze, timed_out);
}

void ringer_reset()
{
    if (R.active) sound_stop(SOUND_NONE);
    ringer_init();
    g_scene.ring_op = 0;
}

int ringer_button_at(int vx, int vy)
{
    if (!R.active || R.closing) return 0;
    for (int b = 1; b <= 2; ++b)
    {
        if (R.kind == RING_TIMER && b == 1) continue;
        Rect r = btn_box_q6(b);
        if (ui_hit(ui_rect_q6(r.x, r.y, r.w, r.h), vx, vy)) return b;
    }
    return 0;
}

void ringer_press(int btn)
{
    if (R.press != btn)
    {
        R.press = btn;
        ++R.serial;
    }
}

void ringer_release(int btn, uint32_t now)
{
    if (btn == 1 && R.kind == RING_ALARM)
        finish(now, 1, 0);
    else if (btn == 2)
        finish(now, 0, 0);
}

void ringer_key(int key, uint32_t now)
{
    if (!R.active || R.closing) return;
    if (key == KEY_ENTER || key == ' ' || key == KEY_ESC)
        finish(now, 0, 0);
    else if ((key == 's' || key == 'S' || key == KEY_TAB || key == KEY_DOWN) && R.kind == RING_ALARM)
        finish(now, 1, 0);
}

void ringer_update(uint32_t now)
{
    Scene& sc = g_scene;
    if (!R.active)
    {
        sc.ring_op = 0;
        return;
    }
    if (!R.closing && (int32_t)(now - R.t0) >= TIMEOUT_MS) finish(now, 0, 1);
    int op;
    if (R.closing)
    {
        int el = (int)(now - R.t_close);
        if (el >= FADE_OUT_MS)
        {
            R.active = 0;
            sc.ring_op = 0;
            sc.ring_press = 0;
            return;
        }
        op = 255 - 255 * el / FADE_OUT_MS;
    }
    else
    {
        int el = (int)(now - R.t0);
        op = el >= FADE_IN_MS ? 255 : 255 * el / FADE_IN_MS;
    }
    sc.ring_op = clampi(op, 1, 255);
    int ph = (int)((now - R.t0) % (uint32_t)PULSE_MS);
    sc.ring_pulse = ph * 32 / PULSE_MS;
    sc.ring_press = R.press;
    sc.ring_serial = R.serial;
}

int ringer_busy() { return R.active; }

Rect ringer_pulse_rect()
{
    int r = C6(160);
    return ui_rect_q6(circle_cx() - r, circle_cy() - r, 2 * r, 2 * r);
}

void draw_ringer(Surface& d, const Rect& clip, const Scene& sc)
{
    if (sc.ring_op <= 0 || !R.active) return;
    uint32_t op = (uint32_t)clampi(sc.ring_op, 0, 255);
    ui_fill(d, &clip, 0, 0, q6(GUI_VIEW_W), q6(GUI_VIEW_H), 0, color_scale(rgba(8, 10, 12, 250), op));

    /* the pulsing circle: a soft ring grows and fades, a steady disc sits inside */
    int cx = circle_cx(), cy = circle_cy();
    int pulse = clampi(sc.ring_pulse, 0, 31);
    int grow = C6(92) + C6(62) * pulse / 31;
    uint32_t fade = (uint32_t)(255 - pulse * 255 / 31);
    ui_circle(d, &clip, cx, cy, grow, color_scale(rgba(168, 199, 250, 64), fade * op / 255u));
    ui_circle(d, &clip, cx, cy, C6(92), color_scale(rgba(168, 199, 250, 46), op));
    ui_circle(d, &clip, cx, cy, C6(66), color_scale(C_ACCENT, op));
    ui_icon_center(d, &clip, R.kind == RING_ALARM ? I_ALARM_24 : I_TIMER_OUTLINE_24, cx, cy, color_scale(C_ON_ACCENT, op));

    ui_text_center(d, &clip, F500_20, FF_ROBOTO, 0, q6(GUI_VIEW_W), C6(214), 0, R.kind == RING_ALARM ? "ALARM" : "TIMER", color_scale(C_ACCENT, op), C6(2));
    ui_text_center(d, &clip, F700_90, FF_ROBOTO, 0, q6(GUI_VIEW_W), C6(540), 0, R.time, color_scale(rgb(255, 255, 255), op));
    int lw = ui_text_width(F400_26, R.label);
    int lx = (q6(GUI_VIEW_W) - lw) / 2;
    if (lw > C6(600)) lx = C6(60);
    ui_text_fit(d, &clip, F400_26, FF_ROBOTO, lx, C6(660), 0, C6(600), R.label, color_scale(rgb(196, 199, 197), op));
    if (!sound_present())
        ui_text_center(d, &clip, F400_14, FF_ROBOTO, 0, q6(GUI_VIEW_W), C6(752), 0, "Mesin ini tidak punya perangkat suara", color_scale(rgb(138, 145, 143), op));

    for (int b = 1; b <= 2; ++b)
    {
        if (R.kind == RING_TIMER && b == 1) continue;
        Rect r = btn_box_q6(b);
        int pressed = sc.ring_press == b;
        int w = r.w, h = r.h, x = r.x, y = r.y;
        if (pressed)
        {
            int nw = w * 94 / 100, nh = h * 94 / 100;
            x += (w - nw) / 2;
            y += (h - nh) / 2;
            w = nw;
            h = nh;
        }
        Color bg, fg;
        if (b == 2)
        {
            bg = pressed ? rgb(200, 220, 252) : C_ACCENT;
            fg = C_ON_ACCENT;
        }
        else
        {
            bg = pressed ? rgbp(255, 255, 255, 26) : rgbp(255, 255, 255, 14);
            fg = rgb(255, 255, 255);
        }
        ui_fill(d, &clip, x, y, w, h, h / 2, color_scale(bg, op));
        const char* txt = b == 2 ? "Berhenti" : "Tunda 5 mnt";
        int tw = ui_text_width(F500_20, txt);
        int top = y + (h - ui_line_height(F500_20, FF_ROBOTO)) / 2;
        ui_text(d, &clip, F500_20, FF_ROBOTO, x + (w - tw) / 2, top, 0, txt, color_scale(fg, op));
    }
}

}   // namespace gui
