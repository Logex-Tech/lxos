/* uint32_t spin_check_int(uint32_t seed, uint32_t loops);
 * uint32_t spin_check_fp(uint32_t seed, uint32_t loops);   (FPU builds only)
 *
 * Loads every register the port must preserve with seed + register number
 * (s<n> gets seed + 100 + n), then checks them loops times while the tick
 * preempts the thread. Returns 0, or the number of the first register that
 * changed. r0 holds the seed and r1 the loop counter; r2 is checked first and
 * then used as scratch. On a mismatch the return value is 0x80000000 | the
 * register's offset from the seed; use it with the seed to find the register. */
	.syntax unified
	.thumb
	.text

	.macro spin_check name, fp
	.global \name
	.type \name, %function
	.thumb_func
\name:
	push {r4-r7, lr}
	mov r4, r8
	mov r5, r9
	mov r6, r10
	mov r7, r11
	push {r4-r7}
	mov r4, r12
	push {r4}
	.if \fp
	vpush {s16-s31}
	.endif

	.irp n, 3,4,5,6,7,8,9,10,11,12
	movs r2, #\n
	adds r2, r2, r0
	mov r\n, r2
	.endr
	movs r2, #14
	adds r2, r2, r0
	mov lr, r2
	.if \fp
	.irp n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
	add r2, r0, #(100 + \n)
	vmov s\n, r2
	.endr
	.endif
	adds r2, r0, #2

1:
	subs r2, r2, r0
	cmp r2, #2
	bne 7f
	.irp n, 3,4,5,6,7,8,9,10,11,12
	mov r2, r\n
	subs r2, r2, r0
	cmp r2, #\n
	bne 6f
	.endr
	mov r2, lr
	subs r2, r2, r0
	cmp r2, #14
	bne 6f
	.if \fp
	.irp n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
	vmov r2, s\n
	subs r2, r2, r0
	cmp r2, #(100 + \n)
	bne 6f
	.endr
	.endif
	adds r2, r0, #2
	subs r1, r1, #1
	bne 1b
	movs r0, #0
	b 9f
7:
	movs r2, #2
6:
	movs r0, #1
	lsls r0, r0, #31
	orrs r0, r0, r2
9:
	.if \fp
	vpop {s16-s31}
	.endif
	pop {r4}
	mov r12, r4
	pop {r4-r7}
	mov r8, r4
	mov r9, r5
	mov r10, r6
	mov r11, r7
	pop {r4-r7, pc}
	.size \name, . - \name
	.endm

	spin_check spin_check_int, 0
#if defined(__ARM_FP)
	spin_check spin_check_fp, 1
#endif
