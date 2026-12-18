/* LexCore - GDT, IDT, PIC 8259, horloge PIT et clavier PS/2 */
#include "interruptions.h"
#include "console.h"
#include "io.h"
#include "entree.h"

/* ---------- GDT : segments plats code/donnees noyau ---------- */
struct gdt_entree { uint16_t lim_bas, base_bas; uint8_t base_mil, acces, gran, base_haut; } __attribute__((packed));
struct gdt_ptr    { uint16_t limite; uint32_t base; } __attribute__((packed));

static struct gdt_entree gdt[3];
static struct gdt_ptr gdtp;
extern void gdt_charger(struct gdt_ptr *p);

static void gdt_poser(int i, uint32_t base, uint32_t lim, uint8_t acces, uint8_t gran) {
    gdt[i].base_bas  = base & 0xFFFF;
    gdt[i].base_mil  = (base >> 16) & 0xFF;
    gdt[i].base_haut = (base >> 24) & 0xFF;
    gdt[i].lim_bas   = lim & 0xFFFF;
    gdt[i].gran      = (uint8_t)(((lim >> 16) & 0x0F) | (gran & 0xF0));
    gdt[i].acces     = acces;
}

void gdt_init(void) {
    gdt_poser(0, 0, 0, 0, 0);                 /* nul */
    gdt_poser(1, 0, 0xFFFFFFFF, 0x9A, 0xCF);  /* 0x08 code noyau */
    gdt_poser(2, 0, 0xFFFFFFFF, 0x92, 0xCF);  /* 0x10 donnees noyau */
    gdtp.limite = sizeof(gdt) - 1;
    gdtp.base   = (uint32_t)&gdt;
    gdt_charger(&gdtp);
}

/* ---------- PIC : on deplace les IRQ 0-15 vers les vecteurs 32-47 ---------- */
static void pic_remapper(void) {
    uint8_t m1 = inb(0x21), m2 = inb(0xA1);
    outb(0x20, 0x11); io_attendre(); outb(0xA0, 0x11); io_attendre();
    outb(0x21, 32);   io_attendre(); outb(0xA1, 40);   io_attendre();
    outb(0x21, 4);    io_attendre(); outb(0xA1, 2);    io_attendre();
    outb(0x21, 0x01); io_attendre(); outb(0xA1, 0x01); io_attendre();
    (void)m1; (void)m2;
    outb(0x21, 0xFF); outb(0xA1, 0xFF);       /* tout masque ; on demasque a l'installation */
}

static void pic_demasquer(int irq) {
    uint16_t port = irq < 8 ? 0x21 : 0xA1;
    if (irq >= 8) { irq -= 8; outb(0x21, inb(0x21) & ~(1 << 2)); }
    outb(port, inb(port) & ~(1 << irq));
}

/* ---------- IDT ---------- */
struct idt_entree { uint16_t base_bas, selecteur; uint8_t zero, drapeaux; uint16_t base_haut; } __attribute__((packed));
struct idt_ptr    { uint16_t limite; uint32_t base; } __attribute__((packed));

static struct idt_entree idt[256];
static struct idt_ptr idtp;
extern uint32_t isr_table[49];
static gestionnaire_irq irqs[16];
uint32_t (*ordonnanceur)(uint32_t esp);

void idt_init(void) {
    for (int i = 0; i < 49; i++) {
        idt[i].base_bas  = isr_table[i] & 0xFFFF;
        idt[i].base_haut = (isr_table[i] >> 16) & 0xFFFF;
        idt[i].selecteur = 0x08;
        idt[i].zero      = 0;
        idt[i].drapeaux  = 0x8E;              /* present, anneau 0, porte d'interruption */
    }
    idtp.limite = sizeof(idt) - 1;
    idtp.base   = (uint32_t)&idt;
    __asm__ volatile ("lidt %0" : : "m"(idtp));
    pic_remapper();
}

void irq_installer(int irq, gestionnaire_irq g) {
    irqs[irq] = g;
    pic_demasquer(irq);
}

static const char *exceptions[32] = {
    "Division par zero", "Debogage", "NMI", "Point d'arret", "Debordement",
    "Hors limites", "Instruction invalide", "Coprocesseur absent", "Double faute",
    "Segment coprocesseur", "TSS invalide", "Segment absent", "Faute de pile",
    "Protection generale", "Faute de page", "Reserve", "Erreur FPU x87",
    "Alignement", "Verification machine", "Erreur SIMD", "Virtualisation",
    "Protection de controle", "Reserve", "Reserve", "Reserve", "Reserve",
    "Reserve", "Reserve", "Injection hyperviseur", "Communication VMM",
    "Securite", "Reserve"
};

uint32_t isr_gestionnaire(struct registres *r) {
    if (r->numero < 32) {
        console_couleur(BLANC, ROUGE);
        kprintf("\n*** LexCore : PANIQUE ***\nException %u : %s (code %x)\nEIP=%08x CS=%x EFLAGS=%08x\n",
                r->numero, exceptions[r->numero], r->code_erreur, r->eip, r->cs, r->eflags);
        if (r->numero == 14) {
            uint32_t cr2;
            __asm__ volatile ("mov %%cr2, %0" : "=r"(cr2));
            kprintf("Adresse fautive : %08x (%s, %s)\n", cr2,
                    (r->code_erreur & 1) ? "protection" : "page absente",
                    (r->code_erreur & 2) ? "ecriture" : "lecture");
        }
        for (;;) __asm__ volatile ("cli; hlt");
    }
    if (r->numero == VECTEUR_CEDER)
        return ordonnanceur ? ordonnanceur((uint32_t)r) : (uint32_t)r;

    int irq = (int)r->numero - 32;
    if (irqs[irq]) irqs[irq](r);
    if (irq >= 8) outb(0xA0, 0x20);           /* fin d'interruption (EOI) */
    outb(0x20, 0x20);

    if (irq == 0 && ordonnanceur) return ordonnanceur((uint32_t)r);   /* preemption */
    return (uint32_t)r;
}

/* ---------- Horloge PIT (IRQ 0) ---------- */
static volatile uint32_t ticks;

static void horloge_tic(struct registres *r) { (void)r; ticks++; }

void horloge_init(uint32_t frequence) {
    uint32_t diviseur = 1193182 / frequence;
    outb(0x43, 0x36);
    outb(0x40, (uint8_t)diviseur);
    outb(0x40, (uint8_t)(diviseur >> 8));
    irq_installer(0, horloge_tic);
}

uint32_t horloge_ticks(void) { return ticks; }

/* ---------- Clavier PS/2 (IRQ 1), jeu de codes 1, disposition US de base ---------- */
static const char clavier_us[128] = {
    0, 27, '1','2','3','4','5','6','7','8','9','0','-','=','\b',
    '\t','q','w','e','r','t','y','u','i','o','p','[',']','\n',
    0, 'a','s','d','f','g','h','j','k','l',';','\'','`',
    0, '\\','z','x','c','v','b','n','m',',','.','/', 0,
    '*', 0, ' '
};
static const char clavier_us_maj[128] = {
    0, 27, '!','@','#','$','%','^','&','*','(',')','_','+','\b',
    '\t','Q','W','E','R','T','Y','U','I','O','P','{','}','\n',
    0, 'A','S','D','F','G','H','J','K','L',':','"','~',
    0, '|','Z','X','C','V','B','N','M','<','>','?', 0,
    '*', 0, ' '
};
static int majuscule;

static void clavier_touche(struct registres *r) {
    (void)r;
    uint8_t code = inb(0x60);
    if (code == 0x2A || code == 0x36) { majuscule = 1; return; }
    if (code == 0xAA || code == 0xB6) { majuscule = 0; return; }
    if (code & 0x80) return;                  /* touche relachee */
    char c = (majuscule ? clavier_us_maj : clavier_us)[code];
    if (c) entree_ajouter(c);
}

void clavier_init(void) {
    while (inb(0x64) & 1) inb(0x60);          /* vider le tampon */
    irq_installer(1, clavier_touche);
}
