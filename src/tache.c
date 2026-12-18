/* LexCore - taches et ordonnanceur (tourniquet preemptif) */
#include "tache.h"
#include "interruptions.h"
#include "memoire.h"
#include "console.h"
#include "io.h"

#define TAILLE_PILE (16 * 1024)

enum etat { PRETE, ENDORMIE, TERMINEE };
static const char *noms_etats[] = { "prete", "endormie", "terminee" };

struct tache {
    uint32_t id;
    char nom[16];
    enum etat etat;
    uint32_t esp;              /* pile sauvegardee (pointe sur struct registres) */
    void *pile;                /* 0 pour la tache 0 (pile de boot.S) */
    uint32_t reveil;           /* tic d'horloge ou se reveiller */
    struct tache *suivante;    /* liste circulaire */
};

static struct tache *courante, *inactive;
static uint32_t prochain_id, nombre;

/* Retire et libere les taches terminees (jamais la tache en cours) */
static void ramasser(void) {
    struct tache *prec = courante, *t = courante->suivante;
    while (t != courante) {
        if (t->etat == TERMINEE) {
            prec->suivante = t->suivante;
            kfree(t->pile);
            kfree(t);
            nombre--;
            t = prec->suivante;
        } else {
            prec = t;
            t = t->suivante;
        }
    }
}

static uint32_t ordonnancer(uint32_t esp) {
    courante->esp = esp;
    ramasser();

    uint32_t maintenant = horloge_ticks();
    struct tache *choix = 0, *t = courante->suivante;
    for (uint32_t i = 0; i < nombre; i++, t = t->suivante) {
        if (t->etat == ENDORMIE && (int32_t)(maintenant - t->reveil) >= 0) t->etat = PRETE;
        if (t->etat == PRETE && t != inactive) { choix = t; break; }
    }
    if (!choix) choix = inactive;              /* personne a faire tourner */
    courante = choix;
    return courante->esp;
}

static void copier_nom(char *dest, const char *src) {
    int i = 0;
    for (; src[i] && i < 15; i++) dest[i] = src[i];
    dest[i] = 0;
}

static void boucle_inactive(void *arg) {
    (void)arg;
    for (;;) __asm__ volatile ("sti; hlt");
}

static void sortie_auto(void) { tache_sortir(); }

int tache_creer(const char *nom, fonction_tache f, void *argument) {
    struct tache *t = kmalloc(sizeof *t);
    void *pile = kmalloc(TAILLE_PILE);
    if (!t || !pile) { kfree(t); kfree(pile); return -1; }

    /* Pile preparee comme si la tache venait d'etre interrompue :
     *   [argument] [adresse de retour = sortie_auto] [struct registres] */
    uint32_t *sommet = (uint32_t *)((uint8_t *)pile + TAILLE_PILE);
    *--sommet = (uint32_t)argument;
    *--sommet = (uint32_t)sortie_auto;
    struct registres *r = (struct registres *)sommet - 1;
    uint8_t *octets = (uint8_t *)r;
    for (uint32_t i = 0; i < sizeof *r; i++) octets[i] = 0;
    r->gs = r->fs = r->es = r->ds = 0x10;
    r->cs = 0x08;
    r->eip = (uint32_t)f;
    r->eflags = 0x202;                         /* interruptions actives */

    copier_nom(t->nom, nom);
    t->pile = pile;
    t->esp = (uint32_t)r;
    t->etat = PRETE;
    t->reveil = 0;

    uint32_t f_irq = irq_couper();
    t->id = prochain_id++;
    t->suivante = courante->suivante;
    courante->suivante = t;
    nombre++;
    irq_restaurer(f_irq);
    return (int)t->id;
}

void tache_init(void) {
    struct tache *t = kmalloc(sizeof *t);
    copier_nom(t->nom, "noyau");
    t->id = prochain_id++;
    t->etat = PRETE;
    t->pile = 0;
    t->esp = 0;
    t->reveil = 0;
    t->suivante = t;
    courante = t;
    nombre = 1;

    tache_creer("inactive", boucle_inactive, 0);
    inactive = courante->suivante;

    uint32_t f = irq_couper();
    ordonnanceur = ordonnancer;
    irq_restaurer(f);
}

void tache_ceder(void) { __asm__ volatile ("int $0x30" : : : "memory"); }

void tache_dormir(uint32_t ms) {
    uint32_t f = irq_couper();
    courante->reveil = horloge_ticks() + (ms + 9) / 10;
    courante->etat = ENDORMIE;
    tache_ceder();
    irq_restaurer(f);
}

void tache_sortir(void) {
    irq_couper();
    courante->etat = TERMINEE;
    tache_ceder();
    for (;;) __asm__ volatile ("hlt");       /* jamais atteint */
}

uint32_t tache_id(void)     { return courante->id; }
uint32_t tache_nombre(void) { return nombre; }

void tache_lister(void) {
    uint32_t f = irq_couper();
    struct tache *t = courante;
    do {
        kprintf("  #%u %s (%s)%s\n", t->id, t->nom, noms_etats[t->etat], t == courante ? " <- en cours" : "");
        t = t->suivante;
    } while (t != courante);
    irq_restaurer(f);
}
