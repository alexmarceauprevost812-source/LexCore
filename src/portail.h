/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - le Portail : le monde Windows a la racine du noyau
 * Quand on lance un programme, le Portail regarde son format :
 *   ELF ("\x7FELF")      -> monde Linux   (processus.c, appels int 0x80)
 *   PE  ("MZ"..."PE\0\0") -> monde Windows (ici, appels int 0x81)
 * Le chargeur PE place le .exe en memoire, applique ses relocations et relie
 * ses importations a des "ponts" : quelques octets qui entrent dans le noyau
 * par int 0x81, ou LexCore recree lui-meme les fonctions de kernel32. */
#pragma once
#include <stdint.h>
#include "interruptions.h"

#define MONDE_LINUX   0
#define MONDE_WINDOWS 1

struct chargement;

/* 1 si l'image commence comme un .exe Windows ("MZ") */
int portail_est_windows(const uint8_t *image, uint32_t taille);
/* 1 si ses en-tetes PE 32 bits x86 sont complets et coherents (avant de l'envoyer a Wine) */
int portail_pe_valide(const uint8_t *image, uint32_t taille);

/* Charge un .exe 32 bits dans un espace memoire neuf (memes codes d'erreur que
 * processus_charger, plus -5 : fonction Windows pas encore recreee par LexCore). */
int portail_charger(const char *chemin, const uint8_t *image, uint32_t taille,
                    char *const argv[], struct chargement *res);

/* int 0x81 : un programme Windows appelle une fonction de kernel32 */
uint32_t portail_appel(struct registres *r);
