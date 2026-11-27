/* QingKe V4 port: V4B, V4C (rv32imac) and V4F (rv32imafc), as in CH32V20x,
 * CH32V30x and CH32X035. See README.md in this directory. Also included by
 * the port's assembly files, so it holds macros only. */
#ifndef LX_PORT_ARCH_H
#define LX_PORT_ARCH_H

#include "lxos_config.h"

/* The RISC-V psABI keeps sp 16-byte aligned. */
#define LX_PORT_STACK_ALIGN 16

#if defined(__riscv_flen) && __riscv_flen != 32
#error "the QingKe V4 port supports single-precision FPUs only (rv32imafc)"
#endif

/* Architecture options. The generator writes them from the arch, soc and
 * board layers (arch/schema.yaml); these defaults apply when no layer sets
 * them. */

/* Hardware prologue/epilogue: interrupt entry pushes x1, x5-x7, x10-x17 and
 * x28-x31 to an internal stack and mret pops them, so ISRs built with
 * interrupt("WCH-Interrupt-fast") skip saving them. Only WCH GCC has that
 * attribute; its -march _xw extension defines __riscv_xw. Unset, HPE
 * follows the compiler. */
#ifndef LXOS_ARCH_HPE
#if defined(__riscv_xw)
#define LXOS_ARCH_HPE 1
#else
#define LXOS_ARCH_HPE 0
#endif
#endif

#if LXOS_ARCH_HPE && !defined(__riscv_xw)
#error "arch.hpe needs WCH GCC with _xw in -march; set arch.hpe: false for other compilers"
#endif

#if LXOS_ARCH_HPE
#define LX_ISR __attribute__((interrupt("WCH-Interrupt-fast")))
#else
#define LX_ISR __attribute__((interrupt))
#endif

/* lx_port_irq_lock() masks every interrupt (mstatus.MIE) instead of using
 * the PFIC threshold. */
#ifndef LXOS_ARCH_IRQ_LOCK_GLOBAL
#define LXOS_ARCH_IRQ_LOCK_GLOBAL 0
#endif

/* lx_port_irq_lock() masks interrupts whose PFIC priority number (bits [7:5]
 * of PFIC_IPRIORx, 0 .. 7, 0 highest) is this value or larger. Interrupts
 * with a smaller number are never delayed by the kernel and must not call
 * any lx_* function. */
#ifndef LXOS_ARCH_IRQ_LOCK_PRIO
#define LXOS_ARCH_IRQ_LOCK_PRIO 4
#endif

#if !LXOS_ARCH_IRQ_LOCK_GLOBAL && (LXOS_ARCH_IRQ_LOCK_PRIO < 1 || LXOS_ARCH_IRQ_LOCK_PRIO > 7)
#error "arch.irq_lock_prio must be between 1 and 7 on QingKe V4"
#endif

/* The value written to PFIC_ITHRESDR by lx_port_irq_lock(). */
#define LX_PORT_THRESHOLD (LXOS_ARCH_IRQ_LOCK_PRIO << 5)

/* Saving the FPU registers only for threads that used the FPU
 * (mstatus.FS) is a later option; the port always saves them. */
#if defined(LXOS_ARCH_FPU_LAZY) && LXOS_ARCH_FPU_LAZY
#error "LXOS_ARCH_FPU_LAZY is not implemented yet"
#endif

/* Test builds for QEMU virt (LX_PORT_QEMU_VIRT) replace the PFIC and the
 * SysTick with the CLINT, which has no threshold. */
#if defined(LX_PORT_QEMU_VIRT) && (!LXOS_ARCH_IRQ_LOCK_GLOBAL || LXOS_ARCH_HPE)
#error "QEMU virt builds need arch.irq_lock_global: true and no HPE"
#endif

#endif
