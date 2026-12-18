/* LexCore - le coeur de LexOS
 * kmain : premier code C execute apres boot.S */
#include <stdint.h>
#include "console.h"
#include "interruptions.h"

#define LEXCORE_VERSION "0.1"
#define MULTIBOOT_MAGIE 0x2BADB002

struct multiboot_info {
    uint32_t drapeaux;
    uint32_t mem_basse, mem_haute;   /* en Ko, valides si drapeaux & 1 */
};

static void ok(const char *quoi) {
    console_couleur(VERT_CLAIR, NOIR); kputs("[ OK ] ");
    console_couleur(GRIS_CLAIR, NOIR); kputs(quoi); kputc('\n');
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
    if (mbi->drapeaux & 1)
        kprintf("       Memoire : %u Ko basse, %u Mo haute\n", mbi->mem_basse, mbi->mem_haute / 1024);

    gdt_init();          ok("GDT (segments memoire)");
    idt_init();          ok("IDT (table des interruptions)");
    horloge_init(100);   ok("Horloge (100 Hz)");
    clavier_init();      ok("Clavier");
    __asm__ volatile ("sti");

    uint32_t depart = horloge_ticks();
    while (horloge_ticks() - depart < 50) __asm__ volatile ("hlt");
    ok("Interruptions actives (horloge verifiee)");

    console_couleur(CYAN_CLAIR, NOIR);
    kputs("\nLexCore est pret. Tape au clavier :\n> ");
    console_couleur(BLANC, NOIR);

    for (;;) __asm__ volatile ("hlt");
}
