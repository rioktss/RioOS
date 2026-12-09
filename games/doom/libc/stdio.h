/* RioOS Doom port: the small part of <stdio.h> the engine uses. Files are served by libc/rlibc.c (an embedded WAD, an in-memory
   save area and, when the kernel file system is reachable, files of the virtual file system). */
#ifndef RIO_STDIO_H
#define RIO_STDIO_H
#include <stddef.h>
#include <stdarg.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct RioFile FILE;
extern FILE* const rio_stdin;
extern FILE* const rio_stdout;
extern FILE* const rio_stderr;
#define stdin rio_stdin
#define stdout rio_stdout
#define stderr rio_stderr
#define EOF (-1)
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#define BUFSIZ 512
int printf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
int fprintf(FILE* f, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
int sprintf(char* s, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
int snprintf(char* s, size_t n, const char* fmt, ...) __attribute__((format(printf, 3, 4)));
int vprintf(const char* fmt, va_list ap);
int vfprintf(FILE* f, const char* fmt, va_list ap);
int vsprintf(char* s, const char* fmt, va_list ap);
int vsnprintf(char* s, size_t n, const char* fmt, va_list ap);
int sscanf(const char* s, const char* fmt, ...);
FILE* fopen(const char* path, const char* mode);
int fclose(FILE* f);
size_t fread(void* p, size_t size, size_t n, FILE* f);
size_t fwrite(const void* p, size_t size, size_t n, FILE* f);
int fseek(FILE* f, long off, int whence);
long ftell(FILE* f);
void rewind(FILE* f);
int fflush(FILE* f);
int fputs(const char* s, FILE* f);
int puts(const char* s);
int fputc(int c, FILE* f);
int putc(int c, FILE* f);
int putchar(int c);
int fgetc(FILE* f);
int getc(FILE* f);
char* fgets(char* s, int n, FILE* f);
int feof(FILE* f);
int ferror(FILE* f);
int remove(const char* path);
int rename(const char* a, const char* b);
void setbuf(FILE* f, char* buf);
#ifdef __cplusplus
}
#endif
#endif
