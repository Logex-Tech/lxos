/* SECTIONS template for Cortex-M. The generated lxos.ld defines the FLASH and
 * RAM memory regions and, optionally, __lx_main_stack_size, then INCLUDEs
 * this file.
 *
 * The main stack (MSP) holds the startup code's frames and every handler
 * frame. It sits at the top of RAM; the port exports its top and size as
 * __lx_main_stack_top and __lx_main_stack_size. */

__lx_main_stack_size = DEFINED(__lx_main_stack_size) ? __lx_main_stack_size : 1024;

ENTRY(Reset_Handler)

SECTIONS
{
	.text : {
		KEEP(*(.vectors))
		*(.text .text.*)
		*(.rodata .rodata.*)
		. = ALIGN(4);
	} > FLASH

	.ARM.exidx : {
		*(.ARM.exidx* .gnu.linkonce.armexidx.*)
	} > FLASH

	.data : ALIGN(4) {
		__lx_data_start = .;
		*(.data .data.*)
		. = ALIGN(4);
		__lx_data_end = .;
	} > RAM AT > FLASH
	__lx_data_load = LOADADDR(.data);

	.bss (NOLOAD) : ALIGN(4) {
		__lx_bss_start = .;
		*(.bss .bss.* COMMON)
		. = ALIGN(4);
		__lx_bss_end = .;
	} > RAM

	__lx_main_stack_top = ORIGIN(RAM) + LENGTH(RAM);
	ASSERT(__lx_bss_end + __lx_main_stack_size <= __lx_main_stack_top, "RAM overflows into the main stack")
}
