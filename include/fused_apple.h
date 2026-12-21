/* fused_apple.h - fma / fmaf for clang on ARM64 (macOS). Clang compiles -fmaf(a, c, b) to one fnmadd, which computes
 * (-(a * c)) - b: the same value, but +0 where the negated result of the console's fnmadds / fnmsubs is -0
 * (docs/FLOATS.md "Fused multiply-add"). The empty asm statement takes the result as it is, so that a negation after it
 * stays an operation of its own. Included after <math.h>; empty on other systems. */
#ifndef FZGX_FUSED_APPLE_H
#define FZGX_FUSED_APPLE_H

#ifdef __APPLE__

static inline float fzgx_fmaf(float a, float c, float b) {
    float r = fmaf(a, c, b);
    __asm__("" : "+w"(r));
    return r;
}
static inline double fzgx_fma(double a, double c, double b) {
    double r = fma(a, c, b);
    __asm__("" : "+w"(r));
    return r;
}
#define fmaf fzgx_fmaf
#define fma fzgx_fma

#endif

#endif
