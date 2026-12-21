/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - systeme de fichiers ext2 (lecture et ecriture)
 * Les chemins commencent par / ou sont relatifs a la racine : "lexos/portail.txt". */
#pragma once
#include <stdint.h>

struct fichier_info {
    uint32_t inode;
    uint32_t taille;
    int dossier;
    uint32_t modification;      /* date (secondes depuis 1970) */
    uint16_t permissions;       /* rwxrwxrwx + setuid/setgid/sticky (07777) */
    int lien;                   /* lien symbolique (seulement vu par fs_chercher_lien) */
    int prise;                  /* socket Unix (bind sur un chemin) */
    uint32_t liens;             /* noms qui menent a lui (0 : efface, encore ouvert) */
    uint32_t uid, gid;          /* proprietaire et groupe */
    uint8_t ferme;              /* l'enclos le laisse voir, mais en lecture seule */
    uint8_t passage;            /* dossier qui mene a l'enclos : on n'y voit que le chemin */
};

typedef void (*rappel_lister)(const char *nom, const struct fichier_info *info, void *contexte);

int  fs_monter(void);                                    /* 0 si ext2 reconnu */
void fs_cache_vider(void);         /* oublier les blocs en memoire (drop_caches) : rien n'est perdu, tout est deja ecrit */
int  fs_liberer_orphelins(void);   /* au montage : libere les fichiers effaces restes ouverts ; rend leur nombre */
int  fs_chercher(const char *chemin, struct fichier_info *info);        /* suit les liens */
int  fs_chemin_reel(const char *chemin, char *reel, uint32_t taille);   /* liens suivis, "." et ".." enleves */
int  fs_enclos_montre(const char *dossier_reel, const char *nom);      /* getdents : ce nom se voit-il ? */
int  fs_chercher_lien(const char *chemin, struct fichier_info *info);   /* sans suivre le dernier (lstat) */
int  fs_lien_lire(const struct fichier_info *f, char *cible, uint32_t taille);   /* readlink */
void fs_ouvert_prendre(uint32_t inode);   /* un objet ouvert de plus sur ce fichier */
void fs_ouvert_lacher(uint32_t inode);    /* derniere fermeture d'un fichier efface : liberer */
int  fs_lien_creer(const char *cible, const char *chemin);              /* symlink */
int  fs_lier(const char *ancien, const char *nouveau, int suivre);      /* link (lien dur) */
int  fs_prise_creer(const char *chemin, uint16_t permissions);          /* bind d'une socket Unix */
int  fs_permissions(struct fichier_info *f, uint16_t permissions);   /* chmod (sans verification de droits) */
int  fs_proprietaire(struct fichier_info *f, uint32_t uid, uint32_t gid);   /* chown ; -1 = garder */
/* Droits de l'appelant sur un fichier (DROIT_LIRE, _ECRIRE, _EXEC de identite.h) : 0 ou -13 (EACCES).
 * Root passe outre lecture et ecriture ; il lui faut un bit x pour executer un fichier. */
int  fs_droit(const struct fichier_info *f, int voulu);
int  fs_lire(const struct fichier_info *f, uint32_t decalage, void *tampon, uint32_t taille);
int  fs_lister(const char *chemin, rappel_lister rappel, void *contexte);
uint32_t fs_taille_bloc(void);
uint32_t fs_blocs_total(void);
uint32_t fs_blocs_libres(void);
uint32_t fs_inodes_libres(void);
int fs_lecture_seule(void);   /* 1 apres une erreur d'ecriture du disque : tout ce qui modifie rend EROFS */
int fs_actualiser(struct fichier_info *f);              /* relire taille et date sur le disque */

/* Ecriture. Les erreurs sont des codes errno de Linux, en negatif
 * (-2 ENOENT, -17 EEXIST, -20 ENOTDIR, -21 EISDIR, -28 ENOSPC, -39 ENOTEMPTY...). */
int fs_ecrire(struct fichier_info *f, uint32_t decalage, const void *tampon, uint32_t taille);
int fs_tronquer(struct fichier_info *f, uint32_t taille);
int fs_dater(struct fichier_info *f, uint32_t acces, uint32_t modification);   /* touch, utimensat */
int fs_creer(const char *chemin, int dossier, struct fichier_info *info);
int fs_supprimer(const char *chemin, int dossier);
int fs_renommer(const char *ancien, const char *nouveau);
int fs_entree_suivante(const struct fichier_info *dossier, uint32_t *pos, char *nom,
                       uint32_t *inode, uint8_t *type);
