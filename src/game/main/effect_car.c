/* effect_car.c - the effects of the machines (main.rel): the per-machine kind-1 effect whose update spawns
 * the machine's particles every frame, the four kind-4 collision effects of each machine, and the
 * spawners of the collision, attack, damage and course specific effects. */
/* Subsystem document: docs/game/effects.md */
/* clang-format off */
#include "game.h"
#include "main/effect_car.h"
#include "main/effect.h"
#include "main/_prolog.h"
#include "main/archive.h"
#include "main/background.h"
#include "main/bg_for.h"
#include "main/car.h"
#include "main/game_c.h"
#include "main/phys.h"
#include "main/sound.h"
#include "main/stcoli.h"
#include "dol/avload.h"
#include "dol/mathutil.h"
#include "dol/mathutil_ext.h"
#include "dol/osalloc.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/camera.h"
/* clang-format on */

/* Models of g_efcmdl_gma used by effect_car.c. */
#define EFFECT_CAR_MODEL_FLAME 14   /* the regular boost flame (kind 12) */
#define EFFECT_CAR_MODEL_GLOW 17    /* the glow that holds on to the machine (kind 14) */
#define EFFECT_CAR_MODEL_SPARK 20   /* the landing sparks (kind 24) */
#define EFFECT_CAR_MODEL_MIST 22    /* the Big Blue mist (kind 27) */
#define EFFECT_CAR_MODEL_FLASH 26   /* the boost start flash (kind 12) */
#define EFFECT_CAR_MODEL_STREAK 29  /* the scrape sparks (kind 2) */
#define EFFECT_CAR_MODEL_FIRE 10    /* 10, 11: the fire of explosions (kind 34) */
#define EFFECT_CAR_MODEL_SMOKE_PUFF 41 /* the smoke of wrecks and explosions (kind 29) */
#define EFFECT_CAR_MODEL_SMOKE 45   /* the low-energy smoke (kind 13) */
#define EFFECT_CAR_MODEL_DEBRIS 57  /* 57..61: the five debris pieces of a wreck (kind 31) */

/* Car flags (Car.flags, car.h) by what they do in effect_car.c. */
/* in the air: the boost arcs' time grows instead of running down; a wreck makes no sparks */
#define EFFECT_CAR_CF_AIRBORNE CAR_FLAG_AIRBORNE
/* starts the landing sparks */
#define EFFECT_CAR_CF_LANDED CAR_FLAG_LANDED
/* boost flame and arcs */
#define EFFECT_CAR_CF_BOOST CAR_FLAG_BOOSTING
/* like CAR_FLAG_ACTION_Y: restarts the arcs (sound 1) */
#define EFFECT_CAR_CF_ARC_START CAR_FLAG_DASH_START
/* no collision sparks */
#define EFFECT_CAR_CF_NO_HIT_SPARKS CAR_FLAG_WALL_PUSH
/* the machine explodes (effect_car_explode) while it gets no input; a bigger explosion */
#define EFFECT_CAR_CF_EXPLODE CAR_FLAG_JUST_FELL

/* Effect.flags bit set on the kind-5 arcs of the collisions (instead of EFFECT_FLAG_ARC_SPEED_GLOW); the
 * kind-5 functions do not read it. */
#define EFFECT_FLAG_ARC_COLLISION 0x00008000u

/* Per screen (camera_get_view_num screens): only the first byte is written (-1, by effect_car_init). */
typedef struct EffectCarScreen {
    /* 0x00 */ s8 unk_00;
    /* 0x01 */ u8 unused_01[0x17]; /* not used by the game */
} EffectCarScreen; /* size = 0x18 */

/* ---- .bss ------------------------------------------------------------------------------------- */

/* s_effect_car_screens */
static EffectCarScreen s_effect_car_screens[4];

/* ---- helpers ---------------------------------------------------------------------------------- */

/* A random number 0..1 (effect_rand() / 32767). */
static inline f32 effect_car_rand_unit(void) { return (f32)effect_rand() / 32767.0f; }

/* The game's random numbers (main.dol's g_rand_seed, stepped inline by the original). */
static inline s32 effect_car_game_rand(void) {
    g_rand_seed = g_rand_seed * 0x676A4B6Bu + 0x33CBu;
    return (s32)((g_rand_seed >> 16) & 0x7FFF);
}

/* x limited to lo..hi (the inlined clamp macro of the original: it tests x >= lo, then x <= hi, so a NaN
 * gives lo). */
static inline f32 effect_car_clamp(f32 x, f32 lo, f32 hi) { return !(x >= lo) ? lo : (x <= hi ? x : hi); }

/* The same clamp where the original computes in double (double constants or a double x). */
static inline f64 effect_car_clamp_d(f64 x, f64 lo, f64 hi) { return !(x >= lo) ? lo : (x <= hi ? x : hi); }

/* The distance between two points. */
static inline f32 effect_car_dist(const Vec* a, const Vec* b) {
    f32 dx = a->x - b->x;
    f32 dy = a->y - b->y;
    f32 dz = a->z - b->z;

    return mathutil_sqrt(ppc_len2(dx, dy, dz));
}

/* effect_car_clamp(effect_car_dist(a, b), lo, hi) as the original's clamp macro computes it: the distance up to
 * three times (once per test and once more for the result). */
static inline f32 effect_car_clamp_dist(const Vec* a, const Vec* b, f32 lo, f32 hi) {
    if (!(effect_car_dist(a, b) >= lo)) {
        return lo;
    }
    return (effect_car_dist(a, b) <= hi) ? effect_car_dist(a, b) : hi;
}

/* The distance from pos to the nearest camera of the camera_get_view_num() screens (inlined six times: the
 * original's minimum macro keeps the distance unless it is >= the new one, so a NaN distance is never taken, and
 * computes the new one a second time to take it). */
static inline f32 effect_car_camera_dist(const Vec* pos) {
    Vec camera_pos;
    u32 count;
    u32 i;
    f32 dist;

    count = camera_get_view_num();
    camera_get_eye(0, &camera_pos);
    dist = effect_car_dist(pos, &camera_pos);
    for (i = 1; i < count; i++) {
        camera_get_eye((u8)i, &camera_pos);
        if (dist >= effect_car_dist(pos, &camera_pos)) {
            dist = effect_car_dist(pos, &camera_pos);
        }
    }
    return dist;
}

/* Puts pos into the translation column of matrix A (the hand-written stores of the original). */
static inline void effect_car_mtxA_set_translate(const Vec* pos) {
    mathutil_scratch()->mtxa[0][3] = pos->x;
    mathutil_scratch()->mtxa[1][3] = pos->y;
    mathutil_scratch()->mtxa[2][3] = pos->z;
}

/* ---- kind 1: the effect of a machine ---------------------------------------------------------- */

/* Allocates the work block, starts at the machine and spawns the four kind-4 collision effects (one per
 * Car.wall_corners record). */
/* @orig main_rel 0x000680F8 */
void effect_car_init(Effect* effect) {
    Car* car;
    Effect tmpl;
    s32 i;
    u32 j;
    u32 count;

    effect->screen_mask = 0xFFFF;
    car = effect->owner_or_work;
    effect->model_or_work = alloc_calloc(g_main_heap, EFFECT_CAR_WORK_SIZE, "effect_car.c", 199);
    car_get_pos(effect->car_index, &effect->pos);
    memset(&tmpl, 0, sizeof(tmpl));
    tmpl.car_index = effect->car_index;
    tmpl.kind = EFFECT_KIND_CAR_HIT;
    for (i = 0; i < 4; i++) {
        tmpl.owner_or_work = &car->wall_corners[i];
        effect_spawn(&tmpl);
    }
    count = camera_get_view_num();
    for (j = 0; j < count; j++) {
        s_effect_car_screens[j].unk_00 = -1;
    }
}

/* Kind 1 free (effect_car_table_free): frees the work block effect_car_init allocated. */
/* @orig main_rel 0x00068248 */
void effect_car_free(Effect* effect) { alloc_free(g_main_heap, effect->model_or_work, "effect_car.c", 226); }

/* Follows the machine (pos, vel = this frame's movement, car_mtx, camera_dist) and spawns its effects
 * by its state: the low-energy warning sound and smoke, the recovery (Car.respawn_timer), boost flames and arcs,
 * scrape and landing sparks, Green Plant / Big Blue course effects, attack effects. Machines far from
 * every camera or drawn small (model LOD) get fewer effects; a machine without input (CAR_FLAG_NO_INPUT)
 * only the ones of effect_car_explode, effect_car_explode_check and effect_car_wreck. */
/* @orig main_rel 0x00068284 */
void effect_car_update(Effect* effect) {
    s16 car_index;
    Car* car;
    SelMachineModel* model;
    s16 lod;
    s32 no_input;
    u32 car_flags;
    u32 boosting;
    f32 speed;
    f32 camera_dist;
    f32 count;
    u32 box_flags;
    Vec car_pos;
    Vec old_pos;
    Vec delta;
    Vec up;
    Vec back;
    Vec side;
    Vec front;

    car_index = effect->car_index;
    car = effect->owner_or_work;
    no_input = 0;
    model = car_model_get((s8)car_index);
    lod = model->model_slot;
    car_get_pos(car_index, &car_pos);
    camera_dist = effect_car_camera_dist(&car_pos);
    old_pos = effect->pos;
    delta.x = car_pos.x - old_pos.x;
    delta.y = car_pos.y - old_pos.y;
    delta.z = car_pos.z - old_pos.z;
    car_flags = car_get_flags(car_index);
    speed = car_get_speed(car_index);
    /* The machine's -z axis (`back`), its up vector and their cross product (`side`). */
    car_get_orientation(car_index, effect->car_mtx);
    mathutil_mtxA_from_mtx(effect->car_mtx);
    mathutil_mtxA_tf_vec_xyz(&back, 0.0f, 0.0f, -1.0f);
    car_get_up(effect->car_index, &up);
    side.x = ppc_fnmsubs(back.z, up.y, back.y * up.z);
    side.y = ppc_fnmsubs(back.x, up.z, back.z * up.x);
    side.z = ppc_fnmsubs(back.y, up.x, back.x * up.y);
    mathutil_vec_normalize_len(&side);
    effect->pos = car_pos;
    effect->vel = delta;
    effect->camera_dist = camera_dist;

    /* Below 25 energy: the warning sound every 30 frames (every 15 below 15 energy). */
    if (car->energy < 25.0f) {
        sound_car_event_se(car->index, (u32)g_frame_counter % (u32)(car->energy < 15.0f ? 15 : 30));
    }
    /* During a respawn: a sound every 16th main loop and effect_car_ufo; nothing else once the timer is below 180. */
    if (car->respawn_timer != 0) {
        if ((g_main_loop_count & 0xF) == 0) {
            sound_se_play(0xA9092E00);
        }
        effect_car_ufo(effect, &up, car->respawn_timer);
        if (car->respawn_timer < 0xB4) {
            return;
        }
    }
    /* Nothing more for a machine out of view (a sphere of 8) that no camera follows. */
    if (camera_test_sphere(&car_pos, 8.0f) == 0 && car->camera_index == -1) {
        return;
    }
    /* Machines without controls only get the wreck/explosion effects. */
    if (car_flags & CAR_FLAG_NO_INPUT) {
        no_input = 1;
    }
    if (no_input) {
        if (car_flags & EFFECT_CAR_CF_EXPLODE) {
            effect_car_explode(effect, &up);
        }
        if (car->flags2 & CAR_FLAG2_WRECK_EXPLODE) {
            effect_car_explode(effect, &up);
        }
        if (g_game_mode == MD_STORY) {
            effect_car_explode_check(effect, &up);
        }
        if (effect->car_explode_time != 0) {
            effect->car_explode_time--;
        }
        effect_car_wreck(effect, &up);
        return;
    }

    /* A machine with input: its model is no wreck and not hidden, and the explosion state starts over. */
    model->flags &= ~SEL_MACHINE_MODEL_FLAG_WRECK;
    model->flags &= ~SEL_MACHINE_MODEL_FLAG_HIDDEN;
    effect->car_explode_time = 0;
    effect->car_exploded = 0;
    /* Nothing more for a machine that is not drawn (CAR_LOD_NONE) and that no camera follows. */
    if (lod >= CAR_LOD_NONE && car->camera_index == -1) {
        return;
    }
    if (car->energy < 25.0f && !no_input) {
        effect_car_damage_smoke(effect, &up, car->energy);
    }
    /* The first frame the machine has CAR_FLAG3_PIT (a pit area): the glow and the flares that hold on to it. */
    if (car_get_flags3(car_index) & CAR_FLAG3_PIT) {
        if (effect->flags & EFFECT_CAR_FLAG_HOLD_READY) {
            effect_car_hold_glow(effect, car->energy);
            effect_car_hold_flares(effect, &up, car->energy);
            effect->flags &= ~EFFECT_CAR_FLAG_HOLD_READY;
        }
    } else {
        effect->flags |= EFFECT_CAR_FLAG_HOLD_READY;
    }
    /* Nothing more for a machine at model slot 3 or higher that does not boost and that no camera follows. */
    if (lod >= 3 && !(car_flags & EFFECT_CAR_CF_BOOST) && car->camera_index == -1) {
        return;
    }

    boosting = car_flags & EFFECT_CAR_CF_BOOST;
    if (boosting && !no_input) {
        effect_car_boost_flame(effect);
    }
    /* car_arc_time runs down; with CAR_FLAG_AIRBORNE it grows instead (on odd frames, up to 150). */
    if (!(car_flags & EFFECT_CAR_CF_AIRBORNE)) {
        if (effect->car_arc_time != 0) {
            effect->car_arc_time--;
        }
    } else if ((f32)effect->car_arc_time < 150.0f && (g_frame_counter & 1)) {
        effect->car_arc_time++;
    }

    /* Green Plant: the course boxes 0x8..0x100 throw up particles (fewer near the course centre). */
    if (g_bg_work.bg_id == 10) {
        count = effect_car_clamp(fabsf(car_get_course(car_index)->lateral) * 0.5f - 8.0f, 0.0f, 10.0f);
        box_flags = coli_course_box_flags(&effect->pos, 0x1F8);
        if (box_flags & 0x8) {
            effect_car_leaves(effect, &up, 16);
        } else if (box_flags & 0x10) {
            effect_car_leaves(effect, &up, 8);
        } else if (box_flags & 0x20) {
            effect_car_leaves(effect, &up, 4);
        } else if (box_flags & 0x40) {
            effect_car_leaves(effect, &up, (s32)count);
        } else if (box_flags & 0x80) {
            effect_car_leaves(effect, &up, (s32)count);
        } else if (box_flags & 0x100) {
            effect_car_leaves(effect, &up, (s32)count);
        }
    }
    /* Big Blue: the course box 0x1 (water). */
    /* Spray and mist when the machine is in the water box. */
    if (g_bg_work.bg_id == BG_BIG) {
        car_get_course(car_index);
        if (coli_course_box_flags(&effect->pos, 1) & 1) {
            effect_car_water_spray(effect, &side);
            if (car_index != camera_get_current_target() || camera_get_view_num() != 0) {
                effect_car_water_mist(effect, &up);
            }
        }
    }
    if (car_get_flags3(car_index) & CAR_FLAG3_DIRT) {
        effect_car_dirt(effect);
    }
    /* Machines at model slot 2 or higher that no camera follows get the rest only half the time (at random). */
    if (lod >= 2 && effect_rand() % 2 != 0 && car->camera_index == -1) {
        return;
    }

    /* CAR_FLAG_DASH_START: 18..37 frames of arcs (car_arc_time) and machine sound 1. */
    if ((car_flags & EFFECT_CAR_CF_ARC_START) && !no_input) {
        effect->car_arc_time = (s32)(150.0f * (0.125f + 0.125f * effect_car_rand_unit()));
        sound_car_machine_se(car_index, 1);
    }
    /* CAR_FLAG_ACTION_Y: the same with machine sound 0, and the boost warp when the chase camera of a single
     * screen follows this machine. */
    if ((car_flags & CAR_FLAG_ACTION_Y) && !no_input) {
        effect->car_arc_time = (s32)(150.0f * (0.125f + 0.125f * effect_car_rand_unit()));
        sound_car_machine_se(car_index, 0);
        front.x = -back.x;
        front.y = -back.y;
        front.z = -back.z;
        if (car_index == camera_get_current_target() && camera_get_view_num() == 1 && camera_is_chase_view(0) != 0) {
            effect_car_boost_warp(effect, &front, 0, 0.0f);
        }
    }
    /* Boost arcs while boosting with arc time left. */
    if (boosting && !no_input && effect->car_arc_time != 0) {
        effect_car_boost_arcs(effect, &up);
    }
    if (!no_input) {
        effect_car_scrape_sparks(effect, &side);
    }
    /* Start landing sparks on landing, then count them down. */
    if (car_flags & EFFECT_CAR_CF_LANDED) {
        effect->car_land_time = (s32)effect_car_clamp(20.0f * speed / 1200.0f, 0.0f, 30.0f);
    }
    if (effect->car_land_time > 0) {
        effect->car_land_time--;
        effect_car_land_sparks(effect, &side);
    }
    /* Spawn the attack blur on the first attack frame. */
    if ((car_flags & CAR_FLAG_SPIN_ATTACK) || (car_flags & CAR_FLAG_SIDE_ATTACK)) {
        if (effect->flags & EFFECT_CAR_FLAG_ATTACK_READY) {
            effect_car_attack_blur(effect);
        }
        effect->flags &= ~EFFECT_CAR_FLAG_ATTACK_READY;
    } else {
        effect->flags |= EFFECT_CAR_FLAG_ATTACK_READY;
    }
    /* CAR_FLAG_WALL_HIT (the machine's flash starts): the background's "_NOISE" warp at 0.15. */
    if (car_flags & CAR_FLAG_WALL_HIT) {
        bg_noise_set(0.15f);
    }
}

/* Kind 1 draw (effect_car_table_draw): nothing. */
/* @orig main_rel 0x00068B68 */
void effect_car_draw(Effect* effect) { (void)effect; }

/* ---- collisions --------------------------------------------------------------------------------- */

/* Two machines collide (car.c car_update_event): the scrape sound by their relative movement, sparks
 * (effect_car_spawn_sparks) from both machines pushed apart along the line between them, an orange arc when the
 * collision is hard enough and effect_car_hit_flash on both when harder still (and both their cameras allow it). */
/* @orig main_rel 0x00068B6C */
void effect_car_collide(s8 index_a, s8 index_b) {
    Car* car_a;
    Car* car_b;
    SelMachineModel* model_a;
    SelMachineModel* model_b;
    s16 lod;
    s16 index;
    s32 pass;
    f32 strength;
    f32 force;
    f32 spark_strength;
    f32 jitter;
    f32 bright;
    Vec pos_a;
    Vec pos_b;
    Vec prev_a;
    Vec prev_b;
    Vec move_a;
    Vec move_b;
    Vec rel;
    Vec dir;
    Vec up_a;
    Vec up_b;
    Mtx mtx_a;
    Mtx mtx_b;
    Effect tmpl;
    f32 d;

    car_a = car_get(index_a);
    car_b = car_get(index_b);
    model_a = car_model_get(index_a);
    model_b = car_model_get(index_b);
    lod = model_a->model_slot;
    /* Skip hidden machines. */
    if (model_a->flags & SEL_MACHINE_MODEL_FLAG_HIDDEN) {
        return;
    }
    if (model_b->flags & SEL_MACHINE_MODEL_FLAG_HIDDEN) {
        return;
    }
    /* Nothing for machine A at model slot 3 or higher that no camera follows. */
    if (lod >= 3 && car_a->camera_index == -1) {
        return;
    }

    memset(&tmpl, 0, sizeof(tmpl));
    tmpl.screen_mask = 0xFFFF;
    tmpl.color_r = 255.0f;
    tmpl.color_g = 102.0f;
    tmpl.color_b = 0.0f;
    car_get_pos(index_a, &pos_a);
    car_get_pos(index_b, &pos_b);
    car_get_prev_pos(index_a, &prev_a);
    car_get_prev_pos(index_b, &prev_b);
    car_get_orientation(index_a, mtx_a);
    car_get_orientation(index_b, mtx_b);
    move_a.x = pos_a.x - prev_a.x;
    move_a.y = pos_a.y - prev_a.y;
    move_a.z = pos_a.z - prev_a.z;
    move_b.x = pos_b.x - prev_b.x;
    move_b.y = pos_b.y - prev_b.y;
    move_b.z = pos_b.z - prev_b.z;
    rel.x = move_b.x - move_a.x;
    rel.y = move_b.y - move_a.y;
    rel.z = move_b.z - move_a.z;
    dir.x = pos_b.x - pos_a.x;
    dir.y = pos_b.y - pos_a.y;
    dir.z = pos_b.z - pos_a.z;
    mathutil_vec_normalize_len(&dir);
    /* The spark directions: each machine's up vector tilted towards the other machine. The spark points: 1.6
     * from each machine towards the other. */
    car_get_up(index_a, &up_a);
    car_get_up(index_b, &up_b);
    up_a.x = up_a.x + 0.8 * dir.x;
    up_a.y = up_a.y + 0.8 * dir.y;
    up_a.z = up_a.z + 0.8 * dir.z;
    up_b.x = up_b.x - 0.8 * dir.x;
    up_b.y = up_b.y - 0.8 * dir.y;
    up_b.z = up_b.z - 0.8 * dir.z;
    mathutil_vec_set_len(&dir, &dir, 1.6f);
    pos_a.x += dir.x;
    pos_a.y += dir.y;
    pos_a.z += dir.z;
    /* The force: 3 * the squared relative movement, limited to 0.01..0.6; it is the scrape sound's strength. */
    strength = 3.0f * ppc_len2(rel.x, rel.y, rel.z);
    force = effect_car_clamp(strength, 0.01f, 0.6f);
    sound_car_scrape(index_a, force);

    tmpl.pos = pos_a;
    tmpl.vel = move_a;
    tmpl.car_index = index_a;
    mathutil_mtx_copy(mtx_a, tmpl.car_mtx);
    spark_strength = 0.3 * force;
    effect_car_spawn_sparks(&tmpl, &up_a, spark_strength, 0.7f);
    pos_b.x -= dir.x;
    pos_b.y -= dir.y;
    pos_b.z -= dir.z;
    tmpl.pos = pos_b;
    tmpl.vel = move_b;
    tmpl.car_index = index_b;
    mathutil_mtx_copy(mtx_b, tmpl.car_mtx);
    effect_car_spawn_sparks(&tmpl, &up_b, spark_strength, 0.7f);
    /* Only a force above 0.2 goes on to the arc and the flashes. */
    if (force <= 0.2f) {
        return;
    }

    /* One arc (a loop over the second of two passes). */
    for (pass = 1; pass < 2; pass++) {
        /* Pick the machine with the larger move as the arc's car. */
        memset(&tmpl, 0, sizeof(tmpl));
        index = index_a;
        if (!(ppc_len2(move_a.x, move_a.y, move_a.z) >= ppc_len2(move_b.x, move_b.y, move_b.z))) {
            index = index_b;
        }
        tmpl.car_index = index;
        tmpl.kind = EFFECT_KIND_ARC;
        tmpl.screen_mask = 1;
        if (pass == 2) {
            tmpl.flags |= EFFECT_FLAG_ARC_COLLISION;
        } else {
            tmpl.flags |= EFFECT_FLAG_ARC_SPEED_GLOW;
        }
        tmpl.pos = pos_a;
        d = 0.7f + 0.4f * effect_car_rand_unit();
        tmpl.vel.x = move_a.x * d;
        tmpl.vel.y = move_a.y * d;
        tmpl.vel.z = move_a.z * d;
        jitter = 0.1f * mathutil_sqrt(ppc_len2(move_a.x, move_a.y, move_a.z));
        tmpl.vel.x += jitter * (effect_car_rand_unit() - 0.5f);
        tmpl.vel.y += jitter * (effect_car_rand_unit() - 0.5f);
        tmpl.vel.z += jitter * (effect_car_rand_unit() - 0.5f);
        tmpl.arc_ctrl_vel.x = 1.5f * move_b.x;
        tmpl.arc_ctrl_vel.y = 1.5f * move_b.y;
        tmpl.arc_ctrl_vel.z = 1.5f * move_b.z;
        tmpl.arc_ctrl = pos_b;
        d = -ppc_dot3(tmpl.vel.x, tmpl.vel.y, tmpl.vel.z, up_a.x, up_a.y, up_a.z);
        tmpl.vel.x += d * up_a.x;
        tmpl.vel.y += d * up_a.y;
        tmpl.vel.z += d * up_a.z;
        jitter = 2.0 * mathutil_sqrt(ppc_len2(tmpl.arc_ctrl_vel.x, tmpl.arc_ctrl_vel.y, tmpl.arc_ctrl_vel.z));
        tmpl.arc_ctrl_vel.x += jitter * (effect_car_rand_unit() - 0.5f);
        tmpl.arc_ctrl_vel.y += jitter * (effect_car_rand_unit() - 0.5f);
        tmpl.arc_ctrl_vel.z += jitter * (effect_car_rand_unit() - 0.5f);
        bright = 0.8f + 0.2f * effect_car_rand_unit();
        tmpl.color_b = 0.0f;
        tmpl.color_g = 85.0f * bright / 255.0f;
        tmpl.color_r = 255.0f * (0.5f * (1.0f + bright)) / 255.0f;
        tmpl.arc_end_dir.x = up_a.x + 0.4f * (effect_car_rand_unit() - 0.5f);
        tmpl.arc_end_dir.y = up_a.y + 0.4f * (effect_car_rand_unit() - 0.5f);
        tmpl.arc_end_dir.z = up_a.z + 0.4f * (effect_car_rand_unit() - 0.5f);
        mathutil_vec_normalize_len(&tmpl.arc_end_dir);
        tmpl.arc_width_max = 24;
        effect_spawn_car(&tmpl);
    }

    /* effect_car_hit_flash on both above strength 0.5, unless a camera of the two machines shows the cockpit view
     * (zoom 0). */
    if (strength <= 0.5f) {
        return;
    }
    if (camera_get_zoom((u8)car_a->camera_index) == 0) {
        return;
    }
    if (camera_get_zoom((u8)car_b->camera_index) == 0) {
        return;
    }
    force = effect_car_clamp(0.25f * strength, 0.1f, 1.0f);
    effect_car_hit_flash(&pos_a, &move_a, force);
    effect_car_hit_flash(&pos_b, &move_b, force);
}

/* A bomb (stcoli.c main_rel 0x28184) hits machine car_index at pos (normal: the direction of the sparks,
 * strength: 0..): its sound, sparks, debris, smoke, an orange arc shooting up, the kind-38 bomb glow on the
 * machine and, from strength 0.1 on, effect_car_hit_flash. */
/* @orig main_rel 0x000694A4 */
void effect_car_bomb_hit(s16 car_index, const Vec* pos, Vec* normal, f32 strength) {
    Effect tmpl;
    Mtx mtx;
    Vec car_pos;
    Vec up;
    Vec prev_pos;
    Vec move;
    f32 d;
    f32 jitter;
    f32 bright;
    f32 force;

    sound_se_play_at(0xA9092F00, pos);
    memset(&tmpl, 0, sizeof(tmpl));
    car_get_orientation(car_index, mtx);
    car_get_pos(car_index, &car_pos);
    car_get_up(car_index, &up);
    car_get_prev_pos(car_index, &prev_pos);
    move.x = car_pos.x - prev_pos.x;
    move.y = car_pos.y - prev_pos.y;
    move.z = car_pos.z - prev_pos.z;
    tmpl.pos = *pos;
    tmpl.vel = move;
    tmpl.owner_or_work = car_get(car_index);
    tmpl.car_index = car_index;
    mathutil_mtx_copy(mtx, tmpl.car_mtx);
    tmpl.color_r = 255.0f;
    tmpl.color_g = 102.0f;
    tmpl.color_b = 0.0f;
    effect_car_spawn_sparks(&tmpl, normal, strength, 0.7f);
    effect_car_spawn_sparks(&tmpl, normal, strength, 0.7f);
    effect_car_spawn_sparks(&tmpl, normal, strength, 0.7f);
    effect_car_orbit_arc(&tmpl, &up, 100.0f);
    effect_car_orbit_arc(&tmpl, &up, 100.0f);
    effect_car_orbit_arc(&tmpl, &up, 100.0f);
    effect_car_orbit_arc(&tmpl, &up, 100.0f);
    tmpl.vel.x = 0.0f;
    tmpl.vel.y = 0.0f;
    tmpl.vel.z = 0.0f;
    effect_car_bomb_glows(&tmpl, &up, 38);
    effect_car_flame_puff(&tmpl, &up, 22, 3.5f);
    effect_car_flame_puff(&tmpl, &up, 22, 3.5f);
    effect_car_smoke(&tmpl, &up, 0, 0.1f, 30.0f);

    /* An orange arc that shoots up. */
    memset(&tmpl, 0, sizeof(tmpl));
    tmpl.car_index = car_index;
    tmpl.flags |= EFFECT_FLAG_ARC_SPEED_GLOW;
    tmpl.kind = EFFECT_KIND_ARC;
    tmpl.screen_mask = 1;
    tmpl.pos = *pos;
    d = 0.7f + 0.4f * effect_car_rand_unit();
    tmpl.vel.x = move.x * d;
    tmpl.vel.y = move.y * d;
    tmpl.vel.z = move.z * d;
    jitter = 0.1f * mathutil_sqrt(ppc_len2(move.x, move.y, move.z));
    tmpl.vel.x += jitter * (effect_car_rand_unit() - 0.5f);
    tmpl.vel.y += jitter * (effect_car_rand_unit() - 0.5f);
    tmpl.vel.z += jitter * (effect_car_rand_unit() - 0.5f);
    tmpl.arc_ctrl_vel.x = 1.5f * move.x;
    tmpl.arc_ctrl_vel.y = 1.5f * move.y;
    tmpl.arc_ctrl_vel.z = 1.5f * move.z;
    tmpl.arc_ctrl = car_pos;
    d = 23.0f - ppc_dot3(tmpl.vel.x, tmpl.vel.y, tmpl.vel.z, up.x, up.y, up.z);
    tmpl.vel.x += d * up.x;
    tmpl.vel.y += d * up.y;
    tmpl.vel.z += d * up.z;
    jitter = 2.0 * mathutil_sqrt(ppc_len2(tmpl.arc_ctrl_vel.x, tmpl.arc_ctrl_vel.y, tmpl.arc_ctrl_vel.z));
    tmpl.arc_ctrl_vel.x += jitter * (effect_car_rand_unit() - 0.5f);
    tmpl.arc_ctrl_vel.y += jitter * (effect_car_rand_unit() - 0.5f);
    tmpl.arc_ctrl_vel.z += jitter * (effect_car_rand_unit() - 0.5f);
    bright = 0.8f + 0.2f * effect_car_rand_unit();
    tmpl.color_b = 0.0f;
    tmpl.color_g = 85.0f * bright / 255.0f;
    tmpl.color_r = 255.0f * (0.5f * (1.0f + bright)) / 255.0f;
    tmpl.arc_end_dir.x = up.x + 0.4f * (effect_car_rand_unit() - 0.5f);
    tmpl.arc_end_dir.y = up.y + 0.4f * (effect_car_rand_unit() - 0.5f);
    tmpl.arc_end_dir.z = up.z + 0.4f * (effect_car_rand_unit() - 0.5f);
    mathutil_vec_normalize_len(&tmpl.arc_end_dir);
    tmpl.arc_width_max = 24;
    effect_spawn_car(&tmpl);

    /* The bomb glow on the machine (kind 38), at pos in the machine's space. */
    memset(&tmpl, 0, sizeof(tmpl));
    tmpl.car_index = car_index;
    tmpl.kind = EFFECT_KIND_BOMB_CTRL;
    tmpl.screen_mask = 1;
    tmpl.life = 60;
    mathutil_mtxA_sq_from_mtx(mtx);
    effect_car_mtxA_set_translate(&car_pos);
    mathutil_mtxA_rigid_inv_tf_point(pos, &tmpl.car_local_pos);
    tmpl.scale_target = strength;
    effect_spawn_car(&tmpl);
    if (strength <= 0.1f) {
        return;
    }
    force = effect_car_clamp(strength, 0.1f, 1.0f);
    if (camera_get_zoom((u8)car_get(car_index)->camera_index) == 0) {
        return;
    }
    effect_car_hit_flash(&car_pos, &move, force);
}

/* ---- kind 4: the collision effects of a machine (four per machine) ---------------------------- */

/* Kind 4 init (effect_car_hit_table_init): the effect is on every screen (screen_mask 0xFFFF). */
/* @orig main_rel 0x00069BBC */
void effect_car_hit_init(Effect* effect) { effect->screen_mask = 0xFFFF; }

/* Follows its Car.wall_corners record (owner_or_work). Near a camera, it starts arcs when the record's impulse and
 * the movement show a collision (CAR_FLAG_WALL_HIT) or when a physics object with PHYS_FLAG_EFFECT was
 * hit (the flag is taken back); it spawns arcs while EFFECT_CAR_HIT_ARCS is set, sparks along the impulse,
 * effect_car_hit_flash and the collision sound. */
/* @orig main_rel 0x00069BCC */
void effect_car_hit_update(Effect* effect) {
    CarWallCorner* rec;
    PhysObj* obj;
    s16 kind;
    s16 i;
    s32 stop;
    s32 count;
    f32 force;
    f32 move_len;
    f32 jitter;
    f32 bright;
    f32 spark;
    f32 lift;
    f32 d;
    Vec old_pos;
    Vec impulse;
    Vec move;
    Vec car_pos;
    Vec dir;
    Effect tmpl_dead;
    Effect tmpl_spark;
    Effect tmpl_arc;

    rec = effect->owner_or_work;
    if (rec == NULL) {
        return;
    }
    /* Skip hidden machines. */
    if (car_model_get((s8)effect->car_index)->flags & SEL_MACHINE_MODEL_FLAG_HIDDEN) {
        return;
    }
    old_pos = effect->pos;
    effect->pos = rec->pos;
    /* Only within 60 of a camera. */
    if (effect_car_camera_dist(&effect->pos) > 60.0f) {
        return;
    }
    if (car_get_flags(effect->car_index) & EFFECT_CAR_CF_NO_HIT_SPARKS) {
        return;
    }
    /* force: 4 * the length of the record's impulse (`impulse` becomes its direction); move: the corner's movement
     * this frame. */
    impulse = rec->impulse;
    force = 4.0f * mathutil_vec_normalize_len(&impulse);
    move.x = effect->pos.x - old_pos.x;
    move.y = effect->pos.y - old_pos.y;
    move.z = effect->pos.z - old_pos.z;
    move_len = mathutil_sqrt(ppc_len2(move.x, move.y, move.z));

    /* Arcs on: while hit_time runs they stop only when the force is gone, afterwards when the force is below 0.1
     * or the corner moves less than 1. */
    if (effect->hit_flags & EFFECT_CAR_HIT_ARCS) {
        stop = 0;
        if (effect->hit_time != 0) {
            effect->hit_time--;
            if (force <= 1.1920929e-07f) {
                stop = 1;
            }
        } else if (force < 0.1f || move_len < 1.0f) {
            stop = 1;
        }
        if (stop) {
            effect->hit_flags &= ~(EFFECT_CAR_HIT_ARCS | EFFECT_CAR_HIT_BURST);
        }
    } else {
        if (effect->hit_time != 0) {
            effect->hit_time--;
        }
        /* Start arcs on a fresh collision or a physics object flagged for effect. */
        if (force > 0.0f && move_len > 0.0f && (car_get_flags(effect->car_index) & CAR_FLAG_WALL_HIT)) {
            if (effect->hit_time == 0) {
                effect->hit_flags |= EFFECT_CAR_HIT_ARCS | EFFECT_CAR_HIT_BURST;
            } else {
                effect->hit_flags |= EFFECT_CAR_HIT_ARCS;
            }
            effect->hit_time = 30;
        } else if (move_len > 0.0f) {
            /* Look for a physics object that wants an effect. */
            for (kind = 0; kind < 6; kind++) {
                for (i = 0; i < phys_get_count(kind); i++) {
                    if (phys_get_obj(kind, i)->flags & PHYS_FLAG_EFFECT) {
                        impulse = phys_get_obj(kind, i)->car_momentum;
                        force = 4.0f * mathutil_vec_normalize_len(&impulse);
                        if (effect->hit_time == 0) {
                            effect->hit_flags |= EFFECT_CAR_HIT_ARCS | EFFECT_CAR_HIT_BURST;
                        } else {
                            effect->hit_flags |= EFFECT_CAR_HIT_ARCS;
                        }
                        effect->hit_time = 30;
                        obj = phys_get_obj(kind, i);
                        obj->flags &= ~PHYS_FLAG_EFFECT;
                        break;
                    }
                }
            }
        }
    }

    /* Orange arcs from the collision point (3..4 on a new collision). */
    if (effect->hit_flags & EFFECT_CAR_HIT_ARCS) {
        car_get_pos(effect->car_index, &car_pos);
        memset(&tmpl_arc, 0, sizeof(tmpl_arc));
        tmpl_arc.car_index = effect->car_index;
        tmpl_arc.kind = EFFECT_KIND_ARC;
        tmpl_arc.screen_mask = 1;
        tmpl_arc.flags |= EFFECT_FLAG_ARC_COLLISION;
        if (effect->hit_flags & EFFECT_CAR_HIT_BURST) {
            count = (effect_rand() & 1) + 3;
            effect->hit_flags &= ~EFFECT_CAR_HIT_BURST;
        } else {
            count = 1;
        }
        jitter = 0.1f * move_len;
        while (count > 0) {
            tmpl_arc.pos = effect->pos;
            d = 0.7f + 0.4f * effect_car_rand_unit();
            tmpl_arc.vel.x = move.x * d;
            tmpl_arc.vel.y = move.y * d;
            tmpl_arc.vel.z = move.z * d;
            tmpl_arc.vel.x += jitter * (effect_car_rand_unit() - 0.5f);
            tmpl_arc.vel.y += jitter * (effect_car_rand_unit() - 0.5f);
            tmpl_arc.vel.z += jitter * (effect_car_rand_unit() - 0.5f);
            tmpl_arc.arc_ctrl_vel.x = 1.5f * move.x;
            tmpl_arc.arc_ctrl_vel.y = 1.5f * move.y;
            tmpl_arc.arc_ctrl_vel.z = 1.5f * move.z;
            tmpl_arc.arc_ctrl.x = 0.5f * (tmpl_arc.pos.x + car_pos.x);
            tmpl_arc.arc_ctrl.y = 0.5f * (tmpl_arc.pos.y + car_pos.y);
            tmpl_arc.arc_ctrl.z = 0.5f * (tmpl_arc.pos.z + car_pos.z);
            d = -ppc_dot3(tmpl_arc.vel.x, tmpl_arc.vel.y, tmpl_arc.vel.z, impulse.x, impulse.y, impulse.z);
            tmpl_arc.vel.x += d * impulse.x;
            tmpl_arc.vel.y += d * impulse.y;
            tmpl_arc.vel.z += d * impulse.z;
            d = mathutil_sqrt(ppc_len2(tmpl_arc.arc_ctrl_vel.x, tmpl_arc.arc_ctrl_vel.y, tmpl_arc.arc_ctrl_vel.z));
            tmpl_arc.arc_ctrl_vel.x += d * (effect_car_rand_unit() - 0.5f);
            tmpl_arc.arc_ctrl_vel.y += d * (effect_car_rand_unit() - 0.5f);
            tmpl_arc.arc_ctrl_vel.z += d * (effect_car_rand_unit() - 0.5f);
            bright = 0.8f + 0.2f * effect_car_rand_unit();
            tmpl_arc.color_b = 0.0f;
            tmpl_arc.color_g = 85.0f * bright / 255.0f;
            tmpl_arc.color_r = 255.0f * (0.5f * (1.0f + bright)) / 255.0f;
            tmpl_arc.arc_end_dir.x = impulse.x + 0.4f * (effect_car_rand_unit() - 0.5f);
            tmpl_arc.arc_end_dir.y = impulse.y + 0.4f * (effect_car_rand_unit() - 0.5f);
            tmpl_arc.arc_end_dir.z = impulse.z + 0.4f * (effect_car_rand_unit() - 0.5f);
            mathutil_vec_normalize_len(&tmpl_arc.arc_end_dir);
            tmpl_arc.arc_width_max = 24;
            effect_spawn_car(&tmpl_arc);
            count--;
        }
    }

    /* Sparks along the impulse. */
    if (force > 0.0f && move_len > 0.0f) {
        memset(&tmpl_spark, 0, sizeof(tmpl_spark));
        tmpl_spark.screen_mask = 0xFFFF;
        tmpl_spark.car_index = effect->car_index;
        car_get_orientation(effect->car_index, tmpl_spark.car_mtx);
        tmpl_spark.color_r = 136.0f;
        tmpl_spark.color_g = 136.0f;
        tmpl_spark.color_b = 0.0f;
        spark = 0.03f * (force * move_len);
        tmpl_spark.pos = effect->pos;
        tmpl_spark.vel = move;
        d = -ppc_dot3(tmpl_spark.vel.x, tmpl_spark.vel.y, tmpl_spark.vel.z, impulse.x, impulse.y, impulse.z);
        tmpl_spark.vel.x += d * impulse.x;
        tmpl_spark.vel.y += d * impulse.y;
        tmpl_spark.vel.z += d * impulse.z;
        /* Add a lift along the impulse. */
        lift = effect_car_clamp(spark, 0.0f, 0.5f);
        tmpl_spark.vel.x += lift * impulse.x;
        tmpl_spark.vel.y += lift * impulse.y;
        tmpl_spark.vel.z += lift * impulse.z;
        spark = effect_car_clamp(spark, 0.01f, 0.4f);
        /* The spark direction: the machine's up vector plus half the impulse direction. */
        mathutil_mtxA_from_mtx(tmpl_spark.car_mtx);
        mathutil_mtxA_tf_vec_xyz(&dir, 0.0f, 1.0f, 0.0f);
        dir.x = dir.x + 0.5 * impulse.x;
        dir.y = dir.y + 0.5 * impulse.y;
        dir.z = dir.z + 0.5 * impulse.z;
        /* Spawn the two line sparks. */
        effect_car_spawn_sparks(&tmpl_spark, &dir, spark, 0.7f);
    }
    /* A hard hit (force and movement above 0.5, CAR_FLAG_WALL_HIT): effect_car_hit_flash, unless the machine's
     * camera shows the cockpit view. */
    if (force > 0.5f && move_len > 0.5f && (car_get_flags(effect->car_index) & CAR_FLAG_WALL_HIT)) {
        spark = effect_car_clamp(0.25f * force, 0.5f, 1.0f);
        if (camera_get_zoom((u8)car_get(effect->car_index)->camera_index) != 0) {
            effect_car_hit_flash(&effect->pos, &move, spark);
        }
    }
    if (car_get_flags(effect->car_index) & CAR_FLAG_WALL_HIT) {
        sound_car_hit(effect->car_index, force);
    }
    /* A template that is filled in but never spawned. */
    if (force > 0.3f && move_len > 0.3f && (car_get_flags(effect->car_index) & CAR_FLAG_WALL_HIT)) {
        memset(&tmpl_dead, 0, sizeof(tmpl_dead));
        tmpl_dead.screen_mask = 1;
        tmpl_dead.car_index = effect->car_index;
        car_get_orientation(effect->car_index, tmpl_dead.car_mtx);
        tmpl_dead.pos = effect->pos;
        tmpl_dead.vel = move;
    }
}

/* ---- the effects spawned by the kind-1 update --------------------------------------------------- */

/* While boosting: blue-white arcs from the machine's Car.contact_points points (pushed out sideways, from the
 * machine's position along its movement), at a rate that depends on the number of screens and boosting
 * machines. */
/* @orig main_rel 0x0006A7A4 */
void effect_car_boost_arcs(Effect* effect, const Vec* up) {
    Mtx mtx;
    Car* car;
    CarContactPoint* rec;
    Effect tmpl;
    u32 i;
    s32 boosting;
    s32 n;
    f32 bright;
    f32 d;
    f32 lift;

    mathutil_mtx_copy(effect->car_mtx, mtx);
    car = effect->owner_or_work;
    car_model_get((s8)effect->car_index);
    /* The rate, by the number of screens: */
    switch (camera_get_view_num()) {
    /* One screen: every third frame for a machine no camera follows, the other two frames for a followed one. */
    case 1:
        if (car->camera_index == -1) {
            if ((u32)g_frame_counter % 3 != 0) {
                return;
            }
        } else {
            if ((u32)g_frame_counter % 3 == 0) {
                return;
            }
        }
        break;
    /* Two screens: on even frames. */
    case 2:
        if (g_frame_counter & 1) {
            return;
        }
        break;
    /* Three or four screens: by how many of the machines 0..view count boost. */
    case 3:
    case 4:
        boosting = 0;
        for (i = 0; i <= camera_get_view_num(); i++) {
            if (car_get_flags(i) & EFFECT_CAR_CF_BOOST) {
                boosting++;
            }
        }
        switch (boosting) {
        /* Four boosting machines: spawn every 15 frames. */
        case 4:
            if ((u32)g_frame_counter % 15 != 0) {
                return;
            }
            break;
        /* Three boosting machines: spawn every 10 frames. */
        case 3:
            if ((u32)g_frame_counter % 10 != 0) {
                return;
            }
            break;
        /* Any other number: every 5 frames. */
        case 2:
            if ((u32)g_frame_counter % 5 != 0) {
                return;
            }
            break;
        default:
            if ((u32)g_frame_counter % 5 != 0) {
                return;
            }
            break;
        }
        break;
    /* Any other screen count: as one screen. */
    default:
        if (car->camera_index == -1) {
            if ((u32)g_frame_counter % 3 != 0) {
                return;
            }
        } else {
            if ((u32)g_frame_counter % 3 == 0) {
                return;
            }
        }
        break;
    }

    rec = car->contact_points;
    memset(&tmpl, 0, sizeof(tmpl));
    tmpl.car_index = effect->car_index;
    tmpl.kind = EFFECT_KIND_ARC;
    tmpl.screen_mask = 0xFFFF;
    tmpl.camera_dist = effect->camera_dist;
    /* Pick a bright blue-white colour and a jittered end direction. */
    bright = 0.8f + 0.2f * effect_car_rand_unit();
    tmpl.color_r = 128.0f * bright / 255.0f;
    tmpl.color_g = 224.0f * bright / 255.0f;
    tmpl.color_b = 255.0f * (0.5f * (1.0f + bright)) / 255.0f;
    tmpl.arc_end_dir.x = up->x + 0.4f * (effect_car_rand_unit() - 0.5f);
    tmpl.arc_end_dir.y = up->y + 0.4f * (effect_car_rand_unit() - 0.5f);
    tmpl.arc_end_dir.z = up->z + 0.4f * (effect_car_rand_unit() - 0.5f);
    mathutil_vec_normalize_len(&tmpl.arc_end_dir);
    tmpl.arc_width_max = 18;
    /* Skip the arcs if the effect is outside the view frustum. */
    if (camera_test_sphere(&effect->pos, 8.0f) == 0) {
        return;
    }
    mathutil_mtxA_sq_from_mtx(mtx);
    effect_car_mtxA_set_translate(&effect->pos);
    /* Spawn one arc per contact point that is not off. */
    for (n = 4; n > 0; n--, rec++) {
        if (rec->flags & CAR_CONTACT_FLAG_OFF) {
            continue;
        }
        /* The point moved out sideways in the machine's space (more for the machine of a camera's screen
         * that shows no cockpit view). */
        tmpl.pos = rec->pos;
        mathutil_mtxA_rigid_inv_tf_point(&tmpl.pos, &tmpl.pos);
        tmpl.pos.x = tmpl.pos.x * 2.0;
        if (car->camera_index != -1 && camera_is_chase_view((u8)car->camera_index) != 0 &&
            camera_get_zoom((u8)car->camera_index) == 0) {
            tmpl.pos.x *= 1.5f;
            tmpl.pos.z -= 1.0f;
        }
        mathutil_mtxA_tf_point(&tmpl.pos, &tmpl.pos);
        /* The velocity: 0.7..1.1 of the machine's movement, without its part along up. */
        d = 0.7f + 0.4f * effect_car_rand_unit();
        tmpl.vel.x = effect->vel.x * d;
        tmpl.vel.y = effect->vel.y * d;
        tmpl.vel.z = effect->vel.z * d;
        d = -ppc_dot3(tmpl.vel.x, tmpl.vel.y, tmpl.vel.z, up->x, up->y, up->z);
        tmpl.vel.x += d * up->x;
        tmpl.vel.y += d * up->y;
        tmpl.vel.z += d * up->z;
        /* Occasionally add a lift along up, stronger at higher speed. */
        if (effect_rand() % 3 == 0) {
            lift = (0.4f + 0.3f * effect_car_rand_unit()) * effect_car_clamp(car->speed / 500.0f - 0.2f, 0.0f, 1.0f);
            tmpl.vel.x += lift * up->x;
            tmpl.vel.y += lift * up->y;
            tmpl.vel.z += lift * up->z;
        }
        tmpl.pos.x -= tmpl.vel.x;
        tmpl.pos.y -= tmpl.vel.y;
        tmpl.pos.z -= tmpl.vel.z;
        /* arc_ctrl: half-way between the point and the machine, 0.3 higher; it moves at 1.5 times the machine's
         * movement. */
        tmpl.arc_ctrl.x = 0.5f * (tmpl.pos.x + effect->pos.x);
        tmpl.arc_ctrl.y = 0.3f + 0.5f * (tmpl.pos.y + effect->pos.y);
        tmpl.arc_ctrl.z = 0.5f * (tmpl.pos.z + effect->pos.z);
        tmpl.arc_ctrl_vel.x = 1.5f * effect->vel.x;
        tmpl.arc_ctrl_vel.y = 1.5f * effect->vel.y;
        tmpl.arc_ctrl_vel.z = 1.5f * effect->vel.z;
        d = mathutil_sqrt(ppc_len2(tmpl.arc_ctrl_vel.x, tmpl.arc_ctrl_vel.y, tmpl.arc_ctrl_vel.z));
        tmpl.arc_ctrl_vel.x += d * (effect_car_rand_unit() - 0.5f);
        tmpl.arc_ctrl_vel.y += d * (effect_car_rand_unit() - 0.5f);
        tmpl.arc_ctrl_vel.z += d * (effect_car_rand_unit() - 0.5f);
        effect_spawn_car(&tmpl);
    }
}

/* Scrape sparks (kind 2, efcmdl model EFFECT_CAR_MODEL_STREAK): for each Car.contact_points record that scrapes
 * (CAR_CONTACT_FLAG_SCRAPE) and moves sideways out of the machine faster than 1 (left records to the left,
 * right ones to the right), 1..3 streaks spread along its movement, by that sideways speed. Every 5th frame
 * only, except for a single screen's own machine. On those frames it also sets g_sound_car_level (sound.c,
 * scrape sound) of the machine to half the sum of the scrape strengths. */
/* @orig main_rel 0x0006AF70 */
void effect_car_scrape_sparks(Effect* effect, const Vec* side) {
    Mtx mtx;
    Car* car;
    CarContactPoint* rec;
    Effect tmpl;
    s32 n;
    s32 j;
    s32 count;
    s32 flip;
    f32 amount;
    f32 out;
    f32 len;
    f32 rest;
    f32 t;
    f32 u;
    f32 push;
    f32 c;
    Vec diff;
    Vec from;
    Vec to;

    amount = 0.0f;
    mathutil_mtx_copy(effect->car_mtx, mtx);
    car = effect->owner_or_work;
    tmpl.screen_mask = 0; /* 0: the template is not set up yet */
    rec = car->contact_points;
    if (camera_get_view_num() >= 2 || car->camera_index == -1) {
        if ((u32)g_frame_counter % 5 != 0) {
            return;
        }
    }
    for (n = 4; n > 0; n--, rec++) {
        flip = 0;
        if (rec->flags & CAR_CONTACT_FLAG_OFF) {
            continue;
        }
        if (!(rec->flags & CAR_CONTACT_FLAG_SCRAPE)) {
            continue;
        }
        diff.x = rec->pos.x - rec->prev_pos.x;
        diff.y = rec->pos.y - rec->prev_pos.y;
        diff.z = rec->pos.z - rec->prev_pos.z;
        out = ppc_dot3(diff.x, diff.y, diff.z, side->x, side->y, side->z);
        if (out > 0.0f) {
            if (n == 3 || n == 1) {
                continue;
            }
        } else {
            if (n == 4 || n == 2) {
                continue;
            }
            flip = 1;
            out *= -1.0f;
        }
        out -= 1.0f;
        if (out < 0.0f) {
            continue;
        }
        if (out > 1.0f) {
            out = 1.0f;
        }
        amount += out;
        if (tmpl.screen_mask == 0) {
            memset(&tmpl, 0, sizeof(tmpl));
            tmpl.car_index = effect->car_index;
            tmpl.kind = EFFECT_KIND_STREAK;
            tmpl.screen_mask = 3;
            tmpl.model_or_work = g_efcmdl_gma->models[EFFECT_CAR_MODEL_STREAK].model;
        }
        tmpl.vel.x = 0.93f * diff.x;
        tmpl.vel.y = 0.93f * diff.y;
        tmpl.vel.z = 0.93f * diff.z;
        push = ppc_dot3(tmpl.vel.x, tmpl.vel.y, tmpl.vel.z, rec->normal.x, rec->normal.y, rec->normal.z);
        tmpl.vel.x -= push * rec->normal.x;
        tmpl.vel.y -= push * rec->normal.y;
        tmpl.vel.z -= push * rec->normal.z;
        tmpl.vel.x += 0.8f * (effect_car_rand_unit() - 0.5);
        tmpl.vel.y += 0.8f * (effect_car_rand_unit() - 0.5);
        tmpl.vel.z += 0.8f * (effect_car_rand_unit() - 0.5);
        push = 0.8f * effect_car_clamp(out, 0.3f, 1.0f);
        tmpl.vel.x += rec->normal.x * push;
        tmpl.vel.y += rec->normal.y * push;
        tmpl.vel.z += rec->normal.z * push;
        if (flip) {
            push = -effect_car_clamp(out, 0.3f, 1.0f);
            tmpl.vel.x += side->x * push;
            tmpl.vel.y += side->y * push;
            tmpl.vel.z += side->z * push;
        } else {
            push = effect_car_clamp(out, 0.3f, 1.0f);
            tmpl.vel.x += side->x * push;
            tmpl.vel.y += side->y * push;
            tmpl.vel.z += side->z * push;
        }
        if (n == 3 || n == 4) {
            tmpl.flags |= EFFECT_FLAG_STREAK_HALF;
        }
        from = rec->prev_pos;
        to = rec->pos;
        len = effect_car_clamp_dist(&to, &from, 0.0f, 5.0f);
        rest = len;
        if (len > 4.0f) {
            count = 3;
        } else if (len > 2.0f) {
            count = 2;
        } else {
            count = 1;
        }
        for (j = 0; j < count; j++) {
            t = rest / len;
            u = 1.0f - t;
            tmpl.life = (s32)(60.0f * (0.05f + 0.08f * (out * effect_car_rand_unit())));
            /* The interpolated position is overwritten with `to` right away (as in the original). */
            tmpl.pos.x = to.x * t + from.x * u;
            tmpl.pos.y = to.y * t + from.y * u;
            tmpl.pos.z = to.z * t + from.z * u;
            tmpl.pos = to;
            tmpl.pos.x += 0.8f * (effect_car_rand_unit() - 0.5f);
            tmpl.pos.y += 0.8f * (effect_car_rand_unit() - 0.5f);
            tmpl.pos.z += 0.8f * (effect_car_rand_unit() - 0.5f);
            tmpl.pos.x -= tmpl.vel.x * 1.0f;
            tmpl.pos.y -= tmpl.vel.y * 1.0f;
            tmpl.pos.z -= tmpl.vel.z * 1.0f;
            tmpl.scale_target = (0.5f + 0.3f * effect_car_rand_unit()) * 0.5f;
            tmpl.scale = (0.4f + 0.2f * (out * effect_car_rand_unit())) * 0.5f;
            c = 0.5f + 0.3f * effect_car_rand_unit();
            tmpl.color_g = 0.5f * c;
            tmpl.color_r = 0.8f * c;
            tmpl.color_b = 0.5f * c;
            effect_spawn_car(&tmpl);
            rest -= 2.0f;
        }
    }
    g_sound_car_level[car->index] = 0.5f * amount; /* g_sound_car_level, owned by sound.c */
}

/* Landing sparks (kind 24, efcmdl model EFFECT_CAR_MODEL_SPARK) along the movement of every Car.contact_points
 * point, one every 2 units, thrown up along the surface normal; single screen only, every 5th frame for
 * computer machines. */
/* @orig main_rel 0x0006B8A4 */
void effect_car_land_sparks(Effect* effect, const Vec* side) {
    Mtx mtx;
    Car* car;
    CarContactPoint* rec;
    Effect tmpl;
    s32 n;
    f32 speed2;
    f32 push;
    f32 jitter;
    f32 len;
    f32 rest;
    f32 t;
    f32 u;
    f32 c;
    Vec from;
    Vec to;

    mathutil_mtx_copy(effect->car_mtx, mtx);
    car = effect->owner_or_work;
    tmpl.screen_mask = 0; /* 0: the template is not set up yet */
    rec = car->contact_points;
    /* A machine no camera follows: every fifth frame only. */
    if (car->camera_index == -1 && (u32)g_frame_counter % 5 != 0) {
        return;
    }
    if (camera_get_view_num() >= 2) {
        return;
    }
    /* Walk the four contact points, skipping points that do not reach the ground. */
    for (n = 4; n > 0; n--, rec++) {
        if (rec->flags & CAR_CONTACT_FLAG_OFF) {
            continue;
        }
        /* The squared movement, at most 0.9 (for the sparks' life and size). */
        speed2 = ppc_len2(effect->vel.x, effect->vel.y, effect->vel.z);
        if (speed2 > 0.9f) {
            speed2 = 0.9f;
        }
        /* Set up the spark template once, then reuse it for every point. */
        if (tmpl.screen_mask == 0) {
            memset(&tmpl, 0, sizeof(tmpl));
            tmpl.car_index = effect->car_index;
            tmpl.kind = EFFECT_KIND_JUMP_PTCL;
            tmpl.screen_mask = 1;
            tmpl.model_or_work = g_efcmdl_gma->models[EFFECT_CAR_MODEL_SPARK].model;
        }
        /* Sparks inherit most of the machine's velocity. */
        tmpl.vel.x = effect->vel.x * 0.8f;
        tmpl.vel.y = effect->vel.y * 0.8f;
        tmpl.vel.z = effect->vel.z * 0.8f;
        /* Push sideways along side; reversed for two of the points. */
        push = 0.3f;
        if (n == 3 || n == 1) {
            push *= -1.0f;
        }
        tmpl.vel.x += side->x * push;
        tmpl.vel.y += side->y * push;
        tmpl.vel.z += side->z * push;
        jitter = 0.01f * mathutil_sqrt(ppc_len2(tmpl.vel.x, tmpl.vel.y, tmpl.vel.z));
        tmpl.vel.x += jitter * (effect_car_rand_unit() - 0.5f);
        tmpl.vel.y += jitter * (effect_car_rand_unit() - 0.5f);
        tmpl.vel.z += jitter * (effect_car_rand_unit() - 0.5f);
        /* Remove the velocity along the surface normal, then add 0.8 along it. */
        push = ppc_dot3(tmpl.vel.x, tmpl.vel.y, tmpl.vel.z, rec->normal.x, rec->normal.y, rec->normal.z);
        tmpl.vel.x -= push * rec->normal.x;
        tmpl.vel.y -= push * rec->normal.y;
        tmpl.vel.z -= push * rec->normal.z;
        tmpl.vel.x += rec->normal.x * 0.8f;
        tmpl.vel.y += rec->normal.y * 0.8f;
        tmpl.vel.z += rec->normal.z * 0.8f;
        /* Spread sparks along the movement from prev_pos to pos. */
        from = rec->prev_pos;
        to = rec->pos;
        len = effect_car_dist(&to, &from);
        rest = len;
        /* One spark every 2 units of travel. */
        while (rest > 0.0f) {
            t = rest / len;
            u = 1.0f - t;
            /* Life and size grow with the clamped speed. */
            tmpl.life = (s32)(60.0f * (0.1f + 0.05f * (speed2 * effect_car_rand_unit())));
            tmpl.pos.x = to.x * t + from.x * u;
            tmpl.pos.y = to.y * t + from.y * u;
            tmpl.pos.z = to.z * t + from.z * u;
            tmpl.scale_target = 0.3f + 0.1f * effect_car_rand_unit();
            tmpl.scale = 0.3f + 0.2 * (speed2 * effect_car_rand_unit());
            tmpl.pos.x += tmpl.scale * rec->normal.x;
            tmpl.pos.y += tmpl.scale * rec->normal.y;
            tmpl.pos.z += tmpl.scale * rec->normal.z;
            tmpl.pos.x -= 0.8f * tmpl.vel.x;
            tmpl.pos.y -= 0.8f * tmpl.vel.y;
            tmpl.pos.z -= 0.8f * tmpl.vel.z;
            tmpl.pos.x += 0.1f * (effect_car_rand_unit() - 0.5f);
            tmpl.pos.y += 0.1f * (effect_car_rand_unit() - 0.5f);
            tmpl.pos.z += 0.1f * (effect_car_rand_unit() - 0.5f);
            /* Grey spark colour, randomised. */
            c = 0.5f * (0.5f + 0.5f * effect_car_rand_unit());
            tmpl.color_r = c;
            tmpl.color_g = c;
            tmpl.color_b = c;
            effect_spawn_car(&tmpl);
            rest -= 2.0f;
        }
    }
}

/* The boost flame (kind 12 quads stretched behind the machine, in the machine's colour): on a boost start
 * (CAR_FLAG_ACTION_Y while moving forward) a big flash (efcmdl model EFFECT_CAR_MODEL_FLASH, second pool)
 * for 15 frames, else one regular flame (EFFECT_CAR_MODEL_FLAME) a frame, sized by the speed. Only near
 * the camera when the camera follows a machine. */
/* @orig main_rel 0x0006BFB8 */
void effect_car_boost_flame(Effect* effect) {
    Car* car;
    u32 car_flags;
    u8 count;
    f32 jitter;
    f32 speed;
    f32 bright;
    f32 r;
    f32 g;
    f32 b;
    f32 scale_target_rate;
    f32 scale_rate;
    Vec local;
    Effect tmpl;

    car = effect->owner_or_work;
    car_flags = car_get_flags(effect->car_index);
    car_model_get((s8)effect->car_index);
    /* Nothing out of view, or more than 100 from every camera while the current view chases its machine. */
    if (camera_test_sphere(&effect->pos, 4.0f) == 0) {
        return;
    }
    if (camera_is_chase_view(camera_get_current_view()) != 0) {
        if (effect_car_camera_dist(&car->pos) > 100.0f) {
            return;
        }
    }

    memset(&tmpl, 0, sizeof(tmpl));
    tmpl.car_index = effect->car_index;
    tmpl.kind = EFFECT_KIND_BELT;
    tmpl.screen_mask = 0xFFFF;
    tmpl.model_or_work = g_efcmdl_gma->models[EFFECT_CAR_MODEL_FLASH].model;
    /* (tmpl.vel is still zero here, so the jitter is 0) */
    jitter = 0.1f * mathutil_sqrt(ppc_len2(tmpl.vel.x, tmpl.vel.y, tmpl.vel.z));
    tmpl.vel.x = effect->vel.x + jitter * (effect_car_rand_unit() - 0.5f);
    tmpl.vel.y = effect->vel.y + jitter * (effect_car_rand_unit() - 0.5f);
    tmpl.vel.z = effect->vel.z + jitter * (effect_car_rand_unit() - 0.5f);
    /* The movement in the machine's frame, reversed (sideways and up only 0.3 of it). */
    mathutil_mtxA_sq_from_mtx(effect->car_mtx);
    mathutil_mtxA_rigid_inv_tf_vec(&tmpl.vel, &local);
    local.x = local.x * -0.3;
    local.y = local.y * -0.3;
    local.z = local.z * -1.0;
    tmpl.vel = local;
    speed = car_get_speed(effect->car_index);
    bright = 0.3f + 0.2f * effect_car_rand_unit();
    switch (car->machine) {
    case 2:
    case 10:
    case 23:
    case 28:
    case 35:
    case 36:
    case 38:
        r = 0.9f;
        g = 0.8f;
        b = 0.5f;
        break;
    case 0:
    case 4:
    case 7:
    case 19:
    case 20:
    case 24:
    case 37:
    case 40:
        r = 0.9f;
        g = 0.6f;
        b = 0.5f;
        break;
    case 5:
    case 14:
    case 16:
    case 17:
    case 26:
    case 39:
        r = 0.5f;
        g = 0.9f;
        b = 0.5f;
        break;
    case 3:
    case 6:
    case 11:
    case 12:
    case 13:
    case 18:
    case 27:
    case 31:
    case 32:
        r = 0.4f;
        g = 0.4f;
        b = 0.9f;
        break;
    case 8:
    case 21:
    case 22:
    case 25:
    case 29:
    case 30:
    case 33:
        r = 0.5f;
        g = 0.4f;
        b = 0.5f;
        break;
    default: /* 1, 9, 15, 34 and the custom machines */
        r = 0.9f;
        g = 0.9f;
        b = 0.9f;
        break;
    }
    tmpl.color_r = r * bright;
    tmpl.color_g = g * bright;
    tmpl.color_b = b * bright;

    /* A boost start (CAR_FLAG_ACTION_Y, moving along the machine's -z and not steeply up or down): the big flash,
     * and 15 frames without regular flames. */
    if ((car_flags & CAR_FLAG_ACTION_Y) && tmpl.vel.z > 0.0 && fabs(tmpl.vel.y) < 0.8) {
        effect->car_boost_flash = 15;
        tmpl.end_follows = 0;
        /* No flash for a machine whose chase camera shows the cockpit view (zoom 0). */
        if (car->camera_index != -1 && camera_is_chase_view((u8)car->camera_index) != 0 &&
            camera_get_zoom((u8)car->camera_index) == 0) {
            return;
        }
        tmpl.end_pos.x = 0.0f;
        tmpl.end_pos.y = 0.2f;
        tmpl.end_pos.z = -tmpl.vel.z;
        tmpl.life = (s32)(20.0f + 10.0f * effect_car_rand_unit());
        tmpl.scale_target = 5.0f + effect_car_rand_unit();
        tmpl.scale = 30.0 + 3.0 * effect_car_rand_unit();
        tmpl.drag = 0.001f * effect_car_rand_unit();
        tmpl.spread = 1.0f;
        tmpl.drag_target = 0.001f + 0.002f * effect_car_rand_unit();
        effect_spawn_car_b(&tmpl);
    }

    /* During the flash, skip the regular flame; otherwise spawn one. */
    if (effect->car_boost_flash > 0) {
        effect->car_boost_flash--;
        count = 0;
    } else {
        count = 1;
    }
    /* Regular flame sizes scale with speed. */
    scale_target_rate = speed / 10000.0f;
    tmpl.end_follows = 1;
    scale_rate = speed / 3000.0f;
    while (count != 0) {
        tmpl.life = (s32)(10.0f + 10.0f * effect_car_rand_unit());
        tmpl.model_or_work = g_efcmdl_gma->models[EFFECT_CAR_MODEL_FLAME].model;
        tmpl.end_pos.x = 1.9f * (effect_car_rand_unit() - 0.5f);
        tmpl.end_pos.y = 0.8f + 0.4f * effect_car_rand_unit();
        tmpl.end_pos.z = 0.3f * (effect_car_rand_unit() - 0.5f);
        /* Seen from the cockpit: the far end 1 farther out to its side, 0.5 higher and 5 along -z. */
        if (car->camera_index != -1 && camera_is_chase_view((u8)car->camera_index) != 0 &&
            camera_get_zoom((u8)car->camera_index) == 0) {
            if (tmpl.end_pos.x > 0.0f) {
                tmpl.end_pos.x += 1.0f;
            } else {
                tmpl.end_pos.x -= 1.0f;
            }
            tmpl.end_pos.y += 0.5f;
            tmpl.end_pos.z -= 5.0f;
        }
        tmpl.scale_target = 0.001f + scale_target_rate * effect_car_rand_unit();
        tmpl.scale = 0.01f + scale_rate * effect_car_rand_unit();
        tmpl.drag = 0.05f * effect_car_rand_unit();
        tmpl.spread = 0.5f;
        tmpl.drag_target = 0.05f + 0.05f * effect_car_rand_unit();
        effect_spawn_car(&tmpl);
        count--;
    }
}

/* Low energy (below 25): smoke puffs (kind 13, efcmdl model EFFECT_CAR_MODEL_SMOKE) from the back of the
 * machine, darker and bigger the lower the energy, more and longer behind faster machines (1 at
 * walking pace, 5 from 1000 km/h); a third of the frames, every other frame unless it is the machine of
 * the single screen. */
/* @orig main_rel 0x0006C87C */
void effect_car_damage_smoke(Effect* effect, const Vec* up, f32 energy) {
    Effect tmpl;
    Vec back;
    u8 count;
    f32 speed;
    f32 life_scale;
    f32 jitter;
    f32 drift;
    f32 grow;
    f32 brightness;
    f32 drag_target;
    f32 b;

    speed = car_get_speed(effect->car_index);
    if (effect_rand() % 3 != 0) {
        return;
    }
    /* On multi-view or when not the followed machine, only even frames spawn. */
    if (camera_get_view_num() >= 2 || effect->car_index != camera_get_current_target()) {
        if (g_frame_counter & 1) {
            return;
        }
    }
    /* Below 100 km/h one time in three, else three times in four. */
    if (speed < 100.0f) {
        if (effect_rand() % 3 != 0) {
            return;
        }
    } else if (effect_rand() % 4 == 0) {
        return;
    }

    memset(&tmpl, 0, sizeof(tmpl));
    tmpl.car_index = effect->car_index;
    tmpl.kind = EFFECT_KIND_SMOKE;
    tmpl.screen_mask = 0xFFFF;
    tmpl.model_or_work = g_efcmdl_gma->models[EFFECT_CAR_MODEL_SMOKE].model;
    back.x = 0.0f;
    back.y = 0.1f;
    back.z = 1.5f;
    mathutil_mtxA_sq_from_mtx(effect->car_mtx);
    effect_car_mtxA_set_translate(&effect->pos);
    mathutil_mtxA_tf_point(&back, &back);
    count = 0; /* (left unset for a NaN speed in the original) */
    if (speed < 500.0f) {
        count = 1;
    }
    if (500.0f <= speed && speed < 800.0f) {
        count = 2;
    }
    if (800.0f <= speed && speed < 1000.0f) {
        count = 3;
    }
    if (1000.0f <= speed) {
        count = 5;
    }
    life_scale = speed / 1250.0f;
    drift = speed / 2500.0f;
    grow = speed / 5000.0f;
    brightness = 119.0 - 2.5 * energy;
    drag_target = 0.02 + speed / 1000.0f;
    while (count != 0) {
        tmpl.pos = back;
        tmpl.vel = effect->vel;
        tmpl.life = (s32)(60.0f * (0.2f + 2.0f * effect_car_rand_unit()));
        tmpl.life = (s32)(tmpl.life * effect_car_clamp_d(1.0 - life_scale, 0.4, 1.0));
        jitter = -(energy / 300.0f) + effect_car_clamp_d(life_scale, 0.2f, 0.8);
        tmpl.vel.x += jitter * (effect_car_rand_unit() - 0.5);
        tmpl.vel.z += jitter * (effect_car_rand_unit() - 0.5);
        tmpl.vel.x += up->x * drift;
        tmpl.pos.x -= tmpl.vel.x;
        tmpl.vel.y += up->y * drift;
        tmpl.pos.y -= tmpl.vel.y;
        tmpl.vel.z += up->z * drift;
        tmpl.pos.z -= tmpl.vel.z;
        tmpl.scale = 0.1 + effect_car_clamp_d(grow, 0.0, 0.2);
        tmpl.scale_target = (12.0 - 0.16 * energy) +
                            effect_car_rand_unit() * effect_car_clamp_d(0.05 * speed, 5.0, 50.0);
        b = 0.8f + 0.2f * effect_car_rand_unit();
        tmpl.color_g = brightness * b / 255.0f;
        tmpl.color_b = brightness * b / 255.0f;
        tmpl.color_r = brightness * (0.5f * (1.0f + b)) / 255.0f;
        tmpl.drag_target = drag_target;
        tmpl.roll_speed = 0x222;
        tmpl.drag = 3e-4 * effect_car_rand_unit();
        effect_spawn_car(&tmpl);
        count--;
    }
}

/* Two line sparks (kind 15) at src's position (its velocity first limited to 5), thrown along dir (whose
 * length is set to 0.3 + 1.2 * strength, 0.2..1.3), with `spread` random velocity, in src's colour (0..255)
 * and its car_mtx as ground frame; they live longer the stronger (0.3..0.6) and slow down more behind
 * faster machines. src->vel and *dir are changed. */
/* @orig main_rel 0x0006CF3C */
void effect_car_spawn_sparks(Effect* src, Vec* dir, f32 strength, f32 spread) {
    Effect tmpl;
    u8 count;
    s16 spark_ac_value;
    s16 spark_ac_raw;
    f32 speed;
    f32 drag_target;
    f32 life_scale;
    f32 b;
    f64 dir_len;
    f64 spark_a0_value;

    speed = car_get_speed(src->car_index);
    memset(&tmpl, 0, sizeof(tmpl));
    tmpl.kind = EFFECT_KIND_SPARK;
    drag_target = 0.003 + speed / 20000.0f;
    spark_ac_raw = (s32)(44.0f * strength);
    tmpl.car_index = src->car_index;
    spark_a0_value = 0.6 * strength;
    dir_len = 0.3 + 1.2f * strength;
    tmpl.screen_mask = 0xFFFF;
    count = 2;
    while (count != 0) {
        if (mathutil_sqrt(ppc_len2(src->vel.x, src->vel.y, src->vel.z)) > 5.0f) {
            mathutil_vec_set_len(&src->vel, &src->vel, 5.0f);
        }
        tmpl.pos = src->pos;
        tmpl.vel = src->vel;
        mathutil_mtx_copy(src->car_mtx, tmpl.ground_rot);
        tmpl.ground_pos = src->pos;
        life_scale = effect_car_clamp(strength, 0.3f, 0.6f);
        tmpl.life = (s32)(60.0f * (0.5f + 0.5f * effect_car_rand_unit()) * life_scale);
        tmpl.vel.x += spread * (effect_car_rand_unit() - 0.5);
        tmpl.vel.y += spread * (effect_car_rand_unit() - 0.5);
        tmpl.vel.z += spread * (effect_car_rand_unit() - 0.5);
        mathutil_vec_set_len(dir, dir, effect_car_clamp_d(dir_len, 0.2, 1.3));
        tmpl.vel.x += dir->x;
        tmpl.vel.y += dir->y;
        tmpl.vel.z += dir->z;
        /* They start one step of src's velocity back. */
        tmpl.pos.x -= src->vel.x;
        tmpl.pos.y -= src->vel.y;
        tmpl.pos.z -= src->vel.z;
        tmpl.spark_unk_A0 = effect_car_clamp_d(spark_a0_value, 0.2, 0.4);
        if (spark_ac_raw < 6) {
            spark_ac_value = 6;
        } else {
            spark_ac_value = 18;
            if (spark_ac_raw <= 18) {
                spark_ac_value = spark_ac_raw;
            }
        }
        tmpl.spark_unk_AC = spark_ac_value;
        b = 0.8f + 0.2f * effect_car_rand_unit();
        tmpl.color_r = src->color_r * (0.5f * (1.0f + b)) / 255.0f;
        tmpl.color_g = src->color_g * b / 255.0f;
        tmpl.color_b = src->color_b * b / 255.0f;
        tmpl.drag_target = drag_target;
        tmpl.drag = 0.0005f * effect_car_rand_unit();
        effect_spawn_car(&tmpl);
        count--;
    }
}

/* The first frame of the machine's CAR_FLAG3_PIT (car_get_flags3): orange flares (kind 17, EFFECT_FLAG_HOLD)
 * circling the machine's point Car.effect_point at distance 4, three for the single screen's own machine, else
 * one; in the second pool for machines a camera follows. (up and energy are not used.) */
/* @orig main_rel 0x0006D488 */
void effect_car_hold_flares(Effect* effect, const Vec* up, f32 energy) {
    Effect tmpl;
    Vec point;
    Vec offset;
    u16 count;

    (void)up;
    (void)energy;
    car_get_effect_point(effect->car_index, &point);
    memset(&tmpl, 0, sizeof(tmpl));
    tmpl.flags |= EFFECT_FLAG_HOLD;
    tmpl.car_index = effect->car_index;
    tmpl.kind = EFFECT_KIND_FLARE;
    tmpl.screen_mask = 0xFFFF;
    if (camera_get_view_num() >= 2 || effect->car_index != camera_get_current_target()) {
        count = 1;
    } else {
        count = 3;
    }
    while (count != 0) {
        tmpl.rot_x = (s16)effect_rand();
        tmpl.rot_y = (s16)effect_rand();
        tmpl.rot_vel_x = (s32)(768.0f + 768.0f * effect_car_rand_unit());
        tmpl.rot_vel_y = (s32)(768.0f + 768.0f * effect_car_rand_unit());
        if (camera_test_sphere(&point, 4.0f) == 0) {
            return;
        }
        mathutil_mtxA_sq_from_mtx(effect->car_mtx);
        effect_car_mtxA_set_translate(&point);
        mathutil_mtxA_rotate_y(tmpl.rot_y);
        mathutil_mtxA_rotate_x(tmpl.rot_x);
        offset.x = 0.0f;
        offset.y = 0.0f;
        offset.z = -2.0f;
        mathutil_mtxA_tf_point(&offset, &tmpl.pos);
        tmpl.scale = 4.0f;
        if ((s8)car_get_camera_index(effect->car_index) != -1) {
            effect_spawn_car_b(&tmpl);
        } else {
            effect_spawn_car(&tmpl);
        }
        count--;
    }
}

/* The first frame of the machine's CAR_FLAG3_PIT (car_get_flags3): an orange glow (kind 14, efcmdl model
 * EFFECT_CAR_MODEL_GLOW, EFFECT_FLAG_HOLD) at the machine's point Car.effect_point (second pool). (energy is not
 * used.) */
/* @orig main_rel 0x0006D6A8 */
void effect_car_hold_glow(Effect* effect, f32 energy) {
    Effect tmpl;
    f32 b;

    (void)energy;
    memset(&tmpl, 0, sizeof(tmpl));
    tmpl.car_index = effect->car_index;
    tmpl.kind = EFFECT_KIND_REPAIR;
    tmpl.screen_mask = 0xFFFF;
    tmpl.model_or_work = g_efcmdl_gma->models[EFFECT_CAR_MODEL_GLOW].model;
    tmpl.flags |= EFFECT_FLAG_HOLD;
    car_get_effect_point(effect->car_index, &tmpl.pos);
    tmpl.repair_unk_B0 = 0;
    tmpl.scale = 4.0f;
    b = 0.8f + 0.2f * effect_car_rand_unit();
    tmpl.color_b = 0.0f;
    tmpl.color_g = 85.0f * b / 255.0f;
    tmpl.color_r = 255.0f * (0.5f * (1.0f + b)) / 255.0f;
    effect_spawn_car_b(&tmpl);
}

/* An orange arc (kind 16) that circles src's machine at distance 1.2..3 with a random spin, from src's
 * machine: red-yellow at strength 100, more blue below (src->owner_or_work is the Car). In the second pool for
 * machines a camera follows. (up is not used.) */
/* @orig main_rel 0x0006D7BC */
void effect_car_orbit_arc(Effect* src, const Vec* up, f32 strength) {
    Car* car;
    Effect tmpl;
    Vec car_pos;
    Vec offset;
    Vec axis;
    u8 count;
    f32 part;
    f32 rest;
    f32 b;
    f32 r;

    (void)up;
    car = src->owner_or_work;
    car_get_pos(src->car_index, &car_pos);
    memset(&tmpl, 0, sizeof(tmpl));
    /* Strength sets the red/blue mix of the arc. */
    part = strength / 100.0f;
    tmpl.car_index = src->car_index;
    tmpl.kind = EFFECT_KIND_ORBIT_ARC;
    rest = 1.0f - part;
    tmpl.owner_or_work = src->owner_or_work;
    tmpl.screen_mask = 1;
    count = 1;
    /* The loop makes the single arc. */
    while (count != 0) {
        /* A random direction from the machine (rot_x, rot_y) and a random spin. */
        tmpl.rot_x = (s16)effect_rand();
        tmpl.rot_y = (s16)effect_rand();
        tmpl.rot_vel_x = (s32)(16.0f + 4096.0f * effect_car_rand_unit());
        tmpl.rot_vel_y = (s32)(16.0f + 4096.0f * effect_car_rand_unit());
        tmpl.scale = 3.0f * (0.4f + 0.6f * ((f32)effect_car_game_rand() / 32767.0f));
        tmpl.scale_target = 6.0f * (0.8f + 0.2f * ((f32)effect_car_game_rand() / 32767.0f));
        /* The effect's point: `scale` from the machine in that direction. */
        mathutil_mtxA_sq_from_mtx(src->car_mtx);
        effect_car_mtxA_set_translate(&car_pos);
        mathutil_mtxA_rotate_y(tmpl.rot_y);
        mathutil_mtxA_rotate_x(tmpl.rot_x);
        offset.x = 0.0f;
        offset.y = 0.0f;
        offset.z = 0.0f;
        offset.z = -tmpl.scale;
        mathutil_mtxA_tf_point(&offset, &tmpl.pos);
        tmpl.arc_ctrl.x = 0.5f * (tmpl.pos.x + car_pos.x);
        tmpl.arc_ctrl.y = 0.5f * (tmpl.pos.y + car_pos.y);
        tmpl.arc_ctrl.z = 0.5f * (tmpl.pos.z + car_pos.z);
        tmpl.arc_ctrl_vel = src->vel;
        tmpl.arc_ctrl_vel.x += 0.25f * (effect_car_rand_unit() - 0.5f);
        tmpl.arc_ctrl_vel.y += 0.25f * (effect_car_rand_unit() - 0.5f);
        tmpl.arc_ctrl_vel.z += 0.25f * (effect_car_rand_unit() - 0.5f);
        b = 0.8f + 0.2f * effect_car_rand_unit();
        tmpl.color_g = 85.0f * b / 255.0f;
        tmpl.color_b = tmpl.color_g * rest;
        r = 255.0f * (0.5f * (1.0f + b)) / 255.0f;
        tmpl.color_r = r * part;
        /* arc_end_dir: the cross product of the movement and arc_ctrl's velocity, jittered. */
        axis.x = ppc_fnmsubs(src->vel.z, tmpl.arc_ctrl_vel.y, src->vel.y * tmpl.arc_ctrl_vel.z);
        axis.y = ppc_fnmsubs(src->vel.x, tmpl.arc_ctrl_vel.z, src->vel.z * tmpl.arc_ctrl_vel.x);
        axis.z = ppc_fnmsubs(src->vel.y, tmpl.arc_ctrl_vel.x, src->vel.x * tmpl.arc_ctrl_vel.y);
        tmpl.arc_end_dir.x = axis.x + 0.4f * (effect_car_rand_unit() - 0.5f);
        tmpl.arc_end_dir.y = axis.y + 0.4f * (effect_car_rand_unit() - 0.5f);
        tmpl.arc_end_dir.z = axis.z + 0.4f * (effect_car_rand_unit() - 0.5f);
        mathutil_vec_normalize_len(&tmpl.arc_end_dir);
        tmpl.arc_width_max = 24;
        /* A camera-following machine uses the second pool. */
        if (car->camera_index != -1) {
            effect_spawn_car_b(&tmpl);
        } else {
            effect_spawn_car(&tmpl);
        }
        count--;
    }
}

/* Green Plant: leaves (kind 20, the background's model BgForWork.leaf_model) blown up behind the moving
 * machine: 1 below 500 km/h, 2 below 800, else max_count; fewer frames at low speed, every other frame
 * unless it is the single screen's own machine. (up is not used.) */
/* @orig main_rel 0x0006DD68 */
void effect_car_leaves(Effect* effect, const Vec* up, u8 max_count) {
    BgForWork* work;
    Effect tmpl;
    Vec base;
    u8 count;
    f32 speed;
    f32 lift;
    f32 spread_rate;
    f32 spread;

    (void)up;
    work = g_bg_work.work;
    speed = car_get_speed(effect->car_index);
    if (speed == 0.0f) {
        return;
    }
    if (speed < 100.0f) {
        if (effect_rand() % 3 != 0) {
            return;
        }
    } else if (effect_rand() % 4 == 0) {
        return;
    }
    if (camera_get_view_num() >= 2 || effect->car_index != camera_get_current_target()) {
        if (g_frame_counter & 1) {
            return;
        }
    }

    memset(&tmpl, 0, sizeof(tmpl));
    tmpl.car_index = effect->car_index;
    tmpl.kind = EFFECT_KIND_LEAF;
    tmpl.screen_mask = 3;
    tmpl.model_or_work = work->leaf_model;
    base.x = 0.0f;
    base.y = 0.1f;
    base.z = 0.0f;
    base.x = effect_car_rand_unit() - 0.5;
    mathutil_mtxA_sq_from_mtx(effect->car_mtx);
    effect_car_mtxA_set_translate(&effect->pos);
    mathutil_mtxA_tf_point(&base, &base);
    count = 0; /* (left unset for a NaN speed in the original) */
    if (speed < 500.0f) {
        count = 1;
    }
    if (500.0f <= speed && speed < 800.0f) {
        count = 2;
    }
    if (800.0f <= speed) {
        count = max_count;
    }
    lift = 0.1 + speed / 2000.0f;
    spread_rate = speed / 400.0f;
    while (count != 0) {
        tmpl.pos = base;
        tmpl.vel.x = effect->vel.x * 1.2f;
        tmpl.vel.y = effect->vel.y * 1.2f;
        tmpl.vel.z = effect->vel.z * 1.2f;
        mathutil_mtxA_rigid_inv_tf_vec(&tmpl.vel, &tmpl.vel);
        spread = effect_car_clamp(spread_rate, 0.2f, 2.5f);
        tmpl.vel.x += spread * (effect_car_rand_unit() - 0.5);
        tmpl.vel.y += lift;
        tmpl.vel.z += spread * (effect_car_rand_unit() - 0.5);
        mathutil_mtxA_tf_vec(&tmpl.vel, &tmpl.vel);
        tmpl.pos.x -= tmpl.vel.x;
        tmpl.pos.y -= tmpl.vel.y;
        tmpl.pos.z -= tmpl.vel.z;
        effect_spawn_car(&tmpl);
        count--;
    }
}

/* A yellow flash (kind 22, efcmdl model EFFECT_CAR_MODEL_STREAK) of 22 frames at pos (moved back by vel),
 * sized by strength; not with 3 or more screens. */
/* @orig main_rel 0x0006E140 */
void effect_car_hit_flash(const Vec* pos, const Vec* vel, f32 strength) {
    Effect tmpl;
    f32 size;
    f32 b;

    if (camera_get_view_num() >= 3) {
        return;
    }
    memset(&tmpl, 0, sizeof(tmpl));
    tmpl.screen_mask = 3;
    tmpl.kind = EFFECT_KIND_FADE_QUAD;
    tmpl.model_or_work = g_efcmdl_gma->models[EFFECT_CAR_MODEL_STREAK].model;
    tmpl.pos = *pos;
    tmpl.vel = *vel;
    tmpl.pos.x -= tmpl.vel.x;
    tmpl.pos.y -= tmpl.vel.y;
    tmpl.pos.z -= tmpl.vel.z;
    size = strength * (0.8f + 0.2f * effect_car_rand_unit());
    tmpl.scale_target = 5.0f * size;
    tmpl.scale = 3.0f * size;
    b = 0.8f + 0.2f * effect_car_rand_unit();
    tmpl.color_g = 224.0f * b / 255.0f;
    tmpl.color_b = 51.0f * b / 255.0f;
    tmpl.color_r = 255.0f * (0.5f * (1.0f + b)) / 255.0f;
    tmpl.rot_z = (s16)effect_rand();
    tmpl.life = 22;
    effect_spawn_car(&tmpl);
}

/* The heat-haze ring of a boost start (kind 25, second pool for the single screen's own machine): mode 1
 * looks from the machine along dir; otherwise it uses the machine's orientation (moving forward with
 * 0.05, 5 units ahead and still for a camera without a cockpit view). Also sets the machine effect's
 * car_unk_B4 from the speed. (a3 is not used.) */
/* @orig main_rel 0x0006E320 */
void effect_car_boost_warp(Effect* effect, const Vec* dir, u8 mode, f32 a3) {
    Effect tmpl;
    Vec up;
    Vec at;
    f32 speed;
    f32 speed_part;
    f32 life_scale;
    f32 size;

    (void)a3;
    speed = car_get_speed(effect->car_index);
    memset(&tmpl, 0, sizeof(tmpl));
    speed_part = speed / 800.0f;
    tmpl.screen_mask = 1;
    tmpl.kind = EFFECT_KIND_HBOARD_PLANE;
    tmpl.car_index = effect->car_index;
    life_scale = effect_car_clamp(1.8f - speed_part, 0.2f, 1.8f);
    tmpl.life = (s32)(60.0f * (0.5f + effect_car_rand_unit()) * 0.5f * life_scale);
    at.x = effect->pos.x + dir->x;
    at.y = effect->pos.y + dir->y;
    at.z = effect->pos.z + dir->z;
    if (mode == 1) {
        up.x = 0.0f;
        up.y = 1.0f;
        up.z = 0.0f;
        mathutil_mtxA_from_lookat_up(&effect->pos, &up, &at);
        mathutil_mtxA_to_mtx(tmpl.frame);
    } else {
        tmpl.vel.z = 0.05f;
        mathutil_mtx_copy(effect->car_mtx, tmpl.frame);
        if (camera_is_chase_view(0) != 0 && camera_get_zoom(0) == 0) {
            tmpl.vel.z = 0.0f;
            tmpl.car_local_pos.z = tmpl.car_local_pos.z - 5.0f;
        }
    }
    tmpl.pos.x -= tmpl.vel.x;
    tmpl.pos.y -= tmpl.vel.y;
    tmpl.pos.z -= tmpl.vel.z;
    tmpl.scale = 2.0f;
    size = effect_car_clamp(speed_part, 0.4f, 1.8f);
    tmpl.scale_target = (1.0f / 3.0f) * (0.8f + 0.2 * effect_car_rand_unit()) * size;
    effect->car_unk_B4 = 0.5 * effect_car_clamp(speed / 1200.0f, 0.0f, 1.0f);
    if (effect->car_index == camera_get_current_target() && camera_get_view_num() == 1) {
        effect_spawn_car_b(&tmpl);
    } else {
        effect_spawn_car(&tmpl);
    }
}

/* Big Blue: water spray (kind 24, efcmdl model EFFECT_CAR_MODEL_SPARK) along the movement of every
 * Car.contact_points point, one every 2 units, thrown up along the surface normal by the speed; single screen
 * only, every other frame unless it is the screen's own machine. */
/* @orig main_rel 0x0006E62C */
void effect_car_water_spray(Effect* effect, const Vec* side) {
    Mtx mtx;
    Car* car;
    CarContactPoint* rec;
    Effect tmpl;
    s32 n;
    f32 speed2;
    f32 push;
    f32 lift;
    f32 jitter;
    f32 len;
    f32 rest;
    f32 t;
    f32 u;
    f32 c;
    Vec from;
    Vec to;

    mathutil_mtx_copy(effect->car_mtx, mtx);
    car = effect->owner_or_work;
    tmpl.screen_mask = 0; /* 0: the template is not set up yet */
    if (camera_get_view_num() >= 2) {
        return;
    }
    /* Machines other than the current view's target: every other frame. */
    if (effect->car_index != camera_get_current_target() && (g_frame_counter & 1)) {
        return;
    }
    rec = car->contact_points;
    /* Walk the four contact points, skipping points that do not reach the ground. */
    for (n = 4; n > 0; n--, rec++) {
        if (rec->flags & CAR_CONTACT_FLAG_OFF) {
            continue;
        }
        /* A third of the squared movement, at most 0.9; nothing from a machine at rest. */
        speed2 = ppc_len2(effect->vel.x, effect->vel.y, effect->vel.z) / 3.0f;
        if (0.0f == speed2) {
            continue;
        }
        if (speed2 > 0.9f) {
            speed2 = 0.9f;
        }
        /* Build the shared template once, then reuse it for every point. */
        if (tmpl.screen_mask == 0) {
            memset(&tmpl, 0, sizeof(tmpl));
            tmpl.car_index = effect->car_index;
            tmpl.kind = EFFECT_KIND_JUMP_PTCL;
            tmpl.screen_mask = 1;
            tmpl.model_or_work = g_efcmdl_gma->models[EFFECT_CAR_MODEL_SPARK].model;
        }
        /* Throw the spray along the machine velocity, with a sideways push. */
        tmpl.vel.x = effect->vel.x * 0.9f;
        tmpl.vel.y = effect->vel.y * 0.9f;
        tmpl.vel.z = effect->vel.z * 0.9f;
        push = 0.3f;
        if (n == 3 || n == 1) {
            push *= -1.0f;
        }
        tmpl.vel.x += side->x * push;
        tmpl.vel.y += side->y * push;
        tmpl.vel.z += side->z * push;
        jitter = 0.03f * mathutil_sqrt(ppc_len2(tmpl.vel.x, tmpl.vel.y, tmpl.vel.z));
        tmpl.vel.x += jitter * (effect_car_rand_unit() - 0.5f);
        tmpl.vel.y += jitter * (effect_car_rand_unit() - 0.5f);
        tmpl.vel.z += jitter * (effect_car_rand_unit() - 0.5f);
        /* Remove the velocity along the surface normal and add the lift. */
        lift = 0.8f * speed2;
        push = ppc_dot3(tmpl.vel.x, tmpl.vel.y, tmpl.vel.z, rec->normal.x, rec->normal.y, rec->normal.z);
        tmpl.vel.x -= push * rec->normal.x;
        tmpl.vel.y -= push * rec->normal.y;
        tmpl.vel.z -= push * rec->normal.z;
        tmpl.vel.x += rec->normal.x * lift;
        tmpl.vel.y += rec->normal.y * lift;
        tmpl.vel.z += rec->normal.z * lift;
        /* Spread one streak every 2 units along the point's movement. */
        from = rec->prev_pos;
        to = rec->pos;
        len = effect_car_dist(&to, &from);
        rest = len;
        while (rest > 0.0f) {
            t = rest / len;
            u = 1.0f - t;
            tmpl.life = (s32)(60.0f * (0.1f + 0.05f * (speed2 * effect_car_rand_unit())));
            tmpl.pos.x = to.x * t + from.x * u;
            tmpl.pos.y = to.y * t + from.y * u;
            tmpl.pos.z = to.z * t + from.z * u;
            tmpl.scale_target = 0.8f + 0.1f * effect_car_rand_unit();
            tmpl.scale = 0.4f + 0.8 * (speed2 * effect_car_rand_unit());
            tmpl.pos.x += tmpl.scale * rec->normal.x;
            tmpl.pos.y += tmpl.scale * rec->normal.y;
            tmpl.pos.z += tmpl.scale * rec->normal.z;
            tmpl.pos.x -= 0.8f * tmpl.vel.x;
            tmpl.pos.y -= 0.8f * tmpl.vel.y;
            tmpl.pos.z -= 0.8f * tmpl.vel.z;
            tmpl.pos.x += 0.3f * (effect_car_rand_unit() - 0.5f);
            tmpl.pos.y += 0.3f * (effect_car_rand_unit() - 0.5f);
            tmpl.pos.z += 0.3f * (effect_car_rand_unit() - 0.5f);
            c = 0.5f * (0.5f + 0.5f * effect_car_rand_unit());
            tmpl.color_r = c;
            tmpl.color_g = c;
            tmpl.color_b = c;
            effect_spawn_car(&tmpl);
            rest -= 2.0f;
        }
    }
}

/* Big Blue: a mist puff (kind 27, efcmdl model EFFECT_CAR_MODEL_MIST) behind machines faster than 300 km/h,
 * longer, bigger and more spread out the faster. */
/* @orig main_rel 0x0006ED40 */
void effect_car_water_mist(Effect* effect, const Vec* up) {
    Effect tmpl;
    Vec back;
    u8 count;
    f32 speed;
    f32 life_part;
    f32 spread_part;
    f32 grow;
    f32 size_part;
    f32 drag_target;
    f32 drift;
    f32 jitter;
    f32 spread;
    f32 b;

    speed = car_get_speed(effect->car_index);
    if (speed < 300.0f) {
        return;
    }
    memset(&tmpl, 0, sizeof(tmpl));
    tmpl.car_index = effect->car_index;
    tmpl.kind = EFFECT_KIND_WATER_SMOKE;
    tmpl.screen_mask = 1;
    tmpl.model_or_work = g_efcmdl_gma->models[EFFECT_CAR_MODEL_MIST].model;
    /* Offset the puff behind the machine in its local frame. */
    back.x = 0.0f;
    back.y = 0.1f;
    back.z = 1.5f;
    mathutil_mtxA_sq_from_mtx(effect->car_mtx);
    effect_car_mtxA_set_translate(&effect->pos);
    mathutil_mtxA_tf_point(&back, &back);
    /* One puff per call. */
    count = 1;
    life_part = speed / 1000.0f;
    spread_part = speed / 1250.0f;
    grow = speed / 5000.0f;
    size_part = speed / 25.0f;
    drag_target = 0.02 + life_part;
    drift = 0.1f + life_part;
    while (count != 0) {
        tmpl.pos = back;
        tmpl.life = (s32)(60.0f * (0.2f + effect_car_rand_unit()));
        tmpl.life = (s32)(tmpl.life * effect_car_clamp_d(life_part, 0.0, 1.0));
        jitter = effect_car_clamp_d(spread_part, 0.2f, 0.8);
        tmpl.vel.x += jitter * (effect_car_rand_unit() - 0.5);
        tmpl.vel.z += jitter * (effect_car_rand_unit() - 0.5);
        tmpl.vel.x += up->x * drift;
        tmpl.pos.x -= tmpl.vel.x;
        tmpl.vel.y += up->y * drift;
        tmpl.pos.y -= tmpl.vel.y;
        tmpl.vel.z += up->z * drift;
        tmpl.pos.z -= tmpl.vel.z;
        tmpl.scale = 0.1 + effect_car_clamp_d(grow, 0.0, 0.2);
        spread = effect_car_clamp_d(size_part, 10.0, 40.0);
        tmpl.scale_target = 30.0 + effect_car_rand_unit() * spread;
        b = 0.8f + 0.2f * effect_car_rand_unit();
        tmpl.color_g = 136.0f * b / 255.0f;
        tmpl.color_b = 136.0f * b / 255.0f;
        tmpl.color_r = 136.0f * (0.5f * (1.0f + b)) / 255.0f;
        tmpl.drag_target = drag_target;
        tmpl.roll_speed = 0xB6;
        tmpl.drag = 3e-4 * effect_car_rand_unit();
        effect_spawn_car(&tmpl);
        count--;
    }
}

/* The first frame of an attack (CAR_FLAG_SPIN_ATTACK or CAR_FLAG_SIDE_ATTACK): two blurs (kind 28,
 * EFFECT_FLAG_BLUR_HOLD) 2.5 in front of and behind the machine, sharing the kind-1 effect's work block as
 * their blur trails; a side attack gives them a random spin. */
/* @orig main_rel 0x0006F288 */
void effect_car_attack_blur(Effect* effect) {
    u32 car_flags;
    Vec point;
    Effect tmpl;

    car_flags = car_get_flags(effect->car_index);
    car_get_effect_point(effect->car_index, &point);
    memset(&tmpl, 0, sizeof(tmpl));
    tmpl.flags |= EFFECT_FLAG_BLUR_HOLD;
    tmpl.car_index = effect->car_index;
    tmpl.kind = EFFECT_KIND_SPIN_ATK;
    tmpl.screen_mask = 0xFFFF;
    if (car_flags & CAR_FLAG_SPIN_ATTACK) {
        tmpl.owner_or_work = effect->model_or_work;
        tmpl.car_local_pos.z = 2.5f;
        effect_spawn_car(&tmpl);
        tmpl.car_local_pos.z = -2.5f;
        effect_spawn_car(&tmpl);
    } else {
        tmpl.owner_or_work = effect->model_or_work;
        tmpl.car_local_pos.z = 2.5f;
        tmpl.rot_vel_y = (s32)(4096.0f + 1280.0f * effect_car_rand_unit());
        effect_spawn_car(&tmpl);
        tmpl.car_local_pos.z = -2.5f;
        tmpl.rot_vel_y = (s32)(4096.0f + 1280.0f * effect_car_rand_unit());
        effect_spawn_car(&tmpl);
    }
}

/* The effects of a machine without input (a wreck): the follow-up explosions 5 and 10 frames after
 * effect_car_explode (car_explode_time), sparks and the scrape sound while it slides faster than 50
 * km/h (not with CAR_FLAG2_FALLEN), and fire, smoke and debris (more with CAR_FLAG2_WRECK). */
/* @orig main_rel 0x0006F404 */
void effect_car_wreck(Effect* effect, Vec* up) {
    Car* car;
    SelMachineModel* model;
    f32 strength;
    Vec dir;

    car = effect->owner_or_work;
    model = car_model_get((s8)effect->car_index);
    /* Follow-up explosions: at 10 frames left, fire and smoke; at 5, also fireballs and debris. */
    if (effect->car_explode_time == 10) {
        effect_car_fire(effect, up, 55, 2.7f);
        effect_car_smoke(effect, up, 0, 10.0f, 50.0f);
    }
    if (effect->car_explode_time == 5) {
        effect_car_fire(effect, up, 55, 2.7f);
        effect_car_smoke(effect, up, 0, 10.0f, 50.0f);
        effect_car_fireballs(effect, up);
        effect_car_debris(effect, up, 20, 1);
    }
    /* Nothing more for a hidden model or with CAR_FLAG2_FALLEN. */
    if (model->flags & SEL_MACHINE_MODEL_FLAG_HIDDEN) {
        return;
    }
    if (car->flags2 & CAR_FLAG2_FALLEN) {
        return;
    }
    /* Faster than 50 km/h without CAR_FLAG_AIRBORNE: a spark burst one frame in six, the scrape sound, and one
     * frame in ten a debris piece while wreck_kick_frames is below 50. */
    if (!(car->flags & EFFECT_CAR_CF_AIRBORNE) && car->speed > 50.0f) {
        strength = effect_car_clamp(car->speed / 2000.0f, 0.0f, 0.2f);
        dir.x = 0.0f;
        dir.y = 0.4f;
        dir.z = 1.0f;
        mtxa_from_pos_dir_up(&car->pos, up, &effect->vel);
        mathutil_mtxA_tf_vec(&dir, &dir);
        if (effect_rand() % 6 == 0) {
            effect_car_spark_burst(effect, &dir, strength, 0.5f);
        }
        sound_car_scrape(car->index, 0.5f * strength);
        if (car->wreck_kick_frames < 50 && effect_rand() % 10 == 0) {
            effect_car_debris(effect, &dir, 1, 0);
        }
    }
    /* With CAR_FLAG2_WRECK: smoke one frame in five; one frame in 80 two arcs, smoke, a spark burst and, for
     * a machine a camera follows, a sound. */
    if (car->flags2 & CAR_FLAG2_WRECK) {
        if (effect_rand() % 5 == 0) {
            effect_car_smoke(effect, up, 1, 0.1f, 30.0f);
        }
        if (effect_rand() % 80 == 0) {
            effect_car_orbit_arc(effect, up, 100.0f);
            effect_car_orbit_arc(effect, up, 100.0f);
            effect_car_smoke(effect, up, 1, 0.1f, 30.0f);
            effect_car_spark_burst(effect, up, 0.3f, 0.8f);
            if (car->camera_index >= 0) {
                sound_se_play_at(0xA9092A00, &effect->pos);
            }
        }
    } else if (car->camera_index != -1) {
        /* A machine a camera follows gets arcs, smoke and flame puffs. */
        if (effect_rand() % 5 == 0) {
            if (car->camera_index >= 0) {
                sound_se_play_at(0xA9092A00, &effect->pos);
            }
            effect_car_orbit_arc(effect, up, 100.0f);
        }
        if (effect_rand() % 5 == 0) {
            effect_car_smoke(effect, up, 1, 0.1f, 30.0f);
        }
        if (effect_rand() % 5 == 0) {
            effect_car_flame_puff(effect, up, 22, 3.5f);
        }
    } else {
        /* A machine no camera follows gets arcs, smoke and sparks. */
        if (effect_rand() % 10 == 0) {
            effect_car_orbit_arc(effect, up, 100.0f);
            effect_car_smoke(effect, up, 1, 0.1f, 30.0f);
        }
        if (effect_rand() % 5 == 0) {
            effect_car_smoke(effect, up, 1, 0.1f, 30.0f);
        }
        if (effect_rand() % 20 == 0) {
            effect_car_spark_burst(effect, up, 0.3f, 0.8f);
        }
    }
}

/* Game mode 9: a machine with CAR_FLAG2_FALLEN explodes once (effect_car_explode). */
/* @orig main_rel 0x0006F8D0 */
void effect_car_explode_check(Effect* effect, Vec* up) {
    Car* car = effect->owner_or_work;

    if ((car->flags2 & CAR_FLAG2_FALLEN) && effect->car_exploded == 0) {
        effect_car_explode(effect, up);
    }
}

/* The machine explodes (not with CAR_FLAG_RESTORE): starts car_explode_time (15) and marks car_exploded, shakes
 * the camera of its screen in a random direction (or plays the explosion at its position for a machine
 * no camera follows), and spawns the explosion effects, bigger the further it is from the nearest camera
 * (for a machine a camera follows). */
/* @orig main_rel 0x0006F90C */
void effect_car_explode(Effect* effect, Vec* up) {
    Car* car;
    Vec shake;
    s32 frames;
    f32 scale;
    f32 size;
    f32 spread;

    car = effect->owner_or_work;
    if (car->flags & CAR_FLAG_RESTORE) {
        return;
    }
    effect->car_explode_time = 15;
    effect->car_exploded = 1;
    if (car->camera_index >= 0) {
        shake.x = 0.0f;
        shake.y = 0.0f;
        shake.z = 0.0f;
        shake.x = (f32)effect_car_game_rand() / 32767.0f;
        shake.y = (f32)effect_car_game_rand() / 32767.0f;
        shake.z = (f32)effect_car_game_rand() / 32767.0f;
        mathutil_vec_set_len(&shake, &shake, 3.0f);
        frames = (s32)(72.0f * (1.0f + (f32)effect_car_game_rand() / 32767.0f));
        game_camera_set_shake(car->camera_index, car->index, frames, &shake);
        sound_se_play(0xA9093000);
    } else {
        sound_se_play_at(0xA9092F00, &effect->pos);
    }
    effect_car_fire(effect, up, 55, 5.7f);
    effect_car_debris(effect, up, 20, 1);
    if (car->camera_index != -1) {
        scale = effect_car_clamp(50.0f * (effect_car_camera_dist(&effect->pos) / 800.0f), 1.0f, 50.0f);
    } else {
        scale = 1.0f;
    }
    if (car->flags & EFFECT_CAR_CF_EXPLODE) {
        effect_car_fire(effect, up, 55, 2.7f);
        effect_car_smoke(effect, up, 0, 10.0f, 50.0f);
        effect_car_fireballs(effect, up);
        effect_car_debris(effect, up, 20, 1);
    }
    size = 5.0f * scale;
    spread = 50.0f * scale;
    effect_car_smoke(effect, up, 0, size, spread);
    effect_car_smoke(effect, up, 0, size, spread);
    effect_car_smoke(effect, up, 0, size, spread);
    effect_car_spark_burst(effect, up, 1.0f, 1.0f);
    effect_car_spark_burst(effect, up, 1.0f, 1.0f);
    effect_car_spark_burst(effect, up, 1.0f, 1.0f);
}

/* Two rounds of line sparks (effect_car_spawn_sparks: two each) from a yellow template (136, 136, 0) at
 * the effect's position (+-0.5 at random) with its velocity and car_mtx, thrown along dir (changed) with
 * 0.05..0.1 * strength and 0.7..1.4 * spread. */
/* @orig main_rel 0x0006FD58 */
void effect_car_spark_burst(Effect* effect, Vec* dir, f32 strength, f32 spread) {
    Effect tmpl;
    s32 i;
    f32 spark_strength;
    f32 spark_spread;

    memset(&tmpl, 0, sizeof(tmpl));
    tmpl.car_index = effect->car_index;
    tmpl.screen_mask = 0xFFFF;
    tmpl.color_r = 136.0f;
    tmpl.color_g = 136.0f;
    tmpl.color_b = 0.0f;
    tmpl.vel = effect->vel;
    mathutil_mtx_copy(effect->car_mtx, tmpl.car_mtx);
    for (i = 0; i < 2; i++) {
        tmpl.pos.x = effect->pos.x + (effect_car_rand_unit() - 0.5);
        tmpl.pos.y = effect->pos.y + (effect_car_rand_unit() - 0.5);
        tmpl.pos.z = effect->pos.z + (effect_car_rand_unit() - 0.5);
        spark_strength = strength * (0.1f * (0.5 + 0.5 * effect_car_rand_unit()));
        spark_spread = spread * (1.4f * (0.5 + 0.5 * effect_car_rand_unit()));
        effect_car_spawn_sparks(&tmpl, dir, spark_strength, spark_spread);
    }
}

/* Glow points of a bomb hit (kind 33, ET_CAR_BREAK_BALL_BOMB, second pool) living `life` frames, up to 3
 * from the machine's point Car.effect_point in random directions, growing by 0.6..1.2 per frame from 0.2:
 * three for the single screen's own machine, else two; none once the point is off every screen. (up is not
 * used.) */
/* @orig main_rel 0x0006FFA0 */
void effect_car_bomb_glows(Effect* effect, const Vec* up, s32 life) {
    Vec point;
    Effect tmpl;
    Vec offset;
    u16 count;

    (void)up;
    car_get_effect_point(effect->car_index, &point);
    memset(&tmpl, 0, sizeof(tmpl));
    tmpl.car_index = effect->car_index;
    tmpl.kind = EFFECT_KIND_BREAK_BALL_BOMB;
    tmpl.screen_mask = 0xFFFF;
    tmpl.life = life;
    if (camera_get_view_num() >= 2 || effect->car_index != camera_get_current_target()) {
        count = 2;
    } else {
        count = 3;
    }
    while (count != 0) {
        tmpl.scale = 0.2f;
        tmpl.scale_target = 1.2f * (0.5f + 0.5f * ((f32)effect_car_game_rand() / 32767.0f));
        tmpl.rot_x = (s16)effect_rand();
        tmpl.rot_y = (s16)effect_rand();
        tmpl.rot_vel_x = (s32)(256.0f + 1024.0f * effect_car_rand_unit());
        tmpl.rot_vel_y = (s32)(256.0f + 1024.0f * effect_car_rand_unit());
        if (camera_test_sphere(&point, 4.0f) == 0) {
            return;
        }
        mathutil_mtxA_sq_from_mtx(effect->car_mtx);
        effect_car_mtxA_set_translate(&point);
        mathutil_mtxA_rotate_y(tmpl.rot_y);
        mathutil_mtxA_rotate_x(tmpl.rot_x);
        offset.x = 0.0f;
        offset.y = 0.0f;
        offset.z = 3.0f * -((f32)effect_car_game_rand() / 32767.0f);
        mathutil_mtxA_tf_point(&offset, &tmpl.pos);
        effect_spawn_car_b(&tmpl);
        count--;
    }
}

/* Debris of a wreck (not with CAR_FLAG_RESTORE): `count` pieces (kind 31, one random model of
 * EFFECT_CAR_MODEL_DEBRIS..+4) from the effect's position, thrown along dir (its length set to 0.7) with the
 * effect's velocity and +-0.2 at random, tumbling at random speeds, 0.03..0.06 big, living 120..150 frames;
 * in the second pool when pool_b is set and a camera follows the machine. */
/* @orig main_rel 0x000702A0 */
void effect_car_debris(Effect* effect, Vec* dir, u8 count, u8 pool_b) {
    Car* car;
    Effect tmpl;
    s32 r1;
    s32 r2;
    f32 size;
    f32 b;

    car = effect->owner_or_work;
    if (car->flags & CAR_FLAG_RESTORE) {
        return;
    }
    memset(&tmpl, 0, sizeof(tmpl));
    tmpl.car_index = effect->car_index;
    tmpl.kind = EFFECT_KIND_BREAK_PTCL;
    tmpl.screen_mask = 0xFFFF;
    tmpl.model_or_work = g_efcmdl_gma->models[EFFECT_CAR_MODEL_DEBRIS + effect_car_game_rand() % 5].model;
    while (count != 0) {
        tmpl.pos = effect->pos;
        tmpl.vel = effect->vel;
        tmpl.life = (s32)(60.0f * (2.0f + 0.5f * effect_car_rand_unit()));
        tmpl.vel.x += 0.4f * (effect_car_rand_unit() - 0.5);
        tmpl.vel.y += 0.4f * (effect_car_rand_unit() - 0.5);
        tmpl.vel.z += 0.4f * (effect_car_rand_unit() - 0.5);
        mathutil_vec_set_len(dir, dir, 0.7f);
        tmpl.vel.x += dir->x;
        tmpl.vel.y += dir->y;
        tmpl.vel.z += dir->z;
        tmpl.pos.x -= effect->vel.x;
        tmpl.pos.y -= effect->vel.y;
        tmpl.pos.z -= effect->vel.z;
        r1 = effect_car_game_rand();
        r2 = effect_car_game_rand();
        tmpl.rot_vel_x = (s32)(0.5f * ((f32)r2 * ((f32)r1 / 32767.0f)));
        r1 = effect_car_game_rand();
        r2 = effect_car_game_rand();
        tmpl.rot_vel_y = (s32)(0.5f * ((f32)r2 * ((f32)r1 / 32767.0f)));
        r1 = effect_car_game_rand();
        r2 = effect_car_game_rand();
        tmpl.rot_vel_z = (s32)(0.5f * ((f32)r2 * ((f32)r1 / 32767.0f)));
        /* The original clamps with a macro that draws a new random number for every use of its argument. */
        size = 0.06f * ((f32)effect_car_game_rand() / 32767.0f);
        if (size < 0.03) {
            tmpl.scale = 0.03;
        } else {
            size = 0.06f * ((f32)effect_car_game_rand() / 32767.0f);
            if (size > 0.06f) {
                tmpl.scale = 0.06f;
            } else {
                tmpl.scale = 0.06f * ((f32)effect_car_game_rand() / 32767.0f);
            }
        }
        b = 0.8f + 0.2f * effect_car_rand_unit();
        tmpl.color_g = 51.0f * b / 255.0f;
        tmpl.color_b = 255.0f * b / 255.0f;
        tmpl.color_r = 51.0f * (0.5f * (1.0f + b)) / 255.0f;
        tmpl.drag_target = 0.003f;
        tmpl.drag = 0.0005f * effect_car_rand_unit();
        if (car->camera_index != -1 && pool_b != 0) {
            effect_spawn_car_b(&tmpl);
        } else {
            effect_spawn_car(&tmpl);
        }
        count--;
    }
}

/* Smoke of a wreck or an explosion: 1 (below 500 km/h) .. 5 (from 1000 km/h) rolling puffs (kind 29, efcmdl
 * model 41) behind the machine, drifting along up (faster the faster the machine), starting `size` big
 * (+ up to 0.2 by the speed) and growing towards 30..35 (size below 1: a light smoke) or grow..grow+10 (a darker
 * one); they live three times longer when grow is above 50. With thin_out set, only every third call spawns
 * below 100 km/h and three of four above. In the second pool for a machine a camera follows. */
/* @orig main_rel 0x0007099C */
void effect_car_smoke(Effect* effect, const Vec* up, s32 thin_out, f32 size, f32 grow) {
    Car* car;
    Effect tmpl;
    Vec back;
    u8 count;
    f32 speed;
    f32 drift;
    f32 extra;
    f32 drag_target;
    f32 b;

    car = effect->owner_or_work;
    speed = car_get_speed(effect->car_index);
    /* With thin_out most calls spawn nothing: two in three (at random) below 100 km/h, one in four from there. */
    if (thin_out != 0) {
        if (speed < 100.0f) {
            if (effect_rand() % 3 != 0) {
                return;
            }
        } else if (effect_rand() % 4 == 0) {
            return;
        }
    }
    memset(&tmpl, 0, sizeof(tmpl));
    tmpl.car_index = effect->car_index;
    tmpl.kind = EFFECT_KIND_BREAK_SMOKE;
    tmpl.screen_mask = 0xFFFF;
    tmpl.model_or_work = g_efcmdl_gma->models[EFFECT_CAR_MODEL_SMOKE_PUFF].model;
    /* Where the puffs start: the point (0, 0.1, 1.5) of the effect's machine frame (car_mtx), from its position. */
    back.x = 0.0f;
    back.y = 0.1f;
    back.z = 1.5f;
    mathutil_mtxA_sq_from_mtx(effect->car_mtx);
    effect_car_mtxA_set_translate(&effect->pos);
    mathutil_mtxA_tf_point(&back, &back);
    /* The number of puffs by the machine's speed: 1 below 500 km/h, 2 below 800, 3 below 1000, 5 from 1000 on. */
    count = 0; /* port: the original leaves it undefined for a NaN speed */
    if (speed < 500.0f) {
        count = 1;
    }
    if (speed >= 500.0f && speed < 800.0f) {
        count = 2;
    }
    if (speed >= 800.0f && speed < 1000.0f) {
        count = 3;
    }
    if (speed >= 1000.0f) {
        count = 5;
    }
    /* The faster the machine, the higher the puffs' drag target (0.02 + speed / 1000), the more velocity along up
     * they get (speed / 2500) and the bigger they start (speed / 5000, at most 0.2, added to size). */
    drag_target = 0.02 + speed / 1000.0f;
    drift = speed / 2500.0f;
    extra = speed / 5000.0f;
    while (count != 0) {
        /* A puff: the effect's velocity, +-0.2 at random in x and z, plus the drift along up; it starts one step of
         * that velocity before the start point. It lives 54..90 frames, three times that when grow is above 50. */
        tmpl.pos = back;
        tmpl.vel = effect->vel;
        if (grow > 50.0f) {
            tmpl.life = (s32)(3.0f * (60.0f * (0.9f + 0.6f * effect_car_rand_unit())));
        } else {
            tmpl.life = (s32)(60.0f * (0.9f + 0.6f * effect_car_rand_unit()));
        }
        tmpl.vel.x += 0.4f * (effect_car_rand_unit() - 0.5);
        tmpl.vel.z += 0.4f * (effect_car_rand_unit() - 0.5);
        tmpl.vel.x += up->x * drift;
        tmpl.pos.x -= tmpl.vel.x;
        tmpl.vel.y += up->y * drift;
        tmpl.pos.y -= tmpl.vel.y;
        tmpl.vel.z += up->z * drift;
        tmpl.pos.z -= tmpl.vel.z;
        /* size below 1: a light puff growing towards 30..35; else a darker one (half the colour factor b) growing
         * towards grow..grow + 10. */
        tmpl.scale = size + effect_car_clamp_d(extra, 0.0, 0.2);
        if (size < 1.0f) {
            tmpl.scale_target = 30.0 + 5.0 * effect_car_rand_unit();
        } else {
            tmpl.scale_target = grow + 10.0 * effect_car_rand_unit();
        }
        if (size < 1.0f) {
            b = 0.8f + 0.2f * effect_car_rand_unit();
        } else {
            b = 0.5f * (0.8f + 0.2f * effect_car_rand_unit());
        }
        tmpl.color_g = 224.0f * b / 255.0f;
        tmpl.color_b = 176.0f * b / 255.0f;
        tmpl.color_r = 255.0f * (0.5f * (1.0f + b)) / 255.0f;
        tmpl.drag = 3e-4 * effect_car_rand_unit();
        tmpl.drag_target = drag_target;
        tmpl.roll_speed = 0x16C;
        /* The second pool for a machine a camera follows. */
        if (car->camera_index != -1) {
            effect_spawn_car_b(&tmpl);
        } else {
            effect_spawn_car(&tmpl);
        }
        count--;
    }
}

/* Fire of an explosion (kind 34, ET_CAR_BOMB_FIRE, second pool, efcmdl model EFFECT_CAR_MODEL_FIRE or the next
 * one): at the effect's position (+-1 at random), drifting along up with the effect's velocity, growing from
 * 0.16..0.2 towards 0.8..1 times `size`, a random roll, living 0.8..1 times `life` frames; for a machine a
 * camera follows it is bigger (size_factor 1..10) the further it is from the nearest camera. */
/* @orig main_rel 0x00071024 */
void effect_car_fire(Effect* effect, const Vec* up, u32 life, f32 size) {
    Car* car;
    Effect tmpl;
    f32 f;
    f32 b;

    car = effect->owner_or_work;
    memset(&tmpl, 0, sizeof(tmpl));
    tmpl.screen_mask = 0xFFFF;
    tmpl.car_index = effect->car_index;
    tmpl.kind = EFFECT_KIND_BOMB_FIRE;
    if (effect_rand() % 2 != 0) {
        tmpl.model_or_work = g_efcmdl_gma->models[EFFECT_CAR_MODEL_FIRE].model;
    } else {
        tmpl.model_or_work = g_efcmdl_gma->models[EFFECT_CAR_MODEL_FIRE + 1].model;
    }
    tmpl.pos.x = effect->pos.x + 2.0 * (effect_car_rand_unit() - 0.5);
    tmpl.pos.y = effect->pos.y + 2.0 * (effect_car_rand_unit() - 0.5);
    tmpl.pos.z = effect->pos.z + 2.0 * (effect_car_rand_unit() - 0.5);
    tmpl.vel = effect->vel;
    tmpl.vel.x += 0.5f * up->x;
    tmpl.pos.x -= tmpl.vel.x;
    tmpl.vel.y += 0.5f * up->y;
    tmpl.pos.y -= tmpl.vel.y;
    tmpl.vel.z += 0.5f * up->z;
    tmpl.pos.z -= tmpl.vel.z;
    f = 0.8f + 0.2f * effect_car_rand_unit();
    tmpl.scale_target = size * f;
    tmpl.scale = 0.2f * f;
    b = 0.8f + 0.2f * effect_car_rand_unit();
    tmpl.color_b = 0.0f;
    tmpl.color_g = 136.0f * b / 255.0f;
    tmpl.color_r = 255.0f * (0.5f * (1.0f + b)) / 255.0f;
    tmpl.rot_z = (s16)effect_rand();
    tmpl.life = (s16)(s32)((0.8f + 0.2f * effect_car_rand_unit()) * (f32)life);
    if (car->camera_index != -1) {
        tmpl.size_factor = effect_car_clamp(10.0f * (effect_car_camera_dist(&effect->pos) / 800.0f), 1.0f, 10.0f);
    } else {
        tmpl.size_factor = 1.0f;
    }
    effect_spawn_car_b(&tmpl);
}

/* A flame puff (kind 22, efcmdl model EFFECT_CAR_MODEL_SMOKE, no machine) at the effect's position (+-1 at
 * random) with the effect's velocity, growing from 0.4..0.5 towards 0.8..1 times `size`, orange, a random
 * roll, living `life` frames; in the second pool for a machine a camera follows. */
/* @orig main_rel 0x000714A8 */
void effect_car_flame_puff(Effect* effect, const Vec* up, s32 life, f32 size) {
    Car* car;
    Effect tmpl;
    f32 f;
    f32 b;

    car = effect->owner_or_work;
    memset(&tmpl, 0, sizeof(tmpl));
    tmpl.screen_mask = 0xFFFF;
    tmpl.kind = EFFECT_KIND_FADE_QUAD;
    tmpl.model_or_work = g_efcmdl_gma->models[EFFECT_CAR_MODEL_SMOKE].model;
    tmpl.pos.x = effect->pos.x + 2.0 * (effect_car_rand_unit() - 0.5);
    tmpl.pos.y = effect->pos.y + 2.0 * (effect_car_rand_unit() - 0.5);
    tmpl.pos.z = effect->pos.z + 2.0 * (effect_car_rand_unit() - 0.5);
    tmpl.vel = effect->vel;
    /* (sic: the original adds up->x to vel.x three times instead of up to vel) */
    tmpl.vel.x += 0.2f * up->x;
    tmpl.vel.x += 0.2f * up->x;
    tmpl.vel.x += 0.2f * up->x;
    tmpl.pos.x -= tmpl.vel.x;
    tmpl.pos.y -= tmpl.vel.y;
    tmpl.pos.z -= tmpl.vel.z;
    f = 0.8f + 0.2f * effect_car_rand_unit();
    tmpl.scale_target = size * f;
    tmpl.scale = 0.5f * f;
    b = 0.8f + 0.2f * effect_car_rand_unit();
    tmpl.color_b = 0.0f;
    tmpl.color_g = 136.0f * b / 255.0f;
    tmpl.color_r = 255.0f * (0.5f * (1.0f + b)) / 255.0f;
    tmpl.rot_z = (s16)effect_rand();
    tmpl.life = life;
    if (car->camera_index != -1) {
        effect_spawn_car_b(&tmpl);
    } else {
        effect_spawn_car(&tmpl);
    }
}

/* Three fireballs of an explosion (kind 35, ET_CAR_BOMB_MISSILE) thrown from the effect's position along up
 * (its length set to scale / 3, limited to 1..5) with the effect's velocity and random spread, living
 * 180..240 frames; for a machine a camera follows they are bigger (scale 1..30) the further it is from the
 * nearest camera, and in the second pool. up is changed. */
/* @orig main_rel 0x00071768 */
void effect_car_fireballs(Effect* effect, Vec* up) {
    Car* car;
    Effect tmpl;
    u8 count;
    f32 spread;
    f32 b;

    car = effect->owner_or_work;
    memset(&tmpl, 0, sizeof(tmpl));
    tmpl.car_index = effect->car_index;
    tmpl.kind = EFFECT_KIND_BOMB_MISSILE;
    tmpl.screen_mask = 0xFFFF;
    count = 3;
    if (car->camera_index != -1) {
        tmpl.scale = effect_car_clamp(30.0f * (effect_car_camera_dist(&effect->pos) / 800.0f), 1.0f, 30.0f);
    } else {
        tmpl.scale = 1.0f;
    }
    while (count != 0) {
        tmpl.pos = effect->pos;
        tmpl.vel = effect->vel;
        tmpl.life = (s32)(60.0f * (3.0f + effect_car_rand_unit()));
        spread = 1.4f * effect_car_clamp(tmpl.scale / 3.0f, 1.0f, 5.0f);
        tmpl.vel.x += spread * (effect_car_rand_unit() - 0.5);
        tmpl.vel.y += spread * (effect_car_rand_unit() - 0.5);
        tmpl.vel.z += spread * (effect_car_rand_unit() - 0.5);
        mathutil_vec_set_len(up, up, 1.0f * effect_car_clamp(tmpl.scale / 3.0f, 1.0f, 5.0f));
        tmpl.vel.x += up->x;
        tmpl.vel.y += up->y;
        tmpl.vel.z += up->z;
        tmpl.pos.x -= effect->vel.x;
        tmpl.pos.y -= effect->vel.y;
        tmpl.pos.z -= effect->vel.z;
        tmpl.drag = 0.0005f * effect_car_rand_unit();
        tmpl.drag_target = 0.01f;
        b = 0.8f + 0.2f * effect_car_rand_unit();
        tmpl.color_g = 136.0f * b / 255.0f;
        tmpl.color_b = 136.0f * b / 255.0f;
        tmpl.color_r = 136.0f * (0.5f * (1.0f + b)) / 255.0f;
        if (car->camera_index != -1) {
            effect_spawn_car_b(&tmpl);
        } else {
            effect_spawn_car(&tmpl);
        }
        count--;
    }
}

/* While the machine's Car.respawn_timer counts down (a UFO comes for it): at 180 the UFO (kind 37) appears over
 * the machine, at 170 arcs reach from it to the machine. */
/* @orig main_rel 0x00071CA0 */
void effect_car_ufo(Effect* effect, const Vec* up, u16 timer) {
    if (timer == 180) {
        effect->car_ufo_serial = effect_car_spawn_ufo(effect);
    }
    if (timer == 170) {
        effect_car_ufo_arcs(effect, up);
    }
}

/* Blue arcs (kind 16, anchored at the corners 0..2 of the UFO Effect.car_ufo_serial, second pool) from three
 * points over the machine to points circling it at distance 0.8..2: nine for the single screen's own machine,
 * else three. (up is not used.) */
/* @orig main_rel 0x00071D0C */
void effect_car_ufo_arcs(Effect* effect, const Vec* up) {
    Vec car_pos;
    Effect tmpl;
    Vec offset;
    Vec cross;
    u8 count;
    f32 b;

    (void)up;
    car_get_pos(effect->car_index, &car_pos);
    memset(&tmpl, 0, sizeof(tmpl));
    tmpl.car_index = effect->car_index;
    tmpl.kind = EFFECT_KIND_ORBIT_ARC;
    tmpl.owner_or_work = effect->owner_or_work;
    tmpl.screen_mask = 0xFFFF;
    tmpl.target_serial = effect->car_ufo_serial;
    count = 9;
    if (camera_get_view_num() >= 2 || effect->car_index != camera_get_current_target()) {
        count = 3;
    }
    while (count != 0) {
        tmpl.arc_mode = EFFECT_ARC_ANCHORED;
        tmpl.arc_corner = count % 3;
        mathutil_mtxA_sq_from_mtx(effect->car_mtx);
        effect_car_mtxA_set_translate(&car_pos);
        /* arc_anchor starts at one of three points 3.8 over the machine, by the corner. */
        switch (tmpl.arc_corner) {
        case 0:
            offset.x = 1.3f;
            offset.y = 3.8f;
            offset.z = 0.5f;
            break;
        case 1:
            offset.x = -1.3f;
            offset.y = 3.8f;
            offset.z = 0.5f;
            break;
        case 2:
            offset.x = 0.0f;
            offset.y = 3.8f;
            offset.z = -1.0f;
            break;
        }
        mathutil_mtxA_tf_point(&offset, &tmpl.arc_anchor);
        /* A random direction from the machine and a random spin. */
        tmpl.rot_x = (s16)effect_rand();
        tmpl.rot_y = (s16)effect_rand();
        tmpl.rot_vel_x = (s32)(16.0f + 4096.0f * effect_car_rand_unit());
        tmpl.rot_vel_y = (s32)(16.0f + 4096.0f * effect_car_rand_unit());
        tmpl.scale_target = 1.5f;
        tmpl.scale = 2.0f * (0.4f + 0.6f * ((f32)effect_car_game_rand() / 32767.0f));
        mathutil_mtxA_rotate_y(tmpl.rot_y);
        mathutil_mtxA_rotate_x(tmpl.rot_x);
        /* The effect's point: `scale` from the machine in that direction. */
        offset.x = 0.0f;
        offset.y = 0.0f;
        offset.z = -tmpl.scale;
        mathutil_mtxA_tf_point(&offset, &tmpl.pos);
        /* Control point halfway between the arc end and the machine. */
        tmpl.arc_ctrl.x = 0.5f * (tmpl.pos.x + car_pos.x);
        tmpl.arc_ctrl.y = 0.5f * (tmpl.pos.y + car_pos.y);
        tmpl.arc_ctrl.z = 0.5f * (tmpl.pos.z + car_pos.z);
        /* Control velocity: the effect velocity plus a small random jitter. */
        tmpl.arc_ctrl_vel = effect->vel;
        tmpl.arc_ctrl_vel.x += 0.25f * (effect_car_rand_unit() - 0.5f);
        tmpl.arc_ctrl_vel.y += 0.25f * (effect_car_rand_unit() - 0.5f);
        tmpl.arc_ctrl_vel.z += 0.25f * (effect_car_rand_unit() - 0.5f);
        /* Random blue-ish colour. */
        b = 0.5f + 0.2f * effect_car_rand_unit();
        tmpl.color_r = 128.0f * b / 255.0f;
        tmpl.color_g = 224.0f * b / 255.0f;
        tmpl.color_b = 255.0f * (0.5f * (1.0f + b)) / 255.0f;
        /* End direction from the velocity cross product, plus jitter. */
        cross.x = ppc_fnmsubs(effect->vel.z, tmpl.arc_ctrl_vel.y, effect->vel.y * tmpl.arc_ctrl_vel.z);
        cross.y = ppc_fnmsubs(effect->vel.x, tmpl.arc_ctrl_vel.z, effect->vel.z * tmpl.arc_ctrl_vel.x);
        cross.z = ppc_fnmsubs(effect->vel.y, tmpl.arc_ctrl_vel.x, effect->vel.x * tmpl.arc_ctrl_vel.y);
        tmpl.arc_end_dir.x = cross.x + 0.4f * (effect_car_rand_unit() - 0.5f);
        tmpl.arc_end_dir.y = cross.y + 0.4f * (effect_car_rand_unit() - 0.5f);
        tmpl.arc_end_dir.z = cross.z + 0.4f * (effect_car_rand_unit() - 0.5f);
        mathutil_vec_normalize_len(&tmpl.arc_end_dir);
        tmpl.arc_width_max = 24;
        effect_spawn_car_b(&tmpl);
        count--;
    }
}

/* Spawns the UFO (kind 37, second pool) 5 over the machine's point Car.effect_point; returns its serial number. */
/* @orig main_rel 0x00072318 */
s16 effect_car_spawn_ufo(Effect* effect) {
    Vec point;
    Effect tmpl;

    car_get_effect_point(effect->car_index, &point);
    memset(&tmpl, 0, sizeof(tmpl));
    tmpl.car_index = effect->car_index;
    tmpl.kind = EFFECT_KIND_UFO;
    tmpl.owner_or_work = effect->owner_or_work;
    tmpl.screen_mask = 0xFFFF;
    mathutil_mtxA_sq_from_mtx(effect->car_mtx);
    effect_car_mtxA_set_translate(&point);
    tmpl.pos.x = 0.0f;
    tmpl.pos.y = 5.0f;
    tmpl.pos.z = 0.0f;
    mathutil_mtxA_tf_point(&tmpl.pos, &tmpl.pos);
    tmpl.rot_vel_y = 0x100;
    return effect_spawn_car_b(&tmpl);
}

/* Every fifth frame while the machine has CAR_FLAG3_DIRT (car_get_flags3): a dirt patch (kind 39,
 * ET_CAR_DIRT, first pool) 1 over the machine, sinking by 0.07 per frame and growing towards 13, brown. */
/* @orig main_rel 0x000723E0 */
void effect_car_dirt(Effect* effect) {
    Vec car_pos;
    Effect tmpl;
    u16 count;
    f32 b;

    if ((u32)g_frame_counter % 5 != 0) {
        return;
    }
    car_get_pos(effect->car_index, &car_pos);
    memset(&tmpl, 0, sizeof(tmpl));
    tmpl.car_index = effect->car_index;
    tmpl.kind = EFFECT_KIND_DIRT;
    tmpl.screen_mask = 0xFFFF;
    /* (both cases spawn one) */
    if (camera_get_view_num() >= 2 || effect->car_index != camera_get_current_target()) {
        count = 1;
    } else {
        count = 1;
    }
    while (count != 0) {
        tmpl.car_local_pos.x = 0.0f;
        tmpl.car_local_pos.y = 1.0f;
        tmpl.car_local_pos.z = 0.0f;
        tmpl.vel.x = 0.0f;
        tmpl.vel.y = -0.07f;
        tmpl.vel.z = 0.0f;
        tmpl.scale = 0.0f;
        tmpl.scale_target = 13.0f;
        b = 0.8f + 0.2f * effect_car_rand_unit();
        tmpl.color_r = 140.0f * b / 255.0f;
        tmpl.color_g = 70.0f * b / 255.0f;
        tmpl.color_b = 20.0f * (0.5f * (1.0f + b)) / 255.0f;
        effect_spawn_car(&tmpl);
        count--;
    }
}
