/* SPDX-License-Identifier: GPL-3.0-or-later */
/* lsh : un mini-shell Linux ordinaire (fork + execvp + waitpid).
 * Il ne sait rien de LexCore : c'est le genre de programme qu'un vrai
 * shell Linux (bash, sh) fait, en tout petit. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>

int main(void) {
    char ligne[256];
    printf("lsh : mini-shell Linux. Tape une commande de /bin, ou \"exit\".\n");
    for (;;) {
        printf("lsh$ ");
        fflush(stdout);
        if (!fgets(ligne, sizeof ligne, stdin)) break;

        char *argv[16];
        int argc = 0;
        for (char *mot = strtok(ligne, " \t\n"); mot && argc < 15; mot = strtok(NULL, " \t\n"))
            argv[argc++] = mot;
        argv[argc] = NULL;
        if (argc == 0) continue;
        if (strcmp(argv[0], "exit") == 0) break;

        pid_t pid = fork();
        if (pid == 0) {
            execvp(argv[0], argv);
            fprintf(stderr, "lsh : %s : commande introuvable\n", argv[0]);
            exit(127);
        }
        int statut;
        waitpid(pid, &statut, 0);
        if (WIFEXITED(statut) && WEXITSTATUS(statut) != 0)
            printf("[code %d]\n", WEXITSTATUS(statut));
        else if (WIFSIGNALED(statut))
            printf("[arrete par le signal %d]\n", WTERMSIG(statut));
    }
    printf("lsh : au revoir\n");
    return 0;
}
