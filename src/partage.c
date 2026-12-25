/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - memoire partagee (mmap MAP_SHARED)
 *
 * Anonyme : des pages marquees PAGE_PARTAGEE ; fork donne la MEME page a
 * l'enfant au lieu d'une copie (voir pages_copier_espace).
 *
 * Fichier : un « objet partage » par inode garde les pages du fichier en
 * memoire. Tous les processus qui font mmap(MAP_SHARED) sur ce fichier voient
 * les memes pages physiques : ce que l'un ecrit, l'autre le lit aussitot. Quand
 * plus personne ne les utilise, le contenu est reecrit dans le fichier
 * (sauf si le fichier a ete supprime entre-temps, cas des fichiers temporaires
 * que wineserver partage avec les programmes Wine).
 *
 * Limite : read()/write() sur le fichier passent par le disque et ne voient
 * les changements faits par la memoire qu'apres msync() ou la fin du partage. */
#include "partage.h"
#include "disque.h"
#include "memoire.h"
#include "fichiers.h"

struct objet_partage {
    struct fichier_info fichier;
    uint32_t nb_pages;
    uint32_t *pages;                   /* adresses physiques ; l'objet en est proprietaire */
    int ecrit;                         /* associe un jour en ecriture : a reecrire */
    int orphelin;                      /* fichier supprime : ne plus rien reecrire */
    int perime;                        /* le numero d'inode sert a un autre fichier */
    struct objet_partage *suivant;
};

static struct objet_partage *objets;

static void zero_page(uint32_t phys) {
    uint32_t *z = PHYS(phys);
    for (int i = 0; i < 1024; i++) z[i] = 0;
}

int partage_anonyme(uint32_t *rep, uint32_t debut, uint32_t taille) {
    for (uint32_t a = debut; a < debut + taille; a += TAILLE_PAGE) {
        uint32_t phys = pmm_allouer();
        if (!phys) return -12;
        zero_page(phys);
        if (pages_associer_dans(rep, a, phys, PAGE_ECRITURE | PAGE_UTILISATEUR | PAGE_PARTAGEE) < 0) {
            pmm_liberer(phys);
            return -12;
        }
    }
    return 0;
}

static struct objet_partage *trouver(uint32_t inode) {
    for (struct objet_partage *o = objets; o; o = o->suivant)
        if (o->fichier.inode == inode && !o->perime) return o;   /* meme supprime : les fd ouverts le partagent */
    return 0;
}

/* Les pages [0, nb) de l'objet existent, remplies avec le fichier (zeros au-dela) */
static int agrandir(struct objet_partage *o, uint32_t nb) {
    if (nb <= o->nb_pages) return 0;
    uint32_t *pages = kmalloc(nb * sizeof *pages);
    if (!pages) return -12;
    for (uint32_t i = 0; i < o->nb_pages; i++) pages[i] = o->pages[i];
    uint32_t i = o->nb_pages;
    for (; i < nb; i++) {
        uint32_t phys = pmm_allouer();
        if (!phys) break;
        zero_page(phys);
        uint32_t pos = i * TAILLE_PAGE, n = 0;
        if (pos < o->fichier.taille) n = o->fichier.taille - pos;
        if (n > TAILLE_PAGE) n = TAILLE_PAGE;
        if (n && fs_lire(&o->fichier, pos, PHYS(phys), n) != (int)n) { pmm_liberer(phys); break; }
        pages[i] = phys;
    }
    if (i < nb) {                              /* echec : on rend ce qui vient d'etre pris */
        for (uint32_t k = o->nb_pages; k < i; k++) pmm_liberer(pages[k]);
        kfree(pages);
        return -12;
    }
    kfree(o->pages);
    o->pages = pages;
    o->nb_pages = nb;
    return 0;
}

static int partage_fichier_seul(uint32_t *rep, uint32_t debut, uint32_t taille, const struct fichier_info *f,
                    uint32_t page_fichier, int ecriture, int peut_ecrire) {
    struct objet_partage *o = trouver(f->inode);
    if (!o) {
        o = kmalloc(sizeof *o);
        if (!o) return -12;
        o->fichier = *f;
        fs_actualiser(&o->fichier);
        o->nb_pages = 0; o->pages = 0; o->ecrit = 0; o->orphelin = 0; o->perime = 0;
        o->suivant = objets; objets = o;
    }
    uint32_t nb = taille / TAILLE_PAGE;
    if (agrandir(o, page_fichier + nb) < 0) { partage_ramasser(); return -12; }
    if (ecriture) o->ecrit = 1;
    /* En lecture seule si le fichier est ouvert sans le droit d'ecrire : sinon un programme changerait,
     * en memoire puis sur le disque, un fichier qu'il n'a pas le droit de toucher. Ouvert en ecriture, la
     * page reste en ecriture meme avec PROT_READ seul : mprotect ne change pas encore les droits. */
    uint32_t drapeaux = PAGE_UTILISATEUR | PAGE_PARTAGEE | (peut_ecrire ? PAGE_ECRITURE : 0);
    for (uint32_t i = 0; i < nb; i++) {
        uint32_t phys = o->pages[page_fichier + i];
        if (pages_associer_dans(rep, debut + i * TAILLE_PAGE, phys, drapeaux) < 0) return -12;
        pmm_prendre(phys);                     /* l'objet ET ce processus la possedent */
    }
    return 0;
}

static void reecrire(struct objet_partage *o) {
    if (!o->ecrit || o->orphelin) return;
    if (fs_actualiser(&o->fichier) < 0) return;
    for (uint32_t i = 0; i < o->nb_pages; i++) {
        uint32_t pos = i * TAILLE_PAGE;
        if (pos >= o->fichier.taille) break;   /* mmap n'agrandit pas un fichier (comme Linux) */
        uint32_t n = o->fichier.taille - pos;
        if (n > TAILLE_PAGE) n = TAILLE_PAGE;
        fs_ecrire(&o->fichier, pos, PHYS(o->pages[i]), n);
    }
}

static void partage_synchroniser_seul(void) {
    for (struct objet_partage *o = objets; o; o = o->suivant) reecrire(o);
}

static void partage_ramasser_seul(void) {
    for (struct objet_partage **p = &objets; *p; ) {
        struct objet_partage *o = *p;
        int utilise = 0;
        for (uint32_t i = 0; i < o->nb_pages && !utilise; i++)
            if (pmm_autres_proprietaires(o->pages[i])) utilise = 1;
        if (utilise) { p = &o->suivant; continue; }
        reecrire(o);                           /* plus personne : le contenu retourne au fichier */
        for (uint32_t i = 0; i < o->nb_pages; i++) pmm_liberer(o->pages[i]);
        kfree(o->pages);
        *p = o->suivant;
        kfree(o);
    }
}

static void partage_oublier_seul(uint32_t inode) {
    for (struct objet_partage *o = objets; o; o = o->suivant)
        if (o->fichier.inode == inode) o->orphelin = 1;
}

void partage_inode_neuf(uint32_t inode) {
    for (struct objet_partage *o = objets; o; o = o->suivant)
        if (o->fichier.inode == inode) { o->orphelin = 1; o->perime = 1; }
}

uint32_t partage_nombre(void) {
    uint32_t n = 0;
    for (struct objet_partage *o = objets; o; o = o->suivant) n++;
    return n;
}

/* Les objets partages relisent et reecrivent leur fichier en parcourant leur liste :
 * le verrou du disque les protege aussi (une tache a la fois, voir disque.c). */
int partage_fichier(uint32_t *rep, uint32_t debut, uint32_t taille, const struct fichier_info *f,
                    uint32_t page_fichier, int ecriture, int peut_ecrire) {
    disque_prendre();
    int r = partage_fichier_seul(rep, debut, taille, f, page_fichier, ecriture, peut_ecrire);
    disque_rendre();
    return r;
}

void partage_synchroniser(void) {
    disque_prendre();
    partage_synchroniser_seul();
    disque_rendre();
}

void partage_ramasser(void) {
    disque_prendre();
    partage_ramasser_seul();
    disque_rendre();
}

void partage_oublier(uint32_t inode) {
    disque_prendre();
    partage_oublier_seul(inode);
    disque_rendre();
}
