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

#ifndef IDLE_HOOK_H
#define IDLE_HOOK_H

/*
 * The pump hook. Long shell commands (network waits, long listings, sleep) call pump_hook_run() from their loops so the screen keeps
 * moving: kernel/display_mode.cpp installs display_idle() here at boot (it polls input and runs one rate limited GUI frame, only on
 * the shell thread, never from an interrupt and never recursively). Lower layers (drivers, the network stack) call this inline
 * function instead of display_idle() so that they need no dependency on the display code - host tests simply never install a hook.
 * Call it only where the caller's own state is consistent (between two characters, before a poll), never in the middle of a
 * half built virtqueue request.
 */
typedef void (*PumpHookFn)();

inline PumpHookFn g_pump_hook_fn = 0;

inline void pump_hook_set(PumpHookFn fn) { g_pump_hook_fn = fn; }
inline void pump_hook_run() { if (g_pump_hook_fn) g_pump_hook_fn(); }

#endif
