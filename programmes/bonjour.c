/* SPDX-License-Identifier: GPL-3.0-or-later */
/* bonjour : le premier programme de LexOS */
#include "lexlib.h"

int main(void) {
    afficher("Bonjour depuis l'espace utilisateur de LexCore !\n");
    afficher("Je suis le processus #");
    afficher_nombre(mon_pid());
    afficher(", isole dans mon propre espace memoire.\n");
    return 0;
}
