/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - console : ecran texte VGA + port serie COM1 */
#pragma once
#include <stdint.h>

enum couleur {
    NOIR = 0, BLEU = 1, VERT = 2, CYAN = 3, ROUGE = 4, MAGENTA = 5, BRUN = 6,
    GRIS_CLAIR = 7, GRIS = 8, BLEU_CLAIR = 9, VERT_CLAIR = 10, CYAN_CLAIR = 11,
    ROUGE_CLAIR = 12, ROSE = 13, JAUNE = 14, BLANC = 15
};

void console_init(void);
void console_couleur(enum couleur texte, enum couleur fond);
void console_effacer(void);
void console_ecrire_a(int x, int y, const char *s, enum couleur texte, enum couleur fond);
void kputc(char c);
void kputs(const char *s);
void kprintf(const char *fmt, ...);
