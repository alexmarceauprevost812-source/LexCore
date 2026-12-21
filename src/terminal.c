/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - terminal (tty) de la console : termios, mode ligne / brut, Ctrl+C */
#include "terminal.h"
#include "entree.h"
#include "console.h"
#include "signaux.h"
#include "processus.h"
#include "interruptions.h"
#include "memoire.h"
#include "tache.h"
#include "io.h"

#define EINTR   4
#define EAGAIN  11
#define EFAULT  14
#define EINVAL  22
#define ENOTTY  25

/* struct termios du noyau Linux (36 octets) */
struct termios {
    uint32_t c_iflag, c_oflag, c_cflag, c_lflag;
    uint8_t  c_line;
    uint8_t  c_cc[19];
};

enum { VINTR = 0, VQUIT = 1, VERASE = 2, VKILL = 3, VEOF = 4, VTIME = 5, VMIN = 6,
       VSTART = 8, VSTOP = 9, VSUSP = 10, VREPRINT = 12, VWERASE = 14, VLNEXT = 15 };
#define IGNCR   0000200
#define ICRNL   0000400
#define IUTF8   0040000
#define INLCR   0000100
#define ISIG    0000001
#define ICANON  0000002
#define ECHO    0000010
#define ECHOE   0000020
#define ECHOCTL 0001000

static const struct termios defaut = {
    .c_iflag = ICRNL | 02000 /* IXON */ | IUTF8,
    .c_oflag = 1 /* OPOST */ | 4 /* ONLCR */,
    .c_cflag = 017 /* B38400 */ | 060 /* CS8 */ | 0200 /* CREAD */,
    .c_lflag = ISIG | ICANON | ECHO | ECHOE | 040 /* ECHOK */ | ECHOCTL | 04000 /* ECHOKE */ | 0100000 /* IEXTEN */,
    .c_cc = { [VINTR] = 3, [VQUIT] = 034, [VERASE] = 0177, [VKILL] = 025, [VEOF] = 4,
              [VTIME] = 0, [VMIN] = 1, [VSTART] = 021, [VSTOP] = 023, [VSUSP] = 032,
              [VREPRINT] = 022, [VWERASE] = 027, [VLNEXT] = 026 },
};

static struct termios reglages = defaut;
static uint32_t premier_plan;                    /* groupe de processus qui recoit Ctrl+C */

/* Ligne en cours d'edition, puis ligne prete a etre lue (mode ICANON) */
static char edition[512];
static uint32_t edition_lg;
static char prete[512];
static uint32_t prete_lg, prete_pos;

/* Les terminaux virtuels (VT) : LexCore n'en a qu'un, le numero 1. Xorg les demande
 * quand /dev/tty0 existe ; il prend alors l'ecran (KD_GRAPHICS) et le clavier (KDSKBMODE). */
struct vt_mode { int8_t mode, waitv; int16_t relsig, acqsig, frsig; };
static struct vt_mode vt_mode;
static uint32_t clavier_mode = 3;              /* K_UNICODE */

int terminal_clavier_coupe(void) { return clavier_mode != 1 && clavier_mode != 3; }   /* ni K_XLATE ni K_UNICODE */

void terminal_reinitialiser(uint32_t groupe) {
    uint32_t f = irq_couper();
    reglages = defaut;
    premier_plan = groupe;
    edition_lg = prete_lg = prete_pos = 0;
    vt_mode = (struct vt_mode){ 0 };
    clavier_mode = 3;
    irq_restaurer(f);
    console_mode_kd(0);                        /* un programme parti en mode graphique : la console revient */
}

static void echo(char c) {
    if (!(reglages.c_lflag & ECHO)) return;
    if ((uint8_t)c < ' ' && c != '\n' && c != '\t' && (reglages.c_lflag & ECHOCTL)) {
        kputc('^');
        kputc((char)(c + '@'));
    } else {
        kputc(c);
    }
}

static uint32_t evenements_terminal;      /* change a chaque touche (EPOLLET) */
uint32_t terminal_evenements(void) { return evenements_terminal; }

void terminal_recevoir(char c) {
    evenements_terminal++;
    if (premier_plan && (reglages.c_lflag & ISIG)) {
        int sig = 0;
        if ((uint8_t)c == reglages.c_cc[VINTR]) sig = SIGINT;
        else if ((uint8_t)c == reglages.c_cc[VQUIT]) sig = SIGQUIT;
        if ((uint8_t)c == 0x14) {              /* Ctrl+T : etat des taches (comme VSTATUS de BSD) */
            kputc('\n');
            tache_lister();
            return;
        }
        if (sig) {
            entree_vider();
            edition_lg = 0;
            echo(c);
            signal_envoyer_groupe(premier_plan, sig);
            return;
        }
    }
    entree_ajouter(c);
}

/* 1 = touche lue, 0 = delai ecoule, -EINTR = un signal est arrive */
static int attendre_touche(char *c, int delai_ms) {
    uint32_t fin = horloge_ticks() + (uint32_t)(delai_ms / 10);
    for (;;) {
        uint32_t gen_es = tache_es_generation();
        if (entree_essayer(c)) return 1;
        if (signal_interrompt()) return -EINTR;
        if (delai_ms >= 0 && (int32_t)(horloge_ticks() - fin) >= 0) return 0;
        tache_attendre_es(gen_es, 0, 10);
    }
}

static char convertir(char c) {
    if (c == '\r') {
        if (reglages.c_iflag & IGNCR) return 0;
        if (reglages.c_iflag & ICRNL) return '\n';
    } else if (c == '\n' && (reglages.c_iflag & INLCR)) {
        return '\r';
    }
    return c;
}

static void effacer_un(void) {
    if (!edition_lg) return;
    char c = edition[--edition_lg];
    if (reglages.c_iflag & IUTF8)                          /* un caractere accentue = plusieurs octets */
        while (edition_lg && ((uint8_t)c & 0xC0) == 0x80) c = edition[--edition_lg];
    if (reglages.c_lflag & ECHO) {
        int largeur = ((uint8_t)c < ' ' && (reglages.c_lflag & ECHOCTL)) ? 2 : 1;
        for (int i = 0; i < largeur; i++) kputs("\b \b");
    }
}

static int lire_ligne(char *tampon, uint32_t taille, int sans_attente) {
    while (prete_pos == prete_lg) {
        char c;
        int r;
        if (sans_attente) { if (!entree_essayer(&c)) return -EAGAIN; r = 1; }
        else r = attendre_touche(&c, -1);
        if (r < 0) return r;
        c = convertir(c);
        if (!c) continue;
        uint8_t u = (uint8_t)c;
        if (u == reglages.c_cc[VERASE] || c == '\b') { effacer_un(); continue; }
        if (u == reglages.c_cc[VKILL]) { while (edition_lg) effacer_un(); continue; }
        if (u == reglages.c_cc[VWERASE]) {
            while (edition_lg && edition[edition_lg - 1] == ' ') effacer_un();
            while (edition_lg && edition[edition_lg - 1] != ' ') effacer_un();
            continue;
        }
        int fin = 0;
        if (u == reglages.c_cc[VEOF]) {
            if (edition_lg == 0) return 0;                 /* Ctrl+D au debut : fin du fichier */
            fin = 1;
        } else {
            if (edition_lg < sizeof edition - 1) edition[edition_lg++] = c;
            echo(c);
            fin = c == '\n';
        }
        if (fin) {
            for (uint32_t i = 0; i < edition_lg; i++) prete[i] = edition[i];
            prete_lg = edition_lg;
            prete_pos = edition_lg = 0;
        }
    }
    /* copie sure : on a pu dormir en attendant la ligne ; rien n'est perdu si elle echoue */
    uint32_t n = prete_lg - prete_pos < taille ? prete_lg - prete_pos : taille;
    if (copie_sure(tampon, prete + prete_pos, n) < 0) return -EFAULT;
    prete_pos += n;
    return (int)n;
}

static int lire_brut(char *tampon, uint32_t taille, int sans_attente) {
    uint32_t vmin = reglages.c_cc[VMIN], vtime = reglages.c_cc[VTIME];
    uint32_t n = 0;
    char c;
    while (n < taille) {
        int r;
        if (entree_essayer(&c)) r = 1;
        else if (sans_attente || (vmin == 0 && vtime == 0) || (n >= vmin && n > 0)) break;
        else r = attendre_touche(&c, vtime ? (int)vtime * 100 : -1);
        if (r < 0) return n ? (int)n : r;
        if (r == 0) break;                                 /* VTIME ecoule */
        c = convertir(c);
        if (!c) continue;
        if (copie_sure(tampon + n, &c, 1) < 0) return n ? (int)n : -EFAULT;
        n++;
        echo(c);
    }
    if (n == 0 && sans_attente) return -EAGAIN;
    return (int)n;
}

int terminal_lire(char *tampon, uint32_t taille, int sans_attente) {
    if (reglages.c_lflag & ICANON) return lire_ligne(tampon, taille, sans_attente);
    return lire_brut(tampon, taille, sans_attente);
}

int terminal_lecture_prete(void) {
    if (reglages.c_lflag & ICANON) return prete_pos < prete_lg || entree_disponible();
    return entree_disponible();
}

static int memoire_ok(uint32_t adresse, uint32_t taille) {
    return pages_utilisateur_valide(tache_repertoire(), adresse, taille);
}

int terminal_ioctl(uint32_t commande, uint32_t arg) {
    switch (commande) {
    case 0x5401:                                           /* TCGETS */
        if (!memoire_ok(arg, sizeof reglages)) return -EFAULT;
        *(struct termios *)arg = reglages;
        return 0;
    case 0x5402: case 0x5403: case 0x5404: {               /* TCSETS, TCSETSW, TCSETSF */
        if (!memoire_ok(arg, sizeof reglages)) return -EFAULT;
        uint32_t f = irq_couper();
        uint32_t ancien_lflag = reglages.c_lflag;
        reglages = *(struct termios *)arg;
        if (commande == 0x5404) entree_vider();
        if ((ancien_lflag & ICANON) && !(reglages.c_lflag & ICANON) && edition_lg) {
            /* passage en mode brut : la ligne commencee devient lisible telle quelle */
            for (uint32_t i = 0; i < edition_lg; i++) prete[i] = edition[i];
            prete_lg = edition_lg; prete_pos = edition_lg = 0;
        }
        irq_restaurer(f);
        return 0;
    }
    case 0x5413:                                           /* TIOCGWINSZ : la grille de la console, moins la barre */
        if (!memoire_ok(arg, 8)) return -EFAULT;
        ((uint16_t *)arg)[0] = (uint16_t)console_lignes(); ((uint16_t *)arg)[1] = (uint16_t)console_largeur();
        ((uint16_t *)arg)[2] = ((uint16_t *)arg)[3] = 0;
        return 0;
    case 0x4B3A:                                           /* KDSETMODE : KD_TEXT (0) ou KD_GRAPHICS (1) */
        if (arg > 1) return -EINVAL;
        console_mode_kd((int)arg);
        return 0;
    case 0x4B3B:                                           /* KDGETMODE */
        if (!memoire_ok(arg, 4)) return -EFAULT;
        *(uint32_t *)arg = (uint32_t)console_mode_kd_lire();
        return 0;
    case 0x540F:                                           /* TIOCGPGRP */
        if (!memoire_ok(arg, 4)) return -EFAULT;
        *(uint32_t *)arg = premier_plan ? premier_plan : tache_processus()->pgid;
        return 0;
    case 0x5410:                                           /* TIOCSPGRP */
        if (!memoire_ok(arg, 4)) return -EFAULT;
        if (*(int32_t *)arg <= 0) return -EINVAL;
        premier_plan = *(uint32_t *)arg;
        return 0;
    case 0x5429:                                           /* TIOCGSID */
        if (!memoire_ok(arg, 4)) return -EFAULT;
        *(uint32_t *)arg = tache_processus()->sid;
        return 0;
    case 0x541B:                                           /* FIONREAD */
        if (!memoire_ok(arg, 4)) return -EFAULT;
        *(uint32_t *)arg = (prete_lg - prete_pos) + (uint32_t)entree_disponible();
        return 0;
    case 0x540B:                                           /* TCFLSH */
        if (arg != 1) { entree_vider(); prete_lg = prete_pos = edition_lg = 0; }
        return 0;
    case 0x5414: case 0x540E: case 0x5422: case 0x540A: case 0x5409: case 0x5425:
        return 0;               /* TIOCSWINSZ, TIOCSCTTY, TIOCNOTTY, TCXONC, TCSBRK, TCSBRKP */
    case 0x5600:                                           /* VT_OPENQRY : le seul VT, le 1 */
        if (!memoire_ok(arg, 4)) return -EFAULT;
        *(int32_t *)arg = 1;
        return 0;
    case 0x5603:                                           /* VT_GETSTATE : actif 1, ouverts : 1 */
        if (!memoire_ok(arg, 6)) return -EFAULT;
        ((uint16_t *)arg)[0] = 1; ((uint16_t *)arg)[1] = 0; ((uint16_t *)arg)[2] = 1 << 1;
        return 0;
    case 0x5606: case 0x5607:                              /* VT_ACTIVATE, VT_WAITACTIVE */
        return arg == 1 ? 0 : -6;                          /* ENXIO : pas d'autre VT */
    case 0x5605: return 0;                                 /* VT_RELDISP */
    case 0x5601:                                           /* VT_GETMODE */
        if (!memoire_ok(arg, sizeof vt_mode)) return -EFAULT;
        *(struct vt_mode *)arg = vt_mode;
        return 0;
    case 0x5602:                                           /* VT_SETMODE (VT_AUTO ou VT_PROCESS) */
        if (!memoire_ok(arg, sizeof vt_mode)) return -EFAULT;
        if ((uint8_t)((struct vt_mode *)arg)->mode > 1) return -EINVAL;
        vt_mode = *(struct vt_mode *)arg;
        return 0;
    case 0x4B44:                                           /* KDGKBMODE */
        if (!memoire_ok(arg, 4)) return -EFAULT;
        *(uint32_t *)arg = clavier_mode;
        return 0;
    case 0x4B45:                                           /* KDSKBMODE : K_RAW, K_XLATE, K_MEDIUMRAW, K_UNICODE, K_OFF */
        if (arg > 4) return -EINVAL;
        clavier_mode = arg;
        return 0;
    default:
        return -ENOTTY;
    }
}
