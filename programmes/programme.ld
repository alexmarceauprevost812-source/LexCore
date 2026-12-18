/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Programmes LexCore : charges a 1 Go, dans l'espace utilisateur */
ENTRY(_start)

SECTIONS
{
    . = 0x40000000;
    .text   : { *(.text*) }
    .rodata : { *(.rodata*) }
    .data   : { *(.data*) }
    .bss    : { *(COMMON) *(.bss*) }
    /DISCARD/ : { *(.comment) *(.eh_frame) *(.note*) }
}
