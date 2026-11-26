/* QEMU mps2-an385 (Cortex-M3), mps2-an386 (Cortex-M4), mps2-an500 (Cortex-M7). */
MEMORY
{
	FLASH (rx)  : ORIGIN = 0x00000000, LENGTH = 256K
	RAM   (rwx) : ORIGIN = 0x20000000, LENGTH = 64K
}
INCLUDE lxos_sections.ld
