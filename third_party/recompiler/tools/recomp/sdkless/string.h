/* Stand-in for the recompiled library's build without an SDK (build_library.py): the functions the
 * generated code calls (memmove: rep movs between buffers that may overlap); the game process
 * provides them (libSystem, on Linux the C library). */
#pragma once
#include <stddef.h>
void *memcpy(void *restrict dst, const void *restrict src, size_t n);
void *memmove(void *dst, const void *src, size_t n);
void *memset(void *dst, int c, size_t n);
