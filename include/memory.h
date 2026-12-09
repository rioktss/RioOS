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

#ifndef MEMORY_H
#define MEMORY_H

#include "types.h"

void memory_init();

void* kmalloc(uint64_t size);
void kfree(void* ptr);
void* kcalloc(uint64_t count, uint64_t size);
void* krealloc(void* ptr, uint64_t size);
uint64_t heap_alloc_count();
uint64_t heap_free_count();

uint64_t memory_total();
uint64_t heap_total();
uint64_t heap_used();
uint64_t heap_free();

/* The RAM the kernel is built for: QEMU "virt" with -m 256M (the run scripts and the tests pass it). The Doom port embeds a 29 MB WAD in the
   kernel image, which is loaded into RAM too; 128 MiB no longer left room for the game. */
#define RIOOS_RAM_START 0x40000000ULL
#define RIOOS_RAM_SIZE (256ULL * 1024ULL * 1024ULL)

#endif