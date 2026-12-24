/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - le passage (lexos-passage) : quand on change de monde (Linux ou Wine), une petite
 * fenetre dit ou l'on va, avec une barre qui se remplit, puis s'en va toute seule.
 * Elle ne fait que montrer : lexos-fenetres a deja change de cote quand elle arrive, elle ne
 * prend ni le clavier ni la souris (les clics la traversent), et elle suit l'horloge, pas le
 * nombre d'images. Meme lente ou arretee, elle n'empeche donc jamais de passer, ni de revenir.
 * Usage : lexos-passage [duree en ms] (700 sinon ; ou la variable LEXOS_PASSAGE) */
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/extensions/shape.h>
#include <X11/Xft/Xft.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "commun.h"
#include "dessin.h"

#define L 380
#define H 104
#define T_ICONE 40
#define BARRE_X 24
#define BARRE_Y 76
#define BARRE_L (L - 2 * BARRE_X)
#define PAS_MS 30

static long maintenant(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000L + t.tv_nsec / 1000000L;
}

static int erreur(Display *d, XErrorEvent *e) { (void)d; (void)e; return 0; }

int main(int argc, char **argv) {
    const char *reglage = argc > 1 ? argv[1] : getenv("LEXOS_PASSAGE");
    long duree = reglage ? strtol(reglage, NULL, 10) : 700, debut = 0;
    if (duree < 100 || duree > 10000) duree = 700;
    Display *d = XOpenDisplay(NULL);
    if (!d) { fprintf(stderr, "lexos-passage : pas de serveur X (DISPLAY ?)\n"); return 1; }
    XSetErrorHandler(erreur);
    int ecran = DefaultScreen(d), forme, rien, ouverte = 0;
    Window racine = RootWindow(d, ecran);
    Atom a_cote = XInternAtom(d, "_NET_CURRENT_DESKTOP", False);
    unsigned long c_fond = couleur(d, "#0c0d0f"), c_vide = couleur(d, "#26282d"), c_orange = couleur(d, "#ff6a00");
    XSetWindowAttributes sa = { 0 };
    sa.override_redirect = True;
    sa.background_pixel = c_fond;
    sa.border_pixel = c_orange;
    sa.event_mask = ExposureMask;
    Window w = XCreateWindow(d, racine, (DisplayWidth(d, ecran) - L) / 2, (DisplayHeight(d, ecran) - H) / 2, L, H, 1,
                             CopyFromParent, InputOutput, CopyFromParent, CWOverrideRedirect | CWBackPixel | CWBorderPixel | CWEventMask, &sa);
    XStoreName(d, w, "lexos-passage");
    if (XShapeQueryExtension(d, &forme, &rien)) XShapeCombineRectangles(d, w, ShapeInput, 0, 0, NULL, 0, ShapeSet, Unsorted);

    XftFont *police = XftFontOpenName(d, ecran, "DejaVu Sans:bold:pixelsize=16");
    XftDraw *dessin = XftDrawCreate(d, w, DefaultVisual(d, ecran), DefaultColormap(d, ecran));
    XftColor blanc;
    XftColorAllocName(d, DefaultVisual(d, ecran), DefaultColormap(d, ecran), "#ffffff", &blanc);
    Pixmap logo = XCreatePixmap(d, w, T_ICONE, T_ICONE, (unsigned)DefaultDepth(d, ecran));
    static unsigned char points[T_ICONE * T_ICONE * 3];
    struct toile t = { T_ICONE, T_ICONE, points };
    for (int k = 0; k < T_ICONE * T_ICONE; k++) { points[k * 3] = 0x0c; points[k * 3 + 1] = 0x0d; points[k * 3 + 2] = 0x0f; }
    struct icone ic = lire_icone(ICONES "lexos.pam", T_ICONE);
    poser_icone(&t, &ic, 0, 0, 0, T_ICONE, 255);
    free(ic.rvba);
    GC gc = DefaultGC(d, ecran);
    envoyer_toile(d, &t, logo, gc);

    XSelectInput(d, racine, PropertyChangeMask);
    unsigned long cote = lire_nombre(d, racine, a_cote, XA_CARDINAL, COTE_LINUX);
    for (;;) {
        int tout = 0;
        while (XPending(d)) {
            XEvent e;
            XNextEvent(d, &e);
            if (e.type == Expose) tout = 1;
            if (e.type != PropertyNotify || e.xproperty.atom != a_cote) continue;
            unsigned long c = lire_nombre(d, racine, a_cote, XA_CARDINAL, COTE_LINUX);
            if (c == cote) continue;
            cote = c;
            debut = maintenant();
            ouverte = tout = 1;
            XMapRaised(d, w);
        }
        long ecoule = maintenant() - debut;
        if (ouverte && ecoule >= duree) { ouverte = 0; XUnmapWindow(d, w); }
        if (ouverte) {
            const char *texte = cote == COTE_WINE ? "Vers le monde Wine…" : "Vers le monde Linux…";
            unsigned plein = (unsigned)(BARRE_L * ecoule / duree);
            if (tout) {
                XClearWindow(d, w);
                XCopyArea(d, logo, w, gc, 0, 0, T_ICONE, T_ICONE, BARRE_X, 20);
                if (police) XftDrawStringUtf8(dessin, &blanc, police, BARRE_X + T_ICONE + 18, 46, (const FcChar8 *)texte, (int)strlen(texte));
                XSetForeground(d, gc, c_vide);
                XFillRectangle(d, w, gc, BARRE_X, BARRE_Y, BARRE_L, 6);
            }
            XSetForeground(d, gc, c_orange);
            if (plein) XFillRectangle(d, w, gc, BARRE_X, BARRE_Y, plein, 6);
        }
        XFlush(d);
        if (XEventsQueued(d, QueuedAlready)) continue;
        struct pollfd p = { ConnectionNumber(d), POLLIN, 0 };
        if (poll(&p, 1, ouverte ? PAS_MS : -1) > 0 && (p.revents & (POLLHUP | POLLERR))) return 0;
    }
}
