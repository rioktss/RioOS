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

#include "usb.h"
#include "storage.h"
#include "virtio_blk.h"
#include "pci.h"
#include "nvme.h"
#include "ahci.h"
#include "uart.h"
#include "bootinfo.h"

/* Backends: virtio-blk first (existing behaviour); if no virtio disk exists,
   fall back to NVMe, then AHCI/SATA found through PCIe.
   BK_RAM: the root disk image the UEFI loader copied into RAM when the machine was started from rioos.iso (a CD is read-only,
   so that session is "live": changes are lost at power-off).  A real disk that already carries a MyFS wins over it, which is how
   a persistent disk is attached to an ISO boot. */
enum Backend { BK_NONE = 0, BK_VIRTIO, BK_NVME, BK_AHCI, BK_RAM };
static int backend = BK_NONE;
static uint8_t* ram_root = 0;
static uint64_t ram_root_sectors = 0;

static uint8_t probe_sector[512] __attribute__((aligned(16)));

/* 1 when sector 0 of the given disk backend starts with the MyFS superblock magic. */
static int disk_has_myfs(int bk)
{
    for (int i = 0; i < 512; ++i) probe_sector[i] = 0;
    int rc = -1;
    if (bk == BK_VIRTIO) rc = virtio_blk_read(0, probe_sector);
    else if (bk == BK_NVME) rc = nvme_read(0, probe_sector);
    else if (bk == BK_AHCI) rc = ahci_read(0, probe_sector);
    if (rc != 0) return 0;
    uint32_t magic = (uint32_t)probe_sector[0] | ((uint32_t)probe_sector[1] << 8) | ((uint32_t)probe_sector[2] << 16) | ((uint32_t)probe_sector[3] << 24);
    return magic == 0x4D4B4653U;
}

void storage_init()
{
    virtio_blk_init();
    pci_init();
    nvme_init();
    usb_init();
    ahci_init();
    int disk = BK_NONE;
    if (virtio_blk_ready()) disk = BK_VIRTIO;
    else if (nvme_ready()) { disk = BK_NVME; uart_puts("Storage: root disk on NVMe.\r\n"); }
    else if (ahci_ready()) { disk = BK_AHCI; uart_puts("Storage: root disk on AHCI/SATA.\r\n"); }
    backend = disk;

    const RiosBootInfo* bi = bootinfo_get();
    if (bi && bi->ramdisk_base != 0 && bi->ramdisk_size >= 512)
    {
        if (disk != BK_NONE && disk_has_myfs(disk))
            uart_puts("Storage: ISO boot, but an attached disk already holds a MyFS: using it as root (persistent).\r\n");
        else
        {
            ram_root = (uint8_t*)bi->ramdisk_base;
            ram_root_sectors = bi->ramdisk_size / 512ULL;
            backend = BK_RAM;
            uart_puts("Storage: root disk is the RAM disk loaded from rioos.iso (live session: changes are lost at power-off).\r\n");
        }
    }
}

int storage_ready()
{
    switch (backend)
    {
        case BK_VIRTIO: return virtio_blk_ready();
        case BK_NVME: return nvme_ready();
        case BK_AHCI: return ahci_ready();
        case BK_RAM: return ram_root != 0;
        default: return virtio_blk_ready();
    }
}

int storage_read_sector(uint64_t sector, void* buffer)
{
    switch (backend)
    {
        case BK_NVME: return nvme_read(sector, buffer);
        case BK_AHCI: return ahci_read(sector, buffer);
        case BK_RAM:
        {
            if (!ram_root || sector >= ram_root_sectors || !buffer) return -1;
            const uint8_t* src = ram_root + sector * 512ULL; uint8_t* d = (uint8_t*)buffer;
            for (int i = 0; i < 512; ++i) d[i] = src[i];
            return 0;
        }
        default: return virtio_blk_read(sector, buffer);
    }
}

int storage_write_sector(uint64_t sector, const void* buffer)
{
    switch (backend)
    {
        case BK_NVME: return nvme_write(sector, buffer);
        case BK_AHCI: return ahci_write(sector, buffer);
        case BK_RAM:
        {
            if (!ram_root || sector >= ram_root_sectors || !buffer) return -1;
            uint8_t* dst = ram_root + sector * 512ULL; const uint8_t* s2 = (const uint8_t*)buffer;
            for (int i = 0; i < 512; ++i) dst[i] = s2[i];
            return 0;
        }
        default: return virtio_blk_write(sector, buffer);
    }
}

int storage_flush()
{
    switch (backend)
    {
        case BK_NVME: return nvme_flush();
        case BK_AHCI: return ahci_flush();
        case BK_RAM: return 0;
        default: return virtio_blk_flush();
    }
}

int storage_backend() { return backend; }

void storage_status()
{
    switch (backend)
    {
        case BK_NVME: nvme_status(); break;
        case BK_AHCI: ahci_status(); break;
        case BK_RAM:
        {
            uart_puts("RAM disk (rioos.iso live session): ");
            uint64_t mib = ram_root_sectors / 2048ULL;
            char tmp[24]; int n = 0;
            if (mib == 0) tmp[n++] = '0';
            while (mib > 0 && n < 20) { tmp[n++] = (char)('0' + (mib % 10ULL)); mib /= 10ULL; }
            while (n > 0) uart_putc(tmp[--n]);
            uart_puts(" MiB, changes are lost at power-off.\r\n");
            break;
        }
        default: virtio_blk_status(); break;
    }
}

/* ---- secondary devices for the multi-mount VFS ----
   1 = RAM disk 0, 5 = RAM disk 1 (tmpfs), 3 = NVMe, 4 = AHCI/SATA (the last two only when they are not the root disk). */
#define RAMDISK_SECTORS 4096
static uint8_t ramdisk[2][RAMDISK_SECTORS * 512] __attribute__((aligned(16)));
static int ram_index(int dev) { return dev == 1 ? 0 : dev == 5 ? 1 : -1; }

/* 6 and 7: 8 MiB RAM caches that back the node/data cache of a mounted virtio-9p share (see fs/fs9p.inc) */
#define P9CACHE_SECTORS 17408
static uint8_t p9cache[2][P9CACHE_SECTORS * 512] __attribute__((aligned(16)));
static int p9c_index(int dev) { return dev == 6 ? 0 : dev == 7 ? 1 : -1; }

uint64_t storage_dev_sectors(int dev)
{
    if (ram_index(dev) >= 0) return RAMDISK_SECTORS;
    if (p9c_index(dev) >= 0) return P9CACHE_SECTORS;
    if (dev == 3) return (backend != BK_NVME && nvme_ready()) ? nvme_capacity() : 0;
    if (dev == 4) return (backend != BK_AHCI && ahci_ready()) ? ahci_capacity() : 0;
    return 0;
}

int storage_dev_read(int dev, uint64_t sector, void* buffer)
{
    int r = ram_index(dev);
    if (r >= 0)
    {
        if (sector >= RAMDISK_SECTORS) return -1;
        const uint8_t* src = &ramdisk[r][sector * 512]; uint8_t* d = (uint8_t*)buffer;
        for (int i = 0; i < 512; ++i) d[i] = src[i];
        return 0;
    }
    int pc = p9c_index(dev);
    if (pc >= 0)
    {
        if (sector >= P9CACHE_SECTORS) return -1;
        const uint8_t* src = &p9cache[pc][sector * 512]; uint8_t* d = (uint8_t*)buffer;
        for (int i = 0; i < 512; ++i) d[i] = src[i];
        return 0;
    }
    if (!storage_dev_sectors(dev)) return -1;
    return dev == 3 ? nvme_read(sector, buffer) : ahci_read(sector, buffer);
}

int storage_dev_write(int dev, uint64_t sector, const void* buffer)
{
    int r = ram_index(dev);
    if (r >= 0)
    {
        if (sector >= RAMDISK_SECTORS) return -1;
        uint8_t* dst = &ramdisk[r][sector * 512]; const uint8_t* s = (const uint8_t*)buffer;
        for (int i = 0; i < 512; ++i) dst[i] = s[i];
        return 0;
    }
    int pc = p9c_index(dev);
    if (pc >= 0)
    {
        if (sector >= P9CACHE_SECTORS) return -1;
        uint8_t* dst = &p9cache[pc][sector * 512]; const uint8_t* s = (const uint8_t*)buffer;
        for (int i = 0; i < 512; ++i) dst[i] = s[i];
        return 0;
    }
    if (!storage_dev_sectors(dev)) return -1;
    return dev == 3 ? nvme_write(sector, buffer) : ahci_write(sector, buffer);
}

int storage_dev_flush(int dev)
{
    if (ram_index(dev) >= 0 || p9c_index(dev) >= 0) return 0;
    if (!storage_dev_sectors(dev)) return -1;
    return dev == 3 ? nvme_flush() : ahci_flush();
}
