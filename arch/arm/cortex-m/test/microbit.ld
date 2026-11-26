/* QEMU microbit (nRF51822, Cortex-M0). */
MEMORY
{
	FLASH (rx)  : ORIGIN = 0x00000000, LENGTH = 256K
	RAM   (rwx) : ORIGIN = 0x20000000, LENGTH = 16K
}
INCLUDE lxos_sections.ld
