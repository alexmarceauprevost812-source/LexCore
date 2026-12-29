/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - les petits messages du cote Wine (lexos-message). Un seul programme, deux roles :
 *   lexos-message                          : montre les messages (lance avec le bureau) ;
 *   lexos-message <icone> <titre> [texte]  : en envoie un, puis s'arrete. Il rend 1 si personne
 *                                            n'est la pour le montrer.
 * Un message glisse du bord droit, en bas ; son icone bouge (vie.h) ; il repart tout seul
 * apres 5 secondes. Il attend si la souris est dessus, et un clic le renvoie. Trois a la fois,
 * les autres attendent leur tour. Du cote Linux, ils attendent qu'on revienne ; sauf ceux
 * envoyes avec -ici (lexos-message -ici <icone> <titre> [texte]) : ceux-la se montrent du cote
 * ou l'on est, et du cote Linux ils se placent entre les tuiles et la barre "chercher".
 * Il ne prend ni le clavier ni la souris ailleurs que chez lui. Au repos, il dort.
 * Le chemin : la propriete _LEXOS_MESSAGE de la racine. On y ajoute une ligne (icone, titre et
 * texte, separes par des tabulations) ; le lecteur la prend et l'efface d'un seul geste. */
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/cursorfont.h>
#include <X11/Xft/Xft.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "commun.h"
#include "dessin.h"
#include "vie.h"

#define L        318
#define H        72
#define LIBRE    72      /* au bord droit : la place des favoris */
#define BAS      (H_BARRE + 12)          /* au-dessus de la barre ; les icones du bureau sont en haut */
#define LIBRE_LINUX 84                   /* du cote Linux : la place du dock */
#define BAS_LINUX   106                  /* et au-dessus de la barre "chercher" */
#define ECART    8
#define ICONE    40
#define PLACES   3
#define MAX_FILE 16
#define GLISSE   320     /* arriver, ou repartir (ms) */
#define RESTE    5000
#define LIRE_MAX 65536   /* de quoi lire, en mots de 4 octets */

struct message { char icone[64], titre[96], texte[192]; int partout; };     /* partout : envoye avec -ici */
static struct message file[MAX_FILE];
static int nb_file;

enum { VIDE, ARRIVE, LA, REPART };
static struct place {
    Window w;
    Pixmap image;
    XftDraw *dessin;
    struct message m;
    struct icone icone;
    struct vie vie;
    int etat, ou_vie, dessus, reste;    /* reste : le temps qu'il lui reste a etre la (ms) */
    long debut;
} places[PLACES];

static Display *d;
static int ecran, largeur, hauteur, montree;
static Window racine;
static Atom a_message, a_lecteur, a_cote, a_utf8;
static XftFont *police, *grasse;
static XftColor blanc, pale;

static int erreur(Display *dd, XErrorEvent *e) { (void)dd; (void)e; return 0; }

/* ---- envoyer ---- */

static int envoyer(int partout, const char *icone, const char *titre, const char *texte) {
    char ligne[400];
    XWindowAttributes at;
    Window lecteur = (Window)lire_nombre(d, racine, a_lecteur, XA_WINDOW, None);
    if (lecteur == None || !XGetWindowAttributes(d, lecteur, &at)) return 1;
    int n = snprintf(ligne, sizeof ligne - 1, "%s%.60s\t%.90s\t%.180s", partout ? "!" : "", icone, titre, texte);
    int tabs = 0;
    for (char *p = ligne; *p; p++) {                    /* rien d'autre que nos deux tabulations */
        if (*p == '\t' && ++tabs <= 2) continue;
        if ((unsigned char)*p < ' ') *p = ' ';
    }
    ligne[n++] = '\n';
    XChangeProperty(d, racine, a_message, a_utf8, 8, PropModeAppend, (unsigned char *)ligne, n);
    XSync(d, False);
    return 0;
}

/* ---- recevoir ---- */

/* Coupe un texte a `place` octets, jamais au milieu d'une lettre accentuee. */
static void copier(char *but, size_t place, const char *de) {
    size_t n = strlen(de);
    if (n >= place) { n = place - 1; while (n > 0 && ((unsigned char)de[n] & 0xC0) == 0x80) n--; }
    memcpy(but, de, n);
    but[n] = 0;
}

static void recevoir(void) {
    Atom type; int format; unsigned long n, reste; unsigned char *v = NULL;
    if (XGetWindowProperty(d, racine, a_message, 0, LIRE_MAX, True, a_utf8, &type, &format, &n, &reste, &v) != Success || !v) return;
    if (type == a_utf8 && format == 8) {
        char *suite = NULL;
        for (char *l = strtok_r((char *)v, "\n", &suite); l; l = strtok_r(NULL, "\n", &suite)) {
            char *titre = strchr(l, '\t'), *texte = titre ? strchr(titre + 1, '\t') : NULL;
            if (!texte || nb_file == MAX_FILE) continue;
            *titre++ = 0;
            *texte++ = 0;
            struct message *m = &file[nb_file++];
            m->partout = *l == '!';
            if (m->partout) l++;
            copier(m->icone, sizeof m->icone, strchr(l, '/') ? "" : l);      /* un nom, pas un chemin */
            copier(m->titre, sizeof m->titre, titre);
            copier(m->texte, sizeof m->texte, texte);
        }
    }
    XFree(v);
}

/* ---- dessiner ---- */

static int largeur_texte(XftFont *f, const char *t, int n) {
    XGlyphInfo g;
    XftTextExtentsUtf8(d, f, (const FcChar8 *)t, n, &g);
    return g.xOff;
}

/* Ecrit une ligne d'au plus l points ; coupee, elle finit par des points de suspension. */
static void ecrire(XftDraw *ou, XftFont *f, const XftColor *c, int x, int y, int l, const char *t) {
    char court[256];
    int n = (int)strlen(t);
    if (largeur_texte(f, t, n) > l) {
        do {
            while (n > 0 && ((unsigned char)t[n - 1] & 0xC0) == 0x80) n--;
            if (n > 0) n--;
            snprintf(court, sizeof court, "%.*s…", n, t);
        } while (n > 0 && largeur_texte(f, court, (int)strlen(court)) > l);
        t = court;
        n = (int)strlen(court);
    }
    XftDrawStringUtf8(ou, c, f, x, y, (const FcChar8 *)t, n);
}

/* Le texte, sur deux lignes au plus, coupees entre deux mots. */
static void ecrire_texte(XftDraw *ou, int x, int y, int l, const char *t) {
    char premiere[200];
    int coupe = 0, n = (int)strlen(t);
    if (largeur_texte(police, t, n) > l)
        for (int i = 1; i < n; i++) if (t[i] == ' ' && largeur_texte(police, t, i) <= l) coupe = i;
    if (!coupe) { ecrire(ou, police, &pale, x, y + 6, l, t); return; }
    snprintf(premiere, sizeof premiere, "%.*s", coupe, t);
    ecrire(ou, police, &pale, x, y, l, premiere);
    ecrire(ou, police, &pale, x, y + 15, l, t + coupe + 1);
}

static void dessiner(struct place *p) {
    static unsigned char points[L * H * 3];
    struct toile t = { L, H, points };
    for (int y = 0; y < H; y++)
        for (int x = 0; x < L; x++) {
            unsigned char *q = points + (y * L + x) * 3;
            int bord = !x || !y || x == L - 1 || y == H - 1 || x < 4;
            q[0] = bord ? 0xff : 0x13; q[1] = bord ? 0x6a : 0x14; q[2] = bord ? 0 : 0x18;
        }
    if (p->icone.rvba) poser_vivante(&t, &p->icone, &p->vie, p->ou_vie, 16, (H - ICONE) / 2 + 2, 0, H, 255);
    envoyer_toile(d, &t, p->image, DefaultGC(d, ecran));
    int x = p->icone.rvba ? 16 + ICONE + 14 : 18, l = L - x - 12;
    if (police && grasse) {
        ecrire(p->dessin, grasse, &blanc, x, *p->m.texte ? 25 : 41, l, p->m.titre);
        if (*p->m.texte) ecrire_texte(p->dessin, x, 43, l, p->m.texte);
    }
    XCopyArea(d, p->image, p->w, DefaultGC(d, ecran), 0, 0, L, H, 0, 0);
}

/* ---- la vie d'un message ---- */

static int visible(const struct message *m) { return montree || m->partout; }
static int prochain(void) {             /* le premier de la file qu'on peut montrer de ce cote ; -1 : aucun */
    for (int k = 0; k < nb_file; k++) if (visible(&file[k])) return k;
    return -1;
}
static int y_de(int i) { return hauteur - (montree ? BAS : BAS_LINUX) - H - i * (H + ECART); }     /* le premier en bas */

static void placer(int i, long t) {
    struct place *p = &places[i];
    int fin = largeur - (montree ? LIBRE : LIBRE_LINUX) - L, x = fin;
    if (p->etat != LA) {
        long passe = t - p->debut;
        int k = passe >= GLISSE ? 0 : 256 - (int)(passe * 256 / GLISSE);            /* 256 au depart, 0 a la fin */
        if (p->etat == ARRIVE) x = fin + (largeur - fin) * (k * k / 256) / 256;     /* vite, puis doux */
        else { k = 256 - k; x = fin + (largeur - fin) * (k * k / 256) / 256; }      /* doux, puis vite */
    }
    XMoveWindow(d, p->w, x, y_de(i));
}

static void commencer(int i, long t, int k) {
    struct place *p = &places[i];
    char chemin[160];
    p->m = file[k];
    nb_file--;
    memmove(file + k, file + k + 1, (size_t)(nb_file - k) * sizeof *file);
    free(p->icone.rvba);
    p->icone.rvba = NULL;
    oublier_vie(&p->vie);
    if (*p->m.icone) {
        snprintf(chemin, sizeof chemin, ICONES "%s.pam", p->m.icone);
        p->icone = lire_icone(chemin, ICONE);
        lire_vie(&p->vie, p->m.icone, ICONE);
    }
    p->etat = ARRIVE;
    p->ou_vie = p->dessus = 0;
    p->reste = RESTE;
    p->debut = t;
    placer(i, t);
    XMapRaised(d, p->w);
    dessiner(p);
}

static void renvoyer(struct place *p, long t) {
    if (p->etat != ARRIVE && p->etat != LA) return;
    p->etat = REPART;
    p->debut = t;
}

/* Fait avancer tout le monde de `ms` ; rend dans combien de temps revenir (-1 : jamais). */
static int avancer(long t, long ms) {
    int dormir = -1;
    for (int i = 0; i < PLACES; i++) {
        struct place *p = &places[i];
        int k = p->etat == VIDE ? prochain() : -1;
        if (k >= 0) commencer(i, t, k);
        if (p->etat == VIDE || !visible(&p->m)) continue;
        if (p->etat == ARRIVE || p->etat == REPART) {
            placer(i, t);
            if (t - p->debut >= GLISSE) {
                if (p->etat == ARRIVE) p->etat = LA;
                else {
                    p->etat = VIDE;
                    XUnmapWindow(d, p->w);
                    if (prochain() >= 0) dormir = 1;
                    continue;
                }
            }
            dormir = VIE_MS;
        }
        if (p->etat == LA) {
            if (avancer_vie(&p->ou_vie, 1, ms)) { dessiner(p); dormir = VIE_MS; }
            if (!p->dessus) {
                p->reste -= (int)ms;
                if (p->reste <= 0) { renvoyer(p, t); dormir = VIE_MS; }
                else if (dormir < 0 || dormir > p->reste) dormir = p->reste;
            }
        }
    }
    return dormir;
}

static void suivre_cote(void) {
    int ici = lire_nombre(d, racine, a_cote, XA_CARDINAL, COTE_LINUX) == COTE_WINE;
    if (ici == montree) return;
    montree = ici;
    for (int i = 0; i < PLACES; i++) {
        if (places[i].etat == VIDE) continue;
        if (places[i].m.partout) { placer(i, vie_heure()); continue; }      /* il reste, a sa place de ce cote-ci */
        if (!ici) { XUnmapWindow(d, places[i].w); places[i].dessus = 0; }
        else { places[i].debut = vie_heure(); placer(i, places[i].debut); XMapRaised(d, places[i].w); }
    }
}

static struct place *place_de(Window w) {
    for (int i = 0; i < PLACES; i++) if (places[i].w == w) return &places[i];
    return NULL;
}

int main(int nb, char **mots) {
    d = XOpenDisplay(NULL);
    if (!d) { fprintf(stderr, "lexos-message : pas de serveur X (DISPLAY ?)\n"); return 1; }
    XSetErrorHandler(erreur);
    ecran = DefaultScreen(d);
    racine = RootWindow(d, ecran);
    largeur = DisplayWidth(d, ecran);
    hauteur = DisplayHeight(d, ecran);
    a_message = XInternAtom(d, "_LEXOS_MESSAGE", False);
    a_lecteur = XInternAtom(d, "_LEXOS_MESSAGE_LECTEUR", False);
    a_cote = XInternAtom(d, "_NET_CURRENT_DESKTOP", False);
    a_utf8 = XInternAtom(d, "UTF8_STRING", False);
    int partout = nb > 1 && !strcmp(mots[1], "-ici");
    if (partout) { mots++; nb--; }
    if (nb == 2 || (partout && nb < 3)) { fprintf(stderr, "Usage : lexos-message [[-ici] <icone> <titre> [texte]]\n"); return 2; }
    if (nb > 2) return envoyer(partout, mots[1], mots[2], nb > 3 ? mots[3] : "");

    XWindowAttributes at;
    Window autre = (Window)lire_nombre(d, racine, a_lecteur, XA_WINDOW, None);
    if (autre != None && XGetWindowAttributes(d, autre, &at)) { fprintf(stderr, "lexos-message : deja lance\n"); return 1; }

    Visual *visuel = DefaultVisual(d, ecran);
    Colormap cmap = DefaultColormap(d, ecran);
    police = XftFontOpenName(d, ecran, "DejaVu Sans:pixelsize=12");
    grasse = XftFontOpenName(d, ecran, "DejaVu Sans:bold:pixelsize=13");
    if (!police || !grasse) fprintf(stderr, "lexos-message : police DejaVu introuvable\n");
    XftColorAllocName(d, visuel, cmap, "#ffffff", &blanc);
    XftColorAllocName(d, visuel, cmap, "#b4b8c0", &pale);
    XSetWindowAttributes sa = { 0 };
    sa.override_redirect = True;                        /* ni cadre, ni clavier */
    sa.background_pixmap = None;
    sa.cursor = XCreateFontCursor(d, XC_left_ptr);
    sa.event_mask = ExposureMask | ButtonPressMask | EnterWindowMask | LeaveWindowMask;
    for (int i = 0; i < PLACES; i++) {
        struct place *p = &places[i];
        p->w = XCreateWindow(d, racine, largeur, y_de(i), L, H, 0, CopyFromParent, InputOutput, CopyFromParent,
                             CWOverrideRedirect | CWBackPixmap | CWCursor | CWEventMask, &sa);
        XStoreName(d, p->w, "lexos-message");
        p->image = XCreatePixmap(d, racine, L, H, (unsigned)DefaultDepth(d, ecran));
        p->dessin = XftDrawCreate(d, p->image, visuel, cmap);
    }
    XSelectInput(d, racine, PropertyChangeMask);
    XChangeProperty(d, racine, a_lecteur, XA_WINDOW, 32, PropModeReplace, (unsigned char *)&places[0].w, 1);
    suivre_cote();
    recevoir();

    long avant = vie_heure();
    int endormi = 1;                    /* on n'attendait que des evenements : ce temps-la ne compte pas */
    for (;;) {
        while (XPending(d)) {
            XEvent e;
            XNextEvent(d, &e);
            struct place *p = place_de(e.xany.window);
            switch (e.type) {
            case Expose:
                if (p && !e.xexpose.count && p->etat != VIDE) XCopyArea(d, p->image, p->w, DefaultGC(d, ecran), 0, 0, L, H, 0, 0);
                break;
            case EnterNotify:
            case LeaveNotify:
                if (p) p->dessus = e.type == EnterNotify;
                break;
            case ButtonPress:
                if (p) renvoyer(p, vie_heure());
                break;
            case PropertyNotify:
                if (e.xproperty.atom == a_cote) suivre_cote();
                if (e.xproperty.atom == a_message && e.xproperty.state == PropertyNewValue) recevoir();
                break;
            default:
                break;
            }
        }
        long t = vie_heure();
        int dormir = avancer(t, endormi ? 0 : t - avant);
        avant = t;
        endormi = dormir < 0;
        XFlush(d);
        if (XEventsQueued(d, QueuedAlready)) continue;  /* deja lus par Xlib : poll ne les verrait pas */
        struct pollfd f = { ConnectionNumber(d), POLLIN, 0 };
        if (poll(&f, 1, dormir) > 0 && (f.revents & (POLLERR | POLLHUP))) return 0;
    }
}
