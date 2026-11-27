/* Interfaces between kernel source files: the scheduler (sched.c), the tick
 * and timeout list (tick.c), and wait queues (wait.c). Synchronization
 * primitives (sem.c, mutex.c, ...) build on these; applications and ports do
 * not include this header.
 *
 * Unless a comment says otherwise, every function here must be called with
 * the irq lock held (lx_port_irq_lock()), from a thread or an ISR. */
#ifndef LXOS_INTERNAL_KERNEL_H
#define LXOS_INTERNAL_KERNEL_H

#include "lxos/lxos.h"
#include "lxos/port.h"
#include "lxos/internal/list.h"

/* struct lx_thread.state. A zeroed TCB is DEAD. */
enum {
	LX_THREAD_DEAD = 0,
	LX_THREAD_READY,     /* In a ready list; the running thread is READY too. */
	LX_THREAD_BLOCKED,   /* In a wait queue, the timeout list, or both. */
	LX_THREAD_SUSPENDED, /* Stopped by lx_thread_suspend(). */
};

#define LX_THREAD_OF(n) LX_CONTAINER_OF(n, struct lx_thread, node)

/* Round-robin slice length in ticks; 0 when round robin is compiled out. */
#if LXOS_KERNEL_TIMESLICE_MS > 0
#define LX_SLICE_TICKS (lx_ms_to_ticks(LXOS_KERNEL_TIMESLICE_MS) ? lx_ms_to_ticks(LXOS_KERNEL_TIMESLICE_MS) : 1)
#endif

/* ---- sched.c ---- */

/* True once lx_kernel_start() has picked the first thread. */
extern bool lx_sched_running;
/* Nesting depth of lx_sched_lock(). */
extern uint8_t lx_sched_lock_nest;

/* Sets up the ready lists. Called by lx_thread_create(), so threads may be
 * created before lx_kernel_start(); calls after the first do nothing. */
void lx_sched_init(void);

/* Appends t to the tail of its priority's ready list and marks it READY. */
void lx_sched_ready_insert(struct lx_thread *t);
/* Takes t out of its ready list. The caller sets its new state. */
void lx_sched_ready_remove(struct lx_thread *t);

/* Picks the thread that should run, stores it in lx_next_thread, and pends a
 * switch when it is not lx_cur_thread. Cheap and idempotent: call it after
 * any change that may make another thread the best one. While the scheduler
 * is locked it keeps the current thread, unless that thread is no longer
 * ready. Does nothing before lx_kernel_start(). */
void lx_sched_resched(void);

/* Changes t's current (effective) priority, moving it within its ready list
 * or wait queue, and reschedules. base_prio is not touched; mutex priority
 * inheritance raises and restores priorities with this. */
void lx_sched_set_prio(struct lx_thread *t, lx_prio_t prio);

#if LXOS_KERNEL_TIMESLICE_MS > 0
/* Called once per tick: rotates the running thread to the tail of its ready
 * list when its slice runs out and another thread shares its priority. */
void lx_sched_slice_tick(void);
#endif

/* ---- tick.c ---- */

/* The tick counter behind lx_tick_get(). */
extern volatile lx_tick_t lx_tick_count;

/* Puts t on the timeout list to wake ticks ticks from now. Timeouts longer
 * than INT32_MAX ticks are cut to INT32_MAX so lx_tick_before() stays valid.
 * Do not pass LX_WAIT_FOREVER; forever means not on the list. */
void lx_tick_timeout_add(struct lx_thread *t, lx_tick_t ticks);
/* Takes t off the timeout list; harmless when it is not on it. */
void lx_tick_timeout_remove(struct lx_thread *t);

#if LXOS_COMPONENT_TIMER
/* Defined by timer.c; lx_kernel_tick() calls it once per tick with the irq
 * lock held. tick.c has an empty weak default for apps without timers. */
void lx_timer_tick(void);
#endif

/* ---- wait.c ---- */

/* Blocks the calling thread on wait queue q, or only on the timeout when q is
 * NULL, until another thread or an ISR wakes it with lx_wait_wake*() or
 * timeout ticks pass.
 *
 * The caller holds the irq lock, taken once (not nested), with irq the state
 * lx_port_irq_lock() returned; lx_wait_block() releases it, which lets the
 * pended switch run, and returns once the thread runs again. Set
 * lx_cur_thread->wait_data first if the waker needs an argument.
 *
 * Waiters are ordered by priority, FIFO within a priority, so
 * lx_wait_first() is always the one to wake.
 *
 * Returns the result the waker passed, LX_ERR_TIMEOUT when the timeout
 * passed, LX_ERR_AGAIN for LX_NO_WAIT (without blocking), LX_ERR_ISR in an
 * ISR, and LX_ERR_STATE while the scheduler is locked. */
lx_err_t lx_wait_block(struct lx_list *q, lx_tick_t timeout, lx_irq_state_t irq);

/* Takes the blocked thread t off its wait queue and the timeout list, hands it
 * result, makes it ready, and reschedules. */
void lx_wait_wake(struct lx_thread *t, lx_err_t result);

/* Wakes the first waiter on q with result. Returns it, or NULL when q is empty. */
struct lx_thread *lx_wait_wake_one(struct lx_list *q, lx_err_t result);

/* Takes t off its wait queue and the timeout list without waking it. */
void lx_wait_detach(struct lx_thread *t);

/* Moves the blocked thread t to its place for its current priority. */
void lx_wait_requeue(struct lx_thread *t);

/* The highest-priority waiter on q, or NULL. */
static inline struct lx_thread *lx_wait_first(struct lx_list *q)
{
	return lx_list_empty(q) ? NULL : LX_THREAD_OF(q->next);
}

#if LXOS_COMPONENT_MUTEX
/* ---- mutex.c ---- */

/* The priority t should run at: its base priority, raised to the top waiter
 * of each mutex it holds. */
lx_prio_t lx_mutex_prio(struct lx_thread *t);
/* Called after t's priority changed. When t is blocked on a mutex, raises
 * its owner to t's priority, along the chain of owners with
 * LXOS_KERNEL_MUTEX_PI_CHAIN. Never lowers anyone. */
void lx_mutex_waiter_raised(struct lx_thread *t);
/* Releases every mutex t holds, each to its top waiter. lx_thread_delete()
 * calls it after marking t DEAD. */
void lx_mutex_release_all(struct lx_thread *t);
#endif

/* ---- init.c ---- */

/* The idle thread, at LX_PRIO_LOWEST. It cannot be suspended, deleted, or
 * reprioritized. */
extern struct lx_thread lx_idle_thread;

#endif
