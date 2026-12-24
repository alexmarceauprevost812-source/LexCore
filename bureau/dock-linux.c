/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - le dock du cote Linux (lexos-dock-linux) : une colonne de tuiles au bord droit, au look Professionnel.
 *   - une ligne de /etc/lexos/dock-linux.conf par application (nom | icone | commande), autant
 *     qu'on veut ; le dock se refait tout seul quand le fichier change ; un clic la lance ;
 * Il n'est que du cote Linux : le cote Wine a le sien (lexos-dock), et sa barre.
 *   - sous un trait, une tuile par fenetre ouverte : contour orange pour celle qui a le clavier, pale quand elle est
 *     reduite. Un clic l'amene devant ; sur celle qui a le clavier, il la reduit ;
 *   - la tuile sous la souris s'eclaire, et son nom s'ecrit a cote ;
 *   - quand elles n'entrent pas toutes, la roulette les fait defiler, une par cran, sans
 *     faire le tour ; une fleche orange dit de quel cote il en reste.
 * Sa place est reservee par _NET_WM_STRUT : une fenetre agrandie s'arrete avant.
 * Usage : lexos-dock-linux [dock-linux.conf] */
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/cursorfont.h>
#include <X11/Xft/Xft.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "commun.h"
#include "dessin.h"
#include "applis.h"
#include "taches.h"

#define LARGEUR  72      /* la colonne */
#define MARGE    4       /* entre elle et le bord de l'ecran */
#define RESERVE  80      /* la bande que les fenetres agrandies ne prennent pas */
#define ENTREE   60      /* une tuile et l'espace qui la suit */
#define TUILE    50
#define ICONE    24
#define BOUT     16      /* en haut et en bas : la place des fleches */
#define ECART    8       /* au moins, au-dessus et au-dessous du dock */
#define RAYON    28
#define PAS      15      /* le defilement : ENTREE en 4 images */
#define PAS_MS   25
#define RELIRE_MS 2000   /* dock-linux.conf a-t-il change ? */

static Display *d;
static int ecran, largeur, hauteur;
static Window racine, dock;
static Pixmap image;
static XftDraw *dessin, *dessin_nom;
static Window bulle;                    /* le nom de la tuile sous la souris */
static XftFont *police, *grande;
static XftColor blanc, pale;
static const char *fichier = "/etc/lexos/dock-linux.conf";
static char *contenu;                   /* dock-linux.conf, tel que lu la derniere fois */
static struct entrees liste, bureau;    /* le dock ; et bureau.conf, pour l'icone des fenetres */
static struct taches fens;              /* cote Linux seulement */
static int cote = -1;                        /* celui ou l'on est : du cote Wine, ce dock est cache */
static int haut_dock;                   /* sa hauteur ; 0 : cache */
static int pos, vise;                   /* le defilement, en points : ou il est, ou il va */
static int survol = -1, souris_y = -1;
static struct toile dessous, toile;     /* le fond du dock (deja sombre), et ce qu'on dessine */

static int erreur(Display *dd, XErrorEvent *e) { (void)dd; (void)e; return 0; }

static int nombre(void) { return liste.nb + fens.nb; }
static int visible(void) { return haut_dock - 2 * BOUT; }
static int fin(void) { int f = nombre() * ENTREE - visible(); return f > 0 ? f : 0; }

/* Le fond du dock : le fond d'ecran, et par-dessus un rectangle aux bouts ronds. */
static void preparer_fond(void) {
    if (!haut_dock) return;
    size_t n = (size_t)LARGEUR * (size_t)haut_dock * 3;
    free(dessous.rvb); free(toile.rvb);
    dessous = (struct toile){ LARGEUR, haut_dock, calloc(1, n) };
    toile = (struct toile){ LARGEUR, haut_dock, calloc(1, n) };
    if (!dessous.rvb || !toile.rvb) { fprintf(stderr, "lexos-dock-linux : plus de memoire\n"); exit(1); }
    Pixmap fond = (Pixmap)lire_nombre(d, racine, XInternAtom(d, FOND_LINUX, False), XA_PIXMAP, None);
    if (fond) recevoir_toile(d, &dessous, fond, largeur - MARGE - LARGEUR, (hauteur - haut_dock) / 2);
    rect_rond(&dessous, 0, 0, LARGEUR, haut_dock, RAYON, 0x2c2c2c, 0x0e0e0e, 240);
}

static void fleche(int haut) {          /* un triangle orange, et sa lueur, au bout ou il en reste */
    for (int k = 0; k < BOUT + 14; k++) {
        int y = haut ? k : haut_dock - 1 - k, force = 90 - k * 3;
        for (int x = 3; x < LARGEUR - 3; x++) if (force > 0 && dans_arrondi(x, y, LARGEUR, haut_dock, RAYON) == 255) melanger(toile.rvb + (y * LARGEUR + x) * 3, 0xff, 0x6a, 0x1a, force);
    }
    for (int k = 0; k < 6; k++) {
        int y = haut ? 5 + k : haut_dock - 6 - k;
        for (int x = LARGEUR / 2 - 1 - k; x <= LARGEUR / 2 + k; x++) melanger(toile.rvb + (y * LARGEUR + x) * 3, 0xff, 0xb0, 0x60, 255);
    }
}

static int largeur_texte(XftFont *f, const char *t, int n) {
    XGlyphInfo m;
    XftTextExtentsUtf8(d, f, (const FcChar8 *)t, n, &m);
    return m.xOff;
}

/* L'icone d'une fenetre : celle de l'application du meme programme (xterm, notepad.exe...). */
static const struct icone *icone_de(const struct fenetre *f) {
    const struct entrees *ou[] = { &liste, &bureau };
    for (int k = 0; k < 2; k++)
        for (int i = 0; i < ou[k]->nb; i++) {
            char mot[256];
            if (sscanf(ou[k]->t[i].commande, "%255s", mot) != 1) continue;
            char *nom = strrchr(mot, '/');
            if (!strcmp(nom ? nom + 1 : mot, f->classe) && ou[k]->t[i].icone.rvba) return &ou[k]->t[i].icone;
        }
    return NULL;
}

static const char *nom_de(int i) { return i < liste.nb ? liste.t[i].nom : fens.t[i - liste.nb].titre; }

static void dessiner(void) {
    if (!haut_dock) return;
    int bas = haut_dock - BOUT, premiere = pos / ENTREE, x = (LARGEUR - TUILE) / 2;
    memcpy(toile.rvb, dessous.rvb, (size_t)LARGEUR * (size_t)haut_dock * 3);
    for (int i = premiere; i < nombre() && BOUT + i * ENTREE - pos < bas; i++) {
        struct entree *e = i < liste.nb ? &liste.t[i] : NULL;
        struct fenetre *f = e ? NULL : &fens.t[i - liste.nb];
        const struct icone *ic = e ? &e->icone : icone_de(f);
        int y = BOUT + i * ENTREE - pos + (ENTREE - TUILE) / 2, force = (e ? e->absente : f->reduite) ? 90 : 255;
        unsigned contour = f && f->w == fens.active ? 0xff6a1a : i == survol ? 0x9a4a1e : 0x262626;
        /* a part, puis seulement les lignes entre les deux bouts */
        static unsigned char points[TUILE * TUILE * 3];
        struct toile t = { TUILE, TUILE, points };
        for (int j = 0; j < TUILE; j++)
            for (int k = 0; k < TUILE; k++) memcpy(points + (j * TUILE + k) * 3, dessous.rvb + (haut_dock / 2 * LARGEUR + LARGEUR / 2) * 3, 3);
        rect_rond(&t, 0, 0, TUILE, TUILE, 13, contour, i == survol ? 0x241a14 : 0x141414, 255);
        if (ic && ic->rvba) poser_icone(&t, ic, (TUILE - ICONE) / 2, (TUILE - ICONE) / 2, 0, TUILE, force);
        else if (e) rect_rond(&t, (TUILE - ICONE) / 2, (TUILE - ICONE) / 2, ICONE, ICONE, 6, (unsigned)(e->r << 16 | e->v << 8 | e->b),
                              (unsigned)(e->r << 16 | e->v << 8 | e->b), 255);
        for (int j = 0; j < TUILE; j++)
            if (y + j >= BOUT && y + j < bas) memcpy(toile.rvb + ((y + j) * LARGEUR + x) * 3, points + j * TUILE * 3, TUILE * 3);
        if (i == liste.nb && i > 0 && y - 5 >= BOUT)            /* le trait, au-dessus de la premiere fenetre */
            for (int k = 18; k < LARGEUR - 18; k++) melanger(toile.rvb + ((y - 5) * LARGEUR + k) * 3, 0xff, 0x6a, 0x1a, 150);
    }
    if (pos > 0) fleche(1);
    if (pos < fin()) fleche(0);
    GC gc = DefaultGC(d, ecran);
    envoyer_toile(d, &toile, image, gc);

    XRectangle zone = { 2, BOUT, LARGEUR - 4, (unsigned short)(bas - BOUT) };
    XftDrawSetClipRectangles(dessin, 0, 0, &zone, 1);
    for (int i = premiere; grande && i < nombre() && BOUT + i * ENTREE - pos < bas; i++) {      /* sans image : la premiere lettre */
        const struct icone *ic = i < liste.nb ? &liste.t[i].icone : icone_de(&fens.t[i - liste.nb]);
        const char *nom = nom_de(i);
        int une = 1, pale_ = i < liste.nb ? liste.t[i].absente : fens.t[i - liste.nb].reduite;
        if ((ic && ic->rvba) || !*nom) continue;
        while (((unsigned char)nom[une] & 0xC0) == 0x80) une++;
        XftDrawStringUtf8(dessin, pale_ ? &pale : &blanc, grande, (LARGEUR - largeur_texte(grande, nom, une)) / 2,
                          BOUT + i * ENTREE - pos + ENTREE / 2 + 6, (const FcChar8 *)nom, une);
    }
    XCopyArea(d, image, dock, gc, 0, 0, LARGEUR, (unsigned)haut_dock, 0, 0);
}

/* Le nom de la tuile sous la souris, a gauche du dock. */
static void dessiner_nom(void) {
    if (survol < 0 || survol >= nombre()) return;
    char nom[256];
    int n = snprintf(nom, sizeof nom, "%.200s", nom_de(survol));
    XClearWindow(d, bulle);
    XftDrawStringUtf8(dessin_nom, &blanc, police, 12, 6 + police->ascent, (const FcChar8 *)nom, n);
}

static void montrer_nom(void) {
    if (!haut_dock || survol < 0 || survol >= nombre()) { XUnmapWindow(d, bulle); return; }
    char nom[256];
    int n = snprintf(nom, sizeof nom, "%.200s", nom_de(survol)), l = largeur_texte(police, nom, n) + 24, h = police->ascent + police->descent + 12;
    if (l > largeur / 2) l = largeur / 2;
    int y = (hauteur - haut_dock) / 2 + BOUT + survol * ENTREE - pos + ENTREE / 2 - h / 2;
    XMoveResizeWindow(d, bulle, largeur - MARGE - LARGEUR - 10 - l, y, (unsigned)l, (unsigned)h);
    XMapRaised(d, bulle);
    dessiner_nom();
}

static int sous(int y) {                /* l'application a la hauteur y, ou -1 */
    if (y < BOUT || y >= haut_dock - BOUT) return -1;
    int i = (y - BOUT + pos) / ENTREE;
    return i < nombre() ? i : -1;
}

/* Autant de place qu'il en faut, au plus celle de l'ecran (des tuiles entieres). */
static void placer(void) {
    int entieres = (hauteur - 2 * ECART - 2 * BOUT) / ENTREE, n = nombre();
    int h = n && cote == COTE_LINUX ? 2 * BOUT + (n < entieres ? n : entieres) * ENTREE : 0, change = h != haut_dock;
    if (h && h != haut_dock) {
        if (dessin) XftDrawDestroy(dessin);
        if (image) XFreePixmap(d, image);
        image = XCreatePixmap(d, racine, LARGEUR, (unsigned)h, (unsigned)DefaultDepth(d, ecran));
        dessin = XftDrawCreate(d, image, DefaultVisual(d, ecran), DefaultColormap(d, ecran));
    }
    if (h && change) XMoveResizeWindow(d, dock, largeur - MARGE - LARGEUR, (hauteur - h) / 2, LARGEUR, (unsigned)h);
    if (h && !haut_dock) XMapWindow(d, dock);
    if (!h && haut_dock) XUnmapWindow(d, dock);
    haut_dock = h;
    if (change) preparer_fond();
    if (vise > fin()) vise = fin();
    if (pos > fin()) pos = fin();
    survol = sous(souris_y);
    dessiner();
    montrer_nom();
}

/* Les fenetres ouvertes, et le cote ou l'on est. */
static void suivre(void) {
    int avant = cote;
    cote = lire_cote_actif(d);
    lire_taches(d, COTE_LINUX, &fens);
    if (cote != avant) souris_y = -1;
    placer();
}

static void relire(void) {
    char *t = lire_fichier(fichier);
    if (!t || (contenu && !strcmp(t, contenu))) { free(t); return; }
    free(contenu);
    contenu = t;
    lire_entrees("lexos-dock-linux", contenu, &liste, ICONE);
    char *b = lire_fichier("/etc/lexos/bureau.conf");
    lire_entrees("lexos-dock-linux", b, &bureau, ICONE);
    free(b);
    placer();
}

int main(int argc, char **argv) {
    if (argc > 1) fichier = argv[1];
    d = XOpenDisplay(NULL);
    if (!d) { fprintf(stderr, "lexos-dock-linux : pas de serveur X (DISPLAY ?)\n"); return 1; }
    XSetErrorHandler(erreur);
    ecran = DefaultScreen(d);
    racine = RootWindow(d, ecran);
    largeur = DisplayWidth(d, ecran);
    hauteur = DisplayHeight(d, ecran);
    police = XftFontOpenName(d, ecran, "JetBrains Mono:pixelsize=13");
    grande = XftFontOpenName(d, ecran, "JetBrains Mono:bold:pixelsize=20");
    if (!police || !grande) { fprintf(stderr, "lexos-dock-linux : aucune police\n"); return 1; }
    XftColorAllocName(d, DefaultVisual(d, ecran), DefaultColormap(d, ecran), "#f4f4f6", &blanc);
    XftColorAllocName(d, DefaultVisual(d, ecran), DefaultColormap(d, ecran), "#7c7f87", &pale);

    dock = XCreateSimpleWindow(d, racine, largeur - MARGE - LARGEUR, 0, LARGEUR, ENTREE, 0, 0, couleur(d, "#0e0e0e"));
    XSetWindowBackgroundPixmap(d, dock, None);          /* pas d'eclair gris quand il change de taille */
    XStoreName(d, dock, "lexos-dock-linux");
    Atom type = XInternAtom(d, "_NET_WM_WINDOW_TYPE_DOCK", False);
    XChangeProperty(d, dock, XInternAtom(d, "_NET_WM_WINDOW_TYPE", False), XA_ATOM, 32, PropModeReplace, (unsigned char *)&type, 1);
    reserver(d, dock, RESERVE, 0);
    XDefineCursor(d, dock, XCreateFontCursor(d, XC_left_ptr));
    XSelectInput(d, dock, ExposureMask | ButtonPressMask | PointerMotionMask | LeaveWindowMask);
    XSetWindowAttributes sa = { 0 };
    sa.override_redirect = True;
    sa.background_pixel = couleur(d, "#141414");
    sa.border_pixel = couleur(d, "#3a3a3a");
    sa.event_mask = ExposureMask;
    bulle = XCreateWindow(d, racine, 0, 0, 10, 10, 1, CopyFromParent, InputOutput, CopyFromParent,
                          CWOverrideRedirect | CWBackPixel | CWBorderPixel | CWEventMask, &sa);
    dessin_nom = XftDrawCreate(d, bulle, DefaultVisual(d, ecran), DefaultColormap(d, ecran));
    XSelectInput(d, racine, PropertyChangeMask);
    relire();
    suivre();
    if (!liste.nb) fprintf(stderr, "lexos-dock-linux : aucune application dans %s\n", fichier);

    for (;;) {
        int redessiner = 0, changees = 0;
        while (XPending(d)) {
            XEvent e;
            XNextEvent(d, &e);
            if (e.type == Expose && e.xexpose.window == bulle) dessiner_nom();
            else if (e.type == Expose) redessiner = 1;
            else if (e.type == PropertyNotify) changees |= change_taches(d, &e.xproperty);
            else if (e.type == MotionNotify) souris_y = e.xmotion.y;
            else if (e.type == LeaveNotify && e.xcrossing.mode == NotifyNormal) souris_y = -1;
            else if (e.type == ButtonPress) {
                souris_y = e.xbutton.y;
                int i = sous(souris_y);
                if (e.xbutton.button == Button1 && i >= liste.nb) clic_tache(d, &fens, i - liste.nb, e.xbutton.time);
                else if (e.xbutton.button == Button1 && i >= 0) lancer(liste.t[i].commande);
                if (e.xbutton.button == Button4) vise -= ENTREE;            /* un cran vers le haut */
                if (e.xbutton.button == Button5) vise += ENTREE;
                if (vise > fin()) vise = fin();
                if (vise < 0) vise = 0;
            }
        }
        if (changees) suivre();
        if (pos != vise) {
            int reste = vise - pos;
            pos += reste > PAS ? PAS : reste < -PAS ? -PAS : reste;
            redessiner = 1;
        }
        int i = sous(souris_y);
        if (i != survol || redessiner) { survol = i; redessiner = 1; montrer_nom(); }     /* il suit aussi le defilement */
        if (redessiner) dessiner();
        XFlush(d);
        if (XEventsQueued(d, QueuedAlready)) continue;
        struct pollfd p = { ConnectionNumber(d), POLLIN, 0 };
        if (poll(&p, 1, pos != vise ? PAS_MS : RELIRE_MS) == 0 && pos == vise) relire();
    }
}
