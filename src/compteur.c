/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - le compteur qui mesure le temps entre deux tics
 *
 * L'interruption du minuteur (PIT) arrive 100 fois par seconde, mais elle se perd quand le
 * noyau a coupe les interruptions, et une machine virtuelle en redonne plusieurs d'un coup.
 * On mesure donc le temps avec un compteur qui avance tout seul :
 *   - le TSC (compteur du processeur), s'il est invariant (CPUID 80000007h, EDX bit 8) :
 *     le meme pas a toutes les vitesses du processeur, et meme quand il dort ;
 *   - sinon le HPET, une puce a part, qui dit elle-meme son pas ;
 *   - sinon rien : un tic par interruption. */
#include "compteur.h"
#include "interruptions.h"
#include "io.h"
#include "memoire.h"

static int choisi;
static uint32_t par_tic, tsc_10ms;

int tsc_invariant(void) {
    uint32_t a, b, c, d;
    __asm__ volatile ("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(0x80000000u));
    if (a < 0x80000007u || a > 0x8000FFFFu) return 0;
    __asm__ volatile ("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(0x80000007u));
    return (d >> 8) & 1;
}

static int tsc_present(void) {
    uint32_t a, b, c, d;
    __asm__ volatile ("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1));
    return (d >> 4) & 1;
}

/* ---------- Le TSC, mesure sur le canal 2 du PIT ----------
 * On lit la fin du compte a rebours (port 61h, bit 5) sans aucune interruption. Un retard
 * ne peut qu'allonger la mesure : la plus courte de cinq est la bonne. */
#define PIT_50MS 59659u                        /* 1 193 182 pas par seconde */
#define ATTENTE_MAX 5000000u                   /* lectures : plusieurs secondes, si le PIT est arrete */

static uint32_t mesurer_50ms(void) {
    uint32_t f = irq_couper();
    uint8_t avant = inb(0x61);
    outb(0x61, (uint8_t)((avant & ~2) | 1));   /* le canal 2 compte, haut-parleur muet */
    outb(0x43, 0xB0);                          /* canal 2, mode 0 : la sortie monte a zero */
    outb(0x42, PIT_50MS & 0xFF);
    uint64_t debut = horloge_tsc();
    outb(0x42, PIT_50MS >> 8);                 /* le compte part ici */
    uint32_t n = 0;
    while (!(inb(0x61) & 0x20) && n < ATTENTE_MAX) n++;
    uint64_t duree = horloge_tsc() - debut;
    outb(0x61, avant);
    irq_restaurer(f);
    return n < ATTENTE_MAX && duree < 0xFFFFFFFFu ? (uint32_t)duree : 0;
}

static void mesurer_tsc(void) {
    uint32_t mieux = 0;
    if (!tsc_present()) return;
    for (int i = 0; i < 5; i++) {
        uint32_t m = mesurer_50ms();
        if (!m) return;                        /* pas de PIT : ne pas attendre cinq fois */
        if (!mieux || m < mieux) mieux = m;
    }
    tsc_10ms = mieux / 5;
}

/* ---------- Le HPET ----------
 * Toujours a FED00000h sur un PC (les tables ACPI le disent aussi, mais en UEFI le noyau ne
 * les a pas). S'il n'y est pas, on y lit des FF. On n'en garde que les 32 bits du bas, une
 * seule lecture : chaque tic la voit passer bien avant qu'ils refassent un tour (43 s au moins). */
#define HPET_PHYS 0xFED00000u
static volatile uint32_t *hpet;
static uint32_t hpet_bas, hpet_haut;

static uint64_t hpet_lire(void) {
    uint32_t b = hpet[0xF0 / 4];
    if (b < hpet_bas) hpet_haut++;
    hpet_bas = b;
    return (uint64_t)hpet_haut << 32 | b;
}

static uint32_t hpet_trouver(void) {           /* ses pas en 10 ms, ou 0 */
    volatile uint32_t *h = (volatile uint32_t *)pages_mmio(HPET_PHYS, 0x400);
    if (!h) return 0;
    uint32_t cap = h[0], pas = h[1];           /* pas : en femtosecondes, 100 ns au plus */
    if (cap == 0xFFFFFFFFu || !(cap & 0xFF) || pas < 1000000u || pas > 100000000u) return 0;
    h[0x10 / 4] = (h[0x10 / 4] & ~2u) | 1;     /* il compte, et laisse l'interruption 0 au PIT */
    uint32_t avant = h[0xF0 / 4], n = 0;
    while (h[0xF0 / 4] == avant && n < 100000) n++;
    if (n == 100000) return 0;                 /* il est la, mais arrete */
    hpet = h;
    hpet_bas = h[0xF0 / 4];
    /* 10 ms = 10^13 femtosecondes = 2328 * 2^32 + 1316134912 ; le quotient tient sur 32 bits */
    uint32_t q, r;
    __asm__ ("divl %4" : "=a"(q), "=d"(r) : "0"(1316134912u), "1"(2328u), "r"(pas));
    return q;
}

static int veut(const char *voulu, char c) { return !voulu || voulu[0] == c; }

int compteur_choisir(const char *voulu) {
    mesurer_tsc();                             /* sert aussi a chronometrer le disque */
    choisi = COMPTEUR_AUCUN;
    par_tic = 0;
    if (tsc_10ms && veut(voulu, 't') && (voulu || tsc_invariant())) { choisi = COMPTEUR_TSC; par_tic = tsc_10ms; }
    else if (veut(voulu, 'h') && (par_tic = hpet_trouver())) choisi = COMPTEUR_HPET;
    return choisi;
}

const char *compteur_nom(void) {
    return choisi == COMPTEUR_TSC ? "TSC" : choisi == COMPTEUR_HPET ? "HPET" : "PIT";
}

uint32_t compteur_par_tic(void) { return par_tic; }
uint32_t tsc_par_tic(void) { return tsc_10ms; }
uint64_t compteur_temps(void) { return choisi == COMPTEUR_HPET ? hpet_lire() : horloge_tsc(); }
