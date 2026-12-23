/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - allocateur de pages physiques
 * Un bit par page de 4 Ko : 1 = occupee, 0 = libre. Couvre jusqu'a 4 Go. */
#include "memoire.h"
#include "console.h"
#include "io.h"

#define PAGES_MAX (1024u * 1024u)                 /* 4 Go / 4 Ko */

static uint32_t carte[PAGES_MAX / 32];             /* 128 Ko dans .bss */
static uint32_t libres, totales, limite, indice_recherche;
/* Pages partagees (MAP_SHARED, fork) : nombre de proprietaires EN PLUS du premier.
 * pmm_liberer ne rend vraiment la page qu'au dernier. */
static uint16_t proprietaires[RAM_MAX / TAILLE_PAGE];
extern char _fin_noyau[];                          /* defini dans linker.ld */

static inline void marquer(uint32_t p)   { carte[p / 32] |=  (1u << (p % 32)); }
static inline void demarquer(uint32_t p) { carte[p / 32] &= ~(1u << (p % 32)); }
static inline int  occupee(uint32_t p)   { return carte[p / 32] & (1u << (p % 32)); }

void pmm_init(struct multiboot_info *mbi) {
    for (uint32_t i = 0; i < PAGES_MAX / 32; i++) carte[i] = 0xFFFFFFFF;

    if (mbi->drapeaux & MB_DRAPEAU_CARTE_MEM) {
        uint32_t pos = (uint32_t)PHYS(mbi->carte_adresse), fin = pos + mbi->carte_longueur;
        while (pos < fin) {
            struct multiboot_carte *e = (struct multiboot_carte *)pos;
            if (e->type == MB_MEM_DISPONIBLE && e->adresse < RAM_MAX) {
                uint64_t debut = (e->adresse + TAILLE_PAGE - 1) & ~(uint64_t)(TAILLE_PAGE - 1);
                uint64_t bout  = e->adresse + e->longueur;
                if (bout > RAM_MAX) bout = RAM_MAX;   /* le noyau ne voit que la RAM associee */
                for (uint64_t a = debut; a + TAILLE_PAGE <= bout; a += TAILLE_PAGE) {
                    uint32_t p = (uint32_t)(a / TAILLE_PAGE);
                    if (occupee(p)) { demarquer(p); libres++; totales++; }
                }
                if (bout > limite) limite = (uint32_t)(bout - 1) + 1;
            }
            pos += e->taille + 4;
        }
    } else {
        /* Pas de carte : on se fie a mem_haute (RAM a partir de 1 Mo) */
        uint32_t bout = 0x100000 + mbi->mem_haute * 1024;
        if (bout > RAM_MAX) bout = RAM_MAX;
        for (uint32_t a = 0x100000; a + TAILLE_PAGE <= bout; a += TAILLE_PAGE) {
            demarquer(a / TAILLE_PAGE); libres++; totales++;
        }
        limite = bout;
    }

    /* Reserver le premier Mo (BIOS, VGA) et le noyau lui-meme */
    uint32_t fin_noyau = ((uint32_t)_fin_noyau - CARTE_DIRECTE + TAILLE_PAGE - 1) / TAILLE_PAGE;
    for (uint32_t p = 0; p < fin_noyau; p++)
        if (!occupee(p)) { marquer(p); libres--; }
    indice_recherche = fin_noyau / 32;
}

void pmm_reserver(uint32_t debut, uint32_t fin) {
    for (uint32_t p = debut / TAILLE_PAGE; p < RAM_MAX / TAILLE_PAGE && p * TAILLE_PAGE < fin; p++)
        if (!occupee(p)) { marquer(p); libres--; totales--; }
}

static uint32_t pmm_allouer_interne(void);

uint32_t pmm_allouer(void) {
    uint32_t f = irq_couper();
    uint32_t a = pmm_allouer_interne();
    irq_restaurer(f);
    return a;
}

static uint32_t pmm_allouer_interne(void) {
    for (uint32_t i = indice_recherche; i < PAGES_MAX / 32; i++) {
        if (carte[i] == 0xFFFFFFFF) continue;
        for (uint32_t b = 0; b < 32; b++) {
            uint32_t p = i * 32 + b;
            if (!occupee(p)) {
                marquer(p); libres--;
                indice_recherche = i;
                return p * TAILLE_PAGE;
            }
        }
    }
    return 0;
}

void pmm_prendre(uint32_t adresse) {
    uint32_t p = adresse / TAILLE_PAGE;
    if (p >= RAM_MAX / TAILLE_PAGE) return;
    uint32_t f = irq_couper();
    proprietaires[p]++;
    irq_restaurer(f);
}

uint32_t pmm_autres_proprietaires(uint32_t adresse) {
    uint32_t p = adresse / TAILLE_PAGE;
    return p < RAM_MAX / TAILLE_PAGE ? proprietaires[p] : 0;
}

void pmm_liberer(uint32_t adresse) {
    uint32_t p = adresse / TAILLE_PAGE;
    if (p >= RAM_MAX / TAILLE_PAGE) return;    /* memoire d'une carte (/dev/fb0) : pas de la RAM */
    if (p < RAM_MAX / TAILLE_PAGE && proprietaires[p]) {
        uint32_t f = irq_couper();
        proprietaires[p]--;                    /* quelqu'un d'autre la garde encore */
        irq_restaurer(f);
        return;
    }
    if (!occupee(p)) {
        kprintf("pmm : double liberation de %08x\n", adresse);
        return;
    }
    uint32_t f = irq_couper();
    demarquer(p); libres++;
    if (p / 32 < indice_recherche) indice_recherche = p / 32;
    irq_restaurer(f);
}

uint32_t pmm_pages_libres(void)  { return libres; }
uint32_t pmm_pages_totales(void) { return totales; }
uint32_t pmm_limite(void)        { return limite; }
