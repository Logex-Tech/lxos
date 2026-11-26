/* Recursive mutexes with priority inheritance. Threads only; ISRs cannot use them.
 *
 * A waiter raises the owner's priority. On release the owner drops to the
 * highest of its base priority and the top waiter of each mutex it still
 * holds. By default inheritance goes one level; with
 * LXOS_KERNEL_MUTEX_PI_CHAIN it follows a chain of owners blocked on other
 * mutexes. */
#ifndef LXOS_MUTEX_H
#define LXOS_MUTEX_H

#include "lxos/types.h"

#if LXOS_COMPONENT_MUTEX

struct lx_thread;

struct lx_mutex {
	struct lx_list waiters;
	struct lx_thread *owner;
	struct lx_mutex *held_next; /* Next mutex in owner->held. */
	uint16_t nest; /* How many times the owner has locked it. */
};

lx_err_t lx_mutex_init(struct lx_mutex *m);

/* The owner may lock again; each lock needs one unlock. */
lx_err_t lx_mutex_lock(struct lx_mutex *m, lx_tick_t timeout);

/* Returns LX_ERR_STATE when the caller is not the owner. */
lx_err_t lx_mutex_unlock(struct lx_mutex *m);

#endif
#endif
