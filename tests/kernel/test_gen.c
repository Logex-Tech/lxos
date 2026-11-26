/* The configuration generated from tests/kernel/lxos.yaml compiles against the
 * kernel headers and holds the values written in the YAML. */
#include <stdio.h>
#include <string.h>

#include "lxos/config.h"
#include "lxos_gen.c"

static int failures;

#define CHECK(cond)                                                          \
	do {                                                                 \
		if (!(cond)) {                                               \
			printf("%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
			failures++;                                          \
		}                                                            \
	} while (0)

void test_worker_entry(void *arg) { (void)arg; }
void test_logger_entry(void *arg) { (void)arg; }

int main(void)
{
	/* Set in the YAML, and schema defaults for the keys it leaves out. */
	_Static_assert(LXOS_KERNEL_TICK_HZ == 1000, "kernel.tick_hz");
	_Static_assert(LXOS_KERNEL_MAX_PRIORITIES == 32, "kernel.max_priorities default");
	_Static_assert(LXOS_KERNEL_TIMESLICE_MS == 10, "kernel.timeslice_ms default");
	_Static_assert(LXOS_KERNEL_IDLE_STACK_SIZE == 512, "kernel.idle_stack_size default");
	_Static_assert(LXOS_COMPONENT_SEM && LXOS_COMPONENT_MUTEX && LXOS_COMPONENT_QUEUE &&
			       LXOS_COMPONENT_EVENT && LXOS_COMPONENT_TIMER,
		       "components");

	CHECK(lx_static_thread_count == 2);
	CHECK(strcmp(lx_static_threads[0].name, "worker") == 0);
	CHECK(lx_static_threads[0].entry == test_worker_entry);
	CHECK(lx_static_threads[0].prio == 4);
	CHECK(lx_static_threads[0].stack_size == 1024);
	CHECK(lx_static_threads[0].stack == lx_stack_worker);
	CHECK(lx_static_threads[0].thread == &lx_tcb_worker);
	CHECK((uintptr_t)lx_static_threads[0].stack % LX_PORT_STACK_ALIGN == 0);
	CHECK(strcmp(lx_static_threads[1].name, "logger") == 0);
	CHECK(lx_static_threads[1].entry == test_logger_entry);
	CHECK(lx_static_threads[1].prio == 31);
	CHECK(lx_static_threads[1].stack_size == 256);

	return failures != 0;
}
