/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - le bus PCI : trouver les cartes de l'ordinateur (disque, ecran, reseau...).
 * Chaque carte a un espace de configuration de 256 octets : qui l'a faite (vendeur),
 * quel modele, sa classe (01 = stockage, 03 = ecran, 06 = pont...), et ses BAR, les
 * adresses ou le noyau lui parle. On le lit par les ports 0xCF8 (l'adresse) et
 * 0xCFC (la donnee), le "mecanisme 1" de la norme PCI. */
#ifndef PCI_H
#define PCI_H
#include <stdint.h>

#define PCI_MAX 32

struct pci_appareil {
    uint8_t bus, app, fonc;               /* ou il est branche */
    uint16_t vendeur, modele;
    uint8_t classe, sous_classe, interface, revision;
    uint8_t irq;                          /* ligne d'interruption (0xFF : aucune) */
    uint32_t bar[6];                      /* adresses de base, telles que lues */
};

int pci_init(void);                       /* parcourt le bus ; rend le nombre d'appareils */
int pci_nombre(void);
const struct pci_appareil *pci_appareil(int i);
/* Le premier appareil de cette classe et sous-classe (interface -1 : n'importe laquelle) */
const struct pci_appareil *pci_chercher(uint8_t classe, uint8_t sous_classe, int interface);

uint32_t pci_lire32(const struct pci_appareil *a, uint8_t decalage);
void     pci_ecrire32(const struct pci_appareil *a, uint8_t decalage, uint32_t valeur);
uint16_t pci_lire16(const struct pci_appareil *a, uint8_t decalage);
void     pci_ecrire16(const struct pci_appareil *a, uint8_t decalage, uint16_t valeur);

const char *pci_nom(uint8_t classe, uint8_t sous_classe);   /* "stockage SATA (AHCI)"... */
void pci_lister(void);                                      /* la commande "pci" du shell */

#endif
