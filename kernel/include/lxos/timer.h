/* Software timers.
 *
 * Callbacks run in the tick interrupt, so they may only call lx_isr_* functions
 * and must be short. Running them in a timer thread instead is a later option
 * (LXOS_KERNEL_TIMER_THREAD). */
#ifndef LXOS_TIMER_H
#define LXOS_TIMER_H

#include "lxos/types.h"

#if LXOS_COMPONENT_TIMER

struct lx_timer;

typedef void (*lx_timer_fn_t)(struct lx_timer *t, void *arg);

struct lx_timer {
	struct lx_list node; /* Link in the list of running timers, sorted by expiry. */
	lx_tick_t expiry;
	lx_tick_t period; /* 0 for a one-shot timer. */
	lx_timer_fn_t fn;
	void *arg;
};

lx_err_t lx_timer_init(struct lx_timer *t, lx_timer_fn_t fn, void *arg);

/* Runs fn after delay ticks, then every period ticks unless period is 0.
 * Starting a running timer restarts it. */
lx_err_t lx_timer_start(struct lx_timer *t, lx_tick_t delay, lx_tick_t period);
lx_err_t lx_timer_stop(struct lx_timer *t);
lx_err_t lx_isr_timer_start(struct lx_timer *t, lx_tick_t delay, lx_tick_t period);
lx_err_t lx_isr_timer_stop(struct lx_timer *t);

bool lx_timer_running(const struct lx_timer *t);

#endif
#endif
