# LexCore - point d'entree du noyau (Multiboot 1, x86 32 bits)
# Le chargeur (GRUB ou QEMU -kernel) saute ici avec :
#   eax = 0x2BADB002 (magie Multiboot)   ebx = adresse des infos Multiboot

.set MB_MAGIC, 0x1BADB002
.set MB_FLAGS, 0x00000003          # aligner les modules + fournir la carte memoire
.set MB_CHECK, -(MB_MAGIC + MB_FLAGS)

.section .multiboot, "a"
.align 4
.long MB_MAGIC
.long MB_FLAGS
.long MB_CHECK

.section .bss
.align 16
pile_bas:
.skip 16384                        # 16 Ko de pile pour le noyau
pile_haut:

.section .text
.global _start
.type _start, @function
_start:
    mov $pile_haut, %esp
    push %ebx                      # 2e argument : infos Multiboot
    push %eax                      # 1er argument : magie
    call kmain
    cli
1:  hlt
    jmp 1b

.section .note.GNU-stack, "", @progbits
