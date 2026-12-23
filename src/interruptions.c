/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - GDT, IDT, PIC 8259, horloge PIT et clavier PS/2 */
#include "interruptions.h"
#include "console.h"
#include "io.h"
#include "entree.h"
#include "tache.h"
#include "appels.h"
#include "signaux.h"
#include "terminal.h"
#include "clavier.h"
#include "portail.h"
#include "memoire.h"
#include "processus.h"

/* ---------- GDT : segments plats code/donnees noyau ---------- */
struct gdt_entree { uint16_t lim_bas, base_bas; uint8_t base_mil, acces, gran, base_haut; } __attribute__((packed));
struct gdt_ptr    { uint16_t limite; uint32_t base; } __attribute__((packed));

static struct gdt_entree gdt[9];
static struct gdt_ptr gdtp;
extern void gdt_charger(struct gdt_ptr *p);

/* TSS : sert seulement a dire au CPU quelle pile noyau utiliser
 * quand un programme (anneau 3) est interrompu. */
struct tss {
    uint32_t prec, esp0, ss0, esp1, ss1, esp2, ss2, cr3, eip, eflags;
    uint32_t eax, ecx, edx, ebx, esp, ebp, esi, edi;
    uint32_t es, cs, ss, ds, fs, gs, ldt;
    uint16_t piege, iomap;
} __attribute__((packed));
static struct tss tss;

void tss_pile_noyau(uint32_t esp0) { tss.esp0 = esp0; }

static void gdt_poser(int i, uint32_t base, uint32_t lim, uint8_t acces, uint8_t gran);

/* Segment TLS (entree 6) : glibc y range les variables propres au fil d'execution */
void gdt_tls(int i, uint32_t base, uint32_t limite) {
    gdt_poser(GDT_ENTREE_TLS + i, base, limite ? limite : 0xFFFFF, 0xF2, 0xCF);
}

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
    gdt_poser(3, 0, 0xFFFFFFFF, 0xFA, 0xCF);  /* 0x18 code programmes (anneau 3) */
    gdt_poser(4, 0, 0xFFFFFFFF, 0xF2, 0xCF);  /* 0x20 donnees programmes (anneau 3) */
    tss.ss0 = 0x10;
    tss.iomap = sizeof(tss);                  /* aucun port permis aux programmes */
    gdt_poser(5, (uint32_t)&tss, sizeof(tss) - 1, 0x89, 0x00);  /* 0x28 TSS */
    for (int i = 0; i < TLS_ENTREES; i++)     /* 0x33, 0x3B, 0x43 : TLS du thread en cours (%gs, et %fs de Wine) */
        gdt_poser(GDT_ENTREE_TLS + i, 0, 0xFFFFF, 0xF2, 0xCF);
    gdtp.limite = sizeof(gdt) - 1;
    gdtp.base   = (uint32_t)&gdt;
    gdt_charger(&gdtp);
    __asm__ volatile ("ltr %w0" : : "r"(0x28));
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
extern void isr128(void);
extern void isr129(void);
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
    /* int $0x80 : appels systeme, permis depuis l'anneau 3 (comme Linux i386) */
    idt[0x80].base_bas  = (uint32_t)isr128 & 0xFFFF;
    idt[0x80].base_haut = ((uint32_t)isr128 >> 16) & 0xFFFF;
    idt[0x80].selecteur = 0x08;
    idt[0x80].zero      = 0;
    idt[0x80].drapeaux  = 0xEE;
    /* int $0x81 : la porte du monde Windows (les ponts de kernel32), aussi en anneau 3 */
    idt[0x81].base_bas  = (uint32_t)isr129 & 0xFFFF;
    idt[0x81].base_haut = ((uint32_t)isr129 >> 16) & 0xFFFF;
    idt[0x81].selecteur = 0x08;
    idt[0x81].zero      = 0;
    idt[0x81].drapeaux  = 0xEE;
    idtp.limite = sizeof(idt) - 1;
    idtp.base   = (uint32_t)&idt;
    __asm__ volatile ("lidt %0" : : "m"(idtp));
    pic_remapper();
}

int irq_occupee(int irq) { return irq >= 0 && irq < 16 && irqs[irq] != 0; }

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

static uint32_t isr_traiter(struct registres *r);

/* Point d'entree de toutes les interruptions. Renvoie la pile de la tache a
 * reprendre ; isr.S y passe, puis lui livre ses signaux (signaux_livrer). */
uint32_t isr_gestionnaire(struct registres *r) {
    return isr_traiter(r);
}

static int signal_de_faute(uint32_t numero) {
    switch (numero) {
    case 0: case 16: case 19: return SIGFPE;
    case 1: case 3: return SIGTRAP;
    case 6: return SIGILL;
    default: return SIGSEGV;
    }
}

static uint32_t isr_traiter(struct registres *r) {
    if (r->numero == 0x80 || r->numero == 0x81) {
        uint32_t moi = tache_id();
        appels_lacher_tenus();                 /* restes d'un appel qui a cede la main (sched_yield) */
        uint32_t esp = r->numero == 0x80 ? appel_systeme(r) : portail_appel(r);
        if (tache_id() == moi) appels_lacher_tenus();
        return esp;
    }

    if (r->numero == 14 && !(r->code_erreur & 1)) {   /* page absente : peut-etre promise par mmap */
        uint32_t cr2;
        __asm__ volatile ("mov %%cr2, %0" : "=r"(cr2));
        if (cr2 >= ESPACE_UTILISATEUR_DEBUT && cr2 < ESPACE_UTILISATEUR_FIN && tache_processus() &&
            pages_remplir(tache_repertoire(), cr2) == 1)
            return (uint32_t)r;                /* on reprend l'instruction, la page existe */
        /* La copie protegee du noyau a touche une page de programme disparue :
         * pas de panique, copie_sure rend EFAULT (comme la table d'exceptions de Linux) */
        if ((r->cs & 3) == 0 && r->eip == (uint32_t)copie_sure_faute &&
            cr2 >= ESPACE_UTILISATEUR_DEBUT && cr2 < ESPACE_UTILISATEUR_FIN) {
            r->eip = (uint32_t)copie_sure_correction;
            return (uint32_t)r;
        }
    }

    if (r->numero < 32 && (r->cs & 3) == 3) {
        int sig = signal_de_faute(r->numero);
        if (signal_faute(sig)) return (uint32_t)r;     /* le programme a un gestionnaire */
        /* Un programme a fait une faute : on l'arrete, le noyau continue */
        console_couleur(ROUGE_CLAIR, NOIR);
        kprintf("Programme arrete : %s (#%u) : %s a EIP=%08x", tache_nom(), tache_id(), exceptions[r->numero], r->eip);
        if (r->numero == 14) {
            uint32_t cr2;
            __asm__ volatile ("mov %%cr2, %0" : "=r"(cr2));
            kprintf(" (adresse %08x)", cr2);
        }
        const struct carte *c = tache_processus() ? processus_carte(tache_processus(), r->eip) : 0;
        if (c) kprintf(" dans le fichier d'inode %u, decalage %x", c->inode, r->eip - c->debut + c->decalage);
        kprintf("\n  gs=%x fs=%x, dernier appel systeme %u\n", r->gs & 0xFFFF, r->fs & 0xFFFF, tache_dernier_appel());
        console_couleur(GRIS_CLAIR, NOIR);
        tache_terminer_courante(TUE_PAR(sig)); /* comme un "Segmentation fault" Linux */
        return ordonnanceur((uint32_t)r);
    }

    if (r->numero < 32) {
        static int deja;                       /* une faute pendant la panique : on s'arrete net */
        if (deja++) for (;;) __asm__ volatile ("cli; hlt");
        console_panique();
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
        /* Les indices pour comprendre : registres, espace memoire, le haut de la pile
         * (on y trouve les adresses de retour), puis la tache (en dernier : si elle
         * est abimee, lire son nom peut fauter a son tour) */
        uint32_t cr3;
        __asm__ volatile ("mov %%cr3, %0" : "=r"(cr3));
        kprintf("EAX=%08x EBX=%08x ECX=%08x EDX=%08x\nESI=%08x EDI=%08x EBP=%08x ESP=%08x CR3=%08x\n",
                r->eax, r->ebx, r->ecx, r->edx, r->esi, r->edi, r->ebp, r->esp, cr3);
        if ((r->cs & 3) == 0) {
            const uint32_t *pile = &r->esp_utilisateur;
            kprintf("Pile :");
            for (int i = 0; i < 12; i++) kprintf(" %08x", pile[i]);
            kprintf("\n");
        }
        kprintf("Tache #%u (%s), dernier appel systeme %u\n", tache_id(), tache_nom(), tache_dernier_appel());
        for (;;) __asm__ volatile ("cli; hlt");
    }
    if (r->numero == VECTEUR_CEDER)
        return ordonnanceur ? ordonnanceur((uint32_t)r) : (uint32_t)r;

    int irq = (int)r->numero - 32;
    if (irqs[irq]) irqs[irq](r);
    if (irq >= 8) outb(0xA0, 0x20);           /* fin d'interruption (EOI) */
    outb(0x20, 0x20);

    if ((tache_reordonner() || irq == 0) && ordonnanceur) return ordonnanceur((uint32_t)r);   /* preemption */
    return (uint32_t)r;
}

/* ---------- Horloge PIT (IRQ 0) ---------- */
static volatile uint32_t ticks;

static uint32_t diviseur_pit;

/* Le compteur du processeur (TSC) avance toujours, meme interruptions coupees.
 * Une fois etalonne, chaque interruption compte autant de tics que le temps
 * vraiment ecoule : si le noyau a garde les interruptions coupees 1 seconde
 * (le disque), les 100 tics sont rattrapes d'un coup, au lieu d'un seul. */
static uint32_t tsc_par_tic;
static uint64_t tsc_dernier;                   /* le TSC au dernier tic compte */

uint64_t horloge_tsc(void) {
    uint32_t bas, haut;
    __asm__ volatile ("rdtsc" : "=a"(bas), "=d"(haut));
    return (uint64_t)haut << 32 | bas;
}

uint32_t horloge_tsc_par_tic(void) { return tsc_par_tic; }

#define RATTRAPAGE_MAX 100000u                 /* 1000 secondes : au-dela, le TSC a fait n'importe quoi */

static void horloge_tic(struct registres *r) {
    if (!tsc_par_tic) {
        ticks++;
        tache_tic(r);                          /* alarm, setitimer */
        return;
    }
    uint64_t maintenant = horloge_tsc();
    uint32_t n = 0;
    while (maintenant - tsc_dernier >= tsc_par_tic && n < RATTRAPAGE_MAX) { tsc_dernier += tsc_par_tic; n++; }
    if (n == RATTRAPAGE_MAX) tsc_dernier = maintenant;
    for (uint32_t i = 0; i < n; i++) {         /* un tic a la fois : temps processeur, minuteries */
        ticks++;
        tache_tic(r);
    }
}

int horloge_etalonner(void) {
    uint32_t a, b, c, d;
    __asm__ volatile ("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1));
    if (!(d & (1u << 4))) return 0;            /* pas de TSC : on garde un tic par interruption */
    uint32_t t0 = ticks;
    while (ticks == t0) __asm__ volatile ("hlt");          /* juste apres un tic */
    uint64_t debut = horloge_tsc();
    uint32_t t1 = ticks;
    while (ticks - t1 < 50) __asm__ volatile ("hlt");
    uint64_t fin = horloge_tsc();
    uint64_t ecart = fin - debut;
    uint32_t par_tic;
    uint64_t q = 0, reste = 0;                 /* ecart / 50, division posee (pas de division 64 bits) */
    for (int i = 63; i >= 0; i--) {
        reste = (reste << 1) | ((ecart >> i) & 1);
        if (reste >= 50) { reste -= 50; q |= 1ull << i; }
    }
    if (q == 0 || q > 0xFFFFFFFFu) return 0;
    par_tic = (uint32_t)q;
    uint32_t f = irq_couper();
    tsc_dernier = horloge_tsc();               /* on repart de maintenant */
    tsc_par_tic = par_tic;
    irq_restaurer(f);
    return 1;
}

void horloge_init(uint32_t frequence) {
    uint32_t diviseur = 1193182 / frequence;
    diviseur_pit = diviseur;
    outb(0x43, 0x34);                          /* mode 2 : le compteur descend d'un pas regulier */
    outb(0x40, (uint8_t)diviseur);
    outb(0x40, (uint8_t)(diviseur >> 8));
    irq_installer(0, horloge_tic);
}

uint32_t horloge_ticks(void) { return ticks; }

/* Heure fine : le tic en cours et les nanosecondes deja ecoulees dedans, lues dans le
 * compteur du PIT (un pas = 838 ns). Jamais en arriere, meme si le tic deborde pendant
 * la lecture. */
void horloge_precise(uint32_t *tic, uint32_t *ns) {
    static uint32_t dernier_tic, dernier_ns;
    uint32_t f = irq_couper();
    if (tsc_par_tic) {                         /* le TSC : juste meme si des tics attendent d'etre comptes */
        uint64_t ecart = horloge_tsc() - tsc_dernier;
        uint32_t t = ticks;
        while (ecart >= tsc_par_tic) { ecart -= tsc_par_tic; t++; }
        uint32_t par_us = tsc_par_tic / 10000 ? tsc_par_tic / 10000 : 1;   /* un tic = 10 000 us */
        uint32_t e = (uint32_t)ecart;
        uint32_t n = (e / par_us) * 1000 + (e % par_us) * 1000 / par_us;
        if (n > 9999999) n = 9999999;
        if (t < dernier_tic || (t == dernier_tic && n < dernier_ns)) { t = dernier_tic; n = dernier_ns; }
        dernier_tic = t; dernier_ns = n;
        irq_restaurer(f);
        *tic = t;
        *ns = n;
        return;
    }
    outb(0x43, 0x00);                          /* figer le compteur 0 */
    uint32_t bas = inb(0x40), haut = inb(0x40);
    uint32_t t = ticks;
    outb(0x20, 0x0A);                          /* IRR du PIC : un tic attend-il d'etre compte ? */
    int en_attente = inb(0x20) & 1;
    uint32_t compte = bas | haut << 8;
    uint32_t ecoule = compte <= diviseur_pit ? diviseur_pit - compte : 0;
    if (en_attente && ecoule < diviseur_pit / 2) t++;   /* le compteur a deja recommence */
    uint32_t n = ecoule * 838 + ecoule * 95 / 1000;
    if (n > 9999999) n = 9999999;
    if (t < dernier_tic || (t == dernier_tic && n < dernier_ns)) { t = dernier_tic; n = dernier_ns; }
    dernier_tic = t; dernier_ns = n;
    irq_restaurer(f);
    *tic = t;
    *ns = n;
}

/* ---------- Clavier PS/2 (IRQ 1) : le decodage est dans clavier.c ---------- */
static void clavier_touche(struct registres *r) {
    (void)r;
    uint8_t s = inb(0x64);
    if ((s & 0x21) == 0x21) return;            /* un octet de la souris : l'IRQ 12 le prendra */
    clavier_materiel(inb(0x60));
}

/* Vider le tampon du controleur PS/2. Borne : un PC sans ce controleur repond toujours FF,
 * "il y a un octet", et le noyau y resterait pris pour de bon au demarrage. */
void ps2_vider(void) {
    for (int i = 0; i < 256; i++) {
        uint8_t s = inb(0x64);
        if (s == 0xFF || !(s & 1)) return;
        inb(0x60);
    }
}

void clavier_init(void) {
    ps2_vider();
    irq_installer(1, clavier_touche);
}
