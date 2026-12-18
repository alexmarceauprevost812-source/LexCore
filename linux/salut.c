/* SPDX-License-Identifier: GPL-3.0-or-later */
/* salut : un programme Linux ordinaire (C standard + glibc), sans rien de LexCore.
 * Compile avec : gcc -m32 -static salut.c -o salut
 * Il tourne pareil sous Linux et sous LexCore. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/utsname.h>

int main(void) {
    struct utsname u;
    uname(&u);
    printf("Salut ! Programme Linux standard, compile avec gcc et glibc.\n");
    printf("Systeme : %s %s (%s), processus %d\n", u.sysname, u.release, u.machine, getpid());

    /* malloc : petits blocs (brk) et gros bloc (mmap) */
    char *petit = malloc(100);
    int *gros = malloc(4 * 1024 * 1024);
    if (!petit || !gros) { fprintf(stderr, "malloc a echoue\n"); return 1; }
    for (int i = 0; i < 1024 * 1024; i++) gros[i] = i;
    long long somme = 0;
    for (int i = 0; i < 1024 * 1024; i++) somme += gros[i];
    snprintf(petit, 100, "%lld", somme);
    int juste = strcmp(petit, "549755289600") == 0;
    printf("malloc 4 Mo + somme : %s %s\n", petit, juste ? "(juste)" : "(FAUX)");
    free(gros);
    free(petit);

    double x = 2.0;
    for (int i = 0; i < 20; i++) x = (x + 2.0 / x) / 2.0;   /* racine de 2 par Newton */
    printf("Calcul en virgule flottante : racine de 2 = %.10f\n", x);
    return juste ? 0 : 1;
}
