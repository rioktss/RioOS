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

#include "fwcfg.h"

#ifdef HOST_TEST
/* host builds have no device: tests/ may provide fake content through this hook */
int (*fwcfg_test_hook)(const char* name, char* out, int cap) = 0;
int fwcfg_present() { return fwcfg_test_hook != 0; }
int fwcfg_read_file(const char* name, char* out, int cap)
{
    return fwcfg_test_hook ? fwcfg_test_hook(name, out, cap) : -1;
}
#else

#define FW_CFG_BASE       0x09020000ULL
#define FW_CFG_SIGNATURE  0x0000U
#define FW_CFG_FILE_DIR   0x0019U
#define FW_CFG_MAX_FILES  1024U

static void fw_select(uint16_t selector)
{
    volatile uint16_t* reg = (volatile uint16_t*)(FW_CFG_BASE + 8ULL);
    *reg = (uint16_t)((selector >> 8) | (selector << 8));     /* the selector register is big-endian */
    asm volatile("dsb sy" ::: "memory");
}

static uint8_t fw_byte()
{
    return *(volatile uint8_t*)FW_CFG_BASE;
}

static uint32_t fw_be32()
{
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) v = (v << 8) | fw_byte();
    return v;
}

int fwcfg_present()
{
    fw_select(FW_CFG_SIGNATURE);
    return fw_byte() == 'Q' && fw_byte() == 'E' && fw_byte() == 'M' && fw_byte() == 'U';
}

int fwcfg_read_file(const char* name, char* out, int cap)
{
    if (!name || !out || cap <= 0) return -1;
    out[0] = 0;
    if (!fwcfg_present()) return -1;

    int len = 0;
    while (name[len]) ++len;
    if (len >= 56) return -1;

    fw_select(FW_CFG_FILE_DIR);
    uint32_t count = fw_be32();
    if (count > FW_CFG_MAX_FILES) return -1;

    uint32_t size = 0;
    uint16_t selector = 0;
    for (uint32_t i = 0; i < count; ++i)
    {
        uint32_t fsize = fw_be32();
        uint16_t fsel_hi = fw_byte();                     /* separate statements: operand order is unspecified */
        uint16_t fsel = (uint16_t)((fsel_hi << 8) | fw_byte());
        (void)fw_byte(); (void)fw_byte();                 /* reserved */
        char fname[56];
        for (int c = 0; c < 56; ++c) fname[c] = (char)fw_byte();
        int match = 1;
        for (int c = 0; c <= len; ++c)
            if (fname[c] != name[c]) { match = 0; break; }
        if (match) { size = fsize; selector = fsel; break; }
    }
    if (selector == 0) return -1;

    fw_select(selector);
    int n = 0;
    while ((uint32_t)n < size && n < cap - 1) { out[n] = (char)fw_byte(); ++n; }
    out[n] = 0;
    return n;
}

#endif
