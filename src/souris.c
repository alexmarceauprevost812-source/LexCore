/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - souris PS/2 : le port auxiliaire du controleur i8042 (IRQ 12).
 *
 * Au demarrage (interruptions coupees), on allume le port auxiliaire, on demande
 * l'IRQ 12, puis on parle a la souris par la commande 0xD4 du controleur :
 *   F6 (reglages par defaut), puis la "sequence magique" IntelliMouse
 *   (F3 200, F3 100, F3 80) : si F2 (identite) repond 3, la souris a une
 *   roulette et envoie des paquets de 4 octets ; enfin F4 (envoyer les mouvements).
 *
 * Un paquet : octet 0 = boutons (bits 0-2), toujours le bit 3, signes de dx et dy
 * (bits 4, 5), debordements (bits 6, 7) ; puis dx, dy (vers le HAUT positif),
 * et la roulette (signee) sur 4 octets. Un octet 0 sans le bit 3 : on a perdu le
 * fil, on l'ignore jusqu'au prochain debut de paquet.
 *
 * Chaque paquet donne :
 *   - un paquet de 3 octets pour /dev/input/mice (comme mousedev de Linux) ;
 *   - des evenements evdev pour /dev/input/event0 : REL_X, REL_Y (vers le BAS
 *     positif), REL_WHEEL (vers le haut positif), BTN_LEFT/RIGHT/MIDDLE, puis SYN_REPORT.
 *
 * Dans une machine virtuelle, la fenetre peut aussi donner la position exacte (vmmouse.c).
 * /dev/input/event2 la montre comme une tablette : ABS_X, ABS_Y de 0 a 65535. Elle ne
 * s'allume qu'a la premiere ouverture (Xorg) ; sur un vrai PC, elle existe mais se tait.
 *
 * Tout est dans des anneaux ; chaque descripteur ouvert garde sa position
 * (o->position) : plusieurs lecteurs voient tous les evenements, comme sous Linux. */
#include "souris.h"
#include "io.h"
#include "interruptions.h"
#include "tache.h"
#include "temps.h"
#include "signaux.h"
#include "appels.h"
#include "clavier.h"
#include "console.h"
#include "vmmouse.h"

#define EINTR  4
#define EAGAIN 11
#define EFAULT 14
#define EINVAL 22
#define ENOTTY 25

static int presente, roulette;

/* ---------- Le controleur i8042 ---------- */
static int attendre_ecrire(void) {
    for (int i = 0; i < 100000; i++) { if (!(inb(0x64) & 2)) return 1; io_attendre(); }
    return 0;
}

/* Un octet de la souris (bit 5 du statut : il vient du port auxiliaire) ; -1 apres ~100 ms */
static int lire_souris(void) {
    for (int i = 0; i < 100000; i++) {
        uint8_t s = inb(0x64);
        if (s & 1) {
            uint8_t o = inb(0x60);
            if (s & 0x20) return o;           /* un octet du clavier ici : on le laisse tomber */
        }
        io_attendre();
    }
    return -1;
}

static int controleur(uint8_t commande) {
    if (!attendre_ecrire()) return 0;
    outb(0x64, commande);
    return 1;
}

static int a_la_souris(uint8_t octet) {          /* 1 si la souris repond FA (compris) */
    if (!controleur(0xD4) || !attendre_ecrire()) return 0;
    outb(0x60, octet);
    return lire_souris() == 0xFA;
}

/* ---------- Les anneaux ---------- */
#define MICE_TAILLE   (3 * 256)                 /* 256 paquets de 3 octets */
#define EV_NOMBRE     512                       /* struct input_event de 16 octets */

static uint8_t  mice[MICE_TAILLE];
static volatile uint32_t mice_ecrit;            /* octets ecrits depuis le debut */
struct evenement { uint32_t sec, usec; uint16_t type, code; int32_t valeur; };
struct anneau { struct evenement ev[EV_NOMBRE]; volatile uint32_t ecrit; };   /* ecrit : depuis le debut */
static struct anneau pas, absolu;               /* event0 : des petits pas ; event2 : des positions */
static struct anneau *anneau_de(int genre) { return genre == SOURIS_ABSOLUE ? &absolu : &pas; }

static void ev_poser(struct anneau *a, uint32_t sec, uint32_t usec, uint16_t type, uint16_t code, int32_t valeur) {
    struct evenement *e = &a->ev[a->ecrit % EV_NOMBRE];
    e->sec = sec; e->usec = usec; e->type = type; e->code = code; e->valeur = valeur;
    a->ecrit++;
}

#define EV_SYN 0
#define EV_KEY 1
#define EV_REL 2
#define EV_ABS 3
#define REL_X 0
#define REL_Y 1
#define REL_WHEEL 8
#define BTN_LEFT 0x110

static uint8_t paquet[4], recus, boutons;
static int absolue;                             /* vmmouse est allumee */
static uint32_t abs_x, abs_y;
static uint8_t abs_boutons;

/* /dev/input/mice : 3 octets, comme mousedev (dx, dy bornes a 127) */
static void mice_poser(uint8_t b, int dx, int dy) {
    int mx = dx > 127 ? 127 : dx < -127 ? -127 : dx;
    int my = dy > 127 ? 127 : dy < -127 ? -127 : dy;
    uint32_t m = mice_ecrit % MICE_TAILLE;
    mice[m] = (uint8_t)(0x08 | b | (mx < 0 ? 0x10 : 0) | (my < 0 ? 0x20 : 0));
    mice[m + 1] = (uint8_t)mx;
    mice[m + 2] = (uint8_t)my;
    mice_ecrit += 3;
    tache_es_signaler(mice);
}

static void boutons_poser(struct anneau *a, uint32_t sec, uint32_t us, uint8_t avant, uint8_t b) {
    static const uint16_t code[3] = { BTN_LEFT, BTN_LEFT + 1, BTN_LEFT + 2 };   /* gauche, droit, milieu */
    for (int i = 0; i < 3; i++)
        if ((b ^ avant) >> i & 1) ev_poser(a, sec, us, EV_KEY, code[i], b >> i & 1);
}

/* Les gestes que la fenetre a laisses ; rend leur nombre. Comme Linux, une position qui n'a
 * pas change n'est pas redite : un clic seul ne deplace pas le pointeur. */
static int absolus_lire(void) {
    struct vmmouse_paquet p;
    int n = 0;
    while (n < 64 && vmmouse_lire(&p)) {
        n++;
        uint32_t sec, ns, avant = absolu.ecrit;
        temps_decouper(temps_reel_ns(), &sec, &ns);
        uint32_t us = ns / 1000;
        if (p.x != abs_x) ev_poser(&absolu, sec, us, EV_ABS, REL_X, (int32_t)p.x);
        if (p.y != abs_y) ev_poser(&absolu, sec, us, EV_ABS, REL_Y, (int32_t)p.y);
        if (p.roulette) ev_poser(&absolu, sec, us, EV_REL, REL_WHEEL, -p.roulette);
        boutons_poser(&absolu, sec, us, abs_boutons, p.boutons);
        if (absolu.ecrit != avant) {
            ev_poser(&absolu, sec, us, EV_SYN, 0, 0);
            mice_poser(p.boutons, ((int)p.x - (int)abs_x) / 64, ((int)abs_y - (int)p.y) / 64);   /* 1024 pas de large */
        }
        abs_x = p.x; abs_y = p.y; abs_boutons = p.boutons;
    }
    if (n) tache_es_signaler(&absolu);
    return n;
}

static void paquet_complet(void) {
    uint8_t b0 = paquet[0];
    int dx = paquet[1] - ((b0 & 0x10) ? 256 : 0);
    int dy = paquet[2] - ((b0 & 0x20) ? 256 : 0);   /* vers le haut */
    if (b0 & 0xC0) dx = dy = 0;                      /* debordement : valeurs fausses, on les jette */
    int dz = roulette ? (int8_t)paquet[3] : 0;
    uint8_t b = b0 & 7;
    if (absolue) {                               /* chaque geste absolu ajoute un faux pas de 1 a dx : on l'enleve */
        int n = absolus_lire();
        dx -= n;
        if (n && !dx && !dy && !dz && b == boutons) return;
    }
    mice_poser(b | abs_boutons, dx, dy);

    /* evdev */
    uint32_t sec, ns;
    temps_decouper(temps_reel_ns(), &sec, &ns);
    uint32_t us = ns / 1000;
    uint32_t avant = pas.ecrit;
    if (dx) ev_poser(&pas, sec, us, EV_REL, REL_X, dx);
    if (dy) ev_poser(&pas, sec, us, EV_REL, REL_Y, -dy);
    if (dz) ev_poser(&pas, sec, us, EV_REL, REL_WHEEL, -dz);
    boutons_poser(&pas, sec, us, boutons, b);
    boutons = b;
    if (pas.ecrit != avant) ev_poser(&pas, sec, us, EV_SYN, 0, 0);
    tache_es_signaler(&pas);
}

static void souris_octet(uint8_t o) {
    if (recus == 0 && !(o & 8)) return;          /* pas un debut de paquet : on attend le suivant */
    paquet[recus++] = o;
    if (recus == (roulette ? 4 : 3)) { recus = 0; paquet_complet(); }
}

static void souris_irq(struct registres *r) {
    (void)r;
    uint8_t s = inb(0x64);
    if (!(s & 1)) return;
    uint8_t o = inb(0x60);
    if (s & 0x20) souris_octet(o);
    else clavier_materiel(o);                     /* un octet du clavier arrive par ici : on le rend */
}

static int essayer(void) {
    if (inb(0x64) == 0xFF) return 0;             /* pas de controleur PS/2 dans ce PC */
    ps2_vider();
    if (!controleur(0xA8)) return 0;             /* allumer le port auxiliaire */
    if (!controleur(0x20)) return 0;             /* lire l'octet de configuration */
    int c = -1;
    for (int i = 0; i < 100000 && c < 0; i++) { if (inb(0x64) & 1) c = inb(0x60); else io_attendre(); }
    if (c < 0) return 0;
    c = (c | 2) & ~0x20;                         /* IRQ 12, horloge du port auxiliaire */
    if (!controleur(0x60) || !attendre_ecrire()) return 0;
    outb(0x60, (uint8_t)c);
    if (!a_la_souris(0xF6)) return 0;
    if (a_la_souris(0xF3) && a_la_souris(200) && a_la_souris(0xF3) && a_la_souris(100) &&
        a_la_souris(0xF3) && a_la_souris(80) && a_la_souris(0xF2))
        roulette = lire_souris() == 3;
    return a_la_souris(0xF4);
}

int souris_init(void) {
    if (!essayer()) {                            /* pas de souris : on referme le port auxiliaire */
        controleur(0xA7);
        ps2_vider();
        return 0;
    }
    presente = 1;
    irq_installer(12, souris_irq);
    return 1;
}

int souris_presente(void) { return presente; }

void souris_absolue_allumer(void) {
    uint32_t f = irq_couper();
    int neuve = !absolue && vmmouse_activer();
    if (neuve) absolue = 1;
    irq_restaurer(f);
    if (neuve) kprintf("[souris] la fenetre donne la position exacte (vmmouse) : /dev/input/event2\n");
}

int souris_roulette(void) { return roulette; }

void souris_injecter(uint8_t octet) {          /* commande D3 : "ecrire dans le tampon auxiliaire" */
    if (!controleur(0xD3) || !attendre_ecrire()) return;
    outb(0x60, octet);
}

/* ---------- Lire ---------- */
uint32_t souris_position_depart(int genre) {
    return genre == SOURIS_MICE ? mice_ecrit : anneau_de(genre)->ecrit;
}

int souris_prete(int genre, uint32_t position) {
    return genre == SOURIS_MICE ? mice_ecrit != position : anneau_de(genre)->ecrit != position;
}

uint32_t souris_evenements(int genre) {
    return genre == SOURIS_MICE ? mice_ecrit : anneau_de(genre)->ecrit;
}

int souris_lire(int genre, uint32_t *position, uint8_t *dest, uint32_t taille, int sans_attente) {
    struct anneau *a = anneau_de(genre);
    if (genre != SOURIS_MICE && taille < sizeof(struct evenement)) return -EINVAL;
    for (;;) {
        uint32_t gen_es = tache_es_generation();
        uint32_t f = irq_couper();
        uint32_t n = 0;
        if (genre == SOURIS_MICE) {
            if (mice_ecrit - *position > MICE_TAILLE) *position = mice_ecrit - MICE_TAILLE;   /* trop en retard */
            while (n < taille && *position != mice_ecrit) dest[n++] = mice[(*position)++ % MICE_TAILLE];
        } else {
            if (a->ecrit - *position > EV_NOMBRE) *position = a->ecrit - EV_NOMBRE;
            while (n + sizeof(struct evenement) <= taille && *position != a->ecrit) {
                const uint8_t *s = (const uint8_t *)&a->ev[(*position)++ % EV_NOMBRE];
                for (uint32_t k = 0; k < sizeof(struct evenement); k++) dest[n++] = s[k];
            }
        }
        irq_restaurer(f);
        if (n) return (int)n;
        if (sans_attente) return -EAGAIN;
        if (signal_interrompt()) return -EINTR;
        tache_attendre_es(gen_es, genre == SOURIS_MICE ? (const void *)mice : (const void *)a, 10);
    }
}

/* ---------- evdev : ce que X et libinput demandent ---------- */
static int copier(uint32_t arg, const void *src, uint32_t n, uint32_t place) {
    if (n > place) n = place;
    if (!appels_memoire_ok(arg, n)) return -EFAULT;
    for (uint32_t i = 0; i < n; i++) ((uint8_t *)arg)[i] = ((const uint8_t *)src)[i];
    return (int)n;
}

int souris_ioctl(int genre, uint32_t commande, uint32_t arg) {
    int tablette = genre == SOURIS_ABSOLUE;
    uint32_t taille = (commande >> 16) & 0x3FFF;
    uint32_t nr = commande & 0xFF;
    if (((commande >> 8) & 0xFF) != 'E') return -ENOTTY;
    if (commande == 0x80044501) { uint32_t v = 0x010001; return copier(arg, &v, 4, 4) < 0 ? -EFAULT : 0; }   /* EVIOCGVERSION */
    if (commande == 0x80084502) {                /* EVIOCGID : bus i8042 (0x11), fabricant 2, produit 1 ou 3 */
        uint16_t id[4] = { 0x11, 2, (uint16_t)(tablette ? 0x13 : roulette ? 3 : 1), 0 };   /* 0x13 : vmmouse, comme Linux */
        return copier(arg, id, 8, 8) < 0 ? -EFAULT : 0;
    }
    if (commande == 0x40044590 || commande == 0x40044591) return 0;   /* EVIOCGRAB, EVIOCREVOKE : rien a faire */
    if ((commande & 0xC000FFFF) == 0x80004506) {                       /* EVIOCGNAME(taille) */
        static const char nom[] = "LexCore PS/2 souris";
        static const char nom_absolue[] = "LexCore souris absolue";
        return tablette ? copier(arg, nom_absolue, sizeof nom_absolue, taille) : copier(arg, nom, sizeof nom, taille);
    }
    if ((commande & 0xC000FFFF) == 0x80004507 || (commande & 0xC000FFFF) == 0x80004508)
        return copier(arg, "", 1, taille);                             /* EVIOCGPHYS, EVIOCGUNIQ : vides */
    if ((commande & 0xC000FFFF) == 0x80004509) {                       /* EVIOCGPROP : aucune propriete */
        uint8_t z[8] = { 0 };
        return copier(arg, z, 8, taille);
    }
    if (tablette && (commande & 0xC000FFFE) == 0x80004540) {           /* EVIOCGABS(ABS_X ou ABS_Y) : valeur, min, max, puis 0 */
        int32_t info[6] = { (int32_t)(nr & 1 ? abs_y : abs_x), 0, 65535, 0, 0, 0 };
        return copier(arg, info, sizeof info, taille) < 0 ? -EFAULT : 0;
    }
    if ((commande & 0xC000FF00) == 0x80004500 && nr >= 0x18 && nr <= 0x1B) {   /* KEY, LED, SND, SW : etat */
        uint8_t etat[96] = { 0 };
        if (nr == 0x18) etat[BTN_LEFT / 8] = tablette ? abs_boutons : boutons;                  /* EVIOCGKEY : boutons enfonces */
        return copier(arg, etat, sizeof etat, taille);
    }
    if ((commande & 0xC000FF00) == 0x80004500 && nr >= 0x20 && nr < 0x40) {   /* EVIOCGBIT(type) */
        uint8_t bits[96] = { 0 };
        switch (nr - 0x20) {
        case 0:      bits[0] = 1 << EV_SYN | 1 << EV_KEY | 1 << EV_REL | (tablette ? 1 << EV_ABS : 0); break;
        case EV_KEY: bits[BTN_LEFT / 8] = 7; break;                    /* BTN_LEFT, BTN_RIGHT, BTN_MIDDLE */
        case EV_REL: if (!tablette) bits[0] = 1 << REL_X | 1 << REL_Y;
                     if (roulette || tablette) bits[1] = 1 << (REL_WHEEL - 8);
                     break;
        case EV_ABS: if (tablette) bits[0] = 1 << REL_X | 1 << REL_Y; break;   /* ABS_X, ABS_Y : memes numeros */
        }
        return copier(arg, bits, sizeof bits, taille);
    }
    return -EINVAL;
}
