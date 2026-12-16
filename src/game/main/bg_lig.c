/* bg_lig.c - background ids 6 and 7 (Lightning; entries 6 and 7 of background.c's function table): the
 * rain, the lightning flashes that light the sky (clear colour) and darken the fog, the flash points, the
 * lightning bolts striking at points of the course, the "PATLAMP" spot lights and the rain ripples on the
 * wet road objects.
 *
 * bg_lig.c proper is main_rel 0xD3C00-0xD5FA7 (.rodata pool 0x6168-0x6327, .data 0x3DBE8 = its file name,
 * "SPOT LIGHT OVER!" and the jump table of bg_lig_object_func, .bss 0x7AD60). The functions after it come
 * from source files whose names are unknown, each with its own .rodata pool; they stay here until their
 * names are known:
 * - the heap map debug display (0xD5FA8, pool 0x6328),
 * - the stubs of the F-Zero AX arcade link (0xD6680-0xD6747, pool 0x6358, .data 0x3DC38),
 * - the lightning bolt spawn (0xD6748) and the smoke spawn (0xD6C10) of bg_for.c, which share pool 0x6360.
 * The functions after them (0xD720C-0xD8FC3, which funcdb also lists under "bg_lig") are bg_san.c. */
/* Subsystem document: docs/game/courses.md */
/* clang-format off */
#include "game.h"
#include "main/bg_lig.h"
#include "main/background.h"
#include "main/bg_common.h"
#include "main/car_test.h"
#include "main/effect.h"
#include "main/game_c.h"
#include "main/prog.h"
#include "main/stcoli.h"
#include "dol/avdisp_mat.h"
#include "dol/avload.h"
#include "dol/avsystem.h"
#include "dol/gxutil.h"
#include "dol/mathutil.h"
#include "dol/osalloc.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/camera.h"
/* clang-format on */

/* ColiObject.flags bits bg_lig_object_func sets; bg_objects_draw (background.c) acts on them. */
#define BG_LIG_OBJ_CLEAR_COLOR_ADD 0x01000000u /* "LIG_GROUND_A": BackgroundWork.clear_color is added to its colour */
#define BG_LIG_OBJ_DRAW_RIPPLES 0x02000000u    /* drawn with BackgroundWork.draw_state[0]: the rain ripples */
#define BG_LIG_OBJ_HIDDEN 0x80000000u          /* "REPAIRPOINT": not drawn (phys.c takes its model over) */

static u32 bg_lig_camera_sheltered(void);
static void bg_lig_spots_init(BgLigWork* work);
static void bg_lig_spots_free(BgLigWork* work);
static void bg_lig_spots_update(BgLigWork* work, u32 screen_bit);
static void bg_lig_spots_draw(BgLigWork* work, u32 screen_bit);
static void bg_lig_bolts_update(void);
static void bg_lig_cam_move_update(BgLigWork* work, s32 screen);
static void bg_lig_flash_init(BgLigWork* work);
static void bg_lig_flash_update(BgLigWork* work);
static void bg_lig_fog_init(BgLigWork* work, s32 screen);
static void bg_lig_fog_update(BgLigWork* work, s32 screen);
static void bg_lig_ripples_init(BgLigWork* work);
static void bg_lig_ripples_update(BgLigWork* work, s32 screen);
static void bg_lig_ripples_mat_callback(AvdispMatCallbackArgs* args);
static void bg_lig_flash_point_spawn(BgLigFlashPoint* point);
static void bg_lig_flash_points_init(BgLigWork* work);
static void bg_lig_flash_points_update(BgLigWork* work);

/* The game's random numbers (the original steps g_rand_seed inline). */
static inline s32 bg_lig_rand(void) {
    g_rand_seed = g_rand_seed * 0x676A4B6Bu + 0x33CBu;
    return (s32)((g_rand_seed >> 16) & 0x7FFF);
}

/* a % b of the console's divw / mullw / subf sequence: a division by zero leaves `a` (the quotient is 0 or -1
 * on the console; natively it would trap). Used where the divisor comes from course data. */
static inline s32 bg_lig_rem(s32 a, s32 b) {
    /* port: divw by zero */
    return (b != 0) ? a % b : a;
}

/* The splash texture of the rain ripples (32x32 GX_TF_I4, 4x4 tiles of 8x8 texels; only the top right
 * and the bottom 16x16 quarters get texels): per tile, the chance (in %) of a texel being lit is
 * base + slope_x * x + slope_y * y, with x / y counted from the tile's left / top edge for a positive slope
 * and as x - 7 / y - 7 for a negative one; a lit texel gets a random intensity below max. (.rodata
 * 0x61B0-0x62AF; the original copies them to the stack.) */
static const s32 s_bg_lig_splash_max[16] = {0, 0, 14, 14, 0, 0, 14, 14, 12, 12, 9, 9, 12, 12, 9, 9};
static const s32 s_bg_lig_splash_base[16] = {0, 0, -180, -180, 0, 0, -180, -180, -30, -30, 0, 0, -30, -30, 0, 0};
static const s32 s_bg_lig_splash_slope_x[16] = {0, 0, 20, -20, 0, 0, 20, -20, 10, -10, -10, 10, 10, -10, -10, 10};
static const s32 s_bg_lig_splash_slope_y[16] = {0, 0, 20, 20, 0, 0, -20, -20, 10, 10, -10, -10, -10, -10, 10, 10};

/* The TEV setup bg_lig_ripples_mat_callback last made (s_bg_lig_mat_cache): it is not made again for the next
 * mesh with the same free resources (unless the mesh's byte 0x15 is 1). */
typedef struct BgLigMatCache {
    /* 0x00 */ GXTexCoordID tex_coord;
    /* 0x04 */ GXTexMapID tex_map;
    /* 0x08 */ u32 tex_mtx;
    /* 0x0C */ GXTevStageID tev_stage;
    /* 0x10 */ GXIndTexStageID ind_stage;
    /* 0x14 */ u8 unused_14[4];
} BgLigMatCache; /* size = 0x18 */

static BgLigMatCache s_bg_lig_mat_cache;

/* BgFuncs.load (nothing to do). */
/* @orig main_rel 0x000D3C00 */
void bg_lig_load(void) {}

/* BgFuncs.init: registers the scene objects (background.c calls bg_lig_object_func for them) and sets up
 * the spot lights. phys_object is set to -1 after the object walk, so the REPAIRPOINT index the walk
 * stored does not survive it (as in the original). */
/* @orig main_rel 0x000D3C04 */
void bg_lig_init(void) {
    BgLigWork* work = g_bg_work.work;

    work->spot_count = 0;
    bg_init_objects();
    bg_lig_spots_init(work);
    work->phys_object = -1;
}

/* BgFuncs.pre_update: sets up the rain and the saved fog of every screen, the flash points, the first
 * lightning (in 200 frames) and the ripple textures. */
/* @orig main_rel 0x000D3C58 */
void bg_lig_pre_update(void) {
    BgLigWork* work = g_bg_work.work;
    s32 count = camera_get_view_num();
    s32 i;

    for (i = 0; i < count; i++) {
        camera_set_view(i);
        bg_rain_init(&work->rain, i);
        bg_lig_fog_init(work, i);
        camera_reset_viewport(i);
    }
    bg_lig_flash_points_init(work);
    bg_lig_flash_init(work);
    bg_lig_ripples_init(work);
}

/* BgFuncs.update: per screen the camera movement, the rain (unless the camera is under cover), the ripple
 * level and the fog; then the flash points, the lightning, the bolts and the spot lights. */
/* @orig main_rel 0x000D3CF4 */
void bg_lig_update(void) {
    BgLigWork* work = g_bg_work.work;
    u32 screen_bit;
    s32 count;
    s32 i;

    bg_objects_animate_all();
    screen_bit = bg_screen_bit();
    count = camera_get_view_num();
    for (i = 0; i < count; i++) {
        camera_set_view(i);
        bg_lig_cam_move_update(work, i);
        if (bg_lig_camera_sheltered() == 0) {
            bg_rain_update(&work->rain, (u8)i, work->flash.level, work->cam_move_sq[i], 30.0f);
        }
        bg_lig_ripples_update(work, i);
        bg_lig_fog_update(work, i);
        camera_reset_viewport(i);
    }
    bg_lig_flash_points_update(work);
    bg_lig_flash_update(work);
    bg_lig_bolts_update();
    bg_lig_spots_update(work, screen_bit);
}

/* BgFuncs.free: releases the spot lights. */
/* @orig main_rel 0x000D3DDC */
void bg_lig_free(void) {
    BgLigWork* work = g_bg_work.work;

    bg_lig_spots_free(work);
}

/* BgFuncs.draw: the rain of the screen (unless its camera is under cover) and the spot lights. */
/* @orig main_rel 0x000D3E08 */
void bg_lig_draw(void) {
    u8 screen = camera_get_current_view();
    BgLigWork* work = g_bg_work.work;
    u32 screen_bit;

    bg_draw_objects_default();
    screen_bit = bg_screen_bit();
    if (bg_lig_camera_sheltered() == 0) {
        bg_rain_draw(&work->rain, work->cam_move_sq[screen], 30.0f);
    }
    bg_lig_spots_draw(work, screen_bit);
}

/* BgFuncs.unused_18, which nothing calls (empty). */
/* @orig main_rel 0x000D3E8C */
void bg_lig_unused_hook(void) {}

/* Whether the camera of the current screen is out of the rain: the machine it follows has flag 0x20
 * (car_get_flags, while camera_is_chase_view holds for the screen), camera.c's main_rel 0x7000 says so, or the camera
 * is inside a course box with flag bit 0 (the returned flags). */
/* @orig main_rel 0x000D3E90 */
static u32 bg_lig_camera_sheltered(void) {
    Vec pos;
    s16 car = camera_get_current_target();

    if (car != -1 && camera_is_chase_view(camera_get_current_view()) != 0 && (car_get_flags(car) & CAR_FLAG_BOOSTING)) {
        return 1;
    }
    if (camera_is_live_table_shot() != 0) {
        return 1;
    }
    camera_get_eye(camera_get_current_view(), &pos);
    return coli_course_box_flags(&pos, 1);
}

/* Sets up the spot lights (the "PATLAMP_A".."PATLAMP_D" objects) for bg_lig_init. */
/* @orig main_rel 0x000D3F24 */
static void bg_lig_spots_init(BgLigWork* work) {
    BgSpotLight* spot = work->spots;
    s32 n;

    for (n = work->spot_count; n > 0; n--) {
        spot->peek_count = 1;
        bg_spot_init(spot);
        spot++;
    }
}

/* Frees the spot lights (bg_lig_free). */
/* @orig main_rel 0x000D3F88 */
static void bg_lig_spots_free(BgLigWork* work) {
    BgSpotLight* spot = work->spots;
    s32 n;

    for (n = work->spot_count; n > 0; n--) {
        bg_spot_free(spot);
        spot++;
    }
}

/* Colours the spot lights (white ones blue-white, red ones red, the others pulsing with the frame
 * counter) and updates them for the screens `screen_bit`. */
/* @orig main_rel 0x000D3FDC */
static void bg_lig_spots_update(BgLigWork* work, u32 screen_bit) {
    BgSpotLight* spot = work->spots;
    s32 n;

    for (n = work->spot_count; n > 0; n--) {
        if (spot->flags & BG_SPOT_FLAG_WHITE) {
            spot->color[0] = 0.65f;
            spot->color[1] = 0.75f;
            spot->color[2] = 1.0f;
        } else if (spot->flags & BG_SPOT_FLAG_RED) {
            spot->color[0] = 1.0f;
            spot->color[1] = 0.0f;
            spot->color[2] = 0.0f;
        } else {
            /* 182.04445 = 0x10000 / 360: one degree per frame */
            spot->color[0] = fabsf(mathutil_sin((s16)(s32)(182.04445f * (f32)(u32)g_frame_counter)));
            spot->color[1] = fabsf(mathutil_sin((s16)(s32)(0.5 * (182.04445f * (f32)(u32)g_frame_counter))));
            spot->color[2] = fabsf(mathutil_sin((s16)(s32)(2.0 * (182.04445f * (f32)(u32)g_frame_counter))));
        }
        bg_spot_update(spot, screen_bit);
        spot++;
    }
}

/* Draws the spot lights with the screen's bit (bg_lig_draw). */
/* @orig main_rel 0x000D4174 */
static void bg_lig_spots_draw(BgLigWork* work, u32 screen_bit) {
    BgSpotLight* spot = work->spots;
    s32 n;

    for (n = work->spot_count; n > 0; n--) {
        bg_spot_draw(spot, screen_bit);
        spot++;
    }
}

/* Lightning bolts: every point of the course list ColiCourse.points with flag bit 0 strikes, at random
 * (a chance of 128 / rot[0] per frame), a bolt from the point to its second vector (bg_lig_bolt_spawn,
 * rot[1] selects the core model). Not in race state 40 (game_get_race_state). */
/* @orig main_rel 0x000D41D8 */
static void bg_lig_bolts_update(void) {
    const ColiCoursePoint* point;
    s32 i;

    if ((s16)game_get_race_state() == 40) {
        return;
    }
    point = g_coli_course->points;
    for (i = 0; i < (s32)g_coli_course->point_count; i++) {
        if (point->flags & 1) {
            if ((bg_lig_rem(bg_lig_rand(), (u16)point->rot[0]) >> 7) == 0) {
                bg_lig_bolt_spawn(&point->pos, &point->scale, point->rot[1]);
            }
        }
        point++;
    }
}

/* The squared distance the camera of `screen` moved since the last frame, at most 30. */
/* @orig main_rel 0x000D42A8 */
static void bg_lig_cam_move_update(BgLigWork* work, s32 screen) {
    Vec eye;
    Vec prev_eye;
    f32 dx;
    f32 dy;
    f32 dz;

    camera_get_eye((u8)screen, &eye);
    camera_get_prev_eye((u8)screen, &prev_eye);
    dx = eye.x - prev_eye.x;
    dy = eye.y - prev_eye.y;
    dz = eye.z - prev_eye.z;
    /* the original's minimum macro computes the squared distance again */
    work->cam_move_sq[screen] = (ppc_len2(dx, dy, dz) < 30.0f) ? ppc_len2(dx, dy, dz) : 30.0f;
}

/* The first lightning comes after 200 frames. */
/* @orig main_rel 0x000D4360 */
static void bg_lig_flash_init(BgLigWork* work) { work->flash.wait = 200; }

/* The lightning: when the wait runs out, 1..3 flashes (strength 0.5 or 1.0, 10..69 frames each) follow
 * each other; the brightness drops by 0.025 per frame, each flash adds its strength (at most 1.0), and
 * 120..299 frames after the last one has faded the next lightning comes. The brightness sets the clear
 * colour: white over 0.99, else a mix of white and pink, both scaled down. */
/* @orig main_rel 0x000D4370 */
static void bg_lig_flash_update(BgLigWork* work) {
    BgLigFlash* flash = &work->flash;
    GXColor white = {255, 255, 255, 128};
    GXColor pink = {235, 180, 210, 128};
    GXColor color;
    f32 level;
    s32 i;

    if (flash->wait != 0) {
        flash->wait--;
        if (flash->wait <= 0) {
            flash->count = bg_lig_rand() % 3 + 1;
            flash->index = 0;
            for (i = 0; i < flash->count; i++) {
                flash->strength[i] = (bg_lig_rand() % 2 != 0) ? 1.0f : 0.5f;
                flash->duration[i] = bg_lig_rand() % 60 + 10;
            }
            flash->frames = flash->duration[flash->index];
            flash->level = flash->strength[flash->index];
        }
    } else {
        flash->frames--;
        level = flash->level - 0.025f;
        flash->level = (level > 0.0f) ? level : 0.0f;
        if (flash->index == flash->count - 1) {
            if (flash->level <= 0.0f) {
                flash->wait = bg_lig_rand() % 180 + 120;
                flash->frames = 0;
                flash->level = 0.0f;
            }
        } else if (flash->frames <= 0) {
            flash->index++;
            flash->frames = flash->duration[flash->index]; /* OOB-3 */
            level = flash->level + flash->strength[flash->index]; /* OOB-4 */
            flash->level = (level < 1.0f) ? level : 1.0f;
        }
    }
    level = flash->level;
    if (level > 0.99f) {
        color = white;
        color.r = (u8)(s32)((f32)color.r * level);
        color.g = (u8)(s32)((f32)color.g * level);
        color.b = (u8)(s32)((f32)color.b * level);
        color.a = (u8)(s32)((f32)color.a * level);
    } else {
        f32 scale;

        color = font_color_lerp(&white, &pink, 0.5f * level);
        scale = flash->level / 1.65f;
        color.r = (u8)(s32)((f32)color.r * scale);
        color.g = (u8)(s32)((f32)color.g * scale);
        color.b = (u8)(s32)((f32)color.b * scale);
        color.a = (u8)(s32)((f32)color.a * scale);
    }
    bg_set_clear_color(&color);
}

/* Nothing of the fog of `screen` is saved yet. */
/* @orig main_rel 0x000D47D8 */
static void bg_lig_fog_init(BgLigWork* work, s32 screen) { work->saved_fog[screen].type = -1; }

/* While a lightning lights the sky and the camera of `screen` is not inside a course box with flag bit 0,
 * the fog of the screen becomes a dark exponential fog that ends the nearer the brighter the flash (3000 at
 * no light, 100 at full light); the fog it replaces is saved and put back afterwards. */
/* @orig main_rel 0x000D47F0 */
static void bg_lig_fog_update(BgLigWork* work, s32 screen) {
    ScreenFog* fog = &g_screen_fog[screen];
    ScreenFog* saved = &work->saved_fog[screen];
    Vec pos;
    u32 box_flags;

    camera_get_eye((u8)screen, &pos);
    box_flags = coli_course_box_flags(&pos, 1);
    if (work->flash.level > 0.0f && !(box_flags & 1)) {
        if (saved->type == -1) {
            *saved = *fog;
        }
        fog->type = GX_FOG_EXP;
        fog->start_z = 0.0f;
        fog->end_z = 3000.0f * (1.0f - work->flash.level) + 100.0f * work->flash.level;
        fog->r = 0x17;
        fog->g = 0x1A;
        fog->b = 0x1D;
    } else if (saved->type != -1) {
        *fog = *saved;
        saved->type = -1;
    }
}

/* Builds the ripple textures: the splash texture from the per-tile chances (see s_bg_lig_splash_*), and
 * for every drop count level eight animation frames in which `drop_counts[level]` random dots appear,
 * fade and vanish over three frames. Installs bg_lig_ripples_mat_callback as BackgroundWork.draw_state[0]. */
/* @orig main_rel 0x000D4964 */
static void bg_lig_ripples_init(BgLigWork* work) {
    BgLigRipples* ripples = &work->ripples;
    BgLigRippleFrame* frame;
    s32 tile;
    s32 x;
    s32 y;
    s32 texel;
    s32 chance;
    s32 value;
    s32 level;
    s32 f;
    s32 drop;
    s32 u;
    s32 v;

    mem_set_fast(ripples->splash_image, 0, sizeof(ripples->splash_image));
    for (tile = 0; tile < 16; tile++) {
        for (y = 0; y < 8; y++) {
            for (x = 0; x < 8; x++) {
                texel = y * 8 + x;
                if (texel / 2 + tile * 32 >= 0x200) {
                    continue;
                }
                if (s_bg_lig_splash_slope_x[tile] > 0) {
                    chance = s_bg_lig_splash_base[tile] + x * s_bg_lig_splash_slope_x[tile];
                } else {
                    chance = s_bg_lig_splash_base[tile] + (x - 7) * s_bg_lig_splash_slope_x[tile];
                }
                if (s_bg_lig_splash_slope_y[tile] > 0) {
                    chance += y * s_bg_lig_splash_slope_y[tile];
                } else {
                    chance += (y - 7) * s_bg_lig_splash_slope_y[tile];
                }
                if (bg_lig_rand() % 100 >= chance) {
                    continue;
                }
                /* (only reached in tiles whose max is not 0) */
                value = bg_lig_rand() % s_bg_lig_splash_max[tile];
                if (texel % 2 != 0) {
                    ripples->splash_image[tile * 32 + texel / 2] |= (u8)value;
                } else {
                    ripples->splash_image[tile * 32 + texel / 2] |= (u8)(value << 4);
                }
            }
        }
    }
    DCFlushRange(ripples->splash_image, sizeof(ripples->splash_image));

    mem_set_fast(ripples->frames, 0, sizeof(ripples->frames));
    for (level = 0; level < BG_LIG_RIPPLE_LEVELS; level++) {
        ripples->drop_counts[level] = (s16)(1 + 3 * level);
        for (f = 0; f < BG_LIG_RIPPLE_FRAMES; f++) {
            for (drop = 0; drop < ripples->drop_counts[level]; drop++) {
                u = bg_lig_rand() % 16;
                v = bg_lig_rand() % 16;
                ripples->frames[level][f].image[u + v * 16] = 0x10;
                ripples->frames[level][(f + 1) % BG_LIG_RIPPLE_FRAMES].image[u + v * 16] = 0x01;
                ripples->frames[level][(f + 2) % BG_LIG_RIPPLE_FRAMES].image[u + v * 16] = 0x11;
            }
        }
    }
    DCFlushRange(ripples->frames, sizeof(ripples->frames));

    GXInitTexObj(&ripples->splash_texobj, ripples->splash_image, BG_LIG_SPLASH_SIZE, BG_LIG_SPLASH_SIZE, GX_TF_I4,
                 GX_REPEAT, GX_REPEAT, GX_FALSE);
    GXInitTexObjLOD(&ripples->splash_texobj, GX_LINEAR, GX_LINEAR, 0.0f, 0.0f, 0.0f, GX_FALSE, GX_FALSE, GX_ANISO_1);
    for (level = 0; level < BG_LIG_RIPPLE_LEVELS; level++) {
        for (f = 0; f < BG_LIG_RIPPLE_FRAMES; f++) {
            frame = &ripples->frames[level][f];
            GXInitTexObj(&frame->texobj, frame->image, BG_LIG_RIPPLE_SIZE, BG_LIG_RIPPLE_SIZE, GX_TF_IA4, GX_REPEAT,
                         GX_REPEAT, GX_FALSE);
            GXInitTexObjLOD(&frame->texobj, GX_NEAR, GX_NEAR, 0.0f, 0.0f, 0.0f, GX_FALSE, GX_FALSE, GX_ANISO_1);
        }
    }
    GXInvalidateTexAll();
    g_bg_work.draw_state[0] = bg_lig_ripples_mat_callback;
}

/* The ripple level of `screen`: none while the camera's machine has flag 0x20 (car_get_flags, see
 * bg_lig_camera_sheltered) or the camera follows no machine; else the highest level whose share of the
 * largest drop count (times 0.9) the machine's up axis exceeds in its dot product with world up (an
 * upright machine sees all 10 drops per frame). Every 8 frames the splash texture moves to a random
 * offset. */
/* @orig main_rel 0x000D4FFC */
static void bg_lig_ripples_update(BgLigWork* work, s32 screen) {
    BgLigRipples* ripples = &work->ripples;
    Vec world_up = {0.0f, 1.0f, 0.0f};
    Vec car_up;
    f32 upright;
    s16 car;
    s32 i;

    car = camera_get_current_target();
    if (car != -1 && camera_is_chase_view((u8)screen) != 0 && (car_get_flags(car) & CAR_FLAG_BOOSTING)) {
        ripples->level[screen] = -1;
        return;
    }
    if (car == -1) {
        ripples->level[screen] = -1;
        return;
    }
    car_get_up(camera_get_current_target(), &car_up);
    upright = mathutil_vec_dot_normalized(&car_up, &world_up);
    ripples->level[screen] = -1;
    for (i = 0; i < BG_LIG_RIPPLE_LEVELS; i++) {
        if (upright > 0.9f * (f32)ripples->drop_counts[i] / (f32)ripples->drop_counts[BG_LIG_RIPPLE_LEVELS - 1]) {
            ripples->level[screen] = (s16)i;
        }
    }
    if ((g_frame_counter & 7) == 0) {
        ripples->offset_s = (f32)bg_lig_rand() / 32767.0f;
        ripples->offset_t = (f32)bg_lig_rand() / 32767.0f;
    }
}

/* Material callback of the model renderer for the rain road objects (BackgroundWork.draw_state[0], objects
 * flagged BG_LIG_OBJ_DRAW_RIPPLES): one more TEV stage that decals the splash texture (texture coordinate 0
 * scaled by scale_s / scale_t, squeezed along t the faster the camera moves, and offset) through an
 * indirect stage that offsets it by the current ripple frame (changing every second frame). Meshes whose
 * byte 0x15 is 2 are left alone; the setup is skipped when the free resources are the same as last time
 * (unless the byte is 1). */
/* @orig main_rel 0x000D523C */
static void bg_lig_ripples_mat_callback(AvdispMatCallbackArgs* args) {
    GXTexCoordID tex_coord = args->tev.tex_coord;
    GXTexMapID tex_map = args->tev.tex_map;
    u32 tex_mtx = args->tev.tex_mtx;
    GXTevStageID tev_stage = args->tev.tev_stage;
    GXIndTexStageID ind_stage = args->tev.ind_stage;
    f32 mtx[2][4];
    u8 screen = camera_get_current_view();
    BgLigWork* work = g_bg_work.work;
    BgLigRipples* ripples = &work->ripples;
    f32 move;
    u8 mesh_kind;

    if (ripples->level[screen] == -1) {
        return;
    }
    mesh_kind = args->mesh->user_tag;
    if (mesh_kind == 2) {
        return;
    }
    if (mesh_kind != 1 && s_bg_lig_mat_cache.tex_coord == args->tev.tex_coord &&
        s_bg_lig_mat_cache.tex_map == args->tev.tex_map && s_bg_lig_mat_cache.tex_mtx == args->tev.tex_mtx &&
        s_bg_lig_mat_cache.tev_stage == args->tev.tev_stage && s_bg_lig_mat_cache.ind_stage == args->tev.ind_stage) {
        return;
    }
    s_bg_lig_mat_cache.tex_coord = args->tev.tex_coord;
    s_bg_lig_mat_cache.tex_map = args->tev.tex_map;
    s_bg_lig_mat_cache.tex_mtx = args->tev.tex_mtx;
    s_bg_lig_mat_cache.tev_stage = args->tev.tev_stage;
    s_bg_lig_mat_cache.ind_stage = args->tev.ind_stage;

    gxutil_set_tev_op(tev_stage, GX_DECAL);
    gxutil_set_tev_order(tev_stage, (GXTexCoordID)(tex_coord + 1), (GXTexMapID)(tex_map + 1), GX_COLOR0A0);
    gxutil_set_tex_coord_gen((GXTexCoordID)(tex_coord + 1), GX_TG_MTX2x4, GX_TG_TEX0, tex_mtx + 3, GX_FALSE,
                             GX_PTIDENTITY);
    gxutil_load_tex_obj(&ripples->splash_texobj, (GXTexMapID)(tex_map + 1));
    gxutil_set_tev_swap_mode(tev_stage, GX_TEV_SWAP0, GX_TEV_SWAP0);
    mtx[0][0] = (f32)ripples->scale_s;
    mtx[0][1] = 0.0f;
    mtx[0][2] = 0.0f;
    mtx[0][3] = ripples->offset_s;
    mtx[1][0] = 0.0f;
    move = work->cam_move_sq[screen];
    move = (move < 23.0f) ? move : 23.0f;
    mtx[1][1] = (f32)ripples->scale_t * (1.0f - move / 24.0f);
    mtx[1][2] = 0.0f;
    mtx[1][3] = ripples->offset_t;
    GXLoadTexMtxImm(mtx, tex_mtx + 3, GX_MTX2x4);
    gxutil_set_ind_tex_order(ind_stage, (GXTexCoordID)(tex_coord + 1), tex_map);
    gxutil_load_tex_obj(&ripples->frames[ripples->level[screen]][((u32)g_frame_counter >> 1) & 7].texobj, tex_map);
    gxutil_set_tev_ind_tile(tev_stage, ind_stage, 16, 16, 16, 16, GX_ITF_4, GX_ITM_0, GX_ITB_NONE, GX_ITBA_OFF);
    gxutil_set_ind_tex_coord_scale(args->tev.ind_stage, GX_ITS_16, GX_ITS_16);
    args->tev.ind_stage = (GXIndTexStageID)(ind_stage + 1);
    args->tev.tev_stage = (GXTevStageID)(tev_stage + 1);
    args->tev.tex_coord = (GXTexCoordID)(tex_coord + 2);
    args->tev.tex_map = (GXTexMapID)(tex_map + 2);
    args->tev.tex_mtx = tex_mtx + 6;
}

/* Places a flash point at random ahead of the machine the current view follows (camera_get_current_target; nothing
 * without one), seen from the camera of screen 0: along the machine's forward axis from the camera by speed / 10 +
 * near + t * (100 - near), t in -0.5..1, then randomly up by (r - 0.5) * dist / 10 * tan(fovy / 2) and sideways by
 * (r - 0.5) * aspect * dist * tan(fovy / 2), r in 0..1 (dist: that distance); scale 136 * (1 - t). */
/* @orig main_rel 0x000D550C */
static void bg_lig_flash_point_spawn(BgLigFlashPoint* point) {
    Vec eye;
    Vec prev_eye;
    Vec at;
    Vec up;
    Vec fwd;
    Vec side;
    Vec pos;
    f32 fovy;
    f32 aspect;
    f32 near_z;
    f32 far_z;
    f32 t;
    f32 speed;
    f32 dist;
    f32 tan_half_fovy;
    f32 offset;
    f32 scale;
    f32 width;
    s32 rnd;
    s16 car;

    /* Read the screen 0 camera, and the machine the current view follows (camera_get_current_target). */
    camera_get_eye(0, &eye);
    camera_get_prev_eye(0, &prev_eye);
    camera_get_at(0, &at);
    camera_get_up(0, &up);
    car = camera_get_current_target();
    if (car < 0) {
        return;
    }
    /* fwd: the machine's -z axis in the world. */
    fwd.x = 0.0f;
    fwd.y = 0.0f;
    fwd.z = -1.0f;
    car_get_orientation(car, g_mtxa);
    mathutil_mtxA_tf_vec(&fwd, &fwd);
    mathutil_vec_normalize_len(&fwd);
    prog_get_perspective(&fovy, &aspect, &near_z, &far_z);
    /* Pick the random distance factor and place the point ahead of the camera. */
    t = 1.5f * ((f32)bg_lig_rand() / 32767.0f) - 0.5f;
    pos = eye;
    speed = car_get_speed(car) / 10.0f;
    dist = speed + (near_z + t * (100.0f - near_z));
    pos.x = pos.x + fwd.x * dist;
    pos.y = pos.y + fwd.y * dist;
    pos.z = pos.z + fwd.z * dist;
    /* A random offset along the camera's up vector. */
    rnd = bg_lig_rand();
    tan_half_fovy = prog_get_tan_half_fovy();
    offset = dist / 10.0f * tan_half_fovy * ((f32)rnd / 32767.0f - 0.5f);
    side.x = ppc_fnmsubs(fwd.z, up.y, fwd.y * up.z);
    side.y = ppc_fnmsubs(fwd.x, up.z, fwd.z * up.x);
    side.z = ppc_fnmsubs(fwd.y, up.x, fwd.x * up.y);
    pos.x = pos.x + up.x * offset;
    pos.y = pos.y + up.y * offset;
    pos.z = pos.z + up.z * offset;
    /* A random offset across the view's width (side = fwd x up) and the scale. */
    rnd = bg_lig_rand();
    tan_half_fovy = prog_get_tan_half_fovy();
    width = aspect * (dist * tan_half_fovy);
    scale = 136.0f * (1.0f - t);
    offset = width * ((f32)rnd / 32767.0f - 0.5f);
    pos.x = pos.x + side.x * offset;
    pos.y = pos.y + side.y * offset;
    pos.z = pos.z + side.z * offset;
    /* The point: its size (larger with the speed), a random turn and turn speed, 20 frames of life. */
    point->pos = pos;
    point->scale.x = scale;
    point->scale.y = scale;
    point->scale.z = scale;
    point->size = (90.0f + speed) * (0.6f + 0.4f * ((f32)bg_lig_rand() / 32767.0f));
    point->rot = (s16)bg_lig_rand();
    point->rot_speed = (s16)(s32)(96.0f * ((f32)bg_lig_rand() / 32767.0f - 0.5f));
    point->life = 20;
}

/* Places every flash point once (bg_lig_pre_update). */
/* @orig main_rel 0x000D5958 */
static void bg_lig_flash_points_init(BgLigWork* work) {
    s32 i;

    for (i = 0; i < BG_LIG_FLASH_POINT_NUM; i++) {
        bg_lig_flash_point_spawn(&work->points[i]);
    }
}

/* Distance from `pos` to `eye` (inlined in the original). */
static inline f32 bg_lig_eye_dist(const Vec* pos, const Vec* eye) {
    f32 dx = pos->x - eye->x;
    f32 dy = pos->y - eye->y;
    f32 dz = pos->z - eye->z;

    return mathutil_sqrt(ppc_len2(dx, dy, dz));
}

/* The first three flash points drift (+0.08 x, +0.1 z per frame) and turn; one is placed again when it
 * leaves the view of screen 0 (radius 4), or when its life is below -180 and it is more than 30 from every
 * camera. The last one stays 20 in front of the camera of screen 0 (size 70). */
/* @orig main_rel 0x000D59A8 */
static void bg_lig_flash_points_update(BgLigWork* work) {
    BgLigFlashPoint* point;
    Vec eye0;
    Vec prev_eye0;
    Vec eye;
    Vec at;
    Vec dir;
    f32 dist;
    u32 count;
    u32 i;
    s32 n;

    /* (read and not used) */
    camera_get_eye(0, &eye0);
    camera_get_prev_eye(0, &prev_eye0);
    for (n = 0; n < BG_LIG_FLASH_POINT_NUM - 1; n++) {
        point = &work->points[n];
        point->life--;
        point->pos.x += 0.08f;
        point->pos.z += 0.1f;
        point->rot += point->rot_speed;
        count = camera_get_view_num();
        camera_get_eye(0, &eye);
        dist = bg_lig_eye_dist(&point->pos, &eye);
        for (i = 1; i < count; i++) {
            camera_get_eye((u8)i, &eye);
            /* the original's minimum macro computes the smaller distance again */
            dist = (dist < bg_lig_eye_dist(&point->pos, &eye)) ? dist : bg_lig_eye_dist(&point->pos, &eye);
        }
        if (camera_test_sphere(&point->pos, 4.0f) == 0) {
            bg_lig_flash_point_spawn(point);
        }
        if (point->life < -180 && dist > 30.0f) {
            bg_lig_flash_point_spawn(point);
        }
    }
    point = &work->points[n];
    point->life--;
    camera_get_eye(0, &eye);
    camera_get_at(0, &at);
    dir.x = at.x - eye.x;
    dir.y = at.y - eye.y;
    dir.z = at.z - eye.z;
    mathutil_vec_normalize_len(&dir);
    point->pos.x = eye.x + dir.x * 20.0f;
    point->pos.y = eye.y + dir.y * 20.0f;
    point->pos.z = eye.z + dir.z * 20.0f;
    point->size = 70.0f;
}

/* BgFuncs.model_func: no model is needed (stops the walk). */
/* @orig main_rel 0x000D5C68 */
s32 bg_lig_model_func(s32 index, void* item) {
    (void)index;
    (void)item;
    return 0;
}

/* BgFuncs.object_func: registers the scene objects matching the background's object name patterns: 0..3
 * the spot lights "PATLAMP_A".."PATLAMP_D" (white, red, white / red with flag 0x08000000), 5
 * "LIG_GROUND_A", 6..9 the rain roads "C08_RAINROAD", "C09_RAINROAD", "C23_RAINROAD", "C34_RAINROAD"
 * (drawn with the ripples with one or two screens), 10 "REPAIRPOINT" (its index for phys.c). */
/* @orig main_rel 0x000D5C70 */
s32 bg_lig_object_func(s32 index, void* item) {
    ColiObject* obj = item;
    BgLigWork* work = g_bg_work.work;
    ColiObject* other;

    switch (index) {
        case 0:
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_ANIMATED;
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_WHITE;
            work->spots[work->spot_count].obj = obj;
            work->spot_count++;
            if (work->spot_count >= BG_LIG_SPOT_MAX) {
                GAME_PANIC_AT("bg_lig.c", 1399, "SPOT LIGHT OVER!");
            }
            break;
        case 1:
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_ANIMATED;
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_RED;
            work->spots[work->spot_count].obj = obj;
            work->spot_count++;
            if (work->spot_count >= BG_LIG_SPOT_MAX) {
                GAME_PANIC_AT("bg_lig.c", 1406, "SPOT LIGHT OVER!");
            }
            break;
        case 2:
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_ANIMATED;
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_WHITE;
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_NO_BEAM;
            work->spots[work->spot_count].obj = obj;
            work->spot_count++;
            if (work->spot_count >= BG_LIG_SPOT_MAX) {
                GAME_PANIC_AT("bg_lig.c", 1414, "SPOT LIGHT OVER!");
            }
            break;
        case 3:
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_ANIMATED;
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_RED;
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_NO_BEAM;
            work->spots[work->spot_count].obj = obj;
            work->spot_count++;
            if (work->spot_count >= BG_LIG_SPOT_MAX) {
                GAME_PANIC_AT("bg_lig.c", 1422, "SPOT LIGHT OVER!");
            }
            break;
        case 5:
            obj->flags |= BG_LIG_OBJ_CLEAR_COLOR_ADD;
            break;
        case 6:
            if (camera_get_view_num() <= 2) {
                obj->flags |= BG_LIG_OBJ_DRAW_RIPPLES;
                work->ripples.scale_s = 27;
                work->ripples.scale_t = 40;
            } else {
                obj->flags &= ~BG_LIG_OBJ_DRAW_RIPPLES;
            }
            break;
        case 7:
        case 8:
        case 9:
            if (camera_get_view_num() <= 2) {
                obj->flags |= BG_LIG_OBJ_DRAW_RIPPLES;
                work->ripples.scale_s = 24;
                work->ripples.scale_t = 24;
            } else {
                obj->flags &= ~BG_LIG_OBJ_DRAW_RIPPLES;
            }
            break;
        case 10:
            work->phys_object = 0;
            for (other = g_coli_course->objects; other != obj; other++) {
                work->phys_object++;
            }
            obj->flags |= BG_LIG_OBJ_HIDDEN;
            break;
        default: /* 4: "BNS_SKY_KUMO_" */
            break;
    }
    return 1;
}

/* ================================================================================================
 * Heap map (source file unknown; .rodata pool 0x6328)
 * ============================================================================================= */

/* Colours of the heap map (.rodata 0x6328): frame, background, arena, allocated cells, free cells, the
 * highlighted free cell. */
static const GXColor s_heap_map_colors[6] = {
    {0x00, 0x00, 0x00, 0xFF}, {0x7F, 0x7F, 0x7F, 0xFF}, {0x00, 0xFF, 0x00, 0xFF},
    {0xFF, 0x00, 0x00, 0xFF}, {0x00, 0x00, 0xFF, 0xFF}, {0xFF, 0xFF, 0x00, 0xFF},
};

/* Bytes of main memory the heap map spans (24 MB). */
#define HEAP_MAP_MEM_SIZE 25165824.0f

/* The offset of an address in the console's main memory (address + 0x80000000, wrapping). port: natively
 * these are host addresses, so the map shows meaningless positions (nothing in the game calls it). */
static inline u32 heap_map_offset(const void* ptr, s32 add) { return (u32)(uintptr_t)ptr + (u32)add + 0x80000000u; }

/* Draws a bar of width x height at *pos (2D, z towards the viewer) that maps main memory: grey background
 * in a black frame, the arena (green), the allocated cells of heap `heap` (red) and its free cells (blue;
 * every 128 main loops the next one is yellow). Moves *pos by (1, 1). Not called by the game. */
/* @orig main_rel 0x000D5FA8 */
void heap_map_draw(s32 heap, Vec* pos, f32 width, f32 height) {
    HeapDesc* desc = heap_get_desc(heap);
    void* arena_lo = OSGetArenaLo();
    void* arena_hi = OSGetArenaHi();
    HeapCell* cell;
    f32 start;
    f32 end;
    u32 count;
    u32 index;

    gxutil_set_z_mode(GX_FALSE, GX_ALWAYS, GX_FALSE);
    gxutil_set_num_chans(1);
    gxutil_set_num_tex_gens(0);
    gxutil_set_num_tev_stages(1);
    gxutil_set_tev_direct(GX_TEVSTAGE0);
    gxutil_set_chan_ctrl(GX_COLOR0A0, GX_FALSE, GX_SRC_REG, GX_SRC_REG, 0, GX_DF_CLAMP, GX_AF_NONE);
    gxutil_set_tev_swap_mode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_C0);
    gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_A0);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
    gxutil_set_cull_mode(GX_CULL_BACK);
    gxutil_set_vtx_desc_direct(1u << GX_VA_POS);

    /* the frame */
    GXSetTevColor(GX_TEVREG0, s_heap_map_colors[0]);
    GXBegin(GX_QUADS, GX_VTXFMT7, 4);
    GXPosition3f32(pos->x, pos->y, pos->z);
    GXPosition3f32(pos->x + width, pos->y, pos->z);
    GXPosition3f32(pos->x + width, pos->y + height, pos->z);
    width -= 1.0f;
    GXPosition3f32(pos->x, pos->y + height, pos->z);
    height -= 1.0f;
    pos->x += 1.0f;
    pos->y += 1.0f;

    /* the background */
    GXSetTevColor(GX_TEVREG0, s_heap_map_colors[1]);
    GXBegin(GX_QUADS, GX_VTXFMT7, 4);
    GXPosition3f32(pos->x, pos->y, pos->z - 0.001f);
    GXPosition3f32(pos->x + width, pos->y, pos->z - 0.001f);
    GXPosition3f32(pos->x + width, pos->y + height, pos->z - 0.001f);
    GXPosition3f32(pos->x, pos->y + height, pos->z - 0.001f);

    /* the arena */
    GXSetTevColor(GX_TEVREG0, s_heap_map_colors[2]);
    GXBegin(GX_QUADS, GX_VTXFMT7, 4);
    start = (f32)heap_map_offset(arena_lo, 0) * width / HEAP_MAP_MEM_SIZE;
    end = (f32)heap_map_offset(arena_hi, 0) * width / HEAP_MAP_MEM_SIZE;
    GXPosition3f32(pos->x + start, pos->y, pos->z - 0.002f);
    GXPosition3f32(pos->x + end, pos->y, pos->z - 0.002f);
    GXPosition3f32(pos->x + end, pos->y + height, pos->z - 0.002f);
    GXPosition3f32(pos->x + start, pos->y + height, pos->z - 0.002f);
    if (desc == NULL) {
        return;
    }

    /* the allocated cells */
    for (cell = desc->allocated; cell != NULL; cell = cell->next) {
        GXSetTevColor(GX_TEVREG0, s_heap_map_colors[3]);
        GXBegin(GX_QUADS, GX_VTXFMT7, 4);
        start = (f32)heap_map_offset(cell, 0) * width / HEAP_MAP_MEM_SIZE;
        GXPosition3f32(pos->x + start, pos->y, pos->z - 0.002f);
        GXPosition3f32(pos->x + width * (f32)heap_map_offset(cell, cell->size) / HEAP_MAP_MEM_SIZE, pos->y,
                       pos->z - 0.002f);
        GXPosition3f32(pos->x + width * (f32)heap_map_offset(cell, cell->size) / HEAP_MAP_MEM_SIZE, pos->y + height,
                       pos->z - 0.002f);
        GXPosition3f32(pos->x + start, pos->y + height, pos->z - 0.002f);
    }

    /* the free cells (count: their number less one) */
    count = 0;
    for (cell = desc->free; cell != NULL;) {
        cell = cell->next;
        if (cell == NULL) {
            break;
        }
        count++;
    }
    index = 0;
    for (cell = desc->free; cell != NULL; cell = cell->next) {
        GXSetTevColor(GX_TEVREG0, s_heap_map_colors[4]);
        if (cell->next != NULL) {
            if (index == (g_main_loop_count >> 7) % count) {
                GXSetTevColor(GX_TEVREG0, s_heap_map_colors[5]);
            }
            index++;
        }
        GXBegin(GX_QUADS, GX_VTXFMT7, 4);
        start = (f32)heap_map_offset(cell, 0) * width / HEAP_MAP_MEM_SIZE;
        GXPosition3f32(pos->x + start, pos->y, pos->z - 0.002f);
        GXPosition3f32(pos->x + width * (f32)heap_map_offset(cell, cell->size) / HEAP_MAP_MEM_SIZE, pos->y,
                       pos->z - 0.002f);
        GXPosition3f32(pos->x + width * (f32)heap_map_offset(cell, cell->size) / HEAP_MAP_MEM_SIZE, pos->y + height,
                       pos->z - 0.002f);
        GXPosition3f32(pos->x + start, pos->y + height, pos->z - 0.002f);
    }
}

/* ================================================================================================
 * The F-Zero AX arcade link (source file unknown; .rodata 0x6358, .data 0x3DC38)
 *
 * On an arcade cabinet these report the state of the link between cabinets; the console game keeps
 * only stubs that say "not a cabinet, nobody linked".
 * ============================================================================================= */

/* Machines of the linked players (.rodata 0x6358). */
static const u8 s_ax_link_machines[4] = {6, 2, 5, 4};
/* The name of a linked player (.data 0x3DC38): "アミューズメント" ("amusement") in Shift-JIS. */
static const char s_ax_link_player_name[] = "\x83\x41\x83\x7E\x83\x85\x81\x5B\x83\x59\x83\x81\x83\x93\x83\x67";

/* sel.c (mode menu): non-zero sends the race setup to the challenger standby screen. */
/* @orig main_rel 0x000D6680 */
u8 ax_link_is_cabinet(void) { return 0; }

/* sel.c (challenger standby). */
/* @orig main_rel 0x000D6688 */
u8 ax_link_is_connected(void) { return 1; }

/* sel.c / archive.c: with ax_link_is_host, whether the decide sound plays. */
/* @orig main_rel 0x000D6690 */
u8 ax_link_is_client(void) { return 0; }

/* sel.c, archive.c, custom_memcard.c and sel_static_disp.c ask it; always 0. */
/* @orig main_rel 0x000D6698 */
u8 ax_link_is_host(void) { return 0; }

/* sel.c (challenger standby / wait): whether the link reached `state`. */
/* @orig main_rel 0x000D66A0 */
u8 ax_link_check_state(s32 state) {
    (void)state;
    return 0;
}

/* sel.c (challenger standby), next to ax_link_check_state(16); always 0. */
/* @orig main_rel 0x000D66A8 */
u8 ax_link_challenger_entered(void) { return 0; }

/* sel.c, custom_memcard.c, sel_static_disp.c: the player of this cabinet. */
/* @orig main_rel 0x000D66B0 */
u8 ax_link_get_own_player(void) { return 0; }

/* sel.c: the custom machine record of a linked player. port: the original is an empty function whose
 * callers use r3, i.e. the player number they passed in. */
/* @orig main_rel 0x000D66B8 */
u8 ax_link_get_custom_record(u8 player) { return player; }

/* car_marker.c: copies the name of a linked player (16 bytes, not terminated) to `name`. */
/* @orig main_rel 0x000D66BC */
u8 ax_link_get_player_name(u8 player, char* name) {
    (void)player;
    mem_copy_fast(name, s_ax_link_player_name, 16);
    return 1;
}

/* sel.c (mode menu, before the course selection). */
/* @orig main_rel 0x000D66F4 */
void ax_link_reset(void) {}

/* sel.c (config): the machine and colour of a linked player (the colour cycles every (player + 1) / 2
 * seconds). */
/* @orig main_rel 0x000D66F8 */
void ax_link_get_machine(u8 player, s8* machine, s8* color) {
    *machine = (s8)s_ax_link_machines[player];
    *color = (s8)(((u32)g_frame_counter / (u32)((player + 1) * 30)) & 3);
}

/* sel.c (config): whether a linked player is present. */
/* @orig main_rel 0x000D6740 */
u8 ax_link_player_present(u8 player) {
    (void)player;
    return 1;
}

/* ================================================================================================
 * Lightning bolt and smoke (source file unknown; .rodata pool 0x6360)
 * ============================================================================================= */

/* Spawns a lightning bolt (effect kind 19) at `pos` reaching to `end`, when either point is in view
 * (radius 4) and both are at least 2000 from every camera: random size and roll (1 +- 0.1), a pale
 * random colour, `core` selects the core model (effect.h). */
/* @orig main_rel 0x000D6748 */
void bg_lig_bolt_spawn(const Vec* end, const Vec* pos, s16 core) {
    Effect effect;
    Vec eye;
    f32 dist;
    f32 bright;
    u32 count;
    u32 i;
    s32 rnd_scale;
    s32 rnd_roll;

    if (camera_test_sphere(end, 4.0f) == 0 && camera_test_sphere(pos, 4.0f) == 0) {
        return;
    }
    count = camera_get_view_num();
    camera_get_eye(0, &eye);
    dist = bg_lig_eye_dist(end, &eye);
    for (i = 1; i < count; i++) {
        camera_get_eye((u8)i, &eye);
        /* the original's minimum macro computes the smaller distance again */
        dist = (dist < bg_lig_eye_dist(end, &eye)) ? dist : bg_lig_eye_dist(end, &eye);
    }
    if (dist < 2000.0f) {
        return;
    }
    count = camera_get_view_num();
    camera_get_eye(0, &eye);
    dist = bg_lig_eye_dist(pos, &eye);
    for (i = 1; i < count; i++) {
        camera_get_eye((u8)i, &eye);
        /* the original's minimum macro computes the smaller distance again */
        dist = (dist < bg_lig_eye_dist(pos, &eye)) ? dist : bg_lig_eye_dist(pos, &eye);
    }
    if (!(dist >= 2000.0f)) {
        return;
    }
    memset(&effect, 0, sizeof(effect));
    rnd_scale = bg_lig_rand();
    rnd_roll = bg_lig_rand();
    effect.car_index = 0;
    effect.kind = EFFECT_KIND_BOLT;
    effect.screen_mask = 0xFFFF;
    effect.bolt_end = *end;
    effect.bolt_pos = *pos;
    effect.pos = *pos;
    effect.vel.x = 0.0f;
    effect.vel.y = 0.0f;
    effect.vel.z = 0.0f;
    /* computed in double precision like the original (0.5, 0.2 and 1.0 are doubles) */
    effect.scale = (f32)(1.0 + 0.2 * ((f32)rnd_scale / 32767.0f - 0.5));
    effect.bolt_roll = (f32)(1.0 + 0.2 * ((f32)rnd_roll / 32767.0f - 0.5));
    effect.bolt_core = (u16)core;
    bright = 0.8f + 0.2f * ((f32)(u16)effect_rand() / 32767.0f);
    effect.color_g = (224.0f * bright) / 255.0f;
    effect.color_b = (176.0f * bright) / 255.0f;
    effect.color_r = (255.0f * (0.5f * (1.0f + bright))) / 255.0f;
    effect.bolt_dir.x = 0.8f * ((f32)(u16)effect_rand() / 32767.0f - 0.5f);
    effect.bolt_dir.y = 0.8f * ((f32)(u16)effect_rand() / 32767.0f - 0.5f);
    effect.bolt_dir.z = 0.8f * ((f32)(u16)effect_rand() / 32767.0f - 0.5f);
    mathutil_vec_normalize_len(&effect.bolt_dir);
    effect.bolt_unk_AC = 20;
    effect_spawn(&effect);
}

/* A puff of smoke (effect kind 13, efcmdl model 45) rising from `point` every 20 frames, when the point is in
 * view (radius 20 * size) and a camera is within 800 of it: a random offset of up to 5 sideways, life
 * 60 * (1.5..2) frames, a slight random drift with an upward push of 0.1 + 0.09 * size * (0..1), size `size`
 * growing towards 30 * size, a pale blue-white colour, drag easing from 0.05..0.07 to 0.2, a random roll
 * speed. Called by bg_for.c for the course points with flag 2. */
/* @orig main_rel 0x000D6C10 */
void bg_smoke_spawn(const ColiCoursePoint* point, f32 size) {
    Effect effect;
    Vec eye;
    f32 dist;
    f32 rise;
    f32 bright;
    u32 count;
    u32 i;
    u8 n;

    if ((u32)g_frame_counter % 20 != 0) {
        return;
    }
    if (camera_test_sphere(&point->pos, 20.0f * size) == 0) {
        return;
    }
    count = camera_get_view_num();
    camera_get_eye(0, &eye);
    dist = bg_lig_eye_dist(&point->pos, &eye);
    for (i = 1; i < count; i++) {
        camera_get_eye((u8)i, &eye);
        /* the original's minimum macro computes the smaller distance again */
        dist = (dist < bg_lig_eye_dist(&point->pos, &eye)) ? dist : bg_lig_eye_dist(&point->pos, &eye);
    }
    if (dist > 800.0f) {
        return;
    }
    memset(&effect, 0, sizeof(effect));
    effect.kind = EFFECT_KIND_SMOKE;
    effect.car_index = 0;
    effect.screen_mask = 0xFFFF;
    effect.model_or_work = g_efcmdl_gma->models[45].model;
    rise = 0.09 * size;
    /* (a loop that runs once) */
    for (n = 1; n != 0; n--) {
        effect.pos = point->pos;
        effect.pos.x = effect.pos.x + 10.0f * ((f32)(u16)effect_rand() / 32767.0f - 0.5);
        effect.pos.y = effect.pos.y + 10.0f * ((f32)(u16)effect_rand() / 32767.0f - 0.5);
        effect.pos.z = effect.pos.z + 10.0f * ((f32)(u16)effect_rand() / 32767.0f - 0.5);
        effect.vel.x = 0.0f;
        effect.vel.y = 0.0f;
        effect.vel.z = 0.0f;
        effect.life = (s32)(60.0f * (1.5f + 0.5f * ((f32)(u16)effect_rand() / 32767.0f)));
        effect.vel.x = effect.vel.x + 0.02f * ((f32)(u16)effect_rand() / 32767.0f - 0.5);
        effect.vel.z = effect.vel.z + 0.02f * ((f32)(u16)effect_rand() / 32767.0f - 0.5);
        effect.vel.y = effect.vel.y + (0.1 + rise * ((f32)(u16)effect_rand() / 32767.0f));
        effect.pos.x -= effect.vel.x;
        effect.pos.y -= effect.vel.y;
        effect.pos.z -= effect.vel.z;
        effect.scale = size;
        effect.scale_target = 30.0 * size;
        effect.smoke_unk_B2 = 14;
        bright = 0.8f + 0.2f * ((f32)(u16)effect_rand() / 32767.0f);
        effect.color_r = (221.0f * (0.5f * (1.0f + bright))) / 255.0f;
        effect.color_g = (221.0f * bright) / 255.0f;
        effect.color_b = (255.0f * bright) / 255.0f;
        effect.drag_target = 0.2f;
        effect.drag = 0.05 + 0.02 * ((f32)(u16)effect_rand() / 32767.0f);
        /* 182.04445 = 0x10000 / 360: up to +-90 degrees per frame */
        effect.roll_speed = (s16)(s32)(182.04445f * ((f32)(u16)effect_rand() / 32767.0f - 0.5));
        effect_spawn(&effect);
    }
}
