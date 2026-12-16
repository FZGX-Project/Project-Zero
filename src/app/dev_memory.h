/* Development (ProjectZero --mem-log): read-only views of the game's heaps and scene (dev_memory.c). */
#ifndef FZGX_APP_DEV_MEMORY_H
#define FZGX_APP_DEV_MEMORY_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct DevHeapStat {
    int32_t heap;       /* heap handle (dol/osalloc.h) */
    int32_t size;       /* bytes of the heap */
    int32_t free_bytes; /* free cells, headers included */
    int32_t free_cells;
    int32_t largest_free; /* the biggest block an allocation can get (plus its header) */
    int32_t used_bytes;   /* allocated cells, headers included */
    int32_t used_cells;
} DevHeapStat;

/* Fills up to `max` entries, one per heap in use (main.rel ALLOC_HEAP_MAX slots); returns how many. */
int32_t dev_heap_stats(DevHeapStat* out, int32_t max);
/* The resident heap (main.rel alloc_get_resident_heap): lives for the whole session; the other heaps are made anew
 * for every scene. */
int32_t dev_resident_heap(void);
/* g_game_mode / g_game_submode (main.rel _prolog.h) and game.c's race state (g_game_race_state, SMD_GAME_*). */
int32_t dev_game_mode(void);
int32_t dev_game_submode(void);
int32_t dev_race_state(void);

#ifdef __cplusplus
}
#endif

#endif
