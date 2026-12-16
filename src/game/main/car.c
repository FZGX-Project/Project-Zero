/* car.c - the machines of a race (main.rel from 0x7F254; the game names the file "car.c" in its allocations).
 * - Display models (SelMachineModel, main/archive.h): file names, loading and freeing of the textures per colour,
 *   models per slot, the .fmi file and the emblem models; the level of detail and the drawing of body and parts.
 * - The race: the machines (Car, s_cars; cars_create, car_models_load_race, car_update_event / car_disp_event),
 *   the starting grid (car_grid_place_all), placing a machine on the track (car_place_on_track), where each machine
 *   is on the course every frame (CarCourse: car_course_update) and the ranking (car_rank_update).
 * - The getters other modules use (car_get_*), the racer views of the menus (car_view_*), the story mode's models.
 * Types, flags and the records it shares: main/car.h. */
/* Subsystem document: docs/game/machines.md */
/* clang-format off */
#include "game.h"
#include <float.h>
#include "main/car.h"
#include "main/_prolog.h"
#include "main/archive.h"
#include "main/background.h"
#include "main/bg_cas.h"
#include "main/burner.h"
#include "main/driver.h"
#include "main/effect.h"
#include "main/effect_car.h"
#include "main/font.h"
#include "main/game_c.h"
#include "main/load.h"
#include "main/mdlload.h"
#include "main/sel_static_disp.h"
#include "main/bg_aur.h"
#include "main/light.h"
#include "main/objput.h"
#include "main/prog.h"
#include "main/relocation.h"
#include "main/stcoli.h"
#include "main/spline.h"
#include "dol/gxutil.h"
#include "dol/lcmem.h"
#include "dol/mathutil.h"
#include "dol/msl_stdlib.h"
#include "dol/avdisp.h"
#include "dol/avfile.h"
#include "dol/avload.h"
#include "dol/osalloc.h"
#include "dol/util.h"
#include "dol/main.h"
#include "dol/main_data.h"
#include "dol/avdisp_mat.h"
#include "dol/avsystem.h"
#include "dol/mathutil_ext.h"
#include "dol/screen.h"
#include "main/camera.h"
#include "main/enemy_ctrl.h"
#include "main/get_line.h"
#include "main/bg_interp.h"
#include "main/screen_effect.h"
#include "main/shadowmap.h"
/* clang-format on */

/* The original formats the file names in place: sprintf(buf, "%s<suffix>", buf, ...). port: C does not
 * allow the destination to be one of the arguments, so the suffix is appended to the string instead
 * (same result). */
#define CAR_NAME_APPEND(buf, ...) sprintf((buf) + strlen(buf), __VA_ARGS__)

/* Model slots car_model_load_ex / car_models_get_file_size load (CarModelParams.gma_mask bits 0..4). */
#define CAR_GMA_LOAD_NUM 5
/* Colours (CarModelParams.color_mask bits). */
#define CAR_COLOR_BIT_NUM 8
/* Maximum number of machines of a race (car_models_create). */
#define CAR_RACER_MAX 30
/* Entries of the per-player arrays indexed with SelMachineModel.player (s_car_lod_small, ...; the dtk objects
 * are 0x20 bytes). */
#define CAR_PLAYER_SLOT_NUM 32
/* Frames of the ambient light fade of car_disp_event (s_car_dark_fade). */
#define CAR_DARK_FADE_FRAMES 15
/* Model slots of a machine (SelMachineModel.model_slot 0..4; CAR_LOD_NONE draws nothing). */
#define CAR_LOD_SLOT_NUM 5
/* Course id with the ambient light fade in dark areas (car_disp_event). */
#define CAR_DARK_FADE_COURSE 0x28
/* Entries of s_car_common_tex_remap (with the end marker). */
#define CAR_COMMON_TEX_REMAP_NUM 58

/* ------------------------------------------------------------------------------------------------
 * .data / .rodata
 * --------------------------------------------------------------------------------------------- */

/* s_car_file_names: the machines' file names ("<name>/<name>.gma" ...). */
static const char* s_car_file_names[SEL_MACHINE_NUM] = {
    "rgaze", "wcat",  "gfox",   "itiger", "fsting",  "wgoose", "bfalcon", "dclaw", "gstar", "lwy",   "mwolf",
    "spira", "danc",  "arobin", "bfang",  "sphan",   "gpan",   "hspeed",  "sang",  "kmete", "qmete", "tnori",
    "nthun", "wboar", "hhawk",  "wwasp",  "mty",     "mhurr",  "cbear",   "bbull", "darks", "fats",  "scarp",
    "pinks", "mgull", "srat",   "smoon",  "prabbit", "gtaxi",  "rrock",   "rainp",
};

/* s_car_display_names: the machines' names per language (car_get_display_name copies the
 * table to the stack first); the Japanese ones in Shift-JIS. */
/* clang-format off */
static const char* const s_car_display_names[SEL_MACHINE_NUM][CAR_LANGUAGE_NUM] = {
    /*  0 rgaze */ {"Red Gazelle", "Red Gazelle", "Red Gazelle", "Red Gazelle", "Red Gazelle",
                  "\203\214\203b\203h\203K\203[\203\213"},
    /*  1 wcat */ {"White Cat", "White Cat", "White Cat", "White Cat", "White Cat",
                  "\203z\203\217\203C\203g\203L\203\203\203b\203g"},
    /*  2 gfox */ {"Golden Fox", "Golden Fox", "Golden Fox", "Golden Fox", "Golden Fox",
                  "\203S\201[\203\213\203f\203\223\203t\203H\203b\203N\203X"},
    /*  3 itiger */ {"Iron Tiger", "Iron Tiger", "Iron Tiger", "Iron Tiger", "Iron Tiger",
                  "\203A\203C\203A\203\223\203^\203C\203K\201["},
    /*  4 fsting */ {"Fire Stingray", "Fire Stingray", "Fire Stingray", "Fire Stingray", "Fire Stingray",
                  "\203t\203@\203C\203A\203X\203e\203B\203\223\203O\203\214\203C"},
    /*  5 wgoose */ {"Wild Goose", "Wild Goose", "Wild Goose", "Wild Goose", "Wild Goose",
                  "\203\217\203C\203\213\203h\203O\201[\203X"},
    /*  6 bfalcon */ {"Blue Falcon", "Blue Falcon", "Blue Falcon", "Blue Falcon", "Blue Falcon",
                  "\203u\203\213\201[\203t\203@\203\213\203R\203\223"},
    /*  7 dclaw */ {"Deep Claw", "Deep Claw", "Deep Claw", "Deep Claw", "Deep Claw",
                  "\203f\203B\201[\203v\203N\203\215\201["},
    /*  8 gstar */ {"Great Star", "Great Star", "Great Star", "Great Star", "Great Star",
                  "\203O\203\214\201[\203g\203X\203^\201["},
    /*  9 lwy */ {"Little Wyvern", "Little Wyvern", "Little Wyvern", "Little Wyvern", "Little Wyvern",
                  "\203\212\203g\203\213\203\217\203C\203o\201[\203\223"},
    /* 10 mwolf */ {"Mad Wolf", "Mad Wolf", "Mad Wolf", "Mad Wolf", "Mad Wolf",
                  "\203}\203b\203h\203E\203\213\203t"},
    /* 11 spira */ {"Super Piranha", "Super Piranha", "Super Piranha", "Super Piranha", "Super Piranha",
                  "\203X\201[\203p\201[\203s\203\211\203j\203A"},
    /* 12 danc */ {"Death Anchor", "Death Anchor", "Death Anchor", "Death Anchor", "Death Anchor",
                  "\203f\203X\203A\203\223\203J\201["},
    /* 13 arobin */ {"Astro Robin", "Astro Robin", "Astro Robin", "Astro Robin", "Astro Robin",
                  "\203A\203X\203g\203\215\203\215\203r\203\223"},
    /* 14 bfang */ {"Big Fang", "Big Fang", "Big Fang", "Big Fang", "Big Fang",
                  "\203r\203b\203O\203t\203@\203\223\203O"},
    /* 15 sphan */ {"Sonic Phantom", "Sonic Phantom", "Sonic Phantom", "Sonic Phantom", "Sonic Phantom",
                  "\203\\\203j\203b\203N\203t\203@\203\223\203g\203\200"},
    /* 16 gpan */ {"Green Panther", "Green Panther", "Green Panther", "Green Panther", "Green Panther",
                  "\203O\203\212\201[\203\223\203p\203\223\203T\201["},
    /* 17 hspeed */ {"Hyper Speeder", "Hyper Speeder", "Hyper Speeder", "Hyper Speeder", "Hyper Speeder",
                  "\203n\203C\203p\201[\203X\203s\201[\203_\201["},
    /* 18 sang */ {"Space Angler", "Space Angler", "Space Angler", "Space Angler", "Space Angler",
                  "\203X\203y\201[\203X\203A\203\223\203O\203\211\201["},
    /* 19 kmete */ {"King Meteor", "King Meteor", "King Meteor", "King Meteor", "King Meteor",
                  "\203L\203\223\203O\203\201\203e\203I"},
    /* 20 qmete */ {"Queen Meteor", "Queen Meteor", "Queen Meteor", "Queen Meteor", "Queen Meteor",
                  "\203N\203C\201[\203\223\203\201\203e\203I"},
    /* 21 tnori */ {"Twin Noritta", "Twin Noritta", "Twin Noritta", "Twin Noritta", "Twin Noritta",
                  "\203c\203C\203\223\203m\203\212\203b\203^"},
    /* 22 nthun */ {"Night Thunder", "Night Thunder", "Night Thunder", "Night Thunder", "Night Thunder",
                  "\203i\203C\203g\203T\203\223\203_\201["},
    /* 23 wboar */ {"Wild Boar", "Wild Boar", "Wild Boar", "Wild Boar", "Wild Boar",
                  "\203\217\203C\203\213\203h\203{\203A"},
    /* 24 hhawk */ {"Blood Hawk", "Blood Hawk", "Blood Hawk", "Blood Hawk", "Blood Hawk",
                  "\203u\203\211\203b\203h\203z\201[\203N"},
    /* 25 wwasp */ {"Wonder Wasp", "Wonder Wasp", "Wonder Wasp", "Wonder Wasp", "Wonder Wasp",
                  "\203\217\203\223\203_\201[\203\217\203X\203v"},
    /* 26 mty */ {"Mighty Typhoon", "Mighty Typhoon", "Mighty Typhoon", "Mighty Typhoon", "Mighty Typhoon",
                  "\203}\203C\203e\203B\201[\203^\203C\203t\201[\203\223"},
    /* 27 mhurr */ {"Mighty Hurricane", "Mighty Hurricane", "Mighty Hurricane", "Mighty Hurricane", "Mighty Hurricane",
                  "\203}\203C\203e\203B\203n\203\212\203P\201[\203\223"},
    /* 28 cbear */ {"Crazy Bear", "Crazy Bear", "Crazy Bear", "Crazy Bear", "Crazy Bear",
                  "\203N\203\214\203C\203W\201[\203x\203A"},
    /* 29 bbull */ {"Black Bull", "Black Bull", "Black Bull", "Black Bull", "Black Bull",
                  "\203u\203\211\203b\203N\203u\203\213"},
    /* 30 darks */ {"Dark Schneider", "Dark Schneider", "Dark Schneider", "Dark Schneider", "Dark Schneider",
                  "\203_\201[\203N\203V\203\205\203i\203C\203_\201["},
    /* 31 fats */ {"Fat Shark", "Fat Shark", "Fat Shark", "Fat Shark", "Fat Shark",
                  "\203t\203@\203b\203g\203V\203\203\201[\203N"},
    /* 32 scarp */ {"Cosmic Dolphin", "Cosmic Dolphin", "Cosmic Dolphin", "Cosmic Dolphin", "Cosmic Dolphin",
                  "\203R\203Y\203~\203b\203N\203h\203\213\203t\203B\203\223"},
    /* 33 pinks */ {"Pink Spider", "Pink Spider", "Pink Spider", "Pink Spider", "Pink Spider",
                  "\203s\203\223\203N\203X\203p\203C\203_\201["},
    /* 34 mgull */ {"Magic Seagull", "Magic Seagull", "Magic Seagull", "Magic Seagull", "Magic Seagull",
                  "\203}\203W\203b\203N\203V\201[\203K\203\213"},
    /* 35 srat */ {"Silver Rat", "Silver Rat", "Silver Rat", "Silver Rat", "Silver Rat",
                  "\203V\203\213\203o\201[\203\211\203b\203g"},
    /* 36 smoon */ {"Spark Moon", "Spark Moon", "Spark Moon", "Spark Moon", "Spark Moon",
                  "\203X\203p\201[\203N\203\200\201[\203\223"},
    /* 37 prabbit */ {"Bunny Flash", "Bunny Flash", "Bunny Flash", "Bunny Flash", "Bunny Flash",
                  "\203o\203j\201[\203t\203\211\203b\203V\203\205"},
    /* 38 gtaxi */ {"Groovy Taxi", "Groovy Taxi", "Groovy Taxi", "Groovy Taxi", "Groovy Taxi",
                  "\203O\203\213\201[\203r\201[\203^\203N\203V\201["},
    /* 39 rrock */ {"Rolling Turtle", "Rolling Turtle", "Rolling Turtle", "Rolling Turtle", "Rolling Turtle",
                  "\203\215\201[\203\212\203\223\203O\203^\201[\203g\203\213"},
    /* 40 rainp */ {"Rainbow Phoenix", "Rainbow Phoenix", "Rainbow Phoenix", "Rainbow Phoenix", "Rainbow Phoenix",
                  "\203\214\203C\203\223\203{\201[\203t\203F\203j\203b\203N\203X"},
};
/* clang-format on */

/* s_car_common_tex_remap: which texture of the common machine texture file
 * (g_car_common_tpl) each common texture index of a machine model uses. */
static const GmaTexRemap s_car_common_tex_remap[CAR_COMMON_TEX_REMAP_NUM] = {
    {0x33, 0x0},  {0x1, 0x1},    {0x2, 0x2},   {0x3, 0x3},   {0x4, 0x2F},  {0x5, 0x4},   {0x6, 0x5},   {0x7, 0x6},
    {0x8, 0x7},   {0x9, 0x8},    {0xA, 0x2A},  {0xB, 0x9},   {0xC, 0x2B},  {0xD, 0xA},   {0xE, 0x2C},  {0xF, 0xB},
    {0x10, 0x2D}, {0x11, 0xC},   {0x12, 0x2E}, {0x13, 0xD},  {0x14, 0xE},  {0x3D, 0xF},  {0x3E, 0x10}, {0x3F, 0x11},
    {0x40, 0x12}, {0x41, 0x13},  {0x42, 0x14}, {0x43, 0x15}, {0x44, 0x16}, {0x45, 0x17}, {0x46, 0x18}, {0x47, 0x19},
    {0x48, 0x1A}, {0x49, 0x1B},  {0x4A, 0x1C}, {0x4B, 0x1D}, {0x4C, 0x34}, {0x4D, 0x35}, {0x4E, 0x36}, {0x4F, 0x37},
    {0x1F, 0x1E}, {0x20, 0x1F},  {0x21, 0x20}, {0x22, 0x21}, {0x23, 0x22}, {0x24, 0x23}, {0x25, 0x24}, {0x26, 0x25},
    {0x27, 0x26}, {0x28, 0x27},  {0x29, 0x28}, {0x2A, 0x29}, {0x50, 0x38}, {0x51, 0x30}, {0x52, 0x31}, {0x53, 0x32},
    {0x54, 0x33}, {0xFFFF, 0x0},
};

/* s_car_port_players: the player of each controller port (-1: none), set by
 * car_set_player, copied out by car_get_port_players (game.c). */
static s8 s_car_port_players[PAD_MAX_CONTROLLERS] = {-1, -1, -1, -1};
/* s_car_slot_players: the player of each slot (car_set_player). */
static s8 s_car_slot_players[PAD_MAX_CONTROLLERS] = {-1, -1, -1, -1};
/* s_car_port_racers: the racer (machine index) of each controller port's player (cars_create;
 * -1: none). */
static s8 s_car_port_racers[PAD_MAX_CONTROLLERS] = {-1, -1, -1, -1};

/* s_car_unk_1FFDC: four bytes only main_rel 0x8CA00 refers to (it returns their address; nothing
 * calls it). */
static u8 s_car_unk_1FFDC[4] = {6, 8, 0, 0};

/* s_car_lod_near_size: car_model_select_lod: below this screen size model slot 3 counts as
 * far (s_car_lod_small). */
static f32 s_car_lod_near_size = 5.0f;

/* s_car_pose_funcs: per machine id the function that poses the machine's extra part models in a
 * race (car_model_draw with `posed`). */
static CarPoseFunc s_car_pose_funcs[SEL_MACHINE_NUM] = {
    car_pose_rgaze,   car_pose_wcat,    car_pose_gfox,  car_pose_itiger, car_pose_fsting, car_pose_wgoose,
    car_pose_bfalcon, car_pose_dclaw,   car_pose_gstar, car_pose_lwy,    car_pose_mwolf,  car_pose_spira,
    car_pose_danc,    car_pose_arobin,  car_pose_bfang, car_pose_sphan,  car_pose_gpan,   car_pose_hspeed,
    car_pose_sang,    car_pose_kmete,   car_pose_qmete, car_pose_tnori,  car_pose_nthun,  car_pose_wboar,
    car_pose_hhawk,   car_pose_wwasp,   car_pose_mty,   car_pose_mhurr,  car_pose_cbear,  car_pose_bbull,
    car_pose_darks,   car_pose_fats,    car_pose_scarp, car_pose_pinks,  car_pose_mgull,  car_pose_srat,
    car_pose_smoon,   car_pose_prabbit, car_pose_gtaxi, car_pose_rrock,  car_pose_rainp,
};

/* The colour patch lists of g_car_color_patches (main_rel .data 0x1F644-0x1FB6B, for each machine its set 0 list,
 * then its set 1 list; a list ends with mat_id -1). Only machines 0x0F (Sonic Phantom) and 0x11 (Hyper Speeder)
 * have patches; the car colour change module (fze.car_colchg.rel) edits them in place. */
#define CAR_COLOR_PATCH_END {-1, {0, 0}, 0u, 0u}
/* the empty lists: [machine][set] (those of machines 0x0F and 0x11 are not used) */
static CarColorPatch s_car_color_patches_none[CARDATA_MACHINE_NUM][CAR_COLOR_PATCH_SET_NUM][1] = {
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /*  0 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /*  1 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /*  2 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /*  3 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /*  4 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /*  5 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /*  6 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /*  7 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /*  8 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /*  9 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /* 10 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /* 11 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /* 12 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /* 13 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /* 14 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /* 15 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /* 16 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /* 17 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /* 18 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /* 19 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /* 20 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /* 21 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /* 22 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /* 23 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /* 24 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /* 25 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /* 26 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /* 27 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /* 28 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /* 29 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /* 30 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /* 31 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /* 32 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /* 33 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /* 34 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /* 35 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /* 36 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /* 37 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /* 38 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /* 39 */
    {{CAR_COLOR_PATCH_END}, {CAR_COLOR_PATCH_END}}, /* 40 */
};
/* machine 0x0F: material 3 */
static CarColorPatch s_car_color_patches_0F_set0[] = {{3, {0, 0}, 0x00000000u, 0x00000000u}, CAR_COLOR_PATCH_END};
static CarColorPatch s_car_color_patches_0F_set1[] = {{3, {0, 0}, 0xFF000000u, 0xFF000000u}, CAR_COLOR_PATCH_END};
/* machine 0x11: materials 0..12 */
/* clang-format off */
static CarColorPatch s_car_color_patches_11_set0[] = {
    {0, {0, 0}, 0x00000000u, 0x00000000u},
    {1, {0, 0}, 0x00000000u, 0x00000000u},
    {2, {0, 0}, 0x00000000u, 0x00000000u},
    {3, {0, 0}, 0x00000000u, 0x00000000u},
    {4, {0, 0}, 0x00000000u, 0x00000000u},
    {5, {0, 0}, 0x00000000u, 0x00000000u},
    {6, {0, 0}, 0x00000000u, 0x00000000u},
    {7, {0, 0}, 0x00000000u, 0x00000000u},
    {8, {0, 0}, 0x00000000u, 0x00000000u},
    {9, {0, 0}, 0x00000000u, 0x00000000u},
    {10, {0, 0}, 0x00000000u, 0x00000000u},
    {11, {0, 0}, 0x00000000u, 0x00000000u},
    {12, {0, 0}, 0x00000000u, 0x00000000u},
    CAR_COLOR_PATCH_END,
};
static CarColorPatch s_car_color_patches_11_set1[] = {
    {0, {0, 0}, 0xFFFFFF00u, 0xFFFFFF00u},
    {1, {0, 0}, 0xFFFFFF00u, 0xFFFFFF00u},
    {2, {0, 0}, 0xFFFFFF00u, 0xFFFFFF00u},
    {3, {0, 0}, 0xFFFFFF00u, 0xFFFFFF00u},
    {4, {0, 0}, 0xFFFFFF00u, 0xFFFFFF00u},
    {5, {0, 0}, 0xFFFFFF00u, 0xFFFFFF00u},
    {6, {0, 0}, 0xFFFFFF00u, 0xFFFFFF00u},
    {7, {0, 0}, 0xFFFFFF00u, 0xFFFFFF00u},
    {8, {0, 0}, 0xFFFFFF00u, 0xFFFFFF00u},
    {9, {0, 0}, 0xFFFFFF00u, 0xFFFFFF00u},
    {10, {0, 0}, 0xFFFFFF00u, 0xFFFFFF00u},
    {11, {0, 0}, 0xFFFFFF00u, 0xFFFFFF00u},
    {12, {0, 0}, 0xFFFFFF00u, 0xFFFFFF00u},
    CAR_COLOR_PATCH_END,
};
/* clang-format on */

/* g_car_color_patches (main_rel .data 0x1FB6C): per set and machine its colour patch list. */
/* clang-format off */
CarColorPatch* g_car_color_patches[CAR_COLOR_PATCH_SET_NUM][CARDATA_MACHINE_NUM] = {
    {
        s_car_color_patches_none[0][0],
        s_car_color_patches_none[1][0],
        s_car_color_patches_none[2][0],
        s_car_color_patches_none[3][0],
        s_car_color_patches_none[4][0],
        s_car_color_patches_none[5][0],
        s_car_color_patches_none[6][0],
        s_car_color_patches_none[7][0],
        s_car_color_patches_none[8][0],
        s_car_color_patches_none[9][0],
        s_car_color_patches_none[10][0],
        s_car_color_patches_none[11][0],
        s_car_color_patches_none[12][0],
        s_car_color_patches_none[13][0],
        s_car_color_patches_none[14][0],
        s_car_color_patches_0F_set0,
        s_car_color_patches_none[16][0],
        s_car_color_patches_11_set0,
        s_car_color_patches_none[18][0],
        s_car_color_patches_none[19][0],
        s_car_color_patches_none[20][0],
        s_car_color_patches_none[21][0],
        s_car_color_patches_none[22][0],
        s_car_color_patches_none[23][0],
        s_car_color_patches_none[24][0],
        s_car_color_patches_none[25][0],
        s_car_color_patches_none[26][0],
        s_car_color_patches_none[27][0],
        s_car_color_patches_none[28][0],
        s_car_color_patches_none[29][0],
        s_car_color_patches_none[30][0],
        s_car_color_patches_none[31][0],
        s_car_color_patches_none[32][0],
        s_car_color_patches_none[33][0],
        s_car_color_patches_none[34][0],
        s_car_color_patches_none[35][0],
        s_car_color_patches_none[36][0],
        s_car_color_patches_none[37][0],
        s_car_color_patches_none[38][0],
        s_car_color_patches_none[39][0],
        s_car_color_patches_none[40][0],
    },
    {
        s_car_color_patches_none[0][1],
        s_car_color_patches_none[1][1],
        s_car_color_patches_none[2][1],
        s_car_color_patches_none[3][1],
        s_car_color_patches_none[4][1],
        s_car_color_patches_none[5][1],
        s_car_color_patches_none[6][1],
        s_car_color_patches_none[7][1],
        s_car_color_patches_none[8][1],
        s_car_color_patches_none[9][1],
        s_car_color_patches_none[10][1],
        s_car_color_patches_none[11][1],
        s_car_color_patches_none[12][1],
        s_car_color_patches_none[13][1],
        s_car_color_patches_none[14][1],
        s_car_color_patches_0F_set1,
        s_car_color_patches_none[16][1],
        s_car_color_patches_11_set1,
        s_car_color_patches_none[18][1],
        s_car_color_patches_none[19][1],
        s_car_color_patches_none[20][1],
        s_car_color_patches_none[21][1],
        s_car_color_patches_none[22][1],
        s_car_color_patches_none[23][1],
        s_car_color_patches_none[24][1],
        s_car_color_patches_none[25][1],
        s_car_color_patches_none[26][1],
        s_car_color_patches_none[27][1],
        s_car_color_patches_none[28][1],
        s_car_color_patches_none[29][1],
        s_car_color_patches_none[30][1],
        s_car_color_patches_none[31][1],
        s_car_color_patches_none[32][1],
        s_car_color_patches_none[33][1],
        s_car_color_patches_none[34][1],
        s_car_color_patches_none[35][1],
        s_car_color_patches_none[36][1],
        s_car_color_patches_none[37][1],
        s_car_color_patches_none[38][1],
        s_car_color_patches_none[39][1],
        s_car_color_patches_none[40][1],
    },
};
/* clang-format on */

/* ------------------------------------------------------------------------------------------------
 * .bss (the original addresses these from s_car_debug_keys on as one block)
 * --------------------------------------------------------------------------------------------- */

/* s_car_emblem_views: the emblem views of the race (car_models_create: 1 or 4). */
static SelCustomView* s_car_emblem_views;
/* g_car_common_tpl */
Tpl* g_car_common_tpl;
/* s_car_gma_size_total (g_car_common_tpl + 4): debug statistics: model vertex bytes loaded. */
static u32 s_car_gma_size_total;
/* s_car_tpl_size_total (g_car_common_tpl + 8): texture bytes loaded. */
static u32 s_car_tpl_size_total;
/* s_cars: the machines of the race (s_car_num of them). */
static Car* s_cars;
/* s_car_models: the display models of the race's machines (one per machine). */
static SelMachineModel* s_car_models;
/* s_car_disps (s_car_models + 4): the part models of the custom machines (s_car_disp_num). */
static SelMachineDisp* s_car_disps;
/* s_car_shadows (s_car_models + 8): the car shadow records (one per machine). */
static CarShadow* s_car_shadows;
/* s_car_disp_num (s_car_models + 0xC) */
static s16 s_car_disp_num;
/* s_car_num: number of machines of the race. */
static s8 s_car_num;
/* s_car_hook: car_set_hook. */
static CarHookFunc s_car_hook;
/* s_car_emblem_ok: the last emblem view was set up (car_emblem_view_setup). */
static u8 s_car_emblem_ok;
/* s_car_story_models (s_car_emblem_ok + 4): 1 in story mode (game mode 9, race kind 6): the story models
 * were loaded (main_rel 0x8E188). */
static s32 s_car_story_models;
/* s_car_crash_gma (s_car_emblem_ok + 8): "init/crashmdl.gma" */
static Gma* s_car_crash_gma;
/* s_car_crash_tpl (s_car_emblem_ok + 0xC): "init/crashmdl.tpl" */
static Tpl* s_car_crash_tpl;
/* g_car_race_info */
CarRaceInfo g_car_race_info;

/* s_car_debug_keys: non-zero: X on the second controller hands the players' machines to the
 * computer and back (car_calc_event, main_rel 0x8D894 / 0x8DAB4). game.c only clears it (main_rel 0x8DBA4).
 * CAR_DEBUG_KEYS_RETURN_ONLY is a port extension for development scripts (see car.h). */
static u8 s_car_debug_keys;
/* s_car_mat_model (s_car_debug_keys + 4): the model whose meshes of colour index SelMachineModel.mat_color the
 * material callback recolours (main_rel 0x8E450 sets it, 0x8E3A4). */
static SelMachineModel* s_car_mat_model;
/* s_car_racing_num, s_car_finished_num (s_car_num + 1, + 2): the machines still racing or finished and the machines
 * that finished (car_rank_update counts them; cars_create starts them at the number of machines and 0). */
static u8 s_car_racing_num;
static u8 s_car_finished_num;
/* s_car_grid_settings: the race set-up the start grid is sorted by (car_set_grid_settings;
 * NULL: by player). */
static GameSettings* s_car_grid_settings;
/* s_car_debug_cpu_car: per controller port the machine the debug keys handed to the computer
 * (main_rel 0x8D894 / 0x8DAB4; 0xFF: none). */
static u8 s_car_debug_cpu_car[PAD_MAX_CONTROLLERS];
/* s_car_debug_cpu_event: per player the "EnemyControlMain" event (event_add id) of the machine
 * main_rel 0x8D894 handed to the computer (car_debug_return_players kills it; -1: none, set by cars_create). */
static s32 s_car_debug_cpu_event[PAD_MAX_CONTROLLERS];
/* s_car_dark_fade (s_car_debug_cpu_event + 0x10): per machine 0..CAR_DARK_FADE_FRAMES: on course 0x28 the ambient
 * light fades out while the machine is in a dark area of the course (car_disp_event). */
static s32 s_car_dark_fade[CAR_RACER_MAX];
/* s_car_flash_timer: per machine the frames the machine still flashes (car_set_glow_color sets 18
 * while the machine has CAR_FLAG_WALL_HIT or CAR_FLAG_CAR_HIT; car_calc_event counts it down to 0;
 * car_flash_timers_clear). */
static s32 s_car_flash_timer[CAR_RACER_MAX];
/* s_car_player_num (s_car_flash_timer + 0x78): number of the players' machines (cars_create). */
static u8 s_car_player_num;
/* s_car_update_func: called with every machine at the end of car_update_event
 * (car_events_init). */
static CarHookFunc s_car_update_func;
/* s_car_settings_func: called with the race set-up by car_update_event (main_rel 0x8B8A4 the
 * first time, then 0x8B9B8). */
static CarSettingsFunc s_car_settings_func;
/* s_car_free_run: the race rules are off this frame (s_car_free_run_request of the last car_update_event): the
 * machines still drive, but car_calc_event sets CAR_FLAG_RESTORE on every machine and car_update_event checks no
 * goal and keeps every machine's energy at 100. */
static s32 s_car_free_run;
/* s_car_free_run_request: car_set_race_rules(0) sets it. */
static s32 s_car_free_run_request;
/* s_car_lod_small: per player: car_model_select_lod found the machine small at model slot 3. */
static u8 s_car_lod_small[CAR_PLAYER_SLOT_NUM];
/* s_car_lod_prefer_up: per player: the screen size lies in the lower half between two slots'
 * sizes; car_model_find_slot_near then prefers the next loaded slot upwards. */
static u8 s_car_lod_prefer_up[CAR_PLAYER_SLOT_NUM];
/* s_car_in_dark (s_car_lod_prefer_up + 0x20): per machine: it is in a course box with flag 0x2000 (a dark area;
 * car_disp_event). */
static s32 s_car_in_dark[CAR_RACER_MAX];
/* s_car_full_alpha (s_car_lod_prefer_up + 0x98): draw every machine opaque (main_rel 0x8DBB0 sets it). */
static u8 s_car_full_alpha;
/* s_car_grid_order (s_car_lod_prefer_up + 0x9C): the machine on each start grid position (car_grid_place_all);
 * car_rank_init / car_rank_update reuse it as the rank of each machine (indexed with the machine). */
static u8 s_car_grid_order[CAR_PLAYER_SLOT_NUM];
/* s_car_grid_pos: the start grid position of each machine (car_grid_place_all); car_rank_init /
 * car_rank_update reuse it as the machine on each rank (car_rank_update sorts the machines in this order first, so
 * equal ones keep their order). */
static u8 s_car_grid_pos[CAR_RACER_MAX];
/* s_car_players_best_rank, s_car_players_worst_rank (s_car_grid_pos + 0x1E, + 0x1F): the best (lowest) and worst
 * rank of the players' machines (car_rank_update; 1 when no player races: the rank of machine 0). */
static u8 s_car_players_best_rank;
static u8 s_car_players_worst_rank;
/* s_car_players_best_racer, s_car_players_worst_racer (s_car_grid_pos + 0x20, + 0x21): the machines with those
 * ranks. */
static u8 s_car_players_best_racer;
static u8 s_car_players_worst_racer;
/* s_car_pair_distance (the dtk object is 0x6E0 bytes: 0x14 bytes after the table are not
 * accessed): per pair of machines a < b (car_pair_index) the distance along the lap from a to b
 * (CarCourse.lap_distance, wrapped into -half..+half a lap; car_rank_update). */
static f32 s_car_pair_distance[CAR_PAIR_NUM];
/* s_car_pair_lateral: per pair of machines a < b the lateral position of b minus that of a. */
static f32 s_car_pair_lateral[CAR_PAIR_NUM];
/* s_car_lod_cost: per machine and model slot the microseconds its draw took (car_models_measure_lod;
 * row i holds the CAR_LOD_SLOT_NUM slots of machine i). port: one more entry than the original's 30 rows, see
 * car_lod_cost. */
static u16 s_car_lod_cost[CAR_RACER_MAX * CAR_LOD_SLOT_NUM + 1];
/* s_car_story_gma, s_car_story_tpl (s_car_story_gma, + 4): the story models "init/storymdl.gma" / ".tpl" (main_rel
 * 0x8E188 loads them, 0x8E1E8 frees them, 0x8E244 draws them with the first machine). */
static Gma* s_car_story_gma;
static Tpl* s_car_story_tpl;

/* ------------------------------------------------------------------------------------------------
 * Helpers that are inlined in the original
 * --------------------------------------------------------------------------------------------- */

/* The share of the arena `size` bytes are, in percent (the load statistics of the models). */
static f32 car_arena_pct(s32 size) {
    u8* hi = OSGetArenaHi();
    u8* lo = OSGetArenaLo();
    return 100.0f * (f32)size / (f32)(u32)(hi - lo);
}

/* The name of model slot `slot` of a machine: "<name>.gma", "<name>_0<slot+1>.gma", slot 4:
 * "<name>_crash.gma". */
static void car_get_gma_name(s16 machine, char* buf, s16 slot, s32 common) {
    car_get_file_name(machine, buf, common);
    if (slot == 0) {
        CAR_NAME_APPEND(buf, ".gma");
    } else if (slot == 4) {
        CAR_NAME_APPEND(buf, "_crash.gma");
    } else {
        CAR_NAME_APPEND(buf, "_0%d.gma", slot + 1);
    }
}

/* The name of a machine's .fmi file. */
static void car_get_fmi_name(s16 machine, char* buf, s32 common) {
    car_get_file_name(machine, buf, common);
    CAR_NAME_APPEND(buf, ".fmi");
}

/* ------------------------------------------------------------------------------------------------
 * Functions
 * --------------------------------------------------------------------------------------------- */

/* Loads the emblem models of a custom machine for the model slots in `mask`: the ones of its base
 * machine (1..3 sets, see CAR_MACHINE_EMBLEM_2/3), or for a machine of parts those of its three parts
 * (sel_static_disp 0x1502BC). */
/* @orig main_rel 0x0007F254 */
CarEmblemSet* car_emblem_load(CustomMachine* custom, s16 mask) {
    s16 count;
    u32 size;
    CarEmblemSet* sets;

    if (custom->id == CAR_MACHINE_EMBLEM_2) {
        count = 2;
    } else if (custom->id == CAR_MACHINE_EMBLEM_3 || custom->id >= SEL_MACHINE_NUM) {
        count = 3;
    } else {
        count = 1;
    }
    if (!(custom->flags & CUSTOM_MACHINE_FLAG_PARTS)) {
        archive_change_dir("vehicle/");
        size = count * sizeof(CarEmblemSet);
        sets = alloc_malloc(g_main_heap, size, "car.c", 469);
        mem_set_fast(sets, 0, size);
        car_emblem_load_models(sets, custom->base_machine, mask);
        archive_change_dir("..");
    } else {
        s16 parts[SEL_PART_NUM] = {0, 0, 0};

        parts[0] = custom->parts[0].part_id;
        parts[1] = custom->parts[1].part_id;
        parts[2] = custom->parts[2].part_id;
        sets = alloc_malloc(g_main_heap, SEL_PART_NUM * sizeof(CarEmblemSet), "car.c", 482);
        mem_set_fast(sets, 0, SEL_PART_NUM * sizeof(CarEmblemSet));
        sel_parts_emblems_load(sets, parts, mask);
    }
    return sets;
}

/* Frees the emblem models of a machine (SelMachineModel.emblem_set). */
/* @orig main_rel 0x0007F3AC */
void car_emblem_free(SelMachineModel* model) {
    if (model == NULL) {
        return;
    }
    if (model->emblem_set == NULL) {
        return;
    }
    if (model->flags & SEL_MACHINE_MODEL_FLAG_PARTS) {
        sel_parts_emblems_free(model->emblem_set);
    } else {
        car_emblem_free_models(model->emblem_set);
    }
    alloc_free(g_main_heap, model->emblem_set, "car.c", 503);
    model->emblem_set = NULL;
}

/* The emblem view of player `index` (NULL: none, or `index` beyond the players). */
/* @orig main_rel 0x0007F428 */
SelCustomView* car_get_emblem_view(u8 index) {
    if (s_car_emblem_views == NULL) {
        return NULL;
    }
    if (index > game_get_player_count()) {
        return NULL;
    }
    return &s_car_emblem_views[index];
}

/* Copies the name of `machine` in `language` (CAR_LANGUAGE_*) to `buf`. */
/* @orig main_rel 0x0007F49C */
char* car_get_display_name(s16 machine, s16 language, char* buf) {
    strcpy(buf, s_car_display_names[machine][language]);
    return buf;
}

/* Copies the file name of `machine` to `buf` (common == 1: the generic "cmn_*" name for the machines
 * that have one). */
/* @orig main_rel 0x0007F518 */
char* car_get_file_name(s16 machine, char* buf, s32 common) {
    /* port: a custom machine (machine 50, game.c game_preload_cup_machines / game_request_racer_machines) has no file
     * name; the console reads past the end of s_car_file_names (into s_car_pose_funcs: a function address, whose code
     * bytes become a name that matches no file, so the "<name>_p.arc.lz" request is skipped by load_request_file).
     * Natively that read would crash: such a machine gets an empty name, which matches no file either. */
    if ((u16)machine >= SEL_MACHINE_NUM) {
        buf[0] = '\0';
    } else {
        strcpy(buf, s_car_file_names[machine]);
    }
    if (common == 1) {
        car_get_common_file_name(machine, buf);
    }
    return buf;
}

/* The texture file name of colour `color` of `machine`: "<name>.tpl", "<name>_cv<color>.tpl",
 * colours 4..7: "<name>_sv<color-4>.tpl". */
/* @orig main_rel 0x0007F58C */
char* car_get_tpl_name(s16 machine, char* buf, u8 color, s32 common) {
    car_get_file_name(machine, buf, common);
    if (color != 0) {
        if (color >= 4) {
            CAR_NAME_APPEND(buf, "_sv%d.tpl", color - 4);
        } else {
            CAR_NAME_APPEND(buf, "_cv%d.tpl", color);
        }
    } else {
        CAR_NAME_APPEND(buf, ".tpl");
    }
    return buf;
}

/* TRUE if something of the model is loaded (a texture, or for a machine of parts the first part's
 * textures). */
static s8 car_model_is_loaded(SelMachineModel* model) {
    s16 i;

    if (model == NULL) {
        return FALSE;
    }
    if ((model->flags & SEL_MACHINE_MODEL_FLAG_PARTS) && model->custom->records[0].tpl != NULL) {
        return TRUE;
    }
    for (i = 0; i < SEL_COLOR_NUM; i++) {
        if (model->tex[i] != NULL) {
            return TRUE;
        }
    }
    return FALSE;
}

/* Frees everything of a machine's display model (textures, models, copies, pilots, part models, emblem
 * models). */
/* @orig main_rel 0x0007F658 */
void car_model_free(SelMachineModel* model) {
    s16 i;

    if (model == NULL) {
        return;
    }
    if (!car_model_is_loaded(model)) {
        return;
    }
    for (i = 0; i < SEL_MACHINE_TPL_COPY_NUM; i++) {
        if (model->tpl_copies[i] != NULL) {
            alloc_free(g_main_heap, model->tpl_copies[i], "car.c", 637);
            model->tpl_copies[i] = NULL;
            model->tpl_copy_sizes[i] = 0;
        }
    }
    for (i = 0; i < SEL_MACHINE_GMA_COPY_NUM; i++) {
        if (model->gma_copies[i] != NULL) {
            alloc_free(g_main_heap, model->gma_copies[i], "car.c", 644);
            model->gma_copies[i] = NULL;
            model->gma_copy_sizes[i] = 0;
        }
    }
    model->car = NULL;
    for (i = 0; i < SEL_COLOR_NUM; i++) {
        if (model->tex[i] != NULL) {
            avload_free_tpl(model->tex[i]);
            model->tex[i] = NULL;
        }
    }
    for (i = 0; i < CAR_GMA_LOAD_NUM; i++) {
        if (model->gmas[i].gma != NULL) {
            avload_free_gma(model->gmas[i].gma);
            model->gmas[i].gma = NULL;
        }
        if (model->gmas[i].part_models != NULL) {
            alloc_free(g_main_heap, model->gmas[i].part_models, "car.c", 656);
            model->gmas[i].part_models = NULL;
        }
    }
    if (model->part_mtxs != NULL) {
        alloc_free(g_main_heap, model->part_mtxs, "car.c", 658);
        model->part_mtxs = NULL;
    }
    /* (the original tests the address of model->drivers, which is never NULL) */
    driver_free_machine(model);
    if ((model->flags & SEL_MACHINE_MODEL_FLAG_PARTS) && model->custom != NULL) {
        sel_machine_disp_unload(model->custom);
    }
    car_emblem_free(model);
    model->flags &= ~SEL_MACHINE_MODEL_FLAG_LOADED;
}

/* Frees everything of a machine's display model (car_model_free); customize.c, interview.c and ghost.c call it. */
/* @orig main_rel 0x0007F934 */
void car_model_unload(SelMachineModel* model) { car_model_free(model); }

/* Frees `count` models and the array (allocated from g_main_heap), and the common machine texture. */
/* @orig main_rel 0x0007F954 */
void car_models_free(SelMachineModel* models, s8 count) {
    s8 i;
    SelMachineModel* model = models;

    for (i = 0; i < count; i++) {
        car_model_free(model);
        model++;
    }
    alloc_free(g_main_heap, models, "car.c", 691);
    if (g_car_common_tpl != NULL) {
        avload_free_tpl(g_car_common_tpl);
        g_car_common_tpl = NULL;
    }
}

/* The same for the SEL_MACHINE_NUM models of all machines. */
/* @orig main_rel 0x0007FA04 */
void car_models_free_all(SelMachineModel* models) {
    s8 i;
    SelMachineModel* model = models;

    for (i = 0; i < SEL_MACHINE_NUM; i++) {
        car_model_free(model);
        model++;
    }
    alloc_free(g_main_heap, models, "car.c", 709);
    if (g_car_common_tpl != NULL) {
        avload_free_tpl(g_car_common_tpl);
        g_car_common_tpl = NULL;
    }
}

/* The size of the files the models of `count` machines are loaded from (textures, models, .fmi). */
/* @orig main_rel 0x0007FAA8 */
u32 car_models_get_file_size(CarModelParams* params, s8 count) {
    char path[32];
    LoadFile file;
    u32 total;
    u32 size;
    s16 machine;
    s32 common;
    s8 i;
    u8 color;
    s16 slot;

    total = 0;
    avfile_change_dir("vehicle/");
    for (i = 0; i < count; i++) {
        size = 0;
        machine = params->machine;
        common = 0;
        if (params->flags & CAR_MODEL_PARAMS_FLAG_COMMON) {
            common = 1;
        }
        car_get_file_name(machine, path, common);
        avfile_change_dir(path);
        for (color = 0; color < CAR_COLOR_BIT_NUM; color++) {
            if (params->color_mask & (1 << color)) {
                car_get_tpl_name(machine, path, color, common);
                if (load_open(path, &file)) {
                    size += load_get_length(&file);
                    load_close(&file);
                }
            }
        }
        for (slot = 0; slot < CAR_GMA_LOAD_NUM; slot++) {
            if (params->gma_mask & (1 << slot)) {
                car_get_gma_name(machine, path, slot, common);
                if (load_open(path, &file)) {
                    size += load_get_length(&file);
                    load_close(&file);
                }
            }
        }
        car_get_fmi_name(machine, path, common);
        if (load_open(path, &file)) {
            size += load_get_length(&file);
            load_close(&file);
        }
        avfile_change_dir("..");
        total += size;
        params++;
    }
    avfile_change_dir("..");
    return total;
}

/* Queues the files of a machine's model that are not in the ARAM cache yet (load.c). */
/* @orig main_rel 0x0007FD7C */
void car_model_preload(CarModelParams* params) {
    char path[32];
    s16 machine;
    s32 common;
    u8 color;
    s16 slot;

    machine = params->machine;
    common = 0;
    if (params->flags & CAR_MODEL_PARAMS_FLAG_COMMON) {
        common = 1;
    }
    car_get_file_name(machine, path, common);
    avfile_change_dir(path);
    for (color = 0; color < CAR_COLOR_BIT_NUM; color++) {
        if (params->color_mask & (1 << color)) {
            car_get_tpl_name(machine, path, color, common);
            if (load_get_aram_addr(path) == (u32)-1) {
                load_request_file(path, LOAD_REQ_FILE);
            }
        }
    }
    for (slot = 0; slot < CAR_GMA_LOAD_NUM; slot++) {
        if (params->gma_mask & (1 << slot)) {
            car_get_gma_name(machine, path, slot, common);
            if (load_get_aram_addr(path) == (u32)-1) {
                load_request_file(path, LOAD_REQ_FILE);
            }
        }
    }
    car_get_fmi_name(machine, path, common);
    if (load_get_aram_addr(path) == (u32)-1) {
        load_request_file(path, LOAD_REQ_FILE);
    }
    avfile_change_dir("..");
}

/* Requests the load of the common machine texture "vehicle/carcmntex.tpl" (title.c). */
/* @orig main_rel 0x0007FFF0 */
void car_preload_common_tex(void) { load_request_file("vehicle/carcmntex.tpl", LOAD_REQ_FILE); }

/* Requests the load of the crash model's two files (game.c, sel.c, title.c). */
/* @orig main_rel 0x0008001C */
void car_preload_crash_model(void) {
    load_request_file("init/crashmdl.tpl", LOAD_REQ_FILE);
    load_request_file("init/crashmdl.gma", LOAD_REQ_FILE);
}

/* The default load parameters of `machine`: model slots 0..3, colour 0. */
/* @orig main_rel 0x00080058 */
void car_model_params_init(s8 machine, CarModelParams* params) {
    CarModelParams tmp;

    mem_set_fast(&tmp, 0, sizeof(tmp));
    tmp.gma_mask = CAR_GMA_MASK_ALL;
    tmp.color_mask = 1;
    mem_copy_fast(params, &tmp, sizeof(tmp));
    params->machine = machine;
}

/* The load parameters of a computer machine: CAR_GMA_MASK_CPU, colour 4 ("_sv0.tpl"). */
/* @orig main_rel 0x000800C4 */
void car_model_params_init_cpu(s16 machine, CarModelParams* params) {
    CarModelParams tmp;

    mem_set_fast(&tmp, 0, sizeof(tmp));
    tmp.gma_mask = car_get_gma_mask(1);
    tmp.color_mask = 0x10;
    mem_copy_fast(params, &tmp, sizeof(tmp));
    params->machine = machine;
}

/* The load parameters of a player's machine: CAR_GMA_MASK_PLAYER, colour 0. */
/* @orig main_rel 0x00080130 */
void car_model_params_init_player(s16 machine, CarModelParams* params) {
    CarModelParams tmp;

    mem_set_fast(&tmp, 0, sizeof(tmp));
    tmp.gma_mask = car_get_gma_mask(0);
    tmp.color_mask = 1;
    mem_copy_fast(params, &tmp, sizeof(tmp));
    params->machine = machine;
}

/* Binds the common machine textures (g_car_common_tpl) to a machine model. */
/* @orig main_rel 0x0008019C */
void car_gma_bind_common_tex(Gma* gma) {
    /* (the original copies the table to the stack first) */
    avload_gma_bind_textures(gma, g_car_common_tpl, s_car_common_tex_remap);
}

/* The generic file name of the machines that have one (used instead of their own with common == 1). */
/* @orig main_rel 0x000801F8 */
void car_get_common_file_name(s16 machine, char* buf) {
    switch (machine) {
        case 0:
            strcpy(buf, "cmn_b");
            break;
        case 1:
            strcpy(buf, "cmn_c");
            break;
        case 6:
            strcpy(buf, "cmn_a");
            break;
    }
}

/* car_model_load_ex without file copies (keep_copies 0); archive.c, profile.c and sel.c call it. */
/* @orig main_rel 0x00080270 */
void car_model_load(CarModelParams* params, SelMachineModel* model) { car_model_load_ex(params, model, 0); }

/* Loads the display model of a machine (from the current directory / archive, normally "vehicle/"): the
 * colours of params->color_mask, the model slots of params->gma_mask and (once) its .fmi file; for a
 * machine of parts the part models (sel_static_disp 0x14D728). keep_copies: archive_load_*_ex keep a
 * copy of each file (SelMachineModel.tpl_copies / gma_copies). */
/* @orig main_rel 0x00080294 */
void car_model_load_ex(CarModelParams* params, SelMachineModel* model, s32 keep_copies) {
    char fmi_path[32];
    char path[32];
    char name[32];
    s32 common;
    s16 machine;
    s16 i;
    s16 j;
    u8 color;
    u8 slot;
    u32 bit;
    s8 n;
    s8 k;
    Tpl* tpl;
    Gma* gma;
    GmaModel** part_models;

    common = 0;
    if (params->flags & CAR_MODEL_PARAMS_FLAG_COMMON) {
        common = 1;
    }
    if (!(model->flags & SEL_MACHINE_MODEL_FLAG_LOADED)) {
        s16 lod[SEL_MACHINE_GMA_NUM] = {50, 30, 20, 4, -1, -1};

        model->player = params->player;
        model->flags |= params->flags & SEL_MACHINE_MODEL_FLAG_PARAMS;
        model->gmas[0].lod_size = lod[0];
        model->gmas[1].lod_size = lod[1];
        model->gmas[2].lod_size = lod[2];
        model->gmas[3].lod_size = lod[3];
        model->gmas[4].lod_size = lod[4];
        model->gmas[5].lod_size = lod[5];
        model->mat_color = -1;
    }

    if (model->flags & SEL_MACHINE_MODEL_FLAG_PARTS) {
        archive_change_dir("..");
        archive_change_dir("vehicle_parts/");
        params->parts.variant_mask = params->gma_mask;
        model->gma_mask = (u8)params->gma_mask;
        sel_machine_disp_load(&params->parts, model->custom);
        model->tex_size = 0;
        model->gma_size = 0;
        for (i = 0; i < SEL_PART_NUM; i++) {
            if (model->custom->records[i].tpl != NULL) {
                model->tex_size += avdisp_get_tpl_size(model->custom->records[i].tpl);
            }
            for (j = 0; j < SEL_MACHINE_GMA_NUM; j++) {
                if ((1 << j) & params->parts.variant_mask) {
                    s_car_gma_size_total += avdisp_get_gma_vtx_size(model->custom->records[i].models[j]);
                }
            }
        }
        s_car_tpl_size_total += model->tex_size;
        model->tex_pct = car_arena_pct(model->tex_size);
        model->gma_pct = car_arena_pct(model->gma_size);
        archive_change_dir("..");
        archive_change_dir("vehicle/");
        for (color = 0; color < CAR_COLOR_BIT_NUM; color++) {
            if ((params->color_mask & (1 << color)) && !(model->flags & SEL_MACHINE_MODEL_FLAG_LOADED)) {
                model->color = color;
            }
        }
        return;
    }

    machine = params->machine;
    if (machine == -1 || machine >= SEL_MACHINE_NUM || machine < 0) {
        return;
    }
    if (g_car_common_tpl == NULL) {
        g_car_common_tpl = archive_load_tpl("carcmntex.tpl");
    }
    if (params->flags & CAR_MODEL_PARAMS_FLAG_COMMON) {
        model->flags |= SEL_MACHINE_MODEL_FLAG_COMMON;
        common = 1;
    }
    car_get_file_name(machine, name, common);
    archive_change_dir(name);

    tpl = NULL; /* port: not initialised in the original (no colour requested: the models get garbage) */
    for (color = 0; color < CAR_COLOR_BIT_NUM; color++) {
        slot = color % SEL_COLOR_NUM;
        if (!(params->color_mask & (1 << color))) {
            continue;
        }
        if (model->tex[slot] != NULL) {
            tpl = model->tex[slot];
            continue;
        }
        if (!(model->flags & SEL_MACHINE_MODEL_FLAG_LOADED)) {
            model->color = color;
        }
        car_get_tpl_name(machine, path, color, common);
        if (keep_copies != 0) {
            tpl = archive_load_tpl_ex(path, &model->tpl_copies[color], &model->tpl_copy_sizes[color]);
        } else {
            model->tpl_copies[color] = NULL;
            tpl = archive_load_tpl(path);
        }
        model->tex_size = avdisp_get_tpl_size(tpl);
        s_car_tpl_size_total += model->tex_size;
        model->tex_pct = car_arena_pct(model->tex_size);
        model->tex[slot] = tpl;
    }

    for (i = 0; i < CAR_GMA_LOAD_NUM; i++) {
        bit = 1 << i;
        if (!(params->gma_mask & bit) || model->gmas[i].gma != NULL) {
            continue;
        }
        model->gma_mask |= bit;
        if (model->gmas[i].gma != NULL) {
            continue;
        }
        car_get_gma_name(machine, path, i, common);
        if (keep_copies != 0) {
            gma = archive_load_model_ex(path, tpl, &model->gma_copies[i], &model->gma_copy_sizes[i]);
        } else {
            model->gma_copies[i] = NULL;
            gma = archive_load_model(path, tpl);
        }
        s_car_gma_size_total += avdisp_get_gma_vtx_size(gma);
        model->gma_size = avdisp_get_gma_vtx_size(gma);
        model->gma_pct = car_arena_pct(model->gma_size);
        n = (s8)gma->model_count;
        part_models = alloc_malloc(g_main_heap, n * sizeof(GmaModel*), "car.c", 1179);
        for (k = 0; k < n; k++) {
            part_models[k] = gma->models[k].model;
        }
        car_gma_bind_common_tex(gma);
        model->machine = (s8)machine;
        model->gmas[i].gma = gma;
        model->gmas[i].part_models = part_models;
    }

    if (!(model->flags & SEL_MACHINE_MODEL_FLAG_LOADED)) {
        car_get_fmi_name(machine, fmi_path, common);
        /* port: the file is converted into the native MachineFmi (the original reads its bytes,
         * archive_read_file(fmi_path, model->fmi, SEL_MACHINE_FMI_SIZE)) */
        fmi_file_read(fmi_path, &model->fmi);
    }
    if (model->fmi.part_num != 0 && model->part_mtxs == NULL) {
        model->part_mtxs = alloc_malloc(g_main_heap, model->fmi.part_num * SEL_MACHINE_FMI_RECORD_SIZE, "car.c", 1216);
    }
    archive_change_dir("..");
    model->flags |= SEL_MACHINE_MODEL_FLAG_LOADED;
}

/* Loads the models of `count` machines (car_model_load_ex) from "vehicle/", with the common machine
 * texture. */
/* @orig main_rel 0x00080C18 */
void car_models_load(SelMachineModel* models, CarModelParams* params, s8 count) {
    s8 i;

    archive_change_dir("vehicle/");
    if (g_car_common_tpl == NULL) {
        g_car_common_tpl = archive_load_tpl("carcmntex.tpl");
    }
    for (i = 0; i < count; i++) {
        if (models == NULL) {
            break;
        }
        car_model_load_ex(params, models, 0);
        models++;
        params++;
    }
    archive_change_dir("..");
}

/* Loads the model of `machine` from its archive ("vehicle/<name>_e.arc.lz" for a computer machine,
 * "_p.arc.lz" for a player's) into `model`; returns the archive slot (-1: no model given). */
/* @orig main_rel 0x00080CC4 */
s16 car_model_load_from_archive(s16 machine, s32 cpu, s32 common, SelMachineModel* model) {
    CarModelParams params;
    char name[32];
    char path[40];
    s16 archive;

    if (model == NULL) {
        return -1;
    }
    if (cpu != 0) {
        car_model_params_init_cpu(machine, &params);
        car_get_file_name(machine, name, common);
        sprintf(path, "vehicle/%s_e.arc.lz", name);
    } else {
        car_model_params_init_player(machine, &params);
        car_get_file_name(machine, name, common);
        sprintf(path, "vehicle/%s_p.arc.lz", name);
    }
    archive = (s16)archive_alloc(path);
    if (g_car_common_tpl == NULL) {
        archive_change_dir("vehicle/");
        g_car_common_tpl = archive_load_tpl("carcmntex.tpl");
        archive_change_dir("..");
    }
    archive_set_enabled(1);
    archive_change_dir("vehicle/");
    car_model_load_ex(&params, model, 0);
    archive_change_dir("..");
    archive_set_enabled(0);
    return archive;
}

/* Frees a model loaded by car_model_load_from_archive, its archive and the common machine texture. */
/* @orig main_rel 0x00080F1C */
void car_model_free_archive(s16 archive, SelMachineModel* model) {
    car_model_free(model);
    if (archive != -1) {
        ArchiveFreeARC(archive);
    }
    if (g_car_common_tpl != NULL) {
        avload_free_tpl(g_car_common_tpl);
        g_car_common_tpl = NULL;
    }
}

/* Loads the emblem models of `machine` for the model slots in `mask` into `set` (slots already loaded
 * are kept). */
/* @orig main_rel 0x00080F80 */
void car_emblem_load_models(CarEmblemSet* set, s16 machine, s16 mask) {
    char name[64];
    char path[64];
    s16 i;
    CarEmblemModel* emb = set->models;

    strcpy(name, s_car_file_names[machine]);
    archive_change_dir(name);
    for (i = 0; i < CAR_EMBLEM_MODEL_NUM; i++) {
        if ((mask & (1 << i)) && emb->gma == NULL) {
            if (i != 0) {
                strcpy(name, s_car_file_names[machine]);
                sprintf(path, "%s_0%demb.tpl", name, i + 1);
            } else {
                strcpy(name, s_car_file_names[machine]);
                sprintf(path, "%s_emb.tpl", name);
            }
            emb->tpl = archive_load_tpl(path);
            if (i != 0) {
                strcpy(name, s_car_file_names[machine]);
                sprintf(path, "%s_0%demb.gma", name, i + 1);
            } else {
                strcpy(name, s_car_file_names[machine]);
                sprintf(path, "%s_emb.gma", name);
            }
            emb->gma = archive_load_model(path, emb->tpl);
        }
        emb++;
    }
    archive_change_dir("..");
}

/* Frees the emblem models of `set`. */
/* @orig main_rel 0x000810E4 */
void car_emblem_free_models(CarEmblemSet* set) {
    s16 i;
    CarEmblemModel* emb = set->models;

    for (i = 0; i < CAR_EMBLEM_MODEL_NUM; i++) {
        if (emb->tpl != NULL) {
            avload_free_tpl(emb->tpl);
            emb->tpl = NULL;
        }
        if (emb->gma != NULL) {
            avload_free_gma(emb->gma);
            emb->gma = NULL;
        }
        emb++;
    }
}

/* Changes the colour of a machine's model from `cur` to `color` (both in the same group of four): the
 * texture of the new colour is loaded from the disc into the TPL of the current one, which moves to the
 * new colour's slot. Nothing happens if the new colour's slot holds a texture already. */
/* @orig main_rel 0x00081164 */
void car_model_change_color(SelMachineModel* model, s16 cur, s16 color) {
    char path[64];
    s32 common;
    s16 cur_slot;
    s16 new_slot;
    Tpl* tpl;
    void* src;
    void* dst;

    if (model->flags & SEL_MACHINE_MODEL_FLAG_PARTS) {
        model->color = color;
        return;
    }
    if (cur == color) {
        return;
    }
    if (cur / SEL_COLOR_NUM != color / SEL_COLOR_NUM) {
        return;
    }
    cur_slot = cur % SEL_COLOR_NUM;
    new_slot = color % SEL_COLOR_NUM;
    if (model->tex[cur_slot] == NULL) {
        return;
    }
    if (model->tex[new_slot] != NULL) {
        return;
    }
    avfile_change_dir("vehicle/");
    common = 0;
    if (model->flags & SEL_MACHINE_MODEL_FLAG_COMMON) {
        common = 1;
    }
    car_get_file_name(model->machine, path, common);
    avfile_change_dir(path);
    car_get_tpl_name(model->machine, path, (u8)color, common);
    tpl = mdlload_tpl(path);
    avfile_change_dir("../..");
    model->tex_size = avdisp_get_tpl_size(tpl);
    src = avload_tpl_get_tex_data(tpl->file, 0);
    dst = avload_tpl_get_tex_data(model->tex[cur_slot]->file, 0);
    /* port: the texels are replaced in place; the renderer's texture cache re-hashes the texel data of
     * the textures it uses once per frame and decodes them again when they changed */
    mem_copy_fast(dst, src, model->tex_size);
    avload_free_tpl(tpl);
    model->tex[new_slot] = model->tex[cur_slot];
    model->tex[cur_slot] = NULL;
    model->color = color;
}

/* car_model_change_color with the colours given as bits (1 << colour). */
/* @orig main_rel 0x00081408 */
void car_model_change_color_bits(SelMachineModel* model, u8 cur_bit, u8 color_bit) {
    s16 i;
    s16 cur = 0;   /* port: not initialised in the original when the bit is not found */
    s16 color = 0; /* port: likewise */

    for (i = 0; i < CAR_COLOR_BIT_NUM; i++) {
        u8 bit = (u8)(1 << i);
        if (bit == cur_bit) {
            cur = i;
        }
        if (bit == color_bit) {
            color = i;
        }
    }
    car_model_change_color(model, cur, color);
}

/* The number of models of model slot `slot` (-1: not loaded). */
/* @orig main_rel 0x000816E8 */
s8 car_model_get_part_count(SelMachineModel* model, s8 slot) {
    if (model == NULL || model->gmas[slot].gma == NULL) {
        return -1;
    }
    return (s8)model->gmas[slot].gma->model_count;
}

/* The model slots to load (CarModelParams.gma_mask) for a kind of machine: 0 a player's, 1 and 2 a
 * computer's, 3 all (-1: unknown kind). */
/* @orig main_rel 0x0008171C */
s32 car_get_gma_mask(s32 kind) {
    switch (kind) {
        case 0:
            return CAR_GMA_MASK_PLAYER;
        case 1:
            return CAR_GMA_MASK_CPU;
        case 2:
            return CAR_GMA_MASK_CPU;
        case 3:
            return CAR_GMA_MASK_ALL;
        default:
            return -1;
    }
}

/* Sets the machine hook (s_car_hook); game.c installs game_car_hook with it. */
/* @orig main_rel 0x0008176C */
void car_set_hook(CarHookFunc func) { s_car_hook = func; }

/* Holds every machine in place (CAR_FLAG_HELD; game.c: on the start grid of a race without a rolling start). */
/* @orig main_rel 0x00081778 */
void car_hold_all(void) {
    s32 i;

    for (i = 0; i < s_car_num; i++) {
        s_cars[i].flags |= CAR_FLAG_HELD;
    }
}

/* Lets every machine go (clears CAR_FLAG_HELD; game.c when the race starts, winning.c). */
/* @orig main_rel 0x000817C0 */
void car_release_all(void) {
    s32 i;

    for (i = 0; i < s_car_num; i++) {
        s_cars[i].flags &= ~CAR_FLAG_HELD;
    }
}

/* Copies the player of each controller port (-1: none) to `out` (PAD_MAX_CONTROLLERS bytes). */
/* @orig main_rel 0x00081808 */
void car_get_port_players(s8* out) { mem_copy_fast(out, s_car_port_players, sizeof(s_car_port_players)); }

/* Records `player` as the player of controller port `port` (-1: none) and of `slot`. */
/* @orig main_rel 0x00081834 */
void car_set_player(u8 player, s8 port, s8 slot) {
    if (port != -1) {
        s_car_port_players[port] = player;
    }
    s_car_slot_players[slot] = player;
}

/* qsort order of CarModelParams: the computer machines first, then by machine id. */
/* @orig main_rel 0x00081860 */
static int car_params_compare(const void* a_, const void* b_) {
    const CarModelParams* a = a_;
    const CarModelParams* b = b_;
    u32 a_player = a->flags & CAR_MODEL_PARAMS_FLAG_PLAYER;

    if (a_player != 0 && !(b->flags & CAR_MODEL_PARAMS_FLAG_PLAYER)) {
        return 1;
    }
    if ((b->flags & CAR_MODEL_PARAMS_FLAG_PLAYER) && a_player == 0) {
        return -1;
    }
    return a->machine - b->machine;
}

/* qsort order of SelMachineModel: by player. */
/* @orig main_rel 0x000818AC */
static int car_model_compare_player(const void* a_, const void* b_) {
    const SelMachineModel* a = a_;
    const SelMachineModel* b = b_;

    return a->player - b->player;
}

/* Loads the models of the race's machines into s_car_models (sorted: computer machines first, by machine
 * id). from_archives: each machine from its archive, the computer machines with their small models and
 * colour 4, the players' with colour 0; then each gets the colour asked for. Else from "vehicle/" as
 * given. */
/* @orig main_rel 0x000818BC */
void car_models_load_race(CarModelParams* params, u32 count, s32 from_archives) {
    /* sorted: the parameters as asked for; load: the same with the masks the archives are loaded with (both
     * sorted alike). */
    CarModelParams sorted[SEL_MACHINE_NUM];
    CarModelParams load[SEL_MACHINE_NUM];
    char name[32];
    char path[32];
    s16 player_num = 0;
    s16 cpu_num;
    s16 disp;
    s16 i;
    s32 common;
    u8 color;
    SelMachineModel* model;

    /* Not from archives: the sorted parameters are loaded from "vehicle/" as given. */
    if (from_archives == 0) {
        mem_copy_fast(sorted, params, count * sizeof(CarModelParams));
        msl_qsort(sorted, count, sizeof(CarModelParams), car_params_compare);
        disp = 0;
        /* A machine of parts gets its part models record (s_car_disps) first. */
        for (i = 0; (u32)i < count; i++) {
            if (sorted[i].flags & CAR_MODEL_PARAMS_FLAG_PARTS) {
                s_car_models[i].custom = &s_car_disps[disp];
                disp++;
                s_car_models[i].machine = (s8)sorted[i].machine;
                s_car_models[i].flags |= SEL_MACHINE_MODEL_FLAG_PARTS;
            }
        }
        car_models_load(s_car_models, sorted, (s8)count);
        return;
    }

    /* From archives: the load copy asks for the computer machines' model slots and colour bit 0x10, for a
     * player's machine the player slots and colour bit 1. */
    mem_copy_fast(sorted, params, count * sizeof(CarModelParams));
    mem_copy_fast(load, params, count * sizeof(CarModelParams));
    for (i = 0; (u32)i < count; i++) {
        load[i].gma_mask = CAR_GMA_MASK_CPU;
        load[i].color_mask = 0x10;
        if (load[i].flags & CAR_MODEL_PARAMS_FLAG_PLAYER) {
            load[i].gma_mask = CAR_GMA_MASK_PLAYER;
            player_num++;
            load[i].color_mask = 1;
        }
    }
    cpu_num = (s16)(count - player_num);
    msl_qsort(sorted, count, sizeof(CarModelParams), car_params_compare);
    msl_qsort(load, count, sizeof(CarModelParams), car_params_compare);
    disp = 0;
    for (i = 0; (u32)i < count; i++) {
        if (load[i].flags & CAR_MODEL_PARAMS_FLAG_PARTS) {
            s_car_models[i].custom = &s_car_disps[disp];
            disp++;
            s_car_models[i].machine = (s8)sorted[i].machine;
            s_car_models[i].flags |= SEL_MACHINE_MODEL_FLAG_PARTS;
        }
    }
    /* The common machine texture is loaded once. */
    archive_change_dir("vehicle/");
    if (g_car_common_tpl == NULL) {
        g_car_common_tpl = archive_load_tpl("carcmntex.tpl");
    }
    archive_change_dir("..");

    /* the computer machines */
    /* Their archives ("vehicle/<name>_e.arc.lz"); a machine of parts has none. */
    for (i = 0; i < cpu_num; i++) {
        if (!(load[i].flags & CAR_MODEL_PARAMS_FLAG_PARTS)) {
            common = 0;
            if (load[i].flags & CAR_MODEL_PARAMS_FLAG_COMMON) {
                common = 1;
            }
            car_get_file_name(load[i].machine, name, common);
            sprintf(path, "vehicle/%s_e.arc.lz", name);
            s_car_models[i].archive = archive_alloc(path);
        }
    }
    /* Each is loaded from its archive, a machine of parts from "vehicle/". */
    for (i = 0; i < cpu_num; i++) {
        model = &s_car_models[i];
        if (model->flags & SEL_MACHINE_MODEL_FLAG_PARTS) {
            archive_change_dir("vehicle/");
            car_model_load_ex(&load[i], model, 0);
            archive_change_dir("..");
        } else {
            archive_set_enabled(1);
            archive_set_disc_fallback(1);
            ArchiveSetCurrent(model->archive);
            archive_change_dir("vehicle/");
            if (model == NULL) {
                break;
            }
            car_model_load_ex(&load[i], model, 0);
            archive_change_dir("..");
            archive_set_enabled(0);
            archive_set_disc_fallback(0);
        }
    }
    /* Then the colour asked for, unless it is the one loaded (bit 0x10). */
    for (i = 0; i < cpu_num; i++) {
        if (sorted[i].color_mask != 0x10) {
            car_model_change_color_bits(&s_car_models[i], 0x10, sorted[i].color_mask);
        }
    }

    /* the players' machines */
    /* Their archives ("vehicle/<name>_p.arc.lz"). */
    for (i = cpu_num; (u32)i < count; i++) {
        common = 0;
        if (!(load[i].flags & CAR_MODEL_PARAMS_FLAG_PARTS)) {
            if (load[i].flags & CAR_MODEL_PARAMS_FLAG_COMMON) {
                common = 1;
            }
            car_get_file_name(load[i].machine, name, common);
            sprintf(path, "vehicle/%s_p.arc.lz", name);
            s_car_models[i].archive = archive_alloc(path);
        }
    }
    for (i = cpu_num; (u32)i < count; i++) {
        model = &s_car_models[i];
        if (model->flags & SEL_MACHINE_MODEL_FLAG_PARTS) {
            archive_change_dir("vehicle/");
            car_model_load_ex(&load[i], model, 0);
            archive_change_dir("..");
        } else {
            archive_set_enabled(1);
            archive_set_disc_fallback(1);
            ArchiveSetCurrent(model->archive);
            archive_change_dir("vehicle/");
            if (model == NULL) {
                break;
            }
            car_model_load_ex(&load[i], model, 0);
            archive_change_dir("..");
            archive_set_enabled(0);
            archive_set_disc_fallback(0);
        }
    }
    /* Then the colour asked for: bits 1..3 replace bit 0, bits 5..7 replace bit 4 (bits 0 and 4 change nothing). */
    for (i = cpu_num; (u32)i < count; i++) {
        color = sorted[i].color_mask;
        if (color & 0x0E) {
            car_model_change_color_bits(&s_car_models[i], 0x01, color);
        } else if (color & 0xE0) {
            car_model_change_color_bits(&s_car_models[i], 0x10, color);
        }
    }
}

/* Event function of the "EmbProjectionDummyObjPutMain" event. port: emblem_draw_view takes the view
 * (bg_cas.h), the event functions a void pointer. */
static void car_emblem_draw_view_event(void* view) { emblem_draw_view(view); }

/* Sets up the models of a race: loads the models of `count` machines (at most CAR_RACER_MAX;
 * car_models_load_race), binds them to the machines (s_cars), the effects and car shadows of each machine,
 * the emblem views of the modes that show emblems, and adds the shadow events to `calc_list` /
 * `draw_list` and the "CarDisp" event of each model to `draw_list`. Does nothing if the models exist. */
/* @orig main_rel 0x00082724 */
void car_models_create(EventList* calc_list, EventList* draw_list, CarModelParams* params, u32 count,
                       s32 from_archives) {
    Effect effect;
    u32 i;
    u32 player_num = 0;
    s16 mode;
    BOOL setup;
    Car* car;
    CarShadow* shadow;
    SelMachineModel* model;

    s_car_emblem_ok = 0;
    if (g_game_mode == MD_STORY && g_race_mode.kind == 6) {
        s_car_story_models = 1;
        car_story_models_load();
    } else {
        s_car_story_models = 0;
    }
    if (s_car_crash_tpl == NULL) {
        s_car_crash_tpl = archive_load_tpl("init/crashmdl.tpl");
        s_car_crash_gma = archive_load_model("init/crashmdl.gma", s_car_crash_tpl);
    }
    if (count > CAR_RACER_MAX) {
        count = CAR_RACER_MAX;
    }
    if (s_car_models != NULL || s_car_shadows != NULL) {
        return;
    }
    s_car_tpl_size_total = 0;
    s_car_gma_size_total = 0;
    (void)s_car_tpl_size_total; /* port: never read by the game (debug statistics); silences -Wunused-but-set-global */
    (void)s_car_gma_size_total;
    s_car_models = alloc_calloc(g_main_heap, count * sizeof(SelMachineModel), "car.c", 1953);
    for (i = 0; i < count; i++) {
        s_car_models[i].archive = -1;
    }
    s_car_disp_num = 0;
    for (i = 0; i < count; i++) {
        if (params[i].flags & CAR_MODEL_PARAMS_FLAG_PARTS) {
            s_car_disp_num++;
        }
    }
    if (s_car_disp_num != 0) {
        s_car_disps = alloc_calloc(g_main_heap, s_car_disp_num * sizeof(SelMachineDisp), "car.c", 1962);
    }
    car_models_load_race(params, count, from_archives);
    msl_qsort(s_car_models, count, sizeof(SelMachineModel), car_model_compare_player);

    car = s_cars;
    model = s_car_models;
    for (i = 0; i < count; i++) {
        model->car = car;
        if (model->flags & SEL_MACHINE_MODEL_FLAG_PARTS) {
            /* (the booster part's .fmi file) */
            burner_create_car(car, &model->custom->records[2].fmi);
        } else {
            burner_create_car(car, &model->fmi);
        }
        mem_set_fast(&effect, 0, sizeof(effect));
        effect.car_index = (s16)i;
        effect.kind = EFFECT_KIND_CAR;
        effect.owner_or_work = car;
        effect_spawn(&effect);
        car++;
        model++;
    }
    s_car_shadows = alloc_calloc(g_main_heap, count * sizeof(CarShadow), "car.c", 1996);
    car_shadows_init(s_car_shadows, s_car_num);
    driver_create_all(s_car_models, count);
    driver_load_colors(s_car_models, count);
    car = s_cars;
    for (i = 0; i < count; i++) {
        if (car->player != -1) {
            player_num++;
        }
        car++;
    }

    if (g_game_mode == MD_GAME || g_game_mode == MD_WINNING) {
        /* one emblem view in the single-player modes, one per player otherwise */
        if (g_race_setup.mode == RACE_SETUP_MODE_GRAND_PRIX || g_race_setup.mode == RACE_SETUP_MODE_PRACTICE ||
            g_race_setup.mode == RACE_SETUP_MODE_TIME_ATTACK) {
            s_car_emblem_views = alloc_malloc(g_main_heap, sizeof(SelCustomView), "car.c", 2018);
            emblem_views_init(s_car_emblem_views, 1);
        } else {
            s_car_emblem_views = alloc_malloc(g_main_heap, 4 * sizeof(SelCustomView), "car.c", 2023);
            emblem_views_init(s_car_emblem_views, 4);
        }
        emblem_reset_frames();
    } else if (g_game_mode == MD_REPLAY) {
        s_car_emblem_views = alloc_malloc(g_main_heap, sizeof(SelCustomView), "car.c", 2030);
        emblem_views_init(s_car_emblem_views, 1);
        emblem_reset_frames();
    }

    car = s_cars;
    shadow = s_car_shadows;
    model = s_car_models;
    for (i = 0; i < count; i++) {
        event_set_list(calc_list);
        event_add("CarShadowCalc", car_shadow_calc, shadow, 22);
        event_set_list(draw_list);
        car_shadow_bind(shadow, car, model);
        event_add("CarShadowPreRend", car_shadow_prerender, shadow, 0);
        event_add("CarDisp", car_disp_event, model, 17);
        mode = g_game_mode;
        if (mode != MD_TITLE && (mode == MD_GAME || mode == MD_WINNING || mode == MD_REPLAY)) {
            if (mode == MD_WINNING) {
                setup = i == g_car_race_info.main_player_rank || (g_car_race_info.main_player_rank >= 3 && count == 1);
            } else {
                setup = mode == MD_REPLAY || i < 4;
            }
            if (setup) {
                car_emblem_view_setup(draw_list, (u8)i, model, s_car_emblem_views, (u8)player_num);
            }
        }
        car++;
        shadow++;
        model++;
    }
}

/* Sets up the emblem view of racer `index` (its model `model`) in `views`: finds the custom machine whose
 * emblems it shows (game mode 2: the player's, 0xE: g_car_race_info's, 0xC: the one of the customize
 * mode if it is this machine), loads the emblem models and adds the "EmbProjectionDummyObjPutMain" event
 * to `list`. */
/* @orig main_rel 0x00082C70 */
void car_emblem_view_setup(EventList* list, u8 index, SelMachineModel* model, SelCustomView* views, u8 player_num) {
    CustomMachine* custom = NULL;
    SelCustomView* view;
    u8 slot;
    s16 mask;
    u8 ok;

    /* With RACE_SETUP_FLAG_AX only the main player's machine gets a view. */
    if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
        slot = (u8)car_get_main_player();
        if (index != slot) {
            return;
        }
    } else {
        slot = (u8)model->car->player;
    }
    /* Choose the custom machine for this mode. */
    if (g_game_mode == MD_GAME) {
        if (slot == 0xFF) {
            return;
        }
        custom = game_get_custom_machines() + slot;
    } else if (g_game_mode == MD_WINNING) {
        if (g_car_race_info.main_player_rank >= 3) {
            custom = g_car_race_info.entries[g_car_race_info.main_player_rank].custom;
        } else {
            custom = g_car_race_info.entries[index].custom;
        }
        if (custom == NULL) {
            return;
        }
        slot = 0;
    } else if (g_game_mode == MD_REPLAY) {
        slot = 0;
        player_num = 1;
        custom = game_get_custom_machines();
        if (custom->flags & CUSTOM_MACHINE_FLAG_VALID) {
            if (custom->flags & CUSTOM_MACHINE_FLAG_PARTS) {
                if (model->machine != custom->id) {
                    return;
                }
            } else if (model->machine != custom->base_machine) {
                return;
            }
        }
    }
    /* No emblems: nothing to set up. */
    if (custom->emblem_count == 0) {
        return;
    }

    /* Fill the view record for this slot. */
    view = &views[slot];
    view->skip_draw = NULL;
    view->draw_depth = emblem_draw_depth_model;
    view->draw_part = emblem_draw_racer;
    view->is_ready = emblem_view_is_ready_race;
    view->proj_num = 4;
    view->model = model;
    view->unk_00008 = 1.0f;
    view->flags = SEL_CUSTOM_VIEW_FLAG_ONE_PLAYER;
    /* Pick the model slot and emblem mask for this mode. */
    if (g_game_mode == MD_WINNING) {
        model->model_slot = 1;
        mask = 2;
        view->flags = 0x20000000;
    } else if (player_num == 1) {
        model->model_slot = 0;
        mask = 5;
    } else {
        model->model_slot = 1;
        mask = 6;
    }
    /* Load the emblem models and, if ready, add the projection event. */
    model->emblem_set = car_emblem_load(custom, mask);
    if (model->emblem_set == NULL) {
        return;
    }
    ok = (u8)emblem_view_setup(custom, view);
    if (ok) {
        event_set_list(list);
        emblem_show();
        event_add("EmbProjectionDummyObjPutMain", car_emblem_draw_view_event, view, 18);
    }
    s_car_emblem_ok = ok;
}

/* The parameter record of machine `machine` in `out`: a copy of its cardata.lz record, or for a custom machine
 * (ids >= SEL_MACHINE_NUM) the record sel_static_disp.c makes of the parts of the custom machine of player
 * `port` (game.c's custom machines, main_rel 0x36AD0). NULL for a custom machine without a player (-1). */
/* @orig main_rel 0x00082EDC */
CarParam* car_get_param(s16 port, s16 machine, CarParam* out) {
    CustomMachine* custom;

    if (machine < SEL_MACHINE_NUM) {
        /* port: the console copies the record from its read-only page-table mapping at 0x23800000 */
        *out = g_car_machine_params[machine];
    } else {
        if (port == -1) {
            return NULL;
        }
        custom = game_get_custom_machines() + port;
        sel_get_parts_param(custom->parts[0].part_id, custom->parts[1].part_id, custom->parts[2].part_id, out);
    }
    return out;
}

/* Creates the `count` machines of a race (s_cars) from their model parameters: the per-machine records,
 * the parameters (stcoli.c main_rel 0x2277C), the name of a custom machine, the controller port of each
 * player's machine (s_car_port_players / s_car_slot_players, set by car_set_player), the "CarCalc" event of
 * each machine in `calc_list` and for the computer machines their driving state and "EnemyControlMain"
 * event. `draw_list` is not used. */
/* @orig main_rel 0x00083070 */
Car* cars_create(EventList* calc_list, EventList* draw_list, CarModelParams* params, u32 count) {
    CarParam param;
    char name[0x20];
    s8 ports[PAD_MAX_CONTROLLERS];
    CustomMachine* customs;
    CustomMachine* custom;
    Car* car;
    u32 i;
    s32 j;
    s16 port;

    (void)draw_list;
    s_car_grid_settings = NULL;
    s_car_num = (s8)count;
    for (j = 0; j < PAD_MAX_CONTROLLERS; j++) {
        s_car_debug_cpu_car[j] = 0xFF;
    }
    s_cars = alloc_malloc(g_main_heap, count * sizeof(Car), "car.c", 2268);
    lcmem_fill(s_cars, 0, count * sizeof(Car));
    s_car_racing_num = (u8)s_car_num;
    s_car_finished_num = 0;
    for (j = 0; j < PAD_MAX_CONTROLLERS; j++) {
        s_car_debug_cpu_event[j] = -1;
        s_car_dark_fade[j] = 0;
    }

    car = s_cars;
    for (i = 0; i < count; i++) {
        s_car_flash_timer[car->index] = 0; /* (index is still 0 here: the record was cleared above) */
        for (j = 0; j < (s32)ARRAY_COUNT(car->track_queries); j++) {
            car->track_queries[j] = alloc_malloc(g_main_heap, sizeof(CarTrackQuery), "car.c", 2286);
        }
        car->curve_cache = alloc_malloc(g_main_heap, sizeof(CarCurveCache), "car.c", 2287);
        car->course = alloc_malloc(g_main_heap, sizeof(CarCourse), "car.c", 2288);
        customs = game_get_custom_machines();

        /* the player (controller port) whose racer this is (0 when none) */
        port = 0;
        mem_copy_fast(ports, s_car_port_players, sizeof(ports));
        for (j = 0; j < PAD_MAX_CONTROLLERS; j++) {
            if (ports[j] == (s32)i) {
                ports[j] = -1;
                port = (s16)j;
            }
        }
        car_get_param(port, params->machine, &param);
        coli_car_init(car, &param);
        if (params->machine >= SEL_MACHINE_NUM) {
            custom = &customs[port];
            strncpy(car->name,
                    sel_get_parts_machine_name(custom->parts[0].part_id, custom->parts[1].part_id, custom->parts[2].part_id, name, 0),
                    sizeof(car->name) - 1);
            car->name[sizeof(car->name) - 1] = '\0';
        }
        for (j = 0; j < PAD_MAX_CONTROLLERS; j++) {
            if (s_car_port_players[j] == (s32)i) {
                s_car_port_players[j] = -1;
                car->player = (s8)j;
                s_car_port_racers[j] = (s8)i;
            }
            if (s_car_slot_players[j] == (s32)i) {
                s_car_slot_players[j] = -1;
                car->camera_index = (s8)j;
            }
        }
        car->index = (s16)i;
        car->machine = params->machine;

        event_set_list(calc_list);
        event_set_group(1);
        event_add("CarCalc", car_calc_event, car, 7);
        event_clear_group();
        if (car->player == -1) {
            car->flags |= CAR_FLAG_CPU | CAR_FLAG_NOT_PLAYER;
            car->cpu = alloc_malloc(g_main_heap, sizeof(CarCpu), "car.c", 2329);
            car->cpu->heap = g_main_heap;
            car->cpu_takeover = 0;
            enemy_car_init(car);
            event_set_group(1);
            event_add("EnemyControlMain", enemy_control_main, car, 3);
            event_clear_group();
        } else {
            car->flags &= ~(CAR_FLAG_CPU | CAR_FLAG_NOT_PLAYER);
            car->cpu = NULL;
            s_car_player_num++;
        }
        params++;
        car++;
    }
    car_set_race_rules(1);
    s_car_hook = NULL;
    s_car_update_func = NULL;
    DCFlushRange(s_cars, (u32)((s32)s_car_num * (s32)sizeof(Car)));
    enemy_ctrl_set_active(0);
    return s_cars;
}

/* Adds the "CarUpdate" event (car_update_event with the race set-up `settings`) to `list`; `update_func` is
 * called with every machine at its end. */
/* @orig main_rel 0x000835E0 */
void car_events_init(GameSettings* settings, EventList* list, CarHookFunc update_func) {
    event_set_list(list);
    s_car_update_func = update_func;
    event_set_group(1);
    event_add("CarUpdate", car_update_event, settings, 9);
    s_car_settings_func = car_rank_init;
    event_clear_group();
}

/* Turns the race rules off (0: s_car_free_run, see there; nothing passes 0 in this version) or on (1: cars_create);
 * s_car_free_run follows s_car_free_run_request at the end of every car_update_event. */
/* @orig main_rel 0x0008365C */
void car_set_race_rules(s32 on) {
    s32 free_run;

    if (on) {
        s_car_free_run_request = 0;
        free_run = 0;
    } else {
        s_car_free_run_request = 1;
        free_run = 1;
    }
    s_car_free_run = free_run;
}

/* Reads the strafe input of a player's machine as a ramp (+-0.12 per frame up to +-1, decaying by 0.9 when
 * released) and detects a second tap in the same direction within the tap window (a side attack). Both strafe
 * sides with the steering moved quickly is a spin attack; braking sets CAR_FLAG_BRAKE. */
/* @orig main_rel 0x00083694 */
void car_input_strafe_ramp(Car* car) {
    f32 strafe = g_pad_control_f[car->player].strafe;
    u32 dir;
    u8 tap;

    /* (the two thresholds are double constants in the original: 0.5 and (double)0.2f) */
    if ((g_pad_control[car->player].flags & PAD_CONTROL_STRAFE_BOTH) && fabsf(car->input_steer) > 0.5f &&
        fabsf(car->input_steer - car->prev_input_steer) > 0.2f) {
        car->flags |= CAR_FLAG_SPIN_ATTACK;
    }
    if (strafe > 0.1f) {
        car->input_strafe += 0.12f;
        if (car->input_strafe > 1.0f) {
            car->input_strafe = 1.0f;
        }
    } else if (strafe < -0.1f) {
        car->input_strafe -= 0.12f;
        if (car->input_strafe < -1.0f) {
            car->input_strafe = -1.0f;
        }
    } else {
        car->input_strafe *= 0.9f;
    }

    dir = 0;
    if (strafe < -0.1f) {
        dir |= CAR_STRAFE_TAP_LEFT;
    }
    if (strafe > 0.1f) {
        dir |= CAR_STRAFE_TAP_RIGHT;
    }
    if (dir == CAR_STRAFE_TAP_LEFT || dir == CAR_STRAFE_TAP_RIGHT) {
        tap = car->strafe_tap;
        if ((tap & CAR_STRAFE_TAP_DIR_MASK) == dir) {
            if ((tap & CAR_STRAFE_TAP_COUNT_MASK) < 9) {
                car->flags |= CAR_FLAG_SIDE_ATTACK;
                if (strafe > 0.0f) {
                    car->side_attack_dir = 1;
                } else {
                    car->side_attack_dir = -1;
                }
                car->side_attack = 0.49f * strafe;
            } else {
                car->strafe_tap = (u8)(dir | CAR_STRAFE_TAP_WINDOW);
            }
        } else {
            car->strafe_tap = (u8)(dir | CAR_STRAFE_TAP_WINDOW);
        }
    }
    if (car->input_brake > 0.1f && car->brake_frames < 30) {
        car->flags |= CAR_FLAG_BRAKE;
    }
    car->flags2 |= CAR_FLAG2_STRAFE_RAMP;
}

/* Clears the controls of a machine. */
static inline void car_input_clear(Car* car) {
    car->input_steer = 0.0f;
    car->input_pitch = 0.0f;
    car->input_accel = 0.0f;
    car->input_brake = 0.0f;
    car->input_strafe = 0.0f;
}

/* The strafe input read directly (control mode 1, and 2/3 without g_car_strafe_ramp); the steering is
 * squared (keeping its sign). The same code three times in the original. */
static inline void car_input_strafe_direct(Car* car) {
    car->input_strafe = g_pad_control_f[car->player].strafe; /* OOB-1 */
    car->input_steer = car->input_steer * fabsf(car->input_steer);
    if (g_pad_control[car->player].flags & PAD_CONTROL_STRAFE_BOTH) { /* OOB-2 */
        car->flags |= CAR_FLAG_BRAKE;
    }
    car->flags2 &= ~CAR_FLAG2_STRAFE_RAMP;
}

/* "CarCalc" event of a machine (cars_create): its controls of the frame (the player's PadControlF, the
 * computer's through enemy_ctrl.c main_rel 0xC6ED4, none with CAR_FLAG_NO_INPUT), side and spin attack
 * requests, then the machine hook (car_set_hook), stcoli.c main_rel 0x236CC and car_update_effect_point. */
/* @orig main_rel 0x00083858 */
void car_calc_event(void* arg) {
    Car* car = arg;
    s8 player;

    car->side_attack_dir = 0;
    car->side_attack = 0.0f;
    if (car->flags & CAR_FLAG_NO_INPUT) {
        car_input_clear(car);
    } else if (car->flags & CAR_FLAG_CPU) {
        enemy_car_apply_input(car);
        if (s_car_debug_keys != 0 && (g_pad_buttons[1].pressed & PAD_BUTTON_X)) {
            car_debug_return_players();
        }
    } else {
        player = car->player;
        if (player == -1) {
            car_input_clear(car);
        } else {
            /* port: not with CAR_DEBUG_KEYS_RETURN_ONLY (the original tests s_car_debug_keys != 0) */
            if (s_car_debug_keys != 0 && s_car_debug_keys != CAR_DEBUG_KEYS_RETURN_ONLY &&
                (g_pad_buttons[1].pressed & PAD_BUTTON_X)) {
                car_hand_to_cpu(car);
            }
            car->input_steer = g_pad_control_f[player].steer;
            car->input_pitch = g_pad_control_f[player].pitch;
            car->input_accel = g_pad_control_f[player].accel;
            car->input_brake = g_pad_control_f[player].brake;
            /* (the steering thresholds are double constants in the original: (double)0.8f and (double)0.2f) */
            if ((g_pad_control[player].flags & PAD_CONTROL_ACTION_X) && fabsf(car->input_steer) > 0.8f) {
                car->flags |= CAR_FLAG_SIDE_ATTACK;
                car->side_attack = 0.4f * car->input_steer;
                if (car->input_steer > 0.0f) {
                    car->side_attack_dir = 1;
                } else {
                    car->side_attack_dir = -1;
                }
            }
            if (!(car->flags & CAR_FLAG_HELD) && car->drive_frames > 60 &&
                (g_pad_control[player].flags & PAD_CONTROL_ACTION_Z) && fabsf(car->input_steer) > 0.2f) {
                car->flags |= CAR_FLAG_SPIN_ATTACK;
            }
            if (g_pad_control_pressed[player] & PAD_CONTROL_ACCEL_FULL) {
                car->flags |= CAR_FLAG_ACCEL_PRESSED;
            }
            if (g_pad_control_pressed[player] & PAD_CONTROL_ACTION_Y) {
                car->flags |= CAR_FLAG_ACTION_Y;
            }
            switch (car->control_mode) {
            case 1:
                car_input_strafe_direct(car);
                break;
            case 2:
            case 3:
                if (g_car_strafe_ramp[car->player] != 0) {
                    car_input_strafe_ramp(car);
                } else {
                    car_input_strafe_direct(car);
                }
                break;
            case 4:
                car_input_strafe_ramp(car);
                break;
            default:
                car_input_clear(car);
                break;
            }
        }
    }
    if (s_car_free_run != 0) {
        car->flags |= CAR_FLAG_RESTORE;
    }
    if (s_car_hook != NULL) {
        s_car_hook(car);
    }
    coli_car_update(car);
    car_update_effect_point(car);
    if (s_car_flash_timer[car->index] != 0) {
        s_car_flash_timer[car->index]--;
    }
}

/* Car.effect_point = the point (0, 0.5, 0.5) of the machine (its orientation at its position) in world space. */
/* @orig main_rel 0x00083CB0 */
void car_update_effect_point(Car* car) {
    Vec point = {0.0f, 0.5f, 0.5f};
    MtxPtr mtxa = mathutil_scratch()->mtxa;

    mathutil_mtxA_sq_from_mtx(car->orientation);
    mtxa[0][3] = car->pos.x;
    mtxa[1][3] = car->pos.y;
    mtxa[2][3] = car->pos.z;
    mathutil_mtxA_tf_point(&point, &car->effect_point);
}

/* The first model of model slot `slot` of a machine (of the first part for a machine of parts). */
static inline GmaModel* car_model_get_slot_model(SelMachineModel* model, s8 slot) {
    if (model->flags & SEL_MACHINE_MODEL_FLAG_PARTS) {
        return ((Gma*)model->custom->records[0].models[slot])->models[0].model;
    }
    return model->gmas[slot].part_models[0];
}

/* Picks the model slot (level of detail) to draw a race machine with: its size on the screen (the bounding
 * sphere of the first loaded slot's model, times `scale`, seen from the current camera) against the slots'
 * sizes (SelMachineGma.lod_size, the first slot it is larger than; slot 3 counts only while the machine faces
 * the camera). CAR_LOD_NONE when the machine is not on the screen, -1 without a model. Updates the per-player
 * hints s_car_lod_small / s_car_lod_prefer_up. */
/* @orig main_rel 0x00083D28 */
s8 car_model_select_lod(SelMachineModel* model, f32 scale) {
    u8 skipped;
    f32 view_height;
    f32 view_width;
    Vec view_pos;
    GmaModel* gm;
    f32 ref_size;
    f32 size;
    f32 slot_size;
    s8 first;
    s8 facing;
    s8 result = -1;
    s8 i;

    /* Find the first loaded model slot and its model; bail out if none is loaded. */
    first = car_model_find_slot(model, 1, 0, &skipped);
    gm = car_model_get_slot_model(model, first);
    if (gm == NULL) {
        return -1;
    }
    /* Outside the view frustum: CAR_LOD_NONE. Not in front of the camera (view z above -FLT_EPSILON): the first
     * loaded slot. */
    ref_size = 2.0f * gm->radius * scale;
    mathutil_mtxA_from_mtxB_mult_mtx(model->car->body_mtx);
    if (view_frustum_test_sphere(&gm->center, gm->radius) == 0) {
        return CAR_LOD_NONE;
    }
    mathutil_mtxA_tf_point(&gm->center, &view_pos);
    if (view_pos.z > -FLT_EPSILON) {
        return first;
    }
    /* Measure the machine's size on the screen. */
    size = -view_pos.z * prog_get_tan_half_fovy();
    facing = car_is_facing_camera(model->car);
    s_car_lod_small[model->player] = 0;
    size = 240.0f * ref_size / size;
    if (camera_get_current_view_size(&view_width, &view_height) != 0) {
        size *= view_height;
    }
    if (prog_is_wide_screen()) {
        size *= 0.75f;
    }

    /* Pick the first slot whose lod_size is smaller than the screen size. */
    for (i = 0; i < SEL_MACHINE_GMA_NUM; i++) {
        slot_size = (f32)model->gmas[i].lod_size;
        if (i == 3) {
            if (!facing) {
                slot_size = 2.0f;
            } else if (size < s_car_lod_near_size) {
                s_car_lod_small[model->player] = 1;
            }
        }
        if (size > slot_size) {
            if (i > 0) {
                if (size / ((f32)model->gmas[i - 1].lod_size + slot_size) > 0.5f) {
                    s_car_lod_prefer_up[model->player] = 0;
                } else {
                    s_car_lod_prefer_up[model->player] = 1;
                }
            } else {
                s_car_lod_prefer_up[model->player] = 1;
            }
            if (i == 4) {
                i = CAR_LOD_NONE;
            }
            result = i;
            break;
        }
        if (slot_size < 0.0f) {
            result = i;
            break;
        }
    }
    /* A machine without accelerator input does not get CAR_LOD_NONE from the size test: it gets slot 4. */
    if (result == CAR_LOD_NONE && model->car != NULL && 0.0f == model->car->input_accel) {
        s_car_lod_small[model->player] = 0;
        result--;
    }
    return result;
}

/* The size of model slot `slot` of a race machine on the screen (as car_model_select_lod measures it, with
 * `scale`): -1 without a model, 1000 when the machine is not in front of the camera. `custom`: take the model
 * of the first part (a machine of parts). */
/* @orig main_rel 0x00084038 */
f32 car_model_get_screen_size(SelMachineModel* model, s16 slot, u8 custom, f32 scale) {
    Vec view_pos;
    GmaModel* gm;
    f32 tan_half_fovy;

    if (custom) {
        /* port: the console takes the part's Gma.model_data (the base of the model data, which starts with the
         * first model's header); natively that is the first model of the model table */
        gm = ((Gma*)model->custom->records[0].models[slot])->models[0].model;
    } else {
        gm = model->gmas[slot].part_models[0];
    }
    if (gm == NULL) {
        return -1.0f;
    }
    mathutil_mtxA_from_mtxB_mult_mtx(model->car->body_mtx);
    mathutil_mtxA_tf_point(&gm->center, &view_pos);
    if (view_pos.z > -FLT_EPSILON) {
        return 1000.0f;
    }
    tan_half_fovy = prog_get_tan_half_fovy();
    return 240.0f * (2.0f * gm->radius * scale) / (-view_pos.z * tan_half_fovy);
}

/* The first model slot from `slot` on (dir 1: upwards, -1: downwards; slots 0..4) that the machine loaded
 * (SelMachineModel.gma_mask), -1 if none; `*skipped` counts the slots passed. Slot 5 is returned as is, other
 * slots out of range clamped to 0..5. */
/* @orig main_rel 0x00084124 */
s8 car_model_find_slot(SelMachineModel* model, s8 dir, s8 slot, u8* skipped) {
    *skipped = 0;
    if (slot == CAR_LOD_NONE) {
        return slot;
    }
    if (slot < 0 || slot > 5) {
        if (slot < 0) {
            return 0;
        }
        return slot > 5 ? 5 : slot;
    }
    if (dir == 1) {
        while (slot < 5) {
            if (model->gma_mask & (1 << slot)) {
                return slot;
            }
            slot++;
            (*skipped)++;
        }
    } else if (dir == -1) {
        while (slot > -1) {
            if (model->gma_mask & (1 << slot)) {
                return slot;
            }
            slot--;
            (*skipped)++;
        }
    }
    return -1;
}

/* The loaded model slot nearest to `slot`: the nearer of the next loaded slot upwards and downwards (on a tie
 * upwards while s_car_lod_prefer_up says so, else downwards), 3 if none is loaded. */
/* @orig main_rel 0x0008421C */
s8 car_model_find_slot_near(SelMachineModel* model, s8 slot) {
    u8 up_skipped;
    u8 down_skipped;
    s8 up = car_model_find_slot(model, 1, slot, &up_skipped);
    s8 down = car_model_find_slot(model, -1, slot, &down_skipped);

    if (up == -1 && down == -1) {
        return 3;
    }
    if (up == -1) {
        return down;
    }
    if (down == -1) {
        return up;
    }
    if ((s8)up_skipped > (s8)down_skipped) {
        return up;
    }
    if ((s8)up_skipped < (s8)down_skipped) {
        return down;
    }
    if (s_car_lod_prefer_up[model->player] == 1) {
        return up;
    }
    return down;
}

/* The alpha a race machine is drawn with (main_rel 0x86A2C), 1 without a machine. */
/* @orig main_rel 0x000843BC */
f32 car_model_get_alpha(SelMachineModel* model) {
    if (model == NULL) {
        return 1.0f;
    }
    if (model->car == NULL) {
        return 1.0f;
    }
    return car_get_alpha(model->car);
}

/* The model slot to draw a race machine with (car_model_select_lod with scale 0.5, moved to a loaded slot). */
/* @orig main_rel 0x00084408 */
s8 car_model_get_lod(SelMachineModel* model) {
    if (model->car == NULL) {
        (void)car_model_find_slot_near(model, 3); /* (the result is not used) */
    }
    return car_model_find_slot_near(model, car_model_select_lod(model, 0.5f));
}

/* Whether the camera of the current screen looks at the front of the machine: the angle between the camera's
 * view direction and the machine's forward axis (-z of its transform) is below about 37 degrees. */
/* @orig main_rel 0x00084644 */
s8 car_is_facing_camera(Car* car) {
    Vec forward_local = {0.0f, 0.0f, -1.0f};
    Vec forward_pos;
    Vec forward;
    Vec view;
    Vec at;
    Vec eye;
    u8 screen;

    screen = camera_get_current_view(); /* (the original passes the machine; the function takes no argument) */
    camera_get_eye(screen, &eye);
    camera_get_at(screen, &at);
    view.x = at.x - eye.x;
    view.y = at.y - eye.y;
    view.z = at.z - eye.z;
    mathutil_mtxA_from_mtx(car->body_mtx);
    mathutil_mtxA_tf_point(&forward_local, &forward_pos);
    forward.x = forward_pos.x - car->pos.x;
    forward.y = forward_pos.y - car->pos.y;
    forward.z = forward_pos.z - car->pos.z;
    return mathutil_vec_dot_normalized_safe(&view, &forward) > 0.8f;
}

/* The custom machine of a race machine (machine ids from 50 on: game.c's custom machine id - 50), NULL for the
 * other machines. */
/* @orig main_rel 0x0008472C */
CustomMachine* car_get_custom_machine(Car* car) {
    s16 index = -1;

    if (car->machine >= SEL_MACHINE_NUM) {
        index = (s16)(car->machine - CAR_CUSTOM_MACHINE_BASE);
    }
    if (index == -1) {
        return NULL;
    }
    return game_get_custom_machines() + index;
}

/* The machine the debug keys handed to the computer for controller port `port` (0xFF: none). */
/* @orig main_rel 0x00084794 */
u8 car_get_debug_cpu_car(s16 port) { return s_car_debug_cpu_car[port]; }

/* The crash model (index into "init/crashmdl.gma", which has `count` models) of a machine. */
/* @orig main_rel 0x000847A8 */
s16 car_get_crash_model_index(s16 machine, s16 count) {
    s16 index = 0;

    /* The crash model of each machine id (0 for an id not listed). */
    switch (machine) {
    case 0:
    case 12:
    case 19:
    case 20:
        index = 0;
        break;
    case 1:
    case 3:
    case 6:
    case 7:
    case 9:
    case 13:
    case 14:
    case 15:
    case 17:
    case 30:
        index = 1;
        break;
    case 8:
    case 28:
    case 31:
        index = 2;
        break;
    case 2:
    case 4:
    case 5:
    case 10:
    case 11:
    case 16:
    case 18:
    case 23:
    case 37:
        index = 3;
        break;
    case 22:
    case 24:
    case 38:
        index = 4;
        break;
    case 21:
        index = 5;
        break;
    case 26:
    case 27:
        index = 6;
        break;
    case 29:
        index = 7;
        break;
    case 32:
        index = 8;
        break;
    case 25:
    case 33:
        index = 9;
        break;
    case 34:
        index = 10;
        break;
    case 35:
        index = 11;
        break;
    case 36:
        index = 12;
        break;
    case 39:
        index = 13;
        break;
    case 40:
        index = 14;
        break;
    }
    /* Keep the index inside the model list. */
    return (s16)(index % count);
}

/* The ambient colour of the course's venue (the first light of its "GameCalcLight" list). */
static inline GXColor car_get_venue_ambient(s16 course) {
    return (*g_bg_game_light_lists[g_course_venue[course]])->amb_color;
}

/* t clamped to 0..1 (compared as double in the original; the same result). */
static inline f32 car_clamp01(f32 t) {
    if (t < 0.0f) {
        return 0.0f;
    }
    if (t > 1.0f) {
        return 1.0f;
    }
    return t;
}

/* port: ultrawide pictures (docs/WIDESCREEN.md; not in the original). A race machine the game does not draw because
 * the game's view frustum does not see it (its model slot is CAR_LOD_NONE) but which is inside the widened picture:
 * drawn like car_disp_event draws it, with the model slot car_model_select_lod would pick from its size on the screen,
 * but without anything car_disp_event changes besides the picture (the slot choice hints, the pilot animation, the
 * dark-area fade) and without its shadow. Nothing at factor 1, nothing for a machine the game left out for its
 * draw-time budget (in the game's view). */
static void car_port_disp_display_only(SelMachineModel* model) {
    Car* car = model->car;
    GmaModel* gm;
    GXColor post_add;
    Vec view_pos;
    f32 alpha;
    f32 size;
    f32 slot_size;
    f32 view_height;
    f32 view_width;
    s16 saved;
    s16 crash;
    s8 first;
    s8 slot;
    s8 i;
    u8 skipped;

    if (prog_port_wide_factor() == 1.0f || car == NULL || (model->flags & SEL_MACHINE_MODEL_FLAG_HIDDEN)) {
        return;
    }
    first = car_model_find_slot(model, 1, 0, &skipped);
    gm = car_model_get_slot_model(model, first);
    if (gm == NULL) {
        return;
    }
    mathutil_mtxA_from_mtxB_mult_mtx(car->body_mtx);
    if (view_frustum_test_sphere(&gm->center, gm->radius) != 0 ||
        view_frustum_test_sphere_display(&gm->center, gm->radius) == 0) {
        return;
    }
    /* the size on the screen as car_model_select_lod measures it (scale 0.5) */
    mathutil_mtxA_tf_point(&gm->center, &view_pos);
    slot = first;
    if (!(view_pos.z > -FLT_EPSILON)) {
        size = 240.0f * (2.0f * gm->radius * 0.5f) / (-view_pos.z * prog_get_tan_half_fovy());
        if (camera_get_current_view_size(&view_width, &view_height) != 0) {
            size *= view_height;
        }
        if (prog_is_wide_screen()) {
            size *= 0.75f;
        }
        slot = CAR_LOD_NONE;
        for (i = 0; i < SEL_MACHINE_GMA_NUM; i++) {
            slot_size = (f32)model->gmas[i].lod_size;
            if (i == 3 && !car_is_facing_camera(car)) {
                slot_size = 2.0f;
            }
            if (size > slot_size || slot_size < 0.0f) {
                slot = i;
                break;
            }
        }
        if (slot == 4) {
            slot = CAR_LOD_NONE;
        }
    }
    if (slot == CAR_LOD_NONE) {
        return; /* too small on the screen (as the game decides) */
    }
    slot = car_model_find_slot_near(model, slot);
    if (slot < 0 || slot >= CAR_LOD_NONE) {
        return;
    }
    gm = car_model_get_slot_model(model, slot);
    if (gm == NULL) {
        return;
    }
    alpha = s_car_full_alpha != 0 ? 1.0f : car_get_alpha(car);
    if (0.0f == alpha) {
        return;
    }
    /* the drawing reads the slot from the model: lent for the draw, given back after it */
    saved = model->model_slot;
    model->model_slot = slot;
    GXPortInterpObject(0x10000u + (u32)car->index,
                       car->body_mtx); /* the frame interpolation's tag, as car_disp_event */
    mathutil_mtxA_from_mtxB_mult_mtx(car->body_mtx);
    objput_set_dst_alpha(1, 0xFF);
    if (!(model->flags & SEL_MACHINE_MODEL_FLAG_WRECK) && 1.0f == alpha) {
        driver_draw_machine(model, 0);
    }
    machine_color_set_custom(car_get_custom_machine(car));
    car_set_glow_color(model->car);
    if (model->flags & SEL_MACHINE_MODEL_FLAG_NO_POST_ADD) {
        post_add = (GXColor){0, 0, 0, 0};
        objput_set_color_add(&post_add);
    }
    if (model->flags & SEL_MACHINE_MODEL_FLAG_WRECK) {
        gxutil_load_mtxa();
        crash = car_get_crash_model_index(model->machine, (s16)s_car_crash_gma->model_count);
        objput_draw_model_sorted(s_car_crash_gma->models[crash].model);
    } else {
        car_model_draw(model, slot, model, 1, (u8)model->color, alpha);
    }
    post_add = (GXColor){0, 0, 0, 0};
    objput_set_color_add(&post_add);
    objput_set_dst_alpha(0, 0);
    GXPortInterpObjectEnd();
    model->model_slot = saved;
}

/* port: the frame interpolation's tag of a machine's shadow (docs/FRAMERATE.md "Tags (0.2.0)"; not in the original,
 * nothing changes in the game): the shadow lies on the ground under the machine (CarShadow.mtx, the machine flattened
 * onto the ground plane), so it moves as that ground point moves, not with the machine: in a jump the machine rises
 * and the shadow stays on the ground. Its own identity (machine `car`, key the shadow): the machine's rotation
 * (Car.body_mtx) at the shadow's ground point (the translation of its matrix; a flattened matrix has no inverse);
 * until car_disp_event's GXPortInterpObjectEnd. Nothing while interpolation is off (fixed 60: GXPortInterpActive). */
static void car_port_interp_shadow_tag(const Car* car, const CarShadow* shadow) {
    Mtx world;
    s32 r;

    if (!GXPortInterpActive()) {
        return;
    }
    for (r = 0; r < 3; r++) {
        world[r][0] = car->body_mtx[r][0];
        world[r][1] = car->body_mtx[r][1];
        world[r][2] = car->body_mtx[r][2];
        world[r][3] = shadow->mtx[r][3];
    }
    GXPortInterpObjectEx(0x10000u + (u32)car->index, shadow, world, NULL, 0);
}

/* "CarDisp" event of a race machine's model (car_models_create): picks the ambient light (dark areas of the
 * course: 1/100 of the venue's, on course 0x28 fading out over CAR_DARK_FADE_FRAMES), draws the machine with
 * its model slot (SelMachineModel.model_slot) and alpha (main_rel 0x86A2C), its pilot (driver.c), the crash model
 * of a destroyed machine, and its shadow (shadowmap.c). */
/* @orig main_rel 0x00084860 */
void car_disp_event(void* arg) {
    SelMachineModel* model = arg;
    Car* car = model->car;
    GmaModel* gm;
    GXColor amb;
    GXColor shadow_color;
    GXColor post_add;
    f32 alpha;
    f32 fade;
    s32 in_dark;
    s16 course;
    s16 crash;
    s8 slot;

    if (model->flags & SEL_MACHINE_MODEL_FLAG_HIDDEN) {
        return;
    }
    slot = (s8)model->model_slot;
    if (slot == CAR_LOD_NONE) {
        /* port: ultrawide (docs/WIDESCREEN.md): a machine outside the game's view may be in the widened picture */
        car_port_disp_display_only(model);
        return;
    }
    gm = car_model_get_slot_model(model, slot);
    if (gm == NULL) {
        OSReport("No LOD\n");
        return;
    }

    in_dark = 0;
    if (g_coli_course != NULL && coli_course_box_flags(&car->pos, 0x2000) != 0) {
        in_dark = 1;
    }
    s_car_in_dark[car->index] = in_dark;
    if (s_car_in_dark[car->index] != 0) {
        course = stage_get_course();
        amb = car_get_venue_ambient(course);
        if (course == CAR_DARK_FADE_COURSE) {
            if (s_car_dark_fade[car->index] < CAR_DARK_FADE_FRAMES) {
                s_car_dark_fade[car->index]++;
            }
            fade = 1.0f - car_clamp01((f32)s_car_dark_fade[car->index] / (f32)CAR_DARK_FADE_FRAMES);
            amb.r = (u8)(s32)((f32)amb.r * fade);
            amb.g = (u8)(s32)((f32)amb.g * fade);
            amb.b = (u8)(s32)((f32)amb.b * fade);
        } else {
            amb.r = (u8)(s32)((f32)amb.r * 0.01f);
            amb.g = (u8)(s32)((f32)amb.g * 0.01f);
            amb.b = (u8)(s32)((f32)amb.b * 0.01f);
        }
        objput_set_ambient((f32)amb.r / 255.0f, (f32)amb.g / 255.0f, (f32)amb.b / 255.0f);
    } else {
        course = stage_get_course();
        if (course == CAR_DARK_FADE_COURSE && s_car_dark_fade[car->index] > 0) {
            s_car_dark_fade[car->index]--;
            fade = 1.0f - car_clamp01((f32)s_car_dark_fade[car->index] / (f32)CAR_DARK_FADE_FRAMES);
            amb = car_get_venue_ambient(course);
            amb.r = (u8)(s32)((f32)amb.r * fade);
            amb.g = (u8)(s32)((f32)amb.g * fade);
            amb.b = (u8)(s32)((f32)amb.b * fade);
            objput_set_ambient((f32)amb.r / 255.0f, (f32)amb.g / 255.0f, (f32)amb.b / 255.0f);
        }
    }

    if (s_car_full_alpha != 0) {
        alpha = 1.0f;
    } else {
        alpha = car_get_alpha(car);
    }
    if (s_car_story_models != 0 && car->index == 0 && !(car->flags & CAR_FLAG_NO_INPUT)) {
        /* port: the story models on the machine move with its tag (below; docs/FRAMERATE.md "Tags (0.2.0)") */
        GXPortInterpObjectEx(0x10000u + (u32)car->index, NULL, car->body_mtx, NULL, 0);
        car_story_models_draw(car->body_mtx);
    }
    /* port: the frame interpolation's tag of the machine (docs/FRAMERATE.md; nothing changes in the game) */
    GXPortInterpObject(0x10000u + (u32)car->index, car->body_mtx);
    if (0.0f != alpha) {
        mathutil_mtxA_from_mtxB_mult_mtx(car->body_mtx);
        if (view_frustum_test_sphere(&gm->center, gm->radius) != 0) {
            objput_set_dst_alpha(1, 0xFF);
            if (!(model->flags & SEL_MACHINE_MODEL_FLAG_WRECK) && 1.0f == alpha) {
                if (game_is_race_over() == 0) {
                    driver_update_machine(model);
                }
                driver_draw_machine(model, 0);
            }
            machine_color_set_custom(car_get_custom_machine(car));
            car_set_glow_color(model->car);
            if (model->flags & SEL_MACHINE_MODEL_FLAG_NO_POST_ADD) {
                post_add = (GXColor){0, 0, 0, 0};
                objput_set_color_add(&post_add);
            }
            if (model->flags & SEL_MACHINE_MODEL_FLAG_WRECK) {
                /* destroyed: the crash model */
                gxutil_load_mtxa();
                crash = car_get_crash_model_index(model->machine, (s16)s_car_crash_gma->model_count);
                objput_draw_model_sorted(s_car_crash_gma->models[crash].model);
            } else {
                if (prog_always_false((u8)car->index)) {
                    slot = car_model_find_slot_near(model, 2);
                }
                car_model_draw(model, slot, model, 1, (u8)model->color, alpha);
            }
            post_add = (GXColor){0, 0, 0, 0};
            objput_set_color_add(&post_add);
            objput_set_dst_alpha(0, 0);
        }
        if (!(model->flags & SEL_MACHINE_MODEL_FLAG_WRECK)) {
            shadow_color.r = 0;
            shadow_color.g = 0;
            shadow_color.b = 0;
            shadow_color.a = (u8)(s32)(128.0f * alpha);
            car_port_interp_shadow_tag(car, &s_car_shadows[car->index]); /* port: frame interpolation */
            car_shadow_draw(&s_car_shadows[car->index], &shadow_color);
        }
    }
    GXPortInterpObjectEnd(); /* port: (above) */
    if (s_car_in_dark[car->index] != 0) {
        /* back to the venue's ambient light */
        amb = car_get_venue_ambient(course);
        objput_set_ambient((f32)amb.r / 255.0f, (f32)amb.g / 255.0f, (f32)amb.b / 255.0f);
    }
}

/* "CarUpdate" event (car_events_init) with the race set-up: the collisions between the machines (stcoli.c,
 * effect_car.c main_rel 0x68B6C), the per-machine course updates, the goal check of the machines that have
 * driven GameSettings.laps laps (not while s_car_free_run is set), the positions of the players' machines and of
 * the leading computer machine in GameSettings.car_pos, then s_car_update_func of every machine. */
/* @orig main_rel 0x000850C4 */
void car_update_event(void* arg) {
    GameSettings* settings = arg;
    MtxPtr mtxa;
    SelMachineModel* model_a;
    SelMachineModel* model_b;
    Car* car;
    u32 i;
    u32 j;
    s32 slot;
    s32 goal_ok;
    u8 best;
    u8 no_goal = 0;
    u32 was_updating = 0;

    if (settings != NULL) {
        /* (the original reads the flags before testing the pointer) */
        was_updating = (settings->flags >> 21) & 1; /* GAME_SETTINGS_FLAG_CAR_UPDATE */
        if (settings->flags & GAME_SETTINGS_FLAG_NO_CARS) {
            settings = NULL;
        } else if (!(settings->flags & GAME_SETTINGS_FLAG_RACE_RUNNING) ||
                   (settings->flags & GAME_SETTINGS_FLAG_CAR_UPDATE)) {
            no_goal = 1;
            settings->flags |= GAME_SETTINGS_FLAG_CAR_UPDATE;
        }
    }

    /* collisions between the machines */
    for (i = 0; i < (u32)(s32)s_car_num; i++) {
        for (j = i + 1; j < (u32)(s32)s_car_num; j++) {
            if (coli_car_collide_cars(&s_cars[i], &s_cars[j]) != 0) {
                model_a = car_model_get((s8)s_cars[i].index);
                model_b = car_model_get((s8)s_cars[j].index);
                if (model_a->flags & SEL_MACHINE_MODEL_FLAG_WRECK) {
                    coli_car_fall_off(&s_cars[i]);
                }
                if (model_b->flags & SEL_MACHINE_MODEL_FLAG_WRECK) {
                    coli_car_fall_off(&s_cars[j]);
                }
                effect_car_collide((s8)i, (s8)j);
            }
        }
    }

    car = s_cars;
    mtxa = mathutil_scratch()->mtxa;
    for (i = 0; i < (u32)(s32)s_car_num; i++) {
        if (car->flags2 & CAR_FLAG2_PHYSICS_RAN) {
            mathutil_mtxA_from_mtx(car->orientation);
            mtxa[0][3] = car->pos.x;
            mtxa[1][3] = car->pos.y;
            mtxa[2][3] = car->pos.z;
            coli_car_wall_response(car);
        }
        car++;
    }
    car = s_cars;
    for (i = 0; i < (u32)(s32)s_car_num; i++) {
        coli_car_post_update(car);
        car++;
    }
    car = s_cars;
    for (i = 0; i < (u32)(s32)s_car_num; i++) {
        car_course_update(car, 0, settings);
        car++;
    }

    if (!no_goal && s_car_free_run == 0) {
        car = s_cars;
        for (i = 0; i < (u32)(s32)s_car_num; i++) {
            if (!(car->flags & (CAR_FLAG_OUT_OF_RACE | CAR_FLAG_FINISHED)) && settings != NULL) {
                goal_ok = 0;
                if (s_car_free_run == 0 && !(settings->flags & GAME_SETTINGS_FLAG_NO_GOAL)) {
                    goal_ok = 1;
                }
                if (car->course->laps_done >= (s32)settings->laps && goal_ok) {
                    coli_car_goal_score(car);
                }
            }
            car++;
        }
    } else {
        car = s_cars;
        for (i = 0; i < (u32)(s32)s_car_num; i++) {
            car->energy = 100.0f;
            car++;
        }
    }

    if (settings != NULL) {
        s_car_settings_func(settings);
        s_car_settings_func = car_rank_update;
        settings->car_pos_mask = 0;
        best = (u8)s_car_num;
        car = s_cars;
        for (i = 0; i < (u32)(s32)s_car_num; i++) {
            slot = -1;
            if (!(car->flags & CAR_FLAG_NON_RACER)) {
                if (i < game_get_player_count()) {
                    slot = (s32)i;
                } else if (car->course->rank < best) {
                    slot = 4;
                    best = car->course->rank;
                }
                if (slot != -1) {
                    settings->car_pos_mask |= (u8)(1 << slot);
                    settings->car_pos[slot] = car->pos;
                }
            }
            car++;
        }
    }

    if (s_car_update_func != NULL) {
        car = s_cars;
        for (i = 0; i < (u32)(s32)s_car_num; i++) {
            s_car_update_func(car);
            car++;
        }
    }
    s_car_free_run = s_car_free_run_request != 0;
    if (settings != NULL && was_updating == 0) {
        settings->flags &= ~GAME_SETTINGS_FLAG_CAR_UPDATE;
    }
}

/* Frees the machines of the race: the driving states of the computer machines (with the heap they were
 * allocated from current), the per-machine records and the array; clears the player assignments. */
/* @orig main_rel 0x000854D4 */
void cars_free(void) {
    Car* car;
    s32 prev_heap;
    u32 i;
    u32 j;

    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        s_car_port_players[i] = -1;
        s_car_slot_players[i] = -1;
        s_car_port_racers[i] = -1;
    }
    car = s_cars;
    for (i = 0; i < (u32)(s32)s_car_num; i++) {
        if (car->cpu != NULL) {
            prev_heap = heap_set_current(car->cpu->heap);
            alloc_free(g_main_heap, car->cpu, "car.c", 3538);
            car->cpu = NULL;
            heap_set_current(prev_heap);
        }
        for (j = 0; j < ARRAY_COUNT(car->track_queries); j++) {
            if (car->track_queries[j] != NULL) {
                alloc_free(g_main_heap, car->track_queries[j], "car.c", 3545);
                car->track_queries[j] = NULL;
            }
        }
        if (car->curve_cache != NULL) {
            alloc_free(g_main_heap, car->curve_cache, "car.c", 3551);
            car->curve_cache = NULL;
        }
        if (car->course != NULL) {
            alloc_free(g_main_heap, car->course, "car.c", 3556);
            car->course = NULL;
        }
        car++;
    }
    get_line_release();
    alloc_free(g_main_heap, s_cars, "car.c", 3563);
    s_cars = NULL;
    s_car_num = 0;
    s_car_player_num = 0;
    (void)s_car_player_num; /* port: never read by the game; silences -Wunused-but-set-global */
}

/* Frees the race's models (car_models_create): the car shadows, the machines' archives and models, the part
 * models of the custom machines, the machine effects, the crash model, the story models and the emblem views. */
/* @orig main_rel 0x00085688 */
void car_models_destroy(void) {
    s16 i;

    car_shadows_free(s_car_shadows, s_car_num);
    alloc_free(g_main_heap, s_car_shadows, "car.c", 3578);
    for (i = 0; i < s_car_num; i++) {
        if (s_car_models[i].archive != -1) {
            ArchiveFreeARC(s_car_models[i].archive);
            s_car_models[i].archive = -1;
        }
    }
    car_models_free(s_car_models, s_car_num); /* (inlined in the original) */
    if (s_car_disps != NULL) {
        alloc_free(g_main_heap, s_car_disps, "car.c", 3583);
        s_car_disps = NULL;
    }
    s_car_disp_num = 0;
    effect_kill_kind(EFFECT_KIND_CAR);
    s_car_shadows = NULL;
    s_car_models = NULL;
    if (s_car_crash_tpl != NULL) {
        avload_free_tpl(s_car_crash_tpl);
        avload_free_gma(s_car_crash_gma);
        s_car_crash_tpl = NULL;
        s_car_crash_gma = NULL;
    }
    if (s_car_story_models != 0) {
        car_story_models_free();
    }
    if (g_game_mode == MD_WINNING || g_game_mode == MD_GAME || g_game_mode == MD_REPLAY) {
        emblem_hide();
        if (s_car_emblem_views != NULL) {
            alloc_free(g_main_heap, s_car_emblem_views, "car.c", 3611);
            s_car_emblem_views = NULL;
        }
    }
}

/* Frees the race's models and machines. */
/* @orig main_rel 0x00085878 */
void cars_destroy(void) {
    car_models_destroy();
    cars_free();
}

/* The race set-up whose results sort the start grid (NULL: sorted by player; game.c). */
/* @orig main_rel 0x0008589C */
void car_set_grid_settings(GameSettings* settings) { s_car_grid_settings = settings; }

/* qsort comparison of two machine indexes for the start grid: by the racers' placing in the last race of the cup
 * (s_car_grid_settings->results[].placing, the larger first), without it by player. */
/* @orig main_rel 0x000858A8 */
int car_grid_compare(const void* a, const void* b) {
    Car* car_a = &s_cars[*(const s16*)a];
    Car* car_b = &s_cars[*(const s16*)b];
    u16 race;

    if (s_car_grid_settings != NULL && s_car_grid_settings->cup_race != 0) {
        race = (u16)(s_car_grid_settings->cup_race - 1);
        /* (the console reads these bytes as a flat 0xA0-byte-per-racer view at GameSettings + 0xE2, the same bytes
         * as results[racer].placing[race]; port: natively GameRacerResult holds a pointer, so only results fits) */
        return s_car_grid_settings->results[car_b->index].placing[race] -
               s_car_grid_settings->results[car_a->index].placing[race];
    }
    return car_a->player - car_b->player;
}

/* Places all machines on the start grid with speed `speed`: the grid order (replays: as recorded; else sorted
 * with car_grid_compare), each machine on its grid position (car_grid_mtx, measured with the width of the course
 * at its start), the races' grid tables; then main_rel 0x8B880. */
/* @orig main_rel 0x00085934 */
void car_grid_place_all(f32 speed) {
    s16 order[CAR_RACER_MAX];
    f32 start_width;
    ColiWork* work;
    Car* car;
    s32 node;
    s32 i;

    start_width = 0.0f;
    if (g_game_mode == MD_REPLAY) {
        for (i = 0; i < s_car_num; i++) {
            order[i] = g_car_racer_entries[i].grid_racer;
        }
    } else {
        for (i = 0; i < s_car_num; i++) {
            order[i] = (s16)i;
        }
        msl_qsort(order, (size_t)(s32)s_car_num, sizeof(order[0]), car_grid_compare);
    }
    if (g_coli_course != NULL) {
        work = coli_get_work();
        if (g_coli_course->track_node_count > 0) {
            node = g_coli_course->track_node_count - 1;
        } else {
            node = 0;
        }
        coli_track_search_node(node, NULL, 1.0f);
        start_width = work->segs[0].width;
    }
    for (i = 0; i < s_car_num; i++) {
        car = &s_cars[order[i]];
        if (s_car_models != NULL) {
            s_car_models[order[i]].flags &= ~SEL_MACHINE_MODEL_FLAG_WRECK;
            s_car_models[order[i]].flags &= ~SEL_MACHINE_MODEL_FLAG_HIDDEN;
        }
        if (s_car_grid_settings != NULL) {
            s_car_grid_settings->rank_order[order[i]] = (u8)i;
        }
        s_car_grid_order[i] = (u8)order[i];
        s_car_grid_pos[order[i]] = (u8)i;
        car_grid_mtx(i, start_width);
        car_place(car, speed);
    }
    car_rank_reset();
}

/* Start grid layouts (car_grid_mtx): normal races and four special courses (story mode courses 0x25, 0x27,
 * 0x2B, and course 0x2D). Distance of the first row behind the start line, distance between the positions,
 * positions per row, lateral spread (times the width of the course at the start) and its side. */
#define CAR_GRID_LAYOUT_NUM 5
static const f32 s_car_grid_first[CAR_GRID_LAYOUT_NUM] = {19.0f, 15.0f, 19.0f, 19.0f, 19.0f};
static const f32 s_car_grid_step[CAR_GRID_LAYOUT_NUM] = {12.9f, 13.0f, 13.0f, 13.0f, 13.0f};
static const u8 s_car_grid_columns[CAR_GRID_LAYOUT_NUM] = {6, 1, 4, 6, 2};
static const f32 s_car_grid_spread[CAR_GRID_LAYOUT_NUM] = {0.5f, 0.5f, 0.5f, 0.5f, 0.2f};
static const f32 s_car_grid_side[CAR_GRID_LAYOUT_NUM] = {1.0f, 1.0f, -1.0f, -1.0f, 1.0f};

/* Matrix A = the frame of start grid position `grid_pos` (behind the start line of the course, its column
 * across the course scaled by `start_width`); the identity without a course. */
/* @orig main_rel 0x00085C58 */
void car_grid_mtx(s32 grid_pos, f32 start_width) {
    /* (the original copies these tables to the stack) */
    Vec pos;
    ColiWork* work;
    Mtx* seg_mtx;
    f32 dist;
    f32 node_t;
    s32 node;
    u8 layout;
    u8 columns;

    if (g_game_mode == MD_STORY && stage_get_course() == 0x25) {
        layout = 1;
    } else if (g_game_mode == MD_STORY && stage_get_course() == 0x27) {
        layout = 2;
    } else if (g_game_mode == MD_STORY && stage_get_course() == 0x2B) {
        layout = 3;
    } else if (stage_get_course() == 0x2D) {
        layout = 4;
    } else {
        layout = 0;
    }
    if (g_coli_course == NULL) {
        mathutil_mtxA_from_identity();
        return;
    }
    work = coli_get_work();
    seg_mtx = &work->segs[0].mtx;
    dist = s_car_grid_first[layout] + (f32)grid_pos * s_car_grid_step[layout];
    pos.x = 0.0f;
    pos.y = 0.0f;
    pos.z = dist;
    node = coli_track_locate(&pos, &node_t);
    coli_track_search_node(node, NULL, node_t);
    mathutil_mtxA_from_mtx(*seg_mtx);
    if (g_coli_course->is_loop && node == 0 && node_t < 0.0f) {
        /* before the start of the first node of a circuit: behind it on the straight */
        mathutil_mtxA_translate_xyz(0.0f, 0.0f, dist);
    }
    columns = s_car_grid_columns[layout];
    if (columns > 1) {
        mathutil_mtxA_translate_xyz(
            0.0f * (work->segs[0].width - start_width) +
                s_car_grid_side[layout] *
                    (s_car_grid_spread[layout] *
                     (start_width * (0.5f - (f32)(grid_pos % columns) / (f32)(columns - 1)))),
            0.1f, 0.0f);
    } else {
        mathutil_mtxA_translate_xyz(0.0f, 0.1f, 0.0f);
    }
}

/* Places a machine at matrix A with speed `speed` (stcoli.c main_rel 0x23500). */
/* @orig main_rel 0x00085F70 */
void car_place(Car* car, f32 speed) { coli_car_place(car, speed); }

/* Places a machine on the course at (x, y, z) (course coordinates; track node `node`, negative: searched) with
 * speed `speed`; without a course 1 high at the origin. Before the start of a circuit it is placed behind the
 * start line. Resets the machine's laps unless it was placed behind the start of a circuit. */
/* @orig main_rel 0x00085F90 */
void car_place_on_course(Car* car, s32 node, f32 speed, f32 x, f32 y, f32 z) {
    CarCourse* course = car->course;
    ColiWork* work;
    f32 node_t;
    s32 found;
    s32 reset_laps;
    BOOL low;

    if (g_coli_course == NULL || course == NULL) {
        mathutil_mtxA_from_translate_xyz(0.0f, 1.0f, -0.1f);
        reset_laps = 1;
    } else {
        course->safe_pos.x = x;
        course->safe_pos.y = y;
        course->safe_pos.z = z;
        if (node < 0) {
            found = coli_track_find_nearest_node(&course->safe_pos, &node_t);
        } else {
            found = coli_track_update_node(&course->safe_pos, &node_t, node);
        }
        course->safe_node = found;
        course->safe_node_t = node_t;
        if (g_coli_course->is_loop && found == 0 && node_t < 0.0f) {
            work = coli_get_work();
            coli_track_search_node(0, NULL, 0.0f);
            mathutil_mtxA_from_mtx(work->segs[0].mtx);
            mathutil_mtxA_translate(&work->segs[0].center);
            low = FALSE;
            if (g_game_mode == MD_STORY && !(car->flags & CAR_FLAG_STARTED)) {
                low = TRUE;
            }
            mathutil_mtxA_translate_xyz(x, low ? 0.1f : 1.0f, z);
            reset_laps = 0;
        } else {
            car_place_on_track(car, &x, &z);
            if (g_coli_course->is_loop) {
                reset_laps = 1;
            } else {
                reset_laps = 0;
            }
        }
    }
    coli_car_place(car, speed);
    if (course != NULL && reset_laps) {
        course->line_crossings = 0;
        course->laps_done = 0;
    }
}

/* Places all machines on the start grid standing (game.c). */
/* @orig main_rel 0x0008616C */
void car_grid_place_all_still(void) { car_grid_place_all(0.0f); }

/* Places all machines on the start grid with speed `speed`. */
/* @orig main_rel 0x00086194 */
void car_grid_place_all_speed(f32 speed) { car_grid_place_all(speed); }

/* Resets the driving state of the computer machines (enemy_ctrl.c main_rel 0xC489C) and the computer drivers
 * (0xC40A0). */
/* @orig main_rel 0x000861B4 */
void cars_cpu_reset(void) {
    Car* car = s_cars;
    u32 i;

    for (i = 0; i < (u32)(s32)s_car_num; i++) {
        if (car->flags & CAR_FLAG_CPU) {
            enemy_car_reset(car);
        }
        car++;
    }
    enemy_ctrl_reset(s_cars);
}

/* The main player (always 0 in this version). */
/* @orig main_rel 0x0008623C */
s32 car_get_main_player(void) { return 0; }

/* The machines of the race. */
/* @orig main_rel 0x00086244 */
Car* car_get_cars(void) { return s_cars; }

/* Machine `index` of the race (NULL without machines). */
/* @orig main_rel 0x00086254 */
Car* car_get(s32 index) {
    if (s_cars == NULL) {
        return NULL;
    }
    return &s_cars[index];
}

/* The course state of machine `index` (NULL without machines). */
/* @orig main_rel 0x0008627C */
CarCourse* car_get_course(s32 index) {
    if (s_cars == NULL) {
        return NULL;
    }
    return s_cars[index].course;
}

/* Car.ground_up (the up direction of the ground below the machine) of machine `index`. */
/* @orig main_rel 0x000862A8 */
void car_get_up(s32 index, Vec* out) { *out = s_cars[index].ground_up; }

/* The position of machine `index` (the origin when it is not finite). */
/* @orig main_rel 0x000862D4 */
void car_get_pos(s32 index, Vec* out) {
    static const Vec zero = {0.0f, 0.0f, 0.0f};

    if (vec_is_not_finite(&s_cars[index].pos)) {
        *out = zero;
    } else {
        *out = s_cars[index].pos;
    }
}

/* The orientation of machine `index` (Car.orientation; the identity when it is not finite). */
/* @orig main_rel 0x0008636C */
void car_get_orientation(s32 index, Mtx out) {
    if (mtx_is_not_finite(s_cars[index].orientation)) {
        mathutil_mtx_from_identity(out);
    } else {
        mathutil_mtx_copy(s_cars[index].orientation, out);
    }
}

/* Car.view_orientation of machine `index` (the identity when it is not finite). */
/* @orig main_rel 0x000863E4 */
void car_get_view_orientation(s32 index, Mtx out) {
    if (mtx_is_not_finite(s_cars[index].view_orientation)) {
        mathutil_mtx_from_identity(out);
    } else {
        mathutil_mtx_copy(s_cars[index].view_orientation, out);
    }
}

/* The transform of machine `index` (Car.body_mtx; the identity when it is not finite). */
/* @orig main_rel 0x0008645C */
void car_get_transform(s32 index, Mtx out) {
    if (mtx_is_not_finite(s_cars[index].body_mtx)) {
        mathutil_mtx_from_identity(out);
        out[0][3] = 0.0f;
        out[1][3] = 0.0f;
        out[2][3] = 0.0f;
    } else {
        mathutil_mtx_copy(s_cars[index].body_mtx, out);
    }
}

/* Car.flags of machine `index`. */
/* @orig main_rel 0x000864E8 */
u32 car_get_flags(s32 index) { return s_cars[index].flags; }

/* Car.flags2 (the second flag word, CAR_FLAG2_*) of machine `index`. */
/* @orig main_rel 0x000864FC */
u32 car_get_flags2(s32 index) { return s_cars[index].flags2; }

/* Car.flags3 (the third flag word) of machine `index`. */
/* @orig main_rel 0x00086514 */
u32 car_get_flags3(s32 index) { return s_cars[index].flags3; }

/* The speed of machine `index` (km/h). */
/* @orig main_rel 0x0008652C */
f32 car_get_speed(s32 index) { return s_cars[index].speed; }

/* Car.throttle_level of machine `index`. */
/* @orig main_rel 0x00086544 */
f32 car_get_throttle_level(s32 index) { return s_cars[index].throttle_level; }

/* Car.camera_turn_follow of machine `index`. */
/* @orig main_rel 0x0008655C */
f32 car_get_camera_turn_follow(s32 index) { return s_cars[index].camera_turn_follow; }

/* Car.camera_up_follow of machine `index`. */
/* @orig main_rel 0x00086574 */
f32 car_get_camera_up_follow(s32 index) { return s_cars[index].camera_up_follow; }

/* The position of machine `index` in the previous frame (the origin when it is not finite). */
/* @orig main_rel 0x0008658C */
void car_get_prev_pos(s32 index, Vec* out) {
    static const Vec zero = {0.0f, 0.0f, 0.0f};

    if (vec_is_not_finite(&s_cars[index].prev_pos)) {
        *out = zero;
    } else {
        *out = s_cars[index].prev_pos;
    }
}

/* The number of machines of the race. */
/* @orig main_rel 0x00086624 */
u8 car_get_num(void) { return (u8)s_car_num; }

/* Car.camera_index of machine `index` (the camera / screen that follows it, 0xFF: none). */
/* @orig main_rel 0x00086634 */
u8 car_get_camera_index(s32 index) { return (u8)s_cars[index].camera_index; }

/* Car.respawn_timer of machine `index` (0 without machines). */
/* @orig main_rel 0x0008664C */
u16 car_get_respawn_timer(s32 index) {
    if (s_cars != NULL) {
        return s_cars[index].respawn_timer;
    }
    return 0;
}

/* The player of machine `index` (Car.player; 0xFF: a computer machine). */
/* @orig main_rel 0x00086678 */
u8 car_get_player(s32 index) { return (u8)s_cars[index].player; }

/* The machine id of machine `index`. */
/* @orig main_rel 0x00086690 */
s8 car_get_machine(s8 index) { return (s8)s_cars[index].machine; }

/* The machine of player `player`: the one it drives, else the one the debug keys handed to the computer for its
 * port (s_car_debug_cpu_car); -1: none. */
/* @orig main_rel 0x000866B4 */
s8 car_find_player_car(s8 player) {
    SelMachineModel* models = s_car_models;
    s32 num = s_car_num;
    SelMachineModel* model;
    s16 i;

    for (model = models, i = 0; i < num; model++, i++) {
        if (player == model->car->player) {
            return (s8)models[i].car->index;
        }
    }
    for (model = models, i = 0; i < num; model++, i++) {
        if (s_car_debug_cpu_car[player] == model->car->index) {
            return (s8)models[i].car->index;
        }
    }
    return -1;
}

/* Whether one of the four contact points of machine `index` slides sideways (CAR_CONTACT_FLAG_SCRAPE). */
/* @orig main_rel 0x0008677C */
s32 car_any_point_scraping(s32 index) {
    Car* car = &s_cars[index];
    u8 i;

    for (i = 0; i < 4; i++) {
        if (car->contact_points[i].flags & CAR_CONTACT_FLAG_SCRAPE) {
            return 1;
        }
    }
    return 0;
}

/* Car.effect_point (the point (0, 0.5, 0.5) of the machine in world space) of machine `index`. */
/* @orig main_rel 0x000867CC */
void car_get_effect_point(s32 index, Vec* out) { *out = s_cars[index].effect_point; }

/* Car.energy of machine `index`. */
/* @orig main_rel 0x000867F8 */
f32 car_get_energy(s32 index) { return s_cars[index].energy; }

/* CarCourse.rank of machine `index`. */
/* @orig main_rel 0x00086810 */
u8 car_get_course_rank(s32 index) { return s_cars[index].course->rank; }

/* The start grid position of machine `index`. */
/* @orig main_rel 0x0008682C */
u8 car_get_grid_pos(s32 index) { return s_car_grid_pos[index]; }

/* Car.camera_course_lock of machine `index`. */
/* @orig main_rel 0x0008683C */
s16 car_get_camera_course_lock(s32 index) { return s_cars[index].camera_course_lock; }

/* The display model of the first machine with machine id `machine` (NULL: none). */
/* @orig main_rel 0x00086854 */
SelMachineModel* car_model_find_machine(s8 machine) {
    SelMachineModel* models = s_car_models;
    s32 num = s_car_num;
    SelMachineModel* model;
    s8 i;

    for (model = models, i = 0; i < num; model++, i++) {
        if (model == NULL) {
            break;
        }
        if (machine == model->machine) {
            return &models[i];
        }
    }
    return NULL;
}

/* The display model of machine `index` (NULL: no such machine). */
/* @orig main_rel 0x000868C0 */
SelMachineModel* car_model_get(s8 index) {
    if (index < s_car_num && s_car_models != NULL) {
        return &s_car_models[index];
    }
    return NULL;
}

/* The display model of the machine of player `player` (see car_find_player_car; NULL: none). */
/* @orig main_rel 0x00086900 */
SelMachineModel* car_model_find_player(s8 player) {
    SelMachineModel* models = s_car_models;
    s32 num = s_car_num;
    SelMachineModel* model;
    s16 i;

    for (model = models, i = 0; i < num; model++, i++) {
        if (player == model->car->player) {
            return &models[i];
        }
    }
    for (model = models, i = 0; i < num; model++, i++) {
        if (s_car_debug_cpu_car[player] == model->car->index) {
            return &models[i];
        }
    }
    return NULL;
}

/* The course direction at machine `index`. */
/* @orig main_rel 0x000869B0 */
void car_get_course_forward(s32 index, Vec* out) { *out = s_cars[index].course->forward; }

/* The course up vector at machine `index`. */
/* @orig main_rel 0x000869E0 */
void car_get_course_up(s32 index, Vec* out) { *out = s_cars[index].course->up; }

/* Car.ko_count of machine `index`. */
/* @orig main_rel 0x00086A10 */
u8 car_get_ko_count(s32 index) { return s_cars[index].ko_count; }

/* x clamped to lo..hi (the original's clamp expression, evaluated as float). */
static inline f32 car_clamp(f32 x, f32 lo, f32 hi) {
    if (x < lo) {
        return lo;
    }
    if (x > hi) {
        return hi;
    }
    return x;
}

/* The opacity a machine is drawn with (1: opaque). Seen by the camera of its own screen (camera modes 0 and 1, not
 * with CAR_FLAG_FINISHED) it fades out as the camera comes close: to the pilot's head (the seat raised by 0.3) or,
 * without a pilot, to the machine's position (squared distances 2.3..10, without a pilot 2.3..17, map to 0..1).
 * While Car.respawn_timer is set (below 160) the machine fades out too: 1 - respawn_timer / 30 up to 20, then
 * invisible. */
/* @orig main_rel 0x00086A2C */
f32 car_get_alpha(Car* car) {
    f32 alpha = 1.0f;
    SelMachineModel* model;
    Driver* driver;
    MtxPtr mtxa;
    Vec cam_pos;
    Vec head;
    f32 dx;
    f32 dy;
    f32 dz;
    f32 dist2;

    if (camera_is_chase_view(car->camera_index) != 0 && !(car->flags & CAR_FLAG_FINISHED) &&
        car->camera_index == camera_get_current_view() &&
        (camera_get_zoom(car->camera_index) == 0 || camera_get_zoom(car->camera_index) == 1)) {
        model = car_model_get((s8)car->index); /* (inlined in the original) */
        driver = model->drivers[0];
        if (driver == NULL) {
            camera_get_eye(car->camera_index, &cam_pos);
            dx = cam_pos.x - car->pos.x;
            dy = cam_pos.y - car->pos.y;
            dz = cam_pos.z - car->pos.z;
            dist2 = ppc_len2(dx, dy, dz);
            alpha = car_clamp(car_clamp(dist2 - 2.3f, 0.0f, 17.0f) / 14.7f, 0.0f, 1.0f);
        } else {
            head.x = 0.0f;
            head.y = 0.3f + driver->seat.y;
            head.z = driver->seat.z;
            mathutil_mtxA_sq_from_mtx(car->orientation);
            mtxa = mathutil_scratch()->mtxa;
            mtxa[0][3] = car->pos.x;
            mtxa[1][3] = car->pos.y;
            mtxa[2][3] = car->pos.z;
            mathutil_mtxA_tf_point(&head, &head);
            camera_get_eye(car->camera_index, &cam_pos);
            dx = cam_pos.x - head.x;
            dy = cam_pos.y - head.y;
            dz = cam_pos.z - head.z;
            dist2 = ppc_len2(dx, dy, dz);
            alpha = car_clamp(car_clamp(dist2 - 2.3f, 0.0f, 10.0f) / 7.7f, 0.0f, 1.0f);
        }
    }
    if (car->respawn_timer != 0 && (f32)car->respawn_timer < 160.0f) {
        if ((f32)car->respawn_timer > 160.0f) { /* (never true) */
            alpha = ((f32)car->respawn_timer - 160.0f) / 100.0f;
        } else if (car->respawn_timer <= 20) {
            alpha = 1.0f - (f32)car->respawn_timer / 30.0f;
        } else {
            alpha = 0.0f;
        }
    }
    return alpha;
}

/* Sets the colour added to a machine's model (objput_set_color_add_rgba) before it is drawn: with Car.energy below 25 a
 * red glow pulsing 0.1..0.3 (every 30 frames, below 15 every 20); while s_car_flash_timer runs (started with 18 frames
 * by CAR_FLAG_WALL_HIT / CAR_FLAG_CAR_HIT) every third frame a white flash of brightness Car.last_damage
 * (0.2..0.4), in the other frames the red glow (in steps of 15 frames) or a dim 0.1. Nothing for a missing
 * machine, with CAR_FLAG_NON_RACER or while the model has SEL_MACHINE_MODEL_FLAG_WRECK. */
/* @orig main_rel 0x00086E08 */
void car_set_glow_color(Car* car) {
    s32 period;
    u32 frame;
    f32 level;

    if (car == NULL || (car->flags & CAR_FLAG_NON_RACER)) {
        return;
    }
    if (car_model_get((s8)car->index)->flags & SEL_MACHINE_MODEL_FLAG_WRECK) { /* (inlined in the original) */
        return;
    }
    if (car->energy < 25.0f) {
        period = 30;
        if (car->energy < 15.0f) {
            period = 20;
        }
        objput_set_color_add_rgba(car_clamp((f32)(s32)((u32)g_frame_counter % (u32)period) / (f32)period, 0.1f, 0.3f), 0.0f, 0.0f,
                   0.0f);
    }
    if (car->flags & (CAR_FLAG_WALL_HIT | CAR_FLAG_CAR_HIT)) {
        s_car_flash_timer[car->index] = 18;
    }
    if (s_car_flash_timer[car->index] != 0) {
        /* (the lower bound is a double constant in the original) */
        level = (f32)((car->last_damage < 0.2) ? 0.2 : ((car->last_damage > 0.4f) ? 0.4f : car->last_damage));
        frame = (u32)g_frame_counter;
        if (frame % 3 == 0) {
            objput_set_color_add_rgba(level, level, level, 0.0f);
        } else if (car->energy < 25.0f) {
            objput_set_color_add_rgba(car_clamp((f32)(frame % 15) / 15.0f, 0.1f, 0.3f), 0.0f, 0.0f, 0.0f);
        } else {
            objput_set_color_add_rgba(0.1f, 0.1f, 0.1f, 0.0f);
        }
    }
}

/* Stops the flashes of all machines (game.c). */
/* @orig main_rel 0x00087074 */
void car_flash_timers_clear(void) {
    u8 i;

    for (i = 0; i < CAR_RACER_MAX; i++) {
        s_car_flash_timer[i] = 0;
    }
}

/* Draws a machine's display model at matrix A with model slot `slot` (stored in SelMachineModel.model_slot), colour
 * variant `color` and opacity `alpha`: a machine of parts through sel_static_disp.c (main_rel 0x14E2DC); otherwise
 * it first switches the slot's textures to the colour, then draws the extra parts (posed per machine with `posed`
 * in a race, else at the rest positions of the .fmi file of `src`) and the body, with the machine's material
 * callback (main_rel 0x8E450) installed. */
/* @orig main_rel 0x000870BC */
void car_model_draw(SelMachineModel* model, s8 slot, SelMachineModel* src, s16 posed, u8 color, f32 alpha) {
    Tpl* tpl;

    model->model_slot = slot;
    if (model->flags & SEL_MACHINE_MODEL_FLAG_PARTS) {
        sel_machine_disp_draw(model->custom, slot, alpha);
        return;
    }
    if (model->color != color) {
        tpl = model->tex[color % 4];
        if (tpl != NULL) {
            avload_gma_init_textures(model->gmas[slot].gma, tpl);
            car_gma_bind_common_tex(model->gmas[slot].gma); /* (inlined in the original) */
        }
        model->color = color;
    }
    mathutil_mtxA_push();
    car_model_mat_callback_set(model);
    if (posed != 0) {
        s_car_pose_funcs[model->machine](model);
    } else {
        car_model_pose_parts_rest(model, src);
    }
    car_model_draw_parts_alpha(model, src, slot, alpha);
    mathutil_mtxA_peek();
    car_model_draw_body(model, slot, alpha);
    car_model_mat_callback_clear();
    mathutil_mtxA_pop();
}

/* The spare matrix of the mathutil block (MathutilScratch.spare_mtx; g_mtxa + 0x60 on the console), used here as a
 * texture matrix. */
static inline MtxPtr car_spare_mtx(void) { return (MtxPtr)(void*)mathutil_scratch()->spare_mtx; }

/* port: the frame interpolation's tag of the body's texture scroll (docs/FRAMERATE.md "Tags (0.2.0)"; not in the
 * original, nothing changes in the game): custom texture matrix 0 (GX_TEXMTX2, avdisp_mat.c) of the layers that
 * car_model_draw_body scrolls moves by this much per game frame. The Groovy Taxi: 1/255 along s (the step from 255/255
 * to 0 shows the same texture: no change); the generic machines: the change of the cosine along t since the previous
 * frame (counted on through the jump from 179 to 0 degrees: cos 0 - cos 179 = 2 shows the same texture). Nothing
 * when the frame counter did not move on since the previous game picture (bg_interp_frame_counter_advanced: it stops
 * once the race is over and in the game's pause menu, while the machines are still drawn). Only reads the frame
 * counter and the model. Nothing while interpolation is off (fixed 60: GXPortInterpActive); after it is switched on
 * the first game picture gives nothing (bg_interp_frame_counter_advanced has no previous pass), which is the picture
 * the first in-between pictures start from, not one they go to. */
static void car_port_interp_body_scroll(s32 machine, u32 common, GmaModel* body) {
    GmaTexture* tex;
    u32 frame;
    s32 i;
    f32 deg;

    if (!GXPortInterpActive()) {
        return;
    }
    tex = gma_model_textures(body);
    for (i = 0; i < body->tex_count; i++, tex++) {
        if (tex->flags & GMA_TEX_TEX_MTX) {
            break;
        }
    }
    if (i >= body->tex_count || !bg_interp_frame_counter_advanced()) {
        return;
    }
    frame = (u32)g_frame_counter;
    if (machine == CAR_MACHINE_GTAXI) {
        GXPortInterpTexScroll(GX_TEXMTX2, (u8)frame != 0 ? 1.0f / 255.0f : 0.0f, 0.0f);
    } else if (common != 0) {
        deg = (f32)(frame % 180u);
        GXPortInterpTexScroll(GX_TEXMTX2, 0.0f,
                              mathutil_sin((s16)((s32)(182.04445f * deg) + 0x4000)) -
                                  mathutil_sin((s16)((s32)(182.04445f * (deg - 1.0f)) + 0x4000)));
    }
}

/* Draws the body of a machine (model 0 of model slot `slot`) at matrix A with opacity `alpha` (nothing at 0). Its
 * texture layers with a texture matrix scroll: those of the Groovy Taxi sideways (by 1/255 per frame, wrapping
 * every 256 frames), those of the generic machines (SEL_MACHINE_MODEL_FLAG_COMMON) up and down (a cosine over 180
 * frames). */
/* @orig main_rel 0x00087238 */
void car_model_draw_body(SelMachineModel* model, s8 slot, f32 alpha) {
    s32 opaque;
    GmaModel* body;
    GmaTexture* tex;
    s32 machine;
    u32 common;
    s32 i;

    if (0.0f == alpha) {
        return;
    }
    opaque = (1.0f == alpha);
    body = model->gmas[slot].part_models[0];
    if (body == NULL) {
        return;
    }
    machine = model->machine;
    tex = gma_model_textures(body);
    common = model->flags & SEL_MACHINE_MODEL_FLAG_COMMON;
    for (i = 0; i < body->tex_count; i++, tex++) {
        if (!(tex->flags & GMA_TEX_TEX_MTX)) {
            continue;
        }
        if (machine == CAR_MACHINE_GTAXI) {
            objput_enable_custom_tex_mtx(1);
            mathutil_mtx_from_identity(car_spare_mtx());
            car_spare_mtx()[0][3] = (f32)(u8)g_frame_counter / 255.0f;
            objput_set_custom_tex_mtx(0, car_spare_mtx());
        } else if (common != 0) {
            objput_enable_custom_tex_mtx(1);
            mathutil_mtx_from_identity(car_spare_mtx());
            car_spare_mtx()[1][3] =
                mathutil_sin((s16)((s32)(182.04445f * (f32)((u32)g_frame_counter % 180u)) + 0x4000));
            objput_set_custom_tex_mtx(0, car_spare_mtx());
        }
    }
    car_port_interp_body_scroll(machine, common, body); /* port: frame interpolation (above) */
    gxutil_load_mtxa();
    if (opaque) {
        objput_draw_model(body);
    } else {
        objput_set_alpha(alpha);
        objput_draw_model_sorted(body);
    }
    GXPortInterpTexScroll(GX_TEXMTX2, 0.0f, 0.0f); /* port: (car_port_interp_body_scroll) */
    objput_enable_custom_tex_mtx(0);
}

/* Draws the extra part models of a machine, each at matrix A times its part matrix (SelMachineModel.part_mtxs):
 * models 1.. of model slot `slot` except the "pos_*" markers take the matrices in order, as many as the .fmi file
 * of `src` has parts (a missing model skips its matrix). Opaque with `opaque`, else translucent (opacity `alpha`
 * when below 1); nothing with `alpha` <= 0. */
/* @orig main_rel 0x00087448 */
void car_model_draw_parts(SelMachineModel* model, const SelMachineModel* src, s8 slot, s32 opaque, f32 alpha) {
    Gma* gma = model->gmas[slot].gma;
    s16 part_num = 0;
    s32 translucent;
    s32 last;
    s32 part;
    s32 i;
    GmaModel* gm;

    if (alpha <= 0.0f) {
        return;
    }
    translucent = (alpha < 1.0f);
    if (src != NULL) {
        part_num = src->fmi.part_num;
    }
    last = part_num - 1;
    part = 0;
    for (i = 1; i < (s32)gma->model_count; i++) {
        if (part > last) {
            return;
        }
        if (strstr(gma->models[i].name, "pos_") == gma->models[i].name) {
            continue;
        }
        gm = model->gmas[slot].part_models[i];
        if (gm == NULL) {
            part++;
            continue;
        }
        if (translucent) {
            objput_set_alpha(alpha);
        }
        mathutil_mtxA_peek();
        mathutil_mtxA_mult_right(model->part_mtxs[part]);
        gxutil_load_mtxa();
        if (opaque) {
            objput_draw_model(gm);
        } else {
            objput_draw_model_or_queue(gm);
        }
        part++;
    }
}

/* car_model_draw_parts, opaque when `alpha` is 1 or more. */
/* @orig main_rel 0x000875B4 */
void car_model_draw_parts_alpha(SelMachineModel* model, const SelMachineModel* src, s8 slot, f32 alpha) {
    car_model_draw_parts(model, src, slot, alpha >= 1.0f, alpha);
}

/* car_model_draw_parts, always opaque (ghost.c). */
/* @orig main_rel 0x000875EC */
void car_model_draw_parts_opaque(SelMachineModel* model, const SelMachineModel* src, s8 slot, f32 alpha) {
    car_model_draw_parts(model, src, slot, 1, alpha);
}

/* The position of part `index` of the .fmi file of `model` (SelMachineModel.fmi, fmi.part_num parts); the
 * original copies the 12 bytes with mem_copy_fast inline. */
static void car_fmi_get_part_pos(const SelMachineModel* model, s32 index, Vec* out) {
    mem_copy_fast(out, &model->fmi.parts[index].pos, sizeof(Vec));
}

/* Sets the part matrices of a machine (SelMachineModel.part_mtxs) to translations to the part positions of the .fmi
 * file of `src` (nothing without `src`). The Rainbow Phoenix uses its parts in another order with model slot 0. */
/* @orig main_rel 0x00087610 */
void car_model_pose_parts_rest(SelMachineModel* model, const SelMachineModel* src) {
    Vec pos;
    s16 mtx = 0; /* port: initialised; the original keeps the previous value (at first an uninitialised register)
                    for a Rainbow Phoenix model slot outside 0..3 */
    s32 i;

    if (src == NULL) {
        return;
    }
    for (i = 0; i < src->fmi.part_num; i++) {
        switch (model->machine) {
            case CAR_MACHINE_RAINP:
                switch (model->model_slot) {
                    case 0:
                        switch (i) {
                            case 0:
                                mtx = 1;
                                break;
                            case 1:
                                mtx = 2;
                                break;
                            case 2:
                                mtx = 0;
                                break;
                            default:
                                mtx = 0;
                                break;
                        }
                        break;
                    case 1:
                    case 2:
                    case 3:
                        switch (i) {
                            case 0:
                                mtx = 0;
                                break;
                            case 1:
                                mtx = 1;
                                break;
                            case 2:
                                mtx = 2;
                                break;
                            default:
                                mtx = 0;
                                break;
                        }
                        break;
                }
                break;
            default:
                mtx = (s16)i;
                break;
        }
        car_fmi_get_part_pos(src, i, &pos);
        mathutil_mtxA_from_translate(&pos);
        mathutil_mtxA_to_mtx(model->part_mtxs[mtx]);
    }
}

/* Part `part` of the extra part models of a machine (model slot 0 only, if the .fmi file has that many parts) rolls
 * with the steering: by -1/8 turn times Car.input_steer. The original inlines it into each pose function. */
static inline void car_pose_steer_part_n(SelMachineModel* model, s32 part) {
    Vec pos;

    if (model == NULL || model->model_slot != 0 || model->fmi.part_num - 1 < part) {
        return;
    }
    car_fmi_get_part_pos(model, part, &pos);
    mathutil_mtxA_from_translate(&pos);
    if (model->car != NULL) {
        mathutil_mtxA_rotate_z((s16)(s32)(8192.0f * -model->car->input_steer));
    }
    mathutil_mtxA_to_mtx(model->part_mtxs[part]);
}

/* The pose of the machines whose one extra part (part 0, model slot 0 only) turns with the steering. Each of these
 * machines has its own copy of the function in the original. */
static inline void car_pose_steer_part(SelMachineModel* model) { car_pose_steer_part_n(model, 0); }

/* Red Gazelle (machine 0): car_pose_steer_part. */
/* @orig main_rel 0x00087750 */
void car_pose_rgaze(SelMachineModel* model) { car_pose_steer_part(model); }

/* White Cat (machine 1): car_pose_steer_part. */
/* @orig main_rel 0x000877E8 */
void car_pose_wcat(SelMachineModel* model) { car_pose_steer_part(model); }

/* Golden Fox (machine 2): car_pose_steer_part. */
/* @orig main_rel 0x00087880 */
void car_pose_gfox(SelMachineModel* model) { car_pose_steer_part(model); }

/* Iron Tiger (machine 3): car_pose_steer_part. */
/* @orig main_rel 0x00087918 */
void car_pose_itiger(SelMachineModel* model) { car_pose_steer_part(model); }

/* Fire Stingray (machine 4): part 0 turns about y with Car.angular_momentum_y (by -30/256 degree per unit, at most 30
 * degrees either way; any model slot), part 1 (model slot 0 only) rolls with the steering like car_pose_steer_part. */
/* @orig main_rel 0x000879B0 */
void car_pose_fsting(SelMachineModel* model) {
    Vec pos;

    car_fmi_get_part_pos(model, 0, &pos);
    mathutil_mtxA_from_translate(&pos);
    if (model->car != NULL) {
        mathutil_mtxA_rotate_y(
            (s16)(s32)(182.04445f * car_clamp(-30.0f * model->car->angular_momentum_y * 0.00390625f, -30.0f, 30.0f)));
    }
    mathutil_mtxA_to_mtx(model->part_mtxs[0]);
    if (model != NULL && model->model_slot == 0 && model->fmi.part_num - 1 >= 1) {
        car_fmi_get_part_pos(model, 1, &pos);
        mathutil_mtxA_from_translate(&pos);
        if (model->car != NULL) {
            mathutil_mtxA_rotate_z((s16)(s32)(8192.0f * -model->car->input_steer));
        }
        mathutil_mtxA_to_mtx(model->part_mtxs[1]);
    }
}

/* machine 5 (wgoose): car_pose_steer_part. */
/* @orig main_rel 0x00087AD8 */
void car_pose_wgoose(SelMachineModel* model) { car_pose_steer_part(model); }

/* machine 6 (bfalcon): car_pose_steer_part. */
/* @orig main_rel 0x00087B70 */
void car_pose_bfalcon(SelMachineModel* model) { car_pose_steer_part(model); }

/* machine 7 (dclaw): car_pose_steer_part. */
/* @orig main_rel 0x00087C08 */
void car_pose_dclaw(SelMachineModel* model) { car_pose_steer_part(model); }

/* machine 8 (gstar): car_pose_steer_part. */
/* @orig main_rel 0x00087CA0 */
void car_pose_gstar(SelMachineModel* model) { car_pose_steer_part(model); }

/* machine 9 (lwy): car_pose_steer_part. */
/* @orig main_rel 0x00087D38 */
void car_pose_lwy(SelMachineModel* model) { car_pose_steer_part(model); }

/* machine 10 (mwolf): car_pose_steer_part. */
/* @orig main_rel 0x00087DD0 */
void car_pose_mwolf(SelMachineModel* model) { car_pose_steer_part(model); }

/* machine 11 (spira): car_pose_steer_part. */
/* @orig main_rel 0x00087E68 */
void car_pose_spira(SelMachineModel* model) { car_pose_steer_part(model); }

/* machine 12 (danc): car_pose_steer_part. */
/* @orig main_rel 0x00087F00 */
void car_pose_danc(SelMachineModel* model) { car_pose_steer_part(model); }

/* machine 13 (arobin): car_pose_steer_part. */
/* @orig main_rel 0x00087F98 */
void car_pose_arobin(SelMachineModel* model) { car_pose_steer_part(model); }

/* machine 14 (bfang): car_pose_steer_part. */
/* @orig main_rel 0x00088030 */
void car_pose_bfang(SelMachineModel* model) { car_pose_steer_part(model); }

/* machine 15 (sphan): car_pose_steer_part. */
/* @orig main_rel 0x000880C8 */
void car_pose_sphan(SelMachineModel* model) { car_pose_steer_part(model); }

/* machine 16 (gpan): car_pose_steer_part. */
/* @orig main_rel 0x00088160 */
void car_pose_gpan(SelMachineModel* model) { car_pose_steer_part(model); }

/* machine 17 (hspeed): car_pose_steer_part. */
/* @orig main_rel 0x000881F8 */
void car_pose_hspeed(SelMachineModel* model) { car_pose_steer_part(model); }

/* machine 18 (sang): car_pose_steer_part. */
/* @orig main_rel 0x00088290 */
void car_pose_sang(SelMachineModel* model) { car_pose_steer_part(model); }

/* machine 19 (kmete): car_pose_steer_part. */
/* @orig main_rel 0x00088328 */
void car_pose_kmete(SelMachineModel* model) { car_pose_steer_part(model); }

/* machine 20 (qmete): car_pose_steer_part. */
/* @orig main_rel 0x000883C0 */
void car_pose_qmete(SelMachineModel* model) { car_pose_steer_part(model); }

/* Twin Noritta (machine 21): parts 0 and 1 roll with the steering (car_pose_steer_part_n). */
/* @orig main_rel 0x00088458 */
void car_pose_tnori(SelMachineModel* model) {
    car_pose_steer_part_n(model, 0);
    car_pose_steer_part_n(model, 1);
}

/* machine 22 (nthun): car_pose_steer_part. */
/* @orig main_rel 0x0008856C */
void car_pose_nthun(SelMachineModel* model) { car_pose_steer_part(model); }

/* machine 23 (wboar): car_pose_steer_part. */
/* @orig main_rel 0x00088604 */
void car_pose_wboar(SelMachineModel* model) { car_pose_steer_part(model); }

/* machine 24 (hhawk): car_pose_steer_part. */
/* @orig main_rel 0x0008869C */
void car_pose_hhawk(SelMachineModel* model) { car_pose_steer_part(model); }

/* machine 25 (wwasp): car_pose_steer_part. */
/* @orig main_rel 0x00088734 */
void car_pose_wwasp(SelMachineModel* model) { car_pose_steer_part(model); }

/* machine 26 (mty): car_pose_steer_part. */
/* @orig main_rel 0x000887CC */
void car_pose_mty(SelMachineModel* model) { car_pose_steer_part(model); }

/* machine 27 (mhurr): car_pose_steer_part. */
/* @orig main_rel 0x00088864 */
void car_pose_mhurr(SelMachineModel* model) { car_pose_steer_part(model); }

/* machine 28 (cbear): car_pose_steer_part. */
/* @orig main_rel 0x000888FC */
void car_pose_cbear(SelMachineModel* model) { car_pose_steer_part(model); }

/* machine 29 (bbull): car_pose_steer_part. */
/* @orig main_rel 0x00088994 */
void car_pose_bbull(SelMachineModel* model) { car_pose_steer_part(model); }

/* machine 30 (darks): car_pose_steer_part. */
/* @orig main_rel 0x00088A2C */
void car_pose_darks(SelMachineModel* model) { car_pose_steer_part(model); }

/* machine 31 (fats): car_pose_steer_part. */
/* @orig main_rel 0x00088AC4 */
void car_pose_fats(SelMachineModel* model) { car_pose_steer_part(model); }

/* machine 32 (scarp): car_pose_steer_part. */
/* @orig main_rel 0x00088B5C */
void car_pose_scarp(SelMachineModel* model) { car_pose_steer_part(model); }

/* machine 33 (pinks): car_pose_steer_part. */
/* @orig main_rel 0x00088BF4 */
void car_pose_pinks(SelMachineModel* model) { car_pose_steer_part(model); }

/* machine 34 (mgull): car_pose_steer_part. */
/* @orig main_rel 0x00088C8C */
void car_pose_mgull(SelMachineModel* model) { car_pose_steer_part(model); }

/* machine 35 (srat): car_pose_steer_part. */
/* @orig main_rel 0x00088D24 */
void car_pose_srat(SelMachineModel* model) { car_pose_steer_part(model); }

/* machine 36 (smoon): car_pose_steer_part. */
/* @orig main_rel 0x00088DBC */
void car_pose_smoon(SelMachineModel* model) { car_pose_steer_part(model); }

/* machine 37 (prabbit): car_pose_steer_part. */
/* @orig main_rel 0x00088E54 */
void car_pose_prabbit(SelMachineModel* model) { car_pose_steer_part(model); }

/* machine 38 (gtaxi): car_pose_steer_part. */
/* @orig main_rel 0x00088EEC */
void car_pose_gtaxi(SelMachineModel* model) { car_pose_steer_part(model); }

/* machine 39 (rrock): car_pose_steer_part. */
/* @orig main_rel 0x00088F84 */
void car_pose_rrock(SelMachineModel* model) { car_pose_steer_part(model); }

/* Rainbow Phoenix (machine 40): parts 0 and 1 are the wings. While CAR_FLAG_BOOSTING or CAR_FLAG_ACTION_Y is set they
 * open with the frame counter Car.boost_timer (180 degrees of a sine over 89 frames, 44 with CAR_FLAG_DASH_BOOST or
 * CAR_FLAG_DASH_START) up to 60 degrees about y, part 0 to -60 and part 1 to +60. Part 2 (model slot 0 only) rolls
 * with the steering. The part matrices are ordered per model slot like in car_model_pose_parts_rest. */
/* @orig main_rel 0x0008901C */
void car_pose_rainp(SelMachineModel* model) {
    Car* car = model->car;
    Vec pos;
    f32 wing = 0.0f;
    f32 frames;
    /* port: initialised; the original keeps the previous register values for a model slot outside 0..3 */
    s16 mtx_wing0 = 0;
    s16 mtx_wing1 = 1;
    s16 mtx_steer = 2;

    if (car != NULL && (car->flags & (CAR_FLAG_BOOSTING | CAR_FLAG_ACTION_Y))) {
        if (car->flags & (CAR_FLAG_DASH_BOOST | CAR_FLAG_DASH_START)) {
            frames = 44.0f;
        } else {
            frames = 89.0f;
        }
        wing = mathutil_sin(
            (s16)(s32)(182.04445f * (f32)(s16)(s32)car_clamp(180.0f / frames * (f32)car->boost_timer, 0.0f, 180.0f)));
    }
    switch (model->model_slot) {
        case 0:
            mtx_wing0 = 1;
            mtx_wing1 = 2;
            mtx_steer = 0;
            break;
        case 1:
        case 2:
        case 3:
            mtx_wing0 = 0;
            mtx_wing1 = 1;
            mtx_steer = 2;
            break;
    }
    car_fmi_get_part_pos(model, 0, &pos);
    mathutil_mtxA_from_translate(&pos);
    wing = 60.0f * wing;
    mathutil_mtxA_rotate_y((s16)(s32)(182.04445f * (f32)(s16)(s32)(360.0f - wing)));
    mathutil_mtxA_to_mtx(model->part_mtxs[mtx_wing0]);
    car_fmi_get_part_pos(model, 1, &pos);
    mathutil_mtxA_from_translate(&pos);
    mathutil_mtxA_rotate_y((s16)(s32)(182.04445f * (f32)(s16)(s32)wing));
    mathutil_mtxA_to_mtx(model->part_mtxs[mtx_wing1]);
    if (model->car != NULL && model->model_slot == 0 && model->fmi.part_num - 1 >= 2) {
        car_fmi_get_part_pos(model, 2, &pos);
        mathutil_mtxA_from_translate(&pos);
        mathutil_mtxA_rotate_z((s16)(s32)(8192.0f * -model->car->input_steer));
        mathutil_mtxA_to_mtx(model->part_mtxs[mtx_steer]);
    }
}

/* Copies a race time (main_rel 0x8A1B4). port: the callers pass two more arguments (0, 0) it does not read. */
/* @orig main_rel 0x000892CC */
void car_time_copy(CarTime* dst, const CarTime* src) { *dst = *src; }

/* Clears a race time (the original stores three zero words). port: the caller passes one more argument (0) it does
 * not read. */
/* @orig main_rel 0x000892E8 */
void car_time_clear(CarTime* time) {
    time->frames = 0;
    time->frac = 0.0f;
    time->min = 0;
    time->sec = 0;
    time->msec = 0;
}

/* Distance along the course at position `t` (0..1) of track node `node` (its first checkpoint). Inlined by the
 * original. */
static inline f32 car_track_node_dist(s32 node, f32 t) {
    const ColiCheckpoint* cp = g_coli_course->track_nodes[node].checkpoints;

    return cp->dist_start + t * (cp->dist_end - cp->dist_start);
}

/* The coli_course_hit flags of the probes of car_place_on_track that look for the surface under the machine (bit 0:
 * mesh surface kind 0 and the track search). */
#define CAR_PLACE_PROBE_FLAGS 0x00880001u

/* Places a machine on the track at its course position (CarCourse.safe_node / safe_node_t) - matrix A becomes its
 * transform; nothing to do without a course (matrix A: 1 high at the origin). The position is moved to a safe
 * place first: not within 5 of the course ends (or 5 into the course when the laps are not the saved ones,
 * CarCourse.safe_laps_done / safe_line_crossings), not 20 before or after a change of the track's cross-section
 * (courses 0x10 and 0x1C: also 40 before a split and 20 after a merge), not within 100 before a break of the track
 * (then on to the start of the node after it), not within 5 after a break, and out of some course-specific nodes and
 * distance ranges. Then it drops the machine from 1000 above onto the nearest course segment at world x `x` / z `z`
 * (when given) and aligns it to the surface under its four contact points (Car.contact_points[].local_pos). On
 * course 0xA some nodes place it 35 to the side. Finally it is raised by 1 (0.1 in story mode unless
 * CAR_FLAG_STARTED is set). */
/* @orig main_rel 0x000892FC */
void car_place_on_track(Car* car, const f32* x, const f32* z) {
    /* course 9 / 0xD / 0xF: distance ranges (start, end) a machine is not placed in or within 10 of; it is moved to
     * 10 past their end */
    static const f32 skip_ranges_9[4][2] = {
        {16361.0f, 16361.0f},
        {16661.0f, 16661.0f},
        {16961.0f, 16961.0f},
        {17261.0f, 17261.0f},
    };
    static const f32 skip_ranges_d[7][2] = {
        {6459.0f, 6496.0f},   {7259.0f, 7296.0f},   {8059.0f, 8096.0f},   {13407.0f, 13425.0f},
        {13534.0f, 13552.0f}, {13661.0f, 13679.0f}, {14137.0f, 14152.0f},
    };
    static const f32 skip_range_f[2] = {16954.0f, 16970.0f};
    /* per set of contact points that touched the course (bit i: Car.contact_points[i]; 0xF, 0xE, 0xD, 0xB, 0x7) the two
     * edges (a - b, c - d) whose cross product is the surface normal */
    static const u8 quads[5][4] = {
        {2, 1, 0, 3}, {2, 3, 1, 3}, {0, 2, 3, 2}, {3, 1, 0, 1}, {1, 0, 2, 0},
    };
    CarCourse* course = car->course;
    ColiWork* work;
    MtxPtr mtxa;
    StcoliScratch* lc;
    const ColiCheckpoint* cp;
    const ColiCheckpoint* cp_first;
    const ColiCheckpoint* cp_last;
    const u8* quad;
    Vec pos;
    Vec prev;
    Vec corners[4];
    Vec hit_normal;
    Vec up;
    Vec edge;
    Vec side;
    Vec fwd;
    f32 t;
    f32 probe_t;
    f32 hit_t;
    f32 dist;
    f32 lateral;
    f32 frac;
    f32 dist_first;
    f32 dist_last;
    f32 len_side;
    f32 len_fwd;
    s32 node;
    s32 node_count;
    s32 probe;
    s32 seg;
    s32 cur;
    s32 next;
    s32 i;
    u32 ui;
    s32 first = 0; /* port: initialised; only read when lateral is set, which always sets them */
    s32 last = 0;
    u32 flags;
    u32 mask;
    BOOL hit;
    BOOL low;

    if (g_coli_course == NULL || course == NULL || course->safe_node < 0) {
        mathutil_mtxA_from_translate_xyz(0.0f, 1.0f, -0.1f);
        return;
    }
    node_count = g_coli_course->track_node_count;
    node = course->safe_node;
    t = course->safe_node_t;
    dist = car_track_node_dist(node, t);
    if (course->laps_done > course->safe_laps_done || course->line_crossings > course->safe_line_crossings) {
        dist = 5.0f;
        node = coli_track_find_node_at_dist(&t, node, dist);
    } else {
        course->laps_done = course->safe_laps_done;
        course->line_crossings = course->safe_line_crossings;
    }

    /* not within 5 of the ends of the course */
    if (g_coli_course->is_loop) {
        if (5.0f > dist) {
            dist = 5.0f;
            node = coli_track_find_node_at_dist(&t, node, dist);
        } else if (5.0f > g_coli_course->length[0] - dist) {
            dist = g_coli_course->length[0] - 5.0f;
            node = coli_track_find_node_at_dist(&t, node, dist);
        }
    } else if (5.0f > dist || 5.0f > g_coli_course->length[0] - dist) {
        if (course->safe_pos.z < 0.0f) {
            dist = 5.0f;
            node = coli_track_find_node_at_dist(&t, node, dist);
        } else {
            dist = g_coli_course->length[0] - 5.0f;
            node = coli_track_find_node_at_dist(&t, node, dist);
        }
    }

    /* not 20 before or after a change of the cross-section */
    probe = coli_track_find_node_at_dist(&probe_t, node, 20.0f + dist);
    if (probe != node && !coli_track_nodes_round_compatible(probe, node, node_count)) {
        dist -= 20.0f;
        node = coli_track_find_node_at_dist(&t, node, dist);
    }
    probe = coli_track_find_node_at_dist(&probe_t, node, dist - 20.0f);
    if (probe != node && !coli_track_nodes_round_compatible(probe, node, node_count)) {
        dist = 20.0f + dist;
        node = coli_track_find_node_at_dist(&t, node, dist);
    }
    if (stage_get_course() == 0x10 || stage_get_course() == 0x1C) {
        probe = coli_track_find_node_at_dist(&probe_t, node, 40.0f + dist);
        if (probe != node && !coli_track_nodes_no_split(probe, node, node_count)) {
            dist -= 40.0f;
            node = coli_track_find_node_at_dist(&t, node, dist);
        }
        probe = coli_track_find_node_at_dist(&probe_t, node, dist - 20.0f);
        if (probe != node && !coli_track_nodes_no_merge(probe, node, node_count)) {
            dist = 20.0f + dist;
            node = coli_track_find_node_at_dist(&t, node, dist);
        }
    }

    /* not within 100 before a break of the track (nodes that are not linked): on to the start of the node after the
     * break */
    probe = coli_track_find_node_at_dist(&probe_t, node, 100.0f + dist);
    if (probe != node && !coli_track_nodes_linked(probe, node, node_count)) {
        for (i = 0; i < node_count; i++) {
            cur = (node + (i + node_count)) % node_count;
            next = (cur + 1) % node_count;
            cp = g_coli_course->track_nodes[cur].checkpoints;
            if (next == 0) {
                break;
            }
            if (cp->link_end == 0 || (next == 0x8C && stage_get_course() == 3)) {
                t = 0.0f;
                node = next;
                dist = car_track_node_dist(next, t);
                break;
            }
        }
    }
    /* not within 5 after a break */
    probe = coli_track_find_node_at_dist(&probe_t, node, dist - 5.0f);
    if (probe != node && !coli_track_nodes_linked(probe, node, node_count)) {
        dist = 5.0f + dist;
        node = coli_track_find_node_at_dist(&t, node, dist);
    }

    /* course-specific places */
    if (stage_get_course() == 3 && (node == 0x3F || node == 0x3E)) {
        t = 0.0f;
        node = 0x40;
        dist = car_track_node_dist(0x40, t);
    }
    if (stage_get_course() == 0x23 && (node == 0x90 || (node == 0x91 && t < 0.1f))) {
        t = 0.1f;
        node = 0x91;
        dist = car_track_node_dist(0x91, t);
    }
    if (stage_get_course() == 9) {
        for (ui = 0; ui < 4; ui++) {
            if (skip_ranges_9[ui][0] - 10.0f < dist && 10.0f + skip_ranges_9[ui][1] > dist) {
                node = coli_track_find_node_at_dist(&t, node, 10.0f + skip_ranges_9[ui][1]);
                dist = car_track_node_dist(node, t);
            }
        }
    }
    if (stage_get_course() == 0xD) {
        for (ui = 0; ui < 7; ui++) {
            if (skip_ranges_d[ui][0] - 10.0f < dist && 10.0f + skip_ranges_d[ui][1] > dist) {
                node = coli_track_find_node_at_dist(&t, node, 10.0f + skip_ranges_d[ui][1]);
                dist = car_track_node_dist(node, t);
            }
        }
    }
    if (stage_get_course() == 0xF) {
        if (skip_range_f[0] - 10.0f < dist && 10.0f + skip_range_f[1] > dist) {
            node = coli_track_find_node_at_dist(&t, node, 10.0f + skip_range_f[1]);
        }
    }

    /* drop the machine from 1000 above onto the nearest segment of the track there */
    work = coli_get_work();
    coli_track_search_node(node, NULL, t);
    seg = coli_work_nearest_seg(&course->safe_pos);
    if (stage_get_course() == 0x1B && seg == 2) {
        seg = 1;
    }
    mathutil_mtxA_from_mtx(work->segs[seg].mtx);
    mtxa = mathutil_scratch()->mtxa;
    if (x != NULL) {
        mtxa[0][3] = *x;
    }
    if (z != NULL) {
        mtxa[2][3] = *z;
    }
    for (i = 0; i < work->seg_count; i++) {
        course->seg_nodes[i] = node;
        course->seg_node_t[i] = t;
    }
    mathutil_mtxA_tf_point_xyz(&prev, 0.0f, 1000.0f, 0.0f);
    mathutil_mtxA_tf_point_xyz(&pos, 0.0f, -1000.0f, 0.0f);
    flags = CAR_PLACE_PROBE_FLAGS;
    if (seg < 4) {
        flags |= 0x80000000u >> seg;
    }
    mathutil_mtxA_push();
    hit = coli_course_hit(&pos, &prev, &hit_t, &hit_normal, flags, course->seg_nodes, work->seg_count, NULL, NULL, car);
    mathutil_mtxA_peek();
    if (!hit) {
        hit = coli_course_hit(&pos, &prev, &hit_t, &hit_normal, flags & 0x07FFFFFFu, course->seg_nodes, work->seg_count,
                              NULL, NULL, car);
    }
    mathutil_mtxA_pop();
    if (hit) {
        mathutil_mtxA_sq_from_mtx(work->segs[work->hits[3].branch].mtx);
        mtxa[0][3] = pos.x;
        mtxa[1][3] = pos.y;
        mtxa[2][3] = pos.z;
        course->safe_node = work->hits[3].node;
        course->safe_node_t = work->hits[3].node_t;

        /* the course surface 100 above / below each contact point */
        mask = 0;
        quad = NULL;
        for (i = 0; i < 4; i++) {
            const CarContactPoint* point = &car->contact_points[i];

            mathutil_mtxA_tf_point_xyz(&corners[i], point->local_pos.x, point->local_pos.y - 100.0f,
                                       point->local_pos.z);
            mathutil_mtxA_tf_point_xyz(&prev, point->local_pos.x, 100.0f + point->local_pos.y, point->local_pos.z);
            mathutil_mtxA_push();
            if (coli_course_hit(&corners[i], &prev, &hit_t, &hit_normal, CAR_PLACE_PROBE_FLAGS, course->seg_nodes,
                                work->seg_count, NULL, NULL, car)) {
                mask |= 1u << i;
            }
            mathutil_mtxA_pop();
        }
        if (mask == 0xF) {
            quad = quads[0];
        } else if (mask == 0xE) {
            quad = quads[1];
        } else if (mask == 0xD) {
            quad = quads[2];
        } else if (mask == 0xB) {
            quad = quads[3];
        } else if (mask == 0x7) {
            quad = quads[4];
        }
        if (quad != NULL) {
            /* up: the normal of the surface; side = up x z axis, forward = side x up (all normalised) */
            up.x = corners[quad[0]].x - corners[quad[1]].x;
            up.y = corners[quad[0]].y - corners[quad[1]].y;
            up.z = corners[quad[0]].z - corners[quad[1]].z;
            edge.x = corners[quad[2]].x - corners[quad[3]].x;
            edge.y = corners[quad[2]].y - corners[quad[3]].y;
            edge.z = corners[quad[2]].z - corners[quad[3]].z;
            {
                Vec a = up;

                up.x = ppc_fnmsubs(a.z, edge.y, a.y * edge.z);
                up.y = ppc_fnmsubs(a.x, edge.z, a.z * edge.x);
                up.z = ppc_fnmsubs(a.y, edge.x, a.x * edge.y);
            }
            if (isfinite(mathutil_vec_normalize_len(&up))) {
                fwd.x = mtxa[0][2];
                fwd.y = mtxa[1][2];
                fwd.z = mtxa[2][2];
                side.x = ppc_fnmsubs(up.z, fwd.y, up.y * fwd.z);
                side.y = ppc_fnmsubs(up.x, fwd.z, up.z * fwd.x);
                side.z = ppc_fnmsubs(up.y, fwd.x, up.x * fwd.y);
                len_side = mathutil_vec_normalize_len(&side);
                fwd.x = ppc_fnmsubs(side.z, up.y, side.y * up.z);
                fwd.y = ppc_fnmsubs(side.x, up.z, side.z * up.x);
                fwd.z = ppc_fnmsubs(side.y, up.x, side.x * up.y);
                len_fwd = mathutil_vec_normalize_len(&fwd);
                if (isfinite(len_side) && isfinite(len_fwd)) {
                    mtxa[0][0] = side.x;
                    mtxa[0][1] = up.x;
                    mtxa[0][2] = fwd.x;
                    mtxa[1][0] = side.y;
                    mtxa[1][1] = up.y;
                    mtxa[1][2] = fwd.y;
                    mtxa[2][0] = side.z;
                    mtxa[2][1] = up.z;
                    mtxa[2][2] = fwd.z;
                }
            }
        }
    } else {
        course->safe_node = node;
        course->safe_node_t = t;
    }

    /* course 0xA: in some node ranges the machine is placed 35 to the side, less towards their ends */
    lateral = 0.0f;
    if (stage_get_course() == 0xA) {
        if (node >= 0x7F && node <= 0x81) {
            lateral = -35.0f;
            first = 0x7F;
            last = 0x81;
        } else if (node >= 0x85 && node <= 0x87) {
            lateral = -35.0f;
            first = 0x85;
            last = 0x87;
        } else if (node >= 0x8B && node <= 0x8D) {
            lateral = -35.0f;
            first = 0x8B;
            last = 0x8D;
        } else if (node >= 0x82 && node <= 0x84) {
            lateral = 35.0f;
            first = 0x82;
            last = 0x84;
        } else if (node >= 0x88 && node <= 0x8A) {
            lateral = 35.0f;
            first = 0x88;
            last = 0x8A;
        }
        if (0.0f != lateral) {
            lc = (StcoliScratch*)g_lc_work;
            lc->tmp.x = mathutil_scratch()->mtxa[0][3];
            lc->tmp.y = mathutil_scratch()->mtxa[1][3];
            lc->tmp.z = mathutil_scratch()->mtxa[2][3];
            cp_first = g_coli_course->track_nodes[first].checkpoints;
            cp_last = g_coli_course->track_nodes[last].checkpoints;
            dist_first = cp_first->plane_start.d + ppc_dot3(lc->tmp.x, lc->tmp.y, lc->tmp.z,
                                                            cp_first->plane_start.normal.x,
                                                            cp_first->plane_start.normal.y,
                                                            cp_first->plane_start.normal.z);
            dist_last = cp_last->plane_end.d + ppc_dot3(lc->tmp.x, lc->tmp.y, lc->tmp.z, cp_last->plane_end.normal.x,
                                                        cp_last->plane_end.normal.y, cp_last->plane_end.normal.z);
            frac = car_clamp01(dist_first / (dist_first + dist_last));
            lateral -= lateral * fabs(2.0f * frac - 1.0f);
        }
    }
    low = FALSE;
    if (g_game_mode == MD_STORY && !(car->flags & CAR_FLAG_STARTED)) {
        low = TRUE;
    }
    mathutil_mtxA_translate_xyz(lateral, low ? 0.1f : 1.0f, 0.0f);
}

/* car_place_on_track at the machine's course position (stcoli.c main_rel 0x2BF8C). */
/* @orig main_rel 0x0008A168 */
void car_place_on_track_center(Car* car) { car_place_on_track(car, NULL, NULL); }

/* car_course_update copies the course segment found under the machine (a ColiSegment) over the start of its
 * CarCourse, which has the same layout. */
_Static_assert(offsetof(CarCourse, research) == sizeof(ColiSegment), "CarCourse starts with a ColiSegment");

/* Sets min / sec / msec of a race time from its frames and fraction (99:59.999 from CAR_TIME_FRAMES_MAX on).
 * Inlined by the original. */
static inline void car_time_split(CarTime* time) {
    u32 frames = time->frames;
    f32 frac;
    u32 min;
    u32 sec;
    u32 msec;

    if (frames >= CAR_TIME_FRAMES_MAX) {
        time->min = 99;
        time->sec = 59;
        time->msec = 999;
        return;
    }
    frac = time->frac;
    if (frac >= 1.0f) {
        frac -= 1.0f;
        frames++;
    }
    min = frames / 3600;
    if (min >= 100) {
        time->min = 99;
        time->sec = 59;
        time->msec = 999;
        return;
    }
    time->min = (u8)min;
    frames -= min * 3600;
    sec = frames / 60;
    time->sec = (u8)sec;
    frames -= sec * 60;
    msec = (u32)(1000.0f * (((f32)frames + frac) / 60.0f));
    if (msec > 999) {
        msec = 999;
    }
    time->msec = (u16)msec;
}

/* dst = a + b (dst may be a); the minutes / seconds / milliseconds are added and carried separately, 99:59.999 at
 * most. Inlined by the original. */
static inline void car_time_add(CarTime* dst, const CarTime* a, const CarTime* b) {
    dst->frames = a->frames + b->frames;
    dst->frac = a->frac + b->frac;
    if (dst->frac >= 1.0f) {
        dst->frac = dst->frac - 1.0f;
        dst->frames++;
    }
    dst->min = (u8)(a->min + b->min);
    dst->sec = (u8)(a->sec + b->sec);
    dst->msec = (u16)(a->msec + b->msec);
    while (dst->msec >= 1000) {
        dst->msec -= 1000;
        dst->sec++;
    }
    while (dst->sec >= 60) {
        dst->sec -= 60;
        dst->min++;
    }
    if (dst->min >= 100) {
        dst->msec = 999;
        dst->sec = 59;
        dst->min = 99;
    }
}

/* Whether a machine is more than 200 below the track around track node `node`: for every checkpoint of the next
 * node, of the node itself and of the previous one (the course has `node_count` nodes) it is more than 200 below
 * the checkpoint's end (next node) / start (previous node) / both ends (the node) and further than 200 from that
 * point (from the line between both ends). Inlined twice by car_course_update. */
static BOOL car_is_below_track(const Car* car, s32 node, s32 node_count) {
    const ColiTrackNode* tn;
    const ColiCheckpoint* cp;
    Vec closest;
    f32 dx;
    f32 dy;
    f32 dz;
    s32 d;
    s32 i;

    for (d = -1; d <= 1; d++) {
        tn = &g_coli_course->track_nodes[(node_count + (node - d)) % node_count];
        for (i = 0; i < tn->checkpoint_count; i++) {
            cp = &tn->checkpoints[i];
            if (d == -1) {
                if (car->pos.y > cp->pos_end.y - 200.0f) {
                    return FALSE;
                }
                dy = car->pos.y - cp->pos_end.y;
                dx = car->pos.x - cp->pos_end.x;
                dz = car->pos.z - cp->pos_end.z;
                if (ppc_len2(dx, dy, dz) <= 40000.0f) {
                    return FALSE;
                }
            } else if (d == 1) {
                if (car->pos.y > cp->pos_start.y - 200.0f) {
                    return FALSE;
                }
                dy = car->pos.y - cp->pos_start.y;
                dx = car->pos.x - cp->pos_start.x;
                dz = car->pos.z - cp->pos_start.z;
                if (ppc_len2(dx, dy, dz) <= 40000.0f) {
                    return FALSE;
                }
            } else {
                if (car->pos.y > cp->pos_end.y - 200.0f) {
                    return FALSE;
                }
                if (car->pos.y > cp->pos_start.y - 200.0f) {
                    return FALSE;
                }
                if (200.0f >= coli_point_segment_dist(&car->pos, &cp->pos_start, &cp->pos_end, &closest)) {
                    return FALSE;
                }
            }
        }
    }
    return TRUE;
}

/* car_course_update without a race set-up (the lap clock does not run). */
/* @orig main_rel 0x0008A190 */
void car_course_update_simple(Car* car, s32 reset) { car_course_update(car, reset, NULL); }

/* Updates where a machine is on the course (Car.course) every frame:
 * - the track node: followed from the previous frame (nodes[], from the machine's own node Car.ground_node when
 *   CAR_FLAG2_PHYSICS_RAN is set and Car.ground_proximity is above 0, or after a reset) or searched from scratch
 * (alt_nodes[], preferred when found; course 0x1D first searches from the followed node). After a reset (`reset`, or no
 * node yet) it starts from the last safe position (CarCourse.safe_node / safe_pos; CarCourse.research: from the
 * machine's position). When the machine's own node lies more than 1000 (course 3: 1500) further along the course than
 * the followed node minus the straight distance, it jumped ahead (stcoli.c main_rel 0x25004 then handles it);
 * - the node of every parallel branch (track_node[1..]) and the segments under the machine (the nearest one is
 *   copied to the start of CarCourse);
 * - CAR_FLAG_OFF_COURSE when the machine is more than 200 below the track around both nodes (car_is_below_track);
 * - the facing test: reverse_count counts the frames facing backwards (wrong_way after 30);
 * - unless CAR_FLAG_OUT_OF_RACE is set: the distance within the lap (lap_distance) and the start/goal line crossings
 *   (line_crossings, with the laps laps_done), the lap times (lap_times: the current one counts up while
 *   GameSettings.race_clock is set, the fraction of the frame before the line is carried over), the best lap and the
 *   race time;
 * - the last safe position (CarCourse.seg_nodes .. safe_line_crossings) unless the machine fell, jumped or must not
 * record. */
/* @orig main_rel 0x0008A1B4 */
void car_course_update(Car* car, s32 reset, GameSettings* settings) {
    CarCourse* course = car->course;
    CarCourse* rec;
    StcoliScratch* lc;
    ColiWork* work;
    const ColiCheckpoint* cp;
    const ColiCheckpoint* line;
    Vec point;
    f32 t;
    f32 jump;
    f32 dist;
    f32 prev_dist;
    /* port: initialised; they are only read after a line crossing was found, which sets them */
    f32 side = 0.0f;
    f32 prev_side = 0.0f;
    f32 frac;
    f32 near_dist;
    s32 node_count;
    s32 no_record;
    s32 use_own_node;
    s32 jumped;
    s32 nearest;
    s32 lap_changed;
    s32 seg;
    s32 b;
    s32 node;
    s8 dir = 0;

    if (course == NULL || g_coli_course == NULL) {
        return;
    }
    node_count = g_coli_course->track_node_count;
    if (node_count == 0) {
        return;
    }
    if (course->research != 0) {
        course->prev_pos = car->pos;
    }
    if (reset != 0) {
        no_record = 0;
        use_own_node = 1;
    } else if (car->flags2 & CAR_FLAG2_PHYSICS_RAN) {
        no_record = car->flags & CAR_FLAG_AIRBORNE;
        use_own_node = car->ground_proximity > 0.0f;
    } else {
        no_record = 1;
        use_own_node = 0;
    }
    jumped = 0;
    if (reset == 0 && !(car->flags & CAR_FLAG_FINISHED) && course->lap_times[0].frames < CAR_TIME_FRAMES_MAX &&
        settings != NULL && settings->race_clock != 0) {
        course->lap_times[0].frames++;
    }

    /* the followed track node */
    if (*course->track_node < 0) {
        course->search_pos = course->safe_pos;
        course->nodes[0] = course->safe_node;
        course->node_t[0] = course->safe_node_t;
        if (course->nodes[0] < 0) {
            course->nodes[0] = 0;
        }
        if (course->research != 0) {
            course->search_pos = car->pos;
            if (stage_get_course() == 0x2A) {
                course->nodes[0] = coli_track_find_nearest_node(&course->search_pos, &course->node_t[0]);
            } else {
                course->nodes[0] = coli_track_locate(&course->search_pos, &course->node_t[0]);
            }
        }
        no_record = 0;
        course->research = 0;
        use_own_node = 1;
        reset = 1;
    } else {
        if (use_own_node != 0 && car->ground_node >= 0) {
            course->alt_nodes[0] = car->ground_node;
            course->alt_node_t[0] = car->ground_node_t;
            if (!(car->flags & CAR_FLAG_NON_RACER) && course->nodes[0] < course->alt_nodes[0]) {
                f32 dx = course->search_pos.x - car->pos.x;
                f32 dy = course->search_pos.y - car->pos.y;
                f32 dz = course->search_pos.z - car->pos.z;
                f32 from = car_track_node_dist(course->nodes[0], course->node_t[0]);
                f32 to = car_track_node_dist(course->alt_nodes[0], course->alt_node_t[0]);

                jump = to - from - mathutil_sqrt(ppc_len2(dx, dy, dz));
                if (stage_get_course() == 3) {
                    if (jump > 1500.0f) {
                        jumped = 1;
                    }
                } else if (jump > 1000.0f) {
                    jumped = 1;
                }
            }
            course->nodes[0] = course->alt_nodes[0];
        }
        course->search_pos = car->pos;
        course->nodes[0] = coli_track_update_node(&course->search_pos, &course->node_t[0], course->nodes[0]);
    }

    /* the track node searched from scratch */
    if (use_own_node != 0) {
        course->track_node = course->nodes;
        course->track_t = course->node_t;
        course->alt_nodes[0] = -1;
    } else {
        if (stage_get_course() == 0x1D) {
            course->alt_nodes[0] = coli_track_find_node_first(&car->pos, &course->alt_node_t[0], *course->track_node);
            if (course->alt_nodes[0] < 0) {
                course->alt_nodes[0] = coli_track_find_nearest_node(&car->pos, &course->alt_node_t[0]);
            }
        } else {
            course->alt_nodes[0] = coli_track_find_nearest_node(&car->pos, &course->alt_node_t[0]);
        }
        if (course->alt_nodes[0] >= 0) {
            course->track_node = course->alt_nodes;
            course->track_t = course->alt_node_t;
        } else {
            course->track_node = course->nodes;
            course->track_t = course->node_t;
            course->alt_nodes[0] = -1;
        }
    }

    /* the other branches of the track node (the original also looks for the branch nearest to the machine here, but
     * never uses the result: the loop below repeats it for nodes[]) */
    course->containing_nodes[0] = coli_track_node_contains(&car->pos, *course->track_node, 0);
    node = *course->track_node;
    if (node >= 0) {
        f32 unused_near_dist = 0.0f;
        s32 unused_nearest = 0;

        for (b = 1; b < g_coli_course->track_nodes[node].checkpoint_count; b++) {
            seg = coli_track_find_node_from(&car->pos, &t, *course->track_node, b, &point);
            if (seg < 0) {
                course->track_node[b] = course->track_node[0];
                course->track_t[b] = course->track_t[0];
            } else {
                f32 dx;
                f32 dy;
                f32 dz;
                f32 d;

                course->track_node[b] = seg;
                course->track_t[b] = t;
                dx = car->pos.x - point.x;
                dy = car->pos.y - point.y;
                dz = car->pos.z - point.z;
                d = ppc_len2(dx, dy, dz);
                if (unused_nearest <= 0 || unused_near_dist >= d) {
                    unused_nearest = b;
                    unused_near_dist = d;
                }
            }
            course->containing_nodes[b] = coli_track_node_contains(&car->pos, course->track_node[b], b);
        }
        course->branch_count = g_coli_course->track_nodes[node].checkpoint_count;
    } else {
        course->branch_count = 0;
    }

    /* the other branches of the followed node, and the branch nearest to the machine */
    node = course->nodes[0];
    if (node >= 0) {
        near_dist = 0.0f;
        nearest = 0;
        for (b = 1; b < g_coli_course->track_nodes[node].checkpoint_count; b++) {
            seg = coli_track_find_node_from(&car->pos, &t, course->nodes[0], b, &point);
            if (seg < 0) {
                course->nodes[b] = course->nodes[0];
                course->node_t[b] = course->node_t[0];
            } else {
                f32 dx;
                f32 dy;
                f32 dz;
                f32 d;

                course->nodes[b] = seg;
                course->node_t[b] = t;
                dx = car->pos.x - point.x;
                dy = car->pos.y - point.y;
                dz = car->pos.z - point.z;
                d = ppc_len2(dx, dy, dz);
                if (nearest <= 0 || near_dist >= d) {
                    nearest = b;
                    near_dist = d;
                }
            }
        }
    } else {
        nearest = 0;
    }

    /* fell off the course */
    if (course->nodes[0] < 0 || car_is_below_track(car, course->nodes[0], node_count)) {
        if (course->alt_nodes[0] < 0 || car_is_below_track(car, course->alt_nodes[0], node_count)) {
            car->flags |= CAR_FLAG_OFF_COURSE;
        }
    }

    /* the course segments under the machine. port: the original passes Car.curve_cache as the position, which
     * coli_track_search_node does not read */
    work = coli_get_work();
    if (course->alt_nodes[0] < 0 || course->alt_nodes[0] == course->nodes[0]) {
        coli_track_search_node(course->track_node[nearest], NULL, course->track_t[nearest]);
    } else {
        coli_track_search_node(course->nodes[0], NULL, course->node_t[0]);
    }
    seg = coli_work_nearest_seg(&car->pos);
    course->seg_count = work->seg_count;
    course->seg_index = seg;
    memcpy(course, &work->segs[seg], sizeof(ColiSegment));

    /* facing backwards */
    if (!(car->flags & (CAR_FLAG_SIDE_ATTACK | CAR_FLAG_AIRBORNE))) {
        mathutil_mtxA_push();
        mathutil_mtxA_sq_from_mtx(car->orientation);
        lc = (StcoliScratch*)g_lc_work;
        lc->tmp.x = -1.0f * mathutil_scratch()->mtxa[0][2];
        lc->tmp.y = -1.0f * mathutil_scratch()->mtxa[1][2];
        lc->tmp.z = -1.0f * mathutil_scratch()->mtxa[2][2];
        if (0.0f > ppc_dot3(course->forward.x, course->forward.y, course->forward.z, lc->tmp.x, lc->tmp.y, lc->tmp.z)) {
            course->reverse_count++;
        } else {
            course->reverse_count--;
        }
        mathutil_mtxA_pop();
    } else {
        course->reverse_count--;
    }
    course->wrong_way_changed = 0;
    if (course->reverse_count >= 30) {
        if (course->wrong_way == 0) {
            course->wrong_way = 1;
            course->wrong_way_changed = 1;
        }
        course->reverse_count = 30;
    } else if (course->reverse_count <= 0) {
        if (course->wrong_way != 0) {
            course->wrong_way = 0;
            course->wrong_way_changed = 1;
        }
        course->reverse_count = 0;
    }

    if (!(car->flags & CAR_FLAG_OUT_OF_RACE)) {
        /* the distance within the lap */
        prev_dist = course->lap_distance;
        course->lap_length = g_coli_course->length[0];
        if (course->nodes[0] < 0) {
            prev_dist = 0.0f;
            course->lap_distance = 0.0f;
        } else {
            /* port note: the original indexes the branches with the index of the nearest segment */
            if (course->nodes[seg] < 0) {
                seg = 0;
            }
            cp = &g_coli_course->track_nodes[course->nodes[seg]].checkpoints[seg];
            course->lap_distance = cp->dist_start + course->node_t[seg] * (cp->dist_end - cp->dist_start);
        }

        /* the start/goal line: z = 0 at the first checkpoint, or on a closed circuit also the end plane of the
         * last node; tested near the ends of the lap or when the laps differ from the safe position's */
        lap_changed = 1;
        dist = course->lap_distance;
        if (course->safe_laps_done == course->laps_done && course->safe_line_crossings == course->line_crossings) {
            lap_changed = 0;
        }
        if (g_coli_course->is_loop) {
            line = g_coli_course->track_nodes[0].checkpoints;
            if (lap_changed != 0 || (fabs(dist) < 50.0 && fabs(prev_dist) < 50.0)) {
                side = car->pos.z;
                prev_side = course->prev_pos.z;
                if (side < 0.0f && !(prev_side < 0.0f)) {
                    if (-1.0f < car->pos.y - line->pos_start.y || -1.0f < course->prev_pos.y - line->pos_start.y ||
                        stage_get_course() == 0x21 || stage_get_course() == 0x29) {
                        dir = 1;
                    }
                } else if (!(side < 0.0f) && prev_side < 0.0f) {
                    dir = -1;
                }
            }
            if (dir == 0) {
                line = g_coli_course->track_nodes[node_count - 1].checkpoints;
                if (lap_changed != 0 ||
                    (fabs(course->lap_length - dist) < 50.0 && fabs(course->lap_length - prev_dist) < 50.0)) {
                    side = line->plane_end.d + ppc_dot3(car->pos.x, car->pos.y, car->pos.z, line->plane_end.normal.x,
                                                        line->plane_end.normal.y, line->plane_end.normal.z);
                    prev_side = line->plane_end.d + ppc_dot3(course->prev_pos.x, course->prev_pos.y, course->prev_pos.z,
                                                             line->plane_end.normal.x, line->plane_end.normal.y,
                                                             line->plane_end.normal.z);
                    if (side < 0.0f && !(prev_side < 0.0f)) {
                        if (-1.0f < car->pos.y - line->pos_end.y || -1.0f < course->prev_pos.y - line->pos_end.y ||
                            stage_get_course() == 0x21 || stage_get_course() == 0x29) {
                            dir = 1;
                        }
                    } else if (!(side < 0.0f) && prev_side < 0.0f) {
                        dir = -1;
                    }
                }
            }
        } else {
            line = g_coli_course->track_nodes[0].checkpoints;
            if (lap_changed != 0 || ((dist < 50.0f || course->lap_length - dist < 50.0f) &&
                                     (prev_dist < 50.0f || course->lap_length - prev_dist < 50.0f))) {
                side = car->pos.z;
                prev_side = course->prev_pos.z;
                if (side < 0.0f && !(prev_side < 0.0f)) {
                    if (-1.0f < car->pos.y - line->pos_start.y || -1.0f < course->prev_pos.y - line->pos_start.y ||
                        stage_get_course() == 0x21) {
                        dir = 1;
                    }
                } else if (!(side < 0.0f) && prev_side < 0.0f) {
                    dir = -1;
                }
            }
        }

        /* a crossing: count it, and when a new lap is reached close the lap time */
        if (dir != 0 && !(car->flags & CAR_FLAG_FINISHED) && (car->flags2 & CAR_FLAG2_PHYSICS_RAN) &&
            course->safe_node >= 0) {
            frac = 0.0f;
            if (dir > 0) {
                course->line_crossings++;
            } else {
                course->line_crossings--;
            }
            if (course->line_crossings > 10000) {
                course->line_crossings = 10000;
            }
            if (course->line_crossings < -1) {
                course->line_crossings = -1;
            }
            if (course->laps_done - course->line_crossings > 1) {
                course->line_crossings = course->laps_done - 1;
            }
            if (course->laps_done < course->line_crossings) {
                course->laps_done = course->line_crossings;
                if (course->line_crossings != 0) {
                    /* the part of the frame after the line belongs to the next lap */
                    frac = (f32)fabs(prev_side) / ((f32)fabs(side) + (f32)fabs(prev_side));
                    if (!isfinite(frac)) {
                        frac = 0.0f;
                    } else if (frac < 0.0f) {
                        frac = 0.0f;
                    } else if (frac > 1.0f) {
                        frac = 1.0f;
                    }
                    if (course->lap_times[0].frames < CAR_TIME_FRAMES_MAX) {
                        course->lap_times[0].frames--;
                        course->lap_times[0].frac += frac;
                    } else {
                        course->lap_times[0].frames = CAR_TIME_FRAMES_MAX;
                        course->lap_times[0].frac = 0.0f;
                    }
                    if (course->lap_times[0].frac >= 1.0f) {
                        course->lap_times[0].frac = course->lap_times[0].frac - 1.0f;
                        course->lap_times[0].frames++;
                    }
                    car_time_split(&course->lap_times[0]);
                }
                for (b = (s32)(sizeof(course->lap_times) / sizeof(course->lap_times[0])) - 1; b > 0; b--) {
                    car_time_copy(&course->lap_times[b], &course->lap_times[b - 1]);
                }
                if ((course->best_lap_time.frames == 0 && 0.0f == course->best_lap_time.frac) ||
                    course->lap_times[0].frames < course->best_lap_time.frames ||
                    (course->lap_times[0].frames == course->best_lap_time.frames &&
                     course->lap_times[0].frac < course->best_lap_time.frac)) {
                    car_time_copy(&course->best_lap_time, &course->lap_times[0]);
                    course->best_lap = (u8)((course->laps_done > 0) ? course->laps_done - 1 : 0);
                }
                car_time_add(&course->total_time, &course->total_time, &course->lap_times[0]);
                car_time_clear(&course->lap_times[0]);
                course->lap_times[0].frac = 1.0f - frac;
                if (course->lap_times[0].frac >= 1.0f) {
                    course->lap_times[0].frac = course->lap_times[0].frac - 1.0f;
                    course->lap_times[0].frames++;
                }
                course->gates_left = (u32)-1;
                car->flags |= CAR_FLAG_NEW_LAP;
            }
        }
        if (course->laps_done == course->line_crossings) {
            coli_course_cross_gate(&car->pos, &car->prev_pos, &course->gates_left);
        }
        car_time_split(&course->lap_times[0]);
        car_time_add(&course->race_time, &course->total_time, &course->lap_times[0]);
        if (g_coli_course->is_loop) {
            course->distance = course->lap_distance;
        } else {
            course->distance = course->lap_distance + course->lap_length * (f32)course->line_crossings;
        }
    }

    if (jumped != 0 && dir >= 0) {
        coli_car_fall_off(car);
    }
    if (car->flags2 & CAR_FLAG2_PHYSICS_RAN) {
        course->prev_pos = car->pos;
    }
    /* the last safe position */
    if (!(car->flags & CAR_FLAG_OFF_COURSE) && jumped == 0 && no_record == 0) {
        rec = car->course;
        if (rec != NULL) {
            for (b = 0; b < CAR_COURSE_SEG_NUM; b++) {
                rec->seg_nodes[b] = rec->track_node[b];
                rec->seg_node_t[b] = rec->track_t[b];
            }
            rec->safe_node = car->ground_node;
            rec->safe_node_t = car->ground_node_t;
            rec->safe_pos = car->pos;
            rec->safe_laps_done = rec->laps_done;
            rec->safe_line_crossings = rec->line_crossings;
        }
    }
    if (reset != 0) {
        course->safe_node = -1;
    }
}

/* car_rank_init without a race set-up. */
/* @orig main_rel 0x0008B880 */
void car_rank_reset(void) { car_rank_init(NULL); }

/* Resets the ranking (machines in their index order, the pair tables cleared, the players' ranks those of machine
 * 0) and ranks the machines (car_rank_update). */
/* @orig main_rel 0x0008B8A4 */
void car_rank_init(GameSettings* settings) {
    s32 i;

    for (i = 0; i < CAR_RACER_MAX; i++) {
        s_car_grid_pos[i] = (u8)i;
        s_car_grid_order[i] = (u8)i;
    }
    lcmem_fill(s_car_pair_distance, 0, sizeof(s_car_pair_distance));
    lcmem_fill(s_car_pair_lateral, 0, sizeof(s_car_pair_lateral));
    s_car_players_best_racer = 0;
    s_car_players_worst_racer = 0;
    s_car_players_best_rank = 1;
    s_car_players_worst_rank = 1;
    if (s_cars != NULL && s_cars[0].course != NULL) {
        s_car_players_best_rank = s_cars[0].course->rank;
        s_car_players_worst_rank = s_cars[0].course->rank;
    }
    car_rank_update(settings);
}

/* The index of the pair of machines a < b in the per-pair tables (s_car_pair_distance, s_car_pair_lateral). */
static inline u32 car_pair_index(u32 a, u32 b) { return (b - a) + (a * CAR_RACER_MAX - a * (a + 1) / 2) - 1; }

/* Measures where a machine is across the course (car_rank_update; inlined there): its yaw against the course
 * segment under it (CarCourse.angle), the width of the course surface across (surface_width) and the machine's lateral
 * position on it (lateral, 0: the centre line). Flat cross-sections (and nearly flat ones: scale.y / scale.x below
 * 0.05) measure straight across; round ones along the arc (by the angle of the machine around the centre, from the
 * bottom); stadium ones along the flat part plus the half circles. COLI_SEG_FLAG_OUTSIDE measures from the top. */
static void car_course_measure(Car* car) {
    CarCourse* course = car->course;
    Vec down;
    Vec local;
    f32 curve;
    f32 angle;
    f32 across;
    f32 half_flat;
    f64 sign;
    u32 flags;

    mathutil_mtxA_sq_from_mtx(car->orientation);
    mathutil_scratch()->mtxa[0][3] = car->pos.x;
    mathutil_scratch()->mtxa[1][3] = car->pos.y;
    mathutil_scratch()->mtxa[2][3] = car->pos.z;
    mathutil_mtxA_to_mtx(car_spare_mtx());
    mathutil_mtxA_from_mtx(course->mtx);
    mathutil_mtxA_rigid_invert();
    if (course->seg_flags & COLI_SEG_SHAPE_FLAT) {
        curve = 1.0f;
    } else {
        curve = course->scale.y / course->scale.x;
        if (curve < 0.05) {
            curve = 0.0f;
        }
    }
    mathutil_mtxA_mult_right(car_spare_mtx());
    course->angle = mathutil_mtxA_get_yaw();
    flags = course->seg_flags;
    if ((flags & COLI_SEG_SHAPE_FLAT) || 0.0f == curve) {
        course->surface_width = course->half_width;
        course->lateral = mathutil_scratch()->mtxa[0][3];
    } else if (flags & COLI_SEG_SHAPE_ROUND) {
        course->surface_width = (f32)(1.5707963705062866 * (course->arc * (course->scale.x + course->scale.y)));
        down.x = 0.0f;
        down.y = -0.5f * course->scale.y;
        down.z = 0.0f;
        local.x = mathutil_scratch()->mtxa[0][3];
        local.y = mathutil_scratch()->mtxa[1][3];
        local.z = mathutil_scratch()->mtxa[2][3];
        sign = (local.x < 0.0f) ? -1.0 : 1.0;
        angle = (f32)(sign * (f64)mathutil_acos(mathutil_vec_dot_normalized(&down, &local)));
        if (flags & COLI_SEG_FLAG_OUTSIDE) {
            angle = (f32)(((angle < 0.0f) ? -1.0 : 1.0) * (32768.0 - fabs(angle)));
        }
        course->lateral = course->surface_width * (angle / (65536.0f * course->arc));
    } else {
        course->surface_width = (1.0f + 2.1415927f * curve) * (course->half_width - course->flat_width);
        down.x = 0.0f;
        down.y = -0.5f * course->height;
        down.z = 0.0f;
        local.x = mathutil_scratch()->mtxa[0][3];
        local.y = mathutil_scratch()->mtxa[1][3];
        local.z = mathutil_scratch()->mtxa[2][3];
        across = (f32)fabs(local.x);
        half_flat = 0.5f * course->flat_width;
        if (across <= half_flat) {
            /* on the flat bottom or top */
            course->surface_width = course->surface_width + 2.0f * course->flat_width;
            if ((local.y >= 0.0f) != (s32)(flags & COLI_SEG_FLAG_OUTSIDE)) {
                across = 0.5f * course->surface_width - across;
            }
            if (local.x < 0.0f) {
                across = -across;
            }
            course->lateral = across;
        } else {
            /* on a half circle */
            if (local.x < 0.0f) {
                local.x = local.x + half_flat;
            } else {
                local.x = local.x - half_flat;
            }
            sign = (local.x < 0.0f) ? -1.0 : 1.0;
            angle = (f32)(sign * (f64)mathutil_acos(mathutil_vec_dot_normalized(&down, &local)));
            if (flags & COLI_SEG_FLAG_OUTSIDE) {
                angle = (f32)(((angle < 0.0f) ? -1.0 : 1.0) * (32768.0 - fabs(angle)));
            }
            course->lateral = (f32)(0.5 * ((angle / 32768.0f) * course->surface_width));
            if (course->lateral < 0.0f) {
                course->lateral = course->lateral - half_flat;
            } else {
                course->lateral = course->lateral + half_flat;
            }
            course->surface_width = course->surface_width + 2.0f * course->flat_width;
        }
    }
}

/* Groups of car_rank_update, ranked in this order. */
#define CAR_RANK_GROUP_FINISHED 0 /* CAR_FLAG_FINISHED: by race time */
#define CAR_RANK_GROUP_RACING 1   /* by distance driven */
/* CAR_FLAG_OUT_OF_RACE: stopped racing (game_car_stopped); by distance driven, not counted as racing (not with
 * GAME_SETTINGS_FLAG_RESTORE: then it stays racing) */
#define CAR_RANK_GROUP_STOPPED 2
/* CAR_FLAG_NON_RACER: always ranked last, by distance driven, not counted as racing */
#define CAR_RANK_GROUP_LAST 3
#define CAR_RANK_GROUP_NUM 4

/* Ranks the machines (CarCourse.rank, s_car_grid_pos / s_car_grid_order; with a race set-up also its rank tables
 * and racer counts): the finished machines by race time, then the racing ones and the two other groups each by
 * distance driven. Then the best and worst rank of the players' machines, the position across the course of every
 * machine (car_course_measure) and the per-pair distance and lateral tables. Nothing without a course. */
/* @orig main_rel 0x0008B9B8 */
void car_rank_update(GameSettings* settings) {
    s32 group[CAR_RACER_MAX];
    f32 key[CAR_RACER_MAX];
    s16 order[CAR_RACER_MAX];
    s8 group_start[CAR_RANK_GROUP_NUM];
    s8 group_end[CAR_RANK_GROUP_NUM];
    Car* cars;
    CarCourse* course;
    CarCourse* other;
    u32 flags;
    f32 best;
    f32 key_tmp;
    f32 lap;
    f32 half;
    f32 d;
    s32 i;
    s32 j;
    s32 g;
    s32 k;
    s32 m;
    s16 order_tmp;
    s8 n;
    s8 best_index;
    s8 racer;
    u8 index;
    u8 rank;

    if (g_coli_course == NULL || g_coli_course->track_node_count == 0) {
        return;
    }
    s_car_racing_num = 0;
    s_car_finished_num = 0;
    for (i = 0; i < s_car_num; i++) {
        flags = s_cars[(s8)s_car_grid_pos[i]].flags;
        if (flags & CAR_FLAG_NON_RACER) {
            group[i] = CAR_RANK_GROUP_LAST;
        } else if (flags & CAR_FLAG_FINISHED) {
            s_car_racing_num++;
            group[i] = CAR_RANK_GROUP_FINISHED;
            s_car_finished_num++;
        } else if ((settings == NULL || !(settings->flags & GAME_SETTINGS_FLAG_RESTORE)) &&
                   (flags & CAR_FLAG_OUT_OF_RACE)) {
            group[i] = CAR_RANK_GROUP_STOPPED;
        } else {
            group[i] = CAR_RANK_GROUP_RACING;
            s_car_racing_num++;
        }
    }
    if (settings != NULL) {
        settings->racers_in_race = s_car_racing_num;
        settings->racers_finished = s_car_finished_num;
    }

    /* collect the groups (in the order of the last ranking) */
    n = 0;
    for (g = 0; g < CAR_RANK_GROUP_NUM; g++) {
        group_start[g] = n;
        for (i = 0; i < s_car_num; i++) {
            if (g == group[i]) {
                index = s_car_grid_pos[i];
                course = s_cars[(s8)index].course;
                if (g == CAR_RANK_GROUP_FINISHED) {
                    key[n] = (f32)course->total_time.frames + course->total_time.frac;
                } else {
                    key[n] = course->distance;
                }
                order[n] = (s8)index;
                n++;
            }
        }
        group_end[g] = n;
    }

    /* selection sort within each group */
    for (g = 0; g < CAR_RANK_GROUP_NUM; g++) {
        for (k = group_start[g]; k < group_end[g]; k++) {
            best = key[k];
            best_index = (s8)k;
            for (m = k + 1; m < group_end[g]; m++) {
                if (g == CAR_RANK_GROUP_FINISHED) {
                    if (best > key[m]) {
                        best = key[m];
                        best_index = (s8)m;
                    }
                } else if (best < key[m]) {
                    best_index = (s8)m;
                    best = key[m];
                }
            }
            if (best_index != k) {
                order_tmp = order[k];
                key_tmp = key[k];
                order[k] = order[best_index];
                key[k] = key[best_index];
                order[best_index] = order_tmp;
                key[best_index] = key_tmp;
            }
            s_car_grid_pos[k] = (u8)order[k];
        }
    }

    for (i = 0; i < s_car_num; i++) {
        index = s_car_grid_pos[i];
        course = s_cars[(s8)index].course;
        course->rank = (u8)i;
        s_car_grid_order[(s8)index] = (u8)i;
        if (settings != NULL) {
            settings->rank_order[i] = index;
            settings->rank_course[i] = course;
        }
    }

    /* the best and worst rank of the players */
    cars = s_cars;
    s_car_players_best_rank = 0xFF;
    s_car_players_worst_rank = 0;
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        racer = s_car_port_racers[i];
        if (racer != -1) {
            rank = cars[racer].course->rank;
            if (rank < s_car_players_best_rank) {
                s_car_players_best_rank = rank;
                s_car_players_best_racer = (u8)racer;
            }
            if (rank > s_car_players_worst_rank) {
                s_car_players_worst_rank = rank;
                s_car_players_worst_racer = (u8)s_car_port_racers[i];
            }
        }
    }
    if (s_car_players_best_rank == 0xFF) {
        s_car_players_best_racer = 0;
        s_car_players_worst_racer = 0;
        s_car_players_best_rank = 1;
        s_car_players_worst_rank = 1;
        if (cars != NULL && cars[0].course != NULL) {
            s_car_players_best_rank = cars[0].course->rank;
            s_car_players_worst_rank = cars[0].course->rank;
        }
    }

    for (i = 0; i < s_car_num; i++) {
        car_course_measure(&cars[i]);
    }

    /* the pairs of machines. port: the original reads the lap length through a NULL course when there are no
     * machines (and then has no pairs) */
    course = car_get_course(0);
    lap = (course != NULL) ? course->lap_length : 0.0f;
    half = (f32)(0.5 * lap);
    for (i = 0; i < s_car_num; i++) {
        course = car_get_course(i);
        for (j = i + 1; j < s_car_num; j++) {
            other = car_get_course(j);
            d = other->lap_distance - course->lap_distance;
            if (d > half) {
                d -= lap;
            } else if (d < -half) {
                d += lap;
            }
            s_car_pair_distance[car_pair_index((u32)i, (u32)j)] = d;
            s_car_pair_lateral[car_pair_index((u32)i, (u32)j)] = other->lateral - course->lateral;
        }
    }
}

/* The best (lowest) rank of the players' machines (car_rank_update). */
/* @orig main_rel 0x0008C3EC */
u8 car_get_players_best_rank(void) { return s_car_players_best_rank; }

/* The worst rank of the players' machines. */
/* @orig main_rel 0x0008C3FC */
u8 car_get_players_worst_rank(void) { return s_car_players_worst_rank; }

/* The distance driven by the best ranked player's machine (0 when there is none). */
/* @orig main_rel 0x0008C40C */
f32 car_get_players_best_distance(void) {
    if (s_car_players_best_racer >= s_car_num) {
        return 0.0f;
    }
    return s_cars[s_car_players_best_racer].course->distance;
}

/* The distance driven by the worst ranked player's machine (0 when there is none). */
/* @orig main_rel 0x0008C44C */
f32 car_get_players_worst_distance(void) {
    if (s_car_players_worst_racer >= s_car_num) {
        return 0.0f;
    }
    return s_cars[s_car_players_worst_racer].course->distance;
}

/* The course direction at machine `index` (x, y, z). */
/* @orig main_rel 0x0008C48C */
f32 car_get_course_forward_x(s32 index) { return car_get_course(index)->forward.x; }

/* The course direction at machine `index`, y. */
/* @orig main_rel 0x0008C4BC */
f32 car_get_course_forward_y(s32 index) { return car_get_course(index)->forward.y; }

/* The course direction at machine `index`, z. */
/* @orig main_rel 0x0008C4EC */
f32 car_get_course_forward_z(s32 index) { return car_get_course(index)->forward.z; }

/* The course up vector at machine `index` (x, y, z). */
/* @orig main_rel 0x0008C51C */
f32 car_get_course_up_x(s32 index) { return car_get_course(index)->up.x; }

/* The course up vector at machine `index`, y. */
/* @orig main_rel 0x0008C54C */
f32 car_get_course_up_y(s32 index) { return car_get_course(index)->up.y; }

/* The course up vector at machine `index`, z. */
/* @orig main_rel 0x0008C57C */
f32 car_get_course_up_z(s32 index) { return car_get_course(index)->up.z; }

/* The half width of the course segment under machine `index`. */
/* @orig main_rel 0x0008C5AC */
f32 car_get_course_half_width(s32 index) { return car_get_course(index)->half_width; }

/* The lap of machine `index` (CarCourse.laps_done). */
/* @orig main_rel 0x0008C5DC */
s32 car_get_lap(s32 index) { return car_get_course(index)->laps_done; }

/* The number of course segments the collision search found at machine `index` (CarCourse.seg_count). Unused. */
/* @orig main_rel 0x0008C60C */
s32 car_get_seg_count(s32 index) { return car_get_course(index)->seg_count; }

/* The found course segment nearest to machine `index` (CarCourse.seg_index). Unused. */
/* @orig main_rel 0x0008C63C */
s32 car_get_seg_index(s32 index) { return car_get_course(index)->seg_index; }

/* The track node machine `index` is on (*CarCourse.track_node). */
/* @orig main_rel 0x0008C66C */
s32 car_get_track_node(s32 index) { return *car_get_course(index)->track_node; }

/* The position of machine `index` within its track node (*CarCourse.track_t; the story module). */
/* @orig main_rel 0x0008C6A0 */
f32 car_get_track_t(s32 index) { return *car_get_course(index)->track_t; }

/* The track node followed from the previous frame (CarCourse.nodes[0]) of machine `index`. */
/* @orig main_rel 0x0008C6D4 */
s32 car_get_followed_node(s32 index) { return car_get_course(index)->nodes[0]; }

/* The track node searched from scratch (CarCourse.alt_nodes[0], -1: none) of machine `index`. */
/* @orig main_rel 0x0008C704 */
s32 car_get_searched_node(s32 index) { return car_get_course(index)->alt_nodes[0]; }

/* The distance machine `index` drove along the course (CarCourse.distance). Unused, like the following accessors up
 * to main_rel 0x8CA5C (only main_rel 0x8C884 has a caller). */
/* @orig main_rel 0x0008C734 */
f32 car_get_distance(s32 index) { return car_get_course(index)->distance; }

/* The length of the course (CarCourse.lap_length) at machine `index`. */
/* @orig main_rel 0x0008C764 */
f32 car_get_lap_length(s32 index) { return car_get_course(index)->lap_length; }

/* The distance of machine `index` along the course within the lap (CarCourse.lap_distance). */
/* @orig main_rel 0x0008C794 */
f32 car_get_lap_distance(s32 index) { return car_get_course(index)->lap_distance; }

/* The rank of machine `index` (CarCourse.rank, 0: first). */
/* @orig main_rel 0x0008C7C4 */
u8 car_get_rank(s32 index) { return car_get_course(index)->rank; }

/* CarCourse.unk_116 of machine `index`. */
/* @orig main_rel 0x0008C7F4 */
u8 car_get_course_unk_116(s32 index) { return car_get_course(index)->unk_116; }

/* The yaw of machine `index` against the course (CarCourse.angle, 0x10000 = one turn). */
/* @orig main_rel 0x0008C824 */
u16 car_get_course_angle(s32 index) { return car_get_course(index)->angle; }

/* The lateral position of machine `index` on the course (CarCourse.lateral). */
/* @orig main_rel 0x0008C854 */
f32 car_get_lateral(s32 index) { return car_get_course(index)->lateral; }

/* The progress of machine `index` in quarter laps: 4 * the lap (CarCourse.laps_done) plus the leading zero bits of
 * the lap's course trigger mask CarCourse.gates_left (all bits set at the start of a lap). game.c (main_rel 0x32A40)
 * compares it with the best progress so far. */
/* @orig main_rel 0x0008C884 */
s32 car_get_lap_progress(s32 index) {
    CarCourse* course = car_get_course(index);

    return course->laps_done * 4 + ppc_cntlzw(course->gates_left);
}

/* The controls of machine `index` this frame (no check for machines): pitch, strafe, steering, accelerator,
 * brake. */
/* @orig main_rel 0x0008C8C4 */
f32 car_get_input_pitch(s32 index) { return s_cars[index].input_pitch; }

/* The strafe input of machine `index` this frame (no check for machines). */
/* @orig main_rel 0x0008C8DC */
f32 car_get_input_strafe(s32 index) { return s_cars[index].input_strafe; }

/* The steering input of machine `index` this frame (no check for machines). */
/* @orig main_rel 0x0008C8F4 */
f32 car_get_input_steer(s32 index) { return s_cars[index].input_steer; }

/* The accelerator input of machine `index` this frame (no check for machines). */
/* @orig main_rel 0x0008C90C */
f32 car_get_input_accel(s32 index) { return s_cars[index].input_accel; }

/* The brake input of machine `index` this frame (no check for machines). */
/* @orig main_rel 0x0008C924 */
f32 car_get_input_brake(s32 index) { return s_cars[index].input_brake; }

/* CarCpu.flags of machine `index` (-1: not driven by the computer). */
/* @orig main_rel 0x0008C93C */
u32 car_get_cpu_flags(s32 index) {
    CarCpu* cpu = s_cars[index].cpu;

    if (cpu != NULL) {
        return cpu->flags;
    }
    return (u32)-1;
}

/* CarCpu.mode of machine `index` (-1: not driven by the computer). */
/* @orig main_rel 0x0008C968 */
s32 car_get_cpu_mode(s32 index) {
    CarCpu* cpu = s_cars[index].cpu;

    if (cpu != NULL) {
        return cpu->mode;
    }
    return -1;
}

/* s_cars (the same as car_get_cars). */
/* @orig main_rel 0x0008C994 */
Car* car_get_cars_debug(void) { return s_cars; }

/* Pointers to values of the first machine / model and to the machine count (debug; the variables a debug display
 * edits?): Car.machine, Car.pos x / y / z. */
/* @orig main_rel 0x0008C9A4 */
s16* car_debug_ptr_machine(void) { return &s_cars->machine; }

/* &Car.pos.x of the first machine (debug). */
/* @orig main_rel 0x0008C9B8 */
f32* car_debug_ptr_pos_x(void) { return &s_cars->pos.x; }

/* &Car.pos.y of the first machine (debug). */
/* @orig main_rel 0x0008C9CC */
f32* car_debug_ptr_pos_y(void) { return &s_cars->pos.y; }

/* &Car.pos.z of the first machine (debug). */
/* @orig main_rel 0x0008C9E0 */
f32* car_debug_ptr_pos_z(void) { return &s_cars->pos.z; }

/* &s_car_num */
/* @orig main_rel 0x0008C9F4 */
s8* car_debug_ptr_num(void) { return &s_car_num; }

/* &s_car_unk_1FFDC */
/* @orig main_rel 0x0008CA00 */
u8* car_debug_ptr_unk_1FFDC(void) { return s_car_unk_1FFDC; }

/* SelMachineModel.machine, tex_size, tex_pct, gma_size, gma_pct of the first machine's model. */
/* @orig main_rel 0x0008CA0C */
s8* car_debug_ptr_model_machine(void) { return &s_car_models->machine; }

/* &SelMachineModel.tex_size of the first machine's model (debug): the bytes of texture data of its last load. */
/* @orig main_rel 0x0008CA20 */
s32* car_debug_ptr_model_tex_size(void) { return &s_car_models->tex_size; }

/* &SelMachineModel.tex_pct of the first machine's model (debug): tex_size in percent of the arena. */
/* @orig main_rel 0x0008CA34 */
f32* car_debug_ptr_model_tex_pct(void) { return &s_car_models->tex_pct; }

/* &SelMachineModel.gma_size of the first machine's model (debug): the bytes of model vertex data. */
/* @orig main_rel 0x0008CA48 */
s32* car_debug_ptr_model_gma_size(void) { return &s_car_models->gma_size; }

/* &SelMachineModel.gma_pct of the first machine's model (debug): gma_size in percent of the arena. */
/* @orig main_rel 0x0008CA5C */
f32* car_debug_ptr_model_gma_pct(void) { return &s_car_models->gma_pct; }

/* The lateral position of machine b minus that of machine a (car_rank_update; 0 for a == b). */
/* @orig main_rel 0x0008CA70 */
f32 car_pair_get_lateral(u32 a, u32 b) {
    u32 tmp;
    s32 swapped = 0;
    f32 value;

    if (a == b) {
        return 0.0f;
    }
    if (a > b) {
        tmp = a;
        a = b;
        b = tmp;
        swapped = 1;
    }
    value = s_car_pair_lateral[car_pair_index(a, b)];
    if (swapped != 0 && value != 0.0) {
        value = (f32)(value * -1.0);
    }
    return value;
}

/* The distance along the lap from machine a to machine b (car_rank_update; positive: b is ahead; 0 for a == b). */
/* @orig main_rel 0x0008CAF4 */
f32 car_pair_get_distance(u32 a, u32 b) {
    u32 tmp;
    s32 swapped = 0;
    f32 value;

    if (a == b) {
        return 0.0f;
    }
    if (a > b) {
        tmp = a;
        a = b;
        b = tmp;
        swapped = 1;
    }
    value = s_car_pair_distance[car_pair_index(a, b)];
    if (swapped != 0 && value != 0.0) {
        value = (f32)(value * -1.0);
    }
    return value;
}

/* Debug (car_test.c): prints the textures of a TPL, one line each: index, width x height, data offset. */
/* @orig main_rel 0x0008CB78 */
void car_debug_print_tpl(Tpl* tpl) {
    const TplDesc* desc = tpl_descs(tpl);
    s8 i;

    for (i = 0; (u32)i < tpl->count; i++) {
        print_printf("%2d:%3uX%3u %u\n", i, tpl_desc_width(desc), tpl_desc_height(desc), tpl_desc_data_offset(desc));
        desc++;
    }
}

/* Debug (car_test.c): shows texture `tex_index` (clamped to the last one) of a model at pixel (x, y): prints
 * "<index + 1>/<count>" and the texture number there, then "NULL" (no texture object), "CmnTex" (a texture bound
 * later from the common machine textures) or its size, and draws it at most `size` large (normalised screen
 * units, keeping the aspect ratio) with a frame of colour `frame_rgba` (0xRRGGBBAA). */
/* @orig main_rel 0x0008CC04 */
void car_debug_draw_model_tex(GmaModel* model, s8 tex_index, s16 x, s16 y, u32 frame_rgba, f32 size) {
    ScreenRect rect;
    GXColor frame_color;
    GmaTexture* textures;
    GmaTexture* tex;
    void* image;
    u16 width;
    u16 height;
    GXTexFmt format;
    GXTexWrapMode wrap_s;
    GXTexWrapMode wrap_t;
    GXBool mipmap;
    f32 nx;
    f32 ny;
    f32 w;
    f32 h;
    s8 i;

    nx = ((f32)x - 320.0f) / 320.0f;
    ny = ((f32)y - 240.0f) / 240.0f;
    textures = gma_model_textures(model);
    /* port: the original stores the colour word and copies its (big-endian) bytes into the GXColor */
    frame_color.r = (u8)(frame_rgba >> 24);
    frame_color.g = (u8)(frame_rgba >> 16);
    frame_color.b = (u8)(frame_rgba >> 8);
    frame_color.a = (u8)frame_rgba;
    /* (cleared again by the mem_set_fast below, as in the original: the texture is always drawn opaque) */
    rect.mode = (g_pad_buttons_all.held & PAD_BUTTON_Y) ? SCREEN_RECT_MODE_ALPHA : SCREEN_RECT_MODE_TEXTURE;
    mem_set_fast(&rect, 0, sizeof(rect));
    mem_copy_fast(&rect.frame_color, &frame_color, sizeof(rect.frame_color));
    if (tex_index >= model->tex_count - 1) {
        tex_index = (s8)(model->tex_count - 1);
    }
    print_locate_pixel(x, y);
    if (model != NULL && textures != NULL) {
        print_printf("%2d/%2d\n", tex_index + 1, model->tex_count);
    }
    tex = textures;
    for (i = 0; i < model->tex_count; i++, tex++) {
        if (i != tex_index) {
            continue;
        }
        if (tex != NULL) {
            print_printf("texno[%2d]\n", tex->tpl_index);
        }
        if (tex == NULL || tex->tex_obj == NULL) {
            print_printf("NULL\n");
        } else if (tex->flags & GMA_TEX_DEFERRED) {
            print_printf("CmnTex\n");
        } else {
            GXGetTexObjAll(tex->tex_obj, &image, &width, &height, &format, &wrap_s, &wrap_t, &mipmap);
            rect.right = nx;
            rect.bottom = ny;
            w = size * ((f32)width / (f32)height);
            rect.left = nx + ((w < size) ? w : size);
            h = size * ((f32)height / (f32)width);
            rect.top = ny + ((h < size) ? h : size);
            rect.z = -1.0f;
            print_printf("%3dX%3d\n", width, height);
            screen_draw_tex_rect(tex->tex_obj, &rect);
        }
    }
}

/* Sets up a view of `width` x `height` (CarView): the viewport, scissor box and copied area cover it; the texture is
 * GX_TF_RGB5A3 at half the size (box filtered) while g_sel_half_size_views is set, else GX_TF_RGBA8 at full size; z
 * test always without update; projection fovy 55, aspect 0.93333334 * width / height, near 0.1, far 90000; sprites
 * drawn into the view; cleared to black at the far plane. */
/* @orig main_rel 0x0008CED0 */
void car_view_init(CarView* view, u16 width, u16 height) {
    view->vp_left = 0.0f;
    view->vp_top = 0.0f;
    view->vp_width = (f32)width;
    view->vp_height = (f32)height;
    view->vp_near = 0.0f;
    view->vp_far = 1.0f;
    view->sc_left = 0.0f;
    view->sc_top = 0.0f;
    view->sc_width = (f32)width;
    view->sc_height = (f32)height;
    view->copy_left = 0;
    view->copy_top = 0;
    view->copy_width = width;
    view->copy_height = height;
    if (g_sel_half_size_views != 0) {
        view->tex_format = GX_TF_RGB5A3;
    } else {
        view->tex_format = GX_TF_RGBA8;
    }
    view->copy_clear = 1;
    if (g_sel_half_size_views != 0) {
        view->copy_mipmap = 1;
    } else {
        view->copy_mipmap = 0;
    }
    if (view->copy_mipmap != 0) {
        view->tex_width = (u16)(view->copy_width >> 1);
        view->tex_height = (u16)(view->copy_height >> 1);
    } else {
        view->tex_width = view->copy_width;
        view->tex_height = view->copy_height;
    }
    view->z_compare = 1;
    view->z_func = GX_ALWAYS;
    view->z_update = 0;
    view->fovy = 55.0f;
    view->aspect = 0.93333334f * (f32)width / (f32)height;
    view->near_z = 0.1f;
    view->far_z = 90000.0f;
    view->draw_sprites = 1;
    mem_set_fast(&view->clear_color, 0, sizeof(view->clear_color));
    view->clear_far = 1;
}

/* Allocates the texture buffer of a view (NULL for an empty one); an odd copy size is replaced by 640 x 480. */
/* @orig main_rel 0x0008D0A4 */
void car_view_alloc_tex(CarView* view) {
    if (view->copy_width == 0 && view->copy_height == 0) {
        view->tex = NULL;
        return;
    }
    if (view->copy_width % 2 != 0 || view->copy_height % 2 != 0) {
        view->copy_width = 640;
        view->copy_height = 480;
    }
    view->tex = alloc_calloc(g_main_heap,
                             GXGetTexBufferSize(view->copy_width, view->copy_height, view->tex_format, GX_FALSE, 0),
                             "car.c", 7164);
}

/* Frees the texture buffer of a view (after the GPU finished drawing and the frame was shown). */
/* @orig main_rel 0x0008D168 */
void car_view_free_tex(CarView* view) {
    av_wait_draw_done();
    av_swap_buffers();
    if (view->tex != NULL) {
        alloc_free(g_main_heap, view->tex, "car.c", 7172);
        view->tex = NULL;
    }
}

/* car_view_render_ex with the copy into the view's texture. */
/* @orig main_rel 0x0008D1C8 */
s32 car_view_render(CarView* view, CarViewDrawFunc draw, void* arg) { return car_view_render_ex(view, draw, arg, 1); }

/* car_view_render_ex without the copy into the view's texture (the customize module). */
/* @orig main_rel 0x0008D1EC */
s32 car_view_render_no_copy(CarView* view, CarViewDrawFunc draw, void* arg) { return car_view_render_ex(view, draw, arg, 0); }

/* Draws `draw(arg)` into a view: saves matrix B, the viewport, the scissor box and the projection, sets up the
 * view's projection, viewport, scissor box and z mode (matrix A the identity), clears it at the far plane
 * (CarView.clear_far), calls the draw function, draws the queued sprites (CarView.draw_sprites), copies the frame
 * buffer area into the view's texture when `copy` is set, then restores everything. Returns the draw function's
 * result. */
/* @orig main_rel 0x0008D210 */
s32 car_view_render_ex(CarView* view, CarViewDrawFunc draw, void* arg, s32 copy) {
    Mtx saved_mtxb;
    Mtx44 proj;
    f32 saved_viewport[6];
    f32 saved_proj[7];
    u32 saved_left;
    u32 saved_top;
    u32 saved_width;
    u32 saved_height;
    s32 result;

    mathutil_mtx_copy(mathutil_scratch()->mtxb, saved_mtxb);
    GXGetViewportv(saved_viewport);
    GXGetScissor(&saved_left, &saved_top, &saved_width, &saved_height);
    GXGetProjectionv(saved_proj);
    view_frustum_save();
    C_MTXPerspective(proj, view->fovy, view->aspect, view->near_z, view->far_z);
    gxutil_set_projection(proj, GX_PERSPECTIVE);
    GXSetViewport(view->vp_left, view->vp_top, view->vp_width, view->vp_height, view->vp_near, view->vp_far);
    gxutil_set_scissor((u32)view->sc_left, (u32)view->sc_top, (u32)view->sc_width, (u32)view->sc_height);
    mathutil_mtxA_from_identity();
    gxutil_set_z_mode(view->z_compare, (GXCompare)view->z_func, view->z_update);
    if (view->clear_far != 0) {
        screen_fill_far(&view->clear_color);
    }
    result = draw(arg);
    if (view->draw_sprites != 0) {
        sprite_order_draw();
    }
    if (copy != 0) {
        gxutil_set_tex_copy_src(view->copy_left, view->copy_top, view->copy_width, view->copy_height);
        gxutil_set_tex_copy_dst(view->tex_width, view->tex_height, (GXTexFmt)view->tex_format, view->copy_mipmap);
        GXCopyTex(view->tex, view->copy_clear);
        GXInvalidateTexAll();
    }
    gxutil_set_z_mode(GX_TRUE, GX_LEQUAL, GX_FALSE);
    view_frustum_restore();
    mathutil_mtx_copy(saved_mtxb, mathutil_scratch()->mtxb);
    GXSetViewport(saved_viewport[0], saved_viewport[1], saved_viewport[2], saved_viewport[3], saved_viewport[4],
                  saved_viewport[5]);
    gxutil_set_scissor(saved_left, saved_top, saved_width, saved_height);
    gxutil_set_projectionv(saved_proj);
    return result;
}

/* car_view_render_ex with the copy, then hands the view's texture to `sprite` (main_rel 0x4FC50). */
/* @orig main_rel 0x0008D3F8 */
s32 car_view_render_sprite(CarView* view, FontSprite* sprite, CarViewDrawFunc draw, void* arg) {
    Mtx saved_mtxb;
    Mtx44 proj;
    f32 saved_viewport[6];
    f32 saved_proj[7];
    u32 saved_left;
    u32 saved_top;
    u32 saved_width;
    u32 saved_height;
    s32 result;

    mathutil_mtx_copy(mathutil_scratch()->mtxb, saved_mtxb);
    GXGetViewportv(saved_viewport);
    GXGetScissor(&saved_left, &saved_top, &saved_width, &saved_height);
    GXGetProjectionv(saved_proj);
    view_frustum_save();
    C_MTXPerspective(proj, view->fovy, view->aspect, view->near_z, view->far_z);
    gxutil_set_projection(proj, GX_PERSPECTIVE);
    GXSetViewport(view->vp_left, view->vp_top, view->vp_width, view->vp_height, view->vp_near, view->vp_far);
    gxutil_set_scissor((u32)view->sc_left, (u32)view->sc_top, (u32)view->sc_width, (u32)view->sc_height);
    mathutil_mtxA_from_identity();
    gxutil_set_z_mode(view->z_compare, (GXCompare)view->z_func, view->z_update);
    if (view->clear_far != 0) {
        screen_fill_far(&view->clear_color);
    }
    result = draw(arg);
    if (view->draw_sprites != 0) {
        sprite_order_draw();
    }
    gxutil_set_tex_copy_src(view->copy_left, view->copy_top, view->copy_width, view->copy_height);
    gxutil_set_tex_copy_dst(view->tex_width, view->tex_height, (GXTexFmt)view->tex_format, view->copy_mipmap);
    GXCopyTex(view->tex, view->copy_clear);
    GXInvalidateTexAll();
    gxutil_set_z_mode(GX_TRUE, GX_LEQUAL, GX_FALSE);
    view_frustum_restore();
    mathutil_mtx_copy(saved_mtxb, mathutil_scratch()->mtxb);
    GXSetViewport(saved_viewport[0], saved_viewport[1], saved_viewport[2], saved_viewport[3], saved_viewport[4],
                  saved_viewport[5]);
    gxutil_set_scissor(saved_left, saved_top, saved_width, saved_height);
    gxutil_set_projectionv(saved_proj);
    sprite_put_pixels(sprite, view->tex_format, view->tex_width, view->tex_height, view->tex);
    return result;
}

/* One pilot per machine (0..40). */
#define CAR_PILOT_NUM SEL_MACHINE_NUM

/* s_car_pilot_flags: CAR_PILOT_FLAG_* per pilot (the functions copy the table to the stack
 * first). */
static const u32 s_car_pilot_flags[CAR_PILOT_NUM] = {
    /*  0 */ CAR_PILOT_FLAG_SHOWN | CAR_PILOT_FLAG_SHOP,
    /*  1 */ CAR_PILOT_FLAG_SHOWN | CAR_PILOT_FLAG_SHOP,
    /*  2 */ CAR_PILOT_FLAG_DEFAULT | CAR_PILOT_FLAG_SHOWN,
    /*  3 */ CAR_PILOT_FLAG_SHOWN | CAR_PILOT_FLAG_SHOP,
    /*  4 */ CAR_PILOT_FLAG_DEFAULT | CAR_PILOT_FLAG_SHOWN,
    /*  5 */ CAR_PILOT_FLAG_DEFAULT | CAR_PILOT_FLAG_SHOWN,
    /*  6 */ CAR_PILOT_FLAG_DEFAULT | CAR_PILOT_FLAG_SHOWN,
    /*  7 */ CAR_PILOT_FLAG_SHOWN | CAR_PILOT_FLAG_SHOP,
    /*  8 */ CAR_PILOT_FLAG_SHOWN | CAR_PILOT_FLAG_SHOP,
    /*  9 */ CAR_PILOT_FLAG_SHOWN | CAR_PILOT_FLAG_SHOP,
    /* 10 */ CAR_PILOT_FLAG_SHOWN | CAR_PILOT_FLAG_SHOP,
    /* 11 */ CAR_PILOT_FLAG_SHOWN | CAR_PILOT_FLAG_SHOP,
    /* 12 */ CAR_PILOT_FLAG_SHOWN | CAR_PILOT_FLAG_SHOP,
    /* 13 */ CAR_PILOT_FLAG_SHOWN | CAR_PILOT_FLAG_SHOP,
    /* 14 */ CAR_PILOT_FLAG_SHOWN | CAR_PILOT_FLAG_SHOP,
    /* 15 */ CAR_PILOT_FLAG_SHOWN | CAR_PILOT_FLAG_SHOP,
    /* 16 */ CAR_PILOT_FLAG_SHOWN | CAR_PILOT_FLAG_SHOP,
    /* 17 */ CAR_PILOT_FLAG_SHOWN | CAR_PILOT_FLAG_SHOP,
    /* 18 */ CAR_PILOT_FLAG_SHOWN | CAR_PILOT_FLAG_SHOP,
    /* 19 */ CAR_PILOT_FLAG_SHOWN | CAR_PILOT_FLAG_SHOP,
    /* 20 */ CAR_PILOT_FLAG_SHOWN | CAR_PILOT_FLAG_SHOP,
    /* 21 */ CAR_PILOT_FLAG_SHOWN | CAR_PILOT_FLAG_SHOP,
    /* 22 */ CAR_PILOT_FLAG_SHOWN | CAR_PILOT_FLAG_SHOP,
    /* 23 */ CAR_PILOT_FLAG_SHOWN | CAR_PILOT_FLAG_SHOP,
    /* 24 */ CAR_PILOT_FLAG_SHOWN | CAR_PILOT_FLAG_SHOP,
    /* 25 */ CAR_PILOT_FLAG_SHOWN | CAR_PILOT_FLAG_SHOP,
    /* 26 */ CAR_PILOT_FLAG_SHOWN | CAR_PILOT_FLAG_SHOP,
    /* 27 */ CAR_PILOT_FLAG_SHOWN | CAR_PILOT_FLAG_SHOP,
    /* 28 */ CAR_PILOT_FLAG_SHOWN | CAR_PILOT_FLAG_SHOP,
    /* 29 */ CAR_PILOT_FLAG_SHOWN | CAR_PILOT_FLAG_SHOP,
    /* 30 */ 0,
    /* 31 */ CAR_PILOT_FLAG_AX,
    /* 32 */ CAR_PILOT_FLAG_AX,
    /* 33 */ CAR_PILOT_FLAG_AX,
    /* 34 */ CAR_PILOT_FLAG_AX,
    /* 35 */ CAR_PILOT_FLAG_AX,
    /* 36 */ CAR_PILOT_FLAG_AX,
    /* 37 */ CAR_PILOT_FLAG_AX,
    /* 38 */ CAR_PILOT_FLAG_AX,
    /* 39 */ CAR_PILOT_FLAG_AX,
    /* 40 */ CAR_PILOT_FLAG_AX,
};

/* s_car_pilot_prices: the price of each pilot (0..40) in the customize module's shop (tickets;
 * 99 for the pilots everyone has from the start; car_pilot_get_price copies the table to the stack first). */
static const s16 s_car_pilot_prices[CAR_PILOT_NUM] = {
    10, 8,  99, 7,  99, 99, 99, 8,  7,  12, /*  0.. 9 */
    8,  10, 8,  8,  8,  10, 7,  10, 7,  12, /* 10..19 */
    12, 12, 10, 7,  10, 8,  10, 10, 7,  10, /* 20..29 */
    20, 20, 20, 20, 20, 20, 20, 20, 20, 20, /* 30..39 */
    20,                                     /* 40 */
};

/* The flags of a pilot (CAR_PILOT_FLAG_*). */
/* @orig main_rel 0x0008D5F0 */
u32 car_pilot_get_flags(s16 pilot) { return s_car_pilot_flags[pilot]; }

/* The price of a pilot in the shop (s_car_pilot_prices; the customize module subtracts it from the tickets). */
/* @orig main_rel 0x0008D640 */
s16 car_pilot_get_price(s16 pilot) { return s_car_pilot_prices[pilot]; }

/* Whether a pilot can be chosen: unlocked (progress) or unlocked from the start (CAR_PILOT_FLAG_DEFAULT). */
/* @orig main_rel 0x0008D690 */
s32 car_pilot_is_selectable(s16 pilot) {
    s32 result = 1;

    if (progress_is_pilot_unlocked(pilot) == 0 && !(s_car_pilot_flags[pilot] & CAR_PILOT_FLAG_DEFAULT)) {
        result = 0;
    }
    return result != 0;
}

/* Whether a pilot is shown (on the machine maps): unlocked, or CAR_PILOT_FLAG_SHOWN. */
/* @orig main_rel 0x0008D72C */
s32 car_pilot_is_shown(s16 pilot) {
    s32 result = 1;

    if (progress_is_pilot_unlocked(pilot) == 0 && !(s_car_pilot_flags[pilot] & CAR_PILOT_FLAG_SHOWN)) {
        result = 0;
    }
    return result != 0;
}

/* The number of pilots car_pilot_is_shown shows (the original inlines it). */
/* @orig main_rel 0x0008D7C8 */
s16 car_pilot_count_shown(void) {
    s16 count = 0;
    s16 i;

    for (i = 0; i < CAR_PILOT_NUM; i++) {
        if (car_pilot_is_shown(i)) {
            count++;
        }
    }
    return count;
}

/* Hands a player's machine to the computer (the debug keys of car_calc_event, game.c): sets CAR_FLAG_CPU, allocates
 * the computer driving state (without it the flag is cleared again), starts the "EnemyControlMain" event of the
 * machine and records machine and event per player (s_car_debug_cpu_car, s_car_debug_cpu_event;
 * car_debug_return_players hands it back); the machine then has no player (Car.player -1). */
/* @orig main_rel 0x0008D894 */
void car_hand_to_cpu(Car* car) {
    car->flags |= CAR_FLAG_CPU;
    car->cpu = alloc_malloc(g_main_heap, sizeof(CarCpu), "car.c", 7344);
    if (car->cpu == NULL) {
        car->flags &= ~CAR_FLAG_CPU;
        return;
    }
    car->cpu->heap = g_main_heap;
    car->cpu_takeover = 1;
    enemy_car_init(car);
    event_set_group(1);
    s_car_debug_cpu_event[car->player] = event_add("EnemyControlMain", enemy_control_main, car, 3);
    event_clear_group();
    s_car_debug_cpu_car[car->player] = (u8)car->index;
    car->player = -1;
}

/* Hands every machine that is not driven by the computer yet to it (car_hand_to_cpu, inlined by the original; game.c
 * at the end of a race, the story module). */
/* @orig main_rel 0x0008D988 */
void cars_hand_players_to_cpu(void) {
    Car* car = s_cars;
    u32 i;

    for (i = 0; i < (u32)s_car_num; i++, car++) {
        if (!(car->flags & CAR_FLAG_CPU)) {
            car_hand_to_cpu(car);
        }
    }
}

/* Debug: hands the machines the debug keys gave to the computer (main_rel 0x8D894) back to their players: clears
 * CAR_FLAG_CPU, frees the computer driving state and kills the event of each. */
/* @orig main_rel 0x0008DAB4 */
void car_debug_return_players(void) {
    Car* car;
    s32 prev_heap;
    u32 port;

    for (port = 0; port < PAD_MAX_CONTROLLERS; port++) {
        if (s_car_debug_cpu_car[port] != 0xFF) {
            car = &s_cars[s_car_debug_cpu_car[port]];
            car->flags &= ~CAR_FLAG_CPU;
            car->player = (s8)port;
            if (car->cpu != NULL) {
                prev_heap = heap_set_current(car->cpu->heap);
                alloc_free(g_main_heap, car->cpu, "car.c", 7405);
                car->cpu = NULL;
                heap_set_current(prev_heap);
            }
            if (s_car_debug_cpu_event[port] != -1) {
                event_kill(s_car_debug_cpu_event[port]);
            }
            s_car_debug_cpu_car[port] = 0xFF;
        }
    }
}

/* s_car_debug_keys. */
/* @orig main_rel 0x0008DB94 */
u8 car_get_debug_keys(void) { return s_car_debug_keys; }

/* Sets s_car_debug_keys (game.c only ever clears it). */
/* @orig main_rel 0x0008DBA4 */
void car_set_debug_keys(u8 on) { s_car_debug_keys = on; }

/* The loaded model slot from `slot` on (SelMachineModel.gma_mask; -1: none; CAR_LOD_NONE stays, a slot outside
 * 0..CAR_LOD_NONE is clamped to it). Inlined by the original. */
static inline s8 car_model_next_loaded_slot(const SelMachineModel* model, s8 slot) {
    if (slot == CAR_LOD_NONE) {
        return slot;
    }
    if (slot < 0 || slot > CAR_LOD_NONE) {
        return (s8)((slot < 0) ? 0 : (slot > CAR_LOD_NONE) ? CAR_LOD_NONE : slot);
    }
    for (; slot < CAR_LOD_SLOT_NUM; slot++) {
        if (model->gma_mask & (1 << slot)) {
            return slot;
        }
    }
    return -1;
}

/* The draw time of model slot `slot` of machine `index` (s_car_lod_cost). port: for slot CAR_LOD_NONE the original
 * reads the next machine's slot 0 (one entry past the row); the extra last entry of the table keeps that read of
 * the last machine inside it (0). */
static inline u16* car_lod_cost(s32 index, s32 slot) { return &s_car_lod_cost[index * CAR_LOD_SLOT_NUM + slot]; }

/* port: development helper of the state log (docs/TESTING.md): every entry of the
 * measured draw times set to one value. The times come from the clock of the program that measured them (the
 * console's real time, our virtual or real time), so a comparison with the original's state sets
 * them to the same value. Not in the original. */
void car_set_lod_costs(u16 cost) {
    s32 i;

    for (i = 0; i < CAR_RACER_MAX * CAR_LOD_SLOT_NUM; i++) {
        s_car_lod_cost[i] = cost;
    }
}

/* Counts the measured draw times (s_car_lod_cost, microseconds) that are not 0 and gives the largest; the
 * app's "expect-lod-costs" development command prints both. Not in the original. */
void car_port_lod_cost_stats(u32* nonzero, u32* largest) {
    s32 i;

    *nonzero = 0;
    *largest = 0;
    for (i = 0; i < CAR_RACER_MAX * CAR_LOD_SLOT_NUM; i++) {
        if (s_car_lod_cost[i] != 0) {
            (*nonzero)++;
        }
        if (s_car_lod_cost[i] > *largest) {
            *largest = s_car_lod_cost[i];
        }
    }
}

/* Measures how long the draw of every loaded model slot of every machine takes (s_car_lod_cost, microseconds): draws
 * each 10 in front of the camera, every machine opaque (s_car_full_alpha). */
/* @orig main_rel 0x0008DBB0 */
void car_models_measure_lod(void) {
    GameSettings settings;
    SelMachineModel* model;
    s32 i;
    s8 slot;
    u16 cost;

    game_get_settings(&settings);
    mem_set_fast(s_car_lod_cost, 0, CAR_RACER_MAX * CAR_LOD_SLOT_NUM * sizeof(s_car_lod_cost[0]));
    s_car_full_alpha = 1;
    for (i = 0; i < settings.racers; i++) {
        for (slot = 0; slot < CAR_LOD_SLOT_NUM; slot++) {
            model = car_model_get((s8)i);
            mathutil_mtxA_from_mtxB();
            mathutil_mtxA_invert();
            mathutil_mtxA_translate_xyz(0.0f, 0.0f, -10.0f);
            mathutil_mtxA_to_mtx(model->car->body_mtx);
            slot = car_model_next_loaded_slot(model, slot);
            if (slot == -1) {
                break;
            }
            model->model_slot = slot;
            perf_timer_start(0);
            car_disp_event(model);
            cost = (u16)perf_timer_get_usec(0);
            /* port: the time is stored only with the development switch --lod-costs measured (as the original
             * does), else 0 by construction: on the PC it would be the PC's time, so the
             * models chosen (car_models_budget_lod), and the race with them, would differ from PC to PC. 0 is what
             * every virtual-time run measured. The clock is read as in the original either way (each read moves the
             * virtual time on). */
            *car_lod_cost(i, slot) = VIGetLodCostsMeasured() ? cost : 0;
        }
    }
    s_car_full_alpha = 0;
}

/* Picks the model slot of every machine for the frame (car_model_get_lod; slot 3 from Car.wreck_frames 0xF0 on, counted
 * as 50) and, while the sum of their measured draw times (s_car_lod_cost) is above the budget (by the number of
 * screens: 1: 1600, course 0x28 2100, course 0x19 1300; 2: 1600; else 600) or emblem views are shown, first hides
 * the machines that are small at slot 3 (s_car_lod_small), then moves slots 1..2 and finally slot 0 to the next
 * loaded slot (car_model_lod_step_down). Also sets the slot 3 size limit of car_model_select_lod (8 with
 * GAME_SETTINGS_FLAG_RACE_RUNNING in race state 0x28, SMD_GAME_RACE_START, or while the start countdown counts,
 * game_get_countdown; else 5). */
/* @orig main_rel 0x0008DD54 */
void car_models_budget_lod(void) {
    GameSettings settings;
    SelMachineModel* model;
    u32 total;
    u32 budget;
    s16 course;
    s32 i;

    game_get_settings(&settings);
    total = 0;
    /* The draw-time budget by the number of screens. */
    switch (camera_get_view_num()) {
        case 1:
            course = stage_get_course();
            if (course == 0x28) {
                budget = 2100;
            } else if (course == 0x19) {
                budget = 1300;
            } else {
                budget = 1600;
            }
            break;
        case 2:
            budget = 1600;
            break;
        case 3:
            budget = 600;
            break;
        default:
            budget = 600;
            break;
    }
    /* The slot 3 size limit: 8 while the race code runs and the race state is 0x28 (SMD_GAME_RACE_START) or the
     * start countdown counts, else 5. */
    if ((settings.flags & GAME_SETTINGS_FLAG_RACE_RUNNING) &&
        (game_get_race_state() == 0x28 || game_get_countdown() > 0)) {
        s_car_lod_near_size = 8.0f;
    } else {
        s_car_lod_near_size = 5.0f;
    }
    /* Assign each machine its LOD slot and add its draw time to the total. */
    for (i = 0; i < settings.racers; i++) {
        model = car_model_get((s8)i);
        model->model_slot = car_model_get_lod(model);
        /* A machine wrecked for 0xF0 frames or more is drawn with slot 3 and counts as 50. */
        if (model->model_slot != CAR_LOD_NONE && s_cars[i].wreck_frames >= 0xF0) {
            model->model_slot = 3;
            total += 50;
        } else if (model->model_slot != CAR_LOD_NONE) {
            total += *car_lod_cost(i, model->model_slot);
        }
    }
    /* If over budget or emblem views are shown, hide small machines first. */
    if (total > budget || s_car_emblem_ok != 0) {
        for (i = 0; i < settings.racers; i++) {
            model = car_model_get((s8)i);
            if (s_car_lod_small[i] != 0) {
                total -= *car_lod_cost(i, model->model_slot);
                model->model_slot = CAR_LOD_NONE;
            }
        }
        /* Still over budget: step slots 1..2 down, then slot 0 if needed. */
        if (total > budget) {
            for (i = 0; i < settings.racers; i++) {
                model = car_model_get((s8)i);
                if (model->model_slot > 0 && model->model_slot < 3) {
                    car_model_lod_step_down(model, &total, i);
                }
            }
            if (total > budget) {
                for (i = 0; i < settings.racers; i++) {
                    model = car_model_get((s8)i);
                    if (model->model_slot == 0) {
                        car_model_lod_step_down(model, &total, i);
                    }
                }
            }
        }
    }
}

/* Moves machine `index`'s model to the next loaded slot (none left: CAR_LOD_NONE) and updates the draw time sum
 * `total`. */
/* @orig main_rel 0x0008E084 */
void car_model_lod_step_down(SelMachineModel* model, u32* total, s32 index) {
    s8 old = (s8)model->model_slot;

    model->model_slot = car_model_next_loaded_slot(model, (s8)(old + 1));
    if (model->model_slot == -1) {
        model->model_slot = CAR_LOD_NONE;
        *total -= *car_lod_cost(index, old);
    } else {
        *total = *total - *car_lod_cost(index, old) + *car_lod_cost(index, model->model_slot);
    }
}

/* Loads the story models "init/storymdl.tpl" / ".gma" (once; car_models_create in story mode). */
/* @orig main_rel 0x0008E188 */
void car_story_models_load(void) {
    if (s_car_story_tpl == NULL) {
        s_car_story_tpl = archive_load_tpl("init/storymdl.tpl");
        s_car_story_gma = archive_load_model("init/storymdl.gma", s_car_story_tpl);
    }
}

/* Frees the story models (car_models_destroy). */
/* @orig main_rel 0x0008E1E8 */
void car_story_models_free(void) {
    if (s_car_story_tpl != NULL) {
        avload_free_tpl(s_car_story_tpl);
        avload_free_gma(s_car_story_gma);
        s_car_story_tpl = NULL;
        s_car_story_gma = NULL;
    }
}

/* Draws the story models with the first machine (car_disp_event; `mtx` is its transform Car.body_mtx): at
 * (0, 1.5, 1) * 0.52156866 in the machine's frame, model 0 as it is, the others turning about y once every 360
 * frames. */
/* @orig main_rel 0x0008E244 */
void car_story_models_draw(Mtx mtx) {
    Vec offset = {0.0f, 1.5f, 1.0f};
    s16 i;

    if (s_car_story_tpl == NULL) {
        return;
    }
    mathutil_mtxA_from_mtxB_mult_mtx(mtx);
    offset.x *= 0.52156866f;
    offset.y *= 0.52156866f;
    offset.z *= 0.52156866f;
    mathutil_mtxA_translate(&offset);
    mathutil_mtxA_push();
    for (i = 0; i < (s32)s_car_story_gma->model_count; i++) {
        mathutil_mtxA_peek();
        if (i != 0) {
            mathutil_mtxA_rotate_y((s16)(s32)(182.04445f * (f32)((u32)g_frame_counter % 360)));
        }
        gxutil_load_mtxa();
        objput_draw_model_sorted(s_car_story_gma->models[i].model);
    }
    mathutil_mtx_stack_drop();
}

/* Material callback (car_model_mat_callback_set): the meshes whose colour index (GmaMesh.user_tag) is the low byte of
 * the model's SelMachineModel.mat_color get its colour (0xRRGGBBxx) as ambient and material colour. */
/* @orig main_rel 0x0008E3A4 */
void car_model_mat_callback(AvdispMatCallbackArgs* args) {
    SelMachineModel* model = s_car_mat_model;
    GXColor color;
    u32 rgb;

    if (model != NULL && model->mat_color != -1 && args->mesh->user_tag == (u8)model->mat_color) {
        rgb = (u32)model->mat_color;
        color.r = (u8)(rgb >> 24);
        color.g = (u8)(rgb >> 16);
        color.b = (u8)(rgb >> 8);
        color.a = 0xFF;
        mem_copy_fast(&args->mesh->amb_color, &color, sizeof(color));
        mem_copy_fast(&args->mesh->mat_color, &color, sizeof(color));
    }
}

/* Sets the colour (0xRRGGBBxx, its low byte the colour index of the meshes; -1: none) car_model_mat_callback gives
 * the meshes of `model` (SelMachineModel.mat_color; the story module). */
/* @orig main_rel 0x0008E448 */
void car_model_set_mat_color(SelMachineModel* model, s32 color) { model->mat_color = color; }

/* Recolours the meshes of `model` (car_model_mat_callback) while models are drawn (car_model_draw). */
/* @orig main_rel 0x0008E450 */
void car_model_mat_callback_set(SelMachineModel* model) {
    s_car_mat_model = model;
    avdisp_set_mat_callback(car_model_mat_callback);
}

/* Removes the material callback. */
/* @orig main_rel 0x0008E480 */
void car_model_mat_callback_clear(void) { avdisp_set_mat_callback(NULL); }

/* port (0.4.0; car.h): every machine's shadow texture drawn again at the next frame (the shadow quality option). */
void car_port_shadows_redraw(void) {
    if (s_car_shadows != NULL) {
        car_shadows_port_redraw(s_car_shadows, s_car_num);
    }
}
