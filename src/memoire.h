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
void     pmm_liberer(uint32_t adresse);
uint32_t pmm_pages_libres(void);
uint32_t pmm_pages_totales(void);
uint32_t pmm_limite(void);             /* fin de la RAM utilisable */

/* Pagination */
#define PAGE_PRESENTE   0x1
#define PAGE_ECRITURE   0x2
#define PAGE_UTILISATEUR 0x4

void pages_init(void);
int  pages_associer(uint32_t virt, uint32_t phys, uint32_t drapeaux);
uint32_t pages_traduire(uint32_t virt); /* 0 si non associee */

/* Tas du noyau */
void   tas_init(void);
void  *kmalloc(size_t taille);
void   kfree(void *ptr);
size_t tas_utilise(void);
size_t tas_taille(void);
