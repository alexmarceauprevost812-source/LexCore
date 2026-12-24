/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - ce que le gestionnaire de fenetres et la barre des taches ont en commun */
#ifndef LEXOS_COMMUN_H
#define LEXOS_COMMUN_H
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define H_BARRE 40      /* la hauteur de la barre des taches */

/* Les deux cotes de LexOS (deux bureaux, au sens d'EWMH) : les programmes Linux, et les
 * programmes Windows que Wine fait rouler. Ctrl+Alt+L passe de l'un a l'autre. */
#define COTE_LINUX 0
#define COTE_WINE  1
#define FOND_LINUX "_XROOTPMAP_ID"       /* le fond de chaque cote : une image, posee par lexos-fond */
#define FOND_WINE  "_LEXOS_FOND_WINE"

/* Les panneaux de lexos-menu (cote Wine) : ce que la barre et les favoris lui demandent d'ouvrir */
enum { MENU = 1, OUTILS, HEURE, ETATS, FAVORIS };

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

/* La place que w garde au bord de l'ecran (EWMH) : tant de points a droite, tant en bas. */
static inline void reserver(Display *d, Window w, long droite, long bas) {
    long bords[4] = { 0, droite, 0, bas };              /* gauche, droite, haut, bas */
    XChangeProperty(d, w, XInternAtom(d, "_NET_WM_STRUT", False), XA_CARDINAL, 32, PropModeReplace, (unsigned char *)bords, 4);
}

/* Demande a lexos-menu d'ouvrir un panneau ; 0 s'il ne tourne pas. */
static inline int demander_menu(Display *d, int panneau, Time quand) {
    Window racine = DefaultRootWindow(d);
    Atom a = XInternAtom(d, "_LEXOS_MENU", False);
    Window w = (Window)lire_nombre(d, racine, a, XA_WINDOW, None);
    XWindowAttributes at;
    XEvent e = { 0 };
    if (w == None || !XGetWindowAttributes(d, w, &at)) return 0;     /* il s'est arrete */
    XUngrabPointer(d, quand);           /* le bouton est encore enfonce : X nous garde la souris, le menu en a besoin */
    e.xclient.type = ClientMessage;
    e.xclient.window = w;
    e.xclient.message_type = a;
    e.xclient.format = 32;
    e.xclient.data.l[0] = panneau;
    e.xclient.data.l[1] = (long)quand;
    XSendEvent(d, w, False, NoEventMask, &e);
    return 1;
}

/* Lance une commande du shell. Deux fork : l'application devient la fille d'init, on n'a pas a l'attendre. */
static inline void lancer(const char *commande) {
    pid_t p = fork();
    if (p < 0) { perror("lexos : fork"); return; }
    if (p == 0) {
        if (fork() != 0) _exit(0);
        setsid();
        int nul = open("/dev/null", O_RDWR);
        if (nul >= 0) { dup2(nul, 0); dup2(nul, 1); dup2(nul, 2); if (nul > 2) close(nul); }
        execl("/bin/sh", "sh", "-c", commande, (char *)NULL);
        _exit(127);
    }
    while (waitpid(p, NULL, 0) < 0 && errno == EINTR) { }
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
