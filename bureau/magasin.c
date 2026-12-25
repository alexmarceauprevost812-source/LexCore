/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - le magasin d'applications du cote Wine (lexos-magasin) :
 *   - les applications du catalogue (/etc/lexos/magasin.conf), par categories, avec une recherche ;
 *   - un bouton par application : « Ouvrir » si elle est la ; « Installer » si son installateur
 *     est dans le dossier du magasin (un deuxieme clic confirme) ; « Pas ici » sinon ;
 *   - « Bientot » : une application qui attend quelque chose que LexCore n'a pas encore ;
 *   - « Mes ajouts » : les autres .exe poses dans le dossier.
 * LexCore n'a pas encore de reseau : le magasin ne telecharge rien, et il le dit. Il ne montre
 * comme installee qu'une application dont le programme est vraiment sur le disque.
 * Au repos, il dort ; il regarde le disque aux 2 secondes seulement pendant une installation.
 * Usage : lexos-magasin [magasin.conf]
 * LEXOS_MAGASIN et LEXOS_DISQUE_C changent les deux dossiers (pour les essais). */
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/cursorfont.h>
#include <X11/keysym.h>
#include <X11/Xft/Xft.h>
#include <dirent.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include "commun.h"
#include "dessin.h"
#include "applis.h"

#define L         760
#define H         478
#define L_COTE    158     /* la colonne des categories */
#define Y_CARTES  74
#define L_CARTE   284
#define H_CARTE   106
#define ECART     12
#define RANGS     3       /* les rangees de cartes qu'on voit */
#define Y_BAS     (H - 48)
#define X_CARTES  (L_COTE + 10)
#define ICONE     48
#define L_BOUTON  92
#define H_BOUTON  28
#define X_CHERCHE (L - 262)
#define L_CHERCHE 250
#define MAX_APP   128
#define MAX_CAT   10
#define PATIENCE  900     /* secondes : apres, on n'attend plus l'installation */

enum { ABSENTE, A_INSTALLER, PRETE, EN_COURS, BIENTOT };
static struct app {
    char *nom, *categorie, *licence, *installateur, *programme, *description;    /* les deux du milieu : des chemins complets */
    char *attend;                       /* ce qui lui manque ; NULL : rien */
    char cherche[512];
    struct icone icone;
    int r, v, b, etat, ajout;
    time_t lancee;
} apps[MAX_APP];
static int nb_apps;

static Display *d;
static int ecran;
static Window fen;
static Pixmap image;
static XftDraw *dessin;
static XftFont *police, *grasse, *titre, *lettre;
static XftColor blanc, pale, gris, orange, noir;
static struct toile toile = { L, H, NULL };

static const char *dossier = "/usr/share/lexos/magasin", *disque_c = "/home/wine/.wine/drive_c";
static char categories[MAX_CAT][64];
static int nb_categories, categorie;    /* 0 : toutes ; 1 : installees */
static int vues[MAX_APP], nb_vues;      /* les applications montrees, dans l'ordre */
static int choisie = -1, haut, confirme = -1, survol = -1, survol_bouton;
static char texte_cherche[48], message[256];

static int erreur(Display *dd, XErrorEvent *e) { (void)dd; (void)e; return 0; }

/* ---- le catalogue ---- */

/* Le chemin complet de ce que dit le catalogue ; NULL pour "-". */
static char *chemin(const char *s) {
    char t[1024];
    if (!strcmp(s, "-") || !*s) return NULL;
    if (*s == '/') snprintf(t, sizeof t, "%s", s);
    else if ((s[0] == 'C' || s[0] == 'c') && s[1] == ':') {
        snprintf(t, sizeof t, "%s/%s", disque_c, s + 2 + (s[2] == '/' || s[2] == '\\'));
        for (char *p = t + strlen(disque_c); *p; p++) if (*p == '\\') *p = '/';
    } else snprintf(t, sizeof t, "%s/%s", dossier, s);
    return strdup(t);
}

static int est_la(const char *c) { return c && access(c, R_OK) == 0; }

static void voir_etat(struct app *a) {
    if (a->attend) a->etat = BIENTOT;
    else if (est_la(a->programme)) a->etat = PRETE;
    else if (a->etat == EN_COURS && time(NULL) - a->lancee < PATIENCE) return;
    else a->etat = est_la(a->installateur) ? A_INSTALLER : ABSENTE;
}

static struct app *ajouter(const char *nom, const char *cat, const char *icone, const char *licence, char *inst, char *prog, const char *desc) {
    if (nb_apps == MAX_APP) { free(inst); free(prog); return NULL; }
    struct app *a = &apps[nb_apps];
    char tout[512], fichier[512];
    unsigned c = 0x3a3d44;
    memset(a, 0, sizeof *a);
    a->nom = strdup(nom); a->categorie = strdup(cat); a->licence = strdup(licence); a->description = strdup(desc);
    a->installateur = inst; a->programme = prog;
    if (!a->nom || !a->categorie || !a->licence || !a->description) return NULL;
    if (*icone == '#') sscanf(icone + 1, "%6x", &c);
    else { snprintf(fichier, sizeof fichier, ICONES "%s.pam", icone); a->icone = lire_icone(fichier, ICONE); }
    a->r = c >> 16 & 255; a->v = c >> 8 & 255; a->b = c & 255;
    snprintf(tout, sizeof tout, "%s %s %s", nom, cat, desc);
    simplifier(tout, a->cherche, sizeof a->cherche);
    voir_etat(a);
    nb_apps++;
    return a;
}

static void lire_catalogue(const char *fichier) {
    char *texte = lire_fichier(fichier), *suite = NULL;
    for (char *l = texte ? strtok_r(texte, "\n", &suite) : NULL; l; l = strtok_r(NULL, "\n", &suite)) {
        char *m[7] = { l };
        int n = 1;
        l = nettoyer(l);
        if (*l == '#' || !*l) continue;
        m[0] = l;
        for (char *p = l; *p && n < 7; p++) if (*p == '|') { *p = 0; m[n++] = p + 1; }
        if (n < 7) { fprintf(stderr, "lexos-magasin : ligne ignoree (il faut 7 morceaux) : %s\n", l); continue; }
        for (int i = 0; i < 7; i++) m[i] = nettoyer(m[i]);
        int plus_tard = *m[5] == '?';
        struct app *a = ajouter(m[0], m[1], m[2], m[3], chemin(m[4]), plus_tard ? NULL : chemin(m[5]), m[6]);
        if (a && plus_tard) { a->attend = strdup(nettoyer(m[5] + 1)); voir_etat(a); }
    }
    free(texte);
}

static int connue(const char *c) {
    for (int i = 0; i < nb_apps; i++)
        if ((apps[i].installateur && !strcmp(apps[i].installateur, c)) || (apps[i].programme && !strcmp(apps[i].programme, c))) return 1;
    return 0;
}

static int par_nom(const struct dirent **a, const struct dirent **b) { return strcasecmp((*a)->d_name, (*b)->d_name); }
static int est_exe(const struct dirent *e) {
    size_t n = strlen(e->d_name);
    return n > 4 && e->d_name[0] != '.' && !strcasecmp(e->d_name + n - 4, ".exe");
}

/* Les .exe du dossier que le catalogue ne connait pas ; ceux qui sont partis s'en vont. */
static void lire_ajouts(void) {
    struct dirent **liste = NULL;
    int n = scandir(dossier, &liste, est_exe, par_nom), reste = 0;
    for (int i = 0; i < nb_apps; i++) {
        if (apps[i].ajout && !est_la(apps[i].programme)) {
            struct app *a = &apps[i];
            free(a->nom); free(a->categorie); free(a->licence); free(a->description); free(a->programme); free(a->icone.rvba);
            continue;
        }
        if (reste != i) apps[reste] = apps[i];
        reste++;
    }
    nb_apps = reste;
    for (int i = 0; i < n; i++) {
        char *c = chemin(liste[i]->d_name), nom[256];
        if (c && !connue(c)) {
            snprintf(nom, sizeof nom, "%.*s", (int)strlen(liste[i]->d_name) - 4, liste[i]->d_name);
            struct app *a = ajouter(nom, "Mes ajouts", "programmes", "inconnue : regarde sur son site", NULL, c, "Un programme que tu as mis dans le dossier du magasin.");
            if (a) a->ajout = 1;
        } else free(c);
        free(liste[i]);
    }
    free(liste);
}

static void lire_categories(void) {
    char avant[64];
    snprintf(avant, sizeof avant, "%s", categorie < nb_categories ? categories[categorie] : "");
    snprintf(categories[0], sizeof *categories, "Toutes");
    snprintf(categories[1], sizeof *categories, "Installées");
    nb_categories = 2;
    for (int i = 0; i < nb_apps; i++) {
        int j = 2;
        while (j < nb_categories && strcmp(categories[j], apps[i].categorie)) j++;
        if (j == nb_categories && j < MAX_CAT) snprintf(categories[nb_categories++], sizeof *categories, "%s", apps[i].categorie);
    }
    for (categorie = nb_categories - 1; categorie > 0 && strcmp(categories[categorie], avant); categorie--) { }
}

static void choisir_vues(void) {
    char mot[64];
    const struct app *avant = choisie >= 0 && choisie < nb_vues ? &apps[vues[choisie]] : NULL;
    simplifier(texte_cherche, mot, sizeof mot);
    nb_vues = 0;
    choisie = -1;
    for (int i = 0; i < nb_apps; i++) {
        struct app *a = &apps[i];
        if (categorie == 1 && a->etat != PRETE) continue;
        if (categorie > 1 && strcmp(a->categorie, categories[categorie])) continue;
        if (*mot && !strstr(a->cherche, mot)) continue;
        if (a == avant) choisie = nb_vues;
        vues[nb_vues++] = i;
    }
    int rangs = (nb_vues + 1) / 2;
    if (haut > rangs - RANGS) haut = rangs - RANGS;
    if (haut < 0) haut = 0;
    survol = confirme = -1;
}

/* s entre apostrophes, pour le shell. */
static void citer(const char *s, char *but, size_t place) {
    size_t n = 0;
    but[n++] = '\'';
    for (; *s && n + 6 < place; s++) {
        if (*s == '\'') { memcpy(but + n, "'\\''", 4); n += 4; }
        else but[n++] = *s;
    }
    but[n++] = '\'';
    but[n] = 0;
}

/* Un petit message dans le coin (lexos-message) : on a peut-etre deja change de fenetre. */
static void annoncer(const char *nom) {
    char phrase[256], cite[600], commande[800];
    if (access("/usr/bin/lexos-message", X_OK) != 0) return;
    snprintf(phrase, sizeof phrase, "%s est installée", nom);
    citer(phrase, cite, sizeof cite);
    snprintf(commande, sizeof commande, "exec /usr/bin/lexos-message magasin %s 'Ouvre-la depuis le Magasin.'", cite);
    lancer(commande);
}

/* Regarde le disque ; rend 1 si quelque chose a change. */
static int regarder(void) {
    int avant = nb_apps, change = 0;
    for (int i = 0; i < nb_apps; i++) {
        struct app *a = &apps[i];
        int etat = a->etat;
        voir_etat(a);
        if (a->etat == etat) continue;
        change = 1;
        if (a->etat == PRETE && a->lancee) { a->lancee = 0; snprintf(message, sizeof message, "%s est installée.", a->nom); annoncer(a->nom); }
        else if (etat == EN_COURS) snprintf(message, sizeof message, "%s : l'installation n'a pas abouti.", a->nom);
    }
    char premier[256] = "", dernier[256] = "";
    if (nb_apps) { snprintf(premier, sizeof premier, "%s", apps[0].nom); snprintf(dernier, sizeof dernier, "%s", apps[nb_apps - 1].nom); }
    lire_ajouts();
    if (nb_apps != avant || (nb_apps && (strcmp(premier, apps[0].nom) || strcmp(dernier, apps[nb_apps - 1].nom)))) { change = 1; choisie = -1; }
    if (change) { lire_categories(); choisir_vues(); }
    return change;
}

/* Un installateur est peut-etre ouvert : on regarde le disque de temps en temps. */
static int en_cours(void) {
    time_t t = time(NULL);
    for (int i = 0; i < nb_apps; i++) if (apps[i].etat != PRETE && apps[i].lancee && t - apps[i].lancee < PATIENCE) return 1;
    return 0;
}

/* ---- agir ---- */

/* Lance un .exe (le Portail le donne a Wine), a partir de son dossier. */
static void partir(const char *c) {
    char commande[6000], cite[2048], ou[1024], cite_ou[2048];
    snprintf(ou, sizeof ou, "%s", c);
    char *barre = strrchr(ou, '/');
    if (barre) barre[1] = 0;
    citer(c, cite, sizeof cite);
    citer(barre ? ou : ".", cite_ou, sizeof cite_ou);
    snprintf(commande, sizeof commande, "cd %s && exec %s", cite_ou, cite);
    lancer(commande);
}

static const char *fin(const char *c) { const char *b = c ? strrchr(c, '/') : NULL; return b ? b + 1 : c ? c : "?"; }

static void expliquer(const struct app *a) {
    const char *manque = a->installateur ? a->installateur : a->programme;
    if (a->etat == PRETE) snprintf(message, sizeof message, "%s est là. Licence : %s.", a->nom, a->licence);
    else if (a->etat == A_INSTALLER) snprintf(message, sizeof message, "%s peut s'installer. Licence : %s.", a->nom, a->licence);
    else if (a->etat == BIENTOT) snprintf(message, sizeof message, "%s : %s", a->nom, a->attend);
    else if (a->etat == EN_COURS) snprintf(message, sizeof message, "L'installateur de %s est ouvert : suis ses étapes.", a->nom);
    else snprintf(message, sizeof message, "Pour l'avoir, mets « %s » dans %s.", fin(manque), dossier);
}

static void agir(int v) {
    if (v < 0 || v >= nb_vues) return;
    struct app *a = &apps[vues[v]];
    int sur = confirme == v;
    choisie = v;
    confirme = -1;
    voir_etat(a);
    if (a->etat == PRETE) {
        partir(a->programme);
        snprintf(message, sizeof message, "%s s'ouvre.", a->nom);
    } else if (a->etat == A_INSTALLER && !sur) {
        confirme = v;
        snprintf(message, sizeof message, "Installer %s ? Reclique pour confirmer. Licence : %s.", a->nom, a->licence);
    } else if (a->etat == A_INSTALLER) {
        a->etat = EN_COURS;
        a->lancee = time(NULL);
        partir(a->installateur);
        expliquer(a);
    } else if (a->etat == EN_COURS && time(NULL) - a->lancee > 5) {                   /* l'installateur a ete ferme : on peut recommencer */
        a->etat = A_INSTALLER;
        snprintf(message, sizeof message, "%s n'est pas encore là. Clique sur Installer pour recommencer.", a->nom);
    } else expliquer(a);
}

/* ---- dessiner ---- */

static int largeur_texte(XftFont *f, const char *t, int n) {
    XGlyphInfo g;
    XftTextExtentsUtf8(d, f, (const FcChar8 *)t, n, &g);
    return g.xOff;
}

/* Ecrit t en (x, y) sur au plus l points ; trop long, il finit par des points de suspension. */
static void ecrire(XftFont *f, const XftColor *c, int x, int y, int l, const char *t) {
    char court[300];
    int n = (int)strlen(t);
    if (!f || !n) return;
    if (largeur_texte(f, t, n) > l) {
        if (n > 290) n = 290;
        do {
            while (n > 0 && ((unsigned char)t[n - 1] & 0xC0) == 0x80) n--;
            if (n > 0) n--;
            snprintf(court, sizeof court, "%.*s…", n, t);
        } while (n > 0 && largeur_texte(f, court, (int)strlen(court)) > l);
        t = court;
        n = (int)strlen(court);
    }
    XftDrawStringUtf8(dessin, c, f, x, y, (const FcChar8 *)t, n);
}

static void centrer(XftFont *f, const XftColor *c, int x, int y, int l, const char *t) {
    int n = f ? largeur_texte(f, t, (int)strlen(t)) : 0;
    ecrire(f, c, x + (l - (n < l ? n : l)) / 2, y, l, t);
}

/* Sur deux lignes, coupees entre deux mots. */
static void ecrire_deux(XftFont *f, const XftColor *c, int x, int y, int l, const char *t) {
    int coupe = 0, n = (int)strlen(t);
    if (!f) return;
    if (largeur_texte(f, t, n) <= l) { ecrire(f, c, x, y, l, t); return; }
    for (int i = 1; i < n; i++) if (t[i] == ' ' && largeur_texte(f, t, i) <= l) coupe = i;
    if (!coupe) { ecrire(f, c, x, y, l, t); return; }
    char premiere[300];
    snprintf(premiere, sizeof premiere, "%.*s", coupe, t);
    ecrire(f, c, x, y, l, premiere);
    ecrire(f, c, x, y + 16, l, t + coupe + 1);
}

static void remplir(int x0, int y0, int l, int h, unsigned c) {
    for (int y = y0; y < y0 + h; y++)
        for (int x = x0; x < x0 + l; x++) {
            unsigned char *p = toile.rvb + (y * L + x) * 3;
            p[0] = (unsigned char)(c >> 16); p[1] = (unsigned char)(c >> 8); p[2] = (unsigned char)c;
        }
}

static void place(int v, int *x, int *y) {
    *x = X_CARTES + v % 2 * (L_CARTE + ECART);
    *y = Y_CARTES + (v / 2 - haut) * (H_CARTE + ECART);
}
static int visible(int v) { return v >= 0 && v < nb_vues && v / 2 >= haut && v / 2 < haut + RANGS; }

static void dessiner(void) {
    static const char *const mots[] = { "Pas ici", "Installer", "Ouvrir", "En cours…", "Bientôt" };
    int rangs = (nb_vues + 1) / 2;
    remplir(0, 0, L, H, 0x0c0d0f);
    remplir(0, 0, L_COTE, H, 0x131418);
    remplir(L_COTE, 0, 1, H, 0x26282d);
    remplir(0, Y_BAS, L, H - Y_BAS, 0x131418);
    remplir(0, Y_BAS, L, 1, 0xff6a00);
    rect_rond(&toile, X_CHERCHE, 18, L_CHERCHE, 34, 9, *texte_cherche ? 0xff6a00 : 0x3a3d44, 0x1b1d21, 255);
    rect_rond(&toile, 10, Y_CARTES + categorie * 34, L_COTE - 20, 30, 8, 0xff6a00, 0x2a1a0d, 255);
    for (int v = haut * 2; visible(v); v++) {
        struct app *a = &apps[vues[v]];
        int x, y;
        place(v, &x, &y);
        rect_rond(&toile, x, y, L_CARTE, H_CARTE, 11, v == choisie ? 0xff6a00 : v == survol ? 0x6b4a33 : 0x26282d, v == survol ? 0x1d1f24 : 0x17191d, 255);
        int eteinte = a->etat == ABSENTE;
        if (a->icone.rvba) poser_icone(&toile, &a->icone, x + 12, y + 12, 0, H, eteinte ? 120 : 255);
        else {
            int f = eteinte ? 3 : 1;                 /* pas ici : une couleur eteinte */
            unsigned c = (unsigned)(a->r / f) << 16 | (unsigned)(a->v / f) << 8 | (unsigned)(a->b / f);
            rect_rond(&toile, x + 12, y + 12, ICONE, ICONE, 11, c, c, 255);
        }
        int bx = x + L_CARTE - L_BOUTON - 10, by = y + H_CARTE - H_BOUTON - 9, vise = v == survol && survol_bouton;
        unsigned bord = a->etat == PRETE || a->etat == A_INSTALLER ? 0xff6a00 : 0x3a3d44;
        unsigned fond = a->etat == PRETE ? (vise ? 0xff8a33 : 0xff6a00) : a->etat == A_INSTALLER ? (v == confirme || vise ? 0x5a2a08 : 0x2a1a0d) : 0x1b1d21;
        rect_rond(&toile, bx, by, L_BOUTON, H_BOUTON, 8, bord, fond, 255);
    }
    if (rangs > RANGS) {                                        /* ou on est dans la liste */
        int zone = RANGS * (H_CARTE + ECART) - ECART, t = zone * RANGS / rangs;
        remplir(L - 6, Y_CARTES, 3, zone, 0x26282d);
        remplir(L - 6, Y_CARTES + (zone - t) * haut / (rangs - RANGS), 3, t, 0xff6a00);
    }
    envoyer_toile(d, &toile, image, DefaultGC(d, ecran));

    ecrire(titre, &blanc, 14, 44, L_COTE - 20, "Magasin");
    ecrire(police, &orange, X_CARTES + 2, 41, 200, categories[categorie]);
    ecrire(police, *texte_cherche ? &blanc : &gris, X_CHERCHE + 12, 40, L_CHERCHE - 24, *texte_cherche ? texte_cherche : "Rechercher : tape un nom");
    for (int i = 0; i < nb_categories; i++)
        ecrire(i == categorie ? grasse : police, i == categorie ? &blanc : &pale, 22, Y_CARTES + i * 34 + 20, L_COTE - 40, categories[i]);
    for (int v = haut * 2; visible(v); v++) {
        struct app *a = &apps[vues[v]];
        int x, y;
        place(v, &x, &y);
        if (!a->icone.rvba) {
            char initiale[8] = "";
            int n = 1;
            while (((unsigned char)a->nom[n] & 0xC0) == 0x80) n++;
            snprintf(initiale, sizeof initiale, "%.*s", n, a->nom);
            centrer(lettre, a->etat == ABSENTE ? &pale : &blanc, x + 12, y + 45, ICONE, initiale);
        }
        ecrire(grasse, a->etat == ABSENTE ? &pale : &blanc, x + 72, y + 27, L_CARTE - 84, a->nom);
        ecrire_deux(police, &pale, x + 72, y + 45, L_CARTE - 84, a->description);
        ecrire(police, &gris, x + 14, y + H_CARTE - 19, L_CARTE - L_BOUTON - 40, a->categorie);
        centrer(grasse, a->etat == PRETE ? &noir : a->etat == A_INSTALLER ? &orange : &gris, x + L_CARTE - L_BOUTON - 10, y + H_CARTE - 18,
                L_BOUTON, v == confirme ? "Sûr ?" : mots[a->etat]);
    }
    if (!nb_vues) centrer(police, &pale, L_COTE, Y_CARTES + 120, L - L_COTE, *texte_cherche ? "Rien à ce nom-là." : "Rien ici pour l'instant.");
    ecrire(police, &blanc, 14, Y_BAS + 20, L - 28, *message ? message : "Choisis une application.");
    ecrire(police, &gris, 14, Y_BAS + 38, L - 28, "LexCore n'a pas encore Internet : le magasin ne télécharge rien.");
    XCopyArea(d, image, fen, DefaultGC(d, ecran), 0, 0, L, H, 0, 0);
}

/* ---- la souris et le clavier ---- */

static int carte_sous(int mx, int my, int *bouton) {
    for (int v = haut * 2; visible(v); v++) {
        int x, y;
        place(v, &x, &y);
        if (mx < x || mx >= x + L_CARTE || my < y || my >= y + H_CARTE) continue;
        *bouton = mx >= x + L_CARTE - L_BOUTON - 10 && mx < x + L_CARTE - 10 && my >= y + H_CARTE - H_BOUTON - 9 && my < y + H_CARTE - 9;
        return v;
    }
    *bouton = 0;
    return -1;
}

static void defiler(int n) {
    int max = (nb_vues + 1) / 2 - RANGS;
    haut += n;
    if (haut > max) haut = max;
    if (haut < 0) haut = 0;
    survol = -1;
}

static void cliquer(int x, int y) {
    int bouton, v = carte_sous(x, y, &bouton);
    if (v >= 0 && bouton) { agir(v); return; }
    confirme = -1;
    if (v >= 0) { choisie = v; expliquer(&apps[vues[v]]); return; }
    int c = (y - Y_CARTES) / 34;
    if (x < L_COTE && y >= Y_CARTES && c < nb_categories && y < Y_BAS) { categorie = c; haut = 0; choisie = -1; message[0] = 0; choisir_vues(); }
}

/* Rend 0 s'il faut fermer. */
static int touche(XKeyEvent *e) {
    char lettres[16];
    KeySym k = 0;
    int n = XLookupString(e, lettres, sizeof lettres, &k, NULL), pas = 0;
    if (k == XK_Escape) {
        if (confirme >= 0) { confirme = -1; message[0] = 0; return 1; }
        if (!*texte_cherche) return 0;
        texte_cherche[0] = 0; haut = 0; choisir_vues();
        return 1;
    }
    if (k == XK_Return || k == XK_KP_Enter) { agir(choisie < 0 && nb_vues ? 0 : choisie); return 1; }
    if (k == XK_Right) pas = 1;
    if (k == XK_Left) pas = -1;
    if (k == XK_Down) pas = 2;
    if (k == XK_Up) pas = -2;
    if (pas && nb_vues) {
        int v = choisie < 0 ? 0 : choisie + pas;
        if (v >= 0 && v < nb_vues) choisie = v;
        confirme = -1;
        if (choisie / 2 < haut) haut = choisie / 2;
        if (choisie / 2 >= haut + RANGS) haut = choisie / 2 - RANGS + 1;
        expliquer(&apps[vues[choisie]]);
        return 1;
    }
    if (taper(texte_cherche, sizeof texte_cherche, k, lettres, n, e->state)) { haut = 0; choisie = -1; message[0] = 0; choisir_vues(); }
    return 1;
}

int main(int nb, char **mots) {
    if (getenv("LEXOS_MAGASIN")) dossier = getenv("LEXOS_MAGASIN");
    if (getenv("LEXOS_DISQUE_C")) disque_c = getenv("LEXOS_DISQUE_C");
    d = XOpenDisplay(NULL);
    if (!d) { fprintf(stderr, "lexos-magasin : pas de serveur X (DISPLAY ?)\n"); return 1; }
    XSetErrorHandler(erreur);
    ecran = DefaultScreen(d);
    toile.rvb = malloc(L * H * 3);
    if (!toile.rvb) return 1;

    Visual *visuel = DefaultVisual(d, ecran);
    Colormap cmap = DefaultColormap(d, ecran);
    police = XftFontOpenName(d, ecran, "DejaVu Sans:pixelsize=13");
    grasse = XftFontOpenName(d, ecran, "DejaVu Sans:bold:pixelsize=13");
    titre = XftFontOpenName(d, ecran, "DejaVu Sans:bold:pixelsize=25");
    lettre = XftFontOpenName(d, ecran, "DejaVu Sans:bold:pixelsize=26");
    if (!police || !grasse || !titre || !lettre) { fprintf(stderr, "lexos-magasin : police DejaVu introuvable\n"); return 1; }
    XftColorAllocName(d, visuel, cmap, "#ffffff", &blanc);
    XftColorAllocName(d, visuel, cmap, "#b4b8c0", &pale);
    XftColorAllocName(d, visuel, cmap, "#8a8f99", &gris);
    XftColorAllocName(d, visuel, cmap, "#ff6a00", &orange);
    XftColorAllocName(d, visuel, cmap, "#000000", &noir);

    lire_catalogue(nb > 1 ? mots[1] : "/etc/lexos/magasin.conf");
    lire_ajouts();
    lire_categories();
    choisir_vues();
    if (!nb_apps) snprintf(message, sizeof message, "Le catalogue est vide ou introuvable.");

    XSetWindowAttributes sa = { 0 };
    sa.background_pixmap = None;
    sa.cursor = XCreateFontCursor(d, XC_left_ptr);
    sa.event_mask = ExposureMask | KeyPressMask | ButtonPressMask | PointerMotionMask | LeaveWindowMask | FocusChangeMask;
    fen = XCreateWindow(d, RootWindow(d, ecran), 0, 0, L, H, 0, CopyFromParent, InputOutput, CopyFromParent, CWBackPixmap | CWCursor | CWEventMask, &sa);
    XSizeHints taille = { 0 };
    taille.flags = PMinSize | PMaxSize;
    taille.min_width = taille.max_width = L;
    taille.min_height = taille.max_height = H;
    char nom[] = "magasin.exe", classe[] = "LexOS";             /* en .exe : lexos-fenetres la range du cote Wine */
    XClassHint ch = { nom, classe };
    XWMHints wm = { 0 };
    wm.flags = InputHint;
    wm.input = True;
    Xutf8SetWMProperties(d, fen, "Magasin", "Magasin", NULL, 0, &taille, &wm, &ch);
    Atom a_fermer = XInternAtom(d, "WM_DELETE_WINDOW", False);
    XSetWMProtocols(d, fen, &a_fermer, 1);
    image = XCreatePixmap(d, fen, L, H, (unsigned)DefaultDepth(d, ecran));
    dessin = XftDrawCreate(d, image, visuel, cmap);
    XMapWindow(d, fen);

    for (int ouvert = 1, refaire = 1; ouvert; ) {
        while (ouvert && XPending(d)) {
            XEvent e;
            XNextEvent(d, &e);
            switch (e.type) {
            case Expose:
                if (!e.xexpose.count) XCopyArea(d, image, fen, DefaultGC(d, ecran), 0, 0, L, H, 0, 0);
                break;
            case FocusIn:                               /* on revient peut-etre d'une installation */
                refaire |= regarder();
                break;
            case MotionNotify:
            case LeaveNotify: {
                int b = 0, v = e.type == MotionNotify ? carte_sous(e.xmotion.x, e.xmotion.y, &b) : -1;
                if (v != survol || b != survol_bouton) { survol = v; survol_bouton = b; refaire = 1; }
                break;
            }
            case ButtonPress:
                if (e.xbutton.button == Button1) cliquer(e.xbutton.x, e.xbutton.y);
                else if (e.xbutton.button == Button4) defiler(-1);
                else if (e.xbutton.button == Button5) defiler(1);
                else break;
                refaire = 1;
                break;
            case KeyPress:
                ouvert = touche(&e.xkey);
                refaire = 1;
                break;
            case ClientMessage:
                if ((Atom)e.xclient.data.l[0] == a_fermer) ouvert = 0;
                break;
            default:
                break;
            }
        }
        if (!ouvert) break;
        if (refaire) { dessiner(); refaire = 0; }
        XFlush(d);
        if (XPending(d)) continue;                      /* deja lus par Xlib : poll ne les verrait pas */
        struct pollfd p = { ConnectionNumber(d), POLLIN, 0 };
        int n = poll(&p, 1, en_cours() ? 2000 : -1);
        if (n > 0 && (p.revents & (POLLERR | POLLHUP))) return 0;
        if (n == 0) refaire = regarder();
    }
    XCloseDisplay(d);
    return 0;
}
