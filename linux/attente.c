/* SPDX-License-Identifier: GPL-3.0-or-later */
/* attente : essai de poll, select, pselect, epoll (EPOLLET, EPOLLONESHOT) et eventfd.
 * Les boucles d'evenements de Wine (et de bien d'autres) reposent sur ces appels.
 * Code de sortie 0 si tout se passe comme sous Linux. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <time.h>
#include <unistd.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/wait.h>

static int echecs;

static void verifier(int ok, const char *quoi) {
    printf("  %s %s\n", ok ? "[ok]   " : "[ECHEC]", quoi);
    if (!ok) echecs++;
}

static long ms_depuis(const struct timespec *t0) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (t.tv_sec - t0->tv_sec) * 1000 + (t.tv_nsec - t0->tv_nsec) / 1000000;
}

static volatile sig_atomic_t usr1;
static void sur_usr1(int s) { (void)s; usr1 = 1; }

int main(void) {
    printf("attente : essais de poll, select, epoll et eventfd\n");
    fflush(stdout);
    signal(SIGPIPE, SIG_IGN);
    int t[2];
    char b[16];
    struct timespec t0;

    /* 1. poll : rien a lire, le delai est respecte ; puis des donnees */
    pipe(t);
    struct pollfd p = { t[0], POLLIN, 0 };
    clock_gettime(CLOCK_MONOTONIC, &t0);
    int r = poll(&p, 1, 150);
    long ms = ms_depuis(&t0);
    write(t[1], "a", 1);
    int r2 = poll(&p, 1, 0);
    verifier(r == 0 && ms >= 100 && ms < 1000 && r2 == 1 && (p.revents & POLLIN),
             "poll : delai de 150 ms respecte, puis POLLIN");
    read(t[0], b, 1);

    /* 2. select : lire, ecrire, delai, mauvais descripteur */
    fd_set l, e;
    FD_ZERO(&l); FD_ZERO(&e);
    FD_SET(t[0], &l); FD_SET(t[1], &e);
    struct timeval tv = { 0, 100000 };
    r = select(t[1] + 1, &l, &e, NULL, &tv);
    int lisible = FD_ISSET(t[0], &l), inscriptible = FD_ISSET(t[1], &e);
    write(t[1], "b", 1);
    FD_ZERO(&l); FD_SET(t[0], &l);
    tv.tv_sec = 1; tv.tv_usec = 0;
    r2 = select(t[0] + 1, &l, NULL, NULL, &tv);
    verifier(r == 1 && !lisible && inscriptible && r2 == 1 && FD_ISSET(t[0], &l),
             "select : ecriture possible tout de suite, lecture des que les donnees arrivent");
    read(t[0], b, 1);
    FD_ZERO(&l); FD_SET(60, &l);
    tv.tv_sec = 0;
    errno = 0;
    verifier(select(61, &l, NULL, NULL, &tv) < 0 && errno == EBADF, "select sur un descripteur ferme : EBADF");

    /* 3. pselect : SIGUSR1 bloque partout, sauf pendant l'attente */
    struct sigaction sa = { 0 };
    sa.sa_handler = sur_usr1;
    sigaction(SIGUSR1, &sa, NULL);
    sigset_t bloque, vide;
    sigemptyset(&bloque); sigaddset(&bloque, SIGUSR1);
    sigemptyset(&vide);
    sigprocmask(SIG_BLOCK, &bloque, NULL);
    pid_t pid = fork();
    if (pid == 0) { usleep(50000); kill(getppid(), SIGUSR1); _exit(0); }
    FD_ZERO(&l); FD_SET(t[0], &l);
    struct timespec deux = { 2, 0 };
    errno = 0;
    r = pselect(t[0] + 1, &l, NULL, NULL, &deux, &vide);
    int erreur = errno;
    sigset_t apres;
    sigprocmask(SIG_BLOCK, NULL, &apres);
    waitpid(pid, NULL, 0);
    verifier(r < 0 && erreur == EINTR && usr1 && sigismember(&apres, SIGUSR1),
             "pselect : le signal arrive pendant l'attente seulement, masque remis apres");
    sigprocmask(SIG_UNBLOCK, &bloque, NULL);

    /* 4. epoll declenche par niveau (par defaut) */
    int ep = epoll_create1(EPOLL_CLOEXEC);
    struct epoll_event ev = { 0 }, out[8];
    ev.events = EPOLLIN; ev.data.u64 = 0x1122334455667788ull;
    epoll_ctl(ep, EPOLL_CTL_ADD, t[0], &ev);
    write(t[1], "cc", 2);
    r = epoll_wait(ep, out, 8, 0);
    r2 = epoll_wait(ep, out, 8, 0);
    verifier(r == 1 && r2 == 1 && out[0].events == EPOLLIN && out[0].data.u64 == 0x1122334455667788ull,
             "epoll par niveau : rapporte tant qu'il reste a lire, data.u64 rendu tel quel");
    read(t[0], b, 2);
    verifier(epoll_wait(ep, out, 8, 0) == 0, "epoll : plus rien a lire, plus rien a dire");

    /* 5. EPOLLET : un front par arrivee de donnees, meme s'il en reste */
    ev.events = EPOLLIN | EPOLLET;
    epoll_ctl(ep, EPOLL_CTL_MOD, t[0], &ev);
    write(t[1], "dd", 2);
    r = epoll_wait(ep, out, 8, 0);
    r2 = epoll_wait(ep, out, 8, 0);
    read(t[0], b, 1);                          /* on n'en lit qu'un : il en reste un */
    int r3 = epoll_wait(ep, out, 8, 0);
    verifier(r == 1 && r2 == 0 && r3 == 0, "EPOLLET : un seul rapport par front, meme s'il reste des donnees");
    write(t[1], "e", 1);                       /* nouvelle arrivee = nouveau front */
    r = epoll_wait(ep, out, 8, 0);
    fcntl(t[0], F_SETFL, O_NONBLOCK);
    int lus = 0;
    while (read(t[0], b, 1) == 1) lus++;       /* la bonne facon : lire jusqu'a EAGAIN */
    int fin_eagain = errno == EAGAIN;
    r2 = epoll_wait(ep, out, 8, 0);
    verifier(r == 1 && lus == 2 && fin_eagain && r2 == 0,
             "EPOLLET : nouvelle donnee = nouveau front ; tout lu jusqu'a EAGAIN = silence");
    fcntl(t[0], F_SETFL, 0);

    /* 6. EPOLLET en attente bloquante : un autre processus ecrit plus tard. Le
     * chronometre part avant fork : si le parent attendait son tour apres fork
     * (machine chargee), l'enfant aurait deja use une partie de ses 80 ms. */
    clock_gettime(CLOCK_MONOTONIC, &t0);
    pid = fork();
    if (pid == 0) { usleep(80000); write(t[1], "f", 1); _exit(0); }
    r = epoll_wait(ep, out, 8, 3000);
    ms = ms_depuis(&t0);
    waitpid(pid, NULL, 0);
    verifier(r == 1 && ms >= 40 && ms < 2500, "EPOLLET : epoll_wait dort jusqu'a l'ecriture d'un autre processus");
    read(t[0], b, 1);

    /* 7. EPOLLOUT en EPOLLET sur une socket : un front quand la place revient */
    int sv[2];
    socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0, sv);
    ev.events = EPOLLOUT | EPOLLET; ev.data.fd = sv[0];
    epoll_ctl(ep, EPOLL_CTL_ADD, sv[0], &ev);
    r = epoll_wait(ep, out, 8, 0);
    r2 = epoll_wait(ep, out, 8, 0);
    static char gros[70000];
    int envoye = 0;
    for (;;) { int n = (int)send(sv[0], gros, sizeof gros, 0); if (n <= 0) break; envoye += n; }
    r3 = epoll_wait(ep, out, 8, 0);            /* plein : rien */
    recv(sv[1], gros, 4096, 0);                /* de la place revient : front */
    int r4 = epoll_wait(ep, out, 8, 0);
    verifier(r == 1 && r2 == 0 && envoye > 0 && r3 == 0 && r4 == 1 && (out[0].events & EPOLLOUT) && out[0].data.fd == sv[0],
             "EPOLLOUT + EPOLLET : un front au debut, puis quand le lecteur fait de la place");
    epoll_ctl(ep, EPOLL_CTL_DEL, sv[0], NULL);

    /* 8. EPOLLONESHOT : une fois, puis plus rien jusqu'a EPOLL_CTL_MOD */
    ev.events = EPOLLIN | EPOLLONESHOT;
    epoll_ctl(ep, EPOLL_CTL_MOD, t[0], &ev);
    write(t[1], "g", 1);
    r = epoll_wait(ep, out, 8, 0);
    r2 = epoll_wait(ep, out, 8, 0);
    epoll_ctl(ep, EPOLL_CTL_MOD, t[0], &ev);
    r3 = epoll_wait(ep, out, 8, 0);
    verifier(r == 1 && r2 == 0 && r3 == 1, "EPOLLONESHOT : rearme seulement par EPOLL_CTL_MOD");
    read(t[0], b, 1);

    /* 9. erreurs d'epoll_ctl */
    int fichier = open("/bienvenue.txt", O_RDONLY);
    errno = 0;
    int e1 = epoll_ctl(ep, EPOLL_CTL_ADD, fichier, &ev) < 0 && errno == EPERM;
    errno = 0;
    int e2 = epoll_ctl(ep, EPOLL_CTL_ADD, t[0], &ev) < 0 && errno == EEXIST;
    errno = 0;
    int e3 = epoll_ctl(ep, EPOLL_CTL_DEL, t[1], NULL) < 0 && errno == ENOENT;
    close(fichier);
    verifier(e1 && e2 && e3, "epoll_ctl : EPERM (fichier), EEXIST, ENOENT");

    /* 10. EPOLLHUP quand l'ecrivain ferme ; puis close retire l'interet tout seul */
    ev.events = EPOLLIN;
    epoll_ctl(ep, EPOLL_CTL_MOD, t[0], &ev);
    close(t[1]);
    r = epoll_wait(ep, out, 8, 0);
    verifier(r == 1 && (out[0].events & EPOLLHUP), "EPOLLHUP quand l'ecrivain ferme le tube");
    close(t[0]);
    verifier(epoll_wait(ep, out, 8, 0) == 0, "close : l'interet disparait de l'epoll");

    /* 11. eventfd : compteur, mode semaphore, sans attente, et dans epoll */
    int ef = eventfd(0, EFD_NONBLOCK);
    uint64_t v = 3, lu = 0;
    write(ef, &v, 8); v = 4; write(ef, &v, 8);
    r = (int)read(ef, &lu, 8);
    errno = 0;
    r2 = (int)read(ef, &lu, 8);
    verifier(r == 8 && lu == 7 && r2 < 0 && errno == EAGAIN, "eventfd : 3 + 4 = 7, puis vide = EAGAIN");
    int sem = eventfd(2, EFD_SEMAPHORE);
    uint64_t s1 = 0, s2 = 0;
    read(sem, &s1, 8); read(sem, &s2, 8);
    ev.events = EPOLLIN | EPOLLET; ev.data.fd = ef;
    epoll_ctl(ep, EPOLL_CTL_ADD, ef, &ev);
    pid = fork();
    if (pid == 0) { usleep(50000); uint64_t un = 1; write(ef, &un, 8); _exit(0); }
    r = epoll_wait(ep, out, 8, 3000);
    waitpid(pid, NULL, 0);
    verifier(s1 == 1 && s2 == 1 && r == 1 && out[0].data.fd == ef,
             "eventfd : mode semaphore, et reveil d'epoll par un autre processus");
    close(sem);

    /* 12. un epoll dans un epoll, et poll sur un epoll */
    int ep2 = epoll_create1(0);
    ev.events = EPOLLIN; ev.data.fd = ep;
    epoll_ctl(ep2, EPOLL_CTL_ADD, ep, &ev);
    v = 1; write(ef, &v, 8);
    r = epoll_wait(ep2, out, 8, 0);
    p.fd = ep; p.events = POLLIN;
    r2 = poll(&p, 1, 0);
    verifier(r == 1 && out[0].data.fd == ep && r2 == 1, "epoll dans un epoll, et poll sur un epoll");
    close(ep2); close(ef); close(ep);
    close(sv[0]); close(sv[1]);

    printf("attente : %s\n", echecs ? "des essais ont echoue" : "tout est juste");
    return echecs;
}
