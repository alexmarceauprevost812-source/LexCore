/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - pilote de disque ATA (IDE), mode PIO, adressage LBA28
 * Disque maitre du canal primaire. Secteurs de 512 octets. */
#pragma once
#include <stdint.h>

#define TAILLE_SECTEUR 512

int      disque_init(void);                               /* 0 si un disque repond */
uint32_t disque_secteurs(void);                           /* taille en secteurs */
const char *disque_modele(void);
int      disque_lire(uint32_t lba, uint32_t nombre, void *tampon);
int      disque_ecrire(uint32_t lba, uint32_t nombre, const void *tampon);
int      disque_vider(void);                              /* sync : vider le cache du disque */
