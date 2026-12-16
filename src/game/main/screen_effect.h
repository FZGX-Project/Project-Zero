/* screen_effect.h - screen_effect.c of main.rel. Two parts share the file:
 * - the screen effects ("Screfc", screfc_*): up to eight effects at a time, each copies parts of the
 *   frame (EFB) into up to five image buffers and draws them back over the screen in its own way
 *   (fades, zooms, rotations, blur, noise, ...); screfc_set_mode creates one;
 * - the stage: the course models (stage/st<nn>.tpl.lz / .gma.lz), the collision data
 *   (COLI_COURSE<nn>), the animation of the course meshes and their objects, the fog of every screen
 *   and the course map, plus the preview stage of the selection menus (stage/selst<nn>.*). */
/* Subsystem document: docs/game/courses.md */
#ifndef FZGX_MAIN_SCREEN_EFFECT_H
#define FZGX_MAIN_SCREEN_EFFECT_H

#define UNIT_main_rel_screen_effect

#include "game.h"
#include "dol/avload.h"
#include "main/background.h"

struct ColiObjectTemplate;

/* ------------------------------------------------------------------------------------------------
 * Screen effects
 * --------------------------------------------------------------------------------------------- */

/* Number of screen effects that can run at the same time. */
#define SCREFC_MAX 8
/* Image buffers (copies of the frame) of one effect. */
#define SCREFC_IMAGE_MAX 5
/* Effect kinds: 1 .. SCREFC_KIND_NUM - 1 (0: free slot). */
#define SCREFC_KIND_NUM 38
/* screfc_set_mode: no effect was created. */
#define SCREFC_NONE 0xFF

/* Some effect kinds (ScreenEffect.kind). */
#define SCREFC_KIND_ZOOM_IN 14   /* drawn from its second frame on */
#define SCREFC_KIND_SHAKE 15     /* the zoom of kinds 12-14 with an indirect texture warp */
#define SCREFC_KIND_SAND 29      /* bg_san.c */
#define SCREFC_KIND_CASINO 35    /* bg_cas.c (draws through its draw function) */
#define SCREFC_KIND_CAPTURE 37   /* screfc_capture(TRUE) copies the frame once and ends it */

/* The screen rectangle given to screfc_set_mode (NULL: the whole 640x480 screen). The effect asserts
 * that width and height are larger than 1. */
typedef struct ScreenEffectRect {
    /* 0x0 */ s16 left;
    /* 0x2 */ s16 top;
    /* 0x4 */ s16 width;
    /* 0x6 */ s16 height;
    /* 0x8 */ s16 draw_x; /* added to the x of the drawn quad */
    /* 0xA */ s16 draw_y; /* added to the y */
    /* 0xC */ u32 half_size; /* the images are copied at half the size (box filtered) */
} ScreenEffectRect; /* size = 0x10 */

/* The part of the frame that is copied (left and top rounded down to even, width and height up to
 * multiples of 8; top and height in frame buffer lines). */
typedef struct ScreenEffectArea {
    /* 0x0 */ s16 left;
    /* 0x2 */ s16 top;
    /* 0x4 */ s16 width;
    /* 0x6 */ s16 height;
} ScreenEffectArea; /* size = 0x8 */

/* Called after an effect was drawn (screfc_set_draw_func). */
typedef void (*ScreenEffectDrawFunc)(void);

/* One screen effect. */
typedef struct ScreenEffect {
    /* 0x000 */ GXTexObj tex[SCREFC_IMAGE_MAX];   /* texture objects of the images */
    /* 0x0A0 */ void* image[SCREFC_IMAGE_MAX];    /* image buffers */
    /* 0x0B4 */ u32 image_size[SCREFC_IMAGE_MAX]; /* their sizes (GXGetTexBufferSize) */
    /* 0x0C8 */ s32 image_external[SCREFC_IMAGE_MAX]; /* given by screfc_set_image: not freed */
    /* 0x0DC */ s32 kind;  /* 0: free */
    /* 0x0E0 */ s32 frame; /* frames drawn */
    /* 0x0E4 */ f32 zoom;  /* scale of the zooming kinds (1.0 at the start) */
    /* 0x0E8 */ ScreenEffectRect rect;
    /* 0x0F8 */ ScreenEffectArea area;
    /* 0x100 */ s16 tex_width;  /* size of the images (half the area with rect.half_size) */
    /* 0x102 */ s16 tex_height;
    /* 0x104 */ ScreenEffectDrawFunc draw;
    /* 0x108 */ u8 skip; /* not copied by screfc_capture (screfc_set_skip) */
    /* 0x109 */ u8 pad_109[3];
} ScreenEffect; /* size = 0x10C (console) */

/* Image formats of the effects (s_screfc_formats). */
typedef struct ScreenEffectFormat {
    /* 0x0 */ GXTexFmt tex_fmt;  /* texture format of the image */
    /* 0x4 */ GXTexFmt copy_fmt; /* format of the EFB copy into it */
} ScreenEffectFormat; /* size = 0x8 */

/* What one effect kind uses (s_screfc_kinds). */
typedef struct ScreenEffectKind {
    /* 0x0 */ u8 image_fmt[SCREFC_IMAGE_MAX]; /* s_screfc_formats index of each image */
    /* 0x5 */ u8 image_count;
} ScreenEffectKind; /* size = 0x6 */

/* The grid kind 29 (SCREFC_KIND_SAND) draws its quad as (draw_quad_depth_alpha): 10 x 5 cells, 11 x 6 points. */
#define SCREFC_GRID_COLS 11
#define SCREFC_GRID_ROWS 6
#define SCREFC_GRID_POINTS (SCREFC_GRID_COLS * SCREFC_GRID_ROWS)

/* .bss 0x6D1A8 (0x458 bytes): the noise texture of kind 29 (screfc_set_noise_tex) and the depth grid of
 * draw_quad_depth_alpha. Nothing in main.rel writes tev_color0_rg..image_alpha_cut (they stay 0). */
typedef struct ScreenEffectNoise {
    /* 0x000 */ GXTexObj* tex; /* set by screfc_set_noise_tex */
    /* 0x004 */ u16 tev_color0_rg;   /* kind 30: tev colour 0 red (low byte) and green (high byte) */
    /* 0x006 */ u16 tev_color0_a;    /* kind 30: tev colour 0 alpha */
    /* 0x008 */ u16 kcolor1_r;       /* kind 30: konst colour 1 red */
    /* 0x00A */ u8 image_alpha_cut;   /* kind 33: 255 - tev colour 0 alpha */
    /* 0x00B */ u8 pad_0B;
    /* 0x00C */ s32 peek_ready; /* peek_list / peek_points set up */
    /* 0x010 */ BgPeekList peek_list; /* the grid points whose depth is read back every frame */
    /* 0x01C */ BgPeekPoint peek_points[SCREFC_GRID_POINTS];
    /* 0x334 */ u32 depth[SCREFC_GRID_POINTS]; /* the read back depths, smoothed (bottom row: 0) */
    /* 0x43C */ u8 unused_43C[0x1C];               /* not used */
} ScreenEffectNoise; /* size = 0x458 (console) */

void screfc_free_heap(void);
void screfc_set_image(u8 id, u8 slot, void* image);
GXTexObj* screfc_get_tex_obj(u8 id, u8 slot);
void screfc_set_draw_func(u8 id, ScreenEffectDrawFunc draw);
void screfc_init(void);
void screfc_draw(void);
void screfc_capture(BOOL final);
u8 screfc_set_mode(s32 kind, const ScreenEffectRect* rect, BOOL alloc_images);
void screfc_end_all(void);

/* "screfc_set_skip" (bg_cas.c): while `skip` is non-zero screfc_capture does not copy the frame into the
 * images of effect `id` (nothing happens if the effect is not running). */
void screfc_set_skip(u8 id, u8 skip);

/* "screfc_set_noise_tex" (bg_san.c): `tex` becomes the noise texture of kind 29 (texture map 1), initialised again
 * to repeat with linear filtering. */
void screfc_set_noise_tex(GXTexObj* tex);
/* "screfc_disable" (replay_save): no effect is created or drawn until screfc_enable; finishes two frames first. */
void screfc_disable(void);
/* "screfc_enable" */
void screfc_enable(void);

/* ------------------------------------------------------------------------------------------------
 * Stage
 * --------------------------------------------------------------------------------------------- */

/* The stage state (s_stage). */
typedef struct StageState {
    /* 0x0 */ f32 time;  /* frame as a float (the animations' time) */
    /* 0x4 */ s32 frame; /* frames since the stage was loaded or restarted */
    /* 0x8 */ s16 course; /* the loaded course; -1: none */
    /* 0xA */ u8 pad_A[2];
} StageState; /* size = 0xC */

/* A camera of the course map (s_stage_map_views, one per course). */
typedef struct StageMapView {
    /* 0x00 */ f32 fov; /* field of view in degrees: passed to hud_draw_map_markers (enemy_ctrl.c) */
    /* 0x04 */ Vec eye;
    /* 0x10 */ Vec at;
} StageMapView; /* size = 0x1C */

/* A background fog (s_stage_bg_fogs): the fog inside course boxes with flag 0x4000. */
typedef struct StageBgFog {
    /* 0x0 */ s8 bg_id; /* BackgroundWork.bg_id; -1 ends the table */
    /* 0x1 */ u8 type;  /* GXFogType */
    /* 0x2 */ u8 pad_2[2];
    /* 0x4 */ f32 start_z;
    /* 0x8 */ f32 end_z;
    /* 0xC */ u8 r, g, b;
    /* 0xF */ u8 pad_F;
} StageBgFog; /* size = 0x10 */

/* "stage_restart" (game_reset_race): puts the course meshes, the fogs and the background back to their start
 * and restarts the stage time. */
void stage_restart(void);
/* "stage_update" (once per frame): advances the stage time, animates the course meshes and the course fog
 * and blends the fog of every screen towards the fog of the course or of the background. */
void stage_update(void);
/* "stage_draw_mesh_objects": the objects of the course meshes (with matrix B as the view). */
void stage_draw_mesh_objects(void);
/* "stage_free": frees the background, the stage models, the collision data and the live camera tables. */
void stage_free(void);
/* "stage_draw_map": the course map sprite and the machines on it (`multi`: in the free quarter of three
 * screens). */
void stage_draw_map(BOOL multi);
/* "stage_draw_map_screens": stage_draw_map when the map is shown (keeps the GX state and matrix B). */
void stage_draw_map_screens(void);
/* "stage_object_select_lod": the model of the level of detail of an object template drawn with matrix A
 * (`lowest`: the last LOD with a model from the chosen one on, for several screens); NULL if none. */
struct GmaModel* stage_object_select_lod(struct ColiObjectTemplate* tmpl, u32* out_lod_flags, s32 lowest, f32 scale);
/* "stage_object_select_lod_fade": stage_object_select_lod with the fading of template flags 0x1 / 0x40 / 0x80
 * (*out_alpha; NULL when it is 0). */
struct GmaModel* stage_object_select_lod_fade(struct ColiObjectTemplate* tmpl, u32* out_lod_flags, f32* out_alpha, s32 lowest,
                            f32 scale);
/* stage_object_select_lod(tmpl, NULL, FALSE, 1.0f) */
struct GmaModel* stage_object_select_lod_simple(struct ColiObjectTemplate* tmpl);
/* "stage_animate_meshes": the animation of the course meshes at the stage time (transform, previous one). */
void stage_animate_meshes(void);
/* "stage_update_mesh_points": ColiMeshInst.point of every course mesh. */
void stage_update_mesh_points(void);
/* "stage_load": loads course `course` (models stage/st<nn>.*, collision data, live camera tables) unless it is
 * the loaded one, then its background, links the models and restarts the stage (stage_restart). */
void stage_load(s32 course);
/* "stage_get_course": the loaded course (-1: none). */
s16 stage_get_course(void);
/* "stage_models_external": non-zero if the stage models are not loaded / freed by the stage (never set in
 * main.rel). */
u8 stage_models_external(void);
/* "stage_request_files": queues the files of course `course` for loading (stage models, collision data,
 * live camera tables, enemy_line/line<nn>.bin); with `permanent` they are kept. */
void stage_request_files(s32 course, BOOL permanent);
/* "stage_request_sel_files": queues the preview stages (stage/selst<nn>.*) of the courses of the cup chosen on
 * the course menu. */
void stage_request_sel_files(BOOL permanent);
/* "stage_load_sel": loads the preview stage of `course` (unless loaded) and measures it (centre, radius). */
void stage_load_sel(s32 course);
/* "stage_free_sel": frees the preview stage. */
void stage_free_sel(void);
/* "stage_draw_sel": draws the preview stage into the screen rectangle `left`, `top`, `width`, `height`
 * (640x480 units), turning with the frame counter (`rotate_with_frame`) or fading in, `scale` times its
 * size; `light`: with the menu light. */
void stage_draw_sel(BOOL light, BOOL rotate_with_frame, u32 left, u32 top, u32 width, u32 height, f32 scale);

/* "stage_object_select_lod_tmpl" (background.c): the LOD choice of stage_object_select_lod_fade for one screen made
 * with the LOD distances, flags and fading of `lod_tmpl` (if not NULL) for template `tmpl`; returns the last drawn LOD
 * model of `tmpl` (with `lod_tmpl`) or its first one, NULL if none or faded out. */
struct GmaModel* stage_object_select_lod_tmpl(struct ColiObjectTemplate* tmpl, u32* out_lod_flags, f32* out_alpha,
                            struct ColiObjectTemplate* lod_tmpl, f32 scale);
/* "stage_get_gma": the stage models (stage/st<nn>.gma.lz or the preview stage). */
Gma* stage_get_gma(void);
/* "stage_release_files" (sel.c): makes the stage models and collision data of course `course` temporary again
 * (load_make_temporary), so that they may be freed to make room. */
void stage_release_files(s32 course);

#endif
