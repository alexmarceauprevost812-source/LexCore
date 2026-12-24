/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - le compteur qui mesure le temps entre deux tics (compteur.c) */
#ifndef COMPTEUR_H
#define COMPTEUR_H
#include <stdint.h>

enum { COMPTEUR_AUCUN, COMPTEUR_TSC, COMPTEUR_HPET };

/* Choisit le meilleur compteur de ce PC ; voulu : "tsc", "hpet", "pit" (aucun), ou 0. */
int         compteur_choisir(const char *voulu);
const char *compteur_nom(void);
uint32_t    compteur_par_tic(void);         /* ses pas en 10 ms (0 : aucun compteur) */
uint64_t    compteur_temps(void);            /* interruptions coupees */

int      tsc_invariant(void);
uint32_t tsc_par_tic(void);                 /* cycles du processeur en 10 ms (0 : pas mesure) */
#endif
