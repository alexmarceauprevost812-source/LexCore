/* LexCore - file d'attente des touches (clavier PS/2 et port serie) */
#pragma once

void entree_ajouter(char c);     /* appele par les interruptions */
char entree_lire(void);          /* attend une touche (la tache dort en attendant) */
void serie_activer_reception(void);
