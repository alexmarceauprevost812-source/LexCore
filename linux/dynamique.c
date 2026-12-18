/* SPDX-License-Identifier: GPL-3.0-or-later */
/* dynamique : un programme Linux ordinaire, compile SANS -static.
 * Il ne contient pas la glibc : au demarrage, ld-linux.so.2 trouve libc.so.6
 * et libm.so.6 sur le disque, les place en memoire (open + mmap) et relie
 * les appels. Code de sortie 0 si tout se passe comme sous Linux. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <link.h>
#include <sys/auxv.h>

static int echecs;
static int vu_libc, vu_libm, vu_ld;

static void verifier(int ok, const char *quoi) {
    printf("  %s %s\n", ok ? "[ok]   " : "[ECHEC]", quoi);
    if (!ok) echecs++;
}

static int visiter(struct dl_phdr_info *info, size_t taille, void *ctx) {
    (void)taille; (void)ctx;
    const char *nom = info->dlpi_name;
    if (strstr(nom, "libc.so.6")) vu_libc = 1;
    if (strstr(nom, "libm.so.6")) vu_libm = 1;
    if (strstr(nom, "ld-linux.so.2")) vu_ld = 1;
    if (*nom) printf("  charge : %-24s a 0x%08lx\n", nom, (unsigned long)info->dlpi_addr);
    return 0;
}

int main(int argc, char **argv) {
    (void)argc;
    printf("%s : programme Linux dynamique (glibc partagee)\n", argv[0]);
    dl_iterate_phdr(visiter, NULL);

    verifier(getauxval(AT_BASE) != 0, "ld-linux.so.2 a demarre le programme (AT_BASE)");
    verifier(vu_libc && vu_ld, "libc.so.6 chargee depuis le disque");
    volatile double x = 2.0;
    verifier(vu_libm && fabs(sqrt(x) - 1.41421356) < 1e-6, "libm.so.6 : sqrt(2) = 1.41421356");

    char *texte = malloc(64);
    snprintf(texte, 64, "%s", "malloc + snprintf dans la libc partagee");
    verifier(strlen(texte) == 39, texte);
    free(texte);

    printf("dynamique : %s\n", echecs ? "des essais ont echoue" : "tout est juste");
    return echecs;
}
