/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - essai du blindage du Portail
 * Des fichiers douteux (vides, tronques, invalides, pieges) sont lances avec
 * execve. Le noyau doit les refuser proprement, avec la bonne erreur, sans
 * planter et sans lire ou ecrire hors de ses tampons. Un .exe intact doit
 * toujours rouler. Les .exe pieges passent par le chargeur de LexCore
 * (LEXCORE_PORTAIL=natif) : c'est lui qui lit leurs relocations et importations. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/wait.h>

static int echecs;
static void verifier(int ok, const char *quoi) {
    printf("  [%s] %s\n", ok ? "ok" : "ECHEC", quoi);
    if (!ok) echecs++;
}

static char *env_wine[] = { "PATH=/bin", "HOME=/root", 0 };
static char *env_natif[] = { "PATH=/bin", "HOME=/root", "LEXCORE_PORTAIL=natif", 0 };

/* Lance le fichier ; rend 1000 + errno si execve refuse, sinon le code de sortie */
static int lancer(const char *chemin, char **env) {
    pid_t p = fork();
    if (p == 0) {
        char *argv[] = { (char *)chemin, 0 };
        execve(chemin, argv, env);
        _exit(errno < 100 ? 100 + errno : 99);
    }
    int st = 0;
    waitpid(p, &st, 0);
    if (!WIFEXITED(st)) return -1;             /* tue par un signal : jamais pour ces essais */
    int c = WEXITSTATUS(st);
    return c >= 100 ? 1000 + (c - 100) : c;
}

static void ecrire(const char *chemin, const void *d, size_t n) {
    int fd = open(chemin, O_CREAT | O_WRONLY | O_TRUNC, 0755);
    if (fd >= 0) { if (n) write(fd, d, n); close(fd); }
}

static uint8_t *lire(const char *chemin, size_t *n) {
    int fd = open(chemin, O_RDONLY);
    if (fd < 0) return 0;
    struct stat st;
    fstat(fd, &st);
    uint8_t *b = malloc(st.st_size);
    *n = (size_t)read(fd, b, st.st_size);
    close(fd);
    return b;
}

static void refuse(const char *chemin, char **env, int err, const char *quoi) {
    int r = lancer(chemin, env);
    char m[160];
    snprintf(m, sizeof m, "%s (rendu %d, attendu %d)", quoi, r >= 1000 ? r - 1000 : -r, err);
    verifier(r == 1000 + err, m);
}

/* Adresse relative (RVA) -> position dans le fichier, par les sections */
static uint32_t rva_vers_fichier(const uint8_t *b, uint32_t rva) {
    uint32_t pe = *(uint32_t *)(b + 0x3C);
    uint16_t nsec = *(uint16_t *)(b + pe + 6), optsz = *(uint16_t *)(b + pe + 20);
    const uint8_t *s = b + pe + 24 + optsz;
    for (int i = 0; i < nsec; i++, s += 40) {
        uint32_t va = *(uint32_t *)(s + 12), brut = *(uint32_t *)(s + 16), pos = *(uint32_t *)(s + 20);
        if (rva >= va && rva < va + brut) return pos + (rva - va);
    }
    return 0;
}

int main(void) {
    printf("portail : fichiers douteux refuses proprement\n");
    uint8_t t[256];

    ecrire("/tmp/vide", "", 0);
    refuse("/tmp/vide", env_wine, ENOEXEC, "fichier vide : ENOEXEC");

    refuse("/tmp", env_wine, EACCES, "un dossier : EACCES");

    memset(t, 0, sizeof t); memcpy(t, "MZ", 2);
    ecrire("/tmp/mz-seul", t, 64);
    refuse("/tmp/mz-seul", env_wine, ENOEXEC, "MZ sans en-tete PE : refuse avant Wine");

    *(uint32_t *)(t + 0x3C) = 0xFFFFFFF0u;
    ecrire("/tmp/mz-loin", t, 128);
    refuse("/tmp/mz-loin", env_wine, ENOEXEC, "e_lfanew hors du fichier (0xFFFFFFF0)");

    ecrire("/tmp/elf-court", "\x7f" "ELF", 4);
    refuse("/tmp/elf-court", env_wine, ENOEXEC, "ELF tronque a 4 octets");

    memset(t, 0, sizeof t); memcpy(t, "\x7f" "ELF\x02\x01\x01", 7);   /* 64 bits */
    ecrire("/tmp/elf-64", t, 64);
    refuse("/tmp/elf-64", env_wine, ENOEXEC, "ELF 64 bits : pas pour ce monde");

    /* ELF i386 dont la table des segments est "a 0xFFFFFFF0" : l'addition deborderait */
    memset(t, 0, sizeof t); memcpy(t, "\x7f" "ELF\x01\x01\x01", 7);
    *(uint16_t *)(t + 16) = 2;  *(uint16_t *)(t + 18) = 3;    /* ET_EXEC, EM_386 */
    *(uint32_t *)(t + 20) = 1;  *(uint32_t *)(t + 24) = 0x08048000;
    *(uint32_t *)(t + 28) = 0xFFFFFFF0u;                      /* e_phoff */
    *(uint16_t *)(t + 40) = 52; *(uint16_t *)(t + 42) = 32; *(uint16_t *)(t + 44) = 2;
    ecrire("/tmp/elf-phoff", t, 128);
    refuse("/tmp/elf-phoff", env_wine, ENOEXEC, "ELF : table des segments a 0xFFFFFFF0");

    /* ELF avec un PT_INTERP place "a 0xFFFFFFF0" */
    *(uint32_t *)(t + 28) = 52; *(uint16_t *)(t + 44) = 1;
    uint32_t *ph = (uint32_t *)(t + 52);
    ph[0] = 3; ph[1] = 0xFFFFFFF0u; ph[4] = 20; ph[5] = 20;   /* PT_INTERP, p_offset, p_filesz */
    ecrire("/tmp/elf-interp", t, 128);
    refuse("/tmp/elf-interp", env_wine, ENOEXEC, "ELF : PT_INTERP hors du fichier");

    /* Un vrai programme coupe en deux : ses segments depassent du fichier */
    size_t n;
    uint8_t *salut = lire("/bin/salut", &n);
    if (salut && n > 4096) {
        ecrire("/tmp/salut-coupe", salut, 2048);
        refuse("/tmp/salut-coupe", env_wine, ENOEXEC, "ELF tronque (segments hors du fichier)");
    } else verifier(0, "lire /bin/salut");
    free(salut);

    /* .exe : on part du vrai bonjour.exe et on le piege */
    uint8_t *exe = lire("/bin/bonjour.exe", &n);
    if (!exe || n < 1024) { verifier(0, "lire /bin/bonjour.exe"); return 1; }
    uint32_t pe = *(uint32_t *)(exe + 0x3C), opt = pe + 24, reps = opt + 96;

    ecrire("/tmp/intact.exe", exe, n);
    verifier(lancer("/tmp/intact.exe", env_natif) == 0, "le .exe intact roule toujours (portail natif)");

    uint8_t *b = malloc(n);
    memcpy(b, exe, n); *(uint16_t *)(b + pe + 4) = 0x8664;   /* machine x86-64 */
    ecrire("/tmp/x64.exe", b, n);
    refuse("/tmp/x64.exe", env_wine, ENOEXEC, ".exe 64 bits : refuse avant Wine");

    memcpy(b, exe, n); *(uint16_t *)(b + pe + 20) = 0;        /* en-tete optionnel de 0 octet */
    ecrire("/tmp/opt-nul.exe", b, n);
    refuse("/tmp/opt-nul.exe", env_wine, ENOEXEC, ".exe : en-tete optionnel trop court");

    memcpy(b, exe, n); *(uint16_t *)(b + pe + 6) = 0xFFFF;    /* 65535 sections */
    ecrire("/tmp/sections.exe", b, n);
    refuse("/tmp/sections.exe", env_wine, ENOEXEC, ".exe : 65535 sections annoncees");

    memcpy(b, exe, n); *(uint32_t *)(b + reps + 8) = 0xFFFFFFF0u;   /* importations "a 0xFFFFFFF0" */
    ecrire("/tmp/imports.exe", b, n);
    refuse("/tmp/imports.exe", env_natif, ENOEXEC, ".exe : table d'importations a 0xFFFFFFF0");

    uint32_t rva_relocs = *(uint32_t *)(exe + reps + 40);
    uint32_t pos = rva_relocs ? rva_vers_fichier(exe, rva_relocs) : 0;
    if (pos) {
        /* ImageBase impossible (0xFFFF0000) : le chargeur doit deplacer l'image et lire les relocations */
        memcpy(b, exe, n); *(uint32_t *)(b + opt + 28) = 0xFFFF0000u;
        *(uint32_t *)(b + pos) = 0xFFFFF000u;                       /* page de relocation piegee */
        ecrire("/tmp/relocs.exe", b, n);
        refuse("/tmp/relocs.exe", env_natif, ENOEXEC, ".exe : relocation vers 0xFFFFF000 (ecriture hors image)");
        memcpy(b, exe, n); *(uint32_t *)(b + opt + 28) = 0xFFFF0000u;
        *(uint32_t *)(b + pos + 4) = 0xFFFFFFF8u;                   /* taille de bloc geante */
        ecrire("/tmp/bloc.exe", b, n);
        refuse("/tmp/bloc.exe", env_natif, ENOEXEC, ".exe : bloc de relocations de 4 Go");
    } else verifier(0, "bonjour.exe a des relocations");

    memcpy(b, exe, n);
    ecrire("/tmp/coupe.exe", b, n / 3);
    refuse("/tmp/coupe.exe", env_natif, ENOEXEC, ".exe tronque au tiers");

    const char *a_effacer[] = { "vide", "mz-seul", "mz-loin", "elf-court", "elf-64", "elf-phoff", "elf-interp",
        "salut-coupe", "intact.exe", "x64.exe", "opt-nul.exe", "sections.exe", "imports.exe", "relocs.exe",
        "bloc.exe", "coupe.exe" };
    for (unsigned i = 0; i < sizeof a_effacer / sizeof *a_effacer; i++) {
        char c[64];
        snprintf(c, sizeof c, "/tmp/%s", a_effacer[i]);
        unlink(c);
    }
    free(b); free(exe);
    printf("portail : %s\n", echecs ? "des essais ont echoue" : "tout est juste");
    return echecs;
}
