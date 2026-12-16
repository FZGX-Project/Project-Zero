/* background.h - background.c of main.rel: the stage backgrounds (one per venue: model files
 * bg/<name>.tpl.lz / .gma.lz, a table of functions per background in the bg_*.c units), the
 * animation and drawing of the course's scene objects (ColiObject of the COLI_COURSE file), the
 * skeleton-animated objects (motion/), the start boards, animation curves (AnimCurveKey) and the
 * per-venue tables other units read (venue and course names, the course -> venue table).
 * The functions main_rel 0x9A1E8-0x9A7BC that funcdb lists in "burner" are background.c too (they
 * address this file's data through its section base). */
/* Subsystem document: docs/game/courses.md */
#ifndef FZGX_MAIN_BACKGROUND_H
#define FZGX_MAIN_BACKGROUND_H

#define UNIT_main_rel_background

#include "game.h"
#include "dol/avdisp_mat.h"
#include "dol/avload.h"
#include "main/light.h"

typedef struct ColiObject ColiObject;
typedef struct FontOrderNode FontOrderNode;
typedef struct MotModel MotModel;

/* One key of an animation curve. Curves are arrays of keys sorted by time; main_rel 0x9DDA8 (value
 * or slope at a time, through anim_curve_eval / anim_curve_slope) and 0x9DFB8 (value at a time with
 * a cached key index, through anim_curve_eval_cached) evaluate them. Used by the course data (track
 * segments, scene objects, ...). */
typedef struct AnimCurveKey {
    /* 0x00 */ s32 easing; /* from this key to the next: 0 constant, 1 linear, else Hermite */
    /* 0x04 */ f32 time;
    /* 0x08 */ f32 value;
    /* 0x0C */ f32 tangent_in;
    /* 0x10 */ f32 tangent_out;
} AnimCurveKey; /* size = 0x14 */

/* Number of backgrounds (venues): index 0 and 21 are "none". */
#define BG_NUM 22
/* Background ids with code of their own in background.c. */
#define BG_BIG 4 /* Big Blue (bg_big) */

/* How a BgNamePattern matches a model / object name. */
#define BG_MATCH_PREFIX 0
#define BG_MATCH_EXACT 1
#define BG_MATCH_SUFFIX 2
#define BG_MATCH_NONE 3 /* the terminating entry (name NULL) */

/* A name pattern of the model and object lists of a background (lists end with a NULL name). */
typedef struct BgNamePattern {
    /* 0x0 */ s32 match; /* BG_MATCH_* */
    /* 0x4 */ const char* name;
} BgNamePattern; /* size = 0x8 (console) */

/* Called for every model (GmaModelEntry*) or scene object (ColiObject*) matching pattern `index` of a
 * list; returning 0 stops the walk. */
typedef s32 (*BgItemFunc)(s32 index, void* item);

/* The functions of a background (s_bg_funcs, one entry per background id). */
typedef struct BgFuncs {
    /* 0x00 */ void (*load)(void);       /* after its model files are loaded (bg_load) */
    /* 0x04 */ void (*init)(void);       /* bg_init */
    /* 0x08 */ void (*pre_update)(void); /* bg_pre_update */
    /* 0x0C */ void (*update)(void);     /* bg_update (one or two screens) */
    /* 0x10 */ void (*free)(void);       /* bg_free / bg_load of another background */
    /* 0x14 */ void (*draw)(void);       /* bg_draw (one or two screens) */
    /* 0x18 */ void (*unused_18)(void);  /* not called by the game; every background's entry is an empty function */
    /* 0x1C */ BgItemFunc model_func;    /* models of the background matching s_bg_model_names */
    /* 0x20 */ BgItemFunc object_func;   /* scene objects matching s_bg_object_names (bg_init_objects) */
} BgFuncs; /* size = 0x24 (console) */

/* Draw distances of the scene objects with three or four screens (one entry per course id,
 * s_bg_view_dist), kept in BackgroundWork.view_dist. */
typedef struct BgViewDist {
    /* 0x0 */ s32 multi_area_cull; /* 0 (with three or four screens): every background area is drawn */
    /* 0x4 */ s32 multi_far_lod;   /* non-zero (with three or four screens): objects use the s_bg_tmpl_far
                                    * level of detail */
    /* 0x8 */ f32 dist_near; /* distance of the second level of detail of s_bg_tmpl_far */
    /* 0xC */ f32 dist_far;  /* distance of its first level of detail */
} BgViewDist; /* size = 0x10 */

/* Number of clear colours in BackgroundWork.clear_colors (background ids 0..20). */
#define BG_CLEAR_COLOR_NUM 21
/* Number of start-board matrices (BackgroundWork.board_mtx). */
#define BG_BOARD_NUM 30

/* State of the stage background (g_bg_work, 0xF8 bytes). Offsets 0x00..0xA3 are cleared by bg_init. */
typedef struct BackgroundWork {
    /* 0x00 */ s16 bg_id;          /* the loaded background (g_course_venue); -1 none loaded */
    /* 0x02 */ GXColor clear_color; /* clear_colors[bg_id] after bg_init (bg_set_clear_color) */
    /* 0x06 */ u8 anim_on[4];      /* per animation group (ColiObject.extra_flags bits 14..15): advancing */
    /* 0x0A */ u8 pad_0A[2];
    /* 0x0C */ u32 anim_frame[4];  /* per group: frame counter (wraps at 6885000) */
    /* 0x1C */ f32 anim_time[4];   /* the same as floats */
    /* 0x2C */ AvdispMatCallback draw_state[3]; /* model material callbacks set by the backgrounds:
                                                 * bg_objects_draw installs draw_state[n] (objput_set_mat_callback)
                                                 * for objects with flag 0x02000000 << n; NULL = none */
    /* 0x38 */ void (*hook)(void); /* called by bg_call_hook (cleared by bg_free) */
    /* 0x3C */ void* work;         /* work block of the background (s_bg_work_sizes bytes) */
    /* 0x40 */ u32 rand_key;       /* bg_init: random seed stream key */
    /* 0x44 */ u32 wobble_phase;   /* random start, +1 per frame: objects with flag 0x100000 sway */
    /* 0x48 */ u32 player_mask;    /* 0x20 / 0x40 / 0x80: lap 1 / 2 / later of the viewed machine
                                    * (bg_setup_view); objects and motions with any of these flags show
                                    * only on those laps */
    /* 0x4C */ u32 screen_bit;     /* bg_screen_bit() */
    /* 0x50 */ u32 area_mask;      /* background areas the camera sees (ColiObject.area_mask) */
    /* 0x54 */ s32 multi_screen;   /* screen_count > 1, or one screen in race state 0x2A (game_get_race_state,
                                    * bg_setup_view); the LOD selection of the scene objects uses it */
    /* 0x58 */ s32 camera_underwater; /* Big Blue: the camera is below the water level */
    /* 0x5C */ s32 car_index;      /* the machine the camera follows (-1: none) */
    /* 0x60 */ s32 screen_index;   /* the screen being drawn */
    /* 0x64 */ s32 not_live_course_shot; /* not a live-camera course shot (camera_is_live_course_shot() == 0) */
    /* 0x68 */ FontOrderNode* saved_order_nodes; /* the 2D ordering table before bg_setup_view */
    /* 0x6C */ s32 saved_order_node_count;
    /* 0x70 */ s8 board_count;     /* number of start boards */
    /* 0x71 */ u8 pad_71[3];
    /* 0x74 */ s32 board_anim;     /* the boards are still turning (bg_board_draw) */
    /* 0x78 */ Mtx* board_mtx;     /* BG_BOARD_NUM matrices (allocated by bg_load) */
    /* 0x7C */ GmaModel* grid_model;  /* "S_GRID" */
    /* 0x80 */ GmaModel* board_model; /* "S_BOARD" */
    /* 0x84 */ s32 force_four_screens; /* the screen count is taken as 4 */
    /* 0x88 */ u32 screen_count;   /* number of screens (1..4) */
    /* 0x8C */ BgViewDist view_dist;
    /* 0x9C */ f32 time_offset;    /* subtracted from the time of objects with COLI_OBJECT_EXTRA_TIME_OFFSET */
    /* 0xA0 */ u16 race_object_bits; /* ColiObject.extra_flags bits of the objects of this race
                                      * (COLI_OBJECT_EXTRA_ALL_RACES: all; story mode: 0x100 / 0x200 / 0x400
                                      * by g_race_mode.level) */
    /* 0xA2 */ u8 pad_A2[2];
    /* 0xA4 */ GXColor clear_colors[BG_CLEAR_COLOR_NUM];
} BackgroundWork; /* size = 0xF8 */

/* A point whose depth and alpha are read back from the frame buffer (bg_peek_*). */
typedef struct BgPeekPoint {
    /* 0x0 */ s16 x;      /* screen position */
    /* 0x2 */ s16 y;
    /* 0x4 */ u32 z;      /* 0x1000000: behind the camera (not read); 0: to be read; then GXPeekZ */
    /* 0x8 */ u8 alpha;   /* GXPeekARGB alpha */
    /* 0x9 */ u8 pad_9[3];
} BgPeekPoint; /* size = 0xC */

/* A list of points to read back (linked by bg_peek_list_add). */
typedef struct BgPeekList {
    /* 0x0 */ struct BgPeekList* next;
    /* 0x4 */ s32 count;
    /* 0x8 */ BgPeekPoint* points;
} BgPeekList; /* size = 0xC (console) */

/* Number of course ids with a name (g_course_names) and of name languages. */
#define COURSE_NAME_NUM 111
#define COURSE_NAME_LANG_NUM 6

/* --- globals --- */

/* g_bg_work (g_bg_work) */
extern BackgroundWork g_bg_work;
/* g_bg_gma (g_bg_gma): the models of the loaded background (bg/<name>.gma.lz). */
extern Gma* g_bg_gma;
/* g_bg_tpl (g_bg_tpl): its textures (bg/<name>.tpl.lz). */
extern Tpl* g_bg_tpl;
/* The light lists of the race per background id (the GameCalcLight table registered by main_rel
 * 0x30054; car.c reads it too) and of the machines (CarCalcLight). */
#define BG_LIGHT_LIST_NUM 21
extern LightDesc** g_bg_game_light_lists[BG_LIGHT_LIST_NUM];
extern LightDesc** g_bg_car_light_lists[BG_LIGHT_LIST_NUM];
/* Venue names per background id: English and Japanese (Shift-JIS). */
extern const char* g_bg_venue_names[BG_NUM];
extern const char* g_bg_venue_names_jp[BG_NUM];
/* The venue number (0..13) of each background id. */
extern u8 g_bg_venue_group[24];
/* Course names per course id and language (English, German, French, Spanish, Italian, Japanese). */
extern const char* g_course_names[COURSE_NAME_NUM][COURSE_NAME_LANG_NUM];
/* An English-only course name table the game does not use. */
extern const char* g_course_names_unused[COURSE_NAME_NUM];
/* g_course_venue (declared in main/burner.h) is defined in background.c. */
/* Written and never read by the game: the machine the camera followed at the last bg_setup_view
 * (g_bg_view_car, initially -1) and the sizes of the loaded background's texture file and of the
 * vertex data of its models (g_bg_tpl_size / 6EA54, bg_load). */
extern s32 g_bg_view_car;
extern u32 g_bg_tpl_size;
extern u32 g_bg_gma_vtx_size;

/* --- functions --- */

void bg_init(void);
void bg_init_objects(void);
void bg_pre_update(void);
void bg_update(void);
void bg_call_hook(void);
void bg_set_clear_color(const GXColor* color);
void bg_draw(void);
void bg_free(void);
void bg_request_files(s32 course, BOOL permanent);
void bg_release_files(s32 course);
void bg_load(s32 course);
void bg_objects_init_anim(void);
void bg_objects_animate_all(void);
void bg_draw_objects_default(void);
void bg_objects_draw(ColiObject* objs, s32 first, s32 last, MtxPtr mtx);
void bg_setup_view(void);
void bg_restore_order_nodes(void);
GmaModelEntry* bg_find_model(const char* name, s32 match);
void bg_for_each_object(ColiObject* objs, s32 count, const BgNamePattern* patterns, BgItemFunc func);
u32 bg_screen_bit(void);
void bg_motion_load(ColiObject* objs, s32 count);
void bg_motion_free(ColiObject* objs, s32 count);
f32 anim_curve_eval(s32 count, const AnimCurveKey* keys, f32 t);
f32 anim_curve_eval_cached(s32 count, const AnimCurveKey* keys, s32* cursor, f32 t);
f32 anim_curve_slope(s32 count, const AnimCurveKey* keys, f32 t);
void bg_peek_list_init(void);
void bg_peek_read_all(void);
void bg_peek_project(s32 count, const Vec* points, BgPeekPoint* out);
u32 bg_peek_depth_of(f32 dist);
void bg_peek_list_add(BgPeekList* list);
void bg_peek_list_remove(BgPeekList* list);

#endif
