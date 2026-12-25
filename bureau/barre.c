/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - la barre des taches (lexos-barre), en bas de l'ecran, noire et orange. Elle n'existe
 * que du cote Wine : du cote Linux, tout est dans le dock et sur le bureau (lexos-ecran).
 *   - au centre, les icones epinglees : le L ouvre le menu Demarrer (un clic droit : les
 *     outils), les bureaux, Rechercher (le meme menu : on y tape), Fichiers (le winefile de
 *     Wine) ; celle que la souris vise bouge (vie.h), et seul son carre est redessine ;
 *   - les bureaux : le cote Wine en a NB_BUREAUX, chacun avec ses fenetres. L'icone ouvre la
 *     vue : un clic sur un bureau y va, un clic sur une fenetre l'amene devant, et on range en
 *     tirant une fenetre d'un bureau a l'autre. Ctrl+Alt+1 a 4 et Ctrl+Alt+fleches changent de
 *     bureau ; avec Maj en plus des fleches, la fenetre vient avec nous ;
 *   - puis un bouton par fenetre du bureau ou l'on est : un clic l'amene devant et lui donne le clavier ; un clic
 *     sur celle qui l'a deja la reduit ; une fenetre reduite revient par son bouton ;
 *   - a gauche, la place de lexos-atelier, une fenetre a lui ;
 *   - a droite, le Wi-Fi, le Bluetooth et le son (pales : pas encore de pilotes), puis la
 *     place de l'heure (lexos-horloge, une fenetre a elle, posee par-dessus).
 * L'apercu : la souris s'arrete sur le bouton d'une fenetre, et sa petite image parait au-dessus.
 * X ne garde pas l'image d'une fenetre cachee : on la photographie quand elle passe devant et quand
 * la souris entre dans la barre, si rien ne la cache ; sinon, on montre la derniere photo.
 * Les bureaux : cette barre ne cache aucune fenetre, c'est le travail de lexos-fenetres.
 *   _LEXOS_BUREAU_WINE, sur la racine : le bureau ou l'on est (0 a N-1). La barre l'ecrit, et
 *     le relit s'il change ; _LEXOS_NB_BUREAUX_WINE, sur la racine : N ;
 *   _LEXOS_BUREAU_WINE, sur une fenetre : son bureau (lexos-fenetres l'ecrit ; sans elle, la
 *     fenetre est partout) ; le meme nom en message a la racine : « mets cette fenetre la ».
 * _NET_CURRENT_DESKTOP n'y est pour rien : il separe les deux mondes.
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
#include <unistd.h>
#include "commun.h"
#include "dessin.h"
#include "applis.h"
#include "taches.h"
#include "vie.h"

#define HAUTEUR  H_BARRE
#define MARGE    4
#define HAUT_B   6       /* un bouton va de la ligne 6... */
#define H_B      28      /* ... a la ligne 33 */
#define NB_BUREAUX 4
#define L_VUE_B  208     /* un bureau, dans la vue : la forme de l'ecran, en petit */
#define H_VUE_B  148
#define MARGE_VUE 14
#define H_NOM    30      /* le nom, sous le bureau */
#define L_VUE    (MARGE_VUE + NB_BUREAUX * (L_VUE_B + MARGE_VUE))
#define H_VUE    (MARGE_VUE + H_VUE_B + H_NOM + 24)
#define PARTOUT_ (-1)    /* une fenetre sans numero de bureau */
#define BIAIS    24      /* les coins coupes du contour */
#define L_DATE   170     /* la place de lexos-horloge */
#define L_ETAT   26      /* une icone (Wi-Fi, Bluetooth, son) */
#define T_ETAT   18
#define NB_ETATS 3
#define L_MAX    150     /* un bouton de fenetre, au plus */
#define L_EPINGLE 38     /* une icone epinglee */
#define T_ICONE  26
#define Y_ICONE  ((HAUTEUR - T_ICONE) / 2 + 1)
#define L_MENU   200
#define H_LIGNE  30

static Display *d;
static int ecran, largeur, hauteur;
static Window racine, barre, menu;
static Pixmap image;            /* on dessine ici, puis on copie : rien ne clignote */
static XftDraw *dessin, *dessin_menu;
static XftFont *police, *grasse, *petite_police;
static XftColor blanc, pale;
static unsigned long c_mini, c_fond, c_bouton, c_actif, c_reduit, c_trait, c_orange;
static int montree;             /* on est du cote Wine */
static struct taches toutes, fens;      /* les fenetres du cote Wine ; celles du bureau ou l'on est */
static struct place { int bureau, x, y, l, h; } places[MAX_FEN];        /* de chaque fenetre de `toutes` */
static int bureau_actif;
static Window vue;                      /* la vue des bureaux */
static Pixmap im_vue, fond_vue;         /* son dessin ; le fond d'ecran en petit */
static XftDraw *dessin_vue;
static int vue_ouverte, carte = -1;     /* carte : le bureau que la souris vise */
static Window prise;                    /* la fenetre que la souris tient, dans la vue */
static int prise_x, prise_y, tiree, vx, vy;
#define L_APERCU 224
#define H_IMAGE  144
#define H_APERCU (H_IMAGE + 44)
#define APERCU_MS 350                   /* la souris s'arrete : on attend un peu */
static Window apercu, sous_souris;      /* sous_souris : la fenetre dont on vise le bouton */
static long depuis;                     /* depuis quand */
static int apercu_ouvert;
static long photo_a;                    /* une fenetre vient de passer devant : l'heure de sa photo */
static XftDraw *dessin_apercu;
static struct cliche { Window w; Pixmap im; long quand; } cliches[MAX_FEN];     /* la derniere photo de chaque fenetre */
static Atom a_bureau;
static int menu_ouvert, survol = -1, a_confirmer = -1;
static int au_menu[NB_APPLIS], nb_menu;
static int recherche;           /* le menu cherche : une ligne de plus en bas, ou l'on tape */
static char cherche[32];
#define FICHIERS WINE "winefile.exe"
enum { E_LEXOS, E_BUREAUX, E_RECHERCHER, E_FICHIERS, NB_EPINGLES };
static const char *const epingles[NB_EPINGLES] = { "lexos", "bureaux", "rechercher", "fichiers" };
static struct icone icones[NB_EPINGLES];
static struct vie vies[NB_EPINGLES];
static int ou_vie[NB_EPINGLES];         /* ou en est le mouvement de chaque icone, en ms */
static int souris_x = -1;               /* la souris sur la barre ; -1 : ailleurs */
static int sans_fichiers;               /* sans Wine : Fichiers est pale et ne bouge pas */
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
#define L_ATELIER 112                   /* la place du bouton de lexos-atelier, tout a gauche */
static int atelier;                     /* il est installe */
#define BLOC_G   (BIAIS + 8 + (atelier ? L_ATELIER : 0))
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

/* Les icones de droite, sur le noir de la barre, une fois pour toutes. */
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
    char chemin[128];
    sans_fichiers = access(FICHIERS, R_OK) != 0;
    for (int i = 0; i < NB_EPINGLES; i++) {
        snprintf(chemin, sizeof chemin, ICONES "%s.pam", epingles[i]);
        icones[i] = lire_icone(chemin, T_ICONE);
        if (!icones[i].rvba) fprintf(stderr, "lexos-barre : %s introuvable\n", chemin);
        lire_vie(&vies[i], epingles[i], T_ICONE);
    }
    for (int i = 0; i < NB_ETATS; i++)          /* pales : LexCore n'a pas encore ces pilotes */
        im_etats[i] = preparer_icone(etats[i], T_ETAT, 110);
}

/* L'icone i, la ou en est son mouvement : son carre, et la place ou elle se souleve. */
static void dessiner_epingle(int i) {
    static unsigned char points[T_ICONE * (T_ICONE + T_ICONE / 9) * 3];
    int saut = vie_saut(T_ICONE);
    struct toile t = { T_ICONE, T_ICONE + saut, points };
    for (int k = 0; k < t.l * t.h; k++) { points[k * 3] = 0x0c; points[k * 3 + 1] = 0x0d; points[k * 3 + 2] = 0x0f; }
    if (icones[i].rvba) poser_vivante(&t, &icones[i], &vies[i], ou_vie[i], 0, saut, 0, t.h, i == E_FICHIERS && sans_fichiers ? 80 : 255);
    envoyer_toile_a(d, &t, image, DefaultGC(d, ecran), epingle_x(i) + (L_EPINGLE - T_ICONE) / 2, Y_ICONE - saut);
}

/* L'icone que la souris vise ; -1 : aucune. */
static int visee(void) {
    if (souris_x < 0 || menu_ouvert || vue_ouverte || !montree) return -1;
    for (int i = 0; i < NB_EPINGLES; i++)
        if (souris_x >= epingle_x(i) && souris_x < epingle_x(i + 1)) return i == E_FICHIERS && sans_fichiers ? -1 : i;
    return -1;
}

/* Reste-t-il une icone en chemin ? */
static int en_chemin(void) {
    int v = visee();
    for (int i = 0; montree && i < NB_EPINGLES; i++) if (ou_vie[i] != (i == v ? vie_duree() : 0)) return 1;
    return 0;
}

/* Un pas de plus pour chaque icone en chemin. */
static void animer(long ms) {
    int v = visee(), saut = vie_saut(T_ICONE);
    for (int i = 0; i < NB_EPINGLES; i++) {
        if (!avancer_vie(&ou_vie[i], i == v, ms)) continue;
        int x = epingle_x(i) + (L_EPINGLE - T_ICONE) / 2;
        dessiner_epingle(i);
        XCopyArea(d, image, barre, DefaultGC(d, ecran), x, Y_ICONE - saut, T_ICONE, (unsigned)(T_ICONE + saut), x, Y_ICONE - saut);
    }
}

/* ---- les bureaux ---- */

static void ecrire_nombre(Window w, Atom prop, unsigned long n) {
    XChangeProperty(d, w, prop, XA_CARDINAL, 32, PropModeReplace, (unsigned char *)&n, 1);
}

static int est_ici(int k) { return places[k].bureau == bureau_actif || places[k].bureau == PARTOUT_; }

/* Lit ou sont les fenetres ; celles du bureau ou l'on est auront un bouton. */
static void lire_bureaux(void) {
    unsigned long v = lire_nombre(d, racine, a_bureau, XA_CARDINAL, 0);
    bureau_actif = v < NB_BUREAUX ? (int)v : 0;
    fens.nb = 0;
    fens.active = toutes.active;
    for (int k = 0; k < toutes.nb; k++) {
        v = lire_nombre(d, toutes.t[k].w, a_bureau, XA_CARDINAL, NB_BUREAUX);
        places[k].bureau = v < NB_BUREAUX ? (int)v : PARTOUT_;
        if (est_ici(k)) fens.t[fens.nb++] = toutes.t[k];
    }
}

/* La place de chaque fenetre a l'ecran, pour la vue. */
static void lire_places(void) {
    for (int k = 0; k < toutes.nb; k++) {
        XWindowAttributes at;
        Window enfant;
        if (!XGetWindowAttributes(d, toutes.t[k].w, &at)) continue;
        places[k].l = at.width;
        places[k].h = at.height;
        XTranslateCoordinates(d, toutes.t[k].w, racine, 0, 0, &places[k].x, &places[k].y, &enfant);
    }
}

/* Change de bureau : on l'ecrit, lexos-fenetres montre les bonnes fenetres. */
static void aller_au_bureau(int n) {
    if (n < 0 || n >= NB_BUREAUX || n == bureau_actif) return;
    ecrire_nombre(racine, a_bureau, (unsigned long)n);
    lire_bureaux();
}

/* Demande a lexos-fenetres de mettre la fenetre au bureau n. */
static void envoyer_au_bureau(Window w, int n) {
    if (w != None && n >= 0 && n < NB_BUREAUX) demander(d, w, "_LEXOS_BUREAU_WINE", n, 0);
}

/* Va au bureau n avec la fenetre qui a le clavier. */
static void emmener(int n) {
    Window w = None;
    if (n < 0 || n >= NB_BUREAUX || n == bureau_actif) return;
    for (int k = 0; k < toutes.nb; k++) if (toutes.t[k].w == toutes.active && est_ici(k)) w = toutes.active;
    envoyer_au_bureau(w, n);
    aller_au_bureau(n);
    if (w != None) demander(d, w, "_NET_ACTIVE_WINDOW", 2, CurrentTime);
}

/* ---- la vue des bureaux ---- */

/* ---- l'apercu d'une fenetre ---- */

static struct cliche *cliche_de(Window w) {
    for (int i = 0; i < MAX_FEN; i++) if (cliches[i].w == w) return &cliches[i];
    return NULL;
}

/* Les photos des fenetres fermees s'en vont. */
static void trier_cliches(void) {
    for (int i = 0; i < MAX_FEN; i++) {
        int la = 0;
        for (int k = 0; k < toutes.nb; k++) la |= toutes.t[k].w == cliches[i].w;
        if (cliches[i].w == None || la) continue;
        XFreePixmap(d, cliches[i].im);
        cliches[i].w = None;
    }
}

static void photographier(Window w, int x, int y, int l, int h) {
    struct cliche *c = cliche_de(w);
    long t = vie_heure();
    if (c && t - c->quand < 2000) return;               /* elle est encore fraiche */
    if (!c) {
        if (!(c = cliche_de(None))) return;
        c->im = XCreatePixmap(d, racine, L_APERCU, H_IMAGE, (unsigned)DefaultDepth(d, ecran));
        c->w = w;
    }
    c->quand = t;
    struct toile g = { l, h, malloc((size_t)l * (size_t)h * 3) }, p = { L_APERCU, H_IMAGE, calloc(L_APERCU * H_IMAGE, 3) };
    Pixmap copie = XCreatePixmap(d, racine, (unsigned)l, (unsigned)h, (unsigned)DefaultDepth(d, ecran));
    GC gc = DefaultGC(d, ecran);
    XSetSubwindowMode(d, gc, IncludeInferiors);
    XCopyArea(d, racine, copie, gc, x, y, (unsigned)l, (unsigned)h, 0, 0);
    XSetSubwindowMode(d, gc, ClipByChildren);
    if (g.rvb && p.rvb && recevoir_toile(d, &g, copie, 0, 0)) {
        int pl = L_APERCU, ph = h * L_APERCU / l;       /* elle entre au complet, a sa forme */
        if (ph > H_IMAGE) { ph = H_IMAGE; pl = l * H_IMAGE / h; }
        if (pl > l) { pl = l; ph = h; }
        if (pl < 1) pl = 1;
        if (ph < 1) ph = 1;
        for (int j = 0; j < ph; j++)
            for (int i = 0; i < pl; i++) {
                int s[3] = { 0, 0, 0 }, n = 0;
                for (int b = j * h / ph; b < (j + 1) * h / ph; b++)
                    for (int a = i * l / pl; a < (i + 1) * l / pl; a++, n++) for (int k = 0; k < 3; k++) s[k] += g.rvb[(b * l + a) * 3 + k];
                for (int k = 0; n && k < 3; k++) p.rvb[((j + (H_IMAGE - ph) / 2) * L_APERCU + i + (L_APERCU - pl) / 2) * 3 + k] = (unsigned char)(s[k] / n);
            }
        envoyer_toile(d, &p, c->im, gc);
    }
    XFreePixmap(d, copie);
    free(g.rvb);
    free(p.rvb);
}

/* Photographie les fenetres de ce bureau qu'on voit au complet. */
static void prendre_cliches(void) {
    Window r, p, *en;
    unsigned n;
    int bas = hauteur - HAUTEUR;
    if (!XQueryTree(d, racine, &r, &p, &en, &n)) return;                            /* du fond vers le dessus */
    for (int k = 0; k < toutes.nb; k++) {
        Window w = toutes.t[k].w, cadre = w, *e2 = NULL, pere;
        unsigned m;
        XWindowAttributes at, au;
        if (toutes.t[k].reduite || !est_ici(k)) continue;
        while (XQueryTree(d, cadre, &r, &pere, &e2, &m)) { if (e2) XFree(e2); if (pere == racine || pere == None) break; cadre = pere; }
        if (!XGetWindowAttributes(d, cadre, &at) || at.map_state != IsViewable) continue;
        int x0 = at.x < 0 ? 0 : at.x, y0 = at.y < 0 ? 0 : at.y, x1 = at.x + at.width, y1 = at.y + at.height, cachee = 0;
        if (x1 > largeur) x1 = largeur;
        if (y1 > bas) y1 = bas;
        if (x1 - x0 < 20 || y1 - y0 < 20) continue;
        for (unsigned i = n; !cachee && i-- > 0 && en[i] != cadre; )
            if (XGetWindowAttributes(d, en[i], &au) && au.map_state == IsViewable && au.class == InputOutput)
                cachee = au.x < x1 && au.x + au.width > x0 && au.y < y1 && au.y + au.height > y0;
        if (!cachee) photographier(w, x0, y0, x1 - x0, y1 - y0);
    }
    if (en) XFree(en);
}

static void fermer_apercu(void) {
    if (apercu_ouvert) XUnmapWindow(d, apercu);
    apercu_ouvert = 0;
}

static void dessiner_apercu(void) {
    const struct cliche *c = cliche_de(sous_souris);
    if (!apercu_ouvert) return;
    XClearWindow(d, apercu);
    if (c && sous_souris != None) XCopyArea(d, c->im, apercu, DefaultGC(d, ecran), 0, 0, L_APERCU, H_IMAGE, 8, 8);
    else ecrire(dessin_apercu, police, &pale, 24, 60, L_APERCU - 16, 30, "Pas encore de photo d'elle.");
    for (int i = 0; i < fens.nb; i++)
        if (fens.t[i].w == sous_souris) ecrire(dessin_apercu, police, fens.t[i].reduite ? &pale : &blanc, 10, H_IMAGE + 12, L_APERCU - 4, 24, fens.t[i].titre);
}

/* Le bouton de fenetre que la souris vise ; None sinon. */
static Window bouton_vise(int *x) {
    if (souris_x < 0 || menu_ouvert || vue_ouverte || panneau || !montree) return None;
    for (int i = 0; i < fens.nb; i++) {
        *x = bouton_x(i);
        if (souris_x >= *x && souris_x < *x + largeur_bouton() - MARGE) return fens.t[i].w;
    }
    return None;
}

/* Ouvre, deplace ou ferme l'apercu ; rend dans combien de temps revenir (-1 : jamais). */
static int suivre_apercu(void) {
    int x = 0;
    Window w = bouton_vise(&x);
    if (w == None) { fermer_apercu(); sous_souris = None; return -1; }
    if (w != sous_souris) {
        sous_souris = w;
        depuis = vie_heure();
        if (!apercu_ouvert) return APERCU_MS;           /* deja ouvert : il suit tout de suite */
    } else if (apercu_ouvert || !depuis) return -1;
    long reste = depuis + APERCU_MS - vie_heure();
    if (!apercu_ouvert && reste > 0) return (int)reste;
    x += (largeur_bouton() - MARGE - L_APERCU - 16) / 2;
    if (x < 4) x = 4;
    if (x > largeur - L_APERCU - 22) x = largeur - L_APERCU - 22;
    XMoveWindow(d, apercu, x, hauteur - HAUTEUR - H_APERCU - 10);
    XMapRaised(d, apercu);
    apercu_ouvert = 1;
    dessiner_apercu();
    return -1;
}

static int carte_x(int n) { return MARGE_VUE + n * (L_VUE_B + MARGE_VUE); }

static int carte_sous(int x, int y) {
    if (y < MARGE_VUE || y >= MARGE_VUE + H_VUE_B + H_NOM) return -1;
    for (int n = 0; n < NB_BUREAUX; n++) if (x >= carte_x(n) && x < carte_x(n) + L_VUE_B) return n;
    return -1;
}

/* La fenetre k est-elle dessinee dans le bureau n ? Pas si elle est reduite. */
static int dessinee(int k, int n) {
    return !toutes.t[k].reduite && (places[k].bureau == n || (places[k].bureau == PARTOUT_ && n == bureau_actif));
}

/* Sa place dans la vue. */
static XRectangle petite_place(int k, int n) {
    int h = hauteur - HAUTEUR, l = places[k].l * L_VUE_B / largeur, hh = places[k].h * H_VUE_B / h;
    XRectangle z = { (short)(carte_x(n) + places[k].x * L_VUE_B / largeur), (short)(MARGE_VUE + places[k].y * H_VUE_B / h),
                     (unsigned short)(l < 34 ? 34 : l), (unsigned short)(hh < 24 ? 24 : hh) };
    return z;
}

/* La fenetre sous la souris : la plus recente d'abord ; None sinon. */
static Window fenetre_sous(int x, int y) {
    int n = carte_sous(x, y);
    if (y >= MARGE_VUE + H_VUE_B) return None;          /* sur le nom du bureau */
    for (int k = toutes.nb - 1; n >= 0 && k >= 0; k--) {
        XRectangle z = petite_place(k, n);
        if (dessinee(k, n) && x >= z.x && x < z.x + z.width && y >= z.y && y < z.y + z.height) return toutes.t[k].w;
    }
    return None;
}

/* Le fond d'ecran, ramene a la taille d'un bureau (moyenne des points). */
static void preparer_fond_vue(void) {
    int h = hauteur - HAUTEUR;
    Pixmap fond = lire_nombre(d, racine, XInternAtom(d, FOND_WINE, False), XA_PIXMAP, None);
    struct toile grand = { largeur, h, malloc((size_t)(largeur * h * 3)) }, petit = { L_VUE_B, H_VUE_B, calloc(1, L_VUE_B * H_VUE_B * 3) };
    if (fond != None && grand.rvb && petit.rvb && recevoir_toile(d, &grand, fond, 0, 0))
        for (int y = 0; y < H_VUE_B; y++)
            for (int x = 0; x < L_VUE_B; x++)
                for (int c = 0; c < 3; c++) {
                    int total = 0, vus = 0;
                    for (int j = y * h / H_VUE_B; j < (y + 1) * h / H_VUE_B; j++)
                        for (int i = x * largeur / L_VUE_B; i < (x + 1) * largeur / L_VUE_B; i++, vus++) total += grand.rvb[(j * largeur + i) * 3 + c];
                    petit.rvb[(y * L_VUE_B + x) * 3 + c] = (unsigned char)(vus ? total * 3 / (vus * 4) : 0);     /* un peu plus sombre */
                }
    if (petit.rvb) envoyer_toile(d, &petit, fond_vue, DefaultGC(d, ecran));
    free(grand.rvb);
    free(petit.rvb);
}

static void dessiner_petite(GC gc, const struct fenetre *f, XRectangle z) {
    XSetForeground(d, gc, c_bouton);
    XFillRectangle(d, im_vue, gc, z.x, z.y, z.width, z.height);
    XSetForeground(d, gc, f->w == toutes.active || f->w == prise ? c_actif : c_mini);
    XFillRectangle(d, im_vue, gc, z.x, z.y, z.width, 15);
    XDrawRectangle(d, im_vue, gc, z.x, z.y, z.width - 1u, z.height - 1u);
    ecrire(dessin_vue, petite_police, &blanc, z.x + 4, z.y, z.width - 8, 15, f->titre);
}

static void dessiner_vue(void) {
    GC gc = DefaultGC(d, ecran);
    if (!vue_ouverte) return;
    XSetForeground(d, gc, c_fond);
    XFillRectangle(d, im_vue, gc, 0, 0, L_VUE, H_VUE);
    for (int n = 0; n < NB_BUREAUX; n++) {
        char nom[32];
        int x = carte_x(n), nb = 0;
        XRectangle dedans = { (short)x, MARGE_VUE, L_VUE_B, H_VUE_B };
        XCopyArea(d, fond_vue, im_vue, gc, 0, 0, L_VUE_B, H_VUE_B, x, MARGE_VUE);
        XSetClipRectangles(d, gc, 0, 0, &dedans, 1, Unsorted);
        for (int k = 0; k < toutes.nb; k++) {
            nb += places[k].bureau == n || (places[k].bureau == PARTOUT_ && n == bureau_actif);
            if (dessinee(k, n) && !(tiree && toutes.t[k].w == prise)) dessiner_petite(gc, &toutes.t[k], petite_place(k, n));
        }
        XSetClipMask(d, gc, None);
        XSetForeground(d, gc, n == bureau_actif || n == carte ? c_orange : c_bouton);
        XDrawRectangle(d, im_vue, gc, x - 1, MARGE_VUE - 1, L_VUE_B + 1, H_VUE_B + 1);
        if (n == bureau_actif) XDrawRectangle(d, im_vue, gc, x - 2, MARGE_VUE - 2, L_VUE_B + 3, H_VUE_B + 3);
        if (nb) snprintf(nom, sizeof nom, "Bureau %d  (%d)", n + 1, nb);
        else snprintf(nom, sizeof nom, "Bureau %d", n + 1);
        ecrire(dessin_vue, police, n == bureau_actif ? &blanc : &pale, x + 2, MARGE_VUE + H_VUE_B + 2, L_VUE_B - 4, H_NOM - 4, nom);
    }
    ecrire(dessin_vue, petite_police, &pale, MARGE_VUE, H_VUE - 26, L_VUE - 2 * MARGE_VUE, 18,
           "Tire une fenêtre d'un bureau à l'autre pour la ranger. Ctrl+Alt+1 à 4 : aller à un bureau.");
    for (int k = 0; tiree && k < toutes.nb; k++) {      /* celle qu'on tire suit la souris */
        if (toutes.t[k].w != prise) continue;
        XRectangle z = petite_place(k, places[k].bureau == PARTOUT_ ? bureau_actif : places[k].bureau);
        z.x = (short)(z.x + vx - prise_x);
        z.y = (short)(z.y + vy - prise_y);
        dessiner_petite(gc, &toutes.t[k], z);
    }
    XCopyArea(d, im_vue, vue, gc, 0, 0, L_VUE, H_VUE, 0, 0);
}

static void fermer_vue(void) {
    if (!vue_ouverte) return;
    vue_ouverte = tiree = 0;
    prise = None;
    carte = -1;
    XUngrabPointer(d, CurrentTime);
    XUnmapWindow(d, vue);
}

static void ouvrir_vue(Time quand) {
    lire_places();
    preparer_fond_vue();
    XMapRaised(d, vue);
    /* tous les clics viennent ici : un clic a cote ferme la vue */
    if (XGrabPointer(d, barre, True, ButtonPressMask | ButtonReleaseMask | PointerMotionMask, GrabModeAsync, GrabModeAsync,
                     None, None, quand) != GrabSuccess) { XUnmapWindow(d, vue); return; }
    vue_ouverte = 1;
    carte = -1;
}

static void dessiner(void) {
    GC gc = DefaultGC(d, ecran);
    int x0 = bloc_x(), x1 = x0 + bloc_largeur(), droite = cote_x() - 8, bas = HAUTEUR - 3;
    XSetForeground(d, gc, c_fond);
    XFillRectangle(d, image, gc, 0, 0, (unsigned)largeur, HAUTEUR);

    /* le lisere du haut, puis un seul trait : le bloc du centre, l'heure, aux coins en biais */
    XSetForeground(d, gc, c_orange);
    XFillRectangle(d, image, gc, 0, 0, (unsigned)largeur, 1);
    XPoint trait[] = { { 0, (short)bas }, { (short)(x0 - BIAIS), (short)bas }, { (short)x0, 3 },
                       { (short)x1, 3 }, { (short)(x1 + BIAIS), (short)bas }, { (short)(droite - BIAIS), (short)bas }, { (short)droite, 3 },
                       { (short)largeur, 3 } };
    XDrawLines(d, image, gc, trait, (int)(sizeof trait / sizeof *trait), CoordModeOrigin);

    if (vue_ouverte) XFillRectangle(d, image, gc, epingle_x(E_BUREAUX) + 8, HAUTEUR - 6, L_EPINGLE - 16, 2);
    if ((menu_ouvert && !recherche) || panneau == MENU || panneau == OUTILS)        /* le L, souligne : son menu est ouvert */
        XFillRectangle(d, image, gc, epingle_x(E_LEXOS) + 8, HAUTEUR - 6, L_EPINGLE - 16, 2);
    for (int i = 0; i < NB_EPINGLES; i++) {
        dessiner_epingle(i);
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

    for (int i = 0; i < NB_ETATS; i++)
        XCopyArea(d, im_etats[i], image, gc, 0, 0, T_ETAT, T_ETAT, cote_x() + i * L_ETAT + (L_ETAT - T_ETAT) / 2, (HAUTEUR - T_ETAT) / 2 + 1);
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
    fermer_apercu();
    depuis = 0;                         /* il ne revient pas avant que la souris change de bouton */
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
        if (i == E_BUREAUX) { ouvrir_vue(e->time); dessiner(); dessiner_vue(); return; }
        if (i == E_FICHIERS) { if (access(FICHIERS, R_OK) == 0) lancer("exec " FICHIERS); }
        else if (demander_menu(d, MENU, e->time)) return;           /* on y tape aussi pour chercher */
        else ouvrir_menu((largeur - L_MENU) / 2, i == E_RECHERCHER, e->time);
        return;
    }
    if (e->x >= cote_x()) { demander_menu(d, ETATS, e->time); return; }
    for (int i = 0; i < fens.nb; i++) {
        int x = bouton_x(i);
        if (e->x < x || e->x >= x + largeur_bouton() - MARGE) continue;
        clic_tache(d, &fens, i, e->time);
        return;
    }
}

/* La souris, dans la vue ouverte. Elle prend une fenetre quand le bouton s'enfonce ; quand il se
 * releve, si elle a bouge, la fenetre va au bureau vise ; sinon, c'etait un clic. */
static void clic_vue(XButtonEvent *e) {
    if (e->window != vue) { fermer_vue(); dessiner(); return; }
    if (e->button != Button1) return;
    prise = fenetre_sous(e->x, e->y);
    prise_x = vx = e->x;
    prise_y = vy = e->y;
    tiree = 0;
}

static void lacher(XButtonEvent *e) {
    int n = carte_sous(e->x, e->y);
    Window w = prise;
    if (!vue_ouverte || e->button != Button1 || e->window != vue) { prise = None; tiree = 0; dessiner_vue(); return; }
    if (tiree) {
        prise = None;
        tiree = 0;
        envoyer_au_bureau(w, n);
    } else if (n >= 0) {
        fermer_vue();
        aller_au_bureau(n);
        if (w != None) demander(d, w, "_NET_ACTIVE_WINDOW", 2, (long)e->time);
    }
    dessiner();
    dessiner_vue();
}

static void bouger_vue(int x, int y) {
    int n = carte_sous(x, y);
    vx = x;
    vy = y;
    if (prise && !tiree && (abs(x - prise_x) > 5 || abs(y - prise_y) > 5)) tiree = 1;
    if (tiree || n != carte) { carte = n; dessiner_vue(); }
}

/* Ctrl+Alt+1 a 4, et Ctrl+Alt+fleches : a nous, du cote Wine seulement. */
static const KeySym touches[] = { XK_1, XK_2, XK_3, XK_4, XK_Left, XK_Right };
static void prendre_touches(int oui) {
    static const unsigned verrous[] = { 0, LockMask, Mod2Mask, LockMask | Mod2Mask };
    for (unsigned k = 0; k < sizeof touches / sizeof *touches; k++) {
        KeyCode c = XKeysymToKeycode(d, touches[k]);
        for (int i = 0; c && i < 4; i++)
            for (unsigned maj = 0; maj <= (k > 3 ? ShiftMask : 0); maj += ShiftMask) {
                unsigned m = ControlMask | Mod1Mask | verrous[i] | maj;
                if (oui) XGrabKey(d, c, m, racine, False, GrabModeAsync, GrabModeAsync);
                else XUngrabKey(d, c, m, racine);
            }
    }
}

static void raccourci(XKeyEvent *e) {
    KeySym k = XLookupKeysym(e, 0);
    int vers = bureau_actif;
    for (int i = 0; i < NB_BUREAUX; i++) if (e->keycode == XKeysymToKeycode(d, touches[i])) vers = i;
    if (k == XK_Left) vers--;
    if (k == XK_Right) vers++;
    if (e->state & ShiftMask) emmener(vers);
    else aller_au_bureau(vers);
    dessiner();
    dessiner_vue();
}

/* Les fenetres du cote Wine ; et la barre se montre ou se cache quand on change de cote. */
static void suivre(void) {
    int ici = lire_cote_actif(d) == COTE_WINE;
    lire_taches(d, COTE_WINE, &toutes);
    lire_bureaux();
    lire_places();
    trier_cliches();
    static Window devant;
    if (toutes.active != devant) { devant = toutes.active; photo_a = vie_heure() + 500; }
    if (ici == montree) return;
    montree = ici;
    prendre_touches(ici);
    if (!ici) fermer_vue();
    if (ici) XMapWindow(d, barre);
    else { fermer_menu(); XUnmapWindow(d, barre); souris_x = -1; memset(ou_vie, 0, sizeof ou_vie); }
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
    atelier = access("/usr/bin/lexos-atelier", X_OK) == 0;
    a_bureau = XInternAtom(d, "_LEXOS_BUREAU_WINE", False);
    ecrire_nombre(racine, XInternAtom(d, "_LEXOS_NB_BUREAUX_WINE", False), NB_BUREAUX);
    if (lire_nombre(d, racine, a_bureau, XA_CARDINAL, NB_BUREAUX) >= NB_BUREAUX) ecrire_nombre(racine, a_bureau, 0);
    c_fond = couleur(d, "#0c0d0f");
    c_bouton = couleur(d, "#26282d");
    c_mini = couleur(d, "#6b7078");
    c_actif = couleur(d, "#b84a00");
    c_reduit = couleur(d, "#17181b");
    c_trait = couleur(d, "#5a3a22");
    c_orange = couleur(d, "#ff6a00");

    Visual *visuel = DefaultVisual(d, ecran);
    Colormap cmap = DefaultColormap(d, ecran);
    police = XftFontOpenName(d, ecran, "DejaVu Sans:pixelsize=13");
    grasse = XftFontOpenName(d, ecran, "DejaVu Sans:bold:pixelsize=14");
    petite_police = XftFontOpenName(d, ecran, "DejaVu Sans:pixelsize=11");
    if (!police || !grasse || !petite_police) fprintf(stderr, "lexos-barre : police DejaVu introuvable, barre sans texte\n");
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
    XSelectInput(d, barre, ExposureMask | ButtonPressMask | KeyPressMask | PointerMotionMask | EnterWindowMask | LeaveWindowMask);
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

    sa.event_mask = ExposureMask | ButtonPressMask | ButtonReleaseMask | PointerMotionMask;
    sa.border_pixel = c_orange;
    vue = XCreateWindow(d, racine, (largeur - L_VUE) / 2 - 1, hauteur - HAUTEUR - H_VUE - 10, L_VUE, H_VUE, 1, CopyFromParent, InputOutput,
                        CopyFromParent, CWOverrideRedirect | CWBackPixel | CWBorderPixel | CWEventMask, &sa);
    XStoreName(d, vue, "lexos-bureaux");
    XDefineCursor(d, vue, XCreateFontCursor(d, XC_left_ptr));
    im_vue = XCreatePixmap(d, vue, L_VUE, H_VUE, (unsigned)DefaultDepth(d, ecran));
    fond_vue = XCreatePixmap(d, vue, L_VUE_B, H_VUE_B, (unsigned)DefaultDepth(d, ecran));
    dessin_vue = XftDrawCreate(d, im_vue, visuel, cmap);
    sa.event_mask = ExposureMask;
    apercu = XCreateWindow(d, racine, 0, 0, L_APERCU + 16, H_APERCU, 1, CopyFromParent, InputOutput, CopyFromParent,
                           CWOverrideRedirect | CWBackPixel | CWBorderPixel | CWEventMask, &sa);
    XStoreName(d, apercu, "lexos-apercu");
    dessin_apercu = XftDrawCreate(d, apercu, visuel, cmap);

    XSelectInput(d, racine, PropertyChangeMask);
    suivre();

    long image_ms = 0;                      /* l'heure de la derniere image ; 0 : rien ne bougeait */
    for (;;) {
        int relire = 0, redessiner = 0;
        while (XPending(d)) {
            XEvent e;
            XNextEvent(d, &e);
            switch (e.type) {
            case Expose:
                if (e.xexpose.window == menu) dessiner_menu();
                else if (e.xexpose.window == vue) dessiner_vue();
                else if (e.xexpose.window == apercu) dessiner_apercu();
                else redessiner = 1;
                break;
            case PropertyNotify:
                relire |= change_taches(d, &e.xproperty) || e.xproperty.atom == a_bureau;
                if (e.xproperty.atom == a_ouvert) { panneau = (int)lire_nombre(d, racine, a_ouvert, XA_CARDINAL, 0); redessiner = 1; }
                break;
            case ButtonPress:
                if (vue_ouverte) clic_vue(&e.xbutton);
                else clic(&e.xbutton);
                break;
            case ButtonRelease:
                if (vue_ouverte) lacher(&e.xbutton);
                break;
            case KeyPress:
                if (e.xkey.window == racine) raccourci(&e.xkey);
                else touche(&e.xkey);
                break;
            case EnterNotify:
                if (e.xcrossing.window != barre) break;
                souris_x = e.xcrossing.x;
                if (!menu_ouvert && !vue_ouverte && !panneau) prendre_cliches();
                break;
            case MotionNotify:
            case LeaveNotify: {
                if (vue_ouverte && e.type == MotionNotify) {
                    while (XCheckTypedWindowEvent(d, e.xany.window, MotionNotify, &e)) { }      /* la derniere place seulement */
                    if (e.xmotion.window == vue) bouger_vue(e.xmotion.x, e.xmotion.y);
                }
                if (e.xany.window == barre) souris_x = e.type == MotionNotify && e.xmotion.y >= 0 && e.xmotion.y < HAUTEUR ? e.xmotion.x : -1;
                int i = e.type == MotionNotify && e.xmotion.window == menu ? e.xmotion.y / H_LIGNE : -1;
                if (menu_ouvert && i != survol && !(recherche && (i < 0 || i >= nb_menu))) { survol = i; dessiner_menu(); }
                break;
            }
            default:
                break;
            }
        }
        if (relire) suivre();
        if (relire || redessiner) { dessiner(); if (relire) { dessiner_vue(); dessiner_apercu(); } continue; }    /* lire a pu ranger des evenements : on y retourne */
        int bouge = en_chemin();
        if (bouge) {
            long t = vie_heure(), ms = image_ms ? t - image_ms : VIE_MS;     /* au repos, le temps ne compte pas */
            if (ms >= VIE_MS) { animer(ms); image_ms = t; bouge = en_chemin(); }
        }
        if (!bouge) image_ms = 0;
        if (photo_a && vie_heure() >= photo_a) { photo_a = 0; if (montree) prendre_cliches(); }
        int attendre = suivre_apercu();
        if (photo_a && (attendre < 0 || attendre > photo_a - vie_heure())) attendre = photo_a > vie_heure() ? (int)(photo_a - vie_heure()) : 0;
        if (bouge && (attendre < 0 || attendre > VIE_MS)) attendre = VIE_MS;
        XFlush(d);
        if (XEventsQueued(d, QueuedAlready)) continue;
        struct pollfd p = { ConnectionNumber(d), POLLIN, 0 };
        poll(&p, 1, attendre);
    }
}
