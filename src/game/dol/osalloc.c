/* osalloc.c - the game's heap allocator (main.dol 0x80008E34-0x80009FBC), Amusement Vision's copy of
 * the Dolphin SDK OSAlloc.c; see osalloc.h. */
/* Subsystem document: docs/game/program.md */
/* clang-format off */
#include "game.h"
#include "dol/osalloc.h"
#include "dol/main_data.h"
#include "../../port/os/heap_guard.h" /* (a path from here: the game sources see include/ and src/game only) */
/* clang-format on */

/* port: the checking build (docs/OUT_OF_BOUNDS.md, os/heap_guard.h) tells the address sanitizer which bytes of the
 * heaps the game may touch: the HEAP_GUARD_* hooks below (after a heap is made or given up, a block handed out,
 * given back or resized) and HEAP_GUARD_NO_CHECK on the functions that read and write the cell headers themselves.
 * In every other build they are empty. */

/* Number of allocator contexts. */
#define HEAP_CONTEXT_COUNT 8
/* s_heap_context when no context is selected. */
#define HEAP_CONTEXT_NONE (-1)

/* The whole state of the allocator, as saved and restored by heap_ctx_enter/heap_ctx_leave. */
typedef struct HeapContext {
    /* 0x00 */ s32 curr_heap;
    /* 0x04 */ HeapDesc* heap_array;
    /* 0x08 */ s32 num_heaps;
    /* 0x0C */ void* arena_start;
    /* 0x10 */ void* arena_end;
} HeapContext; /* size = 0x14 */

/* g_main_heap (.sdata) */
s32 g_main_heap = HEAP_NONE;
/* s_heap_array: the heap descriptors (SDK HeapArray), at the start of the arena. */
static HeapDesc* s_heap_array;
/* s_num_heaps: number of entries of s_heap_array (SDK NumHeaps). */
static s32 s_num_heaps;
/* s_arena_start: start of the memory heaps may use (after s_heap_array; SDK ArenaStart). */
static void* s_arena_start;
/* s_arena_end: end of that memory (SDK ArenaEnd). */
static void* s_arena_end;
/* g_heap_create_kind: 0 when the last heap was made by heap_create, 1 by heap_create_sub; read by nothing
 * in this program (a global, like the other write-only state, so it is not an unused static). */
s32 g_heap_create_kind;
/* s_heap_context: the selected context, -1 for none (heap_init_alloc sets -1; nothing selects one). */
static s32 s_heap_context;
/* s_heap_contexts */
static HeapContext s_heap_contexts[HEAP_CONTEXT_COUNT];
/* s_heap_saved_context: the allocator state saved while a context is entered. */
static HeapContext s_heap_saved_context;

static s32 heap_create_in(void* start, void* end);
static void heap_init_contexts(void);
static void heap_ctx_enter(void);
static void heap_ctx_leave(void);

/* `p` rounded up / down to HEAP_ALIGNMENT. */
static void* heap_round_up(void* p) {
    return (void*)(((uintptr_t)p + HEAP_ALIGNMENT - 1) & ~(uintptr_t)(HEAP_ALIGNMENT - 1));
}

/* Rounds a heap pointer down to HEAP_ALIGNMENT (32 bytes); used for the arena end and heap ends. */
static void* heap_round_down(void* p) {
    return (void*)((uintptr_t)p & ~(uintptr_t)(HEAP_ALIGNMENT - 1));
}

/* Removes `cell` from `list`; returns the new list head (SDK DLExtract, inlined in the original). */
HEAP_GUARD_NO_CHECK static HeapCell* heap_list_extract(HeapCell* list, HeapCell* cell) {
    if (cell->next != NULL) {
        cell->next->prev = cell->prev;
    }
    if (cell->prev == NULL) {
        return cell->next;
    }
    cell->prev->next = cell->next;
    return list;
}

/* Inserts `cell` into the address-ordered `list` and merges it with the cells right after and before
 * it; returns the new list head (SDK DLInsert, inlined in the original). */
HEAP_GUARD_NO_CHECK static HeapCell* heap_list_insert(HeapCell* list, HeapCell* cell) {
    HeapCell* prev = NULL;
    HeapCell* next = list;

    while (next != NULL) {
        if (cell <= next) {
            break;
        }
        prev = next;
        next = next->next;
    }
    cell->next = next;
    cell->prev = prev;
    if (next != NULL) {
        next->prev = cell;
        if ((u8*)cell + cell->size == (u8*)next) {
            cell->size += next->size;
            next = next->next;
            cell->next = next;
            if (next != NULL) {
                next->prev = cell;
            }
        }
    }
    if (prev != NULL) {
        prev->next = cell;
        if ((u8*)prev + prev->size == (u8*)cell) {
            prev->size += cell->size;
            prev->next = next;
            if (next != NULL) {
                next->prev = prev;
            }
        }
        return list;
    }
    return cell;
}

/* Puts `cell` in front of `list`; returns the new head (SDK DLAddFront, inlined in the original). */
HEAP_GUARD_NO_CHECK static HeapCell* heap_list_add_front(HeapCell* list, HeapCell* cell) {
    cell->next = list;
    cell->prev = NULL;
    if (list != NULL) {
        list->prev = cell;
    }
    return cell;
}

/* Allocates `size` bytes from `heap` (SDK OSAllocFromHeap). */
/* @orig main 0x80008E34 */
void* heap_alloc(s32 heap, u32 size) {
    return heap_alloc_debug(heap, size, "", 0); /* lbl_801A6414 */
}

/* Frees a block of `heap` (SDK OSFreeToHeap). */
/* @orig main 0x80008E5C */
void heap_free(s32 heap, void* ptr) {
    heap_free_debug(heap, ptr, "", 0); /* lbl_801A6414 */
}

/* Makes `heap` the current heap; returns the previous one (SDK OSSetCurrentHeap). */
/* @orig main 0x80008E84 */
s32 heap_set_current(s32 heap) {
    s32 prev;

    heap_ctx_enter();
    prev = g_main_heap;
    g_main_heap = heap;
    heap_ctx_leave();
    return prev;
}

/* Sets the allocator up in [arena_start, arena_end) with room for `max_heaps` heaps (all unused, no
 * current heap); returns the start of the memory left for the heaps (SDK OSInitAlloc). */
/* @orig main 0x80008EC8 */
HEAP_GUARD_NO_CHECK void* heap_init_alloc(void* arena_start, void* arena_end, s32 max_heaps) {
    u32 array_size = (u32)max_heaps * sizeof(HeapDesc);
    s32 i;

    s_heap_array = (HeapDesc*)arena_start;
    s_num_heaps = max_heaps;
    for (i = 0; i < s_num_heaps; i++) {
        HeapDesc* hd = &s_heap_array[i];

        hd->size = HEAP_SIZE_UNUSED;
        hd->allocated = NULL;
        hd->free = NULL;
    }
    s_arena_end = heap_round_down(arena_end);
    g_main_heap = HEAP_NONE;
    arena_start = heap_round_up((u8*)s_heap_array + array_size);
    s_arena_start = arena_start;
    heap_init_contexts();
    return arena_start;
}

/* Makes a heap of the memory [start, end) (SDK OSCreateHeap); returns its handle, -1 if all heap
 * slots are in use. */
/* @orig main 0x80008F60 */
s32 heap_create(void* start, void* end) {
    g_heap_create_kind = 0;
    return heap_create_in(start, end);
}

/* Same as heap_create (used for the temporary heaps of the main program: bitmap, face and game.c);
 * only records kind 1. */
/* @orig main 0x80008F88 */
s32 heap_create_sub(void* start, void* end) {
    g_heap_create_kind = 1;
    return heap_create_in(start, end);
}

/* Takes the first unused heap slot for [start, end) rounded inwards to HEAP_ALIGNMENT; the whole range
 * becomes one free cell. */
/* @orig main 0x80008FB0 */
HEAP_GUARD_NO_CHECK static s32 heap_create_in(void* start, void* end) {
    HeapDesc* hd;
    s32 heap;

    heap_ctx_enter();
    start = heap_round_up(start);
    end = heap_round_down(end);
    hd = s_heap_array;
    for (heap = 0; heap < s_num_heaps; heap++, hd++) {
        if (hd->size < 0) {
            HeapCell* cell = (HeapCell*)start;

            hd->size = (s32)((u8*)end - (u8*)start);
            cell->prev = NULL;
            cell->next = NULL;
            cell->size = hd->size;
            hd->free = cell;
            hd->allocated = NULL;
            HEAP_GUARD_CREATE(heap, start, end, &hd->free, &hd->allocated, &g_frame_counter);
            heap_ctx_leave();
            return heap;
        }
    }
    heap_ctx_leave();
    return HEAP_NONE;
}

/* Frees the slot of `heap` (its memory is not touched; SDK OSDestroyHeap). */
/* @orig main 0x80009064 */
void heap_destroy(s32 heap) {
    heap_ctx_enter();
    s_heap_array[heap].size = HEAP_SIZE_UNUSED;
    HEAP_GUARD_DESTROY(heap);
    heap_ctx_leave();
}

/* Reports the first inconsistency of `heap` (with the SDK message and line) and returns -1. */
#define HEAP_CHECK(cond, text, line)                                    \
    do {                                                                \
        if (!(cond)) {                                                  \
            OSReport("OSCheckHeap: Failed " text " in %d", (s32)(line)); \
            heap_ctx_leave();                                           \
            return -1;                                                  \
        }                                                               \
    } while (0)

/* Whether `cell` lies in the allocator's memory (SDK InRange). */
static BOOL heap_in_arena(const HeapCell* cell) {
    return (const u8*)s_arena_start <= (const u8*)cell && (const u8*)cell < (const u8*)s_arena_end;
}

/* Checks the lists of `heap`; returns its free bytes (without cell headers), -1 after reporting the
 * first broken rule (SDK OSCheckHeap; this version totals the allocated and free cells separately). */
/* @orig main 0x800090A4 */
HEAP_GUARD_NO_CHECK s32 heap_check(s32 heap) {
    HeapDesc* hd;
    HeapCell* cell;
    s32 atotal = 0;
    s32 ftotal = 0;
    s32 free_bytes = 0;

    heap_ctx_enter();
    HEAP_CHECK(s_heap_array != NULL, "HeapArray", 848);
    HEAP_CHECK(0 <= heap && heap < s_num_heaps, "0 <= heap && heap < NumHeaps", 849);
    hd = &s_heap_array[heap];
    HEAP_CHECK(0 <= hd->size, "0 <= hd->size", 852);
    HEAP_CHECK(hd->allocated == NULL || hd->allocated->prev == NULL,
               "hd->allocated == NULL || hd->allocated->prev == NULL", 854);
    for (cell = hd->allocated; cell != NULL; cell = cell->next) {
        HEAP_CHECK(heap_in_arena(cell), "InRange(cell, ArenaStart, ArenaEnd)", 857);
        HEAP_CHECK(((uintptr_t)cell & (HEAP_ALIGNMENT - 1)) == 0, "OFFSET(cell, ALIGNMENT) == 0", 858);
        HEAP_CHECK(cell->next == NULL || cell->next->prev == cell, "cell->next == NULL || cell->next->prev == cell",
                   859);
        HEAP_CHECK(HEAP_MIN_OBJ_SIZE <= (u32)cell->size, "MINOBJSIZE <= cell->size", 860);
        HEAP_CHECK((cell->size & (HEAP_ALIGNMENT - 1)) == 0, "OFFSET(cell->size, ALIGNMENT) == 0", 861);
        atotal += cell->size;
        HEAP_CHECK(0 < atotal && atotal <= hd->size, "0 < atotal && atotal <= hd->size", 864);
    }
    HEAP_CHECK(hd->free == NULL || hd->free->prev == NULL, "hd->free == NULL || hd->free->prev == NULL", 872);
    for (cell = hd->free; cell != NULL; cell = cell->next) {
        HEAP_CHECK(heap_in_arena(cell), "InRange(cell, ArenaStart, ArenaEnd)", 875);
        HEAP_CHECK(((uintptr_t)cell & (HEAP_ALIGNMENT - 1)) == 0, "OFFSET(cell, ALIGNMENT) == 0", 876);
        HEAP_CHECK(cell->next == NULL || cell->next->prev == cell, "cell->next == NULL || cell->next->prev == cell",
                   877);
        HEAP_CHECK(HEAP_MIN_OBJ_SIZE <= (u32)cell->size, "MINOBJSIZE <= cell->size", 878);
        HEAP_CHECK((cell->size & (HEAP_ALIGNMENT - 1)) == 0, "OFFSET(cell->size, ALIGNMENT) == 0", 879);
        HEAP_CHECK(cell->next == NULL || (u8*)cell + cell->size < (u8*)cell->next,
                   "cell->next == NULL || (char*) cell + cell->size < (char*) cell->next", 880);
        ftotal += cell->size;
        free_bytes += cell->size - HEAP_HEADER_SIZE;
        HEAP_CHECK(0 < ftotal && ftotal <= hd->size, "0 < ftotal && ftotal <= hd->size", 884);
    }
    HEAP_CHECK(atotal + ftotal == hd->size, "total == hd->size", 892);
    heap_ctx_leave();
    return free_bytes;
}

/* Clears all contexts and selects none. */
/* @orig main 0x80009468 */
static void heap_init_contexts(void) {
    s32 i;

    for (i = 0; i < HEAP_CONTEXT_COUNT; i++) {
        s_heap_contexts[i].curr_heap = HEAP_NONE;
        s_heap_contexts[i].heap_array = NULL;
        s_heap_contexts[i].num_heaps = 0;
        s_heap_contexts[i].arena_start = NULL;
        s_heap_contexts[i].arena_end = NULL;
    }
    s_heap_context = HEAP_CONTEXT_NONE;
}

/* With a context selected: saves the allocator state and loads the context's. Every public function
 * (except heap_init_alloc and the two size getters) runs between heap_ctx_enter and heap_ctx_leave. */
/* @orig main 0x8000951C */
static void heap_ctx_enter(void) {
    HeapContext* ctx;

    if (s_heap_context == HEAP_CONTEXT_NONE) {
        return;
    }
    ctx = &s_heap_contexts[s_heap_context];
    s_heap_saved_context.curr_heap = g_main_heap;
    s_heap_saved_context.heap_array = s_heap_array;
    s_heap_saved_context.num_heaps = s_num_heaps;
    s_heap_saved_context.arena_start = s_arena_start;
    s_heap_saved_context.arena_end = s_arena_end;
    g_main_heap = ctx->curr_heap;
    s_heap_array = ctx->heap_array;
    s_num_heaps = ctx->num_heaps;
    s_arena_start = ctx->arena_start;
    s_arena_end = ctx->arena_end;
}

/* With a context selected: stores the allocator state back into the context and restores the saved
 * one. */
/* @orig main 0x800095A4 */
static void heap_ctx_leave(void) {
    HeapContext* ctx;

    if (s_heap_context == HEAP_CONTEXT_NONE) {
        return;
    }
    ctx = &s_heap_contexts[s_heap_context];
    ctx->curr_heap = g_main_heap;
    ctx->heap_array = s_heap_array;
    ctx->num_heaps = s_num_heaps;
    ctx->arena_start = s_arena_start;
    ctx->arena_end = s_arena_end;
    g_main_heap = s_heap_saved_context.curr_heap;
    s_heap_array = s_heap_saved_context.heap_array;
    s_num_heaps = s_heap_saved_context.num_heaps;
    s_arena_start = s_heap_saved_context.arena_start;
    s_arena_end = s_heap_saved_context.arena_end;
}

/* The descriptor of `heap`, NULL if the handle is out of range or the heap is not in use. */
/* @orig main 0x8000961C */
HeapDesc* heap_get_desc(s32 heap) {
    HeapDesc* hd;

    heap_ctx_enter();
    if (heap < 0 || heap >= s_num_heaps) {
        heap_ctx_leave();
        return NULL;
    }
    hd = &s_heap_array[heap];
    if (hd->size < 0) {
        heap_ctx_leave();
        return NULL;
    }
    heap_ctx_leave();
    return hd;
}

/* Allocates `size` bytes from `heap`: first fit in the free list; the rest of the cell becomes a free
 * cell when it is at least HEAP_MIN_OBJ_SIZE. Returns NULL when no cell is big enough. `file` and
 * `line` (the caller's source position) are not used. */
/* @orig main 0x80009830 */
HEAP_GUARD_NO_CHECK void* heap_alloc_debug(s32 heap, u32 size, const char* file, s32 line) {
    HeapDesc* hd;
    HeapCell* cell;
    s32 leftover;
    const u32 request = size; /* the heap guard's */

    (void)file;
    (void)line;
    heap_ctx_enter();
    hd = &s_heap_array[heap];
    size = (size + HEAP_HEADER_SIZE + HEAP_ALIGNMENT - 1) & ~(u32)(HEAP_ALIGNMENT - 1);
    for (cell = hd->free; cell != NULL; cell = cell->next) {
        if ((s32)size <= cell->size) {
            break;
        }
    }
    if (cell == NULL) {
        heap_ctx_leave();
        return NULL;
    }
    leftover = cell->size - (s32)size;
    if ((u32)leftover < HEAP_MIN_OBJ_SIZE) {
        hd->free = heap_list_extract(hd->free, cell);
    } else {
        HeapCell* rest;

        cell->size = (s32)size;
        rest = (HeapCell*)((u8*)cell + size);
        rest->size = leftover;
        rest->prev = cell->prev;
        rest->next = cell->next;
        if (rest->next != NULL) {
            rest->next->prev = rest;
        }
        if (rest->prev != NULL) {
            rest->prev->next = rest;
        } else {
            hd->free = rest;
        }
    }
    hd->allocated = heap_list_add_front(hd->allocated, cell);
    HEAP_GUARD_ALLOC(cell, cell->size, request);
    heap_ctx_leave();
    return (u8*)cell + HEAP_HEADER_SIZE;
}

/* Returns the block `ptr` to the free list of `heap` (merged with free neighbours). `file` and `line`
 * are not used. */
/* @orig main 0x80009AA8 */
HEAP_GUARD_NO_CHECK void heap_free_debug(s32 heap, void* ptr, const char* file, s32 line) {
    HeapCell* cell;
    HeapDesc* hd;

    (void)file;
    (void)line;
    heap_ctx_enter();
    cell = (HeapCell*)((u8*)ptr - HEAP_HEADER_SIZE);
    HEAP_GUARD_FREE(cell, cell->size);
    hd = &s_heap_array[heap];
    hd->allocated = heap_list_extract(hd->allocated, cell);
    hd->free = heap_list_insert(hd->free, cell);
    heap_ctx_leave();
}

/* heap_resize_debug without a source position. */
/* @orig main 0x80009CAC */
s32 heap_resize(void* ptr, u32 size) {
    return heap_resize_debug(ptr, size, "", 0); /* lbl_801A6414 */
}

/* Resizes the block `ptr` of the current heap in place to `size` bytes (shrinks it, or grows it into
 * a free cell right after it); returns the change of its cell size in bytes, 0 when it is left alone
 * (no free cell follows and it would shrink by less than HEAP_MIN_OBJ_SIZE). Used by the module loader
 * (main.rel relocation.c) to make room for a module's .bss behind its image. `file` and `line` are not
 * used. */
/* @orig main 0x80009CD4 */
HEAP_GUARD_NO_CHECK s32 heap_resize_debug(void* ptr, u32 size, const char* file, s32 line) {
    s32 heap = g_main_heap; /* read before the context switch */
    HeapDesc* hd;
    HeapCell* cell;
    HeapCell* next;
    HeapCell* rest;
    s32 old_size;
    s32 merged_size;
    u32 new_size;
    s32 delta;

    (void)file;
    (void)line;
    heap_ctx_enter();
    cell = (HeapCell*)((u8*)ptr - HEAP_HEADER_SIZE);
    old_size = cell->size;
    hd = &s_heap_array[heap];
    for (next = hd->free; next != NULL; next = next->next) {
        if (next == (HeapCell*)((u8*)cell + old_size)) {
            break;
        }
    }
    if (next == NULL && (u32)old_size <= size + HEAP_MIN_OBJ_SIZE) {
        /* the original returns here without heap_ctx_leave() */
        HEAP_GUARD_RESIZE(cell, old_size, old_size, size);
        return 0;
    }
    /* free the block (merging it with the free cell after it), then split the allocation off again */
    hd->allocated = heap_list_extract(hd->allocated, cell);
    hd->free = heap_list_insert(hd->free, cell);
    new_size = (size + HEAP_HEADER_SIZE + HEAP_ALIGNMENT - 1) & ~(u32)(HEAP_ALIGNMENT - 1);
    rest = (HeapCell*)((u8*)cell + new_size);
    delta = old_size - (s32)new_size;
    merged_size = cell->size;
    cell->size = (s32)new_size;
    rest->size = merged_size - (s32)new_size;
    rest->prev = cell->prev;
    rest->next = cell->next;
    if (rest->next != NULL) {
        rest->next->prev = rest;
    }
    if (rest->prev != NULL) {
        rest->prev->next = rest;
    } else {
        hd->free = rest;
    }
    hd->allocated = heap_list_add_front(hd->allocated, cell);
    HEAP_GUARD_RESIZE(cell, merged_size, (s32)new_size, size);
    heap_ctx_leave();
    return -delta;
}

/* Size of `heap` in bytes, -1 if unused. */
/* @orig main 0x80009FA4 */
HEAP_GUARD_NO_CHECK s32 heap_get_size(s32 heap) {
    return s_heap_array[heap].size;
}

/* Size of the cell of the block `ptr`, including its header. */
/* @orig main 0x80009FB4 */
HEAP_GUARD_NO_CHECK s32 heap_get_block_size(const void* ptr) {
    return ((const HeapCell*)((const u8*)ptr - HEAP_HEADER_SIZE))->size;
}
