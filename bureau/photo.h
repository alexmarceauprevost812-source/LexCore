/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - une image du disque (PNG ou PPM), et la poser dans une toile, a la bonne taille.
 * Pour lexos-image et lexos-parametres. */
#ifndef LEXOS_PHOTO_H
#define LEXOS_PHOTO_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "dessin.h"
#include "png.h"
#include "lire.h"

struct photo { int l, h; unsigned char *rvb; };         /* rvb NULL : elle ne se lit pas */

static inline int est_photo(const char *nom) {
    const char *p = strrchr(nom, '.');
    return p && (!strcasecmp(p, ".png") || !strcasecmp(p, ".ppm"));
}

static inline struct photo lire_photo(const char *chemin) {
    struct photo p = { 0, 0, NULL };
    FILE *f = ouvrir_lecture(chemin);
    unsigned char *t = NULL;
    long n = -1;
    if (f && fseek(f, 0, SEEK_END) == 0 && (n = ftell(f)) > 0 && n <= 64L * 1024 * 1024 && fseek(f, 0, SEEK_SET) == 0 && (t = malloc((size_t)n + 1)) != NULL &&
        fread(t, 1, (size_t)n, f) == (size_t)n) {
        t[n] = 0;
        if (n > 2 && t[0] == 'P' && t[1] == '6') {
            int v[3] = { 0, 0, 0 }, k = 0;
            long i = 2;
            while (k < 3 && i < n) {
                if (t[i] == '#') { while (i < n && t[i] != '\n') i++; continue; }
                if (t[i] < '0' || t[i] > '9') { i++; continue; }
                while (i < n && t[i] >= '0' && t[i] <= '9') { if (v[k] < 100000) v[k] = v[k] * 10 + t[i] - '0'; i++; }
                k++;
            }
            i++;                        /* un seul blanc, puis les points */
            if (k == 3 && v[2] == 255 && v[0] > 0 && v[1] > 0 && v[0] <= PNG_MAX_COTE && v[1] <= PNG_MAX_COTE && v[0] * v[1] <= PNG_MAX_POINTS && n - i >= (long)v[0] * v[1] * 3) {
                memmove(t, t + i, (size_t)v[0] * (size_t)v[1] * 3);
                p = (struct photo){ v[0], v[1], t };
                t = NULL;
            }
        } else p.rvb = lire_png(t, (size_t)n, &p.l, &p.h, 16);
    }
    free(t);
    if (f) fclose(f);
    return p;
}

/* Pose la photo au milieu du rectangle l x h, avec la moyenne des points. couvrir : elle le
 * remplit au complet (ses bords depassent) ; sinon, elle y entre, sans etre agrandie. */
static inline void poser_photo(struct toile *t, const struct photo *p, int x0, int y0, int l, int h, int couvrir) {
    if (!p->rvb || l < 1 || h < 1) return;
    double e = (double)l / p->l, eh = (double)h / p->h;
    if (couvrir ? eh > e : eh < e) e = eh;
    if (!couvrir && e > 1) e = 1;
    int pl = (int)(p->l * e + .5), ph = (int)(p->h * e + .5);
    if (pl < 1) pl = 1;
    if (ph < 1) ph = 1;
    int dx = (l - pl) / 2, dy = (h - ph) / 2;
    for (int y = 0; y < h; y++) {
        int v = y - dy;
        if (v < 0 || v >= ph || y0 + y < 0 || y0 + y >= t->h) continue;
        int j0 = (int)((long long)v * p->h / ph), j1 = (int)((long long)(v + 1) * p->h / ph);
        if (j1 <= j0) j1 = j0 + 1;
        for (int x = 0; x < l; x++) {
            int u = x - dx, s[3] = { 0, 0, 0 }, n = 0;
            if (u < 0 || u >= pl || x0 + x < 0 || x0 + x >= t->l) continue;
            int i0 = (int)((long long)u * p->l / pl), i1 = (int)((long long)(u + 1) * p->l / pl);
            if (i1 <= i0) i1 = i0 + 1;
            for (int j = j0; j < j1; j++)
                for (int i = i0; i < i1; i++, n++) {
                    const unsigned char *q = p->rvb + ((size_t)j * (size_t)p->l + (size_t)i) * 3;
                    s[0] += q[0]; s[1] += q[1]; s[2] += q[2];
                }
            unsigned char *q = t->rvb + ((y0 + y) * t->l + x0 + x) * 3;
            for (int c = 0; c < 3; c++) q[c] = (unsigned char)(s[c] / n);
        }
    }
}
#endif
