/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - une fenetre d'application du cote Wine, noire et orange, de taille fixe : l'ouvrir,
 * y peindre des formes, y ecrire. Pour lexos-parametres, lexos-corbeille et lexos-atelier. */
#ifndef LEXOS_FENETRE_H
#define LEXOS_FENETRE_H
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xft/Xft.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "commun.h"
#include "dessin.h"

static Display *d;
static int ecran;
static Window racine, fen;
static Pixmap image;
static XftDraw *dessin;
static XftFont *police, *grasse, *titre;
static XftColor blanc, pale, gris, orange, noir;
static Atom a_fermer;
static struct toile toile;

static int erreur(Display *dd, XErrorEvent *e) { (void)dd; (void)e; return 0; }

/* Le serveur, les polices, les couleurs et la toile. Rend 0 si c'est impossible. */
static inline int preparer_dessin(const char *qui, int l, int h) {
    d = XOpenDisplay(NULL);
    if (!d) { fprintf(stderr, "%s : pas de serveur X (DISPLAY ?)\n", qui); return 0; }
    XSetErrorHandler(erreur);
    ecran = DefaultScreen(d);
    racine = RootWindow(d, ecran);
    Visual *v = DefaultVisual(d, ecran);
    Colormap c = DefaultColormap(d, ecran);
    police = XftFontOpenName(d, ecran, "DejaVu Sans:pixelsize=13");
    grasse = XftFontOpenName(d, ecran, "DejaVu Sans:bold:pixelsize=13");
    titre = XftFontOpenName(d, ecran, "DejaVu Sans:bold:pixelsize=22");
    toile = (struct toile){ l, h, malloc((size_t)l * (size_t)h * 3) };
    if (!police || !grasse || !titre || !toile.rvb) { fprintf(stderr, "%s : police DejaVu ou memoire manquante\n", qui); return 0; }
    XftColorAllocName(d, v, c, "#ffffff", &blanc);
    XftColorAllocName(d, v, c, "#b4b8c0", &pale);
    XftColorAllocName(d, v, c, "#8a8f99", &gris);
    XftColorAllocName(d, v, c, "#ff6a00", &orange);
    XftColorAllocName(d, v, c, "#000000", &noir);
    a_fermer = XInternAtom(d, "WM_DELETE_WINDOW", False);
    image = XCreatePixmap(d, racine, (unsigned)l, (unsigned)h, (unsigned)DefaultDepth(d, ecran));
    dessin = XftDrawCreate(d, image, v, c);
    return 1;
}

/* Rend 0 si c'est impossible. `classe` finit en .exe : lexos-fenetres la range du cote Wine. */
static inline int ouvrir_fenetre(const char *qui, char *classe, const char *nom, int l, int h) {
    if (!preparer_dessin(qui, l, h)) return 0;
    XSetWindowAttributes sa = { 0 };
    sa.background_pixmap = None;
    sa.event_mask = ExposureMask | KeyPressMask | ButtonPressMask | PointerMotionMask | LeaveWindowMask | FocusChangeMask;
    int x = 0, y = 0, grande = h > 520;                 /* une grande se place au milieu ; les autres, en cascade */
    if (grande) { x = (DisplayWidth(d, ecran) - l) / 2; y = (DisplayHeight(d, ecran) - H_BARRE - h) / 2; }
    fen = XCreateWindow(d, racine, x, y, (unsigned)l, (unsigned)h, 0, CopyFromParent, InputOutput, CopyFromParent, CWBackPixmap | CWEventMask, &sa);
    XSizeHints t = { 0 };
    t.flags = PMinSize | PMaxSize | (grande ? PPosition : 0);
    t.x = x;
    t.y = y;
    t.min_width = t.max_width = l;
    t.min_height = t.max_height = h;
    char lexos[] = "LexOS";
    XClassHint ch = { classe, lexos };
    XWMHints wm = { 0 };
    wm.flags = InputHint;
    wm.input = True;
    Xutf8SetWMProperties(d, fen, nom, nom, NULL, 0, &t, &wm, &ch);
    XChangeProperty(d, fen, XInternAtom(d, "_NET_WM_NAME", False), XInternAtom(d, "UTF8_STRING", False), 8, PropModeReplace,
                    (const unsigned char *)nom, (int)strlen(nom));
    XSetWMProtocols(d, fen, &a_fermer, 1);
    XMapWindow(d, fen);
    return 1;
}

static inline void remplir(int x0, int y0, int l, int h, unsigned c) {
    for (int y = y0; y < y0 + h; y++)
        for (int x = x0; x < x0 + l; x++) {
            unsigned char *p = toile.rvb + (y * toile.l + x) * 3;
            p[0] = (unsigned char)(c >> 16); p[1] = (unsigned char)(c >> 8); p[2] = (unsigned char)c;
        }
}

/* rect_rond, mais coupe entre les lignes haut_vue et bas_vue ; force : 0 a 256, pour ce qui arrive. */
static int haut_vue, bas_vue, force = 256;
static inline void boite(int x0, int y0, int l, int h, int r, unsigned bord, unsigned dedans) {
    for (int y = y0 < haut_vue ? haut_vue - y0 : 0; y < h && y0 + y < bas_vue; y++)
        for (int x = 0; x < l; x++) {
            unsigned char *p = toile.rvb + ((y0 + y) * toile.l + x0 + x) * 3;
            int plein = dans_arrondi(x - 1, y - 1, l - 2, h - 2, r - 1);
            if (plein < 255) melanger(p, (int)(bord >> 16 & 255), (int)(bord >> 8 & 255), (int)(bord & 255), dans_arrondi(x, y, l, h, r) * force / 256);
            if (plein) melanger(p, (int)(dedans >> 16 & 255), (int)(dedans >> 8 & 255), (int)(dedans & 255), plein * force / 256);
        }
}

static inline int largeur_texte(XftFont *f, const char *t, int n) {
    XGlyphInfo g;
    XftTextExtentsUtf8(d, f, (const FcChar8 *)t, n, &g);
    return g.xOff;
}

/* Sur au plus l points ; trop long, il finit par des points de suspension. */
static inline void ecrire(XftFont *f, const XftColor *c, int x, int y, int l, const char *t) {
    char court[300];
    int n = (int)strlen(t);
    if (largeur_texte(f, t, n) > l) {
        if (n > 290) n = 290;
        do {
            while (n > 0 && ((unsigned char)t[n - 1] & 0xC0) == 0x80) n--;
            if (n > 0) n--;
            snprintf(court, sizeof court, "%.*s…", n, t);
        } while (n > 0 && largeur_texte(f, court, (int)strlen(court)) > l);
        t = court;
        n = (int)strlen(court);
    }
    XftDrawStringUtf8(dessin, c, f, x, y, (const FcChar8 *)t, n);
}

static inline void centrer(XftFont *f, const XftColor *c, int x, int y, int l, const char *t) {
    int n = largeur_texte(f, t, (int)strlen(t));
    ecrire(f, c, x + (l - (n < l ? n : l)) / 2, y, l, t);
}

static inline void montrer(void) { XCopyArea(d, image, fen, DefaultGC(d, ecran), 0, 0, (unsigned)toile.l, (unsigned)toile.h, 0, 0); }
#endif
