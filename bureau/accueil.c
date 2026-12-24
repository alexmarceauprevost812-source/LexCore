/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - l'accueil anime (lexos-accueil) : le logo LexOS en neon orange, au centre d'un
 * ecran noir. Il s'allume, respire quelques secondes, s'eteint, et laisse voir le bureau
 * qui a demarre dessous.
 * Le logo est celui de LexOS-pro (tools/gen-fond-nomad.py) : du dessin ASCII dont chaque
 * caractere est un trait, pas une lettre. Aucune police n'est donc necessaire pour lui.
 * L'image n'est calculee qu'une fois, en entiers : la distance de chaque pixel au trait le
 * plus proche donne le trait et son halo (seuls les pixels autour de chaque trait
 * comptent). Les NIVEAUX luminosites sont preparees dans le serveur X, et l'animation ne
 * fait plus que les copier : elle reste legere, meme sans carte 3D.
 * La commande rend la main quand le logo est a l'ecran : le bureau peut alors demarrer
 * dessous. L'animation continue toute seule.
 * Usage : lexos-accueil [secondes] (5 sinon) */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xft/Xft.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <unistd.h>

#define NIVEAUX 12
#define COLONNES 25
#define LIGNES 5
#define MARGE 56                                /* autour du logo, a l'echelle 1 : la place du halo */
#define BAS 110                                 /* sous le logo : le filet et les deux lignes */

static const char *logo[LIGNES] = {
    "   __         _____ _____",
    "  / /  _____ / __  |  ___|",
    " / /  / _ \\ \\/ / | | |___",
    "/ /__|  __/>  <  | |___  |",
    "\\____/\\___/_/\\_\\ |_____/",
};

struct trait { float x1, y1, x2, y2; };
static struct trait traits[256];
static int nb_traits;

static void trait(float x1, float y1, float x2, float y2) {
    if (nb_traits < 256) traits[nb_traits++] = (struct trait){ x1, y1, x2, y2 };
}

static void tracer_logo(float e) {              /* e : l'echelle ; une case fait 27 x 47 */
    float l = 27 * e, h = 47 * e;
    for (int r = 0; r < LIGNES; r++)
        for (int c = 0; logo[r][c]; c++) {
            float x = MARGE * e + (float)c * l, y = MARGE * e + (float)r * h;
            switch (logo[r][c]) {
            case '_':  trait(x, y + h - 2.7f * e, x + l, y + h - 2.7f * e); break;
            case '/':  trait(x + 1.5f * e, y + h - 2 * e, x + l - 1.5f * e, y + 2 * e); break;
            case '\\': trait(x + 1.5f * e, y + 2 * e, x + l - 1.5f * e, y + h - 2 * e); break;
            case '|':  trait(x + l / 2, y + 2 * e, x + l / 2, y + h - 2 * e); break;
            case '<':  trait(x + l * .82f, y + h * .16f, x + l * .20f, y + h * .5f);
                       trait(x + l * .20f, y + h * .5f, x + l * .82f, y + h * .84f); break;
            case '>':  trait(x + l * .18f, y + h * .16f, x + l * .80f, y + h * .5f);
                       trait(x + l * .80f, y + h * .5f, x + l * .18f, y + h * .84f); break;
            default: break;
            }
        }
}

/* Le carre de la distance de chaque pixel au trait le plus proche, en huitiemes de pixel */
static void distances(int *d2, int l, int h, int portee) {
    for (int i = 0; i < l * h; i++) d2[i] = 1 << 30;
    for (int i = 0; i < nb_traits; i++) {
        int x1 = (int)(traits[i].x1 * 8), y1 = (int)(traits[i].y1 * 8), x2 = (int)(traits[i].x2 * 8), y2 = (int)(traits[i].y2 * 8);
        int dx = x2 - x1, dy = y2 - y1, carre = dx * dx + dy * dy;
        int g = (x1 < x2 ? x1 : x2) / 8 - portee, dr = (x1 > x2 ? x1 : x2) / 8 + portee;
        int ht = (y1 < y2 ? y1 : y2) / 8 - portee, b = (y1 > y2 ? y1 : y2) / 8 + portee;
        if (g < 0) g = 0;
        if (ht < 0) ht = 0;
        if (dr >= l) dr = l - 1;
        if (b >= h) b = h - 1;
        for (int y = ht; y <= b; y++)
            for (int x = g; x <= dr; x++) {
                int px = x * 8 + 4 - x1, py = y * 8 + 4 - y1, k = px * dx + py * dy;
                k = k <= 0 ? 0 : k >= carre ? 256 : (int)((long long)k * 256 / carre);
                px -= k * dx / 256; py -= k * dy / 256;
                int q = px * px + py * py;
                if (q < d2[y * l + x]) d2[y * l + x] = q;
            }
    }
}

static double maintenant(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static void ecrire_espace(Display *d, XftDraw *dessin, XftFont *p, XftColor *c, int milieu, int y, const char *texte, int pas) {
    int n = 0;                                  /* une lettre par "pas" : l'ecriture espacee du logo */
    for (const char *s = texte; *s; s++) if ((*s & 0xC0) != 0x80) n++;
    int x = milieu - pas * (n - 1) / 2;
    for (const char *s = texte; *s; ) {
        int l = 1;
        while ((s[l] & 0xC0) == 0x80) l++;
        XGlyphInfo m;
        XftTextExtentsUtf8(d, p, (const FcChar8 *)s, l, &m);
        XftDrawStringUtf8(dessin, c, p, x - m.xOff / 2, y, (const FcChar8 *)s, l);
        x += pas; s += l;
    }
}

int main(int argc, char **argv) {
    double duree = argc > 1 ? atof(argv[1]) : 5;
    int tube[2];
    if (pipe(tube) == 0) {
        pid_t enfant = fork();
        if (enfant > 0) {                       /* attendre que le logo soit la, ou que l'enfant ait echoue */
            char c;
            close(tube[1]);
            return read(tube[0], &c, 1) == 1 ? 0 : 1;
        }
        close(tube[0]);
    } else tube[1] = -1;
    Display *d = XOpenDisplay(NULL);
    if (!d) { fprintf(stderr, "lexos-accueil : pas de serveur X (DISPLAY ?)\n"); return 1; }
    int ecran = DefaultScreen(d), L = DisplayWidth(d, ecran), H = DisplayHeight(d, ecran), prof = DefaultDepth(d, ecran);
    Visual *visuel = DefaultVisual(d, ecran);

    /* l'ecran noir d'abord : le bureau demarre dessous sans qu'on le voie se monter */
    XSetWindowAttributes a = { 0 };
    a.override_redirect = True;                 /* le gestionnaire de fenetres ne s'en occupe pas */
    a.background_pixel = BlackPixel(d, ecran);
    a.event_mask = KeyPressMask | ButtonPressMask | VisibilityChangeMask;
    Window f = XCreateWindow(d, RootWindow(d, ecran), 0, 0, (unsigned)L, (unsigned)H, 0, prof, InputOutput, visuel,
                             CWOverrideRedirect | CWBackPixel | CWEventMask, &a);
    XStoreName(d, f, "lexos-accueil");
    char rien[8] = { 0 };                       /* pas de pointeur par-dessus le logo */
    XColor noir = { 0 };
    Pixmap vide = XCreateBitmapFromData(d, f, rien, 8, 8);
    XDefineCursor(d, f, XCreatePixmapCursor(d, vide, vide, &noir, &noir, 0, 0));
    XMapRaised(d, f);
    XFlush(d);

    float e = (float)L / 1024;
    if ((float)H / 768 < e) e = (float)H / 768;
    int l = (int)((COLONNES * 27 + 2 * MARGE) * e), h = (int)((LIGNES * 47 + MARGE + BAS) * e);
    tracer_logo(e);
    unsigned char *net = malloc((size_t)(l * h)), *halo = malloc((size_t)(l * h));
    int *d2 = malloc((size_t)(l * h) * sizeof *d2);
    XImage *im = visuel->red_mask == 0xFF0000 && prof >= 24 ? XCreateImage(d, visuel, (unsigned)prof, ZPixmap, 0, malloc((size_t)(l * h * 4)),
                                                          (unsigned)l, (unsigned)h, 32, l * 4) : NULL;
    if (!net || !halo || !d2 || !im || !im->data) { fprintf(stderr, "lexos-accueil : ecran ou memoire non pris\n"); return 1; }

    int portee = (int)(MARGE * e), yf = (int)((LIGNES * 47 + MARGE + 22) * e);     /* yf : le filet, sous le logo */
    unsigned char *tn = malloc((size_t)portee * 8 + 8), *th = malloc((size_t)portee * 8 + 8);
    if (!tn || !th) return 1;
    for (int i = 0; i < portee * 8 + 8; i++) {  /* le trait et le halo, selon la distance */
        float dist = (float)i / 8, n = 2.7f * e + .5f - dist, bord = 1 - dist / (float)portee;
        float g = bord > 0 ? bord * bord * (.16f + .55f * expf(-dist / (7 * e))) : 0;
        tn[i] = (unsigned char)(255 * (n < 0 ? 0 : n > 1 ? 1 : n));
        th[i] = (unsigned char)(255 * g);
    }
    distances(d2, l, h, portee);
    int limite = (portee * 8) * (portee * 8);
    for (int i = 0; i < l * h; i++) {
        net[i] = halo[i] = 0;
        if (d2[i] >= limite) continue;
        int x = 0;                              /* la racine carree entiere, bit par bit */
        for (int bit = 1 << 11; bit; bit >>= 1) if ((x | bit) * (x | bit) <= d2[i]) x |= bit;
        net[i] = tn[x]; halo[i] = th[x];
    }
    for (int x = 0; x < l; x++) {               /* le filet : plein au milieu, efface aux bouts */
        int loin = abs(x - l / 2), demi = (int)(310 * e);
        if (loin < demi) net[yf * l + x] = (unsigned char)(204 * (demi - loin) / demi);
    }

    char nom[64];
    snprintf(nom, sizeof nom, "DejaVu Sans Mono:pixelsize=%d", (int)(20 * e));
    XftFont *moyenne = XftFontOpenName(d, ecran, nom);
    snprintf(nom, sizeof nom, "DejaVu Sans Mono:pixelsize=%d", (int)(14 * e));
    XftFont *petite = XftFontOpenName(d, ecran, nom);
    GC gc = XCreateGC(d, f, 0, NULL);
    Pixmap image[NIVEAUX];
    for (int k = 0; k < NIVEAUX; k++) {         /* 0 : eteint ; NIVEAUX - 1 : plein feu */
        int force = 256 * k / (NIVEAUX - 1), fh = force * force / 256;   /* le halo baisse plus vite que le trait */
        unsigned int *p = (unsigned int *)im->data;
        for (int i = 0; i < l * h; i++) {
            if (!(net[i] | halo[i])) { p[i] = 0; continue; }
            int n = net[i] * force >> 8, g = (halo[i] * fh >> 8) * (255 - net[i]) / 255;
            int r = (0xFF * n + 0xE8 * g) / 255, v = (0x6A * n + 0x59 * g) / 255, b = (0x14 * n + 0x0C * g) / 255;
            p[i] = (unsigned)(r << 16 | v << 8 | b);
        }
        image[k] = XCreatePixmap(d, f, (unsigned)l, (unsigned)h, (unsigned)prof);
        XPutImage(d, image[k], gc, im, 0, 0, 0, 0, (unsigned)l, (unsigned)h);
        XftDraw *dessin = XftDrawCreate(d, image[k], visuel, DefaultColormap(d, ecran));
        XRenderColor c1 = { (unsigned short)(0xC8 * force), (unsigned short)(0xC8 * force), (unsigned short)(0xCC * force), 0xFFFF };
        XRenderColor c2 = { (unsigned short)(0x86 * force), (unsigned short)(0x86 * force), (unsigned short)(0x8C * force), 0xFFFF };
        XftColor x1, x2;
        if (dessin && k && moyenne && petite && XftColorAllocValue(d, visuel, DefaultColormap(d, ecran), &c1, &x1)
            && XftColorAllocValue(d, visuel, DefaultColormap(d, ecran), &c2, &x2)) {
            ecrire_espace(d, dessin, moyenne, &x1, l / 2, yf + (int)(38 * e), "TI·LEX·AL", (int)(48 * e));
            ecrire_espace(d, dessin, petite, &x2, l / 2, yf + (int)(68 * e), "LE CŒUR — LEXCORE", (int)(17 * e));
        }
        if (dessin) XftDrawDestroy(dessin);
    }
    XSync(d, False);

    double debut = maintenant();
    int avant = -1;
    for (;;) {
        double t = maintenant() - debut, force = .72 + .28 * cos((t - .8) * 6.2832 / 2.4);     /* la respiration */
        while (XPending(d)) {
            XEvent ev;
            XNextEvent(d, &ev);
            if ((ev.type == KeyPress || ev.type == ButtonPress) && t < duree - .5) duree = t + .5;   /* presse : passer */
            if (ev.type == VisibilityNotify && ev.xvisibility.state != VisibilityUnobscured) XRaiseWindow(d, f);
        }
        if (t >= duree) break;
        if (t < .8) force *= t / .8;
        if (duree - t < .5) force *= (duree - t) / .5;
        int k = (int)(force * (NIVEAUX - 1) + .5);
        if (k != avant) {
            XCopyArea(d, image[k], f, gc, 0, 0, (unsigned)l, (unsigned)h, (L - l) / 2, (H - h) / 2);
            XSync(d, False);                    /* ne pas prendre d'avance sur le serveur */
            avant = k;
            if (k > NIVEAUX / 2 && tube[1] >= 0) { if (write(tube[1], "x", 1) != 1) { } close(tube[1]); tube[1] = -1; }
        }
        usleep(40000);
    }
    XCloseDisplay(d);
    return 0;
}
