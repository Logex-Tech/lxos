/* Host (Linux) port used for kernel unit tests during development.
 * Phase 1 task 5 fills in the port itself; this header is all phase 0 needs. */
#ifndef LX_PORT_ARCH_H
#define LX_PORT_ARCH_H

#define LX_PORT_STACK_ALIGN 16

/* Host "interrupts" are plain function calls from the test harness. */
#define LX_ISR

#endif
