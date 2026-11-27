/* Thread creation, deletion, suspend/resume, yield, sleep, and priority. */
#include "lxos/internal/kernel.h"

lx_err_t lx_thread_create(struct lx_thread *t, const char *name, lx_thread_entry_t entry,
			  void *arg, void *stack, size_t stack_size, lx_prio_t prio)
{
	lx_irq_state_t irq;
	uintptr_t top;

	if (!t || !entry || !stack || prio > LX_PRIO_LOWEST)
		return LX_ERR_INVAL;
	top = ((uintptr_t)stack + stack_size) & ~(uintptr_t)(LX_PORT_STACK_ALIGN - 1);
	if (top <= (uintptr_t)stack)
		return LX_ERR_INVAL;

	irq = lx_port_irq_lock();
	if (t->state != LX_THREAD_DEAD) {
		lx_port_irq_unlock(irq);
		return LX_ERR_STATE;
	}
	t->sp = lx_port_stack_init((void *)top, entry, arg, lx_thread_exit);
	lx_list_init(&t->node);
	lx_list_init(&t->tnode);
	t->wait_obj = NULL;
#if LXOS_COMPONENT_MUTEX
	t->held = NULL;
#endif
	t->prio = prio;
	t->base_prio = prio;
	t->name = name;
	lx_sched_init();
	lx_sched_ready_insert(t);
	lx_sched_resched();
	lx_port_irq_unlock(irq);
	return LX_OK;
}

lx_err_t lx_thread_delete(struct lx_thread *t)
{
	lx_irq_state_t irq;

	if (!t || t == &lx_idle_thread)
		return LX_ERR_INVAL;
	irq = lx_port_irq_lock();
	switch (t->state) {
	case LX_THREAD_DEAD:
		lx_port_irq_unlock(irq);
		return LX_ERR_STATE;
	case LX_THREAD_READY:
		lx_sched_ready_remove(t);
		break;
	case LX_THREAD_BLOCKED:
		lx_wait_detach(t);
		break;
	}
	t->state = LX_THREAD_DEAD;
	if (t == lx_cur_thread)
		lx_sched_lock_nest = 0; /* The lock belonged to the deleted thread. */
#if LXOS_COMPONENT_MUTEX
	lx_mutex_release_all(t);
#endif
	lx_sched_resched();
	lx_port_irq_unlock(irq);
	return LX_OK;
}

void lx_thread_exit(void)
{
	lx_thread_delete(lx_cur_thread);
	for (;;) /* The switch has already run; never reached. */
		;
}

lx_err_t lx_thread_suspend(struct lx_thread *t)
{
	lx_irq_state_t irq;
	lx_err_t err = LX_OK;

	if (!t || t == &lx_idle_thread)
		return LX_ERR_INVAL;
	irq = lx_port_irq_lock();
	if (t->state != LX_THREAD_READY)
		err = LX_ERR_STATE; /* Blocked threads cannot be suspended in the MVP. */
	else if (t == lx_cur_thread && (lx_sched_lock_nest || lx_port_in_isr()))
		err = LX_ERR_STATE;
	else {
		lx_sched_ready_remove(t);
		t->state = LX_THREAD_SUSPENDED;
		lx_sched_resched();
	}
	lx_port_irq_unlock(irq);
	return err;
}

lx_err_t lx_isr_thread_resume(struct lx_thread *t)
{
	lx_irq_state_t irq;
	lx_err_t err = LX_OK;

	if (!t)
		return LX_ERR_INVAL;
	irq = lx_port_irq_lock();
	if (t->state != LX_THREAD_SUSPENDED)
		err = LX_ERR_STATE;
	else {
		lx_sched_ready_insert(t);
		lx_sched_resched();
	}
	lx_port_irq_unlock(irq);
	return err;
}

lx_err_t lx_thread_resume(struct lx_thread *t)
{
	return lx_isr_thread_resume(t);
}

void lx_thread_yield(void)
{
	lx_irq_state_t irq = lx_port_irq_lock();
	struct lx_thread *cur = lx_cur_thread;

	if (cur && cur->state == LX_THREAD_READY) {
		lx_sched_ready_remove(cur);
		lx_sched_ready_insert(cur);
		lx_sched_resched();
	}
	lx_port_irq_unlock(irq);
}

void lx_thread_sleep(lx_tick_t ticks)
{
	lx_wait_block(NULL, ticks, lx_port_irq_lock());
}

struct lx_thread *lx_thread_self(void)
{
	return lx_cur_thread;
}

lx_err_t lx_thread_set_prio(struct lx_thread *t, lx_prio_t prio)
{
	lx_irq_state_t irq;
	lx_err_t err = LX_OK;

	if (!t || t == &lx_idle_thread || prio > LX_PRIO_LOWEST)
		return LX_ERR_INVAL;
	irq = lx_port_irq_lock();
	if (t->state == LX_THREAD_DEAD)
		err = LX_ERR_STATE;
	else {
		t->base_prio = prio;
#if LXOS_COMPONENT_MUTEX
		prio = lx_mutex_prio(t); /* Keep the raise from mutexes it holds. */
#endif
		lx_sched_set_prio(t, prio);
#if LXOS_COMPONENT_MUTEX
		lx_mutex_waiter_raised(t); /* A raised waiter raises the owner. */
#endif
	}
	lx_port_irq_unlock(irq);
	return err;
}
