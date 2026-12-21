/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - descripteurs de fichiers partages : console, fichiers, tubes */
#include "touches.h"
#include "pty.h"
#include "descripteurs.h"
#include "processus.h"
#include "memoire.h"
#include "tache.h"
#include "io.h"
#include "signaux.h"
#include "prises.h"
#include "veille.h"
#include "verrous.h"
#include "tache.h"
#include "terminal.h"
#include "souris.h"

#define EINTR  4
#define EAGAIN 11
#define ENOMEM 12
#define EFAULT 14
#define EPIPE  32
#define ENAMETOOLONG 36

uint16_t objet_etat(struct objet *o) {
    uint16_t pret = 0;
    switch (o->type) {
    case OBJ_CONSOLE:
        if (terminal_lecture_prete()) pret |= 0x001;
        return pret | 0x004;
    case OBJ_PRISE:    return prise_etat_poll(o->prise);
    case OBJ_VEILLE:   return veille_etat(o->veille);
    case OBJ_COMPTEUR: return compteur_etat(o->compteur);
    case OBJ_PTY:      return pty_etat(o);
    case OBJ_TUBE: {
        struct tube *t = o->tube;
        if ((o->drapeaux & 3) == 0) {
            if (t->taille) pret |= 0x001;
            if (!t->ecrivains) pret |= 0x010;
        } else {
            if (t->taille < TUBE_TAILLE) pret |= 0x004;
            if (!t->lecteurs) pret |= 0x008;
        }
        return pret;
    }
    case OBJ_PERIPH:                           /* la souris : pret si un evenement attend */
        if (o->peripherique == PERIPH_TOUCHES) return (touches_prete(o->position) ? 0x001 : 0) | 0x004;
        if (o->peripherique == PERIPH_SOURIS || o->peripherique == PERIPH_EVDEV)
            return (souris_prete(o->peripherique == PERIPH_SOURIS ? SOURIS_MICE : SOURIS_EVDEV, o->position) ? 0x001 : 0) | 0x004;
        return 0x001 | 0x004;
    default:
        return 0x001 | 0x004;                  /* fichiers, /dev : toujours prets */
    }
}

uint32_t objet_evenements(struct objet *o, int sortie) {
    switch (o->type) {
    case OBJ_CONSOLE:  return sortie ? 0 : terminal_evenements();
    case OBJ_TUBE:     return sortie ? o->tube->departs : o->tube->arrivees;
    case OBJ_PRISE:    return prise_evenements(o->prise, sortie);
    case OBJ_COMPTEUR: return compteur_evenements(o->compteur, sortie);
    case OBJ_PTY:      return pty_evenements(o, sortie);
    case OBJ_VEILLE:   return sortie ? 0 : veille_evenements(o->veille);
    case OBJ_PERIPH:
        if (!sortie && o->peripherique == PERIPH_TOUCHES) return touches_evenements();
        if (!sortie && (o->peripherique == PERIPH_SOURIS || o->peripherique == PERIPH_EVDEV))
            return souris_evenements(o->peripherique == PERIPH_SOURIS ? SOURIS_MICE : SOURIS_EVDEV);
        return 0;
    default:           return 0;
    }
}

/* ---------- La quarantaine des objets fermes ----------
 * Un objet ferme n'est pas rendu au tas tout de suite : il est marque mort, sa position
 * piegee, et il attend parmi les QUARANTAINE derniers. Si quelqu'un le modifie encore
 * (un appel qui s'en servait sans le tenir, voir appels.c), le piege le montre quand il
 * sort de quarantaine. Un filet de securite : le noyau compte ces fautes, un essai verifie 0. */
#define QUARANTAINE 32
#define OBJ_MORT    0x4D4F5254          /* "MORT" */
#define PIEGE       0xDEADBEEFu
static struct objet *quarantaine[QUARANTAINE];
static int quarantaine_pos;
static uint32_t morts_touches;

static void juger_mort(struct objet *o) {
    if (o->type != OBJ_MORT || o->refs != -1 || o->position != PIEGE) morts_touches++;
}

static void quarantaine_mettre(struct objet *o) {
    o->type = OBJ_MORT;
    o->refs = -1;
    o->position = PIEGE;
    uint32_t f = irq_couper();
    struct objet *vieux = quarantaine[quarantaine_pos];
    quarantaine[quarantaine_pos] = o;
    quarantaine_pos = (quarantaine_pos + 1) % QUARANTAINE;
    if (vieux) juger_mort(vieux);
    irq_restaurer(f);
    kfree(vieux);
}

void objets_quarantaine_vider(void) {
    for (int i = 0; i < QUARANTAINE; i++) {
        uint32_t f = irq_couper();
        struct objet *o = quarantaine[i];
        quarantaine[i] = 0;
        if (o) juger_mort(o);
        irq_restaurer(f);
        kfree(o);
    }
}

uint32_t objets_morts_touches(void) {
    uint32_t f = irq_couper();
    uint32_t n = morts_touches;
    for (int i = 0; i < QUARANTAINE; i++)
        if (quarantaine[i] && (quarantaine[i]->type != OBJ_MORT || quarantaine[i]->refs != -1 ||
                               quarantaine[i]->position != PIEGE)) n++;
    irq_restaurer(f);
    return n;
}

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
    if (o->type != OBJ_TUBE) tache_es_signaler(0);   /* fermeture : l'autre bout voit la fin (tube : plus bas) */
    verrous_lacher_tout((uint32_t)o);          /* verrous OFD de ce fichier ouvert */
    if (o->type == OBJ_TUBE) {
        struct tube *t = o->tube;
        if ((o->drapeaux & 3) == 0) { t->lecteurs--; t->departs++; } else { t->ecrivains--; t->arrivees++; }
        tache_es_signaler(t);
        if (t->lecteurs == 0 && t->ecrivains == 0) kfree(t);
    }
    irq_restaurer(f);
    veille_oublier(o);                         /* les epoll qui le surveillaient l'oublient */
    if (o->type == OBJ_PRISE) prise_detruire(o->prise);   /* peut lacher des descripteurs en vol */
    if (o->type == OBJ_VEILLE) veille_detruire(o->veille);
    if (o->type == OBJ_COMPTEUR) kfree(o->compteur);
    if (o->type == OBJ_PTY) pty_fermer(o);
    if (o->type == OBJ_FICHIER) fs_ouvert_lacher(o->fichier.inode);
    quarantaine_mettre(o);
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
        uint32_t gen_es = tache_es_generation();
        uint32_t f = irq_couper();
        if (t->taille) {
            uint32_t n = taille < t->taille ? taille : t->taille;
            /* en deux morceaux (l'anneau fait le tour) ; copie sure : le tampon a pu
             * disparaitre pendant qu'on dormait. Rien n'est retire du tube en cas d'echec. */
            uint32_t n1 = TUBE_TAILLE - t->debut < n ? TUBE_TAILLE - t->debut : n;
            if (copie_sure(dest, t->donnees + t->debut, n1) < 0 ||
                copie_sure(dest + n1, t->donnees, n - n1) < 0) { irq_restaurer(f); return -EFAULT; }
            t->debut = (t->debut + n) % TUBE_TAILLE;
            t->taille -= n;
            t->departs++;
            tache_es_signaler(t);
            irq_restaurer(f);
            return (int)n;
        }
        int fini = t->ecrivains == 0;
        irq_restaurer(f);
        if (fini) return 0;
        if (sans_attente) return -EAGAIN;
        if (signal_interrompt()) return -EINTR;
        tache_attendre_es(gen_es, t, 10);
    }
}

/* Ecrire tout, en attendant de la place ; EPIPE si plus personne ne lit */
int tube_ecrire(struct tube *t, const uint8_t *src, uint32_t taille, int sans_attente) {
    uint32_t ecrit = 0;
    while (ecrit < taille) {
        uint32_t gen_es = tache_es_generation();
        uint32_t f = irq_couper();
        if (t->lecteurs == 0) { irq_restaurer(f); return ecrit ? (int)ecrit : -EPIPE; }
        uint32_t place = TUBE_TAILLE - t->taille;
        if (place) {
            uint32_t n = taille - ecrit < place ? taille - ecrit : place;
            uint32_t fin = (t->debut + t->taille) % TUBE_TAILLE;
            uint32_t n1 = TUBE_TAILLE - fin < n ? TUBE_TAILLE - fin : n;
            if (copie_sure(t->donnees + fin, src + ecrit, n1) < 0 ||
                copie_sure(t->donnees, src + ecrit + n1, n - n1) < 0) {
                irq_restaurer(f);
                return ecrit ? (int)ecrit : -EFAULT;   /* la source a disparu en cours de route */
            }
            t->taille += n;
            t->arrivees++;
            tache_es_signaler(t);
            ecrit += n;
            irq_restaurer(f);
            continue;
        }
        irq_restaurer(f);
        if (sans_attente) return ecrit ? (int)ecrit : -EAGAIN;
        if (signal_interrompt()) return ecrit ? (int)ecrit : -EINTR;
        tache_attendre_es(gen_es, t, 10);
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
        if (o->type == OBJ_FICHIER) verrous_lacher(o->fichier.inode, tache_tgid());   /* verrous POSIX */
        objet_lacher(o);
    }
}

/* execve dans un enclos : les fichiers ouverts AVANT l'enclos (ou hors de lui) ne
 * passent pas au nouveau programme. tout = 1 (le Portail fait entrer un programme dans
 * le monde Windows) : on ferme tout sauf 0, 1 et 2. Sinon, on ferme seulement les
 * FICHIERS (et /dev, /proc) que l'enclos ne laisse pas voir ; les tubes et les prises
 * restent, ce sont des liens entre processus (wine passe sa prise a wineserver).
 * Un fichier efface (sans nom) est juge sur le chemin qu'il avait a l'ouverture. */
void descripteurs_fermer_hors_enclos(struct processus_info *p, int tout) {
    char *reel = kmalloc(512);
    for (int fd = 3; fd < FD_MAX; fd++) {
        struct objet *o = p->fds[fd];
        if (!o) continue;
        int fermer = tout;
        if (!fermer && (o->type == OBJ_FICHIER || o->type == OBJ_PERIPH)) {
            int vu = o->type == OBJ_FICHIER && reel && fs_chemin_reel(o->chemin, reel, 512) == 0;
            fermer = !vu && enclos_juger(&p->enclos, o->chemin) == ENCLOS_INVISIBLE;
        }
        if (!fermer) continue;
        p->fds[fd] = 0;
        p->fermer_exec[fd] = 0;
        if (o->type == OBJ_FICHIER) verrous_lacher(o->fichier.inode, tache_tgid());
        objet_lacher(o);
    }
    kfree(reel);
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
