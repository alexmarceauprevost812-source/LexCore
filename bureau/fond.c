/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - le fond d'ecran (lexos-fond) : un degrade du bleu nuit au bleu LexOS, et
 * "LexOS" au centre, en DejaVu lisse (Xft). L'image devient le fond de la fenetre
 * racine, puis le programme s'arrete : X garde l'image (RetainPermanent), et les
 * programmes qui veulent la connaitre la trouvent dans _XROOTPMAP_ID.
 * Usage : lexos-fond [sous-titre] */
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xft/Xft.h>
#include <stdio.h>
#include <string.h>

/* haut et bas du degrade (bleu nuit, bleu LexOS) */
#define HAUT_R 0x0b
#define HAUT_V 0x1d
#define HAUT_B 0x33
#define BAS_R  0x1f
#define BAS_V  0x4e
#define BAS_B  0x79

static unsigned long couleur(Display *d, int ecran, int r, int v, int b) {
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

int main(int argc, char **argv) {
    Display *d = XOpenDisplay(NULL);
    if (!d) { fprintf(stderr, "lexos-fond : pas de serveur X (DISPLAY ?)\n"); return 1; }
    int ecran = DefaultScreen(d);
    Window racine = RootWindow(d, ecran);
    int largeur = DisplayWidth(d, ecran), hauteur = DisplayHeight(d, ecran);
    Visual *visuel = DefaultVisual(d, ecran);
    Colormap cmap = DefaultColormap(d, ecran);
    Pixmap image = XCreatePixmap(d, racine, (unsigned)largeur, (unsigned)hauteur, (unsigned)DefaultDepth(d, ecran));
    GC gc = XCreateGC(d, image, 0, NULL);

    /* le degrade, une bande de 4 lignes a la fois (assez fin a l'oeil, et rapide) */
    for (int y = 0; y < hauteur; y += 4) {
        int r = HAUT_R + (BAS_R - HAUT_R) * y / hauteur;
        int v = HAUT_V + (BAS_V - HAUT_V) * y / hauteur;
        int b = HAUT_B + (BAS_B - HAUT_B) * y / hauteur;
        XSetForeground(d, gc, couleur(d, ecran, r, v, b));
        XFillRectangle(d, image, gc, 0, y, (unsigned)largeur, 4);
    }

    /* "LexOS" et le sous-titre, en DejaVu Sans lisse */
    XftDraw *dessin = XftDrawCreate(d, image, visuel, cmap);
    XftFont *grande = XftFontOpenName(d, ecran, "DejaVu Sans:bold:pixelsize=72");
    XftFont *petite = XftFontOpenName(d, ecran, "DejaVu Sans:pixelsize=18");
    XftColor blanc, pale;
    XftColorAllocName(d, visuel, cmap, "#f2f6fa", &blanc);
    XftColorAllocName(d, visuel, cmap, "#9fb6cc", &pale);
    if (dessin && grande && petite) {
        ecrire_centre(d, dessin, grande, &blanc, largeur, hauteur / 2, "LexOS");
        ecrire_centre(d, dessin, petite, &pale, largeur, hauteur / 2 + 40,
                      argc > 1 ? argv[1] : "le cœur : LexCore");
    } else {
        fprintf(stderr, "lexos-fond : police DejaVu introuvable, degrade seul\n");
    }

    /* l'image devient le fond de la racine, et reste apres nous */
    XSetWindowBackgroundPixmap(d, racine, image);
    XClearWindow(d, racine);
    Atom prop = XInternAtom(d, "_XROOTPMAP_ID", False);
    Atom prop2 = XInternAtom(d, "ESETROOT_PMAP_ID", False);
    XChangeProperty(d, racine, prop, XA_PIXMAP, 32, PropModeReplace, (unsigned char *)&image, 1);
    XChangeProperty(d, racine, prop2, XA_PIXMAP, 32, PropModeReplace, (unsigned char *)&image, 1);
    XSetCloseDownMode(d, RetainPermanent);
    XCloseDisplay(d);
    return 0;
}
