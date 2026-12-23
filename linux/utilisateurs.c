/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - essai des vrais utilisateurs (root = 0, wine = 1000).
 * Root prepare des fichiers, puis un enfant devient l'utilisateur wine
 * (setgroups, setgid, setuid) et essaie ce qu'un .exe malin essaierait :
 * lire, ecrire ou effacer un fichier de root, traverser /root, changer
 * les droits d'un autre, tuer un processus de root, redevenir root.
 * Tout doit etre refuse (EACCES ou EPERM) ; ses propres fichiers, eux,
 * restent a lui. Code de sortie 0 si tout est juste. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <signal.h>
#include <unistd.h>
#include <sys/reboot.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>

#define WINE 1000

static int echecs;
static void verifier(int ok, const char *quoi) {
    printf("  [%s] %s\n", ok ? "ok" : "ECHEC", quoi);
    if (!ok) echecs++;
}
/* l'appel a echoue avec exactement cette erreur */
static int refuse(int r, int e) { return r < 0 && errno == e; }

static void ecrire(const char *chemin, const char *texte, mode_t mode) {
    int fd = open(chemin, O_WRONLY | O_CREAT | O_TRUNC, mode);
    if (fd >= 0) { write(fd, texte, strlen(texte)); close(fd); }
    chmod(chemin, mode);
}

static int en_wine(void) {
    if (setgroups(0, 0) < 0 || setgid(WINE) < 0 || setuid(WINE) < 0) { printf("  [ECHEC] devenir wine\n"); return 1; }
    uid_t r, e, s;
    getresuid(&r, &e, &s);
    verifier(getuid() == WINE && geteuid() == WINE && r == WINE && s == WINE && getgid() == WINE,
             "setuid(1000) en root : les trois identites (reelle, effective, sauvee) deviennent wine");

    /* La contre-epreuve : les fichiers de root */
    verifier(refuse(open("/tmp/u-root", O_RDONLY), EACCES), "wine ne lit pas un fichier de root en 600 (EACCES)");
    verifier(refuse(open("/etc/passwd", O_WRONLY), EACCES), "wine n'ecrit pas dans /etc/passwd (EACCES)");
    verifier(refuse(open("/etc/passwd", O_RDONLY | O_TRUNC), EACCES), "ni ne le vide avec O_TRUNC (EACCES)");
    verifier(refuse(truncate("/etc/passwd", 0), EACCES), "ni avec truncate (EACCES)");
    int fd = open("/etc/passwd", O_RDONLY);
    verifier(fd >= 0, "mais il peut le lire (644)");
    if (fd >= 0) close(fd);
    verifier(refuse(unlink("/tmp/u-root"), EPERM), "/tmp collant : wine n'efface pas le fichier de root (EPERM)");
    verifier(refuse(rename("/tmp/u-root", "/tmp/u-vole"), EPERM), "ni ne le renomme (EPERM)");
    verifier(refuse(unlink("/etc/hostname"), EACCES), "ni n'efface dans /etc (EACCES)");
    verifier(refuse(open("/etc/nouveau", O_WRONLY | O_CREAT, 0644), EACCES), "ni n'y cree de fichier (EACCES)");
    verifier(refuse(mkdir("/bin/cache", 0755), EACCES), "ni de dossier dans /bin (EACCES)");
    verifier(refuse(open("/root/secret", O_RDONLY), EACCES), "/root (700) ne se laisse pas traverser (EACCES)");
    verifier(refuse(chdir("/root"), EACCES), "ni entrer avec chdir (EACCES)");
    verifier(access("/etc/passwd", R_OK) == 0 && refuse(access("/etc/passwd", W_OK), EACCES),
             "access : lire /etc/passwd oui, l'ecrire non");
    verifier(refuse(chmod("/etc/passwd", 0666), EPERM), "chmod d'un fichier de root : EPERM");
    verifier(refuse(chown("/etc/passwd", WINE, WINE), EPERM), "chown d'un fichier de root : EPERM");
    verifier(refuse(utimensat(AT_FDCWD, "/etc/passwd", (struct timespec[2]){ { 1, 0 }, { 1, 0 } }, 0), EPERM),
             "changer les dates d'un fichier de root : EPERM");

    /* Ses propres fichiers */
    fd = open("/tmp/u-wine", O_WRONLY | O_CREAT | O_TRUNC, 0600);
    struct stat st;
    verifier(fd >= 0 && fstat(fd, &st) == 0 && st.st_uid == WINE && st.st_gid == WINE,
             "un fichier cree par wine lui appartient (uid et gid 1000)");
    if (fd >= 0) { write(fd, "a wine\n", 7); close(fd); }
    verifier(chmod("/tmp/u-wine", 0640) == 0, "il peut changer les droits de son fichier");
    verifier(refuse(chown("/tmp/u-wine", 0, -1), EPERM), "mais pas le donner a root (EPERM)");
    verifier(mkdir("/tmp/u-dossier", 0755) == 0 && rmdir("/tmp/u-dossier") == 0, "creer et effacer son dossier dans /tmp");

    /* Les signaux et les limites des autres */
    verifier(refuse(kill(getppid(), 0), EPERM), "kill du processus de root qui l'a lance : EPERM");
    verifier(refuse(kill(getppid(), SIGKILL), EPERM), "SIGKILL au processus de root : EPERM (et il survit)");
    verifier(refuse(kill(-1, SIGTERM), EPERM), "kill(-1) : personne a sa portee (EPERM)");
    verifier(refuse(reboot(RB_POWER_OFF), EPERM), "eteindre la machine : EPERM (et elle est encore la)");
    pid_t frere = fork();
    if (frere == 0) { pause(); _exit(0); }
    verifier(kill(frere, SIGKILL) == 0, "mais il peut tuer son propre enfant");
    waitpid(frere, 0, 0);
    struct rlimit l;
    verifier(refuse(prlimit(getppid(), RLIMIT_NOFILE, 0, &l), EPERM), "prlimit sur un processus de root : EPERM");
    getrlimit(RLIMIT_CORE, &l);
    l.rlim_max = l.rlim_max + 1;
    verifier(refuse(setrlimit(RLIMIT_CORE, &l), EPERM), "monter sa limite dure : EPERM (reserve a root)");

    /* Pas de retour en arriere */
    verifier(refuse(setuid(0), EPERM) && getuid() == WINE && geteuid() == WINE, "setuid(0) : EPERM, il reste wine");
    verifier(refuse(setgroups(0, 0), EPERM), "setgroups : EPERM");
    verifier(refuse(setresuid(-1, 0, -1), EPERM), "setresuid vers root : EPERM");
    return echecs;
}

/* L'identite sauvee : root met de cote son 0, peut y revenir, puis l'abandonner */
static int sauvee(void) {
    int ok = setresuid(WINE, WINE, 0) == 0 && geteuid() == WINE &&
             refuse(open("/tmp/u-root", O_RDONLY), EACCES);   /* effective = wine : refuse */
    ok = ok && setuid(0) == 0 && geteuid() == 0 && getuid() == WINE;   /* l'uid sauve le permet */
    ok = ok && setresuid(WINE, WINE, WINE) == 0 && refuse(seteuid(0), EPERM);
    return !ok;
}

int main(void) {
    printf("Utilisateurs : root (0) et wine (1000)\n");
    verifier(getuid() == 0 && geteuid() == 0, "le demarrage tourne en root");
    struct stat st;
    verifier(stat("/tmp", &st) == 0 && (st.st_mode & 07777) == 01777 && st.st_uid == 0, "/tmp : 1777 (collant) a root");
    verifier(stat("/home/wine", &st) == 0 && st.st_uid == WINE && st.st_gid == WINE, "/home/wine appartient a wine");
    verifier(stat("/root", &st) == 0 && (st.st_mode & 0777) == 0700, "/root : 700");

    ecrire("/tmp/u-root", "secret de root\n", 0600);
    ecrire("/root/secret", "rien a voir\n", 0644);
    ecrire("/tmp/u-sansx", "#!/bin/sh\necho jamais\n", 0644);
    verifier(refuse(execl("/tmp/u-sansx", "u-sansx", (char *)0), EACCES), "root ne lance pas un fichier sans bit x (EACCES)");

    fflush(stdout);
    pid_t p = fork();
    if (p == 0) _exit(en_wine());
    int s = 0;
    waitpid(p, &s, 0);
    verifier(WIFEXITED(s) && WEXITSTATUS(s) == 0, "l'enfant devenu wine : tout ce qui devait etre refuse l'a ete");

    p = fork();
    if (p == 0) _exit(sauvee());
    waitpid(p, &s, 0);
    verifier(WIFEXITED(s) && WEXITSTATUS(s) == 0, "setresuid(1000,1000,0) : l'uid sauve permet de revenir, puis on l'abandonne");

    int fd = open("/tmp/u-wine", O_RDONLY);
    char b[16] = { 0 };
    verifier(fd >= 0 && read(fd, b, sizeof b - 1) > 0 && !strcmp(b, "a wine\n"), "root lit le fichier prive de wine (root passe outre)");
    if (fd >= 0) close(fd);
    verifier(unlink("/tmp/u-wine") == 0 && unlink("/tmp/u-root") == 0 && unlink("/root/secret") == 0 &&
             unlink("/tmp/u-sansx") == 0, "root efface les fichiers de l'essai");
    printf("Utilisateurs : %s\n", echecs ? "ECHEC" : "tout est juste");
    return echecs ? 1 : 0;
}
