/* MIT License - Copyright (c) 2026 Rio okta kusuma
 *
 * RioOS Doom port: <string.h>, <ctype.h> and the small parts of <stdlib.h> the engine uses (strtol, atoi, abs, rand, qsort, bsearch).
 * ASCII only.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include "rlibc_priv.h"

/* memcpy, memmove, memset and memcmp are the kernel's (kernel/string.cpp) */

void* memchr(const void* s, int c, size_t n)
{
    const uint8_t* p = (const uint8_t*)s;
    for (size_t i = 0; i < n; ++i) if (p[i] == (uint8_t)c) return (void*)(uintptr_t)(p + i);
    return (void*)0;
}

size_t strlen(const char* s)
{
    size_t n = 0;
    while (s[n]) ++n;
    return n;
}

char* strcpy(char* d, const char* s)
{
    char* r = d;
    while ((*d++ = *s++)) {}
    return r;
}

char* strncpy(char* d, const char* s, size_t n)
{
    size_t i = 0;
    for (; i < n && s[i]; ++i) d[i] = s[i];
    for (; i < n; ++i) d[i] = 0;
    return d;
}

char* strcat(char* d, const char* s)
{
    strcpy(d + strlen(d), s);
    return d;
}

char* strncat(char* d, const char* s, size_t n)
{
    char* e = d + strlen(d);
    size_t i = 0;
    for (; i < n && s[i]; ++i) e[i] = s[i];
    e[i] = 0;
    return d;
}

int strcmp(const char* a, const char* b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return (uint8_t)*a < (uint8_t)*b ? -1 : (uint8_t)*a > (uint8_t)*b ? 1 : 0;
}

int strncmp(const char* a, const char* b, size_t n)
{
    for (size_t i = 0; i < n; ++i)
    {
        if (a[i] != b[i]) return (uint8_t)a[i] < (uint8_t)b[i] ? -1 : 1;
        if (!a[i]) return 0;
    }
    return 0;
}

int toupper(int c) { return (c >= 'a' && c <= 'z') ? c - 32 : c; }
int tolower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }
int isalpha(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
int isdigit(int c) { return c >= '0' && c <= '9'; }
int isalnum(int c) { return isalpha(c) || isdigit(c); }
int isspace(int c) { return c == ' ' || (c >= 9 && c <= 13); }
int isupper(int c) { return c >= 'A' && c <= 'Z'; }
int islower(int c) { return c >= 'a' && c <= 'z'; }
int isprint(int c) { return c >= 32 && c < 127; }
int isxdigit(int c) { return isdigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
int ispunct(int c) { return isprint(c) && c != ' ' && !isalnum(c); }

int strcasecmp(const char* a, const char* b)
{
    while (*a && tolower((uint8_t)*a) == tolower((uint8_t)*b)) { ++a; ++b; }
    int x = tolower((uint8_t)*a), y = tolower((uint8_t)*b);
    return x < y ? -1 : x > y ? 1 : 0;
}

int strncasecmp(const char* a, const char* b, size_t n)
{
    for (size_t i = 0; i < n; ++i)
    {
        int x = tolower((uint8_t)a[i]), y = tolower((uint8_t)b[i]);
        if (x != y) return x < y ? -1 : 1;
        if (!a[i]) return 0;
    }
    return 0;
}

char* strchr(const char* s, int c)
{
    for (;; ++s)
    {
        if (*s == (char)c) return (char*)(uintptr_t)s;
        if (!*s) return (char*)0;
    }
}

char* strrchr(const char* s, int c)
{
    const char* r = (const char*)0;
    for (;; ++s)
    {
        if (*s == (char)c) r = s;
        if (!*s) return (char*)(uintptr_t)r;
    }
}

char* strstr(const char* h, const char* n)
{
    size_t nl = strlen(n);
    if (!nl) return (char*)(uintptr_t)h;
    for (; *h; ++h) if (*h == *n && strncmp(h, n, nl) == 0) return (char*)(uintptr_t)h;
    return (char*)0;
}

char* strdup(const char* s)
{
    size_t n = strlen(s) + 1;
    char* d = (char*)rio_malloc(n);
    if (d) memcpy(d, s, n);
    return d;
}

char* strerror(int e)
{
    (void)e;
    return (char*)"error";
}

long strtol(const char* s, char** end, int base)
{
    const char* p = s;
    int neg = 0;
    while (isspace((uint8_t)*p)) ++p;
    if (*p == '-' || *p == '+') { neg = (*p == '-'); ++p; }
    if ((base == 0 || base == 16) && p[0] == '0' && (p[1] == 'x' || p[1] == 'X') && isxdigit((uint8_t)p[2])) { p += 2; base = 16; }
    else if (base == 0) base = (p[0] == '0') ? 8 : 10;
    unsigned long v = 0;
    int any = 0;
    for (;; ++p)
    {
        int d = isdigit((uint8_t)*p) ? *p - '0' : isalpha((uint8_t)*p) ? tolower((uint8_t)*p) - 'a' + 10 : 99;
        if (d >= base) break;
        v = v * (unsigned long)base + (unsigned long)d;
        any = 1;
    }
    if (end) *end = (char*)(uintptr_t)(any ? p : s);
    return neg ? -(long)v : (long)v;
}

unsigned long strtoul(const char* s, char** end, int base) { return (unsigned long)strtol(s, end, base); }
int atoi(const char* s) { return (int)strtol(s, (char**)0, 10); }
long atol(const char* s) { return strtol(s, (char**)0, 10); }
int abs(int v) { return v < 0 ? -v : v; }
long labs(long v) { return v < 0 ? -v : v; }

static uint32_t g_rand = 1;
void srand(unsigned seed) { g_rand = seed ? seed : 1; }
int rand(void)
{
    g_rand = g_rand * 1103515245u + 12345u;
    return (int)((g_rand >> 1) & 0x7fffffff);
}

char* getenv(const char* name)
{
    (void)name;
    return (char*)0;
}

int system(const char* cmd)
{
    (void)cmd;
    return -1;
}

/* an in-place heap sort: no recursion, no allocation, O(n log n) always */
static void swap_bytes(uint8_t* a, uint8_t* b, size_t n)
{
    while (n--) { uint8_t t = *a; *a++ = *b; *b++ = t; }
}

static void sift(uint8_t* base, size_t root, size_t n, size_t size, int (*cmp)(const void*, const void*))
{
    for (;;)
    {
        size_t child = root * 2 + 1;
        if (child >= n) return;
        if (child + 1 < n && cmp(base + child * size, base + (child + 1) * size) < 0) ++child;
        if (cmp(base + root * size, base + child * size) >= 0) return;
        swap_bytes(base + root * size, base + child * size, size);
        root = child;
    }
}

void qsort(void* base, size_t n, size_t size, int (*cmp)(const void*, const void*))
{
    uint8_t* b = (uint8_t*)base;
    if (n < 2 || !size) return;
    for (size_t i = n / 2; i-- > 0;) sift(b, i, n, size, cmp);
    for (size_t end = n - 1; end > 0; --end)
    {
        swap_bytes(b, b + end * size, size);
        sift(b, 0, end, size, cmp);
    }
}

void* bsearch(const void* key, const void* base, size_t n, size_t size, int (*cmp)(const void*, const void*))
{
    size_t lo = 0, hi = n;
    while (lo < hi)
    {
        size_t mid = lo + (hi - lo) / 2;
        const uint8_t* e = (const uint8_t*)base + mid * size;
        int c = cmp(key, e);
        if (c == 0) return (void*)(uintptr_t)e;
        if (c < 0) hi = mid; else lo = mid + 1;
    }
    return (void*)0;
}

void* malloc(size_t n) { return rio_malloc(n); }
void* calloc(size_t n, size_t m) { return rio_calloc(n, m); }
void* realloc(void* p, size_t n) { return rio_realloc(p, n); }
void free(void* p) { rio_free(p); }
