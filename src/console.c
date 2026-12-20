/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - console : tout ce qui est ecrit va a l'ecran VGA ET au port serie.
 * Le port serie permet de tester le noyau sans ecran (QEMU -serial stdio). */
#include <stdarg.h>
#include "console.h"
#include "io.h"
#include "entree.h"

#define LARGEUR 80
#define HAUTEUR 25
#define COM1    0x3F8

static volatile uint16_t *const vga = (uint16_t *)0xC00B8000;   /* ecran VGA, par la carte directe */
static int col, lig;
static int haut;                   /* 1 : la ligne 0 est la barre d'etat, reservee */
static uint8_t attr = GRIS_CLAIR | (NOIR << 4);

static void serie_init(void) {
    outb(COM1 + 1, 0x00);  /* pas d'interruptions */
    outb(COM1 + 3, 0x80);  /* DLAB */
    outb(COM1 + 0, 0x01);  /* 115200 bauds */
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x03);  /* 8 bits, sans parite, 1 stop */
    outb(COM1 + 2, 0xC7);  /* FIFO */
    outb(COM1 + 4, 0x0B);
}

static void serie_putc(char c) {
    if (c == '\n') serie_putc('\r');
    for (int i = 0; i < 100000 && !(inb(COM1 + 5) & 0x20); i++) { }
    outb(COM1, (uint8_t)c);
}

static void curseur_maj(void) {
    int c = col < LARGEUR ? col : LARGEUR - 1;
    uint16_t pos = (uint16_t)(lig * LARGEUR + c);
    outb(0x3D4, 14); outb(0x3D5, (uint8_t)(pos >> 8));
    outb(0x3D4, 15); outb(0x3D5, (uint8_t)pos);
}

static uint16_t vide(void) { return (uint16_t)(' ' | attr << 8); }

/* Fait monter (n > 0) ou descendre (n < 0) les lignes haut..bas */
static void decaler(int haut, int bas, int n) {
    if (n > 0) {
        for (int y = haut; y <= bas; y++)
            for (int x = 0; x < LARGEUR; x++)
                vga[y * LARGEUR + x] = y + n <= bas ? vga[(y + n) * LARGEUR + x] : vide();
    } else if (n < 0) {
        for (int y = bas; y >= haut; y--)
            for (int x = 0; x < LARGEUR; x++)
                vga[y * LARGEUR + x] = y + n >= haut ? vga[(y + n) * LARGEUR + x] : vide();
    }
}

static void defiler(void) {
    decaler(haut, HAUTEUR - 1, 1);
    lig = HAUTEUR - 1;
}

/* ---------- Sequences d'echappement ANSI (comme un terminal xterm / Linux) ----------
 * Couleurs, deplacements du curseur, effacements : ce dont ont besoin vi,
 * less, l'edition de ligne du shell... Le port serie les recoit telles quelles. */
static uint8_t ansi_texte = GRIS_CLAIR, ansi_fond = NOIR;
static int ansi_gras, ansi_inverse;
static int etat;                                   /* 0 normal, 1 apres ESC, 2 dans ESC [ */
static int params[8], nparams, prive;
static int sauve_col, sauve_lig;
static const uint8_t vers_vga[8] = { NOIR, ROUGE, VERT, BRUN, BLEU, MAGENTA, CYAN, GRIS_CLAIR };

static void ansi_attr(void) {
    uint8_t t = (uint8_t)(ansi_texte | (ansi_gras ? 8 : 0)), f = ansi_fond;
    if (ansi_inverse) { uint8_t x = t; t = f; f = x & 7; }
    attr = (uint8_t)(t | f << 4);
}

static int param(int i, int defaut) { return i < nparams && params[i] ? params[i] : defaut; }

static void borner(void) {
    if (col < 0) col = 0;
    if (col > LARGEUR - 1) col = LARGEUR - 1;
    if (lig < haut) lig = haut;
    if (lig > HAUTEUR - 1) lig = HAUTEUR - 1;
}

static void effacer_zone(int debut, int fin) {
    for (int i = debut; i < fin; i++) vga[i] = vide();
}

static void repondre(const char *s) { while (*s) entree_ajouter(*s++); }

static void executer_csi(char final) {
    int n = param(0, 1);
    if (col >= LARGEUR) col = LARGEUR - 1;
    switch (final) {
    case 'A': lig -= n; borner(); break;
    case 'B': case 'e': lig += n; borner(); break;
    case 'C': case 'a': col += n; borner(); break;
    case 'D': col -= n; borner(); break;
    case 'E': lig += n; col = 0; borner(); break;
    case 'F': lig -= n; col = 0; borner(); break;
    case 'G': case '`': col = n - 1; borner(); break;
    case 'd': lig = n - 1 + haut; borner(); break;
    case 'H': case 'f': lig = param(0, 1) - 1 + haut; col = param(1, 1) - 1; borner(); break;
    case 'J': {
        int ici = lig * LARGEUR + col, m = nparams ? params[0] : 0;
        if (m == 0) effacer_zone(ici, LARGEUR * HAUTEUR);
        else if (m == 1) effacer_zone(haut * LARGEUR, ici + 1);
        else effacer_zone(haut * LARGEUR, LARGEUR * HAUTEUR);
        break;
    }
    case 'K': {
        int debut = lig * LARGEUR, m = nparams ? params[0] : 0;
        if (m == 0) effacer_zone(debut + col, debut + LARGEUR);
        else if (m == 1) effacer_zone(debut, debut + col + 1);
        else effacer_zone(debut, debut + LARGEUR);
        break;
    }
    case 'L': decaler(lig, HAUTEUR - 1, -n); break;          /* inserer des lignes */
    case 'M': decaler(lig, HAUTEUR - 1, n); break;           /* supprimer des lignes */
    case 'S': decaler(haut, HAUTEUR - 1, n); break;
    case 'T': decaler(haut, HAUTEUR - 1, -n); break;
    case 'P': {                                              /* supprimer des caracteres */
        volatile uint16_t *l = vga + lig * LARGEUR;
        for (int x = col; x < LARGEUR; x++) l[x] = x + n < LARGEUR ? l[x + n] : vide();
        break;
    }
    case '@': {                                              /* inserer des espaces */
        volatile uint16_t *l = vga + lig * LARGEUR;
        for (int x = LARGEUR - 1; x >= col; x--) l[x] = x - n >= col ? l[x - n] : vide();
        break;
    }
    case 'X': effacer_zone(lig * LARGEUR + col, lig * LARGEUR + (col + n < LARGEUR ? col + n : LARGEUR)); break;
    case 'm':
        if (nparams == 0) nparams = 1, params[0] = 0;
        for (int i = 0; i < nparams; i++) {
            int p = params[i];
            if (p == 0) { ansi_texte = GRIS_CLAIR; ansi_fond = NOIR; ansi_gras = ansi_inverse = 0; }
            else if (p == 1) ansi_gras = 1;
            else if (p == 22) ansi_gras = 0;
            else if (p == 7) ansi_inverse = 1;
            else if (p == 27) ansi_inverse = 0;
            else if (p >= 30 && p <= 37) ansi_texte = vers_vga[p - 30];
            else if (p == 39) ansi_texte = GRIS_CLAIR;
            else if (p >= 40 && p <= 47) ansi_fond = vers_vga[p - 40];
            else if (p == 49) ansi_fond = NOIR;
            else if (p >= 90 && p <= 97) ansi_texte = (uint8_t)(vers_vga[p - 90] | 8);
        }
        ansi_attr();
        break;
    case 's': sauve_col = col; sauve_lig = lig; break;
    case 'u': col = sauve_col; lig = sauve_lig; break;
    case 'n':
        if (params[0] == 6) {                                /* ou est le curseur ? */
            char r[16]; int i = 0, v;
            r[i++] = 27; r[i++] = '[';
            v = lig + 1 - haut; if (v >= 10) r[i++] = (char)('0' + v / 10); r[i++] = (char)('0' + v % 10);
            r[i++] = ';';
            v = col + 1; if (v >= 10) r[i++] = (char)('0' + v / 10); r[i++] = (char)('0' + v % 10);
            r[i++] = 'R'; r[i] = 0;
            repondre(r);
        } else if (params[0] == 5) repondre("\033[0n");
        break;
    default: break;                                          /* h, l, r, ... : ignores */
    }
}

void console_couleur(enum couleur texte, enum couleur fond) {
    attr = (uint8_t)(texte | (fond << 4));
    if (texte == GRIS_CLAIR && fond == NOIR) ansi_attr();   /* retour aux couleurs des programmes */
}

void console_effacer(void) {
    uint32_t f = irq_couper();
    for (int i = haut * LARGEUR; i < LARGEUR * HAUTEUR; i++) vga[i] = vide();
    col = 0; lig = haut;
    curseur_maj();
    irq_restaurer(f);
}

void console_init(void) {
    serie_init();
    console_effacer();
}

void console_ecrire_a(int x, int y, const char *s, enum couleur texte, enum couleur fond) {
    uint8_t a = (uint8_t)(texte | (fond << 4));
    for (; *s && x < LARGEUR; s++, x++) vga[y * LARGEUR + x] = (uint16_t)((uint8_t)*s | a << 8);
}

/* Unicode -> police de l'ecran VGA (page de code 437).
 * Latin-1 (U+00A0 a U+00FF) : les lettres absentes de la police perdent leur accent. */
static const uint8_t latin1_vga[96] = {
    0xFF,0xAD,0x9B,0x9C,'?', 0x9D,'|', 0x15,'"', 'c', 0xA6,0xAE,0xAA,'-', 'r', '-',
    0xF8,0xF1,0xFD,'3', '\'',0xE6,0x14,0xFA,',', '1', 0xA7,0xAF,0xAC,0xAB,'?', 0xA8,
    'A', 'A', 'A', 'A', 0x8E,0x8F,0x92,0x80,'E', 0x90,'E', 'E', 'I', 'I', 'I', 'I',
    'D', 0xA5,'O', 'O', 'O', 'O', 0x99,'x', 'O', 'U', 'U', 'U', 0x9A,'Y', 'P', 0xE1,
    0x85,0xA0,0x83,'a', 0x84,0x86,0x91,0x87,0x8A,0x82,0x88,0x89,0x8D,0xA1,0x8C,0x8B,
    'd', 0xA4,0x95,0xA2,0x93,'o', 0x94,0xF6,'o', 0x97,0xA3,0x96,0x81,'y', 'p', 0x98,
};

static uint8_t vers_police(uint32_t c) {
    if (c < 0x80) return (uint8_t)c;
    if (c >= 0xA0 && c <= 0xFF) return latin1_vga[c - 0xA0];
    switch (c) {
    case 0x20AC: return 'E';                                 /* euro */
    case 0x2018: case 0x2019: return '\'';
    case 0x201C: case 0x201D: return '"';
    case 0x2013: case 0x2014: return '-';
    case 0x2026: return '.';
    case 0x2022: return 0xF9;
    case 0x2500: case 0x2501: return 0xC4;                   /* cadres */
    case 0x2502: case 0x2503: return 0xB3;
    case 0x250C: return 0xDA; case 0x2510: return 0xBF;
    case 0x2514: return 0xC0; case 0x2518: return 0xD9;
    case 0x251C: return 0xC3; case 0x2524: return 0xB4;
    case 0x252C: return 0xC2; case 0x2534: return 0xC1; case 0x253C: return 0xC5;
    case 0x2550: return 0xCD; case 0x2551: return 0xBA;
    case 0x2588: return 0xDB; case 0x2591: return 0xB0; case 0x2592: return 0xB1; case 0x2593: return 0xB2;
    default: return '?';
    }
}

/* ---------- Barre d'etat (ligne 0) ----------
 * Elle ne va jamais au port serie. Le texte des programmes defile dessous. */
static char barre[LARGEUR + 1];

/* UTF-8 -> glyphes de la police VGA ; rend le nombre de glyphes */
int console_glyphes(const char *s, char *sortie, int max) {
    int n = 0;
    while (*s && n < max) {
        uint8_t u = (uint8_t)*s++;
        uint32_t c = u;
        int reste = u >= 0xF0 ? 3 : u >= 0xE0 ? 2 : u >= 0xC0 ? 1 : 0;
        if (reste) c = u & (0x3F >> reste);
        while (reste-- && ((uint8_t)*s & 0xC0) == 0x80) c = c << 6 | ((uint8_t)*s++ & 0x3F);
        sortie[n++] = (char)vers_police(c);
    }
    sortie[n] = 0;
    return n;
}

static void barre_dessiner(void) {
    uint16_t a = (uint16_t)((BRUN | NOIR << 4) << 8);       /* le BRUN de la VGA : orange */
    for (int x = 0; x < LARGEUR; x++) vga[x] = (uint16_t)((uint8_t)barre[x] | a);
}

void console_barre_texte(const char *gauche, const char *droite) {
    char g[LARGEUR + 1], d[LARGEUR + 1];
    int ng = console_glyphes(gauche, g, LARGEUR - 2), nd = console_glyphes(droite, d, LARGEUR - 2);
    uint32_t f = irq_couper();
    for (int x = 0; x < LARGEUR; x++) barre[x] = ' ';
    for (int i = 0; i < ng; i++) barre[1 + i] = g[i];
    for (int i = 0; i < nd; i++) if (LARGEUR - 1 - nd + i > ng) barre[LARGEUR - 1 - nd + i] = d[i];
    if (haut) barre_dessiner();
    irq_restaurer(f);
}

void console_barre(int active) {
    uint32_t f = irq_couper();
    if (active && !haut) {                     /* tout descend d'une ligne pour faire la place */
        if (lig < HAUTEUR - 1) { decaler(0, HAUTEUR - 1, -1); lig++; }
        haut = 1;
        barre_dessiner();
    } else if (!active && haut) {
        haut = 0;
        for (int x = 0; x < LARGEUR; x++) vga[x] = vide();
    }
    if (lig < haut) lig = haut;
    curseur_maj();
    irq_restaurer(f);
}

int console_barre_active(void) { return haut; }
int console_lignes(void) { return HAUTEUR - haut; }

void console_lire_ligne(int y, char *sortie) {
    for (int x = 0; x < LARGEUR; x++) sortie[x] = (char)(vga[y * LARGEUR + x] & 0xFF);
    sortie[LARGEUR] = 0;
}

uint8_t console_couleur_a(int x, int y) { return (uint8_t)(vga[y * LARGEUR + x] >> 8); }

static uint32_t utf8_car;          /* caractere UTF-8 en cours d'assemblage */
static int utf8_reste;             /* octets de suite attendus */

static void poser(uint8_t glyphe) {
    if (col >= LARGEUR) { col = 0; lig++; if (lig == HAUTEUR) defiler(); }   /* retour a la ligne differe */
    vga[lig * LARGEUR + col] = (uint16_t)(glyphe | attr << 8);
    col++;
}

/* Ecrit un caractere a l'ecran (sans le port serie) */
static void ecran_putc(char c) {
    uint8_t u = (uint8_t)c;
    if (u >= 0x80 && etat == 0) {                            /* UTF-8 */
        if (u < 0xC0) {                                      /* octet de suite */
            if (!utf8_reste) { poser('?'); return; }
            utf8_car = utf8_car << 6 | (u & 0x3F);
            if (--utf8_reste == 0) poser(vers_police(utf8_car));
        } else if (u < 0xE0) { utf8_car = u & 0x1F; utf8_reste = 1; }
        else if (u < 0xF0)   { utf8_car = u & 0x0F; utf8_reste = 2; }
        else                 { utf8_car = u & 0x07; utf8_reste = 3; }
        if (lig >= HAUTEUR) defiler();
        return;
    }
    if (utf8_reste) { utf8_reste = 0; poser('?'); }          /* caractere coupe */
    if (etat == 1) {                                         /* apres ESC */
        etat = 0;
        if (c == '[') { etat = 2; nparams = 0; prive = 0; for (int i = 0; i < 8; i++) params[i] = 0; }
        else if (c == '7') { sauve_col = col; sauve_lig = lig; }
        else if (c == '8') { col = sauve_col; lig = sauve_lig; }
        else if (c == 'M') { if (lig > haut) lig--; else decaler(haut, HAUTEUR - 1, -1); }
        else if (c == 'D') { if (++lig == HAUTEUR) defiler(); }
        else if (c == 'c') { ansi_texte = GRIS_CLAIR; ansi_fond = NOIR; ansi_gras = ansi_inverse = 0; ansi_attr(); console_effacer(); }
        return;
    }
    if (etat == 2) {                                         /* dans ESC [ ... */
        if (c >= '0' && c <= '9') {
            if (nparams == 0) nparams = 1;
            params[nparams - 1] = params[nparams - 1] * 10 + (c - '0');
        } else if (c == ';') {
            if (nparams == 0) nparams = 1;
            if (nparams < 8) nparams++;
        } else if (c == '?' || c == '>' || c == '=') {
            prive = 1;
        } else if (u >= 0x40 && u <= 0x7E) {
            etat = 0;
            if (!prive) executer_csi(c);
        }
        return;
    }
    switch (c) {
    case 27: etat = 1; return;
    case '\n': col = 0; lig++; break;
    case '\r': col = 0; break;
    case '\b': if (col >= LARGEUR) col = LARGEUR - 1; if (col > 0) col--; break;
    case '\t': col = (col + 8) & ~7; if (col > LARGEUR - 1) col = LARGEUR - 1; break;
    case '\a': case 0: case 14: case 15: return;
    default:
        if (u < ' ') return;
        poser(u);
    }
    if (lig >= HAUTEUR) defiler();
}

void kputc(char c) {
    uint32_t f = irq_couper();
    serie_putc(c);
    ecran_putc(c);
    curseur_maj();
    irq_restaurer(f);
}

void kputs(const char *s) {
    uint32_t f = irq_couper();
    while (*s) kputc(*s++);
    irq_restaurer(f);
}

static void ecrire_nombre(uint32_t n, unsigned base, int largeur) {
    char tmp[12];
    int i = 0;
    do { tmp[i++] = "0123456789ABCDEF"[n % base]; n /= base; } while (n);
    while (i < largeur) tmp[i++] = '0';
    while (i) kputc(tmp[--i]);
}

/* printf minimal : %s %c %d %u %x %08x %% */
void kprintf(const char *fmt, ...) {
    uint32_t f = irq_couper();                 /* une ligne n'est jamais coupee par une autre tache */
    va_list ap;
    va_start(ap, fmt);
    for (; *fmt; fmt++) {
        if (*fmt != '%') { kputc(*fmt); continue; }
        fmt++;
        int largeur = 0;
        while (*fmt >= '0' && *fmt <= '9') largeur = largeur * 10 + (*fmt++ - '0');
        switch (*fmt) {
        case 's': { const char *s = va_arg(ap, const char *); kputs(s ? s : "(nul)"); break; }
        case 'c': kputc((char)va_arg(ap, int)); break;
        case 'd': { int v = va_arg(ap, int); if (v < 0) { kputc('-'); v = -v; } ecrire_nombre((uint32_t)v, 10, largeur); break; }
        case 'u': ecrire_nombre(va_arg(ap, uint32_t), 10, largeur); break;
        case 'x': ecrire_nombre(va_arg(ap, uint32_t), 16, largeur); break;
        case '%': kputc('%'); break;
        default: kputc('%'); kputc(*fmt); break;
        }
    }
    va_end(ap);
    irq_restaurer(f);
}
