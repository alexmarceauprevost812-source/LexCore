/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - signaux POSIX (SIGINT, SIGTERM, SIGCHLD, SIGPIPE...), comme Linux i386
 * Un signal est mis "en attente" dans le processus vise ; il est livre juste avant
 * le retour du processus dans l'anneau 3 : soit son gestionnaire est appele
 * (avec un cadre de pile identique a celui de Linux), soit l'action par defaut
 * s'applique (ignorer ou terminer le processus). */
#pragma once
#include <stdint.h>

#define NSIG        64
#define SIGHUP      1
#define SIGINT      2
#define SIGQUIT     3
#define SIGILL      4
#define SIGTRAP     5
#define SIGABRT     6
#define SIGFPE      8
#define SIGKILL     9
#define SIGSEGV     11
#define SIGPIPE     13
#define SIGTERM     15
#define SIGCHLD     17
#define SIGSTOP     19

/* Code de sortie d'un processus tue par un signal : 0x100 | numero du signal */
#define TUE_PAR(sig)  (0x100 | (sig))

struct action_signal {
    uint32_t gestionnaire;              /* 0 = defaut, 1 = ignorer, sinon adresse */
    uint32_t drapeaux;                  /* SA_SIGINFO, SA_RESTART, SA_RESTORER... */
    uint32_t restaurateur;              /* code qui appelle sigreturn (fourni par glibc) */
    uint64_t masque;                    /* signaux bloques pendant le gestionnaire */
};

/* Propre a CHAQUE thread (comme sous Linux) : les signaux qu'il bloque */
struct masque_thread {
    uint64_t bloques;                   /* sigprocmask / pthread_sigmask */
    uint64_t masque_sauve;              /* sigsuspend : masque a remettre apres */
    int suspendu;
    uint64_t attente;                   /* signaux pour CE thread (tkill, tgkill, fautes) */
    uint32_t alt_sp, alt_taille, alt_drapeaux;   /* sigaltstack : pile de secours du thread */
};
struct masque_thread *tache_masque(void);    /* celui du thread en cours (tache.c) */

/* Commun a tout le processus : gestionnaires et signaux en attente */
struct signaux {
    uint64_t attente;                   /* signaux recus, pas encore livres */
    struct action_signal actions[NSIG + 1];
};

struct registres;
struct processus_info;

/* Envoie un signal : a un processus (pid > 0), a un groupe (pid < 0). 0 ou -3 (ESRCH). */
int  signal_envoyer(int pid, int sig);
int  signal_envoyer_groupe(uint32_t pgid, int sig);
int  signal_envoyer_groupe_verifie(uint32_t pgid, int sig);   /* kill() : EPERM si aucun permis */
int  signal_permis(const struct processus_info *cible);       /* l'appelant peut-il le signaler ? */
void signal_envoyer_a(struct processus_info *p, uint32_t id, int sig);
/* tkill / tgkill : un signal pour un seul thread (0 ou -ESRCH) */
int signal_envoyer_thread(uint32_t tid, int sig);
int32_t sys_sigaltstack(uint32_t nouvelle, uint32_t ancienne, uint32_t esp_utilisateur);

/* Un signal attend et doit interrompre un appel bloquant (read, wait, sleep...) */
int  signal_interrompt(void);

/* Faute du programme (exception) : 1 si un gestionnaire va la traiter */
int  signal_faute(int sig);

/* Appelee juste avant de revenir a un programme : livre les signaux en attente */
uint32_t signaux_livrer(uint32_t esp);

/* Appels systeme */
int32_t sys_rt_sigaction(int sig, uint32_t action, uint32_t ancienne, uint32_t taille);
int32_t sys_rt_sigprocmask(int comment, uint32_t masque, uint32_t ancien, uint32_t taille);
int32_t sys_rt_sigpending(uint32_t masque, uint32_t taille);
int32_t sys_rt_sigsuspend(uint32_t masque, uint32_t taille);
int32_t sys_pause(void);
uint32_t sys_sigreturn(struct registres *r, int rt);

/* execve : les gestionnaires redeviennent "par defaut" (les ignores restent ignores) */
void signaux_execve(struct signaux *s);
