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

/* Pagination */
#define PAGE_PRESENTE   0x1
#define PAGE_ECRITURE   0x2
#define PAGE_UTILISATEUR 0x4
#define PAGE_PARTAGEE   0x200   /* bit libre pour le systeme : MAP_SHARED, fork ne copie pas */

/* Plan de l'espace virtuel, le meme que Linux i386 pour les programmes :
 *   0x00000000 - 0x007FFFFF  noyau (code, donnees, ecran) associe a l'identique
 *   0x00800000 - 0xBFFFFFFF  programme : propre a chaque processus
 *   0xC0000000 - 0xEFFFFFFF  carte directe de la RAM (physique + 0xC0000000)
 *   0xF0000000 - 0xF3FFFFFF  tas du noyau */
#define NOYAU_IDENTITE_FIN       0x00800000u
#define ESPACE_UTILISATEUR_DEBUT NOYAU_IDENTITE_FIN
#define ESPACE_UTILISATEUR_FIN   0xC0000000u
#define PDE_UTILISATEUR_DEBUT    (ESPACE_UTILISATEUR_DEBUT >> 22)
#define PDE_UTILISATEUR_FIN      (ESPACE_UTILISATEUR_FIN >> 22)
#define CARTE_DIRECTE            0xC0000000u
#define RAM_MAX                  0x30000000u   /* 768 Mo utilises pour l'instant */
#define TAS_DEBUT                0xF0000000u
#define TAS_FIN                  0xF4000000u   /* 64 Mo de tas au plus */

/* Acceder a une adresse physique depuis le noyau (pagination active) */
#define PHYS(adresse) ((void *)((uint32_t)(adresse) + CARTE_DIRECTE))

void pages_init(void);
int  pages_associer(uint32_t virt, uint32_t phys, uint32_t drapeaux);
uint32_t pages_traduire(uint32_t virt); /* 0 si non associee */

/* Espaces memoire des processus */
uint32_t *pages_noyau(void);
uint32_t *pages_creer_espace(void);
void      pages_detruire_espace(uint32_t *rep);
uint32_t *pages_copier_espace(uint32_t *source);
void      pages_activer(uint32_t *rep);
int       pages_associer_dans(uint32_t *rep, uint32_t virt, uint32_t phys, uint32_t drapeaux);
void      pages_retirer_dans(uint32_t *rep, uint32_t virt);
uint32_t  pages_traduire_dans(uint32_t *rep, uint32_t virt);
int       pages_utilisateur_valide(uint32_t *rep, uint32_t debut, uint32_t taille);
void      pages_retirer_partagees(uint32_t *rep);   /* fin d'un processus : lacher ses pages partagees */

/* Tas du noyau */
void   tas_init(void);
void  *kmalloc(size_t taille);
void   kfree(void *ptr);
size_t tas_utilise(void);
size_t tas_taille(void);
