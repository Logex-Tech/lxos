/* Counting semaphores.
 *
 * A give with waiters hands the unit straight to the first waiter and leaves
 * the count at 0, so a thread that takes between the give and the waiter's
 * switch cannot steal it. Waiters are only ever queued while the count is 0. */
#include "lxos/internal/kernel.h"

#if LXOS_COMPONENT_SEM

lx_err_t lx_sem_init(struct lx_sem *s, uint32_t initial, uint32_t max)
{
	if (!s || !max || initial > max)
		return LX_ERR_INVAL;
	lx_list_init(&s->waiters);
	s->count = initial;
	s->max = max;
	return LX_OK;
}

/* LX_NO_WAIT is handled here, not by lx_wait_block(), which reports LX_ERR_ISR
 * before LX_ERR_AGAIN; lx_isr_sem_take() must return LX_ERR_AGAIN. */
lx_err_t lx_sem_take(struct lx_sem *s, lx_tick_t timeout)
{
	lx_irq_state_t irq = lx_port_irq_lock();
	lx_err_t err = LX_ERR_AGAIN;

	if (!s->count && timeout != LX_NO_WAIT)
		return lx_wait_block(&s->waiters, timeout, irq);
	if (s->count) {
		s->count--;
		err = LX_OK;
	}
	lx_port_irq_unlock(irq);
	return err;
}

lx_err_t lx_isr_sem_take(struct lx_sem *s)
{
	return lx_sem_take(s, LX_NO_WAIT);
}

lx_err_t lx_isr_sem_give(struct lx_sem *s)
{
	lx_irq_state_t irq = lx_port_irq_lock();
	lx_err_t err = LX_OK;

	if (!lx_wait_wake_one(&s->waiters, LX_OK)) {
		if (s->count < s->max)
			s->count++;
		else
			err = LX_ERR_AGAIN;
	}
	lx_port_irq_unlock(irq);
	return err;
}

lx_err_t lx_sem_give(struct lx_sem *s)
{
	return lx_isr_sem_give(s);
}

uint32_t lx_sem_count(const struct lx_sem *s)
{
	return s->count;
}

#endif
