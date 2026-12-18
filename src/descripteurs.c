/* LexCore - descripteurs de fichiers partages : console, fichiers, tubes */
#include "descripteurs.h"
#include "processus.h"
#include "memoire.h"
#include "tache.h"
#include "io.h"
#include "signaux.h"
#include "prises.h"

#define EINTR  4
#define EAGAIN 11
#define ENOMEM 12
#define EPIPE  32
#define ENAMETOOLONG 36

struct objet *objet_nouveau(int type, int drapeaux) {
    struct objet *o = kmalloc(sizeof *o);
    if (!o) return 0;
    uint8_t *z = (uint8_t *)o;
    for (uint32_t i = 0; i < sizeof *o; i++) z[i] = 0;
    o->type = type;
    o->refs = 1;
    o->drapeaux = drapeaux;
    return o;
}

struct objet *objet_prendre(struct objet *o) {
    uint32_t f = irq_couper();
    o->refs++;
    irq_restaurer(f);
    return o;
}

void objet_lacher(struct objet *o) {
    if (!o) return;
    uint32_t f = irq_couper();
    if (--o->refs > 0) { irq_restaurer(f); return; }
    if (o->type == OBJ_TUBE) {
        struct tube *t = o->tube;
        if ((o->drapeaux & 3) == 0) t->lecteurs--; else t->ecrivains--;
        if (t->lecteurs == 0 && t->ecrivains == 0) kfree(t);
    }
    irq_restaurer(f);
    if (o->type == OBJ_PRISE) prise_detruire(o->prise);   /* peut lacher des descripteurs en vol */
    kfree(o);
}

int tube_creer(struct objet **lecture, struct objet **ecriture) {
    struct tube *t = kmalloc(sizeof *t);
    struct objet *l = objet_nouveau(OBJ_TUBE, 0), *e = objet_nouveau(OBJ_TUBE, 1);
    if (!t || !l || !e) { kfree(t); kfree(l); kfree(e); return -ENOMEM; }
    t->debut = t->taille = 0;
    t->lecteurs = t->ecrivains = 1;
    l->tube = e->tube = t;
    *lecture = l;
    *ecriture = e;
    return 0;
}

/* Lire attend qu'il y ait des donnees ; 0 = fin (plus aucun ecrivain) */
int tube_lire(struct tube *t, uint8_t *dest, uint32_t taille, int sans_attente) {
    for (;;) {
        uint32_t f = irq_couper();
        if (t->taille) {
            uint32_t n = taille < t->taille ? taille : t->taille;
            for (uint32_t i = 0; i < n; i++) dest[i] = t->donnees[(t->debut + i) % TUBE_TAILLE];
            t->debut = (t->debut + n) % TUBE_TAILLE;
            t->taille -= n;
            irq_restaurer(f);
            return (int)n;
        }
        int fini = t->ecrivains == 0;
        irq_restaurer(f);
        if (fini) return 0;
        if (sans_attente) return -EAGAIN;
        if (signal_interrompt()) return -EINTR;
        tache_dormir(10);
    }
}

/* Ecrire tout, en attendant de la place ; EPIPE si plus personne ne lit */
int tube_ecrire(struct tube *t, const uint8_t *src, uint32_t taille, int sans_attente) {
    uint32_t ecrit = 0;
    while (ecrit < taille) {
        uint32_t f = irq_couper();
        if (t->lecteurs == 0) { irq_restaurer(f); return ecrit ? (int)ecrit : -EPIPE; }
        uint32_t place = TUBE_TAILLE - t->taille;
        if (place) {
            uint32_t n = taille - ecrit < place ? taille - ecrit : place;
            for (uint32_t i = 0; i < n; i++)
                t->donnees[(t->debut + t->taille + i) % TUBE_TAILLE] = src[ecrit + i];
            t->taille += n;
            ecrit += n;
            irq_restaurer(f);
            continue;
        }
        irq_restaurer(f);
        if (sans_attente) return ecrit ? (int)ecrit : -EAGAIN;
        if (signal_interrompt()) return ecrit ? (int)ecrit : -EINTR;
        tache_dormir(10);
    }
    return (int)ecrit;
}

void descripteurs_dupliquer(struct processus_info *p) {
    for (int fd = 0; fd < FD_MAX; fd++)
        if (p->fds[fd]) objet_prendre(p->fds[fd]);
}

void descripteurs_fermer(struct processus_info *p, int seulement_exec) {
    for (int fd = 0; fd < FD_MAX; fd++) {
        if (!p->fds[fd] || (seulement_exec && !p->fermer_exec[fd])) continue;
        struct objet *o = p->fds[fd];
        p->fds[fd] = 0;
        p->fermer_exec[fd] = 0;
        objet_lacher(o);
    }
}

/* Ajoute les composants de "chemin" a "sortie" (qui commence par "/") */
static int ajouter(char *sortie, uint32_t *longueur, const char *chemin) {
    while (*chemin) {
        while (*chemin == '/') chemin++;
        if (!*chemin) break;
        uint32_t n = 0;
        while (chemin[n] && chemin[n] != '/') n++;
        if (n == 1 && chemin[0] == '.') {
            /* rien */
        } else if (n == 2 && chemin[0] == '.' && chemin[1] == '.') {
            while (*longueur > 1 && sortie[*longueur - 1] != '/') (*longueur)--;
            if (*longueur > 1) (*longueur)--;            /* enlever le "/" */
        } else {
            if (*longueur + n + 2 > 255) return -ENAMETOOLONG;
            if (*longueur > 1) sortie[(*longueur)++] = '/';
            for (uint32_t i = 0; i < n; i++) sortie[(*longueur)++] = chemin[i];
        }
        chemin += n;
    }
    sortie[*longueur] = 0;
    return 0;
}

int chemin_resoudre(const char *base, const char *chemin, char *sortie) {
    uint32_t longueur = 1;
    sortie[0] = '/';
    sortie[1] = 0;
    if (chemin[0] != '/' && base) {
        int e = ajouter(sortie, &longueur, base);
        if (e < 0) return e;
    }
    return ajouter(sortie, &longueur, chemin);
}
