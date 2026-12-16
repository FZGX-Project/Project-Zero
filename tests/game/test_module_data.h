/* test_module_data.h - the statics of test_module_data_title.c (compiled as part of the title module's data). */
#ifndef FZGX_TEST_MODULE_DATA_H
#define FZGX_TEST_MODULE_DATA_H

#include "game.h"

typedef struct TestModuleState {
  s32 counter;      /* initial 5 */
  f32 scale;        /* initial 1.5f */
  const char* name; /* initial "title" */
  u8* pointer;      /* initial NULL */
  s32 table_5;      /* initial 0 */
  s32 value;        /* initial 0x12345678 */
  s32 local;        /* function-local static, initial 100 */
  s32 local_zero;   /* function-local static, initial 0 */
} TestModuleState;

typedef struct TestModuleAddresses {
  void* data[5]; /* the initialised statics */
  void* bss[3];  /* the zero-initialised statics */
} TestModuleAddresses;

void test_module_get(TestModuleState* state);
void test_module_change(void);
void test_module_addresses(TestModuleAddresses* addresses);

#endif
