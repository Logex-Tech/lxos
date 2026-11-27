/* Threads, the scheduler lock, and the static thread table. */
#ifndef LXOS_THREAD_H
#define LXOS_THREAD_H

#include "lxos/types.h"

typedef void (*lx_thread_entry_t)(void *arg);

struct lx_mutex;

/* Thread control block. The caller provides the memory; fields other than
 * name are private to the kernel and may change. */
struct lx_thread {
	void *sp;             /* Saved stack pointer. Must stay first: ports read it at offset 0. */
	struct lx_list node;  /* Ready queue or wait queue link. */
	struct lx_list tnode; /* Timeout list link. */
	lx_tick_t wake_tick;  /* Tick at which a timed wait ends. */
	void *wait_obj;       /* Object the thread blocks on, or NULL. */
	uintptr_t wait_data;  /* Per-object wait argument, e.g. an event mask. */
	lx_err_t wait_result; /* Result handed over by the thread that woke it. */
	lx_prio_t prio;       /* Current priority, raised by mutex inheritance. */
	lx_prio_t base_prio;  /* Priority set by the user. */
	uint8_t state;        /* LX_THREAD_* state, see kernel/src. */
#if LXOS_COMPONENT_MUTEX
	struct lx_mutex *held; /* Mutexes the thread holds, linked by held_next. */
#endif
#if LXOS_KERNEL_TIMESLICE_MS > 0
	lx_tick_t slice_left; /* Ticks left in the current time slice. */
#endif
	const char *name;
};

/* Initializes t and makes it ready. stack and stack_size describe the whole
 * stack; the port aligns the top. A ready thread with a higher priority than
 * the caller runs at once. */
lx_err_t lx_thread_create(struct lx_thread *t, const char *name, lx_thread_entry_t entry,
			  void *arg, void *stack, size_t stack_size, lx_prio_t prio);

/* Removes t from the scheduler. A thread that returns from its entry function
 * or calls lx_thread_exit() is deleted the same way. Each mutex it holds is
 * released to its highest-priority waiter. */
lx_err_t lx_thread_delete(struct lx_thread *t);
__attribute__((noreturn)) void lx_thread_exit(void);

/* Suspend stops t until lx_thread_resume(). A thread may suspend itself. */
lx_err_t lx_thread_suspend(struct lx_thread *t);
lx_err_t lx_thread_resume(struct lx_thread *t);
lx_err_t lx_isr_thread_resume(struct lx_thread *t);

/* Gives the CPU to the next ready thread of the same priority. */
void lx_thread_yield(void);

/* Blocks the caller for at least ticks ticks. */
void lx_thread_sleep(lx_tick_t ticks);

struct lx_thread *lx_thread_self(void);

/* Changes the base priority. The thread still runs at least at the priority
 * of the top waiter of each mutex it holds. Raising a thread that waits for
 * a mutex raises the mutex's owner too. */
lx_err_t lx_thread_set_prio(struct lx_thread *t, lx_prio_t prio);

/* While the scheduler is locked the calling thread keeps the CPU; interrupts
 * still run. Calls nest. */
void lx_sched_lock(void);
void lx_sched_unlock(void);

/* One entry of the static thread table that the generator writes to
 * lxos_gen.c from the app layer's threads: list. */
struct lx_thread_desc {
	const char *name;
	lx_thread_entry_t entry;
	void *arg;
	void *stack;
	size_t stack_size;
	struct lx_thread *thread;
	lx_prio_t prio;
};

extern const struct lx_thread_desc lx_static_threads[];
extern const unsigned lx_static_thread_count;

#endif
