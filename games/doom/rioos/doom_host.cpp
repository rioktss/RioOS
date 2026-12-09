/* MIT License - Copyright (c) 2026 Rio okta kusuma
 *
 * RioOS Doom port: what the Doom engine's small C library gets from the kernel - memory, time, the serial console, the IWAD that is
 * built into the kernel image and the files of the game folder ~/games/doom (savegames, the config file, a WAD of the player's own).
 * The game folder is in the home folder of the user who is logged in (/home/<name>, /root for root): the GUI works as that user, who
 * cannot create folders in /.
 */
#include "memory.h"
#include "timer.h"
#include "uart.h"
#include "fs.h"
#include "security.h"

extern "C"
{
extern const unsigned char rio_doom_wad_start[];
extern const unsigned char rio_doom_wad_end[];
}

namespace
{
constexpr unsigned long MAX_FILE = 64UL * 1024UL * 1024UL;

/* "<home>/games/doom" of the logged in user */
int game_dir(char* out, int cap)
{
    const char* u = security_username();
    int n = 0;
    bool root = !u || !u[0] || (u[0] == 'r' && u[1] == 'o' && u[2] == 'o' && u[3] == 't' && !u[4]);
    const char* base = root ? "/root" : "/home/";
    while (*base && n < cap - 1) out[n++] = *base++;
    if (!root)
        for (int i = 0; u[i] && n < 40; ++i) out[n++] = u[i];
    const char* tail = "/games/doom";
    while (*tail && n < cap - 1) out[n++] = *tail++;
    out[n] = 0;
    return n;
}

/* "<home>/games/doom/<name>"; false when the name is empty, too long or has a path separator */
bool game_path(const char* name, char* out, int cap)
{
    if (!name || !*name) return false;
    int n = game_dir(out, cap);
    out[n++] = '/';
    for (const char* p = name; *p; ++p)
    {
        if (*p == '/' || *p == '\\' || n >= cap - 1) return false;
        out[n++] = *p;
    }
    out[n] = 0;
    return true;
}
}   // namespace

extern "C"
{
void* rio_host_alloc(unsigned long bytes) { return kmalloc(bytes); }
void rio_host_free(void* p) { kfree(p); }
unsigned rio_host_millis(void) { return (unsigned)timer_millis(); }

void rio_host_log(const char* text, unsigned len)
{
    for (unsigned i = 0; i < len; ++i) uart_putc(text[i]);
}

const void* rio_host_embedded_wad(unsigned long* size, const char** name)
{
    unsigned long n = (unsigned long)(rio_doom_wad_end - rio_doom_wad_start);
    if (n < 12) return 0;
    if (size) *size = n;
    if (name) *name = "freedoom1.wad";
    return rio_doom_wad_start;
}

long rio_host_file_size(const char* name)
{
    char path[96];
    if (!game_path(name, path, (int)sizeof(path))) return -1;
    FsStat st;
    if (fs_stat_path(path, fs_get_root(), &st) != 0 || st.type != FS_FILE) return -1;
    return (long)st.size;
}

int rio_host_file_load(const char* name, void** data, unsigned long* size)
{
    *data = 0;
    *size = 0;
    long n = rio_host_file_size(name);
    if (n < 0 || (unsigned long)n > MAX_FILE) return -1;
    char path[96];
    game_path(name, path, (int)sizeof(path));
    uint8_t* buf = (uint8_t*)kmalloc((uint64_t)(n ? n : 1));
    if (!buf) return -1;
    uint64_t got = 0;
    if (n > 0 && fs_read_file(path, fs_get_root(), buf, (uint64_t)n, &got) != 0)
    {
        kfree(buf);
        return -1;
    }
    if (n == 0) got = 0;
    *data = buf;
    *size = (unsigned long)got;
    return 0;
}

int rio_host_file_store(const char* name, const void* data, unsigned long size)
{
    char path[96];
    if (!game_path(name, path, (int)sizeof(path))) return -1;
    if (fs_is_readonly()) return -1;
    int root = fs_get_root();
    char dir[96];
    game_dir(dir, (int)sizeof(dir));
    fs_mkdir_p(dir, root);
    static const uint8_t empty = 0;
    return fs_write_data(path, root, data ? (const uint8_t*)data : &empty, (uint64_t)size) == 0 ? 0 : -1;
}

int rio_host_file_remove(const char* name)
{
    char path[96];
    if (!game_path(name, path, (int)sizeof(path))) return -1;
    if (fs_is_readonly()) return -1;
    return fs_rm(path, fs_get_root()) == 0 ? 0 : -1;
}
}
