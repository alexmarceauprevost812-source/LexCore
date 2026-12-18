/* LexCore - processus : programmes ELF 32 bits lus sur le disque */
#pragma once
#include <stdint.h>
#include "fichiers.h"

#define FD_MAX 16

struct fd_ouvert {
    int utilise;
    int drapeaux;                       /* O_RDONLY / O_WRONLY / O_RDWR, O_APPEND */
    struct fichier_info fichier;
    uint32_t position;
};

/* Ce que le noyau retient pour chaque processus */
struct processus_info {
    uint32_t brk_debut, brk_actuel;     /* tas du programme (appel brk) */
    uint32_t mmap_bas;                  /* les zones mmap descendent a partir d'ici */
    uint32_t tls_base, tls_limite;      /* segment %gs du programme (set_thread_area) */
    struct fd_ouvert fds[FD_MAX];       /* 0, 1, 2 = console ; 3+ = fichiers */
};

/* Resultat du chargement d'un ELF dans un espace memoire neuf */
struct chargement {
    uint32_t *repertoire;
    uint32_t entree, pile, brk;
};

/* Codes d'erreur (negatifs) :
 *   -1 introuvable  -2 pas un ELF i386 executable  -3 adresses interdites  -4 memoire */
int  processus_charger(const char *chemin, char *const argv[], char *const envp[],
                       struct chargement *res);
void processus_reinitialiser_memoire(struct processus_info *proc, uint32_t brk);

/* Lance un nouveau processus ; argv peut etre 0. Renvoie son identifiant. */
int processus_lancer(const char *chemin, char *const argv[]);
int processus_preparer_pages(uint32_t *rep, uint32_t debut, uint32_t fin);
const char *processus_erreur(int code);
