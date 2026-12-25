/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - le coeur de LexOS
 * kmain : premier code C execute apres boot.S */
#include "arret.h"
#include "touches.h"
#include "heure.h"
#include <stdint.h>
#include "console.h"
#include "souris.h"
#include "interruptions.h"
#include "compteur.h"
#include "materiel.h"
#include "memoire.h"
#include "multiboot.h"
#include "tache.h"
#include "partage.h"
#include "disque.h"
#include "fichiers.h"
#include "descripteurs.h"
#include "entree.h"
#include "shell.h"
#include "processus.h"
#include "temps.h"
#include "signaux.h"
#include "clavier.h"
#include "entree.h"
#include "journal.h"
#include "pci.h"
#include "ahci.h"
#include "io.h"

static size_t tas_net(void);
#define LEXCORE_VERSION "0.64"

/* Effacer tout ce qu'un dossier contient (pas le dossier lui-meme) */
struct liste_noms { char (*noms)[64]; uint8_t *dossiers; uint32_t n, max; };

static void noter_nom(const char *nom, const struct fichier_info *info, void *ctx) {
    struct liste_noms *l = ctx;
    if ((nom[0] == '.' && !nom[1]) || (nom[0] == '.' && nom[1] == '.' && !nom[2]) || l->n >= l->max) return;
    uint32_t k = 0;
    for (; nom[k] && k < 63; k++) l->noms[l->n][k] = nom[k];
    l->noms[l->n][k] = 0;
    l->dossiers[l->n++] = (uint8_t)info->dossier;
}

static uint32_t vider_dossier(const char *dossier) {
    struct liste_noms l = { kmalloc(64 * 64), kmalloc(64), 0, 64 };
    uint32_t effaces = 0;
    if (l.noms && l.dossiers && fs_lister(dossier, noter_nom, &l) >= 0) {
        char chemin[256];
        for (uint32_t i = 0; i < l.n; i++) {
            uint32_t p = 0;
            for (const char *c = dossier; *c && p < 190; c++) chemin[p++] = *c;
            chemin[p++] = '/';
            for (const char *c = l.noms[i]; *c; c++) chemin[p++] = *c;
            chemin[p] = 0;
            if (l.dossiers[i]) effaces += vider_dossier(chemin);
            if (fs_supprimer(chemin, l.dossiers[i]) == 0) effaces++;
        }
    }
    kfree(l.noms); kfree(l.dossiers);
    return effaces;
}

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
    size_t tas_depart = tas_net();             /* le tampon de l ecran (3 Mo) est deja pris, pour toujours */
    uint32_t a = pmm_allouer(), b = pmm_allouer();
    pmm_liberer(a);
    uint32_t c = pmm_allouer();
    verifier(a && b && a != b && c == a, "Pages physiques : allouer / liberer / reutiliser");
    pmm_liberer(b); pmm_liberer(c);

    verifier(pages_traduire(0xC00B8000) == 0xB8000 && !pages_traduire(0x400000) && pages_traduire((uint32_t)pages_init) == (uint32_t)pages_init - 0xC0000000,
             "Pagination : noyau en haut (0xC0100000), le bas libre pour les programmes");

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
    verifier(tas_net() == tas_depart, "Tas : tout est libere, rien ne fuit");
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
    size_t tas_avant = tas_net();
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
    verifier(tas_net() == tas_avant, "Taches terminees : piles liberees, rien ne fuit");
}

/* ---------- Essais du disque et des fichiers ---------- */
static int compte_entrees;
static void compter(const char *nom, const struct fichier_info *i, void *c) { (void)nom; (void)i; (void)c; compte_entrees++; }

static int commence_par(const char *s, const char *debut) {
    while (*debut) if (*s++ != *debut++) return 0;
    return 1;
}

/* ---------- Essais de l'ecriture ext2 ---------- */
static void essais_ecriture(void) {
    fs_supprimer("/essais/noyau.txt", 0);       /* restes d'un demarrage precedent */
    fs_supprimer("/essais/renomme.txt", 0);
    fs_supprimer("/essais/dossier", 1);
    uint32_t blocs = fs_blocs_libres(), inodes = fs_inodes_libres();

    struct fichier_info f;
    verifier(fs_creer("/essais/noyau.txt", 0, &f) == 0 && f.taille == 0, "ext2 : creer un fichier");
    verifier(fs_creer("/essais/noyau.txt", 0, 0) == -17, "ext2 : un nom deja pris est refuse");

    /* 304 Ko : blocs directs + simple et double indirection */
    const uint32_t taille = 38 * 8192;
    uint8_t *tampon = kmalloc(8192);
    int ok_ecrit = 1;
    for (uint32_t pos = 0; pos < taille && ok_ecrit; pos += 8192) {
        for (uint32_t i = 0; i < 8192; i++) tampon[i] = (uint8_t)((pos + i) * 13 + ((pos + i) >> 10));
        if (fs_ecrire(&f, pos, tampon, 8192) != 8192) ok_ecrit = 0;
    }
    verifier(ok_ecrit && f.taille == taille, "ext2 : ecrire 304 Ko (blocs indirects)");

    struct fichier_info g;
    int ok_relu = fs_chercher("/essais/noyau.txt", &g) == 0 && g.taille == taille;
    for (uint32_t pos = 0; pos < taille && ok_relu; pos += 8192) {
        if (fs_lire(&g, pos, tampon, 8192) != 8192) { ok_relu = 0; break; }
        for (uint32_t i = 0; i < 8192; i++)
            if (tampon[i] != (uint8_t)((pos + i) * 13 + ((pos + i) >> 10))) { ok_relu = 0; break; }
    }
    verifier(ok_relu, "ext2 : relire et comparer octet par octet");

    /* ecrire au milieu d'un bloc, sans toucher le reste */
    char lu[8] = {0};
    fs_ecrire(&g, 1500, "LexCore", 7);
    uint8_t avant = 0, apres = 0;
    fs_lire(&g, 1499, &avant, 1); fs_lire(&g, 1507, &apres, 1);
    verifier(fs_lire(&g, 1500, lu, 7) == 7 && commence_par(lu, "LexCore")
             && avant == (uint8_t)(1499 * 13 + 1) && apres == (uint8_t)(1507 * 13 + 1),
             "ext2 : modifier le milieu d'un fichier");

    verifier(fs_tronquer(&g, 1000) == 0 && g.taille == 1000 &&
             fs_blocs_libres() == blocs - 1, "ext2 : tronquer rend les blocs au disque");
    kfree(tampon);

    verifier(fs_creer("/essais/dossier", 1, 0) == 0 && fs_creer("/essais/dossier/dedans", 0, 0) == 0
             && fs_chercher("/essais/dossier/dedans", &f) == 0, "ext2 : creer un dossier et un fichier dedans");
    verifier(fs_supprimer("/essais/dossier", 1) == -39, "ext2 : un dossier non vide n'est pas supprime");
    verifier(fs_renommer("/essais/noyau.txt", "/essais/dossier/renomme.txt") == 0
             && fs_chercher("/essais/noyau.txt", &f) < 0
             && fs_chercher("/essais/dossier/renomme.txt", &f) == 0 && f.taille == 1000,
             "ext2 : renommer / deplacer un fichier");
    fs_supprimer("/essais/dossier/renomme.txt", 0);
    fs_supprimer("/essais/dossier/dedans", 0);
    verifier(fs_supprimer("/essais/dossier", 1) == 0 && fs_chercher("/essais/dossier", &f) < 0,
             "ext2 : supprimer fichiers et dossier");
    verifier(fs_blocs_libres() == blocs && fs_inodes_libres() == inodes,
             "ext2 : tout l'espace est rendu (blocs et inodes)");
}

/* PCI : trouver les cartes. Le pont hote (06.00) et une carte de stockage (01.xx)
 * existent toujours (on demarre depuis un disque) ; un 2e parcours trouve la meme chose. */
static void essais_pci(void) {
    int n = pci_init();
    const struct pci_appareil *hote = pci_chercher(0x06, 0x00, -1);
    int stockage = 0;
    for (int i = 0; i < n; i++) if (pci_appareil(i)->classe == 0x01) stockage++;
    kprintf("[ OK ] PCI : %d appareil(s), dont %d de stockage\n", n, stockage);
    verifier(n > 0 && n < PCI_MAX && hote && pci_lire16(hote, 0) == hote->vendeur,
             "PCI : le pont hote est trouve, et sa configuration se relit");
    verifier(stockage > 0, "PCI : une carte de stockage est trouvee");
    uint32_t avant = 0, apres = 0;
    for (int i = 0; i < n; i++) avant += (uint32_t)pci_appareil(i)->vendeur * 31 + pci_appareil(i)->modele + i;
    int n2 = pci_init();
    for (int i = 0; i < n2; i++) apres += (uint32_t)pci_appareil(i)->vendeur * 31 + pci_appareil(i)->modele + i;
    verifier(n2 == n && apres == avant, "PCI : un 2e parcours trouve exactement les memes appareils");
}

/* L'horloge ne perd plus de tics quand les interruptions sont coupees longtemps
 * (le disque, les appels systeme). Temoin independant : l'horloge CMOS, qui change
 * de seconde toute seule. On coupe les interruptions pendant 2 secondes CMOS. */
static void essais_horloge(void) {
    int coupees = compteur_par_tic() != 0;     /* sans compteur, un tic perdu l'est pour de bon */
    uint8_t s = temps_cmos_seconde();
    while (temps_cmos_seconde() == s) { }      /* juste apres un changement de seconde */
    uint32_t t0 = horloge_ticks();
    uint32_t f = coupees ? irq_couper() : 0;
    for (int k = 0; k < 2; k++) {
        s = temps_cmos_seconde();
        while (temps_cmos_seconde() == s) { }
    }
    if (coupees) {
        irq_restaurer(f);
        while (horloge_ticks() == t0) __asm__ volatile ("hlt");   /* l'interruption en attente rattrape */
    }
    uint32_t ecart = horloge_ticks() - t0;
    verifier(ecart >= 194 && ecart <= 208, coupees ?
             "Horloge : 2 s interruptions coupees (temoin : l'horloge CMOS), aucun tic perdu" :
             "Horloge : 2 s sans compteur (temoin : l'horloge CMOS), un tic par interruption");
    kprintf("       %u tics comptes pour 2 secondes (200 attendus), compteur %s\n", ecart, compteur_nom());
}

/* ---------- L'heure locale (America/Toronto) ----------
 * Valeurs de reference calculees avec la base des fuseaux de Debian (zdump) */
static int texte_egal(const char *a, const char *b) {
    while (*a && *a == *b) a++, b++;
    return *a == *b;
}

static void essais_heure(void) {
    static const struct { uint32_t utc; const char *texte; } ref[] = {
        { 1798779540u, "jeu. 31 d\xc3\xa9" "c.  23:59" }, { 1798779600u, "ven. 1 janv.  00:00" },
        { 1835456400u, "mar. 29 f\xc3\xa9vr.  12:00" },
        { 1772953140u, "dim. 8 mars  01:59" }, { 1772953200u, "dim. 8 mars  03:00" },
        { 1793512740u, "dim. 1 nov.  01:59" }, { 1793512800u, "dim. 1 nov.  01:00" },
        { 1805007600u, "dim. 14 mars  03:00" }, { 1825567200u, "dim. 7 nov.  01:00" },
    };
    char t[32];
    int bons = 0, n = (int)(sizeof ref / sizeof ref[0]);
    for (int i = 0; i < n; i++) {
        heure_texte(ref[i].utc, t);
        if (texte_egal(t, ref[i].texte)) bons++;
        else kprintf("       %u : \"%s\", attendu \"%s\"\n", ref[i].utc, t, ref[i].texte);
    }
    verifier(bons == n, "Heure locale : 9 dates connues (fin d'annee, 29 fevrier, heure avancee aller-retour)");
    /* cmos=local : une heure ordinaire, l'heure doublee de novembre (la 1re), le trou de mars */
    verifier(heure_locale_vers_utc(heure_locale(1798779540u)) == 1798779540u
             && heure_locale_vers_utc(heure_locale(1793512740u)) == 1793512740u
             && heure_locale_vers_utc(1772937000u) == 1772937000u + 5 * 3600,
             "Heure locale : cmos=local revient a l'heure UTC");
    /* l'horloge avance : deux lectures a 61 s d'ecart montrent des minutes differentes */
    uint32_t maintenant = temps_unix();
    char t2[32];
    heure_texte(maintenant, t); heure_texte(maintenant + 61, t2);
    verifier(!texte_egal(t, t2), "Heure locale : deux lectures a 61 s d'ecart, minutes differentes");
    /* la barre montre l'heure courante (relue si la minute change entre-temps) */
    if (console_barre_active()) {
        char ecran[241];
        uint16_t attendu[241];
        int L = console_largeur();
        int bon = 0;
        for (int essai = 0; essai < 3 && !bon; essai++) {
            heure_barre_maj();
            heure_texte(temps_unix(), t);
            int n2 = console_glyphes(t, attendu, L - 2);
            console_lire_ligne(0, ecran);
            bon = commence_par(ecran, " LexCore ");
            for (int i = 0; i < n2 && bon; i++) bon = console_case(L - 1 - n2 + i, 0) == attendu[i];
        }
        verifier(bon && console_couleur_a(1, 0) == (BRUN | NOIR << 4),
                 "Barre d'etat : en haut, orange sur noir, la date et l'heure de l'horloge");
        kprintf("       heure locale : %s\n", t);
    }
}

static int lancer_et_attendre(const char *chemin);

/* ---------- L'ecran graphique (donne par le chargeur : VBE ou GOP) ---------- */
/* Le pixel (x, y) tel que la console doit le dessiner, d'apres sa case */
static uint32_t pixel_attendu(int x, int y) {
    uint8_t a = console_couleur_a(x / 8, y / 16);
    const uint8_t *g = console_police(console_case(x / 8, y / 16));
    return console_palette((g[y % 16] & (0x80 >> (x % 8))) ? a & 15 : (a >> 4) & 7);
}

static void essais_ecran(void) {
    const struct console_ecran *e = console_fb();
    verifier((uint32_t)console_largeur() == e->largeur / 8 && (uint32_t)console_lignes() + 1 == e->hauteur / 16,
             "Ecran : la console couvre tout l'ecran (cases de 8 x 16 pixels)");
    console_rafraichir();
    /* la barre : le "L" de LexCore (case 1, ligne 0), point par point, orange sur noir */
    int bon = 1, allumes = 0;
    for (int y = 0; y < 16 && bon; y++)
        for (int x = 8; x < 16 && bon; x++) {
            uint32_t p = console_pixel(x, y);
            bon = p == pixel_attendu(x, y);
            allumes += p == console_palette(BRUN);
        }
    verifier(bon && allumes >= 10 && console_palette(BRUN) == 0xFF8C00,
             "Ecran : la console dessinee en pixels (police Terminus), la barre en orange");
    kprintf("       %u points orange dans le \"L\" de la barre\n", allumes);
    /* les accents : chaque lettre a son propre glyphe, pas le "?" */
    uint16_t g[32], q[2];
    int n = console_glyphes("\xc3\xa9\xc3\xa8\xc3\xa0\xc3\xa7\xc3\xb4\xc3\xaf\xc3\x89\xc3\x80\xc3\x88\xc3\x8a\xc3\x87\xc5\x93\xc2\xab\xc2\xbb", g, 30);
    console_glyphes("?", q, 1);
    int accents = n == 14;
    for (int i = 0; i < n && accents; i++) accents = g[i] != q[0] && g[i] != g[(i + 1) % n];
    verifier(accents, "Ecran : les accents francais ont chacun leur glyphe (\xc3\xa9 \xc3\xa8 \xc3\xa0 \xc3\xa7 \xc3\x89 \xc3\x80 \xc3\x87 \xc5\x93 \xc2\xab \xc2\xbb...)");

    verifier(lancer_et_attendre("/bin/dessin") == 0, "Linux : /dev/fb0 (ioctl, mmap, read, write), KDSETMODE, l'enclos");
    console_rafraichir();                      /* la console est encore en pause (KD_GRAPHICS) */
    int cx = (int)e->largeur / 2, cy = (int)e->hauteur / 2;
    int garde = console_pixel(cx, cy) == 0xFF8C00 && console_pixel(cx - 99, cy - 99) == 0xFF8C00;
    console_mode_kd(0);                        /* ce que fait le shell a la fin d'un programme */
    int refait = 1;
    for (int y = cy - 100; y < cy + 100 && refait; y += 7)
        for (int x = cx - 100; x < cx + 100 && refait; x += 5) refait = console_pixel(x, y) == pixel_attendu(x, y);
    verifier(garde && refait, "Ecran : en KD_GRAPHICS la console se tait ; en KD_TEXT elle redessine tout");
}

static void tache_ecran(void *arg) {
    (void)arg;
    for (;;) { console_rafraichir(); tache_dormir(4); }   /* 25 images par seconde, seulement ce qui change */
}

/* La ligne de commande du noyau (Multiboot, ou "-append" de QEMU) : des mots separes par
 * des espaces. "disque=pio" : garder l'ancien pilote ; "essais=disque" : seulement les
 * essais du disque (pour verifier vite le pilote de secours). */
static char ligne_noyau[128];

static int option(const char *mot) {
    for (const char *p = ligne_noyau; *p; p++) {
        if (p != ligne_noyau && p[-1] != ' ') continue;
        uint32_t i = 0;
        while (mot[i] && p[i] == mot[i]) i++;
        if (!mot[i] && (p[i] == 0 || p[i] == ' ')) return 1;
    }
    return 0;
}

/* "mot=nombre" sur la ligne du noyau (endurance=30) ; 0 si absent */
static uint32_t option_nombre(const char *mot) {
    for (const char *p = ligne_noyau; *p; p++) {
        if (p != ligne_noyau && p[-1] != ' ') continue;
        uint32_t i = 0;
        while (mot[i] && p[i] == mot[i]) i++;
        if (mot[i]) continue;
        uint32_t n = 0;
        while (p[i] >= '0' && p[i] <= '9') n = n * 10 + (uint32_t)(p[i++] - '0');
        return n;
    }
    return 0;
}

/* Le tas, sans les objets fermes encore en quarantaine (descripteurs.c) */
static size_t tas_net(void) {
    objets_quarantaine_vider();
    return tas_utilise();
}

static uint32_t tsc_par_ms;                       /* etalonne dans essais_disque */
static uint32_t tsc_haut(void);
static uint32_t ms_depuis(uint32_t t0);

/* ext2, justesse et vitesse : 6 Mo (blocs directs, indirects et doublement indirects)
 * ecrits par morceaux de 64 Ko, le cache vide, relus et compares ; puis des morceaux
 * qui ne tombent pas sur des blocs (un bloc neuf a moitie ecrit doit montrer des zeros). */
/* ---------- Pendant que le disque travaille, les autres tournent ----------
 * Une tache "compteur" compte sans arret. On lit 4 Mo d'ext2 (cache vide) d'un seul
 * appel, interruptions coupees comme dans un vrai appel systeme. Avec l'interruption
 * AHCI, la tache qui lit s'endort a chaque commande et le compteur avance ; en boucle,
 * personne d'autre ne tourne et il reste a zero. */
static volatile uint32_t compteur_valeur, compteur_fin;
static void compteur_tache(void *arg) {
    (void)arg;
    while (!compteur_fin) compteur_valeur++;
}

/* Deux taches travaillent dans ext2 en meme temps : chacune ecrit, relit et efface ses
 * fichiers dans le meme dossier. Le verrou du disque les fait passer une a la fois. */
static volatile int course_justes[2], course_finies[2];
static void course_tache(void *arg) {
    int moi = (int)(uint32_t)arg, juste = 1;
    uint8_t *t = kmalloc(65536), *l = kmalloc(65536);
    char chemin[40] = "/essais/course-0-00";
    chemin[15] = (char)('0' + moi);
    for (int tour = 0; t && l && tour < 6 && juste; tour++) {
        chemin[17] = (char)('0' + tour / 10); chemin[18] = (char)('0' + tour % 10);
        struct fichier_info f;
        if (fs_creer(chemin, 0, &f) < 0) { juste = 0; break; }
        for (uint32_t p = 0; juste && p < 256 * 1024; p += 65536) {
            for (uint32_t i = 0; i < 65536; i += 4) *(uint32_t *)(t + i) = (p + i) ^ (uint32_t)(moi * 0x9E3779B9u + tour);
            juste = fs_ecrire(&f, p, t, 65536) == 65536;
        }
        fs_cache_vider();                          /* relire vraiment le disque, en se croisant */
        for (uint32_t p = 0; juste && p < 256 * 1024; p += 65536) {
            if (fs_lire(&f, p, l, 65536) != 65536) { juste = 0; break; }
            for (uint32_t i = 0; i < 65536; i += 4)
                if (*(uint32_t *)(l + i) != ((p + i) ^ (uint32_t)(moi * 0x9E3779B9u + tour))) { juste = 0; break; }
        }
        if (fs_supprimer(chemin, 0) < 0) juste = 0;
    }
    kfree(t); kfree(l);
    course_justes[moi] = juste;
    course_finies[moi] = 1;
}

static void essais_disque_partage(void) {
    if (!disque_rapide()) return;
    /* 1. le compteur tourne-t-il pendant une lecture ? */
    compteur_valeur = compteur_fin = 0;
    int id = tache_creer("compteur", compteur_tache, 0);
    struct fichier_info f;
    uint8_t *t = kmalloc(65536);
    int ok = t && id > 0 && fs_creer("/essais/partage.bin", 0, &f) == 0;
    for (uint32_t p = 0; ok && p < 4 * 1024 * 1024; p += 65536) ok = fs_ecrire(&f, p, t, 65536) == 65536;
    uint8_t *gros = ok ? kmalloc(4 * 1024 * 1024) : 0;
    fs_cache_vider();
    uint32_t sommes0 = ahci_sommes(), irq0 = ahci_interruptions();
    uint32_t c0 = compteur_valeur;
    uint32_t fl = irq_couper();                    /* comme un appel systeme */
    int lu = gros ? fs_lire(&f, 0, gros, 4 * 1024 * 1024) : -1;
    irq_restaurer(fl);
    uint32_t c1 = compteur_valeur;
    compteur_fin = 1;
    if (id > 0) tache_attendre((uint32_t)id);
    kfree(gros); kfree(t);
    fs_supprimer("/essais/partage.bin", 0);
    if (option("ahci=boucle")) {
        verifier(lu == 4 * 1024 * 1024, "Disque (en boucle) : 4 Mo lus d'un seul appel");
        kprintf("       en boucle : le compteur a avance de %u pendant la lecture\n", c1 - c0);
    } else {
        verifier(lu == 4 * 1024 * 1024 && c1 != c0,
                 "Disque : pendant une lecture de 4 Mo, une autre tache a tourne");
        kprintf("       compteur +%u ; %u sommes sur une commande, %u interruptions AHCI\n",
                c1 - c0, ahci_sommes() - sommes0, ahci_interruptions() - irq0);
    }

    /* 2. deux taches dans ext2 en meme temps */
    uint32_t blocs = fs_blocs_libres(), cont0 = disque_contentions();
    course_justes[0] = course_justes[1] = course_finies[0] = course_finies[1] = 0;
    int a = tache_creer("course-0", course_tache, (void *)0);
    int b = tache_creer("course-1", course_tache, (void *)1);
    if (a > 0) tache_attendre((uint32_t)a);
    if (b > 0) tache_attendre((uint32_t)b);
    verifier(course_finies[0] && course_finies[1] && course_justes[0] && course_justes[1] && fs_blocs_libres() == blocs,
             "ext2 : deux taches ecrivent, relisent et effacent en meme temps ; tout est juste et rendu");
    if (!option("ahci=boucle"))
        kprintf("       elles se sont croisees : %u fois, l'une a attendu le verrou du disque\n",
                disque_contentions() - cont0);
}

static void essais_ext2_vitesse(void) {
    const uint32_t morceau = 64 * 1024, total = 6 * 1024 * 1024;
    fs_supprimer("/essais/vitesse.bin", 0);
    uint32_t blocs = fs_blocs_libres();
    struct fichier_info f;
    uint8_t *t = kmalloc(morceau);
    if (!t || fs_creer("/essais/vitesse.bin", 0, &f) < 0) { kfree(t); verifier(0, "ext2 : creer /essais/vitesse.bin"); return; }
    int ok = 1;
    uint32_t t0 = tsc_haut();
    for (uint32_t p = 0; ok && p < total; p += morceau) {
        for (uint32_t i = 0; i < morceau; i += 4) *(uint32_t *)(t + i) = (p + i) * 2654435761u;
        ok = fs_ecrire(&f, p, t, morceau) == (int)morceau;
    }
    uint32_t ms_e = ms_depuis(t0);
    disque_vider();
    fs_cache_vider();                          /* relire vraiment le disque */
    t0 = tsc_haut();
    int juste = ok;
    for (uint32_t p = 0; juste && p < total; p += morceau) {
        if (fs_lire(&f, p, t, morceau) != (int)morceau) { juste = 0; break; }
        for (uint32_t i = 0; i < morceau; i += 4) if (*(uint32_t *)(t + i) != (p + i) * 2654435761u) { juste = 0; break; }
    }
    uint32_t ms_l = ms_depuis(t0);
    verifier(ok && juste, "ext2 : 6 Mo ecrits par 64 Ko, cache vide, relus et compares (tables simples et doubles)");
    kprintf("       ext2 : ecriture %u Ko/s, lecture du disque %u Ko/s\n",
            ms_e ? 6144 * 1000 / ms_e : 0, ms_l ? 6144 * 1000 / ms_l : 0);

    /* morceaux de travers : un bloc neuf a moitie ecrit montre des zeros, jamais de vieux restes */
    uint8_t *z = t;
    for (int i = 0; i < 300; i++) z[i] = 0xAB;
    int ok2 = fs_tronquer(&f, 0) == 0 && fs_ecrire(&f, 100, z, 50) == 50;
    fs_cache_vider();
    for (int i = 0; i < 300; i++) z[i] = 0x55;
    ok2 = ok2 && fs_lire(&f, 0, z, 150) == 150;
    for (int i = 0; ok2 && i < 150; i++) if (z[i] != (i < 100 ? 0 : 0xAB)) ok2 = 0;
    ok2 = ok2 && fs_tronquer(&f, 3 * 4096 + 10) == 0;          /* agrandi : la suite doit lire des zeros */
    for (uint32_t p = 150; ok2 && p < 3 * 4096 + 10; p += 4096) {
        uint32_t n = 3 * 4096 + 10 - p < 4096 ? 3 * 4096 + 10 - p : 4096;
        if (fs_lire(&f, p, z, n) != (int)n) ok2 = 0;
        for (uint32_t i = 0; ok2 && i < n; i++) if (z[i]) ok2 = 0;
    }
    for (uint32_t i = 0; i < 20000; i++) t[i] = (uint8_t)(i * 13 + 7);
    ok2 = ok2 && fs_ecrire(&f, 1000, t, 20000) == 20000;       /* a cheval sur 6 blocs */
    fs_cache_vider();
    uint8_t *r = kmalloc(21000);
    ok2 = ok2 && r && fs_lire(&f, 0, r, 21000) == 21000;
    for (uint32_t i = 0; ok2 && i < 21000; i++) {
        uint8_t voulu = i < 100 ? 0 : i < 150 ? 0xAB : i < 1000 ? 0 : (uint8_t)((i - 1000) * 13 + 7);
        if (r[i] != voulu) ok2 = 0;
    }
    kfree(r);
    verifier(ok2, "ext2 : morceaux de travers ; un bloc neuf a moitie ecrit montre des zeros");
    kfree(t);
    verifier(fs_supprimer("/essais/vitesse.bin", 0) == 0 && fs_blocs_libres() == blocs,
             "ext2 : effacer les 6 Mo rend tous les blocs");
}

static uint32_t ms_depuis(uint32_t t0) { return tsc_par_ms ? (tsc_haut() - t0) / tsc_par_ms : 0; }

static uint32_t tsc_haut(void) {                  /* le compteur du processeur / 256 */
    uint32_t bas, haut;
    __asm__ volatile ("rdtsc" : "=a"(bas), "=d"(haut));
    return haut << 24 | bas >> 8;
}

/* "vraie-machine" : sur un vrai PC, a partir de la cle USB. Rien n'est ecrit sur ses disques,
 * la racine est en memoire, et les essais qui ecrivent ne partent pas. */
static int vraie_machine(void) { return option("vraie-machine"); }

static void montrer_disque_physique(void) {
    if (disque_physique_init() < 0) { kprintf("       Disque du PC : aucun trouve (AHCI ou ATA) ; il ne servira pas\n"); return; }
    kprintf("       Disque du PC : %s, %u Mo (%s), VERROUILLE en lecture seule\n", disque_physique_modele(),
            disque_physique_secteurs() / 2048, disque_physique_pilote());
}

/* essais=verrou (jamais sur un vrai PC : outils/test-verrou.sh) : essayer pour de vrai
 * d'ecrire sur le disque du PC, par le pilote, et voir le refus. */
static void essais_verrou(void) {
    uint8_t *s = kmalloc(512);
    for (int i = 0; i < 512; i++) s[i] = (uint8_t)(i * 5 + 1);
    uint32_t avant = disque_physique_refus(), fin = disque_physique_secteurs();
    verifier(disque_physique_present(), "Verrou : le disque du PC est la");
    verifier(disque_physique_essai_ecrire(0, s) < 0 && disque_physique_essai_ecrire(2, s) < 0 &&
             disque_physique_essai_ecrire(fin - 1, s) < 0 && disque_physique_refus() == avant + 3,
             "Verrou : le pilote refuse d'ecrire au debut, dans ext2 et a la fin du disque du PC");
    kfree(s);
    struct fichier_info f;
    char lu[8] = {0};
    int ok_ecrit = fs_creer("/essais/verrou.txt", 0, &f) == 0 && fs_chercher("/essais/verrou.txt", &f) == 0
                && fs_ecrire(&f, 0, "memoire", 7) == 7 && fs_lire(&f, 0, lu, 7) == 7 && commence_par(lu, "memoire");
    verifier(ok_ecrit, "Verrou : la racine en memoire, elle, accepte les ecritures");
}

static int essais_disque(void) {
    if (disque_en_memoire()) montrer_disque_physique();
    if (disque_init() < 0) {                   /* LexCore demarre toujours d'un disque : c'est une erreur */
        verifier(0, "Disque : un disque repond (AHCI ou ATA) ; fichiers indisponibles");
        return -1;
    }
    kprintf("[ OK ] Disque (%s) : %s, %u Mo\n", disque_pilote(), disque_modele(), disque_secteurs() / 2048);
    if (disque_en_memoire()) goto apres_pilote;
    if (!disque_physique_verrouille()) ok("Disque : l'etiquette de LexCore y est, on peut y ecrire");
    if (pci_chercher(0x01, 0x06, 0x01) && !option("disque=pio"))
        verifier(disque_rapide(), "Disque : la carte AHCI est utilisee (DMA)");
    if (disque_rapide() && !option("ahci=boucle"))
        verifier(ahci_irq() >= 0, "Disque : la carte AHCI previent par interruption");

apres_pilote:
    if (vraie_machine()) goto monter;          /* pas d'essai qui ecrit, meme en memoire */
    /* ecriture brute dans le dernier Mo, hors du systeme de fichiers */
    uint32_t lba = disque_secteurs() - 8;
    uint8_t *ecrit = kmalloc(512), *relu = kmalloc(512);
    for (int i = 0; i < 512; i++) { ecrit[i] = (uint8_t)(i * 7 + 3); relu[i] = 0; }
    int ok_rw = disque_ecrire(lba, 1, ecrit) == 0 && disque_lire(lba, 1, relu) == 0;
    for (int i = 0; ok_rw && i < 512; i++) if (relu[i] != ecrit[i]) ok_rw = 0;
    kfree(ecrit); kfree(relu);
    verifier(ok_rw, "Disque : ecrire puis relire un secteur");

    /* Le disque brut, sans ext2 : 4 Mo lus par paquets de 64 Ko (la vitesse du pilote seul).
     * Compte avec le compteur du processeur (TSC), etalonne au demarrage. */
    uint32_t par_ms = tsc_par_tic() / 2560;               /* en unites de 256 cycles */
    tsc_par_ms = par_ms;
    uint8_t *paquet = kmalloc(64 * 1024);
    uint32_t t0 = tsc_haut();
    int ok_brut = paquet != 0;
    for (uint32_t s = 0; ok_brut && s < 8192; s += 128) ok_brut = disque_lire(s, 128, paquet) == 0;
    uint32_t ms = par_ms ? (tsc_haut() - t0) / par_ms : 0;
    kfree(paquet);
    verifier(ok_brut, "Disque : lire 4 Mo bruts par paquets de 64 Ko");
    kprintf("       disque brut : %u Ko/s (%u ms pour 4 Mo)\n", ms ? 4096 * 1000 / ms : 4096 * 100, ms);

monter:;
    struct fichier_info f_tmp;
    if (fs_monter() < 0) { verifier(0, "ext2 : monter le systeme de fichiers"); return -1; }
    ok("ext2 : systeme de fichiers monte");
    /* fichiers effaces mais encore ouverts quand la machine a ete coupee */
    int orphelins = fs_liberer_orphelins();
    verifier(orphelins >= 0, "ext2 : fichiers orphelins liberes");
    if (orphelins > 0) kprintf("       (%d fichier(s) orphelin(s) d'un arret brusque liberes)\n", orphelins);
    /* /tmp et /dev/shm sont vides a chaque demarrage, comme le tmpfs de Linux
     * (ici sur le disque : un vrai tmpfs en memoire viendra plus tard) */
    uint32_t restes = vider_dossier("/tmp") + vider_dossier("/dev/shm");
    verifier(fs_chercher("/tmp", &f_tmp) == 0 && f_tmp.dossier, "ext2 : /tmp et /dev/shm remis a neuf");
    if (restes) kprintf("       (%u restes d'un demarrage precedent effaces)\n", restes);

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
    if (vraie_machine()) return 0;
    essais_ecriture();
    essais_ext2_vitesse();
    essais_disque_partage();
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
    size_t tas = tas_net();
    id = processus_lancer("/bin/bonjour", 0);
    tache_attendre((uint32_t)id);
    tache_dormir(30);
    verifier(pmm_pages_libres() == pages && tas_net() == tas,
             "Programme : sa memoire est entierement rendue");

    id = processus_lancer("/bin/crash", 0);
    tache_attendre((uint32_t)id);
    verifier(tache_dernier_code() == TUE_PAR(SIGSEGV), "Protection : un programme fautif est arrete (SIGSEGV), le noyau survit");

    verifier(processus_lancer("/bienvenue.txt", 0) == -9, "Chargeur : refuse un fichier sans bit x (EACCES, comme Linux)");
}

/* ---------- BusyBox : le vrai shell Linux et ses outils ---------- */
/* ---------- Clavier : on simule de vraies touches (codes du jeu 1) ---------- */
static int taper(const char *disposition, const uint8_t *codes, int n, const char *attendu) {
    char recu[32];
    int lg = 0;
    char c;
    entree_vider();
    clavier_choisir(disposition);
    for (int i = 0; i < n; i++) clavier_decoder(codes[i]);
    while (lg < (int)sizeof recu - 1 && entree_essayer(&c)) recu[lg++] = c;
    recu[lg] = 0;
    for (int i = 0; ; i++) {
        if (recu[i] != attendu[i]) return 0;
        if (!recu[i]) return 1;
    }
}
#define TAPER(disp, att, ...) \
    taper(disp, (const uint8_t[]){ __VA_ARGS__ }, sizeof((const uint8_t[]){ __VA_ARGS__ }), att)

static void essais_clavier(void) {
    /* Quebec (canadien-francais) */
    verifier(TAPER("ca", "é", 0x35, 0xB5), "Clavier Quebec : touche é");
    verifier(TAPER("ca", "É", 0x2A, 0x35, 0xB5, 0xAA), "Clavier Quebec : Maj + é = É");
    verifier(TAPER("ca", "ê", 0x1A, 0x9A, 0x12, 0x92), "Clavier Quebec : touche morte ^ puis e = ê");
    verifier(TAPER("ca", "ï", 0x2A, 0x1B, 0x9B, 0xAA, 0x17, 0x97), "Clavier Quebec : Maj+cedille (trema) puis i = ï");
    verifier(TAPER("ca", "ç", 0x1B, 0x9B, 0x2E, 0xAE), "Clavier Quebec : cedille puis c = ç");
    verifier(TAPER("ca", "à", 0x28, 0xA8, 0x1E, 0x9E), "Clavier Quebec : accent grave puis a = à");
    verifier(TAPER("ca", "@#\\", 0xE0, 0x38, 0x03, 0x83, 0xE0, 0xB8, 0x29, 0xA9, 0xE0, 0x38, 0x29, 0xE0, 0xB8),
             "Clavier Quebec : AltGr+2 = @, # et AltGr+# = \\");
    verifier(TAPER("ca", "!/'?", 0x2A, 0x02, 0x04, 0x33, 0x07, 0xAA), "Clavier Quebec : Maj+1 ! Maj+3 / Maj+, ' Maj+6 ?");
    verifier(TAPER("ca", "^", 0x1A, 0x39), "Clavier Quebec : ^ puis Espace = ^ seul");
    verifier(TAPER("ca", "ÉQe", 0x3A, 0xBA, 0x35, 0x10, 0x3A, 0xBA, 0x12), "Clavier Quebec : Verr. Maj (É, Q) puis retour");
    verifier(TAPER("ca", "\004\033[A", 0x1D, 0x20, 0xA0, 0x9D, 0xE0, 0x48, 0xE0, 0xC8), "Clavier : Ctrl+D et fleche haut");
    /* France (AZERTY) */
    verifier(TAPER("fr", "azé2", 0x10, 0x11, 0x03, 0x2A, 0x03, 0xAA), "Clavier AZERTY : a z é et Maj+é = 2");
    verifier(TAPER("fr", "€ô", 0xE0, 0x38, 0x12, 0xE0, 0xB8, 0x1A, 0x18), "Clavier AZERTY : AltGr+e = €, ^ puis o = ô");
    /* Etats-Unis */
    verifier(TAPER("us", "q[@", 0x10, 0x1A, 0x2A, 0x03, 0xAA), "Clavier americain : q [ @");
    entree_vider();
    clavier_choisir("ca");
}

/* Un programme ecrit 1000 lignes : la barre d'etat reste intacte et les lignes
 * 1 a H-2 montrent exactement les dernieres, jusqu'a 1000 (la derniere attend la
 * suite, vide). En mode texte (80 x 25) : 978 a 1000 ; en graphique (128 x 48) : 955 a 1000. */
static void essais_barre_defilement(void) {
    if (!console_barre_active()) return;
    char avant[241], apres[241], l[241];
    int L = console_largeur(), H = console_lignes() + 1;
    console_lire_ligne(0, avant);
    char *argv[] = { "seq", "1000", 0 };
    int id = processus_lancer("/bin/seq", argv);
    if (id > 0) tache_attendre((uint32_t)id);
    uint32_t f = irq_couper();                 /* la barre peut changer de minute : relue en meme temps */
    console_lire_ligne(0, apres);
    int bon = id > 0 && tache_dernier_code() == 0 && console_couleur_a(1, 0) == (BRUN | NOIR << 4);
    for (int y = 1; y <= H - 2 && bon; y++) {
        console_lire_ligne(y, l);
        uint32_t n = (uint32_t)(1000 - (H - 2) + y), v = 0;
        int x = 0;
        while (l[x] >= '0' && l[x] <= '9') v = v * 10 + (uint32_t)(l[x++] - '0');
        while (x < L && l[x] == ' ') x++;
        bon = v == n && x == L;
    }
    console_lire_ligne(H - 1, l);
    for (int x = 0; x < L && bon; x++) bon = l[x] == ' ';
    irq_restaurer(f);
    int barre = commence_par(apres, " LexCore ") && commence_par(avant, " LexCore ");
    verifier(bon && barre, "Barre d'etat : 1000 lignes (seq 1000), la barre reste, les dernieres lignes vont jusqu'a 1000");
}

static void essais_busybox(void) {
    struct fichier_info f;
    if (fs_chercher("/bin/busybox", &f) < 0) { kprintf("  (BusyBox absent du disque : essais sautes)\n"); return; }
    /* combien de nombres de 1 a 1000 contiennent un 7 ? (reponse : 271) */
    char *argv[] = { "sh", "-c", "seq 1 1000 | grep 7 | wc -l > /essais/busybox.txt", 0 };
    uint32_t taille = f.taille, avant = (uint32_t)tas_pic(1);
    int id = processus_lancer("/bin/sh", argv);
    if (id > 0) tache_attendre((uint32_t)id);
    uint32_t pris = (uint32_t)tas_pic(0) - avant;
    char lu[8] = {0};
    verifier(id > 0 && tache_dernier_code() == 0 && fs_chercher("/essais/busybox.txt", &f) == 0
             && fs_lire(&f, 0, lu, 4) == 4 && commence_par(lu, "271\n"),
             "BusyBox : sh lance \"seq | grep | wc > fichier\" (tubes + redirection)");
    if (pris > taille / 4) kprintf("  (le tas du noyau a servi %u Ko de plus)\n", pris / 1024);
    verifier(pris <= taille / 4, "BusyBox : les programmes se chargent par morceaux, jamais en entier dans le tas du noyau");
    fs_supprimer("/essais/busybox.txt", 0);
}

/* ---------- Essais de la compatibilite Linux ---------- */
/* ---------- Essais de la souris : de faux paquets passent par le controleur (D3) ---------- */
struct ev_souris { uint32_t sec, usec; uint16_t type, code; int32_t valeur; };

static int souris_attendre(int genre, uint32_t position, uint32_t voulu) {   /* voulu octets ou evenements */
    uint32_t depart = horloge_ticks();
    while (souris_position_depart(genre) - position < voulu && horloge_ticks() - depart < 50) tache_dormir(10);
    return souris_position_depart(genre) - position >= voulu;
}

static void essais_souris(void) {
    int n4 = souris_roulette();
    uint32_t pm = souris_position_depart(SOURIS_MICE), pe = souris_position_depart(SOURIS_EVDEV);
    /* un octet perdu (pas le bit 3), puis : bouton gauche, dx +5, dy -2 (vers le bas), roulette +1 */
    const uint8_t p1[] = { 0x00, 0x29, 0x05, 0xFE, 0x01 };
    for (int i = 0; i < 4 + n4; i++) souris_injecter(p1[i]);
    /* bouton relache, dx -200 (9 bits : signe + 0x38), dy +3, sans roulette */
    const uint8_t p2[] = { 0x18, 0x38, 0x03, 0x00 };
    for (int i = 0; i < 3 + n4; i++) souris_injecter(p2[i]);
    int arrive = souris_attendre(SOURIS_MICE, pm, 6);
    verifier(arrive, "Souris : les paquets passent par l'IRQ 12 (octet perdu ignore)");

    uint8_t m[16];
    int nm = souris_lire(SOURIS_MICE, &pm, m, sizeof m, 1);
    verifier(nm == 6 && m[0] == 0x29 && m[1] == 5 && m[2] == 0xFE && m[3] == 0x18 && m[4] == 0x81 && m[5] == 3,
             "Souris : /dev/input/mice, paquets de 3 octets (bouton, dx, dy, -200 borne a -127)");

    struct ev_souris e[16];
    souris_attendre(SOURIS_EVDEV, pe, n4 ? 9 : 8);
    int ne = souris_lire(SOURIS_EVDEV, &pe, (uint8_t *)e, sizeof e, 1) / (int)sizeof e[0];
    /* attendu : REL_X 5, REL_Y 2, [REL_WHEEL -1], BTN_LEFT 1, SYN ; REL_X -200, REL_Y -3, BTN_LEFT 0, SYN */
    static const struct { uint16_t type, code; int32_t valeur; int roue; } attendu[] = {
        { 2, 0, 5, 0 }, { 2, 1, 2, 0 }, { 2, 8, -1, 1 }, { 1, 0x110, 1, 0 }, { 0, 0, 0, 0 },
        { 2, 0, -200, 0 }, { 2, 1, -3, 0 }, { 1, 0x110, 0, 0 }, { 0, 0, 0, 0 } };
    int k = 0, bon = 1;
    for (uint32_t i = 0; i < sizeof attendu / sizeof attendu[0]; i++) {
        if (attendu[i].roue && !n4) continue;
        bon = bon && k < ne && e[k].type == attendu[i].type && e[k].code == attendu[i].code && e[k].valeur == attendu[i].valeur;
        k++;
    }
    verifier(bon && ne == k && e[0].sec > 1700000000u,
             "Souris : /dev/input/event0 (evdev) : REL_X, REL_Y, roulette, BTN_LEFT, SYN_REPORT, l'heure");
    uint8_t vide[16];
    verifier(souris_lire(SOURIS_EVDEV, &pe, vide, sizeof vide, 1) == -11, "Souris : plus rien a lire (EAGAIN)");
}

/* Le clavier en evdev (/dev/input/event1) : des codes du jeu 1 donnes directement */
static void essais_touches(void) {
    uint32_t pos = touches_position_depart();
    /* A enfoncee, repetee, relachee ; fleche haut (E0 48) enfoncee et relachee ;
     * Maj gauche relachee sans avoir ete enfoncee, faux Maj (E0 2A) et accuse FA : ignores */
    static const uint8_t codes[] = { 0x1E, 0x1E, 0x9E, 0xE0, 0x48, 0xAA, 0xE0, 0x2A, 0xFA, 0xE0, 0xC8 };
    for (uint32_t i = 0; i < sizeof codes; i++) touches_scancode(codes[i]);
    struct ev_souris e[16];
    int n = touches_lire(&pos, (uint8_t *)e, sizeof e, 1) / (int)sizeof e[0];
    static const struct { uint16_t type, code; int32_t valeur; } attendu[] = {
        { 1, 30, 1 }, { 0, 0, 0 }, { 1, 30, 2 }, { 0, 0, 0 }, { 1, 30, 0 }, { 0, 0, 0 },
        { 1, 103, 1 }, { 0, 0, 0 }, { 1, 103, 0 }, { 0, 0, 0 } };
    int bon = n == (int)(sizeof attendu / sizeof attendu[0]);
    for (int i = 0; bon && i < n; i++)
        bon = e[i].type == attendu[i].type && e[i].code == attendu[i].code && e[i].valeur == attendu[i].valeur;
    verifier(bon, "Clavier : /dev/input/event1 (evdev) : KEY_A 1, 2 (repetition), 0 ; KEY_UP (E0) ; le reste ignore");
    uint8_t vide[16];
    verifier(touches_lire(&pos, vide, sizeof vide, 1) == -11, "Clavier : evdev, plus rien a lire (EAGAIN)");
}

static int lancer_et_attendre(const char *chemin) {
    int id = processus_lancer(chemin, 0);
    if (id <= 0) return -1;
    tache_attendre((uint32_t)id);
    return tache_dernier_code();
}

/* ---------- Endurance (option endurance=N : N minutes) ----------
 * Tour apres tour, trois /bin/endurance roulent en meme temps qu'un des essais
 * Linux ordinaires (chacun son tour) ; un tour sur dix, le chaos. Apres chaque
 * tour, la memoire doit etre exactement la meme qu'apres le 2e (les premiers
 * tours remplissent les caches) : le tas a l'octet pres, et les pages libres en
 * comptant celles que le tas a prises pour grandir (il ne rend jamais les siennes).
 * Un nom finissant par * roule seul, apres les trois : /bin/fichiers compare l'espace
 * libre de tout le disque (les autres le feraient bouger), /bin/minuteries et /bin/reveil
 * mesurent des delais de reveil (/bin/reveil amene sa propre charge : six calculateurs). */
static const char *const tournante[] = {
    "/bin/famille", "/bin/fichiers*", "/bin/tubes", "/bin/dynamique", "/bin/peripheriques",
    "/bin/verrous", "/bin/systeme", "/bin/attente", "/bin/prises", "/bin/partage",
    "/bin/threads", "/bin/signaux", "/bin/minuteries*", "/bin/limites", "/bin/utilisateurs",
    "/bin/enclos", "/bin/portail", "/bin/course", "/bin/vitesse", "/bin/lire", "/bin/salut",
    "/bin/reveil*", "/bin/pty",
};
#define NB_TOURNANTE (sizeof tournante / sizeof tournante[0])
#define ENDURANCE_EN_MEME_TEMPS 3

static uint32_t pages_hors_tas(void) { return pmm_pages_libres() + (uint32_t)(tas_taille() / 4096); }

/* Les tours Wine (option endurance_wine=K : le 1er tour, puis un sur K) : bonjour.exe
 * par le Portail et cmd.exe en meme temps, deux clients du meme wineserver, pendant
 * que les trois /bin/endurance tournent. */
#define WINE_CMD "/opt/wine/lib/wine/i386-windows/cmd.exe"

/* ---------- essais=panne : le disque refuse une ecriture ----------
 * Roule seul, sur une copie du disque (make test-panne) : ext2 reste en lecture
 * seule jusqu'au redemarrage, les autres essais ne pourraient plus ecrire. */
static int lancer_code(const char *chemin, char *const argv[]) {
    int id = processus_lancer(chemin, argv);
    if (id <= 0) return -1;
    tache_attendre((uint32_t)id);
    return tache_dernier_code();
}

static void essais_panne(void) {
    static const char avant[] = "ecrit avant la panne\n";
    struct fichier_info f, g;
    int ok = fs_creer("/tmp/panne", 0, &f) == 0 && fs_ecrire(&f, 0, avant, sizeof avant - 1) == (int)sizeof avant - 1;
    verifier(ok && !fs_lecture_seule(), "Panne : /tmp/panne ecrit, ext2 en lecture et ecriture");

    disque_essai_panne(1);                     /* la prochaine ecriture echoue, puis le disque remarche */
    static uint8_t gros[16384];
    for (uint32_t i = 0; i < sizeof gros; i++) gros[i] = (uint8_t)(i * 7);
    int r = fs_ecrire(&f, sizeof avant - 1, gros, sizeof gros);
    verifier(r == -5 && fs_lecture_seule(), "Panne : l'ecriture refusee par le disque rend EIO, ext2 passe en lecture seule");

    int creer = fs_creer("/tmp/apres", 0, &g), ecrire = fs_ecrire(&f, 0, "x", 1);
    int tronquer = fs_tronquer(&f, 0), supprimer = fs_supprimer("/tmp/panne", 0);
    int renommer = fs_renommer("/tmp/panne", "/tmp/autre"), dater = fs_dater(&f, 1, 1);
    int droits = fs_permissions(&f, 0600), lien = fs_lien_creer("/tmp/panne", "/tmp/lien");
    verifier(creer == -30 && ecrire == -30 && tronquer == -30 && supprimer == -30 && renommer == -30 &&
             dater == -30 && droits == -30 && lien == -30,
             "Panne : ensuite, le disque remarche mais creer, ecrire, couper, supprimer, renommer, dater... rendent EROFS");

    char lu[sizeof avant];
    struct fichier_info h;
    ok = fs_chercher("/tmp/panne", &h) == 0 && h.taille == sizeof avant - 1 &&
         fs_lire(&h, 0, lu, sizeof avant - 1) == (int)sizeof avant - 1;
    for (uint32_t i = 0; ok && i < sizeof avant - 1; i++) ok = lu[i] == avant[i];
    verifier(ok && fs_chercher("/tmp/apres", &g) < 0,
             "Panne : la lecture marche ; /tmp/panne a ce qui etait ecrit avant, rien de l'ecriture refusee");

    char *cat[] = { "cat", "/tmp/panne", 0 };
    char *touch[] = { "touch", "/tmp/nouveau", 0 };
    char *ecrase[] = { "sh", "-c", "echo x > /tmp/panne", 0 };
    int c_cat = lancer_code("/bin/busybox", cat), c_touch = lancer_code("/bin/busybox", touch);
    int c_ecrase = lancer_code("/bin/busybox", ecrase);
    verifier(c_cat == 0 && c_touch != 0 && c_ecrase != 0 && fs_chercher("/tmp/nouveau", &g) < 0,
             "Panne : un programme lit encore (cat) ; touch et sh > fichier recoivent \"Read-only file system\"");
}

static int lancer_wine(const char *chemin, char *const argv[], uint32_t tour) {
    int id = processus_lancer(chemin, argv);
    if (id <= 0) kprintf("  tour %u : %s ne demarre pas (%d)\n", tour, chemin, id);
    return id;
}

static void essais_endurance(uint32_t minutes, uint32_t wine_k) {
    struct fichier_info w;
    if (wine_k && fs_chercher(WINE_CMD, &w) < 0) {
        kprintf("\nEndurance : Wine n'est pas sur ce disque (%s).\n", WINE_CMD);
        verifier(0, "Endurance : Wine est installe pour les tours Wine");
        return;
    }
    kprintf("\nEndurance : %u minute(s), %u essais Linux en tournante, le chaos un tour sur dix", minutes,
            (uint32_t)NB_TOURNANTE);
    if (wine_k) kprintf(", Wine un tour sur %u", wine_k);
    kprintf(".\n");
    uint32_t depart = horloge_ticks(), fin = depart + minutes * 60 * 100;
    uint32_t tours = 0, rates = 0, fuites = 0, base_pages = 0, chaos_faits = 0, wine_faits = 0, traines = 0;
    uint32_t base_taches = tache_nombre();         /* noyau, inactive, horloge... : ceux qui restent */
    size_t base_tas = 0;
    int niveau = journal_niveau;
    while (horloge_ticks() < fin || tours < 3) {
        uint32_t t0 = horloge_ticks();
        tours++;
        const char *quoi;
        int rate = 0;
        if (wine_k && tours % 10 != 0 && (tours - 1) % wine_k == 0) {
            quoi = "Wine (bonjour.exe + cmd.exe)";
            char *bonjour[] = { "bonjour.exe", "un", "deux", 0 };
            char *cmd[] = { "cmd.exe", "/c", "echo", "endurance-wine", 0 };
            int ids[ENDURANCE_EN_MEME_TEMPS + 2];
            for (int i = 0; i < ENDURANCE_EN_MEME_TEMPS; i++) ids[i] = processus_lancer("/bin/endurance", 0);
            ids[ENDURANCE_EN_MEME_TEMPS] = lancer_wine("/bin/bonjour.exe", bonjour, tours);
            ids[ENDURANCE_EN_MEME_TEMPS + 1] = lancer_wine(WINE_CMD, cmd, tours);
            for (int i = 0; i < ENDURANCE_EN_MEME_TEMPS + 2; i++) {
                if (ids[i] <= 0) { rate = 1; continue; }
                tache_attendre((uint32_t)ids[i]);
                if (tache_dernier_code() != 0) {
                    rate = 1;
                    kprintf("  tour %u : %s a rendu le code %d\n", tours,
                            i < ENDURANCE_EN_MEME_TEMPS ? "/bin/endurance" : i == ENDURANCE_EN_MEME_TEMPS ? "bonjour.exe" : "cmd.exe",
                            tache_dernier_code());
                }
            }
            wine_faits++;
        } else if (tours % 10 == 0) {                  /* le chaos, seul : des milliers d'appels au hasard */
            quoi = "/bin/chaos";
            journal_niveau = JOURNAL_NON;
            rate = lancer_et_attendre(quoi) != 0;
            journal_niveau = niveau;
            chaos_faits++;
        } else {
            int ids[ENDURANCE_EN_MEME_TEMPS + 1];
            static char chemin[32];
            const char *nom = tournante[(tours - 1) % NB_TOURNANTE];
            uint32_t n = 0;
            while (nom[n] && nom[n] != '*' && n < sizeof chemin - 1) { chemin[n] = nom[n]; n++; }
            chemin[n] = 0;
            int seul = nom[n] == '*';
            quoi = chemin;
            for (int i = 0; i < ENDURANCE_EN_MEME_TEMPS; i++) ids[i] = processus_lancer("/bin/endurance", 0);
            if (!seul) ids[ENDURANCE_EN_MEME_TEMPS] = processus_lancer(quoi, 0);
            for (int i = 0; i <= ENDURANCE_EN_MEME_TEMPS; i++) {
                if (i == ENDURANCE_EN_MEME_TEMPS && seul) ids[i] = processus_lancer(quoi, 0);
                if (ids[i] <= 0) { rate = 1; continue; }
                tache_attendre((uint32_t)ids[i]);
                if (tache_dernier_code() != 0) {
                    rate = 1;
                    kprintf("  tour %u : %s a rendu le code %d\n", tours,
                            i < ENDURANCE_EN_MEME_TEMPS ? "/bin/endurance" : quoi, tache_dernier_code());
                }
            }
        }
        /* Attendre que tout le monde soit parti : wineserver reste quelques secondes apres
         * son dernier client, et aucun petit-enfant ne doit trainer. Au plus une minute. */
        uint32_t attente = horloge_ticks();
        tache_dormir(30);
        while (tache_nombre() > base_taches && horloge_ticks() - attente < 60 * 100) tache_dormir(100);
        if (tache_nombre() > base_taches) {
            rate = 1;
            traines++;
            kprintf("  tour %u : %u tache(s) encore la apres une minute\n", tours, tache_nombre() - base_taches);
            while (tache_nombre() > base_taches && horloge_ticks() - attente < 300 * 100) tache_dormir(100);
        }
        uint32_t pages = pages_hors_tas();
        size_t tas = tas_net();
        if (tours == 2) { base_pages = pages; base_tas = tas; }
        int fuite = tours > 2 && (pages != base_pages || tas != base_tas);
        rates += rate;
        fuites += fuite;
        kprintf("Tour %u (%u s, %s) : %s ; pages libres %u, tas %u octets%s\n", tours,
                (horloge_ticks() - t0) / 100, quoi, rate ? "ECHEC" : "juste", pages, (uint32_t)tas,
                fuite ? " <- la memoire a change" : "");
    }
    disque_vider();
    kprintf("\nEndurance finie : %u tours en %u s (%u chaos, %u Wine), %u rate(s), %u fois la memoire a change.\n",
            tours, (horloge_ticks() - depart) / 100, chaos_faits, wine_faits, rates, fuites);
    verifier(rates == 0, "Endurance : chaque tour est juste (endurance x3 + un essai Linux, Wine, ou le chaos)");
    verifier(traines == 0, "Endurance : apres chaque tour, tous les processus sont partis (wineserver compris)");
    if (wine_k) verifier(wine_faits > 0, "Endurance : des tours Wine ont roule");
    verifier(fuites == 0, "Endurance : apres chaque tour, toute la memoire est revenue (pages et tas a l'octet pres)");
    verifier(objets_morts_touches() == 0, "Endurance : aucun fichier ouvert touche apres sa fermeture (quarantaine)");
    verifier(partage_nombre() == 0, "Endurance : memoire partagee, tout est rendu");
}

static void essais_linux(void) {
    verifier(lancer_et_attendre("/bin/salut") == 0,
             "Linux : programme gcc + glibc (printf, malloc, uname, virgule flottante)");
    verifier(lancer_et_attendre("/bin/lire") == 0, "Linux : fopen / fgets / fscanf / fseek sur ext2");

    /* Le tas du noyau a grandi une fois pour charger ces gros programmes ;
     * a partir de maintenant, relancer ne doit plus rien couter. */
    tache_dormir(30);
    uint32_t pages = pmm_pages_libres();
    size_t tas = tas_net();
    lancer_et_attendre("/bin/salut");
    lancer_et_attendre("/bin/lire");
    tache_dormir(30);
    verifier(pmm_pages_libres() == pages && tas_net() == tas,
             "Linux : memoire des programmes entierement rendue");

    verifier(lancer_et_attendre("/bin/famille") == 0, "Linux : fork, execve, waitpid (programme glibc)");
    verifier(lancer_et_attendre("/bin/fichiers") == 0, "Linux : creer, ecrire, renommer, lister, supprimer (glibc)");
    verifier(lancer_et_attendre("/bin/tubes") == 0, "Linux : tubes, dup2, fcntl, dossier courant (glibc)");
    verifier(lancer_et_attendre("/bin/dynamique") == 0, "Linux : programme dynamique (ld-linux.so.2, libc.so.6, libm.so.6)");
    verifier(lancer_et_attendre("/bin/peripheriques") == 0, "Linux : /dev/null, /dev/zero, /dev/urandom, /tmp");
    verifier(lancer_et_attendre("/bin/verrous") == 0, "Linux : verrous de fichiers, permissions, /proc/self/exe, statfs");
    verifier(lancer_et_attendre("/bin/minuteries") == 0, "Linux : horloge fine, alarm, setitimer, MAP_FIXED bas");
    verifier(lancer_et_attendre("/bin/reveil") == 0, "Ordonnanceur : une tache reveillee (horloge ou tube) passe devant 6 calculateurs");
    verifier(lancer_et_attendre("/bin/systeme") == 0, "Linux : liens symboliques, socket, posix_spawn, TLS, /proc, /sys");
    verifier(lancer_et_attendre("/bin/portail") == 0, "Blindage : le Portail refuse proprement 16 fichiers douteux (ELF et .exe pieges)");
    verifier(lancer_et_attendre("/bin/limites") == 0, "Blindage : limites par processus (fichiers, memoire, tas, processeur)");
    verifier(lancer_et_attendre("/bin/utilisateurs") == 0, "Blindage : vrais utilisateurs (wine ne touche pas aux fichiers ni aux processus de root)");
    verifier(lancer_et_attendre("/bin/enclos") == 0, "Blindage : l'enclos (hors des dossiers permis, rien n'existe ; ni lien ni .. n'en sortent)");

    verifier(lancer_et_attendre("/bin/vitesse") == 0, "Disque : 4 Mo ecrits, relus du disque et du cache, octet par octet");
    verifier(lancer_et_attendre("/bin/course") == 0, "Disque : close et munmap pendant une lecture, 3 processus en meme temps");
    verifier(objets_morts_touches() == 0, "Blindage : aucun fichier ouvert touche apres sa fermeture (quarantaine)");

    /* Le chaos : des milliers d'appels au hasard. Le journal se tait le temps de
     * l'essai (sinon des milliers de "appel inconnu" sur la console), puis toute la
     * memoire doit etre revenue, a la page et a l'octet pres. */
    tache_dormir(30);
    uint32_t pages_chaos = pmm_pages_libres();
    size_t tas_chaos = tas_net();
    int niveau = journal_niveau;
    journal_niveau = JOURNAL_NON;
    int chaos = lancer_et_attendre("/bin/chaos");
    journal_niveau = niveau;
    tache_dormir(30);
    verifier(chaos == 0, "Blindage : le chaos (des milliers d'appels au hasard), le noyau tient");
    verifier(pmm_pages_libres() == pages_chaos && tas_net() == tas_chaos,
             "Blindage : apres le chaos, toute la memoire est rendue");
    verifier(lancer_et_attendre("/bin/attente") == 0, "Linux : poll, select, epoll (EPOLLET), eventfd");
    verifier(lancer_et_attendre("/bin/prises") == 0, "Linux : sockets Unix (connect/accept, SCM_RIGHTS)");
    verifier(lancer_et_attendre("/bin/partage") == 0, "Linux : memoire partagee (MAP_SHARED, fork, fichier, msync)");
    verifier(partage_nombre() == 0, "memoire partagee : tout est rendu a la fin");
    verifier(lancer_et_attendre("/bin/threads") == 0, "Linux : threads (pthread, mutex, cond, TLS, futex)");
    verifier(lancer_et_attendre("/bin/signaux") == 0, "Linux : signaux (sigaction, kill, SIGPIPE, SIGSEGV, EINTR, SA_RESTART)");
    essais_clavier();
    portail_mode_natif = 1;                    /* le chargeur de LexCore ; Wine prendrait des minutes ici */
    verifier(lancer_et_attendre("/bin/bonjour.exe") == 0, "Portail : un vrai .exe Windows roule sur LexCore (kernel32 recree)");
    portail_mode_natif = 0;
    essais_busybox();
    essais_barre_defilement();
    if (console_fb()) essais_ecran();
    if (souris_presente()) essais_souris();
    essais_touches();
    tache_dormir(30);
    lancer_et_attendre("/bin/famille");          /* deuxieme passage : rien ne doit fuir */
    tache_dormir(30);
    pages = pmm_pages_libres();
    tas = tas_net();
    lancer_et_attendre("/bin/famille");
    tache_dormir(30);
    verifier(pmm_pages_libres() == pages && tas_net() == tas,
             "Linux : fork / execve rendent toute leur memoire");
}

/* La barre d'etat (date et heure), par sa propre tache : redessinee quand la minute
 * change (rien ne bouge entre deux minutes, donc aucun scintillement) */
static void tache_horloge(void *arg) {
    (void)arg;
    uint32_t minute = 0xFFFFFFFFu;
    for (;;) {
        uint32_t m = temps_unix() / 60;
        if (m != minute) { minute = m; heure_barre_maj(); }
        disque_vider();                        /* comme Linux : les ecritures atteignent le disque en quelques secondes */
        tache_dormir(100);
    }
}

/* "bureau" sur la ligne du noyau (la cle USB) : le bureau part tout seul */
static void tache_bureau(void *arg) {
    (void)arg;
    int code = lancer_et_attendre("/usr/bin/lexos-demarrer");
    kprintf("\nLe bureau s'est arrete (code %d). Tape \"aide\" pour voir les commandes.\n", code);
}

static uint32_t module_debut, module_fin;

void kmain(uint32_t magie, struct multiboot_info *mbi) {
    console_init(magie == MULTIBOOT_MAGIE && (mbi->drapeaux & MB_DRAPEAU_ECRAN) && mbi->ecran_type == 1);

    console_couleur(JAUNE, NOIR);
    kputs("  _                 ____\n"
          " | |    _____  __  / ___|___  _ __ ___\n"
          " | |   / _ \\ \\/ / | |   / _ \\| '__/ _ \\\n"
          " | |__|  __/>  <  | |__| (_) | | |  __/\n"
          " |_____\\___/_/\\_\\  \\____\\___/|_|  \\___|\n\n");
    console_couleur(BLANC, NOIR);
    kprintf("LexCore v%s - le coeur de LexOS\n", LEXCORE_VERSION);
    kprintf("Projet signe Alex Marceau Prevost, construit avec Claude\n\n");
    console_couleur(GRIS_CLAIR, NOIR);

    if (magie != MULTIBOOT_MAGIE) {
        console_couleur(ROUGE_CLAIR, NOIR);
        kprintf("Demarrage non Multiboot (magie %08x)\n", magie);
        return;
    }
    ok("Demarrage Multiboot");
    if (mbi->drapeaux & (1 << 2)) {            /* copiee avant que sa page soit reprise */
        const char *c = PHYS(mbi->ligne_commande);
        uint32_t i = 0;
        for (; c[i] && i < sizeof ligne_noyau - 1; i++) ligne_noyau[i] = c[i];
        ligne_noyau[i] = 0;
        if (i) kprintf("       ligne de commande : %s\n", ligne_noyau);
    }
    /* Multiboot 1 ne le dit pas : c'est le menu de GRUB qui l'ajoute ($grub_platform) */
    if (option("micrologiciel=efi")) kprintf("       Demarre par : UEFI\n");
    else if (option("micrologiciel=pc")) kprintf("       Demarre par : BIOS\n");

    gdt_init();          ok("GDT (segments memoire)");
    idt_init();          ok("IDT (table des interruptions)");

    pmm_init(mbi);
    materiel_memoire(mbi);
    kprintf("[ OK ] Memoire physique : %u Mo utilisables (%u pages libres)\n",
            pmm_pages_totales() / 256, pmm_pages_libres());
    if (option("vraie-machine")) disque_verrouiller_toujours();
    if (mbi->drapeaux & (1 << 3) && mbi->mods_nombre) {      /* l'image du disque, mise en memoire par le chargeur */
        const uint32_t *m = PHYS(mbi->mods_adresse);
        module_debut = m[0]; module_fin = m[1];
        pmm_reserver(module_debut, module_fin);
        disque_memoire(module_debut, module_fin - module_debut);
        kprintf("[ OK ] Disque en memoire : %u Mo a %08x, %u Mo de RAM restent\n", (module_fin - module_debut) >> 20,
                module_debut, pmm_pages_libres() / 256);
    }
    pages_init();        ok("Pagination activee (memoire virtuelle)");
    tas_init();          ok("Tas du noyau (kmalloc)");
    {   /* l'ecran graphique que le chargeur a prepare ; sinon, le mode texte VGA */
        char raison[192] = "";
        if (option("ecran=texte")) {
            console_rester_texte();
            kprintf("       Ecran : mode texte VGA (option ecran=texte)\n");
            if (mbi->drapeaux & MB_DRAPEAU_ECRAN)
                kprintf("       (le chargeur donnait %u x %u x %u, type %u)\n", mbi->ecran_largeur, mbi->ecran_hauteur,
                        (uint32_t)mbi->ecran_bpp, (uint32_t)mbi->ecran_type);
        }
        else if (console_graphique(mbi, raison)) {
            static char ligne[256];
            int garde = 0;
            for (int y = 0; y < 25; y++) { console_lire_ligne(y, ligne); if (commence_par(ligne, "LexCore v")) garde = 1; }
            kprintf("[ OK ] Ecran graphique %u x %u (donne par le chargeur), console de %u x %u cases\n",
                    console_fb()->largeur, console_fb()->hauteur, console_largeur(), console_fb()->hauteur / 16);
            verifier(garde, "Ecran graphique : les lignes ecrites avant lui sont gardees");
        }
        else { console_rester_texte(); kprintf("       Ecran : mode texte VGA (%s)\n", raison); }
    }
    essais_memoire();

    horloge_init(100);   ok("Horloge (100 Hz)");
    temps_init();
    if (option("cmos=local")) temps_cmos_local();
    if (!option("horloge=non")) { heure_barre_maj(); console_barre(1); }
    clavier_init();
    kprintf(clavier_reponse() == 2 ? "[ OK ] Clavier\n" : clavier_reponse() ? "       Clavier : pas de reponse\n" : "       Clavier : aucun controleur PS/2\n");
    if (souris_init()) kprintf("[ OK ] Souris PS/2 : trouvee%s, /dev/input/mice et /dev/input/event0\n",
                               souris_roulette() ? ", avec roulette (IntelliMouse)" : "");
    else kprintf("       Souris : aucune souris PS/2\n");
    __asm__ volatile ("sti");

    switch (horloge_etalonner(option("compteur=tsc") ? "tsc" : option("compteur=hpet") ? "hpet" : option("compteur=pit") ? "pit" : 0)) {
    case COMPTEUR_TSC:
        kprintf("[ OK ] Interruptions actives ; le temps vient du TSC%s (%u Mhz)\n",
                tsc_invariant() ? " invariant" : ", demande", tsc_par_tic() / 10000);
        break;
    case COMPTEUR_HPET:
        kprintf("[ OK ] Interruptions actives ; le temps vient du HPET (%u kHz ; TSC %s)\n",
                compteur_par_tic() / 10, tsc_invariant() ? "invariant" : "pas invariant");
        break;
    default: {                                 /* l'ancienne verification, 50 tics */
        uint32_t depart = horloge_ticks();
        while (horloge_ticks() - depart < 50) __asm__ volatile ("hlt");
        ok("Interruptions actives (ni TSC invariant ni HPET : un tic par interruption)");
    } }
    essais_horloge();
    essais_heure();

    tache_init();        ok("Multitache (ordonnanceur tourniquet, 10 ms)");
    essais_multitache();
    tache_creer("horloge", tache_horloge, 0);
    if (console_fb()) { tache_creer("ecran", tache_ecran, 0); console_tache_prete(); }

    tache_fpu_init();
    essais_pci();
    arret_init();
    if (option("disque=pio")) disque_forcer_pio();
    if (option("ahci=boucle")) ahci_sans_interruption();
    if (essais_disque() == 0) {
        if (option("essais=disque")) {
            verifier(lancer_et_attendre("/bin/vitesse") == 0, "Disque : 4 Mo ecrits, relus du disque et du cache, octet par octet");
            verifier(lancer_et_attendre("/bin/course") == 0, "Disque : close et munmap pendant une lecture, 3 processus en meme temps");
            verifier(objets_morts_touches() == 0, "Blindage : aucun fichier ouvert touche apres sa fermeture (quarantaine)");
            disque_vider();
            kprintf("\nEssais du disque finis (%d en echec).\n", echecs);
            if (option("sortie=qemu")) outb(0xF4, echecs ? 1 : 0);   /* QEMU (isa-debug-exit) s'arrete la */
        }
        else if (option("essais=panne")) {
            essais_panne();
            kprintf("\nEssais de la panne finis (%d en echec).\n", echecs);
            if (option("sortie=qemu")) outb(0xF4, echecs ? 1 : 0);
        }
        else if (option_nombre("endurance=")) {
            essais_endurance(option_nombre("endurance="), option_nombre("endurance_wine="));
            kprintf("\nEssais d'endurance finis (%d en echec).\n", echecs);
            if (option("sortie=qemu")) outb(0xF4, echecs ? 1 : 0);
        }
        else if (option("essais=verrou")) {
            essais_verrou();
            kprintf("\nEssais du verrou finis (%d en echec).\n", echecs);
            if (option("sortie=qemu")) outb(0xF4, echecs ? 1 : 0);
        }
        else if (vraie_machine()) {
            verifier(lancer_et_attendre("/bin/bonjour") == 0, "Programme : /bin/bonjour roule depuis le disque en memoire");
            kprintf("       Mode vraie machine : les essais qui ecrivent sont sautes\n");
        }
        else { essais_programmes(); essais_linux(); }
    }
    serie_activer_reception();

    if (echecs) {
        console_couleur(ROUGE_CLAIR, NOIR);
        kprintf("\n%d essai(s) en echec.\n", echecs);
    }
    uint32_t l;
    materiel_ecrire(option("micrologiciel=efi") ? "UEFI" : option("micrologiciel=pc") ? "BIOS" : "par le chargeur (BIOS ou UEFI : pas dit)");
    console_couleur(BLANC, NOIR);
    kputs("\n"); kputs(materiel_texte(&l));
    if (vraie_machine() && option("bureau") && console_fb()) {      /* le temps de prendre une photo */
        kputs("\nLe bureau s'ouvre dans 6 secondes. Pour relire ces lignes : Terminal, puis materiel\n");
        tache_dormir(6000);
    }
    console_couleur(CYAN_CLAIR, NOIR);
    kputs("\nLexCore est pret. Tape \"aide\" pour voir les commandes.\n\n");
    console_couleur(GRIS_CLAIR, NOIR);

    if (option("bureau") && console_fb()) tache_creer("bureau", tache_bureau, 0);
    tache_creer("shell", shell_tache, 0);
    for (;;) tache_dormir(1000);               /* le noyau se repose ; le shell prend le relais */
}
