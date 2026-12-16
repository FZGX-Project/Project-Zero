/* background.c - the stage backgrounds of main.rel (see main/background.h): loading the background of a
 * venue and running its functions (the bg_*.c units), the animation and drawing of the course's scene
 * objects, the skeleton-animated objects, the start boards, the animation curves and the venue and
 * course name tables. */
/* Subsystem document: docs/game/courses.md */
/* clang-format off */
#include "game.h"
#include "main/background.h"
#include "dol/avdisp.h"
#include "dol/avdisp_mat.h"
#include "dol/avfile.h"
#include "dol/avload.h"
#include "dol/avsystem.h"
#include "dol/gxutil.h"
#include "dol/mathutil.h"
#include "dol/mathutil_ext.h"
#include "dol/osalloc.h"
#include "dol/screen.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/_prolog.h"
#include "main/bg_aur.h"
#include "main/bg_big.h"
#include "main/bg_common.h"
#include "main/bg_cas.h"
#include "main/bg_for.h"
#include "main/bg_lig.h"
#include "main/bg_por.h"
#include "main/bg_san.h"
#include "main/bg_tow.h"
#include "main/bg_win.h"
#include "main/burner.h"
#include "main/car.h"
#include "main/font.h"
#include "main/game_c.h"
#include "main/light.h"
#include "main/live_camera.h"
#include "main/load.h"
#include "main/mdlload.h"
#include "main/motasglist.h"
#include "main/objput.h"
#include "main/ranking.h"
#include "main/screen_effect.h"
#include "main/sel_static_disp.h"
#include "main/sound.h"
#include "main/spline.h"
#include "main/stcoli.h"
#include "main/camera.h"
#include "main/bg_interp.h"
/* clang-format on */

/* Number of entries of the draw distance table s_bg_view_dist (course ids 0..0x24). */
#define BG_VIEW_DIST_NUM 0x25

/* The skeleton-animated object kinds (s_bg_skel_kinds, ColiObjectSkeleton.kind). */
#define BG_SKEL_KIND_NUM 5
#define BG_SKEL_WORM 1      /* throws sand splashes from bone 29 */
#define BG_SKEL_SAND_FISH 3 /* throws sand splashes from bone 5 */

/* Course 0x11 draws two of its object templates with LOD distances of its own (bg_objects_draw). */
#define BG_COURSE_LOD_SWAP 0x11
#define BG_SWAP_TMPL_A 25
#define BG_SWAP_TMPL_B 42

/* The model field of some level-of-detail entries below holds the value 1 in the console data: these
 * templates are only handed to stage_object_select_lod_tmpl (main_rel 0x7A240) as `lod_tmpl`, which
 * takes their distances and tests the model field against NULL (non-NULL: that level of detail shows the
 * object's own model; NULL: it hides the object), never drawing or reading it.
 * port: a marker object instead of the integer 1 (no integer -> pointer cast). */
static GmaModel s_bg_lod_model_marker;
#define BG_LOD_MODEL_UNUSED (&s_bg_lod_model_marker)

/* A kind of skeleton-animated scene object: the objects whose first LOD model name is <name>_SKL or
 * <name>_SKL0 load motion/<name>.skl and motion/<name>_test.mta (bg_motion_load). */
typedef struct BgSkelKind {
    /* 0x0 */ const char* name;
    /* 0x4 */ s32 cull_bone;   /* the bone the visibility test of the model is done at */
    /* 0x8 */ const u8* parts; /* the bone of each matrix of the model (main_rel 0x9D3E8) */
} BgSkelKind;                  /* size = 0xC (console) */

/* ---- functions of this file used before their definition ---- */
static void bg_motion_trigger(ColiObjectSkeleton* skel, BOOL by_car);
static void bg_objects_animate(ColiObject* objs, s32 count, BOOL reset);
static void bg_draw_objects(ColiObject* objs, s32 count);
static void bg_object_billboard(s32 mode);
static void bg_object_pull_closer(const Vec* center, f32 radius);
static void bg_for_each_model(const BgNamePattern* patterns, BgItemFunc func);
static BOOL bg_screen_is_3_or_4(void);
static void bg_free_models(void);
static void bg_draw_skinned(GmaModel* model, MotModel* mot, const u8* parts);
static void bg_board_find_models(s32 course);
static void bg_board_init(void);
static void bg_board_draw(void);
static f32 anim_curve_calc(s32 count, const AnimCurveKey* keys, f32 t, BOOL slope);
static f32 anim_curve_calc_cached(s32 count, const AnimCurveKey* keys, s32* cursor, BOOL end_slope, f32 t);

/* ================================================================================================
 * .data (0x2A0C0-0x2CD1F)
 * ============================================================================================== */

/* The model name lists (s_bg_model_names: models of the background's GMA, handed to its model_func) and
 * the scene object name lists (s_bg_object_names: objects of the course, by the name of their first LOD
 * model, handed to its object_func) of the backgrounds. The functions get the index of the matching
 * pattern. */
/* 0x2A10C */ static const BgNamePattern s_bg_big_model_names[] = {
    {BG_MATCH_EXACT, "OCE_LIGHTMAP_A"}, {BG_MATCH_EXACT, "OCE_WAVE_PAT_B"},       {BG_MATCH_PREFIX, "OCE_NAMI_"},
    {BG_MATCH_PREFIX, "OCN_POOL"},      {BG_MATCH_PREFIX, "BIGBLUE_RENZ_FREA01"}, {BG_MATCH_NONE, NULL},
};
/* 0x2A1AC */ static const BgNamePattern s_bg_big_object_names[] = {
    {BG_MATCH_SUFFIX, "_ltmp"},         {BG_MATCH_SUFFIX, "_ltmp2"},
    {BG_MATCH_PREFIX, "OCE_CASCADE_"},  {BG_MATCH_PREFIX, "OCE_C27_CASCADE"},
    {BG_MATCH_PREFIX, "OCN_POOL"},      {BG_MATCH_PREFIX, "CUBE_GATE_A_LOD"},
    {BG_MATCH_PREFIX, "CUBE_B_A_LOD"},  {BG_MATCH_PREFIX, "CUBE_D_A_LOD"},
    {BG_MATCH_PREFIX, "BIGBLUE_SUN01"}, {BG_MATCH_NONE, NULL},
};
/* 0x2A200 */ static const BgNamePattern s_bg_lig_model_names[] = {
    {BG_MATCH_EXACT, "___"},
    {BG_MATCH_NONE, NULL},
};
/* 0x2A2AC */ static const BgNamePattern s_bg_lig_object_names[] = {
    {BG_MATCH_PREFIX, "PATLAMP_A"},    {BG_MATCH_PREFIX, "PATLAMP_B"},     {BG_MATCH_PREFIX, "PATLAMP_C"},
    {BG_MATCH_PREFIX, "PATLAMP_D"},    {BG_MATCH_PREFIX, "BNS_SKY_KUMO_"}, {BG_MATCH_PREFIX, "LIG_GROUND_A"},
    {BG_MATCH_PREFIX, "C08_RAINROAD"}, {BG_MATCH_PREFIX, "C09_RAINROAD"},  {BG_MATCH_PREFIX, "C23_RAINROAD"},
    {BG_MATCH_PREFIX, "C34_RAINROAD"}, {BG_MATCH_PREFIX, "REPAIRPOINT"},   {BG_MATCH_NONE, NULL},
};
/* 0x2A30C */ static const BgNamePattern s_bg_mut_model_names[] = {
    {BG_MATCH_NONE, NULL},
};
/* 0x2A31C */ static const BgNamePattern s_bg_mut_object_names[] = {
    {BG_MATCH_PREFIX, "FLAG"},
    {BG_MATCH_NONE, NULL},
};
/* 0x2A35C */ static const BgNamePattern s_bg_for_model_names[] = {
    {BG_MATCH_EXACT, "FOR_EFF_HA01"},
    {BG_MATCH_PREFIX, "FOR_RENZ_FREA"},
    {BG_MATCH_PREFIX, "FOR_EFF_GRNLIG"},
    {BG_MATCH_NONE, NULL},
};
/* 0x2A384 */ static const BgNamePattern s_bg_for_object_names[] = {
    {BG_MATCH_PREFIX, "FOR_SUN"},   {BG_MATCH_PREFIX, "PATLAMP_A"}, {BG_MATCH_PREFIX, "PATLAMP_B"},
    {BG_MATCH_PREFIX, "PATLAMP_C"}, {BG_MATCH_PREFIX, "PATLAMP_D"}, {BG_MATCH_NONE, NULL},
};
/* 0x2A3B4 */ static const BgNamePattern s_bg_por_model_names[] = {
    {BG_MATCH_EXACT, "___"},
    {BG_MATCH_NONE, NULL},
};
/* 0x2A3CC */ static const BgNamePattern s_bg_por_object_names[] = {
    {BG_MATCH_PREFIX, "S_SHIP"},
    {BG_MATCH_NONE, NULL},
};
/* 0x2A41C */ static const BgNamePattern s_bg_san_model_names[] = {
    {BG_MATCH_EXACT, "SAN_WAVE_PAT_M"},
    {BG_MATCH_EXACT, "SAN_WAVE_PAT_S"},
    {BG_MATCH_EXACT, "GOROFRAG_vtx"},
    {BG_MATCH_EXACT, "GOROFRAG2_vtx"},
    {BG_MATCH_NONE, NULL},
};
/* 0x2A444 */ static const BgNamePattern s_bg_san_object_names[] = {
    {BG_MATCH_PREFIX, "PATLAMP_A"}, {BG_MATCH_PREFIX, "PATLAMP_B"}, {BG_MATCH_PREFIX, "PATLAMP_C"},
    {BG_MATCH_PREFIX, "PATLAMP_D"}, {BG_MATCH_NONE, NULL},
};
/* 0x2A46C */ static const BgNamePattern s_bg_fir_model_names[] = {
    {BG_MATCH_NONE, NULL},
};
/* 0x2A474 */ static const BgNamePattern s_bg_fir_object_names[] = {
    {BG_MATCH_NONE, NULL},
};
/* 0x2A484 */ static const BgNamePattern s_bg_cas_model_names[] = {
    {BG_MATCH_PREFIX, "DICE"},
    {BG_MATCH_NONE, NULL},
};
/* 0x2A49C */ static const BgNamePattern s_bg_cas_object_names[] = {
    {BG_MATCH_PREFIX, "COIN"},
    {BG_MATCH_PREFIX, "DICE"},
    {BG_MATCH_NONE, NULL},
};
/* 0x2A4E8 */ static const BgNamePattern s_bg_met_model_names[] = {
    {BG_MATCH_EXACT, "MET_COMET02"},
    {BG_MATCH_EXACT, "EFF_ROCKFIRE_A_R2S1"},
    {BG_MATCH_EXACT, "EFF_ROCKFIRE_B_R2S1"},
    {BG_MATCH_NONE, NULL},
};
/* 0x2A518 */ static const BgNamePattern s_bg_met_object_names[] = {
    {BG_MATCH_PREFIX, "MET_BIGSTAR01"},
    {BG_MATCH_NONE, NULL},
};
/* 0x2A528 */ static const BgNamePattern s_bg_ele_model_names[] = {
    {BG_MATCH_NONE, NULL},
};
/* 0x2A580 */ static const BgNamePattern s_bg_ele_object_names[] = {
    {BG_MATCH_PREFIX, "PATLAMP_A"},
    {BG_MATCH_PREFIX, "PATLAMP_B"},
    {BG_MATCH_PREFIX, "PATLAMP_C"},
    {BG_MATCH_PREFIX, "PATLAMP_D"},
    {BG_MATCH_PREFIX, "ELV_TOP"},
    {BG_MATCH_PREFIX, "ELV_COLONY"},
    {BG_MATCH_PREFIX, "ELV_TOWERBASE01_A_LOD"},
    {BG_MATCH_PREFIX, "ELV_CARGO01_A_LOD"},
    {BG_MATCH_PREFIX, "ELV_BOX01_A_LOD"},
    {BG_MATCH_NONE, NULL},
};
/* 0x2A5DC */ static const BgNamePattern s_bg_tow_model_names[] = {
    {BG_MATCH_PREFIX, "WINDOW01"},
    {BG_MATCH_NONE, NULL},
};
/* 0x2A62C */ static const BgNamePattern s_bg_tow_object_names[] = {
    {BG_MATCH_PREFIX, "WINDOW01"},
    {BG_MATCH_PREFIX, "SEARCH01"},
    {BG_MATCH_PREFIX, "SEARCH_ARM01"},
    {BG_MATCH_PREFIX, "SEARCH_ARM02"},
    {BG_MATCH_PREFIX, "SCAMPOINT01"},
    {BG_MATCH_PREFIX, "FLASH01"},
    {BG_MATCH_NONE, NULL},
};
/* 0x2A664 */ static const BgNamePattern s_bg_rai_model_names[] = {
    {BG_MATCH_NONE, NULL},
};
/* 0x2A674 */ static const BgNamePattern s_bg_rai_object_names[] = {
    {BG_MATCH_PREFIX, "CUBE"},
    {BG_MATCH_NONE, NULL},
};
/* 0x2A6C0 */ static const BgNamePattern s_bg_win_model_names[] = {
    {BG_MATCH_PREFIX, "FTV_LOGO"},  {BG_MATCH_EXACT, "FTV_RING"},   {BG_MATCH_EXACT, "FTV_RING_F"},
    {BG_MATCH_PREFIX, "FTV_EARTH"}, {BG_MATCH_EXACT, "FTV_RING_T"}, {BG_MATCH_NONE, NULL},
};
/* 0x2A774 */ static const BgNamePattern s_bg_win_object_names[] = {
    {BG_MATCH_PREFIX, "CARDISP"},      {BG_MATCH_PREFIX, "GALDISP"},         {BG_MATCH_PREFIX, "WINNER01"},
    {BG_MATCH_PREFIX, "WINNER02"},     {BG_MATCH_PREFIX, "WINNER03"},        {BG_MATCH_PREFIX, "WINNER04"},
    {BG_MATCH_PREFIX, "HYOUSYOUSPOT"}, {BG_MATCH_PREFIX, "HYOUSYOU"},        {BG_MATCH_PREFIX, "MUT_GROUND"},
    {BG_MATCH_PREFIX, "MUT_STARS"},    {BG_MATCH_PREFIX, "MUT_CITY_LIGHTS"}, {BG_MATCH_NONE, NULL},
};

/* 0x2A7E0 */ BackgroundWork g_bg_work = {
    .bg_id = 0,
    .clear_color = {0x80, 0x80, 0x80, 0x00},
    .clear_colors = {{0, 0, 0, 0xFF}, {0, 0, 0, 0xFF}, {0, 0, 0, 0xFF}, {0, 0, 0, 0xFF}, {0, 0, 0, 0xFF},
                     {0, 0, 0, 0xFF}, {0, 0, 0, 0xFF}, {0, 0, 0, 0xFF}, {0, 0, 0, 0xFF}, {0, 0, 0, 0xFF},
                     {0, 0, 0, 0xFF}, {0, 0, 0, 0xFF}, {0, 0, 0, 0xFF}, {0, 0, 0, 0xFF}, {0, 0, 0, 0xFF},
                     {0, 0, 0, 0xFF}, {0, 0, 0, 0xFF}, {0, 0, 0, 0xFF}, {0, 0, 0, 0xFF}, {0, 0, 0, 0xFF},
                     {0, 0, 0, 0xFF}},
};

/* 0x2A8D8 */ LightDesc** g_bg_game_light_lists[BG_LIGHT_LIST_NUM] = {
    g_light_game_list_v00, g_light_game_list_v01, g_light_game_list_v02, g_light_game_list_v03, g_light_game_list_v04,
    g_light_game_list_v05, g_light_game_list_v06, g_light_game_list_v07, g_light_game_list_v08, g_light_game_list_v09,
    g_light_game_list_v10, g_light_game_list_v11, g_light_game_list_v12, g_light_game_list_v13, g_light_game_list_v14,
    g_light_game_list_v15, g_light_game_list_v16, g_light_game_list_v17, g_light_game_list_v18, g_light_game_list_v19,
    g_light_game_list_v20,
};

/* 0x2A92C */ LightDesc** g_bg_car_light_lists[BG_LIGHT_LIST_NUM] = {
    g_light_car_list_v00, g_light_car_list_v01, g_light_car_list_v02, g_light_car_list_v03, g_light_car_list_v04,
    g_light_car_list_v05, g_light_car_list_v06, g_light_car_list_v07, g_light_car_list_v08, g_light_car_list_v09,
    g_light_car_list_v10, g_light_car_list_v11, g_light_car_list_v12, g_light_car_list_v13, g_light_car_list_v14,
    g_light_car_list_v15, g_light_car_list_v16, g_light_car_list_v17, g_light_car_list_v18, g_light_car_list_v19,
    g_light_car_list_v20,
};

/* 0x2AA24 */ const char* g_bg_venue_names[BG_NUM] = {
    /*   0 */ "NULL",
    /*   1 */ "MUTE CITY",
    /*   2 */ "PORT TOWN",
    /*   3 */ "PORT TOWN",
    /*   4 */ "BIG BLUE",
    /*   5 */ "BIG BLUE",
    /*   6 */ "LIGHTNING",
    /*   7 */ "LIGHTNING",
    /*   8 */ "SAND OCEAN",
    /*   9 */ "SAND OCEAN",
    /*  10 */ "GREEN PLANT",
    /*  11 */ "FIRE FIELD",
    /*  12 */ "FIRE FIELD",
    /*  13 */ "CASINO PALACE",
    /*  14 */ "OUTER SPACE",
    /*  15 */ "AEROPOLIS",
    /*  16 */ "COSMO TERMINAL",
    /*  17 */ "MUTE CITY",
    /*  18 */ "MUTE CITY",
    /*  19 */ "PHANTOM ROAD",
    /*  20 */ "MUTE CITY",
    /*  21 */ NULL,
};

/* 0x2AB54: the same in Japanese (Shift-JIS). */
const char* g_bg_venue_names_jp[BG_NUM] = {
    /*   0 */ "NULL",
    /*   1 */
    "\x83~\x83\x85\x81[\x83g \x83V\x83"
    "e\x83"
    "B",
    /*   2 */
    "\x83|\x81[\x83g \x83^\x83"
    "E\x83\x93",
    /*   3 */
    "\x83|\x81[\x83g \x83^\x83"
    "E\x83\x93",
    /*   4 */
    "\x83r\x83"
    "b\x83O \x83u\x83\x8B\x81[",
    /*   5 */
    "\x83r\x83"
    "b\x83O \x83u\x83\x8B\x81[",
    /*   6 */
    "\x83\x89\x83"
    "C\x83g\x83j\x83\x93\x83O",
    /*   7 */
    "\x83\x89\x83"
    "C\x83g\x83j\x83\x93\x83O",
    /*   8 */ "\x83T\x83\x93\x83h \x83I\x81[\x83V\x83\x83\x83\x93",
    /*   9 */ "\x83T\x83\x93\x83h \x83I\x81[\x83V\x83\x83\x83\x93",
    /*  10 */ "\x83O\x83\x8A\x81[\x83\x93 \x83v\x83\x89\x83\x93\x83g",
    /*  11 */
    "\x83t\x83@\x83"
    "C\x83"
    "A \x83t\x83"
    "B\x81[\x83\x8B\x83h",
    /*  12 */
    "\x83t\x83@\x83"
    "C\x83"
    "A \x83t\x83"
    "B\x81[\x83\x8B\x83h",
    /*  13 */ "\x83J\x83W\x83m \x83p\x83\x8C\x83X",
    /*  14 */
    "\x83"
    "A\x83"
    "E\x83^\x81[ \x83X\x83y\x81[\x83X",
    /*  15 */
    "\x83G\x83"
    "A\x83\x8D\x83|\x83\x8A\x83X",
    /*  16 */ "\x83R\x83X\x83\x82 \x83^\x81[\x83~\x83i\x83\x8B",
    /*  17 */
    "\x83~\x83\x85\x81[\x83g \x83V\x83"
    "e\x83"
    "B",
    /*  18 */
    "\x83~\x83\x85\x81[\x83g \x83V\x83"
    "e\x83"
    "B",
    /*  19 */ "\x83t\x83@\x83\x93\x83g\x83\x80 \x83\x8D\x81[\x83h",
    /*  20 */
    "\x83~\x83\x85\x81[\x83g \x83V\x83"
    "e\x83"
    "B",
    /*  21 */ NULL,
};

/* 0x2ABAC: the functions of each background. */
static const BgFuncs s_bg_funcs[BG_NUM] = {
    /* 0 */ {NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL},
    /* 1 */
    {bg_mut_load, bg_mut_init, bg_mut_pre_update, bg_mut_update, bg_mut_free, bg_mut_draw, bg_mut_unused_hook,
     bg_mut_model_func, bg_mut_object_func},
    /* 2 */
    {bg_por_load, bg_por_init, bg_por_pre_update, bg_por_update, bg_por_free, bg_por_draw, bg_por_unused_hook,
     bg_por_model_func, bg_por_object_func},
    /* 3 */
    {bg_por_load, bg_por_init, bg_por_pre_update, bg_por_update, bg_por_free, bg_por_draw, bg_por_unused_hook,
     bg_por_model_func, bg_por_object_func},
    /* 4 */
    {bg_big_load, bg_big_init, bg_big_pre_update, bg_big_update, bg_big_free, bg_big_draw, bg_big_unused_hook,
     bg_big_model_func, bg_big_object_func},
    /* 5 */
    {bg_big_load, bg_big_init, bg_big_pre_update, bg_big_update, bg_big_free, bg_big_draw, bg_big_unused_hook,
     bg_big_model_func, bg_big_object_func},
    /* 6 */
    {bg_lig_load, bg_lig_init, bg_lig_pre_update, bg_lig_update, bg_lig_free, bg_lig_draw, bg_lig_unused_hook,
     bg_lig_model_func, bg_lig_object_func},
    /* 7 */
    {bg_lig_load, bg_lig_init, bg_lig_pre_update, bg_lig_update, bg_lig_free, bg_lig_draw, bg_lig_unused_hook,
     bg_lig_model_func, bg_lig_object_func},
    /* 8 */
    {bg_san_load, bg_san_init, bg_san_pre_update, bg_san_update, bg_san_free, bg_san_draw, bg_san_unused_hook,
     bg_san_model_func, bg_san_object_func},
    /* 9 */
    {bg_san_load, bg_san_init, bg_san_pre_update, bg_san_update, bg_san_free, bg_san_draw, bg_san_unused_hook,
     bg_san_model_func, bg_san_object_func},
    /* 10 */
    {bg_for_load, bg_for_init, bg_for_pre_update, bg_for_update, bg_for_free, bg_for_draw, bg_for_unused_hook,
     bg_for_model_func, bg_for_object_func},
    /* 11, 12: port: spline.c declares the last two without parameters (they return 1 and ignore them) */
    {bg_ember_nop0, bg_ember_init, bg_ember_nop2, bg_ember_update, bg_ember_nop4, bg_ember_draw, bg_ember_nop6,
     (BgItemFunc)bg_ember_query7, (BgItemFunc)bg_ember_query8},
    {bg_ember_nop0, bg_ember_init, bg_ember_nop2, bg_ember_update, bg_ember_nop4, bg_ember_draw, bg_ember_nop6,
     (BgItemFunc)bg_ember_query7, (BgItemFunc)bg_ember_query8},
    /* 13 */
    {bg_cas_load, bg_cas_init, bg_cas_pre_update, bg_cas_update, bg_cas_free, bg_cas_draw, bg_cas_unused_hook,
     bg_cas_model_func, bg_cas_object_func},
    /* 14 */
    {bg_met_load, bg_met_init, bg_met_pre_update, bg_met_update, bg_met_free, bg_met_draw, bg_met_unused_hook,
     bg_met_model_func, bg_met_object_func},
    /* 15 */
    {bg_tow_load, bg_tow_init, bg_tow_pre_update, bg_tow_update, bg_tow_free, bg_tow_draw, bg_tow_unused_hook,
     bg_tow_model_func, bg_tow_object_func},
    /* 16 */
    {bg_aur_load, bg_aur_init, bg_aur_pre_update, bg_aur_update, bg_aur_free, bg_aur_draw, bg_aur_unused_hook,
     bg_aur_model_func, bg_aur_object_func},
    /* 17 */
    {bg_mut_load, bg_mut_init, bg_mut_pre_update, bg_mut_update, bg_mut_free, bg_mut_draw, bg_mut_unused_hook,
     bg_mut_model_func, bg_mut_object_func},
    /* 18 */
    {bg_mut_load, bg_mut_init, bg_mut_pre_update, bg_mut_update, bg_mut_free, bg_mut_draw, bg_mut_unused_hook,
     bg_mut_model_func, bg_mut_object_func},
    /* 19 */
    {bg_rai_load, bg_rai_init, bg_rai_pre_update, bg_rai_update, bg_rai_free, bg_rai_draw, bg_rai_unused_hook,
     bg_rai_model_func, bg_rai_object_func},
    /* 20 */
    {bg_win_load, bg_win_init, bg_win_pre_update, bg_win_update, bg_win_free, bg_win_draw, bg_win_unused_hook,
     bg_win_model_func, bg_win_object_func},
    /* 21 */ {NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL},
};

/* 0x2AF74: the model files of each background (bg/<name>.tpl.lz and bg/<name>.gma.lz). */
static const char* const s_bg_file_names[BG_NUM] = {
    /*   0 */ NULL,
    /*   1 */ "bg_mut",
    /*   2 */ "bg_por",
    /*   3 */ "bg_por_s",
    /*   4 */ "bg_big",
    /*   5 */ "bg_big_s",
    /*   6 */ "bg_lig",
    /*   7 */ "bg_lig",
    /*   8 */ "bg_san",
    /*   9 */ "bg_san_s",
    /*  10 */ "bg_for",
    /*  11 */ "bg_fir",
    /*  12 */ "bg_fir_s",
    /*  13 */ "bg_cas",
    /*  14 */ "bg_met",
    /*  15 */ "bg_tow",
    /*  16 */ "bg_ele",
    /*  17 */ "bg_com",
    /*  18 */ "bg_com_s",
    /*  19 */ "bg_rai",
    /*  20 */ "bg_win_gx",
    /*  21 */ NULL,
};

/* 0x2AFCC: the size of each background's work block (BackgroundWork.work, cleared by bg_load).
 * port: the console sizes (in the comments) are those of the console layouts; natively the work
 * blocks are the native structures of the bg_*.c units. */
static const u32 s_bg_work_sizes[BG_NUM] = {
    /* 0 */ 0,
    /* 1 */ sizeof(BgMutWork),  /* 0x4 */
    /* 2 */ sizeof(BgPorWork),  /* 0x202C0 */
    /* 3 */ sizeof(BgPorWork),  /* 0x202C0 */
    /* 4 */ sizeof(BgBigWork),  /* 0x18B0 */
    /* 5 */ sizeof(BgBigWork),  /* 0x18B0 */
    /* 6 */ sizeof(BgLigWork),  /* 0xFD80 */
    /* 7 */ sizeof(BgLigWork),  /* 0xFD80 */
    /* 8 */ sizeof(BgSanWork),  /* 0x1C60 */
    /* 9 */ sizeof(BgSanWork),  /* 0x1C60 */
    /* 10 */ sizeof(BgForWork), /* 0x226C */
    /* 11 */ sizeof(EmberWork), /* 0x764 */
    /* 12 */ sizeof(EmberWork), /* 0x764 */
    /* 13 */ sizeof(BgCasWork), /* 0x174 */
    /* 14 */ sizeof(BgMetWork), /* 0x1B1E8 */
    /* 15 */ sizeof(BgTowWork), /* 0x1704 */
    /* 16 */ sizeof(BgAurWork), /* 0x2748 */
    /* 17 */ sizeof(BgMutWork), /* 0x4 */
    /* 18 */ sizeof(BgMutWork), /* 0x4 */
    /* 19 */ sizeof(BgRaiWork), /* 0x157CC */
    /* 20 */ sizeof(BgWinWork), /* 0x128 */
    /* 21 */ 0,
};

/* 0x2B024: the model name list of each background (bg_load -> model_func). */
static const BgNamePattern* const s_bg_model_names[BG_NUM] = {
    NULL,
    s_bg_mut_model_names,
    s_bg_por_model_names,
    s_bg_por_model_names,
    s_bg_big_model_names,
    s_bg_big_model_names,
    s_bg_lig_model_names,
    s_bg_lig_model_names,
    s_bg_san_model_names,
    s_bg_san_model_names,
    s_bg_for_model_names,
    s_bg_fir_model_names,
    s_bg_fir_model_names,
    s_bg_cas_model_names,
    s_bg_met_model_names,
    s_bg_tow_model_names,
    s_bg_ele_model_names,
    s_bg_mut_model_names,
    s_bg_mut_model_names,
    s_bg_rai_model_names,
    s_bg_win_model_names,
    NULL,
};

/* 0x2B07C: the scene object name list of each background (bg_init_objects -> object_func). */
static const BgNamePattern* const s_bg_object_names[BG_NUM] = {
    NULL,
    s_bg_mut_object_names,
    s_bg_por_object_names,
    s_bg_por_object_names,
    s_bg_big_object_names,
    s_bg_big_object_names,
    s_bg_lig_object_names,
    s_bg_lig_object_names,
    s_bg_san_object_names,
    s_bg_san_object_names,
    s_bg_for_object_names,
    s_bg_fir_object_names,
    s_bg_fir_object_names,
    s_bg_cas_object_names,
    s_bg_met_object_names,
    s_bg_tow_object_names,
    s_bg_ele_object_names,
    s_bg_mut_object_names,
    s_bg_mut_object_names,
    s_bg_rai_object_names,
    s_bg_win_object_names,
    NULL,
};

/* 0x2B0D4 */ u8 g_course_venue[COURSE_ID_NUM] = {
    8,  1,  1, 1,  1,  15, 2, 2,  6,  6,  10, 10, 6, 2, 4, 11, 13, 11, 11, 14, 14, 15, 16, 6, 16, 8, 8, 4,
    19, 13, 8, 15, 14, 2,  6, 10, 17, 18, 9,  13, 5, 7, 3, 1,  12, 19, 0,  0,  0,  20, 20, 0, 0,  0, 0, 0,
    0,  0,  0, 0,  0,  0,  0, 0,  0,  0,  0,  0,  0, 0, 0, 0,  0,  0,  0,  0,  0,  0,  0,  0, 0,  0, 0, 0,
    0,  0,  0, 0,  0,  0,  0, 0,  0,  0,  0,  0,  0, 0, 0, 0,  0,  0,  0,  0,  0,  0,  0,  0, 0,  0, 0, 0,
};

/* 0x2B144 */ u8 g_bg_venue_group[24] = {
    0, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 7, 7, 8, 9, 10, 11, 12, 12, 13, 1, 0, 0, 0,
};

/* 0x2B2B8 */ const char* g_course_names_unused[COURSE_NAME_NUM] = {
    /*   0 */ "---",
    /*   1 */ "Twist Road",
    /*   2 */ "---",
    /*   3 */ "Serial Gaps",
    /*   4 */ "---",
    /*   5 */ "Multiplex",
    /*   6 */ "---",
    /*   7 */ "Aero Dive",
    /*   8 */ "Loop Cross",
    /*   9 */ "Half Pipe",
    /*  10 */ "Intersection",
    /*  11 */ "Mobius Ring",
    /*  12 */ "---",
    /*  13 */ "Long Pipe",
    /*  14 */ "Drift Highway",
    /*  15 */ "Cylinder Knot",
    /*  16 */ "Split Oval",
    /*  17 */ "Undulation",
    /*  18 */ "---",
    /*  19 */ "---",
    /*  20 */ "---",
    /*  21 */ "Dragon Slope",
    /*  22 */ "---",
    /*  23 */ "---",
    /*  24 */ "Trident",
    /*  25 */ "Lateral Shift",
    /*  26 */ "Surface Slide",
    /*  27 */ "Ordeal",
    /*  28 */ "Slim-line Slits",
    /*  29 */ "Double Branches",
    /*  30 */ "---",
    /*  31 */ "Screw Drive",
    /*  32 */ "Meteor Stream",
    /*  33 */ "Cylinder Wave",
    /*  34 */ "Thunder Road",
    /*  35 */ "Spiral",
    /*  36 */ "Sonic Oval",
    /*  37 */ "Sonic Oval",
    /*  38 */ "---",
    /*  39 */ "---",
    /*  40 */ "---",
    /*  41 */ "---",
    /*  42 */ "---",
    /*  43 */ "---",
    /*  44 */ "---",
    /*  45 */ "---",
    /*  46 */ "---",
    /*  47 */ "---",
    /*  48 */ "---",
    /*  49 */ "---",
    /*  50 */ "---",
    /*  51 */ "---",
    /*  52 */ "---",
    /*  53 */ "---",
    /*  54 */ "---",
    /*  55 */ "---",
    /*  56 */ "---",
    /*  57 */ "---",
    /*  58 */ "---",
    /*  59 */ "---",
    /*  60 */ "---",
    /*  61 */ "---",
    /*  62 */ "---",
    /*  63 */ "---",
    /*  64 */ "---",
    /*  65 */ "---",
    /*  66 */ "---",
    /*  67 */ "---",
    /*  68 */ "---",
    /*  69 */ "---",
    /*  70 */ "---",
    /*  71 */ "---",
    /*  72 */ "---",
    /*  73 */ "---",
    /*  74 */ "---",
    /*  75 */ "---",
    /*  76 */ "---",
    /*  77 */ "---",
    /*  78 */ "---",
    /*  79 */ "---",
    /*  80 */ "---",
    /*  81 */ "---",
    /*  82 */ "---",
    /*  83 */ "---",
    /*  84 */ "---",
    /*  85 */ "---",
    /*  86 */ "---",
    /*  87 */ "---",
    /*  88 */ "---",
    /*  89 */ "---",
    /*  90 */ "---",
    /*  91 */ "---",
    /*  92 */ "---",
    /*  93 */ "---",
    /*  94 */ "---",
    /*  95 */ "---",
    /*  96 */ "---",
    /*  97 */ "---",
    /*  98 */ "---",
    /*  99 */ "---",
    /* 100 */ "---",
    /* 101 */ "---",
    /* 102 */ "---",
    /* 103 */ "---",
    /* 104 */ "---",
    /* 105 */ "---",
    /* 106 */ "---",
    /* 107 */ "---",
    /* 108 */ "---",
    /* 109 */ "---",
    /* 110 */ "---",
};

/* clang-format off */
/* 0x2BD54 */ const char* g_course_names[COURSE_NAME_NUM][COURSE_NAME_LANG_NUM] = {
    /*   0 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*   1 */ {"Twist Road", "GER Twist Road", "FRE Twist Road", "SPA Twist Road", "ITA Twist Road", "\x83" "c\x83" "C\x83X\x83g\x83\x8D\x81[\x83h"},
    /*   2 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*   3 */ {"Serial Gaps", "GER Serial Gaps", "FRE Serial Gaps", "SPA Serial Gaps", "ITA Serial Gaps", "\x83V\x83\x8A\x83" "A\x83\x8B\x83M\x83\x83\x83" "b\x83v"},
    /*   4 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*   5 */ {"Multiplex", "GER Multiplex", "FRE Multiplex", "SPA Multiplex", "ITA Multiplex", "\x83}\x83\x8B\x83`\x83v\x83\x8C\x83" "b\x83N\x83X"},
    /*   6 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*   7 */ {"Aero Dive", "GER Aero Dive", "FRE Aero Dive", "SPA Aero Dive", "ITA Aero Dive", "\x83G\x83" "A\x83\x8D\x83_\x83" "C\x83u"},
    /*   8 */ {"Loop Cross", "GER Loop Cross", "FRE Loop Cross", "SPA Loop Cross", "ITA Loop Cross", "\x83\x8B\x81[\x83v\x83N\x83\x8D\x83X"},
    /*   9 */ {"Half Pipe", "GER Half Pipe", "FRE Half Pipe", "SPA Half Pipe", "ITA Half Pipe", "\x83n\x81[\x83t\x83p\x83" "C\x83v"},
    /*  10 */ {"Intersection", "GER Intersection", "FRE Intersection", "SPA Intersection", "ITA Intersection", "\x83" "C\x83\x93\x83^\x81[\x83Z\x83N\x83V\x83\x87\x83\x93"},
    /*  11 */ {"Mobius Ring", "GER Mobius Ring", "FRE Mobius Ring", "SPA Mobius Ring", "ITA Mobius Ring", "\x83\x81\x83r\x83" "E\x83X\x83\x8A\x83\x93\x83O"},
    /*  12 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  13 */ {"Long Pipe", "GER Long Pipe", "FRE Long Pipe", "SPA Long Pipe", "ITA Long Pipe", "\x83\x8D\x83\x93\x83O\x83p\x83" "C\x83v"},
    /*  14 */ {"Drift Highway", "GER Drift Highway", "FRE Drift Highway", "SPA Drift Highway", "ITA Drift Highway", "\x83h\x83\x8A\x83t\x83g\x83n\x83" "C\x83" "E\x83" "F\x83" "C"},
    /*  15 */ {"Cylinder Knot", "GER Cylinder Knot", "FRE Cylinder Knot", "SPA Cylinder Knot", "ITA Cylinder Knot", "\x83V\x83\x8A\x83\x93\x83_\x81[\x83m\x83" "b\x83g"},
    /*  16 */ {"Split Oval", "GER Split Oval", "FRE Split Oval", "SPA Split Oval", "ITA Split oval", "\x83X\x83v\x83\x8A\x83" "b\x83g\x83I\x81[\x83o\x83\x8B"},
    /*  17 */ {"Undulation", "GER Undulation", "FRE Undulation", "SPA Undulation", "ITA Undulation", "\x83" "A\x83\x93\x83" "f\x83\x85\x83\x8C\x81[\x83V\x83\x87\x83\x93"},
    /*  18 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  19 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  20 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  21 */ {"Dragon Slope", "GER Dragon Slope", "FRE Dragon Slope", "SPA Dragon Slope", "ITA Dragon Slope", "\x83h\x83\x89\x83S\x83\x93\x83X\x83\x8D\x81[\x83v"},
    /*  22 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  23 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  24 */ {"Trident", "GER Trident", "FRE Trident", "SPA Trident", "ITA Trident", "\x83g\x83\x89\x83" "C\x83" "f\x83\x93\x83g"},
    /*  25 */ {"Lateral Shift", "GER Lateral Shift", "FRE Lateral Shift", "SPA Lateral Shift", "ITA Lateral Shift", "\x83\x89\x83" "e\x83\x89\x83\x8B\x83V\x83t\x83g"},
    /*  26 */ {"Surface Slide", "GER Surface Slide", "FRE Surface Slide", "SPA Surface Slide", "ITA Surface Slide", "\x83T\x81[\x83t\x83" "F\x83X\x83X\x83\x89\x83" "C\x83h"},
    /*  27 */ {"Ordeal", "GER Ordeal", "FRE Ordeal", "SPA Ordeal", "ITA Ordeal", "\x83I\x81[\x83" "f\x83" "B\x81[\x83\x8B"},
    /*  28 */ {"Slim-line Slits", "GER Slim-line Slits", "FRE Slim-line Slits", "SPA Slim-line Slits", "ITA Slim-line Slits", "\x83X\x83\x8A\x83\x80\x83\x89\x83" "C\x83\x93\x83X\x83\x8A\x83" "b\x83g"},
    /*  29 */ {"Double Branches", "GER Double Branches", "FRE Double Branches", "SPA Double Branches", "ITA Double Branches", "\x83_\x83u\x83\x8B\x83u\x83\x89\x83\x93\x83`"},
    /*  30 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  31 */ {"Screw Drive", "GER Screw Drive", "FRE Screw Drive", "SPA Screw Drive", "ITA Screw Drive", "\x83X\x83N\x83\x8A\x83\x85\x81[\x83h\x83\x89\x83" "C\x83u"},
    /*  32 */ {"Meteor Stream", "GER Meteor Stream", "FRE Meteor Stream", "SPA Meteor Stream", "ITA Meteor Stream", "\x83\x81\x83" "e\x83I\x83X\x83g\x83\x8A\x81[\x83\x80"},
    /*  33 */ {"Cylinder Wave", "GER Cylinder Wave", "FRE Cylinder Wave", "SPA Cylinder Wave", "ITA Cylinder Wave", "\x83V\x83\x8A\x83\x93\x83_\x81[\x83" "E\x83" "F\x81[\x83u"},
    /*  34 */ {"Thunder Road", "GER Thunder Road", "FRE Thunder Road", "SPA Thunder Road", "ITA Thunder Road", "\x83T\x83\x93\x83_\x81[\x83\x8D\x81[\x83h"},
    /*  35 */ {"Spiral", "GER Spiral", "FRE Spiral", "SPA Spiral", "ITA Spiral", "\x83X\x83p\x83" "C\x83\x89\x83\x8B"},
    /*  36 */ {"Sonic Oval", "GER Sonic Oval", "FRE Sonic Oval", "SPA Sonic Oval", "ITA Sonic Oval", "\x83\\\x83j\x83" "b\x83N\x83I\x81[\x83o\x83\x8B"},
    /*  37 */ {"Sonic Oval", "GER Sonic Oval", "FRE Sonic Oval", "SPA Sonic Oval", "ITA Sonic Oval", "\x83\\\x83j\x83" "b\x83N\x83I\x81[\x83o\x83\x8B"},
    /*  38 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  39 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  40 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  41 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  42 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  43 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  44 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  45 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  46 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  47 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  48 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  49 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  50 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  51 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  52 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  53 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  54 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  55 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  56 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  57 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  58 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  59 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  60 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  61 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  62 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  63 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  64 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  65 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  66 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  67 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  68 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  69 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  70 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  71 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  72 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  73 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  74 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  75 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  76 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  77 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  78 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  79 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  80 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  81 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  82 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  83 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  84 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  85 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  86 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  87 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  88 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  89 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  90 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  91 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  92 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  93 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  94 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  95 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  96 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  97 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  98 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /*  99 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /* 100 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /* 101 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /* 102 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /* 103 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /* 104 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /* 105 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /* 106 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /* 107 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /* 108 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /* 109 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
    /* 110 */ {"---", "---", "---", "---", "---", "\x96\xA2\x92\xE8"},
};
/* clang-format on */

/* 0x2C7BC-0x2C86B: the skeleton-animated object kinds and the bones of their models' matrices. */
static const u8 s_bg_parts_bigfish[4] = {1, 2, 3, 4};
static const u8 s_bg_parts_worm[36] = {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15, 16, 17,
                                       18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35};
static const u8 s_bg_parts_king_cobra[4] = {0, 1, 2, 0};
static const u8 s_bg_parts_sand_fish[8] = {0, 1, 2, 3, 4, 5, 6, 0};
static const u8 s_bg_parts_sand_bird[8] = {0, 1, 2, 3, 4, 5, 6, 7};
/* 0x2C830 */ static const BgSkelKind s_bg_skel_kinds[BG_SKEL_KIND_NUM] = {
    {"BIGFISH01", 3, s_bg_parts_bigfish},     {"WORM", 9, s_bg_parts_worm},
    {"KING_COBRA", 0, s_bg_parts_king_cobra}, {"SAND_FISH", 1, s_bg_parts_sand_fish},
    {"SAND_BIRD", 1, s_bg_parts_sand_bird},
};

/* 0x2C86C: the (empty) name of the level-of-detail entries below. */
static char s_bg_lod_no_name[4] = "";

/* 0x2C870-0x2C8CF: the level-of-detail distances of the object templates with flag 0x100, for one, two
 * and three or four screens (bg_objects_draw). */
static ColiObjectLod s_bg_lod_one = {0, s_bg_lod_no_name, BG_LOD_MODEL_UNUSED, 900.0f};
static ColiObjectTemplate s_bg_tmpl_one = {0x102, 1, &s_bg_lod_one, NULL};
static ColiObjectLod s_bg_lod_two = {0, s_bg_lod_no_name, BG_LOD_MODEL_UNUSED, 400.0f};
static ColiObjectTemplate s_bg_tmpl_two = {0x102, 1, &s_bg_lod_two, NULL};
static ColiObjectLod s_bg_lod_more = {0, s_bg_lod_no_name, BG_LOD_MODEL_UNUSED, 200.0f};
static ColiObjectTemplate s_bg_tmpl_more = {0x102, 1, &s_bg_lod_more, NULL};

/* 0x2C8D0: the two level-of-detail distances of the scene objects with three or four screens (set from
 * BackgroundWork.view_dist by bg_update / bg_draw). */
static ColiObjectLod s_bg_lods_far[2] = {
    {0, s_bg_lod_no_name, BG_LOD_MODEL_UNUSED, 1000.0f},
    {0, s_bg_lod_no_name, NULL, 500.0f},
};
/* 0x2C8F0 */ static ColiObjectTemplate s_bg_tmpl_far = {3, 2, s_bg_lods_far, NULL};

/* 0x2C900: the draw distances of the courses without an entry; 0x2C910: per course id. */
static const BgViewDist s_bg_view_dist_default = {0, 0, 0.0f, 0.0f};
static const BgViewDist s_bg_view_dist[BG_VIEW_DIST_NUM] = {
    /* 0x00 */ {0, 0, 0.0f, 0.0f},
    /* 0x01 */ {1, 1, 200.0f, 300.0f},
    /* 0x02 */ {0, 0, 0.0f, 0.0f},
    /* 0x03 */ {1, 1, 200.0f, 400.0f},
    /* 0x04 */ {0, 0, 0.0f, 0.0f},
    /* 0x05 */ {1, 1, 100.0f, 200.0f},
    /* 0x06 */ {0, 0, 0.0f, 0.0f},
    /* 0x07 */ {0, 1, 1000.0f, 1500.0f},
    /* 0x08 */ {0, 1, 300.0f, 600.0f},
    /* 0x09 */ {1, 1, 500.0f, 1000.0f},
    /* 0x0A */ {1, 1, 200.0f, 400.0f},
    /* 0x0B */ {1, 1, 200.0f, 400.0f},
    /* 0x0C */ {0, 0, 0.0f, 0.0f},
    /* 0x0D */ {1, 1, 500.0f, 700.0f},
    /* 0x0E */ {1, 1, 400.0f, 800.0f},
    /* 0x0F */ {0, 1, 1500.0f, 2500.0f},
    /* 0x10 */ {0, 1, 1000.0f, 1500.0f},
    /* 0x11 */ {0, 1, 1000.0f, 1500.0f},
    /* 0x12 */ {0, 0, 0.0f, 0.0f},
    /* 0x13 */ {0, 0, 0.0f, 0.0f},
    /* 0x14 */ {0, 0, 0.0f, 0.0f},
    /* 0x15 */ {1, 1, 100.0f, 200.0f},
    /* 0x16 */ {0, 0, 0.0f, 0.0f},
    /* 0x17 */ {0, 0, 0.0f, 0.0f},
    /* 0x18 */ {0, 1, 500.0f, 1000.0f},
    /* 0x19 */ {0, 1, 200.0f, 400.0f},
    /* 0x1A */ {0, 1, 500.0f, 1000.0f},
    /* 0x1B */ {1, 1, 1000.0f, 1500.0f},
    /* 0x1C */ {0, 1, 100.0f, 200.0f},
    /* 0x1D */ {1, 1, 100.0f, 300.0f},
    /* 0x1E */ {0, 0, 0.0f, 0.0f},
    /* 0x1F */ {1, 1, 200.0f, 500.0f},
    /* 0x20 */ {1, 1, 500.0f, 1000.0f},
    /* 0x21 */ {0, 1, 2500.0f, 3000.0f},
    /* 0x22 */ {1, 1, 300.0f, 600.0f},
    /* 0x23 */ {1, 1, 200.0f, 300.0f},
    /* 0x24 */ {0, 1, 1000.0f, 2000.0f},
};

/* 0x2CB8C-0x2CC2B: course 0x11 draws the course's object templates 25 and 42 with these level-of-detail
 * distances (bg_objects_draw copies their first model into lods[0]). */
static ColiObjectLod s_bg_swap_lods_a[4] = {
    {0, s_bg_lod_no_name, NULL, 240.0f},
    {0, s_bg_lod_no_name, NULL, 300.0f},
    {0, s_bg_lod_no_name, NULL, 750.0f},
    {0, s_bg_lod_no_name, NULL, 1000.0f},
};
static ColiObjectTemplate s_bg_swap_tmpl_a = {0x41, 4, s_bg_swap_lods_a, NULL};
static ColiObjectLod s_bg_swap_lods_b[4] = {
    {0, s_bg_lod_no_name, NULL, 150.0f},
    {0, s_bg_lod_no_name, NULL, 250.0f},
    {0, s_bg_lod_no_name, NULL, 500.0f},
    {0, s_bg_lod_no_name, NULL, 700.0f},
};
static ColiObjectTemplate s_bg_swap_tmpl_b = {0x41, 4, s_bg_swap_lods_b, NULL};

/* 0x2CC2C: the machine the camera of the last bg_setup_view followed (nothing reads it). */
s32 g_bg_view_car = -1;

/* 0x2CC30: the model archives bg_for_each_model walks (NULL-terminated). */
static Gma** const s_bg_gma_vars[2] = {&g_bg_gma, NULL};

/* 0x2CC78 / 0x2CCA4: the start board models (the second set on course 0x2B). */
/* 0x2CC78 */ static const BgNamePattern s_bg_board_names[] = {
    {BG_MATCH_EXACT, "S_BOARD"},
    {BG_MATCH_EXACT, "S_GRID"},
    {BG_MATCH_NONE, NULL},
};
/* 0x2CCA4 */ static const BgNamePattern s_bg_board_names2[] = {
    {BG_MATCH_EXACT, "S_BOARD2"},
    {BG_MATCH_EXACT, "S_GRID2"},
    {BG_MATCH_NONE, NULL},
};

/* 0x2CCBC: the turn of the start boards (degrees about x) over the first seconds of the race. */
static const AnimCurveKey s_bg_board_curve[5] = {
    {1, 0.0f, 0.0f, 0.0f, 0.0f},       {1, 3.0f, 0.0f, 0.0f, 0.0f},
    {1, 5.0f, -60.0f, -20.0f, -20.0f}, {1, 6.0f, -60.0f, 54.54546f, 54.54546f},
    {1, 6.1f, 0.0f, 0.0f, 0.0f},
};

/* ================================================================================================
 * .bss
 * ============================================================================================== */

/* 0x384B4 */ Gma* g_bg_gma;
/* 0x384B8 */ Tpl* g_bg_tpl;
/* 0x6EA10: per screen, the position the background areas were last taken from (bg_setup_view). */
static Vec s_bg_view_pos[4];
/* 0x6EA40: per screen, the background areas of that position. */
static u32 s_bg_view_area[4];
/* 0x6EA50 / 0x6EA54: sizes of the loaded model files (nothing reads them). */
u32 g_bg_tpl_size;
u32 g_bg_gma_vtx_size;
/* 0x6EA58 / 0x6EA68: the course's templates 25 and 42 while course 0x11 draws with the ones above. */
static ColiObjectTemplate s_bg_saved_tmpl_a;
static ColiObjectTemplate s_bg_saved_tmpl_b;
/* 0x6EA78 / 0x6EA7C: the motion (.mta) and skeleton (.skl) files per skeleton kind (BG_SKEL_KIND_NUM
 * pointers each, allocated by bg_motion_load).
 * port: the motion files are native motion lists (mot_mta_load, main/mta_file.h). */
static MotNameList** s_bg_mta_files;
static void** s_bg_skl_files;
/* 0x6EA80: the lists of points whose depth and alpha are read back after drawing; 0x6EA84: the link to
 * append the next list to (the head, or the `next` of the last list). */
static BgPeekList* s_bg_peek_head;
static BgPeekList** s_bg_peek_tail;

/* ================================================================================================
 * Code
 * ============================================================================================== */

/* The game's random numbers (the original steps g_rand_seed inline). */
static inline s32 bg_rand(void) {
    g_rand_seed = g_rand_seed * 0x676A4B6Bu + 0x33CBu;
    return (s32)((g_rand_seed >> 16) & 0x7FFF);
}

/* The animation group of a scene object (ColiObject.extra_flags bits 14..15). */
static inline s32 bg_anim_group(const ColiObject* obj) { return (obj->extra_flags >> 14) & 3; }

/* fctiw with the rounding mode "toward minus infinity" (the original sets it around this one
 * conversion): floor, saturated to the s32 range, NaN gives 0x80000000. */
static inline s32 bg_floor_s32(f32 x) {
    f32 f;
    if (x != x) {
        return -0x7FFFFFFF - 1;
    }
    f = floorf(x);
    if (f >= 2147483648.0f) {
        return 0x7FFFFFFF;
    }
    if (f < -2147483648.0f) {
        return -0x7FFFFFFF - 1;
    }
    return (s32)f;
}

/* Starts the background for a race: clears g_bg_work but for what bg_load set up, sets up the start
 * boards and runs the background's init (with a random sequence of its own, from rand_key), and picks
 * the draw distances and the object set of the course. */
/* @orig main_rel 0x0009A1E8 */
void bg_init(void) {
    s16 bg_id = g_bg_work.bg_id;
    void* work = g_bg_work.work;
    u32 rand_key = g_bg_work.rand_key;
    Mtx* board_mtx = g_bg_work.board_mtx;
    GmaModel* grid_model = g_bg_work.grid_model;
    GmaModel* board_model = g_bg_work.board_model;
    s8 board_count = g_bg_work.board_count;
    const Vec zero = {0.0f, 0.0f, 0.0f};
    const BgViewDist* view_dist;
    s32 saved_rand;
    s16 course;
    s32 i;

    /* port: the console clears the first 0xA4 bytes (everything before clear_colors) */
    mem_set_fast(&g_bg_work, 0, offsetof(BackgroundWork, clear_colors));
    saved_rand = bg_rand();
    g_rand_seed = rand_key ^ 0xCAE87FB5u;
    g_bg_work.bg_id = bg_id;
    g_bg_work.work = work;
    g_bg_work.rand_key = rand_key;
    g_bg_work.board_mtx = board_mtx;
    g_bg_work.grid_model = grid_model;
    g_bg_work.board_model = board_model;
    g_bg_work.board_count = board_count;
    for (i = 0; i < 4; i++) {
        g_bg_work.anim_on[i] = 0;
        g_bg_work.anim_frame[i] = 0;
        g_bg_work.anim_time[i] = 0.0f;
    }
    g_bg_work.clear_color = g_bg_work.clear_colors[bg_id > 0 ? bg_id : 0];
    for (i = 0; i < 4; i++) {
        s_bg_view_pos[i] = zero;
        s_bg_view_area[i] = 0;
    }
    g_bg_work.wobble_phase = (u32)bg_rand();

    bg_board_init();
    bg_common_init();
    if (g_bg_work.bg_id > 0) {
        s_bg_funcs[g_bg_work.bg_id].init();
    } else {
        bg_objects_init_anim();
    }

    g_bg_work.rand_key = (u32)bg_rand() + (u32)g_frame_counter;
    g_rand_seed = (u32)saved_rand ^ 0xCAE87FB5u;

    course = stage_get_course();
    if (g_bg_work.force_four_screens != 0) {
        g_bg_work.screen_count = 4;
    } else {
        g_bg_work.screen_count = camera_get_view_num();
    }
    view_dist = &s_bg_view_dist_default;
    if ((u32)course < BG_VIEW_DIST_NUM) {
        view_dist = &s_bg_view_dist[course];
    }
    g_bg_work.view_dist = *view_dist;
    g_bg_work.time_offset = 0.0f;
    if (g_game_mode == MD_STORY && g_story_links.bg_time_offset != NULL) {
        g_bg_work.time_offset = *g_story_links.bg_time_offset;
        g_story_links.bg_time_offset = NULL;
    }
    g_bg_work.race_object_bits = COLI_OBJECT_EXTRA_ALL_RACES;
    if (g_game_mode == MD_STORY) {
        switch (g_race_mode.level) {
            case 0:
                g_bg_work.race_object_bits = 0x100;
                break;
            case 1:
                g_bg_work.race_object_bits = 0x200;
                break;
            case 2:
                g_bg_work.race_object_bits = 0x400;
                break;
        }
    }
}

/* Puts the course's scene objects in their start pose and hands the ones matching the background's
 * object name list to its object_func (called by the init of every background). */
/* @orig main_rel 0x0009A508 */
void bg_init_objects(void) {
    s16 bg_id = g_bg_work.bg_id;

    bg_objects_init_anim();
    bg_for_each_object(g_coli_course->objects, g_coli_course->object_count, s_bg_object_names[bg_id],
                       s_bg_funcs[bg_id].object_func);
}

/* Called by game_setup_racers, game_reset_race and winning_setup.
 * When a background is set (bg_id > 0): bg_common_init_objects (an empty function), then the background's own
 * pre-update function. */
/* @orig main_rel 0x0009A578 */
void bg_pre_update(void) {
    if (g_bg_work.bg_id > 0) {
        bg_common_init_objects();
        s_bg_funcs[g_bg_work.bg_id].pre_update();
    }
}

/* port: frame interpolation (bg_interp.h, presentation only): the main-loop pass of the last bg_update and the change
 * of the animation time of group 0 it made. */
static u32 s_bg_interp_update_loop = 0xFFFFFFFFu;
static f32 s_bg_interp_anim_step0;

/* TRUE when bg_update has run in the current main-loop pass. */
BOOL bg_interp_moved_this_frame(void) { return s_bg_interp_update_loop == g_main_loop_count; }

/* The step of animation group 0 made by the bg_update of the current main-loop pass (s_bg_interp_anim_step0), or 0
 * when bg_update has not run in this pass. */
f32 bg_interp_anim_time_step(void) { return bg_interp_moved_this_frame() ? s_bg_interp_anim_step0 : 0.0f; }

/* port: frame interpolation (bg_interp.h, presentation only): g_frame_counter at the main-loop pass of the last call
 * and whether it had moved on by exactly one since the pass before; the game never reads them. */
static u32 s_bg_interp_counter_loop = 0xFFFFFFFFu;
static u32 s_bg_interp_counter;
static BOOL s_bg_interp_counter_advanced;

/* TRUE when this function also ran in the previous main-loop pass and g_frame_counter has moved on by exactly one
 * since then. The first call of a pass decides; later calls in the same pass return the same value. */
BOOL bg_interp_frame_counter_advanced(void) {
    if (s_bg_interp_counter_loop != g_main_loop_count) {
        s_bg_interp_counter_advanced =
            s_bg_interp_counter_loop + 1u == g_main_loop_count && (u32)g_frame_counter == s_bg_interp_counter + 1u;
        s_bg_interp_counter_loop = g_main_loop_count;
        s_bg_interp_counter = (u32)g_frame_counter;
    }
    return s_bg_interp_counter_advanced;
}

/* Once per frame: advances the four animation groups, then runs the background's update (one or two
 * screens) or animates the scene objects. */
/* @orig main_rel 0x0009A5CC */
void bg_update(void) {
    s32 i;

    s_bg_interp_update_loop = g_main_loop_count; /* port: (above) */

    if (g_bg_work.force_four_screens != 0) {
        g_bg_work.screen_count = 4;
    } else {
        g_bg_work.screen_count = camera_get_view_num();
    }
    s_bg_lods_far[0].distance = g_bg_work.view_dist.dist_far;
    s_bg_lods_far[1].distance = g_bg_work.view_dist.dist_near;
    for (i = 0; i < 4; i++) {
        g_bg_work.anim_on[i] = 0;
        if (i == 1) {
            if (game_get_race_state() != 0x27) {
                g_bg_work.anim_on[i] = 1;
            }
        } else {
            g_bg_work.anim_on[i] = 1;
        }
        g_bg_work.anim_frame[i] += g_bg_work.anim_on[i];
        if (g_bg_work.anim_frame[i] >= 6885000) {
            g_bg_work.anim_frame[i] = 0;
        }
        g_bg_work.anim_time[i] = (f32)g_bg_work.anim_frame[i];
    }
    s_bg_interp_anim_step0 = (f32)g_bg_work.anim_on[0]; /* port: (above; the change before a wrap-around) */
    g_bg_work.wobble_phase++;
    if (g_game_mode == MD_TITLE) {
        g_bg_work.anim_on[1] = 0;
        g_bg_work.anim_frame[1] = 6885000;
        g_bg_work.anim_time[1] = 6885000.0f;
    }
    bg_common_pre_update();
    if (g_bg_work.bg_id > 0) {
        bg_screen_bit(); /* the result is not used */
        if (!bg_screen_is_3_or_4()) {
            s_bg_funcs[g_bg_work.bg_id].update();
            return;
        }
    }
    bg_objects_animate_all();
}

/* Calls g_bg_work.hook when one is set (draw of the race, story and winning scenes: game_draw, story_run_tasks and
 * winning_run_tasks). */
/* @orig main_rel 0x0009A770 */
void bg_call_hook(void) {
    if (g_bg_work.hook != NULL) {
        g_bg_work.hook();
    }
}

/* Sets the background's clear colour (g_bg_work.clear_color) to *color. */
/* @orig main_rel 0x0009A7A8 */
void bg_set_clear_color(const GXColor* color) { g_bg_work.clear_color = *color; }

/* Draws the background: the background's draw (one or two screens) or the scene objects. */
/* @orig main_rel 0x0009A7BC */
void bg_draw(void) {
    if (g_bg_work.force_four_screens != 0) {
        g_bg_work.screen_count = 4;
    } else {
        g_bg_work.screen_count = camera_get_view_num();
    }
    s_bg_lods_far[0].distance = g_bg_work.view_dist.dist_far;
    s_bg_lods_far[1].distance = g_bg_work.view_dist.dist_near;
    bg_common_update();
    if (g_bg_work.bg_id > 0) {
        bg_screen_bit(); /* the result is not used */
        if (!bg_screen_is_3_or_4()) {
            s_bg_funcs[g_bg_work.bg_id].draw();
            return;
        }
    }
    bg_draw_objects_default();
}

/* Frees the loaded background: the board matrices, the background's own data, its work block and its
 * model files. */
/* @orig main_rel 0x0009A864 */
void bg_free(void) {
    if (g_bg_work.board_mtx != NULL) {
        alloc_free(g_main_heap, g_bg_work.board_mtx, "background.c", 0x281);
        g_bg_work.board_mtx = NULL;
    }
    bg_common_free();
    if (g_bg_work.bg_id > 0) {
        s_bg_funcs[g_bg_work.bg_id].free();
    }
    if (g_bg_work.work != NULL) {
        alloc_free(g_main_heap, g_bg_work.work, "background.c", 0x28F);
        g_bg_work.work = NULL;
    }
    if (g_bg_tpl != NULL || g_bg_gma != NULL) {
        bg_free_models();
    }
    g_bg_work.bg_id = -1;
    g_bg_work.hook = NULL;
}

/* Queues the model files of the background of `course` for loading into ARAM (permanent or not),
 * unless that background is the loaded one. */
/* @orig main_rel 0x0009A958 */
void bg_request_files(s32 course, BOOL permanent) {
    char tpl_path[32];
    char gma_path[32];
    const char* name;
    u8 bg_id = g_course_venue[course];

    if (g_bg_work.bg_id == bg_id) {
        return;
    }
    name = s_bg_file_names[bg_id];
    if (name == NULL) {
        return;
    }
    sprintf(tpl_path, "%s%s.tpl.lz", "bg/", name);
    sprintf(gma_path, "%s%s.gma.lz", "bg/", name);
    if (permanent) {
        load_request_file(tpl_path, LOAD_REQ_FILE_PERMANENT);
        load_request_file(gma_path, LOAD_REQ_FILE_PERMANENT);
    } else {
        load_request_file(tpl_path, LOAD_REQ_FILE);
        load_request_file(gma_path, LOAD_REQ_FILE);
    }
}

/* Lets the ARAM copies of the model files of the background of `course` be freed again. */
/* @orig main_rel 0x0009AA2C */
void bg_release_files(s32 course) {
    char tpl_path[32];
    char gma_path[32];
    const char* name = s_bg_file_names[g_course_venue[course]];

    if (name == NULL) {
        return;
    }
    sprintf(tpl_path, "%s%s.tpl.lz", "bg/", name);
    sprintf(gma_path, "%s%s.gma.lz", "bg/", name);
    load_make_temporary(tpl_path);
    load_make_temporary(gma_path);
}

/* Loads the background of `course` (if it is not the loaded one): frees the old one, loads the model
 * files, allocates the work block, hands the models to the background's model_func and runs its load,
 * and finds the start board models. */
/* @orig main_rel 0x0009AABC */
void bg_load(s32 course) {
    char tpl_path[32];
    char gma_path[32];
    const char* name;
    s32 bg_id = g_course_venue[course];

    if (g_bg_work.bg_id == bg_id) {
        return;
    }
    bg_free();
    if (bg_id > 0 && (name = s_bg_file_names[bg_id]) != NULL && !stage_models_external()) {
        sprintf(tpl_path, "%s%s.tpl.lz", "bg/", name);
        sprintf(gma_path, "%s%s.gma.lz", "bg/", name);
        g_bg_tpl = mdlload_tpl_lz_stream(tpl_path);
        g_bg_tpl_size = avdisp_get_tpl_size(g_bg_tpl);
        g_bg_gma = mdlload_gma_lz_stream(gma_path, g_bg_tpl);
        g_bg_gma_vtx_size = avdisp_get_gma_vtx_size(g_bg_gma);
        if (g_bg_tpl == NULL || g_bg_gma == NULL) {
            bg_free_models();
            bg_id = 0;
        }
    }
    if (bg_id > 0) {
        if (s_bg_work_sizes[bg_id] != 0) {
            g_bg_work.work = alloc_calloc(g_main_heap, s_bg_work_sizes[bg_id], "background.c", 0x26E);
            bg_for_each_model(s_bg_model_names[bg_id], s_bg_funcs[bg_id].model_func);
        }
        s_bg_funcs[bg_id].load();
    }
    g_bg_work.board_mtx = alloc_malloc(g_main_heap, BG_BOARD_NUM * sizeof(Mtx), "background.c", 0x278);
    bg_board_find_models(course);
    g_bg_work.bg_id = (s16)bg_id;
}

/* Puts the course's scene objects in their start pose. */
/* @orig main_rel 0x0009AD20 */
void bg_objects_init_anim(void) { bg_objects_animate(g_coli_course->objects, g_coli_course->object_count, TRUE); }

/* Animates the course's scene objects (the update of the backgrounds without objects of their own). */
/* @orig main_rel 0x0009AD54 */
void bg_objects_animate_all(void) { bg_objects_animate(g_coli_course->objects, g_coli_course->object_count, FALSE); }

/* Draws the course's scene objects on a black background (the draw of the backgrounds without objects
 * of their own). */
/* @orig main_rel 0x0009AD88 */
void bg_draw_objects_default(void) {
    GXColor black = {0, 0, 0, 0xFF};

    screen_set_clear_color(&black);
    bg_draw_objects(g_coli_course->objects, g_coli_course->object_count);
}

/* Starts the motion of a skeleton-animated object that is due on the current screen: motions for the
 * viewed machine's lap that are idle there and are either triggered by the machine entering their box
 * (`by_car`) or need no trigger. The first one found stops the others and starts. */
/* @orig main_rel 0x0009ADCC */
static void bg_motion_trigger(ColiObjectSkeleton* skel, BOOL by_car) {
    ColiObjectMotion* m = skel->motions;
    ColiObjectMotion* other;
    MotModel* mot;
    char name[3];
    BOOL start;
    s32 screen;
    s32 index;
    s32 i;
    s32 j;

    for (i = 0; i < skel->count; i++, m++) {
        if (!(m->flags & g_bg_work.player_mask)) {
            continue;
        }
        if (by_car && m->box_bit < 0) {
            continue;
        }
        screen = g_bg_work.screen_index;
        if (m->frame[screen] != -1) {
            continue;
        }
        if (!by_car) {
            start = (m->box_bit < 0) ? TRUE : FALSE;
        } else {
            Vec pos;
            car_get_pos(g_bg_work.car_index, &pos);
            start = (coli_course_box_flags(&pos, 0xFFFF0000u) & (1u << (m->box_bit + 16))) ? TRUE : FALSE;
        }
        if (!start) {
            continue;
        }
        for (j = 0, other = skel->motions; j < skel->count; j++, other++) {
            screen = g_bg_work.screen_index;
            if (other->frame[screen] >= 0) {
                if (other->flags & 1) {
                    other->frame[screen] = -2;
                } else {
                    other->frame[screen] = -1;
                }
            }
        }
        m->frame[screen] = 0;
        name[0] = 'M';
        name[1] = (char)('0' + m->motion_no);
        name[2] = '\0';
        mot = skel->model;
        index = mot_name_list_find(mot->motions, name);
        if (index == -1) {
            index = 0;
        }
        mot_model_set_motion(mot, NULL, (u16)index);
        return;
    }
}

/* Animates the scene objects `objs[0..count-1]`.
 * reset: first puts every object back to its start (triggered animations and motions idle).
 * Then, for every object present on the current screen count: unless only one object is handled
 * (count == 1, bg_objects_draw evaluating one object), saves the previous transform and only advances
 * the triggered animations (flag 0x40000) and the skeleton motions; all other objects evaluate their
 * animation curves (visibility, fade, scale, rotation, position) at the time of their animation group.
 * Objects that end up shown keep flag 0x800000. */
/* @orig main_rel 0x0009AF80 */
static void bg_objects_animate(ColiObject* objs, s32 count, BOOL reset) {
    ColiObject* obj;
    ColiObjectAnim* anim;
    ColiObjectSkeleton* skel;
    ColiObjectMotion* m;
    u32 screen_bit;
    u32 model_flag;
    s32 screen;
    s32 car;
    s32 end;
    s32 start;
    s32 f;
    BOOL advanced;
    BOOL found;
    f32 time = 0.0f;
    f32 t;
    f32 len;
    s32 i;
    s32 j;
    s32 k;

    if (objs == NULL) {
        return;
    }
    screen_bit = bg_screen_bit();
    /* Reset: clears flags 0x60000000 of every object; triggered animations (flag 0x40000) and the motions with
     * box_bit >= 0 go back to frame -1 on all four screen slots. */
    if (reset) {
        for (i = 0, obj = objs; i < count; i++, obj++) {
            obj->flags &= ~0x60000000u;
            anim = obj->anim;
            if (anim != NULL && (obj->flags & 0x40000)) {
                anim->frame[3] = -1;
                anim->frame[2] = -1;
                anim->frame[1] = -1;
                anim->frame[0] = -1;
            }
            skel = obj->skeleton;
            if (skel != NULL) {
                for (j = 0, m = skel->motions; j < skel->count; j++, m++) {
                    if (m->box_bit >= 0) {
                        m->frame[3] = -1;
                        m->frame[2] = -1;
                        m->frame[1] = -1;
                        m->frame[0] = -1;
                    }
                }
            }
        }
    }

    for (i = 0, obj = objs; i < count; i++, obj++) {
        /* Unless count is 1, an object with flag 0x20000 copies its transform to prev and moves flag 0x20000000 to
         * 0x40000000; it is skipped when its collision data has flag 0x4000 and its extra_flags miss
         * g_bg_work.race_object_bits. */
        if (count != 1 && (obj->flags & 0x20000)) {
            ColiObjectPrev* prev = obj->prev;
            ColiObjectColi* coli = obj->tmpl->coli;

            prev->pos = obj->pos;
            prev->rot[0] = obj->rot[0];
            prev->rot[1] = obj->rot[1];
            prev->rot[2] = obj->rot[2];
            prev->scale = obj->scale;
            if (obj->flags & COLI_OBJECT_FLAG_TOUCHED) {
                obj->flags &= ~COLI_OBJECT_FLAG_TOUCHED;
                obj->flags |= COLI_OBJECT_FLAG_DAMAGING;
            }
            if (coli != NULL && (coli->flags & 0x4000) && !(obj->extra_flags & g_bg_work.race_object_bits)) {
                continue;
            }
        }
        /* Only objects with this screen's bit (bg_screen_bit) and with a model or collision data go on; model_flag
         * is 0x800000 when LOD 0 has a model. */
        obj->flags &= ~0x800000u;
        if (!(obj->flags & screen_bit)) {
            continue;
        }
        model_flag = (obj->tmpl->lods[0].model != NULL) ? 0x800000u : 0;
        if (model_flag == 0 && obj->tmpl->coli == NULL) {
            continue;
        }
        anim = obj->anim;
        skel = obj->skeleton;

        /* Unless count is 1, triggered animations and skeleton motions only move their frames on here; the object
         * is then done for this call. */
        if (count != 1) {
            advanced = FALSE;
            /* Triggered animation: while its animation group runs (anim_on), each started frame slot (not -1 or
             * -2) moves on by 1; at anim->end it becomes -2 with extra_flags & 1, else -1. */
            if (obj->flags & 0x40000) {
                if (g_bg_work.anim_on[bg_anim_group(obj)]) {
                    end = (s32)anim->end;
                    for (k = 0; k < 4; k++) {
                        f = anim->frame[k];
                        if (f != -1 && f != -2) {
                            anim->frame[k] = f + 1;
                            if (anim->frame[k] >= end) {
                                anim->frame[k] = (obj->extra_flags & COLI_OBJECT_EXTRA_ANIM_HOLD) ? -2 : -1;
                            }
                        }
                    }
                }
                advanced = TRUE;
            }
            /* Skeleton motions, while the group runs: when motion 0 has start and end 0, every slot takes the
             * skeleton model's frame + 1 (if it has a model); else each started slot moves on by 1 and at the end
             * becomes -2 with extra_flags & 1, -1 with box_bit != 0, else start (end and start come from the
             * object's animation when it has one). */
            if (skel != NULL) {
                for (j = 0, m = skel->motions; j < skel->count; j++, m++) {
                    if (!g_bg_work.anim_on[bg_anim_group(obj)]) {
                        continue;
                    }
                    if (skel->motions[0].start == 0 && skel->motions[0].end == 0) {
                        /* the motions follow the skeleton's own frame */
                        if (skel->model != NULL) {
                            f = (s32)skel->model->play.frame + 1;
                            m->frame[3] = f;
                            m->frame[2] = f;
                            m->frame[1] = f;
                            m->frame[0] = f;
                        }
                        continue;
                    }
                    if (anim != NULL) {
                        end = (s32)anim->end;
                        start = (s32)anim->start;
                    } else {
                        end = m->end;
                        start = m->start;
                    }
                    for (k = 0; k < 4; k++) {
                        f = m->frame[k];
                        if (f != -1 && f != -2) {
                            m->frame[k] = f + 1;
                            if (m->frame[k] >= end) {
                                if (obj->extra_flags & COLI_OBJECT_EXTRA_ANIM_HOLD) {
                                    m->frame[k] = -2;
                                } else if (m->box_bit != 0) {
                                    m->frame[k] = -1;
                                } else {
                                    m->frame[k] = start;
                                }
                            }
                        }
                    }
                }
                advanced = TRUE;
            }
            if (advanced) {
                continue;
            }
        }

        /* Evaluation: the object is shown when it has a model. A skeleton object with a model, a valid car_index
         * and screen_index < 4 stays shown only when a motion has a started frame on this screen (searched after
         * bg_motion_trigger(skel, TRUE), then after bg_motion_trigger(skel, FALSE)); its model is posed at the
         * motion's start + that frame modulo (end - start), or + the frame itself when end equals start. */
        obj->flags |= model_flag;
        screen = g_bg_work.screen_index;
        if (skel != NULL && skel->model != NULL && (car = g_bg_work.car_index) >= 0 && car < (s8)car_get_num() &&
            (u32)screen < 4) {
            obj->flags &= ~0x800000u;
            bg_motion_trigger(skel, TRUE);
            found = FALSE;
            for (j = 0, m = skel->motions; j < skel->count; j++, m++) {
                f = m->frame[screen];
                if (f >= 0) {
                    /* port: a motion of length 0 gives divw by zero, harmless on the console (the
                     * quotient is multiplied by 0) */
                    s32 len_i = m->end - m->start;
                    skel->model->play.frame = (f32)m->start + (f32)(len_i != 0 ? f - (f / len_i) * len_i : f);
                    mot_model_update(skel->model);
                    found = TRUE;
                    break;
                }
            }
            if (found) {
                obj->flags |= 0x800000u;
            } else {
                bg_motion_trigger(skel, FALSE);
                found = FALSE;
                for (j = 0, m = skel->motions; j < skel->count; j++, m++) {
                    f = m->frame[screen];
                    if (f >= 0) {
                        s32 len_i = m->end - m->start;
                        skel->model->play.frame = (f32)m->start + (f32)(len_i != 0 ? f - (f / len_i) * len_i : f);
                        mot_model_update(skel->model);
                        found = TRUE;
                        break;
                    }
                }
                if (found) {
                    obj->flags |= 0x800000u;
                }
            }
        }

        /* A triggered animation hides the object when it has lap flags (0xE0) not in player_mask, without a valid
         * car_index or screen, or while its frame on this screen is below 0; frame -1 becomes 0 when
         * trigger_box_mask matches coli_course_box_flags at the machine's position. Its time is that frame; other
         * animations use the time of their animation group. */
        if (anim == NULL) {
            continue;
        }
        if (obj->flags & 0x40000) {
            car = g_bg_work.car_index;
            if ((obj->flags & 0xE0) && !(obj->flags & g_bg_work.player_mask)) {
                obj->flags &= ~0x800000u;
            } else if (car >= 0 && car < (s8)car_get_num() && (u32)screen < 4) {
                if (anim->frame[screen] == -1) {
                    Vec pos;
                    car_get_pos(car, &pos);
                    if (anim->trigger_box_mask & coli_course_box_flags(&pos, 0xFFFF0000u)) {
                        anim->frame[screen] = 0;
                    }
                }
                if (anim->frame[screen] < 0) {
                    obj->flags &= ~0x800000u;
                } else {
                    time = (f32)anim->frame[screen];
                }
            } else {
                obj->flags &= ~0x800000u;
            }
            if (!(obj->flags & 0x800000)) {
                continue;
            }
        } else {
            time = g_bg_work.anim_time[bg_anim_group(obj)];
        }

        /* t: the time relative to anim->start, limited from above to the length (end - start) with
         * COLI_OBJECT_EXTRA_ANIM_HOLD, else wrapped into 0 .. length; then (t + start) / 60. With
         * COLI_OBJECT_EXTRA_TIME_OFFSET, minus g_bg_work.time_offset (in story mode a pending
         * *g_story_links.bg_time_offset is first subtracted from it). */
        t = time - anim->start;
        len = anim->end - anim->start;
        if (obj->extra_flags & COLI_OBJECT_EXTRA_ANIM_HOLD) {
            if (!(t <= len)) {
                t = len;
            }
        } else {
            t = t - len * (f32)bg_floor_s32(t / len);
        }
        t = (t + anim->start) / 60.0f;
        if (obj->extra_flags & COLI_OBJECT_EXTRA_TIME_OFFSET) {
            if (g_game_mode == MD_STORY && g_story_links.bg_time_offset != NULL) {
                g_bg_work.time_offset = g_bg_work.time_offset - *g_story_links.bg_time_offset;
                g_story_links.bg_time_offset = NULL;
            }
            t -= g_bg_work.time_offset;
        }

        /* The curves at t: visibility below 0.5 or fade 1 or more hides the object; then scale, rotation (the
         * curve value times 65536 / 360: degrees to s16 angle units) and position. */
        if (anim->curves[COLI_OBJECT_ANIM_VISIBLE].keys != NULL) {
            ColiObjectAnimCurve* c = &anim->curves[COLI_OBJECT_ANIM_VISIBLE];
            if (!(anim_curve_eval_cached(c->count, c->keys, &c->cursor[screen], t) >= 0.5)) {
                obj->flags &= ~0x800000u;
                continue;
            }
        }
        if (anim->curves[COLI_OBJECT_ANIM_FADE].keys != NULL) {
            ColiObjectAnimCurve* c = &anim->curves[COLI_OBJECT_ANIM_FADE];
            obj->fade = anim_curve_eval_cached(c->count, c->keys, &c->cursor[screen], t);
            if (obj->fade >= 1.0) {
                obj->flags &= ~0x800000u;
                continue;
            }
        }
        if (anim->curves[COLI_OBJECT_ANIM_SCALE_X].keys != NULL) {
            ColiObjectAnimCurve* c = &anim->curves[COLI_OBJECT_ANIM_SCALE_X];
            obj->scale.x = anim_curve_eval_cached(c->count, c->keys, &c->cursor[screen], t);
        }
        if (anim->curves[COLI_OBJECT_ANIM_SCALE_Y].keys != NULL) {
            ColiObjectAnimCurve* c = &anim->curves[COLI_OBJECT_ANIM_SCALE_Y];
            obj->scale.y = anim_curve_eval_cached(c->count, c->keys, &c->cursor[screen], t);
        }
        if (anim->curves[COLI_OBJECT_ANIM_SCALE_Z].keys != NULL) {
            ColiObjectAnimCurve* c = &anim->curves[COLI_OBJECT_ANIM_SCALE_Z];
            obj->scale.z = anim_curve_eval_cached(c->count, c->keys, &c->cursor[screen], t);
        }
        if (anim->curves[COLI_OBJECT_ANIM_ROT_X].keys != NULL) {
            ColiObjectAnimCurve* c = &anim->curves[COLI_OBJECT_ANIM_ROT_X];
            obj->rot[0] = (s16)(s32)(182.04445f * anim_curve_eval_cached(c->count, c->keys, &c->cursor[screen], t));
        }
        if (anim->curves[COLI_OBJECT_ANIM_ROT_Y].keys != NULL) {
            ColiObjectAnimCurve* c = &anim->curves[COLI_OBJECT_ANIM_ROT_Y];
            obj->rot[1] = (s16)(s32)(182.04445f * anim_curve_eval_cached(c->count, c->keys, &c->cursor[screen], t));
        }
        if (anim->curves[COLI_OBJECT_ANIM_ROT_Z].keys != NULL) {
            ColiObjectAnimCurve* c = &anim->curves[COLI_OBJECT_ANIM_ROT_Z];
            obj->rot[2] = (s16)(s32)(182.04445f * anim_curve_eval_cached(c->count, c->keys, &c->cursor[screen], t));
        }
        if (anim->curves[COLI_OBJECT_ANIM_POS_X].keys != NULL) {
            ColiObjectAnimCurve* c = &anim->curves[COLI_OBJECT_ANIM_POS_X];
            obj->pos.x = anim_curve_eval_cached(c->count, c->keys, &c->cursor[screen], t);
        }
        if (anim->curves[COLI_OBJECT_ANIM_POS_Y].keys != NULL) {
            ColiObjectAnimCurve* c = &anim->curves[COLI_OBJECT_ANIM_POS_Y];
            obj->pos.y = anim_curve_eval_cached(c->count, c->keys, &c->cursor[screen], t);
        }
        if (anim->curves[COLI_OBJECT_ANIM_POS_Z].keys != NULL) {
            ColiObjectAnimCurve* c = &anim->curves[COLI_OBJECT_ANIM_POS_Z];
            obj->pos.z = anim_curve_eval_cached(c->count, c->keys, &c->cursor[screen], t);
        }
    }

    /* Reset: objects with flag 0x20000 also take the evaluated transform as their previous one. */
    if (reset) {
        for (i = 0, obj = objs; i < count; i++, obj++) {
            if (obj->flags & 0x20000) {
                ColiObjectPrev* prev = obj->prev;
                prev->pos = obj->pos;
                prev->rot[0] = obj->rot[0];
                prev->rot[1] = obj->rot[1];
                prev->rot[2] = obj->rot[2];
                prev->scale = obj->scale;
            }
        }
    }
}

/* port: frame interpolation (docs/FRAMERATE.md "Tags (0.2.0)"): the scene objects whose transform changes over time
 * (animation curves, skeleton motions, the sway of flag 0x100000, the start gate panel, the Aeropolis elevators).
 * Static ones are not tagged: they move with the camera alone, which is exact for them. */
static inline BOOL bg_objects_interp_moves(const ColiObject* obj) {
    return obj->anim != NULL || obj->skeleton != NULL || (obj->flags & 0x100000) || bg_common_interp_moves(obj) ||
           bg_aur_interp_moves(obj);
}

/* Draws the scene objects objs[first..last] (with `mtx`: in that frame and at full size, else each in
 * its own transform after matrix B, the view): animates the triggered and skeleton-animated ones,
 * skips the ones not shown, not in the visible background areas or not for the viewed machine's lap,
 * picks the level of detail, culls, and draws the model with its draw options (object flags). The
 * worms and sand fish of the desert courses throw sand splashes where they cross the course. */
/* @orig main_rel 0x0009BBE4 */
void bg_objects_draw(ColiObject* objs, s32 first, s32 last, MtxPtr mtx) {
    ColiObject* obj;
    ColiObjectTemplate* tmpl;
    ColiObjectPrev* prev;
    ColiObjectSkeleton* skel;
    GmaModel* model;
    GmaModel* last_material = NULL;
    BOOL tex_scroll = FALSE;
    BOOL interp_tagged = FALSE; /* port: (bg_objects_interp_moves) */
    BOOL port_interp;           /* port: frame interpolation on (GXPortInterpActive): the tags below only then */
    s16 splash = 0;
    BOOL far_lod = FALSE;
    BOOL swapped;
    BOOL draw_state_set;
    BOOL visible;
    u32 skinned;
    u32 lod_flags;
    f32 alpha;
    f32 scale;
    s32 i;
    s32 k;

    if (g_bg_work.view_dist.multi_far_lod != 0 && bg_screen_is_3_or_4()) {
        far_lod = TRUE;
    }
    swapped = FALSE;
    port_interp = GXPortInterpActive(); /* port: (above) */
    objput_set_dst_alpha(TRUE, 0xFF);
    gxutil_enable_fog(0);
    if (mtx == NULL) {
        GXInvalidateTexAll();
        if (stage_get_course() == BG_COURSE_LOD_SWAP && camera_is_live_course_shot() != 0) {
            ColiObjectTemplate* tmpls = g_coli_course->templates;
            swapped = TRUE;
            s_bg_swap_lods_a[0].model = tmpls[BG_SWAP_TMPL_A].lods[0].model;
            s_bg_swap_lods_b[0].model = tmpls[BG_SWAP_TMPL_B].lods[0].model;
            s_bg_saved_tmpl_a = tmpls[BG_SWAP_TMPL_A];
            s_bg_saved_tmpl_b = tmpls[BG_SWAP_TMPL_B];
            tmpls[BG_SWAP_TMPL_A] = s_bg_swap_tmpl_a;
            g_coli_course->templates[BG_SWAP_TMPL_B] = s_bg_swap_tmpl_b;
        }
    }

    for (i = first, obj = &objs[first]; i <= last; i++, obj++) {
        if ((obj->flags & 0x40000) || obj->skeleton != NULL) {
            bg_objects_animate(obj, 1, FALSE);
        }
        if (!(obj->flags & 0x800000)) {
            continue;
        }
        if (!(obj->area_mask & g_bg_work.area_mask)) {
            continue;
        }
        if ((obj->flags & 0xE0) && !(obj->flags & g_bg_work.player_mask)) {
            continue;
        }
        if (obj->flags & 0x80000000) {
            continue;
        }

        if (mtx != NULL) {
            mathutil_mtxA_from_mtxB_mult_mtx(mtx);
            scale = 1.0f;
        } else {
            f32 max_xy;
            if (obj->flags & 0x100000) {
                /* objects that sway on a small circle */
                f32 s;
                f32 c;
                mathutil_sin_cos((s16)(((u32)i << 12) + (g_bg_work.wobble_phase << 8)), &s, &c);
                mathutil_mtxA_from_mtxB_translate_xyz(s, 0.0f, c);
            } else {
                mathutil_mtxA_from_mtxB();
            }
            if (obj->mtx != NULL) {
                mathutil_mtxA_mult_right(*obj->mtx);
            } else {
                mathutil_mtxA_translate(&obj->pos);
                mathutil_mtxA_rotate_z(obj->rot[2]);
                mathutil_mtxA_rotate_y(obj->rot[1]);
                mathutil_mtxA_rotate_x(obj->rot[0]);
                mathutil_mtxA_scale(&obj->scale);
            }
            max_xy = !(obj->scale.x <= obj->scale.y) ? obj->scale.x : obj->scale.y;
            scale = !(max_xy <= obj->scale.z) ? max_xy : obj->scale.z;
            if (obj->flags & 0x300) {
                bg_object_billboard((obj->flags >> 8) & 3);
            }
            /* port: the tag of a moving object (above): matrix A = view * world as drawn, read after the billboard
             * turn (a billboard facing the camera - mode 1: no rotation in view space - keeps facing it in between
             * instead of turning with the object); with `mtx` the caller tags (phys.c) */
            if (port_interp && bg_objects_interp_moves(obj)) {
                GXPortInterpObjectEx(BG_INTERP_ID_SCENE, obj, mathutil_scratch()->mtxa, NULL, GX_PORT_INTERP_IN_VIEW);
                interp_tagged = TRUE;
            } else if (interp_tagged) {
                GXPortInterpObjectEnd();
                interp_tagged = FALSE;
            }
        }

        tmpl = obj->tmpl;
        if (tmpl->flags & 0x100) {
            ColiObjectTemplate* lod_tmpl;
            if (g_bg_work.screen_count == 1) {
                lod_tmpl = &s_bg_tmpl_one;
            } else if (g_bg_work.screen_count == 2) {
                lod_tmpl = &s_bg_tmpl_two;
            } else {
                lod_tmpl = &s_bg_tmpl_more;
            }
            model = stage_object_select_lod_tmpl(tmpl, &lod_flags, &alpha, lod_tmpl, scale);
        } else if (g_bg_work.screen_count >= 3) {
            if (far_lod && !(obj->flags & 0x200000) && !(tmpl->flags & 0x40)) {
                model = stage_object_select_lod_tmpl(tmpl, &lod_flags, &alpha, &s_bg_tmpl_far, scale);
            } else if (tmpl->flags & 0x41) {
                model = stage_object_select_lod_fade(tmpl, &lod_flags, &alpha, g_bg_work.multi_screen, scale);
            } else {
                model = stage_object_select_lod(tmpl, &lod_flags, g_bg_work.multi_screen, scale);
                alpha = 1.0f;
            }
        } else if (tmpl->flags & 0x41) {
            model = stage_object_select_lod_fade(tmpl, &lod_flags, &alpha, g_bg_work.multi_screen, scale);
        } else {
            model = stage_object_select_lod(tmpl, &lod_flags, g_bg_work.multi_screen, scale);
            alpha = 1.0f;
        }
        if (obj->flags & COLI_OBJECT_FLAG_DAMAGING) {
            model = g_game_extra_gma[2]->models[32].model;
        }
        if (model == NULL) {
            continue;
        }
        alpha = (f32)(alpha * (1.0 - obj->fade));
        if (obj->flags & 0x400) {
            bg_object_pull_closer(&model->center, model->radius * scale);
        }
        prev = obj->prev;

        skinned = model->flags & 0xC;
        if (skinned) {
            skel = obj->skeleton;
            if (skel->model == NULL) {
                continue;
            }
            mathutil_mtxA_push();
            if (skel->kind == BG_SKEL_WORM) {
                if (splash < 4) {
                    Vec pos;
                    Vec prev_pos;
                    Vec normal;
                    f32 hit_t;
                    s32 node;

                    mathutil_mtxA_push();
                    mathutil_mtxA_mult_right(skel->model->bones[29].mtx);
                    pos.x = mathutil_scratch()->mtxa[0][3];
                    pos.y = mathutil_scratch()->mtxa[1][3];
                    pos.z = mathutil_scratch()->mtxa[2][3];
                    mathutil_mtxA_from_mtxB();
                    mathutil_mtxA_rigid_inv_tf_point(&pos, &pos);
                    bg_san_get_tracked_pos(&prev_pos, splash);
                    node = coli_track_find_nearest_node(&pos, &hit_t);
                    if (coli_course_hit(&pos, &prev_pos, &hit_t, &normal, 0x440200, &node, 1, NULL, NULL, NULL)) {
                        bg_san_splash_spawn(&pos, 1.0f);
                    }
                    bg_san_set_tracked_pos(&pos, splash);
                    splash++;
                    mathutil_mtxA_pop();
                }
            } else if (skel->kind == BG_SKEL_SAND_FISH) {
                if (splash < 4) {
                    Vec pos;
                    Vec prev_pos;
                    Vec normal;
                    f32 hit_t;
                    s32 node;

                    mathutil_mtxA_push();
                    mathutil_mtxA_mult_right(skel->model->bones[5].mtx);
                    pos.x = mathutil_scratch()->mtxa[0][3];
                    pos.y = mathutil_scratch()->mtxa[1][3];
                    pos.z = mathutil_scratch()->mtxa[2][3];
                    mathutil_mtxA_from_mtxB();
                    mathutil_mtxA_rigid_inv_tf_point(&pos, &pos);
                    bg_san_get_tracked_pos(&prev_pos, splash);
                    node = coli_track_find_nearest_node(&pos, &hit_t);
                    if (coli_course_hit(&pos, &prev_pos, &hit_t, &normal, 0x440200, &node, 1, NULL, NULL, NULL)) {
                        bg_san_splash_spawn(&pos, 0.4f);
                    }
                    bg_san_set_tracked_pos(&pos, splash);
                    splash++;
                    mathutil_mtxA_pop();
                }
            }
            mathutil_mtxA_mult_right(obj->skeleton->model->bones[s_bg_skel_kinds[obj->skeleton->kind].cull_bone].mtx);
            /* port: only drawn, so culled against the displayed picture (docs/WIDESCREEN.md) */
            visible = view_frustum_test_sphere_scaled_display(&model->center, model->radius, scale);
            mathutil_mtxA_pop();
        } else {
            visible = view_frustum_test_sphere_scaled_display(&model->center, model->radius, scale);
        }
        if (!visible) {
            continue;
        }

        gxutil_load_mtxa();
        draw_state_set = FALSE;
        if (obj->flags & 0x0E000000) {
            for (k = 0; k < 3; k++) {
                if (g_bg_work.draw_state[k] != NULL && ((obj->flags >> (k + 25)) & 1)) {
                    objput_set_mat_callback(g_bg_work.draw_state[k]);
                    draw_state_set = TRUE;
                }
            }
        }
        if (obj->flags & 0x01000000) {
            objput_set_color_add(&g_bg_work.clear_color);
        } else {
            GXColor none = {0, 0, 0, 0};
            objput_set_color_add(&none);
        }
        if (prev != NULL && (obj->flags & 0x1E000)) {
            /* scrolling textures */
            for (k = 0; k < 4; k++) {
                ColiObjectScroll* scroll = prev->scrolls[k];
                if (scroll != NULL) {
                    f32 secs = 0.016666668f * g_bg_work.anim_time[0];
                    objput_set_tex_translate(k, scroll->u * secs, scroll->v * secs);
                    /* port: the scroll's change per game frame for the frame interpolation (the Aeropolis elevators
                     * rewrite their speed every frame) */
                    if (port_interp) {
                        f32 step = 0.016666668f * bg_interp_anim_time_step();
                        f32 dv = scroll->v * step;

                        bg_aur_interp_scroll_v(obj, k, &dv);
                        GXPortInterpTexScroll(bg_interp_custom_tex_mtx(k), scroll->u * step, dv);
                    }
                }
            }
            tex_scroll = TRUE;
        } else if (tex_scroll) {
            tex_scroll = FALSE;
            objput_enable_custom_tex_mtx(0);
            GXPortInterpTexScrollEnd(); /* port: (above) */
        }
        if (obj->flags & 0x800) {
            objput_set_z_mode(TRUE, GX_LEQUAL, FALSE);
        }
        objput_set_model_scale(scale);
        objput_set_alpha(alpha);

        if (obj->flags & 0x400000) {
            /* the depth first, then the colour */
            objput_set_z_mode(TRUE, GX_LEQUAL, FALSE);
            if (!skinned) {
                objput_draw_model(model);
            }
            objput_set_z_mode(TRUE, GX_LEQUAL, TRUE);
            objput_set_model_scale(scale);
            objput_set_alpha(alpha);
            if (g_bg_work.not_live_course_shot) {
                objput_draw_model_sorted_at(model, g_bg_work.camera_underwater);
            } else {
                g_sprite_order.z_offset = 0.0f; /* port: console g_lc_work + 0x38 */
                objput_draw_model_sorted(model);
            }
            last_material = NULL;
        } else if (obj->flags & 0x80010) {
            objput_set_dst_alpha(TRUE, 0x80);
            if (g_bg_work.not_live_course_shot) {
                g_sprite_order.z_offset = -90000.0f;
            }
            if (skinned) {
                bg_draw_skinned(model, obj->skeleton->model, s_bg_skel_kinds[obj->skeleton->kind].parts);
            } else {
                objput_draw_model_sorted(model);
            }
            objput_set_dst_alpha(TRUE, 0xFF);
            last_material = NULL;
        } else {
            if (g_bg_work.not_live_course_shot) {
                g_sprite_order.z_offset = 0.0f;
            }
            if (model->translucent_mesh_count == 0 &&
                (lod_flags & (COLI_OBJECT_LOD_PLAIN_TEX | COLI_OBJECT_LOD_ENV_MAP_TEX)) && alpha == 1.0f) {
                /* opaque model: consecutive draws of the same model share the material set-up */
                if (last_material != model) {
                    avdisp_set_model_material(model);
                }
                if (lod_flags & COLI_OBJECT_LOD_ENV_MAP_TEX) {
                    avdisp_load_env_map_mtx();
                }
                objput_draw_model_geometry(model);
                last_material = model;
            } else if (skinned) {
                bg_draw_skinned(model, obj->skeleton->model, s_bg_skel_kinds[obj->skeleton->kind].parts);
                last_material = NULL;
            } else if (obj->flags & 0x200000) {
                objput_draw_model(model);
                last_material = NULL;
            } else if (obj->tmpl->flags & 0x20) {
                avdisp_draw_model_geometry(model);
                last_material = NULL;
            } else {
                objput_draw_model_sorted(model);
                last_material = NULL;
            }
        }

        if (obj->flags & 0x01000000) {
            GXColor none = {0, 0, 0, 0};
            objput_set_color_add(&none);
        }
        if (obj->flags & 0x800) {
            objput_set_z_mode(TRUE, GX_LEQUAL, TRUE);
        }
        if (draw_state_set) {
            objput_set_mat_callback(NULL);
            GXPortInterpTexScrollEnd(); /* port: the scrolls a material callback set (bg_cas.c tex_anim) end here */
        }
    }

    if (tex_scroll) {
        objput_enable_custom_tex_mtx(0);
        GXPortInterpTexScrollEnd(); /* port: (above) */
    }
    if (interp_tagged) {
        GXPortInterpObjectEnd(); /* port: (above) */
    }
    if (g_bg_work.not_live_course_shot) {
        g_sprite_order.z_offset = 0.0f;
    }
    objput_set_dst_alpha(FALSE, 0);
    if (swapped) {
        g_coli_course->templates[BG_SWAP_TMPL_A] = s_bg_saved_tmpl_a;
        g_coli_course->templates[BG_SWAP_TMPL_B] = s_bg_saved_tmpl_b;
    }
}

/* Sets up the view of the current screen for drawing the scene objects: the machine the camera
 * follows, its lap (BackgroundWork.player_mask), the background areas around the camera
 * (BackgroundWork.area_mask: from the track segment the machine is on and the course's background
 * boxes), and, except on a live course shot, halves the 2D ordering table. bg_restore_order_nodes undoes
 * the last part. */
/* @orig main_rel 0x0009C724 */
void bg_setup_view(void) {
    u8 screens = camera_get_view_num();
    u8 screen = camera_get_current_view();
    s32 car = (s16)camera_get_current_target();
    BOOL underwater;
    u32 player_mask;
    u32 view_area = 0;
    u32 seg_area = 0;
    u32 area = 0;
    Vec pos;

    g_bg_view_car = car;
    /* car 0xFF becomes -1 (g_bg_view_car keeps the value as read). */
    if (car == 0xFF) {
        car = -1;
    }
    /* Underwater (BG_BIG only): course 0xE with cam.y below 100, or course 0x1B with cam.y not at -401 or more;
     * cam = the translation of the rigid inverse of matrix B. */
    underwater = FALSE;
    if (g_bg_work.bg_id == BG_BIG) {
        Vec cam;
        mathutil_mtxA_push();
        mathutil_mtxA_from_mtxB();
        mathutil_mtxA_rigid_inv_tf_tl(&cam);
        mathutil_mtxA_pop();
        if ((stage_get_course() == 0xE && cam.y < 100.0f) || (stage_get_course() == 0x1B && !(cam.y >= -401.0f))) {
            underwater = TRUE;
        }
    }
    /* player_mask: 0x20 when car_get_lap + 1 is 1 or less, 0x40 when it is 2, else 0x80 (also without a valid
     * car index). */
    player_mask = 0x80;
    if (car >= 0 && car < (s8)car_get_num()) {
        s32 lap = car_get_lap(car) + 1;
        if (lap <= 1) {
            player_mask = 0x20;
        } else if (lap == 2) {
            player_mask = 0x40;
        }
    }

    /* area: 0x80000000 with three or more screens unless multi_area_cull is set, on a live table shot, or when car is
     * -1. Else, with g_coli_course set and car >= 0, from a position and the area_mask of a track segment (below). */
    if ((g_bg_work.view_dist.multi_area_cull == 0 && g_bg_work.screen_count >= 3) || camera_is_live_table_shot() != 0 || car == -1) {
        area = 0x80000000u;
    } else if (g_coli_course != NULL && car >= 0) {
        Car* c = car_get(car);
        CarCourse* course = car_get_course(car);
        u32 car_flags;
        u16 alt_node;

        car_get_pos(car, &pos);
        car_flags = car_get_flags(car);
        alt_node = (c != NULL) ? c->respawn_timer : 0;
        /* seg_area: the area_mask of the segment of the machine's track node (its safe node while respawn_timer is
         * not 0 and safe_node >= 0). */
        if (course != NULL && course->nodes[0] >= 0) {
            ColiTrackNode* nodes = g_coli_course->track_nodes;
            s32 node = (alt_node != 0 && course->safe_node >= 0) ? course->safe_node : course->nodes[0];
            if (nodes[node].seg != NULL) {
                seg_area = nodes[node].seg->area_mask;
            }
        }
        /* The position: live course shots store it (camera flag 0x80000000), reuse the stored one (shot kind 3)
         * or add the box flags at pos and seg_area to the stored area of the screen (view_area); fixed camera
         * mode uses (0, 1, -0.1) and the segment of track node 0; off course with respawn_timer 0 the stored
         * position and area are reused; otherwise they are stored. */
        if (camera_is_live_course_shot() != 0) {
            if (camera_get_current_flags() & 0x80000000u) {
                s_bg_view_pos[screen] = pos;
                s_bg_view_area[screen] = seg_area;
            } else if (live_camera_get_shot_kind() == 3) {
                pos = s_bg_view_pos[screen];
                seg_area = s_bg_view_area[screen];
            } else {
                s_bg_view_area[screen] |= coli_course_bg_box_flags(&pos, 0x7FFFFFFF);
                s_bg_view_area[screen] |= seg_area;
                view_area = s_bg_view_area[screen];
            }
        } else if (camera_is_fix_mode() != 0) {
            ColiTrackSeg* seg;
            pos.x = 0.0f;
            pos.y = 1.0f;
            pos.z = -0.1f;
            seg = g_coli_course->track_nodes[0].seg;
            seg_area = (seg != NULL) ? seg->area_mask : 0;
        } else if (alt_node == 0 && (car_flags & CAR_FLAG_OFF_COURSE)) {
            pos = s_bg_view_pos[screen];
            seg_area = s_bg_view_area[screen];
        } else {
            s_bg_view_pos[screen] = pos;
            s_bg_view_area[screen] = seg_area;
        }
        /* area = the background box flags at pos; on BG_BIG, bits 0x80000006 are cleared and 4 (underwater) or 2
         * set on course 0x1B, bits 0x80000030 cleared and 0x10 (underwater) or 0x20 set on the other courses. */
        area = coli_course_bg_box_flags(&pos, 0x7FFFFFFF);
        if (g_bg_work.bg_id == BG_BIG) {
            if (stage_get_course() == 0x1B) {
                area = (area & 0x7FFFFFF9) | (underwater ? 4 : 2);
            } else {
                area = (area & 0x7FFFFFCF) | (underwater ? 0x10 : 0x20);
            }
        }
    }
    /* seg_area and view_area are added; an empty area becomes 0x80000000. */
    area |= seg_area;
    area |= view_area;
    if (area == 0) {
        area = 0x80000000u;
    }

    /* The view state goes to g_bg_work; multi_screen is set with more than one screen, and also with one screen
     * in race state 0x2A. */
    g_bg_work.player_mask = player_mask;
    g_bg_work.screen_bit = bg_screen_bit();
    g_bg_work.area_mask = area;
    g_bg_work.camera_underwater = underwater;
    g_bg_work.multi_screen = g_bg_work.screen_count > 1;
    g_bg_work.car_index = car;
    g_bg_work.screen_index = screen;
    g_bg_work.not_live_course_shot = (camera_is_live_course_shot() == 0);
    /* port: the ordering table state is console g_lc_work + 0x30 / 0x34 (g_sprite_order natively) */
    g_bg_work.saved_order_nodes = g_sprite_order.nodes;
    g_bg_work.saved_order_node_count = (s32)g_sprite_order.node_num;
    /* Except on a live course shot, node_num of the ordering table is halved and nodes moves on by that count. */
    if (g_bg_work.not_live_course_shot) {
        g_sprite_order.node_num = (u32)((s32)g_sprite_order.node_num >> 1);
        g_sprite_order.nodes = g_sprite_order.nodes + g_sprite_order.node_num;
    }
    if (screens == 1 && game_get_race_state() == 0x2A) {
        g_bg_work.multi_screen = TRUE;
    }
}

/* Puts back the sprite order table's nodes and node count saved in g_bg_work by bg_setup_view. */
/* @orig main_rel 0x0009CC40 */
void bg_restore_order_nodes(void) {
    g_sprite_order.nodes = g_bg_work.saved_order_nodes;
    g_sprite_order.node_num = (u32)g_bg_work.saved_order_node_count;
}

/* Draws the start boards and the scene objects objs[0..count-1] in the view of the current screen. */
/* @orig main_rel 0x0009CC6C */
static void bg_draw_objects(ColiObject* objs, s32 count) {
    if (objs != NULL) {
        bg_board_draw();
        bg_setup_view();
        bg_objects_draw(objs, 0, count - 1, NULL);
        g_sprite_order.nodes = g_bg_work.saved_order_nodes;
        g_sprite_order.node_num = (u32)g_bg_work.saved_order_node_count;
    }
}

/* Turns matrix A to face the camera: 1 completely (the rotation is cleared), 2 about x, 3 about y. */
/* @orig main_rel 0x0009CCE8 */
static void bg_object_billboard(s32 mode) {
    Vec v;

    switch (mode) {
        case 1:
            mathutil_mtxA_sq_from_identity();
            break;
        case 2:
            mathutil_mtxA_rigid_inv_tf_tl(&v);
            mathutil_mtxA_rotate_x((s16)(mathutil_atan2(v.z, v.y) - 0x4000));
            break;
        case 3:
            mathutil_mtxA_rigid_inv_tf_tl(&v);
            mathutil_mtxA_rotate_y(mathutil_atan2(v.x, v.z));
            break;
    }
}

/* Objects with flag 0x400: if the bounding sphere (`center`, `radius` in the object's space) is farther
 * than its radius from the camera, matrix A is scaled about the camera so that the sphere touches the
 * camera position instead (the object is drawn nearer and smaller, looking the same). */
/* @orig main_rel 0x0009CD6C */
static void bg_object_pull_closer(const Vec* center, f32 radius) {
    Vec v;
    f32 dist;

    mathutil_mtxA_tf_point(center, &v);
    dist = mathutil_sqrt(fmaf(v.z, v.z, fmaf(v.y, v.y, v.x * v.x)));
    if (!(dist <= 0.01f + radius)) {
        /* the mathutil scratch matrix at 0x60 (console g_mtxa + 0x60) */
        MtxPtr saved = (MtxPtr)(void*)mathutil_scratch()->spare_mtx;
        mathutil_mtxA_to_mtx(saved);
        mathutil_mtxA_from_scale_s((dist - radius) / dist);
        mathutil_mtxA_mult_right(saved);
    }
}

/* Finds a model of the loaded background by name (match: BG_MATCH_PREFIX, BG_MATCH_EXACT, else the
 * end of the name); NULL if there is none. */
/* @orig main_rel 0x0009CE1C */
GmaModelEntry* bg_find_model(const char* name, s32 match) {
    GmaModelEntry* entry;
    BOOL found;
    s32 n;

    if (g_bg_gma == NULL) {
        return NULL;
    }
    entry = g_bg_gma->models;
    found = FALSE;
    switch (match) {
        case BG_MATCH_PREFIX:
            for (n = (s32)g_bg_gma->model_count; n > 0; n--, entry++) {
                if (str_equal_n(entry->name, name, strlen(name))) {
                    found = TRUE;
                    break;
                }
            }
            break;
        case BG_MATCH_EXACT:
            for (n = (s32)g_bg_gma->model_count; n > 0; n--, entry++) {
                if (str_equal(entry->name, name)) {
                    found = TRUE;
                    break;
                }
            }
            break;
        default:
            for (n = (s32)g_bg_gma->model_count; n > 0; n--, entry++) {
                s32 entry_len = (s32)strlen(entry->name);
                s32 len = (s32)strlen(name);
                if (len <= entry_len && str_equal_n(entry->name + (entry_len - len), name, len)) {
                    found = TRUE;
                    break;
                }
            }
            break;
    }
    if (found) {
        return entry;
    }
    return NULL;
}

/* Hands every model of the background's model archives that matches one of `patterns` to `func`
 * (with the index of the pattern); stops when `func` returns 0. */
/* @orig main_rel 0x0009CF78 */
static void bg_for_each_model(const BgNamePattern* patterns, BgItemFunc func) {
    Gma** const* var = s_bg_gma_vars;
    BOOL go_on = TRUE;

    while (*var != NULL) {
        Gma* gma = **var;
        GmaModelEntry* entry;
        s32 n;

        if (gma == NULL) {
            var++;
            continue;
        }
        entry = gma->models;
        for (n = (s32)gma->model_count; n > 0; n--, entry++) {
            const char* name = entry->name;
            s32 name_len = (s32)strlen(name);
            const BgNamePattern* p;
            s32 index;

            for (index = 0, p = patterns; p->name != NULL; index++, p++) {
                BOOL match;
                switch (p->match) {
                    case BG_MATCH_PREFIX:
                        match = str_equal_n(name, p->name, strlen(p->name));
                        break;
                    case BG_MATCH_EXACT:
                        match = str_equal(name, p->name);
                        break;
                    case BG_MATCH_SUFFIX: {
                        s32 len = (s32)strlen(p->name);
                        if (len > name_len) {
                            match = FALSE;
                        } else {
                            match = str_equal_n(name + (name_len - len), p->name, len);
                        }
                        break;
                    }
                    default:
                        match = FALSE;
                        break;
                }
                if (match) {
                    go_on = func(index, entry);
                }
                if (!go_on) {
                    break;
                }
            }
            if (!go_on) {
                break;
            }
        }
        if (!go_on) {
            break;
        }
        var++;
    }
}

/* Hands every scene object of objs[0..count-1] whose first LOD model name matches one of `patterns` to
 * `func` (with the index of the pattern); stops when `func` returns 0. */
/* @orig main_rel 0x0009D0EC */
void bg_for_each_object(ColiObject* objs, s32 count, const BgNamePattern* patterns, BgItemFunc func) {
    BOOL go_on = TRUE;

    for (; count > 0; count--, objs++) {
        const char* name = objs->tmpl->lods[0].name;
        s32 name_len = (s32)strlen(name);
        const BgNamePattern* p;
        s32 index;

        for (index = 0, p = patterns; p->name != NULL; index++, p++) {
            BOOL match;
            switch (p->match) {
                case BG_MATCH_PREFIX:
                    match = str_equal_n(name, p->name, strlen(p->name));
                    break;
                case BG_MATCH_EXACT:
                    match = str_equal(name, p->name);
                    break;
                case BG_MATCH_SUFFIX: {
                    s32 len = (s32)strlen(p->name);
                    if (len > name_len) {
                        match = FALSE;
                    } else {
                        match = str_equal_n(name + (name_len - len), p->name, len);
                    }
                    break;
                }
                default:
                    match = FALSE;
                    break;
            }
            if (match) {
                go_on = func(index, objs);
                if (!go_on) {
                    break;
                }
            }
            if (!go_on) {
                break;
            }
        }
        if (!go_on) {
            break;
        }
    }
}

/* Three or four screens. */
/* @orig main_rel 0x0009D230 */
static BOOL bg_screen_is_3_or_4(void) { return (bg_screen_bit() & 0xC) != 0; }

/* The screen count as a bit: 1 << (screens - 1) (1 when out of range); two screens' bit with one screen
 * in race state 0x2A (game_get_race_state), except on the result screens of g_sel_result_screen 8 and 10. Scene objects
 * show for the screen counts in their ColiObject.flags bits 0..3. */
/* @orig main_rel 0x0009D260 */
u32 bg_screen_bit(void) {
    u32 screens = g_bg_work.screen_count;
    u32 bit;

    if (screens >= 1 && screens <= 4) {
        bit = 1u << (screens - 1);
    } else {
        bit = 1;
    }
    if (screens == 1 && game_get_race_state() == 0x2A && g_sel_result_screen != 10 && g_sel_result_screen != 8) {
        bit = 2;
    }
    return bit;
}

/* Frees the model files of the background (waits for the drawing to finish first). */
/* @orig main_rel 0x0009D2EC */
static void bg_free_models(void) {
    if (stage_models_external()) {
        return;
    }
    av_wait_draw_done();
    if (g_bg_tpl != NULL) {
        avload_free_tpl(g_bg_tpl);
        g_bg_tpl = NULL;
    }
    if (g_bg_gma != NULL) {
        avload_free_gma(g_bg_gma);
        g_bg_gma = NULL;
    }
}

/* The drawing function bg_draw_skinned hands to main_rel 0x55A84: points the matrices of the skinned
 * `model` at the bones of the skeleton `mot` (bone parts[n] for matrix n) and draws it. */
/* @orig main_rel 0x0009D360 */
static void bg_draw_skinned_func(void* model, void* mot, void* parts) {
    GmaModel* gma_model = model;
    MotModel* skeleton = mot;
    const u8* part = parts;
    MtxPtr* mtx_ptrs = avdisp_get_mtx_ptrs();
    s32 i;

    for (i = 0; i < gma_model->mtx_count; i++, part++) {
        *mtx_ptrs++ = skeleton->bones[*part].mtx;
    }
    avdisp_draw_model(gma_model);
}

/* Draws a skinned model posed by the skeleton `mot` (see bg_draw_skinned_func). */
/* @orig main_rel 0x0009D3E8 */
static void bg_draw_skinned(GmaModel* model, MotModel* mot, const u8* parts) {
    objput_draw_model_func(bg_draw_skinned_func, model, mot, (void*)parts);
}

/* Sets up the skeleton-animated scene objects of objs[0..count-1] (flag 0x1000): the kind is found by
 * the object's first LOD model name (<kind>_SKL / <kind>_SKL0); the skeleton and motion files of each
 * kind are loaded once from motion/; each object gets a skeleton (MotModel and its bones in one block)
 * posed at the start of its first motion. */
/* @orig main_rel 0x0009D420 */
void bg_motion_load(ColiObject* objs, s32 count) {
    char path[0x80];
    LoadFile file;
    s32 i;
    s32 kind;

    avfile_change_dir("motion");
    s_bg_mta_files = alloc_calloc(g_main_heap, BG_SKEL_KIND_NUM * sizeof(MotNameList*), "background.c", 0x8D3);
    s_bg_skl_files = alloc_calloc(g_main_heap, BG_SKEL_KIND_NUM * sizeof(void*), "background.c", 0x8D4);
    for (i = 0; i < count; i++, objs++) {
        if (!(objs->flags & 0x1000) || objs->skeleton == NULL) {
            continue;
        }
        for (kind = 0; kind < BG_SKEL_KIND_NUM; kind++) {
            const char* kind_name = s_bg_skel_kinds[kind].name;
            const char* name = objs->tmpl->lods[0].name;
            s32 kind_len = (s32)strlen(kind_name);
            s32 name_len = (s32)strlen(name);
            u32 tail = (u32)(name_len - kind_len);

            if (!((tail == 5 && str_equal_n(name + name_len - 5, "_SKL0", strlen("_SKL0"))) ||
                  (tail == 4 && str_equal_n(name + name_len - 4, "_SKL", strlen("_SKL"))))) {
                continue;
            }
            if (!str_equal_n(kind_name, name, kind_len)) {
                continue;
            }

            if (s_bg_skl_files[kind] == NULL) {
                sprintf(path, "%s.skl", kind_name);
                if (load_open(path, &file)) {
                    u32 size = (load_get_length(&file) + 0x1F) & ~0x1Fu;
                    s_bg_skl_files[kind] = alloc_malloc(g_main_heap, size, "background.c", 0x8F5);
                    load_read(&file, s_bg_skl_files[kind], (s32)size, 0);
                    load_close(&file);
                }
            }
            if (s_bg_skl_files[kind] != NULL) {
                MotModel* mot;
                objs->skeleton->kind = kind;
                /* port: the console block is the 0x70-byte header and 0x18C bytes per bone (the bone count
                 * is the first big-endian u16 of the .skl file); natively the native structures */
                mot = alloc_malloc(g_main_heap, sizeof(MotModel) + read_be_u16(s_bg_skl_files[kind]) * sizeof(MotBone),
                                   "background.c", 0x8FC);
                objs->skeleton->model = mot;
                mot_model_init(objs->skeleton->model, (MotBone*)(objs->skeleton->model + 1), s_bg_skl_files[kind]);
            }
            if (s_bg_mta_files[kind] == NULL) {
                sprintf(path, "%s_test.mta", kind_name);
                if (load_open(path, &file)) {
                    u32 size = (load_get_length(&file) + 0x1F) & ~0x1Fu;
                    void* raw = alloc_malloc(g_main_heap, size, "background.c", 0x907);

                    load_read(&file, raw, (s32)size, 0);
                    /* port: the native motion list is built from the file (main/mta_file.h), which is freed
                     * again; the console keeps and uses the file itself */
                    s_bg_mta_files[kind] = mot_mta_load(raw, load_get_length(&file));
                    alloc_free(g_main_heap, raw, "background.c", 0);
                    load_close(&file);
                }
            }
            if (s_bg_mta_files[kind] != NULL) {
                ColiObjectSkeleton* skel;
                MotModel* mot;
                char motion[3];
                s32 index;

                mot_model_set_motions(objs->skeleton->model, s_bg_mta_files[kind]);
                skel = objs->skeleton;
                mot = skel->model;
                motion[0] = 'M';
                motion[1] = (char)('0' + skel->motions[0].motion_no);
                motion[2] = '\0';
                index = mot_name_list_find(mot->motions, motion);
                if (index == -1) {
                    index = 0;
                }
                mot_model_set_motion(mot, NULL, (u16)index);
            }
            break;
        }
    }
    avfile_change_dir("..");
}

/* Frees what bg_motion_load allocated. */
/* @orig main_rel 0x0009D77C */
void bg_motion_free(ColiObject* objs, s32 count) {
    s32 i;

    /* the original also tests the element pointers (s_bg_mta_files + i) against NULL */
    for (i = 0; i < BG_SKEL_KIND_NUM; i++) {
        if (s_bg_mta_files != NULL && s_bg_mta_files[i] != NULL) {
            mot_mta_free(s_bg_mta_files[i]); /* port: the native motion list (the console frees the file) */
            s_bg_mta_files[i] = NULL;
        }
        if (s_bg_skl_files != NULL && s_bg_skl_files[i] != NULL) {
            alloc_free(g_main_heap, s_bg_skl_files[i], "background.c", 0x923);
            s_bg_skl_files[i] = NULL;
        }
    }
    for (i = 0; i < count; i++, objs++) {
        if ((objs->flags & 0x1000) && objs->skeleton != NULL && objs->skeleton->model != NULL) {
            alloc_free(g_main_heap, objs->skeleton->model, "background.c", 0x92B);
            objs->skeleton->model = NULL;
        }
    }
    if (s_bg_mta_files != NULL) {
        alloc_free(g_main_heap, s_bg_mta_files, "background.c", 0x92E);
        s_bg_mta_files = NULL;
    }
    if (s_bg_skl_files != NULL) {
        alloc_free(g_main_heap, s_bg_skl_files, "background.c", 0x92F);
        s_bg_skl_files = NULL;
    }
}

/* model_func of the start board models: pattern 0 is the board, 1 the grid; continues until both are
 * found. */
/* @orig main_rel 0x0009D93C */
static s32 bg_board_model_func(s32 index, void* item) {
    GmaModelEntry* entry = item;

    if (index == 0) {
        g_bg_work.board_model = entry->model;
    } else {
        g_bg_work.grid_model = entry->model;
    }
    return (g_bg_work.board_model == NULL || g_bg_work.grid_model == NULL) ? TRUE : FALSE;
}

/* Finds the start board models of `course` among the background's models. */
/* @orig main_rel 0x0009D994 */
static void bg_board_find_models(s32 course) {
    const BgNamePattern* names = s_bg_board_names;

    g_bg_work.board_model = NULL;
    g_bg_work.grid_model = NULL;
    if (course == 0x2B) {
        names = s_bg_board_names2;
    }
    bg_for_each_model(names, bg_board_model_func);
}

/* Places the start boards: one per machine in story mode, else 30, at the start grid positions (the
 * width of the track at the start line). */
/* @orig main_rel 0x0009D9E4 */
static void bg_board_init(void) {
    f32 width = 0.0f;
    s32 i;

    g_bg_work.board_anim = TRUE;
    if (g_game_mode == MD_STORY) {
        g_bg_work.board_count = (s8)car_get_num();
    } else {
        g_bg_work.board_count = BG_BOARD_NUM;
    }
    if (g_coli_course != NULL) {
        ColiWork* work = coli_get_work();
        s32 node = g_coli_course->track_node_count;
        if (node > 0) {
            node = node - 1;
        } else {
            node = 0;
        }
        coli_track_search_node(node, NULL, 1.0f);
        width = work->segs[0].width;
    }
    for (i = 0; i < g_bg_work.board_count; i++) {
        car_grid_mtx(i, width);
        mathutil_mtxA_to_mtx(g_bg_work.board_mtx[i]);
    }
}

/* Draws the start grid marks (fading in towards the camera) and, while they still turn (the first
 * seconds of the race, s_bg_board_curve), the start boards. */
/* @orig main_rel 0x0009DB04 */
static void bg_board_draw(void) {
    f32 alpha[BG_BOARD_NUM];
    s32 angle;
    s32 i;

    /* Turn angle: t = background animation frames / 60 (seconds); board_anim is cleared once t passes the time of
     * the curve's last key. The curve's value is in degrees, turned into an s16 angle (65536 per turn). */
    if (g_bg_work.board_anim) {
        f32 t = (f32)(g_bg_work.anim_time[0] / 60.0);
        if (!(t <= s_bg_board_curve[4].time)) {
            g_bg_work.board_anim = FALSE;
        }
        angle = (s32)(182.04445f * anim_curve_eval(5, s_bg_board_curve, t));
        if (3.0 == t && game_get_race_state() == 0x28 && game_is_rolling_start() == 0) {
            sound_se_play(0xA9091700);
        }
    } else {
        angle = 0;
    }

    /* Grid marks: alpha[i] from the z of the mark's centre after matrix B times the board matrix: 0 when z is above
     * the radius, else (400 + z) / 100 held at 1 (1 from z = -300 up, 0 or less from z = -400 down). A mark is
     * drawn only with a grid model and alpha above 0; alpha[] also decides which boards are drawn below. */
    for (i = 0; i < g_bg_work.board_count; i++) {
        Vec pos;
        f32 radius;

        mathutil_mtxA_from_mtxB_mult_mtx(g_bg_work.board_mtx[i]);
        if (g_bg_work.grid_model != NULL) {
            mathutil_mtxA_tf_point(&g_bg_work.grid_model->center, &pos);
            radius = g_bg_work.grid_model->radius;
        } else {
            radius = 0.0f;
            pos.x = mathutil_scratch()->mtxa[0][3];
            pos.y = mathutil_scratch()->mtxa[1][3];
            pos.z = mathutil_scratch()->mtxa[2][3];
        }
        if (!(pos.z <= radius)) {
            alpha[i] = 0.0f;
        } else {
            alpha[i] = (400.0f + pos.z) / 100.0f;
            if (!(alpha[i] <= 0.0f)) {
                if (!(alpha[i] <= 1.0f)) {
                    alpha[i] = 1.0f;
                }
                if (g_bg_work.grid_model != NULL) {
                    objput_set_alpha(alpha[i]);
                    objput_set_dst_alpha(TRUE, 0x80);
                    objput_draw_model_sorted_if_visible(g_bg_work.grid_model);
                    objput_set_dst_alpha(FALSE, 0);
                }
            }
        }
    }

    /* Start boards, only while they turn: each one whose mark's alpha is above 0, moved by (0, 0.05, 2.75) in its
     * board matrix and turned about its x axis by the curve's angle. */
    if (g_bg_work.board_model != NULL && g_bg_work.board_anim) {
        for (i = 0; i < g_bg_work.board_count; i++) {
            if (!(alpha[i] <= 0.0f)) {
                mathutil_mtxA_from_mtxB_mult_mtx(g_bg_work.board_mtx[i]);
                mathutil_mtxA_translate_xyz(0.0f, 0.05f, 2.75f);
                mathutil_mtxA_rotate_x((s16)angle);
                objput_set_alpha(alpha[i]);
                objput_draw_model_sorted_if_visible(g_bg_work.board_model);
            }
        }
    }
}

/* The value (slope: the slope) of an animation curve at time `t`: constant before the first and after
 * the last key; between keys by AnimCurveKey.easing of the earlier one. */
/* @orig main_rel 0x0009DDA8 */
static f32 anim_curve_calc(s32 count, const AnimCurveKey* keys, f32 t, BOOL slope) {
    const AnimCurveKey* a;
    const AnimCurveKey* b;
    s32 n;

    if (count < 2 || t <= keys[0].time) {
        return slope ? keys[0].tangent_out : keys[0].value;
    }
    if (t >= keys[count - 1].time) {
        return slope ? keys[count - 1].tangent_in : keys[count - 1].value;
    }
    b = &keys[1];
    for (n = count - 2; n > 0; n--) {
        if (b->time > t) {
            break;
        }
        b++;
    }
    a = b - 1;

    if (slope) {
        f32 u;
        f32 dt;
        f32 dv;
        f32 ta;
        f32 tsum;
        switch (a->easing) {
            case 0:
                return 0.0f;
            case 1:
                return b->value - a->value;
            default:
                /* the constants are those of the original (not the derivative of the Hermite curve) */
                dt = b->time - a->time;
                dv = a->value - b->value;
                ta = dt * a->tangent_out;
                u = (t - a->time) / dt;
                tsum = ta + dt * b->tangent_in;
                return ta + (u * u * ((2.0f * dv + tsum) / 3.0f) - u * ((ta + (3.0f * dv + tsum)) * 0.5f));
        }
    } else {
        f32 u;
        f32 dt;
        f32 u2;
        f32 c;
        f32 h;
        switch (a->easing) {
            case 0:
                return a->value;
            case 1:
                u = (t - a->time) / (b->time - a->time);
                return (f32)(a->value * (1.0 - u) + b->value * u);
            default:
                dt = b->time - a->time;
                u = (t - a->time) / dt;
                u2 = u * u;
                c = u2 * u - u2;
                h = 2.0f * c - u2;
                return ((1.0f + h) * a->value - h * b->value) +
                       dt * (a->tangent_out * (u + (c - u2)) + c * b->tangent_in);
        }
    }
}

/* The same with the key index of the last call cached in *cursor (hand-written assembly in the
 * original; its fused multiply-adds are fmaf). end_slope: before the first and after the last key the
 * slope instead of the value. */
/* @orig main_rel 0x0009DFB8 */
static f32 anim_curve_calc_cached(s32 count, const AnimCurveKey* keys, s32* cursor, BOOL end_slope, f32 t) {
    const AnimCurveKey* a;
    const AnimCurveKey* b;
    s32 last = count - 2;
    s32 i;
    f32 r;

    if (last < 0 || t <= keys[0].time) {
        *cursor = 0;
        r = keys[0].tangent_out;
        return end_slope > 0 ? r : keys[0].value;
    }
    if (t >= keys[count - 1].time) {
        *cursor = last;
        r = keys[count - 1].tangent_in;
        return end_slope > 0 ? r : keys[count - 1].value;
    }

    i = *cursor;
    if (i <= 0) {
        i = 0;
    } else if (i >= last) {
        i = last;
    }
    b = &keys[i];
    if (!(b->time > t)) {
        /* search forwards */
        do {
            b++;
            i++;
        } while (i < count - 1 && !(b->time > t));
        a = b - 1;
        *cursor = i - 1;
    } else {
        /* search backwards */
        do {
            b--;
            i--;
        } while (i >= 0 && !(b->time <= t));
        a = b;
        b = a + 1;
        *cursor = i;
    }

    if (a->easing == 0) {
        return a->value;
    }
    if (a->easing == 1) {
        f32 u = (t - a->time) / (b->time - a->time);
        return fmaf(a->value, 1.0f - u, b->value * u);
    } else {
        f32 dt = b->time - a->time;
        f32 u = (t - a->time) / dt;
        f32 u2 = u * u;
        f32 c = u * u2 - u2;
        f32 h = fmaf(1.0f + 1.0f, c, -u2);
        f32 v = fmaf(a->value, h + 1.0f, -(h * b->value));
        f32 tan = fmaf(a->tangent_out, (c - u2) + u, c * b->tangent_in);
        return fmaf(tan, dt, v);
    }
}

/* The value of an animation curve at time `t`. */
/* @orig main_rel 0x0009E14C */
f32 anim_curve_eval(s32 count, const AnimCurveKey* keys, f32 t) { return anim_curve_calc(count, keys, t, FALSE); }

/* The value of an animation curve at time `t`, the key index cached in *cursor. */
/* @orig main_rel 0x0009E170 */
f32 anim_curve_eval_cached(s32 count, const AnimCurveKey* keys, s32* cursor, f32 t) {
    return anim_curve_calc_cached(count, keys, cursor, FALSE, t);
}

/* The slope of an animation curve at time `t` (see anim_curve_calc). */
/* @orig main_rel 0x0009E194 */
f32 anim_curve_slope(s32 count, const AnimCurveKey* keys, f32 t) { return anim_curve_calc(count, keys, t, TRUE); }

/* Empties the list of points to read back. */
/* @orig main_rel 0x0009E1B8 */
void bg_peek_list_init(void) {
    s_bg_peek_head = NULL;
    s_bg_peek_tail = &s_bg_peek_head;
}

/* After drawing: reads the depth and the alpha of the frame buffer at every point of the lists that
 * is still to be read (z == 0), then empties the list. */
/* @orig main_rel 0x0009E1D0 */
void bg_peek_read_all(void) {
    BgPeekList* list;

    for (list = s_bg_peek_head; list != NULL; list = list->next) {
        BgPeekPoint* p = list->points;
        s32 n;
        for (n = list->count; n > 0; n--, p++) {
            if (p->z == 0) {
                u32 color;
                GXPeekZ((u16)p->x, (u16)p->y, &p->z);
                GXPokeAlphaRead(GX_READ_NONE);
                GXPeekARGB((u16)p->x, (u16)p->y, &color);
                p->alpha = (u8)(color >> 24);
            }
        }
    }
    s_bg_peek_head = NULL;
    s_bg_peek_tail = &s_bg_peek_head;
}

/* Projects `count` points (view space) to the screen for bg_peek_read_all: points behind the camera
 * get z = 0x1000000 (not read); the others are moved onto the viewport edge (along the line from its
 * centre) if they fall outside and get z = 0 (to be read). */
/* @orig main_rel 0x0009E29C */
void bg_peek_project(s32 count, const Vec* points, BgPeekPoint* out) {
    f32 proj[7];
    f32 vp[6];
    f32 center_x;
    f32 center_y;
    f32 right;
    f32 bottom;
    f32 dx_max;
    f32 dy_max;
    s32 i;

    GXGetProjectionv(proj);
    GXGetViewportv(vp);
    center_x = vp[0] + 0.5f * vp[2];
    right = (vp[0] + vp[2]) - 1.0f;
    center_y = vp[1] + 0.5f * vp[3];
    bottom = (vp[1] + vp[3]) - 1.0f;
    dx_max = right - center_x;
    dy_max = bottom - center_y;
    for (i = 0; i < count; i++, points++, out++) {
        Vec p = *points;
        f32 inv_z;
        f32 sx;
        f32 sy;

        out->z = 0x1000000;
        if (p.z >= 0.0f) {
            continue;
        }
        inv_z = 1.0f / p.z;
        sx = vp[0] + vp[2] * (1.0f - 0.5f * (1.0f + (proj[2] + inv_z * (p.x * proj[1]))));
        sy = vp[1] + vp[3] * (0.5f * (1.0f + (proj[4] + inv_z * (p.y * proj[3]))));
        if (!(sx >= vp[0])) {
            f32 old_x = sx;
            sx = vp[0];
            sy = center_y + ((vp[0] - center_x) / (old_x - center_x)) * (sy - center_y);
        } else if (!(sx <= right)) {
            f32 old_x = sx;
            sx = right;
            sy = center_y + (dx_max / (old_x - center_x)) * (sy - center_y);
        }
        if (!(sy >= vp[1])) {
            f32 old_y = sy;
            sy = vp[1];
            sx = center_x + ((vp[1] - center_y) / (old_y - center_y)) * (sx - center_x);
        } else if (!(sy <= bottom)) {
            f32 old_y = sy;
            sy = bottom;
            sx = center_x + (dy_max / (old_y - center_y)) * (sx - center_x);
        }
        out->x = (s16)(s32)sx;
        out->y = (s16)(s32)sy;
        out->z = 0;
    }
}

/* The depth buffer value (24 bits) of a point `dist` in front of the camera (dist negative, view
 * space z), by the current projection. */
/* @orig main_rel 0x0009E514 */
u32 bg_peek_depth_of(f32 dist) {
    f32 proj[7];
    f32 depth;

    GXGetProjectionv(proj);
    depth = 16777216.0f * (1.0f - (proj[6] + proj[5] * dist) / dist);
    if (!(depth >= 0.0f)) {
        return 0;
    }
    /* port: __cvt_fp2unsigned saturates */
    if (depth >= 4294967296.0f) {
        return 0xFFFFFFFF;
    }
    return (u32)depth;
}

/* Appends a list of points to read back after drawing. */
/* @orig main_rel 0x0009E598 */
void bg_peek_list_add(BgPeekList* list) {
    *s_bg_peek_tail = list;
    list->next = NULL;
    s_bg_peek_tail = &list->next;
}

/* Removes a list of points (if it is queued). */
/* @orig main_rel 0x0009E5B8 */
void bg_peek_list_remove(BgPeekList* list) {
    BgPeekList** link = &s_bg_peek_head;

    while (*link != NULL && *link != list) {
        link = &(*link)->next;
    }
    if (*link == NULL) {
        return;
    }
    *link = list->next;
    if (s_bg_peek_tail == &list->next) {
        s_bg_peek_tail = link;
    }
}
