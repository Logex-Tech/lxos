/* Host (Linux) port used for kernel unit tests during development.
 * See lx_port_host.c for how it models threads and interrupts, and lx_host.h
 * for the calls tests use to raise interrupts. */
#ifndef LX_PORT_ARCH_H
#define LX_PORT_ARCH_H

#define LX_PORT_STACK_ALIGN 16

/* Host "interrupts" are plain function calls run by lx_host_irq(). */
#define LX_ISR

#endif
