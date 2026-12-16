/* effect.h - effect.c of main.rel: the effects ("particles") of the race. Two pools of Effect records
 * (EFFECT_NUM and EFFECT_B_NUM) live from effect_init to effect_free. An effect is spawned by copying
 * a filled-in template into a free record (effect_spawn and its variants); its kind selects four
 * functions: init (when spawned), update (every frame, effect_update), draw (effect_draw, once per
 * screen) and free (when its life runs out or it is killed). */
/* Subsystem document: docs/game/effects.md */
#ifndef FZGX_MAIN_EFFECT_H
#define FZGX_MAIN_EFFECT_H

#define UNIT_main_rel_effect

#include "game.h"

/* Records of the first pool (effect_spawn, effect_spawn_car) and of the second one
 * (effect_spawn_car_b, which only searches its first EFFECT_NUM records). */
#define EFFECT_NUM 190
#define EFFECT_B_NUM 200
/* Entries of the kind function tables (kinds 40..67 do nothing; each table ends with a NULL entry). */
#define EFFECT_KIND_NUM 68

/* Effect.active */
#define EFFECT_FREE 0
#define EFFECT_ACTIVE 1
#define EFFECT_RUNNING 2 /* set every frame by the updates of kinds 10..13 and 15; treated like EFFECT_ACTIVE */
#define EFFECT_DYING 3   /* freed by the next effect_update */

/* Effect.flags */
#define EFFECT_FLAG_DEAD 0x80000000u /* not drawn any more (effect_kill_kind, effect_reset) */
/* With the camera flag 0x80000000 (effect_draw): the effect is freed instead of drawn. */
#define EFFECT_FLAG_FREE_ON_CAMERA 0x08000000u
/* With the camera flag 0x80000000 (effect_draw): any of these bits copies pos to prev_pos before drawing. */
#define EFFECT_FLAG_KEEP_PREV_POS 0x70000000u
#define EFFECT_FLAG_SPARK_PREV_POS 0x40000000u /* kind 15 (set by its init): one of EFFECT_FLAG_KEEP_PREV_POS */
/* Kind 14: while it is set and the machine has CAR_FLAG3_PIT (car_get_flags3), the life does not
 * run down; cleared for good the first frame the machine flag is missing. */
#define EFFECT_FLAG_HOLD 0x00040000u
#define EFFECT_FLAG_ARC_SPEED_GLOW 0x00010000u /* kind 5: only the glow at the effect end, sized by the speed */
#define EFFECT_FLAG_STREAK_HALF 0x00004000u    /* kind 2: half the size */
/* Kind 15 without a model (the bg_aur.c sparks): no bounce on the ground frame, a line twice as wide. */
#define EFFECT_FLAG_SPARK_NO_GROUND 0x00001000u

/* Effect.kind: the index of the kind function tables. The game's own names of the kinds are in
 * g_effect_kind_names ("ET_..."); a constant (and the functions of its kind, effect_<name>_init ...) takes
 * that name without "ET_" and "CAR_", except kinds 0..5 and 15 (older names from what they do) and 16, 17,
 * 19, 22 (the game's names end in a number that only tells twins apart). Kinds 40..67 (ET_DMY001.. ET_TMP024)
 * do nothing (effect_default_*). The comments of the effect files name a kind by its number: this list has the
 * names. A field or flag that only one kind uses is named by what it holds (blur_count, EFFECT_TRAIL_NUM); the
 * kind's word stands in front where the name would not tell it otherwise (spark_, smoke_, car_). */
#define EFFECT_KIND_NONE 0                  /* ET_COLI_PARTICLE: nothing (effect_none_*) */
#define EFFECT_KIND_CAR 1                   /* ET_CAR_EFFECT: a machine's effects (effect_car.c, spawned by car.c) */
#define EFFECT_KIND_STREAK 2                /* ET_DRIFT_PTCL: a quad stretched along its motion
                                               (effect_car_scrape_sparks, efcmdl model 29) */
#define EFFECT_KIND_GLOW 3                  /* ET_CARSTAB_SRIP01: a glow model (efcmdl model 18) */
#define EFFECT_KIND_CAR_HIT 4               /* ET_CAR_COLIP: a machine's collision sparks (four per kind-1 effect,
                                               effect_car.c) */
#define EFFECT_KIND_ARC 5                   /* ET_CAR_THUNDER01: a jagged line from a machine to the effect, with glows
                                               at both ends */
#define EFFECT_KIND_ROCKET_START_E3SCN 6    /* ET_ROCKET_START_E3SCN: a point on a machine that leaves a kind-9 puff
                                               every frame (burner.c) */
#define EFFECT_KIND_RSTART_E3SCN_PTCL 7     /* ET_RSTART_E3SCN_PTCL: a falling model that leaves a kind-8 puff every
                                               frame */
#define EFFECT_KIND_RSTART_E3SCN_PTCLFRAG 8 /* ET_RSTART_E3SCN_PTCLFRAG: a spinning puff that greys out (from kind 7) */
#define EFFECT_KIND_RSTART_E3SCN_RING 9     /* ET_RSTART_E3SCN_RING: a puff riding on a machine (from kind 6) */
#define EFFECT_KIND_FRONT_THUNDER 10        /* ET_CAR_FRONT_THUNDER: crackling lines along a machine */
#define EFFECT_KIND_FRONT_THUNDER_OUT 11    /* ET_CAR_FRONT_THUNDER_OUT: crackling lines along a machine (the other line
                                               shape) */
#define EFFECT_KIND_BELT 12                 /* ET_CAR_BELT: a quad stretched between two points moving with a machine */
#define EFFECT_KIND_SMOKE 13                /* ET_CAR_SMOKE: a rolling quad that drifts up and fades */
#define EFFECT_KIND_REPAIR 14               /* ET_CAR_REPAIR: an orange glow at a point of a machine */
#define EFFECT_KIND_SPARK 15                /* ET_CAR_SPARK: a tumbling chip bouncing on a ground frame, or (no model) a
                                               line spark */
#define EFFECT_KIND_ORBIT_ARC 16            /* ET_CAR_THUNDER02: an arc from a machine point to the effect, which
                                               circles the machine */
#define EFFECT_KIND_FLARE 17                /* ET_CAR_THUNDER03: an orange flare circling a machine point */
#define EFFECT_KIND_EMERGENCY 18            /* ET_CAR_EMERGENCY: a model quad at a machine point (drawn through the
                                               ordering table) */
#define EFFECT_KIND_BOLT 19                 /* ET_BG_THUNDER01: a lightning bolt (bg_lig.c): background models
                                               LIG_EFF_THUNDER_* */
#define EFFECT_KIND_LEAF 20                 /* ET_CAR_LEAF: a tumbling chip drifting down (at most 200 per frame, with
                                               kind 15) */
#define EFFECT_KIND_HITMARK 21              /* ET_CAR_HITMARK: a glow riding on a machine, shrinking */
#define EFFECT_KIND_FADE_QUAD 22            /* ET_CAR_HITMARK2: a quad facing the camera that slows down and fades */
#define EFFECT_KIND_TURBO_END 23            /* ET_CAR_TURBO_END: a tumbling chip in a machine's space that keeps a trail
                                               of its positions */
#define EFFECT_KIND_JUMP_PTCL 24            /* ET_CAR_JUMP_PTCL: a falling streak */
#define EFFECT_KIND_HBOARD_PLANE 25         /* ET_HBOARD_PLANE: a heat-haze ring (see effect_hboard_plane_pre_draw) */
#define EFFECT_KIND_WATER 26                /* ET_CAR_WATER: a tumbling chip drifting along s_effect_fall_dir, drawn as
                                               a quad */
#define EFFECT_KIND_WATER_SMOKE 27          /* ET_CAR_WATER_SMOKE: a rolling quad that falls (like kind 13) */
#define EFFECT_KIND_SPIN_ATK 28             /* ET_CAR_SPIN_ATK: a glow spinning about a machine point, with a
                                               motion-blur trail per screen */
#define EFFECT_KIND_BREAK_SMOKE 29          /* ET_CAR_BREAK_SMOKE: a rolling puff model that rises, faded by its size on
                                               the screen */
#define EFFECT_KIND_BREAK_START_PTCL 30     /* ET_CAR_BREAK_START_PTCL: a glow wandering about a point of a machine */
#define EFFECT_KIND_BREAK_PTCL 31           /* ET_CAR_BREAK_PTCL: a tumbling chip that falls and settles on the
                                               course */
#define EFFECT_KIND_BREAK_BALL 32           /* ET_CAR_BREAK_BALL: a red-orange flare circling a machine point (like
                                               17) */
#define EFFECT_KIND_BREAK_BALL_BOMB 33      /* ET_CAR_BREAK_BALL_BOMB: a flickering orange glow point that grows */
#define EFFECT_KIND_BOMB_FIRE 34            /* ET_CAR_BOMB_FIRE: a growing quad model (model_or_work) turned by rot_z */
#define EFFECT_KIND_BOMB_MISSILE 35         /* ET_CAR_BOMB_MISSILE: a falling glow quad that leaves smoke (kind 36) */
#define EFFECT_KIND_BOMB_MISSILE_SMOKE 36   /* ET_CAR_BOMB_MISSILE_SMOKE: a rolling puff (drawn like kind 29) */
#define EFFECT_KIND_UFO 37                  /* ET_CAR_UFO: a model hovering over a machine (Car.respawn_timer) */
#define EFFECT_KIND_BOMB_CTRL 38            /* ET_CAR_BOMB_CTRL: a glow on a machine that spawns smoke, sparks, arcs */
#define EFFECT_KIND_DIRT 39                 /* ET_CAR_DIRT: a flat quad moving with a machine (CAR_FLAG3_DIRT) */

/* Effect.arc_mode (kind 16) */
#define EFFECT_ARC_ANCHORED \
    1 /* the arc starts at a corner of another effect and holds while Car.respawn_timer is set */

/* Entries of the kind-23 position trail (Effect.owner_or_work). */
#define EFFECT_TRAIL_NUM 20

/* Entries of each screen's kind-28 blur trail (Effect.owner_or_work holds one trail per screen). */
#define EFFECT_BLUR_NUM 8

/* Effect.flags of kind 28: while it is set and the machine has CAR_FLAG_SPIN_ATTACK or CAR_FLAG_SIDE_ATTACK,
 * the life does not run down and the spin keeps its speed; cleared for good the first frame they are missing. */
#define EFFECT_FLAG_BLUR_HOLD 0x00002000u

/* Effect.flags of kind 29: it rises half as fast (0.004 instead of 0.008 per frame). */
#define EFFECT_FLAG_SLOW_RISE 0x00020000u

/* An effect. A field the game does not use is unused_<offset>; the meaning of many of the others depends on the
 * kind (the comments say which kind uses a field how). */
typedef struct Effect {
    /* 0x00 */ s8 active; /* EFFECT_FREE / EFFECT_ACTIVE / EFFECT_DYING */
    /* 0x01 */ u8 pad_01;
    /* 0x02 */ s16 slot;   /* index of the record in its pool (effect_init, the spawn functions) */
    /* 0x04 */ s16 serial; /* running number given by the spawn functions (their return value) */
    /* 0x06 */ u8 pad_06[2];
    /* 0x08 */ u32 flags;  /* EFFECT_FLAG_*; bg_aur.c sparks: 0x1000 */
    /* 0x0C */ s16 kind;   /* EFFECT_KIND_*: index into the kind function tables; bg_aur.c sparks: 15 */
    /* 0x0E */ s16 unk_0E; /* kinds 20, 23, 26: cleared by their init functions (nothing reads it) */
    /* 0x10 */ s32 life;   /* frames left: effect_update frees the effect when it reaches 0 (most init
                              functions choose one when the template leaves it 0) */
    /* 0x14 */ union {
        s32 show_life;   /* kind 10: drawn (and growing) only once life is at most this (life - 20) */
        s32 arc_corner;  /* kind 16 anchored (arc_mode EFFECT_ARC_ANCHORED): which corner of the target effect
                            the arc starts from (0..2) */
        s32 bolt_flash;  /* kind 19: frames of the flash left (the bolt flickers and moves while > 0) */
        s32 trail_index; /* kind 23: the next entry of the position trail (owner_or_work) */
        s32 blur_count;  /* kind 28: entries of each screen's blur trail drawn (grows by 2 per frame up to
                            EFFECT_BLUR_NUM; 0 after a camera cut, effect_spin_atk_reset_blur) */
        s32 car_arc_time; /* kind 1 (effect_car.c): frames left of the arcs from the machine's corners while it
                             boosts (set to 18..37 by a boost start, counts down) */
        s32 hit_time;     /* kind 4 (effect_car.c): frames left in which a strong collision still sparks */
    };
    /* 0x18 */ s16 car_index; /* the machine the effect belongs to (kinds 1, 2, 4..6, 9..12, 14) */
    /* 0x1A */ union {
        u16 screen_mask; /* bit n: drawn on screen n + 1 (0xFFFF: on every screen) */
    };
    /* 0x1C */ union {
        struct {
            f32 color_r; /* colour, 0..1 */
            f32 color_g;
            f32 color_b;
        };
    };
    /* 0x28 */ f32 scale; /* kinds 2, 3, 7..9, 12..15, 17..24: size (kinds 2, 3, 12, 13, 16, 22, 24: eased
                             towards scale_target; kinds 16, 17: the distance from the machine point) */
    /* 0x2C */ union {
        f32 scale_target; /* kinds 2, 3, 12, 13, 16, 22, 24, 27, 29, 32, 36, 38, 39; kinds 9, 25, 33, 34: growth of
                             scale per frame (kind 9: decays; kind 25: grows 6 % per frame; kind 34: shrinks 8 % per
                             frame while scale is above 25 * size_factor) */
        f32 rest_offset;  /* kind 31: set on a course contact (model radius * scale - the movement into the
                             surface); the model is drawn this far along contact_normal */
    };
    /* 0x30 */ f32 bolt_roll; /* kind 19: roll of the bolt models (an angle of 4096 * bolt_roll - 0x1000) */
    /* 0x34 */ void* model_or_work; /* the effect's model or its work block. Kind 1: a buffer of effect_car.c;
                                     * kinds 2, 7..9, 12..15, 18, 20..27: the GmaModel drawn (kind 15: NULL for a
                                     * line spark) */
    /* 0x38 */ void* owner_or_work; /* what the effect belongs to, or a work block. Kinds 1, 16, 37: its machine
                                     * (Car, set by car.c / effect_car.c); kind 4: one of the four 0x30-byte records
                                     * at Car 0x3B4 (effect_car.c); kind 19: a 0xA0-byte block (allocated and freed,
                                     * not used); kind 23: the position trail (Vec array); kind 25: its
                                     * EffectHboardPlaneWork (allocated by its init); kind 28: the blur trails
                                     * (EFFECT_BLUR_NUM Vec per screen, in view space; given by the spawner) */
    /* 0x3C */ Vec pos;
    /* 0x48 */ Vec vel;
    /* 0x54 */ union {
        s16 rot_x;      /* kinds 3, 7..9 (template of kind 6), 15..18, 20, 23, 25, 26, 28, 31, 32 */
        s16 bolt_frame; /* kind 19: which flash model (LIG_EFF_THUNDER_E1..E4) is drawn, 0..3 */
    };
    /* 0x56 */ s16 rot_y; /* kinds 3, 7..9, 15..18, 20, 23, 26, 28, 31, 32 */
    /* 0x58 */ union {
        s16 rot_z;         /* kinds 8, 9, 15, 20, 22, 23, 26, 31 */
        s16 target_serial; /* kind 16 anchored: serial number of the effect (second pool) the arc starts at */
        s16 blur_head_3;   /* kind 28: the next blur trail entry of screen 4 (see blur_head_0) */
        s16 car_ufo_serial; /* kind 1 (effect_car.c): serial number of the machine's UFO (kind 37, second pool)
                               spawned when Car.respawn_timer is 180; the arcs (kind 16) spawned at 170 are anchored
                               to it */
    };
    /* 0x5A */ union {
        s16 rot_vel_x;     /* kinds 15..17, 20, 23, 25, 26, 28, 31, 32: added to rot_x every frame */
        s16 car_land_time; /* kind 1 (effect_car.c): frames left of the sparks from the machine's corners after a
                              landing (up to 30, by the speed) */
    };
    /* 0x5C */ union {
        s16 rot_vel_y;    /* kinds 15..17, 20, 23, 26, 28, 31, 32 */
        s16 car_explode_time; /* kind 1 (effect_car.c): 15 when the machine explodes (effect_car_explode), counts
                                 down while it has CAR_FLAG_NO_INPUT (follow-up explosions at 10 and 5); 0 while
                                 it has input */
    };
    /* 0x5E */ s16 rot_vel_z; /* kinds 8, 15, 20, 23, 26, 31 */
    /* 0x60 */ union {
        Vec prev_pos; /* pos of the previous frame (effect_update copies it before the update) */
    };
    /* 0x6C */ u8 unused_6C[4]; /* not used by the game */
    /* 0x70 */ union {
        Vec arc_end_dir; /* kinds 5, 16: direction of the arc at the effect end */
        Vec bolt_dir;    /* kind 19: a random unit vector set by bg_lig.c's bolt spawn (not read) */
    };
    /* 0x7C */ u8 unused_7C[0xC]; /* not used by the game */
    /* 0x88 */ union {
        struct {
            union {
                f32 drag;   /* kinds 12, 13, 15, 27, 29, 31, 33, 35, 36: fraction of the velocity lost per frame */
                f32 camera_dist; /* kind 1 (effect_car.c): distance of the machine from the nearest camera
                                    (every frame); copied into the arcs (kind 5) it spawns, which ignore it */
            };
            union {
                f32 drag_target; /* kinds 12, 13, 15, 27, 29, 31, 33, 35, 36: drag eases towards it */
            };
            u8 unused_90[4]; /* not used by the game */
        };
        Vec arc_anchor; /* kind 16: where the arc starts when anchored (on the target effect; the machine
                           update also measures the distance from the machine to it) */
        Vec bolt_end;   /* kind 19: the other end of the bolt (only its y is used: the bolt is vertical) */
    };
    /* 0x94 */ union {
        Vec arc_ctrl; /* kinds 5, 16: the arc leaves the machine towards this point */
        struct {
            f32 streak_drag;        /* kinds 2, 24: fraction of the velocity lost per frame */
            f32 streak_drag_target; /* kinds 2, 24: streak_drag eases towards it */
        };
        Vec car_local_pos; /* kinds 6, 9, 21, 25, 28, 38, 39: the position in the space of machine car_index
                              (kinds 25, 39: moves with vel; kind 38: at most 0.7 from the machine is used) */
        Vec end_pos;       /* kind 12: the other end of the stretched quad (pos is the first); both are in the
                              space of the machine (car_rot, its current position) */
        Vec ground_pos;    /* kind 15: the origin of the ground frame (rotation ground_rot) */
        Vec bolt_pos;      /* kind 19: a copy of pos set by bg_lig.c's bolt spawn (not read) */
        struct {
            f32 line_step;  /* kinds 10, 11: distance across the machine between two line vertices */
            f32 line_phase; /* kinds 10, 11: angle (as a float) of the line's sideways wave */
        };
    };
    /* 0xA0 */ union {
        Vec arc_ctrl_vel;   /* kinds 5, 16: velocity of arc_ctrl */
        Vec contact_normal; /* kind 31: the course normal of the last contact (coli_course_hit) */
        f32 spark_unk_A0;   /* kind 15 sparks of effect_car.c (effect_car_spawn_sparks): 0.2..0.4 by the strength
                               (not read) */
    };
    /* 0xAC */ union {
        s16 arc_width_max;  /* kinds 5, 16: the widest the line gets */
        s16 line_vtx_count; /* kinds 10, 11: vertices of the line drawn (grows by 2 per frame up to 14 / 15) */
        s16 roll_speed;     /* kinds 13, 27, 29, 36: added to roll every frame (kind 29: loses `drag` of it, kind
                               36: 10 %) */
        s16 trail_count;    /* kind 23: entries of the trail written so far (counts up to EFFECT_TRAIL_NUM) */
        s16 bolt_unk_AC;    /* kind 19: 20, set by bg_lig.c's bolt spawn (not read) */
        s16 blur_head_0;    /* kind 28: the next blur trail entry (0..7, even) of screen 1; screens 2..4 use
                               blur_head_1, blur_head_2 and blur_head_3 */
        s16 car_boost_flash; /* kind 1 (effect_car.c): frames left of a boost start's flash, during which the
                                boost flame is not spawned (15) */
        s16 spark_unk_AC;    /* kind 15 sparks of effect_car.c (effect_car_spawn_sparks): 6..18 by the strength
                                (not read) */
    };
    /* 0xAE */ union {
        s16 roll;        /* kinds 13, 27, 29, 36: rotation of the quad (kinds 29, 36: model) about the view axis */
        s16 blur_head_1; /* kind 28: the next blur trail entry of screen 2 */
    };
    /* 0xB0 */ union {
        s16 blur_head_2;   /* kind 28: the next blur trail entry of screen 3 */
        s16 repair_unk_B0; /* kind 14 glows of effect_car.c: set to 0 (not read) */
    };
    /* 0xB2 */ union {
        u16 end_follows;   /* kind 12: non-zero: end_pos moves with 0.2 * vel */
        u16 arc_mode;      /* kind 16: EFFECT_ARC_ANCHORED: the arc starts at a corner of the effect target_serial */
        u16 bolt_core;     /* kind 19: non-zero: the core model is LIG_EFF_THUNDER_C3 (else C2) */
        u16 smoke_unk_B2; /* kind 13: 14, set by bg_lig.c's bg_smoke_spawn (not read by kind 13) */
        u16 car_exploded;  /* kind 1 (effect_car.c): 1 once the machine exploded (effect_car_explode); 0 while it
                              has input */
        u16 hit_flags;     /* kind 4 (effect_car.c): EFFECT_CAR_HIT_* */
    };
    /* 0xB4 */ union {
        f32 arc_brightness; /* kinds 5, 10, 11, 16, 17, 21, 28, 32, 33: 0.5 * life (kind 16: at most 7.5); kind 19:
                               the model alpha is half of it (2 during the flash, then fading from 1) */
        f32 alpha;          /* kind 8: material alpha (eased to 1, fades at the end); kind 15: 255 at the start,
                               fades at the end (line sparks: its 255 * alpha, truncated to 8 bits, is the
                               line alpha); kind 39: 0.1 at the start, eased towards 1 (5 % per frame), multiplies
                               the colour */
        f32 size_factor;    /* kind 34: 0 in the template means 1; above 1 it multiplies scale_target, lengthens
                               the life (by size_factor / 7, 1..1.2 times), raises the size from which scale_target
                               shrinks and makes it fade during the last 50 frames instead of 40; kind 35: the quad
                               is 0.3 * size_factor wide and the smoke it spawns lives and grows with it; shrinks
                               (times life / 40) during the last 40 frames */
        f32 spread;         /* kind 12: how far apart the passes are drawn */
        f32 warp_strength;  /* kind 25: brightness of the model in the warp image (0.3 at the start, eased
                               towards 1, fades during the last 15 frames) */
        f32 car_unk_B4;     /* kind 1 (effect_car.c): 0.5 * (speed / 1200, at most 1), set by a boost start's
                               heat-haze ring (effect_car_boost_warp) */
    };
    /* 0xB8 */ union {
        Mtx car_rot;    /* kind 12: the machine's matrix when spawned, eased towards the current one */
        Mtx ground_rot; /* kind 15: rotation of the ground frame (the spark bounces at y < -0.5 in it) */
        Mtx frame;      /* kind 25: set by the spawner; pos is kept in this frame (effect_hboard_plane_update) */
        Mtx ufo_mtx;    /* kind 37: the machine's matrix when spawned, then matrix A at the end of every update
                           (not read) */
        Mtx car_mtx;    /* kind 1 (effect_car.c): the orientation of its machine (car_get_orientation, every
                           frame); kind 5 arcs spawned by effect_car.c get a copy (not read) */
    };
} Effect; /* size = 0xE8 (console; larger natively because of the pointers) */

/* The work block of a kind-25 effect (a heat-haze ring; Effect.owner_or_work, allocated by effect_hboard_plane_init):
 * its model is drawn small into a corner of the screen and copied into `image` (GX_TF_I4) by
 * effect_hboard_plane_draw_mask; effect_hboard_plane_draw_warp then uses that texture as the indirect (offset) texture
 * of a half-resolution copy of the screen. */
typedef struct EffectHboardPlaneWork {
    /* 0x00 */ GXTexObj tex;
    /* 0x20 */ void* image; /* allocated by the init, freed (one frame late) by the free function */
} EffectHboardPlaneWork;         /* size = 0x24 (console) */

/* A function of an effect kind (init, update, draw or free). */
typedef void (*EffectFunc)(Effect* effect);

/* The four functions of an effect kind. */
typedef struct EffectKindFuncs {
    /* 0x0 */ EffectFunc init;
    /* 0x4 */ EffectFunc update;
    /* 0x8 */ EffectFunc draw;
    /* 0xC */ EffectFunc free;
} EffectKindFuncs; /* size = 0x10 (console) */

/* g_effect_default_funcs (.data 0x1D638): the functions of the unused kinds 40..67 (nothing reads it). */
extern EffectKindFuncs g_effect_default_funcs;

/* ---- effect.c part 1 (main_rel 0x584AC-0x5A8CC) -------------------------------------------- */

u32 effect_rand(void);
/* port: the seed of effect_rand for the state log (docs/TESTING.md) */
u32 effect_get_rand_seed(void);
void effect_set_rand_seed(u32 seed);
void effect_init(void);
void effect_update(void);
void effect_free(void);
void effect_draw(void);
void effect_hboard_plane_pre_draw(void);
void effect_hboard_plane_draw(void);
s16 effect_spawn(const Effect* tmpl);
s16 effect_spawn_car(const Effect* tmpl);
s16 effect_spawn_car_b(const Effect* tmpl);
void effect_kill_kind(s32 kind);
void effect_reset(void);
void effect_car_table_init(Effect* effect);
void effect_car_table_update(Effect* effect);
void effect_car_table_draw(Effect* effect);
void effect_car_table_free(Effect* effect);
void effect_car_hit_table_init(Effect* effect);
void effect_car_hit_table_update(Effect* effect);
void effect_car_hit_table_draw(Effect* effect);
void effect_car_hit_table_free(Effect* effect);
void effect_default_init(Effect* effect);
void effect_default_update(Effect* effect);
void effect_default_draw(Effect* effect);
void effect_default_free(Effect* effect);
void effect_none_init(Effect* effect);
void effect_none_update(Effect* effect);
void effect_none_draw(Effect* effect);
void effect_none_free(Effect* effect);
void effect_streak_init(Effect* effect);
void effect_streak_update(Effect* effect);
void effect_streak_draw(Effect* effect);
void effect_streak_free(Effect* effect);
void effect_glow_init(Effect* effect);
void effect_glow_update(Effect* effect);
void effect_glow_draw(Effect* effect);
void effect_glow_free(Effect* effect);
void effect_arc_init(Effect* effect);
void effect_arc_update(Effect* effect);
void effect_arc_draw(Effect* effect);
void effect_arc_free(Effect* effect);

/* ---- effect.c part 2 (main_rel 0x5A8D0-0x5E3C0): the functions of kinds 6..15 ------------------ */

void effect_rocket_start_e3scn_init(Effect* effect);
void effect_rocket_start_e3scn_update(Effect* effect);
void effect_rocket_start_e3scn_draw(Effect* effect);
void effect_rocket_start_e3scn_free(Effect* effect);
void effect_rstart_e3scn_ptcl_init(Effect* effect);
void effect_rstart_e3scn_ptcl_update(Effect* effect);
void effect_rstart_e3scn_ptcl_draw(Effect* effect);
void effect_rstart_e3scn_ptcl_free(Effect* effect);
void effect_rstart_e3scn_ptclfrag_init(Effect* effect);
void effect_rstart_e3scn_ptclfrag_update(Effect* effect);
void effect_rstart_e3scn_ptclfrag_draw(Effect* effect);
void effect_rstart_e3scn_ptclfrag_free(Effect* effect);
void effect_rstart_e3scn_ring_init(Effect* effect);
void effect_rstart_e3scn_ring_update(Effect* effect);
void effect_rstart_e3scn_ring_draw(Effect* effect);
void effect_rstart_e3scn_ring_free(Effect* effect);
void effect_front_thunder_init(Effect* effect);
void effect_front_thunder_update(Effect* effect);
void effect_front_thunder_draw(Effect* effect);
void effect_front_thunder_free(Effect* effect);
void effect_front_thunder_out_init(Effect* effect);
void effect_front_thunder_out_update(Effect* effect);
void effect_front_thunder_out_draw(Effect* effect);
void effect_front_thunder_out_free(Effect* effect);
void effect_belt_init(Effect* effect);
void effect_belt_update(Effect* effect);
void effect_belt_draw(Effect* effect);
void effect_belt_free(Effect* effect);
void effect_smoke_init(Effect* effect);
void effect_smoke_update(Effect* effect);
void effect_smoke_draw(Effect* effect);
void effect_smoke_free(Effect* effect);
void effect_repair_init(Effect* effect);
void effect_repair_free(Effect* effect);
void effect_repair_update(Effect* effect);
void effect_repair_draw(Effect* effect);
void effect_spark_init(Effect* effect);
void effect_spark_free(Effect* effect);
void effect_spark_update(Effect* effect);
void effect_spark_draw(Effect* effect);

/* ---- effect.c part 3 (main_rel 0x5E3C4-0x61CC4): the functions of kinds 16..24, kind-25 init/update - */

void effect_orbit_arc_init(Effect* effect);
void effect_orbit_arc_update(Effect* effect);
void effect_orbit_arc_draw(Effect* effect);
void effect_orbit_arc_free(Effect* effect);
void effect_flare_init(Effect* effect);
void effect_flare_update(Effect* effect);
void effect_flare_draw(Effect* effect);
void effect_flare_free(Effect* effect);
void effect_emergency_init(Effect* effect);
void effect_emergency_update(Effect* effect);
void effect_emergency_draw(Effect* effect);
void effect_emergency_free(Effect* effect);
void effect_bolt_init(Effect* effect);
void effect_bolt_free(Effect* effect);
void effect_bolt_update(Effect* effect);
void effect_bolt_draw(Effect* effect);
void effect_leaf_init(Effect* effect);
void effect_leaf_update(Effect* effect);
void effect_leaf_draw(Effect* effect);
void effect_leaf_free(Effect* effect);
void effect_hitmark_init(Effect* effect);
void effect_hitmark_free(Effect* effect);
void effect_hitmark_update(Effect* effect);
void effect_hitmark_draw(Effect* effect);
void effect_fade_quad_init(Effect* effect);
void effect_fade_quad_free(Effect* effect);
void effect_fade_quad_update(Effect* effect);
void effect_fade_quad_draw(Effect* effect);
void effect_turbo_end_init(Effect* effect);
void effect_turbo_end_update(Effect* effect);
void effect_turbo_end_draw(Effect* effect);
void effect_turbo_end_free(Effect* effect);
void effect_jump_ptcl_init(Effect* effect);
void effect_jump_ptcl_update(Effect* effect);
void effect_jump_ptcl_draw(Effect* effect);
void effect_jump_ptcl_free(Effect* effect);
void effect_hboard_plane_init(Effect* effect);
void effect_hboard_plane_update(Effect* effect);

/* ---- effect.c part 4 (main_rel 0x61CC8-0x65420): the rest of kind 25, kinds 26..32 ------------- */

void effect_hboard_plane_table_draw(Effect* effect);
void effect_hboard_plane_free(Effect* effect);
void effect_hboard_plane_draw_mask(Effect* effect);
void effect_hboard_plane_draw_warp(Effect* effect);
void effect_water_init(Effect* effect);
void effect_water_update(Effect* effect);
void effect_water_draw(Effect* effect);
void effect_water_free(Effect* effect);
void effect_water_smoke_init(Effect* effect);
void effect_water_smoke_update(Effect* effect);
void effect_water_smoke_draw(Effect* effect);
void effect_water_smoke_free(Effect* effect);
void effect_spin_atk_init(Effect* effect);
void effect_spin_atk_free(Effect* effect);
void effect_spin_atk_reset_blur(Effect* effect);
void effect_spin_atk_update(Effect* effect);
void effect_spin_atk_draw(Effect* effect);
void effect_break_smoke_init(Effect* effect);
void effect_break_smoke_update(Effect* effect);
void effect_break_smoke_draw(Effect* effect);
void effect_break_smoke_free(Effect* effect);
void effect_break_start_ptcl_init(Effect* effect);
void effect_break_start_ptcl_free(Effect* effect);
void effect_break_start_ptcl_update(Effect* effect);
void effect_break_start_ptcl_draw(Effect* effect);
void effect_break_ptcl_init(Effect* effect);
void effect_break_ptcl_free(Effect* effect);
void effect_break_ptcl_update(Effect* effect);
void effect_break_ptcl_draw(Effect* effect);
void effect_break_ball_init(Effect* effect);
void effect_break_ball_update(Effect* effect);
void effect_break_ball_draw(Effect* effect);

/* ---- effect.c part 5 (main_rel 0x65420-0x680F8): kinds 33..39 ---------------------------------- */

void effect_break_ball_free(Effect* effect);
void effect_break_ball_bomb_init(Effect* effect);
void effect_break_ball_bomb_update(Effect* effect);
void effect_break_ball_bomb_draw(Effect* effect);
void effect_break_ball_bomb_free(Effect* effect);
void effect_bomb_fire_init(Effect* effect);
void effect_bomb_fire_free(Effect* effect);
void effect_bomb_fire_update(Effect* effect);
void effect_bomb_fire_draw(Effect* effect);
void effect_ufo_init(Effect* effect);
void effect_ufo_free(Effect* effect);
void effect_ufo_update(Effect* effect);
void effect_ufo_draw(Effect* effect);
void effect_bomb_ctrl_init(Effect* effect);
void effect_bomb_ctrl_free(Effect* effect);
void effect_bomb_ctrl_update(Effect* effect);
void effect_bomb_ctrl_draw(Effect* effect);
void effect_dirt_init(Effect* effect);
void effect_dirt_free(Effect* effect);
void effect_dirt_update(Effect* effect);
void effect_dirt_draw(Effect* effect);
void effect_bomb_missile_init(Effect* effect);
void effect_bomb_missile_free(Effect* effect);
void effect_bomb_missile_update(Effect* effect);
void effect_bomb_missile_draw(Effect* effect);
void effect_bomb_missile_smoke_init(Effect* effect);
void effect_bomb_missile_smoke_update(Effect* effect);
void effect_bomb_missile_smoke_draw(Effect* effect);
void effect_bomb_missile_smoke_free(Effect* effect);

/* ---- data no code reads --------------------------------------------------------------------- */

/* g_effect_kind_names (.data 0x1D0C8, strings 0x1CC78..0x1D0C5): the game's names of the effect kinds
 * ("ET_COLI_PARTICLE" .. "ET_TMP024", index Effect.kind). */
extern const char* g_effect_kind_names[EFFECT_KIND_NUM];
/* g_effect_index_table_a, g_effect_index_table_b (.data 0x1C698, one dtk object): two tables of indices
 * (0..233; 0..136 with a few entries moved) at the start of the file's .data. */
extern s32 g_effect_index_table_a[234];
extern s32 g_effect_index_table_b[138];

#endif
