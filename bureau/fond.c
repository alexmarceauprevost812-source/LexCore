/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - le fond d'ecran (lexos-fond) : un degrade du bleu nuit au bleu LexOS, et
 * "LexOS" au centre, en DejaVu lisse (Xft). L'image devient le fond de la fenetre
 * racine, puis le programme s'arrete : X garde l'image (RetainPermanent), et les
 * programmes qui veulent la connaitre la trouvent dans _XROOTPMAP_ID.
 * Il prepare aussi le fond du cote Wine (lie de vin), range dans _LEXOS_FOND_WINE :
 * lexos-fenetres change de fond quand on change de cote.
 * Usage : lexos-fond [sous-titre] */
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xft/Xft.h>
#include <stdio.h>
#include <string.h>
#include "commun.h"

/* haut et bas du degrade : bleu nuit et bleu LexOS ; lie de vin du cote Wine */
static const int haut[2][3] = { { 0x0b, 0x1d, 0x33 }, { 0x26, 0x0c, 0x1a } };
static const int bas[2][3]  = { { 0x1f, 0x4e, 0x79 }, { 0x6e, 0x24, 0x45 } };

static unsigned long couleur_rvb(Display *d, int ecran, int r, int v, int b) {
    XColor c = { 0 };
    c.red = (unsigned short)(r * 257); c.green = (unsigned short)(v * 257); c.blue = (unsigned short)(b * 257);
    c.flags = DoRed | DoGreen | DoBlue;
    if (!XAllocColor(d, DefaultColormap(d, ecran), &c)) return BlackPixel(d, ecran);
    return c.pixel;
}

static void ecrire_centre(Display *d, XftDraw *dessin, XftFont *police, XftColor *c, int largeur, int y, const char *texte) {
    XGlyphInfo mesure;
    XftTextExtentsUtf8(d, police, (const FcChar8 *)texte, (int)strlen(texte), &mesure);
    XftDrawStringUtf8(dessin, c, police, (largeur - mesure.xOff) / 2, y, (const FcChar8 *)texte, (int)strlen(texte));
}

static Pixmap peindre(Display *d, int cote, const char *sous_titre, const char *aide) {
    int ecran = DefaultScreen(d), largeur = DisplayWidth(d, ecran), hauteur = DisplayHeight(d, ecran);
    Visual *visuel = DefaultVisual(d, ecran);
    Colormap cmap = DefaultColormap(d, ecran);
    Pixmap image = XCreatePixmap(d, RootWindow(d, ecran), (unsigned)largeur, (unsigned)hauteur, (unsigned)DefaultDepth(d, ecran));
    GC gc = XCreateGC(d, image, 0, NULL);

    /* le degrade, une bande de 4 lignes a la fois (assez fin a l'oeil, et rapide) */
    for (int y = 0; y < hauteur; y += 4) {
        int t[3];
        for (int i = 0; i < 3; i++) t[i] = haut[cote][i] + (bas[cote][i] - haut[cote][i]) * y / hauteur;
        XSetForeground(d, gc, couleur_rvb(d, ecran, t[0], t[1], t[2]));
        XFillRectangle(d, image, gc, 0, y, (unsigned)largeur, 4);
    }
    XFreeGC(d, gc);

    /* "LexOS", le sous-titre et l'aide, en DejaVu Sans lisse */
    XftDraw *dessin = XftDrawCreate(d, image, visuel, cmap);
    XftFont *grande = XftFontOpenName(d, ecran, "DejaVu Sans:bold:pixelsize=72");
    XftFont *petite = XftFontOpenName(d, ecran, "DejaVu Sans:pixelsize=18");
    XftFont *menue = XftFontOpenName(d, ecran, "DejaVu Sans:pixelsize=14");
    XftColor blanc, pale;
    XftColorAllocName(d, visuel, cmap, "#f2f6fa", &blanc);
    XftColorAllocName(d, visuel, cmap, cote == COTE_WINE ? "#d8b3c3" : "#9fb6cc", &pale);
    if (dessin && grande && petite && menue) {
        ecrire_centre(d, dessin, grande, &blanc, largeur, hauteur / 2, "LexOS");
        ecrire_centre(d, dessin, petite, &pale, largeur, hauteur / 2 + 40, sous_titre);
        ecrire_centre(d, dessin, menue, &pale, largeur, hauteur / 2 + 72, aide);
    } else {
        fprintf(stderr, "lexos-fond : police DejaVu introuvable, degrade seul\n");
    }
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
