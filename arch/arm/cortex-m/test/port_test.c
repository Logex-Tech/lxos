/* QEMU test of the Cortex-M port on its own, without kernel/src.
 *
 * A minimal round-robin scheduler stands in for the kernel. Four threads
 * check that every register survives preemption by SysTick (and, on FPU
 * builds, that s0-s31 survive lazy stacking), one of them first checks the
 * critical section, the deferred switch, and in_isr. Results go out through
 * semihosting; the exit code is 0 only when every check passed. */
#include "lxos/port.h"
#include "lxos/tick.h"

#define REG32(addr) (*(volatile uint32_t *)(addr))
#define SCB_ICSR    REG32(0xE000ED04u)
#define SYST_CSR    REG32(0xE000E010u)
#define NVIC_ISER   REG32(0xE000E100u)
#define NVIC_ISPR   REG32(0xE000E200u)
#define NVIC_IPR(n) (*(volatile uint8_t *)(0xE000E400u + (n)))

#define ICSR_PENDSVSET (1u << 28)
#define ICSR_PENDSTSET (1u << 26)
#define SYST_COUNTFLAG (1u << 16)

#define NTHREADS  4
#define RUN_TICKS 300 /* Ticks the workers spin under preemption. */

uint32_t spin_check_int(uint32_t seed, uint32_t loops);
uint32_t spin_check_fp(uint32_t seed, uint32_t loops);

struct lx_thread *volatile lx_cur_thread;
struct lx_thread *volatile lx_next_thread;

struct worker {
	uint32_t seed;
	bool fp;
	volatile uint32_t calls;
	volatile uint32_t preempted;
};

static struct lx_thread threads[NTHREADS];
static uint64_t stacks[NTHREADS][128];
static struct worker workers[NTHREADS] = {
	{.seed = 0x10000000u, .fp = true},
	{.seed = 0x20000000u, .fp = false},
	{.seed = 0x30000000u, .fp = true},
	{.seed = 0x40000000u, .fp = false},
};
static volatile bool runnable[NTHREADS];
static volatile bool preempt;
static volatile uint32_t ticks, switches, exited, end_tick;
static volatile uint32_t irq_hi, irq_lo;

/* Semihosting. */

static uint32_t semihost(uint32_t op, const void *arg)
{
	register uint32_t r0 __asm("r0") = op;
	register const void *r1 __asm("r1") = arg;

	__asm volatile("bkpt 0xab" : "+r"(r0) : "r"(r1) : "memory");
	return r0;
}

static void put(const char *s)
{
	semihost(0x04, s); /* SYS_WRITE0 */
}

static void put_hex(uint32_t v)
{
	char buf[11];

	buf[0] = '0';
	buf[1] = 'x';
	for (int i = 0; i < 8; i++)
		buf[2 + i] = "0123456789abcdef"[(v >> (28 - 4 * i)) & 0xF];
	buf[10] = 0;
	put(buf);
}

static __attribute__((noreturn)) void finish(bool pass)
{
	put(pass ? "PASS\n" : "FAIL\n");
	/* SYS_EXIT: ADP_Stopped_ApplicationExit or RunTimeErrorUnknown. */
	semihost(0x18, (const void *)(uintptr_t)(pass ? 0x20026u : 0x20023u));
	for (;;)
		;
}

static void check_at(bool ok, int line, uint32_t value)
{
	if (ok)
		return;
	put("check failed at line ");
	put_hex((uint32_t)line);
	put(", value ");
	put_hex(value);
	put("\n");
	finish(false);
}

#define CHECK(cond, value) check_at((cond), __LINE__, (uint32_t)(value))

/* The stand-in scheduler. */

static int index_of(struct lx_thread *t)
{
	return (int)(t - threads);
}

/* Sets lx_next_thread to the next runnable thread after the current one. */
static void pick_next(void)
{
	int cur = index_of(lx_cur_thread);

	for (int k = 1; k <= NTHREADS; k++) {
		int j = (cur + k) % NTHREADS;
		if (runnable[j]) {
			lx_next_thread = &threads[j];
			return;
		}
	}
}

void lx_kernel_tick(void)
{
	CHECK(lx_port_in_isr(), 0);
	ticks++;
	if (!preempt)
		return;
	pick_next();
	if (lx_next_thread != lx_cur_thread) {
		workers[index_of(lx_cur_thread)].preempted++;
		switches++;
		lx_port_pend_switch();
	}
}

static void yield(void)
{
	lx_irq_state_t s = lx_port_irq_lock();
	pick_next();
	lx_port_pend_switch();
	lx_port_irq_unlock(s);
}

/* Reached when a thread's entry function returns. */
static void thread_exit(void)
{
	lx_irq_state_t s = lx_port_irq_lock();

	runnable[index_of(lx_cur_thread)] = false;
	if (++exited < NTHREADS) {
		pick_next();
		lx_port_pend_switch();
		lx_port_irq_unlock(s);
		CHECK(false, 0); /* Not reached: the switch never returns here. */
	}

	put("ticks ");
	put_hex(ticks);
	put(", switches ");
	put_hex(switches);
	put("\n");
	for (int i = 0; i < NTHREADS; i++) {
		put("thread ");
		put_hex((uint32_t)i);
		put(": checks ");
		put_hex(workers[i].calls);
		put(", preempted ");
		put_hex(workers[i].preempted);
		put("\n");
		CHECK(workers[i].calls > 0, i);
		CHECK(workers[i].preempted >= 5, workers[i].preempted);
	}
	finish(true);
}

/* Tests. */

static uint32_t mask_reg(void)
{
	uint32_t v;
#if LX_PORT_ARMV7M
	__asm volatile("mrs %0, basepri" : "=r"(v));
#else
	__asm volatile("mrs %0, primask" : "=r"(v));
#endif
	return v;
}

#if LX_PORT_ARMV7M
#define LOCKED_MASK LX_PORT_BASEPRI
#else
#define LOCKED_MASK 1u
#endif

/* Waits until SysTick has wrapped n times, whether or not it is masked. */
static void wait_wraps(int n)
{
	(void)SYST_CSR;
	while (n > 0)
		if (SYST_CSR & SYST_COUNTFLAG)
			n--;
}

static void test_lock(void)
{
	/* main() started the first thread while locked; it runs unlocked. */
	CHECK(mask_reg() == 0, mask_reg());
	CHECK(!lx_port_in_isr(), 0);

	lx_irq_state_t a = lx_port_irq_lock();
	CHECK(mask_reg() == LOCKED_MASK, mask_reg());
	lx_irq_state_t b = lx_port_irq_lock();
	lx_port_irq_unlock(b);
	CHECK(mask_reg() == LOCKED_MASK, mask_reg());

	/* The tick and the switch both wait for the unlock. */
	uint32_t t = ticks;
	wait_wraps(2);
	CHECK(ticks == t, ticks - t);
	CHECK(SCB_ICSR & ICSR_PENDSTSET, SCB_ICSR);
	lx_next_thread = lx_cur_thread;
	lx_port_pend_switch();
	CHECK(SCB_ICSR & ICSR_PENDSVSET, SCB_ICSR);

	lx_port_irq_unlock(a);
	CHECK(mask_reg() == 0, mask_reg());
	CHECK(ticks != t, 0);
	CHECK(!(SCB_ICSR & ICSR_PENDSVSET), SCB_ICSR);
}

#if LX_PORT_ARMV7M
void irq_hi_handler(void)
{
	CHECK(lx_port_in_isr(), 0);
	irq_hi++;
}

void irq_lo_handler(void)
{
	irq_lo++;
}

/* IRQ 0 is above the kernel's threshold and runs inside a critical section;
 * IRQ 1 is at the threshold and waits for the unlock. */
static void test_threshold(void)
{
	NVIC_IPR(0) = (LXOS_ARCH_IRQ_LOCK_PRIO - 1) << (8 - LXOS_ARCH_NVIC_PRIO_BITS);
	NVIC_IPR(1) = LXOS_ARCH_IRQ_LOCK_PRIO << (8 - LXOS_ARCH_NVIC_PRIO_BITS);
	NVIC_ISER = 3;

	lx_irq_state_t s = lx_port_irq_lock();
	NVIC_ISPR = 3;
	__asm volatile("dsb\n"
		       "isb" ::: "memory");
	CHECK(irq_hi == 1, irq_hi);
	CHECK(irq_lo == 0, irq_lo);
	lx_port_irq_unlock(s);
	CHECK(irq_lo == 1, irq_lo);

	/* Inside a stricter mask, such as an ISR's own, the lock keeps it. */
	uint32_t strict = (LXOS_ARCH_IRQ_LOCK_PRIO - 1) << (8 - LXOS_ARCH_NVIC_PRIO_BITS);
	__asm volatile("msr basepri, %0" ::"r"(strict) : "memory");
	s = lx_port_irq_lock();
	CHECK(mask_reg() == strict, mask_reg());
	lx_port_irq_unlock(s);
	CHECK(mask_reg() == strict, mask_reg());
	__asm volatile("msr basepri, %0" ::"r"(0) : "memory");
}
#endif

static void worker(void *arg)
{
	struct worker *w = arg;

	CHECK(w >= workers && w < workers + NTHREADS, (uintptr_t)w);
	if (w == &workers[NTHREADS - 1]) {
		test_lock();
#if LX_PORT_ARMV7M
		test_threshold();
#endif
		/* Start the others, then switch to one of them right away. */
		end_tick = ticks + RUN_TICKS;
		for (int i = 0; i < NTHREADS; i++)
			runnable[i] = true;
		preempt = true;
		yield();
	}
	while (lx_tick_before(ticks, end_tick)) {
		uint32_t r;
#if defined(__ARM_FP)
		r = w->fp ? spin_check_fp(w->seed, 1000) : spin_check_int(w->seed, 1000);
#else
		r = spin_check_int(w->seed, 1000);
#endif
		CHECK(r == 0, r);
		w->calls++;
	}
}

int main(void)
{
	put("lxos cortex-m port test\n");
	CHECK(!lx_port_in_isr(), 0);

	(void)lx_port_irq_lock();
	for (int i = 0; i < NTHREADS; i++) {
		/* Thread 1 gets a top that is not 8-byte aligned. */
		char *top = (char *)stacks[i] + sizeof stacks[i] - (i == 1 ? 4 : 0);
		uint32_t *sp = lx_port_stack_init(top, worker, &workers[i], thread_exit);
#if defined(__ARM_FP)
		uint32_t *frame = sp + 9;
#else
		uint32_t *frame = sp + 8;
#endif
		CHECK(((uintptr_t)frame & 7) == 0, (uintptr_t)frame);
		CHECK((char *)(frame + 8) <= top && (char *)(frame + 8) > top - 8, (uintptr_t)frame);
		CHECK(frame[0] == (uint32_t)(uintptr_t)&workers[i], frame[0]);
		threads[i].sp = sp;
	}
	/* A switch pended under the lock before the start waits for it. */
	lx_port_pend_switch();
	CHECK(SCB_ICSR & ICSR_PENDSVSET, SCB_ICSR);

	runnable[NTHREADS - 1] = true;
	lx_next_thread = &threads[NTHREADS - 1];
	lx_port_tick_init(LXOS_KERNEL_TICK_HZ);
	lx_port_start_first();
}

/* Vector table. */

extern uint32_t __lx_main_stack_top[];
void Reset_Handler(void);
void PendSV_Handler(void);
void SysTick_Handler(void);

static void fault_handler(void)
{
	uint32_t ipsr;

	__asm volatile("mrs %0, ipsr" : "=r"(ipsr));
	put("unexpected exception ");
	put_hex(ipsr);
	put("\n");
	finish(false);
}

__attribute__((section(".vectors"), used)) static void (*const vectors[])(void) = {
	(void (*)(void))__lx_main_stack_top,
	Reset_Handler,
	fault_handler, /* NMI */
	fault_handler, /* HardFault */
	fault_handler, /* MemManage */
	fault_handler, /* BusFault */
	fault_handler, /* UsageFault */
	0, 0, 0, 0,
	fault_handler, /* SVCall */
	fault_handler, /* DebugMonitor */
	0,
	PendSV_Handler,
	SysTick_Handler,
#if LX_PORT_ARMV7M
	irq_hi_handler,
	irq_lo_handler,
#endif
};
