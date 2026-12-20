/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - l'enclos : une liste de dossiers permis pour un processus et tous
 * ses enfants (meme idee que Landlock dans Linux). Hors de la liste, un fichier
 * n'existe pas (ENOENT). Une entree en lecture seule refuse toute ecriture
 * (EACCES). Les dossiers qui menent a une entree (/, /home...) se laissent
 * traverser et lister, mais n'y montrent que le chemin vers l'entree.
 * Le noyau juge le VRAI chemin, une fois les liens symboliques suivis : un lien
 * vers "/" (le Z: de Wine) ne fait pas sortir de l'enclos. Un enclos ne
 * s'enleve jamais et ne s'elargit jamais : il passe au fork et reste apres execve.
 * Une seule exception, depuis la v0.36 : wineserver (le serveur que partagent tous
 * les programmes Windows) recoit, en lecture, le .exe de chaque programme que le
 * Portail lance. Il ouvre les fichiers pour eux : sans ca, enferme dans l'enclos du
 * premier programme, il ne voyait pas le .exe des suivants (voir processus.c). */
#ifndef ENCLOS_H
#define ENCLOS_H
#include <stdint.h>

#define ENCLOS_MAX     32                  /* Wine en prend 11 ; le reste : les .exe que voit wineserver */
#define ENCLOS_CHEMIN  128

struct enclos_entree {
    char chemin[ENCLOS_CHEMIN];         /* absolu, sans "..", sans / a la fin ("/opt/wine") */
    uint8_t ecrire;                     /* 1 : lecture et ecriture ; 0 : lecture seule */
};

struct enclos {
    uint32_t nb;                        /* 0 : pas d'enclos, tout le disque se voit */
    struct enclos_entree e[ENCLOS_MAX];
};

/* Ce que l'enclos laisse voir d'un vrai chemin ("" ou "/" = la racine) */
enum { ENCLOS_INVISIBLE = 0, ENCLOS_PASSAGE = 1, ENCLOS_LECTURE = 2, ENCLOS_ECRITURE = 3 };
int enclos_juger(const struct enclos *e, const char *reel);

/* Ajoute une entree ; -22 (EINVAL) chemin mal forme, -28 (ENOSPC) liste pleine */
int enclos_ajouter(struct enclos *e, const char *chemin, int ecrire);

/* Lit une liste de lignes "r /chemin" ou "w /chemin" (programme -> noyau) */
int enclos_lire_liste(struct enclos *e, const char *texte, uint32_t longueur);

/* L'enclos du monde Windows : Wine, ses bibliotheques, /home/wine, /tmp... et le .exe lance */
int enclos_wine(struct enclos *e, const char *exe);

int enclos_ecran_permis(const struct enclos *e);   /* /dev/fb0 : nomme expressement dans l'enclos */
int enclos_nomme(const struct enclos *e, const char *chemin);   /* ce chemin exact est-il dans la liste ? */
const struct enclos *enclos_courant(void);   /* celui de l'appelant (0 si aucun) */

/* 1 si "petit" est un enclos qui ne laisse rien voir que "grand" ne laisse deja voir
 * (avec les memes droits ou moins). Pas d'enclos (nb = 0) : "grand" contient tout,
 * "petit" n'est contenu dans aucun enclos. Sert a /proc (voir appels.c, proc_visible). */
int enclos_contient(const struct enclos *grand, const struct enclos *petit);

/* Les descripteurs deja ouverts quand on entre dans un enclos (appel 1000) RESTENT
 * valides tant que le programme ne fait pas execve (comme Landlock). Au execve, les
 * fichiers que l'enclos ne laisse pas voir sont fermes (descripteurs_fermer_hors_enclos) ;
 * les tubes et les prises restent. Le Portail, lui, ferme tout sauf 0, 1 et 2.
 * Les fichiers fabriques par le noyau (/dev/null, /proc/...) sont juges sur leur chemin. */

#endif
