/* bg_common.h - bg_common.c of main.rel: what the stage backgrounds share. The spot lights (light beam
 * models with a glow and a flare that fade with the visibility of their source), the sun with its lens
 * flare, the rain, the "noise" warp of the objects named "*_NOISE", the lap counter / final lap panels of
 * the start gate ("GATEWAKU01", "GATEPANEL01", "GATEPANEL02") and the video screen that flies in front of
 * the camera during the start countdown ("compo": 210 JPEG frames of jpeg/compo.arc, streamed from ARAM
 * and decoded by a thread). background.c calls bg_common_init / _init_objects / _pre_update / _update /
 * _free for every background. */
/* Subsystem document: docs/game/courses.md */
#ifndef FZGX_MAIN_BG_COMMON_H
#define FZGX_MAIN_BG_COMMON_H
#define UNIT_main_rel_bg_common

#include "game.h"
#include "main/background.h"
#include "main/avline.h"
#include "dol/avdisp_mat.h"
#include "dolphin/arq.h"

/* g_course_unit_length (g_course_unit_length, dtk size 8): 1/512 of the length of the course, set when
 * the course collision is loaded (stcoli.c coli_course_load). It is not bg_common.c's: enemy_ctrl.c defines
 * it (its .bss 0x7AC88; enemy_ctrl.h declares it too); get_line.c (main_rel 0x1071E8) steps along the course
 * in these units. Declared here because stcoli.c already includes this header for it. */
extern f32 g_course_unit_length;

/* g_bg_phys_model_object (g_bg_phys_model_object): index in the course's scene objects
 * (ColiCourse.objects) of the object whose model phys.c gives its FLAG0 objects ([0], the object "FLAG")
 * and ETANK objects ([1], "REPAIRPOINT"); bg_common_object_func sets them, bg_common_init resets them to -1. */
extern s32 g_bg_phys_model_object[2];

typedef struct ColiObject ColiObject;
typedef struct GmaModel GmaModel;

/* ---- spot lights ---- */

/* BgSpotLight.flags */
/* bg_spot_update turns the object by its animation curves; drawn at the object (otherwise at the
 * light's own pos/scale/rot) */
#define BG_SPOT_FLAG_ANIMATED 0x40000000u
/* colour kinds of bg_aur.c (bg_aur_object_func, bg_aur_spots_update) */
#define BG_SPOT_FLAG_WHITE 0x10000000u    /* blue-white light */
#define BG_SPOT_FLAG_RED 0x20000000u      /* red light (without either flag the colour pulses) */
#define BG_SPOT_FLAG_NO_BEAM 0x08000000u /* bg_spot_draw leaves out the beam (only the glow and flares) */

/* Points of a spot light whose depth is read back from the frame buffer (bg_spot_draw). */
#define BG_SPOT_PEEK_MAX 4

/* A spot light of a background: a scene object of the course (a light beam) that turns by its
 * animation and is drawn with a colour by effect model 20 (the beam and the flare) and 23 (the glow)
 * of g_efcmdl_gma. bg_spot_init / bg_spot_free / bg_spot_update (once per screen) / bg_spot_draw work on
 * it; the backgrounds keep arrays of them in their work blocks (bg_aur.c, bg_for.c, bg_lig.c, bg_san.c).
 * The brightness of the glow and flares follows how many of its peek points are not hidden in the
 * frame buffer. */
typedef struct BgSpotLight {
    /* 0x00 */ ColiObject* obj;
    /* 0x04 */ u8 unused_04[4];
    /* 0x08 */ u32 flags;  /* BG_SPOT_FLAG_* */
    /* 0x0C */ Vec pos;    /* the transform without BG_SPOT_FLAG_ANIMATED: position */
    /* 0x18 */ Vec scale;  /* x: length of the beam, z: its width */
    /* 0x24 */ s16 rot[3]; /* rotation about x, y, z */
    /* 0x2A */ u8 pad_2A[2];
    /* 0x2C */ f32 color[3];                   /* r, g, b (0..1) */
    /* 0x38 */ Vec peek_pos[BG_SPOT_PEEK_MAX]; /* where the peek points are (all at the source) */
    /* 0x68 */ s32 peek_count;              /* number of peek points (the backgrounds set 1 before bg_spot_init);
                                             * 0: the light is always fully bright */
    /* 0x6C */ f32 brightness;                 /* of the glow and flares: follows the visible peek points */
    /* 0x70 */ BgPeekList peek;
    /* 0x7C */ BgPeekPoint peek_points[BG_SPOT_PEEK_MAX];
} BgSpotLight; /* size = 0xAC (console) */

void bg_spot_init(BgSpotLight* spot);
void bg_spot_free(BgSpotLight* spot);
void bg_spot_update(BgSpotLight* spot, u32 screen);
void bg_spot_draw(BgSpotLight* spot, u32 screen);

/* ---- sun with lens flare ---- */

#define BG_SUN_SCREEN_NUM 4 /* per screen */
#define BG_SUN_RAY_MAX 20   /* sample points around the sun per screen */

/* The peek points of one screen of a BgSun. */
typedef struct BgSunPeek {
    /* 0x00 */ BgPeekList list;
    /* 0x0C */ BgPeekPoint points[BG_SUN_RAY_MAX];
} BgSunPeek; /* size = 0xFC (console) */

/* The sun of a background with its lens flare (backgrounds 4/5 Big Blue at work + 0xBD8, 10 Green
 * Plant at work + 0x1588): bg_sun_init (per screen: the sample points around the sun, at most 20),
 * bg_sun_free, bg_sun_queue_draw (queues bg_sun_draw into font.c's ordering table). The sample points lie on
 * a spiral around the sun; their visibility (read back from the frame buffer) sets the size of the flare
 * rays and the brightness of the lens flare. */
typedef struct BgSun {
    /* 0x000 */ ColiObject* obj;                                   /* the sun object of the course (e.g. "FOR_SUN") */
    /* 0x004 */ Vec ray_offset[BG_SUN_SCREEN_NUM][BG_SUN_RAY_MAX]; /* sample point offsets (sun model space) */
    /* 0x3C4 */ f32 ray_vis[BG_SUN_SCREEN_NUM][BG_SUN_RAY_MAX];    /* visibility of each sample point */
    /* 0x504 */ f32 vis_target[BG_SUN_SCREEN_NUM];              /* the level a visible point moves to (bg_sun_init) */
    /* 0x514 */ f32 ray_count[BG_SUN_SCREEN_NUM];               /* number of sample points (as a float) */
    /* 0x524 */ Vec ray_pos[BG_SUN_SCREEN_NUM][BG_SUN_RAY_MAX]; /* sample points handed to the peek */
    /* 0x8E4 */ BgSunPeek peek[BG_SUN_SCREEN_NUM];
    /* 0xCD4 */ GmaModel* flare_model; /* the lens flare model (e.g. "FOR_RENZ_FREA") */
} BgSun;                               /* size = 0xCD8 (console) */

void bg_sun_init(BgSun* sun, u8 count, f32 vis_target);
void bg_sun_free(BgSun* sun);
void bg_sun_queue_draw(BgSun* sun);

/* ---- rain ---- */

#define BG_RAIN_DROP_NUM 0x400

/* One rain drop: its fall per frame and how long it lives. */
typedef struct BgRainDrop {
    /* 0x0 */ Vec vel;
    /* 0xC */ u8 life; /* frames left (0: placed again ahead of the camera) */
    /* 0xD */ u8 pad_D[3];
} BgRainDrop; /* size = 0x10 */

/* The rain of a background (backgrounds 6/7 Lightning at work + 0x20, bg_lig.c; backgrounds 2/3 at work +
 * 0x142A0, bg_por.c): bg_rain_init (once per screen), bg_rain_update (once per screen, with the brightness
 * of the lightning flash and how far the camera moved) and bg_rain_draw. Each screen uses its share of the
 * drops; every drop is a line from its head to a tail that stretches with the camera movement. */
typedef struct BgRain {
    /* 0x0000 */ BgRainDrop drops[BG_RAIN_DROP_NUM];
    /* 0x4000 */ AvLineVertex lines[BG_RAIN_DROP_NUM][2]; /* head, tail */
    /* 0xC000 */ s32 drops_per_screen;                    /* 0x200 / screen count */
    /* 0xC004 */ GXColor color_head;
    /* 0xC008 */ GXColor color_tail;
    /* 0xC00C */ u8 unused_C00C[0x14];
} BgRain; /* size = 0xC020 (console) */

void bg_rain_init(BgRain* rain, s32 screen);
void bg_rain_update(BgRain* rain, u8 screen, f32 flash, f32 cam_move_sq, f32 scale);
void bg_rain_draw(BgRain* rain, f32 cam_move_sq, f32 scale);

/* ---- the start gate and the countdown screen ("compo") ---- */

#define BG_COMPO_FRAME_NUM 210 /* jpeg/compo/compo001.jpg .. compo210.jpg */
#define BG_COMPO_TEX_OBJ_MAX 3 /* textures of the screen models that show the frames (not checked) */
#define BG_COMPO_TEX_SIZE 128  /* the frames are 128x128 GX_TF_RGBA8 textures */

/* BgCompo.state */
#define BG_COMPO_BUSY 0  /* a frame is being copied from ARAM / decoded */
#define BG_COMPO_READY 1 /* the next frame may be requested */
#define BG_COMPO_STOP 2  /* freed: the thread stops */

/* The start gate objects, the countdown timer and the JPEG frame stream of the countdown screen. */
typedef struct BgCompo {
    /* 0x0000 */ ColiObject* gate_waku01;  /* "GATEWAKU01": its marked textures show the laps left */
    /* 0x0004 */ ColiObject* gate_panel01; /* "GATEPANEL01": scrolls; shows the final lap texture */
    /* 0x0008 */ ColiObject* gate_panel02; /* "GATEPANEL02": swings down during the countdown */
    /* 0x000C */ s16 timer;                /* the countdown (420 .. 0; bg_compo_update), -1 */
    /* 0x000E */ u8 pad_00E[2];
    /* 0x0010 */ s32 state; /* BG_COMPO_* */
    /* 0x0014 */ u32 sizes[BG_COMPO_FRAME_NUM];
    /* 0x035C */ ARQRequest arq;
    /* 0x037C */ u32 aram[BG_COMPO_FRAME_NUM]; /* ARAM addresses of the frames */
    /* 0x06C4 */ u32 arc_aram;                 /* of jpeg/compo.arc */
    /* 0x06C8 */ u32 max_size;                 /* of the largest frame */
    /* 0x06CC */ u32 tex_size;
    /* 0x06D0 */ u8 cur_buf;   /* the texture buffer the next frame is decoded into */
    /* 0x06D1 */ u8 tex_count; /* entries of tex_objs */
    /* 0x06D2 */ u8 pad_6D2[2];
    /* 0x06D4 */ GXTexObj* tex_objs[BG_COMPO_TEX_OBJ_MAX];
    /* 0x06E0 */ OSThread thread; /* decodes a frame (bg_compo_decode_thread) */
    /* 0x09F8 */ u8 unused_9F8[0x10];
    /* 0x0A08 */ u8 stack[0x1000];
} BgCompo; /* size = 0x1A08 (console) */

/* The screen of one camera: it comes from far ahead of the camera's machine, stays in front of it while
 * tilting and flies off upwards at the end of the countdown. */
typedef struct BgCompoView {
    /* 0x00 */ Vec pos;     /* where it is now */
    /* 0x0C */ Vec path[3]; /* start, the point in front of the machine, end */
    /* 0x30 */ Vec fwd;     /* forward of the machine (-z column of its orientation) */
    /* 0x3C */ Vec up;      /* up of the machine (y column) */
    /* 0x48 */ Mtx mtx;     /* the orientation of the machine */
    /* 0x78 */ f32 tilt;    /* degrees, about x */
    /* 0x7C */ u16 timer;   /* the countdown when last updated */
    /* 0x7E */ u8 second;   /* timer / 60 */
    /* 0x7F */ u8 hidden;   /* left the view at the end: no longer updated or drawn */
    /* 0x80 */ s16 rot_y;
    /* 0x82 */ s16 spin[3]; /* rot_y = spin[0] t + spin[1] t^2 / 2 + spin[2] t^3 / 6 */
} BgCompoView;              /* size = 0x88 */

/* ---- entry points of background.c, game.c and effect_car.c ---- */

void bg_common_init(void);
void bg_common_init_objects(void);
void bg_common_pre_update(void);
void bg_common_free(void);
void bg_common_update(void);
void bg_noise_set(f32 level);
void bg_compo_load(void);
void bg_compo_update(void* arg);
void bg_compo_draw(void* arg);
void bg_compo_unload(void);

/* Unused data of bg_common.c: names of replay camera events, and an empty name list. */
extern const char* g_bg_common_event_names[8];
extern BgNamePattern g_bg_common_model_names[1];

#endif
