/* Hand-written stand-in for the thread table part of the generated lxos_gen.c.
 * It is what the generator writes for this app layer:
 *
 *   threads:
 *     - { name: stub_a, entry: stub_thread_a, priority: 4, stack_size: 1024 }
 *     - { name: stub_b, entry: stub_thread_b, priority: 5, stack_size: 1024 }
 *
 * The real file also holds the vector or PFIC table and the peripheral
 * instance tables, which depend on the arch and soc layers. */
#include "lxos/thread.h"
#include "lx_port_arch.h"

void stub_thread_a(void *arg);
void stub_thread_b(void *arg);

static struct lx_thread lx_tcb_stub_a;
static struct lx_thread lx_tcb_stub_b;
static unsigned char lx_stack_stub_a[1024] __attribute__((aligned(LX_PORT_STACK_ALIGN)));
static unsigned char lx_stack_stub_b[1024] __attribute__((aligned(LX_PORT_STACK_ALIGN)));

const struct lx_thread_desc lx_static_threads[] = {
	{
		.name = "stub_a",
		.entry = stub_thread_a,
		.arg = 0,
		.stack = lx_stack_stub_a,
		.stack_size = sizeof lx_stack_stub_a,
		.thread = &lx_tcb_stub_a,
		.prio = 4,
	},
	{
		.name = "stub_b",
		.entry = stub_thread_b,
		.arg = 0,
		.stack = lx_stack_stub_b,
		.stack_size = sizeof lx_stack_stub_b,
		.thread = &lx_tcb_stub_b,
		.prio = 5,
	},
};

const unsigned lx_static_thread_count = sizeof lx_static_threads / sizeof lx_static_threads[0];
