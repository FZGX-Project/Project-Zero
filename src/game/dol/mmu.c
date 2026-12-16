/* mmu.c - the game's page table (main.dol from 0x800071B8; the original file is mmu.c, the name its panic message
 * gives): set-up of the hashed page table and the segments (mmu_init, called at boot), mapping of pages and ranges
 * (mmu_map_page, mmu_map_range; main.rel _prolog maps 0x23800000..), write protection of ranges (mmu_set_read_only).
 * See mmu.h for what the port keeps. */
/* Subsystem document: docs/game/support.md */
/* clang-format off */
#include "game.h"
#include "dol/mmu.h"
#include "dol/main_data.h"
/* clang-format on */

/* Number of 4 KB pages of the extended (development hardware) memory map mmu_init maps 1:1 at
 * 0x80000000 when that memory is present (48 MB). */
#define MMU_EXT_MAP_PAGES 0x3000

/* g_mmu_page_table: the page table (console: uncached address of the table). */
MmuPte* g_mmu_page_table;
/* g_mmu_initialized: set to 1 by mmu_init. */
s32 g_mmu_initialized;
/* g_mmu_page_table_size: size of the page table in bytes (256 KB, 1 MB with the extended memory). */
u32 g_mmu_page_table_size;
/* g_mmu_pteg_count: number of PTE groups in the table (64 bytes each). */
u32 g_mmu_pteg_count;
/* g_mmu_unk_6720, g_mmu_unk_6724, g_mmu_unk_6726: set to 0, 0xFFFF and 0 by mmu_init, read by nothing in
 * this program. */
u32 g_mmu_unk_6720;
u16 g_mmu_unk_6724;
u16 g_mmu_unk_6726;
/* port: the values mmu_init writes into the 16 segment registers (mtsrin), read back by
 * mmu_get_vsid (mfsrin on the console). */
static u32 s_mmu_segment_regs[16];

/* Creates the page table below the arena (or below the extended memory when present) and gives each
 * 256 MB segment its VSID; with the extended memory also maps its 48 MB page by page and shrinks the
 * BAT that covered it to 2 MB. */
/* @orig main 0x800071B8 */
void mmu_init(void) {
    u8* table;
    u32 vsid_step;
    u32 seg;

    g_mmu_initialized = 1;
    table = (u8*)(((uintptr_t)OSGetArenaHi() - 0x40000) & ~(uintptr_t)0x3FFFF);
    OSSetArenaHi(table);
    g_mmu_pteg_count = 0x1000;
    if (g_av_flags & AV_FLAG_EXT_MEM) {
        /* the table goes at the top of the extended memory, aligned to its size */
        table = g_av_ext_mem_hi;
        g_mmu_page_table_size = g_mmu_pteg_count << 8;
        g_mmu_pteg_count = g_mmu_pteg_count << 2;
        table = g_av_ext_mem_hi =
            (u8*)(((uintptr_t)table - g_mmu_page_table_size) & ~(uintptr_t)(g_mmu_page_table_size - 1));
    } else {
        g_mmu_page_table_size = g_mmu_pteg_count << 6;
    }
    /* port: console: the uncached mirror of the table (0xC0000000 | physical address) */
    g_mmu_page_table = (MmuPte*)table;
    memset(g_mmu_page_table, 0, g_mmu_page_table_size);
    /* port: the console turns address translation off (MSR), loads SDR1 with the physical address of
     * the table and its mask ((size - 1) >> 16) and turns it back on; nothing to do natively */
    PORT_NOTE("SDR1 / MSR set-up removed");
    vsid_step = g_mmu_pteg_count >> 4;
    for (seg = 0; seg < 16; seg++) {
        /* port: mtsrin(value, seg << 28) */
        s_mmu_segment_regs[seg] = ((seg + 8) & 0xF) * vsid_step;
    }
    /* port: the console synchronises the TLBs here (isync/sync/tlbsync) */
    if (g_av_flags & AV_FLAG_EXT_MEM) {
        u32 page;

        for (page = 0; page < MMU_EXT_MAP_PAGES; page++) {
            mmu_map_page(0x80000000u + page * MMU_PAGE_SIZE, page * MMU_PAGE_SIZE, FALSE, FALSE, MMU_PP_READ_WRITE);
        }
        /* port: the console then sets the block length of DBAT0 (0x80000000) to 2 MB, so the rest of
         * the memory goes through the page table, and clears DBAT2 */
        PORT_NOTE("DBAT0/DBAT2 changes removed");
    }
    g_mmu_unk_6726 = 0;
    g_mmu_unk_6724 = 0xFFFF;
    g_mmu_unk_6720 = 0;
}

/* Maps the 4 KB page of `ea` to the physical page of `pa` with the given write-through, caching
 * inhibited and protection bits. Panics when the page's PTE groups are full. */
/* @orig main 0x8000740C */
void mmu_map_page(u32 ea, u32 pa, u8 write_through, u8 cache_inhibit, u8 pp) {
    MmuPte* pte = mmu_alloc_pte(ea);

    if (pte == NULL) {
        GAME_PANIC_AT("mmu.c", 461, "MMU: can't allocate PTE.\n");
    }
    pte->hi = (pte->hi & ~MMU_PTE_VSID_MASK) | ((mmu_get_vsid(ea) << MMU_PTE_VSID_SHIFT) & MMU_PTE_VSID_MASK);
    pte->hi = (pte->hi & ~MMU_PTE_API_MASK) | ((ea >> MMU_PTE_API_SHIFT) & MMU_PTE_API_MASK);
    pte->lo = (pte->lo & ~MMU_PTE_W) | (((u32)write_through << 6) & MMU_PTE_W);
    pte->lo = (pte->lo & ~MMU_PTE_I) | (((u32)cache_inhibit << 5) & MMU_PTE_I);
    pte->lo = (pte->lo & ~MMU_PTE_PP_MASK) | (pp & MMU_PTE_PP_MASK);
    mmu_set_pte(pte, ea, pa);
}

/* Maps `size` bytes from `ea` to `pa` page by page (the range is extended to whole pages from the
 * page offset of `pa`). */
/* @orig main 0x800074C4 */
void mmu_map_range(u32 ea, u32 pa, u32 size, u8 write_through, u8 cache_inhibit, u8 pp) {
    u32 count = (size + (pa & (MMU_PAGE_SIZE - 1)) + (MMU_PAGE_SIZE - 1)) >> 12;
    u32 i;

    for (i = 0; i < count; i++) {
        /* inlined mmu_map_page (same panic line) */
        mmu_map_page(ea, pa, write_through, cache_inhibit, pp);
        ea += MMU_PAGE_SIZE;
        pa += MMU_PAGE_SIZE;
    }
}

/* Makes the mapped pages of `size` bytes from `ea` read-only (or read/write again). Pages that are
 * not mapped are skipped. */
/* @orig main 0x800075AC */
void mmu_set_read_only(u32 ea, u32 size, BOOL read_only) {
    u32 page = ea & ~(MMU_PAGE_SIZE - 1);
    u8 pp = (read_only != 0) ? MMU_PP_READ_ONLY : MMU_PP_READ_WRITE;
    u32 count = (size + (page & (MMU_PAGE_SIZE - 1)) + (MMU_PAGE_SIZE - 1)) >> 12;
    u32 i;

    for (i = 0; i < count; i++) {
        MmuPte* pte = mmu_find_pte(page);

        if (pte != NULL) {
            pte->lo = (pte->lo & ~MMU_PTE_PP_MASK) | (pp & MMU_PTE_PP_MASK);
            mmu_flush_pte(pte, page);
        }
        page += MMU_PAGE_SIZE;
    }
}

/* The VSID of the segment `ea` lies in. */
/* @orig main 0x80007654 */
u32 mmu_get_vsid(u32 ea) {
    /* port: console: mfsrin(ea & 0xF0000000) */
    return s_mmu_segment_regs[ea >> 28] & 0x00FFFFFF;
}

/* Fills the page table entry `pte` for the page of `ea` with the physical page of `pa` (clears the
 * reserved, referenced, changed, coherence and guarded bits) and marks it valid. */
/* @orig main 0x80007664 */
void mmu_set_pte(MmuPte* pte, u32 ea, u32 pa) {
    pte->lo &= ~MMU_PTE_LO_RESERVED_HI;
    pte->lo &= ~MMU_PTE_LO_RESERVED_LO;
    pte->lo = (pte->lo & ~MMU_PTE_RPN_MASK) | (pa & 0x0FFFF000u);
    pte->lo &= ~MMU_PTE_R;
    pte->lo &= ~MMU_PTE_C;
    pte->lo &= ~MMU_PTE_M;
    pte->lo &= ~MMU_PTE_G;
    /* port: console: sync; tlbie(ea); sync; tlbsync; sync - the TLB entry of the page is dropped */
    (void)ea;
    pte->hi |= MMU_PTE_V;
    /* port: console: dcbf(pte) and the same TLB invalidation again */
    PORT_NOTE("TLB invalidation and PTE cache flush removed");
}

/* Makes a changed page table entry take effect: flushes it from the data cache and drops the TLB
 * entry of `ea`. */
/* @orig main 0x80007700 */
void mmu_flush_pte(MmuPte* pte, u32 ea) {
    /* port: console: sync; tlbie(ea); sync; tlbsync; sync; dcbf(pte); sync; tlbie(ea); ... - nothing
     * caches the page table natively */
    (void)pte;
    (void)ea;
    PORT_NOTE("TLB invalidation and PTE cache flush removed");
}

/* A free entry for `ea` in its primary PTE group, else in its secondary group (then marked with the
 * H bit); NULL when both groups are full. */
/* @orig main 0x80007730 */
MmuPte* mmu_alloc_pte(u32 ea) {
    u32 hash[2];
    u32 h;

    hash[0] = mmu_hash_primary(ea);
    hash[1] = mmu_hash_secondary(ea);
    for (h = 0; h < 2; h++) {
        MmuPte* group = mmu_get_pteg(hash[h]);
        u32 i;

        for (i = 0; i < MMU_PTEG_ENTRIES; i++) {
            if (!(group[i].hi & MMU_PTE_V)) {
                group[i].hi = (group[i].hi & ~MMU_PTE_H) | ((h << 6) & MMU_PTE_H);
                return &group[i];
            }
        }
    }
    return NULL;
}

/* The valid entry that maps `ea` (same VSID, page index and hash function), NULL if the page is not
 * mapped. */
/* @orig main 0x800077E0 */
MmuPte* mmu_find_pte(u32 ea) {
    u32 vsid = mmu_get_vsid(ea);
    u32 api = (ea >> MMU_PTE_API_SHIFT) & MMU_PTE_API_MASK;
    u32 hash[2];
    u32 h;

    hash[0] = mmu_hash_primary(ea);
    hash[1] = mmu_hash_secondary(ea);
    for (h = 0; h < 2; h++) {
        MmuPte* group = mmu_get_pteg(hash[h]);
        u32 i;

        for (i = 0; i < MMU_PTEG_ENTRIES; i++) {
            MmuPte* pte = &group[i];

            if ((pte->hi & MMU_PTE_V) && ((pte->hi >> 6) & 1) == h && (pte->hi & MMU_PTE_API_MASK) == api &&
                ((pte->hi >> MMU_PTE_VSID_SHIFT) & 0x00FFFFFF) == vsid) {
                return pte;
            }
        }
    }
    return NULL;
}

/* The PTE group at byte offset `hash` (a hash shifted left by 6) of the page table. */
/* @orig main 0x800079A0 */
MmuPte* mmu_get_pteg(u32 hash) {
    /* port: console: (SDR1 & 0xFFFF0000) | (hash & ((SDR1 << 16) | 0xFFFF)) | 0x80000000, i.e. the
     * cached address of the table base plus the hash masked to the table size */
    return &g_mmu_page_table[(hash & (g_mmu_page_table_size - 1)) / sizeof(MmuPte)];
}

/* Primary page table hash of `ea`, as a byte offset of its PTE group. */
/* @orig main 0x800079C4 */
u32 mmu_hash_primary(u32 ea) {
    u32 vsid = mmu_get_vsid(ea);

    return (((ea >> 12) & 0xFFFF) ^ (vsid & 0x7FFFF)) << 6;
}

/* Secondary page table hash of `ea` (the complement of the primary one), as a byte offset. */
/* @orig main 0x80007A00 */
u32 mmu_hash_secondary(u32 ea) {
    u32 vsid = mmu_get_vsid(ea);

    return ((((ea >> 12) & 0xFFFF) ^ (vsid & 0x7FFFF)) << 6) ^ 0x01FFFFC0u;
}
