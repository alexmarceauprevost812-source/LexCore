/* LexCore - heure reelle
 * L'horloge CMOS (RTC) est lue une fois au demarrage, puis on avance
 * avec l'horloge du noyau (100 tics par seconde). */
#include "temps.h"
#include "interruptions.h"
#include "io.h"

static uint32_t depart_unix, depart_ticks;

static uint8_t cmos(uint8_t registre) {
    outb(0x70, registre);
    return inb(0x71);
}

static uint32_t jours_depuis_1970(uint32_t an, uint32_t mois, uint32_t jour) {
    static const uint16_t avant_mois[12] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
    uint32_t jours = (an - 1970) * 365;
    for (uint32_t a = 1970; a < an; a++)
        if ((a % 4 == 0 && a % 100 != 0) || a % 400 == 0) jours++;
    jours += avant_mois[(mois - 1) % 12];
    if (mois > 2 && ((an % 4 == 0 && an % 100 != 0) || an % 400 == 0)) jours++;
    return jours + jour - 1;
}

void temps_init(void) {
    uint32_t f = irq_couper();
    while (cmos(0x0A) & 0x80) { }              /* attendre la fin d'une mise a jour */
    uint8_t s = cmos(0x00), m = cmos(0x02), h = cmos(0x04);
    uint8_t j = cmos(0x07), mo = cmos(0x08), a = cmos(0x09), b = cmos(0x0B);
    irq_restaurer(f);

    int pm = h & 0x80;
    h &= 0x7F;
    if (!(b & 0x04)) {                          /* valeurs en BCD */
        s = (uint8_t)((s & 0x0F) + (s >> 4) * 10);
        m = (uint8_t)((m & 0x0F) + (m >> 4) * 10);
        h = (uint8_t)((h & 0x0F) + (h >> 4) * 10);
        j = (uint8_t)((j & 0x0F) + (j >> 4) * 10);
        mo = (uint8_t)((mo & 0x0F) + (mo >> 4) * 10);
        a = (uint8_t)((a & 0x0F) + (a >> 4) * 10);
    }
    if (!(b & 0x02) && pm) h = (uint8_t)((h + 12) % 24);   /* format 12 h */
    if (mo < 1 || mo > 12 || j < 1 || j > 31) { mo = 1; j = 1; }

    depart_unix = jours_depuis_1970(2000u + a, mo, j) * 86400u + h * 3600u + m * 60u + s;
    depart_ticks = horloge_ticks();
}

uint32_t temps_unix(void) {
    return depart_unix + (horloge_ticks() - depart_ticks) / 100;
}
