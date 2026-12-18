/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - memcpy, memset, memmove, memcmp
 * Le noyau n'a pas de bibliotheque C, mais le compilateur appelle ces quatre
 * fonctions de lui-meme (copie d'une grosse structure, tableau mis a zero).
 * Un noyau autonome doit donc les fournir. */
/* empecher GCC de remplacer ces boucles par un appel... a elles-memes */
#pragma GCC optimize("no-tree-loop-distribute-patterns")
#include <stddef.h>
#include <stdint.h>

void *memcpy(void *dest, const void *src, size_t n) {
    void *d = dest;                            /* rep movsb avance le pointeur : on rend l'original */
    __asm__ volatile ("rep movsb" : "+D"(d), "+S"(src), "+c"(n) : : "memory");
    return dest;
}

void *memset(void *dest, int c, size_t n) {
    uint8_t *d = dest;
    while (n--) *d++ = (uint8_t)c;
    return dest;
}

void *memmove(void *dest, const void *src, size_t n) {
    uint8_t *d = dest;
    const uint8_t *s = src;
    if (d < s) while (n--) *d++ = *s++;
    else { d += n; s += n; while (n--) *--d = *--s; }
    return dest;
}

int memcmp(const void *a, const void *b, size_t n) {
    const uint8_t *x = a, *y = b;
    for (; n; n--, x++, y++) if (*x != *y) return *x < *y ? -1 : 1;
    return 0;
}
