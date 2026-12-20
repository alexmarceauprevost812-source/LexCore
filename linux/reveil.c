/* SPDX-License-Identifier: GPL-3.0-or-later */
/* reveil : une tache qui se reveille reprend-elle vite, meme quand la machine est
 * pleine ? Six enfants calculent sans jamais dormir. Pendant ce temps on mesure :
 *  - le retard d'un nanosleep de 10 ms (reveil par l'horloge) ;
 *  - l'aller-retour d'un octet par deux tubes avec un enfant qui attend (reveil par
 *    une entree/sortie).
 * Sous Linux, la tache reveillee passe devant celles qui calculent : quelques
 * millisecondes au plus. Un simple tourniquet la ferait attendre derriere les six,
 * 10 ms chacun. Code de sortie 0 si le pire retard reste sous 25 ms.
 * Puis le partage : un ping-pong sans arret par les tubes (deux taches qui se
 * reveillent l'une l'autre) et un calculateur, pendant 500 ms. Aucun des deux ne doit
 * etre affame : le calculateur garde au moins le quart du temps, et le ping-pong au
 * moins le cinquieme des allers-retours qu'il fait seul.
 * Enfin la ronde : trois taches en rond, deux jetons qui circulent ; il y a toujours
 * une tache reveillee qui attend. Le calculateur doit quand meme avoir sa part. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdint.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/wait.h>

#define CALCULATEURS 6
#define MESURES      40
#define PIRE_PERMIS  25000000LL                 /* 25 ms, en nanosecondes */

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

/* Le temps que ce calculateur a vraiment eu : il regarde l'horloge sans arret ;
 * un saut de plus d'une milliseconde veut dire qu'un autre avait la main. */
static void calculer_et_compter(volatile int64_t *eu) {
    int64_t avant = ns_mono();
    for (;;) {
        int64_t t = ns_mono();
        if (t - avant < 1000000) *eu += t - avant;
        avant = t;
    }
}

static void calculer(void) {                    /* ne dort jamais : prend tout le temps qu'on lui donne */
    volatile uint32_t x = 1;
    for (;;) x = x * 1103515245u + 12345u;
}

int main(void) {
    pid_t calc[CALCULATEURS];
    for (int i = 0; i < CALCULATEURS; i++) {
        calc[i] = fork();
        if (calc[i] == 0) calculer();
    }

    int aller[2], retour[2];
    if (pipe(aller) < 0 || pipe(retour) < 0) return 1;
    pid_t echo = fork();
    if (echo == 0) {                            /* attend un octet, le renvoie */
        close(aller[1]);                        /* sinon read n'aurait jamais de fin de fichier */
        close(retour[0]);
        char c;
        while (read(aller[0], &c, 1) == 1) if (write(retour[1], &c, 1) != 1) break;
        _exit(0);
    }

    close(aller[0]);
    close(retour[1]);
    struct timespec dix = { 0, 10000000 };
    nanosleep(&dix, 0);                         /* que les calculateurs soient partis */

    int64_t pire_dodo = 0, total_dodo = 0;
    for (int i = 0; i < MESURES; i++) {
        int64_t t0 = ns_mono();
        nanosleep(&dix, 0);
        int64_t retard = ns_mono() - t0 - 10000000;
        if (retard > pire_dodo) pire_dodo = retard;
        total_dodo += retard;
    }

    int64_t pire_tube = 0, total_tube = 0;
    int tube_ok = 1;
    for (int i = 0; i < MESURES; i++) {
        char c = (char)i, r = 0;
        int64_t t0 = ns_mono();
        if (write(aller[1], &c, 1) != 1 || read(retour[0], &r, 1) != 1 || r != c) { tube_ok = 0; break; }
        int64_t duree = ns_mono() - t0;
        if (duree > pire_tube) pire_tube = duree;
        total_tube += duree;
    }

    for (int i = 0; i < CALCULATEURS; i++) kill(calc[i], SIGKILL);
    int tous = 1, statut;
    for (int i = 0; i < CALCULATEURS; i++) if (waitpid(calc[i], &statut, 0) != calc[i]) tous = 0;

    long seuls = 0;                             /* le ping-pong seul, pour comparer */
    for (int64_t d0 = ns_mono(); ns_mono() - d0 < 500000000; seuls++) {
        char c = 'p', r;
        if (write(aller[1], &c, 1) != 1 || read(retour[0], &r, 1) != 1) break;
    }
    /* Le garde-fou : un seul calculateur, pendant un ping-pong de 500 ms */
    volatile int64_t *eu = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    int part = -1;
    long allers = 0;
    if (eu != MAP_FAILED) {
        *eu = 0;
        pid_t seul = fork();
        if (seul == 0) calculer_et_compter(eu);
        nanosleep(&dix, 0);
        int64_t debut = ns_mono(), eu_debut = *eu;
        while (ns_mono() - debut < 500000000) {
            char c = 'p', r;
            if (write(aller[1], &c, 1) != 1 || read(retour[0], &r, 1) != 1) { tube_ok = 0; break; }
            allers++;
        }
        part = (int)((*eu - eu_debut) * 100 / (ns_mono() - debut));
        kill(seul, SIGKILL);
        if (waitpid(seul, &statut, 0) != seul) tous = 0;
    }
    close(aller[1]);

    /* La ronde : trois enfants en rond par trois tubes, deux jetons, 2 secondes */
    int ronde[3][2], part_ronde = -1;
    pid_t rond[3];
    if (eu != MAP_FAILED && pipe(ronde[0]) == 0 && pipe(ronde[1]) == 0 && pipe(ronde[2]) == 0) {
        for (int i = 0; i < 3; i++) {
            rond[i] = fork();
            if (rond[i] == 0) {
                char c;
                while (read(ronde[i][0], &c, 1) == 1) if (write(ronde[(i + 1) % 3][1], &c, 1) != 1) break;
                _exit(0);
            }
        }
        *eu = 0;
        pid_t seul = fork();
        if (seul == 0) calculer_et_compter(eu);
        char jeton = 'j';
        if (write(ronde[0][1], &jeton, 1) != 1 || write(ronde[1][1], &jeton, 1) != 1) tous = 0;
        nanosleep(&dix, 0);
        int64_t debut = ns_mono(), eu_debut = *eu;
        struct timespec deux = { 2, 0 };
        nanosleep(&deux, 0);
        part_ronde = (int)((*eu - eu_debut) * 100 / (ns_mono() - debut));
        kill(seul, SIGKILL);
        if (waitpid(seul, &statut, 0) != seul) tous = 0;
        for (int i = 0; i < 3; i++) kill(rond[i], SIGKILL);
        for (int i = 0; i < 3; i++) if (waitpid(rond[i], &statut, 0) != rond[i]) tous = 0;
        for (int i = 0; i < 3; i++) { close(ronde[i][0]); close(ronde[i][1]); }
    }
    if (waitpid(echo, &statut, 0) != echo || !WIFEXITED(statut)) tous = 0;

    printf("  reveil : %d calculateurs ; nanosleep(10 ms) en retard de %lld ms en moyenne, %lld ms au pire\n",
           CALCULATEURS, (long long)(total_dodo / MESURES / 1000000), (long long)(pire_dodo / 1000000));
    printf("  reveil : aller-retour par deux tubes %lld ms en moyenne, %lld ms au pire\n",
           (long long)(total_tube / MESURES / 1000000), (long long)(pire_tube / 1000000));
    verifier(pire_dodo < PIRE_PERMIS, "un nanosleep de 10 ms finit a temps, meme avec 6 calculateurs (retard < 25 ms)");
    verifier(tube_ok && pire_tube < PIRE_PERMIS, "un enfant reveille par un tube repond vite, meme avec 6 calculateurs (< 25 ms)");
    printf("  reveil : ping-pong seul %ld allers-retours en 500 ms ; avec un calculateur %ld, et lui %d %% du temps\n",
           seuls, allers, part);
    verifier(part >= 25 && allers > 0, "partage : un ping-pong sans arret n'affame pas un calculateur (au moins 25 %)");
    verifier(seuls > 0 && allers * 5 >= seuls, "partage : un calculateur n'affame pas un ping-pong (au moins le 5e de sa vitesse seul)");
    printf("  reveil : ronde de 3 taches et 2 jetons pendant 2 s ; le calculateur a eu %d %% du temps\n", part_ronde);
    verifier(part_ronde >= 15, "partage : une ronde ou quelqu'un est toujours reveille n'affame pas un calculateur (au moins 15 %)");
    verifier(tous, "les calculateurs et les enfants sont partis");
    return echecs ? 1 : 0;
}
