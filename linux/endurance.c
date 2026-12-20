/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - un tour d'endurance (programme Linux ordinaire : gcc + glibc).
 * Le noyau le lance plusieurs fois en meme temps, tour apres tour, pendant des
 * minutes ou des heures (option endurance=N), et verifie apres chaque tour que
 * toute sa memoire est revenue. Un tour melange ce qu'un vrai systeme fait :
 * fichiers (ecrire, relire, ajouter, couper, renommer, supprimer), processus
 * (fork, execve, waitpid), tube de 1 Mo, threads avec mutex et malloc,
 * mmap anonyme et partage sur fichier, paire de sockets.
 * Chaque instance travaille dans son propre dossier : /tmp/endurance-<pid>.
 * Code de sortie : 0 si tout est juste, sinon le nombre d'erreurs. */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static int erreurs;
static uint32_t graine;
static char dossier[64];

#define VERIFIER(c, quoi) do { if (!(c)) { erreurs++; \
    printf("endurance %d : ECHEC %s (errno %d)\n", (int)getpid(), quoi, errno); } } while (0)

static uint32_t hasard(void) {             /* xorshift : assez bon pour choisir des tailles */
    graine ^= graine << 13; graine ^= graine >> 17; graine ^= graine << 5;
    return graine;
}

/* L'octet attendu a la position p du fichier n : on peut verifier sans rien garder */
static unsigned char motif(int n, uint32_t p) { return (unsigned char)(p * 31 + n * 7 + (p >> 9)); }

static void remplir(unsigned char *b, int n, uint32_t debut, uint32_t taille) {
    for (uint32_t i = 0; i < taille; i++) b[i] = motif(n, debut + i);
}

static int verifier_contenu(const unsigned char *b, int n, uint32_t debut, uint32_t taille) {
    for (uint32_t i = 0; i < taille; i++) if (b[i] != motif(n, debut + i)) return 0;
    return 1;
}

/* ---------- Fichiers ---------- */
#define NB_FICHIERS 24
static unsigned char tampon[256 * 1024];
static uint32_t ko_ecrits;

static void fichiers(void) {
    uint32_t tailles[NB_FICHIERS];
    char nom[96], nom2[96];
    for (int n = 0; n < NB_FICHIERS; n++) {
        tailles[n] = hasard() % (200 * 1024) + 1;
        snprintf(nom, sizeof nom, "%s/f%d", dossier, n);
        int fd = open(nom, O_CREAT | O_EXCL | O_WRONLY, 0644);
        VERIFIER(fd >= 0, "open O_CREAT");
        if (fd < 0) continue;
        /* en morceaux de tailles au hasard, pas alignes sur les blocs */
        uint32_t fait = 0;
        while (fait < tailles[n]) {
            uint32_t m = hasard() % 70000 + 1;
            if (m > tailles[n] - fait) m = tailles[n] - fait;
            remplir(tampon, n, fait, m);
            VERIFIER(write(fd, tampon, m) == (ssize_t)m, "write");
            fait += m;
        }
        ko_ecrits += tailles[n] / 1024;
        VERIFIER(close(fd) == 0, "close");
    }
    for (int n = 0; n < NB_FICHIERS; n++) {              /* relire tout, octet par octet */
        snprintf(nom, sizeof nom, "%s/f%d", dossier, n);
        struct stat st;
        VERIFIER(stat(nom, &st) == 0 && st.st_size == (off_t)tailles[n], "stat : la taille");
        int fd = open(nom, O_RDONLY);
        VERIFIER(fd >= 0, "open en lecture");
        if (fd < 0) continue;
        ssize_t lu = read(fd, tampon, sizeof tampon);
        VERIFIER(lu == (ssize_t)tailles[n] && verifier_contenu(tampon, n, 0, tailles[n]), "relire le contenu");
        close(fd);
    }
    /* ajouter a la fin, couper, reecrire au milieu (pread / pwrite) */
    for (int n = 0; n < NB_FICHIERS; n += 3) {
        snprintf(nom, sizeof nom, "%s/f%d", dossier, n);
        int fd = open(nom, O_RDWR | O_APPEND);
        VERIFIER(fd >= 0, "open O_APPEND");
        if (fd < 0) continue;
        remplir(tampon, n, tailles[n], 5000);
        VERIFIER(write(fd, tampon, 5000) == 5000, "write en fin (O_APPEND)");
        uint32_t coupe = tailles[n] / 2;
        VERIFIER(ftruncate(fd, coupe) == 0, "ftruncate");
        close(fd);
        fd = open(nom, O_RDWR);
        uint32_t milieu = coupe / 3, m = coupe - milieu < 3000 ? coupe - milieu : 3000;
        remplir(tampon, n, milieu, m);
        VERIFIER(pwrite(fd, tampon, m, milieu) == (ssize_t)m, "pwrite au milieu");
        memset(tampon, 0, coupe + 10);
        VERIFIER(pread(fd, tampon, coupe + 10, 0) == (ssize_t)coupe && verifier_contenu(tampon, n, 0, coupe),
                 "pread apres ftruncate et pwrite");
        close(fd);
    }
    for (int n = 0; n < NB_FICHIERS; n++) {              /* renommer puis supprimer */
        snprintf(nom, sizeof nom, "%s/f%d", dossier, n);
        snprintf(nom2, sizeof nom2, "%s/r%d", dossier, n);
        VERIFIER(rename(nom, nom2) == 0, "rename");
        VERIFIER(access(nom, F_OK) != 0, "l'ancien nom a disparu");
        VERIFIER(unlink(nom2) == 0, "unlink");
    }
}

/* ---------- Processus ---------- */
static void processus(void) {
    pid_t enfants[8];
    for (int i = 0; i < 8; i++) {
        enfants[i] = fork();
        VERIFIER(enfants[i] >= 0, "fork");
        if (enfants[i] == 0) {
            char *m = malloc(64 * 1024 * (i + 1));     /* un peu de memoire, puis on part */
            if (!m) _exit(99);
            memset(m, i, 64 * 1024 * (i + 1));
            _exit(10 + i);
        }
    }
    for (int i = 0; i < 8; i++) {
        int etat = 0;
        if (enfants[i] <= 0) continue;
        VERIFIER(waitpid(enfants[i], &etat, 0) == enfants[i] && WIFEXITED(etat) && WEXITSTATUS(etat) == 10 + i,
                 "waitpid : le bon code");
    }
    pid_t p = fork();                                    /* execve d'un vrai programme : BusyBox */
    if (p == 0) {
        char *argv[] = { "true", 0 };
        execve("/bin/true", argv, 0);
        _exit(98);
    }
    int etat = 0;
    VERIFIER(p > 0 && waitpid(p, &etat, 0) == p && WIFEXITED(etat) && WEXITSTATUS(etat) == 0, "fork + execve /bin/true");
}

/* ---------- Tube de 1 Mo ---------- */
static void tube(void) {
    int t[2];
    VERIFIER(pipe(t) == 0, "pipe");
    pid_t p = fork();
    if (p == 0) {
        close(t[0]);
        unsigned char b[3000];
        uint32_t fait = 0;
        while (fait < 1024 * 1024) {
            uint32_t m = 1024 * 1024 - fait < sizeof b ? 1024 * 1024 - fait : sizeof b;
            remplir(b, 5, fait, m);
            if (write(t[1], b, m) != (ssize_t)m) _exit(1);
            fait += m;
        }
        _exit(0);
    }
    close(t[1]);
    uint32_t recu = 0;
    int bon = 1;
    ssize_t n;
    unsigned char b[4096];
    while ((n = read(t[0], b, sizeof b)) > 0) {
        if (!verifier_contenu(b, 5, recu, (uint32_t)n)) bon = 0;
        recu += (uint32_t)n;
    }
    close(t[0]);
    int etat = 0;
    VERIFIER(p > 0 && waitpid(p, &etat, 0) == p && WIFEXITED(etat) && WEXITSTATUS(etat) == 0, "l'ecrivain du tube");
    VERIFIER(recu == 1024 * 1024 && bon, "1 Mo par le tube, dans l'ordre");
}

/* ---------- Threads ---------- */
static pthread_mutex_t verrou = PTHREAD_MUTEX_INITIALIZER;
static long compteur;

static void *travailleur(void *arg) {
    uint32_t g = (uint32_t)(uintptr_t)arg * 2654435761u + 1;
    for (int i = 0; i < 2000; i++) {
        g ^= g << 13; g ^= g >> 17; g ^= g << 5;
        char *m = malloc(g % 9000 + 16);              /* le tas de la glibc, partage entre threads */
        if (m) { m[0] = 1; free(m); }
        pthread_mutex_lock(&verrou);
        compteur++;
        pthread_mutex_unlock(&verrou);
    }
    return 0;
}

static void threads(void) {
    pthread_t t[4];
    compteur = 0;
    int crees = 0;
    for (int i = 0; i < 4; i++) if (pthread_create(&t[i], 0, travailleur, (void *)(uintptr_t)(i + 1)) == 0) crees++;
    VERIFIER(crees == 4, "pthread_create");
    for (int i = 0; i < crees; i++) pthread_join(t[i], 0);
    VERIFIER(compteur == 2000L * crees, "4 threads, mutex : le compte est juste");
}

/* ---------- Memoire ---------- */
static void memoire(void) {
    for (int i = 0; i < 4; i++) {
        size_t taille = (size_t)(hasard() % 6 + 2) * 1024 * 1024;
        unsigned char *m = mmap(0, taille, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        VERIFIER(m != MAP_FAILED, "mmap anonyme");
        if (m == MAP_FAILED) continue;
        for (size_t p = 0; p < taille; p += 4096) m[p] = (unsigned char)(p >> 12);
        int bon = 1;
        for (size_t p = 0; p < taille; p += 4096) if (m[p] != (unsigned char)(p >> 12)) bon = 0;
        VERIFIER(bon, "mmap anonyme : relire chaque page");
        VERIFIER(munmap(m, taille) == 0, "munmap");
    }
    /* MAP_SHARED sur un fichier : ce qu'on ecrit en memoire arrive dans le fichier */
    char nom[96];
    snprintf(nom, sizeof nom, "%s/partage", dossier);
    int fd = open(nom, O_CREAT | O_RDWR | O_TRUNC, 0644);
    VERIFIER(fd >= 0 && ftruncate(fd, 64 * 1024) == 0, "fichier pour MAP_SHARED");
    unsigned char *m = mmap(0, 64 * 1024, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    VERIFIER(m != MAP_FAILED, "mmap MAP_SHARED");
    if (m != MAP_FAILED) {
        remplir(m, 9, 0, 64 * 1024);
        VERIFIER(msync(m, 64 * 1024, MS_SYNC) == 0, "msync");
        VERIFIER(munmap(m, 64 * 1024) == 0, "munmap partage");
        VERIFIER(pread(fd, tampon, 64 * 1024, 0) == 64 * 1024 && verifier_contenu(tampon, 9, 0, 64 * 1024),
                 "MAP_SHARED : le fichier a recu les octets");
    }
    if (fd >= 0) close(fd);
    unlink(nom);
}

/* ---------- Sockets ---------- */
static void sockets(void) {
    int s[2];
    VERIFIER(socketpair(AF_UNIX, SOCK_STREAM, 0, s) == 0, "socketpair");
    pid_t p = fork();
    if (p == 0) {                                        /* l'enfant renvoie ce qu'il recoit */
        close(s[0]);
        char b[512];
        ssize_t n;
        while ((n = read(s[1], b, sizeof b)) > 0) if (write(s[1], b, n) != n) _exit(1);
        _exit(0);
    }
    close(s[1]);
    int bon = 1;
    for (int i = 0; i < 200; i++) {
        char envoi[64], recu[64];
        int n = snprintf(envoi, sizeof envoi, "message %d de %d", i, (int)getpid());
        if (write(s[0], envoi, n) != n) { bon = 0; break; }
        int r = 0;
        while (r < n) { ssize_t k = read(s[0], recu + r, n - r); if (k <= 0) break; r += k; }
        if (r != n || memcmp(envoi, recu, n)) { bon = 0; break; }
    }
    close(s[0]);
    int etat = 0;
    VERIFIER(p > 0 && waitpid(p, &etat, 0) == p && WIFEXITED(etat) && WEXITSTATUS(etat) == 0, "l'echo des sockets");
    VERIFIER(bon, "200 allers-retours par une paire de sockets");
}

int main(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    graine = (uint32_t)getpid() * 2654435761u ^ (uint32_t)t.tv_nsec ^ 0x9E3779B9u;
    if (!graine) graine = 1;
    snprintf(dossier, sizeof dossier, "/tmp/endurance-%d", (int)getpid());
    VERIFIER(mkdir(dossier, 0755) == 0, "mkdir");

    fichiers();
    processus();
    tube();
    threads();
    memoire();
    sockets();

    VERIFIER(rmdir(dossier) == 0, "rmdir : le dossier est vide a la fin");
    printf("endurance %d : %s (%u Ko ecrits)\n", (int)getpid(), erreurs ? "ECHEC" : "tour juste", ko_ecrits);
    return erreurs;
}
