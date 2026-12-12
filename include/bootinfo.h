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


#ifndef BOOTINFO_H
#define BOOTINFO_H

/* Hand-off block from the UEFI loader (boot/uefi/loader.c, shipped as EFI/BOOT/BOOTAA64.EFI inside rioos.iso) to the kernel.

   The loader enters the kernel entry point with  x0 = flattened device tree,  x1 = RIOS_BOOT_MAGIC,  x2 = &RiosBootInfo
   (MMU and caches off, interrupts masked).  A boot through QEMU's  -kernel  leaves x1 = 0, so the kernel then keeps its
   old behaviour (device tree at the start of RAM, no RAM disk).

   Everything the loader leaves for the kernel (this block, the device-tree copy and the RAM disk) lives in one reserved
   range that starts right after the kernel image; the kernel moves the start of its heap past  reserved_end.
   Plain fixed-width fields only: the header is shared by the C++ kernel and the freestanding C loader. */

typedef unsigned long long rios_u64;
typedef unsigned int rios_u32;

#define RIOS_BOOT_MAGIC   0x52494F53424F4F54ULL   /* "RIOSBOOT" */
#define RIOS_BOOTINFO_VER 1U

#define RIOS_BOOT_F_UEFI  1ULL                    /* entered through the UEFI loader (rioos.iso) */

typedef struct RiosBootInfo
{
    rios_u64 magic;          /* RIOS_BOOT_MAGIC */
    rios_u32 version;        /* RIOS_BOOTINFO_VER */
    rios_u32 size;           /* sizeof(RiosBootInfo) */
    rios_u64 flags;          /* RIOS_BOOT_F_* */
    rios_u64 dtb_base;       /* private copy of the firmware device tree (0 = none) */
    rios_u64 dtb_size;
    rios_u64 ramdisk_base;   /* root-disk image (512-byte sectors, MyFS), 0 = none */
    rios_u64 ramdisk_size;   /* bytes, a multiple of 512 */
    rios_u64 reserved_end;   /* first address the kernel heap may use (2 MiB aligned) */
    rios_u64 check;          /* magic ^ ramdisk_base ^ ramdisk_size ^ reserved_end ^ dtb_base (sanity check) */
} RiosBootInfo;

#ifdef __cplusplus
/* The validated hand-off block, or 0 when the kernel was not started by the UEFI loader (or the block is damaged). */
const RiosBootInfo* bootinfo_get();
#endif

#endif
