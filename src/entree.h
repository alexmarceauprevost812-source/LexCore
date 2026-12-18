/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - file d'attente des touches (clavier PS/2 et port serie) */
#pragma once

void entree_ajouter(char c);     /* appele par les interruptions */
char entree_lire(void);          /* attend une touche (la tache dort en attendant) */
int  entree_essayer(char *c);    /* 1 si une touche etait la, sans attendre */
int  entree_disponible(void);    /* nombre de touches en attente */
void entree_vider(void);
void serie_activer_reception(void);
