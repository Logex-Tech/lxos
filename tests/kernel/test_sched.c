/* Scheduler, tick, and wait queue tests on the host port.
 *
 * One static thread (main_thread, priority 10) runs the cases in order and
 * creates helper threads. Time is simulated: ticks come only from the idle
 * thread or lx_host_tick(), so every run sees the same interleaving. */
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

/* Events the threads record, compared as a string. */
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

/* Logs its letter and exits by returning. */
static void log_and_return(void *arg)
{
	log_c(*(const char *)arg);
}

static void case_preempt(void)
{
	log_reset();
	spawn(0, log_and_return, "h", MAIN_PRIO - 1); /* Higher: runs at once. */
	log_c('m');
	spawn(1, log_and_return, "l", MAIN_PRIO + 1); /* Lower: runs when main sleeps. */
	log_c('m');
	lx_thread_sleep(1);
	CHECK(strcmp(log_buf, "hmml") == 0);
	CHECK(helpers[0].state == LX_THREAD_DEAD && helpers[1].state == LX_THREAD_DEAD);
}

/* Sleeps the ticks in arg, then logs the tick it woke at, relative to t0. */
static lx_tick_t t0;
static lx_tick_t woke[NHELP];

static void sleeper(void *arg)
{
	unsigned i = (unsigned)(uintptr_t)arg;
	lx_thread_sleep(i == 0 ? 7 : i == 1 ? 3 : 5);
	woke[i] = lx_tick_get() - t0;
	log_c((char)('0' + i));
}

static void case_sleep_order(lx_tick_t start)
{
	log_reset();
	lx_tick_count = start;
	t0 = start;
	for (unsigned i = 0; i < 3; i++)
		spawn(i, sleeper, (void *)(uintptr_t)i, MAIN_PRIO - 1);
	lx_thread_sleep(20);
	CHECK(strcmp(log_buf, "120") == 0);
	CHECK(woke[0] == 7 && woke[1] == 3 && woke[2] == 5);
	CHECK(lx_tick_get() - t0 == 20);
}

/* Blocks on wq and logs its letter with the result it got. */
static struct lx_list wq = {&wq, &wq};
static lx_err_t results[NHELP];

static void waiter(void *arg)
{
	unsigned i = (unsigned)(uintptr_t)arg;
	results[i] = lx_wait_block(&wq, LX_WAIT_FOREVER, lx_port_irq_lock());
	log_c((char)('a' + i));
}

static void case_wait_order(void)
{
	static const lx_prio_t prio[NHELP] = {7, 5, 6, 5};

	log_reset();
	for (unsigned i = 0; i < NHELP; i++)
		spawn(i, waiter, (void *)(uintptr_t)i, prio[i]);
	CHECK(log_len == 0 && !lx_list_empty(&wq));
	/* Woken by priority, FIFO within priority 5: b, d, c, a. Each runs at
	 * once since it outranks main. */
	for (int r = 1; r <= NHELP; r++) {
		lx_irq_state_t irq = lx_port_irq_lock();
		CHECK(lx_wait_wake_one(&wq, r) != NULL);
		lx_port_irq_unlock(irq);
	}
	CHECK(strcmp(log_buf, "bdca") == 0);
	CHECK(results[1] == 1 && results[3] == 2 && results[2] == 3 && results[0] == 4);
	CHECK(lx_list_empty(&wq));

	lx_irq_state_t irq = lx_port_irq_lock();
	CHECK(lx_wait_wake_one(&wq, LX_OK) == NULL);
	lx_port_irq_unlock(irq);
}

static void case_wait_timeout(void)
{
	lx_tick_t start = lx_tick_get();
	lx_err_t err = lx_wait_block(&wq, 5, lx_port_irq_lock());

	CHECK(err == LX_ERR_TIMEOUT);
	CHECK(lx_tick_get() - start == 5);
	CHECK(lx_list_empty(&wq));
	CHECK(lx_wait_block(&wq, LX_NO_WAIT, lx_port_irq_lock()) == LX_ERR_AGAIN);
}

/* A waiter on a timeout that an ISR wakes first: the timeout must not fire later. */
static void isr_wake(void)
{
	lx_irq_state_t irq = lx_port_irq_lock();
	lx_wait_wake_one(&wq, 42);
	lx_port_irq_unlock(irq);
	CHECK(lx_next_thread != lx_cur_thread); /* Pended, not taken inside the ISR. */
	log_c('i');
}

static void timed_waiter(void *arg)
{
	(void)arg;
	results[0] = lx_wait_block(&wq, 100, lx_port_irq_lock());
	log_c('w');
	lx_thread_sleep(200); /* A stale timeout entry would wake this early. */
	log_c('s');
}

static void case_isr_wake(void)
{
	log_reset();
	spawn(0, timed_waiter, NULL, MAIN_PRIO - 1);
	lx_host_irq(isr_wake);
	CHECK(strcmp(log_buf, "iw") == 0 && results[0] == 42);
	lx_tick_t start = lx_tick_get();
	lx_thread_sleep(150);
	CHECK(strcmp(log_buf, "iw") == 0);
	lx_thread_sleep(60);
	CHECK(strcmp(log_buf, "iws") == 0);
	CHECK(lx_tick_get() - start == 210);
}

/* Two threads of one priority: each logs until the log holds limit entries,
 * yielding or taking one tick after each entry, then returns. */
static unsigned limit;

static void yielder(void *arg)
{
	while (log_len < limit) {
		log_c(*(const char *)arg);
		lx_thread_yield();
	}
}

static void case_yield(void)
{
	log_reset();
	limit = 6;
	lx_sched_lock();
	spawn(0, yielder, "x", MAIN_PRIO - 1);
	spawn(1, yielder, "y", MAIN_PRIO - 1);
	CHECK(log_len == 0); /* The scheduler lock keeps main running. */
	lx_sched_unlock();
	CHECK(strcmp(log_buf, "xyxyxy") == 0);
}

#if LXOS_KERNEL_TIMESLICE_MS > 0
static void ticker(void *arg)
{
	while (log_len < limit) {
		log_c(*(const char *)arg);
		lx_host_tick();
	}
}
#endif

static void case_timeslice(void)
{
#if LXOS_KERNEL_TIMESLICE_MS > 0
	log_reset();
	limit = 2 * LX_SLICE_TICKS;
	lx_sched_lock();
	spawn(0, ticker, "p", MAIN_PRIO - 1);
	spawn(1, ticker, "q", MAIN_PRIO - 1);
	lx_sched_unlock();
	CHECK(log_len == limit);
	for (unsigned i = 0; i < limit; i++)
		CHECK(log_buf[i] == (i < LX_SLICE_TICKS ? 'p' : 'q'));
#endif
}

static void case_suspend_resume(void)
{
	log_reset();
	spawn(0, log_and_return, "r", MAIN_PRIO - 1);
	CHECK(lx_thread_suspend(&helpers[0]) == LX_ERR_STATE); /* Already ran and exited. */
	CHECK(strcmp(log_buf, "r") == 0);
	log_reset();

	spawn(1, waiter, (void *)1, MAIN_PRIO + 1);
	CHECK(lx_thread_suspend(&helpers[1]) == LX_OK); /* Ready, not yet run. */
	lx_thread_sleep(3);
	CHECK(log_len == 0 && helpers[1].state == LX_THREAD_SUSPENDED);
	CHECK(lx_thread_resume(&helpers[1]) == LX_OK);
	CHECK(lx_thread_resume(&helpers[1]) == LX_ERR_STATE);
	lx_thread_sleep(1); /* It runs and blocks on wq. */
	CHECK(helpers[1].state == LX_THREAD_BLOCKED);
	CHECK(lx_thread_delete(&helpers[1]) == LX_OK);
	CHECK(lx_list_empty(&wq));
	CHECK(lx_thread_delete(&helpers[1]) == LX_ERR_STATE);
	CHECK(lx_thread_suspend(&lx_idle_thread) == LX_ERR_INVAL);
}

static void case_set_prio(void)
{
	log_reset();
	spawn(0, log_and_return, "s", MAIN_PRIO + 2);
	CHECK(lx_thread_set_prio(lx_thread_self(), MAIN_PRIO + 3) == LX_OK);
	CHECK(strcmp(log_buf, "s") == 0); /* Lower than the helper now: it ran. */
	CHECK(lx_thread_set_prio(lx_thread_self(), MAIN_PRIO) == LX_OK);
	CHECK(lx_thread_self()->prio == MAIN_PRIO);
	CHECK(lx_thread_set_prio(lx_thread_self(), LX_PRIO_LOWEST + 1) == LX_ERR_INVAL);
}

static void main_thread(void *arg)
{
	(void)arg;
	case_preempt();
	case_sleep_order(1000);
	case_sleep_order(UINT32_MAX - 4); /* Wakes across the tick wrap. */
	case_wait_order();
	case_wait_timeout();
	case_isr_wake();
	case_yield();
	case_timeslice();
	case_suspend_resume();
	case_set_prio();
	printf("test_sched: %d failure(s)\n", failures);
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
