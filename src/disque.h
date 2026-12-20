/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - le disque. Secteurs de 512 octets.
 *   AHCI (SATA, DMA : la carte copie elle-meme) s'il y a une carte AHCI (ahci.c) ;
 *   sinon ATA (IDE) en PIO, adressage LBA28, maitre du canal primaire (le secours). */
#pragma once
#include <stdint.h>

#define TAILLE_SECTEUR 512

int      disque_init(void);                               /* 0 si un disque repond */
uint32_t disque_secteurs(void);                           /* taille en secteurs */
const char *disque_modele(void);
int      disque_lire(uint32_t lba, uint32_t nombre, void *tampon);
int      disque_ecrire(uint32_t lba, uint32_t nombre, const void *tampon);
int      disque_vider(void);                              /* sync : vider le cache du disque */
void     disque_forcer_pio(void);                         /* avant disque_init : "disque=pio" */
const char *disque_pilote(void);                          /* "AHCI, DMA" ou "ATA, PIO" */
/* Le verrou du disque : ext2 et le pilote, une tache a la fois (une tache peut le reprendre) */
void     disque_prendre(void);
void     disque_rendre(void);
uint32_t disque_contentions(void);   /* combien de fois une tache a du attendre son tour */
/* Essais seulement ("essais=panne") : les n prochaines ecritures echouent, comme un
 * disque qui refuse une commande ; ensuite, il remarche. */
void     disque_essai_panne(uint32_t n);
int      disque_rapide(void);   /* 1 en DMA : lire 64 Ko coute presque comme lire 4 Ko (lecture en avance) */
