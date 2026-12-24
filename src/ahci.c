/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - pilote AHCI (voir ahci.h). Ecrit d'apres la norme publique
 * "Serial ATA AHCI 1.3.1" d'Intel ; les numeros de registres viennent de la. */
#include "ahci.h"
#include "disque.h"
#include "console.h"
#include "pci.h"
#include "io.h"
#include "memoire.h"
#include "interruptions.h"
#include "tache.h"

/* Registres de la carte (HBA), a l'adresse du BAR 5 ("ABAR") */
#define HBA_CAP   0x00
#define HBA_GHC   0x04          /* bit 31 : mode AHCI */
#define HBA_IS    0x08
#define HBA_PI    0x0C          /* ports presents : un bit par port */
#define HBA_CAP2  0x24
#define HBA_BOHC  0x28          /* passage du BIOS au systeme */
#define GHC_AE    0x80000000u

/* Registres d'un port : 0x100 + numero * 0x80 */
#define P_CLB   0x00            /* liste des commandes (adresse physique) */
#define P_CLBU  0x04
#define P_FB    0x08            /* ou la carte depose les reponses du disque (FIS) */
#define P_FBU   0x0C
#define P_IS    0x10
#define P_IE    0x14
#define P_CMD   0x18
#define P_TFD   0x20            /* etat du disque : BSY, DRQ, ERR */
#define P_SIG   0x24            /* 0x00000101 : un disque SATA */
#define P_SSTS  0x28            /* lien : DET = 3 (appareil la, lien etabli) */
#define P_SERR  0x30
#define P_CI    0x38            /* commandes lancees : un bit par case */

#define CMD_ST   0x0001         /* demarrer le traitement des commandes */
#define CMD_SUD (1u << 1)                       /* demarrer le moteur, alimenter le port */
#define CMD_POD (1u << 2)
#define CMD_FRE  0x0010         /* recevoir les FIS */
#define CMD_FR   0x4000
#define CMD_CR   0x8000
#define TFD_ERR  0x01
#define TFD_DRQ  0x08
#define TFD_BSY  0x80
#define IS_TFES  (1u << 30)     /* erreur du disque */

#define ATA_IDENTIFIER   0xEC
#define ATA_LIRE_DMA48   0x25
#define ATA_ECRIRE_DMA48 0x35
#define ATA_VIDER48      0xEA

#define LOT_SECTEURS  128                       /* 64 Ko par commande */
#define PAGES_TAMPON  (LOT_SECTEURS * 512 / TAILLE_PAGE)
#define ATTENTE_MAX   50000000u

struct entete_commande {                        /* 32 octets, dans la liste des commandes */
    uint16_t options;                           /* longueur du FIS (en mots de 4 octets), W = ecrire */
    uint16_t prdtl;                             /* nombre de morceaux de memoire */
    volatile uint32_t prdbc;                    /* octets transferes (rempli par la carte) */
    uint32_t ctba, ctbau;                       /* la table de la commande */
    uint32_t reserve[4];
};

struct morceau {                                /* PRD : un morceau de memoire physique */
    uint32_t dba, dbau, reserve;
    uint32_t dbc;                               /* octets - 1 */
};

struct table_commande {
    uint8_t cfis[64];                           /* la commande ATA (FIS "hote vers disque") */
    uint8_t acmd[16];
    uint8_t reserve[48];
    struct morceau prdt[PAGES_TAMPON];
};

static volatile uint8_t *hba;                   /* registres de la carte */
static volatile uint8_t *port;                  /* registres du port du disque */
static struct entete_commande *liste;           /* 32 entetes ; on n'utilise que la case 0 */
static struct table_commande *table;
static uint32_t tampon_phys[PAGES_TAMPON];      /* 64 Ko : le disque y copie (DMA) */
static uint32_t secteurs;
static char modele[41];
static int present, sale;

/* L'interruption : la carte previent quand une commande est finie. La tache qui attend
 * s'endort au lieu de faire tourner le processeur en rond, et les autres travaillent. */
static uint32_t masque_port;                    /* le bit de notre port dans HBA_IS */
static int irq_ahci = -1;                       /* ligne d'interruption utilisee (-1 : on boucle) */
static int sans_irq;                            /* "ahci=boucle" sur la ligne du noyau */
static volatile uint32_t is_vu;                 /* P_IS lu et efface par l'interruption */
static volatile uint32_t qui_attend;            /* la tache endormie, + 1 (0 : personne ; kmain porte le numero 0) */
static volatile uint32_t nb_interruptions, nb_sommes;

static inline uint32_t lire(volatile uint8_t *base, uint32_t r) { return *(volatile uint32_t *)(base + r); }
static inline void ecrire(volatile uint8_t *base, uint32_t r, uint32_t v) { *(volatile uint32_t *)(base + r) = v; }

static int attendre_zero(volatile uint8_t *base, uint32_t r, uint32_t masque) {
    for (uint32_t i = 0; i < ATTENTE_MAX; i++) if (!(lire(base, r) & masque)) return 0;
    return -1;
}

static void attendre_commande(void);

static void copier(void *dest, const void *src, uint32_t n) {
    uint32_t *d = dest; const uint32_t *s = src;
    for (uint32_t i = 0; i < n / 4; i++) d[i] = s[i];
}

/* Une commande ATA dans la case 0 ; les donnees passent par le tampon (octets : multiple de 512) */
static int commande_seule(uint8_t cmd, uint32_t lba, uint32_t nombre, int ecrire_disque);

/* 30 secondes, comme Linux : un FLUSH peut etre long (un vrai disque qui range son cache,
 * ou QEMU dont l'hote est tres charge). Avant la v0.36, 5 s : sous charge, la commande
 * etait abandonnee pendant qu'elle tournait encore. La suivante prenait la meme case,
 * la carte travaillait sur les deux, et ext2 recevait de mauvais blocs (bitmaps fausses). */
#define DELAI_COMMANDE 3000                     /* en tics de 10 ms */
#define P_SCTL  0x2C                            /* controle du lien : DET = 1 pour un COMRESET */
static uint32_t nb_remises;
static void arreter_port(void);

/* Une commande qui ne finit pas, ou une erreur : arreter le port annule tout ce qui est en
 * cours (la carte n'ecrit plus en memoire derriere nous), puis il repart pour la suivante
 * (AHCI 1.3, 6.2.2). Si le disque reste occupe, ou s'il n'a pas repondu (lien), un COMRESET
 * le remet a zero, comme Linux. Sans lui, apres un delai depasse, TFD ne dit pas toujours
 * que le disque travaille encore (QEMU), et la commande suivante "finit" sans rien faire. */
static void remettre_port(const char *pourquoi, uint8_t cmd, int lien) {
    kprintf("Disque : commande %x %s ; le port AHCI est remis a zero\n", cmd, pourquoi);
    nb_remises++;
    arreter_port();
    ecrire(port, P_SERR, 0xFFFFFFFFu);
    ecrire(port, P_IS, 0xFFFFFFFFu);
    if (lien || (lire(port, P_TFD) & (TFD_BSY | TFD_DRQ))) {
        ecrire(port, P_SCTL, (lire(port, P_SCTL) & ~0xFu) | 1);
        for (volatile uint32_t i = 0; i < 1000000; i++) { }          /* au moins 1 ms */
        ecrire(port, P_SCTL, lire(port, P_SCTL) & ~0xFu);
        for (uint32_t i = 0; i < ATTENTE_MAX && (lire(port, P_SSTS) & 0xF) != 3; i++) { }
        ecrire(port, P_SERR, 0xFFFFFFFFu);
    }
    ecrire(port, P_CMD, lire(port, P_CMD) | CMD_FRE);
    attendre_zero(port, P_TFD, TFD_BSY | TFD_DRQ);
    ecrire(port, P_CMD, lire(port, P_CMD) | CMD_ST);
}

uint32_t ahci_remises(void) { return nb_remises; }

#define SANS_REPONSE (-2)

/* Une commande sans reponse est refaite une fois, le lien remis a zero (lire, ecrire les
 * memes octets ou vider deux fois ne change rien). Un refus du disque, lui, est definitif.
 * Lancer et attendre d'un seul bloc, interruptions coupees : l'interruption de fin ne
 * peut pas arriver entre le depart et le moment ou la tache s'endort. */
static int commande(uint8_t cmd, uint32_t lba, uint32_t nombre, int ecrire_disque) {
    /* Le verrou des vrais PC, au seul endroit par ou tout passe : disque verrouille, il n'y a
     * que "qui es-tu ?" et "lire" qui partent (une liste de ce qui est permis, pas l'inverse). */
    if (cmd != ATA_IDENTIFIER && cmd != ATA_LIRE_DMA48 && !disque_physique_permis()) return -1;
    uint32_t f = irq_couper();
    int r = commande_seule(cmd, lba, nombre, ecrire_disque);
    if (r == SANS_REPONSE) {
        r = commande_seule(cmd, lba, nombre, ecrire_disque);
        kprintf("Disque : commande %x refaite : %s\n", cmd, r == 0 ? "reussie" : "sans succes");
    }
    irq_restaurer(f);
    return r < 0 ? -1 : 0;
}

static int commande_seule(uint8_t cmd, uint32_t lba, uint32_t nombre, int ecrire_disque) {
    uint32_t octets = nombre * 512, pages = (octets + TAILLE_PAGE - 1) / TAILLE_PAGE;
    if (attendre_zero(port, P_TFD, TFD_BSY | TFD_DRQ) < 0) {
        remettre_port("occupe avant la commande", cmd, 1);
        if (attendre_zero(port, P_TFD, TFD_BSY | TFD_DRQ) < 0) return -1;
    }
    ecrire(port, P_IS, 0xFFFFFFFFu);
    is_vu = 0;

    uint8_t *f = table->cfis;
    for (int i = 0; i < 64; i++) f[i] = 0;
    f[0] = 0x27;                                /* FIS "hote vers disque" */
    f[1] = 0x80;                                /* c'est une commande */
    f[2] = cmd;
    f[4] = (uint8_t)lba; f[5] = (uint8_t)(lba >> 8); f[6] = (uint8_t)(lba >> 16);
    f[7] = 0x40;                                /* adresse LBA */
    f[8] = (uint8_t)(lba >> 24);
    f[12] = (uint8_t)nombre; f[13] = (uint8_t)(nombre >> 8);

    uint32_t reste = octets;
    for (uint32_t i = 0; i < pages; i++) {
        uint32_t n = reste > TAILLE_PAGE ? TAILLE_PAGE : reste;
        table->prdt[i].dba = tampon_phys[i];
        table->prdt[i].dbau = 0;
        table->prdt[i].reserve = 0;
        table->prdt[i].dbc = n - 1;
        reste -= n;
    }
    liste[0].options = (uint16_t)(5 | (ecrire_disque ? 0x40 : 0));   /* 5 mots de 4 octets */
    liste[0].prdtl = (uint16_t)pages;
    liste[0].prdbc = 0;
    __asm__ volatile ("" : : : "memory");

    ecrire(port, P_CI, 1);                      /* c'est parti : la carte fait tout le travail */
    attendre_commande();
    if (lire(port, P_CI) & 1) {                 /* toujours en cours : l'annuler avant toute autre */
        remettre_port("sans reponse en 30 s", cmd, 1);
        return SANS_REPONSE;
    }
    if (((is_vu | lire(port, P_IS)) & IS_TFES) || (lire(port, P_TFD) & TFD_ERR)) {
        remettre_port("erreur du disque", cmd, 0);    /* AHCI : apres une erreur, le port doit repartir */
        return -1;
    }
    if (liste[0].prdbc != octets) {             /* "finie", mais la carte n'a pas tout transfere */
        remettre_port("finie sans ses donnees", cmd, 1);
        return SANS_REPONSE;
    }
    return 0;
}

static void ahci_interruption(struct registres *r) {
    (void)r;
    if (!(lire(hba, HBA_IS) & masque_port)) return;   /* la ligne est peut-etre partagee */
    uint32_t is = lire(port, P_IS);
    ecrire(port, P_IS, is);                     /* effacer d'abord le port, puis la carte */
    ecrire(hba, HBA_IS, masque_port);
    is_vu |= is;
    nb_interruptions++;
    if (qui_attend) tache_reveiller_vite(qui_attend - 1);
}

/* Attendre la fin de la commande de la case 0. Endormi si on peut (l'interruption nous
 * reveille ; au plus 20 ms par somme au cas ou elle se perdrait), sinon en boucle. */
static void attendre_commande(void) {
    uint32_t f = irq_couper();
    if (irq_ahci >= 0 && tache_peut_dormir()) {
        uint32_t debut = horloge_ticks();
        while ((lire(port, P_CI) & 1) && !((is_vu | lire(port, P_IS)) & IS_TFES) &&
               horloge_ticks() - debut < DELAI_COMMANDE) {
            qui_attend = tache_id() + 1;
            nb_sommes++;
            tache_dormir(20);
            qui_attend = 0;
        }
    } else {
        uint32_t i = 0;
        while ((lire(port, P_CI) & 1) && !(lire(port, P_IS) & IS_TFES) && i < ATTENTE_MAX) i++;
    }
    irq_restaurer(f);
}

void ahci_sans_interruption(void) { sans_irq = 1; }
int  ahci_irq(void) { return irq_ahci; }
uint32_t ahci_interruptions(void) { return nb_interruptions; }
uint32_t ahci_sommes(void) { return nb_sommes; }

static void arreter_port(void) {
    ecrire(port, P_CMD, lire(port, P_CMD) & ~CMD_ST);
    attendre_zero(port, P_CMD, CMD_CR);
    ecrire(port, P_CMD, lire(port, P_CMD) & ~CMD_FRE);
    attendre_zero(port, P_CMD, CMD_FR);
}

/* Reveiller un port et lire sa signature. Un micrologiciel UEFI remet la carte a zero en
 * partant : le lien est coupe et la signature perdue (FFFFFFFF). Le BIOS, lui, laisse le port
 * pret. On rallume donc le lien (COMRESET) quand il le faut ; la signature arrive avec le
 * premier message du disque, que la carte range dans notre memoire (FRE). Rien n'est ecrit
 * sur le disque. Un port vide coute un dixieme de seconde. */
static int reveiller_port(uint32_t page_liste) {
    arreter_port();
    ecrire(port, P_CLB, page_liste);
    ecrire(port, P_CLBU, 0);
    ecrire(port, P_FB, page_liste + 0x400);
    ecrire(port, P_FBU, 0);
    ecrire(port, P_IE, 0);                      /* on attend la fin nous-memes */
    ecrire(port, P_SERR, 0xFFFFFFFFu);
    ecrire(port, P_CMD, lire(port, P_CMD) | CMD_FRE | CMD_SUD | CMD_POD);
    if ((lire(port, P_SSTS) & 0xF) != 3 || lire(port, P_SIG) == 0xFFFFFFFFu) {
        ecrire(port, P_SCTL, (lire(port, P_SCTL) & ~0xFu) | 1);
        tache_dormir(10);                       /* au moins 1 ms */
        ecrire(port, P_SCTL, lire(port, P_SCTL) & ~0xFu);
        for (int i = 0; i < 10 && (lire(port, P_SSTS) & 0xF) != 3; i++) tache_dormir(10);
    }
    if ((lire(port, P_SSTS) & 0xF) == 3) {      /* quelqu'un est la : un disque peut mettre 10 s a tourner */
        for (int i = 0; i < 1000 && ((lire(port, P_TFD) & TFD_BSY) || lire(port, P_SIG) == 0xFFFFFFFFu); i++)
            tache_dormir(10);
        ecrire(port, P_SERR, 0xFFFFFFFFu);
        ecrire(port, P_IS, 0xFFFFFFFFu);
        if (lire(port, P_SIG) == 0x00000101) return 1;               /* un disque (pas un lecteur de CD) */
    }
    arreter_port();
    return 0;
}

int ahci_init(void) {
    const struct pci_appareil *a = pci_chercher(0x01, 0x06, 0x01);
    if (!a || (a->bar[5] & 1) || !(a->bar[5] & ~0xFu)) return -1;   /* le BAR 5 doit etre en memoire */
    /* bit 1 : memoire ; bit 2 : bus master (la carte ecrit en RAM) ; bit 10 : pas d'interruption
     * (on l'enleve plus bas si la ligne d'interruption est utilisable) */
    pci_ecrire16(a, 0x04, (uint16_t)(pci_lire16(a, 0x04) | 0x0006 | 0x0400));
    hba = (volatile uint8_t *)pages_mmio(a->bar[5] & ~0xFu, 0x1100);
    if (!hba) return -1;

    if ((lire(hba, HBA_CAP2) & 1) && (lire(hba, HBA_BOHC) & 1)) {     /* le BIOS la tient : la demander */
        ecrire(hba, HBA_BOHC, lire(hba, HBA_BOHC) | 2);
        attendre_zero(hba, HBA_BOHC, 1);
    }
    ecrire(hba, HBA_GHC, lire(hba, HBA_GHC) | GHC_AE);

    uint32_t page_liste = pmm_allouer(), page_table = pmm_allouer();
    if (!page_liste || !page_table) return -1;
    for (uint32_t i = 0; i < PAGES_TAMPON; i++) if (!(tampon_phys[i] = pmm_allouer())) return -1;
    uint32_t *z = PHYS(page_liste), *t = PHYS(page_table);
    for (int i = 0; i < 1024; i++) z[i] = t[i] = 0;
    liste = PHYS(page_liste);                   /* 1 Ko de liste, puis les FIS a +0x400 */
    table = PHYS(page_table);
    liste[0].ctba = page_table;
    liste[0].ctbau = 0;

    uint32_t pi = lire(hba, HBA_PI);
    int trouve = 0;
    for (int n = 0; n < 32 && !trouve; n++) {
        if (!(pi & (1u << n))) continue;
        port = hba + 0x100 + n * 0x80;
        masque_port = 1u << n;
        trouve = reveiller_port(page_liste);
    }
    if (!trouve) {                              /* aucun disque : tout rendre */
        port = 0;
        pmm_liberer(page_liste); pmm_liberer(page_table);
        for (uint32_t i = 0; i < PAGES_TAMPON; i++) pmm_liberer(tampon_phys[i]);
        return -1;
    }
    if (attendre_zero(port, P_TFD, TFD_BSY | TFD_DRQ) < 0) return -1;
    ecrire(port, P_CMD, lire(port, P_CMD) | CMD_ST);

    if (commande(ATA_IDENTIFIER, 0, 1, 0) < 0) return -1;
    const uint16_t *id = PHYS(tampon_phys[0]);
    if (id[83] & (1 << 10)) secteurs = id[100] | ((uint32_t)id[101] << 16);   /* LBA48 */
    else secteurs = id[60] | ((uint32_t)id[61] << 16);
    if (id[103] || id[102]) secteurs = 0xFFFFFFFFu;                            /* plus de 2 To : on s'arrete la */
    for (int i = 0; i < 20; i++) {
        modele[i * 2] = (char)(id[27 + i] >> 8);
        modele[i * 2 + 1] = (char)(id[27 + i] & 0xFF);
    }
    for (int i = 39; i >= 0 && modele[i] == ' '; i--) modele[i] = 0;
    present = secteurs > 0;

    /* L'interruption, si la ligne est libre (3 a 15, pas deja prise par un autre pilote) */
    if (present && !sans_irq && a->irq >= 3 && a->irq <= 15 && !irq_occupee(a->irq)) {
        ecrire(port, P_IS, 0xFFFFFFFFu);
        ecrire(hba, HBA_IS, 0xFFFFFFFFu);
        ecrire(port, P_IE, 0x7DC000FFu & ~0x80u);   /* fin de commande (DHRS) et toutes les erreurs */
        irq_installer(a->irq, ahci_interruption);
        ecrire(hba, HBA_GHC, lire(hba, HBA_GHC) | 2);          /* GHC.IE : la carte peut interrompre */
        pci_ecrire16(a, 0x04, (uint16_t)(pci_lire16(a, 0x04) & ~0x0400));
        irq_ahci = a->irq;
    }
    return present ? 0 : -1;
}

uint32_t ahci_secteurs(void) { return secteurs; }
const char *ahci_modele(void) { return modele; }

int ahci_autres(int *cd) {
    int autres = 0;
    for (int n = 0; hba && n < 32; n++) {
        volatile uint8_t *p = hba + 0x100 + n * 0x80;
        if (!(lire(hba, HBA_PI) & (1u << n)) || p == port || (lire(p, P_SSTS) & 0xF) != 3) continue;
        if (lire(p, P_SIG) == 0xEB140101u) ++*cd;               /* un lecteur de CD (ATAPI) */
        else autres++;
    }
    return autres;
}

int ahci_lire(uint32_t lba, uint32_t nombre, void *tampon) {
    if (!present || lba + nombre > secteurs || lba + nombre < lba) return -1;
    uint8_t *p = tampon;
    int res = 0;
    uint32_t f = irq_couper();                  /* une seule commande a la fois */
    for (uint32_t fait = 0; fait < nombre && res == 0; ) {
        uint32_t lot = nombre - fait > LOT_SECTEURS ? LOT_SECTEURS : nombre - fait;
        res = commande(ATA_LIRE_DMA48, lba + fait, lot, 0);
        for (uint32_t i = 0; res == 0 && i * TAILLE_PAGE < lot * 512; i++) {
            uint32_t n = lot * 512 - i * TAILLE_PAGE;
            copier(p + i * TAILLE_PAGE, PHYS(tampon_phys[i]), n > TAILLE_PAGE ? TAILLE_PAGE : n);
        }
        p += lot * 512;
        fait += lot;
    }
    irq_restaurer(f);
    return res;
}

int ahci_ecrire(uint32_t lba, uint32_t nombre, const void *tampon) {
    if (!present || lba + nombre > secteurs || lba + nombre < lba) return -1;
    const uint8_t *p = tampon;
    int res = 0;
    uint32_t f = irq_couper();
    for (uint32_t fait = 0; fait < nombre && res == 0; ) {
        uint32_t lot = nombre - fait > LOT_SECTEURS ? LOT_SECTEURS : nombre - fait;
        for (uint32_t i = 0; i * TAILLE_PAGE < lot * 512; i++) {
            uint32_t n = lot * 512 - i * TAILLE_PAGE;
            copier(PHYS(tampon_phys[i]), p + i * TAILLE_PAGE, n > TAILLE_PAGE ? TAILLE_PAGE : n);
        }
        res = commande(ATA_ECRIRE_DMA48, lba + fait, lot, 1);
        p += lot * 512;
        fait += lot;
    }
    sale = 1;
    irq_restaurer(f);
    return res;
}

int ahci_vider(void) {
    if (!present) return -1;
    uint32_t f = irq_couper();
    int res = 0;
    if (sale) {
        res = commande(ATA_VIDER48, 0, 0, 0);
        if (res == 0) sale = 0;
    }
    irq_restaurer(f);
    return res;
}
