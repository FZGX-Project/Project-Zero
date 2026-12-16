/* bg_lig.h - funcdb unit "bg_lig" of main.rel. bg_lig.c is the code of background ids 6 and 7
 * (Lightning; entries 6 and 7 of background.c's function table): the rain, the lightning flashes, the
 * fog they darken, the lightning bolts at points of the course, the spot lights and the rain ripples on
 * the wet road. The unit also holds (until their file names are known) the functions of the source files
 * after bg_lig.c: the heap map debug display, the stubs of the F-Zero AX arcade link, the lightning
 * bolt spawn and the smoke spawn (see the comment at the top of bg_lig.c). The rest of the funcdb unit
 * (main_rel 0xD720C-0xD8FC3) is bg_san.c (main/bg_san.h). */
/* Subsystem document: docs/game/courses.md */
#ifndef FZGX_MAIN_BG_LIG_H
#define FZGX_MAIN_BG_LIG_H

#define UNIT_main_rel_bg_lig

#include "game.h"
#include "main/bg_common.h"
#include "main/car_test.h"

typedef struct AvdispMatCallbackArgs AvdispMatCallbackArgs;
typedef struct ColiCoursePoint ColiCoursePoint;

/* ------------------------------------------------------------------------------------------------
 * bg_lig.c (background ids 6 and 7: Lightning)
 * --------------------------------------------------------------------------------------------- */

/* Spot lights of the work block (bg_lig_object_func panics "SPOT LIGHT OVER!" when the 32nd is
 * registered). */
#define BG_LIG_SPOT_MAX 32
/* Screens of the per-screen state. */
#define BG_LIG_SCREEN_MAX 4
/* Flashes of one lightning (BgLigFlash; bg_lig_flash_update starts 1..3 of them). */
#define BG_LIG_FLASH_MAX 5
/* Flash points (BgLigWork.points): BG_LIG_FLASH_POINT_NUM - 1 wander ahead of the machine, the last one
 * stays in front of the camera. */
#define BG_LIG_FLASH_POINT_NUM 4
/* Rain ripples: drop count levels and animation frames of the ripple textures. */
#define BG_LIG_RIPPLE_LEVELS 4
#define BG_LIG_RIPPLE_FRAMES 8
#define BG_LIG_SPLASH_SIZE 32 /* width and height of the splash texture (GX_TF_I4) */
#define BG_LIG_RIPPLE_SIZE 16 /* width and height of a ripple frame (GX_TF_IA4) */

/* A lightning: after `wait` frames, 1..3 flashes of random strength (0.5 or 1.0) and duration
 * (10..69 frames) light the sky one after the other; `level` (0..1) is how bright it is now. */
typedef struct BgLigFlash {
    /* 0x00 */ f32 level;                      /* brightness: the clear colour, the fog and the rain */
    /* 0x04 */ s32 index;                      /* the flash running now */
    /* 0x08 */ s32 count;                      /* flashes of this lightning (1..3) */
    /* 0x0C */ f32 strength[BG_LIG_FLASH_MAX]; /* added to level when the flash starts */
    /* 0x20 */ s32 duration[BG_LIG_FLASH_MAX]; /* frames until the next flash */
    /* 0x34 */ s32 wait;                       /* frames until the next lightning (0: one is running) */
    /* 0x38 */ s32 frames;                     /* frames left of the running flash */
} BgLigFlash;                                  /* size = 0x3C */

/* A point where a lightning flash could be shown: placed at random ahead of the camera's machine (or, for
 * the last one, in front of the camera), it drifts, turns and is placed again when it leaves the view.
 * bg_lig.c updates them every frame, but nothing in main.rel reads them. */
typedef struct BgLigFlashPoint {
    /* 0x00 */ Vec pos;
    /* 0x0C */ u8 unused_0C[0xC];
    /* 0x18 */ Vec scale; /* 136 * (1 - t) on every axis, t the random distance factor (-0.5..1) */
    /* 0x24 */ f32 size;  /* (90 + speed / 10) * (0.6..1); 70 for the point in front of the camera */
    /* 0x28 */ s16 rot;
    /* 0x2A */ s16 rot_speed; /* added to rot every frame */
    /* 0x2C */ s16 life;      /* counts down from 20; below -180 a far point is placed again */
    /* 0x2E */ u8 pad_2E[2];
} BgLigFlashPoint; /* size = 0x30 */

/* One animation frame of the rain ripples: a 16x16 GX_TF_IA4 texture with a random set of dots that
 * appear (0x10), fade (0x01) and vanish over three frames; used as the indirect texture that offsets the
 * splash texture. */
typedef struct BgLigRippleFrame {
    /* 0x000 */ _Alignas(32) u8 image[BG_LIG_RIPPLE_SIZE * BG_LIG_RIPPLE_SIZE];
    /* 0x100 */ GXTexObj texobj;
} BgLigRippleFrame; /* size = 0x120 (console) */

/* The rain ripples on the wet road objects ("LIG_GROUND_A"'s neighbours "Cnn_RAINROAD", drawn through the
 * material callback bg_lig_ripples_mat_callback): a 32x32 splash texture, offset by an animated indirect
 * texture with more drops the more upright the camera's machine is. */
typedef struct BgLigRipples {
    /* 0x0000 */ GXTexObj splash_texobj;
    /* 0x0020 */ _Alignas(32) u8 splash_image[BG_LIG_SPLASH_SIZE * BG_LIG_SPLASH_SIZE / 2]; /* GX_TF_I4 */
    /* 0x0220 */ BgLigRippleFrame frames[BG_LIG_RIPPLE_LEVELS][BG_LIG_RIPPLE_FRAMES];
    /* 0x2620 */ f32 offset_s; /* random texture offset, chosen every 8 frames */
    /* 0x2624 */ f32 offset_t;
    /* 0x2628 */ s16 drop_counts[BG_LIG_RIPPLE_LEVELS]; /* drops per frame of each level: 1, 4, 7, 10 */
    /* 0x2630 */ s16 level[BG_LIG_SCREEN_MAX];          /* per screen: the level drawn, -1 none */
    /* 0x2638 */ s16 scale_s; /* texture repeat along s (27 or 24 by the road object, bg_lig_object_func) */
    /* 0x263A */ s16 scale_t; /* along t (40 or 24), less the faster the camera moves */
} BgLigRipples; /* size = 0x2640 (console): the 32-byte aligned images make the structure 32-byte aligned
                 * (the last 4 bytes are padding) */

/* The work block of backgrounds 6 and 7 (BackgroundWork.work, 0xFD80 bytes on the console; natively
 * larger). */
typedef struct BgLigWork {
    /* 0x0000 */ f32 cam_move_sq[BG_LIG_SCREEN_MAX]; /* per screen: squared distance the camera moved since
                                                      * the last frame, at most 30 */
    /* 0x0010 */ u8 unused_0010[0x10];
    /* 0x0020 */ BgRain rain;
    /* 0xC040 */ BgLigFlash flash;
    /* 0xC07C */ BgLigFlashPoint points[BG_LIG_FLASH_POINT_NUM];
    /* 0xC13C */ u8 unused_C13C[4];
    /* 0xC140 */ BgLigRipples ripples;
    /* 0xE780 */ ScreenFog saved_fog[BG_LIG_SCREEN_MAX]; /* g_screen_fog of each screen while a flash darkens
                                                          * it (type -1: nothing saved) */
    /* 0xE7E0 */ s32 spot_count;
    /* 0xE7E4 */ BgSpotLight spots[BG_LIG_SPOT_MAX]; /* the "PATLAMP_A".."PATLAMP_D" objects */
    /* 0xFD64 */ s32 phys_object; /* index (in ColiCourse.objects) of the "REPAIRPOINT" object, -1 none (phys.c:
                                   * the model of the ETANK objects) */
    /* 0xFD68 */ u8 unused_FD68[0x18];
} BgLigWork; /* size = 0xFD80 (console) */

void bg_lig_load(void);
void bg_lig_init(void);
void bg_lig_pre_update(void);
void bg_lig_update(void);
void bg_lig_free(void);
void bg_lig_draw(void);
void bg_lig_unused_hook(void);
s32 bg_lig_model_func(s32 index, void* item);
s32 bg_lig_object_func(s32 index, void* item);

/* ------------------------------------------------------------------------------------------------
 * The source files after bg_lig.c (names unknown)
 * --------------------------------------------------------------------------------------------- */

/* Heap map (debug, not called): a bar showing main memory, the arena, and the cells of a heap. */
void heap_map_draw(s32 heap, Vec* pos, f32 width, f32 height);

/* The F-Zero AX arcade link. The console game has only stubs that report "no link"; the names say what
 * the selection screens (sel.c, archive.c, car_marker.c) use them for. */
u8 ax_link_is_cabinet(void);
u8 ax_link_is_connected(void);
u8 ax_link_is_client(void);
u8 ax_link_is_host(void);
u8 ax_link_check_state(s32 state);
u8 ax_link_challenger_entered(void);
u8 ax_link_get_own_player(void);
u8 ax_link_get_custom_record(u8 player);
u8 ax_link_get_player_name(u8 player, char* name);
void ax_link_reset(void);
void ax_link_get_machine(u8 player, s8* machine, s8* color);
u8 ax_link_player_present(u8 player);

/* A lightning bolt (effect kind 19) at `pos` reaching to `end`, when either point can be seen and both are
 * at least 2000 from every camera. */
void bg_lig_bolt_spawn(const Vec* end, const Vec* pos, s16 core);

/* A puff of smoke (effect kind 13) rising from a course point every 20 frames when a camera is near (bg_for.c:
 * the points with flag 2, size 6). */
void bg_smoke_spawn(const ColiCoursePoint* point, f32 size);

#endif
