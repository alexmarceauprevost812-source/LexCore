/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - le bus PCI (voir pci.h) */
#include "pci.h"
#include "io.h"
#include "console.h"

#define PCI_ADRESSE 0xCF8
#define PCI_DONNEE  0xCFC

static struct pci_appareil appareils[PCI_MAX];
static int nombre;

static uint32_t lire_brut(uint8_t bus, uint8_t app, uint8_t fonc, uint8_t decalage) {
    uint32_t f = irq_couper();                  /* adresse puis donnee : sans etre coupe */
    outl(PCI_ADRESSE, 0x80000000u | (uint32_t)bus << 16 | (uint32_t)app << 11 |
                      (uint32_t)fonc << 8 | (decalage & 0xFC));
    uint32_t v = inl(PCI_DONNEE);
    irq_restaurer(f);
    return v;
}

static void ecrire_brut(uint8_t bus, uint8_t app, uint8_t fonc, uint8_t decalage, uint32_t v) {
    uint32_t f = irq_couper();
    outl(PCI_ADRESSE, 0x80000000u | (uint32_t)bus << 16 | (uint32_t)app << 11 |
                      (uint32_t)fonc << 8 | (decalage & 0xFC));
    outl(PCI_DONNEE, v);
    irq_restaurer(f);
}

uint32_t pci_lire32(const struct pci_appareil *a, uint8_t d) { return lire_brut(a->bus, a->app, a->fonc, d); }
void pci_ecrire32(const struct pci_appareil *a, uint8_t d, uint32_t v) { ecrire_brut(a->bus, a->app, a->fonc, d, v); }

uint16_t pci_lire16(const struct pci_appareil *a, uint8_t d) {
    return (uint16_t)(pci_lire32(a, d) >> ((d & 2) * 8));
}

void pci_ecrire16(const struct pci_appareil *a, uint8_t d, uint16_t v) {
    uint32_t ancien = pci_lire32(a, d), decale = (d & 2) * 8;
    pci_ecrire32(a, d, (ancien & ~(0xFFFFu << decale)) | (uint32_t)v << decale);
}

static void ajouter(uint8_t bus, uint8_t app, uint8_t fonc, uint32_t id) {
    if (nombre >= PCI_MAX) return;
    struct pci_appareil *a = &appareils[nombre++];
    a->bus = bus; a->app = app; a->fonc = fonc;
    a->vendeur = (uint16_t)id;
    a->modele = (uint16_t)(id >> 16);
    uint32_t c = lire_brut(bus, app, fonc, 0x08);
    a->revision = (uint8_t)c;
    a->interface = (uint8_t)(c >> 8);
    a->sous_classe = (uint8_t)(c >> 16);
    a->classe = (uint8_t)(c >> 24);
    uint32_t type = (lire_brut(bus, app, fonc, 0x0C) >> 16) & 0x7F;
    for (int i = 0; i < 6; i++) a->bar[i] = type == 0 ? lire_brut(bus, app, fonc, (uint8_t)(0x10 + 4 * i)) : 0;
    a->irq = (uint8_t)lire_brut(bus, app, fonc, 0x3C);
}

int pci_init(void) {
    nombre = 0;
    for (uint32_t bus = 0; bus < 256; bus++)
        for (uint8_t app = 0; app < 32; app++) {
            uint32_t id = lire_brut((uint8_t)bus, app, 0, 0);
            if ((id & 0xFFFF) == 0xFFFF) continue;              /* personne a cette place */
            ajouter((uint8_t)bus, app, 0, id);
            if (!(lire_brut((uint8_t)bus, app, 0, 0x0C) & 0x00800000)) continue;   /* une seule fonction */
            for (uint8_t fonc = 1; fonc < 8; fonc++) {
                id = lire_brut((uint8_t)bus, app, fonc, 0);
                if ((id & 0xFFFF) != 0xFFFF) ajouter((uint8_t)bus, app, fonc, id);
            }
        }
    return nombre;
}

int pci_nombre(void) { return nombre; }
const struct pci_appareil *pci_appareil(int i) { return i >= 0 && i < nombre ? &appareils[i] : 0; }

const struct pci_appareil *pci_chercher(uint8_t classe, uint8_t sous_classe, int interface) {
    for (int i = 0; i < nombre; i++)
        if (appareils[i].classe == classe && appareils[i].sous_classe == sous_classe &&
            (interface < 0 || appareils[i].interface == interface))
            return &appareils[i];
    return 0;
}

const char *pci_nom(uint8_t classe, uint8_t sous) {
    switch (classe) {
    case 0x01:
        return sous == 0x01 ? "stockage IDE" : sous == 0x06 ? "stockage SATA (AHCI)" :
               sous == 0x08 ? "stockage NVMe" : sous == 0x00 ? "stockage SCSI" : "stockage";
    case 0x02: return "reseau";
    case 0x03: return "ecran";
    case 0x04: return "son et video";
    case 0x06:
        return sous == 0x00 ? "pont hote" : sous == 0x01 ? "pont ISA" : sous == 0x04 ? "pont PCI" : "pont";
    case 0x0C: return sous == 0x03 ? "USB" : sous == 0x05 ? "SMBus" : "bus serie";
    default:   return "autre";
    }
}

void pci_lister(void) {
    for (int i = 0; i < nombre; i++) {
        const struct pci_appareil *a = &appareils[i];
        kprintf("  %02x:%02x.%u  %04x:%04x  classe %02x.%02x.%02x  %s\n", a->bus, a->app, a->fonc,
                a->vendeur, a->modele, a->classe, a->sous_classe, a->interface, pci_nom(a->classe, a->sous_classe));
    }
}
