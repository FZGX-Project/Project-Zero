/* mathutil.c - the engine math library of main.dol (0x8006CFF8-0x8006F038): GQR set-up, the
 * hand-written paired-single block 0x8006D044-0x8006E5FC (square roots that test the FPSCR result
 * class, table sine/cosine/tangent/arctangent of 16-bit angles, vector helpers, matrix A / matrix B /
 * matrix stack in the locked cache, transforms, rotations, quaternion helpers) and the C functions
 * after it (quaternions, Euler angles); see mathutil.h.
 * Paired-single code is written as scalar C in the original order of the operations. Every fused
 * multiply-add of the original (fmadds, fmsubs, fnmadds, fnmsubs, each lane of ps_madd, ps_madds0/1,
 * ps_nmadd, and the ones CodeWarrior contracted in the compiled functions) is a ppc_fmadds & co. of game.h
 * (rounded once, as on the console), also where a lane multiplies by the constant 1 or 0; everything else
 * is plain arithmetic (the game code is built with -ffp-contract=off). The reciprocal square root is the
 * console's: the hardware estimate frsqrte and two Newton steps (docs/FLOATS.md). Code that
 * several entries share (a subroutine called with bl, a tail other entries branch into) is a function with
 * its own @orig marker. */
/* Subsystem document: docs/game/support.md */
/* clang-format off */
#include <float.h>
#include "game.h"
#include "dol/mathutil.h"
#include "dol/msl_math.h"
#include "dol/main_data.h"
/* clang-format on */

/* One straight segment of the arctangent table: the angle of the tangent t is t * slope + offset. */
typedef struct MathutilAtanSegment {
    /* 0x0 */ f32 slope;
    /* 0x4 */ f32 offset;
} MathutilAtanSegment; /* size = 0x8 */

/* s_sin_table, s_tan_table, s_atan_table (.data, main.dol 0x80132820-0x8015A860) */
#include "dol/mathutil_tables.inc"

/* The NaN the routines return for a NaN argument (main.dol 0x8006D044 loads this word). */
#define MATHUTIL_NAN_BITS 0x7FFF0000u

/* The NaN (MATHUTIL_NAN_BITS) the routines return for a NaN argument. */
static inline f32 mathutil_nan(void) {
    u32 bits = MATHUTIL_NAN_BITS;
    f32 f;

    memcpy(&f, &bits, sizeof(f));
    return f;
}

/* The argument classes the hand-written routines tell apart. They copy the FPSCR result flags of
 * their argument (FPRF, set by frsp/fmuls) into condition registers with mcrfs: "?" (NaN or
 * infinity), the class bit C (+-0 is "=", denormals have C set) and "<" / ">". */
typedef enum MathutilFpClass {
    MATHUTIL_FP_POS_NORMAL, /* > 0 and normal: the only class that is computed */
    MATHUTIL_FP_POS_INF,
    MATHUTIL_FP_NEG_INF,
    MATHUTIL_FP_NAN,
    MATHUTIL_FP_OTHER, /* +-0, denormals and negative normal numbers */
} MathutilFpClass;

/* Sorts a float into the classes the math routines check: NaN, +/- infinity, positive normal, other. */
static inline MathutilFpClass mathutil_fp_class(f32 x) {
    switch (fpclassify(x)) {
        case FP_NAN:
            return MATHUTIL_FP_NAN;
        case FP_INFINITE:
            return (x > 0.0f) ? MATHUTIL_FP_POS_INF : MATHUTIL_FP_NEG_INF;
        case FP_NORMAL:
            return (x > 0.0f) ? MATHUTIL_FP_POS_NORMAL : MATHUTIL_FP_OTHER;
        default:
            return MATHUTIL_FP_OTHER;
    }
}

/* 1 / sqrt(x) as the console computes it: the hardware estimate frsqrte (a double with more bits than a float,
 * third_party/gekko_estimates) refined by two Newton steps y * (1.5 - 0.5 * x * y * y), every step rounded as on
 * the console (the first multiply rounds the estimate to 25 bits as its frC operand; docs/FLOATS.md).
 * x = 0 gives a NaN (frsqrte(0) = inf), a negative x a NaN; the callers test their argument, except the ones noted.
 * The code of the subroutine at 0x8006D088; mathutil_vec_normalize_len has its own copy of it. */
static inline f32 mathutil_rsqrt_steps(f32 x) {
    const f32 half = 0.5f;                       /* the locked cache constant at 0x1A0 */
    const f32 three_halves = half + half + half; /* fadds f3, f2, f2; fadds f3, f3, f2 */
    const f32 hx = half * x;                     /* fmuls f4, f2, f1 */
    const f64 est = ppc_frsqrte(x);              /* frsqrte f1, f1 */
    f32 t;
    f32 y;

    t = ppc_fmuls_d(est, est); /* fmuls f5, f1, f1 */
    t = ppc_fnmsubs(t, hx, three_halves);
    y = ppc_fmuls_d(est, t); /* fmuls f1, f1, f5 */
    t = y * y;
    t = ppc_fnmsubs(t, hx, three_halves);
    return y * t;
}

/* The subroutine of the hand-written block that the entries below call with bl (it takes 0.5 in f2 from its
 * callers). */
/* @orig main 0x8006D088 */
static f32 mathutil_rsqrt_newton(f32 x) { return mathutil_rsqrt_steps(x); }

static s16 mathutil_atan_finish(f32 t, BOOL swapped, BOOL mirror, BOOL negative);

/* 3x4 identity (the stores of 0x8006D758 / 0x8006D784, written through paired singles). */
static inline void mathutil_identity(MtxPtr m) {
    m[0][0] = 1.0f;
    m[0][1] = 0.0f;
    m[0][2] = 0.0f;
    m[0][3] = 0.0f;
    m[1][0] = 0.0f;
    m[1][1] = 1.0f;
    m[1][2] = 0.0f;
    m[1][3] = 0.0f;
    m[2][0] = 0.0f;
    m[2][1] = 0.0f;
    m[2][2] = 1.0f;
    m[2][3] = 0.0f;
}

/* Row `r` of a 3x4 matrix times (x, y, z, w) as the hand-written transforms compute it: the pair (r0 * x, r1 * y),
 * fused with the pair (r2, r3) * (z, w) (ps_madd: r2 * z + r0 * x and r3 * w + r1 * y), then the two halves summed
 * (ps_sum0 / ps_sum1). For a point or a translation w is 1. */
static inline f32 mathutil_row_tf(const f32* r, f32 x, f32 y, f32 z, f32 w) {
    return ppc_fmadds(r[2], z, r[0] * x) + ppc_fmadds(r[3], w, r[1] * y);
}

/* Sets the paired-single quantization registers that psq_l/psq_st use all over the game: GQR0, GQR6
 * and GQR7 float, GQR2 u8, GQR3 u16, GQR4 s8, GQR5 s16 (unscaled, the same for loads and stores).
 * port: nothing to do natively - every quantized load or store is written as an explicit conversion. */
/* @orig main 0x8006CFF8 */
void mathutil_init(void) { PORT_NOTE("GQR set-up (mtspr GQR0, GQR2-GQR7) not needed natively"); }

/* Square root of `x`: +inf for +inf, a NaN for a NaN and 0 for everything that is not a positive
 * normal number (zero, denormals, negative numbers, -inf). */
/* @orig main 0x8006D0B4 */
f32 mathutil_sqrt(f32 x) {
    switch (mathutil_fp_class(x)) {
        case MATHUTIL_FP_POS_NORMAL:
            return mathutil_rsqrt_newton(x) * x; /* x times its reciprocal square root */
        case MATHUTIL_FP_POS_INF:
            return INFINITY;
        case MATHUTIL_FP_NAN:
            return mathutil_nan();
        default:
            return 0.0f;
    }
}

/* 1 / sqrt(x): 0 for +inf, a NaN for a NaN and +inf for everything that is not a positive normal
 * number (zero, denormals, negative numbers, -inf). */
/* @orig main 0x8006D0E8 */
f32 mathutil_rsqrt(f32 x) {
    switch (mathutil_fp_class(x)) {
        case MATHUTIL_FP_POS_NORMAL:
            return mathutil_rsqrt_newton(x);
        case MATHUTIL_FP_POS_INF:
            return 0.0f;
        case MATHUTIL_FP_NAN:
            return mathutil_nan();
        default:
            return INFINITY;
    }
}

/* 1 / sqrt(x), and sqrt(x) in *sqrt_out. For every argument that is not a positive normal number the
 * results are fixed: NaN gives NaN for both; -inf gives sqrt +inf and 0; +inf, zero, denormals and
 * negative numbers give sqrt 0 and +inf (for +inf as in the original, which returns the results of
 * -inf the other way round). */
/* @orig main 0x8006D118 */
f32 mathutil_rsqrt_and_sqrt(f32 x, f32* sqrt_out) {
    f32 inv;

    switch (mathutil_fp_class(x)) {
        case MATHUTIL_FP_POS_NORMAL:
            inv = mathutil_rsqrt_newton(x);
            *sqrt_out = inv * x;
            return inv;
        case MATHUTIL_FP_NEG_INF:
            *sqrt_out = INFINITY;
            return 0.0f;
        case MATHUTIL_FP_NAN:
            *sqrt_out = mathutil_nan();
            return mathutil_nan();
        default:
            *sqrt_out = 0.0f;
            return INFINITY;
    }
}

/* Sine of a 16-bit angle (only the low 16 bits count), from the quarter-wave table. */
/* @orig main 0x8006D188 */
f32 mathutil_sin(s16 angle) {
    u32 a = (u16)angle;
    u32 i = a & 0x3FFF;
    f32 s;

    if (a & 0x4000) {
        i = 0x4000 - i;
    }
    s = s_sin_table[i];
    if (a & 0x8000) {
        s = -s;
    }
    return s;
}

/* Sine and cosine of a 16-bit angle (main.dol 0x8006D1C8, the common part of the next three entries).
 * The quadrant bits 0x8000 / 0x4000 mirror the index and give the signs (the original negates with
 * fnabs, the same as a negation for the non-negative table entries). */
static inline MathutilSinCos mathutil_sin_cos_lookup(s16 angle) {
    u32 a = (u16)angle;
    u32 i = a & 0x3FFF;
    MathutilSinCos r;

    if (a & 0x4000) {
        i = 0x4000 - i;
    }
    r.sin = s_sin_table[i];
    r.cos = s_sin_table[0x4000 - i];
    if (a & 0x8000) {
        r.sin = -r.sin;
    }
    if (((a >> 15) ^ (a >> 14)) & 1) {
        r.cos = -r.cos;
    }
    return r;
}

/* sin_cos[0] = sine, sin_cos[1] = cosine of `angle` (falls into the next entry on the console). */
/* @orig main 0x8006D1B8 */
void mathutil_sin_cos_v(s16 angle, f32 sin_cos[2]) { mathutil_sin_cos(angle, &sin_cos[0], &sin_cos[1]); }

/* Sine and cosine of `angle`. */
/* @orig main 0x8006D1BC */
void mathutil_sin_cos(s16 angle, f32* sin_out, f32* cos_out) {
    MathutilSinCos r = mathutil_sin_cos_lookup(angle);

    *sin_out = r.sin;
    *cos_out = r.cos;
}

/* Sine and cosine of `angle` returned in registers (f1, f2): the entry the rotation routines use. */
/* @orig main 0x8006D1C4 */
MathutilSinCos mathutil_sin_cos_pair(s16 angle) { return mathutil_sin_cos_lookup(angle); }

/* Tangent of a 16-bit angle (period 0x8000; +90 and -90 degrees both give -inf). */
/* @orig main 0x8006D21C */
f32 mathutil_tan(s16 angle) {
    u32 a = (u16)angle;
    u32 i = a & 0x3FFF;

    if (a & 0x4000) {
        return -s_tan_table[0x4000 - i]; /* fnabs */
    }
    return s_tan_table[i];
}

/* main.dol 0x8006D3B4: 45 degrees in the quadrant given by the signs (|y| == |x|, both infinite, or
 * |x| == 1 for mathutil_atan). */
static inline s16 mathutil_atan_diagonal(BOOL mirror, BOOL negative) {
    return (s16)((negative ? 0x8000 : 0) | (mirror ? 0x4000 : 0) | 0x2000);
}

/* Angle of the vector (x, y) as a 16-bit angle (atan2(y, x)); 0 when both are zero or one is a NaN.
 * The infinite cases keep the original's choices: (finite, +-inf) gives 0 or -0x8000 (from the sign
 * difference, also -0x8000 for a negative y and x = +inf) and (+-inf, finite) gives +-0x4000 (from
 * the sign difference, not the sign of y). "Negative" is the FPSCR "<" flag: -0 counts as positive. */
/* @orig main 0x8006D24C */
s16 mathutil_atan2(f32 y, f32 x) {
    BOOL y_neg = y < 0.0f;
    BOOL x_neg = x < 0.0f;
    BOOL y_special = isnan(y) || isinf(y);
    BOOL x_special = isnan(x) || isinf(x);
    f32 ax;
    f32 ay;

    if (x_special || y_special) {
        if (isnan(x) || isnan(y)) {
            return 0;
        }
        if (!x_special) {
            return (y_neg != x_neg) ? -0x4000 : 0x4000;
        }
        if (!y_special) {
            return (y_neg != x_neg) ? -0x8000 : 0;
        }
        return mathutil_atan_diagonal(y_neg != x_neg, y_neg);
    }
    if (x == 0.0f && y == 0.0f) {
        return 0;
    }
    ax = fabsf(x);
    ay = fabsf(y);
    if (ax == ay) {
        return mathutil_atan_diagonal(y_neg != x_neg, y_neg);
    }
    if (ax > ay) {
        return mathutil_atan_finish(ay / ax, FALSE, y_neg != x_neg, y_neg);
    }
    return mathutil_atan_finish(ax / ay, TRUE, y_neg != x_neg, y_neg);
}

/* Arctangent of `x` as a 16-bit angle (-0x4000..0x4000); 0 for a NaN. */
/* @orig main 0x8006D2AC */
s16 mathutil_atan(f32 x) {
    BOOL neg = x < 0.0f;
    f32 ax;

    if (isnan(x)) {
        return 0;
    }
    if (isinf(x)) {
        /* port: the original takes this sign from x xor the "<" bit of condition register field 7,
         * which this entry does not set (the caller's value; compiled callers leave it clear) */
        return neg ? -0x4000 : 0x4000;
    }
    if (x == 0.0f) {
        return 0;
    }
    ax = fabsf(x);
    if (ax == 1.0f) {
        return mathutil_atan_diagonal(neg, neg);
    }
    if (ax < 1.0f) {
        return mathutil_atan_finish(ax, FALSE, neg, neg);
    }
    return mathutil_atan_finish(1.0f / ax, TRUE, neg, neg);
}

/* The angle of the tangent t (0 <= t < 1) from the segment table, rounded to an
 * integer, then mirrored: `swapped` 0x4000 - a (t was the reciprocal of the tangent), `mirror`
 * 0x8000 - a (the two signs differ), `negative` - 0x8000 (the first argument is negative). The tail of
 * mathutil_atan that mathutil_atan2 branches into. */
/* @orig main 0x8006D2F0 */
static s16 mathutil_atan_finish(f32 t, BOOL swapped, BOOL mirror, BOOL negative) {
    /* index: t * 32768 truncated, in steps of 8 (the original shifts the mantissa of t; 0 below 2^-15) */
    const MathutilAtanSegment* seg = &s_atan_table[((u32)(t * 32768.0f) >> 3) & 0xFFF];
    s32 a = (s32)lrintf(ppc_fmadds(t, seg->slope, seg->offset)); /* fmadds, fctiw (round to nearest) */

    if (swapped) {
        a = 0x4000 - a;
    }
    if (mirror) {
        a = 0x8000 - a;
    }
    if (negative) {
        a -= 0x8000;
    }
    return (s16)a;
}

/* Arcsine of `x` as a 16-bit angle: +-0x4000 for |x| > 1 and where cos is too small to divide by. */
/* @orig main 0x8006D3D0 */
s16 mathutil_asin(f32 x) {
    f32 c;

    if (fabs(x) > 1.0) {
        if (x > 0.0f) {
            return 0x4000;
        }
        return -0x4000;
    }
    c = mathutil_sqrt(1.0f - x * x);
    if (c > FLT_EPSILON) {
        return mathutil_atan(x / c);
    }
    if (x > 0.0f) {
        return 0x4000;
    }
    return -0x4000;
}

/* Arccosine of `x` as a 16-bit angle: 0 or -0x8000 for |x| > 1. (The original inlines
 * mathutil_asin, whose own |x| > 1 test can no longer be true.) */
/* @orig main 0x8006D46C */
s16 mathutil_acos(f32 x) {
    if (fabs(x) > 1.0) {
        if (x > 0.0f) {
            return 0;
        }
        return -0x8000;
    }
    return (s16)(0x4000 - mathutil_asin(x));
}

/* dot(a, b) / (|a| |b|), the cosine of the angle between a and b, with the argument of the square
 * root tested: 0 when |a|^2 |b|^2 is zero, denormal or negative, +inf / NaN when it is +inf / NaN. */
/* @orig main 0x8006D534 */
f32 mathutil_vec_dot_normalized_safe(const Vec* a, const Vec* b) {
    f32 aa;
    f32 bb;
    f32 ab;
    f32 m;

    aa = a->x * a->x;
    bb = b->x * b->x;
    ab = a->x * b->x;
    aa = ppc_fmadds(a->y, a->y, aa);
    bb = ppc_fmadds(b->y, b->y, bb);
    ab = ppc_fmadds(a->y, b->y, ab);
    aa = ppc_fmadds(a->z, a->z, aa);
    bb = ppc_fmadds(b->z, b->z, bb);
    ab = ppc_fmadds(a->z, b->z, ab);
    m = aa * bb;
    switch (mathutil_fp_class(m)) {
        case MATHUTIL_FP_POS_NORMAL:
            return mathutil_rsqrt_newton(m) * ab;
        case MATHUTIL_FP_POS_INF:
            return INFINITY;
        case MATHUTIL_FP_NAN:
            return mathutil_nan();
        default:
            return 0.0f;
    }
}

/* out = a + t * (b - a), component by component (out may be a or b). */
/* @orig main 0x8006D5A4 */
void mathutil_vec_lerp(f32 t, const Vec* a, const Vec* b, Vec* out) {
    f32 from;

    from = a->x;
    out->x = from + t * (b->x - from);
    from = a->y;
    out->y = from + t * (b->y - from);
    from = a->z;
    out->z = from + t * (b->z - from);
}

/* dst = src scaled to length `len`; dst = 0 when the squared length of src is not a positive normal
 * number. */
/* @orig main 0x8006D5F0 */
void mathutil_vec_set_len(const Vec* src, Vec* dst, f32 len) {
    f32 x = src->x;
    f32 y = src->y;
    f32 z = src->z;
    f32 len2;
    f32 scale;

    len2 = x * x;
    len2 = ppc_fmadds(y, y, len2);
    len2 = ppc_fmadds(z, z, len2);
    if (mathutil_fp_class(len2) != MATHUTIL_FP_POS_NORMAL) {
        dst->x = 0.0f;
        dst->y = 0.0f;
        dst->z = 0.0f;
        return;
    }
    scale = mathutil_rsqrt_newton(len2) * len;
    dst->x = x * scale;
    dst->y = y * scale;
    dst->z = z * scale;
}

/* Normalizes `v` and returns its former length; when the squared length is not a positive normal
 * number `v` becomes 0 and the result is 0. */
/* @orig main 0x8006D668 */
f32 mathutil_vec_normalize_len(Vec* v) {
    f32 x = v->x;
    f32 y = v->y;
    f32 z = v->z;
    f32 len2;
    f32 inv;

    len2 = x * x;
    len2 = ppc_fmadds(y, y, len2);
    len2 = ppc_fmadds(z, z, len2);
    if (mathutil_fp_class(len2) != MATHUTIL_FP_POS_NORMAL) {
        v->x = 0.0f;
        v->y = 0.0f;
        v->z = 0.0f;
        return 0.0f;
    }
    inv = mathutil_rsqrt_steps(len2); /* the console's own copy of 0x8006D088 */
    v->x = x * inv;
    v->y = y * inv;
    v->z = z * inv;
    return inv * len2;
}

/* dot(a, b) / (|a| |b|) without any test of the arguments. */
/* @orig main 0x8006D6FC */
f32 mathutil_vec_dot_normalized(const Vec* a, const Vec* b) {
    f32 aa;
    f32 bb;
    f32 ab;

    aa = a->x * a->x;
    bb = b->x * b->x;
    ab = a->x * b->x;
    aa = ppc_fmadds(a->y, a->y, aa);
    bb = ppc_fmadds(b->y, b->y, bb);
    ab = ppc_fmadds(a->y, b->y, ab);
    aa = ppc_fmadds(a->z, a->z, aa);
    bb = ppc_fmadds(b->z, b->z, bb);
    ab = ppc_fmadds(a->z, b->z, ab);
    return mathutil_rsqrt_newton(aa * bb) * ab;
}

/* Matrix A = identity. */
/* @orig main 0x8006D758 */
void mathutil_mtxA_from_identity(void) { mathutil_identity(mathutil_scratch()->mtxa); }

/* m = identity. */
/* @orig main 0x8006D784 */
void mathutil_mtx_from_identity(Mtx m) { mathutil_identity(m); }

/* The 3x3 part of matrix A = identity; the translation column is kept. */
/* @orig main 0x8006D7B0 */
void mathutil_mtxA_sq_from_identity(void) {
    MtxPtr m = mathutil_scratch()->mtxa;

    m[0][0] = 1.0f;
    m[0][1] = 0.0f;
    m[0][2] = 0.0f;
    m[1][0] = 0.0f;
    m[1][1] = 1.0f;
    m[1][2] = 0.0f;
    m[2][0] = 0.0f;
    m[2][1] = 0.0f;
    m[2][2] = 1.0f;
}

/* Matrix A = translation by `v` (falls into the next entry on the console). */
/* @orig main 0x8006D7DC */
void mathutil_mtxA_from_translate(const Vec* v) { mathutil_mtxA_from_translate_xyz(v->x, v->y, v->z); }

/* Matrix A = translation by (x, y, z). */
/* @orig main 0x8006D7F4 */
void mathutil_mtxA_from_translate_xyz(f32 x, f32 y, f32 z) {
    MtxPtr m = mathutil_scratch()->mtxa;

    m[2][0] = 0.0f;
    m[2][1] = 0.0f;
    m[0][2] = 0.0f;
    m[0][3] = x;
    m[1][2] = 0.0f;
    m[1][3] = y;
    m[2][2] = 1.0f;
    m[2][3] = z;
    m[1][0] = 0.0f;
    m[1][1] = 1.0f;
    m[0][0] = 1.0f;
    m[0][1] = 0.0f;
}

/* Matrix A = scale by `s`. An entry of the hand-written block without a symbol (inside
 * mathutil_mtxA_from_translate_xyz's range in the function database); nothing in the game calls it. */
/* @orig main 0x8006D830 */
void mathutil_mtxA_from_scale(const Vec* s) { mathutil_mtxA_from_scale_xyz(s->x, s->y, s->z); }

/* Matrix A = uniform scale by `s`. */
/* @orig main 0x8006D848 */
void mathutil_mtxA_from_scale_s(f32 s) { mathutil_mtxA_from_scale_xyz(s, s, s); }

/* Matrix A = scale by (x, y, z). */
/* @orig main 0x8006D860 */
void mathutil_mtxA_from_scale_xyz(f32 x, f32 y, f32 z) {
    MtxPtr m = mathutil_scratch()->mtxa;

    m[0][2] = 0.0f;
    m[0][3] = 0.0f;
    m[1][2] = 0.0f;
    m[1][3] = 0.0f;
    m[2][0] = 0.0f;
    m[2][1] = 0.0f;
    m[0][0] = x;
    m[0][1] = 0.0f;
    m[1][0] = 0.0f;
    m[1][1] = y;
    m[2][2] = z;
    m[2][3] = 0.0f;
}

/* Matrix A = rotation by `angle` about X. */
/* @orig main 0x8006D890 */
void mathutil_mtxA_from_rotate_x(s16 angle) {
    MathutilSinCos sc = mathutil_sin_cos_pair(angle);

    mathutil_mtxA_from_rotate_x_sin_cos(sc.sin, sc.cos);
}

/* Matrix A = rotation about X with the given sine and cosine. */
/* @orig main 0x8006D89C */
void mathutil_mtxA_from_rotate_x_sin_cos(f32 sin_val, f32 cos_val) {
    MtxPtr m = mathutil_scratch()->mtxa;

    m[0][0] = 1.0f;
    m[0][1] = 0.0f;
    m[0][2] = 0.0f;
    m[0][3] = 0.0f;
    m[1][2] = -sin_val;
    m[1][3] = 0.0f;
    m[1][0] = 0.0f;
    m[1][1] = cos_val;
    m[2][0] = 0.0f;
    m[2][1] = sin_val;
    m[2][2] = cos_val;
    m[2][3] = 0.0f;
}

/* Matrix A = rotation by `angle` about Y. */
/* @orig main 0x8006D8D8 */
void mathutil_mtxA_from_rotate_y(s16 angle) {
    MathutilSinCos sc = mathutil_sin_cos_pair(angle);

    mathutil_mtxA_from_rotate_y_sin_cos(sc.sin, sc.cos);
}

/* Matrix A = rotation about Y with the given sine and cosine. */
/* @orig main 0x8006D8E4 */
void mathutil_mtxA_from_rotate_y_sin_cos(f32 sin_val, f32 cos_val) {
    MtxPtr m = mathutil_scratch()->mtxa;

    m[0][0] = cos_val;
    m[0][1] = 0.0f;
    m[0][2] = sin_val;
    m[0][3] = 0.0f;
    m[1][0] = 0.0f;
    m[1][1] = 1.0f;
    m[1][2] = 0.0f;
    m[1][3] = 0.0f;
    m[2][0] = -sin_val;
    m[2][1] = 0.0f;
    m[2][2] = cos_val;
    m[2][3] = 0.0f;
}

/* Matrix A = rotation by `angle` about Z. */
/* @orig main 0x8006D91C */
void mathutil_mtxA_from_rotate_z(s16 angle) {
    MathutilSinCos sc = mathutil_sin_cos_pair(angle);
    MtxPtr m = mathutil_scratch()->mtxa;

    m[0][0] = sc.cos;
    m[0][1] = -sc.sin;
    m[0][2] = 0.0f;
    m[0][3] = 0.0f;
    m[1][0] = sc.sin;
    m[1][1] = sc.cos;
    m[1][2] = 0.0f;
    m[1][3] = 0.0f;
    m[2][0] = 0.0f;
    m[2][1] = 0.0f;
    m[2][2] = 1.0f;
    m[2][3] = 0.0f;
}

/* --- part 2: 0x8006D95C-0x8006E1B0 ------------------------------------------------------------------
 * Matrix A / matrix B / matrix stack routines of the hand-written block. The paired-single pairs are
 * written as two scalar operations each; a fused pair multiply-add with the constant factor 1 (pair
 * (z, 1) or (0, 1)) is written as a plain addition, which rounds the same way. */

/* The 3x3 part of matrix A = rotation by `angle` about Y; the translation column is kept. */
/* @orig main 0x8006D95C */
void mathutil_mtxA_sq_from_rotate_y(s16 angle) {
    MathutilSinCos sc = mathutil_sin_cos_pair(angle);
    MtxPtr m = mathutil_scratch()->mtxa;

    m[0][0] = sc.cos;
    m[0][1] = 0.0f;
    m[0][2] = sc.sin;
    m[1][0] = 0.0f;
    m[1][1] = 1.0f;
    m[1][2] = 0.0f;
    m[2][0] = -sc.sin;
    m[2][1] = 0.0f;
    m[2][2] = sc.cos;
}

/* The 3x3 part of matrix A = rotation by `angle` about Z; the translation column is kept. */
/* @orig main 0x8006D998 */
void mathutil_mtxA_sq_from_rotate_z(s16 angle) {
    MathutilSinCos sc = mathutil_sin_cos_pair(angle);
    MtxPtr m = mathutil_scratch()->mtxa;

    m[1][0] = sc.sin;
    m[1][1] = sc.cos;
    m[0][0] = sc.cos;
    m[0][1] = -sc.sin;
    m[0][2] = 0.0f;
    m[1][2] = 0.0f;
    m[2][0] = 0.0f;
    m[2][1] = 0.0f;
    m[2][2] = 1.0f;
}

/* Matrix A = matrix B * translation by `v` (the console loads v as the pairs (x, y), (z, 1) and joins
 * the next entry). */
/* @orig main 0x8006D9D8 */
void mathutil_mtxA_from_mtxB_translate(const Vec* v) { mathutil_mtxA_from_mtxB_translate_xyz(v->x, v->y, v->z); }

/* Matrix A = matrix B * translation by (x, y, z): the 3x3 part of B, and B's translation moved by
 * the transformed (x, y, z). */
/* @orig main 0x8006D9E8 */
void mathutil_mtxA_from_mtxB_translate_xyz(f32 x, f32 y, f32 z) {
    MathutilScratch* s = mathutil_scratch();
    MtxPtr a = s->mtxa;
    MtxPtr b = s->mtxb;

    a[0][0] = b[0][0];
    a[0][1] = b[0][1];
    a[0][2] = b[0][2];
    a[0][3] = mathutil_row_tf(b[0], x, y, z, 1.0f);
    a[1][0] = b[1][0];
    a[1][1] = b[1][1];
    a[1][2] = b[1][2];
    a[1][3] = mathutil_row_tf(b[1], x, y, z, 1.0f);
    a[2][0] = b[2][0];
    a[2][1] = b[2][1];
    a[2][2] = b[2][2];
    a[2][3] = mathutil_row_tf(b[2], x, y, z, 1.0f);
}

/* Normalizes the three columns (basis vectors) of the 3x3 part of matrix A. The squared lengths are
 * not tested: a zero column becomes NaN (on the console too, where frsqrte(0) = inf and the Newton
 * step gives NaN). */
/* @orig main 0x8006DA50 */
void mathutil_mtxA_normalize_basis(void) {
    MtxPtr m = mathutil_scratch()->mtxa;
    f32 len0;
    f32 len1;
    f32 len2;
    f32 inv0;
    f32 inv1;
    f32 inv2;

    len0 = m[0][0] * m[0][0];
    len1 = m[0][1] * m[0][1];
    len2 = m[0][2] * m[0][2];
    len0 = ppc_fmadds(m[1][0], m[1][0], len0);
    len1 = ppc_fmadds(m[1][1], m[1][1], len1);
    len2 = ppc_fmadds(m[1][2], m[1][2], len2);
    len0 = ppc_fmadds(m[2][0], m[2][0], len0);
    len1 = ppc_fmadds(m[2][1], m[2][1], len1);
    len2 = ppc_fmadds(m[2][2], m[2][2], len2);
    inv0 = mathutil_rsqrt_newton(len0);
    inv1 = mathutil_rsqrt_newton(len1);
    m[0][0] *= inv0;
    m[0][1] *= inv1;
    m[1][0] *= inv0;
    m[1][1] *= inv1;
    m[2][0] *= inv0;
    m[2][1] *= inv1;
    inv2 = mathutil_rsqrt_newton(len2);
    m[0][2] *= inv2;
    m[1][2] *= inv2;
    m[2][2] *= inv2;
}

/* Pushes matrix A onto the matrix stack (the stack grows down; there is no overflow check). */
/* @orig main 0x8006DAEC */
void mathutil_mtxA_push(void) {
    MathutilScratch* s = mathutil_scratch();
    Mtx* top = s->mtx_stack_top - 1;

    memcpy(*top, s->mtxa, sizeof(Mtx));
    s->mtx_stack_top = top;
}

/* Pops the top of the matrix stack into matrix A (no underflow check). */
/* @orig main 0x8006DB30 */
void mathutil_mtxA_pop(void) {
    MathutilScratch* s = mathutil_scratch();
    Mtx* top = s->mtx_stack_top;

    memcpy(s->mtxa, *top, sizeof(Mtx));
    s->mtx_stack_top = top + 1;
}

/* dst = matrix A. */
/* @orig main 0x8006DB74 */
void mathutil_mtxA_to_mtx(Mtx dst) { memcpy(dst, mathutil_scratch()->mtxa, sizeof(Mtx)); }

/* Matrix A = src. */
/* @orig main 0x8006DBAC */
void mathutil_mtxA_from_mtx(const Mtx src) { memcpy(mathutil_scratch()->mtxa, src, sizeof(Mtx)); }

/* Matrix A = the top of the matrix stack, which stays on the stack. */
/* @orig main 0x8006DBE4 */
void mathutil_mtxA_peek(void) {
    MathutilScratch* s = mathutil_scratch();

    memcpy(s->mtxa, *s->mtx_stack_top, sizeof(Mtx));
}

/* Removes the top of the matrix stack without loading it. */
/* @orig main 0x8006DC20 */
void mathutil_mtx_stack_drop(void) {
    MathutilScratch* s = mathutil_scratch();

    s->mtx_stack_top++;
}

/* Copies the 3x3 part of src to dst (the translation column of dst is kept). */
static inline void mathutil_copy_sq(const Mtx src, Mtx dst) {
    s32 row;

    for (row = 0; row < 3; row++) {
        dst[row][0] = src[row][0];
        dst[row][1] = src[row][1];
        dst[row][2] = src[row][2];
    }
}

/* The 3x3 part of dst = the 3x3 part of matrix A (the translation of dst is kept). */
/* @orig main 0x8006DC34 */
void mathutil_mtxA_sq_to_mtx(Mtx dst) { mathutil_copy_sq(mathutil_scratch()->mtxa, dst); }

/* The 3x3 part of matrix A = the 3x3 part of src (the translation of matrix A is kept). */
/* @orig main 0x8006DC6C */
void mathutil_mtxA_sq_from_mtx(const Mtx src) { mathutil_copy_sq(src, mathutil_scratch()->mtxa); }

/* Matrix A = matrix B. */
/* @orig main 0x8006DCA4 */
void mathutil_mtxA_from_mtxB(void) {
    MathutilScratch* s = mathutil_scratch();

    memcpy(s->mtxa, s->mtxb, sizeof(Mtx));
}

/* Matrix B = matrix A. */
/* @orig main 0x8006DCDC */
void mathutil_mtxA_to_mtxB(void) {
    MathutilScratch* s = mathutil_scratch();

    memcpy(s->mtxb, s->mtxa, sizeof(Mtx));
}

/* dst = src. */
/* @orig main 0x8006DD14 */
void mathutil_mtx_copy(const Mtx src, Mtx dst) { memcpy(dst, src, sizeof(Mtx)); }

/* The 3x3 part of dst = the 3x3 part of src (the translation of dst is kept). (The function database
 * matched this entry to J3DPSMtx33CopyFrom34 by signature; it copies between two 3x4 matrices.) */
/* @orig main 0x8006DD48 */
void mathutil_mtx_sq_copy(const Mtx src, Mtx dst) { mathutil_copy_sq(src, dst); }

/* Matrix A = the inverse of matrix A (general 3x4 inverse through the adjugate; no test for a zero
 * determinant). The console saves f14-f24 in the locked-cache work area around the computation. */
/* @orig main 0x8006DD7C */
void mathutil_mtxA_invert(void) {
    MtxPtr m = mathutil_scratch()->mtxa;
    f32 a00 = m[0][0];
    f32 a01 = m[0][1];
    f32 a02 = m[0][2];
    f32 a03 = m[0][3];
    f32 a10 = m[1][0];
    f32 a11 = m[1][1];
    f32 a12 = m[1][2];
    f32 a13 = m[1][3];
    f32 a20 = m[2][0];
    f32 a21 = m[2][1];
    f32 a22 = m[2][2];
    f32 a23 = m[2][3];
    f32 c00, c01, c02, c10, c11, c12, c20, c21, c22;
    f32 t0, t1, t2;
    f32 det;
    f32 inv;

    /* the cofactors (transposed): the first products are rounded, the differences fused (fmsubs) */
    c00 = a21 * a12;
    c01 = a01 * a22;
    c02 = a11 * a02;
    c10 = a22 * a10;
    c22 = a10 * a01;
    c11 = a02 * a20;
    c20 = a20 * a11;
    c12 = a12 * a00;
    c21 = a00 * a21;
    c00 = ppc_fmsubs(a11, a22, c00);
    c01 = ppc_fmsubs(a21, a02, c01);
    c02 = ppc_fmsubs(a01, a12, c02);
    c10 = ppc_fmsubs(a12, a20, c10);
    c11 = ppc_fmsubs(a22, a00, c11);
    c12 = ppc_fmsubs(a02, a10, c12);
    c20 = ppc_fmsubs(a10, a21, c20);
    c21 = ppc_fmsubs(a20, a01, c21);
    c22 = ppc_fmsubs(a00, a11, c22);
    det = a00 * c00;
    t0 = a03 * c00;
    t1 = a03 * c10;
    det = ppc_fmadds(a10, c01, det);
    t2 = a03 * c20;
    t0 = ppc_fmadds(a13, c01, t0);
    det = ppc_fmadds(a20, c02, det);
    t1 = ppc_fmadds(a13, c11, t1);
    t2 = ppc_fmadds(a13, c21, t2);
    inv = 1.0f / det;
    t0 = ppc_fnmadds(a23, c02, t0); /* fnmadds */
    t1 = ppc_fnmadds(a23, c12, t1);
    t2 = ppc_fnmadds(a23, c22, t2);
    m[0][0] = c00 * inv;
    m[0][1] = c01 * inv;
    m[0][2] = c02 * inv;
    m[0][3] = t0 * inv;
    m[1][0] = c10 * inv;
    m[1][1] = c11 * inv;
    m[1][2] = c12 * inv;
    m[1][3] = t1 * inv;
    m[2][0] = c20 * inv;
    m[2][1] = c21 * inv;
    m[2][2] = c22 * inv;
    m[2][3] = t2 * inv;
}

/* Matrix A = the inverse of matrix A for a rigid transformation (rotation + translation): the 3x3
 * part is transposed and the translation becomes -(R^T t). */
/* @orig main 0x8006DF44 */
void mathutil_mtxA_rigid_invert(void) {
    MtxPtr m = mathutil_scratch()->mtxa;
    f32 a00 = m[0][0];
    f32 a01 = m[0][1];
    f32 a02 = m[0][2];
    f32 a03 = m[0][3];
    f32 a10 = m[1][0];
    f32 a11 = m[1][1];
    f32 a12 = m[1][2];
    f32 a13 = m[1][3];
    f32 a20 = m[2][0];
    f32 a21 = m[2][1];
    f32 a22 = m[2][2];
    f32 a23 = m[2][3];
    f32 t0;
    f32 t1;
    f32 t2;

    t0 = a03 * a00;
    t1 = a03 * a01;
    t2 = a03 * a02;
    t0 = ppc_fmadds(a13, a10, t0);
    t1 = ppc_fmadds(a13, a11, t1);
    t2 = ppc_fmadds(a13, a12, t2);
    m[1][0] = a01;
    m[2][0] = a02;
    t0 = ppc_fnmadds(a23, a20, t0); /* fnmadds */
    m[2][1] = a12;
    m[0][1] = a10;
    t1 = ppc_fnmadds(a23, a21, t1);
    m[0][2] = a20;
    m[1][2] = a21;
    t2 = ppc_fnmadds(a23, a22, t2);
    m[0][3] = t0;
    m[1][3] = t1;
    m[2][3] = t2;
}

/* Matrix A = matrix A * m (joins mathutil_mtx_mult on the console). */
/* @orig main 0x8006DFC4 */
void mathutil_mtxA_mult_right(const Mtx m) {
    MathutilScratch* s = mathutil_scratch();

    mathutil_mtx_mult(s->mtxa, m, s->mtxa);
}

/* Matrix A = m * matrix A (joins mathutil_mtx_mult on the console). */
/* @orig main 0x8006DFD8 */
void mathutil_mtxA_mult_left(const Mtx m) {
    MathutilScratch* s = mathutil_scratch();

    mathutil_mtx_mult(m, s->mtxa, s->mtxa);
}

/* Matrix A = matrix B * m (joins mathutil_mtx_mult on the console). */
/* @orig main 0x8006DFE8 */
void mathutil_mtxA_from_mtxB_mult_mtx(const Mtx m) {
    MathutilScratch* s = mathutil_scratch();

    mathutil_mtx_mult(s->mtxb, m, s->mtxa);
}

/* Row `r` of a * b (b a 3x4 matrix with an implicit last row (0, 0, 0, 1)) as the console computes it: per pair of
 * columns ps_muls0 (r0 * b0), ps_madds1 (+ r1 * b1) and ps_madds0 (+ r2 * b2), all fused, and for the pair of
 * columns 2 and 3 a last ps_madd with the pair (0, 1) times (r2, r3): column 2 gets + 0 * r2 (it only turns -0
 * into +0 or makes a NaN), column 3 + 1 * r3. */
static inline void mathutil_mtx_mult_row(const f32* r, const Mtx b, f32* out) {
    out[0] = ppc_fmadds(r[2], b[2][0], ppc_fmadds(r[1], b[1][0], r[0] * b[0][0]));
    out[1] = ppc_fmadds(r[2], b[2][1], ppc_fmadds(r[1], b[1][1], r[0] * b[0][1]));
    out[2] = ppc_fmadds(0.0f, r[2], ppc_fmadds(r[2], b[2][2], ppc_fmadds(r[1], b[1][2], r[0] * b[0][2])));
    out[3] = ppc_fmadds(1.0f, r[3], ppc_fmadds(r[2], b[2][3], ppc_fmadds(r[1], b[1][3], r[0] * b[0][3])));
}

/* ab = a * b (3x4 matrices with an implicit last row (0, 0, 0, 1)); ab may be a or b: every element
 * is read before the first store. */
/* @orig main 0x8006DFFC */
void mathutil_mtx_mult(const Mtx a, const Mtx b, Mtx ab) {
    Mtx la;
    Mtx lb;

    memcpy(la, a, sizeof(Mtx));
    memcpy(lb, b, sizeof(Mtx));
    mathutil_mtx_mult_row(la[0], lb, ab[0]);
    mathutil_mtx_mult_row(la[1], lb, ab[1]);
    mathutil_mtx_mult_row(la[2], lb, ab[2]);
}

/* Matrix A = matrix A * translation by (x, y, z): only the translation column changes. The common part of the next
 * four entries (the tail of mathutil_mtxA_translate_neg_xyz that the other three branch into). */
/* @orig main 0x8006E0F0 */
static void mathutil_mtxA_translate_common(f32 x, f32 y, f32 z) {
    MtxPtr m = mathutil_scratch()->mtxa;

    m[0][3] = mathutil_row_tf(m[0], x, y, z, 1.0f);
    m[1][3] = mathutil_row_tf(m[1], x, y, z, 1.0f);
    m[2][3] = mathutil_row_tf(m[2], x, y, z, 1.0f);
}

/* Matrix A = matrix A * translation by `v`. */
/* @orig main 0x8006E0A4 */
void mathutil_mtxA_translate(const Vec* v) { mathutil_mtxA_translate_common(v->x, v->y, v->z); }

/* Matrix A = matrix A * translation by (x, y, z). */
/* @orig main 0x8006E0B4 */
void mathutil_mtxA_translate_xyz(f32 x, f32 y, f32 z) { mathutil_mtxA_translate_common(x, y, z); }

/* Matrix A = matrix A * translation by -v. */
/* @orig main 0x8006E0C8 */
void mathutil_mtxA_translate_neg(const Vec* v) { mathutil_mtxA_translate_common(-v->x, -v->y, -v->z); }

/* Matrix A = matrix A * translation by (-x, -y, -z). */
/* @orig main 0x8006E0D8 */
void mathutil_mtxA_translate_neg_xyz(f32 x, f32 y, f32 z) { mathutil_mtxA_translate_common(-x, -y, -z); }

/* Matrix A = matrix A * scale (x, y, z) (main.dol 0x8006E164, the common part of the next three
 * entries): the columns of the 3x3 part are scaled, the translation is kept. */
static inline void mathutil_mtxA_scale_common(f32 x, f32 y, f32 z) {
    MtxPtr m = mathutil_scratch()->mtxa;
    s32 row;

    for (row = 0; row < 3; row++) {
        m[row][0] *= x;
        m[row][1] *= y;
        m[row][2] *= z;
    }
}

/* Matrix A = matrix A * scale by `v`. */
/* @orig main 0x8006E13C */
void mathutil_mtxA_scale(const Vec* v) { mathutil_mtxA_scale_common(v->x, v->y, v->z); }

/* Matrix A = matrix A * uniform scale by `s`. */
/* @orig main 0x8006E14C */
void mathutil_mtxA_scale_s(f32 s) { mathutil_mtxA_scale_common(s, s, s); }

/* Matrix A = matrix A * scale by (x, y, z). */
/* @orig main 0x8006E15C */
void mathutil_mtxA_scale_xyz(f32 x, f32 y, f32 z) { mathutil_mtxA_scale_common(x, y, z); }

/* --- part 3: 0x8006E1B0-0x8006F038 ------------------------------------------------------------------
 * The rest of the hand-written block (point and vector transforms by matrix A and by its rigid
 * inverse, rotations of matrix A, quaternion <-> matrix A, quaternion product; up to 0x8006E5FC), then
 * the compiled C functions: quaternions and Euler angles. */

static void mathutil_mtxA_tf_xyzw(f32 x, f32 y, f32 z, f32 w, Vec* out);
static void mathutil_mtxA_rigid_inv_tf(f32 x, f32 y, f32 z, BOOL negate, Vec* out);

/* dst = matrix A * src (a point: the translation is added). dst may be src. */
/* @orig main 0x8006E1B0 */
void mathutil_mtxA_tf_point(const Vec* src, Vec* dst) { mathutil_mtxA_tf_xyzw(src->x, src->y, src->z, 1.0f, dst); }

/* dst = matrix A * src (a direction: the translation is not added). dst may be src. */
/* @orig main 0x8006E1C0 */
void mathutil_mtxA_tf_vec(const Vec* src, Vec* dst) { mathutil_mtxA_tf_xyzw(src->x, src->y, src->z, 0.0f, dst); }

/* dst = matrix A * the point (x, y, z). */
/* @orig main 0x8006E1D8 */
void mathutil_mtxA_tf_point_xyz(Vec* dst, f32 x, f32 y, f32 z) { mathutil_mtxA_tf_xyzw(x, y, z, 1.0f, dst); }

/* dst = matrix A * the direction (x, y, z) (falls into the next entry on the console). */
/* @orig main 0x8006E1F0 */
void mathutil_mtxA_tf_vec_xyz(Vec* dst, f32 x, f32 y, f32 z) { mathutil_mtxA_tf_xyzw(x, y, z, 0.0f, dst); }

/* out = matrix A * (x, y, z, w): the common part of the four transforms above (w = 1 for a point,
 * w = 0 for a direction; the console pairs (z, w) at 0x8006E200 and the other entries join at
 * 0x8006E204). Per row the pairs (m0 * x, m1 * y), fused with (m2 * z, m3 * w) (ps_madd), then the two
 * halves summed (ps_sum0); every element is read before the first store. */
/* @orig main 0x8006E200 */
static void mathutil_mtxA_tf_xyzw(f32 x, f32 y, f32 z, f32 w, Vec* out) {
    MtxPtr m = mathutil_scratch()->mtxa;
    f32 r0 = ppc_fmadds(m[0][2], z, m[0][0] * x) + ppc_fmadds(m[0][3], w, m[0][1] * y);
    f32 r1 = ppc_fmadds(m[1][2], z, m[1][0] * x) + ppc_fmadds(m[1][3], w, m[1][1] * y);
    f32 r2 = ppc_fmadds(m[2][2], z, m[2][0] * x) + ppc_fmadds(m[2][3], w, m[2][1] * y);

    out->x = r0;
    out->y = r1;
    out->z = r2;
}

/* dst = the inverse of matrix A * src for a rigid matrix A (rotation + translation): the transposed
 * 3x3 part times (src - translation), i.e. a point from the space matrix A maps into back to the
 * space it maps from. dst may be src. */
/* @orig main 0x8006E250 */
void mathutil_mtxA_rigid_inv_tf_point(const Vec* src, Vec* dst) {
    MtxPtr m = mathutil_scratch()->mtxa;

    mathutil_mtxA_rigid_inv_tf(src->x - m[0][3], src->y - m[1][3], src->z - m[2][3], FALSE, dst);
}

/* dst = the rigid inverse of matrix A * the point (x, y, z). An entry of the hand-written block
 * without a symbol (the code after the branch of 0x8006E25C); nothing in the game calls it. */
/* @orig main 0x8006E260 */
void mathutil_mtxA_rigid_inv_tf_point_xyz(Vec* dst, f32 x, f32 y, f32 z) {
    MtxPtr m = mathutil_scratch()->mtxa;

    mathutil_mtxA_rigid_inv_tf(x - m[0][3], y - m[1][3], z - m[2][3], FALSE, dst);
}

/* dst = the translation of the rigid inverse of matrix A: -(transposed 3x3 part * translation). */
/* @orig main 0x8006E294 */
void mathutil_mtxA_rigid_inv_tf_tl(Vec* dst) {
    MtxPtr m = mathutil_scratch()->mtxa;

    mathutil_mtxA_rigid_inv_tf(m[0][3], m[1][3], m[2][3], TRUE, dst);
}

/* dst = the transposed 3x3 part of matrix A * src (a direction back through a rigid matrix A). */
/* @orig main 0x8006E2B0 */
void mathutil_mtxA_rigid_inv_tf_vec(const Vec* src, Vec* dst) {
    mathutil_mtxA_rigid_inv_tf(src->x, src->y, src->z, FALSE, dst);
}

/* dst = the transposed 3x3 part of matrix A * (x, y, z). An entry of the hand-written block without
 * a function-database symbol (mathutil_mtxA_rigid_inv_tf_vec_xyz; main.rel rob.c calls it). */
/* @orig main 0x8006E2C0 */
void mathutil_mtxA_rigid_inv_tf_vec_xyz(Vec* dst, f32 x, f32 y, f32 z) {
    mathutil_mtxA_rigid_inv_tf(x, y, z, FALSE, dst);
}

/* out = (transposed 3x3 part of matrix A) * (x, y, z), negated when `negate` is set (the console
 * passes it in the condition bit cr0[eq]): the common part of the five entries above. Per column the
 * pairs (m00, m01) * x, then + (m10, m11) * y and + (m20, m21) * z (fused multiply-adds: ps_madd /
 * fmadds, ps_nmadd / fnmadds when negated). */
/* @orig main 0x8006E2D8 */
static void mathutil_mtxA_rigid_inv_tf(f32 x, f32 y, f32 z, BOOL negate, Vec* out) {
    MtxPtr m = mathutil_scratch()->mtxa;
    f32 r0;
    f32 r1;
    f32 r2;

    r0 = m[0][0] * x;
    r1 = m[0][1] * x;
    r2 = m[0][2] * x;
    r0 = ppc_fmadds(m[1][0], y, r0);
    r1 = ppc_fmadds(m[1][1], y, r1);
    r2 = ppc_fmadds(m[1][2], y, r2);
    if (negate) {
        r0 = ppc_fnmadds(m[2][0], z, r0);
        r1 = ppc_fnmadds(m[2][1], z, r1);
        r2 = ppc_fnmadds(m[2][2], z, r2);
    } else {
        r0 = ppc_fmadds(m[2][0], z, r0);
        r1 = ppc_fmadds(m[2][1], z, r1);
        r2 = ppc_fmadds(m[2][2], z, r2);
    }
    out->x = r0;
    out->y = r1;
    out->z = r2;
}

/* Matrix A = matrix A * rotation by `angle` about X. */
/* @orig main 0x8006E324 */
void mathutil_mtxA_rotate_x(s16 angle) {
    MathutilSinCos sc = mathutil_sin_cos_pair(angle);

    mathutil_mtxA_rotate_x_sin_cos(sc.sin, sc.cos);
}

/* Matrix A = matrix A * rotation about X with the given sine and cosine (the entry after the sine /
 * cosine lookup of mathutil_mtxA_rotate_x; called by main.rel code): columns 1 and 2 change. */
/* @orig main 0x8006E330 */
void mathutil_mtxA_rotate_x_sin_cos(f32 sin_val, f32 cos_val) {
    MtxPtr m = mathutil_scratch()->mtxa;
    s32 row;

    for (row = 0; row < 3; row++) {
        f32 m1 = m[row][1];
        f32 m2 = m[row][2];

        /* pairs (m1 * cos, m2 * sin) and (m1 * -sin, m2 * cos), each summed (ps_sum0) */
        m[row][1] = m1 * cos_val + m2 * sin_val;
        m[row][2] = m1 * -sin_val + m2 * cos_val;
    }
}

/* Matrix A = matrix A * rotation by `angle` about Y: columns 0 and 2 change. */
/* @orig main 0x8006E398 */
void mathutil_mtxA_rotate_y(s16 angle) {
    MathutilSinCos sc = mathutil_sin_cos_pair(angle);
    MtxPtr m = mathutil_scratch()->mtxa;
    s32 row;

    for (row = 0; row < 3; row++) {
        f32 m0 = m[row][0];
        f32 m2 = m[row][2];

        m[row][2] = m0 * sc.sin + m2 * sc.cos;
        m[row][0] = m0 * sc.cos + m2 * -sc.sin;
    }
}

/* Matrix A = matrix A * rotation by `angle` about Z. */
/* @orig main 0x8006E424 */
void mathutil_mtxA_rotate_z(s16 angle) {
    MathutilSinCos sc = mathutil_sin_cos_pair(angle);

    mathutil_mtxA_rotate_z_sin_cos(sc.sin, sc.cos);
}

/* Matrix A = matrix A * rotation about Z with the given sine and cosine (the entry after the sine /
 * cosine lookup of mathutil_mtxA_rotate_z; called by main.rel coli.c and others): columns 0 and 1
 * change. */
/* @orig main 0x8006E430 */
void mathutil_mtxA_rotate_z_sin_cos(f32 sin_val, f32 cos_val) {
    MtxPtr m = mathutil_scratch()->mtxa;
    s32 row;

    for (row = 0; row < 3; row++) {
        f32 m0 = m[row][0];
        f32 m1 = m[row][1];

        m[row][0] = m0 * cos_val + m1 * sin_val;
        m[row][1] = m0 * -sin_val + m1 * cos_val;
    }
}

/* Matrix A = the rotation of the unit quaternion `q`, without translation. (The console takes 1 from
 * the mathutil block and makes 0 as 1 - 1.) */
/* @orig main 0x8006E498 */
void mathutil_mtxA_from_quat(const Quaternion* q) {
    MtxPtr m = mathutil_scratch()->mtxa;
    f32 x = q->x;
    f32 y = q->y;
    f32 z = q->z;
    f32 w = q->w;
    f32 xx_zz;
    f32 xx_yy;
    f32 yy_zz;
    f32 x2;
    f32 y2;
    f32 z2;
    f32 wx2;
    f32 wy2;
    f32 wz2;

    m[0][3] = 0.0f;
    m[1][3] = 0.0f;
    m[2][3] = 0.0f;
    xx_zz = x * x;
    xx_yy = y * y;
    yy_zz = z * z;
    xx_zz = ppc_fmadds(z, z, xx_zz);
    xx_yy = ppc_fmadds(x, x, xx_yy);
    yy_zz = ppc_fmadds(y, y, yy_zz);
    m[1][1] = ppc_fnmsubs(xx_zz, 2.0f, 1.0f); /* fnmsubs */
    m[2][2] = ppc_fnmsubs(xx_yy, 2.0f, 1.0f);
    m[0][0] = ppc_fnmsubs(yy_zz, 2.0f, 1.0f);
    x2 = x + x;
    y2 = y + y;
    z2 = z + z;
    wx2 = w * x2;
    wy2 = w * y2;
    wz2 = w * z2;
    m[1][2] = ppc_fmsubs(y, z2, wx2); /* fmsubs */
    m[2][1] = ppc_fmadds(y, z2, wx2); /* fmadds */
    m[2][0] = ppc_fmsubs(x, z2, wy2);
    m[0][2] = ppc_fmadds(x, z2, wy2);
    m[0][1] = ppc_fmsubs(x, y2, wz2);
    m[1][0] = ppc_fmadds(x, y2, wz2);
}

/* out = a * b (Hamilton product: the rotation b followed by a). out may be a or b. */
/* @orig main 0x8006E540 */
void mathutil_quat_mult(Quaternion* out, const Quaternion* a, const Quaternion* b) {
    f32 ax = a->x;
    f32 ay = a->y;
    f32 az = a->z;
    f32 aw = a->w;
    f32 bx = b->x;
    f32 by = b->y;
    f32 bz = b->z;
    f32 bw = b->w;
    f32 x;
    f32 y;
    f32 z;
    f32 w;

    /* the first product of each component is a double-precision fmul on the console (exact), and the
     * fmsubs / fmadds that takes it as its addend rounds the exact result once to single precision */
    x = ppc_fmsubs_d(ay, bz, (f64)az * by);
    y = ppc_fmsubs_d(az, bx, (f64)ax * bz);
    z = ppc_fmsubs_d(ax, by, (f64)ay * bx);
    w = ppc_fmadds_d(ay, by, (f64)az * bz);
    x = ppc_fmadds(ax, bw, x);
    y = ppc_fmadds(ay, bw, y);
    z = ppc_fmadds(az, bw, z);
    w = ppc_fmadds(ax, bx, w);
    x = ppc_fmadds(aw, bx, x);
    y = ppc_fmadds(aw, by, y);
    z = ppc_fmadds(aw, bz, z);
    w = ppc_fmsubs(aw, bw, w); /* fmsubs */
    out->x = x;
    out->y = y;
    out->z = z;
    out->w = w;
}

/* dst = (x, y, z, w) * (x^2 + y^2 + z^2 + w^2) unless that sum is negative (never): the common tail of the next two
 * entries. Pairs (x * x, y * y), fused with (z * z, w * w) (ps_madd), summed (ps_sum0). */
/* @orig main 0x8006E5C8 */
static void mathutil_quat_scale_by_len2_common(Quaternion* dst, f32 x, f32 y, f32 z, f32 w) {
    f32 len2;

    len2 = ppc_fmadds(z, z, x * x) + ppc_fmadds(w, w, y * y);
    if (!(len2 < 0.0f)) {
        x *= len2;
        y *= len2;
        z *= len2;
        w *= len2;
    }
    dst->x = x;
    dst->y = y;
    dst->z = z;
    dst->w = w;
}

/* dst = (x, y, z, w) scaled by its squared length (see above). It looks like a normalization without its reciprocal
 * square root; nothing in the game calls it (the game uses mathutil_quat_normalize). The console takes x, y, z, w in
 * f0-f3 (not the C convention). */
/* @orig main 0x8006E5B4 */
void mathutil_quat_scale_by_len2_xyzw(Quaternion* dst, f32 x, f32 y, f32 z, f32 w) {
    mathutil_quat_scale_by_len2_common(dst, x, y, z, w);
}

/* q = q * (its squared length), see above. An entry of the hand-written block without a symbol (the
 * code after the branch of 0x8006E5BC); nothing in the game calls it. */
/* @orig main 0x8006E5C0 */
void mathutil_quat_scale_by_len2(Quaternion* q) { mathutil_quat_scale_by_len2_common(q, q->x, q->y, q->z, q->w); }

/* The axis after each axis (x -> y -> z -> x) for mathutil_mtxA_to_quat (s_quat_next_axis, .rodata; the
 * object is 0x10 bytes, the last word is padding). */
static const s32 s_quat_next_axis[3] = {1, 2, 0};

/* q = the quaternion of the rotation part of matrix A (assumed orthonormal; the translation is
 * ignored): from the trace when it is positive, otherwise from the largest diagonal element. */
/* @orig main 0x8006E5FC */
void mathutil_mtxA_to_quat(Quaternion* q) {
    s32 next[3];
    f32 qv[4];
    f32 m00;
    f32 m11;
    f32 m22;
    f32 trace;
    f32 s;
    s32 i;
    s32 j;
    s32 k;

    m00 = g_mtxa[0][0];
    m11 = g_mtxa[1][1];
    m22 = g_mtxa[2][2];
    memcpy(next, s_quat_next_axis, sizeof(next));
    trace = m22 + (m00 + m11);
    if (trace > 0.0f) {
        f32 inv;

        s = mathutil_sqrt(1.0f + trace);
        inv = 0.5f / s;
        q->w = 0.5f * s;
        q->x = inv * (g_mtxa[2][1] - g_mtxa[1][2]);
        q->y = inv * (g_mtxa[0][2] - g_mtxa[2][0]);
        q->z = inv * (g_mtxa[1][0] - g_mtxa[0][1]);
        return;
    }
    i = 0;
    if (m11 > m00) {
        i = 1;
    }
    if (m22 > g_mtxa[i][i]) {
        i = 2;
    }
    j = next[i];
    k = next[j];
    s = mathutil_sqrt(1.0f + (g_mtxa[i][i] - (g_mtxa[j][j] + g_mtxa[k][k])));
    qv[i] = 0.5f * s;
    if (s != 0.0f) {
        s = 0.5f / s;
    }
    qv[3] = s * (g_mtxa[k][j] - g_mtxa[j][k]);
    qv[j] = s * (g_mtxa[j][i] + g_mtxa[i][j]);
    qv[k] = s * (g_mtxa[k][i] + g_mtxa[i][k]);
    q->x = qv[0];
    q->y = qv[1];
    q->z = qv[2];
    q->w = qv[3];
}

/* q = the rotation by `angle` (16-bit angle) about `axis` (any length); the identity when the squared
 * length of the axis is below FLT_EPSILON. */
/* @orig main 0x8006E7E4 */
void mathutil_quat_from_axis_angle(Quaternion* q, const Vec* axis, s16 angle) {
    f32 len2;
    f32 s;

    len2 = axis->x * axis->x;
    len2 = ppc_fmadds(axis->y, axis->y, len2); /* contracted to fmadds by the original compiler */
    len2 = ppc_fmadds(axis->z, axis->z, len2);
    if (len2 < FLT_EPSILON) {
        q->x = 0.0f;
        q->y = 0.0f;
        q->z = 0.0f;
        q->w = 1.0f;
        return;
    }
    s = mathutil_sin((s16)(angle >> 1));
    s = mathutil_rsqrt(len2) * s;
    q->x = axis->x * s;
    q->y = axis->y * s;
    q->z = axis->z * s;
    q->w = mathutil_sin((s16)((s16)(angle >> 1) + 0x4000)); /* cosine of the half angle */
}

/* Scales `q` to length 1 (unchanged when its squared length is not positive). */
/* @orig main 0x8006E8DC */
void mathutil_quat_normalize(Quaternion* q) {
    f32 xx = q->x * q->x;
    f32 yy = q->y * q->y;
    f32 zz = q->z * q->z;
    f32 ww = q->w * q->w;
    f32 len2;
    f32 inv;

    len2 = xx + yy;
    len2 = zz + len2;
    len2 = ww + len2;
    if (len2 > 0.0f) {
        inv = mathutil_rsqrt(len2);
    } else {
        inv = 1.0f;
    }
    q->x *= inv;
    q->y *= inv;
    q->z *= inv;
    q->w *= inv;
}

/* q = the shortest rotation that turns the direction `from` into the direction `to` (both unit
 * vectors): the identity when they are (almost) equal; a half turn when they are (almost) opposite,
 * about the axis (0, from.x, -from.y), or (-from.z, 0, from.x) when from.x and from.y are both about 0
 * (the first axis is not perpendicular to `from` in general; kept as in the original). */
/* @orig main 0x8006E978 */
void mathutil_quat_from_dirs(Quaternion* q, const Vec* from, const Vec* to) {
    f32 fx = from->x;
    f32 fy = from->y;
    f32 fz = from->z;
    f32 tx = to->x;
    f32 ty = to->y;
    f32 tz = to->z;
    f32 dot;
    f32 ax;
    f32 ay;
    f32 az;
    f32 inv;
    f32 s;

    dot = fz * tz + (fx * tx + fy * ty);
    if (dot > 0.99999f) {
        q->z = 0.0f;
        q->y = 0.0f;
        q->x = 0.0f;
        q->w = 1.0f;
        return;
    }
    if (dot < -0.99999f) {
        az = -fy;
        ax = 0.0f;
        ay = fx;
        if (mathutil_sqrt(fx * fx + az * az) < 1e-6) {
            ay = 0.0f;
            ax = -from->z;
            az = from->x;
        }
        inv = mathutil_rsqrt(az * az + (ax * ax + ay * ay));
        ax = ax * inv;
        ay = ay * inv;
        az = az * inv;
        q->x = ax;
        q->y = ay;
        q->z = az;
        q->w = 0.0f;
        return;
    }
    /* the axis: from x to, normalized, times sin(angle / 2) = sqrt((1 - dot) / 2) */
    ax = fy * tz - fz * ty;
    ay = fz * tx - fx * tz;
    az = fx * ty - fy * tx;
    inv = mathutil_rsqrt(az * az + (ax * ax + ay * ay));
    ax = ax * inv;
    ay = ay * inv;
    az = az * inv;
    s = mathutil_sqrt(0.5f * (1.0f - dot));
    ax = ax * s;
    ay = ay * s;
    q->x = ax;
    az = az * s;
    q->y = ay;
    q->z = az;
    q->w = mathutil_sqrt(0.5f * (1.0f + dot)); /* cos(angle / 2) */
}

/* out = the spherical interpolation from `a` (t = 0) to `b` (t = 1) along the shorter arc (b is
 * negated when the two are more than 90 degrees apart); linear when they are (almost) equal. out may
 * be a. */
/* @orig main 0x8006EB4C */
void mathutil_quat_slerp(Quaternion* out, const Quaternion* a, const Quaternion* b, f32 t) {
    f32 bx = b->x;
    f32 by = b->y;
    f32 bz = b->z;
    f32 bw = b->w;
    f32 cos_omega;
    f32 omega;
    f32 sin_omega;
    f32 scale_a;
    f32 scale_b;

    cos_omega = a->w * bw + (a->z * bz + (a->x * bx + a->y * by));
    if (cos_omega < 0.0f) {
        cos_omega = -cos_omega;
        bx = -bx;
        by = -by;
        bz = -bz;
        bw = -bw;
    }
    if (1.0f - cos_omega > 1e-6) {
        omega = (f32)msl_acos(cos_omega);
        sin_omega = (f32)msl_sin(omega);
        scale_a = (f32)(msl_sin((1.0f - t) * omega) / sin_omega);
        scale_b = (f32)(msl_sin(t * omega) / sin_omega);
    } else {
        scale_a = 1.0f - t;
        scale_b = t;
    }
    out->x = scale_a * a->x + scale_b * bx;
    out->y = scale_a * a->y + scale_b * by;
    out->z = scale_a * a->z + scale_b * bz;
    out->w = scale_a * a->w + scale_b * bw;
}

/* rot = the Euler angles (16-bit) that turn the -Z axis towards the direction from `start` to `end`:
 * x the pitch (up positive), y the heading, z = 0. */
/* @orig main 0x8006ED0C */
void mathutil_ray_to_euler(const Vec* start, const Vec* end, S16Vec* rot) {
    f32 neg_dx = start->x - end->x;
    f32 neg_dz = start->z - end->z;
    f32 dy = end->y - start->y;

    rot->x = mathutil_atan2(dy, mathutil_sqrt(ppc_fmadds(neg_dz, neg_dz, neg_dx * neg_dx)));
    rot->y = mathutil_atan2(neg_dx, neg_dz);
    rot->z = 0;
}

/* *rot_x, *rot_y = the pitch and heading of mathutil_ray_to_euler. */
/* @orig main 0x8006EDBC */
void mathutil_ray_to_euler_xy(const Vec* start, const Vec* end, s16* rot_x, s16* rot_y) {
    f32 neg_dx = start->x - end->x;
    f32 neg_dz = start->z - end->z;
    f32 dy = end->y - start->y;

    *rot_x = mathutil_atan2(dy, mathutil_sqrt(ppc_fmadds(neg_dz, neg_dz, neg_dx * neg_dx)));
    *rot_y = mathutil_atan2(neg_dx, neg_dz);
}

/* rot = the Euler angles (16-bit) that turn the -Z axis towards the direction `v`: x the pitch, y the
 * heading, z = 0. */
/* @orig main 0x8006EE70 */
void mathutil_vec_to_euler(const Vec* v, S16Vec* rot) {
    f32 neg_x = -v->x;
    f32 neg_z = -v->z;
    f32 y = v->y;

    rot->x = mathutil_atan2(y, mathutil_sqrt(ppc_fmadds(neg_z, neg_z, neg_x * neg_x)));
    rot->y = mathutil_atan2(neg_x, neg_z);
    rot->z = 0;
}

/* *rot_x, *rot_y = the pitch and heading of mathutil_vec_to_euler. */
/* @orig main 0x8006EF10 */
void mathutil_vec_to_euler_xy(const Vec* v, s16* rot_x, s16* rot_y) {
    f32 neg_x = -v->x;
    f32 neg_z = -v->z;
    f32 y = v->y;

    *rot_x = mathutil_atan2(y, mathutil_sqrt(ppc_fmadds(neg_z, neg_z, neg_x * neg_x)));
    *rot_y = mathutil_atan2(neg_x, neg_z);
}

/* out = the -Z axis rotated by the heading rot->y and the pitch rot->x, times `len` (the inverse of
 * mathutil_vec_to_euler). Leaves matrix A = rotate_y(rot->y) * rotate_x(rot->x). */
/* @orig main 0x8006EFB4 */
void mathutil_euler_to_vec(const S16Vec* rot, Vec* out, f32 len) {
    MtxPtr m;
    f32 neg_len;

    mathutil_mtxA_from_rotate_y(rot->y);
    mathutil_mtxA_rotate_x(rot->x);
    m = mathutil_scratch()->mtxa;
    neg_len = -len;
    out->x = m[0][2] * neg_len;
    out->y = m[1][2] * neg_len;
    out->z = m[2][2] * neg_len;
}
