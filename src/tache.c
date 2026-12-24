/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - taches et ordonnanceur (tourniquet preemptif ; une tache qui se reveille passe devant)
 * Une tache noyau tourne dans l'anneau 0 avec l'espace memoire du noyau.
 * Un processus tourne dans l'anneau 3 avec son propre espace memoire. */
#include "tache.h"
#include "partage.h"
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
    uint32_t parent;           /* processus (tgid) qui l'a cree */
    uint32_t tgid;             /* processus auquel appartient ce thread (= id pour le premier) */
    struct { uint32_t base, limite, utilise; } tls[TLS_ENTREES];   /* segments de CE thread (set_thread_area) */
    uint32_t effacer_tid;      /* CLONE_CHILD_CLEARTID / set_tid_address : 0 ici a la fin + futex */
    uint32_t dernier_appel;    /* numero de l'appel systeme en cours (SA_RESTART) */
    int doit_mourir;           /* exit_group d'un autre thread : partir au retour vers le programme */
    void *tenus[TACHE_TENUS];  /* objets ouverts gardes en vie pendant l'appel systeme (appels.c) */
    int futex_attente;         /* endormie dans futex(FUTEX_WAIT) */
    int attend_es;             /* endormie en attendant une entree/sortie (tube, socket, poll...) */
    const void *attend_cle;    /* l'objet attendu (tube, canal...) ; 0 = n'importe lequel (poll, epoll) */
    uint32_t nb_appels;        /* appels systeme faits (Ctrl+T : qui travaille ?) */
    uint32_t tics_prog, tics_noyau;   /* temps passe dans son code / dans le noyau, en tics de 10 ms */
    uint32_t futex_phys, futex_bitset;
    struct masque_thread masque;  /* signaux bloques par CE thread */
    int vfork;                 /* enfant de vfork : le parent attend son execve ou sa fin */
    int reveillee;             /* vient de se reveiller : elle passe devant celles qui calculent */
    struct tache *suivante;    /* liste circulaire */
};

/* Processus termines dont le parent n'a pas encore lu le code de sortie
 * (les "zombies" de Unix). */
struct zombie { uint32_t pid, ppid; int code; struct zombie *suivant; };
static struct zombie *zombies;

static void zero(void *p, uint32_t n) { uint8_t *o = p; while (n--) *o++ = 0; }

static struct tache *courante, *inactive;
static struct tache *favorite;              /* reveillee par une interruption : elle passe devant */
static struct tache *tour;                  /* la derniere a avoir eu son tour au tourniquet (voir ordonnancer) */
static volatile int reordonner;             /* l'interruption demande de changer de tache tout de suite */
static uint32_t prochain_id, nombre;
static int dernier_code;

/* Une tache qui dormait redevient prete (fin d'un sommeil, d'une attente, un signal...) */
static void rendre_prete(struct tache *t) {
    t->etat = PRETE;
    t->reveillee = 1;
}

/* Retire et libere les taches terminees (jamais la tache en cours) */
static void ramasser(void) {
    struct tache *prec = courante, *t = courante->suivante;
    while (t != courante) {
        if (t->etat == TERMINEE) {
            if (t == favorite) favorite = 0;
            if (t == tour) tour = 0;
            prec->suivante = t->suivante;
            /* les threads partagent memoire et processus : le dernier les libere */
            if (t->proc) {
                if (--t->proc->refs == 0) {
                    pages_detruire_espace(t->repertoire);
                    kfree(t->proc);
                }
            } else if (t->repertoire != pages_noyau()) {
                pages_detruire_espace(t->repertoire);
            }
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
    /* Blindage : une tache se sauve toujours sur SA pile du noyau. Sinon une autre
     * tache ecraserait son contexte pendant qu'elle dort (le bogue de la v0.33 que
     * l'endurance a trouve) : on s'arrete tout de suite, avec son nom, plutot que
     * de planter plus tard n'importe ou. */
    if (courante->pile && (esp < (uint32_t)courante->pile || esp >= (uint32_t)courante->pile + TAILLE_PILE)) {
        __asm__ volatile ("cli");
        console_panique();
        kprintf("\n*** LexCore : PANIQUE ***\nLa tache #%u (%s) se sauve hors de sa pile : esp=%08x, pile %08x-%08x\n",
                courante->id, courante->nom, esp, (uint32_t)courante->pile, (uint32_t)courante->pile + TAILLE_PILE);
        for (;;) __asm__ volatile ("hlt");
    }
    ramasser();

    /* Le tourniquet prend la premiere tache prete apres la courante. Mais une tache
     * qui vient de se reveiller (fin d'un sommeil, un tube, un signal...) passe devant
     * celles qui calculent : sinon elle attendrait derriere toutes, 10 ms chacune
     * (50 ms de retard pour un sleep avec six calculateurs). Comme Linux, qui favorise
     * les taches qui dorment souvent.
     * Le tourniquet garde sa place (tour) : une tache qui passe devant ne vole pas le
     * tour de celle qu'elle a doublee. Sans ca, quelques taches reveillees a chaque tic
     * affamaient pour toujours une tache prete placee juste apres elles (trouve par
     * /bin/reveil : l'enfant d'un ping-pong ne tournait plus).
     * Personne n'est affame : une tache n'est "reveillee" que jusqu'a ce qu'elle
     * tourne ; interrompue par l'horloge, elle reprend sa place au tourniquet comme les
     * autres. /bin/reveil le verifie avec un ping-pong et une ronde de trois taches. */
    uint32_t maintenant = horloge_ticks();
    if (!tour) tour = courante;
    struct tache *choix = 0, *t = tour->suivante;
    for (uint32_t i = 0; i < nombre; i++, t = t->suivante) {
        if (t->etat == ENDORMIE && (int32_t)(maintenant - t->reveil) >= 0) rendre_prete(t);
        if (!choix && t->etat == PRETE && t != inactive) choix = t;
    }
    struct tache *devant = 0;
    if (choix && !choix->reveillee) {
        t = choix->suivante;
        for (uint32_t i = 0; i < nombre; i++, t = t->suivante)
            if (t->etat == PRETE && t != inactive && t->reveillee) { devant = t; break; }
    }
    if (devant) choix = devant;                /* le tour reste a celle qui l'avait */
    else if (choix) tour = choix;
    if (!choix) choix = inactive;              /* personne a faire tourner */
    if (favorite && favorite->etat == PRETE) choix = favorite;   /* le disque vient de la reveiller */
    favorite = 0;
    choix->reveillee = 0;

    /* Registres FPU/SSE : seuls les programmes s'en servent */
    if (choix != courante) {
        if (courante->fpu && courante->etat != TERMINEE)
            __asm__ volatile ("fxsave (%0)" : : "r"(courante->fpu) : "memory");
        if (choix->fpu) __asm__ volatile ("fxrstor (%0)" : : "r"(choix->fpu) : "memory");
    }
    courante = choix;

    pages_activer(courante->repertoire);       /* changer d'espace memoire si besoin */
    if (courante->pile) tss_pile_noyau((uint32_t)courante->pile + TAILLE_PILE);
    if (courante->proc)
        for (int i = 0; i < TLS_ENTREES; i++) gdt_tls(i, courante->tls[i].base, courante->tls[i].limite);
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
    if (!t->tgid) t->tgid = t->id;            /* un nouveau processus : son propre groupe */
    t->suivante = courante->suivante;
    courante->suivante = t;
    nombre++;
    irq_restaurer(f);
}

static struct tache *nouvelle(const char *nom, uint32_t *rep, int utilisateur) {
    struct tache *t = kmalloc(sizeof *t);
    void *pile = kmalloc(TAILLE_PILE);
    if (!t || !pile) { kfree(t); kfree(pile); return 0; }
    /* Tout a zero d'abord : un champ oublie gardait ce qui trainait dans la memoire.
     * Un attend_es de 4 laisse la, et une tache en simple sommeil se reveillait a la
     * fin de n'importe quelle tache (trouve en v0.38, quand la structure a grandi). */
    zero(t, sizeof *t);
    copier_nom(t->nom, nom);
    t->pile = pile;
    t->repertoire = rep;
    t->utilisateur = utilisateur;
    t->proc = 0;
    t->fpu = 0;
    t->etat = PRETE;
    t->reveil = 0;
    t->reveillee = 0;
    t->parent = courante ? courante->tgid : 0;
    t->tgid = 0;
    t->effacer_tid = t->dernier_appel = t->nb_appels = t->tics_prog = t->tics_noyau = 0;
    for (int i = 0; i < TLS_ENTREES; i++) t->tls[i].base = t->tls[i].limite = t->tls[i].utilise = 0;
    t->doit_mourir = t->futex_attente = 0;
    for (int i = 0; i < TACHE_TENUS; i++) t->tenus[i] = 0;
    t->futex_phys = t->futex_bitset = 0;
    zero(&t->masque, sizeof t->masque);
    return t;
}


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
    proc->refs = proc->vivants = 1;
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
    zero(t, sizeof *t);                        /* voir nouvelle */
    copier_nom(t->nom, "noyau");
    t->id = prochain_id++;
    t->tgid = t->id;
    zero(&t->masque, sizeof t->masque);
    t->effacer_tid = t->dernier_appel = t->nb_appels = t->tics_prog = t->tics_noyau = 0;
    for (int i = 0; i < TLS_ENTREES; i++) t->tls[i].base = t->tls[i].limite = t->tls[i].utilise = 0;
    t->doit_mourir = t->futex_attente = 0;
    for (int i = 0; i < TACHE_TENUS; i++) t->tenus[i] = 0;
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

/* Attente d'entree/sortie : on dort au plus ms, mais tache_es_signaler nous reveille
 * des qu'un tube, une socket ou un fichier change. Le programme revérifie alors. */
static uint32_t es_generation;
uint32_t tache_es_generation(void) { return es_generation; }

/* Statistiques d'attente par appel systeme (Ctrl+T) : reveillee a temps, ou au bout du delai ? */
#define STAT_APPELS 400
static uint32_t stat_reveils[STAT_APPELS], stat_delais[STAT_APPELS], stat_dodos[STAT_APPELS];
static void stat_noter(uint32_t *tableau) {
    uint32_t a = courante->utilisateur ? courante->dernier_appel : 0;
    if (a < STAT_APPELS) tableau[a]++;
}

void tache_attendre_es(uint32_t generation, const void *cle, uint32_t ms) {
    uint32_t f = irq_couper();
    if (generation != es_generation) { irq_restaurer(f); return; }   /* deja change : on revérifie */
    courante->attend_es = 1;
    courante->attend_cle = cle;
    courante->reveil = horloge_ticks() + (ms + 9) / 10;
    courante->etat = ENDORMIE;
    tache_ceder();
    stat_noter(courante->attend_es ? stat_delais : stat_reveils);
    courante->attend_es = 0;
    irq_restaurer(f);
}

/* Reveiller ceux qui attendent cet objet, et ceux qui attendent n'importe quoi (poll, epoll).
 * cle = 0 : tout le monde (fin d'un processus, signal...). */
void tache_es_signaler(const void *cle) {
    uint32_t f = irq_couper();
    es_generation++;
    if (!courante) { irq_restaurer(f); return; }   /* une touche ou la souris, avant le multitache : personne n'attend */
    struct tache *t = courante;
    do {
        if (t->attend_es && t->etat == ENDORMIE && (!cle || !t->attend_cle || t->attend_cle == cle)) {
            rendre_prete(t);
            t->attend_es = 0;
        }
        t = t->suivante;
    } while (t != courante);
    irq_restaurer(f);
}

void tache_dormir(uint32_t ms) {
    uint32_t f = irq_couper();
    courante->reveil = horloge_ticks() + (ms + 9) / 10;
    courante->etat = ENDORMIE;
    stat_noter(stat_dodos);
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

/* Le thread en cours s'arrete. Le dernier thread d'un processus ferme ses
 * fichiers et laisse son code de sortie a son parent. (interruptions coupees) */
static void finir_thread(int code) {
    tache_es_signaler(0);                       /* waitpid, pthread_join, tubes fermes : reverifier */
    struct processus_info *p = courante->proc;
    if (p) {
        /* CLONE_CHILD_CLEARTID : pthread_join attend que ce mot passe a 0 */
        if (courante->effacer_tid && pages_utilisateur_valide(courante->repertoire, courante->effacer_tid, 4)) {
            *(volatile uint32_t *)courante->effacer_tid = 0;
            tache_futex_reveiller(courante->effacer_tid, 1, 0xFFFFFFFFu);
        }
        if (--p->vivants > 0) { courante->etat = TERMINEE; return; }   /* d'autres threads continuent */
        if (p->en_sortie) code = p->code_sortie;
    }
    dernier_code = code;
    /* Fermer les fichiers et rendre la memoire partagee peut ecrire sur le disque, donc
     * attendre (le verrou du disque, la fin d'une commande) : on n'est pas encore TERMINEE. */
    if (p) descripteurs_fermer(p, 0);          /* les tubes voient la fin */
    if (courante->repertoire) {                /* sa memoire partagee : les autres la gardent */
        pages_retirer_partagees(courante->repertoire);
        partage_ramasser();
    }
    courante->etat = TERMINEE;
    /* ses propres zombies ne seront jamais lus : on les oublie */
    for (struct zombie **z = &zombies; *z; ) {
        if ((*z)->ppid == courante->tgid) { struct zombie *x = *z; *z = x->suivant; kfree(x); }
        else z = &(*z)->suivant;
    }
    /* un processus laisse son code de sortie a son parent, s'il vit encore */
    if (courante->utilisateur && trouver(courante->parent)) {
        struct zombie *z = kmalloc(sizeof *z);
        if (z) {
            z->pid = courante->tgid; z->ppid = courante->parent; z->code = code;
            z->suivant = zombies; zombies = z;
        }
        struct tache *parent = trouver(courante->parent);
        if (parent) {
            if (parent->proc) signal_envoyer_a(parent->proc, parent->id, SIGCHLD);
            if (parent->etat == ENDORMIE && !parent->futex_attente) rendre_prete(parent);   /* wait() le voit tout de suite */
        }
    }
}

/* exit_group, signal mortel : tout le processus s'arrete. Les autres threads
 * partiront d'eux-memes en revenant vers le programme (comme SIGKILL sous Linux). */
void tache_terminer_courante(int code) {
    uint32_t f = irq_couper();
    struct processus_info *p = courante->proc;
    if (p && !p->en_sortie) {
        p->en_sortie = 1;
        p->code_sortie = code;
        struct tache *t = courante->suivante;
        for (; t != courante; t = t->suivante) {
            if (t->proc != p || t->etat == TERMINEE) continue;
            t->doit_mourir = 1;
            t->futex_attente = 0;
            if (t->etat == ENDORMIE) rendre_prete(t);
        }
    }
    finir_thread(code);
    irq_restaurer(f);
}

/* exit (pas exit_group) : seulement ce thread, sauf s'il est le dernier */
void tache_terminer_thread(int code) {
    uint32_t f = irq_couper();
    if (courante->proc && courante->proc->vivants > 1 && !courante->proc->en_sortie) finir_thread(code);
    else tache_terminer_courante(code);
    irq_restaurer(f);
}

int tache_doit_mourir(void) { return courante->doit_mourir; }
void **tache_tenus(void) { return courante->tenus; }

/* Peut-on s'endormir ici (attendre le disque) ? Pas avant l'ordonnanceur, pas la tache
 * inactive (elle doit toujours pouvoir tourner), pas un thread deja termine. */
int tache_peut_dormir(void) {
    return ordonnanceur && courante && courante != inactive && courante->etat != TERMINEE;
}

/* waitpid : pid = -1 pour n'importe quel enfant. Renvoie le pid de l'enfant
 * termine, 0 si aucun n'est fini (sans_attente), ou -10 (ECHILD) sans enfant. */
int tache_attendre_enfant(int pid, int *code, int sans_attente) {
    for (;;) {
        uint32_t gen_es = tache_es_generation();
        uint32_t f = irq_couper();
        for (struct zombie **z = &zombies; *z; z = &(*z)->suivant) {
            struct zombie *x = *z;
            if (x->ppid == courante->tgid && (pid == -1 || (uint32_t)pid == x->pid)) {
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
            if (t->parent == courante->tgid && t->etat != TERMINEE && t->utilisateur &&
                (pid == -1 || (uint32_t)pid == t->tgid)) enfants++;
            t = t->suivante;
        } while (t != courante);
        irq_restaurer(f);
        if (!enfants) return -10;
        if (sans_attente) return 0;
        if (signal_interrompt()) return -4;      /* EINTR */
        tache_attendre_es(gen_es, 0, 10);
    }
}

void tache_sortir(void) {
    irq_couper();
    tache_terminer_courante(0);
    tache_ceder();
    for (;;) __asm__ volatile ("hlt");       /* jamais atteint */
}

uint32_t tache_id(void)     { return courante->id; }
uint32_t tache_tgid(void)   { return courante->tgid; }
const char *tache_nom(void) { return courante->nom; }
void tache_nommer(const char *nom) {
    uint32_t i = 0;
    for (; nom[i] && i < sizeof courante->nom - 1; i++) courante->nom[i] = nom[i];
    courante->nom[i] = 0;
}
struct masque_thread *tache_masque(void) { return &courante->masque; }
void     tache_effacer_tid(uint32_t adresse) { courante->effacer_tid = adresse; }
void     tache_tls_definir(int i, uint32_t base, uint32_t limite, int utilise) {
    courante->tls[i].base = utilise ? base : 0;
    courante->tls[i].limite = utilise ? limite : 0;
    courante->tls[i].utilise = (uint32_t)utilise;
    gdt_tls(i, courante->tls[i].base, courante->tls[i].limite);
}
int      tache_tls_libre(void) {
    for (int i = 0; i < TLS_ENTREES; i++) if (!courante->tls[i].utilise) return i;
    return -1;
}
uint32_t tache_dernier_appel(void) { return courante->dernier_appel; }
void     tache_noter_appel(uint32_t numero) { courante->dernier_appel = numero; courante->nb_appels++; }
uint32_t tache_nombre(void) { return nombre; }
int      tache_dernier_code(void) { return dernier_code; }
uint32_t *tache_repertoire(void) { return courante->repertoire; }
struct processus_info *tache_processus(void) { return courante->proc; }

static const struct identite identite_racine;   /* tout a 0 : root */
const struct identite *identite_courante(void) {
    return courante && courante->proc ? &courante->proc->id : &identite_racine;
}

const struct enclos *enclos_courant(void) {
    return courante && courante->proc && courante->proc->enclos.nb ? &courante->proc->enclos : 0;
}

int identite_membre(const struct identite *i, uint32_t gid) {
    if (i->egid == gid) return 1;
    for (uint32_t k = 0; k < i->nb_groupes && k < GROUPES_MAX; k++) if (i->groupes[k] == gid) return 1;
    return 0;
}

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
    else for (;;) {
        uint32_t gen_es = tache_es_generation();
        if (!tache_existe(id)) break;
        tache_attendre_es(gen_es, 0, 10);
    }
}

uint32_t tache_parent(void) { return courante->parent; }

uint32_t tache_prochain_id(void) { return prochain_id; }

uint32_t tache_tgid_de(uint32_t id) {
    struct tache *t = trouver(id);
    return t && t->proc ? t->tgid : 0;
}

struct processus_info *tache_processus_de(uint32_t id) {
    struct tache *t = trouver(id);
    return t ? t->proc : 0;
}

void tache_reveiller(uint32_t id) {
    struct tache *t = trouver(id);
    if (t && t->etat == ENDORMIE) { rendre_prete(t); t->futex_attente = 0; }
}

/* Un signal pour un processus : reveiller tous ses threads endormis */
struct masque_thread *tache_masque_de(uint32_t id) {
    struct tache *t = trouver(id);
    return t && t->proc ? &t->masque : 0;
}

/* Depuis une interruption (fin d'une commande du disque) : la tache reprend tout de
 * suite, au lieu d'attendre le prochain tic (10 ms) pendant que les autres finissent leur tour. */
void tache_reveiller_vite(uint32_t id) {
    struct tache *t = trouver(id);
    if (t && t->etat == ENDORMIE) {
        rendre_prete(t);
        t->futex_attente = 0;
        favorite = t;
        reordonner = 1;
    }
}

int tache_reordonner(void) {
    int r = reordonner;
    reordonner = 0;
    return r;
}

void tache_reveiller_thread(uint32_t id) {
    uint32_t f = irq_couper();
    struct tache *t = trouver(id);
    if (t && t->etat == ENDORMIE) { rendre_prete(t); t->futex_attente = 0; }
    irq_restaurer(f);
}

void tache_reveiller_processus(struct processus_info *p) {
    uint32_t f = irq_couper();
    struct tache *t = courante;
    do {
        if (t->proc == p && t->etat == ENDORMIE) { rendre_prete(t); t->futex_attente = 0; }
        t = t->suivante;
    } while (t != courante);
    irq_restaurer(f);
}

int tache_est_enfant(uint32_t id) {
    struct tache *t = trouver(id);
    return t && t->parent == courante->tgid;
}

void tache_pour_chaque_processus(visite_processus f, void *ctx) {
    uint32_t fl = irq_couper();
    struct tache *t = courante;
    do {
        /* un seul passage par processus, meme s'il a plusieurs threads */
        if (t->proc && t->etat != TERMINEE && (t->id == t->tgid || !trouver(t->tgid))) f(t->id, t->proc, ctx);
        t = t->suivante;
    } while (t != courante);
    irq_restaurer(fl);
}

uint32_t *tache_repertoire_de(uint32_t id) {
    struct tache *t = trouver(id);
    return t ? t->repertoire : 0;
}

/* Chaque tic d'horloge (interruption) : ITIMER_REAL de tous les processus,
 * ITIMER_VIRTUAL (temps passe dans le programme) et ITIMER_PROF (programme + noyau)
 * de celui qui tourne. */
/* Temps processeur, en tics de 10 ms : pour /proc/stat */
static uint32_t tics_utilisateur, tics_noyau, tics_inactifs;
#define ECHANTILLONS 8192                      /* 512 Ko de code noyau */
static uint16_t echantillons[ECHANTILLONS];
void tache_temps_processeur(uint32_t *utilisateur, uint32_t *noyau, uint32_t *inactif) {
    *utilisateur = tics_utilisateur; *noyau = tics_noyau; *inactif = tics_inactifs;
}

void tache_tic(struct registres *r) {
    if (!courante) return;
    if (courante == inactive) tics_inactifs++;
    else if ((r->cs & 3) == 3) { tics_utilisateur++; courante->tics_prog++; }
    else {
        tics_noyau++;
        courante->tics_noyau++;
        uint32_t case_ = (r->eip - 0xC0100000u) >> 6;   /* ou travaille le noyau, par tranches de 64 octets */
        if (case_ < ECHANTILLONS) echantillons[case_]++;
    }
    /* RLIMIT_CPU : SIGXCPU a la limite douce puis chaque seconde, SIGKILL a la dure (comme Linux) */
    if (courante != inactive && courante->proc && courante->etat != TERMINEE) {
        struct processus_info *p = courante->proc;
        uint32_t secondes = ++p->tics_cpu / 100;
        if (p->tics_cpu % 100 == 0) {
            if ((uint64_t)secondes >= p->limites[RLIMIT_CPU].dure) signal_envoyer_a(p, courante->id, 9);
            else if ((uint64_t)secondes >= p->limites[RLIMIT_CPU].douce) signal_envoyer_a(p, courante->id, 24);
        }
    }
    uint32_t maintenant = horloge_ticks();
    struct tache *t = courante;
    for (uint32_t i = 0; i < nombre; i++, t = t->suivante) {
        if (!t->proc || t->etat == TERMINEE) continue;
        struct minuterie *m = &t->proc->minuteries[0];
        if (m->valeur && (int32_t)(maintenant - m->valeur) >= 0) {
            m->valeur = m->intervalle ? maintenant + m->intervalle : 0;
            signal_envoyer_a(t->proc, t->id, 14);           /* SIGALRM */
        }
    }
    if (courante->proc && courante->etat != TERMINEE) {
        for (int w = 1; w <= 2; w++) {
            struct minuterie *m = &courante->proc->minuteries[w];
            if (w == 1 && (r->cs & 3) != 3) continue;       /* VIRTUAL : seulement dans le programme */
            if (m->valeur && --m->valeur == 0) {
                m->valeur = m->intervalle;
                signal_envoyer_a(courante->proc, courante->id, w == 1 ? 26 : 27);   /* SIGVTALRM, SIGPROF */
            }
        }
    }
}

/* fork : copie complete du processus en cours (memoire, fichiers, FPU) ;
 * l'enfant reprend au meme endroit avec eax = 0. */
/* vfork / posix_spawn : le parent dort tant que l'enfant n'a ni execve ni fini */
void tache_attendre_vfork(uint32_t id) {
    for (;;) {
        uint32_t gen_es = tache_es_generation();
        uint32_t f = irq_couper();
        struct tache *t = trouver(id);
        int encore = t && t->etat != TERMINEE && t->vfork;
        irq_restaurer(f);
        if (!encore) return;
        tache_attendre_es(gen_es, 0, 10);
    }
}

int tache_fork_pile(struct registres *r, uint32_t pile, int vfork) {
    int id = tache_fork(r);
    if (id < 0) return id;
    uint32_t f = irq_couper();
    struct tache *t = trouver((uint32_t)id);
    if (t) {
        struct registres *e = (struct registres *)t->esp;
        if (pile) e->esp_utilisateur = pile;   /* clone : l'enfant part sur la pile donnee */
        t->vfork = vfork;
    }
    irq_restaurer(f);
    return id;
}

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
    proc->refs = proc->vivants = 1;            /* seul le thread qui appelle fork est copie */
    proc->en_sortie = 0;
    for (int i = 0; i < 3; i++) proc->minuteries[i].valeur = proc->minuteries[i].intervalle = 0;   /* pas heritees */
    proc->tics_cpu = 0;                        /* les limites sont heritees, pas le temps deja use */
    descripteurs_dupliquer(proc);              /* l'enfant partage les fichiers et tubes ouverts */
    t->proc = proc;
    for (int i = 0; i < TLS_ENTREES; i++) t->tls[i] = courante->tls[i];
    t->masque = courante->masque;              /* l'enfant herite du masque du thread qui fork */
    t->masque.suspendu = 0;
    t->masque.attente = 0;                     /* mais pas de ses signaux en attente */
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
    courante->vfork = 0;                       /* le parent de vfork peut repartir */
    tache_es_signaler(0);
    courante->repertoire = c->repertoire;
    pages_activer(c->repertoire);
    pages_detruire_espace(ancien);
    copier_nom(courante->nom, nom);
    descripteurs_fermer(courante->proc, 1);    /* ceux marques FD_CLOEXEC */
    signaux_execve(&courante->proc->signaux);
    processus_reinitialiser_memoire(courante->proc, c);
    courante->effacer_tid = 0;
    courante->masque.alt_sp = courante->masque.alt_taille = 0;   /* execve : plus de pile de secours */
    courante->masque.alt_drapeaux = 2;
    for (int i = 0; i < TLS_ENTREES; i++) {
        courante->tls[i].base = courante->tls[i].limite = courante->tls[i].utilise = 0;
        gdt_tls(i, 0, 0);
    }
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
        kprintf("  #%u %s (%s%s)", t->id, t->nom, noms_etats[t->etat],
                !t->utilisateur ? "" : t->proc && t->proc->monde ? ", programme Windows" : ", programme Linux");
        if (t->utilisateur && t->tgid != t->id) kprintf(" thread de %u", t->tgid);
        if (t->utilisateur && t != courante) kprintf(" appel %u", t->dernier_appel);   /* ou il attend */
        if (t->utilisateur) kprintf(", %u appels, %u0 ms prog, %u0 ms noyau", t->nb_appels, t->tics_prog, t->tics_noyau);
        if (t->futex_attente) kprintf(" futex");
        kprintf("%s\n", t == courante ? " <- en cours" : "");
        t = t->suivante;
    } while (t != courante);
    kprintf("  temps : %u0 ms programmes, %u0 ms noyau, %u0 ms inactif\n", tics_utilisateur, tics_noyau, tics_inactifs);
    for (int rang = 0; rang < 12; rang++) {    /* les endroits les plus chauds du noyau */
        uint32_t meilleur = 0;
        for (uint32_t i = 1; i < ECHANTILLONS; i++) if (echantillons[i] > echantillons[meilleur]) meilleur = i;
        if (!echantillons[meilleur]) break;
        kprintf("  chaud %x : %u tics\n", 0xC0100000u + (meilleur << 6), echantillons[meilleur]);
        echantillons[meilleur] = 0;
    }
    for (uint32_t a = 0; a < STAT_APPELS; a++)
        if (stat_reveils[a] || stat_delais[a] || stat_dodos[a])
            kprintf("  attentes appel %u : %u reveils, %u fins de delai, %u sommeils\n",
                    a, stat_reveils[a], stat_delais[a], stat_dodos[a]);
    irq_restaurer(f);
}

/* ---------- Threads (clone avec CLONE_VM | CLONE_THREAD) ----------
 * Le nouveau thread partage la memoire, les fichiers et les signaux du
 * processus ; il a sa propre pile, ses registres et son TLS (%gs). */
int tache_creer_thread(struct registres *r, uint32_t pile, int tls_index, uint32_t tls_base,
                       uint32_t tls_limite, uint32_t parent_tid, uint32_t enfant_tid, uint32_t effacer) {
    struct processus_info *p = courante->proc;
    if (!p || p->en_sortie) return -1;
    struct tache *t = nouvelle(courante->nom, courante->repertoire, 1);
    uint8_t *fpu = fpu_disponible ? kmalloc(512) : 0;
    if (!t || (fpu_disponible && !fpu)) {
        if (t) { kfree(t->pile); kfree(t); }
        kfree(fpu);
        return -1;
    }
    t->proc = p;
    t->tgid = courante->tgid;
    t->parent = courante->parent;
    t->fpu = fpu;
    if (fpu) __asm__ volatile ("fxsave (%0)" : : "r"(fpu) : "memory");
    for (int i = 0; i < TLS_ENTREES; i++) t->tls[i] = courante->tls[i];   /* herites, comme Linux */
    if (tls_index >= 0) {                      /* CLONE_SETTLS : celui-la est neuf */
        t->tls[tls_index].base = tls_base;
        t->tls[tls_index].limite = tls_limite;
        t->tls[tls_index].utilise = 1;
    }
    t->effacer_tid = effacer;
    t->masque = courante->masque;              /* le nouveau thread herite du masque de son createur */
    t->masque.suspendu = 0;
    t->masque.attente = 0;
    t->masque.alt_sp = t->masque.alt_taille = 0;   /* mais pas de la pile de secours (comme Linux) */
    t->masque.alt_drapeaux = 2;

    struct registres *e = (struct registres *)((uint8_t *)t->pile + TAILLE_PILE) - 1;
    *e = *r;
    e->eax = 0;                                /* clone() renvoie 0 dans le nouveau thread */
    if (pile) e->esp_utilisateur = pile;
    t->esp = (uint32_t)e;

    /* son numero est ecrit avant qu'il puisse tourner */
    uint32_t f = irq_couper();
    uint32_t tid = prochain_id;
    if (parent_tid) *(volatile uint32_t *)parent_tid = tid;
    if (enfant_tid) *(volatile uint32_t *)enfant_tid = tid;
    p->refs++;
    p->vivants++;
    inserer(t);
    irq_restaurer(f);
    return (int)tid;
}

/* ---------- futex : attendre qu'un mot de la memoire change ----------
 * La cle est l'adresse PHYSIQUE du mot : deux threads (ou deux processus
 * qui partagent une page) qui voient le meme mot se retrouvent. */
int tache_futex_attendre(uint32_t adresse, uint32_t attendu, uint32_t ms, uint32_t bitset) {
    uint32_t phys = pages_traduire_dans(courante->repertoire, adresse);
    if (!phys) return -14;                     /* EFAULT */
    uint32_t f = irq_couper();
    if (*(volatile uint32_t *)adresse != attendu) { irq_restaurer(f); return -11; }   /* EAGAIN */
    courante->futex_phys = phys;
    courante->futex_bitset = bitset;
    courante->futex_attente = 1;
    courante->reveil = horloge_ticks() + (ms == FUTEX_TOUJOURS ? 0x3FFFFFFFu : (ms + 9) / 10);
    uint32_t limite = courante->reveil;
    courante->etat = ENDORMIE;
    tache_ceder();
    int reveillee = !courante->futex_attente;
    stat_noter(reveillee ? stat_reveils : stat_delais);
    courante->futex_attente = 0;
    irq_restaurer(f);
    if (reveillee && !courante->doit_mourir) return 0;
    if (signal_interrompt()) return -4;       /* EINTR */
    if (ms != FUTEX_TOUJOURS && (int32_t)(horloge_ticks() - limite) >= 0) return -110;   /* ETIMEDOUT */
    return 0;                                  /* reveil sans raison : le programme reverifie */
}

int tache_futex_reveiller(uint32_t adresse, int combien, uint32_t bitset) {
    uint32_t phys = pages_traduire_dans(courante->repertoire, adresse);
    if (!phys) return -14;
    uint32_t f = irq_couper();
    int n = 0;
    struct tache *t = courante;
    do {
        if (n >= combien) break;
        if (t->futex_attente && t->futex_phys == phys && (t->futex_bitset & bitset)) {
            t->futex_attente = 0;
            if (t->etat == ENDORMIE) rendre_prete(t);
            n++;
        }
        t = t->suivante;
    } while (t != courante);
    irq_restaurer(f);
    return n;
}

/* FUTEX_REQUEUE : reveiller "combien" attentes, deplacer jusqu'a "deplacer" autres vers adresse2 */
int tache_futex_deplacer(uint32_t adresse, int combien, uint32_t adresse2, int deplacer) {
    uint32_t phys = pages_traduire_dans(courante->repertoire, adresse);
    uint32_t phys2 = pages_traduire_dans(courante->repertoire, adresse2);
    if (!phys || !phys2) return -14;
    uint32_t f = irq_couper();
    int n = 0, d = 0;
    struct tache *t = courante;
    do {
        if (t->futex_attente && t->futex_phys == phys) {
            if (n < combien) {
                t->futex_attente = 0;
                if (t->etat == ENDORMIE) rendre_prete(t);
                n++;
            } else if (d < deplacer) {
                t->futex_phys = phys2;
                d++;
            }
        }
        t = t->suivante;
    } while (t != courante);
    irq_restaurer(f);
    return n + d;
}
