/* Host (Linux) port: runs the kernel in one process for unit tests.
 *
 * Every lxos thread is a ucontext on one OS thread, so only one runs at a
 * time and no host locking is needed. Interrupts are simulated:
 *   - lx_port_irq_lock() sets a mask flag; nothing interrupts a thread
 *     asynchronously, so the flag only defers the switch interrupt and makes
 *     lx_host_irq() inside a critical section an error.
 *   - The switch interrupt is taken as soon as it is pending, unmasked, and
 *     no ISR is running: in lx_port_pend_switch(), at the outermost
 *     lx_port_irq_unlock(), or when the outermost lx_host_irq() returns.
 *   - The tick comes from the idle thread (lx_port_idle) or from tests
 *     (lx_host_tick), never from a wall-clock timer. A SIGALRM tick in real
 *     time is a possible later option.
 *
 * Each thread runs on a stack the port maps itself (LX_HOST_STACK_SIZE with
 * a guard page), not on the stack the kernel passes: host C code, printf in
 * particular, needs far more stack than the MCU sizes in lxos_config.h, and
 * a ucontext_t alone is about 1 KB. The kernel's stack top identifies the
 * thread's slot, so a thread recreated on the same stack reuses its slot. The
 * sp the kernel stores in lx_thread.sp points to that slot. */
#define _GNU_SOURCE
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <ucontext.h>
#include <unistd.h>

#include "lxos/port.h"
#include "lx_host.h"

#ifndef LX_HOST_MAX_THREADS
#define LX_HOST_MAX_THREADS 64
#endif
#ifndef LX_HOST_STACK_SIZE
#define LX_HOST_STACK_SIZE (256 * 1024)
#endif
/* Consecutive idle ticks with no switch before the port reports a deadlock. */
#ifndef LX_HOST_IDLE_TICK_LIMIT
#define LX_HOST_IDLE_TICK_LIMIT 1000000u
#endif

struct lx_host_frame {
	ucontext_t uc;
	void *key; /* The stack top the kernel passed. */
	void *map; /* Guard page plus stack. */
	lx_thread_entry_t entry;
	void *arg;
	void (*thread_exit)(void);
};

static struct lx_host_frame frames[LX_HOST_MAX_THREADS];

static bool started;
static bool irq_masked;
static unsigned isr_depth;
static bool switch_pending;
static bool tick_on;
static unsigned long idle_ticks;

__attribute__((noreturn, format(printf, 1, 2))) static void fatal(const char *fmt, ...);

static void fatal(const char *fmt, ...)
{
	va_list ap;

	fputs("lxos host port: ", stderr);
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
	abort();
}

static struct lx_host_frame *frame_of(struct lx_thread *t)
{
	return t->sp;
}

/* The switch interrupt handler. */
static void take_switch(void)
{
	while (switch_pending && !irq_masked && isr_depth == 0 && started) {
		struct lx_thread *prev = lx_cur_thread;
		struct lx_thread *next = lx_next_thread;

		switch_pending = false;
		if (prev == next)
			continue;
		idle_ticks = 0;
		lx_cur_thread = next;
		if (swapcontext(&frame_of(prev)->uc, &frame_of(next)->uc) != 0)
			fatal("swapcontext failed");
	}
}

lx_irq_state_t lx_port_irq_lock(void)
{
	lx_irq_state_t state = irq_masked;

	irq_masked = true;
	return state;
}

void lx_port_irq_unlock(lx_irq_state_t state)
{
	irq_masked = state != 0;
	take_switch();
}

static void thread_start(void)
{
	struct lx_host_frame *f = frame_of(lx_cur_thread);

	f->entry(f->arg);
	f->thread_exit();
	fatal("thread_exit returned");
}

void *lx_port_stack_init(void *stack_top, lx_thread_entry_t entry, void *arg,
			 void (*thread_exit)(void))
{
	struct lx_host_frame *f = NULL;
	long page = sysconf(_SC_PAGESIZE);

	for (unsigned i = 0; i < LX_HOST_MAX_THREADS && !f; i++)
		if (frames[i].key == stack_top)
			f = &frames[i];
	for (unsigned i = 0; i < LX_HOST_MAX_THREADS && !f; i++)
		if (!frames[i].key)
			f = &frames[i];
	if (!f)
		fatal("more than %d thread stacks; raise LX_HOST_MAX_THREADS", LX_HOST_MAX_THREADS);
	if (lx_cur_thread && f == frame_of(lx_cur_thread))
		fatal("a thread cannot be recreated on the stack it is running on");

	if (!f->map) {
		f->map = mmap(NULL, (size_t)page + LX_HOST_STACK_SIZE, PROT_READ | PROT_WRITE,
			      MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		if (f->map == MAP_FAILED || mprotect(f->map, (size_t)page, PROT_NONE) != 0)
			fatal("cannot map a thread stack");
	}
	f->key = stack_top;
	f->entry = entry;
	f->arg = arg;
	f->thread_exit = thread_exit;
	if (getcontext(&f->uc) != 0)
		fatal("getcontext failed");
	f->uc.uc_stack.ss_sp = (char *)f->map + page;
	f->uc.uc_stack.ss_size = LX_HOST_STACK_SIZE;
	f->uc.uc_link = NULL;
	makecontext(&f->uc, thread_start, 0);
	return f;
}

void lx_port_start_first(void)
{
	if (started || isr_depth)
		fatal("lx_port_start_first called twice or from an ISR");
	started = true;
	switch_pending = false;
	irq_masked = false;
	lx_cur_thread = lx_next_thread;
	setcontext(&frame_of(lx_cur_thread)->uc);
	fatal("setcontext failed");
}

void lx_port_pend_switch(void)
{
	switch_pending = true;
	take_switch();
}

bool lx_port_in_isr(void)
{
	return isr_depth != 0;
}

void lx_port_tick_init(uint32_t hz)
{
	(void)hz; /* Simulated time has no rate. */
	tick_on = true;
}

void lx_port_idle(void)
{
	if (!tick_on)
		fatal("every thread is blocked and the tick is not running");
	if (++idle_ticks > LX_HOST_IDLE_TICK_LIMIT)
		fatal("only the idle thread ran for %u ticks; every thread is blocked",
		      LX_HOST_IDLE_TICK_LIMIT);
	lx_host_tick();
}

void lx_host_irq(void (*isr)(void))
{
	if (irq_masked)
		fatal("lx_host_irq called inside lx_port_irq_lock");
	isr_depth++;
	isr();
	isr_depth--;
	take_switch();
}

void lx_host_tick(void)
{
	lx_host_irq(lx_kernel_tick);
}
