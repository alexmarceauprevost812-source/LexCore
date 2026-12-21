/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - pseudo-terminaux : /dev/ptmx (le maitre) et /dev/pts/N (l'esclave)
 * Le maitre est tenu par un emulateur de terminal (xterm), l'esclave par le shell. */
#pragma once
#include <stdint.h>
#include "descripteurs.h"

#define PTY_MAX 32

/* Ouvrir : un nouveau pseudo-terminal (maitre), ou l'esclave numero n.
 * Rendent l'objet, ou 0 et *erreur (-ENOMEM, -ENOSPC, -ENOENT, -EIO si verrouille). */
struct objet *pty_ouvrir_maitre(int drapeaux, int *erreur);
struct objet *pty_ouvrir_esclave(uint32_t n, int drapeaux, int *erreur);

int  pty_existe(uint32_t n);
/* "/dev/pts/N" -> N, sinon -1 */
int  pty_numero_chemin(const char *chemin);
/* Le terminal de controle de la session sid (pour /dev/tty), -1 s'il n'y en a pas */
int  pty_de_session(uint32_t sid);
/* st_rdev de l'objet : 5:2 pour le maitre, 136:N pour l'esclave */
uint32_t pty_numero_periph(struct objet *o);

int      pty_lire(struct objet *o, uint8_t *tampon, uint32_t taille);
int      pty_ecrire(struct objet *o, const uint8_t *tampon, uint32_t taille);
int      pty_ioctl(struct objet *o, uint32_t commande, uint32_t arg);
uint16_t pty_etat(struct objet *o);
uint32_t pty_evenements(struct objet *o, int sortie);
void     pty_fermer(struct objet *o);          /* dernier close d'un bout */
