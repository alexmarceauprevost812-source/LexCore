/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - verrous de fichiers (fcntl F_SETLK / F_GETLK / F_SETLKW, et les verrous
 * « OFD » propres a un fichier ouvert). wineserver s'en sert pour etre seul. */
#pragma once
#include <stdint.h>

#define VERROU_LECTURE  0              /* F_RDLCK */
#define VERROU_ECRITURE 1              /* F_WRLCK */
#define VERROU_AUCUN    2              /* F_UNLCK */
#define VERROU_FIN      0xFFFFFFFFFFFFFFFFull   /* jusqu'au bout du fichier, meme s'il grandit */

/* Proprietaire : le numero du processus (verrous POSIX) ou l'adresse du fichier
 * ouvert (verrous OFD ; toujours >= 0xC0000000, jamais un numero de processus). */

/* Un verrou qui genera [debut, fin] pour ce proprietaire ? 1 et sa description, sinon 0 */
int  verrou_conflit(uint32_t inode, uint32_t proprio, int type, uint64_t debut, uint64_t fin,
                    int *type_trouve, uint64_t *debut_trouve, uint64_t *fin_trouve, uint32_t *proprio_trouve);
/* Poser (ou retirer avec VERROU_AUCUN) ; -11 (EAGAIN) si un autre le tient, -12 si plus de place */
int  verrou_poser(uint32_t inode, uint32_t proprio, int type, uint64_t debut, uint64_t fin);
void verrous_lacher(uint32_t inode, uint32_t proprio);   /* close (POSIX) */
void verrous_lacher_tout(uint32_t proprio);              /* fin du fichier ouvert (OFD) */
