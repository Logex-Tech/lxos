/* Wait queues: threads blocked on an object, ordered by priority and FIFO
 * within a priority, with an optional timeout. */
#include "lxos/internal/kernel.h"

static void lx_wait_insert(struct lx_list *q, struct lx_thread *t)
{
	struct lx_list *pos;

	for (pos = q->next; pos != q; pos = pos->next)
		if (LX_THREAD_OF(pos)->prio > t->prio)
			break;
	lx_list_insert_before(pos, &t->node);
}

lx_err_t lx_wait_block(struct lx_list *q, lx_tick_t timeout, lx_irq_state_t irq)
{
	struct lx_thread *t = lx_cur_thread;
	lx_err_t err;

	if (lx_port_in_isr())
		err = LX_ERR_ISR;
	else if (timeout == LX_NO_WAIT)
		err = LX_ERR_AGAIN;
	else if (!lx_sched_running || lx_sched_lock_nest)
		err = LX_ERR_STATE;
	else {
		lx_sched_ready_remove(t);
		t->state = LX_THREAD_BLOCKED;
		t->wait_obj = q;
		t->wait_result = LX_ERR_TIMEOUT;
		if (q)
			lx_wait_insert(q, t);
		if (timeout != LX_WAIT_FOREVER)
			lx_tick_timeout_add(t, timeout);
		lx_sched_resched();
		/* The pended switch runs here; we return once woken. */
		lx_port_irq_unlock(irq);
		return t->wait_result;
	}
	lx_port_irq_unlock(irq);
	return err;
}

void lx_wait_detach(struct lx_thread *t)
{
	if (t->wait_obj) {
		lx_list_remove(&t->node);
		t->wait_obj = NULL;
	}
	lx_tick_timeout_remove(t);
}

void lx_wait_wake(struct lx_thread *t, lx_err_t result)
{
	lx_wait_detach(t);
	t->wait_result = result;
	lx_sched_ready_insert(t);
	lx_sched_resched();
}

struct lx_thread *lx_wait_wake_one(struct lx_list *q, lx_err_t result)
{
	struct lx_thread *t = lx_wait_first(q);

	if (t)
		lx_wait_wake(t, result);
	return t;
}

void lx_wait_requeue(struct lx_thread *t)
{
	lx_list_remove(&t->node);
	lx_wait_insert(t->wait_obj, t);
}
