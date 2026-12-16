/* bg_for.c - background 10 (Green Plant, models bg/bg_for; entry 10 of background.c's function table)
 * and the fixed camera "FixCameraExec".
 *
 * The file spans main_rel 0xDC204-0xDCFA3 (.rodata pool 0x66D0-0x677F, .data 0x3DC78-0x3DC95 = its
 * file name and "SPOT LIGHT OVER!", .bss 0x7ADE8 = g_fix_camera). funcdb puts its functions before
 * bg_for_object_func in the unit "bg_san"; tools/decomp/unit_overrides.csv moves them here (they work
 * on background 10's work block and use the pool that starts at 0x66D0). The code before it
 * (backgrounds 2/3 Port Town and 4/5 Big Blue, no file name string) is not part of this file. */
/* Subsystem document: docs/game/courses.md */
/* clang-format off */
#include "game.h"
#include "main/bg_for.h"
#include "main/background.h"
#include "main/bg_common.h"
#include "main/car.h"
#include "main/prog.h"
#include "main/stcoli.h"
#include "dol/avdisp_mat.h"
#include "dol/avload.h"
#include "dol/gxutil.h"
#include "dol/mathutil.h"
#include "dol/mathutil_ext.h"
#include "dol/main_data.h"
#include "main/bg_lig.h"
#include "main/screen_effect.h"
#include "main/camera.h"
/* clang-format on */

static void bg_for_spots_init(BgForWork* work);
static void bg_for_spots_free(BgForWork* work);
static void bg_for_spots_update(BgForWork* work, u32 screen_bit);
static void bg_for_spots_draw(BgForWork* work, u32 screen_bit);
static void bg_for_glow_update(BgForWork* work);
static void bg_for_glow_queue(BgForWork* work);
static void bg_for_glow_draw(BgForGlowNode* node);
static void bg_for_emitters_update(void);

/* g_fix_camera (g_fix_camera) */
FixCamera g_fix_camera;

/* BgFuncs.load (nothing to do). */
/* @orig main_rel 0x000DC204 */
void bg_for_load(void) {}

/* BgFuncs.init: registers the scene objects (background.c calls bg_for_object_func for them), then sets up
 * the sun and the spot lights. */
/* @orig main_rel 0x000DC208 */
void bg_for_init(void) {
    BgForWork* work = g_bg_work.work;

    work->spot_count = 0;
    bg_init_objects();
    bg_sun_init(&work->sun, 20, 0.5f);
    bg_for_spots_init(work);
}

/* BgFuncs.pre_update (nothing to do). */
/* @orig main_rel 0x000DC264 */
void bg_for_pre_update(void) {}

/* BgFuncs.update: the effect emitters, the spot lights, then the glow level of every screen. */
/* @orig main_rel 0x000DC268 */
void bg_for_update(void) {
    BgForWork* work = g_bg_work.work;
    u32 screen_bit;
    s32 count;
    s32 i;

    bg_objects_animate_all();
    screen_bit = bg_screen_bit();
    bg_for_emitters_update();
    bg_for_spots_update(work, screen_bit);
    count = camera_get_view_num();
    for (i = 0; i < count; i++) {
        camera_set_view(i);
        bg_for_glow_update(work);
        camera_reset_viewport(i);
    }
}

/* BgFuncs.free: releases the spot lights and the sun. */
/* @orig main_rel 0x000DC2F8 */
void bg_for_free(void) {
    BgForWork* work = g_bg_work.work;

    screfc_free_heap();
    bg_for_spots_free(work);
    bg_sun_free(&work->sun);
}

/* BgFuncs.draw: the sun, the green glow (queued into the 2D ordering table) and the spot lights. */
/* @orig main_rel 0x000DC33C */
void bg_for_draw(void) {
    BgForWork* work = g_bg_work.work;
    u32 screen_bit = bg_screen_bit();

    bg_sun_queue_draw(&work->sun);
    bg_for_glow_queue(work);
    bg_for_spots_draw(work, screen_bit);
    bg_draw_objects_default();
}

/* BgFuncs.unused_18, which nothing calls (empty). */
/* @orig main_rel 0x000DC3A0 */
void bg_for_unused_hook(void) {}

/* Sets up each of the work's spot_count spot lights: peek_count 1, then bg_spot_init. */
/* @orig main_rel 0x000DC3A4 */
static void bg_for_spots_init(BgForWork* work) {
    BgSpotLight* spot = work->spots;
    s32 n;

    for (n = work->spot_count; n > 0; n--) {
        spot->peek_count = 1;
        bg_spot_init(spot);
        spot++;
    }
}

/* Frees each of the work's spot_count spot lights (bg_spot_free). */
/* @orig main_rel 0x000DC404 */
static void bg_for_spots_free(BgForWork* work) {
    BgSpotLight* spot = work->spots;
    s32 n;

    for (n = work->spot_count; n > 0; n--) {
        bg_spot_free(spot);
        spot++;
    }
}

/* Colours the spot lights (white ones blue-white, red ones red, the others pulsing with the frame
 * counter) and updates them for the screens `screen_bit`. */
/* @orig main_rel 0x000DC454 */
static void bg_for_spots_update(BgForWork* work, u32 screen_bit) {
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
            /* 182.04445 = 0x10000 / 360: one degree per frame. port: ppc_fctiwz keeps the console's saturating
             * conversion once the angle passes the s32 range (a plain C conversion is undefined there). */
            spot->color[0] = fabsf(mathutil_sin((s16)ppc_fctiwz(182.04445f * (f32)(u32)g_frame_counter)));
            spot->color[1] = fabsf(mathutil_sin((s16)ppc_fctiwz(0.5 * (182.04445f * (f32)(u32)g_frame_counter))));
            spot->color[2] = fabsf(mathutil_sin((s16)ppc_fctiwz(2.0 * (182.04445f * (f32)(u32)g_frame_counter))));
        }
        bg_spot_update(spot, screen_bit);
        spot++;
    }
}

/* Draws each of the work's spot_count spot lights for screen_bit (bg_spot_draw). */
/* @orig main_rel 0x000DC5E8 */
static void bg_for_spots_draw(BgForWork* work, u32 screen_bit) {
    BgSpotLight* spot = work->spots;
    s32 n;

    for (n = work->spot_count; n > 0; n--) {
        bg_spot_draw(spot, screen_bit);
        spot++;
    }
}

/* The glow level of the current screen: one up per frame while its camera is inside the course's
 * light box (coli_course_box_flags bit 0), one down outside; 0..BG_FOR_GLOW_MAX. */
/* @orig main_rel 0x000DC648 */
static void bg_for_glow_update(BgForWork* work) {
    Vec cam_pos;
    u8 screen = camera_get_current_view();
    s32 level;

    camera_get_eye(screen, &cam_pos);
    if (coli_course_box_flags(&cam_pos, 1) & 1) {
        level = work->glow[screen] + 1;
        if (level < 0) {
            work->glow[screen] = 0;
        } else {
            work->glow[screen] = (level > BG_FOR_GLOW_MAX) ? BG_FOR_GLOW_MAX : level;
        }
    } else {
        level = work->glow[screen] - 1;
        if (level < 0) {
            work->glow[screen] = 0;
        } else {
            work->glow[screen] = (level > BG_FOR_GLOW_MAX) ? BG_FOR_GLOW_MAX : level;
        }
    }
}

/* Queues bg_for_glow_draw into entry 0 of the 2D ordering table (drawn with the screen's 2D). */
/* @orig main_rel 0x000DC6FC */
static void bg_for_glow_queue(BgForWork* work) {
    FontOrderNode* entry = sprite_order_bucket_at(0);
    BgForGlowNode* node = sprite_work_alloc(sizeof(BgForGlowNode));

    if (node != NULL) {
        node->draw = bg_for_glow_draw;
        node->work = work;
        sprite_order_insert(entry, node);
    }
}

/* Draws the green glow model over the screen (orthographic, additive) while the screen's glow level is
 * up: its size follows the level, how much the camera looks along the course (with a slow pulse), and
 * it is shifted and squeezed sideways by where the camera looks across the course and the machine's
 * lateral position. */
/* @orig main_rel 0x000DC764 */
static void bg_for_glow_draw(BgForGlowNode* node) {
    BgForWork* work = node->work;
    GmaModel* model = work->glow_model;
    Vec side;
    Vec up;
    Vec fwd;
    Vec dir;
    Vec at;
    Vec eye;
    f32 proj[7];
    Mtx mtx;
    Mtx44 ortho;
    MtxPtr a;
    f32 lateral;
    f32 fwd_dot;
    f32 side_dot;
    f32 scale;
    f32 shift;
    f32 offset;
    u8 screen;
    s16 car;
    s8 sign;

    screen = camera_get_current_view();
    car = camera_get_current_target();
    if (car == -1) {
        return;
    }
    if (work->glow[screen] <= 0) {
        return;
    }
    car_get_course_forward(car, &fwd); /* course direction at the machine */
    car_get_up(car, &up);              /* the up direction of the ground below the machine */
    side.x = ppc_fnmsubs(fwd.z, up.y, fwd.y * up.z);
    side.y = ppc_fnmsubs(fwd.x, up.z, fwd.z * up.x);
    side.z = ppc_fnmsubs(fwd.y, up.x, fwd.x * up.y);
    lateral = car_get_course(car)->lateral;
    camera_get_eye(screen, &eye);
    camera_get_at(screen, &at);
    dir.x = at.x - eye.x;
    dir.y = at.y - eye.y;
    dir.z = at.z - eye.z;
    fwd_dot = mathutil_vec_dot_normalized(&fwd, &dir);
    if (fwd_dot > 0.0f) {
        sign = 1;
    } else {
        sign = -1;
    }
    side_dot = mathutil_vec_dot_normalized(&side, &dir);
    /* pulse: one sine period per second */
    scale = 0.0f + (0.85f + 0.15f * mathutil_sin((s16)(s32)(65536.0f * (f32)((u32)g_frame_counter % 60) / 60.0f))) *
                       0.5f * fabs(fwd_dot);
    scale = scale * (f32)work->glow[screen] / 30.0f;
    GXGetProjectionv(proj);
    C_MTXOrtho(ortho, 5.0f, -5.0f, -5.0f, 5.0f, 0.1f, 90000.0f);
    gxutil_set_projection(ortho, GX_ORTHOGRAPHIC);
    mathutil_mtxA_from_translate_xyz(0.0f, 0.0f, -0.1f);
    gxutil_load_mtxa();
    objput_set_color_mul(scale, scale, scale, 1.0f);
    avdisp_set_blend_factors(GX_BL_ONE, GX_BL_ONE);
    shift = -((f32)sign * (side_dot + lateral / 60.0f));
    mathutil_mtxA_from_scale_xyz(1.0 / (1.0 + 3.0 * fabs(shift)), 1.0f, 1.0f);
    if (shift > 0.0f) {
        offset = 0.0f;
    } else {
        offset = -(3.0f * shift);
    }
    /* inlined in the original: matrix A translated by (offset, 0, 0) */
    a = mathutil_scratch()->mtxa;
    a[0][3] = ppc_fmadds(a[0][0], offset, a[0][3]);
    a[1][3] = ppc_fmadds(a[1][0], offset, a[1][3]);
    a[2][3] = ppc_fmadds(a[2][0], offset, a[2][3]);
    gxutil_set_alpha_update(GX_FALSE);
    objput_set_z_mode(1, GX_LEQUAL, 0);
    mathutil_mtxA_to_mtx(mtx);
    objput_set_custom_tex_mtx(0, mtx);
    objput_draw_model(model);
    gxutil_set_alpha_update(GX_TRUE);
    objput_set_z_mode(1, GX_LEQUAL, 1);
    objput_set_color_mul(1.0f, 1.0f, 1.0f, 1.0f);
    avdisp_reset_blend_factors();
    gxutil_set_projectionv(proj);
}

/* Every point of the course list ColiCourse.points with flag 2 emits bg_lig.c's effect (main_rel
 * 0xD6C10) with size 6. */
/* @orig main_rel 0x000DCB10 */
static void bg_for_emitters_update(void) {
    ColiCoursePoint* point = g_coli_course->points;
    s32 i;

    for (i = 0; i < (s32)g_coli_course->point_count; i++) {
        if (point->flags & 2) {
            bg_smoke_spawn(point, 6.0f);
        }
        point++;
    }
}

/* BgFuncs.model_func: model list entries "FOR_EFF_HA01", "FOR_RENZ_FREA" (the sun's lens flare) and
 * "FOR_EFF_GRNLIG" (the glow). */
/* @orig main_rel 0x000DCB9C */
s32 bg_for_model_func(s32 index, void* item) {
    BgForWork* work = g_bg_work.work;

    switch (index) {
        case 0:
            work->leaf_model = ((GmaModelEntry*)item)->model;
            break;
        case 1:
            work->sun.flare_model = ((GmaModelEntry*)item)->model;
            break;
        case 2:
            work->glow_model = ((GmaModelEntry*)item)->model;
            break;
    }
    return 1;
}

/* BgFuncs.object_func: object list entry 0 is the sun ("FOR_SUN"), entries 1..4 the patrol lamps
 * "PATLAMP_A".."PATLAMP_D" (turning spot lights: white, red, white and red with flag 0x08000000). */
/* @orig main_rel 0x000DCBF4 */
s32 bg_for_object_func(s32 index, void* item) {
    BgForWork* work = g_bg_work.work;

    switch (index) {
        case 0:
            work->sun.obj = item;
            break;
        case 1:
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_ANIMATED;
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_WHITE;
            work->spots[work->spot_count].obj = item;
            work->spot_count++;
            if (work->spot_count >= BG_FOR_SPOT_MAX) {
                GAME_PANIC_AT("bg_for.c", 541, "SPOT LIGHT OVER!");
            }
            break;
        case 2:
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_ANIMATED;
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_RED;
            work->spots[work->spot_count].obj = item;
            work->spot_count++;
            if (work->spot_count >= BG_FOR_SPOT_MAX) {
                GAME_PANIC_AT("bg_for.c", 548, "SPOT LIGHT OVER!");
            }
            break;
        case 3:
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_ANIMATED;
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_WHITE;
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_NO_BEAM;
            work->spots[work->spot_count].obj = item;
            work->spot_count++;
            if (work->spot_count >= BG_FOR_SPOT_MAX) {
                GAME_PANIC_AT("bg_for.c", 556, "SPOT LIGHT OVER!");
            }
            break;
        case 4:
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_ANIMATED;
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_RED;
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_NO_BEAM;
            work->spots[work->spot_count].obj = item;
            work->spot_count++;
            if (work->spot_count >= BG_FOR_SPOT_MAX) {
                GAME_PANIC_AT("bg_for.c", 564, "SPOT LIGHT OVER!");
            }
            break;
    }
    return 1;
}

/* The defaults of a fixed camera: eye (0, 0, 10) looking at the origin, up +y, 55 degrees, near 0.1,
 * far 90000. */
/* @orig main_rel 0x000DCE60 */
void fix_camera_init(FixCamera* cam, f32 aspect) {
    const Vec eye = {0.0f, 0.0f, 10.0f};
    const Vec at = {0.0f, 0.0f, 0.0f};
    const Vec up = {0.0f, 1.0f, 0.0f};

    cam->eye = eye;
    cam->at = at;
    cam->up = up;
    cam->fovy = 55.0f;
    cam->aspect = aspect;
    cam->near_z = 0.1f;
    cam->far_z = 90000.0f;
}

/* The event "FixCameraExec" (argument: the FixCamera): sets the perspective and makes the view matrix
 * (kept in the camera and in matrix B), keeping the one of the frame before. */
/* @orig main_rel 0x000DCED0 */
void fix_camera_exec(void* arg) {
    FixCamera* cam = arg;

    mathutil_mtxA_push();
    cam->view_eye = cam->eye;
    mathutil_mtx_copy(cam->view, cam->prev_view);
    prog_set_perspective(cam->fovy, cam->aspect, cam->near_z, cam->far_z);
    mathutil_mtxA_from_lookat_up(&cam->eye, &cam->up, &cam->at);
    mathutil_mtxA_to_mtx(cam->view);
    mathutil_mtxA_to_mtxB();
    mathutil_mtxA_pop();
}

/* Places g_fix_camera. */
/* @orig main_rel 0x000DCF54 */
void fix_camera_set(const Vec* eye, const Vec* at, const Vec* up) {
    g_fix_camera.eye = *eye;
    g_fix_camera.at = *at;
    g_fix_camera.up = *up;
}
