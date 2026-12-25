/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - pagination x86 (2 niveaux, pages de 4 Ko)
 * Voir le plan de l'espace virtuel dans memoire.h.
 * Les repertoires et tables sont designes par leur adresse PHYSIQUE ;
 * le noyau les lit et les ecrit au travers de la carte directe (PHYS). */
#include "memoire.h"
#include "console.h"
#include "io.h"

static uint32_t *noyau_rep;            /* adresse physique */

/* La RAM est visible a partir de 0xC0000000 des le demarrage (boot.S) */
static uint32_t *acces(uint32_t phys) { return (uint32_t *)PHYS(phys); }

static uint32_t page_vide(void) {
    uint32_t phys = pmm_allouer();
    if (!phys) return 0;
    uint32_t *p = acces(phys);
    for (int i = 0; i < 1024; i++) p[i] = 0;
    return phys;
}

static uint32_t rep_actif(void) {
    uint32_t cr3;
    __asm__ volatile ("mov %%cr3, %0" : "=r"(cr3));
    return cr3;
}

int pages_associer_dans(uint32_t *rep_phys, uint32_t virt, uint32_t phys, uint32_t drapeaux) {
    uint32_t *rep = acces((uint32_t)rep_phys);
    uint32_t ir = virt >> 22, it = (virt >> 12) & 0x3FF;
    if (!(rep[ir] & PAGE_PRESENTE)) {
        uint32_t table = page_vide();
        if (!table) return -1;
        rep[ir] = table | PAGE_PRESENTE | PAGE_ECRITURE;
    }
    rep[ir] |= drapeaux & PAGE_UTILISATEUR;
    uint32_t *table = acces(rep[ir] & ~0xFFFu);
    table[it] = (phys & ~0xFFFu) | (drapeaux & 0xFFF) | PAGE_PRESENTE;
    if (rep_actif() == (uint32_t)rep_phys)
        __asm__ volatile ("invlpg (%0)" : : "r"(virt) : "memory");
    return 0;
}

int pages_associer(uint32_t virt, uint32_t phys, uint32_t drapeaux) {
    return pages_associer_dans(noyau_rep, virt, phys, drapeaux);
}

/* L'entree de table d'une adresse (0 si sa table n'existe pas) */
static uint32_t *entree(uint32_t *rep_phys, uint32_t virt) {
    uint32_t pde = acces((uint32_t)rep_phys)[virt >> 22];
    if (!(pde & PAGE_PRESENTE)) return 0;
    return &acces(pde & ~0xFFFu)[(virt >> 12) & 0x3FF];
}

int pages_reserver_dans(uint32_t *rep_phys, uint32_t virt) {
    uint32_t *pte = entree(rep_phys, virt);
    if (!pte) {                                /* creer la table, sans page dedans */
        uint32_t *rep = acces((uint32_t)rep_phys);
        uint32_t table = page_vide();
        if (!table) return -1;
        rep[virt >> 22] = table | PAGE_PRESENTE | PAGE_ECRITURE | PAGE_UTILISATEUR;
        pte = entree(rep_phys, virt);
    }
    if (!*pte) *pte = PAGE_RESERVEE;
    return 0;
}

int pages_occupee_dans(uint32_t *rep_phys, uint32_t virt) {
    uint32_t *pte = entree(rep_phys, virt);
    return pte && *pte;
}

int pages_remplir(uint32_t *rep_phys, uint32_t virt) {
    uint32_t f = irq_couper();
    uint32_t *pte = entree(rep_phys, virt);
    int r = 0;
    if (pte && *pte == PAGE_RESERVEE) {
        uint32_t phys = page_vide();           /* une page neuve, a zero */
        if (!phys) r = -1;
        else { *pte = 0; r = pages_associer_dans(rep_phys, virt & ~0xFFFu, phys, PAGE_ECRITURE | PAGE_UTILISATEUR) < 0 ? -1 : 1; }
    }
    irq_restaurer(f);
    return r;
}

/* Retire une page d'un programme et rend la page physique */
void pages_retirer_dans(uint32_t *rep_phys, uint32_t virt) {
    uint32_t *rep = acces((uint32_t)rep_phys);
    uint32_t pde = rep[virt >> 22];
    if (!(pde & PAGE_PRESENTE)) return;
    uint32_t *table = acces(pde & ~0xFFFu);
    uint32_t *pte = &table[(virt >> 12) & 0x3FF];
    if (*pte == PAGE_RESERVEE) { *pte = 0; return; }
    if (!(*pte & PAGE_PRESENTE)) return;
    pmm_liberer(*pte & ~0xFFFu);
    *pte = 0;
    if (rep_actif() == (uint32_t)rep_phys) __asm__ volatile ("invlpg (%0)" : : "r"(virt) : "memory");
}

uint32_t pages_traduire_dans(uint32_t *rep_phys, uint32_t virt) {
    uint32_t pde = acces((uint32_t)rep_phys)[virt >> 22];
    if (!(pde & PAGE_PRESENTE)) return 0;
    uint32_t pte = acces(pde & ~0xFFFu)[(virt >> 12) & 0x3FF];
    if (!(pte & PAGE_PRESENTE)) return 0;
    return (pte & ~0xFFFu) | (virt & 0xFFF);
}

uint32_t pages_traduire(uint32_t virt) { return pages_traduire_dans(noyau_rep, virt); }

static uint32_t mmio_suivant = MMIO_DEBUT;

volatile void *pages_mmio(uint32_t phys, uint32_t taille) {
    uint32_t debut = phys & ~0xFFFu, fin = (phys + taille + 0xFFF) & ~0xFFFu;
    if (fin <= debut || mmio_suivant + (fin - debut) > MMIO_FIN) return 0;
    uint32_t virt = mmio_suivant;
    for (uint32_t a = debut; a < fin; a += TAILLE_PAGE)
        if (pages_associer(virt + (a - debut), a, PAGE_ECRITURE | PAGE_SANS_CACHE) < 0) return 0;
    mmio_suivant += fin - debut;
    return (volatile void *)(virt + (phys & 0xFFF));
}

/* Une seule page, qu'on promene : pour lire l'image du disque en memoire quand le chargeur
 * l'a mise plus haut que la carte directe. L'appelant coupe les interruptions. */
void *pages_fenetre(uint32_t phys) {
    static uint32_t virt;
    if (!virt) { virt = mmio_suivant; mmio_suivant += TAILLE_PAGE; }
    pages_associer(virt, phys & ~0xFFFu, PAGE_ECRITURE);
    __asm__ volatile ("invlpg (%0)" : : "r"(virt) : "memory");
    return (void *)virt;
}

/* Pages d'un programme associees ou promises (pour RLIMIT_AS) : on parcourt
 * seulement les tables qui existent sous 0xC0000000 */
uint32_t pages_comptees(uint32_t *rep_phys) {
    uint32_t *rep = acces((uint32_t)rep_phys), n = 0;
    for (uint32_t i = 0; i < PDE_UTILISATEUR_FIN; i++) {
        if (!(rep[i] & PAGE_PRESENTE)) continue;
        uint32_t *table = acces(rep[i] & ~0xFFFu);
        for (int j = 0; j < 1024; j++) if (table[j]) n++;
    }
    return n;
}

uint32_t *pages_noyau(void) { return noyau_rep; }

uint32_t *pages_creer_espace(void) {
    uint32_t phys = page_vide();
    if (!phys) return 0;
    uint32_t *rep = acces(phys), *noyau = acces((uint32_t)noyau_rep);
    for (uint32_t i = 0; i < 1024; i++)        /* partie noyau partagee ; partie programme vide */
        if (i >= PDE_UTILISATEUR_FIN) rep[i] = noyau[i];
    return (uint32_t *)phys;
}

/* Copie complete de la partie programme d'un espace memoire (pour fork) */
uint32_t *pages_copier_espace(uint32_t *source_phys) {
    uint32_t *copie = pages_creer_espace();
    if (!copie) return 0;
    uint32_t *src = acces((uint32_t)source_phys);
    for (uint32_t i = PDE_UTILISATEUR_DEBUT; i < PDE_UTILISATEUR_FIN; i++) {
        if (!(src[i] & PAGE_PRESENTE)) continue;
        uint32_t *table = acces(src[i] & ~0xFFFu);
        for (uint32_t j = 0; j < 1024; j++) {
            if (table[j] == PAGE_RESERVEE) {   /* promesse : l'enfant a la meme */
                if (pages_reserver_dans(copie, (i << 22) | (j << 12)) < 0) { pages_detruire_espace(copie); return 0; }
                continue;
            }
            if (!(table[j] & PAGE_PRESENTE)) continue;
            if (table[j] & PAGE_PARTAGEE) {    /* MAP_SHARED : la meme page des deux cotes */
                uint32_t meme = table[j] & ~0xFFFu;
                if (pages_associer_dans(copie, (i << 22) | (j << 12), meme, table[j] & 0xFFF) < 0) {
                    pages_detruire_espace(copie);
                    return 0;
                }
                pmm_prendre(meme);
                continue;
            }
            uint32_t phys = pmm_allouer();
            if (!phys) { pages_detruire_espace(copie); return 0; }
            uint32_t *de = acces(table[j] & ~0xFFFu), *vers = acces(phys);
            for (int k = 0; k < 1024; k++) vers[k] = de[k];
            if (pages_associer_dans(copie, (i << 22) | (j << 12), phys, table[j] & 0xFFF) < 0) {
                pmm_liberer(phys);
                pages_detruire_espace(copie);
                return 0;
            }
        }
    }
    return copie;
}

void pages_detruire_espace(uint32_t *rep_phys) {
    uint32_t *rep = acces((uint32_t)rep_phys);
    for (uint32_t i = PDE_UTILISATEUR_DEBUT; i < PDE_UTILISATEUR_FIN; i++) {
        if (!(rep[i] & PAGE_PRESENTE)) continue;
        uint32_t *table = acces(rep[i] & ~0xFFFu);
        for (int j = 0; j < 1024; j++)
            if (table[j] & PAGE_PRESENTE) pmm_liberer(table[j] & ~0xFFFu);
        pmm_liberer(rep[i] & ~0xFFFu);
    }
    pmm_liberer((uint32_t)rep_phys);
}

void pages_retirer_partagees(uint32_t *rep_phys) {
    uint32_t *rep = acces((uint32_t)rep_phys);
    for (uint32_t i = PDE_UTILISATEUR_DEBUT; i < PDE_UTILISATEUR_FIN; i++) {
        if (!(rep[i] & PAGE_PRESENTE)) continue;
        uint32_t *table = acces(rep[i] & ~0xFFFu);
        for (uint32_t j = 0; j < 1024; j++)
            if ((table[j] & PAGE_PRESENTE) && (table[j] & PAGE_PARTAGEE))
                pages_retirer_dans(rep_phys, (i << 22) | (j << 12));
    }
}

void pages_activer(uint32_t *rep) {
    if (rep_actif() != (uint32_t)rep) __asm__ volatile ("mov %0, %%cr3" : : "r"(rep) : "memory");
}

/* Le noyau peut-il LIRE cette memoire du programme ? Une page promise par mmap est creee ici. */
int pages_utilisateur_lisible(uint32_t *rep, uint32_t debut, uint32_t taille) {
    if (debut < ESPACE_UTILISATEUR_DEBUT || debut + taille < debut || debut + taille > ESPACE_UTILISATEUR_FIN)
        return 0;
    for (uint32_t p = debut & ~0xFFFu; p < debut + taille; p += TAILLE_PAGE)
        if (!pages_traduire_dans(rep, p) && pages_remplir(rep, p) != 1) return 0;
    return 1;
}

/* Le noyau peut-il y ECRIRE ? Il faut en plus que le programme lui-meme en ait le droit : le noyau,
 * lui, ecrit partout (le bit WP de CR0 n'est pas mis), il ne doit donc pas ecrire a la place d'un
 * programme dans une page qu'il lui a donnee en lecture seule (un fichier ouvert sans le droit
 * d'ecrire, vu par mmap). C'est la verification par defaut : une page en lecture seule est refusee
 * partout, sauf la ou le noyau ne fait que lire (pages_utilisateur_lisible). */
int pages_utilisateur_valide(uint32_t *rep, uint32_t debut, uint32_t taille) {
    if (!pages_utilisateur_lisible(rep, debut, taille)) return 0;
    for (uint32_t p = debut & ~0xFFFu; p < debut + taille; p += TAILLE_PAGE) {
        uint32_t *pte = entree(rep, p);
        if (!pte || !(*pte & PAGE_ECRITURE)) return 0;
    }
    return 1;
}

void pages_init(void) {
    noyau_rep = (uint32_t *)page_vide();

    /* Toute la RAM, vue a partir de 0xC0000000 : le noyau (0xC0100000) et l'ecran
     * VGA (0xC00B8000) en font partie. Rien en bas : c'est la place des programmes. */
    uint32_t fin = pmm_limite();
    if (fin > RAM_MAX || fin == 0) fin = RAM_MAX;
    for (uint32_t a = 0; a < fin; a += TAILLE_PAGE)
        pages_associer(CARTE_DIRECTE + a, a, PAGE_ECRITURE);

    /* Tables du tas creees d'avance : chaque processus les partage, donc le tas
     * peut grandir sans mettre a jour tous les repertoires. */
    uint32_t *rep = acces((uint32_t)noyau_rep);
    for (uint32_t a = TAS_DEBUT; a < TAS_FIN; a += 0x400000)
        rep[a >> 22] = page_vide() | PAGE_PRESENTE | PAGE_ECRITURE;
    for (uint32_t a = MMIO_DEBUT; a < MMIO_FIN; a += 0x400000)   /* pareil pour les cartes */
        rep[a >> 22] = page_vide() | PAGE_PRESENTE | PAGE_ECRITURE;

    __asm__ volatile ("mov %0, %%cr3" : : "r"(noyau_rep) : "memory");   /* adieu le repertoire provisoire */
}
