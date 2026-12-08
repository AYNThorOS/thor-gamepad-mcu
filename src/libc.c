// SPDX-License-Identifier: BSD-3-Clause
/* The few C library functions the compiler may call (-nostdlib). */
#include <stddef.h>
#include <stdint.h>
#include <string.h>


void *memcpy(void *dst, const void *src, size_t n)
{
	uint8_t *d = dst;
	const uint8_t *s = src;

	while (n--)
		*d++ = *s++;
	return dst;
}

void *memmove(void *dst, const void *src, size_t n)
{
	uint8_t *d = dst;
	const uint8_t *s = src;

	if (d < s) {
		while (n--)
			*d++ = *s++;
	} else {
		while (n--)
			d[n] = s[n];
	}
	return dst;
}

void *memset(void *dst, int c, size_t n)
{
	uint8_t *d = dst;

	while (n--)
		*d++ = (uint8_t)c;
	return dst;
}

int memcmp(const void *a, const void *b, size_t n)
{
	const uint8_t *x = a, *y = b;

	for (; n; n--, x++, y++)
		if (*x != *y)
			return *x - *y;
	return 0;
}

/* AEABI aliases used by clang for struct copies and clears. */
void __aeabi_memcpy(void *d, const void *s, size_t n) __attribute__((alias("memcpy")));
void __aeabi_memcpy4(void *d, const void *s, size_t n) __attribute__((alias("memcpy")));
void __aeabi_memcpy8(void *d, const void *s, size_t n) __attribute__((alias("memcpy")));
void __aeabi_memmove(void *d, const void *s, size_t n) __attribute__((alias("memmove")));
void __aeabi_memmove4(void *d, const void *s, size_t n) __attribute__((alias("memmove")));
void __aeabi_memclr(void *d, size_t n);
void __aeabi_memclr4(void *d, size_t n) __attribute__((alias("__aeabi_memclr")));
void __aeabi_memclr8(void *d, size_t n) __attribute__((alias("__aeabi_memclr")));
void __aeabi_memset(void *d, size_t n, int c);

void __aeabi_memclr(void *d, size_t n)
{
	memset(d, 0, n);
}

void __aeabi_memset(void *d, size_t n, int c)
{
	memset(d, c, n);
}
