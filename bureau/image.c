/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - la visionneuse d'images du cote Wine (lexos-image) : PNG et PPM.
 * L'image entre dans la fenetre, sans etre agrandie. Fleches ou roulette : l'image d'avant et
 * celle d'apres dans le meme dossier. Echap ferme.
 * Usage : lexos-image <fichier> */
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <X11/Xft/Xft.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "commun.h"
#include "dessin.h"
#include "photo.h"

#define H_BAS 30
#define MARGE 12
#define L_MAX 860
#define H_MAX_ 470

static Display *d;
static int ecran, lf = 480, hf = 360;
static Window fen;
static XftDraw *dessin;
static XftFont *police;
static XftColor blanc, pale;
static struct photo im;
static char dossier[512], (*noms)[256];
static int nb, ici;

static int erreur(Display *dd, XErrorEvent *e) { (void)dd; (void)e; return 0; }
static int par_nom(const void *a, const void *b) { return strcasecmp(a, b); }

static void lister(const char *chemin) {
    const char *b = strrchr(chemin, '/');
    snprintf(dossier, sizeof dossier, "%.*s", b ? (int)(b - chemin) : 1, b ? chemin : ".");
    if (b == chemin) strcpy(dossier, "/");
    const char *lui = b ? b + 1 : chemin;
    DIR *r = opendir(dossier);
    for (struct dirent *e; r && (e = readdir(r)); ) {
        if (e->d_name[0] == '.' || !est_photo(e->d_name)) continue;
        void *p = realloc(noms, (size_t)(nb + 1) * sizeof *noms);
        if (!p) break;
        noms = p;
        snprintf(noms[nb++], sizeof *noms, "%s", e->d_name);
    }
    if (r) closedir(r);
    if (nb) qsort(noms, (size_t)nb, sizeof *noms, par_nom);
    ici = -1;
    for (int i = 0; i < nb; i++) if (!strcmp(noms[i], lui)) ici = i;
}

static void ouvrir(const char *chemin) {
    const char *b = strrchr(chemin, '/'), *nom = b ? b + 1 : chemin;
    free(im.rvb);
    im = lire_photo(chemin);
    Xutf8SetWMProperties(d, fen, nom, nom, NULL, 0, NULL, NULL, NULL);
    XChangeProperty(d, fen, XInternAtom(d, "_NET_WM_NAME", False), XInternAtom(d, "UTF8_STRING", False), 8, PropModeReplace,
                    (const unsigned char *)nom, (int)strlen(nom));
}

static void aller(int pas) {
    char chemin[800];
    if (nb < 2) return;
    ici = ((ici < 0 ? 0 : ici + pas) + nb) % nb;
    snprintf(chemin, sizeof chemin, "%s/%s", dossier, noms[ici]);
    ouvrir(chemin);
}

static void dessiner(void) {
    int l = lf < 1 ? 1 : lf, h = hf < 1 ? 1 : hf;
    struct toile t = { l, h, malloc((size_t)l * (size_t)h * 3) };
    char texte[64];
    if (!t.rvb) return;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < l; x++) {
            unsigned char *p = t.rvb + (y * l + x) * 3;
            int bas = y >= h - H_BAS, trait = y == h - H_BAS;
            p[0] = trait ? 0xff : bas ? 0x13 : 0x0c; p[1] = trait ? 0x6a : bas ? 0x14 : 0x0d; p[2] = trait ? 0 : bas ? 0x18 : 0x0f;
        }
    if (im.rvb) poser_photo(&t, &im, MARGE, MARGE, l - 2 * MARGE, h - H_BAS - 2 * MARGE, 0);
    Pixmap image = XCreatePixmap(d, fen, (unsigned)l, (unsigned)h, (unsigned)DefaultDepth(d, ecran));
    envoyer_toile(d, &t, image, DefaultGC(d, ecran));
    free(t.rvb);
    XftDrawChange(dessin, image);
    if (police) {
        if (!im.rvb) XftDrawStringUtf8(dessin, &blanc, police, 24, 44, (const FcChar8 *)"Je ne peux pas lire cette image.", 32);
        else {
            if (nb > 1 && ici >= 0) snprintf(texte, sizeof texte, "%d x %d     %d sur %d", im.l, im.h, ici + 1, nb);
            else snprintf(texte, sizeof texte, "%d x %d", im.l, im.h);
            XftDrawStringUtf8(dessin, &pale, police, 14, h - 10, (const FcChar8 *)texte, (int)strlen(texte));
        }
    }
    XCopyArea(d, image, fen, DefaultGC(d, ecran), 0, 0, (unsigned)l, (unsigned)h, 0, 0);
    XftDrawChange(dessin, fen);
    XFreePixmap(d, image);
}

int main(int n, char **mots) {
    if (n != 2) { fprintf(stderr, "Usage : lexos-image <fichier>\n"); return 2; }
    d = XOpenDisplay(NULL);
    if (!d) { fprintf(stderr, "lexos-image : pas de serveur X (DISPLAY ?)\n"); return 1; }
    XSetErrorHandler(erreur);
    ecran = DefaultScreen(d);
    Visual *visuel = DefaultVisual(d, ecran);
    Colormap cmap = DefaultColormap(d, ecran);
    police = XftFontOpenName(d, ecran, "DejaVu Sans:pixelsize=12");
    XftColorAllocName(d, visuel, cmap, "#ffffff", &blanc);
    XftColorAllocName(d, visuel, cmap, "#b4b8c0", &pale);
    im = lire_photo(mots[1]);
    if (im.rvb) {                       /* une fenetre a sa taille, ou plus petite, a sa forme */
        int l = im.l, h = im.h;
        if (l > L_MAX) { h = h * L_MAX / l; l = L_MAX; }
        if (h > H_MAX_) { l = l * H_MAX_ / h; h = H_MAX_; }
        lf = (l < 240 ? 240 : l) + 2 * MARGE;
        hf = (h < 100 ? 100 : h) + 2 * MARGE + H_BAS;
    }
    XSetWindowAttributes sa = { 0 };
    sa.background_pixmap = None;
    sa.event_mask = ExposureMask | KeyPressMask | ButtonPressMask | StructureNotifyMask;
    fen = XCreateWindow(d, RootWindow(d, ecran), 0, 0, (unsigned)lf, (unsigned)hf, 0, CopyFromParent, InputOutput, CopyFromParent, CWBackPixmap | CWEventMask, &sa);
    char nom[] = "image.exe", classe[] = "LexOS";       /* en .exe : lexos-fenetres la range du cote Wine */
    XClassHint ch = { nom, classe };
    XWMHints wm = { 0 };
    wm.flags = InputHint;
    wm.input = True;
    Xutf8SetWMProperties(d, fen, "Image", "Image", NULL, 0, NULL, &wm, &ch);
    Atom a_fermer = XInternAtom(d, "WM_DELETE_WINDOW", False);
    XSetWMProtocols(d, fen, &a_fermer, 1);
    dessin = XftDrawCreate(d, fen, visuel, cmap);
    lister(mots[1]);
    ouvrir(mots[1]);
    XMapWindow(d, fen);
    for (;;) {
        int refaire = 0;
        do {
            XEvent e;
            XNextEvent(d, &e);
            if (e.type == Expose) refaire = 1;
            else if (e.type == ConfigureNotify && (e.xconfigure.width != lf || e.xconfigure.height != hf)) { lf = e.xconfigure.width; hf = e.xconfigure.height; refaire = 1; }
            else if (e.type == ClientMessage && (Atom)e.xclient.data.l[0] == a_fermer) return 0;
            else if (e.type == ButtonPress && (e.xbutton.button == Button4 || e.xbutton.button == Button5)) { aller(e.xbutton.button == Button5 ? 1 : -1); refaire = 1; }
            else if (e.type == KeyPress) {
                KeySym k = XLookupKeysym(&e.xkey, 0);
                if (k == XK_Escape) return 0;
                if (k == XK_Right || k == XK_space) aller(1);
                if (k == XK_Left) aller(-1);
                refaire = 1;
            }
        } while (XPending(d));
        if (refaire) dessiner();
    }
}
