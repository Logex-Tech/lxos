/* Includes the generated lxos_config.h and checks the options the kernel needs.
 * The generator emits every key with its schema default, so the kernel does not
 * supply defaults of its own; a missing macro means the schema and the kernel
 * disagree. */
#ifndef LXOS_CONFIG_H
#define LXOS_CONFIG_H

#include "lxos_config.h"

#ifndef LXOS_KERNEL_TICK_HZ
#error "lxos_config.h must define LXOS_KERNEL_TICK_HZ"
#endif
#ifndef LXOS_KERNEL_MAX_PRIORITIES
#error "lxos_config.h must define LXOS_KERNEL_MAX_PRIORITIES"
#endif
#ifndef LXOS_KERNEL_TIMESLICE_MS
#error "lxos_config.h must define LXOS_KERNEL_TIMESLICE_MS (0 disables round robin)"
#endif
#ifndef LXOS_KERNEL_IDLE_STACK_SIZE
#error "lxos_config.h must define LXOS_KERNEL_IDLE_STACK_SIZE"
#endif

#if LXOS_KERNEL_TICK_HZ < 1
#error "LXOS_KERNEL_TICK_HZ must be at least 1"
#endif

/* The software sets no fixed number of priorities; RAM sets the real limit.
 * The MVP ready bitmap is one 32-bit word, so it supports up to 32. */
#if LXOS_KERNEL_MAX_PRIORITIES < 1 || LXOS_KERNEL_MAX_PRIORITIES > 32
#error "LXOS_KERNEL_MAX_PRIORITIES must be between 1 and 32"
#endif

/* Options that are off unless the generator turns them on. */
#ifndef LXOS_KERNEL_MUTEX_PI_CHAIN
#define LXOS_KERNEL_MUTEX_PI_CHAIN 0
#endif

/* Components the app did not enable are compiled out. */
#ifndef LXOS_COMPONENT_SEM
#define LXOS_COMPONENT_SEM 0
#endif
#ifndef LXOS_COMPONENT_MUTEX
#define LXOS_COMPONENT_MUTEX 0
#endif
#ifndef LXOS_COMPONENT_QUEUE
#define LXOS_COMPONENT_QUEUE 0
#endif
#ifndef LXOS_COMPONENT_EVENT
#define LXOS_COMPONENT_EVENT 0
#endif
#ifndef LXOS_COMPONENT_TIMER
#define LXOS_COMPONENT_TIMER 0
#endif

#endif
