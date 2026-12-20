/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - heure locale (fuseau America/Toronto, heure de l'Est) */
#pragma once
#include <stdint.h>

int      heure_avancee(uint32_t utc);           /* 1 si l'heure avancee est en vigueur */
uint32_t heure_locale(uint32_t utc);            /* secondes UTC -> secondes locales */
uint32_t heure_locale_vers_utc(uint32_t locale);   /* l'inverse (horloge CMOS a l'heure locale) */
/* "dim. 20 d\xc3\xa9c.  12:46" (UTF-8) ; texte doit avoir au moins 32 octets */
void     heure_texte(uint32_t utc, char *texte);
void     heure_barre_maj(void);                 /* redessine la barre d'etat de la console */
