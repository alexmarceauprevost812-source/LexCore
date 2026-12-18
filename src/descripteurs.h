/* LexCore - descripteurs de fichiers partages : console, fichiers, tubes
 * Un "objet" ouvert peut etre partage par plusieurs descripteurs (dup)
 * et plusieurs processus (fork) : il compte ses references. */
#pragma once
#include <stdint.h>
#include "fichiers.h"

#define FD_MAX       64
#define TUBE_TAILLE  4096

enum { OBJ_CONSOLE = 1, OBJ_FICHIER, OBJ_TUBE, OBJ_PERIPH, OBJ_PRISE };

/* Peripheriques faits par le noyau : /dev/null, /dev/zero, /dev/urandom */
enum { PERIPH_NUL = 1, PERIPH_ZERO, PERIPH_HASARD };

struct tube {
    uint8_t  donnees[TUBE_TAILLE];
    uint32_t debut, taille;
    int lecteurs, ecrivains;          /* bouts encore ouverts */
};

struct objet {
    int type, refs;
    int drapeaux;                     /* O_RDONLY / O_WRONLY / O_RDWR, O_APPEND, O_NONBLOCK */
    struct fichier_info fichier;      /* OBJ_FICHIER */
    uint32_t position;
    struct tube *tube;                /* OBJ_TUBE */
    int peripherique;                 /* OBJ_PERIPH : PERIPH_NUL... */
    struct prise *prise;              /* OBJ_PRISE (prises.c) */
    char chemin[256];                 /* chemin complet (pour openat sur un dossier, fchdir) */
};

struct processus_info;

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

/* Chemin complet et sans "." ni ".." : base = dossier de depart. 0 ou -36 (ENAMETOOLONG). */
int chemin_resoudre(const char *base, const char *chemin, char *sortie);
