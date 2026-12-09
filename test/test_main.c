// SPDX-License-Identifier: BSD-3-Clause
#include "test.h"

int test_checks;
int test_failures;

int main(void)
{
	static const struct {
		const char *name;
		void (*fn)(void);
	} suites[] = {
		{ "proto", test_proto },
		{ "stickmath", test_stickmath },
		{ "config", test_config },
		{ "swi2c", test_swi2c },
		{ "input", test_input },
	};
	unsigned int i;

	for (i = 0; i < sizeof(suites) / sizeof(suites[0]); i++) {
		int before = test_failures;

		suites[i].fn();
		printf("%-10s %s\n", suites[i].name,
		       test_failures == before ? "ok" : "FAILED");
	}
	printf("%d checks, %d failures\n", test_checks, test_failures);
	return test_failures ? 1 : 0;
}
