/* SPDX-License-Identifier: GPL-3.0-or-later */
# LexCore - point d'entree du noyau (Multiboot 1, x86 32 bits)
# Le chargeur (GRUB ou QEMU -kernel) saute ici avec :
# (l'en-tete demande aussi un ecran graphique 1024 x 768 x 32 : GRUB le prepare,
#  par VBE ou GOP ; QEMU -kernel l'ignore et LexCore reste en mode texte)
#   eax = 0x2BADB002 (magie Multiboot)   ebx = adresse des infos Multiboot
# La pagination est encore coupee : ce debut tourne a son adresse physique (1 Mo).
# Il pose une pagination provisoire (grandes pages de 4 Mo) qui montre la RAM
# deux fois : a l'identique (le temps du saut) et a partir de 0xC0000000, ou le
# reste du noyau est lie. pages_init remplace ensuite ce repertoire par le vrai.

.set MB_MAGIC, 0x1BADB002
.set MB_FLAGS, 0x00000007          # aligner les modules + carte memoire + ecran graphique
.set MB_CHECK, -(MB_MAGIC + MB_FLAGS)
.set BASE_NOYAU, 0xC0000000
.set GRANDES_PAGES, 192            # 192 x 4 Mo = 768 Mo (RAM_MAX)

.section .multiboot, "a"
.align 4
.long MB_MAGIC
.long MB_FLAGS
.long MB_CHECK
.long 0, 0, 0, 0, 0                # adresses (inutiles : le noyau est un ELF)
.long 0                            # mode graphique lineaire
.long 1024, 768, 32                # largeur, hauteur, bits par pixel (souhaites)

.section .bss
.align 4096
repertoire_demarrage:
.skip 4096
.align 16
pile_bas:
.skip 16384                        # 16 Ko de pile pour le noyau
pile_haut:

.section .boot, "ax"
.global _start
.type _start, @function
_start:
    mov %eax, %esi                 # garder la magie et les infos Multiboot
    mov %ebx, %ebp

    mov $(repertoire_demarrage - BASE_NOYAU), %edi
    mov %edi, %edx
    xor %eax, %eax
    mov $1024, %ecx
    rep stosl                      # repertoire vide

    mov $0x83, %eax                # page de 4 Mo, presente, ecriture
    xor %ecx, %ecx
1:  mov %eax, 3072(%edx,%ecx,4)    # 0xC0000000 + n x 4 Mo -> n x 4 Mo
    cmp $2, %ecx
    jae 2f
    mov %eax, (%edx,%ecx,4)        # les 8 premiers Mo a l'identique, pour le saut
2:  add $0x400000, %eax
    inc %ecx
    cmp $GRANDES_PAGES, %ecx
    jb 1b

    mov %cr4, %eax
    or $0x10, %eax                 # PSE : grandes pages
    mov %eax, %cr4
    mov %edx, %cr3
    mov %cr0, %eax
    or $0x80000000, %eax           # PG
    mov %eax, %cr0
    lea haut, %eax
    jmp *%eax                      # vers 0xC01xxxxx

.section .text
haut:
    mov $pile_haut, %esp
    add $BASE_NOYAU, %ebp          # infos Multiboot : vues par la carte directe
    push %ebp                      # 2e argument : infos Multiboot
    push %esi                      # 1er argument : magie
    call kmain
    cli
3:  hlt
    jmp 3b

.section .note.GNU-stack, "", @progbits
