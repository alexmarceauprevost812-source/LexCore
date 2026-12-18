/* SPDX-License-Identifier: GPL-3.0-or-later */
/* partage : essai de la memoire partagee entre processus (mmap MAP_SHARED).
 * C'est ce dont wineserver et les programmes Wine se servent pour se parler.
 * Code de sortie 0 si tout se passe comme sous Linux. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/wait.h>

static int echecs;

static void verifier(int ok, const char *quoi) {
    printf("  %s %s\n", ok ? "[ok]   " : "[ECHEC]", quoi);
    if (!ok) echecs++;
}

static int attendre(pid_t p) {
    int statut;
    if (waitpid(p, &statut, 0) != p || !WIFEXITED(statut)) return -1;
    return WEXITSTATUS(statut);
}

int main(void) {
    printf("partage : essais de la memoire partagee\n");
    fflush(stdout);

    /* 1. anonyme : MAP_SHARED est vu par le parent, MAP_PRIVATE non */
    int *commun = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    int *prive = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    *commun = 1; *prive = 1;
    pid_t p = fork();
    if (p == 0) { *commun = 42; *prive = 42; _exit(0); }
    attendre(p);
    verifier(commun != MAP_FAILED && *commun == 42, "MAP_SHARED anonyme : le parent voit ce que l'enfant ecrit");
    verifier(*prive == 1, "MAP_PRIVATE anonyme : chacun garde sa copie");

    /* 2. un verrou pthread partage entre deux processus (futex sur memoire partagee) */
    struct zone { pthread_mutex_t verrou; long total; } *z =
        mmap(NULL, sizeof *z, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    pthread_mutexattr_t attr;
    pthread_mutexattr_init(&attr);
    pthread_mutexattr_setpshared(&attr, PTHREAD_PROCESS_SHARED);
    pthread_mutex_init(&z->verrou, &attr);
    z->total = 0;
    p = fork();
    for (int i = 0; i < 50000; i++) {
        pthread_mutex_lock(&z->verrou);
        long v = z->total;
        if (i % 2500 == 0) sched_yield();      /* pour que les deux processus se croisent */
        z->total = v + 1;
        pthread_mutex_unlock(&z->verrou);
    }
    if (p == 0) _exit(0);
    attendre(p);
    verifier(z->total == 100000, "verrou PTHREAD_PROCESS_SHARED : 2 processus x 50000 = 100000");

    /* 3. un fichier partage : deux processus, deux mmap, les memes pages */
    const char *chemin = "/essais/partage.bin";
    unlink(chemin);
    int fd = open(chemin, O_RDWR | O_CREAT | O_TRUNC, 0644);
    int t = ftruncate(fd, 8192);
    char *f = mmap(NULL, 8192, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (f != MAP_FAILED) strcpy(f, "ecrit par le parent");
    p = fork();
    if (p == 0) {
        int fd2 = open(chemin, O_RDWR);        /* son propre open, son propre mmap */
        char *g = mmap(NULL, 8192, PROT_READ | PROT_WRITE, MAP_SHARED, fd2, 0);
        if (g == MAP_FAILED) _exit(1);
        strcpy(g + 4096, "ecrit par l'enfant");
        _exit(strcmp(g, "ecrit par le parent") == 0 ? 0 : 2);
    }
    int code = attendre(p);
    verifier(fd >= 0 && t == 0 && f != MAP_FAILED && code == 0 && strcmp(f + 4096, "ecrit par l'enfant") == 0,
             "fichier MAP_SHARED : deux processus, deux mmap, les memes octets");

    /* 4. msync : read() voit ce qui a ete ecrit en memoire */
    char lu[32] = { 0 };
    int s = msync(f, 8192, MS_SYNC);
    pread(fd, lu, sizeof lu - 1, 4096);
    verifier(s == 0 && strcmp(lu, "ecrit par l'enfant") == 0, "msync : le contenu est dans le fichier");

    /* 5. munmap du dernier : le contenu retourne au fichier */
    strcpy(f + 100, "apres munmap");
    munmap(f, 8192);
    memset(lu, 0, sizeof lu);
    pread(fd, lu, 12, 100);
    verifier(strcmp(lu, "apres munmap") == 0, "dernier munmap : le fichier est reecrit");
    close(fd);

    /* 6. fichier temporaire supprime, partage par son descripteur (facon wineserver) */
    fd = open("/essais/temporaire.bin", O_RDWR | O_CREAT | O_TRUNC, 0600);
    ftruncate(fd, 4096);
    char *a = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    unlink("/essais/temporaire.bin");          /* il n'a plus de nom, mais fd le tient */
    p = fork();
    if (p == 0) {
        char *b = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (b == MAP_FAILED) _exit(1);
        strcpy(b, "par le descripteur");
        _exit(0);
    }
    code = attendre(p);
    verifier(a != MAP_FAILED && code == 0 && strcmp(a, "par le descripteur") == 0,
             "fichier supprime, partage par son descripteur apres fork");
    munmap(a, 4096);
    close(fd);

    /* 7. lecture seule : pas de MAP_SHARED en ecriture */
    fd = open(chemin, O_RDONLY);
    void *x = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    verifier(x == MAP_FAILED && errno == EACCES, "fichier ouvert en lecture seule : EACCES en ecriture partagee");
    close(fd);
    unlink(chemin);

    /* 8. shm_open : memoire partagee nommee, dans /dev/shm */
    int m = shm_open("/lexcore-essai", O_RDWR | O_CREAT | O_EXCL, 0600);
    int tr = m >= 0 ? ftruncate(m, 4096) : -1;
    char *sm = tr == 0 ? mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, m, 0) : MAP_FAILED;
    p = fork();
    if (p == 0) {
        int m2 = shm_open("/lexcore-essai", O_RDWR, 0);
        char *s2 = m2 >= 0 ? mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, m2, 0) : MAP_FAILED;
        if (s2 == MAP_FAILED) _exit(1);
        strcpy(s2, "par shm_open");
        _exit(0);
    }
    code = attendre(p);
    verifier(sm != MAP_FAILED && code == 0 && strcmp(sm, "par shm_open") == 0, "shm_open dans /dev/shm, partage entre deux processus");
    if (sm != MAP_FAILED) munmap(sm, 4096);
    if (m >= 0) close(m);
    verifier(shm_unlink("/lexcore-essai") == 0, "shm_unlink");

    /* 9. prctl : le nom du processus (Wine le change) */
    char nom[16] = { 0 };
    prctl(PR_SET_NAME, "essai-partage");
    prctl(PR_GET_NAME, nom);
    verifier(strcmp(nom, "essai-partage") == 0, "prctl PR_SET_NAME / PR_GET_NAME");

    printf("partage : %s\n", echecs ? "des essais ont echoue" : "tout est juste");
    return echecs;
}
