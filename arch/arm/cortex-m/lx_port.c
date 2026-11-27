/* Cortex-M port of lxos: PendSV context switch, SysTick tick, and BASEPRI
 * (ARMv7-M) or PRIMASK (ARMv6-M) critical sections.
 *
 * Threads run in thread mode on PSP, privileged. Handlers and the code before
 * lx_port_start_first() use MSP. A switched-out thread's stack holds, from
 * its saved sp upwards:
 *
 *   r4-r11 [EXC_RETURN] [s16-s31] | hardware frame: r0-r3 r12 lr pc xPSR [s0-s15 FPSCR]
 *
 * EXC_RETURN and the bracketed FPU registers are only present on cores with an
 * FPU (__ARM_FP). s16-s31 are saved only when the thread has used the FPU
 * (EXC_RETURN bit 4 clear); the hardware stacks s0-s15 lazily. */
#include "lxos/port.h"

/* The SysTick input clock, normally the CPU clock. The generator writes it
 * from the board's clock tree. */
#ifndef LXOS_ARCH_SYSTICK_CLOCK_HZ
#error "lxos_config.h must define LXOS_ARCH_SYSTICK_CLOCK_HZ for the Cortex-M port"
#endif

/* SysTick counts down a 24-bit reload value, so the tick period must be
 * 1 to 2^24 input clocks. */
#if LXOS_ARCH_SYSTICK_CLOCK_HZ / LXOS_KERNEL_TICK_HZ < 1
#error "kernel.tick_hz is above arch.systick_clock_hz"
#elif LXOS_ARCH_SYSTICK_CLOCK_HZ / LXOS_KERNEL_TICK_HZ - 1 > 0xFFFFFF
#error "kernel.tick_hz is too low for arch.systick_clock_hz: the SysTick reload value exceeds 24 bits"
#endif

#define REG32(addr) (*(volatile uint32_t *)(addr))

#define SCB_ICSR  REG32(0xE000ED04u)
#define SCB_SHPR3 REG32(0xE000ED20u)
#define SYST_CSR  REG32(0xE000E010u)
#define SYST_RVR  REG32(0xE000E014u)
#define SYST_CVR  REG32(0xE000E018u)

#define ICSR_PENDSVSET (1u << 28)
#define SHPR3_PENDSV_LOWEST  0x00FF0000u
#define SHPR3_SYSTICK_LOWEST 0xFF000000u
#define SYST_CSR_ENABLE_TICKINT_CPU 7u

/* Thread-mode EXC_RETURN: return to thread mode on PSP with a basic frame. */
#define EXC_RETURN_THREAD_PSP 0xFFFFFFFDu

#if LX_PORT_ARMV7M

lx_irq_state_t lx_port_irq_lock(void)
{
	uint32_t old;

	/* BASEPRI_MAX only raises the mask, so nested locks never lower it. */
	__asm volatile("mrs %0, basepri\n"
		       "msr basepri_max, %1\n"
		       "isb"
		       : "=&r"(old)
		       : "r"(LX_PORT_BASEPRI)
		       : "memory");
	return old;
}

void lx_port_irq_unlock(lx_irq_state_t state)
{
	__asm volatile("msr basepri, %0\n"
		       "isb" ::"r"(state)
		       : "memory");
}

#else /* ARMv6-M */

lx_irq_state_t lx_port_irq_lock(void)
{
	uint32_t old;

	__asm volatile("mrs %0, primask\n"
		       "cpsid i"
		       : "=r"(old)::"memory");
	return old;
}

void lx_port_irq_unlock(lx_irq_state_t state)
{
	__asm volatile("msr primask, %0\n"
		       "isb" ::"r"(state)
		       : "memory");
}

#endif

void *lx_port_stack_init(void *stack_top, lx_thread_entry_t entry, void *arg,
			 void (*thread_exit)(void))
{
	uint32_t *sp = (uint32_t *)((uintptr_t)stack_top & ~(uintptr_t)(LX_PORT_STACK_ALIGN - 1));

	/* PendSV resets to priority 0, which BASEPRI cannot mask. The kernel
	 * creates a thread before it can pend a switch, so give PendSV the
	 * lowest priority here: a switch pended before lx_port_start_first()
	 * then waits for it. */
	SCB_SHPR3 |= SHPR3_PENDSV_LOWEST;

	/* Hardware frame, popped by the exception return. */
	*--sp = 1u << 24;                           /* xPSR: Thumb bit. */
	*--sp = (uint32_t)(uintptr_t)entry & ~1u;   /* pc */
	*--sp = (uint32_t)(uintptr_t)thread_exit;   /* lr */
	*--sp = 0;                                  /* r12 */
	*--sp = 0;                                  /* r3 */
	*--sp = 0;                                  /* r2 */
	*--sp = 0;                                  /* r1 */
	*--sp = (uint32_t)(uintptr_t)arg;           /* r0 */

	/* Software frame, popped by PendSV_Handler. */
#if defined(__ARM_FP)
	*--sp = EXC_RETURN_THREAD_PSP;
#endif
	for (int i = 0; i < 8; i++)
		*--sp = 0;                          /* r11 .. r4 */
	return sp;
}

void lx_port_pend_switch(void)
{
	SCB_ICSR = ICSR_PENDSVSET;
	/* From a thread with interrupts unmasked, switch before returning. */
	__asm volatile("dsb\n"
		       "isb" ::: "memory");
}

bool lx_port_in_isr(void)
{
	uint32_t ipsr;

	__asm volatile("mrs %0, ipsr" : "=r"(ipsr));
	return ipsr != 0;
}

/* The kernel passes LXOS_KERNEL_TICK_HZ, which the checks above cover. */
void lx_port_tick_init(uint32_t hz)
{
	SYST_CSR = 0;
	SYST_RVR = LXOS_ARCH_SYSTICK_CLOCK_HZ / hz - 1;
	SYST_CVR = 0;
	SCB_SHPR3 |= SHPR3_SYSTICK_LOWEST;
	SYST_CSR = SYST_CSR_ENABLE_TICKINT_CPU;
}

void lx_port_idle(void)
{
	__asm volatile("wfi");
}

void SysTick_Handler(void)
{
	lx_kernel_tick();
}

/* PSP is 0 only between lx_port_start_first() and the first switch, which
 * therefore saves nothing. The kernel calls this with the irq lock held; it
 * returns the CPU to thread mode with every interrupt enabled. */
__attribute__((noreturn)) void lx_port_start_first(void)
{
	__asm volatile(
		"movs r0, #0\n"
		"msr psp, r0\n"
		/* CONTROL = 0: clear FPCA so PendSV does not reserve FPU space on
		 * MSP that a later lazy save could write to. */
		"msr control, r0\n"
		"isb\n"
#if LX_PORT_ARMV7M
		/* The startup code's stack is not needed any more: reset MSP to
		 * the initial value in the vector table. */
		"ldr r1, =0xE000ED08\n"
		"ldr r1, [r1]\n"
		"ldr r1, [r1]\n"
		"msr msp, r1\n"
		"msr basepri, r0\n"
#endif
		"ldr r0, =0xE000ED04\n"
		"ldr r1, =0x10000000\n"
		"str r1, [r0]\n"
		"dsb\n"
		"cpsie i\n"
		"isb\n"
		"1: b 1b\n"
		".ltorg\n" ::: "r0", "r1", "memory");
	__builtin_unreachable();
}

#if LX_PORT_ARMV7M

__attribute__((naked)) void PendSV_Handler(void)
{
	__asm volatile(
		"mrs r0, psp\n"
		"cbz r0, 1f\n"
		"ldr r3, =lx_cur_thread\n"
		"ldr r2, [r3]\n"
#if defined(__ARM_FP)
		"tst lr, #0x10\n"
		"it eq\n"
		"vstmdbeq r0!, {s16-s31}\n"
		"stmdb r0!, {r4-r11, lr}\n"
#else
		"stmdb r0!, {r4-r11}\n"
#endif
		"str r0, [r2]\n"
		"1:\n"
		/* lx_cur_thread = lx_next_thread, read once: a kernel-level ISR
		 * that changes lx_next_thread now pends PendSV again. */
		"ldr r3, =lx_cur_thread\n"
		"ldr r1, =lx_next_thread\n"
		"ldr r2, [r1]\n"
		"str r2, [r3]\n"
		"ldr r0, [r2]\n"
#if defined(__ARM_FP)
		"ldmia r0!, {r4-r11, lr}\n"
		"tst lr, #0x10\n"
		"it eq\n"
		"vldmiaeq r0!, {s16-s31}\n"
#else
		"ldmia r0!, {r4-r11}\n"
		"mvn lr, #2\n" /* EXC_RETURN_THREAD_PSP */
#endif
		"msr psp, r0\n"
		"bx lr\n"
		".ltorg\n");
}

#else /* ARMv6-M: stm/ldm reach only r0-r7. */

/* GCC passes Thumb-1 inline assembly in divided syntax unless built with
 * -masm-syntax-unified; switch to unified syntax and back. */
#if defined(__ARM_ASM_SYNTAX_UNIFIED__)
#define ASM_SYNTAX_RESTORE ""
#else
#define ASM_SYNTAX_RESTORE ".syntax divided\n"
#endif

__attribute__((naked)) void PendSV_Handler(void)
{
	__asm volatile(
		".syntax unified\n"
		"mrs r0, psp\n"
		"cmp r0, #0\n"
		"beq 1f\n"
		"ldr r3, =lx_cur_thread\n"
		"ldr r2, [r3]\n"
		"subs r0, #32\n"
		"str r0, [r2]\n"
		"stmia r0!, {r4-r7}\n"
		"mov r4, r8\n"
		"mov r5, r9\n"
		"mov r6, r10\n"
		"mov r7, r11\n"
		"stmia r0!, {r4-r7}\n"
		"1:\n"
		"ldr r3, =lx_cur_thread\n"
		"ldr r1, =lx_next_thread\n"
		"ldr r2, [r1]\n"
		"str r2, [r3]\n"
		"ldr r0, [r2]\n"
		"adds r0, #16\n"
		"ldmia r0!, {r4-r7}\n"
		"mov r8, r4\n"
		"mov r9, r5\n"
		"mov r10, r6\n"
		"mov r11, r7\n"
		"msr psp, r0\n"
		"subs r0, #32\n"
		"ldmia r0!, {r4-r7}\n"
		"ldr r0, =0xFFFFFFFD\n"
		"bx r0\n"
		".ltorg\n"
		ASM_SYNTAX_RESTORE);
}

#endif
