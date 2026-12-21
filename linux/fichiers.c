/* SPDX-License-Identifier: GPL-3.0-or-later */
/* fichiers : creer, ecrire, relire, renommer, lister et supprimer des fichiers
 * (programme Linux standard, glibc). Code de sortie 0 si tout est juste. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/statfs.h>

static int echecs;

static void verifier(int ok, const char *quoi) {
    printf("  %s %s\n", ok ? "[ok]   " : "[ECHEC]", quoi);
    if (!ok) echecs++;
}

int main(void) {
    printf("fichiers : essais d'ecriture sur le disque\n");
    unlink("/essais/linux/journal.txt");          /* restes d'un essai precedent */
    unlink("/essais/linux/nouveau.txt");
    rmdir("/essais/linux");

    verifier(mkdir("/essais/linux", 0755) == 0, "mkdir /essais/linux");
    verifier(mkdir("/essais/linux", 0755) == -1 && errno == EEXIST, "mkdir d'un dossier existant : EEXIST");

    FILE *f = fopen("/essais/linux/journal.txt", "w");
    verifier(f != NULL, "fopen(\"w\") cree le fichier");
    if (!f) return 1;
    for (int i = 1; i <= 500; i++) fprintf(f, "ligne %d : LexCore ecrit sur ext2\n", i);
    fclose(f);

    struct stat st;
    verifier(stat("/essais/linux/journal.txt", &st) == 0 && st.st_size > 15000, "stat : la taille est juste");
    time_t maintenant = time(NULL);
    verifier(maintenant > 1700000000 && st.st_mtime > 1700000000, "date reelle (horloge CMOS) sur le fichier");

    f = fopen("/essais/linux/journal.txt", "a");
    fprintf(f, "fin\n");
    fclose(f);

    f = fopen("/essais/linux/journal.txt", "r");
    char ligne[128], derniere[128] = "";
    int n = 0;
    while (fgets(ligne, sizeof ligne, f)) { n++; strcpy(derniere, ligne); }
    fclose(f);
    verifier(n == 501 && strcmp(derniere, "fin\n") == 0, "relire : 500 lignes + l'ajout en fin (\"a\")");

    int fd = open("/essais/linux/journal.txt", O_RDWR);
    verifier(fd >= 0 && ftruncate(fd, 100) == 0 && fstat(fd, &st) == 0 && st.st_size == 100, "ftruncate a 100 octets");
    lseek(fd, 0, SEEK_SET);
    verifier(write(fd, "LIGNE", 5) == 5, "write au debut du fichier");
    close(fd);

    verifier(rename("/essais/linux/journal.txt", "/essais/linux/nouveau.txt") == 0, "rename");
    verifier(access("/essais/linux/journal.txt", F_OK) == -1, "l'ancien nom n'existe plus");

    DIR *d = opendir("/essais/linux");
    int trouve = 0, entrees = 0;
    struct dirent *e;
    while (d && (e = readdir(d))) { entrees++; if (strcmp(e->d_name, "nouveau.txt") == 0) trouve = 1; }
    if (d) closedir(d);
    verifier(trouve && entrees == 3, "opendir / readdir : . .. nouveau.txt");

    verifier(open("/essais/linux/nouveau.txt", O_CREAT | O_EXCL | O_WRONLY, 0644) == -1 && errno == EEXIST,
             "O_CREAT | O_EXCL sur un fichier existant : EEXIST");
    /* Les liens durs (link) : Xorg en fait un pour son verrou /tmp/.X0-lock */
    verifier(link("/essais/linux/nouveau.txt", "/essais/linux/lien.txt") == 0, "link : un deuxieme nom");
    struct stat sa, sb;
    verifier(stat("/essais/linux/nouveau.txt", &sa) == 0 && stat("/essais/linux/lien.txt", &sb) == 0
             && sa.st_ino == sb.st_ino && sa.st_nlink == 2, "  meme inode, 2 liens");
    verifier(link("/essais/linux/nouveau.txt", "/essais/linux/lien.txt") == -1 && errno == EEXIST, "  link vers un nom pris : EEXIST");
    verifier(link("/essais/linux", "/essais/dossier-lie") == -1 && errno == EPERM, "  link d'un dossier : EPERM");
    verifier(unlink("/essais/linux/lien.txt") == 0 && stat("/essais/linux/nouveau.txt", &sa) == 0 && sa.st_nlink == 1,
             "  unlink d'un nom : l'autre reste, 1 lien");
    verifier(rmdir("/essais/linux") == -1 && errno == ENOTEMPTY, "rmdir d'un dossier non vide : ENOTEMPTY");
    verifier(unlink("/essais/linux/nouveau.txt") == 0 && rmdir("/essais/linux") == 0, "unlink + rmdir");
    verifier(open("/essais/linux/nouveau.txt", O_RDONLY) == -1 && errno == ENOENT, "le fichier supprime est introuvable");

    /* Efface mais encore ouvert : le nom disparait, les donnees restent jusqu'a la fermeture
     * (wineserver le fait pour ses fichiers temporaires) */
    struct statfs avant, apres;
    statfs("/essais", &avant);
    int ft = open("/essais/temporaire", O_CREAT | O_RDWR | O_TRUNC, 0600);
    verifier(ft >= 0 && unlink("/essais/temporaire") == 0, "unlink d'un fichier ouvert");
    verifier(access("/essais/temporaire", F_OK) == -1, "  son nom a disparu");
    char bloc[3000], relu[3000];
    for (int i = 0; i < 3000; i++) bloc[i] = (char)('a' + i % 26);
    verifier(write(ft, bloc, 3000) == 3000 && pwrite(ft, "LexCore", 7, 1000) == 7, "  on ecrit encore dedans");
    verifier(pread(ft, relu, 3000, 0) == 3000 && memcmp(relu + 1000, "LexCore", 7) == 0
             && memcmp(relu, bloc, 1000) == 0, "  on relit ce qu'on a ecrit");
    verifier(fstat(ft, &st) == 0 && st.st_nlink == 0 && st.st_size == 3000, "  fstat : 0 lien, 3000 octets");
    close(ft);
    statfs("/essais", &apres);
    verifier(apres.f_bfree == avant.f_bfree && apres.f_ffree == avant.f_ffree, "  fermeture : sa place est rendue");

    /* un fichier qui reste sur le disque, pour le voir avec ls et cat */
    f = fopen("/essais/souvenir.txt", "w");
    fprintf(f, "Ecrit par un programme Linux sur LexCore, le %s", ctime(&maintenant));
    fclose(f);

    printf("fichiers : %s\n", echecs ? "des essais ont echoue" : "tout est juste");
    return echecs;
}
