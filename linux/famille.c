/* SPDX-License-Identifier: GPL-3.0-or-later */
/* famille : essai de fork, execve et waitpid (programme Linux standard).
 * Code de sortie 0 seulement si tout se passe exactement comme sous Linux. */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>

static int echecs;

static void verifier(int ok, const char *quoi) {
    printf("  %s %s\n", ok ? "[ok]   " : "[ECHEC]", quoi);
    if (!ok) echecs++;
}

/* Ecrit un fichier, puis le lance avec execv ; rend le code de sortie, ou 200 + errno */
static int lancer_script(const char *chemin, const char *texte, int mode, char *const argv[]) {
    unlink(chemin);
    int f = open(chemin, O_WRONLY | O_CREAT | O_TRUNC, 0644), statut = 0;
    if (f < 0 || write(f, texte, strlen(texte)) != (ssize_t)strlen(texte) || close(f) || chmod(chemin, (mode_t)mode))
        return -1;
    fflush(stdout);
    pid_t enfant = fork();
    if (enfant == 0) { execv(chemin, argv); _exit(200 + errno); }
    waitpid(enfant, &statut, 0);
    unlink(chemin);
    return WIFEXITED(statut) ? WEXITSTATUS(statut) : -2;
}

int main(void) {
    printf("famille : je suis le processus %d\n", getpid());
    fflush(stdout);

    /* 1. fork : l'enfant a une copie de la memoire, pas la meme */
    int valeur = 10;
    pid_t enfant = fork();
    if (enfant == 0) {
        valeur = 99;                       /* ne doit pas toucher la copie du parent */
        printf("  (enfant %d, parent %d) je sors avec le code 7\n", getpid(), getppid());
        exit(7);
    }
    int statut = 0;
    pid_t fini = waitpid(enfant, &statut, 0);
    verifier(enfant > 0 && fini == enfant, "fork + waitpid : le bon enfant est attendu");
    verifier(WIFEXITED(statut) && WEXITSTATUS(statut) == 7, "code de sortie de l'enfant transmis (7)");
    verifier(valeur == 10, "memoire separee : la variable du parent n'a pas change");

    /* 2. fork + execve : l'enfant devient un autre programme, avec des arguments */
    fflush(stdout);
    enfant = fork();
    if (enfant == 0) {
        char *argv[] = { "args", "un", "deux", "trois", NULL };
        char *envp[] = { "PATH=/bin", NULL };
        execve("/bin/args", argv, envp);
        perror("execve");
        exit(100);
    }
    waitpid(enfant, &statut, 0);
    verifier(WIFEXITED(statut) && WEXITSTATUS(statut) == 4, "execve /bin/args avec 3 arguments");

    /* 3. execve d'un programme absent : l'erreur revient au programme */
    fflush(stdout);
    enfant = fork();
    if (enfant == 0) {
        execl("/bin/nexiste-pas", "nexiste-pas", NULL);
        exit(42);                          /* on arrive ici seulement si execve a echoue */
    }
    waitpid(enfant, &statut, 0);
    verifier(WEXITSTATUS(statut) == 42, "execve d'un fichier absent echoue proprement");

    /* 4. trois enfants a la fois, attendus avec wait() */
    for (int i = 1; i <= 3; i++) {
        fflush(stdout);
        if (fork() == 0) { usleep(20000 * (4 - i)); exit(i); }
    }
    int somme = 0;
    for (int i = 0; i < 3; i++) { wait(&statut); somme += WEXITSTATUS(statut); }
    verifier(somme == 6, "trois enfants en parallele, tous attendus");
    verifier(wait(&statut) == -1, "plus d'enfant : wait() renvoie -1 (ECHILD)");

    /* 5. les scripts : la ligne "#!" dit au noyau quel programme les lit */
    const char *script = "/famille.sh";
    char *trois[] = { "nom", "a", "b", "c", NULL };
    verifier(lancer_script(script, "#!/bin/sh\n[ \"$0\" = /famille.sh ] && [ \"$1$2$3\" = abc ] && exit $#\nexit 99\n",
                           0755, trois) == 3, "script #!/bin/sh : $0 est le script, ses 3 arguments arrivent");
    /* args rend argc : args, "un deux" (un seul morceau), le script, a, b, c */
    verifier(lancer_script(script, "#! /bin/args un deux \n", 0755, trois) == 6,
             "script : l'argument de la ligne #! passe en un seul morceau");
    verifier(lancer_script(script, "#!/bin/args", 0755, trois) == 5, "script sans fin de ligne");
    verifier(lancer_script(script, "#!/bin/sh\nexit 0\n", 0644, trois) == 200 + EACCES, "script sans le bit x : EACCES");
    verifier(lancer_script(script, "#!/bin/nexiste-pas\n", 0755, trois) == 200 + ENOENT, "interpreteur absent : ENOENT");
    verifier(lancer_script(script, "#!  \n", 0755, trois) == 200 + ENOEXEC, "#! sans interpreteur : ENOEXEC");
    verifier(lancer_script(script, "#!/famille.sh\n", 0755, trois) == 200 + ELOOP, "script qui se lit lui-meme : ELOOP");

    printf("famille : %s\n", echecs ? "des essais ont echoue" : "tout est juste");
    return echecs;
}
