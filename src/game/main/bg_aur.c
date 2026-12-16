/* bg_aur.c - background id 16 (models bg/bg_ele; entry 16 of background.c's function table): spot
 * lights, sparks thrown from points of the course and elevators that start to move late in the race.
 *
 * The second part of this file (from jpeg_decode_image on, main_rel 0x151AF0-0x153987) is the source file
 * that follows bg_aur.c in main.rel. Its name is not known (no string survives): it has its own float
 * pool (.rodata 0xD4F8 / 0xD500, after its colour table 0xD048) and .bss (0x8ED88-0x8ED8F). It is kept
 * here until its name is known. */
/* Subsystem document: docs/game/courses.md */
/* clang-format off */
#include "game.h"
#include "main/bg_aur.h"
#include "main/archive.h"
#include "main/background.h"
#include "main/bg_common.h"
#include "main/car.h"
#include "main/effect.h"
#include "main/prog.h"
#include "main/spline.h"
#include "main/stcoli.h"
#include "jpeg/jpeg.h"
#include "dol/avdisp_mat.h"
#include "dol/mathutil.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/camera.h"
#include "main/game_c.h"
#include "main/bg_interp.h"
/* clang-format on */

/* ColiObject.flags bit the elevators toggle: bg_objects_draw (background.c) does not draw an object with it. */
#define BG_AUR_OBJ_HIDDEN 0x80000000u

static void bg_aur_sparks_update(void);
static void bg_aur_spark_spawn(const Vec* pos, Vec* dir);
static void bg_aur_spots_init(BgAurWork* work);
static void bg_aur_spots_free(BgAurWork* work);
static void bg_aur_spots_update(BgAurWork* work, u32 screen);
static void bg_aur_spots_draw(BgAurWork* work, u32 screen);
static void bg_aur_elev_init(BgAurWork* work);
static void bg_aur_elev_reset(BgAurWork* work);
static void bg_aur_elev_update(BgAurWork* work);
static void bg_aur_elev_restore(BgAurWork* work);

/* The game's random numbers (the original steps g_rand_seed inline). */
static inline s32 bg_aur_rand(void) {
    g_rand_seed = g_rand_seed * 0x676A4B6Bu + 0x33CBu;
    return (s32)((g_rand_seed >> 16) & 0x7FFF);
}

/* Sets the scroll speed along t of texture layer `layer` of a scene object, if the object has one. */
static inline void bg_aur_set_scroll_v(ColiObject* obj, s32 layer, f32 v) {
    if (obj->prev != NULL && obj->prev->scrolls[layer] != NULL) {
        ColiObjectScroll* scroll = obj->prev->scrolls[layer];

        scroll->v = v;
    }
}

/* BgFuncs.load: the objects registered from now on keep their starting position (bg_aur_object_func). */
/* @orig main_rel 0x00150500 */
void bg_aur_load(void) {
    BgAurWork* work = g_bg_work.work;

    work->initialized = 0;
}

/* BgFuncs.init: registers the scene objects (background.c calls bg_aur_object_func for them), then sets up
 * the spot lights and the elevators. */
/* @orig main_rel 0x00150518 */
void bg_aur_init(void) {
    BgAurWork* work = g_bg_work.work;

    work->spot_count = 0;
    work->elev_count = 0;
    bg_init_objects();
    bg_aur_spots_init(work);
    bg_aur_elev_init(work);
    work->initialized = 1;
}

/* BgFuncs.pre_update (nothing to do). */
/* @orig main_rel 0x00150570 */
void bg_aur_pre_update(void) {}

/* BgFuncs.free: releases the spot lights and puts the elevator objects back where they started. */
/* @orig main_rel 0x00150574 */
void bg_aur_free(void) {
    BgAurWork* work = g_bg_work.work;

    bg_aur_spots_free(work);
    bg_aur_elev_restore(work);
}

/* BgFuncs.update. */
/* @orig main_rel 0x001505B4 */
void bg_aur_update(void) {
    BgAurWork* work = g_bg_work.work;

    bg_objects_animate_all();
    bg_aur_spots_update(work, bg_screen_bit());
    bg_aur_sparks_update();
    bg_aur_elev_update(work);
}

/* BgFuncs.draw. */
/* @orig main_rel 0x00150608 */
void bg_aur_draw(void) {
    BgAurWork* work = g_bg_work.work;

    bg_draw_objects_default();
    bg_aur_spots_draw(work, bg_screen_bit());
}

/* BgFuncs.unused_18, which nothing calls (empty). */
/* @orig main_rel 0x00150650 */
void bg_aur_unused_hook(void) {}

/* port: frame interpolation (bg_interp.h, presentation only): TRUE for the scene objects the elevators move up or down
 * (background.c tags them). */
BOOL bg_aur_interp_moves(const ColiObject* obj) {
    const BgAurWork* work = g_bg_work.work;
    s32 i;

    if (g_bg_work.bg_id != 16 || work == NULL) {
        return FALSE;
    }
    for (i = 0; i < work->elev_count && i < BG_AUR_ELEV_MAX; i++) {
        if (work->elevs[i].obj == obj && (work->elevs[i].kind_up || work->elevs[i].kind_down)) {
            return TRUE;
        }
    }
    return FALSE;
}

/* port: frame interpolation (presentation only; the game never reads it): the main-loop pass of the last
 * bg_aur_elev_update (bg_aur_interp_scroll_v). Bookkeeping: it must run in every update, also with interpolation
 * off. */
static u32 s_bg_aur_elev_interp_loop = 0xFFFFFFFFu;

/* port: frame interpolation (bg_interp.h): while the elevators move, the texture scroll speeds of kinds down and 7 are
 * rewritten every frame so that speed * time gives the wanted offset (bg_aur_elev_update): the change of texture layer
 * `layer` along t per game frame is then the elevator's scroll speed (0 when bg_aur_elev_update did not run in this
 * main-loop pass: paused, or bg_update skipped the background's update). */
BOOL bg_aur_interp_scroll_v(const ColiObject* obj, s32 layer, f32* dv) {
    const BgAurWork* work = g_bg_work.work;
    s32 i;

    if (g_bg_work.bg_id != 16 || work == NULL || !work->elev_moving || layer < 0 || layer > 2) {
        return FALSE;
    }
    for (i = 0; i < work->elev_count && i < BG_AUR_ELEV_MAX; i++) {
        const BgAurElev* elev = &work->elevs[i];

        if (elev->obj == obj && (elev->kind_down || elev->kind_7)) {
            *dv = s_bg_aur_elev_interp_loop == g_main_loop_count ? elev->scroll_speed[layer] : 0.0f;
            return TRUE;
        }
    }
    return FALSE;
}

/* Sparks: every point of the course list ColiCourse.points starts, at random (1 in 70 per frame), a
 * burst of 20..30 frames during which it throws sparks downwards. Not in race state 40 (game_get_race_state). */
/* @orig main_rel 0x00150654 */
static void bg_aur_sparks_update(void) {
    BgAurWork* work = g_bg_work.work;
    const ColiCoursePoint* point;
    s32* timer;
    s32 i;

    if ((s16)game_get_race_state() == 40) {
        return;
    }
    timer = work->spark_timer;
    point = g_coli_course->points;
    for (i = 0; i < (s32)g_coli_course->point_count; i++) {
        if (bg_aur_rand() % 70 == 0) {
            *timer = (s16)(s32)(20.0f + 10.0f * ((f32)bg_aur_rand() / 32767.0f));
        }
        if (*timer != 0) {
            Vec dir = {0.0f, -1.0f, 0.0f};

            (*timer)--;
            bg_aur_spark_spawn(&point->pos, &dir);
        }
        timer++;
        point++;
    }
}

/* Throws two sparks (effect kind 15) from `pos` along `dir` (which it rescales to a random speed). Only
 * where the camera sees it; far away only every second or third frame. */
/* @orig main_rel 0x001507C4 */
static void bg_aur_spark_spawn(const Vec* pos, Vec* dir) {
    Vec view;
    Effect effect;
    f32 size;
    f32 rnd_life;
    f32 rnd_speed;
    f32 color;
    u8 n;

    mathutil_mtxA_from_mtxB();
    if (view_frustum_test_sphere(pos, 10.0f) == 0) {
        return;
    }
    mathutil_mtxA_tf_point(pos, &view);
    if (view.z > -1.1920929e-07f) {
        return;
    }
    size = 2400.0f / (-view.z * prog_get_tan_half_fovy());
    if (size < 10.0f) {
        if ((u32)g_frame_counter % 3 != 0) {
            return;
        }
    } else if (size < 50.0f) {
        if ((u32)g_frame_counter & 1) {
            return;
        }
    }
    memset(&effect, 0, sizeof(effect));
    effect.flags |= EFFECT_FLAG_SPARK_NO_GROUND;
    effect.kind = EFFECT_KIND_SPARK;
    effect.screen_mask = 0xFFFF;
    for (n = 2; n != 0; n--) {
        effect.pos.x = pos->x;
        effect.pos.y = pos->y;
        effect.pos.z = pos->z;
        effect.prev_pos = effect.pos;
        rnd_life = (f32)bg_aur_rand() / 32767.0f;
        rnd_speed = (f32)bg_aur_rand() / 32767.0f;
        effect.life = (s32)(0.5f * (60.0f * (0.2f + 0.8f * rnd_life)));
        mathutil_vec_set_len(dir, dir, 10.0f * (0.7f + 0.3f * rnd_speed));
        effect.vel.x = dir->x;
        effect.vel.y = dir->y;
        effect.vel.z = dir->z;
        /* a random spread of +-3.5, computed in double precision like the original (0.5 is a double) */
        effect.vel.x = (f32)(effect.vel.x + 7.0f * ((f32)bg_aur_rand() / 32767.0f - 0.5));
        effect.vel.y = (f32)(effect.vel.y + 7.0f * ((f32)bg_aur_rand() / 32767.0f - 0.5));
        effect.vel.z = (f32)(effect.vel.z + 7.0f * ((f32)bg_aur_rand() / 32767.0f - 0.5));
        color = 0.8f + 0.2f * ((f32)bg_aur_rand() / 32767.0f);
        effect.color_b = 0.0f;
        effect.color_g = (102.0f * color) / 255.0f;
        effect.color_r = (255.0f * (0.5f * (1.0f + color))) / 255.0f;
        effect.pos.x -= effect.vel.x;
        effect.pos.y -= effect.vel.y;
        effect.pos.z -= effect.vel.z;
        effect.drag = 0.0005f * ((f32)bg_aur_rand() / 32767.0f);
        effect.drag_target = 0.003f;
        effect_spawn(&effect);
    }
}

/* Sets up each of the work's spot_count spot lights: peek_count 1, then bg_spot_init. */
/* @orig main_rel 0x00150C8C */
static void bg_aur_spots_init(BgAurWork* work) {
    BgSpotLight* spot = work->spots;
    s32 n;

    for (n = work->spot_count; n > 0; n--) {
        spot->peek_count = 1;
        bg_spot_init(spot);
        spot++;
    }
}

/* Frees each of the work's spot_count spot lights (bg_spot_free). */
/* @orig main_rel 0x00150CEC */
static void bg_aur_spots_free(BgAurWork* work) {
    BgSpotLight* spot = work->spots;
    s32 n;

    for (n = work->spot_count; n > 0; n--) {
        bg_spot_free(spot);
        spot++;
    }
}

/* Colours the spot lights (white ones blue-white, red ones red, the others pulsing with the frame
 * counter) and updates them for screen `screen`. */
/* @orig main_rel 0x00150D3C */
static void bg_aur_spots_update(BgAurWork* work, u32 screen) {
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
        bg_spot_update(spot, screen);
        spot++;
    }
}

/* Draws each of the work's spot_count spot lights for `screen` (bg_spot_draw). */
/* @orig main_rel 0x00150ED0 */
static void bg_aur_spots_draw(BgAurWork* work, u32 screen) {
    BgSpotLight* spot = work->spots;
    s32 n;

    for (n = work->spot_count; n > 0; n--) {
        bg_spot_draw(spot, screen);
        spot++;
    }
}

/* Starts the elevators stopped (elev_moving 0, elev_timer -1), then sets their travel and slots (bg_aur_elev_reset)
 * and puts their objects back (bg_aur_elev_restore). */
/* @orig main_rel 0x00150F30 */
static void bg_aur_elev_init(BgAurWork* work) {
    work->elev_moving = 0;
    work->elev_timer = -1;
    bg_aur_elev_reset(work);
    bg_aur_elev_restore(work);
}

/* The travel of the elevators and the starting state of every elevator slot (all of them, also the
 * unused ones). */
/* @orig main_rel 0x00150F74 */
static void bg_aur_elev_reset(BgAurWork* work) {
    BgAurElev* elev = work->elevs;
    s32 i;

    work->up_start = 12250.0f;
    work->up_end = 0.0f;
    work->down_start = 0.0f;
    work->down_end = -12250.0f;
    work->elev_accel_time = 300.0f;
    for (i = 0; i < BG_AUR_ELEV_MAX; i++) {
        ColiObject* obj = elev->obj;

        if (elev->kind_up) {
            elev->offset = work->up_start;
            elev->speed = 0.0f;
            elev->stopped = 0.0f;
            obj->flags |= BG_AUR_OBJ_HIDDEN;
        }
        if (elev->kind_down) {
            elev->offset = 0.0f;
            elev->speed = 0.0f;
            elev->stopped = 0.0f;
            elev->base_y = 0.0f;
        }
        if (elev->kind_down || elev->kind_7) {
            elev->scroll[0] = 0.0f;
            elev->scroll_speed[0] = 0.0f;
            elev->scroll[1] = 0.0f;
            elev->scroll_speed[1] = 0.0f;
            elev->scroll[2] = 0.0f;
            elev->scroll_speed[2] = 0.0f;
        }
        if (elev->kind_8) {
            obj->flags &= ~BG_AUR_OBJ_HIDDEN;
        }
        elev++;
    }
}

/* The elevators wait until the machine of the (only) screen has CarCourse.laps_done + 1 == 3 (its final lap?), then
 * 1000 frames more; then they move for up to 1000 frames: faster during the first elev_accel_time frames,
 * then slowing down towards their end. The textures of kind down and kind 7 objects scroll with them.
 * With more than one screen they never move. */
/* @orig main_rel 0x00151054 */
static void bg_aur_elev_update(BgAurWork* work) {
    BgAurElev* elev;
    ColiObject* obj;
    CarCourse* course;
    s32 count;
    s32 i;
    s16 car;
    f32 t;
    f32 speed;
    f32 approach;

    s_bg_aur_elev_interp_loop = g_main_loop_count; /* port: frame interpolation (bg_aur_interp_scroll_v) */
    if (work->elev_moving == 0 && work->elev_timer == -1) {
        count = camera_get_view_num();
        if (count == 1) {
            for (i = 0; i < count; i++) {
                camera_set_view(i);
                car = camera_get_current_target();
                if (car >= 0) {
                    course = car_get_course(car);
                    if (course != NULL && course->laps_done + 1 == 3) {
                        work->elev_timer = 0;
                        break;
                    }
                }
                camera_reset_viewport(i);
            }
        }
    }
    if (work->elev_moving == 0 && work->elev_timer != -1) {
        work->elev_timer++;
        if (work->elev_timer > 1000) {
            work->elev_moving = 1;
            work->elev_timer = -1;
        }
    }
    if (work->elev_moving != 0) {
        t = 1.0f + work->elev_time;
        work->elev_time = (t < 0.0f) ? 0.0f : ((t > 1000.0f) ? 1000.0f : t);
    }
    if (work->elev_moving != 0) {
        elev = work->elevs;
        for (i = 0; i < work->elev_count; i++) {
            obj = elev->obj;
            if (elev->kind_up || elev->kind_down) {
                if (work->elev_time < work->elev_accel_time) {
                    elev->speed = (-30.0f * work->elev_time) / work->elev_accel_time;
                } else {
                    speed = (-30.0f * work->elev_time) / work->elev_accel_time +
                            (15.0f * (work->elev_time - work->elev_accel_time)) / work->elev_accel_time;
                    approach = 0.0f;
                    if (elev->kind_up) {
                        approach = 0.01f * (work->up_end - elev->offset);
                    } else if (elev->kind_down) {
                        approach = 0.01f * (work->down_end - elev->offset);
                    }
                    elev->speed = (speed > approach) ? speed : approach;
                }
                if (elev->speed > 0.0f || elev->stopped != 0.0f) {
                    elev->speed = 0.0f;
                }
                if (elev->kind_up) {
                    t = elev->speed + elev->offset;
                    elev->offset = (t < work->up_end) ? work->up_end : ((t > work->up_start) ? work->up_start : t);
                    if (elev->offset == work->up_end) {
                        elev->stopped = 1.0f;
                    }
                } else if (elev->kind_down) {
                    t = elev->speed + elev->offset;
                    elev->offset =
                        (t < work->down_end) ? work->down_end : ((t > work->down_start) ? work->down_start : t);
                    if (elev->offset == work->down_end) {
                        elev->stopped = 1.0f;
                    }
                }
            }
            if (elev->kind_down || elev->kind_7) {
                if (elev->kind_down) {
                    if (work->elev_time < work->elev_accel_time) {
                        elev->scroll_speed[0] =
                            elev->scroll_base[0] - (elev->scroll_base[0] * work->elev_time) / work->elev_accel_time;
                    } else {
                        elev->scroll_speed[0] = 0.0f;
                    }
                    if (work->elev_time < work->elev_accel_time) {
                        elev->scroll_speed[1] =
                            elev->scroll_base[1] - (elev->scroll_base[1] * work->elev_time) / work->elev_accel_time;
                    } else {
                        elev->scroll_speed[1] = 0.0f;
                    }
                    if (work->elev_time < work->elev_accel_time) {
                        elev->scroll_speed[2] =
                            elev->scroll_base[2] - (elev->scroll_base[2] * work->elev_time) / work->elev_accel_time;
                    } else {
                        elev->scroll_speed[2] = 0.0f;
                    }
                }
                if (elev->kind_7) {
                    if (0.9f * work->elev_time < work->elev_accel_time) {
                        elev->scroll_speed[0] = elev->scroll_base[0];
                    } else {
                        t = elev->scroll_base[0] -
                            (elev->scroll_base[0] * (0.9f * work->elev_time - work->elev_accel_time)) /
                                work->elev_accel_time;
                        elev->scroll_speed[0] = (0.0f > t) ? 0.0f : t;
                    }
                    if (0.9f * work->elev_time < work->elev_accel_time) {
                        elev->scroll_speed[1] = elev->scroll_base[1];
                    } else {
                        t = elev->scroll_base[1] -
                            (elev->scroll_base[1] * (0.9f * work->elev_time - work->elev_accel_time)) /
                                work->elev_accel_time;
                        elev->scroll_speed[1] = (0.0f > t) ? 0.0f : t;
                    }
                    if (0.9f * work->elev_time < work->elev_accel_time) {
                        elev->scroll_speed[2] = elev->scroll_base[2];
                    } else {
                        t = elev->scroll_base[2] -
                            (elev->scroll_base[2] * (0.9f * work->elev_time - work->elev_accel_time)) /
                                work->elev_accel_time;
                        elev->scroll_speed[2] = (0.0f > t) ? 0.0f : t;
                    }
                }
                elev->scroll[0] += elev->scroll_speed[0];
                elev->scroll[1] += elev->scroll_speed[1];
                elev->scroll[2] += elev->scroll_speed[2];
                /* the model scrolls by speed * time: the speed that gives the wanted offset now */
                bg_aur_set_scroll_v(obj, 0, (60.0f * elev->scroll[0]) / g_bg_work.anim_time[0]);
                bg_aur_set_scroll_v(obj, 1, (60.0f * elev->scroll[1]) / g_bg_work.anim_time[0]);
                bg_aur_set_scroll_v(obj, 2, (60.0f * elev->scroll[2]) / g_bg_work.anim_time[0]);
            }
            if (elev->kind_up) {
                obj->flags &= ~BG_AUR_OBJ_HIDDEN;
            }
            if (elev->kind_8) {
                obj->flags |= BG_AUR_OBJ_HIDDEN;
            }
            elev++;
        }
    }
    for (i = 0; i < work->elev_count; i++) {
        /* empty in the original as well (its body was compiled out) */
    }
    elev = work->elevs;
    for (i = 0; i < work->elev_count; i++) {
        if (elev->kind_up || elev->kind_down) {
            elev->obj->pos.y = elev->base_y + elev->offset;
        }
        elev++;
    }
}

/* Stops the elevators and puts their objects back: kind up at their starting y (hidden), the texture
 * scroll speeds of kind down / 7 back to the model's own, kind 8 shown. */
/* @orig main_rel 0x00151668 */
static void bg_aur_elev_restore(BgAurWork* work) {
    BgAurElev* elev = work->elevs;
    s32 i;

    work->elev_moving = 0;
    work->elev_timer = -1;
    for (i = 0; i < work->elev_count; i++) {
        ColiObject* obj = elev->obj;

        if (elev->kind_up) {
            obj->pos.y = elev->base_y;
            obj->flags |= BG_AUR_OBJ_HIDDEN;
        }
        if (elev->kind_down || elev->kind_7) {
            bg_aur_set_scroll_v(obj, 0, 60.0f * elev->scroll_base[0]);
            bg_aur_set_scroll_v(obj, 1, 60.0f * elev->scroll_base[1]);
            bg_aur_set_scroll_v(obj, 2, 60.0f * elev->scroll_base[2]);
        }
        if (elev->kind_8) {
            obj->flags &= ~BG_AUR_OBJ_HIDDEN;
        }
        elev++;
    }
}

/* BgFuncs.model_func (no model needs anything). */
/* @orig main_rel 0x00151764 */
s32 bg_aur_model_func(s32 index, void* item) {
    (void)index;
    (void)item;
    return 1;
}

/* BgFuncs.object_func: registers the scene objects matching the background's object name patterns:
 * 0..3 spot lights (white, red, white / red with flag 0x08000000), 4..8 elevators and moving textures. */
/* @orig main_rel 0x0015176C */
s32 bg_aur_object_func(s32 index, void* item) {
    ColiObject* obj = item;
    BgAurWork* work;
    BgAurElev* elev;

    if (obj == NULL) {
        return 1;
    }
    work = g_bg_work.work;
    switch (index) {
        /* Patterns 0..3: the next spot light slot takes the object with BG_SPOT_FLAG_ANIMATED and the colour flag
         * (WHITE for 0 and 2, RED for 1 and 3), plus BG_SPOT_FLAG_NO_BEAM for 2 and 3; OSPanic when spot_count
         * reaches BG_AUR_SPOT_MAX. */
        case 0:
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_ANIMATED;
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_WHITE;
            work->spots[work->spot_count].obj = obj;
            work->spot_count++;
            if (work->spot_count >= BG_AUR_SPOT_MAX) {
                GAME_PANIC_AT("bg_aur.c", 1346, "SPOT LIGHT OVER!");
            }
            break;
        case 1:
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_ANIMATED;
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_RED;
            work->spots[work->spot_count].obj = obj;
            work->spot_count++;
            if (work->spot_count >= BG_AUR_SPOT_MAX) {
                GAME_PANIC_AT("bg_aur.c", 1353, "SPOT LIGHT OVER!");
            }
            break;
        case 2:
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_ANIMATED;
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_WHITE;
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_NO_BEAM;
            work->spots[work->spot_count].obj = obj;
            work->spot_count++;
            if (work->spot_count >= BG_AUR_SPOT_MAX) {
                GAME_PANIC_AT("bg_aur.c", 1361, "SPOT LIGHT OVER!");
            }
            break;
        case 3:
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_ANIMATED;
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_RED;
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_NO_BEAM;
            work->spots[work->spot_count].obj = obj;
            work->spot_count++;
            if (work->spot_count >= BG_AUR_SPOT_MAX) {
                GAME_PANIC_AT("bg_aur.c", 1369, "SPOT LIGHT OVER!");
            }
            break;
        /* Patterns 4..8: the next elevator slot takes the object (its mtx cleared) as kind_up (4, 5), kind_down (6),
         * kind_7 or kind_8; while work->initialized is 0 it also keeps the object's y and its texture scroll
         * speeds v / 60. OSPanic when elev_count reaches BG_AUR_ELEV_MAX. */
        case 4:
        case 5:
        case 6:
        case 7:
        case 8:
            elev = &work->elevs[work->elev_count];
            obj->mtx = NULL;
            elev->obj = obj;
            if (index == 4 || index == 5) {
                elev->kind_up = 1;
            } else if (index == 6) {
                elev->kind_down = 1;
            } else if (index == 7) {
                elev->kind_7 = 1;
            } else if (index == 8) {
                elev->kind_8 = 1;
            }
            if (work->initialized == 0) {
                elev->base_y = obj->pos.y;
                if (obj->prev != NULL && obj->prev->scrolls[0] != NULL) {
                    elev->scroll_base[0] = ((ColiObjectScroll*)obj->prev->scrolls[0])->v / 60.0f;
                }
                if (obj->prev != NULL && obj->prev->scrolls[1] != NULL) {
                    elev->scroll_base[1] = ((ColiObjectScroll*)obj->prev->scrolls[1])->v / 60.0f;
                }
                if (obj->prev != NULL && obj->prev->scrolls[2] != NULL) {
                    elev->scroll_base[2] = ((ColiObjectScroll*)obj->prev->scrolls[2])->v / 60.0f;
                }
            }
            work->elev_count++;
            if (work->elev_count >= BG_AUR_ELEV_MAX) {
                GAME_PANIC_AT("bg_aur.c", 1407, "ELEV STOP OVER! in bg_aur.c");
            }
            break;
        default:
            break;
    }
    return 1;
}

/* ===========================================================================================
 * The source file after bg_aur.c (name unknown): JPEG image decoding, the default part colours of the
 * machines and the machine maps of the selection screens.
 * =========================================================================================== */

/* The JPEG decoder library of main.dol (0x80039C40-0x8003D4BF; listed as "cri"/"sdk" in the function
 * database) is provided by the platform layer (include/jpeg/jpeg.h): 0x8003BE1C = JPEGGetInfo,
 * 0x8003C1A4 = JPEGDecoderInit, 0x8003CE74 = JPEGDecodeRGBA8. */

/* port: the library's two other output layouts (0x8003CBB0: per-component planes of 8x8 blocks, 0x8003C6D0: packed
 * YUV) are not provided by the platform layer (include/jpeg/jpeg.h) because the game never asks for them: the only
 * caller, bg_compo_decode_thread (bg_common.c, main_rel 0x106CAC: the countdown movie), always passes mode 0
 * ('li r4, 0' at main_rel 0x106CF4), and nothing else references jpeg_decode_image or the two library functions.
 * Should a mode 1 or 2 call ever come, these stand-ins end the program with a report that names the function, like
 * the stand-ins of functions that are not decompiled. */
static void jpeg_decode_planes_a(JPEGDecoder* decoder, void* out0, void* out1, void* out2) {
    (void)decoder;
    (void)out0;
    (void)out1;
    (void)out2;
    fzgx_not_decompiled("JPEG decode (main.dol 0x8003CBB0)", "main", 0x8003CBB0u);
}

/* Not decompiled: the JPEG plane decoder; a call reports that through fzgx_not_decompiled. */
static void jpeg_decode_planes_b(JPEGDecoder* decoder, void* out0, void* out1, void* out2) {
    (void)decoder;
    (void)out0;
    (void)out1;
    (void)out2;
    fzgx_not_decompiled("JPEG decode (main.dol 0x8003C6D0)", "main", 0x8003C6D0u);
}

/* Decodes the JPEG image `jpeg` with the work area `work` (JPEG_WORK_SIZE bytes): mode 0 into the RGBA8
 * texture `out0` (alpha 0xFF), modes 1 and 2 into one buffer per component (`out0`..`out2`). Returns 0 if the
 * image cannot be decoded. Used by bg_common.c (main_rel 0x106CAC). */
/* @orig main_rel 0x00151AF0 */
s32 jpeg_decode_image(const void* jpeg, s32 mode, void* out0, void* out1, void* out2, void* work) {
    u8 error;
    JPEGInfo info;
    JPEGDecoder decoder;

    if (JPEGGetInfo(jpeg, &info) == 0) {
        return 0;
    }
    if (JPEGDecoderInit(&decoder, &error, work, jpeg, &info) == 0) {
        return 0;
    }
    switch (mode) {
        case 0:
            JPEGDecodeRGBA8(&decoder, out0, 0xFF);
            break;
        case 1:
            jpeg_decode_planes_a(&decoder, out0, out1, out2);
            break;
        case 2:
            jpeg_decode_planes_b(&decoder, out0, out1, out2);
            break;
    }
    return 1;
}

/* The default colours of the machines' parts (.rodata 0xD048): MACHINE_COLOR_ROW_NUM rows (a part's
 * CustomMachinePart.color_id) of MACHINE_COLOR_VARIANT_NUM colour variants, as 0xRRGGBBnn where nn is the
 * material slot (GmaMesh byte 0x15) the colour is for. */
/* clang-format off */
static const u32 s_machine_default_colors[MACHINE_COLOR_ROW_NUM][MACHINE_COLOR_VARIANT_NUM] = {
    {0xFA323201, 0x008C2801, 0x328CFA01, 0xFADC6401},
    {0xFADC6401, 0xFA323201, 0x008C2801, 0x328CFA01},
    {0xFA323201, 0x008C2801, 0x328CFA01, 0xFADC6401},
    {0xFA323201, 0x008C2801, 0x328CFA01, 0xFADC6401},
    {0xFA323201, 0x008C2801, 0x328CFA01, 0xFADC6401},
    {0xFA323201, 0x008C2801, 0x328CFA01, 0xFADC6401},
    {0x008C2801, 0x328CFA01, 0xFADC6401, 0xFA323201},
    {0xFA323201, 0x008C2801, 0x328CFA01, 0xFADC6401},
    {0xFADC6401, 0xFA323201, 0x008C2801, 0x328CFA01},
    {0x008C2801, 0x328CFA01, 0xFADC6401, 0xFA323201},
    {0xFA323201, 0x008C2801, 0x328CFA01, 0xFADC6401},
    {0xFADC6401, 0xFA323201, 0x008C2801, 0x328CFA01},
    {0x008C2801, 0x328CFA01, 0xFADC6401, 0xFA323201},
    {0x008C2801, 0x328CFA01, 0xFADC6401, 0xFA323201},
    {0x008C2801, 0x328CFA01, 0xFADC6401, 0xFA323201},
    {0xFA323201, 0x008C2801, 0x328CFA01, 0xFADC6401},
    {0xFA323201, 0x008C2801, 0x328CFA01, 0xFADC6401},
    {0xFADC6401, 0xFA323201, 0x008C2801, 0x328CFA01},
    {0x008C2801, 0x328CFA01, 0xFADC6401, 0xFA323201},
    {0x008C2801, 0x328CFA01, 0xFADC6401, 0xFA323201},
    {0x008C2801, 0x328CFA01, 0xFADC6401, 0xFA323201},
    {0xFA323201, 0x008C2801, 0x328CFA01, 0xFADC6401},
    {0xFADC6401, 0xFA323201, 0x008C2801, 0x328CFA01},
    {0x008C2801, 0x328CFA01, 0xFADC6401, 0xFA323201},
    {0x008C2801, 0x328CFA01, 0xFADC6401, 0xFA323201},
    {0xFA78C801, 0x005A2801, 0x8C64DC01, 0xFABA6401},
    {0xFABA6401, 0xFA78C801, 0x005A2801, 0x8C64DC01},
    {0xFA78C801, 0x005A2801, 0x8C64DC01, 0xFABA6401},
    {0x005A2801, 0x8C64DC01, 0xFABA6401, 0xFA78C801},
    {0xFA78C801, 0x005A2801, 0x8C64DC01, 0xFABA6401},
    {0xFA78C801, 0x005A2801, 0x8C64DC01, 0xFABA6401},
    {0xFA78C801, 0x005A2801, 0x8C64DC01, 0xFABA6401},
    {0x005A2801, 0x8C64DC01, 0xFABA6401, 0xFA78C801},
    {0xFA78C801, 0x005A2801, 0x8C64DC01, 0xFABA6401},
    {0x005A2801, 0x8C64DC01, 0xFABA6401, 0xFA78C801},
    {0xFA78C801, 0x005A2801, 0x8C64DC01, 0xFABA6401},
    {0x005A2801, 0x8C64DC01, 0xFABA6401, 0xFA78C801},
    {0x005A2801, 0x8C64DC01, 0xFABA6401, 0xFA78C801},
    {0xFABA6401, 0xFA78C801, 0x005A2801, 0x8C64DC01},
    {0x005A2801, 0x8C64DC01, 0xFABA6401, 0xFA78C801},
    {0xFA78C801, 0x005A2801, 0x8C64DC01, 0xFABA6401},
    {0x005A2801, 0x8C64DC01, 0xFABA6401, 0xFA78C801},
    {0xFA78C801, 0x005A2801, 0x8C64DC01, 0xFABA6401},
    {0xFA78C801, 0x005A2801, 0x8C64DC01, 0xFABA6401},
    {0xFABA6401, 0xFA78C801, 0x005A2801, 0x8C64DC01},
    {0x005A2801, 0x8C64DC01, 0xFABA6401, 0xFA78C801},
    {0xFABA6401, 0xFA78C801, 0x005A2801, 0x8C64DC01},
    {0x005A2801, 0x8C64DC01, 0xFABA6401, 0xFA78C801},
    {0xFABA6401, 0xFA78C801, 0x005A2801, 0x8C64DC01},
    {0x005A2801, 0x8C64DC01, 0xFABA6401, 0xFA78C801},
    {0xFA78C801, 0x005A2801, 0x8C64DC01, 0xFABA6401},
    {0xFA78C801, 0x005A2801, 0x8C64DC01, 0xFABA6401},
    {0xFABA6401, 0xFA78C801, 0x005A2801, 0x8C64DC01},
    {0x005A2801, 0x8C64DC01, 0xFABA6401, 0xFA78C801},
    {0x005A2801, 0x8C64DC01, 0xFABA6401, 0xFA78C801},
    {0xFA78C801, 0x005A2801, 0x8C64DC01, 0xFABA6401},
    {0xFA78C801, 0x005A2801, 0x8C64DC01, 0xFABA6401},
    {0xFABA6401, 0xFA78C801, 0x005A2801, 0x8C64DC01},
    {0x005A2801, 0x8C64DC01, 0xFABA6401, 0xFA78C801},
    {0xFA78C801, 0x005A2801, 0x8C64DC01, 0xFABA6401},
    {0x005A2801, 0x8C64DC01, 0xFABA6401, 0xFA78C801},
    {0x005A2801, 0x8C64DC01, 0xFABA6401, 0xFA78C801},
    {0xFABA6401, 0xFA78C801, 0x005A2801, 0x8C64DC01},
    {0xFA78C801, 0x005A2801, 0x8C64DC01, 0xFABA6401},
    {0x005A2801, 0x8C64DC01, 0xFABA6401, 0xFA78C801},
    {0x005A2801, 0x8C64DC01, 0xFABA6401, 0xFA78C801},
    {0xFA78C801, 0x005A2801, 0x8C64DC01, 0xFABA6401},
    {0x005A2801, 0x8C64DC01, 0xFABA6401, 0xFA78C801},
    {0xFA78C801, 0x005A2801, 0x8C64DC01, 0xFABA6401},
    {0x005A2801, 0x8C64DC01, 0xFABA6401, 0xFA78C801},
    {0xFABA6401, 0xFA78C801, 0x005A2801, 0x8C64DC01},
    {0xFA78C801, 0x005A2801, 0x8C64DC01, 0xFABA6401},
    {0xFA78C801, 0x005A2801, 0x8C64DC01, 0xFABA6401},
    {0xFABA6401, 0xFA78C801, 0x005A2801, 0x8C64DC01},
    {0x005A2801, 0x8C64DC01, 0xFABA6401, 0xFA78C801},
};
/* clang-format on */

/* .bss 0x8ED88: the custom machine whose part colours machine_color_mat_callback uses (NULL, or a record
 * that is not valid: the default colours). */
static CustomMachine* s_machine_color_custom;
/* .bss 0x8ED8C: the part (CustomMachine.parts index) being drawn. */
static s16 s_machine_color_part;
/* .bss 0x8ED8E: its row of s_machine_default_colors. */
static s16 s_machine_color_row;

static void machine_color_mat_callback(AvdispMatCallbackArgs* args);

/* Sets the custom machine whose part colours machine_color_mat_callback uses (NULL: the default colours). */
/* @orig main_rel 0x00151BDC */
void machine_color_set_custom(CustomMachine* machine) { s_machine_color_custom = machine; }

/* The default colour `variant` (0..3) of part colour row `row`. */
/* @orig main_rel 0x00151BE8 */
u32 machine_color_get_default(s16 row, s16 variant) {
    /* port: the original copies the whole table onto the stack first (a local array initialiser) */
    return s_machine_default_colors[row][variant];
}

/* Draws the following models with the colours of part `part` (default colour row `row`): installs
 * machine_color_mat_callback as the material callback of the model renderer. */
/* @orig main_rel 0x00151C3C */
void machine_color_begin(s16 part, s16 row) {
    s_machine_color_part = part;
    s_machine_color_row = row;
    avdisp_set_mat_callback(machine_color_mat_callback);
}

/* Ends machine_color_begin: removes the model renderer's material callback. */
/* @orig main_rel 0x00151C78 */
void machine_color_end(void) { avdisp_set_mat_callback(NULL); }

/* GXColor as the console reads it from memory as one big-endian word (0xRRGGBBAA). */
static inline u32 machine_color_to_u32(GXColor color) {
    return ((u32)color.r << 24) | ((u32)color.g << 16) | ((u32)color.b << 8) | (u32)color.a;
}

/* Material callback: the meshes whose material slot (GmaMesh byte 0x15) matches the low byte of the
 * part's colour get that colour as ambient and material colour. */
/* @orig main_rel 0x00151C9C */
static void machine_color_mat_callback(AvdispMatCallbackArgs* args) {
    CustomMachine* machine = s_machine_color_custom;
    GXColor c;
    u32 color;
    s16 i;

    for (i = 0; i < SEL_PART_COLOR_NUM; i++) {
        if (machine == NULL || !(machine->flags & CUSTOM_MACHINE_FLAG_VALID) ||
            !(machine->flags & CUSTOM_MACHINE_FLAG_PARTS)) {
            color = machine_color_get_default(s_machine_color_row, i);
        } else {
            /* port: the original reads the GXColor as one word */
            color = machine_color_to_u32(machine->parts[s_machine_color_part].color[i]);
        }
        if (args->mesh->user_tag == (u8)color) {
            c.r = (u8)(color >> 24);
            c.g = (u8)(color >> 16);
            c.b = (u8)(color >> 8);
            c.a = 0xFF;
            mem_copy_fast(&args->mesh->amb_color, &c, sizeof(c));
            c.r = (u8)(s32)((f32)c.r * 1.0f);
            c.g = (u8)(s32)((f32)c.g * 1.0f);
            c.b = (u8)(s32)((f32)c.b * 1.0f);
            mem_copy_fast(&args->mesh->mat_color, &c, sizeof(c));
        }
    }
}

/* Component `index` (0 r, 1 g, 2 b, 3 the last byte) of a colour 0xRRGGBBnn; -1 for another index. */
/* @orig main_rel 0x00151E20 */
s32 machine_color_get_component(u32 color, s16 index) {
    s32 value = -1;

    switch (index) {
        case 0:
            value = color >> 24;
            break;
        case 1:
            value = (color >> 16) & 0xFF;
            break;
        case 2:
            value = (color >> 8) & 0xFF;
            break;
        case 3:
            value = color & 0xFF;
            break;
    }
    return value;
}

/* Replaces component `index` of the colour *color with `value`. */
/* @orig main_rel 0x00151E74 */
void machine_color_set_component(u32* color, s16 index, u32 value) {
    switch (index) {
        case 0:
            *color = (value << 24) | (*color & 0x00FFFFFF);
            break;
        case 1:
            *color = (*color & 0xFF00FFFF) | (value << 16);
            break;
        case 2:
            *color = (*color & 0xFFFF00FF) | (value << 8);
            break;
        case 3:
            *color = (*color & 0xFFFFFF00) | value;
            break;
        default:
            break;
    }
}

/* Fills the machine map `map` (`rows` x `cols` cells, filled row by row) from the list `machines`
 * (-1: an empty cell) for the selection screens: custom machines (41 and up) stay hidden, machines whose
 * pilot is not unlocked are locked or hidden (car_pilot_is_selectable / car_pilot_is_shown), by the race set-up
 * flags. */
/* @orig main_rel 0x00151EF8 */
void machine_map_init(const s16* machines, s16 count, void* map, s16 rows, s16 cols) {
    MachineMapCell* cells = map;
    MachineMapCell* cell;
    s16 i;
    s16 j;
    s16 row;
    s16 col;

    for (i = 0; i < rows; i++) {
        for (j = 0; j < cols; j++) {
            cells[i * cols + j].flags |= MACHINE_MAP_HIDDEN;
            cells[i * cols + j].machine = -1;
        }
    }
    for (i = 0; i < count; i++) {
        if (*machines != -1) {
            row = (s16)(i / cols);
            col = (s16)(i % cols);
            cell = &cells[col + row * cols];
            cell->machine = *machines;
            cell->flags = 0;
            if (cell->machine >= 41) {
                cell->flags |= MACHINE_MAP_CUSTOM;
                cell->flags |= MACHINE_MAP_HIDDEN;
            } else {
                if (car_pilot_is_selectable(cell->machine) == 0) {
                    cell->flags |= MACHINE_MAP_LOCKED;
                }
                if (car_pilot_is_shown(cell->machine) == 0) {
                    cell->flags |= MACHINE_MAP_HIDDEN;
                }
                if ((g_race_setup.flags & RACE_SETUP_FLAG_AX) && car_pilot_is_selectable(cell->machine) == 0) {
                    cell->flags |= MACHINE_MAP_HIDDEN;
                }
                if ((g_race_setup.flags & RACE_SETUP_FLAG_STORY_SETUP) && cell->machine != 6 &&
                    !(cell->flags & MACHINE_MAP_LOCKED)) {
                    cell->flags |= MACHINE_MAP_LOCKED;
                }
            }
        }
        machines++;
    }
}

/* machine_map_init for the garage: by the unlocked pilots (progress_is_pilot_unlocked). */
/* @orig main_rel 0x00152208 */
void machine_map_init_unlocked(const s16* machines, s16 count, void* map, s16 rows, s16 cols) {
    MachineMapCell* cells = map;
    MachineMapCell* cell;
    s32 any = 0;
    s16 i;
    s16 j;
    s16 row;
    s16 col;

    for (i = 0; i < 41; i++) {
        if ((car_pilot_get_flags(i) & 0x10000000) && progress_is_pilot_unlocked(i)) {
            any = 1;
            break;
        }
    }
    for (i = 0; i < rows; i++) {
        for (j = 0; j < cols; j++) {
            cells[i * cols + j].flags |= MACHINE_MAP_HIDDEN;
            cells[i * cols + j].machine = -1;
        }
    }
    for (i = 0; i < count; i++) {
        if (*machines != -1) {
            row = (s16)(i / cols);
            col = (s16)(i % cols);
            cell = &cells[col + row * cols];
            cell->machine = *machines;
            cell->flags = 0;
            if (any == 1) {
                cell->flags |= MACHINE_MAP_LOCKED;
            } else if (car_pilot_get_flags(cell->machine) & 0x10000000) {
                cell->flags |= MACHINE_MAP_HIDDEN;
            } else {
                cell->flags |= MACHINE_MAP_LOCKED;
            }
            if (progress_is_pilot_unlocked(cell->machine)) {
                cell->flags &= ~(MACHINE_MAP_LOCKED | MACHINE_MAP_HIDDEN);
            }
        }
        machines++;
    }
}

/* machine_map_init for the garage: by the available pilots (progress_is_pilot_available); cells of
 * unlocked pilots get MACHINE_MAP_UNLOCKED_PILOT. */
/* @orig main_rel 0x00152510 */
void machine_map_init_available(const s16* machines, s16 count, void* map, s16 rows, s16 cols) {
    MachineMapCell* cells = map;
    MachineMapCell* cell;
    s32 any = 0;
    s16 i;
    s16 j;
    s16 row;
    s16 col;

    for (i = 0; i < 41; i++) {
        if ((car_pilot_get_flags(i) & 0x10000000) && progress_is_pilot_available(i)) {
            any = 1;
            break;
        }
    }
    for (i = 0; i < rows; i++) {
        for (j = 0; j < cols; j++) {
            cells[i * cols + j].flags |= MACHINE_MAP_HIDDEN;
            cells[i * cols + j].machine = -1;
        }
    }
    for (i = 0; i < count; i++) {
        if (*machines != -1) {
            row = (s16)(i / cols);
            col = (s16)(i % cols);
            cell = &cells[col + row * cols];
            cell->machine = *machines;
            cell->flags = 0;
            if (any == 1) {
                cell->flags |= MACHINE_MAP_LOCKED;
            } else if (car_pilot_get_flags(cell->machine) & 0x10000000) {
                cell->flags |= MACHINE_MAP_HIDDEN;
            } else {
                cell->flags |= MACHINE_MAP_LOCKED;
            }
            if (progress_is_pilot_available(cell->machine)) {
                cell->flags &= ~(MACHINE_MAP_LOCKED | MACHINE_MAP_HIDDEN);
            }
            if (progress_is_pilot_unlocked(cell->machine)) {
                cell->flags &= ~(MACHINE_MAP_LOCKED | MACHINE_MAP_HIDDEN);
                cell->flags |= MACHINE_MAP_UNLOCKED_PILOT;
            }
        }
        machines++;
    }
}

/* Whether `machine` is on the map in a cell that is neither locked nor hidden. */
/* @orig main_rel 0x00152840 */
s32 machine_map_contains(s16 machine, void* map, s16 rows, s16 cols) {
    MachineMapCell* cells = map;
    s16 i;
    s16 j;

    if (machine == -1) {
        return 0;
    }
    for (i = 0; i < rows; i++) {
        for (j = 0; j < cols; j++) {
            if (!(cells[i * cols + j].flags & (MACHINE_MAP_LOCKED | MACHINE_MAP_HIDDEN)) &&
                machine == cells[i * cols + j].machine) {
                return 1;
            }
        }
    }
    return 0;
}

/* The machine of cell (`row`, `col`), or -1 if it is empty or cannot be picked (hidden; with
 * RACE_SETUP_FLAG_MAP_SKIP_LOCKED also locked). */
/* @orig main_rel 0x001528D0 */
s32 machine_map_get(s16 row, s16 col, void* map, s16 rows, s16 cols) {
    MachineMapCell* cells = map;
    s32 machine;

    (void)rows;
    if (g_race_setup.flags & RACE_SETUP_FLAG_MAP_SKIP_LOCKED) {
        if (cells[row * cols + col].flags & (MACHINE_MAP_LOCKED | MACHINE_MAP_HIDDEN)) {
            return -1;
        }
    } else if (cells[row * cols + col].flags & MACHINE_MAP_HIDDEN) {
        return -1;
    }
    machine = cells[row * cols + col].machine;
    if (machine != -1) {
        return machine;
    }
    return -1;
}

/* Finds the first cell of `machine` whose flags have none of `skip_flags`: stores its row and column and
 * returns 1 (0 if there is none; *row and *col are then left alone). */
/* @orig main_rel 0x00152970 */
s32 machine_map_find(s16* row, s16* col, s16 machine, u32 skip_flags, void* map, s16 rows, s16 cols) {
    MachineMapCell* cells = map;
    s16 i;
    s16 j;

    if (machine == -1) {
        return 0;
    }
    for (i = 0; i < rows; i++) {
        for (j = 0; j < cols; j++) {
            if (!(cells[i * cols + j].flags & skip_flags) && machine == cells[i * cols + j].machine) {
                *row = i;
                *col = j;
                return 1;
            }
        }
    }
    return 0;
}

/* Moves the cursor from the cell of `machine` by `dcol` columns, then by `drow` rows, wrapping around and
 * skipping cells that cannot be picked; returns the machine there. */
/* @orig main_rel 0x00152A28 */
s16 machine_map_move_wrap(s16 machine, s16 drow, s16 dcol, void* map, s16 rows, s16 cols) {
    s16 total = (s16)(rows * cols);
    /* port: the original leaves row and col undefined when the machine is not on the map */
    s16 row = 0;
    s16 col = 0;

    if (g_race_setup.flags & RACE_SETUP_FLAG_MAP_SKIP_LOCKED) {
        machine_map_find(&row, &col, machine, MACHINE_MAP_LOCKED | MACHINE_MAP_HIDDEN, map, rows, cols);
    } else {
        machine_map_find(&row, &col, machine, MACHINE_MAP_HIDDEN, map, rows, cols);
    }
    if (dcol != 0) {
        do {
            col = (s16)((col + dcol + total) % cols);
            machine = (s16)machine_map_get(row, col, map, rows, cols);
        } while (machine < 0);
    }
    if (drow != 0) {
        do {
            row = (s16)((row + drow + total) % rows);
            machine = (s16)machine_map_get(row, col, map, rows, cols);
        } while (machine < 0);
    }
    return machine;
}

/* machine_map_move_wrap without wrapping around: a move past the edge of the map keeps the last cell
 * that could be picked. */
/* @orig main_rel 0x00152CB4 */
s16 machine_map_move_clamp(s16 machine, s16 drow, s16 dcol, void* map, s16 rows, s16 cols) {
    s16 total = (s16)(rows * cols);
    /* port: the original leaves row and col undefined when the machine is not on the map */
    s16 row = 0;
    s16 col = 0;
    s16 last_col;
    s16 prev;
    s16 found;

    if (g_race_setup.flags & RACE_SETUP_FLAG_MAP_SKIP_LOCKED) {
        machine_map_find(&row, &col, machine, MACHINE_MAP_LOCKED | MACHINE_MAP_HIDDEN, map, rows, cols);
    } else {
        machine_map_find(&row, &col, machine, MACHINE_MAP_HIDDEN, map, rows, cols);
    }
    last_col = col;
    if (dcol != 0) {
        do {
            prev = col;
            col = (s16)((col + dcol + total) % cols);
            if (dcol > 0 && prev > col) {
                break;
            }
            if (dcol < 0 && prev < col) {
                break;
            }
            found = (s16)machine_map_get(row, col, map, rows, cols);
            if (found >= 0) {
                machine = found;
                last_col = col;
            }
        } while (found < 0);
        col = last_col;
    }
    if (drow != 0) {
        do {
            prev = row;
            row = (s16)((row + drow + total) % rows);
            if (drow > 0 && prev > row) {
                break;
            }
            if (drow < 0 && prev < row) {
                break;
            }
            found = (s16)machine_map_get(row, col, map, rows, cols);
            if (found >= 0) {
                machine = found;
            }
        } while (found < 0);
    }
    return machine;
}

/* The machine cursor of player `player` on the selection screen: moves from the cell of `machine` by
 * `dcol` columns (wrapping around) in the row the player remembers (RaceSetup.map_remembered; if that cell
 * cannot be picked, the nearest row above or below that can), then by `drow` rows likewise in the
 * remembered column. Stores the new cell in RaceSetup.map_pos and returns its machine. */
/* @orig main_rel 0x00152FAC */
s16 machine_map_move_player(s16 player, s16 machine, s16 drow, s16 dcol, void* map, s16 rows, s16 cols) {
    s16 total = (s16)(rows * cols);
    /* port: the original leaves row and col undefined when the machine is not on the map */
    s16 row = 0;
    s16 col = 0;
    s16 base;
    s16 pos;
    s16 before;
    s16 after;
    s16 before_pos = 0;
    s16 after_pos = 0;

    if (g_race_setup.flags & RACE_SETUP_FLAG_MAP_SKIP_LOCKED) {
        machine_map_find(&row, &col, machine, MACHINE_MAP_LOCKED | MACHINE_MAP_HIDDEN, map, rows, cols);
    } else {
        machine_map_find(&row, &col, machine, MACHINE_MAP_HIDDEN, map, rows, cols);
    }
    if (dcol != 0) {
        do {
            base = g_race_setup.map_remembered[player].row;
            col = (s16)((col + dcol + total) % cols);
            machine = (s16)machine_map_get(base, col, map, rows, cols);
            if (machine >= 0) {
                g_race_setup.map_follow_count[player].row = 0;
            } else {
                /* the nearest row above and below the remembered one with a machine in this column */
                pos = base;
                before = 0;
                for (;;) {
                    pos--;
                    before++;
                    if (pos < 0 || rows - 1 < pos) {
                        before = 100;
                        break;
                    }
                    if (machine_map_get(pos, col, map, rows, cols) >= 0) {
                        before_pos = pos;
                        break;
                    }
                }
                pos = base;
                after = 0;
                for (;;) {
                    pos++;
                    after++;
                    if (pos < 0 || rows - 1 < pos) {
                        after = 100;
                        break;
                    }
                    if (machine_map_get(pos, col, map, rows, cols) >= 0) {
                        after_pos = pos;
                        break;
                    }
                }
                if (before != 100 || after != 100) {
                    if (before < after) {
                        machine = (s16)machine_map_get(before_pos, col, map, rows, cols);
                    } else {
                        machine = (s16)machine_map_get(after_pos, col, map, rows, cols);
                    }
                }
            }
        } while (machine < 0);
        g_race_setup.map_remembered[player].col = col;
        g_race_setup.map_follow_count[player].col = 0;
    }
    if (drow != 0) {
        do {
            base = g_race_setup.map_remembered[player].col;
            row = (s16)((row + drow + total) % rows);
            machine = (s16)machine_map_get(row, base, map, rows, cols);
            if (machine >= 0) {
                g_race_setup.map_follow_count[player].col = 0;
            } else {
                /* the nearest column left and right of the remembered one with a machine in this row */
                pos = base;
                before = 0;
                for (;;) {
                    pos--;
                    before++;
                    if (pos < 0 || cols - 1 < pos) {
                        before = 100;
                        break;
                    }
                    if (machine_map_get(row, pos, map, rows, cols) >= 0) {
                        before_pos = pos;
                        break;
                    }
                }
                pos = base;
                after = 0;
                for (;;) {
                    pos++;
                    after++;
                    if (pos < 0 || cols - 1 < pos) {
                        after = 100;
                        break;
                    }
                    if (machine_map_get(row, pos, map, rows, cols) >= 0) {
                        after_pos = pos;
                        break;
                    }
                }
                if (before != 100 || after != 100) {
                    if (before < after) {
                        machine = (s16)machine_map_get(row, before_pos, map, rows, cols);
                    } else {
                        machine = (s16)machine_map_get(row, after_pos, map, rows, cols);
                    }
                }
            }
        } while (machine < 0);
        g_race_setup.map_remembered[player].row = row;
        g_race_setup.map_follow_count[player].row = 0;
    }
    if (g_race_setup.flags & RACE_SETUP_FLAG_MAP_FOLLOW) {
        /* after three moves along the other axis that left this coordinate unchanged, the remembered
         * coordinate follows the cursor */
        if (drow != 0) {
            if (g_race_setup.map_pos[player].col == col) {
                g_race_setup.map_follow_count[player].col++;
            } else {
                g_race_setup.map_follow_count[player].col = 0;
            }
            if (g_race_setup.map_follow_count[player].col > 2) {
                g_race_setup.map_follow_count[player].col = 0;
                g_race_setup.map_remembered[player].col = g_race_setup.map_pos[player].col;
            }
        }
        if (dcol != 0) {
            if (g_race_setup.map_pos[player].row == row) {
                g_race_setup.map_follow_count[player].row++;
            } else {
                g_race_setup.map_follow_count[player].row = 0;
            }
            if (g_race_setup.map_follow_count[player].row > 2) {
                g_race_setup.map_follow_count[player].row = 0;
                g_race_setup.map_remembered[player].row = g_race_setup.map_pos[player].row;
            }
        }
    }
    if (g_race_setup.flags & RACE_SETUP_FLAG_MAP_SKIP_LOCKED) {
        machine_map_find(&row, &col, machine, MACHINE_MAP_LOCKED | MACHINE_MAP_HIDDEN, map, rows, cols);
    } else {
        machine_map_find(&row, &col, machine, MACHINE_MAP_HIDDEN, map, rows, cols);
    }
    g_race_setup.map_pos[player].col = col;
    g_race_setup.map_pos[player].row = row;
    return machine;
}
