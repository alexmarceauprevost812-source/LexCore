/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - journal des appels systeme (commande « trace » de lexsh) */
#pragma once
#include <stdint.h>

enum { JOURNAL_NON = 0, JOURNAL_MANQUES = 1, JOURNAL_TOUT = 2 };
extern int journal_niveau;

const char *journal_nom_appel(uint32_t numero);           /* 0 si inconnu */
void journal_inconnu(uint32_t numero);                    /* appel que LexCore ne connait pas */
void journal_manque(const char *quoi);                    /* option ou cas pas encore pris en charge */
void journal_manque_nombre(const char *quoi, uint32_t n);  /* idem, avec le numero de l'option */
void journal_appel(uint32_t numero, uint32_t a, uint32_t b, uint32_t c, int32_t resultat);
