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


#include "bootinfo.h"
#include "memory.h"
#include "types.h"

/* Set by boot.S before any C++ runs: x2 when x1 held RIOS_BOOT_MAGIC, else 0. */
extern "C" uint64_t boot_info_ptr;
uint64_t boot_info_ptr = 0;

#define RAM_BEGIN RIOOS_RAM_START
#define RAM_LIMIT (RIOOS_RAM_START + RIOOS_RAM_SIZE)

static int in_ram(uint64_t base, uint64_t size)
{
    return base >= RAM_BEGIN && base < RAM_LIMIT && size <= RAM_LIMIT - base;
}

const RiosBootInfo* bootinfo_get()
{
    static int checked = 0;
    static const RiosBootInfo* result = 0;
    if (checked) return result;
    checked = 1;

    uint64_t p = boot_info_ptr;
    if (p == 0 || (p & 7ULL) != 0 || !in_ram(p, sizeof(RiosBootInfo))) return 0;
    const RiosBootInfo* b = (const RiosBootInfo*)p;
    if (b->magic != RIOS_BOOT_MAGIC || b->version != RIOS_BOOTINFO_VER || b->size < sizeof(RiosBootInfo)) return 0;
    if (b->check != (b->magic ^ b->ramdisk_base ^ b->ramdisk_size ^ b->reserved_end ^ b->dtb_base)) return 0;
    if (!in_ram(b->reserved_end - 1ULL, 1ULL) || (b->reserved_end & 0xFFFULL) != 0) return 0;
    if (b->ramdisk_size != 0)
    {
        if ((b->ramdisk_size & 511ULL) != 0 || (b->ramdisk_base & 0xFFFULL) != 0) return 0;
        if (!in_ram(b->ramdisk_base, b->ramdisk_size) || b->ramdisk_base + b->ramdisk_size > b->reserved_end) return 0;
    }
    if (b->dtb_base != 0 && !in_ram(b->dtb_base, b->dtb_size)) return 0;
    result = b;
    return result;
}
