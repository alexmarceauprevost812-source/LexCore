/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - pseudo-terminaux (pty)
 *
 * Un pseudo-terminal, ce sont deux tubes et une discipline de ligne entre les deux :
 *   maitre --(entree)--> [ICRNL, Ctrl+C, edition de ligne, echo] --> esclave (le shell lit)
 *   esclave --(sortie)--> [ONLCR : \n devient \r\n] --> maitre (xterm lit et dessine)
 * L'echo repart vers le maitre : c'est le terminal qui "affiche ce qu'on tape".
 *
 * Comme Linux : ouvrir /dev/ptmx cree un pty verrouille ; unlockpt (TIOCSPTLCK 0) le
 * deverrouille, ptsname (TIOCGPTN) donne N, et /dev/pts/N ouvre l'esclave. Quand le
 * maitre est ferme, l'esclave lit la fin (0) et son groupe recoit SIGHUP ; quand tous
 * les esclaves sont fermes, le maitre lit EIO. */
#include "pty.h"
#include "memoire.h"
#include "tache.h"
#include "processus.h"
#include "signaux.h"
#include "io.h"

#define EIO     5
#define EINTR   4
#define EAGAIN  11
#define ENOMEM  12
#define EFAULT  14
#define ENOENT  2
#define EINVAL  22
#define ENOTTY  25
#define ENOSPC  28
#define EPIPE   32
#define EPERM   1
#define O_NONBLOCK 04000
#define O_NOCTTY   0400
#ifndef SIGTSTP
#define SIGTSTP 20
#endif
#ifndef SIGWINCH
#define SIGWINCH 28
#endif

struct termios_noyau {
    uint32_t c_iflag, c_oflag, c_cflag, c_lflag;
    uint8_t  c_line;
    uint8_t  c_cc[19];
};

enum { VINTR = 0, VQUIT = 1, VERASE = 2, VKILL = 3, VEOF = 4, VSUSP = 10, VWERASE = 14 };
#define IGNCR   0000200
#define ICRNL   0000400
#define INLCR   0000100
#define OPOST   0000001
#define ONLCR   0000004
#define ISIG    0000001
#define ICANON  0000002
#define ECHO    0000010
#define ECHOE   0000020
#define ECHOCTL 0001000
#define NOFLSH  0000200

static const struct termios_noyau defaut = {
    .c_iflag = ICRNL | 02000 /* IXON */ | 0040000 /* IUTF8 */,
    .c_oflag = OPOST | ONLCR,
    .c_cflag = 017 /* B38400 */ | 060 /* CS8 */ | 0200 /* CREAD */,
    .c_lflag = ISIG | ICANON | ECHO | ECHOE | 040 /* ECHOK */ | ECHOCTL | 04000 /* ECHOKE */ | 0100000 /* IEXTEN */,
    .c_cc = { [VINTR] = 3, [VQUIT] = 034, [VERASE] = 0177, [VKILL] = 025, [VEOF] = 4,
              [5] = 0 /* VTIME */, [6] = 1 /* VMIN */, [8] = 021, [9] = 023, [VSUSP] = 032,
              [12] = 022, [VWERASE] = 027, [15] = 026 },
};

struct pty {
    struct tube entree;                /* maitre -> esclave (ce qu'on tape) */
    struct tube sortie;                /* esclave -> maitre (ce que le shell ecrit) */
    struct termios_noyau reglages;
    uint16_t fenetre[4];               /* struct winsize : lignes, colonnes, x, y */
    uint32_t numero;
    int maitre_ouvert, esclaves, deja_ouvert, verrou;
    uint32_t pgrp, sid;                /* groupe au premier plan, session qui le controle */
    uint32_t fins;                     /* Ctrl+D sur une ligne vide : lectures qui rendront 0 */
    char ligne[512];                   /* ligne en cours d'edition (ICANON) */
    uint32_t ligne_lg;
};

static struct pty *ptys[PTY_MAX];

static int memoire_ok(uint32_t adresse, uint32_t taille) {
    return pages_utilisateur_valide(tache_repertoire(), adresse, taille);
}

int pty_existe(uint32_t n) { return n < PTY_MAX && ptys[n] != 0; }

int pty_numero_chemin(const char *chemin) {
    const char *p = "/dev/pts/";
    while (*p && *chemin == *p) { p++; chemin++; }
    if (*p || !*chemin) return -1;
    uint32_t n = 0;
    for (; *chemin; chemin++) {
        if (*chemin < '0' || *chemin > '9' || n > 1000) return -1;
        n = n * 10 + (uint32_t)(*chemin - '0');
    }
    return n < PTY_MAX ? (int)n : -1;
}

int pty_de_session(uint32_t sid) {
    if (!sid) return -1;
    for (uint32_t i = 0; i < PTY_MAX; i++)
        if (ptys[i] && ptys[i]->sid == sid && ptys[i]->maitre_ouvert) return (int)i;
    return -1;
}

uint32_t pty_numero_periph(struct objet *o) {
    return o->pty_maitre ? 0x0502 : 0x8800 | o->pty->numero;
}

struct objet *pty_ouvrir_maitre(int drapeaux, int *erreur) {
    uint32_t n = 0;
    while (n < PTY_MAX && ptys[n]) n++;
    if (n == PTY_MAX) { *erreur = -ENOSPC; return 0; }
    struct pty *p = kmalloc(sizeof *p);
    struct objet *o = objet_nouveau(OBJ_PTY, drapeaux);
    if (!p || !o) { kfree(p); kfree(o); *erreur = -ENOMEM; return 0; }
    for (uint32_t i = 0; i < sizeof *p; i++) ((uint8_t *)p)[i] = 0;
    p->entree.lecteurs = p->entree.ecrivains = 1;
    p->sortie.lecteurs = p->sortie.ecrivains = 1;   /* avant le premier esclave : le maitre attend */
    p->reglages = defaut;
    p->fenetre[0] = 24; p->fenetre[1] = 80;
    p->numero = n;
    p->maitre_ouvert = 1;
    p->verrou = 1;                     /* comme Linux : unlockpt avant d'ouvrir l'esclave */
    ptys[n] = p;
    o->pty = p;
    o->pty_maitre = 1;
    return o;
}

struct objet *pty_ouvrir_esclave(uint32_t n, int drapeaux, int *erreur) {
    struct pty *p = n < PTY_MAX ? ptys[n] : 0;
    if (!p || !p->maitre_ouvert) { *erreur = -ENOENT; return 0; }
    if (p->verrou) { *erreur = -EIO; return 0; }
    struct objet *o = objet_nouveau(OBJ_PTY, drapeaux & ~O_NOCTTY);
    if (!o) { *erreur = -ENOMEM; return 0; }
    uint32_t f = irq_couper();
    p->esclaves++;
    p->deja_ouvert = 1;
    p->sortie.ecrivains = 1;
    irq_restaurer(f);
    o->pty = p;
    o->pty_maitre = 0;
    /* un chef de session sans terminal qui l'ouvre en fait son terminal de controle */
    struct processus_info *moi = tache_processus();
    if (!(drapeaux & O_NOCTTY) && !p->sid && moi->sid == tache_tgid() && pty_de_session(moi->sid) < 0) {
        p->sid = moi->sid;
        p->pgrp = moi->pgid;
    }
    return o;
}

void pty_fermer(struct objet *o) {
    struct pty *p = o->pty;
    uint32_t f = irq_couper();
    uint32_t groupe = 0;
    if (o->pty_maitre) {
        p->maitre_ouvert = 0;
        p->entree.ecrivains = 0;       /* l'esclave lira la fin */
        p->sortie.lecteurs = 0;        /* et ses ecritures echoueront (EIO) */
        p->entree.arrivees++; p->sortie.departs++;
        groupe = p->sid ? p->pgrp : 0;
    } else if (--p->esclaves == 0) {
        p->sortie.ecrivains = 0;       /* le maitre lira EIO */
        p->sortie.arrivees++;
    }
    tache_es_signaler(&p->entree);
    tache_es_signaler(&p->sortie);
    int libre = !p->maitre_ouvert && p->esclaves == 0;
    if (libre) ptys[p->numero] = 0;
    irq_restaurer(f);
    if (groupe) signal_envoyer_groupe(groupe, SIGHUP);
    if (libre) kfree(p);
}

/* ---------- La discipline de ligne ---------- */

/* Vers le maitre sans attendre (echo) : si xterm ne lit plus, l'echo se perd */
static void vers_maitre(struct pty *p, const char *s, uint32_t n) {
    tube_ecrire(&p->sortie, (const uint8_t *)s, n, 1);
}

static void echo(struct pty *p, char c) {
    if (!(p->reglages.c_lflag & ECHO)) return;
    if ((uint8_t)c < ' ' && c != '\n' && c != '\t' && c != '\r' && (p->reglages.c_lflag & ECHOCTL)) {
        char s[2] = { '^', (char)(c + '@') };
        vers_maitre(p, s, 2);
        return;
    }
    if (c == '\n' && (p->reglages.c_oflag & (OPOST | ONLCR)) == (OPOST | ONLCR)) { vers_maitre(p, "\r\n", 2); return; }
    vers_maitre(p, &c, 1);
}

static void effacer_un(struct pty *p) {
    if (!p->ligne_lg) return;
    p->ligne_lg--;
    if ((p->reglages.c_lflag & (ECHO | ECHOE)) == (ECHO | ECHOE)) vers_maitre(p, "\b \b", 3);
}

/* Un octet tape sur le maitre. 0, ou -EAGAIN si l'esclave n'a plus de place (mode brut). */
static int tape(struct pty *p, char c, int sans_attente) {
    struct termios_noyau *r = &p->reglages;
    if (c == '\r') {
        if (r->c_iflag & IGNCR) return 0;
        if (r->c_iflag & ICRNL) c = '\n';
    } else if (c == '\n' && (r->c_iflag & INLCR)) c = '\r';

    if (r->c_lflag & ISIG) {
        int sig = c == (char)r->c_cc[VINTR] ? SIGINT : c == (char)r->c_cc[VQUIT] ? SIGQUIT
                : c == (char)r->c_cc[VSUSP] ? SIGTSTP : 0;
        if (sig && c) {
            if (!(r->c_lflag & NOFLSH)) {
                uint32_t f = irq_couper();
                p->ligne_lg = 0;
                p->entree.taille = 0;
                p->entree.departs++;
                irq_restaurer(f);
            }
            echo(p, c);
            if (p->pgrp) signal_envoyer_groupe(p->pgrp, sig);
            return 0;
        }
    }

    if (r->c_lflag & ICANON) {
        if (c == (char)r->c_cc[VERASE] || c == '\b') { effacer_un(p); return 0; }
        if (c == (char)r->c_cc[VKILL]) { while (p->ligne_lg) effacer_un(p); return 0; }
        if (c == (char)r->c_cc[VWERASE]) {
            while (p->ligne_lg && p->ligne[p->ligne_lg - 1] == ' ') effacer_un(p);
            while (p->ligne_lg && p->ligne[p->ligne_lg - 1] != ' ') effacer_un(p);
            return 0;
        }
        int fin = c == (char)r->c_cc[VEOF];
        if (!fin) {
            if (p->ligne_lg < sizeof p->ligne - 1 || c == '\n') p->ligne[p->ligne_lg++] = c;
            echo(p, c);
        }
        if (fin || c == '\n') {        /* la ligne est prete : le shell peut la lire */
            if (fin && !p->ligne_lg) { p->fins++; p->entree.arrivees++; tache_es_signaler(&p->entree); return 0; }
            uint32_t n = p->ligne_lg;
            p->ligne_lg = 0;
            tube_ecrire(&p->entree, (const uint8_t *)p->ligne, n, 0);
        }
        return 0;
    }
    int n = tube_ecrire(&p->entree, (const uint8_t *)&c, 1, sans_attente);
    if (n < 0) return n == -EPIPE ? 0 : n;
    echo(p, c);
    return 0;
}

int pty_ecrire(struct objet *o, const uint8_t *tampon, uint32_t taille) {
    struct pty *p = o->pty;
    int sans_attente = o->drapeaux & O_NONBLOCK;
    char morceau[128];
    uint32_t fait = 0;
    if (o->pty_maitre) {
        while (fait < taille) {
            uint32_t n = taille - fait < sizeof morceau ? taille - fait : sizeof morceau;
            if (copie_sure(morceau, tampon + fait, n) < 0) return fait ? (int)fait : -EFAULT;
            for (uint32_t i = 0; i < n; i++) {
                int e = tape(p, morceau[i], sans_attente);
                if (e < 0) return fait + i ? (int)(fait + i) : e;
            }
            fait += n;
        }
        return (int)fait;
    }
    /* l'esclave ecrit : ONLCR */
    int onlcr = (p->reglages.c_oflag & (OPOST | ONLCR)) == (OPOST | ONLCR);
    while (fait < taille) {
        uint32_t n = taille - fait < 64 ? taille - fait : 64, m = 0;
        char brut[64];
        if (copie_sure(brut, tampon + fait, n) < 0) return fait ? (int)fait : -EFAULT;
        for (uint32_t i = 0; i < n; i++) {
            if (brut[i] == '\n' && onlcr) morceau[m++] = '\r';
            morceau[m++] = brut[i];
        }
        int e = tube_ecrire(&p->sortie, (const uint8_t *)morceau, m, sans_attente);
        if (e < 0) {
            if (e == -EPIPE) e = -EIO;            /* le maitre est parti */
            return fait ? (int)fait : e;
        }
        if ((uint32_t)e < m) return (int)(fait + n);   /* sans attente, coupe : on compte tout le morceau */
        fait += n;
    }
    return (int)fait;
}

int pty_lire(struct objet *o, uint8_t *tampon, uint32_t taille) {
    struct pty *p = o->pty;
    int sans_attente = o->drapeaux & O_NONBLOCK;
    if (o->pty_maitre) {
        if (!p->deja_ouvert && !p->sortie.taille && sans_attente) return -EAGAIN;
        int n = tube_lire(&p->sortie, tampon, taille, sans_attente);
        return n == 0 ? -EIO : n;      /* plus aucun esclave : EIO, comme Linux */
    }
    /* L'esclave : en mode ligne (ICANON), une lecture rend au plus une ligne, comme Linux */
    for (;;) {
        uint32_t gen_es = tache_es_generation();
        uint32_t f = irq_couper();
        struct tube *t = &p->entree;
        if (t->taille) {
            uint32_t n = taille < t->taille ? taille : t->taille;
            if (p->reglages.c_lflag & ICANON)
                for (uint32_t i = 0; i < n; i++)
                    if (t->donnees[(t->debut + i) % TUBE_TAILLE] == '\n') { n = i + 1; break; }
            irq_restaurer(f);
            return tube_lire(t, tampon, n, 1);
        }
        if (p->fins) { p->fins--; irq_restaurer(f); return 0; }   /* Ctrl+D sur une ligne vide */
        int fini = !t->ecrivains;
        irq_restaurer(f);
        if (fini) return 0;                    /* le maitre est parti */
        if (sans_attente) return -EAGAIN;
        if (signal_interrompt()) return -EINTR;
        tache_attendre_es(gen_es, t, 10);
    }
}

uint16_t pty_etat(struct objet *o) {
    struct pty *p = o->pty;
    uint16_t pret = 0;
    if (o->pty_maitre) {
        if (p->sortie.taille) pret |= 0x001;
        if (!p->sortie.ecrivains) pret |= 0x001 | 0x010;
        if (p->entree.taille < TUBE_TAILLE) pret |= 0x004;
    } else {
        if (p->entree.taille || p->fins) pret |= 0x001;
        if (!p->entree.ecrivains) pret |= 0x001 | 0x010;
        if (p->sortie.taille < TUBE_TAILLE) pret |= 0x004;
    }
    return pret;
}

uint32_t pty_evenements(struct objet *o, int sortie) {
    struct pty *p = o->pty;
    if (o->pty_maitre) return sortie ? p->entree.departs : p->sortie.arrivees;
    return sortie ? p->sortie.departs : p->entree.arrivees;
}

/* ---------- ioctl ---------- */

int pty_ioctl(struct objet *o, uint32_t commande, uint32_t arg) {
    struct pty *p = o->pty;
    struct processus_info *moi = tache_processus();
    switch (commande) {
    case 0x5401:                                           /* TCGETS */
        if (!memoire_ok(arg, sizeof p->reglages)) return -EFAULT;
        *(struct termios_noyau *)arg = p->reglages;
        return 0;
    case 0x5402: case 0x5403: case 0x5404: {               /* TCSETS, TCSETSW, TCSETSF */
        if (!memoire_ok(arg, sizeof p->reglages)) return -EFAULT;
        uint32_t f = irq_couper();
        uint32_t avant = p->reglages.c_lflag;
        p->reglages = *(struct termios_noyau *)arg;
        if (commande == 0x5404) { p->entree.taille = 0; p->ligne_lg = 0; }
        if ((avant & ICANON) && !(p->reglages.c_lflag & ICANON) && p->ligne_lg) {
            uint32_t n = p->ligne_lg;      /* passage en mode brut : la ligne commencee devient lisible */
            p->ligne_lg = 0;
            irq_restaurer(f);
            tube_ecrire(&p->entree, (const uint8_t *)p->ligne, n, 1);
            return 0;
        }
        irq_restaurer(f);
        return 0;
    }
    case 0x5413:                                           /* TIOCGWINSZ */
        if (!memoire_ok(arg, 8)) return -EFAULT;
        for (int i = 0; i < 4; i++) ((uint16_t *)arg)[i] = p->fenetre[i];
        return 0;
    case 0x5414: {                                         /* TIOCSWINSZ : SIGWINCH si ca change */
        if (!memoire_ok(arg, 8)) return -EFAULT;
        int change = 0;
        for (int i = 0; i < 4; i++) {
            if (p->fenetre[i] != ((uint16_t *)arg)[i]) change = 1;
            p->fenetre[i] = ((uint16_t *)arg)[i];
        }
        if (change && p->pgrp) signal_envoyer_groupe(p->pgrp, SIGWINCH);
        return 0;
    }
    case 0x80045430:                                       /* TIOCGPTN : ptsname */
        if (!o->pty_maitre) return -ENOTTY;
        if (!memoire_ok(arg, 4)) return -EFAULT;
        *(uint32_t *)arg = p->numero;
        return 0;
    case 0x40045431:                                       /* TIOCSPTLCK : unlockpt */
        if (!o->pty_maitre) return -ENOTTY;
        if (!memoire_ok(arg, 4)) return -EFAULT;
        p->verrou = *(int32_t *)arg != 0;
        return 0;
    case 0x80045439:                                       /* TIOCGPTLCK */
        if (!o->pty_maitre) return -ENOTTY;
        if (!memoire_ok(arg, 4)) return -EFAULT;
        *(int32_t *)arg = p->verrou;
        return 0;
    case 0x540E:                                           /* TIOCSCTTY : mon terminal de controle */
        if (moi->sid != tache_tgid()) return -EPERM;       /* seul un chef de session */
        if (p->sid && p->sid != moi->sid && !arg) return -EPERM;
        p->sid = moi->sid;
        p->pgrp = moi->pgid;
        return 0;
    case 0x5422:                                           /* TIOCNOTTY */
        if (p->sid == moi->sid) { p->sid = 0; p->pgrp = 0; }
        return 0;
    case 0x540F:                                           /* TIOCGPGRP */
        if (!memoire_ok(arg, 4)) return -EFAULT;
        if (!o->pty_maitre && p->sid != moi->sid) return -ENOTTY;
        *(uint32_t *)arg = p->pgrp;
        return 0;
    case 0x5410:                                           /* TIOCSPGRP */
        if (!memoire_ok(arg, 4)) return -EFAULT;
        if (!o->pty_maitre && p->sid != moi->sid) return -ENOTTY;
        if (*(int32_t *)arg <= 0) return -EINVAL;
        p->pgrp = *(uint32_t *)arg;
        return 0;
    case 0x5429:                                           /* TIOCGSID */
        if (!memoire_ok(arg, 4)) return -EFAULT;
        if (!p->sid) return -ENOTTY;
        *(uint32_t *)arg = p->sid;
        return 0;
    case 0x541B:                                           /* FIONREAD */
        if (!memoire_ok(arg, 4)) return -EFAULT;
        *(uint32_t *)arg = o->pty_maitre ? p->sortie.taille : p->entree.taille;
        return 0;
    case 0x540B: {                                         /* TCFLSH : 0 entree, 1 sortie, 2 les deux */
        uint32_t f = irq_couper();
        if (arg == 0 || arg == 2) { p->entree.taille = 0; p->ligne_lg = 0; p->entree.departs++; }
        if (arg == 1 || arg == 2) { p->sortie.taille = 0; p->sortie.departs++; }
        irq_restaurer(f);
        tache_es_signaler(&p->entree);
        tache_es_signaler(&p->sortie);
        return arg > 2 ? -EINVAL : 0;
    }
    case 0x5420:                                           /* TIOCPKT : seulement "non" */
        if (!memoire_ok(arg, 4)) return -EFAULT;
        return *(int32_t *)arg ? -EINVAL : 0;
    case 0x540A: case 0x5409: case 0x5425:                 /* TCXONC, TCSBRK, TCSBRKP */
        return 0;
    default:
        return -ENOTTY;
    }
}
