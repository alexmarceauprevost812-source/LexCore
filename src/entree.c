/* LexCore - entree : tampon circulaire rempli par le clavier et le port serie */
#include "entree.h"
#include "interruptions.h"
#include "tache.h"
#include "io.h"

#define TAILLE 256
#define COM1   0x3F8

static volatile char tampon[TAILLE];
static volatile unsigned tete, queue;

void entree_ajouter(char c) {
    unsigned suivant = (tete + 1) % TAILLE;
    if (suivant == queue) return;              /* plein : on perd la touche */
    tampon[tete] = c;
    tete = suivant;
}

char entree_lire(void) {
    while (tete == queue) tache_dormir(10);
    char c = tampon[queue];
    queue = (queue + 1) % TAILLE;
    return c;
}

static void serie_recu(struct registres *r) {
    (void)r;
    while (inb(COM1 + 5) & 1) {
        char c = (char)inb(COM1);
        if (c == '\r') c = '\n';
        if (c == 0x7F) c = '\b';
        entree_ajouter(c);
    }
}

void serie_activer_reception(void) {
    irq_installer(4, serie_recu);
    outb(COM1 + 1, 0x01);                      /* interruption a la reception */
}
