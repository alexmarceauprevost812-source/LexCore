/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - le fond d'ecran (lexos-fond) : du metal noir brosse, une courbe de lumiere
 * orange, et le logo LexOS en haut a gauche. Tout est calcule ici, a la taille de
 * l'ecran (aucune image de depart) : c'est un dessin original, dans le style de
 * lexos-gamer. L'image devient le fond de la fenetre racine, puis le programme
 * s'arrete : X garde l'image (RetainPermanent), et les programmes qui veulent la
 * connaitre la trouvent dans _XROOTPMAP_ID.
 * Il prepare aussi le fond du cote Wine (la courbe est rose), range dans
 * _LEXOS_FOND_WINE : lexos-fenetres change de fond quand on change de cote.
 * Usage : lexos-fond [sous-titre] */
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xft/Xft.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "commun.h"
#include "dessin.h"

#define LUEUR 160       /* jusqu'a combien de points de la courbe on voit sa lumiere */

/* du cote Linux, puis du cote Wine : la lumiere, son coeur, et la teinte du metal */
static const int lumiere[2][3] = { { 255, 98, 0 }, { 226, 40, 106 } };
static const int coeur[2][3]   = { { 255, 214, 130 }, { 255, 176, 206 } };
static const int teinte[2][3]  = { { 0, 0, 1 }, { 9, 0, 4 } };

static unsigned hachis(unsigned x) {            /* un nombre au hasard, toujours le meme pour x */
    x ^= x >> 15; x *= 0x2c1b3c6du; x ^= x >> 12; x *= 0x297a2d39u; x ^= x >> 15;
    return x;
}

/* Les calculs a virgule sont faits une fois par colonne ou par ligne, le reste est entier. */
static int peindre_metal(struct toile *t, int cote) {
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
            int c[3] = { m + teinte[cote][0], m + teinte[cote][1], m + teinte[cote][2] };
            int dy = y * 16 - courbe[x], ad = dy < 0 ? -dy : dy;
            if (ad < LUEUR * 16) {
                int g = (dy < 0 ? dessus : dessous)[ad / 16] * eclat[x] / 256;
                int q = ad / 4 < LUEUR ? fil[ad / 4] * (128 + eclat[x] / 2) / 256 : 0;
                for (int i = 0; i < 3; i++) c[i] += lumiere[cote][i] * g / 256 + coeur[cote][i] * q / 256;
            }
            for (int i = 0; i < 3; i++) p[i] = (unsigned char)(c[i] > 255 ? 255 : c[i]);
        }
    }
    free(courbe); free(eclat); free(jour);
    return 1;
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

static Pixmap peindre(Display *d, int cote, const char *sous_titre, const char *aide) {
    int ecran = DefaultScreen(d), largeur = DisplayWidth(d, ecran), hauteur = DisplayHeight(d, ecran);
    Pixmap image = XCreatePixmap(d, RootWindow(d, ecran), (unsigned)largeur, (unsigned)hauteur, (unsigned)DefaultDepth(d, ecran));
    struct toile t = { largeur, hauteur, malloc((size_t)largeur * (size_t)hauteur * 3) };
    if (!t.rvb || !peindre_metal(&t, cote)) { fprintf(stderr, "lexos-fond : plus de memoire\n"); exit(1); }
    struct icone logo = lire_icone(ICONES "lexos.pam", 44);
    if (!logo.rvba) fprintf(stderr, "lexos-fond : " ICONES "lexos.pam introuvable, fond sans logo\n");
    poser_icone(&t, &logo, 20, 14, 0, hauteur, 255);
    envoyer_toile(d, &t, image, DefaultGC(d, ecran));
    free(logo.rvba);
    free(t.rvb);

    XftDraw *dessin = XftDrawCreate(d, image, DefaultVisual(d, ecran), DefaultColormap(d, ecran));
    const char *pale = cote == COTE_WINE ? "#c79aac" : "#a9a49f";
    XftMatrix penche = { 1, 0.2, 0, 1 };                /* le nom penche, comme son L */
    XftFont *f = XftFontOpen(d, ecran, XFT_FAMILY, XftTypeString, "DejaVu Sans", XFT_WEIGHT, XftTypeInteger, XFT_WEIGHT_BOLD,
                             XFT_PIXEL_SIZE, XftTypeDouble, 30.0, XFT_MATRIX, XftTypeMatrix, &penche, NULL);
    XftColor blanc;
    XftColorAllocName(d, DefaultVisual(d, ecran), DefaultColormap(d, ecran), "#f6f6f8", &blanc);
    if (f) XftDrawStringUtf8(dessin, &blanc, f, 74, 45, (const FcChar8 *)"LexOS", 5);
    ecrire(d, dessin, "DejaVu Sans:pixelsize=13", pale, 24, 80, sous_titre);
    ecrire(d, dessin, "DejaVu Sans:pixelsize=12", pale, 24, 100, aide);
    if (dessin) XftDrawDestroy(dessin);
    return image;
}

static void ranger(Display *d, const char *nom, Pixmap image) {
    XChangeProperty(d, DefaultRootWindow(d), XInternAtom(d, nom, False), XA_PIXMAP, 32, PropModeReplace,
                    (unsigned char *)&image, 1);
}

int main(int argc, char **argv) {
    Display *d = XOpenDisplay(NULL);
    if (!d) { fprintf(stderr, "lexos-fond : pas de serveur X (DISPLAY ?)\n"); return 1; }
    Window racine = DefaultRootWindow(d);
    Pixmap image = peindre(d, COTE_LINUX, argc > 1 ? argv[1] : "le cœur : LexCore", "Ctrl+Alt+L : aller du côté Wine");
    Pixmap wine = peindre(d, COTE_WINE, "le côté Wine : les programmes Windows", "Ctrl+Alt+L : revenir du côté Linux");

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
