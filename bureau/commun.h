/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - ce que le gestionnaire de fenetres et la barre des taches ont en commun */
#ifndef LEXOS_COMMUN_H
#define LEXOS_COMMUN_H
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <stdio.h>
#include <string.h>

/* Les deux cotes de LexOS (deux bureaux, au sens d'EWMH) : les programmes Linux, et les
 * programmes Windows que Wine fait rouler. Ctrl+Alt+L passe de l'un a l'autre. */
#define COTE_LINUX 0
#define COTE_WINE  1
#define FOND_LINUX "_XROOTPMAP_ID"       /* le fond de chaque cote : une image, posee par lexos-fond */
#define FOND_WINE  "_LEXOS_FOND_WINE"

/* Un nombre (ou une image, une fenetre) range dans une propriete de w ; `absent` sans elle. */
static inline unsigned long lire_nombre(Display *d, Window w, Atom prop, Atom genre, unsigned long absent) {
    Atom type; int format; unsigned long n, reste, r = absent; unsigned char *v = NULL;
    if (XGetWindowProperty(d, w, prop, 0, 1, False, genre, &type, &format, &n, &reste, &v) == Success
        && v && type == genre && format == 32 && n == 1)
        r = ((unsigned long *)v)[0];
    if (v) XFree(v);
    return r;
}

static inline unsigned long couleur(Display *d, const char *nom) {
    XColor c, exacte;
    int ecran = DefaultScreen(d);
    if (!XAllocNamedColor(d, DefaultColormap(d, ecran), nom, &c, &exacte)) return BlackPixel(d, ecran);
    return c.pixel;
}

/* Le titre d'une fenetre, en UTF-8 : _NET_WM_NAME, sinon WM_NAME. */
static inline void lire_titre(Display *d, Window w, char *titre, size_t place) {
    Atom type; int format; unsigned long n, reste; unsigned char *v = NULL;
    Atom utf8 = XInternAtom(d, "UTF8_STRING", False);
    titre[0] = 0;
    if (XGetWindowProperty(d, w, XInternAtom(d, "_NET_WM_NAME", False), 0, 64, False, utf8,
                           &type, &format, &n, &reste, &v) == Success && v && n) {
        snprintf(titre, place, "%s", (char *)v);
    } else {
        XTextProperty tp;
        if (XGetWMName(d, w, &tp) && tp.value) {
            char **liste = NULL; int nb = 0;
            if (Xutf8TextPropertyToTextList(d, &tp, &liste, &nb) >= Success && nb > 0 && liste)
                snprintf(titre, place, "%s", liste[0]);
            else
                snprintf(titre, place, "%s", (char *)tp.value);
            if (liste) XFreeStringList(liste);
            XFree(tp.value);
        }
    }
    if (v) XFree(v);
}

/* Vrai si la propriete `prop` de w (une liste d'atomes) contient `cherche`. */
static inline int atome_present(Display *d, Window w, Atom prop, Atom cherche) {
    Atom type; int format, trouve = 0; unsigned long n, reste; unsigned char *v = NULL;
    if (XGetWindowProperty(d, w, prop, 0, 32, False, XA_ATOM, &type, &format, &n, &reste, &v) == Success
        && v && type == XA_ATOM && format == 32)
        for (unsigned long i = 0; i < n; i++)
            if (((Atom *)v)[i] == cherche) trouve = 1;
    if (v) XFree(v);
    return trouve;
}
#endif
