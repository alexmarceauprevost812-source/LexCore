/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - qui fait l'appel : utilisateur et groupes d'un processus, comme Linux.
 * Reel (qui a lance), effectif (dont les droits comptent), sauve (pour revenir
 * apres un setuid). 0 = root, qui passe outre les permissions de lecture et
 * d'ecriture des fichiers. Les taches du noyau (shell, essais) sont root. */
#ifndef IDENTITE_H
#define IDENTITE_H
#include <stdint.h>

#define GROUPES_MAX 32
struct identite {
    uint32_t uid, euid, suid;           /* utilisateur : reel, effectif, sauve */
    uint32_t gid, egid, sgid;           /* groupe : reel, effectif, sauve */
    uint32_t nb_groupes;                /* groupes supplementaires (setgroups) */
    uint32_t groupes[GROUPES_MAX];
};

#define DROIT_LIRE   4
#define DROIT_ECRIRE 2
#define DROIT_EXEC   1

const struct identite *identite_courante(void);
int identite_membre(const struct identite *i, uint32_t gid);   /* egid ou un groupe supplementaire */

#endif
