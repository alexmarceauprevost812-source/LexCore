/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - les icones du bureau, du cote Wine (lexos-icones-bureau), en haut a gauche :
 *   - Fichiers et Magasin, s'ils sont sur le disque ;
 *   - puis ce qu'il y a dans le dossier du bureau (/home/wine/Bureau) : les archives (.zip et
 *     .7z), les programmes (.exe), les textes (.txt) et les images (.png et .ppm) ;
 *   - la corbeille, a la fin : on y jette un fichier en tirant son icone dessus.
 * Les deux dossiers sont relus tout seuls.
 * La souris passe dessus : l'icone bouge (vie.h). Un clic la choisit, un double-clic l'ouvre.
 * Une archive s'ouvre avec 7-Zip ; s'il n'est pas installe, une bulle dit ou le trouver.
 * C'est une fenetre sans cadre, tout au fond, sous les autres, comme lexos-ecran du cote Linux ;
 * elle ne prend que la place de ses icones, et recopie le fond d'ecran derriere elles.
 * Usage : lexos-icones-bureau
 * LEXOS_BUREAU, LEXOS_CORBEILLE et LEXOS_DISQUE_C changent les dossiers (pour les essais). */
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/cursorfont.h>
#include <X11/Xft/Xft.h>
#include <dirent.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include "commun.h"
#include "dessin.h"
#include "vie.h"
#include "ranger.h"
#include "ouvrir.h"

#define BORD      14      /* du coin de l'ecran a la premiere icone */
#define L_CASE    104
#define H_CASE    112
#define ECART     4
#define ICONE     80      /* la taille des images : elles gardent tous leurs points */
#define X_ICONE   ((L_CASE - ICONE) / 2)
#define Y_ICONE   9       /* la place ou une icone se souleve (vie_saut) */
#define A_DROITE  90      /* la place des favoris */
#define MAX_CASES 48
#define DOUBLE_MS 450
#define RELIRE_MS 2000
#define BULLE_MS  6000
#define L_BULLE   352
#define H_BULLE   52
#define FICHIERS  "/opt/wine/lib/wine/i386-windows/winefile.exe"
#define BLOCNOTES "/opt/wine/lib/wine/i386-windows/notepad.exe"
#define MAGASIN   "/usr/bin/lexos-magasin"
#define IMAGE     "/usr/bin/lexos-image"
#define CORBEILLE "/usr/bin/lexos-corbeille"

enum { G_FICHIERS, G_MAGASIN, G_ARCHIVE, G_PROGRAMME, G_TEXTE, G_IMAGE, G_CORBEILLE, G_PLEINE, NB_GENRES };
static const char *const images[NB_GENRES] = { "fichiers", "magasin", "zip", "programmes", "blocnotes", "image", "corbeille", "corbeille-pleine" };
static struct icone icones[NB_GENRES];
static struct vie vies[NB_GENRES];
static struct element { int genre, ou_vie; char nom[256]; } cases[MAX_CASES];
static int nb_cases;

static Display *d;
static int ecran, largeur, hauteur;
static Window racine, fen, bulle, tiree; /* tiree : l'icone qui suit la souris */
static Pixmap image;                    /* le fond et les icones */
static XftDraw *dessin, *d_bulle;
static XftFont *police;
static XftColor blanc, noir;
static Atom a_cote, a_fond;
static struct toile derriere;           /* le fond d'ecran, sous la fenetre */
static int colonnes, l_fen, h_fen, montree;
static int survol = -1, choisie = -1;
static long image_ms, fin_bulle;        /* 0 : rien ne bouge ; 0 : pas de bulle */
static const char *dossier = "/home/wine/Bureau", *corbeille = "/home/wine/Corbeille", *disque_c = "/home/wine/.wine/drive_c";
static struct stat vu, vue_corbeille;   /* les deux dossiers, la derniere fois */
static int prise = -1, prise_x, prise_y, en_l_air;     /* la case tenue par la souris */

static int erreur(Display *dd, XErrorEvent *e) { (void)dd; (void)e; return 0; }

/* ---- ce qu'il y a sur le bureau ---- */

static int genre_de(const char *nom) {
    const char *p = strrchr(nom, '.');
    if (nom[0] == '.' || !p) return -1;
    if (!strcasecmp(p, ".zip") || !strcasecmp(p, ".7z")) return G_ARCHIVE;
    if (!strcasecmp(p, ".exe")) return G_PROGRAMME;
    if (!strcasecmp(p, ".txt")) return G_TEXTE;
    if (!strcasecmp(p, ".png") || !strcasecmp(p, ".ppm")) return G_IMAGE;
    return -1;
}

static int a_montrer(const struct dirent *e) { return genre_de(e->d_name) >= 0; }
static int par_nom(const struct dirent **a, const struct dirent **b) { return strcasecmp((*a)->d_name, (*b)->d_name); }

static void ajouter(int genre, const char *nom, int max) {
    if (nb_cases >= max) return;
    cases[nb_cases].genre = genre;
    cases[nb_cases].ou_vie = 0;
    snprintf(cases[nb_cases++].nom, sizeof cases->nom, "%s", nom);
}

static int est_fichier(int genre) { return genre >= G_ARCHIVE && genre <= G_IMAGE; }
static int est_corbeille(int genre) { return genre == G_CORBEILLE || genre == G_PLEINE; }

static int corbeille_pleine(void) {
    DIR *r = opendir(corbeille);
    int n = 0;
    for (struct dirent *e; r && !n && (e = readdir(r)); ) n = strcmp(e->d_name, ".") && strcmp(e->d_name, "..");
    if (r) closedir(r);
    return n;
}

static void lire_dossier(const char *nom, struct stat *s) { if (stat(nom, s) != 0) memset(s, 0, sizeof *s); }

static void lire_bureau(void) {
    struct dirent **liste = NULL;
    int rangs = (hauteur - H_BARRE - BORD) / (H_CASE + ECART), max;
    colonnes = (largeur - BORD - A_DROITE) / (L_CASE + ECART);
    if (colonnes < 1) colonnes = 1;
    max = colonnes * (rangs < 1 ? 1 : rangs);
    if (max > MAX_CASES) max = MAX_CASES;
    nb_cases = 0;
    survol = choisie = -1;
    if (access(FICHIERS, R_OK) == 0) ajouter(G_FICHIERS, "Fichiers", max);
    if (access(MAGASIN, X_OK) == 0) ajouter(G_MAGASIN, "Magasin", max);
    lire_dossier(dossier, &vu);
    lire_dossier(corbeille, &vue_corbeille);
    int poubelle = vue_corbeille.st_ino && access(CORBEILLE, X_OK) == 0;
    max -= poubelle;                    /* sa place est gardee */
    int n = scandir(dossier, &liste, a_montrer, par_nom);
    if (n > max - nb_cases) fprintf(stderr, "lexos-icones-bureau : %d fichiers de trop pour l'ecran\n", n - (max - nb_cases));
    for (int i = 0; i < n; i++) { ajouter(genre_de(liste[i]->d_name), liste[i]->d_name, max); free(liste[i]); }
    free(liste);
    if (poubelle) ajouter(corbeille_pleine() ? G_PLEINE : G_CORBEILLE, "Corbeille", max + 1);
}

static int differe(const char *nom, const struct stat *avant) {
    struct stat s;
    lire_dossier(nom, &s);
    return s.st_mtim.tv_sec != avant->st_mtim.tv_sec || s.st_mtim.tv_nsec != avant->st_mtim.tv_nsec || s.st_ino != avant->st_ino;
}
static int a_change(void) { return differe(dossier, &vu) || differe(corbeille, &vue_corbeille); }

/* ---- dessiner ---- */

static int case_x(int i) { return i % colonnes * (L_CASE + ECART); }
static int case_y(int i) { return i / colonnes * (H_CASE + ECART); }

static int largeur_texte(const char *t, int n) {
    XGlyphInfo g;
    XftTextExtentsUtf8(d, police, (const FcChar8 *)t, n, &g);
    return g.xOff;
}

/* Le nom, centre sous l'icone, avec une ombre ; trop long, il finit par des points de suspension. */
static void ecrire_nom(int i) {
    char court[260];
    const char *t = cases[i].nom;
    int n = (int)strlen(t), l = L_CASE - 4;
    if (!police) return;
    if (largeur_texte(t, n) > l) {
        do {
            while (n > 0 && ((unsigned char)t[n - 1] & 0xC0) == 0x80) n--;
            if (n > 0) n--;
            snprintf(court, sizeof court, "%.*s…", n, t);
        } while (n > 0 && largeur_texte(court, (int)strlen(court)) > l);
        t = court;
        n = (int)strlen(court);
    }
    int x = case_x(i) + (L_CASE - largeur_texte(t, n)) / 2, y = case_y(i) + H_CASE - 8;
    static const int ombre[][2] = { { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 }, { 1, 1 } };
    for (int k = 0; k < 5; k++) XftDrawStringUtf8(dessin, &noir, police, x + ombre[k][0], y + ombre[k][1], (const FcChar8 *)t, n);
    XftDrawStringUtf8(dessin, &blanc, police, x, y, (const FcChar8 *)t, n);
}

static void dessiner_case(int i) {
    static unsigned char points[L_CASE * H_CASE * 3];
    struct toile t = { L_CASE, H_CASE, points };
    int x0 = case_x(i), y0 = case_y(i), force = i == choisie ? 85 : i == survol ? 40 : 0;
    for (int y = 0; y < H_CASE; y++)
        memcpy(points + y * L_CASE * 3, derriere.rvb + ((y0 + y) * derriere.l + x0) * 3, L_CASE * 3);
    for (int y = 0; force && y < H_CASE; y++)
        for (int x = 0; x < L_CASE; x++) {
            int tout = dans_arrondi(x, y, L_CASE, H_CASE, 10), dedans = dans_arrondi(x - 1, y - 1, L_CASE - 2, H_CASE - 2, 9);
            melanger(points + (y * L_CASE + x) * 3, 0xff, 0x6a, 0, (dedans * force + (tout > dedans ? tout - dedans : 0) * 150) / 255);
        }
    struct element *c = &cases[i];
    if (icones[c->genre].rvba) poser_vivante(&t, &icones[c->genre], &vies[c->genre], c->ou_vie, X_ICONE, Y_ICONE, 0, H_CASE, 255);
    envoyer_toile_a(d, &t, image, DefaultGC(d, ecran), x0, y0);
    ecrire_nom(i);
    XCopyArea(d, image, fen, DefaultGC(d, ecran), x0, y0, L_CASE, H_CASE, x0, y0);
}

/* Le fond d'ecran, sous la fenetre ; noir s'il n'est pas encore pose. */
static void prendre_fond(void) {
    GC gc = DefaultGC(d, ecran);
    Pixmap fond = lire_nombre(d, racine, a_fond, XA_PIXMAP, None);
    XSetForeground(d, gc, BlackPixel(d, ecran));
    XFillRectangle(d, image, gc, 0, 0, (unsigned)l_fen, (unsigned)h_fen);
    if (fond != None) XCopyArea(d, fond, image, gc, BORD, BORD, (unsigned)l_fen, (unsigned)h_fen, 0, 0);
    if (!recevoir_toile(d, &derriere, image, 0, 0)) memset(derriere.rvb, 0, (size_t)(l_fen * h_fen * 3));
}

/* Relit le dossier et refait la fenetre a la bonne taille. */
static void refaire(void) {
    lire_bureau();
    if (!nb_cases) { XUnmapWindow(d, fen); return; }
    int rangs = (nb_cases + colonnes - 1) / colonnes, n = nb_cases < colonnes ? nb_cases : colonnes;
    l_fen = n * (L_CASE + ECART) - ECART;
    h_fen = rangs * (H_CASE + ECART) - ECART;
    unsigned char *place = realloc(derriere.rvb, (size_t)(l_fen * h_fen * 3));
    if (!place) { nb_cases = 0; return; }
    derriere = (struct toile){ l_fen, h_fen, place };
    if (dessin) XftDrawDestroy(dessin);
    if (image != None) XFreePixmap(d, image);
    image = XCreatePixmap(d, racine, (unsigned)l_fen, (unsigned)h_fen, (unsigned)DefaultDepth(d, ecran));
    dessin = XftDrawCreate(d, image, DefaultVisual(d, ecran), DefaultColormap(d, ecran));
    prendre_fond();
    XCopyArea(d, image, fen, DefaultGC(d, ecran), 0, 0, (unsigned)l_fen, (unsigned)h_fen, 0, 0);      /* entre les cases aussi */
    XResizeWindow(d, fen, (unsigned)l_fen, (unsigned)h_fen);
    if (montree) { XLowerWindow(d, fen); XMapWindow(d, fen); }
    for (int i = 0; i < nb_cases; i++) dessiner_case(i);
}

/* ---- la bulle ---- */

static void fermer_bulle(void) {
    if (!fin_bulle) return;
    fin_bulle = 0;
    XUnmapWindow(d, bulle);
}

static void dessiner_bulle(void) {
    if (!police) return;
    XClearWindow(d, bulle);
    static const char *const lignes[] = { "Pour ouvrir une archive, il faut 7-Zip.", "Regarde dans le Magasin : il dit comment l'avoir." };
    for (int k = 0; k < 2; k++)
        XftDrawStringUtf8(d_bulle, &blanc, police, 12, 21 + k * 19, (const FcChar8 *)lignes[k], (int)strlen(lignes[k]));
}

static void montrer_bulle(int i) {
    int x = BORD + case_x(i), y = BORD + case_y(i) + H_CASE + 4;
    if (x > largeur - L_BULLE - A_DROITE) x = largeur - L_BULLE - A_DROITE;
    if (y > hauteur - H_BARRE - H_BULLE - 4) y = BORD + case_y(i) - H_BULLE - 4;
    XMoveWindow(d, bulle, x, y);
    XMapRaised(d, bulle);
    fin_bulle = vie_heure() + BULLE_MS;
}

/* ---- ouvrir ---- */

static void ouvrir(int i) {
    char chemin[1024];
    const struct element *c = &cases[i];
    fermer_bulle();
    switch (c->genre) {
    case G_FICHIERS:  lancer_avec(FICHIERS, NULL); break;
    case G_MAGASIN:   lancer_avec(MAGASIN, NULL); break;
    case G_CORBEILLE:
    case G_PLEINE:    lancer_avec(CORBEILLE, NULL); break;
    case G_IMAGE:
        if (access(IMAGE, X_OK) != 0) break;
        snprintf(chemin, sizeof chemin, "%s/%s", dossier, c->nom);
        lancer_programme(IMAGE, chemin);
        break;
    case G_TEXTE:
        snprintf(chemin, sizeof chemin, "%s/%s", dossier, c->nom);
        lancer_avec(BLOCNOTES, chemin);
        break;
    case G_PROGRAMME:
        snprintf(chemin, sizeof chemin, "%s/%s", dossier, c->nom);
        lancer_avec(chemin, NULL);
        break;
    default:
        snprintf(chemin, sizeof chemin, "%s/Program Files/7-Zip/7zFM.exe", disque_c);
        if (access(chemin, R_OK) == 0) {
            char fichier[1024];
            snprintf(fichier, sizeof fichier, "%s/%s", dossier, c->nom);
            lancer_avec(chemin, fichier);
        }
        else montrer_bulle(i);
        break;
    }
}

/* ---- la souris ---- */

static int case_sous(int x, int y) {
    if (x < 0 || y < 0 || x % (L_CASE + ECART) >= L_CASE || y % (H_CASE + ECART) >= H_CASE || x / (L_CASE + ECART) >= colonnes) return -1;
    int i = y / (H_CASE + ECART) * colonnes + x / (L_CASE + ECART);
    return i < nb_cases ? i : -1;
}

static void viser(int i) {
    int avant = survol;
    if (i == survol) return;
    survol = i;
    if (avant >= 0) dessiner_case(avant);
    if (i >= 0) dessiner_case(i);
}

static void cliquer(const XButtonEvent *e) {
    static Time dernier;
    static int sur = -1;
    int i = case_sous(e->x, e->y), avant = choisie;
    fermer_bulle();
    choisie = i;
    if (avant >= 0 && avant != i) dessiner_case(avant);
    if (i >= 0) dessiner_case(i);
    if (i >= 0 && i == sur && e->time - dernier <= DOUBLE_MS) { sur = -1; ouvrir(i); return; }
    if (i >= 0 && est_fichier(cases[i].genre)) { prise = i; prise_x = e->x; prise_y = e->y; }
    sur = i;
    dernier = e->time;
}

/* L'icone tenue suit la souris ; au-dessus de la corbeille, celle-ci s'ouvre. */
static void tirer(int x, int y) {
    if (!en_l_air) {
        if (abs(x - prise_x) < 6 && abs(y - prise_y) < 6) return;
        en_l_air = 1;
        unsigned char points[ICONE * ICONE * 3];
        struct toile t = { ICONE, ICONE, points };
        for (int k = 0; k < ICONE * ICONE; k++) { points[k * 3] = 0x2a; points[k * 3 + 1] = 0x1a; points[k * 3 + 2] = 0x0d; }
        poser_icone(&t, &icones[cases[prise].genre], 0, 0, 0, ICONE, 255);
        Pixmap im = XCreatePixmap(d, racine, ICONE, ICONE, (unsigned)DefaultDepth(d, ecran));
        envoyer_toile(d, &t, im, DefaultGC(d, ecran));
        XSetWindowBackgroundPixmap(d, tiree, im);
        XFreePixmap(d, im);
        XMapRaised(d, tiree);
        XClearWindow(d, tiree);
    }
    XMoveWindow(d, tiree, BORD + x + 8, BORD + y + 8);
    int i = case_sous(x, y);
    viser(i >= 0 && est_corbeille(cases[i].genre) ? i : prise);
}

static void lacher(int x, int y) {
    int i = case_sous(x, y), de = prise, tire = en_l_air;
    prise = -1;
    if (!tire) return;
    en_l_air = 0;
    XUnmapWindow(d, tiree);
    if (i >= 0 && est_corbeille(cases[i].genre)) {
        if (!deplacer(dossier, cases[de].nom, corbeille)) fprintf(stderr, "lexos-icones-bureau : %s n'a pas pu etre jete\n", cases[de].nom);
        else {                                          /* une corbeille ouverte relit sa liste */
            long un = 1;
            XChangeProperty(d, racine, XInternAtom(d, "_LEXOS_CORBEILLE_CHANGE", False), XA_CARDINAL, 32, PropModeReplace, (unsigned char *)&un, 1);
        }
        refaire();
    }
    viser(case_sous(x, y));
}

static int en_chemin(void) {
    for (int i = 0; montree && i < nb_cases; i++) if (cases[i].ou_vie != (i == survol ? vie_duree() : 0)) return 1;
    return 0;
}

static void suivre_cote(void) {
    int ici = lire_nombre(d, racine, a_cote, XA_CARDINAL, COTE_LINUX) == COTE_WINE;
    if (ici == montree) return;
    montree = ici;
    if (ici) { refaire(); return; }
    fermer_bulle();
    prise = -1;
    en_l_air = 0;
    XUnmapWindow(d, tiree);
    XUnmapWindow(d, fen);
}

int main(void) {
    if (getenv("LEXOS_BUREAU")) dossier = getenv("LEXOS_BUREAU");
    if (getenv("LEXOS_CORBEILLE")) corbeille = getenv("LEXOS_CORBEILLE");
    if (getenv("LEXOS_DISQUE_C")) disque_c = getenv("LEXOS_DISQUE_C");
    d = XOpenDisplay(NULL);
    if (!d) { fprintf(stderr, "lexos-icones-bureau : pas de serveur X (DISPLAY ?)\n"); return 1; }
    XSetErrorHandler(erreur);
    ecran = DefaultScreen(d);
    racine = RootWindow(d, ecran);
    largeur = DisplayWidth(d, ecran);
    hauteur = DisplayHeight(d, ecran);
    a_cote = XInternAtom(d, "_NET_CURRENT_DESKTOP", False);
    a_fond = XInternAtom(d, FOND_WINE, False);
    Visual *visuel = DefaultVisual(d, ecran);
    Colormap cmap = DefaultColormap(d, ecran);
    police = XftFontOpenName(d, ecran, "DejaVu Sans:pixelsize=13");
    if (!police) fprintf(stderr, "lexos-icones-bureau : police DejaVu introuvable\n");
    XftColorAllocName(d, visuel, cmap, "#ffffff", &blanc);
    XftColorAllocName(d, visuel, cmap, "#000000", &noir);
    for (int g = 0; g < NB_GENRES; g++) {
        char chemin[128];
        snprintf(chemin, sizeof chemin, ICONES "%s.pam", images[g]);
        icones[g] = lire_icone(chemin, ICONE);
        if (!icones[g].rvba) fprintf(stderr, "lexos-icones-bureau : %s introuvable\n", chemin);
        lire_vie(&vies[g], images[g], ICONE);
    }

    XSetWindowAttributes sa = { 0 };
    sa.override_redirect = True;                        /* ni cadre, ni place dans la liste des fenetres */
    sa.background_pixmap = None;
    sa.cursor = XCreateFontCursor(d, XC_left_ptr);
    sa.event_mask = ExposureMask | ButtonPressMask | ButtonReleaseMask | PointerMotionMask | EnterWindowMask | LeaveWindowMask;
    fen = XCreateWindow(d, racine, BORD, BORD, L_CASE, H_CASE, 0, CopyFromParent, InputOutput, CopyFromParent,
                        CWOverrideRedirect | CWBackPixmap | CWCursor | CWEventMask, &sa);
    XStoreName(d, fen, "lexos-icones-bureau");
    XLowerWindow(d, fen);
    sa.background_pixel = couleur(d, "#131418");
    sa.border_pixel = couleur(d, "#ff6a00");
    sa.event_mask = ExposureMask | ButtonPressMask;
    bulle = XCreateWindow(d, racine, 0, 0, L_BULLE, H_BULLE, 1, CopyFromParent, InputOutput, CopyFromParent,
                          CWOverrideRedirect | CWBackPixel | CWBorderPixel | CWCursor | CWEventMask, &sa);
    XStoreName(d, bulle, "lexos-icones-bulle");
    sa.event_mask = 0;
    tiree = XCreateWindow(d, racine, 0, 0, ICONE, ICONE, 1, CopyFromParent, InputOutput, CopyFromParent,
                          CWOverrideRedirect | CWBackPixel | CWBorderPixel | CWEventMask, &sa);
    d_bulle = XftDrawCreate(d, bulle, visuel, cmap);
    XSelectInput(d, racine, PropertyChangeMask);
    suivre_cote();

    for (;;) {
        while (XPending(d)) {
            XEvent e;
            XNextEvent(d, &e);
            switch (e.type) {
            case Expose:
                if (e.xexpose.count) break;
                if (e.xexpose.window == bulle) dessiner_bulle();
                else if (nb_cases) XCopyArea(d, image, fen, DefaultGC(d, ecran), 0, 0, (unsigned)l_fen, (unsigned)h_fen, 0, 0);
                break;
            case EnterNotify:
                if (e.xcrossing.window == fen) viser(case_sous(e.xcrossing.x, e.xcrossing.y));
                break;
            case MotionNotify:
                if (prise >= 0) tirer(e.xmotion.x, e.xmotion.y);
                else viser(case_sous(e.xmotion.x, e.xmotion.y));
                break;
            case ButtonRelease:
                if (e.xbutton.button == Button1 && prise >= 0) lacher(e.xbutton.x, e.xbutton.y);
                break;
            case LeaveNotify:
                if (prise < 0) viser(-1);
                break;
            case ButtonPress:
                if (e.xbutton.window == bulle) fermer_bulle();
                else if (e.xbutton.button == Button1) cliquer(&e.xbutton);
                break;
            case PropertyNotify:
                if (e.xproperty.atom == a_cote) suivre_cote();
                if (e.xproperty.atom == a_fond && montree) refaire();
                break;
            default:
                break;
            }
        }
        if (fin_bulle && vie_heure() >= fin_bulle) fermer_bulle();
        int bouge = en_chemin();
        if (bouge) {
            long t = vie_heure(), ms = image_ms ? t - image_ms : VIE_MS;    /* au repos, le temps ne compte pas */
            if (ms >= VIE_MS) {
                for (int i = 0; i < nb_cases; i++) if (avancer_vie(&cases[i].ou_vie, i == survol, ms)) dessiner_case(i);
                image_ms = t;
                bouge = en_chemin();
            }
        }
        if (!bouge) image_ms = 0;
        XFlush(d);
        if (XEventsQueued(d, QueuedAlready)) continue;  /* deja lus par Xlib : poll ne les verrait pas */
        struct pollfd p = { ConnectionNumber(d), POLLIN, 0 };
        int n = poll(&p, 1, bouge ? VIE_MS : montree ? RELIRE_MS : -1);
        if (n > 0 && (p.revents & (POLLERR | POLLHUP))) return 0;
        if (n == 0 && !bouge && montree && prise < 0 && a_change()) refaire();
    }
}
