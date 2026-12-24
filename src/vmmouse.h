/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - la souris absolue des machines virtuelles (vmmouse) : la fenetre donne la
 * position exacte du pointeur, sans qu'on ait a cliquer dedans. */
#pragma once
#include <stdint.h>

struct vmmouse_paquet { uint32_t x, y; uint8_t boutons; int8_t roulette; };   /* x, y : 0 a 65535 ; boutons : gauche 1, droit 2, milieu 4 */

int vmmouse_activer(void);                         /* 0 : pas dans une machine virtuelle qui l'offre */
int vmmouse_lire(struct vmmouse_paquet *p);        /* 0 : plus rien */
