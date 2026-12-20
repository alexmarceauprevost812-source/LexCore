/* SPDX-License-Identifier: GPL-3.0-or-later */
/* minuteries : horloge precise, nanosleep, alarm, setitimer, et la memoire basse
 * (MAP_FIXED sous 8 Mo, grandes reservations comme le preloader de Wine).
 * Code de sortie 0 si tout se passe comme sous Linux. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <time.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <sys/wait.h>

#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif

static int echecs;

static void verifier(int ok, const char *quoi) {
    printf("  %s %s\n", ok ? "[ok]   " : "[ECHEC]", quoi);
    if (!ok) echecs++;
}

static int64_t ns_mono(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}

static volatile sig_atomic_t alarmes, virtuelles, profils;
static void sur_alrm(int s) { (void)s; alarmes++; }
static void sur_vt(int s) { (void)s; virtuelles++; }
static void sur_prof(int s) { (void)s; profils++; }

int main(void) {
    printf("minuteries : essais de l'horloge, des minuteries et de la memoire basse\n");
    fflush(stdout);
    struct sigaction sa = { 0 };

    /* 1. clock_gettime precise et jamais en arriere */
    int64_t avant = ns_mono(), pire = 0, plus_petit_pas = 1000000000;
    int recul = 0;
    for (int i = 0; i < 20000; i++) {
        int64_t t = ns_mono();
        if (t < avant) recul = 1;
        if (t > avant && t - avant < plus_petit_pas) plus_petit_pas = t - avant;
        if (t - avant > pire) pire = t - avant;
        avant = t;
    }
    verifier(!recul && plus_petit_pas < 1000000, "clock_gettime : jamais en arriere, precision sous la milliseconde");
    struct timespec res;
    clock_getres(CLOCK_MONOTONIC, &res);
    verifier(res.tv_sec == 0 && res.tv_nsec > 0 && res.tv_nsec < 1000000, "clock_getres : sous la milliseconde");
    struct timeval tv;
    gettimeofday(&tv, NULL);
    time_t maintenant = time(NULL);
    verifier(tv.tv_sec >= maintenant - 1 && tv.tv_sec <= maintenant + 1 && tv.tv_usec >= 0 && tv.tv_usec < 1000000,
             "gettimeofday d'accord avec time()");

    /* 2. nanosleep : jamais plus tot que demande */
    int64_t t0 = ns_mono();
    struct timespec un_ms = { 0, 1000000 }, d25 = { 0, 25000000 };
    nanosleep(&un_ms, NULL);
    int64_t e1 = ns_mono() - t0;
    t0 = ns_mono();
    nanosleep(&d25, NULL);
    int64_t e2 = ns_mono() - t0;
    verifier(e1 >= 1000000 && e1 < 40000000 && e2 >= 25000000 && e2 < 80000000,
             "nanosleep 1 ms et 25 ms : jamais plus tot, pas beaucoup plus tard");

    /* 3. clock_nanosleep TIMER_ABSTIME, sur les deux horloges */
    struct timespec fin;
    clock_gettime(CLOCK_MONOTONIC, &fin);
    fin.tv_nsec += 50000000;
    if (fin.tv_nsec >= 1000000000) { fin.tv_sec++; fin.tv_nsec -= 1000000000; }
    int r = clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &fin, NULL);
    struct timespec apres;
    clock_gettime(CLOCK_MONOTONIC, &apres);
    int ok1 = r == 0 && (apres.tv_sec > fin.tv_sec || (apres.tv_sec == fin.tv_sec && apres.tv_nsec >= fin.tv_nsec));
    clock_gettime(CLOCK_REALTIME, &fin);
    fin.tv_nsec += 50000000;
    if (fin.tv_nsec >= 1000000000) { fin.tv_sec++; fin.tv_nsec -= 1000000000; }
    r = clock_nanosleep(CLOCK_REALTIME, TIMER_ABSTIME, &fin, NULL);
    clock_gettime(CLOCK_REALTIME, &apres);
    int ok2 = r == 0 && (apres.tv_sec > fin.tv_sec || (apres.tv_sec == fin.tv_sec && apres.tv_nsec >= fin.tv_nsec));
    verifier(ok1 && ok2, "clock_nanosleep TIMER_ABSTIME : MONOTONIC et REALTIME, reveil apres l'heure dite");

    /* 4. setitimer ITIMER_REAL coupe un nanosleep : EINTR + le temps qui restait */
    sa.sa_handler = sur_alrm;
    sigaction(SIGALRM, &sa, NULL);
    struct itimerval it = { { 0, 0 }, { 0, 50000 } };    /* une fois, dans 50 ms */
    setitimer(ITIMER_REAL, &it, NULL);
    struct timespec long_ = { 2, 0 }, reste = { 0, 0 };
    errno = 0;
    r = nanosleep(&long_, &reste);
    verifier(r < 0 && errno == EINTR && alarmes == 1 && reste.tv_sec == 1 && reste.tv_nsec > 0,
             "setitimer 50 ms coupe nanosleep(2 s) : EINTR, il restait ~1,95 s");

    /* 5. ITIMER_REAL periodique, getitimer */
    alarmes = 0;
    struct itimerval per = { { 0, 20000 }, { 0, 20000 } }, lu;
    setitimer(ITIMER_REAL, &per, NULL);
    getitimer(ITIMER_REAL, &lu);
    t0 = ns_mono();
    while (alarmes < 5 && ns_mono() - t0 < 2000000000LL) pause();
    int64_t duree = ns_mono() - t0;
    struct itimerval zero = { { 0, 0 }, { 0, 0 } };
    setitimer(ITIMER_REAL, &zero, NULL);
    verifier(alarmes == 5 && duree >= 80000000 && duree < 400000000 && lu.it_interval.tv_usec == 20000,
             "setitimer periodique (20 ms) : 5 SIGALRM en ~100 ms, getitimer relit l'intervalle");

    /* 6. alarm : rend le temps qui restait de la precedente */
    unsigned a1 = alarm(5), a2 = alarm(0);
    verifier(a1 == 0 && a2 == 5, "alarm(5) puis alarm(0) : il restait 5 s");

    /* 7. ITIMER_VIRTUAL et ITIMER_PROF : le temps de calcul du programme */
    sa.sa_handler = sur_vt;  sigaction(SIGVTALRM, &sa, NULL);
    sa.sa_handler = sur_prof; sigaction(SIGPROF, &sa, NULL);
    struct itimerval v = { { 0, 0 }, { 0, 30000 } };
    setitimer(ITIMER_VIRTUAL, &v, NULL);
    setitimer(ITIMER_PROF, &v, NULL);
    t0 = ns_mono();
    volatile uint32_t x = 1;
    while ((!virtuelles || !profils) && ns_mono() - t0 < 3000000000LL) x = x * 1664525u + 1013904223u;
    verifier(virtuelles == 1 && profils == 1, "ITIMER_VIRTUAL et ITIMER_PROF : SIGVTALRM et SIGPROF pendant un calcul");

    /* 8. action par defaut de SIGALRM : tuer ; et fork n'herite pas des minuteries */
    pid_t pid = fork();
    if (pid == 0) {
        signal(SIGALRM, SIG_DFL);
        struct itimerval u = { { 0, 0 }, { 0, 30000 } };
        setitimer(ITIMER_REAL, &u, NULL);
        for (;;) pause();
    }
    int etat = 0;
    waitpid(pid, &etat, 0);
    int tue = WIFSIGNALED(etat) && WTERMSIG(etat) == SIGALRM;
    alarmes = 0;
    struct itimerval u = { { 0, 0 }, { 0, 60000 } };
    setitimer(ITIMER_REAL, &u, NULL);
    pid = fork();
    if (pid == 0) {
        struct timespec d = { 0, 200000000 };
        while (nanosleep(&d, &d) < 0) { }
        _exit(alarmes ? 1 : 0);                /* l'enfant ne doit rien recevoir */
    }
    etat = -1;
    while (waitpid(pid, &etat, 0) < 0 && errno == EINTR) { }   /* le SIGALRM du parent coupe waitpid */
    /* attendre son SIGALRM sans la course de "while (!alarmes) pause()" : bloque
     * pendant le test, debloque seulement dans sigsuspend */
    sigset_t alrm, ancien;
    sigemptyset(&alrm); sigaddset(&alrm, SIGALRM);
    sigprocmask(SIG_BLOCK, &alrm, &ancien);
    while (!alarmes) sigsuspend(&ancien);
    sigprocmask(SIG_SETMASK, &ancien, NULL);
    verifier(tue && WIFEXITED(etat) && WEXITSTATUS(etat) == 0,
             "SIGALRM tue par defaut ; un enfant de fork n'herite pas de la minuterie");

    /* 9. MAP_FIXED dans la memoire basse : 0x10000 et 0x400000 (les .exe Windows) */
    errno = 0;
    void *nul = mmap((void *)0x1000, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    int eperm = nul == MAP_FAILED && errno == EPERM;
    char *bas = mmap((void *)0x10000, 0x100000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    char *exe = mmap((void *)0x400000, 0x10000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    int ok = bas == (char *)0x10000 && exe == (char *)0x400000;
    if (ok) { bas[0] = 'D'; bas[0xFFFFF] = 'S'; exe[0] = 'M'; exe[1] = 'Z'; ok = bas[0] == 'D' && bas[0xFFFFF] == 'S' && exe[1] == 'Z'; }
    verifier(eperm && ok, "MAP_FIXED a 0x10000 et 0x400000 ; sous 0x10000 : EPERM (comme Linux)");

    /* 10. MAP_FIXED_NOREPLACE et adresse suggeree */
    errno = 0;
    void *deja = mmap((void *)0x400000, 4096, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    int eexist = deja == MAP_FAILED && errno == EEXIST;
    void *suggere = mmap((void *)0x30000000, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    verifier(eexist && suggere == (void *)0x30000000, "MAP_FIXED_NOREPLACE sur une zone prise : EEXIST ; adresse suggeree libre : prise");
    munmap(suggere, 4096);

    /* 11. Une reservation geante (1 Go, PROT_NONE) ne coute presque rien ; les pages
     *     naissent au premier acces, a zero, meme quand c'est le noyau qui ecrit (read) */
    char *geant = mmap((void *)0x40000000, 0x40000000, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED | MAP_NORESERVE, -1, 0);
    char *grand = mmap(NULL, 0x0C000000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);   /* 192 Mo */
    ok = geant == (char *)0x40000000 && grand != MAP_FAILED;
    if (ok) {
        mprotect(geant + 0x20000000, 4096, PROT_READ | PROT_WRITE);
        ok = geant[0x20000000] == 0;
        geant[0x20000000] = 'W';
        grand[0x0BFFFFFF] = 'x';
        int t[2];
        pipe(t);
        write(t[1], "lu", 2);
        ok = ok && read(t[0], grand + 0x05000000, 2) == 2 && grand[0x05000001] == 'u' && geant[0x20000000] == 'W';
        close(t[0]); close(t[1]);
        ok = ok && ((uintptr_t)grand + 0x0C000000 <= 0x40000000 || (uintptr_t)grand >= 0x80000000);
    }
    verifier(ok, "1 Go reserve + 192 Mo alloues sur 256 Mo de RAM : pages creees seulement a l'usage");

    /* 12. fork avec des pages promises : l'enfant a les siennes */
    pid = fork();
    if (pid == 0) {
        grand[0x01000000] = 'e';
        _exit(geant[0x20000000] == 'W' && grand[0x02000000] == 0 ? 0 : 1);
    }
    waitpid(pid, &etat, 0);
    verifier(WIFEXITED(etat) && WEXITSTATUS(etat) == 0 && grand[0x01000000] == 0,
             "fork : les pages promises restent separees entre parent et enfant");
    munmap(geant, 0x40000000);
    munmap(grand, 0x0C000000);
    munmap(bas, 0x100000);
    munmap(exe, 0x10000);

    printf("minuteries : %s\n", echecs ? "des essais ont echoue" : "tout est juste");
    return echecs;
}
