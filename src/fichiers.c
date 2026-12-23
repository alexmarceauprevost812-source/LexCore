/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - systeme de fichiers ext2 (lecture et ecriture)
 * Superbloc -> descripteurs de groupes -> table des inodes -> blocs de donnees.
 * Gere les blocs directs, simple et double indirection (fichiers jusqu'a ~64 Mo en blocs de 1 Ko). */
#include "fichiers.h"
#include "partage.h"
#include "disque.h"
#include "memoire.h"
#include "temps.h"
#include "io.h"
#include "identite.h"
#include "enclos.h"
#include "console.h"

#define EXT2_MAGIE      0xEF53
#define INODE_RACINE    2
#define MODE_TYPE       0xF000
#define MODE_DOSSIER    0x4000
#define MODE_LIEN       0xA000
#define TYPE_FICHIER    1
#define TYPE_DOSSIER    2
#define TYPE_LIEN       7
#define TYPE_PRISE      6
#define MODE_PRISE      0xC000
enum { E_FAULT = 14, E_PERM = 1, E_ACCES = 13, E_IO = 5, E_NOENT = 2, E_EXIST = 17, E_NOTDIR = 20, E_ISDIR = 21, E_INVAL = 22,
       E_NOSPC = 28, E_ROFS = 30, E_NAMETOOLONG = 36, E_NOTEMPTY = 39, E_BUSY = 16, E_LOOP = 40 };

struct superbloc {
    uint32_t inodes_total, blocs_total, blocs_reserves, blocs_libres, inodes_libres;
    uint32_t premier_bloc_donnees, log_taille_bloc, log_taille_fragment;
    uint32_t blocs_par_groupe, fragments_par_groupe, inodes_par_groupe;
    uint32_t montage, ecriture;
    uint16_t nb_montages, max_montages, magie, etat, erreurs, revision_mineure;
    uint32_t dernier_controle, intervalle_controle, os_createur, revision;
    uint16_t uid_reserve, gid_reserve;
    uint32_t premier_inode;
    uint16_t taille_inode;
} __attribute__((packed));

struct groupe {
    uint32_t carte_blocs, carte_inodes, table_inodes;
    uint16_t blocs_libres, inodes_libres, dossiers;
    uint8_t  reserve[14];
} __attribute__((packed));

struct inode {
    uint16_t mode, uid;
    uint32_t taille, acces, creation, modification, suppression;
    uint16_t gid, liens;
    uint32_t secteurs, drapeaux, os1;
    uint32_t blocs[15];
};                              /* champs deja alignes : pas besoin de "packed" */

struct entree_dossier {
    uint32_t inode;
    uint16_t longueur;
    uint8_t  longueur_nom, type;
    char     nom[];
} __attribute__((packed));

static struct superbloc sb;
static uint32_t taille_bloc, nb_groupes, taille_inode;
static struct groupe *groupes;
static int monte;
static int lecture_seule;                 /* apres une erreur d'ecriture du disque (voir passer_lecture_seule) */

/* ---------- Cache des blocs ----------
 * Les derniers blocs lus restent en memoire (comme le "page cache" de Linux) :
 * relancer un programme ou relire une table d'indirection ne touche plus le disque.
 * Les ecritures vont toujours tout de suite sur le disque (cache "write-through").
 * 16 Mo : les DLL de Wine (160 Mo en tout) sont relues souvent. */
#define CACHE_MAX 16384

struct case_cache { uint32_t bloc; int valide; };
static struct case_cache cache[CACHE_MAX];
static uint32_t cache_blocs = CACHE_MAX;
static uint8_t *cache_donnees;

static void cache_copier(void *dest, const void *src) {
    uint32_t *d = dest; const uint32_t *s = src;
    for (uint32_t i = 0; i < taille_bloc / 4; i++) d[i] = s[i];
}

static void cache_ranger(uint32_t bloc, const void *donnees) {
    if (!cache_donnees) return;
    uint32_t i = bloc % cache_blocs;
    uint32_t f = irq_couper();
    cache_copier(cache_donnees + i * taille_bloc, donnees);
    cache[i].bloc = bloc;
    cache[i].valide = 1;
    irq_restaurer(f);
}

static void cache_oublier(uint32_t bloc) {
    uint32_t i = bloc % cache_blocs;
    if (cache[i].bloc == bloc) cache[i].valide = 0;
}

static void fs_cache_vider_seul(void) {
    uint32_t f = irq_couper();
    for (uint32_t i = 0; i < CACHE_MAX; i++) cache[i].valide = 0;
    irq_restaurer(f);
}

/* Lecture en avance : quand un bloc manque, ses voisins suivants viennent avec lui,
 * en une seule commande (les fichiers sont presque toujours en blocs qui se suivent).
 * Seulement en DMA : en PIO, chaque octet de plus coute du temps au processeur. */
#define AVANCE_OCTETS (64 * 1024)
static uint8_t *avance;
static uint32_t avance_blocs = 1;

static int lire_bloc(uint32_t bloc, void *tampon) {
    if (cache_donnees) {
        uint32_t i = bloc % cache_blocs;
        uint32_t f = irq_couper();
        if (cache[i].valide && cache[i].bloc == bloc) {
            cache_copier(tampon, cache_donnees + i * taille_bloc);
            irq_restaurer(f);
            return 0;
        }
        irq_restaurer(f);
    }
    uint32_t spb = taille_bloc / TAILLE_SECTEUR;
    uint32_t n = avance_blocs;
    if (n > 1 && avance && cache_donnees && bloc < sb.blocs_total) {
        if (n > sb.blocs_total - bloc) n = sb.blocs_total - bloc;
        uint32_t f = irq_couper();             /* le tampon d'avance est a tout le monde */
        int r = disque_lire(bloc * spb, n * spb, avance);
        if (r == 0) {
            for (uint32_t k = 0; k < n; k++) cache_ranger(bloc + k, avance + k * taille_bloc);
            cache_copier(tampon, avance);
        }
        irq_restaurer(f);
        return r < 0 ? -1 : 0;
    }
    if (disque_lire(bloc * spb, spb, tampon) < 0) return -1;
    cache_ranger(bloc, tampon);
    return 0;
}

static int fs_monter_seul(void) {
    uint8_t tampon[1024];
    if (disque_lire(2, 2, tampon) < 0) return -1;              /* superbloc : octet 1024 */
    sb = *(struct superbloc *)tampon;
    if (sb.magie != EXT2_MAGIE) return -1;

    taille_bloc  = 1024u << sb.log_taille_bloc;
    taille_inode = sb.revision >= 1 ? sb.taille_inode : 128;
    nb_groupes   = (sb.blocs_total - sb.premier_bloc_donnees + sb.blocs_par_groupe - 1) / sb.blocs_par_groupe;

    uint32_t octets = nb_groupes * sizeof(struct groupe);
    uint32_t nb_blocs = (octets + taille_bloc - 1) / taille_bloc;
    uint8_t *table = kmalloc(nb_blocs * taille_bloc);
    if (!table) return -1;
    for (uint32_t i = 0; i < nb_blocs; i++)
        if (lire_bloc(sb.premier_bloc_donnees + 1 + i, table + i * taille_bloc) < 0) { kfree(table); return -1; }
    groupes = (struct groupe *)table;
    /* sans cache, on lit le disque a chaque fois ; si la memoire manque, un cache plus petit */
    for (cache_blocs = CACHE_MAX; cache_blocs >= 256 && !cache_donnees; cache_blocs /= 4)
        cache_donnees = kmalloc(cache_blocs * taille_bloc);
    if (cache_donnees) cache_blocs *= 4;               /* la boucle a divise une fois de trop */
    if (disque_rapide() && taille_bloc < AVANCE_OCTETS && (avance = kmalloc(AVANCE_OCTETS)))
        avance_blocs = AVANCE_OCTETS / taille_bloc;
    monte = 1;
    return 0;
}

static int lire_inode(uint32_t numero, struct inode *ino) {
    uint32_t g = (numero - 1) / sb.inodes_par_groupe;
    uint32_t idx = (numero - 1) % sb.inodes_par_groupe;
    if (g >= nb_groupes) return -1;
    uint32_t pos = idx * taille_inode;
    uint8_t *b = kmalloc(taille_bloc);
    if (!b) return -1;
    int r = lire_bloc(groupes[g].table_inodes + pos / taille_bloc, b);
    if (r == 0) *ino = *(struct inode *)(b + pos % taille_bloc);
    kfree(b);
    return r;
}

/* Numero du n-ieme bloc de donnees d'un fichier (0 = trou ou erreur) */
static uint32_t bloc_du_fichier(const struct inode *ino, uint32_t n) {
    uint32_t par_bloc = taille_bloc / 4;
    if (n < 12) return ino->blocs[n];
    n -= 12;

    uint32_t *t = kmalloc(taille_bloc);
    if (!t) return 0;
    uint32_t res = 0;
    if (n < par_bloc) {
        if (ino->blocs[12] && lire_bloc(ino->blocs[12], t) == 0) res = t[n];
    } else if ((n -= par_bloc) < par_bloc * par_bloc) {
        if (ino->blocs[13] && lire_bloc(ino->blocs[13], t) == 0) {
            uint32_t niveau1 = t[n / par_bloc];
            if (niveau1 && lire_bloc(niveau1, t) == 0) res = t[n % par_bloc];
        }
    }
    kfree(t);
    return res;
}

static int lire_contenu(const struct inode *ino, uint32_t decalage, void *tampon, uint32_t taille) {
    if (decalage >= ino->taille) return 0;
    if (taille > ino->taille - decalage) taille = ino->taille - decalage;
    uint8_t *bloc = kmalloc(taille_bloc), *dest = tampon;
    if (!bloc) return -1;
    uint32_t lu = 0;
    while (lu < taille) {
        uint32_t pos = decalage + lu;
        uint32_t numero = bloc_du_fichier(ino, pos / taille_bloc);
        uint32_t dans = pos % taille_bloc, morceau = taille_bloc - dans;
        if (morceau > taille - lu) morceau = taille - lu;
        if (numero == 0) {
            for (uint32_t i = 0; i < morceau; i++) bloc[dans + i] = 0;   /* trou */
        } else if (lire_bloc(numero, bloc) < 0) { kfree(bloc); return lu ? (int)lu : -1; }
        /* Le tampon peut etre celui d'un programme : pendant que nous attendions le disque, un
         * autre de ses threads a pu le retirer (munmap). copie_sure ne plante pas, elle refuse. */
        if (copie_sure(dest + lu, bloc + dans, morceau) < 0) { kfree(bloc); return lu ? (int)lu : -1; }
        lu += morceau;
    }
    kfree(bloc);
    return (int)lu;
}

/* Parcourt un dossier ; s'arrete si le rappel renvoie 1 */
typedef int (*visiteur)(struct entree_dossier *e, void *ctx);

static int parcourir(const struct inode *dossier, visiteur v, void *ctx) {
    uint8_t *bloc = kmalloc(taille_bloc);
    if (!bloc) return -1;
    for (uint32_t pos = 0; pos < dossier->taille; pos += taille_bloc) {
        if (lire_contenu(dossier, pos, bloc, taille_bloc) <= 0) break;
        for (uint32_t i = 0; i < taille_bloc; ) {
            struct entree_dossier *e = (struct entree_dossier *)(bloc + i);
            if (e->longueur < 8) break;
            if (e->inode && v(e, ctx)) { kfree(bloc); return 1; }
            i += e->longueur;
        }
    }
    kfree(bloc);
    return 0;
}

struct recherche { const char *nom; uint32_t longueur, trouve; };

static int comparer(struct entree_dossier *e, void *ctx) {
    struct recherche *r = ctx;
    if (e->longueur_nom != r->longueur) return 0;
    for (uint32_t i = 0; i < r->longueur; i++) if (e->nom[i] != r->nom[i]) return 0;
    r->trouve = e->inode;
    return 1;
}

static void remplir_info(uint32_t numero, const struct inode *ino, struct fichier_info *info) {
    info->inode = numero;
    info->taille = ino->taille;
    info->dossier = (ino->mode & MODE_TYPE) == MODE_DOSSIER;
    info->modification = ino->modification;
    info->permissions = ino->mode & 07777;
    info->lien = (ino->mode & MODE_TYPE) == MODE_LIEN;
    info->prise = (ino->mode & MODE_TYPE) == MODE_PRISE;
    info->liens = ino->liens;
    info->uid = ino->uid;
    info->gid = ino->gid;
}

/* ---------- Droits (comme Linux : proprietaire, groupe, autres) ---------- */
static int droit(uint16_t mode, uint32_t uid, uint32_t gid, int voulu) {
    const struct identite *i = identite_courante();
    if (i->euid == 0) {                        /* root : tout, sauf executer un fichier sans aucun x */
        if (!(voulu & DROIT_EXEC) || (mode & MODE_TYPE) == MODE_DOSSIER || (mode & 0111)) return 0;
        return -E_ACCES;
    }
    uint32_t bits = i->euid == uid ? (mode >> 6) & 7u : identite_membre(i, gid) ? (mode >> 3) & 7u : mode & 7u;
    return ((int)bits & voulu) == voulu ? 0 : -E_ACCES;
}

int fs_droit(const struct fichier_info *f, int voulu) {
    if ((voulu & DROIT_ECRIRE) && (f->ferme || f->passage)) return -E_ACCES;   /* l'enclos : lecture seule */
    uint16_t type = f->dossier ? MODE_DOSSIER : f->lien ? MODE_LIEN : f->prise ? MODE_PRISE : 0x8000;
    return droit((uint16_t)(type | f->permissions), f->uid, f->gid, voulu);
}

/* Effacer dans un dossier "collant" (/tmp, bit 01000) : seulement son fichier, ou dans son dossier */
static int collant_permis(const struct fichier_info *dossier, const struct fichier_info *f) {
    const struct identite *i = identite_courante();
    return !(dossier->permissions & 01000) || i->euid == 0 || i->euid == f->uid || i->euid == dossier->uid;
}

/* Le texte d'un lien : dans l'inode s'il est court (lien « rapide », moins de 60 octets),
 * sinon dans son premier bloc de donnees. */
static int lire_lien(const struct inode *ino, char *cible, uint32_t taille) {
    uint32_t n = ino->taille;
    if (n >= taille) return -E_NAMETOOLONG;
    if (ino->secteurs == 0 && n < 60) {
        const char *t = (const char *)ino->blocs;
        for (uint32_t i = 0; i < n; i++) cible[i] = t[i];
    } else if (lire_contenu(ino, 0, cible, n) < 0) {
        return -E_IO;
    }
    cible[n] = 0;
    return (int)n;
}

/* Suit le chemin depuis la racine. Un lien rencontre en route (ou au bout, si suivre)
 * est remplace par son texte et on recommence : au plus 40 sauts, comme Linux. */
#define CHEMIN_MAX 512
/* reel (si non nul, CHEMIN_MAX octets) recoit le vrai chemin : liens suivis, "." et ".." enleves */
static int resoudre_reel(const char *depart, int suivre, struct fichier_info *info, char *reel) {
    if (!monte) return -1;
    char *zones = kmalloc(3 * CHEMIN_MAX);
    if (!zones) return -1;
    char *chemins[2] = { zones, zones + CHEMIN_MAX }, *dossier = zones + 2 * CHEMIN_MAX;
    int cote = 0, sauts = 0, res = -1;
    uint32_t k = 0;
    for (; depart[k] && k < CHEMIN_MAX - 1; k++) chemins[0][k] = depart[k];
    chemins[0][k] = 0;
    for (;;) {
        const char *chemin = chemins[cote];
        uint32_t numero = INODE_RACINE, lg_dossier = 0;
        struct inode ino;
        int recommencer = 0, trop_long = 0;
        dossier[0] = 0;
        if (lire_inode(numero, &ino) < 0) goto fin;
        while (*chemin) {
            while (*chemin == '/') chemin++;
            if (!*chemin) break;
            const char *debut = chemin;
            while (*chemin && *chemin != '/') chemin++;
            uint32_t longueur = (uint32_t)(chemin - debut);
            if ((ino.mode & MODE_TYPE) != MODE_DOSSIER) goto fin;
            if (droit(ino.mode, ino.uid, ino.gid, DROIT_EXEC) < 0) { res = -E_ACCES; goto fin; }   /* traverser */
            struct recherche r = { debut, longueur, 0 };
            if (parcourir(&ino, comparer, &r) != 1) goto fin;
            struct inode suivant;
            if (lire_inode(r.trouve, &suivant) < 0) goto fin;
            const char *reste = chemin;
            while (*reste == '/') reste++;
            if ((suivant.mode & MODE_TYPE) == MODE_LIEN && (*reste || suivre)) {
                if (++sauts > 40) { res = -E_LOOP; goto fin; }
                char *neuf = chemins[cote ^ 1];
                uint32_t n = 0;
                char cible[256];
                if (lire_lien(&suivant, cible, sizeof cible) < 0) goto fin;
                if (cible[0] != '/') {                     /* relatif au dossier du lien */
                    for (uint32_t i = 0; i < lg_dossier && n < CHEMIN_MAX - 2; i++) neuf[n++] = dossier[i];
                    neuf[n++] = '/';
                }
                for (uint32_t i = 0; cible[i] && n < CHEMIN_MAX - 2; i++) neuf[n++] = cible[i];
                if (*reste) {
                    neuf[n++] = '/';
                    for (uint32_t i = 0; reste[i] && n < CHEMIN_MAX - 1; i++) neuf[n++] = reste[i];
                }
                neuf[n] = 0;
                cote ^= 1;
                recommencer = 1;
                break;
            }
            /* Le vrai chemin deja parcouru (pour les liens relatifs et pour l'enclos) :
             * "." ne change rien, ".." remonte d'un dossier (a la racine, on y reste) */
            if (longueur == 1 && debut[0] == '.') {
            } else if (longueur == 2 && debut[0] == '.' && debut[1] == '.') {
                while (lg_dossier > 0 && dossier[lg_dossier - 1] != '/') lg_dossier--;
                if (lg_dossier > 0) lg_dossier--;
                dossier[lg_dossier] = 0;
            } else if (lg_dossier + longueur + 2 < CHEMIN_MAX) {
                dossier[lg_dossier++] = '/';
                for (uint32_t i = 0; i < longueur; i++) dossier[lg_dossier++] = debut[i];
                dossier[lg_dossier] = 0;
            } else {
                trop_long = 1;
            }
            numero = r.trouve;
            ino = suivant;
        }
        if (!recommencer) {
            /* L'enclos juge le vrai chemin final : hors de la liste, il n'existe pas */
            int vu = trop_long ? (enclos_courant() ? ENCLOS_INVISIBLE : ENCLOS_ECRITURE)
                               : enclos_juger(enclos_courant(), dossier);
            if (vu == ENCLOS_INVISIBLE) { res = -E_NOENT; goto fin; }
            remplir_info(numero, &ino, info);
            info->ferme = vu == ENCLOS_LECTURE;
            info->passage = vu == ENCLOS_PASSAGE;
            if (reel) {
                uint32_t i = 0;
                if (!dossier[0]) reel[i++] = '/';
                for (uint32_t j = 0; dossier[j] && i < CHEMIN_MAX - 1; j++) reel[i++] = dossier[j];
                reel[i] = 0;
            }
            res = 0;
            goto fin;
        }
    }
fin:
    kfree(zones);
    return res;
}

static int resoudre(const char *depart, int suivre, struct fichier_info *info) {
    return resoudre_reel(depart, suivre, info, 0);
}

static int fs_chemin_reel_seul(const char *chemin, char *reel, uint32_t taille) {
    if (taille < CHEMIN_MAX) return -E_INVAL;
    struct fichier_info f;
    int r = resoudre_reel(chemin, 1, &f, reel);
    return r == -E_ACCES ? r : r < 0 ? -1 : 0;
}

/* Dans un dossier "passage" de l'enclos, seuls les noms qui menent a une entree se voient */
static int fs_enclos_montre_seul(const char *dossier_reel, const char *nom) {
    const struct enclos *e = enclos_courant();
    if (!e) return 1;
    if (nom[0] == '.' && (!nom[1] || (nom[1] == '.' && !nom[2]))) return 1;   /* "." et ".." */
    char chemin[ENCLOS_CHEMIN + 260];
    uint32_t n = 0;
    for (uint32_t i = 0; dossier_reel[i] && n < ENCLOS_CHEMIN; i++) chemin[n++] = dossier_reel[i];
    if (n == 1 && chemin[0] == '/') n = 0;
    chemin[n++] = '/';
    for (uint32_t i = 0; nom[i] && n < sizeof chemin - 1; i++) chemin[n++] = nom[i];
    chemin[n] = 0;
    return enclos_juger(e, chemin) != ENCLOS_INVISIBLE;
}

/* -1 : introuvable ; -13 (EACCES) : un dossier du chemin ne se laisse pas traverser */
static int resultat(int r) { return r == -E_ACCES ? -E_ACCES : r < 0 ? -1 : 0; }
static int fs_chercher_seul(const char *chemin, struct fichier_info *info)      { return resultat(resoudre(chemin, 1, info)); }
static int fs_chercher_lien_seul(const char *chemin, struct fichier_info *info) { return resultat(resoudre(chemin, 0, info)); }

static int fs_lien_lire_seul(const struct fichier_info *f, char *cible, uint32_t taille) {
    struct inode ino;
    if (!monte || lire_inode(f->inode, &ino) < 0) return -E_IO;
    if ((ino.mode & MODE_TYPE) != MODE_LIEN) return -E_INVAL;
    return lire_lien(&ino, cible, taille);
}

static int fs_lire_seul(const struct fichier_info *f, uint32_t decalage, void *tampon, uint32_t taille) {
    struct inode ino;
    if (!monte || lire_inode(f->inode, &ino) < 0) return -1;
    return lire_contenu(&ino, decalage, tampon, taille);
}

struct liste { rappel_lister rappel; void *ctx; };

static int lister_entree(struct entree_dossier *e, void *ctx) {
    struct liste *l = ctx;
    char nom[256];
    for (int i = 0; i < e->longueur_nom; i++) nom[i] = e->nom[i];
    nom[e->longueur_nom] = 0;
    struct inode ino;
    struct fichier_info info = { e->inode, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    if (lire_inode(e->inode, &ino) == 0) remplir_info(e->inode, &ino, &info);
    l->rappel(nom, &info, l->ctx);
    return 0;
}

static int fs_lister_seul(const char *chemin, rappel_lister rappel, void *contexte) {
    struct fichier_info d;
    struct inode ino;
    if (fs_chercher(chemin, &d) < 0 || !d.dossier) return -1;
    if (lire_inode(d.inode, &ino) < 0) return -1;
    struct liste l = { rappel, contexte };
    return parcourir(&ino, lister_entree, &l) < 0 ? -1 : 0;
}

uint32_t fs_taille_bloc(void)  { return taille_bloc; }
uint32_t fs_blocs_total(void)  { return sb.blocs_total; }
uint32_t fs_blocs_libres(void) { return sb.blocs_libres; }

/* =====================================================================
 *  Ecriture ext2
 *  Toute modification suit le meme chemin : on lit le bloc, on le change,
 *  on le reecrit. Les compteurs (superbloc, groupes) sont reecrits a la
 *  fin de chaque operation publique (ecrire_meta).
 * ===================================================================== */

#define FL_INDEX        0x1000          /* repertoire indexe (htree) */
#define ALIGNER4(n)     (((n) + 3u) & ~3u)

static int meta_sale;

static void retenus_oublier(uint32_t bloc);
static void passer_lecture_seule(void);

static int ecrire_bloc(uint32_t bloc, const void *tampon) {
    retenus_oublier(bloc);                     /* une copie retenue serait maintenant vieille */
    if (lecture_seule) return -1;
    uint32_t spb = taille_bloc / TAILLE_SECTEUR;
    if (disque_ecrire(bloc * spb, spb, tampon) < 0) { cache_oublier(bloc); passer_lecture_seule(); return -1; }
    cache_ranger(bloc, tampon);
    return 0;
}

/* n blocs qui se suivent sur le disque, en une seule commande */
static int ecrire_lot(uint32_t premier, uint32_t n, const uint8_t *donnees) {
    if (lecture_seule) return -1;
    uint32_t spb = taille_bloc / TAILLE_SECTEUR;
    int r = disque_ecrire(premier * spb, n * spb, donnees);
    for (uint32_t k = 0; k < n; k++) {
        if (r < 0) cache_oublier(premier + k);
        else cache_ranger(premier + k, donnees + k * taille_bloc);
    }
    if (r < 0) passer_lecture_seule();
    return r < 0 ? -1 : 0;
}

static int ecrire_inode(uint32_t numero, const struct inode *ino) {
    uint32_t g = (numero - 1) / sb.inodes_par_groupe;
    uint32_t pos = ((numero - 1) % sb.inodes_par_groupe) * taille_inode;
    uint8_t *b = kmalloc(taille_bloc);
    if (!b) return -E_IO;
    uint32_t bloc = groupes[g].table_inodes + pos / taille_bloc;
    int r = lire_bloc(bloc, b);
    if (r == 0) {
        *(struct inode *)(b + pos % taille_bloc) = *ino;    /* le reste de l'inode est garde */
        r = ecrire_bloc(bloc, b);
    }
    kfree(b);
    return r < 0 ? -E_IO : 0;
}

static int retenus_vider(void);

static int ecrire_meta(void) {
    if (retenus_vider() < 0) return -E_IO;
    if (!meta_sale) return 0;
    if (lecture_seule) return -E_IO;
    uint8_t tampon[1024];
    if (disque_lire(2, 2, tampon) < 0) return -E_IO;
    *(struct superbloc *)tampon = sb;
    if (disque_ecrire(2, 2, tampon) < 0) { passer_lecture_seule(); return -E_IO; }
    cache_oublier(1024 / taille_bloc);                    /* le bloc du superbloc */
    uint32_t nb_blocs = (nb_groupes * sizeof(struct groupe) + taille_bloc - 1) / taille_bloc;
    for (uint32_t i = 0; i < nb_blocs; i++)
        if (ecrire_bloc(sb.premier_bloc_donnees + 1 + i, (uint8_t *)groupes + i * taille_bloc) < 0) return -E_IO;
    meta_sale = 0;
    return 0;
}

/* Blocs retenus : les blocs de gestion qu'une operation change souvent (les cartes
 * des blocs et des inodes, les tables d'indirection d'un gros fichier) restent en
 * memoire pendant l'operation : ecrire 1000 blocs ne les reecrit plus 1000 fois.
 * Ils partent sur le disque a la fin de chaque operation (ecrire_meta, avec le
 * superbloc et les groupes), ou quand une place est reprise. Chaque changement va
 * aussi dans le cache : qui relit le bloc voit la bonne version. */
#define RETENUS 4
static struct { uint32_t bloc, age; int valide, sale; uint8_t *d; } retenus[RETENUS];
static uint32_t retenus_age;

/* Ecrit le bloc retenu k s'il a change ; il n'est plus retenu ensuite */
static int retenu_ecrire(int k) {
    int sale = retenus[k].sale;
    retenus[k].valide = retenus[k].sale = 0;
    if (!sale) return 0;
    return ecrire_bloc(retenus[k].bloc, retenus[k].d) < 0 ? -1 : 0;
}

/* ---------- Apres une erreur d'ecriture : lecture seule ----------
 * Si le disque refuse une ecriture (commande annulee, secteur abime), une operation
 * est restee a moitie faite : une carte dit "pris" et l'inode ne le sait pas, ou
 * l'inverse. Continuer a ecrire par-dessus pourrait tout meler. Comme Linux
 * (errors=remount-ro), ext2 arrete d'ecrire : tout ce qui modifie le disque rend
 * EROFS, la lecture continue. Ce qui n'etait qu'en memoire (blocs retenus, cache,
 * compteurs) est oublie et relu du disque : on voit ce qui y est vraiment. L'erreur
 * est notee dans le superbloc (etat "avec erreurs") : e2fsck verifiera tout. Seul un
 * redemarrage rend l'ecriture. */
#define ETAT_ERREURS 2

static void passer_lecture_seule(void) {
    if (lecture_seule) return;
    lecture_seule = 1;
    kprintf("ext2 : le disque a refuse une ecriture ; ext2 passe en lecture seule pour ne pas l'abimer\n");
    for (int k = 0; k < RETENUS; k++) retenus[k].valide = retenus[k].sale = 0;
    fs_cache_vider_seul();
    meta_sale = 0;
    uint8_t tampon[1024];
    if (disque_lire(2, 2, tampon) < 0) return;
    struct superbloc *s = (struct superbloc *)tampon;
    /* un disque malade peut rendre n'importe quoi : ne pas le croire, et surtout ne pas le reecrire */
    if (s->magie != EXT2_MAGIE || s->blocs_total != sb.blocs_total || s->blocs_par_groupe != sb.blocs_par_groupe ||
        s->inodes_par_groupe != sb.inodes_par_groupe) return;
    sb = *s;                                    /* les compteurs vrais, ceux du disque */
    uint32_t nb_blocs = (nb_groupes * sizeof(struct groupe) + taille_bloc - 1) / taille_bloc;
    for (uint32_t i = 0; i < nb_blocs; i++)
        lire_bloc(sb.premier_bloc_donnees + 1 + i, (uint8_t *)groupes + i * taille_bloc);
    s->etat |= ETAT_ERREURS;                   /* si le disque l'accepte encore */
    disque_ecrire(2, 2, tampon);
}

int fs_lecture_seule(void) { return lecture_seule; }

/* Fin d'operation : tout part sur le disque, et rien ne reste retenu pour la suivante */
static int retenus_vider(void) {
    int r = 0;
    for (int k = 0; k < RETENUS; k++) if (retenu_ecrire(k) < 0) r = -1;
    return r;
}

/* Le contenu du bloc, qui fait foi jusqu'a la fin de l'operation (0 si erreur) */
static uint8_t *retenu_charger(uint32_t bloc) {
    int k, vieux = 0;
    for (k = 0; k < RETENUS; k++)
        if (retenus[k].valide && retenus[k].bloc == bloc) { retenus[k].age = ++retenus_age; return retenus[k].d; }
    for (k = 0; k < RETENUS; k++) {
        if (!retenus[k].valide) { vieux = k; break; }
        if (retenus[k].age < retenus[vieux].age) vieux = k;
    }
    if (retenu_ecrire(vieux) < 0) return 0;
    if (!retenus[vieux].d && !(retenus[vieux].d = kmalloc(taille_bloc))) return 0;
    retenus[vieux].valide = 0;
    if (lire_bloc(bloc, retenus[vieux].d) < 0) return 0;
    retenus[vieux].bloc = bloc;
    retenus[vieux].valide = 1;
    retenus[vieux].age = ++retenus_age;
    return retenus[vieux].d;
}

static void retenu_change(uint32_t bloc, const uint8_t *d) {   /* d vient de retenu_charger(bloc) */
    for (int k = 0; k < RETENUS; k++)
        if (retenus[k].valide && retenus[k].bloc == bloc) retenus[k].sale = 1;
    cache_ranger(bloc, d);
}

static void retenus_oublier(uint32_t bloc) {                   /* le bloc est libere ou reecrit autrement */
    for (int k = 0; k < RETENUS; k++)
        if (retenus[k].valide && retenus[k].bloc == bloc) retenus[k].valide = retenus[k].sale = 0;
}

/* Cherche un bit libre dans une carte (blocs ou inodes) et le prend */
static uint32_t prendre_bit(uint32_t carte, uint32_t limite) {
    uint8_t *b = retenu_charger(carte);
    if (!b) return 0xFFFFFFFF;
    for (uint32_t i = 0; i < limite; i++) {
        if (b[i / 8] & (1 << (i % 8))) continue;
        b[i / 8] |= (uint8_t)(1 << (i % 8));
        retenu_change(carte, b);
        return i;
    }
    return 0xFFFFFFFF;
}

static void rendre_bit(uint32_t carte, uint32_t i) {
    uint8_t *b = retenu_charger(carte);
    if (!b) return;
    b[i / 8] &= (uint8_t)~(1 << (i % 8));
    retenu_change(carte, b);
}

/* Nouveau bloc. zeros : rempli de zeros sur le disque (tables, dossiers) ; sinon
 * (les donnees d'un fichier) l'appelant l'ecrit tout entier. 0 si le disque est plein. */
static uint32_t allouer_bloc(int zeros) {
    for (uint32_t g = 0; g < nb_groupes; g++) {
        if (!groupes[g].blocs_libres) continue;
        uint32_t premier = sb.premier_bloc_donnees + g * sb.blocs_par_groupe;
        uint32_t limite = sb.blocs_par_groupe;
        if (premier + limite > sb.blocs_total) limite = sb.blocs_total - premier;
        uint32_t i = prendre_bit(groupes[g].carte_blocs, limite);
        if (i == 0xFFFFFFFF) continue;
        groupes[g].blocs_libres--;
        sb.blocs_libres--;
        meta_sale = 1;
        if (zeros) {
            uint8_t *z = kmalloc(taille_bloc);
            if (z) { for (uint32_t k = 0; k < taille_bloc; k++) z[k] = 0; ecrire_bloc(premier + i, z); kfree(z); }
        }
        return premier + i;
    }
    return 0;
}

static void liberer_bloc(uint32_t bloc) {
    if (!bloc) return;
    retenus_oublier(bloc);
    uint32_t g = (bloc - sb.premier_bloc_donnees) / sb.blocs_par_groupe;
    rendre_bit(groupes[g].carte_blocs, (bloc - sb.premier_bloc_donnees) % sb.blocs_par_groupe);
    groupes[g].blocs_libres++;
    sb.blocs_libres++;
    meta_sale = 1;
}

static uint32_t allouer_inode(int dossier) {
    for (uint32_t g = 0; g < nb_groupes; g++) {
        if (!groupes[g].inodes_libres) continue;
        uint32_t i = prendre_bit(groupes[g].carte_inodes, sb.inodes_par_groupe);
        if (i == 0xFFFFFFFF) continue;
        groupes[g].inodes_libres--;
        if (dossier) groupes[g].dossiers++;
        sb.inodes_libres--;
        meta_sale = 1;
        return g * sb.inodes_par_groupe + i + 1;
    }
    return 0;
}

static void liberer_inode(uint32_t numero, int dossier) {
    uint32_t g = (numero - 1) / sb.inodes_par_groupe;
    rendre_bit(groupes[g].carte_inodes, (numero - 1) % sb.inodes_par_groupe);
    groupes[g].inodes_libres++;
    if (dossier) groupes[g].dossiers--;
    sb.inodes_libres++;
    meta_sale = 1;
}

/* ---------- Blocs d'un fichier ---------- */

/* neuf != 0 : un bloc de donnees, pas mis a zero sur le disque ; *neuf dit s'il vient d'etre pris */
static uint32_t assurer_neuf(uint32_t *case_bloc, struct inode *ino, int *neuf) {
    if (!*case_bloc) {
        *case_bloc = allouer_bloc(neuf == 0);
        if (*case_bloc) ino->secteurs += taille_bloc / 512;
        if (*case_bloc && neuf) *neuf = 1;
    }
    return *case_bloc;
}

static uint32_t assurer(uint32_t *case_bloc, struct inode *ino) { return assurer_neuf(case_bloc, ino, 0); }

/* Numero du n-ieme bloc du fichier, alloue au besoin (0 si disque plein).
 * neuf != 0 : le bloc de donnees n'est pas mis a zero sur le disque, et *neuf passe a 1
 * s'il vient d'etre pris (l'appelant doit alors l'ecrire tout entier). */
static uint32_t bloc_ecriture(struct inode *ino, uint32_t n, int *neuf) {
    uint32_t par_bloc = taille_bloc / 4;
    if (n < 12) return assurer_neuf(&ino->blocs[n], ino, neuf);
    n -= 12;
    uint32_t res = 0, *t;
    if (n < par_bloc) {
        uint32_t ind = assurer(&ino->blocs[12], ino);
        if (ind && (t = (uint32_t *)retenu_charger(ind))) {     /* la table reste en memoire */
            if (!t[n] && assurer_neuf(&t[n], ino, neuf)) retenu_change(ind, (uint8_t *)t);
            res = t[n];
        }
    } else if ((n -= par_bloc) < par_bloc * par_bloc) {
        uint32_t dbl = assurer(&ino->blocs[13], ino);
        if (dbl && (t = (uint32_t *)retenu_charger(dbl))) {
            uint32_t i1 = n / par_bloc;
            if (!t[i1] && assurer(&t[i1], ino)) retenu_change(dbl, (uint8_t *)t);
            uint32_t niv1 = t[i1];
            if (niv1 && (t = (uint32_t *)retenu_charger(niv1))) {
                uint32_t i2 = n % par_bloc;
                if (!t[i2] && assurer_neuf(&t[i2], ino, neuf)) retenu_change(niv1, (uint8_t *)t);
                res = t[i2];
            }
        }
    }
    return res;
}

/* Libere une table indirecte a partir de l'entree "depuis" ; libere la table si elle devient vide */
static void liberer_table(uint32_t *case_table, uint32_t depuis, int niveau, struct inode *ino) {
    if (!*case_table) return;
    uint32_t par_bloc = taille_bloc / 4;
    uint32_t *t = kmalloc(taille_bloc);
    if (!t || lire_bloc(*case_table, t) < 0) { kfree(t); return; }
    uint32_t couvre = niveau == 2 ? par_bloc : 1;      /* blocs de donnees par entree */
    for (uint32_t i = 0; i < par_bloc; i++) {
        if (!t[i]) continue;
        uint32_t debut = i * couvre;
        if (debut + couvre <= depuis) continue;           /* entierement avant : on garde */
        if (niveau == 2) {
            liberer_table(&t[i], depuis > debut ? depuis - debut : 0, 1, ino);
        } else {
            liberer_bloc(t[i]); t[i] = 0; ino->secteurs -= taille_bloc / 512;
        }
    }
    int vide = 1;
    for (uint32_t i = 0; i < par_bloc; i++) if (t[i]) vide = 0;
    if (vide) { liberer_bloc(*case_table); *case_table = 0; ino->secteurs -= taille_bloc / 512; }
    else ecrire_bloc(*case_table, t);
    kfree(t);
}

/* Libere tous les blocs de donnees a partir du bloc n */
static void liberer_depuis(struct inode *ino, uint32_t n) {
    uint32_t par_bloc = taille_bloc / 4;
    for (uint32_t i = n; i < 12; i++)
        if (ino->blocs[i]) { liberer_bloc(ino->blocs[i]); ino->blocs[i] = 0; ino->secteurs -= taille_bloc / 512; }
    liberer_table(&ino->blocs[12], n > 12 ? n - 12 : 0, 1, ino);
    uint32_t base2 = 12 + par_bloc;
    liberer_table(&ino->blocs[13], n > base2 ? n - base2 : 0, 2, ino);
}

static int fs_ecrire_seul(struct fichier_info *f, uint32_t pos, const void *tampon, uint32_t taille) {
    struct inode ino;
    if (!monte || lire_inode(f->inode, &ino) < 0) return -E_IO;
    if ((ino.mode & MODE_TYPE) == MODE_DOSSIER) return -E_ISDIR;
    if (pos + taille < pos) return -E_INVAL;
    const uint8_t *src = tampon;
    uint8_t *bloc = kmalloc(taille_bloc);
    if (!bloc) return -E_IO;
    /* Les blocs pleins qui se suivent sur le disque partent en une seule commande (64 Ko au plus) */
    uint32_t lot_max = taille >= 2 * taille_bloc ? AVANCE_OCTETS / taille_bloc : 0;
    uint8_t *lot = lot_max > 1 ? kmalloc(lot_max * taille_bloc) : 0;
    uint32_t lot_debut = 0, lot_n = 0, ecrit = 0;
    int erreur = 0;
    while (ecrit < taille) {
        uint32_t p = pos + ecrit, idx = p / taille_bloc, dans = p % taille_bloc;
        uint32_t morceau = taille_bloc - dans;
        if (morceau > taille - ecrit) morceau = taille - ecrit;
        int neuf = 0;
        uint32_t numero = bloc_ecriture(&ino, idx, &neuf);
        if (!numero) { erreur = -E_NOSPC; break; }
        if (lot_n && (morceau < taille_bloc || numero != lot_debut + lot_n || lot_n == lot_max)) {
            if (ecrire_lot(lot_debut, lot_n, lot) < 0) { ecrit -= lot_n * taille_bloc; lot_n = 0; erreur = -E_IO; break; }
            lot_n = 0;
        }
        if (lot && morceau == taille_bloc) {    /* un bloc plein : dans le lot */
            if (!lot_n) lot_debut = numero;
            uint8_t *case_lot = lot + lot_n * taille_bloc;
            lot_n++;
            if (copie_sure(case_lot, src + ecrit, morceau) < 0) {   /* tampon retire : des zeros, pas de vieux restes */
                for (uint32_t i = 0; i < morceau; i++) case_lot[i] = 0;
                erreur = -E_FAULT;
                break;
            }
            ecrit += morceau;
            continue;
        }
        if (morceau < taille_bloc) {            /* un morceau : garder le reste du bloc */
            if (neuf) for (uint32_t i = 0; i < taille_bloc; i++) bloc[i] = 0;   /* jamais ecrit : des zeros */
            else if (lire_bloc(numero, bloc) < 0) { erreur = -E_IO; break; }
        }
        int faute = copie_sure(bloc + dans, src + ecrit, morceau) < 0;
        if (faute) for (uint32_t i = 0; i < morceau; i++) bloc[dans + i] = 0;
        if (ecrire_bloc(numero, bloc) < 0) { erreur = -E_IO; break; }
        if (faute) { erreur = -E_FAULT; break; }
        ecrit += morceau;
    }
    if (lot_n && ecrire_lot(lot_debut, lot_n, lot) < 0) { ecrit -= lot_n * taille_bloc; erreur = -E_IO; }
    kfree(lot);
    kfree(bloc);
    if (pos + ecrit > ino.taille) ino.taille = pos + ecrit;
    ino.modification = ino.creation = temps_unix();
    ecrire_inode(f->inode, &ino);
    ecrire_meta();
    f->taille = ino.taille;
    f->modification = ino.modification;
    return ecrit ? (int)ecrit : erreur;
}

static int fs_tronquer_seul(struct fichier_info *f, uint32_t taille) {
    struct inode ino;
    if (!monte || lire_inode(f->inode, &ino) < 0) return -E_IO;
    if ((ino.mode & MODE_TYPE) == MODE_DOSSIER) return -E_ISDIR;
    if (taille < ino.taille) {
        liberer_depuis(&ino, (taille + taille_bloc - 1) / taille_bloc);
        if (taille % taille_bloc) {                       /* effacer la fin du dernier bloc garde */
            uint32_t numero = bloc_du_fichier(&ino, taille / taille_bloc);
            uint8_t *b = kmalloc(taille_bloc);
            if (numero && b && lire_bloc(numero, b) == 0) {
                for (uint32_t i = taille % taille_bloc; i < taille_bloc; i++) b[i] = 0;
                ecrire_bloc(numero, b);
            }
            kfree(b);
        }
    }
    ino.taille = taille;                                  /* plus grand : un "trou" lu comme des zeros */
    ino.modification = ino.creation = temps_unix();
    ecrire_inode(f->inode, &ino);
    ecrire_meta();
    f->taille = taille;
    return 0;
}

/* ---------- Dossiers ---------- */

/* Coupe "a/b/c" en parent "a/b" et nom "c" */
static int separer(const char *chemin, char *parent, const char **nom) {
    int n = 0, dernier = -1;
    for (; chemin[n]; n++) if (chemin[n] == '/' && chemin[n + 1]) dernier = n;
    while (n > 1 && chemin[n - 1] == '/') n--;            /* "a/b/" -> "a/b" */
    if (dernier < 0) { parent[0] = '/'; parent[1] = 0; *nom = chemin; }
    else {
        for (int i = 0; i < dernier && i < 255; i++) parent[i] = chemin[i];
        parent[dernier > 0 ? (dernier < 255 ? dernier : 255) : 0] = 0;
        if (dernier == 0) { parent[0] = '/'; parent[1] = 0; }
        *nom = chemin + dernier + 1;
    }
    int longueur = 0;
    while ((*nom)[longueur] && (*nom)[longueur] != '/') longueur++;
    if (longueur == 0) return -E_INVAL;
    if (longueur > 255) return -E_NAMETOOLONG;
    if ((longueur == 1 && (*nom)[0] == '.') || (longueur == 2 && (*nom)[0] == '.' && (*nom)[1] == '.'))
        return -E_INVAL;
    return longueur;
}

static int ajouter_entree(uint32_t dossier, const char *nom, int longueur, uint32_t inode, uint8_t type) {
    struct inode d;
    if (lire_inode(dossier, &d) < 0) return -E_IO;
    uint32_t besoin = ALIGNER4(8u + (uint32_t)longueur);
    uint8_t *b = kmalloc(taille_bloc);
    if (!b) return -E_IO;
    uint32_t nb = d.taille / taille_bloc;
    for (uint32_t idx = 0; idx < nb; idx++) {
        uint32_t numero = bloc_du_fichier(&d, idx);
        if (!numero || lire_bloc(numero, b) < 0) continue;
        for (uint32_t i = 0; i < taille_bloc; ) {
            struct entree_dossier *e = (struct entree_dossier *)(b + i);
            if (e->longueur < 8) break;
            uint32_t reel = e->inode ? ALIGNER4(8u + e->longueur_nom) : 0;
            if (e->longueur - reel >= besoin) {
                struct entree_dossier *n = e;
                if (e->inode) {                           /* couper l'entree en deux */
                    n = (struct entree_dossier *)(b + i + reel);
                    n->longueur = (uint16_t)(e->longueur - reel);
                    e->longueur = (uint16_t)reel;
                }
                n->inode = inode;
                n->longueur_nom = (uint8_t)longueur;
                n->type = type;
                for (int k = 0; k < longueur; k++) n->nom[k] = nom[k];
                int r = ecrire_bloc(numero, b);
                kfree(b);
                d.drapeaux &= ~FL_INDEX;
                d.modification = temps_unix();
                ecrire_inode(dossier, &d);
                return r < 0 ? -E_IO : 0;
            }
            i += e->longueur;
        }
    }
    /* pas de place : un nouveau bloc pour le dossier */
    uint32_t numero = bloc_ecriture(&d, nb, 0);
    if (!numero) { kfree(b); return -E_NOSPC; }
    for (uint32_t k = 0; k < taille_bloc; k++) b[k] = 0;
    struct entree_dossier *n = (struct entree_dossier *)b;
    n->inode = inode;
    n->longueur = (uint16_t)taille_bloc;
    n->longueur_nom = (uint8_t)longueur;
    n->type = type;
    for (int k = 0; k < longueur; k++) n->nom[k] = nom[k];
    int r = ecrire_bloc(numero, b);
    kfree(b);
    d.taille += taille_bloc;
    d.drapeaux &= ~FL_INDEX;
    d.modification = temps_unix();
    ecrire_inode(dossier, &d);
    return r < 0 ? -E_IO : 0;
}

/* Retire l'entree "nom" du dossier ; renvoie son inode (0 si absente) */
static uint32_t retirer_entree(uint32_t dossier, const char *nom, int longueur) {
    struct inode d;
    if (lire_inode(dossier, &d) < 0) return 0;
    uint8_t *b = kmalloc(taille_bloc);
    if (!b) return 0;
    for (uint32_t idx = 0; idx < d.taille / taille_bloc; idx++) {
        uint32_t numero = bloc_du_fichier(&d, idx);
        if (!numero || lire_bloc(numero, b) < 0) continue;
        struct entree_dossier *prec = 0;
        for (uint32_t i = 0; i < taille_bloc; ) {
            struct entree_dossier *e = (struct entree_dossier *)(b + i);
            if (e->longueur < 8) break;
            int pareil = e->inode && e->longueur_nom == longueur;
            for (int k = 0; pareil && k < longueur; k++) if (e->nom[k] != nom[k]) pareil = 0;
            if (pareil) {
                uint32_t inode = e->inode;
                if (prec) prec->longueur = (uint16_t)(prec->longueur + e->longueur);
                else e->inode = 0;
                ecrire_bloc(numero, b);
                kfree(b);
                d.drapeaux &= ~FL_INDEX;
                d.modification = temps_unix();
                ecrire_inode(dossier, &d);
                return inode;
            }
            prec = e;
            i += e->longueur;
        }
    }
    kfree(b);
    return 0;
}

static int compter_entrees(struct entree_dossier *e, void *ctx) {
    int estpoint = (e->longueur_nom == 1 && e->nom[0] == '.') ||
                   (e->longueur_nom == 2 && e->nom[0] == '.' && e->nom[1] == '.');
    if (!estpoint) (*(int *)ctx)++;
    return 0;
}

static int creer(const char *chemin, int genre, struct fichier_info *info) {
    int dossier = genre == 1;
    if (!monte) return -E_IO;
    struct fichier_info deja;
    if (fs_chercher_lien(chemin, &deja) == 0) return -E_EXIST;   /* "/", "x/." ou un nom pris : comme Linux */
    char parent[256];
    const char *nom;
    int longueur = separer(chemin, parent, &nom);
    if (longueur < 0) return longueur;
    struct fichier_info p, existant;
    int e = fs_chercher(parent, &p);
    if (e < 0) return e == -E_ACCES ? e : -E_NOENT;
    if (!p.dossier) return -E_NOTDIR;
    if (fs_chercher_lien(chemin, &existant) == 0) return -E_EXIST;
    if (fs_droit(&p, DROIT_ECRIRE | DROIT_EXEC) < 0) return -E_ACCES;   /* ecrire dans le dossier */

    uint32_t numero = allouer_inode(dossier);
    if (!numero) { ecrire_meta(); return -E_NOSPC; }
    partage_inode_neuf(numero);                /* un ancien partage de ce numero n'est plus ce fichier */

    /* inode neuf : tout l'inode sur disque est remis a zero */
    uint32_t g = (numero - 1) / sb.inodes_par_groupe;
    uint32_t pos = ((numero - 1) % sb.inodes_par_groupe) * taille_inode;
    uint8_t *b = kmalloc(taille_bloc);
    if (b && lire_bloc(groupes[g].table_inodes + pos / taille_bloc, b) == 0) {
        for (uint32_t k = 0; k < taille_inode; k++) b[pos % taille_bloc + k] = 0;
        ecrire_bloc(groupes[g].table_inodes + pos / taille_bloc, b);
    }

    struct inode ino;
    uint8_t *z = (uint8_t *)&ino;
    for (uint32_t k = 0; k < sizeof ino; k++) z[k] = 0;
    ino.mode = dossier ? 040755 : genre == 2 ? 0120777 : genre == 3 ? 0140755 : 0100644;
    ino.liens = dossier ? 2 : 1;
    ino.acces = ino.creation = ino.modification = temps_unix();
    const struct identite *qui = identite_courante();   /* le fichier appartient a celui qui le cree */
    ino.uid = (uint16_t)qui->euid;
    ino.gid = (uint16_t)((p.permissions & 02000) ? p.gid : qui->egid);   /* dossier setgid : son groupe */
    if (dossier && (p.permissions & 02000)) ino.mode |= 02000;
    if (dossier) {
        uint32_t bloc = bloc_ecriture(&ino, 0, 0);
        if (!bloc || !b) { kfree(b); liberer_inode(numero, 1); ecrire_meta(); return -E_NOSPC; }
        for (uint32_t k = 0; k < taille_bloc; k++) b[k] = 0;
        struct entree_dossier *point = (struct entree_dossier *)b;
        point->inode = numero; point->longueur = 12; point->longueur_nom = 1; point->type = TYPE_DOSSIER;
        point->nom[0] = '.';
        struct entree_dossier *pp = (struct entree_dossier *)(b + 12);
        pp->inode = p.inode; pp->longueur = (uint16_t)(taille_bloc - 12); pp->longueur_nom = 2;
        pp->type = TYPE_DOSSIER; pp->nom[0] = '.'; pp->nom[1] = '.';
        ecrire_bloc(bloc, b);
        ino.taille = taille_bloc;
    }
    kfree(b);
    ecrire_inode(numero, &ino);

    int r = ajouter_entree(p.inode, nom, longueur, numero, dossier ? TYPE_DOSSIER : genre == 2 ? TYPE_LIEN
                                                           : genre == 3 ? TYPE_PRISE : TYPE_FICHIER);
    if (r < 0) {
        liberer_depuis(&ino, 0);
        liberer_inode(numero, dossier);
        ecrire_meta();
        return r;
    }
    if (dossier) {                                         /* ".." du nouveau dossier pointe le parent */
        struct inode pi;
        if (lire_inode(p.inode, &pi) == 0) { pi.liens++; ecrire_inode(p.inode, &pi); }
    }
    ecrire_meta();
    if (info) {
        remplir_info(numero, &ino, info);
        info->ferme = info->passage = 0;       /* on ne cree que la ou l'enclos permet d'ecrire */
    }
    return 0;
}

static int fs_creer_seul(const char *chemin, int dossier, struct fichier_info *info) {
    return creer(chemin, dossier ? 1 : 0, info);
}

static int fs_prise_creer_seul(const char *chemin, uint16_t permissions) {
    struct fichier_info f;
    int e = creer(chemin, 3, &f);
    if (e < 0) return e;
    return fs_permissions(&f, permissions);
}

/* symlink : un texte court reste dans l'inode, un long va dans un bloc */
static int fs_lien_creer_seul(const char *cible, const char *chemin) {
    uint32_t n = 0;
    while (cible[n]) n++;
    if (n == 0) return -E_NOENT;
    if (n >= 256 || n >= taille_bloc) return -E_NAMETOOLONG;
    struct fichier_info f;
    int e = creer(chemin, 2, &f);
    if (e < 0) return e;
    if (n < 60) {
        struct inode ino;
        if (lire_inode(f.inode, &ino) < 0) return -E_IO;
        char *t = (char *)ino.blocs;
        for (uint32_t i = 0; i < n; i++) t[i] = cible[i];
        ino.taille = n;
        ecrire_inode(f.inode, &ino);
        return 0;
    }
    return fs_ecrire(&f, 0, cible, n) < 0 ? -E_NOSPC : 0;
}

/* ---------- Fichiers ouverts ----------
 * Comme sous Linux, effacer un fichier encore ouvert lui retire seulement son nom :
 * ses donnees restent lisibles et modifiables par les descripteurs ouverts, et
 * l'inode n'est libere qu'a la derniere fermeture (wineserver s'en sert pour
 * ses fichiers temporaires). */
#define OUVERTS_MAX 512
static struct { uint32_t inode; uint16_t ouverts; uint8_t orphelin, dossier; } ouverts[OUVERTS_MAX];

static int ouvert_trouver(uint32_t inode) {
    for (int i = 0; i < OUVERTS_MAX; i++) if (ouverts[i].ouverts && ouverts[i].inode == inode) return i;
    return -1;
}

static void fs_ouvert_prendre_seul(uint32_t inode) {
    uint32_t f = irq_couper();
    int i = ouvert_trouver(inode);
    if (i < 0) for (i = 0; i < OUVERTS_MAX && ouverts[i].ouverts; i++) { }
    if (i < OUVERTS_MAX) {                     /* table pleine : le fichier sera libere tout de suite s'il est efface */
        if (!ouverts[i].ouverts) { ouverts[i].inode = inode; ouverts[i].orphelin = 0; }
        ouverts[i].ouverts++;
    }
    irq_restaurer(f);
}

static void liberer_fichier(uint32_t numero, struct inode *ino, int lien, int dossier) {
    partage_oublier(numero);                   /* sa memoire partagee ne retourne plus au disque */
    if (lien && ino->secteurs == 0) for (int k = 0; k < 15; k++) ino->blocs[k] = 0;   /* texte, pas des blocs */
    else liberer_depuis(ino, 0);
    ino->taille = 0;
    ino->suppression = temps_unix();
    liberer_inode(numero, dossier);
}

/* Fichiers orphelins : effaces (plus aucun nom, liens == 0) mais encore ouverts
 * quand la machine a ete coupee. Leur derniere fermeture n'a jamais eu lieu :
 * leur inode et leurs blocs restent pris pour rien, et e2fsck s'en plaint.
 * Au montage, personne n'a rien d'ouvert : on les libere, comme Linux.
 * On ne lit que les inodes marques pris dans les cartes (quelques milliers). */
static int fs_liberer_orphelins_seul(void) {
    if (!monte) return -E_IO;
    uint8_t *carte = kmalloc(taille_bloc);
    if (!carte) return -E_IO;
    int liberes = 0;
    uint32_t premier = sb.revision >= 1 ? sb.premier_inode : 11;    /* revision 0 : toujours 11 */
    for (uint32_t g = 0; g < nb_groupes; g++) {
        if (groupes[g].inodes_libres >= sb.inodes_par_groupe) continue;   /* groupe vide */
        if (lire_bloc(groupes[g].carte_inodes, carte) < 0) continue;
        for (uint32_t i = 0; i < sb.inodes_par_groupe && i / 8 < taille_bloc; i++) {
            if (!(carte[i / 8] & (1 << (i % 8)))) continue;
            uint32_t numero = g * sb.inodes_par_groupe + i + 1;
            if (numero < premier && numero != INODE_RACINE) continue;  /* inodes reserves d'ext2 */
            struct inode ino;
            if (lire_inode(numero, &ino) < 0 || ino.liens != 0 || ino.mode == 0) continue;
            uint16_t type = ino.mode & MODE_TYPE;
            liberer_fichier(numero, &ino, type == MODE_LIEN, type == MODE_DOSSIER);
            ecrire_inode(numero, &ino);
            liberes++;
        }
    }
    kfree(carte);
    if (liberes) ecrire_meta();
    return liberes;
}

static void fs_ouvert_lacher_seul(uint32_t inode) {
    uint32_t f = irq_couper();
    int i = ouvert_trouver(inode);
    int liberer = i >= 0 && --ouverts[i].ouverts == 0 && ouverts[i].orphelin;
    int dossier = i >= 0 ? ouverts[i].dossier : 0;
    irq_restaurer(f);
    if (!liberer || !monte || lecture_seule) return;   /* lecture seule : e2fsck le liberera */
    struct inode ino;                          /* derniere fermeture d'un fichier efface : on le libere enfin */
    if (lire_inode(inode, &ino) < 0) return;
    liberer_fichier(inode, &ino, 0, dossier);
    ecrire_inode(inode, &ino);
    ecrire_meta();
}

static int fs_supprimer_seul(const char *chemin, int dossier) {
    if (!monte) return -E_IO;
    char parent[256];
    const char *nom;
    int longueur = separer(chemin, parent, &nom);
    if (longueur < 0) return longueur;
    struct fichier_info p, f;
    int e = fs_chercher(parent, &p);
    if (e == -E_ACCES) return e;
    if (e < 0 || fs_chercher_lien(chemin, &f) < 0) return -E_NOENT;
    if (f.inode == INODE_RACINE) return -E_BUSY;
    if (fs_droit(&p, DROIT_ECRIRE | DROIT_EXEC) < 0) return -E_ACCES;
    if (!collant_permis(&p, &f)) return -E_PERM;
    if (dossier && !f.dossier) return -E_NOTDIR;
    if (!dossier && f.dossier) return -E_ISDIR;

    struct inode ino;
    if (lire_inode(f.inode, &ino) < 0) return -E_IO;
    if (dossier) {
        int n = 0;
        parcourir(&ino, compter_entrees, &n);
        if (n) return -E_NOTEMPTY;
    }
    if (!retirer_entree(p.inode, nom, longueur)) return -E_NOENT;
    if (dossier) {
        struct inode pi;
        if (lire_inode(p.inode, &pi) == 0) { pi.liens--; ecrire_inode(p.inode, &pi); }
        ino.liens = 0;
    } else if (ino.liens) {
        ino.liens--;
    }
    if (ino.liens == 0) {
        uint32_t fl = irq_couper();
        int i = ouvert_trouver(f.inode);
        if (i >= 0) { ouverts[i].orphelin = 1; ouverts[i].dossier = (uint8_t)dossier; }
        irq_restaurer(fl);
        if (i < 0) liberer_fichier(f.inode, &ino, f.lien, dossier);   /* encore ouvert : a la derniere fermeture */
    }
    ecrire_inode(f.inode, &ino);
    ecrire_meta();
    return 0;
}

static int fs_renommer_seul(const char *ancien, const char *nouveau) {
    if (!monte) return -E_IO;
    char pa[256], pn[256];
    const char *na, *nn;
    int la = separer(ancien, pa, &na), ln = separer(nouveau, pn, &nn);
    if (la < 0) return la;
    if (ln < 0) return ln;
    struct fichier_info f, dpa, dpn, cible;
    int e = fs_chercher(pa, &dpa);
    if (e == -E_ACCES) return e;
    if (e < 0 || fs_chercher_lien(ancien, &f) < 0) return -E_NOENT;
    e = fs_chercher(pn, &dpn);
    if (e < 0) return e == -E_ACCES ? e : -E_NOENT;
    if (!dpn.dossier) return -E_NOTDIR;
    if (f.inode == INODE_RACINE) return -E_BUSY;
    if (fs_droit(&dpa, DROIT_ECRIRE | DROIT_EXEC) < 0 || fs_droit(&dpn, DROIT_ECRIRE | DROIT_EXEC) < 0) return -E_ACCES;
    if (!collant_permis(&dpa, &f)) return -E_PERM;
    if (fs_chercher_lien(nouveau, &cible) == 0 && !collant_permis(&dpn, &cible)) return -E_PERM;
    if (fs_chercher_lien(nouveau, &cible) == 0) {
        if (cible.inode == f.inode) return 0;
        if (cible.dossier != f.dossier) return cible.dossier ? -E_ISDIR : -E_NOTDIR;
        int r = fs_supprimer(nouveau, cible.dossier);
        if (r < 0) return r;
    }
    int r = ajouter_entree(dpn.inode, nn, ln, f.inode, f.dossier ? TYPE_DOSSIER : f.lien ? TYPE_LIEN : f.prise ? TYPE_PRISE : TYPE_FICHIER);
    if (r < 0) return r;
    retirer_entree(dpa.inode, na, la);
    if (f.dossier && dpa.inode != dpn.inode) {             /* deplacer un dossier : ".." et liens */
        struct inode d, a, n;
        uint8_t *b = kmalloc(taille_bloc);
        if (b && lire_inode(f.inode, &d) == 0 && lire_bloc(d.blocs[0], b) == 0) {
            struct entree_dossier *point = (struct entree_dossier *)b;
            ((struct entree_dossier *)(b + point->longueur))->inode = dpn.inode;
            ecrire_bloc(d.blocs[0], b);
        }
        kfree(b);
        if (lire_inode(dpa.inode, &a) == 0) { a.liens--; ecrire_inode(dpa.inode, &a); }
        if (lire_inode(dpn.inode, &n) == 0) { n.liens++; ecrire_inode(dpn.inode, &n); }
    }
    ecrire_meta();
    return 0;
}

/* link : un deuxieme nom pour le meme inode (pas pour un dossier, comme Linux).
 * suivre = 0 : si ancien est un lien symbolique, c'est le lien lui-meme qui gagne un nom. */
static int fs_lier_seul(const char *ancien, const char *nouveau, int suivre) {
    if (!monte) return -E_IO;
    char pn[256];
    const char *nn;
    int ln = separer(nouveau, pn, &nn);
    if (ln < 0) return ln;
    struct fichier_info f, dpn, deja;
    int e = suivre ? fs_chercher(ancien, &f) : fs_chercher_lien(ancien, &f);
    if (e < 0) return e == -E_ACCES ? e : -E_NOENT;
    if (f.dossier) return -E_PERM;
    e = fs_chercher(pn, &dpn);
    if (e < 0) return e == -E_ACCES ? e : -E_NOENT;
    if (!dpn.dossier) return -E_NOTDIR;
    if (fs_chercher_lien(nouveau, &deja) == 0) return -E_EXIST;
    if (fs_droit(&dpn, DROIT_ECRIRE | DROIT_EXEC) < 0) return -E_ACCES;
    struct inode ino;
    if (lire_inode(f.inode, &ino) < 0) return -E_IO;
    if (ino.liens >= 65000) return -31;                    /* EMLINK */
    int r = ajouter_entree(dpn.inode, nn, ln, f.inode, f.lien ? TYPE_LIEN : f.prise ? TYPE_PRISE : TYPE_FICHIER);
    if (r < 0) return r;
    ino.liens++;
    ecrire_inode(f.inode, &ino);
    ecrire_meta();
    return 0;
}

/* Lecture des entrees d'un dossier une a une (pour getdents64) */
static int fs_entree_suivante_seul(const struct fichier_info *dossier, uint32_t *pos, char *nom,
                       uint32_t *inode, uint8_t *type) {
    struct inode d;
    if (lire_inode(dossier->inode, &d) < 0) return -E_IO;
    uint8_t *b = kmalloc(taille_bloc);
    if (!b) return -E_IO;
    while (*pos < d.taille) {
        uint32_t idx = *pos / taille_bloc, dans = *pos % taille_bloc;
        uint32_t numero = bloc_du_fichier(&d, idx);
        if (!numero || lire_bloc(numero, b) < 0) { *pos = (idx + 1) * taille_bloc; continue; }
        struct entree_dossier *e = (struct entree_dossier *)(b + dans);
        if (e->longueur < 8) { *pos = (idx + 1) * taille_bloc; continue; }
        *pos += e->longueur;
        if (!e->inode) continue;
        for (int k = 0; k < e->longueur_nom; k++) nom[k] = e->nom[k];
        nom[e->longueur_nom] = 0;
        *inode = e->inode;
        *type = e->type;
        kfree(b);
        return 1;
    }
    kfree(b);
    return 0;
}

uint32_t fs_inodes_libres(void) { return sb.inodes_libres; }

static int fs_dater_seul(struct fichier_info *f, uint32_t acces, uint32_t modification) {
    struct inode ino;
    if (!monte || lire_inode(f->inode, &ino) < 0) return -E_IO;
    ino.acces = acces;
    ino.modification = modification;
    if (ecrire_inode(f->inode, &ino) < 0) return -E_IO;
    remplir_info(f->inode, &ino, f);
    return 0;
}

static int fs_permissions_seul(struct fichier_info *f, uint16_t permissions) {
    struct inode ino;
    if (!monte || lire_inode(f->inode, &ino) < 0) return -E_IO;
    ino.mode = (uint16_t)((ino.mode & ~07777) | (permissions & 07777));
    if (ecrire_inode(f->inode, &ino) < 0) return -E_IO;
    remplir_info(f->inode, &ino, f);
    return 0;
}

static int fs_proprietaire_seul(struct fichier_info *f, uint32_t uid, uint32_t gid) {
    struct inode ino;
    if (!monte || lire_inode(f->inode, &ino) < 0) return -E_IO;
    if (uid != 0xFFFFFFFFu) ino.uid = (uint16_t)uid;
    if (gid != 0xFFFFFFFFu) ino.gid = (uint16_t)gid;
    if (ecrire_inode(f->inode, &ino) < 0) return -E_IO;
    remplir_info(f->inode, &ino, f);
    return 0;
}

static int fs_actualiser_seul(struct fichier_info *f) {
    struct inode ino;
    if (!monte || lire_inode(f->inode, &ino) < 0) return -1;
    remplir_info(f->inode, &ino, f);
    return 0;
}

/* ---------- Les portes d'ext2 : le verrou du disque (voir disque.c) ----------
 * Pendant qu'une tache attend le disque, les autres tournent ; mais une seule a la fois
 * travaille dans ext2 (cache, blocs retenus, superbloc, cartes de bits). */
void fs_cache_vider(void) {
    disque_prendre();
    fs_cache_vider_seul();
    disque_rendre();
}

int fs_monter(void) {
    disque_prendre();
    int r = fs_monter_seul();
    disque_rendre();
    return r;
}

int fs_chemin_reel(const char *chemin, char *reel, uint32_t taille) {
    disque_prendre();
    int r = fs_chemin_reel_seul(chemin, reel, taille);
    disque_rendre();
    return r;
}

int fs_enclos_montre(const char *dossier_reel, const char *nom) {
    disque_prendre();
    int r = fs_enclos_montre_seul(dossier_reel, nom);
    disque_rendre();
    return r;
}

int fs_chercher(const char *chemin, struct fichier_info *info) {
    disque_prendre();
    int r = fs_chercher_seul(chemin, info);
    disque_rendre();
    return r;
}

int fs_chercher_lien(const char *chemin, struct fichier_info *info) {
    disque_prendre();
    int r = fs_chercher_lien_seul(chemin, info);
    disque_rendre();
    return r;
}

int fs_lien_lire(const struct fichier_info *f, char *cible, uint32_t taille) {
    disque_prendre();
    int r = fs_lien_lire_seul(f, cible, taille);
    disque_rendre();
    return r;
}

int fs_lire(const struct fichier_info *f, uint32_t decalage, void *tampon, uint32_t taille) {
    disque_prendre();
    int r = fs_lire_seul(f, decalage, tampon, taille);
    disque_rendre();
    return r;
}

int fs_lister(const char *chemin, rappel_lister rappel, void *contexte) {
    disque_prendre();
    int r = fs_lister_seul(chemin, rappel, contexte);
    disque_rendre();
    return r;
}

int fs_ecrire(struct fichier_info *f, uint32_t decalage, const void *tampon, uint32_t taille) {
    disque_prendre();
    int r = lecture_seule ? -E_ROFS : fs_ecrire_seul(f, decalage, tampon, taille);
    disque_rendre();
    return r;
}

int fs_tronquer(struct fichier_info *f, uint32_t taille) {
    disque_prendre();
    int r = lecture_seule ? -E_ROFS : fs_tronquer_seul(f, taille);
    disque_rendre();
    return r;
}

int fs_creer(const char *chemin, int dossier, struct fichier_info *info) {
    disque_prendre();
    int r = lecture_seule ? -E_ROFS : fs_creer_seul(chemin, dossier, info);
    disque_rendre();
    return r;
}

int fs_prise_creer(const char *chemin, uint16_t permissions) {
    disque_prendre();
    int r = lecture_seule ? -E_ROFS : fs_prise_creer_seul(chemin, permissions);
    disque_rendre();
    return r;
}

int fs_lien_creer(const char *cible, const char *chemin) {
    disque_prendre();
    int r = lecture_seule ? -E_ROFS : fs_lien_creer_seul(cible, chemin);
    disque_rendre();
    return r;
}

void fs_ouvert_prendre(uint32_t inode) {
    disque_prendre();
    fs_ouvert_prendre_seul(inode);
    disque_rendre();
}

int fs_liberer_orphelins(void) {
    disque_prendre();
    int r = lecture_seule ? -E_ROFS : fs_liberer_orphelins_seul();
    disque_rendre();
    return r;
}

void fs_ouvert_lacher(uint32_t inode) {
    disque_prendre();
    fs_ouvert_lacher_seul(inode);
    disque_rendre();
}

int fs_supprimer(const char *chemin, int dossier) {
    disque_prendre();
    int r = lecture_seule ? -E_ROFS : fs_supprimer_seul(chemin, dossier);
    disque_rendre();
    return r;
}

int fs_renommer(const char *ancien, const char *nouveau) {
    disque_prendre();
    int r = lecture_seule ? -E_ROFS : fs_renommer_seul(ancien, nouveau);
    disque_rendre();
    return r;
}

int fs_lier(const char *ancien, const char *nouveau, int suivre) {
    disque_prendre();
    int r = lecture_seule ? -E_ROFS : fs_lier_seul(ancien, nouveau, suivre);
    disque_rendre();
    return r;
}

int fs_entree_suivante(const struct fichier_info *dossier, uint32_t *pos, char *nom, uint32_t *inode, uint8_t *type) {
    disque_prendre();
    int r = fs_entree_suivante_seul(dossier, pos, nom, inode, type);
    disque_rendre();
    return r;
}

int fs_dater(struct fichier_info *f, uint32_t acces, uint32_t modification) {
    disque_prendre();
    int r = lecture_seule ? -E_ROFS : fs_dater_seul(f, acces, modification);
    disque_rendre();
    return r;
}

int fs_permissions(struct fichier_info *f, uint16_t permissions) {
    disque_prendre();
    int r = lecture_seule ? -E_ROFS : fs_permissions_seul(f, permissions);
    disque_rendre();
    return r;
}

int fs_proprietaire(struct fichier_info *f, uint32_t uid, uint32_t gid) {
    disque_prendre();
    int r = lecture_seule ? -E_ROFS : fs_proprietaire_seul(f, uid, gid);
    disque_rendre();
    return r;
}

int fs_actualiser(struct fichier_info *f) {
    disque_prendre();
    int r = fs_actualiser_seul(f);
    disque_rendre();
    return r;
}
