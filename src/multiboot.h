/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - structures transmises par le chargeur Multiboot 1 */
#pragma once
#include <stdint.h>

#define MULTIBOOT_MAGIE        0x2BADB002
#define MB_DRAPEAU_MEMOIRE     (1 << 0)
#define MB_DRAPEAU_CARTE_MEM   (1 << 6)

struct multiboot_info {
    uint32_t drapeaux;
    uint32_t mem_basse, mem_haute;     /* en Ko */
    uint32_t peripherique_demarrage;
    uint32_t ligne_commande;
    uint32_t mods_nombre, mods_adresse;
    uint32_t symboles[4];
    uint32_t carte_longueur, carte_adresse;
} __attribute__((packed));

#define MB_MEM_DISPONIBLE 1

struct multiboot_carte {
    uint32_t taille;                   /* taille de l'entree, sans ce champ */
    uint64_t adresse;
    uint64_t longueur;
    uint32_t type;
} __attribute__((packed));
