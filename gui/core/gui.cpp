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
 * GUI entry points used by the kernel's display mode manager (gui/gui.h): start / stop, one frame, input.
 *
 * One frame (gui_frame): queued input -> gestures, clock and battery, screen manager (every animation of the shell), application
 * transition, application tick / repaint, compositor (only the changed rectangles are painted and presented). Nothing blocks and
 * nothing waits for the display.
 */

namespace gui {

namespace
{
int g_active;
int g_backdrop;
char g_err[120];
uint32_t g_now;

void set_error(const char* a, const char* b)
{
    g_err[0] = 0;
    ui_append(g_err, (int)sizeof(g_err), a);
    if (b) ui_append(g_err, (int)sizeof(g_err), b);
}

void teardown()
{
    prefs_flush();                      /* the settings reach the disk before anything is freed */
    doom_app_shutdown();
    browser_app_shutdown();
    ringer_reset();
    sound_shutdown();
    comp_shutdown();
    wallpaper_free();
    lock_free();
    loading_free();
    assets_shutdown();
}
}   // namespace

const char* gui_error() { return g_err; }
int gui_active() { return g_active; }
uint32_t gui_now() { return g_now; }
void app_set_backdrop(int level) { g_backdrop = clampi(level, 0, 255); }

int gui_start()
{
    if (g_active) return 0;
    g_err[0] = 0;
    if (assets_init() != 0)
    {
        set_error("assets: ", assets_error());
        return -1;
    }
    if (comp_init() != 0)
    {
        set_error("no frame buffer or not enough memory for the GUI surfaces", 0);
        assets_shutdown();
        return -1;
    }
    prefs_load();                       /* settings and alarms from the disk (defaults when there is no file) */
    sound_init();
    prefs_apply();                      /* dark mode, brightness, wallpaper */
    if (lock_prepare() != 0)
    {
        set_error("not enough memory for the lock screen", 0);
        teardown();
        return -1;
    }
    uint32_t now = plat_millis();
    g_now = now;
    state_init(now);
    launcher_init();
    manager_init(now);
    event_init();
    osk_init();
    ringer_init();
    clock_service_init(now);
    g_backdrop = 0;
    g_active = 1;
    comp_force_full();
    return 0;
}

void gui_stop()
{
    if (!g_active) return;
    events_reset();
    ringer_reset();
    launcher_force_close();
    g_active = 0;
    teardown();
}

int gui_frame()
{
    if (!g_active) return 0;
    uint32_t now = plat_millis();
    g_now = now;
    event_frame(now);
    prefs_tick(now);
    clock_service_tick(now);            /* alarms and the timer, also with the Clock window closed */
    ringer_update(now);
    sound_tick(now);
    int ch = state_update(now);
    if (ch)
    {
        manager_info_changed();
        if (ch & 1)
            comp_invalidate_all();
        else
        {
            /* the battery level changes: only the two status bars repaint */
            comp_invalidate(status_row_rect(0, C6(44)));
            comp_invalidate(status_row_rect(C6(10) + g_scene.lock_ty, C6(18)));
        }
    }
    manager_update(now);
    launcher_update(now);
    osk_update(now);
    int painted = launcher_tick(now);
    if (manager_screen() < 3) g_backdrop = 0;
    g_scene.nav_dim = g_backdrop;
    comp_frame();
    return (manager_busy(now) || launcher_busy(now) || osk_busy(now) || event_busy() || ringer_busy() || sound_stream_open() || painted || comp_dirty()) ? 1 : 0;
}

void gui_input_pointer(int raw_x, int raw_y, int pressed)
{
    if (g_active) event_push_pointer(raw_x, raw_y, pressed, plat_millis());
}

void gui_input_scroll(int delta)
{
    if (g_active) event_push_scroll(delta, plat_millis());
}

void gui_input_key(int key)
{
    if (g_active) event_push_key(key, plat_millis());
}

void gui_lock()
{
    if (g_active) manager_lock_phone(plat_millis());
}

int gui_screen_state() { return g_active ? manager_screen() : 0; }

}   // namespace gui
