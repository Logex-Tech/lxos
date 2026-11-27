/* SW_Handler: the context switch, run by the software interrupt (PFIC IRQ
 * 14) that lx_port_pend_switch() pends. It has the lowest priority, so it
 * only runs on the way back to a thread, and it is naked: the frame layout
 * is in lx_frame.h.
 *
 * With HPE, interrupt entry has pushed x1, x5-x7, x10-x17 and x28-x31 of the
 * interrupted thread to the internal stack, and a plain mret would pop them
 * back over the next thread's registers. Setting INTSYSCR.GIHWSTKNEN
 * (CSR 0x804, bit 5) masks every interrupt and makes the next mret skip that
 * pop; the hardware clears the bit at the mret. The registers still hold the
 * thread's values at entry, so the save below is the same with and without
 * HPE. Without HPE the bit only masks interrupts, which the PFIC would
 * otherwise nest here. QEMU virt builds need nothing: trap entry clears
 * mstatus.MIE and the mret sets it again.
 *
 * Interrupts may arrive before the mask takes effect, so sp moves below the
 * frame before anything is stored. lx_cur_thread is NULL only for the first
 * switch from lx_port_start_first(): that save lands on the main stack,
 * which is not used again. */
#include "lx_port_arch.h"
#include "lx_frame.h"

#define INTSYSCR_GIHWSTKNEN 0x20
#define PFIC_IPRR0          0xE000E280 /* Pending clear, IRQ 0-31. */
#define IRQ_SW              14
#define CLINT_MSIP          0x02000000 /* QEMU virt test builds. */

	.section .text.SW_Handler, "ax", @progbits
	.global SW_Handler
	.type SW_Handler, @function
	.align 2
SW_Handler:
	addi sp, sp, -LX_FRAME_SIZE
	sw t0, LX_FRAME_X(5) * 4(sp)
#if !defined(LX_PORT_QEMU_VIRT)
	li t0, INTSYSCR_GIHWSTKNEN
	csrs 0x804, t0
#endif
	sw ra, LX_FRAME_RA * 4(sp)
	.irp n, 6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
	sw x\n, (\n - 3) * 4(sp)
	.endr
	csrr t0, mepc
	sw t0, LX_FRAME_MEPC * 4(sp)
#if defined(__riscv_flen)
	.irp n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
	fsw f\n, (32 + \n) * 4(sp)
	.endr
	frcsr t0
	sw t0, LX_FRAME_FCSR * 4(sp)
#endif

	/* Clear the pending bit before reading lx_next_thread: a switch that
	 * an ISR pends from here on is not lost. */
#if defined(LX_PORT_QEMU_VIRT)
	li t0, CLINT_MSIP
	sw zero, 0(t0)
#else
	li t0, PFIC_IPRR0
	li t1, 1 << IRQ_SW
	sw t1, 0(t0)
#endif

	la t0, lx_cur_thread
	lw t1, 0(t0)
	beqz t1, 1f
	sw sp, 0(t1)            /* lx_thread.sp is at offset 0. */
1:
	la t1, lx_next_thread
	lw t1, 0(t1)
	sw t1, 0(t0)            /* lx_cur_thread = lx_next_thread */
	lw sp, 0(t1)

	lw t0, LX_FRAME_MEPC * 4(sp)
	csrw mepc, t0
#if defined(__riscv_flen)
	lw t0, LX_FRAME_FCSR * 4(sp)
	fscsr t0
	.irp n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
	flw f\n, (32 + \n) * 4(sp)
	.endr
#endif
	lw ra, LX_FRAME_RA * 4(sp)
	.irp n, 6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
	lw x\n, (\n - 3) * 4(sp)
	.endr
	lw t0, LX_FRAME_X(5) * 4(sp)
	addi sp, sp, LX_FRAME_SIZE
	mret
	.size SW_Handler, . - SW_Handler
