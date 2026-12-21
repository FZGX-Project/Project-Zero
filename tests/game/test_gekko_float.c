/* The console's float details in the game code (src/game/game.h, third_party/gekko_estimates, docs/FLOATS.md): the
 * frsqrte / fres estimates (special cases, accuracy, a few pinned results of the measured tables), the
 * single-rounding helpers, MSL's inline sqrt and main.dol's reciprocal square root built on them. */
#include <float.h>
#include <inttypes.h>
#include <stdio.h>

#include "dol/mathutil.h"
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

static u32 bits32(f32 f) {
  u32 u;
  memcpy(&u, &f, sizeof(u));
  return u;
}

static f32 from_bits32(u32 u) {
  f32 f;
  memcpy(&f, &u, sizeof(f));
  return f;
}

static void test_special_cases(void) {
  CHECK(gekko_frsqrte(0.0) == INFINITY, "frsqrte(+0) = +inf");
  CHECK(gekko_frsqrte(-0.0) == -INFINITY, "frsqrte(-0) = -inf");
  CHECK(gekko_frsqrte(INFINITY) == 0.0 && !signbit(gekko_frsqrte(INFINITY)), "frsqrte(+inf) = +0");
  CHECK(isnan(gekko_frsqrte(-INFINITY)), "frsqrte(-inf) = NaN");
  CHECK(isnan(gekko_frsqrte(-1.0)), "frsqrte(-1) = NaN");
  CHECK(isnan(gekko_frsqrte(NAN)), "frsqrte(NaN) = NaN");
  CHECK(gekko_frsqrte(DBL_MIN / 4.0) > 0.0, "frsqrte of a denormal is finite and positive");
  CHECK(gekko_fres(0.0) == INFINITY && gekko_fres(-0.0) == -INFINITY, "fres(+-0) = +-inf");
  CHECK(gekko_fres(INFINITY) == 0.0 && gekko_fres(-INFINITY) == 0.0 && signbit(gekko_fres(-INFINITY)),
        "fres(+-inf) = +-0");
  CHECK(gekko_fres(0x1p200) == 0.0, "fres of a large number = 0");
  CHECK(gekko_fres(-0x1p-200) == -(f64)FLT_MAX, "fres of a tiny number = -FLT_MAX");
  CHECK(isnan(gekko_fres(NAN)), "fres(NaN) = NaN");
}

/* Results of Dolphin's tables (regression guard for the vendored header). */
static void test_pinned(void) {
  static const struct {
    f64 x;
    u64 frsqrte, fres;
  } k_cases[] = {
      {1.0, 0x3FEFFE8000000000ull, 0x3FEFFF0000000000ull},      {2.0, 0x3FE69FA000000000ull, 0x3FDFFF0000000000ull},
      {3.0, 0x3FE2794000000000ull, 0x3FD5550000000000ull},      {0.5, 0x3FF69FA000000000ull, 0x3FFFFF0000000000ull},
      {10.0, 0x3FD43C8000000000ull, 0x3FB9990000000000ull},     {1e-3, 0x403FA0A9E0000000ull, 0x408F4072E0000000ull},
      {123456.0, 0x3F67509300000000ull, 0x3EE0FCAC00000000ull},
  };
  size_t i;

  for (i = 0; i < sizeof(k_cases) / sizeof(k_cases[0]); i++) {
    CHECK(bits64(gekko_frsqrte(k_cases[i].x)) == k_cases[i].frsqrte, "frsqrte(%g) = 0x%016" PRIX64, k_cases[i].x,
          bits64(gekko_frsqrte(k_cases[i].x)));
    CHECK(bits64(gekko_fres(k_cases[i].x)) == k_cases[i].fres, "fres(%g) = 0x%016" PRIX64, k_cases[i].x,
          bits64(gekko_fres(k_cases[i].x)));
  }
}

/* Every float mantissa with both exponent parities (the estimates repeat with the exponent). */
static void test_accuracy(void) {
  u32 bits;
  s32 rsqrt_off = 0;
  s32 sqrt_off = 0;

  for (bits = 0x3F800000u; bits < 0x40800000u; bits += 3) {
    f32 x = from_bits32(bits);
    f64 exact = 1.0 / sqrt((f64)x);
    f32 r = mathutil_rsqrt(x);
    f32 s = mathutil_sqrt(x);

    if (fabs(gekko_frsqrte(x) * sqrt((f64)x) - 1.0) > 0x1p-12) {
      CHECK(0, "frsqrte(%a) is more than 2^-12 off", (f64)x);
      return;
    }
    if (fabs(gekko_fres(x) * (f64)x - 1.0) > 0x1p-12) {
      CHECK(0, "fres(%a) is more than 2^-12 off", (f64)x);
      return;
    }
    /* two Newton steps leave the result within 2 units in the last place of the exact value */
    if (fabs((f64)r - exact) > 2.0 * (f64)(nextafterf(r, INFINITY) - r)) {
      CHECK(0, "mathutil_rsqrt(%a) = %a, exact %a", (f64)x, (f64)r, exact);
      return;
    }
    rsqrt_off += r != (f32)exact;
    sqrt_off += s != sqrtf(x);
  }
  /* the console's results are not the correctly rounded ones for a good part of the arguments */
  CHECK(rsqrt_off > 0 && sqrt_off > 0, "mathutil_rsqrt / mathutil_sqrt are the console's, not 1/sqrtf / sqrtf");
  printf(
      "mathutil_rsqrt differs from the correctly rounded 1/sqrt for %d, mathutil_sqrt from sqrtf for %d of %d "
      "arguments\n",
      rsqrt_off, sqrt_off, (0x40800000 - 0x3F800000) / 3);
}

static void test_helpers(void) {
  /* 1 + 2^-24 + 2^-60: the double sum rounds to the halfway point 1 + 2^-24, then to the even 1.0; once: 1 + 2^-23 */
  CHECK(ppc_f32_sum_once(1.0, 0x1p-24 + 0x1p-60) == 1.0f + 0x1p-23f, "ppc_f32_sum_once rounds once");
  CHECK(ppc_f32_sum_once(1.0, 0x1p-24) == 1.0f, "ppc_f32_sum_once: an exact tie goes to even");
  CHECK(ppc_fmsubs_d(3.0f, 5.0f, 1.0) == 14.0f, "ppc_fmsubs_d");
  CHECK(ppc_fmadds_d(3.0f, 5.0f, 0.5) == 15.5f, "ppc_fmadds_d");
  /* two floats: a plain product */
  CHECK(ppc_fmuls_d(1.1f, 3.3f) == 1.1f * 3.3f, "ppc_fmuls_d of two floats");
  /* frC rounded to 25 significant bits (24 after the point), half up */
  CHECK(gekko_round_frc(1.0 + 0x1p-25) == 1.0 + 0x1p-24, "frC 1 + 2^-25 rounds up to 1 + 2^-24");
  CHECK(gekko_round_frc(1.0 + 0x1p-26) == 1.0, "frC 1 + 2^-26 rounds down to 1");
  CHECK(gekko_round_frc((f64)1.1f) == (f64)1.1f, "a float is unchanged as frC");
  {
    /* the first Newton step of the reciprocal square root of 0x1.300ap+0: the estimate as frC is rounded up */
    f64 est = ppc_frsqrte(0x1.300ap+0);

    CHECK(est == 0x1.d5c0918p-1 && gekko_round_frc(est) == 0x1.d5c092p-1, "frsqrte(0x1.300ap+0) = %a", est);
    CHECK(ppc_fmuls_d(est, est) == 0x1.aefd94p-1f && (f32)(est * est) == 0x1.aefd92p-1f, "ppc_fmuls_d(est, est) = %a",
          (f64)ppc_fmuls_d(est, est));
  }
  CHECK(ppc_msl_sqrt(4.0) == 2.0, "msl sqrt(4) = 2");
  CHECK(ppc_msl_sqrt(0.0) == 0.0 && ppc_msl_sqrt(-0.0) == 0.0, "msl sqrt(+-0) = 0");
  CHECK(bits32((f32)ppc_msl_sqrt(-1.0)) == 0x7FFFFFFFu, "msl sqrt(-1) = __float_nan");
  CHECK(bits64(ppc_msl_sqrt(2.0)) == 0x3FF6A09E667F3BCCull, "msl sqrt(2) = 0x%016" PRIX64 " (one below sqrt(2))",
        bits64(ppc_msl_sqrt(2.0)));
}

/* The negated fused operations negate a zero result too, as the console does: -(1 * 0 - 0) is -0. */
static void test_negated_zeros(void) {
  volatile f32 one = 1.0f, zero = 0.0f;
  volatile f64 one_d = 1.0, zero_d = 0.0;

  CHECK(bits32(ppc_fnmsubs(one, zero, zero)) == 0x80000000u, "ppc_fnmsubs(1, 0, 0) is not -0");
  CHECK(bits32(ppc_fnmadds(one, zero, zero)) == 0x80000000u, "ppc_fnmadds(1, 0, 0) is not -0");
  CHECK(bits64(ppc_fnmsub(one_d, zero_d, zero_d)) == 0x8000000000000000ull, "ppc_fnmsub(1, 0, 0) is not -0");
  CHECK(bits64(ppc_fnmadd(one_d, zero_d, zero_d)) == 0x8000000000000000ull, "ppc_fnmadd(1, 0, 0) is not -0");
}

/* The console's PSMTXQuat (src/port/mtx, fres and fused multiply-adds) gives the rotation matrix of the generic
 * computation up to rounding, and exactly 0 / 1 where those are exact. */
static void test_psmtx_quat(void) {
  static const Quaternion k_quats[] = {
      {0.0f, 0.0f, 0.0f, 1.0f},
      {0.5f, 0.5f, 0.5f, 0.5f},
      {0.1f, -0.7f, 0.3f, 0.64031242f},
      {0.0f, 0.70710678f, 0.0f, 0.70710678f},
  };
  size_t i;
  s32 r, c;

  for (i = 0; i < sizeof(k_quats) / sizeof(k_quats[0]); i++) {
    Mtx a, b;

    PSMTXQuat(a, &k_quats[i]);
    C_MTXQuat(b, &k_quats[i]);
    for (r = 0; r < 3; r++) {
      for (c = 0; c < 4; c++) {
        CHECK(fabsf(a[r][c] - b[r][c]) < 1e-5f, "PSMTXQuat quat %d [%d][%d]: %a vs %a", (int)i, r, c, (f64)a[r][c],
              (f64)b[r][c]);
      }
    }
  }
  {
    Mtx a;

    PSMTXQuat(a, &k_quats[0]);
    CHECK(a[0][0] == 1.0f && a[1][1] == 1.0f && a[2][2] == 1.0f && a[0][1] == 0.0f && a[2][3] == 0.0f,
          "PSMTXQuat of the identity quaternion");
  }
}

int main(void) {
  test_special_cases();
  test_negated_zeros();
  test_psmtx_quat();
  test_pinned();
  test_accuracy();
  test_helpers();
  if (s_failures) {
    printf("%d check(s) failed\n", s_failures);
    return 1;
  }
  printf("gekko float checks passed\n");
  return 0;
}
