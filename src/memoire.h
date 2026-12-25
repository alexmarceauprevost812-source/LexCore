/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - gestion de la memoire
 *   pmm_*    : pages physiques de 4 Ko (qui possede quel morceau de RAM)
 *   pages_*  : pagination, adresses virtuelles -> physiques
 *   kmalloc  : tas du noyau, petits blocs de taille libre */
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "multiboot.h"

#define TAILLE_PAGE 4096u

/* Memoire physique */
void     pmm_init(struct multiboot_info *mbi);
uint32_t pmm_allouer(void);            /* 0 si plus de memoire */
void     pmm_liberer(uint32_t adresse);     /* rendue seulement par son dernier proprietaire */
void     pmm_prendre(uint32_t adresse);     /* un proprietaire de plus (page partagee) */
uint32_t pmm_autres_proprietaires(uint32_t adresse);
uint32_t pmm_pages_libres(void);
uint32_t pmm_pages_totales(void);
uint32_t pmm_limite(void);             /* fin de la RAM utilisable */
void     pmm_reserver(uint32_t debut, uint32_t fin);   /* juste apres pmm_init : un module du chargeur */

/* Pagination */
#define PAGE_PRESENTE   0x1
#define PAGE_ECRITURE   0x2
#define PAGE_UTILISATEUR 0x4
#define PAGE_SANS_CACHE 0x18    /* PWT + PCD : registres et memoire d'une carte */
#define PAGE_PARTAGEE   0x200   /* bit libre pour le systeme : MAP_SHARED, fork ne copie pas */
#define PAGE_RESERVEE   0x400   /* page ABSENTE mais promise (mmap anonyme) : creee au premier acces */

/* Plan de l'espace virtuel, le meme que Linux i386 :
 *   0x00000000 - 0x0000FFFF  jamais associe (un pointeur nul plante tout de suite)
 *   0x00010000 - 0xBFFFFFFF  programme : propre a chaque processus
 *   0xC0000000 - 0xEFFFFFFF  carte directe de la RAM (physique + 0xC0000000) ;
 *                            le noyau y tourne, a 0xC0100000 (charge a 1 Mo)
 *   0xF0000000 - 0xF3FFFFFF  tas du noyau
 *   0xF4000000 - 0xF7FFFFFF  registres des cartes (MMIO : AHCI...), sans cache */
#define ESPACE_UTILISATEUR_DEBUT 0x00010000u    /* comme vm.mmap_min_addr de Linux */
#define ESPACE_UTILISATEUR_FIN   0xC0000000u
#define PDE_UTILISATEUR_DEBUT    0u
#define PDE_UTILISATEUR_FIN      (ESPACE_UTILISATEUR_FIN >> 22)
#define CARTE_DIRECTE            0xC0000000u
#define RAM_MAX                  0x30000000u   /* 768 Mo utilises pour l'instant */
#define TAS_DEBUT                0xF0000000u
#define TAS_FIN                  0xF4000000u   /* 64 Mo de tas au plus */
#define MMIO_DEBUT               0xF4000000u
#define MMIO_FIN                 0xF8000000u

/* Acceder a une adresse physique depuis le noyau (pagination active) */
#define PHYS(adresse) ((void *)((uint32_t)(adresse) + CARTE_DIRECTE))

void pages_init(void);
int  pages_associer(uint32_t virt, uint32_t phys, uint32_t drapeaux);
uint32_t pages_traduire(uint32_t virt); /* 0 si non associee */
/* Les registres d'une carte (adresse physique, souvent au-dela de la RAM) : associes
 * dans la zone MMIO, sans cache (le processeur ne doit pas garder de vieille valeur).
 * Rend l'adresse virtuelle, ou 0 si la zone est pleine. */
volatile void *pages_mmio(uint32_t phys, uint32_t taille);
void *pages_fenetre(uint32_t phys);      /* une page de RAM au-dela de RAM_MAX ; interruptions coupees */

/* Espaces memoire des processus */
uint32_t *pages_noyau(void);
uint32_t *pages_creer_espace(void);
void      pages_detruire_espace(uint32_t *rep);
uint32_t *pages_copier_espace(uint32_t *source);
void      pages_activer(uint32_t *rep);
int       pages_associer_dans(uint32_t *rep, uint32_t virt, uint32_t phys, uint32_t drapeaux);
void      pages_retirer_dans(uint32_t *rep, uint32_t virt);
uint32_t  pages_traduire_dans(uint32_t *rep, uint32_t virt);
int       pages_utilisateur_valide(uint32_t *rep, uint32_t debut, uint32_t taille);    /* le noyau va y ecrire */
int       pages_utilisateur_lisible(uint32_t *rep, uint32_t debut, uint32_t taille);   /* il va seulement lire */
void      pages_retirer_partagees(uint32_t *rep);   /* fin d'un processus : lacher ses pages partagees */
/* Memoire a la demande : mmap anonyme ne fait que promettre les pages ; la premiere
 * lecture ou ecriture (faute de page, ou un appel systeme qui la touche) les cree. */
int       pages_reserver_dans(uint32_t *rep, uint32_t virt);
int       pages_occupee_dans(uint32_t *rep, uint32_t virt);   /* associee ou promise */
uint32_t  pages_comptees(uint32_t *rep);                       /* pages d'un programme, associees ou promises */
int       pages_remplir(uint32_t *rep, uint32_t virt);        /* 1 = creee, 0 = pas promise, -1 = plus de RAM */

/* Tas du noyau */
void   tas_init(void);
void  *kmalloc(size_t taille);
void   kfree(void *ptr);
size_t tas_utilise(void);
size_t tas_pic(int recommencer);        /* le plus qu'il a servi depuis le dernier tas_pic(1) */
size_t tas_taille(void);

/* Copie vers ou depuis la memoire d'un programme (copie.S) : 0, ou -EFAULT si une
 * de ses pages a disparu (munmap par un autre thread pendant que l'appel dormait).
 * Le noyau ne plante jamais. Le pointeur doit deja avoir passe memoire_ok. */
int copie_sure(void *dest, const void *source, uint32_t taille);
extern char copie_sure_faute[], copie_sure_correction[];


