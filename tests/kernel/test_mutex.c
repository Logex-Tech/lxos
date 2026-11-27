/* Mutex tests on the host port.
 *
 * One static thread (main_thread, priority 10) runs the cases in order and
 * creates helper threads. Helpers that must hold a mutex while main goes on
 * park on the wait queue park_q until main wakes them. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lx_host.h"
#include "lxos/internal/kernel.h"

static int failures;

#define CHECK(cond)                                                                   \
	do {                                                                          \
		if (!(cond)) {                                                        \
			printf("%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
			failures++;                                                   \
		}                                                                     \
	} while (0)

#define MAIN_PRIO 10

static char log_buf[64];
static unsigned log_len;

static void log_c(char c)
{
	if (log_len < sizeof log_buf - 1)
		log_buf[log_len++] = c;
	log_buf[log_len] = 0;
}

static void log_reset(void)
{
	log_len = 0;
	log_buf[0] = 0;
}

#define NHELP 4
static struct lx_thread helpers[NHELP];
static unsigned char helper_stacks[NHELP][1024] __attribute__((aligned(LX_PORT_STACK_ALIGN)));

static void spawn(unsigned i, lx_thread_entry_t fn, void *arg, lx_prio_t prio)
{
	CHECK(lx_thread_create(&helpers[i], "helper", fn, arg, helper_stacks[i],
			       sizeof helper_stacks[i], prio) == LX_OK);
}

static struct lx_list park_q = {&park_q, &park_q};

static void park(void)
{
	CHECK(lx_wait_block(&park_q, LX_WAIT_FOREVER, lx_port_irq_lock()) == LX_OK);
}

static void unpark(void)
{
	lx_irq_state_t irq = lx_port_irq_lock();
	CHECK(lx_wait_wake_one(&park_q, LX_OK) != NULL);
	lx_port_irq_unlock(irq);
}

static struct lx_mutex m1, m2;
static lx_err_t isr_result;

static void isr_lock(void)
{
	isr_result = lx_mutex_lock(&m1, LX_NO_WAIT);
}

static void isr_unlock(void)
{
	isr_result = lx_mutex_unlock(&m1);
}

static void case_basic(void)
{
	CHECK(lx_mutex_init(NULL) == LX_ERR_INVAL);
	CHECK(lx_mutex_init(&m1) == LX_OK);
	CHECK(lx_mutex_unlock(&m1) == LX_ERR_STATE); /* Not locked. */

	/* Recursive: three locks need three unlocks. */
	for (int i = 0; i < 3; i++)
		CHECK(lx_mutex_lock(&m1, LX_WAIT_FOREVER) == LX_OK);
	CHECK(m1.owner == lx_thread_self() && m1.nest == 3);
	CHECK(lx_mutex_unlock(&m1) == LX_OK);
	CHECK(lx_mutex_unlock(&m1) == LX_OK);
	CHECK(m1.owner == lx_thread_self());
	CHECK(lx_mutex_unlock(&m1) == LX_OK);
	CHECK(m1.owner == NULL && m1.nest == 0);
	CHECK(lx_mutex_unlock(&m1) == LX_ERR_STATE);

	/* ISRs cannot use mutexes, even on a free one. */
	lx_host_irq(isr_lock);
	CHECK(isr_result == LX_ERR_ISR && m1.owner == NULL);
	CHECK(lx_mutex_lock(&m1, LX_NO_WAIT) == LX_OK);
	lx_host_irq(isr_unlock);
	CHECK(isr_result == LX_ERR_ISR && m1.owner == lx_thread_self());
	CHECK(lx_mutex_unlock(&m1) == LX_OK);
}

/* Takes m1 and holds it until unparked, logging its letter at each step. */
static void holder(void *arg)
{
	char c = *(const char *)arg;

	CHECK(lx_mutex_lock(&m1, LX_WAIT_FOREVER) == LX_OK);
	log_c(c);
	park();
	CHECK(lx_mutex_unlock(&m1) == LX_OK);
	log_c((char)(c - 'a' + 'A'));
}

/* Locks m1, logs its letter, unlocks, and returns. */
static void locker(void *arg)
{
	CHECK(lx_mutex_lock(&m1, LX_WAIT_FOREVER) == LX_OK);
	CHECK(m1.owner == lx_thread_self());
	log_c(*(const char *)arg);
	CHECK(lx_mutex_unlock(&m1) == LX_OK);
}

static void case_nonowner(void)
{
	lx_mutex_init(&m1);
	spawn(0, holder, "a", MAIN_PRIO - 1);
	CHECK(m1.owner == &helpers[0]);
	CHECK(lx_mutex_unlock(&m1) == LX_ERR_STATE);
	CHECK(lx_mutex_lock(&m1, LX_NO_WAIT) == LX_ERR_AGAIN);
	CHECK(helpers[0].prio == MAIN_PRIO - 1);
	lx_tick_t start = lx_tick_get();
	CHECK(lx_mutex_lock(&m1, 4) == LX_ERR_TIMEOUT);
	CHECK(lx_tick_get() - start == 4 && lx_list_empty(&m1.waiters));
	log_reset();
	unpark();
	CHECK(strcmp(log_buf, "A") == 0 && m1.owner == NULL);
}

/* Waiters get the mutex in priority order, FIFO within a priority. */
static void case_handoff_order(void)
{
	static const lx_prio_t prio[NHELP] = {7, 5, 6, 5};
	static const char *const name[NHELP] = {"a", "b", "c", "d"};

	lx_mutex_init(&m1);
	log_reset();
	CHECK(lx_mutex_lock(&m1, LX_WAIT_FOREVER) == LX_OK);
	for (unsigned i = 0; i < NHELP; i++)
		spawn(i, locker, (void *)name[i], prio[i]);
	/* c and d cannot preempt main once a and b have raised it to 5. */
	lx_thread_sleep(1);
	CHECK(log_len == 0);
	CHECK(lx_thread_self()->prio == 5 && lx_thread_self()->base_prio == MAIN_PRIO);
	CHECK(lx_mutex_unlock(&m1) == LX_OK);
	CHECK(strcmp(log_buf, "bdca") == 0);
	CHECK(lx_thread_self()->prio == MAIN_PRIO);
	CHECK(m1.owner == NULL && lx_list_empty(&m1.waiters));
}

/* Classic inversion: low L holds m1, high H waits for it, medium M is ready.
 * With inheritance L runs at H's priority ahead of M and main: "lLhMu".
 * Without it main and M would run first. */
static void inv_low(void *arg)
{
	(void)arg;
	CHECK(lx_mutex_lock(&m1, LX_WAIT_FOREVER) == LX_OK);
	log_c('l');
	park();
	log_c('L');
	CHECK(lx_mutex_unlock(&m1) == LX_OK);
	log_c('u');
}

static void case_inversion(void)
{
	lx_mutex_init(&m1);
	log_reset();
	spawn(0, inv_low, NULL, 20);
	lx_thread_sleep(1); /* L takes m1 and parks. */
	CHECK(m1.owner == &helpers[0]);
	spawn(1, locker, "h", 5);
	CHECK(helpers[0].prio == 5 && helpers[0].base_prio == 20);
	spawn(2, locker, "M", 12);
	unpark();
	CHECK(strcmp(log_buf, "lLh") == 0);
	CHECK(helpers[0].prio == 20);
	lx_thread_sleep(1);
	CHECK(strcmp(log_buf, "lLhMu") == 0);
}

/* A timed-out waiter leaves the owner raised until it releases the mutex. */
static void timed_locker(void *arg)
{
	(void)arg;
	CHECK(lx_mutex_lock(&m1, 3) == LX_ERR_TIMEOUT);
	log_c('t');
}

static void case_timeout_keeps_raise(void)
{
	lx_mutex_init(&m1);
	log_reset();
	CHECK(lx_mutex_lock(&m1, LX_WAIT_FOREVER) == LX_OK);
	spawn(0, timed_locker, NULL, 4);
	CHECK(lx_thread_self()->prio == 4);
	lx_thread_sleep(5);
	CHECK(strcmp(log_buf, "t") == 0 && lx_list_empty(&m1.waiters));
	CHECK(lx_thread_self()->prio == 4);
	CHECK(lx_mutex_unlock(&m1) == LX_OK);
	CHECK(lx_thread_self()->prio == MAIN_PRIO);
}

/* lx_thread_set_prio() on a raised owner keeps the raise until the release. */
static void case_set_prio_while_raised(void)
{
	lx_mutex_init(&m1);
	log_reset();
	CHECK(lx_mutex_lock(&m1, LX_WAIT_FOREVER) == LX_OK);
	spawn(0, locker, "x", 6);
	CHECK(lx_thread_self()->prio == 6);
	CHECK(lx_thread_set_prio(lx_thread_self(), MAIN_PRIO + 1) == LX_OK);
	CHECK(lx_thread_self()->prio == 6);
	CHECK(lx_mutex_unlock(&m1) == LX_OK);
	CHECK(strcmp(log_buf, "x") == 0);
	CHECK(lx_thread_self()->prio == MAIN_PRIO + 1);
	CHECK(lx_thread_set_prio(lx_thread_self(), MAIN_PRIO) == LX_OK);
}

/* A contended lock that will not block, with LX_NO_WAIT or with the
 * scheduler locked, fails and raises no one. */
static void case_sched_locked(void)
{
	lx_mutex_init(&m1);
	spawn(0, holder, "a", MAIN_PRIO + 5);
	lx_thread_sleep(1);
	CHECK(m1.owner == &helpers[0]);
	CHECK(lx_mutex_lock(&m1, LX_NO_WAIT) == LX_ERR_AGAIN);
	CHECK(helpers[0].prio == MAIN_PRIO + 5);
	lx_sched_lock();
	CHECK(lx_mutex_lock(&m1, 10) == LX_ERR_STATE);
	lx_sched_unlock();
	CHECK(helpers[0].prio == MAIN_PRIO + 5);
	unpark();
	lx_thread_sleep(1);
	CHECK(m1.owner == NULL);
}

static void log_and_return_m(void *arg)
{
	log_c(*(const char *)arg);
}

static void lock_and_return(void *arg)
{
	(void)arg;
	CHECK(lx_mutex_lock(&m1, LX_WAIT_FOREVER) == LX_OK);
}

/* Deleting an owner releases its mutexes to their top waiters. */
static void case_dead_owner(void)
{
	lx_mutex_init(&m1);
	log_reset();
	spawn(0, holder, "a", 20);
	lx_thread_sleep(1);
	spawn(1, locker, "w", 8);
	CHECK(helpers[0].prio == 8);
	CHECK(lx_thread_delete(&helpers[0]) == LX_OK);
	/* w outranks main, so it gets m1 at once, runs, and unlocks. */
	CHECK(strcmp(log_buf, "aw") == 0);
	CHECK(m1.owner == NULL && helpers[1].state == LX_THREAD_DEAD);

	/* An owner that returned while holding the mutex, with no waiters. */
	spawn(2, lock_and_return, NULL, MAIN_PRIO - 1);
	CHECK(helpers[2].state == LX_THREAD_DEAD && m1.owner == NULL);
	CHECK(lx_mutex_lock(&m1, LX_NO_WAIT) == LX_OK);
	CHECK(m1.owner == lx_thread_self() && m1.nest == 1);
	CHECK(lx_mutex_unlock(&m1) == LX_OK);
}

/* A deleted owner's TCB is reused for a new thread before anyone locks the
 * mutex again: the new thread must not own it. */
static void case_reused_tcb(void)
{
	lx_mutex_init(&m1);
	log_reset();
	spawn(0, holder, "a", 20);
	lx_thread_sleep(1);
	CHECK(m1.owner == &helpers[0]);
	CHECK(lx_thread_delete(&helpers[0]) == LX_OK);
	spawn(0, holder, "b", 20); /* Same TCB; takes m1 itself and parks. */
	lx_thread_sleep(1);
	CHECK(strcmp(log_buf, "ab") == 0);
	CHECK(m1.owner == &helpers[0] && m1.nest == 1 && helpers[0].held == &m1);
	CHECK(lx_thread_delete(&helpers[0]) == LX_OK);
	spawn(0, log_and_return_m, "c", MAIN_PRIO - 1); /* Same TCB, no mutex. */
	CHECK(strcmp(log_buf, "abc") == 0);
	CHECK(m1.owner == NULL);
	CHECK(lx_mutex_lock(&m1, LX_NO_WAIT) == LX_OK);
	CHECK(m1.owner == lx_thread_self() && m1.nest == 1);
	CHECK(lx_mutex_unlock(&m1) == LX_OK);
}

/* L holds m1 and parks; M holds m2 and waits for m1; H waits for m2. H
 * raises M; with LXOS_KERNEL_MUTEX_PI_CHAIN it raises L too. */
static void chain_mid(void *arg)
{
	(void)arg;
	CHECK(lx_mutex_lock(&m2, LX_WAIT_FOREVER) == LX_OK);
	CHECK(lx_mutex_lock(&m1, LX_WAIT_FOREVER) == LX_OK);
	log_c('m');
	CHECK(lx_mutex_unlock(&m1) == LX_OK);
	CHECK(lx_mutex_unlock(&m2) == LX_OK);
}

static void high_m2(void *arg)
{
	(void)arg;
	CHECK(lx_mutex_lock(&m2, LX_WAIT_FOREVER) == LX_OK);
	log_c('h');
	CHECK(lx_mutex_unlock(&m2) == LX_OK);
}

static void case_one_level(void)
{
	lx_mutex_init(&m1);
	lx_mutex_init(&m2);
	log_reset();
	spawn(0, holder, "l", 20);
	lx_thread_sleep(1);
	spawn(1, chain_mid, NULL, 15);
	lx_thread_sleep(1);
	CHECK(m2.owner == &helpers[1] && helpers[0].prio == 15);
	spawn(2, high_m2, NULL, 5);
	CHECK(helpers[1].prio == 5);
	CHECK(helpers[0].prio == (LXOS_KERNEL_MUTEX_PI_CHAIN ? 5 : 15));
	unpark();
#if LXOS_KERNEL_MUTEX_PI_CHAIN
	/* L runs at H's priority up to its release; M keeps 5 while it holds m2. */
	CHECK(strcmp(log_buf, "lmh") == 0);
#else
	CHECK(strcmp(log_buf, "l") == 0); /* L at 15 waits below main. */
#endif
	lx_thread_sleep(1);
	CHECK(strcmp(log_buf, "lmhL") == 0);
	CHECK(helpers[0].state == LX_THREAD_DEAD && helpers[1].state == LX_THREAD_DEAD &&
	      helpers[2].state == LX_THREAD_DEAD);
	CHECK(m1.owner == NULL && m2.owner == NULL);
}

/* Releasing one of two held mutexes keeps the raise from the other one. */
static void case_two_mutexes(void)
{
	lx_mutex_init(&m1);
	lx_mutex_init(&m2);
	log_reset();
	CHECK(lx_mutex_lock(&m1, LX_WAIT_FOREVER) == LX_OK);
	CHECK(lx_mutex_lock(&m2, LX_WAIT_FOREVER) == LX_OK);
	spawn(0, locker, "a", 6);  /* Waits for m1. */
	spawn(1, high_m2, NULL, 4); /* Waits for m2. */
	CHECK(lx_thread_self()->prio == 4);
	CHECK(lx_mutex_unlock(&m2) == LX_OK);
	CHECK(strcmp(log_buf, "h") == 0);
	CHECK(lx_thread_self()->prio == 6); /* a still waits for m1. */
	CHECK(lx_thread_set_prio(lx_thread_self(), MAIN_PRIO + 1) == LX_OK);
	CHECK(lx_thread_self()->prio == 6);
	CHECK(lx_mutex_unlock(&m1) == LX_OK);
	CHECK(strcmp(log_buf, "ha") == 0);
	CHECK(lx_thread_self()->prio == MAIN_PRIO + 1);
	CHECK(lx_thread_set_prio(lx_thread_self(), MAIN_PRIO) == LX_OK);
	CHECK(lx_thread_self()->held == NULL);
}

/* The same chain as case_one_level, but H starts below everyone and is
 * raised with lx_thread_set_prio() while it waits for m2. */
static void case_raise_waiter(void)
{
	lx_mutex_init(&m1);
	lx_mutex_init(&m2);
	log_reset();
	spawn(0, holder, "l", 20);
	lx_thread_sleep(1);
	spawn(1, chain_mid, NULL, 15);
	lx_thread_sleep(1);
	spawn(2, high_m2, NULL, 25);
	lx_thread_sleep(1); /* H blocks on m2 without raising anyone. */
	CHECK(helpers[2].state == LX_THREAD_BLOCKED);
	CHECK(helpers[1].prio == 15 && helpers[0].prio == 15);
	CHECK(lx_thread_set_prio(&helpers[2], 5) == LX_OK);
	CHECK(helpers[2].prio == 5 && helpers[1].prio == 5);
	CHECK(helpers[0].prio == (LXOS_KERNEL_MUTEX_PI_CHAIN ? 5 : 15));
	unpark();
#if LXOS_KERNEL_MUTEX_PI_CHAIN
	CHECK(strcmp(log_buf, "lmh") == 0);
#else
	CHECK(strcmp(log_buf, "l") == 0);
#endif
	lx_thread_sleep(1);
	CHECK(strcmp(log_buf, "lmhL") == 0);
	CHECK(helpers[0].state == LX_THREAD_DEAD && helpers[1].state == LX_THREAD_DEAD &&
	      helpers[2].state == LX_THREAD_DEAD);
	CHECK(m1.owner == NULL && m2.owner == NULL);
}

/* Unlocking in acquisition order takes a mutex from the middle of the held
 * list; the one still held keeps its raise and can still be released. */
static void case_unlock_out_of_order(void)
{
	lx_mutex_init(&m1);
	lx_mutex_init(&m2);
	log_reset();
	CHECK(lx_mutex_lock(&m1, LX_WAIT_FOREVER) == LX_OK);
	CHECK(lx_mutex_lock(&m2, LX_WAIT_FOREVER) == LX_OK);
	spawn(0, high_m2, NULL, 4); /* Waits for m2. */
	CHECK(lx_mutex_unlock(&m1) == LX_OK);
	CHECK(m1.owner == NULL && m2.owner == lx_thread_self());
	CHECK(lx_thread_self()->prio == 4);
	CHECK(lx_mutex_unlock(&m2) == LX_OK);
	CHECK(strcmp(log_buf, "h") == 0);
	CHECK(lx_thread_self()->prio == MAIN_PRIO);
	CHECK(lx_thread_self()->held == NULL);
}

/* A deadlock cycle must not hang the chain walk: A holds m1 and wants m2,
 * B holds m2 and wants m1, then H wants m1 and raises A, which the chain
 * passes on to B and stops at A. */
static void cycle_a(void *arg)
{
	(void)arg;
	lx_mutex_lock(&m1, LX_WAIT_FOREVER);
	park();
	lx_mutex_lock(&m2, LX_WAIT_FOREVER);
}

static void cycle_b(void *arg)
{
	(void)arg;
	lx_mutex_lock(&m2, LX_WAIT_FOREVER);
	lx_mutex_lock(&m1, LX_WAIT_FOREVER);
}

static void case_cycle(void)
{
	lx_mutex_init(&m1);
	lx_mutex_init(&m2);
	spawn(0, cycle_a, NULL, 14);
	lx_thread_sleep(1);
	spawn(1, cycle_b, NULL, 12);
	lx_thread_sleep(1);
	unpark();
	lx_thread_sleep(1);
	CHECK(helpers[0].state == LX_THREAD_BLOCKED && helpers[1].state == LX_THREAD_BLOCKED);
	CHECK(helpers[0].prio == 12 && helpers[1].prio == 12);
	spawn(2, locker, "x", 5);
	CHECK(helpers[2].state == LX_THREAD_BLOCKED && helpers[0].prio == 5);
	CHECK(helpers[1].prio == (LXOS_KERNEL_MUTEX_PI_CHAIN ? 5 : 12));
	/* Deleting H, then A, lets B take m1 and return, releasing both. */
	CHECK(lx_thread_delete(&helpers[2]) == LX_OK);
	CHECK(lx_thread_delete(&helpers[0]) == LX_OK);
	lx_thread_sleep(1);
	CHECK(helpers[1].state == LX_THREAD_DEAD);
	CHECK(m1.owner == NULL && m2.owner == NULL);
}

static void main_thread(void *arg)
{
	(void)arg;
	case_basic();
	case_nonowner();
	case_handoff_order();
	case_inversion();
	case_timeout_keeps_raise();
	case_set_prio_while_raised();
	case_sched_locked();
	case_dead_owner();
	case_reused_tcb();
	case_two_mutexes();
	case_unlock_out_of_order();
	case_one_level();
	case_raise_waiter();
	case_cycle();
	printf("test_mutex: %d failure(s)\n", failures);
	exit(failures != 0);
}

static struct lx_thread main_tcb;
static unsigned char main_stack[1024] __attribute__((aligned(LX_PORT_STACK_ALIGN)));

const struct lx_thread_desc lx_static_threads[] = {
	{"main", main_thread, NULL, main_stack, sizeof main_stack, &main_tcb, MAIN_PRIO},
};
const unsigned lx_static_thread_count = 1;

int main(void)
{
	lx_kernel_start();
}
