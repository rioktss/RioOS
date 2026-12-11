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

#ifndef RIOOS_GUI_PLATFORM_H
#define RIOOS_GUI_PLATFORM_H

#include "types.h"
#include "web.h"

/*
 * Everything the GUI needs from the machine it runs on. The kernel implements this in gui/core/platform_kernel.cpp,
 * the host tests (tests/gui_host_platform.cpp) provide a fake machine, so the whole GUI can be exercised off target.
 */

namespace gui {

/* zero filled, 16 byte aligned; 0 on failure */
void* plat_alloc(unsigned long bytes);
void plat_free(void* p);

/* monotonic milliseconds */
uint32_t plat_millis();
/* a millisecond clock to measure how long a piece of work took (time slicing); like plat_millis, but a host test may let it run while the work does */
uint32_t plat_busy_ms();
/* pseudo random number (battery simulation, ...) */
uint32_t plat_random();

struct PlatTime
{
    int year, month, day;       /* month 1..12 */
    int weekday;                /* 0 = Sunday */
    int hour, minute, second;   /* local time (kernel time zone offset applied) */
};
void plat_time(PlatTime* t);

/* the asset blob (tools/gen_gui_assets.py): linked into the kernel, loaded from disk by the host tests; 0 when there is none */
int plat_assets(const void** blob, unsigned long* size);

/* the physical frame buffer: XRGB8888, `stride` in pixels; false when there is no display */
int plat_fb(uint32_t** px, int* w, int* h, int* stride);
/* make the physical rectangle [x0, x1) x [y0, y1) visible (cache maintenance + device flush); the display device and the host window only
   have to copy and paint that part, so it should be as tight as the changed pixels allow */
void plat_present(int x0, int y0, int x1, int y1);

/* ---- the RioOS shell terminal (console cells), used by the Terminal app ---- */
struct PlatTermInfo
{
    int cols, rows;
    int cursor_row, cursor_col, cursor_visible;
    int scroll_offset;          /* lines scrolled back from the live screen */
    int scrollback_lines;
    uint32_t generation;        /* changes whenever a cell, the cursor or the scroll position changed */
};
/* 0 on success, -1 when the console is not available (the app then says so) */
int plat_term_info(PlatTermInfo* info);
/* console cell: (bg << 4 | fg) << 8 | character; row/col are screen positions (scrollback already applied) */
uint16_t plat_term_cell(int row, int col);
/* type a key into the shell exactly as if it came from the keyboard */
void plat_term_key(int key);
void plat_term_scroll(int lines);                  /* > 0 = back into history */
void plat_term_resize(int cols, int rows);         /* geometry of the Terminal app window */

/* ---- facts for the Settings app ---- */
struct PlatSysInfo
{
    char kernel[48];
    char cpu[48];
    char gpu[40];
    char net[40];
    int cpus;
    unsigned ram_total_kb, ram_free_kb;
    unsigned uptime_s;
    int fb_w, fb_h;
    int tz_minutes;
    int has_sound;
};
void plat_sysinfo(PlatSysInfo* info);
/* ---- the kernel's file system (VFS), used by the Files app. Paths are absolute; every call returns 0 / a count, or a negative
   errno-style code: PFS_E_* below (anything else is a plain failure, shown as "gagal"). ---- */
enum { PFS_E_NOENT = -2, PFS_E_IO = -5, PFS_E_PERM = -13, PFS_E_BUSY = -16, PFS_E_EXIST = -17, PFS_E_NOTDIR = -20, PFS_E_ISDIR = -21,
       PFS_E_INVAL = -22, PFS_E_FBIG = -27, PFS_E_ROFS = -30 };
enum { PFS_FILE = 0, PFS_DIR = 1, PFS_LINK = 2 };
struct PlatFsEntry
{
    char name[64];
    uint8_t type;               /* PFS_* of the entry itself (a symbolic link is PFS_LINK) */
    uint8_t link_dir;           /* a link that leads to a directory */
    uint16_t pad;
    uint32_t items;             /* directories: number of entries inside */
    uint64_t size;              /* files: bytes */
};
struct PlatFsStat
{
    int type;                   /* PFS_*, not following a final link */
    uint32_t mode;              /* permission bits (0777) */
    uint32_t uid, gid;
    uint64_t size;
    uint64_t mtime;             /* seconds since 1970 (UTC) */
    uint32_t items;             /* directories */
    char target[96];            /* links: where it points */
};
/* lists a directory, directory order, hidden entries included; returns the entries copied (<= cap) and sets *total to how many exist */
int plat_fs_list(const char* path, PlatFsEntry* out, int cap, int* total);
int plat_fs_stat(const char* path, PlatFsStat* st);
/* reads the start of a regular file (links followed): copies up to cap bytes into buf, sets *n and *total (the file size); the whole
   file is read internally, so files above 1 MiB give -27 */
int plat_fs_read(const char* path, uint8_t* buf, int cap, int* n, uint64_t* total);
int plat_fs_mkdir(const char* path);
int plat_fs_create(const char* path);                  /* empty file */
int plat_fs_rename(const char* from, const char* to);  /* fails with -17 when `to` exists */
int plat_fs_remove(const char* path);                  /* a file, a link, or a directory with everything in it */
void plat_fs_space(uint64_t* total_bytes, uint64_t* used_bytes);
/* ---- settings that survive a reboot: one small text file per user (the kernel: ~/.config/rioos/gui.conf on the persistent disk) ---- */
/* reads the file into buf (at most cap - 1 bytes, zero terminated): the length, 0 when there is no file (yet), negative on an error */
int plat_prefs_read(char* buf, int cap);
/* replaces the file (creating the directories); 0 on success, negative when the disk refuses (full, read-only, no permission) */
int plat_prefs_write(const char* data, int len);
/* the time zone of the clocks, minutes east of UTC (the kernel keeps it for the shell's `tz` command too) */
void plat_set_tz_minutes(int minutes);

/* ---- sound output: a non-blocking PCM16 stream (kernel: virtio-sound). The GUI mixes in software and hands over one period per frame ---- */
/* opens the stream; on success *rate / *channels / *period_frames describe it. 0 on success, negative when there is no sound device */
int plat_audio_open(uint32_t* rate, int* channels, int* period_frames);
int plat_audio_free();                                         /* periods that can be written right now; negative: the stream is gone or broken */
int plat_audio_write(const int16_t* pcm, int frames);          /* frames <= period_frames; 0 on success, 1 when every period is busy, negative on error */
void plat_audio_close();

/* ---- Doom (games/doom): the engine runs inside the kernel; the Doom app steps it once per GUI frame ---- */
enum { DOOM_OFF = 0, DOOM_RUNNING = 1, DOOM_ENDED = 2, DOOM_ERROR = 3 };
enum { DOOM_FRAME_W = 320, DOOM_FRAME_H = 200 };
struct PlatDoomInfo
{
    int state;                  /* DOOM_* */
    uint32_t frames, tics;      /* pictures made / game tics run since the start */
    int in_level, menu_open, builtin_wad;
    char wad[40];               /* the IWAD in use */
    char message[200];          /* why the game ended or failed */
    uint32_t heap_free, heap_size;
};
int plat_doom_start();                        /* 0 on success; otherwise plat_doom_info().message says why */
void plat_doom_stop();                        /* ends the game and gives its memory back */
int plat_doom_step();                         /* runs a game tic when one is due; 1 when the picture changed */
void plat_doom_info(PlatDoomInfo* info);
const uint8_t* plat_doom_frame();             /* DOOM_FRAME_W x DOOM_FRAME_H palette indices */
const uint32_t* plat_doom_palette();          /* 256 x 0xFFRRGGBB */
void plat_doom_key(int doomkey, int down);    /* Doom key code (doomkeys.h) */
void plat_doom_resync();                      /* the window was away: forget the time that passed */
/* a physical keyboard as down / up state: bit per Linux key code 0..255, held = down now, pressed = went down since the last call.
   Returns 0 when there is no such keyboard (the EV_KEY events are then the only keyboard input). */
int plat_keys_poll(uint8_t held[32], uint8_t pressed[32]);

/* ---- the web (the Browser app): one page fetch at a time. The kernel runs it outside the GUI frame (see web_job.h); the state is
   polled from the app's tick. PW_* are web::JOB_*. ---- */
enum { PW_IDLE = 0, PW_QUEUED = 1, PW_RUNNING = 2, PW_DONE = 3 };
int plat_web_ready();                                      /* the network is up */
int plat_web_start(const char* url);                       /* 0 queued; -1 busy (a job is still around: retry later); -2 not queued */
void plat_web_cancel();                                    /* queued: dropped at once; running: stops soon and ends in PW_DONE (E_CANCEL) */
int plat_web_state();                                      /* PW_* */
void plat_web_progress(int* phase, long long* bytes);      /* web::PH_* and the bytes received so far */
const web::FetchResult* plat_web_result();                 /* in PW_DONE, until plat_web_release() */
void plat_web_release();
void plat_web_abandon();                                   /* the GUI is going away: nobody will read the result */

/* leave GUI mode (back to the text console) */
void plat_request_terminal_mode();

}   /* namespace gui */

#endif
