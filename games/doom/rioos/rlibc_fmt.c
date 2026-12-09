/* MIT License - Copyright (c) 2026 Rio okta kusuma
 *
 * RioOS Doom port: printf and scanf for the engine. No floating point: %f %e %g print "?" . Supported: flags - + space # 0, width and
 * precision (also *), length hh h l ll z t j, conversions d i u o x X c s p %. sscanf: %d %i %u %x %o %c %s %n %%, whitespace, literals,
 * width, the '*' (suppress) and 'h' 'l' 'll' modifiers.
 */
#include "rlibc_priv.h"

typedef struct Out
{
    char* buf;
    size_t cap;        /* size of buf; 0 = only count */
    size_t len;        /* characters that would have been written */
} Out;

static void put(Out* o, char c)
{
    if (o->cap && o->len + 1 < o->cap) o->buf[o->len] = c;
    o->len++;
}

static void pad(Out* o, char c, int n)
{
    while (n-- > 0) put(o, c);
}

static int slen(const char* s, int max)
{
    int n = 0;
    while ((max < 0 || n < max) && s[n]) ++n;
    return n;
}

int rio_vsnprintf(char* s, size_t n, const char* fmt, va_list ap)
{
    Out o = {s, n, 0};
    for (const char* p = fmt; *p; ++p)
    {
        if (*p != '%') { put(&o, *p); continue; }
        ++p;
        int left = 0, plus = 0, space = 0, alt = 0, zero = 0;
        for (;; ++p)
        {
            if (*p == '-') left = 1;
            else if (*p == '+') plus = 1;
            else if (*p == ' ') space = 1;
            else if (*p == '#') alt = 1;
            else if (*p == '0') zero = 1;
            else break;
        }
        int width = 0, prec = -1;
        if (*p == '*') { width = va_arg(ap, int); if (width < 0) { left = 1; width = -width; } ++p; }
        else while (*p >= '0' && *p <= '9') width = width * 10 + (*p++ - '0');
        if (*p == '.')
        {
            ++p;
            prec = 0;
            if (*p == '*') { prec = va_arg(ap, int); ++p; }
            else while (*p >= '0' && *p <= '9') prec = prec * 10 + (*p++ - '0');
        }
        int lng = 0;                        /* 0 int, 1 long, 2 long long, -1 short, -2 char */
        for (;; ++p)
        {
            if (*p == 'l') lng = lng >= 1 ? 2 : 1;
            else if (*p == 'h') lng = lng <= -1 ? -2 : -1;
            else if (*p == 'z' || *p == 't' || *p == 'j') lng = 2;
            else break;
        }
        char conv = *p;
        if (!conv) break;
        switch (conv)
        {
        case '%': put(&o, '%'); break;
        case 'c':
        {
            char c = (char)va_arg(ap, int);
            if (!left) pad(&o, ' ', width - 1);
            put(&o, c);
            if (left) pad(&o, ' ', width - 1);
            break;
        }
        case 's':
        {
            const char* str = va_arg(ap, const char*);
            if (!str) str = "(null)";
            int l = slen(str, prec);
            if (!left) pad(&o, ' ', width - l);
            for (int i = 0; i < l; ++i) put(&o, str[i]);
            if (left) pad(&o, ' ', width - l);
            break;
        }
        case 'd': case 'i': case 'u': case 'o': case 'x': case 'X': case 'p':
        {
            int is_signed = (conv == 'd' || conv == 'i');
            unsigned long long v;
            int neg = 0;
            int pointer = (conv == 'p');
            if (conv == 'p') { v = (unsigned long long)(uintptr_t)va_arg(ap, void*); alt = 1; conv = 'x'; }
            else if (is_signed)
            {
                long long sv;
                if (lng >= 2) sv = va_arg(ap, long long);
                else if (lng == 1) sv = va_arg(ap, long);
                else sv = va_arg(ap, int);
                if (lng == -1) sv = (short)sv;
                else if (lng == -2) sv = (signed char)sv;
                if (sv < 0) { neg = 1; v = 0ull - (unsigned long long)sv; } else v = (unsigned long long)sv;
            }
            else
            {
                if (lng >= 2) v = va_arg(ap, unsigned long long);
                else if (lng == 1) v = va_arg(ap, unsigned long);
                else v = va_arg(ap, unsigned int);
                if (lng == -1) v = (unsigned short)v;
                else if (lng == -2) v = (unsigned char)v;
            }
            unsigned base = (conv == 'o') ? 8u : (conv == 'x' || conv == 'X') ? 16u : 10u;
            const char* digs = (conv == 'X') ? "0123456789ABCDEF" : "0123456789abcdef";
            char tmp[24];
            int nt = 0;
            int was_zero = (v == 0);
            if (v == 0) { if (prec != 0) tmp[nt++] = '0'; }
            else while (v) { tmp[nt++] = digs[v % base]; v /= base; }
            int zeros = prec > nt ? prec - nt : 0;
            const char* prefix = "";
            int plen = 0;
            if (is_signed) { prefix = neg ? "-" : plus ? "+" : space ? " " : ""; plen = *prefix ? 1 : 0; }
            else if (alt && base == 16 && (!was_zero || pointer)) {      /* "%#x" of 0 is "0"; a pointer is always "0x..." */ prefix = (conv == 'X') ? "0X" : "0x"; plen = 2; }
            else if (alt && base == 8 && zeros == 0 && (nt == 0 || tmp[nt - 1] != '0')) zeros = 1;
            int total = plen + zeros + nt;
            int fill = width > total ? width - total : 0;
            if (zero && !left && prec < 0) { zeros += fill; fill = 0; }
            if (!left) pad(&o, ' ', fill);
            for (int i = 0; i < plen; ++i) put(&o, prefix[i]);
            pad(&o, '0', zeros);
            while (nt) put(&o, tmp[--nt]);
            if (left) pad(&o, ' ', fill);
            break;
        }
        case 'f': case 'F': case 'e': case 'E': case 'g': case 'G':
            (void)va_arg(ap, long long);            /* the kernel has no floating point: consume nothing useful and print a marker */
            put(&o, '?');
            break;
        default:
            put(&o, '%');
            put(&o, conv);
            break;
        }
    }
    if (o.cap) o.buf[o.len < o.cap ? o.len : o.cap - 1] = 0;
    return (int)o.len;
}

/* ---- sscanf ---- */
static int is_space(int c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }
static int digit_val(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return 99;
}

int rio_vsscanf(const char* s, const char* fmt, va_list ap)
{
    const char* start = s;
    int assigned = 0;
    for (const char* p = fmt; *p; ++p)
    {
        if (is_space(*p)) { while (is_space(*s)) ++s; continue; }
        if (*p != '%')
        {
            if (*s != *p) return assigned;
            ++s;
            continue;
        }
        ++p;
        int suppress = 0, width = 0, lng = 0;
        if (*p == '*') { suppress = 1; ++p; }
        while (*p >= '0' && *p <= '9') width = width * 10 + (*p++ - '0');
        for (;; ++p)
        {
            if (*p == 'l') ++lng;
            else if (*p == 'h') --lng;
            else if (*p == 'z' || *p == 'j' || *p == 't') lng = 2;
            else break;
        }
        char conv = *p;
        if (!conv) break;
        if (conv == '%') { if (*s != '%') return assigned; ++s; continue; }
        if (conv == 'n') { if (!suppress) *va_arg(ap, int*) = (int)(s - start); continue; }
        if (conv != 'c') while (is_space(*s)) ++s;
        if (!*s) return assigned ? assigned : -1;
        if (conv == 'c')
        {
            int w = width ? width : 1;
            char* dst = suppress ? (char*)0 : va_arg(ap, char*);
            for (int i = 0; i < w; ++i)
            {
                if (!*s) return assigned ? assigned : -1;
                if (dst) dst[i] = *s;
                ++s;
            }
            if (!suppress) ++assigned;
            continue;
        }
        if (conv == 's')
        {
            char* dst = suppress ? (char*)0 : va_arg(ap, char*);
            int i = 0;
            while (*s && !is_space(*s) && (!width || i < width)) { if (dst) dst[i] = *s; ++i; ++s; }
            if (dst) dst[i] = 0;
            if (!suppress) ++assigned;
            continue;
        }
        if (conv == 'd' || conv == 'i' || conv == 'u' || conv == 'x' || conv == 'X' || conv == 'o')
        {
            int base = conv == 'o' ? 8 : (conv == 'x' || conv == 'X') ? 16 : (conv == 'i') ? 0 : 10;
            int neg = 0, used = 0;
            int maxw = width ? width : 1 << 30;
            if ((*s == '-' || *s == '+') && maxw > 0) { neg = (*s == '-'); ++s; --maxw; }
            if ((base == 0 || base == 16) && maxw >= 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X') && digit_val(s[2]) < 16) { s += 2; maxw -= 2; base = 16; }
            else if (base == 0) base = (s[0] == '0') ? 8 : 10;
            unsigned long long v = 0;
            while (maxw > 0 && digit_val(*s) < base) { v = v * (unsigned)base + (unsigned)digit_val(*s); ++s; --maxw; ++used; }
            if (!used) return assigned;
            if (neg) v = 0ull - v;
            if (!suppress)
            {
                if (lng >= 2) *va_arg(ap, long long*) = (long long)v;
                else if (lng == 1) *va_arg(ap, long*) = (long)v;
                else if (lng == -1) *va_arg(ap, short*) = (short)v;
                else if (lng <= -2) *va_arg(ap, signed char*) = (signed char)v;
                else *va_arg(ap, int*) = (int)v;
                ++assigned;
            }
            continue;
        }
        return assigned;        /* unsupported conversion (floating point) */
    }
    return assigned;
}
