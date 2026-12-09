/* MIT License - Copyright (c) 2026 Rio okta kusuma
 *
 * RioOS Doom port: <stdio.h> for the engine and exit().
 *
 * Files the engine can open:
 *   - the IWAD (read only). Either a WAD the player put in the game folder (~/games/doom of the logged in user, loaded into memory) or the one built into the
 *     kernel image (Freedoom). The engine asks for it by name; rio_files_select_wad() decides which of the two answers.
 *   - everything else (savegames, the config file): kept in memory while open, and written to the game folder when the file is closed,
 *     so they survive a restart of the OS. Reading such a file loads it from the game folder when it is not in memory yet.
 * stdout / stderr go to the serial console, one line at a time.
 */
#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include "rlibc_priv.h"

int rio_errno;

#define MAX_NAME 64
#define MAX_FILES 32
#define MAX_OPEN 16

typedef struct VFile
{
    char name[MAX_NAME];
    uint8_t* data;          /* NULL for an empty file */
    size_t size;
    size_t cap;
    int used;
    int builtin;            /* data lives in the kernel image: never freed, never written */
    int dirty;
    int open_count;
} VFile;

struct RioFile
{
    VFile* v;               /* NULL for stdin / stdout / stderr */
    size_t pos;
    int writable;
    int append;
    int err;
    int eof;
    int used;
    int std;                /* 0 file, 1 stdin, 2 stdout, 3 stderr */
};

static VFile g_vfiles[MAX_FILES];
static struct RioFile g_open[MAX_OPEN];
static struct RioFile g_std[3] = {{0, 0, 0, 0, 0, 0, 1, 1}, {0, 0, 1, 0, 0, 0, 1, 2}, {0, 0, 1, 0, 0, 0, 1, 3}};
FILE* const rio_stdin = &g_std[0];
FILE* const rio_stdout = &g_std[1];
FILE* const rio_stderr = &g_std[2];

static char g_wad_name[MAX_NAME];
static int g_wad_builtin;
static void (*g_exit_hook)(int);

static char g_line[256];
static unsigned g_line_len;
static char g_err[200];
static unsigned g_err_len;

void rio_files_clear_error(void)
{
    g_err_len = 0;
    g_err[0] = 0;
}

const char* rio_files_error_text(void)
{
    static char out[200];
    unsigned a = 0, b = g_err_len;
    while (a < b && (g_err[a] == '\n' || g_err[a] == ' ' || g_err[a] == '\r')) ++a;
    while (b > a && (g_err[b - 1] == '\n' || g_err[b - 1] == ' ' || g_err[b - 1] == '\r')) --b;
    if (b - a >= 7 && memcmp(g_err + a, "Error: ", 7) == 0) a += 7;
    unsigned n = 0;
    for (; a < b && n < sizeof(out) - 1; ++a) out[n++] = (g_err[a] == '\n' || g_err[a] == '\r') ? ' ' : g_err[a];
    out[n] = 0;
    return out;
}

static void err_capture(const char* s, size_t n)
{
    for (size_t i = 0; i < n; ++i)
    {
        if (g_err_len >= sizeof(g_err) - 1) return;          /* the first 199 characters are what matters */
        g_err[g_err_len++] = s[i];
    }
    g_err[g_err_len] = 0;
}

void rio_files_flush_log(void)
{
    if (g_line_len) { rio_host_log(g_line, g_line_len); g_line_len = 0; }
}

static void log_bytes(const char* s, size_t n)
{
    for (size_t i = 0; i < n; ++i)
    {
        char c = s[i];
        if (c == '\r') continue;
        if (c == '\n' || g_line_len >= sizeof(g_line) - 2)
        {
            g_line[g_line_len++] = '\r';
            g_line[g_line_len++] = '\n';
            rio_host_log(g_line, g_line_len);
            g_line_len = 0;
            if (c == '\n') continue;
        }
        g_line[g_line_len++] = c;
    }
}

/* the part of a path after the last '/' (the game folder is flat) */
static const char* base_name(const char* path)
{
    const char* b = path;
    for (const char* p = path; *p; ++p) if (*p == '/' || *p == '\\') b = p + 1;
    return b;
}

static int name_equal(const char* a, const char* b)
{
    while (*a && *b)
    {
        if (tolower((uint8_t)*a) != tolower((uint8_t)*b)) return 0;
        ++a;
        ++b;
    }
    return *a == *b;
}

static int ends_with_wad(const char* n)
{
    size_t l = strlen(n);
    return l > 4 && name_equal(n + l - 4, ".wad");
}

static VFile* vfile_find(const char* name)
{
    for (int i = 0; i < MAX_FILES; ++i) if (g_vfiles[i].used && name_equal(g_vfiles[i].name, name)) return &g_vfiles[i];
    return (VFile*)0;
}

static VFile* vfile_new(const char* name)
{
    for (int i = 0; i < MAX_FILES; ++i)
    {
        if (g_vfiles[i].used) continue;
        VFile* v = &g_vfiles[i];
        memset(v, 0, sizeof(*v));
        size_t l = strlen(name);
        if (l >= MAX_NAME) l = MAX_NAME - 1;
        memcpy(v->name, name, l);
        v->name[l] = 0;
        v->used = 1;
        return v;
    }
    return (VFile*)0;
}

static void vfile_drop(VFile* v)
{
    if (v->data && !v->builtin) rio_host_free(v->data);
    memset(v, 0, sizeof(*v));
}

/* make sure `want` bytes fit (data comes from the host allocator so the engine heap is not used for files) */
static int vfile_reserve(VFile* v, size_t want)
{
    if (want <= v->cap) return 1;
    size_t nc = v->cap ? v->cap : 1024;
    while (nc < want) nc *= 2;
    uint8_t* nd = (uint8_t*)rio_host_alloc(nc);
    if (!nd) return 0;
    if (v->size) memcpy(nd, v->data, v->size);
    if (v->data && !v->builtin) rio_host_free(v->data);
    v->data = nd;
    v->cap = nc;
    v->builtin = 0;
    return 1;
}

void rio_files_select_wad(const char* name)
{
    size_t l = strlen(name);
    if (l >= MAX_NAME) l = MAX_NAME - 1;
    memcpy(g_wad_name, name, l);
    g_wad_name[l] = 0;
}

const char* rio_files_wad_name(void) { return g_wad_name; }
int rio_files_wad_is_builtin(void) { return g_wad_builtin; }
int rio_files_open_count(void)
{
    int n = 0;
    for (int i = 0; i < MAX_OPEN; ++i) if (g_open[i].used) ++n;
    return n;
}

void rio_files_set_exit_hook(void (*fn)(int code)) { g_exit_hook = fn; }

void rio_files_reset(void)
{
    for (int i = 0; i < MAX_OPEN; ++i) memset(&g_open[i], 0, sizeof(g_open[i]));
    for (int i = 0; i < MAX_FILES; ++i) if (g_vfiles[i].used) vfile_drop(&g_vfiles[i]);
    g_line_len = 0;
    g_wad_name[0] = 0;
    g_wad_builtin = 0;
}

/* load `name` into the table: the built in WAD, or a file of the game folder. Returns NULL when there is none. */
static VFile* vfile_load(const char* name)
{
    VFile* v = vfile_find(name);
    if (v) return v;
    if (g_wad_name[0] && name_equal(name, g_wad_name) && ends_with_wad(name))
    {
        unsigned long size = 0;
        const char* bname = (const char*)0;
        void* data = (void*)0;
        if (rio_host_file_load(name, &data, &size) == 0 && data && size >= 12)
        {
            v = vfile_new(name);
            if (!v) { rio_host_free(data); return (VFile*)0; }
            v->data = (uint8_t*)data;
            v->size = v->cap = size;
            g_wad_builtin = 0;
            return v;
        }
        if (data) rio_host_free(data);
        const void* bw = rio_host_embedded_wad(&size, &bname);
        if (bw && bname && name_equal(bname, name))
        {
            v = vfile_new(name);
            if (!v) return (VFile*)0;
            v->data = (uint8_t*)(uintptr_t)bw;
            v->size = v->cap = size;
            v->builtin = 1;
            g_wad_builtin = 1;
            return v;
        }
        return (VFile*)0;
    }
    if (ends_with_wad(name)) return (VFile*)0;          /* any other WAD (PWADs) is not supported */
    void* data = (void*)0;
    unsigned long size = 0;
    if (rio_host_file_load(name, &data, &size) != 0) return (VFile*)0;
    v = vfile_new(name);
    if (!v) { if (data) rio_host_free(data); return (VFile*)0; }
    v->data = (uint8_t*)data;
    v->size = v->cap = size;
    return v;
}

FILE* fopen(const char* path, const char* mode)
{
    const char* name = base_name(path);
    if (!*name || strlen(name) >= MAX_NAME) { rio_errno = ENOENT; return (FILE*)0; }
    int write = 0, append = 0, plus = 0, trunc = 0;
    for (const char* m = mode; *m; ++m)
    {
        if (*m == 'w') { write = 1; trunc = 1; }
        else if (*m == 'a') { write = 1; append = 1; }
        else if (*m == '+') plus = 1;
    }
    if (plus) write = 1;
    struct RioFile* f = (struct RioFile*)0;
    for (int i = 0; i < MAX_OPEN; ++i) if (!g_open[i].used) { f = &g_open[i]; break; }
    if (!f) { rio_errno = ENOMEM; return (FILE*)0; }
    VFile* v;
    if (write && ends_with_wad(name)) { rio_errno = EIO; return (FILE*)0; }
    if (trunc)
    {
        v = vfile_find(name);
        if (!v) v = vfile_new(name);
        if (!v) { rio_errno = ENOMEM; return (FILE*)0; }
        v->size = 0;
        v->dirty = 1;
    }
    else
    {
        v = vfile_load(name);
        if (!v)
        {
            if (!append) { rio_errno = ENOENT; return (FILE*)0; }
            v = vfile_new(name);
            if (!v) { rio_errno = ENOMEM; return (FILE*)0; }
        }
        if (write && v->builtin) { rio_errno = EIO; return (FILE*)0; }
    }
    memset(f, 0, sizeof(*f));
    f->used = 1;
    f->v = v;
    f->writable = write;
    f->append = append;
    f->pos = append ? v->size : 0;
    v->open_count++;
    return f;
}

int fclose(FILE* f)
{
    if (!f || f->std || !f->used) return EOF;
    VFile* v = f->v;
    int rc = 0;
    f->used = 0;
    v->open_count--;
    if (f->writable && v->dirty && v->open_count == 0 && !v->builtin)
    {
        if (rio_host_file_store(v->name, v->data, v->size) != 0) rc = EOF;
        v->dirty = 0;
    }
    return rc;
}

size_t fread(void* p, size_t size, size_t n, FILE* f)
{
    if (!f || f->std || !size || !n) return 0;
    VFile* v = f->v;
    size_t avail = f->pos < v->size ? v->size - f->pos : 0;
    size_t want = size * n;
    size_t got = want < avail ? want : avail;
    if (got) memcpy(p, v->data + f->pos, got);
    f->pos += got;
    if (got < want) f->eof = 1;
    return got / size;
}

size_t fwrite(const void* p, size_t size, size_t n, FILE* f)
{
    if (!f || !size || !n) return 0;
    size_t total = size * n;
    if (f->std)
    {
        if (f->std >= 2) log_bytes((const char*)p, total);
        if (f->std == 3) err_capture((const char*)p, total);
        return n;
    }
    VFile* v = f->v;
    if (!f->writable || v->builtin) { f->err = 1; return 0; }
    if (f->append) f->pos = v->size;
    if (!vfile_reserve(v, f->pos + total)) { f->err = 1; rio_errno = ENOSPC; return 0; }
    if (f->pos > v->size) memset(v->data + v->size, 0, f->pos - v->size);
    memcpy(v->data + f->pos, p, total);
    f->pos += total;
    if (f->pos > v->size) v->size = f->pos;
    v->dirty = 1;
    return n;
}

int fseek(FILE* f, long off, int whence)
{
    if (!f || f->std) return -1;
    long base = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? (long)f->pos : whence == SEEK_END ? (long)f->v->size : -1;
    if (base < 0 || base + off < 0) return -1;
    f->pos = (size_t)(base + off);
    f->eof = 0;
    return 0;
}

long ftell(FILE* f) { return (!f || f->std) ? -1 : (long)f->pos; }
void rewind(FILE* f) { fseek(f, 0, SEEK_SET); }
int fflush(FILE* f) { if (!f || f->std >= 2) rio_files_flush_log(); return 0; }
int feof(FILE* f) { return f ? f->eof : 1; }
int ferror(FILE* f) { return f ? f->err : 1; }
void setbuf(FILE* f, char* buf) { (void)f; (void)buf; }

int fgetc(FILE* f)
{
    unsigned char c;
    return fread(&c, 1, 1, f) == 1 ? (int)c : EOF;
}
int getc(FILE* f) { return fgetc(f); }

char* fgets(char* s, int n, FILE* f)
{
    int i = 0;
    while (i < n - 1)
    {
        int c = fgetc(f);
        if (c == EOF) break;
        s[i++] = (char)c;
        if (c == '\n') break;
    }
    if (!i) return (char*)0;
    s[i] = 0;
    return s;
}

int fputc(int c, FILE* f)
{
    unsigned char ch = (unsigned char)c;
    return fwrite(&ch, 1, 1, f) == 1 ? (int)ch : EOF;
}
int putc(int c, FILE* f) { return fputc(c, f); }
int putchar(int c) { return fputc(c, stdout); }
int fputs(const char* s, FILE* f) { size_t l = strlen(s); return l ? (fwrite(s, 1, l, f) == l ? 0 : EOF) : 0; }
int puts(const char* s) { fputs(s, stdout); fputc('\n', stdout); return 0; }

int remove(const char* path)
{
    const char* name = base_name(path);
    VFile* v = vfile_find(name);
    int found = 0;
    if (v && !v->builtin && v->open_count == 0) { vfile_drop(v); found = 1; }
    if (ends_with_wad(name)) return found ? 0 : -1;
    int rc = rio_host_file_remove(name);
    return (found || rc == 0) ? 0 : -1;
}

int rename(const char* from, const char* to)
{
    const char* a = base_name(from);
    const char* b = base_name(to);
    if (ends_with_wad(a) || ends_with_wad(b)) return -1;
    VFile* src = vfile_load(a);
    if (!src || src->open_count) return -1;
    VFile* dst = vfile_find(b);
    if (dst && dst->open_count) return -1;
    if (dst) vfile_drop(dst);
    dst = vfile_new(b);
    if (!dst) return -1;
    dst->data = src->data;
    dst->size = src->size;
    dst->cap = src->cap;
    dst->builtin = src->builtin;
    src->data = (uint8_t*)0;                 /* the block moved */
    vfile_drop(src);
    int rc = dst->builtin ? 0 : rio_host_file_store(dst->name, dst->data, dst->size);
    rio_host_file_remove(a);
    return rc == 0 ? 0 : -1;
}

int mkdir(const char* path, int mode)
{
    (void)path;
    (void)mode;
    return 0;
}

int vsnprintf(char* s, size_t n, const char* fmt, va_list ap) { return rio_vsnprintf(s, n, fmt, ap); }
int vsprintf(char* s, const char* fmt, va_list ap) { return rio_vsnprintf(s, (size_t)1 << 30, fmt, ap); }

int snprintf(char* s, size_t n, const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = rio_vsnprintf(s, n, fmt, ap);
    va_end(ap);
    return r;
}

int sprintf(char* s, const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = rio_vsnprintf(s, (size_t)1 << 30, fmt, ap);
    va_end(ap);
    return r;
}

int vfprintf(FILE* f, const char* fmt, va_list ap)
{
    char buf[512];
    int r = rio_vsnprintf(buf, sizeof(buf), fmt, ap);
    size_t n = r < 0 ? 0 : (size_t)r < sizeof(buf) ? (size_t)r : sizeof(buf) - 1;
    if (n) fwrite(buf, 1, n, f);
    return r;
}

int vprintf(const char* fmt, va_list ap) { return vfprintf(stdout, fmt, ap); }

int fprintf(FILE* f, const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = vfprintf(f, fmt, ap);
    va_end(ap);
    return r;
}

int printf(const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = vfprintf(stdout, fmt, ap);
    va_end(ap);
    return r;
}

int sscanf(const char* s, const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = rio_vsscanf(s, fmt, ap);
    va_end(ap);
    return r;
}

void exit(int code)
{
    rio_files_flush_log();
    if (g_exit_hook) g_exit_hook(code);
    for (;;) {}                  /* the hook never returns (it jumps back to the host) */
}

void abort(void) { exit(-2); }
