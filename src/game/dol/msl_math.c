/* msl_math.c - the console C library's (Metrowerks MSL) double-precision math functions that main.dol links (see
 * msl_math.h): fdlibm's algorithms (e_acos.c, e_log.c, e_log10.c, e_pow.c, e_rem_pio2.c, k_cos.c, k_rem_pio2.c,
 * k_sin.c, s_cos.c, s_sin.c and the w_* / float wrappers of MSL) as CodeWarrior compiled them: the polynomial steps are
 * fused multiply-adds where the assembly has them, the square roots are MSL's inline sqrt (ppc_msl_sqrt), and MSL's own
 * deviations from fdlibm (errno, the constant NaN / infinity results) are kept. Written from the assembly of main.dol;
 * the results are the console's to the last bit, where the host's C library can differ by a unit in the last place
 * (docs/FLOATS.md). Not here: tan / __kernel_tan / tanf, which only the SDK's matrix library uses
 * (C_MTXPerspective: the port's src/port/mtx), and the exact operations floor, ldexp, frexp, modf and copysign, whose
 * results are the same for every argument as the host's (fdlibm's scalbn rounds a denormal result once, like ldexp). */
/* Subsystem document: docs/game/support.md */
#include "game.h"
#include "dol/msl_math.h"

#include <math.h>
#include <string.h>

/* The two 32-bit halves of a double (fdlibm's __HI / __LO). */
static inline s32 msl_hi(f64 x) {
    u64 bits;

    memcpy(&bits, &x, sizeof(bits));
    return (s32)(u32)(bits >> 32);
}

/* Returns the low 32-bit word of the bit pattern of a double. Used by the MSL math routines. */
static inline u32 msl_lo(f64 x) {
    u64 bits;

    memcpy(&bits, &x, sizeof(bits));
    return (u32)bits;
}

/* Returns x with the high 32-bit word of its bit pattern replaced by hi; the low word is kept.
 * Used by the MSL math routines. */
static inline f64 msl_with_hi(f64 x, s32 hi) {
    u64 bits;

    memcpy(&bits, &x, sizeof(bits));
    bits = ((u64)(u32)hi << 32) | (bits & 0xFFFFFFFFu);
    memcpy(&x, &bits, sizeof(x));
    return x;
}

/* Returns x with the low 32-bit word of its bit pattern replaced by lo; the high word is kept.
 * The MSL math routines pass lo = 0 to cut a value down to its high word. */
static inline f64 msl_with_lo(f64 x, u32 lo) {
    u64 bits;

    memcpy(&bits, &x, sizeof(bits));
    bits = (bits & 0xFFFFFFFF00000000ull) | lo;
    memcpy(&x, &bits, sizeof(x));
    return x;
}

/* Builds a double from two 32-bit words: hi is the high word and lo the low word of its bit pattern.
 * Used by the MSL math routines. */
static inline f64 msl_from_words(s32 hi, u32 lo) {
    u64 bits = ((u64)(u32)hi << 32) | lo;
    f64 x;

    memcpy(&x, &bits, sizeof(x));
    return x;
}

/* MSL's results for a domain error and an overflow (main.dol .sdata floats 0x7FFFFFFF and 0x7F800000: __float_nan,
 * __float_huge). */
static f64 msl_nan(void) {
    u32 bits = 0x7FFFFFFFu;
    f32 value;

    memcpy(&value, &bits, sizeof(value));
    return (f64)value;
}

/* MSL's errno (main.dol .sdata 0x801A6DE0): set to EDOM (33) by log, log10 and pow; the game never reads it. */
s32 g_msl_errno;
#define MSL_EDOM 33

/* the zeros that log and log10 divide by (two .sdata doubles of the original, 0x801A6DF0 / 0x801A6DF8) */
static f64 s_msl_log_zero = 0.0;
static f64 s_msl_log10_zero = 0.0;

/* ---- e_acos.c ---------------------------------------------------------------------------------------------------- */

#define ACOS_PI 0x1.921FB54442D18p+1
#define ACOS_PIO2_HI 0x1.921FB54442D18p+0
#define ACOS_PIO2_LO 0x1.1A62633145C07p-54
#define ACOS_PS0 0x1.5555555555555p-3
#define ACOS_PS1 -0x1.4D61203EB6F7Dp-2
#define ACOS_PS2 0x1.9C1550E884455p-3
#define ACOS_PS3 -0x1.48228B5688F3Bp-5
#define ACOS_PS4 0x1.9EFE07501B288p-11
#define ACOS_PS5 0x1.23DE10DFDF709p-15
#define ACOS_QS1 -0x1.33A271C8A2D4Bp+1
#define ACOS_QS2 0x1.02AE59C598AC8p+1
#define ACOS_QS3 -0x1.6066C1B8D0159p-1
#define ACOS_QS4 0x1.3B8C5B12E9282p-4

/* acos(x) in [0, pi]; NaN (MSL's) for |x| > 1. */
/* @orig main 0x8008596C */
f64 msl_ieee754_acos(f64 x) {
    f64 z, p, q, r, w, s, c, df;
    s32 hx, ix;

    hx = msl_hi(x);
    ix = hx & 0x7FFFFFFF;
    if (ix >= 0x3FF00000) { /* |x| >= 1 */
        if (((ix - 0x3FF00000) | (s32)msl_lo(x)) == 0) {
            return hx > 0 ? 0.0 : ACOS_PI; /* acos(1) = 0, acos(-1) = pi */
        }
        return msl_nan(); /* acos(|x| > 1) */
    }
    if (ix < 0x3FE00000) { /* |x| < 0.5 */
        if (ix <= 0x3C600000) {
            return ACOS_PIO2_HI; /* |x| < 2**-57 */
        }
        z = x * x;
        p = z * ppc_fmadd(z,
                          ppc_fmadd(z, ppc_fmadd(z, ppc_fmadd(z, ppc_fmadd(ACOS_PS5, z, ACOS_PS4), ACOS_PS3), ACOS_PS2),
                                    ACOS_PS1),
                          ACOS_PS0);
        q = ppc_fmadd(z, ppc_fmadd(z, ppc_fmadd(z, ppc_fmadd(ACOS_QS4, z, ACOS_QS3), ACOS_QS2), ACOS_QS1), 1.0);
        r = p / q;
        return ACOS_PIO2_HI - (x - ppc_fnmsub(x, r, ACOS_PIO2_LO));
    } else if (hx < 0) { /* x < -0.5 */
        z = 0.5 * (1.0 + x);
        p = z * ppc_fmadd(z,
                          ppc_fmadd(z, ppc_fmadd(z, ppc_fmadd(z, ppc_fmadd(ACOS_PS5, z, ACOS_PS4), ACOS_PS3), ACOS_PS2),
                                    ACOS_PS1),
                          ACOS_PS0);
        q = ppc_fmadd(z, ppc_fmadd(z, ppc_fmadd(z, ppc_fmadd(ACOS_QS4, z, ACOS_QS3), ACOS_QS2), ACOS_QS1), 1.0);
        s = ppc_msl_sqrt(z);
        r = p / q;
        w = ppc_fmsub(r, s, ACOS_PIO2_LO);
        return ppc_fnmsub(2.0, s + w, ACOS_PI); /* pi - 2 * (s + w) */
    } else {                                    /* x > 0.5 */
        z = 0.5 * (1.0 - x);
        s = ppc_msl_sqrt(z);
        df = msl_with_lo(s, 0);
        c = ppc_fnmsub(df, df, z) / (s + df); /* (z - df * df) / (s + df) */
        p = z * ppc_fmadd(z,
                          ppc_fmadd(z, ppc_fmadd(z, ppc_fmadd(z, ppc_fmadd(ACOS_PS5, z, ACOS_PS4), ACOS_PS3), ACOS_PS2),
                                    ACOS_PS1),
                          ACOS_PS0);
        q = ppc_fmadd(z, ppc_fmadd(z, ppc_fmadd(z, ppc_fmadd(ACOS_QS4, z, ACOS_QS3), ACOS_QS2), ACOS_QS1), 1.0);
        r = p / q;
        w = ppc_fmadd(r, s, c);
        return 2.0 * (df + w);
    }
}

/* ---- e_log.c ----------------------------------------------------------------------------------------------------- */

#define LOG_LN2_HI 0x1.62E42FEE00000p-1
#define LOG_LN2_LO 0x1.A39EF35793C76p-33
#define LOG_TWO54 0x1.0p+54
#define LOG_LG1 0x1.5555555555593p-1
#define LOG_LG2 0x1.999999997FA04p-2
#define LOG_LG3 0x1.2492494229359p-2
#define LOG_LG4 0x1.C71C51D8E78AFp-3
#define LOG_LG5 0x1.7466496CB03DEp-3
#define LOG_LG6 0x1.39A09D078C69Fp-3
#define LOG_LG7 0x1.2F112DF3E5244p-3

/* The natural logarithm; -inf for +-0, NaN (errno EDOM) for x < 0. */
/* @orig main 0x80085C7C */
f64 msl_ieee754_log(f64 x) {
    f64 hfsq, f, s, z, R, w, t1, t2, dk;
    s32 k, hx, i, j;
    u32 lx;

    hx = msl_hi(x);
    lx = msl_lo(x);
    k = 0;
    if (hx < 0x00100000) { /* x < 2**-1022 */
        if (((hx & 0x7FFFFFFF) | (s32)lx) == 0) {
            return -LOG_TWO54 / s_msl_log_zero; /* log(+-0) = -inf */
        }
        if (hx < 0) {
            g_msl_errno = MSL_EDOM;
            return (x - x) / s_msl_log_zero; /* log(-#) = NaN */
        }
        k -= 54;
        x *= LOG_TWO54; /* a denormal: scaled up */
        hx = msl_hi(x);
    }
    if (hx >= 0x7FF00000) {
        return x + x;
    }
    k += (hx >> 20) - 1023;
    hx &= 0x000FFFFF;
    i = (hx + 0x95F64) & 0x100000;
    x = msl_with_hi(x, hx | (i ^ 0x3FF00000)); /* x or x / 2 normalised */
    k += i >> 20;
    f = x - 1.0;
    if ((0x000FFFFF & (2 + hx)) < 3) { /* |f| < 2**-20 */
        if (f == s_msl_log_zero) {
            if (k == 0) {
                return s_msl_log_zero;
            }
            dk = (f64)k;
            return ppc_fmadd(LOG_LN2_HI, dk, LOG_LN2_LO * dk);
        }
        R = ppc_fnmsub(0.3333333333333333, f, 0.5) * (f * f);
        if (k == 0) {
            return f - R;
        }
        dk = (f64)k;
        return ppc_fmsub(LOG_LN2_HI, dk, ppc_fnmsub(LOG_LN2_LO, dk, R) - f);
    }
    s = f / (2.0 + f);
    z = s * s;
    i = hx - 0x6147A;
    w = z * z;
    j = 0x6B851 - hx;
    t1 = w * ppc_fmadd(w, ppc_fmadd(LOG_LG6, w, LOG_LG4), LOG_LG2);
    t2 = z * ppc_fmadd(w, ppc_fmadd(w, ppc_fmadd(LOG_LG7, w, LOG_LG5), LOG_LG3), LOG_LG1);
    dk = (f64)k;
    i |= j;
    R = t2 + t1;
    if (i > 0) {
        hfsq = 0.5 * f * f;
        if (k == 0) {
            return f - ppc_fnmsub(s, hfsq + R, hfsq);
        }
        return ppc_fmsub(LOG_LN2_HI, dk, (hfsq - ppc_fmadd(s, hfsq + R, LOG_LN2_LO * dk)) - f);
    }
    if (k == 0) {
        return ppc_fnmsub(s, f - R, f);
    }
    return ppc_fmsub(LOG_LN2_HI, dk, ppc_fmsub(s, f - R, LOG_LN2_LO * dk) - f);
}

/* ---- e_log10.c --------------------------------------------------------------------------------------------------- */

#define LOG10_TWO54 0x1.0p+54
#define LOG10_IVLN10 0x1.BCB7B1526E50Ep-2
#define LOG10_2HI 0x1.34413509F6000p-2
#define LOG10_2LO 0x1.9FEF311F12B36p-42

/* The decimal logarithm; -inf (errno EDOM) for +-0, NaN (errno EDOM) for x < 0. */
/* @orig main 0x80085EF8 */
f64 msl_ieee754_log10(f64 x) {
    f64 y, z;
    s32 i, k, hx;
    u32 lx;

    hx = msl_hi(x);
    lx = msl_lo(x);
    k = 0;
    if (hx < 0x00100000) { /* x < 2**-1022 */
        if (((hx & 0x7FFFFFFF) | (s32)lx) == 0) {
            g_msl_errno = MSL_EDOM;
            return -LOG10_TWO54 / s_msl_log10_zero; /* log(+-0) = -inf */
        }
        if (hx < 0) {
            g_msl_errno = MSL_EDOM;
            return (x - x) / s_msl_log10_zero; /* log(-#) = NaN */
        }
        k -= 54;
        x *= LOG10_TWO54; /* a denormal: scaled up */
        hx = msl_hi(x);
    }
    if (hx >= 0x7FF00000) {
        return x + x;
    }
    k += (hx >> 20) - 1023;
    i = (s32)(((u32)k & 0x80000000u) >> 31);
    hx = (hx & 0x000FFFFF) | ((0x3FF - i) << 20);
    y = (f64)(k + i);
    x = msl_with_hi(x, hx);
    z = ppc_fmadd(LOG10_2LO, y, LOG10_IVLN10 * msl_ieee754_log(x));
    return ppc_fmadd(LOG10_2HI, y, z);
}

/* ---- e_pow.c ----------------------------------------------------------------------------------------------------- */

static const f64 s_pow_bp[2] = {1.0, 1.5};
static const f64 s_pow_dp_h[2] = {0.0, 0x1.2B80340000000p-1};
static const f64 s_pow_dp_l[2] = {0.0, 0x1.CFDEB43CFD006p-27};

#define POW_TWO53 0x1.0p+53
#define POW_HUGE 0x1.7E43C8800759Cp+996 /* 1e300 */
#define POW_TINY 0x1.56E1FC2F8F359p-997 /* 1e-300 */
#define POW_L1 0x1.3333333333303p-1
#define POW_L2 0x1.B6DB6DB6FABFFp-2
#define POW_L3 0x1.55555518F264Dp-2
#define POW_L4 0x1.17460A91D4101p-2
#define POW_L5 0x1.D864A93C9DB65p-3
#define POW_L6 0x1.A7E284A454EEFp-3
#define POW_P1 0x1.555555555553Ep-3
#define POW_P2 -0x1.6C16C16BEBD93p-9
#define POW_P3 0x1.1566AAF25DE2Cp-14
#define POW_P4 -0x1.BBD41C5D26BF1p-20
#define POW_P5 0x1.6376972BEA4D0p-25
#define POW_LG2 0x1.62E42FEFA39EFp-1
#define POW_LG2_H 0x1.62E4300000000p-1
#define POW_LG2_L -0x1.05C610CA86C39p-29
#define POW_OVT 0x1.71547652B82FEp-54
#define POW_CP 0x1.EC709DC3A03FDp-1
#define POW_CP_H 0x1.EC709E0000000p-1
#define POW_CP_L -0x1.E2FE0145B01F5p-28
#define POW_IVLN2 0x1.71547652B82FEp+0
#define POW_IVLN2_H 0x1.7154760000000p+0
#define POW_IVLN2_L 0x1.4AE0BF85DDF44p-26

/* x to the power y. MSL's deviations from fdlibm: (x < 0) ** (not an integer) sets errno EDOM and gives MSL's NaN;
 * |y| > 2**31 with x not close to 1 gives +inf or +0 without the sign of an odd power; y = 0.5 is MSL's inline sqrt;
 * the |1 - x| tiny case takes t = x - 1. */
/* @orig main 0x80086008 */
f64 msl_ieee754_pow(f64 x, f64 y) {
    f64 z, ax, z_h, z_l, p_h, p_l;
    f64 y1, t1, t2, r, s, t, u, v, w;
    s32 i, j, k, yisint, n;
    s32 hx, hy, ix, iy;
    u32 lx, ly;

    hx = msl_hi(x);
    lx = msl_lo(x);
    hy = msl_hi(y);
    ly = msl_lo(y);
    ix = hx & 0x7FFFFFFF;
    iy = hy & 0x7FFFFFFF;

    /* y == 0: x ** 0 = 1 */
    if ((iy | (s32)ly) == 0) {
        return 1.0;
    }
    /* +-NaN: x + y */
    if (ix > 0x7FF00000 || (ix == 0x7FF00000 && lx != 0) || iy > 0x7FF00000 || (iy == 0x7FF00000 && ly != 0)) {
        return x + y;
    }
    /* x < 0: is y an odd integer (1), an even integer (2) or neither (0)? */
    yisint = 0;
    if (hx < 0) {
        if (iy >= 0x43400000) {
            yisint = 2;
        } else if (iy >= 0x3FF00000) {
            k = (iy >> 20) - 0x3FF;
            if (k > 20) {
                j = (s32)(ly >> (52 - k));
                if (((u32)j << (52 - k)) == ly) {
                    yisint = 2 - (j & 1);
                }
            } else if (ly == 0) {
                j = iy >> (20 - k);
                if ((j << (20 - k)) == iy) {
                    yisint = 2 - (j & 1);
                }
            }
        }
    }
    /* special values of y */
    if (ly == 0) {
        if (iy == 0x7FF00000) { /* y is +-inf */
            if (((ix - 0x3FF00000) | (s32)lx) == 0) {
                return y - y; /* (+-1) ** +-inf is NaN */
            } else if (ix >= 0x3FF00000) {
                return hy >= 0 ? y : 0.0; /* (|x| > 1) ** +-inf = inf, 0 */
            } else {
                return hy < 0 ? -y : 0.0; /* (|x| < 1) ** -+inf = inf, 0 */
            }
        }
        if (iy == 0x3FF00000) { /* y is +-1 */
            if (hy < 0) {
                return 1.0 / x;
            }
            return x;
        }
        if (hy == 0x40000000) {
            return x * x; /* y is 2 */
        }
        if (hy == 0x3FE00000 && hx >= 0) {
            return ppc_msl_sqrt(x); /* y is 0.5, x >= +0 */
        }
    }

    ax = fabs(x);
    /* special values of x */
    if (lx == 0) {
        if (ix == 0x7FF00000 || ix == 0 || ix == 0x3FF00000) {
            z = ax; /* x is +-0, +-inf, +-1 */
            if (hy < 0) {
                z = 1.0 / z;
            }
            if (hx < 0) {
                if (((ix - 0x3FF00000) | yisint) == 0) {
                    z = (z - z) / (z - z); /* (-1) ** not an integer is NaN */
                } else if (yisint == 1) {
                    z = -z; /* (x < 0) ** odd = -(|x| ** odd) */
                }
            }
            return z;
        }
    }

    n = (hx >> 31) + 1;
    /* (x < 0) ** (not an integer) is NaN */
    if ((n | yisint) == 0) {
        g_msl_errno = MSL_EDOM;
        return msl_nan();
    }
    s = 1.0; /* the sign of the result: -1 for (negative) ** (odd integer) */
    if ((n | (yisint - 1)) == 0) {
        s = -1.0;
    }

    if (iy > 0x41E00000) {     /* |y| > 2**31 */
        if (iy > 0x43F00000) { /* |y| > 2**64: overflow or underflow */
            if (ix <= 0x3FEFFFFF) {
                return hy < 0 ? INFINITY : 0.0;
            }
            if (ix >= 0x3FF00000) {
                return hy > 0 ? INFINITY : 0.0;
            }
        }
        /* overflow or underflow if x is not close to one */
        if (ix < 0x3FEFFFFF) {
            return hy < 0 ? INFINITY : 0.0;
        }
        if (ix > 0x3FF00000) {
            return hy > 0 ? INFINITY : 0.0;
        }
        /* |1 - x| <= 2**-20: log(x) by x - x^2/2 + x^3/3 - x^4/4 */
        t = x - 1.0;
        w = (t * t) * ppc_fnmsub(t, ppc_fnmsub(0.25, t, 0.3333333333333333), 0.5);
        u = POW_IVLN2_H * t;
        v = ppc_fmsub(POW_IVLN2_L, t, POW_IVLN2 * w);
        t1 = msl_with_lo(u + v, 0);
        t2 = v - (t1 - u);
    } else {
        f64 ss, s2, s_h, s_l, t_h, t_l;

        n = 0;
        /* a denormal */
        if (ix < 0x00100000) {
            ax *= POW_TWO53;
            n -= 53;
            ix = msl_hi(ax);
        }
        n += (ix >> 20) - 0x3FF;
        j = ix & 0x000FFFFF;
        /* the interval */
        ix = j | 0x3FF00000; /* normalised */
        if (j <= 0x3988E) {
            k = 0; /* |x| < sqrt(3/2) */
        } else if (j < 0xBB67A) {
            k = 1; /* |x| < sqrt(3) */
        } else {
            k = 0;
            n += 1;
            ix -= 0x00100000;
        }
        ax = msl_with_hi(ax, ix);

        /* ss = s_h + s_l = (x - 1) / (x + 1) or (x - 1.5) / (x + 1.5) */
        u = ax - s_pow_bp[k];
        v = 1.0 / (ax + s_pow_bp[k]);
        ss = u * v;
        s_h = msl_with_lo(ss, 0);
        /* t_h = ax + bp[k], high part */
        t_h = msl_from_words(((ix >> 1) | 0x20000000) + 0x00080000 + (k << 18), 0);
        t_l = ax - (t_h - s_pow_bp[k]);
        s_l = v * ppc_fnmsub(s_h, t_l, ppc_fnmsub(s_h, t_h, u)); /* v * ((u - s_h * t_h) - s_h * t_l) */
        /* log(ax) */
        s2 = ss * ss;
        r = (s2 * s2) *
            ppc_fmadd(
                s2, ppc_fmadd(s2, ppc_fmadd(s2, ppc_fmadd(s2, ppc_fmadd(POW_L6, s2, POW_L5), POW_L4), POW_L3), POW_L2),
                POW_L1);
        r = ppc_fmadd(s_l, s_h + ss, r);
        s2 = s_h * s_h;
        t_h = msl_with_lo((3.0 + s2) + r, 0);
        t_l = r - ((t_h - 3.0) - s2);
        /* u + v = ss * (1 + ...) */
        u = s_h * t_h;
        v = ppc_fmadd(s_l, t_h, t_l * ss);
        /* 2 / (3 log2) * (ss + ...) */
        p_h = msl_with_lo(u + v, 0);
        p_l = v - (p_h - u);
        z_h = POW_CP_H * p_h; /* cp_h + cp_l = 2 / (3 * log2) */
        z_l = s_pow_dp_l[k] + ppc_fmadd(POW_CP_L, p_h, POW_CP * p_l);
        /* log2(ax) = (ss + ...) * 2 / (3 * log2) = n + dp_h + z_h + z_l */
        t = (f64)n;
        t1 = msl_with_lo(t + ((z_h + z_l) + s_pow_dp_h[k]), 0);
        t2 = z_l - (((t1 - t) - s_pow_dp_h[k]) - z_h);
    }

    /* y = y1 + y2 (y1: y without its low word), (y1 + y2) * (t1 + t2) */
    y1 = msl_with_lo(y, 0);
    p_l = ppc_fmadd(t1, y - y1, y * t2);
    p_h = y1 * t1;
    z = p_l + p_h;
    j = msl_hi(z);
    i = (s32)msl_lo(z);
    if (j >= 0x40900000) { /* z >= 1024 */
        if (((j - 0x40900000) | i) != 0) {
            return POW_HUGE * (POW_HUGE * s); /* overflow */
        }
        if (p_l + POW_OVT > z - p_h) {
            return POW_HUGE * (POW_HUGE * s); /* overflow */
        }
    } else if ((j & 0x7FFFFFFF) >= 0x4090CC00) { /* z <= -1075 */
        if (((s32)((u32)j - 0xC090CC00u) | i) != 0) {
            return POW_TINY * (POW_TINY * s); /* underflow */
        }
        if (p_l <= z - p_h) {
            return POW_TINY * (POW_TINY * s); /* underflow */
        }
    }
    /* 2 ** (p_h + p_l) */
    i = j & 0x7FFFFFFF;
    k = (i >> 20) - 0x3FF;
    n = 0;
    if (i > 0x3FE00000) { /* |z| > 0.5: n = [z + 0.5] */
        n = j + (0x00100000 >> (k + 1));
        k = ((n & 0x7FFFFFFF) >> 20) - 0x3FF; /* the new k for n */
        t = msl_from_words(n & ~(0x000FFFFF >> k), 0);
        n = ((n & 0x000FFFFF) | 0x00100000) >> (20 - k);
        if (j < 0) {
            n = -n;
        }
        p_h -= t;
    }
    t = msl_with_lo(p_l + p_h, 0);
    u = POW_LG2_H * t;
    v = ppc_fmadd(POW_LG2, p_l - (t - p_h), POW_LG2_L * t);
    z = u + v;
    w = v - (z - u);
    t = z * z;
    t1 = z - t * ppc_fmadd(t, ppc_fmadd(t, ppc_fmadd(t, ppc_fmadd(POW_P5, t, POW_P4), POW_P3), POW_P2), POW_P1);
    r = (z * t1) / (t1 - 2.0) - ppc_fmadd(z, w, w);
    z = 1.0 - (r - z);
    j = msl_hi(z);
    j += (s32)((u32)n << 20);
    if ((j >> 20) <= 0) {
        z = ldexp(z, n); /* a denormal result */
    } else {
        z = msl_with_hi(z, msl_hi(z) + (s32)((u32)n << 20));
    }
    return s * z;
}

/* ---- e_rem_pio2.c ------------------------------------------------------------------------------------------------ */

/* 2/pi in 24-bit pieces (main.dol .rodata 0x80095408) */
static const s32 s_msl_two_over_pi[66] = {
    0xA2F983, 0x6E4E44, 0x1529FC, 0x2757D1, 0xF534DD, 0xC0DB62, 0x95993C, 0x439041, 0xFE5163, 0xABDEBB, 0xC561B7,
    0x246E3A, 0x424DD2, 0xE00649, 0x2EEA09, 0xD1921C, 0xFE1DEB, 0x1CB129, 0xA73EE8, 0x8235F5, 0x2EBB44, 0x84E99C,
    0x7026B4, 0x5F7E41, 0x3991D6, 0x398353, 0x39F49C, 0x845F8B, 0xBDF928, 0x3B1FF8, 0x97FFDE, 0x05980F, 0xEF2F11,
    0x8B5A0A, 0x6D1F6D, 0x367ECF, 0x27CB09, 0xB74F46, 0x3F669E, 0x5FEA2D, 0x7527BA, 0xC7EBE5, 0xF17B3D, 0x0739F7,
    0x8A5292, 0xEA6BFB, 0x5FB11F, 0x8D5D08, 0x560330, 0x46FC7B, 0x6BABF0, 0xCFBC20, 0x9AF436, 0x1DA9E3, 0x91615E,
    0xE61B08, 0x659985, 0x5F14A0, 0x68408D, 0xFFD880, 0x4D7327, 0x310606, 0x1556CA, 0x73A8C9, 0x60E27B, 0xC08C6B,
};

/* the high words of n * pi / 2, n = 1..32 (main.dol .rodata 0x80095510) */
static const s32 s_msl_npio2_hw[32] = {
    0x3FF921FB, 0x400921FB, 0x4012D97C, 0x401921FB, 0x401F6A7A, 0x4022D97C, 0x4025FDBB, 0x402921FB,
    0x402C463A, 0x402F6A7A, 0x4031475C, 0x4032D97C, 0x40346B9C, 0x4035FDBB, 0x40378FDB, 0x403921FB,
    0x403AB41B, 0x403C463A, 0x403DD85A, 0x403F6A7A, 0x40407E4C, 0x4041475C, 0x4042106C, 0x4042D97C,
    0x4043A28C, 0x40446B9C, 0x404534AC, 0x4045FDBB, 0x4046C6CB, 0x40478FDB, 0x404858EB, 0x404921FB,
};

#define REM_TWO24 0x1.0p+24
#define REM_INVPIO2 0x1.45F306DC9C883p-1
#define REM_PIO2_1 0x1.921FB54400000p+0
#define REM_PIO2_1T 0x1.0B4611A626331p-34
#define REM_PIO2_2 0x1.0B4611A600000p-34
#define REM_PIO2_2T 0x1.3198A2E037073p-69
#define REM_PIO2_3 0x1.3198A2E000000p-69
#define REM_PIO2_3T 0x1.B839A252049C1p-104

/* x reduced by a multiple n of pi / 2: y[0] + y[1] = x - n * pi / 2; returns n. */
/* @orig main 0x800868BC */
s32 msl_ieee754_rem_pio2(f64 x, f64* y) {
    f64 z, w, t, r, fn;
    f64 tx[3];
    s32 e0, i, j, nx, n, ix, hx;

    hx = msl_hi(x);
    ix = hx & 0x7FFFFFFF;
    if (ix <= 0x3FE921FB) { /* |x| ~<= pi/4: no reduction */
        y[0] = x;
        y[1] = 0.0;
        return 0;
    }
    if (ix < 0x4002D97C) { /* |x| < 3pi/4: n = +-1 */
        if (hx > 0) {
            z = x - REM_PIO2_1;
            if (ix != 0x3FF921FB) { /* 33 + 53 bits of pi are enough */
                y[0] = z - REM_PIO2_1T;
                y[1] = (z - y[0]) - REM_PIO2_1T;
            } else { /* near pi/2: 33 + 33 + 53 bits of pi */
                z -= REM_PIO2_2;
                y[0] = z - REM_PIO2_2T;
                y[1] = (z - y[0]) - REM_PIO2_2T;
            }
            return 1;
        } else {
            z = x + REM_PIO2_1;
            if (ix != 0x3FF921FB) {
                y[0] = z + REM_PIO2_1T;
                y[1] = (z - y[0]) + REM_PIO2_1T;
            } else {
                z += REM_PIO2_2;
                y[0] = z + REM_PIO2_2T;
                y[1] = (z - y[0]) + REM_PIO2_2T;
            }
            return -1;
        }
    }
    if (ix <= 0x413921FB) { /* |x| ~<= 2^19 * (pi/2): medium size */
        t = fabs(x);
        n = ppc_fctiwz(ppc_fmadd(REM_INVPIO2, t, 0.5));
        fn = (f64)n;
        r = ppc_fnmsub(REM_PIO2_1, fn, t); /* t - fn * pio2_1 */
        w = REM_PIO2_1T * fn;              /* 1st round, good to 85 bits */
        if (n < 32 && ix != s_msl_npio2_hw[n - 1]) {
            y[0] = r - w; /* quick check: no cancellation */
        } else {
            j = ix >> 20;
            y[0] = r - w;
            i = j - ((msl_hi(y[0]) >> 20) & 0x7FF);
            if (i > 16) { /* a 2nd iteration, good to 118 bits */
                t = r;
                w = REM_PIO2_2 * fn;
                r = t - w;
                w = ppc_fmsub(REM_PIO2_2T, fn, (t - r) - w);
                y[0] = r - w;
                i = j - ((msl_hi(y[0]) >> 20) & 0x7FF);
                if (i > 49) { /* a 3rd iteration, 151 bits */
                    t = r;
                    w = REM_PIO2_3 * fn;
                    r = t - w;
                    w = ppc_fmsub(REM_PIO2_3T, fn, (t - r) - w);
                    y[0] = r - w;
                }
            }
        }
        y[1] = (r - y[0]) - w;
        if (hx < 0) {
            y[0] = -y[0];
            y[1] = -y[1];
            return -n;
        }
        return n;
    }
    /* large arguments */
    if (ix >= 0x7FF00000) { /* inf or NaN */
        y[0] = y[1] = x - x;
        return 0;
    }
    /* z = scalbn(|x|, ilogb(x) - 23) */
    e0 = (ix >> 20) - 1046;
    z = msl_from_words(ix - (e0 << 20), msl_lo(x));
    for (i = 0; i < 2; i++) {
        tx[i] = (f64)ppc_fctiwz(z);
        z = REM_TWO24 * (z - tx[i]);
    }
    tx[2] = z;
    nx = 3;
    while (tx[nx - 1] == 0.0) {
        nx--; /* skip zero terms */
    }
    n = msl_kernel_rem_pio2(tx, y, e0, nx, 2, s_msl_two_over_pi);
    if (hx < 0) {
        y[0] = -y[0];
        y[1] = -y[1];
        return -n;
    }
    return n;
}

/* ---- k_cos.c ----------------------------------------------------------------------------------------------------- */

#define KCOS_C1 0x1.555555555554Cp-5
#define KCOS_C2 -0x1.6C16C16C15177p-10
#define KCOS_C3 0x1.A01A019CB1590p-16
#define KCOS_C4 -0x1.27E4F809C52ADp-22
#define KCOS_C5 0x1.1EE9EBDB4B1C4p-29
#define KCOS_C6 -0x1.8FAE9BE8838D4p-37

/* cos(x + y) on [-pi/4, pi/4] (y: the tail of x). */
/* @orig main 0x80086C5C */
f64 msl_kernel_cos(f64 x, f64 y) {
    f64 a, hz, z, r, qx;
    s32 ix;

    ix = msl_hi(x) & 0x7FFFFFFF;
    if (ix < 0x3E400000) { /* |x| < 2**-27 */
        if (ppc_fctiwz(x) == 0) {
            return 1.0;
        }
    }
    z = x * x;
    r = z * ppc_fmadd(
                z, ppc_fmadd(z, ppc_fmadd(z, ppc_fmadd(z, ppc_fmadd(KCOS_C6, z, KCOS_C5), KCOS_C4), KCOS_C3), KCOS_C2),
                KCOS_C1);
    if (ix < 0x3FD33333) { /* |x| < 0.3 */
        return 1.0 - ppc_fmsub(0.5, z, ppc_fmsub(z, r, x * y));
    }
    if (ix > 0x3FE90000) { /* |x| > 0.78125 */
        qx = 0.28125;
    } else {
        qx = msl_from_words(ix - 0x00200000, 0); /* x / 4 */
    }
    hz = ppc_fmsub(0.5, z, qx);
    a = 1.0 - qx;
    return a - (hz - ppc_fmsub(z, r, x * y));
}

/* ---- k_rem_pio2.c ------------------------------------------------------------------------------------------------ */

static const s32 s_msl_init_jk[4] = {2, 3, 4, 6}; /* main.dol .rodata 0x80095590 */
static const f64 s_msl_pio2[8] = {
    /* pi/2 in 24-bit pieces (main.dol .rodata 0x800955A0) */
    0x1.921FB40000000p+0,  0x1.4442D00000000p-24,  0x1.8469880000000p-48,  0x1.8CC5160000000p-72,
    0x1.01B8380000000p-96, 0x1.A252040000000p-120, 0x1.3822280000000p-145, 0x1.9F31D00000000p-169,
};

#define KREM_TWO24 0x1.0p+24
#define KREM_TWON24 0x1.0p-24

/* Reduction of a large x (given as nx 24-bit pieces x[i] * 2**(e0 - 24 i)) by pi / 2 with the bits of 2 / pi in
 * ipio2; y gets the result in prec + 1 doubles' worth of precision (0: 24 bits, 1: 53, 2: 64, 3: 113); returns the
 * last three bits of n. */
/* @orig main 0x80086D50 */
s32 msl_kernel_rem_pio2(const f64* x, f64* y, s32 e0, s32 nx, s32 prec, const s32* ipio2) {
    s32 jz, jx, jv, jp, jk, carry, n, iq[20], i, j, k, m, q0, ih;
    f64 z, fw, f[20], fq[20], q[20];

    /* jk + 1 terms of ipio2 */
    jk = s_msl_init_jk[prec];
    jp = jk;

    /* jx, jv, q0 (3 > q0) */
    jx = nx - 1;
    jv = (e0 - 3) / 24;
    if (jv < 0) {
        jv = 0;
    }
    q0 = e0 - 24 * (jv + 1);

    /* f[0] .. f[jx + jk] with f[jx + jk] = ipio2[jv + jk] */
    j = jv - jx;
    m = jx + jk;
    for (i = 0; i <= m; i++, j++) {
        f[i] = (j < 0) ? 0.0 : (f64)ipio2[j];
    }

    /* q[0] .. q[jk] */
    /* fusecheck: unrolled 24 (the assembly has each of the two q[] sums 8 + 1 times and the distillation 3 times;
     * the other three fused operations once) */
    for (i = 0; i <= jk; i++) {
        for (j = 0, fw = 0.0; j <= jx; j++) {
            fw = ppc_fmadd(x[j], f[jx + i - j], fw);
        }
        q[i] = fw;
    }

    jz = jk;
recompute:
    /* q[] distilled into iq[], reversed */
    for (i = 0, j = jz, z = q[jz]; j > 0; i++, j--) {
        fw = (f64)ppc_fctiwz(KREM_TWON24 * z);
        iq[i] = ppc_fctiwz(ppc_fnmsub(KREM_TWO24, fw, z));
        z = q[j - 1] + fw;
    }

    /* n */
    z = ldexp(z, q0);                         /* the actual value of z */
    z = ppc_fnmsub(8.0, floor(z * 0.125), z); /* trim off the integer >= 8 */
    n = ppc_fctiwz(z);
    z -= (f64)n;
    ih = 0;
    if (q0 > 0) { /* iq[jz - 1] is needed for n */
        i = iq[jz - 1] >> (24 - q0);
        n += i;
        iq[jz - 1] -= i << (24 - q0);
        ih = iq[jz - 1] >> (23 - q0);
    } else if (q0 == 0) {
        ih = iq[jz - 1] >> 23;
    } else if (z >= 0.5) {
        ih = 2;
    }

    if (ih > 0) { /* q > 0.5 */
        n += 1;
        carry = 0;
        for (i = 0; i < jz; i++) { /* 1 - q */
            j = iq[i];
            if (carry == 0) {
                if (j != 0) {
                    carry = 1;
                    iq[i] = 0x1000000 - j;
                }
            } else {
                iq[i] = 0xFFFFFF - j;
            }
        }
        if (q0 > 0) { /* rare case: chance is 1 in 12 */
            switch (q0) {
                case 1:
                    iq[jz - 1] &= 0x7FFFFF;
                    break;
                case 2:
                    iq[jz - 1] &= 0x3FFFFF;
                    break;
            }
        }
        if (ih == 2) {
            z = 1.0 - z;
            if (carry != 0) {
                z -= ldexp(1.0, q0);
            }
        }
    }

    /* is a recomputation needed? */
    if (z == 0.0) {
        j = 0;
        for (i = jz - 1; i >= jk; i--) {
            j |= iq[i];
        }
        if (j == 0) { /* yes */
            for (k = 1; iq[jk - k] == 0; k++) {
                /* k = the number of terms needed */
            }
            for (i = jz + 1; i <= jz + k; i++) { /* q[jz + 1] .. q[jz + k] */
                f[jx + i] = (f64)ipio2[jv + i];
                for (j = 0, fw = 0.0; j <= jx; j++) {
                    fw = ppc_fmadd(x[j], f[jx + i - j], fw);
                }
                q[i] = fw;
            }
            jz += k;
            goto recompute;
        }
    }

    /* chop off zero terms */
    if (z == 0.0) {
        jz -= 1;
        q0 -= 24;
        while (iq[jz] == 0) {
            jz--;
            q0 -= 24;
        }
    } else { /* z broken into 24 bits if necessary */
        z = ldexp(z, -q0);
        if (z >= KREM_TWO24) {
            fw = (f64)ppc_fctiwz(KREM_TWON24 * z);
            iq[jz] = ppc_fctiwz(ppc_fnmsub(KREM_TWO24, fw, z));
            jz += 1;
            q0 += 24;
            iq[jz] = ppc_fctiwz(fw);
        } else {
            iq[jz] = ppc_fctiwz(z);
        }
    }

    /* the integer chunks as floating point values */
    fw = ldexp(1.0, q0);
    for (i = jz; i >= 0; i--) {
        q[i] = fw * (f64)iq[i];
        fw *= KREM_TWON24;
    }

    /* PIo2[0 .. jp] * q[jz .. 0] */
    for (i = jz; i >= 0; i--) {
        for (fw = 0.0, k = 0; k <= jp && k <= jz - i; k++) {
            fw = ppc_fmadd(s_msl_pio2[k], q[i + k], fw);
        }
        fq[jz - i] = fw;
    }

    /* fq[] compressed into y[] */
    switch (prec) {
        case 0:
            fw = 0.0;
            for (i = jz; i >= 0; i--) {
                fw += fq[i];
            }
            y[0] = (ih == 0) ? fw : -fw;
            break;
        case 1:
        case 2:
            fw = 0.0;
            for (i = jz; i >= 0; i--) {
                fw += fq[i];
            }
            y[0] = (ih == 0) ? fw : -fw;
            fw = fq[0] - fw;
            for (i = 1; i <= jz; i++) {
                fw += fq[i];
            }
            y[1] = (ih == 0) ? fw : -fw;
            break;
        case 3: /* painful */
            for (i = jz; i > 0; i--) {
                fw = fq[i - 1] + fq[i];
                fq[i] += fq[i - 1] - fw;
                fq[i - 1] = fw;
            }
            for (i = jz; i > 1; i--) {
                fw = fq[i - 1] + fq[i];
                fq[i] += fq[i - 1] - fw;
                fq[i - 1] = fw;
            }
            for (fw = 0.0, i = jz; i >= 2; i--) {
                fw += fq[i];
            }
            if (ih == 0) {
                y[0] = fq[0];
                y[1] = fq[1];
                y[2] = fw;
            } else {
                y[0] = -fq[0];
                y[1] = -fq[1];
                y[2] = -fw;
            }
    }
    return n & 7;
}

/* ---- k_sin.c ----------------------------------------------------------------------------------------------------- */

#define KSIN_S1 -0x1.5555555555549p-3
#define KSIN_S2 0x1.111111110F8A6p-7
#define KSIN_S3 -0x1.A01A019C161D5p-13
#define KSIN_S4 0x1.71DE357B1FE7Dp-19
#define KSIN_S5 -0x1.AE5E68A2B9CEBp-26
#define KSIN_S6 0x1.5D93A5ACFD57Cp-33

/* sin(x + y) on [-pi/4, pi/4] (y: the tail of x, used when iy != 0). */
/* @orig main 0x80087BA4 */
f64 msl_kernel_sin(f64 x, f64 y, s32 iy) {
    f64 z, r, v;
    s32 ix;

    ix = msl_hi(x) & 0x7FFFFFFF;
    if (ix < 0x3E400000) { /* |x| < 2**-27 */
        if (ppc_fctiwz(x) == 0) {
            return x;
        }
    }
    z = x * x;
    v = z * x;
    r = ppc_fmadd(z, ppc_fmadd(z, ppc_fmadd(z, ppc_fmadd(KSIN_S6, z, KSIN_S5), KSIN_S4), KSIN_S3), KSIN_S2);
    if (iy == 0) {
        return ppc_fmadd(v, ppc_fmadd(z, r, KSIN_S1), x); /* x + v * (S1 + z * r) */
    }
    /* x - ((z * (0.5 * y - v * r) - y) - v * S1) */
    return x - ppc_fnmsub(KSIN_S1, v, ppc_fmsub(z, ppc_fmsub(0.5, y, v * r), y));
}

/* ---- s_cos.c ----------------------------------------------------------------------------------------------------- */

/* Double-precision cosine of x (radians), from the console math library. Used by msl_cosf and the
 * spline code. */
/* @orig main 0x80087E80 */
f64 msl_cos(f64 x) {
    f64 y[2];
    s32 n, ix;

    ix = msl_hi(x) & 0x7FFFFFFF;
    if (ix <= 0x3FE921FB) { /* |x| ~< pi/4 */
        return msl_kernel_cos(x, 0.0);
    }
    if (ix >= 0x7FF00000) { /* inf or NaN */
        return x - x;
    }
    /* reduce x to y[0] + y[1] (x minus n times pi/2) */
    n = msl_ieee754_rem_pio2(x, y);
    /* the quadrant n picks the kernel and the sign */
    switch (n & 3) {
        case 0:
            return msl_kernel_cos(y[0], y[1]);
        case 1:
            return -msl_kernel_sin(y[0], y[1], 1);
        case 2:
            return -msl_kernel_cos(y[0], y[1]);
        default:
            return msl_kernel_sin(y[0], y[1], 1);
    }
}

/* ---- s_sin.c ----------------------------------------------------------------------------------------------------- */

/* Double-precision sine of x (radians), from the console math library. Used by msl_sinf, mathutil,
 * the spline code and the wheel force feedback. */
/* @orig main 0x800883E8 */
f64 msl_sin(f64 x) {
    f64 y[2];
    s32 n, ix;

    ix = msl_hi(x) & 0x7FFFFFFF;
    if (ix <= 0x3FE921FB) { /* |x| ~< pi/4 */
        return msl_kernel_sin(x, 0.0, 0);
    }
    if (ix >= 0x7FF00000) { /* inf or NaN */
        return x - x;
    }
    n = msl_ieee754_rem_pio2(x, y);
    switch (n & 3) {
        case 0:
            return msl_kernel_sin(y[0], y[1], 1);
        case 1:
            return msl_kernel_cos(y[0], y[1]);
        case 2:
            return -msl_kernel_sin(y[0], y[1], 1);
        default:
            return -msl_kernel_cos(y[0], y[1]);
    }
}

/* ---- the wrappers (w_acos.c, w_log.c, w_log10.c, w_pow.c; MSL's float forms) ------------------------------------- */

/* Arc cosine of x (the console math library), used by mathutil and the spline code to turn cosines
 * into angles; returns an angle in [0, pi], or NaN when |x| > 1. */
/* @orig main 0x80088538 */
f64 msl_acos(f64 x) { return msl_ieee754_acos(x); }

/* Natural logarithm of x (the console math library); -inf for +-0, NaN (errno EDOM) for x < 0. */
/* @orig main 0x80088558 */
f64 msl_log(f64 x) { return msl_ieee754_log(x); }

/* Decimal logarithm of x (the console math library); the sound code uses it to turn volume levels
 * into decibels. -inf for +-0 and NaN for x < 0, both setting errno EDOM. */
/* @orig main 0x80088578 */
f64 msl_log10(f64 x) { return msl_ieee754_log10(x); }

/* x to the power y (the console math library); a negative x with a non-integer y sets errno EDOM. */
/* @orig main 0x80088598 */
f64 msl_pow(f64 x, f64 y) { return msl_ieee754_pow(x, y); }

/* Float version of msl_pow: computes x to the power y in double precision and returns it as f32. */
/* @orig main 0x800885B8 */
f32 msl_powf(f32 x, f32 y) { return (f32)msl_pow(x, y); }

/* Float version of msl_sin: computes the sine in double precision and returns it as f32. */
/* @orig main 0x80088600 */
f32 msl_sinf(f32 x) { return (f32)msl_sin(x); }

/* Float version of msl_cos: computes the cosine in double precision and returns it as f32. */
/* @orig main 0x80088624 */
f32 msl_cosf(f32 x) { return (f32)msl_cos(x); }
