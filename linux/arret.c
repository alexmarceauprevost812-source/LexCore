/* SPDX-License-Identifier: GPL-3.0-or-later */
/* arret : eteint ou redemarre la machine, proprement (programme Linux standard).
 * Comme l'arret d'un Linux : demander a tous les programmes de finir (SIGTERM), leur
 * laisser du temps, tuer ceux qui restent, vider le disque, puis reboot().
 * Usage : arret eteindre | arret redemarrer */
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/reboot.h>
#include <unistd.h>

/* Attend que tous les autres soient partis, au plus `dixiemes` dixiemes de seconde */
static int tous_partis(int dixiemes) {
    for (int i = 0; i < dixiemes; i++) {
        if (kill(-1, 0) < 0 && errno == ESRCH) return 1;
        usleep(100000);
    }
    return 0;
}

int main(int argc, char **argv) {
    int eteindre = argc == 2 && !strcmp(argv[1], "eteindre");
    if (!eteindre && !(argc == 2 && !strcmp(argv[1], "redemarrer"))) {
        fprintf(stderr, "Usage : arret eteindre | arret redemarrer\n");
        return 2;
    }
    if (geteuid() != 0) { fprintf(stderr, "arret : seulement pour root\n"); return 1; }
    signal(SIGHUP, SIG_IGN); signal(SIGTERM, SIG_IGN); signal(SIGINT, SIG_IGN); signal(SIGPIPE, SIG_IGN);
    setsid();
    kill(-1, SIGTERM);
    if (!tous_partis(80)) { kill(-1, SIGKILL); tous_partis(30); }
    sync();
    reboot(eteindre ? RB_POWER_OFF : RB_AUTOBOOT);
    perror("arret : reboot");
    return 1;
}
