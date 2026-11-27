/* Test of the QingKe V4 port running the real kernel, on QEMU virt
 * (LX_PORT_QEMU_VIRT, run by xmake test) and on CH32V30x / CH32X035 boards.
 *
 * The threads, the vector table and lxos.ld come from the app layer
 * (test/<platform>.yaml) through the generator. ctl (priority 2) first
 * checks the critical section, the deferred switch and in_isr, and on boards
 * with the PFIC threshold that interrupts above it still run. Then a
 * periodic software timer wakes ctl every TIMER_PERIOD ticks while four
 * round-robin workers (priority 3) check that every register survives
 * preemption (test/regcheck.S; f0-f31 too on FPU builds).
 *
 * On boards the wakeup goes through three nested interrupt levels: the
 * timer callback in SysTick (priority 7) pends TEST_MID (priority 5), which
 * pends TEST_HI (priority 1, above the kernel threshold) and gives the
 * semaphore. With HPE this fills the three hardware stack levels of V4F
 * while threads are being switched.
 *
 * Results go to the UART (QEMU's 16550, or USART1 on PA9 at 115200 baud on
 * CH32V30x) and, on boards, to test_result for a debugger to read. */
#include "lxos/lxos.h"
#include "lxos/port.h"

#define REG32(addr) (*(volatile uint32_t *)(addr))
#define REG8(addr)  (*(volatile uint8_t *)(addr))

#define NWORKERS     4
#define RUN_TICKS    300
#define TIMER_PERIOD 3

uint32_t spin_check_int(uint32_t seed, uint32_t loops);
uint32_t spin_check_fp(uint32_t seed, uint32_t loops);

struct worker {
	uint32_t seed;
	bool fp;
	lx_tick_t first;
	uint32_t calls;
	uint32_t preempted;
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

/* Read by a debugger on boards: magic 0x4C58544B ("LXTK"), status 0 while
 * running, 1 passed, 2 failed, then the failing line and value, and the
 * deepest PFIC nesting (GISR.NESTSTA) seen. */
volatile struct {
	uint32_t magic, status, line, value, nest_max, wakeups, hi_count;
} test_result = {.magic = 0x4C58544Bu};

/* Platform. */

static inline uint32_t mstatus_mie(void)
{
	uint32_t v;

	__asm volatile("csrr %0, mstatus" : "=r"(v));
	return v & 8u;
}

#if defined(LX_PORT_QEMU_VIRT)

#define UART_THR    REG8(0x10000000u)
#define UART_LSR    REG8(0x10000005u)
#define SIFIVE_TEST REG32(0x00100000u)
#define CLINT_MTIME REG32(0x0200BFF8u)
#define MIP_MSIP    (1u << 3)
#define MIP_MTIP    (1u << 7)

static void putc_raw(char c)
{
	while (!(UART_LSR & 0x20))
		;
	UART_THR = (uint8_t)c;
}

static void plat_init(void)
{
	extern char virt_vectors[];

	__asm volatile("csrw mtvec, %0" ::"r"((uintptr_t)virt_vectors | 1));
}

static void plat_exit(bool pass)
{
	SIFIVE_TEST = pass ? 0x5555u : 0x13333u;
}

static uint32_t mip(void)
{
	uint32_t v;

	__asm volatile("csrr %0, mip" : "=r"(v));
	return v;
}

#define TICK_PENDING()   (mip() & MIP_MTIP)
#define SWITCH_PENDING() (mip() & MIP_MSIP)

/* Waits for n tick periods of the timer, whether or not it is masked. */
static void wait_periods(int n)
{
	uint32_t start = CLINT_MTIME;
	uint32_t len = (uint32_t)n * (LXOS_ARCH_SYSTICK_CLOCK_HZ / LXOS_KERNEL_TICK_HZ);

	while (CLINT_MTIME - start < len)
		;
}

#else /* PFIC boards */

#define PFIC_IPR0      REG32(0xE000E020u)
#define PFIC_ITHRESDR  REG32(0xE000E040u)
#define PFIC_GISR      REG32(0xE000E04Cu)
#define PFIC_IENR0     REG32(0xE000E100u)
#define PFIC_IPSR0     REG32(0xE000E200u)
#define PFIC_IPRIOR(n) REG8(0xE000E400u + (n))
#define STK_CNTL       REG32(0xE000F008u)

#define BIT(irq) (1u << (irq))
#define TICK_PENDING()   (PFIC_IPR0 & BIT(12))
#define SWITCH_PENDING() (PFIC_IPR0 & BIT(14))

#if defined(TEST_UART_USART1_PA9)
#define RCC_APB2PCENR REG32(0x40021018u)
#define GPIOA_CFGHR   REG32(0x40010804u)
#define USART1_STATR  REG32(0x40013800u)
#define USART1_DATAR  REG32(0x40013804u)
#define USART1_BRR    REG32(0x40013808u)
#define USART1_CTLR1  REG32(0x4001380Cu)
#endif

static void putc_raw(char c)
{
#if defined(TEST_UART_USART1_PA9)
	while (!(USART1_STATR & 0x80))
		;
	USART1_DATAR = (uint8_t)c;
#else
	(void)c;
#endif
}

static void plat_init(void)
{
#if defined(TEST_UART_USART1_PA9)
	/* HCLK is the SysTick clock (STCLK = 1). */
	RCC_APB2PCENR |= (1u << 2) | (1u << 14);  /* IOPA, USART1 */
	GPIOA_CFGHR = (GPIOA_CFGHR & ~0xF0u) | 0xB0u; /* PA9: AF push-pull, 50 MHz */
	USART1_BRR = (LXOS_ARCH_SYSTICK_CLOCK_HZ + 57600) / 115200;
	USART1_CTLR1 = (1u << 13) | (1u << 3);    /* UE, TE */
#endif
}

static void plat_exit(bool pass)
{
	(void)pass;
}

/* Waits for n wraps of SysTick, whether or not its interrupt is masked. */
static void wait_periods(int n)
{
	uint32_t last = STK_CNTL;

	while (n > 0) {
		uint32_t now = STK_CNTL;
		if (now < last)
			n--;
		last = now;
	}
}

#endif

static void put(const char *s)
{
	while (*s) {
		if (*s == '\n')
			putc_raw('\r');
		putc_raw(*s++);
	}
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
	__asm volatile("csrci mstatus, 8");
	put(pass ? "PASS\n" : "FAIL\n");
	test_result.status = pass ? 1 : 2;
	plat_exit(pass);
	for (;;)
		;
}

static void check_at(bool ok, int line, uint32_t value)
{
	if (ok)
		return;
	test_result.line = (uint32_t)line;
	test_result.value = value;
	put("check failed at line ");
	put_hex((uint32_t)line);
	put(", value ");
	put_hex(value);
	put("\n");
	finish(false);
}

#define CHECK(cond, value) check_at((cond), __LINE__, (uint32_t)(value))

/* Port checks. */

#if LXOS_ARCH_IRQ_LOCK_GLOBAL
#define MASK()      mstatus_mie()
#define UNLOCKED    8u
#define LOCKED_MASK 0u
#else
#define MASK()      PFIC_ITHRESDR
#define UNLOCKED    0u
#define LOCKED_MASK LX_PORT_THRESHOLD
#endif

static void test_lock(void)
{
	CHECK(MASK() == UNLOCKED, MASK());
	CHECK(mstatus_mie(), 0);
	CHECK(!lx_port_in_isr(), 0);

	lx_irq_state_t a = lx_port_irq_lock();
	CHECK(MASK() == LOCKED_MASK, MASK());
	lx_irq_state_t b = lx_port_irq_lock();
	lx_port_irq_unlock(b);
	CHECK(MASK() == LOCKED_MASK, MASK());

	/* The tick and the switch both wait for the unlock. lx_next_thread is
	 * this thread, so the switch only saves and restores it. */
	lx_tick_t t = lx_tick_get();
	wait_periods(2);
	/* QEMU may raise MTIP a little after mtime passes mtimecmp on a busy host. */
	for (int n = 0; !TICK_PENDING() && n < 100; n++)
		wait_periods(1);
	CHECK(lx_tick_get() == t, lx_tick_get() - t);
	CHECK(TICK_PENDING(), 0);
	CHECK(lx_next_thread == lx_cur_thread, 0);
	lx_port_pend_switch();
	CHECK(SWITCH_PENDING(), 0);

	lx_port_irq_unlock(a);
	CHECK(MASK() == UNLOCKED, MASK());
	CHECK(lx_tick_get() != t, 0);
	CHECK(!SWITCH_PENDING(), 0);
}

#if !defined(LX_PORT_QEMU_VIRT)

static volatile uint32_t irq_lo, nest_max;

static void note_nesting(void)
{
	uint32_t nest = PFIC_GISR & 0xFFu;

	if (nest > nest_max)
		nest_max = nest;
}

/* Above the kernel's threshold: no lx_* calls. */
LX_ISR void irq_hi_handler(void)
{
	note_nesting();
	if (!lx_port_in_isr())
		test_result.value = 0xBAD1u;
	test_result.hi_count++;
}

LX_ISR void irq_lo_handler(void)
{
	irq_lo++;
}

/* Kernel level, below SysTick's priority on V4F so that it nests in it. */
LX_ISR void irq_mid_handler(void)
{
	note_nesting();
	PFIC_IPSR0 = BIT(LXOS_IRQ_TEST_HI);
	lx_isr_sem_give(&timer_sem);
}

static void irqs_init(void)
{
	PFIC_IPRIOR(LXOS_IRQ_TEST_HI) = (LXOS_ARCH_IRQ_LOCK_PRIO - 1) << 5;
	PFIC_IPRIOR(LXOS_IRQ_TEST_LO) = LXOS_ARCH_IRQ_LOCK_PRIO << 5;
	PFIC_IPRIOR(LXOS_IRQ_TEST_MID) = 5u << 5;
	PFIC_IENR0 = BIT(LXOS_IRQ_TEST_HI) | BIT(LXOS_IRQ_TEST_LO) | BIT(LXOS_IRQ_TEST_MID);
}

#if !LXOS_ARCH_IRQ_LOCK_GLOBAL
/* TEST_HI is above the threshold and runs inside a critical section;
 * TEST_LO is at it and waits for the unlock. */
static void test_threshold(void)
{
	uint32_t hi = test_result.hi_count;

	lx_irq_state_t s = lx_port_irq_lock();
	PFIC_IPSR0 = BIT(LXOS_IRQ_TEST_HI) | BIT(LXOS_IRQ_TEST_LO);
	for (volatile int i = 0; i < 100; i++)
		;
	CHECK(test_result.hi_count == hi + 1, test_result.hi_count - hi);
	CHECK(irq_lo == 0, irq_lo);
	lx_port_irq_unlock(s);
	for (volatile int i = 0; i < 100; i++)
		;
	CHECK(irq_lo == 1, irq_lo);

	/* Inside a stricter threshold the lock keeps it. */
	uint32_t strict = (LXOS_ARCH_IRQ_LOCK_PRIO - 1) << 5;
	PFIC_ITHRESDR = strict;
	s = lx_port_irq_lock();
	CHECK(PFIC_ITHRESDR == strict, PFIC_ITHRESDR);
	lx_port_irq_unlock(s);
	CHECK(PFIC_ITHRESDR == strict, PFIC_ITHRESDR);
	PFIC_ITHRESDR = 0;
}
#endif

#endif

/* Threads. */

static void timer_fn(struct lx_timer *t, void *arg)
{
	(void)t;
	(void)arg;
	CHECK(lx_port_in_isr(), 0);
#if defined(LX_PORT_QEMU_VIRT)
	lx_isr_sem_give(&timer_sem);
#else
	PFIC_IPSR0 = BIT(LXOS_IRQ_TEST_MID);
#endif
}

void ctl_entry(void *arg)
{
	(void)arg;
	test_lock();
#if !defined(LX_PORT_QEMU_VIRT)
	irqs_init();
#if !LXOS_ARCH_IRQ_LOCK_GLOBAL
	test_threshold();
#endif
#endif

	CHECK(lx_sem_init(&timer_sem, 0, UINT32_MAX) == LX_OK, 0);
	CHECK(lx_sem_init(&done_sem, 0, NWORKERS) == LX_OK, 0);
	CHECK(lx_timer_init(&timer, timer_fn, NULL) == LX_OK, 0);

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

	test_result.wakeups = wakeups;
	put("ticks ");
	put_hex(elapsed);
	put(", timer wakeups ");
	put_hex(wakeups);
	put("\n");
	CHECK(elapsed >= RUN_TICKS && elapsed < RUN_TICKS + 20, elapsed);
	CHECK(wakeups + 1 >= elapsed / TIMER_PERIOD && wakeups <= elapsed / TIMER_PERIOD, wakeups);
	for (int i = 0; i < NWORKERS; i++) {
		struct worker *w = &workers[i];
		put("worker ");
		put_hex((uint32_t)i);
		put(": checks ");
		put_hex(w->calls);
		put(", preempted ");
		put_hex(w->preempted);
		put("\n");
		CHECK(w->calls > 0 && lx_tick_before(w->first, start + RUN_TICKS / 4), w->first - start);
		CHECK(w->preempted >= 5, w->preempted);
	}
#if !defined(LX_PORT_QEMU_VIRT)
	test_result.nest_max = nest_max;
	put("TEST_HI runs ");
	put_hex(test_result.hi_count);
	put(", deepest nesting (GISR.NESTSTA) ");
	put_hex(nest_max);
	put("\n");
	CHECK(test_result.value != 0xBAD1u, 0);
	CHECK(test_result.hi_count >= wakeups, test_result.hi_count);
#endif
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
#if defined(__riscv_flen)
		r = w->fp ? spin_check_fp(w->seed, 200) : spin_check_int(w->seed, 200);
#else
		r = spin_check_int(w->seed, 200);
#endif
		CHECK(r == 0, r);
		w->calls++;
		if (ctl_wakeups != seen)
			w->preempted++;
	}
	lx_sem_give(&done_sem);
}

int main(void)
{
	plat_init();
	put("lxos qingke-v4 test");
#if LXOS_ARCH_HPE
	put(", HPE");
#endif
#if LXOS_ARCH_IRQ_LOCK_GLOBAL
	put(", global lock");
#else
	put(", PFIC threshold lock");
#endif
#if defined(__riscv_flen)
	put(", FPU");
#endif
	put("\n");
	CHECK(!lx_port_in_isr(), 0);
	lx_kernel_start();
}

/* Faults: these replace the generated table's weak aliases on boards and are
 * reached through test/virt_vectors.S on QEMU. */

__attribute__((noreturn)) void lx_test_fault(void)
{
	uint32_t cause, epc, tval;

	__asm volatile("csrr %0, mcause\n"
		       "csrr %1, mepc\n"
		       "csrr %2, mtval" : "=r"(cause), "=r"(epc), "=r"(tval));
	put("unexpected trap, mcause ");
	put_hex(cause);
	put(", mepc ");
	put_hex(epc);
	put(", mtval ");
	put_hex(tval);
	put("\n");
	test_result.line = 0xFFFFFFFFu;
	test_result.value = cause;
	finish(false);
}

#if !defined(LX_PORT_QEMU_VIRT)
#define FAULT(name) __attribute__((noreturn, alias("lx_test_fault"))) void name(void)
FAULT(NMI_Handler);
FAULT(HardFault_Handler);
FAULT(Ecall_M_Mode_Handler);
FAULT(Ecall_U_Mode_Handler);
FAULT(Break_Point_Handler);
#endif
