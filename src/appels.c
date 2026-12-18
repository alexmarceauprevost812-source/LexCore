/* LexCore - appels systeme, numerotes comme Linux i386 */
#include "appels.h"
#include "console.h"
#include "entree.h"
#include "memoire.h"
#include "tache.h"

/* Numeros Linux i386 (arch/x86/entry/syscalls/syscall_32.tbl) */
#define SYS_EXIT          1
#define SYS_READ          3
#define SYS_WRITE         4
#define SYS_GETPID       20
#define SYS_SCHED_YIELD 158
#define SYS_NANOSLEEP   162
#define SYS_EXIT_GROUP  252

/* Codes d'erreur Linux */
#define EBADF   9
#define EFAULT 14
#define EINVAL 22
#define ENOSYS 38

struct timespec_linux { int32_t sec, nsec; };

static int memoire_ok(uint32_t adresse, uint32_t taille) {
    return pages_utilisateur_valide(tache_repertoire(), adresse, taille);
}

static int32_t sys_write(int fd, uint32_t tampon, uint32_t taille) {
    if (fd != 1 && fd != 2) return -EBADF;
    if (taille == 0) return 0;
    if (!memoire_ok(tampon, taille)) return -EFAULT;
    const char *p = (const char *)tampon;
    if (fd == 2) console_couleur(ROUGE_CLAIR, NOIR);
    for (uint32_t i = 0; i < taille; i++) kputc(p[i]);
    if (fd == 2) console_couleur(GRIS_CLAIR, NOIR);
    return (int32_t)taille;
}

static int32_t sys_read(int fd, uint32_t tampon, uint32_t taille) {
    if (fd != 0) return -EBADF;
    if (taille == 0) return 0;
    if (!memoire_ok(tampon, taille)) return -EFAULT;
    char *p = (char *)tampon;
    uint32_t n = 0;
    while (n < taille) {                       /* mode ligne, avec echo, comme un terminal */
        char c = entree_lire();
        if (c == '\b') { if (n) { n--; kputc('\b'); } continue; }
        kputc(c);
        p[n++] = c;
        if (c == '\n') break;
    }
    return (int32_t)n;
}

static int32_t sys_nanosleep(uint32_t demande) {
    if (!memoire_ok(demande, sizeof(struct timespec_linux))) return -EFAULT;
    struct timespec_linux *ts = (struct timespec_linux *)demande;
    if (ts->sec < 0 || ts->nsec < 0 || ts->nsec >= 1000000000) return -EINVAL;
    tache_dormir((uint32_t)ts->sec * 1000 + (uint32_t)ts->nsec / 1000000);
    return 0;
}

uint32_t appel_systeme(struct registres *r) {
    int32_t res;
    switch (r->eax) {
    case SYS_EXIT:
    case SYS_EXIT_GROUP:
        tache_terminer_courante((int)r->ebx);
        return ordonnanceur((uint32_t)r);      /* ne revient jamais a ce programme */
    case SYS_WRITE:       res = sys_write((int)r->ebx, r->ecx, r->edx); break;
    case SYS_READ:        res = sys_read((int)r->ebx, r->ecx, r->edx); break;
    case SYS_GETPID:      res = (int32_t)tache_id(); break;
    case SYS_SCHED_YIELD: r->eax = 0; return ordonnanceur((uint32_t)r);
    case SYS_NANOSLEEP:   res = sys_nanosleep(r->ebx); break;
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
