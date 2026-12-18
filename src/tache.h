/* LexCore - multitache preemptif
 * Chaque tache a sa propre pile. L'horloge (100 Hz) interrompt la tache
 * en cours toutes les 10 ms et l'ordonnanceur passe a la suivante (tourniquet). */
#pragma once
#include <stdint.h>

typedef void (*fonction_tache)(void *argument);

void     tache_init(void);                       /* kmain devient la tache 0 */
int      tache_creer(const char *nom, fonction_tache f, void *argument);
void     tache_ceder(void);                      /* laisser la main aux autres */
void     tache_dormir(uint32_t millisecondes);
void     tache_sortir(void);                     /* terminer la tache en cours */
uint32_t tache_id(void);
uint32_t tache_nombre(void);
void     tache_lister(void);
