/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - memoire partagee entre processus (mmap MAP_SHARED) */
#pragma once
#include <stdint.h>
#include "fichiers.h"

/* Memoire anonyme partagee : fork la partage au lieu de la copier. 0 ou -12. */
int partage_anonyme(uint32_t *rep, uint32_t debut, uint32_t taille);

/* Un morceau de fichier, le meme pour tous les processus qui l'associent. 0 ou -12. */
int partage_fichier(uint32_t *rep, uint32_t debut, uint32_t taille, const struct fichier_info *f,
                    uint32_t page_fichier, int ecriture, int peut_ecrire);

void partage_synchroniser(void);       /* msync : tout reecrire dans les fichiers */
void partage_ramasser(void);           /* liberer (et reecrire) ce que plus personne n'utilise */
void partage_oublier(uint32_t inode);  /* fichier supprime : ne plus le reecrire */
void partage_inode_neuf(uint32_t inode); /* numero reutilise par un nouveau fichier */
uint32_t partage_nombre(void);         /* objets partages encore en memoire */
