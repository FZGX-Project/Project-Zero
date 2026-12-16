/* bg_interp.h - port only (no original counterpart): helpers of the frame-interpolation tags of the course
 * objects (docs/FRAMERATE.md "Tags (0.2.0)"): phys.c, background.c, screen_effect.c and the bg_*.c draw sites.
 * Tags are presentation only: the matrices they give are built here in local variables (never matrix A / B or the
 * matrix stack of mathutil.c) and nothing of the game changes. With frame interpolation off every GXPortInterp*
 * call returns after one flag test. */
/* Subsystem document: docs/game/courses.md */
#ifndef FZGX_MAIN_BG_INTERP_H
#define FZGX_MAIN_BG_INTERP_H

#include "game.h"
#include "dolphin/gx.h"
#include "dol/mathutil.h"
#include "main/stcoli.h"

/* Identity ranges (docs/FRAMERATE.md "Tags (0.2.0)"). */
#define BG_INTERP_ID_PHYS 0x40000u       /* + (kind << 12) + (index << 3) + part: phys.c PhysObjDisp */
#define BG_INTERP_ID_SCENE 0x50000u      /* key = the ColiObject: animated scene objects (bg_objects_draw) */
#define BG_INTERP_ID_MESH 0x50001u       /* key = the ColiMeshInst: animated course meshes */
#define BG_INTERP_ID_SPOT 0x50011u       /* key = the BgSpotLight: turning spot light beams */
#define BG_INTERP_ID_MET_METEOR 0x50012u /* key = the BgMetMeteor (+ 1 in every other life): Meteor Stream meteors */
#define BG_INTERP_ID_MET_SPARK 0x50013u  /* key = the BgMetSpark (+ 1 in every other life): their sparks */
#define BG_INTERP_ID_DICE 0x50014u       /* key = the ColiObject: Casino Palace dice */
#define BG_INTERP_ID_TOW_SEARCH 0x50015u /* key = the ColiObject of the light or its part: the searchlight */
#define BG_INTERP_ID_SAN_SPLASH 0x50017u /* key = the BgSanParticle: Sand Ocean splashes */
#define BG_INTERP_ID_SAN_DUST 0x50018u   /* key = the BgSanParticle: Sand Ocean dust */
#define BG_INTERP_ID_MET_GLOW 0x50019u   /* key = the BgMetMeteor (+ 1 in every other life): the meteor glows */
#define BG_INTERP_ID_SPOT_GLOW 0x5001Bu  /* key = the BgSpotLight: its glow facing the camera */
#define BG_INTERP_ID_SPOT_FLARE 0x5001Cu /* key = the BgSpotLight: its flare facing the camera */
#define BG_INTERP_ID_SUN 0x5001Du        /* key = the BgSun (the flare) or its ray's visibility: the lens flare */
/* + pass * 8 + model slot (0x50020..0x50037), key = the BgCompoView: the start countdown's screens and rings */
#define BG_INTERP_ID_COMPO 0x50020u

/* m = m * rotation about x / y / z (as mathutil_mtxA_rotate_x / _y / _z do with matrix A). */
static inline void bg_interp_mtx_rotate_x(Mtx m, s16 angle) {
    MathutilSinCos sc = mathutil_sin_cos_pair(angle);
    s32 row;

    for (row = 0; row < 3; row++) {
        f32 m1 = m[row][1];
        f32 m2 = m[row][2];

        m[row][1] = m1 * sc.cos + m2 * sc.sin;
        m[row][2] = m1 * -sc.sin + m2 * sc.cos;
    }
}

/* m = m * rotation by `angle` about y, the same arithmetic as mathutil_mtxA_rotate_y on matrix A (columns 0 and 2
 * change). Callers: bg_compo_draw, bg_interp_mtx_trs. */
static inline void bg_interp_mtx_rotate_y(Mtx m, s16 angle) {
    MathutilSinCos sc = mathutil_sin_cos_pair(angle);
    s32 row;

    for (row = 0; row < 3; row++) {
        f32 m0 = m[row][0];
        f32 m2 = m[row][2];

        m[row][2] = m0 * sc.sin + m2 * sc.cos;
        m[row][0] = m0 * sc.cos + m2 * -sc.sin;
    }
}

/* m = m * rotation by `angle` about z, the same arithmetic as mathutil_mtxA_rotate_z on matrix A (columns 0 and 1
 * change). Caller: bg_interp_mtx_trs. */
static inline void bg_interp_mtx_rotate_z(Mtx m, s16 angle) {
    MathutilSinCos sc = mathutil_sin_cos_pair(angle);
    s32 row;

    for (row = 0; row < 3; row++) {
        f32 m0 = m[row][0];
        f32 m1 = m[row][1];

        m[row][0] = m0 * sc.cos + m1 * sc.sin;
        m[row][1] = m0 * -sc.sin + m1 * sc.cos;
    }
}

/* m = m * translation by (x, y, z). */
static inline void bg_interp_mtx_translate(Mtx m, f32 x, f32 y, f32 z) {
    s32 row;

    for (row = 0; row < 3; row++) {
        m[row][3] = m[row][0] * x + m[row][1] * y + m[row][2] * z + m[row][3];
    }
}

/* m = m * scale by (x, y, z). */
static inline void bg_interp_mtx_scale(Mtx m, f32 x, f32 y, f32 z) {
    s32 row;

    for (row = 0; row < 3; row++) {
        m[row][0] *= x;
        m[row][1] *= y;
        m[row][2] *= z;
    }
}

/* m = translation(pos) * Rz(rot[2]) * Ry(rot[1]) * Rx(rot[0]) * scale (scale may be NULL): the usual placement of a
 * course object. */
static inline void bg_interp_mtx_trs(Mtx m, const Vec* pos, const s16 rot[3], const Vec* scale) {
    mathutil_mtx_from_identity(m);
    m[0][3] = pos->x;
    m[1][3] = pos->y;
    m[2][3] = pos->z;
    bg_interp_mtx_rotate_z(m, rot[2]);
    bg_interp_mtx_rotate_y(m, rot[1]);
    bg_interp_mtx_rotate_x(m, rot[0]);
    if (scale != NULL) {
        bg_interp_mtx_scale(m, scale->x, scale->y, scale->z);
    }
}

/* The world matrix of scene object `obj` as bg_objects_draw places it without the sway: its matrix, or its position,
 * rotation and scale. */
static inline void bg_interp_scene_object_world(const ColiObject* obj, Mtx m) {
    if (obj->mtx != NULL) {
        mathutil_mtx_copy(*obj->mtx, m);
    } else {
        bg_interp_mtx_trs(m, &obj->pos, obj->rot, &obj->scale);
    }
}

/* m = translation(pos) (rotation identity). */
static inline void bg_interp_mtx_from_translate(Mtx m, const Vec* pos) {
    mathutil_mtx_from_identity(m);
    m[0][3] = pos->x;
    m[1][3] = pos->y;
    m[2][3] = pos->z;
}

/* The texture matrix that objput_set_tex_translate / avdisp_set_custom_tex_mtx layer `k` (0..3) loads: GX_TEXMTX2 for
 * layer 0, GX_TEXMTX7..9 for layers 1..3 (avdisp_mat.c). */
static inline u32 bg_interp_custom_tex_mtx(s32 k) {
    return k == 0 ? (u32)GX_TEXMTX2 : (u32)GX_TEXMTX7 + 3u * (u32)(k - 1);
}

/* bg_common.c: TRUE for the start gate panel that turns at the end of the countdown (background.c tags it). */
BOOL bg_common_interp_moves(const ColiObject* obj);
/* bg_aur.c: TRUE for the scene objects the Aeropolis elevators move (background.c tags them). */
BOOL bg_aur_interp_moves(const ColiObject* obj);
/* bg_aur.c: the change per game frame of texture layer `layer` along t of an elevator whose scroll speed bg_aur.c
 * rewrites every frame (FALSE for every other object: the speed is the object's own). */
BOOL bg_aur_interp_scroll_v(const ColiObject* obj, s32 layer, f32* dv);

/* background.c: TRUE when bg_update ran in the current main-loop pass, i.e. the animation time (BackgroundWork
 * anim_frame / anim_time) moved on since the previous game picture (FALSE while the game is paused). The backgrounds'
 * own update functions do not always run with it (bg_update skips them with 3 or 4 screens): a texture scroll moved by
 * one of them is stamped there instead (bg_cas.c tex_anim_update, bg_tow.c windows, bg_aur.c elevators). */
BOOL bg_interp_moved_this_frame(void);

/* background.c: TRUE when g_frame_counter moved on by exactly one since the previous main-loop pass, i.e. what the game
 * draws from the frame counter (a machine's body scroll, ...) moved on by one step since the previous game picture.
 * FALSE when it stood still (the race is over, the game's pause menu: _prolog.c stops it with game_is_race_over_dup),
 * jumped (a new mode) or when the previous pass did not call this (no step known: the in-between pictures then show
 * the newest picture's place, as without a tag). Port-only bookkeeping on the first call of each pass. */
BOOL bg_interp_frame_counter_advanced(void);

/* background.c: the change of BackgroundWork.anim_time[0] since the previous game picture (0 when it did not move;
 * the change before a wrap-around of the animation frame), for GXPortInterpTexScroll of the scrolls driven by it. */
f32 bg_interp_anim_time_step(void);

#endif
