/* LexCore - lecteur ext2
 * Superbloc -> descripteurs de groupes -> table des inodes -> blocs de donnees.
 * Gere les blocs directs, simple et double indirection (fichiers jusqu'a ~64 Mo en blocs de 1 Ko). */
#include "fichiers.h"
#include "disque.h"
#include "memoire.h"

#define EXT2_MAGIE      0xEF53
#define INODE_RACINE    2
#define MODE_TYPE       0xF000
#define MODE_DOSSIER    0x4000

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
} __attribute__((packed));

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

static int lire_bloc(uint32_t bloc, void *tampon) {
    uint32_t spb = taille_bloc / TAILLE_SECTEUR;
    return disque_lire(bloc * spb, spb, tampon);
}

int fs_monter(void) {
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
            for (uint32_t i = 0; i < morceau; i++) dest[lu + i] = 0;   /* trou */
        } else {
            if (lire_bloc(numero, bloc) < 0) { kfree(bloc); return -1; }
            for (uint32_t i = 0; i < morceau; i++) dest[lu + i] = bloc[dans + i];
        }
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
}

int fs_chercher(const char *chemin, struct fichier_info *info) {
    if (!monte) return -1;
    uint32_t numero = INODE_RACINE;
    struct inode ino;
    if (lire_inode(numero, &ino) < 0) return -1;

    while (*chemin) {
        while (*chemin == '/') chemin++;
        if (!*chemin) break;
        const char *debut = chemin;
        while (*chemin && *chemin != '/') chemin++;
        if ((ino.mode & MODE_TYPE) != MODE_DOSSIER) return -1;
        struct recherche r = { debut, (uint32_t)(chemin - debut), 0 };
        if (parcourir(&ino, comparer, &r) != 1) return -1;
        numero = r.trouve;
        if (lire_inode(numero, &ino) < 0) return -1;
    }
    remplir_info(numero, &ino, info);
    return 0;
}

int fs_lire(const struct fichier_info *f, uint32_t decalage, void *tampon, uint32_t taille) {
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
    struct fichier_info info = { e->inode, 0, 0 };
    if (lire_inode(e->inode, &ino) == 0) remplir_info(e->inode, &ino, &info);
    l->rappel(nom, &info, l->ctx);
    return 0;
}

int fs_lister(const char *chemin, rappel_lister rappel, void *contexte) {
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
