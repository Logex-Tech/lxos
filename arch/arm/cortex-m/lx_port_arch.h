/* Cortex-M port: ARMv7-M and ARMv7E-M (M3, M4, M4F, M7) and ARMv6-M (M0, M0+).
 * The core comes from the compiler flags (-mcpu, -mfloat-abi), not from a
 * macro of our own. See README.md in this directory. */
#ifndef LX_PORT_ARCH_H
#define LX_PORT_ARCH_H

#include "lxos_config.h"

/* AAPCS requires 8-byte stack alignment at public interfaces. */
#define LX_PORT_STACK_ALIGN 8

/* Cortex-M handlers are ordinary AAPCS functions; the hardware saves the
 * caller-saved registers. */
#define LX_ISR

#if defined(__ARM_ARCH_7M__) || defined(__ARM_ARCH_7EM__)
#define LX_PORT_ARMV7M 1
#elif defined(__ARM_ARCH_6M__)
#define LX_PORT_ARMV7M 0
#else
#error "the Cortex-M port supports ARMv6-M and ARMv7-M cores"
#endif

/* Architecture options. The generator writes them from the arch, soc, and
 * board layers; these defaults apply until it does. */

/* Priority bits the NVIC implements (__NVIC_PRIO_BITS in CMSIS). STM32 has 4. */
#ifndef LXOS_ARCH_NVIC_PRIO_BITS
#define LXOS_ARCH_NVIC_PRIO_BITS 4
#endif

/* ARMv7-M only. lx_port_irq_lock() masks interrupts whose NVIC priority
 * (0 .. 2^LXOS_ARCH_NVIC_PRIO_BITS - 1, 0 highest) is this value or lower in
 * urgency. Interrupts with a smaller number are never delayed by the kernel
 * and must not call any lx_* function. Must be at least 1. */
#ifndef LXOS_ARCH_IRQ_LOCK_PRIO
#define LXOS_ARCH_IRQ_LOCK_PRIO 4
#endif

#if LXOS_ARCH_IRQ_LOCK_PRIO < 1 || LXOS_ARCH_IRQ_LOCK_PRIO >= (1 << LXOS_ARCH_NVIC_PRIO_BITS)
#error "LXOS_ARCH_IRQ_LOCK_PRIO must be between 1 and 2^LXOS_ARCH_NVIC_PRIO_BITS - 1"
#endif

/* The value written to BASEPRI by lx_port_irq_lock(). */
#define LX_PORT_BASEPRI (LXOS_ARCH_IRQ_LOCK_PRIO << (8 - LXOS_ARCH_NVIC_PRIO_BITS))

/* LXOS_ARCH_IRQ_LOCK_GLOBAL (mask all interrupts with PRIMASK) is a later
 * option on ARMv7-M; ARMv6-M has no BASEPRI and always uses PRIMASK. */
#if LX_PORT_ARMV7M && defined(LXOS_ARCH_IRQ_LOCK_GLOBAL) && LXOS_ARCH_IRQ_LOCK_GLOBAL
#error "LXOS_ARCH_IRQ_LOCK_GLOBAL is not implemented yet"
#endif

#endif
