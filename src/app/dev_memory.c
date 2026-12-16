/* Development (ProjectZero --mem-log, mem_log.cpp): the game's heaps and scene as seen from outside, sampled at a present.
 * Only reads the game's state (the heap lists of dol/osalloc.c and the mode globals); called on the game thread
 * between two frames, when no heap operation is in progress. */
#include "dev_memory.h"

#include "dol/osalloc.h"
#include "main/_prolog.h"
#include "main/game_c.h"

/* It walks the cell headers, which the checking build's heap guard (docs/OUT_OF_BOUNDS.md) poisons: not checked. */
#if defined(__clang__) || defined(__GNUC__)
__attribute__((no_sanitize("address")))
#endif
int32_t dev_heap_stats(DevHeapStat* out, int32_t max) {
    s32 n = 0;
    s32 heap;

    for (heap = 0; heap < ALLOC_HEAP_MAX && n < max; heap++) {
        const HeapDesc* hd = heap_get_desc(heap);
        const HeapCell* c;
        DevHeapStat* s;

        if (hd == NULL) {
            continue;
        }
        s = &out[n++];
        s->heap = heap;
        s->size = hd->size;
        s->free_bytes = 0;
        s->free_cells = 0;
        s->largest_free = 0;
        s->used_bytes = 0;
        s->used_cells = 0;
        for (c = hd->free; c != NULL; c = c->next) {
            s->free_bytes += c->size;
            s->free_cells++;
            if (c->size > s->largest_free) {
                s->largest_free = c->size;
            }
        }
        for (c = hd->allocated; c != NULL; c = c->next) {
            s->used_bytes += c->size;
            s->used_cells++;
        }
    }
    return n;
}

int32_t dev_resident_heap(void) { return alloc_get_resident_heap(); }

int32_t dev_game_mode(void) { return g_game_mode; }

int32_t dev_game_submode(void) { return g_game_submode; }

int32_t dev_race_state(void) { return g_game_race_state; }
