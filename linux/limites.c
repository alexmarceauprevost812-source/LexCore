/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - essai des limites par processus (setrlimit, getrlimit, prlimit).
 * Chaque limite est posee dans un enfant (fork), pour ne pas gener la suite :
 * fichiers ouverts (EMFILE), espace d'adresses (mmap ENOMEM), tas (brk),
 * processeur (SIGXCPU puis SIGKILL). Elles sont heritees au fork et gardees
 * par execve, comme sous Linux. Code de sortie 0 si tout est juste. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/wait.h>

static int echecs;
static void verifier(int ok, const char *quoi) {
    printf("  [%s] %s\n", ok ? "ok" : "ECHEC", quoi);
    if (!ok) echecs++;
}

/* Lance f() dans un enfant ; rend son statut de waitpid */
static int dans_un_enfant(int (*f)(void)) {
    fflush(stdout);
    pid_t p = fork();
    if (p == 0) _exit(f());
    int st = 0;
    waitpid(p, &st, 0);
    return st;
}

static int limite(int quoi, rlim_t douce, rlim_t dure) {
    struct rlimit l = { douce, dure };
    return setrlimit(quoi, &l);
}

/* ---- fichiers ouverts ---- */
static int enfant_fichiers(void) {
    if (limite(RLIMIT_NOFILE, 10, 20) != 0) return 1;
    int ouverts = 0, fd;
    while ((fd = open("/etc/hostname", O_RDONLY)) >= 0) { ouverts++; if (fd >= 10) return 2; }
    if (errno != EMFILE || ouverts < 1) return 3;            /* jusqu a 10 descripteurs en tout */
    if (dup2(0, 15) != -1 || errno != EBADF) return 4;
    if (fcntl(0, F_DUPFD, 12) != -1 || errno != EINVAL) return 5;
    if (limite(RLIMIT_NOFILE, 30, 20) != -1 || errno != EINVAL) return 6;   /* douce > dure */
    if (limite(RLIMIT_NOFILE, 15, 15) != 0) return 7;        /* on peut baisser la dure */
    if ((fd = open("/etc/hostname", O_RDONLY)) < 10 || fd >= 15) return 8;
    return 0;
}

/* ---- espace d'adresses ---- */
static int enfant_memoire(void) {
    if (limite(RLIMIT_AS, 64u << 20, 64u << 20) != 0) return 1;
    void *gros = mmap(0, 100u << 20, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (gros != MAP_FAILED || errno != ENOMEM) return 2;
    void *petit = mmap(0, 1u << 20, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (petit == MAP_FAILED) return 3;
    memset(petit, 1, 1u << 20);
    if (malloc(100u << 20) != 0) return 4;                    /* ni brk ni mmap ne passent */
    return 0;
}

/* ---- tas (brk) ---- */
static int enfant_tas(void) {
    if (limite(RLIMIT_DATA, 1u << 20, 1u << 20) != 0) return 1;
    if (sbrk(4u << 20) != (void *)-1 || errno != ENOMEM) return 2;
    if (sbrk(4096) == (void *)-1) return 3;                   /* un petit morceau passe toujours */
    return 0;
}

/* ---- processeur ---- */
static int tube_cpu[2];
static void sur_xcpu(int s) { (void)s; if (write(tube_cpu[1], "X", 1) != 1) _exit(9); }
static int enfant_cpu(void) {
    signal(SIGXCPU, sur_xcpu);
    if (limite(RLIMIT_CPU, 1, 2) != 0) return 1;
    for (volatile uint32_t i = 0;; i++) { }                   /* tourne jusqu'au SIGKILL */
    return 2;
}

/* ---- heritage par execve ---- */
static int enfant_exec(void) {
    if (limite(RLIMIT_NOFILE, 33, 40) != 0) return 1;
    execl("/bin/sh", "sh", "-c", "[ \"$(ulimit -n)\" = 33 ]", (char *)0);
    return 2;
}

int main(void) {
    printf("limites : setrlimit, getrlimit, prlimit\n");
    struct rlimit l;
    verifier(getrlimit(RLIMIT_NOFILE, &l) == 0 && l.rlim_cur >= 64 && l.rlim_cur == l.rlim_max,
             "getrlimit NOFILE : la taille de la table");
    verifier(getrlimit(RLIMIT_AS, &l) == 0 && l.rlim_cur == RLIM_INFINITY, "getrlimit AS : illimite au depart");
    verifier(getrlimit(99, &l) == -1 && errno == EINVAL, "ressource inconnue : EINVAL");

    int st = dans_un_enfant(enfant_fichiers);
    char m[120];
    snprintf(m, sizeof m, "NOFILE 10 : EMFILE au 11e, dup2/F_DUPFD au-dela refuses (code %d)", WEXITSTATUS(st));
    verifier(WIFEXITED(st) && WEXITSTATUS(st) == 0, m);

    st = dans_un_enfant(enfant_memoire);
    snprintf(m, sizeof m, "AS 64 Mo : mmap de 100 Mo ENOMEM, 1 Mo passe, malloc(100 Mo) NULL (code %d)", WEXITSTATUS(st));
    verifier(WIFEXITED(st) && WEXITSTATUS(st) == 0, m);

    st = dans_un_enfant(enfant_tas);
    snprintf(m, sizeof m, "DATA 1 Mo : sbrk de 4 Mo ENOMEM, 4 Ko passe (code %d)", WEXITSTATUS(st));
    verifier(WIFEXITED(st) && WEXITSTATUS(st) == 0, m);

    if (pipe(tube_cpu) == 0) {
        st = dans_un_enfant(enfant_cpu);
        close(tube_cpu[1]);
        char c = 0;
        int recu = read(tube_cpu[0], &c, 1) == 1 && c == 'X';
        close(tube_cpu[0]);
        verifier(recu, "CPU 1 s : SIGXCPU a la limite douce");
        verifier(WIFSIGNALED(st) && WTERMSIG(st) == SIGKILL, "CPU 2 s : SIGKILL a la limite dure");
    } else verifier(0, "pipe pour l'essai du processeur");

    st = dans_un_enfant(enfant_exec);
    verifier(WIFEXITED(st) && WEXITSTATUS(st) == 0, "la limite passe par fork et execve (ulimit -n de BusyBox : 33)");

    struct rlimit ancien, nouveau = { 50, 60 };
    pid_t moi = getpid();
    verifier(prlimit(moi, RLIMIT_NOFILE, &nouveau, &ancien) == 0 && getrlimit(RLIMIT_NOFILE, &l) == 0 &&
             l.rlim_cur == 50 && l.rlim_max == 60, "prlimit sur soi-meme : change et rend l'ancienne");
    printf("limites : %s\n", echecs ? "des essais ont echoue" : "tout est juste");
    return echecs;
}
