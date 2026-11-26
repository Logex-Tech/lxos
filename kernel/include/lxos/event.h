/* Event flags: 32 bits that threads wait on. */
#ifndef LXOS_EVENT_H
#define LXOS_EVENT_H

#include "lxos/types.h"

#if LXOS_COMPONENT_EVENT

struct lx_event {
	struct lx_list waiters;
	uint32_t flags;
};

/* Options for lx_event_wait, combined with |. */
#define LX_EVENT_ANY   0u /* Wake when any bit of mask is set. */
#define LX_EVENT_ALL   1u /* Wake when every bit of mask is set. */
#define LX_EVENT_CLEAR 2u /* Clear the bits of mask that woke the caller. */

lx_err_t lx_event_init(struct lx_event *e, uint32_t initial);

/* On LX_OK, *flags (if not NULL) holds the flags that satisfied the wait,
 * read before LX_EVENT_CLEAR cleared them. */
lx_err_t lx_event_wait(struct lx_event *e, uint32_t mask, unsigned opts, uint32_t *flags,
		       lx_tick_t timeout);

/* Set or clear bits and wake the waiters whose condition now holds. */
lx_err_t lx_event_set(struct lx_event *e, uint32_t mask);
lx_err_t lx_event_clear(struct lx_event *e, uint32_t mask);
lx_err_t lx_isr_event_set(struct lx_event *e, uint32_t mask);
lx_err_t lx_isr_event_clear(struct lx_event *e, uint32_t mask);

uint32_t lx_event_get(const struct lx_event *e);

#endif
#endif
