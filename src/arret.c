/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - eteindre et redemarrer la machine.
 * Couper le courant d'un PC passe par l'ACPI, ecrit ici d'apres la norme publique
 * (ACPI, UEFI Forum). Le BIOS laisse des tables en memoire :
 *   RSDP (une signature a chercher) -> RSDT (la liste) -> FADT (les ports) -> DSDT.
 * L'etat S5 ("eteint") est un objet _S5_ de la DSDT : il donne le nombre a ecrire dans
 * le port PM1a (et PM1b), avec le bit SLP_EN. LexCore n'interprete pas le code AML de
 * la DSDT : il y cherche seulement cet objet, dont la forme est fixe.
 * Redemarrer : le registre de la FADT s'il y en a un, sinon les ports connus des PC. */
#include "arret.h"
#include "console.h"
#include "disque.h"
#include "io.h"
#include "memoire.h"
#include "partage.h"
#include <stdint.h>

#define SLP_EN (1u << 13)
#define SCI_EN 1u

static uint16_t pm1a, pm1b, commande_smi, port_reset;
static uint8_t  valeur_acpi, valeur_reset;
static uint16_t s5_a, s5_b;
static int s5_connu;

static uint32_t lire32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static int egaux(const uint8_t *p, const char *texte, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) if (p[i] != (uint8_t)texte[i]) return 0;
    return 1;
}

static int somme_nulle(const uint8_t *p, uint32_t n) {
    uint8_t s = 0;
    for (uint32_t i = 0; i < n; i++) s = (uint8_t)(s + p[i]);
    return s == 0;
}

/* Une table ACPI, verifiee (signature si donnee, longueur, somme), ou 0 */
static const uint8_t *table(uint32_t phys, const char *signature, uint32_t *longueur) {
    if (!phys) return 0;
    const uint8_t *t = (const uint8_t *)pages_mmio(phys, 36);
    if (!t || (signature && !egaux(t, signature, 4))) return 0;
    uint32_t n = lire32(t + 4);
    if (n < 36 || n > 1024 * 1024 || phys + n < phys) return 0;
    if ((phys & 0xFFF) + n > 4096) t = (const uint8_t *)pages_mmio(phys, n);
    if (!t || !somme_nulle(t, n)) return 0;
    *longueur = n;
    return t;
}

static const uint8_t *chercher_rsdp(uint32_t debut, uint32_t fin) {
    for (uint32_t a = (debut + 15) & ~15u; a + 20 <= fin; a += 16) {
        const uint8_t *p = PHYS(a);
        if (egaux(p, "RSD PTR ", 8) && somme_nulle(p, 20)) return p;
    }
    return 0;
}

/* Un petit entier AML : ZeroOp, OneOp, ou BytePrefix et sa valeur */
static int entier_aml(const uint8_t *t, uint32_t n, uint32_t *i, uint16_t *v) {
    if (*i >= n) return 0;
    uint8_t c = t[(*i)++];
    if (c == 0 || c == 1) { *v = c; return 1; }
    if (c == 0x0A && *i < n) { *v = t[(*i)++]; return 1; }
    return 0;
}

/* Name (_S5_, Package () { a, b, ... }) : 08 [5C] "_S5_" 12 <longueur> <nombre> a b */
static void chercher_s5(const uint8_t *t, uint32_t n) {
    for (uint32_t i = 37; i + 8 < n; i++) {
        if (!egaux(t + i, "_S5_", 4)) continue;
        if (t[i - 1] != 0x08 && !(t[i - 1] == '\\' && t[i - 2] == 0x08)) continue;
        uint32_t k = i + 4;
        if (t[k++] != 0x12) continue;
        k += 1 + (t[k] >> 6);                   /* PkgLength : 1 a 4 octets */
        k++;                                    /* le nombre d'elements */
        uint16_t a, b;
        if (!entier_aml(t, n, &k, &a) || !entier_aml(t, n, &k, &b)) continue;
        s5_a = a & 7;
        s5_b = b & 7;
        s5_connu = 1;
        return;
    }
}

void arret_init(void) {
    uint32_t ebda = (uint32_t)*(const uint16_t *)PHYS(0x40E) << 4;
    const uint8_t *rsdp = ebda >= 0x80000 && ebda < 0xA0000 ? chercher_rsdp(ebda, ebda + 1024) : 0;
    if (!rsdp) rsdp = chercher_rsdp(0xE0000, 0x100000);
    uint32_t n, n_fadt = 0, n_dsdt;
    const uint8_t *rsdt = rsdp ? table(lire32(rsdp + 16), "RSDT", &n) : 0, *fadt = 0;
    for (uint32_t i = 36; rsdt && !fadt && i + 4 <= n; i += 4) fadt = table(lire32(rsdt + i), "FACP", &n_fadt);
    if (!fadt || n_fadt < 116) { kprintf("[INFO] ACPI : pas de tables ; LexCore ne pourra pas couper le courant\n"); return; }
    commande_smi = (uint16_t)lire32(fadt + 48);
    valeur_acpi = fadt[52];
    pm1a = (uint16_t)lire32(fadt + 64);
    pm1b = (uint16_t)lire32(fadt + 68);
    /* registre de redemarrage : drapeau 10, espace 1 (les ports), adresse sur 64 bits */
    if (n_fadt >= 129 && (lire32(fadt + 112) & (1u << 10)) && fadt[116] == 1 && !lire32(fadt + 124)) {
        port_reset = (uint16_t)lire32(fadt + 120);
        valeur_reset = fadt[128];
    }
    const uint8_t *dsdt = table(lire32(fadt + 40), "DSDT", &n_dsdt);
    if (dsdt) chercher_s5(dsdt, n_dsdt);
    if (s5_connu && pm1a) kprintf("[ OK ] ACPI : LexCore sait couper le courant (port 0x%x, S5 = %u)\n", pm1a, s5_a);
    else kprintf("[INFO] ACPI : pas d'etat S5 ; LexCore ne pourra pas couper le courant\n");
}

static void patienter(uint32_t us) { while (us--) io_attendre(); }      /* environ 1 us par tour */

static void couper_courant(void) {
    if (!s5_connu || !pm1a) return;
    if (!(inw(pm1a) & SCI_EN) && commande_smi && valeur_acpi) {     /* le BIOS tient encore l'ACPI : le demander */
        outb(commande_smi, valeur_acpi);
        for (int i = 0; i < 3000 && !(inw(pm1a) & SCI_EN); i++) patienter(1000);
    }
    uint16_t a = (uint16_t)((inw(pm1a) & ~0x3C00u) | s5_a << 10);
    uint16_t b = pm1b ? (uint16_t)((inw(pm1b) & ~0x3C00u) | s5_b << 10) : 0;
    outw(pm1a, a);
    if (pm1b) outw(pm1b, b);
    outw(pm1a, a | SLP_EN);
    if (pm1b) outw(pm1b, b | SLP_EN);
    patienter(2000000);
}

static void relancer(void) {
    if (port_reset) { outb(port_reset, valeur_reset); patienter(100000); }
    outb(0xCF9, 0x02); patienter(100); outb(0xCF9, 0x06); patienter(100000);    /* le pont PCI */
    outb(0x64, 0xFE); patienter(100000);                                      /* le controleur du clavier */
    struct { uint16_t taille; uint32_t base; } __attribute__((packed)) vide = { 0, 0 };
    __asm__ volatile ("lidt %0; int3" : : "m"(vide));                         /* une faute sans issue : le processeur repart */
}

void arret_machine(enum arret_mode mode) {
    partage_synchroniser();
    disque_prendre();                   /* ext2 au repos : plus personne n'est au milieu d'une ecriture */
    disque_vider();
    kprintf(mode == ARRET_ETEINDRE ? "\nLexCore s'eteint. Bonne route !\n" :
            mode == ARRET_REDEMARRER ? "\nLexCore redemarre.\n" : "\nLexCore est arrete.\n");
    irq_couper();
    if (mode == ARRET_ETEINDRE) couper_courant();
    if (mode == ARRET_REDEMARRER) relancer();
    kprintf("Tu peux couper le courant.\n");
    for (;;) __asm__ volatile ("cli; hlt");
}
