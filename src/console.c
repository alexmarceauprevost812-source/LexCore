/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - console : tout ce qui est ecrit va a l'ecran ET au port serie.
 * Le port serie permet de tester le noyau sans ecran (QEMU -serial stdio).
 * L'ecran est le mode texte VGA (80 x 25), ou l'ecran graphique que le chargeur
 * (GRUB : VBE en BIOS, GOP en UEFI) a prepare : le texte y est dessine en pixels
 * avec la police Terminus (polices/, licence SIL OFL 1.1). */
#include <stdarg.h>
#include "console.h"
#include "io.h"
#include "entree.h"
#include "memoire.h"
#include "tache.h"
#include "multiboot.h"

#define LARGEUR_MAX 240                    /* 1920 / 8 */
#define HAUTEUR_MAX 75                     /* 1200 / 16 */
static int largeur = 80, hauteur = 25;     /* 80x25 en mode texte ; en graphique, l'ecran / 8x16 */
#define LARGEUR largeur
#define HAUTEUR hauteur
#define COM1    0x3F8

static volatile uint16_t *vga = (uint16_t *)0xC00B8000;   /* ecran VGA, par la carte directe */
static uint16_t ombre[LARGEUR_MAX * HAUTEUR_MAX];          /* mode graphique : les cases, dessinees en pixels */
static int graphique;                      /* 1 : l'ecran est en pixels (framebuffer du demarrage) */
static int curseur_pos;
static uint16_t espace = ' ';              /* le glyphe de l'espace (police Terminus en graphique) */
static volatile int defile_attente, defile_haut;   /* lignes montees depuis le dernier dessin */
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
    if (graphique) { curseur_pos = pos; return; }
    outb(0x3D4, 14); outb(0x3D5, (uint8_t)(pos >> 8));
    outb(0x3D4, 15); outb(0x3D5, (uint8_t)pos);
}

/* Une case : le glyphe et les couleurs. En graphique la police a 512 glyphes :
 * le 9e bit du glyphe prend le bit 15 (le clignotement du mode texte, inutilise). */
static uint16_t cellule(uint16_t glyphe, uint8_t a) {
    if (graphique) return (uint16_t)((glyphe & 0xFF) | (a & 0x7F) << 8 | (glyphe & 0x100) << 7);
    return (uint16_t)((glyphe & 0xFF) | a << 8);
}
static uint16_t glyphe_de(uint16_t c) { return graphique ? (uint16_t)((c & 0xFF) | (c >> 7 & 0x100)) : (uint16_t)(c & 0xFF); }

static uint16_t vide(void) { return cellule(espace, attr); }

/* Fait monter (n > 0) ou descendre (n < 0) les lignes haut..bas */
static void decaler(int haut, int bas, int n) {
    if (graphique && n > 0 && bas == HAUTEUR - 1) {       /* le dessin montera les pixels d'un coup */
        if (defile_attente && defile_haut != haut) defile_attente = 1000;   /* melange : tout refaire */
        else { defile_haut = haut; defile_attente += n; }
    }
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

/* Quand le chargeur a deja allume l'ecran graphique, la memoire du mode texte (B8000) ne
 * repond plus : ce qu'on y ecrit est perdu, et relire donne des FF (des "y" blancs a
 * l'ecran). Les premieres lignes vont alors dans "depart", en RAM, jusqu'a console_graphique. */
static uint16_t depart[80 * 25];
static uint16_t *vga_texte;                    /* la vraie memoire du mode texte, si vga est "depart" */

void console_init(int deja_graphique) {
    serie_init();
    if (deja_graphique) { vga_texte = (uint16_t *)vga; vga = depart; }
    console_effacer();
}

void console_rester_texte(void) {              /* finalement pas d'ecran graphique : tout remettre en B8000 */
    if (!vga_texte) return;
    for (int i = 0; i < 80 * 25; i++) vga_texte[i] = depart[i];
    vga = vga_texte;
    vga_texte = 0;
}

static uint16_t vers_police(uint32_t c);

void console_ecrire_a(int x, int y, const char *s, enum couleur texte, enum couleur fond) {
    uint8_t a = (uint8_t)(texte | (fond << 4));
    for (; *s && x < LARGEUR; s++, x++) vga[y * LARGEUR + x] = cellule(vers_police((uint8_t)*s), a);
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

static uint8_t vers_cp437(uint32_t c) {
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
static uint16_t barre[LARGEUR_MAX + 1];

/* ---------- La police Terminus (PSF 1, 512 glyphes de 8 x 16, table Unicode) ---------- */
extern const uint8_t _binary_polices_Uni2_Terminus16_psf_start[], _binary_polices_Uni2_Terminus16_psf_end[];
static const uint8_t *psf_glyphes;
static uint16_t uni_direct[0x500];         /* U+0000..U+04FF -> glyphe (0xFFFF : absent) */
static uint16_t uni_autres[512][2];        /* le reste (cadres, guillemets...) : (code, glyphe) */
static int nb_autres;
static uint16_t glyphe_uni[512];           /* glyphe -> son premier code Unicode */

static int psf_lire(void) {
    const uint8_t *p = _binary_polices_Uni2_Terminus16_psf_start, *fin = _binary_polices_Uni2_Terminus16_psf_end;
    if (fin - p < 4 + 512 * 16 || p[0] != 0x36 || p[1] != 0x04 || p[3] != 16 || (p[2] & 3) != 3) return 0;
    psf_glyphes = p + 4;
    for (int i = 0; i < 0x500; i++) uni_direct[i] = 0xFFFF;
    const uint8_t *t = p + 4 + 512 * 16;
    for (int g = 0; g < 512 && t + 1 < fin; g++) {
        int premier = 1, suite = 0;
        for (; t + 1 < fin; t += 2) {
            uint16_t u = (uint16_t)(t[0] | t[1] << 8);
            if (u == 0xFFFF) { t += 2; break; }
            if (u == 0xFFFE) { suite = 1; continue; }   /* sequences (lettre + accent) : ignorees */
            if (suite) continue;
            if (premier) { glyphe_uni[g] = u; premier = 0; }
            if (u < 0x500) { if (uni_direct[u] == 0xFFFF) uni_direct[u] = (uint16_t)g; }
            else if (nb_autres < 512) { uni_autres[nb_autres][0] = u; uni_autres[nb_autres][1] = (uint16_t)g; nb_autres++; }
        }
    }
    return uni_direct['A'] != 0xFFFF && uni_direct['?'] != 0xFFFF && uni_direct[' '] != 0xFFFF;
}

static uint16_t psf_glyphe(uint32_t c) {
    if (c < 0x500 && uni_direct[c] != 0xFFFF) return uni_direct[c];
    for (int i = 0; i < nb_autres; i++) if (uni_autres[i][0] == c) return uni_autres[i][1];
    return uni_direct['?'];
}

/* Unicode -> glyphe de la police de l'ecran (CP437 en mode texte, Terminus en graphique) */
static uint16_t vers_police(uint32_t c) { return graphique ? psf_glyphe(c) : vers_cp437(c); }

/* UTF-8 -> glyphes de la police de l'ecran ; rend le nombre de glyphes */
int console_glyphes(const char *s, uint16_t *sortie, int max) {
    int n = 0;
    while (*s && n < max) {
        uint8_t u = (uint8_t)*s++;
        uint32_t c = u;
        int reste = u >= 0xF0 ? 3 : u >= 0xE0 ? 2 : u >= 0xC0 ? 1 : 0;
        if (reste) c = u & (0x3F >> reste);
        while (reste-- && ((uint8_t)*s & 0xC0) == 0x80) c = c << 6 | ((uint8_t)*s++ & 0x3F);
        sortie[n++] = vers_police(c);
    }
    sortie[n] = 0;
    return n;
}

static void barre_dessiner(void) {
    for (int x = 0; x < LARGEUR; x++) vga[x] = cellule(barre[x], BRUN | NOIR << 4);   /* BRUN : l'orange de LexOS */
}

void console_barre_texte(const char *gauche, const char *droite) {
    uint16_t g[LARGEUR_MAX + 1], d[LARGEUR_MAX + 1];
    int ng = console_glyphes(gauche, g, LARGEUR - 2), nd = console_glyphes(droite, d, LARGEUR - 2);
    uint32_t f = irq_couper();
    for (int x = 0; x < LARGEUR; x++) barre[x] = espace;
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

/* La ligne y en ASCII (en graphique, un glyphe hors ASCII devient '?') ; en mode
 * texte, les octets CP437 tels quels */
void console_lire_ligne(int y, char *sortie) {
    for (int x = 0; x < LARGEUR; x++) {
        uint16_t g = glyphe_de(vga[y * LARGEUR + x]);
        sortie[x] = graphique ? (char)(glyphe_uni[g] < 0x80 ? glyphe_uni[g] : '?') : (char)g;
    }
    sortie[LARGEUR] = 0;
}

uint16_t console_case(int x, int y) { return glyphe_de(vga[y * LARGEUR + x]); }

int console_largeur(void) { return LARGEUR; }

uint8_t console_couleur_a(int x, int y) { return (uint8_t)(vga[y * LARGEUR + x] >> 8 & (graphique ? 0x7F : 0xFF)); }

static uint32_t utf8_car;          /* caractere UTF-8 en cours d'assemblage */
static int utf8_reste;             /* octets de suite attendus */

static void poser(uint16_t glyphe) {
    if (col >= LARGEUR) { col = 0; lig++; if (lig == HAUTEUR) defiler(); }   /* retour a la ligne differe */
    vga[lig * LARGEUR + col] = cellule(glyphe, attr);
    col++;
}

/* Ecrit un caractere a l'ecran (sans le port serie) */
static void ecran_putc(char c) {
    uint8_t u = (uint8_t)c;
    if (u >= 0x80 && etat == 0) {                            /* UTF-8 */
        if (u < 0xC0) {                                      /* octet de suite */
            if (!utf8_reste) { poser(vers_police('?')); return; }
            utf8_car = utf8_car << 6 | (u & 0x3F);
            if (--utf8_reste == 0) poser(vers_police(utf8_car));
        } else if (u < 0xE0) { utf8_car = u & 0x1F; utf8_reste = 1; }
        else if (u < 0xF0)   { utf8_car = u & 0x0F; utf8_reste = 2; }
        else                 { utf8_car = u & 0x07; utf8_reste = 3; }
        if (lig >= HAUTEUR) defiler();
        return;
    }
    if (utf8_reste) { utf8_reste = 0; poser(vers_police('?')); }   /* caractere coupe */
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
        poser(vers_police(u));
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

static int direct = 1;                     /* pas encore de tache "ecran" : dessiner tout de suite */
static int profondeur;

void kputs(const char *s) {
    uint32_t f = irq_couper();
    profondeur++;
    while (*s) kputc(*s++);
    profondeur--;
    irq_restaurer(f);
    if (direct && !profondeur) console_rafraichir();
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
    profondeur++;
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
    profondeur--;
    irq_restaurer(f);
    if (direct && !profondeur) console_rafraichir();
}


/* ---------- Mode graphique : l'ecran que le chargeur a prepare ----------
 * GRUB le donne dans les infos Multiboot (VBE sur un PC a BIOS, GOP en UEFI) : on ne
 * touche a aucune carte graphique. Seul le format 32 bits par pixel (RGB, 8 bits
 * par couleur) est pris ; sinon on reste en mode texte. La console garde ses cases
 * dans "ombre" ; le dessin se fait d'abord dans un tampon en RAM ("tampon", jamais
 * relu a l'ecran, dont la memoire est lente), puis les lignes changees sont copiees
 * a l'ecran. Le defilement monte les pixels du tampon d'un coup (memmove). */
void *memcpy(void *dest, const void *src, size_t n);      /* memfonctions.c */
void *memmove(void *dest, const void *src, size_t n);
static volatile uint8_t *lfb;              /* la memoire de l'ecran, par la zone MMIO */
static uint32_t *tampon;                   /* la meme image en RAM, ecran_l x ecran_h */
static struct console_ecran ecran;
static uint32_t pal[16];                   /* la palette dans le format de l'ecran */
static uint32_t dessine[LARGEUR_MAX * HAUTEUR_MAX];   /* ce que le tampon montre (0xFFFFFFFF : a refaire) */
static uint8_t sale[HAUTEUR_MAX];          /* lignes de cases a recopier a l'ecran */
static volatile int pris;                  /* KD_GRAPHICS : un programme dessine lui-meme */
static volatile int dessin_en_cours, panique;
static const uint32_t palette_rgb[16] = {
    0x000000, 0x0000AA, 0x00AA00, 0x00AAAA, 0xAA0000, 0xAA00AA, 0xFF8C00, 0xAAAAAA,   /* BRUN : l'orange de LexOS */
    0x555555, 0x5555FF, 0x55FF55, 0x55FFFF, 0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF,
};

static uint32_t natif(uint32_t rgb) {
    return (rgb >> 16 & 0xFF) << ecran.rouge | (rgb >> 8 & 0xFF) << ecran.vert | (rgb & 0xFF) << ecran.bleu;
}

static void case_dessiner(int i, uint16_t c, int curseur) {
    uint32_t avant = pal[(c >> 8) & 15], fond = pal[(c >> 12) & 7];
    const uint8_t *g = psf_glyphes + glyphe_de(c) * 16;
    uint32_t *p = tampon + (i / LARGEUR) * 16 * ecran.largeur + (i % LARGEUR) * 8;
    for (int y = 0; y < 16; y++, p += ecran.largeur) {
        uint8_t b = g[y];
        if (curseur && y >= 14) b = 0xFF;
        for (int x = 0; x < 8; x++) p[x] = (b & (0x80 >> x)) ? avant : fond;
    }
}

static void tout_refaire(void) {
    for (int i = 0; i < LARGEUR_MAX * HAUTEUR_MAX; i++) dessine[i] = 0xFFFFFFFFu;
}

/* Dessine ce qui a change. Une seule tache a la fois ; sans verrou sur la console :
 * une case modifiee pendant le dessin differe de "dessine" et sera refaite. */
void console_rafraichir(void) {
    if (!graphique) return;
    if (!panique) {
        uint32_t f = irq_couper();
        while (dessin_en_cours) { irq_restaurer(f); tache_ceder(); f = irq_couper(); }
        dessin_en_cours = 1;
        irq_restaurer(f);
    }
    int L = LARGEUR, H = HAUTEUR, stride = (int)ecran.largeur;
    uint32_t f = irq_couper();
    int k = defile_attente, h0 = defile_haut, cur = curseur_pos;
    defile_attente = 0;
    irq_restaurer(f);
    if (k > 0) {                               /* monter les pixels et ce qu'on sait d'eux */
        if (k < H - h0) {
            memmove(tampon + h0 * 16 * stride, tampon + (h0 + k) * 16 * stride, (uint32_t)(H - h0 - k) * 16 * stride * 4);
            memmove(dessine + h0 * L, dessine + (h0 + k) * L, (uint32_t)(H - h0 - k) * L * 4);
        }
        for (int i = (k < H - h0 ? H - k : h0) * L; i < H * L; i++) dessine[i] = 0xFFFFFFFFu;
        for (int y = h0; y < H; y++) sale[y] = 1;
    }
    for (int i = 0; i < L * H; i++) {
        uint16_t c = ombre[i];
        uint32_t voulu = c | (i == cur ? 0x10000u : 0);
        if (dessine[i] != voulu) { case_dessiner(i, c, i == cur); dessine[i] = voulu; sale[i / L] = 1; }
    }
    if (!pris)                                 /* recopier les lignes changees a l'ecran */
        for (int y = 0; y < H; y++) {
            if (!sale[y]) continue;
            sale[y] = 0;
            for (int py = y * 16; py < y * 16 + 16; py++)
                memcpy((void *)(lfb + py * ecran.pas), tampon + py * stride, ecran.largeur * 4);
        }
    if (!panique) dessin_en_cours = 0;
}

void console_tache_prete(void) { direct = 0; }
void console_panique(void) { panique = 1; direct = 1; pris = 0; }

int console_graphique(const struct multiboot_info *mbi, char *raison) {
    const char *r = 0;
    if (!(mbi->drapeaux & MB_DRAPEAU_ECRAN)) r = "le chargeur n'a pas donne d'ecran graphique";
    else if (mbi->ecran_type != 1) r = "ecran en mode texte ou a palette";
    else if (mbi->ecran_bpp != 32 || mbi->ecran_rouge_taille != 8 || mbi->ecran_vert_taille != 8 || mbi->ecran_bleu_taille != 8)
        r = "format de pixels inconnu (seul 32 bits RGB est pris)";
    else if (mbi->ecran_adresse >> 32 || mbi->ecran_largeur < 640 || mbi->ecran_hauteur < 400
             || mbi->ecran_pas < mbi->ecran_largeur * 4 || mbi->ecran_largeur > LARGEUR_MAX * 8 || mbi->ecran_hauteur > HAUTEUR_MAX * 16)
        r = "taille d'ecran non prise";
    else if (!psf_lire()) r = "police Terminus illisible";
    if (r) {                                   /* la raison, avec ce que le chargeur a donne */
        int n = 0;
        for (int i = 0; r[i]; i++) raison[n++] = r[i];
        if (mbi->drapeaux & MB_DRAPEAU_ECRAN) {
            const uint32_t v[] = { mbi->ecran_largeur, mbi->ecran_hauteur, mbi->ecran_bpp, mbi->ecran_pas, mbi->ecran_type,
                                   mbi->ecran_rouge_pos, mbi->ecran_rouge_taille, mbi->ecran_vert_pos,
                                   mbi->ecran_vert_taille, mbi->ecran_bleu_pos, mbi->ecran_bleu_taille };
            const char *sep[] = { " : ", "x", "x", " pas ", " type ", " rouge ", "/", " vert ", "/", " bleu ", "/" };
            for (int k = 0; k < 11; k++) {
                for (const char *s = sep[k]; *s; s++) raison[n++] = *s;
                char c[11]; int m = 0; uint32_t x = v[k];
                do { c[m++] = (char)('0' + x % 10); x /= 10; } while (x);
                while (m) raison[n++] = c[--m];
            }
        }
        raison[n] = 0;
        return 0;
    }

    ecran.phys = (uint32_t)mbi->ecran_adresse;
    ecran.largeur = mbi->ecran_largeur; ecran.hauteur = mbi->ecran_hauteur; ecran.pas = mbi->ecran_pas;
    ecran.rouge = mbi->ecran_rouge_pos; ecran.vert = mbi->ecran_vert_pos; ecran.bleu = mbi->ecran_bleu_pos;
    lfb = (volatile uint8_t *)pages_mmio(ecran.phys, ecran.pas * ecran.hauteur);
    tampon = kmalloc(ecran.largeur * ecran.hauteur * 4);
    if (!lfb || !tampon) {
        if (tampon) kfree(tampon);
        tampon = 0;
        r = "pas de place pour l'ecran";
        for (int i = 0; r[i]; i++) raison[i] = r[i], raison[i + 1] = 0;
        return 0;
    }
    for (int i = 0; i < 16; i++) pal[i] = natif(palette_rgb[i]);

    uint32_t f = irq_couper();                 /* le texte deja affiche passe dans les cases */
    int L = (int)ecran.largeur / 8, H = (int)ecran.hauteur / 16;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < L; x++) {
            uint16_t c = y < 25 && x < 80 ? vga[y * 80 + x] : (uint16_t)(' ' | attr << 8);
            ombre[y * L + x] = (uint16_t)((psf_glyphe(c & 0xFF) & 0xFF) | (c & 0x7F00) | (psf_glyphe(c & 0xFF) & 0x100) << 7);
        }
    graphique = 1;
    vga = ombre;
    largeur = L; hauteur = H;
    espace = psf_glyphe(' ');
    for (int x = 0; x < LARGEUR_MAX; x++) barre[x] = espace;
    if (haut) barre_dessiner();
    tout_refaire();
    curseur_maj();
    irq_restaurer(f);
    console_rafraichir();
    return 1;
}

/* KDSETMODE : KD_GRAPHICS (1), un programme (un serveur X) dessine lui-meme et la
 * console se tait ; KD_TEXT (0), elle reprend et recopie tout le tampon a l'ecran. */
void console_mode_kd(int mode) {
    if (mode) {                                /* attendre la fin d'un dessin commence avant : */
        pris = 1;                              /* il recopierait ses lignes par-dessus le programme */
        while (dessin_en_cours) tache_ceder();
    }
    else if (pris) {
        pris = 0;
        for (int y = 0; y < HAUTEUR_MAX; y++) sale[y] = 1;
        console_rafraichir();
    }
}
int console_mode_kd_lire(void) { return pris; }

const struct console_ecran *console_fb(void) { return graphique ? &ecran : 0; }
volatile uint8_t *console_fb_memoire(void) { return lfb; }

/* Un pixel de l'ecran (pas du tampon), en 0xRRGGBB */
uint32_t console_pixel(int x, int y) {
    if (!graphique) return 0;
    uint32_t v = *(volatile uint32_t *)(lfb + y * ecran.pas + x * 4);
    return (v >> ecran.rouge & 0xFF) << 16 | (v >> ecran.vert & 0xFF) << 8 | (v >> ecran.bleu & 0xFF);
}
const uint8_t *console_police(uint16_t glyphe) { return psf_glyphes ? psf_glyphes + (glyphe & 0x1FF) * 16 : 0; }
uint32_t console_palette(int i) { return palette_rgb[i & 15]; }
