/* Kernel start-up and the idle thread. */
#include "lxos/internal/kernel.h"

struct lx_thread lx_idle_thread;
static unsigned char lx_idle_stack[LXOS_KERNEL_IDLE_STACK_SIZE]
	__attribute__((aligned(LX_PORT_STACK_ALIGN)));

static void lx_idle_entry(void *arg)
{
	(void)arg;
	for (;;)
		lx_port_idle();
}

void lx_kernel_start(void)
{
	for (unsigned i = 0; i < lx_static_thread_count; i++) {
		const struct lx_thread_desc *d = &lx_static_threads[i];
		lx_thread_create(d->thread, d->name, d->entry, d->arg, d->stack, d->stack_size,
				 d->prio);
	}
	lx_thread_create(&lx_idle_thread, "idle", lx_idle_entry, NULL, lx_idle_stack,
			 sizeof lx_idle_stack, LX_PRIO_LOWEST);

	/* The lock stays held: lx_port_start_first() starts the first thread
	 * with interrupts enabled. */
	lx_port_irq_lock();
	lx_sched_running = true;
	lx_cur_thread = NULL;
	lx_sched_resched(); /* Only sets lx_next_thread while lx_cur_thread is NULL. */
	lx_port_tick_init(LXOS_KERNEL_TICK_HZ);
	lx_port_start_first();
}
