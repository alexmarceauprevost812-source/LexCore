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

void gdt_init(void);
void idt_init(void);
void irq_installer(int irq, gestionnaire_irq g);

void horloge_init(uint32_t frequence);
uint32_t horloge_ticks(void);

void clavier_init(void);
