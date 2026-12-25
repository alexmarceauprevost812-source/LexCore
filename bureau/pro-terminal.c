/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - le terminal du cote Linux (lexos-pro-terminal) : « LexOS Pro Terminal », celui de
 * lexOS-2.0 (le bureau d'Alex, licence MIT), redessine ici en C, sans page web.
 *   - en haut : LexOS Pro, les onglets, Parametres et + ; en bas : la barre d'etat ;
 *   - un onglet se divise en volets, a droite ou en bas ; on tire le trait qui les separe ;
 *   - Ctrl+B, puis une touche, comme dans l'original (Ctrl+B ? les montre) ;
 *   - Parametres : les couleurs de jour ou de nuit, et la taille du texte. C'est garde dans
 *     ~/.config/lexos/pro-terminal ;
 *   - un petit bateau avance dans l'en-tete d'un volet pendant qu'une commande travaille.
 * L'ecran d'un volet est un vrai xterm, range dans notre fenetre (xterm -into). Dedans,
 * « lexos-pro-terminal --volet » ecrit la banniere, lance le shell et surveille s'il travaille ;
 * il le dit par une propriete posee sur la fenetre du volet.
 * LEXOS_CALME=1 : rien ne clignote, le bateau reste a quai */
#define _GNU_SOURCE
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/cursorfont.h>
#include <X11/keysym.h>
#include <X11/Xft/Xft.h>
#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <time.h>
#include "commun.h"

#define NOM        "LexOS Pro Terminal"
#define H_ONGLETS  39       /* la barre du haut, son trait compris */
#define H_TETE     25       /* l'en-tete d'un volet, son trait compris */
#define H_ETAT     27
#define L_MARQUE   116
#define L_REGLAGES 118
#define L_PLUS     36
#define MAX_ONGLETS 9       /* Ctrl+B puis 1 a 9 */
#define MIN_L      260      /* plus petit que le double, un volet ne se divise plus */
#define MIN_H      150
#define PREFIXE_MS 3000
#define BATEAU_MS  110

struct volet {
    Window hote, term;              /* notre case, et le xterm qui est dedans */
    pid_t pid;
    int x, y, l, h, visible;
    int travaille;
    char tty[32], chemin[128];
};
enum { FEUILLE, COTE_A_COTE, EMPILES };
struct noeud { int genre, part; struct volet *v; struct noeud *a, *b, *parent; int x, y, l, h; };   /* part : celle de a, sur 1000 */
struct onglet { struct noeud *racine; struct volet *actif; int seul; };       /* seul : le volet actif prend toute la place */

static Display *d;
static int ecran, largeur = 860, hauteur = 560;
static Window racine, fen;
static Pixmap image;
static XftDraw *dessin;
static GC gc;
static XftFont *f_gras, *f_menu, *f_mono, *f_signe;
static XftColor blanc, clair, gris, orange, vert, encre;
static Atom a_volet, a_fermer, a_protocoles, a_utf8, a_nom_net;
static struct onglet onglets[MAX_ONGLETS];
static int nb_onglets, courant, calme, prefixe, menu_ouvert, pas_bateau;
static long prefixe_ms;
static struct noeud *tire;          /* le trait qu'on tire */
static int survol_x = -1, survol_y = -1;

/* ---------- les reglages ---------- */

enum { NUIT, JOUR, AUTO };
static const char *const noms_modes[] = { "nuit", "jour", "auto" };
static int mode = NUIT, taille = 3;
static const int tailles[] = { 8, 9, 11, 13, 15, 18, 22 };      /* en points d'ecran ; l'original : 12,5 */
#define NB_TAILLES ((int)(sizeof tailles / sizeof *tailles))
#define TAILLE_DEFAUT 3

/* fond, texte, curseur, le cadre de l'invite, puis les 16 couleurs (lexos-theme-gen, theme orange) */
static const char *const themes[2][20] = {
    { "#000000", "#e4e4e7", "#ff6a1a", "#ff6a1a",
      "#0b0b0c", "#e5484d", "#00d700", "#f0c463", "#3d8bfd", "#8b5cf6", "#2aa9a0", "#c8c8cc",
      "#6a6a70", "#ff6b6f", "#00ff5f", "#ffd98a", "#6ea8fe", "#a78bfa", "#4fd6cc", "#ffffff" },
    { "#f0eee6", "#1b1a17", "#a84007", "#b04c00",
      "#1b1a17", "#b3261e", "#0b6b3a", "#985600", "#1a5fb4", "#6234d1", "#0f6e68", "#57534a",
      "#6b675e", "#8a1512", "#084f2b", "#7a4300", "#123f7e", "#4a25a3", "#0a524d", "#2b2924" },
};

static int de_jour(void) {
    time_t t = time(NULL);
    struct tm *m = localtime(&t);
    return mode == JOUR || (mode == AUTO && m && m->tm_hour >= 7 && m->tm_hour < 19);
}

static const char *dossier_reglages(void) {
    static char s[256];
    const char *h = getenv("HOME");
    snprintf(s, sizeof s, "%s/.config/lexos", h && *h ? h : "/root");
    return s;
}

static void lire_reglages(void) {
    char nom[300], ligne[64], m[16];
    int t;
    snprintf(nom, sizeof nom, "%s/pro-terminal", dossier_reglages());
    FILE *f = fopen(nom, "r");
    if (!f) return;
    if (fgets(ligne, sizeof ligne, f) && sscanf(ligne, "%15s %d", m, &t) == 2) {
        for (int i = 0; i < 3; i++) if (!strcmp(m, noms_modes[i])) mode = i;
        for (int i = 0; i < NB_TAILLES; i++) if (tailles[i] == t) taille = i;
    }
    fclose(f);
}

static void ecrire_reglages(void) {
    char nom[300];
    snprintf(nom, sizeof nom, "%s", dossier_reglages());
    *strrchr(nom, '/') = 0;
    mkdir(nom, 0755);
    mkdir(dossier_reglages(), 0755);
    snprintf(nom, sizeof nom, "%s/pro-terminal", dossier_reglages());
    FILE *f = fopen(nom, "w");
    if (!f) { fprintf(stderr, "lexos-pro-terminal : %s ne s'ecrit pas\n", nom); return; }
    fprintf(f, "%s %d\n", noms_modes[mode], tailles[taille]);
    fclose(f);
}

/* Les couleurs du theme, comme des ordres pour xterm (OSC 4, 10, 11 et 12) */
static const char *ordre_couleurs(void) {
    static char s[640];
    const char *const *c = themes[de_jour()];
    int n = snprintf(s, sizeof s, "\033]11;%s\007\033]10;%s\007\033]12;%s\007\033]4;202;%s;208;%s\007", c[0], c[1], c[2], c[3], de_jour() ? "#c05a00" : "#ff8700");
    for (int i = 0; i < 16; i++) n += snprintf(s + n, sizeof s - (size_t)n, "\033]4;%d;%s\007", i, c[4 + i]);
    return s;
}

/* ---------- dans le volet : la banniere, le shell, et le veilleur ---------- */

#define O "\033[38;5;208m"
#define S "\033[90m"
#define J "\033[33m"
#define M "\033[35m"
#define G "\033[1m"
#define R "\033[0m"

static const char logo[] =
    O "  ██╗     ███████╗██╗  ██╗ ██████╗ ███████╗\n"
    "  ██║     ██╔════╝╚██╗██╔╝██╔═══██╗██╔════╝\n"
    "  ██║     █████╗   ╚███╔╝ ██║   ██║███████╗\n"
    "  ██║     ██╔══╝   ██╔██╗ ██║   ██║╚════██║\n"
    "  ███████╗███████╗██╔╝ ██╗╚██████╔╝███████║\n"
    "  ╚══════╝╚══════╝╚═╝  ╚═╝ ╚═════╝ ╚══════╝" R "\n\n";

static int montrer_banniere(void) {         /* dans un petit volet, elle rapetisse au lieu de se casser */
    struct winsize t = { 0 };
    int l = !ioctl(1, TIOCGWINSZ, &t) && t.ws_col ? t.ws_col : 80, h = t.ws_row ? t.ws_row : 24;
    if (l >= 45 && h >= 16) fputs(logo, stdout);
    printf("%s" NOM S "%s" R "%s\n", G, l >= 54 ? R "  ·  fr-CA  ·  " : l >= 44 ? "  ·  " : "", l >= 44 ? O "⚜ Produit du Québec" R : "");
    if (l >= 63) fputs(S "Ctrl+B puis D/B divise · T nouvel onglet · X ferme · ? l'aide." R "\n", stdout);
    else if (l >= 21) fputs(S "Ctrl+B puis ? l'aide." R "\n", stdout);
    return putchar('\n') == EOF;
}

static const char texte_aide[] =
    "\r\n" G NOM " — aide" R S "   (Ctrl+B puis ?)" R "\r\n\r\n"
    J G "Volets" R S "   Ctrl+B, puis la touche" R "\r\n"
    "  " M "D            " R "diviser à droite\r\n"
    "  " M "B            " R "diviser en bas\r\n"
    "  " M "X            " R "fermer ce volet\r\n"
    "  " M "Z            " R "plein écran / retour\r\n"
    "  " M "O            " R "volet suivant\r\n"
    "  " M "flèches      " R "aller au volet voisin\r\n"
    "  " M "T            " R "nouvel onglet\r\n"
    "  " M "N / P        " R "onglet suivant / précédent\r\n"
    "  " M "1..9         " R "aller à l'onglet n\r\n\r\n"
    J G "Sans préfixe" R "\r\n"
    "  " M "Ctrl+Maj+C, Ctrl+Maj+V  " R "copier, coller\r\n"
    "  " M "clic du milieu          " R "coller\r\n"
    "  " M "Ctrl+PgDn, Ctrl+PgUp    " R "changer d'onglet\r\n"
    "  " M "Ctrl+=  Ctrl+-  Ctrl+0  " R "la taille du texte\r\n\r\n"
    S "Le reste appartient au shell." R "\r\n"
    S "Entrée ramène l'invite." R "\r\n";

static int erreur(Display *dd, XErrorEvent *e) { (void)dd; (void)e; return 0; }

/* Le dossier ou part le shell : celui du volet qu'on a divise ; « ~ » est la maison. */
static void aller_au_dossier(const char *ou) {
    const char *maison = getenv("HOME");
    char s[256];
    if (!maison || !*maison) maison = "/root";
    if (ou && ou[0] == '~') { snprintf(s, sizeof s, "%s%s", maison, ou + 1); ou = s; }
    if ((!ou || chdir(ou)) && chdir(maison)) perror("lexos-pro-terminal : le dossier");
}

static int volet_main(const char *ou, const char *dossier) {
    const char *couleurs = getenv("LEXOS_COULEURS");
    char tty[24] = "?";
    struct stat st;
    if (!fstat(0, &st) && major(st.st_rdev) == 136) snprintf(tty, sizeof tty, "/dev/pts/%u", minor(st.st_rdev));   /* ttyname lit /proc/self/fd */
    Window w = (Window)strtoul(ou, NULL, 0);
    int etat = -1, code = 0, un_x = 0;
    aller_au_dossier(dossier);
    if (couleurs) fputs(couleurs, stdout);
    printf("\033[%d q", getenv("LEXOS_CALME") ? 6 : 5);          /* le curseur : une barre */
    fflush(stdout);
    signal(SIGTTOU, SIG_IGN);
    signal(SIGINT, SIG_IGN);
    signal(SIGQUIT, SIG_IGN);
    pid_t sh = fork();
    if (sh == 0) {
        setpgid(0, 0);
        tcsetpgrp(0, getpid());
        signal(SIGTTOU, SIG_DFL);
        signal(SIGINT, SIG_DFL);
        signal(SIGQUIT, SIG_DFL);
        setenv("ENV", "/etc/lexos/pro-shell", 1);       /* la banniere et l'invite */
        setenv("LEXOS_BANNIERE", "1", 1);
        unsetenv("LEXOS_COULEURS");
        execl("/bin/sh", "sh", "-i", (char *)NULL);
        _exit(127);
    }
    if (sh < 0) { perror("lexos-pro-terminal : fork"); return 1; }
    Display *x = XOpenDisplay(NULL);
    XSetErrorHandler(erreur);
    while (waitpid(sh, &code, WNOHANG) == 0) {
        int t = tcgetpgrp(0) != sh;
        if (x && (t != etat || !un_x)) {
            char s[64];
            snprintf(s, sizeof s, "%d %s", t, tty);
            XChangeProperty(x, w, XInternAtom(x, "_LEXOS_VOLET", False), XA_STRING, 8, PropModeReplace, (unsigned char *)s, (int)strlen(s));
            XFlush(x);
            etat = t;
            un_x = 1;
        }
        poll(NULL, 0, 400);
    }
    if (x) XCloseDisplay(x);
    return WIFEXITED(code) ? WEXITSTATUS(code) : 1;
}

/* ---------- les volets ---------- */

static long maintenant_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static struct onglet *ici(void) { return &onglets[courant]; }

static int lister(struct noeud *n, struct volet **liste, int nb) {        /* de gauche a droite, de haut en bas */
    if (n->genre == FEUILLE) { liste[nb] = n->v; return nb + 1; }
    return lister(n->b, liste, lister(n->a, liste, nb));
}
#define MAX_VOLETS 32
static int volets_de(int o, struct volet **liste) { return lister(onglets[o].racine, liste, 0); }

static struct noeud *noeud_de(struct noeud *n, struct volet *v) {
    if (n->genre == FEUILLE) return n->v == v ? n : NULL;
    struct noeud *t = noeud_de(n->a, v);
    return t ? t : noeud_de(n->b, v);
}

static struct volet *volet_de(Window w, int *o) {
    struct volet *l[MAX_VOLETS];
    for (int i = 0; i < nb_onglets; i++)
        for (int k = 0, n = volets_de(i, l); k < n; k++)
            if (l[k]->hote == w || l[k]->term == w) { if (o) *o = i; return l[k]; }
    return NULL;
}

/* La case d'une lettre de xterm, pour qu'il naisse a la bonne taille */
static void case_lettre(int *l, int *h) {
    XftFont *f = XftFontOpen(d, ecran, XFT_FAMILY, XftTypeString, "JetBrains Mono", XFT_PIXEL_SIZE, XftTypeDouble, (double)tailles[taille], NULL);
    *l = 8; *h = 17;
    if (!f) return;
    XGlyphInfo m;
    XftTextExtentsUtf8(d, f, (const FcChar8 *)"M", 1, &m);
    if (m.xOff > 0) *l = m.xOff;
    *h = f->ascent + f->descent;
    XftFontClose(d, f);
}

/* La police et sa taille, comme xterm les prend (-fa) et les change en marche (OSC 50) */
static const char *nom_police(void) {
    static char s[48];
    snprintf(s, sizeof s, "JetBrains Mono:pixelsize=%d", tailles[taille]);
    return s;
}

static void lancer_xterm(struct volet *v) {
    char hote[24], geo[24];
    int l, h, n = 0;
    char *a[96];
    const char *const *c = themes[de_jour()];
    case_lettre(&l, &h);
    snprintf(hote, sizeof hote, "%lu", v->hote);
    snprintf(geo, sizeof geo, "%dx%d", v->l > 16 + l ? (v->l - 16) / l : 1, v->h > 16 + h ? (v->h - 16) / h : 1);
#define MOT(x) a[n++] = (char *)(x)
#define REGLE(x) (MOT("-xrm"), MOT(x))
    MOT("xterm"); MOT("-into"); MOT(hote); MOT("-geometry"); MOT(geo); MOT("-b"); MOT("7");
    MOT("-bg"); MOT(c[0]); MOT("-fg"); MOT(c[1]); MOT("-cr"); MOT(c[2]); MOT("-bw"); MOT("0");
    MOT("+lc"); MOT("-u8"); MOT("-sl"); MOT("5000"); MOT("+sb");
    MOT("-fa"); MOT(nom_police());
    REGLE("*VT100.allowFontOps: true"); REGLE("*VT100.allowTitleOps: true"); REGLE("*VT100.directColor: true");
    REGLE("*VT100.translations: #override Ctrl Shift <Key>C: copy-selection(CLIPBOARD)\\n Ctrl Shift <Key>V: insert-selection(CLIPBOARD, PRIMARY)");
    MOT("-e"); MOT("/usr/bin/lexos-pro-terminal"); MOT("--volet"); MOT(hote); MOT(v->chemin);
    a[n] = NULL;
    v->pid = fork();
    if (v->pid) { if (v->pid < 0) perror("lexos-pro-terminal : fork"); return; }
    close(ConnectionNumber(d));
    setenv("COLORTERM", "truecolor", 1);
    setenv("LEXOS_COULEURS", ordre_couleurs(), 1);
    execv("/usr/bin/xterm", a);
    perror("lexos-pro-terminal : /usr/bin/xterm");
    _exit(127);
}

static struct volet *nouveau_volet(const char *chemin) {
    struct volet *v = calloc(1, sizeof *v);
    if (!v) { fprintf(stderr, "lexos-pro-terminal : plus de memoire\n"); exit(1); }
    XSetWindowAttributes sa = { 0 };
    sa.background_pixel = couleur(d, themes[de_jour()][0]);
    sa.event_mask = SubstructureNotifyMask | PropertyChangeMask;
    v->hote = XCreateWindow(d, fen, 0, 0, 10, 10, 0, CopyFromParent, InputOutput, CopyFromParent, CWBackPixel | CWEventMask, &sa);
    snprintf(v->chemin, sizeof v->chemin, "%s", chemin);
    return v;
}

static struct noeud *nouvelle_feuille(struct volet *v) {
    struct noeud *n = calloc(1, sizeof *n);
    if (!n) { fprintf(stderr, "lexos-pro-terminal : plus de memoire\n"); exit(1); }
    n->v = v;
    return n;
}

static Window fen_menu;             /* le menu Parametres : une fenetre a part, au-dessus des xterm */
static Pixmap image_menu;

/* La place de chaque volet ; ce qui a bouge est redit a X. */
static void placer_volet(struct volet *v, int x, int y, int l, int h) {
    if (l < 3) l = 3;
    if (h < H_TETE + 3) h = H_TETE + 3;
    v->visible = 1;
    if (v->x == x && v->y == y && v->l == l && v->h == h) return;
    v->x = x; v->y = y; v->l = l; v->h = h;
    XMoveResizeWindow(d, v->hote, x + 1, y + H_TETE, (unsigned)(l - 2), (unsigned)(h - H_TETE - 1));
    if (v->term) XMoveResizeWindow(d, v->term, 0, 0, (unsigned)(l - 2), (unsigned)(h - H_TETE - 1));
}

static void placer_noeud(struct noeud *n, int x, int y, int l, int h) {
    n->x = x; n->y = y; n->l = l; n->h = h;
    if (n->genre == FEUILLE) { placer_volet(n->v, x, y, l, h); return; }
    int a = ((n->genre == COTE_A_COTE ? l : h) - 1) * n->part / 1000;
    placer_noeud(n->a, x, y, n->genre == COTE_A_COTE ? a : l, n->genre == COTE_A_COTE ? h : a);
    if (n->genre == COTE_A_COTE) placer_noeud(n->b, x + a + 1, y, l - a - 1, h);
    else placer_noeud(n->b, x, y + a + 1, l, h - a - 1);
}

static void donner_clavier(void) {
    struct volet *v = nb_onglets ? ici()->actif : NULL;
    if (v && v->term) XSetInputFocus(d, v->term, RevertToParent, CurrentTime);
}

static void ranger(void) {
    struct volet *l[MAX_VOLETS];
    int h = hauteur - H_ONGLETS - H_ETAT;
    if (menu_ouvert) XRaiseWindow(d, fen_menu);
    for (int i = 0; i < nb_onglets; i++)
        for (int k = 0, n = volets_de(i, l); k < n; k++) l[k]->visible = 0;
    if (ici()->seul) placer_volet(ici()->actif, 0, H_ONGLETS, largeur, h);
    else placer_noeud(ici()->racine, 0, H_ONGLETS, largeur, h);
    for (int i = 0; i < nb_onglets; i++)
        for (int k = 0, n = volets_de(i, l); k < n; k++) {
            if (l[k]->visible) XMapWindow(d, l[k]->hote); else XUnmapWindow(d, l[k]->hote);
            /* un clic dans un volet eteint le rallume, puis va au programme */
            XUngrabButton(d, AnyButton, AnyModifier, l[k]->hote);
            if (l[k] != ici()->actif || menu_ouvert) XGrabButton(d, AnyButton, AnyModifier, l[k]->hote, False, ButtonPressMask, GrabModeSync, GrabModeAsync, None, None);
        }
    donner_clavier();
}

static void dire(struct volet *v, const char *texte) {         /* ecrit a l'ecran du volet, pas au shell */
    int f = v->tty[0] == '/' ? open(v->tty, O_WRONLY | O_NOCTTY | O_NONBLOCK) : -1;
    if (f < 0) return;
    for (size_t n = strlen(texte); n; ) {
        ssize_t k = write(f, texte, n);
        if (k <= 0) break;
        texte += k; n -= (size_t)k;
    }
    close(f);
}

static void dire_a_tous(const char *texte) {
    struct volet *l[MAX_VOLETS];
    for (int i = 0; i < nb_onglets; i++) for (int k = 0, n = volets_de(i, l); k < n; k++) dire(l[k], texte);
}

/* ---------- dessiner ---------- */

static int mesurer(XftFont *f, const char *t) {
    XGlyphInfo m;
    XftTextExtentsUtf8(d, f, (const FcChar8 *)t, (int)strlen(t), &m);
    return m.xOff;
}

static int ecrire(XftFont *f, XftColor *c, int x, int milieu, const char *t) {       /* rend ou finit le texte */
    XftDrawStringUtf8(dessin, c, f, x, milieu + (f->ascent - f->descent) / 2, (const FcChar8 *)t, (int)strlen(t));
    return x + mesurer(f, t);
}

static void remplir(const char *c, int x, int y, int l, int h) {
    XSetForeground(d, gc, couleur(d, c));
    if (l > 0 && h > 0) XFillRectangle(d, image, gc, x, y, (unsigned)l, (unsigned)h);
}

static void contour(const char *c, int x, int y, int l, int h) {
    XSetForeground(d, gc, couleur(d, c));
    XDrawRectangle(d, image, gc, x, y, (unsigned)(l - 1), (unsigned)(h - 1));
}

static int dessus(int x, int y, int l, int h) { return survol_x >= x && survol_x < x + l && survol_y >= y && survol_y < y + h; }

static int large_onglet(void) {
    int place = (largeur - L_MARQUE - L_REGLAGES - L_PLUS) / (nb_onglets ? nb_onglets : 1);
    return place > 150 ? 150 : place;
}

static void nom_onglet(int i, char *s, size_t place) {
    struct volet *l[MAX_VOLETS];
    int n = volets_de(i, l);
    if (n > 1) snprintf(s, place, "lexsh · %d vol.", n); else snprintf(s, place, "lexsh");
}

static void bouton_tete(int quoi, int x, int y) {        /* les quatre petits dessins : droite, bas, plein ecran, fermer */
    int l = dessus(x, y, 22, 18);
    if (l) remplir(quoi == 3 ? "#3a1414" : "#33261e", x, y, 22, 18);
    XSetForeground(d, gc, couleur(d, l ? (quoi == 3 ? "#ff6f6f" : "#ffffff") : "#7d726b"));
    int a = x + 6, b = y + 4;
    if (quoi < 2) XDrawRectangle(d, image, gc, a, b, 10, 9);
    if (quoi == 0) XDrawLine(d, image, gc, a + 5, b, a + 5, b + 9);
    if (quoi == 1) XDrawLine(d, image, gc, a, b + 5, a + 10, b + 5);
    if (quoi == 2) {
        XDrawLine(d, image, gc, a, b, a + 3, b); XDrawLine(d, image, gc, a, b, a, b + 3);
        XDrawLine(d, image, gc, a + 10, b + 9, a + 7, b + 9); XDrawLine(d, image, gc, a + 10, b + 9, a + 10, b + 6);
    }
    if (quoi == 3) { XDrawLine(d, image, gc, a + 1, b, a + 9, b + 8); XDrawLine(d, image, gc, a + 9, b, a + 1, b + 8); }
}

static void dessiner_volet(struct volet *v) {
    int actif = v == ici()->actif, m = v->y + H_TETE / 2, droite = v->x + v->l - 4 - 4 * 23;
    remplir("#0a0807", v->x, v->y, v->l, H_TETE);
    contour(actif ? "#5a351a" : "#1a1512", v->x, v->y, v->l, v->h);
    remplir(actif ? "#5a351a" : "#1a1512", v->x, v->y + H_TETE - 1, v->l, 1);
    XSetForeground(d, gc, couleur(d, actif ? "#ff6a1a" : "#33261e"));
    XFillArc(d, image, gc, v->x + 10, m - 3, 6, 6, 0, 360 * 64);
    if (v->travaille) {                 /* le petit bateau avance sur son trait */
        int x = droite - 92, l = 38, pos = calme ? 10 : pas_bateau * 6 % 60 - 22;
        XRectangle zone = { (short)x, (short)v->y, (unsigned short)l, H_TETE };
        remplir("#4a230c", x, m + 6, l, 1);
        XftDrawSetClipRectangles(dessin, 0, 0, &zone, 1);
        ecrire(f_signe, &orange, x + pos, m, "__➜");
        XftDrawSetClip(dessin, 0);
        ecrire(f_mono, &orange, x + l + 4, m, "roule");
        droite = x;
    }
    XRectangle zone = { (short)(v->x + 24), (short)v->y, (unsigned short)(droite - v->x - 30 > 0 ? droite - v->x - 30 : 0), H_TETE };
    XftDrawSetClipRectangles(dessin, 0, 0, &zone, 1);
    ecrire(f_mono, actif ? &clair : &gris, v->x + 24, m, v->chemin);
    XftDrawSetClip(dessin, 0);
    for (int i = 0; i < 4; i++) bouton_tete(i, v->x + v->l - 4 - (4 - i) * 23, v->y + 3);
}

static int touche_dessin(int x, int m, const char *touche, const char *suite) {
    int l = mesurer(f_mono, touche);
    contour("#33261e", x, m - 8, l + 10, 16);
    ecrire(f_mono, &clair, x + 5, m, touche);
    return ecrire(f_mono, &gris, x + l + 16, m, suite) + 14;
}

static void dessiner_etat(void) {
    struct volet *l[MAX_VOLETS];
    char s[200];
    int y = hauteur - H_ETAT, m = y + H_ETAT / 2 + 1, n = volets_de(courant, l), x = 12;
    time_t t = time(NULL);
    struct tm *h = localtime(&t);
    remplir("#0a0807", 0, y, largeur, H_ETAT);
    remplir("#1a1512", 0, y, largeur, 1);
    if (prefixe) {
        int p = mesurer(f_mono, "PRÉFIXE");
        remplir("#f0c463", x, m - 8, p + 12, 16);
        ecrire(f_mono, &encre, x + 6, m, "PRÉFIXE");
        x += p + 26;
    }
    snprintf(s, sizeof s, "%d page%s · %d volet%s", nb_onglets, nb_onglets > 1 ? "s" : "", n, n > 1 ? "s" : "");
    x = ecrire(f_mono, &clair, x, m, s) + 14;
    remplir("#33261e", x - 7, m - 6, 1, 12);
    int heure = largeur - 12 - mesurer(f_mono, "00:00");
    XRectangle zone = { (short)x, (short)y, (unsigned short)(heure - x > 20 ? heure - x - 20 : 0), H_ETAT };
    XftDrawSetClipRectangles(dessin, 0, 0, &zone, 1);
    x = ecrire(f_mono, &gris, x + 7, m, ici()->actif->chemin) + 14;
    x = ecrire(f_mono, &vert, x + 7, m, "vrai terminal") + 14;
    XftDrawSetClip(dessin, 0);
    if (h) { snprintf(s, sizeof s, "%02d:%02d", h->tm_hour % 24, h->tm_min % 60); ecrire(f_mono, &clair, heure, m, s); }
    static const char *const aides[] = { "D diviser à droite", "B diviser en bas", "? aide" };
    int place[3], debut = 3, total = 0;             /* de droite a gauche, tant qu'il y a de la place */
    for (int i = 2; i >= 0; i--) {
        place[i] = mesurer(f_mono, "Ctrl+B") + 16 + mesurer(f_mono, aides[i]) + 14;
        if (heure - 8 - total - place[i] < x + 6) break;
        total += place[i];
        debut = i;
    }
    for (int i = debut, a = heure - 8 - total; i < 3; i++) a = touche_dessin(a, m, "Ctrl+B", aides[i]);
}

static void dessiner_haut(void) {
    int m = (H_ONGLETS - 1) / 2, l = large_onglet(), x = L_MARQUE;
    char s[32];
    remplir("#0a0807", 0, 0, largeur, H_ONGLETS);
    remplir("#1a1512", 0, H_ONGLETS - 1, largeur, 1);
    ecrire(f_signe, &orange, 10, m, "⚜");
    ecrire(f_gras, &gris, ecrire(f_gras, &orange, 29, m, "LEXOS") + 7, m, "PRO");
    remplir("#1a1512", x - 1, 0, 1, H_ONGLETS);
    for (int i = 0; i < nb_onglets; i++, x += l) {
        int lui = i == courant, croix = nb_onglets > 1 ? 24 : 6;
        if (lui) remplir("#000000", x, 0, l, H_ONGLETS);
        else if (dessus(x, 0, l, H_ONGLETS)) remplir("#16110d", x, 0, l, H_ONGLETS - 1);
        if (lui) remplir("#ff6a1a", x, 0, l, 2);
        remplir("#1a1512", x + l - 1, 0, 1, H_ONGLETS);
        snprintf(s, sizeof s, "%d", i + 1);
        int t = ecrire(f_mono, &gris, x + 12, m, s) + 8;
        XRectangle zone = { (short)t, 0, (unsigned short)(x + l - croix - t > 0 ? x + l - croix - t : 0), H_ONGLETS };
        XftDrawSetClipRectangles(dessin, 0, 0, &zone, 1);
        nom_onglet(i, s, sizeof s);
        ecrire(f_menu, lui ? &blanc : &gris, t, m, s);
        XftDrawSetClip(dessin, 0);
        if (nb_onglets > 1) ecrire(f_menu, dessus(x + l - 24, 0, 24, H_ONGLETS) ? &blanc : &gris, x + l - 18, m, "×");
    }
    x = largeur - L_PLUS - L_REGLAGES;
    int sur = menu_ouvert || dessus(x, 0, L_REGLAGES, H_ONGLETS);
    if (sur) remplir("#16110d", x, 0, L_REGLAGES, H_ONGLETS - 1);
    remplir("#1a1512", x, 0, 1, H_ONGLETS);
    ecrire(f_menu, sur ? &orange : &clair, ecrire(f_signe, &orange, x + 12, m, "⚙") + 7, m, "Paramètres");
    x += L_REGLAGES;
    if (dessus(x, 0, L_PLUS, H_ONGLETS)) remplir("#16110d", x, 0, L_PLUS, H_ONGLETS - 1);
    remplir("#1a1512", x, 0, 1, H_ONGLETS);
    XSetForeground(d, gc, couleur(d, nb_onglets < MAX_ONGLETS ? "#c6bdb7" : "#33261e"));
    XDrawLine(d, image, gc, x + 13, m, x + 23, m);
    XDrawLine(d, image, gc, x + 18, m - 5, x + 18, m + 5);
}

static void montrer(int x, int y, int l, int h) { if (l > 0 && h > 0) XCopyArea(d, image, fen, gc, x, y, (unsigned)l, (unsigned)h, x, y); }

static void tout_dessiner(void) {
    struct volet *l[MAX_VOLETS];
    remplir("#1a1512", 0, H_ONGLETS, largeur, hauteur - H_ONGLETS - H_ETAT);
    for (int k = 0, n = volets_de(courant, l); k < n; k++) if (l[k]->visible) dessiner_volet(l[k]);
    dessiner_haut();
    dessiner_etat();
    montrer(0, 0, largeur, hauteur);
}

/* ---------- le menu Parametres ---------- */

#define L_MENU 262
#define H_MENU 186
static struct { int x, y, l; const char *nom; } choix[] = {
    { 14, 34, 62, "Jour" }, { 84, 34, 62, "Nuit" }, { 154, 34, 62, "Auto" },
    { 14, 104, 34, "−" }, { 122, 104, 34, "+" }, { 164, 104, 84, "Par défaut" },
};
#define NB_CHOIX ((int)(sizeof choix / sizeof *choix))
#define H_CHOIX 28

static void dessiner_menu(void) {
    Pixmap garde = image;
    int sx = survol_x, sy = survol_y;
    char s[32];
    image = image_menu;
    XftDrawChange(dessin, image);
    remplir("#0a0807", 0, 0, L_MENU, H_MENU);
    contour("#33261e", 0, 0, L_MENU, H_MENU);
    ecrire(f_gras, &clair, 14, 18, "COULEURS DU TERMINAL");
    ecrire(f_gras, &clair, 14, 88, "TAILLE DU TEXTE");
    remplir("#1a1512", 10, 72, L_MENU - 20, 1);
    for (int i = 0; i < NB_CHOIX; i++) {
        int lui = i < 3 && i == (mode == JOUR ? 0 : mode == NUIT ? 1 : 2);
        remplir(lui ? "#ff6a1a" : "#16110d", choix[i].x, choix[i].y, choix[i].l, H_CHOIX);
        contour(lui ? "#ff6a1a" : "#33261e", choix[i].x, choix[i].y, choix[i].l, H_CHOIX);
        ecrire(f_menu, lui ? &encre : &blanc, choix[i].x + (choix[i].l - mesurer(f_menu, choix[i].nom)) / 2, choix[i].y + H_CHOIX / 2, choix[i].nom);
    }
    snprintf(s, sizeof s, "%d points", tailles[taille]);
    ecrire(f_menu, &blanc, 85 - mesurer(f_menu, s) / 2, 104 + H_CHOIX / 2, s);
    ecrire(f_mono, &gris, 14, 150, "Ctrl+=  Ctrl+-  Ctrl+0");
    ecrire(f_mono, &gris, 14, 168, "ou Ctrl+roulette");
    image = garde;
    XftDrawChange(dessin, image);
    survol_x = sx; survol_y = sy;
    XCopyArea(d, image_menu, fen_menu, gc, 0, 0, L_MENU, H_MENU, 0, 0);
}

static void ouvrir_menu(int oui) {
    if (menu_ouvert == oui) return;
    menu_ouvert = oui;
    if (oui) {
        XMoveWindow(d, fen_menu, largeur > L_MENU + 8 ? largeur - L_MENU - 8 : 0, H_ONGLETS);
        XMapRaised(d, fen_menu);
        dessiner_menu();
    } else XUnmapWindow(d, fen_menu);
    ranger();                       /* menu ouvert, un clic n'importe ou le referme */
    tout_dessiner();
}

static void changer_couleurs(int m) {
    struct volet *l[MAX_VOLETS];
    mode = m;
    ecrire_reglages();
    dire_a_tous(ordre_couleurs());
    for (int i = 0; i < nb_onglets; i++)
        for (int k = 0, n = volets_de(i, l); k < n; k++) XSetWindowBackground(d, l[k]->hote, couleur(d, themes[de_jour()][0]));
    if (menu_ouvert) dessiner_menu();
}

static void changer_taille(int t) {
    char s[64];
    if (t < 0 || t >= NB_TAILLES) return;
    taille = t;
    ecrire_reglages();
    snprintf(s, sizeof s, "\033]50;%s\007", nom_police());
    dire_a_tous(s);
    if (menu_ouvert) dessiner_menu();
}

/* ---------- ce qu'on demande au terminal ---------- */

static void activer(struct volet *v) {
    ici()->actif = v;
    ranger();
    tout_dessiner();
}

static void nouvel_onglet(void) {
    if (nb_onglets >= MAX_ONGLETS) return;
    menu_ouvert = 0;
    XUnmapWindow(d, fen_menu);
    struct volet *v = nouveau_volet("~");
    onglets[nb_onglets] = (struct onglet){ nouvelle_feuille(v), v, 0 };
    courant = nb_onglets++;
    ranger();
    lancer_xterm(v);
    tout_dessiner();
}

static void aller(int i) {
    if (i < 0 || i >= nb_onglets || i == courant) return;
    menu_ouvert = 0;
    XUnmapWindow(d, fen_menu);
    courant = i;
    ranger();
    tout_dessiner();
}

static void diviser(int genre) {
    struct volet *v = ici()->actif, *l[MAX_VOLETS];
    ouvrir_menu(0);
    ici()->seul = 0;
    ranger();
    if ((genre == COTE_A_COTE ? v->l < MIN_L : v->h < MIN_H) || volets_de(courant, l) >= MAX_VOLETS) {
        dire(v, "\r\n" J "— pas assez de place pour diviser ce volet." R "\r\n");
        return;
    }
    struct noeud *n = noeud_de(ici()->racine, v), *a = nouvelle_feuille(v), *b = nouvelle_feuille(nouveau_volet(v->chemin));
    n->genre = genre; n->part = 500; n->v = NULL; n->a = a; n->b = b;
    a->parent = b->parent = n;
    ici()->actif = b->v;
    ranger();
    lancer_xterm(b->v);
    tout_dessiner();
}

static void liberer(struct volet *v) {      /* son xterm s'arrete avec sa fenetre */
    if (v->term) XKillClient(d, v->term);
    else if (v->pid > 0) kill(v->pid, SIGHUP);
    XDestroyWindow(d, v->hote);
    free(v);
}

static void liberer_noeud(struct noeud *n) {
    if (n->genre == FEUILLE) liberer(n->v); else { liberer_noeud(n->a); liberer_noeud(n->b); }
    free(n);
}

static void fermer_onglet(int i) {
    liberer_noeud(onglets[i].racine);
    memmove(&onglets[i], &onglets[i + 1], (size_t)(nb_onglets - i - 1) * sizeof *onglets);
    nb_onglets--;
    if (courant > i || courant >= nb_onglets) courant--;
    if (!nb_onglets) { XCloseDisplay(d); exit(0); }
    ranger();
    tout_dessiner();
}

static void fermer_volet(int o, struct volet *v) {
    struct noeud *n = noeud_de(onglets[o].racine, v), *p = n->parent;
    if (!p) { fermer_onglet(o); return; }
    struct noeud *frere = p->a == n ? p->b : p->a, *haut = p->parent;
    struct volet *l[MAX_VOLETS];
    *p = *frere;                        /* le voisin prend la place des deux */
    p->parent = haut;
    if (p->genre != FEUILLE) p->a->parent = p->b->parent = p;
    free(frere);
    free(n);
    if (tire) tire = NULL;
    lister(p, l, 0);
    if (onglets[o].actif == v) { onglets[o].actif = l[0]; onglets[o].seul = 0; }
    liberer(v);
    ranger();
    tout_dessiner();
}

static void demander_fermer(struct volet *v) {        /* la croix, ou Ctrl+B X : le dernier reste */
    if (nb_onglets == 1 && ici()->racine->genre == FEUILLE) dire(v, "\r\n" J "— dernier volet : on le garde ouvert." R "\r\n");
    else fermer_volet(courant, v);
}

static void voisin(KeySym k) {
    struct volet *l[MAX_VOLETS], *v = ici()->actif, *mieux = NULL;
    long proche = 0;
    for (int i = 0, n = volets_de(courant, l); i < n; i++) {
        long dx = l[i]->x + l[i]->l / 2 - v->x - v->l / 2, dy = l[i]->y + l[i]->h / 2 - v->y - v->h / 2, dist = dx * dx + dy * dy;
        if (l[i] == v || !(k == XK_Left ? dx < -1 : k == XK_Right ? dx > 1 : k == XK_Up ? dy < -1 : dy > 1)) continue;
        if (!mieux || dist < proche) { mieux = l[i]; proche = dist; }
    }
    if (mieux) activer(mieux);
}

static void fin_prefixe(void) {
    prefixe = 0;
    XUngrabKeyboard(d, CurrentTime);
    dessiner_etat();
    montrer(0, hauteur - H_ETAT, largeur, H_ETAT);
}

static void touche_prefixe(KeySym k, const char *t) {
    struct volet *l[MAX_VOLETS], *v = ici()->actif;
    int n = volets_de(courant, l);
    char c = *t >= 'A' && *t <= 'Z' ? (char)(*t + 32) : *t;
    if (IsModifierKey(k)) return;       /* Maj, pour faire le « ? » */
    fin_prefixe();
    if (k == XK_Left || k == XK_Right || k == XK_Up || k == XK_Down) voisin(k);
    else if (c == 't' || c == 'c') nouvel_onglet();
    else if (c == 'n') aller((courant + 1) % nb_onglets);
    else if (c == 'p') aller((courant + nb_onglets - 1) % nb_onglets);
    else if (c == 'd') diviser(COTE_A_COTE);
    else if (c == 'b' || c == 2) diviser(EMPILES);
    else if (c == 'x') demander_fermer(v);
    else if (c == 'z' && n > 1) { ici()->seul = !ici()->seul; ranger(); tout_dessiner(); }
    else if (c == '?' || c == '/') dire(v, texte_aide);
    else if (c == 'o') { for (int i = 0; i < n; i++) if (l[i] == v) { activer(l[(i + 1) % n]); break; } }
    else if (c >= '1' && c <= '9') aller(c - '1');
}

static void clavier(XKeyEvent *e) {
    char t[8] = "";
    KeySym k = NoSymbol;
    XLookupString(e, t, sizeof t - 1, &k, NULL);
    if (prefixe) { touche_prefixe(k, t); return; }
    if (menu_ouvert && k == XK_Escape) { ouvrir_menu(0); return; }
    if (!(e->state & ControlMask)) return;
    if (k == XK_b || k == XK_B) {
        /* prendre tout le clavier degele aussi celui que Ctrl+B a gele ; refuse, on le degele nous-memes */
        if (XGrabKeyboard(d, fen, False, GrabModeAsync, GrabModeAsync, e->time) != GrabSuccess) { XAllowEvents(d, AsyncKeyboard, e->time); return; }
        prefixe = 1;
        prefixe_ms = maintenant_ms() + PREFIXE_MS;
        dessiner_etat();
        montrer(0, hauteur - H_ETAT, largeur, H_ETAT);
    } else if (k == XK_Page_Down || k == XK_KP_Page_Down) aller((courant + 1) % nb_onglets);
    else if (k == XK_Page_Up || k == XK_KP_Page_Up) aller((courant + nb_onglets - 1) % nb_onglets);
    else if (k == XK_equal || k == XK_plus || k == XK_KP_Add) changer_taille(taille + 1);
    else if (k == XK_minus || k == XK_underscore || k == XK_KP_Subtract) changer_taille(taille - 1);
    else if (k == XK_0 || k == XK_KP_0) changer_taille(TAILLE_DEFAUT);
}

static struct noeud *trait_sous(struct noeud *n, int x, int y) {
    if (n->genre == FEUILLE) return NULL;
    int ou = n->genre == COTE_A_COTE ? n->b->x - 1 : n->b->y - 1;
    if (n->genre == COTE_A_COTE ? x >= ou - 3 && x <= ou + 3 && y >= n->y && y < n->y + n->h
                                : y >= ou - 3 && y <= ou + 3 && x >= n->x && x < n->x + n->l) return n;
    struct noeud *t = trait_sous(n->a, x, y);
    return t ? t : trait_sous(n->b, x, y);
}

static void clic(XButtonEvent *e) {
    if (e->window == fen_menu) {
        for (int i = 0; i < NB_CHOIX; i++) {
            if (e->x < choix[i].x || e->x >= choix[i].x + choix[i].l || e->y < choix[i].y || e->y >= choix[i].y + H_CHOIX) continue;
            if (i < 3) changer_couleurs(i == 0 ? JOUR : i == 1 ? NUIT : AUTO);
            else changer_taille(i == 3 ? taille - 1 : i == 4 ? taille + 1 : TAILLE_DEFAUT);
        }
        return;
    }
    if (e->button != Button1) return;
    if (e->y < H_ONGLETS) {
        int l = large_onglet(), i = (e->x - L_MARQUE) / l;
        if (e->x >= largeur - L_PLUS) { ouvrir_menu(0); nouvel_onglet(); }
        else if (e->x >= largeur - L_PLUS - L_REGLAGES) ouvrir_menu(!menu_ouvert);
        else if (e->x >= L_MARQUE && i < nb_onglets) {
            if (nb_onglets > 1 && e->x >= L_MARQUE + (i + 1) * l - 24) fermer_onglet(i);
            else aller(i);
        }
        return;
    }
    ouvrir_menu(0);
    if (!ici()->seul && (tire = trait_sous(ici()->racine, e->x, e->y))) return;
    struct volet *l[MAX_VOLETS];
    for (int k = 0, n = volets_de(courant, l); k < n; k++) {
        struct volet *v = l[k];
        if (!v->visible || e->x < v->x || e->x >= v->x + v->l || e->y < v->y || e->y >= v->y + H_TETE) continue;
        int b = (e->x - (v->x + v->l - 4 - 4 * 23)) / 23;
        if (v != ici()->actif) activer(v);
        if (e->x < v->x + v->l - 4 - 4 * 23 || b > 3) return;
        if (b == 0) diviser(COTE_A_COTE);
        if (b == 1) diviser(EMPILES);
        if (b == 2 && n > 1) { ici()->seul = !ici()->seul; ranger(); tout_dessiner(); }
        if (b == 3) demander_fermer(v);
        return;
    }
}

static void tirer(int x, int y) {
    int total = tire->genre == COTE_A_COTE ? tire->l : tire->h, ou = tire->genre == COTE_A_COTE ? x - tire->x : y - tire->y;
    int part = total > 0 ? ou * 1000 / total : 500;
    tire->part = part < 120 ? 120 : part > 880 ? 880 : part;
    ranger();
    tout_dessiner();
}

/* xterm vient de se ranger dans sa case : sa taille, et le clavier s'il est au volet actif */
static void adopter(struct volet *v, Window w) {
    XWindowAttributes a;
    if (v->term == w || !XGetWindowAttributes(d, v->hote, &a)) return;
    v->term = w;
    XSelectInput(d, w, PropertyChangeMask);
    XMoveResizeWindow(d, w, 0, 0, (unsigned)a.width, (unsigned)a.height);
    XMapWindow(d, w);
}

static void propriete(XPropertyEvent *e) {
    int o = 0;
    struct volet *v = volet_de(e->window, &o);
    if (!v) return;
    if (e->window == v->hote && e->atom == a_volet) {
        Atom type; int format; unsigned long n, reste; unsigned char *s = NULL;
        if (XGetWindowProperty(d, v->hote, a_volet, 0, 32, False, XA_STRING, &type, &format, &n, &reste, &s) == Success && s && n > 2) {
            v->travaille = s[0] == '1';
            snprintf(v->tty, sizeof v->tty, "%s", (char *)s + 2);
        }
        if (s) XFree(s);
    } else if (e->window == v->term && (e->atom == XA_WM_NAME || e->atom == a_nom_net))
        lire_titre(d, v->term, v->chemin, sizeof v->chemin);
    else return;
    if (o == courant) tout_dessiner();
}

static XftFont *police(const char *nom, int gras, double points) {
    XftFont *f = XftFontOpen(d, ecran, XFT_FAMILY, XftTypeString, nom, XFT_WEIGHT, XftTypeInteger, gras ? XFT_WEIGHT_BOLD : XFT_WEIGHT_MEDIUM,
                             XFT_PIXEL_SIZE, XftTypeDouble, points, NULL);
    if (!f) { fprintf(stderr, "lexos-pro-terminal : aucune police\n"); exit(1); }
    return f;
}

static XftColor teinte(const char *nom) {
    XftColor c;
    if (!XftColorAllocName(d, DefaultVisual(d, ecran), DefaultColormap(d, ecran), nom, &c)) { fprintf(stderr, "lexos-pro-terminal : couleur %s\n", nom); exit(1); }
    return c;
}

/* Ctrl+k, meme avec VerrNum ou VerrMaj. Ctrl+B gele le clavier (GrabModeSync) : la touche d'apres attend
 * dans le serveur que clavier() ait pris tout le clavier. Sans ca, sur une machine lente, elle part au volet. */
static void attraper(KeySym k) {
    static const unsigned plus[] = { 0, LockMask, Mod2Mask, LockMask | Mod2Mask, ShiftMask, ShiftMask | Mod2Mask };
    KeyCode c = XKeysymToKeycode(d, k);
    for (int i = 0; c && i < (k == XK_equal ? 6 : 4); i++) XGrabKey(d, c, ControlMask | plus[i], fen, False, GrabModeAsync, k == XK_b ? GrabModeSync : GrabModeAsync);
}

static void creer_fenetre(void) {
    XSetWindowAttributes sa = { 0 };
    XClassHint classe = { (char *)"lexos-pro-terminal", (char *)"LexosProTerminal" };
    XSizeHints t = { 0 };
    static const KeySym touches[] = { XK_b, XK_Page_Up, XK_Page_Down, XK_equal, XK_minus, XK_0, XK_KP_Add, XK_KP_Subtract };
    if (largeur > DisplayWidth(d, ecran) - 100) largeur = DisplayWidth(d, ecran) - 100;
    if (hauteur > DisplayHeight(d, ecran) - 100) hauteur = DisplayHeight(d, ecran) - 100;
    sa.background_pixel = couleur(d, "#000000");
    sa.event_mask = ExposureMask | StructureNotifyMask | KeyPressMask | ButtonPressMask | ButtonReleaseMask | PointerMotionMask |
                    LeaveWindowMask | FocusChangeMask;
    sa.cursor = XCreateFontCursor(d, XC_left_ptr);
    fen = XCreateWindow(d, racine, 0, 0, (unsigned)largeur, (unsigned)hauteur, 0, CopyFromParent, InputOutput, CopyFromParent,
                        CWBackPixel | CWEventMask | CWCursor, &sa);
    t.flags = PMinSize;
    t.min_width = 420; t.min_height = 240;
    XSetWMNormalHints(d, fen, &t);
    XSetClassHint(d, fen, &classe);
    XStoreName(d, fen, NOM);
    XChangeProperty(d, fen, a_nom_net, a_utf8, 8, PropModeReplace, (const unsigned char *)NOM, (int)strlen(NOM));
    XSetWMProtocols(d, fen, &a_fermer, 1);
    for (unsigned i = 0; i < sizeof touches / sizeof *touches; i++) attraper(touches[i]);
    for (unsigned b = 4; b <= 5; b++) {
        XGrabButton(d, b, ControlMask, fen, False, ButtonPressMask, GrabModeAsync, GrabModeAsync, None, None);
        XGrabButton(d, b, ControlMask | Mod2Mask, fen, False, ButtonPressMask, GrabModeAsync, GrabModeAsync, None, None);
    }
    sa.event_mask = ExposureMask | ButtonPressMask;
    fen_menu = XCreateWindow(d, fen, 0, 0, L_MENU, H_MENU, 0, CopyFromParent, InputOutput, CopyFromParent, CWBackPixel | CWEventMask | CWCursor, &sa);
}

static void nouvelle_image(void) {
    if (image) XFreePixmap(d, image);
    image = XCreatePixmap(d, fen, (unsigned)largeur, (unsigned)hauteur, (unsigned)DefaultDepth(d, ecran));
    if (dessin) XftDrawChange(dessin, image);
    else dessin = XftDrawCreate(d, image, DefaultVisual(d, ecran), DefaultColormap(d, ecran));
}

static void evenement(XEvent *e) {
    struct volet *v;
    int o = 0;
    switch (e->type) {
    case Expose:
        if (e->xexpose.window == fen_menu) dessiner_menu();
        else montrer(e->xexpose.x, e->xexpose.y, e->xexpose.width, e->xexpose.height);
        break;
    case ConfigureNotify:
        if (e->xconfigure.window != fen && (v = volet_de(e->xconfigure.window, NULL)) && e->xconfigure.window == v->term) {
            int l = v->l - 2, h = v->h - H_TETE - 1;        /* une autre police : xterm voudrait garder ses colonnes, on garde sa case */
            if (e->xconfigure.width != l || e->xconfigure.height != h) XMoveResizeWindow(d, v->term, 0, 0, (unsigned)l, (unsigned)h);
        }
        if (e->xconfigure.window != fen || (e->xconfigure.width == largeur && e->xconfigure.height == hauteur)) break;
        largeur = e->xconfigure.width;
        hauteur = e->xconfigure.height;
        nouvelle_image();
        ouvrir_menu(0);
        ranger();
        tout_dessiner();
        break;
    case ReparentNotify:
        if ((v = volet_de(e->xreparent.parent, NULL)) && e->xreparent.parent == v->hote) { adopter(v, e->xreparent.window); if (v == ici()->actif) donner_clavier(); }
        break;
    case MapNotify:         /* le clavier ne va qu'a une fenetre qu'on voit */
        if ((v = volet_de(e->xmap.window, NULL)) && v == ici()->actif) donner_clavier();
        break;
    case DestroyNotify:
        if ((v = volet_de(e->xdestroywindow.window, &o)) && e->xdestroywindow.window == v->term) { v->term = None; fermer_volet(o, v); }
        break;
    case PropertyNotify: propriete(&e->xproperty); break;
    case FocusIn:           /* lexos-fenetres nous donne le clavier : il va au volet actif. Apres Ctrl+Alt+L, il le
                             * donne pendant que la touche est encore tenue (NotifyWhileGrabbed), ou juste quand elle
                             * est lachee (NotifyUngrab) : ces deux-la comptent aussi, sinon le clavier reste a la porte. */
        if (e->xfocus.window == fen && e->xfocus.mode != NotifyGrab && (e->xfocus.detail == NotifyNonlinear || e->xfocus.detail == NotifyAncestor
            || e->xfocus.detail == NotifyInferior)) donner_clavier();
        break;
    case KeyPress: clavier(&e->xkey); break;
    case ButtonPress:
        if ((e->xbutton.button == Button4 || e->xbutton.button == Button5) && e->xbutton.window == fen) {
            if (e->xbutton.state & ControlMask) changer_taille(taille + (e->xbutton.button == Button4 ? 1 : -1));
            break;
        }
        if ((v = volet_de(e->xbutton.window, NULL))) {          /* un volet eteint */
            ouvrir_menu(0);
            XAllowEvents(d, ReplayPointer, e->xbutton.time);
            if (v != ici()->actif && e->xbutton.button <= Button3) activer(v);
            break;
        }
        clic(&e->xbutton);
        break;
    case ButtonRelease: tire = NULL; break;
    case LeaveNotify:
        if (e->xcrossing.window == fen && !tire) { survol_x = survol_y = -1; tout_dessiner(); }
        break;
    case MotionNotify:
        while (XCheckTypedWindowEvent(d, fen, MotionNotify, e)) { }
        survol_x = e->xmotion.x;
        survol_y = e->xmotion.y;
        if (tire) tirer(survol_x, survol_y); else tout_dessiner();
        break;
    case ClientMessage:
        if ((Atom)e->xclient.data.l[0] == a_fermer) {
            while (nb_onglets > 1) fermer_onglet(nb_onglets - 1);
            fermer_onglet(0);
        }
        break;
    }
}

int main(int argc, char **argv) {
    if (argc == 4 && !strcmp(argv[1], "--volet")) return volet_main(argv[2], argv[3]);
    if (argc == 2 && !strcmp(argv[1], "--banniere")) return montrer_banniere();
    if (argc == 2 && !strcmp(argv[1], "--aide")) return fputs(texte_aide, stdout) < 0;
    if (argc > 1) { fprintf(stderr, "Usage : lexos-pro-terminal\n"); return 2; }
    d = XOpenDisplay(NULL);
    if (!d) { fprintf(stderr, "lexos-pro-terminal : pas de serveur X (DISPLAY ?)\n"); return 1; }
    XSetErrorHandler(erreur);
    fcntl(ConnectionNumber(d), F_SETFD, FD_CLOEXEC);
    signal(SIGCHLD, SIG_IGN);
    ecran = DefaultScreen(d);
    racine = RootWindow(d, ecran);
    calme = getenv("LEXOS_CALME") != NULL;
    a_volet = XInternAtom(d, "_LEXOS_VOLET", False);
    a_fermer = XInternAtom(d, "WM_DELETE_WINDOW", False);
    a_protocoles = XInternAtom(d, "WM_PROTOCOLS", False);
    a_utf8 = XInternAtom(d, "UTF8_STRING", False);
    a_nom_net = XInternAtom(d, "_NET_WM_NAME", False);
    lire_reglages();
    f_gras = police("DejaVu Sans", 1, 11);
    f_menu = police("DejaVu Sans", 0, 12);
    f_mono = police("JetBrains Mono", 0, 11);
    f_signe = police("DejaVu Sans Mono", 1, 13);
    blanc = teinte("#ffffff"); clair = teinte("#c6bdb7"); gris = teinte("#8d827a"); orange = teinte("#ff6a1a"); vert = teinte("#6fd99a"); encre = teinte("#1a0d04");
    creer_fenetre();
    gc = XCreateGC(d, fen, 0, NULL);
    XSetGraphicsExposures(d, gc, False);
    nouvelle_image();
    image_menu = XCreatePixmap(d, fen, L_MENU, H_MENU, (unsigned)DefaultDepth(d, ecran));
    nouvel_onglet();
    tout_dessiner();
    XMapWindow(d, fen);

    int minute = -1, jour = de_jour();
    for (;;) {
        while (XPending(d)) {
            XEvent e;
            XNextEvent(d, &e);
            evenement(&e);
        }
        struct volet *l[MAX_VOLETS];
        int bouge = 0;
        time_t t = time(NULL);
        struct tm *m = localtime(&t);
        for (int k = 0, n = volets_de(courant, l); !calme && k < n; k++)
            if (l[k]->travaille && l[k]->visible) {
                bouge = 1;
                dessiner_volet(l[k]);
                montrer(l[k]->x, l[k]->y, l[k]->l, H_TETE);
            }
        if (bouge) pas_bateau++;
        if (prefixe && maintenant_ms() >= prefixe_ms) fin_prefixe();
        if (m && m->tm_min != minute) {
            minute = m->tm_min;
            dessiner_etat();
            montrer(0, hauteur - H_ETAT, largeur, H_ETAT);
            if (de_jour() != jour) { jour = de_jour(); if (mode == AUTO) changer_couleurs(AUTO); }
        }
        XFlush(d);
        struct pollfd p = { ConnectionNumber(d), POLLIN, 0 };
        poll(&p, 1, bouge ? BATEAU_MS : prefixe ? 100 : 1000);
    }
}
