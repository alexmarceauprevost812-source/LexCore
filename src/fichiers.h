/* LexCore - systeme de fichiers ext2 (lecture)
 * Les chemins commencent par / ou sont relatifs a la racine : "lexos/portail.txt". */
#pragma once
#include <stdint.h>

struct fichier_info {
    uint32_t inode;
    uint32_t taille;
    int dossier;
};

typedef void (*rappel_lister)(const char *nom, const struct fichier_info *info, void *contexte);

int  fs_monter(void);                                    /* 0 si ext2 reconnu */
int  fs_chercher(const char *chemin, struct fichier_info *info);
int  fs_lire(const struct fichier_info *f, uint32_t decalage, void *tampon, uint32_t taille);
int  fs_lister(const char *chemin, rappel_lister rappel, void *contexte);
uint32_t fs_taille_bloc(void);
uint32_t fs_blocs_total(void);
uint32_t fs_blocs_libres(void);
