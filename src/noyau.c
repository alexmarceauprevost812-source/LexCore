/* LexCore - le coeur de LexOS
 * kmain : premier code C execute apres boot.S */
#include <stdint.h>
#include "console.h"
#include "interruptions.h"
#include "memoire.h"
#include "multiboot.h"

#define LEXCORE_VERSION "0.2"

static int echecs;

static void ok(const char *quoi) {
    console_couleur(VERT_CLAIR, NOIR); kputs("[ OK ] ");
    console_couleur(GRIS_CLAIR, NOIR); kputs(quoi); kputc('\n');
}

static void verifier(int condition, const char *quoi) {
    if (condition) { ok(quoi); return; }
    echecs++;
    console_couleur(ROUGE_CLAIR, NOIR); kputs("[ECHEC] ");
    console_couleur(GRIS_CLAIR, NOIR); kputs(quoi); kputc('\n');
}

/* Petits essais de la memoire, executes a chaque demarrage */
static void essais_memoire(void) {
    uint32_t a = pmm_allouer(), b = pmm_allouer();
    pmm_liberer(a);
    uint32_t c = pmm_allouer();
    verifier(a && b && a != b && c == a, "Pages physiques : allouer / liberer / reutiliser");
    pmm_liberer(b); pmm_liberer(c);

    verifier(pages_traduire(0xB8000) == 0xB8000, "Pagination : ecran VGA associe a l'identique");

    char *p1 = kmalloc(100);
    int  *p2 = kmalloc(5000 * sizeof(int));
    for (int i = 0; i < 5000; i++) p2[i] = i;
    int somme_ok = 1;
    for (int i = 0; i < 5000; i++) if (p2[i] != i) somme_ok = 0;
    verifier(p1 && p2 && somme_ok, "Tas : kmalloc et ecriture de 20 Ko");

    kfree(p1);
    char *p3 = kmalloc(64);
    verifier(p3 == p1, "Tas : un bloc libere est reutilise");

    uint8_t *gros = kmalloc(256 * 1024);
    for (uint32_t i = 0; i < 256 * 1024; i++) gros[i] = (uint8_t)i;
    verifier(gros && gros[256 * 1024 - 1] == 0xFF, "Tas : agrandissement a 256 Ko");

    kfree(p2); kfree(p3); kfree(gros);
    verifier(tas_utilise() == 0, "Tas : tout est libere, rien ne fuit");
}

void kmain(uint32_t magie, struct multiboot_info *mbi) {
    console_init();

    console_couleur(JAUNE, NOIR);
    kputs("  _                 ____\n"
          " | |    _____  __  / ___|___  _ __ ___\n"
          " | |   / _ \\ \\/ / | |   / _ \\| '__/ _ \\\n"
          " | |__|  __/>  <  | |__| (_) | | |  __/\n"
          " |_____\\___/_/\\_\\  \\____\\___/|_|  \\___|\n\n");
    console_couleur(BLANC, NOIR);
    kprintf("LexCore v%s - le coeur de LexOS\n\n", LEXCORE_VERSION);
    console_couleur(GRIS_CLAIR, NOIR);

    if (magie != MULTIBOOT_MAGIE) {
        console_couleur(ROUGE_CLAIR, NOIR);
        kprintf("Demarrage non Multiboot (magie %08x)\n", magie);
        return;
    }
    ok("Demarrage Multiboot");

    gdt_init();          ok("GDT (segments memoire)");
    idt_init();          ok("IDT (table des interruptions)");

    pmm_init(mbi);
    kprintf("[ OK ] Memoire physique : %u Mo utilisables (%u pages libres)\n",
            pmm_pages_totales() / 256, pmm_pages_libres());
    pages_init();        ok("Pagination activee (memoire virtuelle)");
    tas_init();          ok("Tas du noyau (kmalloc)");
    essais_memoire();

    horloge_init(100);   ok("Horloge (100 Hz)");
    clavier_init();      ok("Clavier");
    __asm__ volatile ("sti");

    uint32_t depart = horloge_ticks();
    while (horloge_ticks() - depart < 50) __asm__ volatile ("hlt");
    ok("Interruptions actives (horloge verifiee)");

    if (echecs) {
        console_couleur(ROUGE_CLAIR, NOIR);
        kprintf("\n%d essai(s) en echec.\n", echecs);
    }
    console_couleur(CYAN_CLAIR, NOIR);
    kputs("\nLexCore est pret. Tape au clavier :\n> ");
    console_couleur(BLANC, NOIR);

    for (;;) __asm__ volatile ("hlt");
}
