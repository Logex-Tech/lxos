/* Vectored mtvec table for the QEMU virt test: the CLINT machine software
 * interrupt (cause 3) runs SW_Handler and the machine timer (cause 7) the
 * port's tick; everything else is a test failure. */
	.section .text.virt_vectors, "ax", @progbits
	.option push
	.option norvc
	.align 6
	.global virt_vectors
virt_vectors:
	j lx_test_fault         /* exceptions */
	j lx_test_fault
	j lx_test_fault
	j SW_Handler            /* 3: machine software interrupt */
	j lx_test_fault
	j lx_test_fault
	j lx_test_fault
	j lx_port_virt_timer    /* 7: machine timer interrupt */
	j lx_test_fault
	j lx_test_fault
	j lx_test_fault
	j lx_test_fault         /* 11: machine external interrupt */
	.option pop
