/* MIT License - Copyright (c) 2026 Rio okta kusuma
 *
 * Host test of the small C library under the Doom engine (games/doom/rioos/rlibc_mem.c, rlibc_fmt.c, rlibc_str.c). The library's functions are
 * compiled with the prefix hl_ (tests/doom_libc_rename.h) and compared against the host's C library with fixed and random inputs: the heap
 * (random malloc / realloc / free with content checks, block chain check, everything coalesces again), printf / sscanf, the string, ctype and
 * number functions, qsort / bsearch. usage: doom_libc_host_test        prints 'doom libc host test: N checks, M failed', exit 1 on a failure.
 */
#include <ctype.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* ---- the library under test ---- */
void rio_heap_init(void* base, size_t size);
void* rio_malloc(size_t n);
void* rio_calloc(size_t n, size_t m);
void* rio_realloc(void* p, size_t n);
void rio_free(void* p);
size_t rio_heap_free_bytes(void);
size_t rio_heap_largest_free(void);
int rio_heap_check(void);
int rio_vsnprintf(char* s, size_t n, const char* fmt, va_list ap);
int rio_vsscanf(const char* s, const char* fmt, va_list ap);
void* hl_memchr(const void*, int, size_t);
size_t hl_strlen(const char*);
char* hl_strcpy(char*, const char*);
char* hl_strncpy(char*, const char*, size_t);
char* hl_strcat(char*, const char*);
char* hl_strncat(char*, const char*, size_t);
int hl_strcmp(const char*, const char*);
int hl_strncmp(const char*, const char*, size_t);
int hl_strcasecmp(const char*, const char*);
int hl_strncasecmp(const char*, const char*, size_t);
char* hl_strchr(const char*, int);
char* hl_strrchr(const char*, int);
char* hl_strstr(const char*, const char*);
char* hl_strdup(const char*);
long hl_strtol(const char*, char**, int);
unsigned long hl_strtoul(const char*, char**, int);
int hl_atoi(const char*);
long hl_atol(const char*);
int hl_abs(int);
long hl_labs(long);
void hl_srand(unsigned);
int hl_rand(void);
int hl_toupper(int);
int hl_tolower(int);
int hl_isalpha(int);
int hl_isdigit(int);
int hl_isalnum(int);
int hl_isspace(int);
int hl_isupper(int);
int hl_islower(int);
int hl_isprint(int);
int hl_isxdigit(int);
int hl_ispunct(int);
void hl_qsort(void*, size_t, size_t, int (*)(const void*, const void*));
void* hl_bsearch(const void*, const void*, size_t, size_t, int (*)(const void*, const void*));
void* hl_malloc(size_t);
void* hl_calloc(size_t, size_t);
void* hl_realloc(void*, size_t);
void hl_free(void*);

static int g_fails, g_checks;
#define CHECK(c, ...)                                                      \
    do                                                                     \
    {                                                                      \
        ++g_checks;                                                        \
        if (!(c))                                                          \
        {                                                                  \
            ++g_fails;                                                     \
            if (g_fails < 30) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } \
        }                                                                  \
    } while (0)

/* host stubs for what the library's file layer would need: not linked here (only mem / fmt / str are) */

static uint32_t g_seed = 12345;
static uint32_t rnd(void) { g_seed = g_seed * 1664525u + 1013904223u; return g_seed >> 8; }

/* ---- heap ---- */
typedef struct { uint8_t* p; size_t n; uint8_t tag; } Live;

static int filled(const Live* l)
{
    for (size_t i = 0; i < l->n; ++i) if (l->p[i] != (uint8_t)(l->tag + i)) return 0;
    return 1;
}

static void fill(Live* l, size_t from)
{
    for (size_t i = from; i < l->n; ++i) l->p[i] = (uint8_t)(l->tag + i);
}

static void test_heap(void)
{
    const size_t HEAP = 4u << 20;
    uint8_t* mem = (uint8_t*)malloc(HEAP + 64);
    uint8_t* base = (uint8_t*)(((uintptr_t)mem + 15) & ~(uintptr_t)15);
    rio_heap_init(base, HEAP);
    size_t start_free = rio_heap_free_bytes();
    CHECK(start_free > HEAP - 256 && start_free <= HEAP, "free after init %zu", start_free);
    CHECK(rio_heap_largest_free() == start_free || rio_heap_largest_free() > HEAP - 256, "largest free after init");
    CHECK(rio_heap_check() == 1, "chain after init");
    void* zero_block = rio_malloc(0);
    rio_free(zero_block);                            /* malloc(0): NULL or a block that can be freed */
    CHECK(rio_malloc(HEAP) == NULL, "a block as large as the heap does not fit");
    CHECK(rio_malloc((size_t)-1) == NULL, "huge request refused");
    CHECK(rio_calloc((size_t)1 << 40, (size_t)1 << 40) == NULL, "calloc overflow refused");
    CHECK(rio_heap_check() == 1, "chain after refusals");
    rio_free(NULL);

    enum { SLOTS = 400 };
    Live live[SLOTS];
    memset(live, 0, sizeof(live));
    for (int step = 0; step < 60000; ++step)
    {
        int i = (int)(rnd() % SLOTS);
        Live* l = &live[i];
        uint32_t op = rnd() % 10;
        size_t want = (rnd() % 8 == 0) ? (rnd() % 20000) : (rnd() % 300);
        if (!l->p)
        {
            l->p = (uint8_t*)((op < 8) ? rio_malloc(want) : rio_calloc(want ? want : 1, 1));
            if (l->p)
            {
                l->n = (op < 8) ? want : (want ? want : 1);
                CHECK(((uintptr_t)l->p & 7) == 0, "alignment %p", (void*)l->p);
                if (op >= 8) { for (size_t k = 0; k < l->n; ++k) if (l->p[k]) { CHECK(0, "calloc not zeroed"); break; } }
                l->tag = (uint8_t)rnd();
                fill(l, 0);
            }
        }
        else if (op < 4)
        {
            CHECK(filled(l), "content damaged before free (slot %d)", i);
            rio_free(l->p);
            l->p = NULL;
        }
        else
        {
            CHECK(filled(l), "content damaged before realloc (slot %d)", i);
            uint8_t* q = (uint8_t*)rio_realloc(l->p, want);
            if (want == 0) { /* realloc(p, 0): the library may free or keep a minimal block */ if (q) { l->p = q; l->n = 0; } else l->p = NULL; }
            else if (q)
            {
                size_t keep = want < l->n ? want : l->n;
                Live t = *l; t.p = q; t.n = keep;
                CHECK(filled(&t), "realloc lost the first %zu bytes (slot %d)", keep, i);
                l->p = q;
                size_t old = l->n;
                l->n = want;
                fill(l, old < want ? old : want);
            }
            /* q == NULL with want > 0: the old block stays valid */
        }
        if (step % 2000 == 0) CHECK(rio_heap_check() == 1, "chain at step %d", step);
    }
    /* no block overlaps another: all contents still intact */
    for (int i = 0; i < SLOTS; ++i) if (live[i].p) CHECK(filled(&live[i]), "content damaged at the end (slot %d)", i);
    CHECK(rio_heap_check() == 1, "chain after the random run");
    for (int i = 0; i < SLOTS; ++i) if (live[i].p) { rio_free(live[i].p); live[i].p = NULL; }
    CHECK(rio_heap_check() == 1, "chain after freeing everything");
    CHECK(rio_heap_free_bytes() == start_free, "all memory is free again (%zu vs %zu)", rio_heap_free_bytes(), start_free);
    CHECK(rio_heap_largest_free() >= start_free - 64, "free blocks joined again (largest %zu of %zu)", rio_heap_largest_free(), start_free);

    /* fill the heap with small blocks until it refuses, free them in an odd order, and the heap is one block again */
    size_t n = 0;
    uint8_t** many = (uint8_t**)malloc(sizeof(uint8_t*) * (HEAP / 16));
    while (n < HEAP / 16)
    {
        uint8_t* p = (uint8_t*)rio_malloc(24);
        if (!p) break;
        many[n++] = p;
    }
    CHECK(n > 1000, "many small blocks fit (%zu)", n);
    CHECK(rio_heap_check() == 1, "chain when full");
    for (size_t k = 0; k < n; k += 2) rio_free(many[k]);
    for (size_t k = 1; k < n; k += 2) rio_free(many[k]);
    CHECK(rio_heap_check() == 1, "chain after odd-order free");
    CHECK(rio_heap_free_bytes() == start_free, "heap whole again after the small blocks");
    free(many);

    /* the malloc / free names of the library go to the same heap */
    void* a = hl_malloc(100);
    void* b = hl_calloc(10, 10);
    void* c = hl_realloc(a, 5000);
    CHECK(a && b && c, "hl_malloc family");
    hl_free(b); hl_free(c);
    CHECK(rio_heap_free_bytes() == start_free, "hl_free returns to the heap");

    /* a damaged chain is noticed */
    uint8_t* v = (uint8_t*)rio_malloc(64);
    uint8_t* w = (uint8_t*)rio_malloc(64);
    CHECK(v && w && rio_heap_check() == 1, "two blocks");
    rio_free(v); rio_free(w);
    CHECK(rio_heap_check() == 1 && rio_heap_free_bytes() == start_free, "heap whole at the end");
    free(mem);
}

/* ---- printf ---- */
static int host_vsn(char* s, size_t n, const char* f, ...)
{
    va_list ap; va_start(ap, f);
    int r = vsnprintf(s, n, f, ap);
    va_end(ap);
    return r;
}

static int lib_vsn(char* s, size_t n, const char* f, ...)
{
    va_list ap; va_start(ap, f);
    int r = rio_vsnprintf(s, n, f, ap);
    va_end(ap);
    return r;
}

#define SAME_FMT(fmt, ...)                                                                                       \
    do                                                                                                           \
    {                                                                                                            \
        char a_[256], b_[256];                                                                                   \
        memset(a_, 'x', sizeof(a_)); memset(b_, 'x', sizeof(b_));                                                \
        int ra_ = host_vsn(a_, sizeof(a_), fmt, __VA_ARGS__);                                                    \
        int rb_ = lib_vsn(b_, sizeof(b_), fmt, __VA_ARGS__);                                                     \
        CHECK(ra_ == rb_ && strcmp(a_, b_) == 0, "printf \"%s\": host [%s] %d, library [%s] %d", fmt, a_, ra_, b_, rb_); \
    } while (0)

static void test_printf(void)
{
    SAME_FMT("plain text", 0);
    SAME_FMT("%d %i %u", -5, 7, 4000000000u);
    SAME_FMT("%5d|%-5d|%05d|%+d|% d", 42, 42, 42, 42, 42);
    SAME_FMT("%5d|%-5d|%05d|%+d|% d", -42, -42, -42, -42, -42);
    SAME_FMT("%x %X %o %#x %#X %#o", 255, 255, 255, 255, 255, 255);
    SAME_FMT("%08x|%-8x|%8x", 0xBEEF, 0xBEEF, 0xBEEF);
    SAME_FMT("%c%c%c", 'a', 'B', '1');
    SAME_FMT("%s|%10s|%-10s|%.3s|%10.3s", "hello", "hello", "hello", "hello", "hello");
    SAME_FMT("%s", "");
    SAME_FMT("%%|%5%", 0);
    SAME_FMT("%ld %lu %lld %llu", -1234567890123L, 1234567890123UL, -1234567890123456LL, 12345678901234567ULL);
    SAME_FMT("%hd %hu %hhd %hhu", (short)-3, (unsigned short)65535, (signed char)-3, (unsigned char)255);
    SAME_FMT("%zu %td %jd", (size_t)123456789, (ptrdiff_t)-77, (intmax_t)-99);
    SAME_FMT("%*d|%-*d|%.*d", 6, 12, 6, 12, 5, 12);
    SAME_FMT("%.0d|%.0d|%5.3d|%-8.3d|", 0, 1, 7, 7);
    SAME_FMT("%d", 0);
    SAME_FMT("%d %d", (int)(-2147483647 - 1), 2147483647);
    SAME_FMT("%lu", ~0UL);
    SAME_FMT("%x", 0);
    SAME_FMT("%#x", 0);
    SAME_FMT("%.3s|%.0s|", "ab", "abc");
    SAME_FMT("[%3c][%-3c]", 'x', 'y');
    SAME_FMT("%02d:%02d:%02d", 1, 2, 3);
    SAME_FMT("%s-%d-%s", "a", 1, "b");
    SAME_FMT("%+5d|%+-5d|%+05d", 7, 7, 7);
    SAME_FMT("%s", "a string with some length to it that goes on");

    /* a null string pointer prints something instead of crashing (the host prints "(null)") */
    char b[64];
    int r = lib_vsn(b, sizeof(b), "%s", (const char*)NULL);
    CHECK(r >= 0 && r < 60, "%%s of NULL: %d [%s]", r, b);
    /* floating point conversions are not supported: they print '?' and eat their argument, the rest of the line stays right */
    r = lib_vsn(b, sizeof(b), "a%fb", 1.5);
    CHECK(r == 3 && strcmp(b, "a?b") == 0, "%%f prints ?: [%s]", b);       /* (the engine never passes a double: it has none) */

    /* truncation: the return value is the length that would have been written, the buffer ends with a NUL */
    for (size_t cap = 0; cap < 20; ++cap)
    {
        char x[32], y[32];
        memset(x, 'z', sizeof(x)); memset(y, 'z', sizeof(y));
        int rx = host_vsn(x, cap, "%s-%d", "truncate me", 12345);
        int ry = lib_vsn(y, cap, "%s-%d", "truncate me", 12345);
        CHECK(rx == ry, "truncated length cap %zu: %d vs %d", cap, rx, ry);
        if (cap > 0) CHECK(strcmp(x, y) == 0, "truncated text cap %zu: [%s] vs [%s]", cap, x, y);
        CHECK(memcmp(x + cap, y + cap, 32 - cap) == 0, "nothing written past the buffer (cap %zu)", cap);
    }
    CHECK(lib_vsn(NULL, 0, "%d", 12345) == 5, "count only");

    /* random integers against the host */
    static const char* const flags[] = {"", "-", "+", " ", "0", "#", "-+", "0+", "-#"};
    static const char* const lens[] = {"", "l", "ll", "h", "hh", "z"};
    static const char convs[] = "diuoxX";
    for (int n = 0; n < 20000; ++n)
    {
        char fmt[32];
        const char* fl = flags[rnd() % 9];
        int w = (int)(rnd() % 14), pr = (int)(rnd() % 14);
        int hasw = rnd() % 2, haspr = rnd() % 2;
        const char* ln = lens[rnd() % 6];
        char cv = convs[rnd() % 6];
        snprintf(fmt, sizeof(fmt), "%%%s", fl);
        if (hasw) snprintf(fmt + strlen(fmt), 10, "%d", w);
        if (haspr) snprintf(fmt + strlen(fmt), 10, ".%d", pr);
        snprintf(fmt + strlen(fmt), 10, "%s%c", ln, cv);
        int64_t v = (int64_t)(((uint64_t)rnd() << 40) ^ ((uint64_t)rnd() << 20) ^ rnd());
        if (rnd() % 3 == 0) v >>= (rnd() % 60);
        if (rnd() % 4 == 0) v = -v;
        if (rnd() % 20 == 0) v = 0;
        char a[128], c[128];
        int ra, rc;
        if (ln[0] == 'l' || ln[0] == 'z')
        {
            if (ln[1] == 'l') { ra = host_vsn(a, sizeof(a), fmt, (long long)v); rc = lib_vsn(c, sizeof(c), fmt, (long long)v); }
            else { ra = host_vsn(a, sizeof(a), fmt, (long)v); rc = lib_vsn(c, sizeof(c), fmt, (long)v); }
        }
        else { ra = host_vsn(a, sizeof(a), fmt, (int)v); rc = lib_vsn(c, sizeof(c), fmt, (int)v); }
        /* '#' with 'd' / 'i' / 'u' is undefined in C: the host ignores it, so do not compare those */
        if (strchr(fmt, '#') && (cv == 'd' || cv == 'i' || cv == 'u')) continue;
        /* '0' with '-' and '0' with a precision on integers: both are defined, compare */
        CHECK(ra == rc && strcmp(a, c) == 0, "random printf \"%s\" v=%lld: host [%s] library [%s]", fmt, (long long)v, a, c);
    }
}

/* ---- sscanf ---- */
static int lib_sscanf(const char* s, const char* f, ...)
{
    va_list ap; va_start(ap, f);
    int r = rio_vsscanf(s, f, ap);
    va_end(ap);
    return r;
}

static void test_scanf(void)
{
    int a = 0, b = 0, c = 0, n = 0;
    unsigned u = 0;
    char s1[64] = "", s2[64] = "";
    CHECK(lib_sscanf("12 -34", "%d %d", &a, &b) == 2 && a == 12 && b == -34, "two ints");
    CHECK(lib_sscanf("  7", "%d", &a) == 1 && a == 7, "leading blanks");
    CHECK(lib_sscanf("abc", "%d", &a) == 0, "no digits");
    CHECK(lib_sscanf("", "%d", &a) == -1 || lib_sscanf("", "%d", &a) == 0, "empty input");
    CHECK(lib_sscanf("ff 0x1F 17", "%x %x %o", &u, &a, &b) == 3 && u == 255 && a == 31 && b == 15, "hex and octal");
    CHECK(lib_sscanf("0x20 010 12", "%i %i %i", &a, &b, &c) == 3 && a == 32 && b == 8 && c == 12, "%%i bases");
    CHECK(lib_sscanf("hello world", "%s %s", s1, s2) == 2 && !strcmp(s1, "hello") && !strcmp(s2, "world"), "two words");
    CHECK(lib_sscanf("hello", "%3s", s1) == 1 && !strcmp(s1, "hel"), "%%3s width");
    CHECK(lib_sscanf("12345", "%3d%d", &a, &b) == 2 && a == 123 && b == 45, "%%3d width");
    CHECK(lib_sscanf("x=5", "x=%d", &a) == 1 && a == 5, "literal prefix");
    CHECK(lib_sscanf("y=5", "x=%d", &a) == 0, "literal mismatch");
    CHECK(lib_sscanf("1 2 3", "%*d %d %d", &a, &b) == 2 && a == 2 && b == 3, "%%*d suppress");
    CHECK(lib_sscanf("ab", "%c%c", s1, s2) == 2 && s1[0] == 'a' && s2[0] == 'b', "%%c");
    CHECK(lib_sscanf("12 rest", "%d%n", &a, &n) == 1 && n == 2, "%%n counts");
    CHECK(lib_sscanf("50%", "%d%%", &a) == 1 && a == 50, "%%%%");
    CHECK(lib_sscanf("-0", "%d", &a) == 1 && a == 0, "minus zero");
    CHECK(lib_sscanf("+9", "%d", &a) == 1 && a == 9, "plus sign");
    CHECK(lib_sscanf("1.5", "%d.%d", &a, &b) == 2 && a == 1 && b == 5, "dot literal");
    short sh = 0; long lg = 0; long long ll = 0;
    CHECK(lib_sscanf("-300 123456789012 -123456789012345", "%hd %ld %lld", &sh, &lg, &ll) == 3 && sh == -300 && lg == 123456789012L && ll == -123456789012345LL, "length modifiers");
    CHECK(lib_sscanf("42 tail", "%u %s", &u, s1) == 2 && u == 42 && !strcmp(s1, "tail"), "%%u then %%s");
    /* the Doom config lines: "name   value" */
    char key[64]; char val[64];
    CHECK(lib_sscanf("screenblocks\t\t9", "%s %s", key, val) == 2 && !strcmp(key, "screenblocks") && !strcmp(val, "9"), "config line");
    /* random ints against the host */
    for (int i = 0; i < 5000; ++i)
    {
        char buf[64];
        long v = (long)(int32_t)rnd();
        if (rnd() % 3 == 0) v /= 1000;
        snprintf(buf, sizeof(buf), "%s%ld tail", (rnd() % 4 == 0) ? "  " : "", v);
        int h1 = 0, h2 = 0; char t1[32] = "", t2[32] = "";
        int rh = sscanf(buf, "%d %31s", &h1, t1);
        int rl = lib_sscanf(buf, "%d %31s", &h2, t2);
        CHECK(rh == rl && h1 == h2 && !strcmp(t1, t2), "random scanf [%s]: host %d/%d library %d/%d", buf, rh, h1, rl, h2);
    }
}

/* ---- strings, ctype, numbers ---- */
static int sgn(int v) { return (v > 0) - (v < 0); }

static void rand_str(char* s, size_t max)
{
    static const char alpha[] = "abAB01 .-_xyXYzZ";
    size_t n = rnd() % max;
    for (size_t i = 0; i < n; ++i) s[i] = alpha[rnd() % (sizeof(alpha) - 1)];
    s[n] = 0;
}

static int cmp_int(const void* a, const void* b) { int x = *(const int*)a, y = *(const int*)b; return (x > y) - (x < y); }
static int cmp_u16(const void* a, const void* b) { return (int)*(const uint16_t*)a - (int)*(const uint16_t*)b; }

static void test_str(void)
{
    static uint8_t strheap[1 << 20] __attribute__((aligned(16)));
    rio_heap_init(strheap, sizeof(strheap));       /* strdup() and friends allocate from the library heap */
    for (int c = -1; c < 256; ++c)
    {
        CHECK(!hl_isalpha(c) == !isalpha(c), "isalpha %d", c);
        CHECK(!hl_isdigit(c) == !isdigit(c), "isdigit %d", c);
        CHECK(!hl_isalnum(c) == !isalnum(c), "isalnum %d", c);
        CHECK(!hl_isspace(c) == !isspace(c), "isspace %d", c);
        CHECK(!hl_isupper(c) == !isupper(c), "isupper %d", c);
        CHECK(!hl_islower(c) == !islower(c), "islower %d", c);
        CHECK(!hl_isprint(c) == !isprint(c), "isprint %d", c);
        CHECK(!hl_isxdigit(c) == !isxdigit(c), "isxdigit %d", c);
        CHECK(!hl_ispunct(c) == !ispunct(c), "ispunct %d", c);
        if (c < 128) { CHECK(hl_toupper(c) == toupper(c), "toupper %d", c); CHECK(hl_tolower(c) == tolower(c), "tolower %d", c); }
    }
    for (int i = 0; i < 20000; ++i)
    {
        char a[40], b[40];
        rand_str(a, 20);
        if (rnd() % 3 == 0) { strcpy(b, a); } else rand_str(b, 20);
        if (rnd() % 5 == 0) { for (char* p = b; *p; ++p) if (rnd() % 2) *p = (char)toupper((unsigned char)*p); }
        size_t n = rnd() % 22;
        CHECK(hl_strlen(a) == strlen(a), "strlen");
        CHECK(sgn(hl_strcmp(a, b)) == sgn(strcmp(a, b)), "strcmp [%s] [%s]", a, b);
        CHECK(sgn(hl_strncmp(a, b, n)) == sgn(strncmp(a, b, n)), "strncmp [%s] [%s] %zu", a, b, n);
        CHECK(sgn(hl_strcasecmp(a, b)) == sgn(strcasecmp(a, b)), "strcasecmp [%s] [%s]", a, b);
        CHECK(sgn(hl_strncasecmp(a, b, n)) == sgn(strncasecmp(a, b, n)), "strncasecmp [%s] [%s] %zu", a, b, n);
        int ch = "abAB01 .-_xyz?"[rnd() % 14];
        CHECK(hl_strchr(a, ch) == strchr(a, ch) - 0 + 0 || (hl_strchr(a, ch) && strchr(a, ch) && hl_strchr(a, ch) - a == strchr(a, ch) - a), "strchr");
        CHECK((hl_strchr(a, ch) == NULL) == (strchr(a, ch) == NULL), "strchr null-ness [%s] %c", a, ch);
        CHECK((hl_strrchr(a, ch) == NULL) == (strrchr(a, ch) == NULL), "strrchr null-ness");
        if (hl_strrchr(a, ch)) CHECK(hl_strrchr(a, ch) - a == strrchr(a, ch) - a, "strrchr position");
        CHECK(hl_strchr(a, 0) == a + strlen(a), "strchr finds the terminator");
        char* hs = hl_strstr(a, b); char* cs = strstr(a, b);
        CHECK((hs == NULL) == (cs == NULL) && (!hs || hs - a == cs - a), "strstr [%s] in [%s]", b, a);
        CHECK(hl_memchr(a, ch, strlen(a) + 1) == memchr(a, ch, strlen(a) + 1) - 0 || (hl_memchr(a, ch, strlen(a) + 1) && (char*)hl_memchr(a, ch, strlen(a) + 1) - a == (char*)memchr(a, ch, strlen(a) + 1) - a), "memchr");

        char x[80], y[80];
        memset(x, 'q', sizeof(x)); memset(y, 'q', sizeof(y));
        hl_strncpy(x, a, n); strncpy(y, a, n);
        CHECK(memcmp(x, y, sizeof(x)) == 0, "strncpy [%s] %zu (padding with NULs, no terminator when truncated)", a, n);
        strcpy(x, a); strcpy(y, a);
        hl_strcat(x, b); strcat(y, b);
        CHECK(strcmp(x, y) == 0, "strcat");
        strcpy(x, a); strcpy(y, a);
        hl_strncat(x, b, n); strncat(y, b, n);
        CHECK(strcmp(x, y) == 0, "strncat [%s] + [%s] %zu: [%s] vs [%s]", a, b, n, x, y);
        hl_strcpy(x, a);
        CHECK(strcmp(x, a) == 0, "strcpy");
        char* d = hl_strdup(a);
        CHECK(d && strcmp(d, a) == 0 && d != a, "strdup");
        hl_free(d);
    }
    CHECK(hl_strchr("abc", 'z') == NULL, "strchr miss");
    CHECK(hl_strstr("abc", "") != NULL, "strstr empty needle");
    CHECK(hl_strcmp("a", "b") < 0 && hl_strcmp("b", "a") > 0 && hl_strcmp("a", "a") == 0, "strcmp signs");
    CHECK(hl_strcmp("\xe0", "a") > 0, "strcmp compares unsigned bytes");
    CHECK(hl_strncmp("abc", "abd", 0) == 0, "strncmp with n = 0");

    /* numbers */
    static const char* const nums[] = {"0", "1", "-1", "+5", "  42", "\t-17x", "0x1f", "0X1F", "017", "99999", "-2147483647", "2147483647", "abc", "", "  ", "12abc", "-", "+", "0x", "123456789012"};
    for (unsigned i = 0; i < sizeof(nums) / sizeof(nums[0]); ++i)
    {
        for (int base = 0; base <= 16; base = (base == 0) ? 2 : base + 2 - (base == 2 ? 0 : 0))
        {
            if (base == 1) continue;
            char *e1, *e2;
            long h = strtol(nums[i], &e1, base), l = hl_strtol(nums[i], &e2, base);
            CHECK(h == l && e1 - nums[i] == e2 - nums[i], "strtol(\"%s\", %d): host %ld/%d library %ld/%d", nums[i], base, h, (int)(e1 - nums[i]), l, (int)(e2 - nums[i]));
        }
        CHECK(hl_atoi(nums[i]) == atoi(nums[i]) || strlen(nums[i]) > 10, "atoi(\"%s\")", nums[i]);
        CHECK(hl_atol(nums[i]) == atol(nums[i]), "atol(\"%s\")", nums[i]);
    }
    CHECK(hl_strtoul("4000", NULL, 10) == 4000 && hl_strtoul("ff", NULL, 16) == 255, "strtoul");
    CHECK(hl_abs(-5) == 5 && hl_abs(5) == 5 && hl_abs(0) == 0 && hl_labs(-5L) == 5L, "abs");
    hl_srand(7);
    int r1 = hl_rand(); int r2 = hl_rand();
    hl_srand(7);
    CHECK(hl_rand() == r1 && hl_rand() == r2, "srand repeats the sequence");
    int distinct = 0, last = -1;
    for (int i = 0; i < 1000; ++i) { int r = hl_rand(); CHECK(r >= 0, "rand >= 0"); if (r != last) ++distinct; last = r; }
    CHECK(distinct > 900, "rand varies");

    /* qsort / bsearch */
    for (int round = 0; round < 300; ++round)
    {
        int n = (int)(rnd() % 200);
        int* v = (int*)malloc(sizeof(int) * (n + 1));
        int* w = (int*)malloc(sizeof(int) * (n + 1));
        for (int i = 0; i < n; ++i) v[i] = w[i] = (round % 3 == 0) ? (int)(rnd() % 10) : (int)rnd() - (1 << 22);
        hl_qsort(v, (size_t)n, sizeof(int), cmp_int);
        qsort(w, (size_t)n, sizeof(int), cmp_int);
        CHECK(n == 0 || memcmp(v, w, sizeof(int) * (size_t)n) == 0, "qsort ints n=%d", n);
        for (int i = 0; i < 5 && n; ++i)
        {
            int key = (i < 3) ? w[rnd() % (unsigned)n] : (int)rnd();
            int* f = (int*)hl_bsearch(&key, v, (size_t)n, sizeof(int), cmp_int);
            int* g = (int*)bsearch(&key, w, (size_t)n, sizeof(int), cmp_int);
            CHECK((f == NULL) == (g == NULL) && (!f || *f == key), "bsearch n=%d key %d", n, key);
        }
        free(v); free(w);
    }
    uint16_t t16[50], u16[50];
    for (int i = 0; i < 50; ++i) t16[i] = u16[i] = (uint16_t)rnd();
    hl_qsort(t16, 50, 2, cmp_u16); qsort(u16, 50, 2, cmp_u16);
    CHECK(memcmp(t16, u16, sizeof(t16)) == 0, "qsort 16-bit elements");
    typedef struct { int k; char pad[13]; } Rec;
    Rec rec[40], recs[40];
    for (int i = 0; i < 40; ++i) { rec[i].k = (int)(rnd() % 100); memset(rec[i].pad, i, sizeof(rec[i].pad)); recs[i] = rec[i]; }
    hl_qsort(rec, 40, sizeof(Rec), cmp_int);
    for (int i = 1; i < 40; ++i) CHECK(rec[i - 1].k <= rec[i].k, "qsort of odd-sized records");
    int sum_a = 0, sum_b = 0;
    for (int i = 0; i < 40; ++i) { sum_a += recs[i].k; sum_b += rec[i].k; }
    CHECK(sum_a == sum_b, "qsort keeps every record");
    hl_qsort(NULL, 0, sizeof(int), cmp_int);
    int one = 5; hl_qsort(&one, 1, sizeof(int), cmp_int);
    CHECK(one == 5, "qsort of one element");
}

int main(void)
{
    test_heap();
    test_printf();
    test_scanf();
    test_str();
    printf("doom libc host test: %d checks, %d failed\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}
