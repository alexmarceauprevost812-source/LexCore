/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - le dock (lexos-dock) : une colonne d'applications, collee au bord droit.
 *   - une ligne de /etc/lexos/dock.conf par application (nom | icone | commande), autant
 *     qu'on veut ; le dock se refait tout seul quand le fichier change ;
 *   - un clic lance la commande ; l'application sous la souris s'eclaire en orange ;
 *   - quand elles n'entrent pas toutes, la roulette les fait defiler, une par cran, sans
 *     faire le tour ; une fleche orange dit de quel cote il en reste.
 * Le fond est sombre et laisse voir un peu le fond d'ecran (que lexos-fond range dans
 * _XROOTPMAP_ID). Sa place est reservee par _NET_WM_STRUT : une fenetre agrandie s'arrete avant.
 * Usage : lexos-dock [dock.conf] */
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

#define LARGEUR  72      /* la colonne */
#define RESERVE  80      /* la bande que les fenetres agrandies ne prennent pas */
#define ENTREE   68      /* la hauteur d'une application : son icone et son nom */
#define ICONE    40
#define BOUT     16      /* en haut et en bas : la place des fleches */
#define ECART    8       /* au moins, au-dessus et au-dessous du dock */
#define RAYON    14
#define PAS      17      /* le defilement : ENTREE en 4 images */
#define PAS_MS   25
#define RELIRE_MS 2000   /* dock.conf a-t-il change ? */

struct entree { char *nom, *commande; struct icone icone; int r, v, b; int absente; };

static Display *d;
static int ecran, largeur, hauteur;
static Window racine, dock;
static Pixmap image;
static XftDraw *dessin;
static XftFont *police, *grande;
static XftColor blanc, pale;
static Atom a_cote;
static const char *fichier = "/etc/lexos/dock.conf";
static char *contenu;                   /* dock.conf, tel que lu la derniere fois */
static struct entree *entrees;
static int nb;
static int haut_dock;                   /* sa hauteur ; 0 : cache */
static int pos, vise;                   /* le defilement, en points : ou il est, ou il va */
static int survol = -1, souris_y = -1;
static struct toile dessous, toile;     /* le fond du dock (deja sombre), et ce qu'on dessine */

static int erreur(Display *dd, XErrorEvent *e) { (void)dd; (void)e; return 0; }

static int visible(void) { return haut_dock - 2 * BOUT; }
static int fin(void) { int f = nb * ENTREE - visible(); return f > 0 ? f : 0; }

static char *lire_fichier(void) {
    FILE *f = fopen(fichier, "rb");
    size_t n = 0, place = 4096, lu;
    char *t = malloc(place);
    while (f && t && (lu = fread(t + n, 1, place - n - 1, f)) > 0) {
        n += lu;
        if (n + 1 == place) { char *p = realloc(t, place *= 2); if (!p) break; t = p; }
    }
    if (f) fclose(f);
    if (t) t[n] = 0;
    return t;
}

static char *nettoyer(char *s) {        /* sans les espaces du debut et de la fin */
    while (*s == ' ' || *s == '\t') s++;
    char *f = s + strlen(s);
    while (f > s && (f[-1] == ' ' || f[-1] == '\t' || f[-1] == '\r')) *--f = 0;
    return s;
}

/* Un mot de la commande qui commence par / et qui n'existe pas : l'icone sera pale. */
static int est_absente(const char *commande) {
    char mot[256];
    return sscanf(commande, "%255s", mot) == 1 && mot[0] == '/' && access(mot, R_OK) != 0;
}

static void lire_entrees(void) {
    for (int i = 0; i < nb; i++) { free(entrees[i].nom); free(entrees[i].commande); free(entrees[i].icone.rvba); }
    nb = 0;
    char *copie = contenu ? strdup(contenu) : NULL, *suite = NULL;
    for (char *l = copie ? strtok_r(copie, "\n", &suite) : NULL; l; l = strtok_r(NULL, "\n", &suite)) {
        l = nettoyer(l);
        char *icone = strchr(l, '|'), *commande = icone ? strchr(icone + 1, '|') : NULL;
        if (*l == '#' || !*l) continue;
        if (!commande) { fprintf(stderr, "lexos-dock : ligne ignoree (nom | icone | commande) : %s\n", l); continue; }
        *icone++ = 0; *commande++ = 0;
        l = nettoyer(l); icone = nettoyer(icone); commande = nettoyer(commande);
        struct entree *plus = realloc(entrees, (size_t)(nb + 1) * sizeof *entrees);
        if (!plus) break;
        entrees = plus;
        struct entree *e = &entrees[nb];
        unsigned coul = 0x3a3d44;
        char chemin[512];
        memset(e, 0, sizeof *e);
        e->nom = strdup(l);
        e->commande = strdup(commande);
        if (!e->nom || !e->commande) { free(e->nom); free(e->commande); break; }
        if (*icone == '#') sscanf(icone + 1, "%6x", &coul);         /* une couleur : un carre et la premiere lettre */
        else {
            if (*icone == '/') snprintf(chemin, sizeof chemin, "%s", icone);
            else snprintf(chemin, sizeof chemin, ICONES "%s.pam", icone);
            e->icone = lire_icone(chemin, ICONE);
        }
        e->r = coul >> 16 & 255; e->v = coul >> 8 & 255; e->b = coul & 255;
        e->absente = est_absente(commande);
        nb++;
    }
    free(copie);
}

/* Le fond du dock : le fond d'ecran du cote ou l'on est, assombri, dans un rectangle aux coins ronds. */
static void preparer_fond(void) {
    if (!haut_dock) return;
    size_t n = (size_t)LARGEUR * (size_t)haut_dock * 3;
    free(dessous.rvb); free(toile.rvb);
    dessous = (struct toile){ LARGEUR, haut_dock, calloc(1, n) };
    toile = (struct toile){ LARGEUR, haut_dock, calloc(1, n) };
    if (!dessous.rvb || !toile.rvb) { fprintf(stderr, "lexos-dock : plus de memoire\n"); exit(1); }
    int cote = lire_nombre(d, racine, a_cote, XA_CARDINAL, COTE_LINUX) == COTE_WINE;
    Pixmap fond = (Pixmap)lire_nombre(d, racine, XInternAtom(d, cote ? FOND_WINE : FOND_LINUX, False), XA_PIXMAP, None);
    if (fond) recevoir_toile(d, &dessous, fond, largeur - LARGEUR, (hauteur - H_BARRE - haut_dock) / 2);
    int l = LARGEUR + RAYON;                            /* colle au bord : pas de coins ronds a droite */
    for (int y = 0; y < haut_dock; y++)
        for (int x = 0; x < LARGEUR; x++) {
            unsigned char *p = dessous.rvb + (y * LARGEUR + x) * 3;
            int dans = dans_arrondi(x, y, l, haut_dock, RAYON), dedans = dans_arrondi(x - 1, y - 1, l - 1, haut_dock - 2, RAYON - 1);
            melanger(p, 0x4a, 0x4d, 0x55, (dans - dedans > 0 ? dans - dedans : 0));          /* le contour */
            melanger(p, 0x12, 0x13, 0x16, dedans * 170 / 255);
        }
}

static void fleche(int haut) {          /* un triangle orange, et sa lueur, au bout ou il en reste */
    for (int k = 0; k < BOUT + 14; k++) {
        int y = haut ? k : haut_dock - 1 - k, force = 90 - k * 3;
        for (int x = 3; x < LARGEUR; x++) if (force > 0) melanger(toile.rvb + (y * LARGEUR + x) * 3, 0xff, 0x6a, 0, force);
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

static void dessiner(void) {
    if (!haut_dock) return;
    int bas = haut_dock - BOUT;
    memcpy(toile.rvb, dessous.rvb, (size_t)LARGEUR * (size_t)haut_dock * 3);
    int premiere = pos / ENTREE, x = (LARGEUR - ICONE) / 2;
    for (int i = premiere; i < nb && BOUT + i * ENTREE - pos < bas; i++) {
        struct entree *e = &entrees[i];
        int y = BOUT + i * ENTREE - pos + 4, force = e->absente ? 90 : 255;
        for (int j = -5; j < ICONE + 5; j++)            /* un carre : la lueur sous la souris, puis l'icone sans image */
            for (int k = -5; k < ICONE + 5; k++) {
                if (y + j < BOUT || y + j >= bas) continue;
                unsigned char *p = toile.rvb + ((y + j) * LARGEUR + x + k) * 3;
                if (i == survol) melanger(p, 0xff, 0x6a, 0, dans_arrondi(k + 5, j + 5, ICONE + 10, ICONE + 10, 10) * 150 / 255);
                if (!e->icone.rvba) melanger(p, e->r, e->v, e->b, dans_arrondi(k, j, ICONE, ICONE, 8) * force / 255);
            }
        poser_icone(&toile, &e->icone, x, y, BOUT, bas, force);
    }
    if (pos > 0) fleche(1);
    if (pos < fin()) fleche(0);
    GC gc = DefaultGC(d, ecran);
    envoyer_toile(d, &toile, image, gc);

    XRectangle zone = { 2, BOUT, LARGEUR - 2, (unsigned short)(bas - BOUT) };
    XftDrawSetClipRectangles(dessin, 0, 0, &zone, 1);
    for (int i = premiere; police && grande && i < nb && BOUT + i * ENTREE - pos < bas; i++) {
        struct entree *e = &entrees[i];
        int y = BOUT + i * ENTREE - pos, n = (int)strlen(e->nom);
        char nom[256];
        snprintf(nom, sizeof nom, "%s", e->nom);
        if (n > 250) n = 250;
        while (n > 1 && largeur_texte(police, nom, (int)strlen(nom)) > LARGEUR - 6) {   /* trop long : "Reglages d…" */
            do n--; while (n > 1 && ((unsigned char)e->nom[n] & 0xC0) == 0x80);
            snprintf(nom, sizeof nom, "%.*s…", n, e->nom);
        }
        XftColor *c = e->absente ? &pale : &blanc;
        n = (int)strlen(nom);
        XftDrawStringUtf8(dessin, c, police, (LARGEUR - largeur_texte(police, nom, n)) / 2, y + 60, (const FcChar8 *)nom, n);
        if (!e->icone.rvba) {
            int une = 1;
            while (((unsigned char)e->nom[une] & 0xC0) == 0x80) une++;
            XftDrawStringUtf8(dessin, c, grande, (LARGEUR - largeur_texte(grande, e->nom, une)) / 2, y + 32, (const FcChar8 *)e->nom, une);
        }
    }
    XCopyArea(d, image, dock, gc, 0, 0, LARGEUR, (unsigned)haut_dock, 0, 0);
}

static int sous(int y) {                /* l'application a la hauteur y, ou -1 */
    if (y < BOUT || y >= haut_dock - BOUT) return -1;
    int i = (y - BOUT + pos) / ENTREE;
    return i < nb ? i : -1;
}

/* Autant de place qu'il en faut, au plus celle qui reste au-dessus de la barre (des applications entieres). */
static void placer(void) {
    int entieres = (hauteur - H_BARRE - 2 * ECART - 2 * BOUT) / ENTREE;
    int h = nb ? 2 * BOUT + (nb < entieres ? nb : entieres) * ENTREE : 0;
    if (h && h != haut_dock) {
        if (dessin) XftDrawDestroy(dessin);
        if (image) XFreePixmap(d, image);
        image = XCreatePixmap(d, racine, LARGEUR, (unsigned)h, (unsigned)DefaultDepth(d, ecran));
        dessin = XftDrawCreate(d, image, DefaultVisual(d, ecran), DefaultColormap(d, ecran));
        XMoveResizeWindow(d, dock, largeur - LARGEUR, (hauteur - H_BARRE - h) / 2, LARGEUR, (unsigned)h);
    }
    if (h && !haut_dock) XMapWindow(d, dock);
    if (!h && haut_dock) XUnmapWindow(d, dock);
    int change = h != haut_dock;
    haut_dock = h;
    if (change) preparer_fond();
    if (vise > fin()) vise = fin();
    if (pos > fin()) pos = fin();
    survol = sous(souris_y);
    dessiner();
}

static void relire(void) {
    char *t = lire_fichier();
    if (!t || (contenu && !strcmp(t, contenu))) { free(t); return; }
    free(contenu);
    contenu = t;
    lire_entrees();
    placer();
}

int main(int argc, char **argv) {
    if (argc > 1) fichier = argv[1];
    d = XOpenDisplay(NULL);
    if (!d) { fprintf(stderr, "lexos-dock : pas de serveur X (DISPLAY ?)\n"); return 1; }
    XSetErrorHandler(erreur);
    ecran = DefaultScreen(d);
    racine = RootWindow(d, ecran);
    largeur = DisplayWidth(d, ecran);
    hauteur = DisplayHeight(d, ecran);
    a_cote = XInternAtom(d, "_NET_CURRENT_DESKTOP", False);
    police = XftFontOpenName(d, ecran, "DejaVu Sans:pixelsize=11");
    grande = XftFontOpenName(d, ecran, "DejaVu Sans:bold:pixelsize=22");
    if (!police || !grande) fprintf(stderr, "lexos-dock : police DejaVu introuvable, dock sans texte\n");
    XftColorAllocName(d, DefaultVisual(d, ecran), DefaultColormap(d, ecran), "#f4f4f6", &blanc);
    XftColorAllocName(d, DefaultVisual(d, ecran), DefaultColormap(d, ecran), "#7c7f87", &pale);

    dock = XCreateSimpleWindow(d, racine, largeur - LARGEUR, 0, LARGEUR, ENTREE, 0, 0, couleur(d, "#121316"));
    XSetWindowBackgroundPixmap(d, dock, None);          /* pas d'eclair gris quand il change de taille */
    XStoreName(d, dock, "lexos-dock");
    Atom type = XInternAtom(d, "_NET_WM_WINDOW_TYPE_DOCK", False);
    XChangeProperty(d, dock, XInternAtom(d, "_NET_WM_WINDOW_TYPE", False), XA_ATOM, 32, PropModeReplace, (unsigned char *)&type, 1);
    reserver(d, dock, RESERVE, 0);
    XDefineCursor(d, dock, XCreateFontCursor(d, XC_left_ptr));
    XSelectInput(d, dock, ExposureMask | ButtonPressMask | PointerMotionMask | LeaveWindowMask);
    XSelectInput(d, racine, PropertyChangeMask);
    relire();
    if (!nb) fprintf(stderr, "lexos-dock : aucune application dans %s\n", fichier);

    for (;;) {
        int redessiner = 0;
        while (XPending(d)) {
            XEvent e;
            XNextEvent(d, &e);
            if (e.type == Expose) redessiner = 1;
            else if (e.type == PropertyNotify && e.xproperty.atom == a_cote) { preparer_fond(); redessiner = 1; }
            else if (e.type == MotionNotify) souris_y = e.xmotion.y;
            else if (e.type == LeaveNotify && e.xcrossing.mode == NotifyNormal) souris_y = -1;
            else if (e.type == ButtonPress) {
                souris_y = e.xbutton.y;
                int i = sous(souris_y);
                if (e.xbutton.button == Button1 && i >= 0) lancer(entrees[i].commande);
                if (e.xbutton.button == Button4) vise -= ENTREE;            /* un cran vers le haut */
                if (e.xbutton.button == Button5) vise += ENTREE;
                if (vise > fin()) vise = fin();
                if (vise < 0) vise = 0;
            }
        }
        if (pos != vise) {
            int reste = vise - pos;
            pos += reste > PAS ? PAS : reste < -PAS ? -PAS : reste;
            redessiner = 1;
        }
        int i = sous(souris_y);
        if (i != survol) { survol = i; redessiner = 1; }
        if (redessiner) dessiner();
        XFlush(d);
        if (XEventsQueued(d, QueuedAlready)) continue;
        struct pollfd p = { ConnectionNumber(d), POLLIN, 0 };
        if (poll(&p, 1, pos != vise ? PAS_MS : RELIRE_MS) == 0 && pos == vise) relire();
    }
}
