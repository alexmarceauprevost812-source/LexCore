/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - structures transmises par le chargeur Multiboot 1 */
#pragma once
#include <stdint.h>

#define MULTIBOOT_MAGIE        0x2BADB002
#define MB_DRAPEAU_MEMOIRE     (1 << 0)
#define MB_DRAPEAU_CARTE_MEM   (1 << 6)
#define MB_DRAPEAU_ECRAN       (1 << 12)   /* l'ecran graphique (framebuffer) est decrit */

struct multiboot_info {
    uint32_t drapeaux;
    uint32_t mem_basse, mem_haute;     /* en Ko */
    uint32_t peripherique_demarrage;
    uint32_t ligne_commande;
    uint32_t mods_nombre, mods_adresse;
    uint32_t symboles[4];
    uint32_t carte_longueur, carte_adresse;
    uint32_t disques_longueur, disques_adresse, config, nom_chargeur, apm;
    uint32_t vbe_infos, vbe_mode_infos;
    uint16_t vbe_mode, vbe_segment, vbe_decalage, vbe_longueur;
    uint64_t ecran_adresse;            /* l'ecran graphique, deja pret (VBE ou GOP) */
    uint32_t ecran_pas, ecran_largeur, ecran_hauteur;   /* pas : octets par ligne */
    uint8_t  ecran_bpp, ecran_type;    /* type 1 : couleurs RGB directes */
    uint8_t  ecran_bourrage[2];        /* les couleurs sont dans une union alignee sur 4 (octet 112) */
    uint8_t  ecran_rouge_pos, ecran_rouge_taille, ecran_vert_pos, ecran_vert_taille, ecran_bleu_pos, ecran_bleu_taille;
} __attribute__((packed));

#define MB_MEM_DISPONIBLE 1

struct multiboot_carte {
    uint32_t taille;                   /* taille de l'entree, sans ce champ */
    uint64_t adresse;
    uint64_t longueur;
    uint32_t type;
} __attribute__((packed));
