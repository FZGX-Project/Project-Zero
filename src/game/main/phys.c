/* phys.c - rigid-body physics objects of the course (main.rel). See phys.h. */
/* Subsystem document: docs/game/collision.md */
/* clang-format off */
#include "game.h"
#include "main/phys.h"
#include "dol/avdisp_mat.h"
#include "dol/mathutil.h"
#include "dol/mathutil_ext.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/_prolog.h"
#include "main/archive.h"
#include "main/background.h"
#include "main/bg_cas.h"
#include "main/bg_common.h"
#include "main/burner.h"
#include "main/camera.h"
#include "main/car.h"
#include "main/driver.h"
#include "main/font.h"
#include "main/prog.h"
#include "main/relocation.h"
#include "main/stcoli.h"
#include "dol/avdisp.h"
#include "dol/gxutil.h"
#include "main/avline.h"
#include "main/game_c.h"
#include "main/bg_interp.h"
#include "main/sound.h"
#include "main/screen_effect.h"
/* clang-format on */

/* 16-bit angle (0x10000 = full turn) to radians and back, degrees to a 16-bit angle and to radians. */
#define PHYS_S16_TO_RAD 9.58738e-05f
#define PHYS_RAD_TO_S16 10430.378f
#define PHYS_DEG_TO_S16 182.04445f
#define PHYS_DEG_TO_RAD 0.017453292f
/* Gravity per unit of mass and frame (along -normal). */
#define PHYS_GRAVITY (-0.0027222224f)
/* FLT_EPSILON as the double the code compares with. */
#define PHYS_FLT_EPSILON 1.1920928955078125e-07
/* Frames a LATE_VANISH object waits before it fades out (and the default after a revive). */
#define PHYS_VANISH_DELAY 600
/* Squared distance a machine must keep from the home of a vanished RIVIVE object for it to revive. */
#define PHYS_REVIVE_DIST2 22500.0f

/* ---- .bss ---- */

/* s_phys_groups: the object groups, one per PHYS_KIND_*. */
static PhysGroup s_phys_groups[PHYS_KIND_NUM];
/* s_phys_shadow: the shadow texture of the rocks. */
static PhysShadow s_phys_shadow;
/* s_phys_test: the state of the physics test. */
static PhysTest s_phys_test;

/* ---- .data / .rodata ---- */

/* s_phys_test_floor_pos: the point of the physics test's floor plane (.data). */
static Vec s_phys_test_floor_pos = {0.0f, -20.0f, 0.0f};

/* Names of the kinds (.data 0x3DC98-0x3DCDF: the strings and the pointer table after them). */
static const char* const s_phys_kind_names[PHYS_KIND_NUM] = {"PYLON", "FLAG0", "ROCK", "SROCK", "COIN", "ETANK"};

/* s_phys_flag_names: names of the flag bits (bit n = name n; the original copies the table into a local
 * array in phys_obj_print_flags_on_screen). */
static const char* const s_phys_flag_names[PHYS_FLAG_NAME_NUM] = {
    "NODISP",     "NOCALC",     "INFO",         "NOGRAVITY",   "NOCOLI_CAR",    "NOCOLI_STG",
    "NOCOLI_PHYS", "DISPVEC",   "NOAIR",        "INFCAR",      "CARHIT_VANISH", "BY_COLIDATA",
    "FLG_INFO",   "STOP",       "CHK_BYCOL",    "LAND",        "UPD_LOAD_NRM",  "ID_SECT_DISP",
    "NOSENT",     "SENT",       "COLI_DISP",    "DISP_VELOCITY", "DISP_NORMAL", "NOCOLI_SENT",
    "USE_TRNSL",  "OBEY_BG_OP", "DIF_SECT_OK",  "STABLE",      "STAY",          "HIT_PHYS",
    "HIT_STG",    "HIT_CAR",    "LAND2STAND",   "COLI_P_CAR",  "OUTOF_CLIP",    "GET",
    "OBEY_STCOLI", "USE_SHADOW", "IGN_UPVEC",   "DMG_CAR",     "LATE_VANISH",   "RIVIVE",
    "EFFECT",     "POST_BG",    "FLG2",         "FLG1",        "FLG0",
};

/* Track sectors of the pylons of course 6 (phys_place_on_track; a local array initialised from the float
 * pool, lbl_1_rodata_6780 + 0x14C, in the original). Pylons on sectors 81..199 hang upside down. */
static const s16 s_phys_course6_pylon_sects[80] = {
    262, 2,   88,  166, 88,  166, 88,  166, 88,  166, 88,  166, 88,  166, 88,  166, 88,  166, 254, 1,
    88,  166, 88,  166, 88,  167, 88,  167, 88,  167, 88,  167, 88,  167, 88,  167, 90,  168, 92,  168,
    256, 2,   95,  168, 92,  168, 254, 0,   254, 0,   254, 0,   254, 0,   254, 0,   254, 0,   254, 0,
    254, 0,   254, 0,   254, 0,   258, 2,   2,   259, 254, 1,   254, 1,   254, 1,   254, 1,   254, 1,
};

/* ---- helpers (inlined or repeated code in the original) ---- */

/* Length of a vector (x * x + y * y + z * z through mathutil_sqrt). */
static inline f32 phys_vec_len(const Vec* v) { return mathutil_sqrt(ppc_len2(v->x, v->y, v->z)); }

/* `out` = the identity with the translation of `mtx` (the debug arrows are drawn at the object's position
 * without its rotation and scale); leaves matrix A = mtx. */
static inline void phys_translation_mtx(Mtx mtx, Mtx out) {
    MtxPtr mtxa;

    mathutil_mtx_from_identity(out);
    mathutil_mtxA_from_mtx(mtx);
    mtxa = mathutil_scratch()->mtxa;
    out[0][3] = mtxa[0][3];
    out[1][3] = mtxa[1][3];
    out[2][3] = mtxa[2][3];
}

/* Debug: draws common model 7 (an arrow) from matrix A along `v`, 5 * len long (at most 5); nothing when
 * len is about 0. */
static inline void phys_draw_arrow(const Vec* v, f32 len) {
    S16Vec rot;
    f32 s;

    if (fabs(len) < PHYS_FLT_EPSILON) {
        return;
    }
    mathutil_vec_to_euler(v, &rot);
    mathutil_mtxA_rotate_z(rot.z);
    mathutil_mtxA_rotate_y(rot.y);
    mathutil_mtxA_rotate_x(rot.x);
    s = 5.0f * len;
    if (s < 0.0f) {
        s = 0.0f;
    } else if (s > 5.0f) {
        s = 5.0f;
    }
    mathutil_mtxA_scale_xyz(1.0f, 1.0f, s);
    gxutil_load_mtxa();
    objput_draw_model(g_common_gma->models[7].model);
}

/* Which side of the plane (point p0, normal n) two points are on: 1 both on the same side, -1 on
 * opposite sides, 0 one of them (about) on the plane (the product of their distances against eps). */
static inline s16 phys_plane_side(const Vec* n, const Vec* p0, const Vec* a, const Vec* b, f32 eps) {
    f32 d0 = ppc_dot3(n->x, n->y, n->z, p0->x, p0->y, p0->z);
    f32 da = ppc_dot3(n->x, n->y, n->z, a->x, a->y, a->z);
    f32 db = ppc_dot3(n->x, n->y, n->z, b->x, b->y, b->z);
    f32 prod = (-d0 + da) * (-d0 + db);

    if (prod < -eps) {
        return -1;
    }
    if (prod > eps) {
        return 1;
    }
    return 0;
}

/* Sweep test of two spheres: `start` = position of one relative to the other at the start of the frame,
 * `move` = their relative movement in the frame, `radius` = the sum of the radii. Returns whether they
 * touch in the frame and when (*t; 0 when they touch at the start). */
static inline BOOL phys_sweep_spheres(const Vec* start, const Vec* move, f32 radius, f32* t) {
    f32 mm = ppc_len2(move->x, move->y, move->z);
    f32 ss;
    f32 sm;
    f32 c;
    f32 disc;

    if (mm < 1.1920929e-07f) {
        return FALSE;
    }
    ss = ppc_len2(start->x, start->y, start->z);
    sm = ppc_dot3(start->x, start->y, start->z, move->x, move->y, move->z);
    c = ss - radius * radius;
    disc = sm * sm - mm * c;
    if (disc < 0.0f) {
        return FALSE;
    }
    if (c <= 0.0f) {
        *t = 0.0f;
        return TRUE;
    }
    if (c + (sm + (mm + sm)) > 0.0f) {
        if (sm >= 0.0f) {
            return FALSE;
        }
        if (-sm >= mm) {
            return FALSE;
        }
    }
    *t = -(sm + mathutil_sqrt(disc)) / mm;
    return TRUE;
}

/* Separates two touching bodies along `dir` (from body a to body b; dist = the sum of their radii):
 * move_b: b is put 1.5 * dist from a; else move_a: a is put 1.5 * dist from b; otherwise both move
 * 0.01 * dist apart. */
static inline void phys_separate(Vec* pos_a, Vec* pos_b, const Vec* dir, f32 dist, BOOL move_b, BOOL move_a) {
    Vec push;

    if (move_b == TRUE) {
        mathutil_vec_set_len(dir, &push, 1.5f * dist);
        pos_b->x = pos_a->x + push.x;
        pos_b->y = pos_a->y + push.y;
        pos_b->z = pos_a->z + push.z;
    } else if (move_a == TRUE) {
        mathutil_vec_set_len(dir, &push, -(1.5f * dist));
        pos_a->x = pos_b->x + push.x;
        pos_a->y = pos_b->y + push.y;
        pos_a->z = pos_b->z + push.z;
    } else {
        mathutil_vec_set_len(dir, &push, -(0.01f * dist));
        pos_a->x = pos_a->x + push.x;
        pos_a->y = pos_a->y + push.y;
        pos_a->z = pos_a->z + push.z;
        push.x *= -1.0f;
        push.y *= -1.0f;
        push.z *= -1.0f;
        pos_b->x = pos_b->x + push.x;
        pos_b->y = pos_b->y + push.y;
        pos_b->z = pos_b->z + push.z;
    }
}

/* ---- functions ---- */

/* Debug (DISPVEC): a line from the object to what it hit this frame and, at the object, its velocity
 * split into the part towards the hit (red arrow) and across it (green); for a machine also the
 * machine's momentum split the same way, at the machine. */
/* @orig main_rel 0x000DCFA4 */
void phys_obj_draw_hit_vectors(PhysObj* obj) {
    static const GXColor line_color = {0x00, 0xFF, 0x00, 0xFF};
    Vec target;
    Vec line[2];
    Vec dir;
    Vec along;
    Vec across;
    Mtx m;
    Car* car;

    if (obj->hit_target == NULL) {
        return;
    }
    if (obj->flags & PHYS_FLAG_HIT_PHYS) {
        mem_copy_fast(&target, &((PhysObj*)obj->hit_target)->pos, sizeof(Vec));
    } else if (obj->flags & PHYS_FLAG_HIT_CAR) {
        mem_copy_fast(&target, &((Car*)obj->hit_target)->pos, sizeof(Vec));
    } else {
        return;
    }
    /* A green line (width 20) from the object to what it hit, in world positions under matrix B. */
    avline_set_width(20);
    mathutil_mtxA_from_identity();
    mathutil_mtxA_tf_point(&obj->pos, &line[0]);
    mathutil_mtxA_tf_point(&target, &line[1]);
    mathutil_mtxA_from_mtxB();
    gxutil_load_mtxa();
    avline_draw_strip(2, line, line_color);

    dir.x = target.x - obj->pos.x;
    dir.y = target.y - obj->pos.y;
    dir.z = target.z - obj->pos.z;
    /* Arrows at the object: matrix B times its translation only (not its rotation or scale). */
    phys_translation_mtx(obj->mtx, m);
    mathutil_mtxA_from_mtxB_mult_mtx(m);
    /* along = the velocity part along dir (target - object), across = the part across it. */
    phys_vec_split(&obj->vel, &dir, &along, &across, obj->speed, obj->speed);
    mathutil_mtxA_push();
    objput_set_color_add_rgba(1.0f, 0.0f, 0.0f, 1.0f);
    phys_draw_arrow(&along, phys_vec_len(&along));
    mathutil_mtxA_pop();
    objput_set_color_add_rgba(0.0f, 1.0f, 0.0f, 1.0f);
    phys_draw_arrow(&across, phys_vec_len(&across));
    objput_set_color_add_rgba(0.0f, 0.0f, 0.0f, 0.0f);

    if (!(obj->flags & PHYS_FLAG_HIT_CAR)) {
        return;
    }
    dir.x = target.x - obj->pos.x;
    dir.y = target.y - obj->pos.y;
    dir.z = target.z - obj->pos.z;
    car = (Car*)obj->hit_target;
    phys_translation_mtx(car->body_mtx, m);
    mathutil_mtxA_from_mtxB_mult_mtx(m);
    phys_vec_split(&car->momentum, &dir, &along, &across, car->speed, car->speed);
    mathutil_mtxA_push();
    objput_set_color_add_rgba(1.0f, 0.0f, 0.0f, 1.0f);
    phys_draw_arrow(&along, phys_vec_len(&along));
    mathutil_mtxA_pop();
    objput_set_color_add_rgba(0.0f, 1.0f, 0.0f, 1.0f);
    phys_draw_arrow(&across, phys_vec_len(&across));
    objput_set_color_add_rgba(0.0f, 0.0f, 0.0f, 0.0f);
}

/* Debug (DISPVEC): hides the object (alpha 0) and draws arrows of its velocity, its force (yellow) and its
 * angular velocity (green), the hit vectors, a small red sphere at its contact point and the contact
 * plane. Only objects with an index up to 100. */
/* @orig main_rel 0x000DD4DC */
void phys_obj_draw_vectors(PhysObj* obj) {
    Mtx m;

    phys_obj_set_alpha(obj, 0.0f);
    if (obj->index > 100) {
        return;
    }
    phys_translation_mtx(obj->mtx, m);
    mathutil_mtxA_from_mtxB_mult_mtx(m);
    phys_draw_arrow(&obj->vel, obj->speed);
    objput_set_color_add_rgba(1.0f, 1.0f, 0.0f, 1.0f);
    mathutil_mtxA_from_mtxB_mult_mtx(m);
    phys_draw_arrow(&obj->force, phys_vec_len(&obj->force));
    objput_set_color_add_rgba(0.0f, 0.0f, 0.0f, 0.0f);

    phys_obj_draw_hit_vectors(obj);

    phys_translation_mtx(obj->mtx, m);
    mathutil_mtxA_from_mtxB_mult_mtx(m);
    objput_set_color_add_rgba(0.0f, 1.0f, 0.0f, 0.0f);
    phys_draw_arrow(&obj->omega, phys_vec_len(&obj->omega));
    objput_set_color_add_rgba(0.0f, 0.0f, 0.0f, 0.0f);

    mathutil_mtxA_from_mtxB_mult_mtx(obj->mtx);
    mathutil_mtxA_translate(&obj->contact_local);
    mathutil_mtxA_scale_s(0.1f);
    gxutil_load_mtxa();
    objput_set_alpha(0.5f);
    objput_set_color_add_rgba(1.0f, 0.0f, 0.0f, 0.0f);
    objput_draw_model(g_common_gma->models[4].model);
    objput_set_color_add_rgba(0.0f, 0.0f, 0.0f, 0.0f);

    mathutil_mtx_from_identity(m);
    mathutil_mtxA_from_translate(&obj->contact_pos);
    mathutil_mtxA_to_mtx(m);
    mathutil_mtxA_from_mtxB_mult_mtx(m);
    mathutil_mtxA_rotate_x(-0x4000);
    mathutil_mtxA_scale_s(10.0f);
    gxutil_load_mtxa();
    objput_draw_model(g_common_gma->models[5].model);
}

/* port: the frame-interpolation tag of an object's draws (docs/FRAMERATE.md "Tags (0.2.0)", presentation only): part 0
 * the object, 1..4 its sub-objects, placed by `world` (model -> world). Objects outside the id range get no tag.
 * Nothing while interpolation is off (fixed 60: GXPortInterpActive). */
static inline void phys_obj_interp_tag(const PhysObj* obj, u32 part, const Mtx world) {
    if (!GXPortInterpActive()) {
        return;
    }
    if (obj->index >= 0 && obj->index < 512 && obj->kind >= 0 && obj->kind < 16) {
        GXPortInterpObjectEx(BG_INTERP_ID_PHYS + ((u32)obj->kind << 12) + ((u32)obj->index << 3) + part, NULL, world,
                             NULL, 0);
    } else {
        GXPortInterpObjectEnd();
    }
}

/* Draws one object (not NODISP): OBEY_BG_OP objects draw their course scene objects (FLAG0 / ETANK turning
 * 6 degrees per frame) at the object's matrix, faded by its alpha; others draw their model when its
 * bounding sphere is in view (else OUTOF_CLIP). Then the debug drawings its flags ask for. */
/* @orig main_rel 0x000DD890 */
void phys_obj_draw(PhysObj* obj) {
    Mtx m;
    ColiObject* scene_obj;
    s16 i;

    if (obj == NULL) {
        return;
    }
    if (obj->flags & PHYS_FLAG_NODISP) {
        return;
    }
    if (obj->flags & PHYS_FLAG_DISPVEC) {
        phys_obj_draw_vectors(obj);
    }
    if (obj->flags & PHYS_FLAG_CHK_BYCOL) {
        if (obj->flags & PHYS_FLAG_HIT_STG) {
            objput_set_color_add_rgba(0.0f, 0.0f, 1.0f, 1.0f);
        }
        if (obj->flags & PHYS_FLAG_STABLE) {
            objput_set_color_add_rgba(1.0f, 1.0f, 0.0f, 1.0f);
        }
        if (obj->flags & PHYS_FLAG_LAND) {
            objput_set_color_add_rgba(0.0f, 1.0f, 0.0f, 1.0f);
        }
        if (obj->flags & PHYS_FLAG_LAND2STAND) {
            objput_set_color_add_rgba(0.0f, 1.0f, 1.0f, 1.0f);
        }
    }
    mathutil_mtxA_from_mtxB_mult_mtx(obj->mtx);
    if (obj->flags & PHYS_FLAG_OBEY_BG_OP) {
        scene_obj = &g_coli_course->objects[obj->object];
        scene_obj->flags &= ~0x80000000u;
        scene_obj->fade = 1.0f - phys_obj_get_alpha(obj);
        mathutil_mtxA_from_mtx(obj->mtx);
        if (obj->kind == PHYS_KIND_ETANK || obj->kind == PHYS_KIND_FLAG0) {
            mathutil_mtxA_rotate_y((s16)(s32)(PHYS_DEG_TO_S16 * (f32)((u32)g_frame_counter * 6u % 360u)));
        }
        mathutil_mtxA_to_mtx(m);
        phys_obj_interp_tag(obj, 0, m); /* port: (above), the spin included */
        bg_objects_draw(g_coli_course->objects, obj->object, obj->object, m);
        scene_obj->flags |= 0x80000000u;
        for (i = 0; i < 4; i++) {
            if (obj->sub_objects[i] != -1) {
                scene_obj = &g_coli_course->objects[obj->sub_objects[i]];
                scene_obj->flags &= ~0x80000000u;
                scene_obj->fade = 1.0f - phys_obj_get_alpha(obj);
                mathutil_mtxA_from_mtx(obj->mtx);
                mathutil_mtxA_to_mtx(m);
                phys_obj_interp_tag(obj, 1u + (u32)i, m); /* port: (above) */
                bg_objects_draw(g_coli_course->objects, obj->sub_objects[i], obj->sub_objects[i], m);
                scene_obj->flags |= 0x80000000u;
            }
        }
        GXPortInterpObjectEnd(); /* port: (above) */
    } else {
        f32 max_scale;

        obj->flags |= PHYS_FLAG_OUTOF_CLIP;
        /* MAX(MAX(x, y), z), the inner one evaluated twice */
        max_scale = ((obj->scale.x > obj->scale.y) ? obj->scale.x : obj->scale.y) > obj->scale.z
                        ? ((obj->scale.x > obj->scale.y) ? obj->scale.x : obj->scale.y)
                        : obj->scale.z;
        /* port: the original reads the bounding sphere through obj->model even when it is NULL (objects
         * without a model and without OBEY_BG_OP); natively those count as not in view */
        if (obj->model != NULL && view_frustum_test_sphere_scaled(&obj->model->center, obj->model->radius, max_scale) &&
            0.0f != phys_obj_get_alpha(obj)) {
            obj->flags &= ~PHYS_FLAG_OUTOF_CLIP;
            gxutil_load_mtxa();
            objput_set_alpha(obj->alpha);
            if (obj->model == NULL) {
                return;
            }
            /* port: (above); the translucent ones are queued and keep the tag (GXPortInterpQueue) */
            phys_obj_interp_tag(obj, 0, obj->mtx);
            if (obj->flags & PHYS_FLAG_USE_TRNSL) {
                objput_draw_model_sorted_at(obj->model, 1);
            } else {
                objput_draw_model(obj->model);
            }
            GXPortInterpObjectEnd(); /* port: (above) */
        }
    }
    if (obj->flags & PHYS_FLAG_COLI_DISP) {
        mathutil_mtxA_from_mtxB_mult_mtx(obj->mtx);
        switch (obj->shape) {
            case PHYS_SHAPE_CYLINDER:
                mathutil_mtxA_scale_xyz(obj->cyl_radius, obj->cyl_height, obj->cyl_radius);
                gxutil_load_mtxa();
                objput_set_alpha(0.5f);
                objput_draw_model(g_common_gma->models[3].model);
                break;
            default:
                mathutil_mtxA_scale_s(obj->radius);
                gxutil_load_mtxa();
                objput_set_alpha(0.5f);
                objput_draw_model(g_common_gma->models[4].model);
                break;
        }
    }
    if (obj->flags & PHYS_FLAG_DISP_NORMAL) {
        phys_translation_mtx(obj->mtx, m);
        mathutil_mtxA_from_mtxB_mult_mtx(m);
        objput_set_color_add_rgba(0.0f, 1.0f, 1.0f, 1.0f);
        phys_draw_arrow(&obj->normal, phys_vec_len(&obj->normal));
        objput_set_color_add_rgba(0.0f, 0.0f, 0.0f, 0.0f);
    }
    if ((obj->flags & PHYS_FLAG_INFO) || (obj->flags & PHYS_FLAG_ID_SECT_DISP)) {
        phys_obj_print_info_on_screen(obj, print_printf);
    }
    if (obj->flags & PHYS_FLAG_FLG_INFO) {
        phys_obj_print_flags_on_screen(obj, print_printf);
    }
    if (obj->flags & PHYS_FLAG_DISP_VELOCITY) {
        phys_obj_print_speed_on_screen(obj, print_printf);
    }
    objput_set_color_add_rgba(0.0f, 0.0f, 0.0f, 0.0f);
}

/* The code of phys_vec_split, which the original also inlined into some of its callers in this file (its fused
 * operations count where it is written: docs/FLOATS.md). */
static inline void phys_vec_split_code(const Vec* v, const Vec* axis, Vec* along, Vec* across, f32 len_along,
                                       f32 len_across) {
    Vec tmp;
    Vec a;
    f32 c;
    f32 s;
    f32 scale;

    c = mathutil_vec_dot_normalized_safe(v, axis);
    s = mathutil_sqrt(1.0f - c * c);
    mem_copy_fast(along, axis, sizeof(Vec));
    mathutil_vec_set_len(along, along, len_along * c);
    mem_copy_fast(&tmp, v, sizeof(Vec));
    /* (v x axis) x axis: the part of v across axis */
    across->x = ppc_fnmsubs(tmp.z, axis->y, tmp.y * axis->z);
    across->y = ppc_fnmsubs(tmp.x, axis->z, tmp.z * axis->x);
    across->z = ppc_fnmsubs(tmp.y, axis->x, tmp.x * axis->y);
    a = *across;
    across->x = ppc_fnmsubs(a.z, axis->y, a.y * axis->z);
    across->y = ppc_fnmsubs(a.x, axis->z, a.z * axis->x);
    across->z = ppc_fnmsubs(a.y, axis->x, a.x * axis->y);
    if (ppc_len2(across->x, across->y, across->z) > 0.0f) {
        mathutil_vec_normalize_len(across);
    }
    if (!(ppc_dot3(tmp.x, tmp.y, tmp.z, across->x, across->y, across->z) > 0.0f)) {
        across->x *= -1.0f;
        across->y *= -1.0f;
        across->z *= -1.0f;
    }
    scale = len_across * s;
    across->x *= scale;
    across->y *= scale;
    across->z *= scale;
}

/* Splits `v` against the direction `axis`: *along = the part along axis, len_along * cos long; *across =
 * the part across it, len_across * sin long, on v's side (cos: of the angle between v and axis). */
/* @orig main_rel 0x000DDF80 */
void phys_vec_split(const Vec* v, const Vec* axis, Vec* along, Vec* across, f32 len_along, f32 len_across) {
    phys_vec_split_code(v, axis, along, across, len_along, len_across);
}

/* The code of phys_obj_bounce, which the original also inlined into some of its callers in this file (its fused
 * operations count where it is written: docs/FLOATS.md). */
static inline void phys_obj_bounce_code(PhysObj* obj, const Vec* normal, f32 stop_speed) {
    Vec along;
    Vec across;
    f32 c;
    f32 speed;
    f32 damp;
    BOOL stop;

    if (obj->flags & PHYS_FLAG_LAND) {
        return;
    }
    c = mathutil_vec_dot_normalized_safe(&obj->vel, normal);
    if (c > 0.0f) {
        return;
    }
    speed = obj->speed;
    /* (phys_vec_split inlined) */
    phys_vec_split_code(&obj->vel, normal, &along, &across, speed * -obj->restitution, speed);
    if (stop_speed < 0.0f) {
        stop = FALSE;
    } else if (ppc_len2(along.x, along.y, along.z) <= stop_speed * stop_speed) {
        mem_set_fast(&along, 0, sizeof(Vec));
        stop = TRUE;
    } else {
        stop = FALSE;
    }
    if (stop == TRUE) {
        obj->flags |= PHYS_FLAG_LAND;
        if (!(obj->flags & PHYS_FLAG_STABLE)) {
            obj->flags |= PHYS_FLAG_LAND2STAND;
        }
    }
    obj->vel.x = along.x + across.x;
    obj->vel.y = along.y + across.y;
    obj->vel.z = along.z + across.z;
    damp = 1.0f - obj->friction_static;
    obj->omega.x *= damp;
    obj->omega.y *= damp;
    obj->omega.z *= damp;
}

/* Bounces the object off a surface with `normal` (unless LAND, and only while it moves into the surface):
 * the velocity part along the normal is reversed and scaled by the restitution, the part along the
 * surface is kept. When the bounce is not faster than stop_speed (if that is not negative) the object
 * lands (LAND; LAND2STAND unless STABLE). The angular velocity is damped by the static friction. */
/* @orig main_rel 0x000DE180 */
void phys_obj_bounce(PhysObj* obj, const Vec* normal, f32 stop_speed) {
    phys_obj_bounce_code(obj, normal, stop_speed);
}

/* LAND2STAND cylinders: sets the angular velocity that turns the object (a tenth per frame) so that it
 * stands on `up`, or falls over onto its side when its top is beyond the contact point; objects out of
 * view are turned onto a random axis at once. */
/* @orig main_rel 0x000DE4B0 */
void phys_obj_stand_up(PhysObj* obj, const Vec* up) {
    Vec axis = {0.0f, 1.0f, 0.0f};
    Vec dir;
    Quaternion q;
    S16Vec rot;
    Vec w;

    if (!(obj->flags & PHYS_FLAG_LAND2STAND)) {
        return;
    }
    switch (obj->shape) {
        case PHYS_SHAPE_CYLINDER:
            break;
        default:
            return;
    }
    if (obj->flags & PHYS_FLAG_OUTOF_CLIP) {
        Vec y_axis = {0.0f, 1.0f, 0.0f};
        Vec x_axis = {1.0f, 0.0f, 0.0f};
        s32 r;

        mathutil_mtxA_from_mtx(obj->mtx);
        /* the game's random numbers (g_rand_seed, inlined) */
        g_rand_seed = g_rand_seed * 0x676A4B6Bu + 0x33CBu;
        r = (s32)((g_rand_seed >> 16) & 0x7FFF);
        if (r % 2 != 0) {
            mathutil_mtxA_tf_vec(&y_axis, &y_axis);
            mathutil_vec_normalize_len(&y_axis);
            mem_copy_fast(&dir, &y_axis, sizeof(Vec));
        } else {
            mathutil_mtxA_tf_vec(&x_axis, &x_axis);
            mathutil_vec_normalize_len(&x_axis);
            mem_copy_fast(&dir, &x_axis, sizeof(Vec));
        }
        mathutil_quat_from_dirs(&q, &dir, up);
        mathutil_mtxA_from_quat(&q);
        mathutil_mtxA_to_euler_zyx_v(&rot);
        w.x = PHYS_S16_TO_RAD * (f32)rot.x;
        w.y = PHYS_S16_TO_RAD * (f32)rot.y;
        w.z = PHYS_S16_TO_RAD * (f32)rot.z;
        phys_obj_set_rot(obj, &w);
        return;
    }
    {
        BOOL upright = FALSE;
        Vec top;
        Vec contact;
        Vec arm;
        Vec c;
        Vec e;

        top.x = 0.0f;
        top.y = 1.5f * obj->contact_local.y;
        top.z = 0.0f;
        if (0.0f == obj->contact_local.x && 0.0f == obj->contact_local.y && 0.0f == obj->contact_local.z) {
            return;
        }
        mathutil_mtxA_from_mtx(obj->mtx);
        mathutil_mtxA_tf_point(&top, &top);
        mathutil_mtxA_tf_point(&obj->contact_local, &contact);
        mathutil_mtxA_tf_vec(&obj->contact_local, &arm);
        mathutil_mtxA_tf_vec(&axis, &axis);
        mathutil_vec_normalize_len(&axis);
        /* c = arm x up, e = c x up: the direction across the tipping edge */
        c.x = ppc_fnmsubs(arm.z, up->y, arm.y * up->z);
        c.y = ppc_fnmsubs(arm.x, up->z, arm.z * up->x);
        c.z = ppc_fnmsubs(arm.y, up->x, arm.x * up->y);
        e.x = ppc_fnmsubs(c.z, up->y, c.y * up->z);
        e.y = ppc_fnmsubs(c.x, up->z, c.z * up->x);
        e.z = ppc_fnmsubs(c.y, up->x, c.x * up->y);
        if (phys_plane_side(&e, &contact, &top, &obj->pos, 1.1920929e-07f) > 0) {
            upright = TRUE;
        }
        if (upright == TRUE) {
            mem_copy_fast(&dir, &axis, sizeof(Vec));
        } else {
            dir.x = ppc_fnmsubs(c.z, axis.y, c.y * axis.z);
            dir.y = ppc_fnmsubs(c.x, axis.z, c.z * axis.x);
            dir.z = ppc_fnmsubs(c.y, axis.x, c.x * axis.y);
            mathutil_vec_normalize_len(&dir);
        }
        if (ppc_dot3(up->x, up->y, up->z, dir.x, dir.y, dir.z) < 0.0f) {
            dir.x *= -1.0f;
            dir.y *= -1.0f;
            dir.z *= -1.0f;
        }
        mathutil_quat_from_dirs(&q, &dir, up);
        mathutil_mtxA_from_quat(&q);
        mathutil_mtxA_to_euler_zyx_v(&rot);
        w.x = PHYS_S16_TO_RAD * (f32)rot.x;
        w.y = PHYS_S16_TO_RAD * (f32)rot.y;
        w.z = PHYS_S16_TO_RAD * (f32)rot.z;
        obj->omega.x = w.x * 0.1f;
        obj->omega.y = w.y * 0.1f;
        obj->omega.z = w.z * 0.1f;
    }
}

/* OBEY_STCOLI objects (the rocks): placed every frame by the transform and animation of their course
 * entry at anim_frame / 60 seconds (anim_frame counts up unless STOP). In story mode a rock
 * (PHYS_KIND_ROCK) whose curve 4 (the y translation) has a larger slope one frame later plays a sound
 * when the first machine is within 1000 units: 0xA90A0000..0300 by that slope growth (over 5), the
 * distance (within 500) and the rock's scale.x (over 20). */
/* @orig main_rel 0x000DE9C4 */
void phys_obj_follow_anim(PhysObj* obj) {
    f32 t = (f32)obj->anim_frame / 60.0f;
    ColiCurveSet* curves;
    MtxPtr mtxa;
    S16Vec rot;
    f32 tz;
    f32 ty;
    f32 tx;

    if (obj->anim_frame < 0) {
        t = 0.0f;
    }
    /* Matrix A: the entry position and rotation (degrees), then at time t the curves 3, 4, 5 as the x, y, z
     * translation and the curves 2, 1, 0 as the z, y, x rotation (degrees). */
    curves = obj->anim;
    mathutil_mtxA_push();
    mathutil_mtxA_from_translate(obj->anim_pos);
    mathutil_mtxA_rotate_z((s16)(s32)(PHYS_DEG_TO_S16 * obj->anim_rot->z));
    mathutil_mtxA_rotate_y((s16)(s32)(PHYS_DEG_TO_S16 * obj->anim_rot->y));
    mathutil_mtxA_rotate_x((s16)(s32)(PHYS_DEG_TO_S16 * obj->anim_rot->x));
    tz = anim_curve_eval(curves->curves[5].count, curves->curves[5].keys, t);
    ty = anim_curve_eval(curves->curves[4].count, curves->curves[4].keys, t);
    tx = anim_curve_eval(curves->curves[3].count, curves->curves[3].keys, t);
    mathutil_mtxA_translate_xyz(tx, ty, tz);
    mathutil_mtxA_rotate_z(
        (s16)(s32)(PHYS_DEG_TO_S16 * anim_curve_eval(curves->curves[2].count, curves->curves[2].keys, t)));
    mathutil_mtxA_rotate_y(
        (s16)(s32)(PHYS_DEG_TO_S16 * anim_curve_eval(curves->curves[1].count, curves->curves[1].keys, t)));
    mathutil_mtxA_rotate_x(
        (s16)(s32)(PHYS_DEG_TO_S16 * anim_curve_eval(curves->curves[0].count, curves->curves[0].keys, t)));
    mtxa = mathutil_scratch()->mtxa;
    obj->pos.x = mtxa[0][3];
    obj->pos.y = mtxa[1][3];
    obj->pos.z = mtxa[2][3];
    mathutil_mtxA_to_euler_zyx_v(&rot);
    obj->rot.x = PHYS_S16_TO_RAD * (f32)rot.x;
    obj->rot.y = PHYS_S16_TO_RAD * (f32)rot.y;
    obj->rot.z = PHYS_S16_TO_RAD * (f32)rot.z;
    mathutil_mtxA_pop();
    if (!(obj->flags & PHYS_FLAG_STOP)) {
        obj->anim_frame++;
    }
    /* y_now / y_next: the slope of curve 4 (the y translation) now and one frame later; the sound
     * plays when the slope grows, the first machine within 1000 units (dist2 < 1000000). */
    if (g_game_mode == MD_STORY && obj->kind == PHYS_KIND_ROCK) {
        f32 t_next = (f32)obj->anim_frame / 60.0f;
        f32 y_now = anim_curve_slope(curves->curves[4].count, curves->curves[4].keys, t);
        f32 y_next = anim_curve_slope(curves->curves[4].count, curves->curves[4].keys, t_next);

        if (y_now < y_next) {
            Car* car = car_get(0);
            f32 dx = car->pos.x - obj->pos.x;
            f32 dy = car->pos.y - obj->pos.y;
            f32 dz = car->pos.z - obj->pos.z;
            f32 dist2 = ppc_len2(dx, dy, dz);

            if (dist2 < 1000000.0f) {
                f32 rise = y_next - y_now;

                if (rise > 5.0f && dist2 < 250000.0f) {
                    if (obj->scale.x > 20.0f) {
                        sound_se_play_at(0xA90A0300, &obj->pos);
                    } else {
                        sound_se_play_at(0xA90A0100, &obj->pos);
                    }
                } else if (rise > 5.0f && obj->scale.x > 20.0f) {
                    sound_se_play_at(0xA90A0200, &obj->pos);
                } else {
                    sound_se_play_at(0xA90A0000, &obj->pos);
                }
            }
        }
    }
}

/* phys_cylinder_cap_hit_plane, the end of both rim cases (written twice in the original): *push = a push of 0.0001
 * times the distance of the rim point (*contact, turned by matrix A) from the plane, along its normal. */
static inline void phys_cap_rim_push(const Vec* contact, const Vec* plane_pos, const Vec* plane_normal, Vec* push) {
    Vec w;
    Vec rel;
    f32 k;

    mathutil_mtxA_tf_vec(contact, &w);
    rel.x = w.x - plane_pos->x;
    rel.y = w.y - plane_pos->y;
    rel.z = w.z - plane_pos->z;
    k = 0.0001f * ppc_dot3(rel.x, rel.y, rel.z, plane_normal->x, plane_normal->y, plane_normal->z);
    push->x = plane_normal->x * k;
    push->y = plane_normal->y * k;
    push->z = plane_normal->z * k;
}

/* An end cap (a disc of `radius`, axis = the y axis of mtx) moving from prev to pos against the plane
 * (plane_pos, plane_normal): 0 no contact; 1 the disc lies flat on the plane (*push: out of it); 3 its
 * rim touches the plane (*contact: the touching rim point in the cap's space, *push: a small push).
 * Leaves matrix A = mtx. */
/* @orig main_rel 0x000DEDC4 */
s16 phys_cylinder_cap_hit_plane(const Vec* prev, const Vec* pos, Mtx mtx, const Vec* plane_pos, const Vec* plane_normal,
                                Vec* push, Vec* contact, f32 radius) {
    Vec axis = {0.0f, 1.0f, 0.0f};
    Vec rel;
    Vec local_normal;
    Vec local_plane_pos;
    s16 side;
    s16 flat;
    f32 dist;
    f32 c;
    f32 d;

    mem_set_fast(contact, 0, sizeof(Vec));
    /* side: 1 prev and pos on one side of the plane, -1 on opposite sides, 0 one of them on it;
     * dist: pos from the plane along its normal. */
    side = phys_plane_side(plane_normal, plane_pos, prev, pos, 0.01f);
    rel.x = pos->x - plane_pos->x;
    rel.y = pos->y - plane_pos->y;
    rel.z = pos->z - plane_pos->z;
    dist = ppc_dot3(rel.x, rel.y, rel.z, plane_normal->x, plane_normal->y, plane_normal->z);
    /* c: the cosine of the plane normal (in the cap's space) against the cap's axis; flat at +-1. */
    mathutil_mtxA_from_mtx(mtx);
    mathutil_mtxA_rigid_inv_tf_vec(plane_normal, &local_normal);
    c = mathutil_vec_dot_normalized_safe(&local_normal, &axis);
    /* Flat: no contact with prev and pos on one side; else push = -1.01 * dist along the normal. */
    if (0.9999999f <= c && 1.0000001f >= c) {
        flat = 1;
    } else if (-1.0000001f <= c && -0.9999999f >= c) {
        flat = -1;
    } else {
        flat = 0;
    }
    if (flat != 0) {
        if (side > 0) {
            return 0;
        }
        mathutil_vec_set_len(plane_normal, push, -1.01f * dist);
        return 1;
    }
    mathutil_mtxA_rigid_inv_tf_point(plane_pos, &local_plane_pos);
    /* Not crossed (side >= 0): contact only when pos is at most radius in front of the plane (dist <= radius, any
     * depth behind it), and only when the plane cuts the cap's disc plane within radius of its centre
     * (|d| / |normal xz|); the rim point on the normal's xz line. */
    if (side >= 0) {
        if (dist > radius) {
            return 0;
        }
        d = -ppc_dot3(local_normal.x, local_normal.y, local_normal.z, local_plane_pos.x, local_plane_pos.y,
                      local_plane_pos.z);
        if ((f32)(fabs(d) * mathutil_rsqrt(ppc_fmadds(local_normal.z, local_normal.z,
                                                      local_normal.x * local_normal.x))) > radius) {
            return 0;
        }
        local_normal.y = 0.0f;
        mathutil_vec_normalize_len(&local_normal);
        contact->x = local_normal.x * radius;
        contact->y = local_normal.y * radius;
        contact->z = local_normal.z * radius;
        if (d * ((local_normal.x * contact->x + local_normal.z * contact->z) - d) > 0.0f) {
            contact->x *= -1.0f;
            contact->y *= -1.0f;
            contact->z *= -1.0f;
        }
        phys_cap_rim_push(contact, plane_pos, plane_normal, push);
    } else {
        /* Crossed (side < 0): always a rim contact. */
        f32 reach;

        d = -ppc_dot3(local_normal.x, local_normal.y, local_normal.z, local_plane_pos.x, local_plane_pos.y,
                      local_plane_pos.z);
        reach = (f32)(fabs(d) * mathutil_rsqrt(ppc_fmadds(local_normal.z, local_normal.z,
                                                          local_normal.x * local_normal.x)));
        local_normal.y = 0.0f;
        mathutil_vec_normalize_len(&local_normal);
        contact->x = local_normal.x * radius;
        contact->y = local_normal.y * radius;
        contact->z = local_normal.z * radius;
        if (reach <= radius) {
            if (d * ((local_normal.x * contact->x + local_normal.z * contact->z) - d) <= 0.0f) {
                contact->x *= -1.0f;
                contact->y *= -1.0f;
                contact->z *= -1.0f;
            }
        } else {
            contact->x *= -1.0f;
            contact->y *= -1.0f;
            contact->z *= -1.0f;
        }
        phys_cap_rim_push(contact, plane_pos, plane_normal, push);
    }
    return 3;
}

/* A cylinder (radius, height; axis = the y axis of mtx, centred on it) moving from prev to pos against the
 * plane (plane_pos, plane_normal): 0 no contact; 2 its side lies on the plane; otherwise the result of
 * its lower end cap (the upper one when the plane faces the other way) against the plane. *contact: the
 * touching point in the cylinder's space; *push: how to push it out of the plane. */
/* @orig main_rel 0x000DF2A4 */
s16 phys_cylinder_hit_plane(const Vec* prev, const Vec* pos, Mtx mtx, const Vec* plane_pos, const Vec* plane_normal,
                            Vec* push, Vec* contact, f32 radius, f32 height) {
    Vec axis = {0.0f, 1.0f, 0.0f};
    Vec rel;
    Vec local_normal;
    f32 dist;
    f32 c;

    mathutil_mtxA_from_mtx(mtx);
    rel.x = pos->x - plane_pos->x;
    rel.y = pos->y - plane_pos->y;
    rel.z = pos->z - plane_pos->z;
    dist = ppc_dot3(rel.x, rel.y, rel.z, plane_normal->x, plane_normal->y, plane_normal->z);
    /* No contact when pos is farther from the plane than sqrt(height^2 + radius^2). */
    if (dist * dist > ppc_fmadds(height, height, radius * radius)) {
        mem_set_fast(contact, 0, sizeof(Vec));
        return 0;
    }
    /* c: the cosine of the plane normal (in the cylinder's space) against its axis. */
    mathutil_mtxA_rigid_inv_tf_vec(plane_normal, &local_normal);
    c = mathutil_vec_dot_normalized_safe(&axis, &local_normal);
    /* Axis nearly parallel to the plane: test the side. */
    if (fabs(c) < PHYS_FLT_EPSILON) {
        Vec ofs;
        Vec side_pos;
        Vec side_prev;

        mem_set_fast(contact, 0, sizeof(Vec));
        /* The side line nearest the plane: pos and prev moved radius against the normal. */
        mathutil_vec_set_len(plane_normal, &ofs, -radius);
        side_pos.x = pos->x + ofs.x;
        side_pos.y = pos->y + ofs.y;
        side_pos.z = pos->z + ofs.z;
        side_prev.x = prev->x + ofs.x;
        side_prev.y = prev->y + ofs.y;
        side_prev.z = prev->z + ofs.z;
        if (phys_plane_side(plane_normal, plane_pos, &side_prev, &side_pos, 1.1920929e-07f) > 0) {
            return 0;
        }
        rel.x = side_pos.x - plane_pos->x;
        rel.y = side_pos.y - plane_pos->y;
        rel.z = side_pos.z - plane_pos->z;
        mathutil_vec_set_len(plane_normal, push,
                             -1.01f * ppc_dot3(rel.x, rel.y, rel.z, plane_normal->x, plane_normal->y, plane_normal->z));
        mathutil_mtxA_rigid_inv_tf_point(&side_pos, contact);
        return 2;
    } else {
        f32 half = 0.5f * height;
        Vec local_plane_pos;
        Vec ofs;
        Mtx cap_mtx;
        Mtx rot;
        Vec cap;
        Vec prev_cap;
        MtxPtr mtxa;
        s16 res;

        /* (local_plane_pos is not used) */
        mathutil_mtxA_rigid_inv_tf_point(plane_pos, &local_plane_pos);
        mem_set_fast(&ofs, 0, sizeof(Vec));
        ofs.y = half;
        /* The end cap: half a turn about x when c > 0, then half the height along y. */
        if (c > 0.0f) {
            mathutil_mtxA_rotate_x(-0x8000);
        }
        mathutil_mtxA_translate(&ofs);
        mathutil_mtxA_to_mtx(cap_mtx);
        mtxa = mathutil_scratch()->mtxa;
        cap.x = mtxa[0][3];
        cap.y = mtxa[1][3];
        cap.z = mtxa[2][3];
        /* Build the same cap frame for the previous position. */
        mathutil_mtxA_sq_to_mtx(rot);
        mathutil_mtxA_from_translate(prev);
        mathutil_mtxA_mult_right(rot);
        mathutil_mtxA_translate(&ofs);
        prev_cap.x = mtxa[0][3];
        prev_cap.y = mtxa[1][3];
        prev_cap.z = mtxa[2][3];
        res = phys_cylinder_cap_hit_plane(&prev_cap, &cap, cap_mtx, plane_pos, plane_normal, push, contact, radius);
        /* The contact point from the cap's space into the cylinder's (y = half the height). */
        if (res != 0) {
            mathutil_mtxA_from_identity();
            if (c > 0.0f) {
                mathutil_mtxA_rotate_x(-0x8000);
            }
            contact->y = half;
            mathutil_mtxA_translate(contact);
            contact->x = mtxa[0][3];
            contact->y = mtxa[1][3];
            contact->z = mtxa[2][3];
        }
        return res;
    }
}

/* The collision response of two bodies along `normal`: each velocity is split into the part along the
 * normal (speed * cos long) and across it; the parts along it are exchanged by a 1-D collision with
 * the masses and the restitution, the parts across are kept. The last parameter is not used. */
/* @orig main_rel 0x000DF6AC */
void phys_collide_velocities(const Vec* normal, const Vec* vel_a, const Vec* vel_b, Vec* out_a, Vec* out_b, f32 speed_a,
                             f32 speed_b, f32 mass_a, f32 mass_b, f32 restitution, f32 unused) {
    Vec along_a;
    Vec across_a;
    Vec along_b;
    Vec across_b;
    Vec dir;
    f32 len_a;
    f32 len_b;
    f32 new_a;
    f32 new_b;

    (void)unused;
    /* (phys_vec_split inlined twice) */
    phys_vec_split_code(vel_a, normal, &along_a, &across_a, speed_a, speed_a);
    phys_vec_split_code(vel_b, normal, &along_b, &across_b, speed_b, speed_b);
    len_a = phys_vec_len(&along_a);
    len_b = phys_vec_len(&along_b);
    new_b = (len_a * ((1.0f + restitution) * mass_a) + len_b * (mass_b - mass_a * restitution)) / (mass_a + mass_b);
    new_a = new_b + -restitution * (len_a - len_b);
    if (0.0f != ppc_len2(along_a.x, along_a.y, along_a.z)) {
        mem_copy_fast(&dir, &along_a, sizeof(Vec));
    } else if (0.0f != ppc_len2(along_b.x, along_b.y, along_b.z)) {
        mem_copy_fast(&dir, &along_b, sizeof(Vec));
    } else {
        mem_set_fast(out_a, 0, sizeof(Vec));
        mem_set_fast(out_b, 0, sizeof(Vec));
        return;
    }
    mathutil_vec_normalize_len(&dir);
    along_a.x = dir.x * new_a;
    along_a.y = dir.y * new_a;
    along_a.z = dir.z * new_a;
    along_b.x = dir.x * new_b;
    along_b.y = dir.y * new_b;
    along_b.z = dir.z * new_b;
    out_a->x = along_a.x + across_a.x;
    out_a->y = along_a.y + across_a.y;
    out_a->z = along_a.z + across_a.z;
    out_b->x = along_b.x + across_b.x;
    out_b->y = along_b.y + across_b.y;
    out_b->z = along_b.z + across_b.z;
}

/* Collision of an object with a machine (swept spheres; unless DIF_SECT_OK only on neighbouring track
 * sectors): separates them (a NOSENT object pushes the machine away, a SENT one is pushed away), marks
 * HIT_CAR, collects CARHIT_VANISH objects (GET; machines with flag 0x200 do not), plays the hit sound
 * and exchanges the velocities. INFCAR objects keep the machine's new momentum (DMG_CAR: damaging it by
 * the velocity change); others are spun about z by the machine's speed. Returns whether they touched. */
/* @orig main_rel 0x000DFBBC */
BOOL phys_obj_coli_car(Car* car, PhysObj* obj) {
    f32 car_mass = car->mass;
    BOOL big;
    f32 radius;
    Vec start;
    Vec move;
    f32 t;
    Vec obj_pos;
    Vec car_pos;
    Vec dir;
    Vec along;
    Vec across;
    Vec side;
    Vec car_vel;
    f32 len_along;
    f32 len_across;
    f32 s;

    if (obj->flags & PHYS_FLAG_NOCOLI_CAR) {
        return FALSE;
    }
    /* Without DIF_SECT_OK: only when the machine's track node is within 1 of the object's sector. */
    if (!(obj->flags & PHYS_FLAG_DIF_SECT_OK)) {
        s32 node = *car->course->track_node;

        if (node > obj->sect[0] + 1 || node < obj->sect[0] - 1) {
            return FALSE;
        }
    }
    /* big: a machine with CAR_FLAG_SPIN_ATTACK reaches CARHIT_VANISH objects 2 units farther. */
    big = FALSE;
    if ((car->flags & CAR_FLAG_SPIN_ATTACK) && (obj->flags & PHYS_FLAG_CARHIT_VANISH)) {
        big = TRUE;
    }
    /* radius: 0.99 x the object's scaled radius + 2 (4 when big); start / move: the object relative to the
     * machine at the start of the frame and its relative movement in the frame. */
    radius = 0.99f * obj->radius * obj->scale.x + 2.0f * (big ? 2.0f : 1.0f);
    start.x = obj->prev_pos.x - car->prev_pos.x;
    start.y = obj->prev_pos.y - car->prev_pos.y;
    start.z = obj->prev_pos.z - car->prev_pos.z;
    move.x = (obj->pos.x - car->pos.x) - start.x;
    move.y = (obj->pos.y - car->pos.y) - start.y;
    move.z = (obj->pos.z - car->pos.z) - start.z;
    if (!phys_sweep_spheres(&start, &move, radius, &t)) {
        return FALSE;
    }
    /* Both positions at the touch time t, clamped to 0..1 of the frame. */
    if (t < -0.0f) {
        t = -0.0f;
    } else if (t > 1.0f) {
        t = 1.0f;
    }
    mathutil_vec_lerp(t, &obj->prev_pos, &obj->pos, &obj_pos);
    mathutil_vec_lerp(t, &car->prev_pos, &car->pos, &car_pos);
    dir.x = car_pos.x - obj_pos.x;
    dir.y = car_pos.y - obj_pos.y;
    dir.z = car_pos.z - obj_pos.z;
    /* (phys_vec_split inlined) */
    /* dir: object to machine; along / across: dir split against the machine's ground_up, scaled to radius. */
    phys_vec_split_code(&dir, &car->ground_up, &along, &across, radius, radius);
    len_along = phys_vec_len(&along);
    len_across = phys_vec_len(&across);
    /* side: the across part lengthened to len_along + len_across (the normal of IGN_UPVEC objects below). */
    s = (len_along + len_across) / len_across;
    side.x = across.x * s;
    side.y = across.y * s;
    side.z = across.z * s;

    if (!(obj->flags & PHYS_FLAG_CARHIT_VANISH)) {
        if (obj->flags & PHYS_FLAG_NOSENT) {
            phys_separate(&obj->pos, &car->pos, &dir, radius,
                          !(obj->flags & PHYS_FLAG_SENT) || (obj->flags & PHYS_FLAG_NOSENT), FALSE);
            /* port: the original copies dir onto itself here */
        } else if (obj->flags & PHYS_FLAG_SENT) {
            phys_separate(&obj->pos, &car->pos, &dir, radius, FALSE,
                          (obj->flags & PHYS_FLAG_SENT) || !(obj->flags & PHYS_FLAG_NOSENT));
            dir.x = car->pos.x - obj->pos.x;
            dir.y = car->pos.y - obj->pos.y;
            dir.z = car->pos.z - obj->pos.z;
        } else {
            /* Neither: both go to their touch-time positions and each moves 0.01 x radius away from the other. */
            mem_copy_fast(&obj->pos, &obj_pos, sizeof(Vec));
            mem_copy_fast(&car->pos, &car_pos, sizeof(Vec));
            phys_separate(&obj->pos, &car->pos, &dir, radius, (obj->flags & PHYS_FLAG_NOSENT) != 0,
                          (obj->flags & PHYS_FLAG_SENT) != 0);
        }
    }

    obj->flags |= PHYS_FLAG_HIT_CAR;
    obj->hit_target = car;
    obj->hit_cars |= 1u << car->index;
    /* CARHIT_VANISH: a player's machine collects it (GET, NODISP, NOCALC); no velocity exchange either way. */
    if (obj->flags & PHYS_FLAG_CARHIT_VANISH) {
        if (!(car->flags & CAR_FLAG_NOT_PLAYER)) {
            obj->flags |= PHYS_FLAG_GET | PHYS_FLAG_NODISP | PHYS_FLAG_NOCALC;
        }
        return TRUE;
    }
    /* LATE_VANISH: its vanish wait starts now (vanish_frame); others lose LAND2STAND. */
    if (obj->flags & PHYS_FLAG_LATE_VANISH) {
        obj->vanish_frame = g_frame_counter;
    } else {
        obj->flags &= ~PHYS_FLAG_LAND2STAND;
    }
    /* The hit sound; rocks play it as player 1 for a NOT_PLAYER machine, as player 0 for the others. */
    switch (obj->kind) {
        case PHYS_KIND_PYLON:
            sound_se_play(0xA9093200);
            break;
        case PHYS_KIND_ROCK:
            if (car->flags & CAR_FLAG_NOT_PLAYER) {
                sound_player_se_play(1, 0xA9093100);
            } else {
                sound_player_se_play(0, 0xA9093100);
            }
            break;
        case PHYS_KIND_SROCK:
            if (car->flags & CAR_FLAG_NOT_PLAYER) {
                sound_player_se_play(1, 0xA9090400);
            } else {
                sound_player_se_play(0, 0xA9090400);
            }
            break;
    }
    /* NOCOLI_SENT: no velocity exchange, and FALSE is returned although the hit is recorded. */
    if (obj->flags & PHYS_FLAG_NOCOLI_SENT) {
        return FALSE;
    }
    /* The velocity exchange (restitution 1; the machine's speed / 216 as its per-frame speed); IGN_UPVEC
     * objects use side as the normal instead of dir. */
    if (obj->flags & PHYS_FLAG_IGN_UPVEC) {
        phys_collide_velocities(&side, &obj->vel, &car->momentum, &obj->vel, &car_vel, obj->speed,
                                (f32)(car->speed / 216.0), obj->mass, car_mass, 1.0f, 0.0f);
    } else {
        phys_collide_velocities(&dir, &obj->vel, &car->momentum, &obj->vel, &car_vel, obj->speed,
                                (f32)(car->speed / 216.0), obj->mass, car_mass, 1.0f, 0.0f);
    }
    /* INFCAR: the machine takes its new velocity (DMG_CAR: damage 5 x |old velocity - new velocity|). */
    if (obj->flags & PHYS_FLAG_INFCAR) {
        if (obj->flags & PHYS_FLAG_DMG_CAR) {
            f32 inv_mass = 1.0f / car_mass;
            Vec dv;

            dv.x = car->momentum.x * inv_mass - car_vel.x;
            dv.y = car->momentum.y * inv_mass - car_vel.y;
            dv.z = car->momentum.z * inv_mass - car_vel.z;
            coli_car_damage(car, 5.0f * phys_vec_len(&dv));
        }
        car->momentum.x = car_vel.x * car_mass;
        car->momentum.y = car_vel.y * car_mass;
        car->momentum.z = car_vel.z * car_mass;
        obj->flags |= PHYS_FLAG_EFFECT;
        mem_copy_fast(&obj->car_momentum, &car->momentum, sizeof(Vec));
    } else {
        /* Others: omega.z = 4 pi (speed / 216) / 60 times the object's x in the machine's space (-1..1). */
        f32 spin = (f32)((f64)3.1415927f * (4.0 * (car->speed / 216.0)) / 60.0);
        Vec local;
        f32 lateral;

        mathutil_mtxA_from_mtx(car->body_mtx);
        mathutil_mtxA_rigid_inv_tf_point(&obj->pos, &local);
        if (local.x < -1.0f) {
            lateral = -1.0f;
        } else if (local.x > 1.0f) {
            lateral = 1.0f;
        } else {
            lateral = local.x;
        }
        obj->omega.z = spin * lateral;
    }
    return TRUE;
}

/* Collision of an object with the course (not NOCOLI_STG): finds its track sector; cylinders are tested
 * as a cylinder against the plane of their last contact, spheres (radius * 1.01 below their normal) with
 * the course collision; a hit sets HIT_STG and the contact normal and bounces the object. A LATE_VANISH
 * object hit within 6 seconds of its vanish start restarts the vanish wait (0.5 s or 2 s left). Returns
 * whether it hit. */
/* @orig main_rel 0x000E07B8 */
BOOL phys_obj_coli_stage(PhysObj* obj) {
    BOOL hit = FALSE;
    f32 r;
    Vec pos;
    Vec prev;
    Vec down;
    ColiWork* work;
    f32 node_t;
    f32 hit_t;
    Vec normal;
    Vec push;
    s16 res;

    if (obj->flags & PHYS_FLAG_NOCOLI_STG) {
        return FALSE;
    }
    r = 1.01f * obj->radius * obj->scale.y;
    mem_copy_fast(&pos, &obj->pos, sizeof(Vec));
    mem_copy_fast(&prev, &obj->prev_pos, sizeof(Vec));
    mem_copy_fast(&down, &obj->normal, sizeof(Vec));
    down.x *= -r;
    down.y *= -r;
    down.z *= -r;
    pos.x += down.x;
    pos.y += down.y;
    pos.z += down.z;
    prev.x += down.x;
    prev.y += down.y;
    prev.z += down.z;
    work = coli_get_work();
    obj->sect[0] = coli_track_find_nearest_node(&pos, &node_t);
    obj->sect[3] = obj->sect[2] = obj->sect[1] = obj->sect[0];
    switch (obj->shape) {
        case PHYS_SHAPE_CYLINDER:
            if (obj->sect[0] >= 0 &&
                coli_course_hit(&pos, &prev, &hit_t, &normal, 1, obj->sect,
                                g_coli_course->track_nodes[obj->sect[0]].checkpoint_count, NULL, NULL, NULL)) {
                mem_copy_fast(&obj->contact_normal, &normal, sizeof(Vec));
                mathutil_vec_normalize_len(&obj->contact_normal);
                if (obj->flags & PHYS_FLAG_UPD_LOAD_NRM) {
                    mem_copy_fast(&obj->normal, &obj->contact_normal, sizeof(Vec));
                }
                mathutil_vec_lerp(hit_t, &prev, &pos, &obj->contact_pos);
            }
            res = phys_cylinder_hit_plane(&obj->prev_pos, &obj->pos, obj->mtx, &obj->contact_pos, &obj->contact_normal,
                                          &push, &obj->contact_local, obj->cyl_radius * obj->scale.x,
                                          obj->cyl_height * obj->scale.y);
            if (res != 0) {
                hit = TRUE;
                obj->flags |= PHYS_FLAG_HIT_STG;
                if (res != 3) {
                    obj->flags |= PHYS_FLAG_STABLE;
                }
                obj->pos.x += push.x;
                obj->pos.y += push.y;
                obj->pos.z += push.z;
                /* (phys_obj_bounce inlined) */
                phys_obj_bounce_code(obj, &obj->contact_normal, 0.05f * obj->restitution);
            }
            break;
        default:
            if (obj->sect[0] >= 0 &&
                coli_course_hit(&pos, &prev, &hit_t, &normal, 5, obj->sect,
                                g_coli_course->track_nodes[obj->sect[0]].checkpoint_count, NULL, NULL, NULL)) {
                if (work->hits[3].flags & 4) {
                    /* (phys_obj_bounce inlined) */
                    phys_obj_bounce_code(obj, &normal, 0.05f * obj->restitution);
                }
                obj->flags |= PHYS_FLAG_HIT_STG;
                hit = TRUE;
                mem_copy_fast(&obj->contact_normal, &normal, sizeof(Vec));
                if (obj->flags & PHYS_FLAG_UPD_LOAD_NRM) {
                    mem_copy_fast(&obj->normal, &obj->contact_normal, sizeof(Vec));
                }
                down.x *= 1.001f;
                down.y *= 1.001f;
                down.z *= 1.001f;
                pos.x -= down.x;
                pos.y -= down.y;
                pos.z -= down.z;
                mem_copy_fast(&obj->pos, &pos, sizeof(Vec));
                /* (phys_obj_bounce inlined) */
                phys_obj_bounce_code(obj, &obj->contact_normal, 0.05f * obj->restitution);
            }
            break;
    }
    /* (as in the original: LATE_VANISH is set here where a test seems meant, so the flags are never 0) */
    obj->flags |= PHYS_FLAG_LATE_VANISH;
    if (obj->flags != 0 && obj->vanish_frame != -1 && hit != FALSE) {
        u32 elapsed = (u32)g_frame_counter - (u32)obj->vanish_frame;

        if (elapsed < 360) {
            if (elapsed < 120) {
                obj->vanish_frame = (s32)((u32)g_frame_counter - (obj->vanish_delay - 30));
            } else {
                obj->vanish_frame = (s32)((u32)g_frame_counter - (obj->vanish_delay - 120));
            }
        }
    }
    return hit;
}

/* Collision of two objects (both without NOCOLI_PHYS, sharing a bit of their collision masks; swept
 * spheres): moves both to the moment of contact and separates them (SENT / NOSENT decide which one
 * moves), then (unless NOCOLI_SENT) exchanges their velocities with the mean restitution and marks
 * HIT_PHYS. Returns whether they touched. */
/* @orig main_rel 0x000E1408 */
BOOL phys_obj_coli_obj(PhysObj* a, PhysObj* b) {
    Vec start;
    Vec move;
    Vec n;
    f32 radius;
    f32 t;
    BOOL move_a;
    BOOL move_b;

    if ((a->flags & PHYS_FLAG_NOCOLI_PHYS) || (b->flags & PHYS_FLAG_NOCOLI_PHYS)) {
        return FALSE;
    }
    if (!(a->coli_mask & b->coli_mask)) {
        return FALSE;
    }
    start.x = a->prev_pos.x - b->prev_pos.x;
    start.y = a->prev_pos.y - b->prev_pos.y;
    start.z = a->prev_pos.z - b->prev_pos.z;
    move.x = (a->pos.x - b->pos.x) - start.x;
    move.y = (a->pos.y - b->pos.y) - start.y;
    move.z = (a->pos.z - b->pos.z) - start.z;
    radius = 0.99f * a->radius * a->scale.x + 0.99f * b->radius * b->scale.x;
    if (!phys_sweep_spheres(&start, &move, radius, &t)) {
        return FALSE;
    }
    mathutil_vec_lerp(t, &a->prev_pos, &a->pos, &a->pos);
    mathutil_vec_lerp(t, &b->prev_pos, &b->pos, &b->pos);
    n.x = b->pos.x - a->pos.x;
    n.y = b->pos.y - a->pos.y;
    n.z = b->pos.z - a->pos.z;
    move_a = ((a->flags & PHYS_FLAG_SENT) && !(b->flags & PHYS_FLAG_SENT)) ||
             (!(a->flags & PHYS_FLAG_NOSENT) && (b->flags & PHYS_FLAG_NOSENT));
    move_b = ((b->flags & PHYS_FLAG_SENT) && !(a->flags & PHYS_FLAG_SENT)) ||
             (!(b->flags & PHYS_FLAG_NOSENT) && (a->flags & PHYS_FLAG_NOSENT));
    phys_separate(&a->pos, &b->pos, &n, radius, move_b, move_a);
    if ((a->flags & PHYS_FLAG_NOCOLI_SENT) || (b->flags & PHYS_FLAG_NOCOLI_SENT)) {
        return FALSE;
    }
    phys_collide_velocities(&n, &a->vel, &b->vel, &a->vel, &b->vel, a->speed, b->speed, a->mass, b->mass,
                            0.5f * (a->restitution + b->restitution), 0.0f);
    a->flags |= PHYS_FLAG_HIT_PHYS;
    b->flags |= PHYS_FLAG_HIT_PHYS;
    a->hit_target = b;
    b->hit_target = a;
    return TRUE;
}

/* Collides an object with the objects of a group that come after it (all of them when it is of another
 * kind), unless NOCOLI_PHYS. */
/* @orig main_rel 0x000E1934 */
void phys_obj_coli_objs(PhysObj* obj, PhysObj* objs, s16 count) {
    PhysObj* other;
    s16 i;

    if (obj->flags & PHYS_FLAG_NOCOLI_PHYS) {
        return;
    }
    if (obj->kind != objs->kind) {
        i = 0;
    } else {
        i = (s16)(obj->index + 1);
    }
    for (other = &objs[i]; i < count; i++, other++) {
        phys_obj_coli_obj(obj, other);
    }
}

/* Resets the state of an object named by the letters of `fields`: F force, a acceleration, v velocity,
 * p position (objects not placed from the course data and not hidden: a debug row at
 * (3 * kind, 10, 10 * index)), w angular velocity, r rotation, s scale, n normal (up), f flags,
 * t alpha (1), T shown_frames, unk_158 and anim_frame (0), e/m/u/k restitution 0.9 / mass 1 /
 * static friction 0.5 / drag 1. */
/* @orig main_rel 0x000E1A00 */
void phys_obj_reset(PhysObj* obj, const char* fields) {
    for (; *fields != '\0'; fields++) {
        switch (*fields) {
            case 'e':
                phys_obj_set_restitution(obj, 0.9f);
                break;
            case 'm':
                phys_obj_set_mass(obj, 1.0f);
                break;
            case 'u':
                phys_obj_set_friction_static(obj, 0.5f);
                break;
            case 'k':
                phys_obj_set_drag(obj, 1.0f);
                break;
            case 'F':
                phys_obj_set_force(obj, NULL);
                break;
            case 'a':
                phys_obj_set_accel(obj, NULL);
                break;
            case 'v':
                phys_obj_set_vel(obj, NULL);
                break;
            case 'p':
                phys_obj_set_pos(obj, NULL);
                if (!(obj->flags & PHYS_FLAG_BY_COLIDATA) && !(obj->flags & (PHYS_FLAG_NODISP | PHYS_FLAG_NOCALC))) {
                    obj->pos.y = 10.0f;
                    obj->pos.z = 10.0f * (f32)obj->index;
                    obj->pos.x = 3.0f * (f32)obj->kind;
                    mem_copy_fast(&obj->prev_pos, &obj->pos, sizeof(Vec));
                }
                break;
            case 'w':
                phys_obj_set_omega(obj, NULL);
                break;
            case 'r':
                phys_obj_set_rot(obj, NULL);
                break;
            case 'n':
                phys_obj_set_normal(obj, NULL);
                break;
            case 'f':
                obj->flags = 0;
                break;
            case 's':
                phys_obj_set_scale(obj, NULL);
                break;
            case 't':
                phys_obj_set_alpha(obj, 1.0f);
                break;
            case 'T':
                obj->shown_frames = 0;
                obj->unk_158 = 0;
                obj->anim_frame = 0;
                break;
        }
    }
}

/* Allocates the objects of one group if it has a count but no array yet (inlined six times in
 * phys_alloc_objects). */
static inline void phys_alloc_group(PhysGroup* group, s16 kind) {
    s16 count = group->count;
    PhysObj* objs = group->objs;

    if (count != 0 && objs == NULL) {
        PhysObj* obj;
        s16 i;

        objs = alloc_calloc(g_main_heap, (u32)(count * (s32)sizeof(PhysObj)), "phys.c", 1975);
        obj = objs;
        for (i = 0; i < count; i++, obj++) {
            obj->kind = kind;
            obj->index = i;
        }
    }
    group->objs = objs;
}

/* Allocates the objects of every kind whose group has a count but no array yet (zeroed, with their kind
 * and index); phys_init and phys_test_init call it after setting the counts. */
/* @orig main_rel 0x000E1C10 */
void phys_alloc_objects(void) {
    phys_alloc_group(&s_phys_groups[PHYS_KIND_PYLON], PHYS_KIND_PYLON);
    phys_alloc_group(&s_phys_groups[PHYS_KIND_FLAG0], PHYS_KIND_FLAG0);
    phys_alloc_group(&s_phys_groups[PHYS_KIND_ROCK], PHYS_KIND_ROCK);
    phys_alloc_group(&s_phys_groups[PHYS_KIND_SROCK], PHYS_KIND_SROCK);
    phys_alloc_group(&s_phys_groups[PHYS_KIND_COIN], PHYS_KIND_COIN);
    phys_alloc_group(&s_phys_groups[PHYS_KIND_ETANK], PHYS_KIND_ETANK);
}

/* Index of the first course scene object whose (first level of detail) model name starts with `name`;
 * -1 if there is none. Inlined in the original, which copies the name into a local buffer first. */
static inline s16 phys_find_scene_object(const char* name) {
    char buf[32];
    s32 i;

    strcpy(buf, name);
    for (i = 0; i < g_coli_course->object_count; i++) {
        if (str_equal_n(g_coli_course->objects[i].tmpl->lods->name, buf, (u32)strlen(buf))) {
            return (s16)i;
        }
    }
    return -1;
}

/* OBEY_BG_OP objects: finds the course scene object whose model the object uses (from the background,
 * from bg_common.c or by model name) and marks it (and the further objects it uses) as taken over by
 * phys.c; without one the object drops OBEY_BG_OP. */
/* @orig main_rel 0x000E1E9C */
void phys_obj_find_model(PhysObj* obj) {
    void* bg = g_bg_work.work;
    s16 found;
    ColiObject* scene_obj;
    s16 i;

    if (!(obj->flags & PHYS_FLAG_OBEY_BG_OP)) {
        return;
    }
    /* First the background's own word: venue 1 for FLAG0, venue 13 for COIN, venue 6 for ETANK objects. */
    switch (g_course_venue[stage_get_course()]) {
        case 1:
            if (obj->kind == PHYS_KIND_FLAG0) {
                found = (s16)((PhysBgWorkHead*)bg)->phys_object;
            } else {
                found = -1;
            }
            break;
        case 13:
            if (obj->kind == PHYS_KIND_COIN) {
                found = (s16)((PhysBgWorkHead*)bg)->phys_object;
            } else {
                found = -1;
            }
            break;
        case 6:
            if (obj->kind == PHYS_KIND_ETANK) {
                found = (s16)((PhysBgWorkLig*)bg)->phys_object;
            } else {
                found = -1;
            }
            break;
        default:
            found = -1;
            break;
    }
    /* Then bg_common.c's indices: the "FLAG" scene object for FLAG0, "REPAIRPOINT" for ETANK. */
    if (found == -1) {
        switch (obj->kind) {
            case PHYS_KIND_FLAG0:
                found = (s16)g_bg_phys_model_object[0];
                break;
            case PHYS_KIND_ETANK:
                found = (s16)g_bg_phys_model_object[1];
                break;
            default:
                found = -1;
                break;
        }
    }
    /* Then by model name, with up to three further scene objects in sub_objects. */
    if (found == -1) {
        obj->sub_objects[0] = -1;
        obj->sub_objects[1] = -1;
        obj->sub_objects[2] = -1;
        obj->sub_objects[3] = -1;
        switch (obj->kind) {
            case PHYS_KIND_ETANK:
                found = phys_find_scene_object("LIGS_ENEBALL01");
                obj->sub_objects[0] = phys_find_scene_object("LIGS_ENERING01_A_LOD");
                obj->sub_objects[1] = phys_find_scene_object("LIGS_ENERING02_A_LOD");
                obj->sub_objects[2] = phys_find_scene_object("LIGS_ENERING03_A_LOD");
                break;
            case PHYS_KIND_FLAG0:
                found = phys_find_scene_object("POD");
                obj->sub_objects[0] = phys_find_scene_object("ENELING01");
                obj->sub_objects[1] = phys_find_scene_object("ENELING02");
                obj->sub_objects[2] = phys_find_scene_object("ENEFLASH01");
                break;
            case PHYS_KIND_COIN:
                found = phys_find_scene_object("COIN");
                break;
        }
    }
    if (found == -1) {
        obj->flags &= ~PHYS_FLAG_OBEY_BG_OP;
        return;
    }
    /* Flag 0x80000000 on it and its sub-objects (phys_obj_draw clears it while it draws them); coins also
     * set 0x20 on the template. */
    obj->object = found;
    scene_obj = &g_coli_course->objects[obj->object];
    if (obj->kind == PHYS_KIND_COIN) {
        scene_obj->tmpl->flags |= 0x20;
    }
    scene_obj->flags |= 0x80000000;
    for (i = 0; i < 4; i++) {
        if (obj->sub_objects[i] != -1) {
            g_coli_course->objects[obj->sub_objects[i]].flags |= 0x80000000;
        }
    }
}

/* Sets the physical parameters and flags of an object of `kind` (radius by its own kind); `index` is not
 * used. */
/* @orig main_rel 0x000E252C */
void phys_obj_setup(s16 kind, s16 index, PhysObj* obj) {
    /* radius and coli_mask come from obj->kind; the switch below uses the kind argument. */
    static const f32 radius_by_kind[PHYS_KIND_NUM] = {1.75f, 7.5f, 1.0f, 1.0f, 1.0f, 5.0f};
    s32 r;

    (void)index;
    obj->radius = radius_by_kind[obj->kind];
    obj->coli_mask = 1u << obj->kind;
    switch (kind) {
        /* PYLON: also a cylinder size (radius, 2 x radius); it revives (RIVIVE) and vanishes late (600 frames). */
        case PHYS_KIND_PYLON:
            obj->shape = PHYS_SHAPE_SPHERE;
            obj->cyl_radius = obj->radius;
            obj->cyl_height = 2.0f * obj->radius;
            obj->restitution = 0.5f;
            obj->mass = 1.0f;
            obj->friction_static = 0.9f;
            obj->friction_kinetic = 0.8f;
            obj->drag = 0.0016666667f;
            obj->model = NULL;
            obj->flags |= PHYS_FLAG_UPD_LOAD_NRM;
            obj->flags |= PHYS_FLAG_SENT;
            obj->flags |= PHYS_FLAG_NOCOLI_PHYS;
            obj->flags |= PHYS_FLAG_RIVIVE;
            obj->flags |= PHYS_FLAG_LATE_VANISH;
            obj->vanish_delay = PHYS_VANISH_DELAY;
            obj->vanish_frame = -1;
            break;
        /* FLAG0: no gravity or course collision; vanishes when a player's machine hits it (CARHIT_VANISH);
         * drawn with a course scene object (OBEY_BG_OP). */
        case PHYS_KIND_FLAG0:
            obj->shape = PHYS_SHAPE_SPHERE;
            obj->restitution = 0.3f;
            obj->mass = 1.0f;
            obj->friction_static = 0.5f;
            obj->friction_kinetic = 0.5f;
            obj->drag = 0.016666668f;
            obj->model = NULL;
            obj->flags |= PHYS_FLAG_CARHIT_VANISH;
            obj->flags |= PHYS_FLAG_NOGRAVITY;
            obj->flags |= PHYS_FLAG_NOCOLI_PHYS;
            obj->flags |= PHYS_FLAG_NOCOLI_STG;
            obj->flags |= PHYS_FLAG_USE_TRNSL;
            obj->flags |= PHYS_FLAG_OBEY_BG_OP;
            obj->flags |= PHYS_FLAG_NOAIR;
            break;
        /* ROCK: mass 10000000, placed by its course animation (OBEY_STCOLI); it pushes machines away (NOSENT,
         * INFCAR) and damages them (DMG_CAR). */
        case PHYS_KIND_ROCK:
            obj->shape = PHYS_SHAPE_SPHERE;
            obj->restitution = 0.1f;
            obj->mass = 10000000.0f;
            obj->friction_static = 0.9f;
            obj->friction_kinetic = 0.8f;
            obj->drag = 0.0016666667f;
            /* Use the stage "IWA" model, falling back to the background one. */
            obj->model = phys_gma_find_model(stage_get_gma(), "IWA");
            if (obj->model == NULL) {
                obj->model = phys_gma_find_model(g_bg_gma, "IWA");
                if (obj->model == NULL) {
                    obj->model = NULL;
                }
            }
            obj->scale.x *= 1.0f;
            obj->scale.y *= 1.0f;
            obj->scale.z *= 1.0f;
            obj->flags |= PHYS_FLAG_UPD_LOAD_NRM;
            obj->flags |= PHYS_FLAG_INFCAR;
            obj->flags |= PHYS_FLAG_NOSENT;
            obj->flags |= PHYS_FLAG_NOGRAVITY;
            obj->flags |= PHYS_FLAG_NOCOLI_PHYS;
            obj->flags |= PHYS_FLAG_NOCOLI_STG;
            obj->flags |= PHYS_FLAG_STOP;
            obj->flags |= PHYS_FLAG_OBEY_STCOLI;
            obj->flags |= PHYS_FLAG_IGN_UPVEC;
            obj->flags |= PHYS_FLAG_DMG_CAR;
            obj->flags |= PHYS_FLAG_POST_BG;
            obj->flags |= PHYS_FLAG_USE_SHADOW;
            break;
        /* SROCK: as ROCK with mass 5000000, without IGN_UPVEC, DMG_CAR and USE_SHADOW. */
        case PHYS_KIND_SROCK:
            obj->shape = PHYS_SHAPE_SPHERE;
            obj->restitution = 0.1f;
            obj->mass = 5000000.0f;
            obj->friction_static = 0.9f;
            obj->friction_kinetic = 0.8f;
            obj->drag = 0.0016666667f;
            obj->model = phys_gma_find_model(stage_get_gma(), "IWA");
            if (obj->model == NULL) {
                obj->model = phys_gma_find_model(g_bg_gma, "IWA");
                if (obj->model == NULL) {
                    obj->model = NULL;
                }
            }
            obj->scale.x *= 1.0f;
            obj->scale.y *= 1.0f;
            obj->scale.z *= 1.0f;
            obj->flags |= PHYS_FLAG_UPD_LOAD_NRM;
            obj->flags |= PHYS_FLAG_INFCAR;
            obj->flags |= PHYS_FLAG_NOSENT;
            obj->flags |= PHYS_FLAG_NOGRAVITY;
            obj->flags |= PHYS_FLAG_NOCOLI_PHYS;
            obj->flags |= PHYS_FLAG_NOCOLI_STG;
            obj->flags |= PHYS_FLAG_STOP;
            obj->flags |= PHYS_FLAG_OBEY_STCOLI;
            obj->flags |= PHYS_FLAG_POST_BG;
            break;
        /* COIN: restitution 0.5 .. 1.0 at random, mass 100; it collides only with machines that have a player
         * (COLI_P_CAR), on any track sector (DIF_SECT_OK). */
        case PHYS_KIND_COIN:
            obj->shape = PHYS_SHAPE_SPHERE;
            /* the game's random numbers (g_rand_seed, inlined) */
            g_rand_seed = g_rand_seed * 0x676A4B6Bu + 0x33CBu;
            r = (s32)((g_rand_seed >> 16) & 0x7FFF);
            obj->restitution = 0.5f + (f32)(r % 6) / 10.0f;
            obj->mass = 100.0f;
            obj->friction_static = 0.9f;
            obj->friction_kinetic = 0.8f;
            obj->drag = 0.0016666667f;
            obj->model = NULL;
            obj->flags |= PHYS_FLAG_SENT;
            obj->flags |= PHYS_FLAG_NOCOLI_PHYS;
            obj->flags |= PHYS_FLAG_NOCOLI_STG;
            obj->flags |= PHYS_FLAG_OBEY_BG_OP;
            obj->flags |= PHYS_FLAG_DIF_SECT_OK;
            obj->flags |= PHYS_FLAG_COLI_P_CAR;
            break;
        /* ETANK: as FLAG0 without USE_TRNSL. */
        case PHYS_KIND_ETANK:
            obj->shape = PHYS_SHAPE_SPHERE;
            obj->restitution = 0.3f;
            obj->mass = 1.0f;
            obj->friction_static = 0.5f;
            obj->friction_kinetic = 0.5f;
            obj->drag = 0.016666668f;
            obj->model = NULL;
            obj->flags |= PHYS_FLAG_CARHIT_VANISH;
            obj->flags |= PHYS_FLAG_NOGRAVITY;
            obj->flags |= PHYS_FLAG_NOCOLI_PHYS;
            obj->flags |= PHYS_FLAG_NOCOLI_STG;
            obj->flags |= PHYS_FLAG_OBEY_BG_OP;
            obj->flags |= PHYS_FLAG_NOAIR;
            break;
    }
    phys_obj_find_model(obj);
}

/* Finds the track sector of every object (UPD_LOAD_NRM objects also take the track's up direction as
 * their normal), turns the pylons of course 6 by their sector and lifts every object with gravity by
 * half its radius along its normal. */
/* @orig main_rel 0x000E2AE8 */
void phys_place_on_track(void) {
    s16 kind;

    for (kind = 0; kind < PHYS_KIND_NUM; kind++) {
        s16 count = phys_get_count(kind);
        PhysObj* objs = phys_get_obj(kind, 0);
        Vec* track_up = &coli_get_work()->segs[0].up;
        PhysObj* obj;
        s16 i;
        f32 t;

        /* sect[0..3] and home_sect[0..3] = the track node nearest to its position. */
        for (i = 0, obj = objs; i < count; i++, obj++) {
            s32 sect = coli_track_find_nearest_node(&obj->pos, &t);

            obj->sect[0] = sect;
            obj->home_sect[0] = sect;
            obj->home_sect[3] = obj->home_sect[2] = obj->home_sect[1] = obj->home_sect[0];
            obj->sect[3] = obj->sect[2] = obj->sect[1] = obj->sect[0];
            /* UPD_LOAD_NRM: normal and home_up = the up vector of the first segment found at that node. */
            if (obj->flags & PHYS_FLAG_UPD_LOAD_NRM) {
                coli_track_search_node(obj->sect[0], NULL, t);
                mem_copy_fast(&obj->normal, track_up, sizeof(Vec));
                mathutil_vec_normalize_len(&obj->normal);
                mem_copy_fast(&obj->home_up, &obj->normal, sizeof(Vec));
            }
        }
        /* Course 6 pylons: sectors from the table; between 81 and 199 the normal is -y (coli_mask 1), else +y
         * (coli_mask 2). */
        if (kind == PHYS_KIND_PYLON && stage_get_course() == 6) {
            Vec up = {0.0f, 1.0f, 0.0f};

            for (i = 0, obj = objs; i < count; i++, obj++) {
                obj->sect[0] = s_phys_course6_pylon_sects[i];
                obj->sect[3] = obj->sect[2] = obj->sect[1] = obj->sect[0];
                if (obj->sect[0] > 80 && obj->sect[0] < 200) {
                    obj->normal.x = up.x * -1.0f;
                    obj->normal.y = up.y * -1.0f;
                    obj->normal.z = up.z * -1.0f;
                    obj->coli_mask = 1;
                } else {
                    mem_copy_fast(&obj->normal, &up, sizeof(Vec));
                    obj->coli_mask = 2;
                }
            }
        }
        /* Lift gravity-affected objects half a radius along their normal and copy the normal to contact_normal. */
        for (i = 0, obj = objs; i < count; i++, obj++) {
            if (!(obj->flags & PHYS_FLAG_NOGRAVITY)) {
                f32 lift = 0.5f * obj->radius;
                Vec ofs;

                ofs.x = obj->normal.x * lift;
                ofs.y = obj->normal.y * lift;
                ofs.z = obj->normal.z * lift;
                obj->pos.x += ofs.x;
                obj->pos.y += ofs.y;
                obj->pos.z += ofs.z;
                obj->prev_pos.x += ofs.x;
                obj->prev_pos.y += ofs.y;
                obj->prev_pos.z += ofs.z;
            }
            mem_copy_fast(&obj->contact_normal, &obj->normal, sizeof(Vec));
        }
    }
}

/* Places objects from the course collision data: FLAG0 / ETANK objects at the flagged points of
 * ColiCourse.points; from ColiCourse.anim_points the FLAG0 objects of the story difficulty (course 0x25) or
 * the ROCK objects (placed by their entry's transform and animation at time 0). */
/* @orig main_rel 0x000E2DCC */
void phys_place_from_course(void) {
    s16 next[PHYS_KIND_NUM];
    s16 count = (s16)g_coli_course->point_count;
    ColiCoursePoint* point;
    ColiCourseAnimPoint* entry;
    PhysObj* obj;
    s16 kind;
    s16 i;

    mem_set_fast(next, 0, sizeof(next));
    point = g_coli_course->points;
    /* ColiCourse.points: COLI_COURSE_POINT_FLAG0_OBJ places a FLAG0, COLI_COURSE_POINT_ETANK_OBJ an ETANK object
     * there (home_pos too; rotation in 16-bit angles), marked BY_COLIDATA. */
    for (i = 0; i < count; i++, point++) {
        if (point->flags & COLI_COURSE_POINT_FLAG0_OBJ) {
            kind = PHYS_KIND_FLAG0;
        } else if (point->flags & COLI_COURSE_POINT_ETANK_OBJ) {
            kind = PHYS_KIND_ETANK;
        } else {
            continue;
        }
        obj = phys_get_obj(kind, next[kind]);
        mem_copy_fast(&obj->pos, &point->pos, sizeof(Vec));
        mem_copy_fast(&obj->prev_pos, &point->pos, sizeof(Vec));
        mem_copy_fast(&obj->scale, &point->scale, sizeof(Vec));
        mem_copy_fast(&obj->home_pos, &point->pos, sizeof(Vec));
        obj->rot.x = PHYS_S16_TO_RAD * (f32)point->rot[0];
        obj->rot.y = PHYS_S16_TO_RAD * (f32)point->rot[1];
        obj->rot.z = PHYS_S16_TO_RAD * (f32)point->rot[2];
        obj->flags |= PHYS_FLAG_BY_COLIDATA;
        next[kind]++;
    }
    if (g_coli_course->anim_point_count <= 0) {
        return;
    }
    entry = g_coli_course->anim_points;
    /* Course 0x25: the anim points whose param & 0xF equals the story level (0 outside story mode) become
     * FLAG0 objects. */
    if (stage_get_course() == 0x25) {
        u8 level = (g_game_mode == MD_STORY) ? (u8)g_race_mode.level : 0;

        for (i = 0; i < g_coli_course->anim_point_count; i++, entry++) {
            if ((entry->param & 0xF) == level) {
                obj = phys_get_obj(PHYS_KIND_FLAG0, next[PHYS_KIND_FLAG0]);
                mem_copy_fast(&obj->pos, &entry->pos, sizeof(Vec));
                mem_copy_fast(&obj->prev_pos, &entry->pos, sizeof(Vec));
                mem_copy_fast(&obj->scale, &entry->scale, sizeof(Vec));
                obj->rot.x = PHYS_DEG_TO_RAD * entry->rot.x;
                obj->rot.y = PHYS_DEG_TO_RAD * entry->rot.y;
                obj->rot.z = PHYS_DEG_TO_RAD * entry->rot.z;
                obj->flags |= PHYS_FLAG_BY_COLIDATA;
                next[PHYS_KIND_FLAG0]++;
            }
        }
        return;
    }
    /* Other courses: anim point i becomes ROCK i; anim_frame starts at -20 x start_delay, the scale is the
     * entry's scale times scale_mul. */
    mathutil_mtxA_push();
    for (i = 0; i < g_coli_course->anim_point_count; i++, entry++) {
        ColiCurveSet* curves;
        MtxPtr mtxa;
        S16Vec rot;
        f32 tz;
        f32 ty;
        f32 tx;

        obj = phys_get_obj(PHYS_KIND_ROCK, i);
        curves = entry->curves;
        obj->object = entry->param;
        obj->anim_frame = -entry->start_delay * 20;
        obj->anim = curves;
        obj->anim_scale = &entry->scale;
        obj->anim_rot = &entry->rot;
        obj->anim_pos = &entry->pos;
        mathutil_mtxA_from_translate(&entry->pos);
        mathutil_mtxA_rotate_z((s16)(s32)(PHYS_DEG_TO_S16 * entry->rot.z));
        mathutil_mtxA_rotate_y((s16)(s32)(PHYS_DEG_TO_S16 * entry->rot.y));
        mathutil_mtxA_rotate_x((s16)(s32)(PHYS_DEG_TO_S16 * entry->rot.x));
        tz = anim_curve_eval(curves->curves[5].count, curves->curves[5].keys, 0.0f);
        ty = anim_curve_eval(curves->curves[4].count, curves->curves[4].keys, 0.0f);
        tx = anim_curve_eval(curves->curves[3].count, curves->curves[3].keys, 0.0f);
        mathutil_mtxA_translate_xyz(tx, ty, tz);
        mathutil_mtxA_rotate_z(
            (s16)(s32)(PHYS_DEG_TO_S16 * anim_curve_eval(curves->curves[2].count, curves->curves[2].keys, 0.0f)));
        mathutil_mtxA_rotate_y(
            (s16)(s32)(PHYS_DEG_TO_S16 * anim_curve_eval(curves->curves[1].count, curves->curves[1].keys, 0.0f)));
        mathutil_mtxA_rotate_x(
            (s16)(s32)(PHYS_DEG_TO_S16 * anim_curve_eval(curves->curves[0].count, curves->curves[0].keys, 0.0f)));
        obj->scale.x = entry->scale.x * entry->scale_mul.x;
        obj->scale.y = entry->scale.y * entry->scale_mul.y;
        obj->scale.z = entry->scale.z * entry->scale_mul.z;
        mtxa = mathutil_scratch()->mtxa;
        obj->pos.x = mtxa[0][3];
        obj->pos.y = mtxa[1][3];
        obj->pos.z = mtxa[2][3];
        obj->prev_pos = obj->pos;
        mathutil_mtxA_to_euler_zyx_v(&rot);
        obj->rot.x = PHYS_S16_TO_RAD * (f32)rot.x;
        obj->rot.y = PHYS_S16_TO_RAD * (f32)rot.y;
        obj->rot.z = PHYS_S16_TO_RAD * (f32)rot.z;
    }
    mathutil_mtxA_pop();
}

/* Sets up the objects of the race: counts the objects of each kind, allocates them, resets them, places
 * them and sets their parameters; Casino Palace's coins start hidden; with rocks the shadow texture
 * is set up. */
/* @orig main_rel 0x000E3324 */
void phys_init(void) {
    PhysGroup* groups = s_phys_groups;
    ColiCoursePoint* point;
    PhysObj* obj;
    s16 kind;
    s16 count;
    s16 i;

    /* Counts: Casino Palace (venue 13) coins from bg_cas.c's max_count; one ETANK per course point with
     * flag 0x80000000. */
    if (g_course_venue[stage_get_course()] == 13) {
        groups[PHYS_KIND_COIN].count = bg_cas_get_coins()->max_count;
    }
    groups[PHYS_KIND_ETANK].count = 0;
    count = (s16)g_coli_course->point_count;
    point = g_coli_course->points;
    for (i = 0; i < count; i++, point++) {
        if (point->flags & 0x80000000) {
            groups[PHYS_KIND_ETANK].count++;
        }
    }
    /* Course 0x25: FLAG0 = the anim points of the story level, no rocks; other courses: one ROCK per anim
     * point, no FLAG0. */
    if (stage_get_course() == 0x25) {
        ColiCourseAnimPoint* entry = g_coli_course->anim_points;
        u8 level = (g_game_mode == MD_STORY) ? (u8)g_race_mode.level : 0;
        s32 total = g_coli_course->anim_point_count;
        s32 n = 0;

        for (i = 0; i < total; i++, entry++) {
            if ((entry->param & 0xF) == level) {
                n++;
            }
        }
        groups[PHYS_KIND_FLAG0].count = (s16)n;
        groups[PHYS_KIND_ROCK].count = 0;
    } else {
        groups[PHYS_KIND_FLAG0].count = 0;
        groups[PHYS_KIND_ROCK].count = (s16)g_coli_course->anim_point_count;
    }
    phys_alloc_objects();
    for (kind = 0; kind < PHYS_KIND_NUM; kind++) {
        count = phys_get_count(kind);
        obj = phys_get_obj(kind, 0);
        for (i = 0; i < count; i++, obj++) {
            phys_obj_reset(obj, "FavpwrsnftT");
        }
    }
    phys_place_from_course();
    for (kind = 0; kind < PHYS_KIND_NUM; kind++) {
        count = phys_get_count(kind);
        obj = phys_get_obj(kind, 0);
        for (i = 0; i < count; i++, obj++) {
            phys_obj_setup(kind, i, obj);
        }
    }
    phys_place_on_track();
    if (g_course_venue[stage_get_course()] == 13) {
        for (i = 0; i < phys_get_count(PHYS_KIND_COIN); i++) {
            phys_obj_set_flags(phys_get_obj(PHYS_KIND_COIN, i), PHYS_FLAG_NODISP | PHYS_FLAG_NOCALC);
        }
    }
    if (phys_get_count(PHYS_KIND_ROCK) != 0) {
        phys_shadow_init(320.0f, 224.0f);
        s_phys_shadow.flags |= PHYS_SHADOW_ACTIVE;
    } else {
        s_phys_shadow.flags &= ~PHYS_SHADOW_ACTIVE;
    }
}

/* Frees the shadow texture and the objects. */
/* @orig main_rel 0x000E35F0 */
void phys_free(void) {
    if (s_phys_shadow.flags & PHYS_SHADOW_ACTIVE) {
        car_view_free_tex(&s_phys_shadow.view);
        s_phys_shadow.flags &= ~PHYS_SHADOW_ACTIVE;
    }
    if (s_phys_groups[PHYS_KIND_PYLON].objs != NULL) {
        alloc_free(g_main_heap, s_phys_groups[PHYS_KIND_PYLON].objs, "phys.c", 2647);
        s_phys_groups[PHYS_KIND_PYLON].objs = NULL;
        s_phys_groups[PHYS_KIND_PYLON].count = 0;
    }
    if (s_phys_groups[PHYS_KIND_FLAG0].objs != NULL) {
        alloc_free(g_main_heap, s_phys_groups[PHYS_KIND_FLAG0].objs, "phys.c", 2648);
        s_phys_groups[PHYS_KIND_FLAG0].objs = NULL;
        s_phys_groups[PHYS_KIND_FLAG0].count = 0;
    }
    if (s_phys_groups[PHYS_KIND_ROCK].objs != NULL) {
        alloc_free(g_main_heap, s_phys_groups[PHYS_KIND_ROCK].objs, "phys.c", 2649);
        s_phys_groups[PHYS_KIND_ROCK].objs = NULL;
        s_phys_groups[PHYS_KIND_ROCK].count = 0;
    }
    if (s_phys_groups[PHYS_KIND_SROCK].objs != NULL) {
        alloc_free(g_main_heap, s_phys_groups[PHYS_KIND_SROCK].objs, "phys.c", 2650);
        s_phys_groups[PHYS_KIND_SROCK].objs = NULL;
        s_phys_groups[PHYS_KIND_SROCK].count = 0;
    }
    if (s_phys_groups[PHYS_KIND_COIN].objs != NULL) {
        alloc_free(g_main_heap, s_phys_groups[PHYS_KIND_COIN].objs, "phys.c", 2651);
        s_phys_groups[PHYS_KIND_COIN].objs = NULL;
        s_phys_groups[PHYS_KIND_COIN].count = 0;
    }
    if (s_phys_groups[PHYS_KIND_ETANK].objs != NULL) {
        alloc_free(g_main_heap, s_phys_groups[PHYS_KIND_ETANK].objs, "phys.c", 2652);
        s_phys_groups[PHYS_KIND_ETANK].objs = NULL;
        s_phys_groups[PHYS_KIND_ETANK].count = 0;
    }
}

/* Puts the allocated objects back to their start (race restart). */
/* @orig main_rel 0x000E3778 */
void phys_reset(void) {
    PhysObj* obj;
    s16 kind;
    s16 count;
    s16 i;

    for (kind = 0; kind < PHYS_KIND_NUM; kind++) {
        count = phys_get_count(kind);
        obj = phys_get_obj(kind, 0);
        for (i = 0; i < count; i++, obj++) {
            phys_obj_reset(obj, "FavpwrsnftT");
        }
    }
    phys_place_from_course();
    for (kind = 0; kind < PHYS_KIND_NUM; kind++) {
        count = phys_get_count(kind);
        obj = phys_get_obj(kind, 0);
        for (i = 0; i < count; i++, obj++) {
            phys_obj_setup(kind, i, obj);
        }
    }
    phys_place_on_track();
    if (g_course_venue[stage_get_course()] == 13) {
        for (i = 0; i < phys_get_count(PHYS_KIND_COIN); i++) {
            phys_obj_set_flags(phys_get_obj(PHYS_KIND_COIN, i), PHYS_FLAG_NODISP | PHYS_FLAG_NOCALC);
        }
    }
}

/* Draws the objects without POST_BG (the coins load their shared model's material once first). */
/* @orig main_rel 0x000E38D4 */
void phys_draw(void) {
    s16 kind;

    bg_setup_view();
    for (kind = 0; kind < PHYS_KIND_NUM; kind++) {
        s16 count = phys_get_count(kind);
        PhysObj* obj = phys_get_obj(kind, 0);
        s16 i;

        if (obj != NULL && obj->kind == PHYS_KIND_COIN && !(obj->flags & PHYS_FLAG_POST_BG)) {
            avdisp_set_model_material(g_coli_course->objects[obj->object].tmpl->lods->model);
            avdisp_load_env_map_mtx();
        }
        for (i = 0; i < count; i++, obj++) {
            if (!(obj->flags & PHYS_FLAG_POST_BG)) {
                phys_obj_draw(obj);
            }
        }
    }
    bg_restore_order_nodes();
}

/* Lays the rocks' shadow texture over the screen (half transparent) and draws the POST_BG objects. */
/* @orig main_rel 0x000E39F0 */
void phys_draw_post_bg(void) {
    s16 kind;

    if (s_phys_shadow.flags & PHYS_SHADOW_ACTIVE) {
        FontSprite sprite = g_font_sprite_default;
        f32 sx;
        f32 sy;

        sprite.x = 320.0f;
        sprite.y = 240.0f;
        sprite.z = 255.0f;
        sx = 640.0f / (f32)s_phys_shadow.view.tex_width;
        sy = 480.0f / (f32)s_phys_shadow.view.tex_height;
        sprite.scale_x = sprite.scale_x * sx;
        sprite.scale_y = sprite.scale_y * sy;
        if (prog_is_wide_screen()) {
            sprite.scale_x = sprite.scale_x * 1.2705883f;
            sprite.scale_y = sprite.scale_y * 1.2705883f;
        }
        sprite.color = (GXColor){0, 0, 0, 0};
        sprite.alpha = 0.5f;
        sprite.flags = 10;
        sprite_draw_with_pixels(&sprite, s_phys_shadow.view.tex_format, s_phys_shadow.view.tex_width, s_phys_shadow.view.tex_height,
                   s_phys_shadow.view.tex);
    }
    bg_setup_view();
    for (kind = 0; kind < PHYS_KIND_NUM; kind++) {
        s16 count = phys_get_count(kind);
        PhysObj* obj = phys_get_obj(kind, 0);
        s16 i;

        if (obj != NULL && obj->kind == PHYS_KIND_COIN && (obj->flags & PHYS_FLAG_POST_BG)) {
            avdisp_set_model_material(g_coli_course->objects[obj->object].tmpl->lods->model);
            avdisp_load_env_map_mtx();
        }
        obj = phys_get_obj(kind, 0);
        for (i = 0; i < count; i++, obj++) {
            if (obj->flags & PHYS_FLAG_POST_BG) {
                phys_obj_draw(obj);
            }
        }
    }
    bg_restore_order_nodes();
}

/* One frame of a group: forces (gravity, air drag, ground friction), velocity, collisions with the
 * course, the other objects and the machines, motion, the LATE_VANISH fade and revive, and the matrix. */
/* @orig main_rel 0x000E3C38 */
void phys_update_objects(PhysObj* objs, s16 count) {
    PhysObj* obj;
    s16 i;

    if (count <= 0) {
        return;
    }

    for (i = 0, obj = objs; i < count; i++, obj++) {
        obj->hit_cars = 0;
        if (!(obj->flags & PHYS_FLAG_NOCALC)) {
            if (obj->flags & PHYS_FLAG_HIT_STG) {
                obj->stg_hit_frame = g_frame_counter;
            }
            if ((u32)g_frame_counter - (u32)obj->stg_hit_frame > 4) {
                obj->flags &= ~PHYS_FLAG_LAND;
                obj->flags &= ~PHYS_FLAG_STABLE;
            }
            if (obj->flags & PHYS_FLAG_LAND) {
                obj->land_frame = g_frame_counter;
            }
            if ((u32)g_frame_counter - (u32)obj->land_frame > 4) {
                obj->flags &= ~PHYS_FLAG_LAND2STAND;
            }
            if (!(obj->flags & PHYS_FLAG_LAND2STAND)) {
                obj->unk_158 = 0;
            }
            obj->flags &= ~PHYS_FLAG_HIT_PHYS;
            obj->hit_target = NULL;
            mem_set_fast(&obj->force, 0, sizeof(Vec));
        }
        if (!(obj->flags & PHYS_FLAG_NOCALC)) {
            obj->flags &= ~PHYS_FLAG_DISPVEC;
            obj->flags &= ~PHYS_FLAG_DISP_NORMAL;
            obj->flags &= ~PHYS_FLAG_COLI_DISP;
        }
    }

    /* forces and velocity */
    for (i = 0, obj = objs; i < count; i++, obj++) {
        if (obj->flags & PHYS_FLAG_NOCALC) {
            continue;
        }
        if (obj->flags & PHYS_FLAG_OBEY_STCOLI) {
            phys_obj_follow_anim(obj);
            continue;
        }
        if (obj->pos.y < -10000.0f) {
            obj->flags |= PHYS_FLAG_NODISP | PHYS_FLAG_NOCALC;
            continue;
        }
        if (!(obj->flags & PHYS_FLAG_NOGRAVITY)) {
            f32 g = PHYS_GRAVITY * obj->mass;

            obj->force.x += obj->normal.x * g;
            obj->force.y += obj->normal.y * g;
            obj->force.z += obj->normal.z * g;
        }
        if (0.0f != obj->drag && !(obj->flags & PHYS_FLAG_NOAIR)) {
            f32 drag = -obj->drag;
            f32 damp;

            obj->force.x += obj->vel.x * drag;
            obj->force.y += obj->vel.y * drag;
            obj->force.z += obj->vel.z * drag;
            damp = obj->drag / obj->mass;
            damp = (damp < 1.0f) ? damp : 1.0f;
            damp = -damp;
            obj->omega.x += obj->omega.x * damp;
            obj->omega.y += obj->omega.y * damp;
            obj->omega.z += obj->omega.z * damp;
        }
        phys_obj_stand_up(obj, &obj->contact_normal);
        if (obj->flags & PHYS_FLAG_LAND) {
            f32 len = mathutil_sqrt(ppc_len2(obj->force.x, obj->force.y, obj->force.z));

            if (!(obj->flags & PHYS_FLAG_STAY) || 0.0f != len) {
                f32 c = mathutil_vec_dot_normalized_safe(&obj->force, &obj->contact_normal);

                if (!(c > 0.0f)) {
                    const Vec* n = &obj->contact_normal;
                    f32 friction = (obj->flags & PHYS_FLAG_STAY) ? obj->friction_static : obj->friction_kinetic;
                    f32 normal_force = c * (-friction * len);
                    f32 tangent = mathutil_sqrt(1.0f - c * c);
                    Vec f;
                    Vec side;
                    Vec dir;
                    Vec fric;
                    f32 d;
                    f32 scale;

                    mem_copy_fast(&f, &obj->force, sizeof(Vec));
                    /* the part of the force along the surface: (f x n) x n */
                    side.x = ppc_fnmsubs(f.z, n->y, f.y * n->z);
                    side.y = ppc_fnmsubs(f.x, n->z, f.z * n->x);
                    side.z = ppc_fnmsubs(f.y, n->x, f.x * n->y);
                    dir.x = ppc_fnmsubs(side.z, n->y, side.y * n->z);
                    dir.y = ppc_fnmsubs(side.x, n->z, side.z * n->x);
                    dir.z = ppc_fnmsubs(side.y, n->x, side.x * n->y);
                    if (ppc_len2(dir.x, dir.y, dir.z) > 0.0f) {
                        mathutil_vec_normalize_len(&dir);
                    }
                    d = ppc_dot3(f.x, f.y, f.z, dir.x, dir.y, dir.z);
                    if (!(d > 0.0f)) {
                        dir.x *= -1.0f;
                        dir.y *= -1.0f;
                        dir.z *= -1.0f;
                    }
                    scale = len * tangent;
                    dir.x *= scale;
                    dir.y *= scale;
                    dir.z *= scale;
                    mem_copy_fast(&obj->force, &dir, sizeof(Vec));
                    if (obj->flags & PHYS_FLAG_STAY) {
                        mathutil_vec_set_len(&obj->force, &fric, -normal_force);
                    } else {
                        mathutil_vec_set_len(&obj->vel, &fric, -normal_force);
                    }
                    obj->force.x = fric.x + obj->force.x;
                    obj->force.y = fric.y + obj->force.y;
                    obj->force.z = fric.z + obj->force.z;
                }
            }
        }
        if (!(obj->flags & PHYS_FLAG_STOP)) {
            f32 inv_mass = 1.0f / obj->mass;

            obj->accel.x = obj->force.x * inv_mass;
            obj->accel.y = obj->force.y * inv_mass;
            obj->accel.z = obj->force.z * inv_mass;
            obj->vel.x += obj->accel.x;
            obj->vel.y += obj->accel.y;
            obj->vel.z += obj->accel.z;
        }
    }

    /* collisions between the objects */
    for (i = 0, obj = objs; i < count; i++, obj++) {
        if (!(obj->flags & PHYS_FLAG_NOCALC)) {
            phys_obj_coli_objs(obj, objs, count);
        }
    }

    /* collisions with the machines */
    for (i = 0, obj = objs; i < count; i++, obj++) {
        s16 car_count;
        s16 j;

        if (obj->flags & PHYS_FLAG_NOCALC) {
            continue;
        }
        car_count = car_get_num();
        if (obj->flags & PHYS_FLAG_NOCOLI_CAR) {
            continue;
        }
        for (j = 0; j < car_count; j++) {
            Car* car = car_get(j);

            if (!(obj->flags & PHYS_FLAG_COLI_P_CAR) || car->player != -1) {
                phys_obj_coli_car(car, obj);
            }
        }
    }

    /* collisions with the course */
    for (i = 0, obj = objs; i < count; i++, obj++) {
        if (!(obj->flags & PHYS_FLAG_NOCALC)) {
            phys_obj_coli_stage(obj);
        }
    }

    /* motion, vanish / revive, matrix */
    for (i = 0, obj = objs; i < count; i++, obj++) {
        if (obj->flags & PHYS_FLAG_NOCALC) {
            continue;
        }
        if (!(obj->flags & PHYS_FLAG_STOP)) {
            mem_copy_fast(&obj->prev_pos, &obj->pos, sizeof(Vec));
            obj->speed = mathutil_sqrt(ppc_len2(obj->vel.x, obj->vel.y, obj->vel.z));
            if (fabs(obj->speed) < PHYS_FLT_EPSILON) {
                obj->flags |= PHYS_FLAG_STAY;
                phys_obj_set_vel(obj, NULL);
            } else {
                obj->flags &= ~PHYS_FLAG_STAY;
                obj->pos.x += obj->vel.x;
                obj->pos.y += obj->vel.y;
                obj->pos.z += obj->vel.z;
            }
            obj->rot.x += obj->omega.x;
            obj->rot.y += obj->omega.y;
            obj->rot.z += obj->omega.z;
        }
        if (obj->flags & PHYS_FLAG_LATE_VANISH) {
            if (obj->vanish_frame != -1) {
                if ((u32)g_frame_counter - (u32)obj->vanish_frame > obj->vanish_delay) {
                    f32 alpha = obj->alpha - 0.05f;

                    if (alpha <= 0.0f) {
                        alpha = 0.0f;
                    }
                    obj->alpha = alpha;
                }
                if (obj->alpha <= 0.0f) {
                    s32 clear = 1;
                    s16 j;

                    obj->flags |= PHYS_FLAG_NOCOLI_CAR;
                    for (j = 0; j < car_get_num(); j++) {
                        Car* car = car_get(j);
                        Vec d;

                        d.x = car->pos.x - obj->home_pos.x;
                        d.y = car->pos.y - obj->home_pos.y;
                        d.z = car->pos.z - obj->home_pos.z;
                        if (ppc_len2(d.x, d.y, d.z) < PHYS_REVIVE_DIST2) {
                            clear = 0;
                            break;
                        }
                    }
                    if (obj->flags & PHYS_FLAG_RIVIVE) {
                        if (clear == 1) {
                            obj->vanish_frame = -1;
                            obj->vanish_delay = PHYS_VANISH_DELAY;
                            if (obj->flags & PHYS_FLAG_BY_COLIDATA) {
                                phys_obj_set_pos(obj, &obj->home_pos);
                                phys_obj_set_normal(obj, &obj->home_up);
                            } else {
                                Vec up = {0.0f, 1.0f, 0.0f};

                                phys_obj_set_pos(obj, NULL);
                                phys_obj_set_normal(obj, &up);
                            }
                            mem_copy_fast(obj->sect, obj->home_sect, sizeof(obj->sect));
                            phys_obj_reset(obj, "Favwr");
                            if (!(obj->flags & PHYS_FLAG_NOGRAVITY)) {
                                f32 lift = 0.5f * obj->radius;
                                Vec ofs;

                                ofs.x = obj->normal.x * lift;
                                ofs.y = obj->normal.y * lift;
                                ofs.z = obj->normal.z * lift;
                                obj->pos.x += ofs.x;
                                obj->pos.y += ofs.y;
                                obj->pos.z += ofs.z;
                                obj->prev_pos.x += ofs.x;
                                obj->prev_pos.y += ofs.y;
                                obj->prev_pos.z += ofs.z;
                            }
                        }
                    } else {
                        obj->flags |= PHYS_FLAG_NODISP | PHYS_FLAG_NOCALC;
                    }
                }
            } else {
                f32 alpha = 0.05f + obj->alpha;

                if (alpha >= 1.0f) {
                    alpha = 1.0f;
                }
                obj->alpha = alpha;
                if (obj->alpha >= 1.0f && (obj->flags & PHYS_FLAG_NOCOLI_CAR)) {
                    obj->flags &= ~PHYS_FLAG_NOCOLI_CAR;
                }
            }
        }
        mathutil_mtxA_from_translate(&obj->pos);
        mathutil_mtxA_rotate_z((s16)(s32)(PHYS_RAD_TO_S16 * obj->rot.z));
        mathutil_mtxA_rotate_y((s16)(s32)(PHYS_RAD_TO_S16 * obj->rot.y));
        mathutil_mtxA_rotate_x((s16)(s32)(PHYS_RAD_TO_S16 * obj->rot.x));
        mathutil_mtxA_scale(&obj->scale);
        mathutil_mtxA_to_mtx(obj->mtx);
    }
}

/* One frame of all objects. */
/* @orig main_rel 0x000E49D4 */
void phys_update(void) {
    s16 kind;

    for (kind = 0; kind < PHYS_KIND_NUM; kind++) {
        s16 count = phys_get_count(kind);

        phys_update_objects(phys_get_obj(kind, 0), count);
    }
}

/* Debug: prints the state of an object at a screen position with `print` (font.c's printf at 0.4 scale
 * or print_printf). */
/* @orig main_rel 0x000E4A38 */
void phys_obj_print_info(PhysObj* obj, s16 x, s16 y, PhysPrintFunc print) {
    Vec* v;
    char hit[16];
    s16 i;

    /* font_printf: the position and scale 0.4; print_printf: the pixel position. */
    if (print == font_printf) {
        font_print_set_pos((f32)x, (f32)y);
        font_print_set_scale(0.4f, 0.4f);
    } else if (print == print_printf) {
        print_locate_pixel(x, y);
    }
    /* ID_SECT_DISP objects print only the index and the track sector. */
    if (obj->flags & PHYS_FLAG_ID_SECT_DISP) {
        print("%2d\n", phys_obj_get_index(obj));
        print("%2d\n", phys_obj_get_sect(obj));
        return;
    }
    /* Index, kind and the constants (k is printed as the drag x 60). */
    print("id  : %2d\n", phys_obj_get_index(obj));
    print("type: %s\n", s_phys_kind_names[phys_obj_get_kind(obj)]);
    print("e   : %5.3f\n", phys_obj_get_restitution(obj));
    print("m   : %5.3f\n", phys_obj_get_mass(obj));
    print("u   : %5.3f\n", phys_obj_get_friction_static(obj));
    print("mu  : %5.3f\n", phys_obj_get_friction_kinetic(obj));
    print("k   : %5.3f\n", 60.0f * phys_obj_get_drag(obj));
    v = phys_obj_get_force(obj);
    print("F   : ");
    print("%5.3f ", v->x);
    print("%5.3f ", v->y);
    print("%5.3f\n", v->z);
    v = phys_obj_get_accel(obj);
    print("a   : ");
    print("%5.3f ", v->x);
    print("%5.3f ", v->y);
    print("%5.3f\n", v->z);
    v = phys_obj_get_vel(obj);
    print("v   : ");
    print("%5.3f ", v->x);
    print("%5.3f ", v->y);
    print("%5.3f\n", v->z);
    print("magv: %5.3f\n", phys_obj_get_speed(obj));
    v = phys_obj_get_pos(obj);
    print("pos : ");
    print("%5.3f ", v->x);
    print("%5.3f ", v->y);
    print("%5.3f\n", v->z);
    v = phys_obj_get_omega(obj);
    print("w   : ");
    print("%5.3f ", v->x);
    print("%5.3f ", v->y);
    print("%5.3f\n", v->z);
    v = phys_obj_get_rot(obj);
    print("rot : ");
    print("%5.3f ", v->x);
    print("%5.3f ", v->y);
    print("%5.3f\n", v->z);
    print("r   : %5.3f\n", phys_obj_get_radius(obj));
    v = phys_obj_get_scale(obj);
    print("scl : ");
    print("%5.3f ", v->x);
    print("%5.3f ", v->y);
    print("%5.3f\n", v->z);
    print("sect: %3d\n", obj->sect[0]);
    print("norm: ");
    print("%5.3f ", obj->normal.x);
    print("%5.3f ", obj->normal.y);
    print("%5.3f\n", obj->normal.z);
    hit[0] = '\0';
    if (obj->flags & PHYS_FLAG_HIT_CAR) {
        strcpy(hit, "Car ");
    }
    if (obj->flags & PHYS_FLAG_HIT_STG) {
        strcat(hit, "Stg ");
    }
    if (obj->flags & PHYS_FLAG_HIT_PHYS) {
        strcat(hit, "Phys ");
    }
    print("HIT : %s\n", hit);
    /* List the machines this object touched this frame. */
    print("car :");
    for (i = 0; i < 32; i++) {
        if (phys_obj_get_hit_cars(obj) & (1u << i)) {
            print("%d ", i);
        }
    }
    print("\n");
}

/* Debug: phys_obj_print_info at the object's position on the screen. */
/* @orig main_rel 0x000E50F0 */
void phys_obj_print_info_on_screen(PhysObj* obj, PhysPrintFunc print) {
    Vec screen;

    mathutil_mtxA_from_mtxB();
    mathutil_project_point_on_screen(&obj->pos, &screen, prog_get_tan_half_fovy());
    phys_obj_print_info(obj, (s16)(s32)screen.x, (s16)(s32)screen.y, print);
}

/* Debug: prints the names of the object's flags at its position on the screen. */
/* @orig main_rel 0x000E5164 */
void phys_obj_print_flags_on_screen(PhysObj* obj, PhysPrintFunc print) {
    Vec screen;
    s32 x;
    s32 y;
    s16 i;

    mathutil_mtxA_from_mtxB();
    mathutil_project_point_on_screen(&obj->pos, &screen, prog_get_tan_half_fovy());
    x = (s32)screen.x;
    y = (s32)screen.y;
    if (print == font_printf) {
        font_print_set_pos((f32)(s16)x, (f32)(s16)y);
        font_print_set_scale(0.4f, 0.4f);
    } else if (print == print_printf) {
        print_locate_pixel(x, y);
    }
    for (i = 0; i < 64; i++) {
        /* port: the original tests flags & (s64)(s32)(1 << i): the PowerPC shift yields 0 for i >= 32 (those
         * flags are never listed) and bit 31 is sign-extended (HIT_CAR is listed when any bit 31..63 is
         * set) */
        s32 bit = (i < 32) ? (s32)(1u << i) : 0;

        if (obj->flags & (u64)(s64)bit) {
            print("%s\n", s_phys_flag_names[i]);
        }
    }
}

/* Debug: prints the object's speed (km/h and units per frame) at its position on the screen. */
/* @orig main_rel 0x000E52F8 */
void phys_obj_print_speed_on_screen(PhysObj* obj, PhysPrintFunc print) {
    Vec screen;
    s32 x;
    s32 y;

    mathutil_mtxA_from_mtxB();
    mathutil_project_point_on_screen(&obj->pos, &screen, prog_get_tan_half_fovy());
    x = (s32)screen.x;
    y = (s32)screen.y;
    if (print == font_printf) {
        font_print_set_pos((f32)(s16)x, (f32)(s16)y);
        font_print_set_scale(0.4f, 0.4f);
    } else if (print == print_printf) {
        print_locate_pixel(x, y);
    }
    if (!(fabs(obj->speed) < PHYS_FLT_EPSILON)) {
        print("%2.2f Km/H\n", 216.0 * obj->speed);
        print("%2.2f m/f\n", obj->speed);
    }
}

/* Number of objects of a kind; -1 for an invalid kind. */
/* @orig main_rel 0x000E5430 */
s16 phys_get_count(s16 kind) {
    switch (kind) {
        case PHYS_KIND_PYLON:
            return s_phys_groups[PHYS_KIND_PYLON].count;
        case PHYS_KIND_FLAG0:
            return s_phys_groups[PHYS_KIND_FLAG0].count;
        case PHYS_KIND_ROCK:
            return s_phys_groups[PHYS_KIND_ROCK].count;
        case PHYS_KIND_SROCK:
            return s_phys_groups[PHYS_KIND_SROCK].count;
        case PHYS_KIND_COIN:
            return s_phys_groups[PHYS_KIND_COIN].count;
        case PHYS_KIND_ETANK:
            return s_phys_groups[PHYS_KIND_ETANK].count;
        default:
            return -1;
    }
}

/* Object `index` of a kind; NULL for an invalid kind. */
/* @orig main_rel 0x000E54A8 */
PhysObj* phys_get_obj(s16 kind, s16 index) {
    switch (kind) {
        case PHYS_KIND_PYLON:
            return s_phys_groups[PHYS_KIND_PYLON].objs + index;
        case PHYS_KIND_FLAG0:
            return s_phys_groups[PHYS_KIND_FLAG0].objs + index;
        case PHYS_KIND_ROCK:
            return s_phys_groups[PHYS_KIND_ROCK].objs + index;
        case PHYS_KIND_SROCK:
            return s_phys_groups[PHYS_KIND_SROCK].objs + index;
        case PHYS_KIND_COIN:
            return s_phys_groups[PHYS_KIND_COIN].objs + index;
        case PHYS_KIND_ETANK:
            return s_phys_groups[PHYS_KIND_ETANK].objs + index;
        default:
            return NULL;
    }
}

/* Number of objects of a kind not collected (GET) yet. */
/* @orig main_rel 0x000E5568 */
s16 phys_get_remaining_count(s16 kind) {
    s16 total = phys_get_count(kind);
    /* (inlined: the number of objects of the kind with GET) */
    s16 count = phys_get_count(kind);
    PhysObj* obj = phys_get_obj(kind, 0);
    s16 got = 0;
    s16 i;

    for (i = 0; i < count; i++, obj++) {
        if (obj->flags & PHYS_FLAG_GET) {
            got++;
        }
    }
    if (got == -1) {
        return got;
    }
    return total - got;
}

/* The object's index in its group. */
/* @orig main_rel 0x000E5724 */
s16 phys_obj_get_index(PhysObj* obj) {
    return obj->index;
}

/* The object's PHYS_KIND_*. */
/* @orig main_rel 0x000E572C */
s16 phys_obj_get_kind(PhysObj* obj) {
    return obj->kind;
}

/* The object's alpha (0..1); phys_obj_draw fades its scene objects by it. */
/* @orig main_rel 0x000E5734 */
f32 phys_obj_get_alpha(PhysObj* obj) {
    return obj->alpha;
}

/* The track node (sector) the object is on (sect[0]). */
/* @orig main_rel 0x000E573C */
s16 phys_obj_get_sect(PhysObj* obj) {
    return (s16)obj->sect[0];
}

/* The object's position (archive.c's computer drivers steer around obstacles by it). */
/* @orig main_rel 0x000E5748 */
Vec* phys_obj_get_pos(PhysObj* obj) {
    return &obj->pos;
}

/* The object's velocity (per frame). */
/* @orig main_rel 0x000E5750 */
Vec* phys_obj_get_vel(PhysObj* obj) {
    return &obj->vel;
}

/* The length of the object's velocity (per frame; x 216 is shown as km/h). */
/* @orig main_rel 0x000E5758 */
f32 phys_obj_get_speed(PhysObj* obj) {
    return obj->speed;
}

/* The object's rotation (radians, applied z, y, x). */
/* @orig main_rel 0x000E5760 */
Vec* phys_obj_get_rot(PhysObj* obj) {
    return &obj->rot;
}

/* The object's scale. */
/* @orig main_rel 0x000E5768 */
Vec* phys_obj_get_scale(PhysObj* obj) {
    return &obj->scale;
}

/* Whether any of the flags in `mask` is set. */
/* @orig main_rel 0x000E5770 */
BOOL phys_obj_test_flags(PhysObj* obj, u64 mask) {
    if (obj->flags & mask) {
        return TRUE;
    }
    return FALSE;
}

/* The object's restitution (e). */
/* @orig main_rel 0x000E57A4 */
f32 phys_obj_get_restitution(PhysObj* obj) {
    return obj->restitution;
}

/* The object's mass (m). */
/* @orig main_rel 0x000E57AC */
f32 phys_obj_get_mass(PhysObj* obj) {
    return obj->mass;
}

/* The object's static friction (u, used while STAY). */
/* @orig main_rel 0x000E57B4 */
f32 phys_obj_get_friction_static(PhysObj* obj) {
    return obj->friction_static;
}

/* The object's kinetic friction (mu). */
/* @orig main_rel 0x000E57BC */
f32 phys_obj_get_friction_kinetic(PhysObj* obj) {
    return obj->friction_kinetic;
}

/* Bit n: the object touched machine n this frame (story_mode.c's scripts test it). */
/* @orig main_rel 0x000E57C4 */
u32 phys_obj_get_hit_cars(PhysObj* obj) {
    return obj->hit_cars;
}

/* The sum of the forces on the object this frame (F). */
/* @orig main_rel 0x000E57CC */
Vec* phys_obj_get_force(PhysObj* obj) {
    return &obj->force;
}

/* The object's acceleration (a). */
/* @orig main_rel 0x000E57D4 */
Vec* phys_obj_get_accel(PhysObj* obj) {
    return &obj->accel;
}

/* The object's angular velocity (radians per frame). */
/* @orig main_rel 0x000E57DC */
Vec* phys_obj_get_omega(PhysObj* obj) {
    return &obj->omega;
}

/* The object's radius before its scale. */
/* @orig main_rel 0x000E57E4 */
f32 phys_obj_get_radius(PhysObj* obj) {
    return obj->radius;
}

/* The object's air drag per frame (k). */
/* @orig main_rel 0x000E57EC */
f32 phys_obj_get_drag(PhysObj* obj) {
    return obj->drag;
}

/* Sets the alpha (0..1); bg_cas.c fades the coins with it. */
/* @orig main_rel 0x000E57F4 */
void phys_obj_set_alpha(PhysObj* obj, f32 alpha) {
    obj->alpha = alpha;
}

/* Sets the velocity (NULL: zero). */
/* @orig main_rel 0x000E57FC */
void phys_obj_set_vel(PhysObj* obj, const Vec* vel) {
    if (vel == NULL) {
        mem_set_fast(&obj->vel, 0, sizeof(Vec));
    } else {
        mem_copy_fast(&obj->vel, vel, sizeof(Vec));
    }
}

/* Sets the rotation (NULL: zero). */
/* @orig main_rel 0x000E5840 */
void phys_obj_set_rot(PhysObj* obj, const Vec* rot) {
    if (rot == NULL) {
        mem_set_fast(&obj->rot, 0, sizeof(Vec));
    } else {
        mem_copy_fast(&obj->rot, rot, sizeof(Vec));
    }
}

/* Sets the scale (NULL: 1). */
/* @orig main_rel 0x000E5884 */
void phys_obj_set_scale(PhysObj* obj, const Vec* scale) {
    if (scale == NULL) {
        obj->scale.z = obj->scale.y = obj->scale.x = 1.0f;
    } else {
        mem_copy_fast(&obj->scale, scale, sizeof(Vec));
    }
}

/* Sets the normal (NULL: up). */
/* @orig main_rel 0x000E58CC */
void phys_obj_set_normal(PhysObj* obj, const Vec* normal) {
    if (normal == NULL) {
        Vec up = {0.0f, 1.0f, 0.0f};

        mem_copy_fast(&obj->normal, &up, sizeof(Vec));
    } else {
        mem_copy_fast(&obj->normal, normal, sizeof(Vec));
    }
}

/* Sets flags (PHYS_FLAG_*). */
/* @orig main_rel 0x000E5930 */
void phys_obj_set_flags(PhysObj* obj, u64 flags) { obj->flags |= flags; }

/* Clears flags (PHYS_FLAG_*). */
/* @orig main_rel 0x000E594C */
void phys_obj_clear_flags(PhysObj* obj, u64 flags) { obj->flags &= ~flags; }

/* Sets the restitution (phys_obj_reset's 'e'). */
/* @orig main_rel 0x000E5970 */
void phys_obj_set_restitution(PhysObj* obj, f32 restitution) { obj->restitution = restitution; }

/* Sets the mass (phys_obj_reset's 'm'). */
/* @orig main_rel 0x000E5978 */
void phys_obj_set_mass(PhysObj* obj, f32 mass) { obj->mass = mass; }

/* Sets the static friction (phys_obj_reset's 'u'). */
/* @orig main_rel 0x000E5980 */
void phys_obj_set_friction_static(PhysObj* obj, f32 friction) { obj->friction_static = friction; }

/* Sets the position and the previous position (NULL: zero). */
/* @orig main_rel 0x000E5988 */
void phys_obj_set_pos(PhysObj* obj, const Vec* pos) {
    if (pos == NULL) {
        mem_set_fast(&obj->pos, 0, sizeof(Vec));
    } else {
        mem_copy_fast(&obj->pos, pos, sizeof(Vec));
    }
    if (pos == NULL) {
        mem_set_fast(&obj->prev_pos, 0, sizeof(Vec));
    } else {
        mem_copy_fast(&obj->prev_pos, pos, sizeof(Vec));
    }
}

/* Sets the force (NULL: zero). */
/* @orig main_rel 0x000E5A0C */
void phys_obj_set_force(PhysObj* obj, const Vec* force) {
    if (force == NULL) {
        mem_set_fast(&obj->force, 0, sizeof(Vec));
    } else {
        mem_copy_fast(&obj->force, force, sizeof(Vec));
    }
}

/* Sets the acceleration (NULL: zero). */
/* @orig main_rel 0x000E5A50 */
void phys_obj_set_accel(PhysObj* obj, const Vec* accel) {
    if (accel == NULL) {
        mem_set_fast(&obj->accel, 0, sizeof(Vec));
    } else {
        mem_copy_fast(&obj->accel, accel, sizeof(Vec));
    }
}

/* Sets the angular velocity (NULL: zero). */
/* @orig main_rel 0x000E5A94 */
void phys_obj_set_omega(PhysObj* obj, const Vec* omega) {
    if (omega == NULL) {
        mem_set_fast(&obj->omega, 0, sizeof(Vec));
    } else {
        mem_copy_fast(&obj->omega, omega, sizeof(Vec));
    }
}

/* Sets the air drag per frame (phys_obj_reset's 'k'). */
/* @orig main_rel 0x000E5AD8 */
void phys_obj_set_drag(PhysObj* obj, f32 drag) { obj->drag = drag; }

/* ---- the physics test (a debug scene: main_rel 0xE5AE0-0xE87A4; the game never calls it) ---- */

/* The game's random numbers (g_rand_seed; inlined in the original): 0..0x7FFF. */
static inline s32 phys_rand(void) {
    g_rand_seed = g_rand_seed * 0x676A4B6Bu + 0x33CBu;
    return (s32)((g_rand_seed >> 16) & 0x7FFF);
}

/* Physics test: puts an object at its place in rows of 5 x 5 (layer index / 25) three diameters apart. */
static inline void phys_test_place(PhysObj* obj) {
    f32 step = 3.0f * (obj->radius * obj->scale.x);
    f32 ofs = 0.5f * step * 5.0f;

    obj->pos.x = step * (f32)(obj->index % 5) - ofs;
    obj->pos.y = step * (f32)(obj->index / 25);
    obj->pos.z = step * (f32)(obj->index % 25 / 5) - ofs;
    mem_copy_fast(&obj->prev_pos, &obj->pos, sizeof(Vec));
}

/* The friction of an object that lies on a surface with normal `n` (LAND): the force along the surface is
 * kept and the friction (static while STAY, else kinetic, against the force or the velocity) added. The
 * same code as in phys_update_objects. */
static inline void phys_obj_friction(PhysObj* obj, const Vec* n) {
    f32 len = mathutil_sqrt(ppc_len2(obj->force.x, obj->force.y, obj->force.z));

    if (!(obj->flags & PHYS_FLAG_STAY) || 0.0f != len) {
        f32 c = mathutil_vec_dot_normalized_safe(&obj->force, n);

        if (!(c > 0.0f)) {
            f32 friction = (obj->flags & PHYS_FLAG_STAY) ? obj->friction_static : obj->friction_kinetic;
            f32 normal_force = c * (-friction * len);
            f32 tangent = mathutil_sqrt(1.0f - c * c);
            Vec f;
            Vec side;
            Vec dir;
            Vec fric;
            f32 d;
            f32 scale;

            mem_copy_fast(&f, &obj->force, sizeof(Vec));
            /* the part of the force along the surface: (f x n) x n */
            side.x = ppc_fnmsubs(f.z, n->y, f.y * n->z);
            side.y = ppc_fnmsubs(f.x, n->z, f.z * n->x);
            side.z = ppc_fnmsubs(f.y, n->x, f.x * n->y);
            dir.x = ppc_fnmsubs(side.z, n->y, side.y * n->z);
            dir.y = ppc_fnmsubs(side.x, n->z, side.z * n->x);
            dir.z = ppc_fnmsubs(side.y, n->x, side.x * n->y);
            if (ppc_len2(dir.x, dir.y, dir.z) > 0.0f) {
                mathutil_vec_normalize_len(&dir);
            }
            d = ppc_dot3(f.x, f.y, f.z, dir.x, dir.y, dir.z);
            if (!(d > 0.0f)) {
                dir.x *= -1.0f;
                dir.y *= -1.0f;
                dir.z *= -1.0f;
            }
            scale = len * tangent;
            dir.x *= scale;
            dir.y *= scale;
            dir.z *= scale;
            mem_copy_fast(&obj->force, &dir, sizeof(Vec));
            if (obj->flags & PHYS_FLAG_STAY) {
                mathutil_vec_set_len(&obj->force, &fric, -normal_force);
            } else {
                mathutil_vec_set_len(&obj->vel, &fric, -normal_force);
            }
            obj->force.x = fric.x + obj->force.x;
            obj->force.y = fric.y + obj->force.y;
            obj->force.z = fric.z + obj->force.z;
        }
    }
}

/* Physics test: draws a grid of nx x nz cells on the x/z plane of matrix A, width x depth large and centred
 * on the origin (white lines). */
/* @orig main_rel 0x000E5AE0 */
void phys_test_draw_grid(s16 nx, s16 nz, f32 width, f32 depth) {
    GXColor color = {0xFF, 0xFF, 0xFF, 0xFF};
    Vec a;
    Vec b;
    f32 x0 = 0.5f * -width;
    f32 z0 = 0.5f * -depth;
    f32 z1 = -z0;
    f32 x1;
    f32 dx = width / (f32)nx;
    f32 dz = depth / (f32)nz;
    f32 x = x0;
    f32 z;
    s16 i;

    avline_set_width(6);
    for (i = 0; i < nx + 1; i++) {
        mem_set_fast(&a, 0, sizeof(Vec));
        mem_set_fast(&b, 0, sizeof(Vec));
        b.x = x;
        a.x = x;
        a.z = z0;
        b.z = z1;
        avline_draw_line(&a, &b, color);
        x += dx;
    }
    x1 = -x0;
    z = z0;
    for (i = 0; i < nz + 1; i++) {
        mem_set_fast(&a, 0, sizeof(Vec));
        mem_set_fast(&b, 0, sizeof(Vec));
        b.z = z;
        a.z = z;
        a.x = x0;
        b.x = x1;
        avline_draw_line(&a, &b, color);
        z += dz;
    }
}

/* Physics test: one frame of a group like phys_update_objects, on the test's floor plane instead of the
 * course. L (port 0, analog) puts the objects back into their rows with a random velocity and spin, Y
 * (port 1) puts them back without gravity; the first object waits at the cannon (mode 0) or is fired from
 * it (mode 1). */
/* @orig main_rel 0x000E5CC4 */
void phys_test_update_objects(PhysObj* objs, s16 count) {
    PhysObj* obj;
    s16 i;

    if (count <= 0) {
        return;
    }

    for (i = 0, obj = objs; i < count; i++, obj++) {
        obj->hit_cars = 0;
        if (!(obj->flags & PHYS_FLAG_NOCALC)) {
            if (obj->flags & PHYS_FLAG_HIT_STG) {
                obj->stg_hit_frame = g_frame_counter;
            }
            if ((u32)g_frame_counter - (u32)obj->stg_hit_frame > 4) {
                obj->flags &= ~PHYS_FLAG_LAND;
                obj->flags &= ~PHYS_FLAG_STABLE;
            }
            if (obj->flags & PHYS_FLAG_LAND) {
                obj->land_frame = g_frame_counter;
            }
            if ((u32)g_frame_counter - (u32)obj->land_frame > 4) {
                obj->flags &= ~PHYS_FLAG_LAND2STAND;
            }
            if (!(obj->flags & PHYS_FLAG_LAND2STAND)) {
                obj->unk_158 = 0;
            }
            obj->flags &= ~PHYS_FLAG_HIT_PHYS;
            obj->hit_target = NULL;
            mem_set_fast(&obj->force, 0, sizeof(Vec));
        }
        if (!(obj->flags & PHYS_FLAG_NOCALC)) {
            obj->flags &= ~PHYS_FLAG_DISPVEC;
            obj->flags &= ~PHYS_FLAG_DISP_NORMAL;
            obj->flags &= ~PHYS_FLAG_COLI_DISP;
        }
    }

    /* the pad resets */
    for (i = 0, obj = objs; i < count; i++, obj++) {
        if (obj->flags & PHYS_FLAG_NOCALC) {
            continue;
        }
        if (g_pad_buttons[0].stick & PAD_TRIGGER_L_ANALOG) {
            phys_obj_reset(obj, "Favpwr");
            phys_test_place(obj);
            obj->vel.z = (f32)(phys_rand() % 10) / 50.0f;
            obj->vel.y = (f32)(phys_rand() % 10) / 50.0f;
            obj->vel.x = (f32)(phys_rand() % 10) / 50.0f;
            obj->flags &= ~PHYS_FLAG_NOGRAVITY;
            obj->omega.x = PHYS_DEG_TO_RAD * (f32)(phys_rand() % 20 + 1);
            obj->omega.y = PHYS_DEG_TO_RAD * (f32)(phys_rand() % 20 + 1);
            obj->omega.z = PHYS_DEG_TO_RAD * (f32)(phys_rand() % 20 + 1);
        } else if (g_pad_buttons[1].held & PAD_BUTTON_Y) {
            phys_obj_reset(obj, "Favpwr");
            obj->flags |= PHYS_FLAG_NOGRAVITY;
            phys_test_place(obj);
            if (s_phys_test.mode != 0) {
                s_phys_test.mode = 0;
            }
        }
    }

    /* forces and velocity */
    for (i = 0, obj = objs; i < count; i++, obj++) {
        if (obj->flags & PHYS_FLAG_NOCALC) {
            continue;
        }
        if (!(obj->flags & PHYS_FLAG_NOGRAVITY)) {
            f32 g = PHYS_GRAVITY * obj->mass;
            Vec gf;

            gf.x = obj->normal.x * g;
            gf.y = obj->normal.y * g;
            gf.z = obj->normal.z * g;
            obj->force.x = obj->force.x + gf.x;
            obj->force.y = obj->force.y + gf.y;
            obj->force.z = obj->force.z + gf.z;
        }
        if (0.0f != obj->drag && !(obj->flags & PHYS_FLAG_NOAIR)) {
            f32 drag = -obj->drag;
            f32 damp;
            Vec df;
            Vec dw;

            df.x = obj->vel.x * drag;
            df.y = obj->vel.y * drag;
            df.z = obj->vel.z * drag;
            obj->force.x = obj->force.x + df.x;
            obj->force.y = obj->force.y + df.y;
            obj->force.z = obj->force.z + df.z;
            damp = obj->drag / obj->mass;
            damp = (damp < 1.0f) ? damp : 1.0f;
            damp = -damp;
            dw.x = obj->omega.x * damp;
            dw.y = obj->omega.y * damp;
            dw.z = obj->omega.z * damp;
            obj->omega.x = obj->omega.x + dw.x;
            obj->omega.y = obj->omega.y + dw.y;
            obj->omega.z = obj->omega.z + dw.z;
        }
        phys_obj_stand_up(obj, &s_phys_test.floor_normal);
        if (obj->flags & PHYS_FLAG_LAND) {
            phys_obj_friction(obj, &s_phys_test.floor_normal);
        }
        if (!(obj->flags & PHYS_FLAG_STOP)) {
            f32 inv_mass = 1.0f / obj->mass;

            obj->accel.x = obj->force.x * inv_mass;
            obj->accel.y = obj->force.y * inv_mass;
            obj->accel.z = obj->force.z * inv_mass;
            obj->vel.x = obj->vel.x + obj->accel.x;
            obj->vel.y = obj->vel.y + obj->accel.y;
            obj->vel.z = obj->vel.z + obj->accel.z;
        }
    }

    /* the cannon: the first object waits at it or is fired */
    if (s_phys_test.mode == 0) {
        phys_obj_set_vel(objs, NULL);
        phys_obj_set_pos(objs, &s_phys_test.launch_pos);
    } else if (s_phys_test.mode == 1) {
        mathutil_vec_set_len(&s_phys_test.launch_pos, &s_phys_test.launch_vel, -s_phys_test.launch_speed);
        phys_obj_set_vel(objs, &s_phys_test.launch_vel);
        s_phys_test.mode = 2;
    }

    /* collisions between the objects */
    for (i = 0, obj = objs; i < count; i++, obj++) {
        if (!(obj->flags & PHYS_FLAG_NOCALC)) {
            phys_obj_coli_objs(obj, objs, count);
        }
    }

    /* collisions with the floor */
    for (i = 0, obj = objs; i < count; i++, obj++) {
        if (obj->flags & PHYS_FLAG_NOCALC) {
            continue;
        }
        if (obj->flags & PHYS_FLAG_LAND) {
            phys_obj_set_normal(obj, &s_phys_test.floor_normal);
        }
        switch (obj->shape) {
            case PHYS_SHAPE_CYLINDER: {
                Vec push;
                s16 res = phys_cylinder_hit_plane(&obj->prev_pos, &obj->pos, obj->mtx, &s_phys_test_floor_pos,
                                                  &s_phys_test.floor_normal, &push, &obj->contact_local,
                                                  obj->cyl_radius * obj->scale.x, obj->cyl_height * obj->scale.y);

                if (res != 0) {
                    obj->flags |= PHYS_FLAG_HIT_STG;
                    if (res != 3) {
                        obj->flags |= PHYS_FLAG_STABLE;
                    }
                    obj->pos.x = obj->pos.x + push.x;
                    obj->pos.y = obj->pos.y + push.y;
                    obj->pos.z = obj->pos.z + push.z;
                    /* (phys_obj_bounce inlined) */
                    phys_obj_bounce_code(obj, &s_phys_test.floor_normal, 0.05f * obj->restitution);
                }
                break;
            }
            default: {
                Mtx floor_mtx;
                Vec rel;
                Vec push;
                f32 d;
                f32 r;
                BOOL hit;

                mathutil_mtxA_from_translate(&s_phys_test_floor_pos);
                mathutil_mtxA_rotate_z((s16)(s32)(PHYS_DEG_TO_S16 * (f32)s_phys_test.floor_angle));
                mathutil_mtxA_to_mtx(floor_mtx); /* (not used) */
                rel.x = obj->pos.x - s_phys_test_floor_pos.x;
                rel.y = obj->pos.y - s_phys_test_floor_pos.y;
                rel.z = obj->pos.z - s_phys_test_floor_pos.z;
                d = ppc_dot3(rel.x, rel.y, rel.z, s_phys_test.floor_normal.x, s_phys_test.floor_normal.y,
                             s_phys_test.floor_normal.z);
                r = obj->radius * obj->scale.x;
                if (d > r) {
                    hit = FALSE;
                } else {
                    f32 depth = r - d;

                    push.x = s_phys_test.floor_normal.x * depth;
                    push.y = s_phys_test.floor_normal.y * depth;
                    push.z = s_phys_test.floor_normal.z * depth;
                    hit = TRUE;
                }
                if (hit == TRUE) {
                    obj->pos.x = obj->pos.x + push.x;
                    obj->pos.y = obj->pos.y + push.y;
                    obj->pos.z = obj->pos.z + push.z;
                    /* (phys_obj_bounce inlined) */
                    phys_obj_bounce_code(obj, &s_phys_test.floor_normal, 0.05f * obj->restitution);
                    obj->flags |= PHYS_FLAG_HIT_STG;
                }
                break;
            }
        }
    }

    /* motion and matrix */
    for (i = 0, obj = objs; i < count; i++, obj++) {
        if (obj->flags & PHYS_FLAG_NOCALC) {
            continue;
        }
        if (!(obj->flags & PHYS_FLAG_STOP)) {
            mem_copy_fast(&obj->prev_pos, &obj->pos, sizeof(Vec));
            obj->speed = mathutil_sqrt(ppc_len2(obj->vel.x, obj->vel.y, obj->vel.z));
            if (fabs(obj->speed) < PHYS_FLT_EPSILON) {
                obj->flags |= PHYS_FLAG_STAY;
                phys_obj_set_vel(obj, NULL);
            } else {
                obj->flags &= ~PHYS_FLAG_STAY;
                obj->pos.x = obj->pos.x + obj->vel.x;
                obj->pos.y = obj->pos.y + obj->vel.y;
                obj->pos.z = obj->pos.z + obj->vel.z;
            }
            obj->rot.x = obj->rot.x + obj->omega.x;
            obj->rot.y = obj->rot.y + obj->omega.y;
            obj->rot.z = obj->rot.z + obj->omega.z;
        }
        mathutil_mtxA_from_translate(&obj->pos);
        mathutil_mtxA_rotate_z((s16)(s32)(PHYS_RAD_TO_S16 * obj->rot.z));
        mathutil_mtxA_rotate_y((s16)(s32)(PHYS_RAD_TO_S16 * obj->rot.y));
        mathutil_mtxA_rotate_x((s16)(s32)(PHYS_RAD_TO_S16 * obj->rot.x));
        mathutil_mtxA_scale(&obj->scale);
        mathutil_mtxA_to_mtx(obj->mtx);
    }
}

/* Physics test, "+(0|1)": up / down (port 0 or 1, with key repeat) select the parameter (restitution,
 * mass, static friction, kinetic friction, drag), left / right change it by 0.1 for all objects of the
 * group (A held: x10, B held: /10; the drag per second). */
/* @orig main_rel 0x000E733C */
void phys_test_edit_params(PhysObj* objs, s16 count) {
    f32 step = 0.0f;
    s16 i;

    if (count == 0) {
        return;
    }
    if ((g_pad_buttons[0].repeat & PAD_BUTTON_UP) || (g_pad_buttons[1].repeat & PAD_BUTTON_UP)) {
        s_phys_test.param--;
    }
    if ((g_pad_buttons[0].repeat & PAD_BUTTON_DOWN) || (g_pad_buttons[1].repeat & PAD_BUTTON_DOWN)) {
        s_phys_test.param++;
    }
    if ((g_pad_buttons[0].repeat & PAD_BUTTON_LEFT) || (g_pad_buttons[1].repeat & PAD_BUTTON_LEFT)) {
        step = -0.1f;
    }
    if ((g_pad_buttons[0].repeat & PAD_BUTTON_RIGHT) || (g_pad_buttons[1].repeat & PAD_BUTTON_RIGHT)) {
        step = 0.1f;
    }
    if ((g_pad_buttons[0].held & PAD_BUTTON_A) || (g_pad_buttons[1].held & PAD_BUTTON_A)) {
        step *= 10.0f;
    }
    if ((g_pad_buttons[0].held & PAD_BUTTON_B) || (g_pad_buttons[1].held & PAD_BUTTON_B)) {
        step /= 10.0f;
    }
    s_phys_test.param = (s_phys_test.param > 4) ? 0 : ((s_phys_test.param < 0) ? 4 : s_phys_test.param);
    for (i = 0; i < count; i++, objs++) {
        switch (s_phys_test.param) {
            case 0:
                objs->restitution += step;
                break;
            case 1:
                objs->mass += step;
                break;
            case 2:
                objs->friction_static += step;
                break;
            case 3:
                objs->friction_kinetic += step;
                break;
            case 4:
                objs->drag += step / 60.0f;
                break;
        }
    }
}

/* Physics test: the help text ("butsuri tesuto": L(0) reset and move the objects, Y(1) reset without
 * gravity, Y(0) reset the camera, +(0|1) edit the parameters, stick(1) floor angle, Z(1) reset the floor,
 * C(1) cannon direction, LR(1) launch speed, A(1) fire / B(1) reset) and the parameters of `obj` (the
 * selected one in green). */
/* @orig main_rel 0x000E7524 */
void phys_test_draw_help(PhysObj* obj) {
    static const char* const param_names[5] = {"e", "m", "u", "mu", "k"};
    s16 i;

    font_print_set_scale(0.5f, 0.5f);
    font_print_set_pos(10.0f, 10.0f);
    font_printf("[\x82\xD4\x82\xC2\x82\xE8\x82\xC4\x82\xB7\x82\xC6]\n");
    font_printf(
        "L(0)     : \x83I\x83u\x83W\x83"
        "F\x82\xE8\x82\xB9\x82\xC1\x82\xC6"
        "2\x82\xDE\x81[\x82\xD4\n");
    font_printf(
        "Y(1)     : \x83I\x83u\x83W\x83"
        "F\x82\xE8\x82\xB9\x82\xC1\x82\xC6(\x82\xCC\x81[\x82\xAE\x82\xE7\x82\xD1\x82\xC4\x82\xA1)\n");
    font_printf("Y(0)     : \x83J\x83\x81\x83\x89\x82\xE8\x82\xB9\x82\xC1\x82\xC6\n");
    font_printf("+(0|1)   : \x83p\x83\x89\x83\x81\x81[\x83^\x82\xA2\x82\xC0\x82\xE8\n");
    font_printf("STICK(1) : \x82\xE4\x82\xA9(Ang : %3d)\n", s_phys_test.floor_angle);
    font_printf("Z(1)     : \x82\xE4\x82\xA9\x82\xE8\x82\xB9\x82\xC1\x82\xC6\n");
    font_printf("C(1)     : \x82\xD9\x82\xA4\x82\xBE\x82\xA2\x82\xD9\x82\xA4\x82\xB1\x82\xA4\n");
    font_printf("LR(1)    : \x82\xCD\x82\xC1\x82\xB5\x82\xE1\x82\xBB\x82\xAD\x82\xC7(%2.2fKm/H)\n",
               216.0 * s_phys_test.launch_speed);
    font_printf("A(1)     : \x82\xCD\x82\xC1\x82\xB5\x82\xE1-!(B(1)\x82\xE8\x82\xB9\x82\xC1\x82\xC6)\n");
    font_print_set_pos(450.0f, 5.0f);
    font_printf("[%s\x83p\x83\x89\x83\x81\x81[\x83^]\n", s_phys_kind_names[obj->kind]);
    for (i = 0; i < 5; i++) {
        if (i == s_phys_test.param) {
            font_print_set_color((GXColor){0x00, 0xFF, 0x00, 0x00});
        }
        font_printf("%3s: ", param_names[i]);
        switch (i) {
            case 0:
                font_printf("%5.3f\n", obj->restitution);
                break;
            case 1:
                font_printf("%5.3f\n", obj->mass);
                break;
            case 2:
                font_printf("%5.3f\n", obj->friction_static);
                break;
            case 3:
                font_printf("%5.3f\n", obj->friction_kinetic);
                break;
            case 4:
                font_printf("%5.3f\n", 60.0f * obj->drag);
                break;
            default:
                font_printf("\n");
                break;
        }
        font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
    }
}

/* Physics test: sets up `s_phys_test.count` objects (5; port 1 C stick up 100, down 1, left / right 25) of
 * the kind chosen with the port 0 C stick (up PYLON, right FLAG0, left ROCK, down COIN, default ROCK; with
 * Y held SROCK, C up ETANK), in rows, without gravity and not following the course. */
/* @orig main_rel 0x000E7764 */
void phys_test_init(void) {
    s16 kind = PHYS_KIND_ROCK;
    s16 count;
    PhysObj* obj;
    s16 i;

    if (g_pad_buttons[0].stick & PAD_SUBSTICK_UP) {
        kind = PHYS_KIND_PYLON;
    }
    if (g_pad_buttons[0].stick & PAD_SUBSTICK_RIGHT) {
        kind = PHYS_KIND_FLAG0;
    }
    if (g_pad_buttons[0].stick & PAD_SUBSTICK_LEFT) {
        kind = PHYS_KIND_ROCK;
    }
    if (g_pad_buttons[0].stick & PAD_SUBSTICK_DOWN) {
        kind = PHYS_KIND_COIN;
    }
    if (g_pad_buttons[0].held & PAD_BUTTON_Y) {
        kind = PHYS_KIND_SROCK;
        if (g_pad_buttons[0].stick & PAD_SUBSTICK_UP) {
            kind = PHYS_KIND_ETANK;
        }
        if (g_pad_buttons[0].stick & PAD_SUBSTICK_LEFT) {
            kind = PHYS_KIND_SROCK;
        }
    }
    s_phys_test.count = 5;
    if (g_pad_buttons[1].stick & PAD_SUBSTICK_UP) {
        s_phys_test.count = 100;
    }
    if (g_pad_buttons[1].stick & PAD_SUBSTICK_DOWN) {
        s_phys_test.count = 1;
    }
    if ((g_pad_buttons[1].stick & PAD_SUBSTICK_LEFT) || (g_pad_buttons[1].stick & PAD_SUBSTICK_RIGHT)) {
        s_phys_test.count = 25;
    }
    s_phys_test.floor_angle = 0;
    /* Only the chosen kind's group gets the count; the other groups keep theirs. */
    switch (kind) {
        case PHYS_KIND_PYLON:
            s_phys_groups[PHYS_KIND_PYLON].count = s_phys_test.count;
            break;
        case PHYS_KIND_FLAG0:
            s_phys_groups[PHYS_KIND_FLAG0].count = s_phys_test.count;
            break;
        case PHYS_KIND_ROCK:
            s_phys_groups[PHYS_KIND_ROCK].count = s_phys_test.count;
            break;
        case PHYS_KIND_SROCK:
            s_phys_groups[PHYS_KIND_SROCK].count = s_phys_test.count;
            break;
        case PHYS_KIND_COIN:
            s_phys_groups[PHYS_KIND_COIN].count = s_phys_test.count;
            break;
        case PHYS_KIND_ETANK:
            s_phys_groups[PHYS_KIND_ETANK].count = s_phys_test.count;
            break;
    }
    phys_alloc_objects();
    /* (phys_get_count / phys_get_obj inlined in the three loops) */
    /* Every object: reset with every field letter but e, m, u and k, then set up by its kind. */
    for (kind = 0; kind < PHYS_KIND_NUM; kind++) {
        count = phys_get_count(kind);
        obj = phys_get_obj(kind, 0);
        for (i = 0; i < count; i++, obj++) {
            phys_obj_reset(obj, "FavpwrsnftT");
        }
    }
    for (kind = 0; kind < PHYS_KIND_NUM; kind++) {
        count = phys_get_count(kind);
        obj = phys_get_obj(kind, 0);
        for (i = 0; i < count; i++, obj++) {
            phys_obj_setup(kind, i, obj);
        }
    }
    /* Test flags: no gravity; objects collide with each other (not cylinders); no track normal
     * (UPD_LOAD_NRM) and no scene object (OBEY_BG_OP); then the rows (phys_test_place). */
    for (kind = 0; kind < PHYS_KIND_NUM; kind++) {
        count = phys_get_count(kind);
        obj = phys_get_obj(kind, 0);
        for (i = 0; i < count; i++, obj++) {
            obj->flags |= PHYS_FLAG_NOGRAVITY;
            obj->flags &= ~PHYS_FLAG_NOCOLI_PHYS;
            if (obj->shape == PHYS_SHAPE_CYLINDER) {
                obj->flags |= PHYS_FLAG_NOCOLI_PHYS;
            }
            obj->flags &= ~PHYS_FLAG_UPD_LOAD_NRM;
            obj->flags &= ~PHYS_FLAG_OBEY_BG_OP;
            phys_test_place(obj);
        }
    }
}

/* Physics test: frees the shadow texture and the objects (the same as phys_free). */
/* @orig main_rel 0x000E7E00 */
void phys_test_free(void) {
    if (s_phys_shadow.flags & PHYS_SHADOW_ACTIVE) {
        car_view_free_tex(&s_phys_shadow.view);
        s_phys_shadow.flags &= ~PHYS_SHADOW_ACTIVE;
    }
    if (s_phys_groups[PHYS_KIND_PYLON].objs != NULL) {
        alloc_free(g_main_heap, s_phys_groups[PHYS_KIND_PYLON].objs, "phys.c", 2647);
        s_phys_groups[PHYS_KIND_PYLON].objs = NULL;
        s_phys_groups[PHYS_KIND_PYLON].count = 0;
    }
    if (s_phys_groups[PHYS_KIND_FLAG0].objs != NULL) {
        alloc_free(g_main_heap, s_phys_groups[PHYS_KIND_FLAG0].objs, "phys.c", 2648);
        s_phys_groups[PHYS_KIND_FLAG0].objs = NULL;
        s_phys_groups[PHYS_KIND_FLAG0].count = 0;
    }
    if (s_phys_groups[PHYS_KIND_ROCK].objs != NULL) {
        alloc_free(g_main_heap, s_phys_groups[PHYS_KIND_ROCK].objs, "phys.c", 2649);
        s_phys_groups[PHYS_KIND_ROCK].objs = NULL;
        s_phys_groups[PHYS_KIND_ROCK].count = 0;
    }
    if (s_phys_groups[PHYS_KIND_SROCK].objs != NULL) {
        alloc_free(g_main_heap, s_phys_groups[PHYS_KIND_SROCK].objs, "phys.c", 2650);
        s_phys_groups[PHYS_KIND_SROCK].objs = NULL;
        s_phys_groups[PHYS_KIND_SROCK].count = 0;
    }
    if (s_phys_groups[PHYS_KIND_COIN].objs != NULL) {
        alloc_free(g_main_heap, s_phys_groups[PHYS_KIND_COIN].objs, "phys.c", 2651);
        s_phys_groups[PHYS_KIND_COIN].objs = NULL;
        s_phys_groups[PHYS_KIND_COIN].count = 0;
    }
    if (s_phys_groups[PHYS_KIND_ETANK].objs != NULL) {
        alloc_free(g_main_heap, s_phys_groups[PHYS_KIND_ETANK].objs, "phys.c", 2652);
        s_phys_groups[PHYS_KIND_ETANK].objs = NULL;
        s_phys_groups[PHYS_KIND_ETANK].count = 0;
    }
}

/* Physics test: draws the floor grid, the cannon (a line to the launch point: red while waiting, cyan
 * after the shot), the objects (like phys_draw) and the help with the parameters of the last group that
 * has objects. */
/* @orig main_rel 0x000E7F88 */
void phys_test_draw(void) {
    GXColor fired_color = {0x00, 0xFF, 0xFF, 0x00};
    GXColor ready_color = {0xFF, 0x00, 0x00, 0x00};
    Vec origin = {0.0f, 0.0f, 0.0f};
    PhysObj* help_obj = NULL;
    s16 kind;

    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_translate(&s_phys_test_floor_pos);
    mathutil_mtxA_rotate_z((s16)(s32)(PHYS_DEG_TO_S16 * (f32)s_phys_test.floor_angle));
    gxutil_load_mtxa();
    phys_test_draw_grid(100, 100, 1000.0f, 1000.0f);
    mathutil_mtxA_from_mtxB();
    avline_draw_line(&origin, &s_phys_test.launch_pos, (s_phys_test.mode == 2) ? fired_color : ready_color);
    bg_setup_view();
    /* (phys_get_count / phys_get_obj inlined) */
    for (kind = 0; kind < PHYS_KIND_NUM; kind++) {
        s16 count = phys_get_count(kind);
        PhysObj* obj = phys_get_obj(kind, 0);
        s16 i;

        if (obj != NULL && obj->kind == PHYS_KIND_COIN && !(obj->flags & PHYS_FLAG_POST_BG)) {
            avdisp_set_model_material(g_coli_course->objects[obj->object].tmpl->lods->model);
            avdisp_load_env_map_mtx();
        }
        for (i = 0; i < count; i++, obj++) {
            if (!(obj->flags & PHYS_FLAG_POST_BG)) {
                phys_obj_draw(obj);
            }
        }
    }
    bg_restore_order_nodes();
    if (s_phys_groups[PHYS_KIND_PYLON].count != 0) {
        help_obj = s_phys_groups[PHYS_KIND_PYLON].objs;
    }
    if (s_phys_groups[PHYS_KIND_FLAG0].count != 0) {
        help_obj = s_phys_groups[PHYS_KIND_FLAG0].objs;
    }
    if (s_phys_groups[PHYS_KIND_ROCK].count != 0) {
        help_obj = s_phys_groups[PHYS_KIND_ROCK].objs;
    }
    if (s_phys_groups[PHYS_KIND_SROCK].count != 0) {
        help_obj = s_phys_groups[PHYS_KIND_SROCK].objs;
    }
    if (s_phys_groups[PHYS_KIND_COIN].count != 0) {
        help_obj = s_phys_groups[PHYS_KIND_COIN].objs;
    }
    if (s_phys_groups[PHYS_KIND_ETANK].count != 0) {
        help_obj = s_phys_groups[PHYS_KIND_ETANK].objs;
    }
    /* port: the original passes an uninitialised pointer when no group has objects */
    if (help_obj != NULL) {
        phys_test_draw_help(help_obj);
    }
}

/* Physics test: one frame. The port 1 stick turns the floor (degrees, Z resets it), up / down select and
 * left / right edit the parameters, the C stick aims the cannon, A fires and B reloads it, R / L change
 * the launch speed; then the groups are updated. */
/* @orig main_rel 0x000E828C */
void phys_test_update(void) {
    Vec up = {0.0f, 1.0f, 0.0f};
    Vec barrel = {50.0f, 0.0f, 0.0f};
    Mtx floor_mtx;
    s16 kind;

    s_phys_test.floor_angle = (s16)(s32)((f32)s_phys_test.floor_angle + 5.0f * g_pad_analog_f[1].stick_x);
    s_phys_test.floor_angle = (s16)((s_phys_test.floor_angle + 360) % 360);
    mathutil_mtxA_from_translate(&s_phys_test_floor_pos);
    mathutil_mtxA_rotate_z((s16)(s32)(PHYS_DEG_TO_S16 * (f32)s_phys_test.floor_angle));
    mathutil_mtxA_to_mtx(floor_mtx);
    mathutil_mtxA_from_mtx(floor_mtx);
    mathutil_mtxA_tf_vec(&up, &s_phys_test.floor_normal);
    if (g_pad_buttons[1].held & PAD_TRIGGER_Z) {
        s_phys_test.floor_angle = 0;
    }
    /* (phys_get_obj / phys_get_count inlined) */
    for (kind = 0; kind < PHYS_KIND_NUM; kind++) {
        phys_test_edit_params(phys_get_obj(kind, 0), phys_get_count(kind));
    }
    if (g_pad_buttons[1].stick & PAD_SUBSTICK_UP) {
        s_phys_test.cannon_rot_z += 0xB6;
    }
    if (g_pad_buttons[1].stick & PAD_SUBSTICK_DOWN) {
        s_phys_test.cannon_rot_z -= 0xB6;
    }
    s_phys_test.cannon_rot_z = (s16)(s_phys_test.cannon_rot_z % 0x10000);
    if (g_pad_buttons[1].stick & PAD_SUBSTICK_RIGHT) {
        s_phys_test.cannon_rot_y -= 0xB6;
    }
    if (g_pad_buttons[1].stick & PAD_SUBSTICK_LEFT) {
        s_phys_test.cannon_rot_y += 0xB6;
    }
    s_phys_test.cannon_rot_y = (s16)(s_phys_test.cannon_rot_y % 0x10000);
    mathutil_mtxA_from_identity();
    mathutil_mtxA_rotate_y(s_phys_test.cannon_rot_y);
    mathutil_mtxA_rotate_z(s_phys_test.cannon_rot_z);
    mathutil_mtxA_tf_point(&barrel, &s_phys_test.launch_pos);
    if (g_pad_buttons[1].pressed & PAD_BUTTON_A) {
        s_phys_test.mode = 1;
    }
    if (g_pad_buttons[1].pressed & PAD_BUTTON_B) {
        s_phys_test.mode = 0;
    }
    if (g_pad_buttons[1].stick & PAD_TRIGGER_R_ANALOG) {
        s_phys_test.launch_speed += 0.1f;
    }
    if (g_pad_buttons[1].stick & PAD_TRIGGER_L_ANALOG) {
        s_phys_test.launch_speed -= 0.1f;
    }
    /* (phys_get_obj / phys_get_count inlined) */
    for (kind = 0; kind < PHYS_KIND_NUM; kind++) {
        phys_test_update_objects(phys_get_obj(kind, 0), phys_get_count(kind));
    }
}

/* The model of a GMA whose name contains `name` (the first one whose name also ends there wins over
 * one that does not); NULL if none or no GMA. */
/* @orig main_rel 0x000E86FC */
GmaModel* phys_gma_find_model(Gma* gma, const char* name) {
    GmaModelEntry* entry;
    GmaModel* found;
    s32 best;
    s32 n;

    if (gma == NULL) {
        return NULL;
    }
    entry = gma->models;
    best = 0;
    found = NULL;
    for (n = (s32)gma->model_count; n > 0; n--, entry++) {
        if (strstr(entry->name, name) != NULL) {
            s32 len = (s32)strlen(name);

            if (entry->name[len] == '\0') {
                len++;
            }
            if (len > best) {
                found = entry->model;
                best = len;
            }
        }
    }
    return found;
}

/* Sets up the shadow texture of the rocks (width x height; car.c's texture copy). */
/* @orig main_rel 0x000E87A4 */
void phys_shadow_init(f32 width, f32 height) {
    car_view_init(&s_phys_shadow.view, (u16)(s32)width, (u16)(s32)height);
    car_view_alloc_tex(&s_phys_shadow.view);
}

/* The material callback of the course objects drawn with the rocks' shadow (bg_san.c, Sand Ocean, sets it
 * as BackgroundWork.draw_state[0]): one more TEV stage that decals the shadow texture, projected by
 * each light matrix of s_phys_shadow, onto the mesh. */
/* @orig main_rel 0x000E87FC */
void phys_shadow_mat_callback(AvdispMatCallbackArgs* args) {
    Mtx m;
    s16 i;

    gxutil_set_tev_order(args->tev.tev_stage, args->tev.tex_coord, args->tev.tex_map, GX_COLOR0A0);
    gxutil_set_tev_op(args->tev.tev_stage, GX_DECAL);
    gxutil_set_tex_coord_gen(args->tev.tex_coord, GX_TG_MTX3x4, GX_TG_POS, args->tev.tex_mtx, GX_FALSE, GX_PTIDENTITY);
    gxutil_load_tex_obj(&s_phys_shadow.tex_obj, args->tev.tex_map);
    for (i = 0; i < s_phys_shadow.light_count; i++) {
        C_MTXLightFrustum(m, s_phys_shadow.frustum_t, s_phys_shadow.frustum_b, s_phys_shadow.frustum_l,
                          s_phys_shadow.frustum_r, s_phys_shadow.frustum_n, s_phys_shadow.scale_s,
                          s_phys_shadow.scale_t, s_phys_shadow.trans_s, s_phys_shadow.trans_t);
        mathutil_mtx_mult(m, s_phys_shadow.light_mtx[i], m);
        GXLoadTexMtxImm(m, args->tev.tex_mtx, GX_MTX3x4);
    }
    args->tev.tev_stage++;
    args->tev.tex_map++;
    args->tev.tex_mtx++;
    args->tev.tex_coord++;
}

/* The course scene object whose (first level of detail) model name starts with `name`; NULL if there is
 * none. Inlined in the original (phys_shadow_draw). */
static inline ColiObject* phys_find_scene_object_ptr(const char* name) {
    s16 i;

    for (i = 0; i < g_coli_course->object_count; i++) {
        if (str_equal_n(g_coli_course->objects[i].tmpl->lods->name, name, (u32)strlen(name))) {
            return &g_coli_course->objects[i];
        }
    }
    return NULL;
}

/* phys_shadow_draw: draws the course model `name` (its last level of detail) when its bounding sphere is in
 * view. Inlined in the original. */
static inline void phys_shadow_draw_scene_model(const char* name) {
    ColiObject* scene_obj = phys_find_scene_object_ptr(name);
    GmaModel* model;

    /* port: the original reads through NULL when the course has no such object */
    if (scene_obj == NULL) {
        return;
    }
    model = scene_obj->tmpl->lods[scene_obj->tmpl->lod_count - 1].model;
    if (view_frustum_test_sphere(&model->center, model->radius) != 0) {
        objput_draw_model(model);
    }
}

/* phys_shadow_draw: TRUE if the shadows of two objects overlap - seen from above (y ignored), circles of
 * radius times x scale. Inlined in the original. */
static inline BOOL phys_shadow_overlaps(const PhysObj* a, const PhysObj* b) {
    Vec d;
    f32 r;

    d.x = a->pos.x - b->pos.x;
    d.y = a->pos.y - b->pos.y;
    d.z = a->pos.z - b->pos.z;
    d.y = 0.0f;
    r = a->radius * a->scale.x + b->radius * b->scale.x;
    if (r * r >= ppc_len2(d.x, d.y, d.z)) {
        return TRUE;
    }
    return FALSE;
}

/* The drawing of the shadow view (car.c renders it into the shadow texture): first the big rocks of the
 * course near the machine of the player (BIGROCK02..34 within -2..+3 track sectors) and the road pieces
 * C38_ROAD01..05 as occluders, with the model colour multiplier black (the texture of BIGROCK01 on texture
 * maps 0 and 1); then for every USE_SHADOW object in view or within 1 track sector a shadow volume: a
 * cylinder of radius r * scale.x and height 2 * r * scale.x at the object, turned from the light direction
 * (0, 0, 1) to the up axis of the machine (Car.ground_up, when the camera is within 2 + its radius,
 * horizontally) or to (0, 1, 0), its back faces and then its front faces drawn with the logic op INV (what
 * lies inside the volume ends up inverted). The objects 4, 15, 22, 63, 69, 103, 104 and 115 cast no shadow
 * while it overlaps the one of a particular rock. The cylinder has 16 edges within 1 sector, 6 within 3,
 * else 5. Returns 0. */
/* @orig main_rel 0x000E8938 */
s32 phys_shadow_draw(void* arg) {
    Vec origin = {0.0f, 0.0f, 0.0f};
    Mtx m;
    char name[32];
    Car* car;
    PhysObj* rocks;
    s16 i;
    s16 kind;

    (void)arg;
    car = car_get(g_race_setup.main_port);
    /* port: the original reads through NULL when the course has no BIGROCK01 (the shadow texture is only
     * set up on the course that has it) */
    {
        ColiObject* scene_obj = phys_find_scene_object_ptr("BIGROCK01");

        if (scene_obj != NULL) {
            GmaModel* model = scene_obj->tmpl->lods[0].model;

            gxutil_load_tex_obj(model->tex_objs, GX_TEXMAP0);
            gxutil_load_tex_obj(model->tex_objs, GX_TEXMAP1);
        }
    }
    mathutil_mtxA_from_translate(&origin);
    mathutil_mtxA_to_mtx(m);
    mathutil_mtxA_from_mtxB_mult_mtx(m);
    gxutil_load_mtxa();
    objput_set_color_mul(0.0f, 0.0f, 0.0f, 0.0f);
    for (i = 2; i <= 34; i++) {
        s32 node = *car->course->track_node;

        if (node + 3 >= i && node - 2 <= i) {
            sprintf(name, "BIGROCK%02d", i);
            if (i == 11) {
                sprintf(name, "BIGROCK011");
            }
            phys_shadow_draw_scene_model(name);
        }
    }
    for (i = 1; i <= 5; i++) {
        sprintf(name, "C38_ROAD%02d", i);
        phys_shadow_draw_scene_model(name);
    }
    objput_set_color_mul(1.0f, 1.0f, 1.0f, 1.0f);
    gxutil_set_z_mode(GX_TRUE, GX_LESS, GX_FALSE);
    for (kind = 0; kind < PHYS_KIND_NUM; kind++) {
        /* (phys_get_obj / phys_get_count inlined) */
        for (i = 0; i < phys_get_count(kind); i++) {
            PhysObj* obj = phys_get_obj(kind, i);
            Vec light_dir = {0.0f, 0.0f, 1.0f};
            BOOL visible = FALSE;
            BOOL near = FALSE;
            BOOL mid = FALSE;
            Vec d;
            Vec offset;
            Quaternion q;
            S16Vec rot;
            f32 max_scale;
            f32 size;
            f32 height;
            f32 shift;
            s16 dist;
            u8 edges;

            mathutil_mtxA_from_mtxB_mult_mtx(obj->mtx);
            /* MAX(MAX(x, y), z), the inner one evaluated twice */
            max_scale = ((obj->scale.x > obj->scale.y) ? obj->scale.x : obj->scale.y) > obj->scale.z
                            ? ((obj->scale.x > obj->scale.y) ? obj->scale.x : obj->scale.y)
                            : obj->scale.z;
            /* port: the original reads the bounding sphere through obj->model even when it is NULL (objects
             * without a model); natively those count as not in view */
            if (obj->model != NULL &&
                view_frustum_test_sphere_scaled(&obj->model->center, obj->model->radius, max_scale) != 0) {
                visible = TRUE;
            }
            dist = (s16)abs(obj->sect[0] - *car->course->track_node);
            if (dist < 2) {
                near = TRUE;
            } else if (dist < 4) {
                mid = TRUE;
            } else {
                continue;
            }
            if (!(obj->flags & PHYS_FLAG_USE_SHADOW)) {
                continue;
            }
            if (visible != TRUE && near != TRUE) {
                continue;
            }
            edges = 5;
            if (near == TRUE) {
                edges = 16;
            } else if (mid == TRUE) {
                edges = 6;
            }
            size = obj->scale.x * obj->radius;
            height = 2.0f * size;
            camera_get_eye((u8)car->camera_index, &d);
            d.x = obj->pos.x - d.x;
            d.y = obj->pos.y - d.y;
            d.z = obj->pos.z - d.z;
            d.y = 0.0f;
            mathutil_mtxA_rotate_x(0x4000);
            if ((2.0f + size) * (2.0f + size) >= ppc_len2(d.x, d.y, d.z)) {
                Camera* camera = camera_get_game_cameras();

                if (camera->zoom == 0) {
                    continue;
                }
                mem_copy_fast(&offset, &car->ground_up, sizeof(Vec));
                mathutil_quat_from_dirs(&q, &light_dir, &offset);
                mathutil_mtxA_from_quat(&q);
                mathutil_mtxA_to_euler_zyx_v(&rot);
                shift = -3.0f * size;
                offset.x = offset.x * shift;
                offset.y = offset.y * shift;
                offset.z = offset.z * shift;
            } else {
                offset.x = 0.0f;
                offset.y = 1.0f;
                offset.z = 0.0f;
                mathutil_quat_from_dirs(&q, &light_dir, &offset);
                mathutil_mtxA_from_quat(&q);
                mathutil_mtxA_to_euler_zyx_v(&rot);
                shift = -2.0f * size;
                offset.x = offset.x * shift;
                offset.y = offset.y * shift;
                offset.z = offset.z * shift;
            }
            mathutil_mtxA_from_translate(&obj->pos);
            mathutil_mtxA_translate(&offset);
            mathutil_mtxA_rotate_z(rot.z);
            mathutil_mtxA_rotate_y(rot.y);
            mathutil_mtxA_rotate_x(rot.x);
            mathutil_mtxA_scale_xyz(size, size, height);
            mathutil_mtxA_to_mtx(m);
            mathutil_mtxA_from_mtxB_mult_mtx(m);
            gxutil_load_mtxa();
            /* (objects whose shadow is dropped while it overlaps the one of a particular rock; 63 and 69 test
             * the same rock) */
            rocks = s_phys_groups[PHYS_KIND_ROCK].objs;
            if (obj->index == 4 && phys_shadow_overlaps(obj, &rocks[3])) {
                continue;
            }
            rocks = s_phys_groups[PHYS_KIND_ROCK].objs;
            if (obj->index == 15 && phys_shadow_overlaps(obj, &rocks[16])) {
                continue;
            }
            rocks = s_phys_groups[PHYS_KIND_ROCK].objs;
            if (obj->index == 22 && phys_shadow_overlaps(obj, &rocks[23])) {
                continue;
            }
            rocks = s_phys_groups[PHYS_KIND_ROCK].objs;
            if (obj->index == 63 && phys_shadow_overlaps(obj, &rocks[72])) {
                continue;
            }
            rocks = s_phys_groups[PHYS_KIND_ROCK].objs;
            if (obj->index == 69 && phys_shadow_overlaps(obj, &rocks[72])) {
                continue;
            }
            rocks = s_phys_groups[PHYS_KIND_ROCK].objs;
            if (obj->index == 103 && phys_shadow_overlaps(obj, &rocks[117])) {
                continue;
            }
            rocks = s_phys_groups[PHYS_KIND_ROCK].objs;
            if (obj->index == 104 && phys_shadow_overlaps(obj, &rocks[118])) {
                continue;
            }
            rocks = s_phys_groups[PHYS_KIND_ROCK].objs;
            if (obj->index == 115 && phys_shadow_overlaps(obj, &rocks[116])) {
                continue;
            }
            gxutil_set_z_mode(GX_TRUE, GX_LESS, GX_FALSE);
            gxutil_set_blend_mode(GX_BM_LOGIC, GX_BL_ONE, GX_BL_ZERO, GX_LO_INV);
            gxutil_set_cull_mode(GX_CULL_FRONT);
            GXDrawCylinder(edges);
            gxutil_set_blend_mode(GX_BM_LOGIC, GX_BL_ONE, GX_BL_ZERO, GX_LO_INV);
            gxutil_set_cull_mode(GX_CULL_BACK);
            GXDrawCylinder(edges);
        }
    }
    gxutil_set_cull_mode(GX_CULL_BACK);
    gxutil_set_blend_mode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_INV);
    gxutil_set_z_mode(GX_TRUE, GX_LESS, GX_TRUE);
    return 0;
}

/* The game event "PhysShadowPreRend" (registered by game.c): while the shadow texture is active, renders
 * its view with the projection of the first camera (a fovy outside 1..179 degrees: 55 degrees with the
 * aspect of the screen), near 0.1, far 90000, drawn by phys_shadow_draw. */
/* @orig main_rel 0x000E95B4 */
void phys_shadow_pre_render(void) {
    Camera* camera;

    if (!(s_phys_shadow.flags & PHYS_SHADOW_ACTIVE)) {
        return;
    }
    camera = camera_get_game_cameras();
    s_phys_shadow.view.fovy = camera->fovy;
    camera = camera_get_game_cameras();
    s_phys_shadow.view.aspect = camera->aspect;
    if (s_phys_shadow.view.fovy < 1.0f || s_phys_shadow.view.fovy > 179.0f) {
        s_phys_shadow.view.fovy = 55.0f;
        s_phys_shadow.view.aspect = prog_get_aspect();
    }
    s_phys_shadow.view.near_z = 0.1f;
    s_phys_shadow.view.far_z = 90000.0f;
    GXPortPassBegin(GX_PORT_PASS_ROCK_SHADOW); /* port: the shadow quality option's pass (gx.h; nothing at normal) */
    car_view_render(&s_phys_shadow.view, phys_shadow_draw, NULL);
    GXPortPassEnd(); /* port */
}
