/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - console : ecran texte VGA + port serie COM1 */
#pragma once
#include <stdint.h>

enum couleur {
    NOIR = 0, BLEU = 1, VERT = 2, CYAN = 3, ROUGE = 4, MAGENTA = 5, BRUN = 6,
    GRIS_CLAIR = 7, GRIS = 8, BLEU_CLAIR = 9, VERT_CLAIR = 10, CYAN_CLAIR = 11,
    ROUGE_CLAIR = 12, ROSE = 13, JAUNE = 14, BLANC = 15
};

void console_init(int deja_graphique);   /* 1 : le chargeur a deja allume l'ecran graphique */
void console_rester_texte(void);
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
int  console_glyphes(const char *utf8, uint16_t *sortie, int max);   /* glyphes de la police de l'ecran */
void console_lire_ligne(int y, char *sortie);  /* 80 glyphes + 0 */
uint8_t console_couleur_a(int x, int y);
int  console_largeur(void);                    /* 80 ou 128 colonnes */
uint16_t console_case(int x, int y);           /* le glyphe d'une case */
/* Mode graphique : l'ecran prepare par le chargeur (framebuffer Multiboot) */
struct multiboot_info;
struct console_ecran {
    uint32_t phys, largeur, hauteur, pas;      /* pas : octets par ligne de pixels */
    uint8_t rouge, vert, bleu;                 /* position de chaque couleur dans un pixel de 32 bits */
};
int  console_graphique(const struct multiboot_info *mbi, char *raison);   /* 0 : reste en texte (raison) */
void console_rafraichir(void);                 /* dessine ce qui a change */
void console_tache_prete(void);                /* la tache "ecran" dessine desormais */
void console_panique(void);                    /* dessiner tout de suite, meme sans taches */
void console_mode_kd(int mode);                /* KDSETMODE : 1 = un programme dessine lui-meme */
int  console_mode_kd_lire(void);
const struct console_ecran *console_fb(void);  /* /dev/fb0 ; 0 en mode texte */
volatile uint8_t *console_fb_memoire(void);
uint32_t console_pixel(int x, int y);          /* un pixel de l'ecran, 0xRRGGBB */
const uint8_t *console_police(uint16_t glyphe);   /* 16 octets */
uint32_t console_palette(int i);
