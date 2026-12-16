/* Fresh data of the menu modules (src/game/dol/modules.c, module_sections.h): on the console a module is read from
 * the disc on every load, so its .data has its initial values again and its .bss is zeroed. test_module_data_title.c
 * is compiled as part of the title module's data; its statics are changed, then modules_fresh_data (what the module
 * loader calls before the module's _prolog) must give them back their initial values and leave everything outside
 * the module alone. Exits with 77 (skipped) in a build without FZGX_MODULE_SECTIONS. No game data needed. */
#include "test_module_data.h"

#include <stdio.h>
#include <string.h>

#include "dol/modules.h"
#include "game.h"

static int s_failures = 0;

#define CHECK(cond)                                          \
  do {                                                       \
    if (!(cond)) {                                           \
      printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      s_failures++;                                          \
    }                                                        \
  } while (0)

/* statics of this file: not part of any module */
static s32 s_outside = 7;
static s32 s_outside_zero;

static const char* const s_module_files[] = {
    "fze.title.rel",      "fze.sel.rel",     "fze.option.rel",  "fze.customize.rel",
    "fze.car_colchg.rel", "fze.movie.rel",   "fze.story.rel",   "fze.replay.rel",
    "fze.pilotpoint.rel", "fze.winning.rel", "fze.profile.rel", "fze.interview.rel",
};
#define MODULE_NUM ((int)(sizeof(s_module_files) / sizeof(s_module_files[0])))

static int inside(const void* p, const u8* begin, const u8* end) { return (const u8*)p >= begin && (const u8*)p < end; }

static void check_initial(const char* when) {
  TestModuleState state;

  test_module_get(&state);
  printf("%s: counter %d scale %g name %s pointer %p table[5] %d value 0x%X local %d local_zero %d\n", when,
         (int)state.counter, (double)state.scale, state.name, (void*)state.pointer, (int)state.table_5,
         (unsigned)state.value, (int)state.local, (int)state.local_zero);
  CHECK(state.counter == 5);
  CHECK(state.scale == 1.5f);
  CHECK(strcmp(state.name, "title") == 0);
  CHECK(state.pointer == NULL);
  CHECK(state.table_5 == 0);
  CHECK(state.value == 0x12345678);
  CHECK(state.local == 100);
  CHECK(state.local_zero == 0);
}

int main(void) {
  static u8 other_before[0x1000];
  const GameModule* title = modules_find("fze.title.rel");
  const GameModule* sel = modules_find("fze.sel.rel");
  GameModuleRange range;
  GameModuleRange sel_range;
  GameModuleRange ranges[MODULE_NUM];
  TestModuleAddresses addresses;
  TestModuleState state;
  size_t other_size;
  int i;
  int j;

#if !defined(FZGX_MODULE_SECTIONS)
  printf("built without FZGX_MODULE_SECTIONS: skipped\n");
  return 77;
#endif
  CHECK(title != NULL && sel != NULL);
  if (title == NULL || sel == NULL) {
    return 1;
  }

  /* every module's range: data before its end, the ranges of two modules do not overlap */
  for (i = 0; i < MODULE_NUM; i++) {
    const GameModule* module = modules_find(s_module_files[i]);

    CHECK(module != NULL);
    modules_get_range(module, &ranges[i]);
    printf("%-20s .data %6u bytes, .bss %7u bytes\n", s_module_files[i],
           (unsigned)(ranges[i].data_end - ranges[i].data), (unsigned)(ranges[i].bss_end - ranges[i].bss));
    CHECK(ranges[i].data != NULL && ranges[i].data_end >= ranges[i].data);
    CHECK(ranges[i].bss != NULL && ranges[i].bss_end >= ranges[i].bss);
    for (j = 0; j < i; j++) {
      CHECK(ranges[i].data_end <= ranges[j].data || ranges[i].data >= ranges[j].data_end);
      CHECK(ranges[i].bss_end <= ranges[j].bss || ranges[i].bss >= ranges[j].bss_end);
      CHECK(ranges[i].data_end <= ranges[j].bss || ranges[i].data >= ranges[j].bss_end);
      CHECK(ranges[i].bss_end <= ranges[j].data || ranges[i].bss >= ranges[j].data_end);
    }
  }

  /* the statics of the test's title file lie in the title module's sections, those of this file in none */
  modules_get_range(title, &range);
  test_module_addresses(&addresses);
  for (i = 0; i < (int)(sizeof(addresses.data) / sizeof(addresses.data[0])); i++) {
    CHECK(inside(addresses.data[i], range.data, range.data_end));
  }
  for (i = 0; i < (int)(sizeof(addresses.bss) / sizeof(addresses.bss[0])); i++) {
    CHECK(inside(addresses.bss[i], range.bss, range.bss_end));
  }
  for (i = 0; i < MODULE_NUM; i++) {
    CHECK(!inside(&s_outside, ranges[i].data, ranges[i].data_end));
    CHECK(!inside(&s_outside_zero, ranges[i].bss, ranges[i].bss_end));
  }

  /* first load: the initial values */
  modules_fresh_data(title);
  check_initial("first load");

  /* the module runs and changes its statics; so does the rest of the program */
  test_module_change();
  test_module_change();
  s_outside = 8;
  s_outside_zero = 9;
  test_module_get(&state);
  CHECK(state.counter == 25 && state.scale == 6.0f && strcmp(state.name, "changed") == 0 && state.pointer != NULL &&
        state.table_5 == -7 && state.value == 1 && state.local == 102 && state.local_zero == 99);
  modules_get_range(sel, &sel_range);
  other_size = (size_t)(sel_range.data_end - sel_range.data);
  if (other_size > sizeof(other_before)) {
    other_size = sizeof(other_before);
  }
  memcpy(other_before, sel_range.data, other_size);

  /* the next load of the module: fresh data again, nothing else touched */
  modules_fresh_data(title);
  check_initial("second load");
  CHECK(s_outside == 8 && s_outside_zero == 9);
  CHECK(memcmp(other_before, sel_range.data, other_size) == 0);

  /* and again (the copy of the initial values is not used up) */
  test_module_change();
  modules_fresh_data(title);
  check_initial("third load");

  /* a module the port replaced (no statics) and an unknown module */
  modules_fresh_data(modules_find("fze.movie_module.rel"));
  modules_fresh_data(NULL);

  if (s_failures != 0) {
    printf("%d failure(s)\n", s_failures);
    return 1;
  }
  printf("ok\n");
  return 0;
}
