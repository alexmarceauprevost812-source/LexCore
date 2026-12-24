/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - souris PS/2 (port auxiliaire du controleur i8042, IRQ 12)
 * Deux facons de la lire, comme sous Linux :
 *   /dev/input/mice   : paquets PS/2 de 3 octets (boutons, dx, dy vers le haut) ;
 *   /dev/input/event0 : evdev, des struct input_event de 16 octets (ce que lit X) ;
 *   /dev/input/event2 : evdev aussi, mais des positions (la fenetre d'une machine virtuelle). */
#pragma once
#include <stdint.h>

#define SOURIS_MICE   1
#define SOURIS_EVDEV  2
#define SOURIS_ABSOLUE 3

/* Cherche la souris (avant sti). 0 : pas de souris PS/2. */
int  souris_init(void);
int  souris_presente(void);
int  souris_roulette(void);                   /* IntelliMouse : paquets de 4 octets */

/* A l'ouverture d'event2 : demander les positions a la machine virtuelle, si elle en donne */
void souris_absolue_allumer(void);

/* Pour une lecture : la position de depart (rien de vieux), puis lire/attendre. */
uint32_t souris_position_depart(int genre);
int  souris_lire(int genre, uint32_t *position, uint8_t *dest, uint32_t taille, int sans_attente);
int  souris_prete(int genre, uint32_t position);   /* quelque chose a lire ? */
uint32_t souris_evenements(int genre);             /* compteur de fronts (epoll) */
int  souris_ioctl(int genre, uint32_t commande, uint32_t arg);   /* evdev : EVIOCG... */

/* Essais : fait passer un octet par le controleur comme s'il venait de la souris */
void souris_injecter(uint8_t octet);
