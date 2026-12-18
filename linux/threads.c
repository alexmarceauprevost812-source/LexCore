/* threads : essai des threads POSIX (pthread, glibc standard).
 * Code de sortie 0 si tout se passe comme sous Linux. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <sys/wait.h>

static int echecs;

static void verifier(int ok, const char *quoi) {
    printf("  %s %s\n", ok ? "[ok]   " : "[ECHEC]", quoi);
    if (!ok) echecs++;
}

/* 1. quatre threads, un compteur partage, un verrou */
static pthread_mutex_t verrou = PTHREAD_MUTEX_INITIALIZER;
static long compteur;

static void *compter(void *arg) {
    for (int i = 0; i < 20000; i++) {
        pthread_mutex_lock(&verrou);
        compteur++;
        if (i % 1000 == 0) sched_yield();      /* pour que les threads se croisent vraiment */
        pthread_mutex_unlock(&verrou);
    }
    return arg;
}

/* 2. identites et variables propres a chaque thread (TLS) */
static __thread int a_moi = 5;
static pid_t pid_vu;
static long tid_vu;

static void *identite(void *arg) {
    pid_vu = getpid();
    tid_vu = syscall(SYS_gettid);
    a_moi = 99;                                /* ne touche pas celle du thread principal */
    return (void *)(long)(a_moi + (int)(long)arg);
}

/* 3. producteur / consommateur avec une condition */
static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t c = PTHREAD_COND_INITIALIZER;
static int boite[8], n_boite, fin_prod;

static void *producteur(void *arg) {
    (void)arg;
    for (int i = 1; i <= 100; i++) {
        pthread_mutex_lock(&m);
        while (n_boite == 8) pthread_cond_wait(&c, &m);
        boite[n_boite++] = i;
        pthread_cond_broadcast(&c);
        pthread_mutex_unlock(&m);
    }
    pthread_mutex_lock(&m);
    fin_prod = 1;
    pthread_cond_broadcast(&c);
    pthread_mutex_unlock(&m);
    return NULL;
}

static void *dort_pour_toujours(void *arg) {
    (void)arg;
    for (;;) pause();
    return NULL;
}

static void *sortir_7(void *arg) {
    (void)arg;
    usleep(20000);
    exit(7);                                   /* exit() termine TOUT le processus */
}

int main(void) {
    printf("threads : essais des threads POSIX\n");
    fflush(stdout);

    pthread_t t[4];
    for (int i = 0; i < 4; i++) pthread_create(&t[i], NULL, compter, (void *)(long)i);
    int retours = 1;
    for (int i = 0; i < 4; i++) {
        void *r;
        pthread_join(t[i], &r);
        if ((long)r != i) retours = 0;
    }
    verifier(compteur == 80000, "4 threads x 20000 avec pthread_mutex : 80000 exactement");
    verifier(retours, "pthread_join rend la valeur de chaque thread");

    pthread_t u;
    void *r;
    pthread_create(&u, NULL, identite, (void *)1L);
    pthread_join(u, &r);
    verifier(pid_vu == getpid() && tid_vu != getpid(), "meme getpid, gettid different dans le thread");
    verifier((long)r == 100 && a_moi == 5, "variables __thread separees (TLS par thread)");

    pthread_t p;
    pthread_create(&p, NULL, producteur, NULL);
    long somme = 0;
    int recus = 0;
    pthread_mutex_lock(&m);
    while (!fin_prod || n_boite) {
        while (n_boite == 0 && !fin_prod) pthread_cond_wait(&c, &m);
        while (n_boite) { somme += boite[--n_boite]; recus++; }
        pthread_cond_broadcast(&c);
    }
    pthread_mutex_unlock(&m);
    pthread_join(p, NULL);
    verifier(recus == 100 && somme == 5050, "pthread_cond : producteur / consommateur (5050)");

    struct timespec fin;
    clock_gettime(CLOCK_REALTIME, &fin);
    fin.tv_nsec += 200000000;
    if (fin.tv_nsec >= 1000000000) { fin.tv_sec++; fin.tv_nsec -= 1000000000; }
    struct timespec avant, apres;
    clock_gettime(CLOCK_MONOTONIC, &avant);
    pthread_mutex_lock(&m);
    int e = pthread_cond_timedwait(&c, &m, &fin);
    pthread_mutex_unlock(&m);
    clock_gettime(CLOCK_MONOTONIC, &apres);
    long ms = (apres.tv_sec - avant.tv_sec) * 1000 + (apres.tv_nsec - avant.tv_nsec) / 1000000;
    verifier(e == ETIMEDOUT && ms >= 100 && ms < 2000, "pthread_cond_timedwait : ETIMEDOUT apres ~200 ms");

    /* exit() depuis un thread termine tout le processus */
    pid_t enfant = fork();
    if (enfant == 0) {
        pthread_t a, b;
        pthread_create(&a, NULL, dort_pour_toujours, NULL);
        pthread_create(&b, NULL, sortir_7, NULL);
        for (;;) pause();
    }
    int statut;
    waitpid(enfant, &statut, 0);
    verifier(WIFEXITED(statut) && WEXITSTATUS(statut) == 7, "exit() dans un thread : tout le processus sort (code 7)");

    /* un signal mortel arrete tous les threads */
    enfant = fork();
    if (enfant == 0) {
        pthread_t a;
        pthread_create(&a, NULL, dort_pour_toujours, NULL);
        pthread_create(&a, NULL, dort_pour_toujours, NULL);
        for (;;) pause();
    }
    usleep(50000);
    kill(enfant, SIGTERM);
    waitpid(enfant, &statut, 0);
    verifier(WIFSIGNALED(statut) && WTERMSIG(statut) == SIGTERM, "SIGTERM arrete un processus a 3 threads");

    /* beaucoup de threads crees et finis : rien ne doit rester */
    int ok = 1;
    for (int k = 0; k < 50 && ok; k++) {
        pthread_t v;
        ok = pthread_create(&v, NULL, identite, NULL) == 0 && pthread_join(v, NULL) == 0;
    }
    verifier(ok, "50 threads crees et rejoints l'un apres l'autre");

    printf("threads : %s\n", echecs ? "des essais ont echoue" : "tout est juste");
    return echecs;
}
