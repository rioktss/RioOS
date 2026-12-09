/* MIT License - Copyright (c) 2026 Rio okta kusuma
 *
 * RioOS Doom port: the engine's heap. One block handed over by the kernel (rio_heap_init), first fit with boundary tags and
 * coalescing, 16 byte alignment. Doom takes one big zone at start and a few small blocks; this is not meant to be fast.
 */
#include "rlibc_priv.h"

#define ALIGN 16u
#define USED 1u

typedef struct Blk
{
    size_t size;           /* total size of the block including this header; bit 0 = in use */
    size_t prev;           /* total size of the block before this one (0 for the first) */
} Blk;

#define HDR ((size_t)sizeof(Blk))          /* 16 */
#define MIN_BLK (HDR + 32u)

/* a free block keeps its list links in the payload */
typedef struct FreeLinks
{
    struct Blk* next;
    struct Blk* prevf;
} FreeLinks;

static uint8_t* g_base;
static size_t g_size;
static Blk* g_free;                         /* doubly linked list of free blocks */

static size_t blk_size(const Blk* b) { return b->size & ~(size_t)USED; }
static int blk_used(const Blk* b) { return (int)(b->size & USED); }
static FreeLinks* links(Blk* b) { return (FreeLinks*)(void*)((uint8_t*)b + HDR); }
static Blk* blk_next(Blk* b)
{
    uint8_t* n = (uint8_t*)b + blk_size(b);
    return n < g_base + g_size ? (Blk*)(void*)n : (Blk*)0;
}
static Blk* blk_prev(Blk* b) { return b->prev ? (Blk*)(void*)((uint8_t*)b - b->prev) : (Blk*)0; }

static void list_add(Blk* b)
{
    FreeLinks* l = links(b);
    l->next = g_free;
    l->prevf = (Blk*)0;
    if (g_free) links(g_free)->prevf = b;
    g_free = b;
}

static void list_del(Blk* b)
{
    FreeLinks* l = links(b);
    if (l->prevf) links(l->prevf)->next = l->next; else g_free = l->next;
    if (l->next) links(l->next)->prevf = l->prevf;
}

void rio_heap_init(void* base, size_t size)
{
    uintptr_t a = ((uintptr_t)base + (ALIGN - 1)) & ~(uintptr_t)(ALIGN - 1);
    size_t lost = (size_t)(a - (uintptr_t)base);
    g_base = (uint8_t*)a;
    g_size = size > lost ? (size - lost) & ~(size_t)(ALIGN - 1) : 0;
    g_free = (Blk*)0;
    if (g_size < MIN_BLK) { g_size = 0; return; }
    Blk* b = (Blk*)(void*)g_base;
    b->size = g_size;
    b->prev = 0;
    list_add(b);
}

void* rio_malloc(size_t n)
{
    if (n == 0) n = 1;
    if (n > g_size) return (void*)0;
    size_t need = (n + HDR + (ALIGN - 1)) & ~(size_t)(ALIGN - 1);
    if (need < MIN_BLK) need = MIN_BLK;
    for (Blk* b = g_free; b; b = links(b)->next)
    {
        size_t sz = blk_size(b);
        if (sz < need) continue;
        list_del(b);
        if (sz - need >= MIN_BLK)
        {
            Blk* rest = (Blk*)(void*)((uint8_t*)b + need);
            rest->size = sz - need;
            rest->prev = need;
            Blk* after = blk_next(rest);
            if (after) after->prev = rest->size;
            b->size = need | USED;
            list_add(rest);
        }
        else
        {
            b->size = sz | USED;
        }
        return (uint8_t*)b + HDR;
    }
    return (void*)0;
}

void rio_free(void* p)
{
    if (!p) return;
    Blk* b = (Blk*)(void*)((uint8_t*)p - HDR);
    if ((uint8_t*)b < g_base || (uint8_t*)b >= g_base + g_size || !blk_used(b)) return;     /* not ours / freed twice: ignore */
    b->size &= ~(size_t)USED;
    Blk* n = blk_next(b);
    if (n && !blk_used(n))
    {
        list_del(n);
        b->size += blk_size(n);
    }
    Blk* pv = blk_prev(b);
    if (pv && !blk_used(pv))
    {
        list_del(pv);
        pv->size += blk_size(b);
        b = pv;
    }
    Blk* after = blk_next(b);
    if (after) after->prev = blk_size(b);
    list_add(b);
}

void* rio_calloc(size_t n, size_t m)
{
    if (m && n > (size_t)-1 / m) return (void*)0;
    size_t total = n * m;
    uint8_t* p = (uint8_t*)rio_malloc(total);
    if (p) for (size_t i = 0; i < total; ++i) p[i] = 0;
    return p;
}

void* rio_realloc(void* p, size_t n)
{
    if (!p) return rio_malloc(n);
    if (n == 0) { rio_free(p); return (void*)0; }
    Blk* b = (Blk*)(void*)((uint8_t*)p - HDR);
    size_t have = blk_size(b) - HDR;
    if (n <= have) return p;
    uint8_t* q = (uint8_t*)rio_malloc(n);
    if (!q) return (void*)0;
    const uint8_t* s = (const uint8_t*)p;
    for (size_t i = 0; i < have; ++i) q[i] = s[i];
    rio_free(p);
    return q;
}

size_t rio_heap_free_bytes(void)
{
    size_t t = 0;
    for (Blk* b = g_free; b; b = links(b)->next) t += blk_size(b);
    return t;
}

size_t rio_heap_largest_free(void)
{
    size_t t = 0;
    for (Blk* b = g_free; b; b = links(b)->next) if (blk_size(b) > t) t = blk_size(b);
    return t;
}

int rio_heap_check(void)
{
    size_t total = 0, prev = 0, freec = 0, freel = 0;
    Blk* b = g_size ? (Blk*)(void*)g_base : (Blk*)0;
    while (b)
    {
        size_t sz = blk_size(b);
        if (sz < MIN_BLK || (sz & (ALIGN - 1)) || b->prev != prev) return 0;
        if (!blk_used(b)) { ++freec; if (prev && !(b->prev && 0)) { /* two free blocks in a row are never allowed */ } }
        prev = sz;
        total += sz;
        b = blk_next(b);
    }
    if (total != g_size) return 0;
    for (Blk* f = g_free; f; f = links(f)->next) { ++freel; if (blk_used(f)) return 0; }
    /* no two neighbouring free blocks */
    b = g_size ? (Blk*)(void*)g_base : (Blk*)0;
    int last_free = 0;
    while (b)
    {
        int fr = !blk_used(b);
        if (fr && last_free) return 0;
        last_free = fr;
        b = blk_next(b);
    }
    return freec == freel;
}
