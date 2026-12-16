/* bg_big.c - backgrounds 4 and 5 (Big Blue; entries 4 and 5 of background.c's function table): the texture
 * animation of the ocean wave pattern (bg_cas.c's tex_anim functions with the material callback in
 * BackgroundWork.draw_state[0] for the lightmap and cascade objects), the pool objects and the sun with its lens
 * flare.
 *
 * main_rel 0xDA7B8-0xDAD67, .rodata 0x6628-0x6637 (0.6, the y axis); no .data or .bss. See bg_big.h for the
 * file name. */
/* Subsystem document: docs/game/courses.md */
/* clang-format off */
#include "game.h"
#include "main/bg_big.h"
#include "main/background.h"
#include "main/bg_cas.h"
#include "main/bg_common.h"
#include "main/stcoli.h"
#include "dol/avload.h"
#include "dol/mathutil.h"
#include "main/camera.h"
/* clang-format on */

/* ColiObject.flags: background.c draws the object with BackgroundWork.draw_state[n] (0x02000000 << n). */
#define BG_BIG_OBJ_DRAW_TEX_ANIM 0x02000000u /* draw_state[0] = tex_anim_mat_callback (bg_big_init) */
/* draw_state[1], which no background sets: it only marks the "OCN_POOL" objects */
#define BG_BIG_OBJ_DRAW_POOL 0x04000000u

static void bg_big_stub_load(BgBigWork* work);
static void bg_big_stub_pre_update(BgBigWork* work);
static void bg_big_stub_free(BgBigWork* work);

/* BgFuncs.load (nothing to do). */
/* @orig main_rel 0x000DA7B8 */
void bg_big_load(void) { bg_big_stub_load(g_bg_work.work); }

/* BgFuncs.init: registers the scene objects (keeping unk_9A0 of every screen), starts the texture animation of
 * the wave pattern (kinds 0, 1, 2 and 4) when its model is there, installs bg_cas.c's texture animation callback
 * as BackgroundWork.draw_state[0] and sets up the sun. */
/* @orig main_rel 0x000DA7E4 */
void bg_big_init(void) {
    BgBigWork* work = g_bg_work.work;
    s32 saved[BG_BIG_SCREEN_MAX];
    s32 count;
    s32 i;

    count = camera_get_view_num();
    for (i = 0; i < count; i++) {
        saved[i] = work->unk_9A0[i];
    }
    bg_init_objects();
    count = camera_get_view_num();
    for (i = 0; i < count; i++) {
        work->unk_9A0[i] = saved[i];
    }
    if (work->wave_tex != NULL) {
        tex_anim_init(&work->wave_tex, 1);
        tex_anim_enable(0);
        tex_anim_enable(1);
        tex_anim_enable(2);
        tex_anim_enable(4);
    }
    g_bg_work.draw_state[0] = tex_anim_mat_callback;
    bg_sun_init(&work->sun, 10, 0.6f);
}

/* BgFuncs.pre_update: with one screen calls an empty helper (nothing else). */
/* @orig main_rel 0x000DA9F0 */
void bg_big_pre_update(void) {
    BgBigWork* work = g_bg_work.work;

    if (camera_get_view_num() == 1) {
        bg_big_stub_pre_update(work);
    }
}

/* BgFuncs.update: steps the texture animation. */
/* @orig main_rel 0x000DAA34 */
void bg_big_update(void) {
    bg_objects_animate_all();
    tex_anim_update();
}

/* BgFuncs.free: stops the texture animation, frees the sun. */
/* @orig main_rel 0x000DAA58 */
void bg_big_free(void) {
    BgBigWork* work = g_bg_work.work;

    if (work->wave_tex != NULL) {
        tex_anim_disable(0);
        tex_anim_disable(1);
        tex_anim_disable(2);
        tex_anim_disable(4);
    }
    bg_sun_free(&work->sun);
    bg_big_stub_free(work);
}

/* BgFuncs.draw: queues the sun. */
/* @orig main_rel 0x000DAAC4 */
void bg_big_draw(void) {
    BgBigWork* work = g_bg_work.work;

    bg_sun_queue_draw(&work->sun);
    bg_draw_objects_default();
}

/* BgFuncs.unused_18, which nothing calls (empty). */
/* @orig main_rel 0x000DAAF8 */
void bg_big_unused_hook(void) {}

/* Empty: only asks for the screen count. */
/* @orig main_rel 0x000DAAFC */
static void bg_big_stub_load(BgBigWork* work) {
    (void)work;
    camera_get_view_num();
}

/* Empty: only asks for the screen count. */
/* @orig main_rel 0x000DAB1C */
static void bg_big_stub_pre_update(BgBigWork* work) {
    (void)work;
    camera_get_view_num();
}

/* Empty: only asks for the screen count. */
/* @orig main_rel 0x000DAB3C */
static void bg_big_stub_free(BgBigWork* work) {
    (void)work;
    camera_get_view_num();
}

/* BgFuncs.model_func: keeps the texture of the wave pattern, the radius of the pool model and the lens flare. */
/* @orig main_rel 0x000DAB5C */
s32 bg_big_model_func(s32 index, void* item) {
    GmaModel* model = ((GmaModelEntry*)item)->model;
    BgBigWork* work = g_bg_work.work;

    switch (index) {
        case 1: /* "OCE_WAVE_PAT_B" */
            work->wave_tex = model->tex_objs;
            break;
        case 3: /* "OCN_POOL" */
            work->pool_radius = model->radius;
            break;
        case 4: /* "BIGBLUE_RENZ_FREA01" */
            work->sun.flare_model = model;
            break;
    }
    return 1;
}

/* BgFuncs.object_func: the lightmap and cascade objects draw with the texture animation callback
 * (draw_state[0]), the pools with draw_state[1] (and are kept, at most BG_BIG_POOL_MAX), "BIGBLUE_SUN01" is the
 * sun. */
/* @orig main_rel 0x000DABB4 */
s32 bg_big_object_func(s32 index, void* item) {
    ColiObject* obj = item;
    BgBigWork* work = g_bg_work.work;
    BgBigPool* pool;
    Vec up;
    f32 max_yz;

    switch (index) {
        case 0: /* "_ltmp" */
            obj->flags |= BG_BIG_OBJ_DRAW_TEX_ANIM;
            break;
        case 1: /* "_ltmp2" */
            obj->flags |= BG_BIG_OBJ_DRAW_TEX_ANIM;
            break;
        case 2: /* "OCE_CASCADE_" */
        case 3: /* "OCE_C27_CASCADE" */
            obj->flags |= BG_BIG_OBJ_DRAW_TEX_ANIM;
            break;
        case 4: /* "OCN_POOL" */
            obj->flags |= BG_BIG_OBJ_DRAW_POOL;
            if (work->pool_count < BG_BIG_POOL_MAX) {
                pool = &work->pools[work->pool_count];
                up.x = 0.0f;
                up.y = 1.0f;
                up.z = 0.0f;
                pool->obj = obj;
                pool->pos.x = obj->pos.x;
                pool->pos.y = obj->pos.y;
                pool->pos.z = obj->pos.z;
                mathutil_mtxA_from_rotate_z(obj->rot[2]);
                mathutil_mtxA_rotate_y(obj->rot[1]);
                mathutil_mtxA_rotate_x(obj->rot[0]);
                mathutil_mtxA_tf_vec(&up, &pool->up);
                mathutil_mtxA_from_translate(&obj->pos);
                mathutil_mtxA_rotate_z(obj->rot[2]);
                mathutil_mtxA_rotate_y(obj->rot[1]);
                mathutil_mtxA_rotate_x(obj->rot[0]);
                mathutil_mtxA_scale(&obj->scale);
                mathutil_mtxA_to_mtx(pool->mtx);
                work->pool_count++;
                max_yz = (obj->scale.y > obj->scale.z) ? obj->scale.y : obj->scale.z;
                pool->radius = (obj->scale.x > max_yz) ? obj->scale.x : max_yz;
            }
            break;
        case 8: /* "BIGBLUE_SUN01" */
            work->sun.obj = obj;
            break;
    }
    return 1;
}
