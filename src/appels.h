/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - appels systeme (int $0x80)
 * Les numeros et la convention sont ceux de Linux i386 :
 *   eax = numero, ebx/ecx/edx/esi/edi = arguments, resultat dans eax,
 *   erreur = -errno. C'est le premier pas de la compatibilite Linux. */
#pragma once
#include <stdint.h>
#include "interruptions.h"

uint32_t appel_systeme(struct registres *r);

/* Utilises par le monde Windows (portail.c) */
int     appels_memoire_ok(uint32_t adresse, uint32_t taille);
int32_t appels_ecrire(int fd, uint32_t tampon, uint32_t taille);
void appels_lacher_tenus(void);   /* fin d'un appel : lacher les objets tenus */
