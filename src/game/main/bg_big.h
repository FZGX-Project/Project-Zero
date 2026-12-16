/* bg_big.h - bg_big.c of main.rel: backgrounds 4 and 5 (Big Blue; entries 4 and 5 of background.c's function
 * table; model list "OCE_LIGHTMAP_A", "OCE_WAVE_PAT_B", "OCE_NAMI_", "OCN_POOL", "BIGBLUE_RENZ_FREA01", object
 * list "_ltmp", "_ltmp2", "OCE_CASCADE_", "OCE_C27_CASCADE", "OCN_POOL", "CUBE_GATE_A_LOD", "CUBE_B_A_LOD",
 * "CUBE_D_A_LOD", "BIGBLUE_SUN01"): the texture animation of the ocean wave pattern, the pools and the sun with
 * its lens flare.
 *
 * The code has no file name string; the file is named after the background's model folder ("bg_big", as bg_san.c
 * for "bg_san"). It spans main_rel 0xDA7B8-0xDAD67 (.rodata 0x6628-0x6637), between bg_san.c and bg_por.c;
 * funcdb lists it under "bg_san" (tools/decomp/unit_overrides.csv moves it here). */
/* Subsystem document: docs/game/courses.md */
#ifndef FZGX_MAIN_BG_BIG_H
#define FZGX_MAIN_BG_BIG_H

#define UNIT_main_rel_bg_big

#include "game.h"
#include "dol/avload.h"
#include "main/bg_common.h"

/* Pool objects ("OCN_POOL") bg_big_object_func keeps. */
#define BG_BIG_POOL_MAX 30
/* Screens (BgBigWork.unk_9A0). */
#define BG_BIG_SCREEN_MAX 4

/* A pool object of the course ("OCN_POOL"): its place as bg_big_object_func found it. Nothing in bg_big.c reads
 * them. */
typedef struct BgBigPool {
    /* 0x00 */ ColiObject* obj;
    /* 0x04 */ Vec pos;
    /* 0x10 */ Vec up;     /* the object's y axis (rotation only) */
    /* 0x1C */ Mtx mtx;    /* the object's transform (translation, rotation z/y/x, scale) */
    /* 0x4C */ f32 radius; /* the largest scale component */
} BgBigPool;               /* size = 0x50 (console) */

/* The work block of backgrounds 4 and 5 (BackgroundWork.work, 0x18B0 bytes on the console; natively larger). */
typedef struct BgBigWork {
    /* 0x000 */ u8 unused_000[0x10];
    /* 0x010 */ s32 pool_count;
    /* 0x014 */ BgBigPool pools[BG_BIG_POOL_MAX];
    /* 0x974 */ u8 unused_974[0x2C];
    /* 0x9A0 */ s32 unk_9A0[BG_BIG_SCREEN_MAX]; /* per screen; bg_big_init keeps them across bg_init_objects */
    /* 0x9B0 */ u8 unused_9B0[0x140];
    /* 0xAF0 */ f32 pool_radius; /* bounding radius of the model "OCN_POOL" */
    /* 0xAF4 */ u8 unused_AF4[0xE0];
    /* 0xBD4 */ GXTexObj* wave_tex; /* the texture of the model "OCE_WAVE_PAT_B" (bg_cas.c's texture animation) */
    /* 0xBD8 */ BgSun sun;          /* "BIGBLUE_SUN01" with the lens flare "BIGBLUE_RENZ_FREA01" */
} BgBigWork;                        /* size = 0x18B0 (console) */

void bg_big_load(void);
void bg_big_init(void);
void bg_big_pre_update(void);
void bg_big_update(void);
void bg_big_free(void);
void bg_big_draw(void);
void bg_big_unused_hook(void);
s32 bg_big_model_func(s32 index, void* item);
s32 bg_big_object_func(s32 index, void* item);

#endif
