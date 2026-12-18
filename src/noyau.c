/* LexCore - le coeur de LexOS
 * kmain : premier code C execute apres boot.S */
#include <stdint.h>
#include "console.h"
#include "interruptions.h"
#include "memoire.h"
#include "multiboot.h"
#include "tache.h"

#define LEXCORE_VERSION "0.3"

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

/* ---------- Essais du multitache ---------- */
static volatile int compteurs[3], terminees, arret;
static volatile uint32_t occupation;

static void travailleur(void *arg) {
    int n = (int)arg;
    for (int i = 0; i < 5; i++) { compteurs[n]++; tache_dormir(20); }
    terminees++;                               /* puis retour : la tache se termine seule */
}

static void gourmande(void *arg) {
    (void)arg;
    while (!arret) occupation++;               /* ne cede jamais : seule la preemption peut l'arreter */
}

static void attendre_ticks(uint32_t n) {
    uint32_t d = horloge_ticks();
    while (horloge_ticks() - d < n) { }
}

static void essais_multitache(void) {
    size_t tas_avant = tas_utilise();
    uint32_t nb_avant = tache_nombre();

    for (int i = 0; i < 3; i++) tache_creer("travailleur", travailleur, (void *)i);
    verifier(tache_nombre() == nb_avant + 3, "Taches : creation de 3 travailleurs");
    uint32_t d = horloge_ticks();
    while (terminees < 3 && horloge_ticks() - d < 300) tache_dormir(10);
    verifier(terminees == 3 && compteurs[0] == 5 && compteurs[1] == 5 && compteurs[2] == 5,
             "Taches : les 3 tournent en parallele et dorment");

    tache_creer("gourmande", gourmande, 0);
    attendre_ticks(20);                        /* le noyau ne cede pas non plus */
    uint32_t vu = occupation;
    attendre_ticks(20);
    verifier(vu > 0 && occupation > vu, "Preemption : l'horloge partage le processeur");
    arret = 1;

    tache_dormir(50);                          /* laisser l'ordonnanceur ramasser les taches finies */
    verifier(tache_nombre() == nb_avant, "Taches terminees : retirees de la liste");
    verifier(tas_utilise() == tas_avant, "Taches terminees : piles liberees, rien ne fuit");
}

/* Horloge affichee en haut a droite, par sa propre tache */
static void tache_horloge(void *arg) {
    (void)arg;
    for (;;) {
        uint32_t s = horloge_ticks() / 100;
        char txt[] = " 00:00:00 ";
        txt[1] = (char)('0' + (s / 36000) % 10); txt[2] = (char)('0' + (s / 3600) % 10);
        txt[4] = (char)('0' + (s / 600) % 6);    txt[5] = (char)('0' + (s / 60) % 10);
        txt[7] = (char)('0' + (s / 10) % 6);     txt[8] = (char)('0' + s % 10);
        console_ecrire_a(70, 0, txt, NOIR, JAUNE);
        tache_dormir(200);
    }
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

    tache_init();        ok("Multitache (ordonnanceur tourniquet, 10 ms)");
    essais_multitache();
    tache_creer("horloge", tache_horloge, 0);
    kputs("\nTaches en cours :\n");
    tache_lister();

    if (echecs) {
        console_couleur(ROUGE_CLAIR, NOIR);
        kprintf("\n%d essai(s) en echec.\n", echecs);
    }
    console_couleur(CYAN_CLAIR, NOIR);
    kputs("\nLexCore est pret. Tape au clavier :\n> ");
    console_couleur(BLANC, NOIR);

    for (;;) __asm__ volatile ("hlt");
}
