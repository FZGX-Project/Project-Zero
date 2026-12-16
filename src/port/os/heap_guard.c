/* heap_guard.c - the heap guard of the checking build (see heap_guard.h, docs/OUT_OF_BOUNDS.md). Compiled to nothing
 * unless the address sanitizer is on. */
#include "heap_guard.h"

#ifdef FZGX_HEAP_GUARD

#include <sanitizer/asan_interface.h>
#include <sanitizer/common_interface_defs.h>
#include <stdio.h>
#include <stdlib.h>

/* dol/osalloc.h: HEAP_HEADER_SIZE and the cell header (two native pointers and the cell's size, padded to 32 bytes). */
#define GUARD_HEADER_SIZE 32
typedef struct GuardCell {
  struct GuardCell* prev;
  struct GuardCell* next;
  int32_t size;
} GuardCell;

/* The heaps the allocator made, by handle (the game uses a handful; more are not watched). */
#define GUARD_HEAP_MAX 64
typedef struct GuardHeap {
  uint8_t* lo;
  uint8_t* hi;
  void* const* free_list;
  void* const* allocated_list;
} GuardHeap;
static GuardHeap s_guard_heaps[GUARD_HEAP_MAX];
static const int32_t* s_guard_frame;

/* FZGX_DEV_HEAP_GUARD: 2 (default) headers, free cells and tails; 1 headers and free cells; 0 off. */
static int guard_mode(void) {
  static int mode = -1;

  if (mode < 0) {
    const char* value = getenv("FZGX_DEV_HEAP_GUARD");
    mode = (value != NULL && *value != '\0') ? atoi(value) : 2;
  }
  return mode;
}

/* The request of every allocated cell, by the cell's address (open addressing, linear probing; a cell leaves it when
 * it is freed). When it is three quarters full, new cells are not noted: their reports say "request unknown". */
#define GUARD_TABLE_SIZE (1u << 16)
static uintptr_t s_guard_keys[GUARD_TABLE_SIZE];
static uint32_t s_guard_requests[GUARD_TABLE_SIZE];
static uint32_t s_guard_count;

static uint32_t guard_home(uintptr_t key) {
  return (uint32_t)(((uint64_t)(key >> 5) * 0x9E3779B97F4A7C15ull) >> (64 - 16));
}

/* The slot of `key`, or the empty slot where it would go. */
static uint32_t guard_slot(uintptr_t key) {
  uint32_t i = guard_home(key);

  while (s_guard_keys[i] != 0 && s_guard_keys[i] != key) {
    i = (i + 1) & (GUARD_TABLE_SIZE - 1);
  }
  return i;
}

static void guard_note(const void* cell, uint32_t request) {
  uint32_t i = guard_slot((uintptr_t)cell);

  if (s_guard_keys[i] == 0) {
    if (s_guard_count >= GUARD_TABLE_SIZE / 4 * 3) {
      return;
    }
    s_guard_keys[i] = (uintptr_t)cell;
    s_guard_count++;
  }
  s_guard_requests[i] = request;
}

static void guard_forget(const void* cell) {
  uint32_t i = guard_slot((uintptr_t)cell);
  uint32_t j = i;

  if (s_guard_keys[i] == 0) {
    return;
  }
  s_guard_keys[i] = 0;
  s_guard_count--;
  /* move the entries behind it that belong in front of the hole (deletion with linear probing) */
  for (;;) {
    uint32_t home;

    j = (j + 1) & (GUARD_TABLE_SIZE - 1);
    if (s_guard_keys[j] == 0) {
      return;
    }
    home = guard_home(s_guard_keys[j]);
    if (((j - home) & (GUARD_TABLE_SIZE - 1)) >= ((j - i) & (GUARD_TABLE_SIZE - 1))) {
      s_guard_keys[i] = s_guard_keys[j];
      s_guard_requests[i] = s_guard_requests[j];
      s_guard_keys[j] = 0;
      i = j;
    }
  }
}

static void guard_poison(const void* p, size_t n) {
  if (n > 0) {
    ASAN_POISON_MEMORY_REGION(p, n);
  }
}

static void guard_unpoison(const void* p, size_t n) {
  if (n > 0) {
    ASAN_UNPOISON_MEMORY_REGION(p, n);
  }
}

/* The usable bytes of a block of `request` bytes in a cell of cell_size bytes. */
static size_t guard_usable(uint32_t request, int32_t cell_size) {
  size_t room = cell_size > GUARD_HEADER_SIZE ? (size_t)(cell_size - GUARD_HEADER_SIZE) : 0;

  if (guard_mode() >= 2 && (size_t)request < room) {
    return (size_t)request;
  }
  return room;
}

/* The sanitizer's report callback (after its own report): which heap cell holds the address, where it lies from the
 * block's start, and the 8 bytes there (the port's value). The lists are read with a step limit and range checks: a
 * write past a block may have broken a header. */
HEAP_GUARD_NO_CHECK static void guard_report(const char* text) {
  const uint8_t* addr = (const uint8_t*)__asan_get_report_address();
  int best = -1;
  int h;
  int l;
  char line[400];

  (void)text;
  for (h = 0; h < GUARD_HEAP_MAX; h++) {
    const GuardHeap* g = &s_guard_heaps[h];

    if (g->lo == NULL || addr < g->lo || addr >= g->hi) {
      continue;
    }
    if (best < 0 || g->hi - g->lo < s_guard_heaps[best].hi - s_guard_heaps[best].lo) {
      best = h; /* a heap made inside a block of another one (heap_create_sub) is the inner one */
    }
  }
  if (best < 0) {
    return; /* not a heap address: the sanitizer's report says what it is */
  }
  for (l = 0; l < 2; l++) {
    const GuardHeap* g = &s_guard_heaps[best];
    const GuardCell* c = (const GuardCell*)*(l == 0 ? g->allocated_list : g->free_list);
    long steps = 0;

    for (; c != NULL && steps < (1L << 22); c = c->next, steps++) {
      const uint8_t* start = (const uint8_t*)c;
      uint32_t slot;
      uint32_t request;
      long offset;
      char bytes[3 * 8 + 1];
      int n;
      int k;

      if (start < g->lo || start + GUARD_HEADER_SIZE > g->hi || c->size < GUARD_HEADER_SIZE ||
          c->size > g->hi - start) {
        break;
      }
      if (addr < start || addr >= start + c->size) {
        continue;
      }
      slot = guard_slot((uintptr_t)c);
      request = s_guard_keys[slot] == (uintptr_t)c ? s_guard_requests[slot] : UINT32_MAX;
      offset = (long)(addr - (start + GUARD_HEADER_SIZE));
      n = (int)(g->hi - addr < 8 ? g->hi - addr : 8);
      bytes[0] = '\0';
      for (k = 0; k < n; k++) {
        snprintf(bytes + 3 * k, sizeof(bytes) - 3 * (size_t)k, "%02x ", addr[k]);
      }
      if (n > 0) {
        bytes[3 * n - 1] = '\0';  // no space after the last byte
      }
      if (l == 0 && request != UINT32_MAX) {
        snprintf(line, sizeof(line),
                 "[heap-guard] frame %d pc 0x%llx %s size %d, heap %d (innermost), allocated cell 0x%llx (size 0x%x, "
                 "request 0x%x): block offset %+ld%s; 8 bytes: %s",
                 s_guard_frame != NULL ? (int)*s_guard_frame : -1,
                 (unsigned long long)(uintptr_t)__asan_get_report_pc(),
                 __asan_get_report_access_type() ? "WRITE" : "READ", (int)__asan_get_report_access_size(), best,
                 (unsigned long long)(uintptr_t)c, (unsigned)c->size, (unsigned)request, offset,
                 offset < 0 ? " (the cell header)" : "", bytes);
      } else {
        snprintf(line, sizeof(line),
                 "[heap-guard] frame %d pc 0x%llx %s size %d, heap %d (innermost), %s cell 0x%llx (size 0x%x%s): "
                 "block offset %+ld%s; 8 bytes: %s",
                 s_guard_frame != NULL ? (int)*s_guard_frame : -1,
                 (unsigned long long)(uintptr_t)__asan_get_report_pc(),
                 __asan_get_report_access_type() ? "WRITE" : "READ", (int)__asan_get_report_access_size(), best,
                 l == 0 ? "allocated" : "FREE", (unsigned long long)(uintptr_t)c, (unsigned)c->size,
                 l == 0 ? ", request unknown" : "", offset, offset < 0 ? " (the cell header)" : "", bytes);
      }
      __sanitizer_report_error_summary(line);
      return;
    }
  }
  snprintf(line, sizeof(line), "[heap-guard] frame %d pc 0x%llx %s size %d, heap %d (innermost): no cell holds 0x%llx",
           s_guard_frame != NULL ? (int)*s_guard_frame : -1, (unsigned long long)(uintptr_t)__asan_get_report_pc(),
           __asan_get_report_access_type() ? "WRITE" : "READ", (int)__asan_get_report_access_size(), best,
           (unsigned long long)(uintptr_t)addr);
  __sanitizer_report_error_summary(line);
}

void heap_guard_create(int32_t heap, void* start, void* end, void* const* free_list, void* const* allocated_list,
                       const int32_t* frame) {
  static int s_callback_set;

  if (guard_mode() <= 0) {
    return;
  }
  if (!s_callback_set) {
    s_callback_set = 1;
    __asan_set_error_report_callback(guard_report);
  }
  s_guard_frame = frame;
  guard_poison(start, (size_t)((uint8_t*)end - (uint8_t*)start));
  if (heap >= 0 && heap < GUARD_HEAP_MAX) {
    s_guard_heaps[heap].lo = (uint8_t*)start;
    s_guard_heaps[heap].hi = (uint8_t*)end;
    s_guard_heaps[heap].free_list = free_list;
    s_guard_heaps[heap].allocated_list = allocated_list;
  }
}

void heap_guard_destroy(int32_t heap) {
  if (guard_mode() <= 0 || heap < 0 || heap >= GUARD_HEAP_MAX || s_guard_heaps[heap].lo == NULL) {
    return;
  }
  guard_unpoison(s_guard_heaps[heap].lo, (size_t)(s_guard_heaps[heap].hi - s_guard_heaps[heap].lo));
  s_guard_heaps[heap].lo = NULL;
  s_guard_heaps[heap].hi = NULL;
}

void heap_guard_alloc(void* cell, int32_t cell_size, uint32_t request) {
  if (guard_mode() <= 0) {
    return;
  }
  guard_unpoison((uint8_t*)cell + GUARD_HEADER_SIZE, guard_usable(request, cell_size));
  guard_note(cell, request);
}

void heap_guard_free(void* cell, int32_t cell_size) {
  if (guard_mode() <= 0) {
    return;
  }
  guard_poison(cell, cell_size > 0 ? (size_t)cell_size : 0);
  guard_forget(cell);
}

void heap_guard_resize(void* cell, int32_t old_extent, int32_t cell_size, uint32_t request) {
  if (guard_mode() <= 0) {
    return;
  }
  guard_poison(cell, old_extent > 0 ? (size_t)old_extent : 0);
  guard_unpoison((uint8_t*)cell + GUARD_HEADER_SIZE, guard_usable(request, cell_size));
  guard_note(cell, request);
}

#endif
