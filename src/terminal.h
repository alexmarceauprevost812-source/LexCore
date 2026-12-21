/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - terminal (tty) : la "discipline de ligne" de Linux pour la console
 * - mode ligne (ICANON) : edition avec Retour arriere, Ctrl+U, Ctrl+W, Ctrl+D
 * - mode brut : les touches arrivent une a une (editeurs, shell avec historique)
 * - Ctrl+C / Ctrl+\ envoient SIGINT / SIGQUIT au groupe de processus au premier plan
 * Les reglages se lisent et s'ecrivent avec ioctl(TCGETS / TCSETS), comme sous Linux. */
#pragma once
#include <stdint.h>

void terminal_recevoir(char c);                  /* une touche arrive (interruption) */
int  terminal_lire(char *tampon, uint32_t taille, int sans_attente);
int  terminal_ioctl(uint32_t commande, uint32_t arg);
int  terminal_lecture_prete(void);    /* pour poll() */
uint32_t terminal_evenements(void);   /* compteur de changements (epoll EPOLLET) */
void terminal_reinitialiser(uint32_t premier_plan);   /* reglages par defaut, nouveau groupe */
int  terminal_clavier_coupe(void);         /* KDSKBMODE K_OFF/K_RAW : la console ne lit plus le clavier */
