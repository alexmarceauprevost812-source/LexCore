/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - /bin/pty : essaie les pseudo-terminaux comme le fait xterm.
 * Un programme Linux ordinaire (gcc + glibc), sans rien de propre a LexCore.
 * posix_openpt, grantpt, unlockpt, ptsname ; un enfant fait setsid, ouvre l'esclave
 * (qui devient son terminal de controle), et l'on verifie :
 *   - ce que l'enfant ecrit arrive au maitre avec \r\n (ONLCR) ;
 *   - ce qu'on tape au maitre ("salut\r" puis "abc", effacement, "d\r", d'un seul coup)
 *     arrive a l'enfant ligne par ligne, "salut\n" puis "abd\n" (ICRNL + mode canonique :
 *     une lecture rend au plus une ligne), et revient en echo au maitre ;
 *   - Ctrl+C au maitre envoie SIGINT au groupe de l'enfant ;
 *   - /dev/tty dans l'enfant est le pseudo-terminal ; TIOCGWINSZ ;
 *   - quand l'enfant est parti, le maitre lit EIO ;
 *   - l'esclave verrouille (avant unlockpt) refuse de s'ouvrir. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

static int echecs;

static void voir(int ok, const char *quoi) {
    printf("  [%s] %s\n", ok ? "ok" : "ECHEC", quoi);
    if (!ok) echecs++;
}

/* Lire au maitre jusqu'a trouver "attendu" (ou 5 secondes) */
static int attendre(int maitre, const char *attendu, char *vu, size_t taille) {
    size_t lg = 0;
    vu[0] = 0;
    for (int essais = 0; essais < 50; essais++) {
        struct pollfd p = { maitre, POLLIN, 0 };
        if (poll(&p, 1, 100) <= 0) continue;
        ssize_t n = read(maitre, vu + lg, taille - 1 - lg);
        if (n <= 0) break;
        lg += (size_t)n;
        vu[lg] = 0;
        if (strstr(vu, attendu)) return 1;
    }
    return 0;
}

static volatile sig_atomic_t interrompu;
static void sur_sigint(int s) { (void)s; interrompu = 1; }

static int enfant(const char *nom) {
    setsid();
    int esclave = open(nom, O_RDWR);
    if (esclave < 0) { printf("  enfant : open %s : %s\n", nom, strerror(errno)); return 10; }
    if (ioctl(esclave, TIOCSCTTY, 0) < 0) return 11;
    dup2(esclave, 0); dup2(esclave, 1); dup2(esclave, 2);
    if (esclave > 2) close(esclave);
    signal(SIGINT, sur_sigint);
    if (!isatty(0)) return 12;
    if (tcgetpgrp(0) != getpgrp()) return 13;
    int tty = open("/dev/tty", O_RDWR);        /* le terminal de controle : le pty */
    struct stat a, b;
    if (tty < 0 || fstat(tty, &a) < 0 || fstat(0, &b) < 0 || a.st_rdev != b.st_rdev) return 14;
    close(tty);
    struct winsize w;
    if (ioctl(0, TIOCGWINSZ, &w) < 0 || w.ws_row != 30 || w.ws_col != 100) return 15;
    write(1, "bonjour\n", 8);
    usleep(500000);                             /* les deux lignes arrivent pendant ce temps */
    char ligne[64];
    ssize_t n = read(0, ligne, sizeof ligne - 1);   /* "salut\n" */
    if (n != 6 || memcmp(ligne, "salut\n", 6)) return 16;
    n = read(0, ligne, sizeof ligne - 1);           /* "abd\n" : le c efface */
    if (n != 4 || memcmp(ligne, "abd\n", 4)) return 17;
    write(1, "pret\n", 5);
    for (int i = 0; i < 100 && !interrompu; i++) usleep(50000);
    if (!interrompu) return 18;
    write(1, "fin\n", 4);
    return 0;
}

int main(void) {
    printf("pty : les pseudo-terminaux\n");
    int maitre = posix_openpt(O_RDWR | O_NOCTTY);
    voir(maitre >= 0, "posix_openpt (/dev/ptmx)");
    if (maitre < 0) return 1;
    const char *nom = ptsname(maitre);
    voir(nom && !strncmp(nom, "/dev/pts/", 9), "ptsname donne /dev/pts/N");
    if (!nom) return 1;
    char nom_copie[32];
    snprintf(nom_copie, sizeof nom_copie, "%s", nom);
    int verrouille = open(nom_copie, O_RDWR | O_NOCTTY);
    voir(verrouille < 0 && errno == EIO, "l'esclave refuse de s'ouvrir avant unlockpt (EIO)");
    if (verrouille >= 0) close(verrouille);
    voir(grantpt(maitre) == 0, "grantpt");
    voir(unlockpt(maitre) == 0, "unlockpt");
    struct stat st;
    voir(stat(nom_copie, &st) == 0 && S_ISCHR(st.st_mode) && major(st.st_rdev) == 136, "stat de l'esclave : caractere, majeur 136");
    struct winsize w = { .ws_row = 30, .ws_col = 100 };
    voir(ioctl(maitre, TIOCSWINSZ, &w) == 0, "TIOCSWINSZ au maitre");

    pid_t pid = fork();
    if (pid == 0) _exit(enfant(nom_copie));
    char vu[512];
    voir(attendre(maitre, "bonjour\r\n", vu, sizeof vu), "l'enfant ecrit \"bonjour\\n\", le maitre lit \"bonjour\\r\\n\"");
    write(maitre, "salut\rabc\177d\r", 12);     /* deux lignes d'un coup, avant que l'enfant lise */
    voir(attendre(maitre, "salut\r\n", vu, sizeof vu), "on tape \"salut\" + Entree : l'echo revient au maitre");
    voir(attendre(maitre, "pret\r\n", vu, sizeof vu), "l'enfant lit une ligne a la fois : \"salut\\n\" puis \"abd\\n\" (effacement)");
    write(maitre, "\003", 1);
    voir(attendre(maitre, "fin\r\n", vu, sizeof vu), "Ctrl+C : SIGINT arrive a l'enfant");
    int code = -1;
    waitpid(pid, &code, 0);
    voir(WIFEXITED(code) && WEXITSTATUS(code) == 0, "l'enfant sort avec 0");
    if (!WIFEXITED(code) || WEXITSTATUS(code)) printf("  code de l'enfant : %d\n", WEXITSTATUS(code));
    char c;
    ssize_t n = read(maitre, &c, 1);
    voir(n < 0 && errno == EIO, "plus d'esclave : le maitre lit EIO");
    close(maitre);
    voir(access(nom_copie, F_OK) < 0, "le pty ferme, /dev/pts/N disparait");
    if (echecs) { printf("pty : %d echec(s)\n", echecs); return 1; }
    printf("pty : tout est juste\n");
    return 0;
}
