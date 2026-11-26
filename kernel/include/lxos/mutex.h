/* Recursive mutexes with priority inheritance. Threads only; ISRs cannot use them.
 *
 * MVP inheritance goes one level: a waiter raises the owner's priority, and
 * the owner drops back to its base priority when it releases the mutex. Chained
 * inheritance through several mutexes is a later option
 * (LXOS_KERNEL_MUTEX_PI_CHAIN). */
#ifndef LXOS_MUTEX_H
#define LXOS_MUTEX_H

#include "lxos/types.h"

#if LXOS_COMPONENT_MUTEX

struct lx_thread;

struct lx_mutex {
	struct lx_list waiters;
	struct lx_thread *owner;
	uint16_t nest; /* How many times the owner has locked it. */
};

lx_err_t lx_mutex_init(struct lx_mutex *m);

/* The owner may lock again; each lock needs one unlock. */
lx_err_t lx_mutex_lock(struct lx_mutex *m, lx_tick_t timeout);

/* Returns LX_ERR_STATE when the caller is not the owner. */
lx_err_t lx_mutex_unlock(struct lx_mutex *m);

#endif
#endif
