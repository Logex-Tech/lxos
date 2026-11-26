/* Counting semaphore tests on the host port.
 *
 * One static thread (main_thread, priority 10) runs the cases in order and
 * creates helper threads. Time is simulated (see lx_host.h), so every run sees
 * the same interleaving. */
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

static struct lx_sem sem;
static lx_err_t results[NHELP];

/* Takes sem without a timeout, then logs its letter. */
static void taker(void *arg)
{
	unsigned i = (unsigned)(uintptr_t)arg;
	results[i] = lx_sem_take(&sem, LX_WAIT_FOREVER);
	log_c((char)('a' + i));
}

static void case_init(void)
{
	struct lx_sem s;

	CHECK(lx_sem_init(NULL, 0, 1) == LX_ERR_INVAL);
	CHECK(lx_sem_init(&s, 0, 0) == LX_ERR_INVAL);
	CHECK(lx_sem_init(&s, 2, 1) == LX_ERR_INVAL);
	CHECK(lx_sem_init(&s, 1, 1) == LX_OK && lx_sem_count(&s) == 1);
}

static void case_count(void)
{
	CHECK(lx_sem_init(&sem, 2, 3) == LX_OK);
	CHECK(lx_sem_take(&sem, LX_NO_WAIT) == LX_OK);
	CHECK(lx_sem_take(&sem, 5) == LX_OK);
	CHECK(lx_sem_count(&sem) == 0);
	CHECK(lx_sem_take(&sem, LX_NO_WAIT) == LX_ERR_AGAIN);
	for (int i = 0; i < 3; i++)
		CHECK(lx_sem_give(&sem) == LX_OK);
	CHECK(lx_sem_give(&sem) == LX_ERR_AGAIN); /* Full: stays at max. */
	CHECK(lx_sem_count(&sem) == 3);
}

/* Waiters are served by priority, FIFO within a priority. */
static void case_wake_order(void)
{
	static const lx_prio_t prio[NHELP] = {7, 5, 6, 5};

	log_reset();
	lx_sem_init(&sem, 0, 10);
	for (unsigned i = 0; i < NHELP; i++)
		spawn(i, taker, (void *)(uintptr_t)i, prio[i]);
	CHECK(log_len == 0);
	for (unsigned i = 0; i < NHELP; i++) {
		CHECK(lx_sem_give(&sem) == LX_OK);
		CHECK(lx_sem_count(&sem) == 0);
	}
	CHECK(strcmp(log_buf, "bdca") == 0);
	for (unsigned i = 0; i < NHELP; i++)
		CHECK(results[i] == LX_OK);
	CHECK(lx_list_empty(&sem.waiters));
}

/* A give to a lower-priority waiter belongs to that waiter, even though the
 * giver keeps running and tries to take it back before the waiter runs. */
static void case_handoff(void)
{
	log_reset();
	lx_sem_init(&sem, 0, 1);
	spawn(0, taker, (void *)0, MAIN_PRIO + 1);
	lx_thread_sleep(1); /* Let it block. */
	CHECK(helpers[0].state == LX_THREAD_BLOCKED);
	CHECK(lx_sem_give(&sem) == LX_OK);
	CHECK(lx_sem_take(&sem, LX_NO_WAIT) == LX_ERR_AGAIN);
	CHECK(log_len == 0);
	lx_thread_sleep(1);
	CHECK(strcmp(log_buf, "a") == 0 && results[0] == LX_OK);
	CHECK(lx_sem_count(&sem) == 0);
}

static void case_timeout(void)
{
	lx_sem_init(&sem, 0, 1);
	lx_tick_t start = lx_tick_get();
	CHECK(lx_sem_take(&sem, 5) == LX_ERR_TIMEOUT);
	CHECK(lx_tick_get() - start == 5);
	CHECK(lx_list_empty(&sem.waiters));
	/* The timed-out waiter is gone: a give now raises the count. */
	CHECK(lx_sem_give(&sem) == LX_OK && lx_sem_count(&sem) == 1);
}

/* A timed waiter woken by an ISR give before the timeout. */
static void timed_taker(void *arg)
{
	(void)arg;
	results[0] = lx_sem_take(&sem, 100);
	log_c('w');
}

static lx_err_t isr_results[4];

static void isr_give(void)
{
	isr_results[0] = lx_isr_sem_give(&sem);
	CHECK(lx_next_thread != lx_cur_thread); /* Pended, not taken in the ISR. */
	log_c('i');
}

static void isr_take_give(void)
{
	isr_results[0] = lx_isr_sem_take(&sem);  /* Count 0. */
	isr_results[1] = lx_sem_take(&sem, 10);  /* Would block. */
	isr_results[2] = lx_isr_sem_give(&sem);  /* 0 -> 1, nobody waits. */
	isr_results[3] = lx_isr_sem_give(&sem);  /* Full. */
}

static void isr_take(void)
{
	isr_results[0] = lx_isr_sem_take(&sem);
}

static void case_isr(void)
{
	log_reset();
	lx_sem_init(&sem, 0, 1);
	spawn(0, timed_taker, NULL, MAIN_PRIO - 1);
	lx_host_irq(isr_give);
	CHECK(strcmp(log_buf, "iw") == 0);
	CHECK(isr_results[0] == LX_OK && results[0] == LX_OK);
	CHECK(lx_sem_count(&sem) == 0);

	lx_host_irq(isr_take_give);
	CHECK(isr_results[0] == LX_ERR_AGAIN && isr_results[1] == LX_ERR_ISR);
	CHECK(isr_results[2] == LX_OK && isr_results[3] == LX_ERR_AGAIN);
	CHECK(lx_sem_count(&sem) == 1);
	lx_host_irq(isr_take);
	CHECK(isr_results[0] == LX_OK && lx_sem_count(&sem) == 0);
}

static void case_sched_locked(void)
{
	lx_sem_init(&sem, 0, 1);
	lx_sched_lock();
	CHECK(lx_sem_take(&sem, 5) == LX_ERR_STATE);
	lx_sched_unlock();
	CHECK(lx_list_empty(&sem.waiters));
}

/* A waiter whose priority rises while it waits moves ahead; a deleted waiter
 * leaves the queue and gets nothing. */
static void case_prio_and_delete(void)
{
	log_reset();
	lx_sem_init(&sem, 0, 5);
	spawn(0, taker, (void *)0, MAIN_PRIO + 1);
	spawn(1, taker, (void *)1, MAIN_PRIO + 2);
	spawn(2, taker, (void *)2, MAIN_PRIO + 3);
	lx_thread_sleep(1);
	CHECK(lx_thread_set_prio(&helpers[2], MAIN_PRIO + 1) == LX_OK); /* Behind 0 (FIFO). */
	CHECK(lx_thread_set_prio(&helpers[1], MAIN_PRIO - 1) == LX_OK);   /* Ahead of all. */
	CHECK(lx_thread_delete(&helpers[0]) == LX_OK);
	CHECK(lx_sem_give(&sem) == LX_OK); /* To 1, which preempts main. */
	CHECK(strcmp(log_buf, "b") == 0);
	CHECK(lx_sem_give(&sem) == LX_OK); /* To 2. */
	CHECK(lx_sem_give(&sem) == LX_OK); /* Nobody left: count 1. */
	CHECK(lx_sem_count(&sem) == 1);
	lx_thread_sleep(1);
	CHECK(strcmp(log_buf, "bc") == 0);
	CHECK(lx_list_empty(&sem.waiters));
}

/* Two threads pass control back and forth through two semaphores. */
static struct lx_sem ping, pong;

static void ponger(void *arg)
{
	(void)arg;
	for (int i = 0; i < 3; i++) {
		lx_sem_take(&ping, LX_WAIT_FOREVER);
		log_c('o');
		lx_sem_give(&pong);
	}
}

static void case_ping_pong(void)
{
	log_reset();
	lx_sem_init(&ping, 0, 1);
	lx_sem_init(&pong, 0, 1);
	spawn(0, ponger, NULL, MAIN_PRIO + 1);
	for (int i = 0; i < 3; i++) {
		log_c('i');
		lx_sem_give(&ping);
		CHECK(lx_sem_take(&pong, 10) == LX_OK);
	}
	CHECK(strcmp(log_buf, "ioioio") == 0);
}

static void main_thread(void *arg)
{
	(void)arg;
	case_init();
	case_count();
	case_wake_order();
	case_handoff();
	case_timeout();
	case_isr();
	case_sched_locked();
	case_prio_and_delete();
	case_ping_pong();
	printf("test_sem: %d failure(s)\n", failures);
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
