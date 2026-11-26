/* The lxos kernel API. Applications include this header only.
 *
 * Threads call lx_* functions. ISRs call only lx_isr_* functions and the
 * read-only functions in lxos/tick.h; nothing an ISR may call blocks. */
#ifndef LXOS_LXOS_H
#define LXOS_LXOS_H

#include "lxos/types.h"
#include "lxos/tick.h"
#include "lxos/thread.h"
#include "lxos/sem.h"
#include "lxos/mutex.h"
#include "lxos/queue.h"
#include "lxos/event.h"
#include "lxos/timer.h"

/* Creates the threads in lx_static_threads[] and the idle thread, starts the
 * tick, and runs the highest-priority thread. main() calls it last. */
__attribute__((noreturn)) void lx_kernel_start(void);

#endif
