/* LexCore - taches et ordonnanceur (tourniquet preemptif)
 * Une tache noyau tourne dans l'anneau 0 avec l'espace memoire du noyau.
 * Un processus tourne dans l'anneau 3 avec son propre espace memoire. */
#include "tache.h"
#include "interruptions.h"
#include "memoire.h"
#include "console.h"
#include "io.h"
#include "processus.h"
#include "signaux.h"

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
    struct processus_info *proc;  /* donnees du processus (0 pour une tache noyau) */
    uint8_t *fpu;              /* registres FPU/SSE sauvegardes (512 octets, alignes sur 16) */
    uint32_t reveil;           /* tic d'horloge ou se reveiller */
    uint32_t parent;           /* identifiant de la tache qui l'a creee */
    struct tache *suivante;    /* liste circulaire */
};

/* Processus termines dont le parent n'a pas encore lu le code de sortie
 * (les "zombies" de Unix). */
struct zombie { uint32_t pid, ppid; int code; struct zombie *suivant; };
static struct zombie *zombies;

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
            kfree(t->proc);
            kfree(t->fpu);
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

    /* Registres FPU/SSE : seuls les programmes s'en servent */
    if (choix != courante) {
        if (courante->fpu && courante->etat != TERMINEE)
            __asm__ volatile ("fxsave (%0)" : : "r"(courante->fpu) : "memory");
        if (choix->fpu) __asm__ volatile ("fxrstor (%0)" : : "r"(choix->fpu) : "memory");
    }
    courante = choix;

    pages_activer(courante->repertoire);       /* changer d'espace memoire si besoin */
    if (courante->pile) tss_pile_noyau((uint32_t)courante->pile + TAILLE_PILE);
    if (courante->proc) gdt_tls(courante->proc->tls_base, courante->proc->tls_limite);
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
    t->proc = 0;
    t->fpu = 0;
    t->etat = PRETE;
    t->reveil = 0;
    t->parent = courante ? courante->id : 0;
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

/* Etat FPU/SSE propre (apres fninit), copie dans chaque nouveau programme */
static uint8_t fpu_propre[512] __attribute__((aligned(16)));
static int fpu_disponible;

void tache_fpu_init(void) {
    uint32_t a, b, c, d;
    __asm__ volatile ("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1));
    if (!(d & (1u << 24)) || !(d & (1u << 25))) return;   /* FXSR et SSE requis */
    uint32_t cr0, cr4;
    __asm__ volatile ("mov %%cr0, %0" : "=r"(cr0));
    cr0 &= ~((1u << 2) | (1u << 3));            /* EM = 0, TS = 0 */
    cr0 |= (1u << 1) | (1u << 5);               /* MP = 1, NE = 1 */
    __asm__ volatile ("mov %0, %%cr0" : : "r"(cr0));
    __asm__ volatile ("mov %%cr4, %0" : "=r"(cr4));
    cr4 |= (1u << 9) | (1u << 10);              /* OSFXSR, OSXMMEXCPT */
    __asm__ volatile ("mov %0, %%cr4" : : "r"(cr4));
    __asm__ volatile ("fninit; fxsave (%0)" : : "r"(fpu_propre) : "memory");
    fpu_disponible = 1;
}

int tache_creer_utilisateur(const char *nom, uint32_t *rep, uint32_t entree, uint32_t pile_utilisateur,
                            struct processus_info *proc) {
    struct tache *t = nouvelle(nom, rep, 1);
    if (!t) return -1;
    t->proc = proc;
    if (fpu_disponible) {
        t->fpu = kmalloc(512);
        if (!t->fpu) { kfree(t->pile); kfree(t); return -1; }
        for (int i = 0; i < 512; i++) t->fpu[i] = fpu_propre[i];
    }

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
    t->proc = 0;
    t->fpu = 0;
    t->parent = 0;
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

static struct tache *trouver(uint32_t id) {
    struct tache *t = courante;
    do {
        if (t->id == id && t->etat != TERMINEE) return t;
        t = t->suivante;
    } while (t != courante);
    return 0;
}

void tache_terminer_courante(int code) {
    uint32_t f = irq_couper();
    courante->etat = TERMINEE;
    dernier_code = code;
    if (courante->proc) descripteurs_fermer(courante->proc, 0);   /* les tubes voient la fin */
    /* ses propres zombies ne seront jamais lus : on les oublie */
    for (struct zombie **z = &zombies; *z; ) {
        if ((*z)->ppid == courante->id) { struct zombie *x = *z; *z = x->suivant; kfree(x); }
        else z = &(*z)->suivant;
    }
    /* un processus laisse son code de sortie a son parent, s'il vit encore */
    if (courante->utilisateur && trouver(courante->parent)) {
        struct zombie *z = kmalloc(sizeof *z);
        if (z) {
            z->pid = courante->id; z->ppid = courante->parent; z->code = code;
            z->suivant = zombies; zombies = z;
        }
        struct tache *parent = trouver(courante->parent);
        if (parent) {
            if (parent->proc) signal_envoyer_a(parent->proc, parent->id, SIGCHLD);
            if (parent->etat == ENDORMIE) parent->etat = PRETE;   /* wait() le voit tout de suite */
        }
    }
    irq_restaurer(f);
}

/* waitpid : pid = -1 pour n'importe quel enfant. Renvoie le pid de l'enfant
 * termine, 0 si aucun n'est fini (sans_attente), ou -10 (ECHILD) sans enfant. */
int tache_attendre_enfant(int pid, int *code, int sans_attente) {
    for (;;) {
        uint32_t f = irq_couper();
        for (struct zombie **z = &zombies; *z; z = &(*z)->suivant) {
            struct zombie *x = *z;
            if (x->ppid == courante->id && (pid == -1 || (uint32_t)pid == x->pid)) {
                *z = x->suivant;
                int trouve = (int)x->pid;
                if (code) *code = x->code;
                kfree(x);
                irq_restaurer(f);
                return trouve;
            }
        }
        int enfants = 0;
        struct tache *t = courante;
        do {
            if (t->parent == courante->id && t->etat != TERMINEE && t->utilisateur &&
                (pid == -1 || (uint32_t)pid == t->id)) enfants++;
            t = t->suivante;
        } while (t != courante);
        irq_restaurer(f);
        if (!enfants) return -10;
        if (sans_attente) return 0;
        if (signal_interrompt()) return -4;      /* EINTR */
        tache_dormir(10);
    }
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
struct processus_info *tache_processus(void) { return courante->proc; }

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
    int code = 0;
    if (tache_attendre_enfant((int)id, &code, 0) > 0) dernier_code = code;
    else while (tache_existe(id)) tache_dormir(10);
}

uint32_t tache_parent(void) { return courante->parent; }

uint32_t tache_prochain_id(void) { return prochain_id; }

struct processus_info *tache_processus_de(uint32_t id) {
    struct tache *t = trouver(id);
    return t ? t->proc : 0;
}

void tache_reveiller(uint32_t id) {
    struct tache *t = trouver(id);
    if (t && t->etat == ENDORMIE) t->etat = PRETE;
}

int tache_est_enfant(uint32_t id) {
    struct tache *t = trouver(id);
    return t && t->parent == courante->id;
}

void tache_pour_chaque_processus(visite_processus f, void *ctx) {
    uint32_t fl = irq_couper();
    struct tache *t = courante;
    do {
        if (t->proc && t->etat != TERMINEE) f(t->id, t->proc, ctx);
        t = t->suivante;
    } while (t != courante);
    irq_restaurer(fl);
}

uint32_t *tache_repertoire_de(uint32_t id) {
    struct tache *t = trouver(id);
    return t ? t->repertoire : 0;
}

/* fork : copie complete du processus en cours (memoire, fichiers, FPU) ;
 * l'enfant reprend au meme endroit avec eax = 0. */
int tache_fork(struct registres *r) {
    if (!courante->proc) return -1;
    uint32_t *rep = pages_copier_espace(courante->repertoire);
    if (!rep) return -1;
    struct tache *t = nouvelle(courante->nom, rep, 1);
    struct processus_info *proc = kmalloc(sizeof *proc);
    uint8_t *fpu = fpu_disponible ? kmalloc(512) : 0;
    if (!t || !proc || (fpu_disponible && !fpu)) {
        if (t) { kfree(t->pile); kfree(t); }
        kfree(proc); kfree(fpu);
        pages_detruire_espace(rep);
        return -1;
    }
    *proc = *courante->proc;
    descripteurs_dupliquer(proc);              /* l'enfant partage les fichiers et tubes ouverts */
    t->proc = proc;
    t->fpu = fpu;
    if (fpu) __asm__ volatile ("fxsave (%0)" : : "r"(fpu) : "memory");

    struct registres *e = (struct registres *)((uint8_t *)t->pile + TAILLE_PILE) - 1;
    *e = *r;
    e->eax = 0;                                /* fork() renvoie 0 dans l'enfant */
    t->esp = (uint32_t)e;
    inserer(t);
    return (int)t->id;
}

/* execve : le processus garde son identite et ses fichiers ouverts,
 * mais tout le reste est remplace par le nouveau programme. */
void tache_remplacer(const char *nom, struct chargement *c, struct registres *r) {
    uint32_t *ancien = courante->repertoire;
    courante->repertoire = c->repertoire;
    pages_activer(c->repertoire);
    pages_detruire_espace(ancien);
    copier_nom(courante->nom, nom);
    descripteurs_fermer(courante->proc, 1);    /* ceux marques FD_CLOEXEC */
    signaux_execve(&courante->proc->signaux);
    processus_reinitialiser_memoire(courante->proc, c->brk);
    gdt_tls(0, 0);
    if (courante->fpu) {
        for (int i = 0; i < 512; i++) courante->fpu[i] = fpu_propre[i];
        __asm__ volatile ("fxrstor (%0)" : : "r"(courante->fpu) : "memory");
    }
    zero(r, sizeof *r);
    r->gs = r->fs = r->es = r->ds = 0x23;
    r->cs = 0x1B;
    r->ss = 0x23;
    r->eip = c->entree;
    r->esp_utilisateur = c->pile;
    r->eflags = 0x202;
}

void tache_lister(void) {
    uint32_t f = irq_couper();
    struct tache *t = courante;
    do {
        kprintf("  #%u %s (%s%s)%s\n", t->id, t->nom, noms_etats[t->etat],
                !t->utilisateur ? "" : t->proc && t->proc->monde ? ", programme Windows" : ", programme Linux",
                t == courante ? " <- en cours" : "");
        t = t->suivante;
    } while (t != courante);
    irq_restaurer(f);
}
