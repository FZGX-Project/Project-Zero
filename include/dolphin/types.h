/* Basic types used by the game code and the platform layer (GameCube SDK naming). */
#ifndef DOLPHIN_TYPES_H
#define DOLPHIN_TYPES_H

#include <stddef.h>
#include <stdint.h>

typedef int8_t s8;
typedef int16_t s16;
typedef int32_t s32;
typedef int64_t s64;
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef float f32;
typedef double f64;

typedef volatile s8 vs8;
typedef volatile s16 vs16;
typedef volatile s32 vs32;
typedef volatile u8 vu8;
typedef volatile u16 vu16;
typedef volatile u32 vu32;
typedef volatile f32 vf32;

typedef int BOOL;
#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif

#ifndef NULL
#define NULL ((void*)0)
#endif

#ifdef __cplusplus
#define DOLPHIN_EXTERN_C_BEGIN extern "C" {
#define DOLPHIN_EXTERN_C_END }
#else
#define DOLPHIN_EXTERN_C_BEGIN
#define DOLPHIN_EXTERN_C_END
#endif

#define ARRAY_COUNT(a) (sizeof(a) / sizeof((a)[0]))

#endif
