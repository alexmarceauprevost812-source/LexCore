/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - dessiner en memoire : une toile (3 octets par point), des icones avec leur
 * transparence (PAM, faites par outils/icones.py), puis l'envoi au serveur X. */
#ifndef LEXOS_DESSIN_H
#define LEXOS_DESSIN_H
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ICONES "/usr/share/lexos/icones/"

struct toile { int l, h; unsigned char *rvb; };
struct icone { int c; unsigned char *rvba; };      /* un carre de c points ; rvba NULL : pas d'icone */

static inline int decalage(unsigned long masque) {
    int n = 0;
    while (masque && !(masque & 1)) { masque >>= 1; n++; }
    return n;
}

static inline void melanger(unsigned char *p, int r, int v, int b, int alpha) {     /* alpha : 0 a 255 */
    p[0] = (unsigned char)(p[0] + (r - p[0]) * alpha / 255);
    p[1] = (unsigned char)(p[1] + (v - p[1]) * alpha / 255);
    p[2] = (unsigned char)(p[2] + (b - p[2]) * alpha / 255);
}

/* Lit une bande d'icones carrees posees cote a cote (PAM, RVBA) et ramene chacune a `taille`
 * points (moyenne des points). Rend leur nombre : 0 si le fichier manque, ne va pas, ou en a
 * plus de `max`. */
static inline int lire_bande(const char *chemin, int taille, struct icone *but, int max) {
    int l = 0, h = 0, prof = 0, nb = 0;
    char ligne[128];
    FILE *f = fopen(chemin, "rb");
    if (!f) return 0;
    if (fgets(ligne, sizeof ligne, f) && !strncmp(ligne, "P7", 2))
        while (fgets(ligne, sizeof ligne, f) && strncmp(ligne, "ENDHDR", 6)) {
            sscanf(ligne, "WIDTH %d", &l);
            sscanf(ligne, "HEIGHT %d", &h);
            sscanf(ligne, "DEPTH %d", &prof);
        }
    if (h >= taille && h <= 1024 && l >= h && l % h == 0 && l / h <= max && prof == 4) {
        size_t n = (size_t)l * (size_t)h * 4;
        unsigned char *source = malloc(n);
        if (source && fread(source, 1, n, f) == n)
            for (; nb < l / h; nb++) {
                but[nb] = (struct icone){ taille, malloc((size_t)taille * (size_t)taille * 4) };
                if (!but[nb].rvba) break;
                for (int y = 0; y < taille; y++)
                    for (int x = 0; x < taille; x++) {
                        int s[4] = { 0, 0, 0, 0 }, vus = 0;
                        for (int j = y * h / taille; j < (y + 1) * h / taille; j++)
                            for (int i = x * h / taille; i < (x + 1) * h / taille; i++) {
                                unsigned char *p = source + (j * l + nb * h + i) * 4;
                                for (int k = 0; k < 3; k++) s[k] += p[k] * p[3];
                                s[3] += p[3];
                                vus++;
                            }
                        unsigned char *q = but[nb].rvba + (y * taille + x) * 4;
                        for (int k = 0; k < 3; k++) q[k] = (unsigned char)(s[3] ? s[k] / s[3] : 0);
                        q[3] = (unsigned char)(s[3] / vus);
                    }
            }
        free(source);
    }
    fclose(f);
    return nb;
}

/* Une seule icone ; rvba reste NULL si elle ne se lit pas. */
static inline struct icone lire_icone(const char *chemin, int taille) {
    struct icone ic = { taille, NULL };
    lire_bande(chemin, taille, &ic, 1);
    return ic;
}

/* Pose l'icone en (x, y), seulement entre les lignes haut et bas ; force : 0 a 255. */
static inline void poser_icone(struct toile *t, const struct icone *ic, int x, int y, int haut, int bas, int force) {
    if (!ic->rvba) return;
    for (int j = 0; j < ic->c; j++) {
        if (y + j < haut || y + j >= bas || y + j < 0 || y + j >= t->h) continue;
        for (int i = 0; i < ic->c; i++) {
            if (x + i < 0 || x + i >= t->l) continue;
            const unsigned char *p = ic->rvba + (j * ic->c + i) * 4;
            melanger(t->rvb + ((y + j) * t->l + x + i) * 3, p[0], p[1], p[2], p[3] * force / 255);
        }
    }
}

/* Combien (0 a 255) le point (x, y) est dans le rectangle l x h aux coins ronds de rayon r. */
static inline int dans_arrondi(int x, int y, int l, int h, int r) {
    if (x < 0 || y < 0 || x >= l || y >= h) return 0;
    int dx = x < r ? r - x : x >= l - r ? x - (l - r - 1) : 0;
    int dy = y < r ? r - y : y >= h - r ? y - (h - r - 1) : 0;
    if (!dx || !dy) return 255;
    int trop = dx * dx + dy * dy - r * r;          /* environ 2 r par point de distance */
    if (trop <= -r) return 255;
    if (trop >= r) return 0;
    return (r - trop) * 255 / (2 * r);
}

/* Un rectangle aux coins ronds : son contour d'un point, puis l'interieur (force : 0 a 255). */
static inline void rect_rond(struct toile *t, int x0, int y0, int l, int h, int r, unsigned contour, unsigned dedans, int force) {
    for (int y = 0; y < h; y++)
        for (int x = 0; x < l; x++) {
            unsigned char *p = t->rvb + ((y0 + y) * t->l + x0 + x) * 3;
            melanger(p, (int)(contour >> 16 & 255), (int)(contour >> 8 & 255), (int)(contour & 255), dans_arrondi(x, y, l, h, r));
            melanger(p, (int)(dedans >> 16 & 255), (int)(dedans >> 8 & 255), (int)(dedans & 255), dans_arrondi(x - 1, y - 1, l - 2, h - 2, r - 1) * force / 255);
        }
}

static inline void envoyer_toile_a(Display *d, const struct toile *t, Drawable ou, GC gc, int x0, int y0) {
    int ecran = DefaultScreen(d);
    Visual *v = DefaultVisual(d, ecran);
    XImage *im = XCreateImage(d, v, (unsigned)DefaultDepth(d, ecran), ZPixmap, 0, NULL, (unsigned)t->l, (unsigned)t->h, 32, 0);
    if (!im) return;
    im->data = malloc((size_t)im->bytes_per_line * (size_t)t->h);
    if (im->data) {
        int dr = decalage(v->red_mask), dv = decalage(v->green_mask), db = decalage(v->blue_mask);
        int un = 1;
        im->byte_order = *(char *)&un ? LSBFirst : MSBFirst;
        if (im->bits_per_pixel == 32 && v->red_mask >> dr == 0xFF)
            for (int y = 0; y < t->h; y++) {
                const unsigned char *p = t->rvb + y * t->l * 3;
                unsigned int *q = (unsigned int *)(void *)(im->data + y * im->bytes_per_line);
                for (int x = 0; x < t->l; x++, p += 3)
                    q[x] = (unsigned)p[0] << dr | (unsigned)p[1] << dv | (unsigned)p[2] << db;
            }
        else
            for (int y = 0; y < t->h; y++)
                for (int x = 0; x < t->l; x++) {
                    const unsigned char *p = t->rvb + (y * t->l + x) * 3;
                    XPutPixel(im, x, y, (p[0] * (v->red_mask >> dr) / 255) << dr | (p[1] * (v->green_mask >> dv) / 255) << dv |
                              (p[2] * (v->blue_mask >> db) / 255) << db);
                }
        XPutImage(d, ou, gc, im, 0, 0, x0, y0, (unsigned)t->l, (unsigned)t->h);
    }
    XDestroyImage(im);
}

static inline void envoyer_toile(Display *d, const struct toile *t, Drawable ou, GC gc) { envoyer_toile_a(d, t, ou, gc, 0, 0); }

/* Le contraire : relit un morceau d'image (le fond d'ecran, sous le dock). 0 si c'est impossible. */
static inline int recevoir_toile(Display *d, struct toile *t, Pixmap de, int x0, int y0) {
    Visual *v = DefaultVisual(d, DefaultScreen(d));
    XImage *im = XGetImage(d, de, x0, y0, (unsigned)t->l, (unsigned)t->h, AllPlanes, ZPixmap);
    if (!im) return 0;
    int dr = decalage(v->red_mask), dv = decalage(v->green_mask), db = decalage(v->blue_mask);
    for (int y = 0; y < t->h; y++)
        for (int x = 0; x < t->l; x++) {
            unsigned long c = XGetPixel(im, x, y);
            unsigned char *p = t->rvb + (y * t->l + x) * 3;
            p[0] = (unsigned char)(((c & v->red_mask) >> dr) * 255 / (v->red_mask >> dr));
            p[1] = (unsigned char)(((c & v->green_mask) >> dv) * 255 / (v->green_mask >> dv));
            p[2] = (unsigned char)(((c & v->blue_mask) >> db) * 255 / (v->blue_mask >> db));
        }
    XDestroyImage(im);
    return 1;
}
#endif
