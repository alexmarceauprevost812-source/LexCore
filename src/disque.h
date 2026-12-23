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

/* La securite des vrais PC : un disque physique est verrouille (lecture seule, dans les
 * pilotes AHCI et PIO) tant qu'on n'a pas lu sur lui l'etiquette d'un disque de LexCore.
 * disque_verrouiller_toujours : meme celui-la (mode "vraie-machine"), sans retour. */
#define DISQUE_ETIQUETTE "LEXCORE"          /* posee par outils/disque.sh (mke2fs -L) */
void     disque_verrouiller_toujours(void);
int      disque_physique_permis(void);     /* les pilotes : 1 si on peut ecrire ; sinon compte un refus */
int      disque_physique_verrouille(void);
uint32_t disque_physique_refus(void);
int      disque_physique_init(void);       /* trouver le disque du PC, sans rien y ecrire */
int      disque_physique_present(void);
const char *disque_physique_modele(void);
const char *disque_physique_pilote(void);
uint32_t disque_physique_secteurs(void);
int      disque_physique_essai_ecrire(uint32_t lba, const void *secteur);   /* essais=verrou seulement */
/* La racine en memoire : une image ext2 que le chargeur a mise en RAM (module Multiboot) */
void     disque_memoire(uint32_t phys, uint32_t octets);
int      disque_en_memoire(void);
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
