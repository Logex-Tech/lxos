/* Hand-written stand-in for the generated lxos_config.h, used until the
 * generator exists. It follows the contract in docs/kernel-conventions.md;
 * delete this directory once xmake writes the real file under build/. */
#ifndef LXOS_CONFIG_GENERATED_H
#define LXOS_CONFIG_GENERATED_H

#define LXOS_KERNEL_TICK_HZ         1000
#define LXOS_KERNEL_MAX_PRIORITIES  32
#define LXOS_KERNEL_TIMESLICE_MS    10
#define LXOS_KERNEL_IDLE_STACK_SIZE 512

#define LXOS_COMPONENT_SEM   1
#define LXOS_COMPONENT_MUTEX 1
#define LXOS_COMPONENT_QUEUE 1
#define LXOS_COMPONENT_EVENT 1
#define LXOS_COMPONENT_TIMER 1

#endif
