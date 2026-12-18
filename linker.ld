/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - plan memoire : le noyau est CHARGE a 1 Mo (physique) mais TOURNE a
 * 0xC0100000, dans le dernier quart de l'espace virtuel, comme Linux i386.
 * Tout le bas de l'espace (0x10000 - 0xBFFFFFFF) reste aux programmes :
 * les .exe Windows a 0x400000, le preloader de Wine, MAP_FIXED bas. */
ENTRY(_start)
BASE_NOYAU = 0xC0000000;

SECTIONS
{
    . = 1M;

    /* Le tout debut tourne avant la pagination : adresses physiques */
    .boot BLOCK(4K) : ALIGN(4K)
    {
        *(.multiboot)
        *(.boot)
    }

    . += BASE_NOYAU;

    .text BLOCK(4K) : AT(ADDR(.text) - BASE_NOYAU) ALIGN(4K) { *(.text*) }
    .rodata BLOCK(4K) : AT(ADDR(.rodata) - BASE_NOYAU) ALIGN(4K) { *(.rodata*) }
    .data   BLOCK(4K) : AT(ADDR(.data) - BASE_NOYAU) ALIGN(4K) { *(.data*) }
    .bss    BLOCK(4K) : AT(ADDR(.bss) - BASE_NOYAU) ALIGN(4K) { *(COMMON) *(.bss*) }

    _fin_noyau = .;

    /DISCARD/ : { *(.comment) *(.eh_frame) *(.note*) }
}
