/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - GDT, IDT, PIC, horloge et clavier */
#pragma once
#include <stdint.h>

struct registres {
    uint32_t gs, fs, es, ds;
    uint32_t edi, esi, ebp, esp, ebx, edx, ecx, eax;
    uint32_t numero, code_erreur;
    uint32_t eip, cs, eflags;
    uint32_t esp_utilisateur, ss;   /* empiles seulement si on vient de l'anneau 3 */
};

typedef void (*gestionnaire_irq)(struct registres *r);

/* Vecteur logiciel pour qu'une tache cede le processeur : int $0x30 */
#define VECTEUR_CEDER 48

/* Appele a chaque tic d'horloge et a chaque int $0x30 ; recoit la pile
 * de la tache interrompue et renvoie celle de la tache a reprendre. */
extern uint32_t (*ordonnanceur)(uint32_t esp);

void gdt_init(void);
void tss_pile_noyau(uint32_t esp0);
void gdt_tls(int i, uint32_t base, uint32_t limite_pages);
#define GDT_ENTREE_TLS 6          /* 3 entrees, 6 a 8, comme Linux */
#define TLS_ENTREES    3
void idt_init(void);
void irq_installer(int irq, gestionnaire_irq g);
int  irq_occupee(int irq);                  /* un pilote a deja pris cette ligne ? */

void horloge_init(uint32_t frequence);
uint32_t horloge_ticks(void);
void     horloge_precise(uint32_t *tic, uint32_t *ns);   /* tic + nanosecondes dedans */
/* Choisit le compteur qui mesure le temps (compteur.c). Ensuite, aucun tic n'est plus perdu
 * quand les interruptions sont coupees longtemps : chaque interruption rattrape ceux qui
 * manquent. Rend COMPTEUR_AUCUN s'il n'y en a pas : un tic par interruption. */
int      horloge_etalonner(const char *voulu);
uint64_t horloge_tsc(void);

void clavier_init(void);
int  clavier_reponse(void);                 /* 0 : pas de controleur PS/2 ; 1 : pas de reponse ; 2 : il repond */
void ps2_vider(void);                       /* le tampon du controleur PS/2, meme s'il n'y en a pas */
