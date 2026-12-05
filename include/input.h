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

#ifndef RIOOS_INPUT_H
#define RIOOS_INPUT_H

#include "types.h"

/*
 * The single input dispatcher.
 *
 *   virtio-input (keyboard / tablet / mouse) ─┐
 *   USB HID (keyboard / pointing devices)  ───┼─> input_pump() ─> shell key queue      (text modes)
 *   UART                                      │                └> InputSink callbacks (GUI mode)
 *
 * input_pump() is the only reader of virtio_input_poll() and usb_try_get_key(). Every consumer (the shell, a user
 * program reading the console, the GUI) goes through it, so two readers can never steal each other's events.
 * UART bytes are not touched here: serial input always reaches the shell directly.
 */

/* key codes beyond ASCII (identical on virtio-input and USB keyboards) */
#define INPUT_KEY_UP        0x80
#define INPUT_KEY_DOWN      0x81
#define INPUT_KEY_LEFT      0x82
#define INPUT_KEY_RIGHT     0x83
#define INPUT_KEY_PGUP      0x84
#define INPUT_KEY_PGDN      0x85
#define INPUT_KEY_HOME      0x86
#define INPUT_KEY_END       0x87
#define INPUT_KEY_DELETE    0x88
/* display mode hotkeys, produced by the drivers: Ctrl+Alt+F1 (or Ctrl+Shift+F1) and Ctrl+Alt+F2 (or Ctrl+Shift+F2) */
#define INPUT_KEY_VT_TERMINAL 0xA1
#define INPUT_KEY_VT_GUI      0xA2

/* where keyboard / pointer / wheel events go instead of the shell (GUI mode); a null member drops that kind of event */
struct InputSink
{
    void (*key)(int key);                         /* 0..255, see above */
    void (*pointer)(int x, int y, int pressed);   /* x, y normalised to 0..32767 */
    void (*scroll)(int delta);                    /* > 0 = wheel up */
};

/* route events to the sink (GUI mode); 0 sends them to the shell again. Queued shell keys are dropped on a change. */
void input_set_sink(const InputSink* sink);
int input_sink_active();

/* Read every pending device event and route it. Cheap when nothing happened. Returns the number of events handled. */
int input_pump();

/* shell side: a key typed on a keyboard waits (after input_pump) / take it */
int input_key_pending();
int input_key_pop(char* out);
/* Ctrl+C / Ctrl+Z while a command runs: keys for which filter() returns non-zero are consumed, the rest stay queued in order */
void input_key_filter(int (*filter)(int));

/* the last mode hotkey pressed (INPUT_KEY_VT_*), 0 when none; reading clears it */
int input_take_hotkey();

/* drop queued keys and the pending hotkey */
void input_flush();

/* diagnostics */
struct InputStats
{
    uint32_t keys, pointer, scroll, hotkeys, dropped_keys;
};
void input_get_stats(InputStats* out);

#endif
