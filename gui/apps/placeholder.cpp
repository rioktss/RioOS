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
 * The four placeholder windows of the RioOS V3 page (#app1 .. #app4): Calculator, Music, Gallery and Setting. Each one is just a
 * 50px header (title, an "X" that closes the window) and a line of text, on the #1a1a1a window background.
 */

namespace gui {

namespace
{
const char* s_title;
const char* s_text;
int s_press;

Rect close_rect()
{
    /* the span with the "X": 24px text, 20px padding at the right of the header */
    int w = ui_text_width(F400_24, "X", 0);
    int lh = ui_line_height(F400_24, FF_ROBOTO);
    int x = C6(720 - 20) - w, y = (C6(50) - lh) / 2;
    return ui_rect_q6(x - C6(6), y - C6(6), w + C6(12), lh + C6(12));
}

void set(const char* title, const char* text)
{
    s_title = title;
    s_text = text;
    s_press = 0;
}

void paint(Surface& win, const Rect& clip)
{
    fill_rect(win, clip, rgb(26, 26, 26), 0);
    /* .app-header: rgba(0,0,0,.3), border-bottom 1px rgba(255,255,255,.1) */
    ui_fill(win, &clip, 0, 0, C6(720), C6(50), 0, rgbp(0, 0, 0, 30));
    ui_fill(win, &clip, 0, C6(49), C6(720), C6(1), 0, rgbp(255, 255, 255, 10));
    int lh16 = ui_line_height(F400_16, FF_ROBOTO), lh24 = ui_line_height(F400_24, FF_ROBOTO);
    if (s_title) ui_text(win, &clip, F400_16, FF_ROBOTO, C6(20), (C6(50) - lh16) / 2, lh16, s_title, rgb(255, 255, 255), 0);
    int xw = ui_text_width(F400_24, "X", 0);
    ui_text(win, &clip, F400_24, FF_ROBOTO, C6(720 - 20) - xw, (C6(50) - lh24) / 2, lh24, "X", rgb(255, 255, 255), 0);
    if (s_text) ui_text(win, &clip, F400_16, FF_ROBOTO, C6(20), C6(50 + 20), lh16, s_text, rgb(255, 255, 255), 0);
}

int event(const Event& e)
{
    Rect r = close_rect();
    switch (e.type)
    {
    case EV_POINTER_DOWN:
        s_press = rect_contains(r, e.x, e.y);
        return s_press;
    case EV_POINTER_UP:
        if (s_press && rect_contains(r, e.x, e.y)) app_request_close();
        s_press = 0;
        return 1;
    case EV_POINTER_CANCEL:
        s_press = 0;
        return 1;
    default:
        return 0;
    }
}

int tick(uint32_t) { return 0; }
void close_app() {}

void open_calc() { set("Calculator", "Isi Kalkulator"); }
void open_music() { set("Music", "Isi Music"); }
void open_gallery() { set("Gallery", "Isi Gallery"); }
void open_setting() { set("Setting", "Isi Setting"); }
}   // namespace

const App app_placeholder_calc = {"Calculator", open_calc, close_app, paint, event, tick};
const App app_placeholder_music = {"Music", open_music, close_app, paint, event, tick};
const App app_placeholder_gallery = {"Gallery", open_gallery, close_app, paint, event, tick};
const App app_placeholder_setting = {"Setting", open_setting, close_app, paint, event, tick};

}   // namespace gui
