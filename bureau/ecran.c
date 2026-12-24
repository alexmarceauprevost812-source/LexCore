/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - le bureau du cote Linux (lexos-ecran), au look Professionnel de lexOS-2.0 (le
 * bureau d'Alex, licence MIT), redessine ici en C, sans page web ni image de depart :
 *   - la grande horloge et la date ; un bout de script de LexOS s'ecrit derriere, tres pale ;
 *   - une tuile par ligne de /etc/lexos/bureau.conf (nom | icone | commande) : un clic la
 *     lance ; la grille se refait toute seule quand le fichier change. Quand elles n'entrent
 *     pas toutes, la roulette ou les pastilles du bas changent de page ;
 *   - en haut a droite : le bouton d'arret, qui demande de recliquer ;
 *   - la barre "chercher" : un clic, un bout du nom, Entree ; les fleches choisissent.
 * C'est une fenetre sans cadre, tout au fond, sous toutes les autres : elle n'existe que du
 * cote Linux. Cachee par une fenetre agrandie, elle ne dessine plus rien.
 * Usage : lexos-ecran [bureau.conf]     (LEXOS_CALME=1 : le script est ecrit d'un coup, sans bouger) */
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/cursorfont.h>
#include <X11/Xft/Xft.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "commun.h"
#include "dessin.h"
#include "applis.h"
#include "taches.h"

#define COLONNES  4
#define PAS_MS    70        /* une lettre du script */
#define REPOS     60        /* le script fini : autant de pas avant de recommencer */
#define RELIRE_MS 2000      /* bureau.conf a-t-il change ? */
#define MAX_TROUVES 64
#define MAX_LIGNES  9       /* dans la liste de ce qu'on a trouve */

struct zone { int x, y, l, h; };
struct trouve { char nom[64], commande[256]; const char *question; };

static const char *const code[] = {
    "#!/usr/bin/env bash",
    "# =============================================================================",
    "#  lexos-cle-memoire — une clé USB comme mémoire BONUS pour LexOS",
    "# =============================================================================",
    "set -uo pipefail",
    "",
    "CONF=\"${LEXOS_CLE_MEMOIRE_CONF:-/etc/lexos/cle-memoire}\"",
    "POINT=\"${LEXOS_CLE_MEMOIRE_POINT:-/mnt/lexos-memoire}\"",
    "ETIQUETTE=\"LEXOS-MEMOIRE\"",
    "",
    "say()  { printf '%s»%s %s\\n' \"$O\" \"$R\" \"$*\"; }",
    "die()  { printf '%s!%s %s\\n' \"$E\" \"$R\" \"$*\" >&2; exit 1; }",
    "",
    "cmd_etat() {",
    "    local u m",
    "    u=\"$(uuid_conf)\"; m=\"$(mode_conf)\"",
    "    if [[ -z \"$u\" ]]; then",
    "        echo \"  Aucune clé mémoire : LexOS utilise seulement le disque du PC.\"",
    "    elif [[ \"$m\" == fusion ]]; then",
    "        say \"Fusionnée : ton dossier = PC + clé\"",
    "    fi",
    "}",
    "",
    "case \"${1:-etat}\" in",
    "    etat|état|status)        cmd_etat ;;",
    "    preparer|préparer|setup) shift; cmd_preparer \"$@\" ;;",
    "    ejecter|éjecter|eject)   cmd_ejecter ;;",
    "    oublier|forget)          cmd_oublier ;;",
    "esac",
};
#define NB_CODE ((int)(sizeof code / sizeof *code))

static Display *d;
static int ecran, largeur, hauteur, bas;
static Window racine, bureau, liste;
static Pixmap fond, image;              /* le fond seul, et tout ce qui est dessine */
static XftDraw *dessin, *dessin_liste;
static XftFont *f_horloge, *f_date, *f_nom, *f_code, *f_dollar, *f_texte;
static XftColor blanc, orange, clair, gris, pale;
static Atom a_cote;
static const char *fichier = "/etc/lexos/bureau.conf";
static char *contenu;
static struct entrees tuiles;
static struct zone z_horloge, z_date, z_chercher, z_arret;
static int page;
static int survol = -1;
static int calme, visible, montre;      /* visible : au moins un bout n'est pas recouvert */
static int c_ligne, c_octet, c_col, c_repos;        /* ou en est le script */
static char heure[16], jour[48];

enum { RIEN, CHERCHER, ARRET };
static int actif;                       /* on tape dans la barre "chercher", ou le menu d'arret est ouvert */
static char cherche[48];
static struct trouve toutes[MAX_TROUVES];
static int nb_toutes, trouves[MAX_TROUVES], nb_trouves, choisi, a_confirmer = -1;

static int erreur(Display *dd, XErrorEvent *e) { (void)dd; (void)e; return 0; }

static int e(int n) {                   /* une mesure de l'ecran de 1024 x 768, pour cet ecran-ci */
    int h = hauteur > 1600 ? 1600 : hauteur;
    return n * h / 768;
}

/* La grille : quatre colonnes entre la marge de gauche et la place du dock. */
static int gauche(void) { return 31 * largeur / 1024; }
static int droite(void) { return largeur - e(132); }
static int cote_tuile(void) { return e(72); }
static int par_page(void) { return (z_chercher.y - e(178)) / e(111) * COLONNES; }
static int nb_pages(void) { return tuiles.nb ? (tuiles.nb - 1) / par_page() + 1 : 1; }
static int nb_visibles(void) {          /* sur cette page */
    int reste = tuiles.nb - page * par_page();
    return reste < par_page() ? reste : par_page();
}
static struct entree *entree(int i) { return &tuiles.t[page * par_page() + i]; }
static struct zone tuile(int i) {
    int pas = (droite() - gauche() + e(16)) / COLONNES, t = cote_tuile();
    return (struct zone){ gauche() + (pas - e(16)) / 2 + i % COLONNES * pas - t / 2, e(178) + i / COLONNES * e(111), t, t };
}
static int dans(struct zone z, int x, int y) { return x >= z.x && x < z.x + z.l && y >= z.y && y < z.y + z.h; }
static int touche_zone(struct zone a, struct zone b) {
    return a.x < b.x + b.l && b.x < a.x + a.l && a.y < b.y + b.h && b.y < a.y + a.h;
}
static int tuile_sous(int x, int y) {
    for (int i = 0; i < nb_visibles(); i++) if (dans(tuile(i), x, y)) return i;
    return -1;
}

static int mesurer(XftFont *f, const char *t) {
    XGlyphInfo m;
    XftTextExtentsUtf8(d, f, (const FcChar8 *)t, (int)strlen(t), &m);
    return m.xOff;
}

static void ecrire(XftDraw *ou, XftFont *f, XftColor *c, int x, int base, const char *t) {
    XftDrawStringUtf8(ou, c, f, x, base, (const FcChar8 *)t, (int)strlen(t));
}

static struct toile prendre(struct zone z) {        /* le fond, sous z */
    struct toile t = { z.l, z.h, calloc((size_t)z.l * (size_t)z.h, 3) };
    if (!t.rvb) { fprintf(stderr, "lexos-ecran : plus de memoire\n"); exit(1); }
    recevoir_toile(d, &t, fond, z.x, z.y);
    return t;
}

static void rendre(struct toile *t, struct zone z) {
    envoyer_toile_a(d, t, image, DefaultGC(d, ecran), z.x, z.y);
    free(t->rvb);
}

static void montrer_zone(struct zone z) {
    XCopyArea(d, image, bureau, DefaultGC(d, ecran), z.x, z.y, (unsigned)z.l, (unsigned)z.h, z.x, z.y);
}

static struct zone zone_nom(int i, char *nom, size_t place) {      /* le nom, en petites lettres, coupe s'il est trop long */
    struct zone t = tuile(i);
    int pas = (droite() - gauche() + e(16)) / COLONNES, n = (int)strlen(entree(i)->nom);
    snprintf(nom, place, "%s", entree(i)->nom);
    while (n > 1 && mesurer(f_nom, nom) > pas - e(12)) {
        do n--; while (n > 1 && ((unsigned char)entree(i)->nom[n] & 0xC0) == 0x80);
        snprintf(nom, place, "%.*s…", n, entree(i)->nom);
    }
    int l = mesurer(f_nom, nom);
    return (struct zone){ t.x + t.l / 2 - l / 2, t.y + t.h + e(6), l, e(20) };
}

static void dessiner_tuile(int i) {
    struct entree *t = entree(i);
    struct zone z = tuile(i);
    struct toile o = prendre(z);
    int c = t->icone.rvba ? t->icone.c : e(34), x = (z.l - c) / 2;
    char nom[256];
    rect_rond(&o, 0, 0, z.l, z.h, z.l * 26 / 100, i == survol ? 0x9a4a1e : 0x262626, 0x141414, 255);
    if (!t->icone.rvba)                 /* pas d'image : un carre de couleur et la premiere lettre */
        rect_rond(&o, x, x, c, c, 8, (unsigned)(t->r << 16 | t->v << 8 | t->b), (unsigned)(t->r << 16 | t->v << 8 | t->b), 255);
    poser_icone(&o, &t->icone, x, x, 0, z.h, t->absente ? 90 : 255);
    rendre(&o, z);
    struct zone n = zone_nom(i, nom, sizeof nom);
    ecrire(dessin, f_nom, t->absente ? &gris : &clair, n.x, n.y + f_nom->ascent, nom);
    if (!t->icone.rvba) {
        char une[8] = "";
        int k = 1;
        while (((unsigned char)t->nom[k] & 0xC0) == 0x80) k++;
        snprintf(une, sizeof une, "%.*s", k, t->nom);
        ecrire(dessin, f_dollar, &blanc, z.x + (z.l - mesurer(f_dollar, une)) / 2, z.y + z.h / 2 + f_dollar->ascent / 3, une);
    }
}

static void dessiner_arret(void) {
    struct toile o = prendre(z_arret);
    struct icone ic = lire_icone(ICONES "l-arret.pam", e(20));
    rect_rond(&o, 0, 0, z_arret.l, z_arret.h, e(12), actif == ARRET ? 0xff6a1a : 0x262626, 0x0e0e0e, 255);
    poser_icone(&o, &ic, (z_arret.l - ic.c) / 2, (z_arret.h - ic.c) / 2, 0, z_arret.h, 255);
    free(ic.rvba);
    rendre(&o, z_arret);
}

/* Une pastille par page, au milieu, en bas ; celle de la page montree est longue et orange. */
static struct zone pastille(int k) {
    int l = e(34), c = e(12), pas = c + e(10), total = nb_pages() * pas - e(10) + l - c;
    int x = z_chercher.x + (z_chercher.l - total) / 2 + k * pas + (k > page ? l - c : 0);
    return (struct zone){ x, bas - e(28), k == page ? l : c, c };
}

static void dessiner_pastilles(void) {
    for (int k = 0; k < nb_pages(); k++) {
        struct zone z = pastille(k);
        struct toile o = prendre(z);
        unsigned c = k == page ? 0xff6a1a : 0x3a3a3a;
        rect_rond(&o, 0, 0, z.l, z.h, z.h / 2, c, c, 255);
        rendre(&o, z);
    }
}

static struct zone fleche(void) {       /* le bouton rond, au bout de la barre */
    int l = e(48), h = e(44);
    return (struct zone){ z_chercher.x + z_chercher.l - e(8) - l, z_chercher.y + (z_chercher.h - h) / 2, l, h };
}

static void dessiner_chercher(void) {
    struct zone z = z_chercher, b = fleche();
    struct toile o = prendre(z);
    rect_rond(&o, 0, 0, z.l, z.h, z.h / 2, actif == CHERCHER ? 0xff6a1a : 0x262626, 0x0c0c0c, 255);
    rect_rond(&o, b.x - z.x, b.y - z.y, b.l, b.h, e(16), 0x7a2a06, 0x7a2a06, 255);
    struct icone ic = lire_icone(ICONES "l-fleche.pam", e(22));
    poser_icone(&o, &ic, b.x - z.x + (b.l - ic.c) / 2, b.y - z.y + (b.h - ic.c) / 2, 0, z.h, 255);
    free(ic.rvba);
    rendre(&o, z);
    int x = z.x + e(24), base = z.y + (z.h + f_texte->ascent - f_texte->descent) / 2;
    ecrire(dessin, f_dollar, &orange, x, z.y + (z.h + f_dollar->ascent - f_dollar->descent) / 2, "$");
    x += mesurer(f_dollar, "$") + e(12);
    if (actif != CHERCHER) { ecrire(dessin, f_texte, &gris, x, base, "chercher une application…"); return; }
    ecrire(dessin, f_texte, &blanc, x, base, cherche);
    XSetForeground(d, DefaultGC(d, ecran), orange.pixel);
    XFillRectangle(d, image, DefaultGC(d, ecran), x + mesurer(f_texte, cherche) + 2, base - f_texte->ascent + 2, (unsigned)e(9),
                   (unsigned)(f_texte->ascent + f_texte->descent - 4));
}

/* L'horloge, lettre par lettre (un peu ecartees), et la date. Vrai si elles ont change. */
static int lire_heure(void) {
    static const char *const jours[] = { "dim.", "lun.", "mar.", "mer.", "jeu.", "ven.", "sam." };
    static const char *const mois[] = { "janv.", "févr.", "mars", "avr.", "mai", "juin", "juill.", "août", "sept.", "oct.", "nov.", "déc." };
    char h[sizeof heure], j[sizeof jour];
    time_t t = time(NULL);
    struct tm *m = localtime(&t);
    if (!m) return 0;
    snprintf(h, sizeof h, "%02d:%02d", m->tm_hour % 24, m->tm_min % 60);
    snprintf(j, sizeof j, "%s %d %s", jours[m->tm_wday % 7], m->tm_mday, mois[m->tm_mon % 12]);
    if (!strcmp(h, heure) && !strcmp(j, jour)) return 0;
    strcpy(heure, h);
    strcpy(jour, j);
    return 1;
}

static void dessiner_heure(void) {
    GC gc = DefaultGC(d, ecran);
    XCopyArea(d, fond, image, gc, z_horloge.x, z_horloge.y, (unsigned)z_horloge.l, (unsigned)z_horloge.h, z_horloge.x, z_horloge.y);
    XCopyArea(d, fond, image, gc, z_date.x, z_date.y, (unsigned)z_date.l, (unsigned)z_date.h, z_date.x, z_date.y);
    int x = gauche();
    for (const char *p = heure; *p; p++) {
        char lettre[2] = { *p, 0 };
        ecrire(dessin, f_horloge, &blanc, x, e(92), lettre);
        x += mesurer(f_horloge, lettre) + e(2);
    }
    ecrire(dessin, f_date, &blanc, droite() - mesurer(f_date, "$ date"), e(42), "$ date");
    ecrire(dessin, f_date, &orange, droite() - mesurer(f_date, jour), e(71), jour);
}

/* Une case du script est-elle libre (rien de dessine par-dessus) ? */
static int libre(struct zone c) {
    char nom[256];
    if (touche_zone(c, z_horloge) || touche_zone(c, z_date) || touche_zone(c, z_chercher) || touche_zone(c, z_arret)) return 0;
    for (int i = 0; i < nb_visibles(); i++)
        if (touche_zone(c, tuile(i)) || touche_zone(c, zone_nom(i, nom, sizeof nom))) return 0;
    return c.x + c.l < droite();
}

static struct zone case_code(void) {
    int l = mesurer(f_code, "M"), h = e(21);
    return (struct zone){ e(34) + c_col * l, e(40) + c_ligne * h, l, h };
}

static void curseur(int pose) {
    struct zone c = case_code();
    GC gc = DefaultGC(d, ecran);
    if (!libre(c)) return;
    if (pose) { XSetForeground(d, gc, pale.pixel); XFillRectangle(d, image, gc, c.x, c.y + 2, (unsigned)c.l, (unsigned)(c.h - 4)); }
    else XCopyArea(d, fond, image, gc, c.x, c.y, (unsigned)c.l, (unsigned)c.h, c.x, c.y);
    if (montre) montrer_zone(c);
}

/* La lettre suivante du script. 0 : il est fini (ou il est rendu en bas). */
static int une_lettre(void) {
    struct zone c = case_code();
    if (c_ligne >= NB_CODE || c.y + c.h > z_chercher.y) return 0;
    const char *t = code[c_ligne] + c_octet;
    if (!*t) { c_ligne++; c_octet = c_col = 0; return 1; }
    int n = 1;
    while (((unsigned char)t[n] & 0xC0) == 0x80) n++;
    if (*t != ' ' && libre(c)) {
        XftDrawStringUtf8(dessin, &pale, f_code, c.x, c.y + (c.h + f_code->ascent - f_code->descent) / 2, (const FcChar8 *)t, n);
        if (montre) montrer_zone(c);
    }
    c_octet += n;
    c_col++;
    return 1;
}

static void tout_dessiner(void) {
    int etait = montre, l = c_ligne, o = c_octet;
    montre = 0;                         /* une seule copie, a la fin */
    XCopyArea(d, fond, image, DefaultGC(d, ecran), 0, 0, (unsigned)largeur, (unsigned)bas, 0, 0);
    c_ligne = c_octet = c_col = 0;
    while ((calme || c_ligne < l || (c_ligne == l && c_octet < o)) && une_lettre()) { }
    if (!calme) curseur(1);
    for (int i = 0; i < nb_visibles(); i++) dessiner_tuile(i);
    dessiner_heure();
    dessiner_arret();
    dessiner_chercher();
    dessiner_pastilles();
    montre = etait;
    montrer_zone((struct zone){ 0, 0, largeur, bas });
}

static void ecrire_script(void) {       /* un pas de l'animation */
    if (c_repos) {
        if (--c_repos == 0) { c_ligne = c_octet = c_col = 0; tout_dessiner(); }
        return;
    }
    curseur(0);
    if (!une_lettre()) c_repos = REPOS;
    else curseur(1);
}

/* --- Chercher --- */

static void ajouter_trouve(const char *nom, const char *commande, const char *question) {
    char a[64], b[64];
    if (nb_toutes == MAX_TROUVES || est_absente(commande)) return;
    simplifier(nom, a, sizeof a);
    for (int i = 0; i < nb_toutes; i++) {           /* deja la, sous le meme nom */
        simplifier(toutes[i].nom, b, sizeof b);
        if (!strcmp(a, b)) return;
    }
    struct trouve *t = &toutes[nb_toutes++];
    snprintf(t->nom, sizeof t->nom, "%s", nom);
    snprintf(t->commande, sizeof t->commande, "%s", commande);
    t->question = question;
}

static void ajouter_du_menu(int i) {
    char commande[256];
    snprintf(commande, sizeof commande, "%s %s", applis[i].chemin, applis[i].argument ? applis[i].argument : "");
    ajouter_trouve(applis[i].nom, commande, applis[i].question);
}

/* Les tuiles, le dock, puis le menu de tout LexOS (les deux cotes) ; Eteindre a la fin. */
static void tout_lister(void) {
    struct entrees dock = { NULL, 0 };
    char *t = lire_fichier("/etc/lexos/dock-linux.conf");
    nb_toutes = 0;
    for (int i = 0; i < tuiles.nb; i++) ajouter_trouve(tuiles.t[i].nom, tuiles.t[i].commande, NULL);
    lire_entrees("lexos-ecran", t, &dock, 1);
    for (int i = 0; i < dock.nb; i++) ajouter_trouve(dock.t[i].nom, dock.t[i].commande, NULL);
    lire_entrees("lexos-ecran", NULL, &dock, 1);
    free(dock.t);
    free(t);
    for (int i = NB_APPLIS - 1; i >= 0; i--) ajouter_du_menu(i);
}

static int ligne_liste(void) { return e(32); }
static int largeur_liste(void) { return actif == ARRET ? e(230) : z_chercher.l / 2; }

static void dessiner_liste(void) {
    GC gc = DefaultGC(d, ecran);
    int h = ligne_liste(), l = largeur_liste(), debut = choisi >= MAX_LIGNES ? choisi - MAX_LIGNES + 1 : 0;
    for (int i = 0; i < nb_trouves && i < MAX_LIGNES; i++) {
        int k = debut + i, lui = k == choisi;
        XSetForeground(d, gc, couleur(d, lui ? "#7a2a06" : "#141414"));
        XFillRectangle(d, liste, gc, 0, i * h, (unsigned)l, (unsigned)h);
        struct trouve *t = &toutes[trouves[k]];
        ecrire(dessin_liste, f_nom, lui ? &blanc : &clair, e(24), i * h + (h + f_nom->ascent - f_nom->descent) / 2,
               k == a_confirmer ? t->question : t->nom);
    }
}

static void montrer_actif(void) {
    dessiner_chercher();
    dessiner_arret();
    montrer_zone(z_chercher);
    montrer_zone(z_arret);
}

static void chercher(void) {
    char bout[64], nom[64];
    simplifier(cherche, bout, sizeof bout);
    nb_trouves = choisi = 0;
    a_confirmer = -1;
    for (int debut = 1; debut >= 0; debut--)        /* d'abord les noms qui commencent par ce bout */
        for (int i = 0; i < nb_toutes; i++) {
            simplifier(toutes[i].nom, nom, sizeof nom);
            char *ou = strstr(nom, bout);
            if (ou && (ou == nom) == debut) trouves[nb_trouves++] = i;
        }
    int n = nb_trouves < MAX_LIGNES ? nb_trouves : MAX_LIGNES, h = n * ligne_liste(), l = largeur_liste();
    if (n) {
        if (actif == ARRET) XMoveResizeWindow(d, liste, z_arret.x + z_arret.l - l - 2, z_arret.y + z_arret.h + e(8), (unsigned)l, (unsigned)h);
        else XMoveResizeWindow(d, liste, z_chercher.x + e(20), z_chercher.y - h - e(8), (unsigned)l, (unsigned)h);
        XMapRaised(d, liste);
        dessiner_liste();
    } else XUnmapWindow(d, liste);
    montrer_actif();
}

static void fermer(void) {
    if (!actif) return;
    actif = RIEN;
    XUngrabPointer(d, CurrentTime);
    XUngrabKeyboard(d, CurrentTime);
    XUnmapWindow(d, liste);
    montrer_actif();
}

static void ouvrir(int quoi, Time quand) {
    /* tout vient ici : un clic a cote ferme, et le clavier ecrit dans la barre */
    if (XGrabPointer(d, bureau, True, ButtonPressMask | PointerMotionMask, GrabModeAsync, GrabModeAsync, None, None, quand) != GrabSuccess) return;
    if (XGrabKeyboard(d, bureau, False, GrabModeAsync, GrabModeAsync, quand) != GrabSuccess) { XUngrabPointer(d, CurrentTime); return; }
    actif = quoi;
    cherche[0] = 0;
    if (quoi == CHERCHER) tout_lister();
    else {
        nb_toutes = 0;                  /* seulement ce qui ferme tout */
        for (int i = 0; i < NB_APPLIS; i++) if (applis[i].question) ajouter_du_menu(i);
    }
    chercher();
}

static void choisir(int k) {
    if (k < 0 || k >= nb_trouves) return;
    struct trouve *t = &toutes[trouves[k]];
    choisi = k;
    if (t->question && a_confirmer != k) { a_confirmer = k; dessiner_liste(); return; }
    fermer();
    lancer(t->commande);
}

static void touche(XKeyEvent *ev) {
    char lettres[8];
    KeySym k;
    int n = XLookupString(ev, lettres, sizeof lettres, &k, NULL);
    if (!actif) return;
    if (k == XK_Escape) fermer();
    else if (k == XK_Return || k == XK_KP_Enter) choisir(choisi);
    else if (k == XK_Down || k == XK_Up) {
        int c = choisi + (k == XK_Down ? 1 : -1);
        if (c >= 0 && c < nb_trouves) { choisi = c; a_confirmer = -1; dessiner_liste(); }
    } else if (actif == CHERCHER && taper(cherche, sizeof cherche, k, lettres, n, ev->state)) chercher();
}

static void changer_page(int p) {
    if (p < 0 || p >= nb_pages() || p == page) return;
    page = p;
    survol = -1;
    tout_dessiner();
}

static void clic(XButtonEvent *ev) {
    if (!actif && ev->window == bureau && (ev->button == Button4 || ev->button == Button5)) changer_page(page + (ev->button == Button5 ? 1 : -1));
    if (ev->button != Button1) return;
    if (ev->window == liste) {
        choisir((choisi >= MAX_LIGNES ? choisi - MAX_LIGNES + 1 : 0) + ev->y / ligne_liste());
        return;
    }
    if (actif) {
        if (actif == CHERCHER && dans(fleche(), ev->x, ev->y)) choisir(choisi);
        else if (actif == ARRET || !dans(z_chercher, ev->x, ev->y)) fermer();
        return;
    }
    int i = tuile_sous(ev->x, ev->y);
    if (i >= 0) lancer(entree(i)->commande);
    else if (dans(z_chercher, ev->x, ev->y)) ouvrir(CHERCHER, ev->time);
    else if (dans(z_arret, ev->x, ev->y)) ouvrir(ARRET, ev->time);
    else for (int k = 0; k < nb_pages(); k++) if (dans(pastille(k), ev->x, ev->y)) { changer_page(k); break; }
}

static void survoler(int i) {
    int avant = survol;
    if (i == survol) return;
    survol = i;
    if (avant >= 0 && avant < nb_visibles()) { dessiner_tuile(avant); montrer_zone(tuile(avant)); }
    if (i >= 0) { dessiner_tuile(i); montrer_zone(tuile(i)); }
}

static int relire(void) {               /* vrai si bureau.conf a change */
    char *t = lire_fichier(fichier);
    if (!t || (contenu && !strcmp(t, contenu))) { free(t); return 0; }
    free(contenu);
    contenu = t;
    lire_entrees("lexos-ecran", contenu, &tuiles, e(34));
    survol = -1;
    if (page >= nb_pages()) page = nb_pages() - 1;
    return 1;
}

static void suivre_cote(void) {
    montre = lire_nombre(d, racine, a_cote, XA_CARDINAL, COTE_LINUX) == COTE_LINUX;
    if (montre) XMapWindow(d, bureau);
    else { fermer(); visible = 0; XUnmapWindow(d, bureau); }
}

static XftFont *police(const char *nom, int gras, double taille) {
    XftFont *f = XftFontOpen(d, ecran, XFT_FAMILY, XftTypeString, nom, XFT_WEIGHT, XftTypeInteger, gras ? XFT_WEIGHT_BOLD : XFT_WEIGHT_MEDIUM,
                             XFT_PIXEL_SIZE, XftTypeDouble, taille * e(768) / 768, NULL);
    FcChar8 *famille = NULL;
    if (!f) { fprintf(stderr, "lexos-ecran : aucune police\n"); exit(1); }
    if (FcPatternGetString(f->pattern, FC_FAMILY, 0, &famille) != FcResultMatch || strcmp((char *)famille, nom))
        fprintf(stderr, "lexos-ecran : police %s introuvable\n", nom);
    return f;
}

int main(int argc, char **argv) {
    if (argc > 1) fichier = argv[1];
    calme = getenv("LEXOS_CALME") != NULL;
    d = XOpenDisplay(NULL);
    if (!d) { fprintf(stderr, "lexos-ecran : pas de serveur X (DISPLAY ?)\n"); return 1; }
    ecran = DefaultScreen(d);
    racine = RootWindow(d, ecran);
    largeur = DisplayWidth(d, ecran);
    hauteur = DisplayHeight(d, ecran);
    bas = hauteur;                      /* pas de barre de ce cote */
    a_cote = XInternAtom(d, "_NET_CURRENT_DESKTOP", False);
    f_horloge = police("Audiowide", 1, 92);
    f_date = police("JetBrains Mono", 0, 18.5);
    f_nom = police("JetBrains Mono", 0, 13);
    f_code = police("JetBrains Mono", 0, 12.5);
    f_dollar = police("JetBrains Mono", 1, 22);
    f_texte = police("JetBrains Mono", 0, 17);
    Visual *visuel = DefaultVisual(d, ecran);
    Colormap cmap = DefaultColormap(d, ecran);
    XftColorAllocName(d, visuel, cmap, "#ffffff", &blanc);
    XftColorAllocName(d, visuel, cmap, "#ff6a1a", &orange);
    XftColorAllocName(d, visuel, cmap, "#d6d6d6", &clair);
    XftColorAllocName(d, visuel, cmap, "#9a9a9a", &gris);
    XftColorAllocName(d, visuel, cmap, "#29282a", &pale);       /* #b8b8bc a 16 %, sur le fond */

    z_chercher = (struct zone){ gauche(), bas - e(94), droite() - gauche(), e(54) };
    z_arret = (struct zone){ droite() - e(38), e(88), e(38), e(38) };
    z_horloge = (struct zone){ gauche(), e(20), 5 * e(2) + mesurer(f_horloge, "00:00") + e(12), e(80) };
    z_date = (struct zone){ droite() - e(190), e(22), e(190), e(58) };

    Pixmap de_racine = (Pixmap)lire_nombre(d, racine, XInternAtom(d, FOND_LINUX, False), XA_PIXMAP, None);
    XSetWindowAttributes sa = { 0 };
    sa.override_redirect = True;                /* ni cadre, ni place dans la liste des fenetres */
    sa.background_pixmap = None;
    sa.cursor = XCreateFontCursor(d, XC_left_ptr);
    sa.event_mask = ExposureMask | ButtonPressMask | PointerMotionMask | LeaveWindowMask | KeyPressMask | VisibilityChangeMask;
    bureau = XCreateWindow(d, racine, 0, 0, (unsigned)largeur, (unsigned)bas, 0, CopyFromParent, InputOutput, CopyFromParent,
                           CWOverrideRedirect | CWBackPixmap | CWCursor | CWEventMask, &sa);
    XStoreName(d, bureau, "lexos-ecran");
    XLowerWindow(d, bureau);
    fond = XCreatePixmap(d, bureau, (unsigned)largeur, (unsigned)bas, (unsigned)DefaultDepth(d, ecran));
    image = XCreatePixmap(d, bureau, (unsigned)largeur, (unsigned)bas, (unsigned)DefaultDepth(d, ecran));
    GC gc = DefaultGC(d, ecran);
    XSetGraphicsExposures(d, gc, False);
    XSetForeground(d, gc, couleur(d, "#0b0b0c"));
    XFillRectangle(d, fond, gc, 0, 0, (unsigned)largeur, (unsigned)bas);
    XSync(d, False);
    XSetErrorHandler(erreur);
    if (de_racine) XCopyArea(d, de_racine, fond, gc, 0, 0, (unsigned)largeur, (unsigned)bas, 0, 0);
    dessin = XftDrawCreate(d, image, visuel, cmap);
    sa.border_pixel = couleur(d, "#262626");
    sa.background_pixel = couleur(d, "#141414");
    sa.event_mask = ExposureMask | ButtonPressMask;
    liste = XCreateWindow(d, racine, 0, 0, 10, 10, 1, CopyFromParent, InputOutput, CopyFromParent,
                          CWOverrideRedirect | CWBackPixel | CWBorderPixel | CWCursor | CWEventMask, &sa);
    dessin_liste = XftDrawCreate(d, liste, visuel, cmap);

    relire();
    if (!tuiles.nb) fprintf(stderr, "lexos-ecran : aucune application dans %s\n", fichier);
    lire_heure();
    tout_dessiner();
    XSelectInput(d, racine, PropertyChangeMask);
    suivre_cote();

    int attendu = 0;                    /* depuis combien de ms on n'a pas relu bureau.conf */
    for (;;) {
        while (XPending(d)) {
            XEvent ev;
            XNextEvent(d, &ev);
            switch (ev.type) {
            case Expose:
                if (ev.xexpose.window == liste) { if (ev.xexpose.count == 0) dessiner_liste(); }
                else montrer_zone((struct zone){ ev.xexpose.x, ev.xexpose.y, ev.xexpose.width, ev.xexpose.height });
                break;
            case VisibilityNotify:
                visible = ev.xvisibility.state != VisibilityFullyObscured;
                break;
            case PropertyNotify:
                if (ev.xproperty.atom == a_cote) suivre_cote();
                break;
            case ButtonPress: clic(&ev.xbutton); break;
            case KeyPress: touche(&ev.xkey); break;
            case MotionNotify: if (ev.xmotion.window == bureau) survoler(actif ? -1 : tuile_sous(ev.xmotion.x, ev.xmotion.y)); break;
            case LeaveNotify: if (ev.xcrossing.mode == NotifyNormal) survoler(-1); break;
            default: break;
            }
        }
        if (lire_heure()) { dessiner_heure(); if (montre) { montrer_zone(z_horloge); montrer_zone(z_date); } }
        XFlush(d);
        if (XEventsQueued(d, QueuedAlready)) continue;
        int anime = montre && visible && !calme, minute = (60 - (int)(time(NULL) % 60)) * 1000;
        int attente = anime ? PAS_MS : montre && RELIRE_MS < minute ? RELIRE_MS : minute;
        struct pollfd p = { ConnectionNumber(d), POLLIN, 0 };
        if (poll(&p, 1, attente) != 0) continue;
        if (anime) ecrire_script();
        attendu += attente;
        if (montre && attendu >= RELIRE_MS) { attendu = 0; if (!actif && relire()) tout_dessiner(); }
    }
}
