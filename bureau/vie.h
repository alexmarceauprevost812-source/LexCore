/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - la vie dans les icones du cote Wine (lexos-favoris et lexos-menu). La souris passe
 * dessus : l'icone bouge ; la souris part : elle revient. Au repos, rien n'est redessine.
 *   - une icone qui a sa bande (<nom>-anime.pam : jusqu'a 16 images carrees, cote a cote, de
 *     fermee a ouverte) la joue ; la premiere image est la meme que <nom>.pam ;
 *   - les autres ont la projection de l'horloge : une lentille s'allume sous l'icone, et sa
 *     lumiere la souleve.
 * LEXOS_VIE=<ms> : la duree du mouvement (420 sinon) ; les essais la rallongent pour prendre
 * une photo en plein milieu. */
#ifndef LEXOS_VIE_H
#define LEXOS_VIE_H
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "dessin.h"

#define VIE_IMAGES 16
#define VIE_MS     25           /* d'une image a l'autre */

struct vie { int nb; struct icone images[VIE_IMAGES]; };        /* nb 0 : pas de bande */

static inline long vie_heure(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static inline int vie_duree(void) {
    static int duree;
    if (!duree) {
        const char *r = getenv("LEXOS_VIE");
        duree = r ? atoi(r) : 420;
        if (duree < 1 || duree > 60000) duree = 420;
    }
    return duree;
}

static inline void lire_vie(struct vie *v, const char *icone, int taille) {
    char chemin[256];
    snprintf(chemin, sizeof chemin, ICONES "%s-anime.pam", icone);
    v->nb = *icone == '/' ? 0 : lire_bande(chemin, taille, v->images, VIE_IMAGES);
}

static inline void oublier_vie(struct vie *v) {
    for (int k = 0; k < v->nb; k++) free(v->images[k].rvba);
    v->nb = 0;
}

/* Avance ou recule *ou (0 a vie_duree()) de `ms` ; 1 si ca a bouge. */
static inline int avancer_vie(int *ou, int allumee, long ms) {
    int avant = *ou, max = vie_duree();
    long apres = avant + (allumee ? ms : -ms);
    *ou = apres < 0 ? 0 : apres > max ? max : (int)apres;
    return *ou != avant;
}

static inline int vie_saut(int c) { return c / 9; }     /* de combien une icone de c points se souleve */

/* L'icone a l'instant `ou`, dans son carre et vie_saut() points au-dessus, pas plus. A 0, c'est l'icone fixe, point pour point. */
static inline void poser_vivante(struct toile *t, const struct icone *fixe, const struct vie *v, int ou, int x, int y, int haut, int bas, int force) {
    int c = fixe->c, max = vie_duree();
    if (ou <= 0 || !fixe->rvba) { poser_icone(t, fixe, x, y, haut, bas, force); return; }
    if (v->nb) { poser_icone(t, &v->images[(long)ou * (v->nb - 1) / max], x, y, haut, bas, force); return; }
    int reste = 256 - (int)(256L * ou / max), f = 256 - reste * reste / 256;    /* vite, puis doux */
    for (int j = 0; j < c; j++) {                       /* j : la hauteur au-dessus de la lentille */
        int yy = y + c - 1 - j, demi = c * 22 / 100 + j * 28 / 100, force_j = 110 * (c - j) / c;
        if (yy < haut || yy >= bas || yy < 0 || yy >= t->h) continue;
        for (int i = -demi; i <= demi; i++) {
            int xx = x + c / 2 + i, bord = demi - (i < 0 ? -i : i);
            if (xx < x || xx >= x + c || xx < 0 || xx >= t->l) continue;
            int a = force_j * (bord > 4 ? 4 : bord) / 4;
            if (j < 2 && bord > 0) a = 235;             /* la lentille */
            melanger(t->rvb + (yy * t->l + xx) * 3, 0xff, 0xdc, 0xb0, a * f / 256);
        }
    }
    poser_icone(t, fixe, x, y - (vie_saut(c) * f + 128) / 256, haut, bas, force);
}
#endif
