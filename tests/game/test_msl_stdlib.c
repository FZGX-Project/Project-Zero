/* main.dol's C library rand and qsort (src/game/dol/msl_stdlib.c; MSL rand at main.dol 0x80082908, qsort at
 * 0x8008279C):
 * - rand: the state starts at 1 (main.dol .sdata 0x801A6638; the console has no srand), and the numbers are the
 *   console's: the first ten, the one-millionth and the state after it (computed from the two constants of the
 *   assembly, which the first values already prove), and the sound driver's first random detunes of a +-90 and a +-255
 *   tone; the state can be set and read back.
 * - qsort: the orders of an independent transliteration of the assembly (a tool that is not published; registers,
 *   labels, the byte-by-byte swap loops over a memory image): n equal elements end as [1, 2, ..., n - 1, 0]; the sprite
 *   queue's rule (font.c) on 16 z values gives the console's stacking order; 2000 seeded cases (n 0..70, 1..6 distinct
 *   keys, element sizes 1, 2, 3, 4, 13, 0x24, three comparators) give the tool's hash and number of compare calls,
 *   and every element keeps all its bytes; a comparator that answers 1 both ways (a NaN distance in camera.c) and the
 *   camera's rule on distances with NaNs give the recorded orders; one case's compare calls have the recorded
 *   arguments, in the recorded order. The host's qsort fails the equal-key, sprite and hash checks. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "dol/msl_stdlib.h"
#include "game.h"

static int s_failures;

#define CHECK(cond, ...)                            \
  do {                                              \
    if (!(cond)) {                                  \
      printf("FAILED %s:%d: ", __FILE__, __LINE__); \
      printf(__VA_ARGS__);                          \
      printf("\n");                                 \
      s_failures++;                                 \
    }                                               \
  } while (0)

/* ---- rand -------------------------------------------------------------------------------------------------------- */

static void test_rand(void) {
  static const s32 first[10] = {16838, 5758, 10113, 17515, 31051, 5627, 23010, 7419, 16212, 4086};
  s32 value = 0;

  CHECK(g_msl_rand_next == 1, "the state starts at 1, not 0x%08X", (unsigned)g_msl_rand_next);
  for (int i = 0; i < 10; i++) {
    value = msl_rand();
    CHECK(value == first[i], "value %d is %d, not %d", i + 1, (int)value, (int)first[i]);
  }

  /* the sound driver's random detune (sasnd_voice.c: rand() % (2 * range) - range) from the start */
  g_msl_rand_next = 1;
  static const s32 detune_90[4] = {8, 88, -57, -35};
  for (int i = 0; i < 4; i++) {
    value = msl_rand() % (90 * 2) - 90;
    CHECK(value == detune_90[i], "detune %d of a +-90 tone is %d, not %d", i + 1, (int)value, (int)detune_90[i]);
  }
  g_msl_rand_next = 1;
  static const s32 detune_255[4] = {-247, -107, 168, -80};
  for (int i = 0; i < 4; i++) {
    value = msl_rand() % (255 * 2) - 255;
    CHECK(value == detune_255[i], "detune %d of a +-255 tone is %d, not %d", i + 1, (int)value,
          (int)detune_255[i]);
  }

  g_msl_rand_next = 1;
  for (int i = 0; i < 1000000; i++) {
    value = msl_rand();
    CHECK(value >= 0 && value <= 0x7FFF, "value %d out of range: %d", i + 1, (int)value);
    if (value < 0 || value > 0x7FFF) {
      break;
    }
  }
  CHECK(value == 5276, "value 1000000 is %d, not 5276", (int)value);
  CHECK(g_msl_rand_next == 0x949C83C1u, "the state after 1000000 values is 0x%08X, not 0x949C83C1",
        (unsigned)g_msl_rand_next);

  g_msl_rand_next = 12345;
  CHECK(g_msl_rand_next == 12345, "the state can be set");
  value = msl_rand();
  CHECK(value == 21468 && g_msl_rand_next == 0xD3DC167Eu, "from 12345: %d, state 0x%08X (not 21468, 0xD3DC167E)",
        (int)value, (unsigned)g_msl_rand_next);
}

/* ---- qsort ------------------------------------------------------------------------------------------------------- */

/* The comparators of the cases: the element's byte 0 is its first position, which indexes the keys. */
static s32 s_keys[80];
static f32 s_dists[80];
static u8* s_base;
static size_t s_size;
static u32 s_calls;
static u8 s_call_log[200][2];

static void log_call(const void* a, const void* b) {
  if (s_calls < 200) {
    s_call_log[s_calls][0] = (u8)((size_t)((const u8*)a - s_base) / s_size);
    s_call_log[s_calls][1] = (u8)((size_t)((const u8*)b - s_base) / s_size);
  }
  s_calls++;
}

static int cmp_equal(const void* a, const void* b) {
  log_call(a, b);
  return 0;
}

static int cmp_one(const void* a, const void* b) {
  log_call(a, b);
  return 1;
}

static int cmp_ascending(const void* a, const void* b) {
  s32 ka = s_keys[*(const u8*)a];
  s32 kb = s_keys[*(const u8*)b];

  log_call(a, b);
  return ka < kb ? -1 : (ka > kb ? 1 : 0);
}

/* font.c sprite_queue_compare: the larger z first, equal 0 */
static int cmp_sprite(const void* a, const void* b) {
  s32 ka = s_keys[*(const u8*)a];
  s32 kb = s_keys[*(const u8*)b];

  log_call(a, b);
  if (ka > kb) {
    return -1;
  }
  return ka != kb;
}

/* camera.c camera_sound_compare_dist: the nearer first, equal 0; a NaN answers 1 both ways */
static int cmp_camera(const void* a, const void* b) {
  f32 da = s_dists[*(const u8*)a];
  f32 db = s_dists[*(const u8*)b];

  log_call(a, b);
  if (da < db) {
    return -1;
  }
  return da != db;
}

/* The sprite queue as font.c sorts it: u16 indices, z of the queued sprites. */
static f32 s_sprite_z[16];

static int cmp_sprite_queue(const void* a, const void* b) {
  f32 z_a = s_sprite_z[*(const u16*)a];
  f32 z_b = s_sprite_z[*(const u16*)b];

  if (z_a > z_b) {
    return -1;
  }
  return z_a != z_b;
}

/* Element i of `size` bytes: byte 0 = i, byte j = (i * 37 + j * 11 + 5) & 0xFF (as the transliteration). */
static u8 element_byte(size_t i, size_t j) { return j == 0 ? (u8)i : (u8)(i * 37 + j * 11 + 5); }

/* Sorts n elements of `size` bytes with `compare`; positions[] = the first positions in their new order. Returns 0
 * when an element lost one of its bytes or the result is no permutation. */
static int sort_case(u8* data, s32 n, size_t size, int (*compare)(const void*, const void*), u8* positions) {
  u8 seen[80] = {0};
  int ok = 1;

  for (s32 i = 0; i < n; i++) {
    for (size_t j = 0; j < size; j++) {
      data[(size_t)i * size + j] = element_byte((size_t)i, j);
    }
  }
  s_base = data;
  s_size = size;
  msl_qsort(data, (size_t)n, size, compare);
  for (s32 i = 0; i < n; i++) {
    const u8* e = &data[(size_t)i * size];

    positions[i] = e[0];
    if (e[0] >= n || seen[e[0]]++) {
      ok = 0;
    }
    for (size_t j = 1; j < size; j++) {
      if (e[j] != element_byte(e[0], j)) {
        ok = 0;
      }
    }
  }
  return ok;
}

static u32 s_xorshift = 0x2545F491u;

static u32 xorshift32(void) {
  u32 x = s_xorshift;

  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  s_xorshift = x;
  return x;
}

static u64 fnv1a(u64 h, const u8* data, size_t len) {
  for (size_t i = 0; i < len; i++) {
    h = (h ^ data[i]) * 0x100000001B3ull;
  }
  return h;
}

static void test_qsort(void) {
  static u8 data[80 * 0x24];
  u8 positions[80];

  /* n equal elements: the first one last */
  for (s32 n = 0; n <= 20; n++) {
    int same = sort_case(data, n, 1, cmp_equal, positions);

    for (s32 i = 0; i < n; i++) {
      same &= positions[i] == (n < 2 ? i : (i == n - 1 ? 0 : i + 1));
    }
    CHECK(same, "%d equal elements are not in the order [1, 2, ..., n - 1, 0]", (int)n);
  }

  /* the sprite queue's rule on z values: the console's stacking order (the transliteration's "sprite" case) */
  {
    static const f32 z[16] = {10, 10, 90, 10, 50, 10, 10, 90, 0.09f, 10, 10, 50, 10, 10, 20, 10};
    static const u16 expected[16] = {2, 7, 4, 11, 14, 6, 12, 5, 10, 9, 3, 15, 13, 1, 0, 8};
    u16 order[16];

    memcpy(s_sprite_z, z, sizeof(z));
    for (u16 i = 0; i < 16; i++) {
      order[i] = i;
    }
    msl_qsort(order, 16, sizeof(u16), cmp_sprite_queue);
    CHECK(memcmp(order, expected, sizeof(order)) == 0,
          "sprite queue order %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u", order[0], order[1], order[2], order[3],
          order[4], order[5], order[6], order[7], order[8], order[9], order[10], order[11], order[12], order[13],
          order[14], order[15]);
  }

  /* a comparator that answers 1 both ways, and the camera's rule with NaN distances */
  for (s32 n = 13; n <= 16; n += 3) {
    int same = sort_case(data, n, 1, cmp_one, positions);

    for (s32 i = 0; i < n; i++) {
      same &= positions[i] == (i == n - 1 ? 0 : i + 1);
    }
    CHECK(same, "%d elements with a comparator that answers 1: not [1, 2, ..., n - 1, 0]", (int)n);
  }
  {
    static const f32 dist[13] = {3.0f, NAN, 1.0f, 1.0f, NAN, 2.0f, 0.5f, 1.0f, NAN, 3.0f, 0.5f, 2.0f, 1.0f};
    static const u8 expected[13] = {1, 5, 3, 4, 11, 6, 7, 8, 9, 10, 2, 12, 0};
    int same;

    memcpy(s_dists, dist, sizeof(dist));
    same = sort_case(data, 13, 1, cmp_camera, positions);
    CHECK(same && memcmp(positions, expected, sizeof(expected)) == 0, "the camera's rule with NaN distances");
  }

  /* the compare calls of one case: arguments and order (the transliteration's "calls" case) */
  {
    static const s32 keys[13] = {3, 1, 4, 1, 5, 9, 2, 6, 5, 3, 5, 8, 9};
    static const u8 expected_order[13] = {3, 1, 6, 0, 9, 2, 4, 8, 10, 7, 11, 12, 5};
    static const u8 expected_calls[59][2] = {
        {11, 12}, {5, 12}, {9, 10}, {4, 10}, {7, 8}, {3, 7}, {5, 6}, {2, 5}, {11, 12}, {5, 12}, {3, 4}, {1, 3},
        {7, 8},   {3, 8},  {1, 2},  {0, 2},  {5, 6}, {2, 5}, {11, 12}, {5, 11}, {1, 2}, {0, 2}, {5, 6}, {2, 5},
        {5, 11},  {1, 2},  {0, 2},  {5, 6},  {2, 5}, {1, 2}, {0, 1},  {3, 4},  {1, 3},  {1, 2}, {0, 1}, {3, 4},
        {1, 3},   {7, 8},  {3, 7},  {1, 2},  {0, 1}, {3, 4}, {1, 4},  {1, 2},  {0, 1},  {3, 4}, {1, 3}, {1, 2},
        {0, 2},   {2, 5},  {1, 2},  {0, 1},  {3, 4}, {1, 3}, {1, 2},  {0, 2},  {1, 2},  {0, 1}, {0, 1}};
    int same;

    memcpy(s_keys, keys, sizeof(keys));
    s_calls = 0;
    same = sort_case(data, 13, 4, cmp_ascending, positions);
    CHECK(same && memcmp(positions, expected_order, sizeof(expected_order)) == 0, "the order of the calls case");
    CHECK(s_calls == 59 && memcmp(s_call_log, expected_calls, sizeof(expected_calls)) == 0,
          "the compare calls of the calls case (%u calls)", (unsigned)s_calls);
  }

  /* 2000 seeded cases against the script's hash */
  {
    static const size_t sizes[6] = {1, 2, 3, 4, 13, 0x24};
    u64 hash = 0xCBF29CE484222325ull;
    u32 calls = 0;
    int whole = 1;

    for (int c = 0; c < 2000; c++) {
      s32 n = (s32)(xorshift32() % 71);
      s32 distinct = 1 + (s32)(xorshift32() % 6);
      size_t size = sizes[xorshift32() % 6];
      u32 kind = xorshift32() % 3;
      u8 head[3];

      for (s32 i = 0; i < n; i++) {
        s_keys[i] = (s32)(xorshift32() % (u32)distinct);
        s_dists[i] = (distinct >= 3 && s_keys[i] == distinct - 1) ? NAN : (f32)s_keys[i];
      }
      s_calls = 0;
      whole &= sort_case(data, n, size, kind == 0 ? cmp_ascending : (kind == 1 ? cmp_sprite : cmp_camera), positions);
      calls += s_calls;
      head[0] = (u8)n;
      head[1] = (u8)size;
      head[2] = (u8)kind;
      hash = fnv1a(hash, head, sizeof(head));
      hash = fnv1a(hash, data, (size_t)n * size);
    }
    CHECK(whole, "an element lost bytes, or the result was no permutation");
    CHECK(hash == 0xF6F44D5C7D227E97ull && calls == 382976,
          "2000 cases: hash 0x%016llX, %u compare calls (the transliteration: hash 0xF6F44D5C7D227E97, 382976 calls)",
          (unsigned long long)hash, (unsigned)calls);
  }
}

int main(void) {
  test_rand();
  test_qsort();
  if (s_failures != 0) {
    printf("%d failures\n", s_failures);
    return 1;
  }
  printf("msl_stdlib: rand and qsort pass\n");
  return 0;
}
