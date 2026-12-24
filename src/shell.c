/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - lexsh : le premier shell de LexOS */
#include "arret.h"
#include "heure.h"
#include <stdint.h>
#include "shell.h"
#include "journal.h"
#include "console.h"
#include "entree.h"
#include "fichiers.h"
#include "disque.h"
#include "memoire.h"
#include "materiel.h"
#include "tache.h"
#include "interruptions.h"
#include "io.h"
#include "processus.h"
#include "terminal.h"
#include "clavier.h"
#include "pci.h"

#define LIGNE_MAX 128

static int egal(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

static void lire_ligne(char *ligne) {
    int n = 0;
    for (;;) {
        char c = entree_lire();
        uint8_t u = (uint8_t)c;
        if (c == '\n' || c == '\r') { kputc('\n'); break; }
        if (c == '\b' || u == 127) {
            if (n > 0) {
                while (n > 1 && ((uint8_t)ligne[n - 1] & 0xC0) == 0x80) n--;   /* suite UTF-8 */
                n--;
                kputs("\b \b");
            }
            continue;
        }
        if (u < ' ' || n == LIGNE_MAX - 1) continue;
        ligne[n++] = c;
        kputc(c);
    }
    ligne[n] = 0;
}

static void afficher_entree(const char *nom, const struct fichier_info *info, void *ctx) {
    (void)ctx;
    if (nom[0] == '.') return;
    if (info->dossier) {
        console_couleur(BLEU_CLAIR, NOIR); kprintf("  %s/\n", nom);
        console_couleur(GRIS_CLAIR, NOIR);
    } else {
        kprintf("  %s  (%u octets)\n", nom, info->taille);
    }
}

static void cmd_ls(const char *chemin) {
    if (fs_lister(*chemin ? chemin : "/", afficher_entree, 0) < 0)
        kprintf("ls : dossier introuvable : %s\n", chemin);
}

static void cmd_cat(const char *chemin) {
    struct fichier_info f;
    if (!*chemin) { kputs("utilisation : cat <fichier>\n"); return; }
    if (fs_chercher(chemin, &f) < 0) { kprintf("cat : introuvable : %s\n", chemin); return; }
    if (f.dossier) { kprintf("cat : %s est un dossier\n", chemin); return; }
    char morceau[257];
    for (uint32_t pos = 0; pos < f.taille; ) {
        int n = fs_lire(&f, pos, morceau, 256);
        if (n <= 0) break;
        morceau[n] = 0;
        kputs(morceau);
        pos += (uint32_t)n;
    }
}

static void cmd_mem(void) {
    kprintf("  Memoire physique : %u Mo libres sur %u Mo\n",
            pmm_pages_libres() / 256, pmm_pages_totales() / 256);
    kprintf("  Tas du noyau     : %u octets utilises sur %u\n",
            (uint32_t)tas_utilise(), (uint32_t)tas_taille());
}

static void cmd_disque(void) {
    kprintf("  Disque  : %s, %u Mo (%s)\n", disque_modele(), disque_secteurs() / 2048, disque_pilote());
    kprintf("  ext2    : blocs de %u octets, %u libres sur %u\n",
            fs_taille_bloc(), fs_blocs_libres(), fs_blocs_total());
}

/* La disposition choisie est gardee dans /etc/clavier (relue au demarrage) */
#define FICHIER_CLAVIER "/etc/clavier"

static void charger_clavier(void) {
    struct fichier_info f;
    char nom[8] = {0};
    if (fs_chercher(FICHIER_CLAVIER, &f) == 0 && fs_lire(&f, 0, nom, sizeof nom - 1) > 0)
        clavier_choisir(nom);
}

static void cmd_trace(const char *arg) {
    static const char *const niveaux[] = { "non", "manques", "tout" };
    if (*arg) {
        int n = -1;
        for (int i = 0; i < 3; i++) if (egal(arg, niveaux[i])) n = i;
        if (egal(arg, "oui")) n = JOURNAL_TOUT;
        if (n < 0) { kprintf("trace : \"%s\" inconnu (non, manques ou tout)\n", arg); return; }
        journal_niveau = n;
    }
    kprintf("  Journal des appels systeme : %s\n", niveaux[journal_niveau]);
    if (!*arg)
        kputs("    trace non       silence\n"
              "    trace manques   appels inconnus et options pas encore la (defaut)\n"
              "    trace tout      chaque appel des programmes, avec son resultat\n");
}

static void cmd_clavier(const char *arg) {
    static const char *const noms[] = { "ca", "fr", "us" };
    if (!*arg) {
        kprintf("  Clavier : %s (%s)\n", clavier_nom(), clavier_description(clavier_nom()));
        for (int i = 0; i < 3; i++)
            kprintf("    clavier %s   %s\n", noms[i], clavier_description(noms[i]));
        return;
    }
    if (clavier_choisir(arg) < 0) { kprintf("clavier : \"%s\" inconnu (ca, fr ou us)\n", arg); return; }
    struct fichier_info f;
    if (fs_chercher(FICHIER_CLAVIER, &f) < 0 && fs_creer(FICHIER_CLAVIER, 0, &f) < 0) {
        kprintf("  Clavier : %s (pas garde : /etc/clavier impossible a creer)\n", clavier_description(clavier_nom()));
        return;
    }
    const char *nom = clavier_nom();
    uint32_t n = 0;
    while (nom[n]) n++;
    fs_tronquer(&f, 0);
    fs_ecrire(&f, 0, nom, n);
    fs_ecrire(&f, n, "\n", 1);
    kprintf("  Clavier : %s (garde pour les prochains demarrages)\n", clavier_description(nom));
}

static void cmd_portail(const char *arg) {
    if (egal(arg, "natif")) portail_mode_natif = 1;
    else if (egal(arg, "wine")) portail_mode_natif = 0;
    else if (*arg) { kprintf("portail : \"%s\" inconnu (wine ou natif)\n", arg); return; }
    struct fichier_info w;
    int wine = fs_chercher("/opt/wine/bin/wine", &w) == 0;
    kprintf("  Portail : les .exe vont %s\n",
            portail_mode_natif || !wine ? "au chargeur de LexCore (kernel32 recree, quelques fonctions)"
                                        : "a Wine (/opt/wine/bin/wine)");
    if (!wine) kputs("    (Wine n'est pas installe : voir wine/LISEZMOI.md)\n");
    if (!*arg)
        kputs("    portail wine    les .exe passent par Wine (defaut)\n"
              "    portail natif   le chargeur PE de LexCore, rapide mais limite\n");
}

static void cmd_horloge(const char *arg) {
    if (egal(arg, "on")) { heure_barre_maj(); console_barre(1); }
    else if (egal(arg, "off")) console_barre(0);
    else if (*arg) { kputs("horloge : on ou off\n"); return; }
    kprintf("horloge : %s\n", console_barre_active() ? "on" : "off");
}

static void cmd_aide(void) {
    kputs("  aide            cette liste\n"
          "  ls [dossier]    lister un dossier\n"
          "  cat <fichier>   afficher un fichier\n"
          "  taches          taches en cours\n"
          "  mem             memoire utilisee\n"
          "  materiel        le materiel trouve au demarrage\n"
          "  disque          informations du disque\n"
          "  pci             les cartes de l'ordinateur (bus PCI)\n"
          "  effacer         effacer l'ecran\n"
          "  clavier [ca|fr|us]  voir ou changer la disposition du clavier\n"
          "  trace [non|manques|tout]  journal des appels systeme (strace maison)\n"
          "  portail [wine|natif]  qui fait rouler les .exe : Wine ou le chargeur de LexCore\n"
          "  horloge [on|off]  la barre d'etat (date et heure) en haut de l'ecran\n"
          "  eteindre        eteindre la machine (le disque est mis a jour avant)\n"
          "  redemarrer      redemarrer la machine\n"
          "  <programme>     lancer un programme de /bin (ls /bin pour la liste)\n");
}

/* Une commande inconnue est cherchee dans /bin, puis lancee comme programme
 * avec ses arguments (argv[0] = nom tape). */
static void lancer(char *nom, char *arguments) {
    char chemin[LIGNE_MAX + 8];
    int n = 0;
    if (nom[0] != '/') { const char *b = "/bin/"; while (*b) chemin[n++] = *b++; }
    for (int i = 0; nom[i] && n < (int)sizeof chemin - 1; i++) chemin[n++] = nom[i];
    chemin[n] = 0;

    char *argv[16];
    int argc = 0;
    argv[argc++] = nom;
    while (*arguments && argc < 15) {
        argv[argc++] = arguments;
        while (*arguments && *arguments != ' ') arguments++;
        if (*arguments) { *arguments++ = 0; while (*arguments == ' ') arguments++; }
    }
    argv[argc] = 0;

    struct fichier_info f;
    if (fs_chercher(chemin, &f) < 0) {
        kprintf("%s : commande inconnue (tape \"aide\")\n", nom);
        return;
    }
    int id = processus_lancer(chemin, argv);
    if (id < 0) { kprintf("%s : %s\n", nom, processus_erreur(id)); return; }
    terminal_reinitialiser((uint32_t)id);      /* le programme est au premier plan : Ctrl+C le vise */
    tache_attendre((uint32_t)id);
    terminal_reinitialiser(0);                 /* reglages par defaut, meme s'il les a changes */
    int code = tache_dernier_code();
    if (code & 0x100) {
        console_couleur(JAUNE, NOIR);
        kprintf("\n(%s arrete par le signal %d%s)\n", nom, code & 0x7F,
                (code & 0x7F) == 2 ? " : Ctrl+C" : (code & 0x7F) == 11 ? " : faute de memoire" : "");
        console_couleur(GRIS_CLAIR, NOIR);
    } else if (code) {
        console_couleur(JAUNE, NOIR);
        kprintf("(%s s'est termine avec le code %d)\n", nom, code);
        console_couleur(GRIS_CLAIR, NOIR);
    }
}

static void executer(char *ligne) {
    while (*ligne == ' ') ligne++;
    char *arg = ligne;
    while (*arg && *arg != ' ') arg++;
    if (*arg) { *arg++ = 0; while (*arg == ' ') arg++; }

    if (!*ligne) return;
    else if (egal(ligne, "aide"))       cmd_aide();
    else if (egal(ligne, "ls"))         cmd_ls(arg);
    else if (egal(ligne, "cat"))        cmd_cat(arg);
    else if (egal(ligne, "taches"))     tache_lister();
    else if (egal(ligne, "mem"))        cmd_mem();
    else if (egal(ligne, "materiel"))   { uint32_t n; kputs(materiel_texte(&n)); }
    else if (egal(ligne, "disque"))     cmd_disque();
    else if (egal(ligne, "pci"))        pci_lister();
    else if (egal(ligne, "effacer"))    console_effacer();
    else if (egal(ligne, "clavier"))    cmd_clavier(arg);
    else if (egal(ligne, "trace"))      cmd_trace(arg);
    else if (egal(ligne, "portail"))    cmd_portail(arg);
    else if (egal(ligne, "horloge"))    cmd_horloge(arg);
    else if (egal(ligne, "eteindre"))   arret_machine(ARRET_ETEINDRE);
    else if (egal(ligne, "redemarrer")) arret_machine(ARRET_REDEMARRER);
    else lancer(ligne, arg);
}

void shell_tache(void *argument) {
    (void)argument;
    char ligne[LIGNE_MAX];
    charger_clavier();
    for (;;) {
        console_couleur(JAUNE, NOIR); kputs("lexcore");
        console_couleur(GRIS_CLAIR, NOIR); kputs("> ");
        console_couleur(BLANC, NOIR);
        lire_ligne(ligne);
        console_couleur(GRIS_CLAIR, NOIR);
        executer(ligne);
    }
}
