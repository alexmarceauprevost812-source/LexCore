/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - les favoris du cote Wine (lexos-favoris), comme sur l'accueil d'OnionNav, mais a
 * droite : des ronds caches aux deux tiers au bord de l'ecran. Quand la souris approche, ils
 * sortent l'un apres l'autre ; celui qu'on vise montre son nom, et son icone bouge (vie.h).
 *   - un clic lance l'application ; un clic droit l'enleve des favoris ;
 *   - un point vert : elle est ouverte (du cote de l'ecran : il se voit meme rentre) ;
 *   - le rond "+" ouvre le menu pour en ajouter une (lexos-menu) ;
 *   - la roulette fait defiler, un favori par cran, quand il y en a plus de 5.
 * Ils viennent de /etc/lexos/dock-wine.conf (nom | icone | commande), relu tout seul.
 * La fenetre a la forme des ronds (extension XShape) : on voit et on clique entre eux.
 * Du cote Linux, il n'y a que lexos-dock-linux. Rien ne bouge quand la souris est ailleurs.
 * Usage : lexos-favoris [dock-wine.conf] */
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/cursorfont.h>
#include <X11/extensions/shape.h>
#include <X11/Xft/Xft.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "commun.h"
#include "dessin.h"
#include "conf.h"
#include "vie.h"

#define ROND     54
#define ICONE    38
#define PAS      66      /* d'un rond au suivant */
#define VUS      5
#define SORTI    14      /* sorti : a tant du bord */
#define CACHE    (-35)   /* cache : les deux tiers hors de l'ecran */
#define LARGEUR  (ROND + SORTI + 6)
#define MARGE    8
#define DUREE    260     /* la sortie d'un rond, en ms */
#define DECALAGE 35      /* entre deux ronds */
#define ATTENTE  350     /* la souris partie depuis tant : ils rentrent */
#define IMAGE_MS 25
#define RELIRE_MS 2000

static Display *d;
static int ecran, largeur, hauteur;
static Window racine, fen, bulle;
static Atom a_cote, a_liste, a_fond;
static XftFont *police, *grasse;
static XftColor blanc, orange;
static const char *fichier = "/etc/lexos/dock-wine.conf";
static struct liste favoris;
static char *contenu;
static struct icone icones[MAX_APPLIS];
static struct vie vies[MAX_APPLIS];
static int ou_vie[MAX_APPLIS];         /* ou en est le mouvement de chaque icone, en ms */
static long image_ms;                  /* la derniere image */
static int vivantes;                   /* une icone bougeait a la derniere image */
static int ouverts[MAX_APPLIS];
static int h_fen, montree;              /* sa hauteur ; montree : du cote Wine */
static int pos, vise;                   /* le defilement, en points */
static int dehors, survol = -1, dedans, souris_x, souris_y;
static long depart_ms, partie_ms;       /* le debut du mouvement ; quand la souris est partie */
static int positions[VUS + 1];          /* ou est chaque rond (CACHE a SORTI) */
static int debuts[VUS + 1];
static struct toile fond_, toile;
static Pixmap image;
static XftDraw *dessin, *dessin_bulle;

static int erreur(Display *dd, XErrorEvent *e) { (void)dd; (void)e; return 0; }

static long maintenant(void) { return vie_heure(); }

static int nb_ronds(void) { return favoris.nb + 1; }            /* le dernier est le "+" */
static int nb_vus(void) { return nb_ronds() < VUS ? nb_ronds() : VUS; }
static int fin(void) { return (nb_ronds() - nb_vus()) * PAS; }

static char *lire_texte(void) {
    char *t = calloc(1, 32768);
    FILE *f = t ? fopen(fichier, "rb") : NULL;
    if (f) { if (fread(t, 1, 32767, f) == 0) t[0] = 0; fclose(f); }
    return t;
}

/* Wine, et nos xterm deguises, donnent a leurs fenetres le nom du programme : on le cherche
 * dans la commande, mot pour mot ("notepad.exe" dans ".../notepad.exe"). */
static int contient(const char *commande, const char *nom) {
    size_t n = strlen(nom);
    for (const char *p = commande; n && (p = strstr(p, nom)); p++)
        if ((p == commande || p[-1] == '/' || p[-1] == ' ') && (!p[n] || p[n] == ' ')) return 1;
    return 0;
}

static int lire_ouverts(void) {         /* 1 si un point vert change */
    Atom type; int format, change = 0; unsigned long n, reste; unsigned char *v = NULL;
    int avant[MAX_APPLIS];
    memcpy(avant, ouverts, sizeof avant);
    memset(ouverts, 0, sizeof ouverts);
    if (XGetWindowProperty(d, racine, a_liste, 0, 1024, False, XA_WINDOW, &type, &format, &n, &reste, &v) == Success && v && format == 32)
        for (unsigned long i = 0; i < n; i++) {
            XClassHint h = { NULL, NULL };
            if (!XGetClassHint(d, ((Window *)v)[i], &h)) continue;
            for (int k = 0; h.res_name && k < favoris.nb; k++) if (contient(favoris.a[k].commande, h.res_name)) ouverts[k] = 1;
            if (h.res_name) XFree(h.res_name);
            if (h.res_class) XFree(h.res_class);
        }
    if (v) XFree(v);
    for (int k = 0; k < favoris.nb; k++) change |= avant[k] != ouverts[k];
    return change;
}

static int y_rond(int k) { return MARGE + k * PAS - pos; }
static int x_rond(int k) {              /* k : le numero du favori ; sa place parmi ceux qu'on voit */
    int r = k - pos / PAS;
    if (r < 0) r = 0;
    if (r > VUS) r = VUS;
    return LARGEUR - ROND - positions[r];
}

static void pastille(int cx, int cy, int r, int rouge, int vert, int bleu) {
    for (int y = -r; y <= r; y++)
        for (int x = -r; x <= r; x++)
            if (cx + x >= 0 && cx + x < LARGEUR && cy + y >= 0 && cy + y < h_fen)
                melanger(toile.rvb + ((cy + y) * LARGEUR + cx + x) * 3, rouge, vert, bleu, dans_arrondi(x + r, y + r, 2 * r + 1, 2 * r + 1, r));
}

static void dessiner(void) {
    if (!montree || !toile.rvb) return;
    GC gc = DefaultGC(d, ecran);
    Pixmap forme = XCreatePixmap(d, fen, LARGEUR, (unsigned)h_fen, 1);
    GC gf = XCreateGC(d, forme, 0, NULL);
    XSetForeground(d, gf, 0);
    XFillRectangle(d, forme, gf, 0, 0, LARGEUR, (unsigned)h_fen);
    XSetForeground(d, gf, 1);
    memcpy(toile.rvb, fond_.rvb, (size_t)LARGEUR * (size_t)h_fen * 3);
    for (int k = 0; k < nb_ronds(); k++) {
        int x = x_rond(k), y = y_rond(k), plus = k == favoris.nb, r = ROND / 2;
        if (y + ROND < 0 || y >= h_fen) continue;
        int absente = !plus && favoris.a[k].absente, gros = k == survol && dehors ? 2 : 0;
        XFillArc(d, forme, gf, x - gros, y - gros, ROND + 2 * gros, ROND + 2 * gros, 0, 360 * 64);
        if (absente) pastille(x + r, y + r, r, 0x5a, 0x3a, 0x22);
        else if (k == survol && dehors) pastille(x + r, y + r, r + gros, 0xff, 0x9a, 0x40);
        else pastille(x + r, y + r, r, 0xff, 0x6a, 0);
        pastille(x + r, y + r, r - 2, 0x0b, 0x0b, 0x0b);
        if (plus) {
            for (int j = -9; j <= 9; j++) for (int e = -1; e <= 1; e++) {
                int px = x + r + j, py = y + r + j;
                if (px >= 0 && px < LARGEUR && y + r + e >= 0 && y + r + e < h_fen) melanger(toile.rvb + ((y + r + e) * LARGEUR + px) * 3, 0xff, 0x6a, 0, 255);
                if (x + r + e < LARGEUR && py >= 0 && py < h_fen) melanger(toile.rvb + (py * LARGEUR + x + r + e) * 3, 0xff, 0x6a, 0, 255);
            }
            continue;
        }
        poser_vivante(&toile, &icones[k], &vies[k], absente ? 0 : ou_vie[k], x + (ROND - ICONE) / 2, y + (ROND - ICONE) / 2, 0, h_fen, absente ? 90 : 255);
        if (ouverts[k]) {
            XFillArc(d, forme, gf, x - 2, y - 2, 16, 16, 0, 360 * 64);
            pastille(x + 6, y + 6, 8, 5, 5, 5);
            pastille(x + 6, y + 6, 5, 0x39, 0xff, 0x14);
        }
    }
    envoyer_toile(d, &toile, image, gc);
    for (int k = 0; grasse && k < favoris.nb; k++) {    /* sans image : la premiere lettre */
        if (icones[k].rvba || y_rond(k) + ROND < 0 || y_rond(k) >= h_fen) continue;
        XGlyphInfo m;
        int une = 1;
        while (((unsigned char)favoris.a[k].nom[une] & 0xC0) == 0x80) une++;
        XftTextExtentsUtf8(d, grasse, (const FcChar8 *)favoris.a[k].nom, une, &m);
        XftDrawStringUtf8(dessin, &orange, grasse, x_rond(k) + (ROND - m.xOff) / 2, y_rond(k) + ROND / 2 + 8, (const FcChar8 *)favoris.a[k].nom, une);
    }
    XShapeCombineMask(d, fen, ShapeBounding, 0, 0, forme, ShapeSet);
    XCopyArea(d, image, fen, gc, 0, 0, LARGEUR, (unsigned)h_fen, 0, 0);
    XFreeGC(d, gf);
    XFreePixmap(d, forme);
}

/* Le nom, a gauche du rond qu'on vise */
static void montrer_bulle(void) {
    if (!montree || !dehors || survol < 0 || pos != vise || !police) { XUnmapWindow(d, bulle); return; }
    const char *nom = survol == favoris.nb ? "Ajouter un favori" : favoris.a[survol].nom;
    XGlyphInfo m;
    XftTextExtentsUtf8(d, police, (const FcChar8 *)nom, (int)strlen(nom), &m);
    int l = m.xOff + 24;
    XMoveResizeWindow(d, bulle, largeur - LARGEUR - l - 10, (hauteur - H_BARRE - h_fen) / 2 + y_rond(survol) + 12, (unsigned)l, 28);
    XMapRaised(d, bulle);
    XClearWindow(d, bulle);
    XftDrawStringUtf8(dessin_bulle, &blanc, police, 12, 14 + (police->ascent - police->descent) / 2, (const FcChar8 *)nom, (int)strlen(nom));
}

static void preparer_fond(void) {       /* le bord lisse des ronds se fond dans le fond d'ecran */
    size_t n = (size_t)LARGEUR * (size_t)h_fen * 3;
    free(fond_.rvb); free(toile.rvb);
    fond_ = (struct toile){ LARGEUR, h_fen, calloc(1, n) };
    toile = (struct toile){ LARGEUR, h_fen, calloc(1, n) };
    if (!fond_.rvb || !toile.rvb) { fprintf(stderr, "lexos-favoris : plus de memoire\n"); exit(1); }
    Pixmap f = (Pixmap)lire_nombre(d, racine, a_fond, XA_PIXMAP, None);
    if (f) recevoir_toile(d, &fond_, f, largeur - LARGEUR, (hauteur - H_BARRE - h_fen) / 2);
}

static void placer(void) {
    int h = nb_vus() * PAS - (PAS - ROND) + 2 * MARGE;
    if (h != h_fen) {
        h_fen = h;
        if (dessin) XftDrawDestroy(dessin);
        if (image) XFreePixmap(d, image);
        image = XCreatePixmap(d, racine, LARGEUR, (unsigned)h, (unsigned)DefaultDepth(d, ecran));
        dessin = XftDrawCreate(d, image, DefaultVisual(d, ecran), DefaultColormap(d, ecran));
        XMoveResizeWindow(d, fen, largeur - LARGEUR, (hauteur - H_BARRE - h) / 2, LARGEUR, (unsigned)h);
        preparer_fond();
    }
    if (vise > fin()) vise = fin();
    if (pos > fin()) pos = fin();
}

static int relire(void) {               /* 1 si le fichier a change */
    char *t = lire_texte();
    if (!t || (contenu && !strcmp(t, contenu))) { free(t); return 0; }
    free(contenu);
    contenu = t;
    for (int i = 0; i < favoris.nb; i++) { free(icones[i].rvba); oublier_vie(&vies[i]); }
    memset(icones, 0, sizeof icones);
    memset(ou_vie, 0, sizeof ou_vie);
    if (!lire_liste(fichier, &favoris)) favoris.nb = 0;
    if (favoris.nb == MAX_APPLIS) favoris.nb--;
    for (int i = 0; i < favoris.nb; i++) {
        char chemin[256];
        if (favoris.a[i].icone[0] == '/') snprintf(chemin, sizeof chemin, "%s", favoris.a[i].icone);
        else snprintf(chemin, sizeof chemin, ICONES "%s.pam", favoris.a[i].icone);
        icones[i] = lire_icone(chemin, ICONE);
        lire_vie(&vies[i], favoris.a[i].icone, ICONE);
    }
    survol = -1;
    lire_ouverts();
    placer();
    return 1;
}

/* Enleve la ligne du favori k ; les commentaires et les autres lignes restent tels quels. */
static void enlever(int k) {
    char neuf[256], ligne[512], garde[512];
    int i = 0;
    snprintf(neuf, sizeof neuf, "%s.neuf", fichier);
    FILE *de = fopen(fichier, "r"), *vers = de ? fopen(neuf, "w") : NULL;
    if (!vers) { perror(neuf); if (de) fclose(de); return; }
    while (fgets(ligne, sizeof ligne, de)) {
        strcpy(garde, ligne);
        char *s = conf_nettoyer(ligne), *b1 = strchr(s, '|'), *b2 = b1 ? strchr(b1 + 1, '|') : NULL;
        int favori = 0;
        if (*s && *s != '#' && *s != '[' && b2) {
            *b1 = 0;
            favori = i < favoris.nb && !strcmp(conf_nettoyer(s), favoris.a[i].nom) && !strcmp(conf_nettoyer(b2 + 1), favoris.a[i].commande);
        }
        if (!(favori && i == k)) fputs(garde, vers);
        i += favori;
    }
    fclose(de);
    if (fclose(vers) != 0 || rename(neuf, fichier) != 0) perror(neuf);
}

static void sortir(int oui) {
    if (dehors == oui) return;
    dehors = oui;
    depart_ms = maintenant();
    memcpy(debuts, positions, sizeof debuts);
    if (!oui) survol = -1;
}

static int bouger(void) {               /* une image du mouvement ; 1 si quelque chose a bouge */
    int change = 0, but = dehors ? SORTI : CACHE;
    long t = maintenant() - depart_ms;
    for (int i = 0; i <= VUS; i++) {
        long u = t - i * DECALAGE;
        int p = u <= 0 ? debuts[i] : but;
        if (u > 0 && u < DUREE) { long r = DUREE - u; p = but - (int)((but - debuts[i]) * r * r * r / ((long)DUREE * DUREE * DUREE)); }   /* vite, puis doux */
        if (p != positions[i]) { positions[i] = p; change = 1; }
    }
    if (pos != vise) {
        int reste = vise - pos;
        pos += reste > PAS / 4 + 1 ? PAS / 4 + 1 : reste < -(PAS / 4 + 1) ? -(PAS / 4 + 1) : reste;
        change = 1;
    }
    return change;
}

/* L'icone visee s'anime, les autres reviennent ; 1 si quelque chose a bouge. */
static int vivre(void) {
    long t = maintenant(), ms = vivantes ? t - image_ms : IMAGE_MS;     /* au repos, le temps ne compte pas */
    image_ms = t;
    vivantes = 0;
    for (int k = 0; k < favoris.nb; k++) vivantes |= avancer_vie(&ou_vie[k], dehors && k == survol && !favoris.a[k].absente, ms);
    return vivantes;
}

static int en_mouvement(void) {
    int but = dehors ? SORTI : CACHE;
    for (int k = 0; k < favoris.nb; k++) if (ou_vie[k] != (dehors && k == survol && !favoris.a[k].absente ? vie_duree() : 0)) return 1;
    for (int i = 0; i <= VUS; i++) if (positions[i] != but) return 1;
    return pos != vise;
}

static int sous(void) {
    if (!dedans || !dehors) return -1;
    for (int k = 0; k < nb_ronds(); k++) {
        int dx = souris_x - x_rond(k) - ROND / 2, dy = souris_y - y_rond(k) - ROND / 2;
        if (dx * dx + dy * dy <= (ROND / 2 + 2) * (ROND / 2 + 2)) return k;
    }
    return -1;
}

/* La souris est-elle collee au bord de l'ecran, a droite des ronds sortis ? La fenetre n'y est pas
 * (elle a la forme des ronds) : sans cette question, ils rentreraient, reviendraient sous la
 * souris, ressortiraient, sans fin. */
static int au_bord(void) {
    Window r, enfant;
    int x, y, a, b;
    unsigned m;
    int haut = (hauteur - H_BARRE - h_fen) / 2;
    return XQueryPointer(d, racine, &r, &enfant, &x, &y, &a, &b, &m) && x >= largeur - SORTI - 2 && y >= haut && y < haut + h_fen;
}

static void suivre_cote(void) {         /* du cote Wine seulement */
    int wine = lire_nombre(d, racine, a_cote, XA_CARDINAL, COTE_LINUX) == COTE_WINE;
    if (wine == montree) return;
    montree = wine;
    dehors = dedans = 0;
    survol = -1;
    memset(ou_vie, 0, sizeof ou_vie);
    for (int i = 0; i <= VUS; i++) positions[i] = debuts[i] = CACHE;
    if (wine) { preparer_fond(); dessiner(); XMapWindow(d, fen); }
    else { XUnmapWindow(d, fen); XUnmapWindow(d, bulle); }
}

int main(int argc, char **argv) {
    int base, err;
    if (argc > 1) fichier = argv[1];
    d = XOpenDisplay(NULL);
    if (!d) { fprintf(stderr, "lexos-favoris : pas de serveur X (DISPLAY ?)\n"); return 1; }
    if (!XShapeQueryExtension(d, &base, &err)) { fprintf(stderr, "lexos-favoris : le serveur X n'a pas l'extension SHAPE\n"); return 1; }
    XSetErrorHandler(erreur);
    ecran = DefaultScreen(d);
    racine = RootWindow(d, ecran);
    largeur = DisplayWidth(d, ecran);
    hauteur = DisplayHeight(d, ecran);
    a_cote = XInternAtom(d, "_NET_CURRENT_DESKTOP", False);
    a_liste = XInternAtom(d, "_NET_CLIENT_LIST", False);
    a_fond = XInternAtom(d, FOND_WINE, False);
    police = XftFontOpenName(d, ecran, "DejaVu Sans:pixelsize=13");
    grasse = XftFontOpenName(d, ecran, "DejaVu Sans:bold:pixelsize=22");
    if (!police || !grasse) fprintf(stderr, "lexos-favoris : police DejaVu introuvable, favoris sans nom\n");
    XftColorAllocName(d, DefaultVisual(d, ecran), DefaultColormap(d, ecran), "#f4f4f6", &blanc);
    XftColorAllocName(d, DefaultVisual(d, ecran), DefaultColormap(d, ecran), "#ff6a00", &orange);

    fen = XCreateSimpleWindow(d, racine, largeur - LARGEUR, 0, LARGEUR, 10, 0, 0, couleur(d, "#0b0b0b"));
    XSetWindowBackgroundPixmap(d, fen, None);
    XStoreName(d, fen, "lexos-favoris");
    Atom type = XInternAtom(d, "_NET_WM_WINDOW_TYPE_DOCK", False);
    XChangeProperty(d, fen, XInternAtom(d, "_NET_WM_WINDOW_TYPE", False), XA_ATOM, 32, PropModeReplace, (unsigned char *)&type, 1);
    reserver(d, fen, 0, 0);             /* caches aux deux tiers : une fenetre agrandie passe dessous */
    XDefineCursor(d, fen, XCreateFontCursor(d, XC_hand2));
    XSelectInput(d, fen, ExposureMask | ButtonPressMask | PointerMotionMask | EnterWindowMask | LeaveWindowMask);

    XSetWindowAttributes sa = { 0 };
    sa.override_redirect = True;
    sa.background_pixel = couleur(d, "#08080a");
    sa.border_pixel = couleur(d, "#ff6a00");
    sa.event_mask = ExposureMask;
    bulle = XCreateWindow(d, racine, 0, 0, 10, 28, 1, CopyFromParent, InputOutput, CopyFromParent,
                          CWOverrideRedirect | CWBackPixel | CWBorderPixel | CWEventMask, &sa);
    dessin_bulle = XftDrawCreate(d, bulle, DefaultVisual(d, ecran), DefaultColormap(d, ecran));
    XSelectInput(d, racine, PropertyChangeMask);
    relire();
    suivre_cote();

    for (;;) {
        int redessiner = 0;
        while (XPending(d)) {
            XEvent e;
            XNextEvent(d, &e);
            switch (e.type) {
            case Expose:
                if (e.xexpose.window == bulle) montrer_bulle(); else redessiner = 1;
                break;
            case PropertyNotify:
                if (e.xproperty.atom == a_cote) suivre_cote();
                else if (e.xproperty.atom == a_liste) redessiner |= lire_ouverts();
                else if (e.xproperty.atom == a_fond && montree) { preparer_fond(); redessiner = 1; }
                break;
            case EnterNotify: dedans = 1; souris_x = e.xcrossing.x; souris_y = e.xcrossing.y; sortir(1); break;
            case MotionNotify: dedans = 1; souris_x = e.xmotion.x; souris_y = e.xmotion.y; sortir(1); break;
            case LeaveNotify: dedans = 0; partie_ms = maintenant(); break;
            case ButtonPress: {
                souris_x = e.xbutton.x; souris_y = e.xbutton.y; dedans = 1;
                if (e.xbutton.button == Button4) vise -= PAS;
                if (e.xbutton.button == Button5) vise += PAS;
                if (vise > fin()) vise = fin();
                if (vise < 0) vise = 0;
                int k = sous();
                if (k < 0) break;
                if (e.xbutton.button == Button1 && k == favoris.nb) demander_menu(d, FAVORIS, e.xbutton.time);
                else if (e.xbutton.button == Button1) lancer(favoris.a[k].commande);
                else if (e.xbutton.button == Button3 && k < favoris.nb) { enlever(k); redessiner |= relire(); }
                break;
            }
            default: break;
            }
        }
        if (dehors && !dedans && au_bord()) partie_ms = maintenant();
        if (dehors && !dedans && maintenant() - partie_ms >= ATTENTE) sortir(0);
        redessiner |= bouger();
        int k = sous();
        if (k != survol) { survol = k; redessiner = 1; montrer_bulle(); }
        else if (redessiner) montrer_bulle();
        redessiner |= vivre();
        if (redessiner) dessiner();
        XFlush(d);
        if (XEventsQueued(d, QueuedAlready)) continue;
        struct pollfd p = { ConnectionNumber(d), POLLIN, 0 };
        int attente = en_mouvement() ? IMAGE_MS : dehors && !dedans ? ATTENTE / 4 : RELIRE_MS;
        if (poll(&p, 1, montree ? attente : -1) == 0 && attente == RELIRE_MS && relire()) dessiner();
    }
}
