/* Host-port calls for tests. Only arch/host provides them.
 *
 * Time on the host is simulated: a tick arrives only when the idle thread
 * runs (every thread is blocked) or when a test calls lx_host_tick(). A sleep
 * of 1000 ticks therefore returns at once in wall-clock time, and every run
 * of a test sees the same interleaving. A thread that spins without blocking
 * is never preempted by the tick unless it calls lx_host_tick() itself. */
#ifndef LX_HOST_H
#define LX_HOST_H

/* Runs isr as an interrupt: lx_port_in_isr() is true inside it, and a switch
 * it pends happens after it returns. Calls may nest inside an isr. Calling it
 * inside an lx_port_irq_lock() section aborts, because real hardware would
 * hold the interrupt back; the host port does not queue it. */
void lx_host_irq(void (*isr)(void));

/* Delivers one tick interrupt, which calls lx_kernel_tick(). */
void lx_host_tick(void);

#endif
