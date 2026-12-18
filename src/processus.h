/* LexCore - lancer un programme ELF 32 bits lu sur le disque */
#pragma once

/* Renvoie l'identifiant du nouveau processus, ou un nombre negatif :
 *   -1 introuvable  -2 pas un ELF i386 executable  -3 adresses interdites  -4 memoire */
int processus_lancer(const char *chemin);
const char *processus_erreur(int code);
