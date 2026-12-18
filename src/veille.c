/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - epoll et eventfd
 *
 * epoll (« veille ») : une liste d'interets {descripteur, objet, evenements voulus}.
 * epoll_wait demande a chaque objet s'il est pret (objet_etat, le meme que poll).
 *
 * EPOLLET (declenche par front) : chaque objet a un compteur qui change a chaque
 * evenement (donnees arrivees, donnees parties, fermeture). Un interet en EPOLLET
 * n'est rapporte que si l'objet est pret ET que son compteur a bouge depuis le
 * dernier rapport. Ainsi chaque nouvelle arrivee de donnees est un nouveau front,
 * meme s'il restait des octets non lus, exactement comme Linux.
 *
 * Les interets ne gardent pas de reference : quand un objet est detruit
 * (dernier close), veille_oublier le retire de toutes les veilles. */
#include "veille.h"
#include "memoire.h"
#include "tache.h"
#include "io.h"
#include "signaux.h"

#define EAGAIN 11
#define EINTR  4
#define ENOENT 2
#define EEXIST 17
#define EINVAL 22

struct interet {
    int fd;
    struct objet *o;
    uint32_t quoi;
    uint64_t donnee;
    uint32_t dernier;                  /* compteur de fronts au dernier rapport (EPOLLET) */
    int endormi;                       /* EPOLLONESHOT deja rapporte : attend EPOLL_CTL_MOD */
    struct interet *suivant;
};

struct veille {
    struct interet *interets;
    uint32_t evenements;
    int profondeur;                    /* garde-fou : epoll dans epoll dans... */
    struct veille *suivante;
};

struct compteur_ev {
    uint64_t valeur;
    int semaphore;
    uint32_t arrivees, departs;
};

static struct veille *veilles;         /* toutes les veilles (pour veille_oublier) */

/* Les fronts qui comptent pour cet interet : arrivees si EPOLLIN, departs si EPOLLOUT */
static uint32_t fronts(struct objet *o, uint32_t quoi) {
    uint32_t n = 0;
    if (quoi & (EPOLLIN | EPOLLRDHUP)) n += objet_evenements(o, 0);
    if (quoi & EPOLLOUT) n += objet_evenements(o, 1) * 0x10001u;   /* melange : un seul nombre */
    return n;
}

struct veille *veille_creer(void) {
    struct veille *v = kmalloc(sizeof *v);
    if (!v) return 0;
    v->interets = 0;
    v->evenements = 0;
    v->profondeur = 0;
    uint32_t f = irq_couper();
    v->suivante = veilles;
    veilles = v;
    irq_restaurer(f);
    return v;
}

void veille_detruire(struct veille *v) {
    uint32_t f = irq_couper();
    for (struct veille **x = &veilles; *x; x = &(*x)->suivante)
        if (*x == v) { *x = v->suivante; break; }
    struct interet *i = v->interets;
    irq_restaurer(f);
    while (i) { struct interet *s = i->suivant; kfree(i); i = s; }
    kfree(v);
}

static struct interet *chercher(struct veille *v, int fd, struct objet *o) {
    for (struct interet *i = v->interets; i; i = i->suivant)
        if (i->fd == fd && i->o == o) return i;
    return 0;
}

int veille_ajouter(struct veille *v, int fd, struct objet *o, uint32_t quoi, uint64_t donnee) {
    if (o->type == OBJ_VEILLE && o->veille == v) return -EINVAL;   /* se surveiller soi-meme */
    if (chercher(v, fd, o)) return -EEXIST;
    struct interet *i = kmalloc(sizeof *i);
    if (!i) return -12;
    i->fd = fd; i->o = o; i->quoi = quoi; i->donnee = donnee;
    i->dernier = fronts(o, quoi) - 1;          /* deja pret ? le premier epoll_wait le dira */
    i->endormi = 0;
    uint32_t f = irq_couper();
    i->suivant = v->interets;
    v->interets = i;
    v->evenements++;
    irq_restaurer(f);
    return 0;
}

int veille_modifier(struct veille *v, int fd, struct objet *o, uint32_t quoi, uint64_t donnee) {
    struct interet *i = chercher(v, fd, o);
    if (!i) return -ENOENT;
    i->quoi = quoi;
    i->donnee = donnee;
    i->dernier = fronts(o, quoi) - 1;
    i->endormi = 0;
    v->evenements++;
    return 0;
}

int veille_retirer(struct veille *v, int fd, struct objet *o) {
    uint32_t f = irq_couper();
    for (struct interet **x = &v->interets; *x; x = &(*x)->suivant)
        if ((*x)->fd == fd && (*x)->o == o) {
            struct interet *i = *x;
            *x = i->suivant;
            irq_restaurer(f);
            kfree(i);
            return 0;
        }
    irq_restaurer(f);
    return -ENOENT;
}

void veille_oublier(struct objet *o) {
    uint32_t f = irq_couper();
    for (struct veille *v = veilles; v; v = v->suivante) {
        for (struct interet **x = &v->interets; *x; ) {
            if ((*x)->o == o) { struct interet *i = *x; *x = i->suivant; kfree(i); }
            else x = &(*x)->suivant;
        }
    }
    irq_restaurer(f);
}

static uint32_t pret(struct interet *i) {
    /* EPOLLERR et EPOLLHUP sont toujours rapportes, demandes ou non */
    return (uint32_t)objet_etat(i->o) & (i->quoi | EPOLLERR | EPOLLHUP);
}

int veille_recolter(struct veille *v, struct evenement *sortie, int max) {
    if (v->profondeur > 4) return 0;
    v->profondeur++;
    int n = 0;
    for (struct interet *i = v->interets; i && n < max; i = i->suivant) {
        if (i->endormi) continue;
        uint32_t quoi = pret(i);
        if (!quoi) continue;
        if (i->quoi & EPOLLET) {
            uint32_t compteur = fronts(i->o, i->quoi);
            if (compteur == i->dernier) continue;   /* rien de neuf depuis le dernier front */
            i->dernier = compteur;
        }
        if (i->quoi & EPOLLONESHOT) i->endormi = 1;
        sortie[n].quoi = quoi;
        sortie[n].donnee = i->donnee;
        n++;
    }
    v->profondeur--;
    return n;
}

uint16_t veille_etat(struct veille *v) {
    if (v->profondeur > 4) return 0;
    v->profondeur++;
    uint16_t r = 0;
    for (struct interet *i = v->interets; i && !r; i = i->suivant)
        if (!i->endormi && pret(i)) r = 0x001;
    v->profondeur--;
    return r;
}

uint32_t veille_evenements(struct veille *v) {
    uint32_t somme = v->evenements;
    if (v->profondeur > 4) return somme;
    v->profondeur++;
    for (struct interet *i = v->interets; i; i = i->suivant) somme += fronts(i->o, i->quoi);
    v->profondeur--;
    return somme;
}

/* ---------- eventfd ---------- */

#define COMPTEUR_MAX 0xFFFFFFFFFFFFFFFEull

struct compteur_ev *compteur_creer(uint32_t depart, int semaphore) {
    struct compteur_ev *c = kmalloc(sizeof *c);
    if (!c) return 0;
    c->valeur = depart;
    c->semaphore = semaphore;
    c->arrivees = c->departs = 0;
    return c;
}

int compteur_lire(struct compteur_ev *c, uint64_t *valeur, int sans_attente) {
    for (;;) {
        uint32_t gen_es = tache_es_generation();
        uint32_t f = irq_couper();
        if (c->valeur) {
            if (c->semaphore) { *valeur = 1; c->valeur--; }
            else { *valeur = c->valeur; c->valeur = 0; }
            c->departs++;
            tache_es_signaler(c);
            irq_restaurer(f);
            return 8;
        }
        irq_restaurer(f);
        if (sans_attente) return -EAGAIN;
        if (signal_interrompt()) return -EINTR;
        tache_attendre_es(gen_es, c, 10);
    }
}

int compteur_ecrire(struct compteur_ev *c, uint64_t valeur, int sans_attente) {
    if (valeur == 0xFFFFFFFFFFFFFFFFull) return -EINVAL;
    for (;;) {
        uint32_t gen_es = tache_es_generation();
        uint32_t f = irq_couper();
        if (COMPTEUR_MAX - c->valeur >= valeur) {
            c->valeur += valeur;
            c->arrivees++;
            tache_es_signaler(c);
            irq_restaurer(f);
            return 8;
        }
        irq_restaurer(f);
        if (sans_attente) return -EAGAIN;
        if (signal_interrompt()) return -EINTR;
        tache_attendre_es(gen_es, c, 10);
    }
}

uint16_t compteur_etat(struct compteur_ev *c) {
    uint16_t r = 0;
    if (c->valeur) r |= 0x001;
    if (c->valeur < COMPTEUR_MAX) r |= 0x004;
    return r;
}

uint32_t compteur_evenements(struct compteur_ev *c, int sortie) { return sortie ? c->departs : c->arrivees; }
