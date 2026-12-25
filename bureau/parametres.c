/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - les Parametres du cote Wine (lexos-parametres) : le profil et les categories a gauche,
 * la recherche en haut, et des cartes. Noir, ecriture blanche, boutons orange ; ce qui est active
 * est vert. En ouvrant une page, les cartes arrivent une par une, et leur nom s'ecrit lettre par
 * lettre (la page Raccourcis permet de l'arreter).
 * Ce qui n'existe pas encore dans LexCore (le reseau, le son, Bluetooth) est montre en gris.
 * Le fond : lexos-fond lit toujours wine.ppm. On y ecrit l'image choisie, a la taille de
 * l'ecran, et on le relance. L'image d'Alex est d'abord gardee sous le nom lexos-pro.ppm.
 * Usage : lexos-parametres [-verrou | -appliquer]
 *   -verrou : ouvre cette page ; -appliquer : remet la souris et le clavier comme choisi, sans
 *   fenetre (au demarrage du bureau).
 * LEXOS_BUREAU, LEXOS_FONDS et LEXOS_ETC changent les dossiers (pour les essais). */
#include <X11/keysym.h>
#include <X11/XKBlib.h>
#include <cpuid.h>
#include <poll.h>
#include <sys/statvfs.h>
#include <sys/sysinfo.h>
#include <sys/utsname.h>
#include <time.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include "photo.h"
#include "vie.h"
#include "fenetre.h"
#include "conf.h"
#include "verrou.h"
#include "texte.h"

#define L        880
#define H        600
#define L_COTE   252
#define X0       (L_COTE + 20)
#define L_PAGE   (L - X0 - 26)
#define Y_LISTE  152                    /* la premiere categorie */
#define H_LISTE  36
#define Y_VUE    118                    /* les cartes defilent sous le titre */
#define H_CARTE  60
#define L_VUE    186
#define H_VUE    116
#define MAX_FONDS 200
#define MAX_CARTES 260
#define ORANGE   0xff6a00
#define VERT     0x39ff14
#define PAS_MS   110                    /* d'une carte a la suivante */
#define GLISSE_MS 320
#define LETTRE_MS 24

enum { P_ACCUEIL, P_SYSTEME, P_APPAREILS, P_RESEAU, P_PERSO, P_APPLIS, P_COMPTES, P_HEURE, P_JEUX, P_TOUCHES, P_SECURITE, P_MAJ, NB_GRANDES,
       P_FOND = NB_GRANDES, P_VEILLE, P_FAVORIS, P_VERROU, NB_PAGES };
static const struct { const char *nom, *icone; int mere; } pages[NB_PAGES] = {
    { "Accueil", "p-accueil", 0 }, { "Système", "p-systeme", 0 }, { "Bluetooth et appareils", "p-appareils", 0 }, { "Réseau et Internet", "p-reseau", 0 },
    { "Personnalisation", "p-perso", 0 }, { "Applications", "p-applis", 0 }, { "Comptes", "p-comptes", 0 }, { "Heure et langue", "p-heure", 0 },
    { "Jeux", "p-jeux", 0 }, { "Raccourcis et confort", "p-touches", 0 }, { "Sécurité", "p-securite", 0 }, { "Mises à jour et infos", "p-maj", 0 },
    { "Fond d'écran", "image", P_PERSO }, { "Écran de veille", "p-veille", P_PERSO }, { "Favoris", "p-etoile", P_APPLIS }, { "Verrou", "cadenas", P_SECURITE } };
static const int minutes[] = { 1, 3, 5, 10, 30, 0 };
#define NB_MINUTES ((int)(sizeof minutes / sizeof *minutes))
#define PAS_ENCORE "Pas encore dans LexCore"

static const char *dossier = "/home/wine/Bureau", *fonds = "/usr/share/lexos/fonds", *etc = "/etc/lexos";
static int page, veille = 5, avec_verrou, gaucher, clavier = 1, animations = 1, photo_profil = 1;
static char nom[64] = "Alex Marceau Prevost", nom_neuf[64];
enum { S_RIEN, S_ANCIEN, S_NOUVEAU, S_ENCORE, S_NOM };
static int saisie, enlever;             /* le code qu'on tape ; enlever : l'ancien suffit */
static char code[CODE_MAX + 1], premier[CODE_MAX + 1];
static char message[400], fond_choisi[600];
static struct fond { char chemin[600], nom[256]; struct toile vue; int essaye; } *liste;
static int nb_fonds;
static struct liste menu, dock;
static long message_a;                  /* depuis quand on dit le message */

/* ---- /etc/lexos/parametres.conf : « cle = valeur », les autres lignes restent ---- */

static void chemin_etc(char *but, size_t place, const char *quoi) { snprintf(but, place, "%s/%s", etc, quoi); }

static void lire_reglages(void) {
    char c[300], ligne[700];
    int m;
    chemin_etc(c, sizeof c, "parametres.conf");
    FILE *f = fopen(c, "r");
    while (f && fgets(ligne, sizeof ligne, f)) {
        if (sscanf(ligne, " veille = %d", &m) == 1 && m >= 0) veille = m;
        if (sscanf(ligne, " verrou = %d", &m) == 1) avec_verrou = m == 1;
        if (sscanf(ligne, " gaucher = %d", &m) == 1) gaucher = m == 1;
        if (sscanf(ligne, " clavier = %d", &m) == 1 && m >= 0 && m < 3) clavier = m;
        if (sscanf(ligne, " animations = %d", &m) == 1) animations = m != 0;
        if (sscanf(ligne, " profil = %d", &m) == 1 && m > 0 && m < 3) photo_profil = m;
        if (sscanf(ligne, " nom = %60[^\n]", c) == 1) snprintf(nom, sizeof nom, "%.60s", c);
        sscanf(ligne, " fond = %599[^\n]", fond_choisi);
    }
    if (f) fclose(f);
}

static int ecrire_reglage(const char *cle, const char *valeur) {
    char c[300], neuf[310], ligne[700], mot[32];
    chemin_etc(c, sizeof c, "parametres.conf");
    snprintf(neuf, sizeof neuf, "%s.neuf", c);
    FILE *de = fopen(c, "r"), *vers = fopen(neuf, "w");
    if (!vers) { if (de) fclose(de); return 0; }
    if (!de) fputs("# LexOS - les reglages du cote Wine (lexos-parametres). veille : en minutes ; 0 : jamais.\n", vers);
    while (de && fgets(ligne, sizeof ligne, de)) if (sscanf(ligne, " %31[a-z] =", mot) != 1 || strcmp(mot, cle)) fputs(ligne, vers);
    fprintf(vers, "%s = %s\n", cle, valeur);
    if (de) fclose(de);
    return fclose(vers) == 0 && rename(neuf, c) == 0;
}

/* Ecrit un nombre, et le dit si c'est rate. */
static int noter(const char *cle, int valeur) {
    char v[16];
    snprintf(v, sizeof v, "%d", valeur);
    if (ecrire_reglage(cle, v)) return 1;
    snprintf(message, sizeof message, "Je n'ai pas pu l'écrire sur le disque.");
    return 0;
}

/* ---- la souris et le clavier ---- */

static void appliquer(void) {
    static const unsigned delai[] = { 900, 660, 300 }, pas[] = { 90, 40, 25 };
    unsigned char b[256];
    int n = XGetPointerMapping(d, b, sizeof b);
    if (n >= 3) {
        b[0] = gaucher ? 3 : 1;
        b[2] = gaucher ? 1 : 3;
        XSetPointerMapping(d, b, n);
    }
    XkbSetAutoRepeatRate(d, XkbUseCoreKbd, delai[clavier], pas[clavier]);
    XSync(d, False);
}

/* ---- le fond d'ecran ---- */

static void ajouter_fond(const char *chemin, const char *quoi) {
    struct fond *p = nb_fonds < MAX_FONDS ? realloc(liste, (size_t)(nb_fonds + 1) * sizeof *liste) : NULL;
    if (!p) return;
    liste = p;
    memset(&liste[nb_fonds], 0, sizeof *liste);
    snprintf(liste[nb_fonds].chemin, sizeof liste->chemin, "%s", chemin);
    snprintf(liste[nb_fonds++].nom, sizeof liste->nom, "%s", quoi);
}

/* Pas de signe invisible : un retour de ligne dans un nom glisserait une fausse ligne dans parametres.conf. */
static int a_montrer(const struct dirent *e) {
    for (const unsigned char *p = (const unsigned char *)e->d_name; *p; p++) if (*p < 32 || *p == 127) return 0;
    return e->d_name[0] != '.' && est_photo(e->d_name) && strcmp(e->d_name, "wine.ppm") && strcmp(e->d_name, "lexos-pro.ppm");
}

static void lister_fonds(void) {
    char c[600];
    for (int i = 0; i < nb_fonds; i++) free(liste[i].vue.rvb);
    nb_fonds = 0;
    snprintf(c, sizeof c, "%s/lexos-pro.ppm", fonds);
    if (access(c, R_OK) != 0) snprintf(c, sizeof c, "%s/wine.ppm", fonds);     /* rien n'a encore change */
    ajouter_fond(c, "LexOS Pro");
    for (int k = 0; k < 2; k++) {
        struct dirent **t = NULL;
        const char *ou = k ? dossier : fonds;
        int n = scandir(ou, &t, a_montrer, alphasort);
        for (int i = 0; i < n; i++) { snprintf(c, sizeof c, "%s/%s", ou, t[i]->d_name); ajouter_fond(c, t[i]->d_name); free(t[i]); }
        free(t);
    }
}

/* La petite image d'un fond, faite quand on la voit. */
static void preparer_vue(struct fond *f) {
    if (f->essaye) return;
    f->essaye = 1;
    struct photo p = lire_photo(f->chemin);
    if (!p.rvb) return;
    f->vue = (struct toile){ L_VUE, H_VUE, calloc(L_VUE * H_VUE, 3) };
    if (f->vue.rvb) poser_photo(&f->vue, &p, 0, 0, L_VUE, H_VUE, 1);
    free(p.rvb);
}

static int copier(const char *de, const char *vers) {
    char bloc[8192], neuf[620];
    size_t n;
    int ok = 0;
    snprintf(neuf, sizeof neuf, "%s.neuf", vers);
    FILE *a = ouvrir_lecture(de), *b = a ? fopen(neuf, "wb") : NULL;
    if (b) {
        ok = 1;
        while ((n = fread(bloc, 1, sizeof bloc, a)) > 0) if (fwrite(bloc, 1, n, b) != n) ok = 0;
        if (ferror(a)) ok = 0;
        if (fclose(b) != 0) ok = 0;
        ok = ok && rename(neuf, vers) == 0;
    }
    if (a) fclose(a);
    return ok;
}

/* Relance lexos-fond, puis remet le bon cote devant et rend la memoire des anciens fonds. */
static void rafraichir(void) {
    Atom a_wine = XInternAtom(d, FOND_WINE, False);
    Pixmap ancien = lire_nombre(d, racine, a_wine, XA_PIXMAP, None);
    pid_t p = fork();
    if (p == 0) { execlp("lexos-fond", "lexos-fond", (char *)NULL); _exit(127); }
    int rendu = 1;
    if (p > 0) while (waitpid(p, &rendu, 0) < 0 && errno == EINTR) { }
    Pixmap neuf = lire_nombre(d, racine, a_wine, XA_PIXMAP, None);
    if (rendu != 0 || neuf == None || neuf == ancien) return;
    if (lire_nombre(d, racine, XInternAtom(d, "_NET_CURRENT_DESKTOP", False), XA_CARDINAL, COTE_LINUX) == COTE_WINE) XSetWindowBackgroundPixmap(d, racine, neuf);
    XClearWindow(d, racine);
    if (ancien != None) XKillClient(d, ancien);         /* le lexos-fond d'avant, deja parti : ses deux images */
}

static void poser_fond(const struct fond *f) {
    char pro[600], wine[600], neuf[620];
    snprintf(pro, sizeof pro, "%s/lexos-pro.ppm", fonds);
    snprintf(wine, sizeof wine, "%s/wine.ppm", fonds);
    snprintf(neuf, sizeof neuf, "%s.neuf", wine);
    int officiel = f == liste, ok = 0;
    if (access(pro, R_OK) != 0 && !copier(wine, pro)) { snprintf(message, sizeof message, "Je n'ai pas pu garder l'image LexOS Pro : rien n'a changé."); return; }
    if (officiel) ok = copier(pro, wine);
    else {
        struct photo p = lire_photo(f->chemin);
        struct toile t = { DisplayWidth(d, ecran), DisplayHeight(d, ecran), NULL };
        size_t n = (size_t)t.l * (size_t)t.h * 3;
        t.rvb = p.rvb ? calloc(n, 1) : NULL;
        FILE *b = t.rvb ? fopen(neuf, "wb") : NULL;
        if (b) {
            poser_photo(&t, &p, 0, 0, t.l, t.h - H_BARRE, 1);           /* au-dessus de la barre */
            ok = fprintf(b, "P6\n%d %d\n255\n", t.l, t.h) > 0 && fwrite(t.rvb, 1, n, b) == n;
            if (fclose(b) != 0) ok = 0;
            ok = ok && rename(neuf, wine) == 0;
        }
        free(t.rvb);
        free(p.rvb);
    }
    if (!ok) { snprintf(message, sizeof message, "Cette image ne se lit pas, ou le disque est plein."); return; }
    snprintf(fond_choisi, sizeof fond_choisi, "%s", officiel ? "lexos-pro" : f->chemin);
    ecrire_reglage("fond", fond_choisi);
    rafraichir();
    snprintf(message, sizeof message, "%s est ton fond d'écran.", f->nom);
}

static int est_choisi(int i) { return i == 0 ? !*fond_choisi || !strcmp(fond_choisi, "lexos-pro") : !strcmp(fond_choisi, liste[i].chemin); }

/* ---- les favoris ---- */

static void lire_favoris(void) {
    char c[300];
    chemin_etc(c, sizeof c, "menu.conf");
    lire_liste(c, &menu);
    int n = 0;                          /* une application par nom : le menu en repete */
    for (int i = 0; i < menu.nb; i++) {
        int vue = menu.a[i].absente;
        for (int k = 0; k < n; k++) if (!strcmp(menu.a[k].commande, menu.a[i].commande)) vue = 1;
        if (!vue) menu.a[n++] = menu.a[i];
    }
    menu.nb = n;
    chemin_etc(c, sizeof c, "dock-wine.conf");
    dock.nb = 0;
    lire_liste(c, &dock);
}

static int dans_dock(const struct appli *a) {
    for (int i = 0; i < dock.nb; i++) if (!strcmp(dock.a[i].commande, a->commande)) return 1;
    return 0;
}

/* L'ajoute a la fin, ou enleve sa ligne ; les commentaires et l'ordre restent. */
static void changer_favori(const struct appli *a) {
    char c[300], neuf[310], ligne[512], garde[512];
    int la = dans_dock(a);
    chemin_etc(c, sizeof c, "dock-wine.conf");
    snprintf(neuf, sizeof neuf, "%s.neuf", c);
    FILE *de = fopen(c, "r"), *vers = fopen(neuf, "w");
    char fin = '\n';
    if (!vers) { if (de) fclose(de); snprintf(message, sizeof message, "Je n'ai pas pu changer les favoris."); return; }
    while (de && fgets(ligne, sizeof ligne, de)) {
        strcpy(garde, ligne);
        char *s = conf_nettoyer(ligne), *b1 = strchr(s, '|'), *b2 = b1 ? strchr(b1 + 1, '|') : NULL;
        if (*s != '#' && b2 && !strcmp(conf_nettoyer(b2 + 1), a->commande)) continue;
        fputs(garde, vers);
        if (*garde) fin = garde[strlen(garde) - 1];
    }
    if (de) fclose(de);
    if (!la) fprintf(vers, "%s%s | %s | %s\n", fin == '\n' ? "" : "\n", a->nom, a->icone, a->commande);
    if (fclose(vers) != 0 || rename(neuf, c) != 0) snprintf(message, sizeof message, "Je n'ai pas pu changer les favoris.");
    else snprintf(message, sizeof message, la ? "%s n'est plus dans les favoris." : "%s est dans les favoris, à droite.", a->nom);
    lire_favoris();
}

/* ---- le verrou, et le nom ---- */

static int a_un_code(void) { unsigned char t[48]; return lire_verrou(t); }

static void demander(int quoi) {
    saisie = quoi;
    memset(code, 0, sizeof code);
}

static void taper(XKeyEvent *e) {
    char signe[8];
    KeySym k = 0;
    int n = XLookupString(e, signe, sizeof signe, &k, NULL), deja = (int)strlen(code);
    message[0] = 0;
    if (e->send_event) return;
    if (saisie == S_NOM) {
        if (k == XK_Escape) demander(S_RIEN);
        else if (k == XK_Return || k == XK_KP_Enter) {
            char *propre = conf_nettoyer(nom_neuf);
            if (!*propre) { snprintf(message, sizeof message, "Il faut au moins une lettre."); return; }
            if (ecrire_reglage("nom", propre)) { snprintf(nom, sizeof nom, "%.60s", propre); snprintf(message, sizeof message, "Bonjour %s !", nom); }
            else snprintf(message, sizeof message, "Je n'ai pas pu l'écrire sur le disque.");
            demander(S_RIEN);
        } else if (n == 1 || k == XK_BackSpace) ecrire_signe(nom_neuf, 40, (unsigned char)signe[0], k);
        return;
    }
    if (k == XK_Escape) demander(S_RIEN);
    else if (k == XK_BackSpace) { if (deja) code[deja - 1] = 0; }
    else if (n == 1 && (unsigned char)signe[0] >= ' ' && signe[0] != 127 && deja < CODE_MAX && !(e->state & (ControlMask | Mod1Mask | Mod4Mask))) code[deja] = signe[0];
    if (k != XK_Return && k != XK_KP_Enter) return;
    if (saisie == S_ANCIEN) {
        if (!bon_code(code)) { sleep(1); snprintf(message, sizeof message, "Ce n'est pas ton code."); demander(S_ANCIEN); }
        else if (!enlever) demander(S_NOUVEAU);
        else { snprintf(message, sizeof message, unlink(FICHIER_VERROU) == 0 ? "Le code est enlevé : l'écran ne se verrouille plus." : "Je n'ai pas pu l'enlever."); demander(S_RIEN); }
    } else if (saisie == S_NOUVEAU) {
        if (deja < CODE_MIN) { snprintf(message, sizeof message, "Il faut au moins %d signes.", CODE_MIN); return; }
        memcpy(premier, code, sizeof premier);
        demander(S_ENCORE);
    } else {
        if (strcmp(code, premier)) { snprintf(message, sizeof message, "Les deux ne sont pas pareils : recommence."); demander(S_NOUVEAU); }
        else { snprintf(message, sizeof message, poser_code(code) ? "Ton code est prêt. Ne l'oublie pas !" : "Je n'ai pas pu l'écrire sur le disque."); demander(S_RIEN); }
        memset(premier, 0, sizeof premier);
    }
}

/* ---- les cartes d'une page ---- */

enum { C_LIEN, C_INFO, C_INTER, C_CHOIX, C_BOUTON, C_JAUGE, C_TITRE, C_TUILE, C_FOND, C_SAISIE, C_HEROS };
enum { A_RIEN, A_PAGE, A_FOND, A_FAVORI, A_VEILLE, A_VOIR, A_AVEC, A_CODE, A_ENLEVER, A_VERROUILLER, A_LANCER, A_GAUCHER, A_CLAVIER,
       A_ANIMER, A_NOM, A_PROFIL, A_ETEINDRE, A_REDEMARRER };
struct carte { int genre, action, arg, oui, grise, x, y, l, h; char icone[24], titre[100], sous[200], valeur[80]; };
static struct carte cartes[MAX_CARTES];
static int nb_cartes, y_fin, colonne;                   /* y_fin : le bas de la derniere */
static int defile, survol = -1, survol_page = -1, survol_retour, a_confirmer;
static char cherche[48];
static long arrivee;                                    /* quand la page s'est ouverte ; 0 : tout est la */
static int ou_page[NB_GRANDES];                         /* le mouvement des icones de gauche */

static const char *const programmes[] = {
    "/usr/bin/lexos-magasin", "/opt/wine/lib/wine/i386-windows/uninstaller.exe", "/opt/wine/lib/wine/i386-windows/winecfg.exe",
    "/opt/wine/lib/wine/i386-windows/taskmgr.exe", "/opt/wine/lib/wine/i386-windows/winemine.exe", "/usr/bin/lexos-corbeille" };
enum { X_MAGASIN, X_ENLEVER, X_WINE, X_TACHES, X_DEMINEUR, X_CORBEILLE };

static struct carte *carte(int genre, const char *icone, const char *nom_carte, const char *sous, int action, int arg) {
    static struct carte trop;
    struct carte *c = nb_cartes < MAX_CARTES ? &cartes[nb_cartes++] : &trop;
    int par = genre == C_FOND ? 3 : genre == C_TUILE ? 2 : 1, ecart = 8;
    memset(c, 0, sizeof *c);
    c->genre = genre; c->action = action; c->arg = arg;
    snprintf(c->icone, sizeof c->icone, "%s", icone);
    snprintf(c->titre, sizeof c->titre, "%s", nom_carte);
    snprintf(c->sous, sizeof c->sous, "%s", sous);
    c->h = genre == C_TITRE ? 30 : genre == C_TUILE ? 148 : genre == C_FOND ? H_VUE + 28 : genre == C_HEROS ? 132 : genre == C_JAUGE ? 72 : H_CARTE;
    c->l = par == 3 ? L_VUE : (L_PAGE - (par - 1) * ecart) / par;
    if (colonne >= par || par == 1) colonne = 0;
    c->x = X0 + colonne * (c->l + (par == 3 ? (L_PAGE - 3 * L_VUE) / 2 : ecart));
    c->y = colonne ? y_fin - ecart + 2 - c->h : y_fin;
    if (!colonne) y_fin += c->h + ecart - 2;
    colonne = par > 1 ? (colonne + 1) % par : 0;
    return c;
}

static struct carte *lien(const char *icone, const char *nom_carte, const char *sous, int p) { return carte(C_LIEN, icone, nom_carte, sous, A_PAGE, p); }

static void programme(const char *icone, const char *nom_carte, const char *sous, int x) {
    struct carte *c = carte(C_LIEN, icone, nom_carte, sous, A_LANCER, x);
    if (conf_absente(programmes[x])) { c->grise = 1; snprintf(c->sous, sizeof c->sous, "Pas installé"); }
}

static void interrupteur(const char *icone, const char *nom_carte, const char *sous, int action, int oui) { carte(C_INTER, icone, nom_carte, sous, action, 0)->oui = oui; }

static void absente(int genre, const char *icone, const char *nom_carte) { carte(genre, icone, nom_carte, PAS_ENCORE, A_RIEN, 0)->grise = 1; }

static void info(const char *icone, const char *nom_carte, const char *sous, const char *valeur) {
    snprintf(carte(C_INFO, icone, nom_carte, sous, A_RIEN, 0)->valeur, 80, "%.79s", valeur);
}

static void jauge(const char *icone, const char *nom_carte, double pris, double total) {
    char sous[80];
    if (total <= 0) return;
    if (total >= 1024 * 1024) snprintf(sous, sizeof sous, "%.1f Go pris sur %.1f Go", pris / 1048576, total / 1048576);
    else snprintf(sous, sizeof sous, "%.0f Mo pris sur %.0f Mo", pris / 1024, total / 1024);
    for (char *p = sous; *p; p++) if (*p == '.') *p = ',';
    carte(C_JAUGE, icone, nom_carte, sous, A_RIEN, 0)->oui = (int)(pris * 1000 / total);
}

static void processeur(char *but, size_t place) {
    unsigned r[13] = { 0 }, a, b, c, e;
    snprintf(but, place, "x86, 32 bits");
    if (__get_cpuid_max(0x80000000, NULL) < 0x80000004) return;
    for (unsigned i = 0; i < 3; i++) { __cpuid(0x80000002 + i, a, b, c, e); r[i * 4] = a; r[i * 4 + 1] = b; r[i * 4 + 2] = c; r[i * 4 + 3] = e; }
    char *t = conf_nettoyer((char *)r);
    if (*t) snprintf(but, place, "%.48s", t);
}

static void page_systeme(void) {
    char t[80], ligne[128];
    double total = 0, libre = -1, v;
    struct statvfs s;
    struct sysinfo i;
    snprintf(t, sizeof t, "%d x %d", DisplayWidth(d, ecran), DisplayHeight(d, ecran));
    info("p-systeme", "Écran", "La taille de l'image", t);
    processeur(t, sizeof t);
    info("p-puce", "Processeur", t, "");
    FILE *f = fopen("/proc/meminfo", "r");
    while (f && fgets(ligne, sizeof ligne, f)) {
        if (sscanf(ligne, "MemTotal: %lf", &v) == 1) total = v;
        if (sscanf(ligne, "MemAvailable: %lf", &v) == 1) libre = v;
    }
    if (f) fclose(f);
    if (libre >= 0) jauge("p-puce", "Mémoire", total - libre, total);
    if (statvfs("/", &s) == 0) jauge("p-disque", "Disque", (double)(s.f_blocks - s.f_bfree) * (double)s.f_frsize / 1024, (double)s.f_blocks * (double)s.f_frsize / 1024);
    if (sysinfo(&i) == 0) {
        long m = i.uptime / 60;
        if (m >= 60) snprintf(t, sizeof t, "%ld h %02ld", m / 60, m % 60);
        else snprintf(t, sizeof t, "%ld minute%s", m, m > 1 ? "s" : "");
        info("p-heure", "Allumé depuis", "Le temps depuis le démarrage", t);
    }
    absente(C_INFO, "volume", "Son");
    programme("taches", "Gestionnaire des tâches", "Les programmes Windows ouverts", X_TACHES);
    snprintf(carte(C_BOUTON, "cadenas", "Verrouiller l'écran", "L'ordinateur reste allumé, tes programmes continuent", A_VERROUILLER, 0)->valeur, 80, "Verrouiller");
    carte(C_BOUTON, "p-maj", "Redémarrer", a_confirmer == A_REDEMARRER ? "Sûr ? Reclique : ce qui n'est pas enregistré sera perdu" : "Ferme tout et repart", A_REDEMARRER, 0);
    carte(C_BOUTON, "arret", "Éteindre", a_confirmer == A_ETEINDRE ? "Sûr ? Reclique : ce qui n'est pas enregistré sera perdu" : "Ferme tout et arrête l'ordinateur", A_ETEINDRE, 0);
}

static void construire(int p) {
    static const char *const touches[][2] = {
        { "Ctrl + Alt + L", "Passer du monde Wine au monde Linux" }, { "Ctrl + Alt + 1 à 4", "Aller à un bureau" },
        { "Ctrl + Alt + flèches", "Bureau d'avant, bureau d'après" }, { "Ctrl + Alt + Maj + flèches", "Y emmener la fenêtre" },
        { "Ctrl + Alt + A", "Ouvrir l'Atelier" }, { "Alt + Tab", "Changer de fenêtre" }, { "Ctrl + Alt + V, ou Windows + L", "Verrouiller l'écran" }, { "Impr. écran", "Photo de tout l'écran" },
        { "Alt + Impr. écran", "Photo de la fenêtre" }, { "Ctrl + Alt + P", "Photo, si Impr. écran ne marche pas" } };
    static const char *const jours[] = { "dimanche", "lundi", "mardi", "mercredi", "jeudi", "vendredi", "samedi" };
    static const char *const mois[] = { "janvier", "février", "mars", "avril", "mai", "juin", "juillet", "août", "septembre", "octobre", "novembre", "décembre" };
    char t[120];
    struct carte *c;
    struct utsname u;
    time_t m = time(NULL);
    struct tm h;
    nb_cartes = colonne = 0;
    y_fin = 0;
    localtime_r(&m, &h);
    switch (p) {
    case P_ACCUEIL:
        carte(C_HEROS, "lexos", "LexOS", "Un système, deux mondes", A_PAGE, P_FOND);
        lien("image", "Fond d'écran", "Choisis ton image", P_FOND);
        lien("cadenas", "Verrou", a_un_code() ? "Ton code est prêt" : "Choisis un code pour verrouiller l'écran", P_VERROU);
        lien("p-veille", "Écran de veille", "L'animation du Portail, quand rien ne bouge", P_VEILLE);
        lien("p-etoile", "Favoris", "Les applications du dock de droite", P_FAVORIS);
        lien("p-touches", "Raccourcis", "Les touches de LexOS", P_TOUCHES);
        break;
    case P_SYSTEME: page_systeme(); break;
    case P_APPAREILS:
        carte(C_TUILE, "p-appareils", "Souris", "Branchée", A_RIEN, 0)->oui = 1;
        carte(C_TUILE, "p-touches", "Clavier", "Branché, canadien français", A_RIEN, 0)->oui = 1;
        absente(C_INTER, "bluetooth", "Bluetooth");
        interrupteur("p-appareils", "Souris pour gaucher", "Échange le bouton gauche et le bouton droit", A_GAUCHER, gaucher);
        c = carte(C_CHOIX, "p-touches", "Répétition du clavier", "Quand tu gardes une touche enfoncée", A_CLAVIER, 0);
        snprintf(c->valeur, sizeof c->valeur, "Lente|Normale|Rapide");
        c->oui = clavier;
        absente(C_INFO, "p-imprimante", "Imprimantes");
        break;
    case P_RESEAU:
        absente(C_INTER, "wifi", "Wi-Fi");
        absente(C_INFO, "p-reseau", "Internet par câble");
        absente(C_INTER, "p-securite", "VPN");
        break;
    case P_PERSO:
        lien("image", "Fond d'écran", "Ton image LexOS Pro, ou une image de ton bureau", P_FOND);
        lien("p-veille", "Écran de veille", "L'animation du Portail, et après combien de temps", P_VEILLE);
        lien("p-etoile", "Favoris", "Les applications du dock de droite", P_FAVORIS);
        info("p-perso", "Couleurs", "Le thème de LexOS", "Noir, orange, vert gamer");
        interrupteur("lexos", "Animations des Paramètres", "Les cartes arrivent une par une, lettre par lettre", A_ANIMER, animations);
        break;
    case P_APPLIS:
        programme("magasin", "Magasin", "Trouver et installer des programmes", X_MAGASIN);
        programme("programmes", "Installer ou enlever", "Les programmes Windows installés", X_ENLEVER);
        lien("p-etoile", "Favoris", "Les applications du dock de droite", P_FAVORIS);
        programme("reglages", "Réglages de Wine", "Pour les programmes Windows difficiles", X_WINE);
        break;
    case P_COMPTES:
        if (saisie == S_NOM) { snprintf(t, sizeof t, "%s_", nom_neuf); carte(C_SAISIE, "p-comptes", "Écris ton nom, puis Entrée", t, A_RIEN, 0); }
        else snprintf(carte(C_BOUTON, "p-comptes", nom, "Ton nom sur cet ordinateur", A_NOM, 0)->valeur, 80, "Changer");
        carte(C_TITRE, "", "Ta photo", "", A_RIEN, 0);
        for (int i = 1; i <= 2; i++) carte(C_TUILE, i == 1 ? "profil" : "profil-2", i == 1 ? "Le masque" : "La casquette", photo_profil == i ? "Choisie" : "Clique pour la prendre", A_PROFIL, i)->oui = photo_profil == i;
        lien("cadenas", "Ton code", "Pour verrouiller l'écran", P_VERROU);
        break;
    case P_HEURE:
        snprintf(t, sizeof t, "%s %d%s %s %d", jours[h.tm_wday], h.tm_mday, h.tm_mday == 1 ? "er" : "", mois[h.tm_mon], h.tm_year + 1900);
        c = carte(C_INFO, "p-heure", "Heure", t, A_RIEN, 0);
        snprintf(c->valeur, sizeof c->valeur, "%02d:%02d", h.tm_hour, h.tm_min);
        info("p-reseau", "Fuseau horaire", h.tm_isdst > 0 ? "Heure avancée" : "Heure normale", !strncmp(tzname[0], "EST", 3) ? "Heure de l'Est" : tzname[0]);
        info("p-comptes", "Langue", "Les menus de LexOS", "Français (Québec)");
        info("p-touches", "Clavier", "Les accents sont prêts", "Canadien français");
        break;
    case P_JEUX:
        programme("demineur", "Démineur", "Le classique, pour commencer", X_DEMINEUR);
        programme("magasin", "Trouver des jeux", "Dans le Magasin", X_MAGASIN);
        absente(C_INFO, "p-jeux", "Manette");
        absente(C_INFO, "p-puce", "Carte graphique et jeux 3D");
        break;
    case P_TOUCHES:
        interrupteur("lexos", "Animations des Paramètres", "Les cartes arrivent une par une, lettre par lettre", A_ANIMER, animations);
        carte(C_TITRE, "", "Les touches", "", A_RIEN, 0);
        for (int i = 0; i < (int)(sizeof touches / sizeof *touches); i++) info("p-touches", touches[i][1], touches[i][0], "");
        break;
    case P_SECURITE:
        lien("cadenas", "Verrou", a_un_code() ? "Ton code est prêt" : "Aucun code pour l'instant", P_VERROU);
        info("p-securite", "Programmes Windows", "Ils roulent dans un enclos, sous leur propre utilisateur", "Protégé");
        programme("corbeille", "Corbeille", "Ramener ou effacer ce que tu as jeté", X_CORBEILLE);
        break;
    case P_MAJ:
        info("lexos", "LexOS", "Par Alex Marceau Prevost", "");
        if (uname(&u) == 0) { snprintf(t, sizeof t, "%.40s, %.20s", u.sysname, u.machine); info("p-puce", "Le noyau", "Écrit à partir de zéro, en C", t); }
        info("p-securite", "Licence", "Libre et ouvert", "GPL-3.0-or-later");
        absente(C_INFO, "p-maj", "Mises à jour par Internet");
        snprintf(cartes[nb_cartes - 1].sous, sizeof cartes->sous, "Pas encore : une nouvelle version arrive avec une nouvelle ISO");
        break;
    case P_FOND:
        for (int i = 0; i < nb_fonds; i++) carte(C_FOND, "", liste[i].nom, "", A_FOND, i)->oui = est_choisi(i);
        break;
    case P_VEILLE:
        c = carte(C_CHOIX, "p-veille", "Après combien de temps", "En minutes, sans toucher à rien", A_VEILLE, 0);
        snprintf(c->valeur, sizeof c->valeur, "1|3|5|10|30|Jamais");
        c->oui = -1;
        for (int i = 0; i < NB_MINUTES; i++) if (minutes[i] == veille) c->oui = i;
        snprintf(carte(C_BOUTON, "lexos", "L'animation du Portail", "Ton image arrive, et le néon respire", A_VOIR, 0)->valeur, 80, "Voir");
        interrupteur("cadenas", "Verrouiller avec la veille", a_un_code() ? "Il faudra ton code pour revenir" : "Choisis d'abord un code, à la page Verrou", A_AVEC, avec_verrou);
        break;
    case P_FAVORIS:
        for (int i = 0; i < menu.nb; i++) {
            c = carte(C_INTER, *menu.a[i].icone == '/' ? "programmes" : menu.a[i].icone, menu.a[i].nom, dans_dock(&menu.a[i]) ? "Dans le dock de droite" : "", A_FAVORI, i);
            c->oui = dans_dock(&menu.a[i]);
        }
        break;
    case P_VERROU: {
        static const char *const quoi[] = { "", "Ton code d'en ce moment, puis Entrée", "Ton nouveau code, puis Entrée", "Encore une fois, pour être sûr" };
        int un = a_un_code();
        if (saisie > S_RIEN && saisie < S_NOM) {
            char points[CODE_MAX * 3 + 8] = "";
            for (int i = 0; code[i] && i < 40; i++) strcat(points, "●");
            strcat(points, "_");
            carte(C_SAISIE, "cadenas", quoi[saisie], points, A_RIEN, 0);
        } else {
            c = carte(C_BOUTON, "cadenas", un ? "Ton code est prêt" : "Aucun code", un ? "Il rouvre l'écran" : "Choisis au moins 4 signes", A_CODE, 0);
            snprintf(c->valeur, sizeof c->valeur, un ? "Changer" : "Choisir");
        }
        if (un) {
            snprintf(carte(C_BOUTON, "p-securite", "Verrouiller maintenant", "Ctrl + Alt + V, ou Windows + L", A_VERROUILLER, 0)->valeur, 80, "Verrouiller");
            interrupteur("p-veille", "Verrouiller avec la veille", "Il faudra ton code pour revenir", A_AVEC, avec_verrou);
            snprintf(carte(C_BOUTON, "corbeille", "Enlever le code", "L'écran ne se verrouillera plus", A_ENLEVER, 0)->valeur, 80, "Enlever");
        }
        info("p-accueil", "Quand tu pars", "L'ordinateur reste allumé et tes programmes continuent", "");
        info("p-securite", "Ce qu'il vaut", "Il arrête quelqu'un qui passe, pas quelqu'un qui redémarre", "");
        break;
    }
    default: break;
    }
}

/* ---- la recherche ---- */

static void trouver(void) {
    static struct { char icone[24], titre[100]; int page; } r[14];
    char bout[48], t[320], a[320];
    int n = 0;
    simplifier(cherche, bout, sizeof bout);
    for (int p = 0; p < NB_PAGES; p++) {
        simplifier(pages[p].nom, t, sizeof t);
        if (n < 14 && strstr(t, bout)) { snprintf(r[n].icone, 24, "%s", pages[p].icone); snprintf(r[n].titre, 100, "%s", pages[p].nom); r[n++].page = p; }
        construire(p);
        for (int i = 0; i < nb_cartes && n < 14; i++) {
            const struct carte *c = &cartes[i];
            int deja = c->genre == C_TITRE || c->genre == C_HEROS || c->action == A_PAGE;
            for (int k = 0; k < n; k++) deja |= r[k].page == p && !strcmp(r[k].titre, c->titre);
            snprintf(a, sizeof a, "%s %s", c->titre, c->grise ? "" : c->sous);
            simplifier(a, t, sizeof t);
            if (deja || !strstr(t, bout)) continue;
            snprintf(r[n].icone, 24, "%s", *c->icone ? c->icone : "image");
            snprintf(r[n].titre, 100, "%s", c->titre);
            r[n++].page = p;
        }
    }
    nb_cartes = y_fin = colonne = 0;
    for (int i = 0; i < n; i++) lien(r[i].icone, r[i].titre, pages[r[i].page].nom, r[i].page);
    if (!n) carte(C_TITRE, "", "Rien à ce nom", "", A_RIEN, 0);
}

static void refaire_cartes(void) {
    if (*cherche) trouver(); else construire(page);
    int max = y_fin - (H - Y_VUE - 14);
    if (defile > max) defile = max;
    if (defile < 0) defile = 0;
}

/* ---- dessiner ---- */

static struct { char nom[24]; int taille; struct icone ic; } images[96];
static int nb_images;

static const struct icone *icone(const char *n, int taille) {
    char chemin[200];
    for (int i = 0; i < nb_images; i++) if (images[i].taille == taille && !strcmp(images[i].nom, n)) return &images[i].ic;
    int i = nb_images < 96 ? nb_images++ : 95;
    if (i == 95) free(images[i].ic.rvba);
    snprintf(images[i].nom, sizeof images[i].nom, "%s", n);
    images[i].taille = taille;
    snprintf(chemin, sizeof chemin, ICONES "%s.pam", n);
    images[i].ic = lire_icone(chemin, taille);
    return &images[i].ic;
}

static void poser(const char *n, int taille, int x, int y, int alpha) {
    const struct icone *ic = icone(n, taille);
    if (ic->rvba) poser_icone(&toile, ic, x, y, haut_vue, bas_vue, alpha * force / 256);
}

/* Le nom de la partie k d'un choix « a|b|c », et sa place. Rend 0 apres la derniere. */
static int segment(const struct carte *c, int k, char *n, size_t place, int *x, int *l) {
    int total = 0, avant = 0, vu = 0, i = 0;
    for (const char *p = c->valeur; ; i++) {
        int t = (int)strcspn(p, "|"), lt = largeur_texte(police, p, t) + 22;
        if (i < k) avant += lt + 4;
        if (i == k) { snprintf(n, place, "%.*s", t, p); *l = lt; vu = 1; }
        total += lt + 4;
        if (!p[t]) break;
        p += t + 1;
    }
    *x = c->x + c->l - 14 - total + 4 + avant;
    return vu;
}

static int large_bouton(const struct carte *c) { const char *t = *c->valeur ? c->valeur : c->titre; int l = largeur_texte(grasse, t, (int)strlen(t)) + 28; return l; }

/* Ou en est l'arrivee de la carte i : 0 a 256, et combien de lettres de son nom. */
static int arriver(int i, long t, int *lettres) {
    *lettres = 1000;
    if (!arrivee) return 256;
    long u = t - arrivee - (long)i * PAS_MS;
    if (u <= 0) { *lettres = 0; return 0; }
    *lettres = (int)(u / LETTRE_MS);
    if (u >= GLISSE_MS) return 256;
    int reste = (int)(256 - 256 * u / GLISSE_MS);
    return 256 - (int)((long)reste * reste * reste / 65536);            /* vite, puis doux */
}

static XftColor voile(const XftColor *c, int f) {       /* la meme couleur, a moitie transparente */
    XftColor v = *c;
    v.color.red = (unsigned short)(c->color.red * f / 256); v.color.green = (unsigned short)(c->color.green * f / 256);
    v.color.blue = (unsigned short)(c->color.blue * f / 256); v.color.alpha = (unsigned short)(0xFFFF * f / 256);
    return v;
}

/* Le nom, une lettre a la fois : la derniere arrivee est encore verte. Il garde la place du nom entier. */
static XftColor vert;
static void epeler(XftFont *f, const XftColor *c, int x, int y, int l, const char *t, int lettres) {
    int n = 0, k = 0, avant = 0;
    for (; t[n] && k < lettres; k++) { avant = n; n++; while (((unsigned char)t[n] & 0xC0) == 0x80) n++; }
    if (!t[n]) { ecrire(f, c, x, y, l, t); return; }
    if (!n) return;
    char debut[200];
    snprintf(debut, sizeof debut, "%.*s", avant, t);
    int la = largeur_texte(f, debut, avant);
    if (la > l) { ecrire(f, c, x, y, l, t); return; }
    ecrire(f, c, x, y, l, debut);
    XftDrawStringUtf8(dessin, &vert, f, x + la, y, (const FcChar8 *)t + avant, n - avant);
}

static void peindre_carte(const struct carte *c, int y, int i) {
    int dessus = i == survol && c->action != A_RIEN && !c->grise, m = y + c->h / 2;
    unsigned bord = dessus ? 0xb84a00 : 0x26282d, fond = dessus ? 0x1f1a17 : 0x17191d;
    int alpha = c->grise ? 90 : 255;
    if (c->genre == C_TITRE) return;
    if (c->genre == C_FOND) {
        struct fond *f = &liste[c->arg];
        preparer_vue(f);
        boite(c->x - 3, y - 3, L_VUE + 6, H_VUE + 6, 8, c->oui ? VERT : bord, c->oui ? VERT : bord);
        boite(c->x, y, L_VUE, H_VUE, 6, 0x0c0d0f, 0x1b1d21);
        for (int j = 0; f->vue.rvb && j < H_VUE; j++)
            for (int k = 0; k < L_VUE && y + j >= haut_vue && y + j < bas_vue; k++) {
                const unsigned char *q = f->vue.rvb + (j * L_VUE + k) * 3;
                melanger(toile.rvb + ((y + j) * L + c->x + k) * 3, q[0], q[1], q[2], dans_arrondi(k, j, L_VUE, H_VUE, 6) * force / 256);
            }
        return;
    }
    if (c->genre == C_SAISIE) { bord = ORANGE; fond = 0x0c0d0f; }
    if (c->genre == C_TUILE && c->oui && c->action) bord = VERT;
    boite(c->x, y, c->l, c->h, 8, bord, fond);
    if (c->genre == C_TUILE) { poser(c->icone, 64, c->x + (c->l - 64) / 2, y + 16, alpha); if (c->oui) boite(c->x + 14, y + 14, 10, 10, 5, VERT, VERT); return; }
    if (c->genre == C_HEROS) {
        struct fond *f = liste;
        for (int k = 0; k < nb_fonds; k++) if (est_choisi(k)) f = &liste[k];
        preparer_vue(f);
        for (int j = 0; f->vue.rvb && j < H_VUE; j++)
            for (int k = 0; k < L_VUE && y + 8 + j >= haut_vue && y + 8 + j < bas_vue; k++) {
                const unsigned char *q = f->vue.rvb + (j * L_VUE + k) * 3;
                melanger(toile.rvb + ((y + 8 + j) * L + c->x + 8 + k) * 3, q[0], q[1], q[2], dans_arrondi(k, j, L_VUE, H_VUE, 6) * force / 256);
            }
        return;
    }
    poser(c->icone, 30, c->x + 16, y + 15, alpha);
    if (c->genre == C_JAUGE) {
        int lj = c->l - 62 - 18, plein = lj * (c->oui > 1000 ? 1000 : c->oui) / 1000;
        boite(c->x + 62, y + 54, lj, 7, 3, 0x33363c, 0x33363c);
        if (plein > 6) boite(c->x + 62, y + 54, plein, 7, 3, c->oui > 900 ? 0xff3b30 : ORANGE, c->oui > 900 ? 0xff3b30 : ORANGE);
    }
    if (c->genre == C_INTER) {                          /* orange : arrete ; vert : active */
        unsigned v = c->grise ? 0x3a3d43 : c->oui ? VERT : ORANGE;
        boite(c->x + c->l - 60, m - 12, 44, 24, 12, v, c->grise ? 0x1b1d21 : c->oui ? VERT : 0x3a1a05);
        boite(c->x + c->l - (c->oui ? 37 : 55), m - 8, 16, 16, 8, c->oui ? 0x0c0d0f : v, c->oui ? 0x0c0d0f : v);
    }
    if (c->genre == C_BOUTON) { int l = large_bouton(c); boite(c->x + c->l - 14 - l, m - 16, l, 32, 6, a_confirmer && a_confirmer == c->action ? 0xff3b30 : ORANGE, a_confirmer && a_confirmer == c->action ? 0xc02418 : dessus ? ORANGE : 0xcc5200); }
    if (c->genre == C_CHOIX) {
        char n[32];
        int x, l;
        for (int k = 0; segment(c, k, n, sizeof n, &x, &l); k++) boite(x, m - 14, l, 28, 6, k == c->oui ? VERT : ORANGE, k == c->oui ? VERT : 0x2a1a0d);
    }
}

static void ecrire_carte(const struct carte *c, int y, int lettres) {
    int m = y + c->h / 2, xt = c->x + 62, droite = c->x + c->l - 16;
    XftColor cp = voile(c->grise ? &gris : &pale, force), cb = c->grise ? gris : blanc, cv = voile(&blanc, force), co = voile(&orange, force), cn = voile(&noir, force);
    if (c->genre == C_TITRE) { epeler(grasse, &blanc, c->x + 2, y + 21, c->l, c->titre, lettres); return; }
    if (c->genre == C_FOND) { if (!liste[c->arg].vue.rvb) centrer(police, &cp, c->x, y + 62, L_VUE, "Illisible"); centrer(c->oui ? grasse : police, c->oui ? &cv : &cp, c->x, y + H_VUE + 20, L_VUE, c->titre); return; }
    if (c->genre == C_TUILE) {
        int n = largeur_texte(grasse, c->titre, (int)strlen(c->titre));
        epeler(grasse, &cb, c->x + (c->l - n) / 2, y + 106, c->l, c->titre, lettres);
        centrer(police, &cp, c->x, y + 128, c->l, c->sous);
        return;
    }
    if (c->genre == C_HEROS) {
        epeler(titre, &blanc, c->x + L_VUE + 34, y + 50, c->l, c->titre, lettres);
        ecrire(police, &cp, c->x + L_VUE + 34, y + 76, c->l - L_VUE - 50, c->sous);
        ecrire(police, &co, c->x + L_VUE + 34, y + 100, c->l - L_VUE - 50, "Changer l'image");
        return;
    }
    if (c->genre == C_LIEN) { ecrire(titre, &cp, droite - 10, m + 7, 20, "›"); droite -= 24; }
    if (c->genre == C_INTER) {
        const char *etat = c->oui ? "Activé" : "Désactivé";
        int n = largeur_texte(police, etat, (int)strlen(etat));
        XftColor ce = voile(c->grise ? &gris : c->oui ? &vert : &pale, force);
        ecrire(police, &ce, droite - 56 - n, m + 5, n + 4, etat);
        droite -= 66 + n;
    }
    if (c->genre == C_BOUTON) { int l = large_bouton(c); ecrire(grasse, &cv, droite + 2 - l + 14, m + 5, l, *c->valeur ? c->valeur : c->titre); droite -= l + 10; }
    if (c->genre == C_INFO && *c->valeur) { int n = largeur_texte(grasse, c->valeur, (int)strlen(c->valeur)); ecrire(grasse, &cv, droite - n, m + 5, n + 4, c->valeur); droite -= n + 14; }
    if (c->genre == C_CHOIX) {
        char n[32];
        int x, l;
        for (int k = 0; segment(c, k, n, sizeof n, &x, &l); k++) { ecrire(police, k == c->oui ? &cn : &cv, x + 11, m + 5, l, n); if (!k) droite = x - 10; }
    }
    int un = !*c->sous || c->genre == C_JAUGE;
    epeler(grasse, &cb, xt, c->genre == C_JAUGE ? y + 24 : un ? m + 5 : m - 4, droite - xt, c->titre, lettres);
    if (*c->sous) ecrire(police, c->genre == C_SAISIE ? &cv : &cp, xt, c->genre == C_JAUGE ? y + 44 : m + 15, droite - xt, c->sous);
}

static void dessiner(void) {
    long t = vie_heure();
    int lettres, venue = 0, mere = page >= NB_GRANDES && !*cherche, active = *cherche ? -1 : mere ? pages[page].mere : page, max = y_fin - (H - Y_VUE - 14);
    static int decale[MAX_CARTES], part[MAX_CARTES], combien[MAX_CARTES];
    remplir(0, 0, L, H, 0x0c0d0f);
    haut_vue = Y_VUE - 4;
    bas_vue = H;
    for (int i = 0; i < nb_cartes; i++) {
        int y = Y_VUE + cartes[i].y - defile;
        part[i] = 0;
        if (y + cartes[i].h < Y_VUE - 4 || y >= H) continue;
        part[i] = force = arriver(venue++, t, &lettres);
        combien[i] = lettres;
        decale[i] = y + (256 - force) * 26 / 256;
        if (force) peindre_carte(&cartes[i], decale[i], i);
    }
    /* tout est arrive ? la plus longue ligne a fini de s'ecrire */
    if (arrivee && t - arrivee > venue * PAS_MS + 60 * LETTRE_MS) arrivee = 0;
    force = 256;
    haut_vue = 0;
    remplir(0, 0, L_COTE, H, 0x101114);
    boite(X0, 14, L_PAGE, 36, 18, *cherche ? ORANGE : 0x33363c, 0x17191d);
    poser("rechercher", 18, X0 + 14, 23, 255);
    poser(photo_profil == 2 ? "profil-2" : "profil", 58, 14, 67, 255);
    for (int i = 0; i < NB_GRANDES; i++) {
        int y = Y_LISTE + i * H_LISTE;
        const struct icone *ic = icone(pages[i].icone, 24);
        static const struct vie sans;
        if (i == active || i == survol_page) boite(8, y, L_COTE - 16, H_LISTE - 3, 7, i == active ? 0x33363c : 0x1b1d21, i == active ? 0x24262b : 0x1b1d21);
        if (i == active) boite(8, y + 8, 4, H_LISTE - 19, 2, VERT, VERT);
        if (ic->rvba) poser_vivante(&toile, ic, &sans, ou_page[i], 22, y + 5, 0, H, 255);
    }
    if (mere) boite(X0 - 4, 72, 32, 32, 6, survol_retour ? ORANGE : 0x33363c, 0x17191d);
    if (max > 0) {
        int zone = H - Y_VUE - 14, b = zone * zone / y_fin;
        boite(L - 11, Y_VUE + (zone - b) * defile / max, 4, b, 2, 0x55585f, 0x55585f);
    }
    int dit = *message && t - message_a < 5000, lm = dit ? largeur_texte(police, message, (int)strlen(message)) + 32 : 0;
    if (lm > L_PAGE) lm = L_PAGE;
    if (dit) boite(X0 + (L_PAGE - lm) / 2, H - 52, lm, 36, 8, VERT, 0x0c0d0f);
    envoyer_toile(d, &toile, image, DefaultGC(d, ecran));

    XRectangle vue = { L_COTE, Y_VUE - 4, L - L_COTE, (unsigned short)((dit ? H - 53 : H) - Y_VUE + 4) };
    XftDrawSetClipRectangles(dessin, 0, 0, &vue, 1);
    for (int i = 0; i < nb_cartes; i++) if ((force = part[i])) ecrire_carte(&cartes[i], decale[i], combien[i]);
    force = 256;
    XftDrawSetClip(dessin, None);
    ecrire(grasse, &blanc, 20, 37, L_COTE - 30, "Paramètres");
    ecrire(grasse, &blanc, 82, 92, L_COTE - 86, nom);
    ecrire(police, &pale, 82, 112, L_COTE - 86, "Cet ordinateur");
    for (int i = 0; i < NB_GRANDES; i++) ecrire(i == active ? grasse : police, &blanc, 58, Y_LISTE + i * H_LISTE + 21, L_COTE - 70, pages[i].nom);
    char ligne[80];
    snprintf(ligne, sizeof ligne, "%s_", cherche);
    ecrire(police, *cherche ? &blanc : &gris, X0 + 42, 37, L_PAGE - 60, *cherche ? ligne : "Rechercher un paramètre : tape son nom");
    if (mere) { ecrire(titre, &blanc, X0 + 6, 95, 20, "‹"); snprintf(ligne, sizeof ligne, "%s  ›  %s", pages[pages[page].mere].nom, pages[page].nom); }
    else snprintf(ligne, sizeof ligne, "%s", *cherche ? "Résultats" : pages[page].nom);
    ecrire(titre, &blanc, X0 + (mere ? 40 : 0), 96, L_PAGE - 40, ligne);
    if (dit) ecrire(police, &blanc, X0 + (L_PAGE - lm) / 2 + 16, H - 29, lm - 28, message);
    montrer();
}

/* ---- agir ---- */

static int sous(int x, int y) {
    if (y < Y_VUE - 4) return -1;
    for (int i = 0; i < nb_cartes; i++) {
        const struct carte *c = &cartes[i];
        int yy = Y_VUE + c->y - defile;
        if (x >= c->x && x < c->x + c->l && y >= yy && y < yy + c->h) return i;
    }
    return -1;
}

static void aller_page(int p) {
    page = p;
    defile = a_confirmer = 0;
    survol = -1;
    survol_retour = 0;
    message[0] = cherche[0] = 0;
    demander(S_RIEN);
    arrivee = animations ? vie_heure() : 0;
}

static void agir(const struct carte *vise, int x) {
    struct carte c = *vise;                             /* la page peut se refaire en chemin */
    int k = -1, avant = a_confirmer;
    message[0] = 0;
    a_confirmer = 0;
    if (c.grise) return;
    if (c.genre == C_CHOIX) {
        char n[32];
        int xs, l;
        for (int i = 0; segment(&c, i, n, sizeof n, &xs, &l); i++) if (x >= xs && x < xs + l) k = i;
        if (k < 0) return;
    }
    if (c.genre == C_BOUTON && x < c.x + c.l - 14 - large_bouton(&c)) return;       /* seulement sur le bouton */
    switch (c.action) {
    case A_PAGE: aller_page(c.arg); break;
    case A_FOND:
        snprintf(message, sizeof message, "Je pose l'image…");
        message_a = vie_heure();
        dessiner();
        XFlush(d);
        poser_fond(&liste[c.arg]);
        break;
    case A_FAVORI: { struct appli a = menu.a[c.arg]; changer_favori(&a); break; }
    case A_VEILLE: if (noter("veille", minutes[k])) veille = minutes[k]; break;
    case A_VOIR: lancer("exec lexos-veille -maintenant"); break;
    case A_AVEC:
        if (!avec_verrou && !a_un_code()) aller_page(P_VERROU);
        else if (noter("verrou", !avec_verrou)) avec_verrou = !avec_verrou;
        break;
    case A_CODE: case A_ENLEVER:
        enlever = c.action == A_ENLEVER;
        demander(a_un_code() ? S_ANCIEN : S_NOUVEAU);
        break;
    case A_VERROUILLER: lancer("exec lexos-veille -verrouiller"); break;
    case A_LANCER: { char l[240]; snprintf(l, sizeof l, "exec %s", programmes[c.arg]); lancer(l); break; }
    case A_GAUCHER: if (noter("gaucher", !gaucher)) { gaucher = !gaucher; appliquer(); } break;
    case A_CLAVIER: if (noter("clavier", k)) { clavier = k; appliquer(); } break;
    case A_ANIMER: if (noter("animations", !animations)) animations = !animations; break;
    case A_NOM: snprintf(nom_neuf, sizeof nom_neuf, "%s", nom); demander(S_NOM); break;
    case A_PROFIL: if (noter("profil", c.arg)) photo_profil = c.arg; break;
    case A_ETEINDRE: case A_REDEMARRER:                 /* le premier clic pose la question */
        if (avant != c.action) a_confirmer = c.action;
        else lancer(c.action == A_ETEINDRE ? "exec /bin/arret eteindre" : "exec /bin/arret redemarrer");
        break;
    default: break;
    }
}

static int page_sous(int x, int y) {
    int i = (y - Y_LISTE) / H_LISTE;
    return x < L_COTE && y >= Y_LISTE && i < NB_GRANDES ? i : -1;
}
static int retour_sous(int x, int y) { return page >= NB_GRANDES && !*cherche && x >= X0 - 4 && x < X0 + 28 && y >= 72 && y < 104; }

static void cliquer(int x, int y) {
    int i = sous(x, y), p = page_sous(x, y);
    if (p >= 0) aller_page(p);
    else if (retour_sous(x, y)) aller_page(pages[page].mere);
    else if (x < L_COTE && y >= 60 && y < 130) aller_page(P_COMPTES);
    else if (i >= 0) agir(&cartes[i], x);
}

/* Rend 0 pour fermer. */
static int touche(XKeyEvent *e) {
    char signe[8];
    KeySym k = 0;
    int n = XLookupString(e, signe, sizeof signe, &k, NULL);
    if (saisie) { taper(e); return 1; }
    message[0] = 0;
    if (k == XK_Escape) {
        if (*cherche) aller_page(page);
        else if (page >= NB_GRANDES) aller_page(pages[page].mere);
        else return 0;
    } else if (k == XK_Down || k == XK_Up) aller_page(((page >= NB_GRANDES ? pages[page].mere : page) + (k == XK_Down ? 1 : NB_GRANDES - 1)) % NB_GRANDES);
    else if (k == XK_Next || k == XK_Prior) defile += k == XK_Next ? 300 : -300;
    else if ((k == XK_Return || k == XK_KP_Enter) && *cherche) { if (cartes[0].action == A_PAGE) aller_page(cartes[0].arg); }
    else if (k == XK_BackSpace || (n == 1 && !(e->state & (ControlMask | Mod1Mask | Mod4Mask)))) {
        if (k == XK_space && !*cherche) return 1;
        ecrire_signe(cherche, 40, (unsigned char)signe[0], k);
        defile = 0;
        survol = -1;
        arrivee = 0;                                    /* en tapant, tout de suite */
    }
    return 1;
}

/* Les icones de gauche bougent sous la souris. */
static int vivre(long ms) {
    int bouge = 0;
    for (int i = 0; i < NB_GRANDES; i++) bouge |= avancer_vie(&ou_page[i], i == survol_page, ms);
    return bouge;
}

int main(int nb, char **mots) {
    char classe[] = "parametres.exe", dit[sizeof message] = "";
    if (getenv("LEXOS_BUREAU")) dossier = getenv("LEXOS_BUREAU");
    if (getenv("LEXOS_FONDS")) fonds = getenv("LEXOS_FONDS");
    if (getenv("LEXOS_ETC")) etc = getenv("LEXOS_ETC");
    lire_reglages();
    if (nb > 1 && !strcmp(mots[1], "-appliquer")) {
        d = XOpenDisplay(NULL);
        if (!d) return 1;
        appliquer();
        XSetCloseDownMode(d, RetainPermanent);          /* seul sur le serveur, il le remettrait a neuf en partant */
        XCloseDisplay(d);
        return 0;
    }
    if (!ouvrir_fenetre("lexos-parametres", classe, "Paramètres", L, H)) return 1;
    XftColorAllocName(d, DefaultVisual(d, ecran), DefaultColormap(d, ecran), "#39ff14", &vert);
    lister_fonds();
    lire_favoris();
    aller_page(nb > 1 && !strcmp(mots[1], "-verrou") ? P_VERROU : P_ACCUEIL);
    refaire_cartes();
    dessiner();
    if (arrivee) arrivee = vie_heure();                 /* le premier dessin lit les icones : l'arrivee commence apres */
    long avant = vie_heure();
    int mouvement = 0;
    for (;;) {
        int refaire = 0;
        while (XPending(d)) {
            XEvent e;
            XNextEvent(d, &e);
            if (e.type == Expose) montrer();
            else if (e.type == MappingNotify) XRefreshKeyboardMapping(&e.xmapping);
            else if (e.type == FocusIn) { lister_fonds(); lire_favoris(); refaire = 1; }
            else if (e.type == MotionNotify || e.type == LeaveNotify) {
                int la = e.type == MotionNotify, s = la ? sous(e.xmotion.x, e.xmotion.y) : -1, p = la ? page_sous(e.xmotion.x, e.xmotion.y) : -1, r = la && retour_sous(e.xmotion.x, e.xmotion.y);
                if (s != survol || p != survol_page || r != survol_retour) { if (!mouvement) avant = vie_heure(); survol = s; survol_page = p; survol_retour = r; mouvement = refaire = 1; }
            } else if (e.type == ButtonPress) {
                if (e.xbutton.button == Button1) cliquer(e.xbutton.x, e.xbutton.y);
                if (e.xbutton.button == Button4) defile -= 60;
                if (e.xbutton.button == Button5) defile += 60;
                if (e.xbutton.button == Button4 || e.xbutton.button == Button5) arrivee = 0;
                refaire = 1;
                refaire_cartes();                       /* un deuxieme clic vise la nouvelle page */
            } else if (e.type == KeyPress) {
                if (!touche(&e.xkey)) return 0;
                refaire = 1;
                refaire_cartes();
            } else if (e.type == ClientMessage && (Atom)e.xclient.data.l[0] == a_fermer) return 0;
        }
        long t = vie_heure();
        if (strcmp(dit, message)) { strcpy(dit, message); message_a = t; refaire = 1; }
        if (*message && t - message_a >= 5000) { message[0] = dit[0] = 0; refaire = 1; }
        if (mouvement) { mouvement = vivre(t - avant); refaire = 1; }
        avant = t;
        if (refaire) refaire_cartes();
        if (refaire || arrivee) { dessiner(); XSync(d, False); }
        if (XPending(d)) continue;
        int attendre = arrivee || mouvement ? VIE_MS : *message ? 500 : page == P_SYSTEME && !*cherche ? 5000 : page == P_HEURE && !*cherche ? (int)(60 - time(NULL) % 60) * 1000 : -1;
        struct pollfd pf = { ConnectionNumber(d), POLLIN, 0 };
        int n = poll(&pf, 1, attendre);
        if (n > 0 && (pf.revents & (POLLERR | POLLHUP))) return 0;
        if (n == 0 && attendre >= 1000) { refaire_cartes(); dessiner(); }
    }
}
