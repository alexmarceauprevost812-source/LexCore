/* LexCore - pagination x86 (2 niveaux, pages de 4 Ko)
 * Toute la RAM est associee a l'identique (virtuel = physique) pour le noyau,
 * jusqu'a 3 Go au plus. Le reste de l'espace (tas, futurs programmes) est libre. */
#include "memoire.h"
#include "console.h"

#define IDENTITE_MAX 0xC0000000u

static uint32_t *repertoire;
static int pagination_active;

static void *page_vide(void) {
    uint32_t phys = pmm_allouer();
    if (!phys) return 0;
    uint32_t *p = (uint32_t *)phys;            /* zone associee a l'identique */
    for (int i = 0; i < 1024; i++) p[i] = 0;
    return p;
}

int pages_associer(uint32_t virt, uint32_t phys, uint32_t drapeaux) {
    uint32_t ir = virt >> 22, it = (virt >> 12) & 0x3FF;
    if (!(repertoire[ir] & PAGE_PRESENTE)) {
        uint32_t *table = page_vide();
        if (!table) return -1;
        repertoire[ir] = (uint32_t)table | PAGE_PRESENTE | PAGE_ECRITURE | (drapeaux & PAGE_UTILISATEUR);
    }
    uint32_t *table = (uint32_t *)(repertoire[ir] & ~0xFFFu);
    table[it] = (phys & ~0xFFFu) | (drapeaux & 0xFFF) | PAGE_PRESENTE;
    if (pagination_active) __asm__ volatile ("invlpg (%0)" : : "r"(virt) : "memory");
    return 0;
}

uint32_t pages_traduire(uint32_t virt) {
    uint32_t pde = repertoire[virt >> 22];
    if (!(pde & PAGE_PRESENTE)) return 0;
    uint32_t pte = ((uint32_t *)(pde & ~0xFFFu))[(virt >> 12) & 0x3FF];
    if (!(pte & PAGE_PRESENTE)) return 0;
    return (pte & ~0xFFFu) | (virt & 0xFFF);
}

void pages_init(void) {
    repertoire = page_vide();
    uint32_t fin = pmm_limite();
    if (fin > IDENTITE_MAX || fin == 0) fin = IDENTITE_MAX;
    for (uint32_t a = 0; a < fin; a += TAILLE_PAGE)
        pages_associer(a, a, PAGE_ECRITURE);

    __asm__ volatile ("mov %0, %%cr3" : : "r"(repertoire));
    uint32_t cr0;
    __asm__ volatile ("mov %%cr0, %0" : "=r"(cr0));
    cr0 |= 0x80000000u;                         /* bit PG */
    __asm__ volatile ("mov %0, %%cr0" : : "r"(cr0));
    pagination_active = 1;
}
