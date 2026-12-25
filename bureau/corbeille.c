/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - la corbeille du cote Wine (lexos-corbeille) : ce qu'on a jete du bureau. « Ramener »
 * remet un fichier sur le bureau ; « Vider » efface tout pour de bon, au deuxieme clic.
 * On y jette un fichier en tirant son icone sur celle de la corbeille (lexos-icones-bureau).
 * Usage : lexos-corbeille
 * LEXOS_BUREAU et LEXOS_CORBEILLE changent les deux dossiers (pour les essais). */
#include <X11/keysym.h>
#include <dirent.h>
#include <sys/stat.h>
#include "fenetre.h"
#include "ranger.h"

#define L      560
#define H      400
#define Y0     76
#define H_RANG 34
#define RANGS  8
#define Y_BAS  (H - 34)
#define X_VIDER (L - 128)
#define X_RAMENER (L - 124)

static const char *bureau = "/home/wine/Bureau", *corbeille = "/home/wine/Corbeille";
static struct dirent **liste;
static int nb, haut, survol = -1, sur;
static char message[400];
static Atom a_change;                                   /* lexos-icones-bureau vient d'y jeter un fichier */

static int visible(const struct dirent *e) { return strcmp(e->d_name, ".") && strcmp(e->d_name, ".."); }

static void lire(void) {
    for (int i = 0; i < nb; i++) free(liste[i]);
    free(liste);
    liste = NULL;
    nb = !vrai_dossier(corbeille) ? 0 : scandir(corbeille, &liste, visible, alphasort);
    if (nb < 0) nb = 0;
    if (haut > nb - RANGS) haut = nb - RANGS;
    if (haut < 0) haut = 0;
    survol = -1;
    sur = 0;
}

static void dessiner(void) {
    char texte[64];
    remplir(0, 0, L, H, 0x0c0d0f);
    remplir(0, Y_BAS, L, H - Y_BAS, 0x131418);
    remplir(0, Y_BAS, L, 1, 0xff6a00);
    if (nb) rect_rond(&toile, X_VIDER, 20, 108, 32, 8, sur ? 0xff3b30 : 0x55585f, sur ? 0x5a1512 : 0x1b1d21, 255);
    for (int k = 0; k < RANGS && haut + k < nb; k++) {
        int y = Y0 + k * H_RANG;
        rect_rond(&toile, 14, y, L - 28, H_RANG - 5, 7, haut + k == survol ? 0x6b4a33 : 0x26282d, 0x17191d, 255);
        rect_rond(&toile, X_RAMENER, y + 3, 100, H_RANG - 11, 7, 0xff6a00, haut + k == survol ? 0x5a2a08 : 0x2a1a0d, 255);
    }
    envoyer_toile(d, &toile, image, DefaultGC(d, ecran));
    ecrire(titre, &blanc, 16, 44, 260, "Corbeille");
    if (nb) centrer(grasse, &blanc, X_VIDER, 41, 108, sur ? "Sûr ?" : "Vider");
    else centrer(police, &pale, 0, 190, L, "La corbeille est vide.");
    for (int k = 0; k < RANGS && haut + k < nb; k++) {
        ecrire(police, &blanc, 28, Y0 + k * H_RANG + 19, X_RAMENER - 44, liste[haut + k]->d_name);
        centrer(grasse, &orange, X_RAMENER, Y0 + k * H_RANG + 19, 100, "Ramener");
    }
    snprintf(texte, sizeof texte, "%d fichier%s", nb, nb > 1 ? "s" : "");
    ecrire(police, *message ? &blanc : &gris, 14, Y_BAS + 22, L - 28, *message ? message : texte);
    XCopyArea(d, image, fen, DefaultGC(d, ecran), 0, 0, L, H, 0, 0);
}

static void vider(void) {
    int rates = 0;
    if (!vrai_dossier(corbeille)) { lire(); return; }
    for (int i = 0; i < nb; i++) {                      /* seulement ce qu'on voyait dans la liste */
        char c[800];
        struct stat s;
        snprintf(c, sizeof c, "%s/%s", corbeille, liste[i]->d_name);
        if (lstat(c, &s) != 0 || S_ISDIR(s.st_mode) || unlink(c) != 0) rates++;
    }
    if (rates) snprintf(message, sizeof message, "%d fichier%s n'ont pas pu être effacé%s.", rates, rates > 1 ? "s" : "", rates > 1 ? "s" : "");
    else snprintf(message, sizeof message, "La corbeille est vidée.");
    lire();
}

static int rang_sous(int x, int y) {
    int k = (y - Y0) / H_RANG;
    return x >= 14 && x < L - 14 && y >= Y0 && k < RANGS && haut + k < nb ? haut + k : -1;
}

static void cliquer(int x, int y) {
    int i = rang_sous(x, y);
    message[0] = 0;
    if (nb && x >= X_VIDER && x < X_VIDER + 108 && y >= 20 && y < 52) {
        if (sur) vider();
        else { sur = 1; snprintf(message, sizeof message, "Effacer pour de bon %d fichier%s ? Reclique pour confirmer.", nb, nb > 1 ? "s" : ""); }
        return;
    }
    sur = 0;
    if (i < 0 || x < X_RAMENER) return;
    if (deplacer(corbeille, liste[i]->d_name, bureau)) snprintf(message, sizeof message, "%.150s est revenu sur le bureau.", liste[i]->d_name);
    else snprintf(message, sizeof message, "Je n'ai pas pu le ramener.");
    lire();
}

int main(void) {
    char classe[] = "corbeille.exe";
    if (getenv("LEXOS_BUREAU")) bureau = getenv("LEXOS_BUREAU");
    if (getenv("LEXOS_CORBEILLE")) corbeille = getenv("LEXOS_CORBEILLE");
    if (!ouvrir_fenetre("lexos-corbeille", classe, "Corbeille", L, H)) return 1;
    a_change = XInternAtom(d, "_LEXOS_CORBEILLE_CHANGE", False);
    XSelectInput(d, racine, PropertyChangeMask);
    lire();
    dessiner();
    for (;;) {
        int refaire = 0;
        do {
            XEvent e;
            XNextEvent(d, &e);
            if (e.type == Expose) montrer();
            else if (e.type == PropertyNotify && e.xproperty.window == racine) { if (e.xproperty.atom == a_change) { lire(); message[0] = 0; refaire = 1; } }
            else if (e.type == FocusIn) { lire(); refaire = 1; }
            else if (e.type == MotionNotify || e.type == LeaveNotify) {
                int s = e.type == MotionNotify ? rang_sous(e.xmotion.x, e.xmotion.y) : -1;
                if (s != survol) { survol = s; refaire = 1; }
            } else if (e.type == ButtonPress) {
                if (e.xbutton.button == Button1) cliquer(e.xbutton.x, e.xbutton.y);
                if (e.xbutton.button == Button4 && haut > 0) haut--;
                if (e.xbutton.button == Button5 && haut < nb - RANGS) haut++;
                refaire = 1;
            } else if (e.type == KeyPress && XLookupKeysym(&e.xkey, 0) == XK_Escape) {
                if (!sur) return 0;
                sur = 0; message[0] = 0; refaire = 1;
            } else if (e.type == ClientMessage && (Atom)e.xclient.data.l[0] == a_fermer) return 0;
        } while (XPending(d));
        if (refaire) dessiner();
    }
}
