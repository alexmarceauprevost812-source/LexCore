/* SPDX-License-Identifier: GPL-3.0-or-later */
/* lexlib - mini bibliotheque des programmes LexCore
 * Parle au noyau avec int $0x80 et les numeros d'appels systeme de Linux i386 :
 * ces programmes sont donc aussi de vrais executables Linux 32 bits. */
#pragma once

typedef unsigned int taille_t;

static inline int appel3(int n, int a, int b, int c) {
    int r;
    __asm__ volatile ("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c) : "memory");
    return r;
}

static inline void sortir(int code)                   { appel3(1, code, 0, 0); for (;;) { } }
static inline int  lire(int fd, void *t, taille_t n)  { return appel3(3, fd, (int)t, (int)n); }
static inline int  ecrire(int fd, const void *t, taille_t n) { return appel3(4, fd, (int)t, (int)n); }
static inline int  mon_pid(void)                      { return appel3(20, 0, 0, 0); }

static inline void dormir_ms(int ms) {
    int ts[2] = { ms / 1000, (ms % 1000) * 1000000 };
    appel3(162, (int)ts, 0, 0);
}

static inline taille_t longueur(const char *s) { taille_t n = 0; while (s[n]) n++; return n; }
static inline void afficher(const char *s) { ecrire(1, s, longueur(s)); }

static inline void afficher_nombre(int v) {
    char t[12];
    int i = 11;
    t[i] = 0;
    int negatif = v < 0;
    unsigned u = negatif ? (unsigned)-v : (unsigned)v;
    do { t[--i] = (char)('0' + u % 10); u /= 10; } while (u);
    if (negatif) t[--i] = '-';
    afficher(t + i);
}

int main(void);

/* Point d'entree : le noyau saute ici, puis on rend le code de main */
void _start(void) { sortir(main()); }
