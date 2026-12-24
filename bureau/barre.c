/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - la barre des taches (lexos-barre), en bas de l'ecran, noire et orange :
 *   - a gauche, le bouton Demarrer ouvre le menu des applications ;
 *   - au centre, les icones epinglees : le L (le meme menu), Rechercher (le menu de tout
 *     LexOS, ou l'on tape un bout du nom), Fichiers (le winefile de Wine) ;
 *   - puis un bouton par fenetre : un clic l'amene devant et lui donne le clavier ; un clic
 *     sur celle qui l'a deja la reduit ; une fenetre reduite revient par son bouton ;
 *   - le bouton du cote (Linux ou Wine) passe a l'autre, comme Ctrl+Alt+L : la barre et le
 *     menu ne montrent que les fenetres et les programmes du cote ou l'on est ;
 *   - a droite, l'heure (heure locale : la variable TZ, posee par lexos-bureau).
 * Elle ne touche a aucune fenetre elle-meme : elle lit _NET_CLIENT_LIST et
 * _NET_ACTIVE_WINDOW sur la racine, et demande tout au gestionnaire (norme EWMH).
 * Usage : lexos-barre */
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/cursorfont.h>
#include <X11/keysym.h>
#include <X11/Xft/Xft.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "commun.h"
#include "dessin.h"

#define HAUTEUR  H_BARRE
#define MARGE    4
#define HAUT_B   6       /* un bouton va de la ligne 6... */
#define H_B      28      /* ... a la ligne 33 */
#define BIAIS    24      /* les coins coupes du contour */
#define L_LEXOS  124     /* le bouton Demarrer */
#define L_HEURE  66      /* la place de l'heure */
#define L_COTE   60      /* le bouton du cote, juste avant l'heure */
#define L_MAX    150     /* un bouton de fenetre, au plus */
#define L_EPINGLE 38     /* une icone epinglee */
#define T_ICONE  22
#define MAX_FEN  64
#define L_MENU   200
#define H_LIGNE  30

struct fenetre { Window w; int reduite; char titre[256]; };

/* le menu, de haut en bas (la plus utile en bas, pres du bouton) ; une application
 * absente du disque n'y est pas. Celles qui ont une question (tout va se fermer) ne
 * partent qu'au deuxieme clic. */
#define PARTOUT  (-1)
#define WINE     "/opt/wine/lib/wine/i386-windows/"
static const struct { int cote; const char *nom, *chemin, *argument, *question; } applis[] = {
    { PARTOUT,    "Éteindre",   "/bin/arret", "eteindre",   "Éteindre ? Reclique" },
    { PARTOUT,    "Redémarrer", "/bin/arret", "redemarrer", "Redémarrer ? Reclique" },
    { COTE_LINUX, "Yeux",       "/usr/bin/xeyes", NULL, NULL },
    { COTE_LINUX, "Horloge",    "/usr/bin/xclock", NULL, NULL },
    { COTE_LINUX, "Terminal",   "/usr/bin/xterm", NULL, NULL },
    { COTE_WINE,  "Réglages de Wine", WINE "winecfg.exe", NULL, NULL },
    { COTE_WINE,  "Fichiers",   WINE "winefile.exe", NULL, NULL },
    { COTE_WINE,  "WordPad",    WINE "wordpad.exe", NULL, NULL },
    { COTE_WINE,  "Démineur",   WINE "winemine.exe", NULL, NULL },
    { COTE_WINE,  "Bloc-notes", WINE "notepad.exe", NULL, NULL },
};
#define NB_APPLIS ((int)(sizeof applis / sizeof *applis))

static Display *d;
static int ecran, largeur, hauteur;
static Window racine, barre, menu;
static Pixmap image;            /* on dessine ici, puis on copie : rien ne clignote */
static XftDraw *dessin, *dessin_menu;
static XftFont *police, *grasse;
static XftColor blanc, pale;
static unsigned long c_fond, c_bouton, c_actif, c_reduit, c_trait, c_wine, c_orange;
static Atom a_liste, a_active, a_etat, a_nom_net, a_etat_net, a_sans_barre, a_cote, a_cote_fen;
static int cote;
static struct fenetre fens[MAX_FEN];
static int nb_fens;
static Window active;
static int menu_ouvert, survol = -1, a_confirmer = -1;
static int au_menu[NB_APPLIS], nb_menu;
static int recherche;           /* le menu cherche : une ligne de plus en bas, ou l'on tape */
static char cherche[32];
#define FICHIERS WINE "winefile.exe"
enum { E_LEXOS, E_RECHERCHER, E_FICHIERS, NB_EPINGLES };
static const char *const epingles[NB_EPINGLES] = { "lexos", "rechercher", "fichiers" };
static Pixmap im_epingles[NB_EPINGLES];

static int erreur(Display *dd, XErrorEvent *e) {
    (void)dd; (void)e;          /* une fenetre peut disparaitre a tout moment : on continue */
    return 0;
}

static int est_reduite(Window w) {
    Atom type; int format, r = 0; unsigned long n, reste; unsigned char *v = NULL;
    if (XGetWindowProperty(d, w, a_etat, 0, 2, False, a_etat, &type, &format, &n, &reste, &v) == Success
        && v && format == 32 && n >= 1)
        r = ((long *)v)[0] == IconicState;
    if (v) XFree(v);
    return r;
}

static void lire_fenetres(void) {
    Atom type; int format; unsigned long n, reste; unsigned char *v = NULL;
    nb_fens = 0;
    active = None;
    cote = lire_nombre(d, racine, a_cote, XA_CARDINAL, COTE_LINUX) == COTE_WINE ? COTE_WINE : COTE_LINUX;
    if (XGetWindowProperty(d, racine, a_active, 0, 1, False, XA_WINDOW, &type, &format, &n, &reste, &v) == Success
        && v && format == 32 && n == 1)
        active = ((Window *)v)[0];
    if (v) XFree(v);
    v = NULL;
    if (XGetWindowProperty(d, racine, a_liste, 0, 1024, False, XA_WINDOW, &type, &format, &n, &reste, &v) == Success
        && v && format == 32) {
        for (unsigned long i = 0; i < n && nb_fens < MAX_FEN; i++) {
            Window w = ((Window *)v)[i];
            /* d'abord s'abonner, ensuite lire : un changement entre les deux n'est pas perdu */
            XSelectInput(d, w, PropertyChangeMask);
            if (atome_present(d, w, a_etat_net, a_sans_barre)) continue;
            if (lire_nombre(d, w, a_cote_fen, XA_CARDINAL, COTE_LINUX) != (unsigned long)cote) continue;
            fens[nb_fens].w = w;
            fens[nb_fens].reduite = est_reduite(w);
            lire_titre(d, w, fens[nb_fens].titre, sizeof fens[nb_fens].titre);
            nb_fens++;
        }
    }
    if (v) XFree(v);
}

static int cote_x(void) { return largeur - L_HEURE - L_COTE; }

/* Le bloc du centre : les epingles, puis les fenetres. Il est au milieu de l'ecran tant qu'il y tient. */
#define BLOC_G   (L_LEXOS + 2 * BIAIS)
static int bloc_droite(void) { return cote_x() - 8 - 2 * BIAIS; }       /* le plus loin qu'il peut aller */

static int largeur_bouton(void) {
    int place = bloc_droite() - BLOC_G - 20 - NB_EPINGLES * L_EPINGLE;
    if (!nb_fens) return L_MAX;
    int l = place / nb_fens;
    return l > L_MAX ? L_MAX : l;
}

static int bloc_largeur(void) { return 20 + NB_EPINGLES * L_EPINGLE + nb_fens * largeur_bouton(); }

static int bloc_x(void) {
    int l = bloc_largeur(), x = (largeur - l) / 2;
    if (x + l > bloc_droite()) x = bloc_droite() - l;
    return x < BLOC_G ? BLOC_G : x;
}

static int epingle_x(int i) { return bloc_x() + 10 + i * L_EPINGLE; }
static int bouton_x(int i) { return epingle_x(NB_EPINGLES) + MARGE + i * largeur_bouton(); }

static void ecrire(XftDraw *ou, XftFont *f, XftColor *c, int x, int y, int l, int h, const char *texte) {
    if (!f || !ou || l <= 0) return;
    XRectangle zone = { (short)x, (short)y, (unsigned short)l, (unsigned short)h };
    XftDrawSetClipRectangles(ou, 0, 0, &zone, 1);
    XftDrawStringUtf8(ou, c, f, x, y + (h + f->ascent - f->descent) / 2, (const FcChar8 *)texte, (int)strlen(texte));
}

static void separateur(GC gc, int x) {
    XSetForeground(d, gc, c_orange);
    XFillRectangle(d, image, gc, x, HAUT_B + 6, 1, H_B - 12);
}

/* Les icones sur le noir de la barre, une fois pour toutes. */
static void preparer_icones(void) {
    for (int i = 0; i < NB_EPINGLES; i++) {
        char chemin[128];
        unsigned char points[T_ICONE * T_ICONE * 3];
        struct toile t = { T_ICONE, T_ICONE, points };
        for (int k = 0; k < T_ICONE * T_ICONE; k++) { points[k * 3] = 0x0c; points[k * 3 + 1] = 0x0d; points[k * 3 + 2] = 0x0f; }
        snprintf(chemin, sizeof chemin, ICONES "%s.pam", epingles[i]);
        struct icone ic = lire_icone(chemin, T_ICONE);
        if (!ic.rvba) fprintf(stderr, "lexos-barre : %s introuvable\n", chemin);
        poser_icone(&t, &ic, 0, 0, 0, T_ICONE, i == E_FICHIERS && access(FICHIERS, R_OK) != 0 ? 80 : 255);   /* sans Wine : pale */
        free(ic.rvba);
        im_epingles[i] = XCreatePixmap(d, racine, T_ICONE, T_ICONE, (unsigned)DefaultDepth(d, ecran));
        envoyer_toile(d, &t, im_epingles[i], DefaultGC(d, ecran));
    }
}

static void dessiner(void) {
    GC gc = DefaultGC(d, ecran);
    int y = (HAUTEUR - T_ICONE) / 2 + 1, x0 = bloc_x(), x1 = x0 + bloc_largeur(), droite = cote_x() - 8, bas = HAUTEUR - 3;
    XSetForeground(d, gc, c_fond);
    XFillRectangle(d, image, gc, 0, 0, (unsigned)largeur, HAUTEUR);

    /* le lisere du haut, puis un seul trait : Demarrer, le bloc du centre, l'heure, aux coins en biais */
    XSetForeground(d, gc, c_orange);
    XFillRectangle(d, image, gc, 0, 0, (unsigned)largeur, 1);
    XPoint trait[] = { { 0, 3 }, { L_LEXOS, 3 }, { L_LEXOS + BIAIS, (short)bas }, { (short)(x0 - BIAIS), (short)bas }, { (short)x0, 3 },
                       { (short)x1, 3 }, { (short)(x1 + BIAIS), (short)bas }, { (short)(droite - BIAIS), (short)bas }, { (short)droite, 3 },
                       { (short)largeur, 3 } };
    XDrawLines(d, image, gc, trait, (int)(sizeof trait / sizeof *trait), CoordModeOrigin);

    XCopyArea(d, im_epingles[E_LEXOS], image, gc, 0, 0, T_ICONE, T_ICONE, 12, y);
    ecrire(dessin, grasse, &blanc, 42, 0, L_LEXOS - 42, HAUTEUR, "Démarrer");
    for (int i = 0; i < NB_EPINGLES; i++) {
        XCopyArea(d, im_epingles[i], image, gc, 0, 0, T_ICONE, T_ICONE, epingle_x(i) + (L_EPINGLE - T_ICONE) / 2, y);
        if (i > 0) separateur(gc, epingle_x(i));
    }
    if (nb_fens) separateur(gc, epingle_x(NB_EPINGLES));

    int l = largeur_bouton() - MARGE;
    for (int i = 0; i < nb_fens && l > 0; i++) {
        int x = bouton_x(i);
        XSetForeground(d, gc, fens[i].w == active ? c_actif : fens[i].reduite ? c_reduit : c_bouton);
        XFillRectangle(d, image, gc, x, HAUT_B, (unsigned)l, H_B);
        ecrire(dessin, police, fens[i].reduite ? &pale : &blanc, x + 8, HAUT_B, l - 16, H_B, fens[i].titre);
    }

    XSetForeground(d, gc, cote == COTE_WINE ? c_wine : c_bouton);
    XFillRectangle(d, image, gc, cote_x(), HAUT_B, L_COTE, H_B);
    ecrire(dessin, grasse, &blanc, cote_x() + 9, HAUT_B, L_COTE - 9, H_B, cote == COTE_WINE ? "Wine" : "Linux");
    separateur(gc, largeur - L_HEURE + 6);

    char heure[16];
    time_t t = time(NULL);
    strftime(heure, sizeof heure, "%H:%M", localtime(&t));
    ecrire(dessin, grasse, &blanc, largeur - L_HEURE + 14, HAUT_B, L_HEURE - 14, H_B, heure);
    XCopyArea(d, image, barre, gc, 0, 0, (unsigned)largeur, HAUTEUR, 0, 0);
}

static void dessiner_menu(void) {
    GC gc = DefaultGC(d, ecran);
    for (int i = 0; i < nb_menu; i++) {
        XSetForeground(d, gc, i == survol ? c_actif : c_fond);
        XFillRectangle(d, menu, gc, 0, i * H_LIGNE, L_MENU, H_LIGNE);
        ecrire(dessin_menu, police, &blanc, 16, i * H_LIGNE, L_MENU - 24, H_LIGNE,
               i == a_confirmer ? applis[au_menu[i]].question : applis[au_menu[i]].nom);
        if (i > 0 && applis[au_menu[i - 1]].question && !applis[au_menu[i]].question) {   /* un trait sous l'arret */
            XSetForeground(d, gc, c_trait);
            XFillRectangle(d, menu, gc, 8, i * H_LIGNE, L_MENU - 16, 1);
        }
    }
    if (recherche) {
        char ligne[64];
        snprintf(ligne, sizeof ligne, "%s_", cherche);
        XSetForeground(d, gc, c_fond);
        XFillRectangle(d, menu, gc, 0, nb_menu * H_LIGNE, L_MENU, H_LIGNE);
        XSetForeground(d, gc, c_orange);
        XDrawRectangle(d, menu, gc, 3, nb_menu * H_LIGNE + 2, L_MENU - 7, H_LIGNE - 6);
        ecrire(dessin_menu, police, cherche[0] ? &blanc : &pale, 16, nb_menu * H_LIGNE, L_MENU - 24, H_LIGNE,
               cherche[0] ? ligne : "Rechercher : tape un nom");
    }
}

static void fermer_menu(void) {
    if (!menu_ouvert) return;
    menu_ouvert = 0;
    XUngrabPointer(d, CurrentTime);
    if (recherche) XUngrabKeyboard(d, CurrentTime);
    recherche = 0;
    XUnmapWindow(d, menu);
    dessiner();
}

/* Un nom en petites lettres sans accents ("É" -> "e") : on trouve "demineur" sans l'accent. */
static void simplifier(const char *nom, char *but, size_t place) {
    size_t n = 0;
    for (const unsigned char *p = (const unsigned char *)nom; *p && n + 1 < place; p++) {
        unsigned char c = *p;
        if (c == 0xC3 && p[1]) {                        /* U+00C0 a U+00FF, en UTF-8 */
            c = *++p | 0x20;
            c = c >= 0xA0 && c <= 0xA5 ? 'a' : c == 0xA7 ? 'c' : c >= 0xA8 && c <= 0xAB ? 'e' : c >= 0xAC && c <= 0xAF ? 'i' :
                c >= 0xB2 && c <= 0xB6 ? 'o' : c >= 0xB9 && c <= 0xBC ? 'u' : '?';
        }
        but[n++] = (char)(c >= 'A' && c <= 'Z' ? c + 32 : c);
    }
    but[n] = 0;
}

static void remplir_menu(void) {
    char nom[64], bout[64];
    nb_menu = 0;
    simplifier(cherche, bout, sizeof bout);
    for (int i = 0; i < NB_APPLIS; i++) {
        simplifier(applis[i].nom, nom, sizeof nom);
        if (recherche ? strstr(nom, bout) == NULL : applis[i].cote != PARTOUT && applis[i].cote != cote) continue;
        if (access(applis[i].chemin, R_OK) == 0) au_menu[nb_menu++] = i;
    }
    survol = a_confirmer = -1;
    if (recherche && cherche[0] && nb_menu) survol = nb_menu - 1;       /* celle qu'Entree lance : la plus pres du texte */
}

static void placer_menu(int x) {
    static int garde;
    if (x >= 0) garde = x;
    int h = (nb_menu + recherche) * H_LIGNE;
    XMoveResizeWindow(d, menu, garde, hauteur - HAUTEUR - h - 2, L_MENU, (unsigned)h);
}

static void ouvrir_menu(int x, int chercher, Time quand) {
    recherche = chercher;
    cherche[0] = 0;
    remplir_menu();
    if (!nb_menu) { recherche = 0; return; }
    placer_menu(x);
    XMapRaised(d, menu);
    /* tous les clics viennent ici : un clic a cote ferme le menu */
    if (XGrabPointer(d, barre, True, ButtonPressMask | PointerMotionMask, GrabModeAsync, GrabModeAsync,
                     None, None, quand) != GrabSuccess) {
        XUnmapWindow(d, menu);
        recherche = 0;
        return;
    }
    if (recherche) XGrabKeyboard(d, barre, False, GrabModeAsync, GrabModeAsync, quand);
    menu_ouvert = 1;
    dessiner();
}

static void lancer_appli(int i) {
    char commande[256];
    snprintf(commande, sizeof commande, "exec %s %s", applis[i].chemin, applis[i].argument ? applis[i].argument : "");
    lancer(commande);
}

/* La ligne i du menu : lancer, ou d'abord poser la question. */
static void choisir(int i) {
    if (applis[au_menu[i]].question && a_confirmer != i) { a_confirmer = i; dessiner_menu(); return; }
    fermer_menu();
    lancer_appli(au_menu[i]);
}

static void touche(XKeyEvent *e) {
    if (!recherche) return;
    char lettres[8];
    KeySym k;
    int n = XLookupString(e, lettres, sizeof lettres, &k, NULL);
    size_t long_ = strlen(cherche);
    if (k == XK_Escape) { fermer_menu(); return; }
    if (k == XK_Return || k == XK_KP_Enter) { if (survol >= 0 && survol < nb_menu) choisir(survol); return; }
    if (k == XK_BackSpace) {
        while (long_ > 0 && ((unsigned char)cherche[long_ - 1] & 0xC0) == 0x80) long_--;
        if (long_ > 0) long_--;
        cherche[long_] = 0;
    } else if (n == 1 && (unsigned char)lettres[0] >= ' ' && long_ + 3 < sizeof cherche && !(e->state & (ControlMask | Mod1Mask))) {
        unsigned char c = (unsigned char)lettres[0];                    /* XLookupString donne du Latin-1 */
        if (c < 0x80) cherche[long_++] = (char)c;
        else { cherche[long_++] = (char)(0xC0 | c >> 6); cherche[long_++] = (char)(0x80 | (c & 63)); }
        cherche[long_] = 0;
    } else return;
    remplir_menu();
    placer_menu(-1);
    dessiner_menu();
}

static void demander(Window w, Atom quoi, long a, long b) {     /* au gestionnaire de fenetres */
    XEvent e = { 0 };
    e.xclient.type = ClientMessage;
    e.xclient.window = w;
    e.xclient.message_type = quoi;
    e.xclient.format = 32;
    e.xclient.data.l[0] = a;
    e.xclient.data.l[1] = b;
    XSendEvent(d, racine, False, SubstructureRedirectMask | SubstructureNotifyMask, &e);
}

static void clic(XButtonEvent *e) {
    if (e->window == menu) {
        int i = e->y / H_LIGNE;
        if (recherche && i == nb_menu) return;           /* la ligne ou l'on tape */
        if (e->y < 0 || i >= nb_menu) { fermer_menu(); return; }
        choisir(i);
        return;
    }
    if (menu_ouvert) { fermer_menu(); return; }
    if (e->button != Button1) return;
    if (e->x < L_LEXOS) { ouvrir_menu(MARGE, 0, e->time); return; }
    for (int i = 0; i < NB_EPINGLES; i++) {
        if (e->x < epingle_x(i) || e->x >= epingle_x(i + 1)) continue;
        if (i == E_FICHIERS) { if (access(FICHIERS, R_OK) == 0) lancer("exec " FICHIERS); }
        else ouvrir_menu(epingle_x(i), i == E_RECHERCHER, e->time);
        return;
    }
    if (e->x >= cote_x() && e->x < cote_x() + L_COTE) { demander(racine, a_cote, !cote, (long)e->time); return; }
    for (int i = 0; i < nb_fens; i++) {
        int x = bouton_x(i);
        if (e->x < x || e->x >= x + largeur_bouton() - MARGE) continue;
        if (fens[i].w == active) XIconifyWindow(d, fens[i].w, ecran);
        else demander(fens[i].w, a_active, 2, (long)e->time);     /* 2 : une barre des taches */
        return;
    }
}

int main(void) {
    d = XOpenDisplay(NULL);
    if (!d) { fprintf(stderr, "lexos-barre : pas de serveur X (DISPLAY ?)\n"); return 1; }
    XSetErrorHandler(erreur);
    ecran = DefaultScreen(d);
    racine = RootWindow(d, ecran);
    largeur = DisplayWidth(d, ecran);
    hauteur = DisplayHeight(d, ecran);
    a_liste = XInternAtom(d, "_NET_CLIENT_LIST", False);
    a_active = XInternAtom(d, "_NET_ACTIVE_WINDOW", False);
    a_etat = XInternAtom(d, "WM_STATE", False);
    a_nom_net = XInternAtom(d, "_NET_WM_NAME", False);
    a_etat_net = XInternAtom(d, "_NET_WM_STATE", False);
    a_sans_barre = XInternAtom(d, "_NET_WM_STATE_SKIP_TASKBAR", False);
    a_cote = XInternAtom(d, "_NET_CURRENT_DESKTOP", False);
    a_cote_fen = XInternAtom(d, "_NET_WM_DESKTOP", False);
    c_wine = couleur(d, "#8c2f58");
    c_fond = couleur(d, "#0c0d0f");
    c_bouton = couleur(d, "#26282d");
    c_actif = couleur(d, "#b84a00");
    c_reduit = couleur(d, "#17181b");
    c_trait = couleur(d, "#5a3a22");
    c_orange = couleur(d, "#ff6a00");

    Visual *visuel = DefaultVisual(d, ecran);
    Colormap cmap = DefaultColormap(d, ecran);
    police = XftFontOpenName(d, ecran, "DejaVu Sans:pixelsize=13");
    grasse = XftFontOpenName(d, ecran, "DejaVu Sans:bold:pixelsize=14");
    if (!police || !grasse) fprintf(stderr, "lexos-barre : police DejaVu introuvable, barre sans texte\n");
    XftColorAllocName(d, visuel, cmap, "#ffffff", &blanc);
    XftColorAllocName(d, visuel, cmap, "#8d9097", &pale);
    preparer_icones();

    barre = XCreateSimpleWindow(d, racine, 0, hauteur - HAUTEUR, (unsigned)largeur, HAUTEUR, 0, 0, c_fond);
    XStoreName(d, barre, "lexos-barre");
    Atom type = XInternAtom(d, "_NET_WM_WINDOW_TYPE_DOCK", False);
    XChangeProperty(d, barre, XInternAtom(d, "_NET_WM_WINDOW_TYPE", False), XA_ATOM, 32, PropModeReplace,
                    (unsigned char *)&type, 1);
    reserver(d, barre, 0, HAUTEUR);
    XDefineCursor(d, barre, XCreateFontCursor(d, XC_left_ptr));
    XSelectInput(d, barre, ExposureMask | ButtonPressMask | KeyPressMask);
    image = XCreatePixmap(d, barre, (unsigned)largeur, HAUTEUR, (unsigned)DefaultDepth(d, ecran));
    dessin = XftDrawCreate(d, image, visuel, cmap);

    XSetWindowAttributes sa = { 0 };
    sa.override_redirect = True;            /* le menu n'est pas une fenetre a gerer */
    sa.background_pixel = c_fond;
    sa.border_pixel = c_trait;
    sa.event_mask = ExposureMask | ButtonPressMask | PointerMotionMask | LeaveWindowMask;
    menu = XCreateWindow(d, racine, 0, 0, L_MENU, H_LIGNE, 1, CopyFromParent, InputOutput, CopyFromParent,
                         CWOverrideRedirect | CWBackPixel | CWBorderPixel | CWEventMask, &sa);
    XDefineCursor(d, menu, XCreateFontCursor(d, XC_left_ptr));
    dessin_menu = XftDrawCreate(d, menu, visuel, cmap);

    XSelectInput(d, racine, PropertyChangeMask);
    lire_fenetres();
    XMapWindow(d, barre);

    for (;;) {
        int relire = 0, redessiner = 0;
        while (XPending(d)) {
            XEvent e;
            XNextEvent(d, &e);
            switch (e.type) {
            case Expose:
                if (e.xexpose.window == menu) dessiner_menu();
                else redessiner = 1;
                break;
            case PropertyNotify:
                if (e.xproperty.atom == a_liste || e.xproperty.atom == a_active || e.xproperty.atom == a_etat ||
                    e.xproperty.atom == a_nom_net || e.xproperty.atom == a_etat_net || e.xproperty.atom == XA_WM_NAME)
                    relire = 1;
                if (e.xproperty.atom == a_cote || e.xproperty.atom == a_cote_fen) relire = 1;
                if (e.xproperty.atom == a_cote) fermer_menu();      /* il montrait les programmes de l'autre cote */
                break;
            case ButtonPress:
                clic(&e.xbutton);
                break;
            case KeyPress:
                touche(&e.xkey);
                break;
            case MotionNotify:
            case LeaveNotify: {
                int i = e.type == MotionNotify && e.xmotion.window == menu ? e.xmotion.y / H_LIGNE : -1;
                if (menu_ouvert && i != survol && !(recherche && (i < 0 || i >= nb_menu))) { survol = i; dessiner_menu(); }
                break;
            }
            default:
                break;
            }
        }
        if (relire) lire_fenetres();
        if (relire || redessiner) { dessiner(); continue; }    /* lire a pu ranger des evenements : on y retourne */
        /* dormir jusqu'au prochain evenement, ou jusqu'a la prochaine minute */
        XFlush(d);
        struct pollfd p = { ConnectionNumber(d), POLLIN, 0 };
        int reste = 60 - (int)(time(NULL) % 60);
        if (poll(&p, 1, reste * 1000) == 0) dessiner();
    }
}
