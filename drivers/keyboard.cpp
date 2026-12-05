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

#include "keyboard.h"
#include "uart.h"
#include "virtio_input.h"
#include "console.h"
#include "interrupt.h"
#include "input.h"

/* Keys typed into the shell by something other than a device (the GUI Terminal app). They are served before anything
   else, in order, exactly like keys from the keyboard. */
#define KEY_INJECT_SIZE 64U
static uint8_t inject_ring[KEY_INJECT_SIZE];
static uint32_t inject_head = 0, inject_tail = 0;

void keyboard_init()
{
    inject_head = inject_tail = 0;
    virtio_input_init();
    uart_puts("Keyboard initialized (UART + VirtIO input when available).\r\n");
}

void keyboard_inject(int key)
{
    uint32_t next = (inject_head + 1U) % KEY_INJECT_SIZE;
    if (next == inject_tail) return;        /* full: drop, like a keyboard buffer */
    inject_ring[inject_head] = (uint8_t)key;
    inject_head = next;
}

static int inject_pop(char* out)
{
    if (inject_head == inject_tail) return 0;
    *out = (char)inject_ring[inject_tail];
    inject_tail = (inject_tail + 1U) % KEY_INJECT_SIZE;
    return 1;
}

void keyboard_poll_job_keys(int (*filter)(int))
{
    if (!filter) return;
    input_pump();
    uint32_t n = (inject_head + KEY_INJECT_SIZE - inject_tail) % KEY_INJECT_SIZE;
    for (; n > 0; --n)                  /* rotate the injected keys once (order kept, filtered keys dropped) */
    {
        uint8_t c = inject_ring[inject_tail];
        inject_tail = (inject_tail + 1U) % KEY_INJECT_SIZE;
        if (filter(c)) continue;
        inject_ring[inject_head] = c;
        inject_head = (inject_head + 1U) % KEY_INJECT_SIZE;
    }
    input_key_filter(filter);
}

int keyboard_try_getc(char* out)
{
    if (!out) return 0;
    if (inject_pop(out)) return 1;
    input_pump();                       /* the one reader of virtio-input and USB; in GUI mode it feeds the GUI instead */
    if (input_key_pop(out)) return 1;
    int c = uart_try_getc();
    if (c >= 0) { console_snap_to_bottom(); *out = (char)c; return 1; }
    console_flush(); /* idle: make sure pending output is on screen */
    return 0;
}

int keyboard_has_data()
{
    if (inject_head != inject_tail) return 1;
    input_pump();
    if (input_key_pending()) return 1;
    return uart_has_data();
}

char keyboard_getc()
{
    char c;
    while (!keyboard_try_getc(&c)) interrupt_idle();
    return c;
}
