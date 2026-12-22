/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - l'enclos : les dossiers qu'un processus a le droit de voir.
 * Voir enclos.h. Le jugement se fait sur le vrai chemin, calcule par le
 * systeme de fichiers pendant qu'il suit le chemin (fichiers.c, resoudre). */
#include <stdint.h>
#include "enclos.h"

/* "/a/b" commence par "/a" suivi de rien ou de "/" ; la racine ("") contient tout */
static int dedans(const char *reel, const char *dossier) {
    uint32_t i = 0;
    while (dossier[i] && reel[i] == dossier[i]) i++;
    return !dossier[i] && (reel[i] == 0 || reel[i] == '/');
}

int enclos_juger(const struct enclos *e, const char *reel) {
    if (!e || !e->nb) return ENCLOS_ECRITURE;
    if (reel[0] == '/' && reel[1] == 0) reel = "";             /* "/" = "" */
    int vu = ENCLOS_INVISIBLE;
    for (uint32_t k = 0; k < e->nb && k < ENCLOS_MAX; k++) {
        const char *p = e->e[k].chemin;
        if (dedans(reel, p)) {                                  /* dans une entree */
            int v = e->e[k].ecrire ? ENCLOS_ECRITURE : ENCLOS_LECTURE;
            if (v > vu) vu = v;
        } else if (dedans(p, reel) && vu < ENCLOS_PASSAGE) {   /* sur le chemin d'une entree */
            vu = ENCLOS_PASSAGE;
        }
    }
    return vu;
}

int enclos_contient(const struct enclos *grand, const struct enclos *petit) {
    if (!grand->nb) return 1;
    if (!petit->nb) return 0;
    for (uint32_t k = 0; k < petit->nb && k < ENCLOS_MAX; k++) {
        int voulu = petit->e[k].ecrire ? ENCLOS_ECRITURE : ENCLOS_LECTURE;
        if (enclos_juger(grand, petit->e[k].chemin) < voulu) return 0;
    }
    return 1;
}

/* Un chemin d'entree : absolu, pas de "//", ni "." ni "..", pas de / final */
static int bien_forme(const char *c) {
    if (c[0] != '/' || !c[1]) return 0;
    for (uint32_t i = 0; c[i]; i++) {
        if (i >= ENCLOS_CHEMIN - 1) return 0;
        if (c[i] != '/') continue;
        if (c[i + 1] == 0 || c[i + 1] == '/') return 0;
        if (c[i + 1] == '.' && (c[i + 2] == 0 || c[i + 2] == '/')) return 0;
        if (c[i + 1] == '.' && c[i + 2] == '.' && (c[i + 3] == 0 || c[i + 3] == '/')) return 0;
    }
    return 1;
}

int enclos_ajouter(struct enclos *e, const char *chemin, int ecrire) {
    if (!bien_forme(chemin)) return -22;
    if (e->nb >= ENCLOS_MAX) return -28;
    struct enclos_entree *n = &e->e[e->nb];
    uint32_t i = 0;
    for (; chemin[i]; i++) n->chemin[i] = chemin[i];
    n->chemin[i] = 0;
    n->ecrire = ecrire ? 1 : 0;
    e->nb++;
    return 0;
}

int enclos_lire_liste(struct enclos *e, const char *texte, uint32_t longueur) {
    uint32_t i = 0;
    while (i < longueur) {
        while (i < longueur && (texte[i] == '\n' || texte[i] == ' ')) i++;
        if (i >= longueur) break;
        char mode = texte[i++];
        if ((mode != 'r' && mode != 'w') || i >= longueur || texte[i] != ' ') return -22;
        i++;
        char chemin[ENCLOS_CHEMIN];
        uint32_t n = 0;
        while (i < longueur && texte[i] != '\n') {
            if (n >= ENCLOS_CHEMIN - 1) return -22;
            chemin[n++] = texte[i++];
        }
        chemin[n] = 0;
        int r = enclos_ajouter(e, chemin, mode == 'w');
        if (r < 0) return r;
    }
    return e->nb ? 0 : -22;                    /* une liste vide ne veut rien dire */
}

int enclos_wine(struct enclos *e, const char *exe) {   /* 0, ou < 0 si incomplet */
    /* /proc : Wine y lit /proc/self/exe pour trouver ses bibliotheques */
    /* /usr/lib32 (lien vers /usr/lib/i386-linux-gnu) et /usr/share/X11 : libX11 et ses donnees,
     * pour winex11.drv sous le serveur X ; le reste de /usr reste invisible */
    static const char *const lecture[] = { "/opt/wine", "/lib", "/lib32", "/etc", "/dev", "/sys", "/proc",
                                           "/usr/lib32", "/usr/lib/i386-linux-gnu", "/usr/share/X11" };
    static const char *const ecriture[] = { "/home/wine", "/tmp", "/dev/shm" };
    int r = 0;
    e->nb = 0;
    for (uint32_t k = 0; k < sizeof lecture / sizeof *lecture; k++) r |= enclos_ajouter(e, lecture[k], 0);
    for (uint32_t k = 0; k < sizeof ecriture / sizeof *ecriture; k++) r |= enclos_ajouter(e, ecriture[k], 1);
    r |= enclos_ajouter(e, exe, 0);            /* le .exe lui-meme, en lecture (pas tout son dossier) */
    return r ? -22 : 0;
}

/* L'ecran (/dev/fb0) : dans un enclos, seulement s'il est nomme expressement
 * ("w /dev/fb0") ; "r /dev" ne suffit pas. Sans enclos, il se voit. */
int enclos_ecran_permis(const struct enclos *e) { return enclos_nomme(e, "/dev/fb0"); }

int enclos_nomme(const struct enclos *e, const char *chemin) {
    if (!e || !e->nb) return 1;
    for (uint32_t k = 0; k < e->nb && k < ENCLOS_MAX; k++) {
        const char *a = e->e[k].chemin, *b = chemin;
        while (*a && *a == *b) { a++; b++; }
        if (!*a && !*b) return 1;
    }
    return 0;
}
