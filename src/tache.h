/* SPDX-License-Identifier: GPL-3.0-or-later */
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
int      tache_fork_pile(struct registres *r, uint32_t pile, int vfork);   /* clone sans CLONE_THREAD */
void     tache_attendre_vfork(uint32_t id);
void     tache_remplacer(const char *nom, struct chargement *c, struct registres *r);
int      tache_attendre_enfant(int pid, int *code, int sans_attente);
uint32_t tache_parent(void);
uint32_t *tache_repertoire_de(uint32_t id);
uint32_t tache_prochain_id(void);
uint32_t tache_tgid_de(uint32_t id);            /* processus d'un thread, 0 s'il n'existe pas */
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
uint32_t tache_id(void);                         /* numero du thread (gettid) */
uint32_t tache_tgid(void);                       /* numero du processus (getpid) */
const char *tache_nom(void);                     /* nom du thread en cours (prctl PR_GET_NAME) */
void tache_nommer(const char *nom);              /* prctl PR_SET_NAME, 15 caracteres au plus */
void     tache_terminer_thread(int code);        /* exit : ce thread seulement */
int      tache_doit_mourir(void);                /* un autre thread a fait exit_group */
#define TACHE_TENUS 8
void   **tache_tenus(void);                      /* objets gardes en vie pendant l'appel systeme */
int      tache_peut_dormir(void);                /* attendre le disque ici est-il permis ? */
void     tache_effacer_tid(uint32_t adresse);    /* set_tid_address */
void     tache_tls_definir(int i, uint32_t base, uint32_t limite, int utilise);
int      tache_tls_libre(void);           /* premiere entree TLS libre, -1 sinon */
uint32_t tache_dernier_appel(void);
struct masque_thread *tache_masque_de(uint32_t id);   /* 0 si ce thread n'existe pas */
void tache_reveiller_thread(uint32_t id);
void     tache_reveiller_vite(uint32_t id);     /* depuis une interruption : elle reprend tout de suite */
int      tache_reordonner(void);                /* une interruption l'a demande ? (et on oublie la demande) */
void     tache_noter_appel(uint32_t numero);
void     tache_reveiller_processus(struct processus_info *p);
int      tache_creer_thread(struct registres *r, uint32_t pile, int tls_index, uint32_t tls_base,
                            uint32_t tls_limite, uint32_t parent_tid, uint32_t enfant_tid, uint32_t effacer);
#define FUTEX_TOUJOURS 0xFFFFFFFFu
int      tache_futex_attendre(uint32_t adresse, uint32_t attendu, uint32_t ms, uint32_t bitset);
int      tache_futex_reveiller(uint32_t adresse, int combien, uint32_t bitset);
int      tache_futex_deplacer(uint32_t adresse, int combien, uint32_t adresse2, int deplacer);
uint32_t tache_nombre(void);
void     tache_temps_processeur(uint32_t *utilisateur, uint32_t *noyau, uint32_t *inactif);   /* en tics */
void     tache_tic(struct registres *r);       /* a chaque tic : minuteries des processus */
uint32_t *tache_repertoire(void);
void     tache_lister(void);
/* Attendre une entree/sortie : prendre la generation AVANT de verifier, puis attendre
 * avec elle ; tache_es_signaler (ecriture, lecture, fermeture...) reveille tout de suite. */
uint32_t tache_es_generation(void);
void     tache_attendre_es(uint32_t generation, const void *cle, uint32_t ms);
void     tache_es_signaler(const void *cle);   /* 0 = reveiller tout le monde */
