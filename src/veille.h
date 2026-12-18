/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - epoll (« veille ») et eventfd (« compteur d'evenements ») */
#pragma once
#include <stdint.h>
#include "descripteurs.h"

#define EPOLLIN      0x001u
#define EPOLLOUT     0x004u
#define EPOLLERR     0x008u
#define EPOLLHUP     0x010u
#define EPOLLRDHUP   0x2000u
#define EPOLLONESHOT (1u << 30)
#define EPOLLET      (1u << 31)

struct veille;
struct compteur_ev;

/* Ce qu'epoll_wait rend pour un descripteur pret */
struct evenement { uint32_t quoi; uint64_t donnee; };

struct veille *veille_creer(void);
void veille_detruire(struct veille *v);
/* EPOLL_CTL_ADD / MOD / DEL ; codes errno negatifs (EEXIST, ENOENT, EINVAL) */
int  veille_ajouter(struct veille *v, int fd, struct objet *o, uint32_t quoi, uint64_t donnee);
int  veille_modifier(struct veille *v, int fd, struct objet *o, uint32_t quoi, uint64_t donnee);
int  veille_retirer(struct veille *v, int fd, struct objet *o);
/* Un tour : ce qui est pret maintenant (au plus max), sans attendre */
int  veille_recolter(struct veille *v, struct evenement *sortie, int max);
uint16_t veille_etat(struct veille *v);              /* poll sur un epoll */
uint32_t veille_evenements(struct veille *v);         /* fronts EPOLLIN de ce qu'elle surveille */
void veille_oublier(struct objet *o);                /* o est detruit : le retirer partout */

/* eventfd : un compteur de 64 bits */
struct compteur_ev *compteur_creer(uint32_t depart, int semaphore);
int  compteur_lire(struct compteur_ev *c, uint64_t *valeur, int sans_attente);
int  compteur_ecrire(struct compteur_ev *c, uint64_t valeur, int sans_attente);
uint16_t compteur_etat(struct compteur_ev *c);
uint32_t compteur_evenements(struct compteur_ev *c, int sortie);
