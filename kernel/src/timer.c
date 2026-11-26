/* Software timers. Running timers sit on one list sorted by expiry; the tick
 * interrupt runs the callbacks of those that are due, with the irq lock held,
 * so callbacks may only call lx_isr_* functions.
 *
 * Every function here only takes the irq lock and never blocks, so the thread
 * and ISR versions share one implementation. A timer thread
 * (LXOS_KERNEL_TIMER_THREAD) is a later option. */
#include "lxos/internal/kernel.h"

#if LXOS_COMPONENT_TIMER

static struct lx_list lx_timers = {&lx_timers, &lx_timers};

#define LX_TIMER_OF(n) LX_CONTAINER_OF(n, struct lx_timer, node)

/* Links t after every timer that expires at the same tick or earlier, so
 * timers due on one tick run in the order they were started. */
static void lx_timer_insert(struct lx_timer *t)
{
	struct lx_list *pos;

	for (pos = lx_timers.next; pos != &lx_timers; pos = pos->next)
		if (lx_tick_before(t->expiry, LX_TIMER_OF(pos)->expiry))
			break;
	lx_list_insert_before(pos, &t->node);
}

lx_err_t lx_timer_init(struct lx_timer *t, lx_timer_fn_t fn, void *arg)
{
	if (!t || !fn)
		return LX_ERR_INVAL;
	lx_list_init(&t->node);
	t->expiry = 0;
	t->period = 0;
	t->fn = fn;
	t->arg = arg;
	return LX_OK;
}

lx_err_t lx_isr_timer_start(struct lx_timer *t, lx_tick_t delay, lx_tick_t period)
{
	lx_irq_state_t irq;

	if (!t || !t->fn)
		return LX_ERR_INVAL;
	/* A delay of 0 fires on the next tick, as 1 does; this also keeps a
	 * callback that restarts its timer from running again in the same tick.
	 * Delays past INT32_MAX are cut so lx_tick_before() stays valid. */
	if (delay == 0)
		delay = 1;
	if (delay > INT32_MAX)
		delay = INT32_MAX;
	if (period > INT32_MAX)
		period = INT32_MAX;

	irq = lx_port_irq_lock();
	lx_list_remove(&t->node);
	t->expiry = lx_tick_count + delay;
	t->period = period;
	lx_timer_insert(t);
	lx_port_irq_unlock(irq);
	return LX_OK;
}

lx_err_t lx_timer_start(struct lx_timer *t, lx_tick_t delay, lx_tick_t period)
{
	return lx_isr_timer_start(t, delay, period);
}

/* Returns LX_ERR_STATE when t was not running, for example a one-shot timer
 * that has already fired. */
lx_err_t lx_isr_timer_stop(struct lx_timer *t)
{
	lx_irq_state_t irq;
	lx_err_t err = LX_OK;

	if (!t)
		return LX_ERR_INVAL;
	irq = lx_port_irq_lock();
	if (lx_list_empty(&t->node))
		err = LX_ERR_STATE;
	lx_list_remove(&t->node);
	lx_port_irq_unlock(irq);
	return err;
}

lx_err_t lx_timer_stop(struct lx_timer *t)
{
	return lx_isr_timer_stop(t);
}

bool lx_timer_running(const struct lx_timer *t)
{
	return !lx_list_empty(&t->node);
}

void lx_timer_tick(void)
{
	lx_tick_t now = lx_tick_count;

	while (!lx_list_empty(&lx_timers)) {
		struct lx_timer *t = LX_TIMER_OF(lx_timers.next);
		if (lx_tick_before(now, t->expiry))
			break;
		/* Unlink or requeue before the callback, so it may stop or
		 * restart any timer, its own included. A periodic timer keeps
		 * its phase: the next expiry counts from this one, not from now. */
		lx_list_remove(&t->node);
		if (t->period) {
			t->expiry += t->period;
			lx_timer_insert(t);
		}
		t->fn(t, t->arg);
	}
}

#endif
