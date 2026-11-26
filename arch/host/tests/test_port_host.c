/* Checks the host port against port.h with a hand-driven stand-in for the
 * kernel: the test itself sets lx_next_thread and pends switches. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lxos/port.h"
#include "lx_host.h"

struct lx_thread *volatile lx_cur_thread;
struct lx_thread *volatile lx_next_thread;

static int failures;

#define CHECK(cond)                                                                  \
	do {                                                                         \
		if (!(cond)) {                                                       \
			printf("%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
			failures++;                                                  \
		}                                                                    \
	} while (0)

static struct lx_thread ta, tb, tidle;
/* Small on purpose: the host port runs threads on stacks of its own. */
static unsigned char stack_a[64], stack_b[64], stack_idle[64];

static char log_buf[64];
static unsigned log_len;

static void log_c(char c)
{
	log_buf[log_len++] = c;
	log_buf[log_len] = 0;
}

static bool log_is(const char *want)
{
	bool ok = strcmp(log_buf, want) == 0;

	if (!ok)
		printf("log is \"%s\", want \"%s\"\n", log_buf, want);
	log_len = 0;
	log_buf[0] = 0;
	return ok;
}

static void switch_to(struct lx_thread *t)
{
	lx_next_thread = t;
	lx_port_pend_switch();
}

static unsigned ticks, wake_at;

void lx_kernel_tick(void)
{
	CHECK(lx_port_in_isr());
	ticks++;
	if (ticks == wake_at)
		switch_to(&ta); /* Taken when the tick ISR returns. */
}

static void thread_b(void *arg)
{
	(void)arg;
	for (;;) {
		CHECK(!lx_port_in_isr());
		log_c('b');
		switch_to(&ta);
	}
}

static void thread_idle(void *arg)
{
	(void)arg;
	for (;;)
		lx_port_idle();
}

static void exit_b(void)
{
	log_c('x');
	switch_to(&ta);
	CHECK(!"a deleted thread was resumed");
	abort();
}

static void thread_b_returns(void *arg)
{
	log_c(*(char *)arg);
}

static void isr_pends(void)
{
	CHECK(lx_port_in_isr());
	switch_to(&tb);
	log_c('i');
	/* A critical section inside an ISR must not take the switch either. */
	lx_port_irq_unlock(lx_port_irq_lock());
	log_c('j');
}

static void isr_outer(void)
{
	lx_host_irq(isr_pends);
	CHECK(lx_port_in_isr());
	log_c('o');
}

static void thread_a(void *arg)
{
	volatile double kept = 1.5;
	volatile int kept_int = 42;

	CHECK(*(int *)arg == 7);
	CHECK(lx_cur_thread == &ta);
	CHECK(!lx_port_in_isr());

	/* Unmasked: the switch happens inside pend_switch. */
	log_c('a');
	switch_to(&tb);
	log_c('A');
	CHECK(log_is("abA"));

	/* Masked: the switch waits for the outermost unlock. */
	lx_irq_state_t s1 = lx_port_irq_lock();
	lx_irq_state_t s2 = lx_port_irq_lock();
	switch_to(&tb);
	log_c('1');
	lx_port_irq_unlock(s2);
	log_c('2');
	lx_port_irq_unlock(s1);
	log_c('3');
	CHECK(log_is("12b3"));

	/* From an ISR, nested or not: the switch waits for the outermost return. */
	lx_host_irq(isr_pends);
	log_c('r');
	CHECK(log_is("ijbr"));
	lx_host_irq(isr_outer);
	log_c('r');
	CHECK(log_is("ijobr"));
	CHECK(!lx_port_in_isr());

	/* Blocked: the idle thread ticks until the tick ISR wakes us. */
	unsigned start = ticks;
	wake_at = start + 3;
	switch_to(&tidle);
	CHECK(ticks == start + 3);

	/* A test can tick a running thread directly. */
	lx_host_tick();
	CHECK(ticks == start + 4);
	CHECK(lx_cur_thread == &ta);

	/* Recreating b on its stack restarts it; returning from entry calls exit. */
	static char x = 'e';
	tb.sp = lx_port_stack_init(stack_b + sizeof stack_b, thread_b_returns, &x, exit_b);
	switch_to(&tb);
	CHECK(log_is("ex"));

	CHECK(kept == 1.5 && kept_int == 42);
	printf("%s\n", failures ? "FAIL" : "ok");
	exit(failures != 0);
}

int main(void)
{
	static int a_arg = 7;

	ta.sp = lx_port_stack_init(stack_a + sizeof stack_a, thread_a, &a_arg, exit_b);
	tb.sp = lx_port_stack_init(stack_b + sizeof stack_b, thread_b, NULL, exit_b);
	tidle.sp = lx_port_stack_init(stack_idle + sizeof stack_idle, thread_idle, NULL, exit_b);
	CHECK(ta.sp != tb.sp && tb.sp != tidle.sp);

	/* A switch pended before the start is dropped, not taken. */
	lx_next_thread = &tb;
	lx_port_pend_switch();

	lx_port_tick_init(1000);
	lx_next_thread = &ta;
	lx_port_start_first();
}
