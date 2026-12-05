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

#ifndef INTERRUPT_H
#define INTERRUPT_H

#include "types.h"
#include "exception_frame.h"

void interrupt_init();
void interrupt_enable();
void interrupt_disable();
uint64_t interrupt_count();
uint32_t interrupt_last_irq();

/* P0: IRQ statistics and staged timer-IRQ control (additive). */
struct InterruptStats
{
    uint64_t total;        /* real IRQs acknowledged and EOI'd        */
    uint64_t timer;        /* PPI 30 deliveries                       */
    uint64_t spurious;     /* IAR returned 1020..1023 (no EOI sent)   */
    uint64_t unhandled;    /* valid IRQ ID with no handler            */
    uint64_t nested;       /* dispatch entered while already inside   */
    uint32_t last_irq;
    uint32_t max_depth;
};

void interrupt_get_stats(InterruptStats* out);
int interrupt_cpu_irq_enabled();
int interrupt_in_irq();                 /* non-zero while an interrupt handler runs (the GUI pump must not run there) */
/* Low-power wait for the next event (wfi when the periodic tick is running). */
void interrupt_idle();
/* 1 when sleeping in wfi is safe: the periodic timer runs at 50 Hz or more and its PPI is enabled at the GIC (so a stopped or
   slowed tick from `irq` experiments can never leave the CPU asleep for good or make the shell sluggish). */
int interrupt_tick_alive();
/* Input just arrived: keep polling instead of sleeping for `ms` more milliseconds. The UART delivers a pasted line one byte at a time
   (the next byte only after the guest read the previous one), so sleeping a tick after each byte would make a paste 10 ms per character. */
void interrupt_idle_hold(uint32_t ms);
int interrupt_idle_held();      /* 1 while such a hold is active */

/* Unmask/mask only the timer PPI at the GIC distributor (CPU I-bit is
   controlled separately by interrupt_enable()/interrupt_disable()). */
void interrupt_timer_line_enable();
void interrupt_timer_line_disable();

extern "C" void interrupt_dispatch(ExceptionFrame* frame);
extern "C" void interrupt_exception(uint64_t esr,
                                     uint64_t elr,
                                     uint64_t far,
                                     uint64_t spsr);

#endif
