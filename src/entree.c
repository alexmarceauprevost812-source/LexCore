/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - entree : tampon circulaire rempli par le clavier et le port serie */
#include "entree.h"
#include "interruptions.h"
#include "tache.h"
#include "io.h"
#include "terminal.h"

#define TAILLE 256
#define COM1   0x3F8

static volatile char tampon[TAILLE];
static volatile unsigned tete, queue;

void entree_ajouter(char c) {
    unsigned suivant = (tete + 1) % TAILLE;
    if (suivant == queue) return;              /* plein : on perd la touche */
    tampon[tete] = c;
    tete = suivant;
    tache_es_signaler(0);                       /* une touche : reveiller qui lit le clavier */
}

int entree_essayer(char *c) {
    uint32_t f = irq_couper();
    if (tete == queue) { irq_restaurer(f); return 0; }
    *c = tampon[queue];
    queue = (queue + 1) % TAILLE;
    irq_restaurer(f);
    return 1;
}

int entree_disponible(void) { return (int)((tete + TAILLE - queue) % TAILLE); }

void entree_vider(void) {
    uint32_t f = irq_couper();
    queue = tete;
    irq_restaurer(f);
}

char entree_lire(void) {
    for (;;) {
        uint32_t gen_es = tache_es_generation();
        if (tete != queue) break;
        tache_attendre_es(gen_es, 0, 10);
    }
    char c = tampon[queue];
    queue = (queue + 1) % TAILLE;
    return c;
}

static void serie_recu(struct registres *r) {
    (void)r;
    if (inb(COM1 + 5) == 0xFF) return;         /* pas de port serie dans ce PC */
    while (inb(COM1 + 5) & 1) {
        terminal_recevoir((char)inb(COM1));   /* les touches brutes, comme un vrai terminal */
    }
}

void serie_activer_reception(void) {
    irq_installer(4, serie_recu);
    outb(COM1 + 1, 0x01);                      /* interruption a la reception */
}
