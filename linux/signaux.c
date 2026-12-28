/* SPDX-License-Identifier: GPL-3.0-or-later */
/* signaux : essai des signaux POSIX (programme Linux standard, glibc).
 * Code de sortie 0 si tout se passe comme sous Linux. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <setjmp.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#include <sys/wait.h>

static int echecs;
static volatile sig_atomic_t recu, recu_info, enfants_finis;
static sigjmp_buf retour;

static void verifier(int ok, const char *quoi) {
    printf("  %s %s\n", ok ? "[ok]   " : "[ECHEC]", quoi);
    if (!ok) echecs++;
}

static void gestionnaire(int sig) { recu = sig; }
static void gestionnaire_info(int sig, siginfo_t *info, void *uc) {
    (void)uc;
    recu_info = (info->si_signo == sig) ? sig : -1;
}
static void faute(int sig) { siglongjmp(retour, sig); }
static void fin_enfant(int sig) { (void)sig; enfants_finis++; }

int main(void) {
    printf("signaux : essais des signaux POSIX\n");
    fflush(stdout);
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);

    /* 1. un gestionnaire simple ; les registres et la virgule flottante survivent */
    sa.sa_handler = gestionnaire;
    sigaction(SIGUSR1, &sa, NULL);
    volatile double x = 1.5;
    kill(getpid(), SIGUSR1);
    verifier(recu == SIGUSR1 && x * 2 == 3.0, "kill(soi-meme, SIGUSR1) : le gestionnaire est appele");

    /* 2. SA_SIGINFO : le gestionnaire recoit les details */
    sa.sa_sigaction = gestionnaire_info;
    sa.sa_flags = SA_SIGINFO;
    sigaction(SIGUSR2, &sa, NULL);
    raise(SIGUSR2);
    verifier(recu_info == SIGUSR2, "SA_SIGINFO : siginfo_t rempli (si_signo)");

    /* 3. bloquer, voir le signal en attente, debloquer */
    sigset_t m, attente;
    sigemptyset(&m); sigaddset(&m, SIGUSR1);
    recu = 0;
    sigprocmask(SIG_BLOCK, &m, NULL);
    kill(getpid(), SIGUSR1);
    sigpending(&attente);
    int bloque = recu == 0 && sigismember(&attente, SIGUSR1);
    sigprocmask(SIG_UNBLOCK, &m, NULL);
    verifier(bloque && recu == SIGUSR1, "sigprocmask : bloque, en attente, puis livre au deblocage");

    /* 4. tuer un enfant : waitpid voit le signal */
    int statut;
    pid_t p = fork();
    if (p == 0) { for (;;) pause(); }
    usleep(20000);
    kill(p, SIGTERM);
    waitpid(p, &statut, 0);
    verifier(WIFSIGNALED(statut) && WTERMSIG(statut) == SIGTERM, "kill(enfant, SIGTERM) : WTERMSIG = 15");

    /* 5. l'enfant attrape SIGTERM et sort proprement. SIGTERM reste bloque sauf
     * pendant sigsuspend : avec "while (!recu) pause()", un signal arrive entre le
     * test et pause() serait deja traite, et pause() attendrait pour toujours
     * (la course classique ; l'essai d'endurance l'a fait sortir). */
    int pret[2];
    pipe(pret);
    recu = 0;
    p = fork();
    if (p == 0) {
        sigset_t bloque, vide;
        sigemptyset(&bloque); sigaddset(&bloque, SIGTERM);
        sigemptyset(&vide);
        sigprocmask(SIG_BLOCK, &bloque, 0);
        signal(SIGTERM, gestionnaire);
        write(pret[1], "!", 1);                 /* "mon gestionnaire est en place" */
        while (!recu) sigsuspend(&vide);
        _exit(recu == SIGTERM ? 42 : 1);
    }
    char c;
    read(pret[0], &c, 1);
    close(pret[0]); close(pret[1]);
    kill(p, SIGTERM);
    waitpid(p, &statut, 0);
    verifier(WIFEXITED(statut) && WEXITSTATUS(statut) == 42, "sigsuspend reveille par un signal attrape");

    /* 6. SIGPIPE : ecrire dans un tube sans lecteur tue le processus */
    int t[2];
    p = fork();
    if (p == 0) {
        pipe(t); close(t[0]);
        write(t[1], "x", 1);
        _exit(0);
    }
    waitpid(p, &statut, 0);
    verifier(WIFSIGNALED(statut) && WTERMSIG(statut) == SIGPIPE, "SIGPIPE tue l'ecrivain d'un tube sans lecteur");

    signal(SIGPIPE, SIG_IGN);
    pipe(t); close(t[0]);
    verifier(write(t[1], "x", 1) == -1 && errno == EPIPE, "SIGPIPE ignore : write renvoie EPIPE");
    close(t[1]);

    /* 7. une faute de memoire attrapee (SIGSEGV + siglongjmp) */
    signal(SIGSEGV, faute);
    int s = sigsetjmp(retour, 1);
    if (s == 0) { volatile int *nul = NULL; *nul = 1; }
    verifier(s == SIGSEGV, "SIGSEGV attrape : le programme survit a sa faute");

    /* 8. SIGCHLD a chaque enfant termine */
    signal(SIGCHLD, fin_enfant);
    for (int i = 0; i < 3; i++) if (fork() == 0) _exit(0);
    int attendus = 0;
    for (int i = 0; i < 3; i++) { while (wait(NULL) < 0 && errno == EINTR) { } attendus++; }
    /* comme sous Linux, des SIGCHLD simultanes peuvent se fondre en un seul */
    verifier(enfants_finis >= 1 && attendus == 3, "SIGCHLD recu quand les enfants se terminent");
    signal(SIGCHLD, SIG_DFL);

    /* 9. sleep interrompu par un signal (sans SA_RESTART) : EINTR */
    sa.sa_handler = gestionnaire;
    sa.sa_flags = 0;
    sigaction(SIGUSR1, &sa, NULL);
    pid_t parent = getpid();
    p = fork();
    if (p == 0) { usleep(50000); kill(parent, SIGUSR1); _exit(0); }
    struct timespec dodo = { 5, 0 }, reste;
    time_t avant = time(NULL);
    int r = nanosleep(&dodo, &reste);
    int e = errno;
    waitpid(p, NULL, 0);
    verifier(r == -1 && e == EINTR && time(NULL) - avant < 3, "nanosleep de 5 s interrompu : EINTR");

    /* 10. SA_RESTART : un read bloque reprend tout seul apres le gestionnaire */
    sa.sa_flags = SA_RESTART;
    sigaction(SIGUSR1, &sa, NULL);
    pipe(t);
    recu = 0;                 /* avant le fork : sur une machine tres lente, le signal de l'enfant peut arriver avant la ligne d'apres */
    p = fork();
    if (p == 0) {
        close(t[0]);
        usleep(30000); kill(parent, SIGUSR1);
        usleep(30000); write(t[1], "ok", 2);
        _exit(0);
    }
    close(t[1]);
    char tampon[8] = {0};
    r = read(t[0], tampon, sizeof tampon);
    e = errno;
    waitpid(p, NULL, 0);
    verifier(r == 2 && recu == SIGUSR1 && strcmp(tampon, "ok") == 0, "SA_RESTART : read() reprend apres le gestionnaire");
    if (r != 2 || recu != SIGUSR1) printf("    (read a rendu %d, errno %d, signal recu %d)\n", r, e, (int)recu);
    close(t[0]);

    /* 11. abort() : SIGABRT */
    p = fork();
    if (p == 0) abort();
    waitpid(p, &statut, 0);
    verifier(WIFSIGNALED(statut) && WTERMSIG(statut) == SIGABRT, "abort() : SIGABRT");

    printf("signaux : %s\n", echecs ? "des essais ont echoue" : "tout est juste");
    return echecs;
}
