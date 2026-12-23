/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - course : les pieges d'un noyau qui s'endort en attendant le disque.
 * Depuis la v0.33, un appel qui lit le disque s'endort jusqu'a l'interruption AHCI,
 * et les autres threads tournent pendant ce temps. Ils peuvent donc tirer le tapis :
 *   1. fermer (close) le fichier en train d'etre lu ;
 *   2. retirer (munmap) le tampon dans lequel le noyau ecrit ;
 *   3. plusieurs processus ecrivent, relisent et effacent leurs fichiers en meme temps.
 * Le noyau doit tenir, et chacun doit retrouver ses donnees. Code 0 si tout est juste.
 * Projet signe Alex Marceau Prevost, construit avec Claude. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#define TAILLE (4 * 1024 * 1024)
static const char *GROS = "/tmp/course.bin";
static int echecs;

static void essai(int ok, const char *quoi) {
    printf("  [%s] %s\n", ok ? "ok" : "ECHEC", quoi);
    if (!ok) echecs++;
}

static uint32_t motif(uint32_t i) { return i * 2654435761u + 12345; }

static int vider_cache(void) {
    int fd = open("/proc/sys/vm/drop_caches", O_WRONLY);
    int ok = fd >= 0 && write(fd, "3", 1) == 1;
    if (fd >= 0) close(fd);
    return ok;
}

static int preparer(void) {
    uint32_t *t = malloc(TAILLE);
    if (!t) return 0;
    for (uint32_t i = 0; i < TAILLE / 4; i++) t[i] = motif(i);
    int fd = open(GROS, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    int ok = fd >= 0 && write(fd, t, TAILLE) == TAILLE && fsync(fd) == 0;
    if (fd >= 0) close(fd);
    free(t);
    return ok;
}

/* ---------- 1. close pendant read ---------- */
static volatile int depart, ferme;
static int fd_cible, fd_autre = -1;
static void *fermeur(void *arg) {
    (void)arg;
    while (!depart) { }                 /* tourne seulement quand le lecteur dort sur le disque */
    ferme = close(fd_cible) == 0;
    /* un nouveau fichier ouvert tout de suite : il pourrait recevoir la memoire de l'ancien */
    fd_autre = open("/tmp/course-autre", O_RDWR | O_CREAT | O_TRUNC, 0644);
    return 0;
}

static void close_pendant_read(void) {
    uint32_t *t = malloc(TAILLE);
    int lus_justes = 1, positions_justes = 1, tours = 0, chevauche = 0;
    for (int k = 0; t && k < 4; k++) {
        if (!vider_cache()) { lus_justes = 0; break; }
        fd_cible = open(GROS, O_RDONLY);
        depart = 0; ferme = 0; fd_autre = -1;
        pthread_t th;
        pthread_create(&th, 0, fermeur, 0);
        depart = 1;
        ssize_t n = read(fd_cible, t, TAILLE);   /* commence avant le close : doit finir proprement */
        int deja = ferme;                        /* un seul processeur : vrai si le close a eu lieu PENDANT le read */
        pthread_join(th, 0);
        if (deja) chevauche++;
        tours++;
        if (n > 0) for (uint32_t i = 0; i < (uint32_t)n / 4; i++) if (t[i] != motif(i)) { lus_justes = 0; break; }
        /* le nouveau fichier n'a rien lu : sa position doit etre 0 */
        if (fd_autre < 0 || lseek(fd_autre, 0, SEEK_CUR) != 0) positions_justes = 0;
        if (fd_autre >= 0) close(fd_autre);
    }
    free(t);
    unlink("/tmp/course-autre");
    printf("       %d close sur 4 arrive(s) pendant la lecture\n", chevauche);
    essai(tours == 4 && lus_justes, "close pendant read : la lecture finit, les octets lus sont justes");
    essai(positions_justes, "close pendant read : le fichier ouvert ensuite n'est pas touche");
}

/* ---------- 1b. close pendant un read bloque sur un tube ----------
 * Un thread attend des donnees dans un tube ; un autre ferme ce descripteur, puis ecrit.
 * Comme Linux : le read en cours tient son fichier ouvert, il recoit les donnees, et
 * l'ecriture trouve encore un lecteur. Sans cela, l'objet serait libere sous le read.
 * Rien ne dit au programme que le lecteur dort deja dans read : sur une machine figee un
 * instant (la CI), le close peut passer avant. Le read repond alors EBADF, comme sous
 * Linux, et l'essai n'a rien essaye : on recommence (seulement dans ce cas). */
static int tube[2];
static volatile int lu_tube, entre_tube, erreur_tube;
static char recu[16];
static void *lecteur_tube(void *arg) {
    (void)arg;
    entre_tube = 1;
    int n = (int)read(tube[0], recu, sizeof recu);
    erreur_tube = n < 0 ? errno : 0;
    lu_tube = n;
    return 0;
}

static void close_pendant_read_tube(void) {
    int juste = 0, tours = 0;
    signal(SIGPIPE, SIG_IGN);
    while (!juste && tours < 5) {
        tours++;
        if (pipe(tube) != 0) break;
        lu_tube = -2; entre_tube = 0; erreur_tube = 0;
        memset(recu, 0, sizeof recu);
        pthread_t th;
        pthread_create(&th, 0, lecteur_tube, 0);
        while (!entre_tube) usleep(1000);
        usleep(50000);                          /* le lecteur est endormi dans read */
        int ferme_ok = close(tube[0]) == 0;
        ssize_t e = write(tube[1], "bonjour", 7);
        for (int i = 0; i < 100 && lu_tube == -2; i++) usleep(10000);
        juste = ferme_ok && e == 7 && lu_tube == 7 && memcmp(recu, "bonjour", 7) == 0;
        int trop_tard = lu_tube == -1 && erreur_tube == EBADF;    /* read a commence apres le close */
        if (!juste) printf("       tour %d : close %d, write %d, read %d (errno %d)\n", tours, ferme_ok, (int)e, lu_tube, erreur_tube);
        close(tube[1]);
        for (int i = 0; i < 100 && lu_tube == -2; i++) usleep(10000);
        if (lu_tube == -2) break;               /* le lecteur dort encore : on ne peut pas l'attendre */
        pthread_join(th, 0);
        if (!trop_tard) break;
    }
    essai(juste, "close pendant un read bloque sur un tube : le read recoit les donnees (objet tenu, comme Linux)");
    signal(SIGPIPE, SIG_DFL);
}

/* ---------- 2. munmap pendant read ---------- */
static char *tampon_cible;
static void *retireur(void *arg) {
    (void)arg;
    while (!depart) { }
    munmap(tampon_cible, TAILLE);
    return 0;
}

static void munmap_pendant_read(void) {
    int survivant = 1, coupe = 0;
    for (int k = 0; k < 4; k++) {
        tampon_cible = mmap(0, TAILLE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (tampon_cible == MAP_FAILED) { survivant = 0; break; }
        memset(tampon_cible, 0, TAILLE);
        if (!vider_cache()) { survivant = 0; break; }
        int fd = open(GROS, O_RDONLY);
        depart = 0;
        pthread_t th;
        pthread_create(&th, 0, retireur, 0);
        depart = 1;
        ssize_t n = read(fd, tampon_cible, TAILLE);
        pthread_join(th, 0);
        close(fd);
        if (n != TAILLE) coupe++;          /* -1 (EFAULT) ou une lecture partielle : attendu */
    }
    essai(survivant, "munmap pendant read : le noyau tient (copie sure, pas de plantage)");
    printf("       %d lecture(s) sur 4 coupee(s) par le munmap\n", coupe);
}

/* ---------- 3. plusieurs processus en meme temps ---------- */
static int enfant(int moi) {
    char chemin[64];
    uint32_t *t = malloc(1024 * 1024), *l = malloc(1024 * 1024);
    if (!t || !l) return 1;
    for (int tour = 0; tour < 3; tour++) {
        snprintf(chemin, sizeof chemin, "/tmp/course-%d-%d", moi, tour);
        for (uint32_t i = 0; i < 262144; i++) t[i] = motif(i) ^ (uint32_t)(moi * 7919 + tour);
        int fd = open(chemin, O_RDWR | O_CREAT | O_TRUNC, 0644);
        if (fd < 0) return 2;
        for (int m = 0; m < 16; m++)              /* par morceaux de 64 Ko, pour se croiser souvent */
            if (write(fd, (char *)t + m * 65536, 65536) != 65536) return 3;
        if (fsync(fd) != 0) return 4;
        vider_cache();
        if (pread(fd, l, 1024 * 1024, 0) != 1024 * 1024) return 5;
        if (memcmp(t, l, 1024 * 1024)) return 6;
        close(fd);
        if (unlink(chemin) != 0) return 7;
    }
    return 0;
}

static void processus_ensemble(void) {
    pid_t p[3];
    for (int i = 0; i < 3; i++) {
        p[i] = fork();
        if (p[i] == 0) _exit(enfant(i));
    }
    int justes = 0;
    for (int i = 0; i < 3; i++) {
        int s = 0;
        if (p[i] > 0 && waitpid(p[i], &s, 0) == p[i] && WIFEXITED(s) && WEXITSTATUS(s) == 0) justes++;
        else printf("       enfant %d : etat %x\n", i, s);
    }
    essai(justes == 3, "3 processus ecrivent, relisent (cache vide) et effacent en meme temps : tout est juste");
}

int main(void) {
    printf("course : le noyau dort en attendant le disque, les autres tirent le tapis\n");
    if (!preparer()) { printf("  [ECHEC] preparer %s\n", GROS); return 1; }
    close_pendant_read();
    close_pendant_read_tube();
    munmap_pendant_read();
    processus_ensemble();
    unlink(GROS);
    printf("course : %s\n", echecs ? "ECHEC" : "tout est juste");
    return echecs ? 1 : 0;
}
