/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - le clavier en evdev : /dev/input/event1
 *
 * Chaque octet recu du clavier (jeu de codes 1, celui que donne le controleur i8042)
 * passe ici avant la console. Pour les touches ordinaires (0x01 a 0x58), le code de
 * touche Linux est le meme nombre ; les touches precedees de E0 (fleches, pave de
 * navigation, Ctrl et Alt de droite...) ont leur table. Comme Linux, une touche deja
 * enfoncee qui revient (repetition du clavier) donne la valeur 2.
 * Quand X a mis le clavier de la console en K_OFF / K_RAW (KDSKBMODE), la console ne
 * recoit plus rien : seul X lit les touches (voir clavier.c). */
#include "touches.h"
#include "io.h"
#include "tache.h"
#include "temps.h"
#include "signaux.h"
#include "appels.h"

#define EINTR  4
#define EAGAIN 11
#define EFAULT 14
#define EINVAL 22
#define ENOTTY 25

#define EV_SYN 0
#define EV_KEY 1
#define EV_LED 0x11
#define EV_REP 0x14

#define NOMBRE 512
struct evenement { uint32_t sec, usec; uint16_t type, code; int32_t valeur; };
static struct evenement ev[NOMBRE];
static volatile uint32_t ecrit;
static uint8_t enfoncees[96];                  /* une case par code de touche (768 bits) */
static int etendu;

/* E0 xx -> code Linux (0 : on ignore, comme les faux Maj de E0 2A) */
static uint16_t code_etendu(uint8_t c) {
    switch (c) {
    case 0x1C: return 96;   /* KEY_KPENTER */
    case 0x1D: return 97;   /* KEY_RIGHTCTRL */
    case 0x35: return 98;   /* KEY_KPSLASH */
    case 0x37: return 99;   /* KEY_SYSRQ (Impr. ecran) */
    case 0x38: return 100;  /* KEY_RIGHTALT (AltGr) */
    case 0x47: return 102;  /* KEY_HOME */
    case 0x48: return 103;  /* KEY_UP */
    case 0x49: return 104;  /* KEY_PAGEUP */
    case 0x4B: return 105;  /* KEY_LEFT */
    case 0x4D: return 106;  /* KEY_RIGHT */
    case 0x4F: return 107;  /* KEY_END */
    case 0x50: return 108;  /* KEY_DOWN */
    case 0x51: return 109;  /* KEY_PAGEDOWN */
    case 0x52: return 110;  /* KEY_INSERT */
    case 0x53: return 111;  /* KEY_DELETE */
    case 0x5B: return 125;  /* KEY_LEFTMETA */
    case 0x5C: return 126;  /* KEY_RIGHTMETA */
    case 0x5D: return 127;  /* KEY_COMPOSE (menu) */
    default:   return 0;
    }
}

static void poser(uint32_t sec, uint32_t us, uint16_t type, uint16_t code, int32_t valeur) {
    struct evenement *e = &ev[ecrit % NOMBRE];
    e->sec = sec; e->usec = us; e->type = type; e->code = code; e->valeur = valeur;
    ecrit++;
}

void touches_scancode(uint8_t octet) {
    if (octet == 0xE0) { etendu = 1; return; }
    if (octet == 0xE1 || octet == 0xFA || octet == 0xFE || octet == 0x00 || octet == 0xFF) {
        etendu = 0;                                    /* Pause, accuses de reception : rien */
        return;
    }
    int relachee = octet & 0x80;
    uint8_t c = octet & 0x7F;
    uint16_t code = etendu ? code_etendu(c) : (c <= 0x58 ? c : 0);
    etendu = 0;
    if (!code) return;
    int deja = enfoncees[code / 8] >> (code % 8) & 1;
    if (relachee && !deja) return;
    int32_t valeur = relachee ? 0 : deja ? 2 : 1;
    if (relachee) enfoncees[code / 8] &= (uint8_t)~(1 << (code % 8));
    else enfoncees[code / 8] |= (uint8_t)(1 << (code % 8));
    uint32_t sec, ns;
    temps_decouper(temps_reel_ns(), &sec, &ns);
    uint32_t f = irq_couper();
    poser(sec, ns / 1000, EV_KEY, code, valeur);
    poser(sec, ns / 1000, EV_SYN, 0, 0);
    irq_restaurer(f);
    tache_es_signaler(ev);
}

uint32_t touches_position_depart(void) { return ecrit; }
int      touches_prete(uint32_t position) { return ecrit != position; }
uint32_t touches_evenements(void) { return ecrit; }

int touches_lire(uint32_t *position, uint8_t *dest, uint32_t taille, int sans_attente) {
    if (taille < sizeof(struct evenement)) return -EINVAL;
    for (;;) {
        uint32_t gen_es = tache_es_generation();
        uint32_t f = irq_couper();
        uint32_t n = 0;
        if (ecrit - *position > NOMBRE) *position = ecrit - NOMBRE;   /* trop en retard */
        while (n + sizeof(struct evenement) <= taille && *position != ecrit) {
            const uint8_t *s = (const uint8_t *)&ev[(*position)++ % NOMBRE];
            for (uint32_t k = 0; k < sizeof(struct evenement); k++) dest[n++] = s[k];
        }
        irq_restaurer(f);
        if (n) return (int)n;
        if (sans_attente) return -EAGAIN;
        if (signal_interrompt()) return -EINTR;
        tache_attendre_es(gen_es, ev, 10);
    }
}

static int copier(uint32_t arg, const void *src, uint32_t n, uint32_t place) {
    if (n > place) n = place;
    if (!appels_memoire_ok(arg, n)) return -EFAULT;
    for (uint32_t i = 0; i < n; i++) ((uint8_t *)arg)[i] = ((const uint8_t *)src)[i];
    return (int)n;
}

int touches_ioctl(uint32_t commande, uint32_t arg) {
    uint32_t taille = (commande >> 16) & 0x3FFF;
    uint32_t nr = commande & 0xFF;
    if (((commande >> 8) & 0xFF) != 'E') return -ENOTTY;
    if (commande == 0x80044501) { uint32_t v = 0x010001; return copier(arg, &v, 4, 4) < 0 ? -EFAULT : 0; }   /* EVIOCGVERSION */
    if (commande == 0x80084502) {                /* EVIOCGID : bus i8042, clavier AT (1:1) */
        uint16_t id[4] = { 0x11, 1, 1, 0xAB41 };
        return copier(arg, id, 8, 8) < 0 ? -EFAULT : 0;
    }
    if (commande == 0x40044590 || commande == 0x40044591) return 0;   /* EVIOCGRAB, EVIOCREVOKE */
    if (commande == 0x80084503) {                /* EVIOCGREP : delai 250 ms, periode 33 ms */
        uint32_t r[2] = { 250, 33 };
        return copier(arg, r, 8, 8) < 0 ? -EFAULT : 0;
    }
    if (commande == 0x40084503) return 0;        /* EVIOCSREP : X regle la repetition lui-meme */
    if ((commande & 0xC000FFFF) == 0x80004506) {                       /* EVIOCGNAME(taille) */
        static const char nom[] = "LexCore PS/2 clavier";
        return copier(arg, nom, sizeof nom, taille);
    }
    if ((commande & 0xC000FFFF) == 0x80004507 || (commande & 0xC000FFFF) == 0x80004508)
        return copier(arg, "", 1, taille);                             /* EVIOCGPHYS, EVIOCGUNIQ */
    if ((commande & 0xC000FFFF) == 0x80004509) {                       /* EVIOCGPROP : aucune */
        uint8_t z[8] = { 0 };
        return copier(arg, z, 8, taille);
    }
    if ((commande & 0xC000FF00) == 0x80004500 && nr >= 0x18 && nr <= 0x1B) {   /* KEY, LED, SND, SW : etat */
        uint8_t etat[96] = { 0 };
        if (nr == 0x18) for (int i = 0; i < 96; i++) etat[i] = enfoncees[i];
        return copier(arg, etat, sizeof etat, taille);
    }
    if ((commande & 0xC000FF00) == 0x80004500 && nr >= 0x20 && nr < 0x40) {   /* EVIOCGBIT(type) */
        uint8_t bits[96] = { 0 };
        switch (nr - 0x20) {
        case 0:
            bits[0] = 1 << EV_SYN | 1 << EV_KEY;
            bits[EV_LED / 8] |= 1 << (EV_LED % 8);
            bits[EV_REP / 8] |= 1 << (EV_REP % 8);
            break;
        case EV_KEY:
            for (int k = 1; k <= 0x58; k++) bits[k / 8] |= (uint8_t)(1 << (k % 8));
            for (int c = 0; c < 0x80; c++) { int k = code_etendu((uint8_t)c); if (k) bits[k / 8] |= (uint8_t)(1 << (k % 8)); }
            break;
        case EV_LED: bits[0] = 7; break;                               /* Verr. Num, Verr. Maj, Arret defil. */
        }
        return copier(arg, bits, sizeof bits, taille);
    }
    return -EINVAL;
}
