/* SPDX-License-Identifier: GPL-3.0-or-later */
/* compte : compte jusqu'a 5 en dormant entre chaque nombre */
#include "lexlib.h"

int main(void) {
    for (int i = 1; i <= 5; i++) {
        afficher_nombre(i);
        afficher(i < 5 ? "... " : "!\n");
        dormir_ms(150);
    }
    return 0;
}
