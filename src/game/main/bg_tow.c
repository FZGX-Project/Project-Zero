/* bg_tow.c - background 15 (Aeropolis; entry 15 of background.c's function table): the lit windows of the towers
 * (model "WINDOW01" at every "WINDOW01" scene object, its two texture matrices scrolled per object from a random
 * start) and the searchlight ("SEARCH01" with its "SEARCH_ARM01" / "SEARCH_ARM02" / "FLASH01" parts) that points
 * ahead of the machine of each screen and is drawn again (with the flash) at every "SCAMPOINT01" object.
 * The objects drawn here are flagged 0x80000000 (ColiObject.flags) so that bg_objects_draw skips them in the
 * default pass.
 *
 * main_rel 0x153988-0x154707, .rodata 0xD508-0xD597, .data 0x46408 (assert strings). See bg_tow.h. */
/* Subsystem document: docs/game/courses.md */
/* clang-format off */
#include "game.h"
#include "main/bg_tow.h"
#include "main/background.h"
#include "main/camera.h"
#include "main/car.h"
#include "main/font.h"
#include "main/stcoli.h"
#include "dol/avload.h"
#include "dol/avsystem.h"
#include "dol/gxutil.h"
#include "dol/mathutil.h"
#include "dol/mathutil_ext.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/bg_interp.h"
/* clang-format on */

/* Object list indices (s_bg_tow_object_names of background.c) and model list index. */
#define BG_TOW_OBJ_WINDOW 0
#define BG_TOW_OBJ_SEARCH 1
#define BG_TOW_OBJ_SEARCH_ARM1 2
#define BG_TOW_OBJ_SEARCH_ARM2 3
#define BG_TOW_OBJ_SCAMPOINT 4
#define BG_TOW_OBJ_FLASH 5
#define BG_TOW_OBJ_NUM 6
#define BG_TOW_MODEL_WINDOW 0

/* ColiObject.flags: drawn by bg_tow.c, not by the default object pass. */
#define BG_TOW_OBJ_FLAG_OWN_DRAW 0x80000000u

static void bg_tow_windows_init(BgTowWork* work);
static void bg_tow_windows_update(BgTowWork* work);
static void bg_tow_windows_draw(BgTowWork* work);
static void bg_tow_search_init(BgTowWork* work);
static void bg_tow_search_update(BgTowWork* work);
static void bg_tow_search_draw(BgTowWork* work);
static void bg_tow_search_draw_at(BgTowWork* work, const Vec* offset, Mtx rot, s32 with_flash);

/* The game's random numbers (the original steps g_rand_seed inline). */
static inline s32 bg_tow_rand(void) {
    g_rand_seed = g_rand_seed * 0x676A4B6Bu + 0x33CBu;
    return (s32)((g_rand_seed >> 16) & 0x7FFF);
}

/* BgFuncs.load (nothing to do). */
/* @orig main_rel 0x00153988 */
void bg_tow_load(void) {}

/* BgFuncs.init: clears the window and searchlight lists, then registers the scene objects
 * (bg_tow_object_func). */
/* @orig main_rel 0x0015398C */
void bg_tow_init(void) {
    BgTowWork* work = g_bg_work.work;

    bg_tow_windows_init(work);
    bg_tow_search_init(work);
    bg_init_objects();
}

/* BgFuncs.pre_update: selects every screen once (nothing else). */
/* @orig main_rel 0x001539D0 */
void bg_tow_pre_update(void) {
    s32 count = camera_get_view_num();
    s32 i;

    for (i = 0; i < count; i++) {
        camera_set_view((u8)i);
        camera_reset_viewport((u8)i);
    }
}

/* BgFuncs.update: the scene object animations, the searchlight per screen (each call updates every screen, so
 * with several screens it runs once per screen and screen), then the windows. */
/* @orig main_rel 0x00153A28 */
void bg_tow_update(void) {
    BgTowWork* work = g_bg_work.work;
    s32 count;
    s32 i;

    bg_screen_bit();
    bg_objects_animate_all();
    count = camera_get_view_num();
    for (i = 0; i < count; i++) {
        camera_set_view((u8)i);
        bg_tow_search_update(work);
        camera_reset_viewport((u8)i);
    }
    bg_tow_windows_update(work);
}

/* BgFuncs.free (nothing to do). */
/* @orig main_rel 0x00153AAC */
void bg_tow_free(void) {}

/* BgFuncs.draw: the windows, the searchlight, then the other scene objects. */
/* @orig main_rel 0x00153AB0 */
void bg_tow_draw(void) {
    BgTowWork* work = g_bg_work.work;

    bg_tow_windows_draw(work);
    bg_tow_search_draw(work);
    bg_draw_objects_default();
}

/* BgFuncs.unused_18, which nothing calls (empty). */
/* @orig main_rel 0x00153AF4 */
void bg_tow_unused_hook(void) {}

/* Empties the window list (the loop clears the entries in use, none after the count is reset). */
/* @orig main_rel 0x00153AF8 */
static void bg_tow_windows_init(BgTowWork* work) {
    s32 i;

    work->window_count = 0;
    for (i = 0; i < work->window_count; i++) {
        work->windows[i] = NULL;
    }
}

/* port: frame interpolation (presentation only; the game never reads it): the main-loop pass of the last
 * bg_tow_windows_update (bg_tow_window_interp_scroll). Bookkeeping: it must run in every update, also with
 * interpolation off. */
static u32 s_bg_tow_windows_interp_loop = 0xFFFFFFFFu;

/* Scrolls the window textures (see BgTowWork). */
/* @orig main_rel 0x00153B24 */
static void bg_tow_windows_update(BgTowWork* work) {
    s32 i;

    s_bg_tow_windows_interp_loop = g_main_loop_count; /* port: (above) */
    for (i = 0; i < work->window_count; i++) {
        work->window_s[i] = work->window_s[i] - 0.15f;
        if (work->window_s[i] <= -0.95f) {
            work->window_row[i]++;
            work->window_s[i] = 0.031f;
        }
        work->window_t[i] = 0.005f + -0.032f * (f32)work->window_row[i];
        if (work->window_t[i] <= -0.923f) {
            work->window_s[i] = -0.95f;
            work->window_t[i] = -0.923f;
            work->window_row[i] = (s32)((work->window_t[i] - 0.005f) / -0.032f);
        }
        if (work->window_t[i] == -0.923f) {
            work->window_t1[i] = work->window_t1[i] + 0.032f; /* the original subtracts -0.032 */
            if (work->window_t1[i] > 1.0f) {
                work->window_t1[i] = 0.0f;
                work->window_s[i] = 0.031f;
                work->window_t[i] = 0.005f;
                work->window_row[i] = (s32)((work->window_t[i] - 0.005f) / -0.032f);
            }
        }
    }
}

/* port: frame interpolation (docs/FRAMERATE.md "Tags (0.2.0)"): the change per game frame of the window's texture
 * matrices (bg_tow_windows_update): along a row s moves by -0.15 (a new row starts at the right: the change before
 * that jump); at the last row t1 moves by 0.032 while s and t stay. Nothing when the update did not run in this
 * main-loop pass (paused; bg_update skips it with 3 or 4 screens). Nothing while interpolation is off (fixed 60:
 * GXPortInterpActive). */
static void bg_tow_window_interp_scroll(const BgTowWork* work, s32 i) {
    f32 ds = 0.0f;
    f32 dt1 = 0.0f;

    if (!GXPortInterpActive()) {
        return;
    }
    if (s_bg_tow_windows_interp_loop == g_main_loop_count) {
        if (work->window_t[i] == -0.923f) {
            dt1 = 0.032f;
        } else {
            ds = -0.15f;
        }
    }
    GXPortInterpTexScroll(bg_interp_custom_tex_mtx(0), ds, 0.0f);
    GXPortInterpTexScroll(bg_interp_custom_tex_mtx(1), 0.0f, dt1);
}

/* Draws model "WINDOW01" at every window object in a background area the camera sees (or in all of them,
 * area_mask 0xFFFFFFFF), moved by the model's bounding sphere centre, with the object's scale and its two texture
 * matrices. */
/* @orig main_rel 0x00153C60 */
static void bg_tow_windows_draw(BgTowWork* work) {
    ColiObject* obj;
    Mtx tex_mtx1;
    Mtx tex_mtx0;
    s32 i;

    for (i = 0; i < work->window_count; i++) {
        obj = work->windows[i];
        if (obj->area_mask != 0xFFFFFFFFu && !(obj->area_mask & g_bg_work.area_mask)) {
            continue;
        }
        mathutil_mtxA_from_mtxB_mult_mtx(work->window_mtx[i]);
        mathutil_mtxA_scale(&obj->scale);
        mathutil_mtxA_translate(&work->window_model->center);
        gxutil_load_mtxa();
        mathutil_mtx_from_identity(tex_mtx0);
        tex_mtx0[0][3] = work->window_s[i];
        tex_mtx0[1][3] = work->window_t[i];
        objput_set_custom_tex_mtx(0, tex_mtx0);
        mathutil_mtx_from_identity(tex_mtx1);
        tex_mtx1[1][3] = work->window_t1[i];
        objput_set_custom_tex_mtx(1, tex_mtx1);
        bg_tow_window_interp_scroll(work, i); /* port: (above) */
        objput_draw_model_sorted(work->window_model);
    }
    GXPortInterpTexScrollEnd(); /* port: (above) */
}

/* Clears the searchlight state. */
/* @orig main_rel 0x00153D48 */
static void bg_tow_search_init(BgTowWork* work) { mem_set_fast(&work->search, 0, sizeof(BgTowSearch)); }

/* For every screen (if there is a searchlight): the point the light aims at is 200 ahead along the course and
 * 50 above the machine of the screen (without a machine (0, 50, 200), and the light's rotation is the identity);
 * the light's target follows it by a tenth of the distance per call, at most 5. The light's rotation looks from
 * the machine at the target. */
/* @orig main_rel 0x00153D74 */
static void bg_tow_search_update(BgTowWork* work) {
    BgTowSearch* search = &work->search;
    Vec eye;
    Vec step;
    f32 len;
    f32 scale;
    s32 count;
    s32 i;
    s16 car;

    if (search->light == NULL) {
        return;
    }
    count = camera_get_view_num();
    for (i = 0; i < count; i++) {
        camera_set_view((u8)i);
        car = camera_get_current_target();
        if (car == -1) {
            eye = (Vec){0.0f, 0.0f, 0.0f};
            search->car_dir[i] = (Vec){0.0f, 0.0f, 1.0f};
            search->car_up[i] = (Vec){0.0f, 1.0f, 0.0f};
            search->course_fwd[i] = (Vec){0.0f, 0.0f, 1.0f};
            search->goal[i] = (Vec){0.0f, 0.0f, 0.0f};
            mathutil_mtx_from_identity(search->car_rot[i]);
            mathutil_mtx_from_identity(search->light_rot[i]);
        } else {
            /* car_dir = minus column 2 and car_up = column 1 of the machine's orientation, car_rot = the orientation
             * without translation. light_rot = the inverse of the mathutil_mtxA_from_lookat_up matrix from the
             * machine towards target[i] before this call's step below, its translation zeroed before the inverse. */
            mathutil_mtxA_push();
            car_get_pos(car, &eye);
            car_get_orientation(car, g_mtxa);
            g_mtxa[0][3] = 0.0f;
            g_mtxa[1][3] = 0.0f;
            g_mtxa[2][3] = 0.0f;
            search->car_dir[i].x = -g_mtxa[0][2];
            search->car_dir[i].y = -g_mtxa[1][2];
            search->car_dir[i].z = -g_mtxa[2][2];
            search->car_up[i].x = g_mtxa[0][1];
            search->car_up[i].y = g_mtxa[1][1];
            search->car_up[i].z = g_mtxa[2][1];
            mathutil_mtxA_to_mtx(search->car_rot[i]);
            car_get_course_forward(car, &search->course_fwd[i]);
            mathutil_mtxA_from_lookat_up(&eye, &search->car_up[i], &search->target[i]);
            g_mtxa[0][3] = 0.0f;
            g_mtxa[1][3] = 0.0f;
            g_mtxa[2][3] = 0.0f;
            mathutil_mtxA_invert();
            mathutil_mtxA_to_mtx(search->light_rot[i]);
            mathutil_mtxA_pop();
        }
        /* goal = eye + 200 x course_fwd + 50 x car_up (eye = the machine's position, the origin without one);
         * target moves by a tenth of goal - target, a step longer than 5 shortened to 5. */
        search->goal[i].x = eye.x + search->course_fwd[i].x * 200.0f + search->car_up[i].x * 50.0f;
        search->goal[i].y = eye.y + search->course_fwd[i].y * 200.0f + search->car_up[i].y * 50.0f;
        search->goal[i].z = eye.z + search->course_fwd[i].z * 200.0f + search->car_up[i].z * 50.0f;
        step.x = 0.1f * (search->goal[i].x - search->target[i].x);
        step.y = 0.1f * (search->goal[i].y - search->target[i].y);
        step.z = 0.1f * (search->goal[i].z - search->target[i].z);
        len = mathutil_sqrt(ppc_len2(step.x, step.y, step.z));
        if (len > 5.0f) {
            scale = 5.0f / len;
            step.x = step.x * scale;
            step.y = step.y * scale;
            step.z = step.z * scale;
        }
        search->target[i].x = search->target[i].x + step.x;
        search->target[i].y = search->target[i].y + step.y;
        search->target[i].z = search->target[i].z + step.z;
    }
}

/* Draws the searchlight of the screen being drawn (moved by its target, without the flash), then a copy with
 * the flash at every "SCAMPOINT01" object. */
/* @orig main_rel 0x001540B0 */
static void bg_tow_search_draw(BgTowWork* work) {
    BgTowSearch* search = &work->search;
    u8 view = camera_get_current_view();
    Vec offset;
    s32 i;

    bg_tow_search_draw_at(work, &search->target[view], search->light_rot[view], 0);
    for (i = 0; i < search->scampoint_count; i++) {
        offset = (Vec){0.0f, 0.0f, 0.0f};
        bg_tow_search_draw_at(work, &offset, search->scampoint_mtx[i], 1);
    }
}

/* Draws copies of the searchlight objects (flag BG_TOW_OBJ_FLAG_OWN_DRAW cleared) moved by `offset`: the light
 * rotated by `rot` about its position, the parts (the flash parts only `with_flash`) at their places turned by
 * `rot` about the light, then by their own rotation. */
/* @orig main_rel 0x00154164 */
static void bg_tow_search_draw_at(BgTowWork* work, const Vec* offset, Mtx rot, s32 with_flash) {
    BgTowSearch* search = &work->search;
    ColiObject objs[1 + BG_TOW_SEARCH_PART_MAX];
    Mtx mtx;
    ColiObject* part;
    s32 i;

    if (search->light == NULL) {
        return;
    }
    objs[0] = *search->light;
    objs[0].flags &= ~BG_TOW_OBJ_FLAG_OWN_DRAW;
    objs[0].pos.x = objs[0].pos.x + offset->x;
    objs[0].pos.y = objs[0].pos.y + offset->y;
    objs[0].pos.z = objs[0].pos.z + offset->z;
    mathutil_mtxA_from_translate(&objs[0].pos);
    mathutil_mtxA_mult_right(rot);
    mathutil_mtxA_scale(&objs[0].scale);
    mathutil_mtxA_to_mtx(mtx);
    /* port: frame interpolation (docs/FRAMERATE.md "Tags (0.2.0)"): the light that follows the machine (the copies at
     * the "SCAMPOINT01"s stand still) */
    if (with_flash == 0) {
        GXPortInterpObjectEx(BG_INTERP_ID_TOW_SEARCH, search->light, mtx, NULL, 0);
    }
    bg_objects_draw(&objs[0], 0, 0, mtx);
    for (i = 0; i < search->part_count; i++) {
        if (with_flash == 0 && search->part_is_flash[i] != 0) {
            continue;
        }
        part = &objs[i + 1];
        *part = *search->parts[i];
        part->flags &= ~BG_TOW_OBJ_FLAG_OWN_DRAW;
        part->pos.x = part->pos.x + offset->x;
        part->pos.y = part->pos.y + offset->y;
        part->pos.z = part->pos.z + offset->z;
        mathutil_mtxA_from_translate(&objs[0].pos);
        mathutil_mtxA_mult_right(rot);
        mathutil_mtxA_translate_neg(&objs[0].pos);
        mathutil_mtxA_translate(&part->pos);
        mathutil_mtxA_rotate_z(part->rot[2]);
        mathutil_mtxA_rotate_y(part->rot[1]);
        mathutil_mtxA_rotate_x(part->rot[0]);
        mathutil_mtxA_scale(&part->scale);
        mathutil_mtxA_to_mtx(mtx);
        if (with_flash == 0) {
            GXPortInterpObjectEx(BG_INTERP_ID_TOW_SEARCH, search->parts[i], mtx, NULL, 0); /* port: (above) */
        }
        bg_objects_draw(part, 0, 0, mtx);
    }
    GXPortInterpObjectEnd(); /* port: (above) */
}

/* BgItemFunc of the model list: keeps model "WINDOW01" (item: GmaModelEntry*). */
/* @orig main_rel 0x001543E8 */
s32 bg_tow_model_func(s32 index, void* item) {
    BgTowWork* work = g_bg_work.work;
    GmaModelEntry* entry = item;

    if (index == BG_TOW_MODEL_WINDOW) {
        work->window_model = entry->model;
    }
    return 1;
}

/* BgItemFunc of the object list (item: ColiObject*): keeps the windows (random start of their texture scroll,
 * placement matrix), the searchlight and its parts (all drawn by this file) and the rotations of the
 * "SCAMPOINT01" objects. */
/* @orig main_rel 0x00154410 */
s32 bg_tow_object_func(s32 index, void* item) {
    BgTowWork* work = g_bg_work.work;
    ColiObject* obj = item;
    BgTowSearch* search;

    switch (index) {
        /* A window gets BG_TOW_OBJ_FLAG_OWN_DRAW, its scroll start s = -0.95 + 0.981 r and t = 0.005 - 0.928 r (r =
         * bg_tow_rand() / 32767, two draws), row = (t - 0.005) / -0.032 truncated, t1 = 0, and the matrix
         * translate(pos) rotate_z rotate_y rotate_x. OSPanic when window_count reaches BG_TOW_WINDOW_MAX. */
        case BG_TOW_OBJ_WINDOW:
            obj->flags |= BG_TOW_OBJ_FLAG_OWN_DRAW;
            work->windows[work->window_count] = obj;
            work->window_s[work->window_count] = -0.95f + 0.981f * ((f32)bg_tow_rand() / 32767.0f);
            work->window_t[work->window_count] = 0.005f + -0.928f * ((f32)bg_tow_rand() / 32767.0f);
            work->window_row[work->window_count] = (s32)((work->window_t[work->window_count] - 0.005f) / -0.032f);
            work->window_t1[work->window_count] = 0.0f;
            mathutil_mtxA_from_translate(&obj->pos);
            mathutil_mtxA_rotate_z(obj->rot[2]);
            mathutil_mtxA_rotate_y(obj->rot[1]);
            mathutil_mtxA_rotate_x(obj->rot[0]);
            mathutil_mtxA_to_mtx(work->window_mtx[work->window_count]);
            work->window_count++;
            if (work->window_count >= BG_TOW_WINDOW_MAX) {
                GAME_PANIC_AT("bg_tow.c", 482, "WINDOW NUM OVER!");
            }
            break;
        /* The searchlight, its arm objects (ARM1, ARM2) and flash get BG_TOW_OBJ_FLAG_OWN_DRAW and are kept (the
         * parts, with part_is_flash 1 for the flash); OSPanic when part_count reaches BG_TOW_SEARCH_PART_MAX. */
        case BG_TOW_OBJ_SEARCH:
            obj->flags |= BG_TOW_OBJ_FLAG_OWN_DRAW;
            work->search.light = obj;
            break;
        case BG_TOW_OBJ_SEARCH_ARM1:
        case BG_TOW_OBJ_SEARCH_ARM2:
        case BG_TOW_OBJ_FLASH:
            search = &work->search;
            obj->flags |= BG_TOW_OBJ_FLAG_OWN_DRAW;
            search->parts[search->part_count] = obj;
            if (index == BG_TOW_OBJ_FLASH) {
                search->part_is_flash[search->part_count] = 1;
            } else {
                search->part_is_flash[search->part_count] = 0;
            }
            search->part_count++;
            if (search->part_count >= BG_TOW_SEARCH_PART_MAX) {
                GAME_PANIC_AT("bg_tow.c", 510, "BG_TOW_SEARCH OTHER NUM OVER\n");
            }
            break;
        /* SCAMPOINT01: only its matrix translate(pos) rotate_z rotate_y rotate_x is kept; OSPanic when
         * scampoint_count reaches BG_TOW_SCAMPOINT_MAX. */
        case BG_TOW_OBJ_SCAMPOINT:
            search = &work->search;
            mathutil_mtxA_from_translate(&obj->pos);
            mathutil_mtxA_rotate_z(obj->rot[2]);
            mathutil_mtxA_rotate_y(obj->rot[1]);
            mathutil_mtxA_rotate_x(obj->rot[0]);
            mathutil_mtxA_to_mtx(search->scampoint_mtx[search->scampoint_count]);
            search->scampoint_count++;
            if (search->scampoint_count >= BG_TOW_SCAMPOINT_MAX) {
                GAME_PANIC_AT("bg_tow.c", 527, "BG_TOW_SCAMPOINT01 NUM OVER!");
            }
            break;
        default:
            break;
    }
    return 1;
}
