/* Event flag tests on the host port.
 *
 * One static thread (main_thread, priority 10) runs the cases in order and
 * creates waiter threads. Time is simulated, see lx_host.h. */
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
#define UNTOUCHED 0xdeadbeefu

/* Waiter letters, logged in the order the waiters return from lx_event_wait. */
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

static struct lx_event ev;

#define NHELP 3
static struct lx_thread helpers[NHELP];
static unsigned char helper_stacks[NHELP][1024] __attribute__((aligned(LX_PORT_STACK_ALIGN)));

/* One waiter: what it waits for, and what lx_event_wait gave it. */
static struct waiter {
	uint32_t mask;
	unsigned opts;
	lx_tick_t timeout;
	lx_err_t err;
	uint32_t flags;
} w[NHELP];

static void waiter(void *arg)
{
	unsigned i = (unsigned)(uintptr_t)arg;

	w[i].flags = UNTOUCHED;
	w[i].err = lx_event_wait(&ev, w[i].mask, w[i].opts, &w[i].flags, w[i].timeout);
	log_c((char)('a' + i));
}

static void spawn(unsigned i, uint32_t mask, unsigned opts, lx_tick_t timeout, lx_prio_t prio)
{
	w[i] = (struct waiter){mask, opts, timeout, 1, 0};
	CHECK(lx_thread_create(&helpers[i], "waiter", waiter, (void *)(uintptr_t)i,
			       helper_stacks[i], sizeof helper_stacks[i], prio) == LX_OK);
}

static void case_args(void)
{
	uint32_t f;

	CHECK(lx_event_init(NULL, 0) == LX_ERR_INVAL);
	CHECK(lx_event_init(&ev, 0) == LX_OK);
	CHECK(lx_event_wait(NULL, 1, LX_EVENT_ANY, &f, LX_NO_WAIT) == LX_ERR_INVAL);
	CHECK(lx_event_wait(&ev, 0, LX_EVENT_ANY, &f, LX_NO_WAIT) == LX_ERR_INVAL);
	CHECK(lx_event_wait(&ev, 1, 4, &f, LX_NO_WAIT) == LX_ERR_INVAL);
	CHECK(lx_event_set(NULL, 1) == LX_ERR_INVAL);
	CHECK(lx_event_clear(NULL, 1) == LX_ERR_INVAL);
	CHECK(lx_isr_event_set(NULL, 1) == LX_ERR_INVAL);
	CHECK(lx_isr_event_clear(NULL, 1) == LX_ERR_INVAL);
}

/* Conditions that already hold return at once; the rest fail with LX_NO_WAIT. */
static void case_no_wait(void)
{
	uint32_t f;

	CHECK(lx_event_init(&ev, 0xf5) == LX_OK);
	CHECK(lx_event_get(&ev) == 0xf5);

	f = UNTOUCHED;
	CHECK(lx_event_wait(&ev, 0x3, LX_EVENT_ANY, &f, LX_NO_WAIT) == LX_OK);
	CHECK(f == 0xf5 && lx_event_get(&ev) == 0xf5);

	f = UNTOUCHED;
	CHECK(lx_event_wait(&ev, 0x3, LX_EVENT_ALL, &f, LX_NO_WAIT) == LX_ERR_AGAIN);
	CHECK(f == UNTOUCHED);
	CHECK(lx_event_wait(&ev, 0x0a, LX_EVENT_ANY, &f, LX_NO_WAIT) == LX_ERR_AGAIN);
	CHECK(lx_event_wait(&ev, 0x5, LX_EVENT_ALL, NULL, LX_NO_WAIT) == LX_OK);

	/* CLEAR clears exactly the mask, after reporting the flags. */
	CHECK(lx_event_wait(&ev, 0x14, LX_EVENT_ALL | LX_EVENT_CLEAR, &f, LX_NO_WAIT) == LX_OK);
	CHECK(f == 0xf5 && lx_event_get(&ev) == 0xe1);
	CHECK(lx_event_wait(&ev, 0x3, LX_EVENT_ANY | LX_EVENT_CLEAR, &f, LX_NO_WAIT) == LX_OK);
	CHECK(f == 0xe1 && lx_event_get(&ev) == 0xe0);

	CHECK(lx_event_set(&ev, 0x0c) == LX_OK && lx_event_get(&ev) == 0xec);
	CHECK(lx_event_clear(&ev, 0x84) == LX_OK && lx_event_get(&ev) == 0x68);
}

/* ANY wakes on one bit of the mask, ALL only once every bit is set. */
static void case_any_all(void)
{
	log_reset();
	lx_event_init(&ev, 0);
	spawn(0, 0x3, LX_EVENT_ALL, LX_WAIT_FOREVER, MAIN_PRIO - 1);
	spawn(1, 0x6, LX_EVENT_ANY, LX_WAIT_FOREVER, MAIN_PRIO - 1);
	CHECK(log_len == 0);

	lx_event_set(&ev, 0x1); /* Neither: a lacks 0x2, b has none of 0x6. */
	CHECK(log_len == 0);
	lx_event_set(&ev, 0x4);
	CHECK(strcmp(log_buf, "b") == 0 && w[1].err == LX_OK && w[1].flags == 0x5);
	lx_event_set(&ev, 0x2);
	CHECK(strcmp(log_buf, "ba") == 0 && w[0].err == LX_OK && w[0].flags == 0x7);
	CHECK(lx_event_get(&ev) == 0x7 && lx_list_empty(&ev.waiters));
}

/* One set wakes every waiter it satisfies, by priority, even when a higher
 * one clears the bits; the clears apply after all were checked. */
static void case_clear_broadcast(void)
{
	log_reset();
	lx_event_init(&ev, 0);
	spawn(0, 0x1, LX_EVENT_ANY | LX_EVENT_CLEAR, LX_WAIT_FOREVER, MAIN_PRIO - 1);
	spawn(1, 0x3, LX_EVENT_ALL | LX_EVENT_CLEAR, LX_WAIT_FOREVER, MAIN_PRIO - 2);
	spawn(2, 0x8, LX_EVENT_ANY, 20, MAIN_PRIO - 1);

	lx_event_set(&ev, 0x2 | 0x10);
	CHECK(log_len == 0);
	lx_event_set(&ev, 0x1);
	CHECK(strcmp(log_buf, "ba") == 0);
	CHECK(w[0].err == LX_OK && w[0].flags == 0x13);
	CHECK(w[1].err == LX_OK && w[1].flags == 0x13);
	CHECK(lx_event_get(&ev) == 0x10);

	lx_thread_sleep(30); /* c was not satisfied and times out. */
	CHECK(strcmp(log_buf, "bac") == 0);
	CHECK(w[2].err == LX_ERR_TIMEOUT && w[2].flags == UNTOUCHED);
	CHECK(lx_list_empty(&ev.waiters));
}

/* A lower-priority waiter is made ready by the set but runs only when main blocks. */
static void case_lower_waiter(void)
{
	log_reset();
	lx_event_init(&ev, 0);
	spawn(0, 0x1, LX_EVENT_ANY | LX_EVENT_CLEAR, LX_WAIT_FOREVER, MAIN_PRIO + 1);
	lx_thread_sleep(1);
	CHECK(helpers[0].state == LX_THREAD_BLOCKED);
	lx_event_set(&ev, 0x1);
	CHECK(log_len == 0 && helpers[0].state == LX_THREAD_READY);
	CHECK(lx_event_get(&ev) == 0); /* Cleared by the set, not when a runs. */
	lx_thread_sleep(1);
	CHECK(strcmp(log_buf, "a") == 0 && w[0].flags == 0x1);
}

static void case_timeout(void)
{
	uint32_t f = UNTOUCHED;
	lx_tick_t start;

	lx_event_init(&ev, 0x1);
	start = lx_tick_get();
	CHECK(lx_event_wait(&ev, 0x3, LX_EVENT_ALL | LX_EVENT_CLEAR, &f, 5) == LX_ERR_TIMEOUT);
	CHECK(lx_tick_get() - start == 5);
	CHECK(f == UNTOUCHED && lx_event_get(&ev) == 0x1 && lx_list_empty(&ev.waiters));
}

static void case_delete_waiter(void)
{
	lx_event_init(&ev, 0);
	spawn(0, 0x1, LX_EVENT_ANY, LX_WAIT_FOREVER, MAIN_PRIO - 1);
	CHECK(!lx_list_empty(&ev.waiters));
	CHECK(lx_thread_delete(&helpers[0]) == LX_OK);
	CHECK(lx_list_empty(&ev.waiters));
	CHECK(lx_event_set(&ev, 0x1) == LX_OK && lx_event_get(&ev) == 0x1);
}

static void isr_set(void)
{
	CHECK(lx_event_wait(&ev, 0x1, LX_EVENT_ANY, NULL, LX_NO_WAIT) == LX_ERR_ISR);
	CHECK(lx_isr_event_set(&ev, 0x30) == LX_OK);
	CHECK(lx_isr_event_clear(&ev, 0x20) == LX_OK);
	CHECK(log_len == 0); /* The waiter runs after the ISR returns. */
	log_c('i');
}

static void case_isr(void)
{
	log_reset();
	lx_event_init(&ev, 0);
	spawn(0, 0x10, LX_EVENT_ANY | LX_EVENT_CLEAR, 100, MAIN_PRIO - 1);
	lx_host_irq(isr_set);
	CHECK(strcmp(log_buf, "ia") == 0);
	CHECK(w[0].err == LX_OK && w[0].flags == 0x30 && lx_event_get(&ev) == 0);
}

static void main_thread(void *arg)
{
	(void)arg;
	case_args();
	case_no_wait();
	case_any_all();
	case_clear_broadcast();
	case_lower_waiter();
	case_timeout();
	case_delete_waiter();
	case_isr();
	printf("test_event: %d failure(s)\n", failures);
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
	uint32_t flags = 0;

	/* Before lx_kernel_start() there is no thread to block: an unmet wait
	 * fails instead of touching the (NULL) current thread. */
	CHECK(lx_event_init(&ev, 0) == LX_OK);
	CHECK(lx_event_wait(&ev, 1, LX_EVENT_ANY, &flags, LX_NO_WAIT) == LX_ERR_AGAIN);
	CHECK(lx_event_wait(&ev, 1, LX_EVENT_ANY, &flags, 5) == LX_ERR_STATE);
	lx_kernel_start();
}
