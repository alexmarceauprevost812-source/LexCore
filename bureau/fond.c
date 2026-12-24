/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - le fond d'ecran (lexos-fond), un par cote, calcule ici a la taille de l'ecran :
 *   - cote Linux, le look Professionnel de lexOS-2.0 : presque noir, une lueur chaude au
 *     centre, une ligne orange sous l'horloge (l'horloge et le reste : lexos-ecran) ;
 *   - cote Wine : l'image officielle « LexOS Pro » (IMAGE_WINE, faite par
 *     outils/fond-image.py), en entier, a la largeur de l'ecran, posee sur la barre, avec un
 *     fondu vers le noir au-dessus. Sans elle : du metal noir brosse, une courbe de lumiere
 *     rose, et le logo LexOS.
 * L'image devient le fond de la fenetre racine, puis le programme s'arrete : X garde
 * l'image (RetainPermanent), et les programmes qui veulent la connaitre la trouvent dans
 * _XROOTPMAP_ID ; celle de Wine est rangee dans _LEXOS_FOND_WINE, et lexos-fenetres change
 * de fond quand on change de cote.
 * Usage : lexos-fond */
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xft/Xft.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "commun.h"
#include "dessin.h"

#define IMAGE_WINE "/usr/share/lexos/fonds/wine.ppm"
#define FONDU 76        /* le haut de l'image sort du noir sur tant de lignes */
#define LUEUR 160       /* jusqu'a combien de points de la courbe on voit sa lumiere */

/* la lumiere de la courbe, son coeur, et la teinte du metal */
static const int lumiere[3] = { 226, 40, 106 }, coeur[3] = { 255, 176, 206 }, teinte[3] = { 9, 0, 4 };

static unsigned hachis(unsigned x) {            /* un nombre au hasard, toujours le meme pour x */
    x ^= x >> 15; x *= 0x2c1b3c6du; x ^= x >> 12; x *= 0x297a2d39u; x ^= x >> 15;
    return x;
}

/* Les calculs a virgule sont faits une fois par colonne ou par ligne, le reste est entier. */
static int peindre_metal(struct toile *t) {
    int l = t->l, h = t->h;
    int *courbe = malloc((size_t)l * sizeof *courbe), *eclat = malloc((size_t)l * sizeof *eclat), *jour = malloc((size_t)l * sizeof *jour);
    int dessus[LUEUR], dessous[LUEUR], fil[LUEUR];
    if (!courbe || !eclat || !jour) { free(courbe); free(eclat); free(jour); return 0; }
    for (int x = 0; x < l; x++) {
        double u = (double)x / l, k = u - 0.42;
        courbe[x] = (int)(16 * h * (0.835 - k * k * (k < 0 ? 0.80 : 0.72)));                       /* en seiziemes de point */
        eclat[x] = (int)(256 * (0.45 + 0.55 * exp(-pow((u - 0.16) / 0.20, 2)) + 0.30 * exp(-pow((u - 0.88) / 0.2, 2))));
        jour[x] = (int)(256 * (7 + 46 * exp(-pow((u - 0.60) / 0.15, 2)) + 9 * exp(-pow((u - 0.30) / 0.25, 2))));
    }
    for (int i = 0; i < LUEUR; i++) {
        double loin = 1 - (double)i / LUEUR;
        dessus[i] = (int)(256 * loin * (0.62 * exp(-i * 768.0 / h / 13) + 0.26 * exp(-i * 768.0 / h / 48)));
        dessous[i] = (int)(256 * loin * (0.50 * exp(-i * 768.0 / h / 6) + 0.10 * exp(-i * 768.0 / h / 40)));
        fil[i] = (int)(256 * exp(-i * i / 40.0));               /* le fil : i en seiziemes de point, par quatre */
    }
    for (int y = 0; y < h; y++) {
        int nuit = 256 - 150 * y / h;                           /* plus sombre vers le bas */
        unsigned char *p = t->rvb + y * l * 3;
        for (int x = 0; x < l; x++, p += 3) {
            /* des rayures fines, un peu en pente, longues d'environ 130 points */
            int rang = (y * 4 + x) >> 2, long_ = x + (int)(hachis((unsigned)rang) & 127), n = long_ >> 7, f = long_ & 127;
            int a = (int)(hachis((unsigned)(rang * 977 + n)) & 255), b = (int)(hachis((unsigned)(rang * 977 + n + 1)) & 255);
            int raie = (a * (128 - f) + b * f) / 128 - 128;     /* de -128 a 127 */
            int m = (jour[x] * nuit / 256) * (256 + raie) / 65536;
            int c[3] = { m + teinte[0], m + teinte[1], m + teinte[2] };
            int dy = y * 16 - courbe[x], ad = dy < 0 ? -dy : dy;
            if (ad < LUEUR * 16) {
                int g = (dy < 0 ? dessus : dessous)[ad / 16] * eclat[x] / 256;
                int q = ad / 4 < LUEUR ? fil[ad / 4] * (128 + eclat[x] / 2) / 256 : 0;
                for (int i = 0; i < 3; i++) c[i] += lumiere[i] * g / 256 + coeur[i] * q / 256;
            }
            for (int i = 0; i < 3; i++) p[i] = (unsigned char)(c[i] > 255 ? 255 : c[i]);
        }
    }
    free(courbe); free(eclat); free(jour);
    return 1;
}

/* Une image PPM (P6) dans la toile ; 0 si elle manque ou ne se lit pas. */
static int peindre_image(struct toile *t, const char *chemin) {
    int l = 0, h = 0, max = 0;
    FILE *f = fopen(chemin, "rb");
    if (!f) return 0;
    if (fscanf(f, "P6 %d %d %d", &l, &h, &max) != 3 || max != 255 || l < 2 || h < 2 || l > 4096 || h > 4096 || fgetc(f) == EOF) { fclose(f); return 0; }
    size_t n = (size_t)l * (size_t)h * 3;
    unsigned char *im = malloc(n);
    if (!im || fread(im, 1, n, f) != n) { free(im); fclose(f); return 0; }
    fclose(f);
    int haut_im = (int)((long long)t->l * h / l), utile = t->h - H_BARRE;
    int y0 = haut_im <= utile ? utile - haut_im : t->h - haut_im;       /* posee sur la barre ; plus haute : elle passe dessous */
    memset(t->rvb, 0, (size_t)t->l * (size_t)t->h * 3);
    for (int y = y0 < 0 ? 0 : y0; y < t->h && y < y0 + haut_im; y++) {
        int force = y0 > 0 && y - y0 < FONDU ? (y - y0) * 256 / FONDU : 256;
        int sy = (int)((long long)(y - y0) * (h - 1) * 256 / haut_im), ya = sy >> 8, fy = sy & 255;
        for (int x = 0; x < t->l; x++) {
            int sx = (int)((long long)x * (l - 1) * 256 / t->l), xa = sx >> 8, fx = sx & 255;
            const unsigned char *p = im + ((size_t)ya * (size_t)l + (size_t)xa) * 3, *q = p + l * 3;
            for (int i = 0; i < 3; i++) {
                int a = p[i] * (256 - fx) + p[i + 3] * fx, b = q[i] * (256 - fx) + q[i + 3] * fx;
                t->rvb[(y * t->l + x) * 3 + i] = (unsigned char)((((a >> 8) * (256 - fy) + (b >> 8) * fy) >> 8) * force >> 8);
            }
        }
    }
    free(im);
    return 1;
}

/* Une ellipse de lumiere, centree a 50 % et 38 %, qui finit aux coins ; `hachis` casse les
 * marches entre deux couleurs voisines. Puis la ligne orange, qui s'efface aux deux bouts. */
static void peindre_pro(struct toile *t) {
    static const double etapes[3][4] = { { 0, 0x17, 0x11, 0x0c }, { 0.55, 0x0b, 0x0b, 0x0c }, { 1, 0x06, 0x06, 0x06 } };
    double rx = t->l * 0.5 * 1.41421356, ry = t->h * 0.62 * 1.41421356;
    for (int y = 0; y < t->h; y++)
        for (int x = 0; x < t->l; x++) {
            double dx = (x + 0.5 - t->l * 0.5) / rx, dy = (y + 0.5 - t->h * 0.38) / ry, k = sqrt(dx * dx + dy * dy);
            const double *a = etapes[k < 0.55 ? 0 : 1], *b = a + 4;
            double part = k >= 1 ? 1 : (k - a[0]) / (b[0] - a[0]), grain = (hachis((unsigned)(y * t->l + x)) & 255) / 256.0;
            for (int i = 0; i < 3; i++) t->rvb[(y * t->l + x) * 3 + i] = (unsigned char)(a[i + 1] + (b[i + 1] - a[i + 1]) * part + grain);
        }
    int l = 410 * t->l / 1024, x0 = 461 * t->l / 1024 - l / 2, y0 = 159 * t->h / 768;
    for (int x = 0; x < l; x++) {
        int bout = x < l / 2 ? x : l - 1 - x;
        for (int y = y0; y < y0 + 2; y++) melanger(t->rvb + (y * t->l + x0 + x) * 3, 0xff, 0x6a, 0x1a, 140 * bout * 2 / l);
    }
}

static void ecrire(Display *d, XftDraw *dessin, const char *police, const char *nom_couleur, int x, int y, const char *texte) {
    int ecran = DefaultScreen(d);
    XftFont *f = XftFontOpenName(d, ecran, police);
    XftColor c;
    if (!f) { fprintf(stderr, "lexos-fond : police DejaVu introuvable\n"); return; }
    XftColorAllocName(d, DefaultVisual(d, ecran), DefaultColormap(d, ecran), nom_couleur, &c);
    XftDrawStringUtf8(dessin, &c, f, x, y, (const FcChar8 *)texte, (int)strlen(texte));
    XftFontClose(d, f);
}

static Pixmap peindre(Display *d, int cote) {
    int ecran = DefaultScreen(d), largeur = DisplayWidth(d, ecran), hauteur = DisplayHeight(d, ecran);
    Pixmap image = XCreatePixmap(d, RootWindow(d, ecran), (unsigned)largeur, (unsigned)hauteur, (unsigned)DefaultDepth(d, ecran));
    struct toile t = { largeur, hauteur, malloc((size_t)largeur * (size_t)hauteur * 3) };
    int image_la = t.rvb && cote == COTE_WINE && peindre_image(&t, IMAGE_WINE);        /* le nom y est deja */
    if (!t.rvb || (cote == COTE_WINE && !image_la && !peindre_metal(&t))) { fprintf(stderr, "lexos-fond : plus de memoire\n"); exit(1); }
    if (cote == COTE_LINUX || image_la) {
        if (!image_la) peindre_pro(&t);
        envoyer_toile(d, &t, image, DefaultGC(d, ecran));
        free(t.rvb);
        return image;
    }
    struct icone logo = lire_icone(ICONES "lexos.pam", 44);
    if (!logo.rvba) fprintf(stderr, "lexos-fond : " ICONES "lexos.pam introuvable, fond sans logo\n");
    poser_icone(&t, &logo, 20, 14, 0, hauteur, 255);
    envoyer_toile(d, &t, image, DefaultGC(d, ecran));
    free(logo.rvba);
    free(t.rvb);

    XftDraw *dessin = XftDrawCreate(d, image, DefaultVisual(d, ecran), DefaultColormap(d, ecran));
    XftMatrix penche = { 1, 0.2, 0, 1 };                /* le nom penche, comme son L */
    XftFont *f = XftFontOpen(d, ecran, XFT_FAMILY, XftTypeString, "DejaVu Sans", XFT_WEIGHT, XftTypeInteger, XFT_WEIGHT_BOLD,
                             XFT_PIXEL_SIZE, XftTypeDouble, 30.0, XFT_MATRIX, XftTypeMatrix, &penche, NULL);
    XftColor blanc;
    XftColorAllocName(d, DefaultVisual(d, ecran), DefaultColormap(d, ecran), "#f6f6f8", &blanc);
    if (f) XftDrawStringUtf8(dessin, &blanc, f, 74, 45, (const FcChar8 *)"LexOS", 5);
    ecrire(d, dessin, "DejaVu Sans:pixelsize=13", "#c79aac", 24, 80, "le côté Wine : les programmes Windows");
    ecrire(d, dessin, "DejaVu Sans:pixelsize=12", "#c79aac", 24, 100, "Ctrl+Alt+L : revenir du côté Linux");
    if (dessin) XftDrawDestroy(dessin);
    return image;
}

static void ranger(Display *d, const char *nom, Pixmap image) {
    XChangeProperty(d, DefaultRootWindow(d), XInternAtom(d, nom, False), XA_PIXMAP, 32, PropModeReplace,
                    (unsigned char *)&image, 1);
}

int main(void) {
    Display *d = XOpenDisplay(NULL);
    if (!d) { fprintf(stderr, "lexos-fond : pas de serveur X (DISPLAY ?)\n"); return 1; }
    Window racine = DefaultRootWindow(d);
    Pixmap image = peindre(d, COTE_LINUX), wine = peindre(d, COTE_WINE);

    /* l'image devient le fond de la racine, et reste apres nous */
    XSetWindowBackgroundPixmap(d, racine, image);
    XClearWindow(d, racine);
    ranger(d, FOND_LINUX, image);
    ranger(d, "ESETROOT_PMAP_ID", image);
    ranger(d, FOND_WINE, wine);
    XSetCloseDownMode(d, RetainPermanent);
    XCloseDisplay(d);
    return 0;
}
