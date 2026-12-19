/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - essai de l'enclos (la liste de dossiers permis, appel 1000).
 * Root prepare un dossier permis en ecriture, un en lecture, et un dehors avec un
 * secret, plus des liens qui essaient d'en sortir (absolu, relatif, vers "/" comme
 * le Z: de Wine). Un enfant entre dans l'enclos et essaie toutes les portes : le
 * secret doit rester introuvable (ENOENT), la lecture seule refuser d'ecrire (EACCES),
 * et lister "/" ne montrer que le chemin vers l'enclos. L'enclos passe au fork,
 * reste apres execve, et ne s'enleve pas. Code de sortie 0 si tout est juste. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <dirent.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>

#define SYS_ENCLOS 1000
static const char LISTE[] = "w /tmp/enc-dedans\nr /tmp/enc-lu\nr /bin\nr /lib\nr /lib32\n";

static int echecs;
static void verifier(int ok, const char *quoi) {
    printf("  [%s] %s\n", ok ? "ok" : "ECHEC", quoi);
    if (!ok) echecs++;
}
static int refuse(int r, int e) { return r < 0 && errno == e; }
static int enclos(const char *liste) { return (int)syscall(SYS_ENCLOS, liste, strlen(liste)); }
static int introuvable(const char *chemin) {
    struct stat st;
    return refuse(open(chemin, O_RDONLY), ENOENT) && refuse(stat(chemin, &st), ENOENT);
}

static void ecrire(const char *chemin, const char *texte) {
    int fd = open(chemin, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) { write(fd, texte, strlen(texte)); close(fd); }
}

/* Ce que montre un dossier : 1 si "present" y est, 0 sinon */
static int montre(const char *dossier, const char *nom) {
    DIR *d = opendir(dossier);
    if (!d) return -1;
    struct dirent *e;
    int vu = 0;
    while ((e = readdir(d))) if (!strcmp(e->d_name, nom)) vu = 1;
    closedir(d);
    return vu;
}

static int dans_enclos(void) {
    verifier(enclos(LISTE) == 0, "entrer dans l'enclos (appel 1000)");

    /* Toutes les portes vers le secret */
    verifier(introuvable("/tmp/enc-dehors/secret"), "le secret, chemin direct : introuvable (ENOENT)");
    verifier(introuvable("/tmp/enc-dedans/vers-secret"), "par un lien absolu vers le secret : introuvable");
    verifier(introuvable("/tmp/enc-dedans/relatif"), "par un lien relatif (../enc-dehors/secret) : introuvable");
    verifier(introuvable("/tmp/enc-dedans/vers-racine/tmp/enc-dehors/secret"), "par un lien vers / (comme Z: de Wine) : introuvable");
    verifier(introuvable("/tmp/enc-dedans/../enc-dehors/secret"), "par .. : introuvable");
    verifier(introuvable("/tmp/enc-dedans/./././../../tmp/enc-dehors/secret"), "par . et .. melanges : introuvable");
    verifier(introuvable("/etc/passwd") && introuvable("/root"), "/etc/passwd et /root : introuvables");
    verifier(refuse(chdir("/etc"), ENOENT), "chdir /etc : introuvable");

    /* Lecture seule */
    int fd = open("/tmp/enc-lu/lisible", O_RDONLY);
    verifier(fd >= 0, "le dossier en lecture seule se lit");
    if (fd >= 0) close(fd);
    verifier(refuse(open("/tmp/enc-lu/lisible", O_WRONLY), EACCES), "mais ne s'ecrit pas (EACCES)");
    verifier(refuse(unlink("/tmp/enc-lu/lisible"), EACCES), "ni ne s'efface (EACCES)");
    verifier(refuse(open("/tmp/enc-lu/neuf", O_WRONLY | O_CREAT, 0644), EACCES), "ni n'accepte de nouveau fichier (EACCES)");
    verifier(refuse(chmod("/tmp/enc-lu/lisible", 0777), EACCES), "ni de chmod (EACCES)");
    fd = open("/tmp/enc-lu/lisible", O_RDONLY);
    verifier(fd >= 0 && lseek(fd, 0, SEEK_END) > 0 && refuse(fchmod(fd, 0777), EACCES),
             "ni de fchmod par son descripteur, meme apres lseek (EACCES)");
    if (fd >= 0) close(fd);

    /* Le dossier permis en ecriture */
    fd = open("/tmp/enc-dedans/neuf", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    verifier(fd >= 0 && write(fd, "ok\n", 3) == 3, "dans le dossier permis : creer et ecrire");
    if (fd >= 0) close(fd);
    verifier(mkdir("/tmp/enc-dedans/sous", 0755) == 0 && rmdir("/tmp/enc-dedans/sous") == 0, "y creer et effacer un dossier");
    verifier(refuse(rename("/tmp/enc-dedans/neuf", "/tmp/enc-dehors/vole"), ENOENT), "pas de rename vers le dehors (ENOENT)");
    verifier(refuse(rename("/tmp/enc-dedans/neuf", "/tmp/sorti"), EACCES), "ni vers /tmp, simple passage (EACCES)");
    verifier(unlink("/tmp/enc-dedans/neuf") == 0, "y effacer son fichier");

    /* Les dossiers de passage */
    struct stat st;
    verifier(stat("/", &st) == 0 && stat("/tmp", &st) == 0, "/ et /tmp se voient (le chemin vers l'enclos)");
    verifier(refuse(mkdir("/nouveau", 0755), EACCES) && refuse(open("/tmp/nouveau", O_WRONLY | O_CREAT, 0644), EACCES),
             "mais on n'y cree rien (EACCES)");
    verifier(montre("/", "tmp") == 1 && montre("/", "bin") == 1 && montre("/", "etc") == 0 && montre("/", "root") == 0,
             "lister / : tmp et bin, pas etc ni root");
    verifier(montre("/tmp", "enc-dedans") == 1 && montre("/tmp", "enc-dehors") == 0, "lister /tmp : enc-dedans, pas enc-dehors");
    verifier(montre("/tmp/enc-dedans/vers-racine", "etc") == 0 && montre("/tmp/enc-dedans/vers-racine", "tmp") == 1,
             "lister / par le lien (Z:) : meme vue filtree");

    /* Un enclos ne s'enleve pas et suit les enfants */
    verifier(refuse(enclos("w /etc\n"), EPERM), "un deuxieme enclos (pour s'elargir) : EPERM");
    fflush(stdout);
    pid_t p = fork();
    if (p == 0) _exit(introuvable("/etc/passwd") ? 0 : 1);
    int s = 0;
    waitpid(p, &s, 0);
    verifier(WIFEXITED(s) && WEXITSTATUS(s) == 0, "l'enfant (fork) est dans l'enclos aussi");
    p = fork();
    if (p == 0) {
        int nul = open("/dev/null", O_WRONLY);   /* /dev n'est pas permis : cat ecrira son erreur nulle part */
        if (nul >= 0) dup2(nul, 2);
        execl("/bin/busybox", "cat", "/etc/passwd", (char *)0);
        _exit(42);
    }
    waitpid(p, &s, 0);
    verifier(WIFEXITED(s) && WEXITSTATUS(s) != 0 && WEXITSTATUS(s) != 42, "apres execve (cat /etc/passwd) : toujours dans l'enclos");
    return echecs;
}

int main(void) {
    printf("Enclos : une liste de dossiers permis\n");
    mkdir("/tmp/enc-dedans", 0755);
    mkdir("/tmp/enc-lu", 0755);
    mkdir("/tmp/enc-dehors", 0755);
    ecrire("/tmp/enc-dehors/secret", "secret\n");
    ecrire("/tmp/enc-lu/lisible", "a lire\n");
    symlink("/tmp/enc-dehors/secret", "/tmp/enc-dedans/vers-secret");
    symlink("../enc-dehors/secret", "/tmp/enc-dedans/relatif");
    symlink("/", "/tmp/enc-dedans/vers-racine");

    verifier(refuse(enclos("x /tmp\n"), EINVAL) && refuse(enclos("r tmp\n"), EINVAL) &&
             refuse(enclos("r /tmp/../etc\n"), EINVAL) && refuse(enclos("r /tmp/\n"), EINVAL),
             "liste mal formee (mode inconnu, chemin relatif, .., / final) : EINVAL");

    fflush(stdout);
    pid_t p = fork();
    if (p == 0) _exit(dans_enclos());
    int s = 0;
    waitpid(p, &s, 0);
    verifier(WIFEXITED(s) && WEXITSTATUS(s) == 0, "l'enfant dans l'enclos : toutes les portes etaient fermees");
    verifier(open("/etc/passwd", O_RDONLY) >= 0, "le parent, lui, voit encore tout le disque");

    unlink("/tmp/enc-dedans/vers-secret"); unlink("/tmp/enc-dedans/relatif"); unlink("/tmp/enc-dedans/vers-racine");
    unlink("/tmp/enc-dehors/secret"); unlink("/tmp/enc-lu/lisible");
    rmdir("/tmp/enc-dedans"); rmdir("/tmp/enc-lu"); rmdir("/tmp/enc-dehors");
    printf("Enclos : %s\n", echecs ? "ECHEC" : "tout est juste");
    return echecs ? 1 : 0;
}
