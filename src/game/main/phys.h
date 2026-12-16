/* phys.h - phys.c of main.rel: rigid-body "physics objects" of the course (pylons, story-mode pods,
 * rocks, small rocks, Casino Palace coins, energy balls). The objects live in six groups, one per kind
 * (PHYS_KIND_*), each an array of PhysObj allocated by phys_alloc_objects. Every frame phys_update
 * integrates forces (gravity along the object's normal, air drag, friction on the ground), collides the
 * objects with the course, with each other and with the machines, and builds their matrices;
 * phys_draw / phys_draw_post_bg draw them. Objects can be placed from the course collision data
 * (ColiCourse.points / anim_points lists) and can use the model of a course scene object (ColiObject).
 * The flag names are the game's own (debug flag list s_phys_flag_names).
 * main_rel 0xDCFA4-0xE1A00 (funcdb "bg_for") are phys.c too: they address phys.c's pooled .rodata
 * (lbl_1_rodata_6780) and .data (jump table of 0xE1A00) and work on PhysObj only
 * (tools/decomp/unit_overrides.csv). */
/* Subsystem document: docs/game/collision.md */
#ifndef FZGX_MAIN_PHYS_H
#define FZGX_MAIN_PHYS_H

#define UNIT_main_rel_phys

#include "game.h"
#include "dol/avload.h"
#include "main/car.h"
#include "main/bg_lig.h"

typedef struct ColiCurveSet ColiCurveSet;
typedef struct Car Car;
typedef struct AvdispMatCallbackArgs AvdispMatCallbackArgs;

/* Object kinds (PhysObj.kind, index of the object groups; names from the game's kind name table). */
#define PHYS_KIND_PYLON 0
#define PHYS_KIND_FLAG0 1 /* story mode pods ("POD" model) */
#define PHYS_KIND_ROCK 2  /* "IWA" model; the computer drivers steer around them */
#define PHYS_KIND_SROCK 3
#define PHYS_KIND_COIN 4  /* Casino Palace (background 13) */
#define PHYS_KIND_ETANK 5 /* Lightning energy balls ("LIGS_ENEBALL01") */
#define PHYS_KIND_NUM 6

/* PhysObj.flags (64 bits; names from the game's debug flag list, bit n = name n). */
#define PHYS_FLAG_NODISP 0x1ull
#define PHYS_FLAG_NOCALC 0x2ull /* not updated */
#define PHYS_FLAG_INFO 0x4ull
#define PHYS_FLAG_NOGRAVITY 0x8ull
#define PHYS_FLAG_NOCOLI_CAR 0x10ull
#define PHYS_FLAG_NOCOLI_STG 0x20ull
#define PHYS_FLAG_NOCOLI_PHYS 0x40ull
#define PHYS_FLAG_DISPVEC 0x80ull
#define PHYS_FLAG_NOAIR 0x100ull /* no air drag */
#define PHYS_FLAG_INFCAR 0x200ull
#define PHYS_FLAG_CARHIT_VANISH 0x400ull
#define PHYS_FLAG_BY_COLIDATA 0x800ull /* placed from the course collision data */
#define PHYS_FLAG_FLG_INFO 0x1000ull
#define PHYS_FLAG_STOP 0x2000ull /* does not move */
#define PHYS_FLAG_CHK_BYCOL 0x4000ull
#define PHYS_FLAG_LAND 0x8000ull          /* on the ground (set while it touches the course) */
#define PHYS_FLAG_UPD_LOAD_NRM 0x10000ull /* takes its normal from the track when placed */
#define PHYS_FLAG_ID_SECT_DISP 0x20000ull /* the debug info shows only the index and the track sector */
#define PHYS_FLAG_NOSENT 0x40000ull
#define PHYS_FLAG_SENT 0x80000ull
#define PHYS_FLAG_COLI_DISP 0x100000ull
#define PHYS_FLAG_DISP_VELOCITY 0x200000ull
#define PHYS_FLAG_DISP_NORMAL 0x400000ull
#define PHYS_FLAG_NOCOLI_SENT 0x800000ull
#define PHYS_FLAG_USE_TRNSL 0x1000000ull
#define PHYS_FLAG_OBEY_BG_OP 0x2000000ull /* uses the model of a course scene object (PhysObj.object) */
#define PHYS_FLAG_DIF_SECT_OK 0x4000000ull
#define PHYS_FLAG_STABLE 0x8000000ull
#define PHYS_FLAG_STAY 0x10000000ull /* at rest: static friction applies */
#define PHYS_FLAG_HIT_PHYS 0x20000000ull
#define PHYS_FLAG_HIT_STG 0x40000000ull
#define PHYS_FLAG_HIT_CAR 0x80000000ull
#define PHYS_FLAG_LAND2STAND 0x100000000ull
#define PHYS_FLAG_COLI_P_CAR 0x200000000ull /* collides only with machines whose Car.player is not -1 */
#define PHYS_FLAG_OUTOF_CLIP 0x400000000ull
#define PHYS_FLAG_GET 0x800000000ull          /* collected */
#define PHYS_FLAG_OBEY_STCOLI 0x1000000000ull /* follows the course collision (main_rel 0xDE9C4) */
#define PHYS_FLAG_USE_SHADOW 0x2000000000ull
#define PHYS_FLAG_IGN_UPVEC 0x4000000000ull
#define PHYS_FLAG_DMG_CAR 0x8000000000ull
#define PHYS_FLAG_LATE_VANISH 0x10000000000ull /* fades out a while after vanish_frame and back in */
#define PHYS_FLAG_RIVIVE 0x20000000000ull      /* revives at its home once no machine is near */
#define PHYS_FLAG_EFFECT 0x40000000000ull
#define PHYS_FLAG_POST_BG 0x80000000000ull /* drawn by phys_draw_post_bg instead of phys_draw */
#define PHYS_FLAG_FLG2 0x100000000000ull
#define PHYS_FLAG_FLG1 0x200000000000ull
#define PHYS_FLAG_FLG0 0x400000000000ull
/* PhysObj.shape */
#define PHYS_SHAPE_SPHERE 0
#define PHYS_SHAPE_CYLINDER 1

/* Number of names in the debug flag list. */
#define PHYS_FLAG_NAME_NUM 47

/* One physics object. Letters in the comments are the labels of the debug info (phys_obj_print_info). */
typedef struct PhysObj {
    /* 0x000 */ GmaModel* model;      /* ROCK / SROCK: the "IWA" model; others NULL */
    /* 0x004 */ f32 alpha;            /* 0..1; LATE_VANISH objects fade with it */
    /* 0x008 */ s16 index;            /* in its group */
    /* 0x00A */ s16 kind;             /* PHYS_KIND_* */
    /* 0x00C */ s16 shape;            /* PHYS_SHAPE_*: how it collides with the course and is drawn by COLI_DISP */
    /* 0x00E */ s16 object;           /* OBEY_BG_OP: index of the course scene object (ColiObject) whose model it uses;
                                       * ROCK: ColiCourseAnimPoint.param of its entry */
    /* 0x010 */ s16 sub_objects[4];   /* further scene objects it uses (-1: none) */
    /* 0x018 */ f32 restitution;      /* e */
    /* 0x01C */ f32 mass;             /* m */
    /* 0x020 */ f32 friction_static;  /* u: friction while STAY */
    /* 0x024 */ f32 friction_kinetic; /* mu */
    /* 0x028 */ f32 drag;             /* k: air drag per frame */
    /* 0x02C */ Vec force;            /* F: sum of the forces of this frame */
    /* 0x038 */ Vec accel;            /* a */
    /* 0x044 */ Vec vel;              /* v (per frame) */
    /* 0x050 */ f32 speed;            /* magv: |vel| */
    /* 0x054 */ Vec pos;              /* pos */
    /* 0x060 */ Vec prev_pos;
    /* 0x06C */ Vec omega;          /* w: angular velocity (radians per frame) */
    /* 0x078 */ Vec rot;            /* rot: rotation (radians; applied z, y, x) */
    /* 0x084 */ f32 radius;         /* r */
    /* 0x088 */ Vec contact_local;  /* CYLINDER: the point of it that touches the course (object space) */
    /* 0x094 */ Vec home_pos;       /* where it was placed (revives there) */
    /* 0x0A0 */ Vec home_up;        /* its normal there */
    /* 0x0AC */ s32 home_sect[4];   /* its track sector there (copied to sect when it revives) */
    /* 0x0BC */ u32 vanish_delay;   /* LATE_VANISH: frames after vanish_frame before it fades out */
    /* 0x0C0 */ s32 vanish_frame;   /* g_frame_counter when the vanish started; -1: none */
    /* 0x0C4 */ Mtx mtx;            /* translate(pos) * rotate(rot) * scale(scale) */
    /* 0x0F4 */ Vec scale;          /* scl */
    /* 0x100 */ s32 sect[4];        /* sect: track node (sector) it is on */
    /* 0x110 */ Vec contact_pos;    /* CYLINDER: where it touches the course (a point of the course surface) */
    /* 0x11C */ Vec contact_normal; /* normal of the surface it touches (friction) */
    /* 0x128 */ Vec normal;         /* norm: its up direction (gravity pulls against it) */
    /* 0x134 */ u8 pad_134[4];     /* alignment of flags (8 bytes) */
    /* 0x138 */ u64 flags;         /* PHYS_FLAG_* */
    /* 0x140 */ u32 coli_mask;     /* two objects collide only when their masks share a bit (phys_obj_coli_obj):
                                    * 1 << kind; pylons of course 6: 1 (upside down) or 2 */
    /* 0x144 */ void* hit_target;  /* what it hit this frame: the PhysObj (HIT_PHYS) or the Car (HIT_CAR) */
    /* 0x148 */ u32 hit_cars;      /* car: bit n = touched machine n this frame */
    /* 0x14C */ s32 stg_hit_frame; /* g_frame_counter of the last HIT_STG */
    /* 0x150 */ s32 land_frame;    /* g_frame_counter of the last frame with LAND */
    /* 0x154 */ s32 shown_frames;  /* frames it has been shown: bg_cas.c counts it for the coins, which fade out and
                                    * vanish at a life of 120 or 240 frames; cleared when one appears and by a reset */
    /* 0x158 */ s32 unk_158;        /* cleared while LAND2STAND is not set; never read */
    /* 0x15C */ s32 anim_frame;     /* OBEY_STCOLI: frame of its course animation (60 per second; negative:
                                     * waits); ROCK: starts at -20 * ColiCourseAnimPoint.start_delay */
    /* 0x160 */ ColiCurveSet* anim; /* ROCK: animation curves of its course entry */
    /* 0x164 */ Vec* anim_scale;    /* ROCK: scale of its course entry */
    /* 0x168 */ Vec* anim_rot;      /* ROCK: rotation (degrees) of its course entry */
    /* 0x16C */ Vec* anim_pos;      /* ROCK: position of its course entry */
    /* 0x170 */ Vec car_momentum;   /* INFCAR: Car.momentum after the last hit by a machine */
    /* 0x17C */ u8 unused_17C[0x24]; /* not used by the game */
    /* 0x1A0 */ f32 cyl_radius; /* CYLINDER: radius (PYLON: radius) */
    /* 0x1A4 */ f32 cyl_height; /* CYLINDER: height (PYLON: 2 * radius) */
} PhysObj;                      /* size = 0x1A8 (console) */

/* One object group (s_phys_groups, one per kind). */
typedef struct PhysGroup {
    /* 0x0 */ PhysObj* objs; /* [count], allocated by phys_alloc_objects */
    /* 0x4 */ s16 count;
    /* 0x6 */ u8 pad_6[2];
} PhysGroup; /* size = 0x8 (console) */

/* The shadow texture of the ROCK objects (s_phys_shadow, set up by phys_shadow_init when there are rocks):
 * phys_draw_post_bg lays it over the screen; phys_shadow_mat_callback projects it onto course objects through the light
 * matrices. */
typedef struct PhysShadow {
    /* 0x000 */ u32 flags;         /* bit 31: active */
    /* 0x004 */ Mtx light_mtx[10]; /* [light_count]: the projections of the texture (phys_shadow_mat_callback) */
    /* 0x1E4 */ s16 light_count;
    /* 0x1E6 */ u8 unused_1E6[6]; /* not used by the game */
    /* 0x1EC */ f32 frustum_t; /* the C_MTXLightFrustum parameters of the projection */
    /* 0x1F0 */ f32 frustum_b;
    /* 0x1F4 */ f32 frustum_l;
    /* 0x1F8 */ f32 frustum_r;
    /* 0x1FC */ f32 frustum_n;
    /* 0x200 */ f32 scale_s;
    /* 0x204 */ f32 scale_t;
    /* 0x208 */ f32 trans_s;
    /* 0x20C */ f32 trans_t;
    /* 0x210 */ CarView view;     /* car.c's render-to-texture view the shadow is drawn into: set up and its
                                   * texture allocated by phys_shadow_init, rendered every frame by
                                   * phys_shadow_pre_render (with phys_shadow_draw), freed by phys_free */
    /* 0x274 */ GXTexObj tex_obj;
} PhysShadow; /* size = 0x294 (console) */

#define PHYS_SHADOW_ACTIVE 0x80000000u

/* The state of the physics test (s_phys_test; a debug scene of phys.c the game never runs: phys_test_*). */
typedef struct PhysTest {
    /* 0x00 */ s16 param;        /* parameter edited by phys_test_edit_params (0 restitution .. 4 drag) */
    /* 0x02 */ s16 mode;         /* the cannon: 0 the first object waits at it, 1 fire, 2 fired */
    /* 0x04 */ Vec floor_normal; /* up of the floor plane (turned by floor_angle) */
    /* 0x10 */ Vec launch_pos;   /* the cannon's muzzle (50 units from the origin) */
    /* 0x1C */ f32 launch_speed; /* per frame (shown x 216 as km/h) */
    /* 0x20 */ Vec launch_vel;
    /* 0x2C */ s16 floor_angle; /* degrees about z */
    /* 0x2E */ s16 count;       /* number of objects set up */
    /* 0x30 */ s16 cannon_rot_z;
    /* 0x32 */ s16 cannon_rot_y;
} PhysTest; /* size = 0x34 */

/* The words phys.c reads from the work blocks of the backgrounds (BackgroundWork.work) of the venues
 * that have physics objects. The bg_*.c units own the blocks (not decompiled yet; move these there).
 * Backgrounds 1 and 13 (Casino Palace, bg_cas.c): the first word; background 6 (Lightning, bg_lig.c):
 * the word at 0xFD64. It is the index of the course scene object whose model the FLAG0 (background 1),
 * COIN (13) or ETANK (6) objects use. */
typedef struct PhysBgWorkHead {
    /* 0x0000 */ s32 phys_object;
} PhysBgWorkHead;
/* Background 6's block is bg_lig.c's BgLigWork (its phys_object is at 0xFD64 on the console only). */
typedef BgLigWork PhysBgWorkLig;

/* A printf-like output of the debug info (font.c's main_rel 0x4AE0C or print_printf). */
typedef void (*PhysPrintFunc)(const char* format, ...);

/* --- functions --- */

void phys_obj_draw_hit_vectors(PhysObj* obj);
void phys_obj_draw_vectors(PhysObj* obj);
void phys_obj_draw(PhysObj* obj);
void phys_vec_split(const Vec* v, const Vec* axis, Vec* along, Vec* across, f32 len_along, f32 len_across);
void phys_obj_stand_up(PhysObj* obj, const Vec* up);
void phys_obj_follow_anim(PhysObj* obj);
s16 phys_cylinder_cap_hit_plane(const Vec* prev, const Vec* pos, Mtx mtx, const Vec* plane_pos, const Vec* plane_normal,
                                Vec* push, Vec* contact, f32 radius);
s16 phys_cylinder_hit_plane(const Vec* prev, const Vec* pos, Mtx mtx, const Vec* plane_pos, const Vec* plane_normal,
                            Vec* push, Vec* contact, f32 radius, f32 height);
void phys_collide_velocities(const Vec* normal, const Vec* vel_a, const Vec* vel_b, Vec* out_a, Vec* out_b, f32 speed_a,
                             f32 speed_b, f32 mass_a, f32 mass_b, f32 restitution, f32 unused);
BOOL phys_obj_coli_car(Car* car, PhysObj* obj);
BOOL phys_obj_coli_stage(PhysObj* obj);
BOOL phys_obj_coli_obj(PhysObj* a, PhysObj* b);
void phys_obj_coli_objs(PhysObj* obj, PhysObj* objs, s16 count);
void phys_obj_reset(PhysObj* obj, const char* fields);
void phys_alloc_objects(void);
void phys_obj_find_model(PhysObj* obj);
void phys_obj_setup(s16 kind, s16 index, PhysObj* obj);
void phys_place_on_track(void);
void phys_place_from_course(void);
void phys_init(void);
void phys_free(void);
void phys_reset(void);
void phys_draw(void);
void phys_draw_post_bg(void);
void phys_update_objects(PhysObj* objs, s16 count);
void phys_update(void);
void phys_obj_print_info(PhysObj* obj, s16 x, s16 y, PhysPrintFunc print);
void phys_obj_print_info_on_screen(PhysObj* obj, PhysPrintFunc print);
void phys_obj_print_flags_on_screen(PhysObj* obj, PhysPrintFunc print);
void phys_obj_print_speed_on_screen(PhysObj* obj, PhysPrintFunc print);
s16 phys_get_count(s16 kind);
PhysObj* phys_get_obj(s16 kind, s16 index);
s16 phys_get_remaining_count(s16 kind);
s16 phys_obj_get_index(PhysObj* obj);
s16 phys_obj_get_kind(PhysObj* obj);
f32 phys_obj_get_alpha(PhysObj* obj);
s16 phys_obj_get_sect(PhysObj* obj);
Vec* phys_obj_get_pos(PhysObj* obj);
Vec* phys_obj_get_vel(PhysObj* obj);
f32 phys_obj_get_speed(PhysObj* obj);
Vec* phys_obj_get_rot(PhysObj* obj);
Vec* phys_obj_get_scale(PhysObj* obj);
BOOL phys_obj_test_flags(PhysObj* obj, u64 mask);
f32 phys_obj_get_restitution(PhysObj* obj);
f32 phys_obj_get_mass(PhysObj* obj);
f32 phys_obj_get_friction_static(PhysObj* obj);
f32 phys_obj_get_friction_kinetic(PhysObj* obj);
u32 phys_obj_get_hit_cars(PhysObj* obj);
Vec* phys_obj_get_force(PhysObj* obj);
Vec* phys_obj_get_accel(PhysObj* obj);
Vec* phys_obj_get_omega(PhysObj* obj);
f32 phys_obj_get_radius(PhysObj* obj);
f32 phys_obj_get_drag(PhysObj* obj);
void phys_obj_set_alpha(PhysObj* obj, f32 alpha);

void phys_obj_set_rot(PhysObj* obj, const Vec* rot);
void phys_obj_set_scale(PhysObj* obj, const Vec* scale);
void phys_obj_set_normal(PhysObj* obj, const Vec* normal);
void phys_obj_set_restitution(PhysObj* obj, f32 restitution);
void phys_obj_set_mass(PhysObj* obj, f32 mass);
void phys_obj_set_friction_static(PhysObj* obj, f32 friction);
void phys_obj_set_force(PhysObj* obj, const Vec* force);
void phys_obj_set_accel(PhysObj* obj, const Vec* accel);
void phys_obj_set_drag(PhysObj* obj, f32 drag);
/* Also called by other units (bg_cas.c). */
void phys_obj_bounce(PhysObj* obj, const Vec* normal, f32 stop_speed);
void phys_obj_set_vel(PhysObj* obj, const Vec* vel);
void phys_obj_set_flags(PhysObj* obj, u64 flags);
void phys_obj_clear_flags(PhysObj* obj, u64 flags);
void phys_obj_set_pos(PhysObj* obj, const Vec* pos);
void phys_obj_set_omega(PhysObj* obj, const Vec* omega);

void phys_test_draw_grid(s16 nx, s16 nz, f32 width, f32 depth);
void phys_test_update_objects(PhysObj* objs, s16 count);
void phys_test_edit_params(PhysObj* objs, s16 count);
void phys_test_draw_help(PhysObj* obj);
void phys_test_init(void);
void phys_test_free(void);
void phys_test_draw(void);
void phys_test_update(void);
GmaModel* phys_gma_find_model(Gma* gma, const char* name);
void phys_shadow_init(f32 width, f32 height);
/* (phys_shadow_mat_callback: a pointer to it is stored by bg_san.c, backgrounds 8/9 Sand Ocean, as
 * BackgroundWork.draw_state[0]) */
void phys_shadow_mat_callback(AvdispMatCallbackArgs* args);
/* Renders the shadow texture of the rocks (the game event "PhysShadowPreRend", registered by game.c). */
void phys_shadow_pre_render(void);
/* The drawing of that view (car.c calls it through a pointer): the shadow volumes of the objects. */
s32 phys_shadow_draw(void* arg);

#endif
