/* LexCore - GDT, IDT, PIC, horloge et clavier */
#pragma once
#include <stdint.h>

struct registres {
    uint32_t gs, fs, es, ds;
    uint32_t edi, esi, ebp, esp, ebx, edx, ecx, eax;
    uint32_t numero, code_erreur;
    uint32_t eip, cs, eflags;
};

typedef void (*gestionnaire_irq)(struct registres *r);

/* Vecteur logiciel pour qu'une tache cede le processeur : int $0x30 */
#define VECTEUR_CEDER 48

/* Appele a chaque tic d'horloge et a chaque int $0x30 ; recoit la pile
 * de la tache interrompue et renvoie celle de la tache a reprendre. */
extern uint32_t (*ordonnanceur)(uint32_t esp);

void gdt_init(void);
void idt_init(void);
void irq_installer(int irq, gestionnaire_irq g);

void horloge_init(uint32_t frequence);
uint32_t horloge_ticks(void);

void clavier_init(void);
