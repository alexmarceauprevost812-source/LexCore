/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - le disque : AHCI (DMA) s'il y a une carte AHCI, sinon l'ancien pilote
 * ATA PIO (attente active, sans interruption disque), garde en secours. */
#include "disque.h"
#include "tache.h"
#include "interruptions.h"
#include "io.h"
#include "ahci.h"

static int avec_ahci, pio_force;
void disque_forcer_pio(void) { pio_force = 1; }
const char *disque_pilote(void) { return avec_ahci ? "AHCI, DMA" : "ATA, PIO"; }
int disque_rapide(void) { return avec_ahci; }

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

static int pio_init(void);

int disque_init(void) {
    avec_ahci = 0;
    if (!pio_force && ahci_init() == 0) { avec_ahci = 1; return 0; }
    return pio_init();
}

static int pio_init(void) {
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

uint32_t disque_secteurs(void) { return avec_ahci ? ahci_secteurs() : secteurs; }
const char *disque_modele(void) { return avec_ahci ? ahci_modele() : modele; }

static int sale;                               /* des ecritures pas encore videes du cache du disque */

static void preparer(uint32_t lba, uint32_t nombre, uint8_t cmd) {   /* nombre : 1 a 256 (0 = 256) */
    outb(R_UNITE, (uint8_t)(0xE0 | ((lba >> 24) & 0x0F)));
    outb(R_NOMBRE, (uint8_t)nombre);
    outb(R_LBA0, (uint8_t)lba);
    outb(R_LBA1, (uint8_t)(lba >> 8));
    outb(R_LBA2, (uint8_t)(lba >> 16));
    outb(R_COMMANDE, cmd);
}

static int disque_lire_seul(uint32_t lba, uint32_t nombre, void *tampon) {
    if (avec_ahci) return ahci_lire(lba, nombre, tampon);
    if (!present || lba + nombre > secteurs) return -1;
    uint16_t *p = tampon;
    int res = 0;
    uint32_t f = irq_couper();                 /* un seul acces au disque a la fois */
    for (uint32_t fait = 0; fait < nombre && res == 0; ) {
        uint32_t lot = nombre - fait > 256 ? 256 : nombre - fait;   /* une commande pour tout le lot */
        if (attendre_libre() < 0) { res = -1; break; }
        preparer(lba + fait, lot, CMD_LIRE);
        for (uint32_t s = 0; s < lot; s++, p += 256) {
            pause_400ns();
            if (attendre_donnees() < 0) { res = -1; break; }
            lire_mots(p, 256);
        }
        fait += lot;
    }
    irq_restaurer(f);
    return res;
}

static uint32_t pannes;                 /* essais : ecritures qui doivent encore echouer */
void disque_essai_panne(uint32_t n) { pannes = n; }

static int disque_ecrire_seul(uint32_t lba, uint32_t nombre, const void *tampon) {
    if (pannes) { pannes--; return -1; }
    if (avec_ahci) return ahci_ecrire(lba, nombre, tampon);
    if (!present || lba + nombre > secteurs) return -1;
    const uint16_t *p = tampon;
    int res = 0;
    uint32_t f = irq_couper();
    for (uint32_t fait = 0; fait < nombre && res == 0; ) {
        uint32_t lot = nombre - fait > 256 ? 256 : nombre - fait;
        if (attendre_libre() < 0) { res = -1; break; }
        preparer(lba + fait, lot, CMD_ECRIRE);
        for (uint32_t s = 0; s < lot; s++, p += 256) {
            pause_400ns();
            if (attendre_donnees() < 0) { res = -1; break; }
            ecrire_mots(p, 256);
        }
        fait += lot;
    }
    if (res == 0) res = attendre_libre();
    sale = 1;
    irq_restaurer(f);
    return res;
}

/* Vider le cache du disque (FLUSH CACHE) : comme Linux, seulement pour sync/fsync
 * et toutes les quelques secondes, pas apres chaque secteur (tres lent). */
static int disque_vider_seul(void) {
    if (avec_ahci) return ahci_vider();
    if (!present) return -1;
    uint32_t f = irq_couper();
    int res = 0;
    if (sale) {
        if (attendre_libre() < 0) res = -1;
        else { outb(R_COMMANDE, CMD_VIDER); res = attendre_libre(); }
        if (res == 0) sale = 0;
    }
    irq_restaurer(f);
    return res;
}

/* ---------- Le verrou du disque ----------
 * Une tache qui attend la fin d'une commande AHCI s'endort, et les autres tournent.
 * ext2 (son cache, ses blocs retenus, le superbloc) et les tampons du pilote ne
 * supportent pas deux taches a la fois : un seul entre, les autres attendent leur tour.
 * Le verrou se reprend par la meme tache (ext2 s'appelle lui-meme). */
static uint32_t verrou_tache;           /* qui le tient (numero de tache) */
static uint32_t verrou_profondeur;      /* combien de fois il l'a pris */
static uint32_t verrou_attente;         /* combien attendent */
static uint32_t verrou_contentions;     /* combien de fois quelqu'un a du attendre (essais) */

void disque_prendre(void) {
    uint32_t f = irq_couper();
    uint32_t moi = tache_id();
    while (verrou_profondeur && verrou_tache != moi) {
        verrou_contentions++;
        verrou_attente++;
        tache_attendre_es(tache_es_generation(), &verrou_tache, 20);
        verrou_attente--;
    }
    verrou_tache = moi;
    verrou_profondeur++;
    irq_restaurer(f);
}

void disque_rendre(void) {
    uint32_t f = irq_couper();
    if (verrou_profondeur && verrou_tache == tache_id() && --verrou_profondeur == 0) {
        verrou_tache = 0;
        if (verrou_attente) tache_es_signaler(&verrou_tache);
    }
    irq_restaurer(f);
}

uint32_t disque_contentions(void) { return verrou_contentions; }

int disque_lire(uint32_t lba, uint32_t nombre, void *tampon) {
    disque_prendre(); int r = disque_lire_seul(lba, nombre, tampon); disque_rendre(); return r;
}
int disque_ecrire(uint32_t lba, uint32_t nombre, const void *tampon) {
    disque_prendre(); int r = disque_ecrire_seul(lba, nombre, tampon); disque_rendre(); return r;
}
int disque_vider(void) {
    disque_prendre(); int r = disque_vider_seul(); disque_rendre(); return r;
}
