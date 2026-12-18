/* LexCore - processus : programmes ELF 32 bits lus sur le disque */
#pragma once
#include <stdint.h>
#include "fichiers.h"
#include "descripteurs.h"
#include "signaux.h"

/* Ce que le noyau retient pour chaque processus */
struct processus_info {
    uint32_t brk_debut, brk_actuel;     /* tas du programme (appel brk) */
    uint32_t mmap_bas;                  /* les zones mmap descendent a partir d'ici */
    uint32_t tls_base, tls_limite;      /* segment %gs du programme (set_thread_area) */
    struct objet *fds[FD_MAX];          /* descripteurs ouverts (0 = libre) */
    uint8_t fermer_exec[FD_MAX];        /* FD_CLOEXEC : ferme par execve */
    char cwd[256];                      /* dossier courant (chemin complet) */
    uint32_t pgid, sid;                 /* groupe de processus et session (Ctrl+C, shells) */
    uint32_t dernier_appel;             /* numero de l'appel systeme en cours (SA_RESTART) */
    uint8_t  monde;                     /* MONDE_LINUX ou MONDE_WINDOWS (portail.h) */
    uint32_t ligne_commande;            /* Windows : GetCommandLineA */
    struct signaux signaux;
};

/* Resultat du chargement d'un ELF dans un espace memoire neuf */
struct chargement {
    uint32_t *repertoire;
    uint32_t entree, pile, brk;
    uint32_t mmap_bas;                  /* sous l'interpreteur s'il y en a un (0 = tout en haut) */
    uint8_t  monde;                     /* le Portail a choisi : Linux ou Windows */
    uint32_t ligne_commande;
};

/* Codes d'erreur (negatifs) :
 *   -1 introuvable  -2 format inconnu  -3 adresses interdites  -4 memoire
 *   -5 fonction Windows pas encore recreee par LexCore  -6 interpreteur ELF introuvable */
int  processus_charger(const char *chemin, char *const argv[], char *const envp[],
                       struct chargement *res);
void processus_reinitialiser_memoire(struct processus_info *proc, const struct chargement *c);

/* Lance un nouveau processus ; argv peut etre 0. Renvoie son identifiant. */
int processus_lancer(const char *chemin, char *const argv[]);
int processus_preparer_pages(uint32_t *rep, uint32_t debut, uint32_t fin);
const char *processus_erreur(int code);
