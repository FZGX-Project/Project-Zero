/* bg_por.h - bg_por.c of main.rel: backgrounds 2 and 3 (Port Town; entries 2 and 3 of background.c's function
 * table; model list "___" (none), object list "S_SHIP"): the rain and the contrails of the airships ("S_SHIP"
 * objects: two ribbons from the tips at +-25 * scale.x on the object's y axis).
 *
 * The code has no file name string; the file is named after the background's model folder ("bg_por", as bg_san.c
 * for "bg_san"). It spans main_rel 0xDAD68-0xDC203 (.rodata 0x6638-0x66CF, .data 0x3DC70, .bss 0x7ADB8), between
 * bg_big.c and bg_for.c; funcdb lists it under "bg_san" (tools/decomp/unit_overrides.csv moves it here). */
/* Subsystem document: docs/game/courses.md */
#ifndef FZGX_MAIN_BG_POR_H
#define FZGX_MAIN_BG_POR_H

#define UNIT_main_rel_bg_por

#include "game.h"
#include "main/bg_common.h"

/* Airships ("S_SHIP" objects) bg_por_object_func keeps. */
#define BG_POR_SHIP_MAX 20
/* Points of each contrail ribbon (a ring). */
#define BG_POR_TRAIL_LEN 128
/* Screens (BgPorWork.cam_move_sq). */
#define BG_POR_SCREEN_MAX 4

/* A point of a contrail ribbon. */
typedef struct BgPorTrailPoint {
    /* 0x0 */ Vec pos;
    /* 0xC */ f32 t; /* texture coordinate along the ribbon */
} BgPorTrailPoint;   /* size = 0x10 */

/* The contrail of an airship: two ribbons (left: the tip at +25 * scale.x on the ship's y axis, right: -25),
 * one point per two frames. */
typedef struct BgPorContrail {
    /* 0x000 */ s16 head; /* the newest point of left / right */
    /* 0x002 */ u8 pad_002[2];
    /* 0x004 */ f32 tex_t; /* texture coordinate of the newest point (drops by 0.1 per unit flown; the older
                              points rise by 0.02 per unit) */
    /* 0x008 */ BgPorTrailPoint left[BG_POR_TRAIL_LEN];
    /* 0x808 */ BgPorTrailPoint right[BG_POR_TRAIL_LEN];
} BgPorContrail; /* size = 0x1008 */

/* An airship ("S_SHIP" scene object) with its contrail. */
typedef struct BgPorShip {
    /* 0x00 */ ColiObject* obj;
    /* 0x04 */ Vec prev_pos; /* the object position at the last contrail point */
    /* 0x10 */ s32 points_added; /* contrail points added (up to 248): drawn from 128 on, fading in until 248 */
    /* 0x14 */ f32 fade;     /* 1 up to 2000 from the nearest camera, 0 from 2500 */
    /* 0x18 */ BgPorContrail contrail;
} BgPorShip; /* size = 0x1020 (console) */

/* The work block of backgrounds 2 and 3 (BackgroundWork.work, 0x202C0 bytes on the console; natively larger). */
typedef struct BgPorWork {
    /* 0x00000 */ f32 cam_move_sq[BG_POR_SCREEN_MAX]; /* per screen, for the rain (bg_lig.c's BgLigWork.cam_move_sq);
                                                       * nothing in bg_por.c sets it */
    /* 0x00010 */ s32 ship_count;
    /* 0x00014 */ BgPorShip ships[BG_POR_SHIP_MAX];
    /* 0x14294 */ u8 unused_14294[0xC];
    /* 0x142A0 */ BgRain rain;
} BgPorWork; /* size = 0x202C0 (console) */

void bg_por_load(void);
void bg_por_init(void);
void bg_por_pre_update(void);
void bg_por_update(void);
void bg_por_free(void);
void bg_por_draw(void);
void bg_por_unused_hook(void);
s32 bg_por_model_func(s32 index, void* item);
s32 bg_por_object_func(s32 index, void* item);

#endif
