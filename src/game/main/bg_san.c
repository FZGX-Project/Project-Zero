/* bg_san.c - backgrounds 8 and 9 (Sand Ocean; entries 8 and 9 of background.c's function table): the
 * screen effect driven by the sand wave pattern texture, the sand splashes thrown up where points of
 * skeleton-animated objects cross the course surface, the drifting sand dust, the "PATLAMP" spot lights and
 * the two "GOROFRAG" models hanging like cloth (a node / link simulation as in accessory.c).
 *
 * main_rel 0xD720C-0xDA7B7 (0xD720C-0xD8FC3 are listed under funcdb unit "bg_lig", see bg_san.h). .rodata pool
 * 0x6490-0x6627 (dtk splits it into lbl_1_rodata_6490, 64A0, 6524, 6594), .data 0x3DC50 = the file name and
 * 0x3DC5C "SPOT LIGHT OVER!", .bss 0x7AD78. */
/* Subsystem document: docs/game/courses.md */
/* clang-format off */
#include "game.h"
#include "main/bg_san.h"
#include "main/_prolog.h"
#include "main/background.h"
#include "main/bg_common.h"
#include "main/car.h"
#include "main/game_c.h"
#include "main/phys.h"
#include "main/prog.h"
#include "main/ptclput.h"
#include "main/screen_effect.h"
#include "main/stcoli.h"
#include "dol/avdisp.h"
#include "dol/avload.h"
#include "dol/avsystem.h"
#include "dol/gxutil.h"
#include "dol/mathutil.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/camera.h"
#include "main/bg_interp.h"
/* clang-format on */

/* A sand particle queued into font.c's ordering table (allocated there with sprite_work_alloc) and drawn by its
 * callback. */
typedef struct BgSanParticleNode {
    /* 0x0 */ void* next;                                   /* link of the ordering table */
    /* 0x4 */ void (*draw)(struct BgSanParticleNode* node); /* bg_san_splash_draw / bg_san_dust_draw */
    /* 0x8 */ BgSanParticle* particle;
} BgSanParticleNode; /* size = 0xC (console) */

/* The animation state of the "GOROFRAG" models (s_bg_san_frag_meshes; kept outside the work block). */
static BgSanFragMesh s_bg_san_frag_meshes[BG_SAN_FRAG_NUM];

/* port: on the console the image buffer of the screen effect is the memory of the start-up logo image
 * (main.dol g_boot_logo_image, 0x25800 bytes, free after the start-up); the port gives the effect a buffer of
 * its own of the same size. */
static _Alignas(32) u8 s_bg_san_effect_image[0x25800];

static void bg_san_splashes_clear(BgSanWork* work);
static void bg_san_splashes_update(BgSanWork* work);
static void bg_san_splashes_queue(BgSanWork* work);
static void bg_san_splash_draw(BgSanParticleNode* node);
static void bg_san_dust_spawn(BgSanParticle* dust, s32 screen);
static void bg_san_dust_init(BgSanWork* work, s32 screen);
static void bg_san_dust_update(BgSanWork* work, s32 screen);
static void bg_san_dust_queue(BgSanWork* work);
static void bg_san_dust_draw(BgSanParticleNode* node);
static void bg_san_spots_init(BgSanWork* work);
static void bg_san_spots_free(BgSanWork* work);
static void bg_san_spots_update(BgSanWork* work, u32 screen_bit);
static void bg_san_spots_draw(BgSanWork* work, u32 screen_bit);
static void bg_san_frag_build(BgSanFragMesh* mesh, GmaModel* model);
static void bg_san_frag_step(BgSanFragMesh* mesh, GmaModel* model, s32 index);
static void bg_san_frag_update_normals(BgSanFragMesh* mesh);
static void bg_san_frag_free(BgSanFragMesh* mesh, GmaModel* model);

/* The game's random numbers (the original steps g_rand_seed inline). */
static inline s32 bg_san_rand(void) {
    g_rand_seed = g_rand_seed * 0x676A4B6Bu + 0x33CBu;
    return (s32)((g_rand_seed >> 16) & 0x7FFF);
}

/* BgFuncs.load: creates screen effect 29 over the top 640x300 of the screen (its id is not kept: bg_san_init
 * sets it up through main_rel 0x77B80). */
/* @orig main_rel 0x000D720C */
void bg_san_load(void) {
    ScreenEffectRect rect = {0, 0, 640, 300, 0, 0, 1};

    PORT_NOTE("own image buffer instead of the start-up logo memory");
    screfc_set_image(screfc_set_mode(29, &rect, 0), 0, s_bg_san_effect_image);
}

/* BgFuncs.init: registers the scene objects, clears the splashes, sets up the screen effect with the wave
 * pattern (one screen, or two when main_rel 0x5300 says so; else the screen effects are freed), the spot
 * lights, and builds the "GOROFRAG" model states (in the scene heap), which are then run 120 frames ahead. */
/* @orig main_rel 0x000D7274 */
void bg_san_init(void) {
    s32 screens = camera_get_view_num();
    BgSanWork* work = g_bg_work.work;
    s32 i;

    work->spot_count = 0;
    bg_init_objects();
    work->dust_level = 0.0f;
    bg_san_splashes_clear(work);
    if (work->wave_tex_m != NULL && (screens == 1 || (screens == 2 && camera_get_layout_2p() == 1))) {
        screfc_set_noise_tex(work->wave_tex_m);
    } else {
        screfc_end_all();
        screfc_free_heap();
    }
    bg_san_spots_init(work);
    alloc_use_game_heap();
    if (s_bg_san_frag_meshes[0].nodes != NULL) {
        bg_san_frag_free(&s_bg_san_frag_meshes[0], work->frag_models[0]);
        mem_set_fast(&s_bg_san_frag_meshes[0], 0, sizeof(BgSanFragMesh));
    }
    if (s_bg_san_frag_meshes[1].nodes != NULL) {
        bg_san_frag_free(&s_bg_san_frag_meshes[1], work->frag_models[1]);
        mem_set_fast(&s_bg_san_frag_meshes[1], 0, sizeof(BgSanFragMesh));
    }
    if (work->frag_models[0] != NULL) {
        mem_set_fast(&s_bg_san_frag_meshes[0], 0, sizeof(BgSanFragMesh));
        bg_san_frag_build(&s_bg_san_frag_meshes[0], work->frag_models[0]);
    }
    if (work->frag_models[1] != NULL) {
        mem_set_fast(&s_bg_san_frag_meshes[1], 0, sizeof(BgSanFragMesh));
        bg_san_frag_build(&s_bg_san_frag_meshes[1], work->frag_models[1]);
    }
    alloc_restore_heap();
    for (i = 0; i < 120; i++) {
        if (work->frag_models[0] != NULL) {
            bg_san_frag_step(&s_bg_san_frag_meshes[0], work->frag_models[0], 0);
            bg_san_frag_update_normals(&s_bg_san_frag_meshes[0]);
        }
        if (work->frag_models[1] != NULL) {
            bg_san_frag_step(&s_bg_san_frag_meshes[1], work->frag_models[1], 1);
            bg_san_frag_update_normals(&s_bg_san_frag_meshes[1]);
        }
    }
}

/* BgFuncs.pre_update: places the sand dust (with one screen). */
/* @orig main_rel 0x000D744C */
void bg_san_pre_update(void) {
    BgSanWork* work = g_bg_work.work;
    s32 count = camera_get_view_num();
    s32 i;

    for (i = 0; i < count; i++) {
        camera_set_view(i);
        bg_san_dust_init(work, i);
        camera_reset_viewport(i);
    }
}

/* BgFuncs.update: per screen the sand dust; then the splashes, the spot lights and the "GOROFRAG" models.
 * Installs phys.c's shadow material callback as BackgroundWork.draw_state[0] every frame. */
/* @orig main_rel 0x000D74C4 */
void bg_san_update(void) {
    BgSanWork* work = g_bg_work.work;
    u32 screen_bit = bg_screen_bit();
    s32 count;
    s32 i;

    bg_objects_animate_all();
    count = camera_get_view_num();
    for (i = 0; i < count; i++) {
        camera_set_view(i);
        bg_san_dust_update(work, i);
        camera_reset_viewport(i);
    }
    bg_san_splashes_update(work);
    bg_san_spots_update(work, screen_bit);
    if (work->frag_models[0] != NULL) {
        bg_san_frag_step(&s_bg_san_frag_meshes[0], work->frag_models[0], 0);
        bg_san_frag_update_normals(&s_bg_san_frag_meshes[0]);
    }
    if (work->frag_models[1] != NULL) {
        bg_san_frag_step(&s_bg_san_frag_meshes[1], work->frag_models[1], 1);
        bg_san_frag_update_normals(&s_bg_san_frag_meshes[1]);
    }
    /* port: BackgroundWork.draw_state holds the material callback as an untyped pointer */
    g_bg_work.draw_state[0] = (void*)phys_shadow_mat_callback;
}

/* BgFuncs.free: frees the "GOROFRAG" model states (in the scene heap), the screen effects and the spot
 * lights. */
/* @orig main_rel 0x000D75CC */
void bg_san_free(void) {
    BgSanWork* work = g_bg_work.work;

    alloc_use_game_heap();
    if (work->frag_models[0] != NULL) {
        bg_san_frag_free(&s_bg_san_frag_meshes[0], work->frag_models[0]);
        mem_set_fast(&s_bg_san_frag_meshes[0], 0, sizeof(BgSanFragMesh));
        work->frag_models[0] = NULL;
    }
    if (work->frag_models[1] != NULL) {
        bg_san_frag_free(&s_bg_san_frag_meshes[1], work->frag_models[1]);
        mem_set_fast(&s_bg_san_frag_meshes[1], 0, sizeof(BgSanFragMesh));
        work->frag_models[1] = NULL;
    }
    alloc_restore_heap();
    screfc_end_all();
    screfc_free_heap();
    bg_san_spots_free(work);
}

/* BgFuncs.draw: queues the dust and the splashes, draws the spot lights. */
/* @orig main_rel 0x000D7688 */
void bg_san_draw(void) {
    BgSanWork* work = g_bg_work.work;
    u32 screen_bit = bg_screen_bit();

    bg_san_dust_queue(work);
    bg_san_splashes_queue(work);
    bg_san_spots_draw(work, screen_bit);
    bg_draw_objects_default();
}

/* BgFuncs.unused_18, which nothing calls (empty). */
/* @orig main_rel 0x000D76EC */
void bg_san_unused_hook(void) {}

/* background.c (main_rel 0x9BBE4): keeps tracked point `index` for the next frame. */
/* @orig main_rel 0x000D76F0 */
void bg_san_set_tracked_pos(const Vec* pos, s16 index) {
    BgSanWork* work = g_bg_work.work;

    work->tracked_pos[index].x = pos->x;
    work->tracked_pos[index].y = pos->y;
    work->tracked_pos[index].z = pos->z;
}

/* background.c (main_rel 0x9BBE4): tracked point `index` of the previous frame. */
/* @orig main_rel 0x000D7724 */
void bg_san_get_tracked_pos(Vec* out, s16 index) {
    BgSanWork* work = g_bg_work.work;

    *out = work->tracked_pos[index];
}

/* background.c (main_rel 0x9BBE4, when a tracked point crossed the course surface since the last frame): up
 * to five free splash particles start at `pos`, fanned out around the vertical (one every 18 degrees), thrown
 * up with 17 * (0.3..1) * scale and 3 * scale outwards, size 100 * scale, lasting 300 * (0.7..1) * scale
 * frames, in a random shade of (235, 80, 30). */
/* @orig main_rel 0x000D7758 */
void bg_san_splash_spawn(const Vec* pos, f32 scale) {
    BgSanWork* work = g_bg_work.work;
    BgSanParticle* splash = work->splashes;
    f32 size = 100.0f * scale;
    f32 out_speed = 3.0f * scale;
    f32 shade;
    s32 spawned;
    s32 i;

    for (spawned = 0, i = 0; spawned < 5; i++, splash++) {
        if (i >= BG_SAN_SPLASH_NUM) {
            break;
        }
        if (splash->life > 0) {
            continue;
        }
        splash->pos.x = pos->x;
        splash->pos.y = pos->y;
        splash->pos.z = pos->z;
        shade = 0.7 + 0.3 * ((f32)bg_san_rand() / 32767.0f);
        splash->color.x = 235.0f * shade;
        splash->color.y = 80.0f * shade;
        splash->color.z = 30.0f * shade;
        splash->size = size;
        splash->rot = 0;
        splash->rot_speed = (s16)(s32)(512.0 * ((f32)bg_san_rand() / 32767.0f - 0.5));
        splash->life = (s16)(s32)(scale * (300.0 * (0.7 + 0.3 * ((f32)bg_san_rand() / 32767.0f))));
        splash->vel.x = 0.0f;
        splash->vel.z = out_speed;
        splash->vel.y = scale * (17.0 * (0.3 + 0.7 * ((f32)bg_san_rand() / 32767.0f)));
        /* 3276.8 = 0x10000 / 20 */
        mathutil_mtxA_from_rotate_y((s16)(s32)(3276.8f * (f32)spawned));
        mathutil_mtxA_tf_vec(&splash->vel, &splash->vel);
        spawned++;
    }
}

/* Zeroes all of the work's splash particles. */
/* @orig main_rel 0x000D79E4 */
static void bg_san_splashes_clear(BgSanWork* work) { memset(work->splashes, 0, sizeof(work->splashes)); }

/* The splashes fly (velocity * 0.98 and 0.08 gravity per frame), turn ever slower, grow towards 400 and fade
 * out over their last 80 frames. */
/* @orig main_rel 0x000D7A10 */
static void bg_san_splashes_update(BgSanWork* work) {
    BgSanParticle* splash = work->splashes;
    s32 n;
    f32 fade;

    for (n = BG_SAN_SPLASH_NUM; n != 0; n--) {
        if (splash->life > 0) {
            splash->vel.x = splash->vel.x * 0.98;
            splash->vel.y = splash->vel.y * 0.98;
            splash->vel.z = splash->vel.z * 0.98;
            splash->vel.y = splash->vel.y - 0.08f;
            splash->pos.x = splash->pos.x + splash->vel.x;
            splash->pos.y = splash->pos.y + splash->vel.y;
            splash->pos.z = splash->pos.z + splash->vel.z;
            splash->rot = (s16)(splash->rot + splash->rot_speed);
            splash->rot_speed = (s16)(s32)(splash->rot_speed * 0.99);
            splash->size = splash->size + 0.02 * (400.0f - splash->size);
            if (splash->life < 80) {
                fade = (f32)splash->life / 80.0f;
                splash->color.x = splash->color.x * fade;
                splash->color.y = splash->color.y * fade;
                splash->color.z = splash->color.z * fade;
            }
            if (splash->life > 0) {
                splash->life--;
            }
        }
        splash++;
    }
}

/* port: frame interpolation (docs/FRAMERATE.md "Tags (0.2.0)"): the tag of a splash or dust particle queued next (the
 * ordering table keeps it for its draw): the quad (drawn in view space) moves with the particle's position. A slot
 * used again starts in a later frame (splashes) or invisible (dust), so it never flies back from the old one. Nothing
 * while interpolation is off (fixed 60: GXPortInterpActive). */
static inline void bg_san_particle_interp_tag(u32 id, const BgSanParticle* particle) {
    Mtx world;

    if (!GXPortInterpActive()) {
        return;
    }
    bg_interp_mtx_from_translate(world, &particle->pos);
    GXPortInterpObjectEx(id, particle, world, NULL, 0);
}

/* Queues the live splashes the camera sees into font.c's depth-sorted ordering table (drawn by
 * bg_san_splash_draw). */
/* @orig main_rel 0x000D7B7C */
static void bg_san_splashes_queue(BgSanWork* work) {
    BgSanParticle* splash;
    BgSanParticleNode* node;
    void* entry;
    s32 i;

    mathutil_mtxA_from_mtxB();
    for (i = 0; i < BG_SAN_SPLASH_NUM; i++) {
        splash = &work->splashes[i];
        if (splash->life > 0 && view_frustum_test_sphere_display(&splash->pos, 0.70710677f * splash->size) != 0) {
            entry = sprite_order_bucket_pos(&splash->pos);
            node = sprite_work_alloc(sizeof(BgSanParticleNode));
            if (node != NULL) {
                node->draw = bg_san_splash_draw;
                node->particle = splash;
                bg_san_particle_interp_tag(BG_INTERP_ID_SAN_SPLASH, splash); /* port: (bg_san_particle_interp_tag) */
                sprite_order_insert(entry, node);
            }
        }
    }
    GXPortInterpObjectEnd(); /* port: (above) */
}

/* Draws a splash: efcmdl model 46's texture on a quad facing the camera, rolled by rot, tinted with the
 * particle's colour (texture colour and alpha times the konstant colour), additive, without depth writes. */
/* @orig main_rel 0x000D7C44 */
static void bg_san_splash_draw(BgSanParticleNode* node) {
    BgSanParticle* splash = node->particle;
    GmaModel* model = g_efcmdl_gma->models[46].model;
    Vec pos;
    PtclPutQuad quad;
    f32 alpha = 1.0f;
    GXTexObj* tex;

    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_tf_point(&splash->pos, &pos);
    mathutil_mtxA_from_translate(&pos);
    mathutil_mtxA_rotate_z(splash->rot);
    memset(&quad, 0, sizeof(quad));
    mathutil_mtxA_to_mtx(quad.mtx);
    quad.size = 0.70710677f * splash->size;
    quad.cull_radius = 2.0 * quad.size;
    quad.flags |= PTCLPUT_QUAD_CULL_RADIUS;
    quad.color.r = (u8)(s32)((f32)(u8)(s32)splash->color.x * alpha);
    quad.color.g = (u8)(s32)((f32)(u8)(s32)splash->color.y * alpha);
    quad.color.b = (u8)(s32)((f32)(u8)(s32)splash->color.z * alpha);
    quad.color.a = 0xFF;
    tex = model->tex_objs;
    gxutil_set_num_chans(0);
    gxutil_set_cull_mode(GX_CULL_FRONT);
    gxutil_load_tex_obj(tex, GX_TEXMAP0);
    gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
    gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
    gxutil_set_tev_swap_mode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    gxutil_set_tev_kcolor_sel(GX_TEVSTAGE0, GX_TEV_KCSEL_K0);
    gxutil_set_tev_kalpha_sel(GX_TEVSTAGE0, GX_TEV_KASEL_K0_A);
    gxutil_set_tev_direct(GX_TEVSTAGE0);
    gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_KONST, GX_CC_TEXC, GX_CC_ZERO);
    gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_KONST, GX_CA_TEXA, GX_CA_ZERO);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_num_tev_stages(1);
    gxutil_set_num_tex_gens(1);
    gxutil_set_z_mode(GX_TRUE, GX_ALWAYS, GX_FALSE);
    gxutil_enable_fog(0);
    gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_INVDSTCLR, GX_BL_ONE, GX_LO_OR);
    gxutil_set_z_mode(GX_TRUE, GX_LEQUAL, GX_FALSE);
    mathutil_mtxA_from_identity();
    ptclput_draw_quad(&quad);
}

/* Places a dust particle at random for the machine the camera of `screen` follows (nothing without
 * one), like bg_lig.c's flash points: along the machine's forward axis from the camera by speed / 10 + near +
 * t * (100 - near), t in -0.5..1, then randomly up and sideways, 5 more along x; the nearer
 * the particle, the stronger its sand colour (170, 120, 32). */
/* @orig main_rel 0x000D7EF4 */
static void bg_san_dust_spawn(BgSanParticle* dust, s32 screen) {
    Vec eye;
    Vec prev_eye;
    Vec at;
    Vec up;
    Vec fwd;
    Vec side;
    Vec pos;
    f32 fovy;
    f32 aspect;
    f32 near_z;
    f32 far_z;
    f32 t;
    f32 speed;
    f32 dist;
    f32 tan_half_fovy;
    f32 offset;
    f32 width;
    f32 shade;
    s32 rnd;
    s16 car;

    camera_get_eye((u8)screen, &eye);
    camera_get_prev_eye((u8)screen, &prev_eye);
    camera_get_at((u8)screen, &at);
    camera_get_up((u8)screen, &up);
    car = camera_get_current_target();
    if (car < 0) {
        return;
    }
    speed = car_get_speed(car);
    /* fwd = the machine's orientation applied to (0, 0, -1) as a direction, normalised. dist = speed / 10 + near
     * + t x (100 - near), t = 1.5 x (a random 0 .. 32767 / 32767) - 0.5. */
    fwd.x = 0.0f;
    fwd.y = 0.0f;
    fwd.z = -1.0f;
    car_get_orientation(car, g_mtxa);
    mathutil_mtxA_tf_vec(&fwd, &fwd);
    mathutil_vec_normalize_len(&fwd);
    prog_get_perspective(&fovy, &aspect, &near_z, &far_z);
    speed = speed / 10.0f;
    pos = eye;
    t = 1.5f * ((f32)bg_san_rand() / 32767.0f) - 0.5f;
    dist = speed + (near_z + t * (100.0f - near_z));
    pos.x = pos.x + fwd.x * dist;
    pos.y = pos.y + fwd.y * dist;
    pos.z = pos.z + fwd.z * dist;
    /* side = fwd x up (up = the camera's up). Offsets from eye + dist x fwd: along up dist / 10 x
     * tan_half_fovy x (r - 0.5), along side aspect x dist x tan_half_fovy x (r - 0.5), r two new random
     * 0 .. 1 numbers; then x + 5. */
    rnd = bg_san_rand();
    tan_half_fovy = prog_get_tan_half_fovy();
    offset = dist / 10.0f * tan_half_fovy * ((f32)rnd / 32767.0f - 0.5f);
    side.x = ppc_fnmsubs(fwd.z, up.y, fwd.y * up.z);
    side.y = ppc_fnmsubs(fwd.x, up.z, fwd.z * up.x);
    side.z = ppc_fnmsubs(fwd.y, up.x, fwd.x * up.y);
    pos.x = pos.x + up.x * offset;
    pos.y = pos.y + up.y * offset;
    pos.z = pos.z + up.z * offset;
    rnd = bg_san_rand();
    tan_half_fovy = prog_get_tan_half_fovy();
    width = aspect * (dist * tan_half_fovy);
    shade = 1.0f - t * 1.0f;
    offset = width * ((f32)rnd / 32767.0f - 0.5f);
    pos.x = pos.x + side.x * offset;
    pos.y = pos.y + side.y * offset;
    pos.z = pos.z + side.z * offset;
    pos.x = pos.x + 5.0f;
    dust->pos = pos;
    /* shade = 1 - t held to 0 .. 0.6, colour (170, 120, 32) x shade; size (90 + speed / 10) x (0.6 .. 1);
     * rot random; rot_speed -384 .. 384; life 15. */
    shade = (shade < 0.0f) ? 0.0f : ((shade > 0.6f) ? 0.6f : shade);
    dust->color.x = 170.0f * shade;
    dust->color.y = 120.0f * shade;
    dust->color.z = 32.0f * shade;
    dust->size = (90.0f + speed) * (0.6f + 0.4f * ((f32)bg_san_rand() / 32767.0f));
    dust->rot = (s16)bg_san_rand();
    dust->rot_speed = (s16)(s32)(768.0f * ((f32)bg_san_rand() / 32767.0f - 0.5f));
    dust->life = 15;
}

/* Places all dust particles (one screen only; `screen` is not used: they follow screen 0). */
/* @orig main_rel 0x000D8388 */
static void bg_san_dust_init(BgSanWork* work, s32 screen) {
    s32 i;

    (void)screen;
    if (camera_get_view_num() < 2) {
        for (i = 0; i < BG_SAN_DUST_NUM; i++) {
            bg_san_dust_spawn(&work->dust[i], 0);
        }
    }
}

/* Distance from `pos` to `eye` (inlined in the original). */
static inline f32 bg_san_eye_dist(const Vec* pos, const Vec* eye) {
    f32 dx = pos->x - eye->x;
    f32 dy = pos->y - eye->y;
    f32 dz = pos->z - eye->z;

    return mathutil_sqrt(ppc_len2(dx, dy, dz));
}

/* One screen only (and with a machine for the camera): eases dust_level by the course boxes the camera is
 * in; the first BG_SAN_DUST_NUM - 1 particles drift (+2.5 x, +0.1 z per frame) and turn, and count the frames
 * they are out of view or farther than 50 + speed / 10 from every camera (they count down while seen), being
 * placed again above 15; the last one stays 20 in front of the camera (size 70, colour (170, 120, 33)). */
/* @orig main_rel 0x000D83E4 */
static void bg_san_dust_update(BgSanWork* work, s32 screen) {
    BgSanParticle* dust;
    Vec eye;
    Vec prev_eye;
    Vec eye0;
    Vec at;
    Vec dir;
    f32 speed;
    f32 dist;
    u32 box_flags;
    u32 count;
    u32 j;
    s32 i;
    s16 car;

    camera_get_eye((u8)screen, &eye);
    camera_get_prev_eye((u8)screen, &prev_eye);
    car = camera_get_current_target();
    if (car < 0) {
        return;
    }
    if (camera_get_view_num() >= 2) {
        return;
    }
    speed = car_get_speed(car);
    box_flags = coli_course_box_flags(&eye, 3);
    if (box_flags & 1) {
        work->dust_level = work->dust_level + 0.05 * (1.0f - work->dust_level);
    } else if (box_flags & 2) {
        work->dust_level = work->dust_level + 0.05 * (0.5f - work->dust_level);
    } else {
        work->dust_level = work->dust_level + 0.05 * -work->dust_level;
    }
    for (i = 0; i < BG_SAN_DUST_NUM - 1; i++) {
        dust = &work->dust[i];
        dust->pos.x += 2.5f;
        dust->pos.z += 0.1f;
        dust->rot = (s16)(dust->rot + dust->rot_speed);
        count = camera_get_view_num();
        camera_get_eye(0, &eye0);
        dist = bg_san_eye_dist(&dust->pos, &eye0);
        for (j = 1; j < count; j++) {
            camera_get_eye((u8)j, &eye0);
            /* the original's minimum macro computes the smaller distance again */
            dist = (dist < bg_san_eye_dist(&dust->pos, &eye0)) ? dist : bg_san_eye_dist(&dust->pos, &eye0);
        }
        if (camera_test_sphere(&dust->pos, dust->size) == 0) {
            dust->life++;
        } else if (dist > 50.0f + speed / 10.0f) {
            dust->life++;
        } else if (dust->life > 0) {
            dust->life--;
        }
        if (dust->life > 15) {
            bg_san_dust_spawn(dust, screen);
        }
    }
    dust = &work->dust[BG_SAN_DUST_NUM - 1];
    if (dust->life > 0) {
        dust->life--;
    }
    camera_get_eye((u8)screen, &eye0);
    camera_get_at((u8)screen, &at);
    dir.x = at.x - eye0.x;
    dir.y = at.y - eye0.y;
    dir.z = at.z - eye0.z;
    mathutil_vec_normalize_len(&dir);
    dust->pos.x = eye0.x + dir.x * 20.0f;
    dust->pos.y = eye0.y + dir.y * 20.0f;
    dust->pos.z = eye0.z + dir.z * 20.0f;
    dust->size = 70.0f;
    dust->color.x = 170.0f;
    dust->color.y = 120.0f;
    dust->color.z = 33.0f;
}

/* Queues the dust particles the camera sees into entry 0 of font.c's ordering table (drawn by
 * bg_san_dust_draw), with one screen and a dust level of at least 0.1. */
/* @orig main_rel 0x000D8784 */
static void bg_san_dust_queue(BgSanWork* work) {
    BgSanParticle* dust;
    BgSanParticleNode* node;
    void* entry;
    f32 radius_scale;
    u8 i;

    if (camera_get_view_num() >= 2) {
        return;
    }
    if (work->dust_level < 0.1f) {
        return;
    }
    radius_scale = 0.70710677f;
    for (i = 0; i < BG_SAN_DUST_NUM; i++) {
        mathutil_mtxA_from_mtxB();
        dust = &work->dust[i];
        if (view_frustum_test_sphere_display(&dust->pos, radius_scale * dust->size) != 0) {
            entry = sprite_order_bucket_at(0);
            node = sprite_work_alloc(sizeof(BgSanParticleNode));
            if (node != NULL) {
                node->draw = bg_san_dust_draw;
                node->particle = dust;
                bg_san_particle_interp_tag(BG_INTERP_ID_SAN_DUST, dust); /* port: (bg_san_particle_interp_tag) */
                sprite_order_insert(entry, node);
            }
        }
    }
    GXPortInterpObjectEnd(); /* port: (above) */
}

/* Draws a dust particle like bg_san_splash_draw, faded out nearer than 20 to the nearest camera and while it
 * is counting out-of-view frames, and scaled by the dust level (not drawn below 0.1). */
/* @orig main_rel 0x000D8878 */
static void bg_san_dust_draw(BgSanParticleNode* node) {
    BgSanWork* work = g_bg_work.work;
    BgSanParticle* dust = node->particle;
    GmaModel* model = g_efcmdl_gma->models[46].model;
    Vec pos;
    Vec eye;
    PtclPutQuad quad;
    f32 dist;
    f32 fade;
    f32 alpha;
    f32 level;
    u32 count;
    u32 i;
    GXTexObj* tex;

    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_tf_point(&dust->pos, &pos);
    mathutil_mtxA_from_translate(&pos);
    mathutil_mtxA_rotate_z(dust->rot);
    count = camera_get_view_num();
    camera_get_eye(0, &eye);
    dist = bg_san_eye_dist(&dust->pos, &eye);
    for (i = 1; i < count; i++) {
        camera_get_eye((u8)i, &eye);
        /* the original's minimum macro computes the smaller distance again */
        dist = (dist < bg_san_eye_dist(&dust->pos, &eye)) ? dist : bg_san_eye_dist(&dust->pos, &eye);
    }
    if (dist < 20.0f) {
        fade = dist / 20.0f;
    } else {
        fade = 1.0f;
    }
    if (dust->life > 0) {
        fade = fade * (1.0f - (f32)dust->life / 15.0f);
    }
    memset(&quad, 0, sizeof(quad));
    mathutil_mtxA_to_mtx(quad.mtx);
    alpha = (fade < 0.0f) ? 0.0f : ((fade > 1.0f) ? 1.0f : fade);
    level = work->dust_level;
    quad.size = 0.70710677f * dust->size;
    quad.color.r = (u8)(s32)((f32)(u8)(s32)dust->color.x * alpha * level);
    quad.color.g = (u8)(s32)((f32)(u8)(s32)dust->color.y * alpha * level);
    quad.color.b = (u8)(s32)((f32)(u8)(s32)dust->color.z * alpha * level);
    quad.color.a = 0xFF;
    if (alpha * level < 0.1f) {
        return;
    }
    quad.cull_radius = 2.0 * quad.size;
    quad.flags |= PTCLPUT_QUAD_CULL_RADIUS;
    tex = model->tex_objs;
    gxutil_set_num_chans(0);
    gxutil_set_cull_mode(GX_CULL_FRONT);
    gxutil_load_tex_obj(tex, GX_TEXMAP0);
    gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
    gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
    gxutil_set_tev_swap_mode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    gxutil_set_tev_kcolor_sel(GX_TEVSTAGE0, GX_TEV_KCSEL_K0);
    gxutil_set_tev_kalpha_sel(GX_TEVSTAGE0, GX_TEV_KASEL_K0_A);
    gxutil_set_tev_direct(GX_TEVSTAGE0);
    gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_KONST, GX_CC_TEXC, GX_CC_ZERO);
    gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_KONST, GX_CA_TEXA, GX_CA_ZERO);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_num_tev_stages(1);
    gxutil_set_num_tex_gens(1);
    gxutil_set_z_mode(GX_TRUE, GX_ALWAYS, GX_FALSE);
    gxutil_enable_fog(0);
    gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_INVDSTCLR, GX_BL_ONE, GX_LO_OR);
    mathutil_mtxA_from_identity();
    ptclput_draw_quad(&quad);
}

/* Sets up each of the work's spot_count spot lights: peek_count 1, then bg_spot_init. */
/* @orig main_rel 0x000D8CA8 */
static void bg_san_spots_init(BgSanWork* work) {
    BgSpotLight* spot = work->spots;
    s32 n;

    for (n = work->spot_count; n > 0; n--) {
        spot->peek_count = 1;
        bg_spot_init(spot);
        spot++;
    }
}

/* Frees each of the work's spot_count spot lights (bg_spot_free). */
/* @orig main_rel 0x000D8D08 */
static void bg_san_spots_free(BgSanWork* work) {
    BgSpotLight* spot = work->spots;
    s32 n;

    for (n = work->spot_count; n > 0; n--) {
        bg_spot_free(spot);
        spot++;
    }
}

/* Colours the spot lights (white ones blue-white, red ones red, the others pulsing with the frame counter)
 * and updates them for the screens `screen_bit` (as bg_lig.c's). */
/* @orig main_rel 0x000D8D58 */
static void bg_san_spots_update(BgSanWork* work, u32 screen_bit) {
    BgSpotLight* spot = work->spots;
    s32 n;

    for (n = work->spot_count; n > 0; n--) {
        if (spot->flags & BG_SPOT_FLAG_WHITE) {
            spot->color[0] = 0.65f;
            spot->color[1] = 0.75f;
            spot->color[2] = 1.0f;
        } else if (spot->flags & BG_SPOT_FLAG_RED) {
            spot->color[0] = 1.0f;
            spot->color[1] = 0.0f;
            spot->color[2] = 0.0f;
        } else {
            /* 182.04445 = 0x10000 / 360: one degree per frame */
            spot->color[0] = fabsf(mathutil_sin((s16)(s32)(182.04445f * (f32)(u32)g_frame_counter)));
            spot->color[1] = fabsf(mathutil_sin((s16)(s32)(0.5 * (182.04445f * (f32)(u32)g_frame_counter))));
            spot->color[2] = fabsf(mathutil_sin((s16)(s32)(2.0 * (182.04445f * (f32)(u32)g_frame_counter))));
        }
        bg_spot_update(spot, screen_bit);
        spot++;
    }
}

/* Draws each of the work's spot_count spot lights for screen_bit (bg_spot_draw). */
/* @orig main_rel 0x000D8EEC */
static void bg_san_spots_draw(BgSanWork* work, u32 screen_bit) {
    BgSpotLight* spot = work->spots;
    s32 n;

    for (n = work->spot_count; n > 0; n--) {
        bg_spot_draw(spot, screen_bit);
        spot++;
    }
}

/* BgFuncs.model_func: keeps the textures of the wave pattern models and the first "GOROFRAG" models
 * found. */
/* @orig main_rel 0x000D8F4C */
s32 bg_san_model_func(s32 index, void* item) {
    GmaModelEntry* entry = item;
    GmaModel* model = entry->model;
    BgSanWork* work = g_bg_work.work;

    switch (index) {
        case 0: /* "SAN_WAVE_PAT_M" */
            work->wave_tex_m = model->tex_objs;
            break;
        case 1: /* "SAN_WAVE_PAT_S" */
            work->wave_tex_s = model->tex_objs;
            break;
        case 2: /* "GOROFRAG_vtx" */
            if (work->frag_models[0] == NULL) {
                work->frag_models[0] = model;
            }
            break;
        case 3: /* "GOROFRAG2_vtx" */
            if (work->frag_models[1] == NULL) {
                work->frag_models[1] = model;
            }
            break;
    }
    return 1;
}

/* BgFuncs.object_func: the patrol lamps "PATLAMP_A".."PATLAMP_D" become turning spot lights (white, red, white
 * and red with flag 0x08000000). */
/* @orig main_rel 0x000D8FC4 */
s32 bg_san_object_func(s32 index, void* item) {
    BgSanWork* work = g_bg_work.work;

    switch (index) {
        case 0:
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_ANIMATED;
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_WHITE;
            work->spots[work->spot_count].obj = item;
            work->spot_count++;
            if (work->spot_count >= BG_SAN_SPOT_MAX) {
                GAME_PANIC_AT("bg_san.c", 1255, "SPOT LIGHT OVER!");
            }
            break;
        case 1:
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_ANIMATED;
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_RED;
            work->spots[work->spot_count].obj = item;
            work->spot_count++;
            if (work->spot_count >= BG_SAN_SPOT_MAX) {
                GAME_PANIC_AT("bg_san.c", 1262, "SPOT LIGHT OVER!");
            }
            break;
        case 2:
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_ANIMATED;
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_WHITE;
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_NO_BEAM;
            work->spots[work->spot_count].obj = item;
            work->spot_count++;
            if (work->spot_count >= BG_SAN_SPOT_MAX) {
                GAME_PANIC_AT("bg_san.c", 1270, "SPOT LIGHT OVER!");
            }
            break;
        case 3:
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_ANIMATED;
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_RED;
            work->spots[work->spot_count].flags |= BG_SPOT_FLAG_NO_BEAM;
            work->spots[work->spot_count].obj = item;
            work->spot_count++;
            if (work->spot_count >= BG_SAN_SPOT_MAX) {
                GAME_PANIC_AT("bg_san.c", 1278, "SPOT LIGHT OVER!");
            }
            break;
    }
    return 1;
}

/* Builds the cloth state of a "GOROFRAG" model (in the current heap): one node per vertex position (the
 * vertices at the same place share it), the original positions kept in saved_pos. The nodes are sorted: the
 * pinned ones first, then the free ones by x; from the first free node on, a group of 9 and ten groups of 11 are
 * each sorted by y (top first). Nodes 31 and 32 become the pinned nodes nearest (in x/y) to nodes 33/42 and
 * 41/52; node 32 is then moved behind node 41, which gives a grid of rows of 11 from node 31 whose first row
 * hangs from its two end nodes. Grid nodes get the weight -(row + 1) / 12; links join the neighbours in a row
 * and in a column. */
/* @orig main_rel 0x000D9224 */
static void bg_san_frag_build(BgSanFragMesh* mesh, GmaModel* model) {
    GmaSkinHeader* hdr;
    GmaSkinVtx* vtx;
    BgSanFragNode* nodes;
    BgSanFragNode* node;
    BgSanFragNode* other;
    BgSanFragNode* grid;
    BgSanFragNode* group;
    BgSanFragNode* best;
    BgSanFragNode tmp;
    f32 dx;
    f32 dy;
    f32 dz;
    f32 dist;
    f32 best_dist;
    f32 ref_x;
    f32 ref_y;
    f32 t;
    s32 found;
    s32 k;
    u32 i;
    u32 j;
    u32 g;
    u32 n;

    if (model == NULL) {
        return;
    }
    mesh->node_num = 0;
    mesh->link_num = 0;
    hdr = avdisp_get_skin_header(model);
    vtx = avdisp_get_skin_vtxs(model);
    mesh->nodes = alloc_calloc(g_main_heap, hdr->vtx_count * sizeof(BgSanFragNode), "bg_san.c", 1302);
    mesh->saved_pos = alloc_calloc(g_main_heap, hdr->vtx_count * sizeof(Vec), "bg_san.c", 1303);
    for (i = 0; i < hdr->vtx_count; i++) {
        mesh->saved_pos[i] = vtx->pos;
        vtx++;
    }

    /* one node per vertex position */
    vtx = avdisp_get_skin_vtxs(model);
    mesh->node_num = 0;
    for (i = 0; i < hdr->vtx_count; i++, vtx++) {
        nodes = mesh->nodes;
        found = -1;
        for (j = 0, node = nodes; j < mesh->node_num; j++, node++) {
            dx = node->pos.x - vtx->pos.x;
            dy = node->pos.y - vtx->pos.y;
            dz = node->pos.z - vtx->pos.z;
            if (ppc_len2(dx, dy, dz) < 1.0e-5) {
                found = (s32)j;
                break;
            }
        }
        if (found != -1) {
            node = &nodes[found];
            node->vtx[node->vtx_num] = (u16)i;
            mesh->nodes[found].vtx_num++;
        } else {
            node = &nodes[mesh->node_num];
            node->rest = vtx->pos;
            node->prev = node->rest;
            node->pos = node->prev;
            node->vel.x = 0.0f;
            node->vel.y = 0.0f;
            node->vel.z = 0.0f;
            node->flags = vtx->flags;
            mem_set_fast(node->vtx, 0xFF, 4 * sizeof(u16));
            node->vtx_num = 1;
            node->vtx[0] = (u16)i;
            node->unk_01 = 0;
            mesh->node_num++;
        }
    }

    /* the vertices the model marks move freely, the others are pinned */
    for (i = 0, node = mesh->nodes; i < mesh->node_num; i++, node++) {
        if (node->flags & 1) {
            node->weight = -1.0f;
            node->flags = 0;
        } else {
            node->weight = 0.0f;
            node->flags = BG_SAN_FRAG_NODE_PINNED;
        }
    }

    /* the pinned nodes first */
    for (i = 0, node = mesh->nodes; i < mesh->node_num - 1; i++, node++) {
        for (j = i + 1, other = &mesh->nodes[i + 1]; j < mesh->node_num; j++, other++) {
            if (!(node->flags & BG_SAN_FRAG_NODE_PINNED) && (other->flags & BG_SAN_FRAG_NODE_PINNED)) {
                tmp = *node;
                *node = *other;
                *other = tmp;
            }
        }
    }
    /* the free nodes by x */
    for (i = 0, node = mesh->nodes; i < mesh->node_num - 1; i++, node++) {
        for (j = i + 1, other = &mesh->nodes[i + 1]; j < mesh->node_num; j++, other++) {
            if (!(node->flags & BG_SAN_FRAG_NODE_PINNED) && !(other->flags & BG_SAN_FRAG_NODE_PINNED) &&
                node->pos.x > other->pos.x) {
                tmp = *node;
                *node = *other;
                *other = tmp;
            }
        }
    }
    /* from the first free node: 9 nodes, then 10 groups of 11, each by y (top first) */
    grid = mesh->nodes;
    for (n = 0; n < mesh->node_num; n++) {
        if (!(grid->flags & BG_SAN_FRAG_NODE_PINNED)) {
            break;
        }
        grid++;
    }
    for (i = 0; i < 8; i++) {
        for (j = i + 1; j < 9; j++) {
            if (grid[i].pos.y < grid[j].pos.y) {
                tmp = grid[i];
                grid[i] = grid[j];
                grid[j] = tmp;
            }
        }
    }
    for (g = 0, group = grid + 9; g < 10; g++, group += BG_SAN_FRAG_ROW_LEN) {
        for (i = 0; i < 10; i++) {
            for (j = i + 1; j < 11; j++) {
                if (group[i].pos.y < group[j].pos.y) {
                    tmp = group[i];
                    group[i] = group[j];
                    group[j] = tmp;
                }
            }
        }
    }

    /* the pinned node nearest to (node 33 x, node 42 y) becomes node 31 (all nodes but the last are searched) */
    best = mesh->nodes;
    best_dist = 100000.0f;
    ref_x = mesh->nodes[33].pos.x;
    ref_y = mesh->nodes[42].pos.y;
    for (i = 0, node = mesh->nodes; i < mesh->node_num - 1; i++, node++) {
        if (node->flags & BG_SAN_FRAG_NODE_PINNED) {
            dx = node->pos.x - ref_x;
            dy = node->pos.y - ref_y;
            dz = 0.0f;
            dist = mathutil_sqrt(ppc_len2(dx, dy, dz));
            if (best_dist > dist) {
                best_dist = dist;
                best = node;
            }
        }
    }
    tmp = mesh->nodes[31];
    mesh->nodes[31] = *best;
    *best = tmp;
    /* the pinned node nearest to (node 41 x, node 52 y) becomes node 32 */
    best_dist = 100000.0f;
    dz = 0.0f;
    best = mesh->nodes;
    ref_x = mesh->nodes[41].pos.x;
    ref_y = mesh->nodes[52].pos.y;
    for (i = 0, node = mesh->nodes; i < mesh->node_num; i++, node++) {
        if (node->flags & BG_SAN_FRAG_NODE_PINNED) {
            dx = node->pos.x - ref_x;
            dy = node->pos.y - ref_y;
            dist = mathutil_sqrt(ppc_len2(dx, dy, dz));
            if (best_dist > dist) {
                best_dist = dist;
                best = node;
            }
        }
    }
    tmp = mesh->nodes[32];
    mesh->nodes[32] = *best;
    *best = tmp;
    /* ... and moves behind node 41: nodes 31 and 41 are the ends of the first row */
    tmp = mesh->nodes[32];
    for (i = 33; i < 42; i++) {
        mesh->nodes[i - 1] = mesh->nodes[i];
    }
    mesh->nodes[41] = tmp;

    /* weights of the grid: heavier towards the bottom, the two ends of the first row pinned */
    for (k = 0, node = &mesh->nodes[BG_SAN_FRAG_GRID_FIRST]; (u32)k < mesh->node_num - BG_SAN_FRAG_GRID_FIRST;
         k++, node++) {
        t = (f32)(k / BG_SAN_FRAG_ROW_LEN + 1) / 12.0f;
        node->weight = -((t < 0.0f) ? 0.0f : ((t > 1.0f) ? 1.0f : t));
        if (k == 0 || k == 10) {
            node->weight = 0.0f;
        }
    }

    /* links: the neighbours in a row, then the neighbours in a column */
    mesh->link_num = BG_SAN_FRAG_LINK_NUM;
    mesh->links = alloc_calloc(g_main_heap, mesh->link_num * sizeof(BgSanFragLink), "bg_san.c", 1479);
    n = 0;
    for (i = 0, node = &mesh->nodes[BG_SAN_FRAG_GRID_FIRST]; i < mesh->node_num - (BG_SAN_FRAG_GRID_FIRST + 1);
         i++, node++) {
        if ((i + 1) % BG_SAN_FRAG_ROW_LEN != 0) {
            mesh->links[n].a = node;
            mesh->links[n].b = node + 1;
            dx = node->pos.x - node[1].pos.x;
            dy = node->pos.y - node[1].pos.y;
            dz = node->pos.z - node[1].pos.z;
            mesh->links[n].len2 = ppc_len2(dx, dy, dz);
            n++;
        }
    }
    for (i = 0, node = &mesh->nodes[BG_SAN_FRAG_GRID_FIRST];
         i < mesh->node_num - (BG_SAN_FRAG_GRID_FIRST + BG_SAN_FRAG_ROW_LEN); i++, node++) {
        mesh->links[n].a = node;
        mesh->links[n].b = node + BG_SAN_FRAG_ROW_LEN;
        dx = node->pos.x - node[BG_SAN_FRAG_ROW_LEN].pos.x;
        dy = node->pos.y - node[BG_SAN_FRAG_ROW_LEN].pos.y;
        dz = node->pos.z - node[BG_SAN_FRAG_ROW_LEN].pos.z;
        mesh->links[n].len2 = ppc_len2(dx, dy, dz);
        n++;
    }
}

/* The drift added to the velocity of every node each step: x by DRIFT * (rand - 0.25), z by 10 * DRIFT *
 * (rand - 0.5) (in double precision from the float 0.02, as the original computes it). */
#define BG_SAN_FRAG_DRIFT ((f64)0.02f)

/* One step of a "GOROFRAG" cloth: the free nodes move by their velocity and fall, 4 passes over the links pull
 * stretched node pairs back to their rest distance (shared by the weights), the velocities follow the movement
 * (with random drift), and the model's vertices take the node positions. */
/* @orig main_rel 0x000D9D8C */
static void bg_san_frag_step(BgSanFragMesh* mesh, GmaModel* model, s32 index) {
    GmaSkinVtx* vtxs;
    BgSanFragNode* node;
    BgSanFragNode* a;
    BgSanFragNode* b;
    BgSanFragLink* link;
    Vec d;
    f32 len;
    f32 inv;
    f32 k;
    f32 ka;
    f32 kb;
    s32 pass;
    u32 i;
    u32 j;

    if (mesh == NULL || model == NULL) {
        return;
    }
    vtxs = avdisp_get_skin_vtxs(model);
    /* Nodes without BG_SAN_FRAG_NODE_PINNED: prev = pos, pos += vel, then pos.y -= 0.5 x 9.8 / 60 / 60 and
     * vel.y -= 9.8 / 60 / 60. */
    for (i = 0, node = mesh->nodes; i < mesh->node_num; i++, node++) {
        if (!(node->flags & BG_SAN_FRAG_NODE_PINNED)) {
            node->prev = node->pos;
            node->pos.x = node->pos.x + node->vel.x;
            node->pos.y = node->pos.y + node->vel.y;
            node->pos.z = node->pos.z + node->vel.z;
            node->pos.y = node->pos.y - 0.5 * 9.8f / 60.0 / 60.0;
            node->vel.y = node->vel.y - 9.8f / 60.0f / 60.0f;
        }
    }
    /* 4 passes over the links with both ends set. Only a stretched link (|a - b|^2 - 0.0001 > len2) is solved:
     * the excess |a - b| - sqrt(len2) is shared, a moves towards b by weight_a / (weight_a + weight_b) of it and
     * b towards a by weight_b / (weight_a + weight_b). */
    for (pass = 0; pass < 4; pass++) {
        link = mesh->links;
        for (j = 0; j < mesh->link_num; j++, link++) {
            a = link->a;
            b = link->b;
            if (a == NULL || b == NULL) {
                continue;
            }
            d.x = a->pos.x - b->pos.x;
            d.y = a->pos.y - b->pos.y;
            d.z = a->pos.z - b->pos.z;
            len = ppc_len2(d.x, d.y, d.z);
            if (len - 0.0001f > link->len2) {
                inv = mathutil_rsqrt_and_sqrt(len, &len);
                len = inv * (len - mathutil_sqrt(link->len2));
                d.x = d.x * len;
                d.y = d.y * len;
                d.z = d.z * len;
                k = 1.0f / (a->weight + b->weight);
                ka = a->weight * k;
                kb = b->weight * k;
                a->pos.x = a->pos.x - d.x * ka;
                a->pos.y = a->pos.y - d.y * ka;
                a->pos.z = a->pos.z - d.z * ka;
                b->pos.x = b->pos.x + d.x * kb;
                b->pos.y = b->pos.y + d.y * kb;
                b->pos.z = b->pos.z + d.z * kb;
            }
        }
    }
    /* the original has two identical copies of this loop, one for index 0 and one for the other models */
    (void)index;
    /* Every node, pinned ones too: vel = 0.9 x vel + 0.1 x (pos - prev) + drift; drift on x BG_SAN_FRAG_DRIFT
     * times (r - 0.25), on y 0.004 times r, on z BG_SAN_FRAG_DRIFT times (10 r - 5), r a new random 0 .. 1 each. */
    for (i = 0, node = mesh->nodes; i < mesh->node_num; i++, node++) {
        node->vel.x = node->vel.x * 0.9;
        node->vel.y = node->vel.y * 0.9;
        node->vel.z = node->vel.z * 0.9;
        node->vel.x = node->vel.x + 0.1 * (node->pos.x - node->prev.x);
        node->vel.y = node->vel.y + 0.1 * (node->pos.y - node->prev.y);
        node->vel.z = node->vel.z + 0.1 * (node->pos.z - node->prev.z);
        node->vel.x = node->vel.x + (BG_SAN_FRAG_DRIFT * ((f32)bg_san_rand() / 32767.0f) - BG_SAN_FRAG_DRIFT / 4.0);
        node->vel.y = node->vel.y + 0.004f * ((f32)bg_san_rand() / 32767.0f);
        node->vel.z =
            node->vel.z + (BG_SAN_FRAG_DRIFT * 10.0 * ((f32)bg_san_rand() / 32767.0f) - BG_SAN_FRAG_DRIFT * 5.0);
    }
    /* Each skin vertex a node lists (vtx[0 .. vtx_num - 1]) takes the node's position. */
    for (i = 0, node = mesh->nodes; i < mesh->node_num; i++, node++) {
        for (j = 0; j < node->vtx_num; j++) {
            vtxs[node->vtx[j]].pos = node->pos;
        }
    }
}

/* The normal of a grid node: the cross product of the normalised directions to its neighbours `na` and `nb`
 * (written out in each of the four cases in the original). */
static inline void bg_san_frag_node_normal(const BgSanFragNode* node, const BgSanFragNode* na, const BgSanFragNode* nb,
                                           Vec* nrm) {
    Vec a;
    Vec b;

    a.x = na->pos.x - node->pos.x;
    a.y = na->pos.y - node->pos.y;
    a.z = na->pos.z - node->pos.z;
    b.x = nb->pos.x - node->pos.x;
    b.y = nb->pos.y - node->pos.y;
    b.z = nb->pos.z - node->pos.z;
    mathutil_vec_normalize_len(&a);
    mathutil_vec_normalize_len(&b);
    nrm->x = ppc_fnmsubs(a.z, b.y, a.y * b.z);
    nrm->y = ppc_fnmsubs(a.x, b.z, a.z * b.x);
    nrm->z = ppc_fnmsubs(a.y, b.x, a.x * b.y);
}

/* Writes the normals of the grid nodes' vertices into mesh->nrm_model: the cross product of the directions to
 * two neighbours (the next node of the row and the node below it; other neighbours at the end of a row and in
 * the last row). Nothing sets nrm_model, so this does nothing in the game. */
/* @orig main_rel 0x000DA3A0 */
static void bg_san_frag_update_normals(BgSanFragMesh* mesh) {
    GmaSkinVtx* vtxs;
    BgSanFragNode* node;
    Vec nrm;
    u32 i;
    u32 j;

    if (mesh == NULL || mesh->nrm_model == NULL) {
        return;
    }
    vtxs = avdisp_get_skin_vtxs(mesh->nrm_model);
    for (i = 0, node = &mesh->nodes[BG_SAN_FRAG_GRID_FIRST]; i < mesh->node_num - BG_SAN_FRAG_GRID_FIRST; i++, node++) {
        if (i > mesh->node_num - 12) {
            if (i + 1 == BG_SAN_FRAG_ROW_LEN) {
                bg_san_frag_node_normal(node, node - 1, node - BG_SAN_FRAG_ROW_LEN, &nrm);
            } else {
                bg_san_frag_node_normal(node, node - BG_SAN_FRAG_ROW_LEN, node + 1, &nrm);
            }
        } else {
            if (i + 1 == BG_SAN_FRAG_ROW_LEN) {
                bg_san_frag_node_normal(node, node + BG_SAN_FRAG_ROW_LEN, node - 1, &nrm);
            } else {
                bg_san_frag_node_normal(node, node + 1, node + BG_SAN_FRAG_ROW_LEN, &nrm);
            }
        }
        for (j = 0; j < node->vtx_num; j++) {
            vtxs[node->vtx[j]].nrm = nrm;
        }
    }
}

/* Puts the model's original vertex positions back and frees the cloth state (in the current heap). */
/* @orig main_rel 0x000DA6A8 */
static void bg_san_frag_free(BgSanFragMesh* mesh, GmaModel* model) {
    GmaSkinHeader* hdr;
    GmaSkinVtx* vtx;
    u32 i;

    if (mesh == NULL) {
        return;
    }
    hdr = avdisp_get_skin_header(model);
    vtx = avdisp_get_skin_vtxs(model);
    for (i = 0; i < hdr->vtx_count; i++) {
        vtx->pos = mesh->saved_pos[i];
        vtx++;
    }
    if (mesh->nodes != NULL) {
        alloc_free(g_main_heap, mesh->nodes, "bg_san.c", 1718);
    }
    if (mesh->links != NULL) {
        alloc_free(g_main_heap, mesh->links, "bg_san.c", 1721);
    }
    if (mesh->saved_pos != NULL) {
        alloc_free(g_main_heap, mesh->saved_pos, "bg_san.c", 1724);
    }
}
