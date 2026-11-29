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

#ifndef RIOOS_GUI_UI_H
#define RIOOS_GUI_UI_H

#include "gui/gui.h"
#include "gui/font.h"
#include "gui/assets.h"

/*
 * Small immediate-mode UI toolkit for apps and the desktop: CSS-like text placement, shapes, icons, a scroller with
 * fling physics and a one line text field. All geometry is Q6 viewport pixels unless a name says "px";
 * GUI_L6(css) converts RioOS V3 CSS pixels (720x1080 logical) to Q6 viewport pixels.
 */

namespace gui {

/* ---- text ---- */
enum FontFamily { FF_ROBOTO = 1 };      /* the page's body font (every screen); kept as a parameter for the callers */
/* "normal" CSS line height (Q6) of a font in the given family */
int ui_line_height(int font_id, int family);
/* baseline (Q6) of a text line whose CSS line box starts at `top` (Q6) and is `line_h` high (Q6, 0 = "normal") */
int ui_baseline(const Font* f, int family, int top, int line_h);
/* draw one line; returns the pen position after the text (Q6) */
int ui_text(Surface& s, const Rect* clip, int font_id, int family, int x, int top, int line_h, const char* str, Color c, int ls = 0);
int ui_text_center(Surface& s, const Rect* clip, int font_id, int family, int box_x, int box_w, int top, int line_h, const char* str, Color c, int ls = 0);
int ui_text_right(Surface& s, const Rect* clip, int font_id, int family, int box_x, int box_w, int top, int line_h, const char* str, Color c, int ls = 0);
int ui_text_width(int font_id, const char* str, int ls = 0);
/* wrapped paragraph; returns the number of lines drawn; line k has its line box at top + k * line_h */
int ui_text_wrap(Surface& s, const Rect* clip, int font_id, int family, int x, int top, int line_h, int max_w, const char* str, Color c, int max_lines);
/* number of lines the paragraph needs */
int ui_text_lines(int font_id, int max_w, const char* str);
/* ellipsized single line */
void ui_text_fit(Surface& s, const Rect* clip, int font_id, int family, int x, int top, int line_h, int max_w, const char* str, Color c);

/* ---- shapes (Q6; r = corner radius) ---- */
void ui_fill(Surface& s, const Rect* clip, int x, int y, int w, int h, int r, Color c);
void ui_fill_vgrad(Surface& s, const Rect* clip, int x, int y, int w, int h, int r, Color top, Color bottom);
void ui_border(Surface& s, const Rect* clip, int x, int y, int w, int h, int r, int bw, Color c);
void ui_circle(Surface& s, const Rect* clip, int cx, int cy, int radius, Color c);
/* CSS box-shadow (not painted under the box itself): blur radius B (Q6) gives sigma B/2 */
void ui_shadow(Surface& s, const Rect* clip, int x, int y, int w, int h, int r, int dx, int dy, int blur, Color c);
/* mdi icon mask (GuiIconId, rendered at the size the generator chose) at integer pixel (px, py) or centred on (cx, cy) in Q6 */
void ui_icon(Surface& s, const Rect* clip, int icon_id, int px, int py, Color c);
void ui_icon_center(Surface& s, const Rect* clip, int icon_id, int cx, int cy, Color c);
/* circle with a letter (contact avatar) */
void ui_avatar(Surface& s, const Rect* clip, int cx, int cy, int radius, Color bg, Color fg, const char* letter, int font_id, int family);
static inline int ui_hit(const Rect& r, int x, int y) { return rect_contains(r, x, y); }
static inline Rect ui_rect_q6(int x, int y, int w, int h) { return rect_make(q6_floor(x), q6_floor(y), q6_ceil(x + w) - q6_floor(x), q6_ceil(y + h) - q6_floor(y)); }

/* ---- strings (the kernel has no printf) ---- */
int ui_len(const char* s);
int ui_append(char* dst, int cap, const char* s);                     /* appends, returns the new length */
int ui_append_int(char* dst, int cap, int value, int min_digits);     /* appends a decimal number, zero padded */
void ui_copy(char* dst, int cap, const char* s);
int ui_eq(const char* a, const char* b);
int ui_contains_ci(const char* hay, const char* needle);              /* case insensitive substring, empty needle matches */

/* ---- scrolling with touch drag, wheel and fling ---- */
struct Scroller
{
    int pos;                /* Q6 offset of the content (0..max) */
    int max;                /* Q6 */
    int vel;                /* Q6 per second (fling) */
    int dragging;
    int start_y;            /* pointer position (px) at the touch */
    int start_pos;
    int last_y;
    uint32_t last_t;
    uint32_t tick_t;
    int moved;              /* the pointer left the tap slop */
    int vel_sample;         /* smoothed pointer velocity, Q6 per second */
};
void scroller_init(Scroller* s);
void scroller_set_max(Scroller* s, int max_q6);                       /* re-clamps pos */
void scroller_down(Scroller* s, int y_px, uint32_t t);
int scroller_move(Scroller* s, int y_px, uint32_t t);                 /* 1 when pos changed */
void scroller_up(Scroller* s, uint32_t t);                            /* starts the fling */
int scroller_wheel(Scroller* s, int notches);                         /* 1 when pos changed; > 0 = towards the start */
int scroller_tick(Scroller* s, uint32_t now);                         /* fling physics; 1 when pos changed */
int scroller_was_drag(const Scroller* s);                             /* the gesture was a scroll, not a tap */

/* ---- one line text field ---- */
struct TextField
{
    char text[160];
    int len, caret, max;
};
void tf_init(TextField* t, int max_len);
void tf_clear(TextField* t);
/* feeds a key (printable ASCII, backspace, delete, arrows, home, end); 1 when the text or caret changed */
int tf_key(TextField* t, int key);
/* x: left edge of the text area, top: css line box top, w: width of the text area (all Q6) */
void tf_paint(const TextField* t, Surface& s, const Rect* clip, int font_id, int family, int x, int top, int line_h, int w, Color color,
              Color ph_color, const char* placeholder, int focus, int caret_on);

}   /* namespace gui */

#endif
