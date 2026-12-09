/* MIT License - Copyright (c) 2026 Rio okta kusuma
 *
 * RioOS Doom port: runs the Doom engine (games/doom/engine, doomgeneric, GPL-2) inside the kernel as a cooperative task of the GUI.
 *
 *  - The engine never runs on its own: the Doom app calls rio_doom_step() every GUI frame and the engine does one game tic when one is
 *    due (35 per second). The engine's own "wait for the next tic" loop is never entered, so the GUI is never blocked.
 *  - The engine's static state (its .data and .bss, collected by the linker script between __doom_state_start and __doom_state_end)
 *    is saved before the first start and restored before every later one, so the game can be left and entered again.
 *  - exit() and I_Error() of the engine jump back here (__builtin_longjmp) instead of ending the kernel.
 *  - The engine's malloc is a private heap of one block (rlibc_mem.c) that is given back when the game stops.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include "rio_doom.h"
#include "rlibc_priv.h"
#include "../engine/doomgeneric.h"
#include "../engine/doomkeys.h"

extern uint8_t __doom_state_start[];
extern uint8_t __doom_state_end[];

/* engine symbols we touch */
extern int I_GetTime(void);
extern void D_ResyncTiming(void);
extern int key_prevweapon, key_nextweapon;
extern int gamestate;                 /* gamestate_t: GS_LEVEL = 0 */
extern int menuactive;
extern int paused;
extern uint32_t colors[256];          /* struct color { b, g, r, a } of i_video.c: 0x00RRGGBB in a little endian word */
extern int usegamma;

#define HEAP_PREFERRED (14u << 20)
#define HEAP_FALLBACK (10u << 20)
#define KEYQ 128

static int g_state = RIO_DOOM_OFF;
static char g_msg[200];
static uint64_t g_jb[13];
extern int rio_setjmp(uint64_t buf[13]) __attribute__((returns_twice));
extern void rio_longjmp(uint64_t buf[13], int val) __attribute__((noreturn));
static uint8_t* g_snap;               /* pristine copy of the engine's static state */
static void* g_heap;
static size_t g_heap_size;
static uint32_t g_frames, g_tics;
static int g_last_tic = -1;
static uint32_t g_pal[256];
static int g_in_engine;
static const char* g_wad;

typedef struct KeyEv { uint8_t down, key; } KeyEv;
static KeyEv g_q[KEYQ];
static unsigned g_qh, g_qt;

/* ---- what the engine asks of the platform (doomgeneric.h) ---- */
void DG_Init(void) {}

void DG_DrawFrame(void)
{
    for (int i = 0; i < 256; ++i) g_pal[i] = 0xFF000000u | (colors[i] & 0x00FFFFFFu);
    ++g_frames;
}

void DG_SleepMs(uint32_t ms) { (void)ms; }                      /* the app never lets the engine wait */
uint32_t DG_GetTicksMs(void) { return rio_host_millis(); }

int DG_GetKey(int* pressed, unsigned char* key)
{
    if (g_qh == g_qt) return 0;
    KeyEv e = g_q[g_qt % KEYQ];
    ++g_qt;
    *pressed = e.down;
    *key = e.key;
    return 1;
}

void DG_SetWindowTitle(const char* title) { (void)title; }

void rio_doom_key(int doomkey, int down)
{
    if (g_state != RIO_DOOM_RUNNING) return;
    if (g_qh - g_qt >= KEYQ) return;                            /* full: the engine is not reading (never happens in a frame loop) */
    g_q[g_qh % KEYQ].down = down ? 1 : 0;
    g_q[g_qh % KEYQ].key = (uint8_t)doomkey;
    ++g_qh;
}

/* ---- leaving the engine ---- */
static void engine_exit(int code)
{
    g_msg[0] = 0;
    if (code != 0)
    {
        const char* e = rio_files_error_text();
        size_t n = strlen(e);
        if (n >= sizeof(g_msg)) n = sizeof(g_msg) - 1;
        memcpy(g_msg, e, n);
        g_msg[n] = 0;
        if (!g_msg[0]) snprintf(g_msg, sizeof(g_msg), "Doom stopped (code %d)", code);
        g_state = RIO_DOOM_ERROR;
    }
    else
    {
        g_state = RIO_DOOM_ENDED;
    }
    if (g_in_engine) rio_longjmp(g_jb, 1);
    for (;;) {}                     /* exit() outside the engine cannot happen: the hook is only installed while it runs */
}

static void release_heap(void)
{
    if (g_heap) rio_host_free(g_heap);
    g_heap = (void*)0;
    g_heap_size = 0;
}

static const char* const k_wads[] = {
    "doom2.wad", "doom.wad", "doom1.wad", "plutonia.wad", "tnt.wad", "freedoom2.wad", "freedoom1.wad", "freedm.wad", "chex.wad", "hacx.wad", 0
};

void rio_doom_stop(void)
{
    if (g_state == RIO_DOOM_RUNNING) rio_files_flush_log();
    rio_files_reset();
    release_heap();
    g_qh = g_qt = 0;
    if (g_state == RIO_DOOM_RUNNING) g_state = RIO_DOOM_OFF;
}

int rio_doom_start(void)
{
    if (g_state == RIO_DOOM_RUNNING) return 0;
    g_msg[0] = 0;
    rio_files_clear_error();
    size_t n = (size_t)(__doom_state_end - __doom_state_start);
    if (!g_snap)
    {
        g_snap = (uint8_t*)rio_host_alloc(n);
        if (!g_snap)
        {
            snprintf(g_msg, sizeof(g_msg), "Not enough memory to start Doom");
            g_state = RIO_DOOM_ERROR;
            return -1;
        }
        memcpy(g_snap, __doom_state_start, n);
    }
    else
    {
        memcpy(__doom_state_start, g_snap, n);
    }
    rio_files_reset();
    g_qh = g_qt = 0;
    g_frames = g_tics = 0;
    g_last_tic = -1;
    memset(g_pal, 0, sizeof(g_pal));

    /* which IWAD: a WAD of the game folder (first in the list that exists), otherwise the one built into the kernel */
    const char* bname = (const char*)0;
    unsigned long bsize = 0;
    const void* bw = rio_host_embedded_wad(&bsize, &bname);
    g_wad = (const char*)0;
    for (int i = 0; k_wads[i]; ++i) if (rio_host_file_size(k_wads[i]) >= 12) { g_wad = k_wads[i]; break; }
    if (!g_wad && bw && bname) g_wad = bname;
    if (!g_wad)
    {
        snprintf(g_msg, sizeof(g_msg), "No WAD: put doom1.wad (or doom.wad, doom2.wad) into ~/games/doom");
        g_state = RIO_DOOM_ERROR;
        return -1;
    }
    rio_files_select_wad(g_wad);

    g_heap_size = HEAP_PREFERRED;
    g_heap = rio_host_alloc(g_heap_size);
    if (!g_heap)
    {
        g_heap_size = HEAP_FALLBACK;
        g_heap = rio_host_alloc(g_heap_size);
    }
    if (!g_heap)
    {
        g_heap_size = 0;
        snprintf(g_msg, sizeof(g_msg), "Not enough memory to start Doom");
        g_state = RIO_DOOM_ERROR;
        return -1;
    }
    rio_heap_init(g_heap, g_heap_size);

    static char* argv[8];
    static char zone[8];
    snprintf(zone, sizeof(zone), "%u", (unsigned)((g_heap_size >> 20) - 2));      /* the zone is one block; the rest is for the engine's small allocations */
    argv[0] = (char*)"doom";
    argv[1] = (char*)"-iwad";
    argv[2] = (char*)g_wad;
    argv[3] = (char*)"-mb";
    argv[4] = zone;
    argv[5] = (char*)0;

    rio_files_set_exit_hook(engine_exit);
    g_state = RIO_DOOM_RUNNING;
    g_in_engine = 1;
    if (rio_setjmp(g_jb) == 0)
    {
        doomgeneric_Create(5, argv);
        g_in_engine = 0;
        key_prevweapon = '[';
        key_nextweapon = ']';
        D_ResyncTiming();
        return 0;
    }
    g_in_engine = 0;
    /* the engine ended while starting (missing WAD, bad data, ...): g_state and g_msg were set by engine_exit */
    rio_files_reset();
    release_heap();
    return -1;
}

int rio_doom_step(void)
{
    if (g_state != RIO_DOOM_RUNNING) return 0;
    int t = I_GetTime();
    if (t == g_last_tic) return 0;
    g_last_tic = t;
    uint32_t before = g_frames;
    g_in_engine = 1;
    if (rio_setjmp(g_jb) == 0)
    {
        doomgeneric_Tick();
        g_in_engine = 0;
        ++g_tics;
        return g_frames != before;
    }
    g_in_engine = 0;
    rio_files_reset();
    release_heap();
    return 1;
}

void rio_doom_resync(void)
{
    if (g_state != RIO_DOOM_RUNNING) return;
    D_ResyncTiming();
    g_last_tic = -1;
}

int rio_doom_state(void) { return g_state; }
const char* rio_doom_message(void) { return g_msg; }
const char* rio_doom_wad_name(void) { return g_wad ? g_wad : ""; }
int rio_doom_wad_builtin(void) { return rio_files_wad_is_builtin(); }
const unsigned char* rio_doom_frame(void) { return (const unsigned char*)DG_ScreenBuffer; }
const unsigned int* rio_doom_palette(void) { return g_pal; }
unsigned int rio_doom_frames(void) { return g_frames; }
unsigned int rio_doom_tics(void) { return g_tics; }
int rio_doom_in_level(void) { return g_state == RIO_DOOM_RUNNING && gamestate == 0; }
int rio_doom_menu_open(void) { return g_state == RIO_DOOM_RUNNING && menuactive; }
unsigned int rio_doom_heap_free(void) { return (unsigned int)rio_heap_free_bytes(); }
unsigned int rio_doom_heap_size(void) { return (unsigned int)g_heap_size; }
