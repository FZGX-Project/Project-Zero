/* msl_math.h - the double-precision math functions of the console's C library (Metrowerks MSL, fdlibm-based) that
 * main.dol links and the game calls: acos, sin, cos, pow, log, log10 and the float wrappers. They are part of main.dol
 * like the rest of the program and give the console's results to the last bit (the host's C library computes the same
 * functions with other algorithms and can differ by a unit in the last place; docs/FLOATS.md). Game code calls
 * these instead of the host's acos / sin / cos / pow / log / log10.
 * Used by msl_math.c, mathutil.c, the sasnd files, steer_force.c, main.rel and tests/game/test_msl_math.c. */
/* Subsystem document: docs/game/support.md */
#ifndef FZGX_DOL_MSL_MATH_H
#define FZGX_DOL_MSL_MATH_H

#include "game.h"

/* MSL's errno (set to EDOM = 33 by log, log10 and pow; nothing reads it) */
extern s32 g_msl_errno;

f64 msl_ieee754_acos(f64 x);
f64 msl_ieee754_log(f64 x);
f64 msl_ieee754_log10(f64 x);
f64 msl_ieee754_pow(f64 x, f64 y);
s32 msl_ieee754_rem_pio2(f64 x, f64* y);
f64 msl_kernel_cos(f64 x, f64 y);
s32 msl_kernel_rem_pio2(const f64* x, f64* y, s32 e0, s32 nx, s32 prec, const s32* ipio2);
f64 msl_kernel_sin(f64 x, f64 y, s32 iy);
f64 msl_cos(f64 x);
f64 msl_sin(f64 x);
f64 msl_acos(f64 x);
f64 msl_log(f64 x);
f64 msl_log10(f64 x);
f64 msl_pow(f64 x, f64 y);
f32 msl_powf(f32 x, f32 y);
f32 msl_sinf(f32 x);
f32 msl_cosf(f32 x);

#endif
