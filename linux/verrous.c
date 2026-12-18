/* SPDX-License-Identifier: GPL-3.0-or-later */
/* verrous : ce que wineserver demande au noyau avant de demarrer.
 * Verrous de fichiers (fcntl), permissions gardees (chmod, umask, mkdir 0700),
 * /proc/self/exe, statfs. Code de sortie 0 si tout se passe comme sous Linux. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/wait.h>

static int echecs;

static void verifier(int ok, const char *quoi) {
    printf("  %s %s\n", ok ? "[ok]   " : "[ECHEC]", quoi);
    if (!ok) echecs++;
}

static int verrouiller(int fd, int commande, short type, off_t debut, off_t longueur) {
    struct flock v = { 0 };
    v.l_type = type; v.l_whence = SEEK_SET; v.l_start = debut; v.l_len = longueur;
    return fcntl(fd, commande, &v);
}

int main(void) {
    printf("verrous : essais des verrous, permissions, /proc/self/exe et statfs\n");
    fflush(stdout);
    struct stat st;

    /* 1. Permissions : mkdir 0700 (wineserver l'exige), umask, chmod, fchmod */
    mkdir("/tmp/prive", 0700);
    stat("/tmp/prive", &st);
    int m1 = (st.st_mode & 07777) == 0700 && S_ISDIR(st.st_mode);
    mode_t ancien = umask(077);
    int fd = open("/tmp/prive/fichier", O_RDWR | O_CREAT | O_TRUNC, 0666);
    stat("/tmp/prive/fichier", &st);
    int m2 = (st.st_mode & 0777) == 0600 && ancien == 022;
    umask(022);
    chmod("/tmp/prive/fichier", 0640);
    stat("/tmp/prive/fichier", &st);
    int m3 = (st.st_mode & 0777) == 0640;
    fchmod(fd, 0604);
    fstat(fd, &st);
    verifier(m1 && m2 && m3 && (st.st_mode & 0777) == 0604, "mkdir 0700, umask, chmod et fchmod : gardes et rendus par stat");
    errno = 0;
    verifier(mkdir("/", 0755) < 0 && errno == EEXIST && mkdir("/tmp/prive", 0700) < 0 && errno == EEXIST,
             "mkdir sur un dossier qui existe : EEXIST (mkdir -p en a besoin)");

    /* 2. readlink : /proc/self/exe, /proc/self, et un fichier ordinaire */
    char lien[PATH_MAX] = { 0 }, vrai[PATH_MAX] = { 0 };
    ssize_t n = readlink("/proc/self/exe", lien, sizeof lien - 1);
    char *r = realpath("/proc/self/exe", vrai);
    char soi[16] = { 0 };
    readlink("/proc/self", soi, sizeof soi - 1);
    errno = 0;
    int pas_lien = readlink("/tmp/prive/fichier", lien + 200, 10) < 0 && errno == EINVAL;
    verifier(n > 0 && strcmp(lien, "/bin/verrous") == 0 && r && strcmp(vrai, "/bin/verrous") == 0 &&
             atoi(soi) == getpid() && pas_lien,
             "readlink et realpath(/proc/self/exe) : /bin/verrous ; un fichier ordinaire : EINVAL");

    /* 3. statfs : le disque ext2 */
    struct statfs sf;
    int s1 = statfs("/", &sf) == 0 && sf.f_type == 0xEF53 && sf.f_bsize > 0 && sf.f_blocks > sf.f_bfree && sf.f_bfree > 0;
    struct statfs sf2;
    verifier(s1 && fstatfs(fd, &sf2) == 0 && sf2.f_blocks == sf.f_blocks, "statfs et fstatfs : ext2 (0xEF53), la place libre");

    /* 4. Verrous POSIX entre deux processus */
    write(fd, "0123456789", 10);
    int pose = verrouiller(fd, F_SETLK, F_WRLCK, 0, 0) == 0;    /* tout le fichier */
    int t[2];
    pipe(t);
    pid_t pid = fork();
    if (pid == 0) {
        int f2 = open("/tmp/prive/fichier", O_RDWR);
        errno = 0;
        int refuse = verrouiller(f2, F_SETLK, F_WRLCK, 2, 3) < 0 && (errno == EAGAIN || errno == EACCES);
        struct flock q = { 0 };
        q.l_type = F_RDLCK; q.l_whence = SEEK_SET;
        fcntl(f2, F_GETLK, &q);
        int qui = q.l_type == F_WRLCK && q.l_pid == getppid();
        char c = (char)(refuse && qui ? 'o' : 'n');
        write(t[1], &c, 1);
        /* attendre que le parent lache (close), puis verrouiller en attendant (SETLKW) */
        int plus_tard = verrouiller(f2, F_SETLKW, F_WRLCK, 0, 0) == 0;
        _exit(plus_tard ? 0 : 1);
    }
    char c = 0;
    read(t[0], &c, 1);
    usleep(100000);
    int f3 = open("/tmp/prive/fichier", O_RDONLY);
    close(f3);                                 /* POSIX : n'importe quel close lache nos verrous */
    int etat = 0;
    waitpid(pid, &etat, 0);
    verifier(pose && c == 'o' && WIFEXITED(etat) && WEXITSTATUS(etat) == 0,
             "F_SETLK refuse a l'autre (EAGAIN), F_GETLK donne son pid, close lache, F_SETLKW attend");

    /* 5. Lecteurs ensemble, decoupage d'une zone, verrous OFD */
    int a = verrouiller(fd, F_SETLK, F_RDLCK, 0, 10) == 0;
    int b = verrouiller(fd, F_SETLK, F_UNLCK, 3, 2) == 0;          /* il reste [0,2] et [5,9] */
    pid = fork();
    if (pid == 0) {
        int f2 = open("/tmp/prive/fichier", O_RDWR);
        int lecteur = verrouiller(f2, F_SETLK, F_RDLCK, 0, 10) == 0;
        int trou = verrouiller(f2, F_SETLK, F_WRLCK, 3, 2) == 0;
        errno = 0;
        int bord = verrouiller(f2, F_SETLK, F_WRLCK, 2, 1) < 0;
        _exit(!lecteur || !trou || !bord);
    }
    waitpid(pid, &etat, 0);
    int ok5 = a && b && WIFEXITED(etat) && WEXITSTATUS(etat) == 0;
    int o1 = open("/tmp/prive/fichier", O_RDWR), o2 = open("/tmp/prive/fichier", O_RDWR);
    struct flock ofd = { 0 };
    ofd.l_type = F_WRLCK; ofd.l_whence = SEEK_SET; ofd.l_start = 100; ofd.l_len = 1;
    int ofd1 = fcntl(o1, F_OFD_SETLK, &ofd) == 0;
    errno = 0;
    int ofd2 = fcntl(o2, F_OFD_SETLK, &ofd) < 0 && errno == EAGAIN;   /* meme processus, autre ouverture */
    close(o1);
    int ofd3 = fcntl(o2, F_OFD_SETLK, &ofd) == 0;
    close(o2);
    verifier(ok5 && ofd1 && ofd2 && ofd3, "lecteurs ensemble, zone coupee en deux, verrous OFD par fichier ouvert");

    close(fd);
    unlink("/tmp/prive/fichier");
    rmdir("/tmp/prive");
    printf("verrous : %s\n", echecs ? "des essais ont echoue" : "tout est juste");
    return echecs;
}
