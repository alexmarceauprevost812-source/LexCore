/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - la souris absolue des machines virtuelles (vmmouse).
 *
 * QEMU (et VMware) ecoutent le port 0x5658 : un "in" avec le mot magique dans EAX et une
 * commande dans ECX n'est pas une vraie lecture, c'est une question a la machine virtuelle.
 * Chaque geste y laisse 4 mots (etat et boutons, x, y, roulette), et la souris PS/2 envoie
 * un faux paquet pour lever l'IRQ 12 : c'est lui qui nous dit de venir lire.
 *
 * Un vrai PC n'a rien a ce port. On n'y touche donc que si le processeur dit lui-meme qu'il
 * est virtuel (CPUID 1, bit 31 d'ECX). */
#include "vmmouse.h"

#define MAGIE        0x564D5868u
#define PORT         0x5658u
#define CMD_VERSION  10u
#define CMD_DONNEES  39u
#define CMD_ETAT     40u
#define CMD_ORDRE    41u
#define ALLUMER      0x45414552u
#define IDENTITE     0x3442554Au                   /* ce que l'appareil repond une fois allume */
#define ABSOLUE      0x53424152u
#define RELATIF      0x00010000u                   /* dans l'etat : un petit pas, pas une position */

static uint32_t demander(uint32_t commande, uint32_t arg, uint32_t *b, uint32_t *c, uint32_t *d) {
    uint32_t a = MAGIE, rb = arg, rc = commande, rd = PORT;
    __asm__ volatile ("inl %%dx, %%eax" : "+a"(a), "+b"(rb), "+c"(rc), "+d"(rd) : : "esi", "edi", "memory");
    if (b) *b = rb;
    if (c) *c = rc;
    if (d) *d = rd;
    return a;
}

int vmmouse_activer(void) {
    uint32_t a, b, c, d;
    __asm__ volatile ("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1));
    if (!(c >> 31)) return 0;                      /* un vrai processeur */
    demander(CMD_VERSION, ~MAGIE, &b, 0, 0);
    if (b != MAGIE) return 0;                      /* personne ne repond (VirtualBox, par exemple) */
    demander(CMD_ORDRE, ALLUMER, 0, 0, 0);
    if ((demander(CMD_ETAT, 0, 0, 0, 0) & 0xFFFF) == 0) return 0;
    if (demander(CMD_DONNEES, 1, 0, 0, 0) != IDENTITE) return 0;
    demander(CMD_ORDRE, ABSOLUE, 0, 0, 0);
    return 1;
}

int vmmouse_lire(struct vmmouse_paquet *p) {
    for (;;) {
        uint32_t etat = demander(CMD_ETAT, 0, 0, 0, 0), x, y, z;
        if ((etat & 0xFFFF0000u) == 0xFFFF0000u || (etat & 3)) {   /* erreur, ou on a perdu le fil : on repart a neuf */
            vmmouse_activer();
            return 0;
        }
        if ((etat & 0xFFFF) < 4) return 0;
        uint32_t s = demander(CMD_DONNEES, 4, &x, &y, &z);
        if (s & RELATIF) continue;
        p->x = x > 65535 ? 65535 : x;
        p->y = y > 65535 ? 65535 : y;
        p->boutons = (uint8_t)((s >> 5 & 1) | (s >> 4 & 1) << 1 | (s >> 3 & 1) << 2);
        p->roulette = (int8_t)(uint8_t)z;
        return 1;
    }
}
