/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - lire un fichier pose par quelqu'un d'autre (/home/wine), depuis un programme de root :
 * ni un lien (il montrerait un fichier de root), ni un tuyau (il bloquerait le programme). */
#ifndef LEXOS_LIRE_H
#define LEXOS_LIRE_H
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

static inline FILE *ouvrir_lecture(const char *chemin) {
    struct stat s;
    /* LexCore ne connait pas encore O_NOFOLLOW (il l'ignore) : on regarde donc aussi le nom lui-meme, avant */
    if (lstat(chemin, &s) != 0 || !S_ISREG(s.st_mode)) return NULL;
    int h = open(chemin, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (h < 0) return NULL;
    FILE *f = fstat(h, &s) == 0 && S_ISREG(s.st_mode) ? fdopen(h, "rb") : NULL;
    if (!f) close(h);
    return f;
}
#endif
