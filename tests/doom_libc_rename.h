/* MIT License - Copyright (c) 2026 Rio okta kusuma
 *
 * Host test of the Doom port's C library (games/doom/rioos/rlibc_*.c): every function the library defines is renamed with the prefix hl_ so that
 * it can be linked next to the host's own C library and compared against it. Force-included (-include) into the library sources only.
 */
#ifndef DOOM_LIBC_RENAME_H
#define DOOM_LIBC_RENAME_H
#define abs hl_abs
#define atoi hl_atoi
#define atol hl_atol
#define bsearch hl_bsearch
#define calloc hl_calloc
#define free hl_free
#define getenv hl_getenv
#define isalnum hl_isalnum
#define isalpha hl_isalpha
#define isdigit hl_isdigit
#define islower hl_islower
#define isprint hl_isprint
#define ispunct hl_ispunct
#define isspace hl_isspace
#define isupper hl_isupper
#define isxdigit hl_isxdigit
#define labs hl_labs
#define malloc hl_malloc
#define memchr hl_memchr
#define qsort hl_qsort
#define rand hl_rand
#define realloc hl_realloc
#define srand hl_srand
#define strcasecmp hl_strcasecmp
#define strcat hl_strcat
#define strchr hl_strchr
#define strcmp hl_strcmp
#define strcpy hl_strcpy
#define strdup hl_strdup
#define strerror hl_strerror
#define strlen hl_strlen
#define strncasecmp hl_strncasecmp
#define strncat hl_strncat
#define strncmp hl_strncmp
#define strncpy hl_strncpy
#define strrchr hl_strrchr
#define strstr hl_strstr
#define strtol hl_strtol
#define strtoul hl_strtoul
#define system hl_system
#define tolower hl_tolower
#define toupper hl_toupper
#endif
