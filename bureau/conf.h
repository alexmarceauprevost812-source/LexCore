/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - lire les listes d'applications (menu.conf, dock-wine.conf) :
 *   nom | icone | commande
 * une application par ligne, # pour un commentaire, [section] pour changer de liste. */
#ifndef LEXOS_CONF_H
#define LEXOS_CONF_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MAX_APPLIS 96
struct appli { char section[16], nom[64], icone[128], commande[200]; int absente; };
struct liste { struct appli a[MAX_APPLIS]; int nb; };

static inline char *conf_nettoyer(char *s) {    /* sans les espaces du debut et de la fin */
    while (*s == ' ' || *s == '\t') s++;
    char *f = s + strlen(s);
    while (f > s && strchr(" \t\r\n", f[-1])) *--f = 0;
    return s;
}

/* Le programme de la commande n'est pas sur le disque */
static inline int conf_absente(const char *commande) {
    char mot[200];
    return sscanf(commande, "%199s", mot) == 1 && mot[0] == '/' && access(mot, R_OK) != 0;
}

/* Rend 0 si le fichier ne se lit pas : la liste d'avant reste. */
static inline int lire_liste(const char *fichier, struct liste *l) {
    char ligne[512], section[16] = "";
    FILE *f = fopen(fichier, "r");
    if (!f) return 0;
    l->nb = 0;
    while (l->nb < MAX_APPLIS && fgets(ligne, sizeof ligne, f)) {
        char *s = conf_nettoyer(ligne), *icone, *commande;
        if (!*s || *s == '#') continue;
        if (*s == '[') { s[strcspn(s, "]")] = 0; snprintf(section, sizeof section, "%.15s", s + 1); continue; }
        if (!(icone = strchr(s, '|')) || !(commande = strchr(icone + 1, '|'))) {
            fprintf(stderr, "%s : ligne ignoree (nom | icone | commande) : %s\n", fichier, s);
            continue;
        }
        *icone++ = 0; *commande++ = 0;
        s = conf_nettoyer(s); icone = conf_nettoyer(icone); commande = conf_nettoyer(commande);
        struct appli *a = &l->a[l->nb];
        if (!*s || strlen(s) >= sizeof a->nom || strlen(icone) >= sizeof a->icone || strlen(commande) >= sizeof a->commande) {
            fprintf(stderr, "%s : ligne vide ou trop longue, ignoree : %s\n", fichier, s);
            continue;
        }
        strcpy(a->section, section); strcpy(a->nom, s); strcpy(a->icone, icone); strcpy(a->commande, commande);
        a->absente = conf_absente(commande);
        l->nb++;
    }
    fclose(f);
    return 1;
}
#endif
