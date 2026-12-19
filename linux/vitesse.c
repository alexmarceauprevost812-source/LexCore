/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - mesurer la vitesse du disque.
 * Ecrit un fichier (fsync : vraiment sur le disque), vide le cache
 * (/proc/sys/vm/drop_caches, comme Linux), le relit depuis le disque, puis depuis
 * le cache. Chaque octet relu est verifie. Les vitesses sont affichees en Ko/s
 * (sous QEMU sans acceleration : pour comparer les pilotes entre eux, pas avec un
 * vrai PC). Usage : vitesse [Mo]. Code de sortie 0 si les donnees sont justes. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <stdint.h>
#include <time.h>
#include <unistd.h>

#define MORCEAU (64 * 1024)
static unsigned char tampon[MORCEAU];

static long maintenant_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000L + t.tv_nsec / 1000000L;
}

static void motif(uint32_t morceau) {           /* chaque morceau a son propre contenu */
    for (uint32_t i = 0; i < MORCEAU; i += 4) *(uint32_t *)(tampon + i) = morceau * 2654435761u + i;
}

static int vider_cache(void) {
    int fd = open("/proc/sys/vm/drop_caches", O_WRONLY);
    int ok = fd >= 0 && write(fd, "3", 1) == 1;
    if (fd >= 0) close(fd);
    return ok;
}

static long vitesse(long octets, long ms) { return ms > 0 ? octets / ms : octets; }   /* Ko/s ~ octets/ms */

/* Relit tout le fichier ; rend le nombre de morceaux faux (0 = tout juste) */
static int relire(const char *chemin, int morceaux, long *ms) {
    int fd = open(chemin, O_RDONLY), faux = 0;
    unsigned char attendu[MORCEAU];
    long t0 = maintenant_ms();
    for (int m = 0; m < morceaux; m++) {
        if (fd < 0 || read(fd, attendu, MORCEAU) != MORCEAU) { faux++; continue; }
        motif((uint32_t)m);
        if (memcmp(attendu, tampon, MORCEAU)) faux++;
    }
    *ms = maintenant_ms() - t0;
    if (fd >= 0) close(fd);
    return faux;
}

int main(int argc, char **argv) {
    int mo = argc > 1 ? atoi(argv[1]) : 4;
    int morceaux = mo * 16;
    long octets = (long)morceaux * MORCEAU, ms;
    const char *chemin = "/tmp/vitesse.bin";
    int echecs = 0;
    printf("Vitesse du disque : %d Mo\n", mo);

    int fd = open(chemin, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    long t0 = maintenant_ms();
    int ecrits = 0;
    for (int m = 0; fd >= 0 && m < morceaux; m++) {
        motif((uint32_t)m);
        if (write(fd, tampon, MORCEAU) == MORCEAU) ecrits++;
    }
    int synchro = fd >= 0 && fsync(fd) == 0;
    ms = maintenant_ms() - t0;
    if (fd >= 0) close(fd);
    printf("  ecriture (avec fsync)   : %6ld Ko/s\n", vitesse(octets, ms));
    if (ecrits != morceaux || !synchro) { printf("  [ECHEC] ecriture incomplete\n"); echecs++; }

    int vide = vider_cache();
    int faux = relire(chemin, morceaux, &ms);
    printf("  lecture depuis le disque : %6ld Ko/s\n", vitesse(octets, ms));
    if (!vide) { printf("  [ECHEC] /proc/sys/vm/drop_caches refuse\n"); echecs++; }
    if (faux) { printf("  [ECHEC] %d morceau(x) faux apres relecture du disque\n", faux); echecs++; }

    faux = relire(chemin, morceaux, &ms);
    printf("  lecture depuis le cache  : %6ld Ko/s\n", vitesse(octets, ms));
    if (faux) { printf("  [ECHEC] %d morceau(x) faux depuis le cache\n", faux); echecs++; }

    unlink(chemin);
    printf("  [%s] les %d Mo relus sont justes, octet par octet\n", echecs ? "ECHEC" : "ok", mo);
    return echecs ? 1 : 0;
}
