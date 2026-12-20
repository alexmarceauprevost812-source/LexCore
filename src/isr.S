/* SPDX-License-Identifier: GPL-3.0-or-later */
# LexCore - entrees des interruptions (0-31 exceptions CPU, 32-47 IRQ materiel)

.macro ISR_SANS_ERREUR n
isr\n:
    push $0                        # faux code d'erreur, pour une pile uniforme
    push $\n
    jmp isr_commun
.endm

.macro ISR_AVEC_ERREUR n
isr\n:
    push $\n                       # le CPU a deja empile le code d'erreur
    jmp isr_commun
.endm

.section .text
.irp n,0,1,2,3,4,5,6,7,9,15,16,18,19,20,22,23,24,25,26,27,28,31,32,33,34,35,36,37,38,39,40,41,42,43,44,45,46,47,48
ISR_SANS_ERREUR \n
.endr
.irp n,8,10,11,12,13,14,17,21,29,30
ISR_AVEC_ERREUR \n
.endr

.global isr128                     # int $0x80 : appels systeme (monde Linux)
ISR_SANS_ERREUR 128
.global isr129                     # int $0x81 : le Portail, monde Windows
ISR_SANS_ERREUR 129

isr_commun:
    pusha
    push %ds
    push %es
    push %fs
    push %gs
    mov $0x10, %ax                 # segment de donnees du noyau
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %fs
    mov %ax, %gs
    push %esp                      # pointeur vers struct registres
    call isr_gestionnaire
    mov %eax, %esp                 # pile de la tache a reprendre (changement de contexte)
    # Ses signaux en attente, livres sur SA pile : un signal mortel peut la faire
    # finir, et finir peut s'endormir (fermer un fichier attend le disque). Sur la
    # pile de la tache precedente, son contexte serait ecrase pendant qu'elle dort.
    push %esp
    call signaux_livrer
    mov %eax, %esp
    pop %gs
    pop %fs
    pop %es
    pop %ds
    popa
    add $8, %esp                   # retire numero + code d'erreur
    iret

# Charge la GDT puis recharge tous les segments
.global gdt_charger
gdt_charger:
    mov 4(%esp), %eax
    lgdt (%eax)
    mov $0x10, %ax
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %fs
    mov %ax, %gs
    mov %ax, %ss
    ljmp $0x08, $1f
1:  ret

.section .data
.global isr_table
isr_table:
.irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,41,42,43,44,45,46,47,48
.long isr\n
.endr

.section .note.GNU-stack, "", @progbits
