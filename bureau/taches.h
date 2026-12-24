/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - les fenetres ouvertes, pour la barre (cote Wine) et le dock (cote Linux). Ils ne
 * touchent a aucune fenetre : ils lisent _NET_CLIENT_LIST et _NET_ACTIVE_WINDOW sur la
 * racine, et demandent tout au gestionnaire (norme EWMH). */
#ifndef LEXOS_TACHES_H
#define LEXOS_TACHES_H
#include "commun.h"

#define MAX_FEN  64

struct fenetre { Window w; int reduite; char titre[256], classe[64]; };
struct taches { struct fenetre t[MAX_FEN]; int nb; Window active; };

static inline int est_reduite(Display *d, Window w) {
    Atom type, etat = XInternAtom(d, "WM_STATE", False); int format, r = 0; unsigned long n, reste; unsigned char *v = NULL;
    if (XGetWindowProperty(d, w, etat, 0, 2, False, etat, &type, &format, &n, &reste, &v) == Success && v && format == 32 && n >= 1)
        r = ((long *)v)[0] == IconicState;
    if (v) XFree(v);
    return r;
}

static inline int lire_cote_actif(Display *d) {
    return lire_nombre(d, DefaultRootWindow(d), XInternAtom(d, "_NET_CURRENT_DESKTOP", False), XA_CARDINAL, COTE_LINUX) == COTE_WINE
        ? COTE_WINE : COTE_LINUX;
}

/* Les fenetres du cote `cote`, de la plus ancienne a la plus recente. */
static inline void lire_taches(Display *d, int cote, struct taches *f) {
    Window racine = DefaultRootWindow(d);
    Atom type; int format; unsigned long n, reste; unsigned char *v = NULL;
    f->nb = 0;
    f->active = (Window)lire_nombre(d, racine, XInternAtom(d, "_NET_ACTIVE_WINDOW", False), XA_WINDOW, None);
    if (XGetWindowProperty(d, racine, XInternAtom(d, "_NET_CLIENT_LIST", False), 0, 1024, False, XA_WINDOW, &type, &format, &n, &reste, &v) == Success
        && v && format == 32)
        for (unsigned long i = 0; i < n && f->nb < MAX_FEN; i++) {
            Window w = ((Window *)v)[i];
            struct fenetre *une = &f->t[f->nb];
            XClassHint h = { NULL, NULL };
            /* d'abord s'abonner, ensuite lire : un changement entre les deux n'est pas perdu */
            XSelectInput(d, w, PropertyChangeMask);
            if (atome_present(d, w, XInternAtom(d, "_NET_WM_STATE", False), XInternAtom(d, "_NET_WM_STATE_SKIP_TASKBAR", False))) continue;
            if (lire_nombre(d, w, XInternAtom(d, "_NET_WM_DESKTOP", False), XA_CARDINAL, COTE_LINUX) != (unsigned long)cote) continue;
            une->w = w;
            une->reduite = est_reduite(d, w);
            une->classe[0] = 0;
            lire_titre(d, w, une->titre, sizeof une->titre);
            if (XGetClassHint(d, w, &h)) {
                snprintf(une->classe, sizeof une->classe, "%s", h.res_name ? h.res_name : "");
                if (h.res_name) XFree(h.res_name);
                if (h.res_class) XFree(h.res_class);
            }
            f->nb++;
        }
    if (v) XFree(v);
}

/* Cet evenement change-t-il la liste ? */
static inline int change_taches(Display *d, const XPropertyEvent *e) {
    static const char *const noms[] = { "_NET_CLIENT_LIST", "_NET_ACTIVE_WINDOW", "WM_STATE", "_NET_WM_NAME", "_NET_WM_STATE",
                                        "WM_NAME", "_NET_CURRENT_DESKTOP", "_NET_WM_DESKTOP" };
    for (unsigned i = 0; i < sizeof noms / sizeof *noms; i++) if (e->atom == XInternAtom(d, noms[i], False)) return 1;
    return 0;
}

static inline void demander(Display *d, Window w, const char *quoi, long a, long b) {     /* au gestionnaire de fenetres */
    XEvent e = { 0 };
    e.xclient.type = ClientMessage;
    e.xclient.window = w;
    e.xclient.message_type = XInternAtom(d, quoi, False);
    e.xclient.format = 32;
    e.xclient.data.l[0] = a;
    e.xclient.data.l[1] = b;
    XSendEvent(d, DefaultRootWindow(d), False, SubstructureRedirectMask | SubstructureNotifyMask, &e);
}

/* Un clic sur le bouton d'une fenetre : elle vient devant, avec le clavier ; celle qui l'a deja se reduit. */
static inline void clic_tache(Display *d, const struct taches *f, int i, Time quand) {
    if (f->t[i].w == f->active) XIconifyWindow(d, f->t[i].w, DefaultScreen(d));
    else demander(d, f->t[i].w, "_NET_ACTIVE_WINDOW", 2, (long)quand);       /* 2 : une barre des taches */
}
#endif
