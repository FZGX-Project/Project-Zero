/* effect.c - the effects ("particles") of the race (main.rel): the effect pools, spawning, the
 * per-frame update and draw loops, and the functions of the effect kinds. */
/* Subsystem document: docs/game/effects.md */
/* clang-format off */
#include "game.h"
#include "main/effect.h"
#include "main/_prolog.h"
#include "main/archive.h"
#include "main/avline.h"
#include "main/background.h"
#include "main/car.h"
#include "main/driver.h"
#include "main/game_c.h"
#include "main/prog.h"
#include "main/ptclput.h"
#include "main/stcoli.h"
#include "dol/avload.h"
#include "dol/avsystem.h"
#include "dol/gxutil.h"
#include "dol/main.h"
#include "dol/mathutil.h"
#include "dol/mathutil_ext.h"
#include "dol/osalloc.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/effect_car.h"
#include "main/camera.h"
/* clang-format on */

/* perf_timer slot of effect_draw / effect_hboard_plane_draw. */
#define EFFECT_PERF_TIMER 9

/* Model of g_efcmdl_gma drawn by the glow effects (kind 3). */
#define EFFECT_GLOW_MODEL 18
/* Models of g_efcmdl_gma given to the kind-8 puffs (spawned by kind 7; also drawn by kind 9) and to the
 * kind-9 puffs (spawned by kind 6). */
#define EFFECT_RSTART_E3SCN_PTCLFRAG_MODEL 14
#define EFFECT_RSTART_E3SCN_RING_MODEL 36

/* The start of main.rel's locked-cache work area (g_lc_work) as effect.c uses it: the view matrix and
 * a scratch vector (the same one as StcoliScratch.tmp). */
typedef struct EffectLcWork {
    /* 0x00 */ Mtx view;
    /* 0x30 */ u8 pad_30[0xA4];
    /* 0xD4 */ Vec tmp;
} EffectLcWork;

/* g_lc_work as effect.c reads it (camera.c keeps the previous view matrix at its start). */
static inline EffectLcWork* effect_lc_work(void) { return (EffectLcWork*)g_lc_work; }

/* ---- .data ------------------------------------------------------------------------------------- */

/* 0x1C698: two tables of indices that no code reads (dtk keeps them as one object; the file's functions
 * address their other data from this point). */
/* clang-format off */
s32 g_effect_index_table_a[234] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19,
    20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39,
    40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59,
    60, 61, 62, 63, 64, 65, 66, 67, 68, 69, 70, 71, 72, 73, 74, 75, 76, 77, 78, 79,
    80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 91, 92, 93, 94, 95, 96, 97, 98, 99,
    100, 101, 102, 103, 104, 105, 106, 107, 108, 109, 110, 111, 112, 113, 114, 115, 116, 117, 118, 119,
    120, 121, 122, 123, 124, 125, 126, 127, 128, 129, 130, 131, 132, 133, 134, 135, 136, 137, 138, 139,
    140, 141, 142, 143, 144, 145, 146, 147, 148, 149, 150, 151, 152, 153, 154, 155, 156, 157, 158, 159,
    160, 161, 162, 163, 164, 165, 166, 167, 168, 169, 170, 171, 172, 173, 174, 175, 176, 177, 178, 179,
    180, 181, 182, 183, 184, 185, 186, 187, 188, 189, 190, 191, 192, 193, 194, 195, 196, 197, 198, 199,
    200, 201, 202, 203, 204, 205, 206, 207, 208, 209, 210, 211, 212, 213, 214, 215, 216, 217, 218, 219,
    220, 221, 222, 223, 224, 225, 226, 227, 228, 229, 230, 231, 232, 233,
};
/* 0x1CA30 */ s32 g_effect_index_table_b[138] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19,
    20, 21, 22, 0, 23, 26, 27, 28, 29, 30, 31, 32, 33, 34, 24, 25, 35, 36, 37, 38,
    39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58,
    59, 60, 61, 62, 63, 64, 65, 66, 67, 68, 69, 70, 71, 72, 73, 74, 75, 76, 77, 78,
    79, 80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 91, 92, 93, 94, 95, 96, 97, 98,
    99, 100, 101, 102, 103, 104, 105, 106, 107, 108, 109, 110, 111, 112, 113, 114, 115, 116, 117, 118,
    119, 120, 121, 122, 123, 124, 125, 126, 127, 128, 129, 130, 131, 132, 133, 134, 135, 136,
};
/* clang-format on */

/* 0x1CC68: the direction kinds 20, 23 and 26 drift in (0.003 of it is added to their velocity every
 * frame), read through s_effect_fall_dir_ptr (0x1CC74). */
static Vec s_effect_fall_dir = {0.0f, -1.0f, 0.0f};
/* 0x1CC74 */ static Vec* s_effect_fall_dir_ptr = &s_effect_fall_dir;

/* 0x1D0C8 (strings at 0x1CC78..0x1D0C5): the game's names of the effect kinds, index Effect.kind (no code
 * reads them). */
/* clang-format off */
const char* g_effect_kind_names[EFFECT_KIND_NUM] = {
    /* 0 */ "ET_COLI_PARTICLE", "ET_CAR_EFFECT", "ET_DRIFT_PTCL", "ET_CARSTAB_SRIP01",
    /* 4 */ "ET_CAR_COLIP", "ET_CAR_THUNDER01", "ET_ROCKET_START_E3SCN", "ET_RSTART_E3SCN_PTCL",
    /* 8 */ "ET_RSTART_E3SCN_PTCLFRAG", "ET_RSTART_E3SCN_RING", "ET_CAR_FRONT_THUNDER", "ET_CAR_FRONT_THUNDER_OUT",
    /* 12 */ "ET_CAR_BELT", "ET_CAR_SMOKE", "ET_CAR_REPAIR", "ET_CAR_SPARK",
    /* 16 */ "ET_CAR_THUNDER02", "ET_CAR_THUNDER03", "ET_CAR_EMERGENCY", "ET_BG_THUNDER01",
    /* 20 */ "ET_CAR_LEAF", "ET_CAR_HITMARK", "ET_CAR_HITMARK2", "ET_CAR_TURBO_END",
    /* 24 */ "ET_CAR_JUMP_PTCL", "ET_HBOARD_PLANE", "ET_CAR_WATER", "ET_CAR_WATER_SMOKE",
    /* 28 */ "ET_CAR_SPIN_ATK", "ET_CAR_BREAK_SMOKE", "ET_CAR_BREAK_START_PTCL", "ET_CAR_BREAK_PTCL",
    /* 32 */ "ET_CAR_BREAK_BALL", "ET_CAR_BREAK_BALL_BOMB", "ET_CAR_BOMB_FIRE", "ET_CAR_BOMB_MISSILE",
    /* 36 */ "ET_CAR_BOMB_MISSILE_SMOKE", "ET_CAR_UFO", "ET_CAR_BOMB_CTRL", "ET_CAR_DIRT",
    /* 40 */ "ET_DMY001", "ET_DMY002", "ET_DMY003", "ET_DMY004",
    /* 44 */ "ET_TMP001", "ET_TMP002", "ET_TMP003", "ET_TMP004",
    /* 48 */ "ET_TMP005", "ET_TMP006", "ET_TMP007", "ET_TMP008",
    /* 52 */ "ET_TMP009", "ET_TMP010", "ET_TMP011", "ET_TMP012",
    /* 56 */ "ET_TMP013", "ET_TMP014", "ET_TMP015", "ET_TMP016",
    /* 60 */ "ET_TMP017", "ET_TMP018", "ET_TMP019", "ET_TMP020",
    /* 64 */ "ET_TMP021", "ET_TMP022", "ET_TMP023", "ET_TMP024",
};
/* clang-format on */

/* 0x1D1D8 .. 0x1D627: the functions of each kind (index Effect.kind). */
/* clang-format off */
/* 0x1D1D8 */ static EffectFunc s_effect_init_funcs[EFFECT_KIND_NUM + 1] = {
    /* 0 */ effect_none_init, effect_car_table_init, effect_streak_init, effect_glow_init,
    /* 4 */ effect_car_hit_table_init, effect_arc_init, effect_rocket_start_e3scn_init, effect_rstart_e3scn_ptcl_init,
    /* 8 */ effect_rstart_e3scn_ptclfrag_init, effect_rstart_e3scn_ring_init,
    /* 10 */ effect_front_thunder_init, effect_front_thunder_out_init,
    /* 12 */ effect_belt_init, effect_smoke_init, effect_repair_init, effect_spark_init,
    /* 16 */ effect_orbit_arc_init, effect_flare_init, effect_emergency_init, effect_bolt_init,
    /* 20 */ effect_leaf_init, effect_hitmark_init, effect_fade_quad_init, effect_turbo_end_init,
    /* 24 */ effect_jump_ptcl_init, effect_hboard_plane_init, effect_water_init, effect_water_smoke_init,
    /* 28 */ effect_spin_atk_init, effect_break_smoke_init, effect_break_start_ptcl_init, effect_break_ptcl_init,
    /* 32 */ effect_break_ball_init, effect_break_ball_bomb_init, effect_bomb_fire_init, effect_bomb_missile_init,
    /* 36 */ effect_bomb_missile_smoke_init, effect_ufo_init, effect_bomb_ctrl_init, effect_dirt_init,
    /* 40 */ effect_default_init, effect_default_init, effect_default_init, effect_default_init,
    /* 44 */ effect_default_init, effect_default_init, effect_default_init, effect_default_init,
    /* 48 */ effect_default_init, effect_default_init, effect_default_init, effect_default_init,
    /* 52 */ effect_default_init, effect_default_init, effect_default_init, effect_default_init,
    /* 56 */ effect_default_init, effect_default_init, effect_default_init, effect_default_init,
    /* 60 */ effect_default_init, effect_default_init, effect_default_init, effect_default_init,
    /* 64 */ effect_default_init, effect_default_init, effect_default_init, effect_default_init,
    NULL,
};
/* 0x1D2EC */ static EffectFunc s_effect_update_funcs[EFFECT_KIND_NUM + 1] = {
    /* 0 */ effect_none_update, effect_car_table_update, effect_streak_update, effect_glow_update,
    /* 4 */ effect_car_hit_table_update, effect_arc_update,
    /* 6 */ effect_rocket_start_e3scn_update, effect_rstart_e3scn_ptcl_update,
    /* 8 */ effect_rstart_e3scn_ptclfrag_update, effect_rstart_e3scn_ring_update,
    /* 10 */ effect_front_thunder_update, effect_front_thunder_out_update,
    /* 12 */ effect_belt_update, effect_smoke_update, effect_repair_update, effect_spark_update,
    /* 16 */ effect_orbit_arc_update, effect_flare_update, effect_emergency_update, effect_bolt_update,
    /* 20 */ effect_leaf_update, effect_hitmark_update, effect_fade_quad_update, effect_turbo_end_update,
    /* 24 */ effect_jump_ptcl_update, effect_hboard_plane_update, effect_water_update, effect_water_smoke_update,
    /* 28 */ effect_spin_atk_update, effect_break_smoke_update,
    /* 30 */ effect_break_start_ptcl_update, effect_break_ptcl_update,
    /* 32 */ effect_break_ball_update, effect_break_ball_bomb_update,
    /* 34 */ effect_bomb_fire_update, effect_bomb_missile_update,
    /* 36 */ effect_bomb_missile_smoke_update, effect_ufo_update, effect_bomb_ctrl_update, effect_dirt_update,
    /* 40 */ effect_default_update, effect_default_update, effect_default_update, effect_default_update,
    /* 44 */ effect_default_update, effect_default_update, effect_default_update, effect_default_update,
    /* 48 */ effect_default_update, effect_default_update, effect_default_update, effect_default_update,
    /* 52 */ effect_default_update, effect_default_update, effect_default_update, effect_default_update,
    /* 56 */ effect_default_update, effect_default_update, effect_default_update, effect_default_update,
    /* 60 */ effect_default_update, effect_default_update, effect_default_update, effect_default_update,
    /* 64 */ effect_default_update, effect_default_update, effect_default_update, effect_default_update,
    NULL,
};
/* 0x1D400 */ static EffectFunc s_effect_draw_funcs[EFFECT_KIND_NUM + 1] = {
    /* 0 */ effect_none_draw, effect_car_table_draw, effect_streak_draw, effect_glow_draw,
    /* 4 */ effect_car_hit_table_draw, effect_arc_draw, effect_rocket_start_e3scn_draw, effect_rstart_e3scn_ptcl_draw,
    /* 8 */ effect_rstart_e3scn_ptclfrag_draw, effect_rstart_e3scn_ring_draw,
    /* 10 */ effect_front_thunder_draw, effect_front_thunder_out_draw,
    /* 12 */ effect_belt_draw, effect_smoke_draw, effect_repair_draw, effect_spark_draw,
    /* 16 */ effect_orbit_arc_draw, effect_flare_draw, effect_emergency_draw, effect_bolt_draw,
    /* 20 */ effect_leaf_draw, effect_hitmark_draw, effect_fade_quad_draw, effect_turbo_end_draw,
    /* 24 */ effect_jump_ptcl_draw, effect_hboard_plane_table_draw, effect_water_draw, effect_water_smoke_draw,
    /* 28 */ effect_spin_atk_draw, effect_break_smoke_draw, effect_break_start_ptcl_draw, effect_break_ptcl_draw,
    /* 32 */ effect_break_ball_draw, effect_break_ball_bomb_draw, effect_bomb_fire_draw, effect_bomb_missile_draw,
    /* 36 */ effect_bomb_missile_smoke_draw, effect_ufo_draw, effect_bomb_ctrl_draw, effect_dirt_draw,
    /* 40 */ effect_default_draw, effect_default_draw, effect_default_draw, effect_default_draw,
    /* 44 */ effect_default_draw, effect_default_draw, effect_default_draw, effect_default_draw,
    /* 48 */ effect_default_draw, effect_default_draw, effect_default_draw, effect_default_draw,
    /* 52 */ effect_default_draw, effect_default_draw, effect_default_draw, effect_default_draw,
    /* 56 */ effect_default_draw, effect_default_draw, effect_default_draw, effect_default_draw,
    /* 60 */ effect_default_draw, effect_default_draw, effect_default_draw, effect_default_draw,
    /* 64 */ effect_default_draw, effect_default_draw, effect_default_draw, effect_default_draw,
    NULL,
};
/* 0x1D514 */ static EffectFunc s_effect_free_funcs[EFFECT_KIND_NUM + 1] = {
    /* 0 */ effect_none_free, effect_car_table_free, effect_streak_free, effect_glow_free,
    /* 4 */ effect_car_hit_table_free, effect_arc_free, effect_rocket_start_e3scn_free, effect_rstart_e3scn_ptcl_free,
    /* 8 */ effect_rstart_e3scn_ptclfrag_free, effect_rstart_e3scn_ring_free,
    /* 10 */ effect_front_thunder_free, effect_front_thunder_out_free,
    /* 12 */ effect_belt_free, effect_smoke_free, effect_repair_free, effect_spark_free,
    /* 16 */ effect_orbit_arc_free, effect_flare_free, effect_emergency_free, effect_bolt_free,
    /* 20 */ effect_leaf_free, effect_hitmark_free, effect_fade_quad_free, effect_turbo_end_free,
    /* 24 */ effect_jump_ptcl_free, effect_hboard_plane_free, effect_water_free, effect_water_smoke_free,
    /* 28 */ effect_spin_atk_free, effect_break_smoke_free, effect_break_start_ptcl_free, effect_break_ptcl_free,
    /* 32 */ effect_break_ball_free, effect_break_ball_bomb_free, effect_bomb_fire_free, effect_bomb_missile_free,
    /* 36 */ effect_bomb_missile_smoke_free, effect_ufo_free, effect_bomb_ctrl_free, effect_dirt_free,
    /* 40 */ effect_default_free, effect_default_free, effect_default_free, effect_default_free,
    /* 44 */ effect_default_free, effect_default_free, effect_default_free, effect_default_free,
    /* 48 */ effect_default_free, effect_default_free, effect_default_free, effect_default_free,
    /* 52 */ effect_default_free, effect_default_free, effect_default_free, effect_default_free,
    /* 56 */ effect_default_free, effect_default_free, effect_default_free, effect_default_free,
    /* 60 */ effect_default_free, effect_default_free, effect_default_free, effect_default_free,
    /* 64 */ effect_default_free, effect_default_free, effect_default_free, effect_default_free,
    NULL,
};
/* clang-format on */

/* 0x1D628: state of effect_rand (and of the copies of it the game inlined). */
static u32 s_effect_rand_seed = 1;

/* 0x1D62C: "effect.c", the file name of the alloc calls. */

/* 0x1D638 */ EffectKindFuncs g_effect_default_funcs = {
    effect_default_init,
    effect_default_update,
    effect_default_draw,
    effect_default_free,
};

/* 0x1D648, 0x1D670, 0x1D698: x, y and z of the curve of an arc (kind 5), from the machine (time 0) to
 * the effect (time 1); effect_arc_draw sets the values and slopes before it evaluates them. */
static AnimCurveKey s_arc_curve_x[2] = {{2, 0.0f, 0.0f, 0.0f, 0.0f}, {2, 1.0f, 0.0f, 0.0f, 0.0f}};
static AnimCurveKey s_arc_curve_y[2] = {{2, 0.0f, 0.0f, 0.0f, 0.0f}, {2, 1.0f, 0.0f, 0.0f, 0.0f}};
static AnimCurveKey s_arc_curve_z[2] = {{2, 0.0f, 0.0f, 0.0f, 0.0f}, {2, 1.0f, 0.0f, 0.0f, 0.0f}};

/* One vertex of the shape of a kind-10/11 line (in the machine's space, see effect_front_thunder_draw). */
typedef struct EffectLineShape {
    /* 0x0 */ f32 wave; /* height: times sin(Effect.line_phase) */
    /* 0x4 */ f32 z;    /* distance along the machine */
} EffectLineShape;      /* size = 0x8 */

/* 0x1D6C0: the shape of the kind-10 lines (entry 0, the start point, is not read). */
static EffectLineShape s_front_thunder_shape[14] = {
    {0.0f, 0.0f},  {-0.1f, -0.1f}, {0.1f, -0.38f}, {0.6f, -0.12f}, {0.9f, 0.5f},   {0.97f, 1.0f},  {1.0f, 2.0f},
    {1.01f, 3.0f}, {1.01f, 4.0f},  {1.02f, 6.0f},  {1.02f, 8.0f},  {1.02f, 11.0f}, {1.03f, 13.0f}, {1.03f, 14.0f},
};

/* 0x1D730: the shape of the kind-11 lines (entry 0 is not read). */
static EffectLineShape s_front_thunder_out_shape[15] = {
    {0.0f, 0.0f},  {-0.8f, -0.8f}, {-0.8f, -2.0f}, {0.0f, -3.0f}, {1.0f, -3.5f},
    {2.0f, -3.5f}, {4.0f, -3.0f},  {5.8f, -1.0f},  {6.3f, 0.0f},  {6.8f, 3.0f},
    {7.1f, 5.0f},  {7.3f, 8.0f},   {8.0f, 9.7f},   {8.5f, 11.0f}, {8.8f, 12.0f},
};

/* 0x1D7A8, 0x1D7D0, 0x1D7F8 (the rest of dtk's object s_front_thunder_out_shape, addressed from the start of the
 * file's .data): x, y and z of the curve of a kind-16 arc, set by effect_orbit_arc_draw_node like
 * s_arc_curve_x by effect_arc_draw. */
static AnimCurveKey s_orbit_arc_curve_x[2] = {{2, 0.0f, 0.0f, 0.0f, 0.0f}, {2, 1.0f, 0.0f, 0.0f, 0.0f}};
static AnimCurveKey s_orbit_arc_curve_y[2] = {{2, 0.0f, 0.0f, 0.0f, 0.0f}, {2, 1.0f, 0.0f, 0.0f, 0.0f}};
static AnimCurveKey s_orbit_arc_curve_z[2] = {{2, 0.0f, 0.0f, 0.0f, 0.0f}, {2, 1.0f, 0.0f, 0.0f, 0.0f}};

/* 0x1D820..0x1D8A3: the background model names of the kind-19 bolts ("LIG_EFF_THUNDER_E1".."E4",
 * "LIG_EFF_THUNDER_C3", "LIG_EFF_THUNDER_C2") and the message "nodeNULL" (string literals in
 * effect_bolt_draw). */

/* 0x1D8A4: the life of the kind-25 effects (set again by effect_hboard_plane_init); the warp ring grows over it
 * and pulses with a period of twice it. */
static f32 s_hboard_plane_life = 30.0f;

/* port: on the console the half-resolution copy of the screen that the kind-25 warp samples is written
 * over the start-up logo image (main.dol g_boot_logo_image, 0x25800 bytes, free after the start-up); the
 * port gives it a buffer of its own of the same size (GXCopyTex destinations are handles natively). */
static _Alignas(32) u8 s_hboard_plane_screen_image[0x25800];

/* ---- .bss -------------------------------------------------------------------------------------- */

/* 0x6C848 */ static Effect* s_effects;          /* the first pool, EFFECT_NUM records */
/* 0x6C84C */ static Effect* s_effects_b;        /* the second pool, EFFECT_B_NUM records */
/* 0x6C850 */ static s16 s_effect_serial;        /* the next Effect.serial (0..0x7FFF) */
/* 0x6C854 */ static u32 s_draw_usec_max;        /* the longest effect_draw so far, microseconds */
/* 0x6C858 */ static u32 s_hboard_plane_draw_usec_max; /* the longest effect_hboard_plane_draw so far */
/* 0x6C85C..0x6C868: effects of some kinds updated this frame (effect_update clears them); an update
 * function past the limit of its counter kills the effect. */
/* 0x6C85C */ static s32 s_update_count_a;      /* kinds 15 and 20, at most 200 */
/* 0x6C860 */ static s32 s_update_count_b;      /* kinds 13, 27 and 29, at most 150 */
/* 0x6C864 */ static s32 s_update_count_c;      /* kind 25, at most 1 */
/* 0x6C868 */ static s32 s_update_count_d;      /* kind 26, at most 50 */
/* 0x6C86C */ static s32 s_bolt_fade_frames;  /* 30 (effect_bolt_init): frames of a bolt's fade-out */
/* 0x6C870 */ static s32 s_bolt_flash_frames; /* 8 (effect_bolt_init): frames of a bolt's flash */

/* (f32)effect_rand() / 32767: a random number 0..1 (the game inlines this many times). */
static inline f32 effect_rand_unit(void) { return (f32)effect_rand() / 32767.0f; }

/* port: the game stores colour components with psq_st through GQR2 (u8, set by mathutil_init): the
 * value is clamped to 0..255, then truncated. */
static u8 effect_quantize_u8(f32 x) {
    if (!(x > 0.0f)) {
        return 0;
    }
    if (x >= 255.0f) {
        return 255;
    }
    return (u8)x;
}

/* The first free record of a pool (searching `count` records) is marked EFFECT_ACTIVE; returns its index,
 * or -1 when there is none (inlined by the spawn functions). */
static inline s32 effect_take_free(Effect* pool, s32 count) {
    Effect* effect = pool;
    s32 i;

    for (i = 0; i < count; i++, effect++) {
        if (effect->active == EFFECT_FREE) {
            effect->active = EFFECT_ACTIVE;
            return i;
        }
    }
    return -1;
}

/* Copies a template into record `index` of a pool, runs the init function of its kind and numbers it
 * (inlined by the spawn functions). Returns the serial number. */
static inline s16 effect_start(Effect* pool, s32 index, const Effect* tmpl) {
    Effect* effect = &pool[index];

    memcpy(effect, tmpl, sizeof(Effect));
    effect->active = EFFECT_ACTIVE;
    effect->slot = index;
    s_effect_init_funcs[effect->kind](effect);
    effect->serial = s_effect_serial;
    s_effect_serial++;
    if (s_effect_serial < 0) {
        s_effect_serial = 0;
    }
    return effect->serial;
}

/* The random number generator of the effects (ANSI rand): 0..0x7FFF. */
/* @orig main_rel 0x000584AC */
u32 effect_rand(void) {
    s_effect_rand_seed = s_effect_rand_seed * 0x41C64E6Du + 0x3039u;
    return (s_effect_rand_seed >> 16) & 0x7FFF;
}

/* port: development helpers of the state log (docs/TESTING.md): the effects' own
 * random seed in the state log (the effects consume it, and some of them g_rand_seed too). Not in the original. */
u32 effect_get_rand_seed(void) { return s_effect_rand_seed; }
/* Sets the seed of effect_rand (src/app/parity_game.c: a race input's "poke effect_rand_seed"). */
void effect_set_rand_seed(u32 seed) { s_effect_rand_seed = seed; }

/* Allocates the two pools and numbers their records; starts the particle and line queues. */
/* @orig main_rel 0x000584D4 */
void effect_init(void) {
    Effect* effect;
    s32 i;

    s_effects = alloc_calloc(g_main_heap, EFFECT_NUM * sizeof(Effect), "effect.c", 193);
    s_effects_b = alloc_calloc(g_main_heap, EFFECT_B_NUM * sizeof(Effect), "effect.c", 194);
    s_effect_serial = 0;
    effect = s_effects;
    for (i = 0; i < EFFECT_NUM; i++, effect++) {
        effect->slot = i;
        effect->serial = -1;
    }
    effect = s_effects_b;
    for (i = 0; i < EFFECT_B_NUM; i++, effect++) {
        effect->slot = i;
        effect->serial = -1;
    }
    ptclput_init();
    avline_list_init();
    s_draw_usec_max = 0;
    s_hboard_plane_draw_usec_max = 0;
}

/* Once per frame: counts down the life of every effect, frees the effects whose life ran out or that
 * are dying, updates the others (after saving their position in prev_pos). Nothing happens in game
 * mode 40. */
/* @orig main_rel 0x00058694 */
void effect_update(void) {
    Effect* effect;
    s32 i;

    if (game_get_race_state() == 40) {
        return;
    }
    effect = s_effects;
    s_update_count_a = 0;
    s_update_count_b = 0;
    s_update_count_c = 0;
    s_update_count_d = 0;
    perf_timer_start(EFFECT_PERF_TIMER);
    for (i = EFFECT_NUM; i > 0; i--, effect++) {
        if (effect->active) {
            effect->life--;
            if (effect->life == 0 || effect->active == EFFECT_DYING) {
                s_effect_free_funcs[effect->kind](effect);
                effect->active = EFFECT_FREE;
            } else {
                effect->prev_pos = effect->pos;
                s_effect_update_funcs[effect->kind](effect);
            }
        }
    }
    effect = s_effects_b;
    for (i = EFFECT_B_NUM; i > 0; i--, effect++) {
        if (effect->active) {
            effect->life--;
            if (effect->life == 0 || effect->active == EFFECT_DYING) {
                s_effect_free_funcs[effect->kind](effect);
                effect->active = EFFECT_FREE;
            } else {
                effect->prev_pos = effect->pos;
                s_effect_update_funcs[effect->kind](effect);
            }
        }
    }
    perf_timer_get_usec(EFFECT_PERF_TIMER);
}

/* Frees every effect, the particle and line queues and the two pools. */
/* @orig main_rel 0x00058854 */
void effect_free(void) {
    Effect* effect;
    s32 i;

    ptclput_free();
    avline_list_free();
    effect = s_effects;
    for (i = EFFECT_NUM; i > 0; i--, effect++) {
        if (effect->active) {
            s_effect_free_funcs[effect->kind](effect);
            effect->active = EFFECT_FREE;
        }
    }
    effect = s_effects_b;
    for (i = EFFECT_B_NUM; i > 0; i--, effect++) {
        if (effect->active) {
            s_effect_free_funcs[effect->kind](effect);
            effect->active = EFFECT_FREE;
        }
    }
    alloc_free(g_main_heap, s_effects, "effect.c", 342);
    alloc_free(g_main_heap, s_effects_b, "effect.c", 343);
    s_effects = NULL;
    s_effects_b = NULL;
}

/* port: the frame interpolation's tags of the effects (docs/FRAMERATE.md "Tags (0.2.0)"; not in the original, nothing
 * changes in the game): how the draws of each kind move in the pictures between two game pictures.
 *   CAR:  on its machine (car_index): placed from the machine's matrix every frame (car_local_pos, the machine point,
 *         circling it) - moves with the machine's tag (0x10000 + machine, Car.body_mtx).
 *   FREE: in the world with its own velocity - tag 0x30000 + serial at T(pos); PREV: born in this frame, it was at
 *         prev_pos (the position before this frame's update) if that is near (jump test below).
 *   NONE: not tagged (draws nothing, or kind 25: a screen-space warp of the screen copy).
 * Kinds 40..67 draw nothing. */
#define EFFECT_PORT_INTERP_NONE 0
#define EFFECT_PORT_INTERP_CAR 1
#define EFFECT_PORT_INTERP_FREE 2
static const u8 s_effect_port_interp_kinds[40] = {
    /* 0 */ EFFECT_PORT_INTERP_NONE, EFFECT_PORT_INTERP_NONE, EFFECT_PORT_INTERP_FREE, EFFECT_PORT_INTERP_FREE,
    /* 4 */ EFFECT_PORT_INTERP_NONE, EFFECT_PORT_INTERP_CAR, EFFECT_PORT_INTERP_NONE, EFFECT_PORT_INTERP_FREE,
    /* 8 */ EFFECT_PORT_INTERP_FREE, EFFECT_PORT_INTERP_CAR, EFFECT_PORT_INTERP_CAR, EFFECT_PORT_INTERP_CAR,
    /* 12 */ EFFECT_PORT_INTERP_CAR, EFFECT_PORT_INTERP_FREE, EFFECT_PORT_INTERP_CAR, EFFECT_PORT_INTERP_FREE,
    /* 16 */ EFFECT_PORT_INTERP_CAR, EFFECT_PORT_INTERP_CAR, EFFECT_PORT_INTERP_CAR, EFFECT_PORT_INTERP_FREE,
    /* 20 */ EFFECT_PORT_INTERP_FREE, EFFECT_PORT_INTERP_CAR, EFFECT_PORT_INTERP_FREE, EFFECT_PORT_INTERP_CAR,
    /* 24 */ EFFECT_PORT_INTERP_FREE, EFFECT_PORT_INTERP_NONE, EFFECT_PORT_INTERP_FREE, EFFECT_PORT_INTERP_FREE,
    /* 28 */ EFFECT_PORT_INTERP_CAR, EFFECT_PORT_INTERP_FREE, EFFECT_PORT_INTERP_CAR, EFFECT_PORT_INTERP_FREE,
    /* 32 */ EFFECT_PORT_INTERP_CAR, EFFECT_PORT_INTERP_FREE, EFFECT_PORT_INTERP_FREE, EFFECT_PORT_INTERP_FREE,
    /* 36 */ EFFECT_PORT_INTERP_FREE, EFFECT_PORT_INTERP_CAR, EFFECT_PORT_INTERP_CAR, EFFECT_PORT_INTERP_CAR,
};

/* port: (above) tags the draws of `effect` that follow; TRUE when a tag was set (end it with GXPortInterpObjectEnd).
 * Only reads the effect and its machine. Kind 37 (the UFO) rides on its machine only while it hovers
 * (Car.respawn_timer, effect_ufo_update), else it stays where it is. Nothing (FALSE) while interpolation is off
 * (fixed 60: GXPortInterpActive). */
static BOOL effect_port_interp_begin(const Effect* effect) {
    Mtx world;
    Mtx prev;
    Car* car;
    u8 how;
    f32 dx;
    f32 dy;
    f32 dz;
    f32 move2;
    f32 speed2;

    if (!GXPortInterpActive()) {
        return FALSE;
    }
    if (effect->kind < 0 || effect->kind >= (s16)(sizeof(s_effect_port_interp_kinds))) {
        return FALSE;
    }
    how = s_effect_port_interp_kinds[effect->kind];
    if (effect->kind == EFFECT_KIND_UFO && ((const Car*)effect->owner_or_work)->respawn_timer == 0) {
        how = EFFECT_PORT_INTERP_FREE;
    }
    if (how == EFFECT_PORT_INTERP_CAR) {
        if (effect->car_index < 0 || effect->car_index >= (s16)car_get_num()) {
            return FALSE;
        }
        car = car_get(effect->car_index);
        if (car == NULL) {
            return FALSE;
        }
        GXPortInterpObjectEx(0x10000u + (u32)effect->car_index, NULL, car->body_mtx, NULL, 0);
        return TRUE;
    }
    if (how == EFFECT_PORT_INTERP_FREE) {
        memset(world, 0, sizeof(world));
        world[0][0] = world[1][1] = world[2][2] = 1.0f;
        world[0][3] = effect->pos.x;
        world[1][3] = effect->pos.y;
        world[2][3] = effect->pos.z;
        /* the jump test: prev_pos is where it was drawn before when it moved by about its velocity (it is not set or
         * means something else for an effect that was not updated in its first frame): at most about twice its speed
         * or 1 (squared lengths: move^2 < 4 speed^2 + 1) */
        dx = effect->pos.x - effect->prev_pos.x;
        dy = effect->pos.y - effect->prev_pos.y;
        dz = effect->pos.z - effect->prev_pos.z;
        move2 = dx * dx + dy * dy + dz * dz;
        speed2 = effect->vel.x * effect->vel.x + effect->vel.y * effect->vel.y + effect->vel.z * effect->vel.z;
        if (move2 < 4.0f * speed2 + 1.0f) {
            memcpy(prev, world, sizeof(prev));
            prev[0][3] = effect->prev_pos.x;
            prev[1][3] = effect->prev_pos.y;
            prev[2][3] = effect->prev_pos.z;
            GXPortInterpObjectEx(0x30000u + (u16)effect->serial, NULL, world, prev, GX_PORT_INTERP_PREV);
        } else {
            GXPortInterpObjectEx(0x30000u + (u16)effect->serial, NULL, world, NULL, 0);
        }
        return TRUE;
    }
    return FALSE;
}

/* Draws the effects of the current screen (Effect.screen_mask; every effect when the camera has no
 * screen number 1..4). With the camera flag 0x80000000 effects with EFFECT_FLAG_FREE_ON_CAMERA are
 * freed instead, EFFECT_FLAG_KEEP_PREV_POS effects first copy pos to prev_pos, and kind 28 runs
 * main_rel 0x63518 before its draw function. Keeps the longest time it took. */
/* @orig main_rel 0x00058994 */
void effect_draw(void) {
    Effect* effect;
    s32 i;
    u8 screen;
    u16 screen_bit;
    u32 usec;
    BOOL port_tagged; /* port: frame interpolation (effect_port_interp_begin) */

    perf_timer_start(EFFECT_PERF_TIMER);
    if (game_is_race_over_dup() != 0) {
        s_effect_rand_seed = 1;
    }
    ptclput_clear();
    avline_list_clear();
    screen = camera_get_view_num();
    if (screen >= 1 && screen <= 4) {
        screen_bit = (u16)(1 << (screen - 1));
    } else {
        screen_bit = 0xFFFF;
    }
    effect = s_effects;
    if (!(camera_get_current_flags() & 0x80000000u)) {
        for (i = EFFECT_NUM; i > 0; i--, effect++) {
            if (effect->active && (effect->screen_mask & screen_bit) && !(effect->flags & EFFECT_FLAG_DEAD)) {
                port_tagged = effect_port_interp_begin(effect); /* port: frame interpolation (above) */
                s_effect_draw_funcs[effect->kind](effect);
                if (port_tagged) {
                    GXPortInterpObjectEnd(); /* port: (above) */
                }
            }
        }
        effect = s_effects_b;
        for (i = EFFECT_B_NUM; i > 0; i--, effect++) {
            if (effect->active && (effect->screen_mask & screen_bit) && !(effect->flags & EFFECT_FLAG_DEAD)) {
                port_tagged = effect_port_interp_begin(effect); /* port: frame interpolation (above) */
                s_effect_draw_funcs[effect->kind](effect);
                if (port_tagged) {
                    GXPortInterpObjectEnd(); /* port: (above) */
                }
            }
        }
    } else {
        for (i = EFFECT_NUM; i > 0; i--, effect++) {
            if (effect->active && (effect->screen_mask & screen_bit) && !(effect->flags & EFFECT_FLAG_DEAD)) {
                if (effect->flags & EFFECT_FLAG_FREE_ON_CAMERA) {
                    s_effect_free_funcs[effect->kind](effect);
                    effect->active = EFFECT_FREE;
                } else {
                    if (effect->flags & EFFECT_FLAG_KEEP_PREV_POS) {
                        effect->prev_pos = effect->pos;
                    }
                    if (effect->kind == EFFECT_KIND_SPIN_ATK) {
                        effect_spin_atk_reset_blur(effect);
                    }
                    port_tagged = effect_port_interp_begin(effect); /* port: frame interpolation (above) */
                    s_effect_draw_funcs[effect->kind](effect);
                    if (port_tagged) {
                        GXPortInterpObjectEnd(); /* port: (above) */
                    }
                }
            }
        }
        effect = s_effects_b;
        for (i = EFFECT_B_NUM; i > 0; i--, effect++) {
            if (effect->active && (effect->screen_mask & screen_bit) && !(effect->flags & EFFECT_FLAG_DEAD)) {
                if (effect->flags & EFFECT_FLAG_FREE_ON_CAMERA) {
                    s_effect_free_funcs[effect->kind](effect);
                    effect->active = EFFECT_FREE;
                } else {
                    if (effect->flags & EFFECT_FLAG_KEEP_PREV_POS) {
                        effect->prev_pos = effect->pos;
                    }
                    if (effect->kind == EFFECT_KIND_SPIN_ATK) {
                        effect_spin_atk_reset_blur(effect);
                    }
                    port_tagged = effect_port_interp_begin(effect); /* port: frame interpolation (above) */
                    s_effect_draw_funcs[effect->kind](effect);
                    if (port_tagged) {
                        GXPortInterpObjectEnd(); /* port: (above) */
                    }
                }
            }
        }
    }
    usec = perf_timer_get_usec(EFFECT_PERF_TIMER);
    if (usec > s_draw_usec_max) {
        s_draw_usec_max = usec;
    }
}

/* First drawing pass of the kind-25 effects (effect_hboard_plane_draw_mask for each one shown on some screen). */
/* @orig main_rel 0x00058C6C */
void effect_hboard_plane_pre_draw(void) {
    Effect* effect;
    s32 i;
    BOOL port_tagged; /* port: frame interpolation (effect_port_interp_begin) */

    effect = s_effects;
    for (i = EFFECT_NUM; i > 0; i--, effect++) {
        if (effect->kind == EFFECT_KIND_HBOARD_PLANE && effect->active && effect->screen_mask != 0 &&
            !(effect->flags & EFFECT_FLAG_DEAD)) {
            port_tagged = effect_port_interp_begin(effect); /* port: frame interpolation (above) */
            effect_hboard_plane_draw_mask(effect);
            if (port_tagged) {
                GXPortInterpObjectEnd(); /* port: (above) */
            }
        }
    }
    effect = s_effects_b;
    for (i = EFFECT_B_NUM; i > 0; i--, effect++) {
        if (effect->kind == EFFECT_KIND_HBOARD_PLANE && effect->active && effect->screen_mask != 0 &&
            !(effect->flags & EFFECT_FLAG_DEAD)) {
            port_tagged = effect_port_interp_begin(effect); /* port: frame interpolation (above) */
            effect_hboard_plane_draw_mask(effect);
            if (port_tagged) {
                GXPortInterpObjectEnd(); /* port: (above) */
            }
        }
    }
}

/* Second drawing pass of the kind-25 effects (effect_hboard_plane_draw_warp for each one shown on some screen),
 * timed like effect_draw. */
/* @orig main_rel 0x00058D38 */
void effect_hboard_plane_draw(void) {
    Effect* effect;
    s32 i;
    u32 usec;
    BOOL port_tagged; /* port: frame interpolation (effect_port_interp_begin) */

    if (s_effects != NULL) {
        perf_timer_start(EFFECT_PERF_TIMER);
        effect = s_effects;
        for (i = EFFECT_NUM; i > 0; i--, effect++) {
            if (effect->kind == EFFECT_KIND_HBOARD_PLANE && effect->active && effect->screen_mask != 0 &&
                !(effect->flags & EFFECT_FLAG_DEAD)) {
                port_tagged = effect_port_interp_begin(effect); /* port: frame interpolation (above) */
                effect_hboard_plane_draw_warp(effect);
                if (port_tagged) {
                    GXPortInterpObjectEnd(); /* port: (above) */
                }
            }
        }
        effect = s_effects_b;
        for (i = EFFECT_B_NUM; i > 0; i--, effect++) {
            if (effect->kind == EFFECT_KIND_HBOARD_PLANE && effect->active && effect->screen_mask != 0 &&
                !(effect->flags & EFFECT_FLAG_DEAD)) {
                port_tagged = effect_port_interp_begin(effect); /* port: frame interpolation (above) */
                effect_hboard_plane_draw_warp(effect);
                if (port_tagged) {
                    GXPortInterpObjectEnd(); /* port: (above) */
                }
            }
        }
        usec = perf_timer_get_usec(EFFECT_PERF_TIMER);
        if (usec > s_hboard_plane_draw_usec_max) {
            s_hboard_plane_draw_usec_max = usec;
        }
    }
}

/* Spawns a copy of `tmpl` in the first pool (unless the race has effects switched off, race flag
 * 0x01000000). Returns its serial number, -1 when it was not spawned. */
/* @orig main_rel 0x00058E3C */
s16 effect_spawn(const Effect* tmpl) {
    s32 index;

    if (game_is_card_race() != 0) {
        return -1;
    }
    index = effect_take_free(s_effects, EFFECT_NUM);
    if (index < 0) {
        return -1;
    }
    return effect_start(s_effects, index, tmpl);
}

/* effect_spawn for the machine effects: also not with race flag 0x02000000. */
/* @orig main_rel 0x00058F50 */
s16 effect_spawn_car(const Effect* tmpl) {
    s32 index;

    if (game_effects_disabled() != 0) {
        return -1;
    }
    if (game_is_card_race() != 0) {
        return -1;
    }
    index = effect_take_free(s_effects, EFFECT_NUM);
    if (index < 0) {
        return -1;
    }
    return effect_start(s_effects, index, tmpl);
}

/* effect_spawn_car in the second pool. Only its first EFFECT_NUM records are searched (as in the
 * original). */
/* @orig main_rel 0x00059078 */
s16 effect_spawn_car_b(const Effect* tmpl) {
    s32 index;

    if (game_effects_disabled() != 0) {
        return -1;
    }
    if (game_is_card_race() != 0) {
        return -1;
    }
    index = effect_take_free(s_effects_b, EFFECT_NUM);
    if (index < 0) {
        return -1;
    }
    return effect_start(s_effects_b, index, tmpl);
}

/* Frees every effect of a kind at once (it is also marked EFFECT_FLAG_DEAD). */
/* @orig main_rel 0x000591A0 */
void effect_kill_kind(s32 kind) {
    Effect* effect;
    s32 i;

    effect = s_effects;
    for (i = EFFECT_NUM; i > 0; i--, effect++) {
        if (effect->active && effect->kind == kind) {
            s_effect_free_funcs[effect->kind](effect);
            effect->flags |= EFFECT_FLAG_DEAD;
            effect->active = EFFECT_FREE;
        }
    }
    effect = s_effects_b;
    for (i = EFFECT_B_NUM; i > 0; i--, effect++) {
        if (effect->active && effect->kind == kind) {
            s_effect_free_funcs[effect->kind](effect);
            effect->flags |= EFFECT_FLAG_DEAD;
            effect->active = EFFECT_FREE;
        }
    }
}

/* Ends the effects (they die at the next update and are not drawn any more), except the machine
 * effects: a kind-1 effect is cleared down to its identity (serial, active, kind, model_or_work, owner_or_work,
 * screen_mask, car_index; its slot becomes 0 as in the original) and kind 4 is left alone. */
/* @orig main_rel 0x00059290 */
void effect_reset(void) {
    Effect* effect;
    s32 i;
    Effect keep;

    effect = s_effects;
    for (i = EFFECT_NUM; i > 0; i--, effect++) {
        if (effect->active) {
            if (effect->kind == EFFECT_KIND_CAR) {
                mem_set_fast(&keep, 0, sizeof(Effect));
                keep.serial = effect->serial;
                keep.active = effect->active;
                keep.kind = effect->kind;
                keep.owner_or_work = effect->owner_or_work;
                keep.model_or_work = effect->model_or_work;
                keep.screen_mask = effect->screen_mask;
                keep.car_index = effect->car_index;
                mem_set_fast(effect, 0, sizeof(Effect));
                mem_copy_fast(effect, &keep, sizeof(Effect));
            } else if (effect->kind != EFFECT_KIND_CAR_HIT) {
                effect->active = EFFECT_DYING;
                effect->flags |= EFFECT_FLAG_DEAD;
            }
        }
    }
    effect = s_effects_b;
    for (i = EFFECT_B_NUM; i > 0; i--, effect++) {
        if (effect->active) {
            if (effect->kind == EFFECT_KIND_CAR) {
                mem_set_fast(&keep, 0, sizeof(Effect));
                keep.serial = effect->serial;
                keep.active = effect->active;
                keep.kind = effect->kind;
                keep.owner_or_work = effect->owner_or_work;
                keep.model_or_work = effect->model_or_work;
                keep.screen_mask = effect->screen_mask;
                keep.car_index = effect->car_index;
                mem_set_fast(effect, 0, sizeof(Effect));
                mem_copy_fast(effect, &keep, sizeof(Effect));
            } else if (effect->kind != EFFECT_KIND_CAR_HIT) {
                effect->active = EFFECT_DYING;
                effect->flags |= EFFECT_FLAG_DEAD;
            }
        }
    }
}

/* ---- kind 1 (the machine effects) and kind 4: functions of effect_car.c ------------------------- */

/* Kind 1 init: effect_car.c's effect_car_init. */
/* @orig main_rel 0x0005942C */
void effect_car_table_init(Effect* effect) { effect_car_init(effect); }

/* Kind 1 update: effect_car.c's effect_car_update. */
/* @orig main_rel 0x0005944C */
void effect_car_table_update(Effect* effect) { effect_car_update(effect); }

/* Kind 1 draw: effect_car.c's effect_car_draw (which draws nothing). */
/* @orig main_rel 0x0005946C */
void effect_car_table_draw(Effect* effect) { effect_car_draw(effect); }

/* Kind 1 free: effect_car.c's effect_car_free (frees the work block). */
/* @orig main_rel 0x0005948C */
void effect_car_table_free(Effect* effect) { effect_car_free(effect); }

/* Kind 4 init: effect_car.c's effect_car_hit_init. */
/* @orig main_rel 0x000594AC */
void effect_car_hit_table_init(Effect* effect) { effect_car_hit_init(effect); }

/* Kind 4 update: effect_car.c's effect_car_hit_update. */
/* @orig main_rel 0x000594CC */
void effect_car_hit_table_update(Effect* effect) { effect_car_hit_update(effect); }

/* Kind 4 draw: nothing (a kind-4 effect only spawns other effects). */
/* @orig main_rel 0x000594EC */
void effect_car_hit_table_draw(Effect* effect) { (void)effect; }

/* Kind 4 free: nothing. */
/* @orig main_rel 0x000594F0 */
void effect_car_hit_table_free(Effect* effect) { (void)effect; }

/* ---- kinds 40..67 (g_effect_default_funcs) and kind 0: nothing --------------------------------- */

/* Kinds 40..67 init: nothing. */
/* @orig main_rel 0x000594F4 */
void effect_default_init(Effect* effect) { (void)effect; }

/* Kinds 40..67 update: nothing. */
/* @orig main_rel 0x000594F8 */
void effect_default_update(Effect* effect) { (void)effect; }

/* Kinds 40..67 draw: nothing. */
/* @orig main_rel 0x000594FC */
void effect_default_draw(Effect* effect) { (void)effect; }

/* Kinds 40..67 free: nothing. */
/* @orig main_rel 0x00059500 */
void effect_default_free(Effect* effect) { (void)effect; }

/* Kind 0 init: nothing. */
/* @orig main_rel 0x00059504 */
void effect_none_init(Effect* effect) { (void)effect; }

/* Kind 0 update: nothing. */
/* @orig main_rel 0x00059508 */
void effect_none_update(Effect* effect) { (void)effect; }

/* Kind 0 draw: nothing. */
/* @orig main_rel 0x0005950C */
void effect_none_draw(Effect* effect) { (void)effect; }

/* Kind 0 free: nothing. */
/* @orig main_rel 0x00059510 */
void effect_none_free(Effect* effect) { (void)effect; }

/* ---- kind 2: streaks (quads stretched between the previous and the current position) ------------ */

/* Life 6..66 frames unless the template sets one; the drag starts at 0..0.05 and eases towards
 * 0.07 + machine speed / 20000. */
/* @orig main_rel 0x00059514 */
void effect_streak_init(Effect* effect) {
    f32 speed;

    if (effect->life == 0) {
        effect->life = (s32)(60.0f * (0.1f + effect_rand_unit()));
    }
    speed = car_get_speed(effect->car_index);
    effect->streak_drag = 0.05f * effect_rand_unit();
    effect->streak_drag_target = (f32)(0.07 + speed / 20000.0f);
}

/* Falls (gravity 0.03 per frame), loses streak_drag of its velocity, eases its drag and size, fades
 * out during its last 15 frames. */
/* @orig main_rel 0x0005962C */
void effect_streak_update(Effect* effect) {
    f32 keep;
    f32 fade;

    effect->prev_pos = effect->pos;
    effect->vel.y += -0.03f;
    keep = 1.0f - effect->streak_drag;
    effect->vel.x *= keep;
    effect->vel.y *= keep;
    effect->vel.z *= keep;
    effect->pos.x += effect->vel.x;
    effect->pos.y += effect->vel.y;
    effect->pos.z += effect->vel.z;
    effect->streak_drag += 0.05f * (effect->streak_drag_target - effect->streak_drag);
    effect->scale += 0.1f * (effect->scale_target - effect->scale);
    if (effect->life < 15.0) {
        fade = 1.0f - 1.0f / (f32)(effect->life + 1);
        effect->color_r *= fade;
        effect->color_g *= fade;
        effect->color_b *= fade;
    }
}

/* Queues the model quad (Effect.model_or_work) of the streak: in view space, from the previous position
 * (extended by half of the last movement) to the current one, lengthened by 0.1 * scale at both
 * ends; when it did not move on the screen it faces along its machine. Both ends must be in front of
 * the camera. */
/* @orig main_rel 0x00059770 */
void effect_streak_draw(Effect* effect) {
    GmaModel* model;
    f32 scale;
    f32 size;
    f32 ext;
    f32 len;
    f32 dx;
    f32 dy;
    f32 dz;
    s16 rot_y;
    s16 rot_x;
    Vec dir;
    Vec mid;
    Vec from;
    Vec to;
    PtclPutQuad quad;
    Mtx car_mtx;

    model = effect->model_or_work;
    car_get_orientation(effect->car_index, car_mtx);
    scale = effect->scale;
    /* The previous position through the previous view matrix (g_lc_work), the current one through the current
     * view matrix (matrix B). */
    mathutil_mtxA_from_mtx(effect_lc_work()->view);
    mathutil_mtxA_tf_point(&effect->prev_pos, &from);
    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_tf_point(&effect->pos, &to);
    /* Move the previous end back by half of the movement. */
    from.x = (f32)(1.5 * from.x - 0.5 * to.x);
    from.y = (f32)(1.5 * from.y - 0.5 * to.y);
    from.z = (f32)(1.5 * from.z - 0.5 * to.z);
    if (to.z < 0.0f && from.z < 0.0f) {
        dir.x = to.x - from.x;
        size = effect->scale;
        dir.y = to.y - from.y;
        /* If the streak did not move on screen, face it along the machine. */
        if (0.0f == dir.x && 0.0f == dir.y) {
            mathutil_mtxA_translate(&effect->pos);
            mathutil_mtxA_sq_from_mtx(car_mtx);
            mathutil_mtxA_rotate_x(0x4000);
        } else {
            /* Otherwise stretch the quad from the previous end to the current one, 0.1 * scale longer at both ends. */
            dir.z = 0.0f;
            mathutil_vec_normalize_len(&dir);
            ext = scale * 0.1f;
            from.x = from.x - dir.x * ext;
            to.x = to.x + dir.x * ext;
            from.y = from.y - dir.y * ext;
            to.y = to.y + dir.y * ext;
            dx = to.x - from.x;
            dy = to.y - from.y;
            dz = to.z - from.z;
            mid.x = 0.5f * (to.x + from.x);
            mid.y = 0.5f * (to.y + from.y);
            mid.z = 0.5f * (to.z + from.z);
            len = mathutil_sqrt(ppc_len2(dx, dy, dz));
            mathutil_ray_to_euler_xy(&to, &from, &rot_x, &rot_y);
            mathutil_mtxA_from_translate(&mid);
            mathutil_mtxA_rotate_y(rot_y);
            mathutil_mtxA_rotate_x(rot_x);
            mathutil_mtxA_scale_xyz(1.0f, 1.0f, len / scale);
            mathutil_mtxA_rotate_x(0x4000);
            mathutil_mtxA_rigid_inv_tf_tl(&dir);
            mathutil_mtxA_rotate_y(mathutil_atan2(dir.x, dir.z));
        }
        memset(&quad, 0, sizeof(quad));
        mathutil_mtxA_to_mtx(quad.mtx);
        quad.size = 8.0f * size;
        if (effect->flags & EFFECT_FLAG_STREAK_HALF) {
            quad.size = quad.size * 0.5f;
        }
        quad.color.r = (u8)(s32)(255.0f * effect->color_r);
        quad.color.g = (u8)(s32)(255.0f * effect->color_g);
        quad.color.a = 0xFF;
        quad.color.b = (u8)(s32)(255.0f * effect->color_b);
        ptclput_put_quad(&quad, model);
    }
}

/* Kind 2 free: nothing. */
/* @orig main_rel 0x00059A70 */
void effect_streak_free(Effect* effect) { (void)effect; }

/* ---- kind 3: glows (efcmdl model EFFECT_GLOW_MODEL) --------------------------------------------- */

/* Shown on every screen; life 6..36 frames. */
/* @orig main_rel 0x00059A74 */
void effect_glow_init(Effect* effect) {
    effect->screen_mask = 0xFFFF;
    effect->life = (s32)(60.0f * (0.1f + 0.5f * effect_rand_unit()));
}

/* The size eases towards scale_target, then shrinks to nothing during the last 15 frames. */
/* @orig main_rel 0x00059B00 */
void effect_glow_update(Effect* effect) {
    if (effect->life < 15.0f) {
        effect->scale = effect->scale * (1.0f - 1.0f / (f32)(effect->life + 1));
    } else {
        effect->scale = effect->scale + 0.2f * (effect->scale_target - effect->scale);
    }
}

/* Draws the glow model at the effect (rotated by rot_y, rot_x; `scale` across), moved 0.1 towards
 * the camera, without depth updates. */
/* @orig main_rel 0x00059B90 */
void effect_glow_draw(Effect* effect) {
    GmaModel* model;
    Vec tl;
    Mtx mtx;
    f32 len;

    model = g_efcmdl_gma->models[EFFECT_GLOW_MODEL].model;
    mathutil_mtxA_from_mtxB_translate(&effect->pos);
    mathutil_mtxA_rotate_y(effect->rot_y);
    mathutil_mtxA_rotate_x(effect->rot_x);
    mathutil_mtxA_scale_s(effect->scale / model->radius);
    if (view_frustum_test_sphere_display(&model->center, effect->scale)) {
        tl.x = mathutil_scratch()->mtxa[0][3];
        tl.y = mathutil_scratch()->mtxa[1][3];
        tl.z = mathutil_scratch()->mtxa[2][3];
        mathutil_mtxA_to_mtx(mtx);
        len = mathutil_sqrt(ppc_len2(tl.x, tl.y, tl.z));
        mathutil_mtxA_from_scale_s((len - 0.1f) / len);
        mathutil_mtxA_mult_right(mtx);
        objput_set_z_mode(1, GX_LEQUAL, 0);
        gxutil_load_pos_nrm_mtx(g_mtxa, 0);
        objput_draw_model(model);
        objput_set_z_mode(1, GX_LEQUAL, 1);
    }
}

/* Kind 3 free: nothing. */
/* @orig main_rel 0x00059CC4 */
void effect_glow_free(Effect* effect) { (void)effect; }

/* ---- kind 5: arcs (a jagged line from the machine car_index to the effect) --------------------- */

/* Life 4..19 frames unless the template sets one. */
/* @orig main_rel 0x00059CC8 */
void effect_arc_init(Effect* effect) {
    if (effect->life == 0) {
        effect->life = (s32)(60.0f * (0.08f + 0.25f * effect_rand_unit()));
    }
}

/* Moves the effect and arc_ctrl (both slowing down), sets the brightness from the remaining life:
 * dimmer from 20 units away from the machine, gone beyond 40. */
/* @orig main_rel 0x00059D54 */
void effect_arc_update(Effect* effect) {
    Vec car_pos;
    f32 dx;
    f32 dy;
    f32 dz;
    f32 dist;

    effect->vel.x *= 0.98f;
    effect->vel.y *= 0.98f;
    effect->vel.z *= 0.98f;
    effect->pos.x += effect->vel.x;
    effect->pos.y += effect->vel.y;
    effect->pos.z += effect->vel.z;
    effect->arc_ctrl_vel.x *= 0.99f;
    effect->arc_ctrl_vel.y *= 0.99f;
    effect->arc_ctrl_vel.z *= 0.99f;
    effect->arc_ctrl.x += effect->arc_ctrl_vel.x;
    effect->arc_ctrl.y += effect->arc_ctrl_vel.y;
    effect->arc_ctrl.z += effect->arc_ctrl_vel.z;
    effect->arc_brightness = 0.5f * (f32)effect->life;
    car_get_pos(effect->car_index, &car_pos);
    dx = car_pos.x - effect->pos.x;
    dy = car_pos.y - effect->pos.y;
    dz = car_pos.z - effect->pos.z;
    dist = mathutil_sqrt(ppc_len2(dx, dy, dz));
    if (dist > 40.0f) {
        effect->active = EFFECT_DYING;
    } else if (dist > 20.0f) {
        effect->arc_brightness = effect->arc_brightness * (0.05f * (dist - 20.0f));
    }
}

/* Queues the arc as a line strip of 12 vertices (avline_list_add): a curve from 1.5 units off the
 * machine (leaving towards arc_ctrl) to the effect (arriving along arc_end_dir), sampled at times
 * 0.5..0.83 with the midpoints between the samples, all jittered randomly; then a glow point
 * (ptclput_put_point) at both ends (EFFECT_FLAG_ARC_SPEED_GLOW: only at the effect, larger with the
 * machine's speed). Not drawn when the arc is outside the view; while the machine's model state
 * (SelMachineModel.model_slot) is 5 or more, only when a camera follows the machine (Car.camera_index) and
 * camera.c main_rel 0x6EC0 / 0x725C accept that camera. */
/* @orig main_rel 0x00059EE4 */
void effect_arc_draw(Effect* effect) {
    EffectLcWork* lc;
    SelMachineModel* machine_model;
    Car* car;
    AvLineVertex* vtx;
    f32 dist;
    f32 cull_radius;
    f32 k;
    f32 brightness;
    f32 slope;
    f32 t;
    f32 glow_radius;
    f32 glow;
    f32 tan_half_fovy;
    f32 radius;
    f32 grow;
    f32 speed_part;
    s32 n;
    s32 i;
    s32 width;
    GXColor color;
    f32 glow_radii[2];
    Vec p;
    Vec prev;
    Vec center;
    Vec delta;
    Vec car_pos;
    PtclPutPoint point;
    Vec ends[2]; /* [0]: the effect, [1]: the machine end */
    /* avline_list_add always reads AVLINE_STRIP_VTX_MAX vertices; 12 are used */
    AvLineVertex vtxs[AVLINE_STRIP_VTX_MAX];

    machine_model = car_model_get((s8)effect->car_index);
    if (machine_model->model_slot >= 5) {
        car = car_get(effect->car_index);
        if (car->camera_index == -1) {
            return;
        }
        if (camera_is_chase_view((u8)car->camera_index) == 0) {
            return;
        }
        if (camera_get_zoom((u8)car->camera_index) != 0) {
            return;
        }
    }

    /* the view test: the sphere around the middle of the arc (less 1.5 at the machine end) */
    car_get_pos(effect->car_index, &car_pos);
    ends[1] = car_pos;
    ends[0] = effect->pos;
    delta.x = ends[1].x - ends[0].x;
    delta.y = ends[1].y - ends[0].y;
    delta.z = ends[1].z - ends[0].z;
    dist = mathutil_sqrt(ppc_len2(delta.x, delta.y, delta.z));
    center = delta;
    cull_radius = dist;
    if (dist > 1.5f) {
        k = (dist - 1.5f) / dist;
        cull_radius = cull_radius - 1.5f;
        center.x = center.x * k;
        center.y = center.y * k;
        center.z = center.z * k;
    }
    cull_radius = cull_radius * 0.5f;
    center.x = ppc_fmadds(center.x, 0.5f, ends[0].x);
    center.y = ppc_fmadds(center.y, 0.5f, ends[0].y);
    center.z = ppc_fmadds(center.z, 0.5f, ends[0].z);
    mathutil_mtxA_from_mtxB();
    if (view_frustum_test_sphere(&center, cull_radius) == 0) {
        return;
    }

    /* the machine end: 1.5 units from the machine towards the effect */
    lc = effect_lc_work();
    k = 1.5f / dist;
    lc->tmp.x = delta.x * k;
    lc->tmp.y = delta.y * k;
    lc->tmp.z = delta.z * k;
    ends[1].x = ends[1].x - lc->tmp.x;
    ends[1].y = ends[1].y - lc->tmp.y;
    ends[1].z = ends[1].z - lc->tmp.z;

    /* line colour */
    brightness = effect->arc_brightness * (0.45f * effect->arc_brightness);
    if (brightness > 1.0f) {
        brightness = 255.0f;
    } else {
        brightness = brightness * 255.0f;
    }
    lc->tmp.x = effect->color_r * brightness;
    lc->tmp.y = effect->color_g * brightness;
    lc->tmp.z = effect->color_b * brightness;
    color.r = effect_quantize_u8(lc->tmp.x);
    color.g = effect_quantize_u8(lc->tmp.y);
    color.b = effect_quantize_u8(lc->tmp.z);
    color.a = 0xFF;

    /* the curve: leaves the machine towards arc_ctrl, arrives along arc_end_dir */
    lc->tmp.x = effect->arc_ctrl.x - car_pos.x;
    lc->tmp.y = effect->arc_ctrl.y - car_pos.y;
    lc->tmp.z = effect->arc_ctrl.z - car_pos.z;
    slope = -2.0f * effect->arc_brightness;
    mathutil_vec_set_len(&lc->tmp, &lc->tmp, 1.0f + effect->arc_brightness);
    s_arc_curve_x[0].value = ends[1].x;
    s_arc_curve_x[0].tangent_in = lc->tmp.x;
    s_arc_curve_x[0].tangent_out = lc->tmp.x;
    s_arc_curve_x[1].value = ends[0].x;
    s_arc_curve_x[1].tangent_in = effect->arc_end_dir.x * slope;
    s_arc_curve_x[1].tangent_out = effect->arc_end_dir.x * slope;
    s_arc_curve_y[0].value = ends[1].y;
    s_arc_curve_y[0].tangent_in = lc->tmp.y;
    s_arc_curve_y[0].tangent_out = lc->tmp.y;
    s_arc_curve_y[1].value = ends[0].y;
    s_arc_curve_y[1].tangent_in = effect->arc_end_dir.y * slope;
    s_arc_curve_y[1].tangent_out = effect->arc_end_dir.y * slope;
    s_arc_curve_z[0].value = ends[1].z;
    s_arc_curve_z[0].tangent_in = lc->tmp.z;
    s_arc_curve_z[0].tangent_out = lc->tmp.z;
    s_arc_curve_z[1].value = ends[0].z;
    s_arc_curve_z[1].tangent_in = effect->arc_end_dir.z * slope;
    s_arc_curve_z[1].tangent_out = effect->arc_end_dir.z * slope;

    /* the line strip */
    vtxs[0].pos = ends[1];
    vtxs[0].color = color;
    prev = ends[1];
    vtx = &vtxs[1];
    for (n = 5; n > 0; n--) {
        t = 1.0f - (f32)(n + 1) * (1.0f / 12.0f);
        p.x = anim_curve_eval(2, s_arc_curve_x, t);
        p.y = anim_curve_eval(2, s_arc_curve_y, t);
        p.z = anim_curve_eval(2, s_arc_curve_z, t);
        vtx[1].pos.x = p.x + 0.25f * (effect_rand_unit() - 0.5f);
        vtx[1].pos.y = p.y + 0.25f * (effect_rand_unit() - 0.5f);
        vtx[1].pos.z = p.z + 0.25f * (effect_rand_unit() - 0.5f);
        vtx[1].color = color;
        lc->tmp.x = p.x + prev.x;
        lc->tmp.y = p.y + prev.y;
        lc->tmp.z = p.z + prev.z;
        lc->tmp.x = lc->tmp.x * 0.5f;
        lc->tmp.y = lc->tmp.y * 0.5f;
        lc->tmp.z = lc->tmp.z * 0.5f;
        prev = p;
        vtx[0].pos.x = lc->tmp.x + 0.15f * (effect_rand_unit() - 0.5f);
        vtx[0].pos.y = lc->tmp.y + 0.15f * (effect_rand_unit() - 0.5f);
        vtx[0].pos.z = lc->tmp.z + 0.15f * (effect_rand_unit() - 0.5f);
        vtx[0].color = color;
        vtx += 2;
    }
    vtx->pos = ends[0];
    vtx->color = color;
    width = effect->life * 2 + 5;
    if (width > effect->arc_width_max) {
        width = effect->arc_width_max;
    }
    avline_list_add((u16)width, 12, vtxs);

    /* the glow points at both ends: larger the farther they are from the camera (factor 0.2..1.5) */
    glow_radius = 0.25f * effect->arc_brightness;
    glow = 255.0f * ((0.125f + 0.5f * glow_radius) * (1.0f + effect_rand_unit()));
    point.flags = 0;
    lc->tmp.x = effect->color_r * glow;
    lc->tmp.y = effect->color_g * glow;
    lc->tmp.z = effect->color_b * glow;
    point.color.r = effect_quantize_u8(lc->tmp.x);
    point.color.g = effect_quantize_u8(lc->tmp.y);
    point.color.b = effect_quantize_u8(lc->tmp.z);
    point.color.a = 0xFF;
    tan_half_fovy = prog_get_tan_half_fovy();
    mathutil_mtxA_tf_point(&ends[0], &lc->tmp);
    k = -0.4f * lc->tmp.z * tan_half_fovy;
    if (k < 0.2f) {
        k = 0.2f;
    } else if (k > 1.5f) {
        k = 1.5f;
    }
    glow_radii[0] = glow_radius * k;
    mathutil_mtxA_tf_point(&ends[1], &lc->tmp);
    k = -0.3f * lc->tmp.z * tan_half_fovy;
    if (k < 0.2f) {
        k = 0.2f;
    } else if (k > 1.5f) {
        k = 1.5f;
    }
    glow_radii[1] = glow_radius * k;
    for (i = 0; i <= 1; i++) {
        if (i == 1 && (effect->flags & EFFECT_FLAG_ARC_SPEED_GLOW)) {
            return;
        }
        if (view_frustum_test_sphere(&ends[i], glow_radii[i])) {
            if (effect->flags & EFFECT_FLAG_ARC_SPEED_GLOW) {
                speed_part = car_get_speed(effect->car_index) / 250.0f;
                grow = speed_part + (i == 0 ? 0.2f : 0.5f);
                if (grow < 1.0f) {
                    grow = 1.0f;
                } else if (grow > 2.0f) {
                    grow = 2.0f;
                }
                radius = (f32)(grow * glow_radii[i] * (0.6 + 0.4 * effect_rand_unit()));
            } else {
                radius = glow_radii[i];
            }
            point.pos = ends[i];
            point.radius = radius;
            point.angle = 0;
            ptclput_put_point(&point);
        }
    }
}

/* Kind 5 free: nothing. */
/* @orig main_rel 0x0005A8CC */
void effect_arc_free(Effect* effect) { (void)effect; }

/* ---- kind 6: a point on a machine that leaves a kind-9 puff every frame ------------------------- */

/* Lives two frames (whoever spawns it keeps spawning it). */
/* @orig main_rel 0x0005A8D0 */
void effect_rocket_start_e3scn_init(Effect* effect) { effect->life = 2; }

/* Moves the effect to its point on the machine (car_local_pos) and spawns a kind-9 puff (efcmdl model
 * EFFECT_RSTART_E3SCN_RING_MODEL) at the same point: it starts where this effect was and moves by this frame's
 * movement, turned along the machine's forward axis, size 0.3 growing by 0.3..0.5 per frame, in this
 * effect's colour. */
/* @orig main_rel 0x0005A8DC */
void effect_rocket_start_e3scn_update(Effect* effect) {
    Vec old_pos;
    Vec new_pos;
    Vec dir;
    Vec delta;
    Effect tmpl;

    old_pos = effect->pos;
    car_get_transform(effect->car_index, g_mtxa);
    mathutil_mtxA_tf_point(&effect->car_local_pos, &new_pos);
    mathutil_mtxA_tf_vec_xyz(&dir, 0.0f, 0.0f, 1.0f);
    effect->pos = new_pos;
    delta.x = new_pos.x - old_pos.x;
    delta.y = new_pos.y - old_pos.y;
    delta.z = new_pos.z - old_pos.z;
    memset(&tmpl, 0, sizeof(tmpl));
    tmpl.car_index = effect->car_index;
    tmpl.kind = EFFECT_KIND_RSTART_E3SCN_RING;
    tmpl.screen_mask = 0xFFFF;
    tmpl.model_or_work = g_efcmdl_gma->models[EFFECT_RSTART_E3SCN_RING_MODEL].model;
    tmpl.pos.x = new_pos.x - delta.x;
    tmpl.pos.y = new_pos.y - delta.y;
    tmpl.pos.z = new_pos.z - delta.z;
    tmpl.vel = delta;
    tmpl.car_local_pos = effect->car_local_pos;
    mathutil_vec_to_euler_xy(&dir, &tmpl.rot_x, &tmpl.rot_y);
    tmpl.scale = 0.3f;
    tmpl.scale_target = 0.3f + 0.2f * effect_rand_unit();
    tmpl.color_r = effect->color_r;
    tmpl.color_g = effect->color_g;
    tmpl.color_b = effect->color_b;
    effect_spawn(&tmpl);
}

/* Kind 6 draw: nothing (the effect only leaves kind-9 puffs). */
/* @orig main_rel 0x0005ABC4 */
void effect_rocket_start_e3scn_draw(Effect* effect) { (void)effect; }

/* Kind 6 free: nothing. */
/* @orig main_rel 0x0005ABC8 */
void effect_rocket_start_e3scn_free(Effect* effect) { (void)effect; }

/* ---- kind 7: a falling model that leaves a kind-8 puff every frame ------------------------------ */

/* Life 15..30 frames. */
/* @orig main_rel 0x0005ABCC */
void effect_rstart_e3scn_ptcl_init(Effect* effect) {
    effect->life = (s32)(60.0f * (0.25f + 0.25f * effect_rand_unit()));
}

/* Falls (gravity 0.004 per frame, 0.98 of the velocity kept), spawns a kind-8 puff (efcmdl model
 * EFFECT_RSTART_E3SCN_PTCLFRAG_MODEL) at its position with half its velocity, a quarter of its size and a random part
 * (up to 1/60) of its scale_target, in its colour; shrinks to nothing during its last 15 frames. */
/* @orig main_rel 0x0005AC48 */
void effect_rstart_e3scn_ptcl_update(Effect* effect) {
    Effect tmpl;

    effect->vel.y += -0.004f;
    effect->vel.x *= 0.98f;
    effect->vel.y *= 0.98f;
    effect->vel.z *= 0.98f;
    effect->pos.x += effect->vel.x;
    effect->pos.y += effect->vel.y;
    effect->pos.z += effect->vel.z;
    memset(&tmpl, 0, sizeof(tmpl));
    tmpl.car_index = effect->car_index;
    tmpl.kind = EFFECT_KIND_RSTART_E3SCN_PTCLFRAG;
    tmpl.screen_mask = 0xFFFF;
    tmpl.model_or_work = g_efcmdl_gma->models[EFFECT_RSTART_E3SCN_PTCLFRAG_MODEL].model;
    tmpl.pos = effect->pos;
    tmpl.vel.x = 0.5f * effect->vel.x;
    tmpl.vel.y = 0.5f * effect->vel.y;
    tmpl.vel.z = 0.5f * effect->vel.z;
    tmpl.scale = 0.25f * effect->scale;
    tmpl.scale_target = effect->scale_target * ((1.0f / 60.0f) * effect_rand_unit());
    tmpl.color_r = effect->color_r;
    tmpl.color_g = effect->color_g;
    tmpl.color_b = effect->color_b;
    effect_spawn(&tmpl);
    if (effect->life < 15.0f) {
        effect->scale = effect->scale * (1.0f - 1.0f / (f32)(effect->life + 1));
    }
}

/* Draws its model (model_or_work, `scale` across) in its colour, moved `scale` towards the camera when it is
 * far enough, without depth updates. */
/* @orig main_rel 0x0005AF28 */
void effect_rstart_e3scn_ptcl_draw(Effect* effect) {
    GmaModel* model;
    f32 len;
    Vec tl;
    Mtx mtx;

    model = effect->model_or_work;
    mathutil_mtxA_from_mtxB_translate(&effect->pos);
    mathutil_mtxA_sq_from_identity();
    mathutil_mtxA_scale_s(effect->scale / model->radius);
    if (view_frustum_test_sphere_display(&model->center, effect->scale)) {
        tl.x = mathutil_scratch()->mtxa[0][3];
        tl.y = mathutil_scratch()->mtxa[1][3];
        tl.z = mathutil_scratch()->mtxa[2][3];
        len = mathutil_sqrt(ppc_len2(tl.x, tl.y, tl.z));
        if (len > 0.1f + effect->scale) {
            mathutil_mtxA_to_mtx(mtx);
            mathutil_mtxA_from_scale_s((len - effect->scale) / len);
            mathutil_mtxA_mult_right(mtx);
        }
        objput_set_color_mul(effect->color_r, effect->color_g, effect->color_b, 1.0f);
        objput_set_z_mode(1, GX_LEQUAL, 0);
        objput_queue_model(model);
        objput_set_color_mul(1.0f, 1.0f, 1.0f, 1.0f);
        objput_set_z_mode(1, GX_LEQUAL, 1);
    }
}

/* Kind 7 free: nothing. */
/* @orig main_rel 0x0005B074 */
void effect_rstart_e3scn_ptcl_free(Effect* effect) { (void)effect; }

/* ---- kind 8: a spinning puff that greys out (spawned by kind 7) --------------------------------- */

/* Life 7..13 frames, a random roll and spin, alpha 0.5. */
/* @orig main_rel 0x0005B078 */
void effect_rstart_e3scn_ptclfrag_init(Effect* effect) {
    effect->life = (s32)(60.0f * (0.125f + 0.1f * effect_rand_unit()));
    effect->rot_z = (s16)(s32)(65536.0f * (effect_rand_unit() - 0.5f));
    effect->rot_vel_z = (s16)(s32)(4096.0f * (effect_rand_unit() - 0.5f));
    effect->alpha = 0.5f;
}

/* Slows down (0.96 of the velocity kept), spins (the spin decays by 0.99), turns grey (0.4) and fades
 * in; during its last 15 frames it fades out and scale_target shrinks. */
/* @orig main_rel 0x0005B188 */
void effect_rstart_e3scn_ptclfrag_update(Effect* effect) {
    effect->vel.x *= 0.96f;
    effect->vel.y *= 0.96f;
    effect->vel.z *= 0.96f;
    effect->pos.x += effect->vel.x;
    effect->pos.y += effect->vel.y;
    effect->pos.z += effect->vel.z;
    effect->rot_vel_z = (s16)(s32)(0.99f * (f32)effect->rot_vel_z);
    effect->rot_z = (s16)(effect->rot_z + effect->rot_vel_z);
    effect->color_r = effect->color_r + 0.05f * (0.4f - effect->color_r);
    effect->color_g = effect->color_g + 0.0505f * (0.4f - effect->color_g);
    effect->color_b = effect->color_b + 0.051f * (0.4f - effect->color_b);
    if (effect->life < 15.0f) {
        effect->alpha = effect->alpha * (1.0f - 1.0f / (f32)(effect->life + 1));
        effect->scale_target = effect->scale_target * 0.95f;
    } else {
        effect->alpha = effect->alpha + 0.2f * (1.0f - effect->alpha);
    }
}

/* Draws its model (model_or_work, `scale` across, rolled by rot_z) in its colour and alpha, without depth
 * updates. */
/* @orig main_rel 0x0005B30C */
void effect_rstart_e3scn_ptclfrag_draw(Effect* effect) {
    GmaModel* model;

    model = effect->model_or_work;
    mathutil_mtxA_from_mtxB_translate(&effect->pos);
    mathutil_mtxA_sq_from_identity();
    mathutil_mtxA_scale_s(effect->scale / model->radius);
    if (view_frustum_test_sphere_display(&model->center, effect->scale)) {
        mathutil_mtxA_rotate_z(effect->rot_z);
        objput_set_color_mul(effect->color_r, effect->color_g, effect->color_b, effect->alpha);
        objput_set_z_mode(1, GX_LEQUAL, 0);
        objput_queue_model(model);
        objput_set_color_mul(1.0f, 1.0f, 1.0f, 1.0f);
        objput_set_z_mode(1, GX_LEQUAL, 1);
    }
}

/* Kind 8 free: nothing to free. */
/* @orig main_rel 0x0005B3CC */
void effect_rstart_e3scn_ptclfrag_free(Effect* effect) { (void)effect; }

/* ---- kind 9: a puff riding on a machine (spawned by kind 6) ------------------------------------- */

/* Life 7..13 frames. */
/* @orig main_rel 0x0005B3D0 */
void effect_rstart_e3scn_ring_init(Effect* effect) {
    effect->life = (s32)(60.0f * (0.125f + 0.1f * effect_rand_unit()));
}

/* Stays on its point of the machine, rolls randomly, grows by scale_target (which decays by 0.95);
 * fades out during its last 15 frames (green and blue faster). */
/* @orig main_rel 0x0005B450 */
void effect_rstart_e3scn_ring_update(Effect* effect) {
    f32 fade;

    car_get_transform(effect->car_index, g_mtxa);
    mathutil_mtxA_tf_point(&effect->car_local_pos, &effect->pos);
    effect->rot_z = (s16)(effect->rot_z + effect_rand());
    effect->scale_target = effect->scale_target * 0.95f;
    effect->scale = effect->scale + effect->scale_target;
    if (effect->life < 15.0f) {
        fade = 1.0f - 1.0f / (f32)(effect->life + 1);
        effect->color_r = effect->color_r * fade;
        effect->color_g = effect->color_g * (0.99f * fade);
        effect->color_b = effect->color_b * (0.95f * fade);
    }
}

/* Draws efcmdl model EFFECT_RSTART_E3SCN_PTCLFRAG_MODEL (`scale` across; 0.9 of it on every other frame) in its colour
 * with alpha 0.2, moved 2 * scale towards the camera when it is far enough, without depth updates. The
 * view test uses the effect's own model (model_or_work). */
/* @orig main_rel 0x0005B578 */
void effect_rstart_e3scn_ring_draw(Effect* effect) {
    GmaModel* model;
    f32 flicker;
    f32 len;
    Vec tl;
    Mtx mtx;

    model = effect->model_or_work;
    if ((g_frame_counter + effect->slot) & 1) {
        flicker = 1.0f;
    } else {
        flicker = 0.9f;
    }
    mathutil_mtxA_from_mtxB_translate(&effect->pos);
    if (view_frustum_test_sphere_display(&model->center, effect->scale)) {
        model = g_efcmdl_gma->models[EFFECT_RSTART_E3SCN_PTCLFRAG_MODEL].model;
        mathutil_mtxA_sq_from_identity();
        mathutil_mtxA_scale_s(effect->scale / model->radius * flicker);
        /* port: the original computes `len` from a local vector it never sets (in practice whatever an
         * earlier draw function, e.g. effect_rstart_e3scn_ptcl_draw, left in that stack slot); the translation of
         * matrix A, as in effect_rstart_e3scn_ptcl_draw, is clearly what was meant. */
        PORT_NOTE("kind 9: distance of the matrix A translation instead of an uninitialised vector");
        tl.x = mathutil_scratch()->mtxa[0][3];
        tl.y = mathutil_scratch()->mtxa[1][3];
        tl.z = mathutil_scratch()->mtxa[2][3];
        len = mathutil_sqrt(ppc_len2(tl.x, tl.y, tl.z));
        if (len > 0.1f + 2.0f * effect->scale) {
            mathutil_mtxA_to_mtx(mtx);
            mathutil_mtxA_from_scale_s((len - 2.0f * effect->scale) / len);
            mathutil_mtxA_mult_right(mtx);
        }
        objput_set_z_mode(1, GX_LEQUAL, 0);
        objput_set_color_mul(effect->color_r, effect->color_g, effect->color_b, 0.2f);
        objput_queue_model(model);
        objput_set_color_mul(1.0f, 1.0f, 1.0f, 1.0f);
        objput_set_z_mode(1, GX_LEQUAL, 1);
    }
}

/* Kind 9 free: nothing to free. */
/* @orig main_rel 0x0005B6F0 */
void effect_rstart_e3scn_ring_free(Effect* effect) { (void)effect; }

/* ---- kinds 10 and 11: crackling lines along a machine ------------------------------------------- */

/* Draws the vertices of a kind-10/11 line: a strip of count - 3 vertices at the current width, then
 * its last three segments one by one, each narrower (0.7, 0.5, 0.5 of the width before); lines of at
 * most 4 vertices are one strip (inlined twice by the original). */
static inline void effect_line_draw_vtxs(const AvLineVertex* vtxs, s32 count, s32 width) {
    AvLineVertex seg[2];

    if (count > 4) {
        avline_draw_strip_vtx((u16)(count - 3), vtxs);
        width = (s32)(width * 0.7);
        seg[0] = vtxs[count - 4];
        seg[1] = vtxs[count - 3];
        avline_set_width((u8)width);
        avline_draw_strip_vtx(2, seg);
        width = (s32)(width * 0.5);
        seg[0] = vtxs[count - 3];
        seg[1] = vtxs[count - 2];
        avline_set_width((u8)width);
        avline_draw_strip_vtx(2, seg);
        width = (s32)(width * 0.5);
        seg[0] = vtxs[count - 2];
        seg[1] = vtxs[count - 1];
        avline_set_width((u8)width);
        avline_draw_strip_vtx(2, seg);
    } else {
        avline_draw_strip_vtx((u16)count, vtxs);
    }
}

/* Life 120..130 frames; shown from 20 frames after the start. */
/* @orig main_rel 0x0005B6F4 */
void effect_front_thunder_init(Effect* effect) {
    effect->life = (s32)(150.0 + 10.0 * (effect_rand_unit() - 3.0));
    effect->show_life = effect->life - 20;
}

/* Keeps the effect running; once shown, the line grows by 2 vertices per frame up to 14. */
/* @orig main_rel 0x0005B780 */
void effect_front_thunder_update(Effect* effect) {
    effect->active = EFFECT_RUNNING;
    if (effect->life <= effect->show_life) {
        effect->line_vtx_count = (s16)(effect->line_vtx_count + 2);
        if (effect->line_vtx_count >= 14) {
            effect->line_vtx_count = 14;
        }
    }
    effect->arc_brightness = 0.5f * (f32)effect->life;
}

/* Once shown: draws the line twice (each time with new jitter), additively, in the machine's space
 * from 2.4 behind it (s_front_thunder_shape: vertex i is i * line_step * 0.4 sideways, 1.2 * wave *
 * sin(line_phase) up, z along the machine; the last one 0..3 farther), each vertex jittered by up to
 * 0.05 * i. Colour: the effect colour, dimmed during the last 20 frames, flickering by +-2.5 before.
 * Width 1..19 (random) while life is 25 or more, then life. */
/* @orig main_rel 0x0005B7F8 */
void effect_front_thunder_draw(Effect* effect) {
    AvLineVertex* vtx;
    f32 k;
    f32 r;
    f32 g;
    f32 b;
    f32 t;
    s32 pass;
    s32 i;
    s32 width;
    GXColor color;
    Vec offset;
    Vec origin;
    Vec q;
    Vec car_pos;
    Mtx car_mtx;
    AvLineVertex vtxs[14];

    /* Draw only once the effect is shown (life at most show_life). */
    if (effect->life > effect->show_life) {
        return;
    }
    car_get_pos(effect->car_index, &car_pos);
    car_get_orientation(effect->car_index, car_mtx);
    origin = car_pos;
    offset.x = 0.0f;
    offset.y = 0.1f;
    offset.z = -2.4f;
    mathutil_mtxA_sq_from_mtx(car_mtx);
    mathutil_scratch()->mtxa[0][3] = origin.x;
    mathutil_scratch()->mtxa[1][3] = origin.y;
    mathutil_scratch()->mtxa[2][3] = origin.z;
    mathutil_mtxA_tf_point(&offset, &origin);
    k = 0.05f * (f32)effect->life;
    if (k > 1.0f) {
        r = 255.0f * effect->color_r + 5.0f * (effect_rand_unit() - 0.5f);
        g = 255.0f * effect->color_g + 5.0f * (effect_rand_unit() - 0.5f);
        b = 255.0f * effect->color_b + 5.0f * (effect_rand_unit() - 0.5f);
    } else {
        r = 255.0f * (effect->color_r * k);
        g = 255.0f * (effect->color_g * k);
        b = 255.0f * (effect->color_b * k);
    }
    color.r = effect_quantize_u8(r);
    color.g = effect_quantize_u8(g);
    color.b = effect_quantize_u8(b);
    color.a = 0xFF;
    /* Draw the line twice, each pass with fresh jitter. */
    pass = 2;
    do {
        vtxs[0].pos = origin;
        vtxs[0].color = color;
        /* Build each vertex from the shape table, then jitter it. */
        t = effect->line_step;
        vtx = &vtxs[1];
        for (i = 1; i < effect->line_vtx_count; i++, vtx++) {
            q.x = (f32)(0.4 * t);
            q.y = (f32)(1.2 * (s_front_thunder_shape[i].wave * mathutil_sin((s16)(s32)effect->line_phase)));
            q.z = s_front_thunder_shape[i].z;
            if (i == 13) {
                q.z = (f32)(s_front_thunder_shape[i].z + 3.0 * effect_rand_unit());
            }
            mathutil_mtxA_sq_from_mtx(car_mtx);
            mathutil_scratch()->mtxa[0][3] = origin.x;
            mathutil_scratch()->mtxa[1][3] = origin.y;
            mathutil_scratch()->mtxa[2][3] = origin.z;
            mathutil_mtxA_tf_point(&q, &vtx->pos);
            vtx->color = color;
            k = (f32)(0.1 * i);
            vtx->pos.x = vtx->pos.x + k * (effect_rand_unit() - 0.5f);
            vtx->pos.y = vtx->pos.y + k * (effect_rand_unit() - 0.5f);
            vtx->pos.z = vtx->pos.z + k * (effect_rand_unit() - 0.5f);
            t = t + effect->line_step;
        }
        if (effect->life >= 25) {
            width = (s32)(10.0f + 18.0f * (effect_rand_unit() - 0.5f));
        } else {
            width = effect->life;
        }
        avline_set_width((u8)width);
        avline_set_blend_mode(GX_BM_BLEND, GX_BL_ONE, GX_BL_ONE, GX_LO_CLEAR);
        mathutil_mtxA_from_mtxB();
        effect_line_draw_vtxs(vtxs, effect->line_vtx_count, width);
    } while (--pass > 0);
}

/* Kind 10 free: nothing to free. */
/* @orig main_rel 0x0005BF6C */
void effect_front_thunder_free(Effect* effect) { (void)effect; }

/* Life 20..30 frames. */
/* @orig main_rel 0x0005BF70 */
void effect_front_thunder_out_init(Effect* effect) { effect->life = (s32)(50.0 + 10.0 * (effect_rand_unit() - 3.0)); }

/* Keeps the effect running; the line grows by 2 vertices per frame up to 15. */
/* @orig main_rel 0x0005BFF0 */
void effect_front_thunder_out_update(Effect* effect) {
    effect->active = EFFECT_RUNNING;
    effect->line_vtx_count = (s16)(effect->line_vtx_count + 2);
    if (effect->line_vtx_count >= 15) {
        effect->line_vtx_count = 15;
    }
    effect->arc_brightness = 0.5f * (f32)effect->life;
}

/* effect_front_thunder_draw with s_front_thunder_out_shape (wave not scaled, the last vertex is the 15th), drawn
 * once and always shown; width 1..19 (random) while life is 10 or more. */
/* @orig main_rel 0x0005C058 */
void effect_front_thunder_out_draw(Effect* effect) {
    AvLineVertex* vtx;
    f32 k;
    f32 r;
    f32 g;
    f32 b;
    f32 t;
    s32 i;
    s32 width;
    GXColor color;
    Vec offset;
    Vec origin;
    Vec q;
    Vec car_pos;
    Mtx car_mtx;
    AvLineVertex vtxs[15];

    car_get_pos(effect->car_index, &car_pos);
    car_get_orientation(effect->car_index, car_mtx);
    origin = car_pos;
    offset.x = 0.0f;
    offset.y = 0.1f;
    offset.z = -2.4f;
    mathutil_mtxA_sq_from_mtx(car_mtx);
    mathutil_scratch()->mtxa[0][3] = origin.x;
    mathutil_scratch()->mtxa[1][3] = origin.y;
    mathutil_scratch()->mtxa[2][3] = origin.z;
    mathutil_mtxA_tf_point(&offset, &origin);
    /* The effect colour with a flicker while life is above 20, then dimmed by life / 20. */
    k = 0.05f * (f32)effect->life;
    if (k > 1.0f) {
        r = 255.0f * effect->color_r + 5.0f * (effect_rand_unit() - 0.5f);
        g = 255.0f * effect->color_g + 5.0f * (effect_rand_unit() - 0.5f);
        b = 255.0f * effect->color_b + 5.0f * (effect_rand_unit() - 0.5f);
    } else {
        r = 255.0f * (effect->color_r * k);
        g = 255.0f * (effect->color_g * k);
        b = 255.0f * (effect->color_b * k);
    }
    color.r = effect_quantize_u8(r);
    color.g = effect_quantize_u8(g);
    color.b = effect_quantize_u8(b);
    color.a = 0xFF;
    vtxs[0].pos = origin;
    vtxs[0].color = color;
    t = effect->line_step;
    vtx = &vtxs[1];
    /* The other vertices from the shape table, each jittered by up to 0.05 * i. */
    for (i = 1; i < effect->line_vtx_count; i++, vtx++) {
        q.x = (f32)(0.4 * t);
        q.y = s_front_thunder_out_shape[i].wave * mathutil_sin((s16)(s32)effect->line_phase);
        q.z = s_front_thunder_out_shape[i].z;
        /* The last vertex gets a random extra z. */
        if (i == 14) {
            q.z = (f32)(s_front_thunder_out_shape[i].z + 3.0 * effect_rand_unit());
        }
        mathutil_mtxA_sq_from_mtx(car_mtx);
        mathutil_scratch()->mtxa[0][3] = origin.x;
        mathutil_scratch()->mtxa[1][3] = origin.y;
        mathutil_scratch()->mtxa[2][3] = origin.z;
        mathutil_mtxA_tf_point(&q, &vtx->pos);
        vtx->color = color;
        k = (f32)(0.1 * i);
        vtx->pos.x = vtx->pos.x + k * (effect_rand_unit() - 0.5f);
        vtx->pos.y = vtx->pos.y + k * (effect_rand_unit() - 0.5f);
        vtx->pos.z = vtx->pos.z + k * (effect_rand_unit() - 0.5f);
        t = t + effect->line_step;
    }
    /* Width is random while life is 10 or more, otherwise it is the remaining life. */
    if (effect->life >= 10) {
        width = (s32)(10.0f + 19.0f * (effect_rand_unit() - 0.5f));
    } else {
        width = effect->life;
    }
    /* Draw the line with additive blending. */
    avline_set_width((u8)width);
    avline_set_blend_mode(GX_BM_BLEND, GX_BL_ONE, GX_BL_ONE, GX_LO_CLEAR);
    mathutil_mtxA_from_mtxB();
    effect_line_draw_vtxs(vtxs, effect->line_vtx_count, width);
}

/* Kind 11 free: nothing to free. */
/* @orig main_rel 0x0005C780 */
void effect_front_thunder_out_free(Effect* effect) { (void)effect; }

/* ---- kind 12: a quad stretched between two points that move with a machine ---------------------- */

/* k * c (a colour byte), clamped to 0..255 and truncated (inlined three times by effect_belt_draw). */
static inline u8 effect_scale_color(u8 c, f64 k) {
    f64 x = k * c;

    if (x < 0.0) {
        x = 0.0;
    } else if (x > 255.0) {
        x = 255.0;
    }
    return (u8)(s32)x;
}

/* Life 6..66 frames unless the template sets one; starts at end_pos and takes the machine's matrix. */
/* @orig main_rel 0x0005C784 */
void effect_belt_init(Effect* effect) {
    if (effect->life == 0) {
        effect->life = (s32)(60.0f * (0.1f + effect_rand_unit()));
    }
    effect->pos = effect->end_pos;
    car_get_orientation(effect->car_index, effect->car_rot);
}

/* Moves pos (and with end_follows end_pos by a fifth as much) in the machine's space, slowing down by
 * drag (eased towards drag_target); car_rot eases towards the machine's current matrix; the size eases
 * towards scale_target; fades out during the last 24 frames. */
/* @orig main_rel 0x0005C83C */
void effect_belt_update(Effect* effect) {
    f32 keep;
    f32 fade;
    Vec car_pos;
    Mtx car_mtx;

    effect->active = EFFECT_RUNNING;
    car_get_pos(effect->car_index, &car_pos);
    car_get_orientation(effect->car_index, car_mtx);
    keep = 1.0f - effect->drag;
    effect->vel.x *= keep;
    effect->vel.y *= keep;
    effect->vel.z *= keep;
    effect->pos.x += effect->vel.x;
    effect->pos.y += effect->vel.y;
    effect->pos.z += effect->vel.z;
    if (effect->end_follows != 0) {
        effect->end_pos.x = effect->end_pos.x + 0.2f * effect->vel.x;
        effect->end_pos.y = effect->end_pos.y + 0.2f * effect->vel.y;
        effect->end_pos.z = effect->end_pos.z + 0.2f * effect->vel.z;
    }
    mathutil_mtx_lerp_rot(0.05f, effect->car_rot, car_mtx, effect->car_rot);
    effect->drag = effect->drag + 0.05f * (effect->drag_target - effect->drag);
    effect->scale = effect->scale + 0.2f * (effect->scale_target - effect->scale);
    if (effect->life < 24.0) {
        fade = 1.0f - 1.0f / (f32)(effect->life + 1);
        effect->color_r = effect->color_r * fade;
        effect->color_g = effect->color_g * fade;
        effect->color_b = effect->color_b * fade;
    }
}

/* Queues the quad model (model_or_work) from pos to end_pos (in the machine's space: car_rot at its current
 * position) in view space, 0.9 of the distance long, `scale` wide, its colour 1.5 times brighter. It is
 * drawn several times, `spread` apart: once (raised by 2 * spread) when the camera of the current screen
 * is valid (camera.c main_rel 0x6EC0) and follows this machine (0x6A80), twice when it is valid, else
 * three times. */
/* @orig main_rel 0x0005CA00 */
void effect_belt_draw(Effect* effect) {
    GmaModel* model;
    f32 scale;
    f32 d;
    f32 len;
    u8 passes;
    u8 pass;
    s16 rot_y;
    s16 rot_x;
    Vec car_pos;
    Vec dir;
    Vec mid;
    Vec end;
    Vec start;
    PtclPutQuad quad;

    car_get_pos(effect->car_index, &car_pos);
    model = effect->model_or_work;
    mathutil_mtxA_sq_from_mtx(effect->car_rot);
    mathutil_scratch()->mtxa[0][3] = car_pos.x;
    mathutil_scratch()->mtxa[1][3] = car_pos.y;
    mathutil_scratch()->mtxa[2][3] = car_pos.z;
    mathutil_mtxA_tf_point(&effect->pos, &start);
    mathutil_mtxA_tf_point(&effect->end_pos, &end);
    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_tf_point(&start, &start);
    mathutil_mtxA_tf_point(&end, &end);
    if (camera_is_chase_view(camera_get_current_view()) != 0 && effect->car_index == camera_get_current_target()) {
        passes = 1;
    } else if (camera_is_chase_view(camera_get_current_view()) != 0) {
        passes = 2;
    } else {
        passes = 3;
    }
    memset(&quad, 0, sizeof(quad));
    scale = effect->scale;
    quad.size = 0.70710677f * scale;
    quad.flags |= PTCLPUT_QUAD_CULL_RADIUS;
    quad.color.r = (u8)(s32)(255.0f * effect->color_r);
    quad.color.g = (u8)(s32)(255.0f * effect->color_g);
    quad.color.a = 0xFF;
    quad.color.b = (u8)(s32)(255.0f * effect->color_b);
    /* (the original tests passes == 1 here, with the same code in both branches) */
    quad.color.r = effect_scale_color(quad.color.r, 1.5);
    quad.color.g = effect_scale_color(quad.color.g, 1.5);
    quad.color.b = effect_scale_color(quad.color.b, 1.5);
    /* port: `len` keeps its value from the previous pass when the ends coincide on the screen; on the first
     * pass the original then reads an unset register. */
    PORT_NOTE("kind 12: len starts at 0");
    len = 0.0f;
    for (pass = passes; pass != 0; pass--) {
        switch (pass) {
            case 4:
                start.x = start.x - effect->spread;
                start.y = start.y + effect->spread;
                end.x = end.x - effect->spread;
                end.y = end.y + effect->spread;
                break;
            case 3:
                d = 2.0f * effect->spread;
                start.x = start.x + d;
                end.x = end.x + d;
                break;
            case 2:
                d = 2.0f * effect->spread;
                start.y = start.y - d;
                end.y = end.y - d;
                break;
            case 1:
                if (passes == 1) {
                    start.y = start.y + 2.0f * effect->spread;
                } else {
                    d = 2.0f * effect->spread;
                    start.x = start.x - d;
                    end.x = end.x - d;
                }
                break;
            default:
                break;
        }
        dir.x = start.x - end.x;
        dir.y = start.y - end.y;
        if (0.0f == dir.x && 0.0f == dir.y) {
            mathutil_mtxA_translate(&effect->pos);
            mathutil_mtxA_sq_from_identity();
        } else {
            mid.x = 0.5f * (start.x + end.x);
            mid.y = 0.5f * (start.y + end.y);
            mid.z = 0.5f * (start.z + end.z);
            len = (f32)(0.9 *
                        mathutil_sqrt(ppc_len2(start.x - end.x, start.y - end.y, start.z - end.z)));
            mathutil_ray_to_euler_xy(&start, &end, &rot_x, &rot_y);
            mathutil_mtxA_from_translate(&mid);
            mathutil_mtxA_rotate_y(rot_y);
            mathutil_mtxA_rotate_x(rot_x);
            mathutil_mtxA_scale_xyz(1.0f, 1.0f, len / scale);
            mathutil_mtxA_rotate_x(0x4000);
            mathutil_mtxA_rigid_inv_tf_tl(&dir);
            mathutil_mtxA_rotate_y(mathutil_atan2(dir.x, dir.z));
        }
        mathutil_mtxA_to_mtx(quad.mtx);
        if (len * 0.5f > quad.size) {
            quad.cull_radius = len * 0.5f;
        } else {
            quad.cull_radius = quad.size;
        }
        ptclput_put_quad(&quad, model);
    }
}

/* Kind 12 free: nothing to free. */
/* @orig main_rel 0x0005D010 */
void effect_belt_free(Effect* effect) { (void)effect; }

/* ---- kind 13: a rolling quad that drifts up and fades (at most 150 per frame) ------------------- */

/* Kind 13 init: the roll starts at 0. */
/* @orig main_rel 0x0005D014 */
void effect_smoke_init(Effect* effect) { effect->roll = 0; }

/* Dies when more than 150 effects of kinds 13, 27 and 29 were updated this frame or when the camera
 * does not see it (camera.c main_rel 0x66B8); drifts up (0.004) and sideways (0.001) slowed by drag
 * (eased towards drag_target), grows towards scale_target, rolls by roll_speed and fades every frame. */
/* @orig main_rel 0x0005D020 */
void effect_smoke_update(Effect* effect) {
    f32 keep;
    f32 fade;

    effect->active = EFFECT_RUNNING;
    s_update_count_b++;
    if (s_update_count_b > 150) {
        effect->active = EFFECT_DYING;
    }
    if (camera_test_sphere(&effect->pos, effect->scale) == 0) {
        effect->active = EFFECT_DYING;
    }
    keep = 1.0f - effect->drag;
    effect->vel.x *= keep;
    effect->vel.y *= keep;
    effect->vel.z *= keep;
    effect->vel.y += 0.004f;
    effect->vel.x += 0.001f;
    effect->pos.x += effect->vel.x;
    effect->pos.y += effect->vel.y;
    effect->pos.z += effect->vel.z;
    effect->drag = effect->drag + 0.05f * (effect->drag_target - effect->drag);
    effect->scale = effect->scale + 0.01f * (effect->scale_target - effect->scale);
    effect->roll = (s16)(effect->roll + effect->roll_speed);
    fade = 1.0f - 1.0f / (f32)(effect->life + 1);
    effect->color_r = effect->color_r * fade;
    effect->color_g = effect->color_g * fade;
    effect->color_b = effect->color_b * fade;
}

/* Queues its quad model (model_or_work) facing the camera, rolled by `roll`, when it is in front of the camera
 * and 100..10000 pixels (of a 240-pixel half screen) big: fading in up to 300, out from 5000. */
/* @orig main_rel 0x0005D1B8 */
void effect_smoke_draw(Effect* effect) {
    GmaModel* model;
    f32 scale;
    f32 alpha;
    f32 px;
    f32 size;
    Vec p;
    PtclPutQuad quad;

    model = effect->model_or_work;
    scale = effect->scale;
    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_tf_point(&effect->pos, &p);
    if (p.z > -1.1920929e-07f) {
        return;
    }
    px = 240.0f * (2.0f * model->radius * scale) / (-p.z * prog_get_tan_half_fovy());
    if (px < 100.0f) {
        return;
    }
    alpha = 1.0f;
    if (px < 300.0f) {
        alpha = alpha * ((px - 100.0f) / 200.0f);
    }
    if (px > 10000.0f) {
        return;
    }
    if (px > 5000.0f) {
        alpha = alpha * (1.0f - (px - 5000.0f) / 5000.0f);
    }
    mathutil_mtxA_from_translate(&p);
    mathutil_mtxA_rotate_z(effect->roll);
    memset(&quad, 0, sizeof(quad));
    mathutil_mtxA_to_mtx(quad.mtx);
    size = 0.70710677f * scale;
    quad.size = size;
    quad.color.a = (u8)(s32)(255.0f * alpha);
    quad.color.r = (u8)(s32)(255.0f * effect->color_r * alpha);
    quad.color.g = (u8)(s32)(255.0f * effect->color_g * alpha);
    quad.color.b = (u8)(s32)(255.0f * effect->color_b * alpha);
    quad.cull_radius = size;
    ptclput_put_quad(&quad, model);
}

/* Kind 13 free: nothing to free. */
/* @orig main_rel 0x0005D374 */
void effect_smoke_free(Effect* effect) { (void)effect; }

/* ---- kind 14: an orange glow at a point of a machine -------------------------------------------- */

/* The colour of a kind-14 effect from a random brightness b (inlined twice). */
static inline void effect_repair_set_color(Effect* effect, f32 b) {
    effect->color_r = (204.0f * (0.5f * (1.0f + b))) / 255.0f;
    effect->color_g = (85.0f * b) / 255.0f;
    effect->color_b = 0.0f;
}

/* Life 24..30 frames unless the template sets one; black while the machine's camera (Car.camera_index) is
 * valid and camera.c main_rel 0x725C gives 0 for it, else orange (brightness 0.5..0.7). */
/* @orig main_rel 0x0005D378 */
void effect_repair_init(Effect* effect) {
    s8 camera;

    if (effect->life == 0) {
        effect->life = (s32)(60.0f * (0.4f + 0.1f * effect_rand_unit()));
    }
    camera = (s8)car_get_camera_index(effect->car_index);
    if (camera_is_chase_view((u8)camera) != 0 && camera_get_zoom((u8)camera) == 0) {
        effect->color_r = 0.0f;
        effect->color_g = 0.0f;
        effect->color_b = 0.0f;
    } else {
        effect_repair_set_color(effect, 0.5f + 0.2f * effect_rand_unit());
    }
}

/* Kind 14 free: nothing to free. */
/* @orig main_rel 0x0005D4FC */
void effect_repair_free(Effect* effect) { (void)effect; }

/* Holds its life while EFFECT_FLAG_HOLD and the machine's flag 0x08000000 are set; sits on the
 * machine's point 0x4A0 (car.c main_rel 0x867CC); fades to black in the case of effect_repair_init,
 * else flickers orange (0.5..0.6); a fifth as bright on background 6; fades out during the last 20
 * frames. */
/* @orig main_rel 0x0005D500 */
void effect_repair_update(Effect* effect) {
    s8 camera;
    f32 fade;

    if (((u32)car_get_flags3(effect->car_index) & CAR_FLAG3_PIT) && (effect->flags & EFFECT_FLAG_HOLD)) {
        effect->life++;
    } else {
        effect->flags &= ~EFFECT_FLAG_HOLD;
    }
    car_get_effect_point(effect->car_index, &effect->pos);
    camera = (s8)car_get_camera_index(effect->car_index);
    if (camera_is_chase_view((u8)camera) != 0 && camera_get_zoom((u8)camera) == 0) {
        effect->color_r = effect->color_r + 0.05f * -effect->color_r;
        effect->color_g = effect->color_g + 0.05f * -effect->color_g;
        effect->color_b = effect->color_b + 0.05f * -effect->color_b;
    } else {
        effect_repair_set_color(effect, 0.5f + 0.1f * effect_rand_unit());
    }
    if (g_bg_work.bg_id == 6) {
        effect->color_r = effect->color_r * 0.2f;
        effect->color_g = effect->color_g * 0.2f;
        effect->color_b = effect->color_b * 0.2f;
    }
    if (effect->life < 20) {
        fade = 1.0f - (1.0f + -0.05f * (f32)effect->life);
        effect->color_r = effect->color_r * fade;
        effect->color_g = effect->color_g * fade;
        effect->color_b = effect->color_b * fade;
    }
}

/* Queues its quad model (model_or_work) in its colour facing the camera, `scale` wide, moved `scale` towards
 * the camera when it is far enough. */
/* @orig main_rel 0x0005D718 */
void effect_repair_draw(Effect* effect) {
    GmaModel* model;
    f32 scale;
    f32 len;
    f32 size;
    Vec tl;
    Mtx mtx;
    PtclPutQuad quad;

    model = effect->model_or_work;
    scale = effect->scale;
    mathutil_mtxA_from_mtxB_translate(&effect->pos);
    mathutil_mtxA_sq_from_identity();
    tl.x = mathutil_scratch()->mtxa[0][3];
    tl.y = mathutil_scratch()->mtxa[1][3];
    tl.z = mathutil_scratch()->mtxa[2][3];
    len = mathutil_sqrt(ppc_len2(tl.x, tl.y, tl.z));
    if (len > 0.1f + scale) {
        mathutil_mtxA_to_mtx(mtx);
        mathutil_mtxA_from_scale_s((len - scale) / len);
        mathutil_mtxA_mult_right(mtx);
    }
    memset(&quad, 0, sizeof(quad));
    mathutil_mtxA_to_mtx(quad.mtx);
    size = 0.70710677f * effect->scale;
    quad.size = size;
    quad.color.r = (u8)(s32)(255.0f * effect->color_r);
    quad.color.g = (u8)(s32)(255.0f * effect->color_g);
    quad.color.a = 0xFF;
    quad.color.b = (u8)(s32)(255.0f * effect->color_b);
    quad.cull_radius = size;
    ptclput_put_quad(&quad, model);
}

/* ---- kind 15: sparks (a tumbling chip, or without a model a short line) ------------------------- */

/* Alpha 255; a chip (with a model) gets a random orientation and size 1. */
/* @orig main_rel 0x0005D88C */
void effect_spark_init(Effect* effect) {
    effect->alpha = 255.0f;
    if (effect->model_or_work != NULL) {
        effect->rot_x = (s16)effect_rand();
        effect->rot_y = (s16)effect_rand();
        effect->rot_z = (s16)effect_rand();
        effect->scale = 1.0f;
    }
    effect->flags |= EFFECT_FLAG_SPARK_PREV_POS;
}

/* Kind 15 free: nothing to free. */
/* @orig main_rel 0x0005D918 */
void effect_spark_free(Effect* effect) { (void)effect; }

/* A chip dies when more than 200 effects of kinds 15 and 20 were updated this frame or when the camera
 * does not see it; it falls (0.06), loses a little of its velocity along its own up axis and 4 % of the
 * rest, bounces (with a random loss) when it goes below y = -0.5 in the ground frame (ground_pos,
 * ground_rot) and tumbles with its velocity. A line spark keeps its previous position, slows down by drag
 * (eased towards drag_target), wobbles in proportion to its speed, falls (0.03), bounces on the ground
 * frame (unless EFFECT_FLAG_SPARK_NO_GROUND) and fades. */
/* @orig main_rel 0x0005D91C */
void effect_spark_update(Effect* effect) {
    f32 dot;
    f32 k;
    f32 keep;
    f32 speed;
    f32 fade;
    Vec n;
    Vec local_vel;
    Vec local_pos;

    effect->active = EFFECT_RUNNING;
    /* A chip (the effect has a model). */
    if (effect->model_or_work != NULL) {
        s_update_count_a++;
        if (s_update_count_a > 200) {
            effect->active = EFFECT_DYING;
        }
        if (camera_test_sphere(&effect->pos, 4.0f) == 0) {
            effect->active = EFFECT_DYING;
        }
        effect->vel.y += -0.06f;
        /* Build the spark's up axis from its rotation so the velocity loss follows it. */
        mathutil_mtxA_from_rotate_y(effect->rot_y);
        mathutil_mtxA_rotate_x(effect->rot_x);
        mathutil_mtxA_rotate_z(effect->rot_z);
        n.x = 0.0f;
        n.y = 1.0f;
        n.z = 0.0f;
        mathutil_mtxA_tf_vec(&n, &n);
        /* (the original computes the speed here and does not use it) */
        speed = mathutil_sqrt(ppc_len2(effect->vel.x, effect->vel.y, effect->vel.z));
        (void)speed;
        dot = ppc_dot3(n.x, n.y, n.z, effect->vel.x, effect->vel.y, effect->vel.z);
        k = -0.03f * dot;
        effect->vel.x = effect->vel.x + n.x * k;
        effect->vel.y = effect->vel.y + n.y * k;
        effect->vel.z = effect->vel.z + n.z * k;
        effect->vel.x *= 0.96f;
        effect->vel.y *= 0.96f;
        effect->vel.z *= 0.96f;
        /* Bounce in the ground frame (ground_pos, ground_rot). */
        mathutil_mtxA_sq_from_mtx(effect->ground_rot);
        mathutil_scratch()->mtxa[0][3] = effect->ground_pos.x;
        mathutil_scratch()->mtxa[1][3] = effect->ground_pos.y;
        mathutil_scratch()->mtxa[2][3] = effect->ground_pos.z;
        mathutil_mtxA_rigid_inv_tf_point(&effect->pos, &local_pos);
        mathutil_mtxA_rigid_inv_tf_vec(&effect->vel, &local_vel);
        if (local_pos.y < -0.5f) {
            local_vel.y = -1.0f * local_vel.y + local_vel.y * (effect_rand_unit() - 0.5);
            mathutil_mtxA_tf_vec(&n, &n);
            local_vel.x += 0.2 * n.x * local_vel.y;
            local_vel.y += 0.2 * n.y * local_vel.y;
            local_vel.z += 0.2 * n.z * local_vel.y;
        }
        mathutil_mtxA_tf_point(&local_pos, &effect->pos);
        mathutil_mtxA_tf_vec(&local_vel, &effect->vel);
        effect->pos.x += effect->vel.x;
        effect->pos.y += effect->vel.y;
        effect->pos.z += effect->vel.z;
        /* Tumble: velocity feeds the rotation rates, then they decay and are applied. */
        k = 512.0f / effect->scale;
        effect->rot_vel_x = (s16)(effect->rot_vel_x + (s32)(k * (effect->vel.x + effect->vel.y)));
        effect->rot_vel_y = (s16)(effect->rot_vel_y + (s32)(k * (effect->vel.y + effect->vel.z)));
        effect->rot_vel_z = (s16)(effect->rot_vel_z + (s32)(k * (effect->vel.z + effect->vel.x)));
        effect->rot_vel_x = (s16)(effect->rot_vel_x - (effect->rot_vel_x >> 5));
        effect->rot_vel_y = (s16)(effect->rot_vel_y - (effect->rot_vel_y >> 5));
        effect->rot_vel_z = (s16)(effect->rot_vel_z - (effect->rot_vel_z >> 5));
        effect->rot_x = (s16)(effect->rot_x + effect->rot_vel_x);
        effect->rot_y = (s16)(effect->rot_y + effect->rot_vel_y);
        effect->rot_z = (s16)(effect->rot_z + effect->rot_vel_z);
    } else {
        /* A line spark (no model). */
        effect->prev_pos = effect->pos;
        keep = 1.0f - effect->drag;
        effect->vel.x *= keep;
        effect->vel.y *= keep;
        effect->vel.z *= keep;
        speed = mathutil_sqrt(ppc_len2(effect->vel.x, effect->vel.y, effect->vel.z));
        effect->vel.x = effect->vel.x + 0.1f * (speed * (effect_rand_unit() - 0.5f));
        effect->vel.y = effect->vel.y + 0.1f * (speed * (effect_rand_unit() - 0.5f));
        effect->vel.z = effect->vel.z + 0.1f * (speed * (effect_rand_unit() - 0.5f));
        effect->vel.y += -0.03f;
        effect->pos.x += effect->vel.x;
        effect->pos.y += effect->vel.y;
        effect->pos.z += effect->vel.z;
        if (!(effect->flags & EFFECT_FLAG_SPARK_NO_GROUND)) {
            mathutil_mtxA_sq_from_mtx(effect->ground_rot);
            mathutil_scratch()->mtxa[0][3] = effect->ground_pos.x;
            mathutil_scratch()->mtxa[1][3] = effect->ground_pos.y;
            mathutil_scratch()->mtxa[2][3] = effect->ground_pos.z;
            mathutil_mtxA_rigid_inv_tf_point(&effect->pos, &local_pos);
            mathutil_mtxA_rigid_inv_tf_vec(&effect->vel, &local_vel);
            if (local_pos.y < -0.5f) {
                local_vel.z = 0.95f * local_vel.z;
                local_vel.y = -1.0f * local_vel.y + local_vel.y * (effect_rand_unit() - 0.5);
            }
            mathutil_mtxA_tf_point(&local_pos, &effect->pos);
            mathutil_mtxA_tf_vec(&local_vel, &effect->vel);
        }
        /* Drag eases towards drag_target and the spark fades as life runs down. */
        effect->drag = effect->drag + 0.03f * (effect->drag_target - effect->drag);
        fade = 1.0f - 1.0f / (f32)(effect->life + 1);
        effect->alpha = effect->alpha * fade;
    }
}

/* Not drawn with the camera flag 0x80000000. A chip: its model (model_or_work) as an orange quad, sized by its
 * squared speed (clamped to 0.1..0.3), fading during its last 12 frames. A line spark: an additive line
 * from its position (colour) to 1.5 times its previous position minus 0.5 times this one, both in view
 * space (the tail a third as bright), 9..27 pixels wide by its depth (twice that with
 * EFFECT_FLAG_SPARK_NO_GROUND). */
/* @orig main_rel 0x0005DFA4 */
void effect_spark_draw(Effect* effect) {
    GmaModel* model;
    f32 speed2;
    f32 fade;
    f32 len;
    f32 z;
    f32 width;
    Vec prev;
    Vec mid;
    AvLineVertex head;
    AvLineVertex tail;
    PtclPutQuad quad;

    if (camera_get_current_flags() & 0x80000000u) {
        return;
    }
    if (effect->model_or_work != NULL) {
        /* the squared speed clamped to 0.1..0.3 (the original computes it again for each use) */
        if (ppc_len2(effect->vel.x, effect->vel.y, effect->vel.z) < 0.1f) {
            speed2 = 0.1f;
        } else if (ppc_len2(effect->vel.x, effect->vel.y, effect->vel.z) > 0.3f) {
            speed2 = 0.3f;
        } else {
            speed2 = ppc_len2(effect->vel.x, effect->vel.y, effect->vel.z);
        }
        mathutil_mtxA_from_mtxB_translate(&effect->pos);
        mathutil_mtxA_rotate_y(effect->rot_y);
        mathutil_mtxA_rotate_x(effect->rot_x);
        mathutil_mtxA_rotate_z(effect->rot_z);
        model = effect->model_or_work;
        fade = 1.0f;
        if (effect->life < 12) {
            fade = fade * ((1.0f / 12.0f) * (f32)effect->life);
        }
        memset(&quad, 0, sizeof(quad));
        mathutil_mtxA_to_mtx(quad.mtx);
        quad.color.r = effect_quantize_u8(255.0f * fade);
        quad.color.g = effect_quantize_u8(51.0f * fade);
        quad.color.b = effect_quantize_u8(0.0f);
        quad.color.a = 0xFF;
        quad.size = 0.70710677f * (2.0f * speed2);
        ptclput_put_quad(&quad, model);
    } else {
        mathutil_mtxA_from_mtx(effect_lc_work()->view);
        mathutil_mtxA_tf_point(&effect->prev_pos, &prev);
        mathutil_mtxA_from_mtxB();
        mathutil_mtxA_tf_point(&effect->pos, &head.pos);
        tail.pos.x = (f32)(1.5 * prev.x - 0.5 * head.pos.x);
        tail.pos.y = (f32)(1.5 * prev.y - 0.5 * head.pos.y);
        tail.pos.z = (f32)(1.5 * prev.z - 0.5 * head.pos.z);
        mathutil_mtxA_from_identity();
        len = mathutil_sqrt(ppc_len2(head.pos.x - tail.pos.x, head.pos.y - tail.pos.y, head.pos.z - tail.pos.z));
        mid.x = 0.5f * (head.pos.x + tail.pos.y); /* (sic: the original adds the tail's y) */
        mid.y = 0.5f * (head.pos.y + tail.pos.y);
        mid.z = 0.5f * (head.pos.z + tail.pos.z);
        if (view_frustum_test_sphere_display(&mid, 0.5f * len)) {
            head.color.r = (u8)(s32)(255.0f * effect->color_r);
            tail.color.r = (u8)(s32)(88.0f * effect->color_r);
            head.color.g = (u8)(s32)(255.0f * effect->color_g);
            tail.color.g = (u8)(s32)(88.0f * effect->color_g);
            head.color.b = (u8)(s32)(255.0f * effect->color_b);
            tail.color.b = (u8)(s32)(88.0f * effect->color_b);
            head.color.a = (u8)(s32)(255.0f * effect->alpha);
            tail.color.a = head.color.a;
            z = head.pos.z;
            if (z < -3.0) {
                width = 1.5f;
            } else if (z > 0.0) {
                width = 4.5f;
            } else {
                width = (f32)(1.5 + (3.0 + z));
            }
            if (effect->flags & EFFECT_FLAG_SPARK_NO_GROUND) {
                width = width * 2.0f;
            }
            avline_set_width((u8)(s32)(6.0f * width));
            avline_set_blend_mode(GX_BM_BLEND, GX_BL_ONE, GX_BL_ONE, GX_LO_CLEAR);
            avline_draw_line_vtx(&head, &tail);
        }
    }
}

/* ---- kinds 16..24 ------------------------------------------------------------------------------- */

/* Model of g_efcmdl_gma whose texture the glow points of kinds 16 and 17 use (also bg_cas.c's dust). */
#define EFFECT_GLOW_POINT_MODEL 20
/* Model of g_efcmdl_gma drawn as the flare quad of kinds 16 and 17 (the same model as
 * EFFECT_RSTART_E3SCN_RING_MODEL). */
#define EFFECT_FLARE_MODEL 36

/* An entry of font.c's ordering table queued by the draw functions of kinds 16, 18, 28, 29, 32, 33 and 36
 * (sprite_work_alloc): the effect is drawn by node.draw when the table is drawn (sorted by the position the
 * entry was queued at). */
typedef struct EffectOrderNode {
    /* 0x0 */ FontOrderNode node; /* draw: effect_orbit_arc_draw_node, effect_emergency_draw_node, ... */
    /* 0x8 */ Effect* effect;
} EffectOrderNode; /* size = 0xC (console) */

static void effect_orbit_arc_draw_node(FontOrderNode* order_node);
static void effect_emergency_draw_node(FontOrderNode* order_node);

/* The active effect of the second pool with serial number `serial`, or NULL (inlined by
 * effect_orbit_arc_update). */
static inline Effect* effect_find_serial(s32 serial) {
    Effect* effect;
    s32 i;

    effect = s_effects;
    for (i = EFFECT_NUM; i > 0; i--, effect++) {
        if (effect->active && effect->serial == serial) {
            break;
        }
    }
    /* (sic: the original searches the first pool too, but then ignores what it found) */
    effect = s_effects_b;
    for (i = EFFECT_B_NUM; i > 0; i--, effect++) {
        if (effect->active && effect->serial == serial) {
            break;
        }
    }
    if (i == 0) {
        return NULL;
    }
    return effect;
}

/* The GX state of the glow points of kinds 16 and 17: one TEV stage that outputs the konstant colour
 * with the alpha of `model`'s texture, additive, no depth update, no fog (inlined twice). */
static inline void effect_glow_point_gx_setup(GmaModel* model) {
    gxutil_set_num_chans(0);
    gxutil_set_cull_mode(GX_CULL_NONE);
    gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
    gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
    gxutil_set_tev_swap_mode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    gxutil_set_tev_kcolor_sel(GX_TEVSTAGE0, GX_TEV_KCSEL_K0);
    gxutil_set_tev_kalpha_sel(GX_TEVSTAGE0, GX_TEV_KASEL_K0_A);
    gxutil_set_tev_direct(GX_TEVSTAGE0);
    gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_KONST);
    gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_KONST, GX_CA_TEXA, GX_CA_ZERO);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_num_tev_stages(1);
    gxutil_set_num_tex_gens(1);
    gxutil_set_z_mode(GX_TRUE, GX_LEQUAL, GX_FALSE);
    gxutil_enable_fog(0);
    gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_ONE, GX_LO_CLEAR);
    gxutil_load_tex_obj(model->tex_objs, GX_TEXMAP0);
}

/* Draws the glow point `point` (its colour set) at `pos` with the size of `model`'s bounding sphere
 * scaled to `radius`, moved `radius` towards the camera when it is far enough; nothing when outside the
 * view (inlined three times). */
static inline void effect_draw_glow_point(PtclPutPoint* point, const GmaModel* model, const Vec* pos, f32 radius) {
    f32 len;
    Vec tl;
    Mtx mtx;

    mathutil_mtxA_from_mtxB_translate(pos);
    mathutil_mtxA_sq_from_identity();
    if (view_frustum_test_sphere(&model->center, radius)) {
        tl.x = mathutil_scratch()->mtxa[0][3];
        tl.y = mathutil_scratch()->mtxa[1][3];
        tl.z = mathutil_scratch()->mtxa[2][3];
        len = mathutil_sqrt(ppc_len2(tl.x, tl.y, tl.z));
        if (len > 0.1f + radius) {
            mathutil_mtxA_to_mtx(mtx);
            mathutil_mtxA_from_scale_s((len - radius) / len);
            mathutil_mtxA_mult_right(mtx);
        }
        point->pos = model->center;
        point->radius = 0.70710677f * radius;
        point->angle = 0;
        ptclput_draw_point(point);
    }
}

/* ---- kind 16: an arc from a machine point to the effect, which circles the machine -------------- *
 * Spawned by effect_car.c: one at a time (main_rel 0x6D7BC), or anchored (arc_mode EFFECT_ARC_ANCHORED,
 * main_rel 0x71D0C) in bursts that start at the corners of another effect of the machine. */

/* Life 24..39 frames anchored, else 4..19, unless the template sets one. */
/* @orig main_rel 0x0005E3C4 */
void effect_orbit_arc_init(Effect* effect) {
    if (effect->arc_mode == EFFECT_ARC_ANCHORED) {
        if (effect->life == 0) {
            effect->life = (s32)(60.0f * (0.4f + 0.25f * effect_rand_unit()));
        }
    } else {
        if (effect->life == 0) {
            effect->life = (s32)(60.0f * (0.08f + 0.25f * effect_rand_unit()));
        }
    }
}

/* An anchored arc holds (its life does not run down) while its machine's Car.respawn_timer is set; then its
 * start (arc_anchor) follows corner arc_corner of the target effect (in the target's rotation, the
 * machine's matrix). Otherwise the spin (rot_vel_x/y) decays and arc_ctrl moves. The effect circles the
 * machine at distance `scale` (eased towards scale_target) in the direction rot_y, rot_x; the brightness
 * is 0.5 * life (at most 7.5). Unless held: it fades out during its last 20 frames, dies when the machine
 * is more than 50 from arc_anchor and dims from 10 on (the one-at-a-time arcs never set arc_anchor, so
 * this measures the machine's distance from the world origin). */
/* @orig main_rel 0x0005E4D8 */
void effect_orbit_arc_update(Effect* effect) {
    Effect* target;
    BOOL hold;
    f32 life;
    f32 fade;
    f32 dx;
    f32 dy;
    f32 dz;
    f32 dist;
    f32 k;
    Vec car_pos;
    Vec corner;
    Vec offset;
    Mtx car_mtx;

    /* An anchored arc is held while its machine's respawn timer runs: the life is given back. */
    hold = FALSE;
    if (effect->arc_mode == EFFECT_ARC_ANCHORED && ((Car*)effect->owner_or_work)->respawn_timer != 0) {
        effect->life++;
        hold = TRUE;
    }
    car_get_orientation(effect->car_index, car_mtx);
    car_get_pos(effect->car_index, &car_pos);
    mathutil_mtxA_sq_from_mtx(car_mtx);
    /* For a held anchored arc, aim the start at a corner of the target effect. */
    if (effect->arc_mode == EFFECT_ARC_ANCHORED && hold) {
        target = effect_find_serial(effect->target_serial);
        if (target != NULL) {
            mathutil_mtxA_sq_from_mtx(car_mtx);
            mathutil_scratch()->mtxa[0][3] = target->pos.x;
            mathutil_scratch()->mtxa[1][3] = target->pos.y;
            mathutil_scratch()->mtxa[2][3] = target->pos.z;
            switch (effect->arc_corner) {
                case 0:
                    corner.x = 1.1f;
                    corner.y = -1.2f;
                    corner.z = 0.9f;
                    break;
                case 1:
                    corner.x = -1.1f;
                    corner.y = -1.2f;
                    corner.z = 0.9f;
                    break;
                case 2:
                    corner.x = 0.0f;
                    corner.y = -1.2f;
                    corner.z = -0.7f;
                    break;
                default:
                    /* port: the original leaves the vector unset (the spawner only uses corners 0..2) */
                    PORT_NOTE("kind 16: corner 0 vector for an invalid corner");
                    corner.x = 0.0f;
                    corner.y = 0.0f;
                    corner.z = 0.0f;
                    break;
            }
            /* Rotate the corner into the target effect's frame and place the arc start. */
            mathutil_mtxA_rotate_y(target->rot_y);
            mathutil_mtxA_rotate_x(target->rot_x);
            mathutil_mtxA_rotate_z(target->rot_z);
            mathutil_mtxA_tf_point(&corner, &effect->arc_anchor);
        }
    }
    if (!hold) {
        effect->rot_vel_x = (s16)(s32)((f32)effect->rot_vel_x * 0.98f);
        effect->rot_vel_y = (s16)(s32)((f32)effect->rot_vel_y * 0.98f);
    }
    /* The effect's position: `scale` from the machine in the direction rot_y, rot_x (in the machine's frame). */
    mathutil_mtxA_sq_from_mtx(car_mtx);
    mathutil_scratch()->mtxa[0][3] = car_pos.x;
    mathutil_scratch()->mtxa[1][3] = car_pos.y;
    mathutil_scratch()->mtxa[2][3] = car_pos.z;
    effect->rot_x = (s16)(effect->rot_x + effect->rot_vel_x);
    effect->rot_y = (s16)(effect->rot_y + effect->rot_vel_y);
    effect->scale = effect->scale + 0.01f * (effect->scale_target - effect->scale);
    mathutil_mtxA_rotate_y(effect->rot_y);
    mathutil_mtxA_rotate_x(effect->rot_x);
    offset.x = 0.0f;
    offset.y = 0.0f;
    offset.z = -effect->scale;
    mathutil_mtxA_tf_point(&offset, &effect->pos);
    if (!hold) {
        effect->arc_ctrl.x += effect->arc_ctrl_vel.x;
        effect->arc_ctrl.y += effect->arc_ctrl_vel.y;
        effect->arc_ctrl.z += effect->arc_ctrl_vel.z;
    }
    life = (f32)effect->life;
    if (life < 0.0f) {
        life = 0.0f;
    } else if (life > 15.0f) {
        life = 15.0f;
    }
    effect->arc_brightness = 0.5f * life;
    /* Fade the colour during the last 20 frames. */
    if (effect->life < 20 && !hold) {
        fade = 1.0f - (1.0f + -0.05f * (f32)effect->life);
        effect->color_r = effect->color_r * fade;
        effect->color_g = effect->color_g * fade;
        effect->color_b = effect->color_b * fade;
    }
    /* Dim or kill the arc when the machine moves away from the anchor. */
    if (!hold) {
        dx = car_pos.x - effect->arc_anchor.x;
        dy = car_pos.y - effect->arc_anchor.y;
        dz = car_pos.z - effect->arc_anchor.z;
        dist = mathutil_sqrt(ppc_len2(dx, dy, dz));
        if (dist > 50.0f) {
            effect->active = EFFECT_DYING;
        } else if (dist > 10.0f) {
            k = 1.0f - 0.025f * (dist - 10.0f);
            effect->color_r = effect->color_r * k;
            effect->color_g = effect->color_g * k;
            effect->color_b = effect->color_b * k;
        }
    }
}

/* Queues effect_orbit_arc_draw_node into the ordering table (at the machine's position) when the effect is
 * in the view (radius 4). */
/* @orig main_rel 0x0005EB08 */
void effect_orbit_arc_draw(Effect* effect) {
    FontOrderNode* entry;
    EffectOrderNode* node;
    Vec car_pos;

    car_get_pos(effect->car_index, &car_pos);
    mathutil_mtxA_from_mtxB();
    if (view_frustum_test_sphere(&effect->pos, 4.0f)) {
        entry = sprite_order_bucket_pos(&car_pos);
        node = sprite_work_alloc(sizeof(EffectOrderNode));
        if (node != NULL) {
            node->node.draw = effect_orbit_arc_draw_node;
            node->effect = effect;
            sprite_order_insert(entry, node);
        }
    }
}

/* Draws a kind-16 arc: a line strip of 16 vertices (additive, life * 2 + 3 wide, at most arc_width_max)
 * along a curve from the machine point (car.c main_rel 0x867CC; anchored: arc_anchor) - leaving towards
 * arc_ctrl - to the effect, arriving along arc_end_dir; the 14 inner vertices are jittered by up to
 * 0.25 (anchored: 0.1 of the arc's length). The brightness is arc_brightness^2 * 0.45 * (0.2..1). Then a
 * glow point at both ends (efcmdl model EFFECT_GLOW_POINT_MODEL), and anchored a flare quad (model
 * EFFECT_FLARE_MODEL) at the machine point. */
/* @orig main_rel 0x0005EB98 */
static void effect_orbit_arc_draw_node(FontOrderNode* order_node) {
    EffectOrderNode* node = (EffectOrderNode*)order_node;
    Effect* effect;
    GmaModel* model;
    AvLineVertex* vtx;
    f64 jitter_anchored;
    f32 dist;
    f32 brightness;
    f32 r;
    f32 g;
    f32 b;
    f32 slope;
    f32 grow;
    f32 t;
    f32 px;
    f32 py;
    f32 pz;
    f32 jitter;
    f32 glow_radius;
    f32 glow;
    f32 radius;
    s32 n;
    s32 width;
    GXColor color;
    Vec car_point;
    Vec anchor;
    Vec end;
    Vec start;
    Vec dir;
    PtclPutPoint point;
    PtclPutQuad quad;
    Mtx car_mtx;
    AvLineVertex vtxs[16];

    effect = node->effect;
    car_get_orientation(effect->car_index, car_mtx); /* (not used) */
    car_get_effect_point(effect->car_index, &car_point);
    if (effect->arc_mode == EFFECT_ARC_ANCHORED) {
        anchor = effect->arc_anchor;
    } else {
        anchor = car_point;
    }
    end = anchor;
    start = effect->pos;
    dir.x = start.x - end.x;
    dir.y = start.y - end.y;
    dir.z = start.z - end.z;
    dist = mathutil_sqrt(ppc_len2(dir.x, dir.y, dir.z));

    /* line colour */
    brightness = effect->arc_brightness * (0.45f * effect->arc_brightness) * (0.2f + 0.8f * effect_rand_unit());
    if (brightness > 1.0f) {
        r = 255.0f * effect->color_r;
        g = 255.0f * effect->color_g;
        b = 255.0f * effect->color_b;
    } else {
        r = 255.0f * (effect->color_r * brightness);
        g = 255.0f * (effect->color_g * brightness);
        b = 255.0f * (effect->color_b * brightness);
    }
    color.r = effect_quantize_u8(r);
    color.g = effect_quantize_u8(g);
    color.b = effect_quantize_u8(b);
    color.a = 0xFF;

    /* the curve: leaves the start point towards arc_ctrl, arrives along arc_end_dir */
    dir.x = effect->arc_ctrl.x - end.x;
    dir.y = effect->arc_ctrl.y - end.y;
    dir.z = effect->arc_ctrl.z - end.z;
    slope = -2.0f * effect->arc_brightness;
    grow = 1.0f + effect->arc_brightness;
    mathutil_vec_normalize_len(&dir);
    dir.x = dir.x * grow;
    dir.y = dir.y * grow;
    dir.z = dir.z * grow;
    jitter_anchored = 0.1 * dist;
    s_orbit_arc_curve_x[0].value = end.x;
    s_orbit_arc_curve_x[0].tangent_in = dir.x;
    s_orbit_arc_curve_x[0].tangent_out = dir.x;
    s_orbit_arc_curve_x[1].value = start.x;
    s_orbit_arc_curve_x[1].tangent_in = effect->arc_end_dir.x * slope;
    s_orbit_arc_curve_x[1].tangent_out = effect->arc_end_dir.x * slope;
    s_orbit_arc_curve_y[0].value = end.y;
    s_orbit_arc_curve_y[0].tangent_in = dir.y;
    s_orbit_arc_curve_y[0].tangent_out = dir.y;
    s_orbit_arc_curve_y[1].value = start.y;
    s_orbit_arc_curve_y[1].tangent_in = effect->arc_end_dir.y * slope;
    s_orbit_arc_curve_y[1].tangent_out = effect->arc_end_dir.y * slope;
    s_orbit_arc_curve_z[0].value = end.z;
    s_orbit_arc_curve_z[0].tangent_in = dir.z;
    s_orbit_arc_curve_z[0].tangent_out = dir.z;
    s_orbit_arc_curve_z[1].value = start.z;
    s_orbit_arc_curve_z[1].tangent_in = effect->arc_end_dir.z * slope;
    s_orbit_arc_curve_z[1].tangent_out = effect->arc_end_dir.z * slope;

    /* the line strip: samples at times 1/16 .. 14/16 */
    vtxs[0].pos = end;
    vtxs[0].color = color;
    vtx = &vtxs[1];
    for (n = 14; n > 0; n--, vtx++) {
        t = 1.0f - (f32)(n + 1) * 0.0625f;
        px = anim_curve_eval(2, s_orbit_arc_curve_x, t);
        py = anim_curve_eval(2, s_orbit_arc_curve_y, t);
        pz = anim_curve_eval(2, s_orbit_arc_curve_z, t);
        if (effect->arc_mode == EFFECT_ARC_ANCHORED) {
            jitter = (f32)jitter_anchored;
        } else {
            jitter = 0.25f;
        }
        vtx->pos.x = px + jitter * (effect_rand_unit() - 0.5f);
        vtx->pos.y = py + jitter * (effect_rand_unit() - 0.5f);
        vtx->pos.z = pz + jitter * (effect_rand_unit() - 0.5f);
        vtx->color = color;
    }
    vtx->pos = start;
    vtx->color = color;
    width = effect->life * 2 + 3;
    if (width > effect->arc_width_max) {
        avline_set_width((u8)effect->arc_width_max);
    } else {
        avline_set_width((u8)width);
    }
    avline_set_blend_mode(GX_BM_BLEND, GX_BL_ONE, GX_BL_ONE, GX_LO_CLEAR);
    mathutil_mtxA_from_mtxB();
    avline_draw_strip_vtx(16, vtxs);

    /* the glow points at both ends */
    glow_radius = 0.25f * effect->arc_brightness;
    glow = 255.0f * ((0.125f + 0.5f * glow_radius) * (1.0f + effect_rand_unit()));
    radius = 1.0f + glow_radius;
    model = g_efcmdl_gma->models[EFFECT_GLOW_POINT_MODEL].model;
    effect_glow_point_gx_setup(model);
    memset(&point, 0, sizeof(point));
    point.color.r = effect_quantize_u8(glow * effect->color_r);
    point.color.g = effect_quantize_u8(glow * effect->color_g);
    point.color.b = effect_quantize_u8(glow * effect->color_b);
    point.color.a = 0xFF;
    effect_draw_glow_point(&point, model, &start, radius);
    effect_draw_glow_point(&point, model, &end, radius);

    /* anchored: the flare at the machine point */
    if (effect->arc_mode == EFFECT_ARC_ANCHORED) {
        model = g_efcmdl_gma->models[EFFECT_FLARE_MODEL].model;
        mathutil_mtxA_from_mtxB_translate(&car_point);
        mathutil_mtxA_sq_from_rotate_y(effect->rot_y);
        mathutil_mtxA_rotate_x(effect->rot_x);
        memset(&quad, 0, sizeof(quad));
        mathutil_mtxA_to_mtx(quad.mtx);
        quad.size = 0.70710677f * (2.5f * effect->scale);
        effect_rand(); /* (the original draws a random number here and does not use it) */
        quad.color.r = (u8)(s32)(255.0f * effect->color_r);
        quad.color.g = (u8)(s32)(255.0f * effect->color_g);
        quad.color.b = (u8)(s32)(255.0f * effect->color_b);
        quad.color.a = 0xFF;
        quad.cull_radius = quad.size;
        ptclput_put_quad(&quad, model);
    }
}

/* Kind 16 free: nothing to free. */
/* @orig main_rel 0x0005F5C4 */
void effect_orbit_arc_free(Effect* effect) { (void)effect; }

/* ---- kind 17: an orange flare circling a machine point ------------------------------------------ */

/* Life 18..33 frames unless the template sets one. */
/* @orig main_rel 0x0005F5C8 */
void effect_flare_init(Effect* effect) {
    if (effect->life == 0) {
        effect->life = (s32)(60.0f * (0.3f + 0.25f * effect_rand_unit()));
    }
}

/* Holds its life (and spin) while EFFECT_FLAG_HOLD and the machine's flag 0x08000000 are set; else the
 * spin decays and the flag is cleared for good. Circles the machine (3 behind it while a camera follows
 * the machine and camera.c main_rel 0x6EC0 / 0x725C accept that camera) at half `scale` in the direction
 * rot_y, rot_x; brightness 0.5 * life; flickers orange (0.8..1), a fifth as bright on background 6, fades
 * out during the last 20 frames. */
/* @orig main_rel 0x0005F654 */
void effect_flare_update(Effect* effect) {
    Car* car;
    f32 b;
    f32 fade;
    Vec car_pos;
    Vec p;
    Vec offset;
    Mtx car_mtx;

    if (((u32)car_get_flags3(effect->car_index) & CAR_FLAG3_PIT) && (effect->flags & EFFECT_FLAG_HOLD)) {
        effect->life++;
    } else {
        effect->rot_vel_x = (s16)(s32)((f32)effect->rot_vel_x * 0.98f);
        effect->rot_vel_y = (s16)(s32)((f32)effect->rot_vel_y * 0.98f);
        effect->flags &= ~EFFECT_FLAG_HOLD;
    }
    car = car_get(effect->car_index);
    car_get_pos(effect->car_index, &car_pos);
    car_get_orientation(effect->car_index, car_mtx);
    mathutil_mtxA_sq_from_mtx(car_mtx);
    mathutil_scratch()->mtxa[0][3] = car_pos.x;
    mathutil_scratch()->mtxa[1][3] = car_pos.y;
    mathutil_scratch()->mtxa[2][3] = car_pos.z;
    if (car->camera_index != -1 && camera_is_chase_view((u8)car->camera_index) != 0 &&
        camera_get_zoom((u8)car->camera_index) == 0) {
        p.x = 0.0f;
        p.y = 0.0f;
        p.z = -3.0f;
        mathutil_mtxA_tf_point(&p, &p);
        mathutil_scratch()->mtxa[0][3] = p.x;
        mathutil_scratch()->mtxa[1][3] = p.y;
        mathutil_scratch()->mtxa[2][3] = p.z;
    }
    effect->rot_x = (s16)(effect->rot_x + effect->rot_vel_x);
    effect->rot_y = (s16)(effect->rot_y + effect->rot_vel_y);
    mathutil_mtxA_rotate_y(effect->rot_y);
    mathutil_mtxA_rotate_x(effect->rot_x);
    offset.x = 0.0f;
    offset.y = 0.0f;
    offset.z = (f32)(0.5 * -effect->scale);
    mathutil_mtxA_tf_point(&offset, &effect->pos);
    effect->arc_brightness = 0.5f * (f32)effect->life;
    b = 0.8f + 0.2f * effect_rand_unit();
    effect->color_r = (255.0f * (0.5f * (1.0f + b))) / 255.0f;
    effect->color_g = (85.0f * b) / 255.0f;
    effect->color_b = 0.0f;
    if (g_bg_work.bg_id == 6) {
        effect->color_r = effect->color_r * 0.2f;
        effect->color_g = effect->color_g * 0.2f;
        effect->color_b = effect->color_b * 0.2f;
    }
    if (effect->life < 20) {
        fade = 1.0f - (1.0f + -0.05f * (f32)effect->life);
        effect->color_r = effect->color_r * fade;
        effect->color_g = effect->color_g * fade;
        effect->color_b = effect->color_b * fade;
    }
}

/* Queues the flare quad (efcmdl model EFFECT_FLARE_MODEL, `scale` wide, in its colour) at the machine
 * point (car.c main_rel 0x867CC) turned by rot_y, rot_x, then draws a glow point at the effect (radius
 * 1 + 0.1 * brightness). Not drawn while the machine's model state (SelMachineModel.model_slot) is 3 or more
 * and no camera follows the machine. */
/* @orig main_rel 0x0005F9B8 */
void effect_flare_draw(Effect* effect) {
    SelMachineModel* machine_model;
    Car* car;
    GmaModel* model;
    s32 model_state;
    f32 glow_radius;
    f32 glow;
    f32 radius;
    Vec car_point;
    Vec pos;
    PtclPutQuad quad;
    PtclPutPoint point;

    car_get_effect_point(effect->car_index, &car_point);
    machine_model = car_model_get((s8)effect->car_index);
    model_state = machine_model->model_slot;
    car = car_get(effect->car_index);
    if (model_state >= 3 && car->camera_index == -1) {
        return;
    }
    pos = effect->pos;
    model = g_efcmdl_gma->models[EFFECT_FLARE_MODEL].model;
    mathutil_mtxA_from_mtxB_translate(&car_point);
    mathutil_mtxA_sq_from_rotate_y(effect->rot_y);
    mathutil_mtxA_rotate_x(effect->rot_x);
    memset(&quad, 0, sizeof(quad));
    mathutil_mtxA_to_mtx(quad.mtx);
    quad.size = 0.70710677f * effect->scale;
    quad.color.r = (u8)(s32)(255.0f * effect->color_r);
    quad.color.g = (u8)(s32)(255.0f * effect->color_g);
    quad.color.a = 0xFF;
    quad.color.b = (u8)(s32)(255.0f * effect->color_b);
    quad.cull_radius = quad.size;
    ptclput_put_quad(&quad, model);

    glow_radius = 0.1f * effect->arc_brightness;
    glow = 255.0f * ((0.125f + 0.5f * glow_radius) * (1.0f + effect_rand_unit()));
    radius = 1.0f + glow_radius;
    model = g_efcmdl_gma->models[EFFECT_GLOW_POINT_MODEL].model;
    effect_glow_point_gx_setup(model);
    memset(&point, 0, sizeof(point));
    point.color.r = effect_quantize_u8(glow * effect->color_r);
    point.color.g = effect_quantize_u8(glow * effect->color_g);
    point.color.b = effect_quantize_u8(glow * effect->color_b);
    point.color.a = 0xFF;
    effect_draw_glow_point(&point, model, &pos, radius);
}

/* Kind 17 free: nothing to free. */
/* @orig main_rel 0x0005FE24 */
void effect_flare_free(Effect* effect) { (void)effect; }

/* ---- kind 18: a model quad at a machine point (drawn through the ordering table) ---------------- */

/* Kind 18 init: nothing. */
/* @orig main_rel 0x0005FE28 */
void effect_emergency_init(Effect* effect) { (void)effect; }

/* Kind 18 update: nothing. */
/* @orig main_rel 0x0005FE2C */
void effect_emergency_update(Effect* effect) { (void)effect; }

/* Queues effect_emergency_draw_node into the ordering table (at the machine's position) when the effect is
 * in the view (radius `scale`). */
/* @orig main_rel 0x0005FE30 */
void effect_emergency_draw(Effect* effect) {
    FontOrderNode* entry;
    EffectOrderNode* node;
    Vec car_pos;

    car_get_pos(effect->car_index, &car_pos);
    mathutil_mtxA_from_mtxB();
    if (view_frustum_test_sphere_display(&effect->pos, effect->scale)) {
        entry = sprite_order_bucket_pos(&car_pos);
        node = sprite_work_alloc(sizeof(EffectOrderNode));
        if (node != NULL) {
            node->node.draw = effect_emergency_draw_node;
            node->effect = effect;
            sprite_order_insert(entry, node);
        }
    }
}

/* Queues its quad model (model_or_work, `scale` wide, in its colour) at the machine point (car.c main_rel
 * 0x867CC), turned by rot_y, rot_x. */
/* @orig main_rel 0x0005FEBC */
static void effect_emergency_draw_node(FontOrderNode* order_node) {
    EffectOrderNode* node = (EffectOrderNode*)order_node;
    Effect* effect;
    GmaModel* model;
    f32 size;
    Vec car_point;
    PtclPutQuad quad;

    effect = node->effect;
    car_get_effect_point(effect->car_index, &car_point);
    model = effect->model_or_work;
    mathutil_mtxA_from_mtxB_translate(&car_point);
    mathutil_mtxA_sq_from_identity();
    mathutil_mtxA_rotate_y(effect->rot_y);
    mathutil_mtxA_rotate_x(effect->rot_x);
    memset(&quad, 0, sizeof(quad));
    mathutil_mtxA_to_mtx(quad.mtx);
    size = 0.70710677f * effect->scale;
    quad.size = size;
    quad.color.r = (u8)(s32)(255.0f * effect->color_r);
    quad.color.g = (u8)(s32)(255.0f * effect->color_g);
    quad.color.a = 0xFF;
    quad.color.b = (u8)(s32)(255.0f * effect->color_b);
    quad.cull_radius = size;
    ptclput_put_quad(&quad, model);
}

/* Kind 18 free: nothing to free. */
/* @orig main_rel 0x0005FFAC */
void effect_emergency_free(Effect* effect) { (void)effect; }

/* ---- kind 19: a lightning bolt (bg_lig.c) -------------------------------------------------------- *
 * Two background models stand vertically between pos and the height of bolt_end, facing the camera: a
 * flash model (LIG_EFF_THUNDER_E1..E4) and a core model (LIG_EFF_THUNDER_C2 / C3). */

/* Flash for 6..10 frames, then fade for 24..30 more (life); a random flash model; a 0xA0-byte block in
 * owner_or_work (not used). */
/* @orig main_rel 0x0005FFB0 */
void effect_bolt_init(Effect* effect) {
    s_bolt_fade_frames = 30;
    s_bolt_flash_frames = 8;
    effect->bolt_flash = (s32)((f32)s_bolt_flash_frames * (0.8f + 0.5f * effect_rand_unit()));
    effect->life = (s32)((f32)effect->bolt_flash + (f32)s_bolt_fade_frames * (0.8f + 0.2f * effect_rand_unit()));
    effect->owner_or_work = alloc_malloc(g_main_heap, 0xA0, "effect.c", 4692);
    effect->bolt_frame = (s16)(effect_rand() % 4);
}

/* Kind 19 free: frees the block effect_bolt_init allocated (owner_or_work). */
/* @orig main_rel 0x00060170 */
void effect_bolt_free(Effect* effect) {
    if (effect->owner_or_work != NULL) {
        alloc_free(g_main_heap, effect->owner_or_work, "effect.c", 4705);
    }
}

/* During the flash the bolt moves (0.98 of the velocity kept) at brightness 2; afterwards the brightness
 * is the part of the fade that is left. */
/* @orig main_rel 0x000601B4 */
void effect_bolt_update(Effect* effect) {
    effect->bolt_flash--;
    if (effect->bolt_flash > 0) {
        effect->vel.x *= 0.98f;
        effect->vel.y *= 0.98f;
        effect->vel.z *= 0.98f;
        effect->pos.x += effect->vel.x;
        effect->pos.y += effect->vel.y;
        effect->pos.z += effect->vel.z;
        effect->arc_brightness = 2.0f;
    } else {
        effect->arc_brightness = (f32)effect->life / (f32)s_bolt_fade_frames;
    }
}

/* The background model entry called `name` (background.c main_rel 0x9CE1C, exact match), its texture
 * loaded into GX_TEXMAP0; prints "nodeNULL" when there is none (inlined twice by effect_bolt_draw). */
static inline GmaModel* effect_bolt_load_model(const char* name) {
    GmaModelEntry* entry;

    entry = bg_find_model(name, 1);
    if (entry == NULL) {
        print_puts("nodeNULL");
        /* port: the original goes on and reads the model pointer from address 0 */
        PORT_NOTE("kind 19: a missing bolt model is not drawn");
        return NULL;
    }
    gxutil_load_tex_obj(entry->model->tex_objs, GX_TEXMAP0);
    return entry->model;
}

/* Draws the bolt's two models at the middle of pos and (pos.x, bolt_end.y, pos.z), turned to face the
 * camera about the vertical axis and rolled by bolt_roll, without depth updates, alpha half the
 * brightness (at most 1): the flash model (changed every other frame during the flash) scaled by
 * 0.0186 * the bolt's length * scale, then the core model scaled by `scale`. */
/* @orig main_rel 0x0006028C */
void effect_bolt_draw(Effect* effect) {
    GmaModel* model;
    const char* name;
    f32 len;
    f32 s;
    f32 alpha;
    s16 rot_y;
    s16 rot_x;
    s16 rot_z;
    Vec top;
    Vec bottom;
    Vec d;
    Vec from;
    Vec to;
    Vec mid;

    top = effect->pos;
    bottom = effect->bolt_end;
    bottom.x = top.x;
    bottom.z = top.z;
    d.x = top.x - bottom.x;
    d.y = top.y - bottom.y;
    d.z = top.z - bottom.z;
    mathutil_sqrt(ppc_len2(d.x, d.y, d.z)); /* (not used) */

    /* the flash */
    if (effect->bolt_flash > 0 && !(effect->bolt_flash & 1)) {
        effect->bolt_frame = (s16)(effect_rand() % 4);
    }
    switch (effect->bolt_frame) {
        case 0:
            name = "LIG_EFF_THUNDER_E1";
            break;
        case 1:
            name = "LIG_EFF_THUNDER_E2";
            break;
        case 2:
            name = "LIG_EFF_THUNDER_E3";
            break;
        default:
            name = "LIG_EFF_THUNDER_E4";
            break;
    }
    model = effect_bolt_load_model(name);
    if (model == NULL) {
        return;
    }
    to = bottom;
    from = top;
    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_to_euler_yxz(&rot_y, &rot_x, &rot_z);
    mid.x = 0.5f * (to.x + from.x);
    mid.y = 0.5f * (to.y + from.y);
    mid.z = 0.5f * (to.z + from.z);
    len = mathutil_sqrt(ppc_len2(to.x - from.x, to.y - from.y, to.z - from.z));
    mathutil_mtxA_from_mtxB_translate(&mid);
    mathutil_mtxA_rotate_y((s16)-rot_y);
    mathutil_mtxA_rotate_z((s16)((s32)(4096.0f * effect->bolt_roll) - 0x1000));
    objput_set_z_mode(1, GX_LEQUAL, 0);
    s = (f32)(0.01 * (1.86f * (effect->scale * len)));
    mathutil_mtxA_scale_s(s);
    objput_set_model_scale(s);
    gxutil_load_mtxa();
    alpha = 0.5f * effect->arc_brightness;
    if (alpha > 1.0f) {
        objput_set_alpha(1.0f);
    } else {
        objput_set_alpha(alpha);
    }
    objput_draw_model_sorted(model);
    objput_set_z_mode(1, GX_LEQUAL, 1);

    /* the core */
    model = effect_bolt_load_model(effect->bolt_core != 0 ? "LIG_EFF_THUNDER_C3" : "LIG_EFF_THUNDER_C2");
    if (model == NULL) {
        return;
    }
    to = bottom;
    from = top;
    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_to_euler_yxz(&rot_y, &rot_x, &rot_z);
    mid.x = 0.5f * (to.x + from.x);
    mid.y = 0.5f * (to.y + from.y);
    mid.z = 0.5f * (to.z + from.z);
    mathutil_sqrt(ppc_len2(to.x - from.x, to.y - from.y, to.z - from.z)); /* (not used) */
    mathutil_mtxA_from_mtxB_translate(&mid);
    mathutil_mtxA_rotate_y((s16)-rot_y);
    mathutil_mtxA_rotate_z((s16)((s32)(4096.0f * effect->bolt_roll) - 0x1000));
    objput_set_z_mode(1, GX_LEQUAL, 0);
    mathutil_mtxA_scale_s(effect->scale);
    objput_set_model_scale(effect->scale);
    gxutil_load_mtxa();
    alpha = 0.5f * effect->arc_brightness;
    if (alpha > 1.0f) {
        objput_set_alpha(1.0f);
    } else {
        objput_set_alpha(alpha);
    }
    objput_draw_model_sorted(model);
    objput_set_z_mode(1, GX_LEQUAL, 1);
}

/* ---- kind 20: a tumbling chip drifting down ------------------------------------------------------ */

/* Life 210..270 frames unless the template sets one; size 0.02..0.04 unless set; random orientation. */
/* @orig main_rel 0x00060734 */
void effect_leaf_init(Effect* effect) {
    if (effect->life == 0) {
        effect->life = (s32)(210.0 + 60.0f * effect_rand_unit());
    }
    effect->unk_0E = 0;
    if (0.0f == effect->scale) {
        effect->scale = (f32)(0.02 + 0.02 * effect_rand_unit());
    }
    effect->rot_x = (s16)effect_rand();
    effect->rot_y = (s16)effect_rand();
    effect->rot_z = (s16)effect_rand();
}

/* Dies when more than 200 effects of kinds 15 and 20 were updated this frame or when the camera does
 * not see it (camera.c main_rel 0x66B8). Drifts along s_effect_fall_dir (0.003), loses part of its
 * velocity along its own up axis (more the slower it is: 0.141 * speed - 0.7, limited to -0.7..-0.03)
 * and 4 % of the rest, and tumbles with its velocity. */
/* @orig main_rel 0x00060880 */
void effect_leaf_update(Effect* effect) {
    Vec* fall_dir;
    f64 k;
    f32 speed;
    f32 dot;
    f32 push;
    f32 spin;
    Vec up;

    fall_dir = s_effect_fall_dir_ptr;
    s_update_count_a++;
    if (s_update_count_a > 200) {
        effect->active = EFFECT_DYING;
    }
    if (camera_test_sphere(&effect->pos, 4.0f) == 0) {
        effect->active = EFFECT_DYING;
    }
    effect->vel.x = (f32)(effect->vel.x + 0.003 * fall_dir->x);
    effect->vel.y = (f32)(effect->vel.y + 0.003 * fall_dir->y);
    effect->vel.z = (f32)(effect->vel.z + 0.003 * fall_dir->z);
    mathutil_mtxA_from_rotate_y(effect->rot_y);
    mathutil_mtxA_rotate_x(effect->rot_x);
    mathutil_mtxA_rotate_z(effect->rot_z);
    up.x = 0.0f;
    up.y = 1.0f;
    up.z = 0.0f;
    mathutil_mtxA_tf_vec(&up, &up);
    speed = mathutil_sqrt(ppc_len2(effect->vel.x, effect->vel.y, effect->vel.z));
    k = 0.141 * speed - 0.7f;
    if (k < -0.7f) {
        k = -0.7f;
    } else if (k > -0.03f) {
        k = -0.03f;
    }
    dot = ppc_dot3(up.x, up.y, up.z, effect->vel.x, effect->vel.y, effect->vel.z);
    push = (f32)k * dot;
    effect->vel.x = effect->vel.x + up.x * push;
    effect->vel.y = effect->vel.y + up.y * push;
    effect->vel.z = effect->vel.z + up.z * push;
    effect->vel.x *= 0.96f;
    effect->vel.y *= 0.96f;
    effect->vel.z *= 0.96f;
    effect->pos.x += effect->vel.x;
    effect->pos.y += effect->vel.y;
    effect->pos.z += effect->vel.z;
    spin = 512.0f / (10.0f * effect->scale);
    effect->rot_vel_x = (s16)(effect->rot_vel_x + (s32)(spin * (effect->vel.x + effect->vel.y)));
    effect->rot_vel_y = (s16)(effect->rot_vel_y + (s32)(spin * (effect->vel.y + effect->vel.z)));
    effect->rot_vel_z = (s16)(effect->rot_vel_z + (s32)(spin * (effect->vel.z + effect->vel.x)));
    effect->rot_vel_x = (s16)(effect->rot_vel_x - (effect->rot_vel_x >> 5));
    effect->rot_vel_y = (s16)(effect->rot_vel_y - (effect->rot_vel_y >> 5));
    effect->rot_vel_z = (s16)(effect->rot_vel_z - (effect->rot_vel_z >> 5));
    effect->rot_x = (s16)(effect->rot_x + effect->rot_vel_x);
    effect->rot_y = (s16)(effect->rot_y + effect->rot_vel_y);
    effect->rot_z = (s16)(effect->rot_z + effect->rot_vel_z);
}

/* Draws its model (model_or_work, scaled by `scale`), fading out during its last 12 frames. */
/* @orig main_rel 0x00060B80 */
void effect_leaf_draw(Effect* effect) {
    f32 alpha;

    alpha = 1.0f;
    mathutil_mtxA_from_mtxB_translate(&effect->pos);
    mathutil_mtxA_rotate_y(effect->rot_y);
    mathutil_mtxA_rotate_x(effect->rot_x);
    mathutil_mtxA_rotate_z(effect->rot_z);
    /* (the original tests alpha < 0 here - returning - and compares it with 1 without using the result) */
    mathutil_mtxA_scale_s(effect->scale);
    objput_set_model_scale(effect->scale);
    if (effect->life < 12) {
        alpha = alpha * ((1.0f / 12.0f) * (f32)effect->life);
    }
    if (alpha < 1.0) {
        objput_set_alpha(alpha);
        objput_draw_model_if_visible(effect->model_or_work);
    } else {
        objput_draw_model_sorted_if_visible(effect->model_or_work);
    }
}

/* Kind 20 free: nothing to free. */
/* @orig main_rel 0x00060C70 */
void effect_leaf_free(Effect* effect) { (void)effect; }

/* ---- kind 21: a glow riding on a machine, shrinking ---------------------------------------------- */

/* Kind 21 init: the size starts at 5. */
/* @orig main_rel 0x00060C74 */
void effect_hitmark_init(Effect* effect) { effect->scale = 5.0f; }

/* Kind 21 free: nothing to free. */
/* @orig main_rel 0x00060C84 */
void effect_hitmark_free(Effect* effect) { (void)effect; }

/* Sits on its point of the machine (car_local_pos), brightness 0.5 * life, shrinks by 0.3 per frame
 * while its size is positive. */
/* @orig main_rel 0x00060C88 */
void effect_hitmark_update(Effect* effect) {
    Vec car_pos;

    car_get_pos(effect->car_index, &car_pos);
    car_get_orientation(effect->car_index, g_mtxa);
    mathutil_scratch()->mtxa[0][3] = car_pos.x;
    mathutil_scratch()->mtxa[1][3] = car_pos.y;
    mathutil_scratch()->mtxa[2][3] = car_pos.z;
    mathutil_mtxA_tf_point(&effect->car_local_pos, &effect->pos);
    effect->arc_brightness = 0.5f * (f32)effect->life;
    if (effect->scale > 0.0f) {
        effect->scale = (f32)(effect->scale - 0.3);
    }
}

/* Draws its model (model_or_work) at the effect, upright in the view (matrix B's rotation), scaled by
 * 0.16..0.2 * `scale`, in its colour times (0.125 + brightness / 16) * (1..2), without depth updates. */
/* @orig main_rel 0x00060D54 */
void effect_hitmark_draw(Effect* effect) {
    GmaModel* model;
    f32 rand_glow;
    f32 rand_size;
    f32 glow;
    f32 s;
    f32 r;
    f32 g;
    f32 b;
    PtclPutQuad quad;

    rand_glow = effect_rand_unit();
    rand_size = effect_rand_unit();
    model = effect->model_or_work;
    glow = (0.125f + 0.25f * (0.25f * effect->arc_brightness)) * (1.0f + rand_glow);
    s = (f32)(0.2 * (effect->scale * (0.8f + 0.2 * rand_size)));
    /* (the original fills the colour of a particle quad here and never queues it) */
    memset(&quad, 0, sizeof(quad));
    r = glow * effect->color_r;
    g = glow * effect->color_g;
    b = glow * effect->color_b;
    quad.color.r = effect_quantize_u8(r);
    quad.color.g = effect_quantize_u8(g);
    quad.color.b = effect_quantize_u8(b);
    quad.color.a = 0xFF;
    mathutil_mtxA_sq_from_mtx(mathutil_scratch()->mtxb);
    mathutil_scratch()->mtxa[0][3] = effect->pos.x;
    mathutil_scratch()->mtxa[1][3] = effect->pos.y;
    mathutil_scratch()->mtxa[2][3] = effect->pos.z;
    mathutil_mtxA_scale_s(s);
    objput_set_model_scale(s);
    objput_set_z_mode(1, GX_LEQUAL, 0);
    objput_set_color_mul(r, g, b, 1.0f);
    gxutil_load_mtxa();
    objput_draw_model(model);
    objput_set_color_mul(1.0f, 1.0f, 1.0f, 1.0f);
    objput_set_z_mode(1, GX_LEQUAL, 1);
}

/* ---- kind 22: a model quad facing the camera that slows down and fades --------------------------- */

/* Kind 22 init: nothing. */
/* @orig main_rel 0x00060F7C */
void effect_fade_quad_init(Effect* effect) { (void)effect; }

/* Kind 22 free: nothing to free. */
/* @orig main_rel 0x00060F80 */
void effect_fade_quad_free(Effect* effect) { (void)effect; }

/* Slows down (0.96 of the velocity kept), the size eases towards scale_target, fades out during the last
 * 20 frames. */
/* @orig main_rel 0x00060F84 */
void effect_fade_quad_update(Effect* effect) {
    f32 fade;

    effect->vel.x *= 0.96f;
    effect->vel.y *= 0.96f;
    effect->vel.z *= 0.96f;
    effect->pos.x += effect->vel.x;
    effect->pos.y += effect->vel.y;
    effect->pos.z += effect->vel.z;
    effect->scale = (f32)(effect->scale + 0.1 * (effect->scale_target - effect->scale));
    if (effect->life < 20) {
        fade = 1.0f - (1.0f + -0.05f * (f32)effect->life);
        effect->color_r = effect->color_r * fade;
        effect->color_g = effect->color_g * fade;
        effect->color_b = effect->color_b * fade;
    }
}

/* Queues its quad model (model_or_work) in its colour facing the camera, rolled by rot_z, `scale` wide, moved
 * `scale` towards the camera when it is far enough. */
/* @orig main_rel 0x00061070 */
void effect_fade_quad_draw(Effect* effect) {
    GmaModel* model;
    f32 scale;
    f32 len;
    f32 size;
    Vec tl;
    Mtx mtx;
    PtclPutQuad quad;

    model = effect->model_or_work;
    scale = effect->scale;
    mathutil_mtxA_from_mtxB_translate(&effect->pos);
    mathutil_mtxA_sq_from_identity();
    mathutil_mtxA_rotate_z(effect->rot_z);
    tl.x = mathutil_scratch()->mtxa[0][3];
    tl.y = mathutil_scratch()->mtxa[1][3];
    tl.z = mathutil_scratch()->mtxa[2][3];
    len = mathutil_sqrt(ppc_len2(tl.x, tl.y, tl.z));
    if (len > 0.1f + scale) {
        mathutil_mtxA_to_mtx(mtx);
        mathutil_mtxA_from_scale_s((len - scale) / len);
        mathutil_mtxA_mult_right(mtx);
    }
    memset(&quad, 0, sizeof(quad));
    mathutil_mtxA_to_mtx(quad.mtx);
    size = 0.70710677f * effect->scale;
    quad.size = size;
    quad.color.r = (u8)(s32)(255.0f * effect->color_r);
    quad.color.g = (u8)(s32)(255.0f * effect->color_g);
    quad.color.a = 0xFF;
    quad.color.b = (u8)(s32)(255.0f * effect->color_b);
    quad.cull_radius = size;
    ptclput_put_quad(&quad, model);
}

/* ---- kind 23: a tumbling chip in a machine's space with a trail of its positions ----------------- */

/* Life 12..24 frames unless the template sets one; size 1..2 unless set; random orientation; allocates
 * the trail (owner_or_work). */
/* @orig main_rel 0x000611EC */
void effect_turbo_end_init(Effect* effect) {
    if (effect->life == 0) {
        effect->life = (s32)(12.0 + 12.0 * effect_rand_unit());
    }
    effect->unk_0E = 0;
    if (0.0f == effect->scale) {
        effect->scale = (f32)(1.0 + effect_rand_unit());
    }
    effect->rot_x = (s16)effect_rand();
    effect->rot_y = (s16)effect_rand();
    effect->rot_z = (s16)effect_rand();
    /* port: the original allocates EFFECT_TRAIL_NUM entries (0xF0 bytes) but effect_turbo_end_update writes
     * index EFFECT_TRAIL_NUM too; one more entry keeps that write inside the block */
    PORT_NOTE("kind 23: trail block one entry larger");
    effect->owner_or_work = alloc_malloc(g_main_heap, (EFFECT_TRAIL_NUM + 1) * sizeof(Vec), "effect.c", 5491);
}

/* Drifts along s_effect_fall_dir (0.003), loses 90 % of its velocity along its own up axis and 5 % of
 * the rest, tumbles with its velocity; writes its position into the trail (index 0..20, wrapping) and
 * counts the entries up to EFFECT_TRAIL_NUM (nothing reads the trail). */
/* @orig main_rel 0x00061370 */
void effect_turbo_end_update(Effect* effect) {
    Vec* fall_dir;
    Vec* trail;
    f32 dot;
    f32 push;
    f32 spin;
    Vec up;

    fall_dir = s_effect_fall_dir_ptr;
    effect->vel.x = (f32)(effect->vel.x + 0.003 * fall_dir->x);
    effect->vel.y = (f32)(effect->vel.y + 0.003 * fall_dir->y);
    effect->vel.z = (f32)(effect->vel.z + 0.003 * fall_dir->z);
    mathutil_mtxA_from_rotate_y(effect->rot_y);
    mathutil_mtxA_rotate_x(effect->rot_x);
    mathutil_mtxA_rotate_z(effect->rot_z);
    up.x = 0.0f;
    up.y = 1.0f;
    up.z = 0.0f;
    mathutil_mtxA_tf_vec(&up, &up);
    dot = ppc_dot3(up.x, up.y, up.z, effect->vel.x, effect->vel.y, effect->vel.z);
    push = -0.9f * dot;
    effect->vel.x = effect->vel.x + up.x * push;
    effect->vel.y = effect->vel.y + up.y * push;
    effect->vel.z = effect->vel.z + up.z * push;
    effect->vel.x *= 0.95f;
    effect->vel.y *= 0.95f;
    effect->vel.z *= 0.95f;
    effect->pos.x += effect->vel.x;
    effect->pos.y += effect->vel.y;
    effect->pos.z += effect->vel.z;
    spin = 512.0f / effect->scale;
    effect->rot_vel_x = (s16)(effect->rot_vel_x + (s32)(spin * (effect->vel.x + effect->vel.y)));
    effect->rot_vel_y = (s16)(effect->rot_vel_y + (s32)(spin * (effect->vel.y + effect->vel.z)));
    effect->rot_vel_z = (s16)(effect->rot_vel_z + (s32)(spin * (effect->vel.z + effect->vel.x)));
    effect->rot_vel_x = (s16)(effect->rot_vel_x - (effect->rot_vel_x >> 5));
    effect->rot_vel_y = (s16)(effect->rot_vel_y - (effect->rot_vel_y >> 5));
    effect->rot_vel_z = (s16)(effect->rot_vel_z - (effect->rot_vel_z >> 5));
    effect->rot_x = (s16)(effect->rot_x + effect->rot_vel_x);
    effect->rot_y = (s16)(effect->rot_y + effect->rot_vel_y);
    effect->rot_z = (s16)(effect->rot_z + effect->rot_vel_z);
    if (effect->trail_index > EFFECT_TRAIL_NUM) {
        effect->trail_index = 0;
    }
    trail = effect->owner_or_work;
    trail[effect->trail_index].x = effect->pos.x;
    trail[effect->trail_index].y = effect->pos.y;
    trail[effect->trail_index].z = effect->pos.z;
    effect->trail_index++;
    if (effect->trail_count < EFFECT_TRAIL_NUM) {
        effect->trail_count++;
    }
}

/* Draws its model (model_or_work, scaled by `scale`) at its position in the space of the machine car_index,
 * fading out during its last 12 frames. */
/* @orig main_rel 0x00061640 */
void effect_turbo_end_draw(Effect* effect) {
    f32 alpha;
    Vec car_pos;
    Vec p;

    alpha = 1.0f;
    car_get_pos(effect->car_index, &car_pos);
    car_get_orientation(effect->car_index, g_mtxa);
    mathutil_scratch()->mtxa[0][3] = car_pos.x;
    mathutil_scratch()->mtxa[1][3] = car_pos.y;
    mathutil_scratch()->mtxa[2][3] = car_pos.z;
    mathutil_mtxA_tf_point(&effect->pos, &p);
    mathutil_mtxA_from_mtxB_translate(&p);
    mathutil_mtxA_rotate_y(effect->rot_y);
    mathutil_mtxA_rotate_x(effect->rot_x);
    mathutil_mtxA_rotate_z(effect->rot_z);
    mathutil_mtxA_scale_s(effect->scale);
    objput_set_model_scale(effect->scale);
    if (effect->life < 12) {
        alpha = alpha * ((1.0f / 12.0f) * (f32)effect->life);
    }
    if (alpha < 1.0) {
        objput_set_alpha(alpha);
        objput_draw_model_if_visible(effect->model_or_work);
    } else {
        objput_draw_model_sorted_if_visible(effect->model_or_work);
    }
}

/* Kind 23 free: frees the position trail effect_turbo_end_init allocated (owner_or_work). */
/* @orig main_rel 0x00061760 */
void effect_turbo_end_free(Effect* effect) {
    if (effect->owner_or_work != NULL) {
        alloc_free(g_main_heap, effect->owner_or_work, "effect.c", 5825);
    }
}

/* ---- kind 24: a falling streak ------------------------------------------------------------------- */

/* Life 6..66 frames unless the template sets one; drag 0.07..0.1, easing towards 0.07..0.17. */
/* @orig main_rel 0x000617A4 */
void effect_jump_ptcl_init(Effect* effect) {
    if (effect->life == 0) {
        effect->life = (s32)(60.0f * (0.1f + effect_rand_unit()));
    }
    effect->streak_drag = 0.07f + 0.03f * effect_rand_unit();
    effect->streak_drag_target = 0.07f + 0.1f * effect_rand_unit();
}

/* Falls (gravity 0.004 per frame), loses streak_drag of its velocity, eases its drag and size, fades out
 * during its last 15 frames. */
/* @orig main_rel 0x000618B8 */
void effect_jump_ptcl_update(Effect* effect) {
    f32 keep;
    f32 fade;

    effect->vel.y += -0.004f;
    keep = 1.0f - effect->streak_drag;
    effect->vel.x *= keep;
    effect->vel.y *= keep;
    effect->vel.z *= keep;
    effect->pos.x += effect->vel.x;
    effect->pos.y += effect->vel.y;
    effect->pos.z += effect->vel.z;
    effect->streak_drag += 0.05f * (effect->streak_drag_target - effect->streak_drag);
    effect->scale += 0.2f * (effect->scale_target - effect->scale);
    if (effect->life < 15.0) {
        fade = 1.0f - 1.0f / (f32)(effect->life + 1);
        effect->color_r *= fade;
        effect->color_g *= fade;
        effect->color_b *= fade;
    }
}

/* Queues its quad model (model_or_work) in view space from the previous position to the current one,
 * lengthened by 0.6 * scale at both ends, 2 * scale wide (as effect_streak_draw, without the extension
 * of the previous position); when it did not move on the screen it faces the camera. Only when it is in
 * the view and both ends are in front of the camera. */
/* @orig main_rel 0x000619E4 */
void effect_jump_ptcl_draw(Effect* effect) {
    GmaModel* model;
    f32 scale;
    f32 size;
    f32 ext;
    f32 len;
    f32 dx;
    f32 dy;
    f32 dz;
    s16 rot_y;
    s16 rot_x;
    Vec dir;
    Vec mid;
    Vec from;
    Vec to;
    PtclPutQuad quad;

    model = effect->model_or_work;
    memset(&quad, 0, sizeof(quad));
    scale = effect->scale;
    mathutil_mtxA_from_mtx(effect_lc_work()->view);
    mathutil_mtxA_tf_point(&effect->prev_pos, &from);
    mathutil_mtxA_from_mtxB();
    if (view_frustum_test_sphere_display(&effect->pos, effect->scale) == 0) {
        return;
    }
    mathutil_mtxA_tf_point(&effect->pos, &to);
    if (to.z < 0.0f && from.z < 0.0f) {
        dir.x = to.x - from.x;
        dir.y = to.y - from.y;
        size = effect->scale;
        /* No screen-space motion: face the camera. */
        if (0.0f == dir.x && 0.0f == dir.y) {
            mathutil_mtxA_translate(&effect->pos);
            mathutil_mtxA_sq_from_identity();
        } else {
            /* Extend both ends along the screen-space direction. */
            dir.z = 0.0f;
            mathutil_vec_normalize_len(&dir);
            ext = scale * 0.6f;
            from.x = from.x - dir.x * ext;
            to.x = to.x + dir.x * ext;
            from.y = from.y - dir.y * ext;
            to.y = to.y + dir.y * ext;
            dx = to.x - from.x;
            dy = to.y - from.y;
            dz = to.z - from.z;
            mid.x = 0.5f * (to.x + from.x);
            mid.y = 0.5f * (to.y + from.y);
            mid.z = 0.5f * (to.z + from.z);
            len = mathutil_sqrt(ppc_len2(dx, dy, dz));
            mathutil_ray_to_euler_xy(&to, &from, &rot_x, &rot_y);
            mathutil_mtxA_from_translate(&mid);
            mathutil_mtxA_rotate_y(rot_y);
            mathutil_mtxA_rotate_x(rot_x);
            mathutil_mtxA_scale_xyz(1.0f, 1.0f, len / scale);
            mathutil_mtxA_rotate_x(0x4000);
            mathutil_mtxA_rigid_inv_tf_tl(&dir);
            mathutil_mtxA_rotate_y(mathutil_atan2(dir.x, dir.z));
        }
        mathutil_mtxA_to_mtx(quad.mtx);
        quad.size = 2.0f * size;
        quad.color.r = (u8)(s32)(255.0f * effect->color_r);
        quad.color.g = (u8)(s32)(255.0f * effect->color_g);
        quad.color.a = 0xFF;
        quad.color.b = (u8)(s32)(255.0f * effect->color_b);
        ptclput_put_quad(&quad, model);
    }
}

/* Kind 24 free: nothing. */
/* @orig main_rel 0x00061C84 */
void effect_jump_ptcl_free(Effect* effect) { (void)effect; }

/* ---- kind 25: a heat-haze ring ------------------------------------------------------------------ *
 * The effect rides on a machine (car_local_pos, moving with vel) but keeps its position in `frame`. Each
 * screen first draws the effect's model (efcmdl EFFECT_HBOARD_PLANE_MODEL, brightness warp_strength) into a
 * 40x28 corner and copies it into an I4 texture (effect_hboard_plane_draw_mask, from effect_hboard_plane_pre_draw);
 * then it copies the screen at half resolution and draws a ring around the effect, additive, with the
 * screen copy shifted by the I4 texture (effect_hboard_plane_draw_warp, from effect_hboard_plane_draw). */

/* Model of g_efcmdl_gma drawn into the kind-25 warp image. */
#define EFFECT_HBOARD_PLANE_MODEL 38
/* The largest corner of the screen the kind-25 model is drawn into (the warp image is half as large). */
#define EFFECT_HBOARD_PLANE_MASK_WIDTH 40
#define EFFECT_HBOARD_PLANE_MASK_HEIGHT 28

static s32 effect_hboard_plane_start(Effect* effect);
static s32 effect_hboard_plane_release(Effect* effect);
static s32 effect_hboard_plane_move(Effect* effect);
static void effect_hboard_plane_draw_nothing(Effect* effect);
static void effect_hboard_plane_set_warp_gx(GXTexObj* mask_tex);

/* Kind 25 init: effect_hboard_plane_start. */
/* @orig main_rel 0x00061C88 */
void effect_hboard_plane_init(Effect* effect) { effect_hboard_plane_start(effect); }

/* Kind 25 update: effect_hboard_plane_move. */
/* @orig main_rel 0x00061CA8 */
void effect_hboard_plane_update(Effect* effect) { effect_hboard_plane_move(effect); }

/* Kind 25 draws nothing from the kind table (its passes are effect_hboard_plane_pre_draw /
 * effect_hboard_plane_draw). */
/* @orig main_rel 0x00061CC8 */
void effect_hboard_plane_table_draw(Effect* effect) { effect_hboard_plane_draw_nothing(effect); }

/* Kind 25 free: effect_hboard_plane_release. */
/* @orig main_rel 0x00061CE8 */
void effect_hboard_plane_free(Effect* effect) { effect_hboard_plane_release(effect); }

/* Allocates the work block and its 20x14 I4 image; life s_hboard_plane_life (30), warp strength 0.3, a random
 * rot_x and rot_vel_x (-2048..2048); the model EFFECT_HBOARD_PLANE_MODEL. Returns 1. */
/* @orig main_rel 0x00061D08 */
static s32 effect_hboard_plane_start(Effect* effect) {
    EffectHboardPlaneWork* work;

    effect->owner_or_work = alloc_malloc(g_main_heap, sizeof(EffectHboardPlaneWork), "effect.c", 6054);
    work = effect->owner_or_work;
    work->image = alloc_malloc(
        g_main_heap,
        GXGetTexBufferSize(EFFECT_HBOARD_PLANE_MASK_WIDTH / 2, EFFECT_HBOARD_PLANE_MASK_HEIGHT / 2, GX_TF_I4,
                           GX_FALSE, 0),
        "effect.c", 6059);
    s_hboard_plane_life = 30.0f;
    effect->life = (s32)s_hboard_plane_life;
    effect->warp_strength = 0.3f;
    effect->rot_x = (s16)effect_rand();
    effect->rot_vel_x = (s16)(s32)(4096.0f * (effect_rand_unit() - 0.5f));
    effect->model_or_work = g_efcmdl_gma->models[EFFECT_HBOARD_PLANE_MODEL].model;
    return 1;
}

/* Frees the image (one frame late: the GPU may still read it) and the work block. Returns 1. */
/* @orig main_rel 0x00061E60 */
static s32 effect_hboard_plane_release(Effect* effect) {
    EffectHboardPlaneWork* work;

    work = effect->owner_or_work;
    if (work != NULL) {
        alloc_free_delayed(g_main_heap, work->image, 1, "effect.c", 6101);
        work->image = NULL;
        alloc_free(g_main_heap, effect->owner_or_work, "effect.c", 6104);
        effect->owner_or_work = NULL;
    }
    return 1;
}

/* Only one kind-25 effect is updated per frame (a second one dies). Moves car_local_pos with vel (x and y
 * lose 2 % per frame), places the effect on the machine and expresses that position in `frame`; slows
 * the spin, grows (the growth itself grows 6 % per frame), eases warp_strength towards 1 and fades it out
 * during the last 15 frames. Returns 1. */
/* @orig main_rel 0x00061EF4 */
static s32 effect_hboard_plane_move(Effect* effect) {
    Vec car_pos;
    Mtx car_mtx;

    s_update_count_c++;
    if (s_update_count_c > 1) {
        effect->active = EFFECT_DYING;
    }
    car_get_pos(effect->car_index, &car_pos);
    car_get_orientation(effect->car_index, car_mtx);
    mathutil_mtxA_sq_from_mtx(car_mtx);
    mathutil_scratch()->mtxa[0][3] = car_pos.x;
    mathutil_scratch()->mtxa[1][3] = car_pos.y;
    mathutil_scratch()->mtxa[2][3] = car_pos.z;
    effect->vel.x *= 0.98f;
    effect->vel.y *= 0.98f;
    effect->car_local_pos.x += effect->vel.x;
    effect->car_local_pos.y += effect->vel.y;
    effect->car_local_pos.z += effect->vel.z;
    mathutil_mtxA_tf_point(&effect->car_local_pos, &effect->pos);
    mathutil_mtxA_from_mtx(effect->frame);
    mathutil_mtxA_normalize_basis();
    mathutil_mtxA_rigid_invert();
    mathutil_mtxA_tf_point(&effect->pos, &effect->pos);
    effect->rot_vel_x = (s16)(s32)(0.98f * (f32)effect->rot_vel_x);
    effect->rot_x = (s16)(effect->rot_x + effect->rot_vel_x);
    effect->scale_target *= 1.06f;
    effect->scale += effect->scale_target;
    if (effect->life > 15) {
        effect->warp_strength = effect->warp_strength + 0.1f * (1.0f - effect->warp_strength);
    } else {
        effect->warp_strength = effect->warp_strength * (1.0f - 1.0f / (f32)(effect->life + 1));
    }
    return 1;
}

/* The kind table's draw of kind 25 (effect_hboard_plane_table_draw): nothing. */
/* @orig main_rel 0x000620C4 */
static void effect_hboard_plane_draw_nothing(Effect* effect) { (void)effect; }

/* First pass: draws the model (in `frame` at pos, scale wide, flipped about x, brightness warp_strength,
 * only when in the view) into the top-left corner of the screen (at most 40x28: viewport and scissor are
 * shrunk), copies that corner at half size into the I4 image of the work block (clearing it) and restores
 * the viewport and scissor. */
/* @orig main_rel 0x000620C8 */
void effect_hboard_plane_draw_mask(Effect* effect) {
    EffectHboardPlaneWork* work;
    GmaModel* model;
    f32 strength;
    s32 width;
    s32 height;
    s32 half_width;
    s32 half_height;
    f32 viewport[6];

    work = effect->owner_or_work;
    GXGetViewportv(viewport);
    width = (s32)(viewport[2] < (f32)EFFECT_HBOARD_PLANE_MASK_WIDTH ? viewport[2]
                                                                    : (f32)EFFECT_HBOARD_PLANE_MASK_WIDTH);
    height = (s32)(viewport[3] < (f32)EFFECT_HBOARD_PLANE_MASK_HEIGHT ? viewport[3]
                                                                      : (f32)EFFECT_HBOARD_PLANE_MASK_HEIGHT);
    half_width = width >> 1;
    half_height = height >> 1;
    GXSetViewport(viewport[0], viewport[1], (f32)width, (f32)height, 0.0f, 1.0f);
    gxutil_set_scissor((u32)(s32)viewport[0], (u32)(s32)viewport[1], (u32)width, (u32)height);
    strength = effect->warp_strength;
    model = effect->model_or_work;
    mathutil_mtxA_from_mtxB_mult_mtx(effect->frame);
    mathutil_mtxA_normalize_basis();
    mathutil_mtxA_translate(&effect->pos);
    mathutil_mtxA_scale_s(effect->scale / model->radius);
    mathutil_mtxA_rotate_x(-0x8000);
    if (view_frustum_test_sphere_display(&model->center, effect->scale) != 0) {
        objput_set_z_mode(1, GX_LEQUAL, 0);
        objput_set_color_mul(strength, strength, strength, 1.0f);
        gxutil_load_mtxa();
        objput_draw_model(model);
        objput_set_z_mode(1, GX_LEQUAL, 1);
        objput_set_color_mul(1.0f, 1.0f, 1.0f, 1.0f);
    }
    gxutil_set_z_mode(GX_TRUE, GX_LEQUAL, GX_TRUE);
    gxutil_set_tex_copy_src((u16)(s32)viewport[0], (u16)(s32)viewport[1], (u16)width, (u16)height);
    gxutil_set_tex_copy_dst((u16)half_width, (u16)half_height, GX_TF_I4, GX_TRUE);
    GXCopyTex(work->image, GX_TRUE);
    GXInitTexObj(&work->tex, work->image, (u16)half_width, (u16)half_height, GX_TF_I4, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GXSetViewport(viewport[0], viewport[1], viewport[2], viewport[3], viewport[4], viewport[5]);
    gxutil_set_scissor((u32)(s32)viewport[0], (u32)(s32)viewport[1], (u32)(s32)viewport[2], (u32)(s32)viewport[3]);
}

/* The angle of the kind-25 pulse: life modulo twice s_hboard_plane_life as a fraction of a turn (inlined three
 * times by effect_hboard_plane_draw_warp). */
static inline s16 effect_hboard_plane_pulse_angle(const Effect* effect) {
    s32 period = (s32)s_hboard_plane_life * 2;

    return (s16)(s32)(65536.0f * (f32)(effect->life % period) / (f32)period);
}

/* Second pass: sets up the warp (effect_hboard_plane_set_warp_gx) and draws, in `frame` at pos, two rings of 21
 * segments (triangle strips with colour alpha only): radius r..1.5r fading in and 1.5r..3.5r fading out,
 * r growing from 0 to 5 over s_hboard_plane_life; the middle alpha pulses 180 * sin. */
/* @orig main_rel 0x00062360 */
void effect_hboard_plane_draw_warp(Effect* effect) {
    EffectHboardPlaneWork* work;
    f32 radius;
    f32 radius_mid;
    f32 radius_out;
    u8 alpha_in;
    u8 alpha_mid;
    u8 alpha_out;
    s32 i;
    f32 sin_cos[2];

    work = effect->owner_or_work;
    mathutil_mtxA_from_mtxB_mult_mtx(effect->frame);
    mathutil_mtxA_translate(&effect->pos);
    effect_hboard_plane_set_warp_gx(&work->tex);
    radius = (f32)(5.0 * (s_hboard_plane_life - (f32)effect->life) / s_hboard_plane_life);
    radius_mid = 1.5f * radius;
    radius_out = 3.5f * radius;
    /* (the inner and outer alphas are 0 * sin: the compiler dropped the products but kept the calls) */
    alpha_in = (u8)(s32)(0.0f * mathutil_sin(effect_hboard_plane_pulse_angle(effect)));
    alpha_mid = (u8)(s32)(180.0f * mathutil_sin(effect_hboard_plane_pulse_angle(effect)));
    alpha_out = (u8)(s32)(0.0f * mathutil_sin(effect_hboard_plane_pulse_angle(effect)));
    gxutil_nop();
    gxutil_set_vtx_desc_direct((1u << GX_VA_POS) | (1u << GX_VA_CLR0));
    gxutil_set_z_mode(GX_TRUE, GX_ALWAYS, GX_FALSE);
    GXLoadPosMtxImm(mathutil_scratch()->mtxa, GX_PNMTX0);
    GXBegin(GX_TRIANGLESTRIP, GX_VTXFMT0, 42);
    for (i = 0; i <= 20; i++) {
        mathutil_sin_cos_v((s16)((i << 16) / 20), sin_cos);
        GXPosition3f32(0.0f + radius * sin_cos[1], 0.0f + radius * sin_cos[0], 0.0f);
        GXColor4u8(0, 0, 0, alpha_in);
        GXPosition3f32(0.0f + radius_mid * sin_cos[1], 0.0f + radius_mid * sin_cos[0], 0.0f);
        GXColor4u8(0, 0, 0, alpha_mid);
    }
    GXBegin(GX_TRIANGLESTRIP, GX_VTXFMT0, 42);
    for (i = 0; i <= 20; i++) {
        mathutil_sin_cos_v((s16)((i << 16) / 20), sin_cos);
        GXPosition3f32(0.0f + radius_mid * sin_cos[1], 0.0f + radius_mid * sin_cos[0], 0.0f);
        GXColor4u8(0, 0, 0, alpha_mid);
        GXPosition3f32(0.0f + radius_out * sin_cos[1], 0.0f + radius_out * sin_cos[0], 0.0f);
        GXColor4u8(0, 0, 0, alpha_out);
    }
    gxutil_set_num_chans(0);
    gxutil_set_num_ind_stages(0);
    gxutil_set_tev_direct(GX_TEVSTAGE0);
}

/* The GX state of the kind-25 warp: copies the whole viewport at half size into s_hboard_plane_screen_image
 * (RGB565, texture map 0) and loads `mask_tex` as texture map 1; texture matrix 0 projects positions
 * (matrix A) onto the screen copy; texture coordinate 0 samples the screen copy, coordinate 1 the warp
 * image, which offsets coordinate 0 through indirect matrix 0 (s from t and t from s, half strength).
 * One TEV stage: the shifted screen colour with the vertex alpha, added to the screen (src alpha, one);
 * no depth test, no fog, no culling. */
/* @orig main_rel 0x00062794 */
static void effect_hboard_plane_set_warp_gx(GXTexObj* mask_tex) {
    void* image;
    s32 half_width;
    s32 half_height;
    f32 ind_mtx[2][3];
    f32 projection[7];
    f32 viewport[6];
    GXTexObj screen_tex;
    Mtx tex_mtx;

    image = s_hboard_plane_screen_image; /* port: g_boot_logo_image on the console */
    GXGetViewportv(viewport);
    half_width = (s32)viewport[2] >> 1;
    half_height = (s32)viewport[3] >> 1;
    gxutil_set_tex_copy_src((u16)(s32)viewport[0], (u16)(s32)viewport[1], (u16)(s32)viewport[2], (u16)(s32)viewport[3]);
    gxutil_set_tex_copy_dst((u16)half_width, (u16)half_height, GX_TF_RGB565, GX_TRUE);
    GXCopyTex(image, GX_FALSE);
    GXInitTexObj(&screen_tex, image, (u16)half_width, (u16)half_height, GX_TF_RGB565, GX_CLAMP, GX_CLAMP, GX_FALSE);
    gxutil_set_cull_mode(GX_CULL_NONE);
    GXGetProjectionv(projection);
    mathutil_mtxA_push();
    mathutil_mtxA_push();
    mathutil_mtxA_from_identity();
    mathutil_scratch()->mtxa[0][0] = -0.5f * projection[1];
    mathutil_scratch()->mtxa[0][2] = 0.5f + 0.5f * projection[2];
    mathutil_scratch()->mtxa[1][1] = 0.5f * projection[3];
    mathutil_scratch()->mtxa[1][2] = 0.5f + 0.5f * projection[4];
    mathutil_mtxA_to_mtx(tex_mtx);
    mathutil_mtxA_pop();
    mathutil_mtxA_mult_left(tex_mtx);
    GXLoadTexMtxImm(mathutil_scratch()->mtxa, GX_TEXMTX0, GX_MTX3x4);
    mathutil_mtxA_pop();
    ind_mtx[0][0] = 0.0f;
    ind_mtx[0][1] = 0.5f;
    ind_mtx[0][2] = 0.0f;
    ind_mtx[1][0] = 0.5f;
    ind_mtx[1][1] = 0.0f;
    ind_mtx[1][2] = 0.0f;
    gxutil_set_ind_tex_mtx(GX_ITM_0, (const f32(*)[3])ind_mtx, 0);
    gxutil_set_num_chans(1);
    gxutil_set_chan_ctrl(GX_COLOR0, GX_FALSE, GX_SRC_REG, GX_SRC_REG, GX_LIGHT_NULL, GX_DF_NONE, GX_AF_NONE);
    gxutil_set_chan_ctrl(GX_ALPHA0, GX_FALSE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHT_NULL, GX_DF_NONE, GX_AF_NONE);
    gxutil_load_tex_obj(&screen_tex, GX_TEXMAP0);
    gxutil_load_tex_obj(mask_tex, GX_TEXMAP1);
    gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX3x4, GX_TG_POS, GX_TEXMTX0, GX_FALSE, GX_PTIDENTITY);
    gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    gxutil_set_tev_swap_mode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_TEXC);
    gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_RASA);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_z_mode(GX_TRUE, GX_ALWAYS, GX_FALSE);
    gxutil_enable_fog(0);
    gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_ONE, GX_LO_CLEAR);
    gxutil_set_tex_coord_gen(GX_TEXCOORD1, GX_TG_MTX3x4, GX_TG_POS, GX_TEXMTX0, GX_FALSE, GX_PTIDENTITY);
    gxutil_set_ind_tex_order(GX_INDTEXSTAGE0, GX_TEXCOORD1, GX_TEXMAP1);
    gxutil_set_tev_indirect(GX_TEVSTAGE0, GX_INDTEXSTAGE0, GX_ITF_8, GX_ITB_NONE, GX_ITM_0, GX_ITW_OFF, GX_ITW_OFF,
                            GX_FALSE, GX_FALSE, GX_ITBA_OFF);
    gxutil_set_num_tev_stages(1);
    gxutil_set_num_tex_gens(2);
    gxutil_set_num_ind_stages(1);
}

/* ---- kind 26: a tumbling chip drifting along s_effect_fall_dir, drawn as a quad ---------------- */

/* Distance from `a` to `b` (inlined by effect_water_draw). */
static inline f32 effect_distance(const Vec* a, const Vec* b) {
    f32 dx = a->x - b->x;
    f32 dy = a->y - b->y;
    f32 dz = a->z - b->z;

    return mathutil_sqrt(ppc_len2(dx, dy, dz));
}

/* Life 30..90 frames unless the template sets one; size 0.05..0.2 unless set; random orientation. */
/* @orig main_rel 0x00062AF8 */
void effect_water_init(Effect* effect) {
    f32 size;

    if (effect->life == 0) {
        effect->life = (s32)(30.0 + 60.0f * effect_rand_unit());
    }
    effect->unk_0E = 0;
    if (0.0f == effect->scale) {
        size = (f32)(0.02 + 0.02 * effect_rand_unit());
        effect->scale = (f32)(5.0f * size * (0.5 + 0.5 * effect_rand_unit()));
    }
    effect->rot_x = (s16)effect_rand();
    effect->rot_y = (s16)effect_rand();
    effect->rot_z = (s16)effect_rand();
}

/* Dies when more than 50 kind-26 effects were updated this frame or when the camera does not see it
 * (camera.c main_rel 0x66B8, radius 1). Drifts along s_effect_fall_dir (0.03), loses 6 % of its velocity
 * and tumbles with it (like kind 20). */
/* @orig main_rel 0x00062C84 */
void effect_water_update(Effect* effect) {
    Vec* fall_dir;
    f32 spin;

    fall_dir = s_effect_fall_dir_ptr;
    s_update_count_d++;
    if (s_update_count_d > 50) {
        effect->active = EFFECT_DYING;
    }
    if (camera_test_sphere(&effect->pos, 1.0f) == 0) {
        effect->active = EFFECT_DYING;
    }
    effect->vel.x = (f32)(effect->vel.x + 0.03 * fall_dir->x);
    effect->vel.y = (f32)(effect->vel.y + 0.03 * fall_dir->y);
    effect->vel.z = (f32)(effect->vel.z + 0.03 * fall_dir->z);
    effect->vel.x *= 0.94f;
    effect->vel.y *= 0.94f;
    effect->vel.z *= 0.94f;
    effect->pos.x += effect->vel.x;
    effect->pos.y += effect->vel.y;
    effect->pos.z += effect->vel.z;
    spin = 512.0f / (10.0f * effect->scale);
    effect->rot_vel_x = (s16)(effect->rot_vel_x + (s32)(spin * (effect->vel.x + effect->vel.y)));
    effect->rot_vel_y = (s16)(effect->rot_vel_y + (s32)(spin * (effect->vel.y + effect->vel.z)));
    effect->rot_vel_z = (s16)(effect->rot_vel_z + (s32)(spin * (effect->vel.z + effect->vel.x)));
    effect->rot_vel_x = (s16)(effect->rot_vel_x - (effect->rot_vel_x >> 5));
    effect->rot_vel_y = (s16)(effect->rot_vel_y - (effect->rot_vel_y >> 5));
    effect->rot_vel_z = (s16)(effect->rot_vel_z - (effect->rot_vel_z >> 5));
    effect->rot_x = (s16)(effect->rot_x + effect->rot_vel_x);
    effect->rot_y = (s16)(effect->rot_y + effect->rot_vel_y);
    effect->rot_z = (s16)(effect->rot_z + effect->rot_vel_z);
}

/* Queues its quad model (model_or_work) in view space with its orientation, scale * 0.7 large. Not drawn within 5
 * of the nearest camera (camera.c main_rel 0x681C, all camera_get_view_num() cameras), faded closer than 20; fades
 * out during its last 12 frames. */
/* @orig main_rel 0x00062E9C */
void effect_water_draw(Effect* effect) {
    f32 alpha;
    f32 near_fade;
    u32 i;
    u8 camera_count;
    Vec camera_pos;
    Vec view_pos;
    PtclPutQuad quad;

    alpha = 1.0f;
    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_tf_point(&effect->pos, &view_pos);
    mathutil_mtxA_from_translate(&view_pos);
    mathutil_mtxA_rotate_y(effect->rot_y);
    mathutil_mtxA_rotate_x(effect->rot_x);
    mathutil_mtxA_rotate_z(effect->rot_z);
    camera_count = camera_get_view_num();
    camera_get_eye(0, &camera_pos);
    near_fade = effect_distance(&effect->pos, &camera_pos);
    for (i = 1; i < camera_count; i++) {
        camera_get_eye((u8)i, &camera_pos);
        if (near_fade >= effect_distance(&effect->pos, &camera_pos)) {
            near_fade = effect_distance(&effect->pos, &camera_pos);
        }
    }
    if (near_fade <= 5.0) {
        return;
    }
    if (near_fade < 20.0f) {
        near_fade = near_fade / 20.0f;
    } else {
        near_fade = 1.0f;
    }
    memset(&quad, 0, sizeof(quad));
    mathutil_mtxA_to_mtx(quad.mtx);
    quad.size = 0.70710677f * effect->scale;
    if (effect->life < 12) {
        alpha = alpha * ((1.0f / 12.0f) * (f32)effect->life);
    }
    quad.color.r = (u8)(s32)(near_fade * (255.0f * effect->color_r * alpha));
    quad.color.g = (u8)(s32)(near_fade * (255.0f * effect->color_g * alpha));
    quad.color.a = (u8)(s32)(255.0f * near_fade);
    quad.cull_radius = quad.size;
    quad.color.b = (u8)(s32)(near_fade * (255.0f * effect->color_b * alpha));
    ptclput_put_quad(&quad, effect->model_or_work);
}

/* Kind 26 free: nothing. */
/* @orig main_rel 0x0006312C */
void effect_water_free(Effect* effect) { (void)effect; }

/* ---- kind 27: a rolling quad that falls (like kind 13) ------------------------------------------- */

/* Kind 27 init: the roll starts at 0. */
/* @orig main_rel 0x00063130 */
void effect_water_smoke_init(Effect* effect) { effect->roll = 0; }

/* Dies when more than 150 effects of kinds 13, 27 and 29 were updated this frame or when the camera does
 * not see it (radius `scale`). Loses `drag` of its velocity, falls 0.08 per frame and drifts 0.001 along
 * x, eases its drag and size, rolls by roll_speed and fades with 1 - 1 / (life + 1). */
/* @orig main_rel 0x0006313C */
void effect_water_smoke_update(Effect* effect) {
    f32 keep;
    f32 fade;

    effect->active = EFFECT_RUNNING;
    s_update_count_b++;
    if (s_update_count_b > 150) {
        effect->active = EFFECT_DYING;
    }
    if (camera_test_sphere(&effect->pos, effect->scale) == 0) {
        effect->active = EFFECT_DYING;
    }
    keep = 1.0f - effect->drag;
    effect->vel.x *= keep;
    effect->vel.y *= keep;
    effect->vel.z *= keep;
    effect->vel.y += -0.08f;
    effect->vel.x += 0.001f;
    effect->pos.x += effect->vel.x;
    effect->pos.y += effect->vel.y;
    effect->pos.z += effect->vel.z;
    effect->drag += 0.05f * (effect->drag_target - effect->drag);
    effect->scale += 0.01f * (effect->scale_target - effect->scale);
    effect->roll = (s16)(effect->roll + effect->roll_speed);
    fade = 1.0f - 1.0f / (f32)(effect->life + 1);
    effect->color_r *= fade;
    effect->color_g *= fade;
    effect->color_b *= fade;
}

/* Queues its quad model (model_or_work) facing the camera, rolled by `roll`, scale * 0.7 large, opaque. */
/* @orig main_rel 0x000632D4 */
void effect_water_smoke_draw(Effect* effect) {
    GmaModel* model;
    Vec view_pos;
    PtclPutQuad quad;

    model = effect->model_or_work;
    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_tf_point(&effect->pos, &view_pos);
    mathutil_mtxA_from_translate(&view_pos);
    mathutil_mtxA_rotate_z(effect->roll);
    memset(&quad, 0, sizeof(quad));
    mathutil_mtxA_to_mtx(quad.mtx);
    quad.size = 0.70710677f * effect->scale;
    quad.color.r = (u8)(s32)(255.0f * effect->color_r);
    quad.color.g = (u8)(s32)(255.0f * effect->color_g);
    quad.color.a = 0xFF;
    quad.cull_radius = quad.size;
    quad.color.b = (u8)(s32)(255.0f * effect->color_b);
    ptclput_put_quad(&quad, model);
}

/* Kind 27 free: nothing. */
/* @orig main_rel 0x000633BC */
void effect_water_smoke_free(Effect* effect) { (void)effect; }

/* ---- kind 28: a glow spinning about a machine point, with a motion-blur trail per screen ----------- *
 * Its position is car_local_pos turned by rot_y / rot_x in the machine's space (car.c main_rel 0x862D4 /
 * 0x8645C). Each screen keeps EFFECT_BLUR_NUM view-space positions in owner_or_work (two new ones per drawn
 * frame: the position and the half-way position seen through the half-way view matrix); the glow points of
 * the trail are drawn from effect_spin_atk_draw_node. */

static void effect_spin_atk_draw_node(FontOrderNode* order_node);

/* The model whose texture the kind-28 glow points use (the kind-8 puff model). */
#define EFFECT_SPIN_ATK_POINT_MODEL EFFECT_RSTART_E3SCN_PTCLFRAG_MODEL

/* Life 12..24 frames unless the template sets one; placed on the machine. */
/* @orig main_rel 0x000633C0 */
void effect_spin_atk_init(Effect* effect) {
    Vec car_pos;
    Vec local_pos;
    Mtx car_mtx;

    if (effect->life == 0) {
        effect->life = (s32)(60.0f * (0.2f + 0.2f * effect_rand_unit()));
    }
    car_get_pos(effect->car_index, &car_pos);
    car_get_transform(effect->car_index, car_mtx);
    mathutil_mtxA_sq_from_mtx(car_mtx);
    mathutil_scratch()->mtxa[0][3] = car_pos.x;
    mathutil_scratch()->mtxa[1][3] = car_pos.y;
    mathutil_scratch()->mtxa[2][3] = car_pos.z;
    local_pos = effect->car_local_pos;
    mathutil_mtxA_tf_point(&local_pos, &effect->pos);
    effect->prev_pos = effect->pos;
}

/* Kind 28 free: nothing. */
/* @orig main_rel 0x00063514 */
void effect_spin_atk_free(Effect* effect) { (void)effect; }

/* After a camera cut (effect_draw): empties the blur trails of all screens (every entry = pos). */
/* @orig main_rel 0x00063518 */
void effect_spin_atk_reset_blur(Effect* effect) {
    Vec* trail;
    u32 i;

    effect->blur_count = 0;
    effect->blur_head_0 = 0;
    effect->blur_head_1 = 0;
    effect->blur_head_2 = 0;
    effect->blur_head_3 = 0;
    effect->prev_pos = effect->pos;
    trail = effect->owner_or_work;
    for (i = 0; i < (u32)(camera_get_view_num() * EFFECT_BLUR_NUM); i++) {
        *trail = effect->pos;
        trail++;
    }
}

/* While EFFECT_FLAG_BLUR_HOLD is set and the machine has CAR_FLAG_SPIN_ATTACK or CAR_FLAG_SIDE_ATTACK the life holds;
 * otherwise the spin slows (2 % per frame) and the flag is cleared. Spins about the machine point; the
 * brightness follows the life; the colour flickers orange-red (k = 0.8..1: 0.5 * (1 + k), 0.53 * k,
 * 0.53 * k) and fades out during the last 30 frames. */
/* @orig main_rel 0x000635BC */
void effect_spin_atk_update(Effect* effect) {
    u32 car_flags;
    f32 k;
    f32 green_blue;
    f32 fade;
    Vec car_pos;
    Vec local_pos;
    Mtx car_mtx;

    car_flags = car_get_flags(effect->car_index);
    if (((car_flags & CAR_FLAG_SPIN_ATTACK) || (car_flags & CAR_FLAG_SIDE_ATTACK)) &&
        (effect->flags & EFFECT_FLAG_BLUR_HOLD)) {
        effect->life++;
    } else {
        effect->rot_vel_x = (s16)(s32)((f32)effect->rot_vel_x * 0.98f);
        effect->rot_vel_y = (s16)(s32)((f32)effect->rot_vel_y * 0.98f);
        effect->flags &= ~EFFECT_FLAG_BLUR_HOLD;
    }
    car_get_pos(effect->car_index, &car_pos);
    car_get_transform(effect->car_index, car_mtx);
    mathutil_mtxA_sq_from_mtx(car_mtx);
    mathutil_scratch()->mtxa[0][3] = car_pos.x;
    mathutil_scratch()->mtxa[1][3] = car_pos.y;
    mathutil_scratch()->mtxa[2][3] = car_pos.z;
    effect->rot_y = (s16)(effect->rot_y + effect->rot_vel_y);
    effect->rot_x = (s16)(effect->rot_x + effect->rot_vel_x);
    mathutil_mtxA_rotate_y(effect->rot_y);
    mathutil_mtxA_rotate_x(effect->rot_x);
    local_pos = effect->car_local_pos;
    mathutil_mtxA_tf_point(&local_pos, &effect->pos);
    effect->arc_brightness = 0.5f * (f32)effect->life;
    k = 0.8f + 0.2f * effect_rand_unit();
    green_blue = 136.0f * k / 255.0f;
    effect->color_r = 255.0f * (0.5f * (1.0f + k)) / 255.0f;
    effect->color_g = green_blue;
    effect->color_b = green_blue;
    if (effect->life < 30) {
        fade = 1.0f - (1.0f + -0.03f * (f32)effect->life);
        effect->color_r *= fade;
        effect->color_g *= fade;
        effect->color_b *= fade;
    }
}

/* Queues effect_spin_atk_draw_node into the ordering table at the machine's position when the machine is in
 * the view (radius 6). */
/* @orig main_rel 0x00063858 */
void effect_spin_atk_draw(Effect* effect) {
    FontOrderNode* entry;
    EffectOrderNode* node;
    Vec car_pos;

    car_get_pos(effect->car_index, &car_pos);
    mathutil_mtxA_from_mtxB();
    if (view_frustum_test_sphere(&car_pos, 6.0f)) {
        entry = sprite_order_bucket_pos(&car_pos);
        node = sprite_work_alloc(sizeof(EffectOrderNode));
        if (node != NULL) {
            node->node.draw = effect_spin_atk_draw_node;
            node->effect = effect;
            sprite_order_insert(entry, node);
        }
    }
}

/* Draws the blur trail of the current screen (camera_get_current_view). Unless the game is paused (main_rel 0x3F164)
 * it first stores two new entries at the screen's head - the position in view space (entry head + 1) and
 * the half-way position between prev_pos and pos through the half-way view matrix (between g_lc_work's
 * view and matrix B; entry head) - and moves the head on by 2 (blur_count grows by 2 up to
 * EFFECT_BLUR_NUM). Then it draws blur_count glow points (texture of efcmdl model EFFECT_SPIN_ATK_POINT_MODEL,
 * as the kind-16 glow points) from the head on: 0.1 + 0.08 * arc_brightness large, brightness
 * 255 * (0.125 + 0.05 * arc_brightness) * (1..2), times the colour; on the machine's own view (camera.c
 * main_rel 0x725C gives 0 and main_rel 0x707C the machine) 0.4 times as large and 1.5 times as bright. */
/* @orig main_rel 0x000638E8 */
static void effect_spin_atk_draw_node(FontOrderNode* order_node) {
    EffectOrderNode* node = (EffectOrderNode*)order_node;
    Effect* effect;
    Vec* trail;
    Vec* entry;
    GmaModel* model;
    s32 own_view;
    s16 head;
    s16 index;
    u32 i;
    u8 screen;
    f32 t;
    f32 size;
    f32 bright;
    f32 len;
    f32 tl_x;
    f32 tl_y;
    f32 tl_z;
    Vec machine_point;
    Vec mid;
    Vec view_pos;
    PtclPutPoint point;
    Mtx tmp;
    Mtx view_mtx;

    effect = node->effect;
    if (camera_get_zoom(camera_get_current_view()) == 0 && camera_is_car_watched((u8)effect->car_index) != 0) {
        own_view = 1;
    } else {
        own_view = 0;
    }
    /* (the machine point 0x4A0 is fetched but not used) */
    car_get_effect_point(effect->car_index, &machine_point);
    if (game_is_race_over_dup() != 0) {
        /* paused: draw the trail as it is, from the entry before the head */
        switch (camera_get_current_view()) {
            case 0:
                index = (s16)((effect->blur_head_0 - 1) % EFFECT_BLUR_NUM);
                break;
            case 1:
                index = (s16)((effect->blur_head_1 - 1) % EFFECT_BLUR_NUM);
                break;
            case 2:
                index = (s16)((effect->blur_head_2 - 1) % EFFECT_BLUR_NUM);
                break;
            case 3:
                index = (s16)((effect->blur_head_3 - 1) % EFFECT_BLUR_NUM);
                break;
            default:
                index = (s16)((effect->blur_head_0 - 1) % EFFECT_BLUR_NUM);
                break;
        }
        /* port: the heads are 0, 2, 4 or 6, so with head 0 (every fourth drawn frame) the signed remainder is
         * -1 and the console's first point reads the 12 bytes in front of the screen's trail (for screen 1
         * the heap block header in front of the kind-1 work block it shares, out of bounds natively); the
         * port starts at the newest entry of the screen's trail, entry 7. */
        PORT_NOTE("kind 28: a paused blur trail with head 0 starts at entry 7 instead of entry -1");
        if (index < 0) {
            index += EFFECT_BLUR_NUM;
        }
    } else {
        switch (camera_get_current_view()) {
            case 0:
                head = effect->blur_head_0;
                break;
            case 1:
                head = effect->blur_head_1;
                break;
            case 2:
                head = effect->blur_head_2;
                break;
            case 3:
                head = effect->blur_head_3;
                break;
            default:
                head = effect->blur_head_0;
                break;
        }
        trail = effect->owner_or_work;
        entry = &trail[camera_get_current_view() * EFFECT_BLUR_NUM + head];
        mathutil_mtxA_from_mtxB();
        mathutil_mtxA_tf_point(&effect->pos, &entry[1]);
        mid.x = (f32)(0.5 * (effect->pos.x + effect->prev_pos.x));
        mid.y = (f32)(0.5 * (effect->pos.y + effect->prev_pos.y));
        mid.z = (f32)(0.5 * (effect->pos.z + effect->prev_pos.z));
        tl_x = (f32)(0.5 * (mathutil_scratch()->mtxb[0][3] + effect_lc_work()->view[0][3]));
        tl_y = (f32)(0.5 * (mathutil_scratch()->mtxb[1][3] + effect_lc_work()->view[1][3]));
        tl_z = (f32)(0.5 * (mathutil_scratch()->mtxb[2][3] + effect_lc_work()->view[2][3]));
        mathutil_mtx_slerp_sq(effect_lc_work()->view, mathutil_scratch()->mtxb, view_mtx, 0.5f);
        view_mtx[0][3] = tl_x;
        view_mtx[1][3] = tl_y;
        view_mtx[2][3] = tl_z;
        mathutil_mtxA_from_mtx(view_mtx);
        mathutil_mtxA_tf_point(&mid, entry);
        if (effect->blur_count < EFFECT_BLUR_NUM) {
            effect->blur_count += 2;
            index = (s16)((head + 2) % EFFECT_BLUR_NUM);
        } else {
            effect->blur_count = EFFECT_BLUR_NUM;
            index = (s16)((head + 2) % EFFECT_BLUR_NUM);
        }
        switch (camera_get_current_view()) {
            case 0:
                effect->blur_head_0 = index;
                break;
            case 1:
                effect->blur_head_1 = index;
                break;
            case 2:
                effect->blur_head_2 = index;
                break;
            case 3:
                effect->blur_head_3 = index;
                break;
            default:
                effect->blur_head_0 = index;
                break;
        }
    }
    for (i = 0; i < (u32)effect->blur_count; i++) {
        trail = effect->owner_or_work;
        screen = camera_get_current_view();
        model = g_efcmdl_gma->models[EFFECT_SPIN_ATK_POINT_MODEL].model;
        /* (sic: i / blur_count is an integer division, always 0) */
        t = 0.1f * effect->arc_brightness * (1.0f - (f32)(i / (u32)effect->blur_count));
        size = 0.1f + 0.8f * t;
        bright =
            255.0f * ((0.125f + 0.5f * t) * (1.0f + effect_rand_unit())) * (1.0f - (f32)(i / (u32)effect->blur_count));
        entry = &trail[screen * EFFECT_BLUR_NUM + index];
        if (own_view != 0) {
            size = size * 0.4f;
            bright = bright * 1.5f;
        }
        effect_glow_point_gx_setup(model);
        memset(&point, 0, sizeof(point));
        point.color.r = effect_quantize_u8(bright * effect->color_r);
        point.color.g = effect_quantize_u8(bright * effect->color_g);
        point.color.a = 0xFF;
        point.color.b = effect_quantize_u8(bright * effect->color_b);
        view_pos = *entry;
        mathutil_mtxA_sq_from_identity();
        mathutil_scratch()->mtxa[0][3] = view_pos.x;
        mathutil_scratch()->mtxa[1][3] = view_pos.y;
        mathutil_scratch()->mtxa[2][3] = view_pos.z;
        if (view_frustum_test_sphere(&model->center, size)) {
            len = mathutil_sqrt(ppc_len2(view_pos.x, view_pos.y, view_pos.z));
            if (len > 0.1f + size) {
                mathutil_mtxA_to_mtx(tmp);
                mathutil_mtxA_from_scale_s((len - size) / len);
                mathutil_mtxA_mult_right(tmp);
            }
            point.pos = model->center;
            point.radius = 0.70710677f * size;
            point.angle = 0;
            ptclput_draw_point(&point);
        }
        index = (s16)((index + 1) % EFFECT_BLUR_NUM);
    }
}

/* ---- kind 29: a rolling puff model that rises, faded by its size on the screen -------------------- */

static void effect_break_smoke_draw_node(FontOrderNode* order_node);

/* Kind 29 init: the roll starts at 0. */
/* @orig main_rel 0x00064098 */
void effect_break_smoke_init(Effect* effect) { effect->roll = 0; }

/* Dies when more than 150 effects of kinds 13, 27 and 29 were updated this frame or when the camera does
 * not see it (radius `scale`). Loses `drag` of its velocity (and of its roll speed), rises 0.008 per frame
 * (0.004 with EFFECT_FLAG_SLOW_RISE) and drifts 0.001 along x, rolls, eases its drag and size; fades in
 * over 220 frames when scale_target is above 50, else over 70 (the colour is multiplied by life / 220 or
 * life / 70 every frame while the life is below that). */
/* @orig main_rel 0x000640A4 */
void effect_break_smoke_update(Effect* effect) {
    f32 keep;
    f32 fade;

    effect->active = EFFECT_RUNNING;
    s_update_count_b++;
    if (s_update_count_b > 150) {
        effect->active = EFFECT_DYING;
    }
    if (camera_test_sphere(&effect->pos, effect->scale) == 0) {
        effect->active = EFFECT_DYING;
    }
    keep = 1.0f - effect->drag;
    effect->vel.x *= keep;
    effect->vel.y *= keep;
    effect->vel.z *= keep;
    effect->roll_speed = (s16)(s32)((f32)effect->roll_speed * keep);
    if (!(effect->flags & EFFECT_FLAG_SLOW_RISE)) {
        effect->vel.y += 0.008f;
    } else {
        effect->vel.y += 0.004f;
    }
    effect->vel.x += 0.001f;
    effect->pos.x += effect->vel.x;
    effect->pos.y += effect->vel.y;
    effect->pos.z += effect->vel.z;
    effect->roll = (s16)(effect->roll + effect->roll_speed);
    effect->drag += 0.05f * (effect->drag_target - effect->drag);
    effect->scale += 0.01f * (effect->scale_target - effect->scale);
    if (effect->scale_target > 50.0f) {
        if (effect->life < 220) {
            fade = 0.0045454544f * (f32)effect->life; /* 1 / 220 */
        } else {
            fade = 1.0f;
        }
    } else {
        if (effect->life < 70) {
            fade = 0.0142857144f * (f32)effect->life; /* 1 / 70 */
        } else {
            fade = 1.0f;
        }
    }
    effect->color_r *= fade;
    effect->color_g *= fade;
    effect->color_b *= fade;
}

/* Queues effect_break_smoke_draw_node into the ordering table at its position when it is in the view (radius
 * scale / 10). */
/* @orig main_rel 0x000642E8 */
void effect_break_smoke_draw(Effect* effect) {
    FontOrderNode* entry;
    EffectOrderNode* node;
    f32 radius;

    radius = effect->scale / 10.0f;
    mathutil_mtxA_from_mtxB();
    if (view_frustum_test_sphere_display(&effect->pos, radius)) {
        entry = sprite_order_bucket_pos(&effect->pos);
        node = sprite_work_alloc(sizeof(EffectOrderNode));
        if (node != NULL) {
            node->node.draw = effect_break_smoke_draw_node;
            node->effect = effect;
            sprite_order_insert(entry, node);
        }
    }
}

/* Draws the model (model_or_work) at scale / 10, rolled, in its colour, when in front of the camera; its size on
 * the screen (240 * diameter / (depth * tan(fovy / 2)), in pixels of a 480-line screen) must be 10..2000:
 * it fades in from 10 to 20 and out from 1000 to 2000. Moved 2 towards the camera when farther than 2.1;
 * fades out during the last 60 frames. */
/* @orig main_rel 0x00064388 */
static void effect_break_smoke_draw_node(FontOrderNode* order_node) {
    EffectOrderNode* node = (EffectOrderNode*)order_node;
    Effect* effect;
    GmaModel* model;
    f32 size;
    f32 pixels;
    f32 alpha;
    f32 len;
    Vec tl;
    Vec view_pos;
    Mtx tmp;

    effect = node->effect;
    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_tf_point(&effect->pos, &view_pos);
    size = effect->scale / 10.0f;
    model = effect->model_or_work;
    if (view_pos.z > -1.1920929e-07f) {
        return;
    }
    pixels = 240.0f * (2.0f * model->radius * size) / (-view_pos.z * prog_get_tan_half_fovy());
    alpha = 1.0f;
    if (pixels < 10.0f) {
        return;
    }
    if (pixels < 20.0f) {
        alpha = alpha * ((pixels - 10.0f) / 10.0f);
    }
    if (pixels > 2000.0f) {
        return;
    }
    if (pixels > 1000.0f) {
        alpha = alpha * (1.0f - (pixels - 1000.0f) / 1000.0f);
    }
    mathutil_mtxA_from_translate(&view_pos);
    tl.x = mathutil_scratch()->mtxa[0][3];
    tl.y = mathutil_scratch()->mtxa[1][3];
    tl.z = mathutil_scratch()->mtxa[2][3];
    len = mathutil_sqrt(ppc_len2(tl.x, tl.y, tl.z));
    if (len > 2.1f) {
        mathutil_mtxA_to_mtx(tmp);
        mathutil_mtxA_from_scale_s((len - 2.0f) / len);
        mathutil_mtxA_mult_right(tmp);
    }
    mathutil_mtxA_rotate_z(effect->roll);
    mathutil_mtxA_scale_s(size);
    objput_set_model_scale(size);
    objput_set_z_mode(1, GX_LEQUAL, 0);
    gxutil_load_mtxa();
    objput_set_color_mul(effect->color_r, effect->color_g, effect->color_b,
                         effect->life < 60 ? (1.0f / 60.0f) * (f32)effect->life * alpha : alpha);
    objput_draw_model(model);
    objput_set_z_mode(1, GX_LEQUAL, 1);
    objput_set_color_mul(1.0f, 1.0f, 1.0f, 1.0f);
}

/* Kind 29 free: nothing. */
/* @orig main_rel 0x000645C8 */
void effect_break_smoke_free(Effect* effect) { (void)effect; }

/* ---- kind 30: a glow wandering about a point of a machine ----------------------------------------- */

/* The game's random numbers (g_rand_seed; the original steps it inline): 0..0x7FFF. */
static inline s32 effect_game_rand(void) {
    g_rand_seed = g_rand_seed * 0x676A4B6Bu + 0x33CBu;
    return (s32)((g_rand_seed >> 16) & 0x7FFF);
}

/* Kind 30 init: nothing. */
/* @orig main_rel 0x000645CC */
void effect_break_start_ptcl_init(Effect* effect) { (void)effect; }

/* Kind 30 free: nothing. */
/* @orig main_rel 0x000645D0 */
void effect_break_start_ptcl_free(Effect* effect) { (void)effect; }

/* Moves car_local_pos 5 % of the way towards a random point of the cube 0..0.2 (g_rand_seed) and places
 * the effect there on the machine. */
/* @orig main_rel 0x000645D4 */
void effect_break_start_ptcl_update(Effect* effect) {
    Vec target;
    Vec car_pos;
    Mtx car_mtx;

    car_get_pos(effect->car_index, &car_pos);
    car_get_orientation(effect->car_index, car_mtx);
    target.x = (f32)(0.2 * ((f32)effect_game_rand() / 32767.0f));
    target.y = (f32)(0.2 * ((f32)effect_game_rand() / 32767.0f));
    target.z = (f32)(0.2 * ((f32)effect_game_rand() / 32767.0f));
    mathutil_vec_lerp(0.05f, &effect->car_local_pos, &target, &effect->car_local_pos);
    mathutil_mtxA_sq_from_mtx(car_mtx);
    mathutil_scratch()->mtxa[0][3] = car_pos.x;
    mathutil_scratch()->mtxa[1][3] = car_pos.y;
    mathutil_scratch()->mtxa[2][3] = car_pos.z;
    mathutil_mtxA_tf_point(&effect->car_local_pos, &effect->pos);
}

/* Queues its quad model (model_or_work) facing the camera, scale * 0.7 large, opaque in its colour; moved `scale`
 * towards the camera when it is farther than 0.1 + scale. */
/* @orig main_rel 0x00064760 */
void effect_break_start_ptcl_draw(Effect* effect) {
    GmaModel* model;
    f32 size;
    f32 len;
    Vec tl;
    Mtx tmp;
    PtclPutQuad quad;

    model = effect->model_or_work;
    size = effect->scale;
    mathutil_mtxA_from_mtxB_translate(&effect->pos);
    mathutil_mtxA_sq_from_identity();
    tl.x = mathutil_scratch()->mtxa[0][3];
    tl.y = mathutil_scratch()->mtxa[1][3];
    tl.z = mathutil_scratch()->mtxa[2][3];
    len = mathutil_sqrt(ppc_len2(tl.x, tl.y, tl.z));
    if (len > 0.1f + size) {
        mathutil_mtxA_to_mtx(tmp);
        mathutil_mtxA_from_scale_s((len - size) / len);
        mathutil_mtxA_mult_right(tmp);
    }
    memset(&quad, 0, sizeof(quad));
    mathutil_mtxA_to_mtx(quad.mtx);
    quad.size = 0.70710677f * effect->scale;
    quad.color.r = (u8)(s32)(255.0f * effect->color_r);
    quad.color.g = (u8)(s32)(255.0f * effect->color_g);
    quad.color.a = 0xFF;
    quad.cull_radius = quad.size;
    quad.color.b = (u8)(s32)(255.0f * effect->color_b);
    ptclput_put_quad(&quad, model);
}

/* ---- kind 31: a tumbling chip that falls onto the course and settles flat --------------------------- */

/* Kind 31 init: nothing. */
/* @orig main_rel 0x000648D4 */
void effect_break_ptcl_init(Effect* effect) { (void)effect; }

/* Kind 31 free: nothing. */
/* @orig main_rel 0x000648D8 */
void effect_break_ptcl_free(Effect* effect) { (void)effect; }

/* Loses `drag` of its velocity, falls 0.03 per frame, tumbles (the spin loses 1/32 per frame), eases its
 * drag. On a course contact (coli_course_hit from the machine's track node, main_rel 0x8C66C) it loses 2 %
 * of its velocity (4 % from size 0.04) and, unless it moved out of the surface (0.025 or more along the
 * normal), it keeps the normal and rest_offset, bounces (the velocity into the surface is reflected, then
 * 80 % kept, plus half (0.3 from size 0.04) of it again outwards) and turns its up axis 5 % towards the
 * normal (or the opposite side), slowing the spin. */
/* @orig main_rel 0x000648DC */
void effect_break_ptcl_update(Effect* effect) {
    GmaModel* model;
    f32 keep;
    f32 into;
    f32 vel_dot;
    f32 push;
    s16 old_rot_x;
    s16 old_rot_z;
    s32 node;
    f32 hit_t;
    Vec up;
    Vec side;
    Vec move;
    Vec normal;

    keep = 1.0f - effect->drag;
    effect->vel.x *= keep;
    effect->vel.y *= keep;
    effect->vel.z *= keep;
    effect->vel.y += -0.03f;
    effect->pos.x += effect->vel.x;
    effect->pos.y += effect->vel.y;
    effect->pos.z += effect->vel.z;
    effect->rot_vel_x = (s16)(effect->rot_vel_x - (effect->rot_vel_x >> 5));
    effect->rot_vel_y = (s16)(effect->rot_vel_y - (effect->rot_vel_y >> 5));
    effect->rot_vel_z = (s16)(effect->rot_vel_z - (effect->rot_vel_z >> 5));
    effect->rot_x = (s16)(effect->rot_x + effect->rot_vel_x);
    effect->rot_y = (s16)(effect->rot_y + effect->rot_vel_y);
    effect->rot_z = (s16)(effect->rot_z + effect->rot_vel_z);
    effect->drag += 0.03f * (effect->drag_target - effect->drag);
    node = car_get_track_node(effect->car_index);
    /* Nothing more without a course contact. */
    if (coli_course_hit(&effect->pos, &effect->prev_pos, &hit_t, &normal, 0x40005, &node, 1, NULL, NULL, NULL) == 0) {
        return;
    }
    move.x = effect->pos.x - effect->prev_pos.x;
    move.y = effect->pos.y - effect->prev_pos.y;
    move.z = effect->pos.z - effect->prev_pos.z;
    model = effect->model_or_work;
    if (effect->scale < 0.04) {
        effect->vel.x = (f32)(effect->vel.x * 0.98);
        effect->vel.y = (f32)(effect->vel.y * 0.98);
        effect->vel.z = (f32)(effect->vel.z * 0.98);
    } else {
        effect->vel.x = (f32)(effect->vel.x * 0.96);
        effect->vel.y = (f32)(effect->vel.y * 0.96);
        effect->vel.z = (f32)(effect->vel.z * 0.96);
    }
    /* The movement along the normal: nothing more when it moved out of the surface (0.025 or more). */
    into = ppc_dot3(normal.x, normal.y, normal.z, move.x, move.y, move.z);
    if (!(into < 0.025)) {
        return;
    }
    effect->contact_normal = normal;
    effect->rest_offset = model->radius * effect->scale - into;
    /* Velocity into the surface: that part is taken out, 80 % of the rest kept, then a share of it added
     * outwards. */
    vel_dot = ppc_dot3(effect->vel.x, effect->vel.y, effect->vel.z, normal.x, normal.y, normal.z);
    if (vel_dot < 0.0) {
        push = (f32)(vel_dot * -1.0);
        effect->vel.x = effect->vel.x + push * normal.x;
        effect->vel.y = effect->vel.y + push * normal.y;
        effect->vel.z = effect->vel.z + push * normal.z;
        effect->vel.x = (f32)(effect->vel.x * 0.8);
        effect->vel.y = (f32)(effect->vel.y * 0.8);
        effect->vel.z = (f32)(effect->vel.z * 0.8);
        /* Small particles get a larger outward push than larger ones. */
        if (effect->scale < 0.04) {
            push = push * 0.5f;
        } else {
            push = push * 0.3f;
        }
        effect->vel.x = effect->vel.x + push * normal.x;
        effect->vel.y = effect->vel.y + push * normal.y;
        effect->vel.z = effect->vel.z + push * normal.z;
    }
    /* Tilt the up axis toward the contact normal. */
    up.x = 0.0f;
    up.y = 1.0f;
    up.z = 0.0f;
    side = normal;
    mathutil_mtxA_from_rotate_y(effect->rot_y);
    mathutil_mtxA_rotate_x(effect->rot_x);
    mathutil_mtxA_rotate_z(effect->rot_z);
    mathutil_mtxA_tf_vec(&up, &up);
    /* If the up axis points away from the normal, flip the side. */
    if (up.x * normal.x + up.y * normal.y + up.z * normal.z < 0.0) {
        side.x = -side.x;
        side.y = -side.y;
        side.z = -side.z;
    }
    up.x = side.x * 0.05f + up.x * 0.95f;
    up.y = side.y * 0.05f + up.y * 0.95f;
    up.z = side.z * 0.05f + up.z * 0.95f;
    mathutil_vec_normalize_len(&up);
    /* Undo the y rotation and recompute rot_x/rot_z from the new up axis. */
    old_rot_x = effect->rot_x;
    old_rot_z = effect->rot_z;
    mathutil_mtxA_from_rotate_y((s16)-effect->rot_y);
    mathutil_mtxA_rotate_x(0);
    mathutil_mtxA_tf_vec(&up, &up);
    effect->rot_x = mathutil_atan2(up.z, up.y);
    effect->rot_z = (s16)-mathutil_atan2(up.x, mathutil_sqrt(ppc_fmadds(up.y, up.y, up.z * up.z)));
    /* Damp the spin and add the rotation change. */
    effect->rot_vel_x = (s16)(effect->rot_vel_x >> 2);
    effect->rot_vel_x = (s16)(effect->rot_vel_x + ((effect->rot_x - old_rot_x) >> 2));
    effect->rot_vel_y = (s16)(effect->rot_vel_y - (effect->rot_vel_y >> 4));
    effect->rot_vel_z = (s16)(effect->rot_vel_z >> 2);
    effect->rot_vel_z = (s16)(effect->rot_vel_z + ((effect->rot_z - old_rot_z) >> 2));
}

/* Draws its model (model_or_work, `scale`) with its orientation, rest_offset along contact_normal from pos;
 * fades out during its last 20 frames. */
/* @orig main_rel 0x00064E1C */
void effect_break_ptcl_draw(Effect* effect) {
    GmaModel* model;
    f32 size;
    Vec pos;

    pos.x = effect->pos.x + effect->rest_offset * effect->contact_normal.x;
    pos.y = effect->pos.y + effect->rest_offset * effect->contact_normal.y;
    pos.z = effect->pos.z + effect->rest_offset * effect->contact_normal.z;
    model = effect->model_or_work;
    size = effect->scale;
    mathutil_mtxA_from_mtxB_translate(&pos);
    mathutil_mtxA_rotate_y(effect->rot_y);
    mathutil_mtxA_rotate_x(effect->rot_x);
    mathutil_mtxA_rotate_z(effect->rot_z);
    mathutil_mtxA_scale_s(size);
    objput_set_model_scale(size);
    gxutil_load_mtxa();
    objput_set_alpha(effect->life < 20 ? 0.05f * (f32)effect->life : 1.0f);
    objput_draw_model_sorted(model);
}

/* ---- kind 32: a red-orange flare circling a machine point (like kind 17) ---------------------------- */

static void effect_break_ball_draw_node(FontOrderNode* order_node);

/* Life 18..33 frames unless the template sets one. */
/* @orig main_rel 0x00064F2C */
void effect_break_ball_init(Effect* effect) {
    if (effect->life == 0) {
        effect->life = (s32)(60.0f * (0.3f + 0.25f * effect_rand_unit()));
    }
}

/* The spin decays 2 % per frame. Circles the machine (3 behind it while a camera follows the machine and
 * camera.c main_rel 0x6EC0 / 0x725C accept that camera) at half `scale` in the direction rot_y, rot_x;
 * `scale` eases towards scale_target; brightness 0.5 * life; flickers red-orange (k = 0.8..1:
 * 0.5 * (1 + k), 0.53 * k, 0.53 * k). */
/* @orig main_rel 0x00064FB8 */
void effect_break_ball_update(Effect* effect) {
    Car* car;
    f32 k;
    f32 green_blue;
    Vec car_pos;
    Vec p;
    Vec offset;
    Mtx car_mtx;

    effect->rot_vel_x = (s16)(s32)((f32)effect->rot_vel_x * 0.98f);
    effect->rot_vel_y = (s16)(s32)((f32)effect->rot_vel_y * 0.98f);
    car = car_get(effect->car_index);
    car_get_pos(effect->car_index, &car_pos);
    car_get_orientation(effect->car_index, car_mtx);
    mathutil_mtxA_sq_from_mtx(car_mtx);
    mathutil_scratch()->mtxa[0][3] = car_pos.x;
    mathutil_scratch()->mtxa[1][3] = car_pos.y;
    mathutil_scratch()->mtxa[2][3] = car_pos.z;
    if (car->camera_index != -1 && camera_is_chase_view((u8)car->camera_index) != 0 &&
        camera_get_zoom((u8)car->camera_index) == 0) {
        p.x = 0.0f;
        p.y = 0.0f;
        p.z = -3.0f;
        mathutil_mtxA_tf_point(&p, &p);
        mathutil_scratch()->mtxa[0][3] = p.x;
        mathutil_scratch()->mtxa[1][3] = p.y;
        mathutil_scratch()->mtxa[2][3] = p.z;
    }
    effect->rot_x = (s16)(effect->rot_x + effect->rot_vel_x);
    effect->rot_y = (s16)(effect->rot_y + effect->rot_vel_y);
    mathutil_mtxA_rotate_y(effect->rot_y);
    mathutil_mtxA_rotate_x(effect->rot_x);
    offset.x = 0.0f;
    offset.y = 0.0f;
    offset.z = (f32)(0.5 * -effect->scale);
    mathutil_mtxA_tf_point(&offset, &effect->pos);
    effect->scale += 0.01f * (effect->scale_target - effect->scale);
    effect->arc_brightness = 0.5f * (f32)effect->life;
    k = 0.8f + 0.2f * effect_rand_unit();
    green_blue = (136.0f * k) / 255.0f;
    effect->color_r = (255.0f * (0.5f * (1.0f + k))) / 255.0f;
    effect->color_g = green_blue;
    effect->color_b = green_blue;
}

/* Queues effect_break_ball_draw_node into the ordering table at the machine's position when the effect is in
 * the view (radius `scale`). */
/* @orig main_rel 0x00065268 */
void effect_break_ball_draw(Effect* effect) {
    FontOrderNode* entry;
    EffectOrderNode* node;
    Vec car_pos;

    car_get_pos(effect->car_index, &car_pos);
    mathutil_mtxA_from_mtxB();
    if (view_frustum_test_sphere_display(&effect->pos, effect->scale)) {
        entry = sprite_order_bucket_pos(&car_pos);
        node = sprite_work_alloc(sizeof(EffectOrderNode));
        if (node != NULL) {
            node->node.draw = effect_break_ball_draw_node;
            node->effect = effect;
            sprite_order_insert(entry, node);
        }
    }
}

/* Queues the flare quad (efcmdl model EFFECT_FLARE_MODEL, scale * 0.7 large, opaque in its colour) at the
 * machine point (car.c main_rel 0x867CC) turned by rot_y, rot_x. Not drawn while the machine's model
 * state (SelMachineModel.model_slot) is 3 or more and no camera follows the machine. */
/* @orig main_rel 0x000652F4 */
static void effect_break_ball_draw_node(FontOrderNode* order_node) {
    EffectOrderNode* node = (EffectOrderNode*)order_node;
    Effect* effect;
    SelMachineModel* machine_model;
    Car* car;
    GmaModel* model;
    s32 model_state;
    Vec car_point;
    PtclPutQuad quad;

    effect = node->effect;
    car_get_effect_point(effect->car_index, &car_point);
    machine_model = car_model_get((s8)effect->car_index);
    model_state = machine_model->model_slot;
    car = car_get(effect->car_index);
    if (model_state >= 3 && car->camera_index == -1) {
        return;
    }
    model = g_efcmdl_gma->models[EFFECT_FLARE_MODEL].model;
    mathutil_mtxA_from_mtxB_translate(&car_point);
    mathutil_mtxA_sq_from_rotate_y(effect->rot_y);
    mathutil_mtxA_rotate_x(effect->rot_x);
    memset(&quad, 0, sizeof(quad));
    mathutil_mtxA_to_mtx(quad.mtx);
    quad.size = 0.70710677f * effect->scale;
    quad.color.r = (u8)(s32)(255.0f * effect->color_r);
    quad.color.g = (u8)(s32)(255.0f * effect->color_g);
    quad.color.a = 0xFF;
    quad.cull_radius = quad.size;
    quad.color.b = (u8)(s32)(255.0f * effect->color_b);
    ptclput_put_quad(&quad, model);
}

/* Kind 32 free: nothing. */
/* @orig main_rel 0x00065420 */
void effect_break_ball_free(Effect* effect) { (void)effect; }

/* ---- effect.c part 5: kinds 33..39 (the bombs, missiles, UFO and dirt of the machines) ----------- */

/* Model of g_efcmdl_gma whose texture the kind-33 glow points use. */
#define EFFECT_BALL_BOMB_GLOW_MODEL 21
/* Model of g_efcmdl_gma drawn by the kind-35 missiles. */
#define EFFECT_MISSILE_MODEL 10
/* Model of g_efcmdl_gma given to the smoke of kinds 35 (kind-36 puffs) and 38 (kind-29 puffs). */
#define EFFECT_BOMB_SMOKE_MODEL 41
/* Model of g_efcmdl_gma drawn by kind 38 and given to its kind-22 sparks. */
#define EFFECT_BOMB_CTRL_MODEL 45
/* Model of g_efcmdl_gma drawn by the kind-37 UFO. */
#define EFFECT_UFO_MODEL 62
/* Model of g_efcmdl_gma drawn by the kind-39 dirt (the same model as EFFECT_FLARE_MODEL). */
#define EFFECT_DIRT_MODEL 36

/* ---- kind 33 (ET_CAR_BREAK_BALL_BOMB): a flickering orange glow point that grows ------------------ */

static void effect_break_ball_bomb_draw_node(FontOrderNode* order_node);

/* Life 18..33 frames unless the template sets one. */
/* @orig main_rel 0x00065424 */
void effect_break_ball_bomb_init(Effect* effect) {
    if (effect->life == 0) {
        effect->life = (s32)(60.0f * (0.3f + 0.25f * effect_rand_unit()));
    }
}

/* Loses `drag` of its velocity (drag eases towards drag_target), moves, spins (the spin decays 2 % per
 * frame), grows by scale_target per frame; brightness 0.5 * life; flickers orange (k = 0.8..1:
 * 0.5 * (1 + k), 0.53 * k, 0) and fades out during the last 25 frames. */
/* @orig main_rel 0x000654B0 */
void effect_break_ball_bomb_update(Effect* effect) {
    f32 keep;
    f32 k;
    f32 fade;

    keep = 1.0f - effect->drag;
    effect->vel.x *= keep;
    effect->vel.y *= keep;
    effect->vel.z *= keep;
    effect->rot_vel_x = (s16)(s32)((f32)effect->rot_vel_x * 0.98f);
    effect->rot_vel_y = (s16)(s32)((f32)effect->rot_vel_y * 0.98f);
    effect->pos.x += effect->vel.x;
    effect->pos.y += effect->vel.y;
    effect->pos.z += effect->vel.z;
    effect->rot_x = (s16)(effect->rot_x + effect->rot_vel_x);
    effect->rot_y = (s16)(effect->rot_y + effect->rot_vel_y);
    effect->scale += effect->scale_target;
    effect->arc_brightness = 0.5f * (f32)effect->life;
    effect->drag += 0.03f * (effect->drag_target - effect->drag);
    k = 0.8f + 0.2f * effect_rand_unit();
    effect->color_r = (255.0f * (0.5f * (1.0f + k))) / 255.0f;
    effect->color_g = (136.0f * k) / 255.0f;
    effect->color_b = 0.0f;
    if (effect->life < 25) {
        fade = 1.0f - (1.0f + -0.04f * (f32)effect->life);
        effect->color_r *= fade;
        effect->color_g *= fade;
        effect->color_b *= fade;
    }
}

/* Queues effect_break_ball_bomb_draw_node into the ordering table at its position when it is in the view (radius
 * `scale`). */
/* @orig main_rel 0x000656C8 */
void effect_break_ball_bomb_draw(Effect* effect) {
    FontOrderNode* entry;
    EffectOrderNode* node;

    mathutil_mtxA_from_mtxB();
    if (view_frustum_test_sphere(&effect->pos, effect->scale)) {
        entry = sprite_order_bucket_pos(&effect->pos);
        node = sprite_work_alloc(sizeof(EffectOrderNode));
        if (node != NULL) {
            node->node.draw = effect_break_ball_bomb_draw_node;
            node->effect = effect;
            sprite_order_insert(entry, node);
        }
    }
}

/* Draws a glow point (texture of efcmdl model EFFECT_BALL_BOMB_GLOW_MODEL, radius 2 * scale) at the effect
 * in its colour times 255 * (0.125 + 0.05 * brightness) * (1..2, random). */
/* @orig main_rel 0x00065748 */
static void effect_break_ball_bomb_draw_node(FontOrderNode* order_node) {
    EffectOrderNode* node = (EffectOrderNode*)order_node;
    Effect* effect;
    GmaModel* model;
    f32 glow_radius;
    f32 glow;
    PtclPutPoint point;

    effect = node->effect;
    glow_radius = 0.1f * effect->arc_brightness;
    glow = 255.0f * ((0.125f + 0.5f * glow_radius) * (1.0f + effect_rand_unit()));
    model = g_efcmdl_gma->models[EFFECT_BALL_BOMB_GLOW_MODEL].model;
    effect_glow_point_gx_setup(model);
    memset(&point, 0, sizeof(point));
    point.color.r = effect_quantize_u8(glow * effect->color_r);
    point.color.g = effect_quantize_u8(glow * effect->color_g);
    point.color.b = effect_quantize_u8(glow * effect->color_b);
    point.color.a = 0xFF;
    effect_draw_glow_point(&point, model, &effect->pos, (f32)(2.0 * effect->scale));
}

/* Kind 33 free: nothing. */
/* @orig main_rel 0x00065AAC */
void effect_break_ball_bomb_free(Effect* effect) { (void)effect; }

/* ---- kind 34 (ET_CAR_BOMB_FIRE): a growing quad model turned by rot_z ----------------------------- */

/* size_factor 0 means 1. A larger size_factor multiplies scale_target and the life (the latter by
 * size_factor / 7, at least 1 and at most 1.2 times). */
/* @orig main_rel 0x00065AB0 */
void effect_bomb_fire_init(Effect* effect) {
    f32 k;

    if (effect->size_factor == 0.0f) {
        effect->size_factor = 1.0f;
    }
    if (effect->size_factor > 1.0f) {
        effect->scale_target *= effect->size_factor;
        k = effect->size_factor / 7.0f;
        effect->life = (s32)((f32)effect->life * (k < 1.0f ? 1.0f : (k > 1.2f ? 1.2f : k)));
    }
}

/* Kind 34 free: nothing. */
/* @orig main_rel 0x00065B58 */
void effect_bomb_fire_free(Effect* effect) { (void)effect; }

/* Loses 2 % of its velocity per frame and moves; grows by scale_target per frame, which shrinks 8 % per
 * frame once scale is above 25 * size_factor; fades out during the last 50 frames (size_factor above 1)
 * or 40. */
/* @orig main_rel 0x00065B5C */
void effect_bomb_fire_update(Effect* effect) {
    f32 fade;

    effect->vel.x *= 0.98f;
    effect->vel.y *= 0.98f;
    effect->vel.z *= 0.98f;
    effect->pos.x += effect->vel.x;
    effect->pos.y += effect->vel.y;
    effect->pos.z += effect->vel.z;
    if (effect->scale > 50.0f * (effect->size_factor * 0.5f)) {
        effect->scale_target = (f32)(effect->scale_target * (f64)0.92f);
    }
    effect->scale += effect->scale_target;
    if (effect->size_factor > 1.0f) {
        if (effect->life < 50) {
            fade = 1.0f - (1.0f + (f32)(-0.02 * effect->life));
            effect->color_r *= fade;
            effect->color_g *= fade;
            effect->color_b *= fade;
        }
    } else if (effect->life < 40) {
        fade = 1.0f - (1.0f + -0.025f * (f32)effect->life);
        effect->color_r *= fade;
        effect->color_g *= fade;
        effect->color_b *= fade;
    }
}

/* Queues its quad model (model_or_work) facing the camera turned by rot_z, scale * 0.7 large, opaque in its
 * colour; moved `scale` towards the camera when it is farther than 0.1 + scale. */
/* @orig main_rel 0x00065CDC */
void effect_bomb_fire_draw(Effect* effect) {
    GmaModel* model;
    f32 size;
    f32 len;
    Vec tl;
    Mtx tmp;
    PtclPutQuad quad;

    model = effect->model_or_work;
    size = effect->scale;
    mathutil_mtxA_from_mtxB_translate(&effect->pos);
    mathutil_mtxA_sq_from_identity();
    mathutil_mtxA_rotate_z(effect->rot_z);
    tl.x = mathutil_scratch()->mtxa[0][3];
    tl.y = mathutil_scratch()->mtxa[1][3];
    tl.z = mathutil_scratch()->mtxa[2][3];
    len = mathutil_sqrt(ppc_len2(tl.x, tl.y, tl.z));
    if (len > 0.1f + size) {
        mathutil_mtxA_to_mtx(tmp);
        mathutil_mtxA_from_scale_s((len - size) / len);
        mathutil_mtxA_mult_right(tmp);
    }
    memset(&quad, 0, sizeof(quad));
    mathutil_mtxA_to_mtx(quad.mtx);
    quad.size = 0.70710677f * effect->scale;
    quad.color.r = (u8)(s32)(255.0f * effect->color_r);
    quad.color.g = (u8)(s32)(255.0f * effect->color_g);
    quad.color.a = 0xFF;
    quad.cull_radius = quad.size;
    quad.color.b = (u8)(s32)(255.0f * effect->color_b);
    ptclput_put_quad(&quad, model);
}

/* ---- kind 37 (ET_CAR_UFO): a model hovering over a machine ---------------------------------------- */

/* Life 10; ufo_mtx starts as the machine's matrix. */
/* @orig main_rel 0x00065E58 */
void effect_ufo_init(Effect* effect) {
    effect->life = 10;
    car_get_orientation(effect->car_index, effect->ufo_mtx);
}

/* Kind 37 free: nothing. */
/* @orig main_rel 0x00065E88 */
void effect_ufo_free(Effect* effect) { (void)effect; }

/* While its machine (owner_or_work) has Car.respawn_timer set, the life is kept up (it grows by one per frame up to 20)
 * and the UFO bobs 5 +- 0.3 above the machine (a period of 360 frames); otherwise it stays where it is and
 * its spin decays 2 % per frame. It rocks about x (768 * sin of the frame counter in degrees) and spins
 * about y and z. */
/* @orig main_rel 0x00065E8C */
void effect_ufo_update(Effect* effect) {
    Car* car;
    s32 hovering;
    f32 bob;
    Vec car_pos;
    Vec offset;
    Mtx car_mtx;

    car = effect->owner_or_work;
    hovering = FALSE;
    if (car->respawn_timer != 0) {
        hovering = TRUE;
        if (effect->life < 20) {
            effect->life += 2;
        } else {
            effect->life += 1;
        }
    }
    car_get_pos(effect->car_index, &car_pos);
    car_get_orientation(effect->car_index, car_mtx);
    if (hovering) {
        bob = (f32)(0.3 * mathutil_sin((s16)(s32)(182.04445f * (f32)(u32)g_frame_counter)));
        mathutil_mtxA_sq_from_mtx(car_mtx);
        mathutil_scratch()->mtxa[0][3] = car_pos.x;
        mathutil_scratch()->mtxa[1][3] = car_pos.y;
        mathutil_scratch()->mtxa[2][3] = car_pos.z;
        offset.x = 0.0f;
        offset.y = (f32)(5.0 + bob);
        offset.z = 0.0f;
        mathutil_mtxA_tf_point(&offset, &effect->pos);
    } else {
        effect->rot_vel_x = (s16)(s32)(effect->rot_vel_x * 0.98);
        effect->rot_vel_y = (s16)(s32)(effect->rot_vel_y * 0.98);
        effect->rot_vel_z = (s16)(s32)(effect->rot_vel_z * 0.98);
    }
    effect->rot_x = (s16)(s32)(768.0f * mathutil_sin((s16)(s32)(182.04445f * (f32)(u32)g_frame_counter)));
    effect->rot_y = (s16)(effect->rot_y + effect->rot_vel_y);
    effect->rot_z = (s16)(effect->rot_z + effect->rot_vel_z);
    mathutil_mtxA_to_mtx(effect->ufo_mtx);
}

/* Draws the UFO model (EFFECT_UFO_MODEL, half size) at pos in the machine's orientation turned by rot_y,
 * rot_x, rot_z, its texture scrolling along s over 30 frames; fades out during the last 20 frames. */
/* @orig main_rel 0x000660EC */
void effect_ufo_draw(Effect* effect) {
    Car* car;
    GmaModel* model;
    f32 alpha;
    Mtx tex_mtx;

    car = effect->owner_or_work;
    if (effect->life < 20) {
        alpha = 0.05f * (f32)effect->life;
    } else {
        alpha = 1.0f;
    }
    mathutil_mtxA_from_translate_xyz((f32)((u32)g_frame_counter % 30u) / 29.0f, 0.0f, 0.0f);
    mathutil_mtxA_to_mtx(tex_mtx);
    model = g_efcmdl_gma->models[EFFECT_UFO_MODEL].model;
    mathutil_mtxA_from_mtxB_translate(&effect->pos);
    mathutil_mtxA_mult_right(car->orientation);
    mathutil_mtxA_rotate_y(effect->rot_y);
    mathutil_mtxA_rotate_x(effect->rot_x);
    mathutil_mtxA_rotate_z(effect->rot_z);
    mathutil_mtxA_scale_s(0.5f);
    objput_set_model_scale(0.5f);
    gxutil_load_mtxa();
    objput_set_alpha(alpha);
    objput_enable_custom_tex_mtx(1);
    objput_set_custom_tex_mtx(0, tex_mtx);
    objput_draw_model_sorted(model);
    objput_enable_custom_tex_mtx(0);
}

/* ---- kind 38 (ET_CAR_BOMB_CTRL): a glow on a machine that spawns smoke, sparks and arcs ------------ */

/* Starts at 0.5 * k and grows towards 3.5 * k (k = 0.8..1). */
/* @orig main_rel 0x00066254 */
void effect_bomb_ctrl_init(Effect* effect) {
    f32 k;

    k = 0.8f + 0.2f * effect_rand_unit();
    effect->scale_target = 3.5f * k;
    effect->scale = 0.5f * k;
}

/* Kind 38 free: nothing. */
/* @orig main_rel 0x000662D4 */
void effect_bomb_ctrl_free(Effect* effect) { (void)effect; }

/* Only a third of the frames below 100 km/h (two thirds above) do anything. Then: `scale` eases towards
 * scale_target; the effect sits at car_local_pos (shortened to at most 0.7) on its machine and its
 * velocity is the machine's movement of the frame. Spawns (first pool) one (below 500 km/h) or two pairs
 * of a kind-29 smoke puff (efcmdl model EFFECT_BOMB_SMOKE_MODEL; carried along the machine's up axis by
 * speed / 2500, larger and slower to lose its drag with the speed) and a kind-22 spark (model
 * EFFECT_BOMB_CTRL_MODEL), then one kind-16 arc from the machine (screen 1 only, 1.2..3 away from it). */
/* @orig main_rel 0x000662D8 */
void effect_bomb_ctrl_update(Effect* effect) {
    s16 car_index;
    u8 count;
    f32 speed;
    f32 len;
    f32 rise;
    f32 size;
    f32 drag_target;
    f32 k;
    f32 green;
    f32 r_x;
    f32 r_y;
    f32 r_z;
    f32 r_w;
    Vec car_pos;
    Vec car_up;
    Vec car_prev_pos;
    Vec p;
    Vec cross;
    Vec offset;
    Mtx car_mtx;
    Effect tmpl;

    car_index = effect->car_index;
    car_get_orientation(car_index, car_mtx);
    car_get_pos(car_index, &car_pos);
    car_get_up(car_index, &car_up);
    car_get_prev_pos(car_index, &car_prev_pos);
    speed = car_get_speed(effect->car_index);
    if (speed < 100.0f) {
        if ((s32)effect_rand() % 3 != 0) {
            return;
        }
    } else if ((s32)effect_rand() % 3 == 0) {
        return;
    }

    effect->scale += 0.01f * (effect->scale_target - effect->scale);
    len = mathutil_sqrt(ppc_len2(effect->car_local_pos.x, effect->car_local_pos.y, effect->car_local_pos.z));
    if (len < 0.0f) {
        len = 0.0f;
    } else if (len > 0.7f) {
        len = 0.7f;
    }
    mathutil_vec_set_len(&effect->car_local_pos, &p, len);
    mathutil_mtxA_sq_from_mtx(car_mtx);
    mathutil_scratch()->mtxa[0][3] = car_pos.x;
    mathutil_scratch()->mtxa[1][3] = car_pos.y;
    mathutil_scratch()->mtxa[2][3] = car_pos.z;
    mathutil_mtxA_tf_point(&p, &p);
    effect->pos = p;
    effect->vel.x = car_pos.x - car_prev_pos.x;
    effect->vel.y = car_pos.y - car_prev_pos.y;
    effect->vel.z = car_pos.z - car_prev_pos.z;

    count = 0; /* port: the original leaves it unset when the speed is NaN */
    if (speed < 500.0f) {
        count = 1;
    }
    if (500.0f <= speed && speed < 800.0f) {
        count = 2;
    }
    if (800.0f <= speed && speed < 1000.0f) {
        count = 2;
    }
    if (1000.0f <= speed) {
        count = 2;
    }
    drag_target = (f32)(0.02 + speed / 1000.0f);
    rise = speed / 2500.0f;
    size = speed / 500.0f;
    for (; count != 0; count--) {
        /* a smoke puff (ET_CAR_BREAK_SMOKE) */
        memset(&tmpl, 0, sizeof(tmpl));
        tmpl.kind = EFFECT_KIND_BREAK_SMOKE;
        tmpl.car_index = effect->car_index;
        tmpl.screen_mask = 0xFFFF;
        tmpl.model_or_work = g_efcmdl_gma->models[EFFECT_BOMB_SMOKE_MODEL].model;
        tmpl.color_r = 255.0f;
        tmpl.color_g = 102.0f;
        tmpl.color_b = 0.0f;
        tmpl.pos = p;
        tmpl.vel = effect->vel;
        tmpl.life = (s32)(60.0f * (0.9f + 0.6f * effect_rand_unit()));
        tmpl.vel.x = (f32)(tmpl.vel.x + 0.4f * (effect_rand_unit() - 0.5));
        tmpl.vel.z = (f32)(tmpl.vel.z + 0.4f * (effect_rand_unit() - 0.5));
        tmpl.vel.x += car_up.x * rise;
        tmpl.vel.y += car_up.y * rise;
        tmpl.vel.z += car_up.z * rise;
        tmpl.pos.x -= tmpl.vel.x;
        tmpl.pos.y -= tmpl.vel.y;
        tmpl.pos.z -= tmpl.vel.z;
        tmpl.scale = (f32)(0.1 + (size < 0.0 ? 0.0 : (size > 2.5f ? 2.5f : size)));
        tmpl.roll_speed = 0x16C;
        tmpl.scale_target = (f32)(30.0 + 5.0 * effect_rand_unit());
        k = 0.8f + 0.2f * effect_rand_unit();
        tmpl.color_g = (224.0f * k) / 255.0f;
        tmpl.color_b = (176.0f * k) / 255.0f;
        tmpl.color_r = (255.0f * (0.5f * (1.0f + k))) / 255.0f;
        tmpl.drag = (f32)(0.0003 * effect_rand_unit());
        tmpl.drag_target = drag_target;
        effect_spawn(&tmpl);

        /* a spark (ET_CAR_HITMARK2) */
        memset(&tmpl, 0, sizeof(tmpl));
        tmpl.kind = EFFECT_KIND_FADE_QUAD;
        tmpl.screen_mask = 0xFFFF;
        tmpl.pos.x = (f32)(p.x + 0.2f * (effect_rand_unit() - 0.5));
        tmpl.pos.y = (f32)(p.y + 0.2f * (effect_rand_unit() - 0.5));
        tmpl.pos.z = (f32)(p.z + 0.2f * (effect_rand_unit() - 0.5));
        k = 0.8f + 0.2f * effect_rand_unit();
        tmpl.model_or_work = g_efcmdl_gma->models[EFFECT_BOMB_CTRL_MODEL].model;
        tmpl.vel = effect->vel;
        tmpl.pos.x -= tmpl.vel.x;
        tmpl.pos.y -= tmpl.vel.y;
        tmpl.pos.z -= tmpl.vel.z;
        tmpl.scale_target = 3.5f * k;
        tmpl.scale = (f32)(k * (0.5 + (size < 0.0 ? 0.0 : (size > 2.5f ? 2.5f : size))));
        tmpl.life = 22;
        tmpl.color_b = 0.0f;
        k = 0.8f + 0.2f * effect_rand_unit();
        tmpl.rot_z = (s16)effect_rand();
        tmpl.color_g = (136.0f * k) / 255.0f;
        tmpl.color_r = (255.0f * (0.5f * (1.0f + k))) / 255.0f;
        effect_spawn(&tmpl);
    }

    /* an arc from the machine (ET_CAR_THUNDER02) */
    memset(&tmpl, 0, sizeof(tmpl));
    tmpl.rot_x = (s16)effect_rand();
    tmpl.rot_y = (s16)effect_rand();
    tmpl.rot_vel_x = (s16)(s32)(16.0f + 4096.0f * effect_rand_unit());
    tmpl.scale = 3.0f * (0.4f + 0.6f * ((f32)effect_game_rand() / 32767.0f));
    tmpl.rot_vel_y = (s16)(s32)(16.0f + 4096.0f * effect_rand_unit());
    tmpl.scale_target = 6.0f * (0.8f + 0.2f * ((f32)effect_game_rand() / 32767.0f));
    tmpl.car_index = effect->car_index;
    tmpl.kind = EFFECT_KIND_ORBIT_ARC;
    tmpl.screen_mask = 1;
    mathutil_mtxA_sq_from_mtx(car_mtx);
    mathutil_scratch()->mtxa[0][3] = car_pos.x;
    mathutil_scratch()->mtxa[1][3] = car_pos.y;
    mathutil_scratch()->mtxa[2][3] = car_pos.z;
    mathutil_mtxA_rotate_y(tmpl.rot_y);
    mathutil_mtxA_rotate_x(tmpl.rot_x);
    offset.x = 0.0f;
    offset.y = 0.0f;
    offset.z = -tmpl.scale;
    mathutil_mtxA_tf_point(&offset, &tmpl.pos);
    r_x = effect_rand_unit();
    r_y = effect_rand_unit();
    tmpl.arc_ctrl.x = 0.5f * (tmpl.pos.x + car_pos.x);
    tmpl.arc_ctrl.y = 0.5f * (tmpl.pos.y + car_pos.y);
    tmpl.arc_ctrl.z = 0.5f * (tmpl.pos.z + car_pos.z);
    tmpl.arc_ctrl_vel = effect->vel;
    tmpl.arc_ctrl_vel.x += 0.25f * (r_x - 0.5f);
    tmpl.arc_ctrl_vel.y += 0.25f * (r_y - 0.5f);
    r_z = effect_rand_unit();
    k = 0.8f + 0.2f * effect_rand_unit();
    green = (85.0f * k) / 255.0f;
    tmpl.color_g = green;
    tmpl.color_b = green * 0.0f;
    tmpl.color_r = ((255.0f * (0.5f * (1.0f + k))) / 255.0f) * 1.0f;
    tmpl.arc_ctrl_vel.z += 0.25f * (r_z - 0.5f);
    r_x = effect_rand_unit();
    r_y = effect_rand_unit();
    r_w = effect_rand_unit();
    cross.x = ppc_fnmsubs(effect->vel.z, tmpl.arc_ctrl_vel.y, effect->vel.y * tmpl.arc_ctrl_vel.z);
    cross.y = ppc_fnmsubs(effect->vel.x, tmpl.arc_ctrl_vel.z, effect->vel.z * tmpl.arc_ctrl_vel.x);
    cross.z = ppc_fnmsubs(effect->vel.y, tmpl.arc_ctrl_vel.x, effect->vel.x * tmpl.arc_ctrl_vel.y);
    tmpl.arc_end_dir.x = cross.x + 0.4f * (r_x - 0.5f);
    tmpl.arc_end_dir.y = cross.y + 0.4f * (r_y - 0.5f);
    tmpl.arc_end_dir.z = cross.z + 0.4f * (r_w - 0.5f);
    mathutil_vec_normalize_len(&tmpl.arc_end_dir);
    tmpl.arc_width_max = 24;
    effect_spawn(&tmpl);
}

/* Queues the quad of efcmdl model EFFECT_BOMB_CTRL_MODEL facing the camera, scale * 0.7 large, opaque in
 * its colour; moved `scale` towards the camera when it is farther than 0.1 + scale. */
/* @orig main_rel 0x00067294 */
void effect_bomb_ctrl_draw(Effect* effect) {
    GmaModel* model;
    f32 size;
    f32 len;
    Vec tl;
    Mtx tmp;
    PtclPutQuad quad;

    model = g_efcmdl_gma->models[EFFECT_BOMB_CTRL_MODEL].model;
    size = effect->scale;
    mathutil_mtxA_from_mtxB_translate(&effect->pos);
    mathutil_mtxA_sq_from_identity();
    tl.x = mathutil_scratch()->mtxa[0][3];
    tl.y = mathutil_scratch()->mtxa[1][3];
    tl.z = mathutil_scratch()->mtxa[2][3];
    len = mathutil_sqrt(ppc_len2(tl.x, tl.y, tl.z));
    if (len > 0.1f + size) {
        mathutil_mtxA_to_mtx(tmp);
        mathutil_mtxA_from_scale_s((len - size) / len);
        mathutil_mtxA_mult_right(tmp);
    }
    memset(&quad, 0, sizeof(quad));
    mathutil_mtxA_to_mtx(quad.mtx);
    quad.size = 0.70710677f * effect->scale;
    quad.color.r = (u8)(s32)(255.0f * effect->color_r);
    quad.color.g = (u8)(s32)(255.0f * effect->color_g);
    quad.color.a = 0xFF;
    quad.cull_radius = quad.size;
    quad.color.b = (u8)(s32)(255.0f * effect->color_b);
    ptclput_put_quad(&quad, model);
}

/* ---- kind 39 (ET_CAR_DIRT): a flat quad moving with a machine ------------------------------------- */

/* Life 30, alpha 0.1. */
/* @orig main_rel 0x00067414 */
void effect_dirt_init(Effect* effect) {
    effect->life = 30;
    effect->alpha = 0.1f;
}

/* Kind 39 free: nothing. */
/* @orig main_rel 0x0006742C */
void effect_dirt_free(Effect* effect) { (void)effect; }

/* Dies (life 1) once its machine has lost CAR_FLAG3_DIRT (car_get_flags3). Moves car_local_pos by
 * vel (which loses 2 % per frame) and sits there on the machine; `scale` eases 2 % per frame towards
 * scale_target, alpha 5 % per frame towards 1. */
/* @orig main_rel 0x00067430 */
void effect_dirt_update(Effect* effect) {
    Vec car_pos;
    Mtx car_mtx;

    if (!((u32)car_get_flags3(effect->car_index) & CAR_FLAG3_DIRT)) {
        effect->life = 1;
    }
    car_get_pos(effect->car_index, &car_pos);
    car_get_orientation(effect->car_index, car_mtx);
    effect->vel.x = (f32)(effect->vel.x * 0.98);
    effect->vel.y = (f32)(effect->vel.y * 0.98);
    effect->vel.z = (f32)(effect->vel.z * 0.98);
    effect->car_local_pos.x += effect->vel.x;
    effect->car_local_pos.y += effect->vel.y;
    effect->car_local_pos.z += effect->vel.z;
    mathutil_mtxA_sq_from_mtx(car_mtx);
    mathutil_scratch()->mtxa[0][3] = car_pos.x;
    mathutil_scratch()->mtxa[1][3] = car_pos.y;
    mathutil_scratch()->mtxa[2][3] = car_pos.z;
    mathutil_mtxA_tf_point(&effect->car_local_pos, &effect->pos);
    effect->scale = (f32)(effect->scale + 0.02 * (effect->scale_target - effect->scale));
    effect->alpha = (f32)(effect->alpha + 0.05 * (1.0 - effect->alpha));
}

/* Queues the quad of efcmdl model EFFECT_DIRT_MODEL lying flat in the machine's orientation at pos,
 * scale * 0.7 large, in its colour times alpha. */
/* @orig main_rel 0x0006755C */
void effect_dirt_draw(Effect* effect) {
    GmaModel* model;
    Mtx car_mtx;
    PtclPutQuad quad;

    model = g_efcmdl_gma->models[EFFECT_DIRT_MODEL].model;
    car_get_orientation(effect->car_index, car_mtx);
    mathutil_mtxA_from_mtxB_translate(&effect->pos);
    mathutil_mtxA_mult_right(car_mtx);
    mathutil_mtxA_sq_from_rotate_y(0);
    mathutil_mtxA_rotate_x(0x4000);
    memset(&quad, 0, sizeof(quad));
    mathutil_mtxA_to_mtx(quad.mtx);
    quad.size = 0.70710677f * effect->scale;
    quad.color.r = (u8)(s32)(255.0f * effect->color_r * effect->alpha);
    quad.color.g = (u8)(s32)(255.0f * effect->color_g * effect->alpha);
    quad.color.a = 0xFF;
    quad.cull_radius = quad.size;
    quad.color.b = (u8)(s32)(255.0f * effect->color_b * effect->alpha);
    ptclput_put_quad(&quad, model);
}

/* ---- kind 35 (ET_CAR_BOMB_MISSILE): a falling glow quad that leaves smoke --------------------------- */

/* size_factor 1. */
/* @orig main_rel 0x0006766C */
void effect_bomb_missile_init(Effect* effect) { effect->size_factor = 1.0f; }

/* Kind 35 free: nothing. */
/* @orig main_rel 0x0006767C */
void effect_bomb_missile_free(Effect* effect) { (void)effect; }

/* Loses `drag` of its velocity (drag eases towards drag_target), falls 0.015 per frame and moves; during
 * the last 40 frames size_factor shrinks (times life / 40) and the colour fades. Spawns one kind-36 smoke
 * puff (efcmdl model EFFECT_BOMB_SMOKE_MODEL, its life and size scaled by size_factor) per frame, in the
 * second pool when a camera follows the machine (Car.camera_index != -1). */
/* @orig main_rel 0x00067680 */
void effect_bomb_missile_update(Effect* effect) {
    Car* car;
    s16 i;
    f32 keep;
    f32 fade;
    f32 k;
    Effect tmpl;

    keep = 1.0f - effect->drag;
    effect->vel.x *= keep;
    effect->vel.y *= keep;
    effect->vel.z *= keep;
    effect->vel.y = (f32)(effect->vel.y + -0.015);
    effect->pos.x += effect->vel.x;
    effect->pos.y += effect->vel.y;
    effect->pos.z += effect->vel.z;
    effect->drag += 0.03f * (effect->drag_target - effect->drag);
    if (effect->life < 40) {
        effect->size_factor *= (f32)effect->life / 40.0f;
    }
    if (effect->life < 40) {
        fade = 1.0f - (1.0f + -0.025f * (f32)effect->life);
        effect->color_r *= fade;
        effect->color_g *= fade;
        effect->color_b *= fade;
    }
    car = car_get(effect->car_index);
    memset(&tmpl, 0, sizeof(tmpl));
    tmpl.car_index = effect->car_index;
    tmpl.kind = EFFECT_KIND_BOMB_MISSILE_SMOKE;
    tmpl.screen_mask = 0xFFFF;
    tmpl.model_or_work = g_efcmdl_gma->models[EFFECT_BOMB_SMOKE_MODEL].model;
    for (i = 1; i > 0; i--) {
        tmpl.pos = effect->pos;
        tmpl.vel = effect->vel;
        tmpl.vel.x *= 0.9f;
        tmpl.vel.y *= 0.9f;
        tmpl.vel.z *= 0.9f;
        tmpl.pos.x -= tmpl.vel.x;
        tmpl.pos.y -= tmpl.vel.y;
        tmpl.pos.z -= tmpl.vel.z;
        tmpl.life = (s32)(effect->size_factor * (60.0f * (0.5f + 0.2f * effect_rand_unit())));
        tmpl.scale = effect->scale * (effect->size_factor * (0.3f + 0.2f * effect_rand_unit()));
        tmpl.roll_speed = 0x16C;
        tmpl.drag_target = 0.02f;
        tmpl.scale_target = (f32)(effect->scale * (effect->size_factor * (10.0 + 5.0f * effect_rand_unit())));
        k = 0.8f + 0.2f * effect_rand_unit();
        tmpl.color_g = (224.0f * k) / 255.0f;
        tmpl.color_b = (176.0f * k) / 255.0f;
        tmpl.color_r = (255.0f * (0.5f * (1.0f + k))) / 255.0f;
        tmpl.drag = (f32)(0.003 * effect_rand_unit());
        if (car->camera_index != -1) {
            effect_spawn_car_b(&tmpl);
        } else {
            effect_spawn_car(&tmpl);
        }
    }
}

/* Queues the quad of efcmdl model EFFECT_MISSILE_MODEL facing the camera, 0.3 * size_factor * 0.7 large,
 * opaque in its colour; moved 0.3 * size_factor towards the camera when it is farther than that + 0.1. */
/* @orig main_rel 0x00067D0C */
void effect_bomb_missile_draw(Effect* effect) {
    GmaModel* model;
    f32 size;
    f32 len;
    Vec tl;
    Mtx tmp;
    PtclPutQuad quad;

    size = 0.3f * effect->size_factor;
    model = g_efcmdl_gma->models[EFFECT_MISSILE_MODEL].model;
    mathutil_mtxA_from_mtxB_translate(&effect->pos);
    mathutil_mtxA_sq_from_identity();
    tl.x = mathutil_scratch()->mtxa[0][3];
    tl.y = mathutil_scratch()->mtxa[1][3];
    tl.z = mathutil_scratch()->mtxa[2][3];
    len = mathutil_sqrt(ppc_len2(tl.x, tl.y, tl.z));
    if (len > 0.1f + size) {
        mathutil_mtxA_to_mtx(tmp);
        mathutil_mtxA_from_scale_s((len - size) / len);
        mathutil_mtxA_mult_right(tmp);
    }
    memset(&quad, 0, sizeof(quad));
    mathutil_mtxA_to_mtx(quad.mtx);
    quad.size = 0.70710677f * size;
    quad.color.r = (u8)(s32)(255.0f * effect->color_r);
    quad.color.g = (u8)(s32)(255.0f * effect->color_g);
    quad.color.a = 0xFF;
    quad.cull_radius = quad.size;
    quad.color.b = (u8)(s32)(255.0f * effect->color_b);
    ptclput_put_quad(&quad, model);
}

/* ---- kind 36 (ET_CAR_BOMB_MISSILE_SMOKE): a rolling puff, drawn by effect_break_smoke_draw_node --------- */

/* Life 12..71 frames unless the template sets one; no roll. */
/* @orig main_rel 0x00067E94 */
void effect_bomb_missile_smoke_init(Effect* effect) {
    if (effect->life == 0) {
        effect->life = (s32)(60.0f * (0.2f + effect_rand_unit()));
    }
    effect->roll = 0;
}

/* Loses 10 % of its velocity and roll speed per frame, drifts 0.001 along x, moves, rolls; drag eases
 * 5 % and `scale` 1 % per frame towards their targets. During the last 30 frames the colour is negated
 * and scaled by 0.01 every frame (sic). */
/* @orig main_rel 0x00067F20 */
void effect_bomb_missile_smoke_update(Effect* effect) {
    effect->vel.x *= 0.9f;
    effect->vel.y *= 0.9f;
    effect->vel.z *= 0.9f;
    effect->roll_speed = (s16)(s32)((f32)effect->roll_speed * 0.9f);
    effect->vel.x += 0.001f;
    effect->pos.x += effect->vel.x;
    effect->pos.y += effect->vel.y;
    effect->pos.z += effect->vel.z;
    effect->roll = (s16)(effect->roll + effect->roll_speed);
    effect->drag += 0.05f * (effect->drag_target - effect->drag);
    effect->scale += 0.01f * (effect->scale_target - effect->scale);
    if (effect->life < 30) {
        effect->color_r = -effect->color_r * 0.01f;
        effect->color_g = -effect->color_g * 0.01f;
        effect->color_b = -effect->color_b * 0.01f;
    }
}

/* Queues effect_break_smoke_draw_node into the ordering table at its position when it is in the view (radius
 * scale / 10). */
/* @orig main_rel 0x00068054 */
void effect_bomb_missile_smoke_draw(Effect* effect) {
    FontOrderNode* entry;
    EffectOrderNode* node;
    f32 radius;

    radius = effect->scale / 10.0f;
    mathutil_mtxA_from_mtxB();
    if (view_frustum_test_sphere_display(&effect->pos, radius)) {
        entry = sprite_order_bucket_pos(&effect->pos);
        node = sprite_work_alloc(sizeof(EffectOrderNode));
        if (node != NULL) {
            node->node.draw = effect_break_smoke_draw_node;
            node->effect = effect;
            sprite_order_insert(entry, node);
        }
    }
}

/* Kind 36 free: nothing. */
/* @orig main_rel 0x000680F4 */
void effect_bomb_missile_smoke_free(Effect* effect) { (void)effect; }
