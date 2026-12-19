/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - le disque vu d'un programme.
 * Ecrit un fichier (fsync : vraiment sur le disque), vide le cache
 * (/proc/sys/vm/drop_caches, comme Linux), le relit depuis le disque, puis depuis
 * le cache. Chaque octet relu est verifie. Usage : vitesse [Mo]. Code 0 si juste.
 * Les vitesses viennent de clock_gettime : depuis la v0.32, l'horloge ne perd plus
 * de tics quand le noyau garde les interruptions coupees (avant, elle mentait).
 * Sous QEMU sans acceleration, elles varient d'une fois a l'autre. */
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

static long ko_s(int mo, long ms) { return ms > 0 ? mo * 1024L * 1000L / ms : 0; }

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
    long t0 = maintenant_ms();
    int ecrits = 0;
    for (int m = 0; fd >= 0 && m < morceaux; m++) {
        motif((uint32_t)m);
        if (write(fd, tampon, MORCEAU) == MORCEAU) ecrits++;
    }
    int synchro = fd >= 0 && fsync(fd) == 0;
    long ms_e = maintenant_ms() - t0;
    if (fd >= 0) close(fd);
    if (ecrits != morceaux || !synchro) { printf("  [ECHEC] ecriture incomplete\n"); echecs++; }

    int vide = vider_cache();
    t0 = maintenant_ms();
    int faux = relire(chemin, morceaux);
    long ms_l = maintenant_ms() - t0;
    if (!vide) { printf("  [ECHEC] /proc/sys/vm/drop_caches refuse\n"); echecs++; }
    if (faux) { printf("  [ECHEC] %d morceau(x) faux apres relecture du disque\n", faux); echecs++; }

    t0 = maintenant_ms();
    faux = relire(chemin, morceaux);
    long ms_c = maintenant_ms() - t0;
    if (faux) { printf("  [ECHEC] %d morceau(x) faux depuis le cache\n", faux); echecs++; }
    printf("  ecriture (avec fsync) %ld Ko/s, lecture du disque %ld Ko/s, du cache %ld Ko/s\n",
           ko_s(mo, ms_e), ko_s(mo, ms_l), ko_s(mo, ms_c));

    unlink(chemin);
    printf("  [%s] les %d Mo relus sont justes, octet par octet\n", echecs ? "ECHEC" : "ok", mo);
    return echecs ? 1 : 0;
}
