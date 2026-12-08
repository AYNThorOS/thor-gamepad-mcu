/* SPDX-License-Identifier: BSD-3-Clause */
/* Freestanding firmware build: the string functions in src/libc.c. */
#ifndef FW_STRING_H
#define FW_STRING_H

#include <stddef.h>

void *memcpy(void *dst, const void *src, size_t n);
void *memmove(void *dst, const void *src, size_t n);
void *memset(void *dst, int c, size_t n);
int memcmp(const void *a, const void *b, size_t n);

#endif /* FW_STRING_H */
