/* SPDX-License-Identifier: GPL-3.0-or-later */
/* crash : essaie d'ecrire dans la memoire du noyau.
 * Le processeur doit l'en empecher, et LexCore doit arreter ce programme
 * sans tomber lui-meme. */
#include "lexlib.h"

int main(void) {
    afficher("crash : j'essaie d'ecrire dans la memoire du noyau...\n");
    *(volatile int *)0xC0100000 = 0xDEAD;      /* le code du noyau, en haut */
    afficher("crash : ERREUR, j'ai reussi ! La protection ne marche pas.\n");
    return 1;
}
