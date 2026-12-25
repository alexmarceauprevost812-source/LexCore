/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - les panneaux du cote Wine (lexos-menu), que la barre des taches ouvre :
 *   MENU    : le menu Demarrer : une recherche, les applications epinglees, « Toutes les
 *             applis », des raccourcis en bas, et le bouton d'arret ;
 *   OUTILS  : le clic droit sur le L ;
 *   ETATS   : le Wi-Fi, le Bluetooth et le son. LexCore n'a pas encore ces pilotes : le
 *             panneau le dit, il n'invente rien ;
 *   FAVORIS : choisir une application a ajouter au dock des favoris.
 * L'icone de l'application visee (souris ou fleches) bouge : voir vie.h.
 * Les applications viennent de /etc/lexos/menu.conf, relu a chaque ouverture.
 * La barre trouve ce programme par _LEXOS_MENU (sur la racine) et lui envoie un message
 * du meme nom ; _LEXOS_MENU_OUVERT lui dit quel panneau est ouvert (0 : aucun).
 * Usage : lexos-menu [menu.conf [dock-wine.conf]] */
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/cursorfont.h>
#include <X11/keysym.h>
#include <X11/Xft/Xft.h>
#include <X11/extensions/shape.h>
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

#define L_MENU   540
#define H_MENU   446
#define L_OUTILS 230
#define L_PETIT  290
#define BORD     18
#define RAYON    14      /* les coins ronds du panneau */
#define H_LIGNE  30
#define Y_GRILLE 102
#define H_GRILLE 276
#define COLONNES 5
#define L_CASE   100
#define H_CASE   92
#define H_RANG   38      /* une ligne de « Toutes les applis » */
#define ICONE    40
#define PETITE   22

enum { A_RIEN, A_LANCER, A_VUE, A_ARRET, A_ETEINDRE, A_REDEMARRER };
struct zone { int x, y, l, h, action, i; };

static Display *d;
static int ecran, largeur, hauteur;
static Window racine, fen;
static Atom a_menu, a_ouvert, a_cote;
static XftFont *police, *grasse;
static XftColor blanc, pale, orange;
static const char *f_menu = "/etc/lexos/menu.conf", *f_favoris = "/etc/lexos/dock-wine.conf";
static struct liste applis;
static struct image { char nom[128]; struct icone grande, petite; struct vie v_grande, v_petite; } images[MAX_APPLIS + 8];
static int nb_images;

static int mode, lp, hp;                /* le panneau ouvert, et sa taille */
static struct toile toile;
static Pixmap image;
static XftDraw *dessin;
static struct zone zones[MAX_APPLIS + 16];
static int nb_zones, survol = -1;
static int montrees[MAX_APPLIS], nb_montrees;   /* les applications de la vue, dans l'ordre */
static int choisie, defile, toutes, arret_ouvert, a_confirmer;
static char cherche[48];

static struct { XftFont *f; XftColor *c; int x, y, l, haut, bas, centre; char t[160]; } textes[256];
static int nb_textes;

/* Ou est l'icone de chaque application montree, et sur quelle couleur : elle bouge sans que le
 * reste du panneau soit redessine. */
static struct pose { int i, petite, x, y, haut, bas, fond; } poses[MAX_APPLIS];
static int nb_poses;
static int ou_vie[MAX_APPLIS];         /* ou en est le mouvement de chaque application, en ms */
static long image_ms;
static int vivantes;                   /* une icone bougeait a la derniere image */

static int erreur(Display *dd, XErrorEvent *e) { (void)dd; (void)e; return 0; }

/* ---------- dessiner : des rectangles et des icones dans la toile, puis les textes ---------- */

static void rectangle(int x, int y, int l, int h, int couleur, int alpha, int haut, int bas) {
    for (int j = y < haut ? haut : y; j < y + h && j < bas; j++)
        for (int i = x < 0 ? 0 : x; i < x + l && i < lp; i++)
            melanger(toile.rvb + (j * lp + i) * 3, couleur >> 16 & 255, couleur >> 8 & 255, couleur & 255, alpha);
}

static void contour(int x, int y, int l, int h, int couleur) {
    rectangle(x, y, l, 1, couleur, 255, 0, hp); rectangle(x, y + h - 1, l, 1, couleur, 255, 0, hp);
    rectangle(x, y, 1, h, couleur, 255, 0, hp); rectangle(x + l - 1, y, 1, h, couleur, 255, 0, hp);
}

/* Le tour du panneau, aux coins ronds : un trait lisse, et rien de dessine au-dela. */
static void tour_rond(int couleur) {
    for (int y = 0; y < hp; y++)
        for (int x = 0; x < lp; x++) {
            if (y >= RAYON && y < hp - RAYON && x > 0 && x < lp - 1) { x = lp - 2; continue; }      /* le milieu : rien a faire */
            int dehors = dans_arrondi(x, y, lp, hp, RAYON), dedans = dans_arrondi(x - 1, y - 1, lp - 2, hp - 2, RAYON - 1);
            if (dehors > dedans) melanger(toile.rvb + (y * lp + x) * 3, couleur >> 16 & 255, couleur >> 8 & 255, couleur & 255, dehors - dedans);
        }
}

/* La fenetre prend la forme du panneau (extension SHAPE) : on voit le fond dans les coins. Sans elle, les coins restent carres. */
static void arrondir_fenetre(void) {
    int base, err;
    if (!XShapeQueryExtension(d, &base, &err)) return;
    Pixmap forme = XCreatePixmap(d, fen, (unsigned)lp, (unsigned)hp, 1);
    GC g = XCreateGC(d, forme, 0, NULL);
    XSetForeground(d, g, 0);
    XFillRectangle(d, forme, g, 0, 0, (unsigned)lp, (unsigned)hp);
    XSetForeground(d, g, 1);
    for (int y = 0; y < hp; y++) {              /* une ligne par rangee, de la meme forme que le trait */
        int a = 0;
        while (a < RAYON && dans_arrondi(a, y, lp, hp, RAYON) < 128) a++;
        XFillRectangle(d, forme, g, a, y, (unsigned)(lp - 2 * a), 1);
    }
    XShapeCombineMask(d, fen, ShapeBounding, 0, 0, forme, ShapeSet);
    XFreeGC(d, g);
    XFreePixmap(d, forme);
}

static int large(XftFont *f, const char *t) {
    XGlyphInfo m;
    if (!f) return 0;
    XftTextExtentsUtf8(d, f, (const FcChar8 *)t, (int)strlen(t), &m);
    return m.xOff;
}

static void raccourcir(XftFont *f, char *t, size_t place, int l) {      /* trop long : "Gestionnaire d…" */
    size_t n = strlen(t);
    if (large(f, t) <= l) return;
    while (n > 0) {
        do n--; while (n > 0 && ((unsigned char)t[n] & 0xC0) == 0x80);
        if (n + 4 > place) continue;
        strcpy(t + n, "…");
        if (large(f, t) <= l) return;
    }
}

/* y : le milieu de la ligne ; le texte ne sort pas des lignes haut a bas */
static void texte(XftFont *f, XftColor *c, int x, int y, int l, int centre, int haut, int bas, const char *t) {
    if (nb_textes >= (int)(sizeof textes / sizeof *textes) || !f) return;
    textes[nb_textes].f = f; textes[nb_textes].c = c; textes[nb_textes].x = x; textes[nb_textes].y = y;
    textes[nb_textes].l = l; textes[nb_textes].centre = centre; textes[nb_textes].haut = haut; textes[nb_textes].bas = bas;
    snprintf(textes[nb_textes].t, sizeof textes[0].t, "%s", t);
    raccourcir(f, textes[nb_textes].t, sizeof textes[0].t, l);
    nb_textes++;
}

static struct image *trouver_image(const char *nom) {
    int i = 0;
    while (i < nb_images && strcmp(images[i].nom, nom)) i++;
    if (i == nb_images) {
        char chemin[256];
        if (nb_images == (int)(sizeof images / sizeof *images)) i = nb_images - 1;      /* plein : la derniere place sert encore */
        else nb_images++;
        free(images[i].grande.rvba); free(images[i].petite.rvba);
        oublier_vie(&images[i].v_grande); oublier_vie(&images[i].v_petite);
        snprintf(images[i].nom, sizeof images[i].nom, "%s", nom);
        if (*nom == '/') snprintf(chemin, sizeof chemin, "%s", nom);
        else snprintf(chemin, sizeof chemin, ICONES "%s.pam", nom);
        images[i].grande = lire_icone(chemin, ICONE);
        images[i].petite = lire_icone(chemin, PETITE);
        lire_vie(&images[i].v_grande, nom, ICONE);
        lire_vie(&images[i].v_petite, nom, PETITE);
    }
    return &images[i];
}

static void icone(const char *nom, int petite, int x, int y, int haut, int bas, int force) {
    const struct image *im = trouver_image(nom);
    const struct icone *ic = petite ? &im->petite : &im->grande;
    if (ic->rvba) poser_icone(&toile, ic, x, y, haut, bas, force);
    else rectangle(x, y, ic->c, ic->c, 0xff6a00, 255, haut, bas);
}

static void poser(const struct pose *p) {       /* l'icone d'une application, la ou elle en est */
    const struct image *im = trouver_image(applis.a[p->i].icone);
    const struct icone *ic = p->petite ? &im->petite : &im->grande;
    rectangle(p->x, p->y - vie_saut(ic->c), ic->c, ic->c + vie_saut(ic->c), p->fond, 255, p->haut, p->bas);
    if (ic->rvba) poser_vivante(&toile, ic, p->petite ? &im->v_petite : &im->v_grande, ou_vie[p->i], p->x, p->y, p->haut, p->bas, 255);
    else rectangle(p->x, p->y, ic->c, ic->c, 0xff6a00, 255, p->haut, p->bas);
}

static void icone_appli(int i, int petite, int x, int y, int haut, int bas, int lue) {
    if (nb_poses == MAX_APPLIS) return;
    poses[nb_poses] = (struct pose){ i, petite, x, y, haut, bas, lue ? 0xb84a00 : 0x0c0d0f };
    poser(&poses[nb_poses++]);
}

static void zone(int x, int y, int l, int h, int action, int i) {
    if (nb_zones < (int)(sizeof zones / sizeof *zones)) zones[nb_zones++] = (struct zone){ x, y, l, h, action, i };
}

static int dessus(int action, int i) { return survol >= 0 && zones[survol].action == action && zones[survol].i == i; }

/* ---------- les applications a montrer ---------- */

static void simplifier(const char *nom, char *but, size_t place) {      /* "Démineur" -> "demineur" */
    size_t n = 0;
    for (const unsigned char *p = (const unsigned char *)nom; *p && n + 1 < place; p++) {
        unsigned char c = *p;
        if (c == 0xC3 && p[1]) {
            c = *++p | 0x20;
            c = c >= 0xA0 && c <= 0xA5 ? 'a' : c == 0xA7 ? 'c' : c >= 0xA8 && c <= 0xAB ? 'e' : c >= 0xAC && c <= 0xAF ? 'i' :
                c >= 0xB2 && c <= 0xB6 ? 'o' : c >= 0xB9 && c <= 0xBC ? 'u' : '?';
        }
        but[n++] = (char)(c >= 'A' && c <= 'Z' ? c + 32 : c);
    }
    but[n] = 0;
}

static int par_nom(const void *a, const void *b) {
    char x[64], y[64];
    simplifier(applis.a[*(const int *)a].nom, x, sizeof x);
    simplifier(applis.a[*(const int *)b].nom, y, sizeof y);
    return strcmp(x, y);
}

static int en_liste(void) { return toutes && !cherche[0]; }     /* une par ligne, plutot qu'en grille */

static void remplir(void) {
    char nom[64], bout[64];
    nb_montrees = 0;
    simplifier(cherche, bout, sizeof bout);
    for (int i = 0; i < applis.nb; i++) {
        const struct appli *a = &applis.a[i];
        int epinglee = !strcmp(a->section, "epingles");
        if (a->absente) continue;
        if (mode == OUTILS) { if (strcmp(a->section, "outils")) continue; }
        else if (!epinglee && (strcmp(a->section, "autres") || !(toutes || cherche[0]))) continue;
        simplifier(a->nom, nom, sizeof nom);
        if (cherche[0] && !strstr(nom, bout)) continue;
        montrees[nb_montrees++] = i;
    }
    if (en_liste() || cherche[0]) qsort(montrees, (size_t)nb_montrees, sizeof *montrees, par_nom);
    choisie = cherche[0] && nb_montrees ? 0 : -1;
    defile = 0;
}

static int fin_defile(void) {
    int h = en_liste() ? nb_montrees * H_RANG : (nb_montrees + COLONNES - 1) / COLONNES * H_CASE;
    return h > H_GRILLE ? h - H_GRILLE : 0;
}

/* ---------- les panneaux ---------- */

static void nom_case(const char *nom, int x, int y, int haut, int bas) {        /* sur une ligne, ou deux */
    char un[64], *coupe;
    snprintf(un, sizeof un, "%s", nom);
    if (large(police, un) <= L_CASE - 8 || !strchr(un, ' ')) { texte(police, &blanc, x + 4, y, L_CASE - 8, 1, haut, bas, un); return; }
    coupe = strrchr(un, ' ');
    for (char *p = coupe; p > un; p--) if (*p == ' ') { *p = 0; coupe = p; if (large(police, un) <= L_CASE - 8) break; *p = ' '; }
    *coupe = 0;
    texte(police, &blanc, x + 4, y, L_CASE - 8, 1, haut, bas, un);
    texte(police, &blanc, x + 4, y + 15, L_CASE - 8, 1, haut, bas, nom + (coupe - un) + 1);
}

static void bouton_arret(int x, int y, int l, int action) {
    const char *nom = action == A_ETEINDRE ? "Éteindre" : "Redémarrer";
    char question[64];
    snprintf(question, sizeof question, "%s ? Reclique", nom);
    if (dessus(action, 0) || a_confirmer == action) rectangle(x, y, l, H_LIGNE, 0xb84a00, 255, 0, hp);
    texte(police, &blanc, x + 14, y + H_LIGNE / 2, l - 20, 0, 0, hp, a_confirmer == action ? question : nom);
    zone(x, y, l, H_LIGNE, action, 0);
}

static void dessiner_menu(void) {
    int bas = Y_GRILLE + H_GRILLE, l = L_MENU - 2 * BORD, y = bas + 14;
    char ligne[64];
    /* la recherche */
    rectangle(BORD, BORD, l, 36, 0x1c1e22, 255, 0, hp);
    contour(BORD, BORD, l, 36, 0xff6a00);
    snprintf(ligne, sizeof ligne, "%s_", cherche);
    texte(police, cherche[0] ? &blanc : &pale, BORD + 12, BORD + 18, l - 24, 0, 0, hp, cherche[0] ? ligne : "Rechercher : tape un nom");
    /* le titre, et l'autre vue */
    texte(grasse, &blanc, BORD, 80, 260, 0, 0, hp, mode == FAVORIS ? "Choisis un favori à ajouter" : cherche[0] ? "Résultats" : toutes ? "Toutes les applications" : "Épinglées");
    if (!cherche[0] && mode == MENU) {
        const char *nom = toutes ? "Retour" : "Toutes les applis";
        int lb = large(police, nom) + 24;
        rectangle(L_MENU - BORD - lb, 67, lb, 26, dessus(A_VUE, 0) ? 0xb84a00 : 0x26282d, 255, 0, hp);
        texte(police, &blanc, L_MENU - BORD - lb + 12, 80, lb, 0, 0, hp, nom);
        zone(L_MENU - BORD - lb, 67, lb, 26, A_VUE, 0);
    }
    /* les applications */
    for (int k = 0; k < nb_montrees; k++) {
        const struct appli *a = &applis.a[montrees[k]];
        int x = BORD + 2, yy = Y_GRILLE - defile, lc = L_CASE, hc = H_CASE, lue = dessus(A_LANCER, k) || k == choisie;
        if (en_liste()) { yy += k * H_RANG; lc = l - 10; hc = H_RANG; }
        else { x += k % COLONNES * L_CASE; yy += k / COLONNES * H_CASE; }
        if (yy + hc <= Y_GRILLE || yy >= bas) continue;
        if (lue) rectangle(x, yy, lc, hc - 2, 0xb84a00, 255, Y_GRILLE, bas);
        if (en_liste()) {
            icone_appli(montrees[k], 1, x + 10, yy + (H_RANG - PETITE) / 2, Y_GRILLE, bas, lue);
            texte(police, &blanc, x + 46, yy + H_RANG / 2, l - 60, 0, Y_GRILLE, bas, a->nom);
        } else {
            icone_appli(montrees[k], 0, x + (L_CASE - ICONE) / 2, yy + 9, Y_GRILLE, bas, lue);
            nom_case(a->nom, x, yy + 61, Y_GRILLE, bas);
        }
        int z0 = yy < Y_GRILLE ? Y_GRILLE : yy, z1 = yy + hc - 2 > bas ? bas : yy + hc - 2;
        zone(x, z0, lc, z1 - z0, A_LANCER, k);
    }
    if (!nb_montrees) texte(police, &pale, BORD, Y_GRILLE + 24, l, 0, 0, hp, "Aucun programme à ce nom");
    if (fin_defile()) {                                 /* ou l'on est dans la liste */
        int total = fin_defile() + H_GRILLE, h = H_GRILLE * H_GRILLE / total;
        rectangle(L_MENU - BORD - 3, Y_GRILLE + defile * H_GRILLE / total, 3, h, 0x5a3a22, 255, 0, hp);
    }
    /* en bas : les raccourcis, puis l'arret */
    rectangle(BORD, bas + 6, l, 1, 0x33363c, 255, 0, hp);
    for (int i = 0, x = BORD; i < applis.nb; i++) {
        if (strcmp(applis.a[i].section, "bas") || applis.a[i].absente || mode != MENU) continue;
        if (dessus(A_LANCER, -1 - i)) rectangle(x, y, 38, 38, 0xb84a00, 255, 0, hp);
        icone_appli(i, 1, x + 8, y + 8, 0, hp, dessus(A_LANCER, -1 - i));
        zone(x, y, 38, 38, A_LANCER, -1 - i);
        x += 44;
    }
    if (mode != MENU) return;
    if (dessus(A_ARRET, 0) || arret_ouvert) rectangle(L_MENU - BORD - 38, y, 38, 38, arret_ouvert ? 0x26282d : 0xb84a00, 255, 0, hp);
    icone("arret", 1, L_MENU - BORD - 30, y + 8, 0, hp, 255);
    zone(L_MENU - BORD - 38, y, 38, 38, A_ARRET, 0);
    if (arret_ouvert) {
        bouton_arret(L_MENU - BORD - 38 - 160, y + 4, 154, A_ETEINDRE);
        bouton_arret(L_MENU - BORD - 38 - 336, y + 4, 170, A_REDEMARRER);
    }
}

static void dessiner_outils(void) {
    int y = 6;
    for (int k = 0; k < nb_montrees; k++, y += H_LIGNE) {
        const struct appli *a = &applis.a[montrees[k]];
        int lue = dessus(A_LANCER, k) || k == choisie;
        if (lue) rectangle(1, y, lp - 2, H_LIGNE, 0xb84a00, 255, 0, hp);
        icone_appli(montrees[k], 1, 10, y + (H_LIGNE - PETITE) / 2, 0, hp, lue);
        texte(police, &blanc, 42, y + H_LIGNE / 2, lp - 52, 0, 0, hp, a->nom);
        zone(0, y, lp, H_LIGNE, A_LANCER, k);
    }
    rectangle(8, y + 4, lp - 16, 1, 0x5a3a22, 255, 0, hp);
    bouton_arret(1, y + 9, lp - 2, A_REDEMARRER);
    bouton_arret(1, y + 9 + H_LIGNE, lp - 2, A_ETEINDRE);
}

static void dessiner_etats(void) {
    static const char *const noms[][2] = { { "Wi-Fi", "wifi" }, { "Bluetooth", "bluetooth" }, { "Son", "volume" } };
    for (int i = 0; i < 3; i++) {
        int y = 14 + i * 58;
        rectangle(14, y, lp - 28, 50, 0x1c1e22, 255, 0, hp);
        icone(noms[i][1], 1, 28, y + 14, 0, hp, 110);
        texte(grasse, &blanc, 64, y + 16, 200, 0, 0, hp, noms[i][0]);
        texte(police, &pale, 64, y + 34, 210, 0, 0, hp, "Pas encore dans LexCore");
    }
}

static void dessiner(void) {
    if (!mode) return;
    GC gc = DefaultGC(d, ecran);
    nb_textes = nb_zones = nb_poses = 0;
    for (int i = 0; i < lp * hp; i++) { toile.rvb[i * 3] = 0x0c; toile.rvb[i * 3 + 1] = 0x0d; toile.rvb[i * 3 + 2] = 0x0f; }
    if (mode == MENU || mode == FAVORIS) dessiner_menu();
    else if (mode == OUTILS) dessiner_outils();
    else dessiner_etats();
    if (survol >= nb_zones) survol = -1;
    tour_rond(0x5a3a22);
    envoyer_toile(d, &toile, image, gc);
    for (int i = 0; i < nb_textes; i++) {
        XftFont *f = textes[i].f;
        XRectangle r = { (short)textes[i].x, (short)textes[i].haut, (unsigned short)textes[i].l, (unsigned short)(textes[i].bas - textes[i].haut) };
        int x = textes[i].x + (textes[i].centre ? (textes[i].l - large(f, textes[i].t)) / 2 : 0);
        XftDrawSetClipRectangles(dessin, 0, 0, &r, 1);
        XftDrawStringUtf8(dessin, textes[i].c, f, x, textes[i].y + (f->ascent - f->descent) / 2, (const FcChar8 *)textes[i].t, (int)strlen(textes[i].t));
    }
    XCopyArea(d, image, fen, gc, 0, 0, (unsigned)lp, (unsigned)hp, 0, 0);
}

/* L'application visee (souris, sinon fleches), ou -1 */
static int visee(void) {
    int k = survol >= 0 && zones[survol].action == A_LANCER ? zones[survol].i : choisie;
    if (survol >= 0 && zones[survol].action == A_LANCER && k < 0) return -1 - k;
    return k >= 0 && k < nb_montrees ? montrees[k] : -1;
}

static int en_mouvement(void) {
    int v = visee();
    for (int k = 0; mode && k < nb_poses; k++) if (ou_vie[poses[k].i] != (poses[k].i == v ? vie_duree() : 0)) return 1;
    return 0;
}

/* Une image du mouvement : seulement les carres des icones qui bougent. */
static void vivre(void) {
    long t = vie_heure(), ms = vivantes ? t - image_ms : VIE_MS;        /* au repos, le temps ne compte pas */
    int v = visee();
    if (!mode) { vivantes = 0; return; }
    if (vivantes && ms < VIE_MS - 5) return;
    image_ms = t;
    vivantes = 0;
    for (int k = 0; k < nb_poses; k++) {
        const struct pose *p = &poses[k];
        if (!avancer_vie(&ou_vie[p->i], p->i == v, ms)) continue;
        int c = p->petite ? PETITE : ICONE, y0 = p->y - vie_saut(c), y1 = p->y + c;
        unsigned char points[ICONE * (ICONE + ICONE / 9) * 3];
        if (y0 < p->haut) y0 = p->haut;
        if (y1 > p->bas) y1 = p->bas;
        vivantes = 1;
        poser(p);
        if (y1 <= y0) continue;
        struct toile carre = { c, y1 - y0, points };
        for (int y = y0; y < y1; y++) memcpy(points + (y - y0) * c * 3, toile.rvb + (y * lp + p->x) * 3, (size_t)c * 3);
        envoyer_toile_a(d, &carre, fen, DefaultGC(d, ecran), p->x, y0);
    }
    XFlush(d);
}

/* Les zones dependent de ce qu'on dessine : dessiner, puis chercher sous la souris. */
static void souris(int x, int y) {
    int k = -1;
    for (int i = 0; i < nb_zones; i++)
        if (x >= zones[i].x && x < zones[i].x + zones[i].l && y >= zones[i].y && y < zones[i].y + zones[i].h) k = i;
    if (k == survol) return;
    survol = k;
    if (k >= 0) choisie = -1;
    dessiner();
}

/* ---------- ouvrir, fermer ---------- */

static void publier(int m) {
    unsigned long v = (unsigned long)m;
    XChangeProperty(d, racine, a_ouvert, XA_CARDINAL, 32, PropModeReplace, (unsigned char *)&v, 1);
}

static void fermer(void) {
    if (!mode) return;
    mode = 0;
    XUngrabPointer(d, CurrentTime);
    XUngrabKeyboard(d, CurrentTime);
    XUnmapWindow(d, fen);
    publier(0);
}

static void ouvrir(int m, Time quand) {
    if (m < MENU || m > FAVORIS) return;
    if (mode) fermer();
    if (!lire_liste(f_menu, &applis)) fprintf(stderr, "lexos-menu : %s ne se lit pas\n", f_menu);
    mode = m;
    cherche[0] = 0;
    toutes = m == FAVORIS;
    arret_ouvert = a_confirmer = 0;
    survol = -1;
    memset(ou_vie, 0, sizeof ou_vie);
    remplir();
    lp = m == OUTILS ? L_OUTILS : m == MENU || m == FAVORIS ? L_MENU : L_PETIT;
    hp = m == OUTILS ? nb_montrees * H_LIGNE + 2 * H_LIGNE + 21 : m == MENU || m == FAVORIS ? H_MENU : 194;
    free(toile.rvb);
    toile = (struct toile){ lp, hp, malloc((size_t)lp * (size_t)hp * 3) };
    if (!toile.rvb) { fprintf(stderr, "lexos-menu : plus de memoire\n"); exit(1); }
    if (dessin) XftDrawDestroy(dessin);
    if (image) XFreePixmap(d, image);
    image = XCreatePixmap(d, racine, (unsigned)lp, (unsigned)hp, (unsigned)DefaultDepth(d, ecran));
    dessin = XftDrawCreate(d, image, DefaultVisual(d, ecran), DefaultColormap(d, ecran));
    XMoveResizeWindow(d, fen, m == ETATS ? largeur - lp - 8 : (largeur - lp) / 2, hauteur - H_BARRE - hp - 4, (unsigned)lp, (unsigned)hp);
    arrondir_fenetre();
    XMapRaised(d, fen);
    /* tous les clics viennent ici : un clic a cote ferme le panneau */
    if (XGrabPointer(d, fen, False, ButtonPressMask | PointerMotionMask, GrabModeAsync, GrabModeAsync, None, None, quand) != GrabSuccess) {
        mode = 0;
        XUnmapWindow(d, fen);
        return;
    }
    XGrabKeyboard(d, fen, False, GrabModeAsync, GrabModeAsync, quand);
    publier(mode);
    dessiner();
}

/* Un favori de plus, a la fin de dock-wine.conf (lexos-favoris le relit tout seul). */
static void ajouter_favori(const struct appli *a) {
    static struct liste deja;
    int fin_ligne = '\n';
    if (lire_liste(f_favoris, &deja))
        for (int i = 0; i < deja.nb; i++) if (!strcmp(deja.a[i].commande, a->commande)) return;
    FILE *f = fopen(f_favoris, "a+");
    if (!f) { perror(f_favoris); return; }
    if (fseek(f, -1, SEEK_END) == 0) fin_ligne = fgetc(f);
    fseek(f, 0, SEEK_END);
    fprintf(f, "%s%s | %s | %s\n", fin_ligne == '\n' ? "" : "\n", a->nom, a->icone, a->commande);
    if (fclose(f)) perror(f_favoris);
}

static void lancer_appli(int k) {
    char commande[256];
    int i = k < 0 ? -1 - k : montrees[k], favori = mode == FAVORIS;
    fermer();
    if (favori) { ajouter_favori(&applis.a[i]); return; }
    snprintf(commande, sizeof commande, "exec %s", applis.a[i].commande);
    lancer(commande);
}

static void agir(const struct zone *z) {
    int action = z->action;
    if (action != a_confirmer) a_confirmer = 0;
    switch (action) {
    case A_LANCER: lancer_appli(z->i); return;
    case A_VUE: toutes = !toutes; remplir(); break;
    case A_ARRET: arret_ouvert = !arret_ouvert; break;
    case A_ETEINDRE: case A_REDEMARRER:                 /* le premier clic pose la question */
        if (!a_confirmer) { a_confirmer = action; break; }
        fermer();
        lancer(action == A_ETEINDRE ? "exec /bin/arret eteindre" : "exec /bin/arret redemarrer");
        return;
    default: return;
    }
    survol = -1;
    dessiner();
}

static void defiler(int sens) {
    if (mode != MENU && mode != FAVORIS) return;
    defile += sens * (en_liste() ? H_RANG : H_CASE);
    if (defile > fin_defile()) defile = fin_defile();
    if (defile < 0) defile = 0;
    survol = -1;
    dessiner();
}

static void choisir(int k) {            /* aux fleches ; la vue suit */
    if (!nb_montrees) return;
    choisie = k < 0 ? 0 : k >= nb_montrees ? nb_montrees - 1 : k;
    survol = -1;
    if (mode != OUTILS) {
        int y = en_liste() ? choisie * H_RANG : choisie / COLONNES * H_CASE, h = en_liste() ? H_RANG : H_CASE;
        if (y < defile) defile = y;
        if (y + h > defile + H_GRILLE) defile = y + h - H_GRILLE;
    }
    dessiner();
}

static void changer_de_cote(void) {     /* le clavier est a nous : Ctrl+Alt+L n'arrive pas au gestionnaire */
    XEvent e = { 0 };
    unsigned long cote = lire_nombre(d, racine, a_cote, XA_CARDINAL, COTE_LINUX);
    fermer();
    e.xclient.type = ClientMessage;
    e.xclient.window = racine;
    e.xclient.message_type = a_cote;
    e.xclient.format = 32;
    e.xclient.data.l[0] = cote == COTE_WINE ? COTE_LINUX : COTE_WINE;
    XSendEvent(d, racine, False, SubstructureRedirectMask | SubstructureNotifyMask, &e);
}

static void touche(XKeyEvent *e) {
    char lettres[8];
    KeySym k;
    int n = XLookupString(e, lettres, sizeof lettres, &k, NULL), rang = en_liste() || mode == OUTILS ? 1 : COLONNES;
    size_t long_ = strlen(cherche);
    if ((e->state & ControlMask) && (e->state & Mod1Mask)) {
        KeySym s = XLookupKeysym(e, 0);
        if (s == XK_l || s == XK_w) changer_de_cote();
        return;
    }
    if (k == XK_Escape) { fermer(); return; }
    if (mode == ETATS) return;
    if (k == XK_Return || k == XK_KP_Enter) { if (choisie >= 0 && choisie < nb_montrees) lancer_appli(choisie); return; }
    if (k == XK_Down) { choisir(choisie < 0 ? 0 : choisie + rang); return; }
    if (k == XK_Up) { choisir(choisie - rang); return; }
    if (k == XK_Right) { choisir(choisie + 1); return; }
    if (k == XK_Left) { choisir(choisie - 1); return; }
    if (mode == OUTILS) return;
    if (k == XK_BackSpace) {
        while (long_ > 0 && ((unsigned char)cherche[long_ - 1] & 0xC0) == 0x80) long_--;
        if (long_ > 0) long_--;
        cherche[long_] = 0;
    } else if (n == 1 && (unsigned char)lettres[0] >= ' ' && lettres[0] != 127 && long_ + 3 < sizeof cherche && !(e->state & (ControlMask | Mod1Mask))) {
        unsigned char c = (unsigned char)lettres[0];                    /* XLookupString donne du Latin-1 */
        if (c < 0x80) cherche[long_++] = (char)c;
        else { cherche[long_++] = (char)(0xC0 | c >> 6); cherche[long_++] = (char)(0x80 | (c & 63)); }
        cherche[long_] = 0;
    } else return;
    survol = -1;
    remplir();
    dessiner();
}

int main(int argc, char **argv) {
    if (argc > 1) f_menu = argv[1];
    if (argc > 2) f_favoris = argv[2];
    d = XOpenDisplay(NULL);
    if (!d) { fprintf(stderr, "lexos-menu : pas de serveur X (DISPLAY ?)\n"); return 1; }
    XSetErrorHandler(erreur);
    ecran = DefaultScreen(d);
    racine = RootWindow(d, ecran);
    largeur = DisplayWidth(d, ecran);
    hauteur = DisplayHeight(d, ecran);
    a_menu = XInternAtom(d, "_LEXOS_MENU", False);
    a_ouvert = XInternAtom(d, "_LEXOS_MENU_OUVERT", False);
    a_cote = XInternAtom(d, "_NET_CURRENT_DESKTOP", False);
    police = XftFontOpenName(d, ecran, "DejaVu Sans:pixelsize=13");
    grasse = XftFontOpenName(d, ecran, "DejaVu Sans:bold:pixelsize=14");
    if (!police || !grasse) fprintf(stderr, "lexos-menu : police DejaVu introuvable, menu sans texte\n");
    XftColorAllocName(d, DefaultVisual(d, ecran), DefaultColormap(d, ecran), "#ffffff", &blanc);
    XftColorAllocName(d, DefaultVisual(d, ecran), DefaultColormap(d, ecran), "#a5a8b0", &pale);
    XftColorAllocName(d, DefaultVisual(d, ecran), DefaultColormap(d, ecran), "#ff8a33", &orange);

    XSetWindowAttributes sa = { 0 };
    sa.override_redirect = True;            /* un menu n'est pas une fenetre a gerer */
    sa.background_pixmap = None;
    sa.event_mask = ExposureMask | ButtonPressMask | PointerMotionMask | KeyPressMask;
    fen = XCreateWindow(d, racine, 0, 0, 10, 10, 0, CopyFromParent, InputOutput, CopyFromParent, CWOverrideRedirect | CWBackPixmap | CWEventMask, &sa);
    XStoreName(d, fen, "lexos-menu");
    XDefineCursor(d, fen, XCreateFontCursor(d, XC_left_ptr));
    XSelectInput(d, racine, PropertyChangeMask);
    publier(0);
    XChangeProperty(d, racine, a_menu, XA_WINDOW, 32, PropModeReplace, (unsigned char *)&fen, 1);

    for (;;) {
        XEvent e;
        vivre();
        if (!XPending(d)) {             /* au repos, on attend sans fin */
            struct pollfd p = { ConnectionNumber(d), POLLIN, 0 };
            poll(&p, 1, en_mouvement() ? VIE_MS : -1);
            continue;
        }
        XNextEvent(d, &e);
        switch (e.type) {
        case Expose: if (e.xexpose.count == 0) dessiner(); break;
        case ClientMessage: if (e.xclient.message_type == a_menu) ouvrir((int)e.xclient.data.l[0], (Time)e.xclient.data.l[1]); break;
        case PropertyNotify: if (e.xproperty.atom == a_cote) fermer(); break;
        case MotionNotify:
            while (XCheckTypedWindowEvent(d, fen, MotionNotify, &e)) { }
            if (mode) souris(e.xmotion.x, e.xmotion.y);
            break;
        case KeyPress: if (mode) touche(&e.xkey); break;
        case ButtonPress:
            if (!mode) break;
            if (e.xbutton.x < 0 || e.xbutton.y < 0 || e.xbutton.x >= lp || e.xbutton.y >= hp) { fermer(); break; }
            if (e.xbutton.button == Button4 || e.xbutton.button == Button5) { defiler(e.xbutton.button == Button5 ? 1 : -1); break; }
            souris(e.xbutton.x, e.xbutton.y);
            if (e.xbutton.button == Button1 && survol >= 0) { struct zone z = zones[survol]; agir(&z); }
            break;
        default: break;
        }
    }
}
