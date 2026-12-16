/* bg_cas.c - funcdb unit "bg_cas" of main.rel. It covers four original source files (only the first one
 * reveals its name):
 * - bg_cas.c (main_rel 0xFA6C0-0xFB86F, .rodata pool 0x7480-0x758F, .data 0x3EED0-0x3EFA7, .bss
 *   0x84428): background 13 (Casino Palace, models bg/bg_cas), its dice and its coins; it asserts with
 *   "bg_cas.c" / "DICE OVER!" (.data 0x3EF90 / 0x3EF9C). Its functions before bg_cas_object_func are
 *   attributed to this unit by tools/decomp/unit_overrides.csv.
 * - the animated texture layers of background materials (main_rel 0xFB870-0xFC413, .rodata pool
 *   0x7590-0x75FF, .bss 0x84450-0x850BF): named "tex_anim" here.
 * - the emblems of custom machines (main_rel 0xFC414-0xFE5DF, .rodata pool 0x7600-0x76A7, .data
 *   0x3EFA8-0x3EFB7, .bss 0x850C0-0x8524F): named "emblem" here.
 * - background 14 (models bg/bg_met, Outer Space; main_rel 0xFE5E0-0x1013BF, .rodata pool
 *   0x76A8-0x77F7): meteors with sparks and space dust, named "bg_met" here.
 * - the functions of backgrounds 1, 17 and 18 (main_rel 0x1013C0-0x1014B3, no data): named "bg_mut"
 *   here after background 1 (Mute City).
 * The cloth test functions that follow (main_rel 0x1014B4-0x101AE7) belong to cloth.c (their .data
 * precedes the "cloth.c" string; see tools/decomp/unit_overrides.csv).
 * The files are kept together until their names are known. */
/* Subsystem document: docs/game/courses.md */
/* clang-format off */
#include "game.h"
#include "main/bg_cas.h"
#include "dol/avdisp_mat.h"
#include "dol/avload.h"
#include "dol/avsystem.h"
#include "dol/gxutil.h"
#include "dol/main.h"
#include "dol/mathutil.h"
#include "dol/mathutil_ext.h"
#include "dol/screen.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/archive.h"
#include "main/avline.h"
#include "main/background.h"
#include "main/car.h"
#include "main/effect.h"
#include "main/font.h"
#include "main/game_c.h"
#include "main/objput.h"
#include "main/phys.h"
#include "main/prog.h"
#include "main/ptclput.h"
#include "main/screen_effect.h"
#include "main/sel_static_disp.h"
#include "main/stcoli.h"
#include "main/camera.h"
#include "main/bg_interp.h"
/* clang-format on */

/* ================================================================================================
 * bg_cas.c (background 13: Casino Palace)
 * ============================================================================================= */

/* One face of the dice cube: its corners (indices into s_bg_cas_dice_corners) and its normal (not
 * read). */
typedef struct BgCasDiceFace {
    /* 0x0 */ u8 corners[4];
    /* 0x4 */ Vec normal;
} BgCasDiceFace; /* size = 0x10 */

/* The faces of the dice cube (s_bg_cas_dice_faces). */
static const BgCasDiceFace s_bg_cas_dice_faces[6] = {
    {{0, 1, 3, 2}, {1.0f, 0.0f, 0.0f}},  {{0, 4, 5, 1}, {0.0f, 1.0f, 0.0f}},
    {{0, 2, 6, 4}, {0.0f, 0.0f, 1.0f}},  {{4, 6, 7, 5}, {-1.0f, 0.0f, 0.0f}},
    {{2, 3, 7, 6}, {0.0f, -1.0f, 0.0f}}, {{1, 5, 7, 3}, {0.0f, 0.0f, -1.0f}},
};

/* The corners of the dice cube (s_bg_cas_dice_corners). */
static const Vec s_bg_cas_dice_corners[8] = {
    {1.0f, 1.0f, 1.0f},   {1.0f, 1.0f, -1.0f},   {1.0f, -1.0f, 1.0f},   {1.0f, -1.0f, -1.0f},
    {-1.0f, 1.0f, 1.0f},  {-1.0f, 1.0f, -1.0f},  {-1.0f, -1.0f, 1.0f},  {-1.0f, -1.0f, -1.0f},
};

/* The coins (s_bg_cas_coins). */
static BgCasCoins s_bg_cas_coins;

/* g_bg_cas_coin_presets (lbl_1_rodata_74D8 + 0xC) */
const BgCasCoins g_bg_cas_coin_presets[3] = {
    {1, 0, 0, 0, 0, 0, {0, 0}, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}},
    {1, 300, 5, 5, 200, 0, {0, 0}, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}},
    {1, 600, 3, 20, 500, 0, {0, 0}, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}},
};

/* port: on the console the image buffer of the dice's screen effect is the memory of the start-up logo
 * image (main.dol g_boot_logo_image, 0x25800 bytes, free after the start-up); the port gives the effect
 * a buffer of its own of the same size. */
static _Alignas(32) u8 s_bg_cas_effect_image[0x25800];

static void bg_cas_dice_init_proj(BgCasWork* work);
static void bg_cas_dice_draw(void);
static void bg_cas_coins_update(void);

/* The game's random numbers (the original steps g_rand_seed inline). */
static inline s32 bg_cas_rand(void) {
    g_rand_seed = g_rand_seed * 0x676A4B6Bu + 0x33CBu;
    return (s32)((g_rand_seed >> 16) & 0x7FFF);
}

/* BgFuncs.load: creates the screen effect whose image the dice show, drawn by bg_cas_dice_draw. */
/* @orig main_rel 0x000FA6C0 */
void bg_cas_load(void) {
    ScreenEffectRect rect = {0, 0, 640, 480, 0, 0, 1};
    BgCasWork* work = g_bg_work.work;

    work->effect_id = screfc_set_mode(35, &rect, 0);
    PORT_NOTE("own image buffer instead of the start-up logo memory");
    screfc_set_image((u8)work->effect_id, 0, s_bg_cas_effect_image);
    screfc_set_draw_func((u8)work->effect_id, bg_cas_dice_draw);
}

/* BgFuncs.init: clears the work block (keeping the dice model), sets up the dice projection (one screen
 * and a dice model) or frees the screen effects, registers the scene objects and starts the coins; frees
 * the screen effects when the course has no dice. */
/* @orig main_rel 0x000FA75C */
void bg_cas_init(void) {
    u8 screens = camera_get_view_num();
    BgCasWork* work = g_bg_work.work;
    GmaModel* model = work->model;

    mem_set_fast(work, 0, sizeof(BgCasWork));
    work->model = model;
    if (work->model != NULL && screens <= 1) {
        bg_cas_dice_init_proj(work);
    } else {
        screfc_end_all();
        screfc_free_heap();
        work->dice_count = 0;
    }
    work->table_index = -1;
    bg_init_objects();
    bg_cas_coins_init(&s_bg_cas_coins);
    bg_cas_coins_start(&s_bg_cas_coins);
    if (work->dice_count == 0) {
        screfc_end_all();
        screfc_free_heap();
        work->dice_count = 0;
    }
}

/* BgFuncs.pre_update (nothing to do). */
/* @orig main_rel 0x000FA82C */
void bg_cas_pre_update(void) {}

/* BgFuncs.update */
/* @orig main_rel 0x000FA830 */
void bg_cas_update(void) {
    bg_objects_animate_all();
    bg_cas_coins_update();
}

/* BgFuncs.free: frees the screen effects. */
/* @orig main_rel 0x000FA854 */
void bg_cas_free(void) {
    screfc_end_all();
    screfc_free_heap();
}

/* BgFuncs.draw */
/* @orig main_rel 0x000FA878 */
void bg_cas_draw(void) { bg_draw_objects_default(); }

/* BgFuncs.unused_18, which nothing calls (empty). */
/* @orig main_rel 0x000FA898 */
void bg_cas_unused_hook(void) {}

/* Sets up, for every screen, the texture matrix that projects the screen image onto the dice: a light
 * perspective with the camera's field of view mapped onto the screen's scissor box. Also clears the
 * dice list. */
/* @orig main_rel 0x000FA89C */
static void bg_cas_dice_init_proj(BgCasWork* work) {
    u8 screens = camera_get_view_num();
    f32 fovy;
    f32 aspect;
    f32 near_z;
    f32 far_z;
    f32 x0;
    f32 y0;
    f32 w;
    f32 h;
    u32 left;
    u32 top;
    u32 width;
    u32 height;
    s16 center_x;
    s16 center_y;
    s32 i;

    work->dice_count = 0;
    work->image_scale = 1.0f;
    for (i = 0; i < screens; i++) {
        camera_set_view(i);
        GXGetScissor(&work->scissor_left[i], &work->scissor_top[i], &work->scissor_width[i],
                     &work->scissor_height[i]);
        work->image_width[i] = (u32)((f32)work->scissor_width[i] / work->image_scale);
        work->image_height[i] = (u32)((f32)work->scissor_height[i] / work->image_scale);
        width = work->scissor_width[i];
        height = work->scissor_height[i];
        left = work->scissor_left[i];
        top = work->scissor_top[i];
        center_x = (s16)(left + width / 2);
        center_y = (s16)(top + height / 2);
        x0 = (f32)(s16)left / (f32)center_x - 1.0f;
        y0 = (f32)(s16)top / (f32)center_y - 1.0f;
        prog_get_perspective(&fovy, &aspect, &near_z, &far_z);
        h = ((f32)(s16)(top + height) / (f32)center_y - 1.0f) - y0;
        w = ((f32)(s16)(left + width) / (f32)center_x - 1.0f) - x0;
        C_MTXLightPerspective(work->dice_tex_mtx[i], fovy, aspect, 1.0f / w, -1.0f / h, -x0 / w, -y0 / h);
        camera_reset_viewport(i);
    }
}

/* Screen effect callback: tells the effect to skip its image when no die is visible on any screen
 * (within 700 units and in the view), then draws every die of every screen: its six faces with the
 * effect's image (projected from the camera, shifted by the face's position on the screen) and the dice
 * model over them at half opacity. Not on course 45. */
/* @orig main_rel 0x000FAB40 */
static void bg_cas_dice_draw(void) {
    BgCasWork* work = g_bg_work.work;
    const BgCasDiceFace* face;
    ColiObject* die;
    Vec cam_pos;
    Vec corners[4];
    Vec center;
    Vec ndc;
    Mtx shift;
    f32 dx;
    f32 dy;
    f32 dz;
    s32 screens;
    s32 screen;
    s32 i;
    s32 j;
    u8 skip;

    camera_get_current_view();
    if (work->dice_count == 0) {
        return;
    }
    if (game_get_race_state() == 45) {
        return;
    }
    skip = 1;
    screens = camera_get_view_num();
    for (screen = 0; skip && screen < screens; screen++) {
        camera_set_view(screen);
        mathutil_mtxA_from_mtxB();
        camera_get_eye((u8)screen, &cam_pos);
        for (i = 0; i < work->dice_count; i++) {
            die = work->dice[i];
            if (die->area_mask != 0xFFFFFFFFu && !(die->area_mask & g_bg_work.area_mask)) {
                continue;
            }
            if (!(die->flags & g_bg_work.screen_bit)) {
                continue;
            }
            dx = cam_pos.x - die->pos.x;
            dy = cam_pos.y - die->pos.y;
            dz = cam_pos.z - die->pos.z;
            if (ppc_len2(dx, dy, dz) < 490000.0f && view_frustum_test_sphere(&die->pos, 20.0f) != 0) {
                skip = 0;
                break;
            }
        }
    }
    screfc_set_skip((u8)work->effect_id, skip);

    screens = camera_get_view_num();
    for (screen = 0; screen < screens; screen++) {
        camera_set_view(screen);
        for (i = 0; i < work->dice_count; i++) {
            die = work->dice[i];
            if (die->area_mask != 0xFFFFFFFFu && !(die->area_mask & g_bg_work.area_mask)) {
                continue;
            }
            if (!(die->flags & g_bg_work.screen_bit)) {
                continue;
            }
            mathutil_mtxA_from_mtxB();
            mathutil_mtxA_translate(&die->pos);
            mathutil_mtxA_rotate_z(die->rot[2]);
            mathutil_mtxA_rotate_y(die->rot[1]);
            mathutil_mtxA_rotate_x(die->rot[0]);
            mathutil_mtxA_rotate_z(0x1C71);
            mathutil_mtxA_rotate_y(0);
            mathutil_mtxA_rotate_x(0x2000);
            mathutil_mtxA_scale_s(13.0f);
            mathutil_mtxA_scale(&die->scale);
            /* port: frame interpolation (docs/FRAMERATE.md "Tags (0.2.0)"): the rolling die (matrix A = view * world;
             * its model below shares the tag: the constant turn and scale between the two cancel out) */
            GXPortInterpObjectEx(BG_INTERP_ID_DICE, die, g_mtxa, NULL, GX_PORT_INTERP_IN_VIEW);
            gxutil_load_mtxa();
            gxutil_nop();
            gxutil_load_tex_obj(screfc_get_tex_obj((u8)work->effect_id, 0), GX_TEXMAP0);
            gxutil_set_cull_mode(GX_CULL_BACK);
            gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX3x4, GX_TG_POS, GX_TEXMTX0, GX_FALSE, GX_PTIDENTITY);
            gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
            gxutil_set_tev_op(GX_TEVSTAGE0, GX_REPLACE);
            gxutil_set_tev_direct(GX_TEVSTAGE0);
            gxutil_set_num_tev_stages(1);
            gxutil_set_num_tex_gens(1);
            gxutil_set_num_ind_stages(0);
            gxutil_set_num_chans(0);
            gxutil_set_vtx_desc_direct(1 << GX_VA_POS);
            gxutil_set_z_mode(GX_TRUE, GX_LEQUAL, GX_FALSE);
            gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_ZERO, GX_LO_CLEAR);
            mathutil_mtxA_push();
            for (j = 0, face = s_bg_cas_dice_faces; j < 6; j++, face++) {
                mathutil_mtxA_peek();
                corners[0] = s_bg_cas_dice_corners[face->corners[0]];
                corners[2] = s_bg_cas_dice_corners[face->corners[2]];
                corners[1] = s_bg_cas_dice_corners[face->corners[1]];
                corners[3] = s_bg_cas_dice_corners[face->corners[3]];
                center.x = (corners[0].x + corners[2].x) * 0.5f;
                center.y = (corners[0].y + corners[2].y) * 0.5f;
                center.z = (corners[0].z + corners[2].z) * 0.5f;
                mathutil_project_point_ndc(&center, &ndc, prog_get_tan_half_fovy());
                mathutil_mtxA_push();
                mathutil_mtxA_from_translate_xyz((f32)(50.0 * -ndc.x), (f32)(10.0 * -ndc.y), 0.0f);
                mathutil_mtxA_to_mtx(shift);
                mathutil_mtxA_pop();
                mathutil_mtxA_mult_left(shift);
                mathutil_mtxA_mult_left(work->dice_tex_mtx[screen]);
                GXLoadTexMtxImm(g_mtxa, GX_TEXMTX0, GX_MTX3x4);
                GXBegin(GX_QUADS, GX_VTXFMT0, 4);
                GXPosition3f32(corners[0].x, corners[0].y, corners[0].z);
                GXPosition3f32(corners[1].x, corners[1].y, corners[1].z);
                GXPosition3f32(corners[2].x, corners[2].y, corners[2].z);
                GXPosition3f32(corners[3].x, corners[3].y, corners[3].z);
            }
            mathutil_mtx_stack_drop();
            if (work->model != NULL) {
                gxutil_set_z_mode(GX_TRUE, GX_LEQUAL, GX_TRUE);
                mathutil_mtxA_from_mtxB();
                mathutil_mtxA_translate(&die->pos);
                mathutil_mtxA_rotate_z(die->rot[2]);
                mathutil_mtxA_rotate_y(die->rot[1]);
                mathutil_mtxA_rotate_x(die->rot[0]);
                mathutil_mtxA_scale(&die->scale);
                gxutil_load_mtxa();
                objput_set_alpha(0.5f);
                objput_draw_model(work->model);
                objput_set_alpha(1.0f);
            }
            GXPortInterpObjectEnd(); /* port: (above) */
        }
        camera_reset_viewport(screen);
    }
}

/* Returns the coins (phys_init reads max_count). */
/* @orig main_rel 0x000FB0A8 */
BgCasCoins* bg_cas_get_coins(void) { return &s_bg_cas_coins; }

/* Resets the coins: inactive, no time limit, 20 coins every 3 frames out of a 20-wide box at height 20,
 * at most 0 coins. (The original sets the first two fields through the argument and the others in
 * s_bg_cas_coins directly; it is only called with s_bg_cas_coins.) */
/* @orig main_rel 0x000FB0B4 */
void bg_cas_coins_init(BgCasCoins* coins) {
    Vec pos = {0.0f, 20.0f, 0.0f};
    Vec spread = {20.0f, 0.0f, 0.0f};

    coins->active = 0;
    coins->timer = -1;
    s_bg_cas_coins.interval = 3;
    s_bg_cas_coins.per_spawn = 20;
    s_bg_cas_coins.max_count = 0;
    s_bg_cas_coins.unk_0C = 30;
    mem_copy_fast(&s_bg_cas_coins.pos, &pos, sizeof(Vec));
    mem_copy_fast(&s_bg_cas_coins.spread, &spread, sizeof(Vec));
}

/* Starts the spawning of coins. */
/* @orig main_rel 0x000FB180 */
void bg_cas_coins_start(BgCasCoins* coins) { coins->active = 1; }

/* Run by bg_cas_update (the background's update, which bg_update skips with 3 or 4 screens): lets the falling
 * coins land on the floor (y = 0), ages the visible coins (they fade out over their last 30 frames and vanish
 * after 240 or 120 frames) and, while the spawning is active, brings hidden coins back at random points of the
 * spawn box. */
/* @orig main_rel 0x000FB18C */
static void bg_cas_coins_update(void) {
    Vec up = {0.0f, 1.0f, 0.0f};
    BgCasCoins* coins;
    PhysObj* obj;
    Vec pos;
    Vec ofs;
    Vec vel;
    Vec omega;
    f32 floor_y;
    f32 life;
    f32 left;
    f32 alpha;
    s16 count;
    s16 spawned;
    s16 i;

    /* Coins with NOCOLI_STG: one whose pos.y is below 0.99 x radius x scale.x is put back at that height, gets
     * phys_obj_bounce with the normal +y and the stop speed 0.05 x restitution, and gets HIT_STG. */
    count = phys_get_count(PHYS_KIND_COIN);
    for (i = 0; i < count; i++) {
        obj = phys_get_obj(PHYS_KIND_COIN, i);
        if (phys_obj_test_flags(obj, PHYS_FLAG_NOCOLI_STG)) {
            floor_y = 0.0f + 0.99f * obj->radius * obj->scale.x;
            if (obj->pos.y < floor_y) {
                obj->pos.y = floor_y;
                phys_obj_bounce(obj, &up, 0.05f * obj->restitution);
                phys_obj_set_flags(obj, PHYS_FLAG_HIT_STG);
            }
        }
    }

    /* Ageing: shown_frames counts up while neither NODISP nor NOCALC is set; past the life (240 when
     * index % 4 == 0, else 120) the coin is hidden (NODISP | NOCALC) with the count back at 0; with fewer than
     * 30 left its alpha is (life - shown_frames) / 30. */
    count = phys_get_count(PHYS_KIND_COIN);
    for (i = 0; i < count; i++) {
        obj = phys_get_obj(PHYS_KIND_COIN, i);
        if (!phys_obj_test_flags(obj, PHYS_FLAG_NODISP | PHYS_FLAG_NOCALC)) {
            obj->shown_frames++;
        }
        life = (obj->index % 4 == 0) ? 240.0f : 120.0f;
        if ((f32)(u32)obj->shown_frames > life) {
            obj->shown_frames = 0;
            phys_obj_set_flags(obj, PHYS_FLAG_NODISP | PHYS_FLAG_NOCALC);
        } else {
            left = life - (f32)(u32)obj->shown_frames;
            if (left < 30.0f) {
                alpha = left / 30.0f;
                if (alpha < 0.0f) {
                    alpha = 0.0f;
                } else if (alpha > 1.0f) {
                    alpha = 1.0f;
                }
                phys_obj_set_alpha(obj, alpha);
            }
        }
    }

    /* Spawning, only while active is 1: timer counts down to 0 unless it is -1 (no limit); at 0 active is
     * cleared, but the spawn part below still runs this time. When (u32)g_frame_counter % interval is 0, up to
     * per_spawn hidden coins (NODISP or NOCALC) come back, each only while the coins not collected (GET) are
     * fewer than max_count. */
    coins = &s_bg_cas_coins;
    if (coins->active != 1) {
        return;
    }
    if (coins->timer != -1) {
        /* the original: timer = (timer-- > 0) ? timer-- : 0 */
        if (coins->timer > 0) {
            coins->timer--;
        } else {
            coins->timer = 0;
        }
    }
    if (coins->timer == 0) {
        s_bg_cas_coins.active = 0;
    }
    count = phys_get_count(PHYS_KIND_COIN);
    if ((u32)g_frame_counter % (u32)coins->interval != 0) {
        return;
    }
    spawned = 0;
    for (i = 0; i < count; i++) {
        obj = phys_get_obj(PHYS_KIND_COIN, i);
        if (!phys_obj_test_flags(obj, PHYS_FLAG_NODISP | PHYS_FLAG_NOCALC)) {
            continue;
        }
        if (spawned >= coins->per_spawn) {
            continue;
        }
        if (phys_get_remaining_count(PHYS_KIND_COIN) >= coins->max_count) {
            continue;
        }
        phys_obj_clear_flags(obj, PHYS_FLAG_NODISP | PHYS_FLAG_NOCALC);
        phys_obj_clear_flags(obj, PHYS_FLAG_LAND);
        phys_obj_set_alpha(obj, 1.0f);
        obj->shown_frames = 0;
        /* A random point of the box pos +- spread / 2, a spin of (2 or 3) x pi / 60 about each axis and a
         * velocity along +z of (30 .. 209) / 216. */
        ofs.x = coins->spread.x * -0.5f;
        ofs.y = coins->spread.y * -0.5f;
        ofs.z = coins->spread.z * -0.5f;
        ofs.x += coins->spread.x * ((f32)bg_cas_rand() / 32767.0f);
        ofs.y += coins->spread.y * ((f32)bg_cas_rand() / 32767.0f);
        ofs.z += coins->spread.z * ((f32)bg_cas_rand() / 32767.0f);
        pos.x = coins->pos.x + ofs.x;
        pos.y = coins->pos.y + ofs.y;
        pos.z = coins->pos.z + ofs.z;
        phys_obj_set_pos(obj, &pos);
        omega.x = 0.05235988f * (f32)(bg_cas_rand() % 2 + 2);
        omega.y = 0.05235988f * (f32)(bg_cas_rand() % 2 + 2);
        omega.z = 0.05235988f * (f32)(bg_cas_rand() % 2 + 2);
        phys_obj_set_omega(obj, &omega);
        mem_set_fast(&vel, 0, sizeof(Vec));
        vel.z = (f32)((bg_cas_rand() % 180 + 30) / 216.0);
        phys_obj_set_vel(obj, &vel);
        spawned++;
    }
}

/* BgFuncs.model_func: model list entry 0 is the dice model. */
/* @orig main_rel 0x000FB770 */
s32 bg_cas_model_func(s32 index, void* item) {
    BgCasWork* work = g_bg_work.work;

    switch (index) {
    case 0:
        work->model = ((GmaModelEntry*)item)->model;
        break;
    }
    return 1;
}

/* BgFuncs.object_func: list entry 0 is the object whose index bg_cas.c keeps (BgCasWork.table_index),
 * list entry 1 the dice. Both are taken out of the normal object drawing (flag 0x80000000). */
/* @orig main_rel 0x000FB798 */
s32 bg_cas_object_func(s32 index, void* item) {
    BgCasWork* work = g_bg_work.work;
    ColiObject* object = item;

    switch (index) {
    case 0: {
        ColiObject* obj = g_coli_course->objects;

        work->table_index = 0;
        while (obj != object) {
            work->table_index++;
            obj++;
        }
        object->flags |= 0x80000000u;
        break;
    }
    case 1:
        work->dice[work->dice_count] = object;
        work->dice_count++;
        object->flags |= 0x80000000u;
        if (work->dice_count >= BG_CAS_DICE_MAX) {
            GAME_PANIC_AT("bg_cas.c", 754, "DICE OVER!");
        }
        break;
    }
    return 1;
}

/* ================================================================================================
 * Animated texture layers ("tex_anim")
 * ============================================================================================= */

/* The state (lbl_1_bss_84450). */
static TexAnimWork s_tex_anim;

/* port: frame interpolation (presentation only; the game never reads it): the main-loop pass of the last
 * tex_anim_update. The layers' texture matrices moved by scale * vel since the previous game picture only when it ran
 * in the current pass (bg_update skips the background's update with 3 or 4 screens, and nothing runs while paused):
 * tex_anim_mat_callback's texture-scroll tags. Bookkeeping: it must run in every update, also with interpolation
 * off. */
static u32 s_tex_anim_interp_loop = 0xFFFFFFFFu;

/* Mesh ids (GmaMesh byte 0x15) of the kinds (lbl_1_rodata_7590). */
static const u8 s_tex_anim_mesh_ids[TEX_ANIM_NUM] = {'I', 'J', 'K', 'L', 'd'};

/* Texture matrices handed to the enabled layers in order: warps first, then scrolling layers
 * (lbl_1_rodata_759C). */
static const s32 s_tex_anim_tex_mtx[2 * TEX_ANIM_LAYER_NUM] = {
    GX_TEXMTX5, GX_TEXMTX6, GX_TEXMTX4, GX_TEXMTX3, GX_TEXMTX9, GX_TEXMTX8,
};

/* Returns the state (winning.rel's prolog reads its first word). */
/* @orig main_rel 0x000FB870 */
TexAnimWork* tex_anim_get_work(void) { return &s_tex_anim; }

/* Clears every kind and registers the texture objects the layers use (count of them). */
/* @orig main_rel 0x000FB87C */
void tex_anim_init(GXTexObj** texobjs, u8 count) {
    u8 ids[TEX_ANIM_NUM];
    GXTexObj** src;
    GXTexObj** dst;
    s32 i;

    memcpy(ids, s_tex_anim_mesh_ids, sizeof(ids));
    mem_set_fast(s_tex_anim.entries, 0, sizeof(s_tex_anim.entries));
    s_tex_anim.entries[0].mesh_id = ids[0];
    s_tex_anim.entries[1].mesh_id = ids[1];
    s_tex_anim.entries[2].mesh_id = ids[2];
    s_tex_anim.entries[3].mesh_id = ids[3];
    s_tex_anim.entries[4].mesh_id = ids[4];
    s_tex_anim.texobj_count = count;
    src = texobjs;
    dst = s_tex_anim.texobjs;
    for (i = 0; i < s_tex_anim.texobj_count; i++) {
        *dst = *src;
        GXInitTexObjLOD(*dst, GX_LINEAR, GX_LINEAR, 0.0f, 0.0f, 0.0f, GX_FALSE, GX_FALSE, GX_ANISO_1);
        src++;
        dst++;
    }
}

/* Turns kind `kind` on with its default layers. */
/* @orig main_rel 0x000FB96C */
void tex_anim_enable(u8 kind) {
    s_tex_anim.entries[kind].active = 1;
    tex_anim_init_layers(kind);
    tex_anim_assign_slots(kind);
    tex_anim_init_params(kind);
}

/* Turns off texture animation entry `kind` (clears its active flag). */
/* @orig main_rel 0x000FB9C0 */
void tex_anim_disable(u8 kind) { s_tex_anim.entries[kind].active = 0; }

/* Chooses the layers of a kind: kind 0 one scrolling layer and one warp, kinds 1 and 4 warps 0 and 1,
 * kinds 2 and 3 warps 0 and 2. */
/* @orig main_rel 0x000FB9DC */
void tex_anim_init_layers(u8 kind) {
    TexAnimEntry* entry = &s_tex_anim.entries[kind];
    s32 i;

    for (i = 0; i < TEX_ANIM_LAYER_NUM; i++) {
        entry->scroll[i].enabled = 0;
        entry->warp[i].enabled = 0;
    }
    switch (kind) {
    case 0:
        entry->scroll[0].enabled = 1;
        entry->warp[0].enabled = 1;
        break;
    case 1:
        entry->warp[0].enabled = 1;
        entry->warp[1].enabled = 1;
        break;
    case 2:
        entry->warp[0].enabled = 1;
        entry->warp[2].enabled = 1;
        break;
    case 3:
        entry->warp[0].enabled = 1;
        entry->warp[2].enabled = 1;
        break;
    case 4:
        entry->warp[0].enabled = 1;
        entry->warp[1].enabled = 1;
        break;
    }
}

/* Gives the enabled layers of a kind their texture matrices, texture coordinates, texture maps,
 * indirect stages and indirect matrices (relative to what the mesh itself uses). */
/* @orig main_rel 0x000FBA88 */
void tex_anim_assign_slots(u8 kind) {
    TexAnimEntry* entry = &s_tex_anim.entries[kind];
    s32 tex_mtx[2 * TEX_ANIM_LAYER_NUM];
    s8 mtx_count = 0;
    s8 coord = 0;
    s8 map = 0;
    s8 ind_stage = 0;
    s8 ind_mtx = 0;
    s32 i;

    memcpy(tex_mtx, s_tex_anim_tex_mtx, sizeof(tex_mtx));
    for (i = 0; i < TEX_ANIM_LAYER_NUM; i++) {
        TexAnimLayer* layer = &entry->warp[i];

        if (layer->enabled) {
            layer->tex_mtx = tex_mtx[mtx_count++];
            layer->tex_coord = coord++;
            layer->tex_map = map++;
            layer->ind_stage = ind_stage++;
            layer->ind_mtx = ind_mtx++;
        }
    }
    for (i = 0; i < TEX_ANIM_LAYER_NUM; i++) {
        TexAnimLayer* layer = &entry->scroll[i];

        if (layer->enabled) {
            layer->tex_mtx = tex_mtx[mtx_count++];
            layer->tex_coord = coord++;
            layer->tex_map = (s8)(-1 - i);
        }
    }
}

/* Sets the positions, speeds and scales of the layers of a kind. Speeds are per frame (units per
 * second / 60). */
/* @orig main_rel 0x000FBC5C */
void tex_anim_init_params(u8 kind) {
    TexAnimEntry* entry = &s_tex_anim.entries[kind];
    s32 i;

    /* Every layer first: scroll at position 0 with scale 1; warp at position 0 (layer 1: x = 0.5) with no
     * speed; indirect scales s 0.1 and t 0.2; texture object 0. */
    for (i = 0; i < TEX_ANIM_LAYER_NUM; i++) {
        TexAnimLayer* scroll = &entry->scroll[i];
        TexAnimLayer* warp = &entry->warp[i];

        scroll->pos.x = 0.0f;
        scroll->pos.y = 0.0f;
        scroll->pos.z = 0.0f;
        scroll->scale.x = 1.0f;
        scroll->scale.y = 1.0f;
        scroll->scale.z = 1.0f;
        warp->pos.x = (i == 1) ? 0.5f : 0.0f;
        warp->pos.y = 0.0f;
        warp->pos.z = 0.0f;
        warp->vel.x = 0.0f;
        warp->vel.y = 0.0f;
        warp->vel.z = 0.0f;
        entry->ind_scale_s[i] = 0.1f;
        entry->ind_scale_t[i] = 0.2f;
        entry->texobj_index[i] = 0;
    }
    /* Per kind: scroll speeds (kinds 0 and 1 only; kinds 2-4 do not set one) and warp scales (kind 4 also its
     * indirect scales); then every layer's warp speed in x and y is a third of its scroll speed. */
    for (i = 0; i < TEX_ANIM_LAYER_NUM; i++) {
        TexAnimLayer* scroll = &entry->scroll[i];
        TexAnimLayer* warp = &entry->warp[i];

        switch (kind) {
        case 0:
            scroll->vel.x = 0.2f / 60.0f;
            scroll->vel.y = 0.3f / 60.0f;
            warp->scale.x = 0.25f;
            warp->scale.y = 0.25f;
            break;
        case 1:
            scroll->vel.x = 0.1f / 60.0f;
            scroll->vel.y = 0.15f / 60.0f;
            warp->scale.x = 0.3f;
            warp->scale.y = 0.25f;
            break;
        case 2:
            warp->scale.x = 1.0f;
            warp->scale.y = 1.0f;
            break;
        case 3:
            warp->scale.x = 1.0f;
            warp->scale.y = 1.0f;
            break;
        case 4:
            warp->scale.x = 1.0f;
            warp->scale.y = 0.25f;
            entry->ind_scale_s[i] = 0.05f;
            entry->ind_scale_t[i] = 0.03f;
            break;
        }
        warp->vel.x = scroll->vel.x / 3.0f;
        warp->vel.y = scroll->vel.y / 3.0f;
    }
    /* Overrides of layer 0 for kinds 1-3, and of layer 2 for kinds 2 and 3. */
    switch (kind) {
    case 0:
        break;
    case 1:
        entry->ind_scale_s[0] = 0.3f;
        entry->ind_scale_t[0] = 0.3f;
        entry->warp[0].vel.x = 0.005f;
        entry->warp[0].vel.y = 0.005f;
        break;
    case 2:
        entry->warp[0].vel.x = 0.001f;
        entry->warp[0].vel.y = 0.001f;
        entry->ind_scale_s[0] = 0.0f;
        entry->ind_scale_t[0] = 0.3f;
        entry->ind_scale_t[2] = 0.07f;
        break;
    case 3:
        entry->warp[0].vel.x = 0.015f;
        entry->warp[0].vel.y = 0.0f;
        entry->ind_scale_s[0] = 0.1f;
        entry->ind_scale_t[0] = 0.2f;
        entry->warp[2].vel.x = 0.01f;
        entry->warp[2].vel.y = 0.0f;
        entry->warp[2].scale.x = 0.25f;
        entry->warp[2].scale.y = 0.25f;
        entry->ind_scale_s[2] = 0.05f;
        entry->ind_scale_t[2] = 0.05f;
        break;
    case 4:
        break;
    }
}

/* Moves one layer and rebuilds its texture matrix. */
static inline void tex_anim_layer_update(TexAnimLayer* layer) {
    layer->pos.x += layer->vel.x;
    layer->pos.y += layer->vel.y;
    layer->pos.z += layer->vel.z;
    mathutil_mtxA_from_identity();
    mathutil_mtxA_scale(&layer->scale);
    mathutil_mtxA_translate(&layer->pos);
    mathutil_mtxA_to_mtx(layer->mtx);
}

/* Once per frame: moves the layers of the active kinds. */
/* @orig main_rel 0x000FBEA8 */
void tex_anim_update(void) {
    u8 i;

    s_tex_anim_interp_loop = g_main_loop_count; /* port: (above) */
    for (i = 0; i < TEX_ANIM_NUM; i++) {
        TexAnimEntry* entry = &s_tex_anim.entries[i];
        s32 j;

        if (!entry->active) {
            continue;
        }
        for (j = 0; j < TEX_ANIM_LAYER_NUM; j++) {
            if (entry->scroll[j].enabled) {
                tex_anim_layer_update(&entry->scroll[j]);
            }
            if (entry->warp[j].enabled) {
                tex_anim_layer_update(&entry->warp[j]);
            }
        }
    }
}

/* The larger of a and b. */
static inline s32 tex_anim_max(s32 a, s32 b) { return (a > b) ? a : b; }

/* Material callback of the model renderer (installed by background 4 through BackgroundWork.draw_state):
 * adds the layers of the first active kind whose mesh id matches the mesh. Layer i works on TEV stage
 * (the mesh's last stage - i); the resources it takes are counted into args->tev. */
/* @orig main_rel 0x000FBFE4 */
void tex_anim_mat_callback(AvdispMatCallbackArgs* args) {
    AvdispTevState used = args->tev;
    AvdispTevState base = args->tev;
    GmaMesh* mesh = args->mesh;
    u8 i;

    for (i = 0; i < TEX_ANIM_NUM; i++) {
        TexAnimEntry* entry = &s_tex_anim.entries[i];
        s32 j;

        if (!entry->active || mesh->user_tag != entry->mesh_id) {
            continue;
        }
        for (j = 0; j < TEX_ANIM_LAYER_NUM; j++) {
            s32 stage = (s32)base.tev_stage - j - 1;
            TexAnimLayer* warp;
            TexAnimLayer* scroll;

            if (stage < 0) {
                continue;
            }
            if (entry->reset_stage[j]) {
                gxutil_set_tev_direct((GXTevStageID)stage);
                gxutil_set_tev_op((GXTevStageID)stage, GX_PASSCLR);
                gxutil_set_tev_order((GXTevStageID)stage, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR_NULL);
            }
            warp = &entry->warp[j];
            if (warp->enabled) {
                s32 coord = (s32)base.tex_coord + warp->tex_coord;
                s32 map = (s32)base.tex_map + warp->tex_map;
                s32 ind_stage = (s32)base.ind_stage + warp->ind_stage;
                s32 ind_mtx = (s32)base.ind_mtx + warp->ind_mtx;
                s32 tex_mtx = warp->tex_mtx;
                f32 ind[2][3];

                used.tex_coord = (GXTexCoordID)tex_anim_max((s32)used.tex_coord, coord + 1);
                used.tex_mtx = (u32)tex_anim_max((s32)used.tex_mtx, tex_mtx + 3);
                used.tex_map = (GXTexMapID)tex_anim_max((s32)used.tex_map, map + 1);
                used.ind_stage = (GXIndTexStageID)tex_anim_max((s32)used.ind_stage, ind_stage + 1);
                used.ind_mtx = (u32)tex_anim_max((s32)used.ind_mtx, ind_mtx + 1);
                ind[0][0] = entry->ind_scale_s[j];
                ind[0][1] = 0.0f;
                ind[0][2] = 0.0f;
                ind[1][0] = 0.0f;
                ind[1][1] = entry->ind_scale_t[j];
                ind[1][2] = 0.0f;
                /* port: frame interpolation: the warp's change per game frame (matrix = scale * translate(pos)), when
                 * tex_anim_update moved it in this pass (s_tex_anim_interp_loop); only while interpolation is on
                 * (GXPortInterpActive) */
                if (GXPortInterpActive()) {
                    if (s_tex_anim_interp_loop == g_main_loop_count) {
                        GXPortInterpTexScroll((u32)tex_mtx, warp->scale.x * warp->vel.x, warp->scale.y * warp->vel.y);
                    } else {
                        GXPortInterpTexScroll((u32)tex_mtx, 0.0f, 0.0f);
                    }
                }
                GXLoadTexMtxImm(warp->mtx, (u32)tex_mtx, GX_MTX2x4);
                gxutil_set_tex_coord_gen((GXTexCoordID)coord, GX_TG_MTX2x4, GX_TG_TEX0, (u32)tex_mtx, GX_FALSE,
                                         GX_PTIDENTITY);
                gxutil_load_tex_obj(s_tex_anim.texobjs[entry->texobj_index[j]], (GXTexMapID)map);
                gxutil_set_ind_tex_order((GXIndTexStageID)ind_stage, (GXTexCoordID)coord, (GXTexMapID)map);
                gxutil_set_tev_ind_warp((GXTevStageID)stage, (GXIndTexStageID)ind_stage, GX_FALSE, GX_FALSE,
                                        (GXIndTexMtxID)ind_mtx);
                gxutil_set_ind_tex_coord_scale((GXIndTexStageID)ind_stage, GX_ITS_1, GX_ITS_1);
                gxutil_set_ind_tex_mtx((GXIndTexMtxID)ind_mtx, (const f32(*)[3])ind, 0);
            } else {
                gxutil_set_tev_direct((GXTevStageID)stage);
            }
            scroll = &entry->scroll[j];
            if (scroll->enabled) {
                s32 coord = (s32)base.tex_coord + scroll->tex_coord;
                s32 tex_mtx = scroll->tex_mtx;
                s32 map = (s32)base.tex_map + scroll->tex_map;

                used.tex_coord = (GXTexCoordID)tex_anim_max((s32)used.tex_coord, coord + 1);
                used.tex_mtx = (u32)tex_anim_max((s32)used.tex_mtx, tex_mtx + 3);
                used.tex_map = (GXTexMapID)tex_anim_max((s32)used.tex_map, map + 1);
                gxutil_load_tex_obj(s_tex_anim.texobjs[entry->texobj_index[j]], (GXTexMapID)map);
                /* port: (as the warp above) */
                if (GXPortInterpActive()) {
                    if (s_tex_anim_interp_loop == g_main_loop_count) {
                        GXPortInterpTexScroll((u32)tex_mtx, scroll->scale.x * scroll->vel.x,
                                              scroll->scale.y * scroll->vel.y);
                    } else {
                        GXPortInterpTexScroll((u32)tex_mtx, 0.0f, 0.0f);
                    }
                }
                GXLoadTexMtxImm(scroll->mtx, (u32)tex_mtx, GX_MTX2x4);
                gxutil_set_tex_coord_gen((GXTexCoordID)coord, GX_TG_MTX2x4, GX_TG_TEX0, (u32)tex_mtx, GX_FALSE,
                                         GX_PTIDENTITY);
                gxutil_set_tev_order((GXTevStageID)stage, (GXTexCoordID)coord, (GXTexMapID)map, GX_COLOR0A0);
            }
        }
        args->tev = used;
        return;
    }
}

/* Called by main_prolog (main/_prolog.c) when TexAnimWork.prolog_hooks_on is set, which nothing writes (empty). */
/* @orig main_rel 0x000FC40C */
void tex_anim_prolog_first_empty(void) {}

/* An empty function (main_prolog calls it). */
/* @orig main_rel 0x000FC410 */
void tex_anim_prolog_second_empty(void) {}

/* ================================================================================================
 * Emblems of custom machines ("emblem")
 * ============================================================================================= */

/* EmblemProj being drawn: the material function emblem_material_func takes its textures and matrices
 * (lbl_1_data_3EFA8). */
static EmblemProj* s_cur_proj = NULL;
/* Per player: which player's emblems are drawn this frame when a view is drawn for every screen
 * (SEL_CUSTOM_VIEW_FLAG_ONE_PLAYER) (lbl_1_data_3EFB0). */
static u8 s_emblem_frame[4] = {0};

/* .bss 0x850C0-0x8524F (0x850C0-0x850C3 and 0x85244-0x8524F are not used). */
static u8 s_edit_mode;                 /* 0x850C4: emblem_set_edit */
static u8 s_edit_part;                 /* 0x850C5: emblem_set_edit: the part being edited */
static u8 s_emblem_hidden;             /* 0x850C6: emblem_hide / emblem_show */
static CustomMachinePart* s_edit_parts; /* 0x850C8: emblem_set_edit: the parts of the edited machine */
static SelMachineDisp* s_edit_disps;     /* 0x850CC: emblem_set_edit: part models by body part id */
                                       /* 0x850D0: a word emblem_views_init clears; nothing reads it */
static f32 s_emblem_near;             /* 0x850D4: near plane of the projectors */
static f32 s_emblem_far;               /* 0x850D8: far plane of the projectors */
static _Alignas(32) u8 s_depth_ramp_image[16 * 16]; /* 0x850E0: 16x16 GX_TF_I8 (emblem_make_depth_ramp) */
static _Alignas(32) u8 s_edge_image[8 * 4];         /* 0x851E0: 8x4 GX_TF_I8 (emblem_init_textures) */
static u32 s_depth_image_size;         /* 0x85200: GXGetTexBufferSize of a depth image */
static GXTexObj s_edge_texobj;         /* 0x85204: s_edge_image */
static GXTexObj s_depth_ramp_texobj;   /* 0x85224: s_depth_ramp_image */

/* The spare matrix of the mathutil block (MathutilScratch.spare_mtx; g_mtxa + 0x60 on the console). */
static inline MtxPtr emblem_spare_mtx(void) { return (MtxPtr)(void*)mathutil_scratch()->spare_mtx; }

/* Moves matrix A along its own z axis by d (the original updates the translation column of the
 * locked-cache matrix directly with fused multiply-adds). */
static inline void emblem_mtxA_move_z(f32 d) {
    MtxPtr m = mathutil_scratch()->mtxa;

    m[0][3] = fmaf(m[0][2], d, m[0][3]);
    m[1][3] = fmaf(m[1][2], d, m[1][3]);
    m[2][3] = fmaf(m[2][2], d, m[2][3]);
}

/* Model renderer material function setter (main_rel 0x563B8): returns the previous one. */
static inline ModelMaterialFunc emblem_set_material_func(ModelMaterialFunc func) {
    return objput_set_mesh_func(func);
}

/* Sets up the views (count of them) and the shared textures. */
/* @orig main_rel 0x000FC414 */
void emblem_views_init(SelCustomView* views, u8 count) {
    s_emblem_near = 2.0f;
    s_emblem_far = 8.0f;
    mem_set_fast(s_depth_ramp_image, 0, GXGetTexBufferSize(16, 16, GX_TF_I8, GX_FALSE, 0));
    mem_set_fast(s_edge_image, 0, sizeof(s_edge_image));
    s_depth_image_size = GXGetTexBufferSize(EMBLEM_DEPTH_SIZE, EMBLEM_DEPTH_SIZE, GX_TF_I8, GX_FALSE, 0);
    emblem_views_clear(views, count);
    /* port: the original also clears the word at .bss 0x850D0 here; no code of any module reads it, so
     * it is left out. */
    emblem_init_textures();
}

/* Zeroes `count` SelCustomView entries from `views` (nothing when views is NULL). */
/* @orig main_rel 0x000FC4E0 */
void emblem_views_clear(SelCustomView* views, u8 count) {
    if (views != NULL) {
        mem_set_fast(views, 0, count * (u32)sizeof(SelCustomView));
    }
}

/* Builds the depth ramp and the edge texture (8x4: the first two texels of every row white, the rest
 * black): emblem_setup_tev fades the emblem out with it where the surface turns away from the projector. */
/* @orig main_rel 0x000FC51C */
void emblem_init_textures(void) {
    emblem_make_depth_ramp();
    s_edge_image[0] = 0xFF;
    s_edge_image[1] = 0xFF;
    s_edge_image[2] = 0;
    s_edge_image[3] = 0;
    s_edge_image[4] = 0;
    s_edge_image[5] = 0;
    s_edge_image[6] = 0;
    s_edge_image[7] = 0;
    mem_copy_fast(&s_edge_image[8], &s_edge_image[0], 8);
    mem_copy_fast(&s_edge_image[16], &s_edge_image[0], 8);
    mem_copy_fast(&s_edge_image[24], &s_edge_image[0], 8);
    DCFlushRange(s_edge_image, sizeof(s_edge_image));
    GXInitTexObj(&s_edge_texobj, s_edge_image, 8, 4, GX_TF_I8, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GXInitTexObjLOD(&s_edge_texobj, GX_LINEAR, GX_LINEAR, 0.0f, 0.0f, 0.0f, GX_FALSE, GX_FALSE, GX_ANISO_1);
}

/* Builds the 16x16 I8 ramp: texel (x, y) holds 16 * x + y - 10 (at least 0), so a depth value split
 * into s (high nibble) and t (low nibble) looks itself up, lowered by a small bias. The image is
 * written in GX tile order (8x4 texel tiles). */
/* @orig main_rel 0x000FC60C */
void emblem_make_depth_ramp(void) {
    u32 size = GXGetTexBufferSize(16, 16, GX_TF_I8, GX_FALSE, 0);
    u32 i;

    for (i = 0; i < 0x100; i++) {
        u32 x = i >> 4;
        u32 y = i & 0xF;
        u32 offset = (y >> 2) * 64 + (x >> 3) * 32 + (y & 3) * 8 + (x & 7);

        if (i < 10) {
            s_depth_ramp_image[offset] = 0;
        } else {
            s_depth_ramp_image[offset] = (u8)((u8)i - 10);
        }
    }
    GXInitTexObj(&s_depth_ramp_texobj, s_depth_ramp_image, 16, 16, GX_TF_I8, GX_CLAMP, GX_REPEAT, GX_FALSE);
    GXInitTexObjLOD(&s_depth_ramp_texobj, GX_NEAR, GX_NEAR, 0.0f, 0.0f, 0.0f, GX_FALSE, GX_FALSE, GX_ANISO_1);
    DCFlushRange(s_depth_ramp_image, size);
}

/* Renders the depth image of a slot: the view's depth hook draws the emblem's part from the projector
 * into the frame buffer, which is copied into proj->depth_image. Also builds the projection matrices
 * the material function uses, and restores the viewport, scissor and projection. */
/* @orig main_rel 0x000FC760 */
void emblem_render_depth(SelCustomView* view, EmblemProj* proj) {
    f32 viewport[6];
    u32 sc_left;
    u32 sc_top;
    u32 sc_wd;
    u32 sc_ht;
    f32 projection[7];
    Mtx light;
    Mtx depth;
    Mtx44 frustum;
    f32 near_z;
    f32 far_z;
    f32 range;
    GXColor clear = {0, 0, 0, 0};

    GXGetViewportv(viewport);
    GXGetScissor(&sc_left, &sc_top, &sc_wd, &sc_ht);
    GXGetProjectionv(projection);
    C_MTXLightFrustum(light, -proj->half_height, proj->half_height, -proj->half_width, proj->half_width,
                      s_emblem_near, 0.5f, 0.5f, 0.5f, 0.5f);
    near_z = s_emblem_near;
    far_z = s_emblem_far;
    range = far_z - near_z;
    PSMTXScale(depth, 0.0f, 0.0f, 0.0f);
    depth[0][2] = far_z / range;
    depth[0][3] = far_z * near_z / range;
    depth[1][2] = depth[0][2] * 16.0f;
    depth[1][3] = depth[0][3] * 16.0f;
    depth[2][2] = 1.0f;
    mathutil_mtx_mult(light, proj->view_mtx, proj->tex_mtx);
    mathutil_mtx_mult(depth, proj->view_mtx, proj->depth_mtx);
    C_MTXFrustum(frustum, proj->half_height, -proj->half_height, -proj->half_width, proj->half_width,
                 s_emblem_near, s_emblem_far);
    gxutil_set_projection(frustum, GX_PERSPECTIVE);
    GXSetViewport(0.0f, 0.0f, 128.0f, 128.0f, 0.0f, 1.0f);
    gxutil_set_scissor(0, 0, EMBLEM_DEPTH_SIZE, EMBLEM_DEPTH_SIZE);
    gxutil_set_tex_copy_src(0, 0, EMBLEM_DEPTH_SIZE, EMBLEM_DEPTH_SIZE);
    gxutil_set_tex_copy_dst(EMBLEM_DEPTH_SIZE, EMBLEM_DEPTH_SIZE, GX_TF_Z8, GX_FALSE);
    gxutil_set_copy_clear(clear, 0xFFFFFF);
    GXCopyTex(proj->depth_image, GX_TRUE); /* clears the frame buffer */
    screen_apply_clear_color();
    mathutil_mtxA_from_mtx(proj->view_mtx);
    view->draw_depth(view, proj);
    DCInvalidateRange(proj->depth_image, s_depth_image_size);
    GXCopyTex(proj->depth_image, GX_TRUE);
    GXInitTexObj(&proj->depth_texobj, proj->depth_image, EMBLEM_DEPTH_SIZE, EMBLEM_DEPTH_SIZE, GX_TF_I8, GX_CLAMP,
                 GX_CLAMP, GX_FALSE);
    GXInitTexObjLOD(&proj->depth_texobj, GX_LINEAR, GX_LINEAR, 0.0f, 0.0f, 0.0f, GX_FALSE, GX_FALSE, GX_ANISO_1);
    GXInvalidateTexAll();
    GXSetViewport(viewport[0], viewport[1], viewport[2], viewport[3], viewport[4], viewport[5]);
    gxutil_set_scissor(sc_left, sc_top, sc_wd, sc_ht);
    gxutil_set_projectionv(projection);
}

/* The TEV set-up of a machine drawn with its emblem (s_cur_proj):
 * stage 0: alpha = depth ramp at the pixel's depth (texture coordinate 0, depth_mtx);
 * stage 1: alpha = depth image > that ? 255 : 0 (nearest surface test);
 * stage 2: colour = emblem texel, alpha *= emblem alpha * 2 (texture coordinate 1, tex_mtx);
 * stage 3: alpha *= edge texture at the surface normal (texture coordinate 3, fade_scale / fade_offset). */
/* @orig main_rel 0x000FCA10 */
void emblem_setup_tev(void) {
    GXColor white = {0xFF, 0xFF, 0xFF, 0xFF};
    Vec zero = {0.0f, 0.0f, 0.0f};
    CustomEmblem* emblem;
    u16 i;

    gxutil_set_tev_kcolor(GX_KCOLOR0, white);
    for (i = 0; i < 4; i++) {
        gxutil_set_tev_kcolor_sel((GXTevStageID)i, GX_TEV_KCSEL_K0);
        gxutil_set_tev_kalpha_sel((GXTevStageID)i, GX_TEV_KASEL_K0_A);
    }
    gxutil_load_tex_obj(&s_depth_ramp_texobj, GX_TEXMAP0);
    gxutil_load_tex_obj(&s_cur_proj->depth_texobj, GX_TEXMAP1);
    gxutil_load_tex_obj(&s_cur_proj->emblem_texobj, GX_TEXMAP2);
    gxutil_load_tex_obj(&s_edge_texobj, GX_TEXMAP3);
    GXLoadTexMtxImm(s_cur_proj->depth_mtx, GX_TEXMTX0, GX_MTX3x4);
    GXLoadTexMtxImm(s_cur_proj->tex_mtx, GX_TEXMTX1, GX_MTX3x4);

    /* texture matrix 2: the normals in the projector's space, negated */
    mathutil_mtxA_push();
    mathutil_mtxA_from_mtx(s_cur_proj->view_mtx);
    mathutil_mtxA_scale_s(-1.0f);
    mathutil_scratch()->mtxa[0][3] = zero.x;
    mathutil_scratch()->mtxa[1][3] = zero.y;
    mathutil_scratch()->mtxa[2][3] = zero.z;
    GXLoadTexMtxImm(g_mtxa, GX_TEXMTX2, GX_MTX3x4);

    /* post-transform matrix 2: s = z * fade_scale + fade_offset, t = 0 */
    mathutil_mtxA_from_identity();
    g_mtxa[0][0] = 0.0f;
    emblem = s_cur_proj->emblem;
    if (emblem->fade_scale < 0.5f || emblem->fade_scale >= 1.0f) {
        emblem->fade_scale = 0.5f;
    }
    emblem = s_cur_proj->emblem;
    if (emblem->fade_offset <= 0.0f || emblem->fade_offset > 0.5f) {
        emblem->fade_offset = 0.5f;
    }
    g_mtxa[0][2] = s_cur_proj->emblem->fade_scale;
    g_mtxa[0][3] = s_cur_proj->emblem->fade_offset;
    g_mtxa[1][1] = 0.0f;
    g_mtxa[2][2] = 0.0f;
    g_mtxa[2][3] = 1.0f;
    GXLoadTexMtxImm(g_mtxa, GX_PTTEXMTX2, GX_MTX3x4);
    mathutil_mtxA_pop();

    gxutil_set_num_tex_gens(4);
    gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX3x4, GX_TG_POS, GX_TEXMTX0, GX_FALSE, GX_PTIDENTITY);
    gxutil_set_tex_coord_gen(GX_TEXCOORD1, GX_TG_MTX3x4, GX_TG_POS, GX_TEXMTX1, GX_FALSE, GX_PTIDENTITY);
    gxutil_set_tex_coord_gen(GX_TEXCOORD2, GX_TG_MTX3x4, GX_TG_POS, GX_TEXMTX1, GX_FALSE, GX_PTIDENTITY);
    gxutil_set_num_tev_stages(4);
    gxutil_set_num_ind_stages(0);

    gxutil_set_tev_direct(GX_TEVSTAGE0);
    gxutil_set_tev_swap_mode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
    gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO);
    gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_TEXA);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);

    gxutil_set_tev_direct(GX_TEVSTAGE1);
    gxutil_set_tev_swap_mode(GX_TEVSTAGE1, GX_TEV_SWAP0, GX_TEV_SWAP0);
    gxutil_set_tev_order(GX_TEVSTAGE1, GX_TEXCOORD1, GX_TEXMAP1, GX_COLOR_NULL);
    gxutil_set_tev_color_in(GX_TEVSTAGE1, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO);
    gxutil_set_tev_color_op(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE1, GX_CA_TEXA, GX_CA_APREV, GX_CA_KONST, GX_CA_ZERO);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE1, GX_TEV_COMP_A8_GT, GX_TB_ZERO, GX_CS_SCALE_1, GX_FALSE, GX_TEVPREV);

    gxutil_set_tev_direct(GX_TEVSTAGE2);
    gxutil_set_tev_swap_mode(GX_TEVSTAGE2, GX_TEV_SWAP0, GX_TEV_SWAP0);
    gxutil_set_tev_order(GX_TEVSTAGE2, GX_TEXCOORD2, GX_TEXMAP2, GX_COLOR0A0);
    gxutil_set_tev_color_in(GX_TEVSTAGE2, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_TEXC);
    gxutil_set_tev_color_op(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE2, GX_CA_ZERO, GX_CA_APREV, GX_CA_TEXA, GX_CA_ZERO);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_TRUE, GX_TEVPREV);

    gxutil_set_tev_direct(GX_TEVSTAGE3);
    gxutil_set_tev_swap_mode(GX_TEVSTAGE3, GX_TEV_SWAP0, GX_TEV_SWAP0);
    gxutil_set_tex_coord_gen(GX_TEXCOORD3, GX_TG_MTX3x4, GX_TG_NRM, GX_TEXMTX2, GX_TRUE, GX_PTTEXMTX2);
    gxutil_set_tev_order(GX_TEVSTAGE3, GX_TEXCOORD3, GX_TEXMAP3, GX_COLOR0A0);
    gxutil_set_tev_color_in(GX_TEVSTAGE3, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_CPREV);
    gxutil_set_tev_color_op(GX_TEVSTAGE3, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE3, GX_CA_ZERO, GX_CA_TEXA, GX_CA_APREV, GX_CA_ZERO);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE3, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
}

/* Model renderer material function (ModelMaterialFunc) of the emblem passes: every mesh is drawn with
 * emblem_setup_tev. */
/* @orig main_rel 0x000FCF50 */
u8 emblem_material_func(void* draw_info) {
    (void)draw_info;
    emblem_setup_tev();
    return 1;
}

/* Zeroes s_emblem_frame: every player's emblem draw turn starts again from player 0. */
/* @orig main_rel 0x000FCF74 */
void emblem_reset_frames(void) { mem_set_fast(s_emblem_frame, 0, sizeof(s_emblem_frame)); }

/* Draws the emblems of a view: the view's draw hook (draw_part) draws the machine once per used slot
 * with s_cur_proj set. With SEL_CUSTOM_VIEW_FLAG_ONE_PLAYER only one player's emblems are drawn per
 * frame (in turn), unless the camera shows a single player. */
/* @orig main_rel 0x000FCFA4 */
void emblem_draw_view(SelCustomView* view) {
    Car* port_car;
    u8 visible;
    s32 i;

    if (view == NULL) {
        return;
    }
    if (view->skip_draw != NULL && view->skip_draw() != 0) {
        return;
    }
    if (s_emblem_hidden) {
        return;
    }
    if (view->flags & SEL_CUSTOM_VIEW_FLAG_ONE_PLAYER) {
        SelMachineModel* model = view->model;
        s16 status = (s16)camera_get_current_view_kind();
        u8 state = (u8)camera_get_mode();
        u8 players = game_get_player_count();

        if (model == NULL) {
            visible = 0;
        } else {
            u8 frame = s_emblem_frame[model->player];

            if (status == 2 && state == 6) {
                visible = (camera_get_live_view_target() == model->player) ? 1 : 0;
            } else if (status == 2) {
                visible = 1;
            } else {
                s_emblem_frame[model->player]++;
                if (s_emblem_frame[model->player] >= players) {
                    s_emblem_frame[model->player] = 0;
                }
                visible = (frame == model->player) ? 1 : 0;
            }
        }
    } else if (view->flags & SEL_CUSTOM_VIEW_FLAG_HIDDEN) {
        visible = 0;
    } else {
        visible = 1;
    }
    if (!visible) {
        return;
    }
    if (view->is_ready != NULL && view->is_ready(view) == 0) {
        return;
    }
    gxutil_nop();
    gxutil_set_vtx_desc_direct((1 << GX_VA_POS) | (1 << GX_VA_TEX0));
    {
        GXColor white = {0xFF, 0xFF, 0xFF, 0xFF};

        gxutil_set_num_chans(1);
        gxutil_set_chan_ctrl(GX_COLOR0A0, GX_FALSE, GX_SRC_REG, GX_SRC_REG, GX_LIGHT_NULL, GX_DF_CLAMP, GX_AF_NONE);
        GXSetTevColor(GX_TEVPREV, white);
    }
    gxutil_set_z_mode(GX_TRUE, GX_ALWAYS, GX_FALSE);
    gxutil_enable_fog(0);
    gxutil_set_cull_mode(GX_CULL_BACK);
    /* port: the frame interpolation's tag (docs/FRAMERATE.md; nothing changes in the game): a race machine's emblems move
     * with it as car_disp_event's draws */
    port_car = view->model != NULL ? view->model->car : NULL;
    if (port_car != NULL && port_car->index >= 0) {
        GXPortInterpObject(0x10000u + (u32)port_car->index, port_car->body_mtx);
    }
    for (i = 0; (s16)i < view->proj_num; i++) {
        EmblemProj* proj = &view->projs[i];

        if (proj->emblem != NULL) {
            s_cur_proj = proj;
            view->draw_part(view, proj);
        }
    }
    GXPortInterpObjectEnd(); /* port: (above) */
}

/* SelCustomView.draw_part of the customize module: draws the emblem's part without the part's own
 * offset (car_emblem_draw_part_in_place). */
/* @orig main_rel 0x000FD1D4 */
void emblem_draw_part_no_offset(SelCustomView* view, EmblemProj* proj) {
    SelMachineModel* model = view->model;
    Mtx saved;

    mathutil_mtxA_to_mtx(saved);
    if (proj->emblem != NULL && (proj->emblem->flags & CUSTOM_EMBLEM_FLAG_USED)) {
        ModelMaterialFunc prev = emblem_set_material_func(emblem_material_func);

        if (proj->emblem->part == 0) {
            car_emblem_draw_body(model, 1.0f);
        } else {
            car_emblem_draw_part_in_place(model, proj->emblem->part, 1.0f);
        }
        mathutil_mtxA_from_mtx(saved);
        emblem_set_material_func(prev);
    }
}

/* SelCustomView.draw_part (selection screens, customize, memory card screens): draws the emblem's part
 * (moved by its offset, car_emblem_draw_part_offset). */
/* @orig main_rel 0x000FD27C */
void emblem_draw_part(SelCustomView* view, EmblemProj* proj) {
    SelMachineModel* model = view->model;
    Mtx saved;

    mathutil_mtxA_to_mtx(saved);
    if (proj->emblem != NULL && (proj->emblem->flags & CUSTOM_EMBLEM_FLAG_USED)) {
        ModelMaterialFunc prev = emblem_set_material_func(emblem_material_func);

        if (proj->emblem->part == 0) {
            car_emblem_draw_body(model, 1.0f);
        } else {
            car_emblem_draw_part_offset(model, proj->emblem->part, 1.0f);
        }
        mathutil_mtxA_from_mtx(saved);
        emblem_set_material_func(prev);
    }
}

static void emblem_draw_quad(CustomEmblem* emblem, f32 scale);

/* SelCustomView.is_ready of the selection screens: the machine's models are ready. */
/* @orig main_rel 0x000FD324 */
s32 emblem_view_is_ready(SelCustomView* view) {
    SelMachineModel* model;

    if (view == NULL) {
        return 0;
    }
    model = view->model;
    if (model == NULL) {
        return 0;
    }
    if ((model->flags & SEL_MACHINE_MODEL_FLAG_PARTS) && model->custom == NULL) {
        return 0;
    }
    if (model->emblem_set == NULL) {
        return 0;
    }
    return 1;
}

/* Draws an emblem image as a quad of its size (times scale) in front of the camera (customize module). */
/* @orig main_rel 0x000FD388 */
void emblem_draw_preview(CustomEmblem* emblem, f32 scale) { emblem_draw_quad(emblem, scale); }

/* The quad of emblem_draw_preview, textured through the projector's light frustum. */
/* @orig main_rel 0x000FD3A8 */
static void emblem_draw_quad(CustomEmblem* emblem, f32 scale) {
    f32 right = emblem->half_width * scale;
    f32 left = -emblem->half_width * scale;
    f32 bottom = -emblem->half_height * scale;
    f32 top = emblem->half_height * scale;
    f32 depth;
    f32 s;
    Mtx inverse;
    Mtx shifted;
    Mtx light;

    gxutil_load_mtxa();
    mathutil_mtxA_to_mtx(emblem_spare_mtx());
    mathutil_mtxA_invert();
    mathutil_mtxA_to_mtx(inverse);
    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_mult_right(inverse);
    gxutil_load_mtxa();
    avline_set_blend_mode(GX_BM_BLEND, GX_BL_ONE, GX_BL_ONE, GX_LO_CLEAR);
    depth = s_emblem_near + 0.0f * (s_emblem_far - s_emblem_near);
    mathutil_mtxA_from_mtx(inverse);
    emblem_mtxA_move_z(-depth);
    mathutil_mtxA_to_mtx(shifted);
    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_mult_right(shifted);
    gxutil_load_mtxa();
    C_MTXLightFrustum(light, bottom, top, left, right, s_emblem_near, 0.5f, 0.5f, 0.5f, 0.5f);
    mathutil_mtxA_from_mtx(light);
    mathutil_mtxA_mult_right(emblem_spare_mtx());
    emblem_mtxA_move_z(5.0f - depth);
    /* port: like the original this initialises the emblem texture object of s_cur_proj (the slot drawn
     * last); it must have been set by emblem_draw_view before. */
    GXInitTexObj(&s_cur_proj->emblem_texobj, emblem->image, EMBLEM_IMAGE_SIZE, EMBLEM_IMAGE_SIZE, GX_TF_RGB5A3,
                 GX_CLAMP, GX_CLAMP, GX_FALSE);
    GXInitTexObjLOD(&s_cur_proj->emblem_texobj, GX_LINEAR, GX_LINEAR, 0.0f, 0.0f, 0.0f, GX_FALSE, GX_FALSE,
                    GX_ANISO_1);
    gxutil_nop();
    gxutil_set_vtx_desc_direct((1 << GX_VA_POS) | (1 << GX_VA_TEX0));
    {
        GXColor grey = {0x80, 0x80, 0x80, 0x80};

        gxutil_set_num_chans(1);
        gxutil_set_chan_ctrl(GX_COLOR0A0, GX_FALSE, GX_SRC_REG, GX_SRC_REG, GX_LIGHT_NULL, GX_DF_CLAMP, GX_AF_NONE);
        GXSetTevColor(GX_TEVREG0, grey);
    }
    gxutil_set_z_mode(GX_TRUE, GX_ALWAYS, GX_FALSE);
    gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
    gxutil_enable_fog(0);
    gxutil_set_cull_mode(GX_CULL_BACK);
    gxutil_load_tex_obj(&s_cur_proj->emblem_texobj, GX_TEXMAP0);
    GXLoadTexMtxImm(g_mtxa, GX_TEXMTX0, GX_MTX3x4);
    gxutil_set_num_tex_gens(1);
    gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX3x4, GX_TG_POS, GX_TEXMTX0, GX_FALSE, GX_PTIDENTITY);
    gxutil_set_num_tev_stages(1);
    gxutil_set_num_ind_stages(0);
    gxutil_set_tev_direct(GX_TEVSTAGE0);
    gxutil_set_tev_swap_mode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_C0, GX_CC_TEXC, GX_CC_A0, GX_CC_ZERO);
    gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_TEXA, GX_CA_A0, GX_CA_ZERO);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    s = (s_emblem_near + depth * (s_emblem_far - s_emblem_near)) / s_emblem_near;
    GXBegin(GX_QUADS, GX_VTXFMT0, 4);
    GXPosition3f32(s * left, s * bottom, 0.0f);
    GXTexCoord2f32(0.0f, 0.0f);
    GXPosition3f32(s * left, s * top, 0.0f);
    GXTexCoord2f32(0.0f, 1.0f);
    GXPosition3f32(s * right, s * top, 0.0f);
    GXTexCoord2f32(1.0f, 1.0f);
    GXPosition3f32(s * right, s * bottom, 0.0f);
    GXTexCoord2f32(1.0f, 0.0f);
}

/* Sets up the emblem slots of a view from a custom machine's emblems and renders their depth images.
 * Returns 0 when the machine's models are not loaded yet. */
/* @orig main_rel 0x000FD844 */
s32 emblem_view_setup(CustomMachine* custom, SelCustomView* view) {
    SelMachineModel* model;
    u8 i;

    /* port: the original reads view->model before testing view (harmless on the console). */
    if (custom == NULL) {
        return 0;
    }
    if (view == NULL) {
        return 0;
    }
    model = view->model;
    if (model == NULL) {
        return 0;
    }
    if (model->flags & SEL_MACHINE_MODEL_FLAG_PARTS) {
        for (i = 0; i < 3; i++) {
            SelMachineDisp* disp = model->custom;

            if (disp == NULL) {
                return 0;
            }
            if (disp->records[i].models[model->model_slot] == NULL) {
                return 0;
            }
        }
    } else if (model->gmas[model->model_slot].gma == NULL) {
        return 0;
    }
    for (i = 0; i < view->proj_num; i++) {
        CustomEmblem* emblem = &custom->emblems[i];
        EmblemProj* proj = &view->projs[i];
        Vec up = {0.0f, 1.0f, 0.0f};
        Vec eye;
        Vec at;

        if (!(emblem->flags & CUSTOM_EMBLEM_FLAG_USED)) {
            proj->emblem = NULL;
            continue;
        }
        proj->model = view->model;
        eye = emblem->eye;
        at = emblem->at;
        s_emblem_near = 2.0f;
        s_emblem_far = 8.0f;
        proj->emblem = emblem;
        proj->part = &custom->parts[emblem->part];
        proj->half_width = proj->emblem->half_width;
        proj->half_height = proj->emblem->half_height;
        mathutil_mtxA_from_lookat_up(&eye, &up, &at);
        mathutil_mtxA_rotate_x(proj->emblem->rot_x);
        mathutil_mtxA_rotate_y(proj->emblem->rot_y);
        mathutil_mtxA_to_mtx(proj->view_mtx);
        GXInitTexObj(&proj->emblem_texobj, proj->emblem->image, EMBLEM_IMAGE_SIZE, EMBLEM_IMAGE_SIZE, GX_TF_RGB5A3,
                     GX_CLAMP, GX_CLAMP, GX_FALSE);
        GXInitTexObjLOD(&proj->emblem_texobj, GX_LINEAR, GX_LINEAR, 0.0f, 0.0f, 0.0f, GX_FALSE, GX_FALSE,
                        GX_ANISO_1);
    }
    for (i = 0; i < view->proj_num; i++) {
        EmblemProj* proj;
        CustomEmblem* emblem;

        if (view->draw_depth == NULL) {
            break;
        }
        proj = &view->projs[i];
        emblem = proj->emblem;
        if (emblem != NULL && (emblem->flags & CUSTOM_EMBLEM_FLAG_USED)) {
            if (emblem->half_width == 0.0f || emblem->half_height == 0.0f) {
                emblem->flags &= ~CUSTOM_EMBLEM_FLAG_USED;
            } else {
                emblem_render_depth(view, proj);
            }
        }
    }
    return 1;
}

/* SelCustomView.is_ready of the racers (car.c): emblems are drawn for the players' machines once their
 * models are ready, unless the machine is hidden. */
/* @orig main_rel 0x000FDB40 */
s32 emblem_view_is_ready_race(SelCustomView* view) {
    SelMachineModel* model;

    if (view == NULL) {
        return 0;
    }
    model = view->model;
    if (model == NULL) {
        return 0;
    }
    if (model->player >= 4) {
        return 0;
    }
    if (model->emblem_set == NULL) {
        return 0;
    }
    if (model->model_slot == 5) {
        return 0;
    }
    if ((model->flags & SEL_MACHINE_MODEL_FLAG_PARTS) && model->custom == NULL) {
        return 0;
    }
    if (model->flags & SEL_MACHINE_MODEL_FLAG_WRECK) {
        return 0;
    }
    if (model->car != NULL && (model->car->flags2 & CAR_FLAG2_FALLEN)) {
        return 0;
    }
    return 1;
}

/* SelCustomView.draw_depth: draws the emblem's part (into the depth image of emblem_render_depth). */
/* @orig main_rel 0x000FDC00 */
void emblem_draw_depth_model(SelCustomView* view, EmblemProj* proj) {
    SelMachineModel* model;
    s8 color;

    if (view == NULL) {
        return;
    }
    model = view->model;
    color = (s8)model->model_slot;
    if (model->flags & SEL_MACHINE_MODEL_FLAG_PARTS) {
        Vec* pos_b = NULL;
        Vec* pos_a = NULL;
        Vec offset = {0.0f, 0.0f, 0.0f};
        SelMachineDisp* disp = model->custom;

        switch (proj->emblem->part) {
        case 0:
            sel_machine_disp_draw_body(disp, &pos_a, &pos_b, color, 1.0f);
            break;
        case 1:
            sel_machine_disp_draw_cockpit(disp, &offset, color, 1.0f);
            break;
        case 2:
            sel_machine_disp_draw_booster(disp, &offset, color, 1.0f);
            break;
        }
    } else {
        s16 part = proj->emblem->part;

        if (part == 0) {
            car_model_draw_body(model, color, 1.0f);
        } else if (model->machine == 4) {
            objput_draw_model_sorted(model->gmas[color].part_models[part]);
        } else if (model->machine == 40) {
            if (color == 0) {
                objput_draw_model_sorted(model->gmas[color].part_models[part + 2]);
            } else {
                objput_draw_model_sorted(model->gmas[color].part_models[part]);
            }
        }
    }
}

/* SelCustomView.draw_part of the racers (car.c, memory card screens): draws the emblem's part with the
 * machine's opacity (main_rel 0x843BC); nothing while the machine is 70% transparent or more. */
/* @orig main_rel 0x000FDD7C */
void emblem_draw_racer(SelCustomView* view, EmblemProj* proj) {
    SelMachineModel* model = view->model;
    s16 saved = model->model_slot;
    s16 part;
    f32 alpha;
    ModelMaterialFunc prev;

    if (saved == 3) {
        model->model_slot = 2;
    }
    if (proj->emblem == NULL) {
        return;
    }
    part = proj->emblem->part;
    if (model->car == NULL) {
        alpha = 0.5f;
    } else {
        alpha = car_model_get_alpha(model);
        proj->alpha = alpha;
        if (alpha <= 0.7f) {
            return;
        }
    }
    prev = emblem_set_material_func(emblem_material_func);
    objput_set_dst_alpha(TRUE, 0xFF);
    if (model->car != NULL) {
        mathutil_mtxA_from_mtxB_mult_mtx(model->car->body_mtx);
    } else {
        mathutil_mtxA_from_mtxB();
    }
    if (part == 0) {
        car_emblem_draw_body(model, alpha);
    } else if (model->flags & SEL_MACHINE_MODEL_FLAG_PARTS) {
        car_emblem_draw_part_offset(model, part, alpha);
    } else {
        car_emblem_draw_part_posed(model, part, alpha);
    }
    objput_set_dst_alpha(FALSE, 0);
    emblem_set_material_func(prev);
    model->model_slot = saved;
}

/* Draws the emblem's part with the emblem material (half transparent without a racer); `offset` selects
 * the drawing of a parts machine's part with its offset (car_emblem_draw_part_offset) or without
 * (car_emblem_draw_part_in_place). Like the original, model_slot stays 2 when there is no emblem. */
static inline void emblem_draw_model_pass(SelCustomView* view, EmblemProj* proj, BOOL offset) {
    SelMachineModel* model = view->model;
    s16 saved = model->model_slot;

    if (saved == 3) {
        model->model_slot = 2;
    }
    if (proj->emblem != NULL) {
        s16 part = proj->emblem->part;
        f32 alpha = (model->car == NULL) ? 0.5f : 1.0f;
        ModelMaterialFunc prev = emblem_set_material_func(emblem_material_func);

        objput_set_dst_alpha(TRUE, 0xFF);
        if (part == 0) {
            car_emblem_draw_body(model, alpha);
        } else if (model->flags & SEL_MACHINE_MODEL_FLAG_PARTS) {
            if (offset) {
                car_emblem_draw_part_offset(model, part, alpha);
            } else {
                car_emblem_draw_part_in_place(model, part, alpha);
            }
        } else {
            car_emblem_draw_part_posed(model, part, alpha);
        }
        objput_set_dst_alpha(FALSE, 0);
        emblem_set_material_func(prev);
        model->model_slot = saved;
    }
}

/* SelCustomView.draw_part (interview, customize): draws the emblem's part, keeping matrix A. */
/* @orig main_rel 0x000FDEC8 */
void emblem_draw_model(SelCustomView* view, EmblemProj* proj) {
    Mtx saved;

    mathutil_mtxA_to_mtx(saved);
    emblem_draw_model_pass(view, proj, TRUE);
    mathutil_mtxA_from_mtx(saved);
    gxutil_load_mtxa();
}

/* Hides the emblems: emblem_draw_view draws nothing until emblem_show. */
/* @orig main_rel 0x000FDFF4 */
void emblem_hide(void) { s_emblem_hidden = 1; }

/* Lets emblem_draw_view draw the emblems again (undoes emblem_hide). */
/* @orig main_rel 0x000FE004 */
void emblem_show(void) { s_emblem_hidden = 0; }

/* emblem_draw_edit: the machine is the edited one: draw as usual (keeping matrix A). */
static inline void emblem_draw_edit_same(SelCustomView* view, EmblemProj* proj) {
    Mtx saved;

    mathutil_mtxA_to_mtx(saved);
    gxutil_load_mtxa();
    emblem_draw_model(view, proj);
    mathutil_mtxA_from_mtx(saved);
}

/* emblem_draw_edit: move to the edited part's place on the edited machine (main_rel 0x14DD68 /
 * 0x14DDF4 return the offsets of parts 1 / 2) and draw the part without its own offset. */
static inline void emblem_draw_edit_moved(SelCustomView* view, EmblemProj* proj) {
    Mtx saved;
    Vec* offset = NULL;

    mathutil_mtxA_to_mtx(saved);
    if (proj->emblem->part != 0) {
        if (proj->emblem->part == 1) {
            offset = sel_machine_disp_get_cockpit_pos(&s_edit_disps[s_edit_parts[0].part_id]);
        } else if (proj->emblem->part == 2) {
            offset = sel_machine_disp_get_booster_pos(&s_edit_disps[s_edit_parts[0].part_id]);
        }
        mathutil_mtxA_translate(offset);
    }
    gxutil_load_mtxa();
    emblem_draw_model_pass(view, proj, FALSE);
    mathutil_mtxA_from_mtx(saved);
}

/* SelCustomView.draw_part of the customize module's emblem editor: draws the emblem only on the part
 * being edited (emblem_set_edit), placed on the edited machine. */
/* @orig main_rel 0x000FE014 */
void emblem_draw_edit(SelCustomView* view, EmblemProj* proj) {
    SelMachineModel* model = view->model;
    SelMachineDisp* disp;
    CustomMachinePart* parts;
    s16 part;

    if (model == NULL) {
        return;
    }
    if (model->emblem_set == NULL) {
        return;
    }
    disp = model->custom;
    if (disp == NULL) {
        return;
    }
    if (s_edit_disps == NULL) {
        return;
    }
    parts = s_edit_parts;
    if (parts == NULL) {
        return;
    }
    if (disp->records[0].part_id == parts[0].part_id && disp->records[1].part_id == parts[1].part_id &&
        disp->records[2].part_id == parts[2].part_id && s_edit_mode == 0) {
        if (s_edit_part != proj->emblem->part) {
            return;
        }
        emblem_draw_edit_same(view, proj);
        return;
    }
    if (s_edit_mode != 0) {
        part = proj->emblem->part;
        if (disp->records[part].part_id != parts[part].part_id) {
            return;
        }
        emblem_draw_edit_moved(view, proj);
        return;
    }
    part = proj->emblem->part;
    if (s_edit_part != part) {
        return;
    }
    if (disp->records[part].part_id != parts[part].part_id) {
        return;
    }
    if (disp->records[0].part_id != parts[0].part_id) {
        emblem_draw_edit_moved(view, proj);
    } else {
        emblem_draw_edit_same(view, proj);
    }
}

/* Selects the part edited by the customize module's emblem editor: the edited machine's parts and the
 * part models (by body part id) emblem_draw_edit places the emblem with. */
/* @orig main_rel 0x000FE5C4 */
void emblem_set_edit(u8 part, SelMachineDisp* disps, CustomMachinePart* parts, u8 mode) {
    s_edit_mode = mode;
    s_edit_part = part;
    s_edit_parts = parts;
    s_edit_disps = disps;
}

/* ================================================================================================
 * Background 14 (models bg/bg_met: Outer Space)
 * ============================================================================================= */

static void bg_met_meteor_reset(BgMetMeteor* meteor, s32 kind);
static void bg_met_meteors_init(BgMetWork* work);
static void bg_met_meteors_update(BgMetWork* work);
static void bg_met_meteors_draw(BgMetWork* work);
static void bg_met_sparks_init(BgMetMeteor* meteor);
static void bg_met_sparks_update(BgMetMeteor* meteor);
static void bg_met_sparks_draw(BgMetMeteor* meteor);
static void bg_met_dust_init(BgMetWork* work);
static void bg_met_dust_update(BgMetWork* work);
static void bg_met_dust_draw(BgMetWork* work);
static void bg_met_set_particle_tev(s32 tex_color, s32 tex_alpha);

/* A random number 0..1 of effect.c's generator (effect_rand returns 0..32767). */
static inline f32 bg_met_randf(void) { return (f32)effect_rand() / 32767.0f; }

/* The view matrix of the previous view: the start of main.rel's locked-cache work area (g_lc_work + 0,
 * written by camera.c). */
static inline MtxPtr bg_met_prev_view_mtx(void) { return *(Mtx*)g_lc_work; }

/* BgFuncs.load (nothing to do). */
/* @orig main_rel 0x000FE5E0 */
void bg_met_load(void) {}

/* BgFuncs.init */
/* @orig main_rel 0x000FE5E4 */
void bg_met_init(void) {
    BgMetWork* work = g_bg_work.work;

    bg_init_objects();
    bg_met_dust_init(work);
    bg_met_meteors_init(work);
    work->timer = 0;
    work->density = 0.0f;
}

/* BgFuncs.pre_update (nothing to do). */
/* @orig main_rel 0x000FE640 */
void bg_met_pre_update(void) {}

/* BgFuncs.update: also turns the clear colour from black to (110, 60, 15) between 20 seconds and
 * 2 minutes 10 seconds after the start. */
/* @orig main_rel 0x000FE644 */
void bg_met_update(void) {
    BgMetWork* work = g_bg_work.work;
    f32 t = 0.0f;
    GXColor color = {0, 0, 0, 0};

    bg_objects_animate_all();
    if (work->dust_on != 0) {
        bg_met_dust_update(work);
    }
    bg_met_meteors_update(work);
    if (work->timer < 7800) {
        work->timer++;
    }
    if (work->timer > 1200) {
        t = (f32)(s16)(work->timer - 1200) / 6600.0f;
        if (t < 0.0f) {
            t = 0.0f;
        } else if (t > 1.0f) {
            t = 1.0f;
        }
    }
    color.r = (u8)(s32)(110.0f * t);
    color.g = (u8)(s32)(60.0f * t);
    color.b = (u8)(s32)(15.0f * t);
    bg_set_clear_color(&color);
}

/* BgFuncs.free (nothing to do). */
/* @orig main_rel 0x000FE780 */
void bg_met_free(void) {}

/* BgFuncs.draw: the scene objects, the dust (one screen) and the meteors. */
/* @orig main_rel 0x000FE784 */
void bg_met_draw(void) {
    BgMetWork* work = g_bg_work.work;

    bg_draw_objects_default();
    if (work->dust_on != 0) {
        bg_met_dust_draw(work);
    }
    bg_met_meteors_draw(work);
}

/* BgFuncs.unused_18, which nothing calls (empty). */
/* @orig main_rel 0x000FE7D4 */
void bg_met_unused_hook(void) {}

/* port: frame interpolation (presentation only; the game never reads it): the lives (starts) of each meteor ([i][0])
 * and of each of its sparks ([i][1 + j]), counted where the game (re)starts them, for the key of their tags
 * (bg_met_interp_key). Bookkeeping: it must count every start, also with interpolation off. */
static u8 s_bg_met_interp_lives[BG_MET_METEOR_NUM][1 + BG_MET_SPARK_NUM];

/* port: (above) the counter of `meteor` (`spark` NULL) or of its spark `spark`; NULL outside the work's meteors. */
static inline u8* bg_met_interp_lives(const BgMetMeteor* meteor, const BgMetSpark* spark) {
    const BgMetWork* work = g_bg_work.work;
    ptrdiff_t i;

    if (work == NULL) {
        return NULL;
    }
    i = meteor - work->meteors;
    if (i < 0 || i >= BG_MET_METEOR_NUM) {
        return NULL;
    }
    return &s_bg_met_interp_lives[i][spark != NULL ? 1 + (spark - meteor->sparks) : 0];
}

/* port: (above) counts a new life of `meteor` (`spark` NULL) or of its spark `spark`. */
static inline void bg_met_interp_new_life(const BgMetMeteor* meteor, const BgMetSpark* spark) {
    u8* lives = bg_met_interp_lives(meteor, spark);

    if (lives != NULL) {
        (*lives)++;
    }
}

/* port: frame interpolation: the key of the tags of `meteor` (`spark` NULL) or of its spark `spark`: the record, moved
 * by one byte in every other life (bg_met_interp_lives), so that a restarted one - back where it starts - is a new
 * object instead of flying back from where the old one ended (a restart happens at most once a game frame, so two
 * pictures in a row never see one key for two lives; the records are 0x34 bytes or more apart: no shared keys). */
static inline const void* bg_met_interp_key(const BgMetMeteor* meteor, const BgMetSpark* spark) {
    const u8* lives = bg_met_interp_lives(meteor, spark);
    const u8* record = spark != NULL ? (const u8*)spark : (const u8*)meteor;

    return record + (lives != NULL ? (*lives & 1u) : 0u);
}

/* (Re)starts a meteor. Kind 1 starts at a random course point and flies towards the point's second
 * vector (ColiCoursePoint.scale) at a speed from the point's rot[1], with a size from its rot[0];
 * kind 0 starts 2500..3500 away in a random direction, 1400..1700 high, and falls. (A course point is
 * drawn for both kinds.) */
/* @orig main_rel 0x000FE7D8 */
static void bg_met_meteor_reset(BgMetMeteor* meteor, s32 kind) {
    ColiCoursePoint* points = g_coli_course->points;
    s32 point_count = (s32)g_coli_course->point_count;
    ColiCoursePoint* point;
    s32 r;
    Vec dir;

    bg_met_interp_new_life(meteor, NULL); /* port: frame interpolation (bg_met_interp_lives) */
    r = (s32)effect_rand();
    /* port: the original divides by the point count even when the course has no points (no trap on the
     * console; only kind 1 reads the point, and kind 1 meteors exist only when there are points). An integer
     * division by zero is undefined in C and traps on PC hosts, so the point is left NULL then. */
    point = (point_count != 0) ? &points[r % point_count] : NULL;
    meteor->kind = kind;
    if (kind != 0) {
        meteor->life = (s32)(100.0f + 300.0f * bg_met_randf());
        meteor->pos = point->pos;
        meteor->prev_pos = meteor->pos;
        dir.x = point->scale.x - point->pos.x;
        dir.y = point->scale.y - point->pos.y;
        dir.z = point->scale.z - point->pos.z;
        mathutil_vec_set_len(&dir, &meteor->vel,
                             (f32)(point->rot[1] >> 7) * (15.0f + 4.0f * bg_met_randf()) / 10.0f);
        meteor->scale = 2.0f + 2.0f * bg_met_randf();
        meteor->scale = meteor->scale * ((f32)(point->rot[0] >> 7) / 10.0f);
    } else {
        meteor->life = (s32)(200.0f + 400.0f * bg_met_randf());
        dir.x = 0.0f;
        dir.y = 0.0f;
        dir.z = -1.0f;
        mathutil_mtxA_from_rotate_y((s16)effect_rand());
        mathutil_mtxA_tf_vec(&dir, &dir);
        mathutil_vec_set_len(&dir, &meteor->pos, 2500.0f + 1000.0f * bg_met_randf());
        meteor->pos.y = 1400.0f + 300.0f * bg_met_randf();
        meteor->vel.x = (f32)(bg_met_randf() - 0.5 - 5.0);
        meteor->vel.y = -(4.0f + 7.0f * bg_met_randf());
        meteor->vel.z = (f32)(bg_met_randf() - 0.5);
        meteor->scale = 2.0f + 2.5f * bg_met_randf();
    }
    meteor->rot_x = (s16)effect_rand();
    meteor->rot_y = (s16)effect_rand();
    meteor->rot_speed_x = (s16)((s32)(768.0f * bg_met_randf()) + 0x100);
    meteor->rot_speed_y = (s16)((s32)(768.0f * bg_met_randf()) + 0x100);
    meteor->alpha = 0.0f;
}

/* Clears the meteors and starts one of kind 1 per course point, the rest (up to 100) of kind 0. */
/* @orig main_rel 0x000FEC7C */
static void bg_met_meteors_init(BgMetWork* work) {
    BgMetMeteor* meteor = work->meteors;
    s32 count;
    s32 i;

    memset(meteor, 0, offsetof(BgMetWork, timer) - offsetof(BgMetWork, meteors));
    for (i = 0; i < (count = (s32)g_coli_course->point_count); i++, meteor++) {
        bg_met_meteor_reset(meteor, 1);
        bg_met_sparks_init(meteor);
    }
    for (; count < BG_MET_METEOR_NUM; count++, meteor++) {
        bg_met_meteor_reset(meteor, 0);
        bg_met_sparks_init(meteor);
    }
}

/* Run by bg_met_update (the background's update, which bg_update skips with 3 or 4 screens): eases the share of
 * meteors in use towards a level set by how long the last main-loop pass waited in the buffer swap
 * (main_get_measured_usec: 0.1 below 3500 us, 0.5 below 5000, else 1; a short wait means a heavy frame; 0 when a
 * frame took more than one retrace), limited inside the course boxes flagged 1, 2 and 4; restarts the expired
 * meteors of that share (the others end within 30 calls), moves the meteors, fades them in and out and updates their
 * sparks. */
/* @orig main_rel 0x000FED34 */
static void bg_met_meteors_update(BgMetWork* work) {
    BgMetMeteor* meteor = work->meteors;
    Vec cam_pos;
    f32 level;
    f32 limit;
    u32 usec;
    s32 count;
    s32 i;

    /* level from main_get_measured_usec: 0.1 below 3500, 0.5 below 5000, else 1; 0 when main_get_frame_vsyncs is
     * above 1. */
    usec = main_get_measured_usec();
    if (usec < 3500) {
        level = 0.1f;
    } else if (usec < 5000) {
        level = 0.5f;
    } else {
        level = 1.0f;
    }
    if (main_get_frame_vsyncs() > 1) {
        level = 0.0f;
    }
    /* The cap at the eye of camera 0: 0 in a course box with flag 1, else 0.25 with flag 2, else 0.5 with flag
     * 4, else 1. */
    camera_get_eye(0, &cam_pos);
    if (coli_course_box_flags(&cam_pos, 1) != 0) {
        limit = 0.0f;
    } else if (coli_course_box_flags(&cam_pos, 2) != 0) {
        limit = 0.25f;
    } else if (coli_course_box_flags(&cam_pos, 4) != 0) {
        limit = 0.5f;
    } else {
        limit = 1.0f;
    }
    if (level > limit) {
        level = limit;
    }
    /* density moves 10 % of the way to level; meteors 0 .. count (count = 100 * density) may restart. */
    work->density = work->density + 0.1f * (level - work->density);
    count = (s32)(100.0f * work->density);
    for (i = 0; i < BG_MET_METEOR_NUM; i++, meteor++) {
        /* life goes down by 1 unless it is 0; a meteor of the share restarts (bg_met_meteor_reset) when its life is
         * 0 or less, the others have their life cut to 30 at most. Only meteors with life above 0 go on. */
        if (meteor->life != 0) {
            meteor->life--;
        }
        if (i <= count) {
            if (meteor->life <= 0) {
                bg_met_meteor_reset(meteor, meteor->kind);
            }
        } else if (meteor->life > 30) {
            meteor->life = 30;
        }
        if (meteor->life <= 0) {
            continue;
        }
        /* Moves by vel and turns by rot_speed_x / rot_speed_y; prev_pos = the new pos. */
        meteor->pos.x = meteor->pos.x + meteor->vel.x;
        meteor->pos.y = meteor->pos.y + meteor->vel.y;
        meteor->pos.z = meteor->pos.z + meteor->vel.z;
        meteor->rot_x += meteor->rot_speed_x;
        meteor->rot_y += meteor->rot_speed_y;
        meteor->prev_pos = meteor->pos;
        /* Life 60 or more: alpha goes up by 0.05, at most to 1, and below y -2000 the life is cut to 30. Life below
         * 60: kind != 0 scales alpha by life / 60; kind 0 grows its scale by 2 % per call and below life 30 scales
         * alpha by life / 30. */
        if (meteor->life >= 60) {
            if (meteor->alpha < 1.0f) {
                meteor->alpha += 0.05f;
            }
            if (meteor->alpha > 1.0f) {
                meteor->alpha = 1.0f;
            }
            if (meteor->pos.y < -2000.0f) {
                meteor->life = 30;
            }
        }
        if (meteor->life < 60) {
            if (meteor->kind != 0) {
                meteor->alpha = meteor->alpha * ((f32)meteor->life / 60.0f);
            } else {
                if (meteor->life < 60) {
                    meteor->scale = meteor->scale * 1.02f;
                }
                if (meteor->life < 30) {
                    meteor->alpha = meteor->alpha * ((f32)meteor->life / 30.0f);
                }
            }
        }
        bg_met_sparks_update(meteor);
    }
}

/* Draws the meteors in view: a flickering glow quad stretched along the motion (additive, facing the
 * camera), then for kind 1 the meteor model and its sparks. */
/* @orig main_rel 0x000FF038 */
static void bg_met_meteors_draw(BgMetWork* work) {
    BgMetMeteor* meteor = work->meteors;
    PtclPutQuad quad;
    Vec tail;
    Vec head;
    Vec mid;
    Vec eye;
    f32 radius;
    f32 back;
    f32 len;
    f32 flicker;
    f32 dx;
    f32 dy;
    f32 dz;
    s16 rot_x;
    s16 rot_y;
    s32 i;

    for (i = 0; i < BG_MET_METEOR_NUM; i++, meteor++) {
        if (meteor->life <= 0) {
            continue;
        }
        mathutil_mtxA_from_mtxB();
        radius = 22.0f * meteor->scale;
        if (meteor->kind != 0) {
            back = 15.0f * meteor->scale * 0.25f;
        } else {
            back = 30.0f * meteor->scale * 0.25f;
        }
        tail.x = meteor->pos.x - meteor->vel.x * back;
        tail.y = meteor->pos.y - meteor->vel.y * back;
        tail.z = meteor->pos.z - meteor->vel.z * back;
        head = meteor->pos;
        dx = tail.x - head.x;
        dy = tail.y - head.y;
        dz = tail.z - head.z;
        mid.x = 0.5f * (tail.x + head.x);
        mid.y = 0.5f * (tail.y + head.y);
        mid.z = 0.5f * (tail.z + head.z);
        len = (f32)(0.9 * mathutil_sqrt(ppc_len2(dx, dy, dz)));
        if (view_frustum_test_sphere(&mid, len) == 0) {
            continue;
        }
        /* port: frame interpolation (docs/FRAMERATE.md "Tags (0.2.0)"): the glow (drawn in view space) moves with the
         * meteor's position; a new meteor gets a new key (bg_met_interp_key); only while interpolation is on
         * (GXPortInterpActive) */
        if (GXPortInterpActive()) {
            Mtx world;

            bg_interp_mtx_from_translate(world, &meteor->pos);
            GXPortInterpObjectEx(BG_INTERP_ID_MET_GLOW, bg_met_interp_key(meteor, NULL), world, NULL, 0);
        }
        mathutil_mtxA_tf_point(&mid, &mid);
        mathutil_mtxA_tf_point(&tail, &tail);
        mathutil_mtxA_tf_point(&head, &head);
        mathutil_ray_to_euler_xy(&tail, &head, &rot_x, &rot_y);
        mathutil_mtxA_from_translate(&mid);
        mathutil_mtxA_rotate_y(rot_y);
        mathutil_mtxA_rotate_x(rot_x);
        mathutil_mtxA_scale_xyz(1.0f, 1.0f, len / radius);
        mathutil_mtxA_rotate_x(0x4000);
        mathutil_mtxA_rigid_inv_tf_tl(&eye);
        mathutil_mtxA_rotate_y(mathutil_atan2(eye.x, eye.z));
        memset(&quad, 0, sizeof(quad));
        mathutil_mtxA_to_mtx(quad.mtx);
        flicker = 0.6f + 0.4f * bg_met_randf();
        quad.flags |= PTCLPUT_QUAD_NO_CULL;
        quad.color.a = 0xFF;
        quad.color.r = (u8)(s32)(255.0f * (0.5f * (1.0f + flicker)) * meteor->alpha);
        quad.color.g = (u8)(s32)(255.0f * (0.8f * flicker) * meteor->alpha);
        quad.color.b = (u8)(s32)(255.0f * (0.3f * flicker) * meteor->alpha);
        bg_met_set_particle_tev(0, 1);
        gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_ONE, GX_LO_CLEAR);
        if (meteor->kind != 0) {
            quad.cull_radius = radius;
            quad.size = 1.3f * (0.70710677f * radius);
            mathutil_mtxA_from_identity();
            gxutil_load_tex_obj(work->glow_model->tex_objs, GX_TEXMAP0);
            ptclput_draw_quad(&quad);
        } else {
            quad.cull_radius = radius;
            quad.size = 0.6f * (0.70710677f * radius);
            mathutil_mtxA_from_identity();
            gxutil_load_tex_obj(work->streak_model->tex_objs, GX_TEXMAP0);
            ptclput_draw_quad(&quad);
        }
        mathutil_mtxA_from_mtxB();
        if (meteor->kind == 0) {
            continue;
        }
        mathutil_mtxA_from_mtxB_translate(&meteor->pos);
        mathutil_mtxA_scale_s(meteor->scale);
        objput_set_model_scale(meteor->scale);
        mathutil_mtxA_rotate_y(meteor->rot_y);
        mathutil_mtxA_rotate_x(meteor->rot_x);
        /* port: (above) the tumbling model, queued with its tag */
        if (GXPortInterpActive()) {
            GXPortInterpObjectEx(BG_INTERP_ID_MET_METEOR, bg_met_interp_key(meteor, NULL), g_mtxa, NULL,
                                 GX_PORT_INTERP_IN_VIEW);
        }
        gxutil_load_mtxa();
        objput_set_alpha(meteor->alpha);
        objput_draw_model_sorted(work->meteor_model);
        bg_met_sparks_draw(meteor);
    }
    GXPortInterpObjectEnd(); /* port: (above) */
}

/* Starts a spark at its meteor (inlined twice in the original). */
static inline void bg_met_spark_start(BgMetSpark* spark, const BgMetMeteor* meteor) {
    f32 v;

    bg_met_interp_new_life(meteor, spark); /* port: frame interpolation (bg_met_interp_lives) */
    spark->life = (s32)(30.0f + 10.0f * bg_met_randf());
    spark->pos = meteor->pos;
    spark->prev_pos = meteor->pos;
    v = meteor->vel.x;
    spark->vel.x = (f32)(0.9 * v + 0.1 * v * bg_met_randf());
    v = meteor->vel.y;
    spark->vel.y = (f32)(0.9 * v + 0.1 * v * bg_met_randf());
    v = meteor->vel.z;
    spark->vel.z = (f32)(0.9 * v + 0.1 * v * bg_met_randf());
    spark->rot = (s16)effect_rand();
    spark->rot_speed = (s16)((s32)(1280.0 * (bg_met_randf() - 0.5)) + 0x200);
    spark->alpha = 1.0f;
    spark->size = 22.0f * meteor->scale;
}

/* Clears the sparks of a meteor and starts all of them. */
/* @orig main_rel 0x000FF420 */
static void bg_met_sparks_init(BgMetMeteor* meteor) {
    BgMetSpark* spark = meteor->sparks;
    s32 i;

    memset(spark, 0, sizeof(meteor->sparks));
    for (i = 0; i < BG_MET_SPARK_NUM; i++, spark++) {
        bg_met_spark_start(spark, meteor);
    }
}

/* Every frame: restarts the expired sparks of a living meteor, slows the sparks down, moves, turns and
 * shrinks them and fades them out over their last 20 frames. */
/* @orig main_rel 0x000FF6B8 */
static void bg_met_sparks_update(BgMetMeteor* meteor) {
    BgMetSpark* spark = meteor->sparks;
    s32 i;

    for (i = 0; i < BG_MET_SPARK_NUM; i++, spark++) {
        if (spark->life != 0) {
            spark->life--;
        }
        if (spark->life <= 0 && meteor->life > 0) {
            bg_met_spark_start(spark, meteor);
        }
        spark->vel.x = spark->vel.x * 0.9f;
        spark->vel.y = spark->vel.y * 0.9f;
        spark->vel.z = spark->vel.z * 0.9f;
        spark->pos.x = spark->pos.x + spark->vel.x;
        spark->pos.y = spark->pos.y + spark->vel.y;
        spark->pos.z = spark->pos.z + spark->vel.z;
        spark->prev_pos = spark->pos;
        spark->rot += spark->rot_speed;
        spark->size = (f32)(spark->size * 0.98);
        if (spark->life < 20) {
            spark->alpha = spark->alpha * ((f32)spark->life / 20.0f);
        }
    }
}

/* Draws the sparks of a meteor: flickering additive quads with the texture of effect model 45, pulled
 * towards the camera by their size so they are not cut by the meteor. */
/* @orig main_rel 0x000FFA0C */
static void bg_met_sparks_draw(BgMetMeteor* meteor) {
    BgMetSpark* spark = meteor->sparks;
    GmaModel* tex_model = g_efcmdl_gma->models[45].model;
    PtclPutQuad quad;
    Mtx saved;
    MtxPtr mtxa;
    Vec ofs;
    f32 size;
    f32 dist;
    f32 flicker;
    s32 i;

    for (i = 0; i < BG_MET_SPARK_NUM; i++, spark++) {
        if (spark->life <= 0) {
            continue;
        }
        size = spark->size;
        mathutil_mtxA_from_mtxB();
        if (view_frustum_test_sphere(&spark->pos, size) == 0) {
            continue;
        }
        /* port: frame interpolation (docs/FRAMERATE.md "Tags (0.2.0)"): the spark (drawn in view space) moves with
         * its position; a restarted spark (back at its meteor) gets a new key (bg_met_interp_key); only while
         * interpolation is on (GXPortInterpActive) */
        if (GXPortInterpActive()) {
            Mtx world;

            bg_interp_mtx_from_translate(world, &spark->pos);
            GXPortInterpObjectEx(BG_INTERP_ID_MET_SPARK, bg_met_interp_key(meteor, spark), world, NULL, 0);
        }
        mathutil_mtxA_from_mtxB_translate(&spark->pos);
        mathutil_mtxA_sq_from_identity();
        mathutil_mtxA_rotate_z(spark->rot);
        mtxa = mathutil_scratch()->mtxa;
        ofs.x = mtxa[0][3];
        ofs.y = mtxa[1][3];
        ofs.z = mtxa[2][3];
        dist = mathutil_sqrt(ppc_len2(ofs.x, ofs.y, ofs.z));
        if (dist > 0.1f + size) {
            mathutil_mtxA_to_mtx(saved);
            mathutil_mtxA_from_scale_s((dist - size) / dist);
            mathutil_mtxA_mult_right(saved);
        }
        memset(&quad, 0, sizeof(quad));
        mathutil_mtxA_to_mtx(quad.mtx);
        quad.size = 0.70710677f * size;
        flicker = 0.8f + 0.2f * bg_met_randf();
        quad.flags |= PTCLPUT_QUAD_NO_CULL;
        quad.color.a = 0xFF;
        quad.cull_radius = size;
        quad.color.r = (u8)(s32)(255.0f * (0.5f * (1.0f + flicker)) * spark->alpha);
        quad.color.g = (u8)(s32)(255.0f * (0.8f * flicker) * spark->alpha);
        quad.color.b = (u8)(s32)(255.0f * (0.5f * flicker) * spark->alpha);
        bg_met_set_particle_tev(0, 1);
        gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_ONE, GX_LO_CLEAR);
        mathutil_mtxA_from_identity();
        gxutil_load_tex_obj(tex_model->tex_objs, GX_TEXMAP0);
        ptclput_draw_quad(&quad);
    }
}

/* Sets up the dust (one screen only): its texture (effect model 20) and 20 particles at random places of
 * the cube, appearing within 15 frames. */
/* @orig main_rel 0x000FFC60 */
static void bg_met_dust_init(BgMetWork* work) {
    BgMetDust* dust;
    s32 n;

    if (camera_get_view_num() < 2) {
        work->dust_on = 1;
    } else {
        work->dust_on = 0;
        return;
    }
    work->dust_level = 0.0f;
    work->dust_tex = g_efcmdl_gma->models[20].model->tex_objs;
    work->dust_tex_2 = g_efcmdl_gma->models[20].model->tex_objs;
    for (n = BG_MET_DUST_NUM, dust = work->dust; n > 0; n--, dust++) {
        dust->pos.x = BG_MET_DUST_CELL * bg_met_randf();
        dust->pos.y = BG_MET_DUST_CELL * bg_met_randf();
        dust->pos.z = BG_MET_DUST_CELL * bg_met_randf();
        dust->prev_pos = dust->pos;
        dust->vel.x = 0.0f;
        dust->vel.y = 0.0f;
        dust->vel.z = 0.0f;
        dust->alpha = 0.0f;
        dust->base_size = 0.02f * (1.0f + bg_met_randf());
        dust->size = dust->base_size;
        dust->life = (s32)(15.0f * bg_met_randf());
    }
}

/* Run by bg_met_update while dust_on is set (bg_update skips that update with 3 or 4 screens): measures how far
 * the camera moved (matrix B against the previous view's matrix in g_lc_work), eases the dust level (0 inside
 * course boxes flagged 0x1000), keeps fewer particles alive the faster the camera moves, restarts expired ones
 * and drifts the others (random jitter, gravity, drag towards (-0.15, -0.2, 0)) inside the cube, fading them in
 * and out. */
/* @orig main_rel 0x000FFE7C */
static void bg_met_dust_update(BgMetWork* work) {
    BgMetDust* dust;
    Vec view_pos;
    Vec prev_view_pos;
    Vec cam_pos;
    f32 target;
    f32 stretch;
    f32 speed;
    f32 dx;
    f32 dy;
    f32 dz;
    s32 count;
    s32 n;

    /* cam_speed: the distance between the translations of the rigid inverses of the previous view matrix and of
     * matrix B. */
    mathutil_mtxA_from_mtx(bg_met_prev_view_mtx());
    mathutil_mtxA_rigid_inv_tf_tl(&prev_view_pos);
    mathutil_mtxA_from_mtx(mathutil_scratch()->mtxb);
    mathutil_mtxA_rigid_inv_tf_tl(&view_pos);
    dx = view_pos.x - prev_view_pos.x;
    dy = view_pos.y - prev_view_pos.y;
    dz = view_pos.z - prev_view_pos.z;
    work->cam_speed = mathutil_sqrt(ppc_len2(dx, dy, dz));
    camera_get_eye(0, &cam_pos);
    if (coli_course_box_flags(&cam_pos, 0x1000) != 0) {
        target = 0.0f;
    } else {
        target = 1.0f;
    }
    /* dust_level moves 15 % of the way to its target (0 while camera 0's eye is in a course box with flag 0x1000,
     * else 1); count = (s32)(20 x dust_level), divided by clamp(cam_speed - 2, 1.5, 2) when cam_speed is above 0.5. */
    work->dust_level = work->dust_level + 0.15f * (target - work->dust_level);
    count = (s32)(20.0f * work->dust_level);
    if (work->cam_speed > 0.5) {
        stretch = work->cam_speed - 2.0f;
        if (stretch < 1.5f) {
            stretch = 1.5f;
        } else if (stretch > 2.0f) {
            stretch = 2.0f;
        }
        count = (s32)((f32)count * (1.0f / stretch));
    }
    /* n runs from BG_MET_DUST_NUM down to 1, so an expired particle (life 0) restarts only while n < count: at most
     * the last count - 1 of the array. It restarts at a random point of the cube with a random velocity, size and
     * life (30 .. 210). */
    for (n = BG_MET_DUST_NUM, dust = work->dust; n > 0; n--, dust++) {
        if (count > n && dust->life == 0) {
            dust->pos.x = BG_MET_DUST_CELL * bg_met_randf();
            dust->pos.y = BG_MET_DUST_CELL * bg_met_randf();
            dust->pos.z = BG_MET_DUST_CELL * bg_met_randf();
            dust->prev_pos = dust->pos;
            dust->vel.x = -0.075f + 0.4f * (bg_met_randf() - 0.5f);
            dust->vel.y = -0.1f + 0.4f * (bg_met_randf() - 0.5f);
            dust->vel.z = 0.0f + 0.4f * (bg_met_randf() - 0.5f);
            dust->alpha = 0.0f;
            dust->size = 0.02f * (1.0f + bg_met_randf());
            dust->base_size = 0.02f * (1.0f + bg_met_randf());
            dust->size = dust->base_size;
            dust->life = (s32)(30.0f + 180.0f * bg_met_randf());
        }
        if (dust->life <= 0) {
            continue;
        }
        /* A live particle: random jitter scaled by its speed, -0.0005 in y, then 4 % of the way to the velocity
         * (-0.15, -0.2, 0); the new position (with a jitter of up to +- 0.025 per axis) wraps into 0 .. cube side. */
        speed = mathutil_sqrt(ppc_len2(dust->vel.x, dust->vel.y, dust->vel.z));
        dust->size = dust->base_size * (1.0f - (1.0f / (1.0f + 2.5f * speed)) * bg_met_randf());
        dust->vel.x += 0.04f * (speed * (bg_met_randf() - 0.5f));
        dust->vel.y += 0.04f * (speed * (bg_met_randf() - 0.5f));
        dust->vel.z += 0.04f * (speed * (bg_met_randf() - 0.5f));
        dust->vel.y -= 0.0005f;
        dust->vel.x += 0.04f * (-0.15f - dust->vel.x);
        dust->vel.y += 0.04f * (-0.2f - dust->vel.y);
        dust->vel.z += 0.04f * (0.0f - dust->vel.z);
        dust->prev_pos = dust->pos;
        dust->pos.x += dust->vel.x + 0.05f * (bg_met_randf() - 0.5f);
        dust->pos.y += dust->vel.y + 0.05f * (bg_met_randf() - 0.5f);
        dust->pos.z += dust->vel.z + 0.05f * (bg_met_randf() - 0.5f);
        while (dust->pos.x < 0.0f) {
            dust->pos.x += BG_MET_DUST_CELL;
        }
        while (dust->pos.x > BG_MET_DUST_CELL) {
            dust->pos.x -= BG_MET_DUST_CELL;
        }
        while (dust->pos.y < 0.0f) {
            dust->pos.y += BG_MET_DUST_CELL;
        }
        while (dust->pos.y > BG_MET_DUST_CELL) {
            dust->pos.y -= BG_MET_DUST_CELL;
        }
        while (dust->pos.z < 0.0f) {
            dust->pos.z += BG_MET_DUST_CELL;
        }
        while (dust->pos.z > BG_MET_DUST_CELL) {
            dust->pos.z -= BG_MET_DUST_CELL;
        }
        /* life - 1: under 15 left alpha is scaled by life / (life + 1), else it moves 20 % of the way to 1; at 0
         * the particle expires (alpha 0). */
        dust->life--;
        if ((f32)dust->life < 15.0f) {
            dust->alpha = dust->alpha * ((f32)dust->life / (f32)(dust->life + 1));
        } else {
            dust->alpha = dust->alpha + 0.2f * (1.0f - dust->alpha);
        }
        if (dust->life <= 0) {
            dust->alpha = 0.0f;
            dust->life = 0;
        }
    }
}

/* Sends eight degenerate vertices after a change of the konstant colour (the original does this after
 * every GXSetTevKColor of the dust; GX_TRIANGLES with a count that is not a multiple of 3 as in the
 * original). Inlined twice in the original. */
static inline void bg_met_dust_flush_kcolor(void) {
    s32 i;

    GXBegin(GX_TRIANGLES, GX_VTXFMT0, 8);
    for (i = 0; i < 8; i++) {
        GXPosition3f32(0.0f, 0.0f, -10.0f);
        GXTexCoord2f32(0.0f, 0.0f);
    }
}

/* Draws the dust: the cube of particles repeated 3x3x3 around the camera's cube; every particle with alpha above
 * 0 that is in view, in front of the camera (its previous point in the previous view too) and within 10 is a
 * textured additive quad that fades near 0 and 10 and, when it moved on the screen since the previous view, is
 * stretched along that motion. */
/* @orig main_rel 0x0010069C */
static void bg_met_dust_draw(BgMetWork* work) {
    BgMetDust* dust;
    GXColor color;
    GXColor new_color;
    Mtx view_mtx;
    Mtx prev_view_mtx;
    Mtx cell_mtx;
    Mtx prev_cell_mtx;
    Vec cell;
    Vec ofs;
    Vec quad[4];
    Vec pos;
    Vec prev_pos;
    Vec dir;
    f32 fade;
    f32 alpha;
    f32 size;
    f32 stretch;
    f32 dist;
    f32 k;
    f32 len;
    f32 width;
    f32 sin_val;
    f32 cos_val;
    s32 x;
    s32 y;
    s32 z;
    s32 n;

    /* fade: 1 - (cam_speed - 1) x 0.05 held to 0.8 .. 1 (1 up to cam_speed 1, 0.8 from cam_speed about 5). */
    fade = 1.0f - (work->cam_speed - 1.0f) * 0.049999997f;
    if (fade < 0.8f) {
        fade = 0.8f;
    } else if (fade > 1.0f) {
        fade = 1.0f;
    }
    /* Additive quads (ONE, ONE), depth compare LEQUAL without depth writes, no fog, no culling; one TEV stage:
     * texture colour x konst colour 0 and texture alpha x konst alpha 0. Position matrix 0 is the identity:
     * the quad points below are transformed here before they are sent. */
    gxutil_load_tex_obj(work->dust_tex, GX_TEXMAP0);
    gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_ONE, GX_BL_ONE, GX_LO_CLEAR);
    gxutil_set_z_mode(GX_TRUE, GX_LEQUAL, GX_FALSE);
    gxutil_enable_fog(0);
    gxutil_set_cull_mode(GX_CULL_NONE);
    gxutil_set_tev_direct(GX_TEVSTAGE0);
    gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
    gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
    gxutil_set_tev_kcolor_sel(GX_TEVSTAGE0, GX_TEV_KCSEL_K0);
    gxutil_set_tev_kalpha_sel(GX_TEVSTAGE0, GX_TEV_KASEL_K0_A);
    gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_TEXC, GX_CC_KONST, GX_CC_ZERO);
    gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_TEXA, GX_CA_KONST, GX_CA_ZERO);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_num_tev_stages(1);
    gxutil_set_num_tex_gens(1);
    gxutil_set_num_ind_stages(0);
    gxutil_set_num_chans(0);
    gxutil_nop();
    gxutil_set_vtx_desc_direct((1 << GX_VA_POS) | (1 << GX_VA_TEX0));
    mathutil_mtxA_from_identity();
    GXLoadPosMtxImm(g_mtxa, GX_PNMTX0);
    color.r = 0xD8;
    color.g = 0x7A;
    color.b = 0x4C;
    color.a = 0xFF;
    gxutil_set_tev_kcolor(GX_KCOLOR0, color);
    bg_met_dust_flush_kcolor();

    /* the cube of the camera (matrix B), in both views */
    /* cell: the translation of matrix B's rigid inverse, snapped to the BG_MET_DUST_CELL grid; view_mtx (from
     * matrix B) and prev_view_mtx are both translated by it. */
    mathutil_mtxA_from_mtx(mathutil_scratch()->mtxb);
    mathutil_mtxA_rigid_inv_tf_tl(&cell);
    if (cell.x < 0.0f) {
        cell.x -= BG_MET_DUST_CELL;
    }
    if (cell.y < 0.0f) {
        cell.y -= BG_MET_DUST_CELL;
    }
    if (cell.z < 0.0f) {
        cell.z -= BG_MET_DUST_CELL;
    }
    cell.x = BG_MET_DUST_CELL * (f32)(s32)(0.16666667f * cell.x);
    cell.y = BG_MET_DUST_CELL * (f32)(s32)(0.16666667f * cell.y);
    cell.z = BG_MET_DUST_CELL * (f32)(s32)(0.16666667f * cell.z);
    mathutil_mtxA_translate(&cell);
    mathutil_mtxA_to_mtx(view_mtx);
    mathutil_mtxA_from_mtx(bg_met_prev_view_mtx());
    mathutil_mtxA_translate(&cell);
    mathutil_mtxA_to_mtx(prev_view_mtx);

    /* The 27 cubes: offsets of -1, 0 and 1 cell on each axis, each with its matrix in both views. */
    for (z = -1; z <= 1; z++) {
        ofs.z = BG_MET_DUST_CELL * (f32)z;
        for (y = -1; y <= 1; y++) {
            ofs.y = BG_MET_DUST_CELL * (f32)y;
            for (x = -1; x <= 1; x++) {
                ofs.x = BG_MET_DUST_CELL * (f32)x;
                mathutil_mtxA_from_mtx(view_mtx);
                mathutil_mtxA_translate(&ofs);
                mathutil_mtxA_to_mtx(cell_mtx);
                mathutil_mtxA_from_mtx(prev_view_mtx);
                mathutil_mtxA_translate(&ofs);
                mathutil_mtxA_to_mtx(prev_cell_mtx);
                for (n = BG_MET_DUST_NUM, dust = work->dust; n > 0; n--, dust++) {
                    /* Per particle: alpha x fade (skipped at 0 or less); stretch = clamp(1 + 3.8 x cam_speed, 1, 20).
                     * Skipped when the sphere (radius 2 x its size x stretch) fails the view test, when its z after
                     * the cube's matrix is not below -0.1, or when it is farther than 10 from that origin; alpha
                     * falls to 0 over the distances 9 .. 10 and below 1. */
                    alpha = dust->alpha * fade;
                    if (alpha <= 0.0f) {
                        continue;
                    }
                    stretch = 1.0f + 3.8f * work->cam_speed;
                    size = 2.0f * dust->size;
                    if (stretch < 1.0f) {
                        stretch = 1.0f;
                    } else if (stretch > 20.0f) {
                        stretch = 20.0f;
                    }
                    mathutil_mtxA_from_mtx(cell_mtx);
                    if (view_frustum_test_sphere_display(&dust->pos, size * stretch) == 0) {
                        continue;
                    }
                    mathutil_mtxA_tf_point(&dust->pos, &pos);
                    if (pos.z >= -0.1) {
                        continue;
                    }
                    dist = mathutil_sqrt(ppc_len2(pos.x, pos.y, pos.z));
                    if (dist > 10.0f) {
                        continue;
                    }
                    if (dist > 9.0f) {
                        alpha = alpha * (10.0f - dist);
                    } else if (dist < 1.0f) {
                        alpha = alpha * dist;
                    }
                    /* The previous point (pos - vel through the previous view's cube matrix; skipped unless its z is
                     * below -0.1): x and y are scaled by pos.z / its z and z becomes pos.z. */
                    mathutil_mtxA_from_mtx(prev_cell_mtx);
                    prev_pos.x = dust->pos.x - dust->vel.x;
                    prev_pos.y = dust->pos.y - dust->vel.y;
                    prev_pos.z = dust->pos.z - dust->vel.z;
                    mathutil_mtxA_tf_point(&prev_pos, &prev_pos);
                    if (prev_pos.z >= -0.1) {
                        continue;
                    }
                    if (prev_pos.z >= -0.1) {
                        continue;
                    }
                    k = pos.z / prev_pos.z;
                    quad[0].x = pos.x - size;
                    quad[0].y = pos.y - size;
                    quad[0].z = pos.z;
                    quad[1].x = pos.x + size;
                    quad[1].y = pos.y - size;
                    quad[1].z = pos.z;
                    quad[2].x = pos.x + size;
                    quad[2].y = pos.y + size;
                    quad[2].z = pos.z;
                    quad[3].x = pos.x - size;
                    quad[3].y = pos.y + size;
                    quad[3].z = pos.z;
                    prev_pos.x = prev_pos.x * k;
                    prev_pos.y = prev_pos.y * k;
                    prev_pos.z = pos.z;
                    /* When the two points differ in x or y: the quad is scaled by (distance + 2 x size) / (2 x size)
                     * along the line from pos to the previous point, about the point size from pos on the side away
                     * from the previous point. */
                    dir.x = prev_pos.x - pos.x;
                    dir.y = prev_pos.y - pos.y;
                    if (dir.x != 0.0f || dir.y != 0.0f) {
                        dir.z = 0.0f;
                        len = mathutil_vec_normalize_len(&dir);
                        width = 2.0f * size;
                        pos.x = pos.x - size * dir.x;
                        pos.y = pos.y - size * dir.y;
                        prev_pos.x = prev_pos.x + size * dir.x;
                        prev_pos.y = prev_pos.y + size * dir.y;
                        len = len + width;
                        mathutil_mtxA_from_translate(&pos);
                        mathutil_sin_cos(mathutil_atan2(dir.y, dir.x), &sin_val, &cos_val);
                        mathutil_mtxA_rotate_z_sin_cos(sin_val, cos_val);
                        mathutil_mtxA_scale_xyz(len / width, 1.0f, 1.0f);
                        mathutil_mtxA_rotate_z_sin_cos(-sin_val, cos_val);
                        mathutil_mtxA_translate_neg(&pos);
                        mathutil_mtxA_tf_point(&quad[0], &quad[0]);
                        mathutil_mtxA_tf_point(&quad[1], &quad[1]);
                        mathutil_mtxA_tf_point(&quad[2], &quad[2]);
                        mathutil_mtxA_tf_point(&quad[3], &quad[3]);
                    }
                    /* Konst colour (255, 127.5, 25.5) x alpha, loaded only when it changes; texture 0 .. 1 on
                     * the quad. */
                    new_color.r = (u8)(s32)(255.0f * alpha);
                    new_color.g = (u8)(s32)(127.5f * alpha);
                    new_color.b = (u8)(s32)(25.5f * alpha);
                    if (color.r != new_color.r || color.g != new_color.g || color.b != new_color.b) {
                        new_color.a = 0xFF;
                        color = new_color;
                        gxutil_set_tev_kcolor(GX_KCOLOR0, new_color);
                        bg_met_dust_flush_kcolor();
                    }
                    GXBegin(GX_QUADS, GX_VTXFMT0, 4);
                    GXPosition3f32(quad[0].x, quad[0].y, quad[0].z);
                    GXTexCoord2f32(0.0f, 0.0f);
                    GXPosition3f32(quad[1].x, quad[1].y, quad[1].z);
                    GXTexCoord2f32(1.0f, 0.0f);
                    GXPosition3f32(quad[2].x, quad[2].y, quad[2].z);
                    GXTexCoord2f32(1.0f, 1.0f);
                    GXPosition3f32(quad[3].x, quad[3].y, quad[3].z);
                    GXTexCoord2f32(0.0f, 1.0f);
                }
            }
        }
    }
}

/* One TEV stage for the meteor and spark quads: colour konstant colour 0 (times the texture colour
 * with tex_color), alpha konstant alpha (times the texture alpha with tex_alpha); no fog, no culling,
 * z test without update. */
/* @orig main_rel 0x001011CC */
static void bg_met_set_particle_tev(s32 tex_color, s32 tex_alpha) {
    gxutil_set_num_chans(0);
    gxutil_set_cull_mode(GX_CULL_NONE);
    gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
    gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
    gxutil_set_tev_swap_mode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    gxutil_set_tev_kcolor_sel(GX_TEVSTAGE0, GX_TEV_KCSEL_K0);
    gxutil_set_tev_kalpha_sel(GX_TEVSTAGE0, GX_TEV_KASEL_K0_A);
    gxutil_set_tev_direct(GX_TEVSTAGE0);
    if (tex_color != 0) {
        gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_KONST, GX_CC_TEXC, GX_CC_ZERO);
    } else {
        gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_KONST);
    }
    gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    if (tex_alpha != 0) {
        gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_KONST, GX_CA_TEXA, GX_CA_ZERO);
    } else {
        gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_KONST);
    }
    gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_num_tev_stages(1);
    gxutil_set_num_tex_gens(1);
    gxutil_set_z_mode(GX_TRUE, GX_LEQUAL, GX_FALSE);
    gxutil_enable_fog(0);
}

/* BgFuncs.model_func: model list entries 0..2 are the meteor model and the models whose textures are
 * the glow of the near meteors and the far meteors. */
/* @orig main_rel 0x00101348 */
s32 bg_met_model_func(s32 index, void* item) {
    BgMetWork* work = g_bg_work.work;
    GmaModelEntry* entry = item;

    switch (index) {
    case 0:
        work->meteor_model = entry->model;
        break;
    case 1:
        work->glow_model = entry->model;
        break;
    case 2:
        work->streak_model = entry->model;
        break;
    }
    return 1;
}

/* BgFuncs.object_func: sets flag 0x01000000 on the scene objects of list entry 0. */
/* @orig main_rel 0x001013A0 */
s32 bg_met_object_func(s32 index, void* item) {
    ColiObject* object = item;

    switch (index) {
    case 0:
        object->flags |= 0x01000000u;
        break;
    }
    return 1;
}

/* ================================================================================================
 * Backgrounds 1, 17 and 18 (bg_mut: Mute City; bg_com, bg_com_s)
 * ============================================================================================= */

/* BgFuncs.load (nothing to do). */
/* @orig main_rel 0x001013C0 */
void bg_mut_load(void) {}

/* BgFuncs.init */
/* @orig main_rel 0x001013C4 */
void bg_mut_init(void) {
    BgMutWork* work = g_bg_work.work;

    bg_init_objects();
    work->phys_object = -1;
}

/* BgFuncs.pre_update (nothing to do). */
/* @orig main_rel 0x00101400 */
void bg_mut_pre_update(void) {}

/* BgFuncs.update */
/* @orig main_rel 0x00101404 */
void bg_mut_update(void) { bg_objects_animate_all(); }

/* BgFuncs.free (nothing to do). */
/* @orig main_rel 0x00101424 */
void bg_mut_free(void) {}

/* BgFuncs.draw */
/* @orig main_rel 0x00101428 */
void bg_mut_draw(void) { bg_draw_objects_default(); }

/* BgFuncs.unused_18, which nothing calls (empty). */
/* @orig main_rel 0x00101448 */
void bg_mut_unused_hook(void) {}

/* BgFuncs.model_func: stops the walk at once (no model is used). */
/* @orig main_rel 0x0010144C */
s32 bg_mut_model_func(s32 index, void* item) {
    (void)index;
    (void)item;
    return 0;
}

/* BgFuncs.object_func: list entry 0 is the object whose model the FLAG0 physics objects use; it is
 * taken out of the normal object drawing (flag 0x80000000). */
/* @orig main_rel 0x00101454 */
s32 bg_mut_object_func(s32 index, void* item) {
    BgMutWork* work = g_bg_work.work;
    ColiObject* object = item;

    switch (index) {
    case 0: {
        ColiObject* obj = g_coli_course->objects;

        work->phys_object = 0;
        while (obj != object) {
            work->phys_object++;
            obj++;
        }
        object->flags |= 0x80000000u;
        break;
    }
    }
    return 1;
}
