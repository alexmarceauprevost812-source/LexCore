/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - le Portail, monde Windows : chargeur PE 32 bits et kernel32 minimal
 *
 * Un .exe Windows (format PE/COFF, documente publiquement par Microsoft) contient :
 *   - un en-tete DOS ("MZ") qui pointe vers l'en-tete PE ("PE\0\0") ;
 *   - des sections (.text, .rdata, .data...) a placer a ImageBase + leur adresse ;
 *   - une table de relocations (.reloc) pour pouvoir le placer ailleurs ;
 *   - une table d'importations : "j'ai besoin de KERNEL32.dll!WriteFile", etc.
 *
 * LexCore n'a pas (et n'aura jamais) le code de Microsoft. Chaque fonction
 * importee est reliee a un PONT de 16 octets, place juste apres l'image :
 *       mov  eax, <numero>      ; quelle fonction
 *       int  0x81               ; entrer dans le noyau (porte du monde Windows)
 *       ret  <arguments * 4>    ; convention stdcall : l'appele depile
 * Le noyau lit les arguments sur la pile du programme et fait le travail.
 * (Windows NT utilisait int 0x2E ; sur LexCore ce vecteur sert au disque.) */
#include <stdint.h>
#include "portail.h"
#include "processus.h"
#include "memoire.h"
#include "tache.h"
#include "console.h"
#include "appels.h"

#define PILE_HAUT       ESPACE_UTILISATEUR_FIN
#define PILE_PAGES      64
#define MMAP_HAUT       0xB0000000u
#define BASE_DEPLACEE   0x01000000u      /* ou va un .exe qui ne peut pas rester a son ImageBase */
#define IMAGE_MAX       (64u << 20)
#define PONT_OCTETS     16

/* ---------- Format PE ---------- */
#define MACHINE_I386        0x014C
#define OPTIONNEL_PE32      0x010B
#define CAR_RELOCS_ENLEVEES 0x0001
#define REPERTOIRE_IMPORTS  1
#define REPERTOIRE_RELOCS   5
#define RELOC_RIEN          0
#define RELOC_32BITS        3

struct pe_coff {
    uint32_t signature;                   /* "PE\0\0" */
    uint16_t machine, nb_sections;
    uint32_t date, symboles, nb_symboles;
    uint16_t taille_optionnel, caracteristiques;
} __attribute__((packed));

struct pe_repertoire { uint32_t adresse, taille; } __attribute__((packed));

struct pe_optionnel {
    uint16_t magie;
    uint8_t  version_lieur[2];
    uint32_t taille_code, taille_donnees, taille_bss, entree, base_code, base_donnees;
    uint32_t image_base, alignement_sections, alignement_fichier;
    uint16_t versions[6];
    uint32_t win32, taille_image, taille_entetes, somme;
    uint16_t sous_systeme, caracteristiques_dll;
    uint32_t pile_reserve, pile_engagee, tas_reserve, tas_engage, chargeur, nb_repertoires;
    struct pe_repertoire repertoires[16];
} __attribute__((packed));

struct pe_section {
    char     nom[8];
    uint32_t taille_virtuelle, adresse, taille_brute, position_brute;
    uint32_t relocs, lignes;
    uint16_t nb_relocs, nb_lignes;
    uint32_t caracteristiques;
} __attribute__((packed));

struct pe_import {
    uint32_t noms, date, suite, nom_dll, adresses;
} __attribute__((packed));

/* ---------- kernel32 recree par LexCore ---------- */
#define POIGNEE(fd)   (0x10u + (uint32_t)(fd))  /* nos "HANDLE" : jamais 0 ni -1 */

enum { F_GETSTDHANDLE, F_WRITEFILE, F_EXITPROCESS, F_GETCOMMANDLINEA };

struct fonction_windows {
    const char *dll, *nom;
    uint8_t nb_arguments;
};

static const struct fonction_windows fonctions[] = {
    [F_GETSTDHANDLE]    = { "kernel32.dll", "GetStdHandle",    1 },
    [F_WRITEFILE]       = { "kernel32.dll", "WriteFile",       5 },
    [F_EXITPROCESS]     = { "kernel32.dll", "ExitProcess",     1 },
    [F_GETCOMMANDLINEA] = { "kernel32.dll", "GetCommandLineA", 0 },
};
#define NB_FONCTIONS (int)(sizeof fonctions / sizeof fonctions[0])

static int meme_nom(const char *a, const char *b) {           /* sans tenir compte des majuscules */
    for (;; a++, b++) {
        char x = *a, y = *b;
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y) return 0;
        if (!x) return 1;
    }
}

static int chercher_fonction(const char *dll, const char *nom) {
    for (int i = 0; i < NB_FONCTIONS; i++)
        if (meme_nom(fonctions[i].dll, dll) && meme_nom(fonctions[i].nom, nom)) return i;
    return -1;
}

/* ---------- Chargeur ---------- */
int portail_est_windows(const uint8_t *image, uint32_t taille) {
    return taille >= 0x40 && image[0] == 'M' && image[1] == 'Z';
}

/* En-tetes d'un .exe 32 bits x86, tous dans le fichier. Chaque test est ecrit
 * "a > taille - b" plutot que "a + b > taille" : une addition piegee ne peut pas
 * faire le tour des 32 bits et passer le test. 0 si valide, -2 sinon. */
#define TAILLE_OPT_FIXE 96                      /* en-tete optionnel PE32 sans ses repertoires */
static int pe_entetes(const uint8_t *f, uint32_t taille, const struct pe_coff **coff,
                      const struct pe_optionnel **opt, uint32_t *pos_sections, uint32_t *nb_rep) {
    if (!portail_est_windows(f, taille)) return -2;
    uint32_t pos_pe = *(const uint32_t *)(f + 0x3C);
    if (taille < sizeof(struct pe_coff) + TAILLE_OPT_FIXE ||
        pos_pe > taille - sizeof(struct pe_coff) - TAILLE_OPT_FIXE) return -2;
    const struct pe_coff *c = (const struct pe_coff *)(f + pos_pe);
    const struct pe_optionnel *o = (const struct pe_optionnel *)(c + 1);
    if (c->signature != 0x00004550 || c->machine != MACHINE_I386 || o->magie != OPTIONNEL_PE32) return -2;
    uint32_t reste = taille - pos_pe - sizeof *c;               /* octets apres l'en-tete COFF */
    if (c->taille_optionnel < TAILLE_OPT_FIXE || c->taille_optionnel > reste) return -2;
    uint32_t n = o->nb_repertoires < 16 ? o->nb_repertoires : 16;
    uint32_t place = (c->taille_optionnel - TAILLE_OPT_FIXE) / sizeof(struct pe_repertoire);
    if (n > place) n = place;                                   /* jamais lus hors de l'en-tete */
    uint32_t pos = pos_pe + sizeof *c + c->taille_optionnel;
    if (c->nb_sections > (taille - pos) / sizeof(struct pe_section)) return -2;
    if (coff) *coff = c;
    if (opt) *opt = o;
    if (pos_sections) *pos_sections = pos;
    if (nb_rep) *nb_rep = n;
    return 0;
}

int portail_pe_valide(const uint8_t *image, uint32_t taille) {
    return pe_entetes(image, taille, 0, 0, 0, 0) == 0;
}

/* Une chaine a l'adresse relative rva, entierement dans l'image */
static const char *chaine_image(const uint8_t *img, uint32_t taille, uint32_t rva) {
    if (rva >= taille) return 0;
    for (uint32_t i = rva; i < taille; i++) if (!img[i]) return (const char *)img + rva;
    return 0;
}

static void ecrire_dans(uint32_t *rep, uint32_t virt, const void *src, uint32_t n) {
    const uint8_t *s = src;
    while (n) {
        uint32_t dans = virt & 0xFFF, morceau = TAILLE_PAGE - dans;
        if (morceau > n) morceau = n;
        uint8_t *d = PHYS(pages_traduire_dans(rep, virt));
        for (uint32_t i = 0; i < morceau; i++) d[i] = s[i];
        s += morceau; virt += morceau; n -= morceau;
    }
}

static void erreur_import(const char *dll, const char *nom) {
    console_couleur(JAUNE, NOIR);
    kprintf("Portail : %s!%s n'existe pas encore dans LexCore\n", dll, nom);
    console_couleur(GRIS_CLAIR, NOIR);
}

int portail_charger(const char *chemin, const uint8_t *fichier, uint32_t taille_fichier,
                    char *const argv[], struct chargement *res) {
    (void)chemin;
    /* 1. En-tetes : "MZ", puis "PE\0\0" a la position e_lfanew */
    const struct pe_coff *coff;
    const struct pe_optionnel *opt;
    uint32_t pos_sections, nb_rep;
    if (pe_entetes(fichier, taille_fichier, &coff, &opt, &pos_sections, &nb_rep) < 0)
        return -2;                                  /* pas un .exe 32 bits x86 bien forme */
    uint32_t taille = opt->taille_image;
    if (taille < 64 || taille > IMAGE_MAX || opt->taille_entetes > taille ||
        opt->taille_entetes > taille_fichier || opt->entree >= taille) return -3;
    struct pe_repertoire imports = nb_rep > REPERTOIRE_IMPORTS ? opt->repertoires[REPERTOIRE_IMPORTS] : (struct pe_repertoire){0, 0};
    struct pe_repertoire relocs  = nb_rep > REPERTOIRE_RELOCS  ? opt->repertoires[REPERTOIRE_RELOCS]  : (struct pe_repertoire){0, 0};

    /* 2. Ou le placer ? A son ImageBase si possible, sinon ailleurs grace aux relocations
     *    (les .exe de mingw demandent 0x400000, la ou LexCore range son propre code). */
    uint32_t base = opt->image_base;
    int peut_bouger = relocs.taille && !(coff->caracteristiques & CAR_RELOCS_ENLEVEES);
    if (base < ESPACE_UTILISATEUR_DEBUT || base + taille > MMAP_HAUT || base + taille < base || (base & 0xFFFF)) {
        if (!peut_bouger) return -3;
        base = BASE_DEPLACEE;
    }

    /* 3. L'image complete, construite dans le noyau avant d'etre copiee */
    uint8_t *img = kmalloc(taille);
    if (!img) return -4;
    for (uint32_t i = 0; i < taille; i++) img[i] = 0;
    for (uint32_t i = 0; i < opt->taille_entetes; i++) img[i] = fichier[i];
    const struct pe_section *sec = (const struct pe_section *)(fichier + pos_sections);
    int erreur = 0;
    for (int i = 0; i < coff->nb_sections && !erreur; i++, sec++) {
        uint32_t n = sec->taille_brute;
        if (sec->taille_virtuelle && n > sec->taille_virtuelle) n = sec->taille_virtuelle;
        if (sec->adresse > taille || n > taille - sec->adresse ||
            sec->position_brute > taille_fichier || n > taille_fichier - sec->position_brute) { erreur = -3; break; }
        for (uint32_t j = 0; j < n; j++) img[sec->adresse + j] = fichier[sec->position_brute + j];
    }

    /* 4. Relocations : chaque adresse absolue du programme glisse de (base - ImageBase) */
    uint32_t ecart = base - opt->image_base;
    if (!erreur && ecart) {
        uint32_t p = relocs.adresse, fin;
        if (p > taille || relocs.taille > taille - p) erreur = -3;
        fin = erreur ? 0 : p + relocs.taille;
        while (!erreur && fin - p >= 8) {
            uint32_t page = *(uint32_t *)(img + p), octets = *(uint32_t *)(img + p + 4);
            if (octets < 8 || octets > fin - p) { erreur = -3; break; }
            for (uint32_t k = 8; k + 2 <= octets; k += 2) {
                uint16_t e = *(uint16_t *)(img + p + k);
                uint32_t type = e >> 12;
                if (type == RELOC_RIEN) continue;
                if (type != RELOC_32BITS || page > taille || (e & 0xFFF) > taille - page ||
                    page + (e & 0xFFF) > taille - 4) { erreur = -3; break; }
                uint32_t cible = page + (e & 0xFFF);
                *(uint32_t *)(img + cible) += ecart;
            }
            p += octets;
        }
    }

    /* 5. Importations : compter, puis relier chaque fonction a son pont */
    uint32_t fin_image = (base + taille + TAILLE_PAGE - 1) & ~(TAILLE_PAGE - 1);
    uint32_t nb_ponts = 0;
    if (!erreur && imports.taille) {
        for (uint32_t d = imports.adresse; !erreur; d += sizeof(struct pe_import)) {
            if (d > taille - sizeof(struct pe_import)) { erreur = -3; break; }
            const struct pe_import *imp = (const struct pe_import *)(img + d);
            if (!imp->nom_dll) break;
            const char *dll = chaine_image(img, taille, imp->nom_dll);
            uint32_t noms = imp->noms ? imp->noms : imp->adresses;
            if (!dll || !imp->adresses) { erreur = -3; break; }
            for (uint32_t k = 0; ; k += 4) {
                if (noms > taille - 4 || k > taille - 4 - noms ||
                    imp->adresses > taille - 4 || k > taille - 4 - imp->adresses) { erreur = -3; break; }
                uint32_t entree = *(uint32_t *)(img + noms + k);
                if (!entree) break;
                const char *nom = (entree & 0x80000000u) ? 0 : chaine_image(img, taille, entree + 2);
                int f = nom ? chercher_fonction(dll, nom) : -1;
                if (f < 0) { erreur_import(dll, nom ? nom : "(par numero)"); erreur = -5; break; }
                /* l'adresse du pont de cette fonction remplace l'entree de la table */
                *(uint32_t *)(img + imp->adresses + k) = fin_image + (uint32_t)f * PONT_OCTETS;
                nb_ponts++;
            }
        }
    }

    /* 6. Page des ponts : un pont par fonction connue, le pont de sortie, la ligne de commande */
    uint8_t *ponts = kmalloc(TAILLE_PAGE);
    if (!ponts) { kfree(img); return -4; }
    for (uint32_t i = 0; i < TAILLE_PAGE; i++) ponts[i] = 0xCC;          /* int3 partout ailleurs */
    for (int f = 0; f < NB_FONCTIONS; f++) {
        uint8_t *p = ponts + f * PONT_OCTETS;
        uint16_t depile = (uint16_t)(fonctions[f].nb_arguments * 4);
        p[0] = 0xB8; *(uint32_t *)(p + 1) = (uint32_t)f;                  /* mov eax, f */
        p[5] = 0xCD; p[6] = 0x81;                                        /* int 0x81 */
        if (depile) { p[7] = 0xC2; p[8] = depile & 0xFF; p[9] = depile >> 8; }   /* ret n */
        else p[7] = 0xC3;                                                /* ret */
    }
    /* Si le point d'entree revient, son resultat devient le code de sortie */
    uint32_t pont_sortie = NB_FONCTIONS * PONT_OCTETS;
    uint8_t *s = ponts + pont_sortie;
    s[0] = 0x50; s[1] = 0x50;                                            /* push eax ; push eax */
    s[2] = 0xB8; *(uint32_t *)(s + 3) = F_EXITPROCESS;                   /* mov eax, ExitProcess */
    s[7] = 0xCD; s[8] = 0x81;                                            /* int 0x81 */
    /* GetCommandLineA : les arguments reunis, comme Windows les donne */
    uint32_t pos_ligne = pont_sortie + PONT_OCTETS, n = pos_ligne;
    for (int a = 0; argv && argv[a] && n < TAILLE_PAGE - 4; a++) {
        if (a) ponts[n++] = ' ';
        int espace = 0;
        for (const char *c = argv[a]; *c; c++) if (*c == ' ') espace = 1;
        if (espace) ponts[n++] = '"';
        for (const char *c = argv[a]; *c && n < TAILLE_PAGE - 3; c++) ponts[n++] = (uint8_t)*c;
        if (espace) ponts[n++] = '"';
    }
    ponts[n] = 0;

    /* 7. Espace memoire du processus : image, ponts, pile */
    uint32_t *rep = 0;
    if (!erreur && !(rep = pages_creer_espace())) erreur = -4;
    if (!erreur && (processus_preparer_pages(rep, base, fin_image + TAILLE_PAGE) < 0 ||
                    processus_preparer_pages(rep, PILE_HAUT - PILE_PAGES * TAILLE_PAGE, PILE_HAUT) < 0))
        erreur = -4;
    if (!erreur) {
        ecrire_dans(rep, base, img, taille);
        ecrire_dans(rep, fin_image, ponts, TAILLE_PAGE);
        /* le point d'entree est appele comme une fonction : adresse de retour = pont de sortie */
        uint32_t retour = fin_image + pont_sortie;
        res->pile = PILE_HAUT - 16 - 4;
        ecrire_dans(rep, res->pile, &retour, 4);
    }
    kfree(img);
    kfree(ponts);
    (void)nb_ponts;
    if (erreur) { if (rep) pages_detruire_espace(rep); return erreur; }

    res->repertoire = rep;
    res->entree = base + opt->entree;
    res->brk = fin_image + TAILLE_PAGE;
    res->mmap_bas = 0;
    res->monde = MONDE_WINDOWS;
    res->ligne_commande = fin_image + pos_ligne;
    return 0;
}

/* ---------- int 0x81 : les fonctions de kernel32 ---------- */
static uint32_t ligne_commande_de(void) {
    struct processus_info *p = tache_processus();
    return p ? p->ligne_commande : 0;
}

uint32_t portail_appel(struct registres *r) {
    struct processus_info *proc = tache_processus();
    uint32_t f = r->eax;
    if (!proc || proc->monde != MONDE_WINDOWS || f >= (uint32_t)NB_FONCTIONS) {
        r->eax = 0;
        return (uint32_t)r;
    }
    /* arguments stdcall : juste au-dessus de l'adresse de retour */
    uint32_t args = r->esp_utilisateur + 4;
    if (!appels_memoire_ok(args, fonctions[f].nb_arguments * 4u)) {
        appels_lacher_tenus();
        tache_terminer_courante(TUE_PAR(SIGSEGV));
        return ordonnanceur((uint32_t)r);
    }
    const uint32_t *a = (const uint32_t *)args;

    switch (f) {
    case F_GETSTDHANDLE: {                          /* STD_INPUT -10, STD_OUTPUT -11, STD_ERROR -12 */
        int32_t quel = (int32_t)a[0];
        r->eax = (quel <= -10 && quel >= -12) ? POIGNEE(-10 - quel) : 0xFFFFFFFFu;
        break;
    }
    case F_WRITEFILE: {                             /* (poignee, tampon, octets, &ecrits, overlapped) */
        uint32_t ecrits = a[3];                     /* lu avant : l'ecriture peut dormir (tube plein) */
        int32_t n = a[0] >= 0x10 && a[0] < 0x10 + FD_MAX
                  ? appels_ecrire((int)(a[0] - 0x10), a[1], a[2]) : -1;
        uint32_t v = n > 0 ? (uint32_t)n : 0;
        if (ecrits && appels_memoire_ok(ecrits, 4)) copie_sure((void *)ecrits, &v, 4);
        r->eax = n >= 0;                            /* BOOL : 1 = reussi */
        break;
    }
    case F_EXITPROCESS:
        appels_lacher_tenus();
        tache_terminer_courante((int)(a[0] & 0xFF));
        return ordonnanceur((uint32_t)r);           /* ne revient jamais */
    case F_GETCOMMANDLINEA:
        r->eax = ligne_commande_de();
        break;
    }
    return (uint32_t)r;
}
