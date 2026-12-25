/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - ecrire un fichier neuf dans un dossier qui appartient a quelqu'un d'autre. Les programmes du
 * bureau roulent en root et ecrivent dans /home/wine : si un programme du cote Wine y pose d'avance un
 * lien du meme nom, un fopen(..., "w") le suivrait, et root ecraserait le fichier vise, n'importe ou sur
 * le disque. Ici le fichier doit etre neuf (O_EXCL) et ne pas etre un lien (O_NOFOLLOW) : sinon, rien. */
#ifndef LEXOS_SUR_H
#define LEXOS_SUR_H
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

static inline FILE *ouvrir_neuf(const char *chemin) {
    struct stat s;
    unlink(chemin);                                     /* un vieux reste, ou un lien : on l'enleve lui, pas ce qu'il vise */
    if (lstat(chemin, &s) == 0) return NULL;            /* il est encore la : on n'y touche pas */
    int fd = open(chemin, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0644);
    if (fd < 0) return NULL;
    FILE *f = fdopen(fd, "wb");
    if (!f) close(fd);
    return f;
}

/* Un vrai dossier, pas un lien vers un autre. */
static inline int vrai_dossier(const char *chemin) {
    struct stat s;
    return lstat(chemin, &s) == 0 && S_ISDIR(s.st_mode);
}
#endif
