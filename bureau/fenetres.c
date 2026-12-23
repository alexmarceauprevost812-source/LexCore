/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - le gestionnaire de fenetres (lexos-fenetres).
 * Chaque fenetre recoit un cadre : une barre de titre (DejaVu lisse, Xft) avec les
 * boutons Reduire, Agrandir et Fermer. Un clic n'importe ou dans une fenetre lui donne le
 * clavier et la passe devant, puis le clic est rejoue a l'application (le cadre
 * l'attrape en mode synchrone, XAllowEvents(ReplayPointer)). Tirer la barre de titre
 * deplace la fenetre. Ce que l'ICCCM demande a un gestionnaire : WM_STATE,
 * WM_DELETE_WINDOW, WM_TAKE_FOCUS, et un ConfigureNotify envoye au programme quand
 * son cadre bouge (Wine en a besoin pour savoir ou sont ses fenetres a l'ecran).
 * La barre des taches (lexos-barre, une fenetre de type DOCK) n'a pas de cadre, reste
 * devant et garde sa place en bas de l'ecran. On lui parle selon la norme EWMH :
 * _NET_CLIENT_LIST et _NET_ACTIVE_WINDOW sur la racine ; elle demande une fenetre par
 * un message _NET_ACTIVE_WINDOW, et la reduit par WM_CHANGE_STATE. Sans barre, rien ne
 * peut etre reduit (la fenetre ne pourrait plus revenir).
 * Usage : lexos-fenetres */
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/cursorfont.h>
#include <X11/Xft/Xft.h>
#include "commun.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TITRE   24      /* hauteur de la barre de titre */
#define BORD    1       /* bord autour du programme */
#define BOUTON  18      /* cote d'un bouton de la barre de titre */
#define MARGE   3

struct client {
    Window fen, cadre;
    int x, y;               /* le cadre, sur l'ecran */
    int l, h;               /* le programme (sans le cadre) */
    int agrandi, ax, ay, al, ah;   /* la place d'avant, pour revenir */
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
static Atom a_liste, a_active, a_type, a_type_barre;
static Window barre;            /* la barre des taches, None sans elle */
static int hauteur_barre;
static unsigned long tours;
static int autre_gestionnaire;
static int cascade_x = 40, cascade_y = 40;

/* tirer une fenetre */
static struct client *tire;
static int tire_dx, tire_dy;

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

static int hauteur_utile(void) { return hauteur_ecran - hauteur_barre; }

/* les boutons, de droite a gauche : Fermer (0), Agrandir (1), Reduire (2, avec une barre) */
static int nb_boutons(void) { return barre ? 3 : 2; }

static int bouton_x(struct client *c, int rang) {
    return largeur_cadre(c) - BORD - MARGE - BOUTON - rang * (BOUTON + MARGE);
}

static void dessiner(struct client *c) {
    int lui = (c == actif);
    XSetWindowBackground(d, c->cadre, lui ? c_actif : c_inactif);
    XClearWindow(d, c->cadre);
    GC gc = DefaultGC(d, ecran);
    int y0 = (TITRE - BOUTON) / 2;
    for (int rang = 0; rang < nb_boutons(); rang++) {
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
        int place = bouton_x(c, nb_boutons() - 1) - 8 - MARGE;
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

static void montrer(struct client *c) {        /* une fenetre reduite revient */
    c->reduit = 0;
    XMapWindow(d, c->fen);
    XMapWindow(d, c->cadre);
    etat_wm(c, NormalState);
}

static void donner_focus(struct client *c) {
    struct client *avant = actif;
    Window w = c ? c->fen : None;
    actif = c;
    XChangeProperty(d, racine, a_active, XA_WINDOW, 32, PropModeReplace, (unsigned char *)&w, 1);
    if (c) { c->tour = ++tours; if (c->reduit) montrer(c); }
    if (avant && avant != c) { attraper_clics(avant); dessiner(avant); }
    if (!c) { XSetInputFocus(d, PointerRoot, RevertToPointerRoot, CurrentTime); return; }
    XUngrabButton(d, AnyButton, AnyModifier, c->fen);    /* celle qui a le clavier recoit ses clics directement */
    XRaiseWindow(d, c->cadre);
    if (barre) XRaiseWindow(d, barre);
    if (c->accepte_clavier) XSetInputFocus(d, c->fen, RevertToPointerRoot, CurrentTime);
    if (c->prend_focus) {
        XClientMessageEvent m = { 0 };
        m.type = ClientMessage;
        m.window = c->fen;
        m.message_type = a_protocoles;
        m.format = 32;
        m.data.l[0] = (long)a_focus;
        m.data.l[1] = CurrentTime;
        XSendEvent(d, c->fen, False, NoEventMask, (XEvent *)&m);
    }
    dessiner(c);
}

/* le clavier a la derniere qui l'a eu, parmi celles qu'on voit */
static void focus_suivant(void) {
    struct client *choix = NULL;
    for (struct client *c = clients; c; c = c->suivant)
        if (!c->reduit && (!choix || c->tour > choix->tour)) choix = c;
    donner_focus(choix);
}

static void reduire(struct client *c) {
    if (!barre || c->reduit) return;
    c->reduit = 1;
    c->ignorer_unmap++;
    XUnmapWindow(d, c->cadre);
    XUnmapWindow(d, c->fen);
    etat_wm(c, IconicState);
    if (tire == c) { tire = NULL; XUngrabPointer(d, CurrentTime); }
    if (actif == c) focus_suivant();
}

/* La barre arrive (w, h) ou s'en va (None, 0) : sa place, et le bouton Reduire. */
static void changer_barre(Window w, int h) {
    barre = w;
    hauteur_barre = h;
    for (struct client *c = clients; c; c = c->suivant) {
        if (!barre && c->reduit) montrer(c);        /* plus de bouton pour la ramener */
        if (c->agrandi) { c->h = hauteur_utile() - TITRE - BORD; placer(c); }
        dessiner(c);
    }
}

static void gerer(Window w, int deja_la) {
    XWindowAttributes at;
    if (!XGetWindowAttributes(d, w, &at) || at.override_redirect || trouver(w)) return;
    if (deja_la && at.map_state != IsViewable) return;
    if (atome_present(d, w, a_type, a_type_barre)) {
        if (!deja_la) XMapWindow(d, w);
        XRaiseWindow(d, w);
        changer_barre(w, at.height);
        return;
    }
    struct client *c = calloc(1, sizeof *c);
    if (!c) return;
    c->fen = w;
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
        if (cascade_x > largeur_ecran / 2 || cascade_y > hauteur_ecran / 2) cascade_x = cascade_y = 40;
    }
    if (c->x < 0) c->x = 0;
    if (c->y < 0) c->y = 0;
    lire_titre(d, c->fen, c->titre, sizeof c->titre);
    lire_protocoles(c);

    XSetWindowAttributes sa = { 0 };
    sa.background_pixel = c_inactif;
    sa.event_mask = SubstructureRedirectMask | SubstructureNotifyMask | ButtonPressMask | ButtonReleaseMask |
                    ExposureMask;
    c->cadre = XCreateWindow(d, racine, c->x, c->y, (unsigned)largeur_cadre(c), (unsigned)(c->h + TITRE + BORD), 0,
                             CopyFromParent, InputOutput, CopyFromParent, CWBackPixel | CWEventMask, &sa);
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
    XMapWindow(d, c->cadre);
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
        c->l = largeur_ecran - 2 * BORD;
        c->h = hauteur_utile() - TITRE - BORD;
        c->agrandi = 1;
    } else {
        c->x = c->ax; c->y = c->ay; c->l = c->al; c->h = c->ah;
        c->agrandi = 0;
    }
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
    for (int rang = 0; rang < nb_boutons(); rang++) {
        int bx = bouton_x(c, rang);
        if (e->x >= bx && e->x < bx + BOUTON && e->y >= y0 && e->y < y0 + BOUTON) {
            if (rang == 0) fermer(c);
            else if (rang == 1) { donner_focus(c); agrandir(c); }
            else reduire(c);
            return;
        }
    }
    donner_focus(c);
    if (e->y < TITRE && !c->agrandi) {     /* tirer la barre de titre */
        tire = c;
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
    XSelectInput(d, racine, SubstructureRedirectMask | SubstructureNotifyMask | ButtonPressMask);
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
    c_actif = couleur(d, "#1f4e79");          /* le bleu LexOS (le meme que twm, pour les essais) */
    c_inactif = couleur(d, "#6b7f93");
    c_bouton = couleur(d, "#2f6aa3");
    c_bouton_inactif = couleur(d, "#7d91a5");
    c_trait = couleur(d, "#ffffff");
    police = XftFontOpenName(d, ecran, "DejaVu Sans:bold:pixelsize=13");
    if (!police) fprintf(stderr, "lexos-fenetres : police DejaVu introuvable, titres sans texte\n");
    XftColorAllocName(d, DefaultVisual(d, ecran), DefaultColormap(d, ecran), "#ffffff", &texte);
    XDefineCursor(d, racine, XCreateFontCursor(d, XC_left_ptr));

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
        XNextEvent(d, &e);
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
            if (!(c = trouver(e.xclient.window))) break;
            if (e.xclient.message_type == a_active) donner_focus(c);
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
            if (barre && e.xdestroywindow.window == barre) { changer_barre(None, 0); break; }
            c = trouver(e.xdestroywindow.window);
            if (c && e.xdestroywindow.window == c->fen) oublier(c, 1);
            break;
        case PropertyNotify:
            c = trouver(e.xproperty.window);
            if (c && (e.xproperty.atom == XA_WM_NAME || e.xproperty.atom == a_nom_net)) { lire_titre(d, c->fen, c->titre, sizeof c->titre); dessiner(c); }
            else if (c && (e.xproperty.atom == XA_WM_HINTS || e.xproperty.atom == a_protocoles)) lire_protocoles(c);
            break;
        case Expose:
            if (e.xexpose.count == 0 && (c = trouver(e.xexpose.window)) && e.xexpose.window == c->cadre) dessiner(c);
            break;
        case ButtonPress:
            clic(&e.xbutton);
            break;
        case MotionNotify:
            if (tire) {
                while (XCheckTypedEvent(d, MotionNotify, &e)) { }   /* seulement la derniere position */
                tire->x = e.xmotion.x_root - tire_dx;
                tire->y = e.xmotion.y_root - tire_dy;
                if (tire->y < 0) tire->y = 0;
                if (tire->y > hauteur_utile() - TITRE) tire->y = hauteur_utile() - TITRE;
                XMoveWindow(d, tire->cadre, tire->x, tire->y);
            }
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
