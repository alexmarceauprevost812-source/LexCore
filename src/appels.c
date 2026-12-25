/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - couche de compatibilite Linux : appels systeme i386
 * Les numeros, les structures et les codes d'erreur sont ceux de Linux,
 * pour qu'un programme compile pour Linux (gcc + glibc) tourne tel quel. */
#include "arret.h"
#include "touches.h"
#include "pty.h"
#include "appels.h"
#include "journal.h"
#include "partage.h"
#include "prises.h"
#include "veille.h"
#include "verrous.h"
#include "io.h"
#include "console.h"
#include "souris.h"
#include "entree.h"
#include "memoire.h"
#include "materiel.h"
#include "tache.h"
#include "processus.h"
#include "fichiers.h"
#include "temps.h"
#include "signaux.h"
#include "terminal.h"
#include "interruptions.h"
#include "disque.h"

struct objet;
static int32_t fb_lire_ecrire(struct objet *o, uint32_t tampon, uint32_t taille, int ecrire);

/* Numeros Linux i386 (arch/x86/entry/syscalls/syscall_32.tbl) */
enum {
    SYS_EXIT = 1, SYS_FORK = 2, SYS_CHDIR = 12, SYS_KILL = 37, SYS_DUP = 41, SYS_PIPE = 42,
    SYS_FCNTL = 55, SYS_SETPGID = 57, SYS_UMASK = 60, SYS_DUP2 = 63, SYS_GETPGRP = 65, SYS_SETSID = 66,
    SYS_GETPGID = 132, SYS_FCHDIR = 133, SYS_READV = 145, SYS_GETSID = 147, SYS_LSTAT64 = 196,
    SYS_FCNTL64 = 221, SYS_TGKILL = 270, SYS_FACCESSAT = 307, SYS_DUP3 = 330, SYS_PIPE2 = 331,
    SYS_FACCESSAT2 = 439, SYS_PAUSE = 29, SYS_SIGRETURN = 119, SYS_RT_SIGRETURN = 173,
    SYS_RT_SIGPENDING = 176, SYS_RT_SIGSUSPEND = 179, SYS_SIGALTSTACK = 186, SYS_TKILL = 238,
    SYS_POLL = 168, SYS_PPOLL = 309, SYS_PPOLL64 = 414, SYS_NEWSELECT = 142, SYS_PRCTL = 172, SYS_MSYNC = 144, SYS_SENDFILE = 187, SYS_SENDFILE64 = 239, SYS_UNLINK = 10, SYS_TIME = 13, SYS_RENAME = 38,
    SYS_REBOOT = 88, SYS_MKDIR = 39, SYS_RMDIR = 40, SYS_GETTIMEOFDAY = 78, SYS_TRUNCATE = 92, SYS_FTRUNCATE = 93,
    SYS_FSYNC = 118, SYS_FDATASYNC = 148, SYS_TRUNCATE64 = 193, SYS_FTRUNCATE64 = 194,
    SYS_GETDENTS64 = 220, SYS_MKDIRAT = 296, SYS_UNLINKAT = 301, SYS_RENAMEAT = 302,
    SYS_RENAMEAT2 = 353, SYS_WAITPID = 7, SYS_EXECVE = 11, SYS_GETPPID = 64,
    SYS_WAIT4 = 114, SYS_CLONE = 120, SYS_VFORK = 190, SYS_READ = 3, SYS_WRITE = 4, SYS_OPEN = 5, SYS_CLOSE = 6,
    SYS_LSEEK = 19, SYS_GETPID = 20, SYS_GETUID = 24, SYS_ACCESS = 33, SYS_BRK = 45,
    SYS_GETGID = 47, SYS_GETEUID = 49, SYS_GETEGID = 50, SYS_IOCTL = 54,
    SYS_READLINK = 85, SYS_SYSINFO = 116, SYS_GETRUSAGE = 77, SYS_SETXATTR = 226, SYS_LSETXATTR = 227, SYS_FSETXATTR = 228, SYS_GETXATTR = 229, SYS_LGETXATTR = 230, SYS_FGETXATTR = 231, SYS_LISTXATTR = 232, SYS_LLISTXATTR = 233, SYS_FLISTXATTR = 234, SYS_SYMLINK = 83, SYS_SYMLINKAT = 304, SYS_LINK = 9, SYS_LINKAT = 303, SYS_STATFS = 99, SYS_FSTATFS = 100, SYS_STATFS64 = 268, SYS_FSTATFS64 = 269, SYS_CHMOD = 15, SYS_FCHMOD = 94, SYS_FCHMODAT = 306, SYS_MUNMAP = 91, SYS_UNAME = 122, SYS_MPROTECT = 125,
    SYS_LLSEEK = 140, SYS_PSELECT6 = 308, SYS_PSELECT6_TIME64 = 413, SYS_EPOLL_CREATE = 254, SYS_EPOLL_CTL = 255, SYS_EPOLL_WAIT = 256, SYS_EPOLL_PWAIT = 319, SYS_EPOLL_CREATE1 = 329, SYS_EPOLL_PWAIT2 = 441, SYS_EVENTFD = 323, SYS_EVENTFD2 = 328, SYS_SOCKETCALL = 102, SYS_SOCKET = 359, SYS_SOCKETPAIR = 360, SYS_BIND = 361, SYS_CONNECT = 362, SYS_LISTEN = 363, SYS_ACCEPT4 = 364, SYS_GETSOCKOPT = 365, SYS_SETSOCKOPT = 366, SYS_GETSOCKNAME = 367, SYS_GETPEERNAME = 368, SYS_SENDTO = 369, SYS_SENDMSG = 370, SYS_RECVFROM = 371, SYS_RECVMSG = 372, SYS_SHUTDOWN = 373, SYS_UTIMENSAT = 320, SYS_UTIMENSAT_TIME64 = 412, SYS_PREAD64 = 180, SYS_PWRITE64 = 181, SYS_WRITEV = 146, SYS_SCHED_YIELD = 158, SYS_NANOSLEEP = 162, SYS_ALARM = 27, SYS_SETITIMER = 104, SYS_GETITIMER = 105, SYS_CLOCK_GETRES = 266, SYS_CLOCK_GETRES64 = 406,
    SYS_RT_SIGACTION = 174, SYS_RT_SIGPROCMASK = 175, SYS_GETCWD = 183,
    SYS_UGETRLIMIT = 191, SYS_SETRLIMIT = 75, SYS_GETRLIMIT = 76,
    SYS_SETUID = 23, SYS_SETGID = 46, SYS_SETREUID = 70, SYS_SETREGID = 71, SYS_GETGROUPS = 80,
    SYS_SETGROUPS = 81, SYS_SETRESUID = 164, SYS_GETRESUID = 165, SYS_SETRESGID = 170, SYS_GETRESGID = 171,
    SYS_LCHOWN = 16, SYS_CHOWN = 182, SYS_FCHOWN = 95, SYS_SETFSUID = 138, SYS_SETFSGID = 139,
    SYS_SETREUID32 = 203, SYS_SETREGID32 = 204, SYS_GETGROUPS32 = 205, SYS_SETGROUPS32 = 206,
    SYS_FCHOWN32 = 207, SYS_SETRESUID32 = 208, SYS_GETRESUID32 = 209, SYS_SETRESGID32 = 210,
    SYS_GETRESGID32 = 211, SYS_CHOWN32 = 212, SYS_SETUID32 = 213, SYS_SETGID32 = 214,
    SYS_SETFSUID32 = 215, SYS_SETFSGID32 = 216, SYS_LCHOWN32 = 198, SYS_FCHOWNAT = 298, SYS_LEXCORE_ENCLOS = 1000, SYS_MMAP2 = 192, SYS_STAT64 = 195, SYS_FSTAT64 = 197,
    SYS_GETUID32 = 199, SYS_GETGID32 = 200, SYS_GETEUID32 = 201, SYS_GETEGID32 = 202,
    SYS_GETTID = 224, SYS_SET_THREAD_AREA = 243, SYS_EXIT_GROUP = 252,
    SYS_SET_TID_ADDRESS = 258, SYS_CLOCK_GETTIME = 265, SYS_CLOCK_NANOSLEEP = 267, SYS_OPENAT = 295,
    SYS_FSTATAT64 = 300, SYS_READLINKAT = 305, SYS_SET_ROBUST_LIST = 311,
    SYS_PRLIMIT64 = 340, SYS_GETRANDOM = 355, SYS_STATX = 383, SYS_ARCH_PRCTL = 384,
    SYS_RSEQ = 386, SYS_MADVISE = 219, SYS_CLONE3 = 435, SYS_FUTEX = 240, SYS_FUTEX_TIME64 = 422, SYS_SCHED_GETAFFINITY = 242, SYS_SCHED_SETAFFINITY = 241, SYS_CLOCK_GETTIME64 = 403, SYS_CLOCK_NANOSLEEP64 = 407,
};

/* Codes d'erreur Linux */
enum { EINTR = 4, EIO = 5, EPIPE = 32, ERANGE = 34, ENAMETOOLONG = 36, ESRCH = 3, EPERM = 1, EEXIST = 17, EACCES = 13, ENOENT = 2, E2BIG = 7, ENOEXEC = 8, EBADF = 9, ECHILD = 10, EAGAIN = 11, ENOMEM = 12, EFAULT = 14, ENOTDIR = 20, EISDIR = 21,
       EINVAL = 22, EMFILE = 24, ENODEV = 19, ENOSPC = 28, ENOTTY = 25, EROFS = 30, ESPIPE = 29, ENOSYS = 38, ETIMEDOUT = 110 };

#define AT_FDCWD        -100
#define AT_EMPTY_PATH   0x1000
#define AT_SYMLINK_NOFOLLOW 0x100
#define O_ACCMODE       3
#define O_WRONLY        1
#define O_RDWR          2
#define O_CREAT         0100
#define O_EXCL          0200
#define O_TRUNC         01000
#define O_APPEND        02000
#define O_NONBLOCK      04000
#define O_DIRECTORY     0200000
#define O_CLOEXEC       02000000
#define F_DUPFD         0
#define F_GETFD         1
#define F_SETFD         2
#define F_GETFL         3
#define F_SETFL         4
#define F_GETLK         5
#define F_SETLK         6
#define F_SETLKW        7
#define F_DUPFD_CLOEXEC 1030
#define AT_REMOVEDIR    0x200
#define MAP_SHARED      0x01
#define MAP_PRIVATE     0x02
#define PROT_WRITE      0x2
#define MAP_FIXED       0x10
#define MAP_ANONYMOUS   0x20
#define MAP_FIXED_NOREPLACE 0x100000
#define CLONE_VM        0x00000100
#define CLONE_FILES     0x00000400
#define CLONE_SIGHAND   0x00000800
#define CLONE_VFORK     0x00004000
#define CLONE_THREAD    0x00010000
#define CLONE_SETTLS    0x00080000
#define CLONE_CHILD_CLEARTID 0x00200000
#define CLONE_PARENT_SETTID 0x00100000
#define CLONE_CHILD_SETTID  0x01000000
#define WNOHANG         1

/* La memoire du programme ou le noyau va ecrire : il faut que le programme ait lui-meme le droit d'y ecrire */
static int memoire_ok(uint32_t adresse, uint32_t taille) {
    return taille == 0 || pages_utilisateur_valide(tache_repertoire(), adresse, taille);
}

/* Celle que le noyau ne fait que lire (un nom de fichier, ce que write envoie) : en lecture seule, c'est bon */
static int memoire_lue(uint32_t adresse, uint32_t taille) {
    return taille == 0 || pages_utilisateur_lisible(tache_repertoire(), adresse, taille);
}

/* Lit une chaine du programme (au plus max-1 caracteres) */
static int chaine_utilisateur(uint32_t adresse, char *dest, uint32_t max) {
    for (uint32_t i = 0; i < max; i++) {
        if (!memoire_lue(adresse + i, 1)) return -EFAULT;
        dest[i] = *(const char *)(adresse + i);
        if (!dest[i]) return 0;
    }
    return -EINVAL;
}

static void mettre_zero(void *p, uint32_t n) { uint8_t *o = p; while (n--) *o++ = 0; }

static void copier_chaine(char *dest, const char *src) { while ((*dest++ = *src++)) { } }

/* ---------- Descripteurs : console, fichiers, tubes ---------- */

/* Un appel peut s'endormir (attendre le disque) : un autre thread du meme processus
 * pourrait alors fermer le descripteur et liberer l'objet sous nos pieds. Chaque objet
 * trouve ici est donc tenu (une reference de plus) jusqu'a la fin de l'appel. */
static void tenir(struct objet *o) {
    void **t = tache_tenus();
    for (int i = 0; i < TACHE_TENUS; i++) if (t[i] == o) return;
    for (int i = 0; i < TACHE_TENUS; i++) if (!t[i]) { t[i] = objet_prendre(o); return; }
}

void appels_lacher_tenus(void) {
    void **t = tache_tenus();
    for (int i = 0; i < TACHE_TENUS; i++)
        if (t[i]) { struct objet *o = t[i]; t[i] = 0; objet_lacher(o); }
}

static struct objet *descripteur(int fd) {
    struct processus_info *p = tache_processus();
    if (!p || fd < 0 || fd >= FD_MAX) return 0;
    struct objet *o = p->fds[fd];
    if (o) tenir(o);
    return o;
}

/* Range l'objet dans le plus petit descripteur libre >= min */
/* Plus haut descripteur permis + 1 : RLIMIT_NOFILE, jamais plus que la table */
static int fds_permis(const struct processus_info *p) {
    uint64_t l = p->limites[RLIMIT_NOFILE].douce;
    return l < FD_MAX ? (int)l : FD_MAX;
}

static int installer(struct objet *o, int min, int fermer_exec) {
    struct processus_info *p = tache_processus();
    for (int fd = min < 0 ? 0 : min; fd < fds_permis(p); fd++)
        if (!p->fds[fd]) { p->fds[fd] = o; p->fermer_exec[fd] = (uint8_t)(fermer_exec != 0); return fd; }
    return -EMFILE;
}

static int32_t peripherique_lire(struct objet *o, uint32_t tampon, uint32_t taille);
static int32_t envoyer(int fd, uint32_t iov, uint32_t niov, uint32_t controle, uint32_t controle_taille, int drapeaux);
static int32_t recevoir(int fd, uint32_t iov, uint32_t niov, uint32_t controle, uint32_t *controle_taille,
                        int drapeaux, uint32_t *drapeaux_sortie);

static int32_t sys_write(int fd, uint32_t tampon, uint32_t taille) {
    struct objet *o = descripteur(fd);
    if (!o) return -EBADF;
    if (!memoire_lue(tampon, taille)) return -EFAULT;
    if ((o->drapeaux & O_ACCMODE) == 0) return -EBADF;
    if (o->type == OBJ_PTY) return pty_ecrire(o, (const uint8_t *)tampon, taille);
    if (o->type == OBJ_CONSOLE) {
        const char *p = (const char *)tampon;
        if (fd == 2) console_couleur(ROUGE_CLAIR, NOIR);
        for (uint32_t i = 0; i < taille; i++) kputc(p[i]);
        if (fd == 2) console_couleur(GRIS_CLAIR, NOIR);
        return (int32_t)taille;
    }
    if (o->type == OBJ_PERIPH && o->peripherique == PERIPH_VIDER_CACHE) {   /* "1", "2" ou "3" */
        char c = taille ? *(const char *)tampon : 0;
        if (c < '1' || c > '3') return -EINVAL;
        fs_cache_vider();
        return (int32_t)taille;
    }
    if (o->type == OBJ_PERIPH && o->peripherique == PERIPH_FB) return fb_lire_ecrire(o, tampon, taille, 1);
    if (o->type == OBJ_PERIPH && (o->peripherique == PERIPH_EVDEV || o->peripherique == PERIPH_ABSOLUE)) return -EINVAL;   /* pas d'evenements injectes */
    if (o->type == OBJ_PERIPH) return (int32_t)taille;        /* tout est jete */
    if (o->type == OBJ_COMPTEUR) {
        if (taille < 8) return -EINVAL;
        return compteur_ecrire(o->compteur, *(uint64_t *)tampon, o->drapeaux & O_NONBLOCK);
    }
    if (o->type == OBJ_VEILLE) return -EINVAL;
    if (o->type == OBJ_PRISE) {
        uint32_t iov[2] = { tampon, taille };
        return envoyer(fd, (uint32_t)iov, 1, 0, 0, 0);
    }
    if (o->type == OBJ_TUBE) {
        int n = tube_ecrire(o->tube, (const uint8_t *)tampon, taille, o->drapeaux & O_NONBLOCK);
        if (n == -EPIPE) signal_envoyer_thread(tache_id(), SIGPIPE);   /* plus personne ne lit */
        return n;
    }
    if (o->fichier.dossier) return -EISDIR;
    if (taille == 0) return 0;
    if (o->drapeaux & O_APPEND) { fs_actualiser(&o->fichier); o->position = o->fichier.taille; }
    int n = fs_ecrire(&o->fichier, o->position, (const void *)tampon, taille);
    if (n > 0) o->position += (uint32_t)n;
    return n;
}

/* Pour le monde Windows (portail.c) */
int appels_memoire_ok(uint32_t adresse, uint32_t taille) { return memoire_ok(adresse, taille); }
int32_t appels_ecrire(int fd, uint32_t tampon, uint32_t taille) { return sys_write(fd, tampon, taille); }

static int32_t sys_writev(int fd, uint32_t iov, int nombre) {
    if (nombre < 0 || nombre > 1024 || !memoire_lue(iov, (uint32_t)nombre * 8)) return -EINVAL;
    int32_t total = 0;
    for (int i = 0; i < nombre; i++) {
        uint32_t *v = (uint32_t *)(iov + (uint32_t)i * 8);
        if (!v[1]) continue;
        int32_t r = sys_write(fd, v[0], v[1]);
        if (r < 0) return total ? total : r;
        total += r;
    }
    return total;
}

static int32_t sys_read(int fd, uint32_t tampon, uint32_t taille) {
    struct objet *o = descripteur(fd);
    if (!o) return -EBADF;
    if (!memoire_ok(tampon, taille)) return -EFAULT;
    if ((o->drapeaux & O_ACCMODE) == O_WRONLY) return -EBADF;
    if (taille == 0) return 0;
    if (o->type == OBJ_CONSOLE) return terminal_lire((char *)tampon, taille, o->drapeaux & O_NONBLOCK);
    if (o->type == OBJ_PTY) return pty_lire(o, (uint8_t *)tampon, taille);
    if (o->type == OBJ_TUBE) return tube_lire(o->tube, (uint8_t *)tampon, taille, o->drapeaux & O_NONBLOCK);
    if (o->type == OBJ_PERIPH) return peripherique_lire(o, tampon, taille);
    if (o->type == OBJ_COMPTEUR) {
        if (taille < 8) return -EINVAL;
        uint64_t v;
        int n = compteur_lire(o->compteur, &v, o->drapeaux & O_NONBLOCK);
        if (n > 0 && copie_sure((void *)tampon, &v, 8) < 0) return -EFAULT;   /* a pu dormir */
        return n;
    }
    if (o->type == OBJ_VEILLE) return -EINVAL;
    if (o->type == OBJ_PRISE) {
        uint32_t iov[2] = { tampon, taille };
        return recevoir(fd, (uint32_t)iov, 1, 0, 0, 0, 0);
    }
    if (o->fichier.dossier) return -EISDIR;
    int n = fs_lire(&o->fichier, o->position, (void *)tampon, taille);
    if (n < 0) return -EIO;
    o->position += (uint32_t)n;
    return n;
}

/* pread64 / pwrite64 : a une position donnee, sans bouger celle du fichier */
static int32_t sys_pread_pwrite(int ecrire, int fd, uint32_t tampon, uint32_t taille, uint32_t bas, uint32_t haut) {
    struct objet *o = descripteur(fd);
    if (!o) return -EBADF;
    int proc = o->type == OBJ_PERIPH && PERIPH_EST_PROC(o->peripherique);
    if (o->type != OBJ_FICHIER && !proc) return -ESPIPE;
    if (proc && ecrire) return -EBADF;
    if (haut || (int32_t)bas < 0) return -EINVAL;   /* fichiers de moins de 2 Go */
    uint32_t garde = o->position;
    int drapeaux = o->drapeaux;
    o->position = bas;
    o->drapeaux &= ~O_APPEND;
    int32_t n = ecrire ? sys_write(fd, tampon, taille) : sys_read(fd, tampon, taille);
    o->position = garde;
    o->drapeaux = drapeaux;
    return n;
}

static int32_t sys_readv(int fd, uint32_t iov, int nombre) {
    if (nombre < 0 || nombre > 1024 || !memoire_ok(iov, (uint32_t)nombre * 8)) return -EINVAL;
    int32_t total = 0;
    for (int i = 0; i < nombre; i++) {
        uint32_t *v = (uint32_t *)(iov + (uint32_t)i * 8);
        if (!v[1]) continue;
        int32_t r = sys_read(fd, v[0], v[1]);
        if (r < 0) return total ? total : r;
        total += r;
        if ((uint32_t)r < v[1]) break;
    }
    return total;
}

/* Chemin complet d'un chemin du programme, relatif au dossier courant ou a un dossier ouvert */
static int chemin_utilisateur(int dossier_fd, uint32_t chemin_u, char *chemin) {
    char brut[256];
    int e = chaine_utilisateur(chemin_u, brut, sizeof brut);
    if (e < 0) return e == -EINVAL ? -ENAMETOOLONG : e;
    if (!brut[0]) return -ENOENT;
    const char *base = "/";
    if (brut[0] != '/') {
        if (dossier_fd == AT_FDCWD) base = tache_processus()->cwd;
        else {
            struct objet *o = descripteur(dossier_fd);
            if (!o) return -EBADF;
            if (o->type != OBJ_FICHIER || !o->fichier.dossier) return -ENOTDIR;
            base = o->chemin;
        }
    }
    return chemin_resoudre(base, brut, chemin);
}

/* ---------- Peripheriques : /dev/null, /dev/zero, /dev/urandom ---------- */

static const struct { const char *chemin; int genre; uint32_t numero; } peripheriques[] = {
    { "/dev/null",    PERIPH_NUL,    0x0103 },     /* majeur 1, mineur 3 : comme Linux */
    { "/dev/zero",    PERIPH_ZERO,   0x0105 },
    { "/dev/random",  PERIPH_HASARD, 0x0108 },
    { "/dev/urandom", PERIPH_HASARD, 0x0109 },
    { "/dev/fb0",     PERIPH_FB,     0x1D00 },     /* l'ecran graphique : majeur 29, comme Linux */
    { "/dev/input/mice",   PERIPH_SOURIS, 0x0D3F },   /* la souris : majeur 13, mineurs 63 et 64 */
    { "/dev/tty",     PERIPH_TTY,    0x0500 },     /* la console : un seul terminal virtuel, le 1 */
    { "/dev/console", PERIPH_TTY,    0x0501 },
    { "/dev/tty0",    PERIPH_TTY,    0x0400 },
    { "/dev/tty1",    PERIPH_TTY,    0x0401 },
    { "/dev/ptmx",    PERIPH_PTMX,   0x0502 },     /* les pseudo-terminaux (pty.c) ; /dev/pts/N plus bas */
    { "/dev/input/event0", PERIPH_EVDEV,  0x0D40 },
    { "/dev/input/event2", PERIPH_ABSOLUE, 0x0D42 },   /* la souris d'une fenetre : des positions */
    { "/dev/input/event1", PERIPH_TOUCHES, 0x0D41 },   /* le clavier en evdev (touches.c) */
    { "/proc/meminfo", PERIPH_MEMINFO, 0 },     /* fichiers ordinaires de taille 0, comme sous Linux */
    { "/proc/stat",    PERIPH_STAT,    0 },
    { "/proc/materiel", PERIPH_MATERIEL, 0 },   /* de LexCore : le materiel trouve au demarrage */
    { "/proc/sys/vm/drop_caches", PERIPH_VIDER_CACHE, 0 },   /* echo 3 > ... : vider le cache (root) */
};

/* Les fichiers fabriques par le noyau (/dev/null, /proc/...) ne sont pas sur le disque :
 * l'enclos les juge sur leur chemin (il n'y a pas de lien a suivre). Hors de l'enclos,
 * ils n'existent pas. Exception voulue : un peripherique caractere (/dev/null, /dev/zero,
 * /dev/random, /dev/urandom) visible s'ecrit meme si /dev est en lecture seule dans
 * l'enclos : ecrire dans /dev/null ne touche aucun fichier. /proc reste en lecture seule. */
static int peripherique_de(const char *chemin, uint32_t *numero);

static int virtuel_cache(const char *chemin) {
    const struct enclos *e = enclos_courant();
    int g = e ? peripherique_de(chemin, 0) : 0;   /* l'ecran et la souris : seulement si l'enclos les nomme */
    if ((g == PERIPH_FB || PERIPH_EST_SOURIS(g) || g == PERIPH_TTY || g == PERIPH_TOUCHES) && !enclos_nomme(e, chemin)) return 1;
    return e && enclos_juger(e, chemin) == ENCLOS_INVISIBLE;
}

static int peripherique_de(const char *chemin, uint32_t *numero) {
    int n = pty_numero_chemin(chemin);         /* /dev/pts/N : seulement s'il existe */
    if (n >= 0) {
        if (!pty_existe((uint32_t)n)) return 0;
        if (numero) *numero = 0x8800 | (uint32_t)n;   /* majeur 136, comme Linux */
        return PERIPH_PTS;
    }
    for (uint32_t i = 0; i < sizeof peripheriques / sizeof peripheriques[0]; i++) {
        const char *a = chemin, *b = peripheriques[i].chemin;
        while (*a && *a == *b) { a++; b++; }
        if (!*a && !*b) {
            if (numero) *numero = peripheriques[i].numero;
            return peripheriques[i].genre;
        }
    }
    return 0;
}

static uint32_t numero_de_genre(int genre) {
    for (uint32_t i = 0; i < sizeof peripheriques / sizeof peripheriques[0]; i++)
        if (peripheriques[i].genre == genre) return peripheriques[i].numero;
    return 0;
}

static int32_t sys_getrandom(uint32_t tampon, uint32_t taille);

/* ---------- /dev/fb0 : l'ecran graphique, comme le pilote fbdev de Linux ---------- */
static int32_t fb_lire_ecrire(struct objet *o, uint32_t tampon, uint32_t taille, int ecrire) {
    const struct console_ecran *e = console_fb();
    volatile uint8_t *m = console_fb_memoire();
    uint32_t total = e->pas * e->hauteur;
    if (o->position >= total) return ecrire && taille ? -ENOSPC : 0;
    if (taille > total - o->position) taille = total - o->position;
    for (uint32_t k = 0; k < taille; k++) {
        if (ecrire) m[o->position + k] = ((const uint8_t *)tampon)[k];
        else ((uint8_t *)tampon)[k] = m[o->position + k];
    }
    o->position += taille;
    return (int32_t)taille;
}

static int32_t fb_ioctl(uint32_t commande, uint32_t arg) {
    const struct console_ecran *e = console_fb();
    switch (commande) {
    case 0x4600:                               /* FBIOGET_VSCREENINFO : struct fb_var_screeninfo, 160 octets */
    case 0x4601: {                             /* FBIOPUT_VSCREENINFO : seul le mode courant est accepte */
        if (!memoire_ok(arg, 160)) return -EFAULT;
        uint32_t *v = (uint32_t *)arg;
        if (commande == 0x4601 && ((v[0] && v[0] != e->largeur) || (v[1] && v[1] != e->hauteur) || (v[6] && v[6] != 32)))
            return -EINVAL;
        for (int i = 0; i < 40; i++) v[i] = 0;
        v[0] = v[2] = e->largeur; v[1] = v[3] = e->hauteur;   /* xres, yres, virtuels */
        v[6] = 32;                             /* bits par pixel */
        v[8] = e->rouge; v[9] = 8;             /* rouge : decalage, longueur */
        v[11] = e->vert; v[12] = 8;
        v[14] = e->bleu; v[15] = 8;
        v[22] = v[23] = 0xFFFFFFFFu;           /* taille en mm : inconnue */
        return 0;
    }
    case 0x4602: {                             /* FBIOGET_FSCREENINFO : struct fb_fix_screeninfo, 68 octets */
        if (!memoire_ok(arg, 68)) return -EFAULT;
        uint8_t *f = (uint8_t *)arg;
        for (int i = 0; i < 68; i++) f[i] = 0;
        const char *nom = "lexcore-efifb";
        for (int i = 0; nom[i]; i++) f[i] = (uint8_t)nom[i];
        *(uint32_t *)(f + 16) = e->phys;       /* smem_start */
        *(uint32_t *)(f + 20) = e->pas * e->hauteur;   /* smem_len */
        *(uint32_t *)(f + 24) = 0;             /* FB_TYPE_PACKED_PIXELS */
        *(uint32_t *)(f + 32) = 2;             /* FB_VISUAL_TRUECOLOR */
        *(uint32_t *)(f + 44) = e->pas;        /* line_length */
        return 0;
    }
    case 0x4606: case 0x4611: return 0;        /* FBIOPAN_DISPLAY, FBIOBLANK : rien a faire */
    case 0x4605:                               /* FBIOPUTCMAP : en couleurs vraies, Linux l'accepte sans rien en faire */
        return memoire_ok(arg, 24) ? 0 : -EFAULT;
    default:
        journal_manque_nombre("ioctl fb0", commande);
        return -ENOTTY;
    }
}

/* ---------- /proc : le texte est fabrique a chaque lecture ---------- */

static void texte_ajouter(char *t, uint32_t *n, const char *s) {
    while (*s && *n < 511) t[(*n)++] = *s++;
    t[*n] = 0;
}

static void texte_nombre(char *t, uint32_t *n, uint32_t v) {
    char c[11];
    int i = 10;
    c[i] = 0;
    do { c[--i] = (char)('0' + v % 10); v /= 10; } while (v);
    texte_ajouter(t, n, c + i);
}

static uint32_t proc_texte(int genre, char *t) {
    uint32_t n = 0;
    t[0] = 0;
    if (genre == PERIPH_MEMINFO) {             /* ce que Wine lit pour GlobalMemoryStatusEx */
        uint32_t total = pmm_pages_totales() * (TAILLE_PAGE / 1024), libre = pmm_pages_libres() * (TAILLE_PAGE / 1024);
        texte_ajouter(t, &n, "MemTotal:       "); texte_nombre(t, &n, total); texte_ajouter(t, &n, " kB\n");
        texte_ajouter(t, &n, "MemFree:        "); texte_nombre(t, &n, libre); texte_ajouter(t, &n, " kB\n");
        texte_ajouter(t, &n, "MemAvailable:   "); texte_nombre(t, &n, libre); texte_ajouter(t, &n, " kB\n");
        texte_ajouter(t, &n, "Buffers:        0 kB\nCached:         0 kB\n");
        texte_ajouter(t, &n, "SwapTotal:      0 kB\nSwapFree:       0 kB\n");   /* pas de memoire d'echange */
    } else if (genre == PERIPH_STAT) {         /* temps processeur en centiemes : user nice system idle ... */
        uint32_t u, s, i;
        tache_temps_processeur(&u, &s, &i);
        for (int ligne = 0; ligne < 2; ligne++) {
            texte_ajouter(t, &n, ligne ? "cpu0 " : "cpu  ");
            texte_nombre(t, &n, u); texte_ajouter(t, &n, " 0 ");
            texte_nombre(t, &n, s); texte_ajouter(t, &n, " ");
            texte_nombre(t, &n, i); texte_ajouter(t, &n, " 0 0 0 0 0 0\n");
        }
        texte_ajouter(t, &n, "btime "); texte_nombre(t, &n, temps_unix() - horloge_ticks() / 100);
        texte_ajouter(t, &n, "\nprocesses "); texte_nombre(t, &n, tache_nombre());
        texte_ajouter(t, &n, "\n");
    }
    return n;
}

static int32_t peripherique_lire(struct objet *o, uint32_t tampon, uint32_t taille) {
    if (PERIPH_EST_PROC(o->peripherique)) {
        char fabrique[512];
        const char *t = fabrique;
        uint32_t n;
        if (o->peripherique == PERIPH_MATERIEL) t = materiel_texte(&n);
        else n = proc_texte(o->peripherique, fabrique);
        if (o->position >= n) return 0;
        if (taille > n - o->position) taille = n - o->position;
        for (uint32_t k = 0; k < taille; k++) ((char *)tampon)[k] = t[o->position + k];
        o->position += taille;
        return (int32_t)taille;
    }
    if (o->peripherique == PERIPH_FB) return fb_lire_ecrire(o, tampon, taille, 0);
    if (o->peripherique == PERIPH_TOUCHES)
        return touches_lire(&o->position, (uint8_t *)tampon, taille, o->drapeaux & O_NONBLOCK);
    if (PERIPH_EST_SOURIS(o->peripherique))
        return souris_lire(PERIPH_GENRE_SOURIS(o->peripherique), &o->position,
                           (uint8_t *)tampon, taille, o->drapeaux & O_NONBLOCK);
    if (o->peripherique == PERIPH_NUL) return 0;            /* fin de fichier tout de suite */
    if (o->peripherique == PERIPH_HASARD) return sys_getrandom(tampon, taille);
    mettre_zero((void *)tampon, taille);
    return (int32_t)taille;
}

static int32_t ouvrir(int dossier_fd, uint32_t chemin_u, int drapeaux, uint32_t permissions) {
    char chemin[256];
    int e = chemin_utilisateur(dossier_fd, chemin_u, chemin);
    if (e < 0) return e;

    int genre = peripherique_de(chemin, 0);
    if (genre && virtuel_cache(chemin)) return -ENOENT;                       /* hors de l'enclos */
    if (genre && PERIPH_EST_PROC(genre) && (drapeaux & 3)) return -EACCES;   /* /proc : lecture seule */
    if (genre == PERIPH_VIDER_CACHE && ((drapeaux & 3) != O_WRONLY || identite_courante()->euid != 0))
        return -EACCES;                                                       /* comme Linux : 0200, root */
    if (genre == PERIPH_FB && !console_fb()) return -ENODEV;                  /* pas d'ecran graphique */
    if (PERIPH_EST_SOURIS(genre) && !souris_presente()) return -ENODEV;
    if (genre == PERIPH_TTY && chemin[8] == 0 && pty_de_session(tache_processus()->sid) >= 0)
        genre = PERIPH_PTS;                    /* /dev/tty sous xterm : le pseudo-terminal de la session */
    if (genre == PERIPH_PTMX || genre == PERIPH_PTS) {
        int err = 0;
        struct objet *o = genre == PERIPH_PTMX ? pty_ouvrir_maitre(drapeaux & (3 | O_NONBLOCK), &err)
            : pty_ouvrir_esclave(genre == PERIPH_PTS && chemin[5] == 'p' ? (uint32_t)pty_numero_chemin(chemin)
                                 : (uint32_t)pty_de_session(tache_processus()->sid), drapeaux & (3 | O_NONBLOCK | 0400), &err);
        if (!o) return err;
        int fd = installer(o, 0, drapeaux & O_CLOEXEC);
        if (fd < 0) objet_lacher(o);
        return fd;
    }
    if (genre == PERIPH_TTY) {                                                /* la console elle-meme */
        struct objet *o = objet_nouveau(OBJ_CONSOLE, drapeaux & (3 | O_NONBLOCK));
        if (!o) return -ENOMEM;
        int fd = installer(o, 0, drapeaux & O_CLOEXEC);
        if (fd < 0) objet_lacher(o);
        return fd;
    }
    if (genre) {
        struct objet *o = objet_nouveau(OBJ_PERIPH, drapeaux & ~(O_CREAT | O_EXCL | O_TRUNC | O_CLOEXEC));
        if (!o) return -ENOMEM;
        o->peripherique = genre;
        if (genre == PERIPH_TOUCHES) o->position = touches_position_depart();
        if (genre == PERIPH_ABSOLUE) souris_absolue_allumer();
        if (PERIPH_EST_SOURIS(genre))      /* rien de vieux : a partir de maintenant */
            o->position = souris_position_depart(PERIPH_GENRE_SOURIS(genre));
        copier_chaine(o->chemin, chemin);
        int fd = installer(o, 0, drapeaux & O_CLOEXEC);
        if (fd < 0) objet_lacher(o);
        return fd;
    }

    struct fichier_info f;
    e = fs_chercher(chemin, &f);
    if (e == -EACCES) return e;                /* un dossier du chemin ne se laisse pas traverser */
    if (e < 0) {
        if (!(drapeaux & O_CREAT)) return -ENOENT;
        e = fs_creer(chemin, 0, &f);           /* verifie le droit d'ecrire dans le dossier */
        if (e < 0) return e;
        fs_permissions(&f, (uint16_t)(permissions & 07777 & ~tache_processus()->masque_creation));
    } else if ((drapeaux & O_CREAT) && (drapeaux & O_EXCL)) {
        return -EEXIST;
    } else {                                   /* un fichier qui existe : les droits de l'appelant */
        int voulu = ((drapeaux & O_ACCMODE) != O_WRONLY ? DROIT_LIRE : 0) |
                    ((drapeaux & O_ACCMODE) != 0 || (drapeaux & O_TRUNC) ? DROIT_ECRIRE : 0);
        if (fs_droit(&f, voulu) < 0) return -EACCES;
        if ((voulu & DROIT_ECRIRE) && !f.dossier && fs_lecture_seule()) return -EROFS;   /* comme Linux */
    }
    if ((drapeaux & O_DIRECTORY) && !f.dossier) return -ENOTDIR;
    if (f.dossier && (drapeaux & O_ACCMODE) != 0) return -EISDIR;
    if ((drapeaux & O_TRUNC) && (drapeaux & O_ACCMODE) != 0 && f.taille) {
        e = fs_tronquer(&f, 0);
        if (e < 0) return e;
    }
    struct objet *o = objet_nouveau(OBJ_FICHIER, drapeaux & ~(O_CREAT | O_EXCL | O_TRUNC | O_CLOEXEC));
    if (!o) return -ENOMEM;
    o->fichier = f;
    fs_ouvert_prendre(f.inode);                /* objet_lacher fera fs_ouvert_lacher */
    copier_chaine(o->chemin, chemin);
    int fd = installer(o, 0, drapeaux & O_CLOEXEC);
    if (fd < 0) objet_lacher(o);
    return fd;
}

static int32_t sys_close(int fd) {
    struct objet *o = descripteur(fd);
    if (!o) return -EBADF;
    tache_processus()->fds[fd] = 0;
    if (o->type == OBJ_FICHIER) verrous_lacher(o->fichier.inode, tache_tgid());   /* POSIX : tout close lache */
    objet_lacher(o);
    return 0;
}

static int32_t sys_dup2(int ancien, int nouveau, int drapeaux, int dup3) {
    struct objet *o = descripteur(ancien);
    struct processus_info *p = tache_processus();
    if (!o || nouveau < 0 || nouveau >= fds_permis(p)) return -EBADF;   /* RLIMIT_NOFILE, comme Linux */
    if (ancien == nouveau) return dup3 ? -EINVAL : nouveau;
    struct objet *vieux = p->fds[nouveau];
    p->fds[nouveau] = objet_prendre(o);
    p->fermer_exec[nouveau] = (uint8_t)((drapeaux & O_CLOEXEC) != 0);
    objet_lacher(vieux);
    return nouveau;
}

static int32_t sys_pipe(uint32_t tableau, int drapeaux) {
    if (!memoire_ok(tableau, 8)) return -EFAULT;
    struct objet *l, *e;
    if (tube_creer(&l, &e) < 0) return -ENOMEM;
    l->drapeaux |= drapeaux & O_NONBLOCK;
    e->drapeaux |= drapeaux & O_NONBLOCK;
    int fl = installer(l, 0, drapeaux & O_CLOEXEC);
    int fe = fl < 0 ? -EMFILE : installer(e, 0, drapeaux & O_CLOEXEC);
    if (fe < 0) {
        if (fl >= 0) tache_processus()->fds[fl] = 0;
        objet_lacher(l); objet_lacher(e);
        return -EMFILE;
    }
    ((int32_t *)tableau)[0] = fl;
    ((int32_t *)tableau)[1] = fe;
    return 0;
}

/* Verrous : struct flock (16 octets, decalages 32 bits) ou flock64 (24 octets) */
static int32_t verrou_fcntl(struct objet *o, int commande, uint32_t arg) {
    int en_64 = commande >= 12, ofd = commande >= 36;
    int base = ofd ? 36 : en_64 ? 12 : 5;      /* GETLK, SETLK, SETLKW */
    int quoi = commande - base;
    if (!memoire_ok(arg, en_64 ? 24 : 16)) return -EFAULT;
    if (o->type != OBJ_FICHIER) return -EBADF;
    int16_t type = *(int16_t *)arg, depart = *(int16_t *)(arg + 2);
    int64_t debut = en_64 ? *(int64_t *)(arg + 4) : *(int32_t *)(arg + 4);
    int64_t longueur = en_64 ? *(int64_t *)(arg + 12) : *(int32_t *)(arg + 8);
    if (type < 0 || type > 2 || depart < 0 || depart > 2) return -EINVAL;
    if (ofd && *(int32_t *)(arg + 20) != 0) return -EINVAL;   /* l_pid doit etre 0 */
    if (quoi == 1 || quoi == 2) {              /* poser : lecture/ecriture compatibles avec l'ouverture ? */
        if (type == 0 && (o->drapeaux & 3) == 1) return -EBADF;
        if (type == 1 && (o->drapeaux & 3) == 0) return -EBADF;
    }
    if (depart == 1) debut += o->position;
    else if (depart == 2) { fs_actualiser(&o->fichier); debut += o->fichier.taille; }
    uint64_t d, fin;
    if (longueur > 0) { d = (uint64_t)debut; fin = (uint64_t)(debut + longueur - 1); }
    else if (longueur == 0) { d = (uint64_t)debut; fin = VERROU_FIN; }
    else { d = (uint64_t)(debut + longueur); fin = (uint64_t)debut - 1; if (debut + longueur < 0) return -EINVAL; }
    if (debut < 0) return -EINVAL;
    uint32_t proprio = ofd ? (uint32_t)o : tache_tgid();
    uint32_t inode = o->fichier.inode;
    if (quoi == 0) {                           /* GETLK : qui me generait ? */
        int t; uint64_t dt, ft; uint32_t qui;
        if (type == 2) return -EINVAL;
        if (!verrou_conflit(inode, proprio, type, d, fin, &t, &dt, &ft, &qui)) { *(int16_t *)arg = 2; return 0; }
        *(int16_t *)arg = (int16_t)t;
        *(int16_t *)(arg + 2) = 0;
        int64_t lg = ft == VERROU_FIN ? 0 : (int64_t)(ft - dt + 1);
        int32_t pid = qui >= 0xC0000000u ? -1 : (int32_t)qui;
        if (en_64) { *(int64_t *)(arg + 4) = (int64_t)dt; *(int64_t *)(arg + 12) = lg; *(int32_t *)(arg + 20) = pid; }
        else { *(int32_t *)(arg + 4) = (int32_t)dt; *(int32_t *)(arg + 8) = (int32_t)lg; *(int32_t *)(arg + 12) = pid; }
        return 0;
    }
    for (;;) {
        uint32_t gen_es = tache_es_generation();
        int e = verrou_poser(inode, proprio, type, d, fin);
        if (e != -EAGAIN || quoi == 1) return e;
        if (signal_interrompt()) return -EINTR;    /* SETLKW : attendre que l'autre lache */
        tache_attendre_es(gen_es, 0, 10);
    }
}

static int32_t sys_fcntl(int fd, int commande, uint32_t arg) {
    struct objet *o = descripteur(fd);
    if (!o) return -EBADF;
    struct processus_info *p = tache_processus();
    switch (commande) {
    case F_DUPFD:
    case F_DUPFD_CLOEXEC: {
        if ((int)arg < 0 || (int)arg >= fds_permis(p)) return -EINVAL;
        int n = installer(objet_prendre(o), (int)arg, commande == F_DUPFD_CLOEXEC);
        if (n < 0) objet_lacher(o);
        return n;
    }
    case F_GETFD: return p->fermer_exec[fd];
    case F_SETFD: p->fermer_exec[fd] = (uint8_t)(arg & 1); return 0;
    case F_GETFL: return o->drapeaux;
    case F_SETFL: o->drapeaux = (o->drapeaux & ~(O_APPEND | O_NONBLOCK)) | ((int)arg & (O_APPEND | O_NONBLOCK)); return 0;
    case 5: case 6: case 7:                    /* F_GETLK, F_SETLK, F_SETLKW */
    case 12: case 13: case 14:                 /* les memes en 64 bits (fcntl64) */
    case 36: case 37: case 38:                 /* F_OFD_* : verrous du fichier ouvert */
        return verrou_fcntl(o, commande, arg);
    default: return -EINVAL;
    }
}

static int32_t sys_unlink(int dossier_fd, uint32_t chemin_u, int drapeaux) {
    char chemin[256];
    int e = chemin_utilisateur(dossier_fd, chemin_u, chemin);
    if (e < 0) return e;
    return fs_supprimer(chemin, (drapeaux & AT_REMOVEDIR) != 0);
}

static int32_t sys_mkdir(int dossier_fd, uint32_t chemin_u, uint32_t permissions) {
    char chemin[256];
    int e = chemin_utilisateur(dossier_fd, chemin_u, chemin);
    if (e < 0) return e;
    struct fichier_info f;
    if ((e = fs_creer(chemin, 1, &f)) < 0) return e;
    fs_permissions(&f, (uint16_t)(permissions & 07777 & ~tache_processus()->masque_creation));
    return 0;
}

/* statfs : la place sur le disque ext2 (toujours le meme, il n'y en a qu'un) */
static int32_t remplir_statfs(uint32_t tampon, int en_64, uint32_t taille) {
    if (en_64 && taille != 84) return -EINVAL;
    if (!memoire_ok(tampon, en_64 ? 84 : 64)) return -EFAULT;
    uint8_t *s = (uint8_t *)tampon;
    mettre_zero(s, en_64 ? 84 : 64);
    uint32_t v[7] = { 0xEF53, fs_taille_bloc(), fs_blocs_total(), fs_blocs_libres(), fs_blocs_libres(),
                      fs_inodes_libres() + 1024, fs_inodes_libres() };   /* type, bsize, blocks, bfree, bavail, files, ffree */
    if (en_64) {
        ((uint32_t *)s)[0] = v[0]; ((uint32_t *)s)[1] = v[1];
        for (int i = 0; i < 5; i++) *(uint64_t *)(s + 8 + i * 8) = v[2 + i];
        *(uint32_t *)(s + 56) = 255;           /* f_namelen */
        *(uint32_t *)(s + 60) = v[1];          /* f_frsize */
    } else {
        for (int i = 0; i < 7; i++) ((uint32_t *)s)[i] = v[i];
        ((uint32_t *)s)[9] = 255;
        ((uint32_t *)s)[10] = v[1];
    }
    return 0;
}

static int32_t sys_statfs(uint32_t chemin_u, uint32_t tampon, int en_64, uint32_t taille) {
    char chemin[256];
    int e = chemin_utilisateur(AT_FDCWD, chemin_u, chemin);
    if (e < 0) return e;
    struct fichier_info f;
    if (fs_chercher(chemin, &f) < 0 && (!peripherique_de(chemin, 0) || virtuel_cache(chemin))) return -ENOENT;
    return remplir_statfs(tampon, en_64, taille);
}

/* chmod / fchmod / fchmodat : seulement le proprietaire (ou root), comme Linux.
 * Hors de son groupe, le bit setgid tombe. */
static int32_t changer_mode(struct fichier_info *f, uint32_t permissions) {
    const struct identite *i = identite_courante();
    if (f->ferme || f->passage) return -EACCES;          /* enclos : lecture seule */
    if (i->euid != 0 && i->euid != f->uid) return -EPERM;
    if (i->euid != 0 && !f->dossier && !identite_membre(i, f->gid)) permissions &= ~02000u;
    return fs_permissions(f, (uint16_t)permissions) < 0 ? -EIO : 0;
}

static int32_t sys_chmod(int dossier_fd, uint32_t chemin_u, uint32_t permissions) {
    char chemin[256];
    int e = chemin_utilisateur(dossier_fd, chemin_u, chemin);
    if (e < 0) return e;
    struct fichier_info f;
    e = fs_chercher(chemin, &f);
    if (e < 0) return e == -EACCES ? e : -ENOENT;
    return changer_mode(&f, permissions);
}

static int32_t sys_fchmod(int fd, uint32_t permissions) {
    struct objet *o = descripteur(fd);
    if (!o) return -EBADF;
    if (o->type != OBJ_FICHIER) return 0;
    return changer_mode(&o->fichier, permissions);
}

/* chown : changer le proprietaire est reserve a root ; le proprietaire peut changer
 * le groupe vers un de ses groupes. -1 = garder. Hors root, setuid et setgid tombent. */
static int32_t changer_proprietaire(struct fichier_info *f, uint32_t uid, uint32_t gid) {
    const struct identite *i = identite_courante();
    if (f->ferme || f->passage) return -EACCES;          /* enclos : lecture seule */
    if (i->euid != 0) {
        if (uid != 0xFFFFFFFFu && uid != f->uid) return -EPERM;
        if (gid != 0xFFFFFFFFu && gid != f->gid && (i->euid != f->uid || !identite_membre(i, gid))) return -EPERM;
    }
    if (fs_proprietaire(f, uid, gid) < 0) return -EIO;
    if (!f->dossier && (f->permissions & 06000) && (uid != 0xFFFFFFFFu || gid != 0xFFFFFFFFu))
        fs_permissions(f, f->permissions & ~06000u);   /* comme Linux : un chown efface setuid/setgid */
    return 0;
}

static int32_t sys_chown(int dossier_fd, uint32_t chemin_u, uint32_t uid, uint32_t gid, int suivre) {
    char chemin[256];
    int e = chemin_utilisateur(dossier_fd, chemin_u, chemin);
    if (e < 0) return e;
    struct fichier_info f;
    e = suivre ? fs_chercher(chemin, &f) : fs_chercher_lien(chemin, &f);
    if (e < 0) return e == -EACCES ? e : -ENOENT;
    return changer_proprietaire(&f, uid, gid);
}

static int32_t sys_fchown(int fd, uint32_t uid, uint32_t gid) {
    struct objet *o = descripteur(fd);
    if (!o) return -EBADF;
    if (o->type != OBJ_FICHIER) return 0;
    return changer_proprietaire(&o->fichier, uid, gid);
}

/* ---------- Identite : setuid, setresuid, setgroups... (comme Linux) ---------- */
#define GARDER 0xFFFFFFFFu
/* un utilisateur ordinaire ne peut prendre qu'un de ses trois uid (reel, effectif, sauve) */
static int un_des_trois(uint32_t v, uint32_t a, uint32_t b, uint32_t c) { return v == a || v == b || v == c; }

static int32_t sys_setresuid(uint32_t r, uint32_t e, uint32_t s) {
    struct identite *i = &tache_processus()->id;
    if (i->euid != 0 && ((r != GARDER && !un_des_trois(r, i->uid, i->euid, i->suid)) ||
                         (e != GARDER && !un_des_trois(e, i->uid, i->euid, i->suid)) ||
                         (s != GARDER && !un_des_trois(s, i->uid, i->euid, i->suid)))) return -EPERM;
    if (r != GARDER) i->uid = r;
    if (e != GARDER) i->euid = e;
    if (s != GARDER) i->suid = s;
    return 0;
}

static int32_t sys_setresgid(uint32_t r, uint32_t e, uint32_t s) {
    struct identite *i = &tache_processus()->id;
    if (i->euid != 0 && ((r != GARDER && !un_des_trois(r, i->gid, i->egid, i->sgid)) ||
                         (e != GARDER && !un_des_trois(e, i->gid, i->egid, i->sgid)) ||
                         (s != GARDER && !un_des_trois(s, i->gid, i->egid, i->sgid)))) return -EPERM;
    if (r != GARDER) i->gid = r;
    if (e != GARDER) i->egid = e;
    if (s != GARDER) i->sgid = s;
    return 0;
}

/* setuid : root change les trois ; les autres, seulement l'effectif vers le reel ou le sauve */
static int32_t sys_setuid(uint32_t u) {
    struct identite *i = &tache_processus()->id;
    if (i->euid == 0) { i->uid = i->euid = i->suid = u; return 0; }
    if (u != i->uid && u != i->suid) return -EPERM;
    i->euid = u;
    return 0;
}

static int32_t sys_setgid(uint32_t g) {
    struct identite *i = &tache_processus()->id;
    if (i->euid == 0) { i->gid = i->egid = i->sgid = g; return 0; }
    if (g != i->gid && g != i->sgid) return -EPERM;
    i->egid = g;
    return 0;
}

/* setreuid : si le reel change, ou l'effectif devient autre que l'ancien reel, le sauve suit l'effectif */
static int32_t sys_setreuid(uint32_t r, uint32_t e) {
    struct identite *i = &tache_processus()->id;
    uint32_t ancien_reel = i->uid;
    if (i->euid != 0 && ((r != GARDER && r != i->uid && r != i->euid) ||
                         (e != GARDER && !un_des_trois(e, i->uid, i->euid, i->suid)))) return -EPERM;
    if (r != GARDER) i->uid = r;
    if (e != GARDER) i->euid = e;
    if (r != GARDER || (e != GARDER && e != ancien_reel)) i->suid = i->euid;
    return 0;
}

static int32_t sys_setregid(uint32_t r, uint32_t e) {
    struct identite *i = &tache_processus()->id;
    uint32_t ancien_reel = i->gid;
    if (i->euid != 0 && ((r != GARDER && r != i->gid && r != i->egid) ||
                         (e != GARDER && !un_des_trois(e, i->gid, i->egid, i->sgid)))) return -EPERM;
    if (r != GARDER) i->gid = r;
    if (e != GARDER) i->egid = e;
    if (r != GARDER || (e != GARDER && e != ancien_reel)) i->sgid = i->egid;
    return 0;
}

/* getresuid / getresgid : en 32 bits, ou 16 bits pour les vieux appels */
static int32_t sys_getres(uint32_t a, uint32_t b, uint32_t c, int groupe, int en_16bits) {
    const struct identite *i = identite_courante();
    uint32_t v[3] = { groupe ? i->gid : i->uid, groupe ? i->egid : i->euid, groupe ? i->sgid : i->suid };
    uint32_t u[3] = { a, b, c }, taille = en_16bits ? 2 : 4;
    for (int k = 0; k < 3; k++) {
        if (!memoire_ok(u[k], taille)) return -EFAULT;
        if (en_16bits) *(uint16_t *)u[k] = (uint16_t)(v[k] > 0xFFFE ? 0xFFFE : v[k]);
        else *(uint32_t *)u[k] = v[k];
    }
    return 0;
}

static int32_t sys_getgroups(int n, uint32_t liste, int en_16bits) {
    const struct identite *i = identite_courante();
    if (n < 0) return -EINVAL;
    if (n == 0) return (int32_t)i->nb_groupes;
    if ((uint32_t)n < i->nb_groupes) return -EINVAL;
    uint32_t taille = en_16bits ? 2 : 4;
    if (i->nb_groupes && !memoire_ok(liste, i->nb_groupes * taille)) return -EFAULT;
    for (uint32_t k = 0; k < i->nb_groupes; k++) {
        if (en_16bits) ((uint16_t *)liste)[k] = (uint16_t)i->groupes[k];
        else ((uint32_t *)liste)[k] = i->groupes[k];
    }
    return (int32_t)i->nb_groupes;
}

static int32_t sys_setgroups(int n, uint32_t liste, int en_16bits) {
    struct identite *i = &tache_processus()->id;
    if (i->euid != 0) return -EPERM;
    if (n < 0 || n > GROUPES_MAX) return -EINVAL;
    uint32_t taille = en_16bits ? 2 : 4;
    if (n && !memoire_ok(liste, (uint32_t)n * taille)) return -EFAULT;
    for (int k = 0; k < n; k++) i->groupes[k] = en_16bits ? ((uint16_t *)liste)[k] : ((uint32_t *)liste)[k];
    i->nb_groupes = (uint32_t)n;
    return 0;
}

/* ---------- L'enclos (appel propre a LexCore, numero 1000) ----------
 * enclos(texte, longueur) : lignes "r /chemin" (lecture) ou "w /chemin" (lecture et
 * ecriture). Le processus et tous ses enfants ne voient plus que ces dossiers.
 * Une seule fois : un enclos ne s'enleve pas et ne s'elargit pas (EPERM). */
static int32_t sys_enclos(uint32_t texte, uint32_t longueur) {
    struct processus_info *p = tache_processus();
    if (p->enclos.nb) return -EPERM;
    if (!longueur || longueur > 4096) return -EINVAL;
    if (!memoire_ok(texte, longueur)) return -EFAULT;
    char *copie = kmalloc(longueur);
    struct enclos *e = kmalloc(sizeof *e);
    int32_t r = -ENOMEM;
    if (copie && e) {
        e->nb = 0;
        r = copie_sure(copie, (const void *)texte, longueur) < 0 ? -EFAULT : enclos_lire_liste(e, copie, longueur);
        if (r == 0) p->enclos = *e;
    }
    kfree(copie);
    kfree(e);
    return r;
}

/* les vieux appels 16 bits : 0xFFFF veut dire "garder" */
static uint32_t id16(uint32_t v) { v &= 0xFFFF; return v == 0xFFFF ? GARDER : v; }

/* readlink : LexCore n'a pas de liens symboliques sur le disque ; seul /proc en a.
 *   /proc/self -> "<pid>", /proc/<pid>/exe -> le chemin du programme (Wine s'en sert
 *   pour trouver ses bibliotheques). Un fichier ordinaire : EINVAL, comme Linux. */
static int proc_pid(const char *p, const char **reste) {
    if (p[0] == 's' && p[1] == 'e' && p[2] == 'l' && p[3] == 'f' && (p[4] == '/' || !p[4])) {
        *reste = p + 4;
        return (int)tache_tgid();
    }
    int n = 0, i = 0;
    for (; p[i] >= '0' && p[i] <= '9'; i++) n = n * 10 + (p[i] - '0');
    if (!i || (p[i] && p[i] != '/')) return -1;
    *reste = p + i;
    return n;
}

/* /proc filtre (meme idee que hidepid=2 dans Linux) : un processus dans un enclos ne
 * voit que lui-meme, et les processus du meme utilisateur enfermes dans un enclos
 * identique ou plus petit (Wine voit wineserver et ses enfants, pas les autres).
 * Les autres pids n'existent pas (ENOENT). Sans enclos (root, le shell), tout se voit. */
static int proc_visible(const struct processus_info *cible) {
    const struct processus_info *moi = tache_processus();
    if (!moi->enclos.nb || cible == moi) return 1;
    if (cible->id.uid != moi->id.uid || cible->id.euid != moi->id.euid) return 0;
    return enclos_contient(&moi->enclos, &cible->enclos);
}

static int32_t sys_readlink(int dossier_fd, uint32_t chemin_u, uint32_t tampon, uint32_t taille) {
    char chemin[256];
    int e = chemin_utilisateur(dossier_fd, chemin_u, chemin);
    if (e < 0) return e;
    if ((int32_t)taille <= 0) return -EINVAL;
    if (!memoire_ok(tampon, taille)) return -EFAULT;
    char cible[256];
    cible[0] = 0;
    const char *c = chemin;
    if (c[0] == '/' && c[1] == 'p' && c[2] == 'r' && c[3] == 'o' && c[4] == 'c' && (c[5] == '/' || !c[5])) {
        if (virtuel_cache(c)) return -ENOENT;                    /* /proc hors de l'enclos */
        if (!c[5] || !c[6]) return -EINVAL;                      /* /proc : un dossier */
        const char *reste;
        int pid = proc_pid(c + 6, &reste);
        struct processus_info *p = pid > 0 ? tache_processus_de((uint32_t)pid) : 0;
        if (!p || !proc_visible(p)) return -ENOENT;              /* les autres : invisibles */
        if (!reste[0] || (reste[0] == '/' && !reste[1])) {
            if (c[6] != 's') return -EINVAL;                    /* /proc/<pid> : un dossier */
            int n = 0, v = pid, chiffres[10];
            do { chiffres[n++] = v % 10; v /= 10; } while (v);
            for (int i = 0; i < n; i++) cible[i] = (char)('0' + chiffres[n - 1 - i]);
            cible[n] = 0;
        } else if (reste[0] == '/' && reste[1] == 'e' && reste[2] == 'x' && reste[3] == 'e' && !reste[4]) {
            copier_chaine(cible, p->exe);
        } else if (reste[0] == '/' && reste[1] == 'c' && reste[2] == 'w' && reste[3] == 'd' && !reste[4]) {
            copier_chaine(cible, p->cwd);
        } else {
            journal_manque("readlink dans /proc (autre que self, exe, cwd)");
            return -ENOENT;
        }
    } else {
        struct fichier_info f;
        if (fs_chercher_lien(chemin, &f) < 0) return -ENOENT;
        if (!f.lien) return -EINVAL;
        int n = fs_lien_lire(&f, cible, sizeof cible);
        if (n < 0) return n;
    }
    uint32_t n = 0;
    while (cible[n] && n < taille) { ((char *)tampon)[n] = cible[n]; n++; }
    return (int32_t)n;
}

static int32_t sys_rename(int fd_a, uint32_t ancien_u, int fd_n, uint32_t nouveau_u) {
    char ancien[256], nouveau[256];
    int e = chemin_utilisateur(fd_a, ancien_u, ancien);
    if (e == 0) e = chemin_utilisateur(fd_n, nouveau_u, nouveau);
    if (e < 0) return e;
    return fs_renommer(ancien, nouveau);
}

static int32_t sys_truncate(struct fichier_info *f, uint32_t taille) {
    if (f->dossier) return -EISDIR;
    if (fs_droit(f, DROIT_ECRIRE) < 0) return -EACCES;
    return fs_tronquer(f, taille);
}

static int32_t sys_chdir(const char *chemin) {
    struct fichier_info f;
    int e = fs_chercher(chemin, &f);
    if (e < 0) return e == -EACCES ? e : -ENOENT;
    if (!f.dossier) return -ENOTDIR;
    if (fs_droit(&f, DROIT_EXEC) < 0) return -EACCES;
    copier_chaine(tache_processus()->cwd, chemin);
    return 0;
}

static int32_t sys_getcwd(uint32_t tampon, uint32_t taille) {
    const char *cwd = tache_processus()->cwd;
    uint32_t n = 0;
    while (cwd[n]) n++;
    if (taille < n + 1) return -ERANGE;
    if (!memoire_ok(tampon, n + 1)) return -EFAULT;
    copier_chaine((char *)tampon, cwd);
    return (int32_t)(n + 1);
}

/* getdents64 : struct linux_dirent64 { u64 ino; s64 off; u16 reclen; u8 type; char nom[] } */
static int32_t sys_getdents64(int fd, uint32_t tampon, uint32_t taille) {
    struct objet *d = descripteur(fd);
    if (!d) return -EBADF;
    if (d->type != OBJ_FICHIER || !d->fichier.dossier) return -ENOTDIR;
    if (!memoire_ok(tampon, taille)) return -EFAULT;
    uint32_t rempli = 0;
    char nom[256];
    char *reel = 0;                            /* dossier "passage" de l'enclos : son vrai chemin */
    if (d->fichier.passage) {
        reel = kmalloc(512);
        if (!reel) return -ENOMEM;
        if (fs_chemin_reel(d->chemin, reel, 512) < 0) { kfree(reel); return -ENOENT; }
    }
    for (;;) {
        uint32_t pos = d->position, inode;
        uint8_t type;
        int r = fs_entree_suivante(&d->fichier, &pos, nom, &inode, &type);
        if (r <= 0) break;
        if (reel && !fs_enclos_montre(reel, nom)) { d->position = pos; continue; }   /* hors de l'enclos */
        uint32_t lg = 0; while (nom[lg]) lg++;
        uint32_t taille_entree = (19 + lg + 1 + 7) & ~7u;
        if (rempli + taille_entree > taille) { if (!rempli) return -EINVAL; break; }
        uint8_t *e = (uint8_t *)(tampon + rempli);
        *(uint64_t *)e = inode;
        *(int64_t *)(e + 8) = pos;
        *(uint16_t *)(e + 16) = (uint16_t)taille_entree;
        e[18] = type == 2 ? 4 : type == 1 ? 8 : type == 7 ? 10 : type == 6 ? 12 : 0;   /* DT_DIR, DT_REG, DT_LNK, DT_SOCK */
        for (uint32_t k = 0; k <= lg; k++) e[19 + k] = (uint8_t)nom[k];
        for (uint32_t k = 19 + lg + 1; k < taille_entree; k++) e[k] = 0;
        rempli += taille_entree;
        d->position = pos;
    }
    kfree(reel);
    return (int32_t)rempli;
}

static int64_t deplacer(int fd, int64_t decalage, int depart) {
    struct objet *o = descripteur(fd);
    if (!o) return -EBADF;
    if (o->type == OBJ_PERIPH && o->peripherique == PERIPH_FB) {       /* l'ecran : pas x hauteur octets */
        uint32_t total = console_fb()->pas * console_fb()->hauteur;
        int64_t p = (depart == 1 ? (int64_t)o->position : depart == 2 ? (int64_t)total : 0) + decalage;
        if (depart < 0 || depart > 2 || p < 0) return -EINVAL;
        o->position = (uint32_t)p;
        return p;
    }
    if (o->type == OBJ_PERIPH && PERIPH_EST_PROC(o->peripherique)) {   /* /proc : on peut relire du debut */
        if (depart != 0 && depart != 1) return -EINVAL;
        int64_t p = (depart == 1 ? (int64_t)o->position : 0) + decalage;
        if (p < 0) return -EINVAL;
        o->position = (uint32_t)p;
        return p;
    }
    if (o->type == OBJ_PERIPH) return 0;       /* comme Linux : toujours a 0 */
    if (o->type != OBJ_FICHIER) return -ESPIPE;
    if (depart == 2) fs_actualiser(&o->fichier);
    int64_t base = depart == 0 ? 0 : depart == 1 ? (int64_t)o->position
                 : depart == 2 ? (int64_t)o->fichier.taille : -1;
    if (base < 0 || base + decalage < 0 || base + decalage > 0xFFFFFFFFll) return -EINVAL;
    o->position = (uint32_t)(base + decalage);
    return o->position;
}

/* struct stat64 de Linux i386 (96 octets) */
static void remplir_stat(uint32_t tampon, int type, const struct fichier_info *f, uint32_t numero_periph) {
    uint8_t *s = (uint8_t *)tampon;
    mettre_zero(s, 96);
    int fichier = type == OBJ_FICHIER;
    uint32_t mode = type == OBJ_CONSOLE || type == OBJ_PTY ? 0020620 : type == OBJ_TUBE ? 0010600
                  : type == OBJ_PERIPH ? (numero_periph ? 0020666 : 0100444)   /* /proc : fichier ordinaire en lecture */
                  : type == OBJ_PRISE ? 0140777
                  : (f->dossier ? 0040000 : f->lien ? 0120000 : f->prise ? 0140000 : 0100000) | f->permissions;
    uint32_t ino = fichier ? f->inode : 1;
    *(uint32_t *)(s + 12) = ino;                             /* __st_ino */
    *(uint32_t *)(s + 16) = mode;                            /* st_mode */
    *(uint32_t *)(s + 20) = fichier ? f->liens : 1;          /* st_nlink */
    *(uint32_t *)(s + 24) = fichier ? f->uid : identite_courante()->euid;   /* st_uid : tube, console... a soi */
    *(uint32_t *)(s + 28) = fichier ? f->gid : identite_courante()->egid;   /* st_gid */
    *(uint64_t *)(s + 32) = type == OBJ_CONSOLE ? 0x8801 : numero_periph;   /* st_rdev */
    *(int64_t  *)(s + 44) = fichier ? f->taille : 0;         /* st_size */
    *(uint32_t *)(s + 52) = 1024;                            /* st_blksize */
    *(uint64_t *)(s + 56) = fichier ? (f->taille + 511) / 512 : 0;   /* st_blocks */
    uint32_t date = fichier ? f->modification : temps_unix();
    *(uint32_t *)(s + 64) = date;                            /* st_atime */
    *(uint32_t *)(s + 72) = date;                            /* st_mtime */
    *(uint32_t *)(s + 80) = date;                            /* st_ctime */
    *(uint64_t *)(s + 88) = ino;                             /* st_ino */
}

static int32_t sys_fstat64(int fd, uint32_t tampon) {
    struct objet *o = descripteur(fd);
    if (!o) return -EBADF;
    if (!memoire_ok(tampon, 96)) return -EFAULT;
    if (o->type == OBJ_FICHIER) fs_actualiser(&o->fichier);
    remplir_stat(tampon, o->type, &o->fichier, o->type == OBJ_PERIPH ? numero_de_genre(o->peripherique)
                                              : o->type == OBJ_PTY ? pty_numero_periph(o) : 0);
    return 0;
}

static int32_t sys_symlink(uint32_t cible_u, int dossier_fd, uint32_t chemin_u) {
    char chemin[256], cible[256];
    int e = chemin_utilisateur(dossier_fd, chemin_u, chemin);
    if (e < 0) return e;
    e = chaine_utilisateur(cible_u, cible, sizeof cible);
    if (e < 0) return e == -EINVAL ? -ENAMETOOLONG : e;
    return fs_lien_creer(cible, chemin);
}

/* link, linkat : un deuxieme nom (lien dur). Les fichiers du noyau (/dev, /proc) n'en ont pas. */
static int32_t sys_link(int dossier_a, uint32_t ancien_u, int dossier_n, uint32_t nouveau_u, int drapeaux) {
    char ancien[256], nouveau[256];
    if (drapeaux & ~0x400) return -EINVAL;             /* seul AT_SYMLINK_FOLLOW */
    int e = chemin_utilisateur(dossier_a, ancien_u, ancien);
    if (e < 0) return e;
    e = chemin_utilisateur(dossier_n, nouveau_u, nouveau);
    if (e < 0) return e;
    if (peripherique_de(ancien, 0)) return virtuel_cache(ancien) ? -ENOENT : -EPERM;
    if (peripherique_de(nouveau, 0)) return virtuel_cache(nouveau) ? -ENOENT : -EEXIST;
    return fs_lier(ancien, nouveau, drapeaux & 0x400);
}

static int32_t sys_stat64(int dossier_fd, uint32_t chemin_u, uint32_t tampon, int drapeaux) {
    char chemin[256];
    if ((drapeaux & AT_EMPTY_PATH) && memoire_ok(chemin_u, 1) && !*(const char *)chemin_u)
        return sys_fstat64(dossier_fd, tampon);
    int e = chemin_utilisateur(dossier_fd, chemin_u, chemin);
    if (e < 0) return e;
    if (!memoire_ok(tampon, 96)) return -EFAULT;
    struct fichier_info f;
    uint32_t numero;
    if (peripherique_de(chemin, &numero)) {
        if (virtuel_cache(chemin)) return -ENOENT;
        remplir_stat(tampon, OBJ_PERIPH, &f, numero);
        return 0;
    }
    if ((drapeaux & AT_SYMLINK_NOFOLLOW) ? fs_chercher_lien(chemin, &f) < 0 : fs_chercher(chemin, &f) < 0) return -ENOENT;
    remplir_stat(tampon, OBJ_FICHIER, &f, 0);
    return 0;
}

/* utimensat : changer les dates d'un fichier (touch). times = 2 timespec, ou NULL = maintenant */
#define UTIME_NOW  ((1u << 30) - 1)
#define UTIME_OMIT ((1u << 30) - 2)
static int32_t sys_utimensat(int dossier_fd, uint32_t chemin_u, uint32_t temps, int en_64bits) {
    struct fichier_info f;
    if (!chemin_u) {                           /* futimens(fd) */
        struct objet *o = descripteur(dossier_fd);
        if (!o) return -EBADF;
        if (o->type != OBJ_FICHIER) return 0;
        f = o->fichier;
    } else {
        char chemin[256];
        int e = chemin_utilisateur(dossier_fd, chemin_u, chemin);
        if (e < 0) return e;
        if (peripherique_de(chemin, 0)) return virtuel_cache(chemin) ? -ENOENT : 0;
        if (fs_chercher(chemin, &f) < 0) return -ENOENT;
    }
    uint32_t pas = en_64bits ? 16 : 8;
    if (temps && !memoire_ok(temps, 2 * pas)) return -EFAULT;
    /* dates precises : proprietaire ou root ; "maintenant" : il suffit de pouvoir ecrire */
    const struct identite *qui = identite_courante();
    if (f.ferme || f.passage) return -EACCES;             /* enclos : lecture seule */
    if (qui->euid != 0 && qui->euid != f.uid) {
        if (temps) return -EPERM;
        if (fs_droit(&f, DROIT_ECRIRE) < 0) return -EACCES;
    }
    uint32_t maintenant = temps_unix(), dates[2];
    if (fs_actualiser(&f) < 0) return -EIO;
    uint32_t anciennes[2] = { f.modification, f.modification };   /* l'acces n'est pas garde a part */
    for (int i = 0; i < 2; i++) {
        if (!temps) { dates[i] = maintenant; continue; }
        uint32_t sec = *(uint32_t *)(temps + i * pas);
        uint32_t nsec = *(uint32_t *)(temps + i * pas + (en_64bits ? 8 : 4));
        dates[i] = nsec == UTIME_NOW ? maintenant : nsec == UTIME_OMIT ? anciennes[i] : sec;
    }
    return fs_dater(&f, dates[0], dates[1]) < 0 ? -EIO : 0;
}

static int32_t sys_access(int dossier_fd, uint32_t chemin_u, uint32_t mode) {
    char chemin[256];
    struct fichier_info f;
    int e = chemin_utilisateur(dossier_fd, chemin_u, chemin);
    if (e < 0) return e;
    if (peripherique_de(chemin, 0)) return virtuel_cache(chemin) ? -ENOENT : 0;
    /* access verifie avec l'identite REELLE (un programme setuid demande "et lui, pourrait-il ?") */
    struct identite *id = &tache_processus()->id, garde = *id;
    id->euid = id->uid; id->egid = id->gid;
    int r = fs_chercher(chemin, &f);
    r = r == -EACCES ? -EACCES : r < 0 ? -ENOENT : mode & 7 ? (fs_droit(&f, (int)(mode & 7)) < 0 ? -EACCES : 0) : 0;
    *id = garde;
    return r;
}

/* ---------- ioctl, poll, groupes de processus, kill ---------- */

static int32_t sys_ioctl(int fd, uint32_t commande, uint32_t arg) {
    struct objet *o = descripteur(fd);
    if (!o) return -EBADF;
    if (commande == 0x5421) {                  /* FIONBIO */
        if (!memoire_ok(arg, 4)) return -EFAULT;
        if (*(int32_t *)arg) o->drapeaux |= O_NONBLOCK; else o->drapeaux &= ~O_NONBLOCK;
        return 0;
    }
    if (o->type == OBJ_CONSOLE) return terminal_ioctl(commande, arg);
    if (o->type == OBJ_PTY) return pty_ioctl(o, commande, arg);
    if (o->type == OBJ_PERIPH && o->peripherique == PERIPH_FB) return fb_ioctl(commande, arg);
    if (o->type == OBJ_PERIPH && (o->peripherique == PERIPH_EVDEV || o->peripherique == PERIPH_ABSOLUE))
        return souris_ioctl(PERIPH_GENRE_SOURIS(o->peripherique), commande, arg);
    if (o->type == OBJ_PERIPH && o->peripherique == PERIPH_TOUCHES) return touches_ioctl(commande, arg);
    if (commande == 0x541B && o->type == OBJ_PRISE) {  /* FIONREAD */
        if (!memoire_ok(arg, 4)) return -EFAULT;
        *(uint32_t *)arg = prise_octets_en_attente(o->prise);
        return 0;
    }
    if (commande == 0x541B && o->type == OBJ_TUBE) {   /* FIONREAD */
        if (!memoire_ok(arg, 4)) return -EFAULT;
        *(uint32_t *)arg = o->tube->taille;
        return 0;
    }
    /* ENOTTY est la bonne reponse, sans rien noter : TCGETS et TIOCGWINSZ hors terminal (isatty),
     * VFAT_IOCTL_READDIR_BOTH et FS_IOC_GETFLAGS (Wine essaie, et se debrouille sans) */
    if (commande != 0x5401 && commande != 0x5413 && commande != 0x82187201u && commande != 0x80046601u)
        journal_manque_nombre("ioctl", commande);
    return -ENOTTY;
}

#define POLLIN   0x001
#define POLLOUT  0x004
#define POLLERR  0x008
#define POLLHUP  0x010
#define POLLNVAL 0x020

static uint16_t etat_poll(int fd, uint16_t demande) {
    struct objet *o = descripteur(fd);
    if (!o) return POLLNVAL;
    return objet_etat(o) & (demande | POLLERR | POLLHUP | POLLNVAL);
}

/* ppoll, pselect6, epoll_pwait : un masque de signaux le temps de l'attente.
 * Meme mecanisme que sigsuspend : si un signal interrompt, le masque d'origine
 * revient apres son gestionnaire. */
static int masque_temporaire(uint32_t masque_u, uint32_t taille) {
    if (!masque_u) return 0;
    if (taille != 8) return -EINVAL;
    if (!memoire_ok(masque_u, 8)) return -EFAULT;
    struct masque_thread *m = tache_masque();
    m->masque_sauve = m->bloques;
    m->suspendu = 1;
    m->bloques = *(uint64_t *)masque_u & ~((1ull << 8) | (1ull << 18));   /* SIGKILL, SIGSTOP */
    return 1;
}

static int32_t masque_rendre(int applique, int32_t res) {
    if (applique > 0 && res != -EINTR) {
        struct masque_thread *m = tache_masque();
        m->bloques = m->masque_sauve;
        m->suspendu = 0;
    }
    return res;
}

/* Attendre encore ? 1 = continuer, 0 = delai fini, -EINTR = signal */
static int32_t attendre_encore(int delai_ms, uint32_t fin, uint32_t gen_es) {
    if (delai_ms == 0) return 0;
    if (delai_ms > 0 && (int32_t)(horloge_ticks() - fin) >= 0) return 0;
    if (signal_interrompt()) return -EINTR;
    uint32_t reste = delai_ms > 0 ? (fin - horloge_ticks()) * 10 : 10;
    tache_attendre_es(gen_es, 0, reste < 10 ? reste : 10);
    return 1;
}

static uint32_t fin_delai(int delai_ms) {
    return horloge_ticks() + (uint32_t)(delai_ms > 0 ? (delai_ms + 9) / 10 : 0);
}

/* poll : struct pollfd { int fd; short events; short revents; } ; delai en ms (-1 = infini) */
static int32_t sys_poll(uint32_t fds, uint32_t nombre, int delai) {
    if (nombre > FD_MAX * 4 || !memoire_ok(fds, nombre * 8)) return -EFAULT;
    uint32_t fin = fin_delai(delai);
    for (;;) {
        uint32_t gen_es = tache_es_generation();
        int prets = 0;
        for (uint32_t i = 0; i < nombre; i++) {   /* copie sure : on repasse ici apres chaque sommeil */
            int32_t e[2];
            if (copie_sure(e, (const void *)(fds + i * 8), 8) < 0) return -EFAULT;
            uint16_t *ev = (uint16_t *)(e + 1);
            ev[1] = e[0] < 0 ? 0 : etat_poll(e[0], ev[0]);
            if (copie_sure((void *)(fds + i * 8 + 6), &ev[1], 2) < 0) return -EFAULT;
            if (ev[1]) prets++;
        }
        if (prets) return prets;
        int32_t encore = attendre_encore(delai, fin, gen_es);
        if (encore <= 0) return encore;
    }
}

/* select : trois ensembles de bits (lire, ecrire, exceptions) de n descripteurs */
static int32_t sys_select(int n, uint32_t lire, uint32_t ecrire, uint32_t excep, int delai) {
    if (n < 0) return -EINVAL;
    if (n > FD_MAX) n = FD_MAX;
    uint32_t octets = (uint32_t)(n + 31) / 32 * 4;
    if ((lire && !memoire_ok(lire, octets)) || (ecrire && !memoire_ok(ecrire, octets)) ||
        (excep && !memoire_ok(excep, octets))) return -EFAULT;
    uint32_t voulu_l[FD_MAX / 32] = { 0 }, voulu_e[FD_MAX / 32] = { 0 };
    for (uint32_t i = 0; i < octets / 4; i++) {
        if (lire) voulu_l[i] = ((uint32_t *)lire)[i];
        if (ecrire) voulu_e[i] = ((uint32_t *)ecrire)[i];
    }
    for (int fd = 0; fd < n; fd++)
        if (((voulu_l[fd / 32] | voulu_e[fd / 32]) >> (fd % 32) & 1) && !descripteur(fd)) return -EBADF;
    uint32_t fin = fin_delai(delai);
    for (;;) {
        uint32_t gen_es = tache_es_generation();
        uint32_t pret_l[FD_MAX / 32] = { 0 }, pret_e[FD_MAX / 32] = { 0 };
        int total = 0;
        for (int fd = 0; fd < n; fd++) {
            uint32_t bit = 1u << (fd % 32);
            if (!((voulu_l[fd / 32] | voulu_e[fd / 32]) & bit)) continue;
            uint16_t etat = objet_etat(descripteur(fd));
            if ((voulu_l[fd / 32] & bit) && (etat & (POLLIN | POLLHUP | POLLERR))) { pret_l[fd / 32] |= bit; total++; }
            if ((voulu_e[fd / 32] & bit) && (etat & (POLLOUT | POLLERR))) { pret_e[fd / 32] |= bit; total++; }
        }
        int32_t encore = total ? 0 : attendre_encore(delai, fin, gen_es);
        if (encore < 0) return encore;
        if (total || encore == 0) {
            uint32_t rien[FD_MAX / 32] = { 0 };   /* copie sure : on a pu dormir */
            if ((lire && copie_sure((void *)lire, pret_l, octets) < 0) ||
                (ecrire && copie_sure((void *)ecrire, pret_e, octets) < 0) ||
                (excep && copie_sure((void *)excep, rien, octets) < 0)) return -EFAULT;
            return total;
        }
    }
}

/* ---------- epoll et eventfd ---------- */

#define EPOLL_CLOEXEC  02000000
#define EFD_SEMAPHORE  1
#define EFD_NONBLOCK   04000
#define EFD_CLOEXEC    02000000

static int32_t sys_epoll_create(int drapeaux) {
    if (drapeaux & ~EPOLL_CLOEXEC) return -EINVAL;
    struct objet *o = objet_nouveau(OBJ_VEILLE, 2);
    if (!o) return -ENOMEM;
    o->veille = veille_creer();
    if (!o->veille) { kfree(o); return -ENOMEM; }
    int fd = installer(o, 0, drapeaux & EPOLL_CLOEXEC);
    if (fd < 0) objet_lacher(o);
    return fd;
}

/* struct epoll_event i386 (12 octets, sans trou) : uint32 events ; uint64 data */
static int32_t sys_epoll_ctl(int epfd, int op, int fd, uint32_t evenement) {
    struct objet *e = descripteur(epfd), *o = descripteur(fd);
    if (!e || !o) return -EBADF;
    if (e->type != OBJ_VEILLE) return -EINVAL;
    if (o->type == OBJ_FICHIER || (o->type == OBJ_PERIPH && o->peripherique != PERIPH_SOURIS
                                   && o->peripherique != PERIPH_EVDEV && o->peripherique != PERIPH_ABSOLUE && o->peripherique != PERIPH_TOUCHES))
        return -EPERM;                         /* comme Linux : fichiers, /dev/null, /dev/fb0 n'attendent jamais */
    uint32_t quoi = 0;
    uint64_t donnee = 0;
    if (op != 2) {
        if (!memoire_ok(evenement, 12)) return -EFAULT;
        quoi = *(uint32_t *)evenement;
        donnee = *(uint64_t *)(evenement + 4);
    }
    switch (op) {
    case 1:  return veille_ajouter(e->veille, fd, o, quoi, donnee);
    case 2:  return veille_retirer(e->veille, fd, o);
    case 3:  return veille_modifier(e->veille, fd, o, quoi, donnee);
    default: return -EINVAL;
    }
}

static int32_t sys_epoll_wait(int epfd, uint32_t evenements, int max, int delai) {
    struct objet *e = descripteur(epfd);
    if (!e) return -EBADF;
    if (e->type != OBJ_VEILLE || max <= 0 || max > 1024) return -EINVAL;
    if (!memoire_ok(evenements, (uint32_t)max * 12)) return -EFAULT;
    struct evenement prets[64];
    if (max > 64) max = 64;
    uint32_t fin = fin_delai(delai);
    for (;;) {
        uint32_t gen_es = tache_es_generation();
        int n = veille_recolter(e->veille, prets, max);
        if (n) {
            for (int i = 0; i < n; i++) {       /* copie sure : on a pu dormir */
                uint32_t ev[3] = { prets[i].quoi, (uint32_t)prets[i].donnee, (uint32_t)(prets[i].donnee >> 32) };
                if (copie_sure((void *)(evenements + (uint32_t)i * 12), ev, 12) < 0) return -EFAULT;
            }
            return n;
        }
        int32_t encore = attendre_encore(delai, fin, gen_es);
        if (encore <= 0) return encore;
    }
}

static int32_t sys_eventfd(uint32_t depart, int drapeaux) {
    if (drapeaux & ~(EFD_SEMAPHORE | EFD_NONBLOCK | EFD_CLOEXEC)) return -EINVAL;
    struct objet *o = objet_nouveau(OBJ_COMPTEUR, 2 | (drapeaux & EFD_NONBLOCK));
    if (!o) return -ENOMEM;
    o->compteur = compteur_creer(depart, drapeaux & EFD_SEMAPHORE);
    if (!o->compteur) { kfree(o); return -ENOMEM; }
    int fd = installer(o, 0, drapeaux & EFD_CLOEXEC);
    if (fd < 0) objet_lacher(o);
    return fd;
}

/* delai en ms depuis une struct timespec du programme (32 ou 64 bits) ; NULL = -1 (infini) */
static int delai_timespec(uint32_t t, int en_64bits) {
    if (!t) return -1;
    if (!memoire_ok(t, en_64bits ? 16 : 8)) return -1;
    int64_t sec = en_64bits ? ((int64_t *)t)[0] : ((int32_t *)t)[0];
    uint32_t ns = (uint32_t)(en_64bits ? ((int64_t *)t)[1] : ((int32_t *)t)[1]);   /* 0..999999999 */
    if (sec < 0) return 0;
    if (sec > 2000000) return 0x7FFFFFFF;      /* plus de 23 jours : autant dire jamais */
    return (int)sec * 1000 + (int)((ns + 999999u) / 1000000u);   /* divisions 32 bits seulement */
}

static int32_t sys_setpgid(int pid, int pgid) {
    if (pgid < 0) return -EINVAL;
    uint32_t cible = pid ? (uint32_t)pid : tache_id();
    if (cible != tache_id() && !tache_est_enfant(cible)) return -ESRCH;
    struct processus_info *p = tache_processus_de(cible);
    if (!p) return -ESRCH;
    p->pgid = pgid ? (uint32_t)pgid : cible;
    return 0;
}

/* reboot : root seulement, avec les deux nombres magiques de Linux */
static int32_t sys_reboot(uint32_t magie1, uint32_t magie2, uint32_t commande) {
    if (identite_courante()->euid != 0) return -EPERM;
    if (magie1 != 0xFEE1DEADu || (magie2 != 672274793u && magie2 != 85072278u && magie2 != 369367448u && magie2 != 537993216u))
        return -EINVAL;
    switch (commande) {
    case 0x4321FEDCu: arret_machine(ARRET_ETEINDRE);
    case 0x01234567u: arret_machine(ARRET_REDEMARRER);
    case 0xCDEF0123u: arret_machine(ARRET_FIGER);
    case 0x89ABCDEFu: case 0: return 0;        /* Ctrl+Alt+Suppr : LexCore ne s'en sert pas */
    default: return -EINVAL;
    }
}

static int32_t sys_kill(int pid, int sig) {
    if (pid > 0) {
        struct processus_info *p = tache_processus_de((uint32_t)pid);
        if (p && !signal_permis(p)) return -EPERM;   /* un autre utilisateur : non */
        return signal_envoyer(pid, sig);
    }
    if (pid == 0) return signal_envoyer_groupe_verifie(tache_processus()->pgid, sig);
    if (pid == -1) return signal_envoyer_groupe_verifie(0, sig);
    return signal_envoyer_groupe_verifie((uint32_t)-pid, sig);
}

/* tkill / tgkill : le meme droit que kill */
static int32_t signal_thread(uint32_t tid, int sig) {
    struct processus_info *p = tache_processus_de(tid);
    if (p && !signal_permis(p)) return -EPERM;
    return signal_envoyer_thread(tid, sig);
}

/* ---------- Memoire du programme ---------- */

/* ---------- Limites par processus (setrlimit, getrlimit, prlimit64) ---------- */

/* Changer une limite : la douce ne depasse jamais la dure. Monter la dure demande
 * CAP_SYS_RESOURCE sous Linux : tout tourne en root ici, sauf pour NOFILE, plafonne
 * par la taille de la table (comme nr_open). */
static int32_t limite_changer(struct processus_info *p, uint32_t ressource, struct limite n) {
    if (n.douce > n.dure) return -EINVAL;
    if (n.dure > p->limites[ressource].dure && identite_courante()->euid != 0) return -EPERM;   /* monter la dure : root */
    if (ressource == RLIMIT_NOFILE && n.dure != LIMITE_INFINIE && n.dure > FD_MAX) return -EPERM;
    if (ressource == RLIMIT_NOFILE && n.dure == LIMITE_INFINIE) return -EPERM;
    p->limites[ressource] = n;
    return 0;
}

/* prlimit64(pid, ressource, nouvelle, ancienne) : 0 = soi-meme */
static int32_t sys_prlimit64(uint32_t pid, uint32_t ressource, uint32_t nouvelle, uint32_t ancienne) {
    if (ressource >= LIMITES) return -EINVAL;
    struct processus_info *p = pid ? tache_processus_de(pid) : tache_processus();
    if (!p) return -ESRCH;
    if (p != tache_processus() && identite_courante()->euid != 0) {   /* un autre : memes trois uid, comme Linux */
        const struct identite *i = identite_courante();
        if (p->id.uid != i->uid || p->id.euid != i->uid || p->id.suid != i->uid ||
            p->id.gid != i->gid || p->id.egid != i->gid || p->id.sgid != i->gid) return -EPERM;
    }
    struct limite n;
    if (nouvelle) {
        if (!memoire_ok(nouvelle, 16)) return -EFAULT;
        n = *(struct limite *)nouvelle;
    }
    if (ancienne) {
        if (!memoire_ok(ancienne, 16)) return -EFAULT;
        *(struct limite *)ancienne = p->limites[ressource];
    }
    return nouvelle ? limite_changer(p, ressource, n) : 0;
}

/* Les vieux appels 32 bits : RLIM_INFINITY vaut 0xFFFFFFFF (ou 2^31-1 pour getrlimit) */
static uint32_t limite_32(uint64_t v, uint32_t infini) { return v >= infini ? infini : (uint32_t)v; }
static uint64_t limite_64(uint32_t v) { return v == 0xFFFFFFFFu ? LIMITE_INFINIE : v; }

static int32_t sys_getrlimit32(uint32_t ressource, uint32_t u, uint32_t infini) {
    if (ressource >= LIMITES) return -EINVAL;
    if (!memoire_ok(u, 8)) return -EFAULT;
    const struct limite *l = &tache_processus()->limites[ressource];
    ((uint32_t *)u)[0] = limite_32(l->douce, infini);
    ((uint32_t *)u)[1] = limite_32(l->dure, infini);
    return 0;
}

static int32_t sys_setrlimit32(uint32_t ressource, uint32_t u) {
    if (ressource >= LIMITES) return -EINVAL;
    if (!memoire_ok(u, 8)) return -EFAULT;
    struct limite n = { limite_64(((uint32_t *)u)[0]), limite_64(((uint32_t *)u)[1]) };
    return limite_changer(tache_processus(), ressource, n);
}

static int32_t sys_brk(uint32_t demande) {
    struct processus_info *p = tache_processus();
    if (demande < p->brk_debut || demande >= p->mmap_bas - TAILLE_PAGE) return (int32_t)p->brk_actuel;
    uint32_t ancien = (p->brk_actuel + TAILLE_PAGE - 1) & ~(TAILLE_PAGE - 1);
    uint32_t nouveau = (demande + TAILLE_PAGE - 1) & ~(TAILLE_PAGE - 1);
    if (nouveau > ancien) {
        /* RLIMIT_DATA : la taille du tas ; RLIMIT_AS : tout l'espace d'adresses. brk refuse
         * en rendant l'ancienne fin (malloc se rabat alors sur mmap, ou echoue) */
        if ((uint64_t)(demande - p->brk_debut) > p->limites[RLIMIT_DATA].douce) return (int32_t)p->brk_actuel;
        if (p->limites[RLIMIT_AS].douce != LIMITE_INFINIE &&
            (uint64_t)(pages_comptees(tache_repertoire()) + (nouveau - ancien) / TAILLE_PAGE) * TAILLE_PAGE >
            p->limites[RLIMIT_AS].douce) return (int32_t)p->brk_actuel;
        if (processus_preparer_pages(tache_repertoire(), ancien, nouveau) < 0) return (int32_t)p->brk_actuel;
    } else {
        for (uint32_t a = nouveau; a < ancien; a += TAILLE_PAGE) pages_retirer_dans(tache_repertoire(), a);
    }
    p->brk_actuel = demande;
    return (int32_t)demande;
}

/* mmap2 : memoire anonyme, ou morceau de fichier.
 *   MAP_PRIVATE : une copie a soi (c'est ainsi que ld-linux.so.2 place libc.so.6).
 *   MAP_SHARED  : les memes pages pour tous (partage.c) ; fork les partage aussi. */
#define MMAP_HAUT 0xB0000000u

/* Rien d'associe ni de promis sur [debut, debut+taille) ? */
static int zone_libre(uint32_t debut, uint32_t taille) {
    for (uint32_t a = debut; a < debut + taille; a += TAILLE_PAGE)
        if (pages_occupee_dans(tache_repertoire(), a)) return 0;
    return 1;
}

/* Une place libre sous mmap_bas, en descendant ; saute ce que le programme a
 * place lui-meme avec MAP_FIXED (le preloader de Wine reserve de grandes zones). */
static uint32_t trouver_trou(struct processus_info *p, uint32_t taille) {
    uint32_t haut = p->mmap_bas;
    for (;;) {
        if (haut < taille || haut - taille <= p->brk_actuel + TAILLE_PAGE) return 0;
        uint32_t debut = haut - taille, a = haut;
        while (a > debut && !pages_occupee_dans(tache_repertoire(), a - TAILLE_PAGE)) a -= TAILLE_PAGE;
        if (a == debut) { p->mmap_bas = debut; return debut; }
        haut = a - TAILLE_PAGE;                /* sous la page occupee */
        while (haut > p->brk_actuel && pages_occupee_dans(tache_repertoire(), haut - TAILLE_PAGE)) haut -= TAILLE_PAGE;
    }
}

static int32_t fb_mmap(uint32_t adresse, uint32_t taille, int protection, int drapeaux, uint32_t page_fichier);

static int32_t sys_mmap2(uint32_t adresse, uint32_t taille, int protection, int drapeaux, int fd, uint32_t page_fichier) {
    struct processus_info *p = tache_processus();
    if (taille == 0 || taille > 0xFFFFF000u) return -EINVAL;
    struct objet *o = 0;
    if (!(drapeaux & MAP_ANONYMOUS)) {
        o = descripteur(fd);
        if (!o) return -EBADF;
        if (o->type == OBJ_PERIPH && o->peripherique == PERIPH_FB) {
            if (protection & PROT_WRITE && (o->drapeaux & 3) == 0) return -EACCES;
            return fb_mmap(adresse, taille, protection, drapeaux, page_fichier);
        }
        if (o->type == OBJ_PERIPH && o->peripherique == PERIPH_ZERO) o = 0;   /* /dev/zero : memoire anonyme */
        else if (o->type != OBJ_FICHIER || o->fichier.dossier) return -EACCES;
        if (o && (drapeaux & MAP_SHARED) && (protection & PROT_WRITE) && (o->drapeaux & 3) == 0) return -EACCES;   /* lecture seule */
        if (page_fichier > 0xFFFFFu) return -EINVAL;
    }
    taille = (taille + TAILLE_PAGE - 1) & ~(TAILLE_PAGE - 1);
    if (p->limites[RLIMIT_AS].douce != LIMITE_INFINIE) {   /* RLIMIT_AS : compte seulement s'il y a une limite */
        uint32_t deja = 0;                     /* MAP_FIXED remplace ce qui est deja la */
        if ((drapeaux & MAP_FIXED) && !(adresse & 0xFFF) && adresse >= ESPACE_UTILISATEUR_DEBUT &&
            adresse + taille <= ESPACE_UTILISATEUR_FIN && adresse + taille > adresse)
            for (uint32_t a = adresse; a < adresse + taille; a += TAILLE_PAGE)
                deja += (uint32_t)pages_occupee_dans(tache_repertoire(), a);
        if ((uint64_t)(pages_comptees(tache_repertoire()) - deja + taille / TAILLE_PAGE) * TAILLE_PAGE >
            p->limites[RLIMIT_AS].douce) return -ENOMEM;
    }
    uint32_t debut;
    if (drapeaux & (MAP_FIXED | MAP_FIXED_NOREPLACE)) {
        if (adresse & 0xFFF) return -EINVAL;
        if (adresse < ESPACE_UTILISATEUR_DEBUT) return -EPERM;   /* sous vm.mmap_min_addr, comme Linux */
        if (adresse + taille > ESPACE_UTILISATEUR_FIN || adresse + taille < adresse) return -ENOMEM;
        if (!(drapeaux & MAP_FIXED)) {          /* NOREPLACE : seulement si tout est libre */
            if (!zone_libre(adresse, taille)) return -EEXIST;
        }
        debut = adresse;
        for (uint32_t a = debut; a < debut + taille; a += TAILLE_PAGE) pages_retirer_dans(tache_repertoire(), a);
    } else if (adresse && !(adresse & 0xFFF) && adresse >= ESPACE_UTILISATEUR_DEBUT &&
               adresse + taille <= MMAP_HAUT && adresse + taille > adresse && zone_libre(adresse, taille)) {
        debut = adresse;                       /* l'adresse suggeree est libre : comme Linux, la prendre */
    } else {
        debut = trouver_trou(p, taille);
        if (!debut) return -ENOMEM;
    }
    if (o) {                                   /* se souvenir du fichier (plantages, /proc/self/maps) */
        struct carte *c = &p->cartes[p->nb_cartes++ % CARTES_MAX];
        c->debut = debut; c->fin = debut + taille; c->inode = o->fichier.inode; c->decalage = page_fichier * TAILLE_PAGE;
    }
    if (drapeaux & MAP_SHARED) {
        int e = o ? partage_fichier(tache_repertoire(), debut, taille, &o->fichier, page_fichier, protection & PROT_WRITE,
                                    (o->drapeaux & O_ACCMODE) != 0)
                  : partage_anonyme(tache_repertoire(), debut, taille);
        if (e < 0) {
            for (uint32_t a = debut; a < debut + taille; a += TAILLE_PAGE) pages_retirer_dans(tache_repertoire(), a);
            return -ENOMEM;
        }
        return (int32_t)debut;
    }
    if (!o) {                                  /* anonyme : promettre les pages, les creer au premier acces */
        for (uint32_t a = debut; a < debut + taille; a += TAILLE_PAGE)
            if (pages_reserver_dans(tache_repertoire(), a) < 0) {
                for (uint32_t b = debut; b < a; b += TAILLE_PAGE) pages_retirer_dans(tache_repertoire(), b);
                return -ENOMEM;
            }
        return (int32_t)debut;
    }
    if (processus_preparer_pages(tache_repertoire(), debut, debut + taille) < 0) return -ENOMEM;
    if (o) {                                   /* le contenu du fichier ; au-dela, des zeros */
        uint32_t pos = page_fichier * TAILLE_PAGE, n = 0;
        if (pos < o->fichier.taille) n = o->fichier.taille - pos;
        if (n > taille) n = taille;
        if (n && fs_lire(&o->fichier, pos, (void *)debut, n) != (int)n) {
            for (uint32_t a = debut; a < debut + taille; a += TAILLE_PAGE) pages_retirer_dans(tache_repertoire(), a);
            return -EIO;
        }
    }
    return (int32_t)debut;
}

/* /dev/fb0 en memoire : les pages de l'ecran lui-meme, partagees (fork ne les copie
 * pas) et jamais rendues a la RAM (pmm_liberer ignore ce qui n'est pas de la RAM) */
static int32_t fb_mmap(uint32_t adresse, uint32_t taille, int protection, int drapeaux, uint32_t page_fichier) {
    uint32_t phys = console_fb()->phys;
    if (!(drapeaux & MAP_SHARED)) return -EINVAL;
    taille = (taille + TAILLE_PAGE - 1) & ~(TAILLE_PAGE - 1);
    uint32_t total = (console_fb()->pas * console_fb()->hauteur + TAILLE_PAGE - 1) & ~(TAILLE_PAGE - 1);
    if (page_fichier > total / TAILLE_PAGE || taille > total - page_fichier * TAILLE_PAGE) return -EINVAL;
    uint32_t debut;
    if (drapeaux & (MAP_FIXED | MAP_FIXED_NOREPLACE)) {
        if (adresse & 0xFFF) return -EINVAL;
        if (adresse < ESPACE_UTILISATEUR_DEBUT) return -EPERM;
        if (adresse + taille > ESPACE_UTILISATEUR_FIN || adresse + taille < adresse) return -ENOMEM;
        if (!(drapeaux & MAP_FIXED) && !zone_libre(adresse, taille)) return -EEXIST;
        debut = adresse;
        for (uint32_t a = debut; a < debut + taille; a += TAILLE_PAGE) pages_retirer_dans(tache_repertoire(), a);
    } else {
        debut = trouver_trou(tache_processus(), taille);
        if (!debut) return -ENOMEM;
    }
    uint32_t dr = PAGE_UTILISATEUR | PAGE_PARTAGEE | PAGE_SANS_CACHE | (protection & PROT_WRITE ? PAGE_ECRITURE : 0);
    for (uint32_t k = 0; k < taille; k += TAILLE_PAGE)
        if (pages_associer_dans(tache_repertoire(), debut + k, phys + page_fichier * TAILLE_PAGE + k, dr) < 0) {
            for (uint32_t b = 0; b < k; b += TAILLE_PAGE) pages_retirer_dans(tache_repertoire(), debut + b);
            return -ENOMEM;
        }
    return (int32_t)debut;
}

/* mprotect : LexCore ne protege pas encore les pages en lecture seule ou contre
 * l'execution ; on verifie la demande et on accepte (les programmes corrects
 * fonctionnent pareil, seule la protection contre les bogues manque). */
static int32_t sys_mprotect(uint32_t adresse, uint32_t taille) {
    if (adresse & 0xFFF) return -EINVAL;
    if (adresse < ESPACE_UTILISATEUR_DEBUT || adresse + taille > ESPACE_UTILISATEUR_FIN || adresse + taille < adresse)
        return -ENOMEM;
    return 0;
}

static int32_t sys_munmap(uint32_t adresse, uint32_t taille) {
    if (adresse & 0xFFF || adresse < ESPACE_UTILISATEUR_DEBUT || adresse + taille > ESPACE_UTILISATEUR_FIN)
        return -EINVAL;
    for (uint32_t a = adresse; a < adresse + taille; a += TAILLE_PAGE) pages_retirer_dans(tache_repertoire(), a);
    partage_ramasser();                        /* dernier a lacher un fichier partage : il est reecrit */
    return 0;
}

static int32_t sys_msync(uint32_t adresse, uint32_t taille) {
    if (adresse & 0xFFF || adresse + taille < adresse) return -EINVAL;
    partage_synchroniser();                    /* simple : tous les fichiers partages */
    return 0;
}

#define PR_SET_NAME 15
#define PR_GET_NAME 16
static int32_t sys_prctl(int option, uint32_t arg) {
    if (option == PR_SET_NAME) {
        if (!memoire_ok(arg, 1)) return -EFAULT;
        char nom[16];
        uint32_t i = 0;
        for (; i < 15 && memoire_ok(arg + i, 1) && ((char *)arg)[i]; i++) nom[i] = ((char *)arg)[i];
        nom[i] = 0;
        tache_nommer(nom);
        return 0;
    }
    if (option == PR_GET_NAME) {
        if (!memoire_ok(arg, 16)) return -EFAULT;
        const char *nom = tache_nom();
        uint32_t i = 0;
        for (; nom[i] && i < 15; i++) ((char *)arg)[i] = nom[i];
        ((char *)arg)[i] = 0;
        return 0;
    }
    journal_manque_nombre("prctl, option", (uint32_t)option);
    return -EINVAL;
}

/* ---------- Prises Unix (sockets AF_UNIX) ---------- */

#define AF_UNIX         1
#define SOCK_NONBLOCK   04000
#define SOCK_CLOEXEC    02000000
#define MSG_PEEK        0x2
#define MSG_CTRUNC      0x8
#define MSG_TRUNC       0x20
#define MSG_DONTWAIT    0x40
#define MSG_WAITALL     0x100
#define MSG_NOSIGNAL    0x4000
#define MSG_CMSG_CLOEXEC 0x40000000
#define SOL_SOCKET      1
#define SCM_RIGHTS      1
#define SO_TYPE         3
#define SO_ERROR        4
#define SO_SNDBUF       7
#define SO_RCVBUF       8
#define SO_PASSCRED     16
#define SO_PEERCRED     17
#define SO_ACCEPTCONN   30
#define SO_DOMAIN       39
#define EAFNOSUPPORT    97
#define ENOTSOCK        88
#define EOPNOTSUPP      95
#define ENOPROTOOPT     92
#define EMSGSIZE        90
#define EADDRINUSE      98
#define ECONNREFUSED    111

static struct prise *prise_de(int fd, int32_t *erreur) {
    struct objet *o = descripteur(fd);
    if (!o) { *erreur = -EBADF; return 0; }
    if (o->type != OBJ_PRISE) { *erreur = -ENOTSOCK; return 0; }
    return o->prise;
}

/* sockaddr_un du programme -> nom de la prise (chemin complet, ou nom abstrait) */
static int32_t lire_adresse(uint32_t adresse, uint32_t longueur, char *nom, uint32_t *nom_longueur) {
    if (longueur < 3 || longueur > 110 || !memoire_ok(adresse, longueur)) return -EINVAL;
    if (*(uint16_t *)adresse != AF_UNIX) return -EAFNOSUPPORT;
    const char *brut = (const char *)adresse + 2;
    uint32_t n = longueur - 2;
    if (brut[0] == 0) {                        /* nom abstrait : tous les octets comptent */
        for (uint32_t i = 0; i < n; i++) nom[i] = brut[i];
        *nom_longueur = n;
        return 0;
    }
    char chemin[109];
    uint32_t i = 0;
    for (; i < n && brut[i]; i++) chemin[i] = brut[i];
    chemin[i] = 0;
    char complet[256];
    int e = chemin_resoudre(brut[0] == '/' ? "/" : tache_processus()->cwd, chemin, complet);
    if (e < 0) return e;
    uint32_t k = 0;
    while (complet[k]) k++;
    if (k >= 108) return -ENAMETOOLONG;
    for (uint32_t j = 0; j <= k; j++) nom[j] = complet[j];
    *nom_longueur = k;
    return 0;
}

static int32_t ecrire_adresse(uint32_t adresse, uint32_t longueur_u, const char *nom, uint32_t n) {
    if (!adresse || !longueur_u) return 0;
    if (!memoire_ok(longueur_u, 4)) return -EFAULT;
    uint32_t place = *(uint32_t *)longueur_u, total = 2 + n + (n && nom[0] ? 1 : 0);
    uint8_t tampon[112];
    tampon[0] = AF_UNIX; tampon[1] = 0;
    for (uint32_t i = 0; i < n; i++) tampon[2 + i] = (uint8_t)nom[i];
    if (total > 2 + n) tampon[2 + n] = 0;
    uint32_t copie = place < total ? place : total;
    if (!memoire_ok(adresse, copie)) return -EFAULT;
    for (uint32_t i = 0; i < copie; i++) ((uint8_t *)adresse)[i] = tampon[i];
    *(uint32_t *)longueur_u = total;
    return 0;
}

static int32_t sys_socket(int domaine, int type) {
    if (domaine != AF_UNIX) {
        journal_manque_nombre("socket, famille d'adresses", (uint32_t)domaine);
        return -EAFNOSUPPORT;
    }
    struct objet *o;
    int32_t e = prise_creer(type & 0xF, type & SOCK_NONBLOCK, &o);
    if (e < 0) return e;
    int fd = installer(o, 0, type & SOCK_CLOEXEC);
    if (fd < 0) objet_lacher(o);
    return fd;
}

static int32_t sys_socketpair(int domaine, int type, uint32_t tableau) {
    if (domaine != AF_UNIX) return -EAFNOSUPPORT;
    if (!memoire_ok(tableau, 8)) return -EFAULT;
    struct objet *a, *b;
    int32_t e = prise_paire(type & 0xF, type & SOCK_NONBLOCK, &a, &b);
    if (e < 0) return e;
    int fa = installer(a, 0, type & SOCK_CLOEXEC);
    int fb = fa < 0 ? -EMFILE : installer(b, 0, type & SOCK_CLOEXEC);
    if (fb < 0) {
        if (fa >= 0) tache_processus()->fds[fa] = 0;
        objet_lacher(a); objet_lacher(b);
        return -EMFILE;
    }
    ((int32_t *)tableau)[0] = fa;
    ((int32_t *)tableau)[1] = fb;
    return 0;
}

static int32_t sys_bind(int fd, uint32_t adresse, uint32_t longueur) {
    int32_t e = -EBADF;
    struct prise *p = prise_de(fd, &e);
    if (!p) return e;
    char nom[110];
    uint32_t n;
    if ((e = lire_adresse(adresse, longueur, nom, &n)) < 0) return e;
    if (nom[0]) {                              /* un chemin : la prise apparait dans le dossier */
        struct fichier_info f;
        if (fs_chercher(nom, &f) == 0) return -EADDRINUSE;
        if ((e = prise_lier(p, nom, n)) < 0) return e;
        return fs_prise_creer(nom, (uint16_t)(0777 & ~tache_processus()->masque_creation));
    }
    return prise_lier(p, nom, n);
}

static int32_t sys_connect(int fd, uint32_t adresse, uint32_t longueur) {
    int32_t e = -EBADF;
    struct prise *p = prise_de(fd, &e);
    if (!p) return e;
    char nom[110];
    uint32_t n;
    if ((e = lire_adresse(adresse, longueur, nom, &n)) < 0) return e;
    struct fichier_info f;
    if (nom[0] && fs_chercher(nom, &f) < 0) return -ENOENT;
    e = prise_connecter(p, nom, n, descripteur(fd)->drapeaux & O_NONBLOCK);
    if (e == -EOPNOTSUPP) journal_manque("connect d'une prise datagramme");
    return e;
}

static int32_t sys_accept(int fd, uint32_t adresse, uint32_t longueur_u, int drapeaux) {
    int32_t e = -EBADF;
    struct prise *p = prise_de(fd, &e);
    if (!p) return e;
    struct objet *o;
    e = prise_accepter(p, drapeaux & SOCK_NONBLOCK, &o, descripteur(fd)->drapeaux & O_NONBLOCK);
    if (e < 0) return e;
    char nom[110];
    uint32_t n = prise_nom_pair(o->prise, nom);
    if ((e = ecrire_adresse(adresse, longueur_u, nom, n)) < 0) { objet_lacher(o); return e; }
    int nouveau = installer(o, 0, drapeaux & SOCK_CLOEXEC);
    if (nouveau < 0) objet_lacher(o);
    return nouveau;
}

/* Le coeur de send/sendto/sendmsg : iov deja verifies, controle optionnel */
static int32_t envoyer(int fd, uint32_t iov, uint32_t niov, uint32_t controle, uint32_t controle_taille, int drapeaux) {
    int32_t e = -EBADF;
    struct prise *p = prise_de(fd, &e);
    if (!p) return e;
    struct objet *fds[PRISE_FDS_MAX];
    int nfds = 0;
    /* SCM_RIGHTS : les descripteurs a envoyer */
    for (uint32_t pos = 0; controle && pos + 12 <= controle_taille; ) {
        uint32_t *c = (uint32_t *)(controle + pos);
        uint32_t lg = c[0];
        if (lg < 12 || lg > controle_taille - pos) return -EINVAL;   /* sans addition qui deborde */
        if (c[1] == SOL_SOCKET && c[2] == SCM_RIGHTS) {
            for (uint32_t i = 0; i < (lg - 12) / 4; i++) {
                if (nfds >= PRISE_FDS_MAX) return -EINVAL;
                struct objet *o = descripteur((int)c[3 + i]);
                if (!o) return -EBADF;
                fds[nfds++] = o;
            }
        } else {
            journal_manque_nombre("sendmsg, donnees de controle de type", c[2]);
        }
        pos += (lg + 3) & ~3u;
    }
    uint32_t total = 0;
    for (uint32_t i = 0; i < niov; i++) {        /* chaque ajout est borne : la somme ne fait pas le tour */
        uint32_t lg = ((uint32_t *)iov)[2 * i + 1];
        if (lg > 1024 * 1024 - total) return -EMSGSIZE;
        total += lg;
    }
    uint8_t *tampon = kmalloc(total ? total : 1);
    if (!tampon) return -ENOMEM;
    for (uint32_t i = 0, k = 0; i < niov; i++) {
        uint8_t *src = (uint8_t *)((uint32_t *)iov)[2 * i];
        uint32_t n = ((uint32_t *)iov)[2 * i + 1];
        for (uint32_t j = 0; j < n; j++) tampon[k++] = src[j];
    }
    int sans_attente = (drapeaux & MSG_DONTWAIT) || (descripteur(fd)->drapeaux & O_NONBLOCK);
    e = prise_envoyer(p, tampon, total, fds, nfds, sans_attente);
    kfree(tampon);
    if (e == -EPIPE && !(drapeaux & MSG_NOSIGNAL)) signal_envoyer_thread(tache_id(), SIGPIPE);
    return e;
}

static int32_t recevoir(int fd, uint32_t iov, uint32_t niov, uint32_t controle, uint32_t *controle_taille,
                        int drapeaux, uint32_t *drapeaux_sortie) {
    int32_t e = -EBADF;
    struct prise *p = prise_de(fd, &e);
    if (!p) return e;
    uint32_t total = 0;
    for (uint32_t i = 0; i < niov && total < 1024 * 1024; i++) {
        uint32_t lg = ((uint32_t *)iov)[2 * i + 1];
        total += lg < 1024 * 1024 - total ? lg : 1024 * 1024 - total;
    }
    uint8_t *tampon = kmalloc(total ? total : 1);
    if (!tampon) return -ENOMEM;
    struct objet *fds[PRISE_FDS_MAX];
    int nfds, tronque;
    int sans_attente = (drapeaux & MSG_DONTWAIT) || (descripteur(fd)->drapeaux & O_NONBLOCK);
    int n = prise_recevoir(p, tampon, total, fds, &nfds, sans_attente, drapeaux & MSG_PEEK,
                           drapeaux & MSG_WAITALL, &tronque);
    /* On a pu dormir dans prise_recevoir : la liste des morceaux et les tampons ont pu
     * disparaitre (munmap par un autre thread). Tout passe par copie_sure. */
    for (uint32_t i = 0, k = 0; n > 0 && i < niov && k < (uint32_t)n; i++) {
        uint32_t v[2];
        if (copie_sure(v, (const void *)(iov + 8 * i), 8) < 0) { n = -EFAULT; break; }
        uint32_t m = v[1] < (uint32_t)n - k ? v[1] : (uint32_t)n - k;
        if (copie_sure((void *)v[0], tampon + k, m) < 0) { n = -EFAULT; break; }
        k += m;
    }
    kfree(tampon);
    if (n == -EFAULT) {                        /* les descripteurs recus ne sont pas installes */
        for (int i = 0; i < nfds; i++) objet_lacher(fds[i]);
        return n;
    }
    uint32_t sortie = tronque ? MSG_TRUNC : 0, ecrit = 0;
    if (nfds) {                                /* installer les descripteurs recus */
        uint32_t place = controle && controle_taille && *controle_taille >= 16 ? (*controle_taille - 12) / 4 : 0;
        if (place > PRISE_FDS_MAX) place = PRISE_FDS_MAX;
        uint32_t c[3 + PRISE_FDS_MAX];         /* prepare ici, puis copie sure vers le programme */
        uint32_t k = 0;
        for (int i = 0; i < nfds; i++) {
            int nouveau = k < place ? installer(fds[i], 0, drapeaux & MSG_CMSG_CLOEXEC) : -EMFILE;
            if (nouveau < 0) { objet_lacher(fds[i]); sortie |= MSG_CTRUNC; continue; }
            c[3 + k++] = (uint32_t)nouveau;
        }
        if (k) {
            c[0] = 12 + 4 * k; c[1] = SOL_SOCKET; c[2] = SCM_RIGHTS;
            ecrit = 12 + 4 * k;
            if (copie_sure((void *)controle, c, ecrit) < 0) {
                /* trop tard pour rendre les descripteurs : on les referme, comme Linux */
                for (uint32_t i = 0; i < k; i++) sys_close((int)c[3 + i]);
                return -EFAULT;
            }
        }
    }
    if (controle_taille) *controle_taille = ecrit;
    if (drapeaux_sortie) *drapeaux_sortie = sortie;
    return n;
}

/* envoi : le noyau ne fait que lire les morceaux ; reception : il y ecrit */
static int iov_ok(uint32_t iov, uint32_t niov, int envoi) {
    if (niov > 1024 || !memoire_lue(iov, niov * 8)) return 0;
    for (uint32_t i = 0; i < niov; i++) {
        uint32_t *v = (uint32_t *)(iov + i * 8);
        if (v[1] && !(envoi ? memoire_lue(v[0], v[1]) : memoire_ok(v[0], v[1]))) return 0;
    }
    return 1;
}

static int32_t sys_sendto(int fd, uint32_t tampon, uint32_t taille, int drapeaux, uint32_t adresse) {
    if (adresse) journal_manque("sendto avec une adresse (datagrammes nommes)");
    uint32_t iov[2] = { tampon, taille };
    if (taille && !memoire_lue(tampon, taille)) return -EFAULT;
    return envoyer(fd, (uint32_t)iov, 1, 0, 0, drapeaux);
}

static int32_t sys_recvfrom(int fd, uint32_t tampon, uint32_t taille, int drapeaux, uint32_t adresse, uint32_t longueur_u) {
    if (taille && !memoire_ok(tampon, taille)) return -EFAULT;
    uint32_t iov[2] = { tampon, taille };
    int32_t n = recevoir(fd, (uint32_t)iov, 1, 0, 0, drapeaux, 0);
    if (n >= 0 && adresse && longueur_u && memoire_ok(longueur_u, 4)) *(uint32_t *)longueur_u = 0;
    return n;
}

/* struct msghdr i386 : nom, nom_lg, iov, niov, controle, controle_lg, drapeaux */
static int32_t sys_sendmsg(int fd, uint32_t msg, int drapeaux) {
    if (!memoire_lue(msg, 28)) return -EFAULT;
    uint32_t *m = (uint32_t *)msg;
    if (!iov_ok(m[2], m[3], 1)) return -EFAULT;
    if (m[4] && m[5] && !memoire_lue(m[4], m[5])) return -EFAULT;
    return envoyer(fd, m[2], m[3], m[5] ? m[4] : 0, m[5], drapeaux);
}

static int32_t sys_recvmsg(int fd, uint32_t msg, int drapeaux) {
    if (!memoire_ok(msg, 28)) return -EFAULT;
    uint32_t *m = (uint32_t *)msg;
    if (!iov_ok(m[2], m[3], 0)) return -EFAULT;
    if (m[4] && m[5] && !memoire_ok(m[4], m[5])) return -EFAULT;
    uint32_t place = m[4] ? m[5] : 0, sortie = 0;
    int32_t n = recevoir(fd, m[2], m[3], m[4], &place, drapeaux, &sortie);
    if (n < 0) return n;
    uint32_t zero = 0;                         /* prise connectee : pas d'adresse d'envoyeur */
    if (copie_sure(&m[1], &zero, 4) < 0 || copie_sure(&m[5], &place, 4) < 0 ||
        copie_sure(&m[6], &sortie, 4) < 0) return -EFAULT;   /* on a pu dormir */
    return n;
}

static int32_t sys_shutdown(int fd, int comment) {
    int32_t e = -EBADF;
    struct prise *p = prise_de(fd, &e);
    if (!p) return e;
    if (comment < 0 || comment > 2) return -EINVAL;
    return prise_fermer_sens(p, comment != 1, comment != 0);
}

static int32_t sys_getsockopt(int fd, int niveau, int option, uint32_t valeur, uint32_t longueur_u) {
    int32_t e = -EBADF;
    struct prise *p = prise_de(fd, &e);
    if (!p) return e;
    if (!memoire_ok(longueur_u, 4)) return -EFAULT;
    uint32_t place = *(uint32_t *)longueur_u;
    uint32_t v[3] = { 0, 0, 0 }, n = 4;
    if (niveau != SOL_SOCKET) { journal_manque_nombre("getsockopt, niveau", (uint32_t)niveau); return -ENOPROTOOPT; }
    switch (option) {
    case SO_PEERCRED: {                        /* pid, uid, gid de l'autre bout */
        v[0] = prise_pid_pair(p);
        struct processus_info *pair = v[0] ? tache_processus_de(v[0]) : 0;
        if (pair) { v[1] = pair->id.euid; v[2] = pair->id.egid; }
        n = 12;
        break;
    }
    case SO_TYPE:       v[0] = (uint32_t)prise_type(p); break;
    case SO_ERROR:      v[0] = 0; break;
    case SO_DOMAIN:     v[0] = AF_UNIX; break;
    case SO_ACCEPTCONN: v[0] = (uint32_t)prise_ecoute(p); break;
    case SO_SNDBUF: case SO_RCVBUF: v[0] = 65536; break;
    case SO_PASSCRED:   v[0] = 0; break;
    default:
        journal_manque_nombre("getsockopt, option", (uint32_t)option);
        return -ENOPROTOOPT;
    }
    if (place > n) place = n;
    if (!memoire_ok(valeur, place)) return -EFAULT;
    for (uint32_t i = 0; i < place; i++) ((uint8_t *)valeur)[i] = ((uint8_t *)v)[i];
    *(uint32_t *)longueur_u = place;
    return 0;
}

static int32_t sys_setsockopt(int fd, int niveau, int option) {
    int32_t e = -EBADF;
    if (!prise_de(fd, &e)) return e;
    if (niveau == SOL_SOCKET && (option == SO_SNDBUF || option == SO_RCVBUF || option == SO_PASSCRED))
        return 0;                              /* accepte : tampons fixes, pas de credentials */
    journal_manque_nombre("setsockopt, option", (uint32_t)option);
    return niveau == SOL_SOCKET ? 0 : -ENOPROTOOPT;
}

static int32_t sys_getsockname(int fd, uint32_t adresse, uint32_t longueur_u, int pair) {
    int32_t e = -EBADF;
    struct prise *p = prise_de(fd, &e);
    if (!p) return e;
    char nom[110];
    uint32_t n = pair ? prise_nom_pair(p, nom) : prise_nom(p, nom);
    return ecrire_adresse(adresse, longueur_u, nom, n);
}

static int32_t sys_listen(int fd, int file) {
    int32_t e = -EBADF;
    struct prise *p = prise_de(fd, &e);
    return p ? prise_ecouter(p, file) : e;
}

/* socketcall : l'ancienne porte d'entree i386, tous les appels reseau en un */
static int32_t sys_socketcall(int appel, uint32_t args) {
    static const uint8_t nb_args[21] = { 0, 3, 3, 3, 2, 3, 3, 3, 4, 4, 4, 6, 6, 2, 5, 5, 3, 3, 4, 5, 4 };
    if (appel < 1 || appel > 20) return -EINVAL;
    if (!memoire_ok(args, nb_args[appel] * 4u)) return -EFAULT;
    uint32_t *a = (uint32_t *)args;
    switch (appel) {
    case 1:  return sys_socket((int)a[0], (int)a[1]);
    case 2:  return sys_bind((int)a[0], a[1], a[2]);
    case 3:  return sys_connect((int)a[0], a[1], a[2]);
    case 4:  return sys_listen((int)a[0], (int)a[1]);
    case 5:  return sys_accept((int)a[0], a[1], a[2], 0);
    case 6:  return sys_getsockname((int)a[0], a[1], a[2], 0);
    case 7:  return sys_getsockname((int)a[0], a[1], a[2], 1);
    case 8:  return sys_socketpair((int)a[0], (int)a[1], a[3]);
    case 9:  return sys_sendto((int)a[0], a[1], a[2], (int)a[3], 0);
    case 10: return sys_recvfrom((int)a[0], a[1], a[2], (int)a[3], 0, 0);
    case 11: return sys_sendto((int)a[0], a[1], a[2], (int)a[3], a[4]);
    case 12: return sys_recvfrom((int)a[0], a[1], a[2], (int)a[3], a[4], a[5]);
    case 13: return sys_shutdown((int)a[0], (int)a[1]);
    case 14: return sys_setsockopt((int)a[0], (int)a[1], (int)a[2]);
    case 15: return sys_getsockopt((int)a[0], (int)a[1], (int)a[2], a[3], a[4]);
    case 16: return sys_sendmsg((int)a[0], a[1], (int)a[2]);
    case 17: return sys_recvmsg((int)a[0], a[1], (int)a[2]);
    case 18: return sys_accept((int)a[0], a[1], a[2], (int)a[3]);
    default:
        journal_manque_nombre("socketcall, appel", (uint32_t)appel);
        return -ENOSYS;
    }
}


/* ---------- Divers ---------- */

/* struct user_desc : entry_number, base_addr, limit, drapeaux. Entree -1 : la premiere
 * libre des 3 (6, 7, 8), comme Linux ; la glibc prend %gs, Wine un autre pour son %fs. */
static int tls_choisir(uint32_t *d) {
    if (d[0] == 0xFFFFFFFFu) {
        int i = tache_tls_libre();
        if (i < 0) return -ESRCH;
        d[0] = (uint32_t)(GDT_ENTREE_TLS + i);
    }
    if (d[0] < GDT_ENTREE_TLS || d[0] >= GDT_ENTREE_TLS + TLS_ENTREES) return -EINVAL;
    return (int)(d[0] - GDT_ENTREE_TLS);
}

static int32_t sys_set_thread_area(uint32_t u_info) {
    if (!memoire_ok(u_info, 16)) return -EFAULT;
    uint32_t *d = (uint32_t *)u_info;
    int i = tls_choisir(d);
    if (i < 0) return i;
    int vide = !d[1] && !d[2] && (d[3] & 0x28) == 0x28;   /* read_exec_only + seg_not_present : liberer */
    tache_tls_definir(i, d[1], d[2], !vide);   /* chaque thread a les siens */
    return 0;
}

/* ---------- futex : l'outil des threads (pthread_mutex, pthread_cond, join...) ---------- */
#define FUTEX_WAIT          0
#define FUTEX_WAKE          1
#define FUTEX_REQUEUE       3
#define FUTEX_CMP_REQUEUE   4
#define FUTEX_WAIT_BITSET   9
#define FUTEX_WAKE_BITSET   10
#define FUTEX_CLOCK_REALTIME 256

/* Delai en millisecondes : relatif, ou absolu (WAIT_BITSET) sur l'horloge choisie */
static uint32_t delai_futex(uint32_t ts, int en_64bits, int absolu, int reelle) {
    if (!ts) return FUTEX_TOUJOURS;
    int32_t sec = en_64bits ? (int32_t)((int64_t *)ts)[0] : ((int32_t *)ts)[0];
    int32_t nsec = en_64bits ? (int32_t)((int64_t *)ts)[1] : ((int32_t *)ts)[1];
    if (absolu) {
        uint32_t t = horloge_ticks();
        int32_t maintenant = reelle ? (int32_t)temps_unix() : (int32_t)(t / 100);
        sec -= maintenant;
        nsec -= (int32_t)(t % 100) * 10000000;
        while (nsec < 0) { nsec += 1000000000; sec--; }
    }
    if (sec < 0) return 0;
    if (sec > 1000000) return FUTEX_TOUJOURS - 1;
    return (uint32_t)sec * 1000 + (uint32_t)nsec / 1000000;
}

static int32_t sys_futex(uint32_t adresse, int op, uint32_t val, uint32_t delai, uint32_t adresse2,
                         uint32_t val3, int en_64bits) {
    int commande = op & 0x7F;                  /* sans FUTEX_PRIVATE_FLAG ni CLOCK_REALTIME */
    if (adresse & 3) return -EINVAL;
    if (!memoire_ok(adresse, 4)) return -EFAULT;
    switch (commande) {
    case FUTEX_WAIT:
    case FUTEX_WAIT_BITSET: {
        uint32_t bits = commande == FUTEX_WAIT ? 0xFFFFFFFFu : val3;
        if (!bits) return -EINVAL;
        if (delai && !memoire_ok(delai, en_64bits ? 16 : 8)) return -EFAULT;
        uint32_t ms = delai_futex(delai, en_64bits, commande == FUTEX_WAIT_BITSET, op & FUTEX_CLOCK_REALTIME);
        return tache_futex_attendre(adresse, val, ms, bits);
    }
    case FUTEX_WAKE:
        return tache_futex_reveiller(adresse, (int)val, 0xFFFFFFFFu);
    case FUTEX_WAKE_BITSET:
        return val3 ? tache_futex_reveiller(adresse, (int)val, val3) : -EINVAL;
    case FUTEX_CMP_REQUEUE:
        if (*(volatile uint32_t *)adresse != val3) return -EAGAIN;
        /* fallthrough */
    case FUTEX_REQUEUE:
        if ((adresse2 & 3) || !memoire_ok(adresse2, 4)) return -EFAULT;
        return tache_futex_deplacer(adresse, (int)val, adresse2, (int)delai);   /* delai = val2 ici */
    default:
        journal_manque_nombre("futex, operation", op & 0x7F);   /* WAKE_OP, PI... */
        return -ENOSYS;
    }
}

static int32_t sys_uname(uint32_t tampon) {
    if (!memoire_ok(tampon, 6 * 65)) return -EFAULT;
    char *u = (char *)tampon;
    mettre_zero(u, 6 * 65);
    copier_chaine(u + 0 * 65, "LexCore");                /* sysname */
    copier_chaine(u + 1 * 65, "lexos");                  /* nodename */
    copier_chaine(u + 2 * 65, "6.1.0-lexcore");          /* release */
    copier_chaine(u + 3 * 65, "#1 LexCore v0.6");        /* version */
    copier_chaine(u + 4 * 65, "i686");                   /* machine */
    return 0;
}

/* Horloges "REALTIME" : heure reelle ; les autres : temps depuis le demarrage.
 * Precision : un pas du PIT (838 ns), plus seulement le tic de 10 ms. */
static int horloge_reelle(int horloge) {
    return horloge == 0 || horloge == 5 || horloge == 8 || horloge == 11;   /* REALTIME, _COARSE, _ALARM, TAI */
}

static void ecrire_timespec(uint32_t ts, int en_64bits, uint64_t ns) {
    uint32_t sec, reste;
    temps_decouper(ns, &sec, &reste);
    if (en_64bits) { ((int64_t *)ts)[0] = sec; ((int64_t *)ts)[1] = reste; }
    else { ((int32_t *)ts)[0] = (int32_t)sec; ((int32_t *)ts)[1] = (int32_t)reste; }
}

static int32_t sys_clock_gettime(int horloge, uint32_t ts, int en_64bits) {
    if (horloge < 0 || horloge > 11) return -EINVAL;
    if (!memoire_ok(ts, en_64bits ? 16 : 8)) return -EFAULT;
    ecrire_timespec(ts, en_64bits, horloge_reelle(horloge) ? temps_reel_ns() : temps_ns());
    return 0;
}

static int32_t sys_clock_getres(int horloge, uint32_t ts, int en_64bits) {
    if (horloge < 0 || horloge > 11) return -EINVAL;
    if (!ts) return 0;
    if (!memoire_ok(ts, en_64bits ? 16 : 8)) return -EFAULT;
    ecrire_timespec(ts, en_64bits, horloge == 5 || horloge == 6 ? 10000000u : 838u);   /* _COARSE : un tic */
    return 0;
}

static int32_t sys_getrandom(uint32_t tampon, uint32_t taille) {
    if (!memoire_ok(tampon, taille)) return -EFAULT;
    static uint32_t x = 0x9E3779B9;
    uint8_t *p = (uint8_t *)tampon;
    for (uint32_t i = 0; i < taille; i++) {
        x ^= x << 13; x ^= x >> 17; x ^= x << 5; x += horloge_ticks();
        p[i] = (uint8_t)x;
    }
    return (int32_t)taille;
}


/* Dormir jusqu'a fin (ns depuis le demarrage), sauf si un signal arrive (EINTR).
 * Jamais plus tot que demande ; le reveil se fait au tic suivant l'echeance. */
static int32_t dormir_jusqua(uint64_t fin, uint64_t *reste) {
    for (;;) {
        uint64_t maintenant = temps_ns();
        if (maintenant >= fin) return 0;
        uint64_t r = fin - maintenant;
        if (signal_interrompt()) { if (reste) *reste = r; return -EINTR; }
        tache_dormir(r > 2000000000u ? 2000 : (uint32_t)r / 1000000u + 1);
    }
}

/* struct timespec du programme -> ns ; -1 si invalide */
static int lire_timespec(uint32_t ts, int en_64bits, uint64_t *ns) {
    int64_t sec  = en_64bits ? ((int64_t *)ts)[0] : ((int32_t *)ts)[0];
    int64_t nsec = en_64bits ? ((int64_t *)ts)[1] : ((int32_t *)ts)[1];
    if (sec < 0 || nsec < 0 || nsec >= 1000000000) return -1;
    if (sec > 0x7FFFFFFF) sec = 0x7FFFFFFF;
    *ns = (uint64_t)sec * 1000000000u + (uint64_t)nsec;
    return 0;
}

static int32_t sys_nanosleep(uint32_t demande, uint32_t reste_u) {
    if (!memoire_ok(demande, 8)) return -EFAULT;
    uint64_t ns, reste = 0;
    if (lire_timespec(demande, 0, &ns) < 0) return -EINVAL;
    int32_t r = dormir_jusqua(temps_ns() + ns, &reste);
    if (r == -EINTR && reste_u && memoire_ok(reste_u, 8)) ecrire_timespec(reste_u, 0, reste);
    return r;
}

/* ---------- Minuteries : alarm, setitimer, getitimer ---------- */

/* timeval -> tics (arrondi au-dessus : jamais plus tot) */
static uint32_t timeval_tics(const int32_t *tv) {
    if ((uint32_t)tv[0] > 40000000u) return 0xFFFFFFFu;
    return (uint32_t)tv[0] * 100u + ((uint32_t)tv[1] + 9999u) / 10000u;
}

static void tics_timeval(uint32_t tics, int32_t *tv) {
    tv[0] = (int32_t)(tics / 100);
    tv[1] = (int32_t)(tics % 100) * 10000;
}

/* ce qui reste avant la prochaine echeance, en tics */
static uint32_t minuterie_reste(struct processus_info *p, int laquelle) {
    struct minuterie *m = &p->minuteries[laquelle];
    if (!m->valeur) return 0;
    if (laquelle) return m->valeur;
    int32_t r = (int32_t)(m->valeur - horloge_ticks());
    return r > 0 ? (uint32_t)r : 1;
}

static int32_t sys_getitimer(int laquelle, uint32_t valeur) {
    if (laquelle < 0 || laquelle > 2) return -EINVAL;
    if (!memoire_ok(valeur, 16)) return -EFAULT;
    struct processus_info *p = tache_processus();
    int32_t *v = (int32_t *)valeur;
    uint32_t f = irq_couper();
    tics_timeval(p->minuteries[laquelle].intervalle, v);
    tics_timeval(minuterie_reste(p, laquelle), v + 2);
    irq_restaurer(f);
    return 0;
}

static int32_t sys_setitimer(int laquelle, uint32_t nouvelle, uint32_t ancienne) {
    if (laquelle < 0 || laquelle > 2) return -EINVAL;
    if (nouvelle && !memoire_ok(nouvelle, 16)) return -EFAULT;
    if (ancienne && !memoire_ok(ancienne, 16)) return -EFAULT;
    int32_t v[4] = { 0, 0, 0, 0 };
    if (nouvelle) for (int i = 0; i < 4; i++) v[i] = ((int32_t *)nouvelle)[i];
    if (v[0] < 0 || v[1] < 0 || v[1] >= 1000000 || v[2] < 0 || v[3] < 0 || v[3] >= 1000000) return -EINVAL;
    if (ancienne) sys_getitimer(laquelle, ancienne);
    struct processus_info *p = tache_processus();
    uint32_t valeur = timeval_tics(v + 2), intervalle = timeval_tics(v);
    uint32_t f = irq_couper();
    p->minuteries[laquelle].intervalle = intervalle;
    p->minuteries[laquelle].valeur = !valeur ? 0 : laquelle ? valeur : horloge_ticks() + valeur;
    if (!laquelle && valeur && !p->minuteries[0].valeur) p->minuteries[0].valeur = 1;   /* 0 veut dire arretee */
    irq_restaurer(f);
    return 0;
}

static int32_t sys_alarm(uint32_t secondes) {
    struct processus_info *p = tache_processus();
    uint32_t f = irq_couper();
    uint32_t reste = minuterie_reste(p, 0);
    p->minuteries[0].intervalle = 0;
    p->minuteries[0].valeur = secondes ? horloge_ticks() + (secondes > 40000000u ? 40000000u : secondes) * 100u : 0;
    irq_restaurer(f);
    return (int32_t)((reste + 50) / 100 + (reste && reste < 50));   /* arrondi, au moins 1 s s'il restait du temps */
}

/* ---------- Processus : fork, execve, waitpid ---------- */

/* clone avec CLONE_VM : un nouveau thread (pthread_create) */
static int32_t sys_clone_thread(struct registres *r, uint32_t drapeaux, uint32_t pile, uint32_t parent_tid,
                                uint32_t tls, uint32_t enfant_tid) {
    uint32_t partage = CLONE_VM | CLONE_THREAD | CLONE_SIGHAND | CLONE_FILES;
    if (!(drapeaux & CLONE_THREAD)) {
        /* CLONE_VM sans thread : posix_spawn de la glibc (CLONE_VM | CLONE_VFORK).
         * LexCore copie la memoire au lieu de la partager : l'enfant part sur la pile
         * donnee et le parent attend son execve. Seule difference : si execve echoue,
         * le parent ne voit pas l'erreur ecrite par l'enfant, mais un code de sortie 127. */
        int pid = tache_fork_pile(r, pile, (drapeaux & CLONE_VFORK) != 0);
        if (pid < 0) return -EAGAIN;
        if ((drapeaux & CLONE_PARENT_SETTID) && memoire_ok(parent_tid, 4)) *(uint32_t *)parent_tid = (uint32_t)pid;
        if (drapeaux & CLONE_VFORK) tache_attendre_vfork((uint32_t)pid);
        return pid;
    }
    if ((drapeaux & partage) != partage) {
        journal_manque_nombre("clone CLONE_VM, partage incomplet, drapeaux", drapeaux);
        return -ENOSYS;
    }
    if ((drapeaux & CLONE_PARENT_SETTID) && !memoire_ok(parent_tid, 4)) return -EFAULT;
    if ((drapeaux & (CLONE_CHILD_SETTID | CLONE_CHILD_CLEARTID)) && !memoire_ok(enfant_tid, 4)) return -EFAULT;
    uint32_t base = 0, limite = 0;
    int index = -1;
    if (drapeaux & CLONE_SETTLS) {             /* une struct user_desc, comme set_thread_area */
        if (!memoire_ok(tls, 16)) return -EFAULT;
        uint32_t *d = (uint32_t *)tls;
        index = tls_choisir(d);
        if (index < 0) return index;
        base = d[1];
        limite = d[2];
    }
    int tid = tache_creer_thread(r, pile, index, base, limite,
                                 (drapeaux & CLONE_PARENT_SETTID) ? parent_tid : 0,
                                 (drapeaux & CLONE_CHILD_SETTID) ? enfant_tid : 0,
                                 (drapeaux & CLONE_CHILD_CLEARTID) ? enfant_tid : 0);
    return tid < 0 ? -EAGAIN : tid;
}

static int32_t sys_fork(struct registres *r, uint32_t drapeaux, uint32_t parent_tid, uint32_t enfant_tid) {
    int pid = tache_fork(r);
    if (pid < 0) return -EAGAIN;
    if ((drapeaux & CLONE_PARENT_SETTID) && memoire_ok(parent_tid, 4)) *(uint32_t *)parent_tid = (uint32_t)pid;
    if (drapeaux & CLONE_CHILD_SETTID) {        /* ecrire le tid dans la memoire de l'enfant */
        uint32_t *rep = tache_repertoire_de((uint32_t)pid);
        /* seulement dans l'espace des programmes : jamais dans le noyau, present dans tous les repertoires */
        uint32_t phys = rep && enfant_tid >= ESPACE_UTILISATEUR_DEBUT && enfant_tid <= ESPACE_UTILISATEUR_FIN - 4
                        ? pages_traduire_dans(rep, enfant_tid) : 0;
        if (phys && (enfant_tid & 0xFFF) <= 0xFFC) *(uint32_t *)PHYS(phys) = (uint32_t)pid;
    }
    return pid;
}

#define EXEC_OCTETS 32768
#define EXEC_ARGS   64

/* Copie un tableau argv/envp du programme dans le noyau */
static int copier_tableau(uint32_t tableau, char **dest, char *zone, uint32_t *utilise) {
    int n = 0;
    if (!tableau) { dest[0] = 0; return 0; }
    for (;;) {
        if (!memoire_ok(tableau + (uint32_t)n * 4, 4)) return -EFAULT;
        uint32_t ptr = *(uint32_t *)(tableau + (uint32_t)n * 4);
        if (!ptr) break;
        if (n == EXEC_ARGS - 1) return -E2BIG;
        int e = chaine_utilisateur(ptr, zone + *utilise, EXEC_OCTETS - *utilise);
        if (e < 0) return e == -EINVAL ? -E2BIG : e;
        dest[n++] = zone + *utilise;
        while (zone[*utilise]) (*utilise)++;
        (*utilise)++;
    }
    dest[n] = 0;
    return n;
}

static int32_t sys_execve(struct registres *r, uint32_t chemin_u, uint32_t argv_u, uint32_t envp_u) {
    /* Linux arreterait d'abord les autres threads : pas encore fait par LexCore */
    if (tache_processus()->vivants > 1) {
        journal_manque("execve depuis un processus a plusieurs threads");
        return -EAGAIN;
    }
    char *zone = kmalloc(EXEC_OCTETS + 2 * EXEC_ARGS * sizeof(char *));
    if (!zone) return -ENOMEM;
    char **argv = (char **)(zone + EXEC_OCTETS), **envp = argv + EXEC_ARGS;
    uint32_t utilise = 0;
    int e = chemin_utilisateur(AT_FDCWD, chemin_u, zone);
    char *chemin = zone;
    if (e == 0) { while (zone[utilise]) utilise++; utilise++; }
    if (e == 0) e = copier_tableau(argv_u, argv, zone, &utilise);
    if (e >= 0) e = copier_tableau(envp_u, envp, zone, &utilise);
    if (e < 0) { kfree(zone); return e; }

    struct chargement c;
    e = processus_charger(chemin, argv, envp, &c);
    if (e < 0) {
        kfree(zone);
        return e == -1 || e == -6 ? -ENOENT : e == -4 ? -ENOMEM : e == -7 ? -ENOMEM : e == -8 || e == -9 ? -EACCES
             : e == -10 ? -ENAMETOOLONG : e == -11 ? -E2BIG : e == -12 ? -40 /* ELOOP */ : -ENOEXEC;
    }
    struct processus_info *moi = tache_processus();
    int i = 0;
    for (; i < 255 && c.exe[i]; i++) moi->exe[i] = c.exe[i];
    moi->exe[i] = 0;
    if (c.vers_wine) processus_entrer_monde_windows(moi, &c);   /* le Portail : Wine en wine, dans son enclos */
    processus_wine_partager(moi);              /* son .exe pour wineserver, ou wineserver qui nait */
    if (c.vers_wine || moi->enclos.nb)          /* rien d'ouvert avant l'enclos ne passe le execve */
        descripteurs_fermer_hors_enclos(moi, c.vers_wine);
    tache_remplacer(chemin, &c, r);            /* plus de retour vers l'ancien programme */
    partage_ramasser();                        /* l'ancienne memoire partagee n'est peut-etre plus a personne */
    tache_processus()->monde = c.monde;        /* le Portail a peut-etre change de monde */
    tache_processus()->ligne_commande = c.ligne_commande;
    kfree(zone);
    return 0;
}

static int32_t sys_wait(int pid, uint32_t statut, int options) {
    if (statut && !memoire_ok(statut, 4)) return -EFAULT;
    int code = 0;
    int res = tache_attendre_enfant(pid > 0 ? pid : -1, &code, options & WNOHANG);
    if (res == -10) return -ECHILD;
    if (res == -4) return -EINTR;
    if (res > 0 && statut) {                   /* tue par un signal : son numero ; sinon code << 8 */
        uint32_t v = (code & 0x100) ? ((uint32_t)code & 0x7F) : ((uint32_t)code & 0xFF) << 8;
        if (copie_sure((void *)statut, &v, 4) < 0) return -EFAULT;   /* on a dormi : comme Linux */
    }
    return res;
}

/* clock_nanosleep : relatif, ou absolu (TIMER_ABSTIME) par rapport a l'horloge du noyau */
static int32_t sys_clock_nanosleep(int horloge, int drapeaux, uint32_t demande, uint32_t reste_u, int en_64bits) {
    if (horloge != 0 && horloge != 1 && horloge != 7 && horloge != 2 && horloge != 8 && horloge != 9 && horloge != 11)
        return -EINVAL;                        /* REALTIME, MONOTONIC, BOOTTIME, CPU du processus, _ALARM, TAI */
    if (!memoire_ok(demande, en_64bits ? 16 : 8)) return -EFAULT;
    uint64_t ns, reste = 0;
    if (lire_timespec(demande, en_64bits, &ns) < 0) return -EINVAL;
    uint64_t fin;
    if (drapeaux & 1)                          /* TIMER_ABSTIME : une heure, pas une duree */
        fin = horloge_reelle(horloge) ? temps_reel_vers_ns(ns) : ns;
    else
        fin = temps_ns() + ns;
    int32_t r = dormir_jusqua(fin, &reste);
    if (r == -EINTR && !(drapeaux & 1) && reste_u && memoire_ok(reste_u, en_64bits ? 16 : 8))
        ecrire_timespec(reste_u, en_64bits, reste);
    return r;
}

uint32_t appel_systeme(struct registres *r) {
    if (!tache_processus()) { r->eax = (uint32_t)-ENOSYS; return (uint32_t)r; }
    int32_t res;
    uint32_t b = r->ebx, c = r->ecx, d = r->edx, s = r->esi, di = r->edi, numero = r->eax;
    tache_noter_appel(r->eax);
    switch (r->eax) {
    case SYS_EXIT:                             /* ce thread seulement */
        appels_lacher_tenus();
        tache_terminer_thread((int)(b & 0xFF));
        return ordonnanceur((uint32_t)r);      /* ne revient jamais a ce thread */
    case SYS_EXIT_GROUP:                       /* tout le processus */
        appels_lacher_tenus();
        tache_terminer_courante((int)(b & 0xFF));
        return ordonnanceur((uint32_t)r);      /* ne revient jamais a ce programme */
    case SYS_SCHED_YIELD:
        r->eax = 0;
        return ordonnanceur((uint32_t)r);
    case SYS_EXECVE:
        res = sys_execve(r, b, c, d);
        if (res == 0) return (uint32_t)r;      /* registres deja prepares pour le nouveau programme */
        break;

    case SYS_FORK:
    case SYS_VFORK:         res = sys_fork(r, 0, 0, 0); break;
    case SYS_CLONE:         res = (b & CLONE_VM) ? sys_clone_thread(r, b, c, d, s, di) : sys_fork(r, b, d, di); break;
    case SYS_CLONE3:        res = -ENOSYS; break;   /* la glibc revient alors a clone */
    case SYS_MADVISE:                          /* un conseil (ex. pile d'un thread fini) : accepte */
        res = (b & 0xFFF) ? -EINVAL : 0;
        break;   /* la glibc revient alors a clone */
    case SYS_FUTEX:         res = sys_futex(b, (int)c, d, s, di, r->ebp, 0); break;
    case SYS_FUTEX_TIME64:  res = sys_futex(b, (int)c, d, s, di, r->ebp, 1); break;
    case SYS_SCHED_SETAFFINITY:                /* un seul processeur : le masque doit le contenir */
        res = (c < 4 || !memoire_ok(d, 4)) ? -EINVAL : (*(uint8_t *)d & 1) ? 0 : -EINVAL;
        break;
    case SYS_SCHED_GETAFFINITY:                /* un seul processeur */
        if (c < 4 || !memoire_ok(d, 4)) res = -EINVAL;
        else { *(uint32_t *)d = 1; res = 4; }
        break;
    case SYS_WAITPID:       res = sys_wait((int)b, c, (int)d); break;
    case SYS_WAIT4:         res = sys_wait((int)b, c, (int)d); break;
    case SYS_GETPPID:       res = (int32_t)tache_parent(); break;

    case SYS_READ:          res = sys_read((int)b, c, d); break;
    case SYS_WRITE:         res = sys_write((int)b, c, d); break;
    case SYS_UTIMENSAT:     res = sys_utimensat((int)b, c, d, 0); break;
    case SYS_SOCKETCALL:    res = sys_socketcall((int)b, c); break;
    case SYS_SOCKET:        res = sys_socket((int)b, (int)c); break;
    case SYS_SOCKETPAIR:    res = sys_socketpair((int)b, (int)c, s); break;
    case SYS_BIND:          res = sys_bind((int)b, c, d); break;
    case SYS_CONNECT:       res = sys_connect((int)b, c, d); break;
    case SYS_LISTEN:        res = sys_listen((int)b, (int)c); break;
    case SYS_ACCEPT4:       res = sys_accept((int)b, c, d, (int)s); break;
    case SYS_GETSOCKOPT:    res = sys_getsockopt((int)b, (int)c, (int)d, s, di); break;
    case SYS_SETSOCKOPT:    res = sys_setsockopt((int)b, (int)c, (int)d); break;
    case SYS_GETSOCKNAME:   res = sys_getsockname((int)b, c, d, 0); break;
    case SYS_GETPEERNAME:   res = sys_getsockname((int)b, c, d, 1); break;
    case SYS_SENDTO:        res = sys_sendto((int)b, c, d, (int)s, di); break;
    case SYS_RECVFROM:      res = sys_recvfrom((int)b, c, d, (int)s, di, r->ebp); break;
    case SYS_SENDMSG:       res = sys_sendmsg((int)b, c, (int)d); break;
    case SYS_RECVMSG:       res = sys_recvmsg((int)b, c, (int)d); break;
    case SYS_SHUTDOWN:      res = sys_shutdown((int)b, (int)c); break;
    case SYS_UTIMENSAT_TIME64: res = sys_utimensat((int)b, c, d, 1); break;
    case SYS_PREAD64:       res = sys_pread_pwrite(0, (int)b, c, d, s, di); break;
    case SYS_PWRITE64:      res = sys_pread_pwrite(1, (int)b, c, d, s, di); break;
    case SYS_WRITEV:        res = sys_writev((int)b, c, (int)d); break;
    case SYS_OPEN:          res = ouvrir(AT_FDCWD, b, (int)c, d); break;
    case SYS_OPENAT:        res = ouvrir((int)b, c, (int)d, s); break;
    case SYS_CLOSE:         res = sys_close((int)b); break;
    case SYS_LSEEK:         res = (int32_t)deplacer((int)b, (int32_t)c, (int)d); break;
    case SYS_LLSEEK: {
        if (!memoire_ok(s, 8)) { res = -EFAULT; break; }
        int64_t pos = deplacer((int)b, ((int64_t)c << 32) | d, (int)di);
        if (pos >= 0) { *(int64_t *)s = pos; res = 0; } else res = (int32_t)pos;
        break;
    }
    case SYS_FSTAT64:       res = sys_fstat64((int)b, c); break;
    case SYS_UNLINK:        res = sys_unlink(AT_FDCWD, b, 0); break;
    case SYS_UNLINKAT:      res = sys_unlink((int)b, c, (int)d); break;
    case SYS_RMDIR:         res = sys_unlink(AT_FDCWD, b, AT_REMOVEDIR); break;
    case SYS_MKDIR:         res = sys_mkdir(AT_FDCWD, b, c); break;
    case SYS_MKDIRAT:       res = sys_mkdir((int)b, c, d); break;
    case SYS_CHMOD:         res = sys_chmod(AT_FDCWD, b, c); break;
    case SYS_STATFS:        res = sys_statfs(b, c, 0, 64); break;
    case SYS_STATFS64:      res = sys_statfs(b, d, 1, c); break;
    case SYS_FSTATFS:       res = descripteur((int)b) ? remplir_statfs(c, 0, 64) : -EBADF; break;
    case SYS_FSTATFS64:     res = descripteur((int)b) ? remplir_statfs(d, 1, c) : -EBADF; break;
    case SYS_FCHMODAT:      res = sys_chmod((int)b, c, d); break;
    case SYS_FCHMOD:        res = sys_fchmod((int)b, c); break;
    case SYS_RENAME:        res = sys_rename(AT_FDCWD, b, AT_FDCWD, c); break;
    case SYS_RENAMEAT:
    case SYS_RENAMEAT2:     res = sys_rename((int)b, c, (int)d, s); break;
    case SYS_GETDENTS64:    res = sys_getdents64((int)b, c, d); break;
    case SYS_FTRUNCATE:
    case SYS_FTRUNCATE64: {
        struct objet *o = descripteur((int)b);
        if (!o || o->type != OBJ_FICHIER || (o->drapeaux & O_ACCMODE) == 0) { res = -EBADF; break; }
        if (r->eax == SYS_FTRUNCATE64 && d) { res = -EINVAL; break; }   /* plus de 4 Go */
        res = sys_truncate(&o->fichier, c);
        break;
    }
    case SYS_TRUNCATE:
    case SYS_TRUNCATE64: {
        char chemin[256]; struct fichier_info f;
        res = chemin_utilisateur(AT_FDCWD, b, chemin);
        if (res == 0) res = fs_chercher(chemin, &f) < 0 ? -ENOENT : sys_truncate(&f, c);
        break;
    }
    case SYS_READV:         res = sys_readv((int)b, c, (int)d); break;
    case SYS_DUP: {
        struct objet *o = descripteur((int)b);
        if (!o) { res = -EBADF; break; }
        res = installer(objet_prendre(o), 0, 0);
        if (res < 0) objet_lacher(o);
        break;
    }
    case SYS_DUP2:          res = sys_dup2((int)b, (int)c, 0, 0); break;
    case SYS_DUP3:          res = (c & ~O_CLOEXEC) ? -EINVAL : sys_dup2((int)b, (int)c, (int)d, 1); break;
    case SYS_PIPE:          res = sys_pipe(b, 0); break;
    case SYS_PIPE2:         res = sys_pipe(b, (int)c); break;
    case SYS_FCNTL:
    case SYS_FCNTL64:       res = sys_fcntl((int)b, (int)c, d); break;
    case SYS_CHDIR: {
        char chemin[256];
        res = chemin_utilisateur(AT_FDCWD, b, chemin);
        if (res == 0) res = sys_chdir(chemin);
        break;
    }
    case SYS_FCHDIR: {
        struct objet *o = descripteur((int)b);
        res = !o ? -EBADF : (o->type != OBJ_FICHIER || !o->fichier.dossier) ? -ENOTDIR : sys_chdir(o->chemin);
        break;
    }
    case SYS_UMASK:
        res = tache_processus()->masque_creation;
        tache_processus()->masque_creation = (uint16_t)(b & 0777);
        break;
    case SYS_SETPGID:       res = sys_setpgid((int)b, (int)c); break;
    case SYS_SETSID: {
        struct processus_info *p = tache_processus();
        p->pgid = p->sid = tache_id();
        res = (int32_t)p->sid;
        break;
    }
    case SYS_GETPGRP:       res = (int32_t)tache_processus()->pgid; break;
    case SYS_GETPGID:
    case SYS_GETSID: {
        struct processus_info *p = b ? tache_processus_de(b) : tache_processus();
        res = !p ? -ESRCH : (int32_t)(r->eax == SYS_GETSID ? p->sid : p->pgid);
        break;
    }
    case SYS_REBOOT:        res = sys_reboot(b, c, d); break;
    case SYS_KILL:          res = sys_kill((int)b, (int)c); break;
    case SYS_TKILL:         res = (int)b <= 0 ? -EINVAL : signal_thread(b, (int)c); break;
    case SYS_TGKILL:                           /* le thread c doit appartenir au processus b */
        if ((int)b <= 0 || (int)c <= 0) res = -EINVAL;
        else if (tache_tgid_de(c) != b) res = -ESRCH;
        else res = signal_thread(c, (int)d);
        break;
    case SYS_FSYNC:
    case SYS_FDATASYNC:     res = !descripteur((int)b) ? -EBADF : disque_vider() < 0 ? -EIO : 0; break;
    case 36:                disque_vider(); res = 0; break;            /* sync */
    case 344:               res = !descripteur((int)b) ? -EBADF : disque_vider() < 0 ? -EIO : 0; break;   /* syncfs */
    case SYS_TIME:
        res = (int32_t)temps_unix();
        if (b && memoire_ok(b, 4)) *(uint32_t *)b = (uint32_t)res;
        break;
    case SYS_GETTIMEOFDAY:
        if (b && !memoire_ok(b, 8)) { res = -EFAULT; break; }
        if (b) {
            uint32_t sec, ns;
            temps_decouper(temps_reel_ns(), &sec, &ns);
            ((uint32_t *)b)[0] = sec;
            ((uint32_t *)b)[1] = ns / 1000;
        }
        res = 0;
        break;
    case SYS_STAT64:        res = sys_stat64(AT_FDCWD, b, c, 0); break;
    case SYS_LSTAT64:       res = sys_stat64(AT_FDCWD, b, c, AT_SYMLINK_NOFOLLOW); break;
    case SYS_SYMLINK:       res = sys_symlink(b, AT_FDCWD, c); break;
    case SYS_LINK:          res = sys_link(AT_FDCWD, b, AT_FDCWD, c, 0); break;
    case SYS_LINKAT:        res = sys_link((int)b, c, (int)d, s, (int)di); break;
    case SYS_SYMLINKAT:     res = sys_symlink(b, (int)c, d); break;
    case SYS_FSTATAT64:     res = sys_stat64((int)b, c, d, (int)s); break;
    case SYS_ACCESS:        res = sys_access(AT_FDCWD, b, c); break;
    case SYS_FACCESSAT:
    case SYS_FACCESSAT2:    res = sys_access((int)b, c, d); break;
    case SYS_IOCTL:         res = sys_ioctl((int)b, c, d); break;

    case SYS_BRK:           res = sys_brk(b); break;
    case SYS_MMAP2:         res = sys_mmap2(b, c, (int)d, (int)s, (int)di, r->ebp); break;
    case SYS_MUNMAP:        res = sys_munmap(b, c); break;
    case SYS_MPROTECT:      res = sys_mprotect(b, c); break;

    case SYS_GETPID:        res = (int32_t)tache_tgid(); break;     /* le processus */
    case SYS_GETTID:        res = (int32_t)tache_id(); break;       /* ce thread */
    case SYS_SET_TID_ADDRESS: tache_effacer_tid(b); res = (int32_t)tache_id(); break;
    case SYS_GETUID:  case SYS_GETUID32:  res = (int32_t)identite_courante()->uid; break;
    case SYS_GETEUID: case SYS_GETEUID32: res = (int32_t)identite_courante()->euid; break;
    case SYS_GETGID:  case SYS_GETGID32:  res = (int32_t)identite_courante()->gid; break;
    case SYS_GETEGID: case SYS_GETEGID32: res = (int32_t)identite_courante()->egid; break;
    case SYS_SETUID32:      res = sys_setuid(b); break;
    case SYS_SETUID:        res = sys_setuid(b & 0xFFFF); break;
    case SYS_SETGID32:      res = sys_setgid(b); break;
    case SYS_SETGID:        res = sys_setgid(b & 0xFFFF); break;
    case SYS_SETREUID32:    res = sys_setreuid(b, c); break;
    case SYS_SETREUID:      res = sys_setreuid(id16(b), id16(c)); break;
    case SYS_SETREGID32:    res = sys_setregid(b, c); break;
    case SYS_SETREGID:      res = sys_setregid(id16(b), id16(c)); break;
    case SYS_SETRESUID32:   res = sys_setresuid(b, c, d); break;
    case SYS_SETRESUID:     res = sys_setresuid(id16(b), id16(c), id16(d)); break;
    case SYS_SETRESGID32:   res = sys_setresgid(b, c, d); break;
    case SYS_SETRESGID:     res = sys_setresgid(id16(b), id16(c), id16(d)); break;
    case SYS_GETRESUID32:   res = sys_getres(b, c, d, 0, 0); break;
    case SYS_GETRESUID:     res = sys_getres(b, c, d, 0, 1); break;
    case SYS_GETRESGID32:   res = sys_getres(b, c, d, 1, 0); break;
    case SYS_GETRESGID:     res = sys_getres(b, c, d, 1, 1); break;
    case SYS_GETGROUPS32:   res = sys_getgroups((int)b, c, 0); break;
    case SYS_GETGROUPS:     res = sys_getgroups((int)b, c, 1); break;
    case SYS_SETGROUPS32:   res = sys_setgroups((int)b, c, 0); break;
    case SYS_SETGROUPS:     res = sys_setgroups((int)b, c, 1); break;
    case SYS_SETFSUID: case SYS_SETFSUID32:      /* pas d'identite "systeme de fichiers" a part : l'effective */
        res = (int32_t)identite_courante()->euid; break;
    case SYS_SETFSGID: case SYS_SETFSGID32:
        res = (int32_t)identite_courante()->egid; break;
    case SYS_CHOWN32:       res = sys_chown(AT_FDCWD, b, c, d, 1); break;
    case SYS_CHOWN:         res = sys_chown(AT_FDCWD, b, id16(c), id16(d), 1); break;
    case SYS_LCHOWN32:      res = sys_chown(AT_FDCWD, b, c, d, 0); break;
    case SYS_LCHOWN:        res = sys_chown(AT_FDCWD, b, id16(c), id16(d), 0); break;
    case SYS_FCHOWN32:      res = sys_fchown((int)b, c, d); break;
    case SYS_FCHOWN:        res = sys_fchown((int)b, id16(c), id16(d)); break;
    case SYS_FCHOWNAT:      res = sys_chown((int)b, c, d, s, !(di & AT_SYMLINK_NOFOLLOW)); break;
    case SYS_LEXCORE_ENCLOS: res = sys_enclos(b, c); break;
    case SYS_SET_THREAD_AREA: res = sys_set_thread_area(b); break;
    case SYS_UNAME:         res = sys_uname(b); break;
    case SYS_CLOCK_GETTIME: res = sys_clock_gettime((int)b, c, 0); break;
    case SYS_CLOCK_GETTIME64: res = sys_clock_gettime((int)b, c, 1); break;
    case SYS_GETRANDOM:     res = sys_getrandom(b, c); break;
    case SYS_GETCWD:        res = sys_getcwd(b, c); break;
    case SYS_UGETRLIMIT:    res = sys_getrlimit32(b, c, 0xFFFFFFFFu); break;
    case SYS_GETRLIMIT:     res = sys_getrlimit32(b, c, 0x7FFFFFFFu); break;   /* l'ancien : infini = 2^31-1 */
    case SYS_SETRLIMIT:     res = sys_setrlimit32(b, c); break;
    case SYS_PRLIMIT64:     res = sys_prlimit64(b, c, d, s); break;
    case SYS_NANOSLEEP:     res = sys_nanosleep(b, c); break;
    case SYS_CLOCK_NANOSLEEP:   res = sys_clock_nanosleep((int)b, (int)c, d, s, 0); break;
    case SYS_CLOCK_NANOSLEEP64: res = sys_clock_nanosleep((int)b, (int)c, d, s, 1); break;
    case SYS_CLOCK_GETRES:      res = sys_clock_getres((int)b, c, 0); break;
    case SYS_CLOCK_GETRES64:    res = sys_clock_getres((int)b, c, 1); break;
    case SYS_ALARM:         res = sys_alarm(b); break;
    case SYS_SETITIMER:     res = sys_setitimer((int)b, c, d); break;
    case SYS_GETITIMER:     res = sys_getitimer((int)b, c); break;
    case SYS_RT_SIGACTION:  res = sys_rt_sigaction((int)b, c, d, s); break;
    case SYS_RT_SIGPROCMASK: res = sys_rt_sigprocmask((int)b, c, d, s); break;
    case SYS_RT_SIGPENDING: res = sys_rt_sigpending(b, c); break;
    case SYS_RT_SIGSUSPEND: res = sys_rt_sigsuspend(b, c); break;
    case SYS_PAUSE:         res = sys_pause(); break;
    case SYS_SIGRETURN:     return sys_sigreturn(r, 0);
    case SYS_RT_SIGRETURN:  return sys_sigreturn(r, 1);
    case SYS_SIGALTSTACK:   res = sys_sigaltstack(b, c, r->esp_utilisateur); break;
    case SYS_POLL:          res = sys_poll(b, c, (int)d); break;
    case SYS_PPOLL:
    case SYS_PPOLL64: {                        /* delai : struct timespec (32 ou 64 bits), masque */
        int m = masque_temporaire(s, di);
        if (m < 0) { res = m; break; }
        res = masque_rendre(m, sys_poll(b, c, delai_timespec(d, numero == SYS_PPOLL64)));
        break;
    }
    case SYS_NEWSELECT: {                      /* delai : struct timeval */
        int ms = -1;
        if (di && memoire_ok(di, 8)) ms = ((int32_t *)di)[0] * 1000 + (((int32_t *)di)[1] + 999) / 1000;
        res = sys_select((int)b, c, d, s, ms);
        break;
    }
    case SYS_PSELECT6:
    case SYS_PSELECT6_TIME64: {                /* 6e argument : { sigset_t *masque ; size_t taille } */
        int m = 0;
        if (r->ebp && memoire_ok(r->ebp, 8)) m = masque_temporaire(((uint32_t *)r->ebp)[0], ((uint32_t *)r->ebp)[1]);
        if (m < 0) { res = m; break; }
        res = masque_rendre(m, sys_select((int)b, c, d, s, delai_timespec(di, numero == SYS_PSELECT6_TIME64)));
        break;
    }
    case SYS_EPOLL_CREATE:  res = (int)b > 0 ? sys_epoll_create(0) : -EINVAL; break;
    case SYS_EPOLL_CREATE1: res = sys_epoll_create((int)b); break;
    case SYS_EPOLL_CTL:     res = sys_epoll_ctl((int)b, (int)c, (int)d, s); break;
    case SYS_EPOLL_WAIT:    res = sys_epoll_wait((int)b, c, (int)d, (int)s); break;
    case SYS_EPOLL_PWAIT:
    case SYS_EPOLL_PWAIT2: {
        int m = masque_temporaire(di, r->ebp);
        if (m < 0) { res = m; break; }
        int ms = numero == SYS_EPOLL_PWAIT ? (int)s : delai_timespec(s, 1);
        res = masque_rendre(m, sys_epoll_wait((int)b, c, (int)d, ms));
        break;
    }
    case SYS_EVENTFD:       res = sys_eventfd(b, 0); break;
    case SYS_EVENTFD2:      res = sys_eventfd(b, (int)c); break;
    case SYS_SET_ROBUST_LIST: res = 0; break;
    case SYS_READLINK:      res = sys_readlink(AT_FDCWD, b, c, d); break;
    case SYS_READLINKAT:    res = sys_readlink((int)b, c, d, s); break;
    case SYS_PRCTL:         res = sys_prctl((int)b, c); break;
    case SYS_MSYNC:         res = sys_msync(b, c); break;
    case SYS_GETRUSAGE:                        /* struct rusage (72 octets) : LexCore ne compte pas encore le temps processeur */
        if (b != 0 && b != (uint32_t)-1 && b != (uint32_t)-2 && b != 1) { res = -EINVAL; break; }
        if (!memoire_ok(c, 72)) { res = -EFAULT; break; }
        mettre_zero((void *)c, 72);
        res = 0;
        break;
    case SYS_SYSINFO: {                        /* struct sysinfo (64 octets) */
        if (!memoire_ok(b, 64)) { res = -EFAULT; break; }
        uint32_t *v = (uint32_t *)b;
        mettre_zero(v, 64);
        v[0] = horloge_ticks() / 100;          /* uptime en secondes */
        v[4] = pmm_pages_totales();            /* totalram, en pages (mem_unit = 4096) */
        v[5] = pmm_pages_libres();             /* freeram */
        *(uint16_t *)(v + 10) = (uint16_t)tache_nombre();   /* procs */
        v[13] = TAILLE_PAGE;                   /* mem_unit */
        res = 0;
        break;
    }
    case SYS_SETXATTR: case SYS_LSETXATTR: case SYS_FSETXATTR:
    case SYS_GETXATTR: case SYS_LGETXATTR: case SYS_FGETXATTR:
    case SYS_LISTXATTR: case SYS_LLISTXATTR: case SYS_FLISTXATTR:
    case 235: case 236: case 237:              /* removexattr, lremovexattr, fremovexattr */
        res = -95;                             /* EOPNOTSUPP : ext2 de LexCore n'a pas d'attributs etendus */
        break;
    case SYS_SENDFILE:
    case SYS_SENDFILE64:                       /* BusyBox se rabat sur read + write */
    case SYS_STATX:                            /* glibc se rabat sur fstatat64 */
    case SYS_ARCH_PRCTL:
    case SYS_RSEQ:          res = -ENOSYS; break;
    default:
        journal_inconnu(r->eax);
        res = -ENOSYS;
        break;
    }
    r->eax = (uint32_t)res;
    /* Un verrou lache ou un signal envoye : reveiller tout de suite ceux qui attendent */
    switch (numero) {                          /* tubes et sockets reveillent eux-memes leurs lecteurs */
    case 37: case 238: case 270:               /* kill, tkill, tgkill */
    case 55: case 221:                         /* fcntl, fcntl64 (verrous lâchés) */
        tache_es_signaler(0);
        break;
    }
    journal_appel(numero, b, c, d, res);
    return (uint32_t)r;
}
