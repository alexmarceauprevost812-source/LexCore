/* LexCore - appels systeme (int $0x80)
 * Les numeros et la convention sont ceux de Linux i386 :
 *   eax = numero, ebx/ecx/edx/esi/edi = arguments, resultat dans eax,
 *   erreur = -errno. C'est le premier pas de la compatibilite Linux. */
#pragma once
#include <stdint.h>
#include "interruptions.h"

uint32_t appel_systeme(struct registres *r);
