/* Tick comparisons across wrap, and tick/ms conversions at the 1000 Hz of tests/kernel/lxos.yaml. */
#include <stdio.h>

#include "lxos/tick.h"

static int failures;

#define CHECK(cond)                                                          \
	do {                                                                 \
		if (!(cond)) {                                               \
			printf("%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
			failures++;                                          \
		}                                                            \
	} while (0)

int main(void)
{
	_Static_assert(LXOS_KERNEL_TICK_HZ == 1000, "this test assumes tests/kernel/lxos.yaml sets 1000 Hz");

	CHECK(lx_tick_before(1, 2));
	CHECK(!lx_tick_before(2, 2));
	CHECK(!lx_tick_before(3, 2));
	CHECK(lx_tick_before(UINT32_MAX - 5, 3)); /* 3 comes after the wrap. */
	CHECK(!lx_tick_before(3, UINT32_MAX - 5));

	CHECK(lx_ms_to_ticks(0) == 0);
	CHECK(lx_ms_to_ticks(1) == 1);
	CHECK(lx_ms_to_ticks(1500) == 1500);
	CHECK(lx_ticks_to_ms(1500) == 1500);

	return failures != 0;
}
