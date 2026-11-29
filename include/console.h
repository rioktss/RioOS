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

#ifndef RIOOS_CONSOLE_H
#define RIOOS_CONSOLE_H

#include "types.h"

/* Framebuffer text terminal (VT100 subset, 16 colours, scrollback).
   Every byte written through uart_putc() is mirrored here once the console
   is active, so the QEMU window shows exactly what the serial shell shows. */

/* Take over the framebuffer; returns 0 on success, -1 if no pixel surface. */
int console_start();
/* Start the text model without drawing it (the GUI owns the screen; the Terminal app reads the cells). Works without a
   display. console_active() is true from here on, so uart_putc() keeps feeding the model. */
int console_start_headless(int cols, int rows);
/* Switch between "drawn on the frame buffer" and "model only". Attaching resizes the model to the frame buffer geometry,
   clears the screen and repaints it; detaching leaves the pixels alone (the GUI paints over them). */
int console_attach_display();
void console_detach_display();
int console_display_attached();
/* Change the text geometry (cells). The cursor line stays visible; 0 on success. */
int console_resize(int cols, int rows);
/* The geometry the console has when it owns the whole frame buffer. */
void console_fb_geometry(int* cols, int* rows);
/* Read access for the Terminal app: bumps whenever a cell, the cursor, the geometry or the scroll position changed. */
uint32_t console_generation();
/* (attribute << 8 | character) of the cell at a screen position, scrollback applied; blank outside the screen */
uint16_t console_cell_at(int row, int col);
/* cursor position; returns 1 when the cursor is shown (visible and not scrolled back) */
int console_cursor_info(int* row, int* col);
int console_active();
void console_putc(char c);
void console_write(const char* text);
/* Draw anything that changed since the last flush (cheap when idle). */
void console_flush();
/* Positive lines = scroll back into history, negative = toward the newest. */
void console_scroll_lines(int lines);
void console_scroll_pages(int pages);
/* Jump back to the live screen (called on key input and on new output). */
void console_snap_to_bottom();
int console_scroll_offset();

/* Geometry / state, for diagnostics and tests. */
int console_columns();
int console_rows();
int console_scrollback_lines();

/* Draw text on the framebuffer only (never sent to the UART) using ANSI
   palette colour 0..7 for the foreground, optionally bold/bright. */
void console_write_attr(const char* text, int fg, int bold);

#ifdef HOST_TEST
uint16_t console_test_cell(int row, int col);
void console_test_cursor(int* row, int* col);
void console_test_reset();
#endif

#endif
