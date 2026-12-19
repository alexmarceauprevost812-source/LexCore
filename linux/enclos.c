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
#include <signal.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <grp.h>

#define SYS_ENCLOS 1000
static const char LISTE[] = "w /tmp/enc-dedans\nr /tmp/enc-lu\nr /bin\nr /lib\nr /lib32\nr /dev\n";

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

    /* Les fichiers fabriques par le noyau passent aussi par l'enclos (ici, pas de /proc) */
    verifier(introuvable("/proc/meminfo") && introuvable("/proc/stat"), "/proc/meminfo et /proc/stat hors de l'enclos : introuvables");
    char lien[64];
    verifier(refuse((int)readlink("/proc/self/exe", lien, sizeof lien), ENOENT), "readlink /proc/self/exe hors de l'enclos : ENOENT");
    fd = open("/dev/null", O_WRONLY);
    verifier(fd >= 0 && write(fd, "rien", 4) == 4, "ecrire dans /dev/null marche, meme avec /dev en lecture seule");
    if (fd >= 0) close(fd);
    fd = open("/dev/zero", O_RDONLY);
    char z[4] = { 1, 1, 1, 1 };
    verifier(fd >= 0 && read(fd, z, 4) == 4 && !z[0] && !z[3], "lire /dev/zero marche");
    if (fd >= 0) close(fd);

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

/* Lance par execve depuis l'enclos : fd 3 (ouvert avant l'enclos, dehors) doit etre ferme,
 * fd 4 (un fichier de l'enclos) et le tube (fd 5 et 6) doivent etre restes. Code 0 si oui. */
static int apres_execve(void) {
    char b[8];
    int ok = refuse((int)read(3, b, sizeof b), EBADF);
    ok = ok && read(4, b, 1) == 1;
    ok = ok && write(6, "t", 1) == 1;
    return ok ? 0 : 1;
}

/* Enfant : fd 3 = /bienvenue.txt (hors de l'enclos), fd 4 = un fichier permis, 5 et 6 = un tube */
static int descripteurs_herites(void) {
    for (int fd = 3; fd < 64; fd++) close(fd);  /* des numeros surs : 3, 4, 5, 6 */
    int f = open("/bienvenue.txt", O_RDONLY), g = open("/tmp/enc-lu/lisible", O_RDONLY), t[2];
    if (f < 0 || g < 0 || pipe(t) < 0) return 10;
    if (f != 3 || g != 4 || t[0] != 5 || t[1] != 6) return 11;   /* les plus petits numeros libres */
    if (enclos(LISTE) != 0) return 12;
    char b[4];
    if (read(3, b, 1) != 1) return 13;          /* avant execve : encore lisible (comme Landlock) */
    execl("/bin/enclos", "enclos", "--apres-execve", (char *)0);
    return 14;
}

/* Enfant : un .exe dont le vrai chemin depasse 127 caracteres. Le resultat passe par un
 * tube ferme au execve : si le Portail avait lance Wine, rien n'y serait ecrit. */
static int exe_trop_long(const char *chemin, int tube) {
    execl(chemin, "bonjour.exe", (char *)0);
    int e = errno;
    write(tube, &e, sizeof e);
    return 0;
}

static int copier(const char *de, const char *vers) {
    int a = open(de, O_RDONLY), b = open(vers, O_WRONLY | O_CREAT | O_TRUNC, 0755), n = 0;
    char t[4096];
    ssize_t k;
    while (a >= 0 && b >= 0 && (k = read(a, t, sizeof t)) > 0) n += (int)write(b, t, (size_t)k);
    if (a >= 0) close(a);
    if (b >= 0) close(b);
    return n;
}

/* readlink /proc/<pid>/<quoi> : 1 si on le voit, 0 si ENOENT, -1 autre */
static int voit(pid_t pid, const char *quoi) {
    char c[64], t[256];
    snprintf(c, sizeof c, "/proc/%d/%s", (int)pid, quoi);
    ssize_t n = readlink(c, t, sizeof t);
    return n > 0 ? 1 : (errno == ENOENT ? 0 : -1);
}

/* Un enfant qui prend son utilisateur et son enclos, le dit sur "pret" ('.' ou 'x'),
 * puis attend la fin du tube "t" et s'en va */
static pid_t attendre_tube(int t[2], int pret, int uid, const char *liste) {
    pid_t p = fork();
    if (p == 0) {
        close(t[1]);
        int ok = !(uid >= 0 && (setgroups(0, 0) || setgid(uid) || setuid(uid))) && !(liste && enclos(liste));
        if (write(pret, ok ? "." : "x", 1) != 1 || !ok) _exit(90);
        char c;
        while (read(t[0], &c, 1) > 0) {}
        _exit(0);
    }
    return p;
}

static int tous_prets(int pret, int n) {   /* 1 si les n enfants ont dit '.' */
    int ok = 1;
    for (int k = 0; k < n; k++) {
        char c = 0;
        if (read(pret, &c, 1) != 1 || c != '.') ok = 0;
    }
    return ok;
}

/* L'enclos 3e partie : dans un enclos qui permet /proc, on ne voit que soi-meme et
 * les processus du meme utilisateur dans un enclos pareil ou plus petit. Code 0 si juste.
 * Un enclos ne change jamais (pas d'enclos dans l'enclos) : les voisins prennent le
 * leur AVANT que l'enfant entre dans le sien. */
static const char LISTE_PROC[] = "r /proc\nr /bin\nr /lib\nr /lib32\n";
static int proc_filtre(pid_t root) {
    int t[2], pr[2];
    if (pipe(t) || pipe(pr)) return 64;
    pid_t cousin = attendre_tube(t, pr[1], 1000, 0);                       /* sans enclos : plus grand */
    pid_t autre = attendre_tube(t, pr[1], 1000, "r /proc\nr /etc\n");     /* voit /etc : pas plus petit */
    pid_t plus_petit = attendre_tube(t, pr[1], 1000, "r /proc\nr /bin\n");
    if (!tous_prets(pr[0], 3)) return 65;
    if (setgroups(0, 0) || setgid(1000) || setuid(1000) || enclos(LISTE_PROC)) return 66;
    pid_t petit = attendre_tube(t, pr[1], -1, 0);                          /* meme enclos (Wine -> wineserver) */
    if (!tous_prets(pr[0], 1)) return 67;
    close(t[0]);
    int code = 0;
    char c[256];
    if (!(readlink("/proc/self/exe", c, sizeof c) > 0 && voit(getpid(), "exe") == 1)) code |= 1;
    if (voit(root, "exe") != 0 || voit(root, "cwd") != 0) code |= 2;   /* root, sans enclos */
    if (voit(cousin, "exe") != 0 || voit(autre, "exe") != 0) code |= 4;
    if (voit(petit, "exe") != 1 || voit(plus_petit, "exe") != 1) code |= 8;
    if (!refuse(open("/proc/1/cmdline", O_RDONLY), ENOENT)) code |= 16;
    if (open("/proc/meminfo", O_RDONLY) < 0) code |= 32;
    close(t[1]);
    while (wait(0) > 0) {}
    return code;
}

int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "--apres-execve")) return apres_execve();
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

    /* 1. Les descripteurs ouverts avant l'enclos */
    fflush(stdout);
    p = fork();
    if (p == 0) _exit(descripteurs_herites());
    waitpid(p, &s, 0);
    verifier(WIFEXITED(s) && WEXITSTATUS(s) == 0,
             "execve dans l'enclos : un fichier ouvert avant (dehors) est ferme (EBADF) ; un fichier permis et un tube restent");

    /* 2. Un .exe au chemin trop long : refuse, jamais coupe en silence */
    struct stat st;
    if (stat("/opt/wine/bin/wine", &st) == 0) {
        char d1[80], d2[160], exe[200];
        snprintf(d1, sizeof d1, "/tmp/%070d", 1);
        snprintf(d2, sizeof d2, "%s/%060d", d1, 2);
        snprintf(exe, sizeof exe, "%s/bonjour.exe", d2);   /* 5 + 70 + 1 + 60 + 12 = 148 caracteres */
        mkdir(d1, 0755); mkdir(d2, 0755);
        int t[2] = { -1, -1 }, e = 0;
        int ok = copier("/bin/bonjour.exe", exe) > 0 && pipe2(t, O_CLOEXEC) == 0;
        fflush(stdout);
        p = ok ? fork() : -1;
        if (p == 0) { close(t[0]); _exit(exe_trop_long(exe, t[1])); }
        if (t[1] >= 0) close(t[1]);
        int lu = p > 0 ? (int)read(t[0], &e, sizeof e) : -1;
        ok = ok && lu == sizeof e && e == ENAMETOOLONG;
        if (p > 0 && lu != sizeof e) kill(p, SIGKILL);   /* Wine a demarre : on ne l'attend pas */
        if (p > 0) waitpid(p, &s, 0);
        if (t[0] >= 0) close(t[0]);
        verifier(ok, "un .exe au chemin de plus de 127 caracteres : refuse (ENAMETOOLONG), Wine ne demarre pas");
        unlink(exe); rmdir(d2); rmdir(d1);
    } else {
        printf("  [--] .exe au chemin trop long : Wine absent, essai saute\n");
    }

    /* 3. /proc filtre (enclos 3e partie) */
    fflush(stdout);
    pid_t moi = getpid();
    p = fork();
    if (p == 0) _exit(proc_filtre(moi));
    waitpid(p, &s, 0);
    int r = WIFEXITED(s) ? WEXITSTATUS(s) : 99;
    verifier(!(r & ~(1 | 8 | 32)) && r < 64,
             "/proc dans l'enclos : root, et wine sans enclos ou dans un autre enclos, sont invisibles (ENOENT)");
    verifier(!(r & 16), "/proc/1/cmdline dans l'enclos : ENOENT");
    verifier(!(r & 1), "/proc/self/exe et /proc/<son pid>/exe marchent encore");
    verifier(!(r & 8), "un processus du meme utilisateur dans un enclos pareil ou plus petit se voit (Wine voit wineserver)");
    verifier(!(r & 32), "/proc/meminfo reste lisible dans l'enclos");
    if (r) printf("       (code %d)\n", r);
    int t[2], pr[2];
    pipe(t); pipe(pr);
    p = attendre_tube(t, pr[1], 1000, LISTE_PROC);
    close(t[0]);
    verifier(tous_prets(pr[0], 1) && voit(p, "exe") == 1 && voit(p, "cwd") == 1,
             "root sans enclos voit tous les processus, comme avant (meme ceux de wine dans un enclos)");
    close(t[1]); close(pr[0]); close(pr[1]);
    waitpid(p, &s, 0);

    unlink("/tmp/enc-dedans/vers-secret"); unlink("/tmp/enc-dedans/relatif"); unlink("/tmp/enc-dedans/vers-racine");
    unlink("/tmp/enc-dehors/secret"); unlink("/tmp/enc-lu/lisible");
    rmdir("/tmp/enc-dedans"); rmdir("/tmp/enc-lu"); rmdir("/tmp/enc-dehors");
    printf("Enclos : %s\n", echecs ? "ECHEC" : "tout est juste");
    return echecs ? 1 : 0;
}
