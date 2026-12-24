/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - la liste des fenetres ouvertes (lexos-titres), une par ligne :
 *   cote x y largeur hauteur [*] titre
 * (0 : cote Linux, 1 : cote Wine ; la place et la taille du programme, sans son cadre ;
 * une etoile a celle qui a le clavier). Elle lit ce que publie lexos-fenetres.
 * Usage : lexos-titres */
#include "commun.h"

static int erreur(Display *d, XErrorEvent *e) { (void)d; (void)e; return 0; }

int main(void) {
    Display *d = XOpenDisplay(NULL);
    if (!d) { fprintf(stderr, "lexos-titres : pas de serveur X (DISPLAY ?)\n"); return 1; }
    XSetErrorHandler(erreur);
    Window racine = DefaultRootWindow(d), rien;
    Atom type; int format; unsigned long n = 0, reste; unsigned char *v = NULL;
    Window active = (Window)lire_nombre(d, racine, XInternAtom(d, "_NET_ACTIVE_WINDOW", False), XA_WINDOW, None);
    if (XGetWindowProperty(d, racine, XInternAtom(d, "_NET_CLIENT_LIST", False), 0, 1024, False, XA_WINDOW,
                           &type, &format, &n, &reste, &v) != Success || !v || format != 32) n = 0;
    for (unsigned long i = 0; i < n; i++) {
        Window w = ((Window *)v)[i];
        char titre[256];
        int x = 0, y = 0;
        XWindowAttributes a;
        if (!XGetWindowAttributes(d, w, &a)) continue;          /* partie entre-temps */
        XTranslateCoordinates(d, w, racine, 0, 0, &x, &y, &rien);
        lire_titre(d, w, titre, sizeof titre);
        printf("%lu %d %d %d %d %s%s\n", lire_nombre(d, w, XInternAtom(d, "_NET_WM_DESKTOP", False), XA_CARDINAL, 0),
               x, y, a.width, a.height, w == active ? "* " : "", titre);
    }
    if (v) XFree(v);
    XCloseDisplay(d);
    return 0;
}
