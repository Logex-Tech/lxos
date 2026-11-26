/* Counting semaphores. */
#ifndef LXOS_SEM_H
#define LXOS_SEM_H

#include "lxos/types.h"

#if LXOS_COMPONENT_SEM

struct lx_sem {
	struct lx_list waiters;
	uint32_t count;
	uint32_t max;
};

/* Sets the count to initial; give fails with LX_ERR_AGAIN once count is max. */
lx_err_t lx_sem_init(struct lx_sem *s, uint32_t initial, uint32_t max);

lx_err_t lx_sem_take(struct lx_sem *s, lx_tick_t timeout);
lx_err_t lx_sem_give(struct lx_sem *s);

/* Never block; lx_isr_sem_take returns LX_ERR_AGAIN when the count is 0. */
lx_err_t lx_isr_sem_take(struct lx_sem *s);
lx_err_t lx_isr_sem_give(struct lx_sem *s);

uint32_t lx_sem_count(const struct lx_sem *s);

#endif
#endif
