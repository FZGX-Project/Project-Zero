/* game.h - the common include of the decompiled game code; every file of src/game includes it first. It brings in
 * the C library, the basic types and the SDK-style APIs the game calls (include/dolphin: DVD, GX, MTX, OS, PAD, VI),
 * and declares the helpers every unit may use: PORT_NOTE (a deliberate difference from the original), the
 * GAME_ASSERT_LINE / GAME_PANIC_AT panics with the original's file and line, the PowerPC operations C has no exact
 * equivalent of (cntlzw, fctiwz, the fused multiply-adds ppc_fmadds & co., the hardware estimates frsqrte / fres and
 * MSL's inline sqrt; docs/FLOATS.md, docs/CODING.md), MIN / MAX and the big-endian readers of disc data. */
/* Subsystem document: docs/game/program.md */
#ifndef FZGX_GAME_H
#define FZGX_GAME_H

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dolphin/types.h"
#include "dolphin/dvd.h"
#include "dolphin/gx.h"
#include "dolphin/mtx.h"
#include "dolphin/os.h"
#include "dolphin/pad.h"
#include "dolphin/vi.h"
#ifdef __APPLE__
#include "fused_apple.h"
#endif

/* Reports a game function that is not decompiled and stops (src/port/os/os.cpp). No game code calls it: every
 * function is decompiled. */
void fzgx_not_decompiled(const char* name, const char* module, unsigned address);

/* Marks a place where the port deliberately differs from the original program. */
#define PORT_NOTE(text)

/* Original source location of a function. Not used by the code: each decompiled function carries the permanent
 * comment marker @orig <module> 0x<address> right above it instead (docs/CODING.md). */
#define ORIG(module, address)

/* Assertion as used by the original code: OSPanic with this file and the given line on failure. The line is written
 * as a number at the call (never __LINE__), so that a comment added above the call does not change the code. */
#define GAME_ASSERT_LINE(cond, line, msg)            \
    do {                                             \
        if (!(cond)) OSPanic(__FILE__, (line), msg); \
    } while (0)

/* OSPanic with the original file name and line (asserts must report what the original reported). */
#define GAME_PANIC_AT(file, line, msg) OSPanic((file), (line), (msg))

/* PowerPC cntlzw: number of leading zero bits of a 32-bit value, 32 for 0. */
static inline s32 ppc_cntlzw(u32 x) {
#if defined(__GNUC__) || defined(__clang__)
    return x ? __builtin_clz(x) : 32;
#else
    s32 n = 0;
    if (x == 0) return 32;
    while (!(x & 0x80000000u)) {
        x <<= 1;
        n++;
    }
    return n;
#endif
}

/* PowerPC fctiwz: rounds toward zero to s32 and saturates (NaN gives INT_MIN), where a C conversion of an
 * out-of-range or NaN value is undefined. */
static inline s32 ppc_fctiwz(f64 x) {
    if (x != x) return (s32)0x80000000u;
    if (x >= 2147483647.0) return 0x7FFFFFFF;
    if (x <= -2147483648.0) return (s32)0x80000000u;
    return (s32)x;
}

/* The PowerPC fused multiply-add family: the product is not rounded, the result is rounded once (fmadds,
 * fmsubs, fnmadds, fnmsubs and the paired-single ps_madd, ps_msub, ps_nmadd, ps_nmsub per element). Game code
 * writes them where the original's assembly has them, so that float results are the console's to the last bit
 * (docs/FLOATS.md; the operand order is the instruction's: frA * frC +- frB). The negated forms negate the
 * fused result, as the console does (the sign of a zero result follows from that). */
static inline f32 ppc_fmadds(f32 a, f32 c, f32 b) { return fmaf(a, c, b); }    /* a * c + b */
static inline f32 ppc_fmsubs(f32 a, f32 c, f32 b) { return fmaf(a, c, -b); }   /* a * c - b */
static inline f32 ppc_fnmadds(f32 a, f32 c, f32 b) { return -fmaf(a, c, b); }  /* -(a * c + b) */
static inline f32 ppc_fnmsubs(f32 a, f32 c, f32 b) { return -fmaf(a, c, -b); } /* -(a * c - b) = b - a * c */
static inline f64 ppc_fmadd(f64 a, f64 c, f64 b) { return fma(a, c, b); }
/* Double-precision fused multiply-subtract like the console instruction fmsub: a * c - b with the
 * product not rounded and one rounding of the result. */
static inline f64 ppc_fmsub(f64 a, f64 c, f64 b) { return fma(a, c, -b); }
/* Like the console instruction fnmadd: -(a * c + b), with the product not rounded and one rounding. */
static inline f64 ppc_fnmadd(f64 a, f64 c, f64 b) { return -fma(a, c, b); }
/* Like the console instruction fnmsub: b - a * c, with the product not rounded and one rounding. */
static inline f64 ppc_fnmsub(f64 a, f64 c, f64 b) { return -fma(a, c, -b); }
/* x * x + y * y + z * z and ax * bx + ay * by + az * bz as the console's compiler computes them (fmuls, then two
 * fmadds). */
static inline f32 ppc_len2(f32 x, f32 y, f32 z) { return ppc_fmadds(z, z, ppc_fmadds(y, y, x * x)); }
/* Dot product of two 3D vectors, computed as the console code does it: one multiply, then two fused
 * multiply-adds. */
static inline f32 ppc_dot3(f32 ax, f32 ay, f32 az, f32 bx, f32 by, f32 bz) {
    return ppc_fmadds(az, bz, ppc_fmadds(ay, by, ax * bx));
}

/* The console's estimate instructions and single-precision operations on doubles (docs/FLOATS.md; the
 * estimate tables are the Dolphin emulator's measurements, third_party/gekko_estimates). */
#include "../../third_party/gekko_estimates/gekko_estimates.h"
/* frsqrte / ps_rsqrte: the hardware's estimate of 1 / sqrt(x) (about 12 bits; a double with more bits than a float,
 * kept in full by the register until a single-precision instruction uses it). */
static inline f64 ppc_frsqrte(f64 x) { return gekko_frsqrte(x); }
/* fres / ps_res: the hardware's estimate of 1 / x. */
static inline f64 ppc_fres(f64 x) { return gekko_fres(x); }
/* The float nearest to hi + lo, where hi is that sum rounded to double and lo the rounding error: rounding to double
 * "to odd" first makes the second rounding (to float) exact. */
static inline f32 ppc_f32_round_odd(f64 hi, f64 lo) {
    u64 bits;

    if (lo != 0.0 && isfinite(hi)) {
        memcpy(&bits, &hi, sizeof(bits));
        if ((bits & 1) == 0) {
            hi = nextafter(hi, (lo > 0.0) ? INFINITY : -INFINITY);
        }
    }
    return (f32)hi;
}
/* The float nearest to the exact sum a + b of two doubles (one rounding; (f32)(a + b) rounds twice). */
static inline f32 ppc_f32_sum_once(f64 a, f64 b) {
    f64 s = a + b;
    f64 bv = s - a;

    return ppc_f32_round_odd(s, (a - (s - bv)) + (b - bv)); /* TwoSum: a + b == s + error exactly */
}
/* fmuls (and the ps_mul lanes) with an operand that is a double, not a float (an frsqrte / fres estimate): the
 * multiplier rounds frC to 25 bits, multiplies exactly and rounds the product once to single precision. With two
 * floats this is a plain a * c. */
static inline f32 ppc_fmuls_d(f64 a, f64 c) {
    f64 c25 = gekko_round_frc(c);
    f64 p = a * c25;

    return ppc_f32_round_odd(p, fma(a, c25, -p));
}
/* fmadds / fmsubs whose addend frB holds a double (an exact double-precision product, mathutil_quat_mult): the
 * product a * c plus b, rounded once to single precision. */
static inline f32 ppc_fmadds_d(f32 a, f32 c, f64 b) { return ppc_f32_sum_once((f64)a * c, b); }
/* a * c - b with one rounding to f32, where b is an unrounded double product; used by the cross-product
 * part of mathutil_quat_mult. */
static inline f32 ppc_fmsubs_d(f32 a, f32 c, f64 b) { return ppc_f32_sum_once((f64)a * c, -b); }
/* sqrt(x) of the console's C library (MSL math.h), which CodeWarrior inlines into main.dol's code: the estimate
 * frsqrte refined by four Newton steps in double precision, guess = 0.5 * guess * (3 - x * guess * guess) (the last
 * factor fused: fnmsub), then x * guess; 0 for 0 and MSL's NaN for anything else that is not positive. It can differ
 * from the host's sqrt in the last bit. The fused-operation count (docs/FLOATS.md) counts it as four. */
static inline f64 ppc_msl_sqrt(f64 x) {
    f64 guess;
    s32 i;

    if (!(x > 0.0)) {
        u32 nan_bits = 0x7FFFFFFFu; /* __float_nan */
        f32 nan_value;

        memcpy(&nan_value, &nan_bits, sizeof(nan_value));
        return (x == 0.0) ? 0.0 : (f64)nan_value;
    }
    guess = ppc_frsqrte(x);
    for (i = 0; i < 4; i++) {
        guess = (0.5 * guess) * ppc_fnmsub(x, guess * guess, 3.0);
    }
    return x * guess;
}

#ifndef MIN
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#endif

/* Byte-order helpers for parsing big-endian data read from disc files. */
static inline u16 read_be_u16(const void* p) {
    const u8* b = (const u8*)p;
    return (u16)((b[0] << 8) | b[1]);
}
/* Reads a big-endian u32 from the 4 bytes at p (disc file data such as archives and models). */
static inline u32 read_be_u32(const void* p) {
    const u8* b = (const u8*)p;
    return ((u32)b[0] << 24) | ((u32)b[1] << 16) | ((u32)b[2] << 8) | b[3];
}
/* Reads a big-endian s16 from the 2 bytes at p (disc file data). */
static inline s16 read_be_s16(const void* p) { return (s16)read_be_u16(p); }
/* Reads a big-endian s32 from the 4 bytes at p (disc file data). */
static inline s32 read_be_s32(const void* p) { return (s32)read_be_u32(p); }
/* Reads a big-endian f32 from the 4 bytes at p (disc file data such as models, sound voices and
 * interview data). */
static inline f32 read_be_f32(const void* p) {
    union {
        u32 u;
        f32 f;
    } v;
    v.u = read_be_u32(p);
    return v.f;
}

#endif
