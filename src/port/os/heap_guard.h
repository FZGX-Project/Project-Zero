/* heap_guard.h - the heap guard of the checking build (docs/OUT_OF_BOUNDS.md).
 *
 * In a build with the address sanitizer (cmake -DFZGX_SANITIZE=address) the game's heap allocator
 * (src/game/dol/osalloc.c) tells the sanitizer which bytes of its heaps the game may touch: the cell headers and the
 * free cells are poisoned, and so is the tail of every block (from the size the game asked for to the end of its
 * 32-byte-rounded cell). A read or a write there is then reported by the sanitizer, and the guard adds one line that
 * names the heap, the cell, the offset from the block's start and the 8 bytes there:
 *
 *   [heap-guard] frame N pc 0x... READ size 4, heap 2 (innermost), allocated cell 0x... (size 0x6e0, request 0x6c0):
 *   block offset +1728; 8 bytes: e0 06 00 00 00 00 00 00
 *
 * FZGX_DEV_HEAP_GUARD=2 (the default) poisons headers, free cells and tails, 1 only headers and free cells, 0 nothing.
 * The guard keeps the requested sizes in a table of its own, so the heaps' bytes are those of the release build.
 *
 * In every other build the hooks below are empty and this header declares nothing else. */
#ifndef FZGX_PORT_OS_HEAP_GUARD_H
#define FZGX_PORT_OS_HEAP_GUARD_H

#include <stdint.h>

#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define FZGX_HEAP_GUARD 1
#endif
#endif
#if !defined(FZGX_HEAP_GUARD) && defined(__SANITIZE_ADDRESS__)
#define FZGX_HEAP_GUARD 1
#endif

#ifdef FZGX_HEAP_GUARD

#ifdef __cplusplus
extern "C" {
#endif

/* A heap made in [start, end) (both already rounded to the allocator's alignment): the whole range is poisoned (it is
 * one free cell). `free_list` and `allocated_list` point at the heap descriptor's two list heads (HeapCell*: prev,
 * next, size), read only when a report names a cell; `frame` is the game's frame counter for the report lines. */
void heap_guard_create(int32_t heap, void* start, void* end, void* const* free_list, void* const* allocated_list,
                       const int32_t* frame);
/* The heap's slot is given up: its range becomes readable again (it is a block of its parent, or the arena). */
void heap_guard_destroy(int32_t heap);
/* A block was handed out in `cell` (cell_size bytes with the header): the first `request` bytes behind the header
 * become usable (the whole cell but the header with FZGX_DEV_HEAP_GUARD=1). */
void heap_guard_alloc(void* cell, int32_t cell_size, uint32_t request);
/* The block of `cell` was given back: the whole cell is poisoned. */
void heap_guard_free(void* cell, int32_t cell_size);
/* The block of `cell` was resized in place: [cell, cell + old_extent) is poisoned, then the block's new request is
 * made usable inside its new cell of cell_size bytes. */
void heap_guard_resize(void* cell, int32_t old_extent, int32_t cell_size, uint32_t request);

#ifdef __cplusplus
}
#endif

/* The allocator's own functions read and write the headers: they are not checked. */
#define HEAP_GUARD_NO_CHECK __attribute__((no_sanitize("address")))
#define HEAP_GUARD_CREATE(heap, start, end, free_list, allocated_list, frame) \
  heap_guard_create((heap), (start), (end), (void* const*)(free_list), (void* const*)(allocated_list), (frame))
#define HEAP_GUARD_DESTROY(heap) heap_guard_destroy((heap))
#define HEAP_GUARD_ALLOC(cell, cell_size, request) heap_guard_alloc((cell), (cell_size), (request))
#define HEAP_GUARD_FREE(cell, cell_size) heap_guard_free((cell), (cell_size))
#define HEAP_GUARD_RESIZE(cell, old_extent, cell_size, request) \
  heap_guard_resize((cell), (old_extent), (cell_size), (request))

#else

/* Not a checking build: nothing (sizeof keeps the arguments "used" without evaluating them). */
#define HEAP_GUARD_NO_CHECK
#define HEAP_GUARD_CREATE(heap, start, end, free_list, allocated_list, frame) ((void)0)
#define HEAP_GUARD_DESTROY(heap) ((void)0)
#define HEAP_GUARD_ALLOC(cell, cell_size, request) ((void)sizeof((request)))
#define HEAP_GUARD_FREE(cell, cell_size) ((void)0)
#define HEAP_GUARD_RESIZE(cell, old_extent, cell_size, request) ((void)0)

#endif

#endif
