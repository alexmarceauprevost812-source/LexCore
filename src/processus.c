/* LexCore - chargeur ELF
 * Lit le fichier, cree un espace memoire neuf, y copie chaque segment PT_LOAD,
 * prepare une pile a la facon Linux (argc, argv, envp, auxv) et lance le processus. */
#include <stdint.h>
#include "processus.h"
#include "fichiers.h"
#include "memoire.h"
#include "tache.h"

#define ELF_MAGIE    0x464C457F                 /* "\x7FELF" */
#define ELF_32BITS   1
#define ELF_PETIT    1
#define ELF_EXEC     2
#define ELF_I386     3
#define PT_LOAD      1

#define PILE_HAUT    0xC0000000u
#define PILE_PAGES   16                         /* 64 Ko */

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

/* Ecrit dans l'espace du processus en passant par l'adresse physique
 * (toute la RAM est associee a l'identique dans le noyau). */
static void ecrire_dans(uint32_t *rep, uint32_t virt, const void *src, uint32_t n) {
    const uint8_t *s = src;
    for (uint32_t i = 0; i < n; i++)
        *(uint8_t *)pages_traduire_dans(rep, virt + i) = s[i];
}

static int preparer_pages(uint32_t *rep, uint32_t debut, uint32_t fin) {
    for (uint32_t p = debut & ~0xFFFu; p < fin; p += TAILLE_PAGE) {
        if (pages_traduire_dans(rep, p)) continue;     /* deja la (segments voisins) */
        uint32_t phys = pmm_allouer();
        if (!phys) return -1;
        uint32_t *z = (uint32_t *)phys;
        for (int i = 0; i < 1024; i++) z[i] = 0;        /* le .bss doit etre a zero */
        if (pages_associer_dans(rep, p, phys, PAGE_ECRITURE | PAGE_UTILISATEUR) < 0) {
            pmm_liberer(phys);
            return -1;
        }
    }
    return 0;
}

int processus_lancer(const char *chemin) {
    struct fichier_info f;
    if (fs_chercher(chemin, &f) < 0 || f.dossier) return -1;
    if (f.taille < sizeof(struct elf_entete)) return -2;

    uint8_t *image = kmalloc(f.taille);
    if (!image) return -4;
    if (fs_lire(&f, 0, image, f.taille) != (int)f.taille) { kfree(image); return -1; }

    struct elf_entete *e = (struct elf_entete *)image;
    if (e->magie != ELF_MAGIE || e->classe != ELF_32BITS || e->ordre != ELF_PETIT ||
        e->type != ELF_EXEC || e->machine != ELF_I386 ||
        e->ph_pos + (uint32_t)e->ph_nombre * sizeof(struct elf_segment) > f.taille) {
        kfree(image);
        return -2;
    }

    uint32_t *rep = pages_creer_espace();
    if (!rep) { kfree(image); return -4; }
    int erreur = 0;

    struct elf_segment *seg = (struct elf_segment *)(image + e->ph_pos);
    for (int i = 0; i < e->ph_nombre && !erreur; i++, seg++) {
        if (seg->type != PT_LOAD || seg->taille_memoire == 0) continue;
        uint32_t fin = seg->virt + seg->taille_memoire;
        if (seg->virt < ESPACE_UTILISATEUR_DEBUT || fin > PILE_HAUT - PILE_PAGES * TAILLE_PAGE ||
            fin < seg->virt || seg->taille_fichier > seg->taille_memoire ||
            seg->decalage + seg->taille_fichier > f.taille) { erreur = -3; break; }
        if (preparer_pages(rep, seg->virt, fin) < 0) { erreur = -4; break; }
        ecrire_dans(rep, seg->virt, image + seg->decalage, seg->taille_fichier);
    }
    if (!erreur && (e->entree < ESPACE_UTILISATEUR_DEBUT || !pages_traduire_dans(rep, e->entree)))
        erreur = -3;

    /* Pile : argc, argv[0], argv[1]=NULL, envp[0]=NULL, auxv AT_NULL */
    uint32_t esp = PILE_HAUT - 64;
    if (!erreur && preparer_pages(rep, PILE_HAUT - PILE_PAGES * TAILLE_PAGE, PILE_HAUT) < 0) erreur = -4;
    if (!erreur) {
        char nom[32];
        int n = 0;
        while (chemin[n] && n < 31) { nom[n] = chemin[n]; n++; }
        nom[n] = 0;
        uint32_t adr_nom = PILE_HAUT - 32;
        ecrire_dans(rep, adr_nom, nom, (uint32_t)n + 1);
        uint32_t pile[6] = { 1, adr_nom, 0, 0, 0, 0 };
        ecrire_dans(rep, esp, pile, sizeof pile);
    }

    uint32_t entree = e->entree;
    kfree(image);
    if (erreur) { pages_detruire_espace(rep); return erreur; }

    int id = tache_creer_utilisateur(chemin, rep, entree, esp);
    if (id < 0) { pages_detruire_espace(rep); return -4; }
    return id;
}

const char *processus_erreur(int code) {
    switch (code) {
    case -1: return "fichier introuvable";
    case -2: return "pas un programme ELF i386";
    case -3: return "adresses interdites dans le programme";
    case -4: return "plus assez de memoire";
    default: return "erreur inconnue";
    }
}
