/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - la barre des taches (lexos-barre), en bas de l'ecran, noire et orange. Elle n'existe
 * que du cote Wine : du cote Linux, tout est dans le dock et sur le bureau (lexos-ecran).
 *   - au centre, les icones epinglees : le L ouvre le menu Demarrer (un clic droit : les
 *     outils), Rechercher ouvre le meme (on y tape), Fichiers (le winefile de Wine) ;
 *   - puis un bouton par fenetre : un clic l'amene devant et lui donne le clavier ; un clic
 *     sur celle qui l'a deja la reduit ; une fenetre reduite revient par son bouton ;
 *   - a droite, le Wi-Fi, le Bluetooth et le son (pales : pas encore de pilotes), la date et
 *     l'heure (heure locale : la variable TZ, posee par lexos-bureau).
 * Les menus et les panneaux sont ceux de lexos-menu ; s'il ne tourne pas, le menu simple
 * d'ici le remplace. Ctrl+Alt+L, ou Ctrl+Alt+W, passe du cote Linux.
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
#include "applis.h"
#include "taches.h"

#define HAUTEUR  H_BARRE
#define MARGE    4
#define HAUT_B   6       /* un bouton va de la ligne 6... */
#define H_B      28      /* ... a la ligne 33 */
#define BIAIS    24      /* les coins coupes du contour */
#define L_DATE   170     /* la date et l'heure */
#define L_ETAT   26      /* une icone (Wi-Fi, Bluetooth, son) */
#define T_ETAT   18
#define NB_ETATS 3
#define L_MAX    150     /* un bouton de fenetre, au plus */
#define L_EPINGLE 38     /* une icone epinglee */
#define T_ICONE  22
#define L_MENU   200
#define H_LIGNE  30

static Display *d;
static int ecran, largeur, hauteur;
static Window racine, barre, menu;
static Pixmap image;            /* on dessine ici, puis on copie : rien ne clignote */
static XftDraw *dessin, *dessin_menu;
static XftFont *police, *grasse;
static XftColor blanc, pale;
static unsigned long c_fond, c_bouton, c_actif, c_reduit, c_trait, c_orange;
static int montree;             /* on est du cote Wine */
static struct taches fens;
static int menu_ouvert, survol = -1, a_confirmer = -1;
static int au_menu[NB_APPLIS], nb_menu;
static int recherche;           /* le menu cherche : une ligne de plus en bas, ou l'on tape */
static char cherche[32];
#define FICHIERS WINE "winefile.exe"
enum { E_LEXOS, E_RECHERCHER, E_FICHIERS, NB_EPINGLES };
static const char *const epingles[NB_EPINGLES] = { "lexos", "rechercher", "fichiers" };
static Pixmap im_epingles[NB_EPINGLES];
static const char *const etats[NB_ETATS] = { "wifi", "bluetooth", "volume" };
static Pixmap im_etats[NB_ETATS];
static Atom a_ouvert;           /* le panneau de lexos-menu qui est ouvert */
static int panneau;

static int erreur(Display *dd, XErrorEvent *e) {
    (void)dd; (void)e;          /* une fenetre peut disparaitre a tout moment : on continue */
    return 0;
}

/* le debut de ce qu'il y a a droite */
static int cote_x(void) { return largeur - L_DATE - NB_ETATS * L_ETAT - 6; }

/* Le bloc du centre : les epingles, puis les fenetres. Il est au milieu de l'ecran tant qu'il y tient. */
#define BLOC_G   (BIAIS + 8)
static int bloc_droite(void) { return cote_x() - 8 - 2 * BIAIS; }       /* le plus loin qu'il peut aller */

static int largeur_bouton(void) {
    int place = bloc_droite() - BLOC_G - 20 - NB_EPINGLES * L_EPINGLE;
    if (!fens.nb) return L_MAX;
    int l = place / fens.nb;
    return l > L_MAX ? L_MAX : l;
}

static int bloc_largeur(void) { return 20 + NB_EPINGLES * L_EPINGLE + fens.nb * largeur_bouton(); }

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
static Pixmap preparer_icone(const char *nom, int taille, int force) {
    char chemin[128];
    unsigned char points[T_ICONE * T_ICONE * 3];
    struct toile t = { taille, taille, points };
    for (int k = 0; k < taille * taille; k++) { points[k * 3] = 0x0c; points[k * 3 + 1] = 0x0d; points[k * 3 + 2] = 0x0f; }
    snprintf(chemin, sizeof chemin, ICONES "%s.pam", nom);
    struct icone ic = lire_icone(chemin, taille);
    if (!ic.rvba) fprintf(stderr, "lexos-barre : %s introuvable\n", chemin);
    poser_icone(&t, &ic, 0, 0, 0, taille, force);
    free(ic.rvba);
    Pixmap im = XCreatePixmap(d, racine, (unsigned)taille, (unsigned)taille, (unsigned)DefaultDepth(d, ecran));
    envoyer_toile(d, &t, im, DefaultGC(d, ecran));
    return im;
}

static void preparer_icones(void) {
    for (int i = 0; i < NB_EPINGLES; i++)       /* sans Wine : pale */
        im_epingles[i] = preparer_icone(epingles[i], T_ICONE, i == E_FICHIERS && access(FICHIERS, R_OK) != 0 ? 80 : 255);
    for (int i = 0; i < NB_ETATS; i++)          /* pales : LexCore n'a pas encore ces pilotes */
        im_etats[i] = preparer_icone(etats[i], T_ETAT, 110);
}

static void dessiner(void) {
    GC gc = DefaultGC(d, ecran);
    int y = (HAUTEUR - T_ICONE) / 2 + 1, x0 = bloc_x(), x1 = x0 + bloc_largeur(), droite = cote_x() - 8, bas = HAUTEUR - 3;
    XSetForeground(d, gc, c_fond);
    XFillRectangle(d, image, gc, 0, 0, (unsigned)largeur, HAUTEUR);

    /* le lisere du haut, puis un seul trait : le bloc du centre, l'heure, aux coins en biais */
    XSetForeground(d, gc, c_orange);
    XFillRectangle(d, image, gc, 0, 0, (unsigned)largeur, 1);
    XPoint trait[] = { { 0, (short)bas }, { (short)(x0 - BIAIS), (short)bas }, { (short)x0, 3 },
                       { (short)x1, 3 }, { (short)(x1 + BIAIS), (short)bas }, { (short)(droite - BIAIS), (short)bas }, { (short)droite, 3 },
                       { (short)largeur, 3 } };
    XDrawLines(d, image, gc, trait, (int)(sizeof trait / sizeof *trait), CoordModeOrigin);

    if ((menu_ouvert && !recherche) || panneau == MENU || panneau == OUTILS)        /* le L, souligne : son menu est ouvert */
        XFillRectangle(d, image, gc, epingle_x(E_LEXOS) + 8, HAUTEUR - 6, L_EPINGLE - 16, 2);
    for (int i = 0; i < NB_EPINGLES; i++) {
        XCopyArea(d, im_epingles[i], image, gc, 0, 0, T_ICONE, T_ICONE, epingle_x(i) + (L_EPINGLE - T_ICONE) / 2, y);
        if (i > 0) separateur(gc, epingle_x(i));
    }
    if (fens.nb) separateur(gc, epingle_x(NB_EPINGLES));

    int l = largeur_bouton() - MARGE;
    for (int i = 0; i < fens.nb && l > 0; i++) {
        int x = bouton_x(i);
        XSetForeground(d, gc, fens.t[i].w == fens.active ? c_actif : fens.t[i].reduite ? c_reduit : c_bouton);
        XFillRectangle(d, image, gc, x, HAUT_B, (unsigned)l, H_B);
        ecrire(dessin, police, fens.t[i].reduite ? &pale : &blanc, x + 8, HAUT_B, l - 16, H_B, fens.t[i].titre);
    }

    char heure[48];                             /* "jeu. 24 déc.  00:50" */
    time_t t = time(NULL);
    struct tm *m = localtime(&t);
    static const char *const jours[] = { "dim.", "lun.", "mar.", "mer.", "jeu.", "ven.", "sam." };
    static const char *const les_mois[] = { "janv.", "févr.", "mars", "avr.", "mai", "juin", "juill.", "août", "sept.", "oct.", "nov.", "déc." };
    for (int i = 0; i < NB_ETATS; i++)
        XCopyArea(d, im_etats[i], image, gc, 0, 0, T_ETAT, T_ETAT, cote_x() + i * L_ETAT + (L_ETAT - T_ETAT) / 2, (HAUTEUR - T_ETAT) / 2 + 1);
    separateur(gc, largeur - L_DATE);
    snprintf(heure, sizeof heure, "%s %d %s  %02d:%02d", jours[m->tm_wday], m->tm_mday, les_mois[m->tm_mon], m->tm_hour, m->tm_min);
    ecrire(dessin, grasse, &blanc, largeur - L_DATE + 10, HAUT_B, L_DATE - 12, H_B, heure);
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

static void remplir_menu(void) {
    char nom[64], bout[64];
    nb_menu = 0;
    simplifier(cherche, bout, sizeof bout);
    for (int i = 0; i < NB_APPLIS; i++) {
        simplifier(applis[i].nom, nom, sizeof nom);
        if (recherche ? strstr(nom, bout) == NULL : applis[i].cote != PARTOUT && applis[i].cote != COTE_WINE) continue;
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
    if (k == XK_Escape) { fermer_menu(); return; }
    if (k == XK_Return || k == XK_KP_Enter) { if (survol >= 0 && survol < nb_menu) choisir(survol); return; }
    if (!taper(cherche, sizeof cherche, k, lettres, n, e->state)) return;
    remplir_menu();
    placer_menu(-1);
    dessiner_menu();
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
    if (e->button == Button3 && e->x >= epingle_x(E_LEXOS) && e->x < epingle_x(E_LEXOS + 1)) {
        demander_menu(d, OUTILS, e->time);
        return;
    }
    if (e->button != Button1) return;
    for (int i = 0; i < NB_EPINGLES; i++) {
        if (e->x < epingle_x(i) || e->x >= epingle_x(i + 1)) continue;
        if (i == E_FICHIERS) { if (access(FICHIERS, R_OK) == 0) lancer("exec " FICHIERS); }
        else if (demander_menu(d, MENU, e->time)) return;           /* on y tape aussi pour chercher */
        else ouvrir_menu((largeur - L_MENU) / 2, i == E_RECHERCHER, e->time);
        return;
    }
    if (e->x >= cote_x()) { demander_menu(d, e->x >= largeur - L_DATE ? HEURE : ETATS, e->time); return; }
    for (int i = 0; i < fens.nb; i++) {
        int x = bouton_x(i);
        if (e->x < x || e->x >= x + largeur_bouton() - MARGE) continue;
        clic_tache(d, &fens, i, e->time);
        return;
    }
}

/* Les fenetres du cote Wine ; et la barre se montre ou se cache quand on change de cote. */
static void suivre(void) {
    int ici = lire_cote_actif(d) == COTE_WINE;
    lire_taches(d, COTE_WINE, &fens);
    if (ici == montree) return;
    montree = ici;
    if (ici) XMapWindow(d, barre);
    else { fermer_menu(); XUnmapWindow(d, barre); }
}

int main(void) {
    d = XOpenDisplay(NULL);
    if (!d) { fprintf(stderr, "lexos-barre : pas de serveur X (DISPLAY ?)\n"); return 1; }
    XSetErrorHandler(erreur);
    ecran = DefaultScreen(d);
    racine = RootWindow(d, ecran);
    largeur = DisplayWidth(d, ecran);
    hauteur = DisplayHeight(d, ecran);
    a_ouvert = XInternAtom(d, "_LEXOS_MENU_OUVERT", False);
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
    suivre();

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
                relire |= change_taches(d, &e.xproperty);
                if (e.xproperty.atom == a_ouvert) { panneau = (int)lire_nombre(d, racine, a_ouvert, XA_CARDINAL, 0); redessiner = 1; }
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
        if (relire) suivre();
        if (relire || redessiner) { dessiner(); continue; }    /* lire a pu ranger des evenements : on y retourne */
        /* dormir jusqu'au prochain evenement, ou jusqu'a la prochaine minute */
        XFlush(d);
        struct pollfd p = { ConnectionNumber(d), POLLIN, 0 };
        int reste = 60 - (int)(time(NULL) % 60);
        if (poll(&p, 1, montree ? reste * 1000 : -1) == 0) dessiner();
    }
}
