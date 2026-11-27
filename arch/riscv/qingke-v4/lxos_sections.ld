/* SECTIONS template for QingKe V4. The generated lxos.ld defines the FLASH
 * and RAM memory regions and __lx_main_stack_size, then INCLUDEs this file.
 *
 * Flash starts with the PFIC vector table: the port's reset jump (.lx_reset,
 * slot 0) and the generated handler addresses (.vectors, slot 1 on). The
 * main stack at the top of RAM holds main()'s frames until the first thread
 * starts; handlers run on the interrupted thread's stack. */

__lx_main_stack_size = DEFINED(__lx_main_stack_size) ? __lx_main_stack_size : 1024;

ENTRY(Reset_Handler)

SECTIONS
{
	.text : {
		__lx_vector_base = .;
		KEEP(*(.lx_reset))
		__lx_vectors_start = .;
		KEEP(*(.vectors))
		*(.text .text.*)
		*(.rodata .rodata.* .srodata .srodata.*)
		. = ALIGN(4);
	} > FLASH
	ASSERT(__lx_vectors_start == __lx_vector_base + 4, "the reset jump in .lx_reset must be 4 bytes")

	.data : ALIGN(4) {
		__lx_data_start = .;
		*(.data .data.*)
		. = ALIGN(8);
		__global_pointer$ = . + 0x800;
		*(.sdata .sdata.* .sdata2 .sdata2.*)
		. = ALIGN(4);
		__lx_data_end = .;
	} > RAM AT > FLASH
	__lx_data_load = LOADADDR(.data);

	.bss (NOLOAD) : ALIGN(4) {
		__lx_bss_start = .;
		*(.sbss .sbss.* .bss .bss.* COMMON)
		. = ALIGN(4);
		__lx_bss_end = .;
	} > RAM

	__lx_main_stack_top = ORIGIN(RAM) + LENGTH(RAM);
	ASSERT(__lx_bss_end + __lx_main_stack_size <= __lx_main_stack_top, "RAM overflows into the main stack")
}
