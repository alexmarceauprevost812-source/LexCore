/* SPDX-License-Identifier: GPL-3.0-or-later */
/* tubes : essai de pipe, dup2, fcntl et du dossier courant (programme Linux standard).
 * Code de sortie 0 si tout se passe comme sous Linux. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/wait.h>
#include <signal.h>

static int echecs;

static void verifier(int ok, const char *quoi) {
    printf("  %s %s\n", ok ? "[ok]   " : "[ECHEC]", quoi);
    if (!ok) echecs++;
}

/* Lit tout ce qui sort d'un tube jusqu'a la fin */
static int tout_lire(int fd, char *tampon, int max) {
    int total = 0, n;
    while (total < max - 1 && (n = read(fd, tampon + total, max - 1 - total)) > 0) total += n;
    tampon[total] = 0;
    return total;
}

int main(void) {
    printf("tubes : essais de pipe, dup2 et chdir\n");
    fflush(stdout);
    int t[2];
    char tampon[8192];

    /* 1. un tube simple entre un parent et son enfant */
    verifier(pipe(t) == 0, "pipe()");
    if (fork() == 0) {
        close(t[0]);
        write(t[1], "bonjour par le tube", 19);
        _exit(0);
    }
    close(t[1]);
    int n = tout_lire(t[0], tampon, sizeof tampon);
    close(t[0]);
    wait(NULL);
    verifier(n == 19 && strcmp(tampon, "bonjour par le tube") == 0, "l'enfant ecrit, le parent lit, puis fin du tube");

    /* 2. plus que la taille du tube (4 Ko) : l'ecrivain doit attendre le lecteur */
    pipe(t);
    if (fork() == 0) {
        close(t[0]);
        char bloc[1000];
        for (int i = 0; i < 1000; i++) bloc[i] = (char)('a' + i % 26);
        for (int i = 0; i < 50; i++) write(t[1], bloc, sizeof bloc);
        _exit(0);
    }
    close(t[1]);
    long total = 0; int ok = 1;
    while ((n = read(t[0], tampon, sizeof tampon)) > 0) {
        for (int i = 0; i < n; i++) if (tampon[i] != (char)('a' + (total + i) % 1000 % 26)) ok = 0;
        total += n;
    }
    close(t[0]);
    wait(NULL);
    verifier(ok && total == 50000, "50 Ko a travers un tube de 4 Ko, dans l'ordre");

    /* 3. dup2 : la sortie d'un autre programme est capturee (comme "args a b | ...") */
    fflush(stdout);
    pipe(t);
    if (fork() == 0) {
        dup2(t[1], 1);
        close(t[0]); close(t[1]);
        execl("/bin/args", "args", "capture", NULL);
        _exit(127);
    }
    close(t[1]);
    tout_lire(t[0], tampon, sizeof tampon);
    close(t[0]);
    int statut;
    wait(&statut);
    verifier(strstr(tampon, "argv[1] = \"capture\"") != NULL && WEXITSTATUS(statut) == 2,
             "dup2 + execve : la sortie de /bin/args passe dans le tube");

    /* 4. plus de lecteur : write echoue avec EPIPE (SIGPIPE ignore, sinon il nous tuerait) */
    signal(SIGPIPE, SIG_IGN);
    pipe(t);
    close(t[0]);
    verifier(write(t[1], "x", 1) == -1 && errno == EPIPE, "ecrire sans lecteur : EPIPE");
    close(t[1]);

    /* 5. O_NONBLOCK et fcntl */
    pipe2(t, O_NONBLOCK | O_CLOEXEC);
    verifier(read(t[0], tampon, 10) == -1 && errno == EAGAIN, "tube vide sans attente : EAGAIN");
    verifier(fcntl(t[0], F_GETFD) == FD_CLOEXEC && (fcntl(t[0], F_GETFL) & O_NONBLOCK), "fcntl : FD_CLOEXEC et O_NONBLOCK");
    int copie = fcntl(t[1], F_DUPFD, 10);
    verifier(copie >= 10 && write(copie, "ok", 2) == 2 && read(t[0], tampon, 10) == 2, "fcntl(F_DUPFD) partage le meme tube");
    close(copie); close(t[0]); close(t[1]);

    /* 6. dossier courant */
    char cwd[256];
    verifier(chdir("/lexos") == 0 && getcwd(cwd, sizeof cwd) && strcmp(cwd, "/lexos") == 0, "chdir + getcwd");
    FILE *f = fopen("portail.txt", "r");
    verifier(f != NULL, "ouvrir un fichier relatif au dossier courant");
    if (f) fclose(f);
    verifier(chdir("../essais/..") == 0 && getcwd(cwd, sizeof cwd) && strcmp(cwd, "/") == 0, "chemins avec \"..\"");
    verifier(chdir("/bienvenue.txt") == -1 && errno == ENOTDIR, "chdir sur un fichier : ENOTDIR");

    printf("tubes : %s\n", echecs ? "des essais ont echoue" : "tout est juste");
    return echecs;
}
