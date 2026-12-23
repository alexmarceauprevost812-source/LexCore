/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - eteindre et redemarrer la machine */
#ifndef ARRET_H
#define ARRET_H

enum arret_mode { ARRET_ETEINDRE, ARRET_REDEMARRER, ARRET_FIGER };

void arret_init(void);                  /* au demarrage : lit les tables ACPI */
/* Le disque a jour (personne au milieu d'une ecriture), puis la machine s'arrete. Ne revient pas. */
void arret_machine(enum arret_mode mode) __attribute__((noreturn));

#endif
