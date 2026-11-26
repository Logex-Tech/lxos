/* Software timer tests on the host port.
 *
 * One static thread (main_thread, priority 10) runs the cases in order. Time
 * is simulated: lx_thread_sleep(n) lets exactly n ticks pass, and callbacks
 * run inside the tick interrupt. Callbacks record the tick they ran at,
 * relative to t0, and a letter in a log. */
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
static lx_tick_t t0;
static lx_tick_t fired_at[16];
static unsigned nfired;

static void log_reset(void)
{
	log_len = 0;
	log_buf[0] = 0;
	nfired = 0;
	t0 = lx_tick_get();
}

/* Logs the letter in arg and the tick it ran at. */
static void record(struct lx_timer *t, void *arg)
{
	(void)t;
	CHECK(lx_port_in_isr());
	if (log_len < sizeof log_buf - 1)
		log_buf[log_len++] = *(const char *)arg;
	log_buf[log_len] = 0;
	if (nfired < sizeof fired_at / sizeof fired_at[0])
		fired_at[nfired++] = lx_tick_get() - t0;
}

static struct lx_timer ta, tb, tc;

static void case_init(void)
{
	CHECK(lx_timer_init(&ta, NULL, NULL) == LX_ERR_INVAL);
	CHECK(lx_timer_init(NULL, record, "a") == LX_ERR_INVAL);
	CHECK(lx_timer_init(&ta, record, "a") == LX_OK);
	CHECK(!lx_timer_running(&ta));
	CHECK(lx_timer_stop(&ta) == LX_ERR_STATE);
	CHECK(lx_timer_start(NULL, 1, 0) == LX_ERR_INVAL);
}

static void case_one_shot(void)
{
	log_reset();
	CHECK(lx_timer_start(&ta, 5, 0) == LX_OK);
	CHECK(lx_timer_running(&ta));
	lx_thread_sleep(4);
	CHECK(nfired == 0);
	lx_thread_sleep(6);
	CHECK(nfired == 1 && fired_at[0] == 5);
	CHECK(!lx_timer_running(&ta));
	CHECK(lx_timer_stop(&ta) == LX_ERR_STATE);
}

static void case_periodic(void)
{
	log_reset();
	CHECK(lx_timer_start(&ta, 3, 4) == LX_OK);
	lx_thread_sleep(15); /* The tick that wakes main also fires the timer. */
	CHECK(nfired == 4);
	CHECK(fired_at[0] == 3 && fired_at[1] == 7 && fired_at[2] == 11 && fired_at[3] == 15);
	CHECK(lx_timer_running(&ta));
	CHECK(lx_timer_stop(&ta) == LX_OK);
	CHECK(!lx_timer_running(&ta));
	lx_thread_sleep(10);
	CHECK(nfired == 4);
	CHECK(lx_timer_stop(&ta) == LX_ERR_STATE);
}

/* Timers due on one tick run in start order; an earlier expiry runs first
 * even when started later. */
static void case_order(void)
{
	log_reset();
	lx_timer_init(&ta, record, "a");
	lx_timer_init(&tb, record, "b");
	lx_timer_init(&tc, record, "c");
	lx_timer_start(&ta, 5, 0);
	lx_timer_start(&tb, 5, 0);
	lx_timer_start(&tc, 2, 0);
	lx_thread_sleep(6);
	CHECK(strcmp(log_buf, "cab") == 0);
	CHECK(fired_at[0] == 2 && fired_at[1] == 5 && fired_at[2] == 5);
}

/* Starting a running timer restarts it from now with the new delay. */
static void case_restart(void)
{
	log_reset();
	lx_timer_start(&ta, 5, 0);
	lx_thread_sleep(3);
	CHECK(lx_timer_start(&ta, 5, 0) == LX_OK);
	lx_thread_sleep(10);
	CHECK(nfired == 1 && fired_at[0] == 8);

	/* A delay of 0 fires on the next tick. */
	log_reset();
	lx_timer_start(&ta, 0, 0);
	lx_thread_sleep(3);
	CHECK(nfired == 1 && fired_at[0] == 1);
}

static void case_wrap(void)
{
	lx_tick_count = UINT32_MAX - 2; /* No timer or sleeper is pending. */
	log_reset();
	lx_timer_start(&ta, 5, 3);
	lx_thread_sleep(12);
	CHECK(nfired == 3);
	CHECK(fired_at[0] == 5 && fired_at[1] == 8 && fired_at[2] == 11);
	lx_timer_stop(&ta);
}

/* A callback that stops the other timer due on the same tick, and one that
 * restarts itself with delay 0, which must not run it twice in one tick. */
static void stop_b(struct lx_timer *t, void *arg)
{
	record(t, arg);
	CHECK(lx_isr_timer_stop(&tb) == LX_OK);
}

static unsigned self_runs;

static void restart_self(struct lx_timer *t, void *arg)
{
	record(t, arg);
	if (++self_runs < 3)
		CHECK(lx_isr_timer_start(t, 0, 0) == LX_OK);
}

static void case_callback_changes_timers(void)
{
	log_reset();
	lx_timer_init(&ta, stop_b, "a");
	lx_timer_init(&tb, record, "b");
	lx_timer_start(&ta, 2, 0);
	lx_timer_start(&tb, 2, 0);
	lx_thread_sleep(4);
	CHECK(strcmp(log_buf, "a") == 0);
	CHECK(!lx_timer_running(&tb));

	log_reset();
	self_runs = 0;
	lx_timer_init(&ta, restart_self, "s");
	lx_timer_start(&ta, 2, 0);
	lx_thread_sleep(6);
	CHECK(nfired == 3 && fired_at[0] == 2 && fired_at[1] == 3 && fired_at[2] == 4);
	CHECK(!lx_timer_running(&ta));

	/* A periodic timer whose callback stops it fires once. */
	log_reset();
	lx_timer_init(&tb, stop_b, "p");
	lx_timer_start(&tb, 1, 1);
	lx_thread_sleep(4);
	CHECK(strcmp(log_buf, "p") == 0 && !lx_timer_running(&tb));
}

/* A callback wakes a higher-priority thread with lx_isr_thread_resume(); it
 * runs as soon as the tick interrupt returns, before main. */
static struct lx_thread helper;
static unsigned char helper_stack[1024] __attribute__((aligned(LX_PORT_STACK_ALIGN)));
static lx_tick_t helper_ran_at;

static void helper_entry(void *arg)
{
	(void)arg;
	helper_ran_at = lx_tick_get() - t0;
	log_buf[log_len++] = 'h';
	log_buf[log_len] = 0;
}

static void resume_helper(struct lx_timer *t, void *arg)
{
	record(t, arg);
	CHECK(lx_isr_thread_resume(&helper) == LX_OK);
	CHECK(log_len == 1); /* Pended, not run inside the tick. */
}

static void case_callback_wakes_thread(void)
{
	log_reset();
	lx_sched_lock();
	CHECK(lx_thread_create(&helper, "helper", helper_entry, NULL, helper_stack,
			       sizeof helper_stack, MAIN_PRIO - 1) == LX_OK);
	CHECK(lx_thread_suspend(&helper) == LX_OK);
	lx_sched_unlock();
	lx_timer_init(&ta, resume_helper, "r");
	lx_timer_start(&ta, 3, 0);
	lx_thread_sleep(10);
	CHECK(strcmp(log_buf, "rh") == 0);
	CHECK(helper_ran_at == 3);
}

/* lx_isr_timer_start/stop from an interrupt. */
static void isr_start(void)
{
	CHECK(lx_isr_timer_start(&ta, 2, 0) == LX_OK);
	CHECK(lx_isr_timer_start(&tb, 4, 0) == LX_OK);
}

static void isr_stop(void)
{
	CHECK(lx_isr_timer_stop(&tb) == LX_OK);
}

static void case_isr_api(void)
{
	log_reset();
	lx_timer_init(&ta, record, "a");
	lx_timer_init(&tb, record, "b");
	lx_host_irq(isr_start);
	lx_thread_sleep(3);
	lx_host_irq(isr_stop);
	lx_thread_sleep(5);
	CHECK(strcmp(log_buf, "a") == 0 && fired_at[0] == 2);
}

static void main_thread(void *arg)
{
	(void)arg;
	case_init();
	case_one_shot();
	case_periodic();
	case_order();
	case_restart();
	case_wrap();
	case_callback_changes_timers();
	case_callback_wakes_thread();
	case_isr_api();
	printf("test_timer: %d failure(s)\n", failures);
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
