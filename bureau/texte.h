/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - ecrire, chercher et compter, pour lexos-parametres et lexos-atelier. */
#ifndef LEXOS_TEXTE_H
#define LEXOS_TEXTE_H
#include <X11/X.h>
#include <X11/keysym.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* Ajoute ou enleve un signe a un texte UTF-8 de `place` octets. */
static inline void ecrire_signe(char *t, size_t place, unsigned char c, KeySym k) {
    size_t n = strlen(t);
    if (k == XK_BackSpace) {
        while (n > 0 && ((unsigned char)t[n - 1] & 0xC0) == 0x80) n--;
        if (n > 0) t[n - 1] = 0;
        return;
    }
    if (c < ' ' || (c > 126 && c < 160) || n + 3 > place) return;
    if (c < 128) t[n++] = (char)c;
    else { t[n++] = (char)(0xC0 | c >> 6); t[n++] = (char)(0x80 | (c & 0x3F)); }
    t[n] = 0;
}

static inline void simplifier(const char *t, char *but, size_t place) {        /* en minuscules, sans accents */
    size_t n = 0;
    for (const unsigned char *p = (const unsigned char *)t; *p && n + 1 < place; p++) {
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

/* Une calculatrice : + - * x / et les parentheses ; la virgule ou le point. NAN : ca ne se calcule pas. */
struct compte { const char *p; int fond; };
static inline double compter_somme(struct compte *c);
static inline double compter_facteur(struct compte *c) {
    double v = NAN;
    if (++c->fond > 60) return NAN;                     /* une pile de parentheses sans fin */
    if (*c->p == '-') { c->p++; v = -compter_facteur(c); }
    else if (*c->p == '(') {
        c->p++;
        v = compter_somme(c);
        if (*c->p == ')') c->p++; else v = NAN;
    } else if ((*c->p >= '0' && *c->p <= '9') || *c->p == '.') {
        double unite = 1;
        int chiffres = 0;
        for (v = 0; *c->p >= '0' && *c->p <= '9'; c->p++, chiffres++) v = v * 10 + (*c->p - '0');
        if (*c->p == '.') for (c->p++; *c->p >= '0' && *c->p <= '9'; c->p++, chiffres++) v += (*c->p - '0') * (unite /= 10);
        if (!chiffres) v = NAN;
    }
    c->fond--;
    return v;
}
static inline double compter_produit(struct compte *c) {
    double v = compter_facteur(c);
    while (*c->p == '*' || *c->p == '/') { char o = *c->p++; double w = compter_facteur(c); v = o == '*' ? v * w : v / w; }
    return v;
}
static inline double compter_somme(struct compte *c) {
    double v = compter_produit(c);
    while (*c->p == '+' || *c->p == '-') { char o = *c->p++; double w = compter_produit(c); v = o == '+' ? v + w : v - w; }
    return v;
}
static inline double compter(const char *t) {
    char s[128];
    size_t n = 0;
    for (; *t && n + 1 < sizeof s; t++) if (*t != ' ') s[n++] = *t == 'x' || *t == 'X' ? '*' : *t == ',' ? '.' : *t;
    s[n] = 0;
    struct compte c = { s, 0 };
    double v = compter_somme(&c);
    return *c.p || !isfinite(v) ? NAN : v;
}
#endif
