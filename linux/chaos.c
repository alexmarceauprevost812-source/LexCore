/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - l'essai chaos : des milliers d'appels systeme au hasard.
 * Chaque lot de 100 appels tourne dans un enfant qui a tout perdu : utilisateur
 * wine (1000), enclos reduit a /tmp/chaos, peu de memoire, de processeur et de
 * fichiers. Les arguments sont pieges : pointeurs vers le noyau, adresses vides,
 * a cheval sur une page, chemins trop longs, nombres geants. L'enfant a le droit
 * de mourir (il s'est peut-etre coupe la branche avec munmap) ; le NOYAU, lui,
 * doit survivre, rendre toute sa memoire (verifie par le noyau apres l'essai) et
 * garder le disque propre (e2fsck apres make test).
 * Usage : chaos [graine] [lots]. Meme graine = meme chaos (pour reproduire). */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <signal.h>
#include <stdint.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>

#define APPELS_PAR_LOT 100
#define DELAI_MS       1500                     /* un lot plus long : bloque, on le tue */

/* Ce qui ne fait que perdre du temps (attendre pour toujours) ou multiplier les
 * processus : le reste, y compris sigreturn et set_thread_area, est permis */
static const int ecartes[] = {
    1, 252,                    /* exit, exit_group : finirait le lot trop tot */
    2, 120, 190, 435,          /* fork, clone, vfork, clone3 : pas de bombe a processus */
    29, 72, 179,               /* pause, sigsuspend, rt_sigsuspend */
    162, 267, 407,             /* nanosleep, clock_nanosleep */
    240, 422,                  /* futex : FUTEX_WAIT attendrait pour toujours */
};

static uint32_t etat;
static uint32_t hasard(void) {                  /* xorshift32 */
    etat ^= etat << 13; etat ^= etat >> 17; etat ^= etat << 5;
    return etat;
}

static char tampon[65536] __attribute__((aligned(4096)));
static const char *chemins[] = {
    "/tmp/chaos/a", "/tmp/chaos/b", "/tmp/chaos/d", "/tmp/chaos/d/x", "/tmp/chaos",
    "/", "/etc/passwd", "/root", "..", "", "/tmp/chaos/../../etc", "/proc/self/maps",
};
static char long_chemin[700];

/* Un argument piege */
static uint32_t argument(void) {
    switch (hasard() % 18) {
    case 0:  return 0;
    case 1:  return 1;
    case 2:  return (uint32_t)-1;
    case 3:  return hasard() % 64;              /* petit nombre, numero de fd */
    case 4:  return hasard();                   /* n'importe quoi */
    case 5:  return 0xC0000000u + (hasard() & 0x3FFFFFFFu);   /* le noyau */
    case 6:  return 0xC0100000u;                /* le code du noyau */
    case 7:  return 0xFFFFF000u + (hasard() & 0xFFF);
    case 8:  return (uint32_t)(uintptr_t)tampon + (hasard() % sizeof tampon);   /* memoire valide */
    case 9:  return (uint32_t)(uintptr_t)tampon + 4094;       /* a cheval */
    case 10: return (uint32_t)(uintptr_t)chemins[hasard() % (sizeof chemins / sizeof *chemins)];
    case 11: return (uint32_t)(uintptr_t)long_chemin;
    case 12: return (uint32_t)(uintptr_t)&argument;           /* du code (lecture seule) */
    case 13: return 0x10 + (hasard() & 0xFF);   /* tout pres de NULL */
    case 14: return 0x7FFFF000u;
    case 15: return 1u << (hasard() % 32);      /* un seul bit (drapeaux) */
    case 16: return (uint32_t)(uintptr_t)tampon;
    default: return hasard() % 4096;
    }
}

static int ecarte(int n) {
    for (unsigned k = 0; k < sizeof ecartes / sizeof *ecartes; k++) if (ecartes[k] == n) return 1;
    return 0;
}

/* Le lot : tout perdre, puis tirer au hasard */
static void lot(uint32_t graine, int nul) {
    dup2(nul, 0); dup2(nul, 1); dup2(nul, 2);
    struct rlimit l = { 32u << 20, 32u << 20 };
    setrlimit(RLIMIT_AS, &l);
    l.rlim_cur = l.rlim_max = 64;  setrlimit(RLIMIT_NOFILE, &l);
    l.rlim_cur = 2; l.rlim_max = 3; setrlimit(RLIMIT_CPU, &l);
    static const char liste[] = "w /tmp/chaos\n";
    if (syscall(1000, liste, sizeof liste - 1) != 0) _exit(90);
    if (setgroups(0, 0) || setgid(1000) || setuid(1000)) _exit(91);
    etat = graine ? graine : 1;
    for (int i = 0; i < APPELS_PAR_LOT; i++) {
        int n;
        do n = (int)(hasard() % 460); while (ecarte(n));
        if (hasard() % 50 == 0) n = 1000;       /* l'enclos aussi (deja dedans : EPERM) */
        for (unsigned k = 0; k < sizeof tampon; k += 4) *(uint32_t *)(tampon + k) = hasard();
        uint32_t a = argument(), b = argument(), c = argument(), d = argument(), e = argument(), f = argument();
        syscall(n, a, b, c, d, e, f);
    }
    _exit(0);
}

static long maintenant_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000L + t.tv_nsec / 1000000L;
}

/* Vider /tmp/chaos (fichiers, liens, un niveau de sous-dossiers) */
static void vider(const char *dossier) {
    DIR *d = opendir(dossier);
    if (!d) return;
    struct dirent *e;
    char chemin[512];
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        snprintf(chemin, sizeof chemin, "%s/%s", dossier, e->d_name);
        if (unlink(chemin) < 0) { vider(chemin); rmdir(chemin); }
    }
    closedir(d);
}

static int lire_tout(const char *chemin, char *b, int max) {
    int fd = open(chemin, O_RDONLY);
    if (fd < 0) return -1;
    int n = (int)read(fd, b, max);
    close(fd);
    return n;
}

int main(int argc, char **argv) {
    uint32_t graine = argc > 1 ? (uint32_t)strtoul(argv[1], 0, 0) : 20261218u;
    int lots = argc > 2 ? atoi(argv[2]) : 60;
    memset(long_chemin, 'a', sizeof long_chemin - 1);
    long_chemin[0] = '/';
    printf("Chaos : %d lots de %d appels au hasard (graine %u), en wine dans un enclos\n",
           lots, APPELS_PAR_LOT, graine);
    fflush(stdout);

    char passwd_avant[512] = { 0 }, passwd_apres[512] = { 0 };
    int lg_avant = lire_tout("/etc/passwd", passwd_avant, sizeof passwd_avant);
    mkdir("/tmp/chaos", 0777);
    chmod("/tmp/chaos", 0777);
    int nul = open("/dev/null", O_RDWR);

    int normaux = 0, tues = 0, bloques = 0, refus = 0;
    long debut = maintenant_ms();
    for (int i = 0; i < lots; i++) {
        pid_t p = fork();
        if (p == 0) lot(graine + (uint32_t)i * 7919u, nul);
        if (p < 0) { printf("  [ECHEC] fork refuse au lot %d\n", i); return 1; }
        long t0 = maintenant_ms();
        int s = 0, fini = 0;
        while (!(fini = waitpid(p, &s, WNOHANG) == p) && maintenant_ms() - t0 < DELAI_MS) usleep(5000);
        if (!fini) { kill(p, SIGKILL); waitpid(p, &s, 0); bloques++; }
        else if (WIFEXITED(s) && WEXITSTATUS(s) >= 90) refus++;
        else if (WIFEXITED(s)) normaux++;
        else tues++;
    }
    long duree = maintenant_ms() - debut;

    int echecs = 0;
    printf("  [ok] le noyau a survecu a %d appels au hasard (%ld s)\n", lots * APPELS_PAR_LOT, duree / 1000);
    printf("       lots : %d finis, %d arretes par un signal (normal : ils se coupent la branche), %d trop longs (tues)\n",
           normaux, tues, bloques);
    if (refus) { printf("  [ECHEC] %d lot(s) n'ont pas pu entrer dans l'enclos ou devenir wine\n", refus); echecs++; }
    if (normaux + tues + bloques != lots) { printf("  [ECHEC] des lots manquent a l'appel\n"); echecs++; }

    /* Le reste du systeme est intact */
    int lg_apres = lire_tout("/etc/passwd", passwd_apres, sizeof passwd_apres);
    int ok = lg_avant > 0 && lg_avant == lg_apres && !memcmp(passwd_avant, passwd_apres, (size_t)lg_avant);
    printf("  [%s] /etc/passwd n'a pas bouge (l'enclos et l'utilisateur wine ont tenu)\n", ok ? "ok" : "ECHEC");
    if (!ok) echecs++;
    ok = waitpid(-1, 0, WNOHANG) < 0 && errno == ECHILD;
    printf("  [%s] aucun enfant oublie (pas de zombie)\n", ok ? "ok" : "ECHEC");
    if (!ok) echecs++;
    vider("/tmp/chaos");
    ok = rmdir("/tmp/chaos") == 0;
    printf("  [%s] /tmp/chaos se vide et s'efface\n", ok ? "ok" : "ECHEC");
    if (!ok) echecs++;
    close(nul);
    printf("Chaos : %s\n", echecs ? "ECHEC" : "le noyau tient");
    return echecs ? 1 : 0;
}
