/* osalloc.h - the game's heap allocator (main.dol): Amusement Vision's copy of the Dolphin SDK OSAlloc.c
 * (its OSCheckHeap messages are the SDK ones), extended with file/line arguments on allocation and
 * free (unused) and with heap "contexts" that can swap the whole allocator state (never selected in
 * this program).
 *
 * Heaps live in the arena given to heap_init_alloc: every heap is a range of memory split into cells,
 * each with a 32-byte header; free cells are kept in address order and merged with their neighbours.
 *
 * port: the arena is an ordinary host allocation (OSGetArenaLo/Hi); the cell header is still 32 bytes
 * (it holds two native pointers and the size), so every block stays 32-byte aligned.
 * Declares the heap records (HeapCell, HeapDesc) and the allocator's functions; used by every file that allocates (and
 * the port's src/app/dev_memory.c). The arena natively: docs/ARCHITECTURE.md "Memory and pointers". */
/* Subsystem document: docs/game/program.md */
#ifndef FZGX_DOL_OSALLOC_H
#define FZGX_DOL_OSALLOC_H

#define UNIT_main_osalloc

#include "game.h"

/* Bytes of the header in front of every block. */
#define HEAP_HEADER_SIZE 32
/* Blocks and their sizes are aligned to this. */
#define HEAP_ALIGNMENT 32
/* Smallest cell (header + 32 bytes); smaller rests are not split off. */
#define HEAP_MIN_OBJ_SIZE (HEAP_HEADER_SIZE + HEAP_ALIGNMENT)

/* A heap handle that names no heap: g_main_heap before a heap is made current, heap_create when every slot is in
 * use. */
#define HEAP_NONE (-1)
/* HeapDesc.size of a slot that holds no heap (heap_init_alloc, heap_destroy). */
#define HEAP_SIZE_UNUSED (-1)

/* Header of a block of a heap (in front of the memory handed out). */
typedef struct HeapCell {
    /* 0x00 */ struct HeapCell* prev;
    /* 0x04 */ struct HeapCell* next;
    /* 0x08 */ s32 size; /* bytes of the cell including this header */
} HeapCell;               /* console size = 0xC, padded to HEAP_HEADER_SIZE in memory */

/* One heap. */
typedef struct HeapDesc {
    /* 0x00 */ s32 size;            /* bytes of the heap, HEAP_SIZE_UNUSED if this slot is unused */
    /* 0x04 */ HeapCell* free;      /* free cells in address order */
    /* 0x08 */ HeapCell* allocated; /* allocated cells, most recent first */
} HeapDesc;                         /* size = 0xC */

/* g_main_heap (.sdata, initial value -1): the current heap (SDK __OSCurrHeap), the heap
 * heap_alloc/heap_free and the main program use by default (main.rel alloc_malloc / alloc_free).
 * Also declared in dol/main_data.h with the other globals that main.rel's main loop shares. */
extern s32 g_main_heap;

/* g_heap_create_kind (.sbss): 0 when the last heap was made by heap_create, 1 by heap_create_sub;
 * nothing in this program reads it. */
extern s32 g_heap_create_kind;

void* heap_alloc(s32 heap, u32 size);
void heap_free(s32 heap, void* ptr);
s32 heap_set_current(s32 heap);
void* heap_init_alloc(void* arena_start, void* arena_end, s32 max_heaps);
s32 heap_create(void* start, void* end);
s32 heap_create_sub(void* start, void* end);
void heap_destroy(s32 heap);
s32 heap_check(s32 heap);
HeapDesc* heap_get_desc(s32 heap);
void* heap_alloc_debug(s32 heap, u32 size, const char* file, s32 line);
void heap_free_debug(s32 heap, void* ptr, const char* file, s32 line);
s32 heap_resize(void* ptr, u32 size);
s32 heap_resize_debug(void* ptr, u32 size, const char* file, s32 line);
s32 heap_get_size(s32 heap);
s32 heap_get_block_size(const void* ptr);

#endif
