/* QingKe V4 port of lxos: software-interrupt context switch (SW_Handler in
 * lx_switch.S), SysTick tick, and PFIC threshold or mstatus.MIE critical
 * sections. Threads and handlers run in machine mode; handlers run on the
 * interrupted thread's stack.
 *
 * Builds with LX_PORT_QEMU_VIRT defined run on QEMU's virt machine for the
 * port tests: the CLINT software interrupt and timer stand in for the PFIC
 * software interrupt and SysTick, and critical sections are global. */
#include "lxos/port.h"
#include "lx_frame.h"

#ifndef LXOS_ARCH_SYSTICK_CLOCK_HZ
#error "lxos_config.h must define LXOS_ARCH_SYSTICK_CLOCK_HZ for the QingKe V4 port"
#endif

#define REG32(addr) (*(volatile uint32_t *)(addr))
#define REG8(addr)  (*(volatile uint8_t *)(addr))

#define MSTATUS_MIE 0x8u

#if defined(LX_PORT_QEMU_VIRT)

#define CLINT_MSIP     REG32(0x02000000u)
#define CLINT_MTIMECMP REG32(0x02004000u)
#define CLINT_MTIMECMPH REG32(0x02004004u)
#define CLINT_MTIME    REG32(0x0200BFF8u)
#define MIE_MSIE       (1u << 3)
#define MIE_MTIE       (1u << 7)

static uint32_t virt_tick_period;
static volatile uint32_t virt_isr_nest;

#define SW_PENDING() (CLINT_MSIP != 0)

#else

#define PFIC_IPR0     REG32(0xE000E020u) /* Pending status, IRQ 0-31. */
#define PFIC_ITHRESDR REG32(0xE000E040u)
#define PFIC_GISR     REG32(0xE000E04Cu)
#define PFIC_IENR0    REG32(0xE000E100u)
#define PFIC_IPSR0    REG32(0xE000E200u)
#define PFIC_IPRIOR(n) REG8(0xE000E400u + (n))

#define STK_CTLR REG32(0xE000F000u)
#define STK_SR   REG32(0xE000F004u)
#define STK_CNTL REG32(0xE000F008u)
#define STK_CNTH REG32(0xE000F00Cu)
#define STK_CMPL REG32(0xE000F010u)
#define STK_CMPH REG32(0xE000F014u)

/* STE | STIE | STCLK (HCLK) | STRE (count up to CMP, then restart at 0). */
#define STK_CTLR_START 0xFu

#define IRQ_SYSTICK 12
#define IRQ_SW      14
#define GISR_GACTSTA (1u << 8)
#define PRIO_LOWEST  0xE0u

#define SW_PENDING() ((PFIC_IPR0 & (1u << IRQ_SW)) != 0)

#if LXOS_ARCH_SYSTICK_CLOCK_HZ / LXOS_KERNEL_TICK_HZ < 2
#error "arch.systick_clock_hz is too low for kernel.tick_hz"
#endif

#endif

void SW_Handler(void);

bool lx_port_in_isr(void)
{
#if defined(LX_PORT_QEMU_VIRT)
	return virt_isr_nest != 0;
#else
	return (PFIC_GISR & GISR_GACTSTA) != 0;
#endif
}

/* The kernel pends the switch with the lock held and expects it to have run
 * when the unlock that ends the thread's critical section returns, for
 * example before a blocked thread reads its wait result. The PFIC takes a
 * pending interrupt a few cycles after it is unmasked, so a thread waits for
 * the pending bit to clear. In an ISR the switch waits for the ISR to end. */
static inline void wait_switch(void)
{
	if (SW_PENDING() && !lx_port_in_isr())
		while (SW_PENDING())
			;
}

#if LXOS_ARCH_IRQ_LOCK_GLOBAL

lx_irq_state_t lx_port_irq_lock(void)
{
	uint32_t old;

	__asm volatile("csrrci %0, mstatus, %1" : "=r"(old) : "i"(MSTATUS_MIE) : "memory");
	return old & MSTATUS_MIE;
}

void lx_port_irq_unlock(lx_irq_state_t state)
{
	if (state) {
		__asm volatile("csrs mstatus, %0" ::"r"(state) : "memory");
		wait_switch();
	}
}

#else

/* PFIC_ITHRESDR blocks interrupts whose priority is the threshold or lower
 * (a larger number); 0 turns it off. Locking only ever lowers a non-zero
 * value, so nested locks keep the stricter one. The read after the write
 * waits for the PFIC to take it. */
lx_irq_state_t lx_port_irq_lock(void)
{
	uint32_t old = PFIC_ITHRESDR;

	if (old == 0 || old > LX_PORT_THRESHOLD) {
		PFIC_ITHRESDR = LX_PORT_THRESHOLD;
		(void)PFIC_ITHRESDR;
	}
	__asm volatile("" ::: "memory");
	return old;
}

void lx_port_irq_unlock(lx_irq_state_t state)
{
	__asm volatile("" ::: "memory");
	PFIC_ITHRESDR = state;
	(void)PFIC_ITHRESDR;
	if (state == 0)
		wait_switch();
}

#endif

void *lx_port_stack_init(void *stack_top, lx_thread_entry_t entry, void *arg,
			 void (*thread_exit)(void))
{
	uint32_t *sp = (uint32_t *)((uintptr_t)stack_top & ~(uintptr_t)(LX_PORT_STACK_ALIGN - 1));

	/* SW_Handler pops this frame; every register not set here starts at 0,
	 * and fcsr 0 is round-to-nearest with no flags. */
	sp -= LX_FRAME_WORDS;
	for (int i = 0; i < LX_FRAME_WORDS; i++)
		sp[i] = 0;
	sp[LX_FRAME_MEPC] = (uint32_t)(uintptr_t)entry;
	sp[LX_FRAME_RA] = (uint32_t)(uintptr_t)thread_exit;
	sp[LX_FRAME_X(10)] = (uint32_t)(uintptr_t)arg; /* a0 */
	return sp;
}

void lx_port_pend_switch(void)
{
#if defined(LX_PORT_QEMU_VIRT)
	CLINT_MSIP = 1;
#else
	PFIC_IPSR0 = 1u << IRQ_SW;
#endif
}

void lx_port_tick_init(uint32_t hz)
{
#if defined(LX_PORT_QEMU_VIRT)
	virt_tick_period = LXOS_ARCH_SYSTICK_CLOCK_HZ / hz;
	CLINT_MTIMECMPH = 0xFFFFFFFFu;
	CLINT_MTIMECMP = CLINT_MTIME + virt_tick_period;
	CLINT_MTIMECMPH = 0;
	__asm volatile("csrs mie, %0" ::"r"(MIE_MSIE | MIE_MTIE));
#else
	STK_CTLR = 0;
	STK_SR = 0;
	STK_CNTL = 0;
	STK_CNTH = 0;
	STK_CMPL = LXOS_ARCH_SYSTICK_CLOCK_HZ / hz - 1;
	STK_CMPH = 0;
	PFIC_IPRIOR(IRQ_SYSTICK) = PRIO_LOWEST;
	PFIC_IENR0 = 1u << IRQ_SYSTICK;
	STK_CTLR = STK_CTLR_START;
#endif
}

void lx_port_idle(void)
{
	__asm volatile("wfi");
}

#if defined(LX_PORT_QEMU_VIRT)

/* Machine timer interrupt; the QEMU test's vector table points at it. Only
 * this kernel-level ISR exists, so a counter tells lx_port_in_isr(). */
LX_ISR void lx_port_virt_timer(void)
{
	virt_isr_nest++;
	CLINT_MTIMECMP += virt_tick_period;
	lx_kernel_tick();
	virt_isr_nest--;
}

#else

LX_ISR void SysTick_Handler(void)
{
	STK_SR = 0;
	lx_kernel_tick();
}

#endif

/* The kernel calls this with the lock held. SW_Handler saves the caller on
 * its current stack, which lx_cur_thread == NULL tells it to discard, and
 * returns to lx_next_thread with interrupts enabled. */
__attribute__((noreturn)) void lx_port_start_first(void)
{
#if !defined(LX_PORT_QEMU_VIRT)
	PFIC_IPRIOR(IRQ_SW) = PRIO_LOWEST;
	PFIC_IENR0 = 1u << IRQ_SW;
#endif
	lx_port_pend_switch();
#if !LXOS_ARCH_IRQ_LOCK_GLOBAL
	PFIC_ITHRESDR = 0;
#endif
	__asm volatile("csrs mstatus, %0" ::"r"(MSTATUS_MIE) : "memory");
	for (;;)
		;
}
