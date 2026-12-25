/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - le gestionnaire de fenetres (lexos-fenetres).
 * Chaque fenetre recoit un cadre : une barre de titre (DejaVu lisse, Xft) avec les
 * boutons Reduire, Agrandir et Fermer. Un clic n'importe ou dans une fenetre lui donne le
 * clavier et la passe devant, puis le clic est rejoue a l'application (le cadre
 * l'attrape en mode synchrone, XAllowEvents(ReplayPointer)). Tirer la barre de titre
 * deplace la fenetre ; tirer un bord ou un coin change sa taille. Ce que l'ICCCM demande a un gestionnaire : WM_STATE,
 * WM_DELETE_WINDOW, WM_TAKE_FOCUS, et un ConfigureNotify envoye au programme quand
 * son cadre bouge (Wine en a besoin pour savoir ou sont ses fenetres a l'ecran).
 * La barre des taches et le dock (lexos-barre, lexos-dock-linux : des fenetres de type DOCK)
 * n'ont pas de cadre, restent devant et gardent la place qu'ils reservent
 * (_NET_WM_STRUT) : une fenetre agrandie s'arrete avant eux. On lui parle selon la norme EWMH :
 * _NET_CLIENT_LIST et _NET_ACTIVE_WINDOW sur la racine ; elle demande une fenetre par
 * un message _NET_ACTIVE_WINDOW, et la reduit par WM_CHANGE_STATE. Ce qui montre les fenetres
 * est le dock du cote Linux, la barre du cote Wine ; sans lui, rien ne peut etre reduit de ce
 * cote (la fenetre ne pourrait plus revenir). La barre ne prend de la place que du cote Wine.
 * Les deux cotes de LexOS : les programmes Linux d'un cote, ceux de Wine de l'autre (leur
 * WM_CLASS finit par ".exe"). On n'en voit qu'un a la fois ; Ctrl+Alt+L, ou
 * Ctrl+Alt+W (quand le Windows de l'hote garde le premier pour lui), ou un message
 * _NET_CURRENT_DESKTOP, passe a l'autre. Une fenetre qui s'ouvre amene de son cote.
 * Usage : lexos-fenetres */
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/XKBlib.h>
#include <X11/keysym.h>
#include <X11/cursorfont.h>
#include <X11/Xft/Xft.h>
#include "commun.h"
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#define TITRE   24      /* hauteur de la barre de titre */
#define BORD    4       /* bord autour du programme (assez large pour le tirer) */
#define COIN    16      /* pres d'un coin, on tire les deux bords */
#define BOUTON  18      /* cote d'un bouton de la barre de titre */
#define MARGE   3

struct client {
    int bureau;             /* du cote Wine : celui ou elle est nee */
    Window fen, cadre;
    int x, y;               /* le cadre, sur l'ecran */
    int l, h;               /* le programme (sans le cadre) */
    int agrandi, ax, ay, al, ah;   /* la place d'avant, pour revenir */
    int cote;               /* COTE_LINUX ou COTE_WINE */
    int reduit;             /* cachee : seulement un bouton dans la barre */
    unsigned long tour;     /* quand elle a eu le clavier : la plus recente le reprend */
    int ignorer_unmap;      /* les UnmapNotify que nous avons causes */
    int accepte_clavier;    /* WM_HINTS input (vrai si absent) */
    int prend_focus;        /* WM_TAKE_FOCUS */
    int sait_fermer;        /* WM_DELETE_WINDOW */
    char titre[256];
    XftDraw *dessin;
    struct client *suivant;
};

static Display *d;
static int ecran, largeur_ecran, hauteur_ecran;
static Window racine;
static struct client *clients, *actif;
static XftFont *police;
static XftColor texte;
static unsigned long c_actif, c_inactif, c_bouton, c_bouton_inactif, c_trait;
static Atom a_protocoles, a_fermer, a_focus, a_etat, a_nom_net, a_changer_etat;
static Atom a_liste, a_active, a_type, a_type_barre, a_cote, a_cote_fen;
static int cote_actif = COTE_LINUX;
/* Les bureaux du cote Wine (le cote Linux n'en a qu'un). _LEXOS_BUREAU_WINE sur la racine : celui qu'on
 * voit, ecrit par lexos-barre ; sur une fenetre : le sien, ecrit ici ; en message a la racine : « range
 * cette fenetre la ». _LEXOS_NB_BUREAUX_WINE : combien il y en a. _NET_CURRENT_DESKTOP reste aux deux mondes. */
static Atom a_bureau, a_nb_bureaux;
static int bureau_actif;
static KeyCode touche_cote, touche_wine;        /* L et W, avec Ctrl et Alt */
static int touche_tenue;        /* une touche tenue ne change de cote qu'une fois */
#define MAX_DOCKS 4
static struct { Window w; int droite, bas; } docks[MAX_DOCKS];      /* la barre et le dock, et leur place reservee */
static Window barre;            /* la barre des taches (celle qui est en bas), None sans elle */
static int hauteur_barre, largeur_dock;
static unsigned long tours;
static int autre_gestionnaire;
static int cascade_x = 60, cascade_y = 116;      /* sous le logo */

/* tirer une fenetre */
static struct client *tire;
static int tire_dx, tire_dy;
/* ... ou ses bords (0 : on la deplace) : la souris au depart en (tire_dx, tire_dy) */
#define GAUCHE 1
#define DROITE 2
#define HAUT   4
#define BAS    8
static int tire_bords, tire_x, tire_y, tire_l, tire_h;
static Cursor curseurs[16];
static struct client *montre;       /* le cadre qui montre un curseur de bord */
static int montre_bords;

static int erreur_depart(Display *dd, XErrorEvent *e) {
    (void)dd;
    if (e->error_code == BadAccess) autre_gestionnaire = 1;
    return 0;
}

static int erreur(Display *dd, XErrorEvent *e) {
    (void)dd; (void)e;          /* une fenetre peut disparaitre a tout moment : on continue */
    return 0;
}

static struct client *trouver(Window w) {
    for (struct client *c = clients; c; c = c->suivant)
        if (c->fen == w || c->cadre == w) return c;
    return NULL;
}

static void lire_protocoles(struct client *c) {
    Atom *p; int n;
    c->prend_focus = c->sait_fermer = 0;
    if (XGetWMProtocols(d, c->fen, &p, &n)) {
        for (int i = 0; i < n; i++) {
            if (p[i] == a_fermer) c->sait_fermer = 1;
            if (p[i] == a_focus) c->prend_focus = 1;
        }
        XFree(p);
    }
    c->accepte_clavier = 1;
    XWMHints *h = XGetWMHints(d, c->fen);
    if (h) {
        if (h->flags & InputHint) c->accepte_clavier = h->input;
        XFree(h);
    }
}

static int largeur_cadre(struct client *c) { return c->l + 2 * BORD; }

static int hauteur_utile(int cote) { return hauteur_ecran - (cote == COTE_WINE ? hauteur_barre : 0); }
static int largeur_utile(void) { return largeur_ecran - largeur_dock; }

/* Une fenetre reduite de ce cote a-t-elle ou revenir ? */
static int peut_reduire(int cote) { return cote == COTE_WINE ? barre != None : largeur_dock > 0; }

/* les boutons, de droite a gauche : Fermer (0), Agrandir (1), Reduire (2, si elle peut revenir) */
static int nb_boutons(struct client *c) { return peut_reduire(c->cote) ? 3 : 2; }

static int bouton_x(struct client *c, int rang) {
    return largeur_cadre(c) - BORD - MARGE - BOUTON - rang * (BOUTON + MARGE);
}

static void dessiner(struct client *c) {
    int lui = (c == actif);
    GC gc = DefaultGC(d, ecran);
    int lc = largeur_cadre(c), hc = c->h + TITRE + BORD;
    /* la barre de titre et les trois bords seulement : le cadre n'a pas de fond, pour ne pas
     * devenir un grand rectangle orange a l'instant ou le programme retire sa fenetre */
    XSetForeground(d, gc, lui ? c_actif : c_inactif);
    XFillRectangle(d, c->cadre, gc, 0, 0, (unsigned)lc, TITRE);
    XFillRectangle(d, c->cadre, gc, 0, TITRE, BORD, (unsigned)(hc - TITRE));
    XFillRectangle(d, c->cadre, gc, lc - BORD, TITRE, BORD, (unsigned)(hc - TITRE));
    XFillRectangle(d, c->cadre, gc, 0, hc - BORD, (unsigned)lc, BORD);
    int y0 = (TITRE - BOUTON) / 2;
    for (int rang = 0; rang < nb_boutons(c); rang++) {
        int bx = bouton_x(c, rang);
        XSetForeground(d, gc, lui ? c_bouton : c_bouton_inactif);
        XFillRectangle(d, c->cadre, gc, bx, y0, BOUTON, BOUTON);
        XSetForeground(d, gc, c_trait);
        XSetLineAttributes(d, gc, 2, LineSolid, CapButt, JoinMiter);
        if (rang == 0) {          /* Fermer : une croix */
            XDrawLine(d, c->cadre, gc, bx + 5, y0 + 5, bx + BOUTON - 6, y0 + BOUTON - 6);
            XDrawLine(d, c->cadre, gc, bx + BOUTON - 6, y0 + 5, bx + 5, y0 + BOUTON - 6);
        } else if (rang == 1) {   /* Agrandir : un carre */
            XDrawRectangle(d, c->cadre, gc, bx + 4, y0 + 4, BOUTON - 9, BOUTON - 9);
        } else {                  /* Reduire : un trait en bas */
            XDrawLine(d, c->cadre, gc, bx + 4, y0 + BOUTON - 5, bx + BOUTON - 4, y0 + BOUTON - 5);
        }
        XSetLineAttributes(d, gc, 0, LineSolid, CapButt, JoinMiter);
    }
    if (police && c->dessin && c->titre[0]) {
        int place = bouton_x(c, nb_boutons(c) - 1) - 8 - MARGE;
        XRectangle zone = { 8, 0, (unsigned short)(place > 0 ? place : 0), TITRE };
        XftDrawSetClipRectangles(c->dessin, 0, 0, &zone, 1);
        int base = (TITRE + police->ascent - police->descent) / 2;
        XftDrawStringUtf8(c->dessin, &texte, police, 8, base, (const FcChar8 *)c->titre, (int)strlen(c->titre));
    }
}

static void envoyer_configure(struct client *c) {
    XConfigureEvent e = { 0 };
    e.type = ConfigureNotify;
    e.display = d;
    e.event = c->fen;
    e.window = c->fen;
    e.x = c->x + BORD;
    e.y = c->y + TITRE;
    e.width = c->l;
    e.height = c->h;
    e.border_width = 0;
    e.above = None;
    e.override_redirect = False;
    XSendEvent(d, c->fen, False, StructureNotifyMask, (XEvent *)&e);
}

static void placer(struct client *c) {
    XMoveResizeWindow(d, c->cadre, c->x, c->y, (unsigned)largeur_cadre(c), (unsigned)(c->h + TITRE + BORD));
    XMoveResizeWindow(d, c->fen, BORD, TITRE, (unsigned)c->l, (unsigned)c->h);
    envoyer_configure(c);
}

static void etat_wm(struct client *c, long etat) {
    long v[2] = { etat, None };
    XChangeProperty(d, c->fen, a_etat, a_etat, 32, PropModeReplace, (unsigned char *)v, 2);
}

static void attraper_clics(struct client *c) {     /* un clic dans une fenetre sans clavier */
    XGrabButton(d, AnyButton, AnyModifier, c->fen, False, ButtonPressMask, GrabModeSync, GrabModeAsync, None, None);
}

/* _NET_CLIENT_LIST : les fenetres, de la plus ancienne a la plus recente */
static void publier_liste(void) {
    int n = 0;
    for (struct client *c = clients; c; c = c->suivant) n++;
    Window *liste = calloc((size_t)n + 1, sizeof *liste);
    if (!liste) return;
    int i = n;
    for (struct client *c = clients; c; c = c->suivant) liste[--i] = c->fen;
    XChangeProperty(d, racine, a_liste, XA_WINDOW, 32, PropModeReplace, (unsigned char *)liste, n);
    free(liste);
}

/* Est-elle a l'ecran en ce moment ? Du bon cote et, pour Wine, du bon bureau. */
static int est_ici(const struct client *c) { return c->cote == cote_actif && (c->cote != COTE_WINE || c->bureau == bureau_actif); }

static void montrer(struct client *c) {        /* une fenetre reduite revient */
    c->reduit = 0;
    XMapWindow(d, c->fen);
    if (est_ici(c)) XMapWindow(d, c->cadre);
    etat_wm(c, NormalState);
}

static void publier_nombre(Window w, Atom prop, unsigned long n) {
    XChangeProperty(d, w, prop, XA_CARDINAL, 32, PropModeReplace, (unsigned char *)&n, 1);
}

/* Montrer l'autre cote : seuls les cadres bougent. Les programmes ne sont pas reduits, et
 * Wine n'a donc rien a refaire au retour. Le clavier est donne ensuite, par l'appelant. */
/* Les cadres de ce cote et de ce bureau paraissent, les autres se cachent. */
static void montrer_fenetres(void) {
    if (tire) { tire = NULL; XUngrabPointer(d, CurrentTime); }
    for (struct client *c = clients; c; c = c->suivant) {
        if (est_ici(c) && !c->reduit) XMapWindow(d, c->cadre);
        else XUnmapWindow(d, c->cadre);
    }
}

static void montrer_cote(int cote) {
    cote_actif = cote;
    Pixmap image = lire_nombre(d, racine, XInternAtom(d, cote == COTE_WINE ? FOND_WINE : FOND_LINUX, False), XA_PIXMAP, None);
    if (image != None) XSetWindowBackgroundPixmap(d, racine, image);
    montrer_fenetres();
    XClearWindow(d, racine);
    publier_nombre(racine, a_cote, (unsigned long)cote);
}

/* Wine donne a ses fenetres le nom du programme : "notepad.exe" */
static int lire_cote(Window w) {
    XClassHint h = { NULL, NULL };
    int cote = COTE_LINUX;
    if (!XGetClassHint(d, w, &h)) return cote;
    size_t n = h.res_name ? strlen(h.res_name) : 0;
    if (n > 4 && !strcasecmp(h.res_name + n - 4, ".exe")) cote = COTE_WINE;
    if (h.res_name) XFree(h.res_name);
    if (h.res_class) XFree(h.res_class);
    return cote;
}

/* "Prends le clavier" (WM_TAKE_FOCUS), pour les programmes qui le demandent */
static void offrir_clavier(struct client *c) {
    XClientMessageEvent m = { 0 };
    m.type = ClientMessage;
    m.window = c->fen;
    m.message_type = a_protocoles;
    m.format = 32;
    m.data.l[0] = (long)a_focus;
    m.data.l[1] = CurrentTime;
    XSendEvent(d, c->fen, False, NoEventMask, (XEvent *)&m);
}

/* Une fenetre qui revient et qui prend le clavier elle-meme (Wine) le perdrait :
 *  - Wine se croit encore reduit le temps de traiter son retour, et ignore WM_TAKE_FOCUS :
 *    on le lui offre donc encore, tous les RAPPEL_MS, jusqu'a ce qu'il l'ait pris ;
 *  - il a active sa fenetre pendant qu'elle etait encore reduite, et la zone de texte du
 *    Bloc-notes n'a pas pu recevoir le clavier. Une fois pris, on le lui retire et on le
 *    lui redonne, comme un clic ailleurs puis un retour : cette fois tout suit. */
#define RAPPEL_MS  200
#define RAPPELS    25                 /* 5 secondes au plus */
static struct client *a_rappeler;
static int rappels;
static long rappel_ms;

static long maintenant_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* L'evenement suivant ; en l'attendant, les rappels dus */
static void evenement_suivant(XEvent *e) {
    while (a_rappeler && !XPending(d)) {
        long reste = rappel_ms - maintenant_ms();
        if (reste > 0) {
            struct pollfd p = { ConnectionNumber(d), POLLIN, 0 };
            poll(&p, 1, (int)reste);
            continue;
        }
        if (a_rappeler != actif) { a_rappeler = NULL; break; }
        Window w; int retour;
        XGetInputFocus(d, &w, &retour);
        int pris = (w == a_rappeler->fen);
        if (pris) XSetInputFocus(d, PointerRoot, RevertToPointerRoot, CurrentTime);
        offrir_clavier(a_rappeler);
        rappel_ms = maintenant_ms() + RAPPEL_MS;
        if (pris || --rappels == 0) a_rappeler = NULL;
    }
    XNextEvent(d, e);
}

static void donner_focus(struct client *c) {
    struct client *avant = actif;
    Window w = c ? c->fen : None;
    if (c && c->cote == COTE_WINE && c->bureau != bureau_actif) {       /* on va la voir dans son bureau */
        bureau_actif = c->bureau;
        publier_nombre(racine, a_bureau, (unsigned long)bureau_actif);
        if (c->cote == cote_actif) montrer_fenetres();
    }
    if (c && c->cote != cote_actif) montrer_cote(c->cote);
    actif = c;
    XChangeProperty(d, racine, a_active, XA_WINDOW, 32, PropModeReplace, (unsigned char *)&w, 1);
    if (c) {
        c->tour = ++tours;
        if (c->reduit) {
            montrer(c);
            if (c->prend_focus && !c->accepte_clavier) { a_rappeler = c; rappels = RAPPELS; rappel_ms = maintenant_ms() + RAPPEL_MS; }
        }
    }
    if (avant && avant != c) { attraper_clics(avant); dessiner(avant); }
    if (!c) { XSetInputFocus(d, PointerRoot, RevertToPointerRoot, CurrentTime); return; }
    XUngrabButton(d, AnyButton, AnyModifier, c->fen);    /* celle qui a le clavier recoit ses clics directement */
    XRaiseWindow(d, c->cadre);
    for (int i = 0; i < MAX_DOCKS; i++) if (docks[i].w) XRaiseWindow(d, docks[i].w);
    if (c->accepte_clavier) XSetInputFocus(d, c->fen, RevertToPointerRoot, CurrentTime);
    if (c->prend_focus) offrir_clavier(c);
    dessiner(c);
}

/* le clavier a la derniere qui l'a eu, parmi celles qu'on voit (de ce cote-ci) */
static void focus_suivant(void) {
    struct client *choix = NULL;
    for (struct client *c = clients; c; c = c->suivant)
        if (!c->reduit && est_ici(c) && (!choix || c->tour > choix->tour)) choix = c;
    donner_focus(choix);
}

static void changer_cote(int cote) {
    if (cote == cote_actif || (cote != COTE_LINUX && cote != COTE_WINE)) return;
    montrer_cote(cote);
    focus_suivant();
}

static int bureau_valide(unsigned long n) {
    unsigned long nb = lire_nombre(d, racine, a_nb_bureaux, XA_CARDINAL, 4);
    return n < (nb < 1 || nb > 32 ? 4 : nb);
}

/* La barre a change de bureau. Un numero qui n'existe pas : on remet le notre, pour qu'elle voie comme nous. */
static void changer_bureau(unsigned long n) {
    if (n == (unsigned long)bureau_actif) return;
    if (!bureau_valide(n)) { publier_nombre(racine, a_bureau, (unsigned long)bureau_actif); return; }
    bureau_actif = (int)n;
    if (cote_actif != COTE_WINE) return;
    montrer_fenetres();
    focus_suivant();
}

/* La barre range une fenetre dans un autre bureau ; ses boites de dialogue la suivent. */
static void ranger(struct client *c, unsigned long n) {
    if (c->cote != COTE_WINE || !bureau_valide(n) || n == (unsigned long)c->bureau) return;
    for (struct client *b = clients; b; b = b->suivant) {
        Window pour = None;
        if (b != c && !(b->cote == COTE_WINE && XGetTransientForHint(d, b->fen, &pour) && pour == c->fen)) continue;
        b->bureau = (int)n;
        publier_nombre(b->fen, a_bureau, n);
    }
    if (cote_actif == COTE_WINE) montrer_fenetres();
    if (actif && !est_ici(actif)) focus_suivant();
}

static void reduire(struct client *c) {
    if (!peut_reduire(c->cote) || c->reduit) return;
    c->reduit = 1;
    c->ignorer_unmap++;
    XUnmapWindow(d, c->cadre);
    XUnmapWindow(d, c->fen);
    etat_wm(c, IconicState);
    if (tire == c) { tire = NULL; XUngrabPointer(d, CurrentTime); }
    if (actif == c) focus_suivant();
}

/* La barre ou le dock arrive ou s'en va : la place qui reste, et le bouton Reduire. */
static void compter_docks(void) {
    barre = None;
    hauteur_barre = largeur_dock = 0;
    for (int i = 0; i < MAX_DOCKS; i++) {
        if (!docks[i].w) continue;
        if (docks[i].bas > 0) barre = docks[i].w;
        if (docks[i].bas > hauteur_barre) hauteur_barre = docks[i].bas;
        if (docks[i].droite > largeur_dock) largeur_dock = docks[i].droite;
    }
    /* un par cote, et le meme pour les deux : Wine ne lit que le premier, et sa place est la plus petite */
    int h = hauteur_utile(COTE_WINE);
    long place[8] = { 0, 0, largeur_utile(), h, 0, 0, largeur_utile(), h };
    XChangeProperty(d, racine, XInternAtom(d, "_NET_WORKAREA", False), XA_CARDINAL, 32, PropModeReplace, (unsigned char *)place, 8);
    for (struct client *c = clients; c; c = c->suivant) {
        if (c->reduit && !peut_reduire(c->cote)) montrer(c);        /* plus de bouton pour la ramener */
        if (c->agrandi) { c->l = largeur_utile() - 2 * BORD; c->h = hauteur_utile(c->cote) - TITRE - BORD; placer(c); }
        dessiner(c);
    }
}

static int numero_dock(Window w) {
    for (int i = 0; i < MAX_DOCKS; i++) if (docks[i].w == w) return i;
    return -1;
}

static void ajouter_dock(Window w, int hauteur) {
    Atom type; int format, i = numero_dock(None); unsigned long n, reste; unsigned char *v = NULL;
    if (i < 0) return;
    docks[i].w = w;
    docks[i].droite = 0;
    docks[i].bas = hauteur;             /* sans _NET_WM_STRUT : une barre en bas */
    if (XGetWindowProperty(d, w, XInternAtom(d, "_NET_WM_STRUT", False), 0, 4, False, XA_CARDINAL, &type, &format, &n, &reste, &v) == Success
        && v && type == XA_CARDINAL && format == 32 && n == 4) {
        docks[i].droite = (int)((long *)v)[1];
        docks[i].bas = (int)((long *)v)[3];
    }
    if (v) XFree(v);
    XSelectInput(d, w, StructureNotifyMask);
    compter_docks();
}

static void gerer(Window w, int deja_la) {
    XWindowAttributes at;
    if (!XGetWindowAttributes(d, w, &at) || at.override_redirect || trouver(w)) return;
    if (deja_la && at.map_state != IsViewable) return;
    if (atome_present(d, w, a_type, a_type_barre)) {
        if (!deja_la) XMapWindow(d, w);
        XRaiseWindow(d, w);
        if (numero_dock(w) < 0) ajouter_dock(w, at.height);
        return;
    }
    struct client *c = calloc(1, sizeof *c);
    if (!c) return;
    c->fen = w;
    c->cote = lire_cote(w);
    publier_nombre(w, a_cote_fen, (unsigned long)c->cote);
    c->bureau = bureau_actif;
    if (c->cote == COTE_WINE) {         /* deja la (on redemarre) : elle garde le sien ; une boite de dialogue : celui de sa fenetre */
        unsigned long garde = deja_la ? lire_nombre(d, w, a_bureau, XA_CARDINAL, (unsigned long)bureau_actif) : (unsigned long)bureau_actif;
        Window pour = None;
        struct client *mere = !deja_la && XGetTransientForHint(d, w, &pour) ? trouver(pour) : NULL;
        if (mere && mere->cote == COTE_WINE) garde = (unsigned long)mere->bureau;
        if (bureau_valide(garde)) c->bureau = (int)garde;
        publier_nombre(w, a_bureau, (unsigned long)c->bureau);
    }
    c->l = at.width;
    c->h = at.height;
    XSizeHints taille; long fournis = 0;
    int position = deja_la || at.x != 0 || at.y != 0;
    if (XGetWMNormalHints(d, w, &taille, &fournis) && (taille.flags & (USPosition | PPosition))) position = 1;
    if (position) {
        c->x = at.x - BORD;
        c->y = at.y - TITRE;
    } else {                       /* en cascade, comme on empile des feuilles */
        c->x = cascade_x;
        c->y = cascade_y;
        cascade_x += 30; cascade_y += 30;
        if (cascade_x > largeur_ecran / 2 || cascade_y > hauteur_ecran / 2) { cascade_x = 60; cascade_y = 116; }
        /* elle reste dans la place libre : le programme pas sous le dock, le cadre pas plus bas que l'ecran */
        int trop_x = c->x + BORD + c->l - largeur_utile(), trop_y = c->y + TITRE + c->h + BORD - hauteur_utile(c->cote);
        if (trop_x > 0) c->x -= trop_x;
        if (trop_y > 0) c->y -= trop_y;
    }
    if (c->x < 0) c->x = 0;
    if (c->y < 0) c->y = 0;
    lire_titre(d, c->fen, c->titre, sizeof c->titre);
    lire_protocoles(c);

    XSetWindowAttributes sa = { 0 };
    sa.background_pixmap = None;           /* pas de fond : dessiner() peint la barre et les bords */
    sa.event_mask = SubstructureRedirectMask | SubstructureNotifyMask | ButtonPressMask | ButtonReleaseMask |
                    ExposureMask | PointerMotionMask | LeaveWindowMask;
    c->cadre = XCreateWindow(d, racine, c->x, c->y, (unsigned)largeur_cadre(c), (unsigned)(c->h + TITRE + BORD), 0,
                             CopyFromParent, InputOutput, CopyFromParent, CWBackPixmap | CWEventMask, &sa);
    c->dessin = XftDrawCreate(d, c->cadre, DefaultVisual(d, ecran), DefaultColormap(d, ecran));
    XSelectInput(d, w, PropertyChangeMask);
    XAddToSaveSet(d, w);
    XSetWindowBorderWidth(d, w, 0);
    if (at.map_state == IsViewable) c->ignorer_unmap++;   /* XReparentWindow va la demapper */
    XReparentWindow(d, w, c->cadre, BORD, TITRE);
    c->suivant = clients;
    clients = c;
    publier_liste();
    attraper_clics(c);
    XMapWindow(d, w);
    if (est_ici(c)) XMapWindow(d, c->cadre);     /* sinon, donner_focus change de cote */
    etat_wm(c, NormalState);
    envoyer_configure(c);
    if (!deja_la) donner_focus(c);
    else dessiner(c);
}

static void oublier(struct client *c, int detruite) {
    struct client **p = &clients;
    while (*p && *p != c) p = &(*p)->suivant;
    if (*p) *p = c->suivant;
    publier_liste();
    if (!detruite) {                /* le programme a retire sa fenetre : on la rend a la racine */
        etat_wm(c, WithdrawnState);
        XReparentWindow(d, c->fen, racine, c->x + BORD, c->y + TITRE);
        XRemoveFromSaveSet(d, c->fen);
    }
    if (c->dessin) XftDrawDestroy(c->dessin);
    XDestroyWindow(d, c->cadre);
    if (tire == c) { tire = NULL; XUngrabPointer(d, CurrentTime); }
    if (montre == c) montre = NULL;
    if (a_rappeler == c) a_rappeler = NULL;
    if (actif == c) {
        actif = NULL;
        focus_suivant();
    }
    free(c);
}

static void fermer(struct client *c) {
    if (c->sait_fermer) {
        XClientMessageEvent m = { 0 };
        m.type = ClientMessage;
        m.window = c->fen;
        m.message_type = a_protocoles;
        m.format = 32;
        m.data.l[0] = (long)a_fermer;
        m.data.l[1] = CurrentTime;
        XSendEvent(d, c->fen, False, NoEventMask, (XEvent *)&m);
    } else {
        XKillClient(d, c->fen);
    }
}

static void agrandir(struct client *c) {
    if (!c->agrandi) {
        c->ax = c->x; c->ay = c->y; c->al = c->l; c->ah = c->h;
        c->x = 0; c->y = 0;
        c->l = largeur_utile() - 2 * BORD;
        c->h = hauteur_utile(c->cote) - TITRE - BORD;
        c->agrandi = 1;
    } else {
        c->x = c->ax; c->y = c->ay; c->l = c->al; c->h = c->ah;
        c->agrandi = 0;
    }
    placer(c);
    dessiner(c);
}

/* Quels bords du cadre sont sous (x, y) ? Pres d'un coin, les deux. */
static int bords_sous(struct client *c, int x, int y) {
    int l = largeur_cadre(c), h = c->h + TITRE + BORD, b = 0;
    if (c->agrandi) return 0;
    if (x < BORD) b |= GAUCHE; else if (x >= l - BORD) b |= DROITE;
    if (y < MARGE) b |= HAUT; else if (y >= h - BORD) b |= BAS;
    if (b & (GAUCHE | DROITE)) { if (y < COIN) b |= HAUT; else if (y >= h - COIN) b |= BAS; }
    if (b & (HAUT | BAS)) { if (x < COIN) b |= GAUCHE; else if (x >= l - COIN) b |= DROITE; }
    return b;
}

static void montrer_curseur(struct client *c, int bords) {
    if (montre == c && montre_bords == bords) return;
    if (montre && montre != c) XUndefineCursor(d, montre->cadre);
    if (bords) XDefineCursor(d, c->cadre, curseurs[bords]); else XUndefineCursor(d, c->cadre);
    montre = c;
    montre_bords = bords;
}

/* La taille que le programme accepte (un terminal : des lettres entieres) */
static void borner(struct client *c, int *l, int *h) {
    XSizeHints t; long fournis = 0;
    int min_l = 100, min_h = 40, pas_l = 1, pas_h = 1, base_l = 0, base_h = 0;
    if (XGetWMNormalHints(d, c->fen, &t, &fournis)) {
        if (t.flags & PMinSize) {
            if (t.min_width > min_l) min_l = t.min_width;
            if (t.min_height > min_h) min_h = t.min_height;
        }
        if (t.flags & PMaxSize) {
            if (t.max_width > 0 && *l > t.max_width) *l = t.max_width;
            if (t.max_height > 0 && *h > t.max_height) *h = t.max_height;
        }
        if (t.flags & PResizeInc) {
            if (t.width_inc > 0) pas_l = t.width_inc;
            if (t.height_inc > 0) pas_h = t.height_inc;
        }
        if (t.flags & PBaseSize) { base_l = t.base_width; base_h = t.base_height; }
        else if (t.flags & PMinSize) { base_l = t.min_width; base_h = t.min_height; }
    }
    if (*l < min_l) *l = min_l + pas_l - 1;
    if (*h < min_h) *h = min_h + pas_h - 1;
    if (*l > base_l) *l -= (*l - base_l) % pas_l;
    if (*h > base_h) *h -= (*h - base_h) % pas_h;
}

static void redimensionner(struct client *c, int x_souris, int y_souris) {
    int dl = x_souris - tire_dx, dh = y_souris - tire_dy, l = tire_l, h = tire_h;
    if (tire_bords & DROITE) l += dl;
    if (tire_bords & GAUCHE) l -= dl;
    if (tire_bords & BAS) h += dh;
    if (tire_bords & HAUT) h -= dh;
    /* ni au-dessus de l'ecran, ni sous la barre des taches */
    if ((tire_bords & HAUT) && h > tire_y + tire_h) h = tire_y + tire_h;
    if ((tire_bords & BAS) && h > hauteur_utile(c->cote) - tire_y - TITRE - BORD) h = hauteur_utile(c->cote) - tire_y - TITRE - BORD;
    int droite = largeur_utile() - tire_x - 2 * BORD;       /* ni sous le dock (sauf si elle y etait deja) */
    if ((tire_bords & DROITE) && l > droite && l > tire_l) l = droite > tire_l ? droite : tire_l;
    borner(c, &l, &h);
    if (l == c->l && h == c->h) return;
    c->l = l;
    c->h = h;
    c->x = tire_bords & GAUCHE ? tire_x + tire_l - l : tire_x;      /* le bord d'en face ne bouge pas */
    c->y = tire_bords & HAUT ? tire_y + tire_h - h : tire_y;
    placer(c);
    dessiner(c);
}

static void clic(XButtonEvent *e) {
    struct client *c = trouver(e->window);
    if (!c) return;
    if (e->window == c->fen) {           /* un clic attrape dans le programme : clavier, devant, puis on le rejoue */
        donner_focus(c);
        XAllowEvents(d, ReplayPointer, e->time);
        return;
    }
    if (e->button != Button1) { donner_focus(c); return; }
    int y0 = (TITRE - BOUTON) / 2;
    for (int rang = 0; rang < nb_boutons(c); rang++) {
        int bx = bouton_x(c, rang);
        if (e->x >= bx && e->x < bx + BOUTON && e->y >= y0 && e->y < y0 + BOUTON) {
            if (rang == 0) fermer(c);
            else if (rang == 1) { donner_focus(c); agrandir(c); }
            else reduire(c);
            return;
        }
    }
    donner_focus(c);
    int bords = e->subwindow == None ? bords_sous(c, e->x, e->y) : 0;
    if (bords) {                           /* tirer un bord ou un coin */
        tire = c;
        tire_bords = bords;
        tire_dx = e->x_root; tire_dy = e->y_root;
        tire_x = c->x; tire_y = c->y; tire_l = c->l; tire_h = c->h;
        XGrabPointer(d, c->cadre, False, ButtonReleaseMask | PointerMotionMask, GrabModeAsync, GrabModeAsync,
                     None, curseurs[bords], e->time);
        return;
    }
    if (e->y < TITRE && !c->agrandi) {     /* tirer la barre de titre */
        tire = c;
        tire_bords = 0;
        tire_dx = e->x_root - c->x;
        tire_dy = e->y_root - c->y;
        XGrabPointer(d, c->cadre, False, ButtonReleaseMask | PointerMotionMask, GrabModeAsync, GrabModeAsync,
                     None, None, e->time);
    }
}

static void demande_config(XConfigureRequestEvent *e) {
    struct client *c = trouver(e->window);
    if (!c || e->window != c->fen) {     /* pas a nous : on fait ce qui est demande */
        XWindowChanges ch = { e->x, e->y, e->width, e->height, e->border_width, e->above, e->detail };
        XConfigureWindow(d, e->window, (unsigned)e->value_mask, &ch);
        return;
    }
    if (e->value_mask & CWWidth) c->l = e->width;
    if (e->value_mask & CWHeight) c->h = e->height;
    if (e->value_mask & CWX) c->x = e->x - BORD;
    if (e->value_mask & CWY) c->y = e->y - TITRE;
    if (c->x < 0) c->x = 0;
    if (c->y < 0) c->y = 0;
    placer(c);
    dessiner(c);
}

int main(void) {
    d = XOpenDisplay(NULL);
    if (!d) { fprintf(stderr, "lexos-fenetres : pas de serveur X (DISPLAY ?)\n"); return 1; }
    ecran = DefaultScreen(d);
    racine = RootWindow(d, ecran);
    largeur_ecran = DisplayWidth(d, ecran);
    hauteur_ecran = DisplayHeight(d, ecran);

    XSetErrorHandler(erreur_depart);
    XSelectInput(d, racine, PropertyChangeMask | SubstructureRedirectMask | SubstructureNotifyMask | ButtonPressMask);
    XSync(d, False);
    if (autre_gestionnaire) {
        fprintf(stderr, "lexos-fenetres : un autre gestionnaire de fenetres tourne deja\n");
        return 1;
    }
    XSetErrorHandler(erreur);

    a_protocoles = XInternAtom(d, "WM_PROTOCOLS", False);
    a_fermer = XInternAtom(d, "WM_DELETE_WINDOW", False);
    a_focus = XInternAtom(d, "WM_TAKE_FOCUS", False);
    a_etat = XInternAtom(d, "WM_STATE", False);
    a_nom_net = XInternAtom(d, "_NET_WM_NAME", False);
    a_changer_etat = XInternAtom(d, "WM_CHANGE_STATE", False);
    a_liste = XInternAtom(d, "_NET_CLIENT_LIST", False);
    a_active = XInternAtom(d, "_NET_ACTIVE_WINDOW", False);
    a_type = XInternAtom(d, "_NET_WM_WINDOW_TYPE", False);
    a_type_barre = XInternAtom(d, "_NET_WM_WINDOW_TYPE_DOCK", False);
    c_actif = couleur(d, "#b84a00");          /* l'orange de LexOS, en plus sombre */
    c_inactif = couleur(d, "#3a3d44");
    c_bouton = couleur(d, "#d96410");
    c_bouton_inactif = couleur(d, "#55585f");
    c_trait = couleur(d, "#ffffff");
    police = XftFontOpenName(d, ecran, "DejaVu Sans:bold:pixelsize=13");
    if (!police) fprintf(stderr, "lexos-fenetres : police DejaVu introuvable, titres sans texte\n");
    XftColorAllocName(d, DefaultVisual(d, ecran), DefaultColormap(d, ecran), "#ffffff", &texte);
    XDefineCursor(d, racine, XCreateFontCursor(d, XC_left_ptr));
    curseurs[GAUCHE] = XCreateFontCursor(d, XC_left_side);
    curseurs[DROITE] = XCreateFontCursor(d, XC_right_side);
    curseurs[HAUT] = XCreateFontCursor(d, XC_top_side);
    curseurs[BAS] = XCreateFontCursor(d, XC_bottom_side);
    curseurs[HAUT | GAUCHE] = XCreateFontCursor(d, XC_top_left_corner);
    curseurs[HAUT | DROITE] = XCreateFontCursor(d, XC_top_right_corner);
    curseurs[BAS | GAUCHE] = XCreateFontCursor(d, XC_bottom_left_corner);
    curseurs[BAS | DROITE] = XCreateFontCursor(d, XC_bottom_right_corner);

    a_cote = XInternAtom(d, "_NET_CURRENT_DESKTOP", False);
    a_cote_fen = XInternAtom(d, "_NET_WM_DESKTOP", False);
    a_bureau = XInternAtom(d, "_LEXOS_BUREAU_WINE", False);
    a_nb_bureaux = XInternAtom(d, "_LEXOS_NB_BUREAUX_WINE", False);
    unsigned long vu = lire_nombre(d, racine, a_bureau, XA_CARDINAL, 0);
    bureau_actif = bureau_valide(vu) ? (int)vu : 0;
    publier_nombre(racine, XInternAtom(d, "_NET_NUMBER_OF_DESKTOPS", False), 2);
    publier_nombre(racine, a_cote, (unsigned long)cote_actif);
    XkbSetDetectableAutoRepeat(d, True, NULL);      /* tenue, la touche ne se "relache" pas */
    touche_cote = XKeysymToKeycode(d, XK_l);
    touche_wine = XKeysymToKeycode(d, XK_w);
    static const unsigned verrous[] = { 0, LockMask, Mod2Mask, LockMask | Mod2Mask };   /* Maj et Num ne genent pas */
    for (int i = 0; i < 4; i++) {
        if (touche_cote) XGrabKey(d, touche_cote, ControlMask | Mod1Mask | verrous[i], racine, True, GrabModeAsync, GrabModeAsync);
        if (touche_wine) XGrabKey(d, touche_wine, ControlMask | Mod1Mask | verrous[i], racine, True, GrabModeAsync, GrabModeAsync);
    }

    publier_liste();

    /* les fenetres deja ouvertes */
    Window r, p, *enfants; unsigned int n;
    if (XQueryTree(d, racine, &r, &p, &enfants, &n)) {
        for (unsigned int i = 0; i < n; i++) gerer(enfants[i], 1);
        if (enfants) XFree(enfants);
    }
    XSetInputFocus(d, PointerRoot, RevertToPointerRoot, CurrentTime);

    for (;;) {
        XEvent e;
        evenement_suivant(&e);
        struct client *c;
        switch (e.type) {
        case MapRequest:
            if ((c = trouver(e.xmaprequest.window))) { XMapWindow(d, c->fen); donner_focus(c); }
            else gerer(e.xmaprequest.window, 0);
            break;
        case ConfigureRequest:
            demande_config(&e.xconfigurerequest);
            break;
        case ClientMessage:         /* la barre (ou une application) demande */
            if (e.xclient.window == racine && e.xclient.message_type == a_cote) { changer_cote((int)e.xclient.data.l[0]); break; }
            if (!(c = trouver(e.xclient.window))) break;
            if (e.xclient.message_type == a_active) donner_focus(c);
            else if (e.xclient.message_type == a_bureau) ranger(c, (unsigned long)e.xclient.data.l[0]);
            else if (e.xclient.message_type == a_changer_etat && e.xclient.data.l[0] == IconicState) reduire(c);
            break;
        case UnmapNotify:
            c = trouver(e.xunmap.window);
            if (c && e.xunmap.window == c->fen) {
                if (c->ignorer_unmap > 0) c->ignorer_unmap--;
                else oublier(c, 0);
            }
            break;
        case DestroyNotify:
            if (e.xdestroywindow.window != None && numero_dock(e.xdestroywindow.window) >= 0) {
                docks[numero_dock(e.xdestroywindow.window)].w = None;
                compter_docks();
                break;
            }
            c = trouver(e.xdestroywindow.window);
            if (c && e.xdestroywindow.window == c->fen) oublier(c, 1);
            break;
        case PropertyNotify:
            if (e.xproperty.window == racine) {
                if (e.xproperty.atom == a_bureau) changer_bureau(lire_nombre(d, racine, a_bureau, XA_CARDINAL, 0));
                break;
            }
            c = trouver(e.xproperty.window);
            if (c && (e.xproperty.atom == XA_WM_NAME || e.xproperty.atom == a_nom_net)) { lire_titre(d, c->fen, c->titre, sizeof c->titre); dessiner(c); }
            else if (c && (e.xproperty.atom == XA_WM_HINTS || e.xproperty.atom == a_protocoles)) lire_protocoles(c);
            break;
        case Expose:
            if (e.xexpose.count == 0 && (c = trouver(e.xexpose.window)) && e.xexpose.window == c->cadre) dessiner(c);
            break;
        case KeyPress:
            if ((e.xkey.keycode == touche_cote || e.xkey.keycode == touche_wine) && !touche_tenue) { touche_tenue = 1; changer_cote(!cote_actif); }
            break;
        case KeyRelease:
            if (e.xkey.keycode == touche_cote || e.xkey.keycode == touche_wine) touche_tenue = 0;
            break;
        case ButtonPress:
            clic(&e.xbutton);
            break;
        case MotionNotify:
            if (tire) {
                while (XCheckTypedEvent(d, MotionNotify, &e)) { }   /* seulement la derniere position */
                if (tire_bords) { redimensionner(tire, e.xmotion.x_root, e.xmotion.y_root); break; }
                tire->x = e.xmotion.x_root - tire_dx;
                tire->y = e.xmotion.y_root - tire_dy;
                if (tire->y < 0) tire->y = 0;
                if (tire->y > hauteur_utile(tire->cote) - TITRE) tire->y = hauteur_utile(tire->cote) - TITRE;
                XMoveWindow(d, tire->cadre, tire->x, tire->y);
            } else if ((c = trouver(e.xmotion.window)) && e.xmotion.window == c->cadre) {
                montrer_curseur(c, e.xmotion.subwindow == None ? bords_sous(c, e.xmotion.x, e.xmotion.y) : 0);
            }
            break;
        case LeaveNotify:           /* sorti du cadre, ou entre dans le programme : son curseur a lui */
            if (!tire && (c = trouver(e.xcrossing.window)) && c == montre) montrer_curseur(c, 0);
            break;
        case ButtonRelease:
            if (tire) {
                XUngrabPointer(d, CurrentTime);
                envoyer_configure(tire);
                tire = NULL;
            }
            break;
        default:
            break;
        }
    }
}
