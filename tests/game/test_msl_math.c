/* main.dol's C library math (src/game/dol/msl_math.c: MSL's fdlibm acos, sin, cos, pow, log, log10):
 * - the console's results: for a fixed set of arguments per function (special values, the game's ranges, every branch
 *   of the reductions, random doubles), a hash of our results against the hash of the results of main.dol's own code,
 *   recorded from main.dol's own code with a development tool that is not published (which also compared millions
 *   of further arguments one by one: all identical);
 * - special values as fdlibm / MSL define them, and agreement with the host's C library within one or two units in the
 *   last place (MSL is not correctly rounded: acos reaches 2 units through its square root).
 * "test_msl_math --emit FUNC FILE" writes the fixed arguments, "test_msl_math FUNC IN OUT" our results for a file. */
#include <float.h>
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "dol/msl_math.h"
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

static u64 bits64(f64 d) {
  u64 u;
  memcpy(&u, &d, sizeof(u));
  return u;
}

static f64 from_bits64(u64 u) {
  f64 d;
  memcpy(&d, &u, sizeof(d));
  return d;
}

/* distance in units in the last place (0 for equal values) */
static u64 ulps(f64 a, f64 b) {
  s64 ia = (s64)bits64(a), ib = (s64)bits64(b);
  if (ia < 0) ia = (s64)0x8000000000000000ull - ia;
  if (ib < 0) ib = (s64)0x8000000000000000ull - ib;
  return (u64)(ia > ib ? ia - ib : ib - ia);
}

static u64 s_rng;

static u64 next_u64(void) { /* xorshift64* */
  s_rng ^= s_rng >> 12;
  s_rng ^= s_rng << 25;
  s_rng ^= s_rng >> 27;
  return s_rng * 2685821657736338717ull;
}

static f64 rnd(f64 lo, f64 hi) { return lo + (hi - lo) * (f64)(next_u64() >> 11) * (1.0 / 9007199254740992.0); }

/* ---- the fixed arguments and the console's results ----------------------------------------------------------------
 */

enum { FN_ACOS, FN_SIN, FN_COS, FN_LOG, FN_LOG10, FN_POW, FN_NUM };
static const char* const k_fn_names[FN_NUM] = {"acos", "sin", "cos", "log", "log10", "pow"};
#define ARGS_PER_FN 24000

static const f64 k_special[] = {0.0,
                                -0.0,
                                1.0,
                                -1.0,
                                0.5,
                                -0.5,
                                2.0,
                                -2.0,
                                INFINITY,
                                -INFINITY,
                                NAN,
                                1e-310,
                                -1e-310,
                                5e-324,
                                DBL_MAX,
                                0x1.921FB54442D18p+1,
                                -0x1.921FB54442D18p+1,
                                0x1.921FB54442D18p+0,
                                0x1.921FB54442D18p-1,
                                1e-9,
                                1e9,
                                1e22,
                                0x1.FFFFFFFFFFFFFp-1,
                                0x1.0000000000001p+0};
#define SPECIAL_NUM ((int)(sizeof(k_special) / sizeof(k_special[0])))

/* a random double of any exponent and sign */
static f64 rnd_any(void) { return from_bits64(next_u64()); }

/* argument k (two for pow) of function fn; the sets cover the special values, the game's ranges and every branch */
static void make_args(int fn, int k, f64* x, f64* y) {
  int part = k * 8 / ARGS_PER_FN; /* eight parts of the set */
  *y = 0.0;
  if (fn == FN_POW) {
    if (k < SPECIAL_NUM * SPECIAL_NUM) {
      *x = k_special[k / SPECIAL_NUM];
      *y = k_special[k % SPECIAL_NUM];
      return;
    }
    switch (part) {
      case 0:
        *x = 2.0;
        *y = rnd(-2.0, 2.0);
        return; /* sound pitch: 2 ** cents */
      case 1:
        *x = (k & 1) ? 10.0 : 2.0;
        *y = (f64)(k % 2200 - 1100);
        return; /* integer powers */
      case 2:
        *x = rnd(0.0, 1.0);
        *y = 2.0 / 3.0;
        return; /* steer_force.c */
      case 3:
        *x = -rnd(0.0, 10.0);
        *y = (f64)(k % 81 - 40);
        return; /* negative base */
      case 4:
        *x = rnd(0.999, 1.001);
        *y = rnd(-3e9, 3e9);
        return; /* |y| > 2**31 */
      case 5:
        *x = rnd(0.0, 4.0);
        *y = (k & 1) ? 0.5 : rnd(-20.0, 20.0);
        return;
      default:
        *x = rnd_any();
        *y = (part == 6) ? rnd(-40.0, 40.0) : rnd_any();
        return;
    }
  }
  if (k < SPECIAL_NUM) {
    *x = k_special[k];
    return;
  }
  switch (fn) {
    case FN_ACOS:
      *x = part < 4    ? rnd(-1.0, 1.0)
           : part == 4 ? 1.0 - rnd(0.0, 1e-6)
           : part == 5 ? -1.0 + rnd(0.0, 1e-6)
           : part == 6 ? (f64)(f32)rnd(-1.0, 1.0)
                       : rnd_any();
      return;
    case FN_SIN:
    case FN_COS:
      *x = part == 0   ? rnd(-0.79, 0.79)
           : part == 1 ? rnd(-2.4, 2.4)
           : part == 2 ? rnd(-1e3, 1e3)
           : part == 3 ? rnd(-823550.0, 823550.0)
           : part == 4 ? (f64)(k % 129 - 64) * 0x1.921FB54442D18p+0
           : part == 5 ? ldexp(rnd(1.0, 2.0), 20 + (int)(next_u64() % 1004)) * ((k & 1) ? 1.0 : -1.0)
           : part == 6 ? (f64)(f32)rnd(-3.2, 3.2)
                       : rnd_any();
      return;
    default: /* log, log10 */
      *x = part == 0   ? rnd(0.0, 2.0)
           : part == 1 ? 1.0 + rnd(-1e-5, 1e-5)
           : part == 2 ? (f64)(k % 256) / ((k & 1) ? 255.0 : 127.0)
           : part < 6  ? ldexp(rnd(1.0, 2.0), (int)(next_u64() % 2098) - 1074)
                       : rnd_any();
      return;
  }
}

static f64 call_fn(int fn, f64 x, f64 y) {
  switch (fn) {
    case FN_ACOS:
      return msl_acos(x);
    case FN_SIN:
      return msl_sin(x);
    case FN_COS:
      return msl_cos(x);
    case FN_LOG:
      return msl_log(x);
    case FN_LOG10:
      return msl_log10(x);
    default:
      return msl_pow(x, y);
  }
}

/* FNV-1a over the result bits (every NaN counted as one value: the payloads are the host's, on the console and in the
 * recording alike) */
static u64 hash_result(u64 h, f64 r) {
  u64 b = (r != r) ? 0x7FF8000000000000ull : bits64(r);
  for (int i = 0; i < 8; i++) {
    h ^= (b >> (8 * i)) & 0xFF;
    h *= 0x100000001B3ull;
  }
  return h;
}

/* the hashes of the results of main.dol's own functions for the arguments of make_args (recorded with a development
 * tool that is not published) */
static const u64 k_console_hash[FN_NUM] = {
    0x294E420ABE8607C4ull, /* acos */
    0x093EA6608E0971D2ull, /* sin */
    0x1457D5338A401693ull, /* cos */
    0x8AD9439289024F2Dull, /* log */
    0x00048BEFCFD1F6AEull, /* log10 */
    0xBCA4ED2508354D9Full, /* pow */
};

static int find_fn(const char* name) {
  for (int i = 0; i < FN_NUM; i++)
    if (strcmp(name, k_fn_names[i]) == 0) return i;
  return -1;
}

static void seed_for(int fn) { s_rng = 0x9E3779B97F4A7C15ull + (u64)fn * 0x632BE59BD9B4E019ull; }

/* "--emit FUNC FILE": the fixed arguments of FUNC as doubles (two per record for pow) */
static int emit_args(const char* name, const char* path) {
  int fn = find_fn(name);
  FILE* f = fopen(path, "wb");
  if (fn < 0 || !f) {
    printf("unknown function %s or cannot write %s\n", name, path);
    if (f) fclose(f);
    return 2;
  }
  seed_for(fn);
  for (int k = 0; k < ARGS_PER_FN; k++) {
    f64 a[2];
    make_args(fn, k, &a[0], &a[1]);
    fwrite(a, sizeof(f64), fn == FN_POW ? 2 : 1, f);
  }
  fclose(f);
  return 0;
}

/* "FUNC IN OUT": FUNC of every record of IN into OUT (for a comparison with the original's results) */
static int eval_file(const char* name, const char* in_path, const char* out_path) {
  int fn = find_fn(name);
  FILE* in = fopen(in_path, "rb");
  FILE* out = fopen(out_path, "wb");
  f64 a[2] = {0.0, 0.0};
  long n = 0;
  if (fn < 0 || !in || !out) {
    printf("unknown function %s or cannot open %s / %s\n", name, in_path, out_path);
    if (in) fclose(in);
    if (out) fclose(out);
    return 2;
  }
  while (fread(a, sizeof(f64), fn == FN_POW ? 2 : 1, in) == (size_t)(fn == FN_POW ? 2 : 1)) {
    f64 r = call_fn(fn, a[0], a[1]);
    fwrite(&r, sizeof(r), 1, out);
    n++;
  }
  fclose(in);
  fclose(out);
  printf("%s: %ld results\n", name, n);
  return 0;
}

static void check_console_results(void) {
  for (int fn = 0; fn < FN_NUM; fn++) {
    u64 h = 0xCBF29CE484222325ull;
    seed_for(fn);
    for (int k = 0; k < ARGS_PER_FN; k++) {
      f64 x, y;
      make_args(fn, k, &x, &y);
      h = hash_result(h, call_fn(fn, x, y));
    }
    CHECK(h == k_console_hash[fn],
          "%s: the results of %d arguments differ from the console's (hash %016" PRIx64 ", the original's %016" PRIx64
          "; \"FUNC IN OUT\" writes our results for a comparison)",
          k_fn_names[fn], ARGS_PER_FN, h, k_console_hash[fn]);
  }
}

/* ---- against the host's C library -----------------------------------------------------------------------------------
 */

typedef f64 (*Fn1)(f64);

/* fn against the host's ref over [lo, hi]: at most max_ulps apart */
static void compare1(const char* name, Fn1 fn, Fn1 ref, f64 lo, f64 hi, int n, u64 max_ulps) {
  int diff = 0;
  u64 worst = 0;
  f64 worst_x = 0.0;
  for (int i = 0; i < n; i++) {
    f64 x = rnd(lo, hi);
    f64 a = fn(x), b = ref(x);
    u64 d = ulps(a, b);
    if (d) diff++;
    if (d > worst) {
      worst = d;
      worst_x = x;
    }
  }
  CHECK(worst <= max_ulps, "%s: %" PRIu64 " ulps at %.17g", name, worst, worst_x);
  printf("%-6s [%g, %g]: %d of %d results differ from the host's (at most %" PRIu64 " units)\n", name, lo, hi, diff, n,
         worst);
}

static f64 host_log10(f64 x) { return log10(x); }

int main(int argc, char** argv) {
  if (argc == 4 && strcmp(argv[1], "--emit") == 0) return emit_args(argv[2], argv[3]);
  if (argc == 4) return eval_file(argv[1], argv[2], argv[3]);

  /* the console's results */
  check_console_results();

  /* special values */
  CHECK(msl_acos(1.0) == 0.0, "acos(1)");
  CHECK(msl_acos(-1.0) == 0x1.921FB54442D18p+1, "acos(-1)");
  CHECK(isnan(msl_acos(1.5)) && bits64(msl_acos(1.5)) == 0x7FFFFFFFE0000000ull, "acos(1.5) is MSL's NaN");
  CHECK(msl_acos(0.0) == 0x1.921FB54442D18p+0, "acos(0)");
  CHECK(msl_sin(0.0) == 0.0 && msl_cos(0.0) == 1.0, "sin(0), cos(0)");
  CHECK(isnan(msl_sin(INFINITY)) && isnan(msl_cos(NAN)), "sin(inf), cos(NaN)");
  CHECK(msl_log(1.0) == 0.0 && msl_log10(1.0) == 0.0 && msl_log10(1000.0) == 3.0, "log(1), log10(1), log10(1000)");
  CHECK(msl_log(0.0) == -INFINITY && msl_log10(0.0) == -INFINITY, "log(0)");
  g_msl_errno = 0;
  CHECK(isnan(msl_log(-1.0)) && g_msl_errno == 33, "log(-1) is NaN, errno EDOM");
  CHECK(msl_pow(2.0, 10.0) == 1024.0 && msl_pow(2.0, -3.0) == 0.125 && msl_pow(5.0, 0.0) == 1.0, "pow exact");
  for (int i = 0; i <= 22; i++) {
    f64 p = 1.0;
    for (int k = 0; k < i; k++) p *= 10.0;
    CHECK(msl_pow(10.0, (f64)i) == p, "pow(10, %d) (enemy_ctrl.c's digit powers)", i);
  }
  for (int i = -1074; i <= 1023; i += 7) CHECK(msl_pow(2.0, (f64)i) == ldexp(1.0, i), "pow(2, %d) (ghost.c)", i);
  CHECK(msl_pow(-2.0, 3.0) == -8.0 && msl_pow(-2.0, 2.0) == 4.0, "pow of a negative base");
  g_msl_errno = 0;
  CHECK(isnan(msl_pow(-8.0, 1.0 / 3.0)) && g_msl_errno == 33, "pow(-8, 1/3) is NaN, errno EDOM");
  CHECK(msl_pow(4.0, 0.5) == 2.0 && msl_pow(4.0f, 1.5) == 8.0, "pow(4, 0.5) (MSL's sqrt), pow(4, 1.5)");
  CHECK(msl_pow(0.5, 4096.0 * 1048576.0) == 0.0 && msl_pow(2.0, 4096.0 * 1048576.0) == INFINITY, "pow huge y");
  CHECK(msl_sinf(0.5f) == (f32)msl_sin(0.5) && msl_cosf(0.5f) == (f32)msl_cos(0.5f), "float wrappers");

  /* the host's C library: the reductions |x| < 3pi/4, medium, large (__kernel_rem_pio2) */
  s_rng = 0x2545F4914F6CDD1Dull;
  compare1("sin", msl_sin, sin, -0.78, 0.78, 100000, 1);
  compare1("sin", msl_sin, sin, -2.3, 2.3, 100000, 1);
  compare1("sin", msl_sin, sin, -1e5, 1e5, 100000, 1);
  compare1("sin", msl_sin, sin, -1e300, 1e300, 20000, 1);
  compare1("cos", msl_cos, cos, -2.3, 2.3, 100000, 1);
  compare1("cos", msl_cos, cos, -1e5, 1e5, 100000, 1);
  compare1("cos", msl_cos, cos, 1e8, 1e22, 20000, 1);
  compare1("acos", msl_acos, acos, -1.0, 1.0, 200000, 2);
  compare1("log", msl_log, log, 1e-300, 1e300, 100000, 1);
  compare1("log", msl_log, log, 0.9, 1.1, 100000, 1);
  compare1("log10", msl_log10, host_log10, 1e-5, 1e5, 100000, 1);
  {
    int diff = 0;
    u64 worst = 0;
    for (int i = 0; i < 100000; i++) {
      f64 x = rnd(0.0, 4.0), y = rnd(-20.0, 20.0);
      u64 d = ulps(msl_pow(x, y), pow(x, y));
      if (d) diff++;
      if (d > worst) worst = d;
    }
    CHECK(worst <= 1, "pow: %" PRIu64 " ulps", worst);
    printf("pow    x [0, 4], y [-20, 20]: %d of 100000 results differ from the host's\n", diff);
  }
  if (s_failures) {
    printf("%d failures\n", s_failures);
    return 1;
  }
  printf("all MSL math checks passed\n");
  return 0;
}
