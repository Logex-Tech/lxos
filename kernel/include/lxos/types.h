/* Basic kernel types, error codes, and the list node every object embeds. */
#ifndef LXOS_TYPES_H
#define LXOS_TYPES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "lxos/config.h"

/* Time in kernel ticks. The counter wraps; compare with lx_tick_before(). */
typedef uint32_t lx_tick_t;

/* Timeouts for blocking calls. Any other value is a tick count. */
#define LX_NO_WAIT      ((lx_tick_t)0)
#define LX_WAIT_FOREVER ((lx_tick_t)UINT32_MAX)

/* Return values. LX_OK is 0; every error is negative. */
typedef int lx_err_t;

#define LX_OK          0
#define LX_ERR_TIMEOUT (-1) /* The timeout expired before the call could finish. */
#define LX_ERR_AGAIN   (-2) /* LX_NO_WAIT or lx_isr_* call: the object was not ready. */
#define LX_ERR_INVAL   (-3) /* An argument is out of range. */
#define LX_ERR_STATE   (-4) /* The object or thread is in the wrong state, e.g. unlock by a non-owner. */
#define LX_ERR_ISR     (-5) /* A thread-only function was called from an ISR. */

/* Priorities: 0 is the highest, LXOS_KERNEL_MAX_PRIORITIES - 1 the lowest.
 * The idle thread runs at the lowest priority. */
typedef uint8_t lx_prio_t;

#define LX_PRIO_HIGHEST ((lx_prio_t)0)
#define LX_PRIO_LOWEST  ((lx_prio_t)(LXOS_KERNEL_MAX_PRIORITIES - 1))

/* Intrusive doubly linked list node. Objects embed it; they never allocate. */
struct lx_list {
	struct lx_list *next;
	struct lx_list *prev;
};

#endif
