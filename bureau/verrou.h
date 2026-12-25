/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - le code du verrou d'ecran. Le code n'est jamais ecrit : le fichier garde un sel au
 * hasard et une empreinte (SHA-256, FIPS 180-4, refaite TOURS fois). Lui seul peut le lire : root.
 * Pour lexos-veille et lexos-parametres. */
#ifndef LEXOS_VERROU_H
#define LEXOS_VERROU_H
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define FICHIER_VERROU "/etc/lexos/verrou"
#define CODE_MAX 63
#define CODE_MIN 4
#define TOURS 5000

static inline void sha256(const unsigned char *m, size_t n, unsigned char but[32]) {      /* n : 200 au plus */
    static const uint32_t k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2 };
    uint32_t h[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 }, w[64];
    unsigned char bloc[256] = { 0 };
    if (n > 200) n = 200;
    size_t total = (n + 9 + 63) / 64 * 64;
    memcpy(bloc, m, n);
    bloc[n] = 0x80;
    bloc[total - 2] = (unsigned char)(n * 8 >> 8);
    bloc[total - 1] = (unsigned char)(n * 8);
#define TOURNE(x, r) ((x) >> (r) | (x) << (32 - (r)))
    for (size_t b = 0; b < total; b += 64) {
        uint32_t v[8];
        for (int i = 0; i < 16; i++) w[i] = (uint32_t)bloc[b + (size_t)i * 4] << 24 | (uint32_t)bloc[b + (size_t)i * 4 + 1] << 16 | (uint32_t)bloc[b + (size_t)i * 4 + 2] << 8 | bloc[b + (size_t)i * 4 + 3];
        for (int i = 16; i < 64; i++)
            w[i] = w[i - 16] + (TOURNE(w[i - 15], 7) ^ TOURNE(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] + (TOURNE(w[i - 2], 17) ^ TOURNE(w[i - 2], 19) ^ w[i - 2] >> 10);
        memcpy(v, h, sizeof v);
        for (int i = 0; i < 64; i++) {
            uint32_t t1 = v[7] + (TOURNE(v[4], 6) ^ TOURNE(v[4], 11) ^ TOURNE(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + k[i] + w[i];
            uint32_t t2 = (TOURNE(v[0], 2) ^ TOURNE(v[0], 13) ^ TOURNE(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
            memmove(v + 1, v, 7 * sizeof *v);
            v[4] += t1;
            v[0] = t1 + t2;
        }
        for (int i = 0; i < 8; i++) h[i] += v[i];
    }
#undef TOURNE
    for (int i = 0; i < 32; i++) but[i] = (unsigned char)(h[i / 4] >> (24 - i % 4 * 8));
}

static inline void empreinte(const unsigned char sel[16], const char *code, unsigned char but[32]) {
    unsigned char m[16 + 32 + CODE_MAX + 1] = { 0 };
    size_t n = strlen(code);
    if (n > CODE_MAX) n = CODE_MAX;
    memcpy(m, sel, 16);
    memcpy(m + 48, code, n);
    for (int i = 0; i < TOURS; i++) { sha256(m, 48 + n, but); memcpy(m + 16, but, 32); }
}

/* 1 : un code est choisi */
static inline int lire_verrou(unsigned char t[48]) {
    FILE *f = fopen(FICHIER_VERROU, "rb");
    int ok = f && fread(t, 1, 48, f) == 48;
    if (f) fclose(f);
    return ok;
}

static inline int bon_code(const char *code) {
    unsigned char t[48], e[32];
    int faux = 0;
    if (!lire_verrou(t)) return 0;
    empreinte(t, code, e);
    for (int i = 0; i < 32; i++) faux |= e[i] ^ t[16 + i];
    return !faux;
}

static inline int poser_code(const char *code) {
    unsigned char t[48];
    int h = open("/dev/urandom", O_RDONLY);
    int ok = h >= 0 && read(h, t, 16) == 16;
    if (h >= 0) close(h);
    if (!ok) return 0;
    empreinte(t, code, t + 16);
    unlink(FICHIER_VERROU ".neuf");
    h = open(FICHIER_VERROU ".neuf", O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (h < 0) return 0;
    ok = write(h, t, 48) == 48;
    if (close(h) != 0) ok = 0;
    return ok && rename(FICHIER_VERROU ".neuf", FICHIER_VERROU) == 0;
}
#endif
