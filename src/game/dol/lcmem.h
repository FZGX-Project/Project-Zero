/* lcmem.h - memory copy and fill through the locked cache (main.dol 0x800791A4-0x80079653, the last
 * engine functions before the C library): the free part of the locked cache is the staging buffer,
 * whole kilobytes and 32-byte blocks move by locked-cache DMA (LCLoadBlocks / LCStoreBlocks), the rest
 * by the CPU. With no buffer they fall back to the CPU copies. mem_copy_fast / mem_set_fast (util.c)
 * pick them for 32-byte aligned memory; many units also call them directly.
 * The original source file name is not known; the file is named after its purpose.
 * Declares the copy and fill functions; used by util.c and many other files. The locked cache natively:
 * docs/ARCHITECTURE.md "Memory and pointers". */
/* Subsystem document: docs/game/support.md */
#ifndef FZGX_DOL_LCMEM_H
#define FZGX_DOL_LCMEM_H

#include "game.h"

/* Takes all free kilobytes of the locked cache as the staging buffer (at boot, after main.c reserved
 * its own blocks). */
void lcmem_init(void);

/* Copies `size` bytes from `src` to `dst` (both 32-byte aligned) through the locked cache. */
void lcmem_copy(void* dst, const void* src, u32 size);

/* Fills `size` bytes at `dst` (32-byte aligned) with `value` through the locked cache. */
void lcmem_fill(void* dst, u8 value, u32 size);

/* Copies `size` bytes from `src` to `dst` (4-byte aligned): 16-byte groups as words, then the rest
 * byte by byte. */
void lcmem_copy_words(void* dst, const void* src, u32 size);

#endif
