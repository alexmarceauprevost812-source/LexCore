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

/* Numeros Linux i386 (arch/x86/entry/syscalls/syscall_32.tbl) */
enum {
    SYS_EXIT = 1, SYS_READ = 3, SYS_WRITE = 4, SYS_OPEN = 5, SYS_CLOSE = 6,
    SYS_LSEEK = 19, SYS_GETPID = 20, SYS_GETUID = 24, SYS_ACCESS = 33, SYS_BRK = 45,
    SYS_GETGID = 47, SYS_GETEUID = 49, SYS_GETEGID = 50, SYS_IOCTL = 54,
    SYS_READLINK = 85, SYS_MUNMAP = 91, SYS_UNAME = 122, SYS_MPROTECT = 125,
    SYS_LLSEEK = 140, SYS_WRITEV = 146, SYS_SCHED_YIELD = 158, SYS_NANOSLEEP = 162,
    SYS_RT_SIGACTION = 174, SYS_RT_SIGPROCMASK = 175, SYS_GETCWD = 183,
    SYS_UGETRLIMIT = 191, SYS_MMAP2 = 192, SYS_STAT64 = 195, SYS_FSTAT64 = 197,
    SYS_GETUID32 = 199, SYS_GETGID32 = 200, SYS_GETEUID32 = 201, SYS_GETEGID32 = 202,
    SYS_GETTID = 224, SYS_SET_THREAD_AREA = 243, SYS_EXIT_GROUP = 252,
    SYS_SET_TID_ADDRESS = 258, SYS_CLOCK_GETTIME = 265, SYS_OPENAT = 295,
    SYS_FSTATAT64 = 300, SYS_READLINKAT = 305, SYS_SET_ROBUST_LIST = 311,
    SYS_PRLIMIT64 = 340, SYS_GETRANDOM = 355, SYS_STATX = 383, SYS_ARCH_PRCTL = 384,
    SYS_RSEQ = 386, SYS_CLOCK_GETTIME64 = 403,
};

/* Codes d'erreur Linux */
enum { ENOENT = 2, EBADF = 9, ENOMEM = 12, EFAULT = 14, ENOTDIR = 20, EISDIR = 21,
       EINVAL = 22, EMFILE = 24, ENOTTY = 25, EROFS = 30, ESPIPE = 29, ENOSYS = 38 };

#define AT_FDCWD        -100
#define AT_EMPTY_PATH   0x1000
#define O_ACCMODE       3
#define O_DIRECTORY     0200000
#define MAP_PRIVATE     0x02
#define MAP_FIXED       0x10
#define MAP_ANONYMOUS   0x20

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
    if (fd != 1 && fd != 2) return descripteur(fd) ? -EROFS : -EBADF;
    if (!memoire_ok(tampon, taille)) return -EFAULT;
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
    if (d->fichier.dossier) return -EISDIR;
    int n = fs_lire(&d->fichier, d->position, (void *)tampon, taille);
    if (n < 0) return -EFAULT;
    d->position += (uint32_t)n;
    return n;
}

static int32_t ouvrir(int dossier_fd, uint32_t chemin_u, int drapeaux) {
    char chemin[256];
    int e = chaine_utilisateur(chemin_u, chemin, sizeof chemin);
    if (e < 0) return e;
    if (chemin[0] != '/' && dossier_fd != AT_FDCWD) return -EINVAL;   /* repertoire courant = / */
    if ((drapeaux & O_ACCMODE) != 0) return -EROFS;                   /* ext2 en lecture seule */

    struct fichier_info f;
    if (fs_chercher(chemin, &f) < 0) return -ENOENT;
    if ((drapeaux & O_DIRECTORY) && !f.dossier) return -ENOTDIR;

    struct processus_info *p = tache_processus();
    for (int fd = 3; fd < FD_MAX; fd++) {
        if (p->fds[fd].utilise) continue;
        p->fds[fd].utilise = 1;
        p->fds[fd].fichier = f;
        p->fds[fd].position = 0;
        return fd;
    }
    return -EMFILE;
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

static int32_t sys_clock_gettime(uint32_t ts, int en_64bits) {
    if (!memoire_ok(ts, en_64bits ? 16 : 8)) return -EFAULT;
    uint32_t t = horloge_ticks();
    if (en_64bits) {
        ((int64_t *)ts)[0] = t / 100;
        ((int64_t *)ts)[1] = (int64_t)(t % 100) * 10000000;
    } else {
        ((int32_t *)ts)[0] = (int32_t)(t / 100);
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
    case SYS_CLOCK_GETTIME: res = sys_clock_gettime(c, 0); break;
    case SYS_CLOCK_GETTIME64: res = sys_clock_gettime(c, 1); break;
    case SYS_GETRANDOM:     res = sys_getrandom(b, c); break;
    case SYS_GETCWD:        res = sys_getcwd(b, c); break;
    case SYS_UGETRLIMIT:                       /* limites : pile 256 Ko, le reste illimite */
        if (!memoire_ok(c, 8)) { res = -EFAULT; break; }
        ((uint32_t *)c)[0] = ((uint32_t *)c)[1] = b == 3 ? 256 * 1024 : 0xFFFFFFFFu;
        res = 0;
        break;
    case SYS_NANOSLEEP:     res = sys_nanosleep(b); break;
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
