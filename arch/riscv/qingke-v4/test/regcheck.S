/* uint32_t spin_check_int(uint32_t seed, uint32_t loops);
 * uint32_t spin_check_fp(uint32_t seed, uint32_t loops);   (FPU builds only)
 *
 * Loads x1 and x5-x31 except a0 and a1 with seed + register number (f<n>
 * gets the bits seed + 100 + n), then checks them loops times while
 * interrupts and thread switches happen. a0 holds the seed and a1 the loop
 * counter; t0 is checked first and then used as scratch. Returns 0, or
 * 0x80000000 | the number of the first register that changed (100 + n for
 * f<n>). gp, tp and sp are not touched. */

	.macro check_x n
	sub t0, x\n, a0
	addi t0, t0, -\n
	beqz t0, 2f
	li a0, 0x80000000 | \n
	j 9f
2:
	.endm

	.macro check_f n
	fmv.x.w t0, f\n
	sub t0, t0, a0
	addi t0, t0, -(100 + \n)
	beqz t0, 2f
	li a0, 0x80000000 | (100 + \n)
	j 9f
2:
	.endm

	.macro spin_check name, fp
	.section .text.\name, "ax", @progbits
	.global \name
	.type \name, @function
\name:
	addi sp, sp, -112
	sw ra, 0(sp)
	sw s0, 4(sp)
	sw s1, 8(sp)
	.irp n, 18,19,20,21,22,23,24,25,26,27
	sw x\n, ((\n - 18) * 4 + 12)(sp)
	.endr
	.if \fp
	fsw f8, 52(sp)
	fsw f9, 56(sp)
	.irp n, 18,19,20,21,22,23,24,25,26,27
	fsw f\n, ((\n - 18) * 4 + 60)(sp)
	.endr
	.endif

	.irp n, 1,5,6,7,8,9,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
	addi x\n, a0, \n
	.endr
	.if \fp
	.irp n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
	addi t0, a0, 100 + \n
	fmv.w.x f\n, t0
	.endr
	addi t0, a0, 5
	.endif

1:
	check_x 5
	.irp n, 1,6,7,8,9,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
	check_x \n
	.endr
	.if \fp
	.irp n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
	check_f \n
	.endr
	.endif
	addi t0, a0, 5
	addi a1, a1, -1
	bnez a1, 1b
	li a0, 0

9:
	lw ra, 0(sp)
	lw s0, 4(sp)
	lw s1, 8(sp)
	.irp n, 18,19,20,21,22,23,24,25,26,27
	lw x\n, ((\n - 18) * 4 + 12)(sp)
	.endr
	.if \fp
	flw f8, 52(sp)
	flw f9, 56(sp)
	.irp n, 18,19,20,21,22,23,24,25,26,27
	flw f\n, ((\n - 18) * 4 + 60)(sp)
	.endr
	.endif
	addi sp, sp, 112
	ret
	.size \name, . - \name
	.endm

	spin_check spin_check_int, 0
#if defined(__riscv_flen)
	spin_check spin_check_fp, 1
#endif
