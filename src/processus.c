/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - chargeur ELF
 * Lit l'en-tete, cree un espace memoire neuf, y lit chaque segment PT_LOAD (morceau par
 * morceau : le programme entier ne passe jamais par le tas du noyau),
 * prepare la pile de demarrage exactement comme Linux (argc, argv, envp, auxv)
 * et lance le processus. Fonctionne pour nos programmes et pour les
 * programmes Linux statiques compiles avec gcc + glibc. */
#include <stdint.h>
#include "processus.h"
#include "memoire.h"
#include "tache.h"
#include "interruptions.h"
#include "portail.h"
#include "console.h"

#define ELF_MAGIE    0x464C457F                 /* "\x7FELF" */
#define ELF_32BITS   1
#define ELF_PETIT    1
#define ELF_EXEC     2
#define ELF_I386     3
#define PT_LOAD      1
#define PT_PHDR      6
#define PT_INTERP    3
#define ELF_DYN      3
#define AT_BASE      7
#define BASE_PIE     0x56555000u               /* ou Linux i386 place un programme PIE */

#define PILE_HAUT    ESPACE_UTILISATEUR_FIN     /* 0xC0000000, comme Linux */
#define PILE_PAGES   64                         /* 256 Ko */
#define MMAP_HAUT    0xB0000000u
#define ARGS_MAX     64

/* Vecteur auxiliaire Linux (auxv) */
#define AT_NULL    0
#define AT_PHDR    3
#define AT_PHENT   4
#define AT_PHNUM   5
#define AT_PAGESZ  6
#define AT_ENTRY   9
#define AT_UID    11
#define AT_EUID   12
#define AT_GID    13
#define AT_EGID   14
#define AT_HWCAP  16
#define AT_CLKTCK 17
#define AT_SECURE 23
#define AT_RANDOM 25
#define AT_EXECFN 31

struct elf_entete {
    uint32_t magie;
    uint8_t  classe, ordre, version, abi, pad[8];
    uint16_t type, machine;
    uint32_t version2, entree, ph_pos, sh_pos, drapeaux;
    uint16_t taille_entete, ph_taille, ph_nombre, sh_taille, sh_nombre, sh_noms;
} __attribute__((packed));

struct elf_segment {
    uint32_t type, decalage, virt, phys, taille_fichier, taille_memoire, drapeaux, alignement;
} __attribute__((packed));

/* Ecrit dans l'espace du processus en passant par la carte directe de la RAM */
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

int processus_preparer_pages(uint32_t *rep, uint32_t debut, uint32_t fin) {
    for (uint32_t p = debut & ~0xFFFu; p < fin; p += TAILLE_PAGE) {
        if (pages_traduire_dans(rep, p)) continue;     /* deja la (segments voisins) */
        uint32_t phys = pmm_allouer();
        if (!phys) return -1;
        uint32_t *z = PHYS(phys);
        for (int i = 0; i < 1024; i++) z[i] = 0;        /* le .bss doit etre a zero */
        if (pages_associer_dans(rep, p, phys, PAGE_ECRITURE | PAGE_UTILISATEUR) < 0) {
            pmm_liberer(phys);
            return -1;
        }
    }
    return 0;
}

static uint32_t hasard = 0x2545F491;
static uint32_t aleatoire(void) {
    hasard ^= hasard << 13; hasard ^= hasard >> 17; hasard ^= hasard << 5;
    return hasard ^ horloge_ticks();
}

/* Verifie l'en-tete ELF (programme ou bibliotheque partagee, i386) */
static int elf_valide(const uint8_t *image, uint32_t taille, int dyn_seulement) {
    const struct elf_entete *e = (const struct elf_entete *)image;
    if (taille < sizeof *e) return 0;
    if (e->magie != ELF_MAGIE || e->classe != ELF_32BITS || e->ordre != ELF_PETIT || e->machine != ELF_I386)
        return 0;
    if (e->type != ELF_DYN && (dyn_seulement || e->type != ELF_EXEC)) return 0;
    /* sans addition qui puisse deborder : ph_pos est lu tel quel dans le fichier */
    return e->ph_taille == sizeof(struct elf_segment) && e->ph_nombre > 0 && e->ph_pos <= taille &&
           e->ph_nombre <= (taille - e->ph_pos) / sizeof(struct elf_segment);
}

/* Etendue des segments PT_LOAD : [*bas, haut) en adresses du fichier ELF */
static uint32_t elf_etendue(const uint8_t *image, uint32_t *bas) {
    const struct elf_entete *e = (const struct elf_entete *)image;
    const struct elf_segment *seg = (const struct elf_segment *)(image + e->ph_pos);
    uint32_t mini = 0xFFFFFFFFu, maxi = 0;
    for (int i = 0; i < e->ph_nombre; i++, seg++) {
        if (seg->type != PT_LOAD || !seg->taille_memoire) continue;
        if (seg->virt < mini) mini = seg->virt;
        if (seg->virt + seg->taille_memoire > maxi) maxi = seg->virt + seg->taille_memoire;
    }
    *bas = mini == 0xFFFFFFFFu ? 0 : mini & ~0xFFFu;
    return maxi > *bas ? maxi - *bas : 0;
}

/* Lit un bout du fichier et le range dans l'espace rep, par morceaux. Avant la v0.51, tout
 * le fichier passait par le tas : deux busybox lances en meme temps le faisaient grossir
 * de 2 Mo, pour toujours (vu par l'endurance graphique : 2068 Ko, un busybox). */
#define MORCEAU 65536u

static int lire_dans(uint32_t *rep, uint32_t virt, const struct fichier_info *f, uint32_t pos, uint32_t n) {
    if (!n) return 0;
    uint8_t *tampon = kmalloc(n < MORCEAU ? n : MORCEAU);
    int r = tampon ? 0 : -4;
    while (n && !r) {
        uint32_t m = n < MORCEAU ? n : MORCEAU;
        if (fs_lire(f, pos, tampon, m) != (int)m) { r = -4; break; }
        ecrire_dans(rep, virt, tampon, m);
        virt += m; pos += m; n -= m;
    }
    kfree(tampon);
    return r;
}

/* Place les segments PT_LOAD du fichier f (sa tete : image) dans l'espace rep, decales de "decalage" */
struct elf_place { uint32_t entree, phdr, fin; };

static int elf_placer(uint32_t *rep, const struct fichier_info *f, const uint8_t *image, uint32_t decalage,
                      struct elf_place *res) {
    const struct elf_entete *e = (const struct elf_entete *)image;
    const struct elf_segment *seg = (const struct elf_segment *)(image + e->ph_pos);
    res->fin = res->phdr = 0;
    for (int i = 0; i < e->ph_nombre; i++, seg++) {
        if (seg->type == PT_PHDR) res->phdr = seg->virt + decalage;
        if (seg->type != PT_LOAD || seg->taille_memoire == 0) continue;
        uint32_t debut = seg->virt + decalage, fin = debut + seg->taille_memoire;
        if (debut < ESPACE_UTILISATEUR_DEBUT || fin > MMAP_HAUT || fin < debut ||
            seg->taille_fichier > seg->taille_memoire ||
            seg->decalage > f->taille || seg->taille_fichier > f->taille - seg->decalage) return -3;
        if (processus_preparer_pages(rep, debut, fin) < 0) return -4;
        int lu = lire_dans(rep, debut, f, seg->decalage, seg->taille_fichier);
        if (lu < 0) return lu;
        if (fin > res->fin) res->fin = fin;
        if (!res->phdr && seg->decalage <= e->ph_pos && e->ph_pos < seg->decalage + seg->taille_fichier)
            res->phdr = debut + (e->ph_pos - seg->decalage);
    }
    res->entree = e->entree + decalage;
    if (res->entree < ESPACE_UTILISATEUR_DEBUT || !pages_traduire_dans(rep, res->entree)) return -3;
    return 0;
}

#define PROGRAMME_MAX (64u << 20)   /* plus gros programme accepte */

static uint8_t *lire_debut(const struct fichier_info *f, uint32_t n) {
    uint8_t *image = n ? kmalloc(n) : 0;
    if (image && fs_lire(f, 0, image, n) != (int)n) { kfree(image); return 0; }
    return image;
}

/* La tete d'un programme : sa premiere page, ou plus si ses en-tetes ELF vont plus loin.
 * Un .exe est lu en entier (le Portail relie ses importations). *lus : ce qui est lu. */
static uint8_t *lire_tete(const struct fichier_info *f, uint32_t *lus) {
    *lus = f->taille < TAILLE_PAGE ? f->taille : TAILLE_PAGE;
    uint8_t *image = lire_debut(f, *lus);
    if (!image) return 0;
    const struct elf_entete *e = (const struct elf_entete *)image;
    uint32_t veut = *lus;
    if (portail_est_windows(image, *lus)) veut = f->taille;
    else if (*lus >= sizeof *e && e->magie == ELF_MAGIE && e->ph_taille == sizeof(struct elf_segment) && e->ph_pos <= f->taille &&
             e->ph_nombre <= (f->taille - e->ph_pos) / sizeof(struct elf_segment))
        veut = e->ph_pos + e->ph_nombre * sizeof(struct elf_segment);
    if (veut <= *lus) return image;
    kfree(image);
    *lus = veut;
    return lire_debut(f, veut);
}

/* Le Portail confie les .exe a Wine (comme binfmt_misc sous Linux) :
 *   bonjour.exe un deux  ->  /opt/wine/bin/wine bonjour.exe un deux
 * Le chargeur PE de LexCore reste en secours : si Wine n'est pas installe, ou si
 * l'environnement contient LEXCORE_PORTAIL=natif. */
#define WINE_LANCEUR "/opt/wine/bin/wine"

static int portail_natif_demande(char *const envp[]) {
    static const char cle[] = "LEXCORE_PORTAIL=natif";
    for (int i = 0; envp && envp[i] && i < ARGS_MAX; i++) {
        int k = 0;
        while (cle[k] && envp[i][k] == cle[k]) k++;
        if (!cle[k] && !envp[i][k]) return 1;
    }
    return 0;
}

/* Commence par ce prefixe ("HOME=") ? */
static int commence_par(const char *s, const char *prefixe) {
    while (*prefixe) if (*s++ != *prefixe++) return 0;
    return 1;
}

void processus_entrer_monde_windows(struct processus_info *p, const struct chargement *c) {
    uint32_t k = 0;
    for (; k < ENCLOS_CHEMIN - 1 && c->exe_windows[k]; k++) p->exe_windows[k] = c->exe_windows[k];
    p->exe_windows[k] = 0;
    struct identite *id = &p->id;
    id->uid = id->euid = id->suid = WINE_UID;
    id->gid = id->egid = id->sgid = WINE_GID;
    id->nb_groupes = 0;
    /* Un enclos deja la (pose par un parent) reste tel quel : il ne s'elargit jamais.
     * Verifie avant le chargement (par_wine) ; si malgre tout il ne se construit pas,
     * un enclos qui ne montre rien, plutot qu'un Wine sans enclos. */
    if (!p->enclos.nb && enclos_wine(&p->enclos, c->exe_windows) < 0) {
        p->enclos.nb = 0;
        enclos_ajouter(&p->enclos, "/enclos-vide", 0);
    }
}

/* ---------- wineserver voit le .exe de ses clients ----------
 * Tous les programmes Windows de l'utilisateur wine partagent un wineserver, et c'est
 * lui qui ouvre leurs fichiers. Il nait dans l'enclos du programme qui l'a demarre, et
 * cet enclos ne montre que SON .exe : un 2e programme, lance pendant que le serveur
 * tourne, recevait "fichier introuvable" pour son propre .exe (trouve par l'endurance
 * avec Wine). Le noyau ajoute donc a l'enclos de wineserver, en lecture, le .exe de
 * chaque programme que le Portail lance, et seulement ca.
 * wineserver est reconnu par son fichier, pas par son nom (prctl le change). */
#define WINESERVER "/opt/wine/bin/wineserver"

static int memes(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

static int est_wineserver(const struct processus_info *p) {
    return p->id.euid == WINE_UID && p->enclos.nb && memes(p->exe, WINESERVER);
}

static void montrer_a(struct processus_info *serveur, const char *exe) {
    for (uint32_t k = 0; k < serveur->enclos.nb; k++)
        if (memes(serveur->enclos.e[k].chemin, exe)) return;      /* deja la */
    if (enclos_ajouter(&serveur->enclos, exe, 0) < 0)
        kprintf("Portail : l'enclos de wineserver est plein, il ne verra pas %s\n", exe);
}

static void vers_serveur(uint32_t id, struct processus_info *q, void *exe) {
    (void)id;
    if (est_wineserver(q)) montrer_a(q, exe);
}

static void depuis_client(uint32_t id, struct processus_info *q, void *serveur) {
    (void)id;
    if (q->exe_windows[0] && q->id.euid == WINE_UID) montrer_a(serveur, q->exe_windows);
}

void processus_wine_partager(struct processus_info *p) {
    if (p->exe_windows[0]) tache_pour_chaque_processus(vers_serveur, p->exe_windows);
    if (est_wineserver(p)) tache_pour_chaque_processus(depuis_client, p);
}

static int par_wine(const char *chemin, char *const argv[], char *const envp[], struct chargement *res) {
    char *nouveaux[ARGS_MAX];
    int n = 0;
    nouveaux[n++] = WINE_LANCEUR;
    nouveaux[n++] = (char *)chemin;            /* Wine le voit comme Z:\chemin */
    for (int i = 1; argv && argv[0] && argv[i] && n < ARGS_MAX - 1; i++) nouveaux[n++] = argv[i];
    nouveaux[n] = 0;
    /* Root lance un .exe : Wine tournera sous l'utilisateur wine, chez lui (/home/wine/.wine),
     * jamais en root. Il faut que /home/wine existe et lui appartienne. Un autre utilisateur
     * garde son identite et son propre dossier de Wine. */
    struct fichier_info maison;
    int vers_wine = identite_courante()->euid == 0 && fs_chercher(WINE_MAISON, &maison) == 0 &&
                    maison.dossier && maison.uid == WINE_UID;
    char *env[ARGS_MAX];
    if (vers_wine) {
        int k = 0;
        for (int i = 0; envp && envp[i] && k < ARGS_MAX - 4; i++)
            if (!commence_par(envp[i], "HOME=") && !commence_par(envp[i], "USER=") &&
                !commence_par(envp[i], "LOGNAME=") && !commence_par(envp[i], "WINEPREFIX="))
                env[k++] = envp[i];
        env[k++] = "HOME=" WINE_MAISON;
        env[k++] = "USER=wine";
        env[k++] = "LOGNAME=wine";
        env[k] = 0;
    }
    /* Le vrai chemin du .exe (liens suivis) : la seule chose de son dossier que Wine verra */
    char reel[512];
    if (vers_wine && fs_chemin_reel(chemin, reel, sizeof reel) < 0) return -1;
    if (vers_wine) {
        /* Le chemin entier du .exe doit tenir dans une entree de l'enclos : sinon on refuse,
         * plutot que de le couper (Wine ne trouverait pas son .exe) */
        uint32_t lg = 0;
        while (reel[lg]) lg++;
        if (lg > ENCLOS_CHEMIN - 1) return -10;
        /* et jamais de Wine si son enclos ne se construit pas au complet */
        struct enclos *essai = kmalloc(sizeof *essai);
        if (!essai) return -4;
        int ok = enclos_wine(essai, reel) == 0;
        kfree(essai);
        if (!ok) return -10;
    }
    int r = processus_charger(WINE_LANCEUR, nouveaux, vers_wine ? env : envp, res);
    if (r == 0 && vers_wine) {                 /* l'identite change seulement si le chargement reussit */
        uint32_t i = 0;
        for (; reel[i]; i++) res->exe_windows[i] = reel[i];   /* tient : verifie plus haut */
        res->exe_windows[i] = 0;
        res->vers_wine = 1;
    }
    return r;
}

/* Charge un ELF dans un espace memoire neuf et prepare la pile de demarrage.
 * argv/envp : tableaux de chaines du noyau termines par 0 (envp peut etre 0).
 * Programme "dynamique" (PT_INTERP) : on charge aussi son interpreteur
 * (/lib/ld-linux.so.2), qui demarre le premier et charge libc.so.6 et les autres
 * bibliotheques avec open + mmap, exactement comme sous Linux. */
static int charger(const char *chemin, char *const argv[], char *const envp[], struct chargement *res, int niveau);

/* Un script : sa premiere ligne "#!interpreteur [argument]" dit quel programme le lit.
 * Comme Linux (binfmt_script) : l'interpreteur recoit l'argument (tout le reste de la
 * ligne, en un seul morceau), le chemin du script, puis les arguments du script.
 * L'interpreteur peut etre un script lui aussi, jusqu'a SCRIPT_NIVEAUX. */
#define SCRIPT_NIVEAUX 4
struct script { char ligne[SCRIPT_LIGNE]; char *argv[ARGS_MAX]; };

static int est_blanc(char c) { return c == ' ' || c == '\t'; }

static int par_script(const char *chemin, struct script *s, char *const argv[], char *const envp[],
                      struct chargement *res, int niveau) {
    if (niveau >= SCRIPT_NIVEAUX) return -12;
    char *l = s->ligne;                        /* deja sans "#!", terminee par 0 */
    uint32_t fin = 0;
    while (l[fin]) fin++;
    while (fin && est_blanc(l[fin - 1])) l[--fin] = 0;
    while (est_blanc(*l)) l++;
    if (!*l) return -2;                        /* "#!" sans interpreteur */
    char *interprete = l;
    while (*l && !est_blanc(*l)) l++;
    if (*l) { *l++ = 0; while (est_blanc(*l)) l++; }
    int n = 0;
    s->argv[n++] = interprete;
    if (*l) s->argv[n++] = l;
    s->argv[n++] = (char *)chemin;
    for (int i = 1; argv && argv[0] && argv[i]; i++) {
        if (n >= ARGS_MAX - 1) return -11;     /* trop d'arguments : on refuse, on ne coupe pas */
        s->argv[n++] = argv[i];
    }
    s->argv[n] = 0;
    int r = charger(interprete, s->argv, envp, res, niveau + 1);
    if (r == 0 && res->exe != res->interprete) {   /* le nom doit survivre a s */
        uint32_t i = 0;
        for (; res->exe[i] && i < SCRIPT_LIGNE - 1; i++) res->interprete[i] = res->exe[i];
        res->interprete[i] = 0;
        res->exe = res->interprete;
    }
    return r;
}

int processus_charger(const char *chemin, char *const argv[], char *const envp[],
                      struct chargement *res) {
    return charger(chemin, argv, envp, res, 0);
}

static int charger(const char *chemin, char *const argv[], char *const envp[], struct chargement *res, int niveau) {
    struct fichier_info f;
    res->exe = chemin;
    res->vers_wine = 0;
    int trouve = fs_chercher(chemin, &f);
    if (trouve == -13) return -9;              /* un dossier du chemin ne se laisse pas traverser */
    if (trouve < 0) return -1;
    if (f.dossier) return -8;                  /* un dossier ne se lance pas (EACCES) */
    if (fs_droit(&f, DROIT_LIRE) < 0) return -9;   /* il faut au moins pouvoir le lire */
    if (f.taille > PROGRAMME_MAX) return -7;
    uint32_t taille_image = 0;
    uint8_t *image = lire_tete(&f, &taille_image);
    if (!image) return f.taille ? -4 : -2;

    /* Le Portail : un .exe Windows part vers le monde Windows, par Wine s'il est la */
    if (portail_est_windows(image, taille_image)) {
        if (!portail_pe_valide(image, taille_image)) { kfree(image); return -2; }   /* ni Wine ni nous */
        struct fichier_info w;
        if (!portail_natif_demande(envp) && fs_chercher(WINE_LANCEUR, &w) == 0 && !w.dossier) {
            kfree(image);
            return par_wine(chemin, argv, envp, res);
        }
        int r = portail_charger(chemin, image, taille_image, argv, res);
        kfree(image);
        return r;
    }
    /* Un programme Linux demande le bit x, meme pour root. Un .exe non : comme
     * "wine fichier.exe" sous Linux, le lire suffit (Wine installe les siens en 644,
     * et un .exe venu d'une cle USB n'a pas de bit x). */
    if (fs_droit(&f, DROIT_EXEC) < 0) { kfree(image); return -9; }
    if (taille_image >= 2 && image[0] == '#' && image[1] == '!') {
        struct script *s = kmalloc(sizeof *s);
        if (!s) { kfree(image); return -4; }
        uint32_t n = 0;
        while (n + 2 < taille_image && n < SCRIPT_LIGNE - 1 && image[n + 2] && image[n + 2] != '\n') {
            s->ligne[n] = (char)image[n + 2];
            n++;
        }
        s->ligne[n] = 0;
        kfree(image);
        /* ligne trop longue : l'interpreteur serait peut-etre coupe, on refuse */
        int r = n == SCRIPT_LIGNE - 1 ? -2 : par_script(chemin, s, argv, envp, res, niveau);
        kfree(s);
        return r;
    }
    if (!elf_valide(image, taille_image, 0)) { kfree(image); return -2; }
    struct elf_entete *e = (struct elf_entete *)image;

    /* Programme independant de la position (PIE) : place ou Linux i386 le place */
    uint32_t bas = 0;
    elf_etendue(image, &bas);
    uint32_t decalage = e->type == ELF_DYN ? BASE_PIE - bas : 0;

    /* Interpreteur demande ? */
    char interp[128];
    interp[0] = 0;
    const struct elf_segment *seg = (const struct elf_segment *)(image + e->ph_pos);
    for (int i = 0; i < e->ph_nombre; i++, seg++) {
        if (seg->type != PT_INTERP) continue;
        if (seg->taille_fichier < 2 || seg->taille_fichier > sizeof interp ||
            seg->taille_fichier > f.taille || seg->decalage > f.taille - seg->taille_fichier ||
            fs_lire(&f, seg->decalage, interp, seg->taille_fichier) != (int)seg->taille_fichier) { kfree(image); return -2; }
        interp[seg->taille_fichier - 1] = 0;
    }
    uint8_t *image_interp = 0;
    uint32_t taille_interp = 0;
    struct fichier_info fi;
    if (interp[0]) {
        int la = fs_chercher(interp, &fi) == 0 && !fi.dossier && fi.taille && fi.taille <= PROGRAMME_MAX;
        if (la && fs_droit(&fi, DROIT_EXEC) < 0) { kfree(image); return -9; }
        if (la) image_interp = lire_tete(&fi, &taille_interp);
        if (!image_interp || !elf_valide(image_interp, taille_interp, 1)) {
            kfree(image); kfree(image_interp);
            return -6;
        }
    }

    uint32_t *rep = pages_creer_espace();
    if (!rep) { kfree(image); kfree(image_interp); return -4; }

    struct elf_place prog, ld = { 0, 0, 0 };
    int erreur = elf_placer(rep, &f, image, decalage, &prog);
    uint32_t mmap_bas = MMAP_HAUT, base_interp = 0;
    if (!erreur && image_interp) {
        /* l'interpreteur va tout en haut de la zone mmap, comme sous Linux */
        uint32_t bas_i = 0, etendue = elf_etendue(image_interp, &bas_i);
        base_interp = (MMAP_HAUT - etendue - TAILLE_PAGE) & ~0xFFFu;
        erreur = elf_placer(rep, &fi, image_interp, base_interp - bas_i, &ld);
        mmap_bas = base_interp;
    }
    uint32_t adresse_phdr = prog.phdr, fin_programme = prog.fin;
    if (!erreur && processus_preparer_pages(rep, PILE_HAUT - PILE_PAGES * TAILLE_PAGE, PILE_HAUT) < 0)
        erreur = -4;

    /* Pile de demarrage Linux, du haut vers le bas :
     *   16 octets aleatoires, chaines d'argv et d'envp, puis
     *   argc, argv[0..n-1], NULL, envp[0..m-1], NULL, paires auxv, AT_NULL */
    uint32_t esp = 0;
    if (!erreur) {
        uint32_t alea[4] = { aleatoire(), aleatoire(), aleatoire(), aleatoire() };
        uint32_t haut = PILE_HAUT - 16;
        ecrire_dans(rep, haut, alea, sizeof alea);
        uint32_t adr_alea = haut;

        uint32_t nb_arg = 0, nb_env = 0;
        while (argv && argv[nb_arg] && nb_arg < ARGS_MAX) nb_arg++;
        while (envp && envp[nb_env] && nb_env < ARGS_MAX) nb_env++;

        /* Comme Linux, les chaines montent : argv[0] < argv[1] < ... < envp < chemin.
         * wine-preloader calcule argv[1] - argv[0] pour decaler les arguments. */
        uint32_t ptr_arg[ARGS_MAX], ptr_env[ARGS_MAX];
        uint32_t lg_chemin = 0; while (chemin[lg_chemin]) lg_chemin++;
        uint32_t total = lg_chemin + 1;
        for (uint32_t i = 0; i < nb_arg; i++) { uint32_t n = 0; while (argv[i][n]) n++; total += n + 1; }
        for (uint32_t i = 0; i < nb_env; i++) { uint32_t n = 0; while (envp[i][n]) n++; total += n + 1; }
        haut -= total;
        uint32_t ici = haut;
        for (uint32_t i = 0; i < nb_arg; i++) {
            uint32_t n = 0; while (argv[i][n]) n++;
            ecrire_dans(rep, ici, argv[i], n + 1); ptr_arg[i] = ici; ici += n + 1;
        }
        for (uint32_t i = 0; i < nb_env; i++) {
            uint32_t n = 0; while (envp[i][n]) n++;
            ecrire_dans(rep, ici, envp[i], n + 1); ptr_env[i] = ici; ici += n + 1;
        }
        ecrire_dans(rep, ici, chemin, lg_chemin + 1);
        uint32_t adr_chemin = ici;

        uint32_t auxv[] = {
            AT_PHDR,   adresse_phdr,
            AT_PHENT,  sizeof(struct elf_segment),
            AT_PHNUM,  e->ph_nombre,
            AT_PAGESZ, TAILLE_PAGE,
            AT_ENTRY,  prog.entree,
            AT_BASE,   base_interp,
            AT_UID, 0, AT_EUID, 0, AT_GID, 0, AT_EGID, 0,
            AT_HWCAP,  0,
            AT_CLKTCK, 100,
            AT_SECURE, 0,
            AT_RANDOM, adr_alea,
            AT_EXECFN, adr_chemin,
            AT_NULL,   0
        };
        uint32_t mots = 1 + nb_arg + 1 + nb_env + 1;
        esp = (haut - sizeof auxv - mots * 4) & ~0xFu;   /* alignee sur 16 octets */
        uint32_t pos = esp;
        ecrire_dans(rep, pos, &nb_arg, 4); pos += 4;
        ecrire_dans(rep, pos, ptr_arg, nb_arg * 4); pos += nb_arg * 4;
        uint32_t zero = 0;
        ecrire_dans(rep, pos, &zero, 4); pos += 4;
        ecrire_dans(rep, pos, ptr_env, nb_env * 4); pos += nb_env * 4;
        ecrire_dans(rep, pos, &zero, 4); pos += 4;
        ecrire_dans(rep, pos, auxv, sizeof auxv);
    }

    res->entree = image_interp ? ld.entree : prog.entree;
    res->mmap_bas = mmap_bas;
    kfree(image);
    kfree(image_interp);
    if (erreur) { pages_detruire_espace(rep); return erreur; }

    res->repertoire = rep;
    res->monde = MONDE_LINUX;
    res->ligne_commande = 0;
    res->pile = esp;
    res->brk = (fin_programme + TAILLE_PAGE - 1) & ~(TAILLE_PAGE - 1);
    return 0;
}

void processus_reinitialiser_memoire(struct processus_info *proc, const struct chargement *c) {
    proc->brk_debut = proc->brk_actuel = c->brk;
    proc->mmap_bas = c->mmap_bas ? c->mmap_bas : MMAP_HAUT;
    proc->nb_cartes = 0;
}

/* Quel fichier est mappe a cette adresse ? (la carte la plus recente gagne) */
const struct carte *processus_carte(const struct processus_info *p, uint32_t adresse) {
    uint32_t n = p->nb_cartes < CARTES_MAX ? p->nb_cartes : CARTES_MAX;
    for (uint32_t i = 0; i < n; i++) {
        const struct carte *c = &p->cartes[(p->nb_cartes - 1 - i) % CARTES_MAX];
        if (adresse >= c->debut && adresse < c->fin) return c;
    }
    return 0;
}

int portail_mode_natif;                        /* commande "portail natif" du shell */

int processus_lancer(const char *chemin, char *const argv[]) {
    char *argv_defaut[] = { (char *)chemin, 0 };
    char *envp[] = { "PATH=/bin", "HOME=/root", "TERM=linux", "LANG=fr_CA.UTF-8",
                     portail_mode_natif ? "LEXCORE_PORTAIL=natif" : 0, 0 };   /* herite par les enfants */
    struct chargement c;
    int e = processus_charger(chemin, argv && argv[0] ? argv : argv_defaut, envp, &c);
    if (e < 0) return e;

    struct processus_info *proc = kmalloc(sizeof *proc);
    if (!proc) { pages_detruire_espace(c.repertoire); return -4; }
    uint8_t *z = (uint8_t *)proc;
    for (uint32_t i = 0; i < sizeof *proc; i++) z[i] = 0;
    struct objet *console = objet_nouveau(OBJ_CONSOLE, 2);   /* 0, 1, 2 = la console */
    if (!console) { pages_detruire_espace(c.repertoire); kfree(proc); return -4; }
    for (int i = 0; i < 3; i++) proc->fds[i] = i ? objet_prendre(console) : console;
    proc->cwd[0] = '/';
    proc->masque_creation = 022;
    processus_limites_defaut(proc);
    for (int i = 0; i < 255 && c.exe[i]; i++) proc->exe[i] = c.exe[i];
    if (c.vers_wine) processus_entrer_monde_windows(proc, &c);
    processus_wine_partager(proc);
    processus_reinitialiser_memoire(proc, &c);
    proc->monde = c.monde;
    proc->ligne_commande = c.ligne_commande;

    proc->pgid = proc->sid = tache_prochain_id();     /* chef de son groupe et de sa session */
    int id = tache_creer_utilisateur(chemin, c.repertoire, c.entree, c.pile, proc);
    if (id < 0) { pages_detruire_espace(c.repertoire); descripteurs_fermer(proc, 0); kfree(proc); return -4; }
    return id;
}

const char *processus_erreur(int code) {
    switch (code) {
    case -1: return "fichier introuvable";
    case -2: return "format inconnu (ni ELF i386, ni .exe Windows 32 bits)";
    case -3: return "adresses interdites dans le programme";
    case -4: return "plus assez de memoire";
    case -5: return "fonction Windows pas encore recreee par LexCore";
    case -6: return "interpreteur (ld-linux.so.2) introuvable ou invalide";
    case -7: return "programme trop gros (64 Mo au plus)";
    case -8: return "c'est un dossier";
    case -9: return "permission refusee (il faut le droit d'execution, x)";
    case -10: return "chemin du .exe trop long pour l'enclos de Wine (127 caracteres au plus)";
    default: return "erreur inconnue";
    }
}

void processus_limites_defaut(struct processus_info *p) {
    for (int i = 0; i < LIMITES; i++) p->limites[i].douce = p->limites[i].dure = LIMITE_INFINIE;
    p->limites[RLIMIT_STACK].douce = p->limites[RLIMIT_STACK].dure = 256 * 1024;   /* la vraie pile */
    p->limites[RLIMIT_CORE].douce = p->limites[RLIMIT_CORE].dure = 0;              /* pas de core dump */
    p->limites[RLIMIT_NOFILE].douce = p->limites[RLIMIT_NOFILE].dure = FD_MAX;
    p->limites[RLIMIT_MEMLOCK].douce = p->limites[RLIMIT_MEMLOCK].dure = 64 * 1024;
    p->limites[13].douce = p->limites[13].dure = 0;                                /* NICE */
    p->limites[14].douce = p->limites[14].dure = 0;                                /* RTPRIO */
    p->tics_cpu = 0;
}
