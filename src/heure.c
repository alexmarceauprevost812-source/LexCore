/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - heure locale : le fuseau America/Toronto (heure de l'Est), avec l'heure
 * avancee comme au Canada et aux Etats-Unis depuis 2007 : du 2e dimanche de mars,
 * 2 h (7 h UTC), au 1er dimanche de novembre, 2 h (6 h UTC). Le noyau garde l'heure
 * en UTC (comme Linux) ; seul l'affichage passe a l'heure locale. */
#include "heure.h"
#include "temps.h"
#include "console.h"

#define HEURE_EST  (5 * 3600)                  /* UTC - 5 h */
#define HEURE_EDT  (4 * 3600)                  /* UTC - 4 h, l'heure avancee */

static int bissextile(uint32_t a) { return (a % 4 == 0 && a % 100 != 0) || a % 400 == 0; }

static uint32_t jours_avant_annee(uint32_t an) {
    uint32_t j = 0;
    for (uint32_t a = 1970; a < an; a++) j += bissextile(a) ? 366 : 365;
    return j;
}

static const uint16_t avant_mois[12] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };

static uint32_t jours_depuis_1970(uint32_t an, uint32_t mois, uint32_t jour) {
    uint32_t j = jours_avant_annee(an) + avant_mois[mois - 1] + jour - 1;
    return mois > 2 && bissextile(an) ? j + 1 : j;
}

/* Le jour (depuis 1970) du n-ieme dimanche d'un mois. Le 1er janvier 1970 est un jeudi. */
static uint32_t dimanche(uint32_t an, uint32_t mois, uint32_t rang) {
    uint32_t premier = jours_depuis_1970(an, mois, 1);
    uint32_t jour_semaine = (premier + 4) % 7;          /* 0 = dimanche */
    return premier + (7 - jour_semaine) % 7 + 7 * (rang - 1);
}

static uint32_t annee_de(uint32_t utc) {
    uint32_t an = 1970, jours = utc / 86400;
    while (jours >= (bissextile(an) ? 366u : 365u)) { jours -= bissextile(an) ? 366 : 365; an++; }
    return an;
}

int heure_avancee(uint32_t utc) {
    uint32_t an = annee_de(utc);
    uint32_t debut = dimanche(an, 3, 2) * 86400u + 7 * 3600u;    /* 2 h, heure normale */
    uint32_t fin = dimanche(an, 11, 1) * 86400u + 6 * 3600u;     /* 2 h, heure avancee */
    return utc >= debut && utc < fin;
}

uint32_t heure_locale(uint32_t utc) {
    return utc - (heure_avancee(utc) ? HEURE_EDT : HEURE_EST);
}

/* L'heure locale d'un PC (cmos=local) vers UTC. L'heure qui revient deux fois en
 * novembre est prise la premiere fois (heure avancee) ; celle qui n'existe pas en
 * mars (2 h a 3 h) est prise comme heure normale. */
uint32_t heure_locale_vers_utc(uint32_t locale) {
    uint32_t utc = locale + HEURE_EST;
    if (heure_avancee(utc - HEURE_EST + HEURE_EDT)) utc = locale + HEURE_EDT;
    return utc;
}

static const char *const jours_fr[7] = { "dim.", "lun.", "mar.", "mer.", "jeu.", "ven.", "sam." };
static const char *const mois_fr[12] = { "janv.", "f\xc3\xa9vr.", "mars", "avr.", "mai", "juin",
                                         "juil.", "ao\xc3\xbbt", "sept.", "oct.", "nov.", "d\xc3\xa9" "c." };

static char *copier(char *d, const char *s) { while (*s) *d++ = *s++; return d; }

static char *nombre(char *d, uint32_t n, int deux) {
    if (deux || n >= 10) *d++ = (char)('0' + n / 10 % 10);
    *d++ = (char)('0' + n % 10);
    return d;
}

void heure_texte(uint32_t utc, char *texte) {
    uint32_t l = heure_locale(utc);
    uint32_t jours = l / 86400, secondes = l % 86400;
    uint32_t an = annee_de(l), jour = jours - jours_avant_annee(an), mois = 12;
    while (mois > 1 && jour < avant_mois[mois - 1] + (mois > 2 && bissextile(an) ? 1u : 0u)) mois--;
    jour -= avant_mois[mois - 1] + (mois > 2 && bissextile(an) ? 1u : 0u);
    char *d = texte;
    d = copier(d, jours_fr[(jours + 4) % 7]);
    *d++ = ' ';
    d = nombre(d, jour + 1, 0);
    *d++ = ' ';
    d = copier(d, mois_fr[mois - 1]);
    *d++ = ' '; *d++ = ' ';
    d = nombre(d, secondes / 3600, 1);
    *d++ = ':';
    d = nombre(d, secondes / 60 % 60, 1);
    *d = 0;
}

/* Redessine la barre d'etat : "LexCore" a gauche, la date et l'heure a droite */
void heure_barre_maj(void) {
    char texte[32];
    heure_texte(temps_unix(), texte);
    console_barre_texte("LexCore", texte);
}
