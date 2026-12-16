/* bg_for.h - bg_for.c of main.rel: background 10 (Green Plant, models bg/bg_for; entry 10 of
 * background.c's function table): its patrol-lamp spot lights, the sun with its lens flare, the green
 * light that glows over the screen while the camera is inside the course's light box, the effect
 * emitters at points of the course, and (at the end of the file) the fixed camera "FixCameraExec" that
 * camera.c, game.c, the winning and customize modules use. */
/* Subsystem document: docs/game/courses.md */
#ifndef FZGX_MAIN_BG_FOR_H
#define FZGX_MAIN_BG_FOR_H

#define UNIT_main_rel_bg_for

#include "game.h"
#include "main/bg_common.h"

typedef struct GmaModel GmaModel;

/* ---- background 10 ---- */

/* Spot lights of the work block (bg_for_object_func panics "SPOT LIGHT OVER!" when the 32nd is
 * registered). */
#define BG_FOR_SPOT_MAX 32
/* Screens with a glow level (BgForWork.glow). */
#define BG_FOR_SCREEN_MAX 4
/* The glow level counts up to this while the camera is inside the light box, down to 0 outside. */
#define BG_FOR_GLOW_MAX 30

/* The work block of background 10 (BackgroundWork.work, 0x226C bytes on the console). */
typedef struct BgForWork {
    /* 0x0000 */ s32 spot_count;
    /* 0x0004 */ BgSpotLight spots[BG_FOR_SPOT_MAX]; /* the "PATLAMP_A".."PATLAMP_D" objects */
    /* 0x1584 */ GmaModel* leaf_model;               /* model "FOR_EFF_HA01" (not used by bg_for.c) */
    /* 0x1588 */ BgSun sun;                          /* object "FOR_SUN", flare model "FOR_RENZ_FREA" */
    /* 0x2260 */ GmaModel* glow_model;               /* model "FOR_EFF_GRNLIG" (bg_for_glow_draw) */
    /* 0x2264 */ s16 glow[BG_FOR_SCREEN_MAX];        /* per screen: 0..BG_FOR_GLOW_MAX */
} BgForWork;                                         /* size = 0x226C (console) */

/* A draw of the green glow queued into font.c's ordering table (bg_for_glow_queue). */
typedef struct BgForGlowNode {
    /* 0x0 */ void* next;                               /* link of the ordering table */
    /* 0x4 */ void (*draw)(struct BgForGlowNode* node); /* bg_for_glow_draw */
    /* 0x8 */ BgForWork* work;
} BgForGlowNode; /* size = 0xC (console) */

void bg_for_load(void);
void bg_for_init(void);
void bg_for_pre_update(void);
void bg_for_update(void);
void bg_for_free(void);
void bg_for_draw(void);
void bg_for_unused_hook(void);
s32 bg_for_model_func(s32 index, void* item);
s32 bg_for_object_func(s32 index, void* item);

/* ---- the fixed camera ---- */

/* A camera with a fixed position and perspective: fix_camera_init sets the defaults, the event
 * "FixCameraExec" (fix_camera_exec, registered by camera.c with the camera as argument) makes its view
 * matrix every frame. The customize module keeps one of its own. */
typedef struct FixCamera {
    /* 0x00 */ Vec eye;
    /* 0x0C */ Vec view_eye; /* eye of the last fix_camera_exec */
    /* 0x18 */ Vec at;
    /* 0x24 */ Vec up;
    /* 0x30 */ f32 fovy; /* degrees (prog_set_perspective) */
    /* 0x34 */ f32 aspect;
    /* 0x38 */ f32 near_z;
    /* 0x3C */ f32 far_z;
    /* 0x40 */ Mtx prev_view; /* view of the frame before */
    /* 0x70 */ Mtx view;      /* the view matrix (world -> camera) */
} FixCamera;                  /* size = 0xA0 */

/* g_fix_camera (g_fix_camera): the fixed camera of camera.c (its camera mode 11 points at it). */
extern FixCamera g_fix_camera;

void fix_camera_init(FixCamera* cam, f32 aspect);
void fix_camera_exec(void* arg);
void fix_camera_set(const Vec* eye, const Vec* at, const Vec* up);

#endif
