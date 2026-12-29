/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - la capture d'ecran, des deux cotes (lexos-capture) :
 *   - Impr. ecran (ou Ctrl+Alt+P) : tout l'ecran ; avec Alt (ou Maj, pour Ctrl+Alt+P) : la
 *     fenetre qui a le clavier ;
 *   - la photo arrive en PNG, la ou on la cherche de ce cote-la : sur le bureau du cote Wine
 *     (/home/wine/Bureau), dans Images du cote Linux (/root/Images) ; lexos-message le dit.
 * Le fichier est ecrit sous un nom cache, puis renomme : on ne voit jamais une moitie de photo.
 * Usage : lexos-capture [-une]     (-une : une photo tout de suite, puis s'arrete)
 * LEXOS_BUREAU et LEXOS_IMAGES changent les dossiers (pour les essais). */
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "commun.h"
#include "sur.h"
#include "dessin.h"
#include "png.h"

static Display *d;
static Window racine;
static int largeur, hauteur;
static Atom a_cote;
static KeyCode t_impr, t_p;
static const char *d_wine = "/home/wine/Bureau", *d_linux = "/root/Images";

static int erreur(Display *dd, XErrorEvent *e) { (void)dd; (void)e; return 0; }

/* Du cote Linux, le message se montre tout de suite (-ici), avec le dessin au trait. */
static void annoncer(int wine, const char *titre, const char *texte) {
    char commande[512];                 /* nos propres textes : aucune apostrophe droite dedans */
    if (access("/usr/bin/lexos-message", X_OK) != 0) return;
    snprintf(commande, sizeof commande, "exec /usr/bin/lexos-message %s '%s' '%s'", wine ? "image" : "-ici l-photo", titre, texte);
    lancer(commande);
}

/* La fenetre qui a le clavier, avec son cadre ; tout l'ecran s'il n'y en a pas. */
static void zone_fenetre(int *x, int *y, int *l, int *h) {
    Window w = (Window)lire_nombre(d, racine, XInternAtom(d, "_NET_ACTIVE_WINDOW", False), XA_WINDOW, None), r, parent, *enfants;
    unsigned n;
    XWindowAttributes at;
    while (w != None && XQueryTree(d, w, &r, &parent, &enfants, &n)) {
        if (enfants) XFree(enfants);
        if (parent == racine || parent == None) break;
        w = parent;
    }
    if (w == None || !XGetWindowAttributes(d, w, &at) || at.map_state != IsViewable) return;
    int x1 = at.x + at.width, y1 = at.y + at.height;
    *x = at.x < 0 ? 0 : at.x;
    *y = at.y < 0 ? 0 : at.y;
    *l = (x1 > largeur ? largeur : x1) - *x;
    *h = (y1 > hauteur ? hauteur : y1) - *y;
}

static int photographier(int fenetre) {
    char nom[64], cache[600], chemin[600];
    int x = 0, y = 0, l = largeur, h = hauteur, ok = 0;
    struct stat s, deja;
    struct tm t;
    time_t maintenant = time(NULL);
    int wine = lire_nombre(d, racine, a_cote, XA_CARDINAL, COTE_LINUX) == COTE_WINE;
    const char *dossier = wine ? d_wine : d_linux;
    if (fenetre) zone_fenetre(&x, &y, &l, &h);
    if (l < 1 || h < 1) return 0;
    struct toile im = { l, h, malloc((size_t)l * (size_t)h * 3) };
    Pixmap copie = XCreatePixmap(d, racine, (unsigned)l, (unsigned)h, (unsigned)DefaultDepth(d, DefaultScreen(d)));
    XGCValues v = { 0 };
    v.subwindow_mode = IncludeInferiors;                /* l'ecran tel qu'on le voit, fenetres comprises */
    GC gc = XCreateGC(d, racine, GCSubwindowMode, &v);
    XCopyArea(d, racine, copie, gc, x, y, (unsigned)l, (unsigned)h, 0, 0);
    localtime_r(&maintenant, &t);
    strftime(nom, sizeof nom, "Capture %Y-%m-%d %Hh%Mm%S", &t);
    snprintf(chemin, sizeof chemin, "%s/%s.png", dossier, nom);
    for (int i = 2; i < 100 && stat(chemin, &deja) == 0; i++) snprintf(chemin, sizeof chemin, "%s/%s (%d).png", dossier, nom, i);
    snprintf(cache, sizeof cache, "%s/.capture-%ld.png", dossier, (long)getpid());
    FILE *f = im.rvb && recevoir_toile(d, &im, copie, 0, 0) ? ouvrir_neuf(cache) : NULL;
    if (f) {
        ok = ecrire_png(f, im.rvb, l, h);
        if (stat(dossier, &s) == 0 && fchown(fileno(f), s.st_uid, s.st_gid) != 0) perror("lexos-capture : proprietaire");
        if (fclose(f) != 0) ok = 0;
        if (ok && rename(cache, chemin) != 0) ok = 0;
        if (!ok) unlink(cache);
    }
    if (!ok) perror("lexos-capture");
    XFreeGC(d, gc);
    XFreePixmap(d, copie);
    free(im.rvb);
    if (ok) annoncer(wine, "Capture d’écran prise", wine ? "Elle est sur ton bureau." : "Elle est dans Images.");
    else annoncer(wine, "La capture n’a pas marché", wine ? "Le dossier Bureau manque, ou le disque est plein." : "Le dossier Images manque, ou le disque est plein.");
    return ok;
}

/* Les touches sont a nous, des deux cotes. Leur numero peut changer : le serveur X ne donne le vrai
 * plan du clavier qu'a la premiere touche (MappingNotify). Avant, Impr. ecran y porte le numero que
 * la fleche du haut aura ensuite : on lache donc tout, et on reprend avec les bons numeros. */
static void prendre_touches(int oui) {
    static const unsigned verrous[] = { 0, LockMask, Mod2Mask, LockMask | Mod2Mask };
    for (int i = 0; i < 4; i++) {
        const struct { KeyCode t; unsigned m; } k[] = { { t_impr, 0 }, { t_impr, Mod1Mask }, { t_p, ControlMask | Mod1Mask }, { t_p, ControlMask | Mod1Mask | ShiftMask } };
        for (int j = 0; j < 4; j++) {
            if (!k[j].t) continue;
            if (oui) XGrabKey(d, k[j].t, k[j].m | verrous[i], racine, False, GrabModeAsync, GrabModeAsync);
            else XUngrabKey(d, k[j].t, k[j].m | verrous[i], racine);
        }
    }
}

int main(int nb, char **mots) {
    if (getenv("LEXOS_BUREAU")) d_wine = getenv("LEXOS_BUREAU");
    if (getenv("LEXOS_IMAGES")) d_linux = getenv("LEXOS_IMAGES");
    d = XOpenDisplay(NULL);
    if (!d) { fprintf(stderr, "lexos-capture : pas de serveur X (DISPLAY ?)\n"); return 1; }
    XSetErrorHandler(erreur);
    racine = DefaultRootWindow(d);
    largeur = DisplayWidth(d, DefaultScreen(d));
    hauteur = DisplayHeight(d, DefaultScreen(d));
    a_cote = XInternAtom(d, "_NET_CURRENT_DESKTOP", False);
    if (nb > 1 && !strcmp(mots[1], "-une")) return !photographier(0);
    t_impr = XKeysymToKeycode(d, XK_Print);
    t_p = XKeysymToKeycode(d, XK_p);
    prendre_touches(1);
    for (;;) {
        XEvent e;
        do {
            XNextEvent(d, &e);
            if (e.type != MappingNotify) continue;
            XRefreshKeyboardMapping(&e.xmapping);
            prendre_touches(0);
            t_impr = XKeysymToKeycode(d, XK_Print);
            t_p = XKeysymToKeycode(d, XK_p);
            prendre_touches(1);
        } while (e.type != KeyPress);
        photographier(e.xkey.keycode == t_impr ? !!(e.xkey.state & Mod1Mask) : !!(e.xkey.state & ShiftMask));
        while (XCheckTypedEvent(d, KeyPress, &e)) { }   /* une touche tenue ne remplit pas le disque */
    }
}
