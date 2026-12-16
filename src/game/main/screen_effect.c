/* screen_effect.c - screen effects ("Screfc") and the stage (course models, collision data, mesh
 * animation, screen fogs, course map, selection preview stage) of main.rel. See screen_effect.h. */
/* Subsystem document: docs/game/courses.md */
/* clang-format off */
#include "game.h"
#include <float.h>
#include "main/screen_effect.h"
#include "main/_prolog.h"
#include "main/font.h"
#include "main/relocation.h"
#include "main/archive.h"
#include "main/background.h"
#include "main/bitmap.h"
#include "main/camera.h"
#include "main/car.h"
#include "main/car_test.h"
#include "main/enemy_ctrl.h"
#include "main/game_c.h"
#include "main/light.h"
#include "main/live_camera.h"
#include "main/load.h"
#include "main/mdlload.h"
#include "main/prog.h"
#include "main/spline.h"
#include "main/stcoli.h"
#include "main/bg_interp.h"
#include "dol/avdisp.h"
#include "dol/avload.h"
#include "dol/main.h"
#include "dol/mathutil_ext.h"
#include "dol/util.h"
#include "dol/avsystem.h"
#include "dol/gxutil.h"
#include "dol/mathutil.h"
#include "dol/osalloc.h"
#include "dol/main_data.h"
/* clang-format on */

/* ================================================================================================
 * Screen effects
 * ============================================================================================= */

/* s_screfc_formats (.data 0x1D960): the image formats; ScreenEffectKind.image_fmt indexes it. */
static const ScreenEffectFormat s_screfc_formats[11] = {
    {GX_TF_I8, GX_TF_Z8},          {GX_TF_I8, GX_CTF_Z8M},    {GX_TF_I8, GX_CTF_Z8L},
    {GX_TF_IA8, GX_TF_IA8},        {GX_TF_I8, GX_TF_I8},      {GX_TF_IA8, GX_TF_Z16},
    {GX_TF_RGB5A3, GX_TF_RGB5A3}, {GX_TF_I4, GX_TF_I4},      {GX_TF_IA8, GX_TF_IA8},
    {GX_TF_RGBA8, GX_TF_RGBA8},    {GX_TF_I8, GX_CTF_A8},
};

/* s_screfc_kinds (.data 0x1D9B8): the images of every effect kind. */
static const ScreenEffectKind s_screfc_kinds[SCREFC_KIND_NUM] = {
    /*  0 */ {{0, 0, 0, 0, 0}, 0},
    /*  1 */ {{6, 0, 0, 0, 0}, 1},
    /*  2 */ {{6, 0, 0, 0, 0}, 1},
    /*  3 */ {{6, 0, 0, 0, 0}, 1},
    /*  4 */ {{6, 0, 0, 0, 0}, 1},
    /*  5 */ {{6, 0, 0, 0, 0}, 1},
    /*  6 */ {{6, 0, 0, 0, 0}, 1},
    /*  7 */ {{6, 0, 0, 0, 0}, 1},
    /*  8 */ {{6, 6, 0, 0, 0}, 2},
    /*  9 */ {{6, 6, 0, 0, 0}, 2},
    /* 10 */ {{6, 6, 0, 0, 0}, 2},
    /* 11 */ {{6, 6, 0, 0, 0}, 2},
    /* 12 */ {{0, 1, 6, 0, 0}, 3},
    /* 13 */ {{0, 1, 6, 0, 0}, 3},
    /* 14 */ {{0, 1, 6, 0, 0}, 3},
    /* 15 */ {{0, 1, 6, 3, 0}, 4},
    /* 16 */ {{0, 0, 0, 0, 0}, 1},
    /* 17 */ {{4, 6, 0, 0, 0}, 2},
    /* 18 */ {{4, 6, 0, 0, 0}, 2},
    /* 19 */ {{4, 6, 0, 0, 0}, 2},
    /* 20 */ {{4, 6, 0, 0, 0}, 2},
    /* 21 */ {{4, 6, 0, 0, 0}, 2},
    /* 22 */ {{4, 6, 0, 0, 0}, 2},
    /* 23 */ {{4, 6, 0, 0, 0}, 2},
    /* 24 */ {{4, 6, 0, 0, 0}, 2},
    /* 25 */ {{6, 6, 0, 0, 0}, 2},
    /* 26 */ {{6, 3, 0, 0, 0}, 2},
    /* 27 */ {{6, 3, 0, 0, 0}, 2},
    /* 28 */ {{5, 0, 0, 0, 0}, 1},
    /* 29 */ {{6, 0, 0, 0, 0}, 1},
    /* 30 */ {{5, 4, 0, 0, 0}, 2},
    /* 31 */ {{9, 0, 0, 0, 0}, 1},
    /* 32 */ {{4, 8, 0, 0, 0}, 2},
    /* 33 */ {{4, 0, 0, 0, 0}, 1},
    /* 34 */ {{1, 1, 6, 0, 0}, 3},
    /* 35 */ {{6, 0, 0, 0, 0}, 1},
    /* 36 */ {{0, 1, 7, 0, 0}, 3},
    /* 37 */ {{4, 0, 0, 0, 0}, 1},
};

/* s_screfc_noise_colors (.data 0x1DA9C): the colours of the noise kinds 17 (a random one) and 18-22. */
static const GXColor s_screfc_noise_colors[5] = {
    {0x30, 0x50, 0x60, 0x20}, {0x38, 0x62, 0x34, 0x20}, {0x60, 0x60, 0x50, 0x40},
    {0x60, 0x50, 0x50, 0x30}, {0x70, 0x50, 0x40, 0x20},
};

/* s_screfc_noise_color (.data 0x1DAB0): colour of the noise kinds; kind 24 brightens it to white. */
static GXColor s_screfc_noise_color = {0x30, 0x50, 0x60, 0x20};
/* s_screfc_noise_scale_a, s_screfc_noise_scale_b (.data 0x1DAB4, 0x1DAB8): scales of the noise drawing
 * (screfc_draw_noise); kind 24 moves them towards 1. */
static f32 s_screfc_noise_scale_a = 1.0f;
static f32 s_screfc_noise_scale_b = 1.0f;
/* s_screfc_noise_amp (.data 0x1DABC): the strength of the warp texture of kinds 26 / 27 (noise_update): random
 * offsets of up to +-8 texels, cells of 8 or 16 texels. */
static u8 s_screfc_noise_amp = 8;

/* s_screfc_noise_type (.bss 0x6C8D8): the pattern noise_update fills the warp texture with (0-9). Nothing in
 * main.rel sets it: it stays 0 (random horizontal offsets per line). */
static u32 s_screfc_noise_type;
/* s_screfc_heap_block (.bss 0x6C8DC, 8 bytes; only the first word is used): a block of the main heap
 * that screfc_free_heap releases. Nothing in main.rel allocates it (a heap of the effects' own that the
 * strings "Can't Double Create Heap" and "screen_effect.c" line 249 belong to). */
static void* s_screfc_heap_block;
/* s_screfc_heap (.bss 0x6C8E4): the heap the image buffers are allocated from (never set in main.rel: heap 0,
 * see s_screfc_heap_block). */
static s32 s_screfc_heap;
/* s_screfc_prev_heap (.bss 0x6C8E8): the current heap while the images are allocated / freed. */
static s32 s_screfc_prev_heap;
/* s_screfc_work (.bss 0x6C8EC): the effects. */
static ScreenEffect s_screfc_work[SCREFC_MAX];
/* s_screfc_disabled (.bss 0x6D14C): non-zero while effects are neither created nor drawn
 * (screfc_disable / screfc_enable). */
static u8 s_screfc_disabled;
/* s_screfc_sprite (.bss 0x6D150, in the same dtk object): the sprite kind 27 sets up a texture stage
 * from (sprite_setup_secondary_stage). Nothing in main.rel sets it: it stays all zero. */
static FontSprite s_screfc_sprite;
/* s_screfc_noise (.bss 0x6D1A8): see ScreenEffectNoise. */
static ScreenEffectNoise s_screfc_noise;

static void screfc_draw_effect(ScreenEffect* effect);
static void draw_quad(const Vec* quad, const ScreenEffectRect* rect, const ScreenEffectArea* area);
static void screfc_advance(ScreenEffect* effect, s32 frames);
static void screfc_copy_image(ScreenEffect* effect, u8 slot);
static void screfc_check(u8 id, u8 slot);
static void screfc_load_textures(ScreenEffect* effect);
static void screfc_reset(ScreenEffect* effect);
static void screfc_set_mode_locsize(ScreenEffect* effect, const ScreenEffectRect* rect);
static void screfc_calc_image_sizes(ScreenEffect* effect);
static void screfc_alloc_image(ScreenEffect* effect, u8 slot);
static void screfc_init_tex_obj(ScreenEffect* effect, u8 slot);
static void screfc_end(ScreenEffect* effect);
static void screfc_changed(void);
static void screfc_init_kind(s32 kind);
static void screfc_draw_noise(void);
static void screfc_setup_warp(ScreenEffect* effect);
static void screfc_warp_setup_tev(void);
static void screfc_warp_setup_ind_mtx(void);
static void noise_update(ScreenEffect* effect);
static void draw_quad_depth_alpha(const Vec* quad, const ScreenEffectRect* rect, const ScreenEffectArea* area);
static u8 screfc_depth_to_alpha(s32 z);
static void screfc_draw_sphere_back_faces(void);
static void screfc_draw_sphere_front_faces(void);

/* ================================================================================================
 * Stage (data)
 * ============================================================================================= */

/* s_stage (.data 0x1DFA4): no course loaded at first. */
static StageState s_stage = {0.0f, 0, -1, {0}};

/* s_stage_map_views (.data 0x1DFB0): the camera of the course map of every course (stage_draw_map; courses from 46
 * on use the first). */
static const StageMapView s_stage_map_views[46] = {
    /*  0 */ {30.0f, {-1397.5f, 3065.8f, 2660.49f}, {-0.169f, 32.908f, 856.673f}},
    /*  1 */ {30.0f, {-1453.1f, 3065.8f, 2617.39f}, {-55.804f, 32.908f, 813.575f}},
    /*  2 */ {30.0f, {-1397.5f, 3065.8f, 2660.49f}, {-0.169f, 32.908f, 856.673f}},
    /*  3 */ {30.0f, {-1850.3f, 2661.35f, 3309.59f}, {100.709f, -423.8f, 346.668f}},
    /*  4 */ {30.0f, {-1397.5f, 3065.8f, 2660.49f}, {-0.169f, 32.908f, 856.673f}},
    /*  5 */ {30.0f, {2495.16f, 3201.14f, 2415.68f}, {-197.44f, 188.687f, 61.665f}},
    /*  6 */ {30.0f, {-1397.5f, 3065.8f, 2660.49f}, {-0.169f, 32.908f, 856.673f}},
    /*  7 */ {41.0f, {-945.67f, 5456.42f, 2849.35f}, {633.593f, -136.23f, 742.721f}},
    /*  8 */ {30.0f, {-1790.0f, 2021.86f, -2655.8f}, {579.091f, -24.644f, -471.35f}},
    /*  9 */ {30.0f, {1059.23f, 9204.63f, 1028.65f}, {830.559f, 23.423f, 874.964f}},
    /* 10 */ {30.0f, {551.46f, 4205.69f, 2810.94f}, {1010.73f, -193.23f, 244.705f}},
    /* 11 */ {30.0f, {-993.68f, 3246.83f, 1995.78f}, {348.295f, -124.82f, 505.527f}},
    /* 12 */ {30.0f, {-1397.5f, 3065.8f, 2660.49f}, {-0.169f, 32.908f, 856.673f}},
    /* 13 */ {30.0f, {25.725f, 4032.75f, 5661.56f}, {995.864f, -213.15f, 910.707f}},
    /* 14 */ {30.0f, {988.697f, 3643.98f, 1828.7f}, {594.492f, 77.203f, 707.69f}},
    /* 15 */ {30.0f, {1905.26f, 4588.76f, 5590.89f}, {836.766f, -142.22f, 1176.5f}},
    /* 16 */ {30.0f, {2692.71f, 3193.71f, 2816.07f}, {-458.67f, 413.986f, 193.381f}},
    /* 17 */ {30.0f, {-3297.4f, 7980.35f, 2690.42f}, {-1753.6f, 166.879f, 239.668f}},
    /* 18 */ {30.0f, {-1397.5f, 3065.8f, 2660.49f}, {-0.169f, 32.908f, 856.673f}},
    /* 19 */ {30.0f, {-1397.5f, 3065.8f, 2660.49f}, {-0.169f, 32.908f, 856.673f}},
    /* 20 */ {30.0f, {-1397.5f, 3065.8f, 2660.49f}, {-0.169f, 32.908f, 856.673f}},
    /* 21 */ {30.0f, {7056.94f, 1792.42f, -7486.2f}, {2344.72f, -1532.6f, 172.119f}},
    /* 22 */ {30.0f, {-1397.5f, 3065.8f, 2660.49f}, {-0.169f, 32.908f, 856.673f}},
    /* 23 */ {30.0f, {-1397.5f, 3065.8f, 2660.49f}, {-0.169f, 32.908f, 856.673f}},
    /* 24 */ {30.0f, {3338.16f, 14123.4f, 1016.06f}, {1034.12f, 319.767f, -2138.7f}},
    /* 25 */ {30.0f, {1395.96f, 6827.19f, -102.56f}, {1395.96f, -44.319f, -102.56f}},
    /* 26 */ {30.0f, {-230.41f, 5436.58f, 1601.16f}, {-545.66f, -86.341f, 767.51f}},
    /* 27 */ {30.0f, {3209.87f, 7414.73f, 4074.21f}, {50.845f, -642.05f, 1289.66f}},
    /* 28 */ {30.0f, {-163.71f, 3436.72f, -793.48f}, {484.608f, 99.455f, 260.178f}},
    /* 29 */ {30.0f, {2305.86f, 3385.95f, -2377.5f}, {-1016.5f, -528.08f, -156.84f}},
    /* 30 */ {30.0f, {-1397.5f, 3065.8f, 2660.49f}, {-0.169f, 32.908f, 856.673f}},
    /* 31 */ {30.0f, {795.274f, 4188.01f, 826.741f}, {128.467f, -26.667f, 99.29f}},
    /* 32 */ {30.0f, {-1122.7f, 2328.14f, 4537.71f}, {110.398f, 104.582f, 510.996f}},
    /* 33 */ {30.0f, {-1425.0f, 6109.08f, 2847.34f}, {218.286f, -7.85f, 612.158f}},
    /* 34 */ {30.0f, {-1894.2f, 6485.46f, 5429.16f}, {203.837f, 116.8f, 840.625f}},
    /* 35 */ {50.0f, {-164.06f, 3579.6f, 1788.47f}, {759.456f, -87.399f, 235.669f}},
    /* 36 */ {30.0f, {429.75f, 4681.7f, 685.3f}, {-378.6f, 229.679f, -55.006f}},
    /* 37 */ {30.0f, {429.75f, 4681.7f, 685.3f}, {-378.6f, 229.679f, -55.006f}},
    /* 38 */ {30.0f, {-1066.8f, 14294.3f, -4063.2f}, {-1187.7f, -69.448f, -4140.9f}},
    /* 39 */ {30.0f, {543.26f, 6465.14f, 587.372f}, {503.548f, -96.669f, 535.133f}},
    /* 40 */ {30.0f, {4142.14f, 16774.8f, -2977.2f}, {4142.14f, 140.83f, -2977.2f}},
    /* 41 */ {60.0f, {326.564f, 17348.8f, -5992.4f}, {326.564f, -10.0f, -5992.4f}},
    /* 42 */ {30.0f, {1160.07f, 14376.3f, -3278.6f}, {1160.07f, 482.898f, -3278.6f}},
    /* 43 */ {30.0f, {153.233f, 3867.25f, 3639.22f}, {599.789f, -150.44f, 927.076f}},
    /* 44 */ {30.0f, {2789.68f, 3790.85f, 1439.51f}, {1182.17f, -229.01f, -207.73f}},
    /* 45 */ {30.0f, {2685.91f, 3580.75f, -2473.1f}, {864.345f, -24.278f, -771.26f}},
};

/* s_stage_bg_fogs (.rodata 0x3278): the fogs of the backgrounds that have one inside course boxes with flag
 * 0x4000 (stage_init_fog). */
static const StageBgFog s_stage_bg_fogs[] = {
    {4, GX_FOG_PERSP_EXP2, {0}, -200.0f, 1000.0f, 0x00, 0x6E, 0x96, 0},
    {8, GX_FOG_PERSP_EXP2, {0}, -200.0f, 2000.0f, 0x0A, 0x0A, 0x28, 0},
    {7, GX_FOG_PERSP_EXP, {0}, 0.0f, 3000.0f, 0x17, 0x1A, 0x1D, 0},
    {12, GX_FOG_PERSP_LIN, {0}, 0.0f, 820.0f, 0x6E, 0x78, 0x79, 0},
    {-1, GX_FOG_PERSP_EXP, {0}, 0.0f, 100.0f, 0x00, 0x00, 0x00, 0},
};

/* s_stage_models_external, s_stage_keep_bg (.bss 0x6D600; the dtk object is 0x20 bytes, only the first two
 * are used): nothing in the game sets them. s_stage_models_external: the stage models are not loaded / freed
 * by the stage; s_stage_keep_bg: stage_load does not load the background (cleared after each load). */
static u8 s_stage_models_external;
static u8 s_stage_keep_bg;
/* g_screen_fog (.bss 0x6D620, see car_test.h): the fog of every screen. */
ScreenFog g_screen_fog[SCREEN_FOG_NUM];
/* s_stage_fog_from, s_stage_fog_to (.bss 0x6D680, 0x6D6E0, in the dtk object of g_screen_fog): per screen the
 * fogs g_screen_fog blends between. */
static ScreenFog s_stage_fog_from[SCREEN_FOG_NUM];
static ScreenFog s_stage_fog_to[SCREEN_FOG_NUM];
/* s_stage_bg_fog (.bss 0x6D740, in the dtk object of g_screen_fog): the fog of the background (s_stage_bg_fogs). */
static ScreenFog s_stage_bg_fog;
/* s_stage_course_fog (.bss 0x6D758): the fog of the course (animated by stage_animate_course_fog). */
static ScreenFog s_stage_course_fog;
/* s_stage_tpl, s_stage_gma (.bss 0x6D770, 0x6D774): the stage textures and models (stage/st<nn>.* or the
 * preview stage/selst<nn>.*). */
static Tpl* s_stage_tpl;
static Gma* s_stage_gma;
/* .bss 0x6D778 (one dtk object of 0x30 bytes): */
/* s_stage_map_model: the course map model ("C??_MAP") of the stage models (NULL: none). */
static GmaModel* s_stage_map_model;
/* s_stage_sel_center, s_stage_sel_radius, s_stage_sel_extent: the centre of the preview stage's models (not
 * counting the "GRID" ones), the largest model radius and (radius, 0, radius). */
static Vec s_stage_sel_center;
static f32 s_stage_sel_radius;
static Vec s_stage_sel_extent;
/* s_stage_tpl_size, s_stage_gma_vtx_size: the texture size and vertex data size of the stage models. */
static u32 s_stage_tpl_size;
static u32 s_stage_gma_vtx_size;
/* s_stage_sel_angle: the turn of the preview stage (0x10000 = 360 degrees; without turning the low 6 bits
 * count the fade-in). */
static u32 s_stage_sel_angle;

static void stage_find_map_model(void);
static void stage_init_meshes(void);
static void stage_init_fog(void);
static GmaModel* stage_object_last_lod_model(const ColiObjectTemplate* tmpl);
static void stage_animate_course_fog(f32 time);

/* Frees s_screfc_heap_block. */
/* @orig main_rel 0x00072648 */
void screfc_free_heap(void) {
    if (s_screfc_heap_block != NULL) {
        alloc_free(g_main_heap, s_screfc_heap_block, "screen_effect.c", 249);
        s_screfc_heap_block = NULL;
    }
}

/* Gives image `slot` of effect `id` a buffer of the caller's (kept when the effect ends) and sets up its
 * texture object. */
/* @orig main_rel 0x0007269C */
void screfc_set_image(u8 id, u8 slot, void* image) {
    ScreenEffect* effect = &s_screfc_work[id];

    screfc_check(id, slot);
    effect->image[slot] = image;
    effect->image_external[slot] = 1;
    screfc_init_tex_obj(effect, slot);
    screfc_changed();
}

/* The texture object of image `slot` of effect `id`. */
/* @orig main_rel 0x00072714 */
GXTexObj* screfc_get_tex_obj(u8 id, u8 slot) {
    screfc_check(id, slot);
    return &s_screfc_work[id].tex[slot];
}

/* Sets the function called after effect `id` was drawn. */
/* @orig main_rel 0x00072768 */
void screfc_set_draw_func(u8 id, ScreenEffectDrawFunc draw) {
    screfc_check(id, 0);
    s_screfc_work[id].draw = draw;
}

/* Asserts that `id` is a running effect and `slot` one of its images. */
/* @orig main_rel 0x000727BC */
static void screfc_check(u8 id, u8 slot) {
    ScreenEffect* effect = &s_screfc_work[id];

    if (id > SCREFC_MAX - 1 || !((s32)slot <= s_screfc_kinds[effect->kind].image_count - 1) || effect->kind == 0) {
        GAME_PANIC_AT("screen_effect.c", 394, "Error! : Wrong Value.");
    }
}

/* Clears all effects and enables them. */
/* @orig main_rel 0x00072848 */
void screfc_init(void) {
    u8 i;

    for (i = 0; i < SCREFC_MAX; i++) {
        screfc_reset(&s_screfc_work[i]);
    }
    s_screfc_disabled = 0;
}

/* Draws the running effects (2D, orthographic). An effect of SCREFC_KIND_ZOOM_IN is not drawn in its
 * first frame. */
/* @orig main_rel 0x000728B0 */
void screfc_draw(void) {
    u8 i;

    if (s_screfc_disabled != 0) {
        return;
    }
    sprite_begin_2d();
    /* port: ultrawide (prog.h): the effects copy parts of the frame and draw them back in frame coordinates */
    prog_port_set_raw_2d(TRUE);
    sprite_set_projection(FALSE);
    for (i = 0; i < SCREFC_MAX; i++) {
        ScreenEffect* effect = &s_screfc_work[i];

        if (effect->kind == 0) {
            continue;
        }
        if (effect->kind == SCREFC_KIND_ZOOM_IN && effect->frame == 0) {
            effect->frame = effect->frame + 1;
            continue;
        }
        screfc_load_textures(effect);
        screfc_draw_effect(effect);
        if (effect->draw != NULL) {
            effect->draw();
        }
    }
    prog_port_set_raw_2d(FALSE);
    sprite_end_2d();
}

/* Loads the images of `effect` into texture maps 0.. */
/* @orig main_rel 0x00072980 */
static void screfc_load_textures(ScreenEffect* effect) {
    GXTexObj* tex = effect->tex;
    s32 i;

    for (i = 0; i < s_screfc_kinds[effect->kind].image_count; i++, tex++) {
        gxutil_load_tex_obj(tex, (GXTexMapID)i);
    }
}

/* ---- helpers of screfc_draw_effect (inlined on the console) ---- */

/* The quad of the effect rectangle: (0, 0), (width, 0), (width, height), (0, height). */
static inline void screfc_quad_init(Vec* quad, const ScreenEffect* effect) {
    quad[3].x = quad[0].x = 0.0f;
    quad[1].y = quad[0].y = 0.0f;
    quad[2].x = quad[1].x = (f32)effect->rect.width;
    quad[3].y = quad[2].y = (f32)effect->rect.height;
}

/* The quad of the effect rectangle centred on the origin and scaled by `scale`. */
static inline void screfc_quad_center(Vec* quad, const ScreenEffect* effect, f32 scale) {
    quad[3].x = quad[0].x = -(0.5f * (f32)effect->rect.width) * scale;
    quad[2].x = quad[1].x = (0.5f * (f32)effect->rect.width) * scale;
    quad[1].y = quad[0].y = -(0.5f * (f32)effect->rect.height) * scale;
    quad[3].y = quad[2].y = (0.5f * (f32)effect->rect.height) * scale;
}

/* Moves a centred quad back to the centre of the effect rectangle. */
static inline void screfc_quad_uncenter(Vec* quad, const ScreenEffect* effect) {
    s32 i;

    for (i = 0; i < 4; i++) {
        quad[i].x = quad[i].x + 0.5f * (f32)effect->rect.width;
        quad[i].y = quad[i].y + 0.5f * (f32)effect->rect.height;
    }
}

/* Transforms the quad by matrix A. */
static inline void screfc_quad_transform(Vec* quad) {
    mathutil_mtxA_tf_point(&quad[0], &quad[0]);
    mathutil_mtxA_tf_point(&quad[1], &quad[1]);
    mathutil_mtxA_tf_point(&quad[2], &quad[2]);
    mathutil_mtxA_tf_point(&quad[3], &quad[3]);
}

/* Kinds 12-15 and 36: with SCREFC_KIND_SHAKE an indirect warp of stage 2 by image 3, then the quad, then
 * a one-stage set-up for what is drawn next. */
static inline void screfc_blur_finish(ScreenEffect* effect, Vec* quad) {
    if (effect->kind == SCREFC_KIND_SHAKE) {
        Mtx mtx;
        f32 ind_mtx[2][3];

        mathutil_mtx_from_identity(mtx);
        ind_mtx[0][0] = 0.5f * mtx[0][0];
        ind_mtx[0][1] = 0.5f * mtx[0][1];
        ind_mtx[0][2] = 0.0f;
        ind_mtx[1][0] = 0.5f * mtx[1][0];
        ind_mtx[1][1] = 0.5f * mtx[1][1];
        ind_mtx[1][2] = 0.0f;
        gxutil_set_ind_tex_mtx(GX_ITM_0, (const f32(*)[3])ind_mtx, 1);
        gxutil_set_num_ind_stages(1);
        gxutil_set_ind_tex_order(GX_INDTEXSTAGE0, GX_TEXCOORD0, GX_TEXMAP3);
        gxutil_set_tev_ind_warp(GX_TEVSTAGE2, GX_INDTEXSTAGE0, GX_TRUE, GX_FALSE, GX_ITM_0);
    }
    draw_quad(quad, &effect->rect, &effect->area);
    gxutil_set_num_tev_stages(1);
    gxutil_set_num_ind_stages(0);
    gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_C0, GX_CC_TEXC, GX_CC_C1);
    gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_A0, GX_CA_TEXA, GX_CA_A1);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
}

/* Loads matrix A with the translation (x / width, y / height) as texture matrix `id`. */
static inline void screfc_load_shift_mtx(const ScreenEffect* effect, f32 x, f32 y, u32 id) {
    g_mtxa[0][3] = x / (f32)effect->rect.width;
    g_mtxa[1][3] = y / (f32)effect->rect.height;
    GXLoadTexMtxImm(g_mtxa, id, GX_MTX2x4);
}

/* Draws one effect (and advances its animation). */
/* @orig main_rel 0x000729F8 */
static void screfc_draw_effect(ScreenEffect* effect) {
    /* port: z of the quad is never set on the console (only x and y are drawn); zeroed here so the
     * transforms do not read indeterminate values */
    Vec quad[4] = {{0}};
    GXColor color = {0xFF, 0xFF, 0xFF, 0xFF};
    GXColor color_b = {0xFF, 0xFF, 0xFF, 0xFF};
    s32 step;
    BOOL flag;

    screfc_quad_init(quad, effect);
    switch (effect->kind) {
    case 3:
        step = 4;
        goto fade;
    case 2:
        step = 2;
        goto fade;
    case 1:
        step = 1;
    fade:
        /* fades out over 40 frames */
        color.a = (u8)(s32)(255.0f - (f32)(effect->frame * 255) / 40.0f);
        GXSetTevColor(GX_TEVREG0, color);
        screfc_advance(effect, step);
        draw_quad(quad, &effect->rect, &effect->area);
        break;

    case 4:
        /* shrinks to the centre */
        if (effect->frame == 0) {
            effect->zoom = 1.0f;
        }
        screfc_quad_center(quad, effect, effect->zoom);
        mathutil_mtxA_from_identity();
        screfc_quad_uncenter(quad, effect);
        effect->frame++;
        effect->zoom -= 0.025f;
        if (effect->zoom < 0.025f) {
            screfc_end(effect);
        }
        GXSetTevColor(GX_TEVREG0, color);
        draw_quad(quad, &effect->rect, &effect->area);
        break;

    case 5:
        /* shrinks to the centre while spinning faster and faster */
        if (effect->frame == 0) {
            effect->zoom = 1.0f;
        }
        screfc_quad_center(quad, effect, effect->zoom);
        mathutil_mtxA_from_identity();
        mathutil_mtxA_rotate_z((s16)(s32) - (40.96f * (f32)(effect->frame * effect->frame)));
        screfc_quad_transform(quad);
        screfc_quad_uncenter(quad, effect);
        effect->frame++;
        effect->zoom -= 0.025f;
        if (effect->zoom < 0.025f) {
            screfc_end(effect);
        }
        GXSetTevColor(GX_TEVREG0, color);
        draw_quad(quad, &effect->rect, &effect->area);
        break;

    case 6: {
        /* slides out to the left */
        f32 x = (f32)effect->frame * ((f32)(-effect->rect.width) / 40.0f);

        quad[1].y = 0.0f;
        quad[0].y = 0.0f;
        quad[3].x = x;
        quad[0].x = x;
        quad[3].y = (f32)effect->rect.height;
        quad[2].x = (f32)effect->rect.width + x;
        quad[1].x = (f32)effect->rect.width + x;
        quad[2].y = (f32)effect->rect.height;
        screfc_advance(effect, 1);
        GXSetTevColor(GX_TEVREG0, color);
        draw_quad(quad, &effect->rect, &effect->area);
        break;
    }

    case 7:
        /* turns away around the top left corner */
        screfc_quad_init(quad, effect);
        mathutil_mtxA_from_identity();
        mathutil_mtxA_rotate_z((s16)(s32) - (409.6f * (f32)effect->frame));
        screfc_quad_transform(quad);
        screfc_advance(effect, 1);
        GXSetTevColor(GX_TEVREG0, color);
        draw_quad(quad, &effect->rect, &effect->area);
        break;

    case 8:
        /* image 1 grows from the centre over image 0 */
        if (effect->frame == 0) {
            effect->zoom = 0.0f;
        }
        screfc_quad_init(quad, effect);
        GXSetTevColor(GX_TEVREG0, color);
        gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
        draw_quad(quad, &effect->rect, &effect->area);
        screfc_quad_center(quad, effect, effect->zoom);
        screfc_quad_uncenter(quad, effect);
        effect->frame++;
        effect->zoom += 0.025f;
        if (effect->zoom > 1.0f) {
            effect->zoom = 1.0f;
        }
        if ((f32)effect->frame > 40.0f) {
            screfc_end(effect);
        }
        GXSetTevColor(GX_TEVREG0, color);
        gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP1, GX_COLOR_NULL);
        draw_quad(quad, &effect->rect, &effect->area);
        break;

    case 9:
        /* image 1 grows from the centre over image 0, spinning slower and slower */
        if (effect->frame == 0) {
            effect->zoom = 0.0f;
        }
        screfc_quad_init(quad, effect);
        GXSetTevColor(GX_TEVREG0, color);
        gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
        draw_quad(quad, &effect->rect, &effect->area);
        screfc_quad_center(quad, effect, effect->zoom);
        mathutil_mtxA_from_identity();
        mathutil_mtxA_rotate_z((s16)(s32) -
                               (40.96f * ((40.0f - (f32)effect->frame) * (40.0f - (f32)effect->frame))));
        screfc_quad_transform(quad);
        screfc_quad_uncenter(quad, effect);
        effect->frame++;
        effect->zoom += 0.025f;
        if (effect->zoom > 1.0f) {
            effect->zoom = 1.0f;
        }
        if ((f32)effect->frame > 40.0f) {
            screfc_end(effect);
        }
        GXSetTevColor(GX_TEVREG0, color);
        gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP1, GX_COLOR_NULL);
        draw_quad(quad, &effect->rect, &effect->area);
        break;

    case 10: {
        /* image 1 slides in from the right over image 0 */
        f32 x;

        screfc_quad_init(quad, effect);
        GXSetTevColor(GX_TEVREG0, color);
        gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
        draw_quad(quad, &effect->rect, &effect->area);
        x = (40.0f - (f32)effect->frame) * ((f32)(-effect->rect.width) / 40.0f);
        quad[1].y = 0.0f;
        quad[0].y = 0.0f;
        quad[3].x = x;
        quad[0].x = x;
        quad[2].x = (f32)effect->rect.width + x;
        quad[1].x = (f32)effect->rect.width + x;
        quad[3].y = (f32)effect->rect.height;
        quad[2].y = (f32)effect->rect.height;
        screfc_advance(effect, 1);
        GXSetTevColor(GX_TEVREG0, color);
        gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP1, GX_COLOR_NULL);
        draw_quad(quad, &effect->rect, &effect->area);
        break;
    }

    case 11:
        /* image 1 turns in around the top left corner over image 0 */
        screfc_quad_init(quad, effect);
        GXSetTevColor(GX_TEVREG0, color);
        gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
        draw_quad(quad, &effect->rect, &effect->area);
        mathutil_mtxA_from_identity();
        mathutil_mtxA_rotate_z((s16)(s32) - (409.6f * (40.0f - (f32)effect->frame)));
        screfc_quad_transform(quad);
        screfc_advance(effect, 1);
        GXSetTevColor(GX_TEVREG0, color);
        gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP1, GX_COLOR_NULL);
        draw_quad(quad, &effect->rect, &effect->area);
        break;

    case 12:
    case 13:
        /* a blur: image 2 sampled at four diagonal offsets of 2 pixels and averaged, masked by the depth
         * images 0 and 1 */
        screfc_quad_init(quad, effect);
        color.a = 0xFF;
        flag = effect->kind == 12;
        GXSetTevColor(GX_TEVREG1, color);
        color.a = flag ? 0xFE : 0xFF;
        GXSetTevColor(GX_TEVREG0, color);
        mathutil_mtxA_from_identity();
        screfc_load_shift_mtx(effect, 2.0f, 2.0f, GX_TEXMTX0);
        screfc_load_shift_mtx(effect, 2.0f, -2.0f, GX_TEXMTX1);
        screfc_load_shift_mtx(effect, -2.0f, -2.0f, GX_TEXMTX2);
        screfc_load_shift_mtx(effect, -2.0f, 2.0f, GX_TEXMTX3);
        gxutil_nop();
        gxutil_set_vtx_desc_direct(0x2200);
        gxutil_set_num_chans(0);
        gxutil_set_num_tex_gens(5);
        gxutil_set_num_tev_stages(6);
        gxutil_set_num_ind_stages(0);
        gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX0, GX_FALSE, GX_PTIDENTITY);
        gxutil_set_tex_coord_gen(GX_TEXCOORD1, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX1, GX_FALSE, GX_PTIDENTITY);
        gxutil_set_tex_coord_gen(GX_TEXCOORD2, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX2, GX_FALSE, GX_PTIDENTITY);
        gxutil_set_tex_coord_gen(GX_TEXCOORD3, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX3, GX_FALSE, GX_PTIDENTITY);
        gxutil_set_tex_coord_gen(GX_TEXCOORD4, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
        gxutil_set_tev_direct(GX_TEVSTAGE0);
        gxutil_set_tev_direct(GX_TEVSTAGE1);
        gxutil_set_tev_direct(GX_TEVSTAGE2);
        gxutil_set_tev_direct(GX_TEVSTAGE3);
        gxutil_set_tev_direct(GX_TEVSTAGE4);
        gxutil_set_tev_direct(GX_TEVSTAGE5);
        gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP2, GX_COLOR_NULL);
        gxutil_set_tev_order(GX_TEVSTAGE1, GX_TEXCOORD1, GX_TEXMAP2, GX_COLOR_NULL);
        gxutil_set_tev_order(GX_TEVSTAGE2, GX_TEXCOORD2, GX_TEXMAP2, GX_COLOR_NULL);
        gxutil_set_tev_order(GX_TEVSTAGE3, GX_TEXCOORD3, GX_TEXMAP2, GX_COLOR_NULL);
        gxutil_set_tev_order(GX_TEVSTAGE4, GX_TEXCOORD4, GX_TEXMAP0, GX_COLOR_NULL);
        gxutil_set_tev_order(GX_TEVSTAGE5, GX_TEXCOORD4, GX_TEXMAP1, GX_COLOR_NULL);
        gxutil_set_tev_swap_mode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
        gxutil_set_tev_swap_mode(GX_TEVSTAGE1, GX_TEV_SWAP0, GX_TEV_SWAP0);
        gxutil_set_tev_swap_mode(GX_TEVSTAGE2, GX_TEV_SWAP0, GX_TEV_SWAP0);
        gxutil_set_tev_swap_mode(GX_TEVSTAGE3, GX_TEV_SWAP0, GX_TEV_SWAP0);
        gxutil_set_tev_swap_mode(GX_TEVSTAGE4, GX_TEV_SWAP0, GX_TEV_SWAP0);
        gxutil_set_tev_swap_mode(GX_TEVSTAGE5, GX_TEV_SWAP0, GX_TEV_SWAP0);
        gxutil_set_tev_kcolor_sel(GX_TEVSTAGE0, GX_TEV_KCSEL_1_2);
        gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_TEXC, GX_CC_KONST, GX_CC_ZERO);
        gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_FALSE, GX_TEVPREV);
        gxutil_set_tev_kcolor_sel(GX_TEVSTAGE1, GX_TEV_KCSEL_1_2);
        gxutil_set_tev_color_in(GX_TEVSTAGE1, GX_CC_ZERO, GX_CC_TEXC, GX_CC_KONST, GX_CC_CPREV);
        gxutil_set_tev_color_op(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_FALSE, GX_TEVPREV);
        gxutil_set_tev_kcolor_sel(GX_TEVSTAGE2, GX_TEV_KCSEL_1_2);
        gxutil_set_tev_color_in(GX_TEVSTAGE2, GX_CC_ZERO, GX_CC_TEXC, GX_CC_KONST, GX_CC_CPREV);
        gxutil_set_tev_color_op(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_FALSE, GX_TEVPREV);
        gxutil_set_tev_kcolor_sel(GX_TEVSTAGE3, GX_TEV_KCSEL_1_2);
        gxutil_set_tev_color_in(GX_TEVSTAGE3, GX_CC_ZERO, GX_CC_TEXC, GX_CC_KONST, GX_CC_CPREV);
        gxutil_set_tev_color_op(GX_TEVSTAGE3, GX_TEV_ADD, GX_TB_ZERO, GX_CS_DIVIDE_2, GX_TRUE, GX_TEVPREV);
        gxutil_set_tev_kcolor_sel(GX_TEVSTAGE4, GX_TEV_KCSEL_1);
        gxutil_set_tev_kalpha_sel(GX_TEVSTAGE4, GX_TEV_KASEL_1);
        gxutil_set_tev_color_in(GX_TEVSTAGE4, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_CPREV);
        gxutil_set_tev_color_op(GX_TEVSTAGE4, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        if (flag) {
            gxutil_set_tev_alpha_in(GX_TEVSTAGE4, GX_CA_TEXA, GX_CA_A0, GX_CA_KONST, GX_CA_ZERO);
        } else {
            gxutil_set_tev_alpha_in(GX_TEVSTAGE4, GX_CA_A0, GX_CA_TEXA, GX_CA_KONST, GX_CA_ZERO);
        }
        gxutil_set_tev_alpha_op(GX_TEVSTAGE4, GX_TEV_COMP_A8_GT, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        gxutil_set_tev_kcolor_sel(GX_TEVSTAGE5, GX_TEV_KCSEL_1);
        gxutil_set_tev_kalpha_sel(GX_TEVSTAGE5, GX_TEV_KASEL_1);
        gxutil_set_tev_color_in(GX_TEVSTAGE5, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_CPREV);
        gxutil_set_tev_color_op(GX_TEVSTAGE5, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        if (flag) {
            gxutil_set_tev_alpha_in(GX_TEVSTAGE5, GX_CA_ZERO, GX_CA_TEXA, GX_CA_APREV, GX_CA_ZERO);
        } else {
            gxutil_set_tev_alpha_in(GX_TEVSTAGE5, GX_CA_KONST, GX_CA_ZERO, GX_CA_TEXA, GX_CA_APREV);
        }
        gxutil_set_tev_alpha_op(GX_TEVSTAGE5, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        gxutil_set_chan_ctrl(GX_COLOR0A0, GX_FALSE, GX_SRC_REG, GX_SRC_REG, GX_LIGHT_NULL, GX_DF_CLAMP, GX_AF_NONE);
        gxutil_set_z_mode(GX_TRUE, GX_ALWAYS, GX_FALSE);
        gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
        gxutil_enable_fog(0);
        gxutil_set_cull_mode(GX_CULL_BACK);
        draw_quad(quad, &effect->rect, &effect->area);
        break;

    case 14:
    case 15:
        /* image 2 drawn where depth image 0 / 1 passes, half transparent */
        screfc_quad_init(quad, effect);
        if (effect->kind == 12) {
            color.a = 0xFF;
            flag = TRUE;
        } else if (effect->kind == 13) {
            color.a = 0xFF;
            flag = FALSE;
        } else if (effect->kind == 14) {
            color.a = 0x80;
            flag = FALSE;
        } else {
            color.a = 0x80;
            flag = FALSE;
        }
        GXSetTevColor(GX_TEVREG1, color);
        color.a = flag ? 0xFE : 0xFF;
        GXSetTevColor(GX_TEVREG0, color);
        gxutil_nop();
        gxutil_set_vtx_desc_direct(0x2200);
        gxutil_set_num_chans(0);
        gxutil_set_num_tex_gens(1);
        gxutil_set_num_tev_stages(3);
        gxutil_set_num_ind_stages(0);
        gxutil_set_tev_direct(GX_TEVSTAGE0);
        gxutil_set_tev_direct(GX_TEVSTAGE1);
        gxutil_set_tev_direct(GX_TEVSTAGE2);
        gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
        gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
        gxutil_set_tev_order(GX_TEVSTAGE1, GX_TEXCOORD0, GX_TEXMAP1, GX_COLOR_NULL);
        gxutil_set_tev_order(GX_TEVSTAGE2, GX_TEXCOORD0, GX_TEXMAP2, GX_COLOR_NULL);
        gxutil_set_tev_swap_mode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
        gxutil_set_tev_swap_mode(GX_TEVSTAGE1, GX_TEV_SWAP0, GX_TEV_SWAP0);
        gxutil_set_tev_swap_mode(GX_TEVSTAGE2, GX_TEV_SWAP0, GX_TEV_SWAP0);
        gxutil_set_tev_kcolor_sel(GX_TEVSTAGE0, GX_TEV_KCSEL_1);
        gxutil_set_tev_kalpha_sel(GX_TEVSTAGE0, GX_TEV_KASEL_1);
        gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_KONST);
        gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        if (flag) {
            gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_TEXA, GX_CA_A0, GX_CA_KONST, GX_CA_ZERO);
        } else {
            gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_A0, GX_CA_TEXA, GX_CA_KONST, GX_CA_ZERO);
        }
        gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_COMP_A8_GT, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        gxutil_set_tev_kcolor_sel(GX_TEVSTAGE1, GX_TEV_KCSEL_1);
        gxutil_set_tev_kalpha_sel(GX_TEVSTAGE1, GX_TEV_KASEL_1);
        gxutil_set_tev_color_in(GX_TEVSTAGE1, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_KONST);
        gxutil_set_tev_color_op(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        if (flag) {
            gxutil_set_tev_alpha_in(GX_TEVSTAGE1, GX_CA_ZERO, GX_CA_TEXA, GX_CA_APREV, GX_CA_ZERO);
        } else {
            gxutil_set_tev_alpha_in(GX_TEVSTAGE1, GX_CA_KONST, GX_CA_ZERO, GX_CA_TEXA, GX_CA_APREV);
        }
        gxutil_set_tev_alpha_op(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        gxutil_set_tev_color_in(GX_TEVSTAGE2, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_TEXC);
        gxutil_set_tev_color_op(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        gxutil_set_tev_alpha_in(GX_TEVSTAGE2, GX_CA_ZERO, GX_CA_A1, GX_CA_APREV, GX_CA_ZERO);
        gxutil_set_tev_alpha_op(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        gxutil_set_chan_ctrl(GX_COLOR0A0, GX_FALSE, GX_SRC_REG, GX_SRC_REG, GX_LIGHT_NULL, GX_DF_CLAMP, GX_AF_NONE);
        gxutil_set_z_mode(GX_TRUE, GX_ALWAYS, GX_FALSE);
        gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
        gxutil_enable_fog(0);
        gxutil_set_cull_mode(GX_CULL_BACK);
        screfc_blur_finish(effect, quad);
        break;

    case 36:
        /* image 2 drawn where depth image 0 passes and image 1 does not, in the konst colour */
        screfc_quad_init(quad, effect);
        color.a = 0xFF;
        GXSetTevColor(GX_TEVREG1, color);
        color.a = 0xFE;
        GXSetTevColor(GX_TEVREG0, color);
        gxutil_nop();
        gxutil_set_vtx_desc_direct(0x2200);
        gxutil_set_num_chans(0);
        gxutil_set_num_tex_gens(1);
        gxutil_set_num_tev_stages(3);
        gxutil_set_num_ind_stages(0);
        gxutil_set_tev_direct(GX_TEVSTAGE0);
        gxutil_set_tev_direct(GX_TEVSTAGE1);
        gxutil_set_tev_direct(GX_TEVSTAGE2);
        gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
        gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
        gxutil_set_tev_order(GX_TEVSTAGE1, GX_TEXCOORD0, GX_TEXMAP1, GX_COLOR_NULL);
        gxutil_set_tev_order(GX_TEVSTAGE2, GX_TEXCOORD0, GX_TEXMAP2, GX_COLOR_NULL);
        gxutil_set_tev_swap_mode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
        gxutil_set_tev_swap_mode(GX_TEVSTAGE1, GX_TEV_SWAP0, GX_TEV_SWAP0);
        gxutil_set_tev_swap_mode(GX_TEVSTAGE2, GX_TEV_SWAP0, GX_TEV_SWAP0);
        gxutil_set_tev_kalpha_sel(GX_TEVSTAGE0, GX_TEV_KASEL_1);
        gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO);
        gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_TEXA, GX_CA_A0, GX_CA_KONST, GX_CA_ZERO);
        gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_COMP_A8_GT, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        gxutil_set_tev_color_in(GX_TEVSTAGE1, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO);
        gxutil_set_tev_color_op(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        gxutil_set_tev_alpha_in(GX_TEVSTAGE1, GX_CA_ZERO, GX_CA_TEXA, GX_CA_APREV, GX_CA_ZERO);
        gxutil_set_tev_alpha_op(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        gxutil_set_tev_kcolor_sel(GX_TEVSTAGE2, GX_TEV_KCSEL_1);
        gxutil_set_tev_color_in(GX_TEVSTAGE2, GX_CC_KONST, GX_CC_ZERO, GX_CC_TEXC, GX_CC_ZERO);
        gxutil_set_tev_color_op(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        gxutil_set_tev_alpha_in(GX_TEVSTAGE2, GX_CA_ZERO, GX_CA_TEXA, GX_CA_APREV, GX_CA_ZERO);
        gxutil_set_tev_alpha_op(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        gxutil_set_chan_ctrl(GX_COLOR0A0, GX_FALSE, GX_SRC_REG, GX_SRC_REG, GX_LIGHT_NULL, GX_DF_CLAMP, GX_AF_NONE);
        gxutil_set_z_mode(GX_TRUE, GX_ALWAYS, GX_FALSE);
        gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
        gxutil_enable_fog(0);
        gxutil_set_cull_mode(GX_CULL_BACK);
        screfc_blur_finish(effect, quad);
        break;

    case 16: {
        /* outlines: the image drawn four times shifted by 2 pixels diagonally, only where its alpha
         * differs */
        s32 i;
        u32 mtx;

        screfc_quad_init(quad, effect);
        mathutil_mtxA_from_identity();
        GXLoadTexMtxImm(g_mtxa, GX_TEXMTX0, GX_MTX2x4);
        screfc_load_shift_mtx(effect, 2.0f, 2.0f, GX_TEXMTX1);
        screfc_load_shift_mtx(effect, 2.0f, -2.0f, GX_TEXMTX2);
        screfc_load_shift_mtx(effect, -2.0f, -2.0f, GX_TEXMTX3);
        screfc_load_shift_mtx(effect, -2.0f, 2.0f, GX_TEXMTX4);
        gxutil_nop();
        gxutil_set_vtx_desc_direct(0x2200);
        gxutil_set_num_tex_gens(2);
        gxutil_set_num_chans(0);
        gxutil_set_num_tev_stages(2);
        gxutil_set_num_ind_stages(0);
        gxutil_set_tev_swap_mode_table(GX_TEV_SWAP2, GX_CH_RED, GX_CH_GREEN, GX_CH_BLUE, GX_CH_BLUE);
        gxutil_set_tev_direct(GX_TEVSTAGE0);
        gxutil_set_tev_swap_mode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP2);
        gxutil_set_tev_direct(GX_TEVSTAGE1);
        gxutil_set_tev_swap_mode(GX_TEVSTAGE1, GX_TEV_SWAP0, GX_TEV_SWAP2);
        gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
        gxutil_set_tev_op(GX_TEVSTAGE0, GX_REPLACE);
        gxutil_set_tev_order(GX_TEVSTAGE1, GX_TEXCOORD1, GX_TEXMAP0, GX_COLOR_NULL);
        gxutil_set_tev_color_in(GX_TEVSTAGE1, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO);
        gxutil_set_tev_color_op(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        gxutil_set_tev_alpha_in(GX_TEVSTAGE1, GX_CA_TEXA, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
        gxutil_set_tev_alpha_op(GX_TEVSTAGE1, GX_TEV_SUB, GX_TB_ZERO, GX_CS_SCALE_1, GX_FALSE, GX_TEVPREV);
        GXSetAlphaCompare(GX_GREATER, 1, GX_AOP_AND, GX_LESS, 0xFF);
        gxutil_set_z_mode(GX_TRUE, GX_ALWAYS, GX_FALSE);
        gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX0, GX_FALSE, GX_PTIDENTITY);
        for (i = 0, mtx = GX_TEXMTX1; i < 4; i++, mtx += 3) {
            gxutil_set_tex_coord_gen(GX_TEXCOORD1, GX_TG_MTX2x4, GX_TG_TEX0, mtx, GX_FALSE, GX_PTIDENTITY);
            draw_quad(quad, &effect->rect, &effect->area);
        }
        break;
    }

    case 23:
        screfc_draw_noise();
        break;

    case 24:
        /* the noise turns white, then the effect ends */
        if (s_screfc_noise_color.r < 0xFF) {
            s_screfc_noise_color.r++;
        }
        if (s_screfc_noise_color.g < 0xFF) {
            s_screfc_noise_color.g++;
        }
        if (s_screfc_noise_color.b < 0xFF) {
            s_screfc_noise_color.b++;
        }
        if (s_screfc_noise_color.a < 0xFF) {
            s_screfc_noise_color.a++;
        }
        if (s_screfc_noise_color.r == 0xFF && s_screfc_noise_color.g == 0xFF && s_screfc_noise_color.b == 0xFF &&
            s_screfc_noise_color.a == 0xFF) {
            screfc_end(effect);
            break;
        }
        s_screfc_noise_scale_a = s_screfc_noise_scale_a + 0.01f * (1.0f - s_screfc_noise_scale_a);
        /* sic: moved by the distance of the other one */
        s_screfc_noise_scale_b = s_screfc_noise_scale_b + 0.01f * (1.0f - s_screfc_noise_scale_a);
        screfc_draw_noise();
        break;

    case 25:
        /* the image as it is */
        screfc_quad_init(quad, effect);
        gxutil_nop();
        gxutil_set_vtx_desc_direct(0x2200);
        gxutil_set_num_tex_gens(1);
        gxutil_set_num_chans(0);
        gxutil_set_num_tev_stages(1);
        gxutil_set_num_ind_stages(0);
        gxutil_set_tev_op(GX_TEVSTAGE0, GX_REPLACE);
        gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
        gxutil_set_z_mode(GX_TRUE, GX_ALWAYS, GX_FALSE);
        gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX0, GX_FALSE, GX_PTIDENTITY);
        mathutil_mtxA_from_identity();
        GXLoadTexMtxImm(g_mtxa, GX_TEXMTX0, GX_MTX2x4);
        draw_quad(quad, &effect->rect, &effect->area);
        break;

    case 26:
        screfc_quad_init(quad, effect);
        screfc_setup_warp(effect);
        draw_quad(quad, &effect->rect, &effect->area);
        break;

    case 27:
        screfc_quad_init(quad, effect);
        screfc_setup_warp(effect);
        sprite_setup_secondary_stage(&s_screfc_sprite, GX_TEVSTAGE1, GX_TEXCOORD1, GX_TEXMAP2, GX_TEXMTX1);
        gxutil_set_num_tex_gens(2);
        gxutil_set_num_tev_stages(2);
        draw_quad(quad, &effect->rect, &effect->area);
        break;

    case 28:
        /* the depth image (green and blue as a 16-bit depth) compared with a konst depth: white where it is
         * farther */
        gxutil_set_num_chans(0);
        gxutil_set_num_tex_gens(1);
        gxutil_set_num_tev_stages(1);
        gxutil_set_num_ind_stages(0);
        gxutil_set_tev_direct(GX_TEVSTAGE0);
        gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
        gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
        gxutil_set_tev_swap_mode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
        gxutil_set_tev_op(GX_TEVSTAGE0, GX_REPLACE);
        gxutil_set_tev_swap_mode_table(GX_TEV_SWAP2, GX_CH_ALPHA, GX_CH_GREEN, GX_CH_BLUE, GX_CH_ALPHA);
        gxutil_set_tev_swap_mode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP2);
        color.r = 0xF0;
        color.g = 0xFF;
        gxutil_set_tev_kcolor(GX_KCOLOR0, color);
        gxutil_set_tev_kcolor_sel(GX_TEVSTAGE0, GX_TEV_KCSEL_K0);
        gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_TEXC, GX_CC_KONST, GX_CC_ONE, GX_CC_ZERO);
        gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_COMP_GR16_GT, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_INVDSTCLR, GX_BL_INVSRCCLR, GX_LO_CLEAR);
        draw_quad(quad, &effect->rect, &effect->area);
        break;

    case SCREFC_KIND_SAND: {
        /* heat haze: the image warped by the noise texture (texture map 1) scrolling upwards */
        f32 ind_mtx[2][3];
        Mtx mtx;

        gxutil_set_tev_ind_warp(GX_TEVSTAGE0, GX_INDTEXSTAGE0, GX_TRUE, GX_FALSE, GX_ITM_0);
        gxutil_set_num_tev_stages(1);
        gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
        gxutil_set_num_ind_stages(1);
        gxutil_set_ind_tex_order(GX_INDTEXSTAGE0, GX_TEXCOORD1, GX_TEXMAP1);
        gxutil_set_num_tex_gens(2);
        gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
        gxutil_set_tex_coord_gen(GX_TEXCOORD1, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX2, GX_FALSE, GX_PTIDENTITY);
        gxutil_set_num_chans(1);
        gxutil_set_chan_ctrl(GX_COLOR0, GX_FALSE, GX_SRC_REG, GX_SRC_REG, GX_LIGHT_NULL, GX_DF_NONE, GX_AF_NONE);
        gxutil_set_chan_ctrl(GX_ALPHA0, GX_FALSE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHT_NULL, GX_DF_NONE, GX_AF_NONE);
        gxutil_load_tex_obj(s_screfc_noise.tex, GX_TEXMAP1);
        ind_mtx[0][0] = 0.0f;
        ind_mtx[0][1] = 0.0f;
        ind_mtx[0][2] = 0.003f;
        ind_mtx[1][0] = 0.0f;
        ind_mtx[1][1] = 0.0f;
        ind_mtx[1][2] = 0.003f;
        gxutil_set_ind_tex_mtx(GX_ITM_0, (const f32(*)[3])ind_mtx, 1);
        gxutil_set_ind_tex_coord_scale(GX_INDTEXSTAGE0, GX_ITS_1, GX_ITS_1);
        mathutil_mtx_from_identity(mtx);
        mtx[0][0] = 5.0f;
        mtx[1][1] = 15.0f;
        mtx[0][3] = 0.0f;
        mtx[1][3] = 0.01f * (f32)(u32)g_frame_counter;
        GXLoadTexMtxImm(mtx, GX_TEXMTX2, GX_MTX2x4);
        gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_TEXC);
        gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_RASA);
        gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
        gxutil_set_z_mode(GX_TRUE, GX_ALWAYS, GX_FALSE);
        draw_quad_depth_alpha(quad, &effect->rect, &effect->area);
        break;
    }

    case 30:
        /* the 16-bit depth of image 0 against the konst depth, then 8-bit red against konst 1 */
        gxutil_set_num_chans(0);
        gxutil_set_num_tex_gens(1);
        gxutil_set_num_tev_stages(2);
        gxutil_set_num_ind_stages(0);
        gxutil_set_tev_direct(GX_TEVSTAGE0);
        gxutil_set_tev_direct(GX_TEVSTAGE1);
        gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
        gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
        gxutil_set_tev_order(GX_TEVSTAGE1, GX_TEXCOORD0, GX_TEXMAP1, GX_COLOR_NULL);
        gxutil_set_tev_swap_mode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
        gxutil_set_tev_swap_mode(GX_TEVSTAGE1, GX_TEV_SWAP0, GX_TEV_SWAP0);
        gxutil_set_tev_swap_mode_table(GX_TEV_SWAP2, GX_CH_ALPHA, GX_CH_GREEN, GX_CH_BLUE, GX_CH_ALPHA);
        gxutil_set_tev_swap_mode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP2);
        color.r = (u8)s_screfc_noise.tev_color0_rg;
        color.g = (u8)(s_screfc_noise.tev_color0_rg >> 8);
        color.a = (u8)s_screfc_noise.tev_color0_a;
        GXSetTevColor(GX_TEVREG0, color);
        gxutil_set_tev_kcolor(GX_KCOLOR0, color);
        gxutil_set_tev_kcolor_sel(GX_TEVSTAGE0, GX_TEV_KCSEL_K0);
        gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_TEXC, GX_CC_KONST, GX_CC_A0, GX_CC_ZERO);
        gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_COMP_GR16_GT, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO);
        gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        color_b.r = (u8)s_screfc_noise.kcolor1_r;
        gxutil_set_tev_kcolor(GX_KCOLOR1, color_b);
        gxutil_set_tev_kcolor_sel(GX_TEVSTAGE1, GX_TEV_KCSEL_K1);
        gxutil_set_tev_color_in(GX_TEVSTAGE1, GX_CC_TEXC, GX_CC_KONST, GX_CC_CPREV, GX_CC_CPREV);
        gxutil_set_tev_color_op(GX_TEVSTAGE1, GX_TEV_COMP_R8_GT, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        gxutil_set_tev_alpha_in(GX_TEVSTAGE1, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO);
        gxutil_set_tev_alpha_op(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_ONE, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
        draw_quad(quad, &effect->rect, &effect->area);
        break;

    case 31:
        screfc_quad_init(quad, effect);
        GXSetTevColor(GX_TEVREG0, color);
        draw_quad(quad, &effect->rect, &effect->area);
        break;

    case 32: {
        /* two-plane image to RGB: luminance (image 0) plus colour difference (image 1) through konst
         * colour matrices */
        GXColorS10 offset = {-111, 0, -138, 68};
        GXColor k0 = {0x66, 0x00, 0xFF, 0x32};
        GXColor k1 = {0x94, 0x00, 0x94, 0x94};
        GXColor k2 = {0xCB, 0x00, 0x05, 0xCF};
        GXColor k3 = {0x00, 0xFF, 0x00, 0x00};

        screfc_quad_init(quad, effect);
        gxutil_set_num_tex_gens(2);
        gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
        gxutil_set_tex_coord_gen(GX_TEXCOORD1, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
        gxutil_set_num_tev_stages(4);
        gxutil_set_tev_direct(GX_TEVSTAGE0);
        gxutil_set_tev_direct(GX_TEVSTAGE1);
        gxutil_set_tev_direct(GX_TEVSTAGE2);
        gxutil_set_tev_direct(GX_TEVSTAGE3);
        gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP1, GX_COLOR_NULL);
        gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_TEXC, GX_CC_KONST, GX_CC_C0);
        gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_FALSE, GX_TEVPREV);
        gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_TEXA, GX_CA_KONST, GX_CA_A0);
        gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_SUB, GX_TB_ZERO, GX_CS_SCALE_1, GX_FALSE, GX_TEVPREV);
        gxutil_set_tev_kcolor_sel(GX_TEVSTAGE0, GX_TEV_KCSEL_K0);
        gxutil_set_tev_kalpha_sel(GX_TEVSTAGE0, GX_TEV_KASEL_K0_A);
        gxutil_set_tev_swap_mode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP1);
        gxutil_set_tev_order(GX_TEVSTAGE1, GX_TEXCOORD1, GX_TEXMAP0, GX_COLOR_NULL);
        gxutil_set_tev_color_in(GX_TEVSTAGE1, GX_CC_ZERO, GX_CC_TEXC, GX_CC_KONST, GX_CC_CPREV);
        gxutil_set_tev_color_op(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_FALSE, GX_TEVPREV);
        gxutil_set_tev_alpha_in(GX_TEVSTAGE1, GX_CA_ZERO, GX_CA_TEXA, GX_CA_KONST, GX_CA_APREV);
        gxutil_set_tev_alpha_op(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_FALSE, GX_TEVPREV);
        gxutil_set_tev_kcolor_sel(GX_TEVSTAGE1, GX_TEV_KCSEL_K1);
        gxutil_set_tev_kalpha_sel(GX_TEVSTAGE1, GX_TEV_KASEL_K1_A);
        gxutil_set_tev_swap_mode(GX_TEVSTAGE1, GX_TEV_SWAP0, GX_TEV_SWAP0);
        gxutil_set_tev_order(GX_TEVSTAGE2, GX_TEXCOORD0, GX_TEXMAP1, GX_COLOR_NULL);
        gxutil_set_tev_color_in(GX_TEVSTAGE2, GX_CC_ZERO, GX_CC_TEXC, GX_CC_KONST, GX_CC_CPREV);
        gxutil_set_tev_color_op(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        gxutil_set_tev_alpha_in(GX_TEVSTAGE2, GX_CA_ZERO, GX_CA_TEXA, GX_CA_KONST, GX_CA_APREV);
        gxutil_set_tev_alpha_op(GX_TEVSTAGE2, GX_TEV_SUB, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        gxutil_set_tev_kcolor_sel(GX_TEVSTAGE2, GX_TEV_KCSEL_K2);
        gxutil_set_tev_kalpha_sel(GX_TEVSTAGE2, GX_TEV_KASEL_K2_A);
        gxutil_set_tev_swap_mode(GX_TEVSTAGE2, GX_TEV_SWAP0, GX_TEV_SWAP2);
        gxutil_set_tev_order(GX_TEVSTAGE3, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR_NULL);
        gxutil_set_tev_color_in(GX_TEVSTAGE3, GX_CC_CPREV, GX_CC_APREV, GX_CC_KONST, GX_CC_ZERO);
        gxutil_set_tev_color_op(GX_TEVSTAGE3, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        gxutil_set_tev_alpha_in(GX_TEVSTAGE3, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO);
        gxutil_set_tev_alpha_op(GX_TEVSTAGE3, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        gxutil_set_tev_swap_mode(GX_TEVSTAGE3, GX_TEV_SWAP0, GX_TEV_SWAP0);
        gxutil_set_tev_kcolor_sel(GX_TEVSTAGE3, GX_TEV_KCSEL_K3);
        GXSetTevColorS10(GX_TEVREG0, offset);
        gxutil_set_tev_kcolor(GX_KCOLOR0, k0);
        gxutil_set_tev_kcolor(GX_KCOLOR1, k1);
        gxutil_set_tev_kcolor(GX_KCOLOR2, k2);
        gxutil_set_tev_kcolor(GX_KCOLOR3, k3);
        gxutil_set_tev_swap_mode_table(GX_TEV_SWAP0, GX_CH_RED, GX_CH_GREEN, GX_CH_BLUE, GX_CH_ALPHA);
        gxutil_set_tev_swap_mode_table(GX_TEV_SWAP1, GX_CH_RED, GX_CH_ALPHA, GX_CH_ALPHA, GX_CH_ALPHA);
        gxutil_set_tev_swap_mode_table(GX_TEV_SWAP2, GX_CH_RED, GX_CH_RED, GX_CH_ALPHA, GX_CH_RED);
        gxutil_set_num_chans(0);
        gxutil_set_num_ind_stages(0);
        gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
        draw_quad(quad, &effect->rect, &effect->area);
        gxutil_invalidate_state_cache();
        break;
    }

    case 33:
        /* the image with alpha 255 - s_screfc_noise.image_alpha_cut */
        color.a = 0xFF - s_screfc_noise.image_alpha_cut;
        GXSetTevColor(GX_TEVREG0, color);
        gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_TEXC, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO);
        gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_A0);
        gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        draw_quad(quad, &effect->rect, &effect->area);
        break;

    case 34:
        /* image 0 minus image 1, plus image 2 tinted by the konst colour */
        gxutil_set_num_chans(0);
        gxutil_set_num_tex_gens(1);
        gxutil_set_num_tev_stages(3);
        gxutil_set_num_ind_stages(0);
        gxutil_set_tev_direct(GX_TEVSTAGE0);
        gxutil_set_tev_direct(GX_TEVSTAGE1);
        gxutil_set_tev_direct(GX_TEVSTAGE2);
        gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
        gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
        gxutil_set_tev_order(GX_TEVSTAGE1, GX_TEXCOORD0, GX_TEXMAP1, GX_COLOR_NULL);
        gxutil_set_tev_order(GX_TEVSTAGE2, GX_TEXCOORD0, GX_TEXMAP2, GX_COLOR_NULL);
        gxutil_set_tev_swap_mode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
        gxutil_set_tev_swap_mode(GX_TEVSTAGE1, GX_TEV_SWAP0, GX_TEV_SWAP0);
        gxutil_set_tev_swap_mode(GX_TEVSTAGE2, GX_TEV_SWAP0, GX_TEV_SWAP0);
        gxutil_set_tev_op(GX_TEVSTAGE0, GX_REPLACE);
        gxutil_set_tev_color_in(GX_TEVSTAGE1, GX_CC_ZERO, GX_CC_TEXC, GX_CC_ONE, GX_CC_CPREV);
        gxutil_set_tev_color_op(GX_TEVSTAGE1, GX_TEV_SUB, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        gxutil_set_tev_alpha_in(GX_TEVSTAGE1, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO);
        gxutil_set_tev_alpha_op(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        gxutil_set_tev_kcolor(GX_KCOLOR0, color);
        gxutil_set_tev_kcolor_sel(GX_TEVSTAGE2, GX_TEV_KCSEL_K0);
        gxutil_set_tev_color_in(GX_TEVSTAGE2, GX_CC_CPREV, GX_CC_KONST, GX_CC_TEXC, GX_CC_ZERO);
        gxutil_set_tev_color_op(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        gxutil_set_tev_alpha_in(GX_TEVSTAGE2, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO);
        gxutil_set_tev_alpha_op(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        gxutil_set_num_tev_stages(3);
        gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
        draw_quad(quad, &effect->rect, &effect->area);
        break;

    default:
        break;
    }
}

/* Draws `quad` (screen coordinates relative to the rectangle, moved by draw_x / draw_y) with the texture
 * coordinates of the rectangle inside the copied area. */
/* @orig main_rel 0x00075D84 */
static void draw_quad(const Vec* quad, const ScreenEffectRect* rect, const ScreenEffectArea* area) {
    f32 t[4];
    f32 s[4];
    s32 bottom;
    s32 i;

    s[3] = s[0] = (f32)(rect->left - area->left) / (f32)area->width;
    s[2] = s[1] = (f32)(rect->left + rect->width - area->left) / (f32)area->width;
    t[1] = t[0] = (f32)((s32)((f32)(rect->top * video_get_xfb_height()) / 480.0f) - area->top) / (f32)area->height;
    bottom = (s32)((f32)(rect->height * video_get_xfb_height()) / 480.0f);
    t[3] = t[2] = (f32)((s32)((f32)(rect->top * video_get_xfb_height()) / 480.0f) + bottom - area->top) /
                  (f32)area->height;
    for (i = 0; i < 4; i++) {
        if (!(s[i] > 1.0f ? FALSE : (s[i] < 0.0f ? FALSE : TRUE)) ||
            !(t[i] > 1.0f ? FALSE : (t[i] < 0.0f ? FALSE : TRUE))) {
            GAME_PANIC_AT("screen_effect.c", 1939, "Error!: draw_quad   (s,t) is wrong\n");
        }
    }
    GXBegin(GX_QUADS, GX_VTXFMT0, 4);
    GXPosition3f32(quad[0].x + (f32)rect->draw_x, quad[0].y + (f32)rect->draw_y, 0.0f);
    GXTexCoord2f32(s[0], t[0]);
    GXPosition3f32(quad[1].x + (f32)rect->draw_x, quad[1].y + (f32)rect->draw_y, 0.0f);
    GXTexCoord2f32(s[1], t[1]);
    GXPosition3f32(quad[2].x + (f32)rect->draw_x, quad[2].y + (f32)rect->draw_y, 0.0f);
    GXTexCoord2f32(s[2], t[2]);
    GXPosition3f32(quad[3].x + (f32)rect->draw_x, quad[3].y + (f32)rect->draw_y, 0.0f);
    GXTexCoord2f32(s[3], t[3]);
}

/* Advances the frame of `effect` by `frames`; the effect ends after frame 40. */
/* @orig main_rel 0x000761B8 */
static void screfc_advance(ScreenEffect* effect, s32 frames) {
    effect->frame += frames;
    if ((f32)effect->frame > 40.0f) {
        screfc_end(effect);
    }
}

/* Copies the frame into the images of the running effects, after the scene was drawn: main_prolog calls it twice
 * in a pass of its loop (without, then with final after screfc_draw), not when the frame is skipped.
 * With `final` the SCREFC_KIND_CAPTURE effects first take their one copy and end. */
/* @orig main_rel 0x00076218 */
void screfc_capture(BOOL final) {
    BOOL copied = FALSE;
    u8 i;

    /* With final, every SCREFC_KIND_CAPTURE effect copies image 0 (its cache range invalidated first) and ends. */
    if (final) {
        for (i = 0; i < SCREFC_MAX; i++) {
            ScreenEffect* effect = &s_screfc_work[i];

            if (effect->kind == SCREFC_KIND_CAPTURE) {
                DCInvalidateRange(effect->image[0], effect->image_size[0]);
                screfc_copy_image(effect, 0);
                screfc_end(effect);
                copied = TRUE;
            }
        }
    }
    /* Every effect with kind not 0 and skip 0 counts as copied (GXInvalidateTexAll at the end). With final: kind
     * 14 copies image 2, kinds 23 and 24 images 0 and 1. */
    for (i = 0; i < SCREFC_MAX; i++) {
        ScreenEffect* effect = &s_screfc_work[i];
        s32 kind = effect->kind;

        if (kind == 0 || effect->skip != 0) {
            continue;
        }
        if (final) {
            if (kind < 23) {
                if (kind == 14) {
                    screfc_copy_image(effect, 2);
                }
            } else if (kind < 25) {
                screfc_copy_image(effect, 0);
                screfc_copy_image(effect, 1);
            }
        } else {
            /* Without final: kinds 1-7 copy image 0 when their frame is 0; 8-11 image 0 when frame is 0 and image 1;
             * 12, 13, 15, 36 images 0, 1, 2; 14, 30 images 0, 1; 16, 25-29, 33, 35 image 0; 34 image 2, then the
             * sphere's back faces are drawn and copied to image 0 and its front faces to image 1. */
            switch (kind) {
            case 1:
            case 2:
            case 3:
            case 4:
            case 5:
            case 6:
            case 7:
                if (effect->frame == 0) {
                    screfc_copy_image(effect, 0);
                }
                break;
            case 8:
            case 9:
            case 10:
            case 11:
                if (effect->frame == 0) {
                    screfc_copy_image(effect, 0);
                }
                screfc_copy_image(effect, 1);
                break;
            case 12:
            case 13:
            case 15:
            case 36:
                screfc_copy_image(effect, 0);
                screfc_copy_image(effect, 1);
                screfc_copy_image(effect, 2);
                break;
            case 14:
            case 30:
                screfc_copy_image(effect, 0);
                screfc_copy_image(effect, 1);
                break;
            case 16:
            case 25:
            case 26:
            case 27:
            case 28:
            case 29:
            case 33:
            case 35:
                screfc_copy_image(effect, 0);
                break;
            case 34:
                screfc_copy_image(effect, 2);
                screfc_draw_sphere_back_faces();
                screfc_copy_image(effect, 0);
                screfc_draw_sphere_front_faces();
                screfc_copy_image(effect, 1);
                break;
            default:
                break;
            }
        }
        copied = TRUE;
    }
    if (copied) {
        GXInvalidateTexAll();
    }
}

/* Copies the effect's area of the frame into image `slot`. */
/* @orig main_rel 0x00076448 */
static void screfc_copy_image(ScreenEffect* effect, u8 slot) {
    const ScreenEffectFormat* format = &s_screfc_formats[s_screfc_kinds[effect->kind].image_fmt[slot]];

    gxutil_set_tex_copy_src((u16)effect->area.left, (u16)effect->area.top, (u16)effect->area.width,
                            (u16)effect->area.height);
    gxutil_set_tex_copy_dst((u16)effect->tex_width, (u16)effect->tex_height, format->copy_fmt,
                            (GXBool)effect->rect.half_size);
    GXCopyTex(effect->image[slot], GX_FALSE);
}

/* "ScrefcSetMode": starts an effect of `kind` on `rect` (NULL: the whole screen); with `alloc_images`
 * its image buffers are allocated, otherwise screfc_set_image must give them. Returns the effect's id,
 * SCREFC_NONE while effects are disabled or for an invalid kind. */
/* @orig main_rel 0x00076504 */
u8 screfc_set_mode(s32 kind, const ScreenEffectRect* rect, BOOL alloc_images) {
    ScreenEffect* effect = NULL;
    u8 id;
    u8 slot;

    if (s_screfc_disabled != 0) {
        return SCREFC_NONE;
    }
    if (kind == 0 || kind >= SCREFC_KIND_NUM) {
        return SCREFC_NONE;
    }
    for (id = 0; id < SCREFC_MAX; id++) {
        effect = &s_screfc_work[id];
        if (effect->kind == 0) {
            break;
        }
    }
    if (id >= SCREFC_MAX) {
        GAME_PANIC_AT("screen_effect.c", 2169, "Error!: ScrefcSetMode   Manager is Full\n");
    }
    screfc_reset(effect);
    effect->kind = kind;
    screfc_init_kind(effect->kind);
    screfc_set_mode_locsize(effect, rect);
    screfc_calc_image_sizes(effect);
    for (slot = 0; slot < s_screfc_kinds[effect->kind].image_count; slot++) {
        if (alloc_images) {
            screfc_alloc_image(effect, slot);
            screfc_init_tex_obj(effect, slot);
        } else {
            effect->image[slot] = NULL;
        }
    }
    screfc_changed();
    return id;
}

/* Clears `effect` (whole screen, no images). */
/* @orig main_rel 0x00076650 */
static void screfc_reset(ScreenEffect* effect) {
    s16 height;

    effect->rect.draw_y = 0;
    effect->rect.draw_x = 0;
    effect->rect.top = 0;
    effect->rect.left = 0;
    effect->rect.width = 640;
    effect->rect.height = 480;
    effect->rect.half_size = 0;
    effect->area.top = 0;
    effect->area.left = 0;
    effect->tex_width = 640;
    effect->area.width = 640;
    height = (s16)video_get_efb_height();
    effect->tex_height = height;
    effect->area.height = height;
    effect->kind = 0;
    effect->frame = 0;
    effect->zoom = 1.0f;
    effect->draw = NULL;
    effect->skip = 0;
    effect->image[0] = NULL;
    effect->image_external[0] = 0;
    effect->image[1] = NULL;
    effect->image_external[1] = 0;
    effect->image[2] = NULL;
    effect->image_external[2] = 0;
    effect->image[3] = NULL;
    effect->image_external[3] = 0;
    effect->image[4] = NULL;
    effect->image_external[4] = 0;
}

/* "ScrefcSetModeLocsize": sets the rectangle of `effect` and the area of the frame its images copy. */
/* @orig main_rel 0x00076704 */
static void screfc_set_mode_locsize(ScreenEffect* effect, const ScreenEffectRect* rect) {
    if (rect != NULL) {
        if (rect->width <= 1 || rect->height <= 1) {
            GAME_PANIC_AT("screen_effect.c", 2262, "Error!: ScrefcSetModeLocsize   Copy size is zero.\n");
        }
        effect->rect = *rect;
    } else {
        effect->rect.left = 0;
        effect->rect.top = 0;
        effect->rect.width = 640;
        effect->rect.height = 480;
        effect->rect.draw_x = 0;
        effect->rect.draw_y = 0;
        effect->rect.half_size = 0;
    }
    effect->area.left = effect->rect.left;
    effect->area.top = (s16)(s32)((f32)(effect->rect.top * video_get_xfb_height()) / 480.0f);
    effect->area.left = effect->area.left - effect->area.left % 2;
    effect->area.top = effect->area.top - effect->area.top % 2;
    effect->area.width = effect->rect.width + effect->rect.left - effect->area.left;
    effect->area.height = (s16)(s32)(
        (f32)((effect->rect.height + effect->rect.top - effect->area.top) * video_get_xfb_height()) / 480.0f);
    if (effect->area.width % 8 > 0) {
        effect->area.width = (effect->area.width / 8 + 1) * 8;
    }
    if (effect->area.height % 8 > 0) {
        effect->area.height = (effect->area.height / 8 + 1) * 8;
    }
    if (effect->rect.half_size) {
        effect->tex_width = effect->area.width / 2;
        effect->tex_height = effect->area.height / 2;
    } else {
        effect->tex_width = effect->area.width;
        effect->tex_height = effect->area.height;
    }
}

/* Computes the buffer size of every image of `effect`. */
/* @orig main_rel 0x00076964 */
static void screfc_calc_image_sizes(ScreenEffect* effect) {
    s32 i;

    for (i = 0; i < s_screfc_kinds[effect->kind].image_count; i++) {
        effect->image_size[i] =
            GXGetTexBufferSize((u16)effect->tex_width, (u16)effect->tex_height,
                               s_screfc_formats[s_screfc_kinds[effect->kind].image_fmt[i]].tex_fmt, GX_FALSE, 0);
    }
}

/* Allocates the buffer of image `slot` of `effect` (from s_screfc_heap). */
/* @orig main_rel 0x000769FC */
static void screfc_alloc_image(ScreenEffect* effect, u8 slot) {
    s_screfc_prev_heap = heap_set_current(s_screfc_heap);
    effect->image[slot] = alloc_malloc(g_main_heap, effect->image_size[slot], "screen_effect.c", 2329);
    effect->image_external[slot] = 0;
    heap_set_current(s_screfc_prev_heap);
}

/* Sets up the texture object of image `slot` of `effect`: format 3 (the noise pattern) is a repeating
 * 64x64 texture, format 8 has half the size of the images, the others their size. */
/* @orig main_rel 0x00076A94 */
static void screfc_init_tex_obj(ScreenEffect* effect, u8 slot) {
    u8 fmt = s_screfc_kinds[effect->kind].image_fmt[slot];
    s32 width;
    s32 height;

    if (fmt == 3) {
        width = 64;
        height = 64;
    } else if (fmt == 8) {
        width = effect->tex_width / 2;
        height = effect->tex_height / 2;
    } else {
        width = effect->tex_width;
        height = effect->tex_height;
    }
    if (fmt != 3) {
        GXInitTexObj(&effect->tex[slot], effect->image[slot], (u16)width, (u16)height, s_screfc_formats[fmt].tex_fmt,
                     GX_CLAMP, GX_CLAMP, GX_FALSE);
    } else {
        GXInitTexObj(&effect->tex[slot], effect->image[slot], (u16)width, (u16)height, s_screfc_formats[fmt].tex_fmt,
                     GX_REPEAT, GX_REPEAT, GX_FALSE);
    }
    GXInitTexObjLOD(&effect->tex[slot], GX_LINEAR, GX_LINEAR, 0.0f, 0.0f, 0.0f, GX_FALSE, GX_FALSE, GX_ANISO_1);
}

/* "screfc_set_skip": while `skip` is non-zero screfc_capture leaves the images of effect `id` alone. */
/* @orig main_rel 0x00076BD0 */
void screfc_set_skip(u8 id, u8 skip) {
    ScreenEffect* effect = &s_screfc_work[id];

    if (effect->kind != 0) {
        effect->skip = skip;
    }
}

/* Ends all running effects. */
/* @orig main_rel 0x00076BF8 */
void screfc_end_all(void) {
    u8 i;

    for (i = 0; i < SCREFC_MAX; i++) {
        ScreenEffect* effect = &s_screfc_work[i];

        if (effect->kind != 0) {
            screfc_end(effect);
        }
    }
}

/* Ends `effect`: frees its own image buffers and clears it. */
/* @orig main_rel 0x00076C60 */
static void screfc_end(ScreenEffect* effect) {
    u8 i;

    s_screfc_prev_heap = heap_set_current(s_screfc_heap);
    for (i = 0; i < s_screfc_kinds[effect->kind].image_count; i++) {
        if (effect->image_external[i] == 0) {
            alloc_free(g_main_heap, effect->image[i], "screen_effect.c", 2465);
            effect->image[i] = NULL;
        }
    }
    heap_set_current(s_screfc_prev_heap);
    screfc_reset(effect);
    screfc_changed();
}

/* Called after an effect was created, given an image or ended; empty in the retail game. */
/* @orig main_rel 0x00076DBC */
static void screfc_changed(void) {}

/* Sets up the colour and scales of the noise drawing (screfc_draw_noise) for a new effect of `kind`:
 * kind 17 takes a random colour of s_screfc_noise_colors, kinds 18-22 their own one; these and kind 23
 * draw the noise at full size; kind 24 starts it dark and a little smaller. */
/* @orig main_rel 0x00076DC0 */
static void screfc_init_kind(s32 kind) {
    if (kind == 17) {
        g_rand_seed = g_rand_seed * 0x676A4B6Bu + 0x33CBu;
        s_screfc_noise_color = s_screfc_noise_colors[((g_rand_seed >> 16) & 0x7FFF) % 5];
        kind = 23;
    } else if (kind >= 18 && kind < 23) {
        s_screfc_noise_color = s_screfc_noise_colors[(u32)(kind - 18) % 5];
        kind = 23;
    }
    if (kind == 23) {
        s_screfc_noise_scale_a = 1.0f;
        s_screfc_noise_scale_b = 1.0f;
    }
    if (kind == 24) {
        s_screfc_noise_color.r = 0x30;
        s_screfc_noise_scale_a = 0.95f;
        s_screfc_noise_scale_b = 0.95f;
        s_screfc_noise_color.g = 0x30;
        s_screfc_noise_color.b = 0x28;
        s_screfc_noise_color.a = 0x20;
    }
}

/* Draws the noise kinds (23, 24) over the whole screen: image 0 minus the noise colour, times image 1, the
 * texture coordinates scaled around the centre by s_screfc_noise_scale_a / _b. */
/* @orig main_rel 0x00076EB8 */
static void screfc_draw_noise(void) {
    f32 viewport[6];
    f32 s0;
    f32 t0;
    f32 s1;
    f32 t1;

    gxutil_set_tev_kcolor(GX_KCOLOR0, s_screfc_noise_color);
    gxutil_nop();
    gxutil_set_vtx_desc_direct(0x2200);
    gxutil_set_num_chans(0);
    gxutil_set_num_tex_gens(1);
    gxutil_set_num_tev_stages(2);
    gxutil_set_num_ind_stages(0);
    /* stage 0: texture 0 colour - konst colour; alpha 2 * (texture alpha + konst alpha) */
    gxutil_set_tev_direct(GX_TEVSTAGE0);
    gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
    gxutil_set_tev_swap_mode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
    gxutil_set_tev_kcolor_sel(GX_TEVSTAGE0, GX_TEV_KCSEL_K0);
    gxutil_set_tev_kalpha_sel(GX_TEVSTAGE0, GX_TEV_KASEL_K0_A);
    gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_KONST, GX_CC_ZERO, GX_CC_ZERO, GX_CC_TEXC);
    gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_SUB, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_TEXA, GX_CA_ZERO, GX_CA_ZERO, GX_CA_KONST);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_TRUE, GX_TEVPREV);
    /* stage 1: times texture 1; alpha 1 - previous alpha */
    gxutil_set_tev_direct(GX_TEVSTAGE1);
    gxutil_set_tev_swap_mode(GX_TEVSTAGE1, GX_TEV_SWAP0, GX_TEV_SWAP0);
    gxutil_set_tev_order(GX_TEVSTAGE1, GX_TEXCOORD0, GX_TEXMAP1, GX_COLOR_NULL);
    gxutil_set_tev_kalpha_sel(GX_TEVSTAGE1, GX_TEV_KASEL_1);
    gxutil_set_tev_color_in(GX_TEVSTAGE1, GX_CC_ZERO, GX_CC_CPREV, GX_CC_TEXC, GX_CC_ZERO);
    gxutil_set_tev_color_op(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE1, GX_CA_KONST, GX_CA_ZERO, GX_CA_APREV, GX_CA_ZERO);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_enable_fog(0);
    gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_ONE, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
    gxutil_set_cull_mode(GX_CULL_BACK);
    s0 = 0.5f - 0.5f * s_screfc_noise_scale_a;
    t0 = 0.5f - 0.5f * s_screfc_noise_scale_b;
    s1 = 0.5f + 0.5f * s_screfc_noise_scale_a;
    t1 = 0.5f + 0.5f * s_screfc_noise_scale_b;
    GXGetViewportv(viewport);
    GXSetViewport(0.0f, 0.0f, 640.0f, (f32)video_get_efb_height(), 0.0f, 1.0f);
    GXBegin(GX_QUADS, GX_VTXFMT7, 4);
    GXPosition3f32(0.0f, 0.0f, 0.0f);
    GXTexCoord2f32(s0, t0);
    GXPosition3f32(640.0f, 0.0f, 0.0f);
    GXTexCoord2f32(s1, t0);
    GXPosition3f32(640.0f, 480.0f, 0.0f);
    GXTexCoord2f32(s1, t1);
    GXPosition3f32(0.0f, 480.0f, 0.0f);
    GXTexCoord2f32(s0, t1);
    GXSetViewport(viewport[0], viewport[1], viewport[2], viewport[3], viewport[4], viewport[5]);
}

/* Kinds 26 and 27: the indirect texture warp set-up of the image. */
/* @orig main_rel 0x00077200 */
static void screfc_setup_warp(ScreenEffect* effect) {
    screfc_warp_setup_tev();
    screfc_warp_setup_ind_mtx();
    noise_update(effect);
}

/* Kinds 26 and 27: one TEV stage that replaces the colour with texture map 0 (the image) at texture coordinate
 * 0, moved by indirect stage 0 (texture map 1: image 1, the warp texture of noise_update, signed offsets). */
/* @orig main_rel 0x00077238 */
static void screfc_warp_setup_tev(void) {
    gxutil_set_cull_mode(GX_CULL_BACK);
    gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX0, GX_FALSE, GX_PTIDENTITY);
    gxutil_set_num_tex_gens(1);
    gxutil_set_num_tev_stages(1);
    gxutil_set_num_ind_stages(1);
    gxutil_set_num_chans(0);
    gxutil_set_ind_tex_order(GX_INDTEXSTAGE0, GX_TEXCOORD0, GX_TEXMAP1);
    gxutil_set_tev_ind_warp(GX_TEVSTAGE0, GX_INDTEXSTAGE0, GX_TRUE, GX_FALSE, GX_ITM_0);
    gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
    gxutil_set_tev_op(GX_TEVSTAGE0, GX_REPLACE);
}

/* Kinds 26 and 27: indirect matrix 0 = half the identity (scale exponent 1), no indirect coordinate scale and
 * the identity as texture matrix 0. */
/* @orig main_rel 0x000772E0 */
static void screfc_warp_setup_ind_mtx(void) {
    Mtx tex_mtx;
    Mtx ident;
    f32 ind_mtx[2][3];

    mathutil_mtx_from_identity(ident);
    ind_mtx[0][0] = 0.5f * ident[0][0];
    ind_mtx[0][1] = 0.5f * ident[0][1];
    ind_mtx[0][2] = 0.0f;
    ind_mtx[1][0] = 0.5f * ident[1][0];
    ind_mtx[1][1] = 0.5f * ident[1][1];
    ind_mtx[1][2] = 0.0f;
    gxutil_set_ind_tex_mtx(GX_ITM_0, (const f32(*)[3])ind_mtx, 1);
    gxutil_set_ind_tex_coord_scale(GX_INDTEXSTAGE0, GX_ITS_1, GX_ITS_1);
    mathutil_mtx_from_identity(tex_mtx);
    GXLoadTexMtxImm(tex_mtx, GX_TEXMTX0, GX_MTX2x4);
}

/* Width and height of the warp texture (image 1 of kinds 26 and 27, IA8). */
#define SCREFC_NOISE_TEX_SIZE 64

/* The game's random numbers, stepped inline (see g_rand_seed). */
static inline s32 screfc_rand(void) {
    g_rand_seed = g_rand_seed * 0x676A4B6Bu + 0x33CBu;
    return (s32)((g_rand_seed >> 16) & 0x7FFF);
}

/* "noise_update" (its error message): fills image 1 of `effect` (64 x 64 IA8 in 4 x 4 texel tiles) with the
 * offsets of the indirect warp (s, t; signed, stored + 0x80) in pattern s_screfc_noise_type (amplitude / cell
 * size a = s_screfc_noise_amp): 0, 1: one random horizontal offset per line (+-a); 2: random offsets per
 * texel; 3: horizontal waves of 16 lines growing with the frame; 4: a horizontal stretch shrinking over 30
 * frames; 5: square mosaic cells of 2a; 6: brick cells of a with random offsets; 7: brick cells with random
 * edges; 8: a horizontal glass lens (Snell's law, index 1.46); else none. Uses a random number per line. */
/* @orig main_rel 0x00077384 */
static void noise_update(ScreenEffect* effect) {
    u16 shift;
    s32 size;
    s32 i;
    s32 x;
    s32 y;

    /* the texture width as a power of two */
    shift = 0;
    size = 2;
    for (i = 2; i <= 10; i++) {
        size <<= 1;
        if (size == SCREFC_NOISE_TEX_SIZE) {
            shift = (u16)i;
        }
    }
    if (shift == 0) {
        GAME_PANIC_AT("screen_effect.c", 2847, "Error!:noise_update");
    }
    for (y = 0; y < SCREFC_NOISE_TEX_SIZE; y++) {
        s32 line_offset = screfc_rand() % (s_screfc_noise_amp * 2 + 1) - s_screfc_noise_amp;
        s32 tile_row = (y >> 2) << (shift + 2);
        s32 wave_line = y % 32;
        s32 wave_dist = y % 16 - 8;
        s32 tile_line = (y & 3) << 2;

        for (x = 0; x < SCREFC_NOISE_TEX_SIZE; x++) {
            s32 s;
            s32 t;
            u8* texel;

            switch (s_screfc_noise_type) {
            case 0:
                s = (s8)line_offset;
                t = 0;
                break;
            case 1:
                s = (s8)line_offset;
                t = 0;
                break;
            case 2:
                s = (s8)(screfc_rand() % (s_screfc_noise_amp * 2 + 1) - s_screfc_noise_amp);
                t = (s8)(screfc_rand() % (s_screfc_noise_amp * 2 + 1) - s_screfc_noise_amp);
                break;
            case 3: {
                /* MIN(127, ...) */
                f32 wave = (127.0f < (f32)((effect->frame * 2) % 64) * (0.2f * (f32)abs(wave_dist)))
                               ? 127.0f
                               : (f32)((effect->frame * 2) % 64) * (0.2f * (f32)abs(wave_dist));
                s32 offset = (s32)wave;

                s = (wave_line < 16) ? (s8)offset : (s8)-offset;
                t = 0;
                break;
            }
            case 4: {
                f32 stretch = (320.0f - (f32)x) * 0.25f;
                s8 base = (s8)(s32)((stretch < -128.0f) ? -128.0f : ((stretch > 127.0f) ? 127.0f : stretch));
                f64 offset = (f64)(base * (30 - effect->frame)) * (0.3 + 0.2f * (f32)abs(wave_dist));

                s = (s32)((offset < -128.0) ? -128.0 : ((offset > 127.0) ? 127.0 : offset));
                t = 0;
                break;
            }
            case 5: {
                s16 cell = (s16)(s_screfc_noise_amp * 2);
                s16 cx = (s16)(cell / 2 + cell * (x / cell));
                s16 cy = (s16)(cell / 2 + cell * (y / cell));
                s32 ds = cx - x;
                s32 dt = cy - y;

                s = (s8)((ds < -128) ? -128 : ((ds > 127) ? 127 : ds));
                t = (s8)((dt < -128) ? -128 : ((dt > 127) ? 127 : dt));
                break;
            }
            case 6: {
                s16 cell = (s16)s_screfc_noise_amp;
                s16 cx;
                s16 cy;

                if ((y / cell) % 2 != 0) {
                    cx = (s16)(cell / 2 + cell * (x / cell));
                } else {
                    cx = (s16)(cell * ((x - cell / 2) / cell));
                }
                cy = (s16)(cell / 2 + cell * (y / cell));
                s = (s8)(cx - x + screfc_rand() % (cell * 2) - cell);
                t = (s8)(cy - y + screfc_rand() % (cell * 2) - cell);
                break;
            }
            case 7: {
                s16 cell = (s16)s_screfc_noise_amp;
                s16 jx = (s16)(x + screfc_rand() % (cell / 2) - cell / 4);
                s16 jy = (s16)(y + screfc_rand() % (cell / 2) - cell / 4);
                s16 cx;
                s16 cy;

                if ((jy / cell) % 2 != 0) {
                    cx = (s16)(cell / 2 + cell * (jx / cell));
                } else {
                    cx = (s16)(cell * ((jx - cell / 2) / cell));
                }
                cy = (s16)(cell / 2 + cell * (jy / cell));
                s = (s8)(cx - jx);
                t = (s8)(cy - jy);
                break;
            }
            case 8: {
                /* the lens surface h(x) = 30 - 30 (x - 32)^2 / 1024; the slope angle against the refracted one */
                f32 curve = -30.0f * (1.0f / 1024.0f);
                f32 dx0 = (f32)x - 32.0f;
                f32 dx1 = (f32)(x + 1) - 32.0f;
                f32 h0 = 30.0f + curve * dx0 * dx0;
                f32 h1 = 30.0f + curve * dx1 * dx1;
                s16 slope = mathutil_atan(h1 - h0);
                s16 refracted = mathutil_asin(1.46f * mathutil_sin(slope));

                s = (s32)(-h0 * mathutil_tan((s16)(slope - refracted)));
                t = 0;
                break;
            }
            case 9:
            default:
                s = 0;
                t = 0;
                break;
            }
            texel = (u8*)effect->image[1] + ((tile_row | ((x >> 2) << 4) | (x & 3) | tile_line) << 1);
            texel[0] = (u8)(s + 0x80);
            texel[1] = (u8)(t + 0x80);
        }
    }
    DCFlushRange(effect->image[1], SCREFC_NOISE_TEX_SIZE * SCREFC_NOISE_TEX_SIZE * 2);
}

/* "screfc_set_noise_tex" (bg_san.c): `tex` becomes the noise texture of kind 29 (texture map 1), initialised
 * again to repeat in both directions with linear filtering and without mipmaps. */
/* @orig main_rel 0x00077B80 */
void screfc_set_noise_tex(GXTexObj* tex) {
    GXTexFmt fmt;
    u16 height;
    u16 width;

    s_screfc_noise.tex = tex;
    fmt = GXGetTexObjFmt(tex);
    height = GXGetTexObjHeight(s_screfc_noise.tex);
    width = GXGetTexObjWidth(s_screfc_noise.tex);
    GXInitTexObj(s_screfc_noise.tex, GXGetTexObjData(s_screfc_noise.tex), width, height, fmt, GX_REPEAT, GX_REPEAT,
                 GX_FALSE);
    GXInitTexObjLOD(s_screfc_noise.tex, GX_LINEAR, GX_LINEAR, 0.0f, 0.0f, 0.0f, GX_FALSE, GX_FALSE, GX_ANISO_1);
}

/* Kind 29 (the heat haze of bg_san.c): draws `quad` like draw_quad, but as a grid of 10 x 5 quads with black
 * vertex colours whose alpha comes from the depth of the frame at the grid points (screfc_depth_to_alpha: the
 * far background is opaque); the bottom line of points has alpha 0. The depths are read back at the end of
 * the frame (bg_peek_list_add) at the grid points of the first call's quad and move a fifth of the way towards
 * the new value every frame. */
/* @orig main_rel 0x00077C5C */
static void draw_quad_depth_alpha(const Vec* quad, const ScreenEffectRect* rect, const ScreenEffectArea* area) {
    f32 t[4];
    f32 s[4];
    s32 bottom;
    BgPeekPoint* points;
    s32 row;
    s32 col;
    s32 i;

    if (s_screfc_noise.peek_ready == 0) {
        s_screfc_noise.peek_list.points = s_screfc_noise.peek_points;
        s_screfc_noise.peek_list.count = SCREFC_GRID_POINTS;
        for (row = 0; row <= 5; row++) {
            for (col = 0; col <= 10; col++) {
                i = row * SCREFC_GRID_COLS + col;
                s_screfc_noise.peek_list.points[i].x =
                    (s16)(s32)(639.0f * (quad[0].x * (f32)(10 - col) / 10.0f + quad[1].x * (f32)col / 10.0f) / 640.0f);
                s_screfc_noise.peek_list.points[i].y =
                    (s16)(s32)((quad[0].y * (f32)(5 - row) / 5.0f + quad[3].y * (f32)row / 5.0f) *
                               (f32)(video_get_xfb_height() - 1) / 480.0f);
                s_screfc_noise.peek_list.points[i].z = 0;
            }
        }
        s_screfc_noise.peek_ready = 1;
    }
    bg_peek_list_add(&s_screfc_noise.peek_list);

    s[3] = s[0] = (f32)(rect->left - area->left) / (f32)area->width;
    s[2] = s[1] = (f32)(rect->left + rect->width - area->left) / (f32)area->width;
    t[1] = t[0] = (f32)((s32)((f32)(rect->top * video_get_xfb_height()) / 480.0f) - area->top) / (f32)area->height;
    bottom = (s32)((f32)(rect->height * video_get_xfb_height()) / 480.0f);
    t[3] = t[2] = (f32)((s32)((f32)(rect->top * video_get_xfb_height()) / 480.0f) + bottom - area->top) /
                  (f32)area->height;
    for (i = 0; i < 4; i++) {
        if (!(s[i] > 1.0f ? FALSE : (s[i] < 0.0f ? FALSE : TRUE)) ||
            !(t[i] > 1.0f ? FALSE : (t[i] < 0.0f ? FALSE : TRUE))) {
            GAME_PANIC_AT("screen_effect.c", 3108, "Error!: draw_quad   (s,t) is wrong\n");
        }
    }

    /* the depths move a fifth of the way towards the ones read back */
    points = s_screfc_noise.peek_list.points;
    for (row = 0; row <= 5; row++) {
        for (col = 0; col <= 10; col++) {
            i = row * SCREFC_GRID_COLS + col;
            if (row == 5) {
                s_screfc_noise.depth[i] = 0;
            } else {
                s_screfc_noise.depth[i] =
                    (u32)((f32)s_screfc_noise.depth[i] + 0.2f * (f32)(s32)(points[i].z - s_screfc_noise.depth[i]));
            }
        }
    }

    gxutil_set_vtx_desc_direct(0x2A00); /* position, colour 0, texture coordinate 0 */
    for (row = 0; row < 5; row++) {
        for (col = 0; col < 10; col++) {
            f32 x0 = (f32)rect->draw_x + quad[0].x * (f32)(10 - col) / 10.0f + quad[1].x * (f32)col / 10.0f;
            f32 x1 = (f32)rect->draw_x + quad[0].x * (f32)(10 - (col + 1)) / 10.0f +
                     quad[1].x * (f32)(col + 1) / 10.0f;
            f32 y0 = (f32)rect->draw_y + quad[0].y * (f32)(5 - row) / 5.0f + quad[3].y * (f32)row / 5.0f;
            f32 y1 = (f32)rect->draw_y + quad[0].y * (f32)(5 - (row + 1)) / 5.0f + quad[3].y * (f32)(row + 1) / 5.0f;
            f32 s0 = s[0] * (f32)(10 - col) / 10.0f + s[1] * (f32)col / 10.0f;
            f32 s1 = s[0] * (f32)(10 - (col + 1)) / 10.0f + s[1] * (f32)(col + 1) / 10.0f;
            f32 t0 = t[0] * (f32)(5 - row) / 5.0f + t[3] * (f32)row / 5.0f;
            f32 t1 = t[0] * (f32)(5 - (row + 1)) / 5.0f + t[3] * (f32)(row + 1) / 5.0f;
            u8 alpha00 = screfc_depth_to_alpha((s32)s_screfc_noise.depth[row * SCREFC_GRID_COLS + col]);
            u8 alpha01 = screfc_depth_to_alpha((s32)s_screfc_noise.depth[row * SCREFC_GRID_COLS + col + 1]);
            u8 alpha11 = screfc_depth_to_alpha((s32)s_screfc_noise.depth[(row + 1) * SCREFC_GRID_COLS + col + 1]);
            u8 alpha10 = screfc_depth_to_alpha((s32)s_screfc_noise.depth[(row + 1) * SCREFC_GRID_COLS + col]);

            GXBegin(GX_QUADS, GX_VTXFMT0, 4);
            GXPosition3f32(x0, y0, 0.0f);
            GXColor4u8(0, 0, 0, alpha00);
            GXTexCoord2f32(s0, t0);
            GXPosition3f32(x1, y0, 0.0f);
            GXColor4u8(0, 0, 0, alpha01);
            GXTexCoord2f32(s1, t0);
            GXPosition3f32(x1, y1, 0.0f);
            GXColor4u8(0, 0, 0, alpha11);
            GXTexCoord2f32(s1, t1);
            GXPosition3f32(x0, y1, 0.0f);
            GXColor4u8(0, 0, 0, alpha10);
            GXTexCoord2f32(s0, t1);
        }
    }
    gxutil_nop();

    /* read the points again at the end of this frame */
    for (row = 0; row <= 5; row++) {
        for (col = 0; col <= 10; col++) {
            s_screfc_noise.peek_list.points[row * SCREFC_GRID_COLS + col].z = 0;
        }
    }
}

/* The alpha of a frame depth (24 bits) for draw_quad_depth_alpha: 0 up to 0xFFF800, rising to 255 at 0xFFFF00. */
/* @orig main_rel 0x0007879C */
static u8 screfc_depth_to_alpha(s32 z) {
    s32 alpha = (s32)(0.1422991f * (f32)(z - 0xFFF800));

    return (u8)((alpha < 0) ? 0 : ((alpha > 255) ? 255 : alpha));
}

/* Kind 34 (screfc_capture): draws the back faces of a sphere of radius 20 around the origin of the view of
 * matrix B (before the first depth copy). */
/* @orig main_rel 0x0007880C */
static void screfc_draw_sphere_back_faces(void) {
    Vec pos = {0.0f, 0.0f, 0.0f};
    Vec scale = {20.0f, 20.0f, 20.0f};

    gxutil_set_cull_mode(GX_CULL_FRONT);
    gxutil_load_mtxa();
    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_translate(&pos);
    mathutil_mtxA_scale(&scale);
    gxutil_load_mtxa();
    GXDrawSphere(10, 10);
}

/* Kind 34 (screfc_capture): draws the front faces of the same sphere (before the second depth copy). */
/* @orig main_rel 0x000788B0 */
static void screfc_draw_sphere_front_faces(void) {
    Vec pos = {0.0f, 0.0f, 0.0f};
    Vec scale = {20.0f, 20.0f, 20.0f};

    gxutil_set_cull_mode(GX_CULL_BACK);
    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_translate(&pos);
    mathutil_mtxA_scale(&scale);
    gxutil_load_mtxa();
    GXDrawSphere(10, 10);
}

/* "screfc_disable" (replay_save): no effect is created or drawn until screfc_enable; finishes two frames so that
 * none is on the screen any more. */
/* @orig main_rel 0x00078950 */
void screfc_disable(void) {
    s32 i;

    s_screfc_disabled = 1;
    for (i = 0; i < 2; i++) {
        av_wait_draw_done();
        av_swap_buffers();
        av_end_frame();
    }
}

/* "screfc_enable": ends screfc_disable. */
/* @orig main_rel 0x0007899C */
void screfc_enable(void) { s_screfc_disabled = 0; }

/* ================================================================================================
 * Stage
 * ============================================================================================= */

/* "stage_restart": the meshes, the fogs, the course map model and the background back to their start, the
 * stage time to 0. */
/* @orig main_rel 0x000789AC */
void stage_restart(void) {
    stage_init_meshes();
    stage_init_fog();
    stage_find_map_model();
    bg_init();
    s_stage.frame = 0;
}

/* "stage_update": advances the stage time, animates the meshes (stage_animate_meshes, stage_update_mesh_points) and the
 * course fog (stage_animate_course_fog), and blends the fog of every screen towards the fog wanted at its camera (the
 * background fog inside course boxes with flag 0x4000, otherwise the course fog) over 32 frames. A fog that is off
 * blends from / to the other one moved away behind it; fogs of different types switch at once. */
/* @orig main_rel 0x000789E8 */
void stage_update(void) {
    ScreenFog* fog;
    ScreenFog* from;
    ScreenFog* to;
    u32 i;

    /* Nothing while course is -1. time = frame; frame goes up by 1 at the end of the call. */
    if (s_stage.course == -1) {
        return;
    }
    s_stage.time = (f32)s_stage.frame;
    stage_animate_meshes();
    stage_update_mesh_points();
    if (g_coli_course != NULL) {
        if (g_coli_course->fog_curves != NULL) {
            stage_animate_course_fog(s_stage.time);
        }
        /* Per screen: the wanted fog is s_stage_bg_fog when the point (the camera eye on a live course shot, else
         * the target machine's position) is in a course box with flag 0x4000, else s_stage_course_fog (also
         * without a target). */
        fog = g_screen_fog;
        from = s_stage_fog_from;
        to = s_stage_fog_to;
        for (i = 0; i < camera_get_view_num(); i++, fog++, from++, to++) {
            const ScreenFog* want;
            s16 target = camera_get_target(i);
            f32 t_to;
            f32 t_from;

            if (target >= 0) {
                Vec pos;

                if (camera_is_live_course_shot()) {
                    camera_get_eye((u8)i, &pos);
                } else {
                    car_get_pos(target, &pos);
                }
                if (coli_course_box_flags(&pos, 0x4000) & 0x4000) {
                    want = &s_stage_bg_fog;
                } else {
                    want = &s_stage_course_fog;
                }
            } else {
                want = &s_stage_course_fog;
            }
            /* A new wanted fog: from = the current fog, fog and to = the wanted one. A side that is off takes the
             * other side's type and colour and a range moved behind it (start = the other's end_z, end = that
             * end_z + the other's length; when to is off, fog->enable = from's). blend_frames: 0 for the same
             * type, else 32. */
            if (want != fog->target) {
                *from = *fog;
                *fog = *want;
                *to = *want;
                if (from->enable == 0) {
                    from->type = to->type;
                    from->start_z = to->end_z;
                    from->end_z = to->end_z + (to->end_z - to->start_z);
                    from->r = to->r;
                    from->g = to->g;
                    from->b = to->b;
                }
                if (to->enable == 0) {
                    to->type = from->type;
                    to->start_z = from->end_z;
                    to->end_z = from->end_z + (from->end_z - from->start_z);
                    to->r = from->r;
                    to->g = from->g;
                    fog->enable = from->enable;
                    to->b = from->b;
                }
                fog->target = want;
                fog->blend_frames = (from->type == to->type) ? 0 : 32;
            }
            /* to follows the wanted fog while it is on; blend_frames counts up to 32, from then on fog->enable
             * follows the target's. */
            if (to->enable != 0) {
                *to = *want;
            }
            if (fog->blend_frames < 32) {
                fog->blend_frames++;
            } else {
                fog->enable = fog->target->enable;
            }
            /* start_z, end_z, r, g, b = from * (1 - blend_frames / 32) + to * blend_frames / 32 (to's value when
             * both are equal). */
            t_to = (f32)fog->blend_frames * 0.03125f;
            t_from = 1.0f - t_to;
            if (from->start_z != to->start_z) {
                fog->start_z = t_from * from->start_z + t_to * to->start_z;
            } else {
                fog->start_z = to->start_z;
            }
            if (from->end_z != to->end_z) {
                fog->end_z = t_from * from->end_z + t_to * to->end_z;
            } else {
                fog->end_z = to->end_z;
            }
            if (from->r != to->r) {
                fog->r = (u8)(s32)(t_from * (f32)from->r + t_to * (f32)to->r);
            } else {
                fog->r = to->r;
            }
            if (from->g != to->g) {
                fog->g = (u8)(s32)(t_from * (f32)from->g + t_to * (f32)to->g);
            } else {
                fog->g = to->g;
            }
            if (from->b != to->b) {
                fog->b = (u8)(s32)(t_from * (f32)from->b + t_to * (f32)to->b);
            } else {
                fog->b = to->b;
            }
        }
    }
    s_stage.frame++;
}

/* Frees the stage textures and models (waits for the frame being drawn first). Inlined on the console. */
static inline void stage_free_models(void) {
    if (s_stage_tpl != NULL || s_stage_gma != NULL) {
        av_wait_draw_done();
    }
    if (s_stage_tpl != NULL) {
        avload_free_tpl(s_stage_tpl);
        s_stage_tpl = NULL;
    }
    if (s_stage_gma != NULL) {
        avload_free_gma(s_stage_gma);
        s_stage_gma = NULL;
    }
}

/* "stage_draw_mesh_objects": draws the objects of every course mesh with the mesh's transform (mesh 0 with
 * the view matrix B alone): the ones at the mesh's origin (their textures scrolled when the mesh has texture
 * scroll speeds, by the background animation time) and the placed ones (ColiMeshObj, at the LOD of their
 * largest scale). */
/* @orig main_rel 0x00078EBC */
void stage_draw_mesh_objects(void) {
    ColiMesh* mesh;
    ColiMeshInst* inst;
    u32 i;

    if (s_stage.course == -1) {
        return;
    }
    if (g_coli_course == NULL) {
        return;
    }
    mesh = g_coli_course->meshes;
    inst = g_coli_mesh_insts;
    for (i = 0; i < (u32)g_coli_course->mesh_count; i++, mesh++, inst++) {
        ColiObjectTemplate** tmpl = mesh->origin_tmpls;
        ColiMeshObj* obj;
        u32 k;

        if (i == 0) {
            mathutil_mtxA_from_mtxB();
            GXPortInterpObjectEnd(); /* port: (below) */
        } else {
            mathutil_mtxA_from_mtxB_mult_mtx(inst->mtx);
            /* port: frame interpolation (docs/FRAMERATE.md "Tags (0.2.0)"): an animated course mesh and everything
             * placed on it. No PREV: the meshes are drawn in every picture, and ColiMeshInst.prev_mtx is not the
             * previous mtx (stage_animate_meshes builds it from the pivot-relative offset) */
            GXPortInterpObjectEx(BG_INTERP_ID_MESH, inst, inst->mtx, NULL, 0);
        }
        gxutil_load_mtxa();
        for (k = 0; k < mesh->origin_tmpl_count; k++, tmpl++) {
            GmaModel* model = stage_object_select_lod_simple(*tmpl);

            if (model == NULL) {
                continue;
            }
            if (mesh->tex_scroll[0] != NULL || mesh->tex_scroll[1] != NULL || mesh->tex_scroll[2] != NULL ||
                mesh->tex_scroll[3] != NULL) {
                s32 stage;

                for (stage = 0; stage < 4; stage++) {
                    const f32* scroll = mesh->tex_scroll[stage];

                    if (scroll != NULL) {
                        f32 t = 0.016666668f * g_bg_work.anim_time[0];

                        objput_set_tex_translate(stage, scroll[0] * t, scroll[1] * t);
                        /* port: the scroll's change per game frame for the frame interpolation (only while it is on:
                         * GXPortInterpActive) */
                        if (GXPortInterpActive()) {
                            t = 0.016666668f * bg_interp_anim_time_step();
                            GXPortInterpTexScroll(bg_interp_custom_tex_mtx(stage), scroll[0] * t, scroll[1] * t);
                        }
                    }
                }
                objput_draw_model_direct_if_visible(model);
                objput_enable_custom_tex_mtx(0);
                GXPortInterpTexScrollEnd(); /* port: (above) */
            } else {
                objput_draw_model_direct_if_visible(model);
            }
        }
        obj = g_coli_course->meshes[i].objs;
        mathutil_mtxA_push();
        for (k = 0; k < g_coli_course->meshes[i].obj_count; k++, obj++) {
            GmaModel* model;
            f32 scale;

            mathutil_mtxA_peek();
            mathutil_mtxA_translate(&obj->pos);
            mathutil_mtxA_rotate_z(obj->rot[2]);
            mathutil_mtxA_rotate_y(obj->rot[1]);
            mathutil_mtxA_rotate_x(obj->rot[0]);
            mathutil_mtxA_scale(&obj->scale);
            scale = (obj->scale.x > obj->scale.y) ? obj->scale.x : obj->scale.y;
            scale = (obj->scale.z > scale) ? obj->scale.z : scale;
            objput_set_model_scale(scale);
            model = stage_object_select_lod(obj->tmpl, NULL, FALSE, scale);
            if (model != NULL) {
                objput_draw_model_direct_if_visible_mtxa(model);
            }
        }
        mathutil_mtx_stack_drop();
    }
    GXPortInterpObjectEnd(); /* port: (above) */
}

/* "stage_free": frees the background, the stage models (unless external), the collision data and the live
 * camera tables; no course is loaded afterwards. */
/* @orig main_rel 0x00079100 */
void stage_free(void) {
    bg_free();
    if (!stage_models_external()) {
        stage_free_models();
    }
    coli_course_free();
    live_camera_free_tables();
    s_stage.course = -1;
}

/* Finds the course map model ("C??_MAP") among the stage models. */
/* @orig main_rel 0x000791B0 */
static void stage_find_map_model(void) {
    Gma* gma;
    s32 i;

    s_stage_map_model = NULL;
    if (s_stage.course < 0) {
        return;
    }
    gma = s_stage_gma;
    if (gma == NULL) {
        return;
    }
    for (i = 0; i < (s32)gma->model_count; i++) {
        const char* name = gma->models[i].name;

        if (name[0] == 'C' && name[3] == '_' && name[4] == 'M' && name[5] == 'A' && name[6] == 'P' &&
            name[7] == '\0') {
            s_stage_map_model = gma->models[i].model;
            return;
        }
    }
}

/* "stage_draw_map": draws the course map model's texture as a sprite in the bottom right corner of the 640x480
 * screen (`multi`: larger, in the empty quarter of a three-screen game, over a dark backing), masked by its
 * second texture if it has one, and the machines on it (enemy_ctrl.c) seen from the course's map camera. */
/* @orig main_rel 0x0007926C */
void stage_draw_map(BOOL multi) {
    FontSprite sprite;
    FontSprite mask;
    GmaModel* model;
    const StageMapView* view;
    void* image;
    void* mask_image;
    u16 width;
    u16 height;
    GXTexFmt format;
    GXTexWrapMode wrap_s;
    GXTexWrapMode wrap_t;
    GXBool mipmap;
    f32 x;
    f32 y;

    GXSetViewport(0.0f, 0.0f, 640.0f, 480.0f, 0.0f, 1.0f);
    gxutil_set_scissor(0, 0, 640, 480);
    sprite_set_projection(FALSE);
    if (multi) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x94, 0x58);
        sprite.x = 320.0f;
        sprite.y = 240.0f;
        sprite.z = sprite.z + 0.03f;
        sprite.alpha = 0.75f;
        sprite_put(&sprite);
    }
    model = s_stage_map_model;
    if (model->tex_count > 1) {
        GXGetTexObjAll(&model->tex_objs[1], &mask_image, &width, &height, &format, &wrap_s, &wrap_t, &mipmap);
        /* port: the console ORs 0x80000000 into the (physical) image address; natively it is the pointer */
        mask = g_font_sprite_default;
        mask.x = 0.0f;
        mask.y = 0.0f;
        mask.z = mask.z + 0.02f;
        mask.flags = mask.flags | SPRITE_FLAG_PIXELS;
        mask.format = format;
        mask.width = width;
        mask.height = height;
        mask.pixels = mask_image;
    }
    GXGetTexObjAll(&model->tex_objs[0], &image, &width, &height, &format, &wrap_s, &wrap_t, &mipmap);
    sprite = g_font_sprite_default;
    if (multi) {
        sprite.scale_x = 1.5f;
        sprite.scale_y = 1.5f;
        x = 480.0f;
        y = 360.0f + 128.0f * (0.5f * 1.5f);
    } else {
        sprite.scale_x = 1.0f;
        sprite.scale_y = 1.0f;
        x = 640.0f - 128.0f * (0.5f * 1.0f) - 8.0f;
        y = 408.0f;
        /* port: ultrawide HUD placement: the map goes with the right HUD group (prog.h; 0 unless asked for) */
        x += prog_port_hud_shift(544.0f);
    }
    x = x - 0.5f * (f32)width * sprite.scale_x;
    y = y - (f32)height * sprite.scale_y;
    sprite.x = x;
    sprite.y = y;
    sprite.z = sprite.z + 0.02f;
    sprite.flags = sprite.flags | SPRITE_FLAG_PIXELS;
    sprite.format = format;
    sprite.width = width;
    sprite.height = height;
    sprite.pixels = image;
    sprite.color.r = 0xFF;
    sprite.color.g = 0xFF;
    sprite.color.b = 0xFF;
    sprite.color.a = 0xFF;
    if (s_stage_map_model->tex_count > 1) {
        sprite_put_secondary(&mask);
        sprite_use_secondary(&sprite);
    }
    sprite_put(&sprite);
    view = &s_stage_map_views[((u32)s_stage.course < ARRAY_COUNT(s_stage_map_views)) ? s_stage.course : 0];
    mathutil_mtxA_from_lookat(&view->eye, &view->at);
    mathutil_set_screen_size((f32)width * sprite.scale_x, (f32)height * sprite.scale_y);
    hud_draw_map_markers(view->fov, x, y);
    mathutil_set_screen_size(640.0f, 480.0f);
}

/* "stage_draw_map_screens": in a race (MD_GAME, MD_STORY) with a course map, draws the course map
 * (stage_draw_map) when it is shown: one screen with the map on, or a three-screen layout with a free quarter
 * (CAMERA_MODE_3P_QUARTERS, or CAMERA_MODE_3P_LIVE with layout 4) where a screen has the map on; the GX state
 * and matrix B are kept. */
/* @orig main_rel 0x00079654 */
void stage_draw_map_screens(void) {
    Mtx saved_mtxb;
    f32 viewport[6];
    f32 projection[7];
    u32 sc_left;
    u32 sc_top;
    u32 sc_width;
    u32 sc_height;
    u8 screens;
    s8 mode;

    if (g_game_mode != MD_GAME && g_game_mode != MD_STORY) {
        return;
    }
    if (s_stage_map_model == NULL) {
        return;
    }
    screens = 0;
    mode = camera_get_mode();
    if (mode == CAMERA_MODE_1P) {
        if (g_enemy_ctrl_work.screen_flags[0] & ENEMY_CTRL_SCREEN_MAP) {
            screens = 1;
        }
    } else if (mode == CAMERA_MODE_3P_QUARTERS || (mode == CAMERA_MODE_3P_LIVE && camera_get_layout_3p() == 4)) {
        const u32* flags = g_enemy_ctrl_work.screen_flags;
        u32 i;

        for (i = 0; i < camera_get_view_num(); i++, flags++) {
            if (*flags & ENEMY_CTRL_SCREEN_MAP) {
                screens = camera_get_view_num();
            }
        }
    }
    if (screens != 1 && (u8)(screens - 3) > 1) {
        return;
    }
    mathutil_mtx_copy(mathutil_scratch()->mtxb, saved_mtxb);
    GXGetViewportv(viewport);
    GXGetScissor(&sc_left, &sc_top, &sc_width, &sc_height);
    GXGetProjectionv(projection);
    view_frustum_save();
    stage_draw_map((u8)(screens - 3) <= 1);
    view_frustum_restore();
    gxutil_set_projectionv(projection);
    gxutil_set_scissor(sc_left, sc_top, sc_width, sc_height);
    GXSetViewport(viewport[0], viewport[1], viewport[2], viewport[3], viewport[4], viewport[5]);
    mathutil_mtx_copy(saved_mtxb, mathutil_scratch()->mtxb);
}

/* Puts the run-time state of every course mesh back to the mesh's start (position, rotation; transform
 * identity, previous transform the move by -pivot). */
/* @orig main_rel 0x00079810 */
static void stage_init_meshes(void) {
    ColiMeshInst* inst = g_coli_mesh_insts;
    ColiMesh* mesh = g_coli_course->meshes;
    s32 i;

    for (i = 0; i < g_coli_course->mesh_count; i++, mesh++, inst++) {
        u32 keep = inst->unk_9C;

        mem_set_fast(inst, 0, sizeof(ColiMeshInst));
        inst->unk_9C = keep;
        inst->pos.x = mesh->pos.x;
        inst->pos.y = mesh->pos.y;
        inst->pos.z = mesh->pos.z;
        inst->offset.x = mesh->pos.x - mesh->pivot.x;
        inst->offset.y = mesh->pos.y - mesh->pivot.y;
        inst->offset.z = mesh->pos.z - mesh->pivot.z;
        inst->rot[0] = mesh->rot[0];
        inst->rot[1] = mesh->rot[1];
        inst->rot[2] = mesh->rot[2];
        inst->prev_rot[0] = mesh->rot[0];
        inst->prev_rot[1] = mesh->rot[1];
        inst->prev_rot[2] = mesh->rot[2];
        mathutil_mtxA_from_identity();
        mathutil_mtxA_to_mtx(inst->mtx);
        mathutil_mtxA_translate_neg(&mesh->pivot);
        mathutil_mtxA_to_mtx(inst->prev_mtx);
        if (mesh->point != NULL) {
            inst->unk_98 = mesh->point[3];
        }
        inst->flags |= mesh->flags;
    }
}

/* Sets up the course fog (on with the course's fog curves, else off), the background fog (s_stage_bg_fogs)
 * and the fog of every screen (the course fog, blending finished), then applies it (screen_fog_reset). */
/* @orig main_rel 0x00079948 */
static void stage_init_fog(void) {
    const StageBgFog* bg_fog;
    s32 bg_id;
    s32 i;

    if (g_coli_course != NULL && g_coli_course->fog_curves != NULL) {
        s_stage_course_fog.enable = 1;
        s_stage_course_fog.type = (g_coli_course->fog != NULL) ? g_coli_course->fog->type : GX_FOG_PERSP_EXP;
        stage_animate_course_fog(0.0f);
    } else {
        s_stage_course_fog.enable = 0;
        s_stage_course_fog.type = GX_FOG_PERSP_EXP2;
        s_stage_course_fog.start_z = 0.0f;
        s_stage_course_fog.end_z = 100.0f;
        s_stage_course_fog.r = 0;
        s_stage_course_fog.g = 0;
        s_stage_course_fog.b = 0;
    }
    s_stage_bg_fog.enable = 0;
    s_stage_bg_fog.type = GX_FOG_PERSP_EXP2;
    s_stage_bg_fog.start_z = 0.0f;
    s_stage_bg_fog.end_z = 100.0f;
    s_stage_bg_fog.r = 0;
    s_stage_bg_fog.g = 0;
    s_stage_bg_fog.b = 0;
    bg_id = g_bg_work.bg_id;
    for (bg_fog = s_stage_bg_fogs; bg_fog->bg_id != -1; bg_fog++) {
        if (bg_fog->bg_id == bg_id) {
            s_stage_bg_fog.enable = 1;
            s_stage_bg_fog.type = (s8)bg_fog->type;
            s_stage_bg_fog.start_z = bg_fog->start_z;
            s_stage_bg_fog.end_z = bg_fog->end_z;
            s_stage_bg_fog.r = bg_fog->r;
            s_stage_bg_fog.g = bg_fog->g;
            s_stage_bg_fog.b = bg_fog->b;
        }
    }
    for (i = 0; i < SCREEN_FOG_NUM; i++) {
        g_screen_fog[i] = s_stage_course_fog;
        g_screen_fog[i].blend_frames = 32;
        g_screen_fog[i].target = &s_stage_course_fog;
        s_stage_fog_from[i] = g_screen_fog[i];
        s_stage_fog_to[i] = g_screen_fog[i];
    }
    screen_fog_reset();
}

/* "stage_object_select_lod": the model of the level of detail of object template `tmpl` for drawing it with
 * matrix A (template flag 0x2: by the depth of the object's origin against the LOD distances; otherwise by
 * the size of its first model on screen, `scale` times, against the LOD distances in 240-line units). With
 * `lowest` (several screens) the last LOD with a model from there on. NULL (and *out_lod_flags 0) if none. */
/* @orig main_rel 0x00079C88 */
GmaModel* stage_object_select_lod(ColiObjectTemplate* tmpl, u32* out_lod_flags, s32 lowest, f32 scale) {
    ColiObjectLod* lod = tmpl->lods;
    GmaModel* model = lod->model;
    Vec view_pos;
    f32 depth;
    f32 origin_depth;
    s32 i;

    if (model == NULL) {
        return NULL;
    }
    mathutil_mtxA_tf_point(&model->center, &view_pos);
    depth = -view_pos.z;
    origin_depth = -mathutil_scratch()->mtxa[2][3];
    if (tmpl->flags & 0x2) {
        if (origin_depth < FLT_EPSILON) {
            i = 0;
        } else {
            for (i = 0; i < tmpl->lod_count; i++, lod++) {
                if (origin_depth < lod->distance) {
                    break;
                }
            }
        }
    } else if (depth < FLT_EPSILON) {
        i = 0;
    } else {
        f32 size = 2.0f * model->radius * scale;
        f32 view_height = depth * prog_get_tan_half_fovy();

        for (i = 0; i < tmpl->lod_count; i++, lod++) {
            if (size > lod->distance / 240.0f * view_height) {
                break;
            }
        }
    }
    /* port: the index is checked first (the console reads lod->model one entry past the end first) */
    if (i < tmpl->lod_count && lod->model != NULL) {
        if (lowest) {
            s32 left;

            for (left = tmpl->lod_count - i; left > 0; left--) {
                if (lod->model == NULL) {
                    break;
                }
                lod++;
            }
            lod--;
        }
        if (out_lod_flags != NULL) {
            *out_lod_flags = lod->flags;
        }
        return lod->model;
    }
    if (out_lod_flags != NULL) {
        *out_lod_flags = 0;
    }
    return NULL;
}

/* "stage_object_select_lod_fade": stage_object_select_lod with fading (*out_alpha, 0 hides the model): template flag
 * 0x1 fades the next to last LOD in over the last LOD distance step and leaves the last one out, flag 0x40 fades
 * the last LOD out over the last step after the LODs (and leaves two out of the search); flag 0x80 measures
 * the fade by the origin depth. */
/* @orig main_rel 0x00079E54 */
GmaModel* stage_object_select_lod_fade(ColiObjectTemplate* tmpl, u32* out_lod_flags, f32* out_alpha, s32 lowest, f32 scale) {
    ColiObjectLod* lod;
    GmaModel* model;
    u32 flags;
    s32 count;
    u32 fade_out;
    u32 fade_in;
    s32 n;
    s32 m;
    f32 fade_dist;
    Vec view_pos;
    f32 depth;
    f32 origin_depth;
    s32 i;

    /* *out_alpha starts at 1; NULL when LOD 0 has no model. */
    *out_alpha = 1.0f;
    lod = tmpl->lods;
    model = lod->model;
    if (model == NULL) {
        return NULL;
    }
    /* n = count, or count - 2 with fade-out flag 0x40; m = n, or n - 1 with fade-in flag 0x1 (the LODs searched).
     * fade_dist starts at 0 with flag 0x80, else at FLT_MAX. */
    flags = tmpl->flags;
    count = tmpl->lod_count;
    fade_out = flags & 0x40;
    fade_in = flags & 0x1;
    n = count;
    if (fade_out) {
        n = count - 2;
    }
    m = n;
    if (fade_in) {
        m = n - 1;
    }
    if (flags & 0x80) {
        fade_dist = 0.0f;
    } else {
        fade_dist = FLT_MAX;
    }
    /* depth = minus the z of the model centre through matrix A, origin_depth = minus matrix A's z translation. */
    mathutil_mtxA_tf_point(&model->center, &view_pos);
    depth = -view_pos.z;
    origin_depth = -mathutil_scratch()->mtxa[2][3];
    /* Flag 0x2: the first of the lod_count LODs whose distance is above origin_depth (LOD 0 when origin_depth is
     * below FLT_EPSILON); fade-in: fade_dist = origin_depth and alpha = (origin_depth - lods[n - 2].distance) /
     * (lods[n - 1].distance - lods[n - 2].distance), limited to 0 .. 1; fade-out: fade_dist = 240 * (2 * radius *
     * scale) / (depth * tan_half_fovy) without flag 0x80, origin_depth with flag 0x80 and no fade-in. Without flag
     * 0x2, LOD 0 when depth is below FLT_EPSILON, else the size search below. */
    if (tmpl->flags & 0x2) {
        if (origin_depth < FLT_EPSILON) {
            i = 0;
        } else {
            for (i = 0; i < tmpl->lod_count; i++, lod++) {
                if (origin_depth < lod->distance) {
                    if (fade_in) {
                        const ColiObjectLod* last = &tmpl->lods[n - 1];
                        f32 t;

                        fade_dist = origin_depth;
                        t = (origin_depth - last[-1].distance) / (last->distance - last[-1].distance);
                        *out_alpha = (t < 0.0f) ? 0.0f : ((t > 1.0f) ? 1.0f : t);
                    }
                    if (fade_out) {
                        if (!(tmpl->flags & 0x80)) {
                            scale = 2.0f * model->radius * scale;
                            fade_dist = (240.0f * scale) / (depth * prog_get_tan_half_fovy());
                        } else if (!fade_in) {
                            fade_dist = origin_depth;
                        }
                    }
                    break;
                }
            }
        }
    } else if (depth < FLT_EPSILON) {
        i = 0;
    } else {
        /* By size: the first of the m LODs where size (2 * radius * scale) is above distance / 240 * view_height
         * (depth * tan_half_fovy); fade-in: fade_dist = 240 * size / view_height and alpha from it as above;
         * fade-out: fade_dist = origin_depth with flag 0x80, 240 * size / view_height without 0x80 and no fade-in. */
        f32 size = 2.0f * model->radius * scale;
        f32 view_height = depth * prog_get_tan_half_fovy();

        for (i = 0; i < m; i++, lod++) {
            if (size > lod->distance / 240.0f * view_height) {
                if (fade_in) {
                    const ColiObjectLod* last;
                    f32 t;

                    fade_dist = (240.0f * size) / view_height;
                    last = &tmpl->lods[n - 1];
                    t = (fade_dist - last[-1].distance) / (last->distance - last[-1].distance);
                    *out_alpha = (t < 0.0f) ? 0.0f : ((t > 1.0f) ? 1.0f : t);
                }
                if (fade_out) {
                    if (tmpl->flags & 0x80) {
                        fade_dist = origin_depth;
                    } else if (!fade_in) {
                        fade_dist = (240.0f * size) / view_height;
                    }
                }
                break;
            }
        }
    }
    /* port: the index is checked first (the console may read lod->model one entry past the end first) */
    if (i < m && lod->model != NULL) {
        /* lowest, below LOD m - 1: moves on to the last LOD of an unbroken run of LODs with a model, at most to
         * LOD m - 1. */
        if (lowest && i != m - 1) {
            s32 left;

            for (left = (m - 1) - i; left > 0; left--) {
                if (lod[1].model == NULL) {
                    break;
                }
                lod++;
            }
        }
        /* Fade-out with alpha still 1: alpha = (lods[count - 1].distance - fade_dist) / (lods[count - 1].distance -
         * lods[count - 2].distance), limited to 0 .. 1. Only an alpha above 0 returns the model and its LOD flags. */
        if (fade_out && *out_alpha >= 1.0f) {
            const ColiObjectLod* last = &tmpl->lods[count - 1];
            f32 t = (last->distance - fade_dist) / (last->distance - last[-1].distance);

            *out_alpha = (t < 0.0f) ? 0.0f : ((t > 1.0f) ? 1.0f : t);
        }
        if (*out_alpha > 0.0f) {
            if (out_lod_flags != NULL) {
                *out_lod_flags = lod->flags;
            }
            return lod->model;
        }
    }
    /* Else NULL, with LOD flags 0. */
    if (out_lod_flags != NULL) {
        *out_lod_flags = 0;
    }
    return NULL;
}

/* "stage_object_select_lod_tmpl" (background.c: templates with flag 0x100 and far objects of three or four
 * screens): the LOD choice of stage_object_select_lod_fade (one screen) made with the LOD distances, flags and fading
 * of `lod_tmpl` instead of `tmpl`'s when it is given (the depth then counts from the front of the bounding
 * sphere). The model is the last drawn LOD model of `tmpl` (stage_object_last_lod_model) with `lod_tmpl`,
 * else `tmpl`'s first one; *out_lod_flags the chosen LOD's flags. NULL if none or faded out. */
/* @orig main_rel 0x0007A240 */
GmaModel* stage_object_select_lod_tmpl(ColiObjectTemplate* tmpl, u32* out_lod_flags, f32* out_alpha, ColiObjectTemplate* lod_tmpl,
                     f32 scale) {
    ColiObjectTemplate* sel;
    ColiObjectLod* lod;
    GmaModel* model;
    u32 flags;
    s32 count;
    u32 fade_out;
    u32 fade_in;
    s32 n;
    s32 m;
    f32 fade_dist;
    Vec view_pos;
    f32 depth;
    f32 dist;
    s32 i;

    /* *out_alpha starts at 1; NULL when tmpl's LOD 0 has no model. sel = lod_tmpl when given, else tmpl. */
    *out_alpha = 1.0f;
    model = tmpl->lods->model;
    if (model == NULL) {
        return NULL;
    }
    sel = (lod_tmpl != NULL) ? lod_tmpl : tmpl;
    flags = sel->flags;
    count = sel->lod_count;
    /* From sel: n = count, or count - 2 with fade-out flag 0x40; m = n, or n - 1 with fade-in flag 0x1 (the LODs
     * searched). fade_dist starts at 0 with flag 0x80, else at FLT_MAX. */
    fade_out = flags & 0x40;
    lod = sel->lods;
    fade_in = flags & 0x1;
    n = count;
    if (fade_out) {
        n = count - 2;
    }
    m = n;
    if (fade_in) {
        m = n - 1;
    }
    if (flags & 0x80) {
        fade_dist = 0.0f;
    } else {
        fade_dist = FLT_MAX;
    }
    /* depth = minus the z of the model centre through matrix A; dist = minus matrix A's z translation with tmpl
     * flag 0x2, else depth, minus the model's radius when lod_tmpl is given. */
    mathutil_mtxA_tf_point(&model->center, &view_pos);
    depth = -view_pos.z;
    if (tmpl->flags & 0x2) {
        dist = -mathutil_scratch()->mtxa[2][3];
    } else {
        dist = depth;
    }
    if (lod_tmpl != NULL) {
        dist -= model->radius;
    }
    /* sel flag 0x2: the first of sel's lod_count LODs whose distance is above dist (LOD 0 when dist is below
     * FLT_EPSILON); fade-in: fade_dist = dist and alpha = (dist - lods[n - 2].distance) / (lods[n - 1].distance -
     * lods[n - 2].distance), limited to 0 .. 1; fade-out: fade_dist = 240 * (2 * radius * scale) / (depth *
     * tan_half_fovy) without sel flag 0x80, dist with flag 0x80 and no fade-in. Without sel flag 0x2, LOD 0 when
     * depth is below FLT_EPSILON, else the size search below. */
    if (sel->flags & 0x2) {
        if (dist < FLT_EPSILON) {
            i = 0;
        } else {
            for (i = 0; i < sel->lod_count; i++, lod++) {
                if (dist < lod->distance) {
                    if (fade_in) {
                        const ColiObjectLod* last = &sel->lods[n - 1];
                        f32 t;

                        fade_dist = dist;
                        t = (dist - last[-1].distance) / (last->distance - last[-1].distance);
                        *out_alpha = (t < 0.0f) ? 0.0f : ((t > 1.0f) ? 1.0f : t);
                    }
                    if (fade_out) {
                        if (!(sel->flags & 0x80)) {
                            scale = 2.0f * model->radius * scale;
                            fade_dist = (240.0f * scale) / (depth * prog_get_tan_half_fovy());
                        } else if (!fade_in) {
                            fade_dist = dist;
                        }
                    }
                    break;
                }
            }
        }
    } else if (depth < FLT_EPSILON) {
        i = 0;
    } else {
        /* By size: the first of the m LODs where size (2 * radius * scale) is above distance / 240 * view_height
         * (depth * tan_half_fovy); fade-in: fade_dist = 240 * size / view_height and alpha from it as above;
         * fade-out: fade_dist = dist with sel flag 0x80, 240 * size / view_height without 0x80 and no fade-in. */
        f32 size = 2.0f * model->radius * scale;
        f32 view_height = depth * prog_get_tan_half_fovy();

        for (i = 0; i < m; i++, lod++) {
            if (size > lod->distance / 240.0f * view_height) {
                if (fade_in) {
                    const ColiObjectLod* last;
                    f32 t;

                    fade_dist = (240.0f * size) / view_height;
                    last = &sel->lods[n - 1];
                    t = (fade_dist - last[-1].distance) / (last->distance - last[-1].distance);
                    *out_alpha = (t < 0.0f) ? 0.0f : ((t > 1.0f) ? 1.0f : t);
                }
                if (fade_out) {
                    if (sel->flags & 0x80) {
                        fade_dist = dist;
                    } else if (!fade_in) {
                        fade_dist = (240.0f * size) / view_height;
                    }
                }
                break;
            }
        }
    }
    /* port: the index is checked first (the console may read lod->model one entry past the end first) */
    if (i < m && lod->model != NULL) {
        if (lod_tmpl != NULL) {
            model = stage_object_last_lod_model(tmpl);
        }
        /* Fade-out with alpha still 1: alpha = (lods[count - 1].distance - fade_dist) / (lods[count - 1].distance -
         * lods[count - 2].distance) of sel, limited to 0 .. 1. The model (stage_object_last_lod_model(tmpl) with
         * lod_tmpl, else tmpl's LOD 0 model) is returned with the chosen LOD's flags only when alpha is above 0 and
         * the model is not NULL. */
        if (fade_out && *out_alpha >= 1.0f) {
            const ColiObjectLod* last = &sel->lods[count - 1];
            f32 t = (last->distance - fade_dist) / (last->distance - last[-1].distance);

            *out_alpha = (t < 0.0f) ? 0.0f : ((t > 1.0f) ? 1.0f : t);
        }
        if (*out_alpha > 0.0f && model != NULL) {
            if (out_lod_flags != NULL) {
                *out_lod_flags = lod->flags;
            }
            return model;
        }
    }
    /* Else NULL, with LOD flags 0. */
    if (out_lod_flags != NULL) {
        *out_lod_flags = 0;
    }
    return NULL;
}

/* stage_object_select_lod for one screen at scale 1, without the LOD flags (stage_draw_mesh_objects). */
/* @orig main_rel 0x0007A648 */
GmaModel* stage_object_select_lod_simple(ColiObjectTemplate* tmpl) { return stage_object_select_lod(tmpl, NULL, FALSE, 1.0f); }

/* The model of the last LOD of `tmpl` that stage_object_select_lod_fade can choose (template flag 0x1 leaves out one
 * more LOD, flag 0x40 two). */
/* @orig main_rel 0x0007A67C */
static GmaModel* stage_object_last_lod_model(const ColiObjectTemplate* tmpl) {
    u32 flags = tmpl->flags;
    s32 last = tmpl->lod_count - 1;

    if (flags & 0x1) {
        last--;
    }
    if (flags & 0x40) {
        last -= 2;
    }
    return tmpl->lods[last].model;
}

/* "stage_animate_meshes": evaluates the animation curves of every animated course mesh at the stage time
 * (looped over the mesh's anim_loop_start .. anim_loop_end frames unless COLI_MESH_ANIM_NO_LOOP; 60 frames a
 * second): the rotation in degrees and the position, keeping the previous rotation and the previous position
 * minus the pivot, and builds the mesh's transform (relative to its start position and rotation) and prev_mtx,
 * the same from those previous values (so the previous transform followed by a move by -pivot). */
/* @orig main_rel 0x0007A6B4 */
void stage_animate_meshes(void) {
    ColiMeshInst* inst = g_coli_mesh_insts;
    ColiMesh* mesh = g_coli_course->meshes;
    s32 i;

    for (i = 0; i < g_coli_course->mesh_count; i++, inst++, mesh++) {
        ColiCurveSet* curves = mesh->curves;
        f32 t;

        if (curves == NULL) {
            continue;
        }
        /* t = s_stage.time; without COLI_MESH_ANIM_NO_LOOP it becomes t - length x floor(t / length) +
         * anim_loop_start (length = anim_loop_end - anim_loop_start); the curves get t / 60. */
        t = s_stage.time;
        if (!(mesh->anim_flags & COLI_MESH_ANIM_NO_LOOP)) {
            f32 length = mesh->anim_loop_end - mesh->anim_loop_start;

            t = t - length * (f32)(s32)floorf(t / length);
            t = t + mesh->anim_loop_start;
        }
        t = t / 60.0f;
        /* Curves 0 .. 2: rot x, y, z = the curve value x 182.04445 (degrees to 0x10000 a turn), the old rot kept
         * in prev_rot. Curves 3 .. 5: pos x, y, z = the curve value, offset = the old pos - pivot. A curve without
         * keys leaves its rot / prev_rot or pos / offset component as it was. */
        if (curves->curves[0].keys != NULL) {
            inst->prev_rot[0] = inst->rot[0];
            inst->rot[0] = (s16)(s32)(182.04445f * anim_curve_eval(curves->curves[0].count, curves->curves[0].keys, t));
        }
        if (curves->curves[1].keys != NULL) {
            inst->prev_rot[1] = inst->rot[1];
            inst->rot[1] = (s16)(s32)(182.04445f * anim_curve_eval(curves->curves[1].count, curves->curves[1].keys, t));
        }
        if (curves->curves[2].keys != NULL) {
            inst->prev_rot[2] = inst->rot[2];
            inst->rot[2] = (s16)(s32)(182.04445f * anim_curve_eval(curves->curves[2].count, curves->curves[2].keys, t));
        }
        if (curves->curves[3].keys != NULL) {
            inst->offset.x = inst->pos.x - mesh->pivot.x;
            inst->pos.x = anim_curve_eval(curves->curves[3].count, curves->curves[3].keys, t);
        }
        if (curves->curves[4].keys != NULL) {
            inst->offset.y = inst->pos.y - mesh->pivot.y;
            inst->pos.y = anim_curve_eval(curves->curves[4].count, curves->curves[4].keys, t);
        }
        if (curves->curves[5].keys != NULL) {
            inst->offset.z = inst->pos.z - mesh->pivot.z;
            inst->pos.z = anim_curve_eval(curves->curves[5].count, curves->curves[5].keys, t);
        }
        /* mtx = T(pos) Rz(rot[2]) Ry(rot[1]) Rx(rot[0] - mesh rot[0]) Ry(-mesh rot[1]) Rz(-mesh rot[2]) T(-mesh pos);
         * prev_mtx the same with offset in place of pos and prev_rot in place of rot. */
        mathutil_mtxA_from_translate(&inst->pos);
        mathutil_mtxA_rotate_z(inst->rot[2]);
        mathutil_mtxA_rotate_y(inst->rot[1]);
        mathutil_mtxA_rotate_x((s16)(inst->rot[0] - mesh->rot[0]));
        mathutil_mtxA_rotate_y((s16)-mesh->rot[1]);
        mathutil_mtxA_rotate_z((s16)-mesh->rot[2]);
        mathutil_mtxA_translate_neg(&mesh->pos);
        mathutil_mtxA_to_mtx(inst->mtx);
        mathutil_mtxA_from_translate(&inst->offset);
        mathutil_mtxA_rotate_z(inst->prev_rot[2]);
        mathutil_mtxA_rotate_y(inst->prev_rot[1]);
        mathutil_mtxA_rotate_x((s16)(inst->prev_rot[0] - mesh->rot[0]));
        mathutil_mtxA_rotate_y((s16)-mesh->rot[1]);
        mathutil_mtxA_rotate_z((s16)-mesh->rot[2]);
        mathutil_mtxA_translate_neg(&mesh->pos);
        mathutil_mtxA_to_mtx(inst->prev_mtx);
    }
}

/* "stage_update_mesh_points": the point of every course mesh that has one (ColiMesh.point) transformed by
 * the mesh's transform. */
/* @orig main_rel 0x0007A9B8 */
void stage_update_mesh_points(void) {
    ColiMeshInst* inst = g_coli_mesh_insts;
    ColiMesh* mesh = g_coli_course->meshes;
    s32 i;

    for (i = 0; i < g_coli_course->mesh_count; i++, inst++, mesh++) {
        if (mesh->point != NULL) {
            Vec point;

            mathutil_mtxA_from_mtx(inst->mtx);
            /* port: point is a float array in the file: x, y, z and a fourth value (ColiMeshInst.unk_98) */
            point.x = mesh->point[0];
            point.y = mesh->point[1];
            point.z = mesh->point[2];
            mathutil_mtxA_tf_point(&point, &inst->point);
        }
    }
}

/* "stage_animate_course_fog": the course fog (s_stage_course_fog: start, end, red, green, blue) from the fog curves
 * of the course (ColiCourse.fog_curves) at frame `time`, looped over the time range of the five curves (60 frames
 * a second). */
/* @orig main_rel 0x0007AA50 */
static void stage_animate_course_fog(f32 time) {
    const ColiCurveSet* curves = g_coli_course->fog_curves;
    f32 start = FLT_MAX;
    f32 end = 0.0f;
    f32 length;
    f32 t;
    s32 i;

    for (i = 0; i < 5; i++) {
        const ColiCurve* curve = &curves->curves[i];

        if (start > curve->keys[0].time) {
            start = curve->keys[0].time;
        }
        /* port: a curve without keys (blue of COLI_COURSE44) made the console read the time of the key before
         * the array, heap bytes in front of the file; natively that is outside the course block, so such a curve
         * does not count here. No picture changes: every fog curve on the disc has at most one key, and
         * anim_curve_eval returns the first key's value for those whatever the time. */
        if (curve->count > 0 && end < curve->keys[curve->count - 1].time) {
            end = curve->keys[curve->count - 1].time;
        }
    }
    start *= 60.0f;
    end *= 60.0f;
    t = time - start;
    length = end - start;
    /* The disc's curves span no time (length 0): t / length is infinite or NaN, which fctiwz saturates (and
     * 0 * the result leaves t as it is) but a C conversion would not. */
    t = t - length * (f32)ppc_fctiwz(floorf(t / length));
    t = t + start;
    t = t / 60.0f;
    s_stage_course_fog.start_z = anim_curve_eval(curves->curves[0].count, curves->curves[0].keys, t);
    s_stage_course_fog.end_z = anim_curve_eval(curves->curves[1].count, curves->curves[1].keys, t);
    s_stage_course_fog.r = (u8)(s32)(255.0f * anim_curve_eval(curves->curves[2].count, curves->curves[2].keys, t));
    s_stage_course_fog.g = (u8)(s32)(255.0f * anim_curve_eval(curves->curves[3].count, curves->curves[3].keys, t));
    s_stage_course_fog.b = (u8)(s32)(255.0f * anim_curve_eval(curves->curves[4].count, curves->curves[4].keys, t));
}

/* "stage_load": unless `course` is loaded, frees the stage (stage_free) and loads the models of course
 * `course` (streamed from ARAM), its collision data and live camera tables; then loads its background (unless
 * s_stage_keep_bg), links the collision objects to the stage, race and background models and restarts the
 * stage. */
/* @orig main_rel 0x0007ACDC */
void stage_load(s32 course) {
    char tpl_name[40];
    char gma_name[32];
    Gma** gma_vars[4] = {NULL, NULL, NULL, NULL};

    if (s_stage.course != course) {
        stage_free();
        if (!stage_models_external()) {
            sprintf(tpl_name, "%sst%02d.tpl.lz", "stage/", course);
            sprintf(gma_name, "%sst%02d.gma.lz", "stage/", course);
            s_stage_tpl = mdlload_tpl_lz_stream(tpl_name);
            s_stage_tpl_size = avdisp_get_tpl_size(s_stage_tpl);
            s_stage_gma = mdlload_gma_lz_stream(gma_name, s_stage_tpl);
            s_stage_gma_vtx_size = avdisp_get_gma_vtx_size(s_stage_gma);
            /* port: never read by the game; silences -Wunused-but-set-global */
            (void)s_stage_tpl_size;
            (void)s_stage_gma_vtx_size;
        }
        coli_course_load(course, TRUE);
        live_camera_load_tables();
    }
    if (s_stage_keep_bg == 0) {
        bg_load(course);
    }
    gma_vars[0] = &s_stage_gma;
    gma_vars[1] = &g_game_extra_gma[GAME_EXTRA_GMA_RACE];
    if (s_stage_keep_bg == 0) {
        gma_vars[2] = &g_bg_gma;
    }
    coli_course_link_models(gma_vars);
    s_stage.course = course;
    s_stage_keep_bg = 0;
    stage_restart();
}

/* "stage_get_course": the loaded course (-1: none). */
/* @orig main_rel 0x0007B054 */
s16 stage_get_course(void) { return s_stage.course; }

/* "stage_get_gma": the stage models. */
/* @orig main_rel 0x0007B064 */
Gma* stage_get_gma(void) { return s_stage_gma; }

/* "stage_models_external" */
/* @orig main_rel 0x0007B074 */
u8 stage_models_external(void) { return s_stage_models_external; }

/* "stage_request_files": queues the stage models, the collision data, the live camera tables and the enemy
 * line of course `course` for loading into ARAM (`permanent`: kept). */
/* @orig main_rel 0x0007B084 */
void stage_request_files(s32 course, BOOL permanent) {
    char tpl_name[32];
    char gma_name[32];

    sprintf(tpl_name, "%sst%02d.tpl.lz", "stage/", course);
    sprintf(gma_name, "%sst%02d.gma.lz", "stage/", course);
    if (permanent == FALSE) {
        load_request_file(tpl_name, LOAD_REQ_FILE);
        load_request_file(gma_name, LOAD_REQ_FILE);
        coli_course_prefetch(course, FALSE);
    } else {
        load_request_file(tpl_name, LOAD_REQ_FILE_PERMANENT);
        load_request_file(gma_name, LOAD_REQ_FILE_PERMANENT);
        coli_course_prefetch(course, TRUE);
    }
    load_set_permanent_mode(permanent);
    live_camera_request_tables(course);
    sprintf(tpl_name, "enemy_line/line%02d.bin", course);
    load_request_file(tpl_name, LOAD_REQ_FILE);
    load_set_permanent_mode(FALSE);
}

/* "stage_release_files" (sel.c): the stage models and the collision data of course `course` (requested with
 * `permanent` by stage_request_files) become temporary again, so that they may be freed to make room. */
/* @orig main_rel 0x0007B184 */
void stage_release_files(s32 course) {
    char tpl_name[32];
    char gma_name[32];
    char coli_name[32];

    sprintf(tpl_name, "%sst%02d.tpl.lz", "stage/", course);
    sprintf(gma_name, "%sst%02d.gma.lz", "stage/", course);
    sprintf(coli_name, "stage/COLI_COURSE%02d.lz", course);
    load_make_temporary(tpl_name);
    load_make_temporary(gma_name);
    load_make_temporary(coli_name);
}

/* "stage_request_sel_files": queues the preview stages of the six courses of the cup chosen on the course menu
 * (`permanent`: kept). */
/* @orig main_rel 0x0007B218 */
void stage_request_sel_files(BOOL permanent) {
    char tpl_name[32];
    char gma_name[32];
    s32 i;

    for (i = 0; i < 6; i++) {
        s16 course = sel_cup_get_course(g_race_setup.cup, (s16)i);

        if (course < 0) {
            continue;
        }
        sprintf(tpl_name, "%sselst%02d.tpl.lz", "stage/", course);
        sprintf(gma_name, "%sselst%02d.gma.lz", "stage/", course);
        if (permanent == FALSE) {
            load_request_file(tpl_name, LOAD_REQ_FILE);
            load_request_file(gma_name, LOAD_REQ_FILE);
        } else {
            load_request_file(tpl_name, LOAD_REQ_FILE_PERMANENT);
            load_request_file(gma_name, LOAD_REQ_FILE_PERMANENT);
        }
    }
}

/* "stage_load_sel": unless `course` is loaded, frees the preview stage and loads the one of `course`; then
 * measures it: the centre of its models and the largest model radius (the "GRID" models do not count). */
/* @orig main_rel 0x0007B2E8 */
void stage_load_sel(s32 course) {
    char tpl_name[32];
    char gma_name[32];

    if (s_stage.course != course) {
        stage_free_sel();
        sprintf(tpl_name, "%sselst%02d.tpl.lz", "stage/", course);
        sprintf(gma_name, "%sselst%02d.gma.lz", "stage/", course);
        s_stage_tpl = mdlload_tpl_lz(tpl_name);
        s_stage_gma = mdlload_gma_lz(gma_name, s_stage_tpl);
    }
    if (s_stage_tpl != NULL && s_stage_gma != NULL) {
        Vec sum = {0.0f, 0.0f, 0.0f};
        s32 count = 0;
        /* port: not initialised on the console (whatever the caller left in f31); any model radius is larger */
        f32 radius = 0.0f;
        f32 scale;
        s32 i;

        for (i = 0; i < (s32)s_stage_gma->model_count; i++) {
            GmaModel* model = s_stage_gma->models[i].model;

            if (strstr(s_stage_gma->models[i].name, "GRID") != NULL) {
                continue;
            }
            radius = (model->radius > radius) ? model->radius : radius;
            count++;
            sum.x = sum.x + model->center.x;
            sum.y = sum.y + model->center.y;
            sum.z = sum.z + model->center.z;
        }
        scale = 1.0f / (f32)count;
        s_stage_sel_radius = radius;
        s_stage_sel_extent.x = radius;
        s_stage_sel_extent.y = 0.0f;
        s_stage_sel_extent.z = radius;
        s_stage_sel_center.x = sum.x * scale;
        s_stage_sel_center.y = sum.y * scale;
        s_stage_sel_center.z = sum.z * scale;
    }
    s_stage.course = course;
}

/* "stage_free_sel": frees the preview stage; no course is loaded afterwards. */
/* @orig main_rel 0x0007B4C0 */
void stage_free_sel(void) {
    stage_free_models();
    s_stage.course = -1;
}

/* "stage_draw_sel": draws the preview stage into the screen rectangle `left`, `top`, `width`, `height`
 * (640x480 units, squeezed for wide screen) with its own perspective, seen from above at an angle that swings
 * with the turn, at `scale` times the distance that fits its radius. With `rotate_with_frame` it turns with
 * the frame counter, otherwise it fades in over 63 frames. In the customize mode the "GRID" models are left
 * out and the others are tinted. */
/* @orig main_rel 0x0007B558 */
void stage_draw_sel(BOOL light, BOOL rotate_with_frame, u32 left, u32 top, u32 width, u32 height, f32 scale) {
    Mtx saved_mtxb;
    f32 viewport[6];
    Vec eye;
    Vec at;
    u32 sc_left;
    u32 sc_top;
    u32 sc_width;
    u32 sc_height;
    s32 swing;
    f32 radius;
    f32 dist;
    f32 alpha;
    Vec* dir;
    u32 i;

    if (prog_is_wide_screen()) {
        left = (u32)(320.0f - (320.0f * (320.0f - (f32)left)) / 427.0f);
        width = (u32)((640.0f * (f32)width) / 854.0f);
    }
    if (s_stage_tpl == NULL || s_stage_gma == NULL) {
        return;
    }
    if (rotate_with_frame) {
        s_stage_sel_angle = ((u32)g_frame_counter & 0x1FF) << 7;
    } else if ((s_stage_sel_angle & 0x3F) == 0) {
        s_stage_sel_angle = 1;
    } else if ((s_stage_sel_angle & 0x3F) < 0x3F) {
        s_stage_sel_angle++;
    }
    mathutil_mtx_copy(mathutil_scratch()->mtxb, saved_mtxb);
    GXGetViewportv(viewport);
    GXGetScissor(&sc_left, &sc_top, &sc_width, &sc_height);
    prog_push_perspective();
    view_frustum_save();
    /* the eye on the unit sphere, 45 +- 22.5 degrees above the horizon */
    swing = (s16)s_stage_sel_angle + 0x4000;
    eye.x = 0.0f;
    eye.y = mathutil_sin((s16)(s32)(8192.0f + 4096.0f * mathutil_sin((s16)swing)));
    eye.z = mathutil_sin((s16)(s32)(16384.0f + (8192.0f + 4096.0f * mathutil_sin((s16)swing))));
    at.x = 0.0f;
    radius = s_stage_sel_radius;
    at.y = 0.0f;
    at.z = 0.0f;
    prog_set_perspective(55.0f, 1.2f, 0.1f, 90000.0f);
    GXSetViewport((f32)left, (f32)top, (f32)width, (f32)height, 0.0f, 1.0f);
    gxutil_set_scissor(left, top, width, height);
    /* the distance at which the radius fills 27.5 degrees */
    dist = (scale * radius) / mathutil_tan((s16)(s32)5006.2222f);
    dir = &((SpriteLcWork*)g_lc_work)->test_pos;
    dir->x = eye.x - at.x;
    dir->y = eye.y - at.y;
    dir->z = eye.z - at.z;
    mathutil_vec_normalize_len(dir);
    dir = &((SpriteLcWork*)g_lc_work)->test_pos;
    eye.x = ppc_fmadds(dir->x, dist, at.x);
    eye.y = ppc_fmadds(dir->y, dist, at.y);
    eye.z = ppc_fmadds(dir->z, dist, at.z);
    mathutil_mtxA_from_lookat(&eye, &at);
    mathutil_mtxA_to_mtxB();
    if (light) {
        light_load_single(&g_light_menu_desc);
    }
    alpha = 1.0f;
    if (s_stage.course != -1) {
        if (!rotate_with_frame) {
            alpha = (f32)(s_stage_sel_angle & 0x3F) / 63.0f;
        }
        mathutil_mtxA_rotate_y((s16)(s_stage_sel_angle + 0x4000));
        mathutil_mtxA_translate_xyz(-s_stage_sel_center.x, -s_stage_sel_center.y, -s_stage_sel_center.z);
        objput_set_alpha(alpha);
        gxutil_load_mtxa();
        for (i = 0; i < s_stage_gma->model_count; i++) {
            GmaModelEntry* entry = &s_stage_gma->models[i];
            GmaModel* model = entry->model;

            if (g_game_mode == MD_CUSTOMIZE) {
                if (strstr(entry->name, "GRID") == NULL) {
                    objput_set_color_mul(0.99607843f, 0.8f, 0.94117647f, 0.9f);
                    objput_draw_model(model);
                    objput_set_color_mul(1.0f, 1.0f, 1.0f, 1.0f);
                }
            } else {
                objput_draw_model(model);
            }
        }
    }
    view_frustum_restore();
    prog_pop_perspective();
    gxutil_set_scissor(sc_left, sc_top, sc_width, sc_height);
    GXSetViewport(viewport[0], viewport[1], viewport[2], viewport[3], viewport[4], viewport[5]);
    mathutil_mtx_copy(saved_mtxb, mathutil_scratch()->mtxb);
}
