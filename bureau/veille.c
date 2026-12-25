/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - l'ecran de veille du cote Wine (lexos-veille), avec l'animation du Portail d'Alex :
 * l'image LexOS Pro arrive enorme et sombre, recule en s'allumant, puis son neon respire et
 * clignote de temps en temps, l'heure dessous. Elle rejoue chaque minute. Un geste, et le
 * bureau revient.
 * Verrouille, il faut le code choisi dans les Parametres (verrou.h) : l'ordinateur reste allume,
 * les programmes continuent. Ctrl+Alt+V ou Windows+L verrouillent, des deux cotes. Ce qu'il
 * vaut : il arrete quelqu'un qui passe ; il n'arrete ni un redemarrage, ni un programme de root.
 * Pour rester legere sans carte 3D : pendant la respiration, X recopie des images deja pretes.
 * Le temps se regle dans /etc/lexos/parametres.conf : « veille = 5 » (en minutes ; 0 : jamais)
 * et « verrou = 1 » (la veille verrouille aussi).
 * Sans extension de X, il regarde la souris et les touches enfoncees une fois par seconde.
 * L'image : /usr/share/lexos/veille.png ; sans elle, le fond d'ecran.
 * Usage : lexos-veille [-maintenant | -verrouiller]     (le demande a celui qui tourne)
 * LEXOS_VEILLE=<ms> remplace le reglage (pour les essais). */
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/Xft/Xft.h>
#include <X11/keysym.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include "commun.h"
#include "dessin.h"
#include "vie.h"
#include "photo.h"
#include "verrou.h"

#define NIVEAUX  8                      /* les luminosites de la respiration */
#define ZOOM_MS  2600
#define REJOUER_MS 60000
#define FONDU    36                     /* le haut et le bas de l'image s'effacent dans le noir */
#define L_HEURE  520
#define H_HEURE  80
#define REGLAGES "/etc/lexos/parametres.conf"

static Display *d;
static int ecran, largeur, hauteur, allumee;
static Window racine, fen;
static Pixmap niveau[NIVEAUX], im_heure;
static XftDraw *dessin;
static XftFont *heure, *petite;
static XftColor blanc, pale, orange;
static int verrouillee, avec_verrou;    /* il faut le code ; la veille verrouille aussi */
static char code[CODE_MAX + 1];         /* ce qu'on tape */
static const char *dit;                 /* la petite ligne sous l'heure */
static struct photo photo;              /* l'image, tant que la veille est ouverte */
static struct toile vue, passe;         /* a la taille de l'ecran : finie ; celle qu'on envoie */
static int y_vue;

static int erreur(Display *dd, XErrorEvent *e) { (void)dd; (void)e; return 0; }

/* Le temps d'attente, en ms ; 0 : jamais. Relu quand le fichier change. */
static long attente(void) {
    static struct stat vu;
    static long ms = 5 * 60000L;
    struct stat s;
    char ligne[128];
    int m;
    if (getenv("LEXOS_VEILLE")) return atol(getenv("LEXOS_VEILLE"));
    if (stat(REGLAGES, &s) != 0) return 5 * 60000L;
    if (s.st_mtim.tv_sec == vu.st_mtim.tv_sec && s.st_mtim.tv_nsec == vu.st_mtim.tv_nsec && s.st_ino == vu.st_ino) return ms;
    vu = s;
    ms = 5 * 60000L;
    avec_verrou = 0;
    FILE *f = fopen(REGLAGES, "r");
    while (f && fgets(ligne, sizeof ligne, f)) {
        if (sscanf(ligne, " veille = %d", &m) == 1 && m >= 0 && m <= 1440) ms = m * 60000L;
        if (sscanf(ligne, " verrou = %d", &m) == 1) avec_verrou = m == 1;
    }
    if (f) fclose(f);
    return ms;
}

/* La souris ou une touche a-t-elle bouge depuis la derniere fois ? */
static int activite(void) {
    static int ax = -1, ay;
    static unsigned am;
    static char at[32];
    Window r, w; int x = 0, y = 0, a, b; unsigned m = 0; char t[32];
    XQueryPointer(d, racine, &r, &w, &x, &y, &a, &b, &m);
    XQueryKeymap(d, t);
    int bouge = x != ax || y != ay || m != am || memcmp(t, at, 32);
    ax = x; ay = y; am = m;
    memcpy(at, t, 32);
    return bouge;
}

/* Combien il reste de lumiere a la ligne y : 0 a 256. */
static int fondu(int y) {
    int bord = y < vue.h - 1 - y ? y : vue.h - 1 - y;
    return bord >= FONDU ? 256 : 256 * bord / FONDU;
}

static void fermer_images(void) {
    for (int k = 0; k < NIVEAUX; k++) if (niveau[k] != None) { XFreePixmap(d, niveau[k]); niveau[k] = None; }
    free(photo.rvb); free(vue.rvb); free(passe.rvb);
    photo.rvb = vue.rvb = passe.rvb = NULL;
}

static int ouvrir_images(void) {
    static const char *const ou[] = { "/usr/share/lexos/veille.png", "/usr/share/lexos/fonds/lexos-pro.ppm", "/usr/share/lexos/fonds/wine.ppm" };
    for (int i = 0; i < 3 && !photo.rvb; i++) photo = lire_photo(ou[i]);
    if (!photo.rvb) return 0;
    int h = photo.h * largeur / photo.l;                /* toute la largeur ; l'heure dessous */
    if (h > hauteur - H_HEURE) h = hauteur - H_HEURE;
    if (h < 1) h = 1;
    y_vue = (hauteur - H_HEURE - h) / 2;
    vue = (struct toile){ largeur, h, malloc((size_t)largeur * (size_t)h * 3) };
    passe = (struct toile){ largeur, h, malloc((size_t)largeur * (size_t)h * 3) };
    if (!vue.rvb || !passe.rvb) { fermer_images(); return 0; }
    poser_photo(&vue, &photo, 0, 0, largeur, h, 1);
    return 1;
}

/* L'arrivee : t va de 0 (enorme et sombre) a 1000 (a sa taille, allumee). */
static void peindre_zoom(int t) {
    int reste = 1000 - t, lent = (int)((long long)reste * reste * reste / 1000000);         /* elle ralentit en arrivant */
    int zoom = 256 + 410 * lent / 1000, clair = 256 - 230 * reste / 1000;
    double e = (double)vue.l / photo.l, eh = (double)vue.h / photo.h;                       /* le meme cadrage que vue */
    if (eh > e) e = eh;
    int pas = (int)(65536 / e * 256 / zoom);
    for (int y = 0; y < passe.h; y++) {
        long long sy = ((long long)photo.h << 15) + (long long)(y - passe.h / 2) * pas;
        long long sx = ((long long)photo.l << 15) - (long long)(passe.l / 2) * pas;
        int j = (int)(sy >> 16), c = clair * fondu(y) / 256;
        unsigned char *p = passe.rvb + (size_t)(y * passe.l) * 3;
        if (j < 0) j = 0;
        if (j >= photo.h) j = photo.h - 1;
        const unsigned char *ligne = photo.rvb + (size_t)j * (size_t)photo.l * 3;
        for (int x = 0; x < passe.l; x++, p += 3, sx += pas) {
            int i = (int)(sx >> 16);
            if (i < 0) i = 0;
            if (i >= photo.l) i = photo.l - 1;
            for (int k = 0; k < 3; k++) p[k] = (unsigned char)(ligne[i * 3 + k] * c >> 8);
        }
    }
    envoyer_toile_a(d, &passe, fen, DefaultGC(d, ecran), 0, y_vue);
}

/* La respiration : le neon (ce qui est orange) baisse beaucoup, le reste a peine. */
static void montrer_niveau(int k) {
    if (niveau[k] == None) {
        int f = 256 * k / (NIVEAUX - 1), neon = 110 + 146 * f / 256, reste = 225 + 31 * f / 256;
        for (int y = 0; y < vue.h; y++) {
            const unsigned char *q = vue.rvb + (size_t)(y * vue.l) * 3;
            unsigned char *p = passe.rvb + (size_t)(y * vue.l) * 3;
            int c = fondu(y);
            for (int x = 0; x < vue.l; x++, p += 3, q += 3) {
                int o = q[0] > q[2] ? (q[0] - q[2]) * 2 : 0;
                if (o > 255) o = 255;
                int g = (reste + (neon - reste) * o / 255) * c >> 8;
                for (int i = 0; i < 3; i++) p[i] = (unsigned char)(q[i] * g >> 8);
            }
        }
        niveau[k] = XCreatePixmap(d, racine, (unsigned)vue.l, (unsigned)vue.h, (unsigned)DefaultDepth(d, ecran));
        envoyer_toile(d, &passe, niveau[k], DefaultGC(d, ecran));
    }
    XCopyArea(d, niveau[k], fen, DefaultGC(d, ecran), 0, 0, (unsigned)vue.l, (unsigned)vue.h, 0, y_vue);
}

static void centrer(XftFont *f, const XftColor *c, int y, const char *t) {
    XGlyphInfo g;
    if (!f) return;
    XftTextExtentsUtf8(d, f, (const FcChar8 *)t, (int)strlen(t), &g);
    XftDrawStringUtf8(dessin, c, f, (L_HEURE - g.xOff) / 2, y, (const FcChar8 *)t, (int)strlen(t));
}

/* L'heure, ou un point par signe du code ; dessous, une petite ligne quand c'est verrouille. */
static void peindre_heure(void) {
    char texte[CODE_MAX * 4 + 1] = "";
    time_t s = time(NULL);
    struct tm h;
    localtime_r(&s, &h);
    if (*code) for (int i = 0; code[i] && i < 24; i++) strcat(texte, "● ");
    else snprintf(texte, sizeof texte, "%02d:%02d", h.tm_hour, h.tm_min);
    XSetForeground(d, DefaultGC(d, ecran), BlackPixel(d, ecran));
    XFillRectangle(d, im_heure, DefaultGC(d, ecran), 0, 0, L_HEURE, H_HEURE);
    centrer(*code ? petite : heure, *code ? &orange : &blanc, verrouillee ? 40 : 52, texte);
    if (verrouillee) centrer(petite, &pale, 68, dit ? dit : *code ? "Entrée pour ouvrir" : "Verrouillé : tape ton code");
    XCopyArea(d, im_heure, fen, DefaultGC(d, ecran), 0, 0, L_HEURE, H_HEURE, (largeur - L_HEURE) / 2, hauteur - H_HEURE);
}

/* Une image de l'animation, t ms apres son debut ; rend dans combien de temps revenir. */
static int animer(long t, int *montre, long *clache) {
    if (t < ZOOM_MS) { peindre_zoom((int)(t * 1000 / ZOOM_MS)); *montre = -1; *clache = ZOOM_MS + 1500; return 33; }
    int c = (int)((t - ZOOM_MS) % 4000), k = (c < 2000 ? 2000 - c : c - 2000) * (NIVEAUX - 1) / 2000;       /* 4 secondes */
    if (t >= *clache) {                 /* le neon clache : deux trous de 70 ms, puis la paix quelques secondes */
        long u = t - *clache;
        if (u < 70 || (u >= 140 && u < 210)) k = 0;
        else if (u < 140) k = NIVEAUX - 1;
        else *clache = t + 3000 + (unsigned)(t * 7919) % 5000;
    }
    if (k != *montre) { montrer_niveau(k); *montre = k; }
    return 70;
}

static void allumer(int oui) {
    if (oui == allumee) return;
    allumee = oui;
    unsigned long ouverte = (unsigned long)oui;         /* l'horloge ne remonte pas par-dessus */
    XChangeProperty(d, racine, XInternAtom(d, "_LEXOS_VEILLE_OUVERTE", False), XA_CARDINAL, 32, PropModeReplace, (unsigned char *)&ouverte, 1);
    XSync(d, False);
    if (!oui) {
        XUngrabKeyboard(d, CurrentTime);
        XUngrabPointer(d, CurrentTime);
        XUnmapWindow(d, fen);
        fermer_images();
        return;
    }
    ouvrir_images();                    /* sans image : l'heure toute seule */
    XMapRaised(d, fen);
    XSync(d, False);
    /* le geste qui reveille est a nous : il ne clique et n'ecrit nulle part. Quelqu'un tient deja
     * la souris ou le clavier (un menu ouvert) : ce n'est pas le moment */
    for (int essai = 0; essai < (verrouillee ? 20 : 1); essai++) {      /* verrouiller : on insiste deux secondes */
        if (essai) usleep(100000);
        if (XGrabPointer(d, fen, False, ButtonPressMask | PointerMotionMask, GrabModeAsync, GrabModeAsync, None, None, CurrentTime) == GrabSuccess &&
            XGrabKeyboard(d, fen, False, GrabModeAsync, GrabModeAsync, CurrentTime) == GrabSuccess) return;
    }
    allumer(0);
    if (verrouillee) lancer("exec lexos-message cadenas \"L'écran n'est pas verrouillé\" \"Ferme le menu ouvert, puis réessaie.\"");
    verrouillee = 0;
}

/* Une touche, quand c'est verrouille. Rend 1 si le code est bon. */
static int taper(XKeyEvent *e, long t) {
    static int rates;
    static long attendre, derniere;
    char signe[8];
    KeySym k = 0;
    if (e->send_event) return 0;                        /* un programme ne tape pas a notre place */
    int n = XLookupString(e, signe, sizeof signe, &k, NULL), deja = (int)strlen(code);
    if (t < attendre) return 0;
    if (t - derniere > 20000) { memset(code, 0, sizeof code); deja = 0; }                  /* un vieux bout de code s'oublie */
    derniere = t;
    dit = NULL;
    if (k == XK_Escape) memset(code, 0, sizeof code);
    else if (k == XK_BackSpace) { if (deja) code[deja - 1] = 0; }
    else if (k == XK_Return || k == XK_KP_Enter) {
        if (!deja) return 0;
        int bon = bon_code(code);
        memset(code, 0, sizeof code);
        if (bon) { rates = 0; return 1; }
        dit = "Ce n'est pas le bon code";
        if (++rates >= 3) { attendre = t + (rates > 8 ? 30000 : (rates - 2) * 5000); dit = "Pas le bon code : attends un peu, puis réessaie"; }
    } else if (n == 1 && (unsigned char)signe[0] >= ' ' && signe[0] != 127 && deja < CODE_MAX && !(e->state & (ControlMask | Mod1Mask | Mod4Mask))) code[deja] = signe[0];
    peindre_heure();
    return 0;
}

int main(int nb, char **mots) {
    d = XOpenDisplay(NULL);
    if (!d) { fprintf(stderr, "lexos-veille : pas de serveur X (DISPLAY ?)\n"); return 1; }
    XSetErrorHandler(erreur);
    ecran = DefaultScreen(d);
    racine = RootWindow(d, ecran);
    largeur = DisplayWidth(d, ecran);
    hauteur = DisplayHeight(d, ecran);
    Atom a_cote = XInternAtom(d, "_NET_CURRENT_DESKTOP", False), a_veille = XInternAtom(d, "_LEXOS_VEILLE", False);
    if (nb > 1) {
        unsigned long un = !strcmp(mots[1], "-verrouiller") ? 2 : 1;
        XChangeProperty(d, racine, a_veille, XA_CARDINAL, 32, PropModeReplace, (unsigned char *)&un, 1);
        XCloseDisplay(d);
        return 0;
    }
    heure = XftFontOpenName(d, ecran, "DejaVu Sans:pixelsize=40");
    petite = XftFontOpenName(d, ecran, "DejaVu Sans:pixelsize=16");
    XftColorAllocName(d, DefaultVisual(d, ecran), DefaultColormap(d, ecran), "#ffffff", &blanc);
    XftColorAllocName(d, DefaultVisual(d, ecran), DefaultColormap(d, ecran), "#b4b8c0", &pale);
    XftColorAllocName(d, DefaultVisual(d, ecran), DefaultColormap(d, ecran), "#ff6a00", &orange);
    im_heure = XCreatePixmap(d, racine, L_HEURE, H_HEURE, (unsigned)DefaultDepth(d, ecran));
    dessin = XftDrawCreate(d, im_heure, DefaultVisual(d, ecran), DefaultColormap(d, ecran));
    char vide[8] = { 0 };
    Pixmap rien = XCreateBitmapFromData(d, racine, vide, 8, 8);
    XColor c = { 0 };
    XSetWindowAttributes sa = { 0 };
    sa.override_redirect = True;
    sa.background_pixel = BlackPixel(d, ecran);
    sa.cursor = XCreatePixmapCursor(d, rien, rien, &c, &c, 0, 0);
    sa.event_mask = ButtonPressMask | PointerMotionMask | KeyPressMask | VisibilityChangeMask | ExposureMask;
    fen = XCreateWindow(d, racine, 0, 0, (unsigned)largeur, (unsigned)hauteur, 0, CopyFromParent, InputOutput, CopyFromParent,
                        CWOverrideRedirect | CWBackPixel | CWCursor | CWEventMask, &sa);
    XStoreName(d, fen, "lexos-veille");
    XSelectInput(d, racine, PropertyChangeMask);
    KeyCode t_v = XKeysymToKeycode(d, XK_v), t_l = XKeysymToKeycode(d, XK_l);
    static const unsigned verrous[] = { 0, LockMask, Mod2Mask, LockMask | Mod2Mask };
    for (int i = 0; i < 4; i++) {
        if (t_v) XGrabKey(d, t_v, ControlMask | Mod1Mask | verrous[i], racine, False, GrabModeAsync, GrabModeAsync);
        if (t_l) XGrabKey(d, t_l, Mod4Mask | verrous[i], racine, False, GrabModeAsync, GrabModeAsync);
    }

    int montree = lire_nombre(d, racine, a_cote, XA_CARDINAL, COTE_LINUX) == COTE_WINE;
    long calme = vie_heure(), debut = 0, scene = 0, clache = 0;     /* depuis quand rien ne bouge ; quand elle s'est allumee */
    int montre = -1, minute = -1;
    for (;;) {
        int reveil = 0, demande = 0;             /* demande : 1, la veille ; 2, le verrou */
        while (XPending(d)) {
            XEvent e;
            XNextEvent(d, &e);
            if (e.type == PropertyNotify && e.xproperty.atom == a_cote) {
                montree = lire_nombre(d, racine, a_cote, XA_CARDINAL, COTE_LINUX) == COTE_WINE;
                calme = vie_heure();
                if (!montree) reveil = 1;
            } else if (e.type == PropertyNotify && e.xproperty.atom == a_veille && e.xproperty.state == PropertyNewValue) {
                demande = lire_nombre(d, racine, a_veille, XA_CARDINAL, 1) == 2 ? 2 : 1;
                XDeleteProperty(d, racine, a_veille);
            } else if (e.type == VisibilityNotify && verrouillee && e.xvisibility.state != VisibilityUnobscured) XRaiseWindow(d, fen);
            else if (e.type == Expose) montre = minute = -1;    /* tout redessiner */
            else if (e.type == KeyPress && e.xkey.window == racine) demande = 2;        /* le raccourci */
            else if (e.type == KeyPress && allumee && verrouillee) {
                if (taper(&e.xkey, vie_heure())) { verrouillee = 0; dit = NULL; debut = 0; reveil = 1; }
            } else if (e.type == ButtonPress || e.type == KeyPress || e.type == MotionNotify) reveil = 1;
        }
        long t = vie_heure();
        int dormir = -1;
        if (demande == 2 && !verrouillee) {
            unsigned char fichier[48];
            verrouillee = lire_verrou(fichier);
            if (!verrouillee) { demande = 0; lancer("exec lexos-parametres -verrou"); }          /* pas encore de code : le choisir */
            else if (allumee) peindre_heure();
        }
        if (allumee && !verrouillee && reveil && t - debut > 700) { allumer(0); activite(); calme = t; }     /* 700 ms : le geste qui l'a demandee finit */
        if (!allumee && (montree || demande == 2)) {
            unsigned char fichier[48];
            long ms = attente();
            if (!demande && activite()) calme = t;
            if (demande || (ms > 0 && t - calme >= ms)) {
                if (avec_verrou && lire_verrou(fichier)) verrouillee = 1;
                memset(code, 0, sizeof code);
                dit = NULL;
                allumer(1);
                debut = scene = calme = vie_heure();    /* apres la lecture de l'image */
                minute = -1;
            }
            dormir = 1000;
        }
        if (allumee) {
            t = vie_heure();
            if (t - scene >= REJOUER_MS) scene = t;
            dormir = photo.rvb ? animer(t - scene, &montre, &clache) : 1000;
            if (time(NULL) / 60 != minute) { minute = (int)(time(NULL) / 60); peindre_heure(); }
            XSync(d, False);            /* ne pas prendre d'avance sur le serveur */
        }
        XFlush(d);
        if (XEventsQueued(d, QueuedAlready)) continue;
        struct pollfd p = { ConnectionNumber(d), POLLIN, 0 };
        if (poll(&p, 1, dormir) > 0 && (p.revents & (POLLERR | POLLHUP))) return 0;
    }
}
