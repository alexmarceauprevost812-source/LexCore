/* LexCore - signaux POSIX
 * Le cadre de pile construit pour un gestionnaire est celui de Linux i386
 * (struct sigframe / struct rt_sigframe) : glibc le defait avec sigreturn. */
#include "signaux.h"
#include "processus.h"
#include "interruptions.h"
#include "memoire.h"
#include "tache.h"
#include "io.h"

#define EINTR   4
#define ESRCH   3
#define EFAULT  14
#define EINVAL  22

#define SIG_DFL 0
#define SIG_IGN 1
#define SA_SIGINFO   0x00000004u
#define SA_RESTORER  0x04000000u
#define SA_RESTART   0x10000000u
#define SA_NODEFER   0x40000000u
#define SA_RESETHAND 0x80000000u

#define BIT(sig)          (1ull << ((sig) - 1))
#define NON_BLOQUABLES    (BIT(SIGKILL) | BIT(SIGSTOP))

/* Contexte sauve sur la pile du programme : struct sigcontext de Linux i386 (88 octets) */
struct contexte {
    uint32_t gs, fs, es, ds;
    uint32_t edi, esi, ebp, esp, ebx, edx, ecx, eax;
    uint32_t trapno, err, eip, cs, eflags, esp_signal, ss;
    uint32_t fpstate, oldmask, cr2;
};

struct cadre {                          /* struct sigframe */
    uint32_t retour, sig;
    struct contexte sc;
    uint32_t extramask;
    uint8_t  code[8];
};

struct cadre_rt {                       /* struct rt_sigframe */
    uint32_t retour, sig, pinfo, puc;
    uint32_t info[32];                  /* siginfo_t (128 octets) */
    uint32_t uc_flags, uc_link, ss_sp, ss_flags, ss_size;
    struct contexte mc;
    uint64_t uc_masque;
    uint8_t  code[8];
};

static int memoire_ok(uint32_t adresse, uint32_t taille) {
    return pages_utilisateur_valide(tache_repertoire(), adresse, taille);
}

/* Appels jamais repris apres un gestionnaire, meme avec SA_RESTART (comme Linux) :
 * pause, sigsuspend, nanosleep, clock_nanosleep, poll, ppoll, select */
static int reprenable(uint32_t appel) {
    switch (appel) {
    case 29: case 179: case 162: case 267: case 407: case 168: case 309: case 414: case 142:
        return 0;
    default:
        return 1;
    }
}

/* Action par defaut : 1 = terminer, 0 = ignorer (pas d'arret/reprise de processus pour l'instant) */
static int defaut_termine(int sig) {
    switch (sig) {
    case SIGCHLD: case 18 /* SIGCONT */: case 23 /* SIGURG */: case 28 /* SIGWINCH */:
    case SIGSTOP: case 20 /* SIGTSTP */: case 21 /* SIGTTIN */: case 22 /* SIGTTOU */:
        return 0;
    default:
        return sig < 32;                /* signaux temps reel : terminer aussi, sauf 32+ ignores */
    }
}

static int ignore(struct signaux *s, int sig) {
    uint32_t g = s->actions[sig].gestionnaire;
    if (sig == SIGKILL) return 0;
    return g == SIG_IGN || (g == SIG_DFL && !defaut_termine(sig));
}

void signal_envoyer_a(struct processus_info *p, uint32_t id, int sig) {
    if (!p || sig < 1 || sig > NSIG) return;
    uint32_t f = irq_couper();
    if (!ignore(&p->signaux, sig)) {
        p->signaux.attente |= BIT(sig);
        (void)id;
        tache_reveiller_processus(p);   /* un appel bloquant (dans n'importe quel thread) doit le remarquer */
    }
    irq_restaurer(f);
}

int signal_envoyer(int pid, int sig) {
    if (sig < 0 || sig > NSIG) return -EINVAL;
    struct processus_info *p = tache_processus_de((uint32_t)pid);
    if (!p) return -ESRCH;
    if (sig) signal_envoyer_a(p, (uint32_t)pid, sig);
    return 0;
}

struct envoi { uint32_t pgid; int sig, trouves; };

static void envoyer_si_groupe(uint32_t id, struct processus_info *p, void *ctx) {
    struct envoi *e = ctx;
    if (e->pgid != 0 && p->pgid != e->pgid) return;
    if (e->pgid == 0 && id == 1) return;
    e->trouves++;
    if (e->sig) signal_envoyer_a(p, id, e->sig);
}

/* pgid = 0 : tous les processus (kill -1) */
int signal_envoyer_groupe(uint32_t pgid, int sig) {
    if (sig < 0 || sig > NSIG) return -EINVAL;
    struct envoi e = { pgid, sig, 0 };
    tache_pour_chaque_processus(envoyer_si_groupe, &e);
    return e.trouves ? 0 : -ESRCH;
}

static uint64_t livrables(struct signaux *s) {
    return s->attente & ~(tache_masque()->bloques & ~NON_BLOQUABLES);
}

int signal_interrompt(void) {
    struct processus_info *p = tache_processus();
    if (p && tache_doit_mourir()) return 1;   /* un autre thread a termine le processus */
    return p && livrables(&p->signaux) != 0;
}

int signal_faute(int sig) {
    struct processus_info *p = tache_processus();
    if (!p) return 0;
    struct signaux *s = &p->signaux;
    uint32_t g = s->actions[sig].gestionnaire;
    if (g == SIG_DFL || g == SIG_IGN || (tache_masque()->bloques & BIT(sig))) return 0;
    s->attente |= BIT(sig);
    return 1;
}

static void sauver_contexte(struct contexte *c, struct registres *r, uint32_t fpu, uint32_t masque) {
    c->gs = r->gs; c->fs = r->fs; c->es = r->es; c->ds = r->ds;
    c->edi = r->edi; c->esi = r->esi; c->ebp = r->ebp; c->esp = r->esp_utilisateur;
    c->ebx = r->ebx; c->edx = r->edx; c->ecx = r->ecx; c->eax = r->eax;
    c->trapno = r->numero; c->err = r->code_erreur; c->eip = r->eip; c->cs = r->cs;
    c->eflags = r->eflags; c->esp_signal = r->esp_utilisateur; c->ss = r->ss;
    c->fpstate = fpu; c->oldmask = masque; c->cr2 = 0;
}

static uint32_t terminer(uint32_t esp, int code) {
    tache_terminer_courante(code);
    return ordonnanceur(esp);
}

uint32_t signaux_livrer(uint32_t esp) {
    struct registres *r = (struct registres *)esp;
    if ((r->cs & 3) != 3) return esp;
    struct processus_info *p = tache_processus();
    if (!p) return esp;
    if (tache_doit_mourir()) return terminer(esp, 0);   /* exit_group d'un autre thread */
    struct signaux *s = &p->signaux;

    for (;;) {
        uint64_t prets = livrables(s);
        if (!prets) return esp;
        int sig = 1;
        while (!(prets & BIT(sig))) sig++;
        s->attente &= ~BIT(sig);
        struct action_signal *a = &s->actions[sig];

        if (sig == SIGKILL || a->gestionnaire == SIG_DFL) {
            if (!defaut_termine(sig)) continue;
            return terminer(esp, TUE_PAR(sig));
        }
        if (a->gestionnaire == SIG_IGN) continue;

        /* appel systeme interrompu : le refaire si SA_RESTART, sinon il renvoie EINTR */
        if (r->numero == 0x80 && r->eax == (uint32_t)-EINTR && (a->drapeaux & SA_RESTART)
            && reprenable(tache_dernier_appel())) {
            r->eax = tache_dernier_appel();
            r->eip -= 2;                /* rejouer "int $0x80" */
        }

        uint64_t ancien = tache_masque()->suspendu ? tache_masque()->masque_sauve : tache_masque()->bloques;
        tache_masque()->suspendu = 0;

        /* registres FPU/SSE sauves sur la pile, alignes sur 16 octets */
        uint32_t sp = r->esp_utilisateur - 128;
        sp = (sp - 512) & ~15u;
        uint32_t fpu = sp;
        int rt = (a->drapeaux & SA_SIGINFO) != 0;
        uint32_t taille = rt ? sizeof(struct cadre_rt) : sizeof(struct cadre);
        sp = ((sp - taille + 4) & ~15u) - 4;           /* comme Linux : (sp + 4) aligne */
        if (!memoire_ok(sp, r->esp_utilisateur - sp)) return terminer(esp, TUE_PAR(SIGSEGV));
        __asm__ volatile ("fxsave (%0)" : : "r"(fpu) : "memory");

        if (rt) {
            struct cadre_rt *c = (struct cadre_rt *)sp;
            uint8_t *z = (uint8_t *)c;
            for (uint32_t i = 0; i < sizeof *c; i++) z[i] = 0;
            c->sig = (uint32_t)sig;
            c->pinfo = (uint32_t)&c->info;
            c->puc = (uint32_t)&c->uc_flags;
            c->info[0] = (uint32_t)sig;                /* si_signo ; si_code = SI_USER */
            c->ss_flags = 2;                           /* SS_DISABLE */
            sauver_contexte(&c->mc, r, fpu, (uint32_t)ancien);
            c->uc_masque = ancien;
            static const uint8_t code_rt[8] = { 0xB8, 173, 0, 0, 0, 0xCD, 0x80, 0 };   /* mov $173,%eax ; int $0x80 */
            for (int i = 0; i < 8; i++) c->code[i] = code_rt[i];
            c->retour = (a->drapeaux & SA_RESTORER) ? a->restaurateur : (uint32_t)c->code;
            r->edx = c->pinfo;
            r->ecx = c->puc;
        } else {
            struct cadre *c = (struct cadre *)sp;
            c->sig = (uint32_t)sig;
            sauver_contexte(&c->sc, r, fpu, (uint32_t)ancien);
            c->extramask = (uint32_t)(ancien >> 32);
            static const uint8_t code[8] = { 0x58, 0xB8, 119, 0, 0, 0, 0xCD, 0x80 };  /* pop %eax ; mov $119,%eax ; int $0x80 */
            for (int i = 0; i < 8; i++) c->code[i] = code[i];
            c->retour = (a->drapeaux & SA_RESTORER) ? a->restaurateur : (uint32_t)c->code;
            r->edx = r->ecx = 0;
        }

        tache_masque()->bloques |= a->masque;
        if (!(a->drapeaux & SA_NODEFER)) tache_masque()->bloques |= BIT(sig);
        tache_masque()->bloques &= ~NON_BLOQUABLES;
        uint32_t gestionnaire = a->gestionnaire;
        if (a->drapeaux & SA_RESETHAND) a->gestionnaire = SIG_DFL;

        r->eip = gestionnaire;
        r->esp_utilisateur = sp;
        r->eax = (uint32_t)sig;
        r->cs = 0x1B;
        r->ss = r->ds = r->es = 0x23;
        r->eflags &= ~0x500u;                          /* TF et DF a zero, comme Linux */
        return esp;                                    /* un seul gestionnaire a la fois */
    }
}

/* sigreturn : remettre les registres et le masque sauves dans le cadre */
uint32_t sys_sigreturn(struct registres *r, int rt) {
    struct contexte *c;
    uint64_t masque;
    uint32_t sp = r->esp_utilisateur;
    if (rt) {
        struct cadre_rt *cadre = (struct cadre_rt *)(sp - 4);
        if (!memoire_ok((uint32_t)cadre, sizeof *cadre)) return terminer((uint32_t)r, TUE_PAR(SIGSEGV));
        c = &cadre->mc;
        masque = cadre->uc_masque;
    } else {
        struct cadre *cadre = (struct cadre *)(sp - 8);
        if (!memoire_ok((uint32_t)cadre, sizeof *cadre)) return terminer((uint32_t)r, TUE_PAR(SIGSEGV));
        c = &cadre->sc;
        masque = c->oldmask | ((uint64_t)cadre->extramask << 32);
    }
    tache_masque()->bloques = masque & ~NON_BLOQUABLES;

    r->edi = c->edi; r->esi = c->esi; r->ebp = c->ebp; r->ebx = c->ebx;
    r->edx = c->edx; r->ecx = c->ecx; r->eax = c->eax;
    r->eip = c->eip;
    r->esp_utilisateur = c->esp;
    r->eflags = (r->eflags & ~0x40DD5u) | (c->eflags & 0x40DD5u) | 0x200;   /* IF toujours actif */
    r->cs = 0x1B;
    r->ss = r->ds = r->es = r->fs = 0x23;
    r->gs = (c->gs & 0xFFFF) == 0x33 ? 0x33 : 0x23;    /* TLS du programme ou segment normal */

    /* FPU/SSE : copie alignee, MXCSR nettoye (une valeur interdite ferait planter le noyau) */
    if (c->fpstate && memoire_ok(c->fpstate, 512)) {
        static uint8_t tampon[512 + 16];
        uint8_t *a = (uint8_t *)(((uint32_t)tampon + 15) & ~15u);
        for (int i = 0; i < 512; i++) a[i] = ((uint8_t *)c->fpstate)[i];
        *(uint32_t *)(a + 24) &= 0xFFFF;
        __asm__ volatile ("fxrstor (%0)" : : "r"(a) : "memory");
    }
    return (uint32_t)r;
}

int32_t sys_rt_sigaction(int sig, uint32_t action, uint32_t ancienne, uint32_t taille) {
    if (sig < 1 || sig > NSIG || taille != 8) return -EINVAL;
    if (action && (sig == SIGKILL || sig == SIGSTOP)) return -EINVAL;
    if ((action && !memoire_ok(action, 20)) || (ancienne && !memoire_ok(ancienne, 20))) return -EFAULT;
    struct signaux *s = &tache_processus()->signaux;
    struct action_signal *a = &s->actions[sig];
    struct action_signal copie = *a;
    if (action) {                                   /* struct sigaction du noyau Linux i386 */
        uint32_t *u = (uint32_t *)action;
        a->gestionnaire = u[0];
        a->drapeaux = u[1];
        a->restaurateur = u[2];
        a->masque = (u[3] | ((uint64_t)u[4] << 32)) & ~NON_BLOQUABLES;
        if (ignore(s, sig)) s->attente &= ~BIT(sig);   /* POSIX : un signal ignore en attente disparait */
    }
    if (ancienne) {
        uint32_t *u = (uint32_t *)ancienne;
        u[0] = copie.gestionnaire; u[1] = copie.drapeaux; u[2] = copie.restaurateur;
        u[3] = (uint32_t)copie.masque; u[4] = (uint32_t)(copie.masque >> 32);
    }
    return 0;
}

int32_t sys_rt_sigprocmask(int comment, uint32_t masque, uint32_t ancien, uint32_t taille) {
    if (taille != 8) return -EINVAL;
    if ((masque && !memoire_ok(masque, 8)) || (ancien && !memoire_ok(ancien, 8))) return -EFAULT;
    uint64_t avant = tache_masque()->bloques;
    if (masque) {
        uint64_t m = *(uint64_t *)masque;
        if (comment == 0) tache_masque()->bloques |= m;              /* SIG_BLOCK */
        else if (comment == 1) tache_masque()->bloques &= ~m;        /* SIG_UNBLOCK */
        else if (comment == 2) tache_masque()->bloques = m;          /* SIG_SETMASK */
        else return -EINVAL;
        tache_masque()->bloques &= ~NON_BLOQUABLES;
    }
    if (ancien) *(uint64_t *)ancien = avant;
    return 0;
}

int32_t sys_rt_sigpending(uint32_t masque, uint32_t taille) {
    if (taille != 8) return -EINVAL;
    if (!memoire_ok(masque, 8)) return -EFAULT;
    struct signaux *s = &tache_processus()->signaux;
    *(uint64_t *)masque = s->attente & tache_masque()->bloques;
    return 0;
}

int32_t sys_pause(void) {
    while (!signal_interrompt()) tache_dormir(10);
    return -EINTR;
}

int32_t sys_rt_sigsuspend(uint32_t masque, uint32_t taille) {
    if (taille != 8) return -EINVAL;
    if (!memoire_ok(masque, 8)) return -EFAULT;
    tache_masque()->masque_sauve = tache_masque()->bloques;
    tache_masque()->suspendu = 1;
    tache_masque()->bloques = *(uint64_t *)masque & ~NON_BLOQUABLES;
    return sys_pause();                 /* le masque d'origine revient apres le gestionnaire */
}

void signaux_execve(struct signaux *s) {
    for (int sig = 1; sig <= NSIG; sig++) {
        struct action_signal *a = &s->actions[sig];
        if (a->gestionnaire != SIG_IGN) a->gestionnaire = SIG_DFL;
        a->drapeaux = a->restaurateur = 0;
        a->masque = 0;
    }
    tache_masque()->suspendu = 0;
}
