/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - le materiel trouve au demarrage
 * Un resume court, pour le premier essai sur un vrai PC : ce que LexCore voit, et surtout
 * ce qu'il voit SANS savoir s'en servir (carte graphique, reseau, USB, disque NVMe).
 * Il ne fait que relire ce que les pilotes ont deja trouve : aucune commande ne part. */
#include "materiel.h"
#include "ahci.h"
#include "console.h"
#include "disque.h"
#include "interruptions.h"
#include "compteur.h"
#include "memoire.h"
#include "pci.h"
#include "souris.h"

static char texte[2048];
static uint32_t n;
static uint32_t ram_mo;

static void dire(const char *s) {
    while (*s && n < sizeof texte - 1) texte[n++] = *s++;
    texte[n] = 0;
}

static void nombre(uint32_t v) {
    char c[11];
    int i = 10;
    c[i] = 0;
    do { c[--i] = (char)('0' + v % 10); v /= 10; } while (v);
    dire(c + i);
}

static void hexa(uint16_t v) {
    char c[5] = { 0 };
    for (int i = 0; i < 4; i++) c[i] = "0123456789abcdef"[v >> (12 - 4 * i) & 15];
    dire(c);
}

void materiel_memoire(const struct multiboot_info *mbi) {
    uint64_t total = 0;
    if (mbi->drapeaux & MB_DRAPEAU_CARTE_MEM)
        for (uint32_t pos = 0; pos < mbi->carte_longueur; ) {
            const struct multiboot_carte *e = (const struct multiboot_carte *)PHYS(mbi->carte_adresse + pos);
            if (e->type == MB_MEM_DISPONIBLE) total += e->longueur;
            pos += e->taille + 4;
        }
    else total = (uint64_t)mbi->mem_haute * 1024;
    ram_mo = (uint32_t)(total >> 20);
}

static void processeur(void) {
    uint32_t r[13], a, b, c, d;
    __asm__ volatile ("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(0x80000000u));
    dire("  Processeur : ");
    if (a >= 0x80000004u && a <= 0x8000FFFFu) {
        for (uint32_t i = 0; i < 3; i++)
            __asm__ volatile ("cpuid" : "=a"(r[i * 4]), "=b"(r[i * 4 + 1]), "=c"(r[i * 4 + 2]), "=d"(r[i * 4 + 3]) : "a"(0x80000002u + i));
        r[12] = 0;
        const char *s = (const char *)r;
        while (*s == ' ') s++;
        dire(s);
    } else dire("sans nom");
    dire("\n");
}

static const char *marque(uint16_t vendeur) {
    switch (vendeur) {
    case 0x10DE: return "NVIDIA";
    case 0x1002: case 0x1022: return "AMD";
    case 0x8086: return "Intel";
    case 0x10EC: return "Realtek";
    case 0x14E4: return "Broadcom";
    case 0x168C: return "Qualcomm Atheros";
    case 0x1234: case 0x1AF4: case 0x1B36: return "QEMU";
    }
    return "marque inconnue";
}

/* Les cartes d'une classe ; sous_classe -1 : toutes. Rend combien. */
static int cartes(uint8_t classe, int sous_classe, const char *nom, const char *suite) {
    int vues = 0;
    for (int i = 0; i < pci_nombre(); i++) {
        const struct pci_appareil *a = pci_appareil(i);
        if (a->classe != classe || (sous_classe >= 0 && a->sous_classe != sous_classe)) continue;
        vues++;
        dire(nom); dire(marque(a->vendeur)); dire(" ("); hexa(a->vendeur); dire(":"); hexa(a->modele); dire(")"); dire(suite);
    }
    return vues;
}

static void disques(void) {
    int cd = 0, autres = ahci_autres(&cd);
    if (disque_physique_present()) {
        uint32_t mo = disque_physique_secteurs() / 2048;
        dire("  Disque     : "); dire(disque_physique_modele()); dire(", ");
        if (mo >= 10240) { nombre(mo / 1024); dire(" Go"); } else { nombre(mo); dire(" Mo"); }
        dire(disque_physique_verrouille() ? ", VERROUILLÉ (lecture seule)\n" : ", LexCore peut y écrire\n");
    } else dire("  Disque     : aucun que LexCore sache lire\n");
    if (autres) { dire("               et "); nombre((uint32_t)autres); dire(" autre(s) sur les prises SATA, pas touché(s)\n"); }
    if (cd) { dire("               et "); nombre((uint32_t)cd); dire(" lecteur(s) de CD\n"); }
    cartes(0x01, 0x08, "               NVMe : ", ", vu, pas de pilote : pas touché\n");
    cartes(0x01, 0x04, "               RAID : ", ", vu, pas de pilote : pas touché\n");
}

void materiel_ecrire(const char *demarrage) {
    const struct console_ecran *e = console_fb();
    n = 0;
    dire("Le matériel trouvé par LexCore\n");
    dire("  Démarrage  : "); dire(demarrage); dire("\n");
    processeur();
    dire("  Mémoire    : "); nombre(ram_mo); dire(" Mo dans le PC, dont "); nombre(pmm_pages_totales() / 256); dire(" Mo pour les programmes\n");
    dire("  Écran      : ");
    if (e) { nombre(e->largeur); dire(" x "); nombre(e->hauteur); dire(" points\n"); }
    else dire("mode texte\n");
    cartes(0x03, -1, "  Carte      : ", ", sans pilote : l'image du BIOS/UEFI\n");
    disques();
    int c = clavier_reponse();
    dire(c == 2 ? "  Clavier    : il répond (PS/2, ou USB émulé par le BIOS)\n" :
         c == 1 ? "  Clavier    : pas de réponse (essaie-le quand même)\n" :
                  "  Clavier    : AUCUN (ce PC n'a pas de contrôleur PS/2)\n");
    dire(souris_presente() ? (souris_roulette() ? "  Souris     : elle répond, avec roulette\n" : "  Souris     : elle répond\n") :
                             "  Souris     : AUCUNE\n");
    int usb = 0;
    for (int i = 0; i < pci_nombre(); i++) usb += pci_appareil(i)->classe == 0x0C && pci_appareil(i)->sous_classe == 0x03;
    if (usb) { dire("  USB        : "); nombre((uint32_t)usb); dire(" contrôleur(s), pas encore de pilote\n"); }
    cartes(0x02, -1, "  Réseau     : ", ", pas encore de pilote\n");
    dire("  Horloge    : "); dire(compteur_nom()); dire("\n");
}

const char *materiel_texte(uint32_t *longueur) { *longueur = n; return texte; }
