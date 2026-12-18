/* LexCore - le coeur de LexOS
 * kmain : premier code C execute apres boot.S */
#include <stdint.h>
#include "console.h"
#include "interruptions.h"
#include "memoire.h"
#include "multiboot.h"
#include "tache.h"
#include "disque.h"
#include "fichiers.h"
#include "entree.h"
#include "shell.h"
#include "processus.h"

#define LEXCORE_VERSION "0.7"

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

/* ---------- Essais du disque et des fichiers ---------- */
static int compte_entrees;
static void compter(const char *nom, const struct fichier_info *i, void *c) { (void)nom; (void)i; (void)c; compte_entrees++; }

static int commence_par(const char *s, const char *debut) {
    while (*debut) if (*s++ != *debut++) return 0;
    return 1;
}

static int essais_disque(void) {
    if (disque_init() < 0) {
        console_couleur(JAUNE, NOIR); kputs("[ -- ] Aucun disque ATA : fichiers indisponibles\n");
        console_couleur(GRIS_CLAIR, NOIR);
        return -1;
    }
    kprintf("[ OK ] Disque ATA : %s, %u Mo\n", disque_modele(), disque_secteurs() / 2048);

    /* ecriture brute dans le dernier Mo, hors du systeme de fichiers */
    uint32_t lba = disque_secteurs() - 8;
    uint8_t *ecrit = kmalloc(512), *relu = kmalloc(512);
    for (int i = 0; i < 512; i++) { ecrit[i] = (uint8_t)(i * 7 + 3); relu[i] = 0; }
    int ok_rw = disque_ecrire(lba, 1, ecrit) == 0 && disque_lire(lba, 1, relu) == 0;
    for (int i = 0; ok_rw && i < 512; i++) if (relu[i] != ecrit[i]) ok_rw = 0;
    kfree(ecrit); kfree(relu);
    verifier(ok_rw, "Disque : ecrire puis relire un secteur");

    if (fs_monter() < 0) { verifier(0, "ext2 : monter le systeme de fichiers"); return -1; }
    ok("ext2 : systeme de fichiers monte");

    fs_lister("/", compter, 0);
    verifier(compte_entrees >= 5, "ext2 : lister la racine");

    struct fichier_info f;
    char debut[16] = {0};
    verifier(fs_chercher("/bienvenue.txt", &f) == 0 && fs_lire(&f, 0, debut, 9) == 9
             && commence_par(debut, "Bienvenue"), "ext2 : lire /bienvenue.txt");
    verifier(fs_chercher("lexos/portail.txt", &f) == 0 && !f.dossier, "ext2 : chemin dans un sous-dossier");
    verifier(fs_chercher("/introuvable", &f) < 0, "ext2 : fichier absent bien signale");

    /* 48 894 octets : force la lecture par blocs indirects */
    char fin[8] = {0};
    int ok_grand = fs_chercher("/essais/grand.txt", &f) == 0 && f.taille == 48894
                && fs_lire(&f, f.taille - 6, fin, 6) == 6 && commence_par(fin, "10000\n");
    verifier(ok_grand, "ext2 : gros fichier (blocs indirects)");
    return 0;
}

/* ---------- Essais des programmes (anneau 3) ---------- */
static void essais_programmes(void) {
    int id = processus_lancer("/bin/bonjour", 0);
    verifier(id > 0, "Programme : charger /bin/bonjour (ELF)");
    if (id <= 0) return;
    tache_attendre((uint32_t)id);
    verifier(tache_dernier_code() == 0, "Programme : execute dans l'anneau 3, code de sortie 0");

    tache_dormir(30);                          /* laisser ramasser le processus */
    uint32_t pages = pmm_pages_libres();
    size_t tas = tas_utilise();
    id = processus_lancer("/bin/bonjour", 0);
    tache_attendre((uint32_t)id);
    tache_dormir(30);
    verifier(pmm_pages_libres() == pages && tas_utilise() == tas,
             "Programme : sa memoire est entierement rendue");

    id = processus_lancer("/bin/crash", 0);
    tache_attendre((uint32_t)id);
    verifier(tache_dernier_code() == 139, "Protection : un programme fautif est arrete, le noyau survit");

    verifier(processus_lancer("/bienvenue.txt", 0) == -2, "Chargeur : refuse un fichier qui n'est pas un programme");
}

/* ---------- Essais de la compatibilite Linux ---------- */
static int lancer_et_attendre(const char *chemin) {
    int id = processus_lancer(chemin, 0);
    if (id <= 0) return -1;
    tache_attendre((uint32_t)id);
    return tache_dernier_code();
}

static void essais_linux(void) {
    verifier(lancer_et_attendre("/bin/salut") == 0,
             "Linux : programme gcc + glibc (printf, malloc, uname, virgule flottante)");
    verifier(lancer_et_attendre("/bin/lire") == 0, "Linux : fopen / fgets / fscanf / fseek sur ext2");

    /* Le tas du noyau a grandi une fois pour charger ces gros programmes ;
     * a partir de maintenant, relancer ne doit plus rien couter. */
    tache_dormir(30);
    uint32_t pages = pmm_pages_libres();
    size_t tas = tas_utilise();
    lancer_et_attendre("/bin/salut");
    lancer_et_attendre("/bin/lire");
    tache_dormir(30);
    verifier(pmm_pages_libres() == pages && tas_utilise() == tas,
             "Linux : memoire des programmes entierement rendue");

    verifier(lancer_et_attendre("/bin/famille") == 0, "Linux : fork, execve, waitpid (programme glibc)");
    tache_dormir(30);
    lancer_et_attendre("/bin/famille");          /* deuxieme passage : rien ne doit fuir */
    tache_dormir(30);
    pages = pmm_pages_libres();
    tas = tas_utilise();
    lancer_et_attendre("/bin/famille");
    tache_dormir(30);
    verifier(pmm_pages_libres() == pages && tas_utilise() == tas,
             "Linux : fork / execve rendent toute leur memoire");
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

    tache_fpu_init();
    if (essais_disque() == 0) { essais_programmes(); essais_linux(); }
    serie_activer_reception();

    if (echecs) {
        console_couleur(ROUGE_CLAIR, NOIR);
        kprintf("\n%d essai(s) en echec.\n", echecs);
    }
    console_couleur(CYAN_CLAIR, NOIR);
    kputs("\nLexCore est pret. Tape \"aide\" pour voir les commandes.\n\n");
    console_couleur(GRIS_CLAIR, NOIR);

    tache_creer("shell", shell_tache, 0);
    for (;;) tache_dormir(1000);               /* le noyau se repose ; le shell prend le relais */
}
