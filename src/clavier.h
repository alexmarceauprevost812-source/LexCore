/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - clavier PS/2 : dispositions canadienne-francaise, francaise (AZERTY) et americaine
 * Les touches deviennent des caracteres UTF-8 (comme sous Linux) : "é" = 0xC3 0xA9.
 * Touches mortes (^ ¨ ` ´ ¸ ~), AltGr, Verr. Maj, Ctrl, fleches. */
#pragma once
#include <stdint.h>

void clavier_materiel(uint8_t code);   /* IRQ : evdev (/dev/input/event1) puis la console */
void clavier_decoder(uint8_t code);        /* un code de touche (jeu 1) recu du clavier */
int  clavier_choisir(const char *nom);     /* "ca", "fr" ou "us" ; 0 si connu, -1 sinon */
const char *clavier_nom(void);             /* disposition en cours */
const char *clavier_description(const char *nom);
void clavier_reinitialiser(void);          /* relache Maj, Ctrl, AltGr, touche morte */
