/* SPDX-License-Identifier: GPL-3.0-or-later */
/* systeme : ce que wineboot a demande au noyau (v0.20).
 * Liens symboliques, socket sur le disque, posix_spawn (clone facon vfork),
 * segments TLS, /proc/meminfo, /proc/stat, /sys, sysinfo, sync.
 * Code de sortie 0 si tout se passe comme sous Linux. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <spawn.h>
#include <signal.h>
#include <pthread.h>
#include <poll.h>
#include <unistd.h>
#include <asm/ldt.h>
#include <sys/mman.h>
#include <sys/uio.h>
#include <stdint.h>
#include <sched.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysinfo.h>
#include <sys/un.h>
#include <sys/wait.h>

extern char **environ;
static int echecs;

static void verifier(int ok, const char *quoi) {
    printf("  %s %s\n", ok ? "[ok]   " : "[ECHEC]", quoi);
    if (!ok) echecs++;
}

/* le texte d'un fichier de /proc ou /sys (taille 0 dans stat : on lit jusqu'a la fin) */
static int lire_tout(const char *chemin, char *t, int max) {
    int fd = open(chemin, O_RDONLY), n = 0, r;
    if (fd < 0) return -1;
    while (n < max - 1 && (r = read(fd, t + n, max - 1 - n)) > 0) n += r;
    close(fd);
    t[n] = 0;
    return n;
}

static volatile int signal_recu;
static void gestionnaire(int sig) { (void)sig; signal_recu = 1; }

static unsigned lire_fs(void) { unsigned v; __asm__ volatile ("mov %%fs, %0" : "=r"(v)); return v & 0xFFFF; }
static unsigned lire_gs(void) { unsigned v; __asm__ volatile ("mov %%gs, %0" : "=r"(v)); return v & 0xFFFF; }

static int tls_prendre(void) {
    struct user_desc d;
    memset(&d, 0, sizeof d);
    d.entry_number = (unsigned)-1;             /* le premier libre */
    d.limit = 0xFFFFF;
    d.seg_32bit = 1;
    d.limit_in_pages = 1;
    d.useable = 1;
    if (syscall(SYS_set_thread_area, &d) < 0) return -1;
    return (int)d.entry_number;
}

static void tls_rendre(int entree) {
    struct user_desc d;
    memset(&d, 0, sizeof d);                   /* base 0, limite 0, absent : l'entree est vide */
    d.entry_number = (unsigned)entree;
    d.read_exec_only = 1;
    d.seg_not_present = 1;
    syscall(SYS_set_thread_area, &d);
}

/* tgkill : le signal arrive au thread vise, pas a un autre */
static volatile pid_t tid_recu, tid_enfant;
static volatile int enfant_fini;
static void note_tid(int sig) { (void)sig; tid_recu = (pid_t)syscall(SYS_gettid); }
static void *enfant(void *x) {
    (void)x;
    tid_enfant = (pid_t)syscall(SYS_gettid);
    while (!tid_recu && !enfant_fini) usleep(1000);
    return 0;
}

/* sigaltstack : Wine retrouve son TEB par %esp, sur la pile de secours */
static char pile_secours[16384];
static volatile int sur_secours, dit_onstack;
static void sur_pile(int sig) {
    (void)sig;
    char ici;
    sur_secours = &ici >= pile_secours && &ici < pile_secours + sizeof pile_secours;
    stack_t st;
    dit_onstack = sigaltstack(0, &st) == 0 && (st.ss_flags & SS_ONSTACK);
}

/* "Verifie, puis utilise" : un thread retire la page pendant que l'autre dort dans
 * un appel systeme. Au reveil, le noyau doit rendre EFAULT, jamais planter. */
static void *page_volee;
static int tube_vol[2];
static void *voleur(void *rien) {
    (void)rien;
    usleep(100000);                              /* laisser l'autre thread s'endormir */
    munmap(page_volee, 4096);
    if (write(tube_vol[1], "x", 1) != 1) return 0;   /* le reveille */
    return 0;
}
static void voler_pendant(void) {
    page_volee = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    ((char *)page_volee)[0] = 1;                 /* la page existe vraiment */
}

int main(void) {
    printf("systeme : liens, socket, posix_spawn, TLS, /proc, /sys\n");
    char t[1024];

    /* liens symboliques (dosdevices/c: en est un pour Wine) */
    unlink("/tmp/lien"); unlink("/tmp/cible.txt");
    int fd = open("/tmp/cible.txt", O_CREAT | O_WRONLY | O_TRUNC, 0644);
    if (fd >= 0) { write(fd, "par le lien\n", 12); close(fd); }
    verifier(symlink("cible.txt", "/tmp/lien") == 0, "symlink (cible relative)");
    ssize_t n = readlink("/tmp/lien", t, sizeof t);
    verifier(n == 9 && memcmp(t, "cible.txt", 9) == 0, "readlink rend la cible");
    struct stat st;
    verifier(lstat("/tmp/lien", &st) == 0 && S_ISLNK(st.st_mode), "lstat : un lien");
    verifier(stat("/tmp/lien", &st) == 0 && S_ISREG(st.st_mode) && st.st_size == 12, "stat suit le lien");
    verifier(lire_tout("/tmp/lien", t, sizeof t) == 12 && strcmp(t, "par le lien\n") == 0, "open suit le lien");
    verifier(unlink("/tmp/lien") == 0 && access("/tmp/cible.txt", F_OK) == 0, "unlink du lien garde la cible");
    unlink("/tmp/cible.txt");

    /* une socket nommee est une vraie socket sur le disque */
    unlink("/tmp/prise");
    int s = socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un a = { .sun_family = AF_UNIX };
    strcpy(a.sun_path, "/tmp/prise");
    verifier(s >= 0 && bind(s, (struct sockaddr *)&a, sizeof a) == 0, "bind sur /tmp/prise");
    verifier(stat("/tmp/prise", &st) == 0 && S_ISSOCK(st.st_mode), "stat : S_ISSOCK");
    close(s);
    unlink("/tmp/prise");

    /* posix_spawn : glibc passe par clone(CLONE_VM | CLONE_VFORK) */
    pid_t pid;
    char *args[] = { "true", NULL };
    int etat = -1;
    verifier(posix_spawn(&pid, "/bin/true", NULL, NULL, args, environ) == 0
             && waitpid(pid, &etat, 0) == pid && WIFEXITED(etat) && WEXITSTATUS(etat) == 0,
             "posix_spawn de /bin/true, code 0");

    /* segments TLS : glibc en a deja un, Wine en demande d'autres */
    int e1 = tls_prendre(), e2 = tls_prendre();
    verifier(e1 >= 6 && e2 >= 6 && e1 != e2, "set_thread_area(-1) : deux entrees de plus, differentes");
    tls_rendre(e2);
    verifier(tls_prendre() == e2, "une entree rendue peut resservir");
    /* Wine met son TEB dans %fs : un signal ne doit pas le lui enlever (ni %gs a glibc) */
    unsigned sel = (unsigned)e1 * 8 + 3, gs_avant = lire_gs(), fs_avant = lire_fs();
    __asm__ volatile ("mov %0, %%fs" : : "r"(sel));
    signal(SIGUSR1, gestionnaire);
    raise(SIGUSR1);
    unsigned fs_apres = lire_fs(), gs_apres = lire_gs();
    __asm__ volatile ("mov %0, %%fs" : : "r"(fs_avant));
    verifier(signal_recu && fs_apres == sel && gs_apres == gs_avant, "apres un signal, %fs et %gs sont intacts");
    tls_rendre(e1); tls_rendre(e2);

    /* ce que Wine lit pour decrire la machine */
    unsigned long total = 0, libre = 0;
    verifier(lire_tout("/proc/meminfo", t, sizeof t) > 0
             && sscanf(strstr(t, "MemTotal:") ? strstr(t, "MemTotal:") : "", "MemTotal: %lu kB", &total) == 1
             && sscanf(strstr(t, "MemFree:") ? strstr(t, "MemFree:") : "", "MemFree: %lu kB", &libre) == 1
             && total > 100000 && libre > 0 && libre <= total, "/proc/meminfo : MemTotal et MemFree");
    verifier(lire_tout("/proc/stat", t, sizeof t) > 0 && strncmp(t, "cpu  ", 5) == 0 && strstr(t, "\ncpu0 "),
             "/proc/stat : lignes cpu et cpu0");
    verifier(open("/proc/meminfo", O_WRONLY) == -1 && errno == EACCES, "/proc/meminfo : lecture seule");
    verifier(lire_tout("/sys/devices/system/cpu/online", t, sizeof t) > 0 && strcmp(t, "0\n") == 0,
             "/sys/devices/system/cpu/online : un processeur");
    verifier(sysconf(_SC_NPROCESSORS_ONLN) == 1, "sysconf : 1 processeur en ligne");
    struct sysinfo si;
    verifier(sysinfo(&si) == 0 && si.totalram > 0 && si.freeram <= si.totalram && si.mem_unit > 0,
             "sysinfo : memoire totale et libre");

    /* sync et fsync vident vraiment le cache du disque */
    fd = open("/tmp/sync.txt", O_CREAT | O_WRONLY | O_TRUNC, 0644);
    verifier(fd >= 0 && write(fd, "x", 1) == 1 && fsync(fd) == 0 && fdatasync(fd) == 0, "fsync et fdatasync");
    if (fd >= 0) close(fd);
    sync();
    verifier(fsync(9999) == -1 && errno == EBADF, "fsync d'un mauvais descripteur : EBADF");
    unlink("/tmp/sync.txt");

    /* Wine vise un thread precis (suspendre, terminer) : le signal doit aller a lui */
    signal(SIGUSR2, note_tid);
    pthread_t th;
    if (pthread_create(&th, 0, enfant, 0) == 0) {
        for (int i = 0; i < 2000 && !tid_enfant; i++) usleep(1000);
        int r = (int)syscall(SYS_tgkill, getpid(), tid_enfant, SIGUSR2);
        for (int i = 0; i < 2000 && !tid_recu; i++) usleep(1000);
        enfant_fini = 1;
        pthread_join(th, 0);
        verifier(r == 0 && tid_recu == tid_enfant && tid_enfant != getpid(),
                 "tgkill : le signal arrive au thread vise");
    } else verifier(0, "tgkill : pthread_create");
    verifier(syscall(SYS_tgkill, getpid(), 99999, SIGUSR2) == -1 && errno == ESRCH, "tgkill d'un thread absent : ESRCH");

    /* sigaltstack + SA_ONSTACK */
    stack_t ss = { .ss_sp = pile_secours, .ss_size = sizeof pile_secours, .ss_flags = 0 }, vieux;
    verifier(sigaltstack(&ss, 0) == 0, "sigaltstack : pile de secours installee");
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = sur_pile;
    sa.sa_flags = SA_ONSTACK;
    sigaction(SIGUSR1, &sa, 0);
    raise(SIGUSR1);
    verifier(sur_secours && dit_onstack, "SA_ONSTACK : le gestionnaire tourne sur la pile de secours");
    verifier(sigaltstack(0, &vieux) == 0 && vieux.ss_sp == pile_secours && vieux.ss_flags == 0,
             "sigaltstack : hors gestionnaire, la pile est rendue telle quelle");
    stack_t petite = { .ss_sp = pile_secours, .ss_size = 100, .ss_flags = 0 };
    verifier(sigaltstack(&petite, 0) == -1 && errno == ENOMEM, "sigaltstack : trop petite, ENOMEM");
    stack_t non = { .ss_flags = SS_DISABLE };
    verifier(sigaltstack(&non, 0) == 0 && sigaltstack(0, &vieux) == 0 && (vieux.ss_flags & SS_DISABLE),
             "sigaltstack : SS_DISABLE la retire");
    signal(SIGUSR1, SIG_DFL);

    /* Blindage : des pointeurs et des tailles pieges, que le noyau doit refuser sans planter */
    long enfant = syscall(SYS_clone, CLONE_CHILD_SETTID | SIGCHLD, 0, 0, 0, (void *)0xC0100000u);
    if (enfant == 0) _exit(0);
    int st_clone = -1;
    verifier(enfant > 0 && waitpid((pid_t)enfant, &st_clone, 0) == enfant && WIFEXITED(st_clone),
             "clone CHILD_SETTID vers le noyau (0xC0100000) : ignore, le noyau tient");
    int paire[2];
    if (socketpair(AF_UNIX, SOCK_DGRAM, 0, paire) == 0) {
        uint32_t taille_gros = (4u << 20) + 4;        /* 1024 x (4 Mo + 4) = 4 Go + 4 Ko : la somme ferait le tour */
        char *gros = mmap(0, taille_gros, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        static struct iovec v[1024];
        for (int i = 0; i < 1024; i++) { v[i].iov_base = gros; v[i].iov_len = taille_gros; }
        struct msghdr m = { .msg_iov = v, .msg_iovlen = 1024 };
        verifier(gros != MAP_FAILED && sendmsg(paire[0], &m, 0) == -1 && errno == EMSGSIZE,
                 "sendmsg : 1024 morceaux dont la somme fait le tour de 4 Go, EMSGSIZE");
        munmap(gros, taille_gros);
        uint32_t controle[8] = { 0xFFFFFFF0u, SOL_SOCKET, SCM_RIGHTS, 0 };
        struct iovec un = { .iov_base = "x", .iov_len = 1 };
        struct msghdr mc = { .msg_iov = &un, .msg_iovlen = 1, .msg_control = controle, .msg_controllen = sizeof controle };
        verifier(sendmsg(paire[0], &mc, 0) == -1 && errno == EINVAL,
                 "sendmsg : donnees de controle de 4 Go annoncees, EINVAL (et pas de boucle sans fin)");
        close(paire[0]); close(paire[1]);
    } else verifier(0, "socketpair pour le blindage");

    pthread_t vol;
    if (pipe(tube_vol) == 0) {
        voler_pendant();
        pthread_create(&vol, 0, voleur, 0);
        errno = 0;
        ssize_t lu = read(tube_vol[0], page_volee, 16);
        pthread_join(vol, 0);
        verifier(lu == -1 && errno == EFAULT, "read d'un tube : tampon retire pendant le sommeil, EFAULT (pas de panique)");
        char c;
        verifier(read(tube_vol[0], &c, 1) == 1 && c == 'x', "read : l'octet n'a pas ete perdu, il est encore dans le tube");

        voler_pendant();
        struct pollfd *pf = page_volee;
        pf->fd = tube_vol[0]; pf->events = POLLIN;
        pthread_create(&vol, 0, voleur, 0);
        errno = 0;
        int r = poll(pf, 1, 5000);
        pthread_join(vol, 0);
        verifier(r == -1 && errno == EFAULT, "poll : tableau retire pendant le sommeil, EFAULT");
        if (read(tube_vol[0], &c, 1) != 1) verifier(0, "le voleur a reveille");

        voler_pendant();
        pid_t f = fork();
        if (f == 0) { usleep(300000); _exit(3); }
        pthread_create(&vol, 0, voleur, 0);
        errno = 0;
        pid_t w = waitpid(f, (int *)page_volee, 0);
        pthread_join(vol, 0);
        verifier(w == -1 && errno == EFAULT, "waitpid : statut retire pendant le sommeil, EFAULT");
        if (read(tube_vol[0], &c, 1) != 1) verifier(0, "le voleur a reveille");
        close(tube_vol[0]); close(tube_vol[1]);
    } else verifier(0, "pipe pour le vol de page");

    printf("systeme : %s\n", echecs ? "des essais ont echoue" : "tout est juste");
    return echecs;
}
