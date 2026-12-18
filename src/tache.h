/* LexCore - multitache preemptif
 * Chaque tache a sa propre pile. L'horloge (100 Hz) interrompt la tache
 * en cours toutes les 10 ms et l'ordonnanceur passe a la suivante (tourniquet).
 * Les processus (programmes) ont en plus leur propre espace memoire. */
#pragma once
#include <stdint.h>

typedef void (*fonction_tache)(void *argument);

void     tache_init(void);                       /* kmain devient la tache 0 */
int      tache_creer(const char *nom, fonction_tache f, void *argument);
struct processus_info;
int      tache_creer_utilisateur(const char *nom, uint32_t *repertoire,
                                 uint32_t entree, uint32_t pile_utilisateur,
                                 struct processus_info *proc);
struct processus_info *tache_processus(void);     /* 0 pour une tache noyau */
void     tache_fpu_init(void);                    /* active FPU/SSE pour les programmes */

struct registres;
struct chargement;
int      tache_fork(struct registres *r);
void     tache_remplacer(const char *nom, struct chargement *c, struct registres *r);
int      tache_attendre_enfant(int pid, int *code, int sans_attente);
uint32_t tache_parent(void);
uint32_t *tache_repertoire_de(uint32_t id);
uint32_t tache_prochain_id(void);
struct processus_info *tache_processus_de(uint32_t id);
void     tache_reveiller(uint32_t id);
int      tache_est_enfant(uint32_t id);
typedef void (*visite_processus)(uint32_t id, struct processus_info *p, void *ctx);
void     tache_pour_chaque_processus(visite_processus f, void *ctx);
void     tache_ceder(void);                      /* laisser la main aux autres */
void     tache_dormir(uint32_t millisecondes);
void     tache_sortir(void);                     /* terminer la tache en cours */
void     tache_terminer_courante(int code);      /* depuis une interruption */
int      tache_existe(uint32_t id);
void     tache_attendre(uint32_t id);
int      tache_dernier_code(void);
uint32_t tache_id(void);
uint32_t tache_nombre(void);
uint32_t *tache_repertoire(void);
void     tache_lister(void);
