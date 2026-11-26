/* The tick counter and conversions between ticks and milliseconds.
 * Every function here only reads state, so threads and ISRs may call it. */
#ifndef LXOS_TICK_H
#define LXOS_TICK_H

#include "lxos/types.h"

/* Ticks since lx_kernel_start(). Wraps after 2^32 ticks. */
lx_tick_t lx_tick_get(void);

/* True when tick a comes before tick b, correct across one wrap. */
static inline bool lx_tick_before(lx_tick_t a, lx_tick_t b)
{
	return (int32_t)(a - b) < 0;
}

/* Milliseconds to ticks, rounded up so a delay is never shorter than asked.
 * The fast paths avoid 64-bit division, which RV32 and Cortex-M0 do in
 * software. Pass LX_WAIT_FOREVER directly instead of converting it. */
static inline lx_tick_t lx_ms_to_ticks(uint32_t ms)
{
#if LXOS_KERNEL_TICK_HZ <= 1000 && 1000 % LXOS_KERNEL_TICK_HZ == 0
	return (lx_tick_t)(ms / (1000 / LXOS_KERNEL_TICK_HZ) +
			   (ms % (1000 / LXOS_KERNEL_TICK_HZ) != 0));
#elif LXOS_KERNEL_TICK_HZ % 1000 == 0
	return (lx_tick_t)ms * (LXOS_KERNEL_TICK_HZ / 1000);
#else
	return (lx_tick_t)(((uint64_t)ms * LXOS_KERNEL_TICK_HZ + 999) / 1000);
#endif
}

/* Ticks to milliseconds, rounded down. */
static inline uint32_t lx_ticks_to_ms(lx_tick_t ticks)
{
#if LXOS_KERNEL_TICK_HZ <= 1000 && 1000 % LXOS_KERNEL_TICK_HZ == 0
	return (uint32_t)ticks * (1000 / LXOS_KERNEL_TICK_HZ);
#elif LXOS_KERNEL_TICK_HZ % 1000 == 0
	return (uint32_t)(ticks / (LXOS_KERNEL_TICK_HZ / 1000));
#else
	return (uint32_t)((uint64_t)ticks * 1000 / LXOS_KERNEL_TICK_HZ);
#endif
}

#endif
