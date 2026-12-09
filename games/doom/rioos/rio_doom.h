/* MIT License - Copyright (c) 2026 Rio okta kusuma
 *
 * RioOS Doom port: the interface between the kernel (the Doom app of the GUI) and the engine (games/doom/engine, GPL-2). Plain C so
 * that the C engine, the C++ kernel and the host tests all see the same declarations. (No #include: the kernel has its own
 * types.h that clashes with <stdint.h>.)
 */
#ifndef RIO_DOOM_H
#define RIO_DOOM_H
#ifdef __cplusplus
extern "C" {
#endif

#define RIO_DOOM_FRAME_W 320
#define RIO_DOOM_FRAME_H 200

enum { RIO_DOOM_OFF = 0, RIO_DOOM_RUNNING = 1, RIO_DOOM_ENDED = 2, RIO_DOOM_ERROR = 3 };

/* Start the engine (restores its initial state first, so it can be started again after it ended). 0 on success; otherwise
   rio_doom_message() says why and the state is RIO_DOOM_ERROR. */
int rio_doom_start(void);
/* Stop the engine and give its memory back. Safe in any state. */
void rio_doom_stop(void);
/* Run the engine when a game tic (1/35 s) is due. Returns 1 when a new picture was produced. May end the game (state changes). */
int rio_doom_step(void);
int rio_doom_state(void);
const char* rio_doom_message(void);              /* the last error / end message ("" when none) */
const char* rio_doom_wad_name(void);             /* the IWAD in use */
int rio_doom_wad_builtin(void);                  /* 1 when it is the one built into the kernel (Freedoom) */
/* the picture: 320 x 200 palette indices, and the palette as 0xFFRRGGBB; frame counter grows with every new picture */
const unsigned char* rio_doom_frame(void);
const unsigned int* rio_doom_palette(void);
unsigned int rio_doom_frames(void);
unsigned int rio_doom_tics(void);                    /* game tics run since start */
/* Doom key codes (doomkeys.h: arrows 0xAE.., fire 0xA3, use ' ', escape 27, enter 13, ...). down = 1 press, 0 release. */
void rio_doom_key(int doomkey, int down);
/* the engine told the game is in a level / a menu is open / the game is paused (for the app's controls) */
int rio_doom_in_level(void);
int rio_doom_menu_open(void);
/* call when the window comes back after being away: forgets the elapsed time */
void rio_doom_resync(void);
/* engine heap statistics (tests, `doom` command) */
unsigned int rio_doom_heap_free(void);
unsigned int rio_doom_heap_size(void);

#ifdef __cplusplus
}
#endif
#endif
