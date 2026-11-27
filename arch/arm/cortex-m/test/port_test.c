/* QEMU test of the Cortex-M port running the real kernel.
 *
 * The threads, the vector table, and lxos.ld come from the app layer
 * (test/<machine>.yaml) through the generator. ctl (priority 2) first checks the critical section,
 * the deferred switch, and in_isr; then it starts a periodic software timer
 * whose callback gives a semaphore, and wakes on it every TIMER_PERIOD ticks
 * while four workers (priority 3), which share the CPU by round robin or, when
 * kernel.timeslice_ms is 0, by yielding, check that every register
 * survives preemption (test/regcheck.S; s0-s31 too on FPU builds). Results go
 * out through semihosting; the exit code is 0 only when every check passed. */
#include "lxos/lxos.h"
#include "lxos/port.h"

#define REG32(addr) (*(volatile uint32_t *)(addr))
#define SCB_ICSR    REG32(0xE000ED04u)
#define SYST_CSR    REG32(0xE000E010u)
#define NVIC_ISER   REG32(0xE000E100u)
#define NVIC_ISPR   REG32(0xE000E200u)
#define NVIC_IPR(n) (*(volatile uint8_t *)(0xE000E400u + (n)))
#define NVIC_BIT(n) (1u << (n))

#define ICSR_PENDSVSET (1u << 28)
#define ICSR_PENDSTSET (1u << 26)
#define SYST_COUNTFLAG (1u << 16)

#define NWORKERS     4
#define RUN_TICKS    300 /* Ticks the workers spin under preemption. */
#define TIMER_PERIOD 3

uint32_t spin_check_int(uint32_t seed, uint32_t loops);
uint32_t spin_check_fp(uint32_t seed, uint32_t loops);

struct worker {
	uint32_t seed;
	bool fp;
	lx_tick_t first;    /* Tick of the first check. */
	uint32_t calls;     /* Checks done. */
	uint32_t preempted; /* Checks during which ctl ran. */
};

static struct worker workers[NWORKERS] = {
	{.seed = 0x10000000u, .fp = true},
	{.seed = 0x20000000u, .fp = false},
	{.seed = 0x30000000u, .fp = true},
	{.seed = 0x40000000u, .fp = false},
};
static struct lx_sem timer_sem, done_sem;
static struct lx_timer timer;
static volatile lx_tick_t end_tick;
static volatile uint32_t ctl_wakeups;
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

/* Port checks. */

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
	/* lx_kernel_start() started the first thread while locked; it runs unlocked. */
	CHECK(mask_reg() == 0, mask_reg());
	CHECK(!lx_port_in_isr(), 0);

	lx_irq_state_t a = lx_port_irq_lock();
	CHECK(mask_reg() == LOCKED_MASK, mask_reg());
	lx_irq_state_t b = lx_port_irq_lock();
	lx_port_irq_unlock(b);
	CHECK(mask_reg() == LOCKED_MASK, mask_reg());

	/* The tick and the switch both wait for the unlock. lx_next_thread is
	 * this thread, so the switch only saves and restores it. */
	lx_tick_t t = lx_tick_get();
	wait_wraps(2);
	CHECK(lx_tick_get() == t, lx_tick_get() - t);
	CHECK(SCB_ICSR & ICSR_PENDSTSET, SCB_ICSR);
	CHECK(lx_next_thread == lx_cur_thread, 0);
	lx_port_pend_switch();
	CHECK(SCB_ICSR & ICSR_PENDSVSET, SCB_ICSR);

	lx_port_irq_unlock(a);
	CHECK(mask_reg() == 0, mask_reg());
	CHECK(lx_tick_get() != t, 0);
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

/* TEST_HI (soc.irqs in mps2.yaml) is above the kernel's threshold and runs
 * inside a critical section; TEST_LO is at the threshold and waits for the
 * unlock. */
static void test_threshold(void)
{
	const uint32_t both = NVIC_BIT(LXOS_IRQ_TEST_HI) | NVIC_BIT(LXOS_IRQ_TEST_LO);

	NVIC_IPR(LXOS_IRQ_TEST_HI) = (LXOS_ARCH_IRQ_LOCK_PRIO - 1) << (8 - LXOS_ARCH_NVIC_PRIO_BITS);
	NVIC_IPR(LXOS_IRQ_TEST_LO) = LXOS_ARCH_IRQ_LOCK_PRIO << (8 - LXOS_ARCH_NVIC_PRIO_BITS);
	NVIC_ISER = both;

	lx_irq_state_t s = lx_port_irq_lock();
	NVIC_ISPR = both;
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

/* Threads. */

static void timer_fn(struct lx_timer *t, void *arg)
{
	(void)t;
	(void)arg;
	CHECK(lx_port_in_isr(), 0);
	lx_isr_sem_give(&timer_sem);
}

void ctl_entry(void *arg)
{
	(void)arg;
	test_lock();
#if LX_PORT_ARMV7M
	test_threshold();
#endif

	CHECK(lx_sem_init(&timer_sem, 0, UINT32_MAX) == LX_OK, 0);
	CHECK(lx_sem_init(&done_sem, 0, NWORKERS) == LX_OK, 0);
	CHECK(lx_timer_init(&timer, timer_fn, NULL) == LX_OK, 0);

	/* Wake every TIMER_PERIOD ticks, preempting the workers, until they end. */
	lx_tick_t start = lx_tick_get();
	end_tick = start + RUN_TICKS;
	CHECK(lx_timer_start(&timer, TIMER_PERIOD, TIMER_PERIOD) == LX_OK, 0);
	uint32_t wakeups = 0, done = 0;
	while (done < NWORKERS) {
		lx_err_t r = lx_sem_take(&timer_sem, 10 * TIMER_PERIOD);
		CHECK(r == LX_OK, r);
		wakeups++;
		ctl_wakeups++;
		while (lx_sem_take(&done_sem, LX_NO_WAIT) == LX_OK)
			done++;
	}
	lx_tick_t elapsed = lx_tick_get() - start;
	lx_timer_stop(&timer);

	put("ticks ");
	put_hex(elapsed);
	put(", timer wakeups ");
	put_hex(wakeups);
	put("\n");
	CHECK(elapsed >= RUN_TICKS && elapsed < RUN_TICKS + 20, elapsed);
	/* The timer started at most a tick after start. */
	CHECK(wakeups + 1 >= elapsed / TIMER_PERIOD && wakeups <= elapsed / TIMER_PERIOD, wakeups);
	for (int i = 0; i < NWORKERS; i++) {
		struct worker *w = &workers[i];
		put("worker ");
		put_hex((uint32_t)i);
		put(": checks ");
		put_hex(w->calls);
		put(", first tick ");
		put_hex(w->first - start);
		put(", preempted ");
		put_hex(w->preempted);
		put("\n");
		/* Round robin or yielding starts every worker early. */
		CHECK(w->calls > 0 && lx_tick_before(w->first, start + RUN_TICKS / 4), w->first - start);
		CHECK(w->preempted >= 5, w->preempted);
	}
	finish(true);
}

/* Spins until end_tick, then returns, which exits the thread. */
void worker_entry(void *arg)
{
	(void)arg;
	const char *name = lx_thread_self()->name;
	CHECK(name[0] == 'w' && name[1] >= '0' && name[1] < '0' + NWORKERS, name[0]);
	struct worker *w = &workers[name[1] - '0'];

	w->first = lx_tick_get();
	while (lx_tick_before(lx_tick_get(), end_tick)) {
		uint32_t seen = ctl_wakeups, r;
#if defined(__ARM_FP)
		r = w->fp ? spin_check_fp(w->seed, 200) : spin_check_int(w->seed, 200);
#else
		r = spin_check_int(w->seed, 200);
#endif
		CHECK(r == 0, r);
		w->calls++;
		if (ctl_wakeups != seen) {
			w->preempted++;
#if LXOS_KERNEL_TIMESLICE_MS == 0
			/* Without round robin the workers take turns themselves,
			 * so that ctl preempts each of them in turn. */
			lx_thread_yield();
#endif
		}
	}
	lx_sem_give(&done_sem);
}

int main(void)
{
	put("lxos cortex-m test\n");
	CHECK(!lx_port_in_isr(), 0);
	lx_kernel_start();
}

/* Faults. The generated vector table points every system exception the port
 * does not handle at a weak alias; these definitions replace them. */

static __attribute__((noreturn)) void fault(void)
{
	uint32_t ipsr;

	__asm volatile("mrs %0, ipsr" : "=r"(ipsr));
	put("unexpected exception ");
	put_hex(ipsr);
	put("\n");
	finish(false);
}

void NMI_Handler(void) { fault(); }
void HardFault_Handler(void) { fault(); }
void MemManage_Handler(void) { fault(); }
void BusFault_Handler(void) { fault(); }
void UsageFault_Handler(void) { fault(); }
void SVC_Handler(void) { fault(); }
void DebugMon_Handler(void) { fault(); }
