/* bg_common.c - what the stage backgrounds share (main.rel 0x102FD0-0x106EB0): spot lights, the sun with its
 * lens flare, the rain, the "noise" warp, the start gate panels and the screen that flies in front of the
 * camera during the start countdown with a JPEG movie streamed from ARAM ("compo"). See bg_common.h. */
/* Subsystem document: docs/game/courses.md */
/* clang-format off */
#include "game.h"
#include "main/bg_common.h"
#include "main/_prolog.h"
#include "main/bg_aur.h"
#include "main/car.h"
#include "main/effect.h"
#include "main/font.h"
#include "main/game_c.h"
#include "main/light.h"
#include "main/load.h"
#include "main/prog.h"
#include "main/reset.h"
#include "main/sound.h"
#include "main/stcoli.h"
#include "dol/avdisp.h"
#include "dol/avsystem.h"
#include "dol/gxutil.h"
#include "dol/mathutil.h"
#include "dol/osalloc.h"
#include "dol/main_data.h"
#include "main/camera.h"
#include "main/replay.h"
#include "main/bg_interp.h"
/* clang-format on */

#define BG_COMMON_FILE "bg_common.c"

/* degrees -> 16-bit angle (0x10000 = full turn) */
#define BG_DEG_TO_S16 182.04445f

/* ColiObject.flags */
/* background.c draws the object with BackgroundWork.draw_state[2] (bg_noise_mat_callback) */
#define BG_COMMON_OBJ_DRAW_STATE2 0x08000000u
/* the object is not drawn */
#define BG_COMMON_OBJ_HIDDEN 0x80000000u

/* g_game_extra_gma entry with the countdown screen models (models 1..7, 11, 12, 13..30). */
#define BG_COMPO_GMA 2

/* The memory of the JPEG decoder (.bss 0x85280). */
typedef struct BgCompoMem {
    /* 0x0 */ void* work; /* 0x4000 bytes of work memory for jpeg_decode_image */
    /* 0x4 */ void* jpeg; /* the frame being decoded, copied from ARAM ("jpeg_decode_ram") */
} BgCompoMem;

/* The ordering table entry of a sun (bg_sun_queue_draw). */
typedef struct BgSunOrderNode {
    /* 0x0 */ FontOrderNode node; /* draw: bg_sun_draw */
    /* 0x8 */ BgSun* sun;
} BgSunOrderNode; /* size = 0xC (console) */

/* A face of the box behind the countdown screen: its corners (s_compo_box_verts) and its normal (not used). */
typedef struct BgCompoBoxFace {
    /* 0x0 */ u8 vtx[4];
    /* 0x4 */ Vec normal;
} BgCompoBoxFace; /* size = 0x10 */

static void bg_noise_init(void);
static void bg_noise_update(void);
static void bg_noise_mat_callback(AvdispMatCallbackArgs* args);
static void bg_sun_draw(FontOrderNode* order_node);
static void bg_compo_view_update(s32 screen, s32 follow);
static void bg_compo_reset(void);
static void bg_compo_pre_update(void);
static void bg_gate_update(void);
static void bg_rain_get_camera(u8 screen, Vec* pos, Vec* up, Vec* fwd, Vec* side);
static void bg_rain_spawn(BgRainDrop* drop, AvLineVertex* line, const GXColor* head, const GXColor* tail,
                          const Vec* cam_pos, const Vec* up, const Vec* fwd, const Vec* side);
static void bg_compo_frames_load(void);
static void bg_compo_frames_free(void);
static void* bg_compo_decode_thread(void* arg);
static void bg_compo_dma_done(ARQRequest* request);
static s32 bg_common_object_func(s32 index, void* item);

/* ---- .data 0x3F188-0x3F427 ---- */

/* 0x3F1D0 (its strings are 0x3F188-0x3F1CF): names of replay camera events; nothing uses them. */
const char* g_bg_common_event_names[8] = {"OVERTAKE",   "JUMP",  "ENEMYHIT", "WALLHIT",
                                          "SIDEBYSIDE", "START", "GOAL",     "LAP"};

/* 0x3F1F0: an empty name list; nothing uses it. */
BgNamePattern g_bg_common_model_names[1] = {{BG_MATCH_NONE, NULL}};

/* 0x3F244 (strings 0x3F1F8-0x3F243): the scene objects of every course that bg_common_object_func
 * handles (index = case of the switch). */
static const BgNamePattern s_bg_common_object_names[8] = {
    {BG_MATCH_SUFFIX, "_NOISE"},      {BG_MATCH_PREFIX, "GATEWAKU01"},
    {BG_MATCH_PREFIX, "GATEWAKU02"},  {BG_MATCH_PREFIX, "GATEPANEL01"},
    {BG_MATCH_PREFIX, "GATEPANEL02"}, {BG_MATCH_PREFIX, "FLAG"},
    {BG_MATCH_PREFIX, "REPAIRPOINT"}, {BG_MATCH_NONE, NULL},
};

/* 0x3F284: the two texture buffers (128x128 RGBA8) the frames are decoded into, alternately. */
static void* s_compo_tex_bufs[2] = {NULL, NULL};

/* 0x3F28C */
static const BgCompoBoxFace s_compo_box_faces[6] = {
    {{0, 1, 3, 2}, {1.0f, 0.0f, 0.0f}},  {{0, 4, 5, 1}, {0.0f, 1.0f, 0.0f}},  {{0, 2, 6, 4}, {0.0f, 0.0f, 1.0f}},
    {{4, 6, 7, 5}, {-1.0f, 0.0f, 0.0f}}, {{2, 3, 7, 6}, {0.0f, -1.0f, 0.0f}}, {{1, 5, 7, 3}, {0.0f, 0.0f, -1.0f}},
};

/* 0x3F2EC: the corners of the box drawn into the depth buffer only (bg_compo_draw). */
static const Vec s_compo_box_verts[8] = {
    {22.3f, 7.8f, 14.6f},  {22.3f, 7.8f, -6.7f},  {22.3f, -7.0f, 14.6f},  {22.3f, -7.0f, -6.7f},
    {-22.3f, 7.8f, 14.6f}, {-22.3f, 7.8f, -6.7f}, {-22.3f, -7.0f, 14.6f}, {-22.3f, -7.0f, -6.7f},
};

/* ---- .bss 0x85280-0x86EBF ---- */

/* 0x85280 */
static BgCompoMem s_compo_mem;
/* 0x85288 */
s32 g_bg_phys_model_object[2];
/* 0x85290: strength of the warp of the "_NOISE" objects (decays by 0.01 per frame; effect_car.c sets it). */
static f32 s_noise_level;
/* 0x85294: random number drawn at the start of the countdown: even - the screen comes from far ahead
 * and spins, odd - it starts close and higher. */
static s32 s_compo_path;
/* 0x85298: per screen. */
static BgCompoView s_compo_views[4];
/* 0x854B8 */
static BgCompo s_compo;

/* port: frame interpolation (bg_interp.h): the start gate panel turns at the end of the countdown (bg_gate_update). */
BOOL bg_common_interp_moves(const ColiObject* obj) { return obj != NULL && obj == s_compo.gate_panel02; }

/* ---- bg_common.c ---- */

/* BgFuncs-like entry called by background.c bg_init: finds the objects (s_bg_common_object_names). */
/* @orig main_rel 0x00102FD0 */
void bg_common_init(void) {
    bg_compo_reset();
    bg_for_each_object(g_coli_course->objects, g_coli_course->object_count, s_bg_common_object_names,
                       bg_common_object_func);
    bg_noise_init();
    g_bg_phys_model_object[0] = -1;
    g_bg_phys_model_object[1] = -1;
}

/* An empty function (bg_pre_update calls it before the background's own pre-update function). */
/* @orig main_rel 0x0010302C */
void bg_common_init_objects(void) {}

/* The shared part of bg_update that runs before the background's own update: bg_noise_update, then
 * bg_compo_pre_update (an empty function). */
/* @orig main_rel 0x00103030 */
void bg_common_pre_update(void) {
    bg_noise_update();
    bg_compo_pre_update();
}

/* An empty function (bg_free calls it). */
/* @orig main_rel 0x00103054 */
void bg_common_free(void) {}

/* The start gate panels (not in the title and winning modes). */
/* @orig main_rel 0x00103058 */
void bg_common_update(void) {
    if (g_game_mode != MD_TITLE && g_game_mode != MD_WINNING) {
        bg_gate_update();
    }
}

/* Sets up the peek list of a spot light (BgSpotLight.peek_count points). */
/* @orig main_rel 0x00103090 */
void bg_spot_init(BgSpotLight* spot) {
    spot->peek.count = spot->peek_count;
    spot->peek.points = spot->peek_points;
}

/* Takes the spot light's peek out of the peek list, if it has one (peek_count not 0). */
/* @orig main_rel 0x001030A4 */
void bg_spot_free(BgSpotLight* spot) {
    if (spot->peek_count != 0) {
        bg_peek_list_remove(&spot->peek);
    }
}

/* Turns the object of an animated spot light by its rotation curves at the background's animation time
 * (looped, or held at the end with COLI_OBJECT_EXTRA_ANIM_HOLD). `screen` is not used. */
/* @orig main_rel 0x001030D4 */
void bg_spot_update(BgSpotLight* spot, u32 screen) {
    ColiObject* obj;
    ColiObjectAnim* anim;
    ColiObjectAnimCurve* curve;
    f32 t;
    f32 len;

    (void)screen;
    if (!(spot->flags & BG_SPOT_FLAG_ANIMATED)) {
        return;
    }
    obj = spot->obj;
    /* port: the original reads obj->anim before it tests obj */
    if (obj == NULL) {
        return;
    }
    anim = obj->anim;
    if (anim == NULL) {
        return;
    }
    t = g_bg_work.anim_time[0] - anim->start;
    len = anim->end - anim->start;
    if (obj->extra_flags & COLI_OBJECT_EXTRA_ANIM_HOLD) {
        if (!(t <= len)) {
            t = len;
        }
    } else {
        /* the original converts with the FPSCR rounding mode set to round toward -infinity */
        t = t - len * (f32)(s32)floorf(t / len);
    }
    t = (t + anim->start) / 60.0f;
    curve = &anim->curves[COLI_OBJECT_ANIM_ROT_X];
    if (curve->keys != NULL) {
        obj->rot[0] = (s16)(s32)(BG_DEG_TO_S16 * anim_curve_eval(curve->count, curve->keys, t));
    }
    curve = &anim->curves[COLI_OBJECT_ANIM_ROT_Y];
    if (curve->keys != NULL) {
        obj->rot[1] = (s16)(s32)(BG_DEG_TO_S16 * anim_curve_eval(curve->count, curve->keys, t));
    }
    curve = &anim->curves[COLI_OBJECT_ANIM_ROT_Z];
    if (curve->keys != NULL) {
        obj->rot[2] = (s16)(s32)(BG_DEG_TO_S16 * anim_curve_eval(curve->count, curve->keys, t));
    }
}

/* Draws a spot light: the beam (effect model 20, repeated along the light's x axis and turning, unless
 * BG_SPOT_FLAG_NO_BEAM), the glow at the source (model 20 again) and, when the light points at the camera,
 * a glow (model 23) and a flare (model 20) facing the camera, faded by the brightness. The brightness moves
 * to the number of peek points (at the source) not hidden in the depth buffer. `screen` is not used. */
/* @orig main_rel 0x00103264 */
void bg_spot_draw(BgSpotLight* spot, u32 screen) {
    MtxPtr mtxa = mathutil_scratch()->mtxa;
    ColiObject* obj;
    GmaModel* beam;
    GmaModel* model;
    BgPeekPoint* point;
    Vec color;
    Vec center;
    Vec pos;
    Vec dir;
    Mtx rot_mtx;
    f32 proj[7];
    f32 length;
    f32 width;
    f32 inv_length;
    f32 inv_radius;
    f32 inv_radius2;
    f32 fade;
    f32 t;
    f32 u;
    f32 seg_width;
    f32 rest;
    f32 level;
    f32 glow_size;
    f32 peek_dist;
    f32 visible;
    f32 k;
    f32 size;
    u32 depth;
    s32 angle;
    s16 beam_angle;
    s16 count;
    s32 i;

    (void)screen;
    obj = spot->obj;
    color.x = spot->color[0];
    color.y = spot->color[1];
    color.z = spot->color[2];
    beam = g_efcmdl_gma->models[20].model;
    if (spot->flags & BG_SPOT_FLAG_ANIMATED) {
        length = obj->scale.x;
        inv_length = 1.0f / length;
        width = obj->scale.z;
        inv_radius = 1.0f / beam->radius;
        mathutil_mtxA_from_mtxB_translate(&obj->pos);
        mathutil_mtxA_rotate_z(obj->rot[2]);
        mathutil_mtxA_rotate_y(obj->rot[1]);
        mathutil_mtxA_rotate_x(obj->rot[0]);
        /* port: frame interpolation (docs/FRAMERATE.md "Tags (0.2.0)"): the turning beam (matrix A = view * world) */
        GXPortInterpObjectEx(BG_INTERP_ID_SPOT, spot, mtxa, NULL, GX_PORT_INTERP_IN_VIEW);
    } else {
        length = spot->scale.x;
        inv_length = 1.0f / length;
        width = spot->scale.z;
        inv_radius = 1.0f / beam->radius;
        mathutil_mtxA_from_mtxB_translate(&spot->pos);
        mathutil_mtxA_rotate_z(spot->rot[2]);
        mathutil_mtxA_rotate_y(spot->rot[1]);
        mathutil_mtxA_rotate_x(spot->rot[0]);
    }
    center.x = 0.5f * length;
    center.y = 0.0f;
    center.z = 0.0f;
    if (view_frustum_test_sphere(&center, 0.5f * length + 5.0f * width) == 0) {
        spot->brightness = spot->brightness + 0.2f * (-1.0f - spot->brightness);
        GXPortInterpObjectEnd(); /* port: (above) */
        return;
    }

    mathutil_mtxA_tf_vec_xyz(&dir, 1.0f, 0.0f, 0.0f);
    pos.x = mtxa[0][3];
    pos.y = mtxa[1][3];
    pos.z = mtxa[2][3];
    if (!(pos.z >= 0.0f)) {
        angle = (s32)((32768.0f * pos.x + 16384.0f * pos.y) / pos.z);
    } else {
        angle = 0;
    }
    objput_set_z_mode(GX_TRUE, GX_LEQUAL, GX_FALSE);
    objput_set_color_add_rgba(0.0f, 0.0f, 0.0f, 0.0f);

    /* port: t is only set when the beam is drawn; the original then reads whatever its register held */
    t = 0.0f;
    if (!(spot->flags & BG_SPOT_FLAG_NO_BEAM)) {
        if (!(dir.z >= 0.0f)) {
            fade = 1.0f + dir.z;
        } else {
            fade = 1.0f;
        }
        objput_set_color_mul(color.x * fade, color.y * fade, color.z * fade, fade);
        beam_angle = (s16)angle;
        count = 0;
        for (t = 0.0f; t < length; t += 0.25f * seg_width) {
            u = t * inv_length;
            seg_width = width * (1.0f + 2.0f * u);
            if (view_frustum_test_sphere_display(&beam->center, seg_width) != 0) {
                s16 seg_angle = (s16)(beam_angle + (s32)(98304.0f * u));

                rest = 1.0f - u;
                if (!(rest >= 1.0f)) {
                    level = rest * fade;
                    objput_set_color_mul(color.x * level, color.y * level, color.z * level, level);
                }
                mathutil_mtxA_push();
                mathutil_mtxA_translate_xyz(t, 0.0f, 0.0f);
                mathutil_mtxA_sq_from_identity();
                mathutil_mtxA_rotate_z(seg_angle);
                mathutil_mtxA_scale_s(seg_width * inv_radius);
                objput_queue_model(beam);
                mathutil_mtxA_pop();
                count++;
                if (count > 100) {
                    GAME_PANIC_AT(BG_COMMON_FILE, 0x1F9, "SPOT LIGHT DISP OVER(length/width)");
                }
            }
        }
    }

    /* the glow at the source */
    glow_size = 3.0f * width;
    if (view_frustum_test_sphere_display(&beam->center, glow_size) != 0) {
        level = 0.2f + 0.4f * (1.0f + dir.z);
        objput_set_color_mul(color.x * level, color.y * level, color.z * level, level);
        mathutil_mtxA_push();
        mathutil_mtxA_sq_from_identity();
        mathutil_mtxA_rotate_z((s16)((u32)angle << 1));
        mathutil_mtxA_scale_s(glow_size * inv_radius);
        objput_queue_model(beam);
        mathutil_mtxA_pop();
    }

    /* visibility of the source */
    if (spot->peek_count == 0 || (peek_dist = glow_size + t, !(pos.z <= -peek_dist))) {
        spot->brightness = 1.0f;
    } else {
        GXGetProjectionv(proj);
        depth = bg_peek_depth_of(pos.z + peek_dist);
        visible = 0.0f;
        point = spot->peek.points;
        for (i = spot->peek_count; i > 0; i--) {
            if (point->z > depth) {
                visible += 1.0f;
            }
            point++;
        }
        if (visible == 0.0f) {
            visible = -0.1f;
        }
        spot->brightness = spot->brightness + 0.25f * (visible - spot->brightness);
        for (i = 0; i < spot->peek_count; i++) {
            spot->peek_pos[i] = pos;
        }
        bg_peek_project(spot->peek_count, spot->peek_pos, spot->peek.points);
        bg_peek_list_add(&spot->peek);
    }

    if (!(spot->brightness <= 0.0f)) {
        /* the glow facing the camera */
        if (!(dir.z <= 0.6f)) {
            k = 2.5f * (dir.z - 0.6f);
            model = g_efcmdl_gma->models[23].model;
            size = 0.4f * (width * (1.0f + 20.0f * k));
            if (view_frustum_test_sphere_display(&model->center, size) != 0) {
                mathutil_mtxA_push();
                level = k * spot->brightness;
                objput_set_color_mul(color.x * level, color.y * level, color.z * level, level);
                mathutil_mtxA_sq_from_identity();
                mathutil_mtxA_to_mtx(rot_mtx);
                mathutil_mtxA_from_identity();
                mathutil_mtxA_scale_s(1.0f / mathutil_sqrt(ppc_len2(pos.x, pos.y, pos.z)));
                mathutil_mtxA_mult_right(rot_mtx);
                /* the scale uses the radius of model 20 */
                mathutil_mtxA_scale_s(size * inv_radius);
                /* port: frame interpolation: drawn at a unit distance in the direction of the source, it is placed by
                 * its own world matrix (camera + direction), which moves with the camera and keeps the direction */
                GXPortInterpObjectEx(BG_INTERP_ID_SPOT_GLOW, spot, mtxa, NULL, GX_PORT_INTERP_IN_VIEW);
                objput_queue_model(model);
                mathutil_mtxA_pop();
            }
        }
        /* the flare facing the camera */
        model = g_efcmdl_gma->models[20].model;
        if (!(dir.z <= 0.85f)) {
            k = 6.6666665f * (dir.z - 0.85f);
            inv_radius2 = 1.0f / model->radius;
            size = 1.5f * (width * (1.0f + 30.0f * k));
            if (view_frustum_test_sphere_display(&model->center, size) != 0) {
                mathutil_mtxA_push();
                level = 0.5f * k * spot->brightness;
                objput_set_color_mul(color.x * level, color.y * level, color.z * level, level);
                mathutil_mtxA_sq_from_identity();
                mathutil_mtxA_rotate_z((s16)(0u - (u32)angle));
                mathutil_mtxA_to_mtx(rot_mtx);
                mathutil_mtxA_from_identity();
                mathutil_mtxA_scale_s(1.0f / mathutil_sqrt(ppc_len2(pos.x, pos.y, pos.z)));
                mathutil_mtxA_mult_right(rot_mtx);
                mathutil_mtxA_scale_s(size * inv_radius2);
                /* port: (as the glow above) */
                GXPortInterpObjectEx(BG_INTERP_ID_SPOT_FLARE, spot, mtxa, NULL, GX_PORT_INTERP_IN_VIEW);
                objput_queue_model(model);
                mathutil_mtxA_pop();
            }
        }
    }
    objput_set_color_mul(1.0f, 1.0f, 1.0f, 1.0f);
    objput_set_color_add_rgba(0.0f, 0.0f, 0.0f, 0.0f);
    objput_set_z_mode(GX_TRUE, GX_LEQUAL, GX_TRUE);
    GXPortInterpObjectEnd(); /* port: (above) */
}

/* Installs the material callback of the "_NOISE" objects (BackgroundWork.draw_state[2]). */
/* @orig main_rel 0x00103AA8 */
static void bg_noise_init(void) {
    s_noise_level = 0.0f;
    g_bg_work.draw_state[2] = bg_noise_mat_callback;
}

/* Lowers s_noise_level (the warp strength of the "_NOISE" objects) by 0.01 when it is above 0. */
/* @orig main_rel 0x00103AD4 */
static void bg_noise_update(void) {
    if (!(s_noise_level <= 0.0f)) {
        s_noise_level = s_noise_level - 0.01f;
    }
}

/* Material callback of the "_NOISE" objects: an indirect texture stage (the texture of effect model 27)
 * that offsets TEV stage 0's texture lookups by a random amount scaled by the noise level. */
/* @orig main_rel 0x00103B00 */
static void bg_noise_mat_callback(AvdispMatCallbackArgs* args) {
    AvdispTevState tev = args->tev;
    f32 ind_mtx[2][3];
    f64 strength;
    f32 offset;

    gxutil_load_tex_obj(g_efcmdl_gma->models[27].model->tex_objs, tev.tex_map);
    strength = 2.0f * s_noise_level;
    if (!(strength >= 0.0)) {
        strength = 0.0;
    } else if (strength > 3.0) {
        strength = 3.0;
    }
    offset = (f32)(((f32)(effect_rand() & 0xFFFF) / 32767.0f - 0.5) * strength);
    ind_mtx[0][0] = offset;
    ind_mtx[0][1] = 0.0f;
    ind_mtx[0][2] = 0.0f;
    ind_mtx[1][0] = 0.0f;
    ind_mtx[1][1] = offset;
    ind_mtx[1][2] = 0.0f;
    gxutil_set_ind_tex_mtx((GXIndTexMtxID)tev.ind_mtx, ind_mtx, 1);
    gxutil_set_tex_coord_gen(tev.tex_coord, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
    gxutil_set_ind_tex_order(tev.ind_stage, tev.tex_coord, tev.tex_map);
    gxutil_set_ind_tex_coord_scale(tev.ind_stage, GX_ITS_1, GX_ITS_1);
    gxutil_set_tev_ind_warp(GX_TEVSTAGE0, tev.ind_stage, GX_TRUE, GX_FALSE, (GXIndTexMtxID)tev.ind_mtx);
    /* the texture map is not advanced */
    tev.tex_coord = (GXTexCoordID)(tev.tex_coord + 1);
    tev.ind_stage = (GXIndTexStageID)(tev.ind_stage + 1);
    tev.ind_mtx++;
    args->tev = tev;
}

/* Sets up the sample points of a sun for every screen: `count` (at most 20) points on a spiral of four turns
 * around the sun model (radius 0.3 * its bounding radius). The peek list and the cleared visibilities
 * use the count of the previous call. */
/* @orig main_rel 0x00103D28 */
void bg_sun_init(BgSun* sun, u8 count, f32 vis_target) {
    GmaModel* model;
    Vec* offset;
    s32 screen;
    s32 k;

    if (sun->obj == NULL) {
        return;
    }
    for (screen = 0; screen < BG_SUN_SCREEN_NUM; screen++) {
        sun->peek[screen].list.count = (s32)sun->ray_count[screen];
        sun->peek[screen].list.points = sun->peek[screen].points;
        memset(sun->ray_vis[screen], 0, (u32)(4.0f * sun->ray_count[screen]));
        sun->vis_target[screen] = vis_target;
        sun->ray_count[screen] = (f32)(s32)(count >= BG_SUN_RAY_MAX ? BG_SUN_RAY_MAX : count);
        k = (s32)sun->ray_count[screen];
        model = sun->obj->tmpl->lods[0].model;
        offset = sun->ray_offset[screen];
        while (k > 0) {
            mathutil_mtxA_from_rotate_z((s16)(s32)(65536.0f * (4.0f * (f32)k / sun->ray_count[screen])));
            mathutil_mtxA_tf_vec_xyz(offset, 0.3f * model->radius * ((f32)k / sun->ray_count[screen]), 0.0f, 0.0f);
            k--;
            offset++;
        }
    }
}

/* Takes the sun's peek of each of the BG_SUN_SCREEN_NUM screens out of the peek list. */
/* @orig main_rel 0x00103F10 */
void bg_sun_free(BgSun* sun) {
    s32 screen;

    for (screen = 0; screen < BG_SUN_SCREEN_NUM; screen++) {
        bg_peek_list_remove(&sun->peek[screen].list);
    }
}

/* Queues bg_sun_draw into the 2D ordering table (drawn after the scene). */
/* @orig main_rel 0x00103F58 */
void bg_sun_queue_draw(BgSun* sun) {
    void* bucket;
    BgSunOrderNode* node;

    if (sun->obj != NULL) {
        bucket = sprite_order_bucket_at(0);
        /* port: the console allocates 0xC bytes */
        node = sprite_work_alloc(sizeof(BgSunOrderNode));
        if (node != NULL) {
            node->node.draw = bg_sun_draw;
            node->sun = sun;
            sprite_order_insert(bucket, node);
        }
    }
}

/* Draws the lens flare of a sun for the screen being drawn: updates the visibility of the sample points
 * from the depth read back last frame, queues their new screen positions, then draws a flare ray (the
 * flare model, turned and sized by the visibility) at every visible point and the flare itself, as
 * bright as the sun is visible and in front. */
/* @orig main_rel 0x00103FCC */
static void bg_sun_draw(FontOrderNode* order_node) {
    MtxPtr mtxa = mathutil_scratch()->mtxa;
    BgSun* sun;
    ColiObject* obj;
    GmaModel* model;
    GmaModel* flare;
    BgSunPeek* peek;
    BgPeekPoint* point;
    f32* vis;
    Vec* ray_pos;
    Vec* offset;
    Vec pos;
    Mtx mtx;
    f32 proj[7];
    f32 fovy;
    f32 aspect;
    f32 near_z;
    f32 far_z;
    f32 inv_proj_y;
    f32 inv_z;
    f32 ndc_x;
    f32 ndc_y;
    f32 scale;
    f32 sum;
    f32 intensity;
    f32 level;
    f32 fade;
    f32 v;
    u32 depth;
    s32 screen;
    s32 n;
    s32 k;
    s32 base_angle;
    s32 flare_angle;

    screen = camera_get_current_view();
    prog_get_perspective(&fovy, &aspect, &near_z, &far_z);
    sun = ((BgSunOrderNode*)order_node)->sun;
    obj = sun->obj;
    model = obj->tmpl->lods[0].model;
    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_translate(&obj->pos);
    mathutil_mtxA_rotate_z(obj->rot[2]);
    mathutil_mtxA_rotate_y(obj->rot[1]);
    mathutil_mtxA_rotate_x(obj->rot[0]);
    mathutil_mtxA_scale(&obj->scale);
    mathutil_mtxA_translate(&model->center);
    objput_set_color_add_rgba(0.0f, 0.0f, 0.0f, 0.0f);
    GXGetProjectionv(proj);
    inv_proj_y = 1.0f / proj[3];
    pos.x = mtxa[0][3];
    pos.y = mtxa[1][3];
    pos.z = mtxa[2][3];
    if (pos.z >= -near_z) {
        return;
    }
    inv_z = 1.0f / pos.z;
    ndc_x = proj[2] + inv_z * (pos.x * proj[1]);
    ndc_y = proj[4] + inv_z * (pos.y * proj[3]);
    peek = &sun->peek[screen];
    depth = bg_peek_depth_of(pos.z + model->radius);

    /* visibility of the sample points (depth read back since the last frame) */
    n = (s32)sun->ray_count[screen];
    point = peek->list.points;
    vis = sun->ray_vis[screen];
    for (k = n; k > 0; k--) {
        if (point->z > depth) {
            *vis = *vis + 0.5f * (sun->vis_target[screen] - *vis);
        } else if (point->alpha == 0xFF) {
            *vis = *vis + 0.5f * (-0.1f - *vis);
        } else {
            /* the same as for alpha 0xFF */
            *vis = *vis + 0.5f * (-0.1f - *vis);
        }
        vis++;
        point++;
    }

    /* the sample points to read back this frame (the offsets are added in x and y only) */
    ray_pos = sun->ray_pos[screen];
    offset = sun->ray_offset[screen];
    n = (s32)sun->ray_count[screen];
    for (k = 0; k < n; k++) {
        ray_pos[k] = pos;
        ray_pos[k].x += offset[k].x;
        ray_pos[k].y += offset[k].y;
    }
    bg_peek_project((s32)sun->ray_count[screen], ray_pos, peek->list.points);
    bg_peek_list_add(&peek->list);

    /* from here on in a space scaled down to just beyond the near plane */
    mathutil_mtxA_sq_from_identity();
    mathutil_mtxA_to_mtx(mtx);
    scale = -(1.0f + near_z) / pos.z;
    mathutil_mtxA_from_identity();
    mathutil_mtxA_scale_s(scale);
    mathutil_mtxA_mult_right(mtx);
    sum = 0.0f;
    pos.x = mtxa[0][3];
    pos.y = mtxa[1][3];
    pos.z = mtxa[2][3];
    mathutil_mtxA_push();
    vis = sun->ray_vis[screen];
    for (k = (s32)sun->ray_count[screen]; k > 0; k--) {
        if (!(*vis < 0.0f)) {
            sum += *vis;
        }
        vis++;
    }
    sum = sum * (2.0f / sun->ray_count[screen]) - 0.8f;
    intensity = sum * (-pos.z / mathutil_sqrt(ppc_len2(pos.x, pos.y, pos.z)));
    level = intensity;
    if (!(intensity <= 1.0f)) {
        level = 1.0f;
    } else if (!(intensity >= 0.0f)) {
        level = 0.0f;
    }
    fade = 1.0f - 0.7f * level;
    objput_set_z_mode(GX_TRUE, GX_LEQUAL, GX_FALSE);

    /* the rays */
    flare = sun->flare_model;
    base_angle = (s32)(24576.0f + 8192.0f * (0.7f * ndc_x + ndc_y));
    mathutil_mtxA_push();
    n = (s32)sun->ray_count[screen];
    vis = sun->ray_vis[screen];
    offset = sun->ray_offset[screen];
    for (k = n; k > 0; k--, vis++, offset++) {
        v = *vis;
        if (v <= 0.0f) {
            continue;
        }
        mathutil_mtxA_push();
        mathutil_mtxA_translate(offset);
        mathutil_mtxA_rotate_z((s16)(s32)((f32)base_angle + (f32)(k << 16) / sun->ray_count[screen]));
        level = fade * (v * (8.0f / sun->ray_count[screen]));
        objput_set_color_mul(level, level, level, 1.0f);
        mathutil_mtxA_scale_s(inv_proj_y * (0.2f * (1.0f + v) * -pos.z) / (flare->radius * scale));
        /* port: frame interpolation (docs/FRAMERATE.md "Tags (0.2.0)"): drawn just beyond the near plane in the
         * direction of the sun, each ray is placed by its own world matrix (camera + direction): it moves with the
         * camera and keeps the direction, as the sun does */
        GXPortInterpObjectEx(BG_INTERP_ID_SUN, vis, mtxa, NULL, GX_PORT_INTERP_IN_VIEW);
        gxutil_set_alpha_update(GX_FALSE);
        gxutil_load_mtxa();
        objput_draw_model(flare);
        gxutil_set_alpha_update(GX_TRUE);
        mathutil_mtxA_pop();
    }
    mathutil_mtxA_pop();
    objput_set_color_mul(1.0f, 1.0f, 1.0f, 1.0f);
    objput_set_z_mode(GX_TRUE, GX_LEQUAL, GX_TRUE);

    /* the flare */
    flare = sun->flare_model;
    flare_angle = (s32)(24576.0f + 4096.0f * (ndc_x + 0.5f * ndc_y));
    if (!(intensity <= 0.0f)) {
        objput_set_z_mode(GX_TRUE, GX_LEQUAL, GX_FALSE);
        mathutil_mtxA_rotate_z((s16)flare_angle);
        level = intensity;
        if (!(intensity <= 1.0f)) {
            level = 1.0f;
        }
        objput_set_color_mul(level, level, level, 1.0f);
        mathutil_mtxA_scale_s(4.0f * -pos.z * inv_proj_y / (flare->radius * scale));
        GXPortInterpObjectEx(BG_INTERP_ID_SUN, sun, mtxa, NULL, GX_PORT_INTERP_IN_VIEW); /* port: (as the rays) */
        gxutil_set_alpha_update(GX_FALSE);
        gxutil_load_mtxa();
        objput_draw_model(flare);
        gxutil_set_alpha_update(GX_TRUE);
        objput_set_color_mul(1.0f, 1.0f, 1.0f, 1.0f);
        objput_set_z_mode(GX_TRUE, GX_LEQUAL, GX_TRUE);
    }
    mathutil_mtxA_pop();
    GXPortInterpObjectEnd(); /* port: (above) */
}

/* Loads the frames of the countdown screen (game.c, when a race starts). */
/* @orig main_rel 0x00104710 */
void bg_compo_load(void) { bg_compo_frames_load(); }

/* Takes the position of the machine the camera of screen `screen` follows and, with `follow`, its
 * orientation; sets the path of the countdown screen in front of it. Without a machine: the origin,
 * looking along z. */
/* @orig main_rel 0x00104730 */
static void bg_compo_view_update(s32 screen, s32 follow) {
    MtxPtr mtxa;
    BgCompoView* view;
    Vec pos;
    f32 dist0;
    f32 height0;
    s16 car;

    camera_set_view(screen);
    car = camera_get_current_target();
    view = &s_compo_views[screen];
    if (car == -1) {
        view->fwd.x = 0.0f;
        view->fwd.y = 0.0f;
        view->fwd.z = 1.0f;
        view->up.x = 0.0f;
        view->up.y = 1.0f;
        view->up.z = 0.0f;
        pos.x = 0.0f;
        pos.y = 0.0f;
        pos.z = 0.0f;
        mathutil_mtx_from_identity(view->mtx);
    } else {
        mathutil_mtxA_push();
        car_get_pos(car, &pos);
        /* With follow: fwd = minus column 2 and up = column 1 of the machine's orientation, mtx = that orientation
         * without translation. Without follow, fwd, up and mtx are not changed here. */
        if (follow != 0) {
            car_get_orientation(car, g_mtxa);
            mtxa = mathutil_scratch()->mtxa;
            mtxa[0][3] = 0.0f;
            mtxa[1][3] = 0.0f;
            mtxa[2][3] = 0.0f;
            view->fwd.x = -g_mtxa[0][2];
            view->fwd.y = -g_mtxa[1][2];
            view->fwd.z = -g_mtxa[2][2];
            view->up.x = g_mtxa[0][1];
            view->up.y = g_mtxa[1][1];
            view->up.z = g_mtxa[2][1];
            mathutil_mtxA_to_mtx(view->mtx);
        }
        mathutil_mtxA_pop();
    }
    /* The path from pos: path[0] dist0 along fwd and height0 along up (1040 and 9.5 when
     * s_compo_path % 2 is 0, else 40 and 29.5), path[1] 40 and 9.5, path[2] 140 and 109.5. */
    switch (s_compo_path % 2) {
        case 0:
            dist0 = 1040.0f;
            height0 = 9.5f;
            break;
        default:
            dist0 = 40.0f;
            height0 = 29.5f;
            break;
    }
    view->path[0].x = pos.x + view->fwd.x * dist0 + view->up.x * height0;
    view->path[0].y = pos.y + view->fwd.y * dist0 + view->up.y * height0;
    view->path[0].z = pos.z + view->fwd.z * dist0 + view->up.z * height0;
    view->path[1].x = pos.x + 40.0f * view->fwd.x + 9.5f * view->up.x;
    view->path[1].y = pos.y + 40.0f * view->fwd.y + 9.5f * view->up.y;
    view->path[1].z = pos.z + 40.0f * view->fwd.z + 9.5f * view->up.z;
    view->path[2].x = pos.x + view->fwd.x * 140.0f + view->up.x * 109.5f;
    view->path[2].y = pos.y + view->fwd.y * 140.0f + view->up.y * 109.5f;
    view->path[2].z = pos.z + view->fwd.z * 140.0f + view->up.z * 109.5f;
    camera_reset_viewport(screen);
}

/* Event function of the countdown (game.c; `arg` points at the countdown timer, 420 frames down to 0).
 * At 420 every race camera gets a screen on a random path. Then per screen: phase 1 (420..360) the screen
 * flies from the start of its path to the point in front of the machine (spinning on an even path), phase 2
 * (360..300) it tilts up (with a sound), phase 3 (300..40) it stays, phase 4 (40..0) it flies off upwards
 * (with a sound) until it leaves the view. While the decoder is idle, the frame for the timer is
 * requested from ARAM. */
/* @orig main_rel 0x001049E0 */
void bg_compo_update(void* arg) {
    const u16* timer = arg;
    BgCompoView* view;
    s32 limits[5];
    s32 count;
    s32 screen;
    s32 t;
    s32 span;
    s32 left;
    s32 done;
    s16 frame;
    u8 phase;

    /* At 420: a new random s_compo_path, and every race camera screen (view kind 1) gets its path from
     * bg_compo_view_update with follow, spin[0] 600 on an even path (else 0), tilt -20, pos = path[0], shown. */
    s_compo.timer = (s16)*timer;
    if (*timer == 420) {
        g_rand_seed = g_rand_seed * 0x676A4B6Bu + 0x33CBu;
        s_compo_path = (s32)((g_rand_seed >> 16) & 0x7FFF);
        count = camera_get_view_num();
        view = s_compo_views;
        for (screen = 0; screen < count; screen++, view++) {
            if ((s16)camera_get_view_kind(screen) == 1) {
                bg_compo_view_update(screen, 1);
                camera_set_view(screen);
                switch (s_compo_path % 2) {
                    case 0:
                        view->spin[0] = 600;
                        view->spin[1] = 0;
                        view->spin[2] = 0;
                        break;
                    default:
                        view->spin[0] = 0;
                        view->spin[1] = 0;
                        view->spin[2] = 0;
                        break;
                }
                view->tilt = -20.0f;
                view->pos = view->path[0];
                view->hidden = 0;
                camera_reset_viewport(screen);
            }
        }
    }

    /* Per screen that is shown, a race camera (kind 1) and not in a replay: phase 1 for timer 361..420, 2 for
     * 301..360, 3 for 41..300, 4 for 1..40, 5 at 0 (0 above 420). */
    count = camera_get_view_num();
    view = s_compo_views;
    for (screen = 0; screen < count; screen++, view++) {
        limits[0] = 420;
        limits[1] = 360;
        limits[2] = 300;
        limits[3] = 40;
        limits[4] = 0;
        if (view->hidden != 0) {
            continue;
        }
        if ((s16)camera_get_view_kind(screen) != 1) {
            continue;
        }
        if (replay_is_playing() != 0) {
            continue;
        }
        t = *timer;
        for (phase = 0; phase < 5; phase++) {
            if (t > limits[phase]) {
                break;
            }
        }
        camera_set_view(screen);
        if (!(car_get_flags(camera_get_current_target()) & CAR_FLAG_HELD)) {
            /* with GAME_SETTINGS_FLAG_ROLLING_START in race state 40 the screen keeps turning with the machine */
            if ((g_game_settings.flags & GAME_SETTINGS_FLAG_ROLLING_START) && game_get_race_state() == 40) {
                bg_compo_view_update(screen, 1);
            } else {
                bg_compo_view_update(screen, 0);
            }
        }
        camera_reset_viewport(screen);
        t = *timer;
        /* left = timer - the phase's lower limit, done = span - left. Phase 1: pos from path[0] to path[1], rot_y =
         * spin[0] left + spin[1] left^2 / 2 + spin[2] left^3 / 6; phase 2: pos at path[1], tilt from -20 to 15, sound
         * 0xA9091800 once (g_sound_countdown_screen_se_played); phase 3: pos at path[1]; phase 4: pos from path[1]
         * to path[2], rot_y the same formula of done, sound 0xA9091900 at every call. */
        switch (phase) {
            case 1:
                span = limits[phase - 1] - limits[phase];
                left = t - limits[phase];
                done = span - left;
                view->pos.x = (view->path[0].x * (f32)left + view->path[1].x * (f32)done) / (f32)span;
                view->pos.y = (view->path[0].y * (f32)left + view->path[1].y * (f32)done) / (f32)span;
                view->pos.z = (view->path[0].z * (f32)left + view->path[1].z * (f32)done) / (f32)span;
                view->rot_y = (s16)(view->spin[0] * left + ((left * (view->spin[1] * left)) / 2 +
                                                            (left * (left * (view->spin[2] * left))) / 6));
                break;
            case 2:
                span = limits[phase - 1] - limits[phase];
                left = t - limits[phase];
                done = span - left;
                view->pos.x = view->path[1].x;
                view->pos.y = view->path[1].y;
                view->pos.z = view->path[1].z;
                view->tilt = (-20.0f * (f32)left + 15.0f * (f32)done) / (f32)span;
                if (g_sound_countdown_screen_se_played == 0) {
                    sound_se_play(0xA9091800u);
                    g_sound_countdown_screen_se_played = 1;
                }
                break;
            case 3:
                view->pos.x = view->path[1].x;
                view->pos.y = view->path[1].y;
                view->pos.z = view->path[1].z;
                break;
            case 4:
                span = limits[phase - 1] - limits[phase];
                left = t - limits[phase];
                done = span - left;
                view->pos.x = (view->path[1].x * (f32)left + view->path[2].x * (f32)done) / (f32)span;
                view->pos.y = (view->path[1].y * (f32)left + view->path[2].y * (f32)done) / (f32)span;
                view->pos.z = (view->path[1].z * (f32)left + view->path[2].z * (f32)done) / (f32)span;
                view->rot_y = (s16)(view->spin[0] * done + ((done * (view->spin[1] * done)) / 2 +
                                                            (done * (done * (view->spin[2] * done))) / 6));
                sound_se_play(0xA9091900u);
                break;
            default:
                break;
        }
        /* second = timer / 60. In phase 4 the screen is hidden once view_frustum_test_sphere(pos, 5) gives 0 (matrix
         * A taken from matrix B after camera_set_view). */
        t = *timer;
        view->second = (u8)(t / 60);
        view->timer = (u16)t;
        if (phase == 4) {
            camera_set_view(screen);
            mathutil_mtxA_from_mtxB();
            if (view_frustum_test_sphere(&view->pos, 5.0f) == 0) {
                view->hidden = 1;
            }
            camera_reset_viewport(screen);
        }
    }

    /* While the decoder is ready (BG_COMPO_READY): frame 178 - (timer - 60) / 2, limited to 0 ..
     * BG_COMPO_FRAME_NUM - 1, is requested from ARAM. */
    if (s_compo.state == BG_COMPO_READY) {
        frame = (s16)(178 - (s_compo.timer - 60) / 2);
        if (frame < 0) {
            frame = 0;
        } else if (frame > BG_COMPO_FRAME_NUM - 1) {
            frame = BG_COMPO_FRAME_NUM - 1;
        }
        DCInvalidateRange(s_compo_mem.jpeg, s_compo.sizes[frame]);
        ARQPostRequest(&s_compo.arq, 0, ARQ_TYPE_ARAM_TO_MRAM, ARQ_PRIORITY_HIGH, s_compo.aram[frame],
                       (uintptr_t)s_compo_mem.jpeg, s_compo.sizes[frame], bg_compo_dma_done);
    }
}

/* port: frame interpolation (docs/FRAMERATE.md "Tags (0.2.0)"): the tag of one model of the countdown screen, placed
 * by `base` (its position, turn and the machine's orientation) turned by `angle` about x (a ring's spin or the screen's
 * tilt), built in a local matrix. The mirrored pass needs no mirror here: the mirror commutes with the turn about x. */
static inline void bg_compo_interp_tag(const BgCompoView* view, const Mtx base, s32 pass, s32 slot, s16 angle) {
    Mtx m;

    mathutil_mtx_copy(base, m);
    bg_interp_mtx_rotate_x(m, angle);
    GXPortInterpObjectEx(BG_INTERP_ID_COMPO + (u32)(pass * 8 + slot), view, m, NULL, 0);
}

/* Event function: draws the countdown screen of the screen being drawn (not in replays). First a box
 * around it into the depth buffer only, then its models: the rings (models 1..5, turning at different
 * speeds) and the screen (model 6, tilted) - with four screens only the screen, moved aside - and a
 * mirrored copy (pass 1); without four screens pass 2 adds models 18 and 7. */
/* @orig main_rel 0x001050D0 */
void bg_compo_draw(void* arg) {
    BgCompoView* view;
    const BgCompoBoxFace* face;
    Vec v0;
    Vec v1;
    Vec v2;
    Vec v3;
    Mtx interp_base;  /* port: (bg_compo_interp_tag) */
    BOOL port_interp; /* port: (bg_compo_interp_tag) the tags only while interpolation is on (GXPortInterpActive) */
    s32 four;
    s32 pass;
    s32 i;

    (void)arg;
    view = &s_compo_views[camera_get_current_view()];
    four = 0;
    if (view->hidden != 0) {
        return;
    }
    if ((s16)camera_get_current_view_kind() != 1) {
        return;
    }
    if (replay_is_playing() != 0) {
        return;
    }
    if (camera_get_view_num() == 4) {
        four = 1;
    }
    light_apply_set(0);
    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_translate(&view->pos);
    mathutil_mtxA_rotate_y(view->rot_y);
    mathutil_mtxA_mult_right(view->mtx);
    /* port: (bg_compo_interp_tag) */
    port_interp = GXPortInterpActive();
    if (port_interp) {
        bg_interp_mtx_from_translate(interp_base, &view->pos);
        bg_interp_mtx_rotate_y(interp_base, view->rot_y);
        mathutil_mtx_mult(interp_base, view->mtx, interp_base);
        bg_compo_interp_tag(view, interp_base, 0, 0, 0);
    }
    gxutil_load_mtxa();
    gxutil_nop();
    gxutil_set_vtx_desc_direct(1 << GX_VA_POS);
    gxutil_set_num_tev_stages(1);
    gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR_NULL);
    gxutil_set_tev_op(GX_TEVSTAGE0, GX_PASSCLR);
    gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_ZERO, GX_BL_ONE, GX_LO_CLEAR);
    gxutil_set_z_mode(GX_TRUE, GX_ALWAYS, GX_TRUE);
    gxutil_set_cull_mode(GX_CULL_FRONT);
    face = s_compo_box_faces;
    for (i = 0; i < 6; i++, face++) {
        v0 = s_compo_box_verts[face->vtx[0]];
        v1 = s_compo_box_verts[face->vtx[1]];
        v2 = s_compo_box_verts[face->vtx[2]];
        v3 = s_compo_box_verts[face->vtx[3]];
        GXBegin(GX_QUADS, GX_VTXFMT0, 4);
        GXPosition3f32(v0.x, v0.y, v0.z);
        GXPosition3f32(v1.x, v1.y, v1.z);
        GXPosition3f32(v2.x, v2.y, v2.z);
        GXPosition3f32(v3.x, v3.y, v3.z);
    }
    gxutil_set_cull_mode(GX_CULL_NONE);
    objput_set_z_mode(GX_TRUE, GX_LESS, GX_TRUE);

    for (pass = 0; pass <= (four != 0 ? 1 : 2); pass++) {
        mathutil_mtxA_from_mtxB();
        mathutil_mtxA_translate(&view->pos);
        mathutil_mtxA_rotate_y(view->rot_y);
        mathutil_mtxA_mult_right(view->mtx);
        if (pass == 1) {
            mathutil_mtxA_scale_xyz(-1.0f, 1.0f, 1.0f);
            avdisp_set_cull_invert(1);
        }
        mathutil_mtxA_push();
        if (pass != 2) {
            if (four == 0 || pass != 0) {
                mathutil_mtxA_peek();
                mathutil_mtxA_rotate_x((s16)((((u32)g_frame_counter % 300u) << 16) / 300u));
                if (four != 0) {
                    mathutil_mtxA_translate_xyz(2.3f, 0.0f, 0.0f);
                }
                if (port_interp) {
                    bg_compo_interp_tag(view, interp_base, pass, 1,
                                        (s16)((((u32)g_frame_counter % 300u) << 16) / 300u));
                }
                gxutil_load_mtxa();
                objput_draw_model(g_game_extra_gma[BG_COMPO_GMA]->models[1].model);
            }
            /* port: the original negates in unsigned arithmetic before dividing (as here) */
            mathutil_mtxA_peek();
            mathutil_mtxA_rotate_x((s16)((0u - (((u32)g_frame_counter % 300u) << 16)) / 300u));
            if (four != 0) {
                mathutil_mtxA_translate_xyz(2.3f, 0.0f, 0.0f);
            }
            if (port_interp) {
                bg_compo_interp_tag(view, interp_base, pass, 2,
                                    (s16)((0u - (((u32)g_frame_counter % 300u) << 16)) / 300u));
            }
            gxutil_load_mtxa();
            objput_draw_model(g_game_extra_gma[BG_COMPO_GMA]->models[2].model);
            mathutil_mtxA_peek();
            mathutil_mtxA_rotate_x((s16)((0u - (((u32)g_frame_counter % 100u) << 16)) / 100u));
            if (four != 0) {
                mathutil_mtxA_translate_xyz(2.3f, 0.0f, 0.0f);
            }
            if (port_interp) {
                bg_compo_interp_tag(view, interp_base, pass, 3,
                                    (s16)((0u - (((u32)g_frame_counter % 100u) << 16)) / 100u));
            }
            gxutil_load_mtxa();
            objput_draw_model(g_game_extra_gma[BG_COMPO_GMA]->models[3].model);
            mathutil_mtxA_peek();
            mathutil_mtxA_rotate_x((s16)((((u32)g_frame_counter % 60u) << 16) / 60u));
            if (four != 0) {
                mathutil_mtxA_translate_xyz(2.3f, 0.0f, 0.0f);
            }
            if (port_interp) {
                bg_compo_interp_tag(view, interp_base, pass, 4, (s16)((((u32)g_frame_counter % 60u) << 16) / 60u));
            }
            gxutil_load_mtxa();
            objput_draw_model(g_game_extra_gma[BG_COMPO_GMA]->models[4].model);
            mathutil_mtxA_peek();
            if (four != 0) {
                mathutil_mtxA_translate_xyz(2.3f, 0.0f, 0.0f);
            }
            if (port_interp) {
                bg_compo_interp_tag(view, interp_base, pass, 5, 0);
            }
            gxutil_load_mtxa();
            objput_draw_model(g_game_extra_gma[BG_COMPO_GMA]->models[5].model);
        }
        if (pass == 0) {
            mathutil_mtxA_from_identity();
            objput_set_custom_tex_mtx(0, g_mtxa);
            mathutil_mtxA_peek();
            mathutil_mtxA_rotate_x((s16)(s32)(BG_DEG_TO_S16 * view->tilt));
            if (four != 0) {
                mathutil_mtxA_translate_xyz(2.3f, 0.0f, 0.0f);
            }
            if (port_interp) {
                bg_compo_interp_tag(view, interp_base, pass, 6, (s16)(s32)(BG_DEG_TO_S16 * view->tilt));
            }
            gxutil_load_mtxa();
            objput_draw_model(g_game_extra_gma[BG_COMPO_GMA]->models[6].model);
        } else if (pass == 2) {
            mathutil_mtxA_from_identity();
            objput_set_custom_tex_mtx(0, g_mtxa);
            mathutil_mtxA_peek();
            mathutil_mtxA_rotate_x((s16)(s32)(BG_DEG_TO_S16 * view->tilt));
            if (port_interp) {
                bg_compo_interp_tag(view, interp_base, pass, 6, (s16)(s32)(BG_DEG_TO_S16 * view->tilt));
            }
            gxutil_load_mtxa();
            objput_draw_model(g_game_extra_gma[BG_COMPO_GMA]->models[18].model);
            mathutil_mtxA_peek();
            mathutil_mtxA_rotate_x((s16)(s32)(BG_DEG_TO_S16 * view->tilt));
            gxutil_load_mtxa();
            objput_draw_model(g_game_extra_gma[BG_COMPO_GMA]->models[7].model);
        } else if (pass == 1) {
            /* the mirrored screen shows the frame mirrored back */
            mathutil_mtxA_from_translate_xyz(1.0f, 0.0f, 0.0f);
            mathutil_mtxA_scale_xyz(-1.0f, 1.0f, 1.0f);
            objput_set_custom_tex_mtx(0, g_mtxa);
            mathutil_mtxA_peek();
            mathutil_mtxA_rotate_x((s16)(s32)(BG_DEG_TO_S16 * view->tilt));
            if (four != 0) {
                mathutil_mtxA_translate_xyz(2.3f, 0.0f, 0.0f);
            }
            if (port_interp) {
                bg_compo_interp_tag(view, interp_base, pass, 6, (s16)(s32)(BG_DEG_TO_S16 * view->tilt));
            }
            gxutil_load_mtxa();
            objput_draw_model(g_game_extra_gma[BG_COMPO_GMA]->models[6].model);
        }
        mathutil_mtxA_pop();
        if (pass == 1) {
            avdisp_set_cull_invert(0);
        }
    }
    objput_set_z_mode(GX_TRUE, GX_LEQUAL, GX_TRUE);
    GXPortInterpObjectEnd(); /* port: (bg_compo_interp_tag) */
}

/* Frees the frames of the countdown screen (game.c). */
/* @orig main_rel 0x00105724 */
void bg_compo_unload(void) { bg_compo_frames_free(); }

/* Sets the countdown timer to -1 and forgets the three start gate objects (NULL); bg_common_init calls it. */
/* @orig main_rel 0x00105744 */
static void bg_compo_reset(void) {
    s_compo.timer = -1;
    s_compo.gate_waku01 = NULL;
    s_compo.gate_panel01 = NULL;
    s_compo.gate_panel02 = NULL;
}

/* An empty function (bg_common_pre_update calls it). */
/* @orig main_rel 0x00105768 */
static void bg_compo_pre_update(void) {}

/* The start gate: the scroll of GATEPANEL01's texture (slower in race state 39) and its final lap texture
 * (model 12 of the countdown models, else 11), the laps left on GATEWAKU01 (lap number models), and
 * GATEPANEL02 that swings down during the last part of the countdown (hidden before the first crossing
 * of the line or with more than one screen). Uses the machine the camera follows (or machine 0). */
/* @orig main_rel 0x0010576C */
static void bg_gate_update(void) {
    s32 lap_models[10];
    ColiObject* obj;
    ColiObjectScroll* scroll;
    CarCourse* course;
    GmaModel* model;
    GmaTexture* tex;
    GXTexObj* tex_obj;
    s32 car;
    s32 i;
    s32 index;

    car = camera_get_current_target();
    /* GATEPANEL01's texture scroll 1 runs at 0.21 in u and v in race state 39, else at 0.25. */
    obj = s_compo.gate_panel01;
    if (obj != NULL) {
        if (game_get_race_state() == 39) {
            scroll = obj->prev->scrolls[1];
            scroll->u = 0.21f;
            scroll = obj->prev->scrolls[1];
            scroll->v = 0.21f;
        } else {
            scroll = obj->prev->scrolls[1];
            scroll->u = 0.25f;
            scroll = obj->prev->scrolls[1];
            scroll->v = 0.25f;
        }
    }
    /* Without machines, or without a course for the machine, nothing more; a negative target becomes machine 0. */
    if (car_get_cars() == NULL) {
        return;
    }
    if (car == -1 || car < 0) {
        car = 0;
    }
    course = car_get_course(car);
    if (course == NULL) {
        return;
    }

    /* GATEPANEL01's marked textures (user_data[0] == 1) take model 12 of the countdown GMA when laps is not 0 and
     * laps - 1 <= line_crossings, else model 11. */
    if (s_compo.gate_panel01 != NULL) {
        model = s_compo.gate_panel01->tmpl->lods[0].model;
        tex = gma_model_textures(model);
        if (game_get_laps() - 1 <= course->line_crossings && game_get_laps() != 0) {
            tex_obj = g_game_extra_gma[BG_COMPO_GMA]->models[12].model->tex_objs;
        } else {
            tex_obj = g_game_extra_gma[BG_COMPO_GMA]->models[11].model->tex_objs;
        }
        for (i = 0; i < model->tex_count; i++, tex++) {
            if (tex->user_data[0] == 1) {
                tex->tex_obj = tex_obj;
            }
        }
    }

    /* GATEWAKU01's marked textures take lap_models[laps - line_crossings - 1], the index limited to 0 .. 9 (9 when
     * laps is below 1). */
    if (s_compo.gate_waku01 != NULL) {
        lap_models[0] = 17;
        lap_models[1] = 15;
        lap_models[2] = 14;
        lap_models[3] = 13;
        lap_models[4] = 19;
        lap_models[5] = 20;
        lap_models[6] = 27;
        lap_models[7] = 28;
        lap_models[8] = 29;
        lap_models[9] = 30;
        model = s_compo.gate_waku01->tmpl->lods[0].model;
        tex = gma_model_textures(model);
        if (game_get_laps() >= 1) {
            if (game_get_laps() - course->line_crossings - 1 < 0) {
                index = 0;
            } else if ((u32)(game_get_laps() - course->line_crossings - 1) > 9) {
                index = 9;
            } else {
                index = game_get_laps() - course->line_crossings - 1;
            }
            index = lap_models[index];
        } else {
            index = lap_models[9];
        }
        tex_obj = g_game_extra_gma[BG_COMPO_GMA]->models[index].model->tex_objs;
        for (i = 0; i < model->tex_count; i++, tex++) {
            if (tex->user_data[0] == 1) {
                tex->tex_obj = tex_obj;
            }
        }
    }

    /* GATEPANEL02, unless already hidden: it gets BG_COMMON_OBJ_HIDDEN before the first line crossing or with more
     * than one screen; rot[0] is 0 above timer 60, goes from 0 at 60 to 0x4000 at 22, and is 0x4000 from 22 down. */
    obj = s_compo.gate_panel02;
    if (obj == NULL) {
        return;
    }
    if (obj->flags & BG_COMMON_OBJ_HIDDEN) {
        return;
    }
    if (course->line_crossings == 0 || camera_get_view_num() != 1) {
        obj->flags |= BG_COMMON_OBJ_HIDDEN;
    }
    if (s_compo.timer <= 22) {
        obj->rot[0] = 0x4000;
    } else if (s_compo.timer <= 60) {
        obj->rot[0] = (s16)(((60 - s_compo.timer) << 14) / 38);
    } else {
        obj->rot[0] = 0;
    }
}

/* Sets up the rain of screen `screen` (called with that screen's camera set): its share of the drops,
 * the colours, and every drop placed ahead of the camera. */
/* @orig main_rel 0x00105AB8 */
void bg_rain_init(BgRain* rain, s32 screen) {
    BgRainDrop* drop;
    AvLineVertex* line;
    GXColor head;
    GXColor tail;
    Vec pos;
    Vec up;
    Vec fwd;
    Vec side;
    s32 i;

    (void)camera_get_view_num();
    rain->drops_per_screen = (s32)MIN(0x400u / camera_get_view_num(), 0x200u / camera_get_view_num());
    rain->color_head = (GXColor){0x60, 0x60, 0x60, 0xA0};
    rain->color_tail = (GXColor){0x80, 0x80, 0x80, 0xC0};
    i = screen * rain->drops_per_screen;
    line = rain->lines[i];
    drop = &rain->drops[i];
    for (; i < (screen + 1) * rain->drops_per_screen; i++) {
        bg_rain_get_camera((u8)screen, &pos, &up, &fwd, &side);
        tail = rain->color_tail;
        head = rain->color_head;
        bg_rain_spawn(drop, line, &head, &tail, &pos, &up, &fwd, &side);
        line += 2;
        drop++;
    }
}

/* The camera of screen `screen`: its position, up (straight up in camera state 9), the normalised view
 * direction and the side vector (fwd x up). */
/* The body of bg_rain_get_camera (the original inlines it into bg_rain_update). */
static inline void bg_rain_camera_body(u8 screen, Vec* pos, Vec* up, Vec* fwd, Vec* side) {
    camera_get_eye(screen, pos);
    camera_get_at(screen, fwd);
    camera_get_up(screen, up);
    if (camera_get_mode() == 9) {
        up->x = 0.0f;
        up->y = 1.0f;
        up->z = 0.0f;
    }
    fwd->x = fwd->x - pos->x;
    fwd->y = fwd->y - pos->y;
    fwd->z = fwd->z - pos->z;
    mathutil_vec_normalize_len(fwd);
    side->x = ppc_fnmsubs(fwd->z, up->y, fwd->y * up->z);
    side->y = ppc_fnmsubs(fwd->x, up->z, fwd->z * up->x);
    side->z = ppc_fnmsubs(fwd->y, up->x, fwd->x * up->y);
}

/* Fills pos, up, fwd and side with the camera of `screen` (the work is in bg_rain_camera_body). */
/* @orig main_rel 0x00105BD8 */
static void bg_rain_get_camera(u8 screen, Vec* pos, Vec* up, Vec* fwd, Vec* side) {
    bg_rain_camera_body(screen, pos, up, fwd, side);
}

/* Places a rain drop at a random point of the view between the near plane - 3 and 30 ahead of the camera
 * (only with one or two screens): falling 0.5 per frame, living 45 - distance frames, its line coloured
 * with the head / tail colours, darker the farther it is. */
/* The body of bg_rain_spawn (the original inlines it into bg_rain_update). */
static inline void bg_rain_spawn_body(BgRainDrop* drop, AvLineVertex* line, const GXColor* head, const GXColor* tail,
                                      const Vec* cam_pos, const Vec* up, const Vec* fwd, const Vec* side) {
    Vec pos;
    f32 fovy;
    f32 aspect;
    f32 near_z;
    f32 far_z;
    f32 r1;
    f32 dist;
    f32 depth;
    f32 off_up;
    f32 off_side;
    f32 bright;
    s32 r2;
    s32 r3;

    if (camera_get_view_num() > 2) {
        return;
    }
    prog_get_perspective(&fovy, &aspect, &near_z, &far_z);
    g_rand_seed = g_rand_seed * 0x676A4B6Bu + 0x33CBu;
    r1 = (f32)(s32)((g_rand_seed >> 16) & 0x7FFF) / 32767.0f;
    g_rand_seed = g_rand_seed * 0x676A4B6Bu + 0x33CBu;
    r2 = (s32)((g_rand_seed >> 16) & 0x7FFF);
    pos = *cam_pos;
    near_z -= 3.0f;
    dist = near_z + r1 * (30.0f - near_z);
    pos.x = ppc_fmadds(fwd->x, dist, pos.x);
    pos.y = ppc_fmadds(fwd->y, dist, pos.y);
    pos.z = ppc_fmadds(fwd->z, dist, pos.z);
    depth = 3.0f + dist;
    off_up = depth * prog_get_tan_half_fovy() * (2.5f * ((f32)r2 / 32767.0f) - 1.25f);
    pos.x = ppc_fmadds(up->x, off_up, pos.x);
    pos.y = ppc_fmadds(up->y, off_up, pos.y);
    pos.z = ppc_fmadds(up->z, off_up, pos.z);
    g_rand_seed = g_rand_seed * 0x676A4B6Bu + 0x33CBu;
    r3 = (s32)((g_rand_seed >> 16) & 0x7FFF);
    off_side = aspect * (depth * prog_get_tan_half_fovy()) * (2.5f * ((f32)r3 / 32767.0f) - 1.25f);
    bright = 1.0f - 0.3f * r1;
    pos.x = ppc_fmadds(side->x, off_side, pos.x);
    pos.y = ppc_fmadds(side->y, off_side, pos.y);
    pos.z = ppc_fmadds(side->z, off_side, pos.z);

    drop->vel.x = 0.0f;
    drop->vel.y = -0.5f;
    drop->vel.z = 0.0f;
    drop->life = (u8)(s32)(45.0f - dist);
    line[0].pos = pos;
    line[0].color.r = (u8)(s32)((f32)head->r * bright);
    line[0].color.g = (u8)(s32)((f32)head->g * bright);
    line[0].color.b = (u8)(s32)((f32)head->b * bright);
    line[0].color.a = head->a;
    line[1].color.r = (u8)(s32)((f32)tail->r * bright);
    line[1].color.g = (u8)(s32)((f32)tail->g * bright);
    line[1].color.b = (u8)(s32)((f32)tail->b * bright);
    /* the original stores the head alpha into line[0] a second time; line[1].color.a stays as it was */
    line[0].color.a = head->a;
}

/* Places one rain drop and its line from the camera vectors (the work is in bg_rain_spawn_body). */
/* @orig main_rel 0x00105CC8 */
static void bg_rain_spawn(BgRainDrop* drop, AvLineVertex* line, const GXColor* head, const GXColor* tail,
                          const Vec* cam_pos, const Vec* up, const Vec* fwd, const Vec* side) {
    bg_rain_spawn_body(drop, line, head, tail, cam_pos, up, fwd, side);
}

/* Moves the rain of screen `screen` (with one or two screens): the colours follow the lightning flash
 * (`flash` 0..1), every drop falls; drops that died, left the view or (when the screen is not a chase view,
 * camera_is_chase_view) are more than 10 away are placed again. The tail of each line points from the drop
 * along its velocity and against the camera movement, longer the faster the camera moves (`cam_move_sq` /
 * `scale`). */
/* @orig main_rel 0x00106084 */
void bg_rain_update(BgRain* rain, u8 screen, f32 flash, f32 cam_move_sq, f32 scale) {
    BgRainDrop* drop;
    AvLineVertex* line;
    GXColor head;
    GXColor tail;
    Vec cam_pos;
    Vec fwd;
    Vec up;
    Vec side;
    Vec prev;
    Vec move;
    Vec trail;
    Vec trail_len;
    f32 inv;
    f32 stretch;
    f32 dx;
    f32 dy;
    f32 dz;
    s32 i;
    s32 end;
    s32 check_dist;
    u8 value;

    if (camera_get_view_num() > 2) {
        return;
    }
    (void)camera_get_view_num();
    /* 0x200 / screen count drops per screen. Colours, linear in flash from 0 to 1: head grey 96 -> 32 and alpha
     * 160 -> 48, tail grey 128 -> 64 and alpha 192 -> 48. */
    inv = 1.0f - flash;
    rain->drops_per_screen = (s32)MIN(0x400u / camera_get_view_num(), 0x200u / camera_get_view_num());
    value = (u8)(s32)(32.0f * flash + 96.0f * inv);
    rain->color_head.r = rain->color_head.g = rain->color_head.b = value;
    rain->color_head.a = (u8)(s32)(48.0f * flash + 160.0f * inv);
    value = (u8)(s32)(64.0f * flash + 128.0f * inv);
    rain->color_tail.r = rain->color_tail.g = rain->color_tail.b = value;
    rain->color_tail.a = (u8)(s32)(48.0f * flash + 192.0f * inv);

    /* inlined in the original */
    bg_rain_camera_body(screen, &cam_pos, &up, &fwd, &side);
    /* move = the eye of the screen minus its previous eye; stretch = 0.5 + 0.25 x cam_move_sq / scale. */
    camera_get_prev_eye(screen, &prev);
    move.x = cam_pos.x - prev.x;
    move.y = cam_pos.y - prev.y;
    move.z = cam_pos.z - prev.z;
    stretch = 0.5f + 0.25f * cam_move_sq / scale;
    mathutil_mtxA_from_mtxB();

    /* This screen's share of the drops. Each head moves by its velocity; a drop with life left that passes the
     * view test (radius 5) loses one life and stays when the screen is a chase view (camera_is_chase_view) or
     * the head is within 10 of the eye; every other drop is placed again (bg_rain_spawn_body). */
    i = screen * rain->drops_per_screen;
    end = i + rain->drops_per_screen;
    check_dist = (camera_is_chase_view(screen) == 0);
    drop = &rain->drops[i];
    line = rain->lines[i];
    for (; i < end; i++, drop++, line += 2) {
        line[0].pos.x = line[0].pos.x + drop->vel.x;
        line[0].pos.y = line[0].pos.y + drop->vel.y;
        line[0].pos.z = line[0].pos.z + drop->vel.z;
        if (drop->life != 0 && view_frustum_test_sphere(&line[0].pos, 5.0f) != 0) {
            if (check_dist == 0) {
                drop->life--;
                goto trail;
            }
            dx = line[0].pos.x - cam_pos.x;
            dy = line[0].pos.y - cam_pos.y;
            dz = line[0].pos.z - cam_pos.z;
            if (ppc_len2(dx, dy, dz) <= 100.0f) {
                drop->life--;
                goto trail;
            }
        }
        tail = rain->color_tail;
        head = rain->color_head;
        bg_rain_spawn_body(drop, line, &head, &tail, &cam_pos, &up, &fwd, &side);
    trail:
        /* The tail (line[1]) = the head + (vel - 0.5 x move) set to the length stretch (mathutil_vec_set_len). */
        trail.x = ppc_fmadds(move.x, -0.5f, drop->vel.x);
        trail.y = ppc_fmadds(move.y, -0.5f, drop->vel.y);
        trail.z = ppc_fmadds(move.z, -0.5f, drop->vel.z);
        mathutil_vec_set_len(&trail, &trail_len, stretch);
        line[1].pos.x = line[0].pos.x + trail_len.x;
        line[1].pos.y = line[0].pos.y + trail_len.y;
        line[1].pos.z = line[0].pos.z + trail_len.z;
    }
}

/* Draws the rain lines of the screen being drawn (one or two screens), wider the faster the camera
 * moves. */
/* @orig main_rel 0x001067A8 */
void bg_rain_draw(BgRain* rain, f32 cam_move_sq, f32 scale) {
    s32 screen;
    s32 width;

    screen = camera_get_current_view();
    width = (s32)(12.0f + 4.0f * cam_move_sq / scale);
    if (camera_get_view_num() > 2) {
        return;
    }
    mathutil_mtxA_from_mtxB();
    avline_set_width((u8)width);
    avline_set_blend_mode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
    avline_ordtbl_add_lines((u16)(rain->drops_per_screen * 2), rain->lines[screen * rain->drops_per_screen]);
    avline_set_width(6);
}

/* Loads jpeg/compo.arc into ARAM (waiting for it), notes the ARAM address and size of each frame,
 * allocates the decoder memory and the two texture buffers and points the marked textures of countdown
 * models 6 and 7 at the current buffer. */
/* @orig main_rel 0x0010688C */
static void bg_compo_frames_load(void) {
    char path[0x88];
    LoadFile file;
    GmaModel* models[2];
    GmaModel* model;
    GmaTexture* tex;
    s32 m;
    s16 i;

    load_request_file("jpeg/compo.arc", LOAD_REQ_ARCHIVE);
    while (load_is_loading()) {
        load_update();
        reset_check();
        /* port: safe point - the load callbacks run as posted events */
        OSRestoreInterrupts(OSDisableInterrupts());
    }
    s_compo.arc_aram = load_get_aram_addr("jpeg/compo.arc");
    s_compo.max_size = 0;
    for (i = 0; i < BG_COMPO_FRAME_NUM; i++) {
        sprintf(path, "jpeg/compo/compo%03d.jpg", i + 1);
        if (!load_open(path, &file)) {
            OSReport("file '%s' ", path);
            GAME_PANIC_AT(BG_COMMON_FILE, 0x83A, "is not in ARAM");
        }
        s_compo.sizes[i] = load_get_length(&file);
        s_compo.aram[i] = load_get_offset(&file);
        load_close(&file);
        if (s_compo.max_size < s_compo.sizes[i]) {
            s_compo.max_size = s_compo.sizes[i];
        }
    }
    if (s_compo_mem.jpeg != NULL) {
        OSReport("already allocated jpeg_decode_ram!\n");
    } else {
        s_compo_mem.jpeg = alloc_malloc(g_main_heap, s_compo.max_size, BG_COMMON_FILE, 0x847);
    }
    s_compo.tex_size = GXGetTexBufferSize(BG_COMPO_TEX_SIZE, BG_COMPO_TEX_SIZE, GX_TF_RGBA8, GX_FALSE, 0);
    if (s_compo_tex_bufs[0] != NULL || s_compo_tex_bufs[1] != NULL || s_compo_mem.work != NULL) {
        OSReport("already allocated jpeg_buff!\n");
    } else {
        s_compo_tex_bufs[0] = alloc_calloc(g_main_heap, s_compo.tex_size, BG_COMMON_FILE, 0x84F);
        s_compo_tex_bufs[1] = alloc_calloc(g_main_heap, s_compo.tex_size, BG_COMMON_FILE, 0x850);
        s_compo_mem.work = alloc_calloc(g_main_heap, 0x4000, BG_COMMON_FILE, 0x851);
    }
    s_compo.cur_buf = 0;
    s_compo.tex_count = 0;
    s_compo.state = BG_COMPO_READY;
    models[0] = g_game_extra_gma[BG_COMPO_GMA]->models[6].model;
    models[1] = g_game_extra_gma[BG_COMPO_GMA]->models[7].model;
    for (m = 0; m < 2; m++) {
        model = models[m];
        tex = gma_model_textures(model);
        for (i = 0; i < model->tex_count; i++, tex++) {
            if (tex->user_data[0] == 1) {
                /* the original does not check BG_COMPO_TEX_OBJ_MAX */
                s_compo.tex_objs[s_compo.tex_count++] = tex->tex_obj;
                GXInitTexObj(tex->tex_obj, s_compo_tex_bufs[s_compo.cur_buf], BG_COMPO_TEX_SIZE, BG_COMPO_TEX_SIZE,
                             GX_TF_RGBA8, GX_CLAMP, GX_CLAMP, GX_FALSE);
            }
        }
    }
}

/* Stops the decoder and frees the frame memory and the ARAM of the frames and the archive. */
/* @orig main_rel 0x00106B68 */
static void bg_compo_frames_free(void) {
    s32 i;

    s_compo.state = BG_COMPO_STOP;
    if (!OSIsThreadTerminated(&s_compo.thread)) {
        OSCancelThread(&s_compo.thread);
    }
    alloc_free(g_main_heap, s_compo_tex_bufs[1], BG_COMMON_FILE, 0x8A5);
    alloc_free(g_main_heap, s_compo_tex_bufs[0], BG_COMMON_FILE, 0x8A6);
    s_compo_tex_bufs[0] = NULL;
    s_compo_tex_bufs[1] = NULL;
    alloc_free(g_main_heap, s_compo_mem.work, BG_COMMON_FILE, 0x8A9);
    s_compo_mem.work = NULL;
    alloc_free(g_main_heap, s_compo_mem.jpeg, BG_COMMON_FILE, 0x8AB);
    s_compo_mem.jpeg = NULL;
    load_cancel_all();
    for (i = 0; i < BG_COMPO_FRAME_NUM; i++) {
        load_aram_free(s_compo.aram[i], TRUE);
    }
    load_aram_free(s_compo.arc_aram, TRUE);
}

/* Thread: decodes the frame in s_compo_mem.jpeg into the current texture buffer and switches buffers. */
/* @orig main_rel 0x00106CAC */
static void* bg_compo_decode_thread(void* arg) {
    (void)arg;
    if (s_compo.state == BG_COMPO_STOP) {
        return NULL;
    }
    jpeg_decode_image(s_compo_mem.jpeg, 0, s_compo_tex_bufs[s_compo.cur_buf], NULL, NULL, s_compo_mem.work);
    s_compo.cur_buf = (u8)(1 - s_compo.cur_buf);
    s_compo.state = BG_COMPO_READY;
    return NULL;
}

/* ARQ callback of a frame copy: starts the decoder thread (unless it still runs or the stream stopped). */
/* @orig main_rel 0x00106D30 */
static void bg_compo_dma_done(ARQRequest* request) {
    (void)request;
    if (OSIsThreadTerminated(&s_compo.thread)) {
        if (s_compo.state != BG_COMPO_STOP) {
            s_compo.state = BG_COMPO_BUSY;
            OSCreateThread(&s_compo.thread, bg_compo_decode_thread, NULL, s_compo.stack + sizeof(s_compo.stack),
                           sizeof(s_compo.stack), 30, OS_THREAD_ATTR_DETACH);
            OSResumeThread(&s_compo.thread);
        }
    }
}

/* Object function of s_bg_common_object_names (bg_common_init). */
/* @orig main_rel 0x00106DB4 */
static s32 bg_common_object_func(s32 index, void* item) {
    ColiObject* obj = item;
    ColiObject* o;

    switch ((u32)index) {
        case 0: /* "*_NOISE" */
            obj->flags |= BG_COMMON_OBJ_DRAW_STATE2;
            break;
        case 1: /* "GATEWAKU01" */
            s_compo.gate_waku01 = obj;
            break;
        case 2: /* "GATEWAKU02" */
            break;
        case 3: /* "GATEPANEL01" */
            s_compo.gate_panel01 = obj;
            break;
        case 4: /* "GATEPANEL02" */
            s_compo.gate_panel02 = obj;
            obj->mtx = NULL;
            obj->flags &= ~BG_COMMON_OBJ_HIDDEN;
            break;
        case 5: /* "FLAG" */
            o = g_coli_course->objects;
            g_bg_phys_model_object[0] = 0;
            while (o != obj) {
                o++;
                g_bg_phys_model_object[0]++;
            }
            break;
        case 6: /* "REPAIRPOINT" */
            o = g_coli_course->objects;
            g_bg_phys_model_object[1] = 0;
            while (o != obj) {
                o++;
                g_bg_phys_model_object[1]++;
            }
            break;
    }
    return 1;
}

/* Sets the strength of the "_NOISE" warp (effect_car.c). */
/* @orig main_rel 0x00106EA4 */
void bg_noise_set(f32 level) { s_noise_level = level; }
