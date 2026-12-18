/* SPDX-License-Identifier: GPL-3.0-or-later */
/* bonjour.exe : le premier programme Windows de LexCore.
 * Un vrai .exe Windows (format PE 32 bits), compile par mingw-w64.
 * Il roule tel quel sur Windows... et sur LexCore, grace au Portail.
 * Il n'utilise que kernel32.dll, sans bibliotheque C : rien ne lui est cache. */
#include <windows.h>

static DWORD longueur(const char *s) {
    DWORD n = 0;
    while (s[n]) n++;
    return n;
}

static int ecrire(HANDLE h, const char *s) {
    DWORD ecrit = 0;
    return WriteFile(h, s, longueur(s), &ecrit, NULL) && ecrit == longueur(s);
}

void debut(void) {
    HANDLE sortie = GetStdHandle(STD_OUTPUT_HANDLE);
    int ok = sortie != INVALID_HANDLE_VALUE
          && ecrire(sortie, "Bonjour de Windows sur LexCore\r\n")
          && ecrire(sortie, "Ligne de commande : ")
          && ecrire(sortie, GetCommandLineA())
          && ecrire(sortie, "\r\n");
    ExitProcess(ok ? 0 : 1);
}
