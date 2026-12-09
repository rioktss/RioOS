/* MIT License - Copyright (c) 2026 Rio okta kusuma
 *
 * RioOS Doom port: what the small C library under the Doom engine needs from the kernel (implemented in doom_host.cpp) and what the
 * pieces of the library share. Everything here is plain C (C99), freestanding, no floating point.
 */
#ifndef RIO_RLIBC_PRIV_H
#define RIO_RLIBC_PRIV_H
#include <stddef.h>
#include <stdint.h>

/* ---- kernel services (doom_host.cpp) ---- */
void* rio_host_alloc(unsigned long bytes);                   /* NULL when there is no memory */
void rio_host_free(void* p);
uint32_t rio_host_millis(void);
void rio_host_log(const char* text, unsigned len);          /* the serial console */
/* The WAD that is part of the kernel image (Freedoom); NULL when none was built in. */
const void* rio_host_embedded_wad(unsigned long* size, const char** name);
/* Read a file of the game folder (~/games/doom) into a block from rio_host_alloc; 0 on success. The caller frees the block. */
int rio_host_file_load(const char* name, void** data, unsigned long* size);
long rio_host_file_size(const char* name);                   /* size of a file of the game folder, -1 when there is none */
int rio_host_file_store(const char* name, const void* data, unsigned long size);   /* 0 on success */
int rio_host_file_remove(const char* name);                                         /* 0 on success */

/* ---- heap (rlibc_mem.c): the engine's malloc lives in one block the host gave ---- */
void rio_heap_init(void* base, size_t size);
void* rio_malloc(size_t n);
void* rio_calloc(size_t n, size_t m);
void* rio_realloc(void* p, size_t n);
void rio_free(void* p);
size_t rio_heap_free_bytes(void);
size_t rio_heap_largest_free(void);
int rio_heap_check(void);                                      /* 1 when the block chain is consistent */

/* ---- formatted output / input (rlibc_fmt.c) ---- */
#include <stdarg.h>
int rio_vsnprintf(char* s, size_t n, const char* fmt, va_list ap);
int rio_vsscanf(const char* s, const char* fmt, va_list ap);

/* ---- files (rlibc_io.c) ---- */
void rio_files_reset(void);                                    /* close everything, forget cached files (the engine stops) */
void rio_files_select_wad(const char* name);                   /* the IWAD the engine opens under this name (argv): loaded from the game folder or built in */
const char* rio_files_wad_name(void);
int rio_files_wad_is_builtin(void);
void rio_files_set_exit_hook(void (*fn)(int code));
void rio_files_flush_log(void);
int rio_files_open_count(void);
/* what the engine wrote to stderr (the text of I_Error), trimmed; "" when nothing */
const char* rio_files_error_text(void);
void rio_files_clear_error(void);

#endif
