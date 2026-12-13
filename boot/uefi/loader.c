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


/* RioOS UEFI loader (EFI/BOOT/BOOTAA64.EFI inside rioos.iso).

   Firmware (EDK II / QEMU "virt") finds this file on the El Torito EFI image of the CD, runs it, and it:
     1. reads  \RIOOS\KERNEL.ELF  and  \RIOOS\DISK.IMG  from the same volume,
     2. stages them in free memory, then (after ExitBootServices) puts the kernel's PT_LOAD segments at their link addresses
        (0x40100000...) and zeroes the BSS,
     3. leaves the boot-info block, a private copy of the device tree and the disk image (the RAM disk that becomes "/")
        in one reserved range right behind the kernel image (include/bootinfo.h),
     4. exits boot services, cleans the data cache, switches the MMU and caches off and jumps to the kernel entry with
        x0 = device tree, x1 = "RIOSBOOT", x2 = boot-info block.
   Nothing here depends on the host; the whole boot needs only rioos.iso. */

#include "efi.h"
#include "../../include/bootinfo.h"

static EFI_SYSTEM_TABLE* ST;
static EFI_BOOT_SERVICES* BS;

/* Freestanding build: the compiler may still emit calls to these. */
void* memset(void* d, int c, UINTN n)
{
    u8* p = (u8*)d;
    while (n--) *p++ = (u8)c;
    return d;
}
void* memcpy(void* d, const void* s, UINTN n)
{
    u8* p = (u8*)d; const u8* q = (const u8*)s;
    while (n--) *p++ = *q++;
    return d;
}

static void puts16(const CHAR16* s) { if (ST && ST->ConOut) ST->ConOut->OutputString(ST->ConOut, s); }

static void say(const char* s)
{
    CHAR16 buf[96];
    while (*s)
    {
        int n = 0;
        while (*s && n < 90)
        {
            if (*s == '\n') { buf[n++] = '\r'; }
            buf[n++] = (CHAR16)(u8)*s++;
        }
        buf[n] = 0;
        puts16(buf);
    }
}

static void say_hex(u64 v)
{
    char t[19]; int n = 0;
    t[n++] = '0'; t[n++] = 'x';
    for (int i = 60; i >= 0; i -= 4) t[n++] = "0123456789abcdef"[(v >> i) & 15ULL];
    t[n] = 0;
    say(t);
}

static void say_dec(u64 v)
{
    char t[24]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v) { t[n++] = (char)('0' + (v % 10ULL)); v /= 10ULL; }
    char o[24]; int m = 0;
    while (n) o[m++] = t[--n];
    o[m] = 0;
    say(o);
}

static EFI_STATUS fail(const char* what, EFI_STATUS st)
{
    say("\nRioOS loader: "); say(what); say(" failed, status "); say_hex(st); say("\n");
    return st ? st : EFI_LOAD_ERROR;
}

static const EFI_GUID G_LOADED_IMAGE = { 0x5B1B31A1, 0x9562, 0x11d2, { 0x8E, 0x3F, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B } };
static const EFI_GUID G_SIMPLE_FS    = { 0x964E5B22, 0x6459, 0x11D2, { 0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B } };
static const EFI_GUID G_DTB          = { 0xb1b621d5, 0xf19c, 0x41a5, { 0x83, 0x0b, 0xd9, 0x15, 0x2c, 0x69, 0xaa, 0xe0 } };

static int guid_eq(const EFI_GUID* a, const EFI_GUID* b)
{
    const u8* x = (const u8*)a; const u8* y = (const u8*)b;
    for (int i = 0; i < 16; ++i) if (x[i] != y[i]) return 0;
    return 1;
}

#define PAGE 4096ULL
#define RAM_BEGIN 0x40000000ULL
#define RAM_END   0x50000000ULL      /* the kernel is built for 256 MiB of RAM (include/memory.h) */
#define RES_INFO_SIZE 0x1000ULL
#define RES_DTB_MAX   0xFF000ULL     /* device tree copy: up to 1 MiB - 4 KiB */
#define RES_DISK_OFF  0x100000ULL


/* Final addresses of the kernel image and of the reserved range behind it are fixed, but EDK II may already own pages there
   (boot-services data such as its pool).  So nothing is written there while boot services are alive: the files are read into
   staging buffers in free memory outside that window, and copied into place right after ExitBootServices (boot-services memory
   is free for the kernel from then on).  This returns the highest free block outside [avoid_lo, avoid_hi) of `pages` pages. */
static EFI_STATUS alloc_outside(u64 pages, u64 avoid_lo, u64 avoid_hi, EFI_MEMORY_DESCRIPTOR* map, UINTN map_cap, u64* out)
{
    UINTN size = map_cap, key, dsz; u32 dver;
    EFI_STATUS rc = BS->GetMemoryMap(&size, map, &key, &dsz, &dver);
    if (rc != EFI_SUCCESS) return rc;
    u64 best = 0;
    for (UINTN off = 0; off + sizeof(EFI_MEMORY_DESCRIPTOR) <= size; off += dsz)
    {
        const EFI_MEMORY_DESCRIPTOR* d = (const EFI_MEMORY_DESCRIPTOR*)((const u8*)map + off);
        if (d->Type != EfiConventionalMemory) continue;
        u64 s = d->PhysicalStart, e = s + d->NumberOfPages * PAGE;
        for (int part = 0; part < 2; ++part)
        {
            u64 cs = part == 0 ? s : (s > avoid_hi ? s : avoid_hi);
            u64 ce = part == 0 ? (e < avoid_lo ? e : avoid_lo) : e;
            if (ce <= cs || (ce - cs) / PAGE < pages) continue;
            u64 addr = ce - pages * PAGE;
            if (addr > best) best = addr;
        }
    }
    if (best == 0) return EFI_NOT_FOUND;
    EFI_PHYSICAL_ADDRESS a = best;
    rc = BS->AllocatePages(AllocateAddress, EfiLoaderData, pages, &a);
    if (rc != EFI_SUCCESS) return rc;
    *out = best;
    return EFI_SUCCESS;
}

/* The final window may only hold free memory or boot-services memory; anything else (runtime services, ACPI, MMIO...) must stay. */
static int window_usable(const EFI_MEMORY_DESCRIPTOR* map, UINTN size, UINTN dsz, u64 lo, u64 hi)
{
    u64 cur = lo;
    while (cur < hi)
    {
        int found = 0;
        for (UINTN off = 0; off + sizeof(EFI_MEMORY_DESCRIPTOR) <= size; off += dsz)
        {
            const EFI_MEMORY_DESCRIPTOR* d = (const EFI_MEMORY_DESCRIPTOR*)((const u8*)map + off);
            u64 e = d->PhysicalStart + d->NumberOfPages * PAGE;
            if (cur < d->PhysicalStart || cur >= e) continue;
            found = 1;
            int ok = d->Type == EfiConventionalMemory || d->Type == EfiBootServicesCode || d->Type == EfiBootServicesData ||
                     d->Type == EfiLoaderCode || d->Type == EfiLoaderData;
            if (!ok)
            {
                say("memory at "); say_hex(d->PhysicalStart); say(" (type "); say_dec(d->Type); say(") lies inside the kernel window\n");
                return 0;
            }
            cur = e;
            break;
        }
        if (!found) { say("memory at "); say_hex(cur); say(" is not in the firmware memory map\n"); return 0; }
    }
    return 1;
}

static u64 align_up(u64 v, u64 a) { return (v + a - 1ULL) & ~(a - 1ULL); }

/* Read exactly `size` bytes at the current position of `f` into `dst` (in chunks: some firmware limits one read). */
static EFI_STATUS read_full(EFI_FILE_PROTOCOL* f, void* dst, u64 size)
{
    u8* p = (u8*)dst;
    while (size)
    {
        UINTN n = size > 0x400000ULL ? 0x400000ULL : size;
        EFI_STATUS st = f->Read(f, &n, p);
        if (st != EFI_SUCCESS) return st;
        if (n == 0) return EFI_LOAD_ERROR;
        p += n; size -= n;
    }
    return EFI_SUCCESS;
}

static EFI_STATUS file_size(EFI_FILE_PROTOCOL* f, u64* out)
{
    EFI_STATUS st = f->SetPosition(f, 0xFFFFFFFFFFFFFFFFULL);
    if (st != EFI_SUCCESS) return st;
    st = f->GetPosition(f, out);
    if (st != EFI_SUCCESS) return st;
    return f->SetPosition(f, 0);
}

typedef struct { u64 dst, src, size; } Copy;
static Copy copies[16];
static int ncopies;

typedef struct { u64 base, size; } Range;
static Range flush_ranges[4];
static int flush_count;
static void add_flush(u64 base, u64 size) { flush_ranges[flush_count].base = base; flush_ranges[flush_count].size = size; ++flush_count; }

static u64 be32(const u8* p) { return ((u64)p[0] << 24) | ((u64)p[1] << 16) | ((u64)p[2] << 8) | (u64)p[3]; }
static u32 le32(const u8* p) { return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24); }
static u64 le64(const u8* p) { return (u64)le32(p) | ((u64)le32(p + 4) << 32); }
static u32 le16(const u8* p) { return (u32)p[0] | ((u32)p[1] << 8); }

/* Clean + invalidate every data-cache line of a range to the point of coherency (the kernel starts with caches off). */
static void clean_inval(u64 base, u64 size)
{
    u64 ctr; asm volatile("mrs %0, ctr_el0" : "=r"(ctr));
    u64 line = 4ULL << ((ctr >> 16) & 15ULL);
    u64 p = base & ~(line - 1ULL), end = base + size;
    for (; p < end; p += line) asm volatile("dc civac, %0" :: "r"(p) : "memory");
    asm volatile("dsb sy" ::: "memory");
}

static void __attribute__((noreturn)) enter_kernel(u64 entry, u64 dtb, u64 info)
{
    register u64 r_entry asm("x19") = entry;
    register u64 r_dtb   asm("x0")  = dtb;
    register u64 r_magic asm("x1")  = RIOS_BOOT_MAGIC;
    register u64 r_info  asm("x2")  = info;
    asm volatile(
        "msr daifset, #0xf\n"
        "mov x11, #0x1007\n"              /* SCTLR: M(0) A(1) C(2) I(12) ... */
        "movk x11, #0x0208, lsl #16\n"    /* ... WXN(19) EE(25) */
        "mrs x9, CurrentEL\n"
        "lsr x9, x9, #2\n"
        "and x9, x9, #3\n"
        "cmp x9, #2\n"
        "b.ne 1f\n"
        /* EL2: the kernel's own boot code drops to EL1, so leave EL2 the way a QEMU -kernel start does */
        "msr cnthp_ctl_el2, xzr\n"
        "mov x10, #0x80000000\n"          /* HCR_EL2 = RW only: no leftover IRQ/FIQ routing to EL2 */
        "msr hcr_el2, x10\n"
        "mrs x10, sctlr_el2\n"
        "bic x10, x10, x11\n"
        "msr sctlr_el2, x10\n"
        "1:\n"
        "mrs x10, sctlr_el1\n"
        "bic x10, x10, x11\n"
        "msr sctlr_el1, x10\n"
        "isb\n"
        "msr cntv_ctl_el0, xzr\n"
        "msr cntp_ctl_el0, xzr\n"
        "isb\n"
        "dsb sy\n"
        "ic iallu\n"
        "dsb sy\n"
        "isb\n"
        "mov x3, xzr\n"
        "br x19\n"
        :: "r"(r_entry), "r"(r_dtb), "r"(r_magic), "r"(r_info)
        : "x3", "x9", "x10", "x11", "memory");
    for (;;) { }
}

EFI_STATUS efi_main(EFI_HANDLE image, EFI_SYSTEM_TABLE* st)
{
    EFI_STATUS rc;
    ST = st; BS = st->BootServices;
    BS->SetWatchdogTimer(0, 0, 0, 0);
    say("RioOS UEFI loader\n");

    EFI_LOADED_IMAGE_PROTOCOL* li = 0;
    rc = BS->HandleProtocol(image, &G_LOADED_IMAGE, (void**)&li);
    if (rc != EFI_SUCCESS || !li) return fail("loaded-image protocol", rc);
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL* fs = 0;
    rc = BS->HandleProtocol(li->DeviceHandle, &G_SIMPLE_FS, (void**)&fs);
    if (rc != EFI_SUCCESS || !fs) return fail("file system of the boot medium", rc);
    EFI_FILE_PROTOCOL* root = 0;
    rc = fs->OpenVolume(fs, &root);
    if (rc != EFI_SUCCESS) return fail("open volume", rc);

    EFI_FILE_PROTOCOL* kf = 0;
    rc = root->Open(root, &kf, L"\\RIOOS\\KERNEL.ELF", EFI_FILE_MODE_READ, 0);
    if (rc != EFI_SUCCESS) return fail("open \\RIOOS\\KERNEL.ELF", rc);
    EFI_FILE_PROTOCOL* df = 0;
    rc = root->Open(root, &df, L"\\RIOOS\\DISK.IMG", EFI_FILE_MODE_READ, 0);
    if (rc != EFI_SUCCESS) return fail("open \\RIOOS\\DISK.IMG", rc);

    /* ---- ELF header and program headers ---- */
    u8 eh[64];
    UINTN n = sizeof(eh);
    rc = kf->Read(kf, &n, eh);
    if (rc != EFI_SUCCESS || n != sizeof(eh)) return fail("read ELF header", rc);
    if (eh[0] != 0x7F || eh[1] != 'E' || eh[2] != 'L' || eh[3] != 'F' || eh[4] != 2 || eh[5] != 1 || le16(eh + 18) != 183)
    {
        /* say what was found: a file that begins with zeros is a damaged or unfinished build, not a wrong architecture */
        say("\nRioOS loader: first bytes of \\RIOOS\\KERNEL.ELF:");
        for (int i = 0; i < 8; ++i)
        {
            char hb[4] = { ' ', "0123456789abcdef"[eh[i] >> 4], "0123456789abcdef"[eh[i] & 15], 0 };
            say(hb);
        }
        say("  (expected 7f 45 4c 46 02 01 ..)\n");
        say("RioOS loader: the kernel on this medium is damaged or incomplete - rebuild: bash linux/build.sh --clean && bash linux/build-iso.sh\n");
        return fail("KERNEL.ELF is not a little-endian AArch64 ELF64", EFI_LOAD_ERROR);
    }
    u64 entry = le64(eh + 24), phoff = le64(eh + 32);
    u32 phentsize = le16(eh + 54), phnum = le16(eh + 56);
    if (phentsize < 56 || phnum == 0 || phnum > 16) return fail("ELF program headers", EFI_LOAD_ERROR);

    u8 ph[16 * 56];
    rc = kf->SetPosition(kf, phoff);
    if (rc != EFI_SUCCESS) return fail("seek program headers", rc);
    for (u32 i = 0; i < phnum; ++i)
    {
        n = 56;
        rc = kf->Read(kf, &n, ph + i * 56);
        if (rc != EFI_SUCCESS || n != 56) return fail("read program headers", rc);
        if (phentsize > 56)
        {
            /* skip the rest of an oversized entry */
            u64 pos; kf->GetPosition(kf, &pos); kf->SetPosition(kf, pos + (phentsize - 56));
        }
    }

    u64 lo = ~0ULL, hi = 0;
    for (u32 i = 0; i < phnum; ++i)
    {
        const u8* p = ph + i * 56;
        if (le32(p) != 1) continue;                       /* PT_LOAD */
        u64 vaddr = le64(p + 16), paddr = le64(p + 24), filesz = le64(p + 32), memsz = le64(p + 40);
        if (memsz == 0) continue;
        if (vaddr != paddr || paddr < RAM_BEGIN || paddr + memsz > RAM_END || filesz > memsz)
            return fail("kernel segment outside the expected RAM window", EFI_LOAD_ERROR);
        if (paddr < lo) lo = paddr;
        if (paddr + memsz > hi) hi = paddr + memsz;
    }
    if (lo >= hi) return fail("kernel has no loadable segment", EFI_LOAD_ERROR);
    lo &= ~(PAGE - 1ULL);
    hi = align_up(hi, PAGE);
    if (entry < lo || entry >= hi) return fail("kernel entry point", EFI_LOAD_ERROR);

    u64 disk_size = 0;
    rc = file_size(df, &disk_size);
    if (rc != EFI_SUCCESS || disk_size < 512 || (disk_size & 511ULL) != 0) return fail("DISK.IMG size (must be a multiple of 512)", rc ? rc : EFI_LOAD_ERROR);

    u64 res_base = hi;
    u64 disk_base = res_base + RES_DISK_OFF;
    u64 res_end = align_up(disk_base + disk_size, PAGE);
    if (res_end > RAM_END - 0x200000ULL) return fail("kernel + RAM disk do not fit into 256 MiB", EFI_LOAD_ERROR);

    /* ---- staging buffers (see alloc_outside) ---- */
    UINTN map_cap = 0x10000, map_size, map_key, desc_size; u32 desc_ver;
    EFI_MEMORY_DESCRIPTOR* map = 0;
    rc = BS->AllocatePool(EfiLoaderData, map_cap, (void**)&map);
    if (rc != EFI_SUCCESS || !map) return fail("allocate memory-map buffer", rc);

    u64 stage_k_size = 0;
    for (u32 i = 0; i < phnum; ++i)
    {
        const u8* p = ph + i * 56;
        if (le32(p) == 1) stage_k_size += align_up(le64(p + 32), 64ULL);
    }
    u64 stage_k = 0, stage_d = 0, stage_t = 0;
    rc = alloc_outside(align_up(stage_k_size, PAGE) / PAGE + 1, lo, res_end, map, map_cap, &stage_k);
    if (rc != EFI_SUCCESS) return fail("allocate staging memory for the kernel", rc);
    rc = alloc_outside(align_up(disk_size, PAGE) / PAGE, lo, res_end, map, map_cap, &stage_d);
    if (rc != EFI_SUCCESS) return fail("allocate staging memory for the RAM disk", rc);
    rc = alloc_outside(RES_DTB_MAX / PAGE, lo, res_end, map, map_cap, &stage_t);
    if (rc != EFI_SUCCESS) return fail("allocate staging memory for the device tree", rc);

    say("Kernel   "); say_hex(lo); say(" - "); say_hex(hi); say("\n");
    say("RAM disk "); say_hex(disk_base); say(", "); say_dec(disk_size >> 20); say(" MiB\n");

    u64 off_in_stage = 0;
    for (u32 i = 0; i < phnum; ++i)
    {
        const u8* p = ph + i * 56;
        if (le32(p) != 1) continue;
        u64 off = le64(p + 8), paddr = le64(p + 24), filesz = le64(p + 32);
        if (filesz == 0) continue;
        rc = kf->SetPosition(kf, off);
        if (rc != EFI_SUCCESS) return fail("seek kernel segment", rc);
        rc = read_full(kf, (void*)(stage_k + off_in_stage), filesz);
        if (rc != EFI_SUCCESS) return fail("read kernel segment", rc);
        copies[ncopies].dst = paddr; copies[ncopies].src = stage_k + off_in_stage; copies[ncopies].size = filesz; ++ncopies;
        off_in_stage += align_up(filesz, 64ULL);
    }
    kf->Close(kf);
    say("kernel.elf loaded\n");

    rc = read_full(df, (void*)stage_d, disk_size);
    if (rc != EFI_SUCCESS) return fail("read DISK.IMG", rc);
    df->Close(df);
    root->Close(root);
    say("disk.img loaded\n");

    /* ---- device tree ---- */
    u64 dtb_size = 0;
    for (UINTN i = 0; i < st->NumberOfTableEntries; ++i)
    {
        if (!guid_eq(&st->ConfigurationTable[i].VendorGuid, &G_DTB)) continue;
        const u8* d = (const u8*)st->ConfigurationTable[i].VendorTable;
        if (!d || be32(d) != 0xD00DFEEDULL) continue;
        u64 total = be32(d + 4);
        if (total < 40 || total > RES_DTB_MAX) continue;
        dtb_size = total;
        memcpy((void*)stage_t, d, total);
        break;
    }
    if (!dtb_size)
    {
        /* EDK II on QEMU "virt" publishes no DTB table when it prefers ACPI, but QEMU still leaves the tree at the start of RAM
           (which the firmware has already given back as free memory), exactly where a -kernel start finds it. */
        const u8* d = (const u8*)RAM_BEGIN;
        u64 total = be32(d + 4);
        if (be32(d) == 0xD00DFEEDULL && total >= 40 && total <= RES_DTB_MAX)
        {
            dtb_size = total;
            memcpy((void*)stage_t, d, total);
        }
    }
    if (!dtb_size) say("device tree: none handed over, the kernel scans the QEMU virt MMIO window\n");

    /* the code and the stack that do the copying must not live inside the window they overwrite */
    u64 sp; asm volatile("mov %0, sp" : "=r"(sp));
    u64 img_lo = (u64)li->ImageBase, img_hi = img_lo + li->ImageSize;
    if ((sp >= lo && sp < res_end) || (img_lo < res_end && img_hi > lo))
        return fail("loader stack or image lies inside the kernel window", EFI_LOAD_ERROR);

    /* ---- leave boot services ---- */
    say("Starting the kernel...\n");
    for (int tries = 0; tries < 8; ++tries)
    {
        map_size = map_cap;
        rc = BS->GetMemoryMap(&map_size, map, &map_key, &desc_size, &desc_ver);
        if (rc != EFI_SUCCESS) return fail("get memory map", rc);
        if (tries == 0 && !window_usable(map, map_size, desc_size, lo, res_end))
            return fail("kernel window is not free", EFI_NOT_FOUND);
        rc = BS->ExitBootServices(image, map_key);
        if (rc == EFI_SUCCESS) break;
    }
    if (rc != EFI_SUCCESS) return fail("exit boot services", rc);

    /* ---- no firmware services from here on: build the final memory image ---- */
    memset((void*)lo, 0, hi - lo);
    memset((void*)res_base, 0, RES_DISK_OFF);
    for (int i = 0; i < ncopies; ++i) memcpy((void*)copies[i].dst, (const void*)copies[i].src, copies[i].size);
    memcpy((void*)disk_base, (const void*)stage_d, disk_size);

    u64 dtb_copy = 0;
    if (dtb_size) { dtb_copy = res_base + RES_INFO_SIZE; memcpy((void*)dtb_copy, (const void*)stage_t, dtb_size); }

    RiosBootInfo* bi = (RiosBootInfo*)res_base;
    bi->magic = RIOS_BOOT_MAGIC;
    bi->version = RIOS_BOOTINFO_VER;
    bi->size = sizeof(RiosBootInfo);
    bi->flags = RIOS_BOOT_F_UEFI;
    bi->dtb_base = dtb_copy;
    bi->dtb_size = dtb_size;
    bi->ramdisk_base = disk_base;
    bi->ramdisk_size = disk_size;
    bi->reserved_end = res_end;
    bi->check = bi->magic ^ bi->ramdisk_base ^ bi->ramdisk_size ^ bi->reserved_end ^ bi->dtb_base;

    /* make it visible to a core that runs with caches off, then jump */
    add_flush(lo, hi - lo);
    add_flush(res_base, res_end - res_base);
    add_flush(img_lo, li->ImageSize);
    for (int i = 0; i < flush_count; ++i) clean_inval(flush_ranges[i].base, flush_ranges[i].size);
    enter_kernel(entry, dtb_copy, res_base);
}
