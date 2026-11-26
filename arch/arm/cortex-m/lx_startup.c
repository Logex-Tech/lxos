/* Reset handler for Cortex-M: initializes .data and .bss, turns on the FPU
 * when the code is built for one, and calls main(). The vector table belongs
 * to lxos_gen.c, which places it in the .vectors section with
 * __lx_main_stack_top as the initial stack pointer and Reset_Handler,
 * PendSV_Handler, and SysTick_Handler in their slots. */
#include <stdint.h>

extern uint32_t __lx_data_start[], __lx_data_end[], __lx_data_load[];
extern uint32_t __lx_bss_start[], __lx_bss_end[];

int main(void);

__attribute__((noreturn)) void Reset_Handler(void)
{
	uint32_t *src = __lx_data_load;

	for (uint32_t *dst = __lx_data_start; dst < __lx_data_end;)
		*dst++ = *src++;
	for (uint32_t *dst = __lx_bss_start; dst < __lx_bss_end;)
		*dst++ = 0;
#if defined(__ARM_FP)
	/* CPACR: full access to CP10 and CP11. */
	*(volatile uint32_t *)0xE000ED88u |= 0xFu << 20;
	__asm volatile("dsb\n"
		       "isb" ::: "memory");
#endif
	main();
	for (;;)
		;
}
