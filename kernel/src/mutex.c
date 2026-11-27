/* Recursive mutexes with priority inheritance; see lxos/mutex.h.
 *
 * Each thread keeps the mutexes it holds in a list (thread->held, linked by
 * mutex->held_next). A thread that blocks on a mutex raises the owner to its
 * own priority. When the owner releases a mutex, it drops to the highest of
 * its base priority and the top waiter of each mutex it still holds, and the
 * mutex goes straight to the highest-priority waiter. A waiter that times out
 * leaves the owner raised until its next release. lx_thread_set_prio() on a
 * blocked waiter passes a raise on to the owner the same way; lowering a
 * waiter, like a timeout, leaves the owner raised until its next release.
 *
 * By default inheritance goes one level: an owner that is itself blocked on
 * another mutex does not pass the priority on. With LXOS_KERNEL_MUTEX_PI_CHAIN
 * the raise follows the chain of owners.
 *
 * lx_thread_delete() releases the mutexes the deleted thread holds through
 * lx_mutex_release_all(). */
#include "lxos/internal/kernel.h"

#if LXOS_COMPONENT_MUTEX

/* A thread blocked on mutex m has wait_obj == &m->waiters and, set by
 * lx_mutex_lock(), wait_data == m. With waiters first the two are equal,
 * which tells the chain walk the thread waits on a mutex. */
_Static_assert(offsetof(struct lx_mutex, waiters) == 0, "waiters must be first");

/* The mutex t is blocked on, or NULL when it waits on something else. */
static struct lx_mutex *lx_mutex_waited(const struct lx_thread *t)
{
	if (t->state != LX_THREAD_BLOCKED || !t->wait_obj ||
	    (uintptr_t)t->wait_obj != t->wait_data)
		return NULL;
	return (struct lx_mutex *)t->wait_data;
}

static void lx_mutex_raise(struct lx_thread *owner, lx_prio_t prio)
{
#if LXOS_KERNEL_MUTEX_PI_CHAIN
	struct lx_mutex *m;

	/* Stops at a thread already at prio or higher, so a deadlock cycle ends. */
	while (prio < owner->prio) {
		lx_sched_set_prio(owner, prio);
		m = lx_mutex_waited(owner);
		if (!m)
			break;
		owner = m->owner;
	}
#else
	if (prio < owner->prio)
		lx_sched_set_prio(owner, prio);
#endif
}

void lx_mutex_waiter_raised(struct lx_thread *t)
{
	struct lx_mutex *m = lx_mutex_waited(t);

	if (m)
		lx_mutex_raise(m->owner, t->prio);
}

lx_prio_t lx_mutex_prio(struct lx_thread *t)
{
	lx_prio_t prio = t->base_prio;

	for (struct lx_mutex *m = t->held; m; m = m->held_next) {
		struct lx_thread *w = lx_wait_first(&m->waiters);
		if (w && w->prio < prio)
			prio = w->prio;
	}
	return prio;
}

static void lx_mutex_take(struct lx_mutex *m, struct lx_thread *t)
{
	m->owner = t;
	m->nest = 1;
	m->held_next = t->held;
	t->held = m;
}

/* Takes m from its owner and gives it to the first waiter, if any. */
static void lx_mutex_release(struct lx_mutex *m)
{
	struct lx_thread *owner = m->owner;
	struct lx_thread *next = lx_wait_first(&m->waiters);
	struct lx_mutex **p = &owner->held;

	while (*p != m)
		p = &(*p)->held_next;
	*p = m->held_next;
	m->owner = NULL;
	m->nest = 0;
	if (owner->state != LX_THREAD_DEAD)
		lx_sched_set_prio(owner, lx_mutex_prio(owner));
	/* Waiters are in priority order, so no one left on m outranks next. */
	if (next) {
		lx_mutex_take(m, next);
		lx_wait_wake(next, LX_OK);
	}
}

void lx_mutex_release_all(struct lx_thread *t)
{
	while (t->held)
		lx_mutex_release(t->held);
}

lx_err_t lx_mutex_init(struct lx_mutex *m)
{
	if (!m)
		return LX_ERR_INVAL;
	lx_list_init(&m->waiters);
	m->owner = NULL;
	m->held_next = NULL;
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
	if (!cur)
		err = LX_ERR_STATE; /* Before lx_kernel_start(). */
	else if (!m->owner)
		lx_mutex_take(m, cur);
	else if (m->owner == cur) {
		if (m->nest == UINT16_MAX)
			err = LX_ERR_STATE;
		else
			m->nest++;
	} else {
		/* Raise the owner only when the caller will really block. */
		if (timeout != LX_NO_WAIT && !lx_sched_lock_nest)
			lx_mutex_raise(m->owner, cur->prio);
		cur->wait_data = (uintptr_t)m;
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
