/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - processus : programmes ELF 32 bits lus sur le disque */
#pragma once
#define CARTES_MAX 256                  /* fichiers mappes notes par processus (Wine en charge beaucoup) */
#include <stdint.h>
#include "fichiers.h"
#include "descripteurs.h"
#include "signaux.h"

/* Ce que le noyau retient pour chaque processus */
struct processus_info {
    uint32_t brk_debut, brk_actuel;     /* tas du programme (appel brk) */
    uint32_t mmap_bas;                  /* les zones mmap descendent a partir d'ici */
    uint32_t refs;                      /* taches (threads) qui partagent ce processus */
    uint32_t vivants;                   /* threads encore en vie */
    int en_sortie, code_sortie;         /* exit_group en cours : le code du processus */
    struct objet *fds[FD_MAX];          /* descripteurs ouverts (0 = libre) */
    uint8_t fermer_exec[FD_MAX];        /* FD_CLOEXEC : ferme par execve */
    char cwd[256];                      /* dossier courant (chemin complet) */
    uint32_t pgid, sid;                 /* groupe de processus et session (Ctrl+C, shells) */
    uint8_t  monde;                     /* MONDE_LINUX ou MONDE_WINDOWS (portail.h) */
    uint32_t ligne_commande;            /* Windows : GetCommandLineA */
    struct signaux signaux;
    /* setitimer : [0] ITIMER_REAL (tic d'echeance), [1] VIRTUAL et [2] PROF (tics restants) */
    struct minuterie { uint32_t valeur, intervalle; } minuteries[3];
    uint16_t masque_creation;           /* umask (022 au depart) */
    char exe[256];                      /* chemin du programme : /proc/self/exe */
    struct carte { uint32_t debut, fin, inode, decalage; } cartes[CARTES_MAX];   /* fichiers mappes (mmap) */
    uint32_t nb_cartes;                 /* total ecrit ; les CARTES_MAX dernieres sont gardees */
};

/* Resultat du chargement d'un ELF dans un espace memoire neuf */
struct chargement {
    uint32_t *repertoire;
    uint32_t entree, pile, brk;
    uint32_t mmap_bas;                  /* sous l'interpreteur s'il y en a un (0 = tout en haut) */
    uint8_t  monde;                     /* le Portail a choisi : Linux ou Windows */
    uint32_t ligne_commande;
    const char *exe;                    /* programme vraiment charge (/proc/self/exe) : wine pour un .exe */
};

/* Codes d'erreur (negatifs) :
 *   -1 introuvable  -2 format inconnu  -3 adresses interdites  -4 memoire
 *   -5 fonction Windows pas encore recreee par LexCore  -6 interpreteur ELF introuvable
 *   -7 programme trop gros  -8 c'est un dossier */
int  processus_charger(const char *chemin, char *const argv[], char *const envp[],
                       struct chargement *res);
void processus_reinitialiser_memoire(struct processus_info *proc, const struct chargement *c);

/* Lance un nouveau processus ; argv peut etre 0. Renvoie son identifiant. */
int processus_lancer(const char *chemin, char *const argv[]);
extern int portail_mode_natif;   /* 1 : les .exe vont au chargeur de LexCore plutot qu'a Wine */
int processus_preparer_pages(uint32_t *rep, uint32_t debut, uint32_t fin);
const char *processus_erreur(int code);
const struct carte *processus_carte(const struct processus_info *p, uint32_t adresse);
