/* bg_cas.h - funcdb unit "bg_cas" of main.rel. The unit spans four original source files (see the
 * comment at the top of bg_cas.c):
 * - bg_cas.c: background 13 (Casino Palace, models bg/bg_cas) and its dice; its first part
 *   (main_rel 0xFA6C0-0xFB797) is attributed to this unit by tools/decomp/unit_overrides.csv,
 * - the animated texture layers of background materials (named "tex_anim" here, no file name string),
 * - the emblems of custom machines, projected onto the machine models ("emblem", no file name string),
 * - background 14 (models bg/bg_met, Outer Space; no file name string, named "bg_met" here),
 * - the functions of backgrounds 1, 17 and 18 (named "bg_mut" here, after background 1, Mute City). */
/* Subsystem document: docs/game/courses.md */
#ifndef FZGX_MAIN_BG_CAS_H
#define FZGX_MAIN_BG_CAS_H

#define UNIT_main_rel_bg_cas

#include "game.h"

typedef struct AvdispMatCallbackArgs AvdispMatCallbackArgs;
typedef struct ColiObject ColiObject;
typedef struct GmaModel GmaModel;
typedef struct CustomEmblem CustomEmblem;
typedef struct CustomMachine CustomMachine;
typedef struct CustomMachinePart CustomMachinePart;
typedef struct SelCustomView SelCustomView;
typedef struct SelMachineDisp SelMachineDisp;
typedef struct SelMachineModel SelMachineModel;

/* ------------------------------------------------------------------------------------------------
 * bg_cas.c (background 13: Casino Palace)
 * --------------------------------------------------------------------------------------------- */

/* Dice objects of the course (bg_cas_object_func panics "DICE OVER!" when the 16th is registered). */
#define BG_CAS_DICE_MAX 16
/* Screens with a dice projection (one per player screen; the dice are only drawn with one screen). */
#define BG_CAS_SCREEN_MAX 4

/* The work block of background 13 (BackgroundWork.work, 0x174 bytes on the console; natively larger).
 * The dice are drawn as cubes whose faces show the screen image of a screen effect (created by
 * bg_cas_load, image copied by the effect, drawn by its callback bg_cas_dice_draw), projected onto
 * them with dice_tex_mtx, then covered by the dice model at half opacity. */
typedef struct BgCasWork {
    /* 0x000 */ s32 table_index;  /* index (in ColiCourse.objects) of the object of list entry 0, -1 none
                                   * (phys.c: the model of the COIN objects) */
    /* 0x004 */ u8 dice_count;    /* scene objects of list entry 1 registered in dice[] */
    /* 0x005 */ u8 pad_005[3];
    /* 0x008 */ ColiObject* dice[BG_CAS_DICE_MAX];
    /* 0x048 */ Mtx dice_tex_mtx[BG_CAS_SCREEN_MAX]; /* per screen: light perspective onto the screen's
                                                    * scissor box (bg_cas_dice_init_proj) */
    /* 0x108 */ u32 scissor_left[BG_CAS_SCREEN_MAX];   /* GXGetScissor of each screen */
    /* 0x118 */ u32 scissor_top[BG_CAS_SCREEN_MAX];
    /* 0x128 */ u32 scissor_width[BG_CAS_SCREEN_MAX];
    /* 0x138 */ u32 scissor_height[BG_CAS_SCREEN_MAX];
    /* 0x148 */ u32 image_width[BG_CAS_SCREEN_MAX];    /* scissor_width / image_scale (not read) */
    /* 0x158 */ u32 image_height[BG_CAS_SCREEN_MAX];   /* scissor_height / image_scale (not read) */
    /* 0x168 */ f32 image_scale;                       /* 1.0 */
    /* 0x16C */ u32 effect_id;    /* the screen effect of the dice (u8 id; cleared again by bg_cas_init) */
    /* 0x170 */ GmaModel* model;  /* the dice model registered by bg_cas_model_func */
} BgCasWork;                      /* size = 0x174 (console) */

/* The coins of the course (PHYS_KIND_COIN objects, s_bg_cas_coins; phys_init sizes the COIN group with
 * max_count): while active, every `interval` frames up to `per_spawn` hidden coins appear at a random
 * point of the box pos +- spread / 2, spinning and flying along +z; they fall to y = 0 and vanish after
 * 240 (every fourth coin) or 120 frames. bg_cas_coins_init sets max_count to 0, so no coin ever
 * appears in the game. */
typedef struct BgCasCoins {
    /* 0x00 */ s32 active;    /* 1: spawning (bg_cas_coins_start) */
    /* 0x04 */ s16 timer;     /* frames left of the spawning (-1: no limit) */
    /* 0x06 */ s16 interval;  /* spawn every interval frames */
    /* 0x08 */ s16 per_spawn; /* coins appearing at once */
    /* 0x0A */ s16 max_count; /* coins in the course (phys_init: size of the COIN group) */
    /* 0x0C */ s16 unk_0C;    /* 30, not read */
    /* 0x0E */ u8 pad_0E[2];
    /* 0x10 */ Vec pos;       /* centre of the spawn box */
    /* 0x1C */ Vec spread;    /* size of the spawn box */
} BgCasCoins;                 /* size = 0x28 */

/* Three coin settings in .rodata after the initial spread of bg_cas_coins_init that no code reads
 * (lbl_1_rodata_74D8 + 0xC). */
extern const BgCasCoins g_bg_cas_coin_presets[3];

void bg_cas_load(void);
void bg_cas_init(void);
void bg_cas_pre_update(void);
void bg_cas_update(void);
void bg_cas_free(void);
void bg_cas_draw(void);
void bg_cas_unused_hook(void);
BgCasCoins* bg_cas_get_coins(void);
void bg_cas_coins_init(BgCasCoins* coins);
void bg_cas_coins_start(BgCasCoins* coins);
s32 bg_cas_model_func(s32 index, void* item);
s32 bg_cas_object_func(s32 index, void* item);

/* ------------------------------------------------------------------------------------------------
 * Animated texture layers ("tex_anim")
 *
 * Up to five kinds of animated material (TEX_ANIM_NUM). A mesh whose GmaMesh byte 0x15 equals the
 * kind's mesh id gets, through the material callback tex_anim_mat_callback, up to three extra
 * scrolling texture layers and up to three indirect "warp" layers (scrolling textures that distort
 * the TEV stages below the mesh's own last stage). Background 4 (Big Blue, main_rel 0xDA7E4) sets it
 * up with its textures and enables kinds 0, 1, 2 and 4.
 * --------------------------------------------------------------------------------------------- */

#define TEX_ANIM_NUM 5         /* kinds (TexAnimWork.entries) */
#define TEX_ANIM_LAYER_NUM 3   /* scrolling layers and warp layers per kind */
#define TEX_ANIM_TEXOBJ_MAX 14 /* texture objects tex_anim_init may register */

/* One animated texture layer: its texture matrix is scale(scale) then translate(pos), and pos moves by
 * vel every frame. */
typedef struct TexAnimLayer {
    /* 0x00 */ s32 enabled;
    /* 0x04 */ Vec pos;   /* texture offset */
    /* 0x10 */ Vec vel;   /* added to pos every frame */
    /* 0x1C */ Vec scale;
    /* 0x28 */ Mtx mtx;   /* built by tex_anim_update */
    /* 0x58 */ s32 tex_mtx; /* GXTexMtx loaded with mtx */
    /* 0x5C */ s8 tex_coord; /* relative to the next free texture coordinate of the mesh */
    /* 0x5D */ s8 tex_map;   /* relative to the next free texture map (scrolling layers: -1 - layer) */
    /* 0x5E */ s8 ind_stage; /* warp layers: relative to the next free indirect stage */
    /* 0x5F */ s8 ind_mtx;   /* warp layers: relative to the next free indirect matrix */
} TexAnimLayer;            /* size = 0x60 */

/* One kind of animated material. */
typedef struct TexAnimEntry {
    /* 0x000 */ s32 active;
    /* 0x004 */ u8 mesh_id; /* GmaMesh byte 0x15 of the meshes it applies to ('I', 'J', 'K', 'L', 'd') */
    /* 0x005 */ u8 pad_005[3];
    /* 0x008 */ s32 reset_stage[TEX_ANIM_LAYER_NUM]; /* non-zero: TEV stage (last - layer) first becomes a
                                                    * plain pass-through stage (never set in main.rel) */
    /* 0x014 */ TexAnimLayer scroll[TEX_ANIM_LAYER_NUM]; /* extra texture layers */
    /* 0x134 */ TexAnimLayer warp[TEX_ANIM_LAYER_NUM];   /* indirect warps of the stages */
    /* 0x254 */ u8 texobj_index[TEX_ANIM_LAYER_NUM];     /* TexAnimWork.texobjs index of each layer */
    /* 0x257 */ u8 pad_257;
    /* 0x258 */ f32 ind_scale_s[TEX_ANIM_LAYER_NUM]; /* indirect matrix of each warp: s scale */
    /* 0x264 */ f32 ind_scale_t[TEX_ANIM_LAYER_NUM]; /* t scale */
} TexAnimEntry;                                      /* size = 0x270 */

/* The state of the animated texture layers (lbl_1_bss_84450). */
typedef struct TexAnimWork {
    /* 0x000 */ s32 prolog_hooks_on; /* never written by main.rel; main_prolog calls tex_anim_prolog_first_empty
                                      * and tex_anim_prolog_second_empty when it is non-zero */
    /* 0x004 */ TexAnimEntry entries[TEX_ANIM_NUM];
    /* 0xC34 */ u8 texobj_count;
    /* 0xC35 */ u8 pad_C35[3];
    /* 0xC38 */ GXTexObj* texobjs[TEX_ANIM_TEXOBJ_MAX];
} TexAnimWork; /* size = 0xC70 (console) */

TexAnimWork* tex_anim_get_work(void);
void tex_anim_init(GXTexObj** texobjs, u8 count);
void tex_anim_enable(u8 kind);
void tex_anim_disable(u8 kind);
void tex_anim_init_layers(u8 kind);
void tex_anim_assign_slots(u8 kind);
void tex_anim_init_params(u8 kind);
void tex_anim_update(void);
void tex_anim_mat_callback(AvdispMatCallbackArgs* args);
void tex_anim_prolog_first_empty(void);
void tex_anim_prolog_second_empty(void);

/* ------------------------------------------------------------------------------------------------
 * Emblems of custom machines ("emblem")
 *
 * An emblem (CustomEmblem, archive.h: a 64x64 image placed on one part of a custom machine) is drawn
 * like a projected texture: a projector looks from CustomEmblem.eye at CustomEmblem.at. The part is
 * first rendered from the projector into a 128x128 depth image (emblem_render_depth); when the machine
 * is drawn again with the material function emblem_material_func, the TEV compares the depth of every
 * pixel with that image (through the ramp texture made by emblem_make_depth_ramp) so the emblem only
 * lands on the surface nearest to the projector, and fades it where the surface turns away. The
 * per-machine state is a SelCustomView (sel_static_disp.h) holding one EmblemProj per emblem slot.
 * --------------------------------------------------------------------------------------------- */

#define EMBLEM_PROJ_NUM 4                    /* emblem slots of a SelCustomView */
#define EMBLEM_DEPTH_SIZE 128                /* width and height of the depth image */
#define EMBLEM_DEPTH_IMAGE_SIZE (128 * 128)  /* GX_TF_I8 */
#define EMBLEM_IMAGE_SIZE 64                 /* width and height of an emblem image (GX_TF_RGB5A3) */

/* One emblem slot of a SelCustomView: the projector of the emblem and its depth image. */
typedef struct EmblemProj {
    /* 0x0000 */ GXTexObj depth_texobj;  /* depth_image */
    /* 0x0020 */ GXTexObj emblem_texobj; /* the emblem image (CustomEmblem.image) */
    /* 0x0040 */ Mtx tex_mtx;   /* light frustum * view_mtx: position -> emblem / depth image coordinates */
    /* 0x0070 */ Mtx depth_mtx; /* depth scale * view_mtx: position -> depth ramp texture coordinates */
    /* 0x00A0 */ Mtx view_mtx;  /* the projector (look-at from eye to at, then the emblem's rotation) */
    /* 0x00D0 */ u8 unused_00D0[0x10];
    /* 0x00E0 */ _Alignas(32) u8 depth_image[EMBLEM_DEPTH_IMAGE_SIZE]; /* GXCopyTex destination (GX_TF_Z8
                                                                       * copy read back as GX_TF_I8) */
    /* 0x40E0 */ f32 alpha;       /* opacity of the machine at the last emblem_draw_racer */
    /* 0x40E4 */ f32 half_width;  /* CustomEmblem.half_width when set up */
    /* 0x40E8 */ f32 half_height; /* CustomEmblem.half_height when set up */
    /* 0x40EC */ SelMachineModel* model;
    /* 0x40F0 */ CustomEmblem* emblem; /* NULL: the slot is empty */
    /* 0x40F4 */ CustomMachinePart* part; /* CustomMachine.parts[emblem->part] */
    /* 0x40F8 */ u8 unused_40F8[8];
} EmblemProj; /* size = 0x4100 (console) */

void emblem_views_init(SelCustomView* views, u8 count);
void emblem_views_clear(SelCustomView* views, u8 count);
void emblem_init_textures(void);
void emblem_make_depth_ramp(void);
void emblem_render_depth(SelCustomView* view, EmblemProj* proj);
void emblem_setup_tev(void);
u8 emblem_material_func(void* draw_info);
void emblem_reset_frames(void);
void emblem_draw_view(SelCustomView* view);
void emblem_draw_part_no_offset(SelCustomView* view, EmblemProj* proj);
void emblem_draw_part(SelCustomView* view, EmblemProj* proj);
s32 emblem_view_is_ready(SelCustomView* view);
void emblem_draw_preview(CustomEmblem* emblem, f32 scale);
s32 emblem_view_setup(CustomMachine* custom, SelCustomView* view);
s32 emblem_view_is_ready_race(SelCustomView* view);
void emblem_draw_depth_model(SelCustomView* view, EmblemProj* proj);
void emblem_draw_racer(SelCustomView* view, EmblemProj* proj);
void emblem_draw_model(SelCustomView* view, EmblemProj* proj);
void emblem_hide(void);
void emblem_show(void);
void emblem_draw_edit(SelCustomView* view, EmblemProj* proj);
void emblem_set_edit(u8 part, SelMachineDisp* disps, CustomMachinePart* parts, u8 mode);

/* ------------------------------------------------------------------------------------------------
 * Background 14 (models bg/bg_met: Outer Space)
 * --------------------------------------------------------------------------------------------- */

#define BG_MET_METEOR_NUM 100 /* BgMetWork.meteors */
#define BG_MET_SPARK_NUM 20   /* BgMetMeteor.sparks */
#define BG_MET_DUST_NUM 20    /* BgMetWork.dust */
#define BG_MET_DUST_CELL 6.0f /* side of the cube the dust lives in (repeated 3x3x3 around the camera) */

/* A space dust particle (one screen only): it drifts in a BG_MET_DUST_CELL cube that is drawn 27 times
 * around the camera, stretched along its motion on the screen when the camera moves fast. */
typedef struct BgMetDust {
    /* 0x00 */ Vec pos;       /* in the cube (0..BG_MET_DUST_CELL) */
    /* 0x0C */ Vec prev_pos;
    /* 0x18 */ Vec vel;
    /* 0x24 */ f32 alpha;
    /* 0x28 */ f32 size;      /* base_size, shrunk at random while moving fast */
    /* 0x2C */ f32 base_size;
    /* 0x30 */ s32 life;      /* frames left (0: free) */
} BgMetDust; /* size = 0x34 */

/* A spark trailing a near meteor. */
typedef struct BgMetSpark {
    /* 0x00 */ s32 life; /* frames left */
    /* 0x04 */ Vec pos;
    /* 0x10 */ Vec prev_pos;
    /* 0x1C */ Vec vel;
    /* 0x28 */ s16 rot;  /* about the view axis */
    /* 0x2A */ s16 rot_speed;
    /* 0x2C */ f32 alpha;
    /* 0x30 */ f32 size;
} BgMetSpark; /* size = 0x34 */

/* A meteor. Kind 1 (one per course point, ColiCourse.points) flies from a point towards the point's
 * second vector with the meteor model, a glow and sparks; kind 0 is a far shooting star (a glowing
 * streak) falling around the course. */
typedef struct BgMetMeteor {
    /* 0x000 */ s32 kind;
    /* 0x004 */ s32 life;     /* frames left; fades in while 60 or more, out below */
    /* 0x008 */ Vec pos;
    /* 0x014 */ Vec prev_pos;
    /* 0x020 */ Vec vel;
    /* 0x02C */ s16 rot_x;
    /* 0x02E */ s16 rot_y;
    /* 0x030 */ s16 rot_speed_x;
    /* 0x032 */ s16 rot_speed_y;
    /* 0x034 */ f32 alpha;
    /* 0x038 */ f32 scale;
    /* 0x03C */ BgMetSpark sparks[BG_MET_SPARK_NUM];
} BgMetMeteor; /* size = 0x44C */

/* The work block of background 14 (BackgroundWork.work). */
typedef struct BgMetWork {
    /* 0x00000 */ GXTexObj* dust_tex;   /* texture of effect model 20 (g_efcmdl_gma) */
    /* 0x00004 */ GXTexObj* dust_tex_2; /* the same; not read */
    /* 0x00008 */ f32 cam_speed;        /* distance between the camera of matrix B and of the view
                                         * matrix in g_lc_work (bg_met_dust_update) */
    /* 0x0000C */ f32 dust_level;       /* 0..1, eases to 0 inside the course boxes flagged 0x1000 */
    /* 0x00010 */ s32 dust_on;          /* one screen: the dust is updated and drawn */
    /* 0x00014 */ BgMetDust dust[BG_MET_DUST_NUM];
    /* 0x00424 */ GmaModel* meteor_model; /* model list entry 0 (bg_met_model_func) */
    /* 0x00428 */ GmaModel* glow_model;   /* entry 1: its texture is the glow of the near meteors */
    /* 0x0042C */ GmaModel* streak_model; /* entry 2: its texture is the far meteors */
    /* 0x00430 */ f32 density;            /* 0..1: share of the meteors in use (frame time, course boxes) */
    /* 0x00434 */ BgMetMeteor meteors[BG_MET_METEOR_NUM]; /* 100 * 0x44C bytes (cleared with one memset of
                                                           * 0x1ADB0 bytes by bg_met_meteors_init) */
    /* 0x1B1E4 */ s16 timer; /* frames since bg_met_init (stops at 7800): the clear colour turns from
                              * black to (110, 60, 15) between frames 1200 and 7800 */
    /* 0x1B1E6 */ u8 unused_1B1E6[2];
} BgMetWork; /* size = 0x1B1E8 (console) */

void bg_met_load(void);
void bg_met_init(void);
void bg_met_pre_update(void);
void bg_met_update(void);
void bg_met_free(void);
void bg_met_draw(void);
void bg_met_unused_hook(void);
s32 bg_met_model_func(s32 index, void* item);
s32 bg_met_object_func(s32 index, void* item);

/* ------------------------------------------------------------------------------------------------
 * Background 1 (models bg/bg_mut: Mute City; also backgrounds 17 and 18, bg_com / bg_com_s)
 * --------------------------------------------------------------------------------------------- */

/* The work block of backgrounds 1, 17 and 18 (BackgroundWork.work; phys.c reads it as PhysBgWorkHead). */
typedef struct BgMutWork {
    /* 0x0 */ s32 phys_object; /* index (in ColiCourse.objects) of the object of list entry 0, -1 none
                                * (phys.c: the model of the FLAG0 objects) */
} BgMutWork;

void bg_mut_load(void);
void bg_mut_init(void);
void bg_mut_pre_update(void);
void bg_mut_update(void);
void bg_mut_free(void);
void bg_mut_draw(void);
void bg_mut_unused_hook(void);
s32 bg_mut_model_func(s32 index, void* item);
s32 bg_mut_object_func(s32 index, void* item);

#endif
