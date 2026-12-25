/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - ouvrir un fichier ou un programme du cote Wine. Un nom de fichier n'est jamais lu par
 * le shell : il passe entre apostrophes. Pour lexos-icones-bureau et lexos-atelier. */
#ifndef LEXOS_OUVRIR_H
#define LEXOS_OUVRIR_H
#include <stdio.h>
#include <string.h>
#include "commun.h"

/* Entre apostrophes, pour le shell. */
static inline void citer(const char *s, char *but, size_t place) {
    size_t n = 0;
    but[n++] = '\'';
    for (; *s && n + 6 < place; s++) {
        if (*s == '\'') { memcpy(but + n, "'\\''", 4); n += 4; }
        else but[n++] = *s;
    }
    but[n++] = '\'';
    but[n] = 0;
}

/* Lance le programme ; avec un fichier (son chemin au complet), il le recoit comme Windows l'ecrit (Z: est la racine). */
static inline void lancer_avec(const char *programme, const char *fichier) {
    char windows[1024], prog[1024], arg[2048] = "", commande[4096];
    citer(programme, prog, sizeof prog);
    if (fichier) {
        snprintf(windows, sizeof windows, "Z:%s", fichier);
        for (char *p = windows; *p; p++) if (*p == '/') *p = '\\';
        citer(windows, arg, sizeof arg);
    }
    snprintf(commande, sizeof commande, "exec %s %s", prog, arg);
    lancer(commande);
}

/* Un programme de LexOS : il recoit le chemin tel quel. */
static inline void lancer_programme(const char *programme, const char *chemin) {
    char arg[2048], commande[2200];
    citer(chemin, arg, sizeof arg);
    snprintf(commande, sizeof commande, "exec %s %s", programme, arg);
    lancer(commande);
}
#endif
