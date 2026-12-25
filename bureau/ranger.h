/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - deplacer un fichier d'un dossier a l'autre sans jamais en ecraser un : le nom deja
 * pris devient « nom (2).zip ». Pour le bureau et la corbeille, sur le meme disque. */
#ifndef LEXOS_RANGER_H
#define LEXOS_RANGER_H
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "sur.h"

static inline int deplacer(const char *de, const char *nom, const char *vers) {
    char a[800], b[820];
    struct stat s;
    if (!vrai_dossier(de) || !vrai_dossier(vers)) return 0;     /* un lien enverrait le fichier ailleurs */
    const char *p = strrchr(nom, '.');
    int n = p && p != nom ? (int)(p - nom) : (int)strlen(nom);
    snprintf(a, sizeof a, "%s/%s", de, nom);
    snprintf(b, sizeof b, "%s/%s", vers, nom);
    for (int i = 2; lstat(b, &s) == 0; i++) {
        if (i > 999) return 0;
        snprintf(b, sizeof b, "%s/%.*s (%d)%s", vers, n, nom, i, nom + n);
    }
    return rename(a, b) == 0;
}
#endif
