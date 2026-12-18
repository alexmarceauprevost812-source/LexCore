/* LexCore - couche de compatibilite Linux : appels systeme i386
 * Les numeros, les structures et les codes d'erreur sont ceux de Linux,
 * pour qu'un programme compile pour Linux (gcc + glibc) tourne tel quel. */
#include "appels.h"
#include "console.h"
#include "entree.h"
#include "memoire.h"
#include "tache.h"
#include "processus.h"
#include "fichiers.h"
#include "temps.h"

/* Numeros Linux i386 (arch/x86/entry/syscalls/syscall_32.tbl) */
enum {
    SYS_EXIT = 1, SYS_FORK = 2, SYS_UNLINK = 10, SYS_TIME = 13, SYS_RENAME = 38,
    SYS_MKDIR = 39, SYS_RMDIR = 40, SYS_GETTIMEOFDAY = 78, SYS_TRUNCATE = 92, SYS_FTRUNCATE = 93,
    SYS_FSYNC = 118, SYS_FDATASYNC = 148, SYS_TRUNCATE64 = 193, SYS_FTRUNCATE64 = 194,
    SYS_GETDENTS64 = 220, SYS_MKDIRAT = 296, SYS_UNLINKAT = 301, SYS_RENAMEAT = 302,
    SYS_RENAMEAT2 = 353, SYS_WAITPID = 7, SYS_EXECVE = 11, SYS_GETPPID = 64,
    SYS_WAIT4 = 114, SYS_CLONE = 120, SYS_VFORK = 190, SYS_READ = 3, SYS_WRITE = 4, SYS_OPEN = 5, SYS_CLOSE = 6,
    SYS_LSEEK = 19, SYS_GETPID = 20, SYS_GETUID = 24, SYS_ACCESS = 33, SYS_BRK = 45,
    SYS_GETGID = 47, SYS_GETEUID = 49, SYS_GETEGID = 50, SYS_IOCTL = 54,
    SYS_READLINK = 85, SYS_MUNMAP = 91, SYS_UNAME = 122, SYS_MPROTECT = 125,
    SYS_LLSEEK = 140, SYS_WRITEV = 146, SYS_SCHED_YIELD = 158, SYS_NANOSLEEP = 162,
    SYS_RT_SIGACTION = 174, SYS_RT_SIGPROCMASK = 175, SYS_GETCWD = 183,
    SYS_UGETRLIMIT = 191, SYS_MMAP2 = 192, SYS_STAT64 = 195, SYS_FSTAT64 = 197,
    SYS_GETUID32 = 199, SYS_GETGID32 = 200, SYS_GETEUID32 = 201, SYS_GETEGID32 = 202,
    SYS_GETTID = 224, SYS_SET_THREAD_AREA = 243, SYS_EXIT_GROUP = 252,
    SYS_SET_TID_ADDRESS = 258, SYS_CLOCK_GETTIME = 265, SYS_CLOCK_NANOSLEEP = 267, SYS_OPENAT = 295,
    SYS_FSTATAT64 = 300, SYS_READLINKAT = 305, SYS_SET_ROBUST_LIST = 311,
    SYS_PRLIMIT64 = 340, SYS_GETRANDOM = 355, SYS_STATX = 383, SYS_ARCH_PRCTL = 384,
    SYS_RSEQ = 386, SYS_CLOCK_GETTIME64 = 403, SYS_CLOCK_NANOSLEEP64 = 407,
};

/* Codes d'erreur Linux */
enum { EEXIST = 17, EACCES = 13, ENOENT = 2, E2BIG = 7, ENOEXEC = 8, EBADF = 9, ECHILD = 10, EAGAIN = 11, ENOMEM = 12, EFAULT = 14, ENOTDIR = 20, EISDIR = 21,
       EINVAL = 22, EMFILE = 24, ENOTTY = 25, EROFS = 30, ESPIPE = 29, ENOSYS = 38 };

#define AT_FDCWD        -100
#define AT_EMPTY_PATH   0x1000
#define O_ACCMODE       3
#define O_WRONLY        1
#define O_RDWR          2
#define O_CREAT         0100
#define O_EXCL          0200
#define O_TRUNC         01000
#define O_APPEND        02000
#define O_DIRECTORY     0200000
#define AT_REMOVEDIR    0x200
#define MAP_PRIVATE     0x02
#define MAP_FIXED       0x10
#define MAP_ANONYMOUS   0x20
#define CLONE_VM        0x00000100
#define CLONE_PARENT_SETTID 0x00100000
#define CLONE_CHILD_SETTID  0x01000000
#define WNOHANG         1

static int memoire_ok(uint32_t adresse, uint32_t taille) {
    return taille == 0 || pages_utilisateur_valide(tache_repertoire(), adresse, taille);
}

/* Lit une chaine du programme (au plus max-1 caracteres) */
static int chaine_utilisateur(uint32_t adresse, char *dest, uint32_t max) {
    for (uint32_t i = 0; i < max; i++) {
        if (!memoire_ok(adresse + i, 1)) return -EFAULT;
        dest[i] = *(const char *)(adresse + i);
        if (!dest[i]) return 0;
    }
    return -EINVAL;
}

static void mettre_zero(void *p, uint32_t n) { uint8_t *o = p; while (n--) *o++ = 0; }

static void copier_chaine(char *dest, const char *src) { while ((*dest++ = *src++)) { } }

/* ---------- Console et fichiers ---------- */

static struct fd_ouvert *descripteur(int fd) {
    struct processus_info *p = tache_processus();
    if (!p || fd < 0 || fd >= FD_MAX || !p->fds[fd].utilise) return 0;
    return &p->fds[fd];
}

static int32_t sys_write(int fd, uint32_t tampon, uint32_t taille) {
    if (!memoire_ok(tampon, taille)) return -EFAULT;
    if (fd >= 3) {                             /* fichier sur le disque */
        struct fd_ouvert *d = descripteur(fd);
        if (!d) return -EBADF;
        if ((d->drapeaux & O_ACCMODE) == 0) return -EBADF;
        if (d->fichier.dossier) return -EISDIR;
        if (taille == 0) return 0;
        if (d->drapeaux & O_APPEND) d->position = d->fichier.taille;
        int n = fs_ecrire(&d->fichier, d->position, (const void *)tampon, taille);
        if (n > 0) d->position += (uint32_t)n;
        return n;
    }
    if (fd != 1 && fd != 2) return descripteur(fd) ? -EBADF : -EBADF;
    const char *p = (const char *)tampon;
    if (fd == 2) console_couleur(ROUGE_CLAIR, NOIR);
    for (uint32_t i = 0; i < taille; i++) kputc(p[i]);
    if (fd == 2) console_couleur(GRIS_CLAIR, NOIR);
    return (int32_t)taille;
}

static int32_t sys_writev(int fd, uint32_t iov, int nombre) {
    if (nombre < 0 || nombre > 1024 || !memoire_ok(iov, (uint32_t)nombre * 8)) return -EINVAL;
    int32_t total = 0;
    for (int i = 0; i < nombre; i++) {
        uint32_t *v = (uint32_t *)(iov + (uint32_t)i * 8);
        int32_t r = sys_write(fd, v[0], v[1]);
        if (r < 0) return total ? total : r;
        total += r;
    }
    return total;
}

static int32_t sys_read(int fd, uint32_t tampon, uint32_t taille) {
    if (!memoire_ok(tampon, taille)) return -EFAULT;
    if (taille == 0) return 0;
    if (fd == 0) {                             /* clavier, en mode ligne avec echo */
        char *p = (char *)tampon;
        uint32_t n = 0;
        while (n < taille) {
            char c = entree_lire();
            if (c == '\b') { if (n) { n--; kputc('\b'); } continue; }
            kputc(c);
            p[n++] = c;
            if (c == '\n') break;
        }
        return (int32_t)n;
    }
    struct fd_ouvert *d = descripteur(fd);
    if (!d || fd < 3) return -EBADF;
    if ((d->drapeaux & O_ACCMODE) == O_WRONLY) return -EBADF;
    if (d->fichier.dossier) return -EISDIR;
    int n = fs_lire(&d->fichier, d->position, (void *)tampon, taille);
    if (n < 0) return -EFAULT;
    d->position += (uint32_t)n;
    return n;
}

/* Lit un chemin du programme ; le repertoire courant est toujours "/" */
static int chemin_utilisateur(int dossier_fd, uint32_t chemin_u, char *chemin) {
    int e = chaine_utilisateur(chemin_u, chemin, 256);
    if (e < 0) return e;
    if (!chemin[0]) return -ENOENT;
    if (chemin[0] != '/' && dossier_fd != AT_FDCWD) {
        struct fd_ouvert *d = descripteur(dossier_fd);
        if (!d) return -EBADF;
        if (d->fichier.inode != 2) return -EINVAL;   /* seul "/" sert de dossier de depart */
    }
    return 0;
}

static int32_t ouvrir(int dossier_fd, uint32_t chemin_u, int drapeaux) {
    char chemin[256];
    int e = chemin_utilisateur(dossier_fd, chemin_u, chemin);
    if (e < 0) return e;

    struct fichier_info f;
    if (fs_chercher(chemin, &f) < 0) {
        if (!(drapeaux & O_CREAT)) return -ENOENT;
        e = fs_creer(chemin, 0, &f);
        if (e < 0) return e;
    } else if ((drapeaux & O_CREAT) && (drapeaux & O_EXCL)) {
        return -EEXIST;
    }
    if ((drapeaux & O_DIRECTORY) && !f.dossier) return -ENOTDIR;
    if (f.dossier && (drapeaux & O_ACCMODE) != 0) return -EISDIR;
    if ((drapeaux & O_TRUNC) && (drapeaux & O_ACCMODE) != 0 && f.taille) {
        e = fs_tronquer(&f, 0);
        if (e < 0) return e;
    }

    struct processus_info *p = tache_processus();
    for (int fd = 3; fd < FD_MAX; fd++) {
        if (p->fds[fd].utilise) continue;
        p->fds[fd].utilise = 1;
        p->fds[fd].drapeaux = drapeaux;
        p->fds[fd].fichier = f;
        p->fds[fd].position = 0;
        return fd;
    }
    return -EMFILE;
}

/* Un autre descripteur ouvert sur le meme fichier doit voir la nouvelle taille */
static void taille_partout(uint32_t inode, uint32_t taille) {
    struct processus_info *p = tache_processus();
    for (int fd = 3; fd < FD_MAX; fd++)
        if (p->fds[fd].utilise && p->fds[fd].fichier.inode == inode) p->fds[fd].fichier.taille = taille;
}

static int32_t sys_unlink(int dossier_fd, uint32_t chemin_u, int drapeaux) {
    char chemin[256];
    int e = chemin_utilisateur(dossier_fd, chemin_u, chemin);
    if (e < 0) return e;
    return fs_supprimer(chemin, (drapeaux & AT_REMOVEDIR) != 0);
}

static int32_t sys_mkdir(int dossier_fd, uint32_t chemin_u) {
    char chemin[256];
    int e = chemin_utilisateur(dossier_fd, chemin_u, chemin);
    if (e < 0) return e;
    return fs_creer(chemin, 1, 0);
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
    int e = fs_tronquer(f, taille);
    if (e == 0) taille_partout(f->inode, taille);
    return e;
}

/* getdents64 : struct linux_dirent64 { u64 ino; s64 off; u16 reclen; u8 type; char nom[] } */
static int32_t sys_getdents64(int fd, uint32_t tampon, uint32_t taille) {
    struct fd_ouvert *d = descripteur(fd);
    if (!d || fd < 3) return -EBADF;
    if (!d->fichier.dossier) return -ENOTDIR;
    if (!memoire_ok(tampon, taille)) return -EFAULT;
    uint32_t rempli = 0;
    char nom[256];
    for (;;) {
        uint32_t pos = d->position, inode;
        uint8_t type;
        int r = fs_entree_suivante(&d->fichier, &pos, nom, &inode, &type);
        if (r <= 0) break;
        uint32_t lg = 0; while (nom[lg]) lg++;
        uint32_t taille_entree = (19 + lg + 1 + 7) & ~7u;
        if (rempli + taille_entree > taille) { if (!rempli) return -EINVAL; break; }
        uint8_t *e = (uint8_t *)(tampon + rempli);
        *(uint64_t *)e = inode;
        *(int64_t *)(e + 8) = pos;
        *(uint16_t *)(e + 16) = (uint16_t)taille_entree;
        e[18] = type == 2 ? 4 : type == 1 ? 8 : 0;      /* DT_DIR = 4, DT_REG = 8 */
        for (uint32_t k = 0; k <= lg; k++) e[19 + k] = (uint8_t)nom[k];
        for (uint32_t k = 19 + lg + 1; k < taille_entree; k++) e[k] = 0;
        rempli += taille_entree;
        d->position = pos;
    }
    return (int32_t)rempli;
}

static int32_t sys_close(int fd) {
    struct fd_ouvert *d = descripteur(fd);
    if (!d) return -EBADF;
    if (fd >= 3) d->utilise = 0;
    return 0;
}

static int64_t deplacer(int fd, int64_t decalage, int depart) {
    struct fd_ouvert *d = descripteur(fd);
    if (!d) return -EBADF;
    if (fd < 3) return -ESPIPE;
    int64_t base = depart == 0 ? 0 : depart == 1 ? (int64_t)d->position
                 : depart == 2 ? (int64_t)d->fichier.taille : -1;
    if (base < 0 || base + decalage < 0 || base + decalage > 0xFFFFFFFFll) return -EINVAL;
    d->position = (uint32_t)(base + decalage);
    return d->position;
}

/* struct stat64 de Linux i386 (96 octets) */
static void remplir_stat(uint32_t tampon, int console, const struct fichier_info *f) {
    uint8_t *s = (uint8_t *)tampon;
    mettre_zero(s, 96);
    uint32_t mode = console ? 0020620 : f->dossier ? 0040755 : 0100644;
    *(uint32_t *)(s + 12) = console ? 1 : f->inode;          /* __st_ino */
    *(uint32_t *)(s + 16) = mode;                            /* st_mode */
    *(uint32_t *)(s + 20) = 1;                               /* st_nlink */
    *(uint64_t *)(s + 32) = console ? 0x8801 : 0;            /* st_rdev (tty) */
    *(int64_t  *)(s + 44) = console ? 0 : f->taille;         /* st_size */
    *(uint32_t *)(s + 52) = 1024;                            /* st_blksize */
    *(uint64_t *)(s + 56) = console ? 0 : (f->taille + 511) / 512;   /* st_blocks */
    uint32_t date = console ? temps_unix() : f->modification;
    *(uint32_t *)(s + 64) = date;                            /* st_atime */
    *(uint32_t *)(s + 72) = date;                            /* st_mtime */
    *(uint32_t *)(s + 80) = date;                            /* st_ctime */
    *(uint64_t *)(s + 88) = console ? 1 : f->inode;          /* st_ino */
}

static int32_t sys_fstat64(int fd, uint32_t tampon) {
    struct fd_ouvert *d = descripteur(fd);
    if (!d) return -EBADF;
    if (!memoire_ok(tampon, 96)) return -EFAULT;
    remplir_stat(tampon, fd < 3, &d->fichier);
    return 0;
}

static int32_t sys_stat64(int dossier_fd, uint32_t chemin_u, uint32_t tampon, int drapeaux) {
    char chemin[256];
    int e = chaine_utilisateur(chemin_u, chemin, sizeof chemin);
    if (e < 0) return e;
    if (!chemin[0] && (drapeaux & AT_EMPTY_PATH)) return sys_fstat64(dossier_fd, tampon);
    if (!memoire_ok(tampon, 96)) return -EFAULT;
    struct fichier_info f;
    if (fs_chercher(chemin, &f) < 0) return -ENOENT;
    remplir_stat(tampon, 0, &f);
    return 0;
}

/* ---------- Memoire du programme ---------- */

static int32_t sys_brk(uint32_t demande) {
    struct processus_info *p = tache_processus();
    if (demande < p->brk_debut || demande >= p->mmap_bas - TAILLE_PAGE) return (int32_t)p->brk_actuel;
    uint32_t ancien = (p->brk_actuel + TAILLE_PAGE - 1) & ~(TAILLE_PAGE - 1);
    uint32_t nouveau = (demande + TAILLE_PAGE - 1) & ~(TAILLE_PAGE - 1);
    if (nouveau > ancien) {
        if (processus_preparer_pages(tache_repertoire(), ancien, nouveau) < 0) return (int32_t)p->brk_actuel;
    } else {
        for (uint32_t a = nouveau; a < ancien; a += TAILLE_PAGE) pages_retirer_dans(tache_repertoire(), a);
    }
    p->brk_actuel = demande;
    return (int32_t)demande;
}

static int32_t sys_mmap2(uint32_t adresse, uint32_t taille, int drapeaux, int fd) {
    struct processus_info *p = tache_processus();
    if (taille == 0) return -EINVAL;
    if (!(drapeaux & MAP_ANONYMOUS) || fd != -1) return -ENOSYS;   /* fichiers : plus tard */
    taille = (taille + TAILLE_PAGE - 1) & ~(TAILLE_PAGE - 1);
    uint32_t debut;
    if (drapeaux & MAP_FIXED) {
        if (adresse & 0xFFF || adresse < ESPACE_UTILISATEUR_DEBUT || adresse + taille > ESPACE_UTILISATEUR_FIN)
            return -EINVAL;
        debut = adresse;
        for (uint32_t a = debut; a < debut + taille; a += TAILLE_PAGE) pages_retirer_dans(tache_repertoire(), a);
    } else {
        if (p->mmap_bas - taille <= p->brk_actuel + TAILLE_PAGE) return -ENOMEM;
        debut = p->mmap_bas - taille;
        p->mmap_bas = debut;
    }
    if (processus_preparer_pages(tache_repertoire(), debut, debut + taille) < 0) return -ENOMEM;
    return (int32_t)debut;
}

static int32_t sys_munmap(uint32_t adresse, uint32_t taille) {
    if (adresse & 0xFFF || adresse < ESPACE_UTILISATEUR_DEBUT || adresse + taille > ESPACE_UTILISATEUR_FIN)
        return -EINVAL;
    for (uint32_t a = adresse; a < adresse + taille; a += TAILLE_PAGE) pages_retirer_dans(tache_repertoire(), a);
    return 0;
}

/* ---------- Divers ---------- */

static int32_t sys_set_thread_area(uint32_t u_info) {
    if (!memoire_ok(u_info, 16)) return -EFAULT;
    uint32_t *d = (uint32_t *)u_info;          /* entry_number, base_addr, limit, flags */
    if (d[0] == 0xFFFFFFFFu) d[0] = GDT_ENTREE_TLS;
    if (d[0] != GDT_ENTREE_TLS) return -EINVAL;
    struct processus_info *p = tache_processus();
    p->tls_base = d[1];
    p->tls_limite = d[2];
    gdt_tls(p->tls_base, p->tls_limite);
    return 0;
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

/* Horloges "REALTIME" : heure reelle ; les autres : temps depuis le demarrage */
static int32_t sys_clock_gettime(int horloge, uint32_t ts, int en_64bits) {
    if (!memoire_ok(ts, en_64bits ? 16 : 8)) return -EFAULT;
    uint32_t t = horloge_ticks();
    int reelle = horloge == 0 || horloge == 5 || horloge == 8 || horloge == 11;  /* REALTIME, _COARSE, _ALARM, TAI */
    uint32_t sec = reelle ? temps_unix() : t / 100;
    if (en_64bits) {
        ((int64_t *)ts)[0] = sec;
        ((int64_t *)ts)[1] = (int64_t)(t % 100) * 10000000;
    } else {
        ((int32_t *)ts)[0] = (int32_t)sec;
        ((int32_t *)ts)[1] = (int32_t)(t % 100) * 10000000;
    }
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

static int32_t sys_getcwd(uint32_t tampon, uint32_t taille) {
    if (taille < 2) return -EINVAL;
    if (!memoire_ok(tampon, 2)) return -EFAULT;
    copier_chaine((char *)tampon, "/");
    return 2;
}

static int32_t sys_nanosleep(uint32_t demande) {
    if (!memoire_ok(demande, 8)) return -EFAULT;
    int32_t *ts = (int32_t *)demande;
    if (ts[0] < 0 || ts[1] < 0 || ts[1] >= 1000000000) return -EINVAL;
    tache_dormir((uint32_t)ts[0] * 1000 + (uint32_t)ts[1] / 1000000);
    return 0;
}

/* ---------- Processus : fork, execve, waitpid ---------- */

static int32_t sys_fork(struct registres *r, uint32_t drapeaux, uint32_t parent_tid, uint32_t enfant_tid) {
    if (drapeaux & CLONE_VM) return -ENOSYS;  /* threads : plus tard */
    int pid = tache_fork(r);
    if (pid < 0) return -EAGAIN;
    if ((drapeaux & CLONE_PARENT_SETTID) && memoire_ok(parent_tid, 4)) *(uint32_t *)parent_tid = (uint32_t)pid;
    if (drapeaux & CLONE_CHILD_SETTID) {        /* ecrire le tid dans la memoire de l'enfant */
        uint32_t *rep = tache_repertoire_de((uint32_t)pid);
        uint32_t phys = rep ? pages_traduire_dans(rep, enfant_tid) : 0;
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
    char *zone = kmalloc(EXEC_OCTETS + 2 * EXEC_ARGS * sizeof(char *));
    if (!zone) return -ENOMEM;
    char **argv = (char **)(zone + EXEC_OCTETS), **envp = argv + EXEC_ARGS;
    uint32_t utilise = 0;
    int e = chaine_utilisateur(chemin_u, zone, 256);
    char *chemin = zone;
    if (e == 0) { while (zone[utilise]) utilise++; utilise++; }
    if (e == 0) e = copier_tableau(argv_u, argv, zone, &utilise);
    if (e >= 0) e = copier_tableau(envp_u, envp, zone, &utilise);
    if (e < 0) { kfree(zone); return e; }

    struct chargement c;
    e = processus_charger(chemin, argv, envp, &c);
    if (e < 0) {
        kfree(zone);
        return e == -1 ? -ENOENT : e == -4 ? -ENOMEM : -ENOEXEC;
    }
    tache_remplacer(chemin, &c, r);            /* plus de retour vers l'ancien programme */
    kfree(zone);
    return 0;
}

static int32_t sys_wait(int pid, uint32_t statut, int options) {
    if (statut && !memoire_ok(statut, 4)) return -EFAULT;
    int code = 0;
    int res = tache_attendre_enfant(pid > 0 ? pid : -1, &code, options & WNOHANG);
    if (res == -10) return -ECHILD;
    if (res > 0 && statut)                     /* code 139 = arrete par une faute (SIGSEGV) */
        *(uint32_t *)statut = code == 139 ? 11u : ((uint32_t)code & 0xFF) << 8;
    return res;
}

/* clock_nanosleep : relatif, ou absolu (TIMER_ABSTIME) par rapport a l'horloge du noyau */
static int32_t sys_clock_nanosleep(int drapeaux, uint32_t demande, int en_64bits) {
    if (!memoire_ok(demande, en_64bits ? 16 : 8)) return -EFAULT;
    int64_t sec  = en_64bits ? ((int64_t *)demande)[0] : ((int32_t *)demande)[0];
    int64_t nsec = en_64bits ? ((int64_t *)demande)[1] : ((int32_t *)demande)[1];
    if (sec < 0 || nsec < 0 || nsec >= 1000000000) return -EINVAL;
    uint32_t ms = (uint32_t)sec * 1000 + (uint32_t)nsec / 1000000;
    if (drapeaux & 1) {
        uint32_t maintenant = horloge_ticks() * 10;
        ms = ms > maintenant ? ms - maintenant : 0;
    }
    tache_dormir(ms);
    return 0;
}

uint32_t appel_systeme(struct registres *r) {
    if (!tache_processus()) { r->eax = (uint32_t)-ENOSYS; return (uint32_t)r; }
    int32_t res;
    uint32_t b = r->ebx, c = r->ecx, d = r->edx, s = r->esi, di = r->edi;
    switch (r->eax) {
    case SYS_EXIT:
    case SYS_EXIT_GROUP:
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
    case SYS_CLONE:         res = sys_fork(r, b, d, di); break;
    case SYS_WAITPID:       res = sys_wait((int)b, c, (int)d); break;
    case SYS_WAIT4:         res = sys_wait((int)b, c, (int)d); break;
    case SYS_GETPPID:       res = (int32_t)tache_parent(); break;

    case SYS_READ:          res = sys_read((int)b, c, d); break;
    case SYS_WRITE:         res = sys_write((int)b, c, d); break;
    case SYS_WRITEV:        res = sys_writev((int)b, c, (int)d); break;
    case SYS_OPEN:          res = ouvrir(AT_FDCWD, b, (int)c); break;
    case SYS_OPENAT:        res = ouvrir((int)b, c, (int)d); break;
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
    case SYS_MKDIR:         res = sys_mkdir(AT_FDCWD, b); break;
    case SYS_MKDIRAT:       res = sys_mkdir((int)b, c); break;
    case SYS_RENAME:        res = sys_rename(AT_FDCWD, b, AT_FDCWD, c); break;
    case SYS_RENAMEAT:
    case SYS_RENAMEAT2:     res = sys_rename((int)b, c, (int)d, s); break;
    case SYS_GETDENTS64:    res = sys_getdents64((int)b, c, d); break;
    case SYS_FTRUNCATE:
    case SYS_FTRUNCATE64: {
        struct fd_ouvert *o = descripteur((int)b);
        if (!o || b < 3 || (o->drapeaux & O_ACCMODE) == 0) { res = -EBADF; break; }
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
    case SYS_FSYNC:
    case SYS_FDATASYNC:     res = descripteur((int)b) ? 0 : -EBADF; break;   /* deja ecrit sur le disque */
    case SYS_TIME:
        res = (int32_t)temps_unix();
        if (b && memoire_ok(b, 4)) *(uint32_t *)b = (uint32_t)res;
        break;
    case SYS_GETTIMEOFDAY:
        if (b && !memoire_ok(b, 8)) { res = -EFAULT; break; }
        if (b) { ((uint32_t *)b)[0] = temps_unix(); ((uint32_t *)b)[1] = (horloge_ticks() % 100) * 10000; }
        res = 0;
        break;
    case SYS_STAT64:        res = sys_stat64(AT_FDCWD, b, c, 0); break;
    case SYS_FSTATAT64:     res = sys_stat64((int)b, c, d, (int)s); break;
    case SYS_ACCESS: {
        char chemin[256]; struct fichier_info f;
        res = chaine_utilisateur(b, chemin, sizeof chemin);
        if (res == 0) res = fs_chercher(chemin, &f) < 0 ? -ENOENT : 0;
        break;
    }
    case SYS_IOCTL:         res = descripteur((int)b) ? -ENOTTY : -EBADF; break;

    case SYS_BRK:           res = sys_brk(b); break;
    case SYS_MMAP2:         res = sys_mmap2(b, c, (int)s, (int)di); break;
    case SYS_MUNMAP:        res = sys_munmap(b, c); break;
    case SYS_MPROTECT:      res = 0; break;    /* pas de pages en lecture seule pour l'instant */

    case SYS_GETPID:
    case SYS_GETTID:
    case SYS_SET_TID_ADDRESS: res = (int32_t)tache_id(); break;
    case SYS_GETUID: case SYS_GETGID: case SYS_GETEUID: case SYS_GETEGID:
    case SYS_GETUID32: case SYS_GETGID32: case SYS_GETEUID32: case SYS_GETEGID32:
        res = 0; break;                        /* tout le monde est root pour l'instant */
    case SYS_SET_THREAD_AREA: res = sys_set_thread_area(b); break;
    case SYS_UNAME:         res = sys_uname(b); break;
    case SYS_CLOCK_GETTIME: res = sys_clock_gettime((int)b, c, 0); break;
    case SYS_CLOCK_GETTIME64: res = sys_clock_gettime((int)b, c, 1); break;
    case SYS_GETRANDOM:     res = sys_getrandom(b, c); break;
    case SYS_GETCWD:        res = sys_getcwd(b, c); break;
    case SYS_UGETRLIMIT:                       /* limites : pile 256 Ko, le reste illimite */
        if (!memoire_ok(c, 8)) { res = -EFAULT; break; }
        ((uint32_t *)c)[0] = ((uint32_t *)c)[1] = b == 3 ? 256 * 1024 : 0xFFFFFFFFu;
        res = 0;
        break;
    case SYS_NANOSLEEP:     res = sys_nanosleep(b); break;
    case SYS_CLOCK_NANOSLEEP:   res = sys_clock_nanosleep((int)c, d, 0); break;
    case SYS_CLOCK_NANOSLEEP64: res = sys_clock_nanosleep((int)c, d, 1); break;
    case SYS_RT_SIGACTION:
    case SYS_RT_SIGPROCMASK:
    case SYS_SET_ROBUST_LIST: res = 0; break;  /* signaux : plus tard */
    case SYS_READLINK:
    case SYS_READLINKAT:    res = -ENOENT; break;
    case SYS_STATX:                            /* glibc se rabat sur fstatat64 */
    case SYS_PRLIMIT64:
    case SYS_ARCH_PRCTL:
    case SYS_RSEQ:          res = -ENOSYS; break;
    default:
        console_couleur(JAUNE, NOIR);
        kprintf("[lexcore] appel systeme Linux %u pas encore pris en charge\n", r->eax);
        console_couleur(GRIS_CLAIR, NOIR);
        res = -ENOSYS;
        break;
    }
    r->eax = (uint32_t)res;
    return (uint32_t)r;
}
