/* Custom machines in the replay bit stream (src/game/main/replay.c, replay_bits_write_custom_machine /
 * replay_bits_read_custom_machine): the stream holds the 0x81C0 bytes of the console's big-endian CustomMachine,
 * written 8 bits at a time. Checks the byte layout of the converted fields and the exact round trip. No game data
 * needed. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game.h"
#include "main/archive.h"
#include "main/replay.h"

static int s_failures = 0;

#define CHECK(cond)                                          \
  do {                                                       \
    if (!(cond)) {                                           \
      printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      s_failures++;                                          \
    }                                                        \
  } while (0)

static u32 be32(const u8* p) { return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3]; }
static u32 f32_bits(f32 f) {
  u32 u;

  memcpy(&u, &f, sizeof(u));
  return u;
}

int main(void) {
  static CustomMachine machine;
  static CustomMachine back;
  static u8 bytes[sizeof(CustomMachine)];
  static u8 stream[sizeof(CustomMachine) + 16];
  const u8* e1;
  u32 pos;
  u32 i;

  /* a machine with every byte set (a pattern) and known values in the converted fields */
  for (i = 0; i < sizeof(machine); i++) {
    ((u8*)&machine)[i] = (u8)(i * 7 + 3);
  }
  machine.flags = CUSTOM_MACHINE_FLAG_VALID | 0x12345678u;
  machine.id = 45;
  machine.emblems[1].part = -2;
  machine.emblems[1].flags = CUSTOM_EMBLEM_FLAG_USED | 0x00ABCDEFu;
  machine.emblems[1].rot.x = 0x3FFF;
  machine.emblems[1].rot.y = -1234;
  machine.emblems[1].rot.z = 0x0102;
  machine.emblems[1].fade_scale = 1.5f;
  machine.emblems[1].fade_offset = 0.25f;
  machine.emblems[1].eye.x = -3.0f;
  machine.emblems[1].eye.y = 4.0f;
  machine.emblems[1].eye.z = 5.5f;
  machine.emblems[1].at.x = 0.125f;
  machine.emblems[1].at.y = -0.5f;
  machine.emblems[1].at.z = 100.0f;
  machine.emblems[1].half_width = 0.75f;
  machine.emblems[1].half_height = 0.875f;
  machine.base_machine = 12;
  machine.parts[2].part_id = 60;

  /* written after 3 bits of something else, as in a real stream (the machine is not byte-aligned there) */
  memset(stream, 0, sizeof(stream));
  pos = 0;
  replay_bits_write(stream, &pos, 5, 3, sizeof(stream));
  replay_bits_write_custom_machine(stream, &pos, &machine, sizeof(stream));
  CHECK(pos == 3 + 8 * sizeof(CustomMachine));

  /* the bytes in the stream: the console's layout */
  pos = 3;
  for (i = 0; i < sizeof(bytes); i++) {
    bytes[i] = (u8)replay_bits_read(stream, &pos, 8);
  }
  CHECK(be32(&bytes[0x0000]) == (CUSTOM_MACHINE_FLAG_VALID | 0x12345678u));
  CHECK(bytes[0x0005] == 45);
  e1 = &bytes[0x20 + 0x2060];
  CHECK(e1[0x00] == 0xFF && e1[0x01] == 0xFE);
  CHECK(e1[0x02] == ((const u8*)&machine.emblems[1])[0x02] && e1[0x03] == ((const u8*)&machine.emblems[1])[0x03]);
  CHECK(be32(&e1[0x04]) == (CUSTOM_EMBLEM_FLAG_USED | 0x00ABCDEFu));
  CHECK(e1[0x08] == 0x3F && e1[0x09] == 0xFF);
  CHECK((s16)((e1[0x0A] << 8) | e1[0x0B]) == -1234);
  CHECK(e1[0x0C] == 0x01 && e1[0x0D] == 0x02);
  CHECK(be32(&e1[0x10]) == f32_bits(1.5f) && be32(&e1[0x14]) == f32_bits(0.25f));
  CHECK(be32(&e1[0x28]) == f32_bits(-3.0f) && be32(&e1[0x2C]) == f32_bits(4.0f) && be32(&e1[0x30]) == f32_bits(5.5f));
  CHECK(be32(&e1[0x34]) == f32_bits(0.125f) && be32(&e1[0x38]) == f32_bits(-0.5f) &&
        be32(&e1[0x3C]) == f32_bits(100.0f));
  CHECK(be32(&e1[0x40]) == f32_bits(0.75f) && be32(&e1[0x44]) == f32_bits(0.875f));
  /* the bytes that are not converted are the structure's bytes (u8 fields, unknown fields, the image) */
  CHECK(memcmp(&e1[0x18], &((const u8*)&machine.emblems[1])[0x18], 0x10) == 0);
  CHECK(memcmp(&e1[0x48], &((const u8*)&machine.emblems[1])[0x48], 0x18 + 64 * 64 * 2) == 0);
  CHECK(bytes[0x81A0] == 12 && bytes[0x81A4 + 2 * 8] == 60);
  CHECK(memcmp(&bytes[0x81A0], &((const u8*)&machine)[0x81A0], 0x20) == 0);

  /* back: exactly the machine */
  memset(&back, 0, sizeof(back));
  pos = 3;
  replay_bits_read_custom_machine(stream, &pos, &back);
  CHECK(pos == 3 + 8 * sizeof(CustomMachine));
  CHECK(memcmp(&back, &machine, sizeof(machine)) == 0);
  CHECK(back.emblems[1].half_height == 0.875f && back.emblems[1].rot.y == -1234 && back.flags == machine.flags);

  /* the writer stops at the stream's limit like replay_bits_write */
  memset(stream, 0, sizeof(stream));
  pos = 0;
  replay_bits_write_custom_machine(stream, &pos, &machine, 16);
  CHECK(pos == 16 * 8);
  CHECK(stream[16] == 0);

  if (s_failures != 0) {
    printf("%d failures\n", s_failures);
    return 1;
  }
  printf("ok\n");
  return 0;
}
