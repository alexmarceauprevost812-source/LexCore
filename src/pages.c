/* LexCore - pagination x86 (2 niveaux, pages de 4 Ko)
 *
 * Plan de l'espace virtuel (identique dans chaque processus) :
 *   0x00000000 - 0x3FFFFFFF  noyau : RAM associee a l'identique (1 Go max)
 *   0x40000000 - 0xBFFFFFFF  programme : propre a chaque processus
 *   0xD0000000 - 0xD3FFFFFF  tas du noyau (tables pre-creees, donc partagees)
 */
#include "memoire.h"
#include "console.h"

static uint32_t *noyau_rep;
static int pagination_active;

static void *page_vide(void) {
    uint32_t phys = pmm_allouer();
    if (!phys) return 0;
    uint32_t *p = (uint32_t *)phys;            /* zone associee a l'identique */
    for (int i = 0; i < 1024; i++) p[i] = 0;
    return p;
}

static uint32_t rep_actif(void) {
    uint32_t cr3;
    __asm__ volatile ("mov %%cr3, %0" : "=r"(cr3));
    return cr3;
}

int pages_associer_dans(uint32_t *rep, uint32_t virt, uint32_t phys, uint32_t drapeaux) {
    uint32_t ir = virt >> 22, it = (virt >> 12) & 0x3FF;
    if (!(rep[ir] & PAGE_PRESENTE)) {
        uint32_t *table = page_vide();
        if (!table) return -1;
        rep[ir] = (uint32_t)table | PAGE_PRESENTE | PAGE_ECRITURE;
    }
    rep[ir] |= drapeaux & PAGE_UTILISATEUR;
    uint32_t *table = (uint32_t *)(rep[ir] & ~0xFFFu);
    table[it] = (phys & ~0xFFFu) | (drapeaux & 0xFFF) | PAGE_PRESENTE;
    if (pagination_active && rep_actif() == (uint32_t)rep)
        __asm__ volatile ("invlpg (%0)" : : "r"(virt) : "memory");
    return 0;
}

int pages_associer(uint32_t virt, uint32_t phys, uint32_t drapeaux) {
    return pages_associer_dans(noyau_rep, virt, phys, drapeaux);
}

uint32_t pages_traduire_dans(uint32_t *rep, uint32_t virt) {
    uint32_t pde = rep[virt >> 22];
    if (!(pde & PAGE_PRESENTE)) return 0;
    uint32_t pte = ((uint32_t *)(pde & ~0xFFFu))[(virt >> 12) & 0x3FF];
    if (!(pte & PAGE_PRESENTE)) return 0;
    return (pte & ~0xFFFu) | (virt & 0xFFF);
}

uint32_t pages_traduire(uint32_t virt) { return pages_traduire_dans(noyau_rep, virt); }

uint32_t *pages_noyau(void) { return noyau_rep; }

uint32_t *pages_creer_espace(void) {
    uint32_t *rep = page_vide();
    if (!rep) return 0;
    for (uint32_t i = 0; i < 1024; i++)        /* partie noyau partagee ; partie programme vide */
        if (i < PDE_UTILISATEUR_DEBUT || i >= PDE_UTILISATEUR_FIN) rep[i] = noyau_rep[i];
    return rep;
}

void pages_detruire_espace(uint32_t *rep) {
    for (uint32_t i = PDE_UTILISATEUR_DEBUT; i < PDE_UTILISATEUR_FIN; i++) {
        if (!(rep[i] & PAGE_PRESENTE)) continue;
        uint32_t *table = (uint32_t *)(rep[i] & ~0xFFFu);
        for (int j = 0; j < 1024; j++)
            if (table[j] & PAGE_PRESENTE) pmm_liberer(table[j] & ~0xFFFu);
        pmm_liberer((uint32_t)table);
    }
    pmm_liberer((uint32_t)rep);
}

void pages_activer(uint32_t *rep) {
    if (rep_actif() != (uint32_t)rep) __asm__ volatile ("mov %0, %%cr3" : : "r"(rep) : "memory");
}

int pages_utilisateur_valide(uint32_t *rep, uint32_t debut, uint32_t taille) {
    if (debut < ESPACE_UTILISATEUR_DEBUT || debut + taille < debut || debut + taille > ESPACE_UTILISATEUR_FIN)
        return 0;
    for (uint32_t p = debut & ~0xFFFu; p < debut + taille; p += TAILLE_PAGE)
        if (!pages_traduire_dans(rep, p)) return 0;
    return 1;
}

void pages_init(void) {
    noyau_rep = page_vide();
    uint32_t fin = pmm_limite();
    if (fin > ESPACE_UTILISATEUR_DEBUT || fin == 0) fin = ESPACE_UTILISATEUR_DEBUT;
    for (uint32_t a = 0; a < fin; a += TAILLE_PAGE)
        pages_associer(a, a, PAGE_ECRITURE);

    /* Tables du tas creees d'avance : chaque processus les partage, donc le tas
     * peut grandir sans mettre a jour tous les repertoires. */
    for (uint32_t a = TAS_DEBUT; a < TAS_FIN; a += 0x400000) {
        uint32_t *table = page_vide();
        noyau_rep[a >> 22] = (uint32_t)table | PAGE_PRESENTE | PAGE_ECRITURE;
    }

    __asm__ volatile ("mov %0, %%cr3" : : "r"(noyau_rep));
    uint32_t cr0;
    __asm__ volatile ("mov %%cr0, %0" : "=r"(cr0));
    cr0 |= 0x80000000u;                         /* bit PG */
    __asm__ volatile ("mov %0, %%cr0" : : "r"(cr0));
    pagination_active = 1;
}
