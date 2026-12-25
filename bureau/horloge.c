/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - l'horloge du cote Wine (lexos-horloge), en bas a droite :
 *   - fermee : l'heure en chiffres, dans les 170 points libres au bout de la barre ;
 *   - un clic ouvre, juste au-dessus, une fenetre sans cadre au haut en demi-rond. Elle
 *     glisse vers le haut, une lentille s'allume et projette sa lumiere, l'horloge grandit
 *     dedans, et ses aiguilles tournent de midi jusqu'a l'heure qu'il est :
 *     l'heure en chiffres au centre, les aiguilles orange autour, la date et le mois dessous ;
 *   - les deux fleches, au bout de la date, montrent le mois d'avant et le mois d'apres ; un
 *     clic sur le nom du mois ramene a aujourd'hui ;
 *   - elle se referme si on reclique sur l'heure ou sur elle, si une autre fenetre devient
 *     active, ou si on change de cote.
 * Elle laisse LIBRE points au bord droit de l'ecran : c'est la que sortent les favoris.
 * Elle ne prend ni le clavier ni la souris ailleurs que chez elle. Elle redessine une fois
 * par minute fermee, une fois par seconde ouverte ; cachee (cote Linux), jamais.
 * Le demi-rond est fait sans XShape : autour, on recopie ce qu'il y avait a l'ecran.
 * Usage : lexos-horloge [-partout]     (-partout : des deux cotes) */
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/cursorfont.h>
#include <X11/Xft/Xft.h>
#include <math.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#include "commun.h"
#include "dessin.h"

#define L_PETITE 170     /* la place libre au bout de la barre */
#define LIBRE    72      /* au bord droit : la place des favoris, meme sortis */
#define ECART    4       /* entre la fenetre et la barre */
#define L        300     /* la fenetre ouverte */
#define CX       150     /* le centre du cadran... */
#define CY       144     /* ... qui est aussi le bas du demi-rond */
#define R_DOME   143
#define R_CADRAN 126
#define R_CENTRE 53      /* le disque des chiffres ; les aiguilles partent de son bord */
#define Y_LENTILLE 288
#define H_HAUT   298     /* ce qui bouge est au-dessus de cette ligne */
#define Y_DATE   300
#define Y_MOIS   324
#define H_JOUR   26
#define L_FLECHE 44      /* au debut et au bout de la ligne de la date : ou cliquer */
#define LOIN     1200    /* le calendrier va jusqu'a cent ans d'ici, en mois */
#define H_MAX    (Y_MOIS + 7 * H_JOUR + 10)
#define DUREE    1850    /* la projection, en millisecondes */
#define IMAGE_MS 16      /* 60 images par seconde, si le PC suit */
#define GLISSE   480     /* la fenetre a fini de monter */
#define TOURNE   980     /* les aiguilles partent */

static const char *const jours[] = { "dimanche", "lundi", "mardi", "mercredi", "jeudi", "vendredi", "samedi" };
static const char *const mois[] = { "janvier", "février", "mars", "avril", "mai", "juin", "juillet", "août",
                                    "septembre", "octobre", "novembre", "décembre" };

static Display *d;
static int ecran, largeur, hauteur;
static Window racine, petite, grande;
static Pixmap im_petite, im_grande;     /* on dessine ici, puis on copie : rien ne clignote */
static XftDraw *d_petite, *d_grande;
static XftFont *f_barre, *f_date, *f_chiffre, *f_heure, *f_fleche;
static XftColor blanc, noir, dore;
static unsigned long c_fond, c_survol, c_orange;
static Atom a_cote, a_active, a_veille;     /* a_veille : lexos-veille cache tout l'ecran */
static int partout, visible, survol, ouverte, projette;
static int haut;                        /* la hauteur de la fenetre ouverte : 4 a 6 semaines */
static long debut;                      /* de la projection */
static struct tm montre;                /* l'heure affichee */
static int decale;                      /* le mois affiche : 0, celui d'aujourd'hui ; -1, celui d'avant... */
/* derriere : l'ecran sous la fenetre ; vide : la fenetre sans l'horloge ; socle : avec le
 * cadran, sans aiguilles ; plein : avec les chiffres, ce que la projection agrandit ; vue : l'envoi */
static unsigned char derriere[L * H_MAX * 3], vide[L * H_MAX * 3], socle[L * H_MAX * 3], plein[L * H_MAX * 3], vue[L * H_MAX * 3];

static int erreur(Display *dd, XErrorEvent *e) { (void)dd; (void)e; return 0; }

static long millisecondes(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* ---- dessiner dans une toile, aux bords lisses ---- */

struct rvb { int r, v, b; };
static const struct rvb ORANGE = { 0xff, 0x6a, 0 }, BLANC = { 255, 255, 255 }, GRIS = { 0x77, 0x7b, 0x84 },
                        NOIR = { 0x08, 0x09, 0x0a }, CADRAN = { 0x0c, 0x0d, 0x0f }, CHAUD = { 0xff, 0xd0, 0xa0 };

static void point(unsigned char *t, int x, int y, struct rvb c, float force) {      /* force : 0 a 1 */
    if (x < 0 || x >= L || y < 0 || y >= haut || force <= 0) return;
    melanger(t + (y * L + x) * 3, c.r, c.v, c.b, force >= 1 ? 255 : (int)(force * 255));
}

static float borne(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

/* Un disque ; ou, avec ep > 0, un anneau d'epaisseur ep dont r est le bord de dehors. */
static void rond(unsigned char *t, float cx, float cy, float r, float ep, struct rvb c, float force) {
    for (int y = (int)(cy - r) - 1; y <= (int)(cy + r) + 1; y++)
        for (int x = (int)(cx - r) - 1; x <= (int)(cx + r) + 1; x++) {
            float q = hypotf((float)x - cx, (float)y - cy), f = borne(r - q + .5f);
            if (ep > 0) f *= borne(q - (r - ep) + .5f);
            point(t, x, y, c, f * force);
        }
}

/* Un trait du rayon r0 au rayon r1, a l'angle a (en degres, 0 en haut), avec une lueur autour. */
static void rayon(unsigned char *t, float a, float r0, float r1, float ep, float lueur, struct rvb c) {
    float s = sinf(a * (float)M_PI / 180), k = -cosf(a * (float)M_PI / 180), m = ep / 2 + lueur + 1;
    float x0 = CX + r0 * s, y0 = CY + r0 * k, x1 = CX + r1 * s, y1 = CY + r1 * k;
    for (int y = (int)(fminf(y0, y1) - m); y <= (int)(fmaxf(y0, y1) + m); y++)
        for (int x = (int)(fminf(x0, x1) - m); x <= (int)(fmaxf(x0, x1) + m); x++) {
            float u = ((float)x - x0) * s + ((float)y - y0) * k;
            u = u < 0 ? 0 : u > r1 - r0 ? r1 - r0 : u;
            float q = hypotf((float)x - x0 - u * s, (float)y - y0 - u * k) - ep / 2;
            if (hypotf((float)x - CX, (float)y - CY) < R_CENTRE) continue;          /* jamais sur les chiffres */
            if (lueur > 0 && q > 0 && q < lueur) point(t, x, y, c, .42f * (1 - q / lueur) * (1 - q / lueur));
            point(t, x, y, c, borne(.5f - q));
        }
}

static void lentille(unsigned char *t, float force) {
    for (int y = Y_LENTILLE - 9; y <= Y_LENTILLE + 9; y++)
        for (int x = CX - 34; x <= CX + 34; x++) {
            float q = hypotf((float)(x - CX) / 22, (float)(y - Y_LENTILLE) / 3.5f);
            float lueur = 1 - hypotf((float)(x - CX) / 34, (float)(y - Y_LENTILLE) / 9);
            point(t, x, y, ORANGE, .8f * borne(lueur) * force);
            point(t, x, y, CHAUD, borne((1 - q) * 3) * force);
        }
}

/* Le corps noir de la fenetre et son demi-rond, au contour orange, poses sur ce qu'il y a derriere. */
static void silhouette(unsigned char *t) {
    memcpy(t, derriere, sizeof derriere);
    for (int y = 0; y < haut; y++)
        for (int x = 0; x < L; x++) {
            float q = hypotf((float)x - CX, (float)y - CY);
            float dome = y <= CY ? R_DOME - q : -99;                    /* a combien de points du bord, en dedans */
            float corps = fminf(fminf((float)x, (float)(L - 1 - x)), fminf((float)(y - CY), (float)(haut - 1 - y)));
            float dx = fmaxf(12 - (float)x, (float)(x - (L - 13))), dy = (float)(y - (haut - 13));
            if (dx > 0 && dy > 0) corps = 12 - hypotf(dx, dy);          /* les coins ronds du bas */
            float bord = fmaxf(dome, corps);
            if (bord <= -1) continue;
            point(t, x, y, NOIR, borne(bord + 1));
            if (y <= CY && q < R_DOME) point(t, x, y, ORANGE, .16f * (1 - q / R_DOME));
            /* pas de trait la ou le demi-rond et le corps se touchent */
            if (bord < 1.2f && !(y >= CY - 1 && y <= CY + 1 && q < R_DOME - 1)) point(t, x, y, ORANGE, .6f * borne(bord + 1));
        }
}

/* ---- le texte ---- */

/* Le texte est centre sur (x, y), d'apres ses vraies lettres. */
static void ecrire(XftDraw *ou, XftFont *f, const XftColor *c, float x, float y, const char *texte) {
    XGlyphInfo g, ref;
    if (!f || !ou) return;
    XftTextExtentsUtf8(d, f, (const FcChar8 *)texte, (int)strlen(texte), &g);
    XftTextExtentsUtf8(d, f, (const FcChar8 *)"0", 1, &ref);            /* la meme ligne pour tous */
    XftDrawStringUtf8(ou, c, f, (int)lroundf(x - (float)g.width / 2 + (float)g.x),
                      (int)lroundf(y + (float)ref.y - (float)ref.height / 2), (const FcChar8 *)texte, (int)strlen(texte));
}

static void lire_heure(struct tm *t) {
    time_t s = time(NULL);
    localtime_r(&s, t);
}

/* ---- la petite : l'heure dans la barre ---- */

static void dessiner_petite(void) {
    GC gc = DefaultGC(d, ecran);
    char texte[16];
    snprintf(texte, sizeof texte, "%02d:%02d", montre.tm_hour, montre.tm_min);
    XSetForeground(d, gc, c_fond);
    XFillRectangle(d, im_petite, gc, 0, 0, L_PETITE, H_BARRE);
    if (survol || ouverte) {
        XSetForeground(d, gc, c_survol);
        XFillRectangle(d, im_petite, gc, L_PETITE - 80, 7, 72, H_BARRE - 13);
    }
    XSetForeground(d, gc, c_orange);                    /* les deux traits de la barre continuent */
    XFillRectangle(d, im_petite, gc, 0, 0, L_PETITE, 1);
    XFillRectangle(d, im_petite, gc, 0, 3, L_PETITE, 1);
    ecrire(d_petite, f_barre, &blanc, L_PETITE - 44, H_BARRE / 2 + 1, texte);
    XCopyArea(d, im_petite, petite, gc, 0, 0, L_PETITE, H_BARRE, 0, 0);
}

/* ---- la grande : l'horloge a aiguilles ---- */

static void envoyer(unsigned char *points, int lignes) {
    struct toile t = { L, lignes, points };
    envoyer_toile(d, &t, im_grande, DefaultGC(d, ecran));
}

static void montrer(int lignes) {
    XCopyArea(d, im_grande, grande, DefaultGC(d, ecran), 0, 0, L, (unsigned)lignes, 0, 0);
}

/* L'annee et le mois (0 a 11) que le calendrier montre. */
static void mois_affiche(int *a, int *m) {
    int n = (montre.tm_year + 1900) * 12 + montre.tm_mon + decale;
    *a = n / 12;
    *m = n % 12;
}

static int jours_du_mois(int a, int m) {
    if (m == 1) return (a % 4 == 0 && a % 100 != 0) || a % 400 == 0 ? 29 : 28;
    return m == 3 || m == 5 || m == 8 || m == 10 ? 30 : 31;
}

/* Le jour de la semaine du premier du mois ; 0 : dimanche. */
static int premier_jour(int a, int m) {
    static const int avance[] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    if (m < 2) a--;                                     /* le 29 fevrier compte a partir de mars */
    return (a + a / 4 - a / 100 + a / 400 + avance[m] + 1) % 7;
}

static int semaines(int a, int m) { return (premier_jour(a, m) + jours_du_mois(a, m) + 6) / 7; }

/* Tout ce qui ne change pas avant demain : la fenetre, la date, le mois, le cadran. */
static void preparer(void) {
    static const char *const lettres[] = { "D", "L", "M", "M", "J", "V", "S" };
    struct toile t = { L, haut, vide };
    char texte[64];
    int a, m;
    mois_affiche(&a, &m);
    int p = premier_jour(a, m), n = jours_du_mois(a, m);
    float pas = (L - 30) / 7.f;
    /* la fenetre garde sa hauteur : un mois qui a plus de semaines serre ses lignes */
    float ligne = fminf(H_JOUR, (float)(haut - 10 - Y_MOIS) / (float)(1 + semaines(a, m)));
    silhouette(vide);
    int ici = p + montre.tm_mday - 1;
    if (!decale) rond(vide, 15 + pas * ((float)(ici % 7) + .5f), Y_MOIS + ligne * ((float)(ici / 7) + 1.5f), 12.5f, 0, ORANGE, 1);
    envoyer(vide, haut);
    if (decale) snprintf(texte, sizeof texte, "%s %d", mois[m], a);
    else snprintf(texte, sizeof texte, "%s %d%s %s %d", jours[montre.tm_wday], montre.tm_mday, montre.tm_mday == 1 ? "er" : "", mois[m], a);
    ecrire(d_grande, f_date, &blanc, CX, Y_DATE + 11, texte);
    if (decale > -LOIN) ecrire(d_grande, f_fleche, &dore, L_FLECHE / 2, Y_DATE + 9, "\u2039");
    if (decale < LOIN) ecrire(d_grande, f_fleche, &dore, L - L_FLECHE / 2, Y_DATE + 9, "\u203a");
    for (int i = 0; i < 7; i++) ecrire(d_grande, f_date, &dore, 15 + pas * ((float)i + .5f), Y_MOIS + ligne / 2, lettres[i]);
    for (int j = 1; j <= n; j++) {
        int k = p + j - 1;
        snprintf(texte, sizeof texte, "%d", j);
        ecrire(d_grande, f_date, !decale && j == montre.tm_mday ? &noir : &blanc, 15 + pas * ((float)(k % 7) + .5f),
               Y_MOIS + ligne * ((float)(k / 7) + 1.5f), texte);
    }
    if (!recevoir_toile(d, &t, im_grande, 0, 0)) silhouette(vide);

    memcpy(socle, vide, sizeof vide);
    rond(socle, CX, CY, R_CADRAN, 0, CADRAN, 1);
    rond(socle, CX, CY, R_CADRAN, 3, ORANGE, 1);
    for (int i = 0; i < 60; i++) {
        if (i % 5) rayon(socle, (float)i * 6, 112, 117, 1.5f, 0, GRIS);
        else rayon(socle, (float)i * 6, 107, 118, 3, 0, BLANC);
    }
    lentille(socle, 1);
}

/* Les aiguilles ; k de 0 (toutes a midi) a 1 (a l'heure). */
static void aiguilles(unsigned char *t, float k) {
    int h = montre.tm_hour % 12, m = montre.tm_min, s = montre.tm_sec;
    rayon(t, k * ((float)h * 30 + (float)m / 2), R_CENTRE, 76, 9, 7, ORANGE);
    rayon(t, k * ((float)m * 6 + (float)s / 10), R_CENTRE, 110, 5, 7, ORANGE);
    rayon(t, k * (float)s * 6, R_CENTRE, 115, 1.8f, 5, ORANGE);
}

/* L'heure qu'il est, au complet (avec ou sans les aiguilles), dans im_grande. */
static void dessiner_heure(int avec) {
    char texte[16];
    memcpy(vue, socle, L * H_HAUT * 3);
    if (avec) aiguilles(vue, 1);
    rond(vue, CX, CY, R_CENTRE, 0, NOIR, 1);
    rond(vue, CX, CY, R_CENTRE, 1.5f, ORANGE, .5f);
    envoyer(vue, H_HAUT);
    for (int i = 1; i <= 12; i++) {
        float a = (float)i * (float)M_PI / 6;
        snprintf(texte, sizeof texte, "%d", i);
        ecrire(d_grande, f_chiffre, &blanc, CX + 90 * sinf(a), CY - 90 * cosf(a), texte);
    }
    snprintf(texte, sizeof texte, "%02d:%02d", montre.tm_hour, montre.tm_min);
    ecrire(d_grande, f_heure, &blanc, CX, CY - 3, texte);
    snprintf(texte, sizeof texte, "%02d", montre.tm_sec);
    ecrire(d_grande, f_date, &blanc, CX, CY + 24, texte);
}

/* La valeur au temps t, entre des moments connus. */
struct moment { float t, force, l, h; };
static struct moment entre(const struct moment *m, int n, float t) {
    if (t <= m[0].t) return m[0];
    for (int i = 1; i < n; i++)
        if (t < m[i].t) {
            float k = (t - m[i - 1].t) / (m[i].t - m[i - 1].t);
            k = k * k * (3 - 2 * k);                    /* part et arrive en douceur */
            struct moment r = { t, m[i - 1].force + k * (m[i].force - m[i - 1].force), m[i - 1].l + k * (m[i].l - m[i - 1].l),
                                m[i - 1].h + k * (m[i].h - m[i - 1].h) };
            return r;
        }
    return m[n - 1];
}

/* Une image de la projection. Elle depend du temps passe, pas du nombre d'images : si le
 * PC est lent, il en saute, et l'horloge est prete au meme moment. */
static void projeter(float t) {
    static const struct moment horloge[] = { { 480, 0, .3f, .05f }, { 1040, 1, 1, 1 } };
    static const struct moment faisceau[] = { { 380, 0, 0, 0 }, { 640, .75f, 0, 0 }, { 1000, .6f, 0, 0 }, { 1700, 0, 0, 0 } };
    if (t < GLISSE) {                                   /* elle monte vite, puis ralentit jusqu'a sa place */
        float k = 1 - t / GLISSE;
        int y = (int)((float)haut * k * k * k * k + .5f);
        memcpy(vue, derriere, (size_t)(L * y * 3));
        memcpy(vue + L * y * 3, vide, (size_t)(L * (haut - y) * 3));
        for (int i = y; i < haut; i++)                  /* les coins : ce qu'il y a derriere ne bouge pas */
            for (int x = 0; x < L; x++) {
                int j = i - y, dx = x - CX, dy = j - CY;
                if (j < CY && dx * dx + dy * dy > (R_DOME + 1) * (R_DOME + 1))
                    memcpy(vue + (i * L + x) * 3, derriere + (i * L + x) * 3, 3);
            }
        envoyer(vue, haut);
        montrer(haut);
        return;
    }
    static int fini;                                    /* le bas : une seule fois, au complet */
    if (fini != (int)debut) { fini = (int)debut; envoyer(vide, haut); montrer(haut); }
    memcpy(vue, vide, L * H_HAUT * 3);
    struct moment m = entre(horloge, 2, t);
    float lum = entre(faisceau, 4, t).force;
    lentille(vue, borne((t - GLISSE + 60) / 200));
    for (int y = CY - R_CADRAN - 6; y < Y_LENTILLE; y++) {
        float loin = (float)(Y_LENTILLE - y), large = fminf(4 + loin * .82f, 128), ys = (float)Y_LENTILLE - loin / m.h;
        float pres = borne(1 - loin / 130);             /* plus pale pres de la lentille */
        struct rvb lumiere = { 0xff, 0x6a + (int)(0x66 * pres), (int)(0xa0 * pres) };
        for (int x = CX - R_DOME + 2; x < CX + R_DOME - 1; x++) {
            float dx = (float)(x - CX), q = hypotf(dx, (float)(y - CY));
            if (m.force > 0) {
                float xs = CX + dx / m.l, bord = (float)R_CADRAN - hypotf(xs - CX, ys - CY);
                if (bord > 0) {
                    const unsigned char *p = plein + ((int)(ys + .5f) * L + (int)(xs + .5f)) * 3;
                    struct rvb c = { p[0], p[1], p[2] };
                    point(vue, x, y, c, m.force * borne(bord));
                }
            }
            if (lum > 0 && (y > CY || q < R_CADRAN + 4))
                point(vue, x, y, lumiere, lum * .55f * (1 - loin / 300) * borne((large - fabsf(dx)) / 5));
        }
    }
    if (t > TOURNE) {
        float k = 1 - borne((t - TOURNE) / (DUREE - TOURNE));
        aiguilles(vue, 1 - k * k * k);
    }
    envoyer(vue, H_HAUT);
    montrer(H_HAUT);
}

static void ouvrir(void) {
    GC gc = DefaultGC(d, ecran);
    struct toile t = { L, 0, derriere }, fini = { L, 0, plein };
    lire_heure(&montre);
    decale = 0;
    haut = Y_MOIS + H_JOUR * (1 + semaines(montre.tm_year + 1900, montre.tm_mon)) + 10;
    t.h = fini.h = haut;
    int x = largeur - LIBRE - L, y = hauteur - H_BARRE - ECART - haut;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    memset(derriere, 0, sizeof derriere);
    XSetSubwindowMode(d, gc, IncludeInferiors);         /* l'ecran tel qu'on le voit, fenetres comprises */
    XSetForeground(d, gc, 0);
    XFillRectangle(d, im_grande, gc, 0, 0, L, H_MAX);
    XCopyArea(d, racine, im_grande, gc, x, y, L, (unsigned)haut, 0, 0);
    XSetSubwindowMode(d, gc, ClipByChildren);
    recevoir_toile(d, &t, im_grande, 0, 0);
    preparer();
    dessiner_heure(0);
    if (!recevoir_toile(d, &fini, im_grande, 0, 0)) memcpy(plein, socle, sizeof plein);
    ouverte = projette = 1;
    envoyer(derriere, haut);
    XMoveResizeWindow(d, grande, x, y, L, (unsigned)haut);
    XMapRaised(d, grande);
    montrer(haut);
    debut = millisecondes();
    dessiner_petite();
}

static void fermer(void) {
    if (!ouverte) return;
    ouverte = projette = 0;
    XUnmapWindow(d, grande);
    dessiner_petite();
}

/* Montre un autre mois, sans attendre la fin de la projection. */
static void changer_mois(int voulu) {
    if (voulu < -LOIN || voulu > LOIN || voulu == decale) return;
    decale = voulu;
    if (projette) dessiner_petite();
    projette = 0;
    lire_heure(&montre);
    preparer();
    dessiner_heure(1);
    montrer(haut);
}

/* Un clic dans la grande : sur la ligne de la date, le calendrier ; ailleurs, elle se ferme. */
static void cliquer(int x, int y) {
    if (y < Y_DATE - 2 || y >= Y_MOIS || (projette && millisecondes() - debut < GLISSE)) fermer();
    else if (x < L_FLECHE) changer_mois(decale - 1);
    else if (x >= L - L_FLECHE) changer_mois(decale + 1);
    else changer_mois(0);
}

/* Le cote a peut-etre change : l'horloge n'est la que du cote Wine. */
static void suivre_cote(void) {
    int v = partout || lire_nombre(d, racine, a_cote, XA_CARDINAL, COTE_LINUX) == COTE_WINE;
    if (v == visible) return;
    visible = v;
    if (v) { lire_heure(&montre); XMapRaised(d, petite); dessiner_petite(); }
    else { fermer(); XUnmapWindow(d, petite); }
}

/* Une seconde ou une minute de plus ? */
static void avancer(void) {
    struct tm t;
    lire_heure(&t);
    int minute = t.tm_min != montre.tm_min || t.tm_hour != montre.tm_hour;
    int jour = t.tm_mday != montre.tm_mday, mois_ = t.tm_mon != montre.tm_mon;
    if (!minute && !jour && (!ouverte || t.tm_sec == montre.tm_sec)) return;
    montre = t;
    if (ouverte && mois_) fermer();                     /* un autre mois n'a pas la meme hauteur */
    if (ouverte) {
        if (jour) preparer();
        dessiner_heure(1);
        montrer(jour ? haut : H_HAUT);
    }
    if (minute || jour) dessiner_petite();
}

/* Combien dormir (en millisecondes) ; -1 : jusqu'au prochain evenement. */
static int attente(void) {
    struct timeval t;
    if (!visible) return -1;
    gettimeofday(&t, NULL);
    int reste = 1001 - (int)(t.tv_usec / 1000);
    return ouverte ? reste : reste + (59 - (int)(t.tv_sec % 60)) * 1000;
}

static Window creer(int x, int y, int l, int h, long evenements) {
    XSetWindowAttributes sa = { 0 };
    sa.override_redirect = True;                        /* pas de cadre, et jamais le clavier */
    sa.background_pixmap = None;                        /* X n'efface rien avant qu'on dessine */
    sa.event_mask = evenements;
    sa.cursor = XCreateFontCursor(d, XC_left_ptr);
    Window w = XCreateWindow(d, racine, x, y, (unsigned)l, (unsigned)h, 0, CopyFromParent, InputOutput, CopyFromParent,
                             CWOverrideRedirect | CWBackPixmap | CWEventMask | CWCursor, &sa);
    XStoreName(d, w, "lexos-horloge");
    return w;
}

int main(int nb, char **mots) {
    partout = nb > 1 && !strcmp(mots[1], "-partout");
    d = XOpenDisplay(NULL);
    if (!d) { fprintf(stderr, "lexos-horloge : pas de serveur X (DISPLAY ?)\n"); return 1; }
    XSetErrorHandler(erreur);
    ecran = DefaultScreen(d);
    racine = RootWindow(d, ecran);
    largeur = DisplayWidth(d, ecran);
    hauteur = DisplayHeight(d, ecran);
    a_cote = XInternAtom(d, "_NET_CURRENT_DESKTOP", False);
    a_veille = XInternAtom(d, "_LEXOS_VEILLE_OUVERTE", False);
    a_active = XInternAtom(d, "_NET_ACTIVE_WINDOW", False);
    c_fond = couleur(d, "#0c0d0f");
    c_survol = couleur(d, "#26282d");
    c_orange = couleur(d, "#ff6a00");

    Visual *visuel = DefaultVisual(d, ecran);
    Colormap cmap = DefaultColormap(d, ecran);
    unsigned prof = (unsigned)DefaultDepth(d, ecran);
    f_barre = XftFontOpenName(d, ecran, "DejaVu Sans:bold:pixelsize=16");
    f_date = XftFontOpenName(d, ecran, "DejaVu Sans:pixelsize=13");
    f_chiffre = XftFontOpenName(d, ecran, "DejaVu Sans:bold:pixelsize=16");
    f_heure = XftFontOpenName(d, ecran, "DejaVu Sans:bold:pixelsize=29");
    f_fleche = XftFontOpenName(d, ecran, "DejaVu Sans:bold:pixelsize=22");
    if (!f_barre || !f_date || !f_chiffre || !f_heure || !f_fleche) fprintf(stderr, "lexos-horloge : police DejaVu introuvable\n");
    XftColorAllocName(d, visuel, cmap, "#ffffff", &blanc);
    XftColorAllocName(d, visuel, cmap, "#000000", &noir);
    XftColorAllocName(d, visuel, cmap, "#ff8a33", &dore);

    petite = creer(largeur - L_PETITE, hauteur - H_BARRE, L_PETITE, H_BARRE,
                   ExposureMask | ButtonPressMask | EnterWindowMask | LeaveWindowMask | VisibilityChangeMask);
    grande = creer(0, 0, L, H_MAX, ExposureMask | ButtonPressMask);
    im_petite = XCreatePixmap(d, racine, L_PETITE, H_BARRE, prof);
    im_grande = XCreatePixmap(d, racine, L, H_MAX, prof);
    d_petite = XftDrawCreate(d, im_petite, visuel, cmap);
    d_grande = XftDrawCreate(d, im_grande, visuel, cmap);

    XSelectInput(d, racine, PropertyChangeMask);
    lire_heure(&montre);
    suivre_cote();

    for (;;) {
        while (XPending(d)) {
            XEvent e;
            XNextEvent(d, &e);
            switch (e.type) {
            case Expose:
                if (e.xexpose.count) break;
                if (e.xexpose.window == petite) dessiner_petite();
                else if (ouverte) montrer(haut);
                break;
            case VisibilityNotify:                      /* la barre est passee devant : on revient dessus */
                if (visible && e.xvisibility.state != VisibilityUnobscured && !lire_nombre(d, racine, a_veille, XA_CARDINAL, 0)) XRaiseWindow(d, petite);
                break;
            case EnterNotify:
            case LeaveNotify:
                survol = e.type == EnterNotify;
                dessiner_petite();
                break;
            case ButtonPress:
                if (e.xbutton.button != Button1) break;
                if (ouverte && e.xbutton.window == grande) cliquer(e.xbutton.x, e.xbutton.y);
                else if (ouverte) fermer();
                else if (e.xbutton.window == petite) ouvrir();
                break;
            case PropertyNotify:
                if (e.xproperty.atom == a_cote) suivre_cote();
                if (e.xproperty.atom == a_active) fermer();
                if (e.xproperty.atom == a_veille && visible && !lire_nombre(d, racine, a_veille, XA_CARDINAL, 0)) XRaiseWindow(d, petite);
                break;
            default:
                break;
            }
        }
        int dormir;
        if (projette) {
            long t = millisecondes() - debut;
            if (t >= DUREE) {                           /* finie : la vraie heure prend la place */
                projette = 0;
                lire_heure(&montre);
                dessiner_heure(1);
                montrer(haut);
                dessiner_petite();
                continue;
            }
            projeter((float)t);
            XSync(d, False);                            /* pas plus vite que le serveur X */
            dormir = IMAGE_MS - (int)(millisecondes() - debut - t);
            if (dormir < 1) dormir = 1;
        } else {
            avancer();
            dormir = attente();
        }
        XFlush(d);
        if (XPending(d)) continue;                      /* deja lus par Xlib : poll ne les verrait pas */
        struct pollfd p = { ConnectionNumber(d), POLLIN, 0 };
        if (poll(&p, 1, dormir) > 0 && (p.revents & (POLLERR | POLLHUP))) return 0;
    }
}
