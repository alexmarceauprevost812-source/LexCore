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
/* Barre d'etat : la ligne du haut, reservee (jamais envoyee au port serie) */
void console_barre(int active);
int  console_barre_active(void);
void console_barre_texte(const char *gauche, const char *droite);   /* UTF-8 */
int  console_lignes(void);                     /* lignes pour les programmes (24 ou 25) */
int  console_glyphes(const char *utf8, char *sortie, int max);
void console_lire_ligne(int y, char *sortie);  /* 80 glyphes + 0 */
uint8_t console_couleur_a(int x, int y);
