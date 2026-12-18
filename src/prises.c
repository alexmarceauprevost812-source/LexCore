/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - prises Unix (sockets AF_UNIX)
 *
 * Une connexion = deux canaux, un par sens. Un canal est une file de morceaux ;
 * un morceau porte des octets et, parfois, des descripteurs (SCM_RIGHTS).
 *
 * Descripteurs « en vol » : quand un programme envoie un descripteur, le morceau
 * garde une reference sur l'objet. Meme si l'envoyeur le ferme aussitot, l'objet
 * vit jusqu'a ce que le destinataire le recoive... ou ferme sa prise sans lire :
 * les morceaux jamais lus rendent alors leurs references.
 *
 * Limite : une prise envoyee dans sa propre connexion et jamais lue n'est jamais
 * liberee (Linux a un ramasse-miettes pour ce cas ; LexCore pas encore). */
#include "prises.h"
#include "memoire.h"
#include "tache.h"
#include "io.h"
#include "signaux.h"

#define EINTR        4
#define EAGAIN       11
#define ENOMEM       12
#define EINVAL       22
#define EPIPE        32
#define EMSGSIZE     90
#define EOPNOTSUPP   95
#define EADDRINUSE   98
#define EISCONN      106
#define ENOTCONN     107
#define ECONNREFUSED 111

#define CANAL_MAX (64 * 1024)   /* octets en attente par sens */
#define FILE_MAX  64            /* connexions en attente d'accept */

#define POLLIN   0x001
#define POLLOUT  0x004
#define POLLERR  0x008
#define POLLHUP  0x010
#define POLLRDHUP 0x2000

enum { NEUVE, ECOUTE, CONNECTEE };

struct morceau {
    struct morceau *suivant;
    uint32_t taille, lu;
    int nfds;
    struct objet *fds[PRISE_FDS_MAX];
    uint8_t donnees[];
};

struct canal {
    struct morceau *tete, *queue;
    uint32_t octets;
    int lecteur, ecrivain;              /* les deux bouts encore ouverts ? */
    uint32_t arrivees, departs;         /* fronts pour epoll : octets arrives / lus */
};

struct prise {
    int type, etat;
    struct canal *entree, *sortie;      /* on lit l'une, on ecrit l'autre */
    char nom[PRISE_NOM_MAX];
    uint32_t nom_longueur;
    char nom_pair[PRISE_NOM_MAX];
    uint32_t nom_pair_longueur;
    uint32_t pid, pid_pair;
    struct prise *file[FILE_MAX];       /* ECOUTE : connexions pas encore acceptees */
    int n_file, file_max;
    struct prise *suivante_nommee;
    uint32_t evenements;                /* connexions arrivees (ECOUTE) */
};

static struct prise *nommees;           /* prises qui ont un nom (bind) */

static void zero(void *p, uint32_t n) { uint8_t *o = p; while (n--) *o++ = 0; }
static void copier(void *d, const void *s, uint32_t n) {
    uint8_t *a = d; const uint8_t *b = s;
    while (n--) *a++ = *b++;
}
static int memes(const char *a, uint32_t la, const char *b, uint32_t lb) {
    if (la != lb) return 0;
    for (uint32_t i = 0; i < la; i++) if (a[i] != b[i]) return 0;
    return 1;
}

static struct prise *nouvelle_prise(int type) {
    struct prise *p = kmalloc(sizeof *p);
    if (!p) return 0;
    zero(p, sizeof *p);
    p->type = type;
    p->pid = p->pid_pair = tache_tgid();
    return p;
}

static struct canal *nouveau_canal(void) {
    struct canal *c = kmalloc(sizeof *c);
    if (!c) return 0;
    zero(c, sizeof *c);
    c->lecteur = c->ecrivain = 1;
    return c;
}

static struct objet *envelopper(struct prise *p, int drapeaux) {
    struct objet *o = objet_nouveau(OBJ_PRISE, 2 | (drapeaux & 04000));   /* O_RDWR, O_NONBLOCK */
    if (o) o->prise = p;
    return o;
}

/* Rendre les references des morceaux (jamais lus) d'une liste deja detachee */
static void jeter_morceaux(struct morceau *m) {
    while (m) {
        struct morceau *s = m->suivant;
        for (int i = 0; i < m->nfds; i++) objet_lacher(m->fds[i]);
        kfree(m);
        m = s;
    }
}

/* Un bout du canal se ferme ; le canal disparait avec son dernier bout */
static void fermer_bout(struct canal *c, int lecteur) {
    if (!c) return;
    struct morceau *a_jeter = 0;
    uint32_t f = irq_couper();
    if (lecteur) c->departs++; else c->arrivees++;   /* l'autre bout le voit */
    tache_es_signaler(c);
    if (lecteur) {
        c->lecteur = 0;
        a_jeter = c->tete;                 /* plus personne ne les lira */
        c->tete = c->queue = 0;
        c->octets = 0;
    } else {
        c->ecrivain = 0;
    }
    int fini = !c->lecteur && !c->ecrivain;
    irq_restaurer(f);
    jeter_morceaux(a_jeter);               /* hors section critique : peut fermer d'autres prises */
    if (fini) kfree(c);
}

int prise_creer(int type, int drapeaux, struct objet **o) {
    if (type != PRISE_FLUX && type != PRISE_DATAGRAMME && type != PRISE_PAQUETS) return -EINVAL;
    struct prise *p = nouvelle_prise(type);
    if (!p) return -ENOMEM;
    *o = envelopper(p, drapeaux);
    if (!*o) { kfree(p); return -ENOMEM; }
    return 0;
}

/* Relier deux prises : a ecrit dans c1 que b lit, b ecrit dans c2 que a lit */
static int relier(struct prise *a, struct prise *b) {
    struct canal *c1 = nouveau_canal(), *c2 = nouveau_canal();
    if (!c1 || !c2) { kfree(c1); kfree(c2); return -ENOMEM; }
    a->sortie = b->entree = c1;
    b->sortie = a->entree = c2;
    a->etat = b->etat = CONNECTEE;
    return 0;
}

int prise_paire(int type, int drapeaux, struct objet **oa, struct objet **ob) {
    if (type != PRISE_FLUX && type != PRISE_DATAGRAMME && type != PRISE_PAQUETS) return -EINVAL;
    struct prise *a = nouvelle_prise(type), *b = nouvelle_prise(type);
    if (!a || !b || relier(a, b) < 0) { kfree(a); kfree(b); return -ENOMEM; }
    *oa = envelopper(a, drapeaux);
    *ob = envelopper(b, drapeaux);
    if (!*oa || !*ob) {
        kfree(*oa); kfree(*ob);
        kfree(a->entree); kfree(a->sortie); kfree(a); kfree(b);
        return -ENOMEM;
    }
    return 0;
}

void prise_detruire(struct prise *p) {
    uint32_t f = irq_couper();
    for (struct prise **x = &nommees; *x; x = &(*x)->suivante_nommee)
        if (*x == p) { *x = p->suivante_nommee; break; }
    int n = p->n_file;
    p->n_file = 0;
    irq_restaurer(f);
    for (int i = 0; i < n; i++) prise_detruire(p->file[i]);   /* connexions jamais acceptees */
    fermer_bout(p->entree, 1);
    fermer_bout(p->sortie, 0);
    kfree(p);
}

int prise_lier(struct prise *p, const char *nom, uint32_t longueur) {
    if (p->nom_longueur) return -EINVAL;
    if (!longueur || longueur > PRISE_NOM_MAX) return -EINVAL;
    uint32_t f = irq_couper();
    for (struct prise *x = nommees; x; x = x->suivante_nommee)
        if (memes(x->nom, x->nom_longueur, nom, longueur)) { irq_restaurer(f); return -EADDRINUSE; }
    copier(p->nom, nom, longueur);
    p->nom_longueur = longueur;
    p->suivante_nommee = nommees;
    nommees = p;
    irq_restaurer(f);
    return 0;
}

int prise_ecouter(struct prise *p, int file_max) {
    if (p->type == PRISE_DATAGRAMME) return -EOPNOTSUPP;
    if (p->etat == CONNECTEE) return -EINVAL;
    if (file_max < 1) file_max = 1;
    if (file_max > FILE_MAX) file_max = FILE_MAX;
    p->file_max = file_max;
    p->etat = ECOUTE;
    p->pid = tache_tgid();
    return 0;
}

/* Connexion ratee : les deux canaux tout neufs ne servent a personne */
static void abandonner(struct prise *p, struct prise *serveur) {
    kfree(p->entree);
    kfree(p->sortie);
    p->entree = p->sortie = 0;
    p->etat = NEUVE;
    kfree(serveur);
}

int prise_connecter(struct prise *p, const char *nom, uint32_t longueur, int sans_attente) {
    if (p->etat == CONNECTEE) return -EISCONN;
    if (p->etat == ECOUTE) return -EINVAL;
    if (p->type == PRISE_DATAGRAMME) return -EOPNOTSUPP;   /* datagrammes nommes : pas encore */
    struct prise *serveur = nouvelle_prise(p->type);
    if (!serveur || relier(p, serveur) < 0) { kfree(serveur); p->etat = NEUVE; return -ENOMEM; }
    for (;;) {
        uint32_t gen_es = tache_es_generation();
        uint32_t f = irq_couper();
        struct prise *ecoute = 0;
        for (struct prise *x = nommees; x; x = x->suivante_nommee)
            if (memes(x->nom, x->nom_longueur, nom, longueur)) ecoute = x;
        if (!ecoute || ecoute->etat != ECOUTE || ecoute->type != p->type) {
            irq_restaurer(f);
            abandonner(p, serveur);
            return -ECONNREFUSED;              /* personne n'ecoute sous ce nom */
        }
        if (ecoute->n_file < ecoute->file_max) {
            copier(serveur->nom, ecoute->nom, ecoute->nom_longueur);
            serveur->nom_longueur = ecoute->nom_longueur;
            copier(p->nom_pair, ecoute->nom, ecoute->nom_longueur);
            p->nom_pair_longueur = ecoute->nom_longueur;
            copier(serveur->nom_pair, p->nom, p->nom_longueur);
            serveur->nom_pair_longueur = p->nom_longueur;
            serveur->pid_pair = tache_tgid();
            p->pid_pair = ecoute->pid;
            ecoute->file[ecoute->n_file++] = serveur;
            ecoute->evenements++;
            tache_es_signaler(ecoute);
            irq_restaurer(f);
            return 0;
        }
        irq_restaurer(f);
        if (sans_attente) { abandonner(p, serveur); return -EAGAIN; }
        if (signal_interrompt()) { abandonner(p, serveur); return -EINTR; }
        tache_attendre_es(gen_es, 0, 10);
    }
}

int prise_accepter(struct prise *p, int drapeaux, struct objet **nouvelle, int sans_attente) {
    if (p->etat != ECOUTE) return -EINVAL;
    for (;;) {
        uint32_t gen_es = tache_es_generation();
        uint32_t f = irq_couper();
        if (p->n_file) {
            struct prise *s = p->file[0];
            for (int i = 1; i < p->n_file; i++) p->file[i - 1] = p->file[i];
            p->n_file--;
            irq_restaurer(f);
            s->pid = tache_tgid();
            *nouvelle = envelopper(s, drapeaux);
            if (!*nouvelle) { prise_detruire(s); return -ENOMEM; }
            return 0;
        }
        irq_restaurer(f);
        if (sans_attente) return -EAGAIN;
        if (signal_interrompt()) return -EINTR;
        tache_attendre_es(gen_es, p, 10);
    }
}

static int garde_messages(struct prise *p) { return p->type != PRISE_FLUX; }

int prise_envoyer(struct prise *p, const uint8_t *src, uint32_t taille,
                  struct objet **fds, int nfds, int sans_attente) {
    if (p->etat != CONNECTEE || !p->sortie) return -ENOTCONN;
    if (nfds > PRISE_FDS_MAX) return -EINVAL;
    struct canal *c = p->sortie;
    if (garde_messages(p) && taille > CANAL_MAX) return -EMSGSIZE;
    uint32_t envoye = 0;
    int fds_partis = 0;
    do {
        uint32_t gen_es = tache_es_generation();
        uint32_t f = irq_couper();
        if (!c->lecteur || !c->ecrivain) { irq_restaurer(f); return envoye ? (int)envoye : -EPIPE; }
        uint32_t place = CANAL_MAX > c->octets ? CANAL_MAX - c->octets : 0;
        uint32_t reste = taille - envoye;
        uint32_t n = garde_messages(p) ? (place >= reste ? reste : 0) : (reste < place ? reste : place);
        int possible = garde_messages(p) ? place >= reste : (n > 0 || reste == 0);
        irq_restaurer(f);
        if (!possible) {
            if (sans_attente) return envoye ? (int)envoye : -EAGAIN;
            if (signal_interrompt()) return envoye ? (int)envoye : -EINTR;
            tache_attendre_es(gen_es, c, 10);
            continue;
        }
        struct morceau *m = kmalloc(sizeof *m + n);
        if (!m) return envoye ? (int)envoye : -ENOMEM;
        m->suivant = 0;
        m->taille = n;
        m->lu = 0;
        m->nfds = 0;
        copier(m->donnees, src + envoye, n);
        if (!fds_partis) {                     /* les descripteurs voyagent avec le 1er octet */
            for (int i = 0; i < nfds; i++) m->fds[i] = objet_prendre(fds[i]);
            m->nfds = nfds;
            fds_partis = 1;
        }
        f = irq_couper();
        if (c->queue) c->queue->suivant = m; else c->tete = m;
        c->queue = m;
        c->octets += n;
        c->arrivees++;
        tache_es_signaler(c);
        irq_restaurer(f);
        envoye += n;
    } while (envoye < taille);
    return (int)envoye;
}

int prise_recevoir(struct prise *p, uint8_t *dest, uint32_t taille, struct objet **fds, int *nfds,
                   int sans_attente, int peek, int tout_attendre, int *tronque) {
    *nfds = 0;
    *tronque = 0;
    if (p->etat != CONNECTEE || !p->entree) return p->type == PRISE_FLUX ? -ENOTCONN : 0;
    struct canal *c = p->entree;
    uint32_t recu = 0;
    for (;;) {
        uint32_t gen_es = tache_es_generation();
        uint32_t f = irq_couper();
        if (c->tete && (recu == 0 || c->tete->nfds == 0)) {
            if (garde_messages(p)) {           /* un message entier, le reste est perdu */
                struct morceau *m = c->tete;
                uint32_t n = m->taille < taille ? m->taille : taille;
                copier(dest, m->donnees, n);
                if (m->taille > taille) *tronque = 1;
                for (int i = 0; i < m->nfds; i++) fds[i] = peek ? objet_prendre(m->fds[i]) : m->fds[i];
                *nfds = m->nfds;
                if (!peek) {
                    c->tete = m->suivant;
                    if (!c->tete) c->queue = 0;
                    c->octets -= m->taille;
                    c->departs++;
                    tache_es_signaler(c);
                    kfree(m);
                }
                irq_restaurer(f);
                return (int)n;
            }
            /* flot : on prend tant qu'il y a des octets, sans depasser un morceau
             * qui porte des descripteurs (ils restent avec leur premier octet) */
            struct morceau *m = c->tete;
            uint32_t pos = m->lu;
            int premier = 1;
            while (m && recu < taille && (premier || m->nfds == 0)) {
                if (premier && pos == m->lu && m->nfds && *nfds == 0) {
                    for (int i = 0; i < m->nfds; i++) fds[i] = peek ? objet_prendre(m->fds[i]) : m->fds[i];
                    *nfds = m->nfds;
                    if (!peek) m->nfds = 0;
                }
                uint32_t dispo = m->taille - pos, n = taille - recu < dispo ? taille - recu : dispo;
                copier(dest + recu, m->donnees + pos, n);
                recu += n;
                pos += n;
                if (!peek) {
                    m->lu = pos;
                    c->octets -= n;
                    c->departs++;
                    tache_es_signaler(c);
                    if (m->lu == m->taille) {
                        c->tete = m->suivant;
                        if (!c->tete) c->queue = 0;
                        kfree(m);
                        m = c->tete;
                        pos = m ? m->lu : 0;
                    }
                } else if (pos == m->taille) {
                    m = m->suivant;
                    pos = m ? m->lu : 0;
                }
                premier = 0;
            }
            irq_restaurer(f);
            if (!tout_attendre || recu >= taille || peek || *nfds) return (int)recu;
            continue;
        }
        int fini = !c->ecrivain || (recu && c->tete);   /* ou : le suivant porte des descripteurs */
        irq_restaurer(f);
        if (fini) return (int)recu;            /* 0 = l'autre bout est ferme */
        if (recu && !tout_attendre) return (int)recu;
        if (sans_attente) return recu ? (int)recu : -EAGAIN;
        if (signal_interrompt()) return recu ? (int)recu : -EINTR;
        tache_attendre_es(gen_es, c, 10);
    }
}

int prise_fermer_sens(struct prise *p, int lecture, int ecriture) {
    if (p->etat != CONNECTEE) return -ENOTCONN;
    if (lecture && p->entree) { fermer_bout(p->entree, 1); p->entree = 0; }
    if (ecriture && p->sortie) { fermer_bout(p->sortie, 0); p->sortie = 0; }
    return 0;
}

uint16_t prise_etat_poll(struct prise *p) {
    uint16_t r = 0;
    uint32_t f = irq_couper();
    if (p->etat == ECOUTE) {
        if (p->n_file) r |= POLLIN;
    } else if (p->etat == CONNECTEE) {
        struct canal *e = p->entree, *s = p->sortie;
        if (e && e->tete) r |= POLLIN;
        if (!e || !e->ecrivain) r |= POLLIN | POLLRDHUP;
        if (s && s->lecteur && s->octets < CANAL_MAX) r |= POLLOUT;
        if ((!e || !e->ecrivain) && (!s || !s->lecteur)) r |= POLLHUP;
    } else {
        r |= POLLOUT | POLLHUP;                /* comme Linux pour une prise flux neuve */
    }
    irq_restaurer(f);
    return r;
}

uint32_t prise_evenements(struct prise *p, int sortie) {
    if (sortie) return p->sortie ? p->sortie->departs : 0;
    return p->evenements + (p->entree ? p->entree->arrivees : 0);
}

uint32_t prise_octets_en_attente(struct prise *p) { return p->entree ? p->entree->octets : 0; }
int prise_type(struct prise *p) { return p->type; }
int prise_ecoute(struct prise *p) { return p->etat == ECOUTE; }
uint32_t prise_pid_pair(struct prise *p) { return p->pid_pair; }

uint32_t prise_nom(struct prise *p, char *nom) {
    copier(nom, p->nom, p->nom_longueur);
    return p->nom_longueur;
}

uint32_t prise_nom_pair(struct prise *p, char *nom) {
    copier(nom, p->nom_pair, p->nom_pair_longueur);
    return p->nom_pair_longueur;
}
