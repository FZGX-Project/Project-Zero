/*
 * The GameCube CPU's (IBM Gekko) floating-point estimate instructions, as measured on the hardware:
 *   frsqrte / ps_rsqrte  reciprocal square root estimate  gekko_frsqrte()
 *   fres / ps_res        reciprocal estimate              gekko_fres()
 * and the rounding of the frC operand of single-precision multiplies to 25 bits (gekko_round_frc()).
 *
 * The 32-entry base/decrement tables and the way they are indexed are the Dolphin emulator's
 * (Source/Core/Common/FloatUtils.cpp: frsqrte_expected, fres_expected, ApproximateReciprocalSquareRoot,
 * ApproximateReciprocal; Source/Core/Core/PowerPC/Interpreter/Interpreter_FPUtils.h: Force25Bit), translated to C.
 * Copyright 2018 Dolphin Emulator Project
 * SPDX-License-Identifier: GPL-2.0-or-later
 * See README.md in this folder. Used by fzgx-native's game code through game.h (ppc_frsqrte, ppc_fres, ppc_fmuls_d).
 */
#ifndef GEKKO_ESTIMATES_H
#define GEKKO_ESTIMATES_H

#include <stdint.h>
#include <string.h>

typedef struct GekkoBaseDec {
  int32_t base;
  int32_t dec;
} GekkoBaseDec;

static inline double gekko_bits_to_double(uint64_t u) {
  double d;
  memcpy(&d, &u, sizeof(d));
  return d;
}

static inline uint64_t gekko_double_to_bits(double d) {
  uint64_t u;
  memcpy(&u, &d, sizeof(u));
  return u;
}

#define GEKKO_DOUBLE_SIGN 0x8000000000000000ull
#define GEKKO_DOUBLE_EXP 0x7FF0000000000000ull
#define GEKKO_DOUBLE_FRAC 0x000FFFFFFFFFFFFFull
#define GEKKO_DOUBLE_QBIT 0x0008000000000000ull
#define GEKKO_DOUBLE_INF 0x7FF0000000000000ull
#define GEKKO_DOUBLE_QNAN 0x7FF8000000000000ull /* the default quiet NaN */

/* frsqrte: an estimate of 1 / sqrt(val) with about 12 correct bits, as a double (the console keeps all of its bits
 * in the register; a single-precision instruction that uses it rounds it then). */
static inline double gekko_frsqrte(double val) {
  static const GekkoBaseDec k_frsqrte[32] = {
      {0x1a7e800, -0x568}, {0x17cb800, -0x4f3}, {0x1552800, -0x48d}, {0x130c000, -0x435}, {0x10f2000, -0x3e7},
      {0x0eff000, -0x3a2}, {0x0d2e000, -0x365}, {0x0b7c000, -0x32e}, {0x09e5000, -0x2fc}, {0x0867000, -0x2d0},
      {0x06ff000, -0x2a8}, {0x05ab800, -0x283}, {0x046a000, -0x261}, {0x0339800, -0x243}, {0x0218800, -0x226},
      {0x0105800, -0x20b}, {0x3ffa000, -0x7a4}, {0x3c29000, -0x700}, {0x38aa000, -0x670}, {0x3572000, -0x5f2},
      {0x3279000, -0x584}, {0x2fb7000, -0x524}, {0x2d26000, -0x4cc}, {0x2ac0000, -0x47e}, {0x2881000, -0x43a},
      {0x2665000, -0x3fa}, {0x2468000, -0x3c2}, {0x2287000, -0x38e}, {0x20c1000, -0x35e}, {0x1f12000, -0x332},
      {0x1d79000, -0x30a}, {0x1bf4000, -0x2e6},
  };
  const uint64_t bits = gekko_double_to_bits(val);
  int64_t mantissa = (int64_t)(bits & GEKKO_DOUBLE_FRAC);
  int64_t exponent = (int64_t)(bits & GEKKO_DOUBLE_EXP);
  const int sign = (bits & GEKKO_DOUBLE_SIGN) != 0;
  int64_t exponent_lsb;
  int64_t result;
  int i;

  if (mantissa == 0 && exponent == 0) { /* +-0: +-infinity */
    return gekko_bits_to_double(GEKKO_DOUBLE_INF | (sign ? GEKKO_DOUBLE_SIGN : 0));
  }
  if (exponent == (int64_t)GEKKO_DOUBLE_EXP) {
    if (mantissa == 0) { /* +infinity: 0, -infinity: NaN */
      return sign ? gekko_bits_to_double(GEKKO_DOUBLE_QNAN) : 0.0;
    }
    return gekko_bits_to_double(bits | GEKKO_DOUBLE_QBIT); /* a NaN: made quiet */
  }
  if (sign) { /* negative: NaN */
    return gekko_bits_to_double(GEKKO_DOUBLE_QNAN);
  }
  if (exponent == 0) { /* a denormal: normalised first */
    do {
      exponent -= 1ll << 52;
      mantissa <<= 1;
    } while (!(mantissa & (1ll << 52)));
    mantissa &= (1ll << 52) - 1;
    exponent += 1ll << 52;
  }
  exponent_lsb = exponent & (1ll << 52);
  exponent = ((0x3FFll << 52) - ((exponent - (0x3FEll << 52)) / 2)) & (int64_t)GEKKO_DOUBLE_EXP;
  i = (int)((exponent_lsb | mantissa) >> 37);
  result = exponent | ((int64_t)(k_frsqrte[i / 2048].base + k_frsqrte[i / 2048].dec * (i % 2048)) << 26);
  return gekko_bits_to_double((uint64_t)result);
}

/* fres: an estimate of 1 / val with about 12 correct bits, as a double. */
static inline double gekko_fres(double val) {
  static const GekkoBaseDec k_fres[32] = {
      {0x7ff800, 0x3e1}, {0x783800, 0x3a7}, {0x70ea00, 0x371}, {0x6a0800, 0x340}, {0x638800, 0x313}, {0x5d6200, 0x2ea},
      {0x579000, 0x2c4}, {0x520800, 0x2a0}, {0x4cc800, 0x27f}, {0x47ca00, 0x261}, {0x430800, 0x245}, {0x3e8000, 0x22a},
      {0x3a2c00, 0x212}, {0x360800, 0x1fb}, {0x321400, 0x1e5}, {0x2e4a00, 0x1d1}, {0x2aa800, 0x1be}, {0x272c00, 0x1ac},
      {0x23d600, 0x19b}, {0x209e00, 0x18b}, {0x1d8800, 0x17c}, {0x1a9000, 0x16e}, {0x17ae00, 0x15b}, {0x14f800, 0x15b},
      {0x124400, 0x143}, {0x0fbe00, 0x143}, {0x0d3800, 0x12d}, {0x0ade00, 0x12d}, {0x088400, 0x11a}, {0x065000, 0x11a},
      {0x041c00, 0x108}, {0x020c00, 0x106},
  };
  const uint64_t bits = gekko_double_to_bits(val);
  const int64_t mantissa = (int64_t)(bits & GEKKO_DOUBLE_FRAC);
  const uint64_t sign = bits & GEKKO_DOUBLE_SIGN;
  int64_t exponent = (int64_t)(bits & GEKKO_DOUBLE_EXP);
  int64_t result;
  int i;

  if (mantissa == 0 && exponent == 0) { /* +-0: +-infinity */
    return gekko_bits_to_double(GEKKO_DOUBLE_INF | sign);
  }
  if (exponent == (int64_t)GEKKO_DOUBLE_EXP) {
    if (mantissa == 0) { /* +-infinity: +-0 */
      return gekko_bits_to_double(sign);
    }
    return gekko_bits_to_double(bits | GEKKO_DOUBLE_QBIT); /* a NaN: made quiet */
  }
  if (exponent < (895ll << 52)) { /* too small: +-FLT_MAX */
    return gekko_bits_to_double(0x47EFFFFFE0000000ull | sign);
  }
  if (exponent >= (1149ll << 52)) { /* too large: +-0 */
    return gekko_bits_to_double(sign);
  }
  exponent = (0x7FDll << 52) - exponent;
  i = (int)(mantissa >> 37);
  result = (int64_t)sign | exponent;
  result |= (int64_t)(k_fres[i / 1024].base - (k_fres[i / 1024].dec * (i % 1024) + 1) / 2) << 29;
  return gekko_bits_to_double((uint64_t)result);
}

/* The frC operand of a single-precision multiply (fmuls, fmadds ... and the paired-single forms) as the console's
 * multiplier sees it: rounded to 25 significant bits (24 after the point; half up on the magnitude). A float is
 * unchanged; only a double with more bits (an frsqrte / fres estimate, a double result used without frsp) is
 * rounded. */
static inline double gekko_round_frc(double d) {
  uint64_t bits = gekko_double_to_bits(d);
  const uint64_t exponent = bits & GEKKO_DOUBLE_EXP;
  const uint64_t fraction = bits & GEKKO_DOUBLE_FRAC;

  if (exponent == 0 && fraction != 0) { /* a denormal: rounded at the bit its normalised form would have */
    int64_t keep_mask = (int64_t)0xFFFFFFFFF8000000ull;
    uint64_t round = 0x8000000ull;
    int shift = 0;

    while (!((fraction << shift) & (1ull << 51))) {
      shift++;
    }
    shift++; /* the leading zero bits of the 52-bit fraction field, plus one */
    keep_mask >>= shift;
    round >>= shift;
    bits = (bits & (uint64_t)keep_mask) + (bits & round);
  } else {
    bits = (bits & 0xFFFFFFFFF8000000ull) + (bits & 0x8000000ull);
  }
  return gekko_bits_to_double(bits);
}

#endif /* GEKKO_ESTIMATES_H */
