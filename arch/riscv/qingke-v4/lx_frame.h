/* The frame SW_Handler keeps on a switched-out thread's stack, in 32-bit
 * words from the saved sp. Private to the port (lx_port.c, lx_switch.S).
 *
 *   0  mepc          1  x1 (ra)        2 .. 28  x5 .. x31
 *   29 fcsr          30, 31 unused     32 .. 63 f0 .. f31     (FPU builds)
 *
 * x2 (sp) is the frame address itself; x3 (gp) and x4 (tp) are global and
 * not saved. The size keeps sp 16-byte aligned. lx_switch.S spells the
 * x5..x31 offsets as (n - 3) * 4 inside .irp loops. */
#ifndef LX_FRAME_H
#define LX_FRAME_H

#define LX_FRAME_MEPC 0
#define LX_FRAME_RA   1
#define LX_FRAME_X(n) ((n) - 3)
#define LX_FRAME_FCSR 29
#define LX_FRAME_F(n) (32 + (n))

#if defined(__riscv_flen)
#define LX_FRAME_WORDS 64
#else
#define LX_FRAME_WORDS 32
#endif

#define LX_FRAME_SIZE (LX_FRAME_WORDS * 4)

#endif
