/* Recursive mutexes with priority inheritance; see lxos/mutex.h.
 *
 * A thread that blocks on a mutex raises the owner to its own priority. The
 * owner drops back to its base priority when it releases the mutex, and the
 * mutex goes straight to the highest-priority waiter. A waiter that times out
 * leaves the owner raised until the release.
 *
 * Inheritance goes one level: an owner that is itself blocked on another
 * mutex does not pass the priority on. Neither the TCB nor the mutex records
 * which mutexes a thread holds, so the release restores the base priority
 * even when the owner still holds another mutex with waiters. Chained
 * inheritance (LXOS_KERNEL_MUTEX_PI_CHAIN) needs that record first.
 *
 * lx_thread_delete() does not release mutexes. The next lock of a mutex whose
 * owner is dead releases it on the owner's behalf first. */
#include "lxos/internal/kernel.h"

#if LXOS_COMPONENT_MUTEX

/* Takes m from its owner and gives it to the first waiter, if any. */
static void lx_mutex_release(struct lx_mutex *m)
{
	struct lx_thread *owner = m->owner;
	struct lx_thread *next = lx_wait_first(&m->waiters);

	if (owner->state != LX_THREAD_DEAD)
		lx_sched_set_prio(owner, owner->base_prio);
	m->owner = next;
	m->nest = next ? 1 : 0;
	/* Waiters are in priority order, so no one left on m outranks next. */
	if (next)
		lx_wait_wake(next, LX_OK);
}

lx_err_t lx_mutex_init(struct lx_mutex *m)
{
	if (!m)
		return LX_ERR_INVAL;
	lx_list_init(&m->waiters);
	m->owner = NULL;
	m->nest = 0;
	return LX_OK;
}

lx_err_t lx_mutex_lock(struct lx_mutex *m, lx_tick_t timeout)
{
	lx_irq_state_t irq;
	struct lx_thread *cur;
	lx_err_t err = LX_OK;

	if (!m)
		return LX_ERR_INVAL;
	if (lx_port_in_isr())
		return LX_ERR_ISR;
	irq = lx_port_irq_lock();
	cur = lx_cur_thread;
	if (m->owner && m->owner->state == LX_THREAD_DEAD)
		lx_mutex_release(m);
	if (!cur)
		err = LX_ERR_STATE; /* Before lx_kernel_start(). */
	else if (!m->owner) {
		m->owner = cur;
		m->nest = 1;
	} else if (m->owner == cur) {
		if (m->nest == UINT16_MAX)
			err = LX_ERR_STATE;
		else
			m->nest++;
	} else {
		/* Raise the owner only when the caller will really block. */
		if (timeout != LX_NO_WAIT && !lx_sched_lock_nest && cur->prio < m->owner->prio)
			lx_sched_set_prio(m->owner, cur->prio);
		/* On LX_OK lx_mutex_release() has made the caller the owner. */
		return lx_wait_block(&m->waiters, timeout, irq);
	}
	lx_port_irq_unlock(irq);
	return err;
}

lx_err_t lx_mutex_unlock(struct lx_mutex *m)
{
	lx_irq_state_t irq;
	lx_err_t err = LX_OK;

	if (!m)
		return LX_ERR_INVAL;
	if (lx_port_in_isr())
		return LX_ERR_ISR;
	irq = lx_port_irq_lock();
	if (!m->owner || m->owner != lx_cur_thread)
		err = LX_ERR_STATE;
	else if (--m->nest == 0)
		lx_mutex_release(m);
	lx_port_irq_unlock(irq);
	return err;
}

#endif
