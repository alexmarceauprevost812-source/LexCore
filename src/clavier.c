/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - clavier PS/2 et dispositions
 * Chaque disposition est decrite par rangees de touches, en texte UTF-8 :
 *   \x01 a \x06 = touches mortes (circonflexe, trema, grave, aigu, cedille, tilde)
 *   \x0F        = rien sur cette touche
 * Les tables sont construites au premier usage. */
#include "touches.h"
#include "clavier.h"
#include "terminal.h"

enum { MORT_CIRC = 1, MORT_TREMA, MORT_GRAVE, MORT_AIGU, MORT_CEDILLE, MORT_TILDE };
#define RIEN      0x0F
#define MORTE(x)  (0xF000u | (x))
#define TOUCHES   0x60

struct rangee { uint8_t debut; const char *normal, *maj, *altgr; };

struct disposition {
    const char *nom, *description;
    struct rangee rangees[8];
    uint32_t normal[TOUCHES], maj[TOUCHES], altgr[TOUCHES];
    int prete;
};

static struct disposition dispositions[] = {
    { .nom = "ca", .description = "canadienne-francaise (Quebec)", .rangees = {
        { 0x02, "1234567890-=", "!\"/$%?&*()_+", "±@£¢¤¬¦²³¼½¾" },
        { 0x10, "qwertyuiop\x01\x05", "QWERTYUIOP\x01\x02", "\x0F\x0F\x0F\x0F\x0F\x0F\x0F\x0F§¶[]" },
        { 0x1E, "asdfghjkl;\x03", "ASDFGHJKL:\x03", "\x0F\x0F\x0F\x0F\x0F\x0F\x0F\x0F\x0F~{" },
        { 0x2C, "zxcvbnm,.é", "ZXCVBNM'.É", "\x0F\x0F\x0F\x0F\x0F\x0Fµ¯\x0F\x04" },
        { 0x29, "#", "|", "\\" },
        { 0x2B, "<", ">", "}" },
        { 0x56, "«", "»", "°" },
        { 0, 0, 0, 0 } } },
    { .nom = "fr", .description = "francaise (AZERTY)", .rangees = {
        { 0x02, "&é\"'(-è_çà)=", "1234567890°+", "\x0F\x06#{[|\x03\\^@]}" },
        { 0x10, "azertyuiop\x01$", "AZERTYUIOP\x02£", "\x0F\x0F€\x0F\x0F\x0F\x0F\x0F\x0F\x0F\x0F¤" },
        { 0x1E, "qsdfghjklmù", "QSDFGHJKLM%", "" },
        { 0x2C, "wxcvbn,;:!", "WXCVBN?./§", "" },
        { 0x29, "²", "\x0F", "" },
        { 0x2B, "*", "µ", "" },
        { 0x56, "<", ">", "" },
        { 0, 0, 0, 0 } } },
    { .nom = "us", .description = "americaine (QWERTY)", .rangees = {
        { 0x02, "1234567890-=", "!@#$%^&*()_+", "" },
        { 0x10, "qwertyuiop[]", "QWERTYUIOP{}", "" },
        { 0x1E, "asdfghjkl;'", "ASDFGHJKL:\"", "" },
        { 0x2C, "zxcvbnm,./", "ZXCVBNM<>?", "" },
        { 0x29, "`", "~", "" },
        { 0x2B, "\\", "|", "" },
        { 0x56, "\\", "|", "" },
        { 0, 0, 0, 0 } } },
};
#define NB_DISPOSITIONS (sizeof dispositions / sizeof dispositions[0])

static struct disposition *active = &dispositions[0];   /* Quebec par defaut */
static int majuscule, verrou, controle, altgr, etendu;
static uint32_t morte;                                   /* touche morte en attente */

/* Lit un caractere UTF-8 ; avance *s */
static uint32_t lire_utf8(const char **s) {
    const uint8_t *p = (const uint8_t *)*s;
    uint32_t c = *p++;
    if (c >= 0xE0)      { c = ((c & 0x0F) << 12) | ((uint32_t)(p[0] & 0x3F) << 6) | (p[1] & 0x3F); p += 2; }
    else if (c >= 0xC0) { c = ((c & 0x1F) << 6) | (p[0] & 0x3F); p += 1; }
    *s = (const char *)p;
    return c;
}

static void remplir(uint32_t *table, uint8_t debut, const char *s) {
    for (uint8_t k = debut; *s && k < TOUCHES; k++) {
        uint32_t c = lire_utf8(&s);
        table[k] = c == RIEN ? 0 : (c >= 1 && c <= 6) ? MORTE(c) : c;
    }
}

static void preparer(struct disposition *d) {
    if (d->prete) return;
    /* touches communes a toutes les dispositions : Echap, Retour arriere (DEL), Tab, Entree... */
    uint32_t *tables[2] = { d->normal, d->maj };
    for (int t = 0; t < 2; t++) {
        tables[t][0x01] = 27;  tables[t][0x0E] = 127; tables[t][0x0F] = '\t';
        tables[t][0x1C] = '\r'; tables[t][0x39] = ' ';  tables[t][0x37] = '*';
        tables[t][0x4A] = '-'; tables[t][0x4E] = '+';
    }
    d->altgr[0x39] = ' ';
    for (struct rangee *r = d->rangees; r->normal; r++) {
        remplir(d->normal, r->debut, r->normal);
        remplir(d->maj, r->debut, r->maj);
        remplir(d->altgr, r->debut, r->altgr);
    }
    d->prete = 1;
}

/* Touche morte + lettre = lettre accentuee (Latin-1) */
static uint32_t composer(uint32_t accent, uint32_t c) {
    static const char *const bases = "aeiouyAEIOUYcCnN";
    static const uint16_t table[6][16] = {
        /* a     e     i     o     u     y     A     E     I     O     U     Y     c     C     n     N */
        { 0xE2, 0xEA, 0xEE, 0xF4, 0xFB, 0,    0xC2, 0xCA, 0xCE, 0xD4, 0xDB, 0,    0,    0,    0,    0    },  /* ^ */
        { 0xE4, 0xEB, 0xEF, 0xF6, 0xFC, 0xFF, 0xC4, 0xCB, 0xCF, 0xD6, 0xDC, 0,    0,    0,    0,    0    },  /* ¨ */
        { 0xE0, 0xE8, 0xEC, 0xF2, 0xF9, 0,    0xC0, 0xC8, 0xCC, 0xD2, 0xD9, 0,    0,    0,    0,    0    },  /* ` */
        { 0xE1, 0xE9, 0xED, 0xF3, 0xFA, 0xFD, 0xC1, 0xC9, 0xCD, 0xD3, 0xDA, 0xDD, 0,    0,    0,    0    },  /* ´ */
        { 0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0xE7, 0xC7, 0,    0    },  /* ¸ */
        { 0xE3, 0,    0,    0xF5, 0,    0,    0xC3, 0,    0,    0xD5, 0,    0,    0,    0,    0xF1, 0xD1 },  /* ~ */
    };
    for (int i = 0; bases[i]; i++)
        if ((uint32_t)(uint8_t)bases[i] == c) return table[accent - 1][i];
    return 0;
}

static const uint32_t seul[7] = { 0, '^', 0xA8, '`', 0xB4, 0xB8, '~' };   /* accent tape seul */

static void envoyer_utf8(uint32_t c) {
    if (c < 0x80) { terminal_recevoir((char)c); return; }
    if (c < 0x800) {
        terminal_recevoir((char)(0xC0 | (c >> 6)));
    } else {
        terminal_recevoir((char)(0xE0 | (c >> 12)));
        terminal_recevoir((char)(0x80 | ((c >> 6) & 0x3F)));
    }
    terminal_recevoir((char)(0x80 | (c & 0x3F)));
}

static void envoyer(const char *s) { while (*s) terminal_recevoir(*s++); }

static int lettre_minuscule(uint32_t c) {
    return (c >= 'a' && c <= 'z') || (c >= 0xE0 && c <= 0xFE && c != 0xF7);
}

void clavier_materiel(uint8_t code) {         /* un octet venu du clavier lui-meme */
    touches_scancode(code);                    /* /dev/input/event1 (X) le voit d'abord */
    clavier_decoder(code);
}

void clavier_decoder(uint8_t code) {
    if (terminal_clavier_coupe()) return;      /* X a pris le clavier (KDSKBMODE K_OFF) */
    preparer(active);
    if (code == 0xE0) { etendu = 1; return; }
    int prefixe = etendu;
    etendu = 0;

    if (code == 0x2A || code == 0x36) { majuscule = 1; return; }
    if (code == 0xAA || code == 0xB6) { majuscule = 0; return; }
    if (code == 0x1D) { controle = 1; return; }          /* Ctrl gauche ou droit */
    if (code == 0x9D) { controle = 0; return; }
    if (code == 0x38 && prefixe) { altgr = 1; return; }  /* Alt de droite = AltGr */
    if (code == 0xB8 && prefixe) { altgr = 0; return; }
    if (code == 0x3A) { verrou = !verrou; return; }      /* Verr. Maj */
    if (code & 0x80) return;                             /* touche relachee */

    if (prefixe) {                                       /* fleches et pave de navigation (xterm) */
        switch (code) {
        case 0x48: envoyer("\033[A"); return;
        case 0x50: envoyer("\033[B"); return;
        case 0x4D: envoyer("\033[C"); return;
        case 0x4B: envoyer("\033[D"); return;
        case 0x47: envoyer("\033[H"); return;
        case 0x4F: envoyer("\033[F"); return;
        case 0x52: envoyer("\033[2~"); return;
        case 0x53: envoyer("\033[3~"); return;
        case 0x49: envoyer("\033[5~"); return;
        case 0x51: envoyer("\033[6~"); return;
        case 0x1C: terminal_recevoir('\r'); return;      /* Entree du pave numerique */
        case 0x35: terminal_recevoir('/'); return;
        default: return;
        }
    }
    if (code >= TOUCHES) return;

    uint32_t c;
    if (altgr) c = active->altgr[code];
    else {
        c = majuscule ? active->maj[code] : active->normal[code];
        if (verrou && lettre_minuscule(active->normal[code]))       /* Verr. Maj : lettres seulement */
            c = majuscule ? active->normal[code] : active->maj[code];
    }
    if (!c) return;

    if (controle) {                                      /* Ctrl+C = 3, Ctrl+D = 4, Ctrl+Z = 26... */
        uint32_t base = active->normal[code];
        if (base >= 'a' && base <= 'z') { terminal_recevoir((char)(base - 'a' + 1)); return; }
        if (c >= '@' && c <= '_') { terminal_recevoir((char)(c - '@')); return; }
        if (c == ' ') { terminal_recevoir(0); return; }
    }

    if ((c & 0xF000) == 0xF000) {                        /* touche morte */
        uint32_t accent = c & 0xF;
        if (morte) {                                     /* deux de suite : les deux accents */
            envoyer_utf8(seul[morte]);
            if (morte == accent) { morte = 0; return; }
        }
        morte = accent;
        return;
    }
    if (morte) {
        uint32_t accent = morte;
        morte = 0;
        uint32_t compose = composer(accent, c);
        if (compose) { envoyer_utf8(compose); return; }
        if (c == ' ') { envoyer_utf8(seul[accent]); return; }
        envoyer_utf8(seul[accent]);                      /* pas de combinaison : accent puis touche */
    }
    envoyer_utf8(c);
}

int clavier_choisir(const char *nom) {
    for (unsigned i = 0; i < NB_DISPOSITIONS; i++) {
        const char *a = dispositions[i].nom, *b = nom;
        while (*a && *a == *b) { a++; b++; }
        if (!*a && (!*b || *b == '\n' || *b == ' ')) {
            preparer(&dispositions[i]);
            active = &dispositions[i];
            clavier_reinitialiser();
            return 0;
        }
    }
    return -1;
}

const char *clavier_nom(void) { return active->nom; }

const char *clavier_description(const char *nom) {
    for (unsigned i = 0; i < NB_DISPOSITIONS; i++) {
        const char *a = dispositions[i].nom, *b = nom;
        while (*a && *a == *b) { a++; b++; }
        if (!*a && !*b) return dispositions[i].description;
    }
    return 0;
}

void clavier_reinitialiser(void) {
    majuscule = verrou = controle = altgr = etendu = 0;
    morte = 0;
}
