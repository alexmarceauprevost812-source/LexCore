/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - tas du noyau (kmalloc / kfree)
 * Blocs contigus avec en-tete ; premier bloc qui convient ; fusion des voisins libres.
 * Le tas commence a 0xD0000000 et grandit page par page. */
#include "memoire.h"
#include "console.h"
#include "io.h"

#define MAGIE     0x1E5C0DE5u
#define ALIGNER(n) (((n) + 15u) & ~15u)

struct bloc {
    uint32_t taille;            /* octets utiles apres l'en-tete */
    uint32_t libre;
    struct bloc *suivant;
    uint32_t magie;
};                              /* 16 octets : les donnees restent alignees sur 16 */

static struct bloc *premier, *dernier;
static uint32_t tas_fin = TAS_DEBUT;
static size_t utilise, pic;

static int agrandir(uint32_t octets) {
    uint32_t total = (octets + sizeof(struct bloc) + TAILLE_PAGE - 1) & ~(TAILLE_PAGE - 1);
    uint32_t ancien = tas_fin;
    for (uint32_t a = 0; a < total; a += TAILLE_PAGE) {
        if (tas_fin >= TAS_FIN) return -1;
        uint32_t phys = pmm_allouer();
        if (!phys || pages_associer(tas_fin, phys, PAGE_ECRITURE) < 0) return -1;
        tas_fin += TAILLE_PAGE;
    }
    if (dernier && dernier->libre) {
        dernier->taille += total;
    } else {
        struct bloc *b = (struct bloc *)ancien;
        b->taille = total - sizeof(struct bloc);
        b->libre = 1; b->suivant = 0; b->magie = MAGIE;
        if (dernier) dernier->suivant = b; else premier = b;
        dernier = b;
    }
    return 0;
}

void tas_init(void) { agrandir(TAILLE_PAGE - sizeof(struct bloc)); }

static void *kmalloc_interne(size_t taille);

void *kmalloc(size_t taille) {
    uint32_t f = irq_couper();                 /* une seule tache a la fois dans le tas */
    void *p = kmalloc_interne(taille);
    irq_restaurer(f);
    return p;
}

static void *kmalloc_interne(size_t taille) {
    if (taille == 0) return 0;
    taille = ALIGNER(taille);
    for (;;) {
        for (struct bloc *b = premier; b; b = b->suivant) {
            if (!b->libre || b->taille < taille) continue;
            if (b->taille >= taille + sizeof(struct bloc) + 16) {   /* decouper */
                struct bloc *reste = (struct bloc *)((uint8_t *)(b + 1) + taille);
                reste->taille  = b->taille - taille - sizeof(struct bloc);
                reste->libre   = 1;
                reste->suivant = b->suivant;
                reste->magie   = MAGIE;
                b->suivant = reste;
                b->taille  = taille;
                if (dernier == b) dernier = reste;
            }
            b->libre = 0;
            utilise += b->taille;
            if (utilise > pic) pic = utilise;
            return b + 1;
        }
        if (agrandir(taille) < 0) return 0;
    }
}

static void kfree_interne(void *ptr);

void kfree(void *ptr) {
    uint32_t f = irq_couper();
    kfree_interne(ptr);
    irq_restaurer(f);
}

static void kfree_interne(void *ptr) {
    if (!ptr) return;
    struct bloc *b = (struct bloc *)ptr - 1;
    if (b->magie != MAGIE || b->libre) {
        kprintf("kfree : pointeur invalide %08x\n", (uint32_t)ptr);
        return;
    }
    b->libre = 1;
    utilise -= b->taille;
    /* fusionner tous les voisins libres */
    for (struct bloc *c = premier; c && c->suivant; ) {
        if (c->libre && c->suivant->libre) {
            if (dernier == c->suivant) dernier = c;
            c->taille += sizeof(struct bloc) + c->suivant->taille;
            c->suivant = c->suivant->suivant;
        } else {
            c = c->suivant;
        }
    }
}

size_t tas_utilise(void) { return utilise; }
size_t tas_pic(int recommencer) { if (recommencer) pic = utilise; return pic; }
size_t tas_taille(void)  { return tas_fin - TAS_DEBUT; }
