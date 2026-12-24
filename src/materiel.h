/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - le materiel trouve au demarrage, en quelques lignes a prendre en photo (materiel.c) */
#ifndef MATERIEL_H
#define MATERIEL_H
#include <stdint.h>
#include "multiboot.h"

void materiel_memoire(const struct multiboot_info *mbi);   /* tot : la RAM du PC, d'apres sa carte */
void materiel_ecrire(const char *demarrage);               /* a la fin du demarrage : prepare le texte */
const char *materiel_texte(uint32_t *longueur);            /* aussi dans /proc/materiel */
#endif
