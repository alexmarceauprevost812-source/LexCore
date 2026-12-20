/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - heure reelle (horloge CMOS du PC) */
#pragma once
#include <stdint.h>

void     temps_init(void);       /* lit l'horloge CMOS une fois au demarrage */
uint8_t  temps_cmos_seconde(void);   /* la seconde de l'horloge CMOS (un temoin independant) */
void     temps_cmos_local(void);   /* option cmos=local : le CMOS donne l'heure locale */
uint32_t temps_unix(void);       /* secondes depuis le 1er janvier 1970 (UTC) */
uint64_t temps_ns(void);         /* nanosecondes depuis le demarrage (CLOCK_MONOTONIC) */
uint64_t temps_reel_ns(void);    /* nanosecondes depuis 1970 (CLOCK_REALTIME) */
uint64_t temps_reel_vers_ns(uint64_t reel);   /* heure reelle -> temps depuis le demarrage */
/* Couper des nanosecondes en secondes + reste, sans division 64 bits */
void     temps_decouper(uint64_t ns, uint32_t *sec, uint32_t *reste);
