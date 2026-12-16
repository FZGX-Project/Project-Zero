/* mmu.h - the game's page table (main.dol mmu.c): maps console addresses page by page and protects
 * ranges of memory.
 *
 * port: no address translation exists natively. The functions keep the page table as plain data so
 * that the bookkeeping of the original (free PTE search, look-ups, protection bits) behaves the same,
 * but nothing reads it to translate addresses: code that uses a mapped address (0x23800000.. set up
 * by main.rel _prolog) must use the real pointer of the block that was mapped there.
 * Declares the page-table entry (MmuPte), mmu.c's functions and its globals; used by mmu.c, main.c and main.rel's
 * game.c. The mapped block natively: docs/ARCHITECTURE.md "Memory and pointers". */
/* Subsystem document: docs/game/support.md */
#ifndef FZGX_DOL_MMU_H
#define FZGX_DOL_MMU_H

#define UNIT_main_mmu

#include "game.h"

/* Bytes in one page. */
#define MMU_PAGE_SIZE 0x1000u

/* One page table entry in the PowerPC (Gekko) format: 8 bytes, 8 per PTE group (64 bytes). */
typedef struct MmuPte {
    /* 0x00 */ u32 hi; /* MMU_PTE_V | VSID | MMU_PTE_H | API */
    /* 0x04 */ u32 lo; /* RPN | R | C | WIMG | PP */
} MmuPte;               /* size = 0x8 */

/* MmuPte.hi */
#define MMU_PTE_V 0x80000000u         /* entry valid */
#define MMU_PTE_VSID_MASK 0x7FFFFF80u /* virtual segment id, << 7 */
#define MMU_PTE_VSID_SHIFT 7
#define MMU_PTE_H 0x00000040u        /* entry is in the secondary PTE group */
#define MMU_PTE_API_MASK 0x0000003Fu /* abbreviated page index: (address >> 22) & 0x3F */
#define MMU_PTE_API_SHIFT 22

/* MmuPte.lo */
#define MMU_PTE_RPN_MASK 0xFFFFF000u /* physical page number, << 12 */
#define MMU_PTE_R 0x00000100u        /* referenced */
#define MMU_PTE_C 0x00000080u        /* changed */
#define MMU_PTE_W 0x00000040u        /* write-through */
#define MMU_PTE_I 0x00000020u        /* caching inhibited */
#define MMU_PTE_M 0x00000010u        /* memory coherence */
#define MMU_PTE_G 0x00000008u        /* guarded */
#define MMU_PTE_PP_MASK 0x00000003u  /* page protection */
#define MMU_PTE_LO_RESERVED_HI 0x00000E00u /* reserved bits 20-22 (cleared by mmu_set_pte) */
#define MMU_PTE_LO_RESERVED_LO 0x00000004u /* reserved bit 29 (cleared by mmu_set_pte) */

/* Entries in one PTE group. */
#define MMU_PTEG_ENTRIES 8

/* MmuPte.lo page protection values the game uses (segment keys are 0). */
#define MMU_PP_READ_WRITE 0
#define MMU_PP_READ_ONLY 3

/* g_mmu_page_table: the page table (console: its uncached address; the PTE group of a hash is found
 * through SDR1 on the console, natively through this pointer and g_mmu_page_table_size). */
extern MmuPte* g_mmu_page_table;
/* g_mmu_initialized: set to 1 by mmu_init. */
extern s32 g_mmu_initialized;
/* g_mmu_page_table_size: size of the page table in bytes (256 KB, 1 MB with the extended memory). */
extern u32 g_mmu_page_table_size;
/* g_mmu_pteg_count: number of PTE groups (64 bytes each) in the page table. */
extern u32 g_mmu_pteg_count;
/* g_mmu_unk_6720, g_mmu_unk_6724, g_mmu_unk_6726: set to 0, 0xFFFF and 0 by mmu_init; nothing in this
 * program reads them. */
extern u32 g_mmu_unk_6720;
extern u16 g_mmu_unk_6724;
extern u16 g_mmu_unk_6726;

void mmu_init(void);
void mmu_map_page(u32 ea, u32 pa, u8 write_through, u8 cache_inhibit, u8 pp);
void mmu_map_range(u32 ea, u32 pa, u32 size, u8 write_through, u8 cache_inhibit, u8 pp);
void mmu_set_read_only(u32 ea, u32 size, BOOL read_only);
u32 mmu_get_vsid(u32 ea);
void mmu_set_pte(MmuPte* pte, u32 ea, u32 pa);
void mmu_flush_pte(MmuPte* pte, u32 ea);
MmuPte* mmu_alloc_pte(u32 ea);
MmuPte* mmu_find_pte(u32 ea);
MmuPte* mmu_get_pteg(u32 hash);
u32 mmu_hash_primary(u32 ea);
u32 mmu_hash_secondary(u32 ea);

#endif
