/* spline.c - funcdb unit "spline" of main.rel (see spline.h): the cubic spline table and quaternion
 * helpers, the ember particles of background types 11 and 12, controller rumble requests, light
 * descriptor lists, the game progress and the shop items. */
/* Subsystem document: docs/game/collision.md */
/* clang-format off */
#include "game.h"
#include "main/spline.h"
#include "dol/avload.h"
#include "dol/avsystem.h"
#include "dol/gxutil.h"
#include "dol/main.h"
#include "dol/mathutil.h"
#include "dol/msl_math.h"
#include "dol/osalloc.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/_prolog.h"
#include "main/background.h"
#include "main/game_c.h"
#include "main/light.h"
#include "main/memcard.h"
#include "dol/lcmem.h"
#include "dol/avdisp_mat.h"
#include "main/camera.h"
#include "main/ghost.h"
/* clang-format on */

/* ------------------------------------------------------------------------------------------------
 * Data
 * --------------------------------------------------------------------------------------------- */

/* g_story_chapter_mask (g_story_chapter_mask): see spline.h. */
u16 g_story_chapter_mask = 0xFFFF;

/* s_rumble_port_mask (s_rumble_port_mask): bit n set: controller port n may rumble. */
static u8 s_rumble_port_mask = 0x0F;

/* Bit 0 of s_rumble_flags (s_rumble_flags): rumble requests are accepted (rumble_init sets it,
 * rumble_disable clears it). */
#define RUMBLE_FLAG_ENABLED 0x01
static u8 s_rumble_flags;

/* One rumble slot per controller port. */
typedef struct RumbleSlot {
    /* 0x0 */ u8 kind; /* RUMBLE_* */
    /* 0x1 */ u8 pad_1;
    /* 0x2 */ u16 time; /* frames left */
} RumbleSlot;           /* size = 0x4 */

/* s_rumble_request (s_rumble_request): the requests of the current frame, taken over by
 * rumble_event. */
static RumbleSlot s_rumble_request[PAD_MAX_CONTROLLERS];
/* s_rumble_state (s_rumble_state): the rumble running on each port. */
static RumbleSlot s_rumble_state[PAD_MAX_CONTROLLERS];

/* Per-viewport replacements of the light colours of light_load_list (s_light_override), indexed by
 * the viewport's player (camera.c main_rel 0x5910). Nothing in the program sets them (debug). */
typedef struct LightOverride {
    /* 0x00 */ s32 amb_enable[4]; /* use amb_color[i] as the ambient colour */
    /* 0x10 */ GXColor amb_color[4];
    /* 0x20 */ s32 color_enable[4]; /* use color[i] as the colour of every light */
    /* 0x30 */ GXColor color[4];
    /* 0x40 */ u8 unused_40[0x10]; /* not used by the game */
} LightOverride; /* size = 0x50 */
static LightOverride s_light_override;

/* s_progress_unk_7F0A0 (0x20 bytes): progress_reset clears the first two words; nothing else uses it. */
static u32 s_progress_unk_7F0A0[8];

/* g_game_progress (g_game_progress) */
GameProgress g_game_progress;

/* s_progress_extra (s_progress_extra): &g_game_progress.extra, set by progress_reset and
 * progress_load_from_save. */
static GameProgressExtra* s_progress_extra;

_Static_assert(sizeof(GameProgress) == 0x5360, "GameProgress must keep the size of its save data");
_Static_assert(sizeof(((MemcardSaveData*)0)->progress) == sizeof(GameProgress), "save copy size");
_Static_assert(sizeof(ProgressRecord) == 0x180, "ProgressRecord layout");
_Static_assert(offsetof(GameProgressExtra, interview_flags) == 0x0A, "GameProgressExtra layout");
_Static_assert(offsetof(GameProgressExtra, captions) == 0x85, "GameProgressExtra layout");

/* ------------------------------------------------------------------------------------------------
 * Helpers
 * --------------------------------------------------------------------------------------------- */

/* The game's random number generator (g_rand_seed, inlined in the original) as a float 0 .. 1. */
static inline f32 ember_randf(void) {
    g_rand_seed = g_rand_seed * 0x676A4B6Bu + 0x33CBu;
    return (f32)(s32)((g_rand_seed >> 16) & 0x7FFF) / 32767.0f;
}

/* The current view matrix: main.rel's locked-cache work area (g_lc_work) starts with it (set by the
 * camera code). */
static inline MtxPtr ember_view_mtx(void) { return *(Mtx*)g_lc_work; }

/* ------------------------------------------------------------------------------------------------
 * Spline table and quaternion helpers
 * --------------------------------------------------------------------------------------------- */

/* spline_eval: the value at t of the natural cubic spline through the n points (x[i], y[i]) whose
 * table z was made by spline_make_table. A binary search finds the first x[i] >= t; the segment is
 * the one before it (the first segment for t <= x[0], the last one for t > x[n-1]: extrapolated).
 * With dx = t - x[i], h = x[i+1] - x[i]:
 * y[i] + dx * (dx * (3 z[i] + dx * (z[i+1] - z[i]) / h) + (y[i+1] - y[i]) / h - h * (2 z[i] + z[i+1])). */
/* @orig main_rel 0x000F4E3C */
f32 spline_eval(u32 n, const f32* x, const f32* y, const f32* z, f32 t) {
    s32 lo = 0;
    s32 hi = (s32)(n - 1);
    s32 mid;
    f32 dx;
    f32 h;

    while (lo < hi) {
        mid = (lo + hi) / 2;
        if (x[mid] < t) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if (lo > 0) {
        lo--;
    }
    dx = t - x[lo];
    h = x[lo + 1] - x[lo];
    return y[lo] + dx * (dx * (3.0f * z[lo] + dx * (z[lo + 1] - z[lo]) / h) +
                         ((y[lo + 1] - y[lo]) / h - h * (2.0f * z[lo] + z[lo + 1])));
}

/* Natural cubic spline through the n points (x[i], y[i]) (x ascending): z[i] = the second
 * derivatives / 6 used by the evaluation (z[0] = z[n-1] = 0), by solving the tridiagonal system. */
/* @orig main_rel 0x000F4F08 */
void spline_make_table(u32 n, const f32* x, const f32* y, f32* z) {
    f32* h = alloc_calloc(g_main_heap, n * sizeof(f32), "spline.c", 55);
    f32* d = alloc_calloc(g_main_heap, n * sizeof(f32), "spline.c", 56);
    f32 t;
    s32 i;

    z[n - 1] = 0.0f;
    z[0] = 0.0f;
    for (i = 0; (u32)i < n - 1; i++) {
        h[i] = x[i + 1] - x[i];
        d[i + 1] = (y[i + 1] - y[i]) / h[i];
    }
    z[1] = d[2] - d[1] - h[0] * z[0];
    d[1] = 2.0f * (x[2] - x[0]);
    for (i = 1; (u32)i < n - 2; i++) {
        t = h[i] / d[i];
        z[i + 1] = d[i + 2] - d[i + 1] - t * z[i];
        d[i + 1] = 2.0f * (x[i + 2] - x[i]) - t * h[i];
    }
    z[n - 2] -= h[n - 2] * z[n - 1];
    for (i = (s32)(n - 2); i > 0; i--) {
        z[i] = (z[i] - h[i] * z[i + 1]) / d[i];
    }
    alloc_free(g_main_heap, h, "spline.c", 76);
    alloc_free(g_main_heap, d, "spline.c", 77);
}

/* spline_quat_squad: the rotation at t of the key frames rots[] at the ascending times[] (n keys):
 * squad (spherical quadrangle) interpolation inside the segment of t, a plain slerp in the first and
 * the last two segments. t past the last key (or before the first) gives the end of the last
 * segment. */
/* @orig main_rel 0x000F5458 */
void spline_quat_squad(Quaternion* out, u32 n, const f32* times, const Quaternion* rots, f32 t) {
    Quaternion slerp_s;
    Quaternion slerp_q;
    Quaternion s_next;    /* squad control point at rots[i + 1] */
    Quaternion s_cur;     /* squad control point at rots[i] */
    const Quaternion* q0; /* rots[i] */
    const Quaternion* q1; /* rots[i + 1] */
    u32 i;
    f32 f;

    for (i = 0; i < n; i++) {
        if (times[i] > t) {
            i--;
            break;
        }
    }
    /* port: the original computes f before this test, reading times[] out of bounds (i = n or
     * i = (u32)-1) for a value that is then replaced; it is only computed when used here */
    if (i >= n - 1) {
        i = n - 2;
        f = 1.0f;
    } else {
        f = (t - times[i]) / (times[i + 1] - times[i]);
    }
    /* port: signed index like the console's 32-bit address arithmetic (i = n - 2 wraps for n == 1) */
    q0 = &rots[(s32)i];
    q1 = q0 + 1;
    if (i < 1 || i > n - 3) {
        mathutil_quat_slerp(out, q0, q1, f);
        return;
    }
    spline_quat_squad_point(&s_next, q0, q1, q0 + 2);
    spline_quat_squad_point(&s_cur, q0 - 1, q0, q1);
    spline_quat_slerp(&slerp_q, q0, q1, f);
    spline_quat_slerp(&slerp_s, &s_cur, &s_next, f);
    spline_quat_slerp(out, &slerp_q, &slerp_s, 2.0f * f * (1.0f - f));
}

static void spline_quat_log(Quaternion* out, const Quaternion* in);
static void spline_quat_exp(Quaternion* out, const Quaternion* in);
static void spline_quat_nlerp(Quaternion* out, const Quaternion* a, const Quaternion* b, f32 t);

/* The inner control point of a squad (spherical quadrangle) interpolation at `cur`:
 * cur * exp(-(log(cur^-1 * prev) + log(cur^-1 * next)) / 4) (unit quaternions: the conjugate is the
 * inverse). */
/* @orig main_rel 0x000F55C4 */
void spline_quat_squad_point(Quaternion* out, const Quaternion* prev, const Quaternion* cur, const Quaternion* next) {
    Quaternion tmp;

    tmp.x = -cur->x;
    tmp.y = -cur->y;
    tmp.z = -cur->z;
    tmp.w = cur->w;
    mathutil_quat_mult(out, &tmp, prev);
    mathutil_quat_mult(&tmp, &tmp, next);
    spline_quat_log(out, out);
    spline_quat_log(&tmp, &tmp);
    out->x = out->x + tmp.x;
    out->y = out->y + tmp.y;
    out->z = out->z + tmp.z;
    out->w = out->w + tmp.w;
    out->x = out->x / -4.0f;
    out->y = out->y / -4.0f;
    out->z = out->z / -4.0f;
    out->w = out->w / -4.0f;
    spline_quat_exp(out, out);
    mathutil_quat_mult(out, cur, out);
}

/* Logarithm of a unit quaternion: (angle * axis, 0) with angle = acos(w). */
/* @orig main_rel 0x000F56F8 */
static void spline_quat_log(Quaternion* out, const Quaternion* in) {
    f32 angle = (f32)msl_acos(in->w);
    f32 s = (f32)msl_sin(angle);

    out->w = 0.0f;
    if (s > 0.0f) {
        out->x = angle * in->x / s;
        out->y = angle * in->y / s;
        out->z = angle * in->z / s;
    } else {
        out->x = out->y = out->z = 0.0f;
    }
}

/* Exponential of a pure quaternion (v, 0): (sin|v| * v / |v|, cos|v|). */
/* @orig main_rel 0x000F57A8 */
static void spline_quat_exp(Quaternion* out, const Quaternion* in) {
    f32 len = mathutil_sqrt(in->x * in->x + in->y * in->y + in->z * in->z);
    f32 s = (f32)msl_sin(len);

    out->w = (f32)msl_cos(len);
    if (len > 0.0f) {
        out->x = s * in->x / len;
        out->y = s * in->y / len;
        out->z = s * in->z / len;
    } else {
        out->x = out->y = out->z = 0.0f;
    }
}

/* Spherical linear interpolation from a (t = 0) to b (t = 1); falls back to spline_quat_nlerp when
 * the quaternions are nearly parallel or opposite (|dot| >= 0.95). b is not negated for the shorter
 * path. */
/* @orig main_rel 0x000F588C */
void spline_quat_slerp(Quaternion* out, const Quaternion* a, const Quaternion* b, f32 t) {
    f32 dot = a->w * b->w + (a->z * b->z + (a->x * b->x + a->y * b->y));
    f32 omega;
    f32 sin_omega;
    f32 sin_b;
    f32 sin_a;

    if (dot > -0.95f && dot < 0.95f) {
        omega = (f32)msl_acos(dot);
        sin_omega = (f32)msl_sin(omega);
        sin_b = (f32)msl_sin(omega * t);
        sin_a = (f32)msl_sin(omega * (1.0f - t));
        out->x = (a->x * sin_a + b->x * sin_b) / sin_omega;
        out->y = (a->y * sin_a + b->y * sin_b) / sin_omega;
        out->z = (a->z * sin_a + b->z * sin_b) / sin_omega;
        out->w = (a->w * sin_a + b->w * sin_b) / sin_omega;
    } else {
        spline_quat_nlerp(out, a, b, t);
    }
}

/* Linear interpolation from a to b, normalised. */
/* @orig main_rel 0x000F5A2C */
static void spline_quat_nlerp(Quaternion* out, const Quaternion* a, const Quaternion* b, f32 t) {
    out->x = a->x + t * (b->x - a->x);
    out->y = a->y + t * (b->y - a->y);
    out->z = a->z + t * (b->z - a->z);
    out->w = a->w + t * (b->w - a->w);
    mathutil_quat_normalize(out);
}

/* ------------------------------------------------------------------------------------------------
 * Ember particles (background types 11 and 12)
 * --------------------------------------------------------------------------------------------- */

static void ember_init(EmberWork* fx);
static void ember_update(EmberWork* fx);
static void ember_draw(EmberWork* fx);

/* Slot 0 (load) of background types 11 and 12: nothing. */
/* @orig main_rel 0x000F5AAC */
void bg_ember_nop0(void) {}

/* Slot 1 (init, called by bg_init): the course's scene objects (bg_init_objects), then
 * the ember particles. */
/* @orig main_rel 0x000F5AB0 */
void bg_ember_init(void) {
    EmberWork* fx = g_bg_work.work;

    bg_init_objects();
    ember_init(fx);
}

/* Slot 2 (pre_update, called by bg_pre_update when game.c sets up or restarts a race and when the
 * winning module sets up): nothing. */
/* @orig main_rel 0x000F5AEC */
void bg_ember_nop2(void) {}

/* Slot 3 (update, called by bg_update with one or two screens): animates the scene
 * objects, then moves the particles while the effect runs (ember_init turns it on below 2 screens). */
/* @orig main_rel 0x000F5AF0 */
void bg_ember_update(void) {
    EmberWork* fx = g_bg_work.work;

    bg_objects_animate_all();
    if (fx->active != 0) {
        ember_update(fx);
    }
}

/* Slot 4 (free): nothing. */
/* @orig main_rel 0x000F5B38 */
void bg_ember_nop4(void) {}

/* Slot 5 (draw, called by bg_draw with one or two screens): the scene objects, then the particles
 * while the effect runs. */
/* @orig main_rel 0x000F5B3C */
void bg_ember_draw(void) {
    EmberWork* fx = g_bg_work.work;

    bg_draw_objects_default();
    if (fx->active != 0) {
        ember_draw(fx);
    }
}

/* Slot 6: nothing (background.c never calls this slot). */
/* @orig main_rel 0x000F5B84 */
void bg_ember_nop6(void) {}

/* The effect only runs with fewer than 2 screens; every particle starts at a random place in the
 * cell, invisible, with a short random life. */
/* @orig main_rel 0x000F5B88 */
static void ember_init(EmberWork* fx) {
    EmberParticle* p;
    s32 i;

    if (camera_get_view_num() < 2) {
        fx->active = 1;
    } else {
        fx->active = 0;
        return;
    }
    fx->density = 0.0f;
    fx->tex = g_efcmdl_gma->models[20].model->tex_objs;
    fx->tex2 = g_efcmdl_gma->models[20].model->tex_objs;
    p = fx->particles;
    for (i = EMBER_PARTICLE_NUM; i > 0; i--, p++) {
        p->pos.x = EMBER_CELL_SIZE * ember_randf();
        p->pos.y = EMBER_CELL_SIZE * ember_randf();
        p->pos.z = EMBER_CELL_SIZE * ember_randf();
        p->prev_pos = p->pos;
        p->vel.x = 0.0f;
        p->vel.y = 0.0f;
        p->vel.z = 0.0f;
        p->alpha = 0.0f;
        p->base_size = 0.02f * (1.0f + ember_randf());
        p->size = p->base_size;
        p->life = (s32)(15.0f * ember_randf());
    }
}

/* Measures the camera movement, spawns particles (fewer while the camera moves fast) and moves,
 * flickers, fades and wraps the living ones. */
/* @orig main_rel 0x000F5D94 */
static void ember_update(EmberWork* fx) {
    Vec cam_pos;
    Vec prev_cam_pos;
    EmberParticle* p;
    f32 dx;
    f32 dy;
    f32 dz;
    f32 div;
    f32 speed;
    f32 flicker;
    s32 count;
    s32 i;

    mathutil_mtxA_from_mtx(ember_view_mtx());
    mathutil_mtxA_rigid_inv_tf_tl(&cam_pos);
    mathutil_mtxA_from_mtx(mathutil_scratch()->mtxb);
    mathutil_mtxA_rigid_inv_tf_tl(&prev_cam_pos);
    dx = prev_cam_pos.x - cam_pos.x;
    dy = prev_cam_pos.y - cam_pos.y;
    dz = prev_cam_pos.z - cam_pos.z;
    fx->cam_speed = mathutil_sqrt(ppc_len2(dx, dy, dz));
    fx->density = fx->density + 0.1f * (1.0f - fx->density);
    count = (s32)(36.0f * fx->density);
    if (fx->cam_speed > 0.5) {
        div = fx->cam_speed - 2.0f;
        if (div < 1.5f) {
            div = 1.5f;
        } else if (div > 2.0f) {
            div = 2.0f;
        }
        count = (s32)((f32)count * (1.0f / div));
    }

    p = fx->particles;
    for (i = EMBER_PARTICLE_NUM; i > 0; i--, p++) {
        if (count > i && p->life == 0) {
            p->pos.x = EMBER_CELL_SIZE * ember_randf();
            p->pos.y = EMBER_CELL_SIZE * ember_randf();
            p->pos.z = EMBER_CELL_SIZE * ember_randf();
            p->prev_pos = p->pos;
            p->vel.x = 0.0f + 0.4f * (ember_randf() - 0.5f);
            p->vel.y = 0.1f + 0.2f * ember_randf();
            p->vel.z = 0.0f + 0.4f * (ember_randf() - 0.5f);
            p->alpha = 0.0f;
            /* (size gets a random value of its own first, which is overwritten at once: one more
             * random number is drawn here than in ember_init) */
            p->size = 0.02f * (1.0f + ember_randf());
            p->base_size = 0.02f * (1.0f + ember_randf());
            p->size = p->base_size;
            p->life = (s32)(30.0f + 180.0f * ember_randf());
        }
        if (p->life > 0) {
            speed = mathutil_sqrt(ppc_len2(p->vel.x, p->vel.y, p->vel.z));
            flicker = 1.0f / (1.0f + 2.5f * speed);
            p->size = p->base_size * (1.0f - flicker * ember_randf());
            p->vel.x = p->vel.x + 0.025f * (speed * (ember_randf() - 0.5f));
            p->vel.y = p->vel.y + 0.025f * (speed * (ember_randf() - 0.5f));
            p->vel.z = p->vel.z + 0.025f * (speed * (ember_randf() - 0.5f));
            p->vel.y = p->vel.y + 0.0005f;
            p->vel.x = p->vel.x + 0.04f * (0.0f - p->vel.x);
            p->vel.y = p->vel.y + 0.04f * (0.2f - p->vel.y);
            p->vel.z = p->vel.z + 0.04f * (0.0f - p->vel.z);
            p->prev_pos = p->pos;
            p->pos.x = p->pos.x + (p->vel.x + 0.05f * (ember_randf() - 0.5f));
            p->pos.y = p->pos.y + (p->vel.y + 0.05f * (ember_randf() - 0.5f));
            p->pos.z = p->pos.z + (p->vel.z + 0.05f * (ember_randf() - 0.5f));
            while (p->pos.x < 0.0f) {
                p->pos.x += EMBER_CELL_SIZE;
            }
            while (p->pos.x > EMBER_CELL_SIZE) {
                p->pos.x -= EMBER_CELL_SIZE;
            }
            while (p->pos.y < 0.0f) {
                p->pos.y += EMBER_CELL_SIZE;
            }
            while (p->pos.y > EMBER_CELL_SIZE) {
                p->pos.y -= EMBER_CELL_SIZE;
            }
            while (p->pos.z < 0.0f) {
                p->pos.z += EMBER_CELL_SIZE;
            }
            while (p->pos.z > EMBER_CELL_SIZE) {
                p->pos.z -= EMBER_CELL_SIZE;
            }
            p->life--;
            if ((f32)p->life < 15.0f) {
                p->alpha = p->alpha * ((f32)p->life / (f32)(p->life + 1));
            } else {
                p->alpha = p->alpha + 0.2f * (1.0f - p->alpha);
            }
            if (p->life <= 0) {
                p->alpha = 0.0f;
                p->life = 0;
            }
        }
    }
}

/* Eight triangles collapsed into one point (they draw nothing) right after the TEV constant colour
 * was set; kept as in the original (presumably to push the colour change through the pipeline). */
static inline void ember_draw_flush(void) {
    s32 i;

    GXBegin(GX_TRIANGLES, GX_VTXFMT0, 8);
    for (i = 0; i < 8; i++) {
        GXPosition3f32(0.0f, 0.0f, -10.0f);
        GXTexCoord2f32(0.0f, 0.0f);
    }
}

/* Draws the particle cell 3x3x3 times around the camera's cell as additive textured quads (colour
 * = TEV constant colour times the texture), stretched along the particle's screen motion. Positions
 * are computed in view space; the position matrix is the identity. */
/* @orig main_rel 0x000F65A0 */
static void ember_draw(EmberWork* fx) {
    Mtx cell_mtx_b;    /* matrix B with the camera's cell */
    Mtx cell_mtx_view; /* view matrix with the camera's cell */
    Mtx mtx_b;
    Mtx mtx_view;
    Vec cell;
    Vec offset;
    Vec view_pos;
    Vec tail;
    Vec dir;
    Vec quad[4];
    GXColor cur_color;
    GXColor color;
    EmberParticle* p;
    f32 t;
    f32 fade;
    f32 alpha;
    f32 size;
    f32 stretch;
    f32 dist;
    f32 scale;
    f32 len;
    f32 ofs_x;
    f32 ofs_y;
    f32 width;
    s16 angle;
    s32 i;
    s32 j;
    s32 k;
    s32 n;

    t = 1.0f - (fx->cam_speed - 1.0f) * 0.049999997f;
    if (t < 0.8f) {
        fade = 0.8f;
    } else if (t > 1.0f) {
        fade = 1.0f;
    } else {
        fade = t;
    }

    gxutil_load_tex_obj(fx->tex, GX_TEXMAP0);
    gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_ONE, GX_BL_ONE, GX_LO_CLEAR);
    gxutil_set_z_mode(GX_TRUE, GX_LEQUAL, GX_FALSE);
    gxutil_enable_fog(FALSE);
    gxutil_set_cull_mode(GX_CULL_NONE);
    gxutil_set_tev_direct(GX_TEVSTAGE0);
    gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
    gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
    gxutil_set_tev_kcolor_sel(GX_TEVSTAGE0, GX_TEV_KCSEL_K0);
    gxutil_set_tev_kalpha_sel(GX_TEVSTAGE0, GX_TEV_KASEL_K0_A);
    gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_TEXC, GX_CC_KONST, GX_CC_ZERO);
    gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_TEXA, GX_CA_KONST, GX_CA_ZERO);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_num_tev_stages(1);
    gxutil_set_num_tex_gens(1);
    gxutil_set_num_ind_stages(0);
    gxutil_set_num_chans(0);
    gxutil_nop();
    gxutil_set_vtx_desc_direct((1 << GX_VA_POS) | (1 << GX_VA_TEX0));
    mathutil_mtxA_from_identity();
    GXLoadPosMtxImm(g_mtxa, GX_PNMTX0);
    cur_color.r = 0xD8;
    cur_color.g = 0x7A;
    cur_color.b = 0x4C;
    cur_color.a = 0xFF;
    gxutil_set_tev_kcolor(GX_KCOLOR0, cur_color);
    ember_draw_flush();

    /* the cell the camera is in (cells start at multiples of EMBER_CELL_SIZE) */
    mathutil_mtxA_from_mtx(mathutil_scratch()->mtxb);
    mathutil_mtxA_rigid_inv_tf_tl(&cell);
    if (cell.x < 0.0f) {
        cell.x -= EMBER_CELL_SIZE;
    }
    if (cell.y < 0.0f) {
        cell.y -= EMBER_CELL_SIZE;
    }
    if (cell.z < 0.0f) {
        cell.z -= EMBER_CELL_SIZE;
    }
    cell.x = EMBER_CELL_SIZE * (f32)(s32)(0.16666667f * cell.x);
    cell.y = EMBER_CELL_SIZE * (f32)(s32)(0.16666667f * cell.y);
    cell.z = EMBER_CELL_SIZE * (f32)(s32)(0.16666667f * cell.z);
    mathutil_mtxA_translate(&cell);
    mathutil_mtxA_to_mtx(cell_mtx_b);
    mathutil_mtxA_from_mtx(ember_view_mtx());
    mathutil_mtxA_translate(&cell);
    mathutil_mtxA_to_mtx(cell_mtx_view);

    for (i = -1; i <= 1; i++) {
        offset.z = EMBER_CELL_SIZE * (f32)i;
        for (j = -1; j <= 1; j++) {
            offset.y = EMBER_CELL_SIZE * (f32)j;
            for (k = -1; k <= 1; k++) {
                offset.x = EMBER_CELL_SIZE * (f32)k;
                mathutil_mtxA_from_mtx(cell_mtx_b);
                mathutil_mtxA_translate(&offset);
                mathutil_mtxA_to_mtx(mtx_b);
                mathutil_mtxA_from_mtx(cell_mtx_view);
                mathutil_mtxA_translate(&offset);
                mathutil_mtxA_to_mtx(mtx_view);
                p = fx->particles;
                for (n = EMBER_PARTICLE_NUM; n > 0; n--, p++) {
                    alpha = p->alpha * fade;
                    if (alpha <= 0.0f) {
                        continue;
                    }
                    t = 1.0f + 3.8f * fx->cam_speed;
                    size = 2.0f * p->size;
                    if (t < 1.0f) {
                        stretch = 1.0f;
                    } else if (t > 20.0f) {
                        stretch = 20.0f;
                    } else {
                        stretch = t;
                    }
                    mathutil_mtxA_from_mtx(mtx_b);
                    if (view_frustum_test_sphere(&p->pos, size * stretch) == 0) {
                        continue;
                    }
                    mathutil_mtxA_tf_point(&p->pos, &view_pos);
                    if (view_pos.z >= -0.1) {
                        continue;
                    }
                    dist = mathutil_sqrt(ppc_len2(view_pos.x, view_pos.y, view_pos.z));
                    if (dist > 10.0f) {
                        continue;
                    }
                    if (dist > 9.0f) {
                        alpha *= 10.0f - dist;
                    } else if (dist < 1.0f) {
                        alpha *= dist;
                    }

                    /* the tail: where the particle was one step ago, projected to the depth of the
                     * head */
                    mathutil_mtxA_from_mtx(mtx_view);
                    tail.x = p->pos.x - p->vel.x;
                    tail.y = p->pos.y - p->vel.y;
                    tail.z = p->pos.z - p->vel.z;
                    mathutil_mtxA_tf_point(&tail, &tail);
                    /* (the original tests this twice) */
                    if (tail.z >= -0.1) {
                        continue;
                    }
                    scale = view_pos.z / tail.z;
                    quad[0].x = view_pos.x - size;
                    quad[0].y = view_pos.y - size;
                    quad[0].z = view_pos.z;
                    quad[1].x = view_pos.x + size;
                    quad[1].y = view_pos.y - size;
                    quad[1].z = view_pos.z;
                    quad[2].x = view_pos.x + size;
                    quad[2].y = view_pos.y + size;
                    quad[2].z = view_pos.z;
                    quad[3].x = view_pos.x - size;
                    quad[3].y = view_pos.y + size;
                    quad[3].z = view_pos.z;
                    tail.x = tail.x * scale;
                    tail.y = tail.y * scale;
                    tail.z = view_pos.z;
                    dir.x = tail.x - view_pos.x;
                    dir.y = tail.y - view_pos.y;
                    if (dir.x != 0.0f || dir.y != 0.0f) {
                        /* stretch the quad from the head over the tail */
                        dir.z = 0.0f;
                        len = mathutil_vec_normalize_len(&dir);
                        ofs_x = size * dir.x;
                        ofs_y = size * dir.y;
                        width = 2.0f * size;
                        view_pos.x = view_pos.x - ofs_x;
                        view_pos.y = view_pos.y - ofs_y;
                        tail.x = tail.x + ofs_x;
                        tail.y = tail.y + ofs_y;
                        len = len + width;
                        angle = mathutil_atan2(dir.y, dir.x);
                        mathutil_mtxA_from_translate(&view_pos);
                        mathutil_mtxA_rotate_z(angle);
                        mathutil_mtxA_scale_xyz(len / width, 1.0f, 1.0f);
                        mathutil_mtxA_rotate_z((s16)-angle);
                        mathutil_mtxA_translate_neg(&view_pos);
                        mathutil_mtxA_tf_point(&quad[0], &quad[0]);
                        mathutil_mtxA_tf_point(&quad[1], &quad[1]);
                        mathutil_mtxA_tf_point(&quad[2], &quad[2]);
                        mathutil_mtxA_tf_point(&quad[3], &quad[3]);
                    }

                    color.r = (u8)(s32)(255.0f * alpha);
                    color.g = (u8)(s32)(127.5f * alpha);
                    color.b = (u8)(s32)(25.5f * alpha);
                    if (cur_color.r != color.r || cur_color.g != color.g || cur_color.b != color.b) {
                        color.a = 0xFF;
                        cur_color = color;
                        gxutil_set_tev_kcolor(GX_KCOLOR0, color);
                        ember_draw_flush();
                    }
                    GXBegin(GX_QUADS, GX_VTXFMT0, 4);
                    GXPosition3f32(quad[0].x, quad[0].y, quad[0].z);
                    GXTexCoord2f32(0.0f, 0.0f);
                    GXPosition3f32(quad[1].x, quad[1].y, quad[1].z);
                    GXTexCoord2f32(1.0f, 0.0f);
                    GXPosition3f32(quad[2].x, quad[2].y, quad[2].z);
                    GXTexCoord2f32(1.0f, 1.0f);
                    GXPosition3f32(quad[3].x, quad[3].y, quad[3].z);
                    GXTexCoord2f32(0.0f, 1.0f);
                }
            }
        }
    }
}

/* Slot 7 (model_func): called for each model of the background that matches its name list;
 * returns 1: go on with the next one. */
/* @orig main_rel 0x000F70C0 */
s32 bg_ember_query7(s32 index, void* item) { return 1; }

/* Slot 8 (object_func): called for each scene object of the course that matches the name
 * list (bg_init_objects); returns 1: go on with the next one. */
/* @orig main_rel 0x000F70C8 */
s32 bg_ember_query8(s32 index, void* item) { return 1; }

/* ------------------------------------------------------------------------------------------------
 * Controller rumble
 * --------------------------------------------------------------------------------------------- */

/* Clears all requests and enables rumble requests. */
/* @orig main_rel 0x000F70D0 */
void rumble_init(void) {
    mem_set_fast(s_rumble_request, 0, sizeof(s_rumble_request));
    mem_set_fast(s_rumble_state, 0, sizeof(s_rumble_state));
    s_rumble_flags |= RUMBLE_FLAG_ENABLED;
}

/* Event function (game.c, option module): takes over this frame's requests, drives the motors and
 * counts the running rumbles down. */
/* @orig main_rel 0x000F7128 */
void rumble_event(void* arg) {
    RumbleSlot* req;
    RumbleSlot* state;
    u8 kind;
    s32 i;

    (void)arg;
    req = s_rumble_request;
    state = s_rumble_state;
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++, req++, state++) {
        kind = req->kind;
        if (kind != RUMBLE_NONE) {
            state->kind = kind;
            if (kind == RUMBLE_STOP || kind == RUMBLE_STOP_HARD) {
                state->time = 0;
            } else if ((kind >= RUMBLE_STEADY_HARD && kind <= RUMBLE_PULSE) || kind == RUMBLE_PULSE_HARD) {
                PADControlMotor(i, PAD_MOTOR_RUMBLE);
                state->time = req->time;
            }
            req->kind = RUMBLE_NONE;
        }
    }

    state = s_rumble_state;
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++, state++) {
        if (state->kind == RUMBLE_STOP) {
            PADControlMotor(i, PAD_MOTOR_STOP);
            state->kind = RUMBLE_NONE;
        } else if (state->kind == RUMBLE_STOP_HARD) {
            PADControlMotor(i, PAD_MOTOR_STOP_HARD);
            state->kind = RUMBLE_NONE;
        } else {
            /* kinds 3 and 4 pulse: the motor runs every other frame */
            if (state->kind == RUMBLE_PULSE) {
                if (g_frame_counter & 1) {
                    PADControlMotor(i, PAD_MOTOR_STOP);
                } else {
                    PADControlMotor(i, PAD_MOTOR_RUMBLE);
                }
            }
            if (state->kind == RUMBLE_PULSE_HARD) {
                if (g_frame_counter & 1) {
                    PADControlMotor(i, PAD_MOTOR_STOP_HARD);
                } else {
                    PADControlMotor(i, PAD_MOTOR_RUMBLE);
                }
            }
            if (state->time != 0) {
                state->time--;
            }
            if (state->time == 1) {
                PADControlMotor(i, state->kind == RUMBLE_STEADY_HARD ? PAD_MOTOR_STOP_HARD : PAD_MOTOR_STOP);
                state->kind = RUMBLE_NONE;
                state->time = 0;
            }
        }
    }
}

/* Stops every motor and refuses further requests until rumble_init. */
/* @orig main_rel 0x000F7308 */
void rumble_disable(void) {
    rumble_stop_all();
    s_rumble_flags &= ~RUMBLE_FLAG_ENABLED;
}

/* rumble_request on port `car`, which the callers pass as a player number (game.c, stcoli.c: Car.player):
 * only if that player has a machine (car_find_player_car, which also finds the machine the debug keys gave
 * to the computer for that port) whose car.c flags2 do not have bit 4 (CAR_FLAG2_FALLEN). */
/* @orig main_rel 0x000F7338 */
void rumble_request_car(s32 car, s32 kind, s32 time) {
    s8 player = car_find_player_car((s8)car);

    if (player < 0) {
        return;
    }
    if (car_get_flags2(player) & CAR_FLAG2_FALLEN) {
        return;
    }
    rumble_request(car, kind, time);
}

/* Asks for a rumble of `kind` (RUMBLE_*) for `time` frames on controller `port`. A request already
 * waiting for this frame is replaced only as the cases below say: any stop replaces a waiting rumble,
 * a hard stop replaces a stop; between rumble kinds it depends on both kinds and the times. */
/* @orig main_rel 0x000F73A8 */
void rumble_request(s32 port, s32 kind, s32 time) {
    RumbleSlot* req;

    /* Dropped while rumble is off (rumble_disable), for kind 0, a port outside 0..3, a time over
     * RUMBLE_TIME_MAX or a port whose bit is not in the port mask. */
    if (!(s_rumble_flags & RUMBLE_FLAG_ENABLED)) {
        return;
    }
    if (kind == RUMBLE_NONE) {
        return;
    }
    if (port < 0) {
        return;
    }
    if (port >= PAD_MAX_CONTROLLERS) {
        return;
    }
    if (time > RUMBLE_TIME_MAX) {
        return;
    }
    if (!(s_rumble_port_mask & (1 << port))) {
        return;
    }
    /* A stop carries no time (rumble_event stops the motor in the frame it takes the request over). */
    if (kind == RUMBLE_STOP || kind == RUMBLE_STOP_HARD) {
        time = 0;
    }

    req = &s_rumble_request[port];
    switch (req->kind) {
        /* No request waiting: take this one. */
        case RUMBLE_NONE:
            req->kind = kind;
            req->time = time;
            break;
        /* A waiting hard steady rumble: only a longer hard steady one or a stop replaces it. */
        case RUMBLE_STEADY_HARD:
            switch (kind) {
                case RUMBLE_STEADY_HARD:
                    if (req->time < time) {
                        req->kind = kind;
                        req->time = time;
                    }
                    break;
                case RUMBLE_STOP_HARD:
                case RUMBLE_STOP:
                    req->kind = kind;
                    break;
            }
            break;
        /* A waiting steady rumble: hard steady replaces it; steady and both pulse kinds only when their time
         * is not longer; a stop always. */
        case RUMBLE_STEADY:
            switch (kind) {
                case RUMBLE_STEADY_HARD:
                    req->kind = kind;
                    req->time = time;
                    break;
                case RUMBLE_STEADY:
                case RUMBLE_PULSE:
                case RUMBLE_PULSE_HARD:
                    if (req->time >= time) {
                        req->kind = kind;
                        req->time = time;
                    }
                    break;
                case RUMBLE_STOP_HARD:
                case RUMBLE_STOP:
                    req->kind = kind;
                    break;
            }
            break;
        /* A waiting pulse: both steady kinds replace it; the pulse kinds only when their time is not longer;
         * a stop always. */
        case RUMBLE_PULSE:
            switch (kind) {
                case RUMBLE_STEADY_HARD:
                case RUMBLE_STEADY:
                    req->kind = kind;
                    req->time = time;
                    break;
                case RUMBLE_PULSE:
                case RUMBLE_PULSE_HARD:
                    if (req->time >= time) {
                        req->kind = kind;
                        req->time = time;
                    }
                    break;
                case RUMBLE_STOP_HARD:
                case RUMBLE_STOP:
                    req->kind = kind;
                    break;
            }
            break;
        /* A waiting hard pulse: the steady kinds and RUMBLE_PULSE replace it; another hard pulse only when
         * its time is not longer; a stop always. */
        case RUMBLE_PULSE_HARD:
            switch (kind) {
                case RUMBLE_STEADY_HARD:
                case RUMBLE_STEADY:
                case RUMBLE_PULSE:
                    req->kind = kind;
                    req->time = time;
                    break;
                case RUMBLE_PULSE_HARD:
                    if (req->time >= time) {
                        req->kind = kind;
                        req->time = time;
                    }
                    break;
                case RUMBLE_STOP_HARD:
                case RUMBLE_STOP:
                    req->kind = kind;
                    break;
            }
            break;
        /* A hard stop already pending cannot be replaced. */
        case RUMBLE_STOP_HARD:
            break;
        /* A stop can be upgraded to a hard stop. */
        case RUMBLE_STOP:
            if (kind == RUMBLE_STOP_HARD) {
                req->kind = kind;
            }
            break;
    }
}

/* Bit n of `mask`: controller port n may rumble. Callers: memcard_save_data_apply (the
 * game data's mask) and the option module's rumble screen while the player switches ports and
 * when the player leaves it without saving (the old mask comes back). */
/* @orig main_rel 0x000F755C */
void rumble_set_port_mask(u8 mask) { s_rumble_port_mask = mask; }

/* The port mask (bit n: port n may rumble); read by the option module's rumble screen when
 * it starts (option_rumble_init). */
/* @orig main_rel 0x000F7568 */
u8 rumble_get_port_mask(void) { return s_rumble_port_mask; }

/* Stops every motor at once and forgets all requests and running rumbles. */
/* @orig main_rel 0x000F7578 */
void rumble_stop_all(void) {
    u32 commands[PAD_MAX_CONTROLLERS];

    commands[0] = PAD_MOTOR_STOP_HARD;
    commands[1] = PAD_MOTOR_STOP_HARD;
    commands[2] = PAD_MOTOR_STOP_HARD;
    commands[3] = PAD_MOTOR_STOP_HARD;
    PADControlAllMotors(commands);
    mem_set_fast(s_rumble_request, 0, sizeof(s_rumble_request));
    mem_set_fast(s_rumble_state, 0, sizeof(s_rumble_state));
}

/* ------------------------------------------------------------------------------------------------
 * Light descriptor lists
 * --------------------------------------------------------------------------------------------- */

/* Turns the NULL-terminated list (at most 32 entries) into GX light objects GX_LIGHT0, GX_LIGHT1,
 * ... (positions and directions transformed by matrix B, or untransformed with `identity`) and
 * registers them with light.c; the first entry also gives the ambient colour and the specular light
 * (its direction negated). Lights without distance and spot attenuation are directional: they are
 * placed 100000 units away against their direction. With `use_override` the colours of
 * s_light_override for the current viewport replace the list's. `unused` is not read. */
/* @orig main_rel 0x000F75D8 */
static void light_load_list(LightDesc** list, s32 use_override, s32 identity, s32 unused) {
    GXLightObj lobj;
    LightDesc* desc;
    GXColor ambient;
    GXColor color;
    Vec dir;
    Vec pos;
    u32 light_id;
    s32 viewport;
    s32 i;

    (void)unused;
    /* port: the console leaves the ambient colour unset when the list is empty */
    ambient.r = ambient.g = ambient.b = ambient.a = 0;
    light_id = GX_LIGHT0;
    mathutil_mtxA_push();
    if (use_override) {
        viewport = camera_get_current_view();
    } else {
        viewport = 0;
    }
    if (identity) {
        mathutil_mtxA_from_identity();
    } else {
        mathutil_mtxA_from_mtxB();
    }
    for (i = 0; i < 32; i++) {
        desc = list[i];
        if (desc == NULL) {
            break;
        }
        if (i == 0) {
            if (use_override && s_light_override.amb_enable[viewport] != 0) {
                ambient = s_light_override.amb_color[viewport];
            } else {
                ambient = desc->amb_color;
            }
        }
        dir = desc->dir;
        mathutil_vec_normalize_len(&dir);
        if (desc->dist_func == 0 && desc->spot_func == 0) {
            mathutil_vec_set_len(&dir, &pos, -100000.0f);
            mathutil_mtxA_tf_point(&pos, &pos);
        } else {
            mathutil_mtxA_tf_point(&desc->pos, &pos);
        }
        mathutil_mtxA_tf_vec(&dir, &dir);
        if (use_override && s_light_override.color_enable[viewport] != 0) {
            color = s_light_override.color[viewport];
            GXInitLightColor(&lobj, color);
        } else {
            color = desc->color;
            GXInitLightColor(&lobj, color);
        }
        GXInitLightPos(&lobj, pos.x, pos.y, pos.z);
        GXInitLightDir(&lobj, dir.x, dir.y, dir.z);
        GXInitLightSpot(&lobj, desc->cutoff, (GXSpotFn)desc->spot_func);
        GXInitLightDistAttn(&lobj, desc->ref_dist, desc->ref_bright, (GXDistAttnFn)desc->dist_func);
        /* (the light id counts 1, 2, 3, ...: only the first two are valid GX light ids) */
        light_add_obj(&lobj, light_id++);
        if (i == 0) {
            dir.x = dir.x * -1.0f;
            dir.y = dir.y * -1.0f;
            dir.z = dir.z * -1.0f;
            light_add_spec(&dir);
        }
    }
    light_create_set(GX_LIGHT0);
    avdisp_set_ambient((f32)ambient.r / 255.0f, (f32)ambient.g / 255.0f, (f32)ambient.b / 255.0f);
    mathutil_mtxA_pop();
}

/* Loads the single light `desc` untransformed (menu and selection screens: g_light_menu_desc). */
/* @orig main_rel 0x000F7870 */
void light_load_single(LightDesc* desc) {
    LightDesc* list[2];

    list[0] = desc;
    list[1] = NULL;
    light_load_list(list, 0, 1, 0);
}

/* Event function of the race's "GameCalcLight" events (game.c): `list` is a light list
 * (LightDesc**) of light.c, loaded in the view of matrix B with the viewport overrides. */
/* @orig main_rel 0x000F78AC */
void light_event_game(void* list) { light_load_list((LightDesc**)list, 1, 0, 0); }

/* Event function of the race's "CarCalcLight" event (game.c): as light_event_game. */
/* @orig main_rel 0x000F78D8 */
void light_event_car(void* list) { light_load_list((LightDesc**)list, 1, 0, 1); }

/* ------------------------------------------------------------------------------------------------
 * Game progress
 * --------------------------------------------------------------------------------------------- */

static void progress_encrypt(GameProgress* src, u8* dst);
static void progress_decrypt(const u8* src, GameProgress* dst);
static void progress_add_default_pilots(void);
static void progress_unlock_default_parts(void);
static void progress_add_default_parts(void);
static void progress_reset_ax_courses(void);
static void progress_clear_ax_courses(void);
static void progress_reset_ax_courses_available(void);
static void progress_clear_ax_courses_available(void);
static void progress_clear_ax_course_marks(void);
static void progress_clear_ax_course_mark(u8 course);
static void progress_reset_rewards(void);
static void progress_clear_rewards_and_bgm(void);
static void progress_clear_default_rewards(void);
static void progress_lock_default_bgm(void);
static void progress_clear_default_reward_marks(void);
static void progress_clear_reward(u32 reward);
static void progress_clear_reward_mark(u32 reward);
static void progress_lock_bgm(u32 bgm);
static void progress_reset_story_unlocked(void);
static void progress_clear_story_unlocked(u8 difficulty);
static void progress_reset_story_available(void);
static void progress_clear_story_available(void);
static void progress_reset_story_new(void);
static s32 progress_is_story_chapter_new(u8 chapter);
static void progress_clear_story_chapter_new(u8 chapter);
static void progress_clear_story_new(void);
static void progress_reset_story_cleared(void);
static void progress_clear_story_cleared(u8 difficulty);

/* The save data encryption: every byte except GameProgress.crypt_key is XOR-ed with
 * (random number % 255) + 1, the random numbers seeded with crypt_key ^ PROGRESS_CRYPT_XOR. */
#define PROGRESS_CRYPT_XOR 0xCAE87FB5u

/* The game's random number generator (g_rand_seed, inlined in the original): 0 .. 0x7FFF. */
static inline s32 progress_rand(void) {
    g_rand_seed = g_rand_seed * 0x676A4B6Bu + 0x33CBu;
    return (s32)((g_rand_seed >> 16) & 0x7FFF);
}

/* The byte loop shared by progress_encrypt and progress_decrypt (inlined twice in the original).
 * g_rand_seed must be seeded first. */
static inline void progress_crypt_bytes(const u8* src, u8* dst) {
    u32 i;

    for (i = 0; i < sizeof(GameProgress); i++) {
        if (i < offsetof(GameProgress, crypt_key) || i >= offsetof(GameProgress, crypt_key) + sizeof(u32)) {
            dst[i] = src[i] ^ (u8)(progress_rand() % 255 + 1);
        } else {
            dst[i] = src[i];
        }
    }
}

/* 0x80000000 >> n with the PowerPC srw rule: only the low 6 bits of n count and 32..63 give 0.
 * The original computes its flag bits this way and some callers pass out-of-range n
 * (progress_clear_default_rewards, progress_lock_default_bgm). */
static inline u32 progress_msb_bit(u32 n) {
    n &= 63;
    return n < 32 ? 0x80000000u >> n : 0;
}

/* Non-zero if the progress in the save data (decrypted) differs from g_game_progress. */
/* @orig main_rel 0x000F7904 */
s32 progress_differs_from_save(void) {
    GameProgress saved;

    progress_decrypt(g_save_data.progress, &saved);
    return memcmp(&saved, &g_game_progress, sizeof(GameProgress)) != 0;
}

/* Writes g_game_progress (encrypted) into the save data if it differs from what is there; returns
 * 1 if it was written. */
/* @orig main_rel 0x000F7954 */
s32 progress_store_to_save(void) {
    GameProgress saved;
    u8* save = g_save_data.progress;

    progress_decrypt(save, &saved);
    if (memcmp(&saved, &g_game_progress, sizeof(GameProgress)) == 0) {
        return 0;
    }
    progress_encrypt(&g_game_progress, save);
    return 1;
}

/* Takes the progress from the save data (decrypted) and marks every story chapter in
 * g_story_chapter_mask. */
/* @orig main_rel 0x000F79C8 */
void progress_load_from_save(void) {
    progress_decrypt(g_save_data.progress, &g_game_progress);
    s_progress_extra = &g_game_progress.extra;
    g_story_chapter_mask = 0xFFFF;
}

static void progress_unlock_default_pilots(void);
static void progress_clear_interview_flags(void);
static void progress_clear_captions(void);

/* The progress of a new game: everything cleared, then the initial unlocks, records and settings. */
/* @orig main_rel 0x000F7A20 */
void progress_reset(void) {
    s32 i;

    s_progress_unk_7F0A0[1] = 0;
    s_progress_unk_7F0A0[0] = 0;
    lcmem_fill(&g_game_progress, 0, sizeof(GameProgress));
    s_progress_extra = &g_game_progress.extra;
    progress_unlock_default_pilots();
    progress_add_default_pilots();
    progress_unlock_default_parts();
    progress_add_default_parts();
    progress_reset_ax_courses_available();
    progress_reset_ax_courses();
    progress_reset_rewards();
    progress_reset_story_unlocked();
    progress_reset_story_cleared();
    progress_reset_story_available();
    progress_reset_story_new();
    progress_unlock_story_chapter(0, 0);
    g_game_progress.unk_00F4 = 0;
    g_game_progress.tickets = 0;
    for (i = 0; i < PROGRESS_RECORD_NUM; i++) {
        progress_init_record((u32)(i / 6), (u32)(i % 6), &g_game_progress.records[i]);
    }
    s_progress_extra->unk_000 = 0x7C;
    s_progress_extra->camera_mode = 1;
    progress_clear_interview_flags();
    progress_clear_captions();
}

/* Unlocks the pilots whose car.c flags (main_rel 0x8D5F0) have bit 31 (available from the start). */
/* @orig main_rel 0x000F7B2C */
static void progress_unlock_default_pilots(void) {
    s16 i;

    for (i = 0; i < MAIN_PILOT_NUM; i++) {
        if ((u32)car_pilot_get_flags(i) & 0x80000000u) {
            progress_unlock_pilot(i);
        }
    }
}

/* Number of unlocked pilots. */
/* @orig main_rel 0x000F7B80 */
s16 progress_count_unlocked_pilots(void) {
    s16 i;
    s16 count = 0;

    for (i = 0; i < MAIN_PILOT_NUM; i++) {
        if (progress_is_pilot_unlocked(i) != 0) {
            count++;
        }
    }
    return count;
}

/* 1 if pilot (machine) `pilot` is unlocked, i.e. can be used, else 0. */
/* @orig main_rel 0x000F7BE4 */
s32 progress_is_pilot_unlocked(s16 pilot) {
    u64 bit = (u64)1 << pilot;

    if ((g_game_progress.pilots_unlocked & bit) != 0) {
        return 1;
    }
    return 0;
}

/* 1 if the shop shows pilot `pilot` as new, else 0. */
/* @orig main_rel 0x000F7C48 */
s32 progress_is_pilot_new(s16 pilot) {
    u64 bit = (u64)1 << pilot;

    if ((g_game_progress.pilots_new & bit) != 0) {
        return 1;
    }
    return 0;
}

/* Unlocks a pilot and clears its "new" mark. */
/* @orig main_rel 0x000F7CAC */
void progress_unlock_pilot(s16 pilot) {
    u64 bit = (u64)1 << pilot;

    g_game_progress.pilots_unlocked |= bit;
    g_game_progress.pilots_new &= ~bit;
}

/* Puts every pilot whose car.c flags (main_rel 0x8D5F0) lack CAR_PILOT_FLAG_AX into the shop
 * (customize module). */
/* @orig main_rel 0x000F7D18 */
void progress_add_non_ax_pilots(void) {
    s16 i;

    for (i = 0; i < MAIN_PILOT_NUM; i++) {
        if (!((u32)car_pilot_get_flags(i) & CAR_PILOT_FLAG_AX)) {
            progress_make_pilot_available(i);
        }
    }
}

/* Puts every pilot whose car.c flags (main_rel 0x8D5F0) have CAR_PILOT_FLAG_AX into the shop (customize
 * module). */
/* @orig main_rel 0x000F7D6C */
void progress_add_ax_pilots(void) {
    s16 i;

    for (i = 0; i < MAIN_PILOT_NUM; i++) {
        if ((u32)car_pilot_get_flags(i) & CAR_PILOT_FLAG_AX) {
            progress_make_pilot_available(i);
        }
    }
}

/* Puts every custom part whose flags (main_rel 0x14D6D8) have neither SEL_PART_FLAG_AX_GARAGE nor
 * SEL_PART_FLAG_EXCLUDED into the shop (customize module). */
/* @orig main_rel 0x000F7DC0 */
void progress_add_non_ax_garage_parts(void) {
    s16 i;

    for (i = 0; i < PROGRESS_PART_NUM; i++) {
        if (!((u32)sel_get_part_flags(i) & SEL_PART_FLAG_AX_GARAGE) &&
            !((u32)sel_get_part_flags(i) & SEL_PART_FLAG_EXCLUDED)) {
            progress_make_part_available(i);
        }
    }
}

/* Puts every custom part whose flags (main_rel 0x14D6D8) have SEL_PART_FLAG_AX_GARAGE but not
 * SEL_PART_FLAG_EXCLUDED into the shop (customize module). */
/* @orig main_rel 0x000F7E24 */
void progress_add_ax_garage_parts(void) {
    s16 i;

    for (i = 0; i < PROGRESS_PART_NUM; i++) {
        if (((u32)sel_get_part_flags(i) & SEL_PART_FLAG_AX_GARAGE) &&
            !((u32)sel_get_part_flags(i) & SEL_PART_FLAG_EXCLUDED)) {
            progress_make_part_available(i);
        }
    }
}

/* Puts the pilots whose car.c flags (main_rel 0x8D5F0) have bit 29 into the shop (new game; they
 * are not marked new). */
/* @orig main_rel 0x000F7E88 */
static void progress_add_default_pilots(void) {
    s16 i;

    for (i = 0; i < MAIN_PILOT_NUM; i++) {
        if ((u32)car_pilot_get_flags(i) & 0x20000000u) {
            progress_make_pilot_available(i);
        }
    }
}

/* Non-zero if the pilot is sold in the shop or already unlocked. */
/* @orig main_rel 0x000F7EDC */
s32 progress_is_pilot_available(s16 pilot) {
    u64 bit = (u64)1 << pilot;

    return ((g_game_progress.pilots_unlocked | g_game_progress.pilots_available) & bit) != 0;
}

/* Puts a pilot into the shop. The first time (neither available nor unlocked yet) it is also
 * marked new, unless its car.c flags (main_rel 0x8D5F0) have bit 29. */
/* @orig main_rel 0x000F7F48 */
void progress_make_pilot_available(s16 pilot) {
    u64 bit = (u64)1 << pilot;

    if (progress_is_pilot_available(pilot) == 0 && !((u32)car_pilot_get_flags(pilot) & 0x20000000u)) {
        g_game_progress.pilots_new |= bit;
    }
    g_game_progress.pilots_available |= bit;
}

/* Clears the new mark of every pilot (only caller: customize.c). */
/* @orig main_rel 0x000F8030 */
void progress_clear_new_pilots(void) { g_game_progress.pilots_new = 0; }

/* Unlocks the custom parts whose flags (main_rel 0x14D6D8) have bit 30 (new game). */
/* @orig main_rel 0x000F8048 */
static void progress_unlock_default_parts(void) {
    s16 i;

    for (i = 0; i < PROGRESS_PART_NUM; i++) {
        if ((u32)sel_get_part_flags(i) & 0x40000000u) {
            progress_unlock_part(i);
        }
    }
}

/* 1 if custom part `part` is unlocked, i.e. can be used, else 0. */
/* @orig main_rel 0x000F809C */
s32 progress_is_part_unlocked(s16 part) {
    /* Parts 64 and up are stored in the second u64. */
    if (part > 63) {
        if ((g_game_progress.parts_unlocked[1] & ((u64)1 << (s16)(part - 64))) != 0) {
            return 1;
        }
        return 0;
    }
    if ((g_game_progress.parts_unlocked[0] & ((u64)1 << part)) != 0) {
        return 1;
    }
    return 0;
}

/* 1 if the shop shows custom part `part` as new, else 0. */
/* @orig main_rel 0x000F8158 */
s32 progress_is_part_new(s16 part) {
    /* Parts 0..63 use the first bit word; higher parts use the second. */
    if (part > 63) {
        if ((g_game_progress.parts_new[1] & ((u64)1 << (s16)(part - 64))) != 0) {
            return 1;
        }
        return 0;
    }
    if ((g_game_progress.parts_new[0] & ((u64)1 << part)) != 0) {
        return 1;
    }
    return 0;
}

/* Unlocks a custom part and clears its "new" mark. */
/* @orig main_rel 0x000F8214 */
void progress_unlock_part(s16 part) {
    u64 bit;

    if (part > 63) {
        bit = (u64)1 << (s16)(part - 64);
        g_game_progress.parts_unlocked[1] |= bit;
        g_game_progress.parts_new[1] &= ~bit;
    } else {
        bit = (u64)1 << part;
        g_game_progress.parts_unlocked[0] |= bit;
        g_game_progress.parts_new[0] &= ~bit;
    }
}

/* Puts the custom parts whose flags (main_rel 0x14D6D8) have bit 29 into the shop (new game; they
 * are not marked new). */
/* @orig main_rel 0x000F82E0 */
static void progress_add_default_parts(void) {
    s16 i;

    for (i = 0; i < PROGRESS_PART_NUM; i++) {
        if ((u32)sel_get_part_flags(i) & 0x20000000u) {
            progress_make_part_available(i);
        }
    }
}

/* Non-zero if the custom part is sold in the shop (unlike progress_is_pilot_available this does
 * not look at the unlocked parts). */
/* @orig main_rel 0x000F8334 */
s32 progress_is_part_available(s16 part) {
    if (part > 63) {
        if ((g_game_progress.parts_available[1] & ((u64)1 << (s16)(part - 64))) != 0) {
            return 1;
        }
        return 0;
    }
    if ((g_game_progress.parts_available[0] & ((u64)1 << part)) != 0) {
        return 1;
    }
    return 0;
}

/* Puts a custom part into the shop. The first time it is also marked new, unless its flags
 * (main_rel 0x14D6D8) have bit 29. */
/* @orig main_rel 0x000F83F0 */
void progress_make_part_available(s16 part) {
    s32 is_new = 0;
    u64 bit;

    if (progress_is_part_available(part) == 0 && !((u32)sel_get_part_flags(part) & 0x20000000u)) {
        is_new = 1;
    }
    if (part > 63) {
        bit = (u64)1 << (s16)(part - 64);
        g_game_progress.parts_available[1] |= bit;
        if (is_new == 1) {
            g_game_progress.parts_new[1] |= bit;
        }
    } else {
        bit = (u64)1 << part;
        g_game_progress.parts_available[0] |= bit;
        if (is_new == 1) {
            g_game_progress.parts_new[0] |= bit;
        }
    }
}

/* Clears the new mark of every custom part (only caller: customize.c). */
/* @orig main_rel 0x000F8580 */
void progress_clear_new_parts(void) {
    g_game_progress.parts_new[1] = 0;
    g_game_progress.parts_new[0] = 0;
}

/* Copies `src` encrypted into the save data `dst`: a new key is made from the time base (its 32
 * bits shuffled by 100 random swaps of a bit permutation), stored in src->crypt_key and used to
 * seed the byte encryption.
 * port: the bytes are those of the native GameProgress, so multi-byte fields (and crypt_key) are in
 * the port's byte order; a console save image would need its fields swapped first. */
/* @orig main_rel 0x000F85A0 */
static void progress_encrypt(GameProgress* src, u8* dst) {
    u8 perm[32];
    u32 tick;
    u32 value;
    u32 key;
    s32 i;

    tick = OSGetTick();
    value = (tick >> 14) + (tick << 18);
    g_rand_seed = value ^ PROGRESS_CRYPT_XOR;
    for (i = 0; i < 32; i++) {
        perm[i] = (u8)i;
    }
    for (i = 0; i < 100; i++) {
        u8 a = (u8)(progress_rand() % 32);
        u8 b = (u8)(progress_rand() % 32);
        u8 t = perm[a];

        perm[a] = perm[b];
        perm[b] = t;
    }
    key = 0;
    for (i = 0; i < 32; i++) {
        key += ((value & (1u << perm[i])) >> perm[i]) << i;
    }
    src->crypt_key = key;
    g_rand_seed = key ^ PROGRESS_CRYPT_XOR;
    progress_crypt_bytes((const u8*)src, dst);
}

/* Decrypts the save data `src` into `dst`. */
/* @orig main_rel 0x000F8918 */
static void progress_decrypt(const u8* src, GameProgress* dst) {
    u32 key;

    /* port: the key is read with memcpy (the save data is a byte image of GameProgress in the
     * port's native byte order, see progress_encrypt). */
    memcpy(&key, src + offsetof(GameProgress, crypt_key), sizeof(key));
    g_rand_seed = key ^ PROGRESS_CRYPT_XOR;
    progress_crypt_bytes(src, (u8*)dst);
}

/* New game (progress_reset): no AX course bought, none shown as new. */
/* @orig main_rel 0x000F89C0 */
static void progress_reset_ax_courses(void) {
    progress_clear_ax_courses();
    progress_clear_ax_course_marks();
}

/* Non-zero if AX course `course` (0: the last course of the AX cup, 1..5: courses 1..5) can be
 * selected. */
/* @orig main_rel 0x000F89E4 */
s32 progress_is_ax_course_unlocked(u8 course) { return (g_game_progress.ax_courses >> ((31u - course) & 31)) & 1; }

/* Clears GameProgress.ax_courses: the bought AX courses and their new marks. */
/* @orig main_rel 0x000F8A04 */
static void progress_clear_ax_courses(void) { g_game_progress.ax_courses = 0; }

/* New game (progress_reset): no AX course is sold in the shop. */
/* @orig main_rel 0x000F8A18 */
static void progress_reset_ax_courses_available(void) { progress_clear_ax_courses_available(); }

/* 1 if AX course `course` (0: the last course of the AX cup, 1..5: courses 1..5) is sold in the shop,
 * else 0. Callers: game.c (which courses a grand prix announces), the shop's secret code (customize.c) and
 * shop_item_is_available. */
/* @orig main_rel 0x000F8A38 */
s32 progress_is_ax_course_available(u8 course) {
    /* The bit for course n is 0x80000000 >> n, so shift right by 31 - n. */
    return (g_game_progress.ax_courses_available >> ((31u - course) & 31)) & 1;
}

/* Puts AX course `course` (0..5) into the shop. Callers: game.c (an unlock notice after a
 * grand prix) and the shop's secret code (customize.c). */
/* @orig main_rel 0x000F8A58 */
void progress_make_ax_course_available(u8 course) { g_game_progress.ax_courses_available |= progress_msb_bit(course); }

/* No AX course sold in the shop (only caller: progress_reset_ax_courses_available). */
/* @orig main_rel 0x000F8A7C */
static void progress_clear_ax_courses_available(void) { g_game_progress.ax_courses_available = 0; }

/* Stops showing AX courses 0..5 as new (progress_reset_ax_courses, shop_item_clear_all_new). */
/* @orig main_rel 0x000F8A90 */
static void progress_clear_ax_course_marks(void) {
    u8 i;

    for (i = 0; i < 6; i++) {
        progress_clear_ax_course_mark(i);
    }
}

/* The shop shows AX course `course` (0..5) as new: bit 0x80000000 >> (16 + course) of
 * GameProgress.ax_courses. Only caller: the shop's secret code (customize.c). */
/* @orig main_rel 0x000F8AD4 */
void progress_set_ax_course_mark(u8 course) { g_game_progress.ax_courses |= progress_msb_bit(course + 16u); }

/* Stops showing AX course `course` as new (shop_item_clear_new, progress_clear_ax_course_marks). */
/* @orig main_rel 0x000F8AFC */
static void progress_clear_ax_course_mark(u8 course) { g_game_progress.ax_courses &= ~progress_msb_bit(course + 16u); }

/* New game (progress_reset): no sound item sold or shown as new, no cover version bought.
 * The first call clears all of it; the three after it clear bits that are already 0. */
/* @orig main_rel 0x000F8B24 */
static void progress_reset_rewards(void) {
    progress_clear_rewards_and_bgm();
    progress_lock_default_bgm();
    progress_clear_default_rewards();
    progress_clear_default_reward_marks();
}

/* reward_flags = 1: only sound item 0 is sold in the shop and none is shown as new. Only caller:
 * pilotpoint_machine_get_init (pilotpoint.c). */
/* @orig main_rel 0x000F8B50 */
void progress_set_first_reward_only(void) { g_game_progress.reward_flags = 1; }

/* Clears the shop bits of every sound item (GameProgress.reward_flags) and every bought
 * cover version (bgm_unlocked). Only caller: progress_reset_rewards. */
/* @orig main_rel 0x000F8B64 */
static void progress_clear_rewards_and_bgm(void) {
    g_game_progress.reward_flags = 0;
    g_game_progress.bgm_unlocked = 0;
}

/* The original passes the masks 0x80000000 and 0x40000000 where reward indices are expected; with
 * the console's shift rules (progress_msb_bit) both calls clear bit 0 (reward 0). Kept as is. */
/* @orig main_rel 0x000F8B7C */
static void progress_clear_default_rewards(void) {
    progress_clear_reward(0x80000000u);
    progress_clear_reward(0x40000000u);
}

/* As progress_clear_default_rewards: both calls lock BGM 0 (bit 0). */
/* @orig main_rel 0x000F8BA8 */
static void progress_lock_default_bgm(void) {
    progress_lock_bgm(0x80000000u);
    progress_lock_bgm(0x40000000u);
}

/* Stops showing sound items 0 and 1 as new (progress_reset_rewards, shop_item_clear_all_new). */
/* @orig main_rel 0x000F8BD4 */
static void progress_clear_default_reward_marks(void) {
    progress_clear_reward_mark(0);
    progress_clear_reward_mark(1);
}

/* Puts sound item `reward` into the shop: bit (1 << 2 * reward). Callers: game.c (the sound
 * notice after a grand prix) and the shop's secret codes (customize.c). */
/* @orig main_rel 0x000F8C00 */
void progress_set_reward(u32 reward) { g_game_progress.reward_flags |= progress_msb_bit(31u - reward * 2u); }

/* Takes sound item `reward` out of the shop (only caller: progress_clear_default_rewards,
 * see there). */
/* @orig main_rel 0x000F8C28 */
static void progress_clear_reward(u32 reward) { g_game_progress.reward_flags &= ~progress_msb_bit(31u - reward * 2u); }

/* 1 if sound item `reward` is sold in the shop (bit 1 << 2 * reward), else 0. Callers: game.c,
 * the shop's secret codes (customize.c) and shop_item_is_available. */
/* @orig main_rel 0x000F8C50 */
u8 progress_has_reward(u32 reward) { return (u8)((g_game_progress.reward_flags >> ((reward * 2u) & 31)) & 1); }

/* The shop shows sound item `reward` as new: bit 1 << (2 * reward + 1). Only caller: the shop's
 * secret codes (customize.c). */
/* @orig main_rel 0x000F8C74 */
void progress_set_reward_mark(u32 reward) {
    g_game_progress.reward_flags |= progress_msb_bit(31u - (reward * 2u + 1u));
}

/* Stops showing sound item `reward` as new (shop_item_clear_new, progress_clear_default_reward_marks). */
/* @orig main_rel 0x000F8CA0 */
static void progress_clear_reward_mark(u32 reward) {
    g_game_progress.reward_flags &= ~progress_msb_bit(31u - (reward * 2u + 1u));
}

/* Takes the cover version `bgm` back (bit 1 << bgm). Only caller: progress_lock_default_bgm
 * (see there). */
/* @orig main_rel 0x000F8CCC */
static void progress_lock_bgm(u32 bgm) { g_game_progress.bgm_unlocked &= ~progress_msb_bit(31u - bgm); }

/* 1 if the cover version of `bgm` (0: Mute City's theme, 1: Big Blue's) was bought, else 0.
 * Callers: archive.c, live_camera.c, sel_static_disp.c, sel.c and shop_item_is_unlocked. */
/* @orig main_rel 0x000F8CF0 */
u8 progress_is_bgm_unlocked(u32 bgm) { return (u8)((g_game_progress.bgm_unlocked >> (bgm & 31)) & 1); }

/* The number of tickets (capped at PROGRESS_TICKETS_MAX first). */
/* @orig main_rel 0x000F8D10 */
u32 progress_get_tickets(void) {
    if (g_game_progress.tickets > PROGRESS_TICKETS_MAX) {
        g_game_progress.tickets = PROGRESS_TICKETS_MAX;
    }
    return g_game_progress.tickets;
}

/* Sets the ticket count, at most PROGRESS_TICKETS_MAX. Callers: game.c (the ticket notice after
 * a grand prix), pilotpoint.c (one ticket more) and the dev commands. */
/* @orig main_rel 0x000F8D38 */
void progress_set_tickets(u32 tickets) {
    if (tickets > PROGRESS_TICKETS_MAX) {
        tickets = PROGRESS_TICKETS_MAX;
    }
    g_game_progress.tickets = tickets;
}

/* ------------------------------------------------------------------------------------------------
 * Shop items
 * --------------------------------------------------------------------------------------------- */

/* The shop items (main_rel .rodata 0x6E38): id, type, price, param, course. */
static const ShopItem s_shop_items[SHOP_ITEM_NUM] = {
    {0, 0, 99, -1, -1},  {1, 0, 99, -1, -1},  {2, 0, 20, -1, -1},  {3, 0, 25, -1, -1},  {4, 0, 30, -1, -1},
    {5, 0, 35, -1, -1},  {6, 0, 40, -1, -1},  {7, 0, 50, -1, -1},  {8, 0, 60, -1, -1},  {9, 0, 70, -1, -1},
    {10, 1, 40, 36, -1}, {11, 1, 40, 31, -1}, {12, 1, 40, 32, -1}, {13, 1, 40, 33, -1}, {14, 1, 40, 34, -1},
    {15, 1, 40, 35, -1}, {16, 2, 25, 6, 1},   {17, 2, 25, 31, 16}, {18, 2, 25, 29, 26}, {19, 2, 25, 30, 8},
    {20, 2, 25, 23, 5},  {21, 2, 25, 4, 14},  {22, 2, 25, 8, 7},   {23, 2, 25, 14, 11}, {24, 2, 25, 26, 13},
    {25, 2, 25, 24, 3},  {26, 2, 25, 28, 15}, {27, 2, 25, 40, 10}, {28, 2, 25, 32, 29}, {29, 2, 25, 2, 9},
    {30, 2, 25, 5, 27},  {31, 2, 25, 1, 24},  {32, 2, 25, 33, 25}, {33, 2, 25, 34, 17}, {34, 2, 25, 13, 21},
    {35, 2, 25, 12, 28}, {36, 2, 25, 11, 36}, {37, 2, 25, 11, 31}, {38, 2, 25, 10, 32}, {39, 2, 25, 0, 33},
    {40, 2, 25, 9, 34},  {41, 2, 25, 7, 35},  {42, 3, 99, 1, -1},  {43, 3, 99, 4, -1},
};

/* The names of the item types per language (main_rel .rodata 0x6FF0). */
static const char* const s_shop_item_type_names[SHOP_ITEM_TYPE_NUM][SHOP_ITEM_LANG_NUM] = {
    /* clang-format off */
    /*  0 */ {"Story", "", "", "", "",
              "\x83X\x83g\x81[\x83\x8A\x81["},
    /*  1 */ {"Course", "", "", "", "",
              "\x83R\x81[\x83X"},
    /*  2 */ {"Ghost", "", "", "", "",
              "\x83S\x81[\x83X\x83g"},
    /*  3 */ {"Sound", "", "", "", "",
              "\x83T\x83" "E\x83\x93\x83h"},
    /* clang-format on */
};

/* The item names per language (main_rel .rodata 0x7050); "%s" is replaced by the course name
 * (SHOP_ITEM_COURSE, SHOP_ITEM_GHOST) or the venue name (SHOP_ITEM_SOUND), see shop_item_get_name. */
static const char* const s_shop_item_names[SHOP_ITEM_NUM][SHOP_ITEM_LANG_NUM] = {
    /* clang-format off */
    /*  0 */ {"Prologue Black Shadow's Disgrace", "", "", "", "",
              "\x83U\x83X\x83g\x81[\x83\x8A\x81[\x83I\x83u\x83L\x83\x83\x83v\x83"
              "e\x83\x93\x83t\x83@\x83\x8B\x83R\x83\x93 \x83v\x83\x8D\x83\x8D\x81[\x83O"},
    /*  1 */ {"Chapter 1 Captain Falcon Trains", "", "", "", "",
              "\x91\xE6" "1\x98" "b \x83L\x83\x83\x83v\x83"
              "e\x83\x93\x83t\x83@\x83\x8B\x83R\x83\x93\x82\xCC\x93\xC1\x8CP"},
    /*  2 */ {"Chapter 2 Goroh: The Vengeful Samurai", "", "", "", "",
              "\x91\xE6" "2\x98" "b \x95\x9C\x8FQ\x82\xCC\x83T\x83\x80\x83\x89\x83" "C\x83S\x83\x8D\x81["},
    /*  3 */ {"Chapter 3 High Stakes in Mute City", "", "", "", "",
              "\x91\xE6" "3\x98" "b \x83~\x83\x85\x81[\x83g\x83V\x83" "e\x83" "B\x82\xC5\x91\xE5\x8F\x9F\x95\x89!"},
    /*  4 */ {"Chapter 4 Challenge of the Bloody Chain", "", "", "", "",
              "\x91\xE6" "4\x98" "b \x89" "F\x92\x88\x96\x5C\x91\x96\x91\xB0\x82\xCC\x92\xA7\x90\xED"},
    /*  5 */ {"Chapter 5 Save Jody!", "", "", "", "",
              "\x91\xE6" "5\x98" "b \x83W\x83\x87\x83" "f\x83" "B\x82\xF0\x8B~\x82\xA6!"},
    /*  6 */ {"Chapter 6 Black Shadow's Trap", "", "", "", "",
              "\x91\xE6" "6\x98" "b \x83u\x83\x89\x83" "b\x83N\x83V\x83\x83\x83h\x81[\x82\xCC\xE3\xA9"},
    /*  7 */ {"Chapter 7 The F-ZERO Grand Prix", "", "", "", "",
              "\x91\xE6" "7\x98" "b F-ZERO\x83O\x83\x89\x83\x93\x83v\x83\x8A"},
    /*  8 */ {"Chapter 8 Secrets of the Champion Belt", "", "", "", "",
              "\x91\xE6" "8\x98" "b \x83`\x83\x83\x83\x93\x83s\x83I\x83\x93\x83x\x83\x8B\x83g\x82\xCC\x94\xE9\x96\xA7"},
    /*  9 */ {"Chapter 9 Finale: Enter the Creators", "", "", "", "",
              "\x91\xE6" "9\x98" "b \x91n\x91\xA2\x8E\xE5\x82\xC6\x82\xCC\x8D\xC5\x8FI\x8C\x88\x90\xED"},
    /* 10 */ {"AX Course %s", "", "", "", "",
              "AX\x83R\x81[\x83X %s"},
    /* 11 */ {"AX Course %s", "", "", "", "",
              "AX\x83R\x81[\x83X %s"},
    /* 12 */ {"AX Course %s", "", "", "", "",
              "AX\x83R\x81[\x83X %s"},
    /* 13 */ {"AX Course %s", "", "", "", "",
              "AX\x83R\x81[\x83X %s"},
    /* 14 */ {"AX Course %s", "", "", "", "",
              "AX\x83R\x81[\x83X %s"},
    /* 15 */ {"AX Course %s", "", "", "", "",
              "AX\x83R\x81[\x83X %s"},
    /* 16 */ {"Staff Ghost %s", "", "", "", "",
              "\x83X\x83^\x83" "b\x83t\x83S\x81[\x83X\x83g %s"},
    /* 17 */ {"Staff Ghost %s", "", "", "", "",
              "\x83X\x83^\x83" "b\x83t\x83S\x81[\x83X\x83g %s"},
    /* 18 */ {"Staff Ghost %s", "", "", "", "",
              "\x83X\x83^\x83" "b\x83t\x83S\x81[\x83X\x83g %s"},
    /* 19 */ {"Staff Ghost %s", "", "", "", "",
              "\x83X\x83^\x83" "b\x83t\x83S\x81[\x83X\x83g %s"},
    /* 20 */ {"Staff Ghost %s", "", "", "", "",
              "\x83X\x83^\x83" "b\x83t\x83S\x81[\x83X\x83g %s"},
    /* 21 */ {"Staff Ghost %s", "", "", "", "",
              "\x83X\x83^\x83" "b\x83t\x83S\x81[\x83X\x83g %s"},
    /* 22 */ {"Staff Ghost %s", "", "", "", "",
              "\x83X\x83^\x83" "b\x83t\x83S\x81[\x83X\x83g %s"},
    /* 23 */ {"Staff Ghost %s", "", "", "", "",
              "\x83X\x83^\x83" "b\x83t\x83S\x81[\x83X\x83g %s"},
    /* 24 */ {"Staff Ghost %s", "", "", "", "",
              "\x83X\x83^\x83" "b\x83t\x83S\x81[\x83X\x83g %s"},
    /* 25 */ {"Staff Ghost %s", "", "", "", "",
              "\x83X\x83^\x83" "b\x83t\x83S\x81[\x83X\x83g %s"},
    /* 26 */ {"Staff Ghost %s", "", "", "", "",
              "\x83X\x83^\x83" "b\x83t\x83S\x81[\x83X\x83g %s"},
    /* 27 */ {"Staff Ghost %s", "", "", "", "",
              "\x83X\x83^\x83" "b\x83t\x83S\x81[\x83X\x83g %s"},
    /* 28 */ {"Staff Ghost %s", "", "", "", "",
              "\x83X\x83^\x83" "b\x83t\x83S\x81[\x83X\x83g %s"},
    /* 29 */ {"Staff Ghost %s", "", "", "", "",
              "\x83X\x83^\x83" "b\x83t\x83S\x81[\x83X\x83g %s"},
    /* 30 */ {"Staff Ghost %s", "", "", "", "",
              "\x83X\x83^\x83" "b\x83t\x83S\x81[\x83X\x83g %s"},
    /* 31 */ {"Staff Ghost %s", "", "", "", "",
              "\x83X\x83^\x83" "b\x83t\x83S\x81[\x83X\x83g %s"},
    /* 32 */ {"Staff Ghost %s", "", "", "", "",
              "\x83X\x83^\x83" "b\x83t\x83S\x81[\x83X\x83g %s"},
    /* 33 */ {"Staff Ghost %s", "", "", "", "",
              "\x83X\x83^\x83" "b\x83t\x83S\x81[\x83X\x83g %s"},
    /* 34 */ {"Staff Ghost %s", "", "", "", "",
              "\x83X\x83^\x83" "b\x83t\x83S\x81[\x83X\x83g %s"},
    /* 35 */ {"Staff Ghost %s", "", "", "", "",
              "\x83X\x83^\x83" "b\x83t\x83S\x81[\x83X\x83g %s"},
    /* 36 */ {"Staff Ghost %s", "", "", "", "",
              "\x83X\x83^\x83" "b\x83t\x83S\x81[\x83X\x83g %s"},
    /* 37 */ {"Staff Ghost %s", "", "", "", "",
              "\x83X\x83^\x83" "b\x83t\x83S\x81[\x83X\x83g %s"},
    /* 38 */ {"Staff Ghost %s", "", "", "", "",
              "\x83X\x83^\x83" "b\x83t\x83S\x81[\x83X\x83g %s"},
    /* 39 */ {"Staff Ghost %s", "", "", "", "",
              "\x83X\x83^\x83" "b\x83t\x83S\x81[\x83X\x83g %s"},
    /* 40 */ {"Staff Ghost %s", "", "", "", "",
              "\x83X\x83^\x83" "b\x83t\x83S\x81[\x83X\x83g %s"},
    /* 41 */ {"Staff Ghost %s", "", "", "", "",
              "\x83X\x83^\x83" "b\x83t\x83S\x81[\x83X\x83g %s"},
    /* 42 */ {"Sounds of %s", "", "", "", "",
              "%s\x82\xCC\x83T\x83" "E\x83\x93\x83h"},
    /* 43 */ {"Sounds of %s", "", "", "", "",
              "%s\x82\xCC\x83T\x83" "E\x83\x93\x83h"},
    /* clang-format on */
};

/* Copies shop item `index`.
 * port: the original copies the whole item table into a local array first (an initialised local
 * array in the source); the copy is left out. */
/* @orig main_rel 0x000F8D5C */
void shop_item_get(s16 index, ShopItem* out) { mem_copy_fast(out, &s_shop_items[index], sizeof(ShopItem)); }

/* Copies the name of item type `type` in language `lang` to `out`. */
/* @orig main_rel 0x000F8DC4 */
void shop_item_get_type_name(s16 type, s16 lang, char* out) { strcpy(out, s_shop_item_type_names[type][lang]); }

/* Writes the name of shop item `index` in language `lang` to `out` and returns `out`. */
/* @orig main_rel 0x000F8E30 */
char* shop_item_get_name(s16 index, s16 lang, char* out) {
    ShopItem item;

    shop_item_get(index, &item);
    switch (item.type) {
        case SHOP_ITEM_COURSE:
            sprintf(out, s_shop_item_names[index][lang], g_course_names[item.param][lang]);
            break;
        case SHOP_ITEM_GHOST:
            sprintf(out, s_shop_item_names[index][lang], g_course_names[item.course][lang]);
            break;
        case SHOP_ITEM_SOUND:
            if (lang == SHOP_ITEM_LANG_JAPANESE) {
                sprintf(out, s_shop_item_names[index][lang], g_bg_venue_names_jp[item.param]);
            } else {
                sprintf(out, s_shop_item_names[index][lang], g_bg_venue_names[item.param]);
            }
            break;
        default:
            strcpy(out, s_shop_item_names[index][lang]);
            break;
    }
    return out;
}

/* The index of the n-th item (0-based) of type `type`; -1 if there is none (inlined in the
 * original). */
static s16 shop_item_find_nth(s16 type, s16 n) {
    ShopItem item;
    s16 count = 0;
    s16 i;

    for (i = 0; i < SHOP_ITEM_NUM; i++) {
        shop_item_get(i, &item);
        if (item.type == type) {
            if (count == n) {
                return i;
            }
            count++;
        }
    }
    return -1;
}

/* The rank of shop item `index`: its position among the items of its type (inlined in the
 * original). Like the original it never returns for an index that is not an item. */
static s16 shop_item_get_rank(s16 index) {
    ShopItem item;
    s16 rank;

    shop_item_get(index, &item);
    for (rank = 0; shop_item_find_nth(item.type, rank) != index; rank++) {
    }
    return rank;
}

/* AX course mark (the shop shows the course as new), sound item flags and purchases (inlined in the
 * original, no functions of their own). */
static inline u8 progress_is_ax_course_marked(u8 course) {
    return (u8)((g_game_progress.ax_courses >> ((31u - (course + 16u)) & 31)) & 1);
}

/* Buys AX course `course`: bit 0x80000000 >> course of GameProgress.ax_courses (shop_item_unlock). */
static inline void progress_unlock_ax_course(u8 course) { g_game_progress.ax_courses |= progress_msb_bit(course); }

/* 1 if the shop shows sound item `reward` as new (bit 1 << (2 * reward + 1)), else 0
 * (shop_item_is_new). */
static inline u8 progress_is_reward_marked(u32 reward) {
    return (u8)((g_game_progress.reward_flags >> ((reward * 2u + 1u) & 31)) & 1);
}

/* Buys the cover version `bgm`: bit 1 << bgm of GameProgress.bgm_unlocked (shop_item_unlock). */
static inline void progress_unlock_bgm(u32 bgm) { g_game_progress.bgm_unlocked |= progress_msb_bit(31u - bgm); }

/* Non-zero if shop item `index` was bought (story chapters: unlocked on difficulty 0). */
/* @orig main_rel 0x000F9028 */
s32 shop_item_is_unlocked(s16 index) {
    ShopItem item;
    s32 unlocked = 0;
    s16 rank;

    shop_item_get(index, &item);
    rank = shop_item_get_rank(index);
    switch (item.type) {
        case SHOP_ITEM_STORY:
            unlocked = progress_is_story_chapter_unlocked(0, (u8)rank);
            break;
        case SHOP_ITEM_COURSE:
            unlocked = progress_is_ax_course_unlocked((u8)rank) != 0;
            break;
        case SHOP_ITEM_GHOST:
            unlocked = ghost_staff_is_bought(item.course) != 0;
            break;
        case SHOP_ITEM_SOUND:
            unlocked = progress_is_bgm_unlocked((u32)rank) != 0;
            break;
    }
    return unlocked;
}

/* Non-zero if shop item `index` is sold in the shop. */
/* @orig main_rel 0x000F9244 */
s32 shop_item_is_available(s16 index) {
    ShopItem item;
    s32 available = 0;
    s16 rank;

    shop_item_get(index, &item);
    rank = shop_item_get_rank(index);
    switch (item.type) {
        case SHOP_ITEM_STORY:
            available = progress_is_story_chapter_available((u8)rank) != 0;
            break;
        case SHOP_ITEM_COURSE:
            available = progress_is_ax_course_available((u8)rank) != 0;
            break;
        case SHOP_ITEM_GHOST:
            available = ghost_staff_is_available(item.course) != 0;
            break;
        case SHOP_ITEM_SOUND:
            available = progress_has_reward((u32)rank) != 0;
            break;
    }
    return available;
}

/* Marks shop item `index` as bought. */
/* @orig main_rel 0x000F946C */
void shop_item_unlock(s16 index) {
    ShopItem item;
    s16 rank;

    shop_item_get(index, &item);
    rank = shop_item_get_rank(index);
    switch (item.type) {
        case SHOP_ITEM_STORY:
            progress_unlock_story_chapter(0, (u8)rank);
            break;
        case SHOP_ITEM_COURSE:
            progress_unlock_ax_course((u8)rank);
            break;
        case SHOP_ITEM_GHOST:
            ghost_staff_set_bought(item.course);
            break;
        case SHOP_ITEM_SOUND:
            progress_unlock_bgm((u32)rank);
            break;
    }
}

/* Non-zero if the shop shows item `index` as new. */
/* @orig main_rel 0x000F965C */
s32 shop_item_is_new(s16 index) {
    ShopItem item;
    s32 is_new = 0;
    s16 rank;

    shop_item_get(index, &item);
    rank = shop_item_get_rank(index);
    switch (item.type) {
        case SHOP_ITEM_STORY:
            is_new = progress_is_story_chapter_new((u8)rank) != 0;
            break;
        case SHOP_ITEM_COURSE:
            is_new = progress_is_ax_course_marked((u8)rank) != 0;
            break;
        case SHOP_ITEM_GHOST:
            is_new = ghost_staff_is_seen(item.course) == 0;
            break;
        case SHOP_ITEM_SOUND:
            is_new = progress_is_reward_marked((u32)rank) != 0;
            break;
    }
    return is_new;
}

/* Stops showing shop item `index` as new. */
/* @orig main_rel 0x000F9888 */
void shop_item_clear_new(s16 index) {
    ShopItem item;
    s16 rank;

    shop_item_get(index, &item);
    rank = shop_item_get_rank(index);
    switch (item.type) {
        case SHOP_ITEM_STORY:
            progress_clear_story_chapter_new((u8)rank);
            break;
        case SHOP_ITEM_COURSE:
            progress_clear_ax_course_mark((u8)rank);
            break;
        case SHOP_ITEM_GHOST:
            ghost_staff_set_seen(item.course);
            break;
        case SHOP_ITEM_SOUND:
            progress_clear_reward_mark((u32)rank);
            break;
    }
}

/* Stops showing any shop item as new: clears the "new" bits of the story chapters, AX courses and
 * sound items and marks every staff ghost that is sold as seen. */
/* @orig main_rel 0x000F9A80 */
void shop_item_clear_all_new(void) {
    ShopItem item;
    s16 i;

    progress_clear_story_new();
    progress_clear_ax_course_marks();
    progress_clear_default_reward_marks();
    for (i = 0; i < SHOP_ITEM_NUM; i++) {
        shop_item_get(i, &item);
        /* (the original also computes the item's rank here, shop_item_get_rank, without using it) */
        if (item.type == SHOP_ITEM_GHOST && ghost_staff_is_available(item.course) != 0) {
            ghost_staff_set_seen(item.course);
        }
    }
}

/* ------------------------------------------------------------------------------------------------
 * Story mode progress
 * --------------------------------------------------------------------------------------------- */

/* 0x8000 >> n with the PowerPC sraw rule: only the low 6 bits of n count and 32..63 give 0. */
static inline u32 progress_story_bit(u32 n) {
    n &= 63;
    return n < 32 ? 0x8000u >> n : 0;
}

/* New game (progress_reset): no story chapter can be played on any of the three difficulties. */
/* @orig main_rel 0x000F9C6C */
static void progress_reset_story_unlocked(void) {
    progress_clear_story_unlocked(0);
    progress_clear_story_unlocked(1);
    progress_clear_story_unlocked(2);
}

/* Non-zero if story chapter `chapter` can be played on difficulty `difficulty`. */
/* @orig main_rel 0x000F9CA0 */
s32 progress_is_story_chapter_unlocked(u8 difficulty, u8 chapter) {
    return g_game_progress.story[difficulty].chapters_unlocked & progress_story_bit(chapter);
}

/* Story chapter `chapter` can be played on difficulty `difficulty`. Callers: the story module, progress_reset
 * (the prologue on difficulty 0), shop_item_unlock and the dev commands. */
/* @orig main_rel 0x000F9CD0 */
void progress_unlock_story_chapter(u8 difficulty, u8 chapter) {
    g_game_progress.story[difficulty].chapters_unlocked |= (u16)progress_story_bit(chapter);
}

/* No chapter of difficulty `difficulty` can be played (progress_reset_story_unlocked: 0, 1 and 2). */
/* @orig main_rel 0x000F9D04 */
static void progress_clear_story_unlocked(u8 difficulty) { g_game_progress.story[difficulty].chapters_unlocked = 0; }

/* New game (progress_reset): no story chapter sold in the shop. */
/* @orig main_rel 0x000F9D24 */
static void progress_reset_story_available(void) { progress_clear_story_available(); }

/* Non-zero if story chapter `chapter` is sold in the shop. */
/* @orig main_rel 0x000F9D44 */
s32 progress_is_story_chapter_available(u8 chapter) {
    return g_game_progress.story[0].chapters_available & progress_story_bit(chapter);
}

/* Puts story chapter `chapter` into the shop. Only caller: game.c (the story notice after a
 * grand prix). */
/* @orig main_rel 0x000F9D68 */
void progress_make_story_chapter_available(u8 chapter) {
    g_game_progress.story[0].chapters_available |= (u16)progress_story_bit(chapter);
}

/* No story chapter sold in the shop (only caller: progress_reset_story_available). */
/* @orig main_rel 0x000F9D90 */
static void progress_clear_story_available(void) { g_game_progress.story[0].chapters_available = 0; }

/* New game (progress_reset): no story chapter shown as new. */
/* @orig main_rel 0x000F9DA4 */
static void progress_reset_story_new(void) { progress_clear_story_new(); }

/* Non-zero if the shop shows story chapter `chapter` as new (shop_item_is_new). */
/* @orig main_rel 0x000F9DC4 */
static s32 progress_is_story_chapter_new(u8 chapter) {
    return g_game_progress.story[0].chapters_new & progress_story_bit(chapter);
}

/* The shop shows story chapter `chapter` as new. Only caller: game.c (the story notice after a grand
 * prix, right after it puts the chapter into the shop). */
/* @orig main_rel 0x000F9DE8 */
void progress_set_story_chapter_new(u8 chapter) {
    g_game_progress.story[0].chapters_new |= (u16)progress_story_bit(chapter);
}

/* Stops showing story chapter `chapter` as new (shop_item_clear_new). */
/* @orig main_rel 0x000F9E10 */
static void progress_clear_story_chapter_new(u8 chapter) {
    g_game_progress.story[0].chapters_new &= (u16)~progress_story_bit(chapter);
}

/* Stops showing any story chapter as new (progress_reset_story_new, shop_item_clear_all_new). */
/* @orig main_rel 0x000F9E38 */
static void progress_clear_story_new(void) { g_game_progress.story[0].chapters_new = 0; }

/* New game (progress_reset): no chapter cleared and no best time on any of the three
 * difficulties. */
/* @orig main_rel 0x000F9E4C */
static void progress_reset_story_cleared(void) {
    progress_clear_story_cleared(0);
    progress_clear_story_cleared(1);
    progress_clear_story_cleared(2);
}

/* Non-zero if story chapter `chapter` was cleared on difficulty `difficulty`. */
/* @orig main_rel 0x000F9E80 */
s32 progress_is_story_chapter_cleared(u8 difficulty, u8 chapter) {
    return g_game_progress.story[difficulty].chapters_cleared & progress_story_bit(chapter);
}

/* Story chapter `chapter` was cleared on difficulty `difficulty`. Callers: the story module and
 * the dev commands. */
/* @orig main_rel 0x000F9EB0 */
void progress_set_story_chapter_cleared(u8 difficulty, u8 chapter) {
    g_game_progress.story[difficulty].chapters_cleared |= (u16)progress_story_bit(chapter);
}

/* Clears the cleared chapters of difficulty `difficulty` and their data. */
/* @orig main_rel 0x000F9EE4 */
static void progress_clear_story_cleared(u8 difficulty) {
    ProgressStory* story = &g_game_progress.story[difficulty];

    story->chapters_cleared = 0;
    mem_set_fast(story->best_times_bytes, 0, sizeof(story->best_times_bytes));
}

/* ------------------------------------------------------------------------------------------------
 * Grand prix progress
 * --------------------------------------------------------------------------------------------- */

/* Sets bit pilot * 100 + difficulty * 20 + cup * 4 + course of GameProgress.pilot_course_flags (game.c
 * main_rel 0x3B11C: the player's machine, the grand prix difficulty, the cup (0-based) and the course
 * in the cup, after a race of mode 1). Arguments out of range (pilot >= MAIN_PILOT_NUM, difficulty >=
 * 4, cup >= 5, course >= 5) are ignored. As in the original the cup stride is 4 although `course` may
 * be 4, so course 4 of a cup shares its bit with course 0 of the next cup. */
/* @orig main_rel 0x000F9F2C */
void progress_set_pilot_course_flag(u8 pilot, u8 difficulty, u8 cup, u8 course) {
    s32 bit;

    if (pilot >= MAIN_PILOT_NUM) {
        return;
    }
    if (difficulty >= PROGRESS_GP_DIFFICULTY_NUM) {
        return;
    }
    if (cup >= 5) {
        return;
    }
    if (course >= 5) {
        return;
    }
    bit = pilot * 100 + difficulty * 20 + cup * 4 + course;
    g_game_progress.pilot_course_flags[bit / 8] |= (u8)(1 << (bit % 8));
}

/* Unlocks the Master difficulty (stcoli main_rel 0x2CBAC); the first time also sets the notice
 * bit. */
/* @orig main_rel 0x000F9FB4 */
void progress_unlock_master_class(void) {
    if (!(s_progress_extra->master_class & PROGRESS_UNLOCK_DONE)) {
        s_progress_extra->master_class |= PROGRESS_UNLOCK_NOTICE;
    }
    s_progress_extra->master_class |= PROGRESS_UNLOCK_DONE;
}

/* Non-zero if the Master difficulty is unlocked. Callers: game.c and the sel module. */
/* @orig main_rel 0x000F9FEC */
s32 progress_is_master_class_unlocked(void) { return s_progress_extra->master_class & PROGRESS_UNLOCK_DONE; }

/* Non-zero while the Master difficulty announcement is still to be shown (interview and
 * winning modules). */
/* @orig main_rel 0x000FA004 */
s32 progress_has_master_class_notice(void) { return s_progress_extra->master_class & PROGRESS_UNLOCK_NOTICE; }

/* Callers: the interview and winning modules (when they take the announcement over to show
 * it) and the dev commands. */
/* @orig main_rel 0x000FA01C */
void progress_clear_master_class_notice(void) { s_progress_extra->master_class &= (u8)~PROGRESS_UNLOCK_NOTICE; }

/* Unlocks the Diamond Cup (stcoli main_rel 0x2CBAC); the first time also sets the notice bit. */
/* @orig main_rel 0x000FA038 */
void progress_unlock_diamond_cup(void) {
    if (!(s_progress_extra->diamond_cup & PROGRESS_UNLOCK_DONE)) {
        s_progress_extra->diamond_cup |= PROGRESS_UNLOCK_NOTICE;
    }
    s_progress_extra->diamond_cup |= PROGRESS_UNLOCK_DONE;
}

/* Non-zero if the Diamond Cup is unlocked. Callers: game.c and the sel module. */
/* @orig main_rel 0x000FA070 */
s32 progress_is_diamond_cup_unlocked(void) { return s_progress_extra->diamond_cup & PROGRESS_UNLOCK_DONE; }

/* Non-zero while the Diamond Cup announcement is still to be shown (interview and winning
 * modules). */
/* @orig main_rel 0x000FA088 */
s32 progress_has_diamond_cup_notice(void) { return s_progress_extra->diamond_cup & PROGRESS_UNLOCK_NOTICE; }

/* Callers: the interview and winning modules (when they take the announcement over to show
 * it) and the dev commands. */
/* @orig main_rel 0x000FA0A0 */
void progress_clear_diamond_cup_notice(void) { s_progress_extra->diamond_cup &= (u8)~PROGRESS_UNLOCK_NOTICE; }

/* The AX cup can be chosen (select module): all_courses == 1: AX courses 1..5 were all bought;
 * otherwise: at least one of AX courses 0..5 was bought. */
/* @orig main_rel 0x000FA0BC */
s32 progress_is_ax_cup_available(s32 all_courses) {
    s16 i;

    if (all_courses == 1) {
        for (i = 1; i < 6; i++) {
            if (progress_is_ax_course_unlocked((u8)i) == 0) {
                return 0;
            }
        }
        return 1;
    }
    for (i = 0; i < 6; i++) {
        if (progress_is_ax_course_unlocked((u8)i) != 0) {
            return 1;
        }
    }
    return 0;
}

/* 1 << n with the PowerPC slw rule: only the low 6 bits of n count and 32..63 give 0. */
static inline u32 progress_lsb_bit(u32 n) {
    n &= 63;
    return n < 32 ? 1u << n : 0;
}

/* Marks grand prix cup `cup` (0-based) as won on difficulty `difficulty` (stcoli main_rel
 * 0x2CBAC). */
/* @orig main_rel 0x000FA154 */
void progress_set_cup_cleared(u8 difficulty, u8 cup) {
    s_progress_extra->cups_cleared[difficulty] |= (u8)progress_lsb_bit(cup);
}

/* Non-zero if grand prix cup `cup` (0-based) was won on difficulty `difficulty`. Callers:
 * game.c and the sel module. */
/* @orig main_rel 0x000FA180 */
s32 progress_is_cup_cleared(u8 difficulty, u8 cup) {
    return s_progress_extra->cups_cleared[difficulty] & progress_lsb_bit(cup);
}

/* ------------------------------------------------------------------------------------------------
 * Default time attack records, camera view, interview flags, captions and ending movies (the last
 * functions of the progress file; bg_cas.c starts at main_rel 0xFA6C0)
 * --------------------------------------------------------------------------------------------- */

/* g_language value of Japanese. */
#define PROGRESS_LANG_JAPANESE 5

/* The machines of the ten entries of a default ranking (main_rel .data 0x3ECF0, the second half of
 * the dtk object lbl_1_data_3ECE0). */
static const u8 s_record_default_machines[PROGRESS_RECORD_RANK_NUM] = {6, 4, 5, 2, 1, 25, 20, 19, 22, 21};

/* Their pilots' names in Japanese (main_rel .data 0x3EDC0; the strings 0x3ECFC..0x3EDAC). */
static const char* const s_record_default_names_jp[PROGRESS_RECORD_RANK_NUM] = {
    /* clang-format off */
    "\x82" "b.\x83t\x83@\x83\x8B\x83R\x83\x93\x81@",                      /* C.Falcon */
    "\x83T\x83\x80\x83\x89\x83" "C\x81@\x83S\x83\x8D\x81[",                /* Samurai Goroh */
    "\x83s\x83R\x81@\x81@\x81@\x81@\x81@\x81@",                         /* Pico */
    "\x83X\x83`\x83\x85\x83\x8F\x81[\x83g\x81@\x81@",                   /* Stewart */
    "\x83W\x83\x87\x83" "f\x83" "B\x81@\x81@\x81@\x81@",                /* Jody */
    "\x83W\x83\x87\x83\x93\x81@\x83^\x83i\x83J\x81@",                   /* John Tanaka */
    "\x83~\x83Z\x83X\x81@\x83" "A\x83\x8D\x81[\x81@",                   /* Mrs. Arrow */
    "\x83X\x81[\x83p\x81[\x81@\x83" "A\x83\x8D\x81[",                   /* Super Arrow */
    "\x83j\x81[\x83\x8B\x83Z\x83\x93\x81@\x81@\x81@",                   /* Neelsen */
    "\x83S\x83}\x81[\x81\x95\x83V\x83I\x81[\x81@",                      /* Gomar & Shioh */
    /* clang-format on */
};

/* ... and in full-width capitals for the other languages (main_rel .data 0x3EEA4, followed by a zero
 * word; the strings 0x3EDE8..0x3EE90). */
static const char* const s_record_default_names[PROGRESS_RECORD_RANK_NUM] = {
    /* clang-format off */
    "\x82" "b.\x82" "e\x82`\x82k\x82" "b\x82n\x82m",                    /* C.FALCON */
    "\x82" "f\x82n\x82q\x82n\x82g\x81@\x81@\x81@",                      /* GOROH */
    "\x82o\x82h\x82" "b\x82n\x81@\x81@\x81@\x81@",                      /* PICO */
    "\x82r\x82s\x82" "d\x82v\x82`\x82q\x82s\x81@",                      /* STEWART */
    "\x82i\x82n\x82" "c\x82x\x81@\x81@\x81@\x81@",                      /* JODY */
    "\x82s\x82`\x82m\x82`\x82j\x82`\x81@\x81@",                         /* TANAKA */
    "\x82l.\x82`\x82q\x82q\x82n\x82v\x81@",                             /* M.ARROW */
    "\x82r.\x82`\x82q\x82q\x82n\x82v\x81@",                             /* S.ARROW */
    "\x82m\x82" "d\x82" "d\x82k\x82r\x82" "d\x82m\x81@",                /* NEELSEN */
    "\x82" "f\x81\x95\x82r\x81@\x81@\x81@\x81@\x81@",                   /* G&S */
    /* clang-format on */
};

/* port: main_rel .data 0x3E910..0x3E9AF holds the printf formats of a debug dump of the progress
 * whose code is not in the program ("[Car   ]%s\n", "Num %d\n", "[C_Shop]%s\n", "[Parts ]%s\n",
 * "[P_Shop]%s\n", "[Course ...]%d\n", "[CourseShop]%d\n", "[Music ...]%d\n", "[Music Shop]%d\n",
 * "[GhostShop%2d]%d\n", "[Ghost ...%2d]%d\n"); nothing reads them, so they are not reproduced. */

/* The ending movie of the pilot can be watched (profile module). */
/* @orig main_rel 0x000FA1A8 */
s32 progress_is_ending_movie_unlocked(s16 pilot) { return progress_get_ending_movie(pilot) != 0; }

/* Fills in the default record of course `course` (0..5) of cup `cup` (progress_reset; the sel module's
 * record screen when the player resets one): ten entries one second apart, starting at 4x (time) and
 * 1.5x (best_lap) the staff ghost time of the course (main_rel 0xF2740; minutes and seconds scaled
 * separately, the milliseconds dropped). */
/* @orig main_rel 0x000FA1D8 */
void progress_init_record(u32 cup, u32 course, ProgressRecord* record) {
    ProgressRecordEntry* entry;
    u32 staff_time;
    u32 min;
    u32 sec;
    u32 time_min;
    u32 time_sec;
    u32 time2_min;
    u32 time2_sec;
    u32 time_hi;
    u32 time2_hi;
    s32 i;

    /* The staff ghost time's minutes and seconds, each scaled on its own: 4x, and 1.5x rounded down. */
    staff_time = ghost_get_staff_time(cup, course);
    min = (staff_time >> 20) & 0xFF;
    sec = (staff_time >> 12) & 0xFF;
    time2_min = (u32)(min * 1.5);
    time2_sec = (u32)(sec * 1.5);
    time_min = min * 4;
    time_sec = sec * 4;
    /* carry whole minutes out of the seconds (the original checks 5 and 3 times, unrolled) */
    for (i = 0; i < 5; i++) {
        if (time_sec >= 60) {
            time_sec -= 60;
            time_min++;
        }
    }
    for (i = 0; i < 3; i++) {
        if (time2_sec >= 60) {
            time2_sec -= 60;
            time2_min++;
        }
    }

    /* The top speed run and the lap record: none yet (top speed 0, lap time PROGRESS_TIME_MAX),
     * machine and face 6, slider 50, no custom parts. */
    record->max_speed = 0;
    record->max_speed_machine = 6;
    record->max_speed_slider = 50;
    record->max_speed_face = 6;
    record->max_speed_parts[0] = 0xFF;
    record->max_speed_parts[1] = 0xFF;
    record->max_speed_parts[2] = 0xFF;
    record->unk_163 = 1;
    record->lap_record.time = PROGRESS_TIME_MAX;
    record->lap_record.max_speed = 0;
    record->lap_record.best_lap = 0;
    record->lap_record.machine = 6;
    record->lap_record.slider = 50;
    record->lap_record.face = 6;
    record->lap_record.parts[0] = 0xFF;
    record->lap_record.parts[1] = 0xFF;
    record->lap_record.parts[2] = 0xFF;

    time_hi = time_min << 20;
    time2_hi = time2_min << 20;
    for (i = 0; i < PROGRESS_RECORD_RANK_NUM; i++) {
        entry = &record->ranking[i];
        entry->time = time_hi | (time_sec << 12);
        entry->best_lap = time2_hi | (time2_sec << 12);
        entry->machine = s_record_default_machines[i];
        entry->max_speed = 0;
        entry->slider = 50;
        entry->face = s_record_default_machines[i];
        entry->parts[0] = 0xFF;
        entry->parts[1] = 0xFF;
        entry->parts[2] = 0xFF;
        if (g_language == PROGRESS_LANG_JAPANESE) {
            strncpy(entry->name, s_record_default_names_jp[i], PROGRESS_RECORD_NAME_LEN);
        } else {
            strncpy(entry->name, s_record_default_names[i], PROGRESS_RECORD_NAME_LEN);
        }
        time_sec++;
        if (time_sec >= 60) {
            time_hi += 1u << 20;
            time_sec -= 60;
        }
        time2_sec++;
        if (time2_sec >= 60) {
            time2_hi += 1u << 20;
            time2_sec -= 60;
        }
    }
}

/* Remembers the race camera view the player chose (camera.c main_rel 0x90E0, one screen); in a race
 * (MD_GAME) not when bit 11 (0x800) of the race set-up's flags is set. */
/* @orig main_rel 0x000FA450 */
void progress_set_camera_mode(s16 mode) {
    GameSettings settings;

    if (g_game_mode == MD_GAME) {
        game_get_settings(&settings);
        if (!(settings.flags & 0x800)) {
            s_progress_extra->camera_mode = (u8)mode;
        }
    } else {
        s_progress_extra->camera_mode = (u8)mode;
    }
}

/* The race camera view the player chose last; camera.c starts a one-screen race that is not
 * a replay with it. */
/* @orig main_rel 0x000FA4C0 */
u8 progress_get_camera_mode(void) { return s_progress_extra->camera_mode; }

/* New game (progress_reset): every pilot's interview flags cleared. */
/* @orig main_rel 0x000FA4D4 */
static void progress_clear_interview_flags(void) {
    s16 i;

    for (i = 0; i < MAIN_PILOT_NUM; i++) {
        s_progress_extra->interview_flags[i] = 0;
    }
}

/* Sets bit `bit` of the interview flags of `pilot` (interview module). */
/* @orig main_rel 0x000FA5A8 */
void progress_set_interview_flag(s16 pilot, u8 bit) {
    if (pilot < MAIN_PILOT_NUM) {
        s_progress_extra->interview_flags[pilot] |= (u16)progress_lsb_bit(bit);
    }
}

/* Non-zero if bit `bit` of the interview flags of `pilot` is set (0 for a pilot number out
 * of range). Only caller: the interview module. */
/* @orig main_rel 0x000FA5E0 */
s32 progress_get_interview_flag(s16 pilot, u8 bit) {
    if (pilot >= MAIN_PILOT_NUM) {
        return 0;
    }
    return s_progress_extra->interview_flags[pilot] & progress_lsb_bit(bit);
}

/* New game (progress_reset): the caption option off. */
/* @orig main_rel 0x000FA61C */
static void progress_clear_captions(void) { s_progress_extra->captions &= (u8)~PROGRESS_CAPTIONS_ON; }

/* Non-zero if the caption option is on. Callers: the interview module, the replay memory card
 * screen (rep_memcard.c), the movie module and the dev commands. */
/* @orig main_rel 0x000FA638 */
s32 progress_get_captions(void) { return s_progress_extra->captions & PROGRESS_CAPTIONS_ON; }

/* Switches the caption option (interview and movie modules, on a button press). */
/* @orig main_rel 0x000FA650 */
void progress_toggle_captions(void) {
    if (s_progress_extra->captions & PROGRESS_CAPTIONS_ON) {
        s_progress_extra->captions &= (u8)~PROGRESS_CAPTIONS_ON;
    } else {
        s_progress_extra->captions |= PROGRESS_CAPTIONS_ON;
    }
}

/* Unlocks the ending movie of `pilot` (stcoli main_rel 0x2CBAC, after a Master class grand prix). */
/* @orig main_rel 0x000FA67C */
void progress_unlock_ending_movie(s32 pilot) {
    if (pilot < MAIN_PILOT_NUM) {
        s_progress_extra->ending_movie[pilot] = 1;
    }
}

/* 1 once a Master class grand prix was won with `pilot`, else 0 (also for a pilot number out
 * of range). Only caller: progress_is_ending_movie_unlocked. */
/* @orig main_rel 0x000FA69C */
u8 progress_get_ending_movie(s32 pilot) {
    if (pilot >= MAIN_PILOT_NUM) {
        return 0;
    }
    return s_progress_extra->ending_movie[pilot];
}
