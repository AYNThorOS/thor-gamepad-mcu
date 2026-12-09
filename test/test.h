/* SPDX-License-Identifier: BSD-3-Clause */
/* Minimal host test harness. */
#ifndef TEST_H
#define TEST_H

#include <stdio.h>

extern int test_checks;
extern int test_failures;

#define CHECK(c) do {							\
	test_checks++;							\
	if (!(c)) {							\
		test_failures++;					\
		fprintf(stderr, "%s:%d: CHECK(%s) failed\n",		\
			__FILE__, __LINE__, #c);			\
	}								\
} while (0)

#define CHECK_EQ(a, b) do {						\
	long long _a = (long long)(a), _b = (long long)(b);		\
	test_checks++;							\
	if (_a != _b) {							\
		test_failures++;					\
		fprintf(stderr, "%s:%d: %s == %lld, expected %s == %lld\n", \
			__FILE__, __LINE__, #a, _a, #b, _b);		\
	}								\
} while (0)

void test_proto(void);
void test_stickmath(void);
void test_config(void);
void test_swi2c(void);
void test_input(void);

#endif /* TEST_H */
