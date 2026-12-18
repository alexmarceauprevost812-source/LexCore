/* LexCore - pagination x86 (2 niveaux, pages de 4 Ko)
 * Voir le plan de l'espace virtuel dans memoire.h.
 * Les repertoires et tables sont designes par leur adresse PHYSIQUE ;
 * le noyau les lit et les ecrit au travers de la carte directe (PHYS). */
#include "memoire.h"
#include "console.h"

static uint32_t *noyau_rep;            /* adresse physique */
static int pagination_active;

static uint32_t *acces(uint32_t phys) {
    return pagination_active ? (uint32_t *)PHYS(phys) : (uint32_t *)phys;
}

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
    if (pagination_active && rep_actif() == (uint32_t)rep_phys)
        __asm__ volatile ("invlpg (%0)" : : "r"(virt) : "memory");
    return 0;
}

int pages_associer(uint32_t virt, uint32_t phys, uint32_t drapeaux) {
    return pages_associer_dans(noyau_rep, virt, phys, drapeaux);
}

/* Retire une page d'un programme et rend la page physique */
void pages_retirer_dans(uint32_t *rep_phys, uint32_t virt) {
    uint32_t *rep = acces((uint32_t)rep_phys);
    uint32_t pde = rep[virt >> 22];
    if (!(pde & PAGE_PRESENTE)) return;
    uint32_t *table = acces(pde & ~0xFFFu);
    uint32_t *pte = &table[(virt >> 12) & 0x3FF];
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

uint32_t *pages_noyau(void) { return noyau_rep; }

uint32_t *pages_creer_espace(void) {
    uint32_t phys = page_vide();
    if (!phys) return 0;
    uint32_t *rep = acces(phys), *noyau = acces((uint32_t)noyau_rep);
    for (uint32_t i = 0; i < 1024; i++)        /* partie noyau partagee ; partie programme vide */
        if (i < PDE_UTILISATEUR_DEBUT || i >= PDE_UTILISATEUR_FIN) rep[i] = noyau[i];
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

int pages_utilisateur_valide(uint32_t *rep, uint32_t debut, uint32_t taille) {
    if (debut < ESPACE_UTILISATEUR_DEBUT || debut + taille < debut || debut + taille > ESPACE_UTILISATEUR_FIN)
        return 0;
    for (uint32_t p = debut & ~0xFFFu; p < debut + taille; p += TAILLE_PAGE)
        if (!pages_traduire_dans(rep, p)) return 0;
    return 1;
}

void pages_init(void) {
    noyau_rep = (uint32_t *)page_vide();

    /* Le noyau lui-meme (charge a 1 Mo) et l'ecran VGA */
    for (uint32_t a = 0; a < NOYAU_IDENTITE_FIN; a += TAILLE_PAGE)
        pages_associer(a, a, PAGE_ECRITURE);

    /* Toute la RAM, vue a partir de 0xC0000000 */
    uint32_t fin = pmm_limite();
    if (fin > RAM_MAX || fin == 0) fin = RAM_MAX;
    for (uint32_t a = 0; a < fin; a += TAILLE_PAGE)
        pages_associer(CARTE_DIRECTE + a, a, PAGE_ECRITURE);

    /* Tables du tas creees d'avance : chaque processus les partage, donc le tas
     * peut grandir sans mettre a jour tous les repertoires. */
    uint32_t *rep = acces((uint32_t)noyau_rep);
    for (uint32_t a = TAS_DEBUT; a < TAS_FIN; a += 0x400000)
        rep[a >> 22] = page_vide() | PAGE_PRESENTE | PAGE_ECRITURE;

    __asm__ volatile ("mov %0, %%cr3" : : "r"(noyau_rep));
    uint32_t cr0;
    __asm__ volatile ("mov %%cr0, %0" : "=r"(cr0));
    cr0 |= 0x80000000u;                         /* bit PG */
    __asm__ volatile ("mov %0, %%cr0" : : "r"(cr0));
    pagination_active = 1;
}
