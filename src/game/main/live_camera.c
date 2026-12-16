/* live_camera.c - the live (TV-style) camera of replays, title demo races and winning demos, and the
 * replay HUD around it: the camera mode / view name, the speed meter and the choice of the music
 * (main.rel). See live_camera.h. */
/* Subsystem document: docs/game/cameras.md */
/* clang-format off */
#include "game.h"
#include "main/live_camera.h"
#include "dol/avfile.h"
#include "dol/mathutil.h"
#include "dol/main_data.h"
#include "main/_prolog.h"
#include "main/alloc.h"
#include "main/bitmap.h"
#include "main/car.h"
#include "main/font.h"
#include "main/load.h"
#include "main/relocation.h"
#include "main/sel_static_disp.h"
#include "dol/mathutil_ext.h"
#include "main/driver.h"
#include "main/spline.h"
#include "main/effect.h"
#include "main/camera.h"
#include "main/replay.h"
#include "main/game_c.h"
#include "main/screen_effect.h"
#include "main/sound.h"
#include "main/stcoli.h"
/* clang-format on */

/* The music of the replay (s_bgm_*): 0 .. 0x28 are the pilots' themes (indices of g_pilot_names), then
 * "Brain Cleaner" and the two covers. */
#define LIVE_CAMERA_BGM_PILOT_NUM 0x29
#define LIVE_CAMERA_BGM_BRAIN_CLEANER 0x29
#define LIVE_CAMERA_BGM_COVER_MUTE_CITY 0x2A
#define LIVE_CAMERA_BGM_COVER_BIG_BLUE 0x2B
#define LIVE_CAMERA_BGM_NUM 0x2C
/* Length of an entry of s_bgm_names. */
#define LIVE_CAMERA_BGM_NAME_LEN 0x22

/* Sound effect of the music choice (R / L). */
#define LIVE_CAMERA_SE_BGM_MOVE 0xA9010600u

/* g_debug_flags bits 0x40000000 and 0x10000000 (see alloc.h): the camera does not move (no shake). */
#define LIVE_CAMERA_DEBUG_FREEZE 0x50000000u

/* Car.flags of the machines the random live camera skips (live_camera_choose_next). */
#define LIVE_CAMERA_CAR_FLAGS_SKIP (CAR_FLAG_OUT_OF_RACE | CAR_FLAG_OFF_COURSE | CAR_FLAG_NO_INPUT)

/* The HUD panels (s_hud_panel, Z button): 0 the camera mode / view name, 1 the speed meter, 2 the camera
 * icon; 3: none. */
#define LIVE_CAMERA_HUD_PANEL_NUM 3

/* Shots per camera type. */
#define LIVE_CAMERA_CHASE_SHOT_NUM 6
#define LIVE_CAMERA_ONBOARD_SHOT_NUM 20
#define LIVE_CAMERA_SIDE_SHOT_NUM 9
/* Courses with course cameras (s_course_camera_courses). */
#define LIVE_CAMERA_COURSE_CAMERA_COURSE_NUM 26
/* Course cameras of one zone a cut can choose from (the original has no limit, see
 * live_camera_course_pick_shot). */
#define LIVE_CAMERA_SHOT_CANDIDATE_MAX 64

/* A shot of the chase camera type (eye in the machine's space). */
typedef struct LiveCameraChasePreset {
    /* 0x00 */ Vec eye;
    /* 0x0C */ s16 roll;
    /* 0x0E */ s8 unused_0E; /* not used by the game */
    /* 0x0F */ u8 pad_0F;
} LiveCameraChasePreset; /* size = 0x10 */

/* A shot of the onboard camera type (eye and point looked at in the machine's space). */
typedef struct LiveCameraOnboardPreset {
    /* 0x00 */ Vec eye;
    /* 0x0C */ Vec at;
    /* 0x18 */ s16 roll;
    /* 0x1A */ s8 unused_1A; /* not used by the game */
    /* 0x1B */ u8 pad_1B;
    /* 0x1C */ s32 raw_mtx; /* follow the machine's raw matrix (else a smoothed one) */
} LiveCameraOnboardPreset;  /* size = 0x20 */

/* A shot of the side camera type: the eye (in the machine's space) moves from `start` towards `end` by
 * `rate` of the distance per frame. */
typedef struct LiveCameraSidePreset {
    /* 0x00 */ Vec start;
    /* 0x0C */ Vec end;
    /* 0x18 */ f32 rate;
    /* 0x1C */ u8 unused_1C[4]; /* not used by the game */
} LiveCameraSidePreset; /* size = 0x20 */

/* An accelerate-then-brake movement from 0 to 1 over `total` frames (s_ease). */
typedef struct LiveCameraEase {
    /* 0x00 */ f32 t;         /* position 0..1 */
    /* 0x04 */ f32 end;       /* 1.0 (not read) */
    /* 0x08 */ f32 remaining; /* frames left */
    /* 0x0C */ f32 total;     /* frames */
    /* 0x10 */ f32 speed;
    /* 0x14 */ f32 accel; /* speed change per frame */
} LiveCameraEase; /* size = 0x18 */

typedef void (*LiveCameraTypeFunc)(LiveCamera* cam);

static void live_camera_error(LiveCamera* cam);
static void live_camera_draw_bgm(f32 alpha);
static void live_camera_apply_shake(LiveCamera* cam);
static void live_camera_choose_next(LiveCamera* cam);
static void live_camera_table_calc_length(LiveCamera* cam);
static void live_camera_table_next(LiveCamera* cam);
static void live_camera_table_init(LiveCamera* cam);
static void live_camera_table_update(LiveCamera* cam);
static void live_camera_course_init(LiveCamera* cam);
static void live_camera_course_update(LiveCamera* cam);
static void live_camera_chase_init(LiveCamera* cam);
static void live_camera_chase_update(LiveCamera* cam);
static void live_camera_onboard_init(LiveCamera* cam);
static void live_camera_onboard_update(LiveCamera* cam);
static void live_camera_side_init(LiveCamera* cam);
static void live_camera_side_update(LiveCamera* cam);
static void live_camera_rival_init(LiveCamera* cam);
static void live_camera_rival_update(LiveCamera* cam);

/* ------------------------------------------------------------------------------------------------
 * .data (0x43B8 - 0x5180; the code addresses most of it relative to 0x43B8)
 * --------------------------------------------------------------------------------------------- */

/* 0x43B8 .. 0x4400 (strings lbl_1_data_43B8 .. lbl_1_data_43FC, table gap_04_00004400_data) */
const char* const g_live_camera_event_names[LIVE_CAMERA_EVENT_NAME_NUM] = {
    "OVERTAKE", "JUMP", "ENEMYHIT", "WALLHIT", "SIDEBYSIDE", "START", "GOAL", "LAP",
};

/* 0x4440 (s_live_camera_type_init): init function of each camera type, called when the type or its shot
 * changes. */
static const LiveCameraTypeFunc s_live_camera_type_init[LIVE_CAMERA_TYPE_NUM] = {
    live_camera_chase_init,  live_camera_onboard_init, live_camera_side_init, live_camera_rival_init,
    live_camera_course_init, live_camera_table_init,   live_camera_error,
};
/* 0x445C: update function of each camera type, every frame. */
static const LiveCameraTypeFunc s_live_camera_type_update[LIVE_CAMERA_TYPE_NUM] = {
    live_camera_chase_update,  live_camera_onboard_update, live_camera_side_update, live_camera_rival_update,
    live_camera_course_update, live_camera_table_update,   live_camera_error,
};
/* 0x4478 (end of s_live_camera_type_init) */
const u8 g_live_camera_unk_4478[12] = {0x00, 0x11, 0x00, 0x00, 0x00, 0x0C, 0x11, 0x00, 0x00, 0x0C, 0x11, 0x00};

/* 0x4484 (s_frame_step): frames per update; the timers count down by it and the smoothing scales
 * with it. */
static s16 s_frame_step = 1;
/* 0x4488: the courses (stage_get_course ids) with course cameras (LIVE_CAMERA_FLAG_COURSE_CAMERAS). */
static const s32 s_course_camera_courses[LIVE_CAMERA_COURSE_CAMERA_COURSE_NUM] = {
    1, 3, 5, 7, 8, 9, 10, 11, 13, 14, 15, 16, 17, 21, 24, 25, 26, 27, 28, 29, 31, 32, 33, 34, 35, 36,
};
/* 0x44F0: set by the course camera init, not read. */
static s32 s_course_camera_used = 1;
/* 0x44F4 (s_table_num): entries of s_table, -1: not loaded. */
static s32 s_table_num = -1;
/* 0x44F8: entries of s_shots, -1: not loaded. */
static s32 s_shot_num = -1;
/* 0x44FC: entries of s_balls, -1: not loaded. */
static s32 s_ball_num = -1;
/* 0x4500: the music playing (LIVE_CAMERA_BGM_*). */
static s16 s_bgm_current = LIVE_CAMERA_BGM_COVER_MUTE_CITY;
/* 0x4502: the music chosen in the list. */
static s16 s_bgm_selected = LIVE_CAMERA_BGM_COVER_MUTE_CITY;
/* 0x4504: frames before a newly chosen music starts (and its title starts fading). */
static s16 s_bgm_change_delay = 60;

/* 0x4508 .. 0x4568 (strings), 0x4574 (pointers): the names of the modes (LIVE_CAMERA_MODE_*). */
static const char* const s_live_camera_mode_names[7] = {
    "AUTO CAMERA",      "COURSE CAMERA",     "CAR CAMERA", "SELECT CAMERA",
    "LIVECAM MODE MAX", "OLD RANDOM CAMERA", "TABLE MODE",
};
/* 0x45F0 (inside lbl_1_data_4568) */
const char g_live_camera_space_chars[6] = "\t\n\v\f\r";

/* clang-format off */
/* 0x4754 (s_chase_presets): the chase shots. */
static const LiveCameraChasePreset s_chase_presets[LIVE_CAMERA_CHASE_SHOT_NUM] = {
    {{5.0f, 10.0f, -5.0f}, -0x2000, 2, 0},
    {{0.0f, 5.0f, -5.0f}, 0x0000, 1, 0},
    {{0.0f, 10.0f, 5.0f}, 0x0000, 1, 0},
    {{10.0f, 5.0f, 10.0f}, -0x2000, -1, 0},
    {{0.5f, 0.5f, -5.0f}, -0x2000, 0, 0},
    {{-10.0f, 20.0f, 5.0f}, 0x0000, -1, 0},
};

/* 0x47B4 (s_onboard_presets): the onboard shots. */
static const LiveCameraOnboardPreset s_onboard_presets[LIVE_CAMERA_ONBOARD_SHOT_NUM] = {
    {{0.5f, 1.5f, 5.0f}, {0.5f, 1.5f, 0.0f}, 0x2000, -1, 0, 0},
    {{-0.5f, 1.5f, 5.0f}, {-0.5f, 1.5f, 0.0f}, -0x2000, -1, 0, 0},
    {{1.2f, 1.5f, 0.5f}, {0.7f, 0.9f, -1.3f}, 0x0E38, 0, 0, 1},
    {{-1.7f, 1.5f, 0.5f}, {-0.7f, 0.9f, -1.3f}, -0x0E38, 0, 0, 1},
    {{0.9f, 1.3f, -1.0f}, {0.5f, 0.8f, 2.0f}, 0x0E38, -1, 0, 1},
    {{-0.9f, 1.3f, -1.0f}, {-0.5f, 0.8f, 2.0f}, -0x0E38, -1, 0, 1},
    {{1.5f, 1.5f, -4.0f}, {1.5f, 1.3f, 0.0f}, 0x1555, -1, 0, 0},
    {{-1.5f, 1.5f, -4.0f}, {-1.5f, 1.3f, 0.0f}, -0x1555, -1, 0, 0},
    {{4.0f, 10.0f, -13.0f}, {0.0f, 0.2f, 13.0f}, 0x1555, -1, 0, 0},
    {{-4.0f, 10.0f, -13.0f}, {0.0f, 0.2f, 13.0f}, -0x1555, -1, 0, 0},
    {{1.3f, 1.0f, 0.0f}, {0.8f, 1.2f, 1.5f}, 0x0E38, -1, 0, 1},
    {{-1.3f, 1.0f, 0.0f}, {-0.8f, 1.2f, 1.5f}, -0x0E38, -1, 0, 1},
    {{4.0f, 0.5f, 5.0f}, {2.0f, 0.9f, 0.0f}, 0x0E38, -1, 0, 0},
    {{-4.0f, 0.5f, 5.0f}, {-2.0f, 0.9f, 0.0f}, -0x0E38, -1, 0, 0},
    {{8.0f, 3.0f, -5.0f}, {0.0f, 2.0f, 0.0f}, 0x0000, -1, 0, 0},
    {{-8.0f, 3.0f, -5.0f}, {0.0f, 2.0f, 0.0f}, 0x0000, -1, 0, 0},
    {{-2.5f, 4.0f, 8.0f}, {-1.0f, 1.8f, -1.0f}, 0x0000, -1, 0, 0},
    {{2.5f, 4.0f, 8.0f}, {1.0f, 1.8f, -1.0f}, 0x0000, -1, 0, 0},
    {{-1.5f, 2.0f, -3.8f}, {0.2f, 1.6f, 0.0f}, 0x0000, -1, 0, 0},
    {{1.5f, 2.0f, -3.8f}, {-0.2f, 1.6f, 0.0f}, 0x0000, -1, 0, 0},
};
/* 0x4A34 (end of s_onboard_presets) */
const Vec g_live_camera_shake_dirs[LIVE_CAMERA_SHAKE_DIR_NUM] = {
    {1.0f, 0.0f, 0.0f},   {1.0f, 1.5f, 0.0f},  {0.0f, 1.5f, 0.0f},  {-1.0f, 1.5f, 0.0f}, {-1.0f, 0.0f, 0.0f},
    {-1.0f, -1.5f, 0.0f}, {0.0f, -1.5f, 0.0f}, {1.0f, -1.5f, 0.0f}, {0.0f, 0.0f, 0.0f},
};

/* 0x4AA0 (s_side_presets): the side shots. */
static const LiveCameraSidePreset s_side_presets[LIVE_CAMERA_SIDE_SHOT_NUM] = {
    {{1.0f, 1.5f, 50.0f}, {-1.0f, 5.0f, -5.0f}, 0.05f, {0xFF, 0x00, 0x00, 0x00}},
    {{1.0f, 1.5f, -50.0f}, {1.0f, 0.5f, -5.0f}, 0.05f, {0xFF, 0x00, 0x00, 0x00}},
    {{1.0f, 1.5f, -50.0f}, {-1.0f, 1.5f, 5.0f}, 0.05f, {0xFF, 0x00, 0x00, 0x00}},
    {{1.0f, 1.5f, 10.0f}, {-2.0f, 5.0f, -5.0f}, 0.01f, {0xFF, 0x00, 0x00, 0x00}},
    {{5.0f, 0.5f, -5.0f}, {-5.0f, 0.5f, -5.0f}, 0.01f, {0xFF, 0x00, 0x00, 0x00}},
    {{-100.0f, 10.0f, 0.0f}, {-3.0f, 1.5f, 1.0f}, 0.08f, {0xFF, 0x00, 0x00, 0x00}},
    {{100.0f, 10.0f, 0.0f}, {3.0f, 1.5f, 1.0f}, 0.08f, {0xFF, 0x00, 0x00, 0x00}},
    {{3.0f, 0.0f, -3.5f}, {0.0f, 3.0f, 3.5f}, 0.01f, {0xFF, 0x00, 0x00, 0x00}},
    {{0.0f, 4.0f, 3.5f}, {-3.0f, 0.0f, -3.5f}, 0.01f, {0xFF, 0x00, 0x00, 0x00}},
};
/* 0x4BC0 .. 0x5180 (end of s_side_presets) */
const LiveCameraBuiltinEntry g_live_camera_builtin_table[LIVE_CAMERA_BUILTIN_TABLE_NUM] = {
    {{3.75f, -8.8f, 443.0f}, {3.75f, -8.8f, 0.0f}, 55.0f, {3.75f, -8.8f, 443.0f}, {3.75f, -8.8f, 0.0f}, 55.0f, 0.0f, 48, 0, 0},
    {{0.0f, 0.0f, 250.0f}, {0.0f, 0.0f, 0.0f}, 55.0f, {0.0f, 27.0f, 250.0f}, {0.0f, 0.0f, 0.0f}, 55.0f, 0.0f, 60, 0, 0},
    {{-70.0f, 9.85f, -214.32f}, {0.0f, -17.18f, -174.729f}, 55.0f, {-70.0f, 9.85f, -214.32f}, {0.0f, -17.18f, -255.0f}, 55.0f, 0.0f, 108, 0, 0},
    {{3685.258f, 13.684f, -1113.566f}, {3747.689f, -10.877f, -1029.705f}, 55.0f, {3685.258f, 13.684f, -1113.566f}, {3709.074f, 6.929f, -1177.066f}, 55.0f, 0.0f, 108, 0, 0},
    {{3791.747f, -20.0f, -1414.246f}, {3744.037f, -2.962f, -1299.472f}, 55.0f, {3791.747f, -20.0f, -1414.246f}, {3773.244f, -33.577f, -1543.551f}, 55.0f, 0.0f, 84, 0, 0},
    {{376.153f, 23.648f, -3001.576f}, {596.464f, 67.34f, -3240.204f}, 55.0f, {884.013f, -9.535f, -3168.878f}, {505.104f, 0.0f, -3168.878f}, 55.0f, 0.0f, 186, 0, 0},
    {{5750.776f, -29.091f, -1298.18f}, {5750.776f, -22.701f, -1266.297f}, 55.0f, {5750.776f, -29.091f, -1298.18f}, {5750.776f, -28.127f, -1265.812f}, 40.0f, 0.0f, 150, 0, 0},
    {{5848.361f, 35.889f, -532.805f}, {5812.946f, 86.455f, -470.364f}, 55.0f, {6445.659f, 0.5f, -550.927f}, {5292.471f, -66.54f, -386.068f}, 55.0f, 0.0f, 156, 0, 0},
    {{-61.063f, 400.0f, -1000.0f}, {1430.534f, 0.0f, -800.0f}, 55.0f, {0.0f, -5.0f, -600.0f}, {0.0f, -50.0f, -3090.975f}, 55.0f, 0.02f, 0, 2, 0},
    {{45.0f, -10.0f, -700.0f}, {0.0f, 0.0f, -1000.0f}, 55.0f, {13.663f, 5.116f, -1326.897f}, {-17.875f, 5.116f, -1905.745f}, 55.0f, 0.02f, 0, 2, 0},
    {{31.276f, -9.184f, -1680.643f}, {21.171f, -2.077f, -1639.125f}, 55.0f, {31.276f, -9.184f, -1680.643f}, {21.171f, -2.077f, -1639.125f}, 55.0f, 0.0f, 120, 0, 0},
    {{7571.733f, 50.96f, 1317.312f}, {7400.192f, -90.0f, 1230.443f}, 55.0f, {6750.341f, 1.188f, 1470.84f}, {7689.345f, -10.908f, 1550.157f}, 55.0f, 0.0f, 162, 0, 0},
    {{3304.535f, -9.0f, -800.943f}, {2090.352f, 493.118f, -1621.48f}, 55.0f, {3367.616f, -8.738f, -828.943f}, {2007.892f, 445.542f, -1510.625f}, 55.0f, 0.0f, 210, 0, 0},
    {{-5.0f, 0.0f, -731.034f}, {0.0f, -100.0f, -731.034f}, 55.0f, {5.0f, -8.645f, -300.0f}, {0.0f, 20.098f, 0.0f}, 55.0f, 0.03f, 0, 2, 0},
    {{3747.888f, 16.416f, -1099.287f}, {3738.579f, 1.631f, -1069.939f}, 55.0f, {3788.453f, -19.0f, -1412.33f}, {3775.085f, -8.973f, -1344.211f}, 55.0f, 0.023f, 0, 2, 0},
    {{5810.0f, 20.311f, -1256.968f}, {5786.424f, 10.555f, -1300.783f}, 55.0f, {5740.558f, -40.786f, -1282.086f}, {5756.674f, -30.739f, -1229.815f}, 55.0f, 0.015f, 0, 2, 0},
    {{12.109f, -9.031f, -172.374f}, {-89.693f, 50.817f, -5.263f}, 55.0f, {12.109f, -9.031f, -172.374f}, {-89.693f, 50.817f, -5.263f}, 55.0f, 0.015f, 0, 2, 0},
    {{-63.794f, 12.258f, -60.095f}, {528.25f, -185.169f, 10.649f}, 10.0f, {-63.794f, 12.258f, -60.095f}, {528.25f, -185.169f, 10.649f}, 10.0f, 0.015f, 180, 0, 0},
    {{-2.58f, -9.757f, -158.999f}, {32.423f, 11.178f, -392.754f}, 55.0f, {-2.58f, -9.757f, -158.999f}, {32.423f, 11.178f, -392.754f}, 55.0f, 0.015f, 0, 2, 0},
    {{32.779f, 9.674f, -400.296f}, {31.536f, 8.936f, -395.767f}, 55.0f, {32.779f, 9.674f, -400.296f}, {31.536f, 8.936f, -395.767f}, 55.0f, 0.015f, 0, 2, 0},
    {{-10.262f, -5.914f, 40.0f}, {31.536f, 8.936f, -395.767f}, 55.0f, {32.779f, 9.674f, -400.296f}, {31.536f, 8.936f, -395.767f}, 55.0f, 0.015f, 0, 2, 0},
    {{3244.937f, 35.082f, -797.669f}, {3306.698f, -8.648f, -804.076f}, 4.0f, {3244.937f, 35.082f, -797.669f}, {3306.698f, -8.648f, -804.076f}, 4.0f, 0.015f, 0, 2, 0},
    {{6771.114f, 8.669f, 1467.206f}, {6510.342f, 1.352f, 1457.3531f}, 4.003f, {5982.833f, 8.208f, 1484.449f}, {6059.959f, 1.918f, 1434.55f}, 20.0f, 0.0f, 79, 0, 0},
};
/* clang-format on */

/* ------------------------------------------------------------------------------------------------
 * .bss (0x1148 - 0x1800; the code addresses it relative to 0x1148)
 * --------------------------------------------------------------------------------------------- */

/* 0x1148: cleared by live_camera_init, not read (0x114C..0x114F are not used). */
static u8 s_unk_1148;
/* 0x1150: opacity of the music list (2.0 when the choice moves, then fades). */
static f32 s_bgm_title_alpha;
/* 0x1154: horizontal scroll of the music list (starts at +-s_bgm_spacing, eases to 0). */
static f32 s_bgm_scroll;
/* 0x1158: half the distance between the brackets around the chosen music (follows its width). */
static f32 s_bgm_bracket;
/* 0x115C (s_hud_visible): the replay HUD was drawn (live_camera_draw_hud); the replay controls only
 * react while it is. */
static u8 s_hud_visible;
/* 0x1160 (s_hud_panel_alpha): opacity of the HUD panels (s_hud_panel). */
static f32 s_hud_panel_alpha[LIVE_CAMERA_HUD_PANEL_NUM];
/* 0x116C: distance between the entries of the music list. */
static f32 s_bgm_spacing;
/* 0x1170: width of the bars beside the music list. */
static f32 s_bgm_bar_width;
/* 0x1174: the HUD panel shown (Z cycles 0 .. 3, 3: none). */
static s16 s_hud_panel;
/* 0x1176: entry of the music list under the cursor. */
static s16 s_bgm_cursor;
/* 0x1178: the music list: names ("<note>" + title) and music of each entry. */
static char s_bgm_names[LIVE_CAMERA_BGM_NUM][LIVE_CAMERA_BGM_NAME_LEN];
/* 0x1750 */
static s16 s_bgm_count;
/* 0x1754 */
static s16 s_bgm_ids[LIVE_CAMERA_BGM_NUM];
/* 0x17AC: restart the replay music with "Brain Cleaner" (never set in this file). */
static u8 s_bgm_reset;
/* 0x17AE: cleared by live_camera_init, not read. */
static s16 s_unk_17AE;
/* 0x17B0 (s_table_length): frames of the whole scripted table (live_camera_get_table_length). */
static s32 s_table_length;
/* 0x17B4 (s_shot_kind): LIVE_CAMERA_SHOT_* of the current course camera shot. */
static u8 s_shot_kind;
/* 0x17B8: the zone (s_balls) nearest to the followed machine. */
static s32 s_nearest_ball;
/* 0x17BC: the course camera chosen for that zone. */
static s32 s_course_shot;
/* 0x17C0 (s_cue_skip): music cues to ignore before the next cut (mode AUTO). */
static u8 s_cue_skip;
/* 0x17C4 (s_table): the tables of live_camera_load_tables. */
static LiveCameraTableEntry* s_table;
/* 0x17C8 */
static LiveCameraShot* s_shots;
/* 0x17CC: the zones of the course cameras (points along the course). */
static Vec* s_balls;
/* 0x17D0 (s_ease): the ease movement of the dolly shots and of the eased table entries. */
static LiveCameraEase s_ease;
/* 0x17E8 (inside s_ease): squared distance from the eye to the machine in the last frame
 * (course camera). */
static f32 s_shot_dist;
/* 0x17EC (inside s_ease): smallest squared distance from the eye to the machine in the shot
 * (course camera). */
static f32 s_shot_min_dist;
/* 0x17F0: cleared by live_camera_onboard_init, never read. */
static f32 s_unk_17F0;
/* 0x17F4: cleared by live_camera_onboard_init, never read. */
static f32 s_unk_17F4;
/* 0x17F8 (s_rival, 8 bytes): the machine the rival camera films from. */
static s32 s_rival;

/* ------------------------------------------------------------------------------------------------
 * Helpers (inline in the original)
 * --------------------------------------------------------------------------------------------- */

/* The game's random number generator (g_rand_seed): 0 .. 0x7FFF. */
static inline u32 live_camera_rand(void) {
    g_rand_seed = g_rand_seed * 0x676A4B6B + 0x33CB;
    return (g_rand_seed >> 16) & 0x7FFF;
}

/* `index` wrapped into the machines once. */
static inline s32 live_camera_wrap_car(s32 index) {
    if (index > car_get_num() - 1) {
        return 0;
    }
    if (index < 0) {
        return car_get_num() - 1;
    }
    return index;
}

/* Keeps cam->target within the machines. */
static inline void live_camera_clamp_target(LiveCamera* cam) {
    if (cam->target >= car_get_num()) {
        cam->target = 0;
    }
    if (cam->target < 0) {
        cam->target = car_get_num() - 1;
    }
}

/* The replay controls react: the HUD is shown, no fade, not paused, a replay plays and it has more than
 * 30 frames left. */
static inline BOOL live_camera_replay_input_allowed(void) {
    u32 end;

    if (s_hud_visible == 0) {
        return FALSE;
    }
    if (fade_is_active() != 0) {
        return FALSE;
    }
    if (game_is_paused() != 0) {
        return FALSE;
    }
    if (replay_is_playing() == 0) {
        return FALSE;
    }
    end = replay_get_frame_count() - 30;
    if (replay_get_frame() >= end) {
        return FALSE;
    }
    return TRUE;
}

/* Starts the music `bgm`: a pilot theme (sound_bgm_play_pilot), else "Brain Cleaner" (sound id 0x26) or
 * one of the covers (SOUND_BGM_SECRET_MC, SOUND_BGM_SECRET_BB). */
static inline void live_camera_bgm_play(s16 bgm) {
    if (bgm < LIVE_CAMERA_BGM_PILOT_NUM) {
        sound_bgm_play_pilot((u8)bgm);
        return;
    }
    switch (bgm) {
        case LIVE_CAMERA_BGM_BRAIN_CLEANER:
            sound_bgm_play(g_sound_streams->adxt[0], 0x26);
            break;
        case LIVE_CAMERA_BGM_COVER_MUTE_CITY:
            sound_bgm_play(g_sound_streams->adxt[0], SOUND_BGM_SECRET_MC);
            break;
        case LIVE_CAMERA_BGM_COVER_BIG_BLUE:
            sound_bgm_play(g_sound_streams->adxt[0], SOUND_BGM_SECRET_BB);
            break;
        default:
            sound_bgm_play(g_sound_streams->adxt[0], 0x26);
            break;
    }
}

/* Starts the pilot sequence that goes with the music `bgm` (sound_pilot_seq_start does it once until
 * g_sound_pilot_seq_started is cleared; the covers use the next index). */
static inline void live_camera_bgm_start_seq(s16 bgm) {
    switch (bgm) {
        case LIVE_CAMERA_BGM_COVER_MUTE_CITY:
            sound_pilot_seq_start((u8)(bgm + 1));
            break;
        case LIVE_CAMERA_BGM_COVER_BIG_BLUE:
            sound_pilot_seq_start((u8)(bgm + 1));
            break;
        default:
            sound_pilot_seq_start((u8)bgm);
            break;
    }
}

/* Keeps the eye inside the course: a sphere moved from `center` (NULL: cam->at) to the eye is stopped by
 * the track and the course meshes (coli_course_hit), and the eye is put where it stops. */
static inline void live_camera_collide(LiveCamera* cam, const Vec* center) {
    f32 t;
    s32 node;
    Vec from;
    Vec normal;

    mathutil_mtxA_push();
    node = coli_track_find_nearest_node(&cam->eye, &t);
    if (center != NULL) {
        from = *center;
    } else {
        from = cam->at;
    }
    coli_course_hit(&cam->eye, &from, &t, &normal, 0x40005, &node, 1, NULL, NULL, NULL);
    mathutil_mtxA_pop();
}

/* Puts `pos` into the translation of matrix A. */
static inline void live_camera_mtxA_set_translation(const Vec* pos) {
    MathutilScratch* scratch = mathutil_scratch();

    scratch->mtxa[0][3] = pos->x;
    scratch->mtxa[1][3] = pos->y;
    scratch->mtxa[2][3] = pos->z;
}

/* Squared distance between two points (the order of the original: (a - b) components). */
static inline f32 live_camera_dist2(const Vec* a, const Vec* b) {
    f32 dx = a->x - b->x;
    f32 dy = a->y - b->y;
    f32 dz = a->z - b->z;

    return ppc_len2(dx, dy, dz);
}

/* Frames of a scripted table entry. port: the original reads them through main.dol 0x80008E30 (util.c
 * debug_nop), which returns its argument unchanged on the console (the tables are converted to the
 * native byte order when loaded). */
static inline u32 live_camera_table_frames(const LiveCameraTableEntry* entry) { return entry->frames; }

/* Type LIVE_CAMERA_TYPE_ERROR of s_live_camera_type_init and s_live_camera_type_update: panics with
 * "livecam error". */
/* @orig main_rel 0x0000DA34 */
static void live_camera_error(LiveCamera* cam) {
    (void)cam;
    GAME_PANIC_AT("live_camera.c", 52, "livecam error\n");
}

/* C stick down / up: follow the next / previous machine; machines with flag 0x800 are skipped and the
 * game camera is used when every machine has it. */
/* @orig main_rel 0x0000DA6C */
void live_camera_switch_target(LiveCamera* cam) {
    s32 dir;
    u32 car_flags;
    s16 start;

    if (!live_camera_replay_input_allowed()) {
        return;
    }
    dir = 1;
    if (g_pad_buttons[0].stick_pressed & PAD_SUBSTICK_DOWN) {
        dir = 1;
        ((Car*)car_get(cam->target))->camera_index = -1;
        cam->target++;
        ((Car*)car_get(live_camera_wrap_car(cam->target)))->camera_index = 0;
        camera_set_cut(0);
        game_camera_stop_shake(0);
        camera_restart();
    }
    live_camera_clamp_target(cam);
    cam->selected_target = cam->target;
    if (g_pad_buttons[0].stick_pressed & PAD_SUBSTICK_UP) {
        dir = -1;
        ((Car*)car_get(cam->target))->camera_index = -1;
        cam->target--;
        ((Car*)car_get(live_camera_wrap_car(cam->target)))->camera_index = 0;
        camera_set_cut(0);
        game_camera_stop_shake(0);
        camera_restart();
    }
    live_camera_clamp_target(cam);
    cam->selected_target = cam->target;
    car_flags = car_get_flags(cam->target);
    if ((car_flags & CAR_FLAG_OFF_COURSE) && !(car_flags & CAR_FLAG_RESTORE)) {
        start = cam->target;
        do {
            ((Car*)car_get(cam->target))->camera_index = -1;
            cam->target += dir;
            ((Car*)car_get(live_camera_wrap_car(cam->target)))->camera_index = 0;
            live_camera_clamp_target(cam);
        } while ((car_get_flags(cam->target) & CAR_FLAG_OFF_COURSE) && start != cam->target);
        live_camera_clamp_target(cam);
        cam->selected_target = cam->target;
        if (start == cam->target) {
            camera_set_selected_value(1);
            camera_set_target(cam->target);
            camera_set_type(0, 0);
            camera_set_target(cam->target);
            camera_set_selected_value(0);
            return;
        }
        camera_restart();
    }
    live_camera_clamp_target(cam);
    cam->selected_target = cam->target;
    camera_set_target(cam->target);
}

/* A button: the next live camera mode, or the next game camera view after the last mode. */
/* @orig main_rel 0x0000DE14 */
void live_camera_cycle_view(LiveCamera* cam) {
    u8 pressed;

    if (!live_camera_replay_input_allowed()) {
        return;
    }
    pressed = 0;
    if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
        pressed = 1;
    }
    if (pressed == 0) {
        return;
    }
    s_hud_panel_alpha[0] = 1.0f;
    if (cam->view == LIVE_CAMERA_VIEW_LIVE) {
        cam->mode++;
    } else {
        cam->view++;
    }
    if (cam->mode >= LIVE_CAMERA_MODE_MAX) {
        cam->mode = LIVE_CAMERA_MODE_AUTO;
        cam->view = LIVE_CAMERA_VIEW_GAME;
    }
    switch (cam->view) {
        case LIVE_CAMERA_VIEW_LIVE:
            break;
        case LIVE_CAMERA_VIEW_GAME:
            camera_set_type(0, cam->target);
            break;
        case LIVE_CAMERA_VIEW_LIVE_GAME:
            camera_set_type(1, cam->target);
            cam->view = LIVE_CAMERA_VIEW_LIVE;
            /* fallthrough */
        default:
            camera_set_type(1, cam->target);
            break;
    }
    cam->timer = 0;
    cam->flags &= ~LIVE_CAMERA_FLAG_HOLD_SHOT;
    camera_set_cut(0);
}

/* Builds the replay music list: the themes of the unlocked pilots (LIVE_CAMERA_BGM_PILOT_NUM pilots, in pilot
 * order), Brain Cleaner (where the cursor starts) and the two unlocked covers; spacing and bar width are 300 and
 * 320 in wide screen, else 234 and 230; the alphas start at 0. Caller: camera_create. */
/* @orig main_rel 0x0000DF74 */
void live_camera_bgm_init(void) {
    s16 i;

    if (prog_is_wide_screen()) {
        s_bgm_spacing = 300.0f;
        s_bgm_bar_width = 320.0f;
    } else {
        s_bgm_spacing = 234.0f;
        s_bgm_bar_width = 230.0f;
    }
    s_hud_panel = 0;
    s_bgm_cursor = 0;
    s_bgm_scroll = 0.0f;
    s_bgm_bracket = s_bgm_spacing * 0.5f;
    memset(s_bgm_names, 0, sizeof(s_bgm_names));
    s_bgm_count = 0;
    for (i = 0; i < LIVE_CAMERA_BGM_PILOT_NUM; i++) {
        if (progress_is_pilot_unlocked(i) != 0) {
            s_bgm_ids[s_bgm_count] = i;
            sprintf(s_bgm_names[s_bgm_count], "\x81\xF4%s", g_pilot_names[i]);
            s_bgm_count++;
        }
    }
    s_bgm_ids[s_bgm_count] = LIVE_CAMERA_BGM_BRAIN_CLEANER;
    sprintf(s_bgm_names[s_bgm_count],
            "\x81\xF4"
            "Brain Cleaner");
    s_bgm_cursor = s_bgm_count;
    s_bgm_count++;
    if (progress_is_bgm_unlocked(0) != 0) {
        s_bgm_ids[s_bgm_count] = LIVE_CAMERA_BGM_COVER_MUTE_CITY;
        sprintf(s_bgm_names[s_bgm_count],
                "\x81\xF4"
                "Cover of Mute City's theme");
        s_bgm_count++;
    }
    if (progress_is_bgm_unlocked(1) != 0) {
        s_bgm_ids[s_bgm_count] = LIVE_CAMERA_BGM_COVER_BIG_BLUE;
        sprintf(s_bgm_names[s_bgm_count],
                "\x81\xF4"
                "Cover of Big Blue's theme");
        s_bgm_count++;
    }
    s_bgm_title_alpha = 0.0f;
    s_hud_panel_alpha[0] = 0.0f;
    s_hud_panel_alpha[1] = 0.0f;
    s_hud_panel_alpha[2] = 0.0f;
}

/* The replay music list: keeps the music going (title: the pilot sequence; replays: live_camera_bgm_start_seq);
 * while its HUD shows, a replay plays and the game is not paused: Brain Cleaner after a reset; in MD_REPLAY the
 * analog R / L of controller 1 moves the cursor to the next / previous music (wrapping), which plays after 60
 * frames; Z cycles the HUD panels. Caller: camera_exec. */
/* @orig main_rel 0x0000E174 */
void live_camera_bgm_update(void) {
    s16 i;

    if (g_game_mode == MD_TITLE) {
        sound_pilot_seq_start((u8)s_bgm_current);
    } else if (g_game_mode == MD_REPLAY || replay_is_playing() != 0) {
        live_camera_bgm_start_seq(s_bgm_current);
    }
    if (s_hud_visible == 0) {
        return;
    }
    if (game_is_paused() != 0) {
        return;
    }
    if (replay_is_playing() == 0) {
        return;
    }
    if (s_bgm_reset != 0) {
        s_bgm_selected = LIVE_CAMERA_BGM_BRAIN_CLEANER;
        s_bgm_reset = 0;
        if (s_bgm_current != LIVE_CAMERA_BGM_BRAIN_CLEANER) {
            s_bgm_current = LIVE_CAMERA_BGM_BRAIN_CLEANER;
            g_sound_pilot_seq_started = 0;
        }
        live_camera_bgm_play(s_bgm_current);
        live_camera_bgm_start_seq(s_bgm_current);
    }
    if (g_game_mode == MD_REPLAY) {
        if (g_pad_buttons[0].stick_repeat & PAD_TRIGGER_R_ANALOG) {
            s_bgm_cursor++;
            s_bgm_change_delay = 60;
            s_bgm_title_alpha = 2.0f;
            s_bgm_scroll = s_bgm_spacing;
            sound_se_play(LIVE_CAMERA_SE_BGM_MOVE);
        }
        if (g_pad_buttons[0].stick_repeat & PAD_TRIGGER_L_ANALOG) {
            s_bgm_scroll = -s_bgm_spacing;
            s_bgm_change_delay = 60;
            s_bgm_cursor--;
            s_bgm_title_alpha = 2.0f;
            sound_se_play(LIVE_CAMERA_SE_BGM_MOVE);
        }
    }
    /* The music under the cursor plays once the delay is over; the title fades by 0.01 a frame. */
    if (s_bgm_change_delay != 0) {
        s_bgm_change_delay--;
    } else if (s_bgm_title_alpha != 0.0f) {
        s_bgm_title_alpha -= 0.01f;
    }
    if (s_bgm_cursor < 0) {
        s_bgm_cursor = s_bgm_count - 1;
    }
    if (s_bgm_cursor > s_bgm_count - 1) {
        s_bgm_cursor = 0;
    }
    s_bgm_selected = s_bgm_ids[s_bgm_cursor];
    if (s_bgm_selected < 0) {
        s_bgm_selected = LIVE_CAMERA_BGM_COVER_BIG_BLUE;
    }
    if (s_bgm_selected >= LIVE_CAMERA_BGM_NUM) {
        s_bgm_selected = 0;
    }
    if (s_bgm_current != s_bgm_selected && s_bgm_change_delay == 0) {
        s_bgm_current = s_bgm_selected;
        g_sound_pilot_seq_started = 0;
        live_camera_bgm_play(s_bgm_current);
    }
    live_camera_bgm_start_seq(s_bgm_current);
    /* Z: next HUD panel (LIVE_CAMERA_HUD_PANEL_NUM is none); the shown one fades in, the others out. */
    if (g_pad_buttons[0].repeat & PAD_TRIGGER_Z) {
        s_hud_panel++;
    }
    if (s_hud_panel >= LIVE_CAMERA_HUD_PANEL_NUM + 1) {
        s_hud_panel = 0;
    }
    for (i = 0; i < LIVE_CAMERA_HUD_PANEL_NUM; i++) {
        if (i == s_hud_panel) {
            s_hud_panel_alpha[i] += 0.02f;
        } else {
            s_hud_panel_alpha[i] -= 0.02f;
        }
        if (s_hud_panel_alpha[i] < 0.0f) {
            s_hud_panel_alpha[i] = 0.0f;
        }
        if (s_hud_panel_alpha[i] > 1.0f) {
            s_hud_panel_alpha[i] = 1.0f;
        }
    }
}

/* The music list of the replay: five titles around the cursor, brackets around the chosen one, the bars
 * and the note sprite. */
/* @orig main_rel 0x0000E688 */
static void live_camera_draw_bgm(f32 alpha) {
    char lines[5][LIVE_CAMERA_BGM_NAME_LEN + 1];
    FontSprite sprite;
    GXColor color = {0x00, 0x32, 0xFF, 0xFF};
    f32 a;
    f32 width;
    s16 i;
    s16 index;

    a = alpha < 0.0f ? 0.0f : (alpha > 1.0f ? 1.0f : alpha);
    s_bgm_scroll = s_bgm_scroll + 0.2 * -s_bgm_scroll;
    for (i = 0; i < 5; i++) {
        index = (s16)(i + s_bgm_cursor - 2);
        if (index < 0) {
            index = (s16)(index + s_bgm_count);
        } else if (index > s_bgm_count - 1) {
            index = (s16)(index - s_bgm_count);
        }
        /* both branches are the same in the original */
        if (i == 2) {
            sprintf(lines[i], "%s", s_bgm_names[index]);
        } else {
            sprintf(lines[i], "%s", s_bgm_names[index]);
        }
    }
    if (a <= 0.0f) {
        return;
    }
    font_print_reset();
    font_print_set_z(2.0f);
    font_print_set_scale(0.6f, 0.6f);
    font_print_set_alpha(a);
    font_print_set_space_scale(0.5f);
    font_print_set_align(9);
    font_print_add_flags(0xC0000000);
    for (i = 0; i < 5; i++) {
        font_print_set_pos(s_bgm_scroll + (320.0f + s_bgm_spacing * (f32)(i - 2)), 62.0f);
        font_print(lines[i]);
    }
    width = font_get_text_width(lines[2]);
    s_bgm_bracket = s_bgm_bracket + 0.2f * ((16.0f + width) * 0.5f - s_bgm_bracket);
    font_print_set_color(color);
    font_print_set_pos(320.0f + s_bgm_bracket, 62.0f);
    font_print("]");
    font_print_set_pos(320.0f - s_bgm_bracket, 62.0f);
    font_print("[");
    /* the bars on both sides (both branches are the same in the original) */
    if (prog_is_wide_screen()) {
        sprite = g_font_sprite_default;
        sprite.id = 5;
        sprite.x = 320.0f - s_bgm_spacing * 0.5f;
        sprite.y = 62.0f;
        sprite.color = (GXColor){0x00, 0x00, 0x00, 0xFF};
        sprite.scale_x *= s_bgm_bar_width / (f32)bitmap_get_width(5);
        sprite.scale_y *= (f32)(32 / bitmap_get_height(sprite.id));
        sprite.alpha = a;
        sprite.z = 1.0f;
        sprite.flags = 0x8000B;
        sprite_put(&sprite);
        sprite.flags = 9;
        sprite.x = 320.0f + s_bgm_spacing * 0.5f;
        sprite_put(&sprite);
    } else {
        sprite = g_font_sprite_default;
        sprite.id = 5;
        sprite.x = 320.0f - s_bgm_spacing * 0.5f;
        sprite.y = 62.0f;
        sprite.color = (GXColor){0x00, 0x00, 0x00, 0xFF};
        sprite.scale_x *= s_bgm_bar_width / (f32)bitmap_get_width(5);
        sprite.scale_y *= (f32)(32 / bitmap_get_height(sprite.id));
        sprite.alpha = a;
        sprite.z = 1.0f;
        sprite.flags = 0x8000B;
        sprite_put(&sprite);
        sprite.flags = 9;
        sprite.x = 320.0f + s_bgm_spacing * 0.5f;
        sprite_put(&sprite);
    }
    sprite = g_font_sprite_default;
    sprite.id = 0x9607;
    sprite.x = 320.0f;
    sprite.y = 62.0f;
    sprite.z = 3.0f;
    sprite.flags = 0xA;
    sprite.alpha = a;
    sprite_put_frame_ex(&sprite, prog_is_wide_screen() ? 940.0f : 650.0f, 36.0f, 0.0f, 0.0f, 3.0f, 3.0f);
}

/* Starts the live camera following machine `target`: course cameras where the course has them; with
 * `table_mode` its scripted table (LIVE_CAMERA_MODE_TABLE), else LIVE_CAMERA_MODE_OLD_RANDOM with SIDE shot 9
 * next; in MD_TITLE (and in replays) without table mode, LIVE_CAMERA_MODE_AUTO (the title also starts the cover of
 * Mute City's theme). Callers: camera_set_type, camera_restart. */
/* @orig main_rel 0x0000EBE4 */
void live_camera_init(LiveCamera* cam, s16 target, s32 table_mode, f32 aspect) {
    u32 i;

    s_unk_17AE = 0;
    (void)s_unk_17AE; /* port: never read by the game; silences -Wunused-but-set-global */
    s_table_length = -1;
    s_bgm_change_delay = 60;
    s_bgm_scroll = 0.0f;
    s_hud_visible = 0;
    s_unk_1148 = 0;
    (void)s_unk_1148; /* port: never read by the game */
    s_shot_kind = 0;
    cam->flags &= ~LIVE_CAMERA_FLAG_COURSE_CAMERAS;
    for (i = 0; i < LIVE_CAMERA_COURSE_CAMERA_COURSE_NUM; i++) {
        if (s_course_camera_courses[i] == stage_get_course()) {
            cam->flags |= LIVE_CAMERA_FLAG_COURSE_CAMERAS;
        }
    }
    if (table_mode != 0) {
        cam->mode = LIVE_CAMERA_MODE_TABLE;
        cam->next_type = LIVE_CAMERA_TYPE_TABLE;
        cam->next_shot = 0;
        cam->cut = 0;
        cam->table_index = 0;
        live_camera_table_calc_length(cam);
    } else {
        cam->mode = LIVE_CAMERA_MODE_OLD_RANDOM;
        cam->next_type = LIVE_CAMERA_TYPE_SIDE;
        cam->next_shot = 9;
        cam->cut = 0;
        cam->table_index = 0;
    }
    cam->view = LIVE_CAMERA_VIEW_LIVE;
    cam->timer = 210;
    cam->idle_frames = 0;
    cam->flags &= ~LIVE_CAMERA_FLAG_HOLD_SHOT;
    cam->aspect = aspect;
    cam->roll = 0;
    cam->prev_eye = cam->eye;
    cam->selected_target = target;
    cam->target = target;
    s_nearest_ball = 0;
    s_course_shot = 0;
    live_camera_stop_shake();
    if (g_game_mode == MD_TITLE && table_mode == 0) {
        s_bgm_reset = 0;
        s_cue_skip = 2;
        cam->mode = LIVE_CAMERA_MODE_AUTO;
        s_bgm_selected = LIVE_CAMERA_BGM_COVER_MUTE_CITY;
        g_sound_pilot_seq_started = 0;
        if (s_bgm_current != LIVE_CAMERA_BGM_COVER_MUTE_CITY) {
            s_bgm_current = LIVE_CAMERA_BGM_COVER_MUTE_CITY;
        }
        sound_bgm_play(g_sound_streams->adxt[0], 1);
        sound_pilot_seq_start((u8)s_bgm_current);
    } else if (replay_is_playing() != 0 && table_mode == 0) {
        cam->mode = LIVE_CAMERA_MODE_AUTO;
    }
    if (s_bgm_reset != 0) {
        s_cue_skip = 2;
    }
}

/* Runs the init function of the live camera's current type again (s_live_camera_type_init) and marks a cut of
 * view 0. Caller: camera_restart. */
/* @orig main_rel 0x0000EE04 */
void live_camera_restart_type(LiveCamera* cam) {
    s_live_camera_type_init[cam->type](cam);
    camera_set_cut(0);
}

/* Where the followed machine is in a round tube (or, on course 0xB, between 1800 and 9350 along it), the
 * planned shot is replaced by an onboard or rival one. */
static inline void live_camera_check_tube(LiveCamera* cam) {
    CarCourse* course;

    if (cam->target == 0xFF || cam->target < 0 || cam->type == LIVE_CAMERA_TYPE_TABLE || cam->type == -1) {
        return;
    }
    course = (CarCourse*)car_get_course(cam->target);
    if (course == NULL) {
        return;
    }
    if (course->seg_flags & COLI_SEG_FLAG_ROUND_CLOSED) {
        if ((course->seg_flags & COLI_SEG_FLAG_OUTSIDE) && stage_get_course() != 0x23) {
            return;
        }
        if (effect_rand() % 2 != 0) {
            cam->next_type = LIVE_CAMERA_TYPE_ONBOARD;
        } else {
            cam->next_type = LIVE_CAMERA_TYPE_RIVAL;
        }
        cam->flags &= ~LIVE_CAMERA_FLAG_HOLD_SHOT;
    }
    if (stage_get_course() == 0xB && !(9350.0f < course->lap_distance) && !(course->lap_distance < 1800.0f)) {
        if (effect_rand() % 2 != 0) {
            cam->next_type = LIVE_CAMERA_TYPE_ONBOARD;
        } else {
            cam->next_type = LIVE_CAMERA_TYPE_RIVAL;
        }
        cam->flags &= ~LIVE_CAMERA_FLAG_HOLD_SHOT;
    }
}

/* The live camera's update (through camera_live_camera_exec): the mode chooses the next type and shot, a new type
 * or shot runs its init function, then the type's update function, the shake, the view matrix and the frustum.
 * Caller: camera_live_camera_exec. */
/* @orig main_rel 0x0000EE44 */
void live_camera_update(LiveCamera* cam) {
    S16Vec rot;

    /* Clear the cut flag, keep the eye as prev_eye, count the shot timer down by the frame step. */
    cam->flags &= ~CAMERA_FLAG_CUT;
    cam->prev_eye = cam->eye;
    if (cam->timer != 0) {
        cam->timer -= s_frame_step;
    }
    /* SELECT: stick down / up of controller 1 steps the type over 0..3 (wrapping) unless paused; TABLE:
     * live_camera_table_next; AUTO: live_camera_choose_next on the music's marker (after s_cue_skip markers) or when
     * idle_frames passes 240 updates; COURSE, CAR, OLD_RANDOM: live_camera_choose_next when the timer is 0 or above
     * 210 and the shot is not held. */
    switch (cam->mode) {
        case LIVE_CAMERA_MODE_SELECT:
            if (game_is_paused() == 0) {
                if (g_pad_buttons[0].stick_pressed & PAD_STICK_DOWN) {
                    cam->next_type++;
                    cam->next_shot = 0;
                }
                if (g_pad_buttons[0].stick_pressed & PAD_STICK_UP) {
                    cam->next_type--;
                    cam->next_shot = 0;
                }
                if (cam->next_type >= 4) {
                    cam->next_type = 0;
                }
                if (cam->next_type < 0) {
                    cam->next_type = 3;
                }
            }
            break;
        case LIVE_CAMERA_MODE_TABLE:
            live_camera_table_next(cam);
            break;
        case LIVE_CAMERA_MODE_AUTO:
        case LIVE_CAMERA_MODE_COURSE:
        case LIVE_CAMERA_MODE_CAR:
        case LIVE_CAMERA_MODE_OLD_RANDOM:
            if (cam->mode == LIVE_CAMERA_MODE_AUTO) {
                cam->idle_frames++;
                cam->flags &= ~LIVE_CAMERA_FLAG_HOLD_SHOT;
                if (sound_get_seq_marker()) {
                    if (s_cue_skip != 0) {
                        s_cue_skip--;
                    } else {
                        live_camera_choose_next(cam);
                        sound_set_seq_marker(0);
                        cam->idle_frames = 0;
                    }
                }
                if (cam->idle_frames > 240) {
                    cam->idle_frames = 0;
                    live_camera_choose_next(cam);
                    sound_set_seq_marker(0);
                }
            } else if (cam->timer == 0 || cam->timer > 210.0) {
                if (!(cam->flags & LIVE_CAMERA_FLAG_HOLD_SHOT)) {
                    live_camera_choose_next(cam);
                }
            }
            break;
        default:
            break;
    }
    /* CAMERA_MODE_3P_LIVE: SIDE becomes (SIDE + 1) % 3, CHASE. */
    if (camera_get_mode() == CAMERA_MODE_3P_LIVE && cam->next_type == LIVE_CAMERA_TYPE_SIDE) {
        cam->next_type = (s16)((cam->next_type + 1) % 3);
    }
    if (cam->type != cam->next_type) {
        live_camera_check_tube(cam);
        cam->type = cam->next_type;
        s_live_camera_type_init[cam->type](cam);
        camera_set_cut(0);
    }
    if (cam->shot != cam->next_shot) {
        live_camera_check_tube(cam);
        cam->shot = cam->next_shot;
        s_live_camera_type_init[cam->type](cam);
        camera_set_cut(0);
    }
    /* TABLE (and no type) follows no machine; the view looks at `at` with the up vector for ONBOARD and SIDE,
     * else with the roll. */
    if (cam->type == LIVE_CAMERA_TYPE_TABLE || cam->type == -1) {
        cam->target = -1;
    } else {
        cam->target = cam->selected_target;
    }
    s_live_camera_type_update[cam->type](cam);
    live_camera_apply_shake(cam);
    mathutil_mtx_copy(cam->view_mtx, cam->prev_view_mtx);
    if (cam->type == LIVE_CAMERA_TYPE_ONBOARD || cam->type == LIVE_CAMERA_TYPE_SIDE) {
        mathutil_mtxA_from_lookat_up(&cam->eye, &cam->up, &cam->at);
    } else {
        mathutil_mtxA_from_lookat_roll(&cam->eye, &cam->at, cam->roll);
    }
    mathutil_mtxA_to_mtx(cam->view_mtx);
    mathutil_mtxA_to_euler(&rot);
    view_frustum_set(&cam->eye, &rot, cam->fovy, cam->aspect, 0.0f, 0.0f);
    view_frustum_get(&cam->frustum);
}

/* The replay HUD: the camera mode / view name, the speed meter and the camera icon (one panel at a
 * time, Z), and the music list. */
/* @orig main_rel 0x0000F3D0 */
void live_camera_draw_hud(LiveCamera* cam) {
    FontSprite icon;
    FontSprite meter;
    f32 alpha;
    s32 speed;

    /* Only while a replay plays, the next type is not TABLE and the game is not paused. */
    if (replay_is_playing() == 0) {
        return;
    }
    if (cam->next_type == LIVE_CAMERA_TYPE_TABLE) {
        return;
    }
    if (game_is_paused() != 0) {
        return;
    }
    s_hud_visible = 1;
    live_camera_draw_bgm(s_bgm_title_alpha);

    /* Panel 0: the mode name (SELECT CAMERA in SELECT) or the view name. */
    alpha = s_hud_panel_alpha[0];
    font_print_reset();
    font_print_set_font(6);
    font_print_add_flags(0xC0000000);
    font_print_set_align(9);
    font_print_set_space_scale(0.5f);
    font_print_set_pos(320.0f, 32.0f);
    font_print_set_alpha(alpha);
    switch (cam->view) {
        case LIVE_CAMERA_VIEW_LIVE:
            if (cam->mode == LIVE_CAMERA_MODE_SELECT) {
                font_printf("SELECT CAMERA\n");
            } else {
                print_set_color(0x33);
                font_printf("%s\n", s_live_camera_mode_names[cam->mode]);
                print_set_color(0xFF);
            }
            break;
        case LIVE_CAMERA_VIEW_GAME:
            font_printf("GAME CAMERA\n");
            break;
        case LIVE_CAMERA_VIEW_LIVE_GAME:
            font_printf("LIVE WITH GAME CAMERA\n");
            break;
    }

    /* Panel 1: the followed machine's speed and the meter sprite. */
    alpha = s_hud_panel_alpha[1];
    speed = (s32)car_get_speed(cam->target);
    font_print_reset();
    if (g_game_mode == MD_REPLAY) {
        font_print_set_font(0x2B);
    } else {
        font_print_set_font(0xF);
    }
    sprite_push_wide();
    sprite_set_wide_center(0x220);
    font_print_set_pos(484.0f, 424.0f);
    font_print_set_gap(2.0f, 0.0f);
    font_print_set_alpha(alpha);
    font_printf("%4d", speed);
    meter = g_font_sprite_default;
    meter.id = 0x9401;
    if (g_game_mode == MD_REPLAY) {
        meter.id = 0x9601;
    }
    meter.x = 588.0f;
    meter.y = 443.0f;
    meter.alpha = alpha;
    sprite_put(&meter);
    sprite_pop_wide();

    /* Panel 2: the camera icon. */
    alpha = s_hud_panel_alpha[2];
    icon = g_font_sprite_default;
    icon.id = 0x941F;
    if (g_game_mode == MD_REPLAY) {
        icon.id = 0x9602;
    }
    sprite_push_wide();
    sprite_set_wide_center(0x220);
    icon.x = 480.0f;
    icon.y = 430.0f;
    icon.alpha = alpha;
    sprite_put(&icon);
    sprite_pop_wide();
}

/* port: the tables are big-endian on the disc. The native layouts have the sizes of the file records
 * (no pointers), so each record is converted in place after the read. */
_Static_assert(sizeof(LiveCameraTableEntry) == 0x54, "LiveCameraTableEntry must match the file record");
_Static_assert(sizeof(LiveCameraShot) == 0x28, "LiveCameraShot must match the file record");
_Static_assert(sizeof(Vec) == 0xC, "Vec must match the file record");

/* One LiveCameraKey of a camera table entry from the big-endian bytes at `raw`: the first word, eye, point looked at,
 * field of view and roll. Caller: live_camera_table_from_be (the start and end key of each entry). */
static void live_camera_key_from_be(LiveCameraKey* key, const u8* raw) {
    key->unused_00 = read_be_u32(raw + 0x00);
    key->eye.x = read_be_f32(raw + 0x04);
    key->eye.y = read_be_f32(raw + 0x08);
    key->eye.z = read_be_f32(raw + 0x0C);
    key->at.x = read_be_f32(raw + 0x10);
    key->at.y = read_be_f32(raw + 0x14);
    key->at.z = read_be_f32(raw + 0x18);
    key->fovy = read_be_f32(raw + 0x1C);
    key->roll = read_be_s16(raw + 0x20);
}

/* Converts the `num` records of the scripted table in place (layout in the note above). */
static void live_camera_table_from_be(LiveCameraTableEntry* entries, s32 num) {
    u8 raw[sizeof(LiveCameraTableEntry)];
    s32 i;

    for (i = 0; i < num; i++) {
        memcpy(raw, &entries[i], sizeof(raw));
        entries[i].frames = read_be_u32(raw + 0x00);
        entries[i].rate = read_be_f32(raw + 0x04);
        live_camera_key_from_be(&entries[i].start, raw + 0x08);
        live_camera_key_from_be(&entries[i].end, raw + 0x2C);
        entries[i].interp = read_be_s16(raw + 0x50);
    }
}

/* Converts the `num` course camera shots in place. */
static void live_camera_shots_from_be(LiveCameraShot* shots, s32 num) {
    u8 raw[sizeof(LiveCameraShot)];
    s32 i;

    for (i = 0; i < num; i++) {
        memcpy(raw, &shots[i], sizeof(raw));
        shots[i].ball = read_be_u32(raw + 0x00);
        shots[i].eye.x = read_be_f32(raw + 0x04);
        shots[i].eye.y = read_be_f32(raw + 0x08);
        shots[i].eye.z = read_be_f32(raw + 0x0C);
        shots[i].at.x = read_be_f32(raw + 0x10);
        shots[i].at.y = read_be_f32(raw + 0x14);
        shots[i].at.z = read_be_f32(raw + 0x18);
        shots[i].roll = read_be_s16(raw + 0x1C);
        shots[i].fovy = read_be_f32(raw + 0x20);
        shots[i].kind = raw[0x24];
    }
}

/* Converts the `num` points of the course camera balls in place. */
static void live_camera_balls_from_be(Vec* balls, s32 num) {
    u8 raw[sizeof(Vec)];
    s32 i;

    for (i = 0; i < num; i++) {
        memcpy(raw, &balls[i], sizeof(raw));
        balls[i].x = read_be_f32(raw + 0x0);
        balls[i].y = read_be_f32(raw + 0x4);
        balls[i].z = read_be_f32(raw + 0x8);
    }
}

/* Loads the live camera files of folder "cam" unless all three are loaded: the scripted table by game mode, then
 * (not on course 0x32) the course camera shots and balls; each is read, its size rounded up to 32 bytes, and
 * converted. Caller: stage_load. */
/* @orig main_rel 0x0000F6A8 */
void live_camera_load_tables(void) {
    LoadFile file;
    char path[0x80];
    u32 size;

    if (s_table_num >= 0 && s_shot_num >= 0 && s_ball_num >= 0) {
        return;
    }
    avfile_change_dir("cam");
    s_table_num = 0;
    s_table = NULL;
    s_shot_num = 0;
    s_shots = NULL;
    s_ball_num = 0;
    s_balls = NULL;
    /* MD_TITLE: livecam_stage_demo_<course>.bin; MD_WINNING: livecam_stage_50_<players>p.bin (winning_flags 2) or
     * livecam_stage_demo_50_end.bin; else livecam_stage_<course>.bin; course 1's file when the course has none. */
    if (g_game_mode == MD_TITLE) {
        sprintf(path, "livecam_stage_demo_%d.bin", game_get_course());
        if (load_open(path, &file) == 0) {
            sprintf(path, "livecam_stage_demo_1.bin");
            load_open(path, &file);
        }
    } else if (g_game_mode == MD_WINNING) {
        if (g_car_race_info.winning_flags & 2) {
            switch (g_car_race_info.vs_players) {
                case 4:
                    sprintf(path, "livecam_stage_50_4p.bin");
                    break;
                case 3:
                    sprintf(path, "livecam_stage_50_3p.bin");
                    break;
                case 2:
                    sprintf(path, "livecam_stage_50_2p.bin");
                    break;
                default:
                    sprintf(path, "livecam_stage_50_2p.bin");
                    break;
            }
        } else {
            sprintf(path, "livecam_stage_demo_50_end.bin");
        }
        load_open(path, &file);
    } else {
        sprintf(path, "livecam_stage_%d.bin", game_get_course());
        if (load_open(path, &file) == 0) {
            sprintf(path, "livecam_stage_1.bin");
            load_open(path, &file);
        }
    }
    s_table_num = load_get_length(&file) / sizeof(LiveCameraTableEntry);
    size = (load_get_length(&file) + 31) & ~31u;
    s_table = alloc_calloc(g_main_heap, size, "live_camera.c", 1421);
    load_read(&file, s_table, size, 0);
    load_close(&file);
    live_camera_table_from_be(s_table, s_table_num);
    if (stage_get_course() == 0x32) {
        avfile_change_dir("..");
        return;
    }
    /* Shots and balls of the course (course 1's when it has none). */
    sprintf(path, "livecam_%d.bin", game_get_course());
    if (load_open(path, &file) == 0) {
        sprintf(path, "livecam_1.bin");
        load_open(path, &file);
    }
    s_shot_num = load_get_length(&file) / sizeof(LiveCameraShot);
    size = (load_get_length(&file) + 31) & ~31u;
    s_shots = alloc_calloc(g_main_heap, size, "live_camera.c", 1445);
    load_read(&file, s_shots, size, 0);
    load_close(&file);
    live_camera_shots_from_be(s_shots, s_shot_num);
    sprintf(path, "livecam_ball_%d.bin", game_get_course());
    if (load_open(path, &file) == 0) {
        sprintf(path, "livecam_ball_1.bin");
        load_open(path, &file);
    }
    s_ball_num = load_get_length(&file) / sizeof(Vec);
    size = (load_get_length(&file) + 31) & ~31u;
    s_balls = alloc_calloc(g_main_heap, size, "live_camera.c", 1462);
    load_read(&file, s_balls, size, 0);
    load_close(&file);
    live_camera_balls_from_be(s_balls, s_ball_num);
    avfile_change_dir("..");
}

/* Frees the scripted table, the shots and the balls of live_camera_load_tables that were loaded (count above 0)
 * and sets their counts to -1. Caller: stage_free. */
/* @orig main_rel 0x0000FA84 */
void live_camera_free_tables(void) {
    if (s_table_num > 0) {
        s_table_num = -1;
        alloc_free(g_main_heap, s_table, "live_camera.c", 1472);
    }
    if (s_shot_num > 0) {
        s_shot_num = -1;
        alloc_free(g_main_heap, s_shots, "live_camera.c", 1473);
    }
    if (s_ball_num > 0) {
        s_ball_num = -1;
        alloc_free(g_main_heap, s_balls, "live_camera.c", 1474);
    }
}

/* Adds the shake (a damped spring set off by live_camera_set_shake) to the eye. */
/* @orig main_rel 0x0000FB50 */
static void live_camera_apply_shake(LiveCamera* cam) {
    if (cam->shake_active == 0) {
        cam->shake_base = cam->eye;
        return;
    }
    if (!(g_debug_flags & LIVE_CAMERA_DEBUG_FREEZE)) {
        cam->shake_velocity.x -= 0.75 * cam->shake_offset.x;
        cam->shake_velocity.y -= 0.75 * cam->shake_offset.y;
        cam->shake_velocity.z -= 0.75 * cam->shake_offset.z;
        cam->shake_velocity.x *= 0.8;
        cam->shake_velocity.y *= 0.8;
        cam->shake_velocity.z *= 0.8;
        cam->shake_offset.x += cam->shake_velocity.x;
        cam->shake_offset.y += cam->shake_velocity.y;
        cam->shake_offset.z += cam->shake_velocity.z;
    }
    cam->eye.x = cam->shake_base.x + cam->shake_offset.x;
    cam->eye.y = cam->shake_base.y + cam->shake_offset.y;
    cam->eye.z = cam->shake_base.z + cam->shake_offset.z;
    if (!(g_debug_flags & LIVE_CAMERA_DEBUG_FREEZE) && cam->shake_frames > 0) {
        cam->shake_frames--;
        if (cam->shake_frames == 0) {
            live_camera_stop_shake();
        }
    }
}

/* Chooses the next shot type at random by mode (COURSE mode with course cameras: type COURSE again), the timer of
 * the shot and, in races with mode 6 of camera.c, a random machine to follow. */
/* @orig main_rel 0x0000FCB0 */
static void live_camera_choose_next(LiveCamera* cam) {
    s16 shot;
    s16 start;
    u32 skip_flags;
    s32 rnd;

    /* COURSE mode with course cameras: type COURSE again, only the timer changes. */
    if (cam->mode == LIVE_CAMERA_MODE_COURSE && (cam->flags & LIVE_CAMERA_FLAG_COURSE_CAMERAS)) {
        cam->next_type = LIVE_CAMERA_TYPE_COURSE;
        if (cam->timer > 210.0) {
            cam->timer = 0;
        } else {
            cam->timer = 210;
        }
        return;
    }
    /* AUTO: a random type of 0..3 other than the current one; with course cameras of 0..4, and COURSE again
     * first tries a new course shot (live_camera_course_init), else the type after it. */
    if (cam->mode == LIVE_CAMERA_MODE_AUTO) {
        if (!(cam->flags & LIVE_CAMERA_FLAG_COURSE_CAMERAS)) {
            rnd = (s32)live_camera_rand();
            cam->next_type = (s16)(rnd % 4);
            if (cam->next_type == cam->type) {
                cam->next_type = (s16)((cam->type + 1) % 4);
            }
        } else {
            rnd = (s32)live_camera_rand();
            cam->next_type = (s16)(rnd % 6);
            if (cam->next_type >= 5) {
                cam->next_type = LIVE_CAMERA_TYPE_COURSE;
            }
            if (cam->next_type == cam->type) {
                if (cam->next_type == LIVE_CAMERA_TYPE_COURSE) {
                    shot = cam->shot;
                    live_camera_course_init(cam);
                    if (shot == cam->next_shot) {
                        cam->next_type = (s16)((cam->type + 1) % 5);
                    }
                } else {
                    cam->next_type = (s16)((cam->type + 1) % 5);
                }
            }
        }
    /* Other modes: a random type of 0..5 (the next one when it is the current one); TABLE counts as COURSE, which
     * becomes RIVAL without course cameras and (current + 1) % 3 in CAR mode; CAMERA_MODE_3P_LIVE: SIDE becomes
     * CHASE. */
    } else {
        rnd = (s32)live_camera_rand();
        cam->next_type = (s16)(rnd % 6);
        if (cam->next_type == cam->type) {
            cam->next_type = (s16)((cam->type + 1) % 6);
        }
        if (cam->next_type == LIVE_CAMERA_TYPE_TABLE) {
            cam->next_type = LIVE_CAMERA_TYPE_COURSE;
        }
        if (cam->next_type == LIVE_CAMERA_TYPE_COURSE) {
            if (!(cam->flags & LIVE_CAMERA_FLAG_COURSE_CAMERAS)) {
                cam->next_type = LIVE_CAMERA_TYPE_RIVAL;
            }
            if (cam->mode == LIVE_CAMERA_MODE_CAR) {
                cam->next_type = (s16)((cam->type + 1) % 3);
            }
        }
        if (camera_get_mode() == CAMERA_MODE_3P_LIVE && cam->next_type == LIVE_CAMERA_TYPE_SIDE) {
            cam->next_type = (s16)((cam->next_type + 1) % 3);
        }
    }
    /* Shot timer: 0 when it was above 210, else 210. */
    if (cam->timer > 210.0) {
        cam->timer = 0;
    } else {
        cam->timer = 210;
    }
    /* CAMERA_MODE_3P_LIVE: a random machine; one with skip flags (and no CAR_FLAG_RESTORE) gives way to the next
     * one without; when every machine has them, the scene goes back to camera type 0 following that machine. */
    if (camera_get_mode() == CAMERA_MODE_3P_LIVE) {
        rnd = (s32)live_camera_rand();
        cam->target = (s16)(rnd % car_get_num());
        if (!(car_get_flags(cam->target) & CAR_FLAG_RESTORE)) {
            skip_flags = LIVE_CAMERA_CAR_FLAGS_SKIP;
            if (car_get_flags(cam->target) & skip_flags) {
                start = cam->target;
                do {
                    cam->target++;
                    if (cam->target >= car_get_num()) {
                        cam->target = 0;
                    }
                    if (cam->target < 0) {
                        cam->target = car_get_num() - 1;
                    }
                } while ((car_get_flags(cam->target) & skip_flags) && start != cam->target);
                if (start == cam->target) {
                    camera_set_selected_value(1);
                    camera_set_target(cam->target);
                    camera_set_type(0, 0);
                    camera_set_target(cam->target);
                    camera_set_selected_value(0);
                    return;
                }
            }
        }
        cam->selected_target = cam->target;
    }
}

/* Adds up the frames of the scripted table (s_table_length). */
/* @orig main_rel 0x00010138 */
static void live_camera_table_calc_length(LiveCamera* cam) {
    u32 i;
    u32 num;
    const LiveCameraTableEntry* entry;

    (void)cam;
    s_table_length = 0;
    num = (u32)s_table_num;
    entry = s_table;
    for (i = 0; i < num; i++, entry++) {
        s_table_length += live_camera_table_frames(entry);
    }
}

/* The number of frames of the whole scripted table (s_table_length: live_camera_table_calc_length adds them up;
 * live_camera_init sets -1 first). Callers: hud_draw_course_view, game_course_view_init, game_course_view_update. */
/* @orig main_rel 0x000101C0 */
s32 live_camera_get_table_length(void) { return s_table_length; }

/* Mode TABLE: when the shot is over, the next entry of the scripted table. */
/* @orig main_rel 0x000101D0 */
static void live_camera_table_next(LiveCamera* cam) {
    u32 num = (u32)s_table_num;
    const LiveCameraTableEntry* entries = s_table;

    if (cam->timer == 0) {
        cam->table_index++;
        if (cam->table_index < num) {
            cam->timer = (u16)live_camera_table_frames(&entries[cam->table_index]);
            cam->next_type = LIVE_CAMERA_TYPE_TABLE;
            cam->next_shot = (s16)cam->table_index;
            cam->target = 0;
            cam->cut = 1;
        }
    } else {
        cam->cut = 0;
    }
}

/* Type LIVE_CAMERA_TYPE_TABLE's init: starts entry cam->shot of the scripted table (its start key, timer = its
 * frames) and the ease movement from 0 to 1 over those frames. */
/* @orig main_rel 0x00010268 */
static void live_camera_table_init(LiveCamera* cam) {
    const LiveCameraTableEntry* entry = &s_table[cam->shot];
    LiveCameraKey start = entry->start;
    u32 frames = live_camera_table_frames(entry);

    s_ease.t = 0.0f;
    s_ease.end = 1.0f;
    s_ease.speed = 0.0f;
    s_ease.accel = 1.0f / (f32)((frames * frames) >> 2);
    s_ease.total = (f32)frames;
    s_ease.remaining = (f32)frames;
    cam->timer = (u16)live_camera_table_frames(entry);
    cam->eye = start.eye;
    cam->at = start.at;
    cam->roll = start.roll;
    cam->fovy = start.fovy;
}

/* Type LIVE_CAMERA_TYPE_TABLE's update for entry cam->shot: in mode SELECT stick right / left of controller 1
 * chooses the entry (wrapping, not while paused); while the timer runs the eye, the point looked at, the field of
 * view and the roll go from the entry's start key to its end key: LINEAR by the part of the entry's frames gone,
 * EASE by the ease movement, EXP a part `rate` of the way from the current values on each update. */
/* @orig main_rel 0x000103B0 */
static void live_camera_table_update(LiveCamera* cam) {
    const LiveCameraTableEntry* entry = &s_table[cam->shot];
    s32 num = s_table_num;
    LiveCameraKey start;
    LiveCameraKey end;
    s16 last;
    f32 t;

    if (cam->mode == LIVE_CAMERA_MODE_SELECT) {
        last = (s16)num;
        if (game_is_paused() == 0) {
            if (g_pad_buttons[0].stick_pressed & PAD_STICK_RIGHT) {
                cam->next_shot++;
            }
            if (g_pad_buttons[0].stick_pressed & PAD_STICK_LEFT) {
                cam->next_shot--;
            }
            if (cam->next_shot > last - 1) {
                cam->next_shot = 0;
            }
            if (cam->next_shot < 0) {
                cam->next_shot = last - 1;
            }
        }
    }
    if (cam->timer == 0) {
        return;
    }
    start = entry->start;
    end = entry->end;
    /* The entry's interpolation (entry->interp). */
    switch (entry->interp) {
        case LIVE_CAMERA_INTERP_LINEAR:
            t = 1.0 - (f32)cam->timer / (f32)(s32)live_camera_table_frames(entry);
            mathutil_vec_lerp(t, &start.eye, &end.eye, &cam->eye);
            mathutil_vec_lerp(t, &start.at, &end.at, &cam->at);
            cam->fovy = start.fovy + t * (end.fovy - start.fovy);
            cam->roll = (s16)(start.roll + (s16)(t * (f32)(end.roll - start.roll)));
            break;
        case LIVE_CAMERA_INTERP_EASE:
            s_ease.remaining -= 1.0f;
            if (s_ease.remaining < s_ease.total * 0.5f) {
                s_ease.speed -= s_ease.accel;
            } else {
                s_ease.speed += s_ease.accel;
            }
            t = s_ease.t + s_ease.speed;
            s_ease.t = t;
            mathutil_vec_lerp(t, &start.eye, &end.eye, &cam->eye);
            mathutil_vec_lerp(t, &start.at, &end.at, &cam->at);
            cam->fovy = start.fovy + t * (end.fovy - start.fovy);
            cam->roll = (s16)(start.roll + (s16)(t * (f32)(end.roll - start.roll)));
            break;
        case LIVE_CAMERA_INTERP_EXP:
            mathutil_vec_lerp(entry->rate, &cam->eye, &end.eye, &cam->eye);
            mathutil_vec_lerp(entry->rate, &cam->at, &end.at, &cam->at);
            cam->fovy = cam->fovy + entry->rate * (end.fovy - cam->fovy);
            cam->roll = (s16)(cam->roll + (s32)(entry->rate * (f32)(end.roll - cam->roll)));
            break;
        default:
            break;
    }
}

/* The course camera for the zone the followed machine is in: when the nearest zone changed, one of its
 * cameras at random (s_course_shot, a cut). */
static inline void live_camera_course_pick_shot(LiveCamera* cam) {
    s32 candidates[LIVE_CAMERA_SHOT_CANDIDATE_MAX];
    u32 shot_num = (u32)s_shot_num;
    const LiveCameraShot* shot = s_shots;
    u32 ball_num;
    const Vec* ball;
    Vec unused;
    Vec pos;
    f32 best;
    f32 dist;
    u32 nearest;
    u32 count;
    u32 i;
    BOOL changed;
    u8 none;

    car_get_pos(cam->target, &unused);
    ball_num = (u32)s_ball_num;
    ball = s_balls;
    car_get_pos(cam->target, &pos);
    best = live_camera_dist2(&ball[0], &pos);
    nearest = 0;
    for (i = 1; i < ball_num; i++) {
        dist = live_camera_dist2(&ball[i], &pos);
        if (!(best < dist)) {
            best = dist;
            nearest = i;
        }
    }
    changed = FALSE;
    if (s_nearest_ball != (s32)nearest) {
        s_nearest_ball = (s32)nearest;
        changed = TRUE;
    }
    if (changed) {
        count = 0;
        none = 1;
        for (i = 0; i < shot_num; i++, shot++) {
            if (nearest == shot->ball) {
                /* port: the original has no limit (a zone has few cameras) */
                if (count < LIVE_CAMERA_SHOT_CANDIDATE_MAX) {
                    candidates[count++] = (s32)i;
                }
                none = 0;
            }
        }
        if (none) {
            s_course_shot = 0;
        } else {
            s_course_shot = candidates[live_camera_rand() % count];
        }
        cam->cut = 1;
    }
}

/* Type LIVE_CAMERA_TYPE_COURSE's init with shot cam->shot: eye from the shot, looking at the shot's `at` for
 * LIVE_CAMERA_SHOT_SHAKE, else at the followed machine. In modes AUTO, COURSE, CAR and OLD_RANDOM it also picks the
 * next shot (LIVE_CAMERA_FLAG_HOLD_SHOT). Hold time: 180 frames (TELE, DRIFT, FIXED), 200 (DOLLY, which also
 * starts the ease over 200 frames), else 120. */
/* @orig main_rel 0x000107B8 */
static void live_camera_course_init(LiveCamera* cam) {
    const LiveCameraShot* shot;
    Vec pos;

    s_course_camera_used = 1;
    (void)s_course_camera_used; /* port: never read by the game */
    shot = &s_shots[cam->shot];
    if (cam->mode == LIVE_CAMERA_MODE_OLD_RANDOM || cam->mode <= LIVE_CAMERA_MODE_COURSE ||
        cam->mode == LIVE_CAMERA_MODE_CAR) {
        live_camera_course_pick_shot(cam);
        cam->next_shot = (s16)s_course_shot;
        cam->flags |= LIVE_CAMERA_FLAG_HOLD_SHOT;
    }
    car_get_pos(cam->target, &pos);
    car_get_up(cam->target, &cam->up);
    cam->eye = shot->eye;
    if (shot->kind == LIVE_CAMERA_SHOT_SHAKE) {
        cam->at = shot->at;
    } else {
        cam->at = pos;
    }
    s_shot_kind = shot->kind;
    cam->roll = shot->roll;
    cam->fovy = shot->fovy;
    s_shot_dist = live_camera_dist2(&cam->eye, &pos);
    s_shot_min_dist = s_shot_dist;
    switch (shot->kind) {
        case LIVE_CAMERA_SHOT_TELE:
        case LIVE_CAMERA_SHOT_DRIFT:
        case LIVE_CAMERA_SHOT_FIXED:
            cam->hold_timer = 180;
            break;
        case LIVE_CAMERA_SHOT_DOLLY:
            cam->hold_timer = 200;
            s_ease.t = 0.0f;
            s_ease.end = 1.0f;
            s_ease.speed = 0.0f;
            s_ease.accel = 0.0001f;
            s_ease.total = 200.0f;
            s_ease.remaining = 200.0f;
            break;
        default:
            cam->hold_timer = 120;
            break;
    }
}

/* Type LIVE_CAMERA_TYPE_COURSE's update for shot cam->shot (s_shot_kind keeps its kind): the shot choice of the
 * mode, then the eye, the point looked at and the field of view by the shot's kind (LIVE_CAMERA_SHOT_*). */
/* @orig main_rel 0x00010AF0 */
static void live_camera_course_update(LiveCamera* cam) {
    const LiveCameraShot* shot = &s_shots[cam->shot];
    s32 num = s_shot_num;
    Vec pos;
    Vec car_pos;
    Vec dir;
    f32 min_dist;
    f32 dist;
    f64 len;
    s32 rx;
    s32 ry;
    s32 rz;
    s32 i;
    s16 last;
    f32 step;

    s_shot_kind = shot->kind;
    /* SELECT: stick right / left of controller 1 chooses the shot (wrapping, not while paused); COURSE, CAR,
     * OLD_RANDOM: the hold time counts down (0 ends the hold) and the picked shot is taken once it is not held. */
    switch (cam->mode) {
        case LIVE_CAMERA_MODE_SELECT:
            last = (s16)num;
            if (game_is_paused() == 0) {
                if (g_pad_buttons[0].stick_pressed & PAD_STICK_RIGHT) {
                    cam->next_shot++;
                }
                if (g_pad_buttons[0].stick_pressed & PAD_STICK_LEFT) {
                    cam->next_shot--;
                }
                if (cam->next_shot > last - 1) {
                    cam->next_shot = 0;
                }
                if (cam->next_shot < 0) {
                    cam->next_shot = last - 1;
                }
            }
            break;
        case LIVE_CAMERA_MODE_COURSE:
        case LIVE_CAMERA_MODE_CAR:
        case LIVE_CAMERA_MODE_OLD_RANDOM:
            if (cam->hold_timer != 0) {
                cam->hold_timer -= s_frame_step;
                if (cam->hold_timer == 0) {
                    cam->flags &= ~LIVE_CAMERA_FLAG_HOLD_SHOT;
                }
            }
            live_camera_course_pick_shot(cam);
            if ((u16)s_course_shot != cam->shot && !(cam->flags & LIVE_CAMERA_FLAG_HOLD_SHOT)) {
                cam->next_shot = (s16)(u16)s_course_shot;
            }
            break;
        default:
            break;
    }
    /* ZOOM: looks at the machine; the field of view moves towards 65 when the squared distance grew since the
     * last update, towards 10 when it shrank. */
    car_get_pos(cam->target, &pos);
    switch (shot->kind) {
        case LIVE_CAMERA_SHOT_ZOOM:
            live_camera_stop_shake();
            cam->at = pos;
            dist = live_camera_dist2(&cam->eye, &pos);
            if (dist > s_shot_dist) {
                cam->fovy += 0.02 * (65.0 - cam->fovy) * abs(s_frame_step);
            } else if (dist != s_shot_dist) {
                cam->fovy += 0.05 * (10.0 - cam->fovy) * abs(s_frame_step);
            }
            s_shot_dist = dist;
            break;
    /* SHAKE: a machine within 7 of the eye starts a random shake. */
        case LIVE_CAMERA_SHOT_SHAKE:
            for (i = 0; i < car_get_num(); i++) {
                car_get_pos(i, &car_pos);
                dist = mathutil_sqrt(live_camera_dist2(&cam->eye, &car_pos));
                if (dist < 7.0f) {
                    rx = (s32)live_camera_rand();
                    ry = (s32)live_camera_rand();
                    rz = (s32)live_camera_rand();
                    len = 0.875 + -0.125f * dist;
                    dir.x = (f32)rx / 32767.0f;
                    dir.y = (f32)ry / 32767.0f;
                    dir.z = (f32)rz / 32767.0f;
                    len = len < 0.0 ? 0.0 : (len > 0.5 ? 0.5 : len);
                    mathutil_vec_set_len(&dir, &dir, (f32)len);
                    live_camera_set_shake((s32)(30.0f * (1.0f + (f32)(s32)live_camera_rand() / 32767.0f)), &dir);
                }
            }
            break;
    /* DOLLY moves the eye from the shot's eye to its `at` by the ease movement; TELE, DRIFT and FIXED move it
     * 0.01 of the way to `at` per frame step. All look at the machine. */
        case LIVE_CAMERA_SHOT_TELE:
        case LIVE_CAMERA_SHOT_DRIFT:
        case LIVE_CAMERA_SHOT_DOLLY:
        case LIVE_CAMERA_SHOT_FIXED:
            live_camera_stop_shake();
            if (shot->kind == LIVE_CAMERA_SHOT_DOLLY) {
                s_ease.remaining -= 1.0f;
                if (s_ease.remaining < s_ease.total * 0.5f) {
                    s_ease.speed -= s_ease.accel;
                } else {
                    s_ease.speed += s_ease.accel;
                }
                s_ease.t = s_ease.t + s_ease.speed;
                mathutil_vec_lerp(s_ease.t, &shot->eye, &shot->at, &cam->eye);
            } else {
                step = (f32)s_frame_step;
                cam->eye.x += step * (0.01f * (shot->at.x - cam->eye.x));
                cam->eye.y += step * (0.01f * (shot->at.y - cam->eye.y));
                cam->eye.z += step * (0.01f * (shot->at.z - cam->eye.z));
            }
            cam->at = pos;
    /* Field of view: FIXED keeps it, TELE goes towards 4 (not below), DRIFT and DOLLY towards 65 while the
     * squared distance is above the smallest so far, else towards 10. */
            dist = live_camera_dist2(&cam->eye, &pos);
            min_dist = MIN(s_shot_min_dist, dist);
            s_shot_min_dist = min_dist;
            if (shot->kind == LIVE_CAMERA_SHOT_FIXED) {
                break;
            }
            if (shot->kind == LIVE_CAMERA_SHOT_TELE) {
                cam->fovy += 0.05 * (4.0 - cam->fovy) * abs(s_frame_step);
                if (cam->fovy <= 4.0) {
                    cam->fovy = 4.0f;
                }
            } else if (dist > min_dist) {
                cam->fovy += 0.05 * (65.0 - cam->fovy) * abs(s_frame_step);
            } else {
                cam->fovy += 0.05 * (10.0 - cam->fovy) * abs(s_frame_step);
            }
            break;
        default:
            break;
    }
}

/* The modes that choose the shots themselves pick one at random when the type starts. */
static inline BOOL live_camera_mode_picks_shot(const LiveCamera* cam) {
    return cam->mode == LIVE_CAMERA_MODE_OLD_RANDOM || cam->mode <= LIVE_CAMERA_MODE_COURSE ||
           cam->mode == LIVE_CAMERA_MODE_CAR;
}

/* Mode SELECT: stick left / right chooses the shot of the type (0 .. last). */
static inline void live_camera_select_shot(LiveCamera* cam, s16 last) {
    if (cam->mode == LIVE_CAMERA_MODE_SELECT && game_is_paused() == 0) {
        if (g_pad_buttons[0].stick_pressed & PAD_STICK_RIGHT) {
            cam->next_shot++;
        }
        if (g_pad_buttons[0].stick_pressed & PAD_STICK_LEFT) {
            cam->next_shot--;
        }
        if (cam->next_shot > last) {
            cam->next_shot = 0;
        }
        if (cam->next_shot < 0) {
            cam->next_shot = last;
        }
    }
}

/* Moves cam->up `rate` x frame step of the way to `up`. */
static inline void live_camera_smooth_up(LiveCamera* cam, const Vec* up, f32 rate) {
    f32 step = (f32)s_frame_step;

    cam->up.x += step * (rate * (up->x - cam->up.x));
    cam->up.y += step * (rate * (up->y - cam->up.y));
    cam->up.z += step * (rate * (up->z - cam->up.z));
}

/* Type LIVE_CAMERA_TYPE_CHASE's init: in modes AUTO, COURSE, CAR and OLD_RANDOM a random shot of
 * s_chase_presets; the eye is the preset's point in the machine's space, it looks at the machine, field of view 55. */
/* @orig main_rel 0x0001138C */
static void live_camera_chase_init(LiveCamera* cam) {
    Vec pos;
    Vec up;

    if (live_camera_mode_picks_shot(cam)) {
        cam->shot = cam->next_shot = (s16)(live_camera_rand() % LIVE_CAMERA_CHASE_SHOT_NUM);
    }
    car_get_orientation(cam->target, cam->target_mtx);
    car_get_pos(cam->target, &pos);
    mathutil_mtxA_sq_from_mtx(cam->target_mtx);
    live_camera_mtxA_set_translation(&pos);
    mathutil_mtxA_tf_point(&s_chase_presets[cam->shot].eye, &cam->eye);
    cam->at = pos;
    car_get_up(cam->target, &up);
    live_camera_smooth_up(cam, &up, 0.05f);
    cam->roll = s_chase_presets[cam->shot].roll;
    cam->fovy = 55.0f;
}

/* The update of the chase shots (LIVE_CAMERA_TYPE_CHASE): in mode SELECT stick left / right of controller 1
 * chooses the shot unless paused (live_camera_select_shot); the eye is the shot's preset point (s_chase_presets)
 * in the followed machine's space (its orientation at its position), the point looked at is the machine's
 * position; cam->up moves 0.05 x the frame step of the way to the machine's Car.ground_up (car_get_up); then
 * live_camera_collide. live_camera_update runs it through s_live_camera_type_update. */
/* @orig main_rel 0x00011544 */
static void live_camera_chase_update(LiveCamera* cam) {
    Vec pos;
    Mtx mtx;
    Vec up;

    live_camera_select_shot(cam, LIVE_CAMERA_CHASE_SHOT_NUM - 1);
    car_get_pos(cam->target, &pos);
    car_get_orientation(cam->target, mtx);
    car_get_up(cam->target, &up);
    mathutil_mtxA_sq_from_mtx(mtx);
    live_camera_mtxA_set_translation(&pos);
    mathutil_mtxA_tf_point(&s_chase_presets[cam->shot].eye, &cam->eye);
    cam->at = pos;
    live_camera_smooth_up(cam, &up, 0.05f);
    live_camera_collide(cam, NULL);
}

/* Type LIVE_CAMERA_TYPE_ONBOARD's init: in modes AUTO, COURSE, CAR and OLD_RANDOM a random shot of
 * s_onboard_presets; field of view 55; for presets with raw_mtx the eye is placed through the machine's transform
 * (live_camera_onboard_update places the others). */
/* @orig main_rel 0x00011748 */
static void live_camera_onboard_init(LiveCamera* cam) {
    Vec pos;

    if (live_camera_mode_picks_shot(cam)) {
        cam->shot = cam->next_shot = (s16)(live_camera_rand() % LIVE_CAMERA_ONBOARD_SHOT_NUM);
    }
    cam->unk_068 = 2;
    cam->eye_offset = (Vec){0.0f, 0.0f, 0.0f};
    cam->unk_06E = 0;
    s_unk_17F0 = 0.0f;
    s_unk_17F4 = 0.0f;
    (void)s_unk_17F0; /* port: never read by the game; silences -Wunused-but-set-global */
    (void)s_unk_17F4; /* port: never read by the game */
    car_get_up(cam->target, &cam->up);
    car_get_orientation(cam->target, cam->target_mtx);
    cam->fovy = 55.0f;
    car_get_pos(cam->target, &pos);
    if (s_onboard_presets[cam->shot].raw_mtx != 0) {
        car_get_transform(cam->target, cam->target_mtx);
        mathutil_mtxA_from_mtx(cam->target_mtx);
        mathutil_mtxA_tf_point(&s_onboard_presets[cam->shot].eye, &cam->eye);
    }
}

/* The update of the onboard shots (LIVE_CAMERA_TYPE_ONBOARD): the eye and the point looked at are the shot's preset
 * points (s_onboard_presets) carried by a matrix of the followed machine; then cam->up (that matrix's y axis), the
 * roll and live_camera_collide. live_camera_update runs it through s_live_camera_type_update. */
/* @orig main_rel 0x0001189C */
static void live_camera_onboard_update(LiveCamera* cam) {
    Vec pos;
    Mtx mtx;

    live_camera_select_shot(cam, LIVE_CAMERA_ONBOARD_SHOT_NUM - 1);
    car_get_pos(cam->target, &pos);
    /* The matrix in matrix A: the machine's transform as it is when the preset's raw_mtx is set; else target_mtx
     * interpolated 0.2 toward the machine's orientation (mathutil_mtx_lerp_rot), at the machine's position. */
    if (s_onboard_presets[cam->shot].raw_mtx != 0) {
        car_get_transform(cam->target, mtx);
        mathutil_mtxA_from_mtx(mtx);
        mathutil_mtxA_to_mtx(cam->target_mtx);
    } else {
        car_get_orientation(cam->target, mtx);
        mathutil_mtx_lerp_rot(0.2f, cam->target_mtx, mtx, cam->target_mtx);
        mathutil_mtxA_sq_from_mtx(cam->target_mtx);
        live_camera_mtxA_set_translation(&pos);
    }
    /* The preset's eye and point looked at, from the machine's space into the world. */
    mathutil_mtxA_tf_point(&s_onboard_presets[cam->shot].eye, &cam->eye);
    mathutil_mtxA_tf_point(&s_onboard_presets[cam->shot].at, &cam->at);
    mathutil_mtxA_tf_vec_xyz(&cam->up, 0.0f, 1.0f, 0.0f);
    cam->roll = (s16)(s_onboard_presets[cam->shot].roll - mathutil_atan2(cam->up.x, cam->up.y));
    live_camera_collide(cam, NULL);
}

/* Type LIVE_CAMERA_TYPE_SIDE's init: in modes AUTO, COURSE, CAR and OLD_RANDOM a random shot of s_side_presets;
 * target_mtx = the machine's orientation, cam->up = its Car.ground_up (car_get_up); eye_offset starts at the shot's
 * start point and the eye is that point in the machine's space (target_mtx at the machine's position); it looks at
 * the machine's position; the roll is -atan2(x, y) of cam->up turned into the machine's space; field of view 55. */
/* @orig main_rel 0x00011ABC */
static void live_camera_side_init(LiveCamera* cam) {
    Vec pos;
    Vec up;

    if (live_camera_mode_picks_shot(cam)) {
        cam->shot = cam->next_shot = (s16)(live_camera_rand() % LIVE_CAMERA_SIDE_SHOT_NUM);
    }
    car_get_pos(cam->target, &pos);
    car_get_orientation(cam->target, cam->target_mtx);
    car_get_up(cam->target, &cam->up);
    cam->eye_offset = s_side_presets[cam->shot].start;
    live_camera_mtxA_set_translation(&pos);
    mathutil_mtxA_sq_from_mtx(cam->target_mtx);
    mathutil_mtxA_tf_point(&cam->eye_offset, &cam->eye);
    mathutil_mtxA_rigid_inv_tf_vec(&cam->up, &up);
    cam->at = pos;
    cam->roll = (s16)-mathutil_atan2(up.x, up.y);
    cam->fovy = 55.0f;
}

/* The update of the side shots (LIVE_CAMERA_TYPE_SIDE): eye_offset, the eye in the followed machine's space, moves
 * toward the shot's preset end point (s_side_presets); the point looked at is the machine's position; cam->up moves
 * toward the machine's Car.ground_up (car_get_up); then live_camera_collide. live_camera_update runs it through
 * s_live_camera_type_update. */
/* @orig main_rel 0x00011C08 */
static void live_camera_side_update(LiveCamera* cam) {
    const LiveCameraSidePreset* preset;
    Mtx mtx;
    Vec pos;
    Vec up;
    f32 step;

    live_camera_select_shot(cam, LIVE_CAMERA_SIDE_SHOT_NUM - 1);
    car_get_orientation(cam->target, mtx);
    preset = &s_side_presets[cam->shot];
    /* eye_offset moves s_frame_step x the preset's rate of the way to the preset's end point. */
    step = (f32)s_frame_step;
    cam->eye_offset.x += step * (preset->rate * (preset->end.x - cam->eye_offset.x));
    cam->eye_offset.y += step * (preset->rate * (preset->end.y - cam->eye_offset.y));
    cam->eye_offset.z += step * (preset->rate * (preset->end.z - cam->eye_offset.z));
    /* The eye: eye_offset from the machine's space (orientation, position) into the world. cam->up moves 0.05 x
     * s_frame_step of the way to the machine's Car.ground_up (car_get_up, live_camera_smooth_up). */
    car_get_pos(cam->target, &pos);
    mathutil_mtxA_sq_from_mtx(mtx);
    live_camera_mtxA_set_translation(&pos);
    mathutil_mtxA_tf_point(&cam->eye_offset, &cam->eye);
    cam->at = pos;
    car_get_up(cam->target, &up);
    live_camera_smooth_up(cam, &up, 0.05f);
    live_camera_collide(cam, NULL);
}

/* The rival camera films the followed machine from the nearest other one (s_rival); too far: chase. */
/* @orig main_rel 0x00011E98 */
static void live_camera_rival_init(LiveCamera* cam) {
    Mtx mtx;
    Vec pos;
    Vec rival_pos;
    Vec offset;
    f32 best;
    f32 dist;
    u32 i;

    if (car_get_num() == 1) {
        live_camera_choose_next(cam);
    }
    if (live_camera_mode_picks_shot(cam)) {
        cam->shot = cam->next_shot = (s16)((s32)live_camera_rand() % 2);
    }
    car_get_pos(cam->target, &pos);
    if (cam->target == s_rival) {
        s_rival = (s_rival + 1) % car_get_num();
    }
    car_get_pos(s_rival, &rival_pos);
    best = live_camera_dist2(&rival_pos, &pos);
    for (i = 0; i < (u32)car_get_num(); i++) {
        if (i != (u32)cam->target) {
            car_get_pos((s32)i, &rival_pos);
            dist = live_camera_dist2(&rival_pos, &pos);
            if (!(best < dist)) {
                best = dist;
                s_rival = (s32)i;
            }
        }
    }
    if (best > 5000.0f) {
        cam->next_type = LIVE_CAMERA_TYPE_CHASE;
        cam->cut = 1;
        s_live_camera_type_init[cam->next_type](cam);
        return;
    }
    car_get_orientation(s_rival, mtx);
    mathutil_mtx_copy(mtx, cam->target_mtx);
    car_get_pos(s_rival, &rival_pos);
    mathutil_mtxA_sq_from_mtx(mtx);
    live_camera_mtxA_set_translation(&rival_pos);
    offset = (Vec){0.0f, 1.5f, 0.0f};
    mathutil_mtxA_tf_point(&offset, &cam->eye);
    cam->at = pos;
}

/* The update of the rival shots (LIVE_CAMERA_TYPE_RIVAL): the point looked at is the followed machine's position, the
 * eye is placed from the rival machine (s_rival) by the shot, and the type can change when the two machines get far
 * apart (below). live_camera_update runs it through s_live_camera_type_update. */
/* @orig main_rel 0x0001212C */
static void live_camera_rival_update(LiveCamera* cam) {
    Mtx mtx;
    Vec pos;
    Vec rival_pos;
    Vec offset;
    Vec up;
    S16Vec angle;
    f32 dist2;
    f32 t;
    f64 near;

    /* The two positions and their squared distance; target_mtx interpolated 0.2 toward the rival's orientation
     * (mathutil_mtx_lerp_rot). */
    car_get_pos(cam->target, &pos);
    car_get_pos(s_rival, &rival_pos);
    car_get_orientation(s_rival, mtx);
    dist2 = live_camera_dist2(&pos, &rival_pos);
    mathutil_mtx_lerp_rot(0.2f, cam->target_mtx, mtx, cam->target_mtx);
    /* Far apart: next_type becomes the chase camera in mode SELECT above a squared distance of 5000, the side camera in
     * modes AUTO, COURSE, CAR and OLD_RANDOM above 20000, with cut set. */
    switch (cam->mode) {
        case LIVE_CAMERA_MODE_SELECT:
            live_camera_select_shot(cam, 1);
            if (dist2 > 5000.0f) {
                cam->next_type = LIVE_CAMERA_TYPE_CHASE;
                cam->cut = 1;
            }
            break;
        case LIVE_CAMERA_MODE_AUTO:
        case LIVE_CAMERA_MODE_COURSE:
        case LIVE_CAMERA_MODE_CAR:
        case LIVE_CAMERA_MODE_OLD_RANDOM:
            if (dist2 > 20000.0f) {
                cam->next_type = LIVE_CAMERA_TYPE_SIDE;
                cam->cut = 1;
            }
            break;
        default:
            break;
    }
    /* The eye by shot, placed from the rival machine (shot 2 and others: at its position); field of view 45 for shot 0,
     * else 55. */
    switch (cam->shot) {
        case 0:
            live_camera_mtxA_set_translation(&rival_pos);
            mathutil_mtxA_sq_from_mtx(mtx);
            offset = (Vec){0.0f, 2.5f, 5.0f};
            mathutil_mtxA_tf_point(&offset, &cam->eye);
            cam->fovy = 45.0f;
            break;
        case 1:
        case 3:
        case 4:
            live_camera_mtxA_set_translation(&rival_pos);
            mathutil_mtxA_sq_from_mtx(mtx);
            mathutil_ray_to_euler(&rival_pos, &pos, &angle);
            mathutil_mtxA_rotate_y(angle.y);
            mathutil_mtxA_rotate_x(angle.x);
            near = dist2 / 1000.0;
            t = (f32)(near < 0.0 ? 0.0 : (near > 1.0 ? 1.0 : near));
            offset = (Vec){0.0f, (f32)(2.5 + t), -3.0f};
            if (cam->shot == 3) {
                offset = (Vec){0.0f, (f32)(t * 0.5 - 0.3), (f32)(2.0 + t)};
            }
            if (cam->shot == 4) {
                offset = (Vec){0.0f, -0.3f, 1.0f};
            }
            mathutil_mtxA_tf_point(&offset, &cam->eye);
            cam->fovy = 55.0f;
            break;
        case 2:
        default:
            mathutil_mtxA_from_translate(&rival_pos);
            cam->eye = rival_pos;
            cam->fovy = 55.0f;
            break;
    }
    /* cam->up moves 0.01 x s_frame_step of the way to the rival's Car.ground_up (car_get_up), the roll is
     * set from it; live_camera_collide from the rival's position. */
    cam->at = pos;
    car_get_up(s_rival, &up);
    live_camera_smooth_up(cam, &up, 0.01f);
    cam->roll = (s16)-mathutil_atan2(cam->up.x, cam->up.y);
    live_camera_collide(cam, &rival_pos);
}

/* Queues the camera tables of `course` for loading (load_request_file), as live_camera_load_tables will
 * want them. */
/* @orig main_rel 0x00012620 */
void live_camera_request_tables(s32 course) {
    char path[0x80];

    avfile_change_dir("cam");
    if (g_game_mode == MD_TITLE) {
        sprintf(path, "livecam_stage_demo_%d.bin", course);
        if (load_request_file(path, 1) == -1) {
            sprintf(path, "livecam_stage_demo_1.bin");
            load_request_file(path, 1);
        }
    } else if (g_game_mode == MD_WINNING) {
        if (g_car_race_info.winning_flags & 2) {
            switch (g_car_race_info.vs_players) {
                case 4:
                    sprintf(path, "livecam_stage_50_4p.bin");
                    break;
                case 3:
                    sprintf(path, "livecam_stage_50_3p.bin");
                    break;
                case 2:
                    sprintf(path, "livecam_stage_50_2p.bin");
                    break;
                default:
                    sprintf(path, "livecam_stage_50_2p.bin");
                    break;
            }
        } else {
            sprintf(path, "livecam_stage_demo_50_end.bin");
        }
        load_request_file(path, 1);
    } else {
        sprintf(path, "livecam_stage_%d.bin", course);
        if (load_request_file(path, 1) == -1) {
            sprintf(path, "livecam_stage_1.bin");
            load_request_file(path, 1);
        }
    }
    if (course == 0x32) {
        avfile_change_dir("..");
        return;
    }
    sprintf(path, "livecam_%d.bin", course);
    if (load_request_file(path, 1) == -1) {
        sprintf(path, "livecam_1.bin");
        load_request_file(path, 1);
    }
    sprintf(path, "livecam_ball_%d.bin", course);
    if (load_request_file(path, 1) == -1) {
        sprintf(path, "livecam_ball_1.bin");
        load_request_file(path, 1);
    }
    avfile_change_dir("..");
}

/* LIVE_CAMERA_SHOT_* of the current course camera shot (s_shot_kind). Caller: bg_setup_view. */
/* @orig main_rel 0x00012850 */
u8 live_camera_get_shot_kind(void) { return s_shot_kind; }
