/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - lire et ecrire des images PNG, sans zlib ni libpng (d'apres les normes publiques
 * RFC 1950, RFC 1951 et PNG du W3C). Pour lexos-capture et lexos-image.
 *   ecrire_png : RVB, 8 bits ; repetitions (LZ77) et codes de Huffman fixes ;
 *   lire_png   : 8 ou 16 bits, gris, couleurs, palette, avec ou sans transparence ; pas les
 *                images entrelacees, ni les palettes de moins de 8 bits.
 * Un fichier abime rend NULL : chaque lecture verifie qu'il reste des octets. */
#ifndef LEXOS_PNG_H
#define LEXOS_PNG_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PNG_MAX_COTE   8192
#define PNG_MAX_POINTS (16 * 1024 * 1024)

/* ---- ce qui sert aux deux ---- */

static const unsigned short png_long_base[29] = { 3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258 };
static const unsigned char png_long_bits[29] = { 0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0 };
static const unsigned short png_dist_base[30] = { 1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577 };
static const unsigned char png_dist_bits[30] = { 0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13 };

static inline unsigned png_crc(unsigned c, const unsigned char *p, size_t n) {
    static unsigned table[256];
    if (!table[1])
        for (unsigned i = 0; i < 256; i++) {
            unsigned v = i;
            for (int k = 0; k < 8; k++) v = v & 1 ? 0xEDB88320u ^ v >> 1 : v >> 1;
            table[i] = v;
        }
    c = ~c;
    while (n--) c = table[(c ^ *p++) & 255] ^ c >> 8;
    return ~c;
}

static inline void png_mettre32(unsigned char *p, unsigned v) {
    p[0] = (unsigned char)(v >> 24); p[1] = (unsigned char)(v >> 16); p[2] = (unsigned char)(v >> 8); p[3] = (unsigned char)v;
}
static inline unsigned png_prendre32(const unsigned char *p) {
    return (unsigned)p[0] << 24 | (unsigned)p[1] << 16 | (unsigned)p[2] << 8 | p[3];
}

/* ---- ecrire ---- */

struct png_sortie { unsigned char *t; size_t n, place; unsigned bits; int nb, rate; };

static inline void png_octet(struct png_sortie *s, unsigned v) {
    if (s->n == s->place) {
        unsigned char *p = realloc(s->t, s->place = s->place * 2 + 65536);
        if (!p) { s->rate = 1; s->n = 0; s->place = s->t ? 65536 : 0; if (!s->t) return; }
        else s->t = p;
    }
    s->t[s->n++] = (unsigned char)v;
}
static inline void png_bits(struct png_sortie *s, unsigned v, int nb) {       /* le bit de poids faible d'abord */
    s->bits |= v << s->nb;
    for (s->nb += nb; s->nb >= 8; s->nb -= 8) { png_octet(s, s->bits & 255); s->bits >>= 8; }
}
static inline void png_code(struct png_sortie *s, unsigned v, int nb) {       /* un code de Huffman : l'inverse */
    unsigned r = 0;
    for (int i = 0; i < nb; i++) r |= (v >> i & 1) << (nb - 1 - i);
    png_bits(s, r, nb);
}
static inline void png_symbole(struct png_sortie *s, int v) {                 /* les codes fixes de la RFC 1951 */
    if (v < 144) png_code(s, (unsigned)(0x30 + v), 8);
    else if (v < 256) png_code(s, (unsigned)(0x190 + v - 144), 9);
    else if (v < 280) png_code(s, (unsigned)(v - 256), 7);
    else png_code(s, (unsigned)(0xC0 + v - 280), 8);
}

static inline void png_comprimer(struct png_sortie *s, const unsigned char *d, size_t n) {
    enum { CASES = 1 << 15 };
    int *vus = malloc(CASES * sizeof *vus);
    unsigned a = 1, b = 0;
    if (!vus) { s->rate = 1; return; }
    for (int i = 0; i < CASES; i++) vus[i] = -1;
    png_octet(s, 0x78); png_octet(s, 0x01);
    png_bits(s, 1, 1);                                  /* un seul bloc, le dernier... */
    png_bits(s, 1, 2);                                  /* ... aux codes fixes */
    for (size_t i = 0; i < n; ) {
        size_t lon = 0, ou = 0;
        if (i + 4 <= n) {
            unsigned h = ((unsigned)d[i] | (unsigned)d[i + 1] << 8 | (unsigned)d[i + 2] << 16 | (unsigned)d[i + 3] << 24) * 2654435761u >> 17;
            if (vus[h] >= 0 && i - (size_t)vus[h] <= 32768) {
                ou = i - (size_t)vus[h];
                while (lon < 258 && i + lon < n && d[i + lon] == d[i + lon - ou]) lon++;
            }
            vus[h] = (int)i;
        }
        if (lon < 4) { png_symbole(s, d[i++]); continue; }
        int k = 28, q = 29;
        while (png_long_base[k] > lon) k--;
        while (png_dist_base[q] > ou) q--;
        png_symbole(s, 257 + k);
        png_bits(s, (unsigned)(lon - png_long_base[k]), png_long_bits[k]);
        png_code(s, (unsigned)q, 5);
        png_bits(s, (unsigned)(ou - png_dist_base[q]), png_dist_bits[q]);
        i += lon;
    }
    png_symbole(s, 256);
    if (s->nb) png_bits(s, 0, 8 - s->nb);
    for (size_t i = 0; i < n; i++) { a = (a + d[i]) % 65521; b = (b + a) % 65521; }
    png_octet(s, b >> 8); png_octet(s, b & 255); png_octet(s, a >> 8); png_octet(s, a & 255);
    free(vus);
}

static inline int png_morceau(FILE *f, const char *nom, const unsigned char *d, size_t n) {
    unsigned char t[8];
    png_mettre32(t, (unsigned)n);
    memcpy(t + 4, nom, 4);
    unsigned c = png_crc(png_crc(0, t + 4, 4), d, n);
    int ok = fwrite(t, 1, 8, f) == 8 && (!n || fwrite(d, 1, n, f) == n);
    png_mettre32(t, c);
    return ok && fwrite(t, 1, 4, f) == 4;
}

/* Rend 1 si l'image est ecrite au complet. */
static inline int ecrire_png(FILE *f, const unsigned char *rvb, int l, int h) {
    unsigned char tete[13] = { 0 };
    struct png_sortie s = { 0 };
    size_t ligne = (size_t)l * 3 + 1;
    unsigned char *brut = malloc(ligne * (size_t)h);
    if (!brut) return 0;
    for (int y = 0; y < h; y++) {                       /* filtre 0 : les points tels quels */
        brut[(size_t)y * ligne] = 0;
        memcpy(brut + (size_t)y * ligne + 1, rvb + (size_t)y * (ligne - 1), ligne - 1);
    }
    png_comprimer(&s, brut, ligne * (size_t)h);
    free(brut);
    png_mettre32(tete, (unsigned)l);
    png_mettre32(tete + 4, (unsigned)h);
    tete[8] = 8; tete[9] = 2;
    int ok = !s.rate && fwrite("\x89PNG\r\n\x1a\n", 1, 8, f) == 8 && png_morceau(f, "IHDR", tete, 13) &&
             png_morceau(f, "IDAT", s.t, s.n) && png_morceau(f, "IEND", tete, 0);
    free(s.t);
    return ok;
}

/* ---- lire ---- */

struct png_entree { const unsigned char *t; size_t n, i; unsigned bits; int nb, rate; };
struct png_huffman { unsigned short nb[16], symbole[288]; };

static inline unsigned png_lire(struct png_entree *e, int nb) {
    while (e->nb < nb) {
        if (e->i >= e->n) { e->rate = 1; return 0; }
        e->bits |= (unsigned)e->t[e->i++] << e->nb;
        e->nb += 8;
    }
    unsigned v = e->bits & ((1u << nb) - 1);
    e->bits >>= nb;
    e->nb -= nb;
    return v;
}

static inline void png_preparer(struct png_huffman *h, const unsigned char *lon, int n) {
    unsigned short ou[16] = { 0 };
    memset(h, 0, sizeof *h);
    for (int i = 0; i < n; i++) h->nb[lon[i]]++;
    h->nb[0] = 0;
    for (int i = 1; i < 16; i++) ou[i] = (unsigned short)(ou[i - 1] + h->nb[i - 1]);
    for (int i = 0; i < n; i++) if (lon[i]) h->symbole[ou[lon[i]]++] = (unsigned short)i;
}

static inline int png_decoder(struct png_entree *e, const struct png_huffman *h) {
    int code = 0, premier = 0, ou = 0;
    for (int i = 1; i < 16; i++) {
        code |= (int)png_lire(e, 1);
        if (e->rate) return -1;
        if (code - h->nb[i] < premier) return h->symbole[ou + code - premier];
        ou += h->nb[i];
        premier = (premier + h->nb[i]) << 1;
        code <<= 1;
    }
    e->rate = 1;
    return -1;
}

/* Decomprime exactement `place` octets ; 0 si les donnees ne vont pas. */
static inline int png_decomprimer(const unsigned char *t, size_t n, unsigned char *but, size_t place) {
    static const unsigned char ordre[19] = { 16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15 };
    struct png_entree e = { t, n, 2, 0, 0, 0 };
    size_t k = 0;
    int dernier = 0;
    if (n < 6 || (t[0] & 15) != 8 || (t[1] & 32)) return 0;
    while (!dernier && !e.rate) {
        struct png_huffman hl, hd;
        unsigned char lon[320] = { 0 };
        dernier = (int)png_lire(&e, 1);
        unsigned genre = png_lire(&e, 2);
        if (genre == 0) {                               /* tel quel */
            e.bits = 0; e.nb = 0;
            if (e.i + 4 > n) return 0;
            size_t c = (size_t)(t[e.i] | t[e.i + 1] << 8);
            e.i += 4;
            if (c > n - e.i || c > place - k) return 0;
            memcpy(but + k, t + e.i, c);
            k += c; e.i += c;
            continue;
        }
        if (genre == 3) return 0;
        if (genre == 1) {
            for (int i = 0; i < 288; i++) lon[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
            png_preparer(&hl, lon, 288);
            memset(lon, 5, 30);
            png_preparer(&hd, lon, 30);
        } else {
            int nl = (int)png_lire(&e, 5) + 257, nd = (int)png_lire(&e, 5) + 1, nc = (int)png_lire(&e, 4) + 4;
            if (nl > 286 || nd > 30) return 0;
            for (int i = 0; i < nc; i++) lon[ordre[i]] = (unsigned char)png_lire(&e, 3);
            png_preparer(&hl, lon, 19);
            memset(lon, 0, sizeof lon);
            for (int i = 0; i < nl + nd; ) {
                int s = png_decoder(&e, &hl), fois = 1;
                unsigned char v = 0;
                if (s < 0) return 0;
                if (s < 16) v = (unsigned char)s;
                else if (s == 16) { if (!i) return 0; v = lon[i - 1]; fois = 3 + (int)png_lire(&e, 2); }
                else fois = s == 17 ? 3 + (int)png_lire(&e, 3) : 11 + (int)png_lire(&e, 7);
                if (i + fois > nl + nd) return 0;
                while (fois--) lon[i++] = v;
            }
            png_preparer(&hd, lon + nl, nd);
            png_preparer(&hl, lon, nl);
        }
        for (;;) {
            int s = png_decoder(&e, &hl);
            if (s < 0) return 0;
            if (s == 256) break;
            if (s < 256) { if (k == place) return 0; but[k++] = (unsigned char)s; continue; }
            if ((s -= 257) >= 29) return 0;
            size_t c = png_long_base[s] + png_lire(&e, png_long_bits[s]);
            int q = png_decoder(&e, &hd);
            if (q < 0 || q >= 30) return 0;
            size_t ou = png_dist_base[q] + png_lire(&e, png_dist_bits[q]);
            if (e.rate || ou > k || c > place - k) return 0;
            for (; c; c--, k++) but[k] = but[k - ou];
        }
    }
    return !e.rate && k == place;
}

/* Rend l x h points RVB, sur `fond` (0 a 255) la ou l'image est transparente ; NULL si elle ne se lit pas. */
static inline unsigned char *lire_png(const unsigned char *t, size_t n, int *pl, int *ph, int fond) {
    static const int canaux_de[7] = { 1, 0, 3, 1, 2, 0, 4 };
    unsigned char palette[768] = { 0 }, alphas[256], *tout = NULL, *brut = NULL, *rvb = NULL;
    size_t nt = 0;
    int l = 0, h = 0, genre = 0, bits = 0, canaux = 0;
    memset(alphas, 255, sizeof alphas);
    if (n < 33 || memcmp(t, "\x89PNG\r\n\x1a\n", 8) || !(tout = malloc(n))) return NULL;
    for (size_t i = 8; i + 12 <= n; ) {
        size_t c = png_prendre32(t + i);
        const unsigned char *d = t + i + 8;
        if (c > n - i - 12) break;
        if (!memcmp(t + i + 4, "IHDR", 4) && c == 13) {
            unsigned ul = png_prendre32(d), uh = png_prendre32(d + 4);
            bits = d[8]; genre = d[9];
            if (!ul || !uh || ul > PNG_MAX_COTE || uh > PNG_MAX_COTE || ul * uh > PNG_MAX_POINTS || genre > 6 || !canaux_de[genre] ||
                (bits != 8 && bits != 16) || (genre == 3 && bits != 8) || d[12]) break;
            l = (int)ul; h = (int)uh; canaux = canaux_de[genre];
        } else if (!memcmp(t + i + 4, "PLTE", 4) && c <= 768) memcpy(palette, d, c);
        else if (!memcmp(t + i + 4, "tRNS", 4) && genre == 3 && c <= 256) memcpy(alphas, d, c);
        else if (!memcmp(t + i + 4, "IDAT", 4)) { memcpy(tout + nt, d, c); nt += c; }
        else if (!memcmp(t + i + 4, "IEND", 4)) break;
        i += c + 12;
    }
    size_t pas = (size_t)(canaux * bits / 8), ligne = (size_t)l * pas;
    if (l && (brut = malloc((ligne + 1) * (size_t)h)) && (rvb = malloc((size_t)l * (size_t)h * 3)) && png_decomprimer(tout, nt, brut, (ligne + 1) * (size_t)h)) {
        for (int y = 0; y < h; y++) {
            unsigned char *q = brut + (size_t)y * (ligne + 1) + 1, *haut = y ? q - ligne - 1 : NULL, *r = rvb + (size_t)y * (size_t)l * 3;
            for (size_t x = 0; x < ligne; x++) {        /* defaire le filtre de la ligne */
                int a = x >= pas ? q[x - pas] : 0, b = haut ? haut[x] : 0, c = haut && x >= pas ? haut[x - pas] : 0, v = 0;
                if (q[-1] == 1) v = a;
                else if (q[-1] == 2) v = b;
                else if (q[-1] == 3) v = (a + b) / 2;
                else if (q[-1] == 4) {
                    int pa = abs(b - c), pb = abs(a - c), pc = abs(a + b - 2 * c);
                    v = pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
                }
                q[x] = (unsigned char)(q[x] + v);
            }
            for (int x = 0; x < l; x++, r += 3) {
                const unsigned char *p = q + (size_t)x * pas;
                int o = bits / 8, alpha = 255;
                if (genre == 3) { memcpy(r, palette + p[0] * 3, 3); alpha = alphas[p[0]]; }
                else if (canaux < 3) { r[0] = r[1] = r[2] = p[0]; if (canaux == 2) alpha = p[o]; }
                else { r[0] = p[0]; r[1] = p[o]; r[2] = p[2 * o]; if (canaux == 4) alpha = p[3 * o]; }
                if (alpha < 255) for (int c = 0; c < 3; c++) r[c] = (unsigned char)((r[c] * alpha + fond * (255 - alpha)) / 255);
            }
        }
        *pl = l; *ph = h;
    } else { free(rvb); rvb = NULL; }
    free(tout);
    free(brut);
    return rvb;
}
#endif
