/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - pilote AHCI : le disque SATA des PC modernes.
 * La carte AHCI (classe PCI 01.06.01) copie elle-meme les donnees entre le disque
 * et la memoire (DMA, "bus master") : le noyau prepare une commande (quoi lire,
 * ou le mettre), la lance d'un seul coup, et attend qu'elle soit finie. L'ancien
 * pilote PIO (disque.c) faisait passer chaque mot de 2 octets par le processeur.
 * Premier disque SATA trouve ; secteurs de 512 octets ; LBA48 (adresses sur 32 bits). */
#pragma once
#include <stdint.h>

int      ahci_init(void);                  /* 0 si une carte AHCI a un disque SATA pret */
uint32_t ahci_secteurs(void);
const char *ahci_modele(void);
int      ahci_autres(int *cd);              /* les autres disques branches, comptes sans leur parler */
int      ahci_lire(uint32_t lba, uint32_t nombre, void *tampon);
int      ahci_ecrire(uint32_t lba, uint32_t nombre, const void *tampon);
int      ahci_vider(void);                 /* FLUSH CACHE EXT */
/* L'interruption de fin de commande (sinon le processeur attend en boucle) */
void     ahci_sans_interruption(void);     /* avant ahci_init : "ahci=boucle" */
int      ahci_irq(void);                   /* ligne utilisee, -1 : on attend en boucle */
uint32_t ahci_interruptions(void);         /* combien la carte en a envoye */
uint32_t ahci_sommes(void);                /* combien de fois une tache s'est endormie sur une commande */
uint32_t ahci_remises(void);    /* commandes annulees (sans reponse ou erreur), port remis a zero */
