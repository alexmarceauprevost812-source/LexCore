/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - /bin/souris : lit la souris comme le ferait un serveur X.
 * Un programme Linux ordinaire (gcc + glibc), sans rien de propre a LexCore.
 * Il ouvre /dev/input/event0 (evdev) et /dev/input/mice (PS/2, 3 octets), pose
 * les questions de libinput (EVIOCGNAME, EVIOCGBIT...), puis attend, par poll(),
 * les mouvements que l'essai fait faire a la souris de QEMU (moniteur) :
 *   mouse_move 10 20 ; mouse_move 20 0 ; mouse_button 1 ; mouse_button 0 ;
 *   mouse_move 0 0 1 (un cran de roulette vers le haut : dz > 0 chez QEMU).
 * Il additionne et compare : dx 30, dy 20 vers le bas (-20 sur /dev/input/mice,
 * ou le haut est positif), bouton gauche enfonce puis relache, roulette +1 (le haut, comme Linux).
 * "souris N" attend au plus N secondes (20 par defaut).
 * L'enclos : la souris est invisible dans un enclos qui ne la nomme pas. */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <linux/input.h>

static int echecs;

static void voir(int ok, const char *quoi) {
    printf("  [%s] %s\n", ok ? "ok" : "ECHEC", quoi);
    if (!ok) echecs++;
}

/* Un enfant entre dans un enclos, essaie d'ouvrir la souris : 0 s'il l'a vue */
static int voit_souris(const char *liste, const char *chemin) {
    pid_t p = fork();
    if (p == 0) {
        if (syscall(1000, liste, strlen(liste)) != 0) _exit(2);
        int fd = open(chemin, O_RDONLY);
        _exit(fd >= 0 ? 0 : errno == ENOENT ? 1 : 4);
    }
    int s = 0;
    waitpid(p, &s, 0);
    return WIFEXITED(s) ? WEXITSTATUS(s) : 5;
}

#define BIT(t, n) ((t)[(n) / 8] >> ((n) % 8) & 1)

int main(int argc, char **argv) {
    int limite = argc > 1 ? atoi(argv[1]) : 20;
    voir(voit_souris("r /dev\nr /lib\n", "/dev/input/event0") == 1, "enclos avec /dev : la souris reste invisible (ENOENT)");
    voir(voit_souris("r /dev\nr /dev/input/event0\n", "/dev/input/event0") == 0
         && voit_souris("r /dev\nr /dev/input/event0\n", "/dev/input/mice") == 1,
         "enclos qui nomme /dev/input/event0 : celle-la seulement s'ouvre");

    int ev = open("/dev/input/event0", O_RDONLY | O_NONBLOCK);
    int mi = open("/dev/input/mice", O_RDONLY | O_NONBLOCK);
    voir(ev >= 0 && mi >= 0, "open /dev/input/event0 et /dev/input/mice");
    if (ev < 0 || mi < 0) return 1;

    char nom[64] = "";
    int version = 0;
    struct input_id id = { 0 };
    uint8_t types[4] = { 0 }, rel[2] = { 0 }, touches[KEY_MAX / 8 + 1] = { 0 };
    voir(ioctl(ev, EVIOCGVERSION, &version) == 0 && version >= 0x010000, "EVIOCGVERSION");
    voir(ioctl(ev, EVIOCGNAME(sizeof nom), nom) > 0 && strstr(nom, "souris") != 0, "EVIOCGNAME : le nom de la souris");
    voir(ioctl(ev, EVIOCGID, &id) == 0 && id.bustype == BUS_I8042, "EVIOCGID : bus i8042");
    voir(ioctl(ev, EVIOCGBIT(0, sizeof types), types) > 0 && BIT(types, EV_REL) && BIT(types, EV_KEY) && BIT(types, EV_SYN),
         "EVIOCGBIT : EV_SYN, EV_KEY, EV_REL");
    voir(ioctl(ev, EVIOCGBIT(EV_REL, sizeof rel), rel) > 0 && BIT(rel, REL_X) && BIT(rel, REL_Y) && BIT(rel, REL_WHEEL),
         "EVIOCGBIT(EV_REL) : REL_X, REL_Y, REL_WHEEL");
    voir(ioctl(ev, EVIOCGBIT(EV_KEY, sizeof touches), touches) > 0 && BIT(touches, BTN_LEFT)
         && BIT(touches, BTN_RIGHT) && BIT(touches, BTN_MIDDLE), "EVIOCGBIT(EV_KEY) : les trois boutons");
    struct input_event e;
    voir(read(ev, &e, sizeof e) < 0 && errno == EAGAIN, "rien a lire au depart (EAGAIN)");
    voir(write(ev, &e, sizeof e) < 0, "on n'ecrit pas d'evenements dans la souris");

    printf("souris : prete, bouge-la\n");
    fflush(stdout);
    int ex = 0, ey = 0, roue = 0, appuis = 0, relaches = 0, syn = 0;    /* evdev */
    int mx = 0, my = 0, m_appuis = 0, m_relaches = 0, m_bouton = 0;  /* mice */
    time_t fin = time(0) + limite;
    while (time(0) < fin) {
        if (ex == 30 && ey == 20 && roue == 1 && appuis && relaches && mx == 30 && my == -20 && m_appuis && m_relaches)
            break;
        struct pollfd p[2] = { { ev, POLLIN, 0 }, { mi, POLLIN, 0 } };
        if (poll(p, 2, 1000) <= 0) continue;
        if (p[0].revents & POLLIN)
            while (read(ev, &e, sizeof e) == sizeof e) {
                if (e.type == EV_REL && e.code == REL_X) ex += e.value;
                if (e.type == EV_REL && e.code == REL_Y) ey += e.value;
                if (e.type == EV_REL && e.code == REL_WHEEL) roue += e.value;
                if (e.type == EV_KEY && e.code == BTN_LEFT) { if (e.value) appuis++; else if (appuis) relaches++; }
                if (e.type == EV_SYN) syn++;
            }
        uint8_t m[3];
        if (p[1].revents & POLLIN)
            while (read(mi, m, 3) == 3) {
                mx += (int8_t)m[1];
                my += (int8_t)m[2];
                if ((m[0] & 1) && !m_bouton) m_appuis++;
                if (!(m[0] & 1) && m_bouton) m_relaches++;
                m_bouton = m[0] & 1;
            }
    }
    printf("  evdev : dx %d, dy %d, roulette %d, bouton gauche %d/%d, %d SYN_REPORT\n", ex, ey, roue, appuis, relaches, syn);
    printf("  mice  : dx %d, dy %d, bouton gauche %d/%d\n", mx, my, m_appuis, m_relaches);
    voir(ex == 30 && ey == 20, "evdev : les mouvements (30 a droite, 20 vers le bas)");
    voir(appuis == 1 && relaches == 1, "evdev : bouton gauche enfonce puis relache");
    voir(roue == 1, "evdev : un cran de roulette vers le haut (+1)");
    voir(syn >= 4, "evdev : un SYN_REPORT apres chaque paquet");
    voir(mx == 30 && my == -20, "mice : les memes mouvements (le haut est positif)");
    voir(m_appuis == 1 && m_relaches == 1, "mice : bouton gauche enfonce puis relache");
    close(ev);
    close(mi);
    printf("souris : %s\n", echecs ? "des essais ont echoue" : "tout est juste");
    return echecs != 0;
}
