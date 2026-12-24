/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - descripteurs de fichiers partages : console, fichiers, tubes
 * Un "objet" ouvert peut etre partage par plusieurs descripteurs (dup)
 * et plusieurs processus (fork) : il compte ses references. */
#pragma once
#include <stdint.h>
#include "fichiers.h"

#define FD_MAX       1024   /* comme la limite habituelle de Linux (ulimit -n) ; Wine en ouvre beaucoup */
#define TUBE_TAILLE  4096

enum { OBJ_CONSOLE = 1, OBJ_FICHIER, OBJ_TUBE, OBJ_PERIPH, OBJ_PRISE, OBJ_VEILLE, OBJ_COMPTEUR, OBJ_PTY };

/* Peripheriques faits par le noyau : /dev/null, /dev/zero, /dev/urandom,
 * et les fichiers de /proc dont le texte est fabrique a la lecture */
enum { PERIPH_NUL = 1, PERIPH_ZERO, PERIPH_HASARD, PERIPH_MEMINFO, PERIPH_MATERIEL, PERIPH_STAT, PERIPH_VIDER_CACHE, PERIPH_FB, PERIPH_SOURIS, PERIPH_EVDEV, PERIPH_ABSOLUE, PERIPH_TTY, PERIPH_PTMX, PERIPH_PTS, PERIPH_TOUCHES };
#define PERIPH_EST_PROC(g) ((g) >= PERIPH_MEMINFO && (g) <= PERIPH_STAT)   /* /proc en lecture seule */
#define PERIPH_EST_SOURIS(g) ((g) >= PERIPH_SOURIS && (g) <= PERIPH_ABSOLUE)   /* mice, event0, event2 */
#define PERIPH_GENRE_SOURIS(g) ((int)(g) - PERIPH_SOURIS + 1)   /* SOURIS_MICE, SOURIS_EVDEV, SOURIS_ABSOLUE */

struct tube {
    uint8_t  donnees[TUBE_TAILLE];
    uint32_t debut, taille;
    int lecteurs, ecrivains;          /* bouts encore ouverts */
    uint32_t arrivees, departs;       /* fronts pour epoll : donnees ecrites / lues (et fermetures) */
};

struct objet {
    int type, refs;
    int drapeaux;                     /* O_RDONLY / O_WRONLY / O_RDWR, O_APPEND, O_NONBLOCK */
    struct fichier_info fichier;      /* OBJ_FICHIER */
    uint32_t position;
    struct tube *tube;                /* OBJ_TUBE */
    int peripherique;                 /* OBJ_PERIPH : PERIPH_NUL... */
    struct prise *prise;              /* OBJ_PRISE (prises.c) */
    struct veille *veille;            /* OBJ_VEILLE : epoll (veille.c) */
    struct compteur_ev *compteur;     /* OBJ_COMPTEUR : eventfd (veille.c) */
    struct pty *pty;                  /* OBJ_PTY : pseudo-terminal (pty.c) */
    int pty_maitre;                   /* 1 : /dev/ptmx, 0 : /dev/pts/N */
    char chemin[256];                 /* chemin complet (pour openat sur un dossier, fchdir) */
};

struct processus_info;

/* Pret a lire / ecrire ? Bits de poll (POLLIN 1, POLLOUT 4, POLLERR 8, POLLHUP 0x10, POLLRDHUP 0x2000) */
uint16_t objet_etat(struct objet *o);
/* Compteur de fronts pour epoll EPOLLET. sortie = 0 : de quoi LIRE est arrive (EPOLLIN) ;
 * sortie = 1 : de la PLACE pour ecrire est revenue (EPOLLOUT). */
uint32_t objet_evenements(struct objet *o, int sortie);

struct objet *objet_nouveau(int type, int drapeaux);
struct objet *objet_prendre(struct objet *o);
void objet_lacher(struct objet *o);

/* Un tube : deux objets, un bout pour lire et un pour ecrire. 0 ou -12 (ENOMEM). */
int tube_creer(struct objet **lecture, struct objet **ecriture);
int tube_lire(struct tube *t, uint8_t *dest, uint32_t taille, int sans_attente);
int tube_ecrire(struct tube *t, const uint8_t *src, uint32_t taille, int sans_attente);

/* Copie de tous les descripteurs (fork) et fermeture (exit, ou execve : seulement FD_CLOEXEC) */
void descripteurs_dupliquer(struct processus_info *p);
void descripteurs_fermer(struct processus_info *p, int seulement_exec);
void descripteurs_fermer_hors_enclos(struct processus_info *p, int tout);   /* execve dans un enclos */

/* Chemin complet et sans "." ni ".." : base = dossier de depart. 0 ou -36 (ENAMETOOLONG). */
int chemin_resoudre(const char *base, const char *chemin, char *sortie);
/* Quarantaine des objets fermes (filet contre "utilise apres liberation") */
void     objets_quarantaine_vider(void);   /* rendre au tas (avant de compter la memoire) */
uint32_t objets_morts_touches(void);       /* objets modifies apres leur fermeture : doit rester 0 */
