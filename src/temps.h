/* LexCore - heure reelle (horloge CMOS du PC) */
#pragma once
#include <stdint.h>

void     temps_init(void);       /* lit l'horloge CMOS une fois au demarrage */
uint32_t temps_unix(void);       /* secondes depuis le 1er janvier 1970 (UTC) */
