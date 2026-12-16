/* bg_por.c - backgrounds 2 and 3 (Port Town; entries 2 and 3 of background.c's function table): the rain
 * (bg_common.c's BgRain, only on course 42 while the race state is not 39) and the contrails of the
 * airships ("S_SHIP" scene objects): two ribbons of 128 points per ship, drawn as triangle strips with the
 * texture of efcmdl model 56, faded by the angle to the camera and the distance to the nearest camera.
 *
 * main_rel 0xDAD68-0xDC203, .rodata 0x6638-0x66CF, .data 0x3DC70 (s_bg_por_last_car), .bss 0x7ADB8
 * (s_bg_por_view_pos). See bg_por.h for the file name. */
/* Subsystem document: docs/game/courses.md */
/* clang-format off */
#include "game.h"
#include "main/bg_por.h"
#include "main/background.h"
#include "main/bg_common.h"
#include "main/car.h"
#include "main/game_c.h"
#include "main/stcoli.h"
#include "dol/avload.h"
#include "dol/avsystem.h"
#include "dol/gxutil.h"
#include "dol/mathutil.h"
#include "dol/main_data.h"
#include "main/camera.h"
#include "main/screen_effect.h"
#include "main/bg_interp.h"
/* clang-format on */

/* The contrails queued into font.c's ordering table (allocated there with sprite_work_alloc) and drawn by its
 * callback. */
typedef struct BgPorDrawNode {
    /* 0x0 */ void* next;                               /* link of the ordering table */
    /* 0x4 */ void (*draw)(struct BgPorDrawNode* node); /* bg_por_ships_draw */
    /* 0x8 */ u32 screen_bit;                           /* bg_screen_bit() of the screen being drawn (unused) */
} BgPorDrawNode;                                        /* size = 0xC (console) */

/* The machine whose position decides which background areas count as seen (the camera's machine; while
 * camera_get_state_mode() is not 0 the previous one is kept). The original .data object is 8 bytes (the
 * second word, 0, is padding). */
static s32 s_bg_por_last_car = -1;
/* Per screen: the machine position used for the background areas (kept during a live course shot
 * (camera_is_live_course_shot) while bit 31 of camera_get_current_flags() is clear, used instead of the machine
 * with car flag 0x800). */
static Vec s_bg_por_view_pos[BG_POR_SCREEN_MAX];

static void bg_por_ships_init(BgPorWork* work);
static void bg_por_ships_update(BgPorWork* work);
static void bg_por_ships_queue(BgPorWork* work, u32 screen_bit);
static void bg_por_contrail_update(BgPorShip* ship);
static void bg_por_ships_draw(BgPorDrawNode* node);
static void bg_por_contrail_draw(BgPorShip* ship, u32 screen_bit);
static f32 bg_por_nearest_camera_dist(const Vec* pos);

/* BgFuncs.load (nothing to do). */
/* @orig main_rel 0x000DAD68 */
void bg_por_load(void) {}

/* BgFuncs.init: registers the scene objects and starts the contrails. */
/* @orig main_rel 0x000DAD6C */
void bg_por_init(void) {
    BgPorWork* work = g_bg_work.work;

    bg_init_objects();
    bg_por_ships_init(work);
}

/* BgFuncs.pre_update: sets up the rain of every screen. */
/* @orig main_rel 0x000DADA8 */
void bg_por_pre_update(void) {
    BgPorWork* work = g_bg_work.work;
    s32 count = camera_get_view_num();
    s32 i;

    for (i = 0; i < count; i++) {
        camera_set_view(i);
        bg_rain_init(&work->rain, i);
        camera_reset_viewport(i);
    }
}

/* BgFuncs.update: per screen the rain (on course 42 while the race state is not 39), then the
 * contrails. */
/* @orig main_rel 0x000DAE24 */
void bg_por_update(void) {
    BgPorWork* work = g_bg_work.work;
    s32 count;
    s32 i;

    bg_objects_animate_all();
    count = camera_get_view_num();
    for (i = 0; i < count; i++) {
        camera_set_view(i);
        if ((s16)stage_get_course() == 42 && (s16)game_get_race_state() != 39) {
            bg_rain_update(&work->rain, (u8)i, 0.0f, work->cam_move_sq[i], 30.0f);
        }
        camera_reset_viewport(i);
    }
    bg_por_ships_update(work);
}

/* BgFuncs.free (nothing to do). */
/* @orig main_rel 0x000DAEF8 */
void bg_por_free(void) {}

/* BgFuncs.draw: queues the contrails, then the rain of the screen (as in bg_por_update). */
/* @orig main_rel 0x000DAEFC */
void bg_por_draw(void) {
    u8 screen = camera_get_current_view();
    BgPorWork* work = g_bg_work.work;

    bg_por_ships_queue(work, bg_screen_bit());
    bg_draw_objects_default();
    if ((s16)stage_get_course() == 42 && (s16)game_get_race_state() != 39) {
        bg_rain_draw(&work->rain, work->cam_move_sq[screen], 30.0f);
    }
}

/* BgFuncs.unused_18, which nothing calls (empty). */
/* @orig main_rel 0x000DAF90 */
void bg_por_unused_hook(void) {}

/* Starts the contrails (one screen only): every ship gets its position as the last one, points_added 0 and full fade.
 * port: the original clears the ribbons of the first ship (to that ship's position) for every ship instead of
 * each ship's own; the other ships' ribbons stay as they are (they are filled before they are drawn). */
/* @orig main_rel 0x000DAF94 */
static void bg_por_ships_init(BgPorWork* work) {
    BgPorShip* ship = work->ships;
    BgPorContrail* first = &work->ships[0].contrail;
    ColiObject* obj;
    s32 n;
    s32 i;

    if (camera_get_view_num() >= 2) {
        return;
    }
    for (n = work->ship_count; n > 0; n--) {
        obj = ship->obj;
        first->head = 0;
        first->tex_t = 0.0f;
        for (i = 0; i < BG_POR_TRAIL_LEN; i++) {
            first->left[i].pos = obj->pos;
            first->left[i].t = 0.0f;
        }
        for (i = 0; i < BG_POR_TRAIL_LEN; i++) {
            first->right[i].pos = obj->pos;
            first->right[i].t = 0.0f;
        }
        ship->prev_pos = obj->pos;
        ship->points_added = 0;
        ship->fade = 1.0f;
        ship++;
    }
}

/* Adds the contrail points of every ship (one screen only). */
/* @orig main_rel 0x000DB138 */
static void bg_por_ships_update(BgPorWork* work) {
    BgPorShip* ship;
    s32 n;

    if (camera_get_view_num() >= 2) {
        return;
    }
    for (n = work->ship_count, ship = work->ships; n > 0; n--, ship++) {
        bg_por_contrail_update(ship);
    }
}

/* Queues the contrails into font.c's depth-sorted ordering table (one screen only, with at least one ship),
 * sorted at the middle of the first ship and its oldest left point. */
/* @orig main_rel 0x000DB198 */
static void bg_por_ships_queue(BgPorWork* work, u32 screen_bit) {
    Vec pos;
    FontOrderNode* entry;
    BgPorDrawNode* node;

    if (camera_get_view_num() >= 2) {
        return;
    }
    if (work->ship_count == 0) {
        return;
    }
    pos.x = 0.5f * (work->ships[0].obj->pos.x + work->ships[0].contrail.left[BG_POR_TRAIL_LEN - 1].pos.x);
    pos.y = 0.5f * (work->ships[0].obj->pos.y + work->ships[0].contrail.left[BG_POR_TRAIL_LEN - 1].pos.y);
    pos.z = 0.5f * (work->ships[0].obj->pos.z + work->ships[0].contrail.left[BG_POR_TRAIL_LEN - 1].pos.z);
    mathutil_mtxA_from_mtxB();
    entry = sprite_order_bucket_pos(&pos);
    node = sprite_work_alloc(sizeof(BgPorDrawNode));
    if (node != NULL) {
        node->draw = bg_por_ships_draw;
        node->screen_bit = screen_bit;
        sprite_order_insert(entry, node);
    }
}

/* Every second frame (one screen only): a new point of both ribbons at the ship's tips (+-25 * scale.x on its y
 * axis); the texture coordinates move with the distance flown. */
/* @orig main_rel 0x000DB268 */
static void bg_por_contrail_update(BgPorShip* ship) {
    ColiObject* obj;
    BgPorContrail* trail;
    Vec d;
    Vec tip;
    f32 dist;
    f32 half_span;
    f32 step;
    s32 head;
    s32 i;

    if (camera_get_view_num() >= 2) {
        return;
    }
    obj = ship->obj;
    trail = &ship->contrail;
    if (g_frame_counter & 1) {
        return;
    }
    if (ship->points_added < 248) {
        ship->points_added++;
    }
    d.x = obj->pos.x - ship->prev_pos.x;
    d.y = obj->pos.y - ship->prev_pos.y;
    d.z = obj->pos.z - ship->prev_pos.z;
    dist = mathutil_sqrt(ppc_len2(d.x, d.y, d.z));
    trail->head = (s16)((trail->head + 1) % BG_POR_TRAIL_LEN);
    head = trail->head;
    mathutil_mtxA_from_translate(&obj->pos);
    mathutil_mtxA_rotate_z(obj->rot[2]);
    mathutil_mtxA_rotate_y(obj->rot[1]);
    mathutil_mtxA_rotate_x(obj->rot[0]);
    half_span = 25.0f * obj->scale.x;
    tip.x = 0.0f;
    tip.y = half_span;
    tip.z = 0.0f;
    mathutil_mtxA_tf_point(&tip, &tip);
    trail->left[head].pos = tip;
    tip.x = 0.0f;
    tip.y = -half_span;
    tip.z = 0.0f;
    mathutil_mtxA_tf_point(&tip, &tip);
    trail->right[head].pos = tip;
    step = 0.02f * dist;
    trail->tex_t = trail->tex_t - 0.1f * dist;
    trail->left[head].t = trail->tex_t;
    trail->right[head].t = trail->tex_t;
    for (i = 0; i < BG_POR_TRAIL_LEN; i++) {
        if (i != trail->head) {
            trail->left[i].t = trail->left[i].t + step;
            trail->right[i].t = trail->right[i].t + step;
        }
    }
    ship->prev_pos = obj->pos;
}

/* The ordering table callback (one screen only): sets up the GX state (vertex colour times the texture of
 * efcmdl model 56, clamped in s and repeated in t, additive with alpha, no culling) and draws the contrails:
 * each ship fades out between 2000 and 2500 from the nearest camera; it is drawn when its middle is in view
 * (radius 650) and its object is in a background area seen from the camera's machine (both tests pass while the
 * race state is 39). */
/* @orig main_rel 0x000DB53C */
static void bg_por_ships_draw(BgPorDrawNode* node) {
    u32 screen_bit;
    BgPorWork* work;
    BgPorShip* ship;
    GXTexObj* tex;
    CarCourse* course;
    ColiTrackSeg* seg;
    Vec obj_pos;
    Vec tail;
    Vec mid;
    Vec car_pos;
    f32 dist;
    u32 areas;
    s32 car;
    s32 n;

    if (camera_get_view_num() >= 2) {
        return;
    }
    screen_bit = node->screen_bit;
    work = g_bg_work.work;
    ship = work->ships;
    tex = g_efcmdl_gma->models[56].model->tex_objs;
    mathutil_mtxA_from_mtxB();
    gxutil_load_pos_nrm_mtx(g_mtxa, GX_PNMTX0);
    gxutil_set_cull_mode(GX_CULL_NONE);
    gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_ONE, GX_LO_CLEAR);
    gxutil_load_tex_obj(tex, GX_TEXMAP0);
    /* takes effect from the next load of the texture */
    GXInitTexObj(tex, GXGetTexObjData(tex), GXGetTexObjWidth(tex), GXGetTexObjHeight(tex), GXGetTexObjFmt(tex),
                 GX_CLAMP, GX_REPEAT, GX_FALSE);
    gxutil_set_vtx_desc_direct((1 << GX_VA_POS) | (1 << GX_VA_CLR0) | (1 << GX_VA_TEX0));
    gxutil_set_chan_ctrl(GX_COLOR0A0, GX_FALSE, GX_SRC_VTX, GX_SRC_VTX, 0, GX_DF_CLAMP, GX_AF_NONE);
    gxutil_set_tev_direct(GX_TEVSTAGE0);
    gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
    gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    gxutil_set_tev_op(GX_TEVSTAGE0, GX_MODULATE);
    gxutil_set_num_tev_stages(1);
    gxutil_set_num_tex_gens(1);
    gxutil_set_num_chans(1);
    gxutil_set_num_ind_stages(0);
    for (n = work->ship_count; n > 0; n--, ship++) {
        obj_pos = ship->obj->pos;
        tail = ship->contrail.right[0].pos;
        mid.x = 0.5f * (tail.x + obj_pos.x);
        mid.y = 0.5f * (tail.y + obj_pos.y);
        mid.z = 0.5f * (tail.z + obj_pos.z);
        dist = bg_por_nearest_camera_dist(&mid);
        if (dist > 2000.0f) {
            if (dist > 2500.0f) {
                ship->fade = 0.0f;
                continue;
            }
            ship->fade = 1.0f - (dist - 2000.0f) / 500.0f;
        } else {
            ship->fade = 1.0f;
        }
        mathutil_mtxA_from_mtxB();
        if (view_frustum_test_sphere(&mid, 650.0f) == 0 && (s16)game_get_race_state() != 39) {
            continue;
        }
        areas = 0;
        car = (s16)camera_get_current_target();
        if (camera_get_state_mode() != 0 && s_bg_por_last_car >= 0) {
            car = s_bg_por_last_car;
        }
        s_bg_por_last_car = car;
        if (car >= 0) {
            car_get_pos(car, &car_pos);
            if (car_get_flags(car) & CAR_FLAG_OFF_COURSE) {
                car_pos = s_bg_por_view_pos[camera_get_current_view()];
            } else if (camera_is_live_course_shot() != 0) {
                if (camera_get_current_flags() & 0x80000000u) {
                    s_bg_por_view_pos[camera_get_current_view()] = car_pos;
                } else {
                    car_pos = s_bg_por_view_pos[camera_get_current_view()];
                }
            } else {
                s_bg_por_view_pos[camera_get_current_view()] = car_pos;
            }
            areas = coli_course_bg_box_flags(&car_pos, 0xFFFFFFFFu);
            course = car_get_course(car);
            if (course != NULL && course->nodes[0] >= 0) {
                seg = g_coli_course->track_nodes[course->nodes[0]].seg;
                if (seg != NULL) {
                    areas |= seg->area_mask;
                }
            }
        }
        /* port: frame interpolation (docs/FRAMERATE.md "Tags (0.2.0)"): the contrail moves with its ship (the same
         * identity as the ship's own tag in bg_objects_draw): its head stays at the ship and the trail flows behind;
         * only while interpolation is on (GXPortInterpActive) */
        if (GXPortInterpActive()) {
            Mtx world;

            bg_interp_scene_object_world(ship->obj, world);
            GXPortInterpObjectEx(BG_INTERP_ID_SCENE, ship->obj, world, NULL, 0);
        }
        if (areas & ship->obj->area_mask) {
            bg_por_contrail_draw(ship, screen_bit);
        } else if ((s16)game_get_race_state() == 39) {
            bg_por_contrail_draw(ship, screen_bit);
        }
    }
    GXPortInterpObjectEnd(); /* port: (above) */
}

/* One ribbon of a contrail as a strip of 14 quads, every 8th point from the oldest: the strip widens to the
 * side seen from the camera (2.5 * scale.x * (1 + u), u = 0..1 along it); alpha is 255 * sin(pi * u) times how
 * much the ribbon is seen from the side, fading in until points_added is 248, times the ship's fade when
 * `apply_fade` is set. (The original repeats this loop for both ribbons; only the first copy, the left ribbon,
 * multiplies by BgPorShip.fade.) */
static inline void bg_por_ribbon_draw(BgPorShip* ship, BgPorTrailPoint* points, s32 apply_fade) {
    BgPorContrail* trail = &ship->contrail;
    ColiObject* obj = ship->obj;
    BgPorTrailPoint* p;
    BgPorTrailPoint* q;
    Vec eye;
    Vec to_eye;
    Vec dir;
    Vec nrm;
    Vec side;
    Vec off;
    f32 u;
    f32 width;
    f32 side_view;
    s32 idx;
    s32 i;
    u8 alpha;
    u8 vtx_alpha;

    /* A strip of 30 vertices: two per point (+off and -off), texture s 0 and 1, t from the point. */
    GXBegin(GX_TRIANGLESTRIP, GX_VTXFMT0, 30);
    idx = (trail->head + 1) % BG_POR_TRAIL_LEN;
    side.x = 0.5f;
    side.y = 0.0f;
    side.z = 0.0f;
    for (i = 0; i < 15; i++) {
        u = (f32)i / 14.0f;
        camera_get_eye(camera_get_current_view(), &eye);
        p = &points[idx];
        to_eye.x = p->pos.x - eye.x;
        to_eye.y = p->pos.y - eye.y;
        to_eye.z = p->pos.z - eye.z;
        idx = (idx + 8) % BG_POR_TRAIL_LEN;
        q = &points[idx];
        dir.x = p->pos.x - q->pos.x;
        dir.y = p->pos.y - q->pos.y;
        dir.z = p->pos.z - q->pos.z;
        /* side: (p - eye) x (p - q), q the point 8 newer, through mathutil_vec_set_len to the length 0.5; when
         * the cross product is zero the side of the point before is kept ((0.5, 0, 0) for the first). */
        nrm.x = ppc_fnmsubs(to_eye.z, dir.y, to_eye.y * dir.z);
        nrm.y = ppc_fnmsubs(to_eye.x, dir.z, to_eye.z * dir.x);
        nrm.z = ppc_fnmsubs(to_eye.y, dir.x, to_eye.x * dir.y);
        if (nrm.x != 0.0f || nrm.y != 0.0f || nrm.z != 0.0f) {
            mathutil_vec_set_len(&nrm, &side, 0.5f);
        }
        width = 2.5 * obj->scale.x * (1.0 + u);
        off.x = side.x * width;
        off.y = side.y * width;
        off.z = side.z * width;
        side_view = fabsf(mathutil_sin(mathutil_acos(mathutil_vec_dot_normalized_safe(&to_eye, &dir))));
        alpha = (u8)(s32)(side_view * (255.0f * mathutil_sin((s16)(s32)(32768.0f * u))));
        if (ship->points_added < 248) {
            alpha = (u8)(s32)((f32)alpha * ((f32)(ship->points_added - 128) / 120.0f));
        }
        if (apply_fade) {
            vtx_alpha = (u8)(s32)((f32)alpha * ship->fade);
        } else {
            vtx_alpha = alpha;
        }
        GXPosition3f32(p->pos.x + off.x, p->pos.y + off.y, p->pos.z + off.z);
        GXColor4u8(0xFF, 0xFF, 0xFF, vtx_alpha);
        GXTexCoord2f32(0.0f, p->t);
        GXPosition3f32(p->pos.x - off.x, p->pos.y - off.y, p->pos.z - off.z);
        GXColor4u8(0xFF, 0xFF, 0xFF, vtx_alpha);
        GXTexCoord2f32(1.0f, p->t);
    }
}

/* Draws both ribbons of a ship's contrail (one screen only, from points_added 128 on); the ship's distance fade applies
 * to the left ribbon only (as in the original). */
/* @orig main_rel 0x000DB9B0 */
static void bg_por_contrail_draw(BgPorShip* ship, u32 screen_bit) {
    (void)screen_bit;
    if (camera_get_view_num() >= 2) {
        return;
    }
    if (ship->points_added < 128) {
        return;
    }
    bg_por_ribbon_draw(ship, ship->contrail.left, 1);
    bg_por_ribbon_draw(ship, ship->contrail.right, 0);
}

/* Distance from `pos` to `eye` (inlined in the original). */
static inline f32 bg_por_eye_dist(const Vec* pos, const Vec* eye) {
    f32 dx = pos->x - eye->x;
    f32 dy = pos->y - eye->y;
    f32 dz = pos->z - eye->z;

    return mathutil_sqrt(ppc_len2(dx, dy, dz));
}

/* Distance from `pos` to the nearest camera eye of all screens. */
/* @orig main_rel 0x000DC084 */
static f32 bg_por_nearest_camera_dist(const Vec* pos) {
    u32 count = camera_get_view_num();
    Vec eye;
    f32 best;
    u32 i;

    camera_get_eye(0, &eye);
    best = bg_por_eye_dist(pos, &eye);
    for (i = 1; i < count; i++) {
        camera_get_eye((u8)i, &eye);
        /* the original's minimum macro computes the smaller distance again */
        best = (best < bg_por_eye_dist(pos, &eye)) ? best : bg_por_eye_dist(pos, &eye);
    }
    return best;
}

/* BgFuncs.model_func: no models are needed (returning 0 stops the walk). */
/* @orig main_rel 0x000DC1B8 */
s32 bg_por_model_func(s32 index, void* item) {
    (void)index;
    (void)item;
    return 0;
}

/* BgFuncs.object_func: keeps the airships ("S_SHIP", at most BG_POR_SHIP_MAX). */
/* @orig main_rel 0x000DC1C0 */
s32 bg_por_object_func(s32 index, void* item) {
    BgPorWork* work = g_bg_work.work;

    switch (index) {
        case 0: /* "S_SHIP" */
            if (work->ship_count < BG_POR_SHIP_MAX) {
                work->ships[work->ship_count].obj = item;
                work->ship_count++;
            }
            break;
    }
    return 1;
}
