/* The heap guard of the checking build (src/port/os/heap_guard.h, docs/OUT_OF_BOUNDS.md; ctest
 * sanitizer_heap_selftest, only in a build with -DFZGX_SANITIZE=address): the game's allocator (src/game/dol/osalloc.c,
 * compiled into this program) in an arena of its own, three blocks, the middle one given back, then four reads:
 * inside a block's request (nothing to report), 4 bytes past the request of the first block (its tail), in the freed
 * block, and in the third block's cell header. tests/port/check_heap_guard.cmake runs this program and counts the
 * sanitizer's reports and the guard's lines. */
#include <stdio.h>
#include <stdlib.h>

#include "dol/osalloc.h"
#include "game.h"

/* dol/main_data.h: the frame counter the guard's lines name (the game's is not linked into this program) */
s32 g_frame_counter = 77;

#define ARENA_SIZE (1 << 20)

/* each read in a function of its own: the sanitizer reports a code address once */
__attribute__((noinline)) static int read_inside(const volatile u8* p) { return p[99]; }
__attribute__((noinline)) static int read_tail(const volatile u8* p) { return p[104]; }
__attribute__((noinline)) static int read_freed(const volatile u8* p) { return p[8]; }
__attribute__((noinline)) static int read_header(const volatile u8* p) { return p[-16]; }

int main(void) {
  u8* arena = calloc(ARENA_SIZE, 1);
  void* heaps_start;
  s32 heap;
  u8* a;
  u8* b;
  u8* c;
  int sum = 0;

  if (arena == NULL) {
    return 1;
  }
  heaps_start = heap_init_alloc(arena, arena + ARENA_SIZE, 4);
  heap = heap_create(heaps_start, arena + ARENA_SIZE);
  a = heap_alloc(heap, 100); /* request 0x64, cell 0xA0 */
  b = heap_alloc(heap, 64);
  c = heap_alloc(heap, 64); /* cell 0x60: its header's size word reads 60 00 00 00 */
  if (heap < 0 || a == NULL || b == NULL || c == NULL) {
    printf("heap guard self-test: the allocator failed\n");
    return 1;
  }
  heap_free(heap, b);
  sum += read_inside(a);
  sum += read_tail(a);
  sum += read_freed(b);
  sum += read_header(c);
  printf("heap guard self-test: reads done (%d)\n", sum);
  return 0;
}
