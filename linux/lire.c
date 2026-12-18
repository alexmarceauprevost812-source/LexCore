/* SPDX-License-Identifier: GPL-3.0-or-later */
/* lire : programme Linux standard qui lit des fichiers avec fopen/fgets.
 * Code de sortie 0 seulement si tout est exact. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv) {
    (void)argc;
    printf("%s : lecture de /lexos/portail.txt\n", argv[0]);
    FILE *f = fopen("/lexos/portail.txt", "r");
    if (!f) { perror("fopen"); return 1; }
    char ligne[256];
    int lignes = 0, titre = 0;
    while (fgets(ligne, sizeof ligne, f)) {
        printf("  | %s", ligne);
        if (lignes++ == 0) titre = strcmp(ligne, "Portail LexOS\n") == 0;
    }
    fclose(f);

    /* 10 000 nombres, un par ligne : leur somme doit faire 50 005 000 */
    f = fopen("/essais/grand.txt", "r");
    if (!f) { perror("fopen"); return 2; }
    long somme = 0, n;
    while (fscanf(f, "%ld", &n) == 1) somme += n;
    fseek(f, 0, SEEK_END);
    long taille = ftell(f);
    fclose(f);
    printf("%d lignes lues ; /essais/grand.txt : %ld octets, somme %ld %s\n",
           lignes, taille, somme, somme == 50005000 ? "(juste)" : "(FAUX)");

    if (fopen("/nexiste/pas", "r") != NULL) return 3;
    return somme == 50005000 && taille == 48894 && titre && lignes > 5 ? 0 : 4;
}
