/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - les applications : celles des fichiers .conf (nom | icone | commande), celles du
 * menu, et chercher par un bout du nom. Pour la barre, le dock et le bureau. */
#ifndef LEXOS_APPLIS_H
#define LEXOS_APPLIS_H
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "commun.h"
#include "dessin.h"

/* le menu de la barre, de haut en bas (la plus utile en bas, pres du bouton) ; une application
 * absente du disque n'y est pas. Celles qui ont une question (tout va se fermer) ne
 * partent qu'au deuxieme clic. */
#define PARTOUT  (-1)
#define WINE     "/opt/wine/lib/wine/i386-windows/"
static const struct { int cote; const char *nom, *chemin, *argument, *question; } applis[] __attribute__((unused)) = {
    { PARTOUT,    "Éteindre",   "/bin/arret", "eteindre",   "Éteindre ? Reclique" },
    { PARTOUT,    "Redémarrer", "/bin/arret", "redemarrer", "Redémarrer ? Reclique" },
    { COTE_LINUX, "Yeux",       "/usr/bin/xeyes", NULL, NULL },
    { COTE_LINUX, "Horloge",    "/usr/bin/xclock", NULL, NULL },
    { COTE_LINUX, "Terminal",   "/usr/bin/lexos-pro-terminal", NULL, NULL },
    { COTE_WINE,  "Réglages de Wine", WINE "winecfg.exe", NULL, NULL },
    { COTE_WINE,  "Fichiers",   WINE "winefile.exe", NULL, NULL },
    { COTE_WINE,  "WordPad",    WINE "wordpad.exe", NULL, NULL },
    { COTE_WINE,  "Démineur",   WINE "winemine.exe", NULL, NULL },
    { COTE_WINE,  "Bloc-notes", WINE "notepad.exe", NULL, NULL },
};
#define NB_APPLIS ((int)(sizeof applis / sizeof *applis))

/* Une ligne d'un fichier .conf ; sans image, un carre de couleur (r, v, b). */
struct entree { char *nom, *commande; struct icone icone; int r, v, b; int absente; };
struct entrees { struct entree *t; int nb; };

static inline char *lire_fichier(const char *chemin) {
    FILE *f = fopen(chemin, "rb");
    size_t n = 0, place = 4096, lu;
    char *t = malloc(place);
    while (f && t && (lu = fread(t + n, 1, place - n - 1, f)) > 0) {
        n += lu;
        if (n + 1 == place) { char *p = realloc(t, place *= 2); if (!p) break; t = p; }
    }
    if (f) fclose(f);
    if (t) t[n] = 0;
    return t;
}

static inline char *nettoyer(char *s) {        /* sans les espaces du debut et de la fin */
    while (*s == ' ' || *s == '\t') s++;
    char *f = s + strlen(s);
    while (f > s && (f[-1] == ' ' || f[-1] == '\t' || f[-1] == '\r')) *--f = 0;
    return s;
}

/* Un mot de la commande qui commence par / et qui n'existe pas : l'icone sera pale. */
static inline int est_absente(const char *commande) {
    char mot[256];
    return sscanf(commande, "%255s", mot) == 1 && mot[0] == '/' && access(mot, R_OK) != 0;
}

/* Remplace le contenu de `es` par les lignes de `texte` ; les icones ont `taille` points. */
static inline void lire_entrees(const char *qui, const char *texte, struct entrees *es, int taille) {
    for (int i = 0; i < es->nb; i++) { free(es->t[i].nom); free(es->t[i].commande); free(es->t[i].icone.rvba); }
    es->nb = 0;
    char *copie = texte ? strdup(texte) : NULL, *suite = NULL;
    for (char *l = copie ? strtok_r(copie, "\n", &suite) : NULL; l; l = strtok_r(NULL, "\n", &suite)) {
        l = nettoyer(l);
        char *icone = strchr(l, '|'), *commande = icone ? strchr(icone + 1, '|') : NULL;
        if (*l == '#' || !*l) continue;
        if (!commande) { fprintf(stderr, "%s : ligne ignoree (nom | icone | commande) : %s\n", qui, l); continue; }
        *icone++ = 0; *commande++ = 0;
        l = nettoyer(l); icone = nettoyer(icone); commande = nettoyer(commande);
        struct entree *plus = realloc(es->t, (size_t)(es->nb + 1) * sizeof *es->t);
        if (!plus) break;
        es->t = plus;
        struct entree *e = &es->t[es->nb];
        unsigned coul = 0x3a3d44;
        char chemin[512];
        memset(e, 0, sizeof *e);
        e->nom = strdup(l);
        e->commande = strdup(commande);
        if (!e->nom || !e->commande) { free(e->nom); free(e->commande); break; }
        if (*icone == '#') sscanf(icone + 1, "%6x", &coul);         /* une couleur : un carre et la premiere lettre */
        else {
            if (*icone == '/') snprintf(chemin, sizeof chemin, "%s", icone);
            else snprintf(chemin, sizeof chemin, ICONES "%s.pam", icone);
            e->icone = lire_icone(chemin, taille);
        }
        e->r = coul >> 16 & 255; e->v = coul >> 8 & 255; e->b = coul & 255;
        e->absente = est_absente(commande);
        es->nb++;
    }
    free(copie);
}

/* Un nom en petites lettres sans accents ("É" -> "e") : on trouve "demineur" sans l'accent. */
static inline void simplifier(const char *nom, char *but, size_t place) {
    size_t n = 0;
    for (const unsigned char *p = (const unsigned char *)nom; *p && n + 1 < place; p++) {
        unsigned char c = *p;
        if (c == 0xC3 && p[1]) {                        /* U+00C0 a U+00FF, en UTF-8 */
            c = *++p | 0x20;
            c = c >= 0xA0 && c <= 0xA5 ? 'a' : c == 0xA7 ? 'c' : c >= 0xA8 && c <= 0xAB ? 'e' : c >= 0xAC && c <= 0xAF ? 'i' :
                c >= 0xB2 && c <= 0xB6 ? 'o' : c >= 0xB9 && c <= 0xBC ? 'u' : '?';
        }
        but[n++] = (char)(c >= 'A' && c <= 'Z' ? c + 32 : c);
    }
    but[n] = 0;
}

/* La touche k (et ses lettres, de XLookupString) change-t-elle le texte cherche ? */
static inline int taper(char *texte, size_t place, KeySym k, const char *lettres, int n, unsigned etat) {
    size_t long_ = strlen(texte);
    if (k == XK_BackSpace) {
        while (long_ > 0 && ((unsigned char)texte[long_ - 1] & 0xC0) == 0x80) long_--;
        if (long_ > 0) long_--;
    } else if (n == 1 && (unsigned char)lettres[0] >= ' ' && long_ + 3 < place && !(etat & (ControlMask | Mod1Mask))) {
        unsigned char c = (unsigned char)lettres[0];                    /* XLookupString donne du Latin-1 */
        if (c < 0x80) texte[long_++] = (char)c;
        else { texte[long_++] = (char)(0xC0 | c >> 6); texte[long_++] = (char)(0x80 | (c & 63)); }
    } else return 0;
    texte[long_] = 0;
    return 1;
}
#endif
