/* The interface between the portable kernel and an architecture port.
 *
 * Each port lives in its arch directory (for example arch/riscv/qingke-v4/),
 * next to its arch-layer YAML, implements the lx_port_* functions below, and
 * provides lx_port_arch.h on the include path. Ports never include kernel/src
 * headers, and the kernel never includes vendor headers.
 *
 * Context switches are always deferred: the kernel sets lx_next_thread and
 * calls lx_port_pend_switch(), which pends the lowest-priority switch
 * interrupt (PendSV on Cortex-M, the software interrupt on QingKe). The switch
 * handler runs after every other ISR has returned, saves the current context
 * to lx_cur_thread->sp, sets lx_cur_thread = lx_next_thread, and restores it.
 * lx_isr_* functions therefore need no ISR entry or exit hooks. */
#ifndef LXOS_PORT_H
#define LXOS_PORT_H

#include "lxos/thread.h"

/* Provided by the port. Defines:
 *   LX_PORT_STACK_ALIGN  required stack pointer alignment in bytes.
 *   LX_ISR               attribute for C interrupt handlers. On QingKe it is
 *                        interrupt("WCH-Interrupt-fast") when HPE is on (WCH
 *                        GCC) and interrupt otherwise; declare every ISR with
 *                        it so a standard GCC never builds an ISR that returns
 *                        with ret. */
#include "lx_port_arch.h"

#ifndef LX_PORT_STACK_ALIGN
#error "lx_port_arch.h must define LX_PORT_STACK_ALIGN"
#endif
#ifndef LX_ISR
#error "lx_port_arch.h must define LX_ISR"
#endif

/* Interrupt mask state returned by lx_port_irq_lock(). */
typedef uintptr_t lx_irq_state_t;

/* Enters a critical section and returns the previous state; calls nest.
 *
 * Where the hardware has a priority threshold (BASEPRI on Cortex-M3 and up,
 * the PFIC threshold on QingKe) the lock masks only interrupts at or below
 * the kernel's threshold. Interrupts above it are never delayed by the kernel
 * and must not call any lx_* or lx_isr_* function. Masking all interrupts
 * instead is a later option (LXOS_ARCH_IRQ_LOCK_GLOBAL) and the only mode on
 * Cortex-M0+. */
lx_irq_state_t lx_port_irq_lock(void);
void lx_port_irq_unlock(lx_irq_state_t state);

/* Builds the first frame on a new thread's stack so that the switch handler
 * starts entry(arg) with interrupts enabled, and entry's return calls
 * thread_exit. stack_top is one past the highest byte; returns the new sp. */
void *lx_port_stack_init(void *stack_top, lx_thread_entry_t entry, void *arg,
			 void (*thread_exit)(void));

/* Starts lx_next_thread without saving the caller's context. */
__attribute__((noreturn)) void lx_port_start_first(void);

/* Pends the switch interrupt. Safe from threads and ISRs. */
void lx_port_pend_switch(void);

/* True while running in any interrupt or exception handler. */
bool lx_port_in_isr(void);

/* Starts a periodic interrupt at hz that calls lx_kernel_tick(). */
void lx_port_tick_init(uint32_t hz);

/* Called by the idle thread in a loop; typically wfi. */
void lx_port_idle(void);

/* Provided by the kernel for the port. */
extern struct lx_thread *volatile lx_cur_thread;
extern struct lx_thread *volatile lx_next_thread;

/* Called by the port's tick ISR once per tick. */
void lx_kernel_tick(void);

#endif
