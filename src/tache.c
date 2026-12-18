/* LexCore - taches et ordonnanceur (tourniquet preemptif)
 * Une tache noyau tourne dans l'anneau 0 avec l'espace memoire du noyau.
 * Un processus tourne dans l'anneau 3 avec son propre espace memoire. */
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
    void *pile;                /* pile noyau ; 0 pour la tache 0 (pile de boot.S) */
    uint32_t *repertoire;      /* espace memoire (pages) */
    int utilisateur;           /* 1 = processus en anneau 3 */
    uint32_t reveil;           /* tic d'horloge ou se reveiller */
    struct tache *suivante;    /* liste circulaire */
};

static struct tache *courante, *inactive;
static uint32_t prochain_id, nombre;
static int dernier_code;

/* Retire et libere les taches terminees (jamais la tache en cours) */
static void ramasser(void) {
    struct tache *prec = courante, *t = courante->suivante;
    while (t != courante) {
        if (t->etat == TERMINEE) {
            prec->suivante = t->suivante;
            if (t->repertoire != pages_noyau()) pages_detruire_espace(t->repertoire);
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

    pages_activer(courante->repertoire);       /* changer d'espace memoire si besoin */
    if (courante->pile) tss_pile_noyau((uint32_t)courante->pile + TAILLE_PILE);
    return courante->esp;
}

static void copier_nom(char *dest, const char *src) {
    const char *p = src;
    for (const char *s = src; *s; s++) if (*s == '/') p = s + 1;   /* garder le nom de fichier */
    int i = 0;
    for (; p[i] && i < 15; i++) dest[i] = p[i];
    dest[i] = 0;
}

static void boucle_inactive(void *arg) {
    (void)arg;
    for (;;) __asm__ volatile ("sti; hlt");
}

static void sortie_auto(void) { tache_sortir(); }

static void inserer(struct tache *t) {
    uint32_t f = irq_couper();
    t->id = prochain_id++;
    t->suivante = courante->suivante;
    courante->suivante = t;
    nombre++;
    irq_restaurer(f);
}

static struct tache *nouvelle(const char *nom, uint32_t *rep, int utilisateur) {
    struct tache *t = kmalloc(sizeof *t);
    void *pile = kmalloc(TAILLE_PILE);
    if (!t || !pile) { kfree(t); kfree(pile); return 0; }
    copier_nom(t->nom, nom);
    t->pile = pile;
    t->repertoire = rep;
    t->utilisateur = utilisateur;
    t->etat = PRETE;
    t->reveil = 0;
    return t;
}

static void zero(void *p, uint32_t n) { uint8_t *o = p; while (n--) *o++ = 0; }

int tache_creer(const char *nom, fonction_tache f, void *argument) {
    struct tache *t = nouvelle(nom, pages_noyau(), 0);
    if (!t) return -1;

    /* Pile preparee comme si la tache venait d'etre interrompue dans l'anneau 0 :
     *   [argument] [retour = sortie_auto] [registres, sans esp_utilisateur/ss] */
    uint32_t *sommet = (uint32_t *)((uint8_t *)t->pile + TAILLE_PILE);
    *--sommet = (uint32_t)argument;
    *--sommet = (uint32_t)sortie_auto;
    struct registres *r = (struct registres *)((uint8_t *)sommet - (sizeof(struct registres) - 8));
    zero(r, sizeof *r - 8);
    r->gs = r->fs = r->es = r->ds = 0x10;
    r->cs = 0x08;
    r->eip = (uint32_t)f;
    r->eflags = 0x202;                         /* interruptions actives */
    t->esp = (uint32_t)r;

    inserer(t);
    return (int)t->id;
}

int tache_creer_utilisateur(const char *nom, uint32_t *rep, uint32_t entree, uint32_t pile_utilisateur) {
    struct tache *t = nouvelle(nom, rep, 1);
    if (!t) return -1;

    /* Le premier "retour d'interruption" fera descendre le CPU dans l'anneau 3 */
    struct registres *r = (struct registres *)((uint8_t *)t->pile + TAILLE_PILE) - 1;
    zero(r, sizeof *r);
    r->gs = r->fs = r->es = r->ds = 0x23;      /* donnees anneau 3 (0x20 | 3) */
    r->cs = 0x1B;                              /* code anneau 3 (0x18 | 3) */
    r->ss = 0x23;
    r->eip = entree;
    r->esp_utilisateur = pile_utilisateur;
    r->eflags = 0x202;
    t->esp = (uint32_t)r;

    inserer(t);
    return (int)t->id;
}

void tache_init(void) {
    struct tache *t = kmalloc(sizeof *t);
    copier_nom(t->nom, "noyau");
    t->id = prochain_id++;
    t->etat = PRETE;
    t->pile = 0;
    t->repertoire = pages_noyau();
    t->utilisateur = 0;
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

void tache_terminer_courante(int code) {
    courante->etat = TERMINEE;
    dernier_code = code;
}

void tache_sortir(void) {
    irq_couper();
    tache_terminer_courante(0);
    tache_ceder();
    for (;;) __asm__ volatile ("hlt");       /* jamais atteint */
}

uint32_t tache_id(void)     { return courante->id; }
uint32_t tache_nombre(void) { return nombre; }
int      tache_dernier_code(void) { return dernier_code; }
uint32_t *tache_repertoire(void) { return courante->repertoire; }

int tache_existe(uint32_t id) {
    uint32_t f = irq_couper();
    struct tache *t = courante;
    int trouve = 0;
    do {
        if (t->id == id && t->etat != TERMINEE) trouve = 1;
        t = t->suivante;
    } while (t != courante);
    irq_restaurer(f);
    return trouve;
}

void tache_attendre(uint32_t id) {
    while (tache_existe(id)) tache_dormir(10);
}

void tache_lister(void) {
    uint32_t f = irq_couper();
    struct tache *t = courante;
    do {
        kprintf("  #%u %s (%s%s)%s\n", t->id, t->nom, noms_etats[t->etat],
                t->utilisateur ? ", programme" : "", t == courante ? " <- en cours" : "");
        t = t->suivante;
    } while (t != courante);
    irq_restaurer(f);
}
