/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - le clavier en evdev : /dev/input/event1 (ce que lit X)
 * Les codes PS/2 (jeu 1) deviennent des codes de touche Linux (KEY_A = 30...),
 * enfoncee (1), repetee (2) ou relachee (0), suivis d'un EV_SYN. */
#pragma once
#include <stdint.h>

void     touches_scancode(uint8_t code);        /* chaque octet du clavier (IRQ 1) */
uint32_t touches_position_depart(void);
int      touches_lire(uint32_t *position, uint8_t *dest, uint32_t taille, int sans_attente);
int      touches_prete(uint32_t position);
uint32_t touches_evenements(void);
int      touches_ioctl(uint32_t commande, uint32_t arg);
