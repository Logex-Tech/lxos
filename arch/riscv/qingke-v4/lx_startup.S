/* Reset for QingKe V4. Slot 0 of the PFIC vector table is the jump below, in
 * .lx_reset; lxos_gen.c puts slots 1 and up in .vectors right after it, and
 * mtvec points at the jump with MODE 3 (absolute handler addresses, entry at
 * IRQn * 4). Reset_Handler sets up the core, initializes .data and .bss,
 * and calls main() in machine mode with interrupts masked. */
#include "lx_port_arch.h"

/* INTSYSCR (CSR 0x804): HWSTKEN with HPE, INESTEN, and PMTCFG = 8 levels on
 * V4F (V4B and V4C have 2 fixed levels and ignore it). HWSTKOVEN stays 0:
 * an interrupt that would need a fourth HPE level waits instead.
 *
 * With the global lock, nesting is off: the PFIC nests interrupts without
 * regard to mstatus.MIE, so masking MIE inside a handler could not keep a
 * kernel-level interrupt out. Handlers then never nest, and threads lock
 * with MIE. */
#if LXOS_ARCH_IRQ_LOCK_GLOBAL
#define INTSYSCR_NEST 0x00
#else
#define INTSYSCR_NEST 0x0E
#endif
#if LXOS_ARCH_HPE
#define INTSYSCR_INIT (INTSYSCR_NEST | 0x01)
#else
#define INTSYSCR_INIT INTSYSCR_NEST
#endif

/* mstatus: MPP = machine; FS = dirty on FPU builds, so f registers work. */
#if defined(__riscv_flen)
#define MSTATUS_INIT 0x7800
#else
#define MSTATUS_INIT 0x1800
#endif

	.section .lx_reset, "ax", @progbits
	.option push
	.option norvc
	.global lx_reset_jump
lx_reset_jump:
	j Reset_Handler
	.option pop

	.section .text.Reset_Handler, "ax", @progbits
	.global Reset_Handler
	.type Reset_Handler, @function
	.align 2
Reset_Handler:
	.option push
	.option norelax
	la gp, __global_pointer$
	.option pop
	la sp, __lx_main_stack_top
#if !defined(LX_PORT_QEMU_VIRT)
	li t0, 0x1F
	csrw 0xBC0, t0          /* corecfgr: the value of WCH's startup files. */
	li t0, INTSYSCR_INIT
	csrw 0x804, t0
#endif
	li t0, MSTATUS_INIT
	csrw mstatus, t0
	la t0, lx_reset_jump
	ori t0, t0, 3
	csrw mtvec, t0

	la a0, __lx_data_load
	la a1, __lx_data_start
	la a2, __lx_data_end
1:	bgeu a1, a2, 2f
	lw t0, 0(a0)
	sw t0, 0(a1)
	addi a0, a0, 4
	addi a1, a1, 4
	j 1b
2:	la a1, __lx_bss_start
	la a2, __lx_bss_end
3:	bgeu a1, a2, 4f
	sw zero, 0(a1)
	addi a1, a1, 4
	j 3b
4:	call main
5:	j 5b
	.size Reset_Handler, . - Reset_Handler
