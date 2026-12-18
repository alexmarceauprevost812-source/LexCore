/* SPDX-License-Identifier: GPL-3.0-or-later */
# LexCore - copie vers ou depuis la memoire d'un programme, qui ne fait jamais
# planter le noyau (comme copy_to_user / copy_from_user de Linux).
#
#   int copie_sure(void *dest, const void *source, uint32_t taille)
#   rend 0, ou -14 (EFAULT) si une page du programme a disparu en cours de route.
#
# Le pointeur a deja ete verifie a l'entree de l'appel systeme (memoire_ok).
# Mais un appel qui dort (lecture d'un tube, poll, wait...) ecrit souvent dans le
# tampon au reveil, et un autre thread peut l'avoir retire entre-temps avec munmap.
# Seule l'instruction "rep movsb" ci-dessous touche la memoire du programme. Si
# elle cause une faute de page sur une adresse de programme, le gestionnaire
# (interruptions.c) ne panique pas : il reprend a copie_sure_correction.

.text
.globl copie_sure, copie_sure_faute, copie_sure_correction
copie_sure:
    push %edi
    push %esi
    mov 12(%esp), %edi
    mov 16(%esp), %esi
    mov 20(%esp), %ecx
    cld
copie_sure_faute:
    rep movsb
    xor %eax, %eax
    pop %esi
    pop %edi
    ret
copie_sure_correction:              # arrivee ici depuis le gestionnaire de faute
    mov $-14, %eax
    pop %esi
    pop %edi
    ret
