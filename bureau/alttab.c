/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - Alt+Tab, du cote Wine (lexos-alttab). Alt reste enfoncee : les fenetres du bureau
 * ou l'on est paraissent au centre, de la derniere utilisee a la plus ancienne. Tab avance,
 * Maj+Tab recule, les fleches aussi ; lacher Alt y va ; Echap annule ; un clic choisit.
 * L'icone d'une fenetre est celle de son programme dans /etc/lexos/menu.conf.
 * Usage : lexos-alttab */
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <X11/Xft/Xft.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "commun.h"
#include "conf.h"
#include "dessin.h"
#include "taches.h"

#define L_CASE  116
#define H_CASE  118
#define MARGE   16
#define COLONNES 7
#define ICONE   48
#define H_TITRE 34

static Display *d;
static int ecran, largeur, hauteur, montree, ouvert, choix;
static Window racine, fen;
static Atom a_cote, a_active, a_bureau;
static XftFont *police, *grasse, *lettre;
static XftColor blanc, pale;
static struct taches toutes;
static struct liste menu;
static int vues[MAX_FEN], nb;                           /* dans `toutes`, de la plus recente a la plus ancienne */
static Window recentes[MAX_FEN];                        /* celles qui ont eu le clavier, dans l'ordre */
static int nb_recentes;

static int erreur(Display *dd, XErrorEvent *e) { (void)dd; (void)e; return 0; }

static void retenir(Window w) {
    int i = 0;
    if (w == None) return;
    while (i < nb_recentes && recentes[i] != w) i++;
    if (i == nb_recentes) { if (nb_recentes < MAX_FEN) nb_recentes++; else i--; }
    memmove(recentes + 1, recentes, (size_t)i * sizeof *recentes);
    recentes[0] = w;
}

static int rang(Window w) {
    for (int i = 0; i < nb_recentes; i++) if (recentes[i] == w) return i;
    return MAX_FEN;
}

static void lire_fenetres(void) {
    unsigned long ici = lire_nombre(d, racine, a_bureau, XA_CARDINAL, 0);
    lire_taches(d, COTE_WINE, &toutes);
    nb = 0;
    for (int k = 0; k < toutes.nb; k++) {
        if (lire_nombre(d, toutes.t[k].w, a_bureau, XA_CARDINAL, ici) != ici) continue;
        int i = nb++;
        for (; i > 0 && rang(toutes.t[vues[i - 1]].w) > rang(toutes.t[k].w); i--) vues[i] = vues[i - 1];
        vues[i] = k;
    }
}

/* L'icone du programme : la ligne du menu dont la commande finit par le nom de la fenetre. */
static struct icone icone_de(const struct fenetre *f) {
    char chemin[256];
    struct icone rien = { ICONE, NULL };
    if (!strcasecmp(f->classe, "magasin.exe")) return lire_icone(ICONES "magasin.pam", ICONE);
    if (!strcasecmp(f->classe, "corbeille.exe")) return lire_icone(ICONES "corbeille.pam", ICONE);
    if (!strcasecmp(f->classe, "image.exe")) return lire_icone(ICONES "image.pam", ICONE);
    if (!strcasecmp(f->classe, "parametres.exe")) return lire_icone(ICONES "reglages.pam", ICONE);
    for (int i = 0; *f->classe && i < menu.nb; i++) {
        if (!strstr(menu.a[i].commande, f->classe)) continue;
        if (*menu.a[i].icone == '/') return lire_icone(menu.a[i].icone, ICONE);
        snprintf(chemin, sizeof chemin, ICONES "%s.pam", menu.a[i].icone);
        return lire_icone(chemin, ICONE);
    }
    return rien;
}

static int largeur_texte(XftFont *f, const char *t, int n) {
    XGlyphInfo g;
    XftTextExtentsUtf8(d, f, (const FcChar8 *)t, n, &g);
    return g.xOff;
}

static void centrer(XftDraw *ou, XftFont *f, const XftColor *c, int x, int y, int l, const char *t) {
    char court[300];
    int n = (int)strlen(t);
    if (largeur_texte(f, t, n) > l) {
        do {
            while (n > 0 && ((unsigned char)t[n - 1] & 0xC0) == 0x80) n--;
            if (n > 0) n--;
            snprintf(court, sizeof court, "%.*s…", n, t);
        } while (n > 0 && largeur_texte(f, court, (int)strlen(court)) > l);
        t = court;
        n = (int)strlen(court);
    }
    XftDrawStringUtf8(ou, c, f, x + (l - largeur_texte(f, t, n)) / 2, y, (const FcChar8 *)t, n);
}

static int colonnes(void) { return nb < COLONNES ? nb : COLONNES; }
static int case_x(int i) { return MARGE + i % COLONNES * L_CASE; }
static int case_y(int i) { return MARGE + i / COLONNES * H_CASE; }

static void dessiner(void) {
    int l = 2 * MARGE + colonnes() * L_CASE, h = 2 * MARGE + (nb + COLONNES - 1) / COLONNES * H_CASE + H_TITRE;
    if (l < 340) l = 340;
    int dx = (l - 2 * MARGE - colonnes() * L_CASE) / 2;
    struct toile t = { l, h, calloc((size_t)l * (size_t)h, 3) };
    if (!t.rvb) return;
    rect_rond(&t, 0, 0, l, h, 0, 0xff6a00, 0x131418, 255);
    for (int i = 0; i < nb; i++) {
        struct icone ic = icone_de(&toutes.t[vues[i]]);
        if (i == choix) rect_rond(&t, dx + case_x(i) + 4, case_y(i) + 2, L_CASE - 8, H_CASE - 6, 10, 0xff6a00, 0x3a220f, 255);
        if (ic.rvba) poser_icone(&t, &ic, dx + case_x(i) + (L_CASE - ICONE) / 2, case_y(i) + 18, 0, h, toutes.t[vues[i]].reduite ? 120 : 255);
        else rect_rond(&t, dx + case_x(i) + (L_CASE - ICONE) / 2, case_y(i) + 18, ICONE, ICONE, 10, 0x55585f, 0x3a3d44, 255);
        free(ic.rvba);
    }
    XMoveResizeWindow(d, fen, (largeur - l) / 2, (hauteur - h) / 2, (unsigned)l, (unsigned)h);
    Pixmap image = XCreatePixmap(d, racine, (unsigned)l, (unsigned)h, (unsigned)DefaultDepth(d, ecran));
    envoyer_toile(d, &t, image, DefaultGC(d, ecran));
    free(t.rvb);
    XftDraw *ou = XftDrawCreate(d, image, DefaultVisual(d, ecran), DefaultColormap(d, ecran));
    for (int i = 0; police && grasse && lettre && i < nb; i++) {
        const struct fenetre *f = &toutes.t[vues[i]];
        struct icone ic = icone_de(f);
        if (!ic.rvba) {
            char initiale[8];
            int n = *f->titre ? 1 : 0;
            while (n && ((unsigned char)f->titre[n] & 0xC0) == 0x80) n++;
            snprintf(initiale, sizeof initiale, "%.*s", n, f->titre);
            centrer(ou, lettre, &blanc, dx + case_x(i), case_y(i) + 51, L_CASE, initiale);
        }
        free(ic.rvba);
        centrer(ou, police, i == choix ? &blanc : &pale, dx + case_x(i) + 8, case_y(i) + 92, L_CASE - 16, f->titre);
        if (i == choix) centrer(ou, grasse, &blanc, MARGE, h - 20, l - 2 * MARGE, f->titre);
    }
    XSetWindowBackgroundPixmap(d, fen, image);
    XClearWindow(d, fen);
    XftDrawDestroy(ou);
    XFreePixmap(d, image);
}

static void fermer(int y_aller, Time quand) {
    if (!ouvert) return;
    ouvert = 0;
    XUngrabKeyboard(d, quand);
    XUngrabPointer(d, quand);
    XUnmapWindow(d, fen);
    if (y_aller && choix < nb) demander(d, toutes.t[vues[choix]].w, "_NET_ACTIVE_WINDOW", 2, (long)quand);
}

static int alt_enfoncee(void) {
    Window r, w; int x, y, a, b; unsigned m = 0;
    XQueryPointer(d, racine, &r, &w, &x, &y, &a, &b, &m);
    return !!(m & Mod1Mask);
}

static void ouvrir(int recule, Time quand) {
    lire_fenetres();
    if (!nb) return;
    /* la premiere est deja devant, sauf si aucune n'a le clavier */
    choix = nb > 1 && toutes.t[vues[0]].w == toutes.active ? (recule ? nb - 1 : 1) : recule ? nb - 1 : 0;
    lire_liste("/etc/lexos/menu.conf", &menu);
    if (XGrabKeyboard(d, racine, False, GrabModeAsync, GrabModeAsync, quand) != GrabSuccess) return;
    ouvert = 1;
    XGrabPointer(d, fen, False, ButtonPressMask, GrabModeAsync, GrabModeAsync, None, None, quand);
    XSync(d, False);
    if (!alt_enfoncee()) { fermer(1, quand); return; }  /* un coup rapide : Alt est deja relachee */
    dessiner();
    XMapRaised(d, fen);
    XGrabPointer(d, fen, False, ButtonPressMask, GrabModeAsync, GrabModeAsync, None, None, quand);
}

static void prendre_touches(int oui) {
    static const unsigned verrous[] = { 0, LockMask, Mod2Mask, LockMask | Mod2Mask };
    KeyCode t = XKeysymToKeycode(d, XK_Tab);
    for (int i = 0; t && i < 4; i++)
        for (unsigned maj = 0; maj <= ShiftMask; maj += ShiftMask) {
            if (oui) XGrabKey(d, t, Mod1Mask | verrous[i] | maj, racine, False, GrabModeAsync, GrabModeAsync);
            else XUngrabKey(d, t, Mod1Mask | verrous[i] | maj, racine);
        }
}

static void suivre_cote(void) {
    int ici = lire_nombre(d, racine, a_cote, XA_CARDINAL, COTE_LINUX) == COTE_WINE;
    if (ici == montree) return;
    montree = ici;
    prendre_touches(ici);
    if (!ici) fermer(0, CurrentTime);
}

int main(void) {
    d = XOpenDisplay(NULL);
    if (!d) { fprintf(stderr, "lexos-alttab : pas de serveur X (DISPLAY ?)\n"); return 1; }
    XSetErrorHandler(erreur);
    ecran = DefaultScreen(d);
    racine = RootWindow(d, ecran);
    largeur = DisplayWidth(d, ecran);
    hauteur = DisplayHeight(d, ecran) - H_BARRE;
    a_cote = XInternAtom(d, "_NET_CURRENT_DESKTOP", False);
    a_active = XInternAtom(d, "_NET_ACTIVE_WINDOW", False);
    a_bureau = XInternAtom(d, "_LEXOS_BUREAU_WINE", False);
    police = XftFontOpenName(d, ecran, "DejaVu Sans:pixelsize=12");
    grasse = XftFontOpenName(d, ecran, "DejaVu Sans:bold:pixelsize=14");
    lettre = XftFontOpenName(d, ecran, "DejaVu Sans:bold:pixelsize=24");
    XftColorAllocName(d, DefaultVisual(d, ecran), DefaultColormap(d, ecran), "#ffffff", &blanc);
    XftColorAllocName(d, DefaultVisual(d, ecran), DefaultColormap(d, ecran), "#b4b8c0", &pale);
    XSetWindowAttributes sa = { 0 };
    sa.override_redirect = True;
    sa.event_mask = ButtonPressMask;
    fen = XCreateWindow(d, racine, 0, 0, 10, 10, 0, CopyFromParent, InputOutput, CopyFromParent, CWOverrideRedirect | CWEventMask, &sa);
    XStoreName(d, fen, "lexos-alttab");
    XSelectInput(d, racine, PropertyChangeMask);
    suivre_cote();
    retenir((Window)lire_nombre(d, racine, a_active, XA_WINDOW, None));
    for (;;) {
        XEvent e;
        XNextEvent(d, &e);
        if (e.type == PropertyNotify && e.xproperty.window == racine) {
            if (e.xproperty.atom == a_cote) suivre_cote();
            if (e.xproperty.atom == a_active) retenir((Window)lire_nombre(d, racine, a_active, XA_WINDOW, None));
        } else if (e.type == KeyPress) {
            KeySym k = XLookupKeysym(&e.xkey, 0);
            int pas = k == XK_Tab ? (e.xkey.state & ShiftMask ? -1 : 1) : k == XK_Right ? 1 : k == XK_Left ? -1 : k == XK_Down ? COLONNES : k == XK_Up ? -COLONNES : 0;
            if (!ouvert) { if (k == XK_Tab) ouvrir(pas < 0, e.xkey.time); continue; }
            if (k == XK_Escape) { fermer(0, e.xkey.time); continue; }
            if (k == XK_Return) { fermer(1, e.xkey.time); continue; }
            if (pas == COLONNES || pas == -COLONNES) { if (choix + pas < 0 || choix + pas >= nb) pas = 0; }
            if (pas) { choix = (choix + pas + nb) % nb; dessiner(); }
        } else if (e.type == KeyRelease && ouvert) {
            KeySym k = XLookupKeysym(&e.xkey, 0);
            if (k == XK_Alt_L || k == XK_Alt_R || k == XK_Meta_L || k == XK_Meta_R) fermer(1, e.xkey.time);
        } else if (e.type == ButtonPress && ouvert) {
            int l = 2 * MARGE + colonnes() * L_CASE, dx = l < 340 ? (340 - l) / 2 : 0, sur = -1;
            for (int i = 0; i < nb; i++)
                if (e.xbutton.x >= dx + case_x(i) && e.xbutton.x < dx + case_x(i) + L_CASE && e.xbutton.y >= case_y(i) && e.xbutton.y < case_y(i) + H_CASE) sur = i;
            if (sur >= 0) choix = sur;
            fermer(sur >= 0, e.xbutton.time);
        }
    }
}
