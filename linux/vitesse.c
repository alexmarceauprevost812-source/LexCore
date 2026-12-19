/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - le disque vu d'un programme.
 * Ecrit un fichier (fsync : vraiment sur le disque), vide le cache
 * (/proc/sys/vm/drop_caches, comme Linux), le relit depuis le disque, puis depuis
 * le cache. Chaque octet relu est verifie. Usage : vitesse [Mo]. Code 0 si juste.
 * Il n'affiche PAS de vitesse : l'horloge de LexCore perd des tops pendant que le
 * noyau travaille les interruptions coupees, et un programme mesurerait faux.
 * La vraie mesure est faite par le noyau au demarrage (compteur du processeur). */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <stdint.h>
#include <unistd.h>

#define MORCEAU (64 * 1024)
static unsigned char tampon[MORCEAU];

static void motif(uint32_t morceau) {           /* chaque morceau a son propre contenu */
    for (uint32_t i = 0; i < MORCEAU; i += 4) *(uint32_t *)(tampon + i) = morceau * 2654435761u + i;
}

static int vider_cache(void) {
    int fd = open("/proc/sys/vm/drop_caches", O_WRONLY);
    int ok = fd >= 0 && write(fd, "3", 1) == 1;
    if (fd >= 0) close(fd);
    return ok;
}

/* Relit tout le fichier ; rend le nombre de morceaux faux (0 = tout juste) */
static int relire(const char *chemin, int morceaux) {
    int fd = open(chemin, O_RDONLY), faux = 0;
    unsigned char attendu[MORCEAU];
    for (int m = 0; m < morceaux; m++) {
        if (fd < 0 || read(fd, attendu, MORCEAU) != MORCEAU) { faux++; continue; }
        motif((uint32_t)m);
        if (memcmp(attendu, tampon, MORCEAU)) faux++;
    }
    if (fd >= 0) close(fd);
    return faux;
}

int main(int argc, char **argv) {
    int mo = argc > 1 ? atoi(argv[1]) : 4;
    int morceaux = mo * 16;
    const char *chemin = "/tmp/vitesse.bin";
    int echecs = 0;
    printf("Disque vu d'un programme : %d Mo ecrits, relus du disque et du cache\n", mo);

    int fd = open(chemin, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    int ecrits = 0;
    for (int m = 0; fd >= 0 && m < morceaux; m++) {
        motif((uint32_t)m);
        if (write(fd, tampon, MORCEAU) == MORCEAU) ecrits++;
    }
    int synchro = fd >= 0 && fsync(fd) == 0;
    if (fd >= 0) close(fd);
    if (ecrits != morceaux || !synchro) { printf("  [ECHEC] ecriture incomplete\n"); echecs++; }

    int vide = vider_cache();
    int faux = relire(chemin, morceaux);
    if (!vide) { printf("  [ECHEC] /proc/sys/vm/drop_caches refuse\n"); echecs++; }
    if (faux) { printf("  [ECHEC] %d morceau(x) faux apres relecture du disque\n", faux); echecs++; }

    faux = relire(chemin, morceaux);
    if (faux) { printf("  [ECHEC] %d morceau(x) faux depuis le cache\n", faux); echecs++; }

    unlink(chemin);
    printf("  [%s] les %d Mo relus sont justes, octet par octet\n", echecs ? "ECHEC" : "ok", mo);
    return echecs ? 1 : 0;
}
