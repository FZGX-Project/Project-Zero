/* Statics compiled as part of the title module's data (tests/game/CMakeLists.txt: fzgx_module_sources(title ...)),
 * like those of a file in src/game/title/: initialised and zero-initialised file statics, function-local statics and
 * a global. test_module_data.c changes them and checks that modules_fresh_data gives them back their initial
 * values. */
#include "game.h"
#include "test_module_data.h"

static s32 s_counter = 5;
static f32 s_scale = 1.5f;
static const char* s_name = "title";
static u8* s_pointer;
static s32 s_table[64];
s32 g_test_module_value = 0x12345678;

static s32* test_module_local(s32** zero) {
  static s32 s_local = 100;
  static s32 s_local_zero;

  *zero = &s_local_zero;
  return &s_local;
}

void test_module_get(TestModuleState* state) {
  s32* zero;
  s32* local = test_module_local(&zero);

  state->counter = s_counter;
  state->scale = s_scale;
  state->name = s_name;
  state->pointer = s_pointer;
  state->table_5 = s_table[5];
  state->value = g_test_module_value;
  state->local = *local;
  state->local_zero = *zero;
}

void test_module_change(void) {
  s32* zero;
  s32* local = test_module_local(&zero);

  s_counter += 10;
  s_scale *= 2.0f;
  s_name = "changed";
  s_pointer = (u8*)&s_counter;
  s_table[5] = -7;
  g_test_module_value = 1;
  *local += 1;
  *zero = 99;
}

void test_module_addresses(TestModuleAddresses* addresses) {
  s32* zero;

  addresses->data[0] = &s_counter;
  addresses->data[1] = &s_scale;
  addresses->data[2] = (void*)&s_name;
  addresses->data[3] = &g_test_module_value;
  addresses->data[4] = test_module_local(&zero);
  addresses->bss[0] = (void*)&s_pointer;
  addresses->bss[1] = s_table;
  addresses->bss[2] = zero;
}
