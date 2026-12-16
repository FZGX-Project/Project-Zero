/* Stand-in of the C library header for the console layout dump of tools/test/state_log.py (clang --target=powerpc-unknown-eabi has no C library). Declarations only. */
#pragma once
#include <stddef.h>
float sqrtf(float);
float fmaf(float, float, float);
double fma(double, double, double);
long lrintf(float);
float nextafterf(float, float);
double nextafter(double, double);
double sqrt(double);
float fabsf(float);
double fabs(double);
float sinf(float);float cosf(float);float atan2f(float,float);float acosf(float);float asinf(float);float tanf(float);float floorf(float);float ceilf(float);float powf(float,float);float fmodf(float,float);double floor(double);double ceil(double);double pow(double,double);double atan2(double,double);double sin(double);double cos(double);double tan(double);double acos(double);double asin(double);double atan(double);float atanf(float);double fmod(double,double);float logf(float);float expf(float);double log(double);double exp(double);
#define INFINITY __builtin_inff()
#define NAN __builtin_nanf("")
#define isnan __builtin_isnan
#define isinf __builtin_isinf
#define isfinite __builtin_isfinite
#define signbit __builtin_signbit
#define HUGE_VALF __builtin_huge_valf()
#define FP_NAN 0
#define FP_INFINITE 1
#define FP_ZERO 2
#define FP_SUBNORMAL 3
#define FP_NORMAL 4
#define fpclassify(x) __builtin_fpclassify(FP_NAN, FP_INFINITE, FP_NORMAL, FP_SUBNORMAL, FP_ZERO, x)
