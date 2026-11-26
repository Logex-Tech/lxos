/* The tick counter and the timeout list of blocked threads, sorted by the
 * tick at which they wake. */
#include "lxos/internal/kernel.h"

volatile lx_tick_t lx_tick_count;

static struct lx_list lx_timeouts = {&lx_timeouts, &lx_timeouts};

#define LX_THREAD_OF_TNODE(n) LX_CONTAINER_OF(n, struct lx_thread, tnode)

lx_tick_t lx_tick_get(void)
{
	return lx_tick_count;
}

void lx_tick_timeout_add(struct lx_thread *t, lx_tick_t ticks)
{
	struct lx_list *pos;

	if (ticks > INT32_MAX)
		ticks = INT32_MAX;
	t->wake_tick = lx_tick_count + ticks;
	/* After every thread that wakes at the same tick or earlier. */
	for (pos = lx_timeouts.next; pos != &lx_timeouts; pos = pos->next)
		if (lx_tick_before(t->wake_tick, LX_THREAD_OF_TNODE(pos)->wake_tick))
			break;
	lx_list_insert_before(pos, &t->tnode);
}

void lx_tick_timeout_remove(struct lx_thread *t)
{
	lx_list_remove(&t->tnode);
}

#if LXOS_COMPONENT_TIMER
/* Runs the software timers that are due. timer.c (phase 2.5) defines it;
 * this empty default links when the app uses no timer. */
__attribute__((weak)) void lx_timer_tick(void)
{
}
#endif

void lx_kernel_tick(void)
{
	lx_irq_state_t irq = lx_port_irq_lock();
	lx_tick_t now = ++lx_tick_count;

	while (!lx_list_empty(&lx_timeouts)) {
		struct lx_thread *t = LX_THREAD_OF_TNODE(lx_timeouts.next);
		if (lx_tick_before(now, t->wake_tick))
			break;
		lx_wait_wake(t, LX_ERR_TIMEOUT);
	}
#if LXOS_KERNEL_TIMESLICE_MS > 0
	lx_sched_slice_tick();
#endif
#if LXOS_COMPONENT_TIMER
	lx_timer_tick();
#endif
	lx_sched_resched();
	lx_port_irq_unlock(irq);
}
