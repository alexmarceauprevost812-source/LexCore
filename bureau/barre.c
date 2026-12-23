/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - la barre des taches (lexos-barre), en bas de l'ecran :
 *   - a gauche, le bouton LexOS ouvre le menu des applications ;
 *   - un bouton par fenetre : un clic l'amene devant et lui donne le clavier ; un clic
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
#include <X11/Xft/Xft.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "commun.h"

#define HAUTEUR  32
#define MARGE    4
#define L_LEXOS  84      /* le bouton LexOS */
#define L_HEURE  70      /* la place de l'heure */
#define L_COTE   64      /* le bouton du cote, juste avant l'heure */
#define L_MAX    170     /* un bouton de fenetre, au plus */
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
static XftColor blanc;
static unsigned long c_fond, c_bouton, c_actif, c_reduit, c_trait, c_wine;
static Atom a_liste, a_active, a_etat, a_nom_net, a_etat_net, a_sans_barre, a_cote, a_cote_fen;
static int cote;
static struct fenetre fens[MAX_FEN];
static int nb_fens;
static Window active;
static int menu_ouvert, survol = -1, a_confirmer = -1;
static int au_menu[NB_APPLIS], nb_menu;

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

static int largeur_bouton(void) {
    int place = largeur - L_LEXOS - L_COTE - L_HEURE - 4 * MARGE;
    if (!nb_fens) return L_MAX;
    int l = place / nb_fens;
    return l > L_MAX ? L_MAX : l;
}

static int cote_x(void) { return largeur - L_HEURE - L_COTE; }

static int bouton_x(int i) { return L_LEXOS + 2 * MARGE + i * largeur_bouton(); }

static void ecrire(XftDraw *ou, XftFont *f, int x, int y, int l, int h, const char *texte) {
    if (!f || !ou || l <= 0) return;
    XRectangle zone = { (short)x, (short)y, (unsigned short)l, (unsigned short)h };
    XftDrawSetClipRectangles(ou, 0, 0, &zone, 1);
    XftDrawStringUtf8(ou, &blanc, f, x, y + (h + f->ascent - f->descent) / 2, (const FcChar8 *)texte, (int)strlen(texte));
}

static void dessiner(void) {
    GC gc = DefaultGC(d, ecran);
    XSetForeground(d, gc, c_fond);
    XFillRectangle(d, image, gc, 0, 0, (unsigned)largeur, HAUTEUR);
    XSetForeground(d, gc, c_trait);
    XFillRectangle(d, image, gc, 0, 0, (unsigned)largeur, 1);

    XSetForeground(d, gc, menu_ouvert ? c_actif : c_bouton);
    XFillRectangle(d, image, gc, MARGE, MARGE, L_LEXOS, HAUTEUR - 2 * MARGE);
    ecrire(dessin, grasse, MARGE + 16, MARGE, L_LEXOS - 16, HAUTEUR - 2 * MARGE, "LexOS");

    int l = largeur_bouton() - MARGE;
    for (int i = 0; i < nb_fens && l > 0; i++) {
        int x = bouton_x(i);
        XSetForeground(d, gc, fens[i].w == active ? c_actif : fens[i].reduite ? c_reduit : c_bouton);
        XFillRectangle(d, image, gc, x, MARGE, (unsigned)l, HAUTEUR - 2 * MARGE);
        ecrire(dessin, police, x + 8, MARGE, l - 16, HAUTEUR - 2 * MARGE, fens[i].titre);
    }

    XSetForeground(d, gc, cote == COTE_WINE ? c_wine : c_bouton);
    XFillRectangle(d, image, gc, cote_x(), MARGE, L_COTE, HAUTEUR - 2 * MARGE);
    ecrire(dessin, grasse, cote_x() + 11, MARGE, L_COTE - 11, HAUTEUR - 2 * MARGE, cote == COTE_WINE ? "Wine" : "Linux");

    char heure[16];
    time_t t = time(NULL);
    strftime(heure, sizeof heure, "%H:%M", localtime(&t));
    ecrire(dessin, grasse, largeur - L_HEURE + 10, 0, L_HEURE - 10, HAUTEUR, heure);
    XCopyArea(d, image, barre, gc, 0, 0, (unsigned)largeur, HAUTEUR, 0, 0);
}

static void dessiner_menu(void) {
    GC gc = DefaultGC(d, ecran);
    for (int i = 0; i < nb_menu; i++) {
        XSetForeground(d, gc, i == survol ? c_actif : c_fond);
        XFillRectangle(d, menu, gc, 0, i * H_LIGNE, L_MENU, H_LIGNE);
        ecrire(dessin_menu, police, 16, i * H_LIGNE, L_MENU - 24, H_LIGNE,
               i == a_confirmer ? applis[au_menu[i]].question : applis[au_menu[i]].nom);
        if (i > 0 && applis[au_menu[i - 1]].question && !applis[au_menu[i]].question) {   /* un trait sous l'arret */
            XSetForeground(d, gc, c_trait);
            XFillRectangle(d, menu, gc, 8, i * H_LIGNE, L_MENU - 16, 1);
        }
    }
}

static void fermer_menu(void) {
    if (!menu_ouvert) return;
    menu_ouvert = 0;
    XUngrabPointer(d, CurrentTime);
    XUnmapWindow(d, menu);
    dessiner();
}

static void ouvrir_menu(Time quand) {
    nb_menu = 0;
    for (int i = 0; i < NB_APPLIS; i++)
        if ((applis[i].cote == PARTOUT || applis[i].cote == cote) && access(applis[i].chemin, R_OK) == 0) au_menu[nb_menu++] = i;
    if (!nb_menu) return;
    survol = a_confirmer = -1;
    int h = nb_menu * H_LIGNE;
    XMoveResizeWindow(d, menu, MARGE, hauteur - HAUTEUR - h - 2, L_MENU, (unsigned)h);
    XMapRaised(d, menu);
    /* tous les clics viennent ici : un clic a cote ferme le menu */
    if (XGrabPointer(d, barre, True, ButtonPressMask | PointerMotionMask, GrabModeAsync, GrabModeAsync,
                     None, None, quand) != GrabSuccess) {
        XUnmapWindow(d, menu);
        return;
    }
    menu_ouvert = 1;
    dessiner();
}

/* Deux fork : l'application devient la fille d'init, la barre n'a pas a l'attendre. */
static void lancer(const char *chemin, const char *argument) {
    pid_t p = fork();
    if (p < 0) { perror("lexos-barre : fork"); return; }
    if (p == 0) {
        if (fork() != 0) _exit(0);
        setsid();
        int nul = open("/dev/null", O_RDWR);
        if (nul >= 0) { dup2(nul, 0); dup2(nul, 1); dup2(nul, 2); if (nul > 2) close(nul); }
        execl(chemin, chemin, argument, (char *)NULL);
        _exit(127);
    }
    while (waitpid(p, NULL, 0) < 0 && errno == EINTR) { }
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
        if (e->y < 0 || i >= nb_menu) { fermer_menu(); return; }
        if (applis[au_menu[i]].question && a_confirmer != i) { a_confirmer = i; dessiner_menu(); return; }
        fermer_menu();
        lancer(applis[au_menu[i]].chemin, applis[au_menu[i]].argument);
        return;
    }
    if (menu_ouvert) { fermer_menu(); return; }
    if (e->button != Button1) return;
    if (e->x < MARGE + L_LEXOS) { ouvrir_menu(e->time); return; }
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
    c_fond = couleur(d, "#0b1d33");
    c_bouton = couleur(d, "#24405c");
    c_actif = couleur(d, "#2f6aa3");
    c_reduit = couleur(d, "#152a42");
    c_trait = couleur(d, "#3d5a78");

    Visual *visuel = DefaultVisual(d, ecran);
    Colormap cmap = DefaultColormap(d, ecran);
    police = XftFontOpenName(d, ecran, "DejaVu Sans:pixelsize=13");
    grasse = XftFontOpenName(d, ecran, "DejaVu Sans:bold:pixelsize=14");
    if (!police || !grasse) fprintf(stderr, "lexos-barre : police DejaVu introuvable, barre sans texte\n");
    XftColorAllocName(d, visuel, cmap, "#ffffff", &blanc);

    barre = XCreateSimpleWindow(d, racine, 0, hauteur - HAUTEUR, (unsigned)largeur, HAUTEUR, 0, 0, c_fond);
    XStoreName(d, barre, "lexos-barre");
    Atom type = XInternAtom(d, "_NET_WM_WINDOW_TYPE_DOCK", False);
    XChangeProperty(d, barre, XInternAtom(d, "_NET_WM_WINDOW_TYPE", False), XA_ATOM, 32, PropModeReplace,
                    (unsigned char *)&type, 1);
    XDefineCursor(d, barre, XCreateFontCursor(d, XC_left_ptr));
    XSelectInput(d, barre, ExposureMask | ButtonPressMask);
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
            case MotionNotify:
            case LeaveNotify: {
                int i = e.type == MotionNotify && e.xmotion.window == menu ? e.xmotion.y / H_LIGNE : -1;
                if (menu_ouvert && i != survol) { survol = i; dessiner_menu(); }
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
