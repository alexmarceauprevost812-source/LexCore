/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - prises Unix (sockets AF_UNIX) : socketpair, bind/listen/accept/connect,
 * et passage de descripteurs (SCM_RIGHTS). wineserver parle aux programmes Wine ainsi. */
#pragma once
#include <stdint.h>
#include "descripteurs.h"

#define PRISE_FLUX       1      /* SOCK_STREAM : un flot d'octets */
#define PRISE_DATAGRAMME 2      /* SOCK_DGRAM : des messages entiers */
#define PRISE_PAQUETS    5      /* SOCK_SEQPACKET : messages entiers, connectee */

#define PRISE_FDS_MAX    16     /* descripteurs par message */
#define PRISE_NOM_MAX    108    /* sun_path */

struct prise;

/* Une prise neuve dans un objet (OBJ_PRISE). Codes errno negatifs. */
int  prise_creer(int type, int drapeaux, struct objet **o);
int  prise_paire(int type, int drapeaux, struct objet **a, struct objet **b);   /* socketpair */
void prise_detruire(struct prise *p);                    /* dernier close (objet_lacher) */

/* nom : chemin complet, ou nom abstrait (commence par un octet 0) de longueur donnee */
int  prise_lier(struct prise *p, const char *nom, uint32_t longueur);
int  prise_ecouter(struct prise *p, int file_max);
int  prise_connecter(struct prise *p, const char *nom, uint32_t longueur, int sans_attente);
int  prise_accepter(struct prise *p, int drapeaux, struct objet **nouvelle, int sans_attente);

/* Envoyer : les objets de fds sont pris (references « en vol ») si l'envoi reussit.
 * Recevoir : les objets recus sont rendus avec leur reference ; *tronque si la place manque. */
int  prise_envoyer(struct prise *p, const uint8_t *src, uint32_t taille,
                   struct objet **fds, int nfds, int sans_attente);
int  prise_recevoir(struct prise *p, uint8_t *dest, uint32_t taille, struct objet **fds, int *nfds,
                    int sans_attente, int jeter_peek, int tout_attendre, int *tronque);
int  prise_fermer_sens(struct prise *p, int lecture, int ecriture);   /* shutdown */

uint16_t prise_etat_poll(struct prise *p);
uint32_t prise_evenements(struct prise *p, int sortie); /* fronts pour EPOLLET (0 = lire, 1 = ecrire) */
uint32_t prise_octets_en_attente(struct prise *p);    /* FIONREAD */
int  prise_type(struct prise *p);
int  prise_ecoute(struct prise *p);
uint32_t prise_pid_pair(struct prise *p);             /* SO_PEERCRED */
/* Noms (sun_path) : renvoie la longueur, 0 si sans nom */
uint32_t prise_nom(struct prise *p, char *nom);
uint32_t prise_nom_pair(struct prise *p, char *nom);
