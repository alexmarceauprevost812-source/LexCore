/* SPDX-License-Identifier: GPL-3.0-or-later */
/* args : affiche ses arguments et une variable d'environnement (programme Linux standard) */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

int main(int argc, char **argv) {
    printf("args : %d argument(s), processus %d (parent %d)\n", argc, getpid(), getppid());
    for (int i = 0; i < argc; i++) printf("  argv[%d] = \"%s\"\n", i, argv[i]);
    const char *path = getenv("PATH");
    printf("  PATH = %s\n", path ? path : "(absent)");
    return argc;   /* le code de sortie = nombre d'arguments, pour les essais */
}
