/* SPDX-License-Identifier: BSD-2-Clause */
/* Linked at an xnu-like kernel virtual address; American Pi(e) places it at a
 * physical address congruent to it modulo 32 MB and enters it with the MMU off.
 * Explicit PHDRS keep the ELF headers out of the image: two load segments that
 * elf2macho.py turns into __TEXT (code + read-only data) and __DATA (zero fill). */
ENTRY(_start)
PHDRS
{
	text PT_LOAD FLAGS(5);   /* R X */
	data PT_LOAD FLAGS(6);   /* R W */
}
SECTIONS
{
	. = 0xfffffe0007004000;
	.text : { *(.text.start) *(.text*) *(.rodata*) } :text
	. = ALIGN(16384);
	.data : { *(.data*) } :data
	.bss (NOLOAD) : { *(.bss*) *(COMMON) } :data
	/DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
