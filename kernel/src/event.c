/* Event flags: 32 bits that threads wait on, for any or all bits of a mask. */
#include "lxos/internal/kernel.h"

#if LXOS_COMPONENT_EVENT

/* What a blocked waiter wants. It lives on the waiter's stack and
 * thread->wait_data points to it; the setter fills in flags before waking it. */
struct lx_event_waiter {
	uint32_t mask;
	unsigned opts;
	uint32_t flags;
};

static bool lx_event_match(uint32_t flags, uint32_t mask, unsigned opts)
{
	return (opts & LX_EVENT_ALL) ? (flags & mask) == mask : (flags & mask) != 0;
}

lx_err_t lx_event_init(struct lx_event *e, uint32_t initial)
{
	if (!e)
		return LX_ERR_INVAL;
	lx_list_init(&e->waiters);
	e->flags = initial;
	return LX_OK;
}

lx_err_t lx_event_wait(struct lx_event *e, uint32_t mask, unsigned opts, uint32_t *flags,
		       lx_tick_t timeout)
{
	struct lx_event_waiter w;
	lx_irq_state_t irq;
	lx_err_t err;

	if (!e || !mask || (opts & ~(LX_EVENT_ALL | LX_EVENT_CLEAR)))
		return LX_ERR_INVAL;
	if (lx_port_in_isr())
		return LX_ERR_ISR;
	irq = lx_port_irq_lock();
	if (lx_event_match(e->flags, mask, opts)) {
		w.flags = e->flags;
		if (opts & LX_EVENT_CLEAR)
			e->flags &= ~mask;
		lx_port_irq_unlock(irq);
		err = LX_OK;
	} else {
		w.mask = mask;
		w.opts = opts;
		if (lx_cur_thread) /* NULL before lx_kernel_start(); lx_wait_block() then fails. */
			lx_cur_thread->wait_data = (uintptr_t)&w;
		err = lx_wait_block(&e->waiters, timeout, irq);
	}
	if (err == LX_OK && flags)
		*flags = w.flags;
	return err;
}

/* Every waiter whose condition holds after the set wakes, in priority order.
 * Bits that LX_EVENT_CLEAR waiters asked to clear are cleared only after all
 * waiters were checked, so one set wakes every matching waiter. */
lx_err_t lx_isr_event_set(struct lx_event *e, uint32_t mask)
{
	struct lx_list *pos, *next;
	lx_irq_state_t irq;
	uint32_t clear = 0;

	if (!e)
		return LX_ERR_INVAL;
	irq = lx_port_irq_lock();
	e->flags |= mask;
	for (pos = e->waiters.next; pos != &e->waiters; pos = next) {
		struct lx_thread *t = LX_THREAD_OF(pos);
		struct lx_event_waiter *w = (struct lx_event_waiter *)t->wait_data;

		next = pos->next;
		if (lx_event_match(e->flags, w->mask, w->opts)) {
			w->flags = e->flags;
			if (w->opts & LX_EVENT_CLEAR)
				clear |= w->mask;
			lx_wait_wake(t, LX_OK);
		}
	}
	e->flags &= ~clear;
	lx_port_irq_unlock(irq);
	return LX_OK;
}

lx_err_t lx_event_set(struct lx_event *e, uint32_t mask)
{
	return lx_isr_event_set(e, mask);
}

/* Clearing bits never satisfies a waiter, so nothing wakes. */
lx_err_t lx_isr_event_clear(struct lx_event *e, uint32_t mask)
{
	lx_irq_state_t irq;

	if (!e)
		return LX_ERR_INVAL;
	irq = lx_port_irq_lock();
	e->flags &= ~mask;
	lx_port_irq_unlock(irq);
	return LX_OK;
}

lx_err_t lx_event_clear(struct lx_event *e, uint32_t mask)
{
	return lx_isr_event_clear(e, mask);
}

uint32_t lx_event_get(const struct lx_event *e)
{
	return e->flags;
}

#endif
