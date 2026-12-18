/* SPDX-License-Identifier: GPL-3.0-or-later */
/* prises : essai des sockets Unix (AF_UNIX) et du passage de descripteurs.
 * C'est ainsi que wineserver et les programmes Wine se parlent.
 * Code de sortie 0 si tout se passe comme sous Linux. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>

static int echecs;

static void verifier(int ok, const char *quoi) {
    printf("  %s %s\n", ok ? "[ok]   " : "[ECHEC]", quoi);
    if (!ok) echecs++;
}

static int attendre(pid_t p) {
    int statut;
    if (waitpid(p, &statut, 0) != p || !WIFEXITED(statut)) return -1;
    return WEXITSTATUS(statut);
}

/* Envoyer des descripteurs avec un octet de donnees (SCM_RIGHTS) */
static int envoyer_fds(int prise, const int *fds, int n, char octet) {
    char controle[CMSG_SPACE(sizeof(int) * 8)];
    struct iovec v = { &octet, 1 };
    struct msghdr m = { 0 };
    m.msg_iov = &v; m.msg_iovlen = 1;
    m.msg_control = controle; m.msg_controllen = CMSG_SPACE(sizeof(int) * n);
    struct cmsghdr *c = CMSG_FIRSTHDR(&m);
    c->cmsg_level = SOL_SOCKET; c->cmsg_type = SCM_RIGHTS; c->cmsg_len = CMSG_LEN(sizeof(int) * n);
    memcpy(CMSG_DATA(c), fds, sizeof(int) * n);
    return (int)sendmsg(prise, &m, 0);
}

/* Recevoir : rend le nombre de descripteurs recus, -1 si erreur ; *tronque si MSG_CTRUNC */
static int recevoir_fds(int prise, int *fds, int max, size_t place, char *octet, int *tronque) {
    char controle[CMSG_SPACE(sizeof(int) * 8)];
    struct iovec v = { octet, 1 };
    struct msghdr m = { 0 };
    m.msg_iov = &v; m.msg_iovlen = 1;
    m.msg_control = controle; m.msg_controllen = place;
    if (recvmsg(prise, &m, 0) != 1) return -1;
    *tronque = (m.msg_flags & MSG_CTRUNC) != 0;
    int n = 0;
    for (struct cmsghdr *c = CMSG_FIRSTHDR(&m); c; c = CMSG_NXTHDR(&m, c))
        if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS) {
            int k = (int)((c->cmsg_len - CMSG_LEN(0)) / sizeof(int));
            for (int i = 0; i < k && n < max; i++) memcpy(&fds[n++], CMSG_DATA(c) + i * sizeof(int), sizeof(int));
        }
    return n;
}

static socklen_t adresse(struct sockaddr_un *a, const char *nom, int abstrait) {
    memset(a, 0, sizeof *a);
    a->sun_family = AF_UNIX;
    size_t n = strlen(nom);
    if (abstrait) { memcpy(a->sun_path + 1, nom, n); return (socklen_t)(offsetof(struct sockaddr_un, sun_path) + 1 + n); }
    memcpy(a->sun_path, nom, n);
    return (socklen_t)(offsetof(struct sockaddr_un, sun_path) + n + 1);
}

int main(void) {
    printf("prises : essais des sockets Unix\n");
    fflush(stdout);
    signal(SIGPIPE, SIG_IGN);
    char t[64];

    /* 1. socketpair flux : les deux sens, puis shutdown */
    int sv[2];
    int ok = socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0;
    ok = ok && write(sv[0], "aller", 5) == 5 && read(sv[1], t, sizeof t) == 5 && !memcmp(t, "aller", 5);
    ok = ok && write(sv[1], "retour", 6) == 6 && read(sv[0], t, sizeof t) == 6 && !memcmp(t, "retour", 6);
    verifier(ok, "socketpair SOCK_STREAM : ecrire et lire dans les deux sens");
    shutdown(sv[0], SHUT_WR);
    verifier(read(sv[1], t, sizeof t) == 0, "shutdown(SHUT_WR) : l'autre bout lit la fin");
    struct stat st;
    verifier(fstat(sv[0], &st) == 0 && S_ISSOCK(st.st_mode), "fstat : S_ISSOCK");
    close(sv[0]); close(sv[1]);

    /* 2. paquets : les frontieres des messages sont gardees */
    socketpair(AF_UNIX, SOCK_SEQPACKET, 0, sv);
    send(sv[0], "ab", 2, 0);
    send(sv[0], "cde", 3, 0);
    int n1 = (int)recv(sv[1], t, sizeof t, 0), n2 = (int)recv(sv[1], t, sizeof t, 0);
    send(sv[0], "trop long", 9, 0);
    struct iovec v = { t, 4 };
    struct msghdr m = { 0 };
    m.msg_iov = &v; m.msg_iovlen = 1;
    int n3 = (int)recvmsg(sv[1], &m, 0);
    verifier(n1 == 2 && n2 == 3 && n3 == 4 && (m.msg_flags & MSG_TRUNC),
             "SOCK_SEQPACKET : un message a la fois, MSG_TRUNC si trop long");
    close(sv[0]); close(sv[1]);

    /* 3. serveur nomme dans /tmp : bind, listen, accept / connect entre deux processus */
    struct sockaddr_un a;
    socklen_t lg = adresse(&a, "/tmp/essai.prise", 0);
    unlink("/tmp/essai.prise");
    int serveur = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    ok = serveur >= 0 && bind(serveur, (struct sockaddr *)&a, lg) == 0 && listen(serveur, 4) == 0;
    verifier(ok && stat("/tmp/essai.prise", &st) == 0, "bind + listen : la prise apparait dans /tmp");
    pid_t p = fork();
    if (p == 0) {
        int c = socket(AF_UNIX, SOCK_STREAM, 0);
        if (connect(c, (struct sockaddr *)&a, lg) < 0) _exit(1);
        if (write(c, "bonjour", 7) != 7) _exit(2);
        int n = (int)read(c, t, sizeof t);
        _exit(n == 7 && !memcmp(t, "BONJOUR", 7) ? 0 : 3);
    }
    struct pollfd pf = { serveur, POLLIN, 0 };
    int pret = poll(&pf, 1, 5000);
    int client = accept(serveur, NULL, NULL);
    int n = (int)read(client, t, sizeof t);
    for (int i = 0; i < n; i++) t[i] = (char)(t[i] - 32 * (t[i] >= 'a' && t[i] <= 'z'));
    write(client, t, (size_t)n);
    struct ucred cred;
    socklen_t lc = sizeof cred;
    int cr = getsockopt(client, SOL_SOCKET, SO_PEERCRED, &cred, &lc);
    verifier(pret == 1 && (pf.revents & POLLIN) && client >= 0 && attendre(p) == 0,
             "connect / accept entre deux processus, poll voit la connexion");
    verifier(cr == 0 && cred.pid == p, "SO_PEERCRED : le pid du client");
    struct sockaddr_un nom;
    socklen_t ln = sizeof nom;
    verifier(getsockname(client, (struct sockaddr *)&nom, &ln) == 0 && !strcmp(nom.sun_path, "/tmp/essai.prise"),
             "getsockname : le nom du serveur");
    close(client);
    int occupe = socket(AF_UNIX, SOCK_STREAM, 0);
    verifier(bind(occupe, (struct sockaddr *)&a, lg) < 0 && errno == EADDRINUSE, "bind sur un nom pris : EADDRINUSE");
    close(occupe);
    close(serveur);
    int c2 = socket(AF_UNIX, SOCK_STREAM, 0);
    verifier(connect(c2, (struct sockaddr *)&a, lg) < 0 && errno == ECONNREFUSED,
             "plus personne n'ecoute : ECONNREFUSED");
    unlink("/tmp/essai.prise");
    verifier(connect(c2, (struct sockaddr *)&a, lg) < 0 && errno == ENOENT, "nom absent : ENOENT");
    close(c2);

    /* 4. nom abstrait (sans fichier) */
    lg = adresse(&a, "lexcore-essai", 1);
    serveur = socket(AF_UNIX, SOCK_STREAM, 0);
    bind(serveur, (struct sockaddr *)&a, lg);
    listen(serveur, 1);
    c2 = socket(AF_UNIX, SOCK_STREAM, 0);
    ok = connect(c2, (struct sockaddr *)&a, lg) == 0;
    client = accept(serveur, NULL, NULL);
    ok = ok && client >= 0 && write(c2, "x", 1) == 1 && read(client, t, 1) == 1 && t[0] == 'x';
    verifier(ok, "nom abstrait : connect et accept sans fichier");
    close(client); close(c2); close(serveur);

    /* 5. SCM_RIGHTS : un tube passe a un autre processus, l'envoyeur ferme le sien aussitot */
    socketpair(AF_UNIX, SOCK_STREAM, 0, sv);
    int tube[2];
    pipe(tube);
    p = fork();
    if (p == 0) {
        close(sv[0]);
        usleep(50000);                         /* le descripteur reste « en vol » pendant ce temps */
        int recu, tr;
        char o;
        if (recevoir_fds(sv[1], &recu, 1, CMSG_SPACE(sizeof(int)), &o, &tr) != 1) _exit(1);
        int k = (int)read(recu, t, sizeof t);
        _exit(k == 12 && !memcmp(t, "par le tube!", 12) && o == 'R' ? 0 : 2);
    }
    close(sv[1]);
    ok = envoyer_fds(sv[0], &tube[0], 1, 'R') == 1;
    close(tube[0]);                            /* fermer tout de suite : il vit encore en vol */
    write(tube[1], "par le tube!", 12);
    verifier(ok && attendre(p) == 0, "SCM_RIGHTS : un tube envoye a un autre processus, ferme par l'envoyeur");
    close(tube[1]); close(sv[0]);

    /* 6. plusieurs descripteurs, et place trop petite : MSG_CTRUNC */
    socketpair(AF_UNIX, SOCK_STREAM, 0, sv);
    int trois[3] = { 0, 1, 2 }, recus[8], tronque = 0;
    char o;
    envoyer_fds(sv[0], trois, 3, 'a');
    int k = recevoir_fds(sv[1], recus, 8, CMSG_SPACE(sizeof(int) * 3), &o, &tronque);
    ok = k == 3 && !tronque && recus[0] != recus[1];
    for (int i = 0; i < k; i++) close(recus[i]);
    envoyer_fds(sv[0], trois, 3, 'b');
    k = recevoir_fds(sv[1], recus, 8, CMSG_SPACE(sizeof(int)), &o, &tronque);
    for (int i = 0; i < k; i++) close(recus[i]);
    verifier(ok && k == 1 && tronque, "3 descripteurs dans un message ; place pour 1 : MSG_CTRUNC");
    close(sv[0]); close(sv[1]);

    /* 7. message jamais lu : le descripteur en vol est rendu a la fermeture */
    socketpair(AF_UNIX, SOCK_STREAM, 0, sv);
    pipe(tube);
    envoyer_fds(sv[0], &tube[0], 1, 'z');
    close(tube[0]);                            /* il ne reste que la copie en vol */
    close(sv[1]);                              /* personne ne lira jamais le message */
    close(sv[0]);
    errno = 0;
    verifier(write(tube[1], "x", 1) < 0 && errno == EPIPE,
             "message jamais lu : le tube en vol est ferme (EPIPE pour l'ecrivain)");
    close(tube[1]);

    /* 8. sans attente, et ecrire vers un bout ferme */
    socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0, sv);
    errno = 0;
    verifier(recv(sv[0], t, 1, 0) < 0 && errno == EAGAIN, "SOCK_NONBLOCK : rien a lire = EAGAIN");
    close(sv[1]);
    errno = 0;
    verifier(send(sv[0], "x", 1, MSG_NOSIGNAL) < 0 && errno == EPIPE, "l'autre bout ferme : EPIPE");
    close(sv[0]);

    /* 9. un gros envoi (plus que le tampon) entre deux processus */
    socketpair(AF_UNIX, SOCK_STREAM, 0, sv);
    p = fork();
    if (p == 0) {
        close(sv[0]);
        static char gros[200000];
        for (int i = 0; i < (int)sizeof gros; i++) gros[i] = (char)i;
        _exit(write(sv[1], gros, sizeof gros) == (ssize_t)sizeof gros ? 0 : 1);
    }
    close(sv[1]);
    long total = 0, juste = 1;
    for (;;) {
        static char b[4096];
        int r = (int)read(sv[0], b, sizeof b);
        if (r <= 0) break;
        for (int i = 0; i < r; i++) if (b[i] != (char)(total + i)) juste = 0;
        total += r;
    }
    verifier(attendre(p) == 0 && total == 200000 && juste, "200000 octets d'un processus a l'autre, dans l'ordre");
    close(sv[0]);

    printf("prises : %s\n", echecs ? "des essais ont echoue" : "tout est juste");
    return echecs;
}
