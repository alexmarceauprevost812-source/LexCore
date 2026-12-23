/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - processus : programmes ELF 32 bits lus sur le disque */
#pragma once
#define CARTES_MAX 256                  /* fichiers mappes notes par processus (Wine en charge beaucoup) */
#include <stdint.h>
#include "fichiers.h"
#include "descripteurs.h"
#include "identite.h"
#include "enclos.h"
#include "signaux.h"

/* Ce que le noyau retient pour chaque processus */
/* Limites par processus (setrlimit / prlimit), memes numeros que Linux.
 * "douce" : ce qui est applique ; "dure" : plafond que la douce ne peut depasser.
 * Heritees au fork, gardees par execve, comme Linux. */
#define RLIMIT_CPU     0                /* secondes de processeur : SIGXCPU, puis SIGKILL a la dure */
#define RLIMIT_DATA    2                /* taille du tas (brk) */
#define RLIMIT_STACK   3
#define RLIMIT_CORE    4
#define RLIMIT_NOFILE  7                /* descripteurs ouverts : EMFILE au-dela */
#define RLIMIT_MEMLOCK 8
#define RLIMIT_AS      9                /* espace d'adresses : mmap et brk rendent ENOMEM au-dela */
#define LIMITES        16
#define LIMITE_INFINIE 0xFFFFFFFFFFFFFFFFull
struct limite { uint64_t douce, dure; };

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
    struct limite limites[LIMITES];     /* setrlimit / prlimit */
    uint32_t tics_cpu;                  /* processeur use par tous ses threads (tics de 10 ms) : RLIMIT_CPU */
    struct identite id;                 /* utilisateur et groupes (0 = root au depart) */
    struct enclos enclos;               /* dossiers permis (nb = 0 : tout le disque) */
    char exe_windows[ENCLOS_CHEMIN];    /* le .exe lance par le Portail ("" sinon) : wineserver le voit */
};

/* Valeurs de depart des limites (le premier processus ; les autres en heritent) */
void processus_limites_defaut(struct processus_info *p);

/* Resultat du chargement d'un ELF dans un espace memoire neuf */
/* Ce que le noyau lit d'une ligne "#!interpreteur argument" (comme Linux) */
#define SCRIPT_LIGNE 256

struct chargement {
    uint32_t *repertoire;
    uint32_t entree, pile, brk;
    uint32_t mmap_bas;                  /* sous l'interpreteur s'il y en a un (0 = tout en haut) */
    uint8_t  monde;                     /* le Portail a choisi : Linux ou Windows */
    uint32_t ligne_commande;
    const char *exe;                    /* programme vraiment charge (/proc/self/exe) : wine pour un .exe */
    int vers_wine;                      /* root lance un .exe : le processus devient l'utilisateur wine */
    char interprete[SCRIPT_LIGNE];      /* un script #! : son interpreteur (exe pointe ici) */
    char exe_windows[ENCLOS_CHEMIN];    /* le vrai chemin du .exe, permis dans l'enclos de Wine */
};

/* L'utilisateur a part du monde Windows : Wine ne tourne jamais en root */
#define WINE_UID    1000
#define WINE_GID    1000
#define WINE_MAISON "/home/wine"
/* Le Portail confie un .exe a Wine : utilisateur wine, et l'enclos du monde Windows */
void processus_entrer_monde_windows(struct processus_info *p, const struct chargement *c);
/* Apres un chargement : un programme Windows montre son .exe a wineserver, et un
 * wineserver qui demarre recoit le .exe des programmes Windows deja la. */
void processus_wine_partager(struct processus_info *p);

/* Codes d'erreur (negatifs) :
 *   -1 introuvable  -2 format inconnu  -3 adresses interdites  -4 memoire
 *   -5 fonction Windows pas encore recreee par LexCore  -6 interpreteur ELF introuvable
 *   -7 programme trop gros  -8 c'est un dossier  -9 pas le droit de l'executer (bit x)
 *   -10 chemin de .exe trop long pour l'enclos  -11 trop d'arguments  -12 trop de scripts imbriques */
int  processus_charger(const char *chemin, char *const argv[], char *const envp[],
                       struct chargement *res);
void processus_reinitialiser_memoire(struct processus_info *proc, const struct chargement *c);

/* Lance un nouveau processus ; argv peut etre 0. Renvoie son identifiant. */
int processus_lancer(const char *chemin, char *const argv[]);
extern int portail_mode_natif;   /* 1 : les .exe vont au chargeur de LexCore plutot qu'a Wine */
int processus_preparer_pages(uint32_t *rep, uint32_t debut, uint32_t fin);
const char *processus_erreur(int code);
const struct carte *processus_carte(const struct processus_info *p, uint32_t adresse);
