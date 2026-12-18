/* LexCore - chargeur ELF
 * Lit le fichier, cree un espace memoire neuf, y copie chaque segment PT_LOAD,
 * prepare la pile de demarrage exactement comme Linux (argc, argv, envp, auxv)
 * et lance le processus. Fonctionne pour nos programmes et pour les
 * programmes Linux statiques compiles avec gcc + glibc. */
#include <stdint.h>
#include "processus.h"
#include "memoire.h"
#include "tache.h"
#include "interruptions.h"
#include "portail.h"

#define ELF_MAGIE    0x464C457F                 /* "\x7FELF" */
#define ELF_32BITS   1
#define ELF_PETIT    1
#define ELF_EXEC     2
#define ELF_I386     3
#define PT_LOAD      1
#define PT_PHDR      6

#define PILE_HAUT    ESPACE_UTILISATEUR_FIN     /* 0xC0000000, comme Linux */
#define PILE_PAGES   64                         /* 256 Ko */
#define MMAP_HAUT    0xB0000000u
#define ARGS_MAX     64

/* Vecteur auxiliaire Linux (auxv) */
#define AT_NULL    0
#define AT_PHDR    3
#define AT_PHENT   4
#define AT_PHNUM   5
#define AT_PAGESZ  6
#define AT_ENTRY   9
#define AT_UID    11
#define AT_EUID   12
#define AT_GID    13
#define AT_EGID   14
#define AT_HWCAP  16
#define AT_CLKTCK 17
#define AT_SECURE 23
#define AT_RANDOM 25
#define AT_EXECFN 31

struct elf_entete {
    uint32_t magie;
    uint8_t  classe, ordre, version, abi, pad[8];
    uint16_t type, machine;
    uint32_t version2, entree, ph_pos, sh_pos, drapeaux;
    uint16_t taille_entete, ph_taille, ph_nombre, sh_taille, sh_nombre, sh_noms;
} __attribute__((packed));

struct elf_segment {
    uint32_t type, decalage, virt, phys, taille_fichier, taille_memoire, drapeaux, alignement;
} __attribute__((packed));

/* Ecrit dans l'espace du processus en passant par la carte directe de la RAM */
static void ecrire_dans(uint32_t *rep, uint32_t virt, const void *src, uint32_t n) {
    const uint8_t *s = src;
    while (n) {
        uint32_t dans = virt & 0xFFF, morceau = TAILLE_PAGE - dans;
        if (morceau > n) morceau = n;
        uint8_t *d = PHYS(pages_traduire_dans(rep, virt));
        for (uint32_t i = 0; i < morceau; i++) d[i] = s[i];
        s += morceau; virt += morceau; n -= morceau;
    }
}

int processus_preparer_pages(uint32_t *rep, uint32_t debut, uint32_t fin) {
    for (uint32_t p = debut & ~0xFFFu; p < fin; p += TAILLE_PAGE) {
        if (pages_traduire_dans(rep, p)) continue;     /* deja la (segments voisins) */
        uint32_t phys = pmm_allouer();
        if (!phys) return -1;
        uint32_t *z = PHYS(phys);
        for (int i = 0; i < 1024; i++) z[i] = 0;        /* le .bss doit etre a zero */
        if (pages_associer_dans(rep, p, phys, PAGE_ECRITURE | PAGE_UTILISATEUR) < 0) {
            pmm_liberer(phys);
            return -1;
        }
    }
    return 0;
}

static uint32_t hasard = 0x2545F491;
static uint32_t aleatoire(void) {
    hasard ^= hasard << 13; hasard ^= hasard >> 17; hasard ^= hasard << 5;
    return hasard ^ horloge_ticks();
}

/* Charge un ELF dans un espace memoire neuf et prepare la pile de demarrage.
 * argv/envp : tableaux de chaines du noyau termines par 0 (envp peut etre 0). */
int processus_charger(const char *chemin, char *const argv[], char *const envp[],
                      struct chargement *res) {
    struct fichier_info f;
    if (fs_chercher(chemin, &f) < 0 || f.dossier) return -1;
    if (f.taille < sizeof(struct elf_entete)) return -2;

    uint8_t *image = kmalloc(f.taille);
    if (!image) return -4;
    if (fs_lire(&f, 0, image, f.taille) != (int)f.taille) { kfree(image); return -1; }

    /* Le Portail : un .exe Windows part vers le monde Windows */
    if (portail_est_windows(image, f.taille)) {
        int r = portail_charger(chemin, image, f.taille, argv, res);
        kfree(image);
        return r;
    }

    struct elf_entete *e = (struct elf_entete *)image;
    if (e->magie != ELF_MAGIE || e->classe != ELF_32BITS || e->ordre != ELF_PETIT ||
        e->type != ELF_EXEC || e->machine != ELF_I386 || e->ph_taille != sizeof(struct elf_segment) ||
        e->ph_pos + (uint32_t)e->ph_nombre * sizeof(struct elf_segment) > f.taille) {
        kfree(image);
        return -2;
    }

    uint32_t *rep = pages_creer_espace();
    if (!rep) { kfree(image); return -4; }

    int erreur = 0;
    uint32_t fin_programme = 0, adresse_phdr = 0;
    struct elf_segment *seg = (struct elf_segment *)(image + e->ph_pos);
    for (int i = 0; i < e->ph_nombre && !erreur; i++, seg++) {
        if (seg->type == PT_PHDR) adresse_phdr = seg->virt;
        if (seg->type != PT_LOAD || seg->taille_memoire == 0) continue;
        uint32_t fin = seg->virt + seg->taille_memoire;
        if (seg->virt < ESPACE_UTILISATEUR_DEBUT || fin > MMAP_HAUT ||
            fin < seg->virt || seg->taille_fichier > seg->taille_memoire ||
            seg->decalage + seg->taille_fichier > f.taille) { erreur = -3; break; }
        if (processus_preparer_pages(rep, seg->virt, fin) < 0) { erreur = -4; break; }
        ecrire_dans(rep, seg->virt, image + seg->decalage, seg->taille_fichier);
        if (fin > fin_programme) fin_programme = fin;
        if (!adresse_phdr && seg->decalage <= e->ph_pos && e->ph_pos < seg->decalage + seg->taille_fichier)
            adresse_phdr = seg->virt + (e->ph_pos - seg->decalage);
    }
    if (!erreur && (e->entree < ESPACE_UTILISATEUR_DEBUT || !pages_traduire_dans(rep, e->entree)))
        erreur = -3;
    if (!erreur && processus_preparer_pages(rep, PILE_HAUT - PILE_PAGES * TAILLE_PAGE, PILE_HAUT) < 0)
        erreur = -4;

    /* Pile de demarrage Linux, du haut vers le bas :
     *   16 octets aleatoires, chaines d'argv et d'envp, puis
     *   argc, argv[0..n-1], NULL, envp[0..m-1], NULL, paires auxv, AT_NULL */
    uint32_t esp = 0;
    if (!erreur) {
        uint32_t alea[4] = { aleatoire(), aleatoire(), aleatoire(), aleatoire() };
        uint32_t haut = PILE_HAUT - 16;
        ecrire_dans(rep, haut, alea, sizeof alea);
        uint32_t adr_alea = haut;

        uint32_t nb_arg = 0, nb_env = 0;
        while (argv && argv[nb_arg] && nb_arg < ARGS_MAX) nb_arg++;
        while (envp && envp[nb_env] && nb_env < ARGS_MAX) nb_env++;

        uint32_t ptr_arg[ARGS_MAX], ptr_env[ARGS_MAX];
        for (uint32_t i = 0; i < nb_arg; i++) {
            uint32_t n = 0; while (argv[i][n]) n++;
            haut -= n + 1; ecrire_dans(rep, haut, argv[i], n + 1); ptr_arg[i] = haut;
        }
        for (uint32_t i = 0; i < nb_env; i++) {
            uint32_t n = 0; while (envp[i][n]) n++;
            haut -= n + 1; ecrire_dans(rep, haut, envp[i], n + 1); ptr_env[i] = haut;
        }
        uint32_t n = 0; while (chemin[n]) n++;
        haut -= n + 1; ecrire_dans(rep, haut, chemin, n + 1);
        uint32_t adr_chemin = haut;

        uint32_t auxv[] = {
            AT_PHDR,   adresse_phdr,
            AT_PHENT,  sizeof(struct elf_segment),
            AT_PHNUM,  e->ph_nombre,
            AT_PAGESZ, TAILLE_PAGE,
            AT_ENTRY,  e->entree,
            AT_UID, 0, AT_EUID, 0, AT_GID, 0, AT_EGID, 0,
            AT_HWCAP,  0,
            AT_CLKTCK, 100,
            AT_SECURE, 0,
            AT_RANDOM, adr_alea,
            AT_EXECFN, adr_chemin,
            AT_NULL,   0
        };
        uint32_t mots = 1 + nb_arg + 1 + nb_env + 1;
        esp = (haut - sizeof auxv - mots * 4) & ~0xFu;   /* alignee sur 16 octets */
        uint32_t pos = esp;
        ecrire_dans(rep, pos, &nb_arg, 4); pos += 4;
        ecrire_dans(rep, pos, ptr_arg, nb_arg * 4); pos += nb_arg * 4;
        uint32_t zero = 0;
        ecrire_dans(rep, pos, &zero, 4); pos += 4;
        ecrire_dans(rep, pos, ptr_env, nb_env * 4); pos += nb_env * 4;
        ecrire_dans(rep, pos, &zero, 4); pos += 4;
        ecrire_dans(rep, pos, auxv, sizeof auxv);
    }

    res->entree = e->entree;
    kfree(image);
    if (erreur) { pages_detruire_espace(rep); return erreur; }

    res->repertoire = rep;
    res->monde = MONDE_LINUX;
    res->ligne_commande = 0;
    res->pile = esp;
    res->brk = (fin_programme + TAILLE_PAGE - 1) & ~(TAILLE_PAGE - 1);
    return 0;
}

void processus_reinitialiser_memoire(struct processus_info *proc, uint32_t brk) {
    proc->brk_debut = proc->brk_actuel = brk;
    proc->mmap_bas = MMAP_HAUT;
    proc->tls_base = proc->tls_limite = 0;
}

int processus_lancer(const char *chemin, char *const argv[]) {
    char *argv_defaut[] = { (char *)chemin, 0 };
    char *envp[] = { "PATH=/bin", "HOME=/", "TERM=linux", "LANG=fr_CA.UTF-8", 0 };
    struct chargement c;
    int e = processus_charger(chemin, argv && argv[0] ? argv : argv_defaut, envp, &c);
    if (e < 0) return e;

    struct processus_info *proc = kmalloc(sizeof *proc);
    if (!proc) { pages_detruire_espace(c.repertoire); return -4; }
    uint8_t *z = (uint8_t *)proc;
    for (uint32_t i = 0; i < sizeof *proc; i++) z[i] = 0;
    struct objet *console = objet_nouveau(OBJ_CONSOLE, 2);   /* 0, 1, 2 = la console */
    if (!console) { pages_detruire_espace(c.repertoire); kfree(proc); return -4; }
    for (int i = 0; i < 3; i++) proc->fds[i] = i ? objet_prendre(console) : console;
    proc->cwd[0] = '/';
    processus_reinitialiser_memoire(proc, c.brk);
    proc->monde = c.monde;
    proc->ligne_commande = c.ligne_commande;

    proc->pgid = proc->sid = tache_prochain_id();     /* chef de son groupe et de sa session */
    int id = tache_creer_utilisateur(chemin, c.repertoire, c.entree, c.pile, proc);
    if (id < 0) { pages_detruire_espace(c.repertoire); descripteurs_fermer(proc, 0); kfree(proc); return -4; }
    return id;
}

const char *processus_erreur(int code) {
    switch (code) {
    case -1: return "fichier introuvable";
    case -2: return "format inconnu (ni ELF i386, ni .exe Windows 32 bits)";
    case -3: return "adresses interdites dans le programme";
    case -4: return "plus assez de memoire";
    case -5: return "fonction Windows pas encore recreee par LexCore";
    default: return "erreur inconnue";
    }
}
