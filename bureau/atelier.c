/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - l'Atelier du cote Wine (lexos-atelier) : un bouton tout a gauche de la barre, et un
 * panneau qui glisse du bord gauche, avec une colonne d'outils :
 *   - Rangement : les fichiers du bureau, les notes, la liste et les applications au meme
 *     endroit ; on tape pour trouver, un clic ouvre ;
 *   - Systeme : le processeur et la memoire en direct (/proc/stat et /proc/meminfo), une fois
 *     par seconde, seulement quand on les regarde ;
 *   - A faire, Notes : gardes dans /home/wine/Atelier, en texte simple ;
 *   - Calcul, Minuterie (elle continue panneau ferme, puis previent par lexos-message), Calendrier.
 * Aucune IA ici : ia-system sera un programme a part, qu'on choisit d'installer.
 * Ctrl+Alt+A l'ouvre ou le ferme ; Echap le ferme. Au repos, rien n'est redessine.
 * Usage : lexos-atelier
 * LEXOS_BUREAU, LEXOS_ATELIER et LEXOS_ETC changent les dossiers (pour les essais). */
#include <X11/keysym.h>
#include <ctype.h>
#include <dirent.h>
#include <poll.h>
#include <sys/stat.h>
#include <time.h>
#include "photo.h"
#include "sur.h"
#include "vie.h"
#include "fenetre.h"
#include "conf.h"
#include "ouvrir.h"
#include "texte.h"

#define L        452
#define L_RAIL   78
#define X0       (L_RAIL + 18)
#define L_PAGE   (L - X0 - 18)
#define H_OUTIL  62
#define Y_VUE    72
#define L_BOUTON 108
#define ORANGE   0xff6a00
#define VERT     0x39ff14
#define FOND     0x0c0d0f
#define GLISSE_MS 200
#define PAS_MS   45
#define LETTRE_MS 24
#define MAX_TACHES 60
#define MAX_CHOSES 300
#define MAX_NOTES 8000
#define BLOCNOTES "/opt/wine/lib/wine/i386-windows/notepad.exe"
#define TACHES    "/opt/wine/lib/wine/i386-windows/taskmgr.exe"

enum { P_RANGEMENT, P_SYSTEME, P_FAIRE, P_NOTES, P_CALCUL, P_MINUTERIE, P_CALENDRIER, NB_PAGES };
static const struct { const char *nom, *titre, *icone; } pages[NB_PAGES] = {
    { "Rangement", "Rangement", "a-rangement" }, { "Système", "Le système en direct", "p-systeme" }, { "À faire", "À faire", "a-faire" },
    { "Notes", "Notes rapides", "a-notes" }, { "Calcul", "Calculatrice", "a-calcul" }, { "Minuterie", "Minuterie", "a-minuterie" },
    { "Calendrier", "Calendrier", "a-calendrier" } };
enum { A_RIEN, A_PAGE, A_FERMER, A_TRI, A_CHOSE, A_COCHE, A_OTE, A_TOUCHE, A_MINUTES, A_STOP, A_TACHES, A_MOIS, A_AUJ };

static const char *dossier = "/home/wine/Bureau", *atelier = "/home/wine/Atelier", *etc = "/etc/lexos";
static int H, page, ouvert, montree, defile, y_fin, survol = -1, glisse_de;     /* glisse_de : ou etait le panneau */
static long glisse, arrivee;                            /* quand il est parti ; quand la page s'est ouverte ; 0 : c'est fini */
static Window bouton, avant;                            /* avant : la fenetre qui avait le clavier */
static XftFont *mince;
static XftColor vert;
static Atom a_veille, a_cote, a_menu_ouvert, a_active;

/* ce qu'on tape */
static char cherche[60], saisie[80], compte[60], notes[MAX_NOTES];
static int notes_sales, notes_ratees;                   /* pas encore ecrites sur le disque ; il a refuse */
static struct { char t[80]; int faite; } taches[MAX_TACHES];
static int nb_taches, mois;                             /* mois : combien on s'eloigne de celui-ci */
static long fin_minuterie;

/* ---- le disque ---- */

static void chemin_de(char *but, size_t place, const char *nom) { snprintf(but, place, "%s/%s", atelier, nom); }

/* Ouvre <nom>.neuf ; garder() le met a la place de l'ancien, au proprietaire du dossier. */
static FILE *commencer(const char *nom) {
    char c[400];
    if (snprintf(c, sizeof c, "%s/%s.neuf", atelier, nom) >= (int)sizeof c) return NULL;    /* un chemin trop long : on n'ecrit pas */
    if (!vrai_dossier(atelier)) return NULL;
    unlink(c);                                          /* un reste d'une panne ; un lien s'efface sans etre suivi */
    return ouvrir_neuf(c);
}
static int garder(FILE *f, const char *nom) {
    char c[400], neuf[410];
    struct stat s;
    chemin_de(c, sizeof c, nom);
    snprintf(neuf, sizeof neuf, "%s.neuf", c);
    int ok = !ferror(f);
    if (stat(atelier, &s) == 0 && fchown(fileno(f), s.st_uid, s.st_gid) != 0) { }
    if (fclose(f) != 0) ok = 0;
    return ok && rename(neuf, c) == 0;
}

static void ecrire_taches(void) {
    FILE *f = commencer("a-faire.txt");
    if (!f) return;
    for (int i = 0; i < nb_taches; i++) fprintf(f, "[%c] %s\n", taches[i].faite ? 'x' : ' ', taches[i].t);
    garder(f, "a-faire.txt");
}

static void ecrire_notes(void) {
    if (!notes_sales) return;
    FILE *f = commencer("notes.txt");
    if (f) fputs(notes, f);
    notes_ratees = !f || !garder(f, "notes.txt");
    if (!notes_ratees) notes_sales = 0;
}

static void lire_affaires(void) {
    char c[400], ligne[200];
    chemin_de(c, sizeof c, "a-faire.txt");
    FILE *f = ouvrir_lecture(c);
    nb_taches = 0;
    while (f && nb_taches < MAX_TACHES && fgets(ligne, sizeof ligne, f)) {
        char *t = conf_nettoyer(ligne);
        int crochet = t[0] == '[' && t[1] && t[2] == ']';
        taches[nb_taches].faite = crochet && t[1] != ' ';
        t = conf_nettoyer(crochet ? t + 3 : t);
        if (*t) snprintf(taches[nb_taches++].t, sizeof taches->t, "%.78s", t);
    }
    if (f) fclose(f);
    if (notes_sales) return;                            /* ce qu'on tape passe avant */
    chemin_de(c, sizeof c, "notes.txt");
    f = ouvrir_lecture(c);
    size_t n = f ? fread(notes, 1, sizeof notes - 1, f) : 0, m = 0;
    for (size_t i = 0; i < n; i++) if (notes[i] == '\n' || (unsigned char)notes[i] >= ' ') notes[m++] = notes[i];
    notes[m] = 0;
    if (f) fclose(f);
}

/* ---- le rangement ---- */

enum { T_TOUT, T_FICHIERS, T_IMAGES, T_PROGRAMMES, NB_TRIS };
static const char *const tris[NB_TRIS] = { "Tout", "Fichiers", "Images", "Programmes" };
enum { O_PAGE, O_IMAGE, O_TEXTE, O_EXE, O_COMMANDE };
static struct chose { int genre, tri, ou; char nom[80], sous[40], icone[24], quoi[600]; } choses[MAX_CHOSES];
static int nb_choses, tri;
static struct liste menu;

static struct chose *chose(int genre, int t, const char *nom, const char *sous, const char *icone, const char *quoi) {
    char bout[60], n[160];
    if (nb_choses >= MAX_CHOSES || (tri != T_TOUT && t != tri)) return NULL;
    simplifier(cherche, bout, sizeof bout);
    simplifier(nom, n, sizeof n);
    if (*bout && !strstr(n, bout)) return NULL;
    struct chose *c = &choses[nb_choses++];
    c->genre = genre; c->tri = t; c->ou = 0;
    snprintf(c->nom, sizeof c->nom, "%.78s", nom);
    snprintf(c->sous, sizeof c->sous, "%s", sous);
    snprintf(c->icone, sizeof c->icone, "%.22s", icone);
    snprintf(c->quoi, sizeof c->quoi, "%s", quoi);
    return c;
}

static int visible(const struct dirent *e) { return e->d_name[0] != '.'; }

static void ranger(void) {
    struct dirent **t = NULL;
    char c[600];
    struct chose *x;
    nb_choses = 0;
    int n = scandir(dossier, &t, visible, alphasort);
    for (int i = 0; i < n; i++) {
        const char *nom = t[i]->d_name, *p = strrchr(nom, '.');
        struct stat s;
        snprintf(c, sizeof c, "%s/%s", dossier, nom);
        if (stat(c, &s) == 0 && S_ISREG(s.st_mode) && p) {
            if (est_photo(nom)) chose(O_IMAGE, T_IMAGES, nom, "Image du bureau", "image", c);
            else if (!strcasecmp(p, ".txt")) chose(O_TEXTE, T_FICHIERS, nom, "Texte du bureau", "blocnotes", c);
            else if (!strcasecmp(p, ".exe")) chose(O_EXE, T_PROGRAMMES, nom, "Programme du bureau", "programmes", c);
        }
        free(t[i]);
    }
    free(t);
    if ((x = chose(O_PAGE, T_FICHIERS, "Notes rapides", *notes ? "Dans l'Atelier" : "Vide", "a-notes", ""))) x->ou = P_NOTES;
    if ((x = chose(O_PAGE, T_FICHIERS, "À faire", "", "a-faire", ""))) {
        int reste = 0;
        for (int i = 0; i < nb_taches; i++) reste += !taches[i].faite;
        x->ou = P_FAIRE;
        snprintf(x->sous, sizeof x->sous, reste ? "%d chose%s à faire" : "Tout est fait", reste, reste > 1 ? "s" : "");
    }
    for (int i = 0; i < menu.nb; i++) {
        const struct appli *a = &menu.a[i];
        int deja = a->absente;
        for (int k = 0; k < i; k++) deja |= !strcmp(menu.a[k].commande, a->commande);
        if (!deja) chose(O_COMMANDE, T_PROGRAMMES, a->nom, "Application", *a->icone == '/' ? "programmes" : a->icone, a->commande);
    }
}

/* ---- le systeme ---- */

#define POINTS 60
static int cpu[POINTS], mem[POINTS], points;
static double mem_prise, mem_total;

static void mesurer(void) {
    static unsigned long long a_travail, a_total;
    unsigned long long v[8] = { 0 }, total = 0;
    double t = 0, libre = -1, x;
    char ligne[256];
    FILE *f = fopen("/proc/stat", "r");
    if (f) {
        if (fgets(ligne, sizeof ligne, f)) sscanf(ligne, "cpu %llu %llu %llu %llu %llu %llu %llu %llu", v, v + 1, v + 2, v + 3, v + 4, v + 5, v + 6, v + 7);
        fclose(f);
    }
    for (int i = 0; i < 8; i++) total += v[i];
    unsigned long long travail = total - v[3] - v[4], dt = total - a_total, dv = travail - a_travail;
    int c = a_total && total > a_total && dv <= dt ? (int)(dv * 100 / dt) : 0;
    a_total = total;
    a_travail = travail;
    f = fopen("/proc/meminfo", "r");
    while (f && fgets(ligne, sizeof ligne, f)) {
        if (sscanf(ligne, "MemTotal: %lf", &x) == 1) t = x;
        if (sscanf(ligne, "MemAvailable: %lf", &x) == 1) libre = x;
    }
    if (f) fclose(f);
    if (libre >= 0 && t > 0) { mem_total = t; mem_prise = t - libre; }
    memmove(cpu, cpu + 1, sizeof cpu - sizeof *cpu);
    memmove(mem, mem + 1, sizeof mem - sizeof *mem);
    cpu[POINTS - 1] = c;
    mem[POINTS - 1] = mem_total > 0 ? (int)(mem_prise * 100 / mem_total) : 0;
    if (points < POINTS) points++;
}

/* ---- dessiner : les formes et les zones tout de suite, les mots ensuite ---- */

static struct zone { int x, y, l, h, action, arg; } zones[MAX_CHOSES + 80];
static struct mot { XftFont *f; const XftColor *c; int x, y, l, milieu, lettres, coupe; char t[200]; } mots[400];
static int nb_zones, nb_mots, coupe;                    /* coupe : ce qui defile ne sort pas de la page */

static struct { char nom[24]; int taille; struct icone ic; } images[80];
static int nb_images;
static void poser(const char *n, int taille, int x, int y) {
    char chemin[200];
    int i = 0;
    while (i < nb_images && (images[i].taille != taille || strcmp(images[i].nom, n))) i++;
    if (i == nb_images) {
        if (i == 80) free(images[--i].ic.rvba); else nb_images++;
        snprintf(images[i].nom, sizeof images[i].nom, "%.22s", n);
        images[i].taille = taille;
        snprintf(chemin, sizeof chemin, ICONES "%s.pam", n);
        images[i].ic = lire_icone(chemin, taille);
    }
    if (images[i].ic.rvba) poser_icone(&toile, &images[i].ic, x, y, haut_vue, bas_vue, force * 255 / 256);
}

static void mot_(XftFont *f, const XftColor *c, int x, int y, int l, int milieu, const char *t) {
    if (nb_mots >= (int)(sizeof mots / sizeof *mots) || !force) return;
    struct mot *m = &mots[nb_mots++];
    *m = (struct mot){ f, c, x, y, l, milieu, 1000, coupe, "" };
    snprintf(m->t, sizeof m->t, "%.196s", t);
}
static void mot(XftFont *f, const XftColor *c, int x, int y, int l, const char *t) { mot_(f, c, x, y, l, 0, t); }
static void au_milieu(XftFont *f, const XftColor *c, int x, int y, int l, const char *t) { mot_(f, c, x, y, l, 1, t); }

/* Une zone qui repond au clic. Rend 1 si la souris est dessus. */
static int zone(int x, int y, int l, int h, int action, int arg) {
    if (nb_zones >= (int)(sizeof zones / sizeof *zones)) return 0;
    if (coupe) {
        if (y < haut_vue) { h -= haut_vue - y; y = haut_vue; }
        if (h <= 0 || y >= bas_vue) return 0;
    }
    zones[nb_zones] = (struct zone){ x, y, l, h, action, arg };
    return nb_zones++ == survol;
}

static void bouton_(int x, int y, int l, int h, const char *t, int action, int arg) {
    int sur = zone(x, y, l, h, action, arg);
    boite(x, y, l, h, 6, sur ? ORANGE : 0xcc5200, sur ? 0xe65f00 : 0xcc5200);
    au_milieu(grasse, &blanc, x, y + h / 2 + 5, l, t);
}

static void champ(int y, const char *t, const char *vide) {
    char s[120];
    boite(X0, y, L_PAGE, 36, 10, *t ? ORANGE : 0x33363c, 0x17191d);
    snprintf(s, sizeof s, "%.80s_", t);
    mot(police, *t ? &blanc : &gris, X0 + 14, y + 23, L_PAGE - 28, *t ? s : vide);
}

/* L'arrivee de la chose numero i : elle glisse et s'allume ; pose `force`, rend son decalage. */
static int arriver(int i, long t) {
    long u = arrivee ? t - arrivee - (long)(i < 12 ? i : 12) * PAS_MS : GLISSE_MS;
    if (u < 0) u = 0;
    force = u >= GLISSE_MS ? 256 : (int)(256 * u / GLISSE_MS);
    return (256 - force) * 18 / 256;
}

static void courbe(int y, const int *v, unsigned c) {
    boite(X0, y, L_PAGE, 92, 8, 0x26282d, 0x101114);
    int h = 78, l = L_PAGE - 14, avant_y = -1;
    for (int x = 0; x < l; x++) {
        long p = (long)x * (POINTS - 1) * 256 / (l - 1);
        int i = (int)(p >> 8), f = (int)(p & 255), a = v[i], b = v[i < POINTS - 1 ? i + 1 : i];
        int yy = y + 7 + h - 1 - (a * (256 - f) + b * f) / 256 * (h - 2) / 100;
        for (int j = yy; j < y + 7 + h; j++) melanger(toile.rvb + (j * L + X0 + 7 + x) * 3, (int)(c >> 16 & 255), (int)(c >> 8 & 255), (int)(c & 255), 38);
        int de = avant_y < 0 ? yy : avant_y < yy ? avant_y : yy, vers = avant_y > yy ? avant_y : yy;
        for (int j = de; j <= vers + 1; j++) melanger(toile.rvb + (j * L + X0 + 7 + x) * 3, (int)(c >> 16 & 255), (int)(c >> 8 & 255), (int)(c & 255), 255);
        avant_y = yy;
    }
}

static long reste(void) { long r = fin_minuterie ? (fin_minuterie - vie_heure() + 999) / 1000 : 0; return r > 0 ? r : 0; }

static void page_rangement(long t) {
    champ(Y_VUE, cherche, "Trouver dans mes affaires : tape un nom");
    for (int i = 0, x = X0; i < NB_TRIS; i++) {
        int l = largeur_texte(police, tris[i], (int)strlen(tris[i])) + 24, sur = zone(x, Y_VUE + 46, l, 26, A_TRI, i);
        boite(x, Y_VUE + 46, l, 26, 13, i == tri ? VERT : ORANGE, i == tri ? VERT : sur ? 0x3a1a05 : FOND);
        au_milieu(police, i == tri ? &noir : &blanc, x, Y_VUE + 64, l, tris[i]);
        x += l + 6;
    }
    haut_vue = Y_VUE + 82;
    coupe = 1;
    int l = (L_PAGE - 8) / 2;
    for (int i = 0; i < nb_choses; i++) {
        const struct chose *c = &choses[i];
        int x = X0 + i % 2 * (l + 8), y = haut_vue + i / 2 * 66 - defile;
        if (y + 60 < haut_vue || y > bas_vue) continue;
        int sur = zone(x, y, l, 58, A_CHOSE, i);
        y += arriver(i / 2, t);
        boite(x, y, l, 58, 9, sur ? 0xb84a00 : 0x26282d, sur ? 0x1f1a17 : 0x17191d);
        poser(c->icone, 30, x + 10, y + 14);
        if (y > haut_vue - 40 && y < bas_vue) { mot(grasse, &blanc, x + 48, y + 25, l - 56, c->nom); mot(mince, &pale, x + 48, y + 42, l - 56, c->sous); }
        force = 256;
    }
    if (!nb_choses) mot(police, &pale, X0, haut_vue + 24, L_PAGE, "Rien à ce nom.");
    y_fin = 82 + (nb_choses + 1) / 2 * 66;
}

static void page_systeme(void) {
    char s[80];
    snprintf(s, sizeof s, points > 1 ? "%d %%" : "…", cpu[POINTS - 1]);
    mot(grasse, &blanc, X0, Y_VUE + 16, 200, "Processeur");
    mot(grasse, &vert, X0 + L_PAGE - largeur_texte(grasse, s, (int)strlen(s)), Y_VUE + 16, 80, s);
    courbe(Y_VUE + 26, cpu, VERT);
    if (mem_total >= 1048576) snprintf(s, sizeof s, "%.1f Go sur %.1f Go", mem_prise / 1048576, mem_total / 1048576);
    else snprintf(s, sizeof s, "%.0f Mo sur %.0f Mo", mem_prise / 1024, mem_total / 1024);
    for (char *p = s; *p; p++) if (*p == '.') *p = ',';
    mot(grasse, &blanc, X0, Y_VUE + 150, 100, "Mémoire");
    mot(grasse, &orange, X0 + L_PAGE - largeur_texte(grasse, s, (int)strlen(s)), Y_VUE + 150, 240, s);
    courbe(Y_VUE + 160, mem, ORANGE);
    mot(mince, &gris, X0, Y_VUE + 272, L_PAGE, "La dernière minute, une mesure par seconde.");
    if (access(TACHES, R_OK) == 0) bouton_(X0, Y_VUE + 290, 200, 34, "Gestionnaire des tâches", A_TACHES, 0);
}

static void page_faire(long t) {
    champ(Y_VUE, saisie, "Ajouter une chose, puis Entrée");
    haut_vue = Y_VUE + 46;
    coupe = 1;
    for (int i = 0; i < nb_taches; i++) {
        int y = haut_vue + i * 40 - defile;
        if (y + 40 < haut_vue || y > bas_vue) continue;
        int sur = zone(X0, y, L_PAGE - 36, 34, A_COCHE, i), ote = zone(X0 + L_PAGE - 34, y, 34, 34, A_OTE, i);
        y += arriver(i, t);
        boite(X0, y, L_PAGE, 34, 8, sur || ote ? 0xb84a00 : 0x26282d, 0x17191d);
        boite(X0 + 11, y + 9, 16, 16, 4, taches[i].faite ? VERT : ORANGE, taches[i].faite ? VERT : 0x17191d);
        mot(police, taches[i].faite ? &gris : &blanc, X0 + 38, y + 22, L_PAGE - 80, taches[i].t);
        mot(grasse, ote ? &orange : &gris, X0 + L_PAGE - 22, y + 22, 20, "×");
        force = 256;
    }
    if (!nb_taches) mot(police, &pale, X0, haut_vue + 24, L_PAGE, "Rien à faire. Profites-en !");
    y_fin = 46 + nb_taches * 40;
}

/* Les notes, coupees en lignes ; on ecrit a la fin, et on voit la fin. */
static void page_notes(void) {
    int bas = bas_vue - 44, max = (bas - Y_VUE - 20) / 20, n = 0;
    static struct { int de, n; } lignes[1200];
    const char *p = notes;
    boite(X0, Y_VUE, L_PAGE, bas - Y_VUE, 9, ORANGE, 0x101114);
    while (n < 1200) {
        int k = 0, espace = 0;
        while (p[k] && p[k] != '\n') {
            int s = k + 1;
            while (((unsigned char)p[s] & 0xC0) == 0x80) s++;
            if (largeur_texte(police, p, s) > L_PAGE - 34 && k) break;
            if (p[k] == ' ') espace = s;
            k = s;
        }
        if (p[k] && p[k] != '\n' && espace) k = espace;
        lignes[n].de = (int)(p - notes);
        lignes[n++].n = k;
        p += k;
        if (*p == '\n') p++; else if (!*p) break;
        if (!*p && p[-1] != '\n') break;
    }
    for (int i = n > max ? n - max : 0, y = Y_VUE + 24; i < n; i++, y += 20) {
        char s[190];
        snprintf(s, sizeof s, "%.*s%s", lignes[i].n < 180 ? lignes[i].n : 180, notes + lignes[i].de, i == n - 1 ? "_" : "");
        mot(police, &blanc, X0 + 14, y, L_PAGE - 20, s);
    }
    mot(mince, &gris, X0, bas + 24, L_PAGE, notes_ratees ? "Le disque refuse : ces notes ne sont pas gardées." : notes_sales ? "J'écris sur le disque quand tu t'arrêtes…" : "C'est gardé dans /home/wine/Atelier/notes.txt.");
}

static const char touches_calcul[] = "789/456x123-0,=+";
static void page_calcul(void) {
    boite(X0, Y_VUE, L_PAGE, 56, 9, 0x33363c, 0x101114);
    const char *t = *compte ? compte : "0";
    int n = largeur_texte(titre, t, (int)strlen(t));
    mot(titre, &blanc, n < L_PAGE - 24 ? X0 + L_PAGE - 14 - n : X0 + 12, Y_VUE + 36, L_PAGE - 24, t);
    int l = (L_PAGE - 24) / 4;
    for (int i = 0; i < 16; i++) {
        char s[2] = { touches_calcul[i], 0 };
        int x = X0 + i % 4 * (l + 8), y = Y_VUE + 68 + i / 4 * 56, o = strchr("/x-+=", *s) != NULL, sur = zone(x, y, l, 48, A_TOUCHE, *s);
        boite(x, y, l, 48, 8, sur ? ORANGE : o ? 0xcc5200 : 0x33363c, sur ? 0xb84a00 : o ? 0xcc5200 : 0x1b1d21);
        au_milieu(grasse, &blanc, x, y + 29, l, s);
    }
    bouton_(X0, Y_VUE + 296, L_PAGE, 36, "Effacer", A_TOUCHE, 'C');
    mot(mince, &gris, X0, Y_VUE + 356, L_PAGE, "Le clavier marche aussi. Parenthèses permises.");
}

static void page_minuterie(void) {
    static const int m[] = { 1, 5, 10, 15, 30, 60 };
    char s[32];
    long r = reste();
    snprintf(s, sizeof s, "%02ld:%02ld", r / 60, r % 60);
    boite(X0, Y_VUE, L_PAGE, 90, 10, r ? VERT : 0x33363c, 0x101114);
    au_milieu(titre, r ? &vert : &blanc, X0, Y_VUE + 54, L_PAGE, s);
    int l = (L_PAGE - 16) / 3;
    for (int i = 0; i < 6 && !r; i++) { snprintf(s, sizeof s, "%d min", m[i]); bouton_(X0 + i % 3 * (l + 8), Y_VUE + 104 + i / 3 * 44, l, 36, s, A_MINUTES, m[i]); }
    if (r) bouton_(X0, Y_VUE + 104, L_PAGE, 36, "Arrêter", A_STOP, 0);
    mot(mince, &gris, X0, Y_VUE + (r ? 164 : 212), L_PAGE, "Tu peux fermer l'Atelier : elle continue, et te prévient.");
}

static void page_calendrier(void) {
    static const char *const noms[] = { "janvier", "février", "mars", "avril", "mai", "juin", "juillet", "août", "septembre", "octobre", "novembre", "décembre" };
    static const char *const j[] = { "D", "L", "M", "M", "J", "V", "S" };
    time_t t = time(NULL);
    struct tm h, p = { 0 };
    char s[64];
    localtime_r(&t, &h);
    int total = h.tm_year * 12 + h.tm_mon + mois, an = total / 12, m = total % 12, l = L_PAGE / 7;
    p.tm_year = an; p.tm_mon = m; p.tm_mday = 1; p.tm_hour = 12; p.tm_isdst = -1;
    mktime(&p);
    int a = an + 1900, nb = m == 1 ? 28 + ((a % 4 == 0 && a % 100) || a % 400 == 0) : 30 + ((m < 7 ? m + 1 : m) & 1);
    snprintf(s, sizeof s, "%s %d", noms[m], a);
    boite(X0, Y_VUE, L_PAGE, 330, 10, 0x26282d, 0x17191d);
    bouton_(X0 + 10, Y_VUE + 10, 34, 30, "‹", A_MOIS, -1);
    bouton_(X0 + L_PAGE - 44, Y_VUE + 10, 34, 30, "›", A_MOIS, 1);
    zone(X0 + 60, Y_VUE + 10, L_PAGE - 120, 30, A_AUJ, 0);
    au_milieu(grasse, &blanc, X0, Y_VUE + 30, L_PAGE, s);
    for (int i = 0; i < 7; i++) au_milieu(grasse, &orange, X0 + i * l, Y_VUE + 72, l, j[i]);
    for (int i = 1; i <= nb; i++) {
        int k = p.tm_wday + i - 1, x = X0 + k % 7 * l, y = Y_VUE + 86 + k / 7 * 38, auj = !mois && i == h.tm_mday;
        if (auj) boite(x + (l - 30) / 2, y, 30, 30, 15, VERT, VERT);
        snprintf(s, sizeof s, "%d", i);
        au_milieu(auj ? grasse : police, auj ? &noir : &blanc, x, y + 20, l, s);
    }
}

static void dessiner(void) {
    long t = vie_heure();
    XRectangle r = { L_RAIL, 0, L - L_RAIL, 0 };
    nb_zones = nb_mots = coupe = y_fin = 0;
    force = 256;
    haut_vue = 0;
    bas_vue = H;
    remplir(0, 0, L, H, FOND);
    remplir(0, 0, L_RAIL, H, 0x101114);
    remplir(L_RAIL, 0, 1, H, 0x26282d);
    for (int i = 0; i < NB_PAGES; i++) {
        int y = 10 + i * H_OUTIL, sur = zone(5, y, L_RAIL - 10, H_OUTIL - 4, A_PAGE, i);
        if (i == page || sur) boite(5, y, L_RAIL - 10, H_OUTIL - 4, 8, i == page ? 0x33363c : 0x1b1d21, i == page ? 0x24262b : 0x1b1d21);
        if (i == page) boite(5, y + 14, 4, H_OUTIL - 32, 2, VERT, VERT);
        poser(pages[i].icone, 26, (L_RAIL - 26) / 2, y + (sur ? 5 : 8));
        au_milieu(mince, &blanc, 5, y + 50, L_RAIL - 10, pages[i].nom);
    }
    mot(titre, &blanc, X0, 44, L_PAGE - 50, pages[page].titre);
    if (arrivee) mots[nb_mots - 1].lettres = (int)((t - arrivee) / LETTRE_MS);
    boite(L - 52, 20, 34, 32, 7, zone(L - 52, 20, 34, 32, A_FERMER, 0) ? ORANGE : 0x33363c, 0x17191d);
    au_milieu(grasse, &blanc, L - 52, 41, 34, "×");
    bas_vue = H - 14;
    switch (page) {
    case P_RANGEMENT:  page_rangement(t); break;
    case P_SYSTEME:    page_systeme(); break;
    case P_FAIRE:      page_faire(t); break;
    case P_NOTES:      page_notes(); break;
    case P_CALCUL:     page_calcul(); break;
    case P_MINUTERIE:  page_minuterie(); break;
    default:           page_calendrier(); break;
    }
    int max = y_fin - (bas_vue - Y_VUE);
    if (max > 0 && coupe) {
        int zh = bas_vue - haut_vue, b = zh * zh / (zh + max);
        boite(L - 11, haut_vue + (zh - b) * (defile < max ? defile : max) / max, 4, b, 2, 0x55585f, 0x55585f);
    }
    remplir(L - 1, 0, 1, H, ORANGE);
    if (arrivee && t - arrivee > 12 * PAS_MS + GLISSE_MS + 200) arrivee = 0;
    envoyer_toile(d, &toile, image, DefaultGC(d, ecran));
    for (int i = 0; i < nb_mots; i++) {
        struct mot *m = &mots[i];
        int lt = largeur_texte(m->f, m->t, (int)strlen(m->t)), x = m->milieu ? m->x + (m->l - (lt < m->l ? lt : m->l)) / 2 : m->x, n = 0, der = 0;
        r.y = (short)(m->coupe ? haut_vue : 0);
        r.height = (unsigned short)((m->coupe ? bas_vue : H) - r.y);
        r.x = 0;
        r.width = L - 1;
        XftDrawSetClipRectangles(dessin, 0, 0, &r, 1);
        for (int k = 0; m->t[n] && k < m->lettres; k++) { der = n++; while (((unsigned char)m->t[n] & 0xC0) == 0x80) n++; }
        if (!m->t[n]) { ecrire(m->f, m->c, x, m->y, m->l, m->t); continue; }
        if (!n) continue;                               /* lettre par lettre ; la derniere est verte */
        XftDrawStringUtf8(dessin, m->c, m->f, x, m->y, (const FcChar8 *)m->t, der);
        XftDrawStringUtf8(dessin, &vert, m->f, x + largeur_texte(m->f, m->t, der), m->y, (const FcChar8 *)m->t + der, n - der);
    }
    montrer();
}

/* Le bouton de la barre : l'icone, le nom, et la date, ou la minuterie. */
static void dessiner_bouton(int sur) {
    static const char *const j[] = { "dim.", "lun.", "mar.", "mer.", "jeu.", "ven.", "sam." };
    static const char *const m[] = { "janv.", "févr.", "mars", "avr.", "mai", "juin", "juill.", "août", "sept.", "oct.", "nov.", "déc." };
    static XftDraw *ou;
    static unsigned char points_[L_BOUTON * 30 * 3];
    struct toile t = { L_BOUTON, 30, points_ };
    char s[48];
    time_t maint = time(NULL);
    struct tm h;
    localtime_r(&maint, &h);
    if (!ou) ou = XftDrawCreate(d, bouton, DefaultVisual(d, ecran), DefaultColormap(d, ecran));
    for (int i = 0; i < L_BOUTON * 30; i++) { points_[i * 3] = 0x0c; points_[i * 3 + 1] = 0x0d; points_[i * 3 + 2] = 0x0f; }
    static struct icone ic;
    if (!ic.rvba) ic = lire_icone(ICONES "a-atelier.pam", 22);
    if (ic.rvba) poser_icone(&t, &ic, 6, sur ? 2 : 4, 0, 30, 255);
    envoyer_toile(d, &t, bouton, DefaultGC(d, ecran));
    if (reste()) snprintf(s, sizeof s, "%02ld:%02ld", reste() / 60, reste() % 60);
    else snprintf(s, sizeof s, "%s %d %s", j[h.tm_wday], h.tm_mday, m[h.tm_mon]);
    XftDrawStringUtf8(ou, ouvert ? &vert : &blanc, mince, 36, 13, (const FcChar8 *)"Atelier", 7);
    XftDrawStringUtf8(ou, reste() ? &vert : &pale, mince, 36, 26, (const FcChar8 *)s, (int)strlen(s));
}

/* ---- ouvrir, fermer, agir ---- */

static void aller(int p) {
    if (page == P_NOTES) ecrire_notes();
    page = p;
    defile = 0;
    survol = -1;
    cherche[0] = saisie[0] = 0;
    mois = 0;
    if (p == P_SYSTEME) { points = 0; memset(cpu, 0, sizeof cpu); memset(mem, 0, sizeof mem); mesurer(); }
    if (p == P_RANGEMENT) ranger();
    arrivee = vie_heure();
}

static void montrer_panneau(int oui) {
    int rendu;
    if (oui == ouvert) return;
    ouvert = oui;
    glisse = vie_heure();
    if (oui) {
        char c[300];
        XGetInputFocus(d, &avant, &rendu);
        snprintf(c, sizeof c, "%s/menu.conf", etc);
        lire_liste(c, &menu);
        lire_affaires();
        glisse_de = -L;
        XMoveWindow(d, fen, -L, 0);
        aller(page);
        XMapRaised(d, fen);
        XSync(d, False);
        XSetInputFocus(d, fen, RevertToPointerRoot, CurrentTime);
    } else {
        ecrire_notes();
        glisse_de = 0;
        if (avant != None && avant != PointerRoot && avant != fen) XSetInputFocus(d, avant, RevertToPointerRoot, CurrentTime);
    }
    dessiner_bouton(0);
}

/* Avance le glissement ; rend 1 tant qu'il bouge. */
static int glisser(void) {
    if (!glisse) return 0;
    long u = vie_heure() - glisse;
    int r = u >= GLISSE_MS ? 0 : (int)(256 - 256 * u / GLISSE_MS), reste_ = (int)((long)r * r / 256), vers = ouvert ? 0 : -L;
    XMoveWindow(d, fen, vers + (glisse_de - vers) * reste_ / 256, 0);
    if (r) return 1;
    glisse = 0;
    if (!ouvert) XUnmapWindow(d, fen);
    return 0;
}

static void ouvrir_chose(const struct chose *c) {
    char l[700];
    if (c->genre == O_PAGE) { aller(c->ou); return; }
    if (c->genre == O_IMAGE) lancer_programme("/usr/bin/lexos-image", c->quoi);
    else if (c->genre == O_TEXTE) lancer_avec(BLOCNOTES, c->quoi);
    else if (c->genre == O_EXE) lancer_avec(c->quoi, NULL);
    else { snprintf(l, sizeof l, "exec %s", c->quoi); lancer(l); }
    montrer_panneau(0);
}

static void touche_calcul(char c) {
    size_t n = strlen(compte);
    if (!strcmp(compte, "Erreur")) compte[n = 0] = 0;
    if (c == 'C') compte[0] = 0;
    else if (c == '=') {
        double v = compter(compte);
        if (!n) return;
        if (isnan(v)) snprintf(compte, sizeof compte, "Erreur");
        else snprintf(compte, sizeof compte, "%.10g", v);
        for (char *p = compte; *p; p++) if (*p == '.') *p = ',';
    } else if (n < 40) { compte[n] = c; compte[n + 1] = 0; }
}

static void agir(const struct zone *z) {
    int a = z->arg;
    switch (z->action) {
    case A_PAGE: aller(a); break;
    case A_FERMER: montrer_panneau(0); break;
    case A_TRI: tri = a; defile = 0; ranger(); arrivee = vie_heure(); break;
    case A_CHOSE: { struct chose c = choses[a]; ouvrir_chose(&c); break; }
    case A_COCHE: taches[a].faite = !taches[a].faite; ecrire_taches(); break;
    case A_OTE: memmove(&taches[a], &taches[a + 1], (size_t)(--nb_taches - a) * sizeof *taches); ecrire_taches(); break;
    case A_TOUCHE: touche_calcul((char)a); break;
    case A_MINUTES: fin_minuterie = vie_heure() + a * 60000L; dessiner_bouton(0); break;
    case A_STOP: fin_minuterie = 0; dessiner_bouton(0); break;
    case A_TACHES: lancer("exec " TACHES); montrer_panneau(0); break;
    case A_MOIS: if (mois + a > -1200 && mois + a < 1200) mois += a; break;
    case A_AUJ: mois = 0; break;
    default: break;
    }
}

static void taper(XKeyEvent *e) {
    char signe[8] = "";
    KeySym k = 0;
    int n = XLookupString(e, signe, sizeof signe, &k, NULL), commande = (e->state & (ControlMask | Mod1Mask | Mod4Mask)) != 0;
    unsigned char c = (unsigned char)signe[0];
    int entree = k == XK_Return || k == XK_KP_Enter, efface = k == XK_BackSpace;
    if (k == XK_Escape) {
        if (page == P_RANGEMENT && *cherche) { cherche[0] = 0; ranger(); } else montrer_panneau(0);
        return;
    }
    if (k == XK_Next || k == XK_Prior) { defile += k == XK_Next ? 300 : -300; return; }
    if (k == XK_Up || k == XK_Down) { aller((page + (k == XK_Down ? 1 : NB_PAGES - 1)) % NB_PAGES); return; }
    if (commande || (n != 1 && !efface)) return;
    if (page == P_RANGEMENT) {
        if (entree) { if (*cherche && nb_choses) { struct chose x = choses[0]; ouvrir_chose(&x); } return; }
        ecrire_signe(cherche, 50, c, k);
        defile = 0;
        ranger();
        arrivee = 0;
    } else if (page == P_FAIRE) {
        if (!entree) { ecrire_signe(saisie, 70, c, k); return; }
        const char *t = conf_nettoyer(saisie);
        if (*t && nb_taches < MAX_TACHES) { snprintf(taches[nb_taches].t, sizeof taches->t, "%s", t); taches[nb_taches++].faite = 0; ecrire_taches(); }
        saisie[0] = 0;
    } else if (page == P_NOTES) {
        size_t m = strlen(notes);
        if (entree) { if (m + 2 < sizeof notes) { notes[m] = '\n'; notes[m + 1] = 0; } }
        else ecrire_signe(notes, sizeof notes, c, k);
        notes_sales = 1;
    } else if (page == P_CALCUL) {
        if (entree) touche_calcul('=');
        else if (efface) { size_t m = strlen(compte); if (m) compte[m - 1] = 0; }
        else if (isdigit(c) || strchr("+-*/x().,=", c)) touche_calcul(c == '*' ? 'x' : c == '.' ? ',' : (char)c);
    }
}

static int zone_sous(int x, int y) {
    for (int i = nb_zones - 1; i >= 0; i--)
        if (x >= zones[i].x && x < zones[i].x + zones[i].l && y >= zones[i].y && y < zones[i].y + zones[i].h) return i;
    return -1;
}

static void suivre_cote(void) {
    int v = lire_nombre(d, racine, a_cote, XA_CARDINAL, COTE_LINUX) == COTE_WINE;
    if (v == montree) return;
    montree = v;
    if (v) { XMapRaised(d, bouton); return; }
    if (ouvert) montrer_panneau(0);
    glisse = 0;
    XUnmapWindow(d, fen);
    XUnmapWindow(d, bouton);
}

int main(void) {
    if (getenv("LEXOS_BUREAU")) dossier = getenv("LEXOS_BUREAU");
    if (getenv("LEXOS_ATELIER")) atelier = getenv("LEXOS_ATELIER");
    if (getenv("LEXOS_ETC")) etc = getenv("LEXOS_ETC");
    struct stat parent;                                 /* le dossier, au proprietaire de celui qui le contient */
    if (mkdir(atelier, 0755) == 0) {
        char c[400];
        snprintf(c, sizeof c, "%s/..", atelier);
        if (stat(c, &parent) == 0 && lchown(atelier, parent.st_uid, parent.st_gid) != 0) { }
    }
    d = XOpenDisplay(NULL);
    if (!d) { fprintf(stderr, "lexos-atelier : pas de serveur X (DISPLAY ?)\n"); return 1; }
    H = DisplayHeight(d, DefaultScreen(d)) - H_BARRE;
    XSetCloseDownMode(d, RetainPermanent);              /* seul au demarrage, sa fermeture remettrait le serveur a neuf : plus de fond d'ecran */
    XCloseDisplay(d);
    if (H < 400 || !preparer_dessin("lexos-atelier", L, H)) return 1;
    mince = XftFontOpenName(d, ecran, "DejaVu Sans:pixelsize=11");
    if (!mince) return 1;
    XftColorAllocName(d, DefaultVisual(d, ecran), DefaultColormap(d, ecran), "#39ff14", &vert);
    a_veille = XInternAtom(d, "_LEXOS_VEILLE_OUVERTE", False);
    a_cote = XInternAtom(d, "_NET_CURRENT_DESKTOP", False);
    a_menu_ouvert = XInternAtom(d, "_LEXOS_MENU_OUVERT", False);
    a_active = XInternAtom(d, "_NET_ACTIVE_WINDOW", False);
    XSetWindowAttributes sa = { 0 };
    sa.override_redirect = True;
    sa.background_pixel = couleur(d, "#0c0d0f");
    sa.event_mask = ExposureMask | KeyPressMask | ButtonPressMask | PointerMotionMask | LeaveWindowMask;
    fen = XCreateWindow(d, racine, -L, 0, L, (unsigned)H, 0, CopyFromParent, InputOutput, CopyFromParent, CWOverrideRedirect | CWBackPixel | CWEventMask, &sa);
    XStoreName(d, fen, "lexos-atelier");
    sa.event_mask = ExposureMask | ButtonPressMask | EnterWindowMask | LeaveWindowMask | VisibilityChangeMask;
    bouton = XCreateWindow(d, racine, 4, H + 6, L_BOUTON, 30, 0, CopyFromParent, InputOutput, CopyFromParent, CWOverrideRedirect | CWBackPixel | CWEventMask, &sa);
    XStoreName(d, bouton, "lexos-atelier-bouton");
    XSelectInput(d, racine, PropertyChangeMask);
    KeyCode t_a = XKeysymToKeycode(d, XK_a);
    static const unsigned verrous[] = { 0, LockMask, Mod2Mask, LockMask | Mod2Mask };
    for (int i = 0; i < 4 && t_a; i++) XGrabKey(d, t_a, ControlMask | Mod1Mask | verrous[i], racine, False, GrabModeAsync, GrabModeAsync);
    suivre_cote();
    long mesure = 0, frappe = 0;
    time_t jour = 0;
    int souris = 0;
    for (;;) {
        int refaire = 0;
        while (XPending(d)) {
            XEvent e;
            XNextEvent(d, &e);
            int panneau = ouvert && e.xany.window == fen;
            if (e.type == Expose && e.xexpose.window == bouton) dessiner_bouton(souris);
            else if (e.type == Expose) montrer();
            else if (e.type == MappingNotify) XRefreshKeyboardMapping(&e.xmapping);
            else if (e.type == VisibilityNotify) {
                if (montree && e.xvisibility.state != VisibilityUnobscured && !lire_nombre(d, racine, a_veille, XA_CARDINAL, 0)) XRaiseWindow(d, bouton);
            } else if (e.type == PropertyNotify) {
                Atom a = e.xproperty.atom;
                int veille = a == a_veille && lire_nombre(d, racine, a_veille, XA_CARDINAL, 0);
                if (a == a_cote) suivre_cote();
                else if (veille || (a == a_menu_ouvert && lire_nombre(d, racine, a_menu_ouvert, XA_CARDINAL, 0))) { if (ouvert) montrer_panneau(0); }
                else if (a == a_veille && montree) XRaiseWindow(d, bouton);
                else if (a == a_active && ouvert) XRaiseWindow(d, fen);         /* il reste a cote, devant */
            } else if ((e.type == EnterNotify || e.type == LeaveNotify) && e.xcrossing.window == bouton) dessiner_bouton(souris = e.type == EnterNotify);
            else if (e.type == ButtonPress && e.xbutton.window == bouton) { if (e.xbutton.button == Button1) montrer_panneau(!ouvert); refaire = ouvert; }
            else if (e.type == KeyPress && e.xkey.window == racine) { if (montree) montrer_panneau(!ouvert); refaire = ouvert; }
            else if (panneau && e.type == ButtonPress) {
                if (e.xbutton.button == Button4) defile -= 60;
                if (e.xbutton.button == Button5) defile += 60;
                if (e.xbutton.button == Button4 || e.xbutton.button == Button5) arrivee = 0;
                if (e.xbutton.button == Button1) {
                    int i = zone_sous(e.xbutton.x, e.xbutton.y);
                    XSetInputFocus(d, fen, RevertToPointerRoot, e.xbutton.time);
                    if (i >= 0) { struct zone z = zones[i]; agir(&z); }
                    if (ouvert) dessiner();             /* un deuxieme clic vise la nouvelle page */
                }
                refaire = 1;
            } else if (panneau && (e.type == MotionNotify || e.type == LeaveNotify)) {
                int s = e.type == MotionNotify ? zone_sous(e.xmotion.x, e.xmotion.y) : -1;
                if (s != survol) { survol = s; refaire = 1; }
            } else if (panneau && e.type == KeyPress) { taper(&e.xkey); frappe = vie_heure(); refaire = 1; }
        }
        long t = vie_heure();
        if (fin_minuterie && t >= fin_minuterie) {
            fin_minuterie = 0;
            lancer("exec lexos-message a-minuterie 'La minuterie est finie' 'Ton temps est écoulé.'");
            dessiner_bouton(souris);
            refaire = 1;
        }
        if (t - mesure >= 1000) {
            mesure = t;
            if (ouvert && page == P_SYSTEME) { mesurer(); refaire = 1; }
            if (fin_minuterie) { if (montree) dessiner_bouton(souris); if (page == P_MINUTERIE) refaire = 1; }
            if (time(NULL) / 60 != jour) { jour = time(NULL) / 60; if (montree) dessiner_bouton(souris); }
        }
        if (notes_sales && t - frappe >= 1200) { ecrire_notes(); frappe = t; refaire = 1; }
        int bouge = glisser();
        if (ouvert && (refaire || arrivee)) {
            int max = y_fin - (H - 14 - Y_VUE);
            if (defile > max) defile = max;
            if (defile < 0) defile = 0;
            dessiner();
        }
        XSync(d, False);
        if (XPending(d)) continue;
        int attendre = bouge ? 15 : ouvert && arrivee ? VIE_MS : fin_minuterie || notes_sales || (ouvert && page == P_SYSTEME) ? 1000 - (int)(t - mesure) : montree ? (int)(60 - time(NULL) % 60) * 1000 : -1;
        if (attendre == 0) attendre = 1;
        struct pollfd pf = { ConnectionNumber(d), POLLIN, 0 };
        if (poll(&pf, 1, attendre) > 0 && (pf.revents & (POLLERR | POLLHUP))) return 0;
    }
}
