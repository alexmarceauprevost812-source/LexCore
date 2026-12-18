/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - verrous de fichiers, comme Linux (fcntl). Une petite table globale :
 * chaque verrou couvre [debut, fin] d'un inode pour un proprietaire. Poser ou retirer
 * coupe d'abord les verrous du meme proprietaire qui chevauchent la zone. */
#include "verrous.h"
#include "io.h"

#define VERROUS_MAX 128

struct verrou { uint32_t inode, proprio; int type; uint64_t debut, fin; };
static struct verrou table[VERROUS_MAX];
static int utilises;

static int chevauche(const struct verrou *v, uint64_t debut, uint64_t fin) {
    return v->debut <= fin && debut <= v->fin;
}

int verrou_conflit(uint32_t inode, uint32_t proprio, int type, uint64_t debut, uint64_t fin,
                   int *type_trouve, uint64_t *debut_trouve, uint64_t *fin_trouve, uint32_t *proprio_trouve) {
    uint32_t f = irq_couper();
    for (int i = 0; i < utilises; i++) {
        struct verrou *v = &table[i];
        if (v->inode != inode || v->proprio == proprio || !chevauche(v, debut, fin)) continue;
        if (type == VERROU_LECTURE && v->type == VERROU_LECTURE) continue;   /* lecteurs ensemble : ok */
        if (type_trouve) *type_trouve = v->type;
        if (debut_trouve) *debut_trouve = v->debut;
        if (fin_trouve) *fin_trouve = v->fin;
        if (proprio_trouve) *proprio_trouve = v->proprio;
        irq_restaurer(f);
        return 1;
    }
    irq_restaurer(f);
    return 0;
}

static int ajouter(uint32_t inode, uint32_t proprio, int type, uint64_t debut, uint64_t fin) {
    if (utilises >= VERROUS_MAX) return -12;
    table[utilises++] = (struct verrou){ inode, proprio, type, debut, fin };
    return 0;
}

int verrou_poser(uint32_t inode, uint32_t proprio, int type, uint64_t debut, uint64_t fin) {
    uint32_t f = irq_couper();
    if (type != VERROU_AUCUN && verrou_conflit(inode, proprio, type, debut, fin, 0, 0, 0, 0)) {
        irq_restaurer(f);
        return -11;
    }
    /* retirer notre part de [debut, fin], en gardant ce qui depasse de chaque cote */
    int e = 0;
    for (int i = 0; i < utilises; ) {
        struct verrou v = table[i];
        if (v.inode != inode || v.proprio != proprio || !chevauche(&v, debut, fin)) { i++; continue; }
        table[i] = table[--utilises];
        if (v.debut < debut) e |= ajouter(inode, proprio, v.type, v.debut, debut - 1);
        if (fin != VERROU_FIN && v.fin > fin) e |= ajouter(inode, proprio, v.type, fin + 1, v.fin);
    }
    if (type != VERROU_AUCUN) e |= ajouter(inode, proprio, type, debut, fin);
    irq_restaurer(f);
    return e ? -12 : 0;
}

void verrous_lacher(uint32_t inode, uint32_t proprio) {
    uint32_t f = irq_couper();
    for (int i = 0; i < utilises; )
        if (table[i].inode == inode && table[i].proprio == proprio) table[i] = table[--utilises];
        else i++;
    irq_restaurer(f);
}

void verrous_lacher_tout(uint32_t proprio) {
    uint32_t f = irq_couper();
    for (int i = 0; i < utilises; )
        if (table[i].proprio == proprio) table[i] = table[--utilises];
        else i++;
    irq_restaurer(f);
}
