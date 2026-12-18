/* SPDX-License-Identifier: GPL-3.0-or-later */
/* peripheriques : essai de /dev/null, /dev/zero et /dev/urandom.
 * Code de sortie 0 si tout se passe comme sous Linux. */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>

static int echecs;

static void verifier(int ok, const char *quoi) {
    printf("  %s %s\n", ok ? "[ok]   " : "[ECHEC]", quoi);
    if (!ok) echecs++;
}

int main(void) {
    printf("peripheriques : essais de /dev\n");
    fflush(stdout);
    char tampon[64];

    int nul = open("/dev/null", O_RDWR);
    verifier(nul >= 0 && write(nul, "perdu", 5) == 5 && read(nul, tampon, sizeof tampon) == 0,
             "/dev/null : ecrire jette tout, lire donne la fin tout de suite");
    struct stat st;
    verifier(fstat(nul, &st) == 0 && S_ISCHR(st.st_mode) && major(st.st_rdev) == 1 && minor(st.st_rdev) == 3,
             "/dev/null : peripherique caractere 1,3 (fstat)");
    verifier(stat("/dev/zero", &st) == 0 && S_ISCHR(st.st_mode) && access("/dev/urandom", R_OK) == 0,
             "stat et access sur /dev/zero et /dev/urandom");
    close(nul);

    int zero = open("/dev/zero", O_RDONLY);
    memset(tampon, 'x', sizeof tampon);
    int n = read(zero, tampon, sizeof tampon), tous = 1;
    for (int i = 0; i < (int)sizeof tampon; i++) if (tampon[i]) tous = 0;
    verifier(n == (int)sizeof tampon && tous, "/dev/zero : lire donne des zeros");
    char *m = mmap(NULL, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE, zero, 0);
    verifier(m != MAP_FAILED && m[0] == 0 && m[8191] == 0 && (m[100] = 7) == 7, "mmap de /dev/zero : memoire neuve");
    close(zero);

    int hasard = open("/dev/urandom", O_RDONLY);
    unsigned char a[16] = { 0 }, b[16] = { 0 };
    int ok = hasard >= 0 && read(hasard, a, 16) == 16 && read(hasard, b, 16) == 16 && memcmp(a, b, 16) != 0;
    verifier(ok, "/dev/urandom : 16 octets, differents a chaque lecture");
    close(hasard);

    /* le shell s'en sert tout le temps : redirection vers /dev/null */
    int sauve = dup(1);
    int r = open("/dev/null", O_WRONLY | O_CREAT | O_TRUNC, 0666);
    dup2(r, 1);
    printf("ceci ne doit pas apparaitre\n");
    fflush(stdout);
    dup2(sauve, 1);
    close(r); close(sauve);
    verifier(r >= 0, "> /dev/null avec O_CREAT | O_TRUNC");

    int t = open("/tmp/essai-peripheriques", O_RDWR | O_CREAT | O_TRUNC, 0600);
    verifier(t >= 0 && write(t, "x", 1) == 1 && unlink("/tmp/essai-peripheriques") == 0, "/tmp : creer et effacer un fichier");
    close(t);

    printf("peripheriques : %s\n", echecs ? "des essais ont echoue" : "tout est juste");
    return echecs;
}
