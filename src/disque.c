/* LexCore - pilote ATA PIO (attente active, sans interruption disque) */
#include "disque.h"
#include "io.h"

#define BASE      0x1F0
#define CONTROLE  0x3F6
#define R_DONNEES (BASE + 0)
#define R_ERREUR  (BASE + 1)
#define R_NOMBRE  (BASE + 2)
#define R_LBA0    (BASE + 3)
#define R_LBA1    (BASE + 4)
#define R_LBA2    (BASE + 5)
#define R_UNITE   (BASE + 6)
#define R_ETAT    (BASE + 7)
#define R_COMMANDE (BASE + 7)

#define ETAT_ERR  0x01
#define ETAT_DRQ  0x08
#define ETAT_DF   0x20
#define ETAT_BSY  0x80

#define CMD_LIRE      0x20
#define CMD_ECRIRE    0x30
#define CMD_VIDER     0xE7
#define CMD_IDENTIFIER 0xEC

static uint32_t secteurs;
static char modele[41];
static int present;

static void pause_400ns(void) { for (int i = 0; i < 4; i++) inb(CONTROLE); }

static int attendre_libre(void) {
    for (uint32_t i = 0; i < 1000000; i++) {
        uint8_t e = inb(R_ETAT);
        if (!(e & ETAT_BSY)) return (e & (ETAT_ERR | ETAT_DF)) ? -1 : 0;
    }
    return -1;
}

static int attendre_donnees(void) {
    for (uint32_t i = 0; i < 1000000; i++) {
        uint8_t e = inb(R_ETAT);
        if (e & (ETAT_ERR | ETAT_DF)) return -1;
        if (!(e & ETAT_BSY) && (e & ETAT_DRQ)) return 0;
    }
    return -1;
}

static void lire_mots(uint16_t *dest, int n) {
    __asm__ volatile ("rep insw" : "+D"(dest), "+c"(n) : "d"(R_DONNEES) : "memory");
}

static void ecrire_mots(const uint16_t *src, int n) {
    __asm__ volatile ("rep outsw" : "+S"(src), "+c"(n) : "d"(R_DONNEES) : "memory");
}

int disque_init(void) {
    outb(CONTROLE, 0x02);                      /* pas d'interruption : on attend activement */
    outb(R_UNITE, 0xA0);                       /* maitre */
    pause_400ns();
    if (inb(R_ETAT) == 0xFF) return -1;        /* bus flottant : aucun disque */

    outb(R_NOMBRE, 0); outb(R_LBA0, 0); outb(R_LBA1, 0); outb(R_LBA2, 0);
    outb(R_COMMANDE, CMD_IDENTIFIER);
    if (inb(R_ETAT) == 0) return -1;
    if (attendre_libre() < 0) return -1;
    if (inb(R_LBA1) || inb(R_LBA2)) return -1; /* ATAPI ou SATA : pas pris en charge ici */
    if (attendre_donnees() < 0) return -1;

    uint16_t id[256];
    lire_mots(id, 256);
    secteurs = id[60] | ((uint32_t)id[61] << 16);
    for (int i = 0; i < 20; i++) {             /* le modele est stocke octets inverses */
        modele[i * 2]     = (char)(id[27 + i] >> 8);
        modele[i * 2 + 1] = (char)(id[27 + i] & 0xFF);
    }
    for (int i = 39; i >= 0 && modele[i] == ' '; i--) modele[i] = 0;
    present = 1;
    return 0;
}

uint32_t disque_secteurs(void) { return secteurs; }
const char *disque_modele(void) { return modele; }

static void preparer(uint32_t lba, uint8_t cmd) {
    outb(R_UNITE, (uint8_t)(0xE0 | ((lba >> 24) & 0x0F)));
    outb(R_NOMBRE, 1);
    outb(R_LBA0, (uint8_t)lba);
    outb(R_LBA1, (uint8_t)(lba >> 8));
    outb(R_LBA2, (uint8_t)(lba >> 16));
    outb(R_COMMANDE, cmd);
}

int disque_lire(uint32_t lba, uint32_t nombre, void *tampon) {
    if (!present || lba + nombre > secteurs) return -1;
    uint16_t *p = tampon;
    int res = 0;
    uint32_t f = irq_couper();                 /* un seul acces au disque a la fois */
    for (uint32_t s = 0; s < nombre && res == 0; s++, p += 256) {
        if (attendre_libre() < 0) { res = -1; break; }
        preparer(lba + s, CMD_LIRE);
        pause_400ns();
        if (attendre_donnees() < 0) { res = -1; break; }
        lire_mots(p, 256);
    }
    irq_restaurer(f);
    return res;
}

int disque_ecrire(uint32_t lba, uint32_t nombre, const void *tampon) {
    if (!present || lba + nombre > secteurs) return -1;
    const uint16_t *p = tampon;
    int res = 0;
    uint32_t f = irq_couper();
    for (uint32_t s = 0; s < nombre && res == 0; s++, p += 256) {
        if (attendre_libre() < 0) { res = -1; break; }
        preparer(lba + s, CMD_ECRIRE);
        pause_400ns();
        if (attendre_donnees() < 0) { res = -1; break; }
        ecrire_mots(p, 256);
    }
    if (res == 0) {
        outb(R_COMMANDE, CMD_VIDER);           /* forcer l'ecriture du cache du disque */
        res = attendre_libre();
    }
    irq_restaurer(f);
    return res;
}
