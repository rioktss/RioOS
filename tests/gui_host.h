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

#ifndef RIOOS_GUI_HOST_H
#define RIOOS_GUI_HOST_H

#include "gui/platform.h"

/* controls of the fake machine (tests/gui_host_platform.cpp) */
namespace gui
{
namespace host
{
extern uint32_t now_ms;
extern int fb_w, fb_h;
extern unsigned present_calls;
extern int last_x0, last_x1, last_y0, last_y1;
extern unsigned long long present_rows;
extern unsigned long long present_px;
extern int fail_alloc_after, alloc_calls;
extern long live_allocs;
extern long long live_bytes, peak_bytes;     /* heap the GUI holds right now / at most since the last reset */
extern PlatTime time_now;
extern int term_ok, term_cols, term_rows;
extern uint32_t term_gen;
extern int terminal_requested, last_term_key, no_display;
extern int term_key_n, term_keys[64];          /* every key plat_term_key received since reset() (first 64) */
/* the fake VFS (a small in-memory tree, rebuilt by reset() / fs_reset()) */
extern int fs_ro;                              /* every change fails with -30 */
extern int fs_io_fail;                         /* the next N changes fail with -5 */
extern unsigned fs_mutations, fs_list_calls, fs_read_calls;
extern char fs_last_removed[192];              /* path given to the last successful plat_fs_remove */
/* the settings file (kept across reset(); prefs_clear() deletes it) */
extern char prefs_data[4096];
extern int prefs_len;                          /* -1: no file */
extern int prefs_fail;                         /* plat_prefs_write fails while non zero */
extern unsigned prefs_write_calls, prefs_read_calls;
void prefs_clear();
extern int tz_set;                             /* the zone the GUI last handed to plat_set_tz_minutes (starts at the machine's 420) */
extern unsigned tz_set_calls;
/* the fake sound card: a 4 slot stream that drains in real (fake clock) time and records what it was given */
extern int audio_present;                      /* plat_audio_open succeeds */
extern int audio_open_now;
extern unsigned audio_opens, audio_closes, audio_writes;
extern unsigned long long audio_frames;        /* frames written since audio_reset() */
extern int audio_peak;                         /* largest |sample| written */
extern int audio_rate, audio_channels, audio_period;
extern int audio_capture_n;                    /* left channel samples captured (first 1 << 18) */
extern short audio_capture[1 << 18];
void audio_reset();
int audio_zero_crossings(int from, int to);    /* sign changes of the captured left channel in [from, to) */
/* the fake Doom engine (plat_doom_*): a 320 x 200 picture the test fills, a state the test sets, every key it was given */
extern int doom_state;                         /* DOOM_OFF / RUNNING / ENDED / ERROR */
extern int doom_start_rc;                      /* what plat_doom_start does: 0 runs, otherwise it fails with doom_message */
extern char doom_message[200];
extern unsigned doom_starts, doom_stops, doom_steps, doom_resyncs;
extern int doom_step_ret;                      /* what plat_doom_step returns while the game runs (1 = a new picture) */
extern int doom_end_after;                     /* > 0: the game ends by itself after that many steps (ENDED); < 0: with an error */
extern int doom_menu, doom_level, doom_builtin;
extern uint32_t doom_tics;
extern int doom_key_n;                         /* keys given to plat_doom_key since doom_reset(), each (key << 1) | down (first 512) */
extern int doom_keys[512];
extern unsigned char doom_frame[320 * 200];
extern uint32_t doom_palette[256];
extern int kbd_present;                        /* plat_keys_poll has a keyboard */
extern uint8_t kbd_held[32], kbd_pressed[32];
void kbd_press(int code);                      /* Linux key code down: held and pressed */
void kbd_release(int code);
void doom_reset();
int doom_key_down_count(int key);              /* presses of a Doom key since doom_reset() */
int doom_key_up_count(int key);
/* the fake web (plat_web_*): pages the test scripts. A page is answered after web_queue_ms (queued) + web_run_ms (running) of fake time. */
extern int web_ready;                          /* plat_web_ready (the network is up) */
extern int web_queue_ms, web_run_ms;           /* default 100 and 300 */
extern int web_hold;                           /* non zero: a started job never finishes (it stays running) */
extern int web_busy;                           /* plat_web_start refuses this many times with -1 */
extern int web_start_rc;                       /* non zero: plat_web_start returns it (-2: not queued) */
extern unsigned web_starts, web_cancels, web_releases, web_abandons;
extern char web_last_url[1100];
extern char web_urls[16][1100];                /* every url plat_web_start received (first 16) */
void web_reset();
/* the answer for a url (replaces an earlier one). error != 0: the fetch fails with it. final_url: where a redirect ended (0: the same) */
void web_page(const char* url, int status, const char* ctype, const char* body, int error = 0, const char* message = "", const char* final_url = 0, const char* charset = "");
void web_page_bytes(const char* url, int status, const char* ctype, const void* body, int len);
void fs_reset();
int fs_exists(const char* path);               /* 1 when the path resolves (links followed) */
int fs_kind(const char* path);                 /* PFS_* of the entry itself, -1 when missing */
long long fs_size_of(const char* path);        /* -1 when missing */
int fs_child_total(const char* path);          /* number of entries, -1 when missing */
void fs_poke(const char* path, int type, const char* text);   /* create / replace a file (type PFS_FILE) or a folder (PFS_DIR) as if another program did */
void set_frame_buffer(int w, int h);
uint32_t* frame_buffer();
void reset();
int load_assets(const char* path);
unsigned char* blob_data();
unsigned long blob_len();
void drop_assets();
}
}

#endif
