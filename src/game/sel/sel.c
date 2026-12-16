/* sel.c - the sel module (fze.sel.rel, source file "sel.c", the file name of its allocations and panics): the menus
 * before a race. sel_prolog allocates the scene work records, models and event lists, loads the bitmaps of the mode
 * and installs three hooks in main.rel's module driver (sel_frame, sel_run_tasks, sel_scene_start which starts the
 * scene of the current submode); sel_epilog frees them again. One scene runs at a time: the mode menu, the course
 * menu, the machine map, the race settings / machine set-up, the memory card screens, the record screen and the
 * "start your engine" screen. Every scene has an init, update and exit function and a display task ("Sel...Disp")
 * in the second event list; the update functions read the controllers and go to the next scene with a fade
 * (s_next_submode).
 * Main structures: most of the menu state is kept in main.rel's g_race_setup (RaceSetup, main/archive.h: the race
 * kind RACE_SETUP_MODE_*, the RACE_SETUP_FLAG_* bits, the players' machines); each scene has a SelSceneWork record
 * (sel.h: its step, the cursors of its steps and the players' SelWait states); the machine map is g_sel_car_map
 * (SelCarMap). How main.rel loads the menu modules: docs/ARCHITECTURE.md, "Menu modules". */
/* Subsystem document: docs/game/menus.md */
/* clang-format off */
#include "game.h"
#include "sel/sel.h"
#include "cri/cri_adxt.h"
#include "dolphin/si.h"
#include "dol/avload.h"
#include "dol/avsystem.h"
#include "dol/gxutil.h"
#include "dol/main.h"
#include "dol/mathutil.h"
#include "dol/mathutil_ext.h"
#include "dol/osalloc.h"
#include "dol/screen2d.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/_prolog.h"
#include "main/alloc.h"
#include "main/archive.h"
#include "main/background.h"
#include "main/bitmap.h"
#include "main/burner.h"
#include "main/custom_memcard.h"
#include "main/driver.h"
#include "main/font.h"
#include "main/game_c.h"
#include "main/light.h"
#include "main/load.h"
#include "main/mdlload.h"
#include "main/memcard.h"
#include "main/relocation.h"
#include "main/rep_memcard.h"
#include "main/ranking.h"
#include "main/reset.h"
#include "main/sel_static_disp.h"
#include "main/som.h"
#include "main/sound.h"
#include "main/spline.h"
#include "main/ax_data.h"
#include "main/bg_aur.h"
#include "sel/name_entry.h"
#include "sel/record.h"
#include "main/bg_cas.h"
#include "main/bg_lig.h"
#include "main/screen_effect.h"
#include "main/camera.h"
#include "main/ghost.h"
#include "main/bg_win.h"
/* clang-format on */

/* ---------------------------------------------------------------------------------------------- */
/* Local constants                                                                                */
/* ---------------------------------------------------------------------------------------------- */

/* The machine archive kept in ARAM while the module runs. */
#define SEL_VEHICLE_ARC "vehicle/vehicle_sel.arc.lz"

/* Priority of the display tasks (event level). */
#define SEL_DISP_LEVEL 8

/* The music of the menus (sound_bgm_change). */
#define SEL_BGM 0x2D

/* sel_read_decide modes. */
#define SEL_DECIDE_PLAIN 0
#define SEL_DECIDE_TIMEOUT 1 /* the set-up timer running out (sel_timer_is_off) counts as A */
#define SEL_DECIDE_STAMP 2   /* sel_stamp_ready after every event */

/* port: s_load_buffer holds -1 (0xFFFFFFFF) while no buffer is allocated (sel_load_buffer_free tests it). */
#define SEL_LOAD_BUFFER_NONE ((void*)(uintptr_t)-1)

/* Images of the sub-menus of the mode menu (category BITMAP_CTGR_SELGF). */
#define SEL_BMP_CURSOR BITMAP_ID(BITMAP_CTGR_SELGF, 0x27)       /* the pulsing bar behind the chosen row */
#define SEL_BMP_CLASS_TEXT BITMAP_ID(BITMAP_CTGR_SELGF, 0x13)   /* the class names, rows of 24 pixels */
#define SEL_BMP_CLASS_FRAME BITMAP_ID(BITMAP_CTGR_SELGF, 0x14)  /* their frames, rows of 40 pixels */
#define SEL_BMP_PLAYERS_TEXT BITMAP_ID(BITMAP_CTGR_SELGF, 0x29) /* the player counts, rows of 24 pixels */
#define SEL_BMP_PLAYERS_FRAME BITMAP_ID(BITMAP_CTGR_SELGF, 0x2A)
#define SEL_BMP_TIME_ATTACK_TEXT BITMAP_ID(BITMAP_CTGR_SELGF, 0x2D)
#define SEL_BMP_TIME_ATTACK_FRAME BITMAP_ID(BITMAP_CTGR_SELGF, 0x2E)

/* FontSprite.flags of the sub-menu images. */
#define SEL_SPRITE_FLAGS 10

/* Rows of s_mode_menu_texts (the debug texts of the mode menu, sel_mode_debug_text). */
#define SEL_TEXT_PLAYERS 15 /* "%d Players" */
#define SEL_TEXT_CARS 16    /* "%d Cars" */
#define SEL_TEXT_NUM 37
#define SEL_LANGUAGE_NUM 6 /* English, German, French, Spanish, Italian, Japanese (g_language) */

/* The custom machines of one memory card (a garage file, MEMCARD_FILE_GARAGE): s_custom_machines[0..3]
 * are those of slot A, [4..7] those of slot B. */
#define SEL_CUSTOM_PER_CARD 4

/* MemcardRequest.flags of the module's loads (bits 0x8000 and 0x2000: meaning not known). */
#define SEL_MEMCARD_LOAD_FLAGS (0x2000 | MEMCARD_FILE_FLAG_AUTO)
#define SEL_MEMCARD_LOAD_FLAGS_TASK (0x8000 | 0x2000 | MEMCARD_FILE_FLAG_AUTO)

/* s_card_load_state: the steps of the task "memcard_load_calc" (sel_memcard_load_calc); the highest set bit is
 * the current step. */
#define SEL_CARD_LOAD_START 0x80000000u    /* the game data is to be loaded */
#define SEL_CARD_LOAD_GAME 0x20000000u     /* the game data loads; then the garage file */
#define SEL_CARD_LOAD_GARAGE 0x10000000u   /* the garage file loads */
#define SEL_CARD_LOAD_DONE 0x08000000u     /* finished */
#define SEL_CARD_LOAD_STOPPED 0x04000000u  /* (never set) stops the task like SEL_CARD_LOAD_DONE */

/* More sound effects (sound_se_play). */
#define SEL_SE_MAGCARD_DATA 0xA9100100u     /* the memory card data screen opens */
#define SEL_SE_MAGCARD_DATA_LATE 0xA9122000u /* 120 frames into it */
#define SEL_SE_AX_RACE 0xA9100200u           /* RACE_SETUP_MODE_AX_RACE decided */
#define SEL_SE_AX_TIME_ATTACK 0xA9100300u    /* RACE_SETUP_MODE_AX_TIME_ATTACK decided */
#define SEL_SE_STANDBY 0xA9122100u          /* 300 frames before the end of the challenger standby */
#define SEL_SE_CAUTION 0xA9121500u          /* the caution screen opens */
#define SEL_SE_CARD_ALL 0xA9121E00u         /* 79 frames into SMD_SEL_CARD_ALL */

/* Music of the arcade link screens (sound_bgm_change). */
#define SEL_BGM_STANDBY 0x1F
#define SEL_BGM_CARD_ALL 0x03

/* The fades of the scenes that leave the module (sound_fade_start / g_sound_bgm_flags). */
#define SEL_FADE_LEAVE (SOUND_BGM_FADE_OUT_0 | SOUND_SE_FADE_OUT)
#define SEL_FADE_LEAVE_ALL (SOUND_BGM_FADE_OUT_0 | SOUND_BGM_FADE_OUT_1 | SOUND_SE_FADE_OUT)

/* Directions of the mode menu (s_mode_menu_moves). */
#define SEL_DIR_UP 0
#define SEL_DIR_DOWN 1
#define SEL_DIR_LEFT 2
#define SEL_DIR_RIGHT 3
#define SEL_DIR_UP_LEFT 4
#define SEL_DIR_DOWN_LEFT 5
#define SEL_DIR_UP_RIGHT 6
#define SEL_DIR_DOWN_RIGHT 7

/* Machine ids 0x36 + player: a player's own custom machine (from game.c's record of that player). */
#define SEL_MACHINE_PLAYER_CUSTOM 0x36

/* The highest course id of course list 0, the last entry of the other course lists. */
#define SEL_COURSE_ID_MAX 110
#define SEL_CUP_COURSE_LAST (SEL_CUP_COURSE_NUM - 1)

/* Rows of the module's text table (sel_text, .data 0x1E80: [text][language]). */
#define SEL_STR_SELECT_MODE 4
#define SEL_STR_SELECT_CUP 5
#define SEL_STR_SELECT_COURSE 6
#define SEL_STR_SELECT_COURSE_GHOST 7
#define SEL_STR_SELECT_MACHINE 8
#define SEL_STR_RACE_MODE 16
#define SEL_STR_TIME_ATTACK_MODE 17
#define SEL_STR_RACE_MODE_HELP 19        /* the description of Race Mode (arcade mode menu) */
#define SEL_STR_TIME_ATTACK_MODE_HELP 20 /* the description of Time Attack Mode */
#define SEL_STR_EMPTY 23
#define SEL_STR_TWO_CONTROLLERS 24 /* "Two or more Controllers are needed." */
#define SEL_STR_RECORD_PASSWORD_INFO 27 /* "This is a password for internet ranking." */
#define SEL_STR_NO_DATA 28                /* "There is no data." */
#define SEL_STR_DATA_INCORRECT 29         /* "This data is incorrect." */
#define SEL_STR_TIME_NOT_BEATEN 30        /* "You haven't beaten the set time." */
#define SEL_STR_MACHINE 31                /* "Machine" */
#define SEL_STR_PILOT 32                  /* "Pilot" */
#define SEL_STR_RECORD_HELP 33            /* the buttons of the record scene: "Clear", "Sort" and %s */

/* Flags of the two choices of the card lever screens (sel_card_choices_disp). */
#define SEL_CARD_CHOICE_ALT 0x80000000u          /* the other pair of captions */
#define SEL_CARD_CHOICE_RIGHT 0x40000000u        /* the right choice is lit (else the left one) */
#define SEL_CARD_CHOICE_DIM 0x20000000u          /* fading out: the lit choice does not pulse */
#define SEL_CARD_CHOICE_COINS_CREATE 0x10000000u /* the coins needed to create a card */
#define SEL_CARD_CHOICE_COINS_RENEW 0x08000000u  /* the coins needed to renew a card */

/* A record of .bss 0x5560C (one per controller); only state is read. */
typedef struct SelPadLink {
    /* 0x00 */ u8 unused_00[0x12]; /* not used by the game */
    /* 0x12 */ u8 state; /* the arcade link state; SEL_LINK_LIVE: the pilot is rendered live (never written) */
    /* 0x13 */ u8 unused_13; /* not used by the game */
} SelPadLink; /* size = 0x14 */

/* SelPadLink.state: the pilot of the controller is rendered live (else the noise picture). */
#define SEL_LINK_LIVE 4

/* A scene (submode) of the module: its name and functions (sel_scene_start starts it). */
typedef struct SelScene {
    /* 0x00 */ char name[0x20];
    /* 0x20 */ DriverFunc init;
    /* 0x24 */ DriverFunc update;
    /* 0x28 */ DriverFunc exit;
} SelScene; /* size = 0x2C (console) */

/* A camera for a pilot model (s_pilot_cams): the eye circles the model's axis. */
typedef struct SelPilotCam {
    /* 0x00 */ s16 angle; /* degrees around the axis */
    /* 0x02 */ u8 pad_02[2];
    /* 0x04 */ f32 dist; /* distance of the eye from the axis */
    /* 0x08 */ f32 eye_y;
    /* 0x0C */ f32 at_x; /* the point looked at (z 0) */
    /* 0x10 */ f32 at_y;
} SelPilotCam; /* size = 0x14 */

/* A scissor rectangle in framebuffer pixels (gxutil_set_scissor). */
typedef struct SelScissor {
    /* 0x0 */ s16 x;
    /* 0x2 */ s16 y;
    /* 0x4 */ s16 w;
    /* 0x6 */ s16 h;
} SelScissor; /* size = 0x8 */

/* ---------------------------------------------------------------------------------------------- */
/* Data (.data)                                                                                   */
/* ---------------------------------------------------------------------------------------------- */

/* .data 0x0-0x2B3: the names of the link (cabinet network) states, as in main.c's
 * g_link_state_names (a copy of the same header table); no code reads them. */
const char* const g_sel_link_state_names[45] = {
    "NON",
    "MASTER RECV",
    "MASTER SEND",
    "SLAVE SEND",
    "SLAVE RECV",
    "INIT",
    "TEST",
    "TESTEND",
    "SETUP",
    "SETUP_DONE",
    "SETUP_COUNTER",
    "SETUP_CNT_DONE",
    "UNLINK",
    "COIN",
    "ENTRY_WAIT",
    "CHALLENGER",
    "CHALLENGER_OK",
    "ENTRY",
    "ENTRY_OK",
    "SINGLECHECK",
    "SINGLECHECK_OK",
    "COURSE",
    "COURSE_OK",
    "COURSE_DATA",
    "COURSE_DATA_OK",
    "MACHINE",
    "MACHINE_OK",
    "CONFIG",
    "CONFIG_OK",
    "COUNTERADJUST",
    "LINKWAIT",
    "LINKWAITOK",
    "LINKSEL",
    "LINKDELIVERYSTART",
    "LINKDELIVERY",
    "LINKDELIVERYOK",
    "LINKSELOK",
    "COURSEVIEW",
    "COURSEVIEW_OK",
    "LINKREQ",
    "LINKSTANDBY",
    "LINKOK",
    "LINK",
    "PAUSE",
    "ERROR",
};

/* .data 0x2B4: one flag per course id (0..SEL_COURSE_ID_MAX): the course exists. Course list 0 of the
 * course menu steps through every course id and, with RACE_SETUP_FLAG_EXISTING_ONLY, skips those without it; the
 * other lists skip their entries without it (sel_course_step). */
static s8 s_course_exists[0x70] = {
    0, 1, 0, 1, 0, 1, 0, 1, 1, 1, 1, 1, 0, 1, 1, 1, 1, 1, 0, 0, 0, 1, 0, 0, 1, 1, 1, 1, 1, 1, 0, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
};

/* .data 0x324: the machine map with all machines (SEL_MAP_ROWS x SEL_MAP_COLS machine ids, -1:
 * empty). */
static s16 s_car_map_full[SEL_MAP_ROWS * SEL_MAP_COLS] = {
    -1, -1, -1, -1, 0x29, 0x1F, 0x20, 0x06, 0x02, 0x05, 0x04, 0x01, 0x21, 0x22, 0x2D, -1, -1, -1, -1,
    -1, -1, -1, -1, 0x2A, 0x03, 0x07, 0x08, 0x09, 0x00, 0x0A, 0x0B, 0x0C, 0x0D, 0x2E, -1, -1, -1, -1,
    -1, -1, -1, -1, 0x2B, 0x0E, 0x0F, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x2F, -1, -1, -1, -1,
    -1, -1, -1, -1, 0x2C, 0x23, 0x24, 0x17, 0x18, 0x19, 0x1A, 0x1B, 0x25, 0x26, 0x30, -1, -1, -1, -1,
    -1, -1, -1, -1, -1,   0x36, 0x37, 0x27, 0x1C, 0x1D, 0x1E, 0x28, 0x38, 0x39, -1,   -1, -1, -1, -1,
    -1, -1, -1, -1, -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1, -1, -1, -1,
};

/* .data 0x408: the machine map of the arcade mode (SEL_MAP_ROWS_AX x SEL_MAP_COLS). */
static s16 s_car_map_ax[SEL_MAP_ROWS_AX * SEL_MAP_COLS] = {
    0x31, -1,   0x02, -1,   0x05, -1,   0x24, -1,   0x20, -1,   0x21, -1,   0x22, -1,   0x1F, -1,   0x2E, -1,   0x30,
    -1,   0x06, -1,   0x04, -1,   0x28, -1,   0x27, -1,   0x23, -1,   0x25, -1,   0x26, -1,   0x2D, -1,   0x2F, -1,
};

/* .data 0x454: index of the machine models used by the set-up (SelMachineSetup.disp_shift). */
static s16 s_machine_gma = 1;
/* .data 0x456: the colour of the custom machines' views (sel_custom_view_create). */
static s16 s_custom_color = 1;
/* .data 0x458: the bit (1 << it) of CarModelParams.gma_mask the machine models are loaded with
 * (sel_machine_models_load). */
static s16 s_model_load_shift = 1;
/* .data 0x45A: the colour the machine models are reset to (SelMachineSetup.model_shift). */
static s16 s_machine_color = 4;
/* .data 0x45C: SelMachineSetup.gma_mask (the pilot model set, chosen by the number of players). */
static u32 s_player_mask = 0x40000000;

/* .data 0x460-0x553: the button codes of the record scene (bg_win 0x15BB34). */
static u32 s_record_code_0[] = {
    SEL_CODE_KEY(2, 0x0040, 1), SEL_CODE_KEY(1, 0x0080, 1), SEL_CODE_KEY(1, 0x0020, 1), SEL_CODE_KEY(1, 0x0001, 1),
    SEL_CODE_KEY(1, 0x0020, 1), SEL_CODE_KEY(1, 0x0100, 1), SEL_CODE_KEY(1, 0x0400, 1), SEL_CODE_KEY(1, 0x0020, 1),
    SEL_CODE_KEY(1, 0x0200, 1), SEL_CODE_KEY(1, 0x0080, 1), SEL_CODE_KEY(1, 0x0001, 1), SEL_CODE_END,
};
static u32 s_record_code_1[] = {
    SEL_CODE_KEY(2, 0x0001, 1), SEL_CODE_KEY(1, 0x0040, 1), SEL_CODE_KEY(1, 0x0020, 1), SEL_CODE_KEY(1, 0x0040, 1),
    SEL_CODE_KEY(1, 0x0020, 1), SEL_CODE_KEY(1, 0x0100, 1), SEL_CODE_KEY(1, 0x0040, 1), SEL_CODE_KEY(1, 0x0800, 1),
    SEL_CODE_KEY(1, 0x0020, 1), SEL_CODE_KEY(1, 0x0080, 1), SEL_CODE_KEY(1, 0x0100, 1), SEL_CODE_END,
};
static u32 s_record_code_2[] = {
    SEL_CODE_KEY(2, 0x0080, 1), SEL_CODE_KEY(1, 0x0001, 1), SEL_CODE_KEY(1, 0x0020, 1), SEL_CODE_KEY(1, 0x0200, 1),
    SEL_CODE_KEY(1, 0x0040, 1), SEL_CODE_KEY(1, 0x0400, 1), SEL_CODE_KEY(1, 0x0020, 1), SEL_CODE_KEY(1, 0x0001, 1),
    SEL_CODE_KEY(1, 0x0400, 1), SEL_CODE_KEY(1, 0x0040, 1), SEL_CODE_KEY(1, 0x0020, 1), SEL_CODE_END,
};
static u32 s_record_code_3[] = {
    SEL_CODE_KEY(1, 0x0100, 3), SEL_CODE_KEY(1, 0x0020, 3), SEL_CODE_KEY(1, 0x0001, 3),
    SEL_CODE_KEY(1, 0x0200, 3), SEL_CODE_KEY(1, 0x0080, 3), SEL_CODE_KEY(1, 0x0080, 3),
    SEL_CODE_KEY(1, 0x0400, 3), SEL_CODE_KEY(1, 0x0400, 3), SEL_CODE_END,
};
static u32 s_record_code_4[] = {
    SEL_CODE_KEY(1, 0x0400, 3), SEL_CODE_KEY(1, 0x0040, 3), SEL_CODE_KEY(1, 0x0080, 3),
    SEL_CODE_KEY(1, 0x0400, 3), SEL_CODE_KEY(1, 0x0001, 3), SEL_CODE_KEY(1, 0x0020, 3),
    SEL_CODE_KEY(1, 0x0800, 3), SEL_CODE_KEY(1, 0x0100, 3), SEL_CODE_END,
};
/* .data 0x538 */
static u32* s_record_codes[5] = {
    s_record_code_0, s_record_code_1, s_record_code_2, s_record_code_3, s_record_code_4,
};
/* .data 0x54C */
static SelCodeSet s_record_code_set = {5, s_record_codes};

/* .data 0x554 / 0x55C: the machine each player gets when the map has none for it (normal / arcade
 * mode). */
static s16 s_default_machines[PAD_MAX_CONTROLLERS] = {6, 2, 5, 4};
static s16 s_default_machines_ax[PAD_MAX_CONTROLLERS] = {6, 2, 5, 4};

/* .data 0x564: the archive (archive_alloc) the machine models are loaded from, -1: none. The next word
 * (0x568, also -1) is not used. .data 0x56C holds the string "CAR_SEL" and 0x574 a pointer to it, which nothing
 * reads. */
static s32 s_vehicle_arc = -1;

/* .data 0x578: the load buffer the module gives load.c while it loads (alloc_malloc), freed by the
 * load request sel_load_buffer_free. */
static void* s_load_buffer = SEL_LOAD_BUFFER_NONE;

/* .data 0x57C */
static const char s_file_name[] = "sel.c";

/* .data 0x7B0: the event id of the memory card task "memcard_load_calc" of SMD_SEL_CARD_ALL, -1: none. */
static s32 s_card_load_task = -1;

/* .data 0x908: the scenes SMD_SEL_TOP .. SMD_SEL_BOTTOM (sel_scene_start starts the one of g_game_submode). */
static const SelScene s_sel_scenes[SMD_SEL_BOTTOM - SMD_SEL_TOP + 1] = {
    {"SMD_SEL_TOP", submode_error_init, submode_error_update, submode_error_exit},
    {"SMD_SEL_MODE", sel_mode_init, sel_mode_update, sel_mode_exit},
    {"SMD_SEL_COURSE", sel_course_init, sel_course_update, sel_course_exit},
    {"SMD_SEL_MACHINE", sel_machine_init, sel_machine_update, sel_machine_exit},
    {"SMD_SEL_COM", sel_com_init, sel_com_update, sel_com_exit},
    {"SMD_SEL_CONFIG", sel_config_init, sel_config_update, sel_config_exit},
    {"SMD_SEL_MAGCARD", sel_magcard_init, sel_magcard_update, sel_magcard_exit},
    {"SMD_SEL_CUST_LOAD", sel_cust_load_init, sel_cust_load_update, sel_cust_load_exit},
    {"SMD_SEL_CHALLNGER_STANDBY", sel_challenger_standby_init, sel_challenger_standby_update,
     sel_challenger_standby_exit},
    {"SMD_SEL_CHALLNGER_WAIT", sel_challenger_wait_init, sel_challenger_wait_update, sel_challenger_wait_exit},
    {"SMD_SEL_MAGCARD_BUY", sel_magcard_buy_init, sel_magcard_buy_update, sel_magcard_buy_exit},
    {"SMD_SEL_MAG_NAME_INPUT", sel_name_input_init, sel_name_input_update, sel_name_input_exit},
    {"SMD_SEL_MAGCARD_DATA", sel_magcard_data_init, sel_magcard_data_update, sel_magcard_data_exit},
    {"SMD_SEL_CAUTION", sel_caution_init, sel_caution_update, sel_caution_exit},
    {"SMD_SEL_MEMCARD_CHECK", sel_memcard_check_init, sel_memcard_check_update, sel_memcard_check_exit},
    {"SMD_SEL_GAMEDATA_LOAD", sel_gamedata_load_init, sel_gamedata_load_update, sel_gamedata_load_exit},
    {"SMD_SEL_CUSTDATA_LOAD", sel_custdata_load_init, sel_custdata_load_update, sel_custdata_load_exit},
    {"SMD_SEL_MAGCARD_SUCCEED", sel_magcard_succeed_init, sel_magcard_succeed_update, sel_magcard_succeed_exit},
    {"SMD_SEL_CARD_ALL", sel_card_all_init, sel_card_all_update, sel_card_all_exit},
    {"SMD_SEL_SINGLECHECK", sel_singlecheck_init, sel_singlecheck_update, sel_singlecheck_exit},
    {"SMD_SEL_RECORD", sel_record_init, sel_record_update, sel_record_exit},
    {"SMD_SEL_START_YOUR_ENGINE", sel_engine_init, sel_engine_update, sel_engine_exit},
    {"SMD_SEL_BOTTOM", submode_error_init, submode_error_update, submode_error_exit},
};

/* .data 0x1E80: the module's text table [text][language] (sel_text; SEL_STR_*). Most texts exist only in
 * English and Japanese. */
static const char* const s_sel_texts[34][SEL_LANGUAGE_NUM] = {
    {
        ("This is your original machine. \n"
         "Earn your Pilot Points by playing\n"
         "and exchange them for the parts. \n"
         "Customize it in your own way. "),
        "",
        "",
        "",
        "",
        ("\x82\xA0\x82\xC8\x82\xBD\x82\xBE\x82\xAF\x82\xCC\x83I\x83\x8A\x83W\x83i\x83\x8B\x83}\x83V\x83\x93\x82"
         "\xC5\x82\xB7\x81\x42\n"
         "\x91\x96\x8Ds\x82\xC5\x82\xE0\x82\xE7\x82\xA6\x82\xE9\x83p\x83\x43\x83\x8D\x83\x62\x83g\x83|\x83\x43\x83"
         "\x93\x83g\x82\xF0\x8FW\x82\xDF\x82\xE9\x82\xC6\n"
         "\x83p\x81[\x83\x63\x82\xCC\x8C\xF0\x8A\xB7\x82\xAA\x82\xC5\x82\xAB\x82\xDC\x82\xB7\x81\x42\n"
         "\x8E\xA9\x95\xAA\x82\xBE\x82\xAF\x82\xCC\x83}\x83V\x83\x93\x82\xC9\x83J\x83X\x83^\x83}\x83\x43\x83Y\x82"
         "\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42"),
    }, /* 0 */
    {
        "Your play data and your machine data. ",
        "",
        "",
        "",
        "",
        ("\x82\xA0\x82\xC8\x82\xBD\x82\xCC\x83v\x83\x8C\x83\x43\x8F\xEE\x95\xF1\x82\xC6\x83I\x83\x8A\x83W\x83i\x83"
         "\x8B\x83}\x83V\x83\x93\x8F\xEE\x95\xF1\x82\xC5\x82\xB7\x81\x42"),
    }, /* 1 */
    {
        "",
        "",
        "",
        "",
        "",
        ("\x91\xCE\x90\xED\x8E\xD2\x82\xF0\x95\xE5\x8FW\x92\x86\x82\xC5\x82\xB7\x81\x42\x82\xB5\x82\xCE\x82\xE7"
         "\x82\xAD\x82\xA8\x91\xD2\x82\xBF\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42"),
    }, /* 2 */
    {
        "Press start.  Waiting for challengers. ",
        "",
        "",
        "",
        "",
        ("\x91\xCE\x90\xED\x8E\xD2\x82\xF0\x95\xE5\x8FW\x92\x86\x82\xC5\x82\xB7\x81\x42\x83X\x83^\x81[\x83g\x83"
         "{\x83^\x83\x93\x82\xF0\x89\x9F\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42"),
    }, /* 3 */
    {
        "Select Game Mode. ",
        "",
        "",
        "",
        "",
        "\x83\x82\x81[\x83h\x82\xF0\x91I\x91\xF0\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42",
    }, /* 4 */
    {
        "Select a Cup. ",
        "",
        "",
        "",
        "",
        "\x83J\x83\x62\x83v\x82\xF0\x91I\x91\xF0\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42",
    }, /* 5 */
    {
        "Select a Course. ",
        "",
        "",
        "",
        "",
        "\x83R\x81[\x83X\x82\xF0\x91I\x91\xF0\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42",
    }, /* 6 */
    {
        "Select Course and Ghost. ",
        "",
        "",
        "",
        "",
        ("\x83R\x81[\x83X\x82\xCC\x91I\x91\xF0\x82\xC6\x83S\x81[\x83X\x83g\x82\xCC\x90\xDD\x92\xE8\x82\xF0\x8Ds"
         "\x82\xC1\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42"),
    }, /* 7 */
    {
        "Select Your Machine. ",
        "",
        "",
        "",
        "",
        "\x83}\x83V\x83\x93\x82\xF0\x91I\x91\xF0\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42",
    }, /* 8 */
    {
        "You can select your machine from F-ZERO GX as you use your NINTENDO GAMECUBE Memory Card. ",
        "",
        "",
        "",
        "",
        ("\x83j\x83\x93\x83\x65\x83\x93\x83h\x81[\x83Q\x81[\x83\x80\x83L\x83\x85\x81[\x83u\x81@\x83\x81\x83\x82"
         "\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x8Eg\x97p\x82\xB7\x82\xE9\x82\xC6\x46-ZERO GX\x82\xC5\x93o\x98^\x82"
         "\xB5\x82\xBD\x83}\x83V\x83\x93\x82\xAA\x91I\x91\xF0\x82\xC5\x82\xAB\x82\xDC\x82\xB7\x81\x42"),
    }, /* 9 */
    {
        "You can select the original machine as you purchase the F-ZERO LICENSE CARD. ",
        "",
        "",
        "",
        "",
        ("F-ZERO\x83\x89\x83\x43\x83Z\x83\x93\x83X\x83J\x81[\x83h\x82\xF0\x8Dw\x93\xFC\x82\xB7\x82\xE9\x82\xC6\x81"
         "\x41\x83I\x83\x8A\x83W\x83i\x83\x8B\x83}\x83V\x83\x93\x82\xAA\x91I\x91\xF0\x82\xC5\x82\xAB\x82\xDC\x82"
         "\xB7\x81\x42"),
    }, /* 10 */
    {
        "No Ghost",
        "",
        "",
        "",
        "",
        "\x83S\x81[\x83X\x83g\x82\xC6\x91\xCE\x90\xED\x82\xB5\x82\xDC\x82\xB9\x82\xF1",
    }, /* 11 */
    {
        "Ghost Bit Faster Than Your Best Time",
        "",
        "",
        "",
        "",
        ("\x8E\xA9\x8C\xC8\x83x\x83X\x83g\x83^\x83\x43\x83\x80\x82\xE6\x82\xE8\x8F\xAD\x82\xB5\x91\xAC\x82\xA2\x83"
         "S\x81[\x83X\x83g\x82\xC5\x82\xB7"),
    }, /* 12 */
    {
        "Fastest Ghost by each Machine",
        "",
        "",
        "",
        "",
        "\x83}\x83V\x83\x93\x95\xCA\x82\xCC\x8D\xC5\x91\xAC\x83S\x81[\x83X\x83g\x82\xC5\x82\xB7",
    }, /* 13 */
    {
        "Top Ranking Ghost",
        "",
        "",
        "",
        "",
        "\x83\x89\x83\x93\x83L\x83\x93\x83O1\x88\xCA\x82\xCC\x83S\x81[\x83X\x83g\x82\xC5\x82\xB7",
    }, /* 14 */
    {
        "Battle with Staff Ghost",
        "",
        "",
        "",
        "",
        "\x83X\x83^\x83\x62\x83t\x83S\x81[\x83X\x83g\x82\xC5\x82\xB7",
    }, /* 15 */
    {
        "Race Mode",
        "",
        "",
        "",
        "",
        "\x83\x8C\x81[\x83X\x83\x82\x81[\x83h",
    }, /* 16 */
    {
        "Time Attack Mode",
        "",
        "",
        "",
        "",
        "\x83^\x83\x43\x83\x80\x83\x41\x83^\x83\x62\x83N\x83\x82\x81[\x83h",
    }, /* 17 */
    {
        "A total of 30 machines in each race. \nRace for the top position on each course. ",
        "",
        "",
        "",
        "",
        ("\x91S30\x91\xE4\x82\xAA\x8Fo\x91\x96\x82\xB5\x81\x41\x82P\x82\xC2\x82\xCC\x83R\x81[\x83X\x82\xC5\x8F\x87"
         "\x88\xCA\x82\xF0\x8B\xA3\x82\xA2\x82\xDC\x82\xB7\x81\x42\n"
         "\x8A\x65\x83R\x81[\x83X\x82\xC5\x82P\x88\xCA\x82\xF0\x96\xDA\x8Ew\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82"
         "\xB3\x82\xA2\x81\x42\n"),
    }, /* 18 */
    {
        ("A total of 30 machines in each race. \n"
         "\x09Players can race against each other in versus play. \n"
         " \x09You can skip the versus play by selecting the mode \n"
         "\x09 while stepping on the breaks. \n"),
        "",
        "",
        "",
        "",
        ("\x91S30\x91\xE4\x82\xAA\x8Fo\x91\x96\x82\xB5\x81\x41\x82P\x82\xC2\x82\xCC\x83R\x81[\x83X\x82\xC5\x8F\x87"
         "\x88\xCA\x82\xF0\x8B\xA3\x82\xA2\x82\xDC\x82\xB7\x81\x42\n"
         "\x09 /bcfff200/\x81u\x83v\x83\x8C\x83\x43\x83\x84\x81[\x93\xAF\x8Em\x82\xCC\x91\xCE\x90\xED\x83v\x83\x8C"
         "\x83\x43\x81v/bcffffff/\x82\xE0\x89\xC2\x94\\\x82\xC5\x82\xB7\x81\x42\n"
         "\x09 \x83u\x83\x8C\x81[\x83L\x82\xF0\x93\xA5\x82\xF1\x82\xBE\x8F\xF3\x91\xD4\x82\xC5\x83\x82\x81[\x83"
         "h\x82\xF0\x8C\x88\x92\xE8\x82\xB7\x82\xE9\x82\xC6/bcfff200/\x09\x81u\x91\xCE\x90\xED\x82\xF0\x83L\x83"
         "\x83\x83\x93\x83Z\x83\x8B\x81v/bcffffff/\x82\xC5\x82\xAB\x82\xDC\x82\xB7\x81\x42\n"),
    }, /* 19 */
    {
        "Compete by yourself for the Best Total of certain laps. \n\x09Select either solo or against the ghost.\n",
        "",
        "",
        "",
        "",
        ("\x83R\x81[\x83X\x82\xF0\x8BK\x92\xE8\x8E\xFC\x89\xF1\x91\x96\x8Ds\x82\xB5\x81\x41\x82\xBB\x82\xCC\x83"
         "g\x81[\x83^\x83\x8B\x83^\x83\x43\x83\x80\x82\xF0\x8B\xA3\x82\xA2\x82\xDC\x82\xB7\x81\x42\n"
         "\x09/bcfff200/\x81u\x92P\x93\xC6\x91\x96\x8Ds\x81\x45\x83S\x81[\x83X\x83g\x83J\x81[\x91\xCE\x90\xED\x81"
         "v/bcffffff/\x82\xCC\x82\xA2\x82\xB8\x82\xEA\x82\xA9\x82\xF0\x91I\x82\xD7\x82\xDC\x82\xB7\x81\x42\n"),
    }, /* 20 */
    {
        "You can join the Internet Ranking with your password. \n",
        "",
        "",
        "",
        "",
        ("\x83p\x83X\x83\x8F\x81[\x83h\x82\xC9\x82\xE6\x82\xE9/bcfff200/\x81u\x83l\x83\x62\x83g\x83\x89\x83\x93"
         "\x83L\x83\x93\x83O\x81v/bcffffff/\x82\xE0\x8AJ\x8D\xC3\x92\x86\x82\xC5\x82\xB7\x81\x42\n"),
    }, /* 21 */
    {
        "VS BATTLE\nNo computers. \n\x09Single play will be a normal race with computers. \n",
        "",
        "",
        "",
        "",
        ("\x82u\x82r\x81@\x82\x61\x82`\x82s\x82s\x82k\x82\x64\x82\xC5\x82\xB7\x81\x42\n"
         "\x83R\x83\x93\x83s\x83\x85\x81[\x83^\x82\xCD\x8EQ\x89\xC1\x82\xB5\x82\xDC\x82\xB9\x82\xF1\x81\x42\n"
         "\x09\x82P\x90l\x83v\x83\x8C\x83\x43\x82\xCD\x92\xCA\x8F\xED\x82\xCC\x83\x8C\x81[\x83X\x82\xC9\x82\xC8"
         "\x82\xE8\x82\xDC\x82\xB7\x81\x42\n"),
    }, /* 22 */
    {
        "EMPTY",
        "",
        "",
        "",
        "",
        "EMPTY",
    }, /* 23 */
    {
        "Two or more Controllers are needed. ",
        "",
        "",
        "",
        "",
        ("2\x82\xC2\x88\xC8\x8F\xE3\x82\xCC\x83R\x83\x93\x83g\x83\x8D\x81[\x83\x89\x82\xAA\x95K\x97v\x82\xC5\x82"
         "\xB7\x81\x42"),
    }, /* 24 */
    {
        "%dPlayers",
        "",
        "",
        "",
        "",
        "%d\x90l\x91\xCE\x90\xED",
    }, /* 25 */
    {
        "RECORDS",
        "",
        "",
        "",
        "",
        "RECORDS",
    }, /* 26 */
    {
        "This is a password for internet ranking.",
        "GER This is a password for internet ranking.",
        "FRE This is a password for internet ranking.",
        "SPA This is a password for internet ranking.",
        "ITA This is a password for internet ranking.",
        ("\x82\xB1\x82\xEA\x82\xCD\x83\x43\x83\x93\x83^\x81[\x83l\x83\x62\x83g\x83\x89\x83\x93\x83L\x83\x93\x83"
         "O\x97p\x83p\x83X\x83\x8F\x81[\x83h\x82\xC5\x82\xB7"),
    }, /* 27 */
    {
        "There is no data. ",
        "GER There is no data.",
        "FRE There is no data.",
        "SPA There is no data.",
        "ITA There is no data.",
        "\x83\x66\x81[\x83^\x82\xAA\x82\xA0\x82\xE8\x82\xDC\x82\xB9\x82\xF1\x81\x42",
    }, /* 28 */
    {
        "This data is incorrect.",
        "GER This data is incorrect.",
        "FRE This data is incorrect.",
        "SPA This data is incorrect.",
        "ITA This data is incorrect.",
        "\x95s\x90\xB3\x82\xC8\x83\x66\x81[\x83^\x82\xC5\x82\xB7\x81\x42",
    }, /* 29 */
    {
        "You haven't beaten the set time.",
        "GER You haven't beaten the set time.",
        "FRE You haven't beaten the set time.",
        "SPA You haven't beaten the set time.",
        "ITA You haven't beaten the set time.",
        "\x8BK\x92\xE8\x83^\x83\x43\x83\x80\x82\xC9\x92\x42\x82\xB5\x82\xC4\x82\xA2\x82\xDC\x82\xB9\x82\xF1\x81\x42",
    }, /* 30 */
    {
        "Machine",
        "GER Machine",
        "FRE Machine",
        "SPA Machine",
        "ITA Machine",
        "\x83}\x83V\x83\x93\x81@\x81@",
    }, /* 31 */
    {
        "Pilot",
        "GER Pilot",
        "FRE Pilot",
        "SPA Pilot",
        "ITA Pilot",
        "\x83p\x83\x43\x83\x8D\x83\x62\x83g",
    }, /* 32 */
    {
        "\x83\xB2 Clear \x83\xB4 Sort \x83\xA4 %s",
        "GER \x83\xB2 Clear \x83\xB4 Sort \x83\xA4 %s",
        "FRE \x83\xB2 Clear \x83\xB4 Sort \x83\xA4 %s",
        "SPA \x83\xB2 Clear \x83\xB4 Sort \x83\xA4 %s",
        "ITA \x83\xB2 Clear \x83\xB4 Sort \x83\xA4 %s",
        "\x83\xB2 \x83N\x83\x8A\x83\x41 \x83\xB4 \x83\\\x81[\x83g \x83\xA4 %s",
    }, /* 33 */
};
/* .data 0x2CDC: the texts of the mode menu (placeholders: the other languages are the English text
 * with a suffix) per language (g_language); sel_mode_debug_text prints some of them as debug text. The strings
 * are .data 0x1038 ("") and 0x2288-0x2CDB. .data 0x3054 (the end of the dtk object) holds four colours
 * {0,255,0,255}, {255,0,0,255}, {0,0,255,255}, {255,255,0,255} of a later part of this file. */
static const char* const s_mode_menu_texts[SEL_TEXT_NUM][SEL_LANGUAGE_NUM] = {
    {
        "Mode Select",
        "Mode Select GER",
        "Mode Select FRA",
        "Mode Select SPA",
        "Mode Select ITA",
        "\x83\x82\x81[\x83h\x83Z\x83\x8C\x83N\x83g", /* モードセレクト */
    },
    {
        "VS Battle",
        "VS Battle GER",
        "VS Battle FRA",
        "VS Battle SPA",
        "VS Battle ITA",
        "VS\x83o\x83g\x83\x8B", /* VSバトル */
    },
    {
        "Grand Prix",
        "Grand Prix GER",
        "Grand Prix FRA",
        "Grand Prix SPA",
        "Grand Prix ITA",
        "\x83O\x83\x89\x83\x93\x83v\x83\x8A", /* グランプリ */
    },
    {
        "Time Attack",
        "Time Attack GER",
        "Time Attack FRA",
        "Time Attack SPA",
        "Time Attack ITA",
        "\x83^\x83\x43\x83\x80\x83\x41\x83^\x83\x62\x83N", /* タイムアタック */
    },
    {
        "Practice",
        "Practice GER",
        "Practice FRA",
        "Practice SPA",
        "Practice ITA",
        "\x83v\x83\x89\x83N\x83\x65\x83\x42\x83X", /* プラクティス */
    },
    {
        "Story",
        "Story GER",
        "Story FRA",
        "Story SPA",
        "Story ITA",
        "\x83X\x83g\x81[\x83\x8A\x81[", /* ストーリー */
    },
    {
        "Customize",
        "Customize GER",
        "Customize FRA",
        "Customize SPA",
        "Customize ITA",
        "\x83J\x83X\x83^\x83}\x83\x43\x83Y", /* カスタマイズ */
    },
    {
        "Options",
        "Options GER",
        "Options FRA",
        "Options SPA",
        "Options ITA",
        "\x83I\x83v\x83V\x83\x87\x83\x93", /* オプション */
    },
    {
        "Replay",
        "Replay GER",
        "Replay FRA",
        "Replay SPA",
        "Replay ITA",
        "\x83\x8A\x83v\x83\x8C\x83\x43", /* リプレイ */
    },
    {
        "Pilot Profiles",
        "Pilot Profiles GER",
        "Pilot Profiles FRA",
        "Pilot Profiles SPA",
        "Pilot Profiles ITA",
        "\x83v\x83\x8D\x83t\x83\x42\x81[\x83\x8B", /* プロフィール */
    },
    {
        "Race\x81iAC\x81j",               /* Race（AC） */
        "Race\x81iAC\x81j",               /* Race（AC） */
        "Race\x81iAC\x81j",               /* Race（AC） */
        "Race\x81iAC\x81j",               /* Race（AC） */
        "Race\x81iAC\x81j",               /* Race（AC） */
        "\x83\x8C\x81[\x83X\x81iAC\x81j", /* レース（AC） */
    },
    {
        "TimeAttack\x81iAC\x81j",                                      /* TimeAttack（AC） */
        "TimeAttack\x81iAC\x81j",                                      /* TimeAttack（AC） */
        "TimeAttack\x81iAC\x81j",                                      /* TimeAttack（AC） */
        "TimeAttack\x81iAC\x81j",                                      /* TimeAttack（AC） */
        "TimeAttack\x81iAC\x81j",                                      /* TimeAttack（AC） */
        "\x83^\x83\x43\x83\x80\x83\x41\x83^\x83\x62\x83N\x81iAC\x81j", /* タイムアタック（AC） */
    },
    {
        "One Course",
        "One Course",
        "One Course",
        "One Course",
        "One Course",
        "1\x83R\x81[\x83X\x83\x8C\x81[\x83X", /* 1コースレース */
    },
    {
        "",
        "",
        "",
        "",
        "",
        "1\x83R\x81[\x83X\x83\x8C\x81[\x83X", /* 1コースレース */
    },
    {
        "",
        "",
        "",
        "",
        "",
        "VS\x83o\x83g\x83\x8B", /* VSバトル */
    },
    {
        "%d Players",
        "%d Players GER",
        "%d Players FRA",
        "%d Players SPA",
        "%d Players ITA",
        "\x83v\x83\x8C\x83\x43\x83\x84\x81[ %d", /* プレイヤー %d */
    },
    {
        "%d Cars",
        "%d Cars GER",
        "%d Cars FRA",
        "%d Cars SPA",
        "%d Cars ITA",
        "\x83J\x81[\x83G\x83\x93\x83g\x83\x8A %d", /* カーエントリ %d */
    },
    {
        "Novice",
        "Novice GER",
        "Novice FRA",
        "Novice SPA",
        "Novice ITA",
        "\x83m\x81[\x83r\x83X", /* ノービス */
    },
    {
        "Standard",
        "Standard GER",
        "Standard FRA",
        "Standard SPA",
        "Standard ITA",
        "\x83X\x83^\x83\x93\x83_\x81[\x83h", /* スタンダード */
    },
    {
        "Expert",
        "Expert GER",
        "Expert FRA",
        "Expert SPA",
        "Expert ITA",
        "\x83G\x83L\x83X\x83p\x81[\x83g", /* エキスパート */
    },
    {
        "Master",
        "Master GER",
        "Master FRA",
        "Master SPA",
        "Master ITA",
        "\x83}\x83X\x83^\x81[", /* マスター */
    },
    {
        "Gachinko",
        "Gachinko GER",
        "Gachinko FRA",
        "Gachinko SPA",
        "Gachinko ITA",
        "\x83K\x83`\x83\x93\x83R", /* ガチンコ */
    },
    {
        "Course Select",
        "Course Select GER",
        "Course Select FRA",
        "Course Select SPA",
        "Course Select ITA",
        "\x83R\x81[\x83X\x83Z\x83\x8C\x83N\x83g", /* コースセレクト */
    },
    {
        "ALL Cup",
        "ALL Cup GER",
        "ALL Cup FRA",
        "ALL Cup SPA",
        "ALL Cup ITA",
        "\x82\xBA\x82\xF1\x82\xB9\x82\xF1\x82\xBD\x82\xAD\x83J\x83\x62\x83v", /* ぜんせんたくカップ */
    },
    {
        "Ruby Cup",
        "Ruby Cup GER",
        "Ruby Cup FRA",
        "Ruby Cup SPA",
        "Ruby Cup ITA",
        "\x83\x8B\x83r\x81[\x83J\x83\x62\x83v", /* ルビーカップ */
    },
    {
        "Sapphire Cup",
        "Sapphire Cup GER",
        "Sapphire Cup FRA",
        "Sapphire Cup SPA",
        "Sapphire Cup ITA",
        "\x83T\x83t\x83@\x83\x43\x83\x41\x83J\x83\x62\x83v", /* サファイアカップ */
    },
    {
        "Emerald Cup",
        "Emerald Cup GER",
        "Emerald Cup FRA",
        "Emerald Cup SPA",
        "Emerald Cup ITA",
        "\x83G\x83\x81\x83\x89\x83\x8B\x83h\x83J\x83\x62\x83v", /* エメラルドカップ */
    },
    {
        "Diamond Cup",
        "Diamond Cup GER",
        "Diamond Cup FRA",
        "Diamond Cup SPA",
        "Diamond Cup ITA",
        "\x83_\x83\x43\x83\x84\x83\x82\x83\x93\x83h\x83J\x83\x62\x83v", /* ダイヤモンドカップ */
    },
    {
        "AX Cup",
        "AX GER",
        "AX FRA",
        "AX SPA",
        "AX ITA",
        "AX\x83J\x83\x62\x83v", /* AXカップ */
    },
    {
        "Ac Cup",
        "Ac Cup GER",
        "Ac Cup FRA",
        "Ac Cup SPA",
        "Ac Cup ITA",
        "\x83\x41\x81[\x83P\x81[\x83h\x83J\x83\x62\x83v80", /* アーケードカップ80 */
    },
    {
        "Ac Cup",
        "Ac Cup GER",
        "Ac Cup FRA",
        "Ac Cup SPA",
        "Ac Cup ITA",
        "\x83\x41\x81[\x83P\x81[\x83h\x83J\x83\x62\x83v50", /* アーケードカップ50 */
    },
    {
        "Ac",
        "Ac GER",
        "Ac FRA",
        "Ac SPA",
        "Ac ITA",
        "\x83\x41\x81[\x83P\x81[\x83h\x83J\x83\x62\x83v30", /* アーケードカップ30 */
    },
    {
        "Whf Cup",
        "Whf Cup GER",
        "Whf Cup FRA",
        "Whf Cup SPA",
        "Whf Cup ITA",
        "WHF\x83J\x83\x62\x83v", /* WHFカップ */
    },
    {
        "E3-0",
        "",
        "",
        "",
        "",
        "E3 1\x83R\x81[\x83X\x83\x8C\x81[\x83X\x97p", /* E3 1コースレース用 */
    },
    {
        "E3-1",
        "",
        "",
        "",
        "",
        "E3 VS\x97p", /* E3 VS用 */
    },
    {
        "Machine Select",
        "Machine Select GER",
        "Machine Select FRA",
        "Machine Select SPA",
        "Machine Select ITA",
        "\x83}\x83V\x83\x93\x83Z\x83\x8C\x83N\x83g", /* マシンセレクト */
    },
    {
        "Machine Config",
        "Machine Config GER",
        "Machine Config FRA",
        "Machine Config SPA",
        "Machine Config ITA",
        "\x83}\x83V\x83\x93\x83R\x83\x93\x83t\x83\x42\x83O", /* マシンコンフィグ */
    },
};

/* .data 0x3054 (the end of the dtk object of s_mode_menu_texts): the colours of the players in the debug
 * text of the machine map (sel_map_debug_text). */
static const GXColor s_player_colors[PAD_MAX_CONTROLLERS] = {
    {0x00, 0xFF, 0x00, 0xFF},
    {0xFF, 0x00, 0x00, 0xFF},
    {0x00, 0x00, 0xFF, 0xFF},
    {0xFF, 0xFF, 0x00, 0xFF},
};


/* .data 0x4AF8: texts of the memory card and arcade card screens [text][language] (only text 28 is used by
 * this part of the file: the caption of the card icon 6, sel_card_icon_disp). */
static const char* const s_card_texts2[29][SEL_LANGUAGE_NUM] = {
    {
        "Now Loading. \n\x09\x44o not pull out the Memory Card. \n\x09It can damage the file. \n",
        "Now Loading GER",
        "Now Loading FRA",
        "Now Loading SPA",
        "Now Loading ITA",
        ("\x83\x8D\x81[\x83h\x92\x86\x82\xC5\x82\xB7\x81\x42\n"
         "\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x94\xB2\x82\xA9\x82\xC8\x82\xA2\x82\xC5\x82\xAD\x82"
         "\xBE\x82\xB3\x82\xA2\x81\x42\n"
         "\x83t\x83@\x83\x43\x83\x8B\x82\xAA\x89\xF3\x82\xEA\x82\xE9\x82\xB1\x82\xC6\x82\xAA\x82\xA0\x82\xE8\x82"
         "\xDC\x82\xB7\x81\x42\n"),
    }, /* 0 */
    {
        "Failed to load. \n\x09Please remove the Memory Card. \n",
        "Load Failed GER",
        "Load Failed FRA",
        "Load Failed SPA",
        "Load Failed ITA",
        ("\x83\x8D\x81[\x83h\x82\xC9\x8E\xB8\x94s\x82\xB5\x82\xDC\x82\xB5\x82\xBD\x81\x42\n"
         "\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x94\xB2\x82\xA2\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82"
         "\xA2\x81\x42\n"),
    }, /* 1 */
    {
        ("This Memory Card can not be used. \n"
         "\x09There is no F-ZERO GX game data. \n"
         "\x09Please remove the Memory Card. \n"),
        "No File GER",
        "No File FRA",
        "No File SPA",
        "No File ITA",
        ("\x82\xB1\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCD\x8Eg\x97p\x82\xC5\x82\xAB\x82\xDC"
         "\x82\xB9\x82\xF1\x81\x42\n"
         "\x09\x82\x65\x81|\x82y\x82\x64\x82q\x82n \x82\x66\x82w\x82\xCC\x83Q\x81[\x83\x80\x83\x66\x81[\x83^\x82"
         "\xAA\x93\xFC\x82\xC1\x82\xC4\x82\xA2\x82\xDC\x82\xB9\x82\xF1\x81\x42\n"
         "\x09\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x94\xB2\x82\xA2\x82\xC4\x82\xAD\x82\xBE\x82\xB3"
         "\x82\xA2\x81\x42\n"),
    }, /* 2 */
    {
        "This Memory Card can not be used. \nF-ZERO GX game data is corrupted. \n\x09Please remove the Memory Card. \n",
        "File Broken GER",
        "File Broken FRA",
        "File Broken SPA",
        "File Broken ITA",
        ("\x82\xB1\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCD\x8Eg\x97p\x82\xC5\x82\xAB\x82\xDC"
         "\x82\xB9\x82\xF1\x81\x42\n"
         "\x09\x82\x65\x81|\x82y\x82\x64\x82q\x82n \x82\x66\x82w\x82\xCC\x83Q\x81[\x83\x80\x83\x66\x81[\x83^\x82"
         "\xAA\x89\xF3\x82\xEA\x82\xC4\x82\xA2\x82\xDC\x82\xB7\x81\x42\n"
         "\x09\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x94\xB2\x82\xA2\x82\xC4\x82\xAD\x82\xBE\x82\xB3"
         "\x82\xA2\x81\x42\n"),
    }, /* 3 */
    {
        ("This Memory Card can not be used. \n"
         "\x09This Memory Card needs to be\n"
         "\x09\x66ormatted by NINTENDO GAMECUBE. \n"
         "\x09Please remove the Memory Card. \n"),
        "Encoding GER",
        "Encoding FRA",
        "Encoding SPA",
        "Encoding ITA",
        ("\x82\xB1\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCD\x8Eg\x97p\x82\xC5\x82\xAB\x82\xDC"
         "\x82\xB9\x82\xF1\x81\x42\n"
         "\x09\x82m\x82h\x82m\x82s\x82\x64\x82m\x82\x63\x82n\x81@\x82\x66\x82`\x82l\x82\x64\x82\x62\x82t\x82\x61"
         "\x82\x64\x82\xC5\x8F\x89\x8A\xFA\x89\xBB\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42\n"
         "\x09\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x94\xB2\x82\xA2\x82\xC4\x82\xAD\x82\xBE\x82\xB3"
         "\x82\xA2\x81\x42\n"),
    }, /* 4 */
    {
        ("This Memory Card can not be used. \n"
         "\x09This Memory Card is broken or unformatted.  \n"
         "\x09Please remove the Memory Card. \n"),
        "IO Error GER",
        "IO Error FRA",
        "IO Error SPA",
        "IO Error ITA",
        ("\x82\xB1\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCD\x8Eg\x97p\x82\xC5\x82\xAB\x82\xDC"
         "\x82\xB9\x82\xF1\x81\x42\n"
         "\x09\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xAA\x89\xF3\x82\xEA\x82\xC4\x82\xA2\x82\xE9\x82\xA9"
         "\x81\x41\n"
         "\x09\x83t\x83H\x81[\x83}\x83\x62\x83g\x82\xB3\x82\xEA\x82\xC4\x82\xA2\x82\xDC\x82\xB9\x82\xF1\x81\x42"
         "\n"
         "\x09\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x94\xB2\x82\xA2\x82\xC4\x82\xAD\x82\xBE\x82\xB3"
         "\x82\xA2\x81\x42\n"),
    }, /* 5 */
    {
        "This Memory Card can not be used. \n\x09Please remove the Memory Card. \n",
        "Other Error GER",
        "Other Error FRA",
        "Other Error SPA",
        "Other Error ITA",
        ("\x82\xB1\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCD\x8Eg\x97p\x82\xC5\x82\xAB\x82\xDC"
         "\x82\xB9\x82\xF1\x81\x42\n"
         "\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x94\xB2\x82\xA2\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82"
         "\xA2\x81\x42\n"),
    }, /* 6 */
    {
        "Playing without the Memory Card. \n",
        "Memcard no use GER",
        "Memcard no use FRA",
        "Memcard no use SPA",
        "Memcard no use ITA",
        ("\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x8Eg\x82\xED\x82\xB8\x82\xC9\x83v\x83\x8C\x83\x43"
         "\x82\xB5\x82\xDC\x82\xB7\x81\x42\n"),
    }, /* 7 */
    {
        ("Wrong Memory Card. Please remove\n"
         "\x09 the Memory Card and insert \n"
         "\x09the /bcff0000/Original Memory Card/bcffffff/ which you started\n"
         "\x09 the game. Save within the given time. \n"
         " "),
        "not same card GER",
        "not same card FRA",
        "not same card SPA",
        "not same card ITA",
        ("\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xAA\x8D\xB7\x82\xB5\x91\xD6\x82\xA6\x82\xE7\x82\xEA\x82"
         "\xC4\x82\xA2\x82\xDC\x82\xB7\x81\x42\n"
         "\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x94\xB2\x82\xA2\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82"
         "\xA2\x81\x42\n"
         "\x09\x83Q\x81[\x83\x80\x8AJ\x8En\x8E\x9E\x82\xC9\x8Eg\x97p\x82\xB5\x82\xBD\x83\x81\x83\x82\x83\x8A\x81"
         "[\x83J\x81[\x83h\x82\xF0\x8D\xB7\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42\n"
         "\x09\x83^\x83\x43\x83\x80\x83\x41\x83\x45\x83g\x82\xC9\x82\xC8\x82\xE9\x82\xC6\x83Z\x81[\x83u\x82\xC5"
         "\x82\xAB\x82\xDC\x82\xB9\x82\xF1\x81\x42\n"),
    }, /* 8 */
    {
        "Canceled \n",
        "canceled GER\n",
        "canceled FRA",
        "canceled SPA",
        "not same card ITA",
        ("\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xC9\x83Z\x81[\x83u\x82\xB5\x82\xDC\x82\xB9\x82\xF1\x82"
         "\xC5\x82\xB5\x82\xBD\x81\x42\n"),
    }, /* 9 */
    {
        "Cound not read the data from the Memory Card. \n\x09 Please remove the Memory Card. \n",
        "Can not read GER",
        "Can not read FRA",
        "Can not read SPA",
        "Can not read ITA",
        ("\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCC\x83\x66\x81[\x83^\x82\xAA\x93\xC7\x82\xDF\x82\xDC"
         "\x82\xB9\x82\xF1\x82\xC5\x82\xB5\x82\xBD\x81\x42\n"
         "\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x94\xB2\x82\xA2\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82"
         "\xA2\x81\x42\n"),
    }, /* 10 */
    {
        ("There is no Memory Card. Please insert\n"
         "\x09 the /bcff0000/original/bcffffff/ Memory Card which started\n"
         "\x09 the game. Save within the given time. \n"
         "\x09Save within the given time. \n"),
        "Pull out Memcard GER",
        "Pull out Memcard FRA",
        "Pull out Memcard SPA",
        "Pull out Memcard ITA",
        ("\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xAA\x94\xB2\x82\xA9\x82\xEA\x82\xC4\x82\xA2\x82\xDC\x82"
         "\xB7\x81\x42\n"
         "\x83Q\x81[\x83\x80\x8AJ\x8En\x8E\x9E\x82\xC9\x8Eg\x97p\x82\xB5\x82\xBD\x83\x81\x83\x82\x83\x8A\x81[\x83"
         "J\x81[\x83h\x82\xF0\n"
         "\x09\x8D\xB7\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42\n"
         "\x09\x83^\x83\x43\x83\x80\x83\x41\x83\x45\x83g\x82\xC9\x82\xC8\x82\xE9\x82\xC6\x83Z\x81[\x83u\x82\xC5"
         "\x82\xAB\x82\xDC\x82\xB9\x82\xF1\x81\x42\n"),
    }, /* 11 */
    {
        "Now saving. \n\x09\x44o not pull out the Memory Card. \n\x09It can damage the file. \n",
        "Now saving GER",
        "Now Saving FRA",
        "Now Saving SPA",
        "Now Saving ITA",
        ("\x83Z\x81[\x83u\x92\x86\x82\xC5\x82\xB7\x81\x42\n"
         "\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x94\xB2\x82\xA9\x82\xC8\x82\xA2\x82\xC5\x82\xAD\x82"
         "\xBE\x82\xB3\x82\xA2\x81\x42\n"
         "\x83t\x83@\x83\x43\x83\x8B\x82\xAA\x89\xF3\x82\xEA\x82\xE9\x82\xB1\x82\xC6\x82\xAA\x82\xA0\x82\xE8\x82"
         "\xDC\x82\xB7\x81\x42\n"),
    }, /* 12 */
    {
        "Finished saving in the Memory card. \n",
        "Save ok GER",
        "Save ok FRA",
        "Save ok SPA",
        "Save ok ITA",
        ("\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xD6\x82\xCC\x83Z\x81[\x83u\x82\xAA\x8FI\x97\xB9\x82\xB5"
         "\x82\xDC\x82\xB5\x82\xBD\x81\x42\n"),
    }, /* 13 */
    {
        "Failed to save in the Memory Card. \n\x09Please remove the Memory Card. \n",
        "Save failed GER",
        "Save failed FRA",
        "Save failed SPA",
        "Save failed ITA",
        ("\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xD6\x82\xCC\x83Z\x81[\x83u\x82\xAA\x90\xB3\x8F\xED\x82"
         "\xC9\n"
         "\x09\x8Ds\x82\xC8\x82\xED\x82\xEA\x82\xDC\x82\xB9\x82\xF1\x82\xC5\x82\xB5\x82\xBD\x81\x42\n"
         "\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x94\xB2\x82\xA2\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82"
         "\xA2\x81\x42\n"),
    }, /* 14 */
    {
        ("The Memory Card is ready. \n"
         "\x09\x44o not touch the Memory Card during the play. \n"
         "\x09It can damage the file. \n"
         " "),
        "Memcard ready GER",
        "Memcard ready FRA",
        "Memcard ready SPA",
        "Memcard ready ITA",
        ("/bcffff00/\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCC\x8F\x80\x94\xF5\x82\xAA\x82\xC5\x82\xAB"
         "\x82\xDC\x82\xB5\x82\xBD\x81\x42/bcffffff/\n"
         "\x09\x83v\x83\x8C\x83\x43\x92\x86\x82\xCC\x94\xB2\x82\xAB\x8D\xB7\x82\xB5\x82\xCD\x8Ds\x82\xC8\x82\xED"
         "\x82\xC8\x82\xA2\x82\xC5\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42\n"
         "\x09\x83t\x83@\x83\x43\x83\x8B\x82\xAA\x89\xF3\x82\xEA\x82\xE9\x82\xB1\x82\xC6\x82\xAA\x82\xA0\x82\xE8"
         "\x82\xDC\x82\xB7\x81\x42\n"),
    }, /* 15 */
    {
        "Now checking. \nDo not pull out the Memory Card. \nIt can damage the file\n ",
        "Memcard checking GER",
        "Memcard checking FRA",
        "Memcard checking SPA",
        "Memcard checking ITA",
        ("\x83`\x83\x46\x83\x62\x83N\x92\x86\x82\xC5\x82\xB7\x81\x42\n"
         "\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x94\xB2\x82\xA9\x82\xC8\x82\xA2\x82\xC5\x82\xAD\x82"
         "\xBE\x82\xB3\x82\xA2\x81\x42\n"),
    }, /* 16 */
    {
        "Please insert F-ZERO LICENSE CARD after\n\x09the data is loaded from the Memory Card. ",
        "Defalut GER",
        "Default FRA",
        "Default SPA",
        "Default ITA",
        ("\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCC\x83\x66\x81[\x83^\x83\x8D\x81[\x83h\x82\xAA\x8A\xAE"
         "\x97\xB9\x82\xB7\x82\xE9\x82\xDC\x82\xC5\n"
         "\x09 \x83\x89\x83\x43\x83Z\x83\x93\x83X\x83J\x81[\x83h\x82\xCC\x91}\x93\xFC\x82\xF0\x82\xA8\x91\xD2\x82"
         "\xBF\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42\n"),
    }, /* 17 */
    {
        ("Please make sure there is no foreign objectin the slot,\x09\x62\x65\x66ore you insert the Memory Card"
         ". \n"
         "It is recommended to only save F-ZERO GX data in the Memory Card.  \n"
         "Do not touch the Memory Cardduring the play. It can damage to file. \n"),
        "Caution GER",
        "Caution FRA",
        "Caution SPA",
        "Caution ITA",
        ("\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x8D\xB7\x82\xB5\x8D\x9E\x82\xDE\x91O\x82\xC9\x83"
         "X\x83\x8D\x83\x62\x83g\x82\xC9\x88\xD9\x8F\xED\x82\xAA\x82\xC8\x82\xA2\x82\xA9\x8Am\x94\x46\x82\xB5\x82"
         "\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42\n"
         "\x09\x81u\x82\x65\x82y\x82\x64\x82q\x82n\x81@\x82\x66\x82w\x81v\x88\xC8\x8AO\x82\xCC\x83\x66\x81[\x83"
         "^\x82\xF0\x93\xFC\x82\xEA\x82\xC8\x82\xA2\x82\xC5\x8Eg\x97p\x82\xB7\x82\xE9\x82\xB1\x82\xC6\x82\xF0\x90"
         "\x84\x8F\xA7\x82\xB5\x82\xDC\x82\xB7\x81\x42\n"
         "\x09\x83v\x83\x8C\x83\x43\x92\x86\x82\xCC\x83J\x81[\x83h\x82\xCC\x94\xB2\x82\xAB\x8D\xB7\x82\xB5\x82\xCD"
         "\x81\x41\x90\xE2\x91\xCE\x82\xC9\x82\xA8\x82\xE2\x82\xDF\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42"),
    }, /* 18 */
    {
        "NINTENDO GAMECUBE Memory Card\n\x09\x63\x61n not\x09\x62\x65 used at this time. \n",
        "Memcard Off GER",
        "Memcard Off FRA",
        "Memcard Off SPA",
        "Memcard Off ITA",
        ("\x82\xBD\x82\xBE\x8D\xA1\x81\x41\x82m\x82h\x82m\x82s\x82\x64\x82m\x82\x63\x82n\x81@\x82\x66\x82`\x82l"
         "\x82\x64\x82\x62\x82t\x82\x61\x82\x64\n"
         "\x09\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x8Eg\x97p\x82\xB7\x82\xE9\x82\xB1\x82\xC6\x82"
         "\xAA\x82\xC5\x82\xAB\x82\xDC\x82\xB9\x82\xF1\x81\x42\n"),
    }, /* 19 */
    {
        "Memory Card ca not be used at this time. \n",
        "All Card Off GER",
        "All Card Off FRA",
        "All Card Off SPA",
        "All Card Off ITA",
        ("\x82\xBD\x82\xBE\x8D\xA1\x81\x41\x83J\x81[\x83h\x82\xCC\x8Eg\x97p\x82\xCD\x82\xC5\x82\xAB\x82\xDC\x82"
         "\xB9\x82\xF1\x81\x42\n"),
    }, /* 20 */
    {
        "Error occurred in the Memory Card Slot\n\x09Please Follow the instructions on the screen",
        "Slot Error GER",
        "Slot Error FRA",
        "Slot Error SPA",
        "Slot Error ITA",
        ("\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x83X\x83\x8D\x83\x62\x83g\x82\xC9\x83G\x83\x89\x81[\x82\xAA"
         "\x94\xAD\x90\xB6\x82\xB5\x82\xDC\x82\xB5\x82\xBD\x81\x42\n"
         "\x89\xE6\x96\xCA\x82\xCC\x8Ew\x8E\xA6\x82\xC9\x8F]\x82\xC1\x82\xC4\x89\xBA\x82\xAD\x82\xBE\x82\xB3\x82"
         "\xA2\x81\x42\n"),
    }, /* 21 */
    {
        "Memory Cad can not be used at this time. \n",
        "No Receive GER",
        "No Receive FRA",
        "No Receive SPA",
        "No Receive ITA",
        ("\x82\xBD\x82\xBE\x8D\xA1\x81\x41\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCC\x8E\xF3\x95t\x82"
         "\xCD\x8Ds\x82\xC8\x82\xC1\x82\xC4\x82\xA2\x82\xDC\x82\xB9\x82\xF1\x81\x42\n"
         "\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x8Eg\x97p\x82\xC5\x82\xAB\x82\xDC\x82\xB9\x82\xF1"
         "\x81\x42\n"),
    }, /* 22 */
    {
        "Insert the Memory Card with F-ZERO GX data. \n",
        "Insert Memcard GER",
        "Insert Memcard FRA",
        "Insert Memcard SPA",
        "Insert Memcard ITA",
        ("\x82\x65\x81|\x82y\x82\x64\x82q\x82n\x81@\x82\x66\x82w\x82\xCC\x83\x66\x81[\x83^\x82\xAA\x93\xFC\x82\xC1"
         "\x82\xBD\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x8D\xB7\x82\xB5\x82\xC4\x89\xBA\x82\xAD\x82"
         "\xBE\x82\xB3\x82\xA2\x81\x42\n"),
    }, /* 23 */
    {
        "Do not insert the Memory Card with an important data. \nIt can get damaged\n",
        "No use Important card GER",
        "No use Important card FRA",
        "No use Important card SPA",
        "No use Important card ITA",
        ("\x83\x66\x81[\x83^\x82\xAA\x8E\xB8\x82\xED\x82\xEA\x82\xE9\x8B\xB0\x82\xEA\x82\xAA\x82\xA0\x82\xE9\x82"
         "\xCC\x82\xC5\x91\xE5\x90\xD8\x82\xC8\x83J\x81[\x83h\x82\xCD\x8Eg\x97p\x82\xB5\x82\xC8\x82\xA2\x82\xC5"
         "\x89\xBA\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42"),
    }, /* 24 */
    {
        "Now checking...\n",
        "Now checking GER",
        "Now checking FRA",
        "Now checking SPA",
        "Now checking ITA",
        "\x83`\x83\x46\x83\x62\x83N\x82\xB5\x82\xC4\x82\xA2\x82\xDC\x82\xB7\x81\x45\x81\x45\x81\x45\n",
    }, /* 25 */
    {
        "Succeeded to read/write\n",
        "Read Write OK GER",
        "Read Write OK FRA",
        "Read Write OK SPA",
        "Read Write OK ITA",
        "\x83\x8A\x81[\x83h\x81^\x83\x89\x83\x43\x83g\x82\xC5\x82\xAB\x82\xDC\x82\xB5\x82\xBD\n",
    }, /* 26 */
    {
        "Failed to read/write\n",
        "Read Write falied GER",
        "Read Write failed FRA",
        "Read Write failed SPA",
        "Read Write failed ITA",
        "\x83\x8A\x81[\x83h\x81^\x83\x89\x83\x43\x83g\x82\xC9\x8E\xB8\x94s\x82\xB5\x82\xDC\x82\xB5\x82\xBD\n",
    }, /* 27 */
    {
        "Please insert the Memory Card\nbefore you insert the F-ZERO LICENSE CARD.\n",
        "Read Write falied GER",
        "Read Write failed FRA",
        "Read Write failed SPA",
        "Read Write failed ITA",
        ("\x83\x81\x83\x82\x83\x8A\x81|\x83J\x81[\x83h\x82\xF0\x82\xB2\x8Eg\x97p\x82\xB7\x82\xE9\x95\xFB\x82\xCD"
         "\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x90\xE6\x82\xC9\x8D\xB7\x82\xB5\x82\xC4\x82\xAD\x82"
         "\xBE\x82\xB3\x82\xA2"),
    }, /* 28 */
};

/* .data 0x5C1C: texts of the arcade card questions (SMD_SEL_CARD_ALL) [text][language]. */
static const char* const s_card_texts[19][SEL_LANGUAGE_NUM] = {
    {
        "Please set up your F-ZERO LICENSE CARD. ",
        "PLEASE_SET_UP GER",
        "PLEASE_SET_UP FRA",
        "PLEASE_SET_UP SPA",
        "PLEASE_SET_UP ITA",
        "\x83J\x81[\x83h\x82\xCC\x90\xDD\x92\xE8\x82\xF0\x8Ds\x82\xC1\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2",
    }, /* 0 */
    {
        "Do you have a F-ZERO LICENSE CARD?",
        "Q_HAVE_LICENSE GER",
        "Q_HAVE_LICENSE FRA",
        "Q_HAVE_LICENSE SPA",
        "Q_HAVE_LICENSE ITA",
        ("\x82\x65\x81|\x82y\x82\x64\x82q\x82n \x83\x89\x83\x43\x83Z\x83\x93\x83X\x83J\x81[\x83h\x82\xCD\x82\xA8"
         "\x8E\x9D\x82\xBF\x82\xC5\x82\xB7\x82\xA9\x81H"),
    }, /* 1 */
    {
        "If you have the F-ZERO LICENSE CARD. ",
        "HAVE_LICENSE GER",
        "HAVE_LICENSE FRA",
        "HAVE_LICENSE SPA",
        "HAVE_LICENSE ITA",
        "\x83\x89\x83\x43\x83Z\x83\x93\x83X\x83J\x81[\x83h\x82\xF0\x82\xA8\x8E\x9D\x82\xBF\x82\xCC\x95\xFB",
    }, /* 2 */
    {
        "If you don't have the F-ZERO LICENSE CARD. ",
        "DONT_HAVE_LICENSE GER",
        "DONT_HAVE_LICENSE FRA",
        "DONT_HAVE_LICENSE SPA",
        "DONT_HAVE_LICENSE ITA",
        ("\x83\x89\x83\x43\x83Z\x83\x93\x83X\x83J\x81[\x83h\x82\xF0\x82\xA8\x8E\x9D\x82\xBF\x82\xC5\x82\xC8\x82"
         "\xA2\x95\xFB"),
    }, /* 3 */
    {
        "Failed to load. \nPlease remove the card. ",
        "FAILED_LOAD GER",
        "FAILED_LOAD FRA",
        "FAILED_LOAD SPA",
        "FAILED_LOAD ITA",
        ("\x83\x8D\x81[\x83h\x82\xC9\x8E\xB8\x94s\x82\xB5\x82\xDC\x82\xB5\x82\xBD\x81\x42\n"
         "\x83J\x81[\x83h\x82\xF0\x82\xA8\x8E\xE6\x82\xE8\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42"),
    }, /* 4 */
    {
        "Can not use this card. ",
        "CANT_USE_THIS_CARD GER",
        "CANT_USE_THIS_CARD FRA",
        "CANT_USE_THIS_CARD SPA",
        "CANT_USE_THIS_CARD ITA",
        "\x82\xB1\x82\xCC\x83J\x81[\x83h\x82\xCD\x8Eg\x97p\x82\xC5\x82\xAB\x82\xDC\x82\xB9\x82\xF1\x81\x42",
    }, /* 5 */
    {
        "This is not a F-ZERO LICENSE CARD. \nPlease retrieve the card. ",
        "NOT_LICENSE_CARD GER",
        "NOT_LICENSE_CARD FRA",
        "NOT_LICENSE_CARD SPA",
        "NOT_LICENSE_CARD ITA",
        ("\x82\x65\x81|\x82y\x82\x64\x82q\x82n \x83\x89\x83\x43\x83Z\x83\x93\x83X\x83J\x81[\x83h\x82\xC5\x82\xCD"
         "\x82\xA0\x82\xE8\x82\xDC\x82\xB9\x82\xF1\x81\x42\n"
         "\x83J\x81[\x83h\x82\xF0\x82\xA8\x8E\xE6\x82\xE8\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42"),
    }, /* 6 */
    {
        "The data is broken. \nPlease retrieve the card. ",
        "BREAK_CARD GER",
        "BREAK_CARD FRA",
        "BREAK_CARD SPA",
        "BREAK_CARD ITA",
        ("\x83\x66\x81[\x83^\x82\xAA\x89\xF3\x82\xEA\x82\xC4\x82\xA2\x82\xDC\x82\xB7\x81\x42\n"
         "\x83J\x81[\x83h\x82\xF0\x82\xA8\x8E\xE6\x82\xE8\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42"),
    }, /* 7 */
    {
        "The F-ZERO LICENSE CARD has \nexpired and the data is \nalready transferred. \nPlease retrieve the card. ",
        "ALREADY_TRANSFER_CARD GER",
        "ALREADY_TRANSFER_CARD FRA",
        "ALREADY_TRANSFER_CARD SPA",
        "ALREADY_TRANSFER_CARD ITA",
        ("\x8Eg\x97p\x90\xA7\x8C\xC0\x82\xC9\x92\x42\x82\xB5\x81\x41\x83\x66\x81[\x83^\x82\xCC\x88\xF8\x82\xAB\x8C"
         "p\x82\xAC\x82\xE0\n"
         "\x8FI\x97\xB9\x82\xB5\x82\xC4\x82\xA2\x82\xDC\x82\xB7\x81\x42\n"
         "\x83J\x81[\x83h\x82\xF0\x82\xA8\x8E\xE6\x82\xE8\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42"),
    }, /* 8 */
    {
        "The F-ZERO LICENSE CARD can not\nbe used at this time. ",
        "CANT_BE_USED\x09 GER",
        "CANT_BE_USED\x09 FRA",
        "CANT_BE_USED\x09 SPA",
        "CANT_BE_USED\x09 ITA",
        ("\x82\xBD\x82\xBE\x8D\xA1\x81\x41\x82\x65\x81|\x82y\x82\x64\x82q\x82n \x83\x89\x83\x43\x83Z\x83\x93\x83"
         "X\x83J\x81[\x83h\x82\xF0\n"
         "\x8Eg\x97p\x82\xB7\x82\xE9\x82\xB1\x82\xC6\x82\xAA\x82\xC5\x82\xAB\x82\xDC\x82\xB9\x82\xF1\x81\x42"),
    }, /* 9 */
    {
        "Proceed. ",
        "PROCEED\x09 GER",
        "PROCEED\x09 FRA",
        "PROCEED\x09 SPA",
        "PROCEED\x09 ITA",
        "\x90\xE6\x82\xC9\x90i\x82\xDE",
    }, /* 10 */
    {
        "You need %d coin(s) to create. ",
        "NEED_COINS\x09 GER",
        "NEED_COINS\x09 FRA",
        "NEED_COINS\x09 SPA",
        "NEED_COINS\x09 ITA",
        "%d COIN(S)\x95K\x97v\x82\xC5\x82\xB7\x81\x42",
    }, /* 11 */
    {
        "You need %d coin(s) to renew. ",
        "NEED_COINS\x09 GER",
        "NEED_COINS\x09 FRA",
        "NEED_COINS\x09 SPA",
        "NEED_COINS\x09 ITA",
        "%d COIN(S)\x95K\x97v\x82\xC5\x82\xB7\x81\x42",
    }, /* 12 */
    {
        ("Renewing your F-ZERO LICENSE CARD. \n"
         "Your new F-ZERO LICENSE CARD will be issued after the game play. \n"
         "Your ex-F-ZERO LICENSE CARD will not be usable after transfer. \n"
         "Please retrieve your F-ZERO LICENSE CARD. "),
        "RENEW_LICENSE_CARD\x09 GER",
        "RENEW_LICENSE_CARD\x09 FRA",
        "RENEW_LICENSE_CARD\x09 SPA",
        "RENEW_LICENSE_CARD\x09 ITA",
        ("\x83J\x81[\x83h\x82\xCC\x88\xF8\x82\xAB\x8Cp\x82\xAC\x82\xF0\x8Ds\x82\xA2\x82\xDC\x82\xB7\x81\x42\n"
         "\x90V\x82\xB5\x82\xA2\x83J\x81[\x83h\x82\xCD\x83v\x83\x8C\x83\x43\x8FI\x97\xB9\x8C\xE3\x82\xC9\x94r\x8F"
         "o\x82\xB3\x82\xEA\x82\xDC\x82\xB7\x81\x42\n"
         "\x88\xF8\x82\xAB\x8Cp\x82\xAC\x82\xAA\x8FI\x97\xB9\x82\xB5\x82\xBD\x83J\x81[\x83h\x82\xCD\x8Eg\x97p\x82"
         "\xC5\x82\xAB\x82\xC8\x82\xAD\x82\xC8\x82\xE8\x82\xDC\x82\xB7\x81\x42\n"
         "\x83J\x81[\x83h\x82\xF0\x82\xA8\x8E\xE6\x82\xE8\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42"),
    }, /* 13 */
    {
        "Not renewing your F-ZERO LICENSE CARD. \nPlease retrieve your F-ZERO LICENSE CARD. ",
        "NOT_RENEW_LICENSE_CARD\x09 GER",
        "NOT_RENEW_LICENSE_CARD\x09 FRA",
        "NOT_RENEW_LICENSE_CARD\x09 SPA",
        "NOT_RENEW_LICENSE_CARD\x09 ITA",
        ("\x83\x66\x81[\x83^\x82\xCC\x88\xF8\x82\xAB\x8Cp\x82\xAC\x82\xF0\x8Ds\x82\xA2\x82\xDC\x82\xB9\x82\xF1\x81"
         "\x42\n"
         "\x83J\x81[\x83h\x82\xF0\x82\xA8\x8E\xE6\x82\xE8\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42"),
    }, /* 14 */
    {
        ("Your F-ZERO LICENSE CARD has expired. \n"
         "You can transfer your play data by renewing your F-ZERO LICENSE CARD. "),
        "CAN_TRANSFER_CARD\x09 GER",
        "CAN_TRANSFER_CARD\x09 FRA",
        "CAN_TRANSFER_CARD\x09 SPA",
        "CAN_TRANSFER_CARD\x09 ITA",
        ("\x83J\x81[\x83h\x82\xCC\x83\x89\x83\x43\x83Z\x83\x93\x83X\x82\xAA\x90\xD8\x82\xEA\x82\xC4\x82\xA2\x82"
         "\xDC\x82\xB7\x81\x42\n"
         "\x90V\x82\xB5\x82\xA2\x83J\x81[\x83h\x82\xF0\x8D\xEC\x90\xAC\x82\xB7\x82\xEA\x82\xCE\x81\x41\x83v\x83"
         "\x8C\x83\x43\x83\x66\x81[\x83^\x82\xF0\x88\xF8\x82\xAB\x8Cp\x82\xAE\x82\xB1\x82\xC6\x82\xAA\x82\xC5\x82"
         "\xAB\x82\xDC\x82\xB7\x81\x42"),
    }, /* 15 */
    {
        "Create your F-ZERO LICENSE CARD. \nYour new F-ZERO LICENSE CARD will be issued after the game play. ",
        "CREATE_CARD\x09 GER",
        "CREATE_CARD\x09 FRA",
        "CREATE_CARD\x09 SPA",
        "CREATE_CARD\x09 ITA",
        ("\x83J\x81[\x83h\x82\xF0\x8D\xEC\x90\xAC\x82\xB5\x82\xDC\x82\xB7\x81\x42\n"
         "\x90V\x82\xB5\x82\xA2\x83J\x81[\x83h\x82\xCD\x83v\x83\x8C\x83\x43\x8FI\x97\xB9\x8C\xE3\x82\xC9\x94r\x8F"
         "o\x82\xB3\x82\xEA\x82\xDC\x82\xB7\x81\x42"),
    }, /* 16 */
    {
        "Playing without the F-ZERO LICENSE CARD. ",
        "WITHOUT_LICENCE_CARD\x09 GER",
        "WITHOUT_LICENCE_CARD\x09 FRA",
        "WITHOUT_LICENCE_CARD\x09 SPA",
        "WITHOUT_LICENCE_CARD\x09 ITA",
        ("F-ZERO LICENSE CARD\x82\xF0\x8Eg\x82\xED\x82\xB8\x82\xC9\n"
         "\x83v\x83\x8C\x83\x43\x82\xB5\x82\xDC\x82\xB7\x81\x42"),
    }, /* 17 */
    {
        "Playing without the cards. ",
        "WITHOUT_CARD\x09 GER",
        "WITHOUT_CARD\x09 FRA",
        "WITHOUT_CARD\x09 SPA",
        "WITHOUT_CARD\x09 ITA",
        "\x83J\x81[\x83h\x82\xF0\x8Eg\x82\xED\x82\xB8\x82\xC9\x83v\x83\x8C\x83\x43\x82\xB5\x82\xDC\x82\xB7\x81\x42",
    }, /* 18 */
};
/* .data 0x5E24: "Waiting for your opponent's decision." (sel_wait_opponent_disp): [0] Japanese ("taisensha ga
 * sentaku-chuu desu."), [1] English. */
static const char* const s_text_wait_opponent[2] = {
    "\x91\xCE\x90\xED\x8E\xD2\x82\xAA\x91I\x91\xF0\x92\x86\x82\xC5\x82\xB7\x81\x42",
    "Waiting for your opponent's decision.",
};
/* Strings of the displays (.data 0x5E2C-0x5F2F; the other strings of these objects belong to later parts of
 * this file). */
static const char s_fmt_text_line[] = "%s\n"; /* .data 0x5E2C */
/* .data 0x5E4C: "ni kettei shimashita" (has been decided) */
static const char s_text_course_decided[] = "\x82\xC9\x8C\x88\x92\xE8\x82\xB5\x82\xDC\x82\xB5\x82\xBD";
static const char s_text_locked[] = "???";         /* .data 0x5E5C */
static const char s_fmt_memcard[] = "MemCard%d\n"; /* .data 0x5E60 */
static const char s_text_locked_mark[] = "?";      /* .data 0x5EBC */
/* .data 0x5EC0: "mashin jouhou wo tsuushin shiteimasu." (receiving the machine data) */
static const char s_text_com_jp[] =
    "\x83\x7D\x83\x56\x83\x93\x8F\xEE\x95\xF1\x82\xF0\x92\xCA\x90\x4D\x82\xB5\x82\xC4\x82\xA2\x82\xDC\x82\xB7\x81\x42";
static const char s_text_com[] = "Now receiving players' data."; /* .data 0x5EE0 */
/* .data 0x5F00: "shibaraku omachi kudasai." (please wait a moment) */
static const char s_text_wait_jp[] =
    "\x82\xB5\x82\xCE\x82\xE7\x82\xAD\x82\xA8\x82\xDC\x82\xBF\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42";
static const char s_text_wait[] = "Wait a Moment..."; /* .data 0x5F1C */
/* .data 0x5FD8: "nan'ido:" (difficulty) */
static const char s_text_difficulty_jp[] = "\x93\xEF\x88\xD5\x93\x78\x81\x46";
/* .data 0x5FF0: a star */
static const char s_text_star[] = "\x81\x9A";
/* .data 0x6008: "Antonio Bababa", the name of the sample rows of sel_ax_sample_rows_disp */
static const char s_text_sample_name[] = "\x83\x41\x83\x93\x83\x67\x83\x6A\x83\x49\x82\xCE\x82\xCE\x82\xCE";
static const char s_text_no_data[] = "NO DATA"; /* .data 0x60B0 */
/* .data 0x60B8: "irohanihoheto", a placeholder pilot name of sel_ax_ghost_info_disp */
static const char s_text_sample_ghost_name[] = "\x82\xA2\x82\xEB\x82\xCD\x82\xC9\x82\xD9\x82\xD6\x82\xC6\x82\xBF";
/* .data 0x60CC: "Z-kyuu" (class Z), a placeholder */
static const char s_text_sample_class[] = "Z\x8B\x89";
/* .data 0x60D0: "soukou kaisuu %d kai" (number of runs) */
static const char s_fmt_runs_jp[] = "\x91\x96\x8D\x73\x89\xF1\x90\x94 %d\x89\xF1";

/* .data 0x21F8: the names of the six arcade courses (in the order of ax_course_index) per language, shown
 * by the challenger panels (sel_challenger_panel_disp). */
static const char* const s_ax_course_names[SEL_ENTRY_COURSE_NUM][SEL_LANGUAGE_NUM] = {
    {"MUTE CITY", "", "", "", "", "MUTE CITY"},
    {"AEROPOLIS", "", "", "", "", "AEROPOLIS"},
    {"OUTER SPACE", "", "", "", "", "OUTER SPACE"},
    {"PORT TOWN", "", "", "", "", "PORT TOWN"},
    {"LIGHTNING", "", "", "", "", "LIGHTNING"},
    {"GREEN PLANT", "", "", "", "", "GREEN PLANT"},
};

/* Texts of the arcade link and card screens per language (English, German, French, Spanish, Italian,
 * Japanese). Most of them only exist in English and Japanese: the other entries are NULL (or ""). */
/* .data 0x62DC: "Taisensha wo matte imasu." */
static const char* const s_text_waiting_challenger[SEL_LANGUAGE_NUM] = {
    "Waiting for a new challenger", "", "", "", "",
    "\x91\xCE\x90\xED\x8E\xD2\x82\xF0\x91\xD2\x82\xC1\x82\xC4\x82\xA2\x82\xDC\x82\xB7\x81\x42",
};
/* .data 0x6328: "Jumbo Fujita", the name of the sample entries of the challenger screens (sel_challenger_disp) */
static const char s_text_sample_entry_name[] = "\x83W\x83\x83\x83\x93\x83{\x82\xD3\x82\xB6\x82\xBD";
/* .data 0x6338: "PILOT RANK" */
static const char* const s_text_pilot_rank[SEL_LANGUAGE_NUM] = {"PILOT RANK", NULL, NULL, NULL, NULL, "PILOT RANK"};
/* .data 0x639C: "soukou kaisuu" (races run) */
static const char* const s_text_participating[SEL_LANGUAGE_NUM] = {
    "Participating", NULL, NULL, NULL, NULL, "\x91\x96\x8Ds\x89\xF1\x90\x94",
};
/* .data 0x63D0: "saikou jun'i" (best place) */
static const char* const s_text_best_result[SEL_LANGUAGE_NUM] = {
    "Best Result ", NULL, NULL, NULL, NULL, "\x8D\xC5\x8D\x82\x8F\x87\x88\xCA",
};
/* .data 0x6400: "1i no kaisuu" (times first) */
static const char* const s_text_first_place[SEL_LANGUAGE_NUM] = {
    "1st Place", NULL, NULL, NULL, NULL, "1\x88\xCA\x82\xCC\x89\xF1\x90\x94",
};
/* .data 0x642C: "shouritsu" (winning rate) */
static const char* const s_text_winning_rate[SEL_LANGUAGE_NUM] = {
    "Winning %", NULL, NULL, NULL, NULL, "\x8F\x9F\x97\xA6",
};
/* .data 0x649C / 0x64D8: "kai" (times) */
static const char* const s_text_times[SEL_LANGUAGE_NUM] = {"Time", NULL, NULL, NULL, NULL, "\x89\xF1"};
static const char* const s_text_times_2[SEL_LANGUAGE_NUM] = {"Time", NULL, NULL, NULL, NULL, "\x89\xF1"};
/* .data 0x64C0: "i" (place) */
static const char* const s_text_place[SEL_LANGUAGE_NUM] = {" Place", NULL, NULL, NULL, NULL, "\x88\xCA"};
/* .data 0x64F4 */
static const char* const s_text_percent[SEL_LANGUAGE_NUM] = {"%", NULL, NULL, NULL, NULL, "%"};
/* .data 0x6518 */
static const char* const s_text_no_entry[SEL_LANGUAGE_NUM] = {"NO ENTRY", NULL, NULL, NULL, NULL, "NO ENTRY"};
/* .data 0x653C */
static const char* const s_text_player_no_card[SEL_LANGUAGE_NUM] = {
    "%dP NO CARD", NULL, NULL, NULL, NULL, "%dP NO CARD",
};
/* .data 0x65BC: "... purei-chuu desu. kono re-su ni wa sanka dekimasen." */
static const char* const s_text_cannot_join[SEL_LANGUAGE_NUM] = {
    "No.%d\n\n is playing.\nYou can not join this race.",
    NULL,
    NULL,
    NULL,
    NULL,
    ("No.%d\n\n\x83v\x83\x8C\x83\x43\x92\x86\x82\xC5\x82\xB7\x81\x42"
     "\n\x82\xB1\x82\xCC\x83\x8C\x81[\x83X\x82\xC9\x82\xCD\x8EQ\x89\xC1\x82\xC5\x82\xAB\x82\xDC\x82\xB9\x82\xF1\x81\x42"),
};
/* .data 0x65E4 */
static const char* const s_text_no_card[SEL_LANGUAGE_NUM] = {
    "No.%d\n\nNO CARD", NULL, NULL, NULL, NULL, "No.%d\n\nNO CARD",
};
/* .data 0x663C: "... entori- uketsuke-chuu desu." (taking entries) */
static const char* const s_text_waiting_challengers[SEL_LANGUAGE_NUM] = {
    "No.%d\n\nWaiting for challengers.",
    NULL,
    NULL,
    NULL,
    NULL,
    "No.%d\n\n\x83G\x83\x93\x83g\x83\x8A\x81[\x8E\xF3\x95t\x92\x86\x82\xC5\x82\xB7\x81\x42",
};
/* .data 0x668C: "... mo-do sentaku-chuu desu." */
static const char* const s_text_selecting_mode[SEL_LANGUAGE_NUM] = {
    "No.%d\n\nSelecting a mode.",
    NULL,
    NULL,
    NULL,
    NULL,
    "No.%d\n\n\x83\x82\x81[\x83h\x91I\x91\xF0\x92\x86\x82\xC5\x82\xB7\x81\x42",
};
/* .data 0x66AC (0x66C4 holds a second copy no code reads) */
static const char* const s_text_entry_number[SEL_LANGUAGE_NUM] = {
    "No.%d\n\n", NULL, NULL, NULL, NULL, "No.%d\n\n",
};
/* .data 0x66E8: "re-su sanka" (race entries) */
static const char* const s_text_race_entries[SEL_LANGUAGE_NUM] = {
    "Participating", NULL, NULL, NULL, NULL, "\x83\x8C\x81[\x83X\x8EQ\x89\xC1",
};
/* .data 0x6700: "Horikoshi Noriko", a placeholder pilot name of the ghost list rows (sel_ax_entry_row_disp) */
static const char s_text_sample_row_name[] = "\x82\xD9\x82\xE8\x82\xB1\x82\xB5 \x83m\x83\x8A\x82\xB1";
/* .data 0x6710: "aromaterapi- A-kyuu raisensu" (aromatherapy class A licence), a placeholder rank */
static const char s_text_sample_row_rank[] =
    "\x83\x41\x83\x8D\x83}\x83\x65\x83\x89\x83s\x81[\x82`\x8B\x89\x83\x89\x83\x43\x83Z\x83\x93\x83X";
/* .data 0x6764: "totemo anrakki- raisensu" (very unlucky licence), a placeholder rank */
static const char s_text_sample_entry_rank[] =
    "\x82\xC6\x82\xC4\x82\xE0\x82\xA0\x82\xF1\x82\xE7\x82\xC1\x82\xAB\x81[\x83\x89\x83\x43\x83Z\x83\x93\x83X";

/* .rodata 0x94: the mode menu's next item for each item (SelStepCursor.cursor) and direction
 * (SEL_DIR_*), -1: none. */
static const s16 s_mode_menu_moves[12][8] = {
    {-1, 4, 1, 2, -1, 3, -1, 7},      {-1, 3, -1, 0, -1, -1, -1, 4},   {-1, 7, 0, -1, -1, 4, -1, -1},
    {1, 5, -1, 4, -1, -1, 0, 6},      {0, 6, 3, 7, 1, 5, 2, 8},        {3, -1, -1, 6, -1, -1, 4, -1},
    {4, -1, 5, 8, 3, -1, 7, -1},      {2, 8, 4, -1, 0, 6, -1, -1},     {7, -1, 6, -1, 4, -1, -1, -1},
    {-1, -1, -1, 10, -1, -1, -1, -1}, {-1, -1, 9, -1, -1, -1, -1, -1}, {-1, -1, -1, -1, -1, -1, -1, -1},
};

/* .rodata 0x158: the banner image of each venue (g_bg_venue_group) on the arcade course menu
 * (sel_course_disp). The pool after it (.rodata 0x190-0x5EF) holds the float constants of the displays. */
static const u32 s_venue_banner_ids[14] = {
    0,
    BITMAP_ID(0xB5, 0x00),
    BITMAP_ID(0xB6, 0x00),
    BITMAP_ID(0xAD, 0x00),
    BITMAP_ID(0xB3, 0x00),
    BITMAP_ID(0xB8, 0x00),
    BITMAP_ID(0xB2, 0x00),
    BITMAP_ID(0xB1, 0x00),
    BITMAP_ID(0xAE, 0x00),
    BITMAP_ID(0xB4, 0x00),
    BITMAP_ID(0xB9, 0x00),
    BITMAP_ID(0xB0, 0x00),
    BITMAP_ID(0xAF, 0x00),
    BITMAP_ID(0xB7, 0x00),
};

/* .rodata 0x994: the camera of each pilot model (0..40) in the arcade pilot view (sel_pilot_model_ax_draw, which
 * copies the table to the stack). */
static const SelPilotCam s_pilot_cams[41] = {
    {16, {0, 0}, 0.56f, 0.89f, 0.02f, 0.88f},
    {15, {0, 0}, 0.47f, 0.81f, 0.01f, 0.81f},
    {19, {0, 0}, 0.48f, 0.91f, 0.0f, 0.84f},
    {23, {0, 0}, 0.49f, 0.9f, -0.01f, 0.84f},
    {17, {0, 0}, 0.52f, 0.88f, 0.01f, 0.84f},
    {36, {0, 0}, 0.57f, 0.86f, 0.01f, 0.85f},
    {13, {0, 0}, 0.47f, 0.87f, 0.01f, 0.84f},
    {24, {0, 0}, 0.57f, 1.07f, -0.01f, 0.89f},
    {23, {0, 0}, 0.64f, 0.89f, 0.02f, 0.79f},
    {5, {0, 0}, 0.47f, 0.88f, 0.01f, 0.83f},
    {17, {0, 0}, 0.63f, 0.89f, 0.06f, 0.79f},
    {11, {0, 0}, 0.44f, 0.75f, 0.0f, 0.85f},
    {22, {0, 0}, 0.44f, 0.88f, 0.01f, 0.84f},
    {18, {0, 0}, 0.48f, 0.85f, 0.01f, 0.85f},
    {29, {0, 0}, 0.68f, 0.96f, 0.03f, 0.81f},
    {0, {0, 0}, 0.37f, 1.0f, 0.03f, 0.86f},
    {11, {0, 0}, 0.5f, 0.87f, 0.01f, 0.84f},
    {20, {0, 0}, 0.43f, 0.9f, 0.04f, 0.83f},
    {15, {0, 0}, 0.63f, 0.86f, 0.0f, 0.87f},
    {3, {0, 0}, 0.52f, 0.79f, 0.01f, 0.85f},
    {5, {0, 0}, 0.5f, 0.85f, 0.01f, 0.86f},
    {21, {0, 0}, 0.58f, 0.76f, 0.01f, 0.84f},
    {8, {0, 0}, 0.45f, 0.89f, 0.03f, 0.86f},
    {30, {0, 0}, 0.49f, 0.92f, 0.01f, 0.85f},
    {0, {0, 0}, 0.44f, 0.88f, 0.01f, 0.86f},
    {22, {0, 0}, 0.43f, 0.89f, 0.0f, 0.8f},
    {16, {0, 0}, 0.52f, 0.69f, 0.02f, 0.85f},
    {6, {0, 0}, 0.47f, 0.75f, -0.01f, 0.85f},
    {25, {0, 0}, 0.59f, 0.84f, 0.03f, 0.82f},
    {5, {0, 0}, 0.51f, 0.86f, 0.0f, 0.84f},
    {4, {0, 0}, 0.47f, 0.95f, 0.01f, 0.82f},
    {16, {0, 0}, 0.66f, 0.99f, 0.04f, 0.88f},
    {11, {0, 0}, 0.45f, 0.89f, 0.01f, 0.84f},
    {6, {0, 0}, 0.7f, 1.29f, -0.01f, 0.85f},
    {3, {0, 0}, 0.47f, 0.87f, 0.01f, 0.91f},
    {8, {0, 0}, 0.48f, 0.92f, 0.0f, 0.84f},
    {6, {0, 0}, 0.44f, 0.83f, 0.0f, 0.79f},
    {7, {0, 0}, 0.41f, 0.97f, 0.01f, 0.82f},
    {17, {0, 0}, 0.73f, 0.89f, 0.03f, 0.81f},
    {0, {0, 0}, 0.96f, 0.87f, 0.02f, 0.85f},
    {5, {0, 0}, 0.46f, 0.82f, -0.02f, 0.85f},
};

/* Strings of the lines of the card data screen (.data 0x60FC-0x627F; s_magcard_info_lines). */
static const char s_info_name[] = "NAME";                           /* .data 0x60FC */
static const char s_info_issue_date[] = "Issue Date";               /* .data 0x6104 */
static const char s_info_fmt_date[] = "%02d/%02d/%02d %02d:%02d";   /* .data 0x6110 */
/* .data 0x612C: "sakuseibi" (date made) */
static const char s_info_issue_date_jp[] = "\x8D\xEC\x90\xAC\x93\xFA";
/* .data 0x6134 */
static const char s_info_renewal[] = "Need Renewal after";
/* .data 0x6150: "LICENSE koushin made" (until the licence renewal) */
static const char s_info_renewal_jp[] = "LICENSE\x8DX\x90V\x82\xDC\x82\xC5";
/* .data 0x6160: "%d kai" (%d times) */
static const char s_info_fmt_times_jp[] = "%d\x89\xF1";
/* .data 0x6168 */
static const char s_info_played[] = "Played for";
/* .data 0x617C: "purei kaisuu" (times played) */
static const char s_info_played_jp[] = "\x83v\x83\x8C\x83\x43\x89\xF1\x90\x94";
/* .data 0x6188 */
static const char s_info_pilot_rank[] = "PILOT RANK";
/* .data 0x6194 */
static const char s_info_pilot_point[] = "PILOT POINT";
/* .data 0x61A8 */
static const char s_info_pilot_points[] = "PILOT POINTS";
/* .data 0x61C0 */
static const char s_info_parts_points[] = "More points to get the parts";
/* .data 0x61E0 */
static const char s_info_parts_ready[] = "You can get the parts.";
/* .data 0x61F8: "pa-tsu getto" (parts get) */
static const char s_info_parts_get_jp[] = "\x83p\x81[\x83\x63\x83Q\x83\x62\x83g";
/* .data 0x6208: "ba-tsu getto kanou desu" (sic: the parts can be got) */
static const char s_info_parts_ready_jp[] = "\x83o\x81[\x83\x63\x83Q\x83\x62\x83g\x89\xC2\x94\\\x82\xC5\x82\xB7";
/* .data 0x6220: "pa-tsu getto made ato" (left until the parts) */
static const char s_info_parts_points_jp[] = "\x83p\x81[\x83\x63\x83Q\x83\x62\x83g\x82\xDC\x82\xC5 \x82\xA0\x82\xC6";
/* .data 0x6238 */
static const char s_info_rivals[] = "Number of Rivals You've Destroyed";
/* .data 0x625C: "sougekihasuu" (total destroyed) */
static const char s_info_rivals_jp[] = "\x91\x8D\x8C\x82\x94j\x90\x94";
/* .data 0x6268: "%d dai" (%d machines) */
static const char s_info_fmt_machines_jp[] = "%d\x91\xE4";
/* .data 0x6280: "saba no misoni age" (a dish), the sample name of the card data screen */
static const char s_info_sample_name[] = "\x82\xB3\x82\xCE\x82\xCC\x82\xDD\x82\xBB\x82\xC9\x82\xA0\x82\xB0";
/* .data 0x6294: "kare- nanban R" (a dish), the sample pilot rank of the card data screen */
static const char s_info_sample_rank[] = "\x83J\x83\x8C\x81[\x82\xC8\x82\xF1\x82\xCE\x82\xF1R";

/* .rodata 0xD04: the lines of the card data screen [line][language] (sel_magcard_data_disp, which copies the table to
 * the stack and draws the lines 0, 1, 11, 12, 4, 6, 9 and 10 with sample values). */
static const SelInfoLine s_magcard_info_lines[13][SEL_LANGUAGE_NUM] = {
    {
        {160.0f, s_info_name, "%s"},
        {160.0f, s_info_name, "%s"},
        {160.0f, s_info_name, "%s"},
        {160.0f, s_info_name, "%s"},
        {160.0f, s_info_name, "%s"},
        {160.0f, s_info_name, "%s"},
    }, /* 0 */
    {
        {132.0f, s_info_issue_date, s_info_fmt_date},
        {132.0f, s_info_issue_date, s_info_fmt_date},
        {132.0f, s_info_issue_date, s_info_fmt_date},
        {132.0f, s_info_issue_date, s_info_fmt_date},
        {132.0f, s_info_issue_date, s_info_fmt_date},
        {160.0f, s_info_issue_date_jp, s_info_fmt_date},
    }, /* 1 */
    {
        {82.0f, s_info_renewal, "%dPlay"},
        {82.0f, s_info_renewal, "%dPlay"},
        {82.0f, s_info_renewal, "%dPlay"},
        {82.0f, s_info_renewal, "%dPlay"},
        {82.0f, s_info_renewal, "%dPlay"},
        {106.0f, s_info_renewal_jp, s_info_fmt_times_jp},
    }, /* 2 */
    {
        {132.0f, s_info_played, "%dTime"},
        {132.0f, s_info_played, "%dTime"},
        {132.0f, s_info_played, "%dTime"},
        {132.0f, s_info_played, "%dTime"},
        {132.0f, s_info_played, "%dTime"},
        {138.0f, s_info_played_jp, s_info_fmt_times_jp},
    }, /* 3 */
    {
        {126.0f, s_info_pilot_rank, "%s"},
        {126.0f, s_info_pilot_rank, "%s"},
        {126.0f, s_info_pilot_rank, "%s"},
        {126.0f, s_info_pilot_rank, "%s"},
        {126.0f, s_info_pilot_rank, "%s"},
        {126.0f, s_info_pilot_rank, "%s"},
    }, /* 4 */
    {
        {124.0f, s_info_pilot_point, "%dpt"},
        {124.0f, s_info_pilot_point, "%dpt"},
        {124.0f, s_info_pilot_point, "%dpt"},
        {124.0f, s_info_pilot_point, "%dpt"},
        {124.0f, s_info_pilot_point, "%dpt"},
        {124.0f, s_info_pilot_point, "%dpt"},
    }, /* 5 */
    {
        {116.0f, s_info_pilot_points, "%dpts"},
        {116.0f, s_info_pilot_points, "%dpts"},
        {116.0f, s_info_pilot_points, "%dpts"},
        {116.0f, s_info_pilot_points, "%dpts"},
        {116.0f, s_info_pilot_points, "%dpts"},
        {116.0f, s_info_pilot_points, "%dpts"},
    }, /* 6 */
    {
        {32.0f, s_info_parts_points, s_info_parts_ready},
        {32.0f, s_info_parts_points, s_info_parts_ready},
        {32.0f, s_info_parts_points, s_info_parts_ready},
        {32.0f, s_info_parts_points, s_info_parts_ready},
        {32.0f, s_info_parts_points, s_info_parts_ready},
        {128.0f, s_info_parts_get_jp, s_info_parts_ready_jp},
    }, /* 7 */
    {
        {32.0f, s_info_parts_points, "%dpt"},
        {32.0f, s_info_parts_points, "%dpt"},
        {32.0f, s_info_parts_points, "%dpt"},
        {32.0f, s_info_parts_points, "%dpt"},
        {32.0f, s_info_parts_points, "%dpt"},
        {86.0f, s_info_parts_points_jp, "%dpt"},
    }, /* 8 */
    {
        {32.0f, s_info_parts_points, "%dpts"},
        {32.0f, s_info_parts_points, "%dpts"},
        {32.0f, s_info_parts_points, "%dpts"},
        {32.0f, s_info_parts_points, "%dpts"},
        {32.0f, s_info_parts_points, "%dpts"},
        {86.0f, s_info_parts_points_jp, "%dpts"},
    }, /* 9 */
    {
        {0.0f, s_info_rivals, "%d"},
        {0.0f, s_info_rivals, "%d"},
        {0.0f, s_info_rivals, "%d"},
        {0.0f, s_info_rivals, "%d"},
        {0.0f, s_info_rivals, "%d"},
        {148.0f, s_info_rivals_jp, s_info_fmt_machines_jp},
    }, /* 10 */
    {
        {82.0f, s_info_renewal, "%dPlays"},
        {82.0f, s_info_renewal, "%dPlays"},
        {82.0f, s_info_renewal, "%dPlays"},
        {82.0f, s_info_renewal, "%dPlays"},
        {82.0f, s_info_renewal, "%dPlays"},
        {106.0f, s_info_renewal_jp, s_info_fmt_times_jp},
    }, /* 11 */
    {
        {132.0f, s_info_played, "%dTimes"},
        {132.0f, s_info_played, "%dTimes"},
        {132.0f, s_info_played, "%dTimes"},
        {132.0f, s_info_played, "%dTimes"},
        {132.0f, s_info_played, "%dTimes"},
        {138.0f, s_info_played_jp, s_info_fmt_times_jp},
    }, /* 12 */
};

/* port: a copy of archive.c's static table of the waiting motions (main_rel .data 0x407BC), which the
 * original passes to sel_play_wait_motion from sel_machine_map_update (with a count of 4; the function
 * indexes only the first 3 entries then). */
static const char* s_wait_motion_names[3] = {"SEL_WAIT", "SEL_WAIT_01", "SEL_WAIT_02"};

/* ---------------------------------------------------------------------------------------------- */
/* Data (.bss)                                                                                    */
/* ---------------------------------------------------------------------------------------------- */

/* .bss 0x0: the light registry's buffer (light_init; "LightMain" task). */
static void* s_light_buf;
/* .bss 0x4: the scene work records (also g_race_setup.scene_work). */
static SelSceneWork* s_scene_work;
/* .bss 0x8 / 0xA: the memory card slots with a card (sel_memcard_slots), last seen / changed. */
static s16 s_memcard_slots;
static s16 s_memcard_slots_change;
/* .bss 0xC: the request that frees s_load_buffer was queued. */
static s8 s_load_buffer_free_queued;
/* .bss 0x10: the size of SEL_VEHICLE_ARC rounded up to 32 bytes (its room at the end of ARAM). */
static u32 s_vehicle_arc_size;
/* .bss 0x14: the scene to go to once the fade-out has ended, -1: none. */
static s32 s_next_submode;
/* .bss 0x18 / 0x1A / 0x1C */
s16 g_sel_car_map_cols;
s16 g_sel_car_map_rows;
SelCarMap g_sel_car_map;
/* .bss 0x3C0: the custom machines of the machine map (SEL_CUSTOM_NUM). */
static CustomMachine s_custom_machines[SEL_CUSTOM_NUM];
/* .bss 0x49380: the display models of the machines (SEL_MACHINE_NUM, allocated by sel_prolog). */
static SelMachineModel* s_machine_models;
/* .bss 0x49384 / 0x49388: the module's two event lists. */
static EventList* s_tasks;
static EventList* s_tasks2;
/* .bss 0x4938C: frames of the fades between the scenes. */
static s16 s_fade_frames;
/* .bss 0x4938E: the pilots shown (car_pilot_count_shown), at most 30: the most racers with
 * RACE_SETUP_FLAG_EXISTING_ONLY. */
static s8 s_max_racers;
/* .bss 0x4938F / 0x49390: the custom machines of memory card slot A / B are loaded. */
static u8 s_custom_card_a;
static u8 s_custom_card_b;
/* .bss 0x493A0: the displays of the custom machines (SelMachineSetup.disp). */
static SelMachineDisp s_custom_disp[SEL_CUSTOM_NUM];
/* .bss 0x4EEC0: the displays of the players' machines. */
static SelMachineDisp s_player_disp[PAD_MAX_CONTROLLERS];
/* .bss 0x51740: the event id of the display task of the scene, -1: none. */
static s32 s_disp_task;
/* .bss 0x51744: frames since the display started; the scenes reset it, but no code of the module reads it (port:
 * volatile only to mark it as written and never read on purpose). */
static volatile s32 s_disp_frames;
/* .bss 0x51748: the course menu went back to the mode menu from its first step (sel_course_exit
 * then forgets the race kind). */
static s32 s_course_back;
/* .bss 0x5174C: the course menu of Grand Prix / Time Attack: 1 decided, -1 went back. */
static s16 s_course_confirm;
/* .bss 0x5174E: frames until the course menu goes on to the machine map after a course was chosen
 * (180); the course music starts at 170. */
static u16 s_course_wait;
/* .bss 0x51750 / 0x51752: count down to 1 on the course menu (20 / 60 frames). */
static u8 s_course_timer_a;
static u16 s_course_timer_b;
/* .bss 0x51754: the alternative course music may still be unlocked. */
static u8 s_course_bgm_alt_ok;
/* .bss 0x51758 / 0x51768: the task ids of the machine set-up (sel_machine_setup_*). */
static s32 s_car_task_ids[PAD_MAX_CONTROLLERS];
static s32 s_rob_task_ids[PAD_MAX_CONTROLLERS][SEL_VARIANT_NUM];
/* .bss 0x51788 / 0x517EC / 0x5197C: the views of the machine screens. */
static CarView s_views_one[1];
static CarView s_views[PAD_MAX_CONTROLLERS];
static CarView s_views2[PAD_MAX_CONTROLLERS];
/* .bss 0x51B0C: the machine map toggles g_sel_map_full when its scene changes (1), -1: not. */
static s32 s_map_toggle;
/* .bss 0x51B10: frames the machine map waits before it goes on by itself. */
static s32 s_machine_wait;
/* .bss 0x51B14: the machine set-up of the race settings. */
static SelMachineSetup s_machine_setup;
/* .bss 0x51B7C / 0x52EFC: its cars and extra models. */
static SelCar s_cars[PAD_MAX_CONTROLLERS];
static SelRob s_robs[PAD_MAX_CONTROLLERS];
/* .bss 0x555FC: SMD_SEL_MAGCARD_DATA runs its two steps (1, always set by its init), else one. */
static s32 s_magcard_data_two_steps;
/* .bss 0x55600 / 0x55601: SMD_SEL_CHALLENGER_STANDBY: frames left of its wait (from 180) and the
 * set-up timer has run out. */
static u8 s_standby_wait;
static u8 s_standby_timeout;
/* .bss 0x55604: the argument of the task "memcard_load_calc" (sel_memcard_load_calc does not read it). */
static s32 s_card_load_arg;
/* .bss 0x55608: the row (0 / 1) of the option menu of Time Attack (sel_mode_time_attack_menu). */
static s16 s_time_attack_row;
/* .bss 0x5560C: per controller; sel_machine_map_update plays the waiting motions in the arcade link
 * while its state is SEL_LINK_LIVE. Nothing in this module writes it. */
static SelPadLink s_pad_link[PAD_MAX_CONTROLLERS];
/* .bss 0x5565C: SMD_SEL_CUST_LOAD: the buffer the garage file of a memory card is loaded into
 * (SEL_CUSTOM_PER_CARD machines, custom_memcard.c fills it). */
static CustomMachine* s_cust_load_buf;
/* .bss 0x55660: SMD_SEL_CUST_LOAD: a garage file was requested (its load is awaited). */
static s32 s_cust_load_requested;
/* .bss 0x55664: the step of the task "memcard_load_calc" (SEL_CARD_LOAD_*). */
static u32 s_card_load_state;
/* .bss 0x55668: memcard_is_done after the game data was loaded by "memcard_load_calc" (sel_card_load_result). */
static s32 s_card_load_result;
/* .bss 0x5566C: "memcard_load_calc" requested the game data (sel_card_game_load_requested). */
static u8 s_card_game_load_requested;
/* .bss 0x55670: 0x80000000 >> player for the memory card scenes (sel_card_mark); sel_card_next_scene picks the next
 * scene from it. The rest of the 0x10-byte object is not used. */
static u32 s_card_mask;
/* .bss 0x55680: the custom machines are being reloaded (SMD_SEL_CUST_LOAD): their models are not drawn on
 * the machine map (sel_custom_hide sets it, sel_custom_show clears it). */
static u8 s_custom_hidden;
/* .bss 0x55684 / 0x55688: the lever of the arcade mode menu: frames left of its wobble, and the
 * RaceSetup.player_frame of the arcade player last seen. */
static s32 s_ax_lever_wobble;
static s32 s_ax_lever_stamp;
/* .bss 0x5568C: the course whose banner the arcade course menu shows. */
static u8 s_course_banner;
/* .bss 0x55690 / 0x55698: the scale and the offset (x, y) the machine map is drawn with (the scale is set
 * to 1 by the display tasks, the offset stays 0). */
static f32 s_map_scale[2];
static f32 s_map_offset[2];
/* .bss 0x556A0: a random amount sel_noise_vertex_func sets every third frame (nothing reads it). dtk puts
 * it, s_noise_tex and s_noise_tex_obj into the object of s_map_offset (0x448 bytes).
 * port: volatile only to mark it as written and never read on purpose. */
static volatile f32 s_noise_amount;
/* .bss 0x556C0 / 0x55AC0: the 4x128 GX_TF_IA8 offset texture of sel_noise_vertex_func (32-byte aligned on
 * the console; port: the alignment does not matter natively) and its texture object. */
static u16 s_noise_tex[4 * 128];
static GXTexObj s_noise_tex_obj;
/* .bss 0x55AE0: the side arrow of the last direction a player pressed (sel_side_arrows_disp): 0 right,
 * 1 left. */
static s16 s_arrow_side;
/* .bss 0x55AE4: the scissor rectangles of the panel shutters of the race settings, per panel
 * (sel_machine_panel_shutters_disp, sel_panel_shutter_vertex_func). */
static SelScissor s_shutter_rects[PAD_MAX_CONTROLLERS];
/* .bss 0x55B04: the same for the name plate shutters (sel_panel_plate_vertex_func). dtk puts the next three variables
 * into its object (0x2C bytes). */
static SelScissor s_plate_rects[PAD_MAX_CONTROLLERS];
/* .bss 0x55B24 / 0x55B28: the screen kind of the card questions (sel_card_all_kind) and the one before it. */
static s32 s_card_kind;
static s32 s_card_prev_kind;
/* .bss 0x55B2C: frames left of the change of the card screen (10 .. 0). */
static s32 s_card_fade;
/* .bss 0x55B30: the memory card bar of the card screens (sel_memcard_bar_disp) saw a loaded card (1) or no card (0);
 * nothing reads it (port: volatile only to mark it as written and never read on purpose). */
static volatile s32 s_memcard_bar_loaded;
/* .bss 0x55B34: the challenger standby drew its timer (sel_challenger_timer_disp); nothing reads it (port: volatile only to
 * mark it as written and never read on purpose; the dtk object is 8
 * bytes). */
static volatile s32 s_standby_timer_shown;
/* .bss 0x55B3C: how far the names of SMD_SEL_START_YOUR_ENGINE are still shifted (200 .. 0, sel_engine_disp); the
 * rest of the 0x19C-byte dtk object is not referenced. */
static f32 s_engine_text_shift;
/* .bss 0x55CE0 */
u8 g_sel_record_course;

/* ---------------------------------------------------------------------------------------------- */
/* Helpers (inlined by the original)                                                              */
/* ---------------------------------------------------------------------------------------------- */

/* The work records of the scenes. Some fields of the first record are used by every scene. */
static inline SelSceneWork* sel_scene_base(void) { return (SelSceneWork*)g_race_setup.scene_work; }

/* The work record of a scene of the module (SMD_SEL_MODE .. SMD_SEL_START_YOUR_ENGINE): record submode -
 * SEL_SCENE_FIRST of g_race_setup.scene_work. Every caller passes g_game_submode, the scene that runs. */
static inline SelSceneWork* sel_scene_work(s16 submode) {
    return &((SelSceneWork*)g_race_setup.scene_work)[(s16)(submode - SEL_SCENE_FIRST)];
}

/* TRUE while a scene must not react: the transition counter runs (unless it allows it) or the
 * screen fades. */
static inline BOOL sel_scene_busy(void) {
    if (s_next_submode == -1) {
        /* the original calls it and ignores the result */
        fade_is_active();
    }
    if ((g_race_setup.trans.flags & RACE_SETUP_TRANS_ACTIVE) &&
        !(g_race_setup.trans.flags & RACE_SETUP_TRANS_NO_HOLD) &&
        !(g_race_setup.flags & RACE_SETUP_FLAG_NO_TRANS_HOLD)) {
        return TRUE;
    }
    return fade_is_active() ? TRUE : FALSE;
}

/* Ends the display task of the scene. */
static inline void sel_disp_kill(void) {
    if (s_disp_task != -1) {
        event_set_list(s_tasks2);
        event_kill(s_disp_task);
        s_disp_task = -1;
    }
}

/* Starts the display task of a scene and fades in. */
static inline void sel_disp_start(const char* name, EventFunc func) {
    event_set_list(s_tasks2);
    s_disp_task = event_add(name, func, NULL, SEL_DISP_LEVEL);
    fade_start(1, (u8)s_fade_frames, s_tasks2);
    s_disp_frames = 0;
}

/* Fades out (the scene changes to s_next_submode afterwards). */
static inline void sel_fade_out(void) {
    fade_start(0, (u8)s_fade_frames, s_tasks2);
    s_disp_frames = 0;
}

/* Reads A (+1) and B (-1) of every connected controller that may take part (cancel_mask) and reports
 * them with sel_set_player_event(player, event, 1 / 0). Returns the sum. */
static s16 sel_read_decide(s32 event, s32 mode) {
    s16 decide = 0;
    s16 i;

    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        if (g_pad_status_raw[i].err == PAD_ERR_NO_CONTROLLER) {
            continue;
        }
        if (!(g_race_setup.cancel_mask & (0x80000000u >> i))) {
            continue;
        }
        if (g_pad_buttons[i].pressed & PAD_BUTTON_B) {
            decide--;
        }
        if (mode & SEL_DECIDE_TIMEOUT) {
            if ((g_pad_buttons[i].pressed & PAD_BUTTON_A) || sel_timer_is_off()) {
                decide++;
            }
            if ((g_pad_buttons[i].pressed & PAD_BUTTON_A) || sel_timer_is_off()) {
                sel_set_player_event(i, event, 1);
            } else if (g_pad_buttons[i].pressed & PAD_BUTTON_B) {
                sel_set_player_event(i, event, 0);
            }
        } else {
            if (g_pad_buttons[i].pressed & PAD_BUTTON_A) {
                decide++;
            }
            if (g_pad_buttons[i].pressed & PAD_BUTTON_A) {
                sel_set_player_event(i, event, 1);
                if (mode & SEL_DECIDE_STAMP) {
                    sel_stamp_ready();
                }
            } else if (g_pad_buttons[i].pressed & PAD_BUTTON_B) {
                sel_set_player_event(i, event, 0);
                if (mode & SEL_DECIDE_STAMP) {
                    sel_stamp_ready();
                }
            }
        }
    }
    return decide;
}

/* B may go back: always, except in the arcade mode without RACE_SETUP_FLAG_AX_MAY_CANCEL. */
static inline BOOL sel_may_cancel(void) {
    return !(g_race_setup.flags & RACE_SETUP_FLAG_AX) || (g_race_setup.flags & RACE_SETUP_FLAG_AX_MAY_CANCEL);
}

/* A colour packed as 0xRRGGBBAA (the part colour table of bg_aur 0x151BE8). */
static inline GXColor sel_color_from_u32(u32 value) {
    GXColor color;

    color.r = (u8)(value >> 24);
    color.g = (u8)(value >> 16);
    color.b = (u8)(value >> 8);
    color.a = (u8)value;
    return color;
}

/* The PowerPC slw instruction: shifts of 32..63 give 0. */
static inline u32 sel_ppc_slw(u32 value, s32 shift) { return (shift & 0x20) ? 0 : value << (shift & 0x1F); }

/* The PowerPC srw instruction: shifts of 32..63 give 0. */
static inline u32 sel_ppc_srw(u32 value, s32 shift) { return (shift & 0x20) ? 0 : value >> (shift & 0x1F); }

/* Clamps to 0..1 (the comparisons of the original, NaN passes through). */
static inline f32 sel_clamp01(f32 v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

/* The opacity of a sub-menu of the mode menu (sel_mode_players_disp, sel_mode_class_disp, sel_mode_time_attack_disp):
 * while the transition counter runs with the sub-menu's flag `part`, it fades with the counter
 * (RACE_SETUP_TRANS_FADE_IN / RACE_SETUP_TRANS_FADE_OUT); otherwise it is opaque, or not drawn at all (FALSE) while no
 * race kind is chosen. */
static inline BOOL sel_trans_alpha(u32 part, f32* alpha) {
    u32 flags = g_race_setup.trans.flags;
    f32 half;
    f32 t;

    *alpha = 1.0f;
    if ((flags & RACE_SETUP_TRANS_ACTIVE) && (flags & part)) {
        half = (f32)g_race_setup.trans.end * 0.5f;
        if (flags & RACE_SETUP_TRANS_FADE_IN) {
            t = (f32)g_race_setup.trans.pos - half;
            *alpha = sel_clamp01((t > 0.0f ? t : 0.0f) / half);
        } else if (flags & RACE_SETUP_TRANS_FADE_OUT) {
            *alpha = 1.0f - sel_clamp01((f32)g_race_setup.trans.pos / half);
        }
        return TRUE;
    }
    return g_race_setup.mode != RACE_SETUP_MODE_NONE;
}

/* The pulse of the bar behind the chosen row of a sub-menu: 0.25 + 0.25 * sin, one period per second. */
static inline f32 sel_cursor_pulse(void) {
    return 0.25f + 0.25f * mathutil_sin((s16)(s32)(16384.0f + 65536.0f * (f32)(g_frame_counter_c % 60) / 60.0f));
}

/* ---------------------------------------------------------------------------------------------- */
/* The machine map                                                                                */
/* ---------------------------------------------------------------------------------------------- */

/* Finds `machine` on the machine map (cells with one of `skip_flags` are skipped): its column and row.
 * Returns 1 when found (bg_aur 0x152970). */
/* @orig sel 0x00000000 */
s16 sel_map_find(s16* col, s16* row, s16 machine, u32 skip_flags) {
    return (s16)machine_map_find(row, col, machine, skip_flags, &g_sel_car_map, g_sel_car_map_rows, g_sel_car_map_cols);
}

/* ---------------------------------------------------------------------------------------------- */
/* Module start and end                                                                           */
/* ---------------------------------------------------------------------------------------------- */

/* Module start: the machine archive goes to the end of ARAM, the work records, machine models, light
 * buffer and event lists are allocated, the bitmaps of the mode are loaded (and the files of the
 * menus queued), the driver hooks installed, and the first scene chosen: the race settings of the
 * story mode's machine set-up (RACE_SETUP_FLAG_STORY_SETUP), the "challenger" scenes of the arcade
 * mode, the course menu or machine map when a race kind is kept, else the mode menu. */
/* @orig sel 0x00000044 */
void sel_prolog(void) {
    LoadFile file;
    s16 i;
    s16 port;
    s32 prev_heap;
    u32 size;
    s16 limit;

    /* Restore the class chosen on the menus (the story mode, replays and the arcade mode set race_class). */
    if (g_race_setup.chosen_class != -1) {
        g_race_setup.race_class = g_race_setup.chosen_class;
    }
    /* Port 0 leads the menus; the debug variant of the menus is off. */
    g_race_setup.main_port = 0;
    g_race_setup.flags &= ~RACE_SETUP_FLAG_DEBUG_MENUS;
    /* Outside the arcade mode, pilots are shown as pictures. */
    if (!(g_race_setup.flags & RACE_SETUP_FLAG_AX)) {
        g_race_setup.flags |= RACE_SETUP_FLAG_PILOT_PICTURES;
    }
    /* The size of the machine archive, rounded up to 32 bytes (it is loaded to the top of ARAM below). */
    if (!load_open(SEL_VEHICLE_ARC, &file)) {
        GAME_PANIC_AT(s_file_name, 664, "vehicle archive file is nothing");
    }
    s_vehicle_arc_size = (load_get_length(&file) + 0x1F) & ~0x1Fu;
    load_close(&file);
    /* Clear the ARAM marks and the custom machine records. */
    g_game_aram_marks[0] = 0;
    g_game_aram_marks[1] = 0;
    g_game_aram_marks[2] = 0;
    g_game_aram_marks[3] = 0;
    g_game_aram_marks[4] = 0;
    g_game_aram_marks[5] = 0;
    g_game_aram_marks[6] = 0;
    g_game_aram_marks[7] = 0;
    mem_set_fast(s_custom_machines, 0, sizeof(s_custom_machines));
    sound_open();
    /* Allocate the scene work records and the machine models. */
    s_scene_work = alloc_calloc(g_main_heap, sizeof(SelSceneWork) * SEL_SCENE_NUM, s_file_name, 681);
    s_machine_models = alloc_calloc(g_main_heap, sizeof(SelMachineModel) * SEL_MACHINE_NUM, s_file_name, 682);
    for (i = 0; i < SEL_MACHINE_NUM; i++) {
        s_machine_models[i].archive = -1;
    }
    /* Allocate the light buffer and the two event lists. */
    size = light_set_limits(0x20, 0x20, 0x40);
    s_light_buf = alloc_malloc(g_main_heap, size, s_file_name, 684);
    light_init(s_light_buf);
    /* port: the console allocates 0x173C bytes, EVENT_LIST_SIZE(0x80) with the console layout. */
    s_tasks = alloc_malloc(g_main_heap, (u32)EVENT_LIST_SIZE(0x80), s_file_name, 685);
    event_init(s_tasks, 0x80);
    s_tasks2 = alloc_malloc(g_main_heap, (u32)EVENT_LIST_SIZE(0x80), s_file_name, 686);
    event_init(s_tasks2, 0x80);
    camera_create(s_tasks, s_tasks2);
    game_load_extra_gma(1);
    /* The bitmaps: the arcade mode's scene, the few of the story set-up, or the whole menu set. */
    if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
        bitmap_heap_create(2);
        bitmap_load_scene(g_game_mode);
        load_cancel_all();
        load_free_all();
        load_request_aram_reset();
        bitmap_pool_open(1, 0);
        bitmap_pool_open(2, 0);
        bitmap_pool_open(3, 0);
    } else if (g_race_setup.flags & RACE_SETUP_FLAG_STORY_SETUP) {
        bitmap_load_ctgr(BITMAP_CTGR_SEL);
        bitmap_load_ctgr(BITMAP_CTGR_SEL1P);
        bitmap_load_ctgr(BITMAP_CTGR_CARNAME_BFALCON);
    } else {
        bitmap_heap_create(2);
        bitmap_load_ctgr(BITMAP_CTGR_SEL);
        bitmap_load_ctgr(BITMAP_CTGR_SEL1P);
        bitmap_load_ctgr(BITMAP_CTGR_SEL4P);
        bitmap_load_ctgr(BITMAP_CTGR_SELGF);
        bitmap_load_ctgr(BITMAP_CTGR_SEL1W);
        bitmap_load_ctgr(BITMAP_CTGR_SELTA);
        load_cancel_all();
        load_free_all();
        load_request_aram_reset();
        bitmap_pool_open(2, 1);
    }
    /* Sprites are squeezed around x = 320 in the 16:9 screen modes. */
    sprite_set_wide_center(0x140);
    /* Except in the story set-up: queue the machine archive into the top of ARAM. */
    if (!(g_race_setup.flags & RACE_SETUP_FLAG_STORY_SETUP) && !(g_race_setup.flags & RACE_SETUP_FLAG_NO_MODELS)) {
        /* port: the console keeps the value alloc_use_game_heap leaves in r3, the previous current heap
         * (returned by heap_set_current), which is g_main_heap before the call. */
        prev_heap = g_main_heap;
        alloc_use_game_heap();
        size = (u32)heap_check(g_main_heap) - 0x10000;
        s_load_buffer = alloc_malloc(g_main_heap, size, s_file_name, 749);
        load_request_buffer(s_load_buffer, size);
        load_request_aram_next((load_get_aram_end() & ~0x1Fu) - s_vehicle_arc_size);
        load_request_file(SEL_VEHICLE_ARC, LOAD_REQ_FILE_PERMANENT);
        load_request_call(sel_aram_mark, &g_game_aram_marks[0]);
        /* Prefetch the extra models and bitmaps unless the module starts at the course menu. */
        if (!(g_race_setup.flags & RACE_SETUP_FLAG_START_COURSE)) {
            game_request_extra_gma(1);
            game_request_extra_gma(6);
            bitmap_prefetch_ctgr(BITMAP_CTGR_SEL);
            bitmap_prefetch_ctgr(BITMAP_CTGR_SEL1P);
            bitmap_prefetch_ctgr(BITMAP_CTGR_STO);
            bitmap_prefetch_ctgr(BITMAP_CTGR_SELFA);
        }
        load_request_default_buffer();
        s_load_buffer_free_queued = 1;
        load_request_call(sel_load_buffer_free, &s_load_buffer);
        heap_set_current(prev_heap);
    }
    /* g_submode_cursor = SMD_SEL_TOP as the sel module does at its start; no fade. */
    g_submode_timer = 0;
    g_submode_cursor = SMD_SEL_TOP;
    screen2d_set_fade_alpha(0.0f);
    event_set_list(s_tasks2);
    event_add("LightMain", light_reset, s_light_buf, 2);
    g_race_setup.help_icons_on = 1;
    g_race_setup.scene_work = s_scene_work;
    /* No mode is chosen yet, unless the module starts at the course menu or the machine map (they keep the mode). */
    if (!(g_race_setup.flags & (RACE_SETUP_FLAG_START_COURSE | RACE_SETUP_FLAG_START_MACHINE))) {
        g_race_setup.mode = RACE_SETUP_MODE_NONE;
    }
    /* Clear the flags that say where the module goes when it leaves. */
    g_race_setup.flags &= ~RACE_SETUP_FLAG_LEAVE;
    g_race_setup.flags &= ~RACE_SETUP_FLAG_BACK_TO_TITLE;
    g_race_setup.flags &= ~RACE_SETUP_FLAG_BACK_TO_STORY;
    g_race_setup.flags &= ~RACE_SETUP_FLAG_TO_STORY;
    g_race_setup.flags &= ~RACE_SETUP_FLAG_TO_OPTIONS;
    g_race_setup.flags &= ~RACE_SETUP_FLAG_TO_CUSTOMIZE;
    g_race_setup.flags &= ~RACE_SETUP_FLAG_TO_REPLAY;
    g_race_setup.flags &= ~RACE_SETUP_FLAG_TO_PROFILE;
    /* Arcade mode: the caution screen first (a challenger: the challenger wait), one player, 30 racers, Standard
     * class. */
    if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
        g_game_next_submode =
            (g_race_setup.flags & RACE_SETUP_FLAG_AX_CHALLENGER) ? SMD_SEL_CHALLENGER_WAIT : SMD_SEL_CAUTION;
        for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
            g_race_setup.slider[i] = 50;
            sound_slider_set(50, i);
        }
        g_race_setup.mode = RACE_SETUP_MODE_AX_RACE;
        g_race_setup.player_count = 1;
        g_race_setup.racer_count = 30;
        g_race_setup.race_class = RACE_SETUP_CLASS_STANDARD;
        /* No machine chosen yet for the four players; sliders at 50 again. */
        for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
            g_race_setup.players[i].machine = -1;
            g_race_setup.slider[i] = 50;
            sound_slider_set(50, i);
        }
        /* Player 0 starts on machine 6; the course is the first of course list 6. */
        g_race_setup.players[0].machine = 6;
        g_race_setup.cup = 6;
        g_race_setup.cup_course = 0;
        g_race_setup.course = sel_cup_get_course(6, 0);
        g_race_setup.unk_12A[0] = 1;
        g_race_setup.unk_12A[1] = 0;
        /* Only the first SEL_MAP_ROWS_AX (2) rows of the machine map. */
        g_sel_map_full = 0;
        g_sel_car_map_cols = SEL_MAP_COLS;
        g_sel_car_map_rows = SEL_MAP_ROWS_AX;
        s_fade_frames = 15;
    } else {
        /* Other modes: the mode menu, unless the module starts at the course menu or the machine map. */
        g_game_next_submode = SMD_SEL_MODE;
        g_sel_car_map_cols = SEL_MAP_COLS;
        g_sel_car_map_rows = SEL_MAP_ROWS;
        s_fade_frames = 15;
        /* "Select Course" of the race's pause menu starts the module at the course menu. */
        if (g_race_setup.flags & RACE_SETUP_FLAG_START_COURSE) {
            g_game_next_submode = SMD_SEL_COURSE;
        } else if (g_race_setup.flags & RACE_SETUP_FLAG_START_MACHINE) {
            g_game_next_submode = SMD_SEL_MACHINE;
        } else {
            /* A fresh start: no mode menu cursor yet (-1), the race settings cursor on OK. */
            sel_scene_base()->cursor = -1;
            sel_settings_reset_row(&g_race_setup);
        }
    }
    /* Arcade and story set-up are one-player races. */
    if ((g_race_setup.flags & RACE_SETUP_FLAG_AX) || (g_race_setup.flags & RACE_SETUP_FLAG_STORY_SETUP)) {
        g_race_setup.flags |= RACE_SETUP_FLAG_ONE_PLAYER;
    }
    /* Only the main port may go back with B. */
    g_race_setup.cancel_mask = 0;
    g_race_setup.cancel_mask = 0x80000000u >> g_race_setup.main_port;
    /* The pilots shown, at most 30: the racer limit with RACE_SETUP_FLAG_EXISTING_ONLY. */
    if (car_pilot_count_shown() < 30) {
        limit = car_pilot_count_shown();
    } else {
        limit = 30;
    }
    s_max_racers = (s8)limit;
    g_driver_module_frame = sel_frame;
    g_driver_module_tasks = sel_run_tasks;
    g_driver_scene_start = sel_scene_start;
    /* Story set-up: one player (the main port) on machine 6, course 1, straight to the race settings
     * (SMD_SEL_CONFIG). */
    if (g_race_setup.flags & RACE_SETUP_FLAG_STORY_SETUP) {
        port = g_race_setup.main_port;
        g_race_setup.player_count = 1;
        g_race_setup.mode = RACE_SETUP_MODE_STORY;
        g_race_setup.racer_count = 1;
        g_race_setup.players[0].machine = -1;
        g_race_setup.players[1].machine = -1;
        g_race_setup.players[2].machine = -1;
        g_race_setup.players[3].machine = -1;
        g_race_setup.players[port].machine = 6;
        g_race_setup.players[port].color_bit = 1;
        g_race_setup.slider[port] = 50;
        g_race_setup.course = 1;
        g_race_setup.cup = 1;
        g_race_setup.cup_course = 0;
        sound_slider_set(50, g_race_setup.main_port);
        s_player_mask = 0x80000000;
        g_game_next_submode = SMD_SEL_CONFIG;
    }
    /* Stamp the ready frame; clear the players' custom machines and the transition state. */
    sel_stamp_ready();
    game_clear_custom_machines();
    mem_set_fast(&g_race_setup.trans, 0, sizeof(g_race_setup.trans));
    s_custom_card_b = 0;
    s_custom_card_a = 0;
}

/* Driver hook, every frame: steps the transition counter and the set-up timer (a tick sound in its
 * last five seconds), updates the waits of the scene and, once nothing fades any more, carries out
 * the mode change the scenes requested with the RaceSetup flags. */
/* @orig sel 0x00000834 */
void sel_frame(void) {
    s16 i;
    SelSceneWork* work;

    sel_trans_update();
    g_sel_half_size_views = 0;
    if (g_race_setup.timer != -1 && g_race_setup.timer_stopped == 0) {
        g_race_setup.timer--;
    }
    if (!(g_race_setup.flags & RACE_SETUP_FLAG_NO_COUNTDOWN_SE) && (u32)g_race_setup.timer <= 300) {
        if ((u32)g_race_setup.timer % 60 == 0 && g_race_setup.timer != 0 && fade_is_active() == 0) {
            sound_se_play(SEL_SE_COUNTDOWN);
        }
    }
    if (sel_scene_busy()) {
        return;
    }
    work = sel_scene_work(g_game_submode);
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        sel_wait_update(&work->waits[i]);
    }
    if (g_game_submode == SMD_SEL_CUST_LOAD) {
        return;
    }
    if (fade_is_active() == 0) {
        if (g_race_setup.flags & RACE_SETUP_FLAG_LEAVE) {
            if (g_race_setup.flags & RACE_SETUP_FLAG_TO_STORY) {
                g_race_mode.main_port = g_race_setup.main_port;
                g_race_mode.machine = 6;
                g_race_mode.start_submode = SMD_STORY_START;
                g_game_next_mode = MD_STORY;
            } else if (g_race_setup.flags & RACE_SETUP_FLAG_TO_OPTIONS) {
                g_game_next_mode = MD_OPTION;
            } else if (g_race_setup.flags & RACE_SETUP_FLAG_TO_CUSTOMIZE) {
                g_game_next_mode = MD_CUSTOMIZE;
            } else if (g_race_setup.flags & RACE_SETUP_FLAG_TO_REPLAY) {
                g_game_next_mode = MD_REPLAY;
            } else if (g_race_setup.flags & RACE_SETUP_FLAG_TO_PROFILE) {
                g_game_next_mode = MD_PROFILE;
            } else {
                g_game_next_mode = MD_GAME;
            }
        } else if (g_race_setup.flags & RACE_SETUP_FLAG_BACK_TO_TITLE) {
            g_game_next_mode = MD_TITLE;
        } else if (g_race_setup.flags & RACE_SETUP_FLAG_BACK_TO_STORY) {
            g_game_next_mode = MD_STORY;
        }
    }
    sound_fade_update();
}

/* Driver hook: runs the module's event lists. */
/* @orig sel 0x00000AB8 */
void sel_run_tasks(void) {
    event_set_list(s_tasks);
    event_run();
    debug_set_event_flag();
    event_set_list(s_tasks2);
    event_run();
}

/* Module end: frees what sel_prolog allocated, ends the tasks, the machine archive may leave ARAM,
 * the music stops (except when leaving from the machine map), the bitmaps are freed, and for a race
 * the race is set up (sel_setup_race). */
/* @orig sel 0x00000B00 */
void sel_epilog(void) {
    g_race_setup.flags &= ~RACE_SETUP_FLAG_START_MACHINE;
    g_race_setup.flags &= ~RACE_SETUP_FLAG_START_COURSE;
    if (!(g_race_setup.flags & RACE_SETUP_FLAG_NO_MODELS)) {
        sel_machine_models_free(s_machine_models);
        sel_machine_disps_free(s_custom_disp, s_player_disp);
    }
    alloc_free(g_main_heap, s_scene_work, s_file_name, 1060);
    alloc_free(g_main_heap, s_machine_models, s_file_name, 1061);
    alloc_free(g_main_heap, s_light_buf, s_file_name, 1062);
    event_set_list(s_tasks);
    event_kill_all();
    event_set_list(s_tasks2);
    event_kill_all();
    camera_destroy();
    load_request_default_buffer();
    load_make_temporary(SEL_VEHICLE_ARC);
    if ((g_game_mode != MD_SEL || g_game_submode != SMD_SEL_MACHINE) && g_sound_streams != NULL) {
        ADXT_SetOutVol(g_sound_streams->adxt[0], -999);
        ADXT_SetOutVol(g_sound_streams->adxt[1], -999);
        ADXT_Stop(g_sound_streams->adxt[0]);
        ADXT_Stop(g_sound_streams->adxt[1]);
    }
    sound_close();
    if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
        bitmap_pool_close(3);
        bitmap_pool_close(2);
        bitmap_pool_close(1);
        bitmap_free_scene(g_game_mode);
        bitmap_heap_destroy(2);
    } else {
        bitmap_pool_close(2);
        bitmap_unload_ctgr(BITMAP_CTGR_SELTA);
        bitmap_unload_ctgr(BITMAP_CTGR_SEL1W);
        bitmap_unload_ctgr(BITMAP_CTGR_SELGF);
        bitmap_unload_ctgr(BITMAP_CTGR_SEL4P);
        bitmap_unload_ctgr(BITMAP_CTGR_SEL1P);
        bitmap_unload_ctgr(BITMAP_CTGR_SEL);
        bitmap_unload_ctgr(BITMAP_CTGR_RANK);
        bitmap_heap_destroy(2);
    }
    game_free_extra_gma(1);
    if (g_game_next_mode == MD_GAME) {
        sel_setup_race();
    }
}

/* Hands the chosen race to game.c: the race kind (game 0x3EF8C), the numbers of racers / players and
 * the course (0x3ED8C), the machines of the players (0x3EC88) and, in the arcade mode, the time
 * limits and settings of the course (0x3F4B8 ...). */
/* @orig sel 0x00000D2C */
void sel_setup_race(void) {
    GameRacerMachine machines[PAD_MAX_CONTROLLERS];
    CustomMachine* custom;
    RaceSetupPlayer* player;
    GameRacerMachine* m;
    const AxCourseTimes* times;
    u8 ax_row;
    u8 course;
    u8 racers;
    u8 players;
    u8 laps;
    u8 p;
    s8 machine;

    /* port: the console leaves the bytes the arcade case does not set uninitialised (stack). */
    memset(machines, 0, sizeof(machines));
    ax_row = ax_course_index((u8)g_race_setup.course);
    course = (u8)g_race_setup.course;
    /* The race kind of the chosen mode (other modes: kind 2). */
    switch (g_race_setup.mode) {
        case RACE_SETUP_MODE_AX_RACE:
        case RACE_SETUP_MODE_ONE_COURSE:
            game_set_race_kind(GAME_RACE_KIND_PLAIN);
            break;
        /* VS Battle: the kind depends on the racer and player counts; both counts are clamped to 1..4. */
        case RACE_SETUP_MODE_VS_BATTLE:
            game_set_race_kind(GAME_RACE_KIND_VS);
            if (g_race_setup.racer_count > 4) {
                game_set_race_kind(GAME_RACE_KIND_PLAIN);
            }
            if (g_race_setup.player_count < 2) {
                game_set_race_kind(GAME_RACE_KIND_FREE_RUN);
            }
            g_race_setup.racer_count =
                g_race_setup.racer_count < 1 ? 1 : (g_race_setup.racer_count > 4 ? 4 : g_race_setup.racer_count);
            g_race_setup.player_count =
                g_race_setup.player_count < 1 ? 1 : (g_race_setup.player_count > 4 ? 4 : g_race_setup.player_count);
            break;
        /* Grand Prix: game.c gets the cup in place of the course (GAME_RACE_KIND_CUP). */
        case RACE_SETUP_MODE_GRAND_PRIX:
            game_set_race_kind(GAME_RACE_KIND_CUP);
            course = (u8)g_race_setup.cup;
            break;
        /* Practice: kind 3 for Free Run (0 laps), else kind 6 with extra flags 0x04000010; the handicap flag is
         * cleared. */
        case RACE_SETUP_MODE_PRACTICE:
            if (g_race_setup.practice_laps == 0) {
                game_set_race_kind(GAME_RACE_KIND_FREE_RUN);
            } else {
                game_set_race_kind(GAME_RACE_KIND_PLAIN);
                game_add_extra_flags(GAME_SETTINGS_FLAG_PRACTICE | GAME_SETTINGS_FLAG_BOOST_FROM_START);
            }
            game_remove_extra_flags(GAME_SETTINGS_FLAG_HANDICAP);
            break;
        default:
            game_set_race_kind(GAME_RACE_KIND_TIME_ATTACK);
            break;
    }
    racers = (u8)g_race_setup.racer_count;
    players = (u8)g_race_setup.player_count;
    /* Arcade mode: the course's arcade lap count; the other modes set laps and racers below. */
    if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
        game_setup_race(NULL, g_ax_course_laps[ax_row][0], g_ax_course_laps[ax_row][0], course, 10, racers, 0);
    } else {
        /* Non-arcade modes start with three laps, then VS Battle and Practice override them. */
        laps = 3;
        /* VS Battle: the chosen laps, four racers when computer machines fill in (vs_with_cpu), the 2- and 3-player
         * screen layouts. */
        if (g_race_setup.mode == RACE_SETUP_MODE_VS_BATTLE) {
            laps = (u8)g_race_setup.vs_laps;
            if (g_race_setup.vs_with_cpu == 1) {
                racers = 4;
            }
            camera_set_layout_2p(g_race_setup.vs_split_is_vertical != 0);
            camera_set_layout_3p(g_race_setup.vs_monitor_shows_map != 0 ? 4 : 3);
            /* The Handicap (0x20000) and Restore (0x8000) extra flags follow the VS Battle settings. */
            if (g_race_setup.vs_handicap_on == 1) {
                game_add_extra_flags(GAME_SETTINGS_FLAG_HANDICAP);
            } else {
                game_remove_extra_flags(GAME_SETTINGS_FLAG_HANDICAP);
            }
            if (g_race_setup.vs_restore_on == 1) {
                game_add_extra_flags(GAME_SETTINGS_FLAG_RESTORE);
            } else {
                game_remove_extra_flags(GAME_SETTINGS_FLAG_RESTORE);
            }
        } else if (g_race_setup.mode == RACE_SETUP_MODE_PRACTICE) {
            /* Practice: the chosen laps; the racers are the computer machines plus the players; Restore (0x8000). */
            laps = (u8)g_race_setup.practice_laps;
            racers = (u8)(g_race_setup.practice_cpu_count + g_race_setup.player_count);
            if (g_race_setup.practice_restore_on == 1) {
                game_add_extra_flags(GAME_SETTINGS_FLAG_RESTORE);
            } else {
                game_remove_extra_flags(GAME_SETTINGS_FLAG_RESTORE);
            }
        }
        game_setup_race(NULL, laps, 1, course, 1, racers, 0);
    }
    /* The machine records: one player in the arcade mode, all four ports in the other modes. */
    if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
        for (p = 0; p < 1; p++) {
            player = &g_race_setup.players[p];
            machine = (s8)player->machine;
            /* A custom machine (id above 40): its base machine, or p + 50 with CUSTOM_MACHINE_FLAG_PARTS. */
            if (machine > 40) {
                custom = &((CustomMachine*)game_get_custom_machines())[p];
                if (!(custom->flags & CUSTOM_MACHINE_FLAG_PARTS)) {
                    machine = (s8)custom->base_machine;
                } else {
                    machine = (s8)(p + 50);
                }
            }
            m = &machines[p];
            m->machine = (u8)machine;
            m->color_bit = player->color_bit;
            m->emblem_counts[1] = ((CustomMachine*)game_get_custom_machines())[p].emblem_part_count;
            m->emblem_counts[0] = ((CustomMachine*)game_get_custom_machines())[p].emblem_count;
            m->slider = g_race_setup.slider[p];
            mem_copy_fast(m->text, "AV   ", 5);
        }
        game_set_players_from_records(1, machines);
    } else {
        for (p = 0; p < PAD_MAX_CONTROLLERS; p++) {
            player = &g_race_setup.players[p];
            /* The same, but the resolved id is written back to the player. */
            if (player->machine > 40) {
                custom = &((CustomMachine*)game_get_custom_machines())[p];
                player->machine = p + 50;
                if (!(custom->flags & CUSTOM_MACHINE_FLAG_PARTS)) {
                    player->machine = custom->base_machine;
                }
            }
            m = &machines[p];
            m->machine = (u8)player->machine;
            m->color_bit = player->color_bit;
            m->slider = g_race_setup.slider[p];
            m->emblem_counts[1] = ((CustomMachine*)game_get_custom_machines())[p].emblem_part_count;
            m->emblem_counts[0] = ((CustomMachine*)game_get_custom_machines())[p].emblem_count;
            m->emblem_counts[2] = 0;
            m->unk_0 = 0;
            mem_copy_fast(m->text, "AV   ", 5);
        }
        game_set_players_from_records(players, machines);
    }
    /* Arcade mode: the course's time limit, target time, booster points, points bonus and top speed base. */
    if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
        times = &g_ax_course_times[ax_row][2];
        game_set_time_limit(times->v[0], (u16)(times->v[6] + times->v[10]), times->v[7], times->v[8], times->v[9],
                   (u8)times->v[10]);
        game_set_target_time(g_ax_course_target_times[ax_row]);
        game_set_booster_points((u8)g_ax_course_booster_points[ax_row][0], g_ax_course_booster_points[ax_row][1]);
        game_set_points_bonus(ax_row);
        game_set_top_speed_base((s16)g_ax_course_top_speed_bases[ax_row]);
    }
}

/* ---------------------------------------------------------------------------------------------- */
/* SMD_SEL_MODE: the mode menu                                                                    */
/* ---------------------------------------------------------------------------------------------- */

/* The mode menu: display task, menu music, and the cursor (in the arcade mode one of the items 9 / 10;
 * else it is put on the mode just left: options, customize, story, replay or profile). */
/* @orig sel 0x000012D8 */
void sel_mode_init(void) {
    SelSceneWork* work;
    s16 cursor;

    sel_disp_start("SelModeDisp", sel_mode_disp);
    if (g_sound_streams != NULL) {
        if (g_sound_streams->adxt[0] == NULL) {
            g_sound_streams->adxt[0] = ADXT_Create(2, g_sound_streams->work[0], SOUND_ADXT_WORK_SIZE / 2);
        }
        if (g_sound_streams->adxt[1] == NULL) {
            g_sound_streams->adxt[1] = ADXT_Create(2, g_sound_streams->work[1], SOUND_ADXT_WORK_SIZE / 2);
        }
        sound_bgm_change(g_sound_streams->adxt[0], SEL_BGM);
    }
    g_race_setup.flags &= ~RACE_SETUP_FLAG_GRAND_PRIX;
    work = &((SelSceneWork*)g_race_setup.scene_work)[g_game_submode - SEL_SCENE_FIRST];
    if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
        cursor = work->cursor;
        work->cursor = cursor < 9 ? 9 : (cursor > 10 ? 10 : cursor);
    } else if (work->cursor < 0 || work->cursor > 8) {
        work->cursor = 1;
        switch (g_game_prev_mode) {
            case MD_OPTION:
                work->cursor = 6;
                break;
            case MD_CUSTOMIZE:
                work->cursor = 5;
                break;
            case MD_STORY:
                work->cursor = 4;
                break;
            case MD_REPLAY:
                work->cursor = 7;
                break;
            case MD_PROFILE:
                work->cursor = 8;
                break;
        }
    }
    s_next_submode = -1;
    g_race_setup.mode = RACE_SETUP_MODE_NONE;
    g_race_setup.help_icons_on = 1;
    sel_timer_set(360);
    g_race_setup.flags &= ~RACE_SETUP_FLAG_RECORDS;
    if (g_race_setup.last_mode != RACE_SETUP_MODE_NONE) {
        ((SelSceneWork*)g_race_setup.scene_work)[g_game_submode - SEL_SCENE_FIRST].cursor = g_race_setup.last_mode;
    }
}

/* The mode menu: sel_mode_menu runs the menu until a race kind is chosen (RaceSetup.mode); then the
 * sub-steps of the kind ask A (go on to the course menu) or B (back). */
/* @orig sel 0x00001544 */
void sel_mode_update(void) {
    s16 step;
    s16 decide;
    s32 next;

    step = sel_scene_get_step(&g_race_setup, g_game_submode);
    if (sel_scene_busy()) {
        return;
    }
    /* The fade-out has ended: go to the scene chosen before it (s_next_submode). */
    if (s_next_submode != -1) {
        next = s_next_submode;
        s_next_submode = -1;
        g_game_next_submode = (s16)next;
        return;
    }
    /* No mode chosen yet: run the mode menu. */
    if (g_race_setup.mode == RACE_SETUP_MODE_NONE) {
        sel_mode_menu(&g_race_setup);
        return;
    }
    switch (g_race_setup.mode) {
        /* VS Battle: with the debug menus three steps (class, players, racers), else the players menu only. */
        case RACE_SETUP_MODE_VS_BATTLE:
            if (g_race_setup.flags & RACE_SETUP_FLAG_DEBUG_MENUS) {
                switch (step) {
                    /* Class step: A advances, B cancels back to the mode menu. */
                    case 0:
                        sel_mode_class_menu(&g_race_setup);
                        decide = sel_read_decide(RACE_SETUP_EVENT_CLASS, SEL_DECIDE_PLAIN);
                        if (decide > 0) {
                            sel_scene_next_step(&g_race_setup, g_game_submode);
                            sound_se_play(SEL_SE_DECIDE);
                        }
                        if (decide < 0 && sel_may_cancel()) {
                            g_race_setup.mode = RACE_SETUP_MODE_NONE;
                            sound_se_play(SEL_SE_CANCEL);
                        }
                        break;
                    /* Players step: A advances, B goes back a step. */
                    case 1:
                        sel_mode_players_menu(&g_race_setup);
                        decide = sel_read_decide(RACE_SETUP_EVENT_PLAYERS, SEL_DECIDE_PLAIN);
                        if (decide > 0) {
                            sel_scene_next_step(&g_race_setup, g_game_submode);
                            sound_se_play(SEL_SE_DECIDE);
                        }
                        if (decide < 0 && sel_may_cancel()) {
                            sel_scene_prev_step(&g_race_setup, g_game_submode);
                            sound_se_play(SEL_SE_CANCEL);
                        }
                        break;
                    /* Racers step: A fades out to the course menu, B goes back a step. */
                    case 2:
                        sel_mode_racers_menu(&g_race_setup);
                        decide = sel_read_decide(RACE_SETUP_EVENT_RACERS, SEL_DECIDE_PLAIN);
                        if (decide > 0) {
                            s_next_submode = SMD_SEL_COURSE;
                            sel_stamp_ready();
                            sel_fade_out();
                            sound_se_play(SEL_SE_DECIDE);
                            g_race_setup.help_icons_on = 0;
                        }
                        if (decide < 0 && sel_may_cancel()) {
                            sel_scene_prev_step(&g_race_setup, g_game_submode);
                            sound_se_play(SEL_SE_CANCEL);
                        }
                        break;
                }
            } else {
                if (step != 0) {
                    return;
                }
                sel_mode_players_menu(&g_race_setup);
                decide = sel_read_decide(RACE_SETUP_EVENT_PLAYERS, SEL_DECIDE_PLAIN);
                if (decide > 0) {
                    s_next_submode = SMD_SEL_COURSE;
                    sel_stamp_ready();
                    sel_fade_out();
                    sound_se_play(SEL_SE_DECIDE);
                    g_race_setup.help_icons_on = 0;
                }
                /* back with B, or when fewer than two controllers are connected */
                if ((decide < 0 || sel_count_controllers() < 2) && sel_may_cancel()) {
                    g_race_setup.mode = RACE_SETUP_MODE_NONE;
                    sound_se_play(SEL_SE_CANCEL);
                    sel_trans_start(1, 0, 30, RACE_SETUP_TRANS_PLAYERS | RACE_SETUP_TRANS_FADE_OUT);
                }
            }
            break;
        /* Grand Prix and One Course: the class menu; A fades out to the course menu, B goes back to the mode menu. */
        case RACE_SETUP_MODE_GRAND_PRIX:
        case RACE_SETUP_MODE_ONE_COURSE:
            if (step != 0) {
                return;
            }
            sel_mode_class_menu(&g_race_setup);
            decide = sel_read_decide(RACE_SETUP_EVENT_CLASS, SEL_DECIDE_PLAIN);
            if (decide > 0) {
                s_next_submode = SMD_SEL_COURSE;
                sel_stamp_ready();
                sel_fade_out();
                sound_se_play(SEL_SE_DECIDE);
                g_race_setup.help_icons_on = 0;
                /* Grand Prix: the machine map goes on to SMD_SEL_START_YOUR_ENGINE (RACE_SETUP_FLAG_GRAND_PRIX). */
                if (g_race_setup.mode == RACE_SETUP_MODE_GRAND_PRIX) {
                    g_race_setup.flags |= RACE_SETUP_FLAG_GRAND_PRIX;
                }
            }
            if (decide < 0 && sel_may_cancel()) {
                g_race_setup.mode = RACE_SETUP_MODE_NONE;
                sound_se_play(SEL_SE_CANCEL);
                sel_trans_start(1, 0, 30, RACE_SETUP_TRANS_CLASS | RACE_SETUP_TRANS_FADE_OUT);
            }
            break;
        /* Time Attack: its menu (time attack or records); A fades out to the course menu, B goes back to the mode
         * menu. */
        case RACE_SETUP_MODE_TIME_ATTACK:
            if (step != 0) {
                return;
            }
            g_race_setup.settings_row = sel_mode_time_attack_menu(&g_race_setup);
            decide = sel_read_decide(RACE_SETUP_EVENT_PLAYERS, SEL_DECIDE_PLAIN);
            if (decide > 0) {
                /* Row 1 (the records): the course menu goes on to the records (RACE_SETUP_FLAG_RECORDS). */
                if (g_race_setup.settings_row == 1) {
                    g_race_setup.flags |= RACE_SETUP_FLAG_RECORDS;
                }
                s_next_submode = SMD_SEL_COURSE;
                sel_stamp_ready();
                sel_fade_out();
                sound_se_play(SEL_SE_DECIDE);
                g_race_setup.help_icons_on = 0;
            }
            if (decide < 0 && sel_may_cancel()) {
                g_race_setup.mode = RACE_SETUP_MODE_NONE;
                sound_se_play(SEL_SE_CANCEL);
                sel_trans_start(1, 0, 30, RACE_SETUP_TRANS_TIME_ATTACK | RACE_SETUP_TRANS_FADE_OUT);
            }
            break;
    }
}

/* Leaving the mode menu (SMD_SEL_MODE): ends its display task, sets the players and racers of the chosen mode, waits
 * for the loads and sound streams and keeps the mode in last_mode (the mode menu's cursor starts there next time). */
/* @orig sel 0x00001F28 */
void sel_mode_exit(void) {
    sel_disp_kill();
    sel_setup_racers(&g_race_setup);
    sel_wait_loading();
    g_race_setup.last_mode = g_race_setup.mode;
}

/* ---------------------------------------------------------------------------------------------- */
/* SMD_SEL_COURSE: the course menu                                                                */
/* ---------------------------------------------------------------------------------------------- */

/* The course menu: display task, the first course list (and course) that may be chosen, the files of
 * the course previews, the timer and the menu music. */
/* @orig sel 0x00001F9C */
void sel_course_init(void) {
    s32 v;

    sel_disp_start("SelCourseDisp", sel_course_disp);
    if (g_race_setup.mode == RACE_SETUP_MODE_TIME_ATTACK || g_race_setup.mode == RACE_SETUP_MODE_AX_TIME_ATTACK) {
        ghost_list_clear();
    }
    if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
        g_race_setup.cup = 6;
    } else {
        while (!sel_cup_is_open(g_race_setup.cup)) {
            v = g_race_setup.cup + 1;
            g_race_setup.cup = v > 10 ? 0 : (v < 0 ? 10 : v);
        }
    }
    if (g_race_setup.cup == SEL_CUP_AX) {
        while ((g_race_setup.cup_course == 5 && !progress_is_ax_course_unlocked(0)) ||
               (g_race_setup.cup_course != 5 && !progress_is_ax_course_unlocked((u8)(g_race_setup.cup_course + 1)))) {
            v = g_race_setup.cup_course + 1;
            g_race_setup.cup_course = v > 5 ? 0 : (v < 0 ? 5 : v);
        }
    }
    if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
        g_race_setup.cup = 6;
    }
    sel_course_select_first(&g_race_setup);
    if (g_race_setup.mode != RACE_SETUP_MODE_GRAND_PRIX) {
        load_request_aram_reset();
        bitmap_pool_open(3, 0);
    }
    s_next_submode = -1;
    sel_timer_set(720);
    sel_scene_base()->waiting_opponent = 0;
    s_course_wait = 0;
    s_course_timer_a = 0;
    s_course_timer_b = 0;
    sel_scene_base()->course_se_played = 0;
    g_race_setup.help_icons_on = 1;
    g_sound_course_bgm_alt = 0;
    g_sel_bgm_alt_a = 0;
    g_sel_bgm_alt_b = 0;
    s_course_bgm_alt_ok = 1;
    sound_bgm_change(g_sound_streams->adxt[0], SEL_BGM);
    s_course_confirm = 0;
}

/* The course menu once a course was decided (arcade mode): counts down s_course_wait (the course
 * music starts at 170 frames, the machine map follows at 1), the two display timers. Returns TRUE
 * while it counts. */
static inline BOOL sel_course_wait_update(void) {
    s16 cup;
    s16 index;

    if (s_course_timer_a > 1) {
        s_course_timer_a--;
    }
    if (s_course_timer_b > 1) {
        s_course_timer_b--;
    }
    if (s_course_wait == 0) {
        return FALSE;
    }
    s_course_wait--;
    if (s_course_wait == 179) {
        if (g_race_setup.course != 0x24) {
            g_sound_course_bgm_alt = 0;
        } else if (g_sound_course_bgm_alt != 0) {
            sound_se_play(SEL_SE_BGM_ALT);
        }
        s_course_bgm_alt_ok = 0;
    }
    if (s_course_wait == 170) {
        sel_cup_find_course(g_race_setup.course, &cup, &index);
        sound_sel_voice(index);
    }
    if (s_course_wait == 1) {
        s_next_submode = SMD_SEL_MACHINE;
        sel_stamp_ready();
        sel_fade_out();
    }
    return TRUE;
}

/* A course was decided (arcade mode): the course preview starts once the display timer allows it,
 * the timers are armed, and START of controller 1 while controller 2 holds left + right + up (and
 * not down) unlocks the alternative music of course 0x24. */
static inline void sel_course_decided(void) {
    if (ax_link_is_host() != 0 || ax_link_is_client() == 0) {
        if (s_course_timer_b == 1) {
            stage_load_sel(g_race_setup.course);
            s_course_wait = 180;
        }
    }
}

/* Arcade mode, on the course menu when a course is decided (A or the set-up timer): arms the two
 * display timers, lets START of controller 1 unlock the alternative music while controller 2 holds left + right +
 * up, and hides the help icons. */
static inline void sel_course_arm_timers(void) {
    /* The course panel slides in over 60 frames, then the preview loads (Time Attack: no slide). */
    if (s_course_timer_b == 0) {
        if (g_race_setup.mode == RACE_SETUP_MODE_TIME_ATTACK || g_race_setup.mode == RACE_SETUP_MODE_AX_TIME_ATTACK) {
            s_course_timer_b = 1;
        } else {
            s_course_timer_b = 60;
        }
    }
    /* The chosen course lights up over 20 frames. */
    if (s_course_timer_a == 0) {
        s_course_timer_a = 20;
    }
    /* START of controller 1 while controller 2 holds left + right + up (not down): the alternative music, kept for
     * course 0x24 only. */
    if ((g_pad_buttons[0].pressed & PAD_BUTTON_START) && s_course_bgm_alt_ok != 0 &&
        (g_pad_buttons[1].held & (PAD_BUTTON_LEFT | PAD_BUTTON_RIGHT | PAD_BUTTON_UP)) ==
            (PAD_BUTTON_LEFT | PAD_BUTTON_RIGHT | PAD_BUTTON_UP) &&
        !(g_pad_buttons[1].held & PAD_BUTTON_DOWN)) {
        s_course_bgm_alt_ok = 0;
        g_sound_course_bgm_alt = 1;
    }
    /* The choice is decided: the help bar hides its button icons. */
    g_race_setup.help_icons_on = 0;
}

/* The course menu: the course lists and courses are chosen by sel_course_cup_menu /
 * sel_course_course_menu (arcade mode) and the race-kind specific steps; A goes on to the machine map
 * (or the custom machine loading, or the record screen), B back to the mode menu. */
/* @orig sel 0x000021EC */
void sel_course_update(void) {
    s16 step;
    s16 decide;
    s32 ok;
    s32 next;
    s16 slots;

    step = sel_scene_get_step(&g_race_setup, g_game_submode);
    decide = 0;
    /* Wait out the scene transition or fade. */
    if (sel_scene_busy()) {
        return;
    }
    /* Wait for a memory-card operation. */
    if (memcard_get_busy() != 0) {
        return;
    }
    /* The fade-out has ended: go to the scene chosen before it (s_next_submode). */
    if (s_next_submode != -1) {
        next = s_next_submode;
        s_next_submode = -1;
        g_game_next_submode = (s16)next;
        return;
    }
    /* The time attacks: the menus wait while ghosts load from the memory cards (ghost_list_update). */
    if (g_race_setup.mode == RACE_SETUP_MODE_TIME_ATTACK || g_race_setup.mode == RACE_SETUP_MODE_AX_TIME_ATTACK) {
        ok = ghost_list_update() == 0;
    } else {
        ok = 1;
    }
    /* Arcade mode: debug menus or the normal course menu. */
    if ((g_race_setup.flags & RACE_SETUP_FLAG_AX) && ok) {
        if (g_race_setup.flags & RACE_SETUP_FLAG_DEBUG_MENUS) {
            /* Debug menus: step 0 the course list (cup), step 1 the course. */
            switch (step) {
                /* Cup step: A advances, B returns to the mode menu. */
                case 0:
                    if (!sel_timer_is_off()) {
                        sel_course_cup_menu(&g_race_setup);
                    }
                    decide = sel_read_decide(RACE_SETUP_EVENT_CUP, SEL_DECIDE_TIMEOUT);
                    if (decide > 0) {
                        sel_scene_next_step(&g_race_setup, g_game_submode);
                        sel_course_select_first(&g_race_setup);
                        sound_se_play(SEL_SE_DECIDE);
                    }
                    if (decide < 0 && sel_may_cancel()) {
                        s_next_submode = SMD_SEL_MODE;
                        if (sel_scene_get_step(&g_race_setup, SMD_SEL_MODE) == 0) {
                            s_course_back = 1;
                        }
                        sel_stamp_ready();
                        sel_fade_out();
                        sound_se_play(SEL_SE_CANCEL);
                        sel_scene_reset(&g_race_setup, (s16)s_next_submode);
                    }
                    break;
                /* Course step: while a decided course counts down, only the countdown runs. */
                case 1:
                    if (sel_course_wait_update()) {
                        break;
                    }
                    if (!sel_timer_is_off()) {
                        sel_course_course_menu(&g_race_setup);
                    }
                    decide = sel_read_decide(RACE_SETUP_EVENT_COURSE, SEL_DECIDE_TIMEOUT);
                    /* A: decide the course and arm the timers. */
                    if (decide > 0) {
                        if (sel_scene_base()->course_se_played == 0) {
                            sound_se_play(SEL_SE_DECIDE);
                            sel_scene_base()->course_se_played = 1;
                        }
                        sel_timer_set(0);
                        sel_course_decided();
                        sel_course_arm_timers();
                    }
                    /* B: go back to the cup step. */
                    if (decide < 0 && sel_may_cancel()) {
                        sel_scene_prev_step(&g_race_setup, g_game_submode);
                        if (sel_scene_base()->course_se_played == 0) {
                            sound_se_play(SEL_SE_CANCEL);
                            sel_scene_base()->course_se_played = 1;
                        }
                    }
                    break;
            }
        /* Arcade mode without the debug menus: the course menu, unless a decided course counts down. */
        } else if (!sel_course_wait_update()) {
            if (!sel_timer_is_off()) {
                sel_course_course_menu(&g_race_setup);
            }
            decide = sel_read_decide(RACE_SETUP_EVENT_COURSE, SEL_DECIDE_TIMEOUT);
            /* A: decide the course and arm the timers. */
            if (decide > 0) {
                sel_timer_set(0);
                sel_course_decided();
                if (sel_scene_base()->course_se_played == 0) {
                    sound_se_play(SEL_SE_DECIDE);
                    sel_scene_base()->course_se_played = 1;
                }
                sel_course_arm_timers();
            }
            if (decide < 0 && sel_may_cancel()) {
                sel_scene_prev_step(&g_race_setup, g_game_submode);
                if (sel_scene_base()->course_se_played == 0) {
                    sound_se_play(SEL_SE_CANCEL);
                    sel_scene_base()->course_se_played = 1;
                }
                sel_timer_set(0);
            }
        }
    } else if (ok) {
        /* Grand Prix: only the course list (cup) menu, step 0. */
        if (g_race_setup.mode == RACE_SETUP_MODE_GRAND_PRIX) {
            if (step != 0) {
                goto end;
            }
            sel_course_cup_menu(&g_race_setup);
            decide = sel_read_decide(RACE_SETUP_EVENT_CUP, SEL_DECIDE_STAMP);
            /* A: the machine map (the custom machine loading needs RACE_SETUP_FLAG_LOAD_CARD_CUSTOMS, which nothing
             * sets). */
            if (decide > 0) {
                slots = sel_memcard_slots();
                s_memcard_slots_change = slots;
                s_memcard_slots = slots;
                if ((g_race_setup.flags & RACE_SETUP_FLAG_LOAD_CARD_CUSTOMS) && slots != 0) {
                    s_next_submode = SMD_SEL_CUST_LOAD;
                } else {
                    s_memcard_slots_change = 0;
                    s_memcard_slots = 0;
                    s_next_submode = SMD_SEL_MACHINE;
                }
                sel_course_select_first(&g_race_setup);
                sound_se_play(SEL_SE_DECIDE);
                g_race_setup.help_icons_on = 0;
            }
            /* B: back to the mode menu (its scene restarts) and the start flags of the course menu / machine map are
             * cleared. */
            if (decide < 0 && sel_may_cancel()) {
                s_next_submode = SMD_SEL_MODE;
                g_race_setup.flags &= ~RACE_SETUP_FLAG_START_MACHINE;
                g_race_setup.flags &= ~RACE_SETUP_FLAG_START_COURSE;
                if (sel_scene_get_step(&g_race_setup, SMD_SEL_MODE) == 0) {
                    s_course_back = 1;
                }
                sound_se_play(SEL_SE_CANCEL);
                sel_scene_reset(&g_race_setup, (s16)s_next_submode);
            }
            /* Fade out after any decision. */
            if (decide != 0) {
                sel_fade_out();
            }
        } else {
            /* Other modes: step 0 the course list (cup) menu, step 1 the course menu. */
            switch (step) {
                case 0:
                    sel_course_cup_menu(&g_race_setup);
                    decide = sel_read_decide(RACE_SETUP_EVENT_CUP, SEL_DECIDE_PLAIN);
                    /* A: queue the preview stages of the list's six courses and fade out. */
                    if (decide > 0) {
                        s_course_confirm = 1;
                        sound_se_play(SEL_SE_DECIDE);
                        stage_request_sel_files(0);
                        sel_fade_out();
                        return;
                    }
                    /* Once that fade-out has ended: fade in again and go on to the records or to the course menu. */
                    if (s_course_confirm > 0) {
                        fade_start(1, (u8)s_fade_frames, s_tasks2);
                        s_disp_frames = 0;
                        s_course_confirm = 0;
                        /* Time Attack's records item: the record screen; else step 1, the course menu. */
                        if (g_race_setup.flags & RACE_SETUP_FLAG_RECORDS) {
                            s_next_submode = SMD_SEL_RECORD;
                            sel_stamp_ready();
                            sel_fade_out();
                            sel_timer_set(0);
                        } else {
                            sel_scene_next_step(&g_race_setup, g_game_submode);
                            sel_course_select_first(&g_race_setup);
                        }
                    }
                    /* B cancels the cup step back to the mode menu, unless the module starts at the course menu. */
                    if (decide < 0 && sel_may_cancel() && !(g_race_setup.flags & RACE_SETUP_FLAG_START_COURSE)) {
                        s_next_submode = SMD_SEL_MODE;
                        g_race_setup.flags &= ~RACE_SETUP_FLAG_START_MACHINE;
                        g_race_setup.flags &= ~RACE_SETUP_FLAG_START_COURSE;
                        if (sel_scene_get_step(&g_race_setup, SMD_SEL_MODE) == 0) {
                            s_course_back = 1;
                        }
                        sel_stamp_ready();
                        sel_fade_out();
                        sound_se_play(SEL_SE_CANCEL);
                        sel_scene_reset(&g_race_setup, (s16)s_next_submode);
                    }
                    break;
                /* Step 1: the course menu. */
                case 1:
                    /* Time Attack: Y of controller 1 starts loading the ghosts of the memory cards. */
                    if (g_race_setup.mode == RACE_SETUP_MODE_TIME_ATTACK && (g_pad_buttons[0].pressed & PAD_BUTTON_Y)) {
                        ghost_list_load();
                        break;
                    }
                    sel_course_course_menu(&g_race_setup);
                    decide = sel_read_decide(RACE_SETUP_EVENT_COURSE, SEL_DECIDE_TIMEOUT);
                    /* A: the machine map (or the custom machine loading, as in the Grand Prix). */
                    if (decide > 0) {
                        slots = sel_memcard_slots();
                        s_memcard_slots_change = slots;
                        s_memcard_slots = slots;
                        if ((g_race_setup.flags & RACE_SETUP_FLAG_LOAD_CARD_CUSTOMS) && slots != 0) {
                            s_next_submode = SMD_SEL_CUST_LOAD;
                        } else {
                            s_memcard_slots_change = 0;
                            s_memcard_slots = 0;
                            s_next_submode = SMD_SEL_MACHINE;
                        }
                        sel_stamp_ready();
                        sel_fade_out();
                        sound_se_play(SEL_SE_DECIDE);
                        sel_timer_set(0);
                        g_race_setup.help_icons_on = 0;
                    }
                    /* B: fade out; s_course_confirm -1 brings back the course list menu after it. */
                    if (decide < 0 && sel_may_cancel()) {
                        s_course_confirm = -1;
                        sel_fade_out();
                        sound_se_play(SEL_SE_CANCEL);
                        return;
                    }
                    /* Once that fade-out has ended: fade in, back to step 0, and bitmap pool 3 is opened again. */
                    if (s_course_confirm < 0) {
                        fade_start(1, (u8)s_fade_frames, s_tasks2);
                        s_disp_frames = 0;
                        s_course_confirm = 0;
                        sel_scene_prev_step(&g_race_setup, g_game_submode);
                        load_request_aram_reset();
                        bitmap_pool_close(3);
                        bitmap_pool_open(3, 0);
                    }
                    break;
            }
        }
    }
end:
    /* While the ghosts load (or on the frame they are taken) no scene change is requested. */
    if (!ok) {
        g_game_next_submode = -1;
    }
}

/* Leaving the course menu (SMD_SEL_COURSE): waits for the loads, makes the chosen ghosts those of the race, ends
 * the display task and frees the course preview; in the arcade mode player 0 gets machine 6. */
/* @orig sel 0x00003268 */
void sel_course_exit(void) {
    /* B went back to the mode menu at its step 0 (s_course_back): no mode is chosen any more. */
    if (s_course_back == 1) {
        s_course_back = 0;
        g_race_setup.mode = RACE_SETUP_MODE_NONE;
    }
    /* Bitmap pool 3 is opened by the course menu outside the Grand Prix only. */
    if (g_race_setup.mode != RACE_SETUP_MODE_GRAND_PRIX) {
        bitmap_pool_close(3);
    }
    sel_wait_loading();
    ghost_list_take_selection();
    sel_disp_kill();
    /* The course preview, unless the machine map is printed as text (RACE_SETUP_FLAG_NO_MODELS, which nothing sets). */
    if (!(g_race_setup.flags & RACE_SETUP_FLAG_NO_MODELS)) {
        stage_free_sel();
    }
    sel_course_exit_hook(&g_race_setup);
    /* Arcade mode: force the first player onto machine 6. */
    if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
        g_race_setup.players[0].machine = 6;
    }
}

/* ---------------------------------------------------------------------------------------------- */
/* SMD_SEL_MACHINE: the machine map                                                               */
/* ---------------------------------------------------------------------------------------------- */

/* The machine map: the custom machines of the memory cards are forgotten unless coming back from
 * their loading (or the map itself), the map is filled (the arcade map with RACE_SETUP_FLAG_AX
 * unless g_sel_map_full), the custom and special machines marked, the players' machines checked, the
 * views and displays created and the custom machines' views made. */
/* @orig sel 0x00003350 */
void sel_machine_init(void) {
    /* s_player_mask (SelMachineSetup.gma_mask) per player count 0..4. */
    const u32 masks[5] = {0x80000000, 0x80000000, 0x40000000, 0x20000000, 0x20000000};
    u32 card[2];
    s16 views;
    s16 i;

    views = 4;
    bitmap_unload_ctgr(BITMAP_CTGR_SELAF);
    /* The machine models, unless back from the custom machine loading (or RACE_SETUP_FLAG_NO_MODELS, which nothing
     * sets). */
    if (!(g_race_setup.flags & RACE_SETUP_FLAG_NO_MODELS) && g_game_prev_submode != SMD_SEL_CUST_LOAD) {
        sel_machine_models_load(s_machine_models);
    }
    /* Forget the custom machines and the players' waits unless back from the custom machine loading or the map
     * itself. */
    if (g_game_prev_submode != SMD_SEL_CUST_LOAD && g_game_prev_submode != SMD_SEL_MACHINE) {
        for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
            mem_set_fast(&((CustomMachine*)game_get_custom_machines())[i], 0, sizeof(CustomMachine));
            sel_wait_clear(&sel_scene_work(g_game_submode)->waits[i]);
        }
        for (i = 0; i < SEL_CUSTOM_NUM; i++) {
            mem_set_fast(&s_custom_machines[i], 0, sizeof(CustomMachine));
        }
        s_custom_card_b = 0;
        s_custom_card_a = 0;
    }
    /* Slot A's custom machines (records 0..3) are not loaded: forget them. */
    if (s_custom_card_a == 0) {
        for (i = 41; i <= 44; i++) {
            mem_set_fast(&s_custom_machines[i - SEL_MACHINE_CUSTOM_FIRST], 0, sizeof(CustomMachine));
        }
    }
    /* The same for slot B (records 4..7). */
    if (s_custom_card_b == 0) {
        for (i = 45; i <= 48; i++) {
            mem_set_fast(&s_custom_machines[i - SEL_MACHINE_CUSTOM_FIRST], 0, sizeof(CustomMachine));
        }
    }
    g_sel_car_map_cols = SEL_MAP_COLS;
    g_sel_car_map_rows = SEL_MAP_ROWS;
    /* The arcade map (its first SEL_MAP_ROWS_AX rows) in the arcade mode unless g_sel_map_full, else the full map. */
    if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
        if (g_sel_map_full == 0) {
            g_sel_car_map_cols = SEL_MAP_COLS;
            g_sel_car_map_rows = SEL_MAP_ROWS_AX;
            machine_map_init(s_car_map_ax, (s16)(sizeof(s_car_map_ax) / sizeof(s_car_map_ax[0])), &g_sel_car_map,
                        SEL_MAP_ROWS_AX, SEL_MAP_COLS);
        } else {
            machine_map_init(s_car_map_full, (s16)(sizeof(s_car_map_full) / sizeof(s_car_map_full[0])), &g_sel_car_map,
                        SEL_MAP_ROWS, SEL_MAP_COLS);
        }
    } else {
        machine_map_init(s_car_map_full, (s16)(sizeof(s_car_map_full) / sizeof(s_car_map_full[0])), &g_sel_car_map,
                    SEL_MAP_ROWS, SEL_MAP_COLS);
    }
    /* The arcade machine (arcade mode only) and the custom machines' cells of the map. */
    sel_init_ax_machine();
    sel_map_show_ax_machine();
    sel_map_mark_custom_machines();
    sel_map_mark_player_customs();
    sel_set_custom_machines(s_custom_machines);
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        s_rob_task_ids[i][0] = -1;
        s_car_task_ids[i] = -1;
        s_rob_task_ids[i][1] = -1;
    }
    s_player_mask = masks[g_race_setup.player_count];
    /* No players (only the debug menus allow it): leave the module; the main port gets machine 6. */
    if (g_race_setup.player_count == 0) {
        g_race_setup.players[0].machine = -1;
        g_race_setup.flags |= RACE_SETUP_FLAG_LEAVE;
        g_race_setup.players[1].machine = -1;
        g_race_setup.players[2].machine = -1;
        g_race_setup.players[3].machine = -1;
        g_race_setup.players[g_race_setup.main_port].machine = 6;
    } else {
        /* Every taking-part player gets a machine (sel_check_machines). */
        sel_check_machines();
    }
    /* One player: one view. */
    if (g_race_setup.flags & RACE_SETUP_FLAG_ONE_PLAYER) {
        views = 1;
    }
    /* The views and displays of the machines (not with RACE_SETUP_FLAG_NO_MODELS, which nothing sets). */
    if (!(g_race_setup.flags & RACE_SETUP_FLAG_NO_MODELS)) {
        /* Rebuild the views unless returning from custom-machine loading. */
        if (g_game_prev_submode != SMD_SEL_CUST_LOAD) {
            sel_views_init(s_views_one, 1, video_get_fb_width(), 480);
            /* Arcade map: full-screen views; the second set only with RACE_SETUP_FLAG_AX_PILOT_MOTIONS (nothing sets
             * it). */
            if ((g_race_setup.flags & RACE_SETUP_FLAG_AX) && g_sel_map_full == 0) {
                sel_views_init(s_views, views, video_get_fb_width(), 480);
                if (g_race_setup.flags & RACE_SETUP_FLAG_AX_PILOT_MOTIONS) {
                    sel_views_init(s_views2, views, video_get_fb_width(), 480);
                } else {
                    sel_views_init(s_views2, views, (u16)(video_get_fb_width() / 2), 240);
                }
            } else {
                /* Otherwise use half-size views; pilot pictures skip the second view. */
                sel_views_init(s_views, views, (u16)(video_get_fb_width() / 2), 240);
                if (!(g_race_setup.flags & RACE_SETUP_FLAG_PILOT_PICTURES)) {
                    sel_views_init(s_views2, views, (u16)(video_get_fb_width() / 2), 240);
                }
            }
            if (g_race_setup.flags & RACE_SETUP_FLAG_PILOT_PICTURES) {
                bitmap_load_ctgr(BITMAP_CTGR_SELFA);
            }
        }
        /* Create the custom and player machine displays. */
        sel_machine_disps_create(s_custom_disp, s_player_disp);
    }
    /* Start the display task if it is not already running. */
    event_set_list(s_tasks2);
    if (s_disp_task == -1) {
        s_disp_task = event_add("SelCarMapDisp", sel_car_map_disp, NULL, SEL_DISP_LEVEL);
    }
    /* Fade in; no next scene and no map toggle yet; the map goes on by itself after 90 frames. */
    fade_start(1, (u8)s_fade_frames, s_tasks2);
    s_disp_frames = 0;
    s_next_submode = -1;
    s_map_toggle = -1;
    s_machine_wait = 90;
    /* The set-up timer (arcade mode only) starts at 720 frames, unless the map itself restarted. */
    if (g_game_prev_submode != SMD_SEL_MACHINE) {
        sel_timer_set(720);
    }
    sel_scene_base()->waiting_opponent = 0;
    /* The machine map's sound plays when the card with the game data is known. */
    if (memcard_get_game_serial(card) == 1) {
        sound_se_play(SEL_SE_MACHINE);
    }
    g_race_setup.help_icons_on = 1;
    /* Arcade mode: views for slot B's custom machines (records 4..7); the clear just below forgets them again. */
    if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
        sel_custom_views_clear();
        sel_machine_model_slots_clear();
        for (i = 4; i < 8; i++) {
            if (s_custom_machines[i].emblem_count != 0) {
                sel_custom_view_create((u8)i, s_custom_machines, s_custom_color);
            }
        }
    }
    /* The views of the custom machines of both slots (records 0..7) whose emblem_count is not 0. */
    sel_custom_views_clear();
    sel_machine_model_slots_clear();
    for (i = 0; i < 8; i++) {
        if (s_custom_machines[i].emblem_count != 0) {
            if (s_custom_machines[i].flags & CUSTOM_MACHINE_FLAG_PARTS) {
                sel_custom_view_create((u8)i, s_custom_machines, s_custom_color);
            } else {
                sel_custom_view_create((u8)i, s_custom_machines, 1);
            }
        }
    }
    /* Show the emblem and the custom machines. */
    emblem_show();
    sel_custom_show();
}

/* The arcade machine (custom record SEL_CUSTOM_AX, machine 0x31): only in the arcade mode; its parts
 * and their colours are set up the first time. */
/* @orig sel 0x00003954 */
void sel_init_ax_machine(void) {
    CustomMachine* ax = &s_custom_machines[SEL_CUSTOM_AX];
    s16 i;
    s16 j;

    if (!(g_race_setup.flags & RACE_SETUP_FLAG_AX)) {
        ax->flags &= ~(CUSTOM_MACHINE_FLAG_VALID | CUSTOM_MACHINE_FLAG_PARTS);
        return;
    }
    if ((ax->flags & CUSTOM_MACHINE_FLAG_VALID) && (ax->flags & CUSTOM_MACHINE_FLAG_PARTS)) {
        return;
    }
    ax->flags |= CUSTOM_MACHINE_FLAG_VALID | CUSTOM_MACHINE_FLAG_PARTS;
    ax->id = SEL_MACHINE_AX;
    for (i = 0; i < SEL_PART_NUM; i++) {
        ax->parts[i].color_id = (u8)sel_get_part_of_kind_flags((s16)ax_machine_get_part(i), i, 0x80000000);
    }
    ax->base_machine = (u8)ax_machine_get_part(i);
    for (i = 0; i < SEL_PART_NUM; i++) {
        for (j = 0; j < SEL_PART_COLOR_NUM; j++) {
            ax->parts[i].color[j] = sel_color_from_u32(machine_color_get_default(ax->parts[i].color_id, j));
        }
    }
}

/* In the arcade mode the arcade machine's cell of the map is shown once the machine is set up. */
/* @orig sel 0x00003A98 */
void sel_map_show_ax_machine(void) {
    /* port: the console leaves row / col as they were on the stack when the machine is not on the map. */
    s16 row = 0;
    s16 col = 0;

    if (!(g_race_setup.flags & RACE_SETUP_FLAG_AX)) {
        return;
    }
    if (!(s_custom_machines[SEL_CUSTOM_AX].flags & CUSTOM_MACHINE_FLAG_VALID)) {
        return;
    }
    if (!(s_custom_machines[SEL_CUSTOM_AX].flags & CUSTOM_MACHINE_FLAG_PARTS)) {
        return;
    }
    machine_map_find(&row, &col, SEL_MACHINE_AX, 0, &g_sel_car_map, g_sel_car_map_rows, g_sel_car_map_cols);
    g_sel_car_map.cells[row][col].flags &= ~SEL_MAP_CELL_HIDDEN;
}

/* Marks the cells of the custom machines 41..48; the cells of the machines a memory card provides
 * are shown. */
/* @orig sel 0x00003B44 */
void sel_map_mark_custom_machines(void) {
    /* port: the console leaves row / col as they were on the stack when a machine is not on the map. */
    s16 row = 0;
    s16 col = 0;
    s16 machine;
    CustomMachine* custom;

    for (machine = SEL_MACHINE_CUSTOM_FIRST; machine <= SEL_MACHINE_CUSTOM_LAST; machine++) {
        machine_map_find(&row, &col, machine, 0, &g_sel_car_map, g_sel_car_map_rows, g_sel_car_map_cols);
        custom = &s_custom_machines[machine - SEL_MACHINE_CUSTOM_FIRST];
        g_sel_car_map.cells[row][col].flags |= SEL_MAP_CELL_CUSTOM;
        if (custom->flags & CUSTOM_MACHINE_FLAG_VALID) {
            custom->id = (u8)machine;
            g_sel_car_map.cells[row][col].flags &= ~SEL_MAP_CELL_HIDDEN;
        }
    }
}

/* Marks the cells of the players' own custom machines (SEL_MACHINE_PLAYER_CUSTOM + player; not with
 * RACE_SETUP_FLAG_ONE_PLAYER). */
/* @orig sel 0x00003C14 */
void sel_map_mark_player_customs(void) {
    /* port: the console leaves row / col as they were on the stack when a machine is not on the map. */
    s16 row = 0;
    s16 col = 0;

    if (g_race_setup.flags & RACE_SETUP_FLAG_ONE_PLAYER) {
        return;
    }
    machine_map_find(&row, &col, SEL_MACHINE_PLAYER_CUSTOM, 0, &g_sel_car_map, g_sel_car_map_rows, g_sel_car_map_cols);
    g_sel_car_map.cells[row][col].flags |= SEL_MAP_CELL_PLAYER_CUSTOM;
    machine_map_find(&row, &col, SEL_MACHINE_PLAYER_CUSTOM + 1, 0, &g_sel_car_map, g_sel_car_map_rows,
                     g_sel_car_map_cols);
    g_sel_car_map.cells[row][col].flags |= SEL_MAP_CELL_PLAYER_CUSTOM;
    machine_map_find(&row, &col, SEL_MACHINE_PLAYER_CUSTOM + 2, 0, &g_sel_car_map, g_sel_car_map_rows,
                     g_sel_car_map_cols);
    g_sel_car_map.cells[row][col].flags |= SEL_MAP_CELL_PLAYER_CUSTOM;
    machine_map_find(&row, &col, SEL_MACHINE_PLAYER_CUSTOM + 3, 0, &g_sel_car_map, g_sel_car_map_rows,
                     g_sel_car_map_cols);
    g_sel_car_map.cells[row][col].flags |= SEL_MAP_CELL_PLAYER_CUSTOM;
}

/* The memory card slots with a usable card: bit 0 slot A, bit 1 slot B (only after the boot check). */
/* @orig sel 0x00003D64 */
s16 sel_memcard_slots(void) {
    s16 slots = 0;

    if (g_memcard_boot_check == 1 && memcard_has_card(0) == 1) {
        slots |= 1;
    }
    if (g_memcard_boot_check == 1 && memcard_has_card(1) == 1) {
        slots |= 2;
    }
    return slots;
}

/* Creates the view of custom machine record `player` of `machines` (records whose emblem_count is 1..4):
 * a model of its own (a copy of its base machine's model, or for records with
 * CUSTOM_MACHINE_FLAG_PARTS the record's display) in colour `color`, handed to bg_cas 0xFD844. */
/* @orig sel 0x00003DE0 */
void sel_custom_view_create(u8 player, CustomMachine* machines, s16 color) {
    CustomMachine* custom = &machines[player];
    SelCustomView* view;
    SelMachineModel* model;
    u8 id;

    if (!(custom->flags & CUSTOM_MACHINE_FLAG_VALID)) {
        return;
    }
    if (custom->emblem_count > 4 || custom->emblem_count == 0) {
        return;
    }
    sel_custom_view_alloc(player);
    sel_machine_model_slot_alloc(player);
    view = sel_custom_view_get(player);
    model = sel_machine_model_slot_get(player);
    id = custom->id;
    if (custom->flags & CUSTOM_MACHINE_FLAG_PARTS) {
        model->flags |= 0x04000000;
        model->custom = &s_custom_disp[player];
    } else {
        custom->id = custom->base_machine;
        *model = s_machine_models[custom->base_machine];
    }
    model->model_slot = color;
    model->emblem_set = car_emblem_load(custom, (s16)sel_ppc_slw(1, model->model_slot));
    view->model = model;
    view->proj_num = 4;
    view->is_ready = emblem_view_is_ready;
    view->draw_depth = emblem_draw_depth_model;
    view->draw_part = emblem_draw_part;
    view->skip_draw = 0;
    emblem_view_setup(custom, view);
    custom->id = id;
}

/* The machine map: sel_machine_map_update runs the map (1: the players have chosen, -1: back, 2: the map is
 * switched); with a memory card the custom machines may be loaded (SMD_SEL_CUST_LOAD), by inserting
 * a card or with Y. */
/* @orig sel 0x00003F54 */
void sel_machine_update(void) {
    s16 result;
    s16 slots;
    s16 decide;
    s16 i;
    s32 next;

    if (sel_scene_busy()) {
        return;
    }
    /* The fade-out has ended: go to the chosen scene; a pending map switch flips g_sel_map_full. */
    if (s_next_submode != -1) {
        next = s_next_submode;
        g_game_next_submode = (s16)next;
        s_next_submode = -1;
        if (s_map_toggle != -1) {
            s_map_toggle = -1;
            g_sel_map_full = g_sel_map_full == 0;
        }
        return;
    }
    result = sel_machine_map_update(&g_race_setup);
    /* Non-arcade mode: check the memory card slots. */
    if (!(g_race_setup.flags & RACE_SETUP_FLAG_AX)) {
        slots = sel_memcard_slots();
        s_memcard_slots_change = slots - s_memcard_slots;
        if (slots != 0) {
            s_memcard_slots_change = slots;
            /* With RACE_SETUP_FLAG_LOAD_CARD_CUSTOMS (nothing sets it) a card goes straight to the custom machine
             * loading. */
            if (g_race_setup.flags & RACE_SETUP_FLAG_LOAD_CARD_CUSTOMS) {
                sound_se_play(SEL_SE_DECIDE);
                s_next_submode = SMD_SEL_CUST_LOAD;
                mode_set_draw_early(1);
                sel_custom_hide();
                emblem_hide();
                s_memcard_slots = slots;
                if (s_load_buffer_free_queued == 0) {
                    load_request_default_buffer();
                    s_load_buffer_free_queued = 1;
                    load_request_call(sel_load_buffer_free, &s_load_buffer);
                }
            } else if (result == 0) {
                /* Else, while the players choose: count the players holding Y. */
                decide = 0;
                for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
                    /* Skip controllers with no device. */
                    if (g_pad_status_raw[i].err == PAD_ERR_NO_CONTROLLER) {
                        continue;
                    }
                    /* Only players who may go back with B (cancel_mask). */
                    if (!(g_race_setup.cancel_mask & (0x80000000u >> i))) {
                        continue;
                    }
                    if (g_pad_buttons[i].held & PAD_BUTTON_Y) {
                        decide++;
                    }
                    if (g_pad_buttons[i].held & PAD_BUTTON_Y) {
                        sel_set_player_event(i, RACE_SETUP_EVENT_CLASS, 1);
                    }
                }
                /* Y held: on to the custom machine loading. */
                if (decide != 0) {
                    sound_se_play(SEL_SE_DECIDE);
                    sel_custom_hide();
                    emblem_hide();
                    s_next_submode = SMD_SEL_CUST_LOAD;
                    mode_set_draw_early(1);
                    s_memcard_slots = slots;
                    if (s_load_buffer_free_queued == 0) {
                        load_request_default_buffer();
                        s_load_buffer_free_queued = 1;
                        load_request_call(sel_load_buffer_free, &s_load_buffer);
                    }
                    return;
                }
            }
        }
        /* A scene was queued above; leave now. */
        if (s_next_submode != -1) {
            return;
        }
    }
    /* While the players choose, the wait stays at 90 frames. */
    if (result == 0) {
        s_machine_wait = 90;
    }
    /* All have chosen: after the 90 frames, on to SMD_SEL_START_YOUR_ENGINE (Grand Prix) or the race settings
     * (SMD_SEL_CONFIG); the Grand Prix fades the music out. */
    if (result == 1) {
        if (s_machine_wait-- > 0) {
            return;
        }
        s_next_submode = (g_race_setup.flags & RACE_SETUP_FLAG_GRAND_PRIX) ? SMD_SEL_START_YOUR_ENGINE : SMD_SEL_CONFIG;
        sel_fade_out();
        sel_stamp_ready();
        if (g_race_setup.mode == RACE_SETUP_MODE_GRAND_PRIX) {
            g_sound_bgm_flags |= SOUND_BGM_FADE_OUT_0 | SOUND_SE_FADE_OUT;
        }
    } else if (result == -1) {
        /* Out of the map: back to the course menu (the story set-up also sets RACE_SETUP_FLAG_BACK_TO_TITLE). */
        if (g_race_setup.flags & RACE_SETUP_FLAG_STORY_SETUP) {
            g_race_setup.flags |= RACE_SETUP_FLAG_BACK_TO_TITLE;
        }
        s_next_submode = SMD_SEL_COURSE;
        sel_fade_out();
        sel_stamp_ready();
    } else if (result == 2) {
        /* A map switch (sel_machine_map_update never returns 2): the map scene restarts with g_sel_map_full flipped. */
        if ((f64)s_machine_wait == 90.0) {
            s_next_submode = SMD_SEL_MACHINE;
            sel_fade_out();
            sel_stamp_ready();
            s_map_toggle = 1;
        }
    }
}

/* Leaving the machine map (SMD_SEL_MACHINE): stops the fade, waits for the loads and frees the views and displays;
 * most of it stays when the custom machine loading (SMD_SEL_CUST_LOAD) comes next. */
/* @orig sel 0x0000436C */
void sel_machine_exit(void) {
    s16 i;
    s16 views;

    /* Stop the fade; wait for the loads, the sound streams and the drawing. */
    fade_stop();
    sel_wait_loading();
    /* On to the race settings (SMD_SEL_CONFIG): the players' waits of this scene are cleared. */
    if (g_game_next_submode == SMD_SEL_CONFIG) {
        for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
            sel_wait_clear(&sel_scene_work(g_game_submode)->waits[i]);
        }
    }
    /* Kill the display task unless loading a custom machine. */
    if (g_game_next_submode != SMD_SEL_CUST_LOAD) {
        sel_disp_kill();
    }
    sel_machine_exit_hook(&g_race_setup);
    /* The views (not before the custom machine loading); one view with RACE_SETUP_FLAG_ONE_PLAYER. */
    if (!(g_race_setup.flags & RACE_SETUP_FLAG_NO_MODELS) && g_game_next_submode != SMD_SEL_CUST_LOAD) {
        views = 4;
        if (g_race_setup.flags & RACE_SETUP_FLAG_ONE_PLAYER) {
            views = 1;
        }
        sel_views_free(s_views2, views);
        sel_views_free(s_views, views);
        sel_views_free(s_views_one, 1);
        if (g_race_setup.flags & RACE_SETUP_FLAG_PILOT_PICTURES) {
            bitmap_unload_ctgr(BITMAP_CTGR_SELFA);
        }
    }
    sel_machine_disps_free(s_custom_disp, s_player_disp);
    /* Unless the custom machine loading follows: the custom machine table is game.c's per-player records
     * again, and their part colours are built. */
    if (g_game_next_submode != SMD_SEL_CUST_LOAD) {
        sel_set_custom_machines(game_get_custom_machines());
        sel_init_part_colors();
    }
    /* In AX, force the slider to 50 for machine 6 and apply it. */
    if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
        if (g_race_setup.players[0].machine == 6) {
            g_race_setup.slider[0] = 50;
        }
        sound_slider_set(g_race_setup.slider[0], 0);
    }
    /* Free the custom machine views and model slots: in the arcade mode, and (hiding the emblem too) in VS Battle,
     * Grand Prix, Practice and Time Attack. */
    if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
        sel_custom_views_free();
        sel_machine_model_slots_free();
    } else if ((u16)g_race_setup.mode <= RACE_SETUP_MODE_GRAND_PRIX || g_race_setup.mode == RACE_SETUP_MODE_PRACTICE ||
               g_race_setup.mode == RACE_SETUP_MODE_TIME_ATTACK) {
        sel_custom_views_free();
        sel_machine_model_slots_free();
        emblem_hide();
    }
}

/* ---------------------------------------------------------------------------------------------- */
/* SMD_SEL_START_YOUR_ENGINE                                                                      */
/* ---------------------------------------------------------------------------------------------- */

/* Start of SMD_SEL_START_YOUR_ENGINE (after the Grand Prix machine map): its display task and bitmaps, and the
 * requests of the files of the cup's machines (game_preload_cup_machines). */
/* @orig sel 0x00004568 */
void sel_engine_init(void) {
    sel_disp_start("SelStartYourEngineDisp", sel_engine_disp);
    s_next_submode = -1;
    bitmap_load_ctgr(BITMAP_CTGR_GRA);
    bitmap_load_ctgr(BITMAP_CTGR_SELGF);
    game_preload_cup_machines();
}

/* After 300 frames, or with A of the main controller, once nothing loads any more: the race starts. */
/* @orig sel 0x00004600 */
void sel_engine_update(void) {
    s32 next;

    if (sel_scene_busy()) {
        return;
    }
    if (s_next_submode != -1) {
        next = s_next_submode;
        s_next_submode = -1;
        g_game_next_submode = (s16)next;
        return;
    }
    if ((u32)g_submode_frame_count <= 300 && !(g_pad_buttons[g_race_setup.main_port].pressed & PAD_BUTTON_A)) {
        return;
    }
    if (load_is_loading()) {
        return;
    }
    g_race_setup.flags |= RACE_SETUP_FLAG_LEAVE;
    fade_start(0, (u8)s_fade_frames, s_tasks2);
    s_disp_frames = 0;
    sel_stamp_ready();
}

/* Leaving SMD_SEL_START_YOUR_ENGINE: waits for the loads, unloads bitmap category BITMAP_CTGR_GRA and ends the
 * display task. */
/* @orig sel 0x0000472C */
void sel_engine_exit(void) {
    sel_wait_loading();
    bitmap_unload_ctgr(BITMAP_CTGR_GRA);
    sel_disp_kill();
}

/* ---------------------------------------------------------------------------------------------- */
/* SMD_SEL_RECORD: the records of a course                                                        */
/* ---------------------------------------------------------------------------------------------- */

/* Start of the record screen (SMD_SEL_RECORD): its display task, the records of the chosen course list
 * (sel_rec_init) and the code input; a cup's code shows its ranking password, hidden at the start. */
/* @orig sel 0x00004790 */
void sel_record_init(void) {
    sel_disp_start("SelRecordDisp", sel_record_disp);
    s_next_submode = -1;
    sel_rec_init();
    code_input_init(&s_record_code_set);
    sel_scene_base()->show_password = 0;
}

/* The record screen: the button code of the course's cup (codes 0..4 for the cups 1..5) shows the
 * ranking password (record code) of the course's best record (sel_record_disp_code) instead of the
 * name entry; B leaves it, or goes back to the course menu. */
/* @orig sel 0x00004838 */
void sel_record_update(void) {
    u32 card[2];
    u16 code;
    s16 cup;
    s16 index;
    s32 busy;
    s32 next;

    code = code_input_update();
    sel_cup_find_course(g_sel_record_course, &cup, &index);
    if (memcard_get_busy() != 0) {
        return;
    }
    if ((code == 0 && cup == 1) || (code == 1 && cup == 2) || (code == 2 && cup == 3) || (code == 3 && cup == 4) ||
        (code == 4 && cup == 5)) {
        if (memcard_get_game_serial(card) != 0) {
            sel_scene_base()->show_password = 1;
        }
    }
    if (sel_scene_busy()) {
        return;
    }
    if (s_next_submode != -1) {
        next = s_next_submode;
        s_next_submode = -1;
        g_game_next_submode = (s16)next;
        return;
    }
    if (sel_scene_base()->show_password == 0) {
        busy = sel_rec_update();
    } else {
        sel_ranking_records_select_course(&g_sel_record_course, g_race_setup.main_port);
        busy = 0;
    }
    if (busy != 0) {
        return;
    }
    if (code != 0xFFFF) {
        return;
    }
    if (!(g_pad_buttons[g_race_setup.main_port].pressed & PAD_BUTTON_B)) {
        return;
    }
    if (sel_scene_base()->show_password != 0) {
        sel_scene_base()->show_password = 0;
        return;
    }
    s_next_submode = SMD_SEL_COURSE;
    fade_start(0, (u8)s_fade_frames, s_tasks2);
    s_disp_frames = 0;
    sel_stamp_ready();
}

/* Leaving the record screen (SMD_SEL_RECORD): ends the display task and unloads what sel_rec_init loaded. */
/* @orig sel 0x00004A84 */
void sel_record_exit(void) {
    sel_disp_kill();
    sel_rec_exit();
}

/* ---------------------------------------------------------------------------------------------- */
/* The players' machines                                                                          */
/* ---------------------------------------------------------------------------------------------- */

/* Gives player `player` a machine if it takes part (a standard controller, WaveBird, wheel, or the
 * main controller) and fewer than RaceSetup.player_count players have one (`count`): its machine, or
 * the default one, moved on (with RACE_SETUP_FLAG_UNIQUE_MACHINES) to the next machine of the map no other
 * player has. Otherwise the player gets none. Returns the new count. */
/* @orig sel 0x00004AE0 */
s16 sel_pick_machine(s16 player, s16 count) {
    s64 used[PAD_MAX_CONTROLLERS];
    RaceSetupPlayer* me = &g_race_setup.players[player];
    s16 machine;
    s16 i;
    u32 type;

    machine = me->machine;
    if (machine == -1) {
        if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
            machine = s_default_machines_ax[player];
        } else {
            machine = s_default_machines[player];
        }
    }
    used[player] = 0;
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        if (player == i) {
            continue;
        }
        if (machine_map_contains(g_race_setup.players[i].machine, &g_sel_car_map, g_sel_car_map_rows, g_sel_car_map_cols) == 1) {
            /* the console shifts a 32-bit 1 (slw: 0 from 32 on) and sign-extends it */
            used[player] |= (s64)(s32)sel_ppc_slw(1, g_race_setup.players[i].machine);
        }
    }
    type = g_pad_type[player];
    /* SI_TYPE_GC alone: the steering wheel */
    if (type == SI_GC_CONTROLLER || type == SI_GC_RECEIVER || type == SI_GC_WAVEBIRD || type == SI_TYPE_GC ||
        player == g_race_setup.main_port) {
        if (g_race_setup.player_count > count) {
            if (g_race_setup.flags & RACE_SETUP_FLAG_UNIQUE_MACHINES) {
                while (machine_map_contains(machine, &g_sel_car_map, g_sel_car_map_rows, g_sel_car_map_cols) == 0 ||
                       ((s64)(s32)sel_ppc_slw(1, machine) & used[player]) != 0) {
                    machine = (s16)((machine + 1) % SEL_MACHINE_NUM);
                }
            }
            me->machine = machine;
            count++;
        } else {
            me->machine = -1;
            sel_wait_clear(&sel_scene_work(g_game_submode)->waits[player]);
        }
    } else {
        me->machine = -1;
        sel_wait_clear(&sel_scene_work(g_game_submode)->waits[player]);
    }
    return count;
}

/* Checks the players' machines on entering the machine map: machines that are not on the map are
 * dropped (or replaced by the default ones when a race kind was kept), the main player always has
 * one, players beyond RaceSetup.player_count none, then every taking part player gets one
 * (sel_pick_machine) until enough have; with RACE_SETUP_FLAG_MAP_PER_PLAYER or _MAP_FOLLOW the map cursors start
 * on the machines. */
/* @orig sel 0x00004D78 */
void sel_check_machines(void) {
    u8 port = g_race_setup.main_port;
    s16 i;
    s16 n;
    s16 count;
    s16 machine;

    /* The module started at the course menu or the machine map (the mode is kept): machines not on the map, and
     * custom ones (above 40), become the default ones; nothing else is checked. */
    if (g_race_setup.flags & (RACE_SETUP_FLAG_START_COURSE | RACE_SETUP_FLAG_START_MACHINE)) {
        for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
            machine = g_race_setup.players[i].machine;
            if (machine != -1 &&
                (machine > 40 || machine_map_contains(machine, &g_sel_car_map, g_sel_car_map_rows, g_sel_car_map_cols) == 0)) {
                g_race_setup.players[i].machine = s_default_machines[i];
                g_race_setup.slider[i] = 50;
                sound_slider_set(50, i);
            }
        }
        return;
    }
    /* No players (debug menus only): only the main port has a machine (6). */
    if (g_race_setup.player_count == 0) {
        g_race_setup.players[0].machine = -1;
        g_race_setup.players[1].machine = -1;
        g_race_setup.players[2].machine = -1;
        g_race_setup.players[3].machine = -1;
        g_race_setup.players[port].machine = 6;
    }
    /* Machines not on the map are dropped, except machines 0x36..0x39 when back from the custom machine loading
     * or the map itself. */
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        if (machine_map_contains(g_race_setup.players[i].machine, &g_sel_car_map, g_sel_car_map_rows, g_sel_car_map_cols) != 0) {
            sound_slider_set(g_race_setup.slider[i], i);
        } else if ((g_game_prev_submode == SMD_SEL_CUST_LOAD || g_game_prev_submode == SMD_SEL_MACHINE) &&
                   g_race_setup.players[i].machine >= 0x36 && g_race_setup.players[i].machine <= 0x39) {
            /* kept */
        } else {
            g_race_setup.players[i].machine = -1;
            g_race_setup.slider[i] = 50;
            sound_slider_set(50, i);
        }
    }
    /* The main player always gets a machine. */
    if (g_race_setup.players[port].machine == -1) {
        if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
            g_race_setup.players[port].machine = s_default_machines_ax[port];
        } else {
            g_race_setup.players[port].machine = s_default_machines[port];
        }
        g_race_setup.slider[port] = 50;
        sound_slider_set(50, port);
    }
    /* Players beyond the player count lose their machine (the main port counts first). */
    n = 1;
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        if (i == port) {
            continue;
        }
        if (g_race_setup.players[i].machine == -1) {
            continue;
        }
        if (g_race_setup.player_count <= n) {
            g_race_setup.players[i].machine = -1;
            g_race_setup.slider[i] = 50;
            sound_slider_set(50, i);
        }
        n++;
    }
    /* The main port first, then the others: each taking part player gets a machine while fewer than the player count
     * have one (sel_pick_machine). */
    count = sel_pick_machine(port, 0);
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        if (i != port) {
            count = sel_pick_machine(i, count);
        }
    }
    /* Still too few: the first players without a machine get their default one. */
    while (count < g_race_setup.player_count) {
        for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
            if (g_race_setup.players[i].machine == -1) {
                g_race_setup.players[i].machine = s_default_machines[i];
                count++;
                break;
            }
        }
    }
    /* The map cursors start on the machines (RACE_SETUP_FLAG_MAP_PER_PLAYER / _MAP_FOLLOW; nothing sets them). */
    if (g_race_setup.flags & (RACE_SETUP_FLAG_MAP_PER_PLAYER | RACE_SETUP_FLAG_MAP_FOLLOW)) {
        for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
            if (g_race_setup.players[i].machine != -1) {
                machine_map_find(&g_race_setup.map_pos[i].row, &g_race_setup.map_pos[i].col,
                                 g_race_setup.players[i].machine, SEL_MAP_CELL_LOCKED | SEL_MAP_CELL_HIDDEN,
                                 &g_sel_car_map, g_sel_car_map_rows, g_sel_car_map_cols);
                mem_set_fast(g_race_setup.map_follow_count, 0, sizeof(g_race_setup.map_follow_count));
                mem_copy_fast(g_race_setup.map_remembered, g_race_setup.map_pos, sizeof(g_race_setup.map_pos));
            }
        }
    }
}

/* ---------------------------------------------------------------------------------------------- */
/* SMD_SEL_COM                                                                                    */
/* ---------------------------------------------------------------------------------------------- */

/* Start of SMD_SEL_COM: its display task ("Now receiving players' data.") fades in. */
/* @orig sel 0x00005148 */
void sel_com_init(void) { sel_disp_start("SelComDisp", sel_com_disp); }

/* SMD_SEL_COM goes on to the race settings (SMD_SEL_CONFIG) at once. */
/* @orig sel 0x000051BC */
void sel_com_update(void) { g_game_next_submode = SMD_SEL_CONFIG; }

/* Leaving SMD_SEL_COM: ends the display task and sets the players and racers of the chosen mode
 * (sel_com_setup_racers, the same code as sel_setup_racers). */
/* @orig sel 0x000051CC */
void sel_com_exit(void) {
    sel_disp_kill();
    sel_com_setup_racers(&g_race_setup);
}

/* ---------------------------------------------------------------------------------------------- */
/* SMD_SEL_CONFIG: the machine set-up and the race settings                                       */
/* ---------------------------------------------------------------------------------------------- */

/* The machine set-up: the colours of the players' machines (random for the arcade machines, else the
 * ones saved last time), the set-up itself (sel_machine_setup_init), the views of the custom
 * machines, and the loading of the course and race files (the course of the story chapter for the
 * story mode's set-up). */
/* @orig sel 0x00005230 */
void sel_config_init(void) {
    const s32 story_courses[10] = {0, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2A, 0x2B, 0x2C, 0x2D};
    RaceSetupPlayer saved[PAD_MAX_CONTROLLERS];
    RaceSetupPlayer* player;
    CustomMachine* machines;
    s16 color;
    s16 i;
    u8 p;
    s32 prev_heap;
    u32 size;

    sel_wait_loading();
    if (g_race_setup.player_count == 0) {
        g_race_setup.players[0].machine = -1;
        g_race_setup.flags |= RACE_SETUP_FLAG_LEAVE;
        g_race_setup.players[1].machine = -1;
        g_race_setup.players[2].machine = -1;
        g_race_setup.players[3].machine = -1;
        g_race_setup.players[g_race_setup.main_port].machine = 6;
    }
    if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
        player = &g_race_setup.players[g_race_setup.main_port];
        if (player->machine == SEL_MACHINE_AX || player->machine < SEL_MACHINE_NUM) {
            g_rand_seed = g_rand_seed * 0x676A4B6Bu + 0x33CBu;
            color = (s16)((g_rand_seed >> 16) & 3);
            player->color_bit = (u8)(1 << color);
            sel_set_custom_part_colors((s16)car_get_main_player(), color);
        }
    }
    if (!(g_race_setup.flags & RACE_SETUP_FLAG_STORY_SETUP)) {
        /* the players of the last race, kept in the save data's header */
        mem_copy_fast(saved, memcard_save_header()->players, sizeof(saved));
        for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
            if (g_race_setup.players[i].machine == saved[i].machine) {
                g_race_setup.players[i].color_bit = saved[i].color_bit;
            }
        }
    } else {
        g_race_setup.players[0].color_bit = 1;
    }
    s_machine_setup.cars = s_cars;
    s_machine_setup.robs = s_robs;
    s_machine_setup.models = s_machine_models;
    s_machine_setup.disp = s_custom_disp;
    s_machine_setup.waits = sel_scene_work(g_game_submode)->waits;
    s_machine_setup.disp_shift = s_machine_gma;
    s_machine_setup.model_shift = s_machine_color;
    s_machine_setup.gma_mask = s_player_mask;
    s_machine_setup.views = s_views;
    s_machine_setup.views2 = s_views2;
    s_machine_setup.disp_task_priority = SEL_DISP_LEVEL;
    s_machine_setup.car_task_priority = SEL_DISP_LEVEL;
    s_machine_setup.color_mask = 0xF0000000;
    s_machine_setup.load_from_archives = 1;
    s_machine_setup.unk_60 = 1;
    sel_machine_setup_init(&s_machine_setup, s_tasks, s_tasks2, s_car_task_ids, &s_rob_task_ids[0][0], &s_disp_task);
    s_next_submode = -1;
    fade_start(1, (u8)s_fade_frames, s_tasks2);
    s_disp_frames = 0;
    sel_scene_base()->waiting_opponent = 0;
    if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
        sel_custom_views_clear();
        sel_machine_model_slots_clear();
        machines = game_get_custom_machines();
        sel_custom_view_create((u8)car_get_main_player(), machines, 1);
    } else if (g_race_setup.mode == RACE_SETUP_MODE_PRACTICE || g_race_setup.mode == RACE_SETUP_MODE_TIME_ATTACK) {
        sel_machine_model_slots_clear();
        sel_custom_views_clear();
        sel_custom_view_create(0, game_get_custom_machines(), 1);
        emblem_show();
    } else if (g_race_setup.mode == RACE_SETUP_MODE_VS_BATTLE) {
        sel_machine_model_slots_clear();
        sel_custom_views_clear();
        for (p = 0; p < PAD_MAX_CONTROLLERS; p++) {
            sel_custom_view_create(p, game_get_custom_machines(), 1);
        }
        emblem_show();
    }
    /* port: the console keeps the value alloc_use_game_heap leaves in r3, the previous current heap
     * (returned by heap_set_current), which is g_main_heap before the call. */
    prev_heap = g_main_heap;
    alloc_use_game_heap();
    size = (u32)heap_check(g_main_heap) - 0x10000;
    s_load_buffer = alloc_malloc(g_main_heap, size, s_file_name, 3168);
    load_request_buffer(s_load_buffer, size);
    if (g_race_setup.flags & RACE_SETUP_FLAG_STORY_SETUP) {
        load_request_aram_reset();
        load_request_call(sel_aram_mark, &g_game_aram_marks[0]);
        stage_request_files(story_courses[g_race_mode.kind], 1);
        bg_request_files(story_courses[g_race_mode.kind], 1);
        load_request_call(sel_aram_mark, &g_game_aram_marks[1]);
        g_game_aram_marks[2] = g_game_aram_marks[1];
        load_set_permanent_mode(TRUE);
        game_request_efcmdl();
        game_request_extra_gma(2);
        bitmap_prefetch_ctgr(BITMAP_CTGR_STO);
        bitmap_prefetch_ctgr(BITMAP_CTGR_VIEW);
        car_preload_crash_model();
        bitmap_prefetch_ctgr(BITMAP_CTGR_RAC);
        load_set_permanent_mode(FALSE);
        load_request_call(sel_aram_mark, &g_game_aram_marks[3]);
    } else {
        load_request_aram_next(g_game_aram_marks[0]);
        stage_request_files(g_race_setup.course, 1);
        bg_request_files(g_race_setup.course, 1);
        load_request_call(sel_aram_mark, &g_game_aram_marks[1]);
        g_game_aram_marks[2] = g_game_aram_marks[1];
        game_request_efcmdl();
        game_request_extra_gma(2);
        bitmap_prefetch_ctgr(BITMAP_CTGR_VIEW);
        load_request_call(sel_aram_mark, &g_game_aram_marks[3]);
    }
    load_request_default_buffer();
    s_load_buffer_free_queued = 1;
    load_request_call(sel_load_buffer_free, &s_load_buffer);
    heap_set_current(prev_heap);
}

/* Puts the cursor of the race settings on its last row (OK). */
/* @orig sel 0x00005780 */
void sel_settings_reset_row(RaceSetup* setup) { setup->settings_row = SEL_RACE_SETTING_OK; }

/* Up / down of the controllers that take part (with key repeat, D-pad or stick): -1 / +1 each. */
static s16 sel_read_up_down(void) {
    s16 move = 0;
    s16 i;
    u16 repeat;
    u16 stick;

    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        if (g_pad_status_raw[i].err == PAD_ERR_NO_CONTROLLER) {
            continue;
        }
        if (!(g_race_setup.cancel_mask & (0x80000000u >> i))) {
            continue;
        }
        if ((g_pad_buttons[i].repeat & PAD_BUTTON_UP) || (g_pad_buttons[i].stick_repeat & PAD_STICK_UP)) {
            move--;
        }
        if ((g_pad_buttons[i].repeat & PAD_BUTTON_DOWN) || (g_pad_buttons[i].stick_repeat & PAD_STICK_DOWN)) {
            move++;
        }
        repeat = g_pad_buttons[i].repeat;
        stick = g_pad_buttons[i].stick_repeat;
        if ((repeat & PAD_BUTTON_DOWN) || (stick & PAD_STICK_DOWN)) {
            sel_stamp_player(i);
        } else if ((repeat & PAD_BUTTON_UP) || (stick & PAD_STICK_UP)) {
            sel_stamp_player(i);
        }
    }
    return move;
}

/* Left / right of the controllers that take part (with key repeat, D-pad or stick): -1 / +1 each. */
static s16 sel_read_left_right(void) {
    s16 delta = 0;
    s16 i;
    u16 repeat;
    u16 stick;

    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        if (g_pad_status_raw[i].err == PAD_ERR_NO_CONTROLLER) {
            continue;
        }
        if (!(g_race_setup.cancel_mask & (0x80000000u >> i))) {
            continue;
        }
        if ((g_pad_buttons[i].repeat & PAD_BUTTON_LEFT) || (g_pad_buttons[i].stick_repeat & PAD_STICK_LEFT)) {
            delta--;
        }
        if ((g_pad_buttons[i].repeat & PAD_BUTTON_RIGHT) || (g_pad_buttons[i].stick_repeat & PAD_STICK_RIGHT)) {
            delta++;
        }
        repeat = g_pad_buttons[i].repeat;
        stick = g_pad_buttons[i].stick_repeat;
        if ((repeat & PAD_BUTTON_RIGHT) || (stick & PAD_STICK_RIGHT)) {
            sel_stamp_player(i);
        } else if ((repeat & PAD_BUTTON_LEFT) || (stick & PAD_STICK_LEFT)) {
            sel_stamp_player(i);
        }
    }
    return delta;
}

/* A setting changed or the cursor moved: the cursor sound, and the blinking starts again. */
static inline void sel_settings_moved(void) {
    sound_se_play(SEL_SE_CURSOR);
    g_frame_counter_c = 0;
}

/* Steps setting `*value` by `delta`, wrapping inside min..max. */
static inline void sel_settings_step(s16* value, s16 delta, s16 min, s16 max) {
    s16 old = *value;
    s32 v = old + delta;

    *value = v > max ? min : (v < min ? max : v);
    if (old != *value) {
        sel_settings_moved();
    }
}

/* The race settings menu of Practice (rows SEL_RACE_SETTING_*; the rows sel_race_setting_is_off_practice
 * reports are skipped). Returns 1 / -1 when OK was decided / left with A / B on its row, -1
 * with B elsewhere, else 0. */
/* @orig sel 0x0000578C */
s16 sel_practice_settings_menu(RaceSetup* setup) {
    s16 result = 0;
    s16 move;
    s16 decide;
    s16 delta;
    s16 old_row;
    s16 row;
    s16 old;
    s32 v;
    BOOL more;

    /* Whether the master class is unlocked; it sets the top class the cursor can choose. */
    more = progress_is_master_class_unlocked() != 0;
    /* Up / down moves the cursor (wrapping), past the rows that are off in Practice. */
    move = sel_read_up_down();
    old_row = setup->settings_row;
    if (move != 0) {
        do {
            v = setup->settings_row + move;
            setup->settings_row = v > SEL_RACE_SETTING_OK ? 0 : (v < 0 ? SEL_RACE_SETTING_OK : v);
        } while (sel_race_setting_is_off_practice(setup->settings_row) != 0);
    }
    /* Cursor moved: play the cursor sound and restart the blink. */
    if (old_row != setup->settings_row) {
        sel_settings_moved();
    }
    /* On the OK row, A/B decides the menu right away. */
    if (setup->settings_row == SEL_RACE_SETTING_OK) {
        decide = sel_read_decide(RACE_SETUP_EVENT_SETTINGS, SEL_DECIDE_PLAIN);
        if (decide != 0) {
            sound_se_play(SEL_SE_DECIDE);
        }
        return decide;
    }
    /* Off the OK row, A moves to OK and B leaves the menu. */
    decide = sel_read_decide(RACE_SETUP_EVENT_SETTINGS, SEL_DECIDE_PLAIN);
    if (decide < 0) {
        result = -1;
        sound_se_play(SEL_SE_CANCEL);
    } else if (decide > 0) {
        setup->settings_row = SEL_RACE_SETTING_OK;
        sound_se_play(SEL_SE_DECIDE);
    }
    delta = sel_read_left_right();
    row = setup->settings_row;
    /* Step the value of the selected row; class wraps between novice and the highest unlocked class. */
    switch (row) {
        case SEL_RACE_SETTING_CPU_NUM:
            sel_settings_step(&setup->practice_cpu_count, delta, 0, 29);
            break;
        case SEL_RACE_SETTING_MONITOR:
            sel_settings_step(&setup->vs_monitor_shows_map, delta, 0, 1);
            break;
        case SEL_RACE_SETTING_CPU:
            sel_settings_step(&setup->vs_with_cpu, delta, 0, 1);
            break;
        case SEL_RACE_SETTING_HANDICAP:
            sel_settings_step(&setup->vs_handicap_on, delta, 0, 1);
            break;
        case SEL_RACE_SETTING_SPLIT:
            sel_settings_step(&setup->vs_split_is_vertical, delta, 0, 1);
            break;
        case SEL_RACE_SETTING_RESTORE:
            sel_settings_step(&setup->practice_restore_on, delta, 0, 1);
            break;
        case SEL_RACE_SETTING_LAPS:
            sel_settings_step(&setup->practice_laps, delta, 0, 20);
            break;
        /* Class: wraps both ways between Novice and the top class open (Master once unlocked); kept in chosen_class. */
        case SEL_RACE_SETTING_CLASS:
            old = setup->race_class;
            v = old + delta;
            if (v > (more ? RACE_SETUP_CLASS_MASTER : RACE_SETUP_CLASS_EXPERT)) {
                setup->race_class = RACE_SETUP_CLASS_NOVICE;
            } else if (v >= 0) {
                setup->race_class = v;
            } else {
                setup->race_class = more ? RACE_SETUP_CLASS_MASTER : RACE_SETUP_CLASS_EXPERT;
            }
            if (old != setup->race_class) {
                sel_settings_moved();
            }
            setup->chosen_class = setup->race_class;
            break;
    }
    /* A moved the cursor to OK: the cursor sound and blink as for a move. */
    if (row != setup->settings_row) {
        sel_settings_moved();
    }
    return result;
}

/* The race settings menu of VS Battle (as sel_practice_settings_menu with other settings; the rows
 * sel_race_setting_is_off_vs reports are skipped). */
/* @orig sel 0x00005E94 */
s16 sel_vs_settings_menu(RaceSetup* setup) {
    s16 result = 0;
    s16 move;
    s16 decide;
    s16 delta;
    s16 old_row;
    s16 row;
    s32 v;

    /* Up / down moves the cursor (wrapping), past the rows that are off in VS Battle. */
    move = sel_read_up_down();
    old_row = setup->settings_row;
    if (move != 0) {
        do {
            v = setup->settings_row + move;
            setup->settings_row = v > SEL_RACE_SETTING_OK ? 0 : (v < 0 ? SEL_RACE_SETTING_OK : v);
        } while (sel_race_setting_is_off_vs(setup->settings_row) != 0);
    }
    if (old_row != setup->settings_row) {
        sel_settings_moved();
    }
    /* On the OK row, A/B ends the menu and returns the decide value. */
    if (setup->settings_row == SEL_RACE_SETTING_OK) {
        decide = sel_read_decide(RACE_SETUP_EVENT_SETTINGS, SEL_DECIDE_PLAIN);
        if (decide != 0) {
            sound_se_play(SEL_SE_DECIDE);
        }
        return decide;
    }
    /* On another row: B leaves the menu (-1), A moves the cursor to OK, left / right step the value. */
    decide = sel_read_decide(RACE_SETUP_EVENT_SETTINGS, SEL_DECIDE_PLAIN);
    if (decide < 0) {
        result = -1;
        sound_se_play(SEL_SE_CANCEL);
    } else if (decide > 0) {
        setup->settings_row = SEL_RACE_SETTING_OK;
        sound_se_play(SEL_SE_DECIDE);
    }
    delta = sel_read_left_right();
    row = setup->settings_row;
    switch (row) {
        case SEL_RACE_SETTING_CPU_NUM:
            sel_settings_step(&setup->practice_cpu_count, delta, 0, 29);
            break;
        case SEL_RACE_SETTING_MONITOR:
            sel_settings_step(&setup->vs_monitor_shows_map, delta, 0, 1);
            break;
        case SEL_RACE_SETTING_CPU:
            sel_settings_step(&setup->vs_with_cpu, delta, 0, 1);
            break;
        case SEL_RACE_SETTING_HANDICAP:
            sel_settings_step(&setup->vs_handicap_on, delta, 0, 1);
            break;
        case SEL_RACE_SETTING_SPLIT:
            sel_settings_step(&setup->vs_split_is_vertical, delta, 0, 1);
            break;
        case SEL_RACE_SETTING_RESTORE:
            sel_settings_step(&setup->vs_restore_on, delta, 0, 1);
            break;
        case SEL_RACE_SETTING_LAPS:
            sel_settings_step(&setup->vs_laps, delta, 1, 20);
            break;
    }
    if (row != setup->settings_row) {
        sel_settings_moved();
    }
    return result;
}

/* Leaving the machine set-up with B: back to the machine map (or, for the story mode's set-up, the
 * story mode; with RACE_SETUP_FLAG_GRAND_PRIX the title), the race files are no longer needed. */
static inline void sel_config_leave(void) {
    if (g_race_setup.flags & RACE_SETUP_FLAG_STORY_SETUP) {
        g_race_mode.start_submode = SMD_STORY_SEL_SCN;
        g_race_setup.flags |= RACE_SETUP_FLAG_BACK_TO_STORY;
    } else if (g_race_setup.flags & RACE_SETUP_FLAG_GRAND_PRIX) {
        g_race_setup.flags |= RACE_SETUP_FLAG_BACK_TO_TITLE;
    } else {
        s_next_submode = SMD_SEL_MACHINE;
    }
    sel_fade_out();
    sel_stamp_ready();
    load_cancel_all();
    stage_release_files(g_race_setup.course);
    bg_release_files(g_race_setup.course);
    load_request_default_buffer();
    s_load_buffer_free_queued = 1;
    load_request_call(sel_load_buffer_free, &s_load_buffer);
}

/* The race starts: game mode (or the story mode for the story mode's set-up), the music fades
 * out. */
static inline void sel_config_start(void) {
    if (g_race_setup.flags & RACE_SETUP_FLAG_STORY_SETUP) {
        g_race_setup.flags |= RACE_SETUP_FLAG_BACK_TO_STORY;
    } else {
        g_race_setup.flags |= RACE_SETUP_FLAG_LEAVE;
    }
    g_sound_bgm_flags |= SOUND_BGM_FADE_OUT_0 | SOUND_SE_FADE_OUT;
    sel_fade_out();
    sel_stamp_ready();
}

/* B on the race settings: the players who pressed it play their waiting motion again and are no
 * longer ready; back to the machine set-up step. */
static inline void sel_config_settings_back(const char** names) {
    s16 i;

    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        if (g_pad_buttons[i].pressed & PAD_BUTTON_B) {
            sel_play_wait_motion(i, g_race_setup.players[i].machine, &s_machine_setup.cars[i], &s_machine_setup.robs[i],
                                 0, names, 1);
            sel_wait_clear(&sel_scene_work(g_game_submode)->waits[i]);
        }
    }
    sel_scene_prev_step(&g_race_setup, g_game_submode);
    sound_se_play(SEL_SE_CANCEL);
    sel_trans_start(1, 0, 30, RACE_SETUP_TRANS_SETTINGS | RACE_SETUP_TRANS_FADE_OUT);
}

/* The machine set-up (sel_machine_setup_update) and, for the race kinds 0 and 3, the race settings
 * after it. With the arcade link the colours chosen on the other cabinets are applied first (the link
 * functions of bg_lig do nothing on this console). */
/* @orig sel 0x00006518 */
void sel_config_update(void) {
    const char* wait_names_a[1] = {"SEL_WAIT"};
    const char* wait_names_b[1] = {"SEL_WAIT"};
    s8 machine;
    s8 color;
    u8 record;
    s16 i;
    s16 step;
    s16 result;
    s32 next;

    /* Play the config sound once, 30 frames into the submode. */
    if ((f64)(u32)g_submode_frame_count == 30.0) {
        sound_se_play(SEL_SE_CONFIG);
    }
    /* Arcade link, not the host: apply the colours of the other cabinets' custom machines (the link functions do
     * nothing on this console, header). */
    if ((g_race_setup.flags & RACE_SETUP_FLAG_AX) && ax_link_is_host() == 0) {
        for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
            if (ax_link_player_present((u8)i) == 0) {
                continue;
            }
            if (i == ax_link_get_own_player()) {
                continue;
            }
            ax_link_get_machine((u8)i, &machine, &color);
            /* Clamp the linked colour to the 0..3 range. */
            if (color < 0 || color > 3) {
                color = color < 0 ? 0 : (color > 3 ? 3 : color);
            }
            /* Only custom machines (id 41+) need colouring here. */
            if (machine < SEL_MACHINE_NUM) {
                continue;
            }
            /* The machine id (41 and up) of the custom record the link reports. */
            record = ax_link_get_custom_record((u8)i);
            machine = (s8)((CustomMachine*)game_get_custom_machines())[record].id;
            /* Colour the AX machine or a custom machine above 40. */
            if (machine == SEL_MACHINE_AX) {
                sel_set_custom_part_colors(ax_link_get_custom_record((u8)i), color);
            } else if (machine > 40) {
                sel_apply_part_colors(ax_link_get_custom_record((u8)i), color);
            }
        }
    }
    if (sel_scene_busy()) {
        return;
    }
    /* The fade-out has ended: go to the chosen scene. */
    if (s_next_submode != -1) {
        next = s_next_submode;
        s_next_submode = -1;
        g_game_next_submode = (s16)next;
        return;
    }
    /* VS Battle set-up: machine set-up first, then the VS settings menu. */
    if (!(g_race_setup.flags & RACE_SETUP_FLAG_AX) && g_race_setup.mode == RACE_SETUP_MODE_VS_BATTLE) {
        step = sel_scene_get_step(&g_race_setup, g_game_submode);
        if (step == 0) {
            /* The machine set-up: 1 when enough players are ready, -1 when a player went back. */
            result = sel_machine_setup_update(&s_machine_setup, s_tasks, s_tasks2, s_car_task_ids,
                                              &s_rob_task_ids[0][0], &s_disp_task, 1);
            /* All ready: the race settings menu (cursor on OK, the settings clamped, class Standard) fades in. */
            if (result == 1) {
                g_race_setup.settings_row = SEL_RACE_SETTING_OK;
                sel_scene_next_step(&g_race_setup, g_game_submode);
                sound_se_play(SEL_SE_DECIDE);
                g_race_setup.practice_cpu_count =
                    g_race_setup.practice_cpu_count < 0
                        ? 0
                        : (g_race_setup.practice_cpu_count > 29 ? 29 : g_race_setup.practice_cpu_count);
                g_race_setup.vs_monitor_shows_map =
                    g_race_setup.vs_monitor_shows_map < 0
                        ? 0
                        : (g_race_setup.vs_monitor_shows_map > 1 ? 1 : g_race_setup.vs_monitor_shows_map);
                g_race_setup.vs_with_cpu =
                    g_race_setup.vs_with_cpu < 0 ? 0 : (g_race_setup.vs_with_cpu > 1 ? 1 : g_race_setup.vs_with_cpu);
                g_race_setup.vs_handicap_on = g_race_setup.vs_handicap_on < 0
                                                  ? 0
                                                  : (g_race_setup.vs_handicap_on > 1 ? 1 : g_race_setup.vs_handicap_on);
                g_race_setup.vs_split_is_vertical =
                    g_race_setup.vs_split_is_vertical < 0
                        ? 0
                        : (g_race_setup.vs_split_is_vertical > 1 ? 1 : g_race_setup.vs_split_is_vertical);
                g_race_setup.vs_restore_on = g_race_setup.vs_restore_on < 0
                                                 ? 0
                                                 : (g_race_setup.vs_restore_on > 1 ? 1 : g_race_setup.vs_restore_on);
                g_race_setup.vs_laps =
                    g_race_setup.vs_laps < 1 ? 1 : (g_race_setup.vs_laps > 20 ? 20 : g_race_setup.vs_laps);
                g_race_setup.race_class = RACE_SETUP_CLASS_STANDARD;
                sel_trans_start(1, 0, 30, RACE_SETUP_TRANS_SETTINGS | RACE_SETUP_TRANS_FADE_IN);
            } else if (result == -1) {
                /* A player went back: back to the machine map (sel_config_leave). */
                sel_config_leave();
            }
        } else if (step == 1) {
            /* Step 1: VS settings menu. */
            result = sel_vs_settings_menu(&g_race_setup);
            /* OK: start the race. */
            if (result > 0) {
                sel_config_start();
            }
            /* B (where allowed): back to the machine set-up step; those players are no longer ready. */
            if (result < 0 && sel_may_cancel()) {
                sel_config_settings_back(wait_names_a);
            }
        }
    } else if (!(g_race_setup.flags & RACE_SETUP_FLAG_AX) && g_race_setup.mode == RACE_SETUP_MODE_PRACTICE) {
        /* Practice set-up: same machine set-up, then the practice settings menu. */
        step = sel_scene_get_step(&g_race_setup, g_game_submode);
        if (step == 0) {
            result = sel_machine_setup_update(&s_machine_setup, s_tasks, s_tasks2, s_car_task_ids,
                                              &s_rob_task_ids[0][0], &s_disp_task, 1);
            /* All ready: the race settings menu (cursor on OK, the settings clamped) fades in. */
            if (result == 1) {
                g_race_setup.settings_row = SEL_RACE_SETTING_OK;
                sel_scene_next_step(&g_race_setup, g_game_submode);
                sound_se_play(SEL_SE_DECIDE);
                g_race_setup.practice_cpu_count =
                    g_race_setup.practice_cpu_count < 0
                        ? 0
                        : (g_race_setup.practice_cpu_count > 29 ? 29 : g_race_setup.practice_cpu_count);
                g_race_setup.vs_monitor_shows_map =
                    g_race_setup.vs_monitor_shows_map < 0
                        ? 0
                        : (g_race_setup.vs_monitor_shows_map > 1 ? 1 : g_race_setup.vs_monitor_shows_map);
                g_race_setup.vs_with_cpu =
                    g_race_setup.vs_with_cpu < 0 ? 0 : (g_race_setup.vs_with_cpu > 1 ? 1 : g_race_setup.vs_with_cpu);
                g_race_setup.vs_handicap_on = g_race_setup.vs_handicap_on < 0
                                                  ? 0
                                                  : (g_race_setup.vs_handicap_on > 1 ? 1 : g_race_setup.vs_handicap_on);
                g_race_setup.vs_split_is_vertical =
                    g_race_setup.vs_split_is_vertical < 0
                        ? 0
                        : (g_race_setup.vs_split_is_vertical > 1 ? 1 : g_race_setup.vs_split_is_vertical);
                g_race_setup.practice_restore_on =
                    g_race_setup.practice_restore_on < 0
                        ? 0
                        : (g_race_setup.practice_restore_on > 1 ? 1 : g_race_setup.practice_restore_on);
                g_race_setup.practice_laps = g_race_setup.practice_laps < 0
                                                 ? 0
                                                 : (g_race_setup.practice_laps > 20 ? 20 : g_race_setup.practice_laps);
                /* The class stays within Novice .. the top class open (Master once unlocked) and is kept in
                 * chosen_class. */
                if (g_race_setup.race_class < RACE_SETUP_CLASS_NOVICE) {
                    g_race_setup.race_class = RACE_SETUP_CLASS_NOVICE;
                } else if (g_race_setup.race_class > (progress_is_master_class_unlocked() != 0
                                                          ? RACE_SETUP_CLASS_MASTER
                                                          : RACE_SETUP_CLASS_EXPERT)) {
                    g_race_setup.race_class =
                        progress_is_master_class_unlocked() != 0 ? RACE_SETUP_CLASS_MASTER : RACE_SETUP_CLASS_EXPERT;
                }
                g_race_setup.chosen_class = g_race_setup.race_class;
                sel_trans_start(1, 0, 30, RACE_SETUP_TRANS_SETTINGS | RACE_SETUP_TRANS_FADE_IN);
            } else if (result == -1) {
                sel_config_leave();
            }
        } else if (step == 1) {
            /* Practice settings menu step. */
            result = sel_practice_settings_menu(&g_race_setup);
            if (result > 0) {
                sel_config_start();
            }
            if (result < 0 && sel_may_cancel()) {
                sel_config_settings_back(wait_names_b);
            }
        }
    } else {
        result = sel_machine_setup_update(&s_machine_setup, s_tasks, s_tasks2, s_car_task_ids, &s_rob_task_ids[0][0],
                                          &s_disp_task, 0);
        if (result == 1) {
            sel_config_start();
        } else if (result == -1) {
            sel_config_leave();
        }
    }
}

/* The end of the machine set-up: the machine models get their first colour back, the set-up ends and
 * the views of the custom machines are freed. */
/* @orig sel 0x00007130 */
void sel_config_exit(void) {
    SelMachineModel* model;
    CustomMachine* custom;
    s16 machine;
    s16 i;

    sel_wait_loading();
    sel_config_setup_racers(&g_race_setup);
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        machine = g_race_setup.players[i].machine;
        if (machine < 0 || machine > 40) {
            custom = &((CustomMachine*)game_get_custom_machines())[i];
            if (!(custom->flags & CUSTOM_MACHINE_FLAG_VALID)) {
                continue;
            }
            if (g_game_next_submode == SMD_SEL_MACHINE) {
                custom->flags &= ~(CUSTOM_MACHINE_FLAG_VALID | CUSTOM_MACHINE_FLAG_PARTS);
            }
            if (custom->flags & CUSTOM_MACHINE_FLAG_PARTS) {
                continue;
            }
            machine = custom->base_machine;
        }
        model = &s_machine_models[machine];
        /* equal unless the colour shown is not a multiple of 4 */
        if (s_machine_color != (s16)(s_machine_color + model->color % SEL_COLOR_NUM)) {
            avload_gma_init_textures(model->gmas[s_machine_gma].gma, model->tex[s_machine_color % SEL_COLOR_NUM]);
            car_gma_bind_common_tex(s_machine_models[machine].gmas[s_machine_gma].gma);
            s_machine_models[machine].color = s_machine_color;
        }
    }
    sel_machine_setup_exit(&s_machine_setup, s_tasks, s_tasks2, s_car_task_ids, &s_rob_task_ids[0][0], &s_disp_task);
    sel_machine_disp_free(s_machine_setup.disp);
    if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
        sel_custom_views_free();
        sel_machine_model_slots_free();
    } else if ((u16)(g_race_setup.mode - RACE_SETUP_MODE_TIME_ATTACK) <= 1 ||
               g_race_setup.mode == RACE_SETUP_MODE_VS_BATTLE) {
        emblem_hide();
        sel_machine_model_slots_free();
        sel_custom_views_free();
    }
}

/* ---------------------------------------------------------------------------------------------- */
/* SMD_SEL_MAGCARD                                                                                */
/* ---------------------------------------------------------------------------------------------- */

/* Start of SMD_SEL_MAGCARD: fade-in, its display task (sel_memcard_check_disp) and the set-up timer at 480 frames
 * (the timer runs only in the arcade mode). */
/* @orig sel 0x00007320 */
void sel_magcard_init(void) {
    fade_start(1, (u8)s_fade_frames, s_tasks2);
    s_disp_frames = 0;
    event_set_list(s_tasks2);
    s_disp_task = event_add("SelMagCardCheckDisp", sel_memcard_check_disp, NULL, SEL_DISP_LEVEL);
    sel_timer_set(480);
    s_next_submode = -1;
}

/* START of the main controller (or the timer) goes on to the memory card check. */
/* @orig sel 0x000073AC */
void sel_magcard_update(void) {
    s16 decide = 0;
    s16 i;
    s32 next;

    if (sel_scene_busy()) {
        return;
    }
    if (s_next_submode != -1) {
        next = s_next_submode;
        s_next_submode = -1;
        g_game_next_submode = (s16)next;
        return;
    }
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        if (g_pad_status_raw[i].err == PAD_ERR_NO_CONTROLLER) {
            continue;
        }
        if (!(g_race_setup.cancel_mask & (0x80000000u >> i))) {
            continue;
        }
        if (g_pad_buttons[g_race_setup.main_port].pressed & PAD_BUTTON_START) {
            decide++;
        }
        if (g_pad_buttons[g_race_setup.main_port].pressed & PAD_BUTTON_START) {
            sel_set_player_event(i, RACE_SETUP_EVENT_CLASS, 1);
        }
    }
    if (decide != 0 || sel_timer_is_off()) {
        sel_card_mark(0);
        s_next_submode = SMD_SEL_MEMCARD_CHECK;
        fade_start(0, (u8)s_fade_frames, s_tasks2);
        s_disp_frames = 0;
    }
}

/* Leaving SMD_SEL_MAGCARD: ends its display task. */
/* @orig sel 0x0000757C */
void sel_magcard_exit(void) { sel_disp_kill(); }

/* ---------------------------------------------------------------------------------------------- */
/* The memory card and arcade link scenes                                                         */
/* ---------------------------------------------------------------------------------------------- */

/* Counts the controllers that may take part (connected and in cancel_mask) while the main controller
 * (main_port) has `button` pressed this frame, and reports each of them with
 * sel_set_player_event(player, event, 1), then sel_stamp_ready when `stamp` (inlined by the original). */
static s16 sel_read_main_button(u16 button, s32 event, BOOL stamp) {
    s16 decide = 0;
    s16 i;

    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        if (g_pad_status_raw[i].err == PAD_ERR_NO_CONTROLLER) {
            continue;
        }
        if (!(g_race_setup.cancel_mask & (0x80000000u >> i))) {
            continue;
        }
        if (g_pad_buttons[g_race_setup.main_port].pressed & button) {
            decide++;
        }
        if (g_pad_buttons[g_race_setup.main_port].pressed & button) {
            sel_set_player_event(i, event, 1);
            if (stamp) {
                sel_stamp_ready();
            }
        }
    }
    return decide;
}

/* Fades out towards s_next_submode and lets the music and sounds fade out. */
static inline void sel_fade_out_leave(void) {
    fade_start(0, (u8)s_fade_frames, s_tasks2);
    s_disp_frames = 0;
    g_sound_bgm_flags |= SOUND_BGM_FADE_OUT_0 | SOUND_SE_FADE_OUT;
}

/* SMD_SEL_MAGCARD_DATA: the arcade machine (set up as in sel_init_ax_machine; in the arcade mode with
 * one of its four colour sets picked at random) is shown on the main controller's player with its
 * waiting motion. */
/* @orig sel 0x000075D4 */
void sel_magcard_data_init(void) {
    const char* wait_names[1] = {"SEL_WAIT"};
    CustomMachine* ax = &s_custom_machines[SEL_CUSTOM_AX];
    SelCar* car;
    SelRob* rob;
    u32 mask;
    u8 player;
    s16 variant;
    s16 i;
    s16 j;

    player = g_race_setup.main_port;
    g_rand_seed = g_rand_seed * 0x676A4B6Bu + 0x33CBu;
    variant = (s16)((g_rand_seed >> 16) & 3);
    s_magcard_data_two_steps = 1;
    /* inlined by the original */
    sel_init_ax_machine();
    if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
        for (i = 0; i < SEL_PART_NUM; i++) {
            for (j = 0; j < SEL_PART_COLOR_NUM; j++) {
                ax->parts[i].color[j] = sel_color_from_u32(machine_color_get_default(ax->parts[i].color_id, (s16)(variant + j)));
            }
        }
        sel_set_custom_machines(s_custom_machines);
    }
    if (g_car_common_tpl == NULL) {
        archive_change_dir("vehicle/");
        g_car_common_tpl = mdlload_tpl("carcmntex.tpl");
        archive_change_dir("..");
    }
    sel_machine_disps_create(s_custom_disp, NULL);
    g_race_setup.players[player].machine = SEL_MACHINE_AX;
    if (!(g_race_setup.flags & RACE_SETUP_FLAG_NO_MODELS)) {
        sel_views_init(s_views, 1, video_get_fb_width(), 480);
        sel_views_init(s_views2, 1, video_get_fb_width(), 480);
    }
    if (!(g_race_setup.flags & RACE_SETUP_FLAG_NO_MODELS)) {
        /* the colour variant's bit */
        switch (variant) {
            case 0:
                mask = 0x80000000u;
                break;
            case 1:
                mask = 0x40000000u;
                break;
            case 2:
                mask = 0x20000000u;
                break;
            case 3:
                mask = 0x10000000u;
                break;
            default:
                mask = 0x80000000u;
                break;
        }
        car = &s_cars[player];
        rob_create(car, sel_machine_get_model(ax->base_machine), 0x80000000u, mask);
        rob = &s_robs[player];
        for (i = 0; i < (s16)sel_machine_get_kind(SEL_MACHINE_AX); i++) {
            rob_create(&rob->variants[i], (s16)sel_machine_get_variant(SEL_MACHINE_AX, i), 0x80000000u, mask);
        }
        sel_play_wait_motion(player, SEL_MACHINE_AX, car, rob, 0, wait_names, 1);
    }
    event_set_list(s_tasks2);
    s_disp_task = event_add("SelMagCardDataDisp", sel_magcard_data_disp, NULL, SEL_DISP_LEVEL);
    if (s_magcard_data_two_steps == 1) {
        sel_timer_set(480);
    } else {
        sel_timer_set(240);
    }
    fade_start(1, (u8)s_fade_frames, s_tasks2);
    s_disp_frames = 0;
    s_next_submode = -1;
    sound_se_play(SEL_SE_MAGCARD_DATA);
    g_race_setup.help_icons_on = 1;
    g_race_setup.flags |= RACE_SETUP_FLAG_NO_COUNTDOWN_SE;
}

/* Runs the machine and its extra models; A of the main controller (or the timer, in step 0 also 240
 * frames) goes on through the steps, then to the mode menu (to SMD_SEL_CHALLENGER_STANDBY with
 * RACE_SETUP_FLAG_AX_CHALLENGER). */
/* @orig sel 0x00007A10 */
void sel_magcard_data_update(void) {
    u8 player;
    s16 decide;
    s16 step;
    s16 i;
    s32 go;
    s32 next;

    player = g_race_setup.main_port;
    decide = 0;
    step = sel_scene_get_step(&g_race_setup, g_game_submode);
    go = 0;
    /* SEL_SE_MAGCARD_DATA_LATE plays 120 frames into the screen. */
    if (g_submode_frame_count == 120) {
        sound_se_play(SEL_SE_MAGCARD_DATA_LATE);
    }
    /* The main port's machine and its extra models move (not with RACE_SETUP_FLAG_NO_MODELS, which nothing sets). */
    if (!(g_race_setup.flags & RACE_SETUP_FLAG_NO_MODELS)) {
        rob_update(&s_cars[player]);
        for (i = 0; i < (s16)sel_machine_get_kind(g_race_setup.players[player].machine); i++) {
            rob_update(&s_robs[player].variants[i]);
        }
    }
    if (sel_scene_busy()) {
        return;
    }
    /* The fade-out has ended: go to the chosen scene. */
    if (s_next_submode != -1) {
        next = s_next_submode;
        s_next_submode = -1;
        g_game_next_submode = (s16)next;
        return;
    }
    /* Two steps (always: its init sets s_magcard_data_two_steps): step 0 ends on A of the main port, after 240 of
     * the timer's 480 frames or when the timer is off; step 1 on A or the timer off. */
    if (s_magcard_data_two_steps == 1) {
        switch (step) {
            case 0:
                decide = sel_read_main_button(PAD_BUTTON_A, RACE_SETUP_EVENT_MAP, FALSE);
                if (decide != 0 || (u32)(480 - sel_timer_get()) > 240 || sel_timer_is_off()) {
                    sel_scene_next_step(&g_race_setup, g_game_submode);
                    sel_set_player_event(player, RACE_SETUP_EVENT_MAP, 1);
                }
                break;
            case 1:
                decide = sel_read_main_button(PAD_BUTTON_A, RACE_SETUP_EVENT_MAP, TRUE);
                if (decide != 0 || sel_timer_is_off()) {
                    sel_scene_next_step(&g_race_setup, g_game_submode);
                    go = 1;
                }
                break;
        }
    } else {
        decide = sel_read_main_button(PAD_BUTTON_A, RACE_SETUP_EVENT_MAP, TRUE);
        if (decide != 0 || sel_timer_is_off()) {
            go = 1;
        }
    }
    /* Leave: to SMD_SEL_CHALLENGER_STANDBY for a challenger (RACE_SETUP_FLAG_AX_CHALLENGER), else the mode menu;
     * the screen and the music fade out. */
    if (go == 1) {
        s_next_submode =
            (g_race_setup.flags & RACE_SETUP_FLAG_AX_CHALLENGER) ? SMD_SEL_CHALLENGER_STANDBY : SMD_SEL_MODE;
        sel_timer_set(0);
        fade_start(0, (u8)s_fade_frames, s_tasks2);
        s_disp_frames = 0;
        g_sound_bgm_flags |= SOUND_BGM_FADE_OUT_0 | SOUND_SE_FADE_OUT;
        g_race_setup.help_icons_on = 0;
    }
}

/* Exit step of SMD_SEL_MAGCARD_DATA (the card data screen): frees the main player's machine models and the first
 * machine and pilot views (unless RACE_SETUP_FLAG_NO_MODELS), ends the display task, sets the main player's machine
 * back to none and turns the set-up timer's tick sound back on. */
/* @orig sel 0x00007E84 */
void sel_magcard_data_exit(void) {
    s16 player;
    s16* machine;
    s16 shown;
    s16 i;

    player = g_race_setup.main_port;
    machine = &g_race_setup.players[player].machine;
    shown = *machine;
    /* Free the main player's machine model (s_cars) and its variant models (s_robs). */
    if (!(g_race_setup.flags & RACE_SETUP_FLAG_NO_MODELS)) {
        rob_free(&s_cars[player]);
        for (i = 0; i < (s16)sel_machine_get_kind(shown); i++) {
            rob_free(&s_robs[player].variants[i]);
        }
    }
    /* Free view 0 of s_views (the machine) and of s_views2 (the pilot). */
    if (!(g_race_setup.flags & RACE_SETUP_FLAG_NO_MODELS)) {
        sel_views_free(s_views, 1);
        sel_views_free(s_views2, 1);
    }
    /* End the display task and free the custom-machine displays. */
    sel_disp_kill();
    sel_machine_disps_free(s_custom_disp, NULL);
    /* Free the common machine texture if it was loaded. */
    if (g_car_common_tpl != NULL) {
        avload_free_tpl(g_car_common_tpl);
        g_car_common_tpl = NULL;
    }
    /* No machine for the main player any more (-1); the set-up timer ticks again in its last five seconds. */
    *machine = -1;
    g_race_setup.flags &= ~RACE_SETUP_FLAG_NO_COUNTDOWN_SE;
}

/* SMD_SEL_MAGCARD_BUY */
/* @orig sel 0x00007FC0 */
void sel_magcard_buy_init(void) {
    event_set_list(s_tasks2);
    s_disp_task = event_add("SelMagCardBuyDisp", sel_magcard_buy_disp, NULL, SEL_DISP_LEVEL);
    sel_timer_set(480);
    fade_start(1, (u8)s_fade_frames, s_tasks2);
    s_disp_frames = 0;
    s_next_submode = -1;
}

/* A of the main controller ends the timer; START (or the timer) goes on to the name entry. */
/* @orig sel 0x0000804C */
void sel_magcard_buy_update(void) {
    s32 next;

    if (sel_scene_busy()) {
        return;
    }
    if (s_next_submode != -1) {
        next = s_next_submode;
        s_next_submode = -1;
        g_game_next_submode = (s16)next;
        return;
    }
    sel_read_main_button(PAD_BUTTON_A, RACE_SETUP_EVENT_CLASS, FALSE);
    if (g_pad_buttons[g_race_setup.main_port].pressed & PAD_BUTTON_A) {
        sel_timer_set(0);
    }
    sel_read_main_button(PAD_BUTTON_START, RACE_SETUP_EVENT_CLASS, FALSE);
    if ((g_pad_buttons[g_race_setup.main_port].pressed & PAD_BUTTON_START) || sel_timer_is_off()) {
        s_next_submode = SMD_SEL_MAG_NAME_INPUT;
        sel_timer_set(0);
        fade_start(0, (u8)s_fade_frames, s_tasks2);
        s_disp_frames = 0;
        if (s_next_submode == SMD_SEL_MODE) {
            g_sound_bgm_flags |= SOUND_BGM_FADE_OUT_0 | SOUND_SE_FADE_OUT;
        }
    }
}

/* Exit step of SMD_SEL_MAGCARD_BUY: ends the scene's display task. */
/* @orig sel 0x000082BC */
void sel_magcard_buy_exit(void) { sel_disp_kill(); }

/* SMD_SEL_MAG_NAME_INPUT: the name entry of name_entry.c on the main controller. */
/* @orig sel 0x00008314 */
void sel_name_input_init(void) {
    event_set_list(s_tasks2);
    s_disp_task = event_add("SelMagNameInputDisp", sel_name_input_disp, NULL, SEL_DISP_LEVEL);
    sel_timer_set(3600);
    fade_start(1, (u8)s_fade_frames, s_tasks2);
    s_disp_frames = 0;
    s_next_submode = -1;
    g_race_setup.help_icons_on = 1;
    sel_name_entry_init(s_tasks, s_tasks2, g_race_setup.main_port);
}

/* The timer running out ends the name entry; once it has ended, on to the memory card data. */
/* @orig sel 0x000083C0 */
void sel_name_input_update(void) {
    s32 next;

    if (sel_scene_busy()) {
        return;
    }
    if (s_next_submode != -1) {
        next = s_next_submode;
        s_next_submode = -1;
        g_game_next_submode = (s16)next;
        return;
    }
    if (sel_timer_is_off()) {
        sel_timer_set(0);
        sel_name_entry_time_up();
    }
    if (sel_name_entry_check_done() != 0) {
        g_race_setup.help_icons_on = 0;
        sel_timer_set(0);
        fade_start(0, (u8)s_fade_frames, s_tasks2);
        s_disp_frames = 0;
        s_next_submode = SMD_SEL_MAGCARD_DATA;
    }
}

/* Exit step of SMD_SEL_MAG_NAME_INPUT: ends the name entry and the scene's display task. */
/* @orig sel 0x000084DC */
void sel_name_input_exit(void) {
    sel_name_entry_exit();
    sel_disp_kill();
}

/* SMD_SEL_CHALLENGER_STANDBY: an arcade cabinet waits for a challenger (the link functions of bg_lig
 * report nothing on this console). */
/* @orig sel 0x00008538 */
void sel_challenger_standby_init(void) {
    event_set_list(s_tasks2);
    s_disp_task = event_add("SelChallengerStandbyDisp", sel_challenger_standby_disp, NULL, SEL_DISP_LEVEL);
    fade_start(1, (u8)s_fade_frames, s_tasks2);
    s_disp_frames = 0;
    sel_timer_set(900);
    sel_scene_base()->waiting_opponent = 0;
    s_next_submode = -1;
    sound_bgm_change(g_sound_streams->adxt[0], SEL_BGM_STANDBY);
    s_standby_wait = 180;
    s_standby_timeout = 0;
}

/* Counts the wait down (once it has started or while linked); when the set-up timer has run out, on to
 * the course menu once sel_challenger_standby_done allows it. */
/* @orig sel 0x00008600 */
void sel_challenger_standby_update(void) {
    u8 linked;
    s32 next;

    if (sel_scene_busy()) {
        return;
    }
    if (s_next_submode != -1) {
        next = s_next_submode;
        s_next_submode = -1;
        g_game_next_submode = (s16)next;
        return;
    }
    linked = ax_link_is_connected();
    if ((linked != 0 || s_standby_wait < 180) && s_standby_wait != 0) {
        s_standby_wait--;
    }
    if (sel_timer_get() == 300) {
        sound_se_play(SEL_SE_STANDBY);
    }
    if (!sel_timer_is_off()) {
        return;
    }
    s_standby_timeout = 1;
    sel_scene_base()->waiting_opponent = 1;
    if (linked == 0 && s_standby_wait != 0) {
        return;
    }
    if (sel_challenger_standby_done()) {
        s_next_submode = SMD_SEL_COURSE;
        sel_fade_out_leave();
    }
}

/* 1 while the screen fades, or once the timer has run out, the link is ready and the wait is over. */
/* @orig sel 0x00008780 */
u8 sel_challenger_standby_done(void) {
    if (fade_is_active()) {
        return 1;
    }
    if (s_standby_timeout == 0) {
        return 0;
    }
    if ((ax_link_challenger_entered() != 0 || ax_link_check_state(16) != 0) && s_standby_wait == 0) {
        return 1;
    }
    return 0;
}

/* Exit step of SMD_SEL_CHALLENGER_STANDBY: ends the display task and changes the music from the standby music
 * (SEL_BGM_STANDBY) back to the menu music (SEL_BGM). */
/* @orig sel 0x00008800 */
void sel_challenger_standby_exit(void) {
    sel_disp_kill();
    sound_bgm_change(g_sound_streams->adxt[0], SEL_BGM);
}

/* SMD_SEL_CHALLENGER_WAIT */
/* @orig sel 0x00008870 */
void sel_challenger_wait_init(void) {
    event_set_list(s_tasks2);
    s_disp_task = event_add("SelChallengerWaitDisp", sel_challenger_wait_disp, NULL, SEL_DISP_LEVEL);
    fade_start(1, (u8)s_fade_frames, s_tasks2);
    s_disp_frames = 0;
    sel_timer_set(900);
    sel_scene_base()->waiting_opponent = 0;
    s_next_submode = -1;
    sound_bgm_change(g_sound_streams->adxt[0], SEL_BGM_STANDBY);
    bitmap_load_ctgr(2);
}

/* START of the main controller chooses the arcade race (RACE_SETUP_MODE_AX_RACE) and goes on to the caution screen;
 * once the timer has run out without a link, RACE_SETUP_FLAG_BACK_TO_TITLE is set. */
/* @orig sel 0x00008930 */
void sel_challenger_wait_update(void) {
    s32 next;

    if (sel_scene_busy()) {
        return;
    }
    if (s_next_submode != -1) {
        next = s_next_submode;
        s_next_submode = -1;
        g_game_next_submode = (s16)next;
        return;
    }
    if (g_pad_buttons[g_race_setup.main_port].pressed & PAD_BUTTON_START) {
        g_race_setup.mode = RACE_SETUP_MODE_AX_RACE;
        sel_setup_racers(&g_race_setup);
        s_next_submode = SMD_SEL_CAUTION;
        fade_start(0, (u8)s_fade_frames, s_tasks2);
        s_disp_frames = 0;
        if (s_next_submode != SMD_SEL_CHALLENGER_STANDBY) {
            g_sound_bgm_flags |= SOUND_BGM_FADE_OUT_0 | SOUND_SE_FADE_OUT;
        }
    } else if (sel_timer_is_off() && ax_link_check_state(13) == 0 && ax_link_check_state(15) == 0) {
        g_race_setup.flags |= RACE_SETUP_FLAG_BACK_TO_TITLE;
    }
}

/* Exit step of SMD_SEL_CHALLENGER_WAIT: unloads bitmap category 2 (loaded by sel_challenger_wait_init) and ends the
 * display task. */
/* @orig sel 0x00008AAC */
void sel_challenger_wait_exit(void) {
    bitmap_unload_ctgr(2);
    sel_disp_kill();
}

/* SMD_SEL_CAUTION */
/* @orig sel 0x00008B0C */
void sel_caution_init(void) {
    event_set_list(s_tasks2);
    s_disp_task = event_add("SelCautionDisp", sel_caution_disp, NULL, SEL_DISP_LEVEL);
    fade_start(1, (u8)s_fade_frames, s_tasks2);
    s_disp_frames = 0;
    s_next_submode = -1;
    sel_timer_set(480);
    g_race_setup.flags |= RACE_SETUP_FLAG_NO_COUNTDOWN_SE;
    sound_se_play(SEL_SE_CAUTION);
}

/* A of the main controller (once fewer than 300 frames are left) or the timer: on to SMD_SEL_CARD_ALL. */
/* @orig sel 0x00008BB8 */
void sel_caution_update(void) {
    s16 decide;
    s32 next;

    if (sel_scene_busy()) {
        return;
    }
    if (s_next_submode != -1) {
        next = s_next_submode;
        s_next_submode = -1;
        g_game_next_submode = (s16)next;
        return;
    }
    decide = sel_read_main_button(PAD_BUTTON_A, RACE_SETUP_EVENT_CLASS, FALSE);
    if ((decide != 0 && (u32)sel_timer_get() < 300) || sel_timer_is_off()) {
        sel_timer_set(0);
        fade_start(0, (u8)s_fade_frames, s_tasks2);
        s_disp_frames = 0;
        s_next_submode = SMD_SEL_CARD_ALL;
    }
}

/* Exit step of SMD_SEL_CAUTION: ends the display task. */
/* @orig sel 0x00008D90 */
void sel_caution_exit(void) {
    sel_disp_kill();
    /* Turn the set-up timer's tick sound back on (sel_caution_init turned it off). */
    g_race_setup.flags &= ~RACE_SETUP_FLAG_NO_COUNTDOWN_SE;
}

/* SMD_SEL_CARD_ALL: with a checked memory card, the task "memcard_load_calc" (sel_memcard_load_calc) runs. */
/* @orig sel 0x00008DFC */
void sel_card_all_init(void) {
    event_set_list(s_tasks2);
    s_disp_task = event_add("SelCardAllDisp", sel_card_all_disp, NULL, SEL_DISP_LEVEL);
    fade_start(1, (u8)s_fade_frames, s_tasks2);
    s_disp_frames = 0;
    s_next_submode = -1;
    sel_timer_set(900);
    sel_scene_base()->unk_16 = 0;
    sel_scene_base()->to_name_entry = 0;
    if (g_memcard_boot_check != 0) {
        memcard_forget_game_card();
        event_set_list(s_tasks);
        s_card_load_task = event_add("memcard_load_calc", sel_memcard_load_calc, &s_card_load_arg, SEL_DISP_LEVEL);
    }
    sound_bgm_change(g_sound_streams->adxt[0], SEL_BGM_CARD_ALL);
    sel_scene_base()->card_se_timer = 79;
}

/* The scene asks the mode driver for the mode menu at once (every frame); START of the main controller
 * or the timer would go on to the name entry or the memory card data. */
/* @orig sel 0x00008F0C */
void sel_card_all_update(void) {
    s16 decide;
    s32 next;

    g_game_next_submode = SMD_SEL_MODE;
    decide = 0;
    if (sel_scene_base()->card_se_timer != 0) {
        sel_scene_base()->card_se_timer--;
        if (sel_scene_base()->card_se_timer == 0) {
            sound_se_play(SEL_SE_CARD_ALL);
        }
    }
    if (sel_scene_busy()) {
        return;
    }
    if (s_next_submode != -1) {
        next = s_next_submode;
        s_next_submode = -1;
        g_game_next_submode = (s16)next;
        return;
    }
    decide = sel_read_main_button(PAD_BUTTON_START, RACE_SETUP_EVENT_MAP, FALSE);
    if (decide != 0 || sel_timer_is_off()) {
        sel_scene_base()->unk_16 = 1;
        sel_timer_set(0);
    }
    if (decide != 0 || sel_timer_is_off()) {
        sel_timer_set(0);
        s_next_submode = sel_scene_base()->to_name_entry != 0 ? SMD_SEL_MAG_NAME_INPUT : SMD_SEL_MAGCARD_DATA;
        fade_start(0, (u8)s_fade_frames, s_tasks2);
        s_disp_frames = 0;
    }
}

/* Exit step of SMD_SEL_CARD_ALL: ends the display task and, if it still runs, the memcard_load_calc task (the load
 * of the card's game data and garage file). */
/* @orig sel 0x00009154 */
void sel_card_all_exit(void) {
    sel_disp_kill();
    if (s_card_load_task != -1) {
        event_set_list(s_tasks);
        event_kill(s_card_load_task);
        s_card_load_task = -1;
    }
}

/* ---------------------------------------------------------------------------------------------- */
/* Controllers, machine models and displays                                                       */
/* ---------------------------------------------------------------------------------------------- */

/* TRUE for the SIProbe results of a usable controller (inlined by the original). */
static inline BOOL sel_pad_type_usable(u32 type) {
    return type == SI_GC_CONTROLLER || type == SI_GC_RECEIVER || type == SI_GC_WAVEBIRD || type == SI_GC_STEERING;
}

/* The number of ports with a controller (also a WaveBird receiver or a steering wheel). */
/* @orig sel 0x000091E8 */
s16 sel_count_controllers(void) {
    s16 count = 0;
    s16 i;

    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        if (sel_pad_type_usable(g_pad_type[i])) {
            count++;
        }
    }
    return count;
}

/* Loads the display models of the machines from the machine archive (once): with
 * RACE_SETUP_FLAG_STORY_SETUP only the default machine from its own archive, else all SEL_MACHINE_NUM
 * from SEL_VEHICLE_ARC. */
/* @orig sel 0x0000924C */
void sel_machine_models_load(SelMachineModel* models) {
    CarModelParams one;
    CarModelParams params[SEL_MACHINE_NUM];
    char name[0x20];
    char path[0x40]; /* port: 0x20 bytes on the console */
    s16 i;

    if (g_race_setup.flags & RACE_SETUP_FLAG_STORY_SETUP) {
        if (s_vehicle_arc != -1) {
            return;
        }
        mem_set_fast(&one, 0, sizeof(one));
        one.machine = SEL_MACHINE_DEFAULT;
        one.color_mask = (u8)sel_ppc_slw(1, s_machine_color);
        one.gma_mask = sel_ppc_slw(1, s_model_load_shift);
        sprintf(path, "vehicle/%s_e.arc.lz", (const char*)car_get_file_name(SEL_MACHINE_DEFAULT, name, 0));
        s_vehicle_arc = archive_alloc(path);
        if (g_car_common_tpl == NULL) {
            archive_change_dir("vehicle/");
            g_car_common_tpl = mdlload_tpl("carcmntex.tpl");
            archive_change_dir("..");
        }
        archive_set_enabled(1);
        archive_change_dir("vehicle/");
        car_model_load(&one, &models[SEL_MACHINE_DEFAULT]);
        archive_change_dir("..");
        archive_set_enabled(0);
        models[SEL_MACHINE_DEFAULT].archive = s_vehicle_arc;
        return;
    }
    if (s_vehicle_arc != -1) {
        return;
    }
    for (i = 0; i < SEL_MACHINE_NUM; i++) {
        car_model_params_init((s8)i, &params[i]);
        params[i].player = i;
        params[i].color_mask = 0;
        params[i].color_mask |= (u8)sel_ppc_slw(1, s_machine_color);
        params[i].gma_mask = sel_ppc_slw(1, s_model_load_shift);
    }
    s_vehicle_arc = archive_alloc(SEL_VEHICLE_ARC);
    archive_set_enabled(1);
    car_models_load(models, params, SEL_MACHINE_NUM);
    archive_set_enabled(0);
    for (i = 0; i < SEL_MACHINE_NUM; i++) {
        models[i].archive = s_vehicle_arc;
    }
}

/* Creates the displays (sel_static_disp 0x14DB48) of the custom machine records set up with
 * CUSTOM_MACHINE_FLAG_PARTS: those of the machine map, and with `player_disp` those of game.c's
 * players. */
/* @orig sel 0x0000948C */
void sel_machine_disps_create(SelMachineDisp* custom_disp, SelMachineDisp* player_disp) {
    CustomMachine* custom;
    s16 i;

    if (g_race_setup.flags & RACE_SETUP_FLAG_NO_MODELS) {
        return;
    }
    for (i = 0; i < SEL_CUSTOM_NUM; i++) {
        if ((s_custom_machines[i].flags & CUSTOM_MACHINE_FLAG_VALID) &&
            (s_custom_machines[i].flags & CUSTOM_MACHINE_FLAG_PARTS)) {
            sel_machine_disp_load_custom(&s_custom_machines[i], &custom_disp[i], sel_ppc_slw(1, s_custom_color));
        }
    }
    if (player_disp == NULL) {
        return;
    }
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        custom = &((CustomMachine*)game_get_custom_machines())[i];
        if ((custom->flags & CUSTOM_MACHINE_FLAG_VALID) && (custom->flags & CUSTOM_MACHINE_FLAG_PARTS)) {
            sel_machine_disp_load_custom(custom, &player_disp[i], sel_ppc_slw(1, s_custom_color));
        }
    }
}

/* Frees the display models, the common machine texture and the machine archive. */
/* @orig sel 0x000095A0 */
void sel_machine_models_free(SelMachineModel* models) {
    s32 arc = s_vehicle_arc;
    s16 i;

    if (g_race_setup.flags & RACE_SETUP_FLAG_NO_MODELS) {
        return;
    }
    if (arc != -1) {
        archive_set_enabled(1);
        ArchiveSetCurrent(arc);
    } else {
        archive_set_enabled(0);
    }
    sel_machine_models_clear(models);
    archive_set_enabled(0);
    if (g_car_common_tpl != NULL) {
        avload_free_tpl(g_car_common_tpl);
        g_car_common_tpl = NULL;
    }
    if (arc != -1) {
        ArchiveFreeARC(arc);
        s_vehicle_arc = -1;
    }
    for (i = 0; i < SEL_MACHINE_NUM; i++) {
        models[i].archive = s_vehicle_arc;
    }
}

/* Frees the displays of sel_machine_disps_create. */
/* @orig sel 0x000096F8 */
void sel_machine_disps_free(SelMachineDisp* custom_disp, SelMachineDisp* player_disp) {
    s16 i;

    for (i = 0; i < SEL_CUSTOM_NUM; i++) {
        sel_machine_disp_unload(&custom_disp[i]);
    }
    if (player_disp == NULL) {
        return;
    }
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        sel_machine_disp_unload(&player_disp[i]);
    }
}

/* ---------------------------------------------------------------------------------------------- */
/* The menus of the mode scene                                                                    */
/* ---------------------------------------------------------------------------------------------- */

/* A mode menu item was decided: it becomes the race kind. */
static inline void sel_mode_decided(RaceSetup* setup, s16 item) {
    setup->mode = item;
    sound_se_play(SEL_SE_DECIDE);
    switch (setup->mode) {
        case RACE_SETUP_MODE_AX_TIME_ATTACK:
            sound_se_play(SEL_SE_AX_TIME_ATTACK);
            break;
        case RACE_SETUP_MODE_AX_RACE:
            sound_se_play(SEL_SE_AX_RACE);
            break;
    }
    sel_timer_set(0);
}

/* A mode menu item that leaves the module: sets RACE_SETUP_FLAG_LEAVE and its RACE_SETUP_FLAG_TO_* bit `flag`, which
 * sel_frame turns into the next mode (g_game_next_mode) once the fade-out has ended. */
static inline void sel_mode_leave(u32 flag) {
    g_race_setup.flags |= RACE_SETUP_FLAG_LEAVE;
    g_race_setup.flags |= flag;
    fade_start(0, 60, s_tasks2);
    s_disp_frames = 0;
    g_sound_bgm_flags |= SEL_FADE_LEAVE_ALL;
    sound_fade_start(SEL_FADE_LEAVE_ALL, 60);
}

/* The mode menu: the D-pad / stick of every usable controller moves the cursor (s_mode_menu_moves), A
 * (or the timer) decides the item as the race kind (item 0 only with two controllers), B leaves the
 * module. The items 3..10 act at once (the course menu, or another mode); 0..2 and 11 start the
 * transition to their sub-steps. */
/* @orig sel 0x00009788 */
void sel_mode_menu(RaceSetup* setup) {
    SelSceneWork* work;
    s16* cursor;
    PadButtons* pad;
    BOOL up;
    BOOL down;
    BOOL left;
    BOOL right;
    s16 decide;
    s16 dir;
    s16 next;
    s16 i;

    /* Get this scene's work record and the cursor for the current step. */
    work = &((SelSceneWork*)setup->scene_work)[(s16)(g_game_submode - SEL_SCENE_FIRST)];
    cursor = &work->steps[work->step].cursor;
    /* Let each usable controller move the cursor. */
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        pad = &g_pad_buttons[i];
        dir = -1;
        if (!sel_pad_type_usable(g_pad_type[i])) {
            continue;
        }
        if (!(g_race_setup.cancel_mask & (0x80000000u >> i))) {
            continue;
        }
        up = (pad->repeat & PAD_BUTTON_UP) || (pad->stick_repeat & PAD_STICK_UP);
        down = (pad->repeat & PAD_BUTTON_DOWN) || (pad->stick_repeat & PAD_STICK_DOWN);
        left = (pad->repeat & PAD_BUTTON_LEFT) || (pad->stick_repeat & PAD_STICK_LEFT);
        right = (pad->repeat & PAD_BUTTON_RIGHT) || (pad->stick_repeat & PAD_STICK_RIGHT);
        if (up) {
            dir = SEL_DIR_UP;
        }
        if (down) {
            dir = SEL_DIR_DOWN;
        }
        if (left) {
            dir = SEL_DIR_LEFT;
        }
        if (right) {
            dir = SEL_DIR_RIGHT;
        }
        /* Diagonal moves override the straight direction. */
        if (left && up) {
            dir = SEL_DIR_UP_LEFT;
        }
        if (left && down) {
            dir = SEL_DIR_DOWN_LEFT;
        }
        if (right && up) {
            dir = SEL_DIR_UP_RIGHT;
        }
        if (right && down) {
            dir = SEL_DIR_DOWN_RIGHT;
        }
        if (dir == -1) {
            continue;
        }
        next = s_mode_menu_moves[*cursor][dir];
        if (next == -1) {
            continue;
        }
        /* Move the cursor and record the frame of this player's move (RaceSetup.player_frame). */
        *cursor = next;
        sel_stamp_player(i);
        sound_se_play(SEL_SE_CURSOR);
        g_frame_counter_c = 0;
    }
    /* Read A/B for the mode menu; the set-up timer running out counts as A. */
    decide = sel_read_decide(RACE_SETUP_EVENT_MODE, SEL_DECIDE_TIMEOUT);
    /* A decides the item; VS Battle (item 0) needs two controllers unless RACE_SETUP_FLAG_DEBUG_MENUS is set. */
    if (g_race_setup.flags & RACE_SETUP_FLAG_DEBUG_MENUS) {
        if (decide > 0) {
            sel_mode_decided(setup, *cursor);
        }
    } else if (decide > 0 && (*cursor != 0 || sel_count_controllers() >= 2)) {
        sel_mode_decided(setup, *cursor);
    }
    /* B (where sel_may_cancel allows it) fades out back to the title screen (RACE_SETUP_FLAG_BACK_TO_TITLE). */
    if (decide < 0 && sel_may_cancel()) {
        sel_stamp_ready();
        g_race_setup.flags |= RACE_SETUP_FLAG_BACK_TO_TITLE;
        fade_stop();
        fade_start(0, (u8)s_fade_frames, s_tasks2);
        s_disp_frames = 0;
        sound_se_play(SEL_SE_CANCEL);
        g_sound_bgm_flags |= SOUND_BGM_FADE_OUT_0 | SOUND_SE_FADE_OUT;
    }
    /* Runs only in the frame an item was decided (sel_mode_update calls this menu while the mode is
     * RACE_SETUP_MODE_NONE): the mode starts its sub-step, its next scene, or leaves the module. */
    switch (setup->mode) {
        /* VS Battle: move to the players menu; the player count is raised to 2 or cut to the number of controllers. */
        case RACE_SETUP_MODE_VS_BATTLE:
            sel_trans_start(1, 0, 30, RACE_SETUP_TRANS_PLAYERS | RACE_SETUP_TRANS_FADE_IN);
            setup->player_count =
                setup->player_count < 2
                    ? 2
                    : (setup->player_count > sel_count_controllers() ? sel_count_controllers() : setup->player_count);
            break;
        /* Grand Prix and One Course: class menu. */
        case RACE_SETUP_MODE_GRAND_PRIX:
        case RACE_SETUP_MODE_ONE_COURSE:
            sel_trans_start(1, 0, 30, RACE_SETUP_TRANS_CLASS | RACE_SETUP_TRANS_FADE_IN);
            break;
        /* Time Attack: time attack / records menu. */
        case RACE_SETUP_MODE_TIME_ATTACK:
            sel_trans_start(1, 0, 30, RACE_SETUP_TRANS_TIME_ATTACK | RACE_SETUP_TRANS_FADE_IN);
            break;
        /* Practice and arcade Time Attack: course menu. */
        case RACE_SETUP_MODE_PRACTICE:
        case RACE_SETUP_MODE_AX_TIME_ATTACK:
            s_next_submode = SMD_SEL_COURSE;
            sel_fade_out();
            break;
        /* Story, Customize, Options, Replay and Pilot Profiles leave the module; once the fade-out has ended,
         * sel_frame turns their RACE_SETUP_FLAG_TO_* bit into the next mode (g_game_next_mode). */
        case RACE_SETUP_MODE_STORY:
            sel_mode_leave(RACE_SETUP_FLAG_TO_STORY);
            break;
        case RACE_SETUP_MODE_CUSTOMIZE:
            sel_mode_leave(RACE_SETUP_FLAG_TO_CUSTOMIZE);
            break;
        case RACE_SETUP_MODE_OPTIONS:
            sel_mode_leave(RACE_SETUP_FLAG_TO_OPTIONS);
            break;
        case RACE_SETUP_MODE_REPLAY:
            sel_mode_leave(RACE_SETUP_FLAG_TO_REPLAY);
            break;
        case RACE_SETUP_MODE_PROFILES:
            sel_mode_leave(RACE_SETUP_FLAG_TO_PROFILE);
            break;
        case RACE_SETUP_MODE_AX_RACE:
            /* with the arcade link (bg_lig 0xD6680, never on this console) unless L is held */
            if ((g_pad_buttons[g_race_setup.main_port].stick & PAD_TRIGGER_L_ANALOG) || ax_link_is_cabinet() == 0) {
                ax_link_reset();
                s_next_submode = SMD_SEL_COURSE;
            } else {
                s_next_submode = SMD_SEL_CHALLENGER_STANDBY;
            }
            sel_fade_out();
            break;
    }
}

/* The menu of Time Attack: a row 0..1 (up / down, clamped); returns it. */
/* @orig sel 0x0000A0E8 */
s16 sel_mode_time_attack_menu(RaceSetup* setup) {
    s16 old;
    s16 delta;
    s32 row;

    (void)setup;
    old = s_time_attack_row;
    delta = sel_read_up_down();
    row = s_time_attack_row + delta;
    s_time_attack_row = (s16)(row < 0 ? 0 : (row > 1 ? 1 : row));
    if (s_time_attack_row != old) {
        sound_se_play(SEL_SE_CURSOR);
        g_frame_counter_c = 0;
    }
    return s_time_attack_row;
}

/* The number of players (RaceSetup.player_count, up / down, wrapping): 2..controllers (0..controllers
 * with RACE_SETUP_FLAG_DEBUG_MENUS). VS Battle races them alone (racer_count), a single player with 30 racers. */
/* @orig sel 0x0000A25C */
void sel_mode_players_menu(RaceSetup* setup) {
    s16 count;
    s16 delta;
    s32 v;

    count = sel_count_controllers();
    delta = sel_read_up_down();
    if (g_race_setup.flags & RACE_SETUP_FLAG_DEBUG_MENUS) {
        v = setup->player_count + delta;
        setup->player_count = (s16)(v > count ? 0 : (v < 0 ? count : v));
    } else {
        v = setup->player_count + delta;
        setup->player_count = (s16)(v > count ? 2 : (v < 2 ? count : v));
    }
    if (delta != 0) {
        sound_se_play(SEL_SE_CURSOR);
        g_frame_counter_c = 0;
    }
    if (setup->mode == RACE_SETUP_MODE_VS_BATTLE) {
        setup->racer_count = setup->player_count;
        if (setup->player_count == 1) {
            setup->racer_count = 30;
        }
    }
}

/* The number of racers (RaceSetup.racer_count, up / down, wrapping): the players (at least 1) .. 30 (with
 * RACE_SETUP_FLAG_EXISTING_ONLY: s_max_racers). */
/* @orig sel 0x0000A480 */
void sel_mode_racers_menu(RaceSetup* setup) {
    s16 max;
    s16 delta;
    s16 i;
    s32 v;

    max = (setup->flags & RACE_SETUP_FLAG_EXISTING_ONLY) ? s_max_racers : 30;
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        /* the original loops here without doing anything */
    }
    delta = sel_read_up_down();
    v = setup->racer_count + delta;
    if (v > max) {
        v = setup->player_count > 1 ? setup->player_count : 1;
    } else if (v < (setup->player_count > 1 ? setup->player_count : 1)) {
        v = max;
    }
    setup->racer_count = (s16)v;
    if (delta != 0) {
        sound_se_play(SEL_SE_CURSOR);
        g_frame_counter_c = 0;
    }
}

/* The class (RaceSetup.race_class = chosen_class, up / down, wrapping): 0..2, 0..3 (RACE_SETUP_CLASS_MASTER) once
 * progress_is_master_class_unlocked reports the Master class unlocked. */
/* @orig sel 0x0000A634 */
void sel_mode_class_menu(RaceSetup* setup) {
    s32 unlocked;
    s16 delta;
    s32 v;

    unlocked = progress_is_master_class_unlocked() != 0;
    delta = sel_read_up_down();
    if (unlocked) {
        v = setup->race_class + delta;
        setup->race_class =
            (s16)(v > RACE_SETUP_CLASS_MASTER ? RACE_SETUP_CLASS_NOVICE
                                              : (v < RACE_SETUP_CLASS_NOVICE ? RACE_SETUP_CLASS_MASTER : v));
    } else {
        v = setup->race_class + delta;
        setup->race_class =
            (s16)(v > RACE_SETUP_CLASS_EXPERT ? RACE_SETUP_CLASS_NOVICE
                                              : (v < RACE_SETUP_CLASS_NOVICE ? RACE_SETUP_CLASS_EXPERT : v));
    }
    setup->chosen_class = setup->race_class;
    if (delta != 0) {
        sound_se_play(SEL_SE_CURSOR);
        g_frame_counter_c = 0;
    }
}

/* ---------------------------------------------------------------------------------------------- */
/* The menus of the course scene                                                                  */
/* ---------------------------------------------------------------------------------------------- */

/* Whether course list `cup` may be chosen: the cups 1..3 always, cup 4 and the AX list 5 once unlocked
 * (spline 0xFA070 / 0xFA0BC), list 0 (every course) only with RACE_SETUP_FLAG_DEBUG_MENUS. */
/* @orig sel 0x0000A7DC */
s32 sel_cup_is_open(s16 cup) {
    if (g_race_setup.flags & RACE_SETUP_FLAG_DEBUG_MENUS) {
        if (cup == 0) {
            return 1;
        }
        if (cup >= 1 && cup <= 3) {
            return 1;
        }
        if (cup == 4 && progress_is_diamond_cup_unlocked() != 0) {
            return 1;
        }
        if (cup == SEL_CUP_AX && progress_is_ax_cup_available(g_race_setup.mode == RACE_SETUP_MODE_GRAND_PRIX) != 0) {
            return 1;
        }
    } else {
        if (cup >= 1 && cup <= 3) {
            return 1;
        }
        if (cup == 4 && progress_is_diamond_cup_unlocked() != 0) {
            return 1;
        }
        if (cup == SEL_CUP_AX && progress_is_ax_cup_available(g_race_setup.mode == RACE_SETUP_MODE_GRAND_PRIX) != 0) {
            return 1;
        }
    }
    return 0;
}

/* Left / right choose the course list (wrapping over the open ones; in the arcade mode the lists
 * 6..8); the course goes back to the first of the list. */
/* @orig sel 0x0000A90C */
void sel_course_cup_menu(RaceSetup* setup) {
    s16 delta;
    s32 v;

    delta = sel_read_left_right();
    if (delta == 0) {
        return;
    }
    if (setup->flags & RACE_SETUP_FLAG_AX) {
        v = setup->cup + delta;
        setup->cup = (s16)(v > 8 ? 6 : (v < 6 ? 8 : v));
    } else {
        do {
            v = setup->cup + delta;
            setup->cup = (s16)(v > SEL_CUP_NUM - 1 ? 0 : (v < 0 ? SEL_CUP_NUM - 1 : v));
        } while (!sel_cup_is_open(setup->cup));
    }
    setup->cup_course = 0;
    sound_se_play(SEL_SE_CURSOR);
}

/* Steps the course of the course list by `step` (0: keeps it unless it may not be chosen). List 0 holds
 * every course id (with RACE_SETUP_FLAG_EXISTING_ONLY only the existing ones); the other lists are tried at most
 * SEL_CUP_COURSE_NUM times for an existing course (in the AX list an unlocked one, spline 0xF89E4)
 * (inlined twice by the original). */
static void sel_course_step(RaceSetup* setup, s16 step) {
    s32 course;
    s32 v;
    s32 locked;
    s16 count;
    s16 dir;
    s8 tries;

    if (setup->cup == 0) {
        course = setup->course < 0 ? 0 : (setup->course > SEL_COURSE_ID_MAX ? SEL_COURSE_ID_MAX : setup->course);
        if ((setup->flags & RACE_SETUP_FLAG_EXISTING_ONLY) && step == 0 && s_course_exists[course] == 0) {
            step = 1;
        }
        count = (s16)(step < 0 ? -step : step);
        dir = step < 0 ? -1 : (step > 0 ? 1 : 0);
        while (count-- > 0) {
            v = course + dir;
            course = v > SEL_COURSE_ID_MAX ? 0 : (v < 0 ? SEL_COURSE_ID_MAX : v);
            if (setup->flags & RACE_SETUP_FLAG_EXISTING_ONLY) {
                while (s_course_exists[course] == 0) {
                    v = course + dir;
                    course = v > SEL_COURSE_ID_MAX ? 0 : (v < 0 ? SEL_COURSE_ID_MAX : v);
                }
            }
        }
        setup->cup_course = (s16)course;
        setup->course = setup->cup_course;
        return;
    }
    tries = 0;
    do {
        locked = 0;
        v = setup->cup_course + step;
        setup->cup_course = (s16)(v > SEL_CUP_COURSE_LAST ? 0 : (v < 0 ? SEL_CUP_COURSE_LAST : v));
        setup->course = sel_cup_get_course(setup->cup, setup->cup_course);
        if (setup->course == -1 && step == 0) {
            step = 1;
        }
        if (setup->cup == SEL_CUP_AX) {
            if ((setup->cup_course == SEL_CUP_COURSE_LAST && progress_is_ax_course_unlocked(0) == 0) ||
                (setup->cup_course != SEL_CUP_COURSE_LAST &&
                 progress_is_ax_course_unlocked((u8)(setup->cup_course + 1)) == 0)) {
                locked = 1;
                if (step == 0) {
                    step = 1;
                }
            }
        }
        tries++;
    } while ((setup->course == -1 || s_course_exists[setup->course] == 0 || locked != 0) &&
             tries < SEL_CUP_COURSE_NUM);
}

/* Makes the course of the course list one that may be chosen; outside Grand Prix the course preview
 * is reloaded (screen_effect 0x7B2E8). */
/* @orig sel 0x0000AB98 */
void sel_course_select_first(RaceSetup* setup) {
    sel_course_step(setup, 0);
    if (g_race_setup.mode != RACE_SETUP_MODE_GRAND_PRIX) {
        sel_wait_loading();
    }
    if (g_race_setup.mode != RACE_SETUP_MODE_GRAND_PRIX && !(setup->flags & RACE_SETUP_FLAG_NO_MODELS)) {
        stage_load_sel(setup->course);
    }
}

/* Left / right choose the course in the list (not in Grand Prix); Z toggles the alternative music
 * (sel_update_bgm_alt); in the arcade time attack the analog L / R triggers choose RaceSetup.ax_ghost
 * (RACE_SETUP_AX_GHOST_*; the staff ghost while L is held on the top ranking ghost). */
/* @orig sel 0x0000AE14 */
void sel_course_course_menu(RaceSetup* setup) {
    s16 delta;
    s16 old_course;
    s16 move;
    s16 i;
    s32 v;

    delta = sel_read_left_right();
    if (g_race_setup.mode == RACE_SETUP_MODE_GRAND_PRIX) {
        delta = 0;
    }
    old_course = setup->course;
    sel_course_step(setup, delta);
    if (old_course != setup->course) {
        sound_se_play(SEL_SE_CURSOR);
    }
    sel_update_bgm_alt(setup->course);
    if (g_race_setup.mode == RACE_SETUP_MODE_AX_TIME_ATTACK) {
        move = 0;
        for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
            if (g_pad_status_raw[i].err == PAD_ERR_NO_CONTROLLER) {
                continue;
            }
            if (!(g_race_setup.cancel_mask & (0x80000000u >> i))) {
                continue;
            }
            if (g_pad_buttons[i].stick_repeat & PAD_TRIGGER_L_ANALOG) {
                move--;
            }
            if (g_pad_buttons[i].stick_repeat & PAD_TRIGGER_R_ANALOG) {
                move++;
            }
            if (g_pad_buttons[i].stick_repeat & PAD_TRIGGER_R_ANALOG) {
                sel_stamp_player(i);
            } else if (g_pad_buttons[i].stick_repeat & PAD_TRIGGER_L_ANALOG) {
                sel_stamp_player(i);
            }
        }
        if (move != 0) {
            v = g_race_setup.ax_ghost + move;
            g_race_setup.ax_ghost = (s16)(v > RACE_SETUP_AX_GHOST_TOP_RANKING
                                              ? RACE_SETUP_AX_GHOST_NONE
                                              : (v < RACE_SETUP_AX_GHOST_NONE ? RACE_SETUP_AX_GHOST_TOP_RANKING : v));
            sound_se_play(SEL_SE_CURSOR);
        }
        if (g_race_setup.ax_ghost == RACE_SETUP_AX_GHOST_TOP_RANKING &&
            (g_pad_buttons_all.stick & PAD_TRIGGER_L_ANALOG)) {
            g_race_setup.ax_ghost = RACE_SETUP_AX_GHOST_STAFF;
        }
        if (g_race_setup.ax_ghost == RACE_SETUP_AX_GHOST_STAFF && !(g_pad_buttons_all.stick & PAD_TRIGGER_L_ANALOG)) {
            g_race_setup.ax_ghost = RACE_SETUP_AX_GHOST_TOP_RANKING;
        }
    }
    if (delta != 0 && !(setup->flags & RACE_SETUP_FLAG_NO_MODELS)) {
        stage_load_sel(setup->course);
    }
}

/* ---------------------------------------------------------------------------------------------- */
/* The machine map                                                                                */
/* ---------------------------------------------------------------------------------------------- */

/* The next machine from `machine` on the machine map in direction drow / dcol (bg_aur 0x152FAC with
 * RACE_SETUP_FLAG_MAP_PER_PLAYER or _MAP_FOLLOW, else 0x152A28). */
static inline s16 sel_map_step(s16 player, s16 machine, s16 drow, s16 dcol) {
    if (g_race_setup.flags & (RACE_SETUP_FLAG_MAP_PER_PLAYER | RACE_SETUP_FLAG_MAP_FOLLOW)) {
        return machine_map_move_player(player, machine, drow, dcol, &g_sel_car_map, g_sel_car_map_rows, g_sel_car_map_cols);
    }
    return machine_map_move_wrap(machine, drow, dcol, &g_sel_car_map, g_sel_car_map_rows, g_sel_car_map_cols);
}

/* The machine map of the players: each player moves over the map (in the arcade mode only the first
 * controller, left / right also with the analog triggers) and decides with A (or the timer), which
 * plays the pilot's voice, queues the loads of the machine's pilot files (Grand Prix: of the first
 * course's stage) and takes over a custom machine; B goes back a step (or out of the map). Returns 1
 * once enough players have decided (RaceSetup.player_count), -1 to leave the map, else 0. */
/* @orig sel 0x0000B2C8 */
s16 sel_machine_map_update(RaceSetup* setup) {
    char tpl_path[0x20];
    char gma_path[0x20];
    char name[0x40];
    char path[0x40];
    SelSceneWork* work;
    SelWait* wait;
    PadButtons* pad;
    CustomMachine* custom;
    s16* slot;
    s64 taken;
    s32 prev_heap;
    u32 size;
    u32 flags;
    s32 idx;
    s32 players_next;
    s16 row;
    s16 col;
    s16 decided;
    s16 players;
    s16 machine;
    s16 drow;
    s16 dcol;
    s16 cur;
    s16 next;
    s16 player;
    s16 course;
    s16 i;
    s16 j;
    s16 k;
    u8 id;

    work = &((SelSceneWork*)setup->scene_work)[(s16)(g_game_submode - SEL_SCENE_FIRST)];
    decided = 0;
    players = 0;
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        if (setup->players[i].machine != -1) {
            players++;
        }
    }
    players_next = players + 1;
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        wait = &work->waits[i];
        pad = &g_pad_buttons[i];
        dcol = 0;
        machine = setup->players[i].machine;
        drow = 0;
        if (wait->state == SEL_WAIT_CHOOSING) {
            if ((g_race_setup.cancel_mask & (0x80000000u >> i)) && (pad->pressed & PAD_BUTTON_B) && sel_may_cancel()) {
                sound_se_play(SEL_SE_CANCEL);
                if (s_load_buffer_free_queued == 0) {
                    load_request_default_buffer();
                    s_load_buffer_free_queued = 1;
                    load_request_call(sel_load_buffer_free, &s_load_buffer);
                    sel_wait_loading();
                }
                return -1;
            }
            if ((g_race_setup.flags & RACE_SETUP_FLAG_AX) && (g_race_setup.flags & RACE_SETUP_FLAG_AX_PILOT_MOTIONS) &&
                s_pad_link[i].state == SEL_LINK_LIVE) {
                sel_play_wait_motion(i, machine, &s_cars[i], &s_robs[i], 1, s_wait_motion_names, 4);
            }
        } else if ((pad->pressed & PAD_BUTTON_B) && sel_may_cancel()) {
            /* back to choosing: the machine (or the custom machine taken over) is given up */
            sel_wait_clear(wait);
            sel_set_player_event(i, RACE_SETUP_EVENT_MAP, 0);
            sound_se_play(SEL_SE_CANCEL);
            flags = g_race_setup.flags;
            player = (flags & RACE_SETUP_FLAG_AX) ? 0 : i;
            slot = &g_race_setup.players[player].machine;
            if (*slot != -1 && (*slot >= SEL_MACHINE_PLAYER_CUSTOM || (flags & RACE_SETUP_FLAG_ONE_PLAYER))) {
                if (flags & RACE_SETUP_FLAG_AX) {
                    idx = car_get_main_player();
                    mem_set_fast(&((CustomMachine*)game_get_custom_machines())[idx], 0, sizeof(CustomMachine));
                } else {
                    mem_set_fast(&((CustomMachine*)game_get_custom_machines())[player], 0, sizeof(CustomMachine));
                }
                if (!(g_race_setup.flags & RACE_SETUP_FLAG_ONE_PLAYER)) {
                    /* the original fetches the record again without using it */
                    (void)game_get_custom_machines();
                    if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
                        (void)car_get_main_player();
                        (void)game_get_custom_machines();
                    }
                    *slot = -1;
                    if (*slot == -1) {
                        if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
                            *slot = s_default_machines_ax[player];
                        } else {
                            *slot = s_default_machines[player];
                        }
                    }
                }
            }
            machine = setup->players[i].machine;
            load_cancel_all();
            if (s_load_buffer != SEL_LOAD_BUFFER_NONE) {
                load_request_default_buffer();
                s_load_buffer_free_queued = 1;
                load_request_call(sel_load_buffer_free, &s_load_buffer);
            }
        } else if (wait->state == SEL_WAIT_READY) {
            decided++;
            continue;
        } else if (wait->state == SEL_WAIT_DECIDED) {
            if (pad->pressed & PAD_BUTTON_A) {
                wait->state = SEL_WAIT_READY;
            }
            continue;
        }

        /* moving */
        if (!sel_timer_is_off()) {
            if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
                if (i == 0) {
                    if (g_sel_map_full != 0) {
                        if ((pad->repeat & PAD_BUTTON_UP) || (pad->stick_repeat & PAD_STICK_UP)) {
                            sound_se_play(SEL_SE_CURSOR);
                            drow = -1;
                        }
                        if ((pad->repeat & PAD_BUTTON_DOWN) || (pad->stick_repeat & PAD_STICK_DOWN)) {
                            sound_se_play(SEL_SE_CURSOR);
                            drow++;
                        }
                    }
                    if ((pad->repeat & PAD_BUTTON_LEFT) || (pad->stick_repeat & PAD_STICK_LEFT) ||
                        (pad->stick_repeat & PAD_TRIGGER_L_ANALOG)) {
                        sound_se_play(SEL_SE_CURSOR);
                        dcol = -1;
                    }
                    if ((pad->repeat & PAD_BUTTON_RIGHT) || (pad->stick_repeat & PAD_STICK_RIGHT) ||
                        (pad->stick_repeat & PAD_TRIGGER_R_ANALOG)) {
                        sound_se_play(SEL_SE_CURSOR);
                        dcol++;
                    }
                }
            } else if (setup->players[i].machine != -1) {
                if ((pad->repeat & PAD_BUTTON_UP) || (pad->stick_repeat & PAD_STICK_UP)) {
                    sound_se_play(SEL_SE_CURSOR);
                    drow = -1;
                }
                if ((pad->repeat & PAD_BUTTON_DOWN) || (pad->stick_repeat & PAD_STICK_DOWN)) {
                    sound_se_play(SEL_SE_CURSOR);
                    drow++;
                }
                if ((pad->repeat & PAD_BUTTON_LEFT) || (pad->stick_repeat & PAD_STICK_LEFT)) {
                    sound_se_play(SEL_SE_CURSOR);
                    dcol = -1;
                }
                if ((pad->repeat & PAD_BUTTON_RIGHT) || (pad->stick_repeat & PAD_STICK_RIGHT)) {
                    sound_se_play(SEL_SE_CURSOR);
                    dcol++;
                }
            }
        }
        if (dcol != 0 || drow != 0) {
            cur = setup->players[i].machine;
            /* a player without a machine may not join once enough have one */
            if (players_next > setup->player_count && cur == -1) {
                continue;
            }
            next = sel_map_step(i, cur, drow, dcol);
            if (cur != next) {
                sel_stamp_player(i);
            }
            if (setup->flags & RACE_SETUP_FLAG_UNIQUE_MACHINES) {
                /* skip the machines of the other players (the original builds a 64-bit mask of
                 * (s32)(1 << machine) values) */
                taken = 0;
                for (j = 0; j < PAD_MAX_CONTROLLERS; j++) {
                    if (i != j && setup->players[j].machine != -1) {
                        taken |= (s64)(s32)sel_ppc_slw(1, setup->players[j].machine);
                    }
                }
                while (taken & (s64)(s32)sel_ppc_slw(1, next)) {
                    next = sel_map_step(i, next, drow, dcol);
                }
            }
            setup->players[i].machine = next;
        }

        /* deciding */
        if (setup->players[i].machine == -1) {
            continue;
        }
        setup->players[i].color_bit = 1;
        if (!(pad->pressed & PAD_BUTTON_A) && !sel_timer_is_off()) {
            continue;
        }
        sel_timer_set(0);
        /* port: the console leaves row / col as they were on the stack when the machine is not on the map */
        row = 0;
        col = 0;
        machine_map_find(&row, &col, setup->players[i].machine, 0, &g_sel_car_map, g_sel_car_map_rows,
                    g_sel_car_map_cols);
        if (!(g_sel_car_map.cells[row][col].flags & (SEL_MAP_CELL_LOCKED | SEL_MAP_CELL_HIDDEN))) {
            if ((g_race_setup.flags & RACE_SETUP_FLAG_AX) && (g_race_setup.flags & RACE_SETUP_FLAG_AX_PILOT_MOTIONS)) {
                sel_play_decide_motion(i, machine, &s_cars[i], &s_robs[i], wait);
                wait->state = SEL_WAIT_DECIDED;
            } else {
                if (wait->state != SEL_WAIT_READY) {
                    decided++;
                }
                wait->state = SEL_WAIT_READY;
            }
            sel_set_player_event(i, RACE_SETUP_EVENT_MAP, 1);
            idx = (s16)(setup->players[i].machine - SEL_MACHINE_CUSTOM_FIRST);
            /* port: the machines 0x36..0x39 give the records 13..16, past the end of s_custom_machines (the
             * console reads whatever follows the module's .bss there); they count as not valid */
            if (idx >= 0 && idx < SEL_CUSTOM_NUM) {
                custom = &s_custom_machines[idx];
                if ((custom->flags & CUSTOM_MACHINE_FLAG_VALID) && !(custom->flags & CUSTOM_MACHINE_FLAG_PARTS)) {
                    sound_pilot_voice_select(custom->base_machine);
                } else {
                    sound_pilot_voice_select(setup->players[i].machine);
                }
            } else {
                sound_pilot_voice_select(setup->players[i].machine);
            }
            sound_se_play(SEL_SE_DECIDE);
            if (s_load_buffer == SEL_LOAD_BUFFER_NONE) {
                /* port: the console keeps the value alloc_use_game_heap leaves in r3, the previous
                 * current heap (returned by heap_set_current), which is g_main_heap before the call. */
                prev_heap = g_main_heap;
                alloc_use_game_heap();
                size = (u32)heap_check(g_main_heap) - 0x10000;
                s_load_buffer = alloc_malloc(g_main_heap, size, s_file_name, 5805);
                if (size > 0x1E000) {
                    load_request_buffer(s_load_buffer, size);
                    s_load_buffer_free_queued = 0;
                }
                heap_set_current(prev_heap);
            }
            if (g_race_setup.mode != RACE_SETUP_MODE_GRAND_PRIX) {
                /* the pilot files of the machine */
                machine = setup->players[i].machine;
                if (!(g_race_setup.flags & RACE_SETUP_FLAG_NO_MODELS) && machine <= SEL_MACHINE_NUM - 1) {
                    load_request_file(sel_rob_arc_path(machine, (s32)s_player_mask), LOAD_REQ_FILE);
                    avfile_change_dir("vehicle");
                    avfile_change_dir((const char*)car_get_file_name(machine, name, 0));
                    for (k = 5; k <= 7; k++) {
                        car_get_tpl_name(machine, path, (u8)k, 0);
                        load_request_file(path, LOAD_REQ_FILE);
                    }
                    avfile_change_dir("../../");
                }
            } else {
                /* Grand Prix: the stage of the first course of the list */
                course = sel_cup_get_course(g_race_setup.cup, 0);
                game_request_efcmdl();
                bitmap_prefetch_ctgr(BITMAP_CTGR_VIEW);
                bitmap_prefetch_ctgr(BITMAP_CTGR_SEL);
                bitmap_prefetch_ctgr(BITMAP_CTGR_SEL1P);
                bitmap_prefetch_ctgr(BITMAP_CTGR_SELGF);
                game_request_extra_gma(1);
                sprintf(tpl_path, "stage/selst%02d.tpl.lz", course);
                sprintf(gma_path, "stage/selst%02d.gma.lz", course);
                load_request_file(tpl_path, LOAD_REQ_FILE);
                load_request_file(gma_path, LOAD_REQ_FILE);
                load_set_permanent_mode(FALSE);
            }
            sel_timer_set(0);
            /* a custom machine chosen on the map is taken over as the player's own machine */
            flags = g_race_setup.flags & RACE_SETUP_FLAG_AX;
            player = flags ? 0 : i;
            slot = &g_race_setup.players[player].machine;
            /* port: records past the end of s_custom_machines (machines 0x36..0x39) count as not valid,
             * see above */
            if (*slot != -1 && (s16)(*slot - SEL_MACHINE_CUSTOM_FIRST) >= 0 &&
                (s16)(*slot - SEL_MACHINE_CUSTOM_FIRST) < SEL_CUSTOM_NUM) {
                custom = &s_custom_machines[(s16)(*slot - SEL_MACHINE_CUSTOM_FIRST)];
                if (custom->flags & CUSTOM_MACHINE_FLAG_VALID) {
                    if (flags != 0) {
                        game_set_custom_machine((u8)car_get_main_player(), custom);
                        id = (u8)*slot;
                        idx = car_get_main_player();
                        ((CustomMachine*)game_get_custom_machines())[idx].id = id;
                    } else {
                        game_set_custom_machine((u8)player, custom);
                        id = (u8)*slot;
                        ((CustomMachine*)game_get_custom_machines())[player].id = id;
                    }
                    if (!(g_race_setup.flags & RACE_SETUP_FLAG_ONE_PLAYER)) {
                        *slot = (s16)(player + SEL_MACHINE_PLAYER_CUSTOM);
                    }
                }
            }
        }
        g_race_setup.help_icons_on = 0;
    }
    if (decided >= setup->player_count) {
        if (s_load_buffer_free_queued == 0) {
            load_request_default_buffer();
            s_load_buffer_free_queued = 1;
            load_request_call(sel_load_buffer_free, &s_load_buffer);
        }
        return 1;
    }
    return 0;
}

/* The players and racers of the chosen race kind (RaceSetup.mode), then the view flags: one view for
 * one player (RACE_SETUP_FLAG_ONE_PLAYER), two for two (RACE_SETUP_FLAG_TWO_PLAYERS). */
/* @orig sel 0x0000BD64 */
void sel_setup_racers(RaceSetup* setup) {
    s16 min;
    s16 v;

    switch (setup->mode) {
        case RACE_SETUP_MODE_GRAND_PRIX:
        case RACE_SETUP_MODE_ONE_COURSE:
            setup->player_count = 1;
            setup->racer_count = (setup->flags & RACE_SETUP_FLAG_EXISTING_ONLY) ? s_max_racers : 30;
            break;
        case RACE_SETUP_MODE_VS_BATTLE:
            if (g_race_setup.flags & RACE_SETUP_FLAG_DEBUG_MENUS) {
                min = setup->player_count > 1 ? setup->player_count : 1;
                v = setup->racer_count > min ? setup->racer_count : min;
                setup->racer_count = v < 1 ? 1 : v;
            } else {
                setup->racer_count = setup->player_count;
            }
            break;
        case RACE_SETUP_MODE_TIME_ATTACK:
        case RACE_SETUP_MODE_PRACTICE:
            setup->player_count = 1;
            setup->racer_count = 1;
            break;
        case RACE_SETUP_MODE_AX_RACE:
            setup->racer_count = 30;
            setup->player_count = 1;
            setup->race_class = RACE_SETUP_CLASS_STANDARD;
            break;
        case RACE_SETUP_MODE_AX_TIME_ATTACK:
            setup->player_count = 1;
            setup->racer_count = 1;
            setup->race_class = RACE_SETUP_CLASS_STANDARD;
            break;
    }
    if (setup->player_count <= 1) {
        setup->flags |= RACE_SETUP_FLAG_ONE_PLAYER;
        return;
    }
    setup->flags &= ~RACE_SETUP_FLAG_ONE_PLAYER;
    if (setup->player_count == 2) {
        setup->flags |= RACE_SETUP_FLAG_TWO_PLAYERS;
    } else {
        setup->flags &= ~RACE_SETUP_FLAG_TWO_PLAYERS;
    }
}

/* Called by sel_course_exit; empty. */
/* @orig sel 0x0000BEF0 */
void sel_course_exit_hook(RaceSetup* setup) { (void)setup; }

/* Called by sel_machine_exit; empty. */
/* @orig sel 0x0000BEF4 */
void sel_machine_exit_hook(RaceSetup* setup) { (void)setup; }

/* ---------------------------------------------------------------------------------------------- */
/* Racers, scene steps and loading                                                                */
/* ---------------------------------------------------------------------------------------------- */

/* sel_com_exit: the same code as sel_setup_racers (a copy in the original). */
/* @orig sel 0x0000BEF8 */
void sel_com_setup_racers(RaceSetup* setup) { sel_setup_racers(setup); }

/* sel_config_exit: the same code as sel_setup_racers (a copy in the original). */
/* @orig sel 0x0000C084 */
void sel_config_setup_racers(RaceSetup* setup) { sel_setup_racers(setup); }

/* Restarts a scene: its step goes back to 0 and the waits of the players are cleared. */
/* @orig sel 0x0000C210 */
void sel_scene_reset(RaceSetup* setup, s16 submode) {
    SelSceneWork* work = &((SelSceneWork*)setup->scene_work)[(s16)(submode - SEL_SCENE_FIRST)];

    work->step = 0;
    mem_set_fast(work->waits, 0, sizeof(work->waits));
}

/* The step of a scene. */
/* @orig sel 0x0000C258 */
s16 sel_scene_get_step(RaceSetup* setup, s16 submode) {
    return ((SelSceneWork*)setup->scene_work)[(s16)(submode - SEL_SCENE_FIRST)].step;
}

/* The next step of a scene. */
/* @orig sel 0x0000C274 */
void sel_scene_next_step(RaceSetup* setup, s16 submode) {
    ((SelSceneWork*)setup->scene_work)[(s16)(submode - SEL_SCENE_FIRST)].step++;
}

/* The previous step of a scene. */
/* @orig sel 0x0000C298 */
void sel_scene_prev_step(RaceSetup* setup, s16 submode) {
    ((SelSceneWork*)setup->scene_work)[(s16)(submode - SEL_SCENE_FIRST)].step--;
}

/* ---------------------------------------------------------------------------------------------- */
/* SMD_SEL_CUST_LOAD: the garage files of the memory cards                                        */
/* ---------------------------------------------------------------------------------------------- */

/* A buffer for one garage file and the memory card tasks of custom_memcard.c. */
/* @orig sel 0x0000C2BC */
void sel_cust_load_init(void) {
    s_cust_load_buf = alloc_calloc(g_main_heap, SEL_CUSTOM_PER_CARD * sizeof(CustomMachine), s_file_name, 5990);
    custom_memcard_init(s_tasks, s_tasks2);
    s_next_submode = -1;
}

/* Loads the garage file of every memory card slot marked in s_memcard_slots_change (A first), one per
 * run of the scene, then goes on to the machine map (sel_set_custom_machines hands the machines over). */
/* @orig sel 0x0000C328 */
void sel_cust_load_update(void) {
    s32 next;
    s16 slots;
    s16 slot;

    if (custom_memcard_is_busy() != 0) {
        return;
    }
    if (sel_scene_busy()) {
        return;
    }
    if (s_next_submode != -1) {
        next = s_next_submode;
        s_next_submode = -1;
        g_game_next_submode = (s16)next;
        return;
    }
    if (s_cust_load_requested != 0) {
        s_cust_load_requested = 0;
        if (s_memcard_slots_change != 0) {
            /* the other slot: this scene once more */
            s_next_submode = SMD_SEL_CUST_LOAD;
            mode_set_draw_early(1);
        } else {
            s_next_submode = SMD_SEL_MACHINE;
            sel_fade_out();
        }
        sel_set_custom_machines(s_custom_machines);
    } else {
        slots = s_memcard_slots_change;
        s_cust_load_requested = 1;
        slot = 4;
        if (slots & 0x1) {
            slot = 0;
            s_memcard_slots_change = slots & ~0x1;
        } else if (slots & 0x2) {
            slot = 1;
            s_memcard_slots_change = slots & ~0x2;
        }
        custom_memcard_load_garage(s_cust_load_buf, slot);
    }
}

/* Takes the loaded machines (s_custom_machines[0..3] from slot A, [4..7] from slot B) unless the memory
 * card reported an error, ends the memory card tasks and frees the buffer. */
/* @orig sel 0x0000C49C */
void sel_cust_load_exit(void) {
    if (custom_memcard_get_chan() == 0) {
        if (memcard_get_last_result() == 0) {
            mem_copy_fast(&s_custom_machines[0], s_cust_load_buf, SEL_CUSTOM_PER_CARD * sizeof(CustomMachine));
            s_custom_card_a = 1;
        } else {
            s_custom_card_a = 0;
        }
    }
    if (custom_memcard_get_chan() == 1) {
        if (memcard_get_last_result() == 0) {
            mem_copy_fast(&s_custom_machines[SEL_CUSTOM_PER_CARD], s_cust_load_buf,
                          SEL_CUSTOM_PER_CARD * sizeof(CustomMachine));
            s_custom_card_b = 1;
        } else {
            s_custom_card_b = 0;
        }
    }
    custom_memcard_exit();
    alloc_free(g_main_heap, s_cust_load_buf, s_file_name, 6048);
}

/* Waits until load.c and the sound streams are idle (keeps reading the controllers and checking the
 * reset buttons), then until the drawing has finished. */
/* @orig sel 0x0000C594 */
void sel_wait_loading(void) {
    while (load_is_loading() || som_is_busy()) {
        load_update();
        pad_update();
        reset_check();
        VIWaitForRetrace();
    }
    av_wait_draw_done();
}

/* Load request (load_request_call): frees the load buffer of the module (arg: &s_load_buffer). */
/* @orig sel 0x0000C5E0 */
void sel_load_buffer_free(void* arg) {
    void** buffer = arg;
    s32 prev_heap;

    /* port: the console keeps the value alloc_use_game_heap leaves in r3, the previous current heap
     * (returned by heap_set_current), which is g_main_heap before the call. */
    prev_heap = g_main_heap;
    alloc_use_game_heap();
    if (*buffer != SEL_LOAD_BUFFER_NONE) {
        alloc_free(g_main_heap, *buffer, s_file_name, 6174);
        *buffer = SEL_LOAD_BUFFER_NONE;
    }
    heap_set_current(prev_heap);
}

/* Load request (load_request_call): records where the next file goes in ARAM (arg: an entry of
 * g_game_aram_marks). */
/* @orig sel 0x0000C654 */
void sel_aram_mark(void* arg) {
    u32* mark = arg;

    *mark = load_get_aram_next();
}

/* ---------------------------------------------------------------------------------------------- */
/* Memory card scenes                                                                             */
/* ---------------------------------------------------------------------------------------------- */

/* The memcard_is_done() value the memcard_load_calc task saved after loading the card's game data (0 while there is
 * no card). The memory card bar (sel_memcard_bar_disp) reads it. */
/* @orig sel 0x0000C684 */
s32 sel_card_load_result(void) { return s_card_load_result; }

/* Non-zero once the memcard_load_calc task has asked for the game data of the card in slot B; 0 again while there is
 * no card. */
/* @orig sel 0x0000C694 */
u8 sel_card_game_load_requested(void) { return s_card_game_load_requested; }

/* The task "memcard_load_calc" of SMD_SEL_CARD_ALL: with a checked memory card in slot B it loads the
 * game data and then the garage file of the card into s_custom_machines[4..7], one step whenever the
 * memory card is idle; without one it clears the custom machines. */
/* @orig sel 0x0000C6A4 */
void sel_memcard_load_calc(void* arg) {
    MemcardRequest req;
    u32 state;

    (void)arg;
    if (memcard_get_busy() != 0) {
        return;
    }
    if (g_memcard_boot_check != 0 && memcard_has_card(1) != 0) {
        state = s_card_load_state;
        if (state & SEL_CARD_LOAD_DONE) {
            return;
        }
        if (state & SEL_CARD_LOAD_STOPPED) {
            return;
        }
        if (state == 0) {
            s_card_load_state = state | SEL_CARD_LOAD_START;
            return;
        }
        switch (ppc_cntlzw(state)) {
            case 0: /* SEL_CARD_LOAD_START */
                if (memcard_get_card_state(1) != 0) {
                    break;
                }
                s_card_game_load_requested = 1;
                mem_set_fast(&req, 0, sizeof(req));
                req.type = MEMCARD_FILE_GAME;
                req.flags = SEL_MEMCARD_LOAD_FLAGS_TASK;
                req.data = &g_save_data;
                memcard_request(MEMMODE_LOAD, 4, &req);
                s_card_load_state &= ~SEL_CARD_LOAD_START;
                s_card_load_state |= SEL_CARD_LOAD_GAME;
                break;
            case 2: /* SEL_CARD_LOAD_GAME */
                s_card_load_result = memcard_is_done();
                progress_load_from_save();
                if (memcard_get_last_result() != 0) {
                    break;
                }
                mem_set_fast(&req, 0, sizeof(req));
                req.type = MEMCARD_FILE_GARAGE;
                req.flags = SEL_MEMCARD_LOAD_FLAGS_TASK;
                /* port: the garage file goes straight into the CustomMachine records, as on the console. The port
                 * writes that file as a copy of its native records (host byte order, docs/INPUT_AND_SAVES.md "Byte
                 * order of the game's saves, replays and ghosts"), so it reads back unchanged, like the garage loads
                 * of the machine select (SMD_SEL_CUST_LOAD, custom_memcard_load_garage). This task belongs to the
                 * arcade card scenes (SMD_SEL_CARD_ALL), which the GameCube game never enters: sel _prolog (sel 0x51C)
                 * goes there only with RACE_SETUP_FLAG_AX, which nothing sets for good. */
                req.data = &s_custom_machines[SEL_CUSTOM_PER_CARD];
                memcard_request(MEMMODE_LOAD, 4, &req);
                s_card_load_state &= ~SEL_CARD_LOAD_GAME;
                s_card_load_state |= SEL_CARD_LOAD_GARAGE;
                break;
            case 3: /* SEL_CARD_LOAD_GARAGE */
                s_card_load_state &= ~SEL_CARD_LOAD_GARAGE;
                s_card_load_state |= SEL_CARD_LOAD_DONE;
                break;
        }
    } else {
        s_card_load_state = 0;
        s_card_game_load_requested = 0;
        s_card_load_state |= SEL_CARD_LOAD_START;
        mem_set_fast(s_custom_machines, 0, SEL_CUSTOM_AX * sizeof(CustomMachine));
        s_card_load_result = 0;
        memcard_forget_game_card();
    }
}

/* SMD_SEL_MEMCARD_CHECK */
/* @orig sel 0x0000C8A8 */
void sel_memcard_check_init(void) {
    fade_start(1, 15, s_tasks2);
    sel_timer_set(480);
}

/* With a checked memory card in slot B the game data is loaded next, else the scene that follows the
 * memory card scenes (sel_card_next_scene). */
/* @orig sel 0x0000C8E4 */
void sel_memcard_check_update(void) {
    if (g_memcard_boot_check == 0) {
        sel_card_next_scene(s_card_mask);
    } else if (memcard_has_card(1) == 0) {
        sel_card_next_scene(s_card_mask);
    } else {
        g_game_next_submode = SMD_SEL_GAMEDATA_LOAD;
    }
}

/* Exit step of SMD_SEL_MEMCARD_CHECK; it does nothing. */
/* @orig sel 0x0000C954 */
void sel_memcard_check_exit(void) {}

/* SMD_SEL_GAMEDATA_LOAD: loads the game data (memory card slot of the last operation). */
/* @orig sel 0x0000C958 */
void sel_gamedata_load_init(void) {
    MemcardRequest req;

    mem_set_fast(&req, 0, sizeof(req));
    req.type = MEMCARD_FILE_GAME;
    req.flags = SEL_MEMCARD_LOAD_FLAGS;
    req.data = &g_save_data;
    memcard_request(MEMMODE_LOAD, 4, &req);
}

/* Once the memory card is idle: takes over the loaded progress (unless it failed), then the garage file. */
/* @orig sel 0x0000C9B0 */
void sel_gamedata_load_update(void) {
    if (memcard_get_busy() != 0) {
        return;
    }
    if (memcard_get_last_result() == 0) {
        progress_load_from_save();
    }
    g_game_next_submode = SMD_SEL_CUSTDATA_LOAD;
}

/* Exit step of SMD_SEL_GAMEDATA_LOAD; it does nothing. */
/* @orig sel 0x0000C9F4 */
void sel_gamedata_load_exit(void) {}

/* SMD_SEL_CUSTDATA_LOAD: loads the garage file of slot B into s_custom_machines[4..7]. */
/* @orig sel 0x0000C9F8 */
void sel_custdata_load_init(void) {
    MemcardRequest req;

    mem_set_fast(&req, 0, sizeof(req));
    req.type = MEMCARD_FILE_GARAGE;
    req.flags = SEL_MEMCARD_LOAD_FLAGS;
    /* port: as in sel_memcard_load_calc: the file goes straight into the CustomMachine records (the port's own
     * host-order garage file); an arcade card scene the GameCube game never reaches. */
    req.data = &s_custom_machines[SEL_CUSTOM_PER_CARD];
    memcard_request(MEMMODE_LOAD, 1, &req);
}

/* Step of SMD_SEL_CUSTDATA_LOAD: once the memory card is idle (the garage file load is over), goes on to the scene
 * sel_card_next_scene picks from s_card_mask. */
/* @orig sel 0x0000CA58 */
void sel_custdata_load_update(void) {
    if (memcard_get_busy() == 0) {
        sel_card_next_scene(s_card_mask);
    }
}

/* Exit step of SMD_SEL_CUSTDATA_LOAD; it does nothing. */
/* @orig sel 0x0000CA90 */
void sel_custdata_load_exit(void) {}

/* SMD_SEL_MAGCARD_SUCCEED: its display and the set-up timer (8 seconds). */
/* @orig sel 0x0000CA94 */
void sel_magcard_succeed_init(void) {
    event_set_list(s_tasks2);
    s_disp_task = event_add("SelMagCardSucceedDisp", sel_magcard_succeed_disp, NULL, SEL_DISP_LEVEL);
    sel_timer_set(480);
    fade_start(1, (u8)s_fade_frames, s_tasks2);
    s_disp_frames = 0;
    s_next_submode = -1;
}

/* A (of the controller in g_race_setup.main_port) stops the timer, its START or the end of the timer
 * goes on to SMD_SEL_MAGCARD_DATA; every player who may take part gets the event of the button. */
/* @orig sel 0x0000CB20 */
void sel_magcard_succeed_update(void) {
    s32 next;
    s16 i;

    if (sel_scene_busy()) {
        return;
    }
    if (s_next_submode != -1) {
        next = s_next_submode;
        s_next_submode = -1;
        g_game_next_submode = (s16)next;
        return;
    }
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        if (g_pad_status_raw[i].err == PAD_ERR_NO_CONTROLLER) {
            continue;
        }
        if (!(g_race_setup.cancel_mask & sel_ppc_srw(0x80000000u, i))) {
            continue;
        }
        if (g_pad_buttons[g_race_setup.main_port].pressed & PAD_BUTTON_A) {
            sel_set_player_event(i, RACE_SETUP_EVENT_CLASS, 1);
        }
    }
    if (g_pad_buttons[g_race_setup.main_port].pressed & PAD_BUTTON_A) {
        sel_timer_set(0);
    }
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        if (g_pad_status_raw[i].err == PAD_ERR_NO_CONTROLLER) {
            continue;
        }
        if (!(g_race_setup.cancel_mask & sel_ppc_srw(0x80000000u, i))) {
            continue;
        }
        if (g_pad_buttons[g_race_setup.main_port].pressed & PAD_BUTTON_START) {
            sel_set_player_event(i, RACE_SETUP_EVENT_CLASS, 1);
        }
    }
    if ((g_pad_buttons[g_race_setup.main_port].pressed & PAD_BUTTON_START) || sel_timer_is_off()) {
        s_next_submode = SMD_SEL_MAGCARD_DATA;
        sel_timer_set(0);
        sel_fade_out();
        if (s_next_submode == SMD_SEL_MODE) {
            g_sound_bgm_flags |= SOUND_BGM_FADE_OUT_0 | SOUND_SE_FADE_OUT;
        }
    }
}

/* Exit step of SMD_SEL_MAGCARD_SUCCEED: ends the scene's display task. */
/* @orig sel 0x0000CD90 */
void sel_magcard_succeed_exit(void) { sel_disp_kill(); }

/* SMD_SEL_SINGLECHECK: shows its display and goes on to the course menu. */
/* @orig sel 0x0000CDE8 */
void sel_singlecheck_init(void) { sel_disp_start("SelSinglecheckDisp", sel_singlecheck_disp); }

/* Step of SMD_SEL_SINGLECHECK: asks the mode driver for the course menu (SMD_SEL_COURSE) every frame, so the scene
 * goes on at once. */
/* @orig sel 0x0000CE5C */
void sel_singlecheck_update(void) { g_game_next_submode = SMD_SEL_COURSE; }

/* Exit step of SMD_SEL_SINGLECHECK: ends the scene's display task. */
/* @orig sel 0x0000CE6C */
void sel_singlecheck_exit(void) { sel_disp_kill(); }

/* The scene after the memory card scenes, from the highest of the bits (0x80000000 >> n) in `mask`. */
/* @orig sel 0x0000CEC4 */
void sel_card_next_scene(u32 mask) {
    s16 next;

    if (mask & 0x80000000u) {
        next = SMD_SEL_MAGCARD_BUY;
    } else if (mask & 0x40000000u) {
        next = SMD_SEL_MAGCARD_DATA;
    } else if (mask & 0x20000000u) {
        next = SMD_SEL_CHALLENGER_STANDBY;
    } else if ((mask & 0x10000000u) || (mask & 0x08000000u)) {
        next = SMD_SEL_MODE;
    } else {
        next = SMD_SEL_MAGCARD_BUY;
    }
    g_game_next_submode = next;
}

/* Sets bit 0x80000000 >> n of s_card_mask (sel_card_next_scene). */
/* @orig sel 0x0000CF30 */
void sel_card_mark(s32 n) { s_card_mask |= sel_ppc_srw(0x80000000u, n); }

/* Driver hook: starts the scene g_game_submode (its update and exit functions go to the driver). */
/* @orig sel 0x0000CF50 */
void sel_scene_start(void) {
    const SelScene* scene = &s_sel_scenes[g_game_submode - SMD_SEL_TOP];

    g_driver_scene_update = scene->update;
    g_driver_scene_exit = scene->exit;
    scene->init();
}

/* Starts the transition counter: from `pos` by `step` per frame until `end`; `flags` say what fades
 * (RACE_SETUP_TRANS_*). */
/* @orig sel 0x0000CFAC */
void sel_trans_start(s16 step, s16 pos, s16 end, u32 flags) {
    g_race_setup.trans.flags = 0;
    g_race_setup.trans.flags = RACE_SETUP_TRANS_ACTIVE;
    g_race_setup.trans.flags = RACE_SETUP_TRANS_ACTIVE | flags;
    g_race_setup.trans.step = step;
    g_race_setup.trans.pos = pos;
    g_race_setup.trans.end = end;
}

/* Steps the transition counter (every frame, sel_frame); it ends once pos reaches end. */
/* @orig sel 0x0000CFDC */
void sel_trans_update(void) {
    RaceSetupTrans* trans = &g_race_setup.trans;
    s16 step;

    if (!(trans->flags & RACE_SETUP_TRANS_ACTIVE)) {
        return;
    }
    step = trans->step;
    trans->pos += step;
    if ((step > 0 && trans->pos >= trans->end) || (step < 0 && trans->pos <= trans->end)) {
        trans->flags = 0;
    }
}

/* ---------------------------------------------------------------------------------------------- */
/* SMD_SEL_MODE: the display ("SelModeDisp")                                                      */
/* ---------------------------------------------------------------------------------------------- */

/* Draws the players menu of VS Battle (2 to 4 players, rows with more players than controllers are
 * dimmed): per row the text, its shadow and its frame, and the pulsing bar behind the chosen row
 * (RaceSetup.player_count players). */
/* @orig sel 0x0000D044 */
void sel_mode_players_disp(void) {
    FontSprite sprite;
    f32 alpha;
    f32 alpha_off;
    f32 alpha_shadow;
    f32 alpha_frame;
    f32 pulse;
    s16 i;
    s32 players;

    if (!sel_trans_alpha(RACE_SETUP_TRANS_PLAYERS, &alpha)) {
        return;
    }
    alpha_off = 0.2f * alpha;
    alpha_shadow = 0.4f * alpha;
    alpha_frame = 0.5f * alpha;
    for (i = 0; i < 3; i++) {
        /* the text */
        sprite = g_font_sprite_default;
        sprite.id = SEL_BMP_PLAYERS_TEXT;
        sprite.flags = SEL_SPRITE_FLAGS;
        sprite.x = 320.0f;
        sprite.y = (f32)(198 + i * 40);
        sprite.z = 3.0f;
        sprite.alpha = alpha;
        sprite_set_sub_image(&sprite, sprite.id, 0, (s16)(i * 24), (s16)bitmap_get_width(SEL_BMP_PLAYERS_TEXT), 24);
        players = i + 1;
        if (players > sel_count_controllers() - 1) {
            sprite.alpha = alpha_off;
        }
        sprite_put(&sprite);

        /* its shadow */
        sprite = g_font_sprite_default;
        sprite.id = SEL_BMP_PLAYERS_TEXT;
        sprite.flags = SEL_SPRITE_FLAGS;
        sprite.x = 323.0f;
        sprite.y = (f32)(201 + i * 40);
        sprite.z = 4.0f;
        sprite.alpha = alpha_shadow;
        sprite.color = (GXColor){0x00, 0x00, 0x00, 0x00};
        sprite_set_sub_image(&sprite, sprite.id, 0, (s16)(i * 24), (s16)bitmap_get_width(SEL_BMP_PLAYERS_TEXT), 24);
        if (players > sel_count_controllers() - 1) {
            sprite.alpha = alpha_off;
        }
        sprite_put(&sprite);

        /* the frame */
        sprite = g_font_sprite_default;
        sprite.id = SEL_BMP_PLAYERS_FRAME;
        sprite.flags = SEL_SPRITE_FLAGS;
        sprite.x = 320.0f;
        sprite.y = (f32)(198 + i * 40);
        sprite.z = 5.0f;
        sprite.color = (GXColor){0x00, 0xF0, 0xF0, 0xFF};
        sprite.alpha = alpha_frame;
        sprite_set_sub_image(&sprite, sprite.id, 0, (s16)(i * 40), (s16)bitmap_get_width(SEL_BMP_PLAYERS_FRAME), 40);
        sprite_put(&sprite);

        /* the bar behind the chosen row (row i: i + 2 players) */
        if (players == g_race_setup.player_count - 1) {
            sprite = g_font_sprite_default;
            sprite.id = SEL_BMP_CURSOR;
            sprite.flags = SEL_SPRITE_FLAGS;
            sprite.x = 320.0f;
            sprite.y = (f32)(198 + i * 40);
            sprite.z = 6.0f;
            sprite.alpha = alpha;
            sprite.color.r = 0x50;
            sprite.color.g = 0xA0;
            sprite.color.b = 0xA0;
            pulse = sel_cursor_pulse();
            sprite.scale_x *= 1.875f;
            sprite.scale_y *= 0.5555556f;
            sprite.alpha = alpha * pulse;
            sprite_put(&sprite);
        }
    }
}

/* Draws the class menu of race kinds 1 and 11 (Novice .. Master; the last row only once the master
 * class is unlocked) like sel_mode_players_disp, with the bar behind RaceSetup.race_class. */
/* @orig sel 0x0000D5D4 */
void sel_mode_class_disp(void) {
    FontSprite sprite;
    s32 master;
    f32 alpha;
    f32 alpha_shadow;
    f32 alpha_frame;
    f32 pulse;
    s16 i;

    master = progress_is_master_class_unlocked() != 0;
    if (!sel_trans_alpha(RACE_SETUP_TRANS_CLASS, &alpha)) {
        return;
    }
    alpha_shadow = 0.4f * alpha;
    alpha_frame = 0.5f * alpha;
    for (i = 0; i < 4; i++) {
        if (master == 0 && i == 3) {
            continue;
        }
        /* the text */
        sprite = g_font_sprite_default;
        sprite.id = SEL_BMP_CLASS_TEXT;
        sprite.flags = SEL_SPRITE_FLAGS;
        sprite.x = 320.0f;
        sprite.y = (f32)(198 + i * 40);
        sprite.z = 3.0f;
        sprite.alpha = alpha;
        sprite_set_sub_image(&sprite, sprite.id, 0, (s16)(i * 24), (s16)bitmap_get_width(SEL_BMP_CLASS_TEXT), 24);
        sprite_put(&sprite);

        /* its shadow */
        sprite = g_font_sprite_default;
        sprite.id = SEL_BMP_CLASS_TEXT;
        sprite.flags = SEL_SPRITE_FLAGS;
        sprite.x = 323.0f;
        sprite.y = (f32)(201 + i * 40);
        sprite.z = 4.0f;
        sprite.alpha = alpha_shadow;
        sprite.color = (GXColor){0x00, 0x00, 0x00, 0x00};
        sprite_set_sub_image(&sprite, sprite.id, 0, (s16)(i * 24), (s16)bitmap_get_width(SEL_BMP_CLASS_TEXT), 24);
        sprite_put(&sprite);

        /* the frame */
        sprite = g_font_sprite_default;
        sprite.id = SEL_BMP_CLASS_FRAME;
        sprite.flags = SEL_SPRITE_FLAGS;
        sprite.x = 320.0f;
        sprite.y = (f32)(198 + i * 40);
        sprite.z = 5.0f;
        sprite.alpha = alpha_frame;
        sprite.color = (GXColor){0x00, 0xF0, 0xF0, 0xFF};
        sprite_set_sub_image(&sprite, sprite.id, 0, (s16)(i * 40), (s16)bitmap_get_width(SEL_BMP_CLASS_FRAME), 40);
        sprite_put(&sprite);

        /* the bar behind the chosen class */
        if (i == g_race_setup.race_class) {
            sprite = g_font_sprite_default;
            sprite.id = SEL_BMP_CURSOR;
            sprite.flags = SEL_SPRITE_FLAGS;
            sprite.x = 320.0f;
            sprite.y = (f32)(198 + i * 40);
            sprite.z = 6.0f;
            sprite.color.r = 0x50;
            sprite.color.g = 0xA0;
            sprite.color.b = 0xA0;
            pulse = sel_cursor_pulse();
            sprite.scale_x *= 1.875f;
            sprite.scale_y *= 0.5555556f;
            sprite.alpha = alpha * pulse;
            sprite_put(&sprite);
        }
    }
}

/* Draws the two-row menu of Time Attack like sel_mode_players_disp, with the bar behind RaceSetup.settings_row. */
/* @orig sel 0x0000DAF8 */
void sel_mode_time_attack_disp(void) {
    FontSprite sprite;
    f32 alpha;
    f32 alpha_shadow;
    f32 alpha_frame;
    f32 pulse;
    s16 i;

    if (!sel_trans_alpha(RACE_SETUP_TRANS_TIME_ATTACK, &alpha)) {
        return;
    }
    alpha_shadow = 0.4f * alpha;
    alpha_frame = 0.5f * alpha;
    for (i = 0; i < 2; i++) {
        /* the text */
        sprite = g_font_sprite_default;
        sprite.id = SEL_BMP_TIME_ATTACK_TEXT;
        sprite.flags = SEL_SPRITE_FLAGS;
        sprite.x = 320.0f;
        sprite.y = (f32)(218 + i * 40);
        sprite.z = 3.0f;
        sprite.alpha = alpha;
        sprite_set_sub_image(&sprite, sprite.id, 0, (s16)(i * 24), (s16)bitmap_get_width(SEL_BMP_TIME_ATTACK_TEXT), 24);
        sprite_put(&sprite);

        /* its shadow */
        sprite = g_font_sprite_default;
        sprite.id = SEL_BMP_TIME_ATTACK_TEXT;
        sprite.flags = SEL_SPRITE_FLAGS;
        sprite.x = 323.0f;
        sprite.y = (f32)(221 + i * 40);
        sprite.z = 4.0f;
        sprite.alpha = alpha_shadow;
        sprite.color = (GXColor){0x00, 0x00, 0x00, 0x00};
        sprite_set_sub_image(&sprite, sprite.id, 0, (s16)(i * 24), (s16)bitmap_get_width(SEL_BMP_TIME_ATTACK_TEXT), 24);
        sprite_put(&sprite);

        /* the frame */
        sprite = g_font_sprite_default;
        sprite.id = SEL_BMP_TIME_ATTACK_FRAME;
        sprite.flags = SEL_SPRITE_FLAGS;
        sprite.x = 320.0f;
        sprite.y = (f32)(218 + i * 40);
        sprite.z = 5.0f;
        sprite.alpha = alpha_frame;
        sprite.color = (GXColor){0x00, 0xF0, 0xF0, 0xFF};
        sprite_set_sub_image(&sprite, sprite.id, 0, (s16)(i * 40), (s16)bitmap_get_width(SEL_BMP_TIME_ATTACK_FRAME),
                             40);
        sprite_put(&sprite);

        /* the bar behind the chosen row */
        if (i == g_race_setup.settings_row) {
            sprite = g_font_sprite_default;
            sprite.id = SEL_BMP_CURSOR;
            sprite.flags = SEL_SPRITE_FLAGS;
            sprite.x = 320.0f;
            sprite.y = (f32)(218 + i * 40);
            sprite.z = 6.0f;
            sprite.color.r = 0x50;
            sprite.color.g = 0xA0;
            sprite.color.b = 0xA0;
            pulse = sel_cursor_pulse();
            sprite.scale_x *= 1.875f;
            sprite.scale_y *= 0.5555556f;
            sprite.alpha = alpha * pulse;
            sprite_put(&sprite);
        }
    }
}

/* Debug text of race kind 0 with RACE_SETUP_FLAG_DEBUG_MENUS (debug print, font_printf): the classes (the
 * chosen one green), the number of players or of racers, by the step of the scene. */
/* @orig sel 0x0000E034 */
void sel_mode_debug_text(RaceSetup* setup) {
    /* rows of s_mode_menu_texts: Novice, Standard, Expert, Master, Gachinko, Standard, Expert, Master */
    const s16 class_texts[8] = {17, 18, 19, 20, 21, 18, 19, 20};
    char text[64];
    s16 step;
    s16 i;

    step = ((SelSceneWork*)setup->scene_work)[(s16)(g_game_submode - SEL_SCENE_FIRST)].step;
    if (!(g_race_setup.flags & RACE_SETUP_FLAG_DEBUG_MENUS)) {
        return;
    }
    if (g_race_setup.mode != RACE_SETUP_MODE_VS_BATTLE) {
        return;
    }
    switch (step) {
        case 0:
            sprite_put_rect_outline((GXColor){0x00, 0xFF, 0x00, 0x00}, 0.0f, 59.0f, 1.0f, 82.0f, 77.0f, 1.0f);
            for (i = 0; i < 4; i++) {
                font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
                if (i == setup->race_class) {
                    font_print_set_color((GXColor){0x00, 0xFF, 0x00, 0x00});
                }
                font_printf("%s\n", s_mode_menu_texts[class_texts[i]][g_language]);
                font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
            }
            break;
        case 1:
            sprite_put_rect_outline((GXColor){0x00, 0xFF, 0x00, 0x00}, 0.0f, 59.0f, 1.0f, 98.0f, 25.0f, 1.0f);
            sprintf(text, s_mode_menu_texts[SEL_TEXT_PLAYERS][g_language], setup->player_count);
            font_printf("%s\n", text);
            break;
        case 2:
            sprite_put_rect_outline((GXColor){0x00, 0xFF, 0x00, 0x00}, 0.0f, 59.0f, 1.0f, 115.0f, 25.0f, 1.0f);
            sprintf(text, s_mode_menu_texts[SEL_TEXT_CARS][g_language], setup->racer_count);
            font_printf("%s\n", text);
            break;
    }
}

/* The display task of the mode menu ("SelModeDisp"): the debug text, then in the arcade mode
 * sel_mode_ax_disp, else the sub-menu of the chosen race kind (all of them, fading, while none is chosen),
 * the window around it (sel_disp_window: centre 320 / frame_y, 310 x frame_h) and the mode menu itself
 * (sel_mode_menu_disp). */
/* @orig sel 0x0000E294 */
void sel_mode_disp(void* arg) {
    s16 frame_y;
    s16 frame_h;
    BOOL frame;
    s32 master;
    u32 trans;

    (void)arg;
    /* Place and scale the debug text. */
    font_print_set_pos(5.0f, 60.0f);
    font_print_set_scale(0.5f, 0.7f);
    sel_mode_debug_text(&g_race_setup);
    /* Arcade mode: show the arcade mode menu and stop. */
    if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
        sel_mode_ax_disp();
        return;
    }
    frame = FALSE;
    master = progress_is_master_class_unlocked() != 0;
    /* Draw the sub-menu of the chosen race kind, or all three while no kind is chosen. */
    if (g_race_setup.mode == RACE_SETUP_MODE_VS_BATTLE || g_race_setup.mode == RACE_SETUP_MODE_NONE) {
        sel_mode_players_disp();
    }
    if (g_race_setup.mode == RACE_SETUP_MODE_GRAND_PRIX || g_race_setup.mode == RACE_SETUP_MODE_ONE_COURSE ||
        g_race_setup.mode == RACE_SETUP_MODE_NONE) {
        sel_mode_class_disp();
    }
    if (g_race_setup.mode == RACE_SETUP_MODE_TIME_ATTACK || g_race_setup.mode == RACE_SETUP_MODE_NONE) {
        sel_mode_time_attack_disp();
    }
    /* Default window size; the switch below adjusts it. */
    frame_h = 158;
    frame_y = 240;
    /* Size the window for the chosen mode; while none is chosen, for the sub-menu whose transition runs. The class
     * menu's window is taller once the master class is unlocked. */
    switch (g_race_setup.mode) {
        case RACE_SETUP_MODE_GRAND_PRIX:
        case RACE_SETUP_MODE_ONE_COURSE:
            if (master == 1) {
                frame_h = 192;
                frame_y = 257;
            }
            frame = TRUE;
            break;
        case RACE_SETUP_MODE_TIME_ATTACK:
            frame_h = 120;
            frame = TRUE;
            break;
        case RACE_SETUP_MODE_VS_BATTLE:
            frame = TRUE;
            break;
        default:
            if (g_race_setup.mode == RACE_SETUP_MODE_NONE) {
                trans = g_race_setup.trans.flags;
                if ((trans & RACE_SETUP_TRANS_ACTIVE) && (trans & RACE_SETUP_TRANS_CLASS)) {
                    if (master == 1) {
                        frame_h = 192;
                        frame_y = 257;
                    }
                } else if ((trans & RACE_SETUP_TRANS_ACTIVE) && (trans & RACE_SETUP_TRANS_TIME_ATTACK)) {
                    frame_h = 120;
                }
                frame = TRUE;
            }
            break;
    }
    /* The window is drawn for VS Battle, Grand Prix, One Course, Time Attack and while no mode is chosen. */
    if (frame == TRUE) {
        sel_disp_window(320, frame_y, 310, frame_h, 10, 9.0f, 1.0f);
    }
    sel_mode_menu_disp();
}

/* ---------------------------------------------------------------------------------------------- */
/* Displays of the mode, course and machine scenes                                                */
/* ---------------------------------------------------------------------------------------------- */

/* The angle of the one-second pulse of the menus (as in sel_cursor_pulse). */
static inline s16 sel_pulse_angle(void) {
    return (s16)(s32)(16384.0f + 65536.0f * (f32)(g_frame_counter_c % 60) / 60.0f);
}

/* The mode menu (called by sel_mode_disp): the menu items (sel_mode_items_disp), the title plate, the help line
 * "Select Game Mode." and the button guide. With the cursor on the first item, fewer than two controllers
 * and a player who may go back holding A, the help line says "Two or more Controllers are needed." and no
 * button guide is shown. */
/* @orig sel 0x0000E45C */
void sel_mode_menu_disp(void) {
    SelSceneWork* work;
    s32 holding_a;
    s16 i;

    work = &((SelSceneWork*)g_race_setup.scene_work)[g_game_submode - SEL_SCENE_FIRST];
    sel_disp_frame();
    sel_mode_items_disp();
    sel_title_mode_disp();
    sel_disp_title(sel_text(SEL_STR_SELECT_MODE, (s16)g_language));
    sel_disp_bg(1);
    if (!(g_race_setup.flags & RACE_SETUP_FLAG_DEBUG_MENUS)) {
        holding_a = 0;
        for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
            if (g_pad_status_raw[i].err != PAD_ERR_NO_CONTROLLER && (g_race_setup.cancel_mask & (0x80000000u >> i)) &&
                (g_pad_buttons[i].held & PAD_BUTTON_A)) {
                holding_a = 1;
                break;
            }
        }
        if (work->steps[work->step].cursor == 0 && sel_count_controllers() < 2 && holding_a == 1) {
            sel_disp_help(0);
            font_print_reset();
            font_print_set_scale(0.6666667f, 0.6666667f);
            font_print_add_flags(FONT_PRINT_FLAG_KERN);
            font_print_set_align(1);
            font_print_set_pos(320.0f, 431.0f);
            font_printf(sel_text(SEL_STR_TWO_CONTROLLERS, (s16)g_language));
        } else {
            sel_disp_help(SEL_HELP_RETURN | SEL_HELP_ENTER);
        }
    } else {
        sel_disp_help(SEL_HELP_RETURN | SEL_HELP_ENTER);
    }
}

/* The arcade version of the mode menu (sel_mode_disp with RACE_SETUP_FLAG_AX): two panels, "Race
 * Mode" (item 9, left) and "Time Attack Mode" (item 10, right); the chosen one pulses in colour, the other
 * one is black. Between them a lever (sel_ax_lever_disp) that wobbles for 10 frames whenever the arcade
 * player pressed something (RaceSetup.player_frame changed), below them the description of the chosen
 * mode. */
/* @orig sel 0x0000E600 */
void sel_mode_ax_disp(void) {
    FontSprite sprite;
    SelSceneWork* work;
    s32 left;
    s32 wobble;
    s32 angle;

    left = 0;
    work = sel_scene_work(g_game_submode);
    if (work->steps[work->step].cursor == 9) {
        left = 1;
    } else if (work->steps[work->step].cursor == 10) {
        left = 0;
    }
    sel_disp_timer();
    sel_title_mode_disp();
    sel_disp_title(sel_text(SEL_STR_SELECT_MODE, (s16)g_language));
    sel_disp_frame();
    sel_disp_bg(1);
    sel_disp_help_icons(0x40800000, 1);

    /* the panel of Race Mode */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x42);
    sprite.x = 61.0f;
    sprite.y = 81.0f;
    sprite.z = 110.0f;
    sprite.alpha = 0.5f;
    if (left == 0) {
        sprite.color.b = 0;
        sprite.color.g = 0;
        sprite.color.r = 0;
    } else {
        sprite.color.r = (u8)(s32)(40.0f + 40.0f * mathutil_sin(sel_pulse_angle()));
        sprite.color.g = (u8)(s32)(80.0f + 80.0f * mathutil_sin(sel_pulse_angle()));
        sprite.color.b = (u8)(s32)(80.0f + 80.0f * mathutil_sin(sel_pulse_angle()));
    }
    sprite_put_frame(&sprite, 210.0f, 230.0f, 1.0f, 1.0f);
    sprite_put(&sprite);

    /* the panel of Time Attack Mode */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x42);
    sprite.x = 367.0f;
    sprite.y = 81.0f;
    sprite.z = 110.0f;
    sprite.alpha = 0.5f;
    if (left != 0) {
        sprite.color.b = 0;
        sprite.color.g = 0;
        sprite.color.r = 0;
    } else {
        sprite.color.r = (u8)(s32)(40.0f + 40.0f * mathutil_sin(sel_pulse_angle()));
        sprite.color.g = (u8)(s32)(80.0f + 80.0f * mathutil_sin(sel_pulse_angle()));
        sprite.color.b = (u8)(s32)(80.0f + 80.0f * mathutil_sin(sel_pulse_angle()));
    }
    sprite_put_frame(&sprite, 210.0f, 230.0f, 1.0f, 1.0f);
    sprite_put(&sprite);

    /* the frames of the two panels */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x26);
    sprite.x = 55.0f;
    sprite.y = 76.0f;
    sprite.z = 100.0f;
    sprite.flags = 5;
    sprite_put_frame_tiled(&sprite, 30, 30, 220, 240);
    sprite.x = 365.0f;
    sprite.flags = 5;
    sprite_put_frame_tiled(&sprite, 30, 30, 220, 240);

    /* the names of the modes and their pictures */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x1E);
    sprite.x = 75.0f;
    sprite.y = 117.0f;
    sprite.z = 100.0f;
    sprite.flags = 5;
    sprite_put(&sprite);
    font_print_set_align(1);
    font_print_set_z(1.0f);
    font_print_set_scale(0.45833334f, 0.45833334f);
    font_print_set_pos(165.0f, 155.0f);
    font_printf(sel_text(SEL_STR_RACE_MODE, (s16)g_language));
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x0C);
    sprite.x = 87.0f;
    sprite.y = 184.0f;
    sprite.z = 90.0f;
    sprite.flags = 5;
    sprite_put(&sprite);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x1F);
    sprite.x = 381.0f;
    sprite.y = 100.0f;
    sprite.z = 90.0f;
    sprite.flags = 5;
    sprite_put(&sprite);
    font_print_set_align(1);
    font_print_set_z(1.0f);
    font_print_set_scale(0.45833334f, 0.45833334f);
    font_print_set_pos(475.0f, 174.0f);
    font_printf(sel_text(SEL_STR_TIME_ATTACK_MODE, (s16)g_language));
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x0D);
    sprite.x = 423.0f;
    sprite.y = 194.0f;
    sprite.z = 90.0f;
    sprite.flags = 5;
    sprite_put(&sprite);

    /* the lever */
    if (s_ax_lever_stamp != g_race_setup.player_frame[(s16)g_race_setup.main_port]) {
        s_ax_lever_stamp = g_race_setup.player_frame[(s16)g_race_setup.main_port];
        s_ax_lever_wobble = 10;
    }
    wobble = s_ax_lever_wobble - 1;
    if (wobble < 0) {
        wobble = 0;
    } else if (wobble > 10) {
        wobble = 10;
    }
    s_ax_lever_wobble = wobble;
    if (left != 0) {
        angle = (s32)(8192.0f * mathutil_sin((s16)(s32)(65536.0f * (f32)(wobble % 20) / 20.0f)));
    } else {
        angle = (s32)(-8192.0f * mathutil_sin((s16)(s32)(65536.0f * (f32)(wobble % 20) / 20.0f)));
    }
    sel_ax_lever_disp(0, (s16)angle);

    /* the description of the chosen mode */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_COM, 0x0C);
    sprite.x = 320.0f;
    sprite.y = 362.0f;
    sprite.z = 90.0f;
    sprite.flags = 10;
    sprite_put_frame(&sprite, 524.0f, 72.0f, 11.0f, 11.0f);
    font_print_reset();
    font_print_set_align(1);
    font_print_set_z(1.0f);
    font_print_set_shadow();
    font_print_set_gap(0.0f, 0.9f);
    font_print_set_scale(0.5416667f, 0.5416667f);
    if (left != 0) {
        if (g_language == LANGUAGE_ENGLISH) {
            font_print_set_gap(-4.0f, 0.9f);
            font_print_set_pos(320.0f, 334.0f);
        } else {
            font_print_set_gap(0.0f, 0.9f);
            font_print_set_pos(320.0f, 341.0f);
        }
        font_print(sel_text(SEL_STR_RACE_MODE_HELP, (s16)g_language));
    } else {
        if (g_language == LANGUAGE_ENGLISH) {
            font_print_set_gap(-6.0f, 0.9f);
        } else {
            font_print_set_gap(0.0f, 0.9f);
        }
        font_print_set_scale(0.625f, 0.625f);
        font_print_set_pos(320.0f, 346.0f);
        font_print(sel_text(SEL_STR_TIME_ATTACK_MODE_HELP, (s16)g_language));
    }
}

/* The lever of the arcade mode menu: the knob (rotated by `angle`) at (320 + x, 211) and two columns of
 * lamps beside it (x + 284 and x + 324), one stripe of the lamp image per row; the stripes light up in
 * turn, the left column during the first second of every two, the right one during the other. */
/* @orig sel 0x0000F050 */
void sel_ax_lever_disp(s32 x, s16 angle) {
    FontSprite sprite;
    s32 rows;
    s32 i;
    s32 phase;
    s32 stripe_h;
    s16 width;
    u32 frame;

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x17);
    sprite.y = 211.0f;
    sprite.x = 320.0f + (f32)x;
    sprite.rot_z = angle;
    sprite.flags = 10;
    sprite_put(&sprite);
    rows = bitmap_get_height(BITMAP_ID(BITMAP_CTGR_SELAF, 0x2C)) / 8;
    phase = 0;
    for (i = 0; i < rows; i++) {
        /* the left column */
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x2C);
        stripe_h = (s32)((f32)bitmap_get_height(BITMAP_ID(BITMAP_CTGR_SELAF, 0x2C)) / (f32)rows);
        width = (s16)bitmap_get_width(BITMAP_ID(BITMAP_CTGR_SELAF, 0x2C));
        sprite_set_sub_image(
            &sprite, sprite.id, 0,
            (s16)(s32)((f32)i * (f32)bitmap_get_height(BITMAP_ID(BITMAP_CTGR_SELAF, 0x2C)) / (f32)rows), width,
            (s16)stripe_h);
        sprite.x = (f32)(x + 284);
        sprite.y = 161.0f + (f32)i * (f32)bitmap_get_height(BITMAP_ID(BITMAP_CTGR_SELAF, 0x2C)) / (f32)rows;
        frame = (u32)g_frame_counter;
        if (frame % 120 < 60) {
            sprite.color.g = (u8)(s32)(192.0f * (1.0f + mathutil_sin((s16)(s32)(
                                                             65536.0f * (f32)((frame + (u32)phase) % 60) / 60.0f))) *
                                       0.5f);
        } else {
            sprite.color.g = 0;
        }
        sprite_put(&sprite);

        /* the right column */
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x2C);
        stripe_h = (s32)((f32)bitmap_get_height(BITMAP_ID(BITMAP_CTGR_SELAF, 0x2C)) / (f32)rows);
        width = (s16)bitmap_get_width(BITMAP_ID(BITMAP_CTGR_SELAF, 0x2C));
        sprite_set_sub_image(
            &sprite, sprite.id, 0,
            (s16)(s32)((f32)i * (f32)bitmap_get_height(BITMAP_ID(BITMAP_CTGR_SELAF, 0x2C)) / (f32)rows), width,
            (s16)stripe_h);
        sprite.x = (f32)(x + 324);
        sprite.y = 161.0f + (f32)i * (f32)bitmap_get_height(BITMAP_ID(BITMAP_CTGR_SELAF, 0x2C)) / (f32)rows;
        frame = (u32)g_frame_counter;
        if (frame % 120 >= 60) {
            sprite.color.g = (u8)(s32)(192.0f * (1.0f + mathutil_sin((s16)(s32)(
                                                             65536.0f * (f32)((frame + (u32)phase) % 60) / 60.0f))) *
                                       0.5f);
        } else {
            sprite.color.g = 0;
        }
        sprite.flags = SPRITE_FLAG_FLIP_U; /* the right column is the mirrored left one */
        sprite_put(&sprite);
        phase -= 5;
    }
}

/* The display task of the course menu ("SelCourseDisp"). In the arcade mode (RACE_SETUP_FLAG_AX)
 * the course list (sel_course_ax_disp) and, during the first 90 frames after a course was chosen
 * (s_course_wait), its banner with the venue, the course name and "has been decided"; otherwise the cup
 * list (step 0, sel_cup_list_disp) or the course list (step 1, sel_course_list_disp), the title plates, help lines and
 * button guides. */
/* @orig sel 0x0000F57C */
void sel_course_disp(void* arg) {
    FontSprite sprite;
    s16 step;
    s32 may_cancel;
    s32 bgm_alt;
    u32 guide;

    (void)arg;
    step = sel_scene_get_step(&g_race_setup, g_game_submode);
    may_cancel = 0;
    sel_disp_frame();
    sel_disp_bg(1);
    if (step == 1 || (g_race_setup.flags & RACE_SETUP_FLAG_AX)) {
        if (!(g_race_setup.flags & RACE_SETUP_FLAG_NO_MODELS)) {
            may_cancel = 1;
        }
    }
    if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
        if (s_course_wait != 0 && (f64)s_course_wait < 90.0) {
            sprite = g_font_sprite_default;
            sprite.id = s_venue_banner_ids[g_bg_venue_group[g_course_venue[s_course_banner]]];
            if ((f64)s_course_wait > 67.5) {
                /* port: as in the original, 22.5 - wait is negative here: the banner stays invisible during
                 * these first 22.5 frames instead of fading in */
                sprite.alpha = (f32)(22.5 - (f64)s_course_wait) / 22.5f;
            }
            sprite.z = 0.01f;
            sprite_put(&sprite);
            font_print_reset();
            font_print_set_font(8);
            font_print_set_vertex_func((void*)sprite_vtx_outline);
            font_print_set_vertex_param(0.0f);
            font_print_add_flags(FONT_PRINT_FLAG_KERN);
            font_print_set_align(1);
            font_print_set_scale(0.9166667f, 0.9166667f);
            font_print_set_gap(2.0f, 0.0f);
            font_print_set_pos(320.0f, 240.0f);
            font_print_set_z(0.0001f);
            font_print(g_bg_venue_names[g_course_venue[g_race_setup.course]]);
            font_print_reset();
            font_print_set_vertex_func((void*)sprite_vtx_outline);
            font_print_set_vertex_param(0.0f);
            font_print_add_flags(FONT_PRINT_FLAG_KERN);
            font_print_set_align(1);
            font_print_set_gap(2.0f, 0.0f);
            font_print_set_scale(0.6666667f, 0.6666667f);
            font_print_set_pos(320.0f, 278.0f);
            font_print_set_z(0.0001f);
            font_print(g_course_names[g_race_setup.course][g_language]);
            font_print_reset();
            font_print_set_font(0x2A);
            font_print_set_vertex_func((void*)sprite_vtx_outline);
            font_print_set_align(1);
            font_print_set_pos(320.0f, 316.0f);
            font_print_set_z(0.0001f);
            font_print(s_text_course_decided);
        } else {
            s_course_banner = (u8)g_race_setup.course;
        }
        if (g_race_setup.flags & RACE_SETUP_FLAG_DEBUG_MENUS) {
            sel_disp_timer();
            if (g_race_setup.mode == RACE_SETUP_MODE_AX_TIME_ATTACK) {
                sel_disp_help_icons(0x48800000, 0);
            } else {
                sel_disp_help_icons(0x40800000, 0);
            }
            switch (step) {
                case 0:
                    sel_title_cup_disp();
                    sel_disp_title(sel_text(SEL_STR_SELECT_CUP, (s16)g_language));
                    break;
                case 1:
                    sel_course_ax_disp(&g_race_setup, may_cancel);
                    sel_title_course_disp();
                    if (sel_scene_base()->waiting_opponent != 0) {
                        sel_wait_opponent_disp();
                        sel_disp_title(g_custom_memcard_wait_msg[g_language]);
                    } else if (g_race_setup.mode == RACE_SETUP_MODE_AX_TIME_ATTACK) {
                        sel_disp_title(sel_text(SEL_STR_SELECT_COURSE_GHOST, (s16)g_language));
                    } else {
                        sel_disp_title(sel_text(SEL_STR_SELECT_COURSE, (s16)g_language));
                    }
                    sel_disp_memcard_slots();
                    break;
            }
        } else {
            sel_disp_timer();
            if (g_race_setup.mode == RACE_SETUP_MODE_AX_TIME_ATTACK) {
                sel_disp_help_icons(0x48800000, 0);
            } else {
                sel_disp_help_icons(0x40800000, 0);
            }
            sel_course_ax_disp(&g_race_setup, may_cancel);
            sel_title_course_disp();
            if (sel_scene_base()->waiting_opponent != 0) {
                sel_wait_opponent_disp();
                sel_disp_title(g_custom_memcard_wait_msg[g_language]);
            } else if (g_race_setup.mode == RACE_SETUP_MODE_AX_TIME_ATTACK) {
                sel_disp_title(sel_text(SEL_STR_SELECT_COURSE_GHOST, (s16)g_language));
            } else {
                sel_disp_title(sel_text(SEL_STR_SELECT_COURSE, (s16)g_language));
            }
            sel_disp_memcard_slots();
        }
    } else {
        switch (step) {
            case 0:
                if (g_race_setup.flags & RACE_SETUP_FLAG_START_COURSE) {
                    sel_disp_help(SEL_HELP_ENTER);
                } else {
                    sel_disp_help(SEL_HELP_RETURN | SEL_HELP_ENTER);
                }
                sel_cup_list_disp(&g_race_setup);
                sel_title_cup_disp();
                sel_disp_title(sel_text(SEL_STR_SELECT_CUP, (s16)g_language));
                break;
            case 1:
                /* the original computes whether the alternative music of the venue is unlocked and does
                 * not use the result */
                bgm_alt = 0;
                if ((g_course_venue[g_race_setup.course] == 1 || g_course_venue[g_race_setup.course] == 0x11) &&
                    progress_is_bgm_unlocked(0)) {
                    bgm_alt = 1;
                }
                if (bgm_alt == 0 && g_course_venue[g_race_setup.course] == 4) {
                    progress_is_bgm_unlocked(1);
                }
                if (g_race_setup.mode == RACE_SETUP_MODE_TIME_ATTACK) {
                    if ((memcard_has_card(0) != 0 || memcard_has_card(1) != 0) && ghost_list_is_loaded() != 0 && ghost_list_count() != 0) {
                        guide = SEL_HELP_RETURN | SEL_HELP_ENTER | SEL_HELP_LOAD_GHOST | SEL_HELP_SELECT_GHOST;
                    } else if (memcard_has_card(0) != 0 || memcard_has_card(1) != 0) {
                        guide = SEL_HELP_RETURN | SEL_HELP_ENTER | SEL_HELP_LOAD_GHOST;
                    } else {
                        guide = SEL_HELP_RETURN | SEL_HELP_ENTER;
                    }
                    sel_disp_help(guide);
                } else {
                    sel_disp_help(SEL_HELP_RETURN | SEL_HELP_ENTER);
                }
                sel_course_list_disp(&g_race_setup, may_cancel);
                sel_title_course_disp();
                sel_disp_title(sel_text(SEL_STR_SELECT_COURSE, (s16)g_language));
                break;
        }
    }
    if ((g_race_setup.mode == RACE_SETUP_MODE_TIME_ATTACK || g_race_setup.mode == RACE_SETUP_MODE_AX_TIME_ATTACK) &&
        step == 1) {
        ghost_list_draw();
    }
}

/* Prints one cell of the machine map for sel_map_debug_text: "???" (locked), "MemCard<n>" (a custom
 * machine) or the machine name. */
static inline void sel_map_debug_cell(const SelCarMapCell* cell) {
    char name[32];

    if (cell->flags & SEL_MAP_CELL_HIDDEN) {
        return;
    }
    if (cell->flags & SEL_MAP_CELL_LOCKED) {
        font_printf(s_fmt_text_line, s_text_locked);
    } else if (cell->flags & SEL_MAP_CELL_CUSTOM) {
        font_printf(s_fmt_memcard, cell->machine - SEL_MACHINE_CUSTOM_FIRST);
    } else {
        font_printf(s_fmt_text_line, car_get_display_name(cell->machine, (s16)g_language, name));
    }
}

/* Debug text of the machine map (RACE_SETUP_FLAG_NO_MODELS): the name of the machine of every cell on a
 * grid from (x, y) with the steps (dx, dy), then the cells of the players in the player colours. */
/* @orig sel 0x0000FBEC */
void sel_map_debug_text(RaceSetup* setup, f32 x, f32 y, f32 dx, f32 dy) {
    f32 row_y;
    s16 row;
    s16 col;
    s16 machine;
    s16 i;

    font_print_set_z(2.0f);
    for (row = 0; row < g_sel_car_map_rows; row++) {
        row_y = (f32)row * dy;
        for (col = 0; col < g_sel_car_map_cols; col++) {
            font_print_set_pos(x + (f32)col * dx, y + row_y);
            sel_map_debug_cell(&g_sel_car_map.cells[row][col]);
        }
    }
    font_print_set_z(1.0f);
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        machine = setup->players[i].machine;
        if (machine == -1) {
            continue;
        }
        font_print_set_color(s_player_colors[i]);
        sel_map_find(&col, &row, machine, 0);
        font_print_set_pos(x + (f32)col * dx, y + (f32)row * dy);
        sel_map_debug_cell(&g_sel_car_map.cells[row][col]);
    }
    font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0xFF});
}

/* The display task of the machine map ("SelCarMapDisp"): the arcade map (two rows) or the full map. */
/* @orig sel 0x0000FF08 */
void sel_car_map_disp(void* arg) {
    (void)arg;
    if ((g_race_setup.flags & RACE_SETUP_FLAG_AX) && g_sel_map_full == 0) {
        sel_car_map_ax_disp();
    } else {
        sel_car_map_full_disp();
    }
}

/* The machine map of the arcade mode: the models (sel_car_map_models_disp), the machine of the arcade
 * player with its name, data and parameters, the icons and the cursors. */
/* @orig sel 0x0000FF54 */
void sel_car_map_ax_disp(void) {
    u8 port;
    s16 machine;
    s32 shift;

    port = g_race_setup.main_port;
    machine = g_race_setup.players[(s16)port].machine;
    sel_disp_timer();
    font_print_reset();
    if (!(g_race_setup.flags & RACE_SETUP_FLAG_NO_MODELS)) {
        s_map_scale[1] = 1.0f;
        s_map_scale[0] = 1.0f;
        sel_car_map_models_disp();
        sel_machine_view_ax_disp();
        sel_machine_pilot_ax_disp();
        sel_machine_logo_ax_disp(machine);
    }
    sel_car_map_cursors_disp();
    sel_disp_bg(1);
    sel_disp_frame();
    sel_disp_data_backdrop();
    sel_disp_memcard_slots();
    sel_disp_memcard_slot_lights();
    sel_car_map_ax_icons_disp();
    sel_title_machine_disp();
    sel_side_arrows_disp(&g_race_setup, 0xAC);
    if (sel_scene_base()->waiting_opponent != 0) {
        sel_wait_opponent_disp();
        sel_disp_title(g_custom_memcard_wait_msg[g_language]);
    } else {
        sel_disp_title(sel_text(SEL_STR_SELECT_MACHINE, (s16)g_language));
    }
    sel_disp_help_icons(0x40800000, 0);
    sel_disp_machine_panel(0, 1, 0, 0.0f);
    if (g_language == LANGUAGE_JAPANESE) {
        shift = 0;
    } else if (machine <= 0x28) {
        shift = 7;
    } else {
        shift = 4;
    }
    sel_disp_machine_icon(0xD5, (s16)(0x16E - shift), 6, machine, 0, port, 0, 1.0f, 1.0f);
    sel_disp_machine_name(0xD5, 0x163, 1, machine, (s16)g_language, port, 0, 0.5f, 0.5f);
    sel_disp_machine_shape_of(0x1F9, 0x181, machine, port, 0);
    sel_disp_machine_weight(port, 0, 1);
    sel_disp_machine_grades(machine, port, 0, 373.0f, 354.0f, 68.0f, 1.0f, 1.0f);
}

/* The full machine map (from 87 % of a fade-out on, nothing is drawn): with RACE_SETUP_FLAG_NO_MODELS the
 * debug text of the map, scaled to fit; with RACE_SETUP_FLAG_ONE_PLAYER (one player) the chosen machine with
 * its name, data, parameters and the rings of its views, else the panels of the players' machines; then
 * the icons, cursors and models of the map. */
/* @orig sel 0x00010168 */
void sel_car_map_full_disp(void) {
    char name[32];
    f32 cell_w;
    f32 cell_h;
    f32 name_w;
    f32 max_w;
    f32 scale_x;
    f32 scale_y;
    s16 col;
    s16 row;
    s16 i;
    s16 machine;
    s32 locked;
    s32 shift;
    s32 x;
    u8 port;
    u8 slot;
    u8 j;
    u32 guide;

    port = g_race_setup.main_port;
    /* Skip drawing once the fade-out is nearly done (not a fade-in). */
    if (fade_is_fade_in() == 0 && fade_get_progress() >= 0.8666667f) {
        return;
    }
    /* Draw the set-up countdown (shown in the arcade mode only) and reset the font printer. */
    sel_disp_timer();
    font_print_reset();
    /* With RACE_SETUP_FLAG_NO_MODELS: the debug text of the map, scaled so the longest machine name fits. */
    if (g_race_setup.flags & RACE_SETUP_FLAG_NO_MODELS) {
        max_w = -1.0f;
        font_print_set_pos(140.0f, 50.0f);
        font_print_get_cell_size(&cell_w, &cell_h);
        cell_h = cell_h * 0.1f;
        cell_w = 1.0f;
        for (i = 0; i < SEL_MACHINE_NUM; i++) {
            name_w = font_get_line_width(car_get_display_name(i, (s16)g_language, name));
            if (!(max_w >= name_w)) {
                max_w = name_w;
            }
        }
        /* Scale x so the widest name fits across the map. */
        scale_x = 1.0f;
        if (!((620.0f - ((f32)g_sel_car_map_cols - 1.0f) * cell_w) / (max_w * (f32)g_sel_car_map_cols) >= 1.0f)) {
            scale_x = (620.0f - ((f32)g_sel_car_map_cols - 1.0f) * cell_w) / (max_w * (f32)g_sel_car_map_cols);
        }
        /* Scale y so the rows fit the map height. */
        scale_y = 1.0f;
        if (!((160.0f - ((f32)g_sel_car_map_rows - 1.0f) * cell_h) / (24.0f * (f32)g_sel_car_map_rows) >= 1.0f)) {
            scale_y = (160.0f - ((f32)g_sel_car_map_rows - 1.0f) * cell_h) / (24.0f * (f32)g_sel_car_map_rows);
        }
        font_print_set_scale(scale_x, scale_y);
        sel_map_debug_text(&g_race_setup, 10.0f, 100.0f, cell_w + max_w * scale_x, cell_h + 24.0f * scale_y);
    }
    sel_disp_frame();
    sel_disp_bottom_marks();
    /* One player (RACE_SETUP_FLAG_ONE_PLAYER): the panel of the main player's machine and the rings of its views. */
    if (g_race_setup.flags & RACE_SETUP_FLAG_ONE_PLAYER) {
        machine = g_race_setup.players[(s16)port].machine;
        sel_map_find(&col, &row, machine, 0);
        locked = g_sel_car_map.cells[row][col].flags >> 31;
        sel_disp_machine_panel(1, 0, 1, 1.0f);
        sel_machine_view_rings_disp();
        /* Not for a custom machine while SMD_SEL_CUST_LOAD reloads the custom machines: the icon, name, weight,
         * grades, pilot names and pilot. */
        if (machine < SEL_MACHINE_CUSTOM_FIRST || machine > SEL_MACHINE_CUSTOM_LAST ||
            g_game_submode != SMD_SEL_CUST_LOAD) {
            if (!(g_race_setup.flags & RACE_SETUP_FLAG_NO_MODELS)) {
                if (g_language == LANGUAGE_JAPANESE) {
                    shift = 0;
                } else if (machine <= 0x28) {
                    shift = 7;
                } else {
                    shift = 4;
                }
                sel_disp_machine_icon(0x107, (s16)(0x16E - shift), 6, machine, 0, port, locked, 1.0f, 1.0f);
            }
            sel_disp_machine_name(0x107, 0x163, 1, machine, (s16)g_language, port, locked, 0.5f, 0.5f);
            sel_disp_machine_weight(port, locked, 0);
            sel_disp_machine_grades(machine, port, locked, 384.0f, 354.0f, 72.0f, 1.0f, 1.0f);
            x = prog_is_wide_screen() ? 0x48 : 0x58;
            sel_disp_pilot_name((s16)(s32)(640.0f - (f32)x - 2.0f), 0x19B, 1, machine, locked, 0.5f, 0.5833333f);
            x = prog_is_wide_screen() ? 0x48 : 0x58;
            sel_disp_pilot_name_jp((s16)(s32)(640.0f - (f32)x - 2.0f), 0x1AE, 1, machine, (s16)g_language, locked, 0x94,
                        0.6f, 0.6f);
            if (!(g_race_setup.flags & RACE_SETUP_FLAG_NO_MODELS)) {
                sel_machine_pilot_disp();
            }
        }
    } else {
        /* Several players: the four machine panels, then each player's shutters and machine info. */
        sel_machine_panels_disp();
        /* Players without a machine, and custom machines while SMD_SEL_CUST_LOAD runs, get no shutters or info. */
        for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
            machine = g_race_setup.players[i].machine;
            slot = sel_get_player_slot((u8)i);
            if (machine >= SEL_MACHINE_CUSTOM_FIRST && machine <= SEL_MACHINE_CUSTOM_LAST &&
                g_game_submode == SMD_SEL_CUST_LOAD) {
                continue;
            }
            sel_map_find(&col, &row, machine, 0);
            locked = g_sel_car_map.cells[row][col].flags >> 31;
            if (machine == -1) {
                continue;
            }
            sel_machine_panel_shutters_disp(i, slot);
            sel_machine_panel_info_disp(i, slot, locked);
        }
        /* The panels from player_count on keep their shutters closed. */
        for (j = (u8)g_race_setup.player_count; j < PAD_MAX_CONTROLLERS; j++) {
            sel_machine_panel_shutters_disp(-1, j);
        }
        if (!(g_race_setup.flags & RACE_SETUP_FLAG_NO_MODELS)) {
            sel_machine_panel_pilots_disp();
        }
    }
    sel_title_machine_disp();
    sel_disp_title(sel_text(SEL_STR_SELECT_MACHINE, (s16)g_language));
    /* One player: the help line, with the garage load key while a memory card is in slot A or B. */
    if (g_race_setup.flags & RACE_SETUP_FLAG_ONE_PLAYER) {
        guide = SEL_HELP_RETURN | SEL_HELP_ENTER;
        if (memcard_has_card(0) != 0 || memcard_has_card(1) != 0) {
            guide |= SEL_HELP_LOAD_GARAGE;
        }
        sel_disp_help(guide);
    }
    /* Draw the chosen machine view in the one-player map. */
    if ((g_race_setup.flags & RACE_SETUP_FLAG_ONE_PLAYER) && !(g_race_setup.flags & RACE_SETUP_FLAG_NO_MODELS)) {
        sel_machine_view_disp();
    }
    if (!(g_race_setup.flags & RACE_SETUP_FLAG_NO_MODELS)) {
        s_map_scale[1] = 1.0f;
        s_map_scale[0] = 1.0f;
        sel_car_map_icons_disp();
        sel_car_map_cursors_disp();
        sel_car_map_models_disp();
    }
    /* The short background while the custom machines of a memory card are loaded. */
    if (s_custom_card_a != 0 || s_custom_card_b != 0) {
        sel_disp_bg_short(1);
    } else {
        sel_disp_bg(1);
    }
}

/* The four machine panels of the machine map with several players: the dark bar along the bottom, the
 * frame, the player number plates (sel_machine_panel_numbers_disp), on a wide screen the side borders,
 * and the four panels. */
/* @orig sel 0x000107D4 */
void sel_machine_panels_disp(void) {
    FontSprite sprite;
    s32 x;
    s16 i;

    /* Draw the dark bar along the bottom of the machine map. */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_COM, 0x12);
    sprite.x = 17.0f;
    sprite.y = 338.0f;
    sprite.z = 150.0f;
    sprite.scale_x = sprite.scale_x * 75.0f;
    sprite.scale_y = sprite.scale_y * 15.0f;
    sprite.alpha = 0.7f;
    sprite.color = (GXColor){0x00, 0x00, 0x00, 0xFF};
    sprite_put(&sprite);

    /* Draw the frame, then the player number plates. */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SEL4P, 0x05);
    sprite.x = 0.0f;
    sprite.y = 317.0f;
    sprite.z = 4.0f;
    sprite_put(&sprite);
    sel_machine_panel_numbers_disp();
    /* On a wide screen, the side borders left and right of the 640-wide picture. */
    if (prog_is_wide_screen()) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SEL4P, 0x11);
        sprite.x = -106.0f;
        sprite.y = 318.0f;
        sprite_put_tiled(&sprite, 106.0f, 5.0f);
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SEL4P, 0x11);
        sprite.x = -106.0f;
        sprite.y = 333.0f;
        sprite_put_tiled(&sprite, 106.0f, 5.0f);
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SEL4P, 0x11);
        sprite.x = 640.0f;
        sprite.y = 318.0f;
        sprite_put_tiled(&sprite, 106.0f, 5.0f);
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SEL4P, 0x11);
        sprite.x = 640.0f;
        sprite.y = 333.0f;
        sprite_put_tiled(&sprite, 106.0f, 5.0f);
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SEL4P, 0x12);
        sprite.x = -87.0f;
        sprite.y = 318.0f;
        sprite.z = 0.09f;
        sprite_put(&sprite);
        sprite.x = -11.0f;
        sprite_put(&sprite);
        sprite.x = 645.0f;
        sprite_put(&sprite);
        sprite.x = 721.0f;
        sprite_put(&sprite);
    }
    /* The four panels, 150 pixels apart, each under a dark see-through layer. */
    x = 11;
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SEL4P, 0x04);
        sprite.y = 330.0f;
        sprite.x = (f32)x;
        sprite.z = 0.99f;
        sprite_put(&sprite);
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SEL4P, 0x0F);
        sprite.y = 330.0f;
        sprite.x = (f32)x;
        sprite.z = 3.0f;
        sprite.alpha = 0.7f;
        sprite.color = (GXColor){0x00, 0x00, 0x00, 0xFF};
        sprite_put(&sprite);
        x += 150;
    }
}

/* The title plate of the mode menu. */
/* @orig sel 0x00010C24 */
void sel_title_mode_disp(void) {
    FontSprite sprite;

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SEL, 0x15);
    sprite.x = 167.0f;
    sprite.y = 38.0f;
    sprite.z = 90.0f;
    sprite.flags = 10;
    sprite_put(&sprite);
}

/* The title plate of the cup menu. */
/* @orig sel 0x00010CA8 */
void sel_title_cup_disp(void) {
    FontSprite sprite;

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SEL, 0x13);
    sprite.x = 167.0f;
    sprite.y = 38.0f;
    sprite.z = 90.0f;
    sprite.flags = 10;
    sprite_put(&sprite);
}

/* The title plate of the course menu. */
/* @orig sel 0x00010D2C */
void sel_title_course_disp(void) {
    FontSprite sprite;

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SEL, 0x11);
    sprite.x = 167.0f;
    sprite.y = 38.0f;
    sprite.z = 90.0f;
    sprite.flags = 10;
    sprite_put(&sprite);
}

/* The title plate of the machine map. */
/* @orig sel 0x00010DB0 */
void sel_title_machine_disp(void) {
    FontSprite sprite;

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SEL, 0x16);
    sprite.x = 167.0f;
    sprite.y = 38.0f;
    sprite.z = 90.0f;
    sprite.flags = 10;
    sprite_put(&sprite);
}

/* The two machine views of the one-player machine map (left and right edge): a dark plate and three
 * growing rings each; the rings of the right view are drawn through the noise effect
 * (sel_noise_vertex_func) during the first 30 frames after the arcade player pressed something unless
 * he has decided. */
/* @orig sel 0x00010E34 */
void sel_machine_view_rings_disp(void) {
    s32 xs[2];
    FontSprite sprite;
    f32 scale;
    s32 side;
    s32 k;
    s32 calm;
    u8 port;

    port = g_race_setup.main_port;
    xs[0] = (prog_is_wide_screen() ? 0x48 : 0x58) + 8;
    xs[1] = (s32)(640.0f - (f32)(prog_is_wide_screen() ? 0x48 : 0x58) - 8.0f);
    for (side = 0; side < 2; side++) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_COM, 0x12);
        sprite.y = 366.0f;
        sprite.x = (f32)xs[side];
        sprite.z = 90.0f;
        sprite.scale_x = sprite.scale_x * 12.0f;
        sprite.scale_y = sprite.scale_y * 14.0f;
        sprite.flags = 10;
        sprite.color = (GXColor){0x00, 0x00, 0x00, 0xFF};
        sprite_put(&sprite);
        for (k = 0; k < 3; k++) {
            scale = 0.76f * (f32)k + 0.76f * (f32)((u32)g_frame_counter % 60) / 60.0f;
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SEL, 0x18);
            sprite.x = (f32)xs[side];
            sprite.y = 366.0f;
            sprite.z = (f32)(0x58 - k);
            sprite.rot_y = 0xEEE;
            sprite.scale_x = sprite.scale_x * scale;
            sprite.scale_y = sprite.scale_y * scale;
            sprite.flags = 10;
            if (side == 1) {
                calm = 0;
                if ((u32)(g_frame_counter - g_race_setup.player_frame[(s16)port]) > 30 ||
                    (g_race_setup.event_frame[(s16)port] != 0 && g_race_setup.event_arg[(s16)port] != 0)) {
                    calm = 1;
                }
                sprite.vertex_param = (f32)(calm != 0);
                if (sprite.vertex_param == 0.0f) {
                    sprite.vertex_func = sel_noise_vertex_func;
                    sprite.flags |= SPRITE_FLAG_VERTEX_FUNC;
                }
            }
            sprite.alpha = 0.5f;
            sprite_put(&sprite);
        }
    }
}

/* The icons of the full machine map (one per machine, at s_map_scale / s_map_offset): a "?" over the
 * locked ones, "EMPTY" over the cells of custom machines whose record holds none; the hidden custom cells
 * of a memory card are shown while its custom machines are loaded, with its card plate and frame beside
 * the map. */
/* @orig sel 0x000111E8 */
void sel_car_map_icons_disp(void) {
    /* x of each map column; the outer columns (-100, 1000) lie off the screen. */
    static const s16 col_x[SEL_MAP_COLS] = {
        -100, -100, -100, -100, 49, 105, 159, 213, 267, 321, 375, 429, 483, 537, 594, 1000, 1000, 1000, 1000,
    };
    FontSprite sprite;
    SelCarMapCell* cell;
    CustomMachine* customs;
    s32 hide;
    s32 y;
    s16 machine;
    s16 row;
    s16 col;
    u8 card_a;
    u8 card_b;

    /* The card plates and the card's custom cells are shown only for the slots whose custom machines are loaded,
     * never while SMD_SEL_CUST_LOAD reloads them. */
    card_a = s_custom_card_a;
    card_b = s_custom_card_b;
    if (g_game_submode == SMD_SEL_CUST_LOAD) {
        card_b = 0;
        card_a = 0;
    }
    /* Draw the plate and frame for card slot A. */
    if (card_a != 0) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SEL, 0x0E);
        sprite.x = 50.0f;
        sprite.y = 61.0f;
        sprite.z = 99.0f;
        sprite.flags = 6;
        sprite_set_sub_image(&sprite, sprite.id, 0, 0, (s16)bitmap_get_width(BITMAP_ID(BITMAP_CTGR_SEL, 0x0E)), 16);
        sprite_put(&sprite);
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SEL, 0x0F);
        sprite.x = 47.0f;
        sprite.y = 67.0f;
        sprite.z = 100.0f;
        sprite.flags = 6;
        sprite_put_frame(&sprite, 64.0f, 219.0f, 8.0f, 8.0f);
    }
    /* Draw the plate and frame for card slot B. */
    if (card_b != 0) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SEL, 0x0E);
        sprite.x = 594.0f;
        sprite.y = 61.0f;
        sprite.z = 99.0f;
        sprite.flags = 6;
        sprite_set_sub_image(&sprite, sprite.id, 0, 16, (s16)bitmap_get_width(BITMAP_ID(BITMAP_CTGR_SEL, 0x0E)), 16);
        sprite_put(&sprite);
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SEL, 0x0F);
        sprite.x = 593.0f;
        sprite.y = 67.0f;
        sprite.z = 100.0f;
        sprite.flags = 6;
        sprite_put_frame(&sprite, 64.0f, 219.0f, 8.0f, 8.0f);
    }
    y = 98;
    for (row = 0; row < g_sel_car_map_rows; row++) {
        for (col = 0; col < g_sel_car_map_cols; col++) {
            cell = &g_sel_car_map.cells[row][col];
            if (cell->machine == -1) {
                continue;
            }
            /* Hidden cells are drawn only for the custom machines of a loaded card (slot A:
             * SEL_MACHINE_CUSTOM_FIRST..0x2C, slot B: 0x2D..SEL_MACHINE_CUSTOM_LAST) and for
             * SEL_MAP_CELL_PLAYER_CUSTOM cells. */
            if (cell->flags & SEL_MAP_CELL_HIDDEN) {
                hide = 1;
                if (card_a == 1 && cell->machine >= SEL_MACHINE_CUSTOM_FIRST && cell->machine <= 0x2C) {
                    hide = 0;
                }
                if (card_b == 1 && cell->machine >= 0x2D && cell->machine <= SEL_MACHINE_CUSTOM_LAST) {
                    hide = 0;
                }
                if (cell->flags & SEL_MAP_CELL_PLAYER_CUSTOM) {
                    hide = 0;
                }
                if (hide == 1) {
                    continue;
                }
            }
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SEL, 0x22);
            sprite.x = s_map_offset[0] + s_map_scale[0] * (f32)col_x[col];
            sprite.y = s_map_offset[1] + s_map_scale[1] * (f32)y;
            sprite.scale_x = 48.0f * s_map_scale[0] / (f32)bitmap_get_width(BITMAP_ID(BITMAP_CTGR_SEL, 0x22));
            sprite.flags = 10;
            sprite.z = 1.0f;
            sprite.scale_y = 48.0f * s_map_scale[1] / (f32)bitmap_get_height(sprite.id);
            /* Locked machines get a gray locked mark. */
            if (cell->flags & SEL_MAP_CELL_LOCKED) {
                font_print_reset();
                font_print_set_shadow();
                font_print_add_flags(FONT_PRINT_FLAG_KERN);
                font_print_set_style(2);
                font_print_set_align(9);
                font_print_set_font(5);
                font_print_set_scale(1.0f, 1.0f);
                font_print_set_pos(sprite.x, sprite.y);
                font_print_set_z(0.39f);
                font_print_set_color((GXColor){0x80, 0x80, 0x80, 0x00});
                font_print(s_text_locked_mark);
            }
            machine = cell->machine;
            /* Custom machine cells (above 0x28, not SEL_MAP_CELL_PLAYER_CUSTOM): skipped while SMD_SEL_CUST_LOAD
             * runs, else picture 0x08, with EMPTY over it when the record holds no machine. */
            if (machine > 0x28 && !(cell->flags & SEL_MAP_CELL_PLAYER_CUSTOM)) {
                if (g_game_submode == SMD_SEL_CUST_LOAD) {
                    continue;
                }
                customs = sel_get_custom_machines();
                sprite.id = BITMAP_ID(BITMAP_CTGR_SEL, 0x08);
                if (!(customs[machine - SEL_MACHINE_CUSTOM_FIRST].flags & CUSTOM_MACHINE_FLAG_VALID)) {
                    font_print_reset();
                    font_print_add_flags(FONT_PRINT_FLAG_KERN);
                    font_print_set_align(9);
                    font_print_set_font(5);
                    font_print_set_scale(0.42745098f, 0.42745098f);
                    font_print_set_pos(sprite.x, sprite.y);
                    font_print_set_z(99.0f);
                    font_printf(sel_text(SEL_STR_EMPTY, (s16)g_language));
                }
            }
            /* Player custom machines are drawn at half size. */
            if (cell->flags & SEL_MAP_CELL_PLAYER_CUSTOM) {
                sprite.scale_x = sprite.scale_x * 0.5f;
                sprite.scale_y = sprite.scale_y * 0.5f;
            }
            sprite_put(&sprite);
        }
        y += 52;
    }
}

/* The icons of the arcade machine map (two rows): the plates of the memory card and of the arcade
 * machine ("EMPTY" over the custom cells when a card is inserted), the icons, the separator lines. */
/* @orig sel 0x000117D0 */
void sel_car_map_ax_icons_disp(void) {
    FontSprite sprite;
    SelCarMapCell* cell;
    u32 card_info;
    u32 card_info2;
    f32 size;
    s32 x0;
    s32 step;
    s32 dx;
    s32 y;
    s16 row;
    s16 col;
    u8 pulse;

    /* When the card with the game data is known (memcard_get_game_serial): the memory card and arcade machine
     * plates, both pulsing, and narrower map cells. */
    if (memcard_get_game_serial(&card_info) == 1) {
        size = 46.0f;
        x0 = 50;
        step = 30;
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SELAC, 0x0F);
        sprite.x = 14.0f;
        sprite.y = 246.0f;
        sprite.z = 81.0f;
        /* The plate's brightness pulses over 120 frames. */
        pulse = (u8)(s32)(80.0f * (1.0f + mathutil_sin((s16)(s32)(65536.0f * (f32)((u32)g_frame_counter % 120) /
                                                                  120.0f))) *
                          0.5f);
        sprite.color_add.b = pulse;
        sprite.color_add.g = pulse;
        sprite.color_add.r = pulse;
        sprite_put(&sprite);
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SELAC, 0x0D);
        sprite.x = 470.0f;
        sprite.y = 247.0f;
        sprite.z = 81.0f;
        if (memcard_get_game_serial(&card_info) == 1) {
            pulse = (u8)(s32)(80.0f *
                              (1.0f + mathutil_sin((s16)(s32)(65536.0f * (f32)((u32)g_frame_counter % 120) / 120.0f))) *
                              0.5f);
            sprite.color_add.b = pulse;
            sprite.color_add.g = pulse;
            sprite.color_add.r = pulse;
        }
        sprite_put(&sprite);
    } else {
        size = 50.0f;
        x0 = 81;
        step = 35;
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SELAC, 0x0E);
        sprite.x = 45.0f;
        sprite.y = 246.0f;
        sprite.z = 81.0f;
        pulse = (u8)(s32)(80.0f * (1.0f + mathutil_sin((s16)(s32)(65536.0f * (f32)((u32)g_frame_counter % 120) /
                                                                  120.0f))) *
                          0.5f);
        sprite.color_add.b = pulse;
        sprite.color_add.g = pulse;
        sprite.color_add.r = pulse;
        sprite_put(&sprite);
    }
    y = 0x115;
    /* The two map rows: cells without a machine and other hidden cells leave a gap; the others get a machine icon,
     * with EMPTY over a hidden custom cell while the card is known. */
    for (row = 0; row < SEL_MAP_ROWS_AX; row++) {
        dx = 0;
        for (col = 0; col < SEL_MAP_COLS; col++) {
            cell = &g_sel_car_map.cells[row][col];
            /* With the card known: EMPTY over a hidden custom cell (not the arcade machine's cell); its icon is
             * still drawn. */
            if (memcard_get_game_serial(&card_info2) == 1 && (cell->flags & SEL_MAP_CELL_CUSTOM) &&
                (cell->flags & SEL_MAP_CELL_HIDDEN) && cell->machine != SEL_MACHINE_AX) {
                font_print_reset();
                font_print_add_flags(FONT_PRINT_FLAG_KERN);
                font_print_set_align(9);
                font_print_set_font(5);
                font_print_set_scale(0.42745098f, 0.42745098f);
                font_print_set_pos(s_map_offset[0] + s_map_scale[0] * (f32)((s16)x0 + dx),
                           s_map_offset[1] + s_map_scale[1] * (f32)y);
                font_print_set_z(99.0f);
                font_printf(sel_text(SEL_STR_EMPTY, (s16)g_language));
            } else if (cell->machine == -1 || (cell->flags & SEL_MAP_CELL_HIDDEN)) {
                dx += (s16)step;
                continue;
            }
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SEL, 0x22);
            sprite.x = s_map_offset[0] + s_map_scale[0] * (f32)((s16)x0 + dx);
            sprite.y = s_map_offset[1] + s_map_scale[1] * (f32)y;
            sprite.scale_x = sprite.scale_x * (size / (f32)bitmap_get_width(BITMAP_ID(BITMAP_CTGR_SEL, 0x22)));
            sprite.z = 100.0f;
            sprite.flags = 10;
            sprite.scale_y = sprite.scale_y * (34.0f / (f32)bitmap_get_height(sprite.id));
            sprite_put(&sprite);
            dx += (s16)step;
        }
        y += 40;
    }

    /* the frame lines of the two rows */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SEL, 0x1A);
    sprite.y = 258.0f;
    sprite.z = 150.0f;
    sprite.scale_x = sprite.scale_x * (640.0f / (f32)bitmap_get_width(BITMAP_ID(BITMAP_CTGR_SEL, 0x1A)));
    sprite.alpha = 0.3f;
    sprite.scale_y = sprite.scale_y * (8.0f / (f32)bitmap_get_height(sprite.id));
    sprite_put(&sprite);
    sprite.y = 328.0f;
    sprite.flags |= SPRITE_FLAG_FLIP_V;
    sprite_put(&sprite);
    /* Three thin lines (2 high) along the two rows. */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_COM, 0x12);
    sprite.y = 266.0f;
    sprite.z = 150.0f;
    sprite.scale_x = sprite.scale_x * (640.0f / (f32)bitmap_get_width(BITMAP_ID(BITMAP_CTGR_COM, 0x12)));
    sprite.alpha = 0.5f;
    sprite.scale_y = sprite.scale_y * (2.0f / (f32)bitmap_get_height(sprite.id));
    sprite_put(&sprite);
    sprite.y = 296.0f;
    sprite_put(&sprite);
    sprite.y = 326.0f;
    sprite_put(&sprite);
    /* Two dark see-through bands (28 high) between those lines. */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_COM, 0x12);
    sprite.y = 268.0f;
    sprite.z = 150.0f;
    sprite.scale_x = sprite.scale_x * (640.0f / (f32)bitmap_get_width(BITMAP_ID(BITMAP_CTGR_COM, 0x12)));
    sprite.color = (GXColor){0x00, 0x00, 0x00, 0x00};
    sprite.alpha = 0.5f;
    sprite.scale_y = sprite.scale_y * (28.0f / (f32)bitmap_get_height(sprite.id));
    sprite_put(&sprite);
    sprite.y = 298.0f;
    sprite_put(&sprite);
}

/* Puts the players' custom machines (machine ids SEL_MACHINE_PLAYER_CUSTOM and up in the map) into the
 * map cells for drawing: the k-th such cell gets the custom machine of the k-th ready player, the cells
 * beyond the ready players are emptied. The callers save the cells before and restore them after. */
static inline void sel_map_place_player_customs(void) {
    s16 row;
    s16 col;
    u32 k;

    k = 0;
    for (row = 0; row < g_sel_car_map_rows; row++) {
        for (col = 0; col < g_sel_car_map_cols; col++) {
            if (g_sel_car_map.cells[row][col].machine < SEL_MACHINE_PLAYER_CUSTOM) {
                continue;
            }
            if ((u8)k < g_race_setup.player_count) {
                g_sel_car_map.cells[row][col].machine = (s16)((u8)sel_get_slot_player((u8)k) + SEL_MACHINE_PLAYER_CUSTOM);
                k++;
            } else {
                g_sel_car_map.cells[row][col].machine = -1;
            }
        }
    }
}

/* The players on the same cell of the machine map (sel_car_map_cursors_disp): up to two groups. */
typedef struct SelCursorGroup {
    s16 players[PAD_MAX_CONTROLLERS];
    s16 machine;
    s16 count;
} SelCursorGroup;

/* The player cursors on the machine map: a ring per player (turning; once the player has decided it
 * pulses once and stops), drawn with the sprite cell of the player's slot; players on the same cell take
 * turns in front (rotation tables per group size). */
/* @orig sel 0x00012024 */
void sel_car_map_cursors_disp(void) {
    /* x positions for the map columns */
    static const s16 col_x[SEL_MAP_COLS] = {
        -100, -100, -100, -100, 49, 105, 159, 213, 267, 321, 375, 429, 483, 537, 593, 1000, 1000, 1000, 1000,
    };
    /* rotation order for players sharing a cell */
    static const s16 order2[2][2] = {{0, 1}, {1, 0}};
    static const s16 order3[3][3] = {{0, 1, 2}, {2, 0, 1}, {1, 2, 0}};
    static const s16 order4[4][4] = {{0, 1, 2, 3}, {3, 0, 1, 2}, {2, 3, 0, 1}, {1, 2, 3, 0}};
    SelCarMapCell saved[SEL_MAP_ROWS][SEL_MAP_COLS];
    SelCursorGroup groups[2];
    FontSprite sprite;
    GXColor add;
    u32 card_info;
    SelSceneWork* work;
    f32 x;
    f32 y;
    f32 z;
    f32 scale_x;
    f32 scale_y;
    f32 alpha;
    f32 s;
    f32 grow;
    s32 count_a;
    s32 count_b;
    s32 order;
    s32 rot;
    s32 x0;
    s32 step;
    s32 t;
    s16 cell_col;
    s16 cell_row;
    s16 i;
    s16 j;
    s16 m;
    u8 slot;

    /* Nothing while SMD_SEL_CUST_LOAD reloads the custom machines. */
    if (g_game_submode == SMD_SEL_CUST_LOAD) {
        return;
    }
    groups[1].count = 0;
    groups[0].count = 0;
    groups[1].machine = -1;
    groups[0].machine = -1;
    /* Save the map cells: sel_map_place_player_customs puts the players' custom machines into them for this drawing,
     * and they are restored at the end. */
    mem_copy_fast(saved, g_sel_car_map.cells, sizeof(saved));
    sel_map_place_player_customs();

    /* the players on the same cell */
    /* Group 0: the players on the first machine seen; group 1: the players on the next other machine. Players on a
     * third machine are in no group. */
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        m = g_race_setup.players[i].machine;
        if (m == -1) {
            continue;
        }
        if (groups[0].count == 0) {
            groups[0].players[groups[0].count++] = i;
            groups[0].machine = m;
        } else if (groups[0].machine == m) {
            groups[0].players[groups[0].count++] = i;
        } else if (groups[1].count == 0) {
            groups[1].players[groups[1].count++] = i;
            groups[1].machine = m;
        } else if (groups[1].machine == m) {
            groups[1].players[groups[1].count++] = i;
        }
    }

    count_a = groups[0].count;
    count_b = groups[1].count;
    /* Per player: the depth order (in a group of 2 to 4 the order turns every 30 frames, else 3), then the ring and
     * the arrow. */
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        order = 3;
        if (count_a > 1) {
            for (j = 0; j < count_a; j++) {
                if (i != groups[0].players[j]) {
                    continue;
                }
                switch (count_a) {
                    case 2:
                        order = order2[((u32)g_frame_counter % 60) / 30][j];
                        break;
                    case 3:
                        order = order3[((u32)g_frame_counter % 90) / 30][j];
                        break;
                    case 4:
                        order = order4[((u32)g_frame_counter % 120) / 30][j];
                        break;
                }
                break;
            }
        }
        if (count_b > 1) {
            for (j = 0; j < count_b; j++) {
                if (i != groups[1].players[j]) {
                    continue;
                }
                switch (count_b) {
                    case 2:
                        order = order2[((u32)g_frame_counter % 60) / 30][j];
                        break;
                    case 3:
                        order = order3[((u32)g_frame_counter % 90) / 30][j];
                        break;
                    case 4:
                        order = order4[((u32)g_frame_counter % 120) / 30][j];
                        break;
                }
                break;
            }
        }

        /* pick this scene's work record and skip players with no machine or map cell */
        work = &((SelSceneWork*)g_race_setup.scene_work)[g_game_submode - SEL_SCENE_FIRST];
        if (g_race_setup.players[i].machine < 0) {
            continue;
        }
        slot = sel_get_player_slot((u8)i);
        if (sel_map_find(&cell_col, &cell_row, g_race_setup.players[i].machine, 0) == 0) {
            continue;
        }
        add = (GXColor){0x00, 0x00, 0x00, 0x00};
        alpha = 1.0f;
        /* The arcade map (RACE_SETUP_FLAG_AX without g_sel_map_full): 2 rows, 3/4 size, columns as in
         * sel_car_map_ax_icons_disp; else the full map. */
        if ((g_race_setup.flags & RACE_SETUP_FLAG_AX) && g_sel_map_full == 0) {
            if (memcard_get_game_serial(&card_info) == 1) {
                x0 = 50;
                step = 30;
            } else {
                x0 = 81;
                step = 35;
            }
            scale_y = 0.75f;
            scale_x = 0.75f;
            x = s_map_offset[0] + s_map_scale[0] * (f32)((s16)x0 + cell_col * (s16)step);
            y = s_map_offset[1] + s_map_scale[1] * (f32)(cell_row * 40 + 0x115);
        } else {
            scale_y = s_map_scale[1];
            scale_x = s_map_scale[0];
            y = s_map_offset[1] + scale_y * (f32)(cell_row * 52 + 98);
            x = s_map_offset[0] + scale_x * (f32)col_x[cell_col];
        }

        /* the ring */
        /* spin the ring while the player still chooses */
        z = 0.5f + 0.01f * (f32)(order + 1);
        t = (s16)(s32)(0.5f * (f32)(u32)g_frame_counter);
        rot = (s32)(182.04445f * (f32)(360 - t % 360));
        /* after a decision the ring pulses once and stops */
        if (work->waits[i].state != SEL_WAIT_CHOOSING) {
            t = (u32)(g_frame_counter - g_race_setup.event_frame[i]) * 8;
            rot = 180;
            if ((u32)t <= 180) {
                rot = t;
            }
            t = (s16)rot;
            s = mathutil_sin((s16)(s32)(182.04445f * (f32)t));
            grow = 1.0f + 0.4f * s;
            if (t >= 180) {
                z = z + 0.05f;
            } else {
                z = z - 0.05f;
            }
            scale_x = scale_x * grow;
            scale_y = scale_y * grow;
            alpha = 1.0f - s;
            rot = 0;
            /* the original stores 127 * sin into the colour and clears it right after */
            add.b = add.g = add.r = (u8)(s32)(127.0f * s);
            add.b = add.g = add.r = 0;
        }
        /* The ring is the cell of the player's slot (in the arcade map: of the main player). */
        sprite_grid_set(0, 0, 0x48, 0x48, 2, 2);
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SEL, 0x09);
        sprite.x = x;
        sprite.y = y;
        sprite.z = z;
        sprite.flags = 10;
        sprite.rot_z = (s16)rot;
        sprite.scale_x = scale_x;
        sprite.scale_y = scale_y;
        sprite.alpha = alpha;
        sprite.color_add = add;
        if ((g_race_setup.flags & RACE_SETUP_FLAG_AX) && g_sel_map_full == 0) {
            m = (s16)((u32)car_get_main_player() >> 1);
            sprite_set_grid_cell(&sprite, sprite.id, (s16)(car_get_main_player() & 1), m);
        } else {
            sprite_set_grid_cell(&sprite, sprite.id, (s16)(slot % 2), (s16)(slot / 2));
        }
        sprite_put(&sprite);

        /* the arrow inside it, turning faster */
        rot = (s32)(182.04445f * (f32)((s16)(s32)(3.427f * (f32)(u32)g_frame_counter) % 360));
        if (work->waits[i].state != SEL_WAIT_CHOOSING) {
            rot = 0;
        }
        if (work->waits[i].state == SEL_WAIT_CHOOSING) {
            add.b = 0;
            add.g = 0;
            add.r = 0;
        }
        sprite_grid_set(0, 0, 0x48, 0x48, 2, 2);
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SEL, 0x0A);
        sprite.x = x;
        sprite.y = y;
        sprite.z = z - 0.001f;
        if ((g_race_setup.flags & RACE_SETUP_FLAG_AX) && g_sel_map_full == 0) {
            sprite.scale_y = 0.75f;
            sprite.scale_x = 0.75f;
        } else {
            sprite.scale_y = s_map_scale[1];
            sprite.scale_x = s_map_scale[0];
        }
        sprite.flags = 10;
        sprite.rot_z = (s16)rot;
        sprite.alpha = alpha;
        sprite.color_add = add;
        if ((g_race_setup.flags & RACE_SETUP_FLAG_AX) && g_sel_map_full == 0) {
            m = (s16)((u32)car_get_main_player() >> 1);
            sprite_set_grid_cell(&sprite, sprite.id, (s16)(car_get_main_player() & 1), m);
        } else {
            sprite_set_grid_cell(&sprite, sprite.id, (s16)(slot % 2), (s16)(slot / 2));
        }
        sprite_put(&sprite);
    }
    /* restore the map cells changed for custom machines */
    mem_copy_fast(g_sel_car_map.cells, saved, sizeof(saved));
}

/* The 3D models of the machine map: renders them into s_views_one (sel_car_map_models_draw) and draws
 * that texture as a sprite over the map (twice as big with g_sel_half_size_views). */
/* @orig sel 0x00012C14 */
void sel_car_map_models_disp(void) {
    FontSprite sprite;
    Vec origin = {0.0f, -20.0f, 0.0f};
    u32 card_info;
    f32 dx;

    if ((g_race_setup.flags & RACE_SETUP_FLAG_AX) && g_sel_map_full == 0) {
        origin.y = origin.y - 2.0f;
        origin.x = (memcard_get_game_serial(&card_info) == 1) ? 0.0f : 3.0f;
        origin.z = origin.z - 1.0f;
    } else {
        origin.y = origin.y - 2.0f;
    }
    car_view_render(s_views_one, sel_car_map_models_draw, &origin);
    sprite = g_font_sprite_default;
    if ((g_race_setup.flags & RACE_SETUP_FLAG_AX) && g_sel_map_full == 0) {
        dx = (memcard_get_game_serial(&card_info) == 1) ? 0.0f : 6.0f;
        sprite.y = 343.0f * s_map_scale[1] + s_map_offset[1];
        sprite.x = dx + (320.0f * s_map_scale[0] + s_map_offset[0]);
    } else {
        sprite.x = 320.0f * s_map_scale[0] + s_map_offset[0];
        sprite.y = 150.0f * s_map_scale[1] + s_map_offset[1];
    }
    sprite.z = 0.4f;
    sprite.scale_x = s_map_scale[0];
    sprite.scale_y = s_map_scale[1];
    if (g_sel_half_size_views != 0) {
        sprite.scale_x = s_map_scale[0] * 2.0f;
        sprite.scale_y = s_map_scale[1] * 2.0f;
    }
    sprite.flags = 10;
    sprite_put_pixels(&sprite, s_views_one[0].tex_format, s_views_one[0].tex_width, s_views_one[0].tex_height,
               s_views_one[0].tex);
}

/* Vertex function of the rings of the right machine view (sel_machine_view_rings_disp): an indirect
 * texture warp with a random horizontal shift per row of a 4x128 offset texture; while sprite->vertex_param is
 * non-zero only the rows near a line running down the texture (one row every 2 frames) are shifted. */
/* @orig sel 0x00012E34 */
void sel_noise_vertex_func(FontSprite* sprite, FontVertex* vertices) {
    f32 mtx[2][3];
    Mtx m;
    s32 scan;
    s32 y;
    s32 x;
    s32 d;
    u16 texel;

    (void)vertices;
    scan = (s32)sprite->vertex_param;
    for (y = 0; y < 128; y++) {
        g_rand_seed = g_rand_seed * 0x676A4B6Bu + 0x33CBu;
        texel = (u16)((((u8)((s32)((g_rand_seed >> 16) & 0x7FFF) % 14 - 7)) + 0x80) << 8 | 0x80);
        for (x = 0; x < 4; x++) {
            if (scan != 0) {
                d = (s32)(((u32)g_frame_counter >> 1) & 0x7F) - y;
                if (d < 0) {
                    d = -d;
                }
                if (d < 2) {
                    s_noise_tex[y * 4 + x] = texel;
                } else {
                    s_noise_tex[y * 4 + x] = 0x8080;
                }
            } else {
                s_noise_tex[y * 4 + x] = texel;
            }
        }
    }
    DCFlushRange(s_noise_tex, sizeof(s_noise_tex));
    GXInvalidateTexAll();
    GXInitTexObj(&s_noise_tex_obj, s_noise_tex, 4, 128, GX_TF_IA8, GX_REPEAT, GX_REPEAT, GX_FALSE);
    gxutil_load_tex_obj(&s_noise_tex_obj, GX_TEXMAP2);
    gxutil_set_num_ind_stages(1);
    gxutil_set_ind_tex_order(GX_INDTEXSTAGE0, GX_TEXCOORD0, GX_TEXMAP2);
    gxutil_set_tev_ind_warp(GX_TEVSTAGE0, GX_INDTEXSTAGE0, GX_TRUE, GX_FALSE, GX_ITM_0);
    if ((u32)g_frame_counter % 3 == 0) {
        g_rand_seed = g_rand_seed * 0x676A4B6Bu + 0x33CBu;
        s_noise_amount = (f32)(s32)((g_rand_seed >> 16) & 0x7FFF) / 32767.0f;
    }
    mtx[0][0] = 0.5f;
    mtx[0][1] = 0.0f;
    mtx[0][2] = 0.0f;
    mtx[1][0] = 0.0f;
    mtx[1][1] = 0.5f;
    mtx[1][2] = 0.0f;
    gxutil_set_ind_tex_mtx(GX_ITM_0, mtx, 1);
    gxutil_set_ind_tex_coord_scale(GX_INDTEXSTAGE0, GX_ITS_2, GX_ITS_2);
    mathutil_mtx_from_identity(m);
    GXLoadPosMtxImm(m, GX_PNMTX0);
    GXLoadTexMtxImm(m, GX_TEXMTX0, GX_MTX2x4);
}

/* The draw callback of s_views_one (sel_car_map_models_disp; `arg` is the camera origin): the model of
 * every visible machine of the map in a grid, turning while a player is on it and has not decided, the
 * custom machines with their parts and emblems, the locked ones darkened (sel_model_color_dim /
 * sel_model_color_reset). */
/* @orig sel 0x00013128 */
s32 sel_car_map_models_draw(void* arg) {
    SelCarMapCell saved[SEL_MAP_ROWS][SEL_MAP_COLS];
    Mtx m;
    Vec origin;
    Vec eye;
    Vec at;
    Vec pos;
    u32 card_info;
    SelSceneWork* work;
    SelCarMapCell* cell;
    SelMachineModel* model;
    CustomMachine* custom;
    f32 step_x;
    f32 step_y;
    f32 scale;
    f32 row_z;
    f32 t;
    s16 machine;
    s16 players;
    s16 locked;
    s16 index;
    s16 row;
    s16 col;
    s16 i;
    s16 k;
    u8 port;
    u8 color;

    origin = *(Vec*)arg;
    scale = 1.0f;
    custom = NULL;
    index = 0;
    if ((g_race_setup.flags & RACE_SETUP_FLAG_AX) && g_sel_map_full == 0) {
        step_y = 2.1764705f;
        if (memcard_get_game_serial(&card_info) == 1) {
            step_x = 1.3176471f;
        } else {
            step_x = 1.5411764f;
        }
    } else {
        step_x = 2.4f;
        step_y = 2.4941177f;
    }
    if (g_race_setup.flags & RACE_SETUP_FLAG_NO_MODELS) {
        return 0;
    }
    mem_set_fast(&eye, 0, sizeof(eye));
    mem_set_fast(&at, 0, sizeof(at));
    at.y = origin.y;
    mathutil_mtxA_from_lookat_roll(&eye, &at, 0);
    mathutil_mtxA_to_mtxB();
    light_load_single(&g_light_menu_desc);
    mem_copy_fast(saved, g_sel_car_map.cells, sizeof(saved));
    sel_map_place_player_customs();

    for (row = 0; row < g_sel_car_map_rows; row++) {
        row_z = (f32)row * step_y;
        for (col = 0; col < g_sel_car_map_cols; col++) {
            cell = &g_sel_car_map.cells[row][col];
            machine = cell->machine;
            players = 0;
            locked = 0;
            if (machine == -1) {
                continue;
            }
            if ((cell->flags & SEL_MAP_CELL_HIDDEN) && !(cell->flags & SEL_MAP_CELL_PLAYER_CUSTOM)) {
                continue;
            }
            if (cell->flags & SEL_MAP_CELL_LOCKED) {
                locked = 1;
            }
            work = &((SelSceneWork*)g_race_setup.scene_work)[g_game_submode - SEL_SCENE_FIRST];
            for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
                if (g_race_setup.players[i].machine == machine && work->waits[i].state == SEL_WAIT_CHOOSING) {
                    players = (s16)(players | (1 << i));
                }
            }
            if ((g_race_setup.flags & RACE_SETUP_FLAG_AX) && g_sel_map_full == 0) {
                port = g_race_setup.main_port;
                scale = 1.0f;
                if (g_race_setup.players[port].machine != machine && work->waits[port].state == SEL_WAIT_READY) {
                    scale = 0.75f;
                }
            }
            mem_copy_fast(&pos, &origin, sizeof(pos));
            pos.z = pos.z + (row_z - 0.5f * ((f32)(SEL_MACHINE_NUM / g_sel_car_map_cols) * step_y));
            pos.x = pos.x + ((f32)col * step_x - 0.5f * ((f32)(g_sel_car_map_cols - 1) * step_x));
            if (machine == 0x20) {
                pos.z = pos.z + 0.29411766f;
            }
            mathutil_mtxA_from_translate(&pos);
            if (machine > 0x28 && machine != SEL_MACHINE_AX && (g_race_setup.flags & RACE_SETUP_FLAG_AX)) {
                t = (f32)(u32)g_submode_frame_count / 60.0f;
                if (!(t >= 0.0f)) {
                    mathutil_mtxA_scale_s(0.0f);
                } else if (t > 1.0f) {
                    mathutil_mtxA_scale_s(1.0f);
                } else {
                    mathutil_mtxA_scale_s(t);
                }
            }
            mathutil_mtxA_rotate_x((s16)(s32)(182.04445f * (315.0f - 2.0f * pos.z)));
            if (players != 0 && locked != 1) {
                mathutil_mtxA_rotate_y((s16)(s32)(182.04445f * (f32)((u32)g_frame_counter % 360)));
                mathutil_mtxA_scale_s(1.3f);
            } else {
                mathutil_mtxA_rotate_y(0x6000);
            }
            mathutil_mtxA_scale_s(0.6f);
            mathutil_mtxA_to_mtx(m);
            mathutil_mtxA_from_mtxB_mult_mtx(m);
            gxutil_load_mtxa();
            if (cell->flags & SEL_MAP_CELL_CUSTOM) {
                if (g_game_submode == SMD_SEL_CUST_LOAD) {
                    continue;
                }
                if (s_custom_hidden != 0) {
                    continue;
                }
                if (machine < SEL_MACHINE_CUSTOM_FIRST) {
                    continue;
                }
                /* port: `custom` and `index` keep their previous values for the ids 0x32..0x35 (no such
                 * cells exist), as the registers of the original do */
                if (machine <= SEL_MACHINE_AX) {
                    index = (s16)(machine - SEL_MACHINE_CUSTOM_FIRST);
                    custom = &sel_get_custom_machines()[index];
                }
                if (machine >= SEL_MACHINE_PLAYER_CUSTOM) {
                    index = (s16)(machine - SEL_MACHINE_PLAYER_CUSTOM);
                    custom = &((CustomMachine*)game_get_custom_machines())[index];
                }
                if (!(custom->flags & CUSTOM_MACHINE_FLAG_VALID)) {
                    continue;
                }
                if (locked == 1) {
                    sel_model_color_dim();
                }
                if (custom->flags & CUSTOM_MACHINE_FLAG_PARTS) {
                    machine_color_set_custom(custom);
                    if (machine >= SEL_MACHINE_PLAYER_CUSTOM) {
                        if (s_player_disp[index].records[0].models[1] == NULL &&
                            (custom->flags & CUSTOM_MACHINE_FLAG_VALID) &&
                            (custom->flags & CUSTOM_MACHINE_FLAG_PARTS)) {
                            /* a player's machine without its own models: use those of the same machine
                             * of the map */
                            for (k = 0; k < SEL_CUSTOM_NUM; k++) {
                                if (memcmp(&((CustomMachine*)game_get_custom_machines())[index], &sel_get_custom_machines()[k],
                                           sizeof(CustomMachine)) == 0) {
                                    sel_machine_disp_draw(&s_custom_disp[k], s_custom_color, scale);
                                    break;
                                }
                            }
                        } else {
                            sel_machine_disp_draw(&s_player_disp[index], s_custom_color, scale);
                        }
                    } else {
                        sel_machine_disp_draw(&s_custom_disp[index], s_custom_color, scale);
                    }
                } else {
                    model = &s_machine_models[custom->base_machine];
                    car_model_draw(model, (s8)s_model_load_shift, model, 0, (u8)s_machine_color, scale);
                }
                if (index >= 8 || custom->emblem_count == 0 || machine >= SEL_MACHINE_PLAYER_CUSTOM) {
                    continue;
                }
                mathutil_mtxA_from_mtxB_mult_mtx(m);
                gxutil_load_mtxa();
                if (sel_custom_view_get((u8)index) != NULL) {
                    emblem_draw_view(sel_custom_view_get((u8)index));
                }
                if (locked == 1) {
                    sel_model_color_reset();
                }
            } else {
                model = &s_machine_models[machine];
                color = (u8)s_machine_color;
                if (model == NULL) {
                    /* port: as in the original, the map is not restored here (never happens) */
                    return 0;
                }
                if (locked == 1) {
                    sel_model_color_dim();
                }
                car_model_draw(model, (s8)s_model_load_shift, model, 0, color, scale);
                if (locked == 1) {
                    sel_model_color_reset();
                }
            }
        }
    }
    mem_copy_fast(g_sel_car_map.cells, saved, sizeof(saved));
    return 0;
}

/* The player number plates of the four machine panels (one cell of a 2x2 sheet each). */
/* @orig sel 0x000139E4 */
void sel_machine_panel_numbers_disp(void) {
    FontSprite sprite;
    s32 i;
    s32 x;

    x = 29;
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        sprite_grid_set(0, 0, 0x18, 0x14, 2, 2);
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SEL4P, 0x0B);
        sprite.y = 348.0f;
        sprite.x = (f32)x;
        sprite.z = 2.0f;
        sprite.flags = 10;
        sprite_set_grid_cell(&sprite, BITMAP_ID(BITMAP_CTGR_SEL4P, 0x0B), (s16)(i % 2), (s16)(i / 2));
        sprite_put(&sprite);
        x += 150;
    }
}

/* The panel of one player's machine on the machine map with several players (`slot`: the panel 0..3):
 * its background, the machine's name, data and parameters; a player's own custom machine is shown as the
 * map's custom machine it equals. */
/* @orig sel 0x00013B24 */
void sel_machine_panel_info_disp(s16 player, u8 slot, s32 locked) {
    FontSprite sprite;
    s32 x;
    s16 machine;
    s16 k;

    x = slot * 150;
    machine = g_race_setup.players[player].machine;
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SEL4P, 0x10);
    sprite.y = 337.0f;
    sprite.x = (f32)(x + 0x12);
    sprite.z = 80.0f;
    sprite.color = (GXColor){0x00, 0x00, 0x00, 0x00};
    sprite_put(&sprite);
    if (machine >= SEL_MACHINE_PLAYER_CUSTOM) {
        for (k = 0; k < SEL_CUSTOM_NUM; k++) {
            if (memcmp(&((CustomMachine*)game_get_custom_machines())[machine - SEL_MACHINE_PLAYER_CUSTOM],
                       &sel_get_custom_machines()[k], sizeof(CustomMachine)) == 0) {
                machine = (s16)(k + SEL_MACHINE_CUSTOM_FIRST);
                break;
            }
        }
    }
    sel_disp_machine_icon((s16)(x + 0x68), 0x15E, 10, machine, 0, player, locked, 0.66f, 0.6f);
    sel_disp_machine_name((s16)(x + 0xA1), 0x168, 2, machine, (s16)g_language, player, locked, 0.46f, 0.5f);
    sel_disp_machine_grades(machine, player, locked, (f32)(x + 0x62), 373.0f, 63.0f, 0.8f, 0.8f);
    sel_disp_pilot_name((s16)(x + 0xA3), 0x1A9, 2, machine, locked, 0.48f, 0.5833333f);
    sel_disp_pilot_name_jp((s16)(x + 0xA3), 0x1B9, 2, machine, (s16)g_language, locked, 0x88, 0.6f, 0.6f);
}

/* The display task of SMD_SEL_COM ("SelComDisp"): "Now receiving players' data." */
/* @orig sel 0x00013D64 */
void sel_com_disp(void* arg) {
    (void)arg;
    font_print_reset();
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_align(9);
    font_print_set_scale(1.25f, 1.25f);
    font_print_set_pos(320.0f, 240.0f);
    if (g_language == LANGUAGE_JAPANESE) {
        font_draw_text_window(NULL, s_text_com_jp, 320.0f, 240.0f, 0.1f, 20.0f, 1.25f);
    } else {
        font_draw_text_window(NULL, s_text_com, 320.0f, 240.0f, 0.1f, 20.0f, 1.25f);
    }
}

/* The display task of SMD_SEL_SINGLECHECK ("SelSinglecheckDisp"): "Wait a Moment...". */
/* @orig sel 0x00013E18 */
void sel_singlecheck_disp(void* arg) {
    (void)arg;
    font_print_reset();
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_align(9);
    font_print_set_scale(1.25f, 1.25f);
    font_print_set_pos(320.0f, 240.0f);
    if (g_language == LANGUAGE_JAPANESE) {
        font_draw_text_window(NULL, s_text_wait_jp, 320.0f, 240.0f, 0.1f, 20.0f, 1.25f);
    } else {
        font_draw_text_window(NULL, s_text_wait, 320.0f, 240.0f, 0.1f, 20.0f, 1.25f);
    }
}

/* An item of the mode menu grid (sel_mode_items_disp, .rodata 0x600). */
typedef struct SelModeItem {
    /* 0x0 */ s16 item;    /* the mode menu item (SelSceneWork.cursor), -1: none */
    /* 0x4 */ u32 name_id; /* its name plate */
    /* 0x8 */ u32 glow_id; /* the glow of the name plate */
    /* 0xC */ s16 icon;    /* its cell of the icon sheet BITMAP_ID(BITMAP_CTGR_SELGF, 0x08) (4 x 2 cells) */
} SelModeItem;         /* size = 0x10 */

/* The items of the mode menu (sel_mode_disp): the connecting bars of the 3 x 3 grid, then for every item
 * 0..11 found in the grid its frame, its picture, its name plate with shadow and glow (dimmed unless it has
 * the cursor), on a Japanese screen its name as text, and the bar behind it (cyan when chosen, pulsing while
 * no mode is chosen yet). The menu fades with the transition counter. */
/* @orig sel 0x00013ECC */
void sel_mode_items_disp(void) {
    static const SelModeItem items[9] = {
        {RACE_SETUP_MODE_GRAND_PRIX, BITMAP_ID(BITMAP_CTGR_SELGF, 0x17), BITMAP_ID(BITMAP_CTGR_SELGF, 0x18), 0},
        {RACE_SETUP_MODE_VS_BATTLE, BITMAP_ID(BITMAP_CTGR_SELGF, 0x25), BITMAP_ID(BITMAP_CTGR_SELGF, 0x26), 1},
        {RACE_SETUP_MODE_TIME_ATTACK, BITMAP_ID(BITMAP_CTGR_SELGF, 0x23), BITMAP_ID(BITMAP_CTGR_SELGF, 0x24), 2},
        {RACE_SETUP_MODE_PRACTICE, BITMAP_ID(BITMAP_CTGR_SELGF, 0x1B), BITMAP_ID(BITMAP_CTGR_SELGF, 0x1C), 4},
        {RACE_SETUP_MODE_STORY, BITMAP_ID(BITMAP_CTGR_SELGF, 0x21), BITMAP_ID(BITMAP_CTGR_SELGF, 0x22), 3},
        {RACE_SETUP_MODE_REPLAY, BITMAP_ID(BITMAP_CTGR_SELGF, 0x1F), BITMAP_ID(BITMAP_CTGR_SELGF, 0x20), 7},
        {RACE_SETUP_MODE_CUSTOMIZE, BITMAP_ID(BITMAP_CTGR_SELGF, 0x15), BITMAP_ID(BITMAP_CTGR_SELGF, 0x16), 5},
        {RACE_SETUP_MODE_OPTIONS, BITMAP_ID(BITMAP_CTGR_SELGF, 0x19), BITMAP_ID(BITMAP_CTGR_SELGF, 0x1A), 6},
        {RACE_SETUP_MODE_PROFILES, BITMAP_ID(BITMAP_CTGR_SELGF, 0x1D), BITMAP_ID(BITMAP_CTGR_SELGF, 0x1E), 4},
    };
    FontSprite frame;
    FontSprite sprite;
    GXColor dim_white;
    GXColor dim_cyan;
    const SelModeItem* e;
    f32 half;
    f32 alpha;
    f32 dim;
    u32 flags;
    s16 cursor;
    s16 i;
    s16 k;
    s16 x;
    s16 y;
    s16 dy;
    s16 text;

    cursor = ((SelSceneWork*)g_race_setup.scene_work)[g_game_submode - SEL_SCENE_FIRST].cursor;
    half = (f32)g_race_setup.trans.end * 0.5f;
    flags = g_race_setup.trans.flags;
    if (flags & RACE_SETUP_TRANS_FADE_IN) {
        alpha = sel_clamp01((f32)g_race_setup.trans.pos / half);
    } else if (flags & RACE_SETUP_TRANS_FADE_OUT) {
        alpha = 1.0f - sel_clamp01((f32)g_race_setup.trans.pos / half);
    } else if (g_race_setup.mode != RACE_SETUP_MODE_NONE) {
        alpha = 1.0f;
    } else {
        alpha = 0.0f;
    }
    dim = 192.0f * alpha;
    dim_white.a = 0xFF;
    dim_cyan.r = 0;
    dim_white.b = dim_white.g = dim_white.r = (u8)(s32)(255.0f - dim);
    dim_cyan.b = dim_cyan.g = (u8)(s32)(240.0f - dim);
    /* port: the original stores dim_white.a twice and never sets this one (a stack leftover) */
    dim_cyan.a = 0xFF;

    /* the bars between the items */
    for (i = 0; i < 6; i++) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SELGF, 0x0A);
        sprite.flags = 10;
        sprite.z = 95.0f;
        sprite.x = (f32)((i % 2) * 192 + 225);
        sprite.y = (f32)((i / 2) * 97 + 141);
        sprite_put(&sprite);
    }
    for (i = 0; i < 6; i++) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SELGF, 0x0A);
        sprite.z = 95.0f;
        sprite.rot_z = 0x4000;
        sprite.flags = 10;
        sprite.x = (f32)((i / 2) * 242 + 78);
        sprite.y = (f32)((i % 2) * 106 + 185);
        sprite_put(&sprite);
    }

    for (i = 0; i < 12; i++) {
        dy = 0;
        if (g_language == LANGUAGE_JAPANESE) {
            dy = -6;
        }
        for (k = 0; k < 9; k++) {
            if (i == items[k].item) {
                break;
            }
        }
        if (k == 9) {
            continue;
        }
        e = &items[k];
        x = (s16)((k % 3) * 192 + 0x80);
        y = (s16)((k / 3) * 106 + 0x84);

        /* the frame */
        frame = g_font_sprite_default;
        frame.id = BITMAP_ID(BITMAP_CTGR_SELGF, 0x09);
        frame.flags = 10;
        frame.x = (f32)x;
        frame.y = (f32)y;
        frame.z = 10.0f;
        sprite_put_frame(&frame, 180.0f, 92.0f, 44.0f, 28.0f);
        frame = g_font_sprite_default;
        frame.id = BITMAP_ID(BITMAP_CTGR_SELGF, 0x09);
        frame.flags = 6;
        frame.x = (f32)x;
        frame.y = (f32)y - 46.0f;
        frame.z = 9.999999f;
        sprite_set_sub_image(&frame, BITMAP_ID(BITMAP_CTGR_SELGF, 0x09), 0x44, 0, 8, 0x1C);
        sprite_put(&frame);
        frame = g_font_sprite_default;
        frame.id = BITMAP_ID(BITMAP_CTGR_SELGF, 0x09);
        frame.flags = 14;
        frame.x = (f32)x;
        frame.y = (f32)y + 46.0f;
        frame.z = 9.999999f;
        sprite_set_sub_image(&frame, BITMAP_ID(BITMAP_CTGR_SELGF, 0x09), 0x44, 0x40, 8, 0x1C);
        sprite_put(&frame);

        /* the picture */
        sprite_grid_set(0, 0, 0x28, 0x40, 4, 2);
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SELGF, 0x08);
        sprite.x = (f32)x;
        sprite.y = (f32)y;
        sprite.z = 90.0f;
        sprite.flags = 10;
        sprite_set_grid_cell(&sprite, sprite.id, (s16)(e->icon % 4), (s16)(e->icon / 4));
        sprite_put(&sprite);

        /* the name plate, its shadow and its glow */
        sprite = g_font_sprite_default;
        sprite.id = e->name_id;
        sprite.x = (f32)x;
        sprite.y = (f32)(y + dy);
        sprite.z = 80.0f;
        sprite.flags = 10;
        if (cursor != e->item) {
            sprite.color = dim_white;
        }
        sprite_put(&sprite);
        sprite = g_font_sprite_default;
        sprite.id = e->name_id;
        sprite.x = (f32)(x + 3);
        sprite.y = (f32)(y + dy + 3);
        sprite.z = 80.1f;
        sprite.color = (GXColor){0x00, 0x00, 0x00, 0x00};
        sprite.alpha = 0.4f;
        sprite.flags = 10;
        sprite_put(&sprite);
        sprite = g_font_sprite_default;
        sprite.id = e->glow_id;
        sprite.x = (f32)x;
        sprite.y = (f32)(y + dy);
        sprite.color = (GXColor){0x00, 0xF0, 0xF0, 0xFF};
        sprite.alpha = 0.5f;
        sprite.z = 83.0f;
        sprite.flags = 10;
        if (cursor != e->item) {
            sprite.color = dim_cyan;
        }
        sprite_put(&sprite);

        /* the name as text on a Japanese screen */
        if (dy != 0) {
            text = 2;
            font_print_reset();
            font_print_set_shadow();
            font_print_add_flags(FONT_PRINT_FLAG_KERN);
            font_print_set_style(2);
            font_print_set_align(9);
            font_print_set_scale(0.5f, 0.5f);
            font_print_set_pos((f32)x, (f32)(y + 0x19));
            font_print_set_z(83.0f);
            switch (e->item) {
                case 0:
                    text = 1;
                    break;
                case 1:
                    text = 2;
                    break;
                case 2:
                    text = 3;
                    break;
                case 3:
                    text = 4;
                    break;
                case 4:
                    text = 5;
                    break;
                case 5:
                    text = 6;
                    break;
                case 6:
                    text = 7;
                    break;
                case 7:
                    text = 8;
                    break;
                case 8:
                    text = 9;
                    break;
                case 11:
                    text = 12;
                    break;
            }
            if (cursor != e->item) {
                font_print_set_color(dim_white);
            }
            font_printf(s_mode_menu_texts[text][g_language]);
        }

        /* the bar behind the item */
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_COM, 0x12);
        sprite.x = (f32)x;
        sprite.y = (f32)y;
        sprite.z = 85.0f;
        sprite.flags = 10;
        sprite.alpha = 0.64705884f;
        if (cursor == e->item) {
            if (g_race_setup.mode != RACE_SETUP_MODE_NONE) {
                sprite.color.r = 0x50;
                sprite.color.g = 0xA0;
                sprite.color.b = 0xA0;
                sprite.scale_x = sprite.scale_x * (172.0f / (f32)bitmap_get_width(BITMAP_ID(BITMAP_CTGR_COM, 0x12)));
                sprite.scale_y = sprite.scale_y * (84.0f / (f32)bitmap_get_height(sprite.id));
                sprite_put(&sprite);
            } else {
                sprite.color.r = (u8)(s32)(40.0f + 40.0f * mathutil_sin(sel_pulse_angle()));
                sprite.color.g = (u8)(s32)(80.0f + 80.0f * mathutil_sin(sel_pulse_angle()));
                sprite.color.b = (u8)(s32)(80.0f + 80.0f * mathutil_sin(sel_pulse_angle()));
                sprite.scale_x = sprite.scale_x * (172.0f / (f32)bitmap_get_width(sprite.id));
                sprite.scale_y = sprite.scale_y * (84.0f / (f32)bitmap_get_height(sprite.id));
                sprite.flags = 10;
                sprite_put(&sprite);
            }
        } else {
            sprite.color.r = 0;
            sprite.color.g = 0;
            sprite.color.b = 0;
            sprite.scale_x = sprite.scale_x * (172.0f / (f32)bitmap_get_width(BITMAP_ID(BITMAP_CTGR_COM, 0x12)));
            sprite.scale_y = sprite.scale_y * (84.0f / (f32)bitmap_get_height(sprite.id));
            sprite_put(&sprite);
        }
    }
}

/* The four corners of a selection cursor around (x, y), (dx, dy) from it, each drawn twice (the outline
 * BITMAP_ID(BITMAP_CTGR_SELGF, 0x2B) and the magenta fill 0x2C), mirrored by the flags. */
/* @orig sel 0x00014C84 */
void sel_cursor_corners_disp(s32 x, s32 y, s32 dx, s32 dy, f32 alpha) {
    FontSprite sprite;
    s32 left;
    s32 top;
    s32 right;
    s32 bottom;

    sprite = g_font_sprite_default;
    left = x - dx;
    top = y - dy;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELGF, 0x2B);
    sprite.alpha = alpha;
    sprite.z = 0.1f;
    sprite.x = (f32)left;
    sprite.y = (f32)top;
    sprite.flags = 0xF;
    sprite_put(&sprite);
    right = x + dx;
    sprite.x = (f32)right;
    sprite.y = (f32)top;
    sprite.flags = SPRITE_FLAG_FLIP_U | 13;
    sprite_put(&sprite);
    bottom = y + dy;
    sprite.x = (f32)left;
    sprite.y = (f32)bottom;
    sprite.flags = SPRITE_FLAG_FLIP_V | 7;
    sprite_put(&sprite);
    sprite.x = (f32)right;
    sprite.y = (f32)bottom;
    sprite.flags = SPRITE_FLAG_FLIP_V | SPRITE_FLAG_FLIP_U | 5;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.flags = 10;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELGF, 0x2C);
    sprite.color = (GXColor){0xFF, 0x00, 0xFF, 0x00};
    sprite.alpha = alpha;
    sprite.z = 0.6f;
    sprite.x = (f32)left;
    sprite.y = (f32)top;
    sprite.flags = 0xF;
    sprite_put(&sprite);
    sprite.x = (f32)right;
    sprite.y = (f32)top;
    sprite.flags = SPRITE_FLAG_FLIP_U | 13;
    sprite_put(&sprite);
    sprite.x = (f32)left;
    sprite.y = (f32)bottom;
    sprite.flags = SPRITE_FLAG_FLIP_V | 7;
    sprite_put(&sprite);
    sprite.x = (f32)right;
    sprite.y = (f32)bottom;
    sprite.flags = SPRITE_FLAG_FLIP_V | SPRITE_FLAG_FLIP_U | 5;
    sprite_put(&sprite);
}

/* The cup menu (sel_course_disp, step 0): the name of the race kind and of the chosen cup in brackets, the
 * cups available (the AX cup and the diamond cup once unlocked) with their frames, the chosen one lit and
 * flashing for 15 frames when its player decided (RACE_SETUP_EVENT_CUP), a mark per cleared class, and the two bands
 * across the screen. */
/* @orig sel 0x00014FDC */
void sel_cup_list_disp(RaceSetup* setup) {
    static const s16 kind_texts[12] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    static const s16 cup_texts[11] = {23, 24, 25, 26, 27, 28, 29, 30, 31, 33, 34};
    static const u32 cup_ids[5] = {
        BITMAP_ID(BITMAP_CTGR_SELGF, 0x02), BITMAP_ID(BITMAP_CTGR_SELGF, 0x03), BITMAP_ID(BITMAP_CTGR_SELGF, 0x04),
        BITMAP_ID(BITMAP_CTGR_SELGF, 0x05), BITMAP_ID(BITMAP_CTGR_SELGF, 0x06),
    };
    /* the x of each cup by the number of cups */
    static const s16 cup_x[6][5] = {
        {0, 0, 0, 0, 0},           {320, 0, 0, 0, 0},         {160, 480, 0, 0, 0},
        {130, 320, 510, 0, 0},     {98, 246, 394, 542, 542},  {80, 200, 320, 440, 560},
    };
    /* the width of the cup frames by the number of cups */
    static const s16 frame_w[6] = {0, 0, 0, 176, 142, 116};
    static const s32 mark_dx[4] = {-33, -11, 11, 33};
    s32 order[5] = {0, 1, 2, 3, 4};
    char name[256];
    FontSprite sprite;
    GXColor color;
    GXColor add;
    const char* title;
    f32 t;
    s32 lang;
    s32 cup;
    s32 kind;
    s32 elapsed;
    s32 ax;
    s32 diamond;
    s32 count;
    s32 width;
    s32 flash;
    s32 cleared;
    s32 i;
    s32 d;
    u32 x;
    s16 k;
    u8 port;

    lang = (g_language == LANGUAGE_JAPANESE) ? 0 : g_language;
    if (setup->cup < 0) {
        cup = 0;
    } else if (setup->cup > 5) {
        cup = 5;
    } else {
        cup = setup->cup;
    }
    if (setup->mode < 0) {
        kind = 0;
    } else if (setup->mode > RACE_SETUP_MODE_ONE_COURSE) {
        kind = 11;
    } else {
        kind = setup->mode;
    }
    elapsed = g_frame_counter - setup->player_frame[setup->main_port];
    ax = progress_is_ax_cup_available(g_race_setup.mode == RACE_SETUP_MODE_GRAND_PRIX);
    diamond = progress_is_diamond_cup_unlocked();
    if (ax != 0) {
        if (diamond != 0) {
            count = 5;
        } else {
            count = 4;
            order[3] = 4;
        }
    } else if (diamond != 0) {
        count = 4;
    } else {
        count = 3;
    }

    /* the race kind (or "RECORDS") in brackets */
    if (g_race_setup.flags & RACE_SETUP_FLAG_RECORDS) {
        title = sel_text(26, (s16)lang);
    } else {
        title = s_mode_menu_texts[kind_texts[kind]][lang];
    }
    font_print_reset();
    font_print_set_font(8);
    font_print_set_vertex_func((void*)sprite_vtx_outline);
    font_print_set_vertex_param(0.0f);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_space_scale(0.5f);
    font_print_set_gap(2.0f, 0.0f);
    font_print_set_scale(0.6666667f, 0.6666667f);
    font_print_set_pos(320.0f, 120.0f);
    font_print_set_uppercase();
    font_print_set_align(9);
    font_print(title);
    width = (s32)font_get_text_width(title);
    font_print_set_scale(1.0f, 1.0f);
    width = width / 2;
    font_print_set_pos(320.0f - (f32)width, 120.0f);
    font_print_set_align(10);
    font_print("[");
    font_print_set_pos(320.0f + (f32)width, 120.0f);
    font_print_set_align(8);
    font_print("]");

    /* the chosen cup in brackets */
    sprintf(name, "%s", s_mode_menu_texts[cup_texts[cup]][lang]);
    font_print_reset();
    font_print_set_font(8);
    font_print_set_vertex_func((void*)sprite_vtx_outline);
    font_print_set_vertex_param(0.0f);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_space_scale(0.5f);
    font_print_set_gap(2.0f, 0.0f);
    font_print_set_scale(1.0f, 1.0f);
    font_print_set_pos(320.0f, 349.0f);
    font_print_set_uppercase();
    font_print_set_align(9);
    font_print(name);
    width = (s32)font_get_text_width(s_mode_menu_texts[cup_texts[cup]][lang]);
    font_print_set_scale(1.3333334f, 1.3333334f);
    width = width / 2;
    font_print_set_pos(320.0f - (f32)width, 349.0f);
    font_print_set_align(10);
    font_print("[");
    font_print_set_pos(320.0f + (f32)width, 349.0f);
    font_print_set_align(8);
    font_print("]");

    /* the cups */
    for (i = 0; i < count; i++) {
        color = (GXColor){0xA0, 0xA0, 0xA0, 0x00};
        add = (GXColor){0x00, 0x00, 0x00, 0x00};
        x = (u16)cup_x[(u8)count][order[i]];
        if (cup - 1 == order[i]) {
            flash = 0;
            t = (f32)elapsed / 15.0f;
            if (t >= 1.0f) {
                t = 1.0f;
            }
            port = setup->main_port;
            color.b = color.g = color.r = (u8)(s32)(160.0f + 95.0f * t);
            if (setup->event[port] == RACE_SETUP_EVENT_CUP && setup->event_arg[port] != 0) {
                flash = 1;
            }
            if (flash != 0) {
                d = g_frame_counter - setup->event_frame[port];
                if (d < 15) {
                    add.b = add.g = add.r =
                        (u8)(s32)(128.0f * mathutil_sin((s16)(s32)(65536.0f * (f32)(d % 30) / 30.0f)));
                }
            }
            sel_disp_cup_glow((u8)cup, (s32)x, 0xF7, 0x2D, 1.0f);
        }
        sprite = g_font_sprite_default;
        sprite.id = cup_ids[order[i]];
        sprite.y = 247.0f;
        sprite.x = (f32)(s32)x;
        sprite.z = 50.0f;
        sprite.flags = 10;
        sprite.color = color;
        sprite.color_add = add;
        sprite_put(&sprite);
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SELGF, 0x09);
        sprite.x = (f32)(s32)x;
        sprite.y = 243.0f;
        sprite.z = 60.0f;
        sprite.flags = 10;
        sprite.color = color;
        sprite.color_add = add;
        sprite_put_frame(&sprite, (f32)(u16)frame_w[(u8)count], 92.0f, 32.0f, 28.0f);

        /* the marks of the cleared classes: a class counts as cleared if it or a higher one is */
        cleared = 0;
        for (k = 3; k >= 0; k--) {
            if (progress_is_cup_cleared((u8)k, (u8)order[i])) {
                cleared = 1;
            }
            if (cleared != 0) {
                sprite_grid_set(0, 0, 0x16, 0x18, 4, 1);
                sprite = g_font_sprite_default;
                sprite.id = BITMAP_ID(BITMAP_CTGR_SELGF, 0x07);
                sprite_set_grid_cell(&sprite, BITMAP_ID(BITMAP_CTGR_SELGF, 0x07), (s16)(k % 4), 1);
                sprite.y = 175.0f;
                sprite.z = 61.0f;
                sprite.x = (f32)(s32)(x + mark_dx[k]);
                sprite.flags = 10;
                sprite_put(&sprite);
            }
        }
    }

    /* the bands */
    if (prog_is_wide_screen()) {
        sprite_push_wide();
        sprite_clear_wide();
    }
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_COM, 0x12);
    sprite.x = 0.0f;
    sprite.y = 160.0f;
    sprite.z = 90.0f;
    sprite.alpha = 0.4f;
    sprite.flags = 13;
    sprite.scale_x = sprite.scale_x * (640.0f / (f32)bitmap_get_width(BITMAP_ID(BITMAP_CTGR_COM, 0x12)));
    sprite_put(&sprite);
    sprite.flags = 5;
    sprite.y = 320.0f;
    sprite_put(&sprite);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELGF, 0x11);
    sprite.x = 320.0f;
    sprite.y = 240.0f;
    sprite.z = 95.0f;
    sprite.scale_x = sprite.scale_x * (640.0f / (f32)bitmap_get_width(BITMAP_ID(BITMAP_CTGR_SELGF, 0x11)));
    sprite.scale_y = sprite.scale_y * (160.0f / (f32)bitmap_get_height(sprite.id));
    sprite.flags = 10;
    sprite_put(&sprite);
    if (prog_is_wide_screen()) {
        sprite_pop_wide();
    }
}

/* The course menu (sel_course_disp, step 1): the venue data of the chosen course (sel_static_disp), the five
 * courses of the cup (six in the AX cup once its last course is unlocked) as venue pictures with their
 * frames, the chosen one lit by s_course_timer_a, and the cursor corners around it (steady once its player
 * decided, RACE_SETUP_EVENT_COURSE). */
/* @orig sel 0x00015B20 */
void sel_course_list_disp(RaceSetup* setup, s32 may_cancel) {
    FontSprite sprite;
    GXColor color;
    GXColor lit_color;
    f32 fade;
    f32 alpha;
    s32 ax;
    s32 lit;
    s32 x0;
    s32 x;
    s32 i;
    u32 t;
    s16 course;
    s16 cup;
    s16 index;
    u8 count;
    u8 venue;
    u8 port;

    fade = 0.0f;
    index = 0;
    ax = 0;
    /* Course list 5 (the AX cup) shows six courses once its last course is unlocked
     * (progress_is_ax_course_unlocked(0)), else five. */
    if (g_race_setup.cup == 5 && progress_is_ax_course_unlocked(0)) {
        ax = 1;
    }
    ax = ax != 0;
    count = (u8)(ax + 5);
    /* Course list 0 is empty: the emblems of list 1 are drawn and every slot shows the chosen course, the cursor on
     * the first. Else the list and place of the chosen course. */
    if (g_race_setup.cup == 0) {
        cup = 1;
        index = 0;
    } else {
        sel_cup_find_course(setup->course, &cup, &index);
    }
    sel_disp_course_preview((u8)setup->course, 0, 0);
    /* Only while the memory card is idle: the cup emblems, the course name, the alternative-music mark
     * (sel_disp_bgm_alt) and the course row. */
    if (memcard_get_busy() == 0) {
        sel_disp_cup_emblems(cup, 0x44, 0x78);
        sel_disp_course_name(setup->course);
        sel_disp_bgm_alt((u8)setup->course);
        x0 = 0x4D;
        /* Six courses need a narrower start so the row fits. */
        if (ax != 0) {
            x0 = 0x24;
        }
        if (ax != 0) {
            sel_disp_course_list_frame(x0, 0x15C);
        } else {
            sel_disp_course_frame(x0, 0x15C);
        }
        x = x0 + 0x4D;
        for (i = 0; i < count; i++) {
            lit = 0;
            /* A decided course flashes: s_course_timer_a runs from 20 down to 1, the course brightens over 5 frames,
             * then fades to a faint glow. */
            if (i == index && s_course_timer_a != 0) {
                t = s_course_timer_a;
                if (t > 15) {
                    fade = (f32)(s32)(20 - t) / 5.0f;
                } else if (t != 0) {
                    fade = (f32)t / 15.0f;
                }
                lit = 1;
                color = (GXColor){0x00, 0x00, 0x00, 0x00};
                color.r = (u8)(s32)(255.0f * fade);
                color.g = (u8)(s32)(255.0f * fade);
                color.b = (u8)(s32)(255.0f * fade);
                color.a = (u8)(s32)(255.0f * fade);
                lit_color = color;
            }
            /* The course of this slot (list 0: the chosen course). */
            course = sel_cup_get_course(cup, (s16)i);
            if (g_race_setup.cup == 0) {
                course = g_race_setup.course;
            }
            /* The venue picture of the course (the grid cell of its venue group), or picture 0x30 for a locked
             * course. */
            venue = g_bg_venue_group[g_course_venue[course]];
            sprite = g_font_sprite_default;
            if (sel_course_is_unlocked(course)) {
                sprite.id = BITMAP_ID(BITMAP_CTGR_SELGF, 0x00);
                sprite_grid_set(0, 0, 0x48, 0x48, 7, 2);
                sprite_set_grid_cell(&sprite, sprite.id, (s16)((venue - 1) % 7), (s16)((venue - 1) / 7));
            } else {
                sprite.id = BITMAP_ID(BITMAP_CTGR_SELGF, 0x30);
            }
            /* Draw it, then pictures 0x0E and 0x2F at the same place; all three are lit together. */
            sprite.y = 366.0f;
            sprite.z = 60.0f;
            sprite.x = (f32)x;
            sprite.flags = 10;
            if (lit != 0) {
                sprite.color_add = lit_color;
            }
            sprite_put(&sprite);
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SELGF, 0x0E);
            sprite.y = 366.0f;
            sprite.x = (f32)x;
            sprite.z = 50.0f;
            sprite.flags = 10;
            if (lit != 0) {
                sprite.color_add = lit_color;
            }
            sprite_put(&sprite);
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SELGF, 0x2F);
            sprite.y = 366.0f;
            sprite.x = (f32)x;
            sprite.z = 40.0f;
            sprite.flags = 10;
            if (lit != 0) {
                sprite.color_add = lit_color;
            }
            sprite_put(&sprite);
            x += 0x52;
        }
        /* The cursor corners around the chosen course: steady once the main player decided it
         * (RACE_SETUP_EVENT_COURSE), else pulsing. */
        if (index != -1) {
            port = setup->main_port;
            x = x0 + index * 0x52 + 0x4D;
            if (setup->event[port] == RACE_SETUP_EVENT_COURSE && setup->event_arg[port] != 0) {
                alpha = 1.0f;
            } else {
                alpha = (f32)(0.75 + 0.25 * mathutil_sin((s16)(s32)(65536.0f * (f32)((u32)g_frame_counter % 60) /
                                                                     60.0f)));
            }
            sel_cursor_corners_disp(x, 0x16E, 8, 9, alpha);
        }
        if (index != -1) {
            sel_disp_course_difficulty(setup->course);
        }
    }
    /* Draw the side arrows and, when cancellable, the course preview. */
    sel_side_arrows_disp(setup, 0xE8);
    if (may_cancel != 0) {
        sel_course_preview_disp(setup, 0);
    }
}

/* Whether a course may be shown with its venue picture: the courses of the AX cup (0x1F..0x24) only once
 * unlocked, every other course always. */
/* @orig sel 0x000160BC */
s32 sel_course_is_unlocked(s16 course) {
    switch (course) {
        case 0x24:
            return progress_is_ax_course_unlocked(0);
        case 0x1F:
            return progress_is_ax_course_unlocked(1);
        case 0x20:
            return progress_is_ax_course_unlocked(2);
        case 0x21:
            return progress_is_ax_course_unlocked(3);
        case 0x22:
            return progress_is_ax_course_unlocked(4);
        case 0x23:
            return progress_is_ax_course_unlocked(5);
        default:
            return 1;
    }
}

/* The course menu of the arcade mode (sel_course_disp): the banner of the venue with its name, the course
 * name and the difficulty stars on a panel that slides in (s_course_timer_b) and darkens once a course
 * was chosen (s_course_wait); the best time of the course (and in the race kind 10 the time to beat when
 * the arcade record is slower or empty), the number of racers, the ghost or time attack menus, the bar of
 * the six courses with their scale, the class names, the six course pictures (the chosen one lit) and the
 * cursor corners. */
/* @orig sel 0x0001615C */
void sel_course_ax_disp(RaceSetup* setup, s32 may_cancel) {
    static const s16 bar_widths[7] = {44, 20, 20, 20, 20, 20, 44};
    /* port: the original reads one entry past its 6 steps (the first width, 44) in the last iteration of the
     * bar loop, where the sum is no longer used */
    static const s16 bar_steps[7] = {96, 82, 82, 82, 82, 96, 44};
    static const s32 tick_widths[7] = {8, 148, 8, 154, 8, 148, 8};
    RankingEntry best;
    RankingEntry speed;
    RankingEntry lap;
    AxRecord record;
    FontSprite sprite;
    GXColor shade;
    GXColor color;
    GXColor lit_color;
    f32 fade;
    f32 shade_f;
    f32 alpha;
    s32 x;
    s32 v;
    s32 show;
    s32 mine;
    s32 ref;
    s32 acc_x;
    s32 acc_u;
    s32 i;
    s32 cx;
    u32 ref_time;
    u32 t;
    u32 k;
    s16 cup;
    s16 index;
    s16 third;
    s16 m;
    u8 n;
    u8 port;

    fade = 0.0f;
    sel_cup_find_course(s_course_banner, &cup, &index);

    /* the banner of the venue */
    sprite = g_font_sprite_default;
    sprite.color = (GXColor){0xC8, 0xC8, 0xC8, 0x00};
    sprite.alpha = 0.8f;
    sprite.id = s_venue_banner_ids[g_bg_venue_group[g_course_venue[s_course_banner]]];
    sprite_draw(&sprite);

    /* the panel slides in, then darkens once a course was chosen */
    x = 0x26;
    shade = (GXColor){0x00, 0x00, 0x00, 0x00};
    if (g_race_setup.mode != RACE_SETUP_MODE_TIME_ATTACK && g_race_setup.mode != RACE_SETUP_MODE_AX_TIME_ATTACK &&
        s_course_timer_b != 0) {
        v = (60 - s_course_timer_b) * 2 + 0x26;
        x = (v > 0xA8) ? 0xA8 : v;
    }
    if (s_course_wait != 0) {
        shade_f = 255.0f - 8.0f * (f32)(180 - s_course_wait);
        if (!(shade_f >= 0.0f)) {
            shade_f = 0.0f;
        }
        shade.r = (u8)(s32)shade_f;
        shade.g = (u8)(s32)shade_f;
        shade.b = (u8)(s32)shade_f;
    }
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x27);
    sprite.x = (f32)x;
    sprite.y = 74.0f;
    sprite.color_add = shade;
    sprite.flags |= SPRITE_FLAG_IMMEDIATE;
    sprite_put_frame(&sprite, 304.0f, 208.0f, 24.0f, 32.0f);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x28);
    sprite.x = (f32)x;
    sprite.y = 130.0f;
    sprite.color_add = shade;
    sprite.flags |= SPRITE_FLAG_IMMEDIATE;
    sprite_put_frame(&sprite, 304.0f, (f32)bitmap_get_height(BITMAP_ID(BITMAP_CTGR_SELAF, 0x28)), 24.0f, 0.0f);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x28);
    sprite.x = (f32)x;
    sprite.y = 250.0f;
    sprite.color_add = shade;
    sprite.flags |= SPRITE_FLAG_IMMEDIATE;
    sprite_put_frame(&sprite, 304.0f, (f32)bitmap_get_height(BITMAP_ID(BITMAP_CTGR_SELAF, 0x28)), 24.0f, 0.0f);

    /* the venue, the course name and the difficulty */
    font_print_reset();
    font_print_set_font(8);
    font_print_set_vertex_func((void*)sprite_vtx_outline);
    font_print_set_vertex_param(0.0f);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_align(1);
    font_print_set_scale(0.9166667f, 0.9166667f);
    font_print_set_gap(2.0f, 0.0f);
    font_print_set_pos((f32)(x + 0x98), 86.0f);
    font_print_set_queue(0);
    font_print(g_bg_venue_names[g_course_venue[s_course_banner]]);
    font_print_reset();
    font_print_set_vertex_func((void*)sprite_vtx_outline);
    font_print_set_vertex_param(0.0f);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_align(1);
    font_print_set_gap(2.0f, 0.0f);
    font_print_set_scale(0.6666667f, 0.6666667f);
    font_print_set_pos((f32)(x + 0x98), 112.0f);
    font_print_set_queue(0);
    font_print(g_course_names[s_course_banner][g_language]);
    font_print_set_scale(0.75f, 0.75f);
    font_print_set_queue(0);
    font_print_set_pos((f32)(x + 0x6A), 256.0f);
    if (g_language == LANGUAGE_JAPANESE) {
        font_print(s_text_difficulty_jp);
    } else {
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_fit_width("Difficulty:", 100.0f);
    }
    for (n = 1; n <= index + 1; n++) {
        font_print_set_pos((f32)(x + n * 18 + 0x8A), 256.0f);
        font_print(s_text_star);
    }
    if (may_cancel != 0) {
        sel_course_preview_disp(setup, x);
    }

    /* the best time of the course */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAC, 0x28);
    sprite_set_sub_image(&sprite, sprite.id, 0, 0, (s16)bitmap_get_width(BITMAP_ID(BITMAP_CTGR_SELAC, 0x28)), 0xC);
    sprite.y = 139.0f;
    sprite.color = (GXColor){0x00, 0xFF, 0x00, 0xFF};
    sprite.x = (f32)(x + 10);
    sprite_draw(&sprite);
    ranking_get_course_records(s_course_banner, &best, &speed, &lap);
    font_print_reset();
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_font(0x24);
    font_print_set_queue(0);
    font_print_set_pos((f32)(x + 10), 151.0f);
    font_print_set_scale(0.72f, 0.72f);
    font_printf("%02d;%02d<%03d", (best.record.time >> 20) & 0xFF, (best.record.time >> 12) & 0xFF,
               best.record.time & 0xFFF);

    /* the race kind 10: the time to beat when the arcade record is empty or slower */
    if (g_race_setup.mode == RACE_SETUP_MODE_AX_TIME_ATTACK) {
        show = 0;
        ax_get_record((u8)index, &record);
        ref_time = g_ax_course_target_times[index];
        mine = record.seconds * 1000 + (record.minutes * 60000 + record.milliseconds);
        ref = (s32)((ref_time >> 12) & 0xFF) * 1000 + ((s32)((ref_time >> 20) & 0xFF) * 60000 + (s32)(ref_time & 0xFFF));
        if (record.runs == 0 || mine == 0x7FFFF) {
            show = 1;
        }
        if (mine > ref) {
            show = 1;
        }
        if (show != 0) {
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SELAC, 0x28);
            sprite_set_sub_image(&sprite, BITMAP_ID(BITMAP_CTGR_SELAC, 0x28), 0, 0x24, 0x58, 0xC);
            sprite.y = 220.0f;
            sprite.flags = 7;
            sprite.x = (f32)(x + 0x124);
            sprite.color = (GXColor){0x00, 0xFF, 0x00, 0xFF};
            sprite_draw(&sprite);
            font_print_reset();
            font_print_add_flags(FONT_PRINT_FLAG_KERN);
            font_print_set_align(2);
            font_print_set_font(0x24);
            font_print_set_queue(0);
            font_print_set_pos((f32)(x + 0x124), 231.0f);
            font_print_set_color((GXColor){0xFF, 0x96, 0x03, 0x00});
            font_printf("%02d;%02d<%03d", (g_ax_course_target_times[index] >> 20) & 0xFF,
                        (g_ax_course_target_times[index] >> 12) & 0xFF, g_ax_course_target_times[index] & 0xFFF);
        }
    }

    /* the number of racers */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAC, 0x28);
    sprite_set_sub_image(&sprite, BITMAP_ID(BITMAP_CTGR_SELAC, 0x28), 0x28, 0x48, 0x20, 0xC);
    sprite.y = 102.0f;
    sprite.flags = 7;
    sprite.x = (f32)(x + 0x125);
    sprite.color = (GXColor){0x00, 0xFF, 0x00, 0xFF};
    sprite_draw(&sprite);
    font_print_reset();
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_align(2);
    font_print_set_font(0x24);
    font_print_set_queue(0);
    font_print_set_pos((f32)(x + 0x120), 112.0f);
    font_print_set_color((GXColor){0xFF, 0xED, 0x00, 0x00});
    font_printf("%d", g_ax_course_laps[ax_course_index(s_course_banner)][0]);
    if (setup->mode == RACE_SETUP_MODE_AX_RACE) {
        sel_ax_sample_rows_disp();
    } else if (setup->mode == RACE_SETUP_MODE_AX_TIME_ATTACK) {
        sel_ax_ghost_menu_disp(setup->event[0] != RACE_SETUP_EVENT_COURSE);
        sel_ax_ghost_info_disp(setup, 0x15E, 0x92);
    }

    /* the bar of the six courses */
    acc_x = 0;
    acc_u = 0;
    for (k = 0; k < 7; k++) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x2B);
        sprite_set_sub_image(&sprite, sprite.id, (s16)acc_u, 0, (s16)bar_widths[k],
                             (s16)bitmap_get_height(BITMAP_ID(BITMAP_CTGR_SELAF, 0x2B)));
        sprite.flags = 10;
        sprite.x = (f32)(acc_x + 0x3A);
        sprite.y = 329.0f;
        sprite.z = 70.0f;
        sprite_put(&sprite);
        acc_x += (u16)bar_steps[k];
        acc_u += (u16)bar_widths[k];
    }

    /* its scale: two rows of ticks */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x10);
    sprite.x = 79.0f;
    sprite.y = 345.0f;
    sprite.z = 90.0f;
    for (k = 0; k < 7; k++) {
        sprite.scale_y = 4.0f;
        sprite.scale_x = (f32)tick_widths[k] * 0.125f;
        sprite_set_sub_image(&sprite, sprite.id, (s16)(k * 8), 0, 8, 8);
        if ((s32)k - 1 >= 0) {
            sprite.x = sprite.x + (f32)tick_widths[k - 1];
        }
        sprite_put(&sprite);
    }
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x10);
    sprite.x = 79.0f;
    sprite.y = 377.0f;
    sprite.z = 90.0f;
    for (k = 0; k < 7; k++) {
        sprite.scale_y = 1.0f;
        sprite.scale_x = (f32)tick_widths[k] * 0.125f;
        sprite_set_sub_image(&sprite, sprite.id, (s16)(k * 8), 8, 8, 0x18);
        if ((s32)k - 1 >= 0) {
            sprite.x = sprite.x + (f32)tick_widths[k - 1];
        }
        sprite_put(&sprite);
    }

    /* the class names (three cells of one sheet) with their shadows */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x2F);
    third = (s16)(bitmap_get_height(BITMAP_ID(BITMAP_CTGR_SELAF, 0x2F)) / 3);
    sprite_grid_set(0, 0, (s16)bitmap_get_width(sprite.id), third, 1, 3);
    sprite.flags = 10;
    cx = 0x9F;
    for (m = 0; m < 3; m++) {
        sprite.scale_x = 1.0f;
        sprite.scale_y = 1.0f;
        sprite_set_grid_cell(&sprite, sprite.id, 0, m);
        sprite.y = 389.0f;
        sprite.z = 85.0f;
        sprite.x = (f32)cx;
        sprite.color = (GXColor){0xFF, 0xFF, 0xFF, 0x00};
        sprite.flags = 10;
        sprite_put(&sprite);
        sprite.x = sprite.x + 2.0f;
        sprite.y = sprite.y + 2.0f;
        sprite.z = sprite.z + 2.0f;
        sprite.color = (GXColor){0x00, 0x00, 0x00, 0x00};
        sprite_put(&sprite);
        cx += 0xA1;
    }

    /* the six courses (the chosen one lit by s_course_timer_a) */
    cx = 0x71;
    for (i = 0; i < 6; i++) {
        s32 lit = 0;

        if (i == index && s_course_timer_a != 0) {
            t = s_course_timer_a;
            if (t > 15) {
                fade = (f32)(s32)(20 - t) / 5.0f;
            } else if (t != 0) {
                fade = (f32)t / 15.0f;
            }
            lit = 1;
            color = (GXColor){0x00, 0x00, 0x00, 0x00};
            color.r = (u8)(s32)(255.0f * fade);
            color.g = (u8)(s32)(255.0f * fade);
            color.b = (u8)(s32)(255.0f * fade);
            color.a = (u8)(s32)(255.0f * fade);
            lit_color = color;
        }
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x3B);
        sprite_grid_set(0, 0, 0x48, 0x48, 3, 2);
        sprite_set_grid_cell(&sprite, sprite.id, (s16)(i % 3), (s16)(i / 3));
        sprite.y = 329.0f;
        sprite.z = 60.0f;
        sprite.x = (f32)cx;
        sprite.flags = 10;
        if (lit != 0) {
            sprite.color_add = lit_color;
        }
        sprite_put(&sprite);
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x2A);
        sprite.y = 329.0f;
        sprite.x = (f32)cx;
        sprite.z = 50.0f;
        sprite.flags = 10;
        if (lit != 0) {
            sprite.color_add = lit_color;
        }
        sprite_put(&sprite);
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x38);
        sprite.y = 329.0f;
        sprite.x = (f32)cx;
        sprite.z = 40.0f;
        sprite.flags = 10;
        if (lit != 0) {
            sprite.color_add = lit_color;
        }
        sprite_put(&sprite);
        cx += 0x52;
    }

    /* the cursor corners around the chosen course (steady once its player decided, RACE_SETUP_EVENT_COURSE) */
    if (index == -1) {
        return;
    }
    port = setup->main_port;
    cx = index * 0x52;
    if (setup->event[port] == RACE_SETUP_EVENT_COURSE && setup->event_arg[port] != 0) {
        alpha = 1.0f;
    } else {
        alpha = (f32)(0.75 + 0.25 * mathutil_sin((s16)(s32)(65536.0f * (f32)((u32)g_frame_counter % 60) / 60.0f)));
    }
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x36);
    sprite.alpha = alpha;
    sprite.z = 0.1f;
    sprite.x = (f32)(cx + 0x69);
    sprite.y = 320.0f;
    sprite.flags = 0xF;
    sprite_put(&sprite);
    sprite.y = 320.0f;
    sprite.flags = SPRITE_FLAG_FLIP_U | 13;
    sprite.x = (f32)(cx + 0x79);
    sprite_put(&sprite);
    sprite.y = 338.0f;
    sprite.flags = SPRITE_FLAG_FLIP_V | 7;
    sprite.x = (f32)(cx + 0x69);
    sprite_put(&sprite);
    sprite.y = 338.0f;
    sprite.flags = SPRITE_FLAG_FLIP_V | SPRITE_FLAG_FLIP_U | 5;
    sprite.x = (f32)(cx + 0x79);
    sprite_put(&sprite);
    sprite = g_font_sprite_default;
    sprite.flags = 10;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x37);
    sprite.color = (GXColor){0xFF, 0x00, 0xFF, 0x00};
    sprite.alpha = alpha;
    sprite.z = 0.6f;
    sprite.x = (f32)(cx + 0x69);
    sprite.y = 320.0f;
    sprite.flags = 0xF;
    sprite_put(&sprite);
    sprite.y = 320.0f;
    sprite.flags = SPRITE_FLAG_FLIP_U | 13;
    sprite.x = (f32)(cx + 0x79);
    sprite_put(&sprite);
    sprite.y = 338.0f;
    sprite.flags = SPRITE_FLAG_FLIP_V | 7;
    sprite.x = (f32)(cx + 0x69);
    sprite_put(&sprite);
    sprite.y = 338.0f;
    sprite.flags = SPRITE_FLAG_FLIP_V | SPRITE_FLAG_FLIP_U | 5;
    sprite.x = (f32)(cx + 0x79);
    sprite_put(&sprite);
}

/* The preview of the chosen course on the course menu (only for courses that exist, s_course_exists): a
 * screen effect (main_rel 0x7B558) in the panel at x in the arcade mode (shown once a course was decided),
 * else a 80 % window from 10 % of the screen width. */
/* @orig sel 0x000175F0 */
void sel_course_preview_disp(RaceSetup* setup, s32 x) {
    u32 height;
    u32 width;
    u32 left;

    if (s_course_exists[setup->course] == 0) {
        return;
    }
    if (setup->flags & RACE_SETUP_FLAG_AX) {
        stage_draw_sel(1, s_course_wait == 0, x + 6, 0x81, 0x124, 0x68, 1.0f);
    } else {
        height = (u32)(0.8f * (f32)video_get_xfb_height());
        width = (u32)(0.8f * (f32)video_get_fb_width());
        left = (u32)(0.1f * (f32)video_get_fb_width());
        stage_draw_sel(1, 1, left, 0, width, height, 1.3f);
    }
}

/* Four sample rows of the ghost list (sel_ax_entry_row_disp) with made-up data and the name "Antonio Bababa"; used
 * by the arcade course menu of the race kind 9 once the panel has slid in. */
/* @orig sel 0x0001772C */
void sel_ax_sample_rows_disp(void) {
    SelEntryRow row;
    s32 i;

    if (s_course_timer_b != 0) {
        return;
    }
    /* port: the original leaves the fields it does not set uninitialised */
    memset(&row, 0, sizeof(row));
    for (i = 0; i < 4; i++) {
        row.slot = i;
        row.port = i;
        row.name[0x10] = 0;
        row.unk_22 = 999;
        row.plays[0] = 999;
        row.has_card = (i % 2) == 0;
        row.entered = (i % 3) == 0;
        row.best[0] = 30;
        sprintf(row.name, s_text_sample_name);
        sel_ax_entry_row_disp(&row);
    }
}

/* The ghost menu of the arcade time attack (RaceSetup.ax_ghost, RACE_SETUP_AX_GHOST_*): the
 * frame, the four items with the chosen one highlighted (pulsing while `active`), and the description of
 * the chosen item. */
/* @orig sel 0x00017814 */
void sel_ax_ghost_menu_disp(s32 active) {
    static const s16 texts[6] = {11, 12, 13, 14, -1, 15};
    FontSprite sprite;
    const char* text;
    s32 x;
    s32 k;
    s16 choice;
    s16 h;
    s16 w;

    /* The frame and a dark see-through band in it. */
    choice = g_race_setup.ax_ghost;
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x29);
    sprite.x = 350.0f;
    sprite.y = 74.0f;
    sprite.z = 50.0f;
    sprite_put_frame(&sprite, 252.0f, (f32)bitmap_get_height(BITMAP_ID(BITMAP_CTGR_SELAF, 0x29)), 24.0f, 8.0f);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_COM, 0x12);
    sprite.x = (f32)((bitmap_get_width(BITMAP_ID(BITMAP_CTGR_SELAF, 0x29)) >> 1) + 0x15E);
    sprite.z = 55.0f;
    sprite.y = (f32)((bitmap_get_height(BITMAP_ID(BITMAP_CTGR_SELAF, 0x29)) >> 1) + 0x4A);
    sprite.scale_x = sprite.scale_x * (244.0f / (f32)bitmap_get_width(BITMAP_ID(BITMAP_CTGR_COM, 0x12)));
    sprite.color = (GXColor){0x00, 0x00, 0x00, 0x00};
    sprite.alpha = 0.5f;
    sprite.flags = 10;
    /* the original scales the height by the image's width as well */
    sprite.scale_y = sprite.scale_y * (60.0f / (f32)bitmap_get_width(BITMAP_ID(BITMAP_CTGR_COM, 0x12)));
    sprite_put(&sprite);
    font_print_reset();
    font_print_set_align(9);
    font_print_set_scale(0.5833333f, 0.5833333f);
    x = 0x181;
    /* The four items (choice 5 is shown on the fourth with its own picture); the chosen one gets a magenta
     * highlight. */
    for (k = 0; k < 4; k++) {
        sprite = g_font_sprite_default;
        if (k == 3 && choice == 5) {
            sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x40);
        } else {
            sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x3F);
            h = (s16)(bitmap_get_height(sprite.id) >> 2);
            w = (s16)bitmap_get_width(sprite.id);
            sprite_set_sub_image(&sprite, sprite.id, 0, (s16)((k * bitmap_get_height(sprite.id)) / 4), w, h);
        }
        sprite.y = 98.0f;
        sprite.z = 40.0f;
        sprite.x = (f32)x;
        sprite.flags = 10;
        sprite_put(&sprite);
        if (k == choice || (k == 3 && choice == 5)) {
            sprite = g_font_sprite_default;
            sprite.y = 98.0f;
            sprite.id = BITMAP_ID(BITMAP_CTGR_COM, 0x12);
            sprite.x = (f32)x;
            sprite.z = 52.0f;
            sprite.flags = 10;
            sprite.scale_x = sprite.scale_x * (62.0f / (f32)bitmap_get_width(BITMAP_ID(BITMAP_CTGR_COM, 0x12)));
            sprite.color = (GXColor){0xFF, 0x00, 0xFF, 0x00};
            sprite.scale_y = sprite.scale_y * (38.0f / (f32)bitmap_get_width(BITMAP_ID(BITMAP_CTGR_COM, 0x12)));
            /* Pulse the highlight while the menu is active; otherwise keep it steady. */
            if (active != 0) {
                sprite.alpha =
                    0.5f *
                    (1.0f + mathutil_sin((s16)(s32)(65536.0f * (f32)((u32)g_frame_counter % 60) / 60.0f))) *
                    0.5f;
            } else {
                sprite.alpha = 0.5f;
            }
            sprite_put(&sprite);
        }
        x += 60;
    }
    /* Print the description of the chosen item. */
    if (g_language == LANGUAGE_JAPANESE) {
        font_print_set_pos((f32)((bitmap_get_width(BITMAP_ID(BITMAP_CTGR_SELAF, 0x29)) >> 1) + 0x15E), 120.0f);
        font_print_set_align(1);
        text = sel_text(texts[g_race_setup.ax_ghost], (s16)g_language);
        font_printf_fit_width(text, (f32)(bitmap_get_width(BITMAP_ID(BITMAP_CTGR_SELAF, 0x29)) - 0x1A));
    } else {
        font_print_reset();
        font_print_set_pos((f32)((bitmap_get_width(BITMAP_ID(BITMAP_CTGR_SELAF, 0x29)) >> 1) + 0x15E), 120.0f);
        font_print_set_align(1);
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_space_scale(0.5f);
        font_print_set_style(2);
        font_print_set_scale(0.47058824f, 0.61960787f);
        font_printf(sel_text(texts[g_race_setup.ax_ghost], (s16)g_language));
    }
}

/* The record of an arcade ghost (race kind 9 / 10) at (x, y): "NO DATA" for an empty record, else the
 * panel with the pilot name, the emblem, the class, the number of runs, the course time with its machine,
 * a number, a machine icon and a second time with its machine. */
/* @orig sel 0x00017E44 */
void sel_ax_ghost_info_disp(RaceSetup* setup, s32 x, s32 y) {
    FontSprite sprite;
    AxRecord record;
    s16 cup;
    s16 index;
    u8 machine;

    if (setup->mode == RACE_SETUP_MODE_AX_RACE && s_course_wait != 0) {
        return;
    }
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_COM, 0x0C);
    sprite.x = (f32)x;
    sprite.y = (f32)y;
    sprite.z = 50.0f;
    sel_cup_find_course(s_course_banner, &cup, &index);
    ax_get_record((u8)(index + (cup - 6) * 6), &record);
    if (record.runs == 0 || (record.minutes == 8 && record.seconds == 0x2C && record.milliseconds == 0x11F)) {
        sprite_put_frame(&sprite, 256.0f, 136.0f, 8.0f, 8.0f);
        font_print_reset();
        font_print_set_font(5);
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_vertex_func((void*)sprite_vtx_slant);
        font_print_set_vertex_param(5.0f);
        font_print_set_align(9);
        font_print_set_pos((f32)(x + 0x7C), (f32)(y + 0x44));
        font_printf(s_text_no_data);
        return;
    }

    /* the name plate and the name */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAC, 0x14);
    sprite.flags = 10;
    sprite.u0 = 0.0f;
    sprite.u1 = 0.5f;
    sprite.v0 = 0.0f;
    sprite.v1 = 0.5f;
    sprite.x = (f32)(x + 0x11);
    sprite.y = (f32)(y + 0xB);
    sprite.scale_x = 0.4f;
    sprite.scale_y = 0.3f;
    sprite.z = 0.09f;
    sprite_put(&sprite);
    font_print_reset();
    font_print_set_align(8);
    font_print_set_scale(0.45833334f, 0.5f);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_z(0.09f);
    font_print_set_pos((f32)(x + 0x20), (f32)(y + 0xB));
    font_print_fit_width(s_text_sample_ghost_name, 72.0f);

    /* the emblem and the class */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_RANK, 0x00);
    sprite.x = (f32)(x + 0x74);
    sprite.y = (f32)(y + 0xB);
    sprite.z = 9.0f;
    sprite.flags = 10;
    sprite.scale_x = sprite.scale_x * 0.8f;
    sprite.scale_y = sprite.scale_y * 0.8f;
    sprite_put_cell20(&sprite, 0);
    font_print_set_align(10);
    font_print_set_pos((f32)(x + 0xF0), (f32)(y + 0xB));
    font_print_fit_width(s_text_sample_class, 112.0f);

    /* the number of runs */
    font_print_set_align(8);
    font_print_set_pos((f32)(x + 0x20), (f32)(y + 0x18));
    if (g_language == LANGUAGE_JAPANESE) {
        font_printf(s_fmt_runs_jp, record.runs);
    } else {
        font_print_set_space_scale(0.5f);
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_printf("Participating %d Time%s", record.runs, record.runs >= 2 ? "s" : "");
    }

    /* the course time */
    font_print_reset();
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_align(0);
    font_print_set_font(0x24);
    font_print_set_z(0.09f);
    sel_disp_ax_record(x, y, BITMAP_ID(BITMAP_CTGR_SELAF, 0x3C), 0);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAC, 0x28);
    sprite.flags = 5;
    sprite.u0 = 0.0f;
    sprite.u1 = 1.0f;
    sprite.v0 = 0.625f;
    sprite.v1 = 0.75f;
    sprite.x = (f32)(x + 0x3E);
    sprite.y = (f32)(y + 0x58);
    sprite.scale_x = 1.0f;
    sprite.scale_y = 0.125f;
    sprite.z = 0.09f;
    sprite.color = (GXColor){0x00, 0xFF, 0x00, 0xFF};
    sprite_put(&sprite);
    font_print_reset();
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_align(0);
    font_print_set_font(0x24);
    font_print_set_z(0.09f);
    font_print_set_scale(0.72f, 0.72f);
    font_print_set_pos((f32)(x + 0x68), (f32)(y + 0x62));
    font_printf("%d", record.unk_0A);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAC, 0x28);
    sprite.flags = 5;
    sprite.u0 = 0.0f;
    sprite.u1 = 1.0f;
    sprite.v0 = 0.875f;
    sprite.v1 = 1.0f;
    sprite.x = (f32)(x + 0x9A);
    sprite.y = (f32)(y + 0x63);
    sprite.scale_x = 1.0f;
    sprite.scale_y = 0.125f;
    sprite.z = 0.09f;
    sprite_put(&sprite);

    /* a machine icon (record byte 0x0F) at x + 0x1A: a cell of the 6 x 7 machine icon sheet */
    machine = record.unk_0F;
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAC, 0x2D);
    if (machine < SEL_MACHINE_NUM) {
        sprite.flags = 10;
        sprite.u0 = 0.16666667f * (f32)(machine % 6);
        sprite.u1 = 0.16666667f * (f32)(machine % 6 + 1);
        sprite.v0 = 0.14285715f * (f32)(machine / 6);
        sprite.v1 = 0.14285715f * (f32)(machine / 6 + 1);
    } else {
        sprite.flags = 10;
        sprite.u0 = 0.8333334f;
        sprite.u1 = 1.0f;
        sprite.v0 = 0.8571429f;
        sprite.v1 = 1.0f;
    }
    sprite.x = (f32)(x + 0x1A);
    sprite.y = (f32)(y + 0x6F);
    sprite.scale_x = 0.10000001f;
    sprite.scale_y = 0.085714296f;
    sprite.z = 0.09f;
    sprite_put(&sprite);

    /* the second time (second_time_minutes, second_time_seconds, second_time_milliseconds) */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAC, 0x28);
    sprite.flags = 5;
    sprite.u0 = 0.0f;
    sprite.u1 = 1.0f;
    sprite.v0 = 0.75f;
    sprite.v1 = 0.875f;
    sprite.x = (f32)(x + 0x3E);
    sprite.y = (f32)(y + 0x70);
    sprite.scale_x = 1.0f;
    sprite.scale_y = 0.125f;
    sprite.z = 0.09f;
    sprite.color = (GXColor){0x00, 0xFF, 0x00, 0xFF};
    sprite_put(&sprite);
    font_print_set_scale(0.72f, 0.72f);
    font_print_set_pos((f32)(x + 0x5F), (f32)(y + 0x7A));
    font_printf("%02d;%02d<%03d", record.second_time_minutes, record.second_time_seconds,
                record.second_time_milliseconds);

    /* the second time's machine (second_time_machine) */
    machine = record.second_time_machine;
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAC, 0x2D);
    if (machine < SEL_MACHINE_NUM) {
        sprite.flags = 10;
        sprite.u0 = 0.16666667f * (f32)(machine % 6);
        sprite.u1 = 0.16666667f * (f32)(machine % 6 + 1);
        sprite.v0 = 0.14285715f * (f32)(machine / 6);
        sprite.v1 = 0.14285715f * (f32)(machine / 6 + 1);
    } else {
        sprite.flags = 10;
        sprite.u0 = 0.8333334f;
        sprite.u1 = 1.0f;
        sprite.v0 = 0.8571429f;
        sprite.v1 = 1.0f;
    }
    sprite.x = (f32)(x + 0xE2);
    sprite.y = (f32)(y + 0x6F);
    sprite.scale_x = 0.10000001f;
    sprite.scale_y = 0.085714296f;
    sprite.z = 0.09f;
    sprite_put(&sprite);
}

/* The arrows left and right of a list at height y (only when the cup has more than one course): the one of
 * the last direction a player pressed (s_arrow_side) pops out for a moment after that press. */
/* @orig sel 0x00018A50 */
void sel_side_arrows_disp(RaceSetup* setup, s32 y) {
    f32 pop;
    u32 t;
    s16 stamp;
    s32 i;

    if (sel_cup_count_courses(setup->cup) < 2) {
        return;
    }
    stamp = (s16)setup->player_frame[setup->main_port];
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        if (g_pad_status_raw[i].err == PAD_ERR_NO_CONTROLLER) {
            continue;
        }
        if (!(g_race_setup.cancel_mask & (0x80000000u >> i))) {
            continue;
        }
        if (!(g_pad_buttons[i].repeat & PAD_BUTTON_RIGHT) && !(g_pad_buttons[i].stick_repeat & PAD_STICK_RIGHT) &&
            !(g_pad_buttons[i].repeat & PAD_BUTTON_LEFT) && !(g_pad_buttons[i].stick_repeat & PAD_STICK_LEFT)) {
            continue;
        }
        stamp = (s16)setup->player_frame[i];
        if ((g_pad_buttons[i].repeat & PAD_BUTTON_RIGHT) || (g_pad_buttons[i].stick_repeat & PAD_STICK_RIGHT)) {
            s_arrow_side = 0;
        }
        if ((g_pad_buttons[i].repeat & PAD_BUTTON_LEFT) || (g_pad_buttons[i].stick_repeat & PAD_STICK_LEFT)) {
            s_arrow_side = 1;
        }
    }
    t = (u32)(g_frame_counter - stamp) * 21;
    if (t > 180) {
        t = 180;
    }
    pop = mathutil_sin((s16)(s32)(182.04445f * (f32)t));
    sel_side_arrow_disp(0x26, y, 1, s_arrow_side == 1 ? pop : 0.0f);
    sel_side_arrow_disp(0x26, y, 0, s_arrow_side == 0 ? pop : 0.0f);
}

/* One side arrow of sel_side_arrows_disp, x from the left (`left`) or right edge, bigger, brighter and
 * further out by `pop` (0..1). */
/* @orig sel 0x00018C54 */
void sel_side_arrow_disp(s32 x, s32 y, s32 left, f32 pop) {
    FontSprite sprite;
    f32 grow;
    u8 add;

    sprite = g_font_sprite_default;
    add = (u8)(s32)(109.07059f * pop);
    grow = 1.0f + 0.14117648f * pop;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SEL, 0x00);
    sprite.z = 40.0f;
    sprite.y = (f32)y;
    sprite.color = (GXColor){0x00, 0xF0, 0xF0, 0xFF};
    sprite.scale_x = sprite.scale_x * grow;
    sprite.scale_y = sprite.scale_y * grow;
    sprite.color_add.b = add;
    sprite.color_add.g = add;
    sprite.color_add.r = add;
    if (left != 0) {
        sprite.flags = SPRITE_FLAG_FLIP_U | 10;
        sprite.x = (f32)x;
        sprite.x = (f32)x - 10.0f * (72.0f * pop / 255.0f);
        sprite_put(&sprite);
    } else {
        sprite.flags = 10;
        sprite.x = 640.0f - (f32)x;
        sprite.x = (640.0f - (f32)x) + 10.0f * (72.0f * pop / 255.0f);
        sprite_put(&sprite);
    }
}

/* The view of the chosen machine on the one-player machine map (left edge): renders the machine
 * (main_rel 0x131C08) into s_views and draws it with the alpha test of sel_machine_view_vertex_func. */
/* @orig sel 0x00018DD0 */
void sel_machine_view_disp(void) {
    SelMachineViewArg arg;
    FontSprite sprite;
    u16 half_height;
    s16 machine;
    s16 col;
    s16 row;

    /* port: the original leaves the fields it does not set uninitialised */
    memset(&arg, 0, sizeof(arg));
    arg.pos.x = 0.0f;
    arg.pos.y = 0.0f;
    arg.pos.z = -15.0f;
    arg.look_at.x = 0.0f;
    arg.look_at.y = 0.0f;
    arg.look_at.z = 0.0f;
    arg.models = s_machine_models;
    arg.custom_disp = s_custom_disp;
    arg.gma = s_machine_gma;
    arg.waits = sel_scene_work(g_game_submode)->waits;
    arg.player = g_race_setup.main_port;
    machine = g_race_setup.players[(s16)g_race_setup.main_port].machine;
    if (machine >= SEL_MACHINE_CUSTOM_FIRST && machine <= SEL_MACHINE_CUSTOM_LAST &&
        g_game_submode == SMD_SEL_CUST_LOAD) {
        return;
    }
    sprite = g_font_sprite_default;
    sprite.x = (f32)(prog_is_wide_screen() ? 0x48 : 0x58);
    machine = g_race_setup.players[arg.player].machine;
    sprite.y = 366.0f;
    if (machine == 0x20) {
        sprite.y = 366.0f + 19.0f;
    }
    if (machine == 0x27) {
        sprite.y = sprite.y + 10.0f;
    }
    sprite.z = 60.0f;
    sprite.flags = SPRITE_FLAG_VERTEX_FUNC | 10;
    sprite.vertex_func = sel_machine_view_vertex_func;
    if (g_sel_half_size_views != 0) {
        sprite.scale_x = sprite.scale_x * 2.0f;
        sprite.scale_y = sprite.scale_y * 2.0f;
    }
    half_height = video_get_efb_height() >> 1;
    car_view_init(s_views, (u16)(video_get_fb_width() >> 1), half_height);
    s_views[0].fovy = 55.0f;
    sel_map_find(&col, &row, g_race_setup.players[arg.player].machine, 0);
    arg.locked[arg.player] = g_sel_car_map.cells[row][col].flags >> 31;
    car_view_render_sprite(s_views, &sprite, sel_machine_view_draw, &arg);
}

/* The view of the chosen machine on the arcade machine map (centre), like sel_machine_view_disp. */
/* @orig sel 0x00019040 */
void sel_machine_view_ax_disp(void) {
    SelMachineViewArg arg;
    FontSprite sprite;
    s16 machine;
    s16 col;
    s16 row;

    /* port: the original leaves the fields it does not set uninitialised */
    memset(&arg, 0, sizeof(arg));
    arg.pos.x = 0.5f;
    arg.pos.y = -4.5f;
    arg.pos.z = -17.5f;
    arg.look_at.x = 0.5f;
    arg.look_at.y = 0.0f;
    arg.look_at.z = 0.0f;
    arg.models = s_machine_models;
    arg.custom_disp = s_custom_disp;
    arg.gma = s_machine_gma;
    arg.waits = sel_scene_work(g_game_submode)->waits;
    arg.player = g_race_setup.main_port;
    arg.link_player = ax_link_get_own_player();
    machine = g_race_setup.players[arg.player].machine;
    sprite = g_font_sprite_default;
    sprite.x = 320.0f;
    if (machine < SEL_MACHINE_NUM) {
        sprite.y = (f32)(g_sel_machine_view_y[machine] + 0xCD);
    } else {
        sprite.y = (f32)0xCD;
    }
    sprite.z = 89.0f;
    sprite.flags = SPRITE_FLAG_VERTEX_FUNC | 10;
    sprite.vertex_func = sel_machine_view_vertex_func;
    if (g_sel_half_size_views != 0) {
        sprite.scale_x = sprite.scale_x * 2.0f;
        sprite.scale_y = sprite.scale_y * 2.0f;
    }
    sprite.scale_y = sprite.scale_y * 0.627451f;
    sprite.scale_x = sprite.scale_x * sprite.scale_y;
    car_view_init(s_views, 0x280, 0x190);
    s_views[0].fovy = 30.0f;
    sel_map_find(&col, &row, machine, 0);
    arg.locked[arg.player] = g_sel_car_map.cells[row][col].flags >> 31;
    car_view_render_sprite(s_views, &sprite, sel_machine_view_draw, &arg);
}

/* Vertex function of the machine views: the texture alpha is tested against 0 (pixels with alpha 0 are
 * cut). */
/* @orig sel 0x00019290 */
void sel_machine_view_vertex_func(FontSprite* sprite, FontVertex* vertices) {
    /* port: only the alpha of this colour is set (and used) in the original */
    GXColor k = {0x00, 0x00, 0x00, 0xFF};

    (void)sprite;
    (void)vertices;
    gxutil_set_tev_kcolor(GX_KCOLOR3, k);
    gxutil_set_tev_kalpha_sel(GX_TEVSTAGE0, GX_TEV_KASEL_K3_A);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_TEXA, GX_CA_ZERO, GX_CA_KONST, GX_CA_ZERO);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_COMP_A8_GT, GX_TB_ZERO, GX_CS_SCALE_1, GX_FALSE, GX_TEVPREV);
}

/* The pilot of the chosen machine on the one-player machine map (right edge): with RACE_SETUP_FLAG_PILOT_PICTURES
 * the pilot's picture (a cell of the 6 x 7 sheet) through the noise effect (sel_noise_vertex_func) unless
 * the machine is locked; else the view s_views2 (the pilot model, sel_pilot_model_draw, rendered while the arcade
 * link state of the player's port is SEL_LINK_LIVE). */
/* @orig sel 0x00019308 */
void sel_machine_pilot_disp(void) {
    FontSprite sprite;
    FontSprite picture;
    s32 calm;
    s16 player;
    s16 base;
    s16 col;
    s16 row;
    s16 q;
    s16 r;
    s8 link;

    if (g_race_setup.flags & RACE_SETUP_FLAG_PILOT_PICTURES) {
        player = (s16)g_race_setup.main_port;
        base = sel_machine_get_base(g_race_setup.players[player].machine);
        sel_map_find(&col, &row, g_race_setup.players[player].machine, 0);
        if (g_sel_car_map.cells[row][col].flags & SEL_MAP_CELL_LOCKED) {
            return;
        }
        sprite = g_font_sprite_default;
        q = (s16)(base / 6);
        r = (s16)(base - q * 6);
        sprite.id = BITMAP_ID(BITMAP_CTGR_SEL1W, 0x04);
        /* sprite_put_secondary takes the cell of the sheet from the position and scale fields */
        sprite.scale_x = sprite.scale_x * 0.14901961f;
        sprite.x = 0.007843138f + (f32)r / 6.0f;
        sprite.y = 0.007843138f + (f32)q / 7.0f;
        sprite.scale_y = sprite.scale_y * 0.14117648f;
        sprite_put_secondary(&sprite);
        picture = g_font_sprite_default;
        picture.id = BITMAP_ID(BITMAP_CTGR_SELFA, 0x00);
        picture.y = 366.0f;
        picture.z = 85.0f;
        picture.x = 640.0f - (f32)(prog_is_wide_screen() ? 0x48 : 0x58);
        picture.flags = SPRITE_FLAG_VERTEX_FUNC | 10;
        sprite_grid_set(0, 0, 0x78, 0x78, 6, 7);
        sprite_set_grid_cell(&picture, picture.id, r, q);
        picture.vertex_func = sel_noise_vertex_func;
        calm = 0;
        if ((u32)(g_frame_counter - g_race_setup.player_frame[player]) > 30 ||
            (g_race_setup.event_frame[player] != 0 && g_race_setup.event_arg[player] != 0)) {
            calm = 1;
        }
        picture.vertex_param = (f32)(calm != 0);
        sprite_use_secondary(&picture);
        sprite_put(&picture);
    } else {
        player = g_race_setup.main_port;
        sprite = g_font_sprite_default;
        link = (s8)s_pad_link[player].state;
        sprite.y = 366.0f;
        sprite.z = 85.0f;
        sprite.x = 640.0f - (f32)(prog_is_wide_screen() ? 0x48 : 0x58);
        sprite.vertex_param = (f32)(link == SEL_LINK_LIVE);
        sprite.flags = SPRITE_FLAG_VERTEX_FUNC | 10;
        sprite.vertex_func = sel_noise_vertex_func;
        if (link == SEL_LINK_LIVE) {
            car_view_init(s_views2, 0x70, 0x70);
            s_views2[0].fovy = 30.0f;
            car_view_render(s_views2, sel_pilot_model_draw, &player);
        }
        if (g_sel_half_size_views != 0) {
            sprite.scale_x = sprite.scale_x * 2.0f;
            sprite.scale_y = sprite.scale_y * 2.0f;
        }
        sprite_put_pixels(&sprite, s_views2[0].tex_format, s_views2[0].tex_width, s_views2[0].tex_height, s_views2[0].tex);
    }
}

/* The pilot of the arcade player on the arcade machine map (right, at 586 / 172): the picture through
 * the noise effect, with the pilot model (sel_pilot_model_ax_draw, rendered into s_views2 while the arcade link state
 * of the player's port is SEL_LINK_LIVE). */
/* @orig sel 0x0001973C */
void sel_machine_pilot_ax_disp(void) {
    FontSprite sprite;
    FontSprite picture;
    s16 player;
    s8 link;

    player = g_race_setup.main_port;
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAC, 0x1F);
    sprite_put_secondary(&sprite);
    picture = g_font_sprite_default;
    link = (s8)s_pad_link[player].state;
    picture.x = 586.0f;
    picture.y = 172.0f;
    picture.z = 400.0f;
    picture.flags = SPRITE_FLAG_VERTEX_FUNC | SPRITE_FLAG_SECONDARY | 11;
    picture.vertex_func = sel_noise_vertex_func;
    picture.vertex_param = (f32)(link == SEL_LINK_LIVE);
    picture.alpha = 0.7f;
    sprite_use_secondary(&picture);
    if ((s8)s_pad_link[player].state == SEL_LINK_LIVE) {
        car_view_init(s_views2, (u16)bitmap_get_width(sprite.id), (u16)bitmap_get_height(sprite.id));
        s_views2[0].fovy = 30.0f;
        car_view_render(s_views2, sel_pilot_model_ax_draw, &player);
    }
    if (g_sel_half_size_views != 0) {
        picture.scale_x = picture.scale_x * 2.0f;
        picture.scale_y = picture.scale_y * 2.0f;
    }
    sprite_put_pixels(&picture, s_views2[0].tex_format, s_views2[0].tex_width, s_views2[0].tex_height, s_views2[0].tex);
}

/* Draw function of the pilot view of the one-player machine map (sel_machine_pilot_disp; `arg` points
 * at the player, s16): a black background, three rings growing with the frame counter and the pilot
 * model of the player's machine, seen from a fixed angle (while the arcade link state of the player's
 * port is SEL_LINK_LIVE). */
/* @orig sel 0x00019924 */
s32 sel_pilot_model_draw(void* arg) {
    s16* player = arg;
    FontSprite sprite;
    Vec eye;
    Vec at;
    f32 grow;
    s32 i;
    s16 col;
    s16 row;

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_COM, 0x12);
    sprite.x = 320.0f;
    sprite.y = 240.0f;
    sprite.scale_x = sprite.scale_x * 80.0f;
    sprite.scale_y = sprite.scale_y * 60.16f;
    sprite.z = 90.0f;
    sprite.flags = 10;
    sprite.color = (GXColor){0x00, 0x00, 0x00, 0xFF};
    sprite_draw(&sprite);
    for (i = 0; i < 3; i++) {
        grow = 0.76f * (f32)i + 0.76f * (f32)((u32)g_frame_counter % 60) / 60.0f;
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SEL, 0x18);
        sprite.x = 280.0f;
        sprite.y = 240.0f;
        sprite.scale_x = sprite.scale_x * (5.7f * grow);
        sprite.scale_y = sprite.scale_y * (4.5f * grow);
        sprite.rot_y = 0xEEE;
        sprite.flags = 10;
        sprite.alpha = 0.707f;
        sprite_draw(&sprite);
    }
    eye.x = (f32)(0.55 * -mathutil_sin(0xEEE));
    eye.y = 0.83f;
    eye.z = (f32)(0.55 * -mathutil_sin(0x4EEE));
    at.x = 0.0f;
    at.y = 0.83f;
    at.z = 0.0f;
    if (s_pad_link[*player].state == SEL_LINK_LIVE) {
        sel_map_find(&col, &row, g_race_setup.players[*player].machine, 0);
        sel_disp_pilot_models(*player, eye, at, s_cars, s_robs, g_sel_car_map.cells[row][col].flags >> 31);
    }
    return 0;
}

/* Draw function of the pilot view of the arcade machine map (sel_machine_pilot_ax_disp; `arg` points at the player,
 * s16): the pilot model of the player's machine, seen from the camera of its model (s_pilot_cams). */
/* @orig sel 0x00019C90 */
s32 sel_pilot_model_ax_draw(void* arg) {
    s16* player = arg;
    const SelPilotCam* cam;
    Vec eye;
    Vec at;
    s16 model;
    s16 col;
    s16 row;

    model = sel_machine_get_model(g_race_setup.players[*player].machine);
    if (model >= 0 && model <= 40) {
        cam = &s_pilot_cams[model];
    } else {
        cam = &s_pilot_cams[0];
    }
    eye.x = cam->dist * -mathutil_sin((s16)(s32)(182.04445f * (f32)cam->angle));
    eye.y = cam->eye_y;
    eye.z = cam->dist * -mathutil_sin((s16)((s32)(182.04445f * (f32)cam->angle) + 0x4000));
    at.x = cam->at_x;
    at.y = cam->at_y;
    at.z = 0.0f;
    if (s_pad_link[*player].state == SEL_LINK_LIVE) {
        sel_map_find(&col, &row, g_race_setup.players[*player].machine, 0);
        sel_disp_pilot_models(*player, eye, at, s_cars, s_robs, g_sel_car_map.cells[row][col].flags >> 31);
    }
    return 0;
}

/* Vertex function of the shutters of the machine panels (sel_machine_panel_shutters_disp): clips to the panel's
 * rectangle s_shutter_rects[sprite->vertex_param]. */
/* @orig sel 0x00019EC8 */
void sel_panel_shutter_vertex_func(FontSprite* sprite, FontVertex* vertices) {
    SelScissor* rect;

    (void)vertices;
    rect = &s_shutter_rects[(s16)(s32)sprite->vertex_param];
    gxutil_set_scissor(rect->x, rect->y, rect->w, rect->h);
}

/* Vertex function of the name plate shutters of the machine panels (sel_machine_panel_shutters_disp): clips to
 * s_plate_rects[sprite->vertex_param]. */
/* @orig sel 0x00019F1C */
void sel_panel_plate_vertex_func(FontSprite* sprite, FontVertex* vertices) {
    SelScissor* rect;

    (void)vertices;
    rect = &s_plate_rects[(s16)(s32)sprite->vertex_param];
    gxutil_set_scissor(rect->x, rect->y, rect->w, rect->h);
}

/* The shutters of the machine panel `slot` (0..3) of the race settings: two halves that slide apart
 * while the screen fades in (and close while it fades out; open when `player` is -1 ... see below), both
 * over the picture (y 340, 116 high) and over the name plate (y 335, 28 high), clipped to the panel.
 * `player` -1: an empty panel, the shutters stay closed. */
/* @orig sel 0x00019F70 */
void sel_machine_panel_shutters_disp(s16 player, u8 slot) {
    FontSprite sprite2;
    FontSprite sprite;
    f32 open;
    f32 scale;
    f32 shift;
    s16 x;
    s16 x2;

    open = 0.0f;
    if (player != -1) {
        if (fade_is_active()) {
            if (fade_is_fade_in()) {
                open = fade_get_progress();
            } else {
                open = 1.0f - fade_get_progress();
            }
        } else {
            open = 1.0f;
        }
    }
    scale = (f32)video_get_xfb_height() / 480.0f;
    shift = 88.0f * (open < 0.0f ? 0.0f : (open > 1.0f ? 1.0f : open));
    x = (s16)(slot * 150 + 23);
    s_shutter_rects[slot].x = (s16)(s32)sprite_wide_x(x);
    s_shutter_rects[slot].y = (s16)(s32)(340.0f * scale);
    s_shutter_rects[slot].w = (s16)(s32)sprite_wide_width(0x90);
    s_shutter_rects[slot].h = (s16)(s32)(116.0f * scale);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SEL4P, 0x0D);
    sprite.y = 340.0f;
    sprite.x = (f32)x - shift;
    sprite.z = 5.0f;
    sprite.flags = SPRITE_FLAG_VERTEX_FUNC | 5;
    sprite.vertex_func = sel_panel_shutter_vertex_func;
    sprite.vertex_param = (f32)slot;
    sprite_put(&sprite);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SEL4P, 0x0E);
    sprite.x = (f32)(x + 0x90) + shift;
    sprite.y = 340.0f;
    sprite.z = 5.0f;
    sprite.flags = SPRITE_FLAG_VERTEX_FUNC | 7;
    sprite.vertex_func = sel_panel_shutter_vertex_func;
    sprite.vertex_param = (f32)slot;
    sprite_put(&sprite);

    scale = (f32)video_get_xfb_height() / 480.0f;
    shift = 16.0f * (open < 0.0f ? 0.0f : (open > 1.0f ? 1.0f : open));
    x2 = (s16)(slot * 150 + 15);
    s_plate_rects[slot].x = (s16)(s32)sprite_wide_x(x2);
    s_plate_rects[slot].y = (s16)(s32)(335.0f * scale);
    s_plate_rects[slot].w = (s16)(s32)sprite_wide_width(0x1C);
    s_plate_rects[slot].h = (s16)(s32)(28.0f * scale);
    sprite2 = g_font_sprite_default;
    sprite2.id = BITMAP_ID(BITMAP_CTGR_SEL4P, 0x06);
    sprite2.y = 335.0f;
    sprite2.x = (f32)x2 - shift;
    sprite2.z = 1.0f;
    sprite2.flags = SPRITE_FLAG_VERTEX_FUNC | 5;
    sprite2.vertex_func = sel_panel_plate_vertex_func;
    sprite2.vertex_param = (f32)slot;
    sprite_put(&sprite2);
    /* the original reuses the sprite without a fresh copy of the defaults */
    sprite2.id = BITMAP_ID(BITMAP_CTGR_SEL4P, 0x07);
    sprite2.x = (f32)(x2 + 0x1C) + shift;
    sprite2.y = 335.0f;
    sprite2.z = 1.0f;
    sprite2.flags = SPRITE_FLAG_VERTEX_FUNC | 7;
    sprite2.vertex_func = sel_panel_plate_vertex_func;
    sprite2.vertex_param = (f32)slot;
    sprite_put(&sprite2);
}

/* The pilots in the machine panels of the race settings (sel_car_map_full_disp): with RACE_SETUP_FLAG_PILOT_PICTURES
 * the picture of each player's pilot (a cell of the 6 x 7 sheet; a player's own custom machine shows the pilot of its
 * base machine) unless the machine is locked; else the pilot models (s_views2, sel_panel_pilot_model_draw) of the
 * players whose arcade link state is SEL_LINK_LIVE. */
/* @orig sel 0x0001A458 */
void sel_machine_panel_pilots_disp(void) {
    FontSprite sprite;
    s16 player;
    s16 machine;
    s16 base;
    s16 col;
    s16 row;
    CarView* view;
    u8 slot;

    if (g_race_setup.flags & RACE_SETUP_FLAG_PILOT_PICTURES) {
        for (player = 0; player < PAD_MAX_CONTROLLERS; player++) {
            machine = g_race_setup.players[player].machine;
            base = sel_machine_get_base(machine);
            slot = sel_get_player_slot((u8)player);
            if (machine == -1) {
                continue;
            }
            if (machine >= SEL_MACHINE_PLAYER_CUSTOM) {
                base = ((CustomMachine*)game_get_custom_machines())[machine - SEL_MACHINE_PLAYER_CUSTOM].base_machine;
            }
            sel_map_find(&col, &row, machine, 0);
            if (g_sel_car_map.cells[row][col].flags & SEL_MAP_CELL_LOCKED) {
                continue;
            }
            sprite = g_font_sprite_default;
            sprite.y = 397.0f;
            sprite.z = 90.0f;
            sprite.x = (f32)(slot * 150 + 23);
            sprite.flags = 9;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SELFA, 0x00);
            sprite_grid_set(0, 0, 0x78, 0x78, 6, 7);
            sprite_set_grid_cell(&sprite, sprite.id, (s16)(base % 6), (s16)(base / 6));
            sprite_put(&sprite);
        }
    } else {
        view = s_views2;
        for (player = 0; player < PAD_MAX_CONTROLLERS; player++) {
            machine = g_race_setup.players[player].machine;
            slot = sel_get_player_slot((u8)player);
            if (machine == -1 || s_pad_link[player].state != SEL_LINK_LIVE || machine >= SEL_MACHINE_PLAYER_CUSTOM) {
                continue;
            }
            sprite = g_font_sprite_default;
            sprite.y = 397.0f;
            sprite.z = 90.0f;
            sprite.x = (f32)(slot * 150 + 95);
            sprite.flags = 10;
            if (g_sel_half_size_views != 0) {
                sprite.scale_x = sprite.scale_x * 2.0f;
                sprite.scale_y = sprite.scale_y * 2.0f;
            }
            car_view_init(view, 0x91, 0x72);
            view->fovy = 30.0f;
            car_view_render_sprite(view, &sprite, sel_panel_pilot_model_draw, &player);
            view++;
        }
    }
}

/* Draw function of the pilot views in the machine panels (sel_machine_panel_pilots_disp; `arg` points at the player,
 * s16): the pilot model of the player's machine from a fixed angle. */
/* @orig sel 0x0001A760 */
s32 sel_panel_pilot_model_draw(void* arg) {
    s16* player = arg;
    Vec eye;
    Vec at;
    s16 col;
    s16 row;

    eye.x = (f32)(0.49 * -mathutil_sin(0xEEE));
    eye.y = 0.86f;
    eye.z = (f32)(0.49 * -mathutil_sin(0x4EEE));
    at.x = -0.06f;
    at.y = eye.y;
    at.z = 0.0f;
    if (s_pad_link[*player].state == SEL_LINK_LIVE) {
        sel_map_find(&col, &row, g_race_setup.players[*player].machine, 0);
        sel_disp_pilot_models(*player, eye, at, s_cars, s_robs, g_sel_car_map.cells[row][col].flags >> 31);
    }
    return 0;
}

/* The window of the card data screen at (x, y) (sel_magcard_data_disp): while the screen fades in it unfolds in three
 * stages (the frame, its width, then the title), and on the screen's step 1 it folds up again over the 15
 * frames after the arcade player's last event; the title is text 0 of the module's text table. Only drawn
 * while SMD_SEL_MAGCARD_DATA runs its two steps, and up to step 1. */
/* @orig sel 0x0001A8B0 */
void sel_magcard_window_disp(s16 x, s16 y) {
    FontSprite sprite;
    f32 width;
    f32 alpha;
    f32 text_alpha;
    f32 t;
    f32 k;
    u8 player;

    /* Start with the window fully open: frame, width and title all at full strength. */
    width = 1.0f;
    alpha = width;
    text_alpha = width;
    player = g_race_setup.main_port;
    if (s_magcard_data_two_steps == 0) {
        return;
    }
    /* During a fade-in, unfold the frame, then the width, then the title. */
    if (fade_is_active() && fade_is_fade_in()) {
        t = fade_get_progress();
        if (t < 0.25f) {
            k = 4.0f * t;
            alpha = k < 0.0f ? 0.0f : (k > width ? width : k);
            width = 0.0f;
            text_alpha = width;
        } else if (t < 0.5f) {
            k = 4.0f * (t - 0.25f);
            width = k < 0.0f ? 0.0f : (k > alpha ? alpha : k);
            text_alpha = 0.0f;
        } else if (t < 0.75f) {
            k = 4.0f * (t - 0.5f);
            text_alpha = k < 0.0f ? 0.0f : (k > alpha ? alpha : k);
        }
    }
    /* On step 1, fold the window up over the 15 frames after the main player's last event. */
    if (sel_scene_get_step(&g_race_setup, g_game_submode) == 1) {
        t = (f32)(u32)(g_frame_counter - g_race_setup.event_frame[(s16)player]) / 15.0f;
        if (t < 0.25f) {
            k = 4.0f * t;
            k = k < 0.0f ? 0.0f : (k > 1.0f ? 1.0f : k);
            width = 1.0f;
            alpha = width;
            text_alpha = width - k;
        } else if (t < 0.5f) {
            k = 4.0f * (t - 0.25f);
            alpha = 1.0f;
            k = k < 0.0f ? 0.0f : (k > alpha ? alpha : k);
            width = 1.0f - k;
            text_alpha = 0.0f;
        } else if (t < 0.75f) {
            k = 4.0f * (t - 0.5f);
            k = k < 0.0f ? 0.0f : (k > 1.0f ? 1.0f : k);
            width = 0.0f;
            alpha = 1.0f - k;
            text_alpha = width;
        } else {
            alpha = 0.0f;
            width = alpha;
            text_alpha = alpha;
        }
    }
    /* Draw the frame and the title text while the scene is at step 0 or 1. */
    if (sel_scene_get_step(&g_race_setup, g_game_submode) < 2) {
        font_print_reset();
        sprite = g_font_sprite_default;
        sprite.x = (f32)x;
        sprite.y = (f32)y;
        sprite.z = 2.0f;
        sprite.flags = 10;
        sprite.id = BITMAP_ID(BITMAP_CTGR_COM, 0x02);
        sprite.alpha = alpha;
        sprite_put_frame_tiled(&sprite, 0x12, 0x2D, (s32)((36.0f + 12.0f * (30.0f * width)) * 1.0f),
                   (s32)(45.0f + 21.0f * (4.0f * width)));
        font_print_set_align(1);
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_z(1.0f);
        font_print_set_scale(0.6f, 0.6f);
        font_print_set_alpha(text_alpha);
        font_print_set_shadow();
        font_print_set_gap(0.0f, 9.0f);
        font_print_set_pos((f32)x, (f32)(y - 0x2A));
        font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
        font_printf(sel_text(0, (s16)g_language));
    }
}

/* Display task of SMD_SEL_MAGCARD_DATA ("SelMagCardDataDisp"): the window (sel_magcard_window_disp), and unless
 * RACE_SETUP_FLAG_NO_MODELS is set the arcade player's machine (s_views, the machine in the centre) and
 * pilot (s_views2), the frames, the title (text 1), the machine's name, data and parameters, and the
 * lines of the card data with sample values. */
/* @orig sel 0x0001AD5C */
void sel_magcard_data_disp(void* arg) {
    SelMachineViewArg view;
    FontSprite sprite;
    u8 port;
    s16 machine;

    (void)arg;
    /* View arguments for the main player's machine (s_cars, s_robs, s_custom_disp). */
    mem_set_fast(&view, 0, sizeof(view));
    view.player = g_race_setup.main_port;
    view.cars = s_cars;
    view.robs = s_robs;
    view.custom_disp = s_custom_disp;
    sel_magcard_window_disp(0x140, 0xC8);
    /* With RACE_SETUP_FLAG_NO_MODELS only the window is drawn. */
    if (g_race_setup.flags & RACE_SETUP_FLAG_NO_MODELS) {
        return;
    }
    /* The machine view (s_views) at the centre. */
    sprite = g_font_sprite_default;
    sprite.x = 320.0f;
    sprite.y = 205.0f;
    sprite.z = 256.0f;
    sprite.flags = 10;
    if (g_sel_half_size_views != 0) {
        sprite.scale_x = sprite.scale_x * 2.0f;
        sprite.scale_y = sprite.scale_y * 2.0f;
    }
    view.pos.x = 0.5f;
    view.pos.y = -4.5f;
    view.pos.z = -17.5f;
    view.look_at.x = 0.5f;
    view.look_at.y = 0.0f;
    view.look_at.z = 0.0f;
    view.link_player = ax_link_get_own_player();
    car_view_render_sprite(s_views, &sprite, sel_machine_view_draw, &view);
    /* The pilot view (s_views2) to the right, with a 30 degree field of view. */
    sprite = g_font_sprite_default;
    sprite.x = 442.0f;
    sprite.y = 200.0f;
    sprite.z = 10.0f;
    sprite.flags = 10;
    if (g_sel_half_size_views != 0) {
        sprite.scale_x = sprite.scale_x * 2.0f;
        sprite.scale_y = sprite.scale_y * 2.0f;
    }
    view.pos.x = 0.0f;
    view.pos.y = 0.5f;
    view.pos.z = -2.9f;
    view.look_at.x = 0.0f;
    view.look_at.y = 0.5f;
    view.look_at.z = 0.0f;
    car_view_init(s_views2, 0x280, 0x18C);
    s_views2[0].fovy = 30.0f;
    car_view_render_sprite(s_views2, &sprite, sel_pilot_view_draw, &view);
    /* Draw the frame, backdrop, memcard slots and title. */
    sel_disp_frame();
    sel_disp_data_backdrop();
    sel_disp_memcard_slots();
    sel_disp_memcard_slot_lights();
    sel_disp_title(sel_text(1, (s16)g_language));
    sel_disp_help_icons(0x01000000, 0);
    /* Draw the machine panel, icon, name, weight, grades and pilot names. */
    port = g_race_setup.main_port;
    machine = g_race_setup.players[(s16)port].machine;
    sel_disp_machine_panel(0, 1, 0, 0.0f);
    sel_disp_machine_icon(0xD5, 0x16E, 6, machine, 0, port, 0, 1.0f, 1.0f);
    sel_disp_machine_name(0xD5, 0x163, 1, machine, (s16)g_language, port, 0, 0.5f, 0.5f);
    sel_disp_machine_weight(port, 0, 1);
    sel_disp_machine_grades(machine, port, 0, 373.0f, 354.0f, 68.0f, 1.0f, 1.0f);
    sel_disp_pilot_name(0x1C0, 0x114, 1, machine, 0, 0.64f, 0.66f);
    sel_disp_pilot_name_jp_nolimit(0x1C0, 0x128, 1, machine, (s16)g_language, 0, 0.5f, 0.5f);
    sel_disp_bg(1);
    /* Draw the card data lines with sample values. */
    sel_magcard_info_line_disp(0x18, 0x43, &s_magcard_info_lines[0][g_language], s_info_sample_name);
    sel_magcard_info_line_disp(0x18, 0x65, &s_magcard_info_lines[1][g_language], 2, 12, 3, 16, 31);
    sel_magcard_info_line_disp(0x18, 0x87, &s_magcard_info_lines[11][g_language], 99);
    sel_magcard_info_line_disp(0x18, 0xA9, &s_magcard_info_lines[12][g_language], 999);
    sel_magcard_info_line_disp(0x18, 0xCB, &s_magcard_info_lines[4][g_language], s_info_sample_rank);
    sel_magcard_info_line_disp(0x18, 0xED, &s_magcard_info_lines[6][g_language], 99999);
    sel_magcard_info_line_disp(0x18, 0x10F, &s_magcard_info_lines[9][g_language], 12345);
    sel_magcard_info_line_disp(0x18, 0x131, &s_magcard_info_lines[10][g_language], 9999);
    /* The rank picture (cell 0 of BITMAP_CTGR_RANK) at the left. */
    sprite = g_font_sprite_default;
    sprite.x = 41.0f;
    sprite.y = 217.0f;
    sprite.z = 9.0f;
    sprite.flags = 10;
    sprite.id = BITMAP_ID(BITMAP_CTGR_RANK, 0x00);
    sprite_put_cell20(&sprite, 0);
}

/* Display task of SMD_SEL_CAUTION ("SelCautionDisp"): the frame (one image drawn mirrored into the four
 * quarters of the screen), the caution sign blinking with the frame counter, the text and its picture. */
/* @orig sel 0x0001B2F4 */
void sel_caution_disp(void* arg) {
    FontSprite sprite;

    (void)arg;
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x3A);
    sprite.x = 320.0f;
    sprite.y = 240.0f;
    sprite.z = 100.0f;
    sprite.flags = 15;
    sprite_put(&sprite);
    sprite.flags = SPRITE_FLAG_FLIP_U | 13;
    sprite_put(&sprite);
    sprite.flags = SPRITE_FLAG_FLIP_V | 7;
    sprite_put(&sprite);
    sprite.flags = SPRITE_FLAG_FLIP_V | SPRITE_FLAG_FLIP_U | 5;
    sprite_put(&sprite);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x41);
    sprite.x = 172.0f;
    sprite.y = 298.0f;
    sprite.z = 80.0f;
    sprite.color.r = (u8)(s32)(255.0f *
                               (1.0f + mathutil_sin((s16)(s32)(65536.0f * (f32)((u32)g_frame_counter % 60) / 60.0f))) *
                               0.5f);
    sprite.color.g = (u8)(s32)(255.0f *
                               (1.0f + mathutil_sin((s16)(s32)(65536.0f * (f32)((u32)g_frame_counter % 60) / 60.0f))) *
                               0.5f);
    sprite.color.b = (u8)(s32)(255.0f *
                               (1.0f + mathutil_sin((s16)(s32)(65536.0f * (f32)((u32)g_frame_counter % 60) / 60.0f))) *
                               0.5f);
    sprite_put(&sprite);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x03);
    sprite.x = 320.0f;
    sprite.y = 240.0f;
    sprite.z = 60.0f;
    sprite.flags = 10;
    sprite_put(&sprite);
    sprite = g_font_sprite_default;
    sprite.x = 313.0f;
    sprite.y = 230.0f;
    sprite.z = 50.0f;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x04);
    sprite_put(&sprite);
}

/* Display task of SMD_SEL_MEMCARD_CHECK ("SelMagCardCheckDisp"): draws nothing. */
/* @orig sel 0x0001B658 */
void sel_memcard_check_disp(void* arg) {
    (void)arg;
}

/* Display task of SMD_SEL_MAGCARD_BUY ("SelMagCardBuyDisp"): draws nothing. */
/* @orig sel 0x0001B65C */
void sel_magcard_buy_disp(void* arg) {
    (void)arg;
}

/* Display task of SMD_SEL_MAGCARD_SUCCEED ("SelMagCardSucceedDisp"): draws nothing. */
/* @orig sel 0x0001B660 */
void sel_magcard_succeed_disp(void* arg) {
    (void)arg;
}

/* Display task of SMD_SEL_NAME_INPUT ("SelMagNameInputDisp"). */
/* @orig sel 0x0001B664 */
void sel_name_input_disp(void* arg) {
    (void)arg;
    sel_disp_timer();
}

/* Display task of SMD_SEL_CHALLENGER_STANDBY ("SelChallengerStandbyDisp"). */
/* @orig sel 0x0001B684 */
void sel_challenger_standby_disp(void* arg) {
    (void)arg;
    sel_disp_timer();
    sel_challenger_disp();
}

/* Display task of SMD_SEL_CHALLENGER_WAIT ("SelChallengerWaitDisp"). */
/* @orig sel 0x0001B6A8 */
void sel_challenger_wait_disp(void* arg) {
    (void)arg;
    sel_disp_timer();
    sel_challenger_disp();
}

/* The challenger screens (SMD_SEL_CHALLENGER_STANDBY / _WAIT): the title, the panels' timer
 * (sel_challenger_header_disp), "Waiting for a new challenger", the set-up timer (sel_challenger_timer_disp), the
 * banner that slides in over the first 30 frames of the scene (split in four parts every other second), the frames and
 * two sample entries (sel_challenger_panel_disp). */
/* @orig sel 0x0001B6CC */
void sel_challenger_disp(void) {
    SelEntryRow row;
    FontSprite sprite;
    f32 slide;
    f32 shift;
    s32 i;
    s32 points;

    /* Draw the background, frame, memcard slots and help icons. */
    sel_disp_bg(1);
    sel_disp_frame();
    sel_disp_memcard_slots();
    sel_disp_help_icons(0, 1);
    /* Pick the title for the standby or wait screen. */
    if (g_game_submode == SMD_SEL_CHALLENGER_STANDBY) {
        if (sel_scene_base()->waiting_opponent != 0) {
            sel_disp_title(g_custom_memcard_wait_msg[g_language]);
        } else {
            sel_disp_title(sel_text(2, (s16)g_language));
        }
    } else {
        sel_disp_title(sel_text(3, (s16)g_language));
    }
    /* Draw the header picture. */
    sel_challenger_header_disp();
    /* Print the waiting-challenger text. */
    font_print_reset();
    font_print_set_pos(320.0f, 428.0f);
    font_print_set_align(1);
    font_print_set_scale(0.8f, 0.8f);
    font_print_set_space_scale(0.5f);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_printf("%s", s_text_waiting_challenger[g_language]);
    /* Draw the set-up timer. */
    sel_challenger_timer_disp();
    /* Compute the banner slide-in over the first 30 frames. */
    if ((u32)g_submode_frame_count < 30) {
        slide = (f32)(u32)g_submode_frame_count / 30.0f;
        slide = slide * slide;
        slide = slide * slide;
    } else {
        slide = 1.0f;
    }
    sprite = g_font_sprite_default;
    sprite.y = 239.0f;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAC, 0x19);
    sprite.z = 0.11f;
    sprite.alpha = 0.3f;
    /* In the second half of each 120-frame cycle the banner is drawn in four pieces, else in one. */
    if ((u32)g_frame_counter % 120 > 60) {
        shift = 640.0f * (1.0f - slide);
        sprite.flags = 9;
        sprite.u0 = 0.0f;
        sprite.u1 = 0.37662336f;
        sprite.scale_x = 0.37662336f;
        sprite.x = 46.0f + shift;
        sprite_put(&sprite);
        sprite.flags = 9;
        sprite.u0 = 0.90909094f;
        sprite.u1 = 1.0f;
        sprite.scale_x = 0.09090909f;
        sprite.x = 278.0f + shift;
        sprite_put(&sprite);
        sprite.flags = 9;
        sprite.u0 = 0.41558442f;
        sprite.u1 = 0.8116883f;
        sprite.scale_x = 0.3961039f;
        sprite.x = 334.0f + shift;
        sprite_put(&sprite);
        sprite.flags = 9;
        sprite.u0 = 0.8831169f;
        sprite.u1 = 0.90909094f;
        sprite.scale_x = 0.025974026f;
        sprite.x = 578.0f + shift;
        sprite_put(&sprite);
    } else {
        sprite.flags = 10;
        sprite.u1 = 0.8831169f;
        sprite.scale_x = 0.8831169f;
        sprite.x = 320.0f + 640.0f * (1.0f - slide);
        sprite_put(&sprite);
    }
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAC, 0x24);
    sprite.flags = 6;
    sprite.z = 0.105000004f;
    sprite.scale_y = 0.375f;
    sprite.x = 480.0f;
    sprite.y = 203.0f;
    sprite_put(&sprite);
    sprite.y = 272.0f;
    sprite_put(&sprite);
    sprite.rot_z = -0x8000;
    sprite.x = 160.0f;
    sprite.y = 206.0f;
    sprite_put(&sprite);
    sprite.y = 275.0f;
    sprite_put(&sprite);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAC, 0x24);
    sprite.flags = 6;
    sprite.z = 0.115f;
    sprite.scale_y = 8.25f;
    sprite.x = 480.0f;
    sprite.y = 205.0f;
    sprite.color = (GXColor){0x00, 0x00, 0x00, 0xFF};
    sprite_put(&sprite);
    sprite.rot_z = -0x8000;
    sprite.x = 160.0f;
    sprite.y = 271.0f;
    sprite_put(&sprite);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAC, 0x1B);
    sprite.flags = 10;
    sprite.z = 0.105000004f;
    sprite.alpha = 0.2f;
    sprite.x = 148.0f;
    sprite.y = 147.0f;
    sprite_put(&sprite);
    sprite.flags &= ~SPRITE_FLAG_FLIP_U;
    sprite.flags |= SPRITE_FLAG_FLIP_V;
    sprite.x = 148.0f;
    sprite.y = 330.0f;
    sprite_put(&sprite);
    sprite.flags |= SPRITE_FLAG_FLIP_U;
    sprite.flags &= ~SPRITE_FLAG_FLIP_V;
    sprite.x = 492.0f;
    sprite.y = 147.0f;
    sprite_put(&sprite);
    sprite.flags |= SPRITE_FLAG_FLIP_U;
    sprite.flags |= SPRITE_FLAG_FLIP_V;
    sprite.x = 492.0f;
    sprite.y = 330.0f;
    sprite_put(&sprite);
    /* port: the original leaves the fields it does not set uninitialised (wins[] is never set) */
    /* Clear the row, then build two sample entries and draw them as panels. */
    memset(&row, 0, sizeof(row));
    points = 0;
    for (i = 0; i < 2; i++) {
        row.slot = i;
        row.port = i;
        row.can_join = 1;
        row.has_card = 1;
        row.entered = 1;
        row.mode_selected = 1;
        row.unk_18 = points;
        row.unk_20 = (s16)(i * i * 3);
        row.unk_22 = (s16)((4 - i) * 2);
        row.plays[0] = (u16)((4 - i) * 4);
        row.plays[1] = (u16)((4 - i) * 3);
        row.plays[2] = (u16)((4 - i) * 2);
        row.plays[3] = (u16)(4 - i);
        row.plays[4] = 0;
        row.plays[5] = (u16)-(4 - i);
        row.best[0] = 0;
        row.best[1] = (u8)(i + 2);
        row.best[2] = (u8)((i + 2) * 2);
        row.best[3] = (u8)((i + 2) * 3);
        row.best[4] = (u8)((i + 2) * 4);
        row.best[5] = (u8)((i + 2) * 5);
        row.name[0x10] = 0;
        sprintf(row.name, s_text_sample_entry_name);
        sel_challenger_panel_disp(&row);
        points += 11234;
    }
}

/* The background of SMD_SEL_CARD_ALL (sel_card_all_disp): the top and bottom stripes, and the blue band drawn
 * mirrored at the top and the bottom. */
/* @orig sel 0x0001BCD0 */
void sel_card_all_bg_disp(void) {
    FontSprite sprite;

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SEL, 0x05);
    sprite.x = 0.0f;
    sprite.y = 0.0f;
    sprite.z = 100.0f;
    sprite_put(&sprite);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SEL, 0x05);
    sprite.x = 320.0f;
    sprite.y = 0.0f;
    sprite.z = 120.0f;
    sprite_put(&sprite);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SEL, 0x01);
    sprite.x = 0.0f;
    sprite.y = 436.0f;
    sprite.z = 300.0f;
    sprite_put(&sprite);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SEL, 0x1B);
    sprite.x = 320.0f;
    sprite.y = 44.0f;
    sprite.z = 400.0f;
    sprite.flags = SPRITE_FLAG_FLIP_V | 7;
    sprite.color = (GXColor){0x16, 0x18, 0x46, 0xFF};
    sprite.alpha = 0.5f;
    sprite_put(&sprite);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SEL, 0x1B);
    sprite.x = 320.0f;
    sprite.y = 44.0f;
    sprite.z = 400.0f;
    sprite.flags = SPRITE_FLAG_FLIP_V | SPRITE_FLAG_FLIP_U;
    sprite.color = (GXColor){0x16, 0x18, 0x46, 0xFF};
    sprite.alpha = 0.5f;
    sprite_put(&sprite);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SEL, 0x1B);
    sprite.x = 320.0f;
    sprite.y = 388.0f;
    sprite.z = 400.0f;
    sprite.flags = 7;
    sprite.color = (GXColor){0x16, 0x18, 0x46, 0xFF};
    sprite.alpha = 0.5f;
    sprite_put(&sprite);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SEL, 0x1B);
    sprite.x = 320.0f;
    sprite.y = 388.0f;
    sprite.z = 400.0f;
    sprite.flags = SPRITE_FLAG_FLIP_U;
    sprite.color = (GXColor){0x16, 0x18, 0x46, 0xFF};
    sprite.alpha = 0.5f;
    sprite_put(&sprite);
}

/* A line of the card data screen at (x, y): the label, the frame of the value, a bar of `line->width`
 * pixels and the value printed with `line->format` and the arguments. */
/* @orig sel 0x0001BFC4 */
void sel_magcard_info_line_disp(s32 x, s32 y, const SelInfoLine* line, ...) {
    char text[0x200];
    FontSprite sprite;
    va_list args;
    const char* label;
    s32 width;

    va_start(args, line);
    width = (s32)line->width;
    label = line->label;
    vsprintf(text, line->format, args);
    va_end(args);
    font_print_reset();
    font_print_set_pos((f32)(x + 14), (f32)(y - 4));
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_scale(0.41666666f, 0.41666666f);
    font_print_set_color((GXColor){0xA0, 0xFF, 0x00, 0xFF});
    font_print_set_space_scale(0.5f);
    font_print_set_z(10.0f);
    font_print(label);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAC, 0x2A);
    sprite.x = (f32)x;
    sprite.y = (f32)y;
    sprite.z = 20.0f;
    sprite_put_frame(&sprite, 216.0f, 27.0f, 8.0f, 8.0f);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAC, 0x2B);
    sprite_set_sub_image(&sprite, sprite.id, 8, 0, 4, 4);
    sprite.x = (f32)(x + 0xD0);
    sprite.y = (f32)y;
    sprite.z = 19.0f;
    sprite.scale_x = sprite.scale_x * ((f32)width * 0.25f);
    sprite.flags = 7;
    sprite_put(&sprite);
    font_print_reset();
    font_print_set_align(10);
    font_print_set_pos((f32)(x + 0xCF), (f32)(y + 14));
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_scale(0.5833333f, 0.5833333f);
    font_print_set_space_scale(0.5f);
    font_print_set_z(10.0f);
    font_print_fit_width(text, 176.0f);
}

/* A row of the ghost list of the arcade course menu (row->slot 0..3, 53 pixels apart; the row of the arcade
 * player pulses): "NO ENTRY" / "%dP NO CARD", else the player's picture, a sample name and licence, and the
 * player's races run, first places, best place and winning rate on the course of the banner
 * (s_course_banner, ax_course_index). */
/* @orig sel 0x0001C2D8 */
void sel_ax_entry_row_disp(SelEntryRow* row) {
    char text[0x100];
    FontSprite sprite;
    GXColor add;
    f32 plays;
    s32 y;
    s32 y2;

    y = row->slot * 0x35 + 0x4A;
    sprite = g_font_sprite_default;
    sprite.flags = 5;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAC, 0x2B);
    if (row->slot == ax_link_get_own_player()) {
        add = (GXColor){0x00, 0x00, 0x00, 0x00};
        add.r = (u8)(s32)(120.0 * fabs(mathutil_sin((s16)(g_frame_counter << 9))));
        add.g = (u8)(s32)(80.0 * fabs(mathutil_sin((s16)(g_frame_counter << 9))));
        sprite.color_add = add;
    }
    sprite.x = 356.0f;
    sprite.y = (f32)y;
    sprite_put_frame(&sprite, 240.0f, 50.0f, 8.0f, 8.0f);
    if (row->entered == 0) {
        font_print_reset();
        font_print_set_align(9);
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_pos(476.0f, (f32)(y + 25));
        font_print_set_scale(0.6666667f, 0.6666667f);
        font_print_set_color((GXColor){0x60, 0x60, 0x60, 0xFF});
        font_printf(s_text_no_entry[g_language]);
        return;
    }
    if (row->has_card == 0) {
        font_print_reset();
        font_print_set_align(9);
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_pos(476.0f, (f32)(y + 25));
        font_print_set_scale(0.6666667f, 0.6666667f);
        font_printf(s_text_player_no_card[g_language], row->port + 1);
        return;
    }
    font_print_reset();
    font_print_set_align(8);
    font_print_set_gap(0.0f, 4.0f);
    font_print_set_scale(0.45833334f, 0.5f);
    font_print_set_space_scale(0.3f);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    y2 = y + 12;
    /* the player's picture: a quarter of the 2 x 2 sheet */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAC, 0x14);
    sprite.flags = 10;
    sprite.x = 373.0f;
    sprite.u0 = 0.5f * (f32)(row->port % 2);
    sprite.u1 = 0.5f + sprite.u0;
    sprite.v0 = 0.5f * (f32)(row->port / 2);
    sprite.v1 = 0.5f + sprite.v0;
    sprite.y = (f32)(y + 12);
    sprite.scale_x = 0.4f;
    sprite.scale_y = 0.28f;
    sprite.z = 0.09f;
    sprite_put(&sprite);
    font_print_set_align(8);
    font_print_set_pos(385.0f, (f32)y2);
    font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
    font_print_fit_width(s_text_sample_row_name, 62.0f);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_RANK, 0x00);
    sprite.x = 426.0f;
    sprite.y = (f32)y2;
    sprite.z = 0.08f;
    sprite.scale_x = 0.8f;
    sprite.scale_y = 0.8f;
    sprite.flags = 10;
    sprite_put_cell20(&sprite, 0);
    font_print_set_align(10);
    font_print_set_pos(50.0f + sprite.x, (f32)y2);
    font_print_fit_width(s_text_sample_row_rank, 120.0f);
    font_print_set_align(8);

    /* races run */
    if (g_language == LANGUAGE_JAPANESE) {
        font_print_set_pos(367.0f, (f32)(y2 + 14));
        font_print_set_color((GXColor){0xA0, 0xFF, 0x00, 0xFF});
        font_print_set_align(8);
        font_printf_fit_width("%s", 50.0f, s_text_participating[g_language]);
        font_print_set_pos(474.0f, (f32)(y2 + 14));
        font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
        font_print_set_align(10);
        if (g_language == LANGUAGE_JAPANESE || row->plays[ax_course_index(s_course_banner)] < 2) {
            font_printf_fit_width("%d%s", 50.0f, row->plays[ax_course_index(s_course_banner)], s_text_times[g_language]);
        } else {
            font_printf_fit_width("%d%ss", 50.0f, row->plays[ax_course_index(s_course_banner)], s_text_times[g_language]);
        }
    } else {
        font_print_set_pos(361.0f, (f32)(y2 + 14));
        font_print_set_color((GXColor){0xA0, 0xFF, 0x00, 0xFF});
        font_print_set_align(8);
        font_printf_fit_width("%s", 65.0f, s_text_participating[g_language]);
        font_print_set_pos(479.0f, (f32)(y2 + 14));
        font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
        font_print_set_align(10);
        if (g_language == LANGUAGE_JAPANESE || row->plays[ax_course_index(s_course_banner)] < 2) {
            font_printf_fit_width("%d%s", 50.0f, row->plays[ax_course_index(s_course_banner)], s_text_times[g_language]);
        } else {
            font_printf_fit_width("%d%ss", 54.0f, row->plays[ax_course_index(s_course_banner)], s_text_times[g_language]);
        }
    }

    /* first places */
    if (g_language == LANGUAGE_JAPANESE) {
        font_print_set_pos(481.0f, (f32)(y2 + 14));
        font_print_set_color((GXColor){0xA0, 0xFF, 0x00, 0xFF});
        font_print_set_align(8);
        font_printf_fit_width("%s", 50.0f, s_text_first_place[g_language]);
        font_print_set_pos(588.0f, (f32)(y2 + 14));
        font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
        font_print_set_align(10);
        if (g_language == LANGUAGE_JAPANESE || row->wins[ax_course_index(s_course_banner)] < 2) {
            font_printf_fit_width("%d%s", 50.0f, row->wins[ax_course_index(s_course_banner)], s_text_times_2[g_language]);
        } else {
            font_printf_fit_width("%d%ss", 50.0f, row->wins[ax_course_index(s_course_banner)], s_text_times_2[g_language]);
        }
    } else {
        font_print_set_pos(479.0f, (f32)(y2 + 14));
        font_print_set_color((GXColor){0xA0, 0xFF, 0x00, 0xFF});
        font_print_set_align(8);
        font_printf_fit_width("%s", 50.0f, s_text_first_place[g_language]);
        font_print_set_pos(592.0f, (f32)(y2 + 14));
        font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
        font_print_set_align(10);
        if (g_language == LANGUAGE_JAPANESE || row->wins[ax_course_index(s_course_banner)] < 2) {
            font_printf_fit_width("%d%s", 50.0f, row->wins[ax_course_index(s_course_banner)], s_text_times_2[g_language]);
        } else {
            font_printf_fit_width("%d%ss", 62.0f, row->wins[ax_course_index(s_course_banner)], s_text_times_2[g_language]);
        }
    }

    /* best place */
    if (g_language == LANGUAGE_JAPANESE) {
        if (row->best[ax_course_index(s_course_banner)] == 0) {
            sprintf(text, "---");
        } else {
            sprintf(text, "%2d", row->best[ax_course_index(s_course_banner)]);
        }
        font_print_set_pos(367.0f, (f32)(y2 + 28));
        font_print_set_color((GXColor){0xA0, 0xFF, 0x00, 0xFF});
        font_print_set_align(8);
        font_printf_fit_width("%s", 50.0f, s_text_best_result[g_language]);
        font_print_set_pos(474.0f, (f32)(y2 + 28));
        font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
        font_print_set_align(10);
        font_printf_fit_width("%s%s%s", 50.0f, text, font_ordinal_suffix_cur(row->best[ax_course_index(s_course_banner)]),
                   s_text_place[g_language]);
    } else {
        if (row->best[ax_course_index(s_course_banner)] == 0) {
            sprintf(text, "---");
        } else {
            sprintf(text, "%2d", row->best[ax_course_index(s_course_banner)]);
        }
        font_print_set_pos(362.0f, (f32)(y2 + 28));
        font_print_set_color((GXColor){0xA0, 0xFF, 0x00, 0xFF});
        font_print_set_align(8);
        font_printf_fit_width("%s", 67.0f, s_text_best_result[g_language]);
        font_print_set_pos(479.0f, (f32)(y2 + 28));
        font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
        font_print_set_align(10);
        font_printf_fit_width("%s%s%s", 54.0f, text, font_ordinal_suffix_cur(row->best[ax_course_index(s_course_banner)]),
                   s_text_place[g_language]);
    }

    /* winning rate */
    if (g_language == LANGUAGE_JAPANESE) {
        if (row->plays[ax_course_index(s_course_banner)] != 0) {
            plays = (f32)row->plays[ax_course_index(s_course_banner)];
            sprintf(text, "%d",
                    (u32)(0.5f + 100.0f * ((f32)row->wins[ax_course_index(s_course_banner)] / plays)));
        } else {
            sprintf(text, "0");
        }
        font_print_set_pos(481.0f, (f32)(y2 + 28));
        font_print_set_color((GXColor){0xA0, 0xFF, 0x00, 0xFF});
        font_print_set_align(8);
        font_printf_fit_width("%s", 50.0f, s_text_winning_rate[g_language]);
        font_print_set_pos(588.0f, (f32)(y2 + 28));
        font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
        font_print_set_align(10);
        font_printf_fit_width("%s%s", 50.0f, text, s_text_percent[g_language]);
        return;
    }
    if (row->plays[ax_course_index(s_course_banner)] != 0) {
        plays = (f32)row->plays[ax_course_index(s_course_banner)];
        sprintf(text, "%d", (u32)(0.5f + 100.0f * ((f32)row->wins[ax_course_index(s_course_banner)] / plays)));
    } else {
        sprintf(text, "0");
    }
    font_print_set_pos(482.0f, (f32)(y2 + 28));
    font_print_set_color((GXColor){0xA0, 0xFF, 0x00, 0xFF});
    font_print_set_align(8);
    font_printf_fit_width("%s", 61.0f, s_text_winning_rate[g_language]);
    font_print_set_pos(593.0f, (f32)(y2 + 28));
    font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
    font_print_set_align(10);
    font_printf_fit_width("%s%s", 50.0f, text, s_text_percent[g_language]);
}

/* One of the four panels of the challenger screens (row->slot: 0 / 1 top left / right, 2 / 3 bottom; the
 * panel of the arcade player pulses): the player's state ("Selecting a mode.", "Waiting for challengers.",
 * "NO CARD", "... is playing"), or the player's number and name, pilot rank and licence, and per arcade
 * course the races run and the best place. For the arcade player's own empty panel it stores the panel's
 * position in g_sel_own_panel_x / _y. */
/* @orig sel 0x0001D314 */
void sel_challenger_panel_disp(SelEntryRow* row) {
    char text[0x100];
    FontSprite sprite;
    GXColor add;
    s32 x;
    s32 y;
    s32 ty;
    s32 ty0;
    s32 k;

    /* Place the panel in one of the four corners. */
    x = 0x142;
    if (row->slot % 2 == 0) {
        x = 0x4E;
    }
    y = 0x10B;
    if (row->slot / 2 == 0) {
        y = 0x45;
    }
    /* The panel frame; the panel whose slot is the own player (ax_link_get_own_player) pulses. */
    sprite = g_font_sprite_default;
    sprite.flags = 5;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAC, 0x2B);
    if (row->slot == ax_link_get_own_player()) {
        add = (GXColor){0x00, 0x00, 0x00, 0x00};
        add.r = (u8)(s32)(120.0 * fabs(mathutil_sin((s16)(g_frame_counter << 9))));
        add.g = (u8)(s32)(80.0 * fabs(mathutil_sin((s16)(g_frame_counter << 9))));
        sprite.color_add = add;
    }
    sprite.x = (f32)x;
    sprite.y = (f32)y;
    sprite_put_frame(&sprite, 240.0f, 142.0f, 8.0f, 8.0f);
    /* No mode chosen yet: show the selecting-mode message. */
    if (row->mode_selected == 0) {
        font_print_reset();
        font_print_set_align(9);
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_pos((f32)(x + 0x78), (f32)(y + 0x47));
        font_print_set_scale(0.5833333f, 0.5833333f);
        font_print_set_space_scale(0.5f);
        font_printf(s_text_selecting_mode[g_language], row->port + 1);
        return;
    }
    /* Not entered yet: the standby screen shows the waiting text; the wait screen shows the own player's entry
     * number, the other players the waiting text. */
    if (row->entered == 0) {
        font_print_reset();
        font_print_set_align(9);
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_pos((f32)(x + 0x78), (f32)(y + 0x47));
        font_print_set_scale(0.5833333f, 0.5833333f);
        font_print_set_space_scale(0.5f);
        if (g_game_submode == SMD_SEL_CHALLENGER_STANDBY) {
            font_printf(s_text_waiting_challengers[g_language], row->port + 1);
            return;
        }
        /* Own arcade player with no entry yet: show the entry number and record the panel centre. */
        if (row->port == ax_link_get_own_player()) {
            font_printf(s_text_entry_number[g_language], row->port + 1);
            g_sel_own_panel_x = (row->slot % 2 == 0) ? 0xC6 : 0x1BA;
            if (row->slot / 2 == 0) {
                g_sel_own_panel_y = 0x8C;
            } else {
                g_sel_own_panel_y = 0x152;
            }
            return;
        }
        font_printf(s_text_waiting_challengers[g_language], row->port + 1);
        return;
    }
    /* No card: show the NO CARD line. */
    if (row->has_card == 0) {
        font_print_reset();
        font_print_set_align(9);
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_pos((f32)(x + 0x78), (f32)(y + 0x47));
        font_print_set_scale(0.5833333f, 0.5833333f);
        font_print_set_space_scale(0.5f);
        font_printf(s_text_no_card[g_language], row->port + 1);
        return;
    }
    /* Cannot join: show the grey cannot-join line. */
    if (row->can_join == 0) {
        font_print_reset();
        font_print_set_align(9);
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_pos((f32)(x + 0x78), (f32)(y + 0x47));
        font_print_set_scale(0.5833333f, 0.5833333f);
        font_print_set_color((GXColor){0x60, 0x60, 0x60, 0xFF});
        font_print_set_space_scale(0.5f);
        font_printf(s_text_cannot_join[g_language], row->port + 1);
        return;
    }
    /* Otherwise the full panel: the player's number and name. */
    font_print_reset();
    font_print_set_align(8);
    font_print_set_gap(0.0f, 4.0f);
    font_print_set_scale(0.45833334f, 0.5f);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    ty = y + 15;
    font_print_set_color((GXColor){0xA0, 0xFF, 0x00, 0xFF});
    font_print_set_pos((f32)(x + 10), (f32)ty);
    font_printf("No.%d ", row->port + 1);
    font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
    font_printf(s_fmt_text_line, row->name);
    /* Pilot rank line. */
    ty = (s32)((f32)ty + 14.0f);
    font_print_set_color((GXColor){0xA0, 0xFF, 0x00, 0xFF});
    font_print_set_align(8);
    font_print_set_pos((f32)(x + 10), (f32)ty);
    font_printf("%s", s_text_pilot_rank[g_language]);
    font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
    font_print_set_align(10);
    font_print_set_pos((f32)(x + 0xE6), (f32)ty);
    font_printf("");
    font_print_set_pos((f32)(x + 0xEA), (f32)ty);
    font_print_set_align(10);
    sprite = g_font_sprite_default;
    /* Draw the pilot rank cell and the sample rank text. */
    sprite.id = BITMAP_ID(BITMAP_CTGR_RANK, 0x00);
    sprite.x = (f32)(x + 0x71);
    sprite.y = (f32)ty;
    sprite.z = 0.0f;
    sprite.flags = 10;
    sprite.scale_x = 0.7f;
    sprite.scale_y = 0.7f;
    font_print_fit_width(s_text_sample_entry_rank, 110.0f);
    sprite_put_cell20(&sprite, 0);
    ty = (s32)((f32)ty + 28.0f);
    ty0 = ty;
    font_print_set_scale(0.5f, 0.5f);
    /* Print each arcade course name in the left column. */
    for (k = 0; k < SEL_ENTRY_COURSE_NUM; k++) {
        font_print_set_pos((f32)(x + 10), (f32)ty);
        font_print_set_space_scale(0.5f);
        font_print_set_align(8);
        font_print_set_color((GXColor){0xA0, 0xFF, 0x00, 0xFF});
        font_printf_fit_width("%s", 80.0f, s_ax_course_names[k][g_language]);
        font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
        font_print_set_color((GXColor){0xA0, 0xFF, 0x00, 0xFF});
        font_print_set_space_scale(1.0f);
        ty = (s32)((f32)ty + 14.0f);
    }
    font_print_set_align(8);
    /* Japanese layout: the races run per course, then the best place per course. */
    if (g_language == LANGUAGE_JAPANESE) {
        ty0 = (s32)((f32)ty0 - 14.0f);
        font_print_set_pos((f32)(x + 0x66 - 6), (f32)ty0);
        font_printf_fit_width("%s", 70.0f, s_text_race_entries[g_language]);
        ty = (s32)((f32)ty0 + 14.0f);
        for (k = 0; k < SEL_ENTRY_COURSE_NUM; k++) {
            font_print_set_pos((f32)(x + 0x66), (f32)ty);
            sprintf(text, "%3d", row->plays[k]);
            if (g_language == LANGUAGE_JAPANESE || row->plays[k] < 2) {
                font_print_set_align(8);
                font_print_set_color((GXColor){0xA0, 0xFF, 0x00, 0xFF});
                font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
                font_printf_fit_width("%s", 36.0f, text);
                font_print_set_color((GXColor){0xA0, 0xFF, 0x00, 0xFF});
                font_printf_fit_width("%s", 28.0f, s_text_times[g_language]);
            } else {
                font_print_set_align(8);
                font_print_set_color((GXColor){0xA0, 0xFF, 0x00, 0xFF});
                font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
                font_printf_fit_width("%s", 36.0f, text);
                font_print_set_color((GXColor){0xA0, 0xFF, 0x00, 0xFF});
                font_printf_fit_width("%ss", 28.0f, s_text_times[g_language]);
            }
            ty = (s32)((f32)ty + 14.0f);
        }
        font_print_set_pos((f32)(x + 0xBC - 6), (f32)ty0);
        font_printf_fit_width("%s", 59.0f, s_text_best_result[g_language]);
        ty = (s32)((f32)ty0 + 14.0f);
        for (k = 0; k < SEL_ENTRY_COURSE_NUM; k++) {
            font_print_set_pos((f32)(x + 0xBC), (f32)ty);
            /* A course with no recorded place shows as ---. */
            if (row->best[k] == 0) {
                sprintf(text, "---");
            } else {
                sprintf(text, "%2d", row->best[k]);
            }
            font_print_set_align(8);
            font_print_set_color((GXColor){0xA0, 0xFF, 0x00, 0xFF});
            font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
            font_printf_fit_width("%s%s", 24.0f, text, font_ordinal_suffix_cur(row->best[k]));
            font_print_set_color((GXColor){0xA0, 0xFF, 0x00, 0xFF});
            font_printf_fit_width("%s", 28.0f, s_text_place[g_language]);
            ty = (s32)((f32)ty + 14.0f);
        }
    } else {
        /* Other languages: the same two columns at other positions. */
        ty0 = (s32)((f32)ty0 - 14.0f);
        font_print_set_pos((f32)(x + 0x60), (f32)ty0);
        font_printf_fit_width("%s", 70.0f, s_text_race_entries[g_language]);
        ty = (s32)((f32)ty0 + 14.0f);
        /* Non-Japanese: print races run per course, with a plural suffix for two or more. */
        for (k = 0; k < SEL_ENTRY_COURSE_NUM; k++) {
            font_print_set_pos((f32)(x + 0x5E), (f32)ty);
            sprintf(text, "%3d", row->plays[k]);
            if (g_language == LANGUAGE_JAPANESE || row->plays[k] < 2) {
                font_print_set_align(8);
                font_print_set_color((GXColor){0xA0, 0xFF, 0x00, 0xFF});
                font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
                font_printf_fit_width("%s", 36.0f, text);
                font_print_set_color((GXColor){0xA0, 0xFF, 0x00, 0xFF});
                font_printf_fit_width("%s", 39.0f, s_text_times[g_language]);
            } else {
                font_print_set_align(8);
                font_print_set_color((GXColor){0xA0, 0xFF, 0x00, 0xFF});
                font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
                font_printf_fit_width("%s", 36.0f, text);
                font_print_set_color((GXColor){0xA0, 0xFF, 0x00, 0xFF});
                font_printf_fit_width("%ss", 39.0f, s_text_times[g_language]);
            }
            ty = (s32)((f32)ty + 14.0f);
        }
        font_print_set_pos((f32)(x + 0xAE), (f32)ty0);
        font_print_set_space_scale(0.5f);
        font_printf_fit_width("%s", 66.0f, s_text_best_result[g_language]);
        font_print_set_space_scale(1.0f);
        ty = (s32)((f32)ty0 + 14.0f);
        /* Non-Japanese: print the best place for each arcade course. */
        for (k = 0; k < SEL_ENTRY_COURSE_NUM; k++) {
            font_print_set_pos((f32)(x + 0xAE), (f32)ty);
            if (row->best[k] == 0) {
                sprintf(text, "---");
            } else {
                sprintf(text, "%2d", row->best[k]);
            }
            font_print_set_align(8);
            font_print_set_color((GXColor){0xA0, 0xFF, 0x00, 0xFF});
            font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
            font_printf_fit_width("%s%s", 24.0f, text, font_ordinal_suffix_cur(row->best[k]));
            font_print_set_color((GXColor){0xA0, 0xFF, 0x00, 0xFF});
            font_printf_fit_width("%s", 28.0f, s_text_place[g_language]);
            ty = (s32)((f32)ty + 14.0f);
        }
    }
}

/* The header picture of the challenger screens (sel_challenger_disp). */
/* @orig sel 0x0001E398 */
void sel_challenger_header_disp(void) {
    FontSprite sprite;

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SEL, 0x17);
    sprite.x = 167.0f;
    sprite.y = 38.0f;
    sprite.z = 90.0f;
    sprite.flags = 10;
    sprite_put(&sprite);
}

/* Display task of SMD_SEL_CARD_ALL ("SelCardAllDisp"): the screen of the arcade card questions. The
 * screen kind comes from sel_card_all_kind; when it changes, the previous one slides out over 10 frames
 * (s_card_fade) while the new one slides in. */
/* @orig sel 0x0001E41C */
void sel_card_all_disp(void* arg) {
    s32 prev;
    s32 fade;

    (void)arg;
    prev = s_card_kind;
    s_card_kind = sel_card_all_kind(0, 0, 1);
    if (prev != s_card_kind) {
        s_card_prev_kind = prev;
        s_card_fade = 10;
    }
    fade = s_card_fade - 1;
    s_card_fade = fade > 0 ? fade : 0;
    sel_disp_bg(1);
    sel_disp_timer();
    sel_card_all_title_disp(s_card_texts[0][g_language]);
    sel_card_all_bg_disp();
    sel_card_screen_disp(s_card_kind, s_card_fade, 0, 1.0f);
    if (s_card_kind >= 12 && s_card_kind <= 18) {
        sel_card_screen_disp(s_card_prev_kind, 0, 0, 0.5f + 0.5f * (f32)s_card_fade / 10.0f);
    } else {
        sel_card_screen_disp(s_card_prev_kind, s_card_fade, 1, 1.0f);
    }
    sel_card_lever_disp(s_card_kind, s_card_prev_kind, s_card_fade);
    sel_card_message_disp(s_card_kind, s_card_fade, 0);
    sel_memcard_bar_disp();
}

/* The screen kind of the card questions for step `step` of the card scene (`alt`: the variant of the
 * steps 9..12); 7 while not `active`, 999 for the steps without a screen. */
/* @orig sel 0x0001E57C */
s32 sel_card_all_kind(s32 step, s32 alt, s32 active) {
    if (active == 0) {
        return 7;
    }
    switch ((u32)step) {
        case 0:
            return 1;
        case 1:
            return 100;
        case 2:
            return 3;
        case 4:
            return 5;
        case 5:
            return 2;
        case 6:
            return 6;
        case 8:
            return 16;
        case 9:
            if (alt != 0) {
                return 109;
            }
            return 108;
        case 10:
            if (alt != 0) {
                return 9;
            }
            return 8;
        case 11:
            if (alt != 0) {
                return 111;
            }
            return 110;
        case 12:
            if (alt != 0) {
                return 11;
            }
            return 10;
        case 13:
            return 12;
        case 14:
            return 13;
        case 15:
            return 101;
        case 18:
            return 15;
        case 19:
            return 17;
        case 20:
            return 18;
        default:
            return 999;
    }
}

/* The title of the card questions (top centre). */
/* @orig sel 0x0001E67C */
void sel_card_all_title_disp(const char* text) {
    font_print_reset();
    font_print_set_pos(320.0f, 27.0f);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_align(1);
    font_print_set_scale(0.6666667f, 0.6666667f);
    font_print_set_space_scale(0.5f);
    font_printf(text);
}

/* Fills the question window of the screen kind `kind` (1..3, 5..7, 100, 101; the texts of s_card_texts).
 * Returns FALSE for the kinds without a window. */
/* @orig sel 0x0001E6F4 */
s32 sel_card_screen_setup(s32 kind, SelCardScreen* screen) {
    mem_set_fast(screen, 0, sizeof(*screen));
    if (!((u32)(kind - 100) <= 1 || (u32)(kind - 1) <= 2 || (u32)(kind - 5) <= 1 || kind == 7)) {
        return FALSE;
    }
    switch (kind) {
        case 1:
        case 100:
        case 101:
            screen->title = s_card_texts[1][g_language];
            screen->buttons[0].title = s_card_texts[2][g_language];
            screen->buttons[1].title = s_card_texts[3][g_language];
            screen->buttons[0].text = "";
            screen->buttons[1].text = "";
            screen->buttons[0].icon = 6;
            screen->buttons[1].icon = 7;
            if (kind == 1) {
                screen->slide = 1;
            } else if (kind == 100) {
                screen->buttons[0].anim = 1;
                screen->buttons[1].anim = 2;
            } else if (kind == 101) {
                screen->slide = 2;
                screen->buttons[0].anim = 2;
                screen->buttons[1].anim = 1;
            }
            break;
        case 2:
            screen->buttons[0].text = s_card_texts[4][g_language];
            screen->buttons[0].icon = 10;
            break;
        case 3:
            screen->title = s_card_texts[5][g_language];
            screen->buttons[0].text = s_card_texts[6][g_language];
            screen->buttons[0].icon = 10;
            break;
        case 5:
            screen->title = s_card_texts[5][g_language];
            screen->buttons[0].text = s_card_texts[7][g_language];
            screen->buttons[0].icon = 10;
            break;
        case 6:
            screen->title = s_card_texts[5][g_language];
            screen->buttons[0].text = s_card_texts[8][g_language];
            screen->buttons[0].icon = 10;
            break;
        case 7:
            screen->slide = 1;
            screen->title = s_card_texts[9][g_language];
            screen->buttons[1].title = s_card_texts[10][g_language];
            screen->buttons[1].text = "";
            screen->buttons[1].icon = 7;
            break;
    }
    return TRUE;
}

/* The question window of the screen kind `kind` (sel_card_screen_setup): the frame, the title and its buttons. With
 * `leaving` set only a window that slides in (slide 2) is drawn, sliding back out with `fade` (10 .. 0);
 * else a window that slides out (slide 1) moves left with `fade`. */
/* @orig sel 0x0001E9CC */
void sel_card_screen_disp(s32 kind, s32 fade, s32 leaving, f32 alpha) {
    SelCardScreen screen;
    FontSprite sprite;
    f32 x;
    f32 t;
    f32 d;
    s32 shift;

    /* Build the window for this screen kind; kinds without a window draw nothing. */
    if (!sel_card_screen_setup(kind, &screen)) {
        return;
    }
    /* Compute the horizontal shift for the slide-in/slide-out animation. */
    if (leaving != 0) {
        if (screen.slide != 2) {
            return;
        }
        shift = (s32)(640.0f * (f32)(10 - fade) / 10.0f);
    } else if (screen.slide == 1) {
        shift = (s32)(-640.0f * (f32)fade / 10.0f);
    } else {
        shift = 0;
    }
    x = 320.0f + (f32)shift;
    /* Draw the tiled frame of the window. */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x26);
    sprite.x = x;
    sprite.y = 67.0f;
    sprite.z = 80.0f;
    sprite.alpha = sprite.alpha * alpha;
    sprite.flags = 6;
    sprite_put_frame_tiled(&sprite, 0x1E, 0x1E, (s32)500.0f, (s32)275.0f);
    /* A dark teal see-through panel inside the frame. */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_COM, 0x12);
    sprite.x = x;
    sprite.y = 67.0f;
    sprite.z = 90.0f;
    sprite.scale_x = sprite.scale_x * (494.0f / (f32)bitmap_get_width(BITMAP_ID(BITMAP_CTGR_COM, 0x12)));
    sprite.alpha = 0.5f * alpha;
    sprite.color.r = 0x28;
    sprite.color.g = 0x50;
    sprite.color.b = 0x50;
    sprite.flags = 6;
    sprite.scale_y = sprite.scale_y * (269.0f / (f32)bitmap_get_height(sprite.id));
    sprite_put(&sprite);
    /* Print the window title, centered on the window. */
    if (screen.title != NULL) {
        font_print_reset();
        font_print_set_pos(x, 90.0f);
        font_print_set_align(1);
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_space_scale(0.5f);
        font_print_set_scale(0.8333333f, 0.8333333f);
        font_print_set_gap(-1.0f, 0.0f);
        font_print_set_alpha(alpha);
        font_print_set_color((GXColor){0x00, 0xFF, 0xFF, 0x00});
        font_print_set_vertex_func((void*)sprite_vtx_outline);
        font_print_set_vertex_param(1.0f);
        font_print(screen.title);
    }
    /* Place the two buttons at their default positions. */
    screen.buttons[0].x = shift;
    screen.buttons[0].y = 0x79;
    screen.buttons[0].height = 0x68;
    screen.buttons[0].icon_y = 0xB0;
    screen.buttons[1].x = shift;
    screen.buttons[1].y = 0xE8;
    screen.buttons[1].height = 0x50;
    screen.buttons[1].icon_y = 0x11E;
    if (leaving != 0) {
        screen.buttons[0].fade = 0;
        screen.buttons[1].fade = 0;
    } else {
        screen.buttons[0].fade = fade;
        screen.buttons[1].fade = fade;
    }
    /* With both buttons, an animation-1 button slides into place with its fade; a single button is moved to the
     * middle. */
    if (screen.buttons[0].text != NULL && screen.buttons[1].text != NULL) {
        if (screen.buttons[0].anim == 1) {
            t = (f32)screen.buttons[0].fade / 10.0f;
            t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
            d = 32.0f * (1.0f - t);
            screen.buttons[0].y = (s32)(121.0f + d);
            screen.buttons[0].icon_y = (s32)(176.0f + d);
        }
        if (screen.buttons[1].anim == 1) {
            t = (f32)screen.buttons[1].fade / 10.0f;
            t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
            d = 67.0f * (1.0f - t);
            screen.buttons[1].y = (s32)(232.0f - d);
            screen.buttons[1].icon_y = (s32)(286.0f - d);
        }
        sel_card_button_disp(&screen.buttons[0], alpha);
        sel_card_button_disp(&screen.buttons[1], alpha);
    } else if (screen.buttons[0].text != NULL) {
        screen.buttons[0].y = 0xAF;
        sel_card_button_disp(&screen.buttons[0], alpha);
    } else if (screen.buttons[1].text != NULL) {
        screen.buttons[1].y = 0xA0;
        screen.buttons[1].icon_y = 0xD6;
        sel_card_button_disp(&screen.buttons[1], alpha);
    }
}

/* A button of a card question window: with a title, a frame of `height` with the title, the button icon
 * (sel_card_icon_disp) and the text; without one, a plain frame with the icon and the text. Animation 1 draws it
 * in front and lit, animation 2 fades it in with `fade`. */
/* @orig sel 0x0001EF04 */
void sel_card_button_disp(SelCardButton* button, f32 alpha) {
    FontSprite sprite;
    f32 depth;
    f32 fade;
    f32 t;

    depth = 60.0f;
    fade = 1.0f;
    /* Animation 1: in front (depth 50 instead of 60). */
    if (button->anim == 1) {
        depth = 50.0f;
    }
    /* Animation 2: the button's strength is fade / 10, clamped to 0..1. */
    if (button->anim == 2) {
        t = (f32)button->fade / 10.0f;
        fade = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    }
    /* Titled button: frame, title, icon and text. */
    if (button->title != NULL) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x0F);
        sprite.x = 320.0f + (f32)button->x;
        sprite.y = (f32)button->y;
        sprite.z = 5.0f + depth;
        sprite.flags = 6;
        /* Lit title frame gets a brighter color. */
        if (button->anim == 1) {
            sprite.color_add.r = 0x80;
            sprite.color_add.g = 0x80;
            sprite.color_add.b = 0x80;
        }
        alpha = fade * alpha;
        sprite.alpha = alpha;
        sprite_put_frame_ex(&sprite, 424.0f, (f32)button->height, 8.0f, 8.0f, 31.0f, 8.0f);
        font_print_reset();
        font_print_set_pos(320.0f + (f32)button->x, (f32)(button->y + 6));
        font_print_set_align(1);
        font_print_set_scale(0.7083333f, 0.7083333f);
        font_print_set_color((GXColor){0xFF, 0xF2, 0x00, 0x00});
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_space_scale(0.5f);
        font_print_set_vertex_func((void*)sprite_vtx_outline);
        font_print_set_vertex_param(1.0f);
        font_print_set_alpha(alpha);
        font_print_set_z(depth - 5.0f);
        /* Squeeze the title to fit the frame width. */
        font_print_fit_width(button->title, 394.0f);
        /* The icon, left of the text. */
        sel_card_icon_disp(button->icon, button->x + 0xB8, button->icon_y, (s32)depth, alpha);
        font_print_reset();
        font_print_set_pos((f32)(button->x + 0xF5), (f32)(button->y + 0x30));
        font_print_set_align(8);
        font_print_set_scale(0.5416667f, 0.5416667f);
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_space_scale(0.5f);
        font_print_set_vertex_func((void*)sprite_vtx_outline);
        font_print_set_vertex_param(1.0f);
        font_print_set_alpha(alpha);
        font_print_set_z(depth - 5.0f);
        font_print(button->text);
    } else {
        /* Plain button: frame, icon and text without a title. */
        sprite = g_font_sprite_default;
        alpha = fade * alpha;
        sprite.id = BITMAP_ID(BITMAP_CTGR_COM, 0x0C);
        sprite.z = 5.0f + depth;
        sprite.x = 320.0f + (f32)button->x;
        sprite.y = (f32)button->y;
        sprite.flags = 6;
        sprite.alpha = alpha;
        sprite_put_frame(&sprite, 424.0f, 80.0f, 8.0f, 8.0f);
        /* Draw the icon beside the text. */
        sel_card_icon_disp(button->icon, button->x + 0xB8, button->y + 0x26, (s32)depth, alpha);
        font_print_reset();
        font_print_set_pos((f32)(button->x + 0xF5), (f32)(button->y + 0x26));
        font_print_set_align(8);
        font_print_set_scale(0.5416667f, 0.5416667f);
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_space_scale(0.5f);
        font_print_set_vertex_func((void*)sprite_vtx_outline);
        font_print_set_vertex_param(1.0f);
        font_print_set_alpha(alpha);
        font_print_set_z(depth - 5.0f);
        font_print(button->text);
    }
}

/* The lever and the two choices (sel_card_choices_disp) of the card screen kinds 8..11 and 108..111; it wobbles while
 * the kind stays, and the choices slide in with `fade` when the kind was entered, or fade out (dimmed)
 * when the previous kind had them. */
/* @orig sel 0x0001F3B8 */
void sel_card_lever_disp(s32 kind, s32 prev, s32 fade) {
    f32 alpha;
    u32 flags;
    s32 x;
    s32 angle;

    x = 0;
    angle = 0;
    alpha = 1.0f;
    flags = 0;
    if ((u32)(kind - 8) <= 3 || (u32)(kind - 108) <= 2 || kind == 111) {
        if ((u32)(prev - 8) <= 3 || (u32)(prev - 108) <= 2 || prev == 111) {
            if (kind >= 100) {
                angle = (s32)(8192.0f * mathutil_sin((s16)(s32)(65536.0f * (f32)(fade % 20) / 20.0f)));
            } else {
                angle = (s32)(-8192.0f * mathutil_sin((s16)(s32)(65536.0f * (f32)(fade % 20) / 20.0f)));
            }
        } else {
            x = (s32)(-640.0f * (f32)fade / 10.0f);
        }
    } else {
        if (!((u32)(prev - 8) <= 3 || (u32)(prev - 108) <= 2 || prev == 111)) {
            return;
        }
        kind = prev;
        flags = SEL_CARD_CHOICE_DIM;
        alpha = 0.5f + 0.5f * (f32)fade / 10.0f;
    }
    sel_ax_lever_disp(x, (s16)angle);
    switch (kind) {
        case 8:
            flags |= SEL_CARD_CHOICE_ALT | SEL_CARD_CHOICE_RIGHT | SEL_CARD_CHOICE_COINS_CREATE;
            break;
        case 9:
            flags |= SEL_CARD_CHOICE_ALT | SEL_CARD_CHOICE_RIGHT;
            break;
        case 10:
            flags |= SEL_CARD_CHOICE_RIGHT | SEL_CARD_CHOICE_COINS_RENEW;
            break;
        case 11:
            flags |= SEL_CARD_CHOICE_RIGHT;
            break;
        case 108:
            flags |= SEL_CARD_CHOICE_ALT | SEL_CARD_CHOICE_COINS_CREATE;
            break;
        case 109:
            flags |= SEL_CARD_CHOICE_ALT;
            break;
        case 110:
            flags |= SEL_CARD_CHOICE_COINS_RENEW;
            break;
    }
    sel_card_choices_disp(x, flags, alpha);
}

/* The two choices of the card lever screens (left at 165, right at 475, shifted by x): frames, the lit
 * choice (SEL_CARD_CHOICE_RIGHT: the right one) pulsing unless dimmed, their pictures and captions, and
 * on the right one the coins needed (the number 0 and "You need %d coin(s) ..."). */
/* @orig sel 0x0001F688 */
void sel_card_choices_disp(s32 x, u32 flags, f32 alpha) {
    /* Left and right choice x positions, and per-language caption offsets. */
    static const f32 choice_x[2] = {165.0f, 475.0f};
    static const s32 caption_dy[SEL_LANGUAGE_NUM] = {5, 0, 0, 0, 0, 0};
    FontSprite base;
    FontSprite sprite;
    char text[16];
    f32 half;
    s32 i;
    u32 id;

    for (i = 0; i < 2; i++) {
        base = g_font_sprite_default;
        base.alpha = alpha;
        base.x = (f32)x + choice_x[i];
        sprite = base;
        /* Draw the tiled frame around the choice. */
        sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x26);
        sprite.y = 86.0f;
        sprite.z = 80.0f;
        sprite.flags = 6;
        sprite_put_frame_tiled(&sprite, 0x1E, 0x1E, (s32)220.0f, (s32)240.0f);
        /* A see-through panel inside the frame; its colour follows. */
        sprite = base;
        sprite.y = 92.0f;
        sprite.id = BITMAP_ID(BITMAP_CTGR_COM, 0x12);
        sprite.z = 90.0f;
        sprite.scale_x = sprite.scale_x * (214.0f / (f32)bitmap_get_width(BITMAP_ID(BITMAP_CTGR_COM, 0x12)));
        sprite.alpha = sprite.alpha * 0.5f;
        sprite.scale_y = sprite.scale_y * (230.0f / (f32)bitmap_get_height(sprite.id));
        /* The lit choice (the right one with SEL_CARD_CHOICE_RIGHT, else the left) pulses, or is a steady teal with
         * SEL_CARD_CHOICE_DIM; the other stays black. */
        if (((flags & SEL_CARD_CHOICE_RIGHT) && i == 1) || (!(flags & SEL_CARD_CHOICE_RIGHT) && i == 0)) {
            if (flags & SEL_CARD_CHOICE_DIM) {
                sprite.color.r = 0x50;
                sprite.color.g = 0xA0;
                sprite.color.b = 0xA0;
            } else {
                sprite.color.r = (u8)(s32)(40.0f + 40.0f * mathutil_sin((s16)(s32)(
                                                             65536.0f * (f32)((u32)g_frame_counter % 60) / 60.0f)));
                sprite.color.g = (u8)(s32)(80.0f + 80.0f * mathutil_sin((s16)(s32)(
                                                             65536.0f * (f32)((u32)g_frame_counter % 60) / 60.0f)));
                sprite.color.b = (u8)(s32)(80.0f + 80.0f * mathutil_sin((s16)(s32)(
                                                             65536.0f * (f32)((u32)g_frame_counter % 60) / 60.0f)));
            }
        } else {
            sprite.color.r = 0;
            sprite.color.g = 0;
            sprite.color.b = 0;
        }
        sprite.flags = 6;
        sprite_put(&sprite);
        sprite = base;
        sprite.y = 110.0f;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x1B) + (i == 0);
        sprite.z = 67.0f;
        sprite.flags = 6;
        sprite_put(&sprite);
        sprite = base;
        /* The picture of the choice (the other pair with SEL_CARD_CHOICE_ALT), lower in language 0. */
        if (flags & SEL_CARD_CHOICE_ALT) {
            id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x22) - (i == 0);
        } else {
            id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x13) - (i == 0);
        }
        sprite.id = id;
        sprite.z = 67.0f;
        sprite.flags = 10;
        sprite.y = 188.0f + (f32)caption_dy[g_language];
        sprite_put(&sprite);
        sprite = base;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x19);
        sprite.y = 260.0f;
        sprite.z = 70.0f;
        sprite.flags = 10;
        sprite_put(&sprite);
        if (i == 0) {
            sprite = base;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x07);
            sprite.y = 260.0f;
            sprite.z = 68.0f;
            sprite.flags = 10;
            sprite_put(&sprite);
        }
        /* Right choice with SEL_CARD_CHOICE_COINS_CREATE or _RENEW: the coin count (always 0), the coin picture and
         * the create or renew text. */
        if (i == 1 && ((flags & SEL_CARD_CHOICE_COINS_CREATE) || (flags & SEL_CARD_CHOICE_COINS_RENEW))) {
            /* The number and the coin picture (0x09) are centred together on the choice. */
            sprintf(text, "%d", 0);
            font_print_reset();
            font_print_set_font(0x27);
            font_print_set_gap(-10.0f, 0.0f);
            half = font_get_text_width(text);
            half = ((f32)bitmap_get_width(BITMAP_ID(BITMAP_CTGR_SELAF, 0x09)) + (half + 6.0f)) * 0.5f;
            font_print_set_pos(base.x - half, 248.0f);
            font_print_set_alpha(base.alpha);
            font_print(text);
            sprite = base;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x09);
            sprite.x = sprite.x + half;
            sprite.y = 248.0f;
            sprite.z = 68.0f;
            sprite.alpha = alpha;
            sprite.flags = sprite.flags | 7;
            sprite_put(&sprite);
            /* Draw the create or renew text under the coin count. */
            font_print_reset();
            font_print_add_flags(FONT_PRINT_FLAG_KERN);
            font_print_set_pos(base.x, 274.0f);
            font_print_set_align(1);
            font_print_set_scale(0.5416667f, 0.5416667f);
            font_print_set_space_scale(0.5f);
            font_print_set_alpha(alpha);
            font_print_set_vertex_func((void*)sprite_vtx_outline);
            font_print_set_vertex_param(1.0f);
            if (flags & SEL_CARD_CHOICE_COINS_CREATE) {
                font_printf_fit_width(s_card_texts[11][g_language], 180.0f, 0);
            } else {
                font_printf_fit_width(s_card_texts[12][g_language], 180.0f, 0);
            }
        }
    }
}

/* The message of the card screen kinds 12..18 (s_card_texts 13..18, kind 14: none) in a window in the
 * centre. `fade` and `arg2` are not read (the only caller, sel_card_all_disp, passes 0 as `arg2`). */
/* @orig sel 0x0001FEF4 */
void sel_card_message_disp(s32 kind, s32 fade, s32 arg2) {
    const char* text;
    s32 k;

    (void)fade;
    (void)arg2;
    if (kind - 12 < 0) {
        k = 0;
    } else {
        k = 6;
        if (kind - 12 <= 6) {
            k = kind - 12;
        }
    }
    /* port: the original leaves text unset for the kinds it does not draw */
    text = NULL;
    switch (k) {
        case 0:
            text = s_card_texts[13][g_language];
            break;
        case 1:
            text = s_card_texts[14][g_language];
            break;
        case 2:
            text = "";
            break;
        case 3:
            text = s_card_texts[15][g_language];
            break;
        case 4:
            text = s_card_texts[16][g_language];
            break;
        case 5:
            text = s_card_texts[17][g_language];
            break;
        case 6:
            text = s_card_texts[18][g_language];
            break;
    }
    if (kind - 12 >= 0 && kind - 12 <= 6) {
        font_print_reset();
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_pos(320.0f, 204.0f);
        font_print_set_z((f32)(0.005f - 0.0005));
        font_print_set_scale(0.625f, 0.625f);
        font_print_set_align(9);
        font_print_set_space_scale(0.5f);
        font_print_fit_width(text, 466.0f);
        font_draw_panel(NULL, 320.0f, 204.0f, 500.0f, 37.5f + font_get_text_height(text), 0.005f);
    }
}

/* The icon `icon` (1..19) of a card question button at (x, y), drawn at `depth`: the controller buttons
 * (A, B, the stick ...; the sheet 0x9F14, some blinking with 0x9F15) and the card pictures. */
/* @orig sel 0x000200D8 */
void sel_card_icon_disp(s32 icon, s32 x, s32 y, s32 depth, f32 alpha) {
    /* x shifts per language of the labels of icons 6 (label_dx_a) and 7 (label_dx_b). */
    static const s32 label_dx_a[SEL_LANGUAGE_NUM] = {-10, 0, 0, 0, 0, 0};
    static const s32 label_dx_b[SEL_LANGUAGE_NUM] = {-10, 0, 0, 0, 0, 0};
    FontSprite base;
    FontSprite sprite;

    base = g_font_sprite_default;
    base.x = (f32)x;
    base.y = (f32)y;
    base.z = (f32)depth;
    base.alpha = alpha;
    switch ((u32)icon) {
        /* Icons 1, 3, 4 and 6: picture 0x18, the pulsing picture 0x02 and a cell of the sheet 0x14; icon 6 adds a
         * label and a text. */
        case 1:
        case 3:
        case 4:
        case 6:
            sprite = base;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x18);
            sprite.flags = 10;
            sprite.x = sprite.x + -28.0f;
            sprite_put(&sprite);
            sprite = base;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x02);
            sprite.flags = 10;
            sprite.alpha =
                sprite.alpha *
                (0.5f +
                 0.5f * (1.0f + mathutil_sin((s16)(s32)(65536.0f * (f32)((u32)g_frame_counter % 120) / 120.0f))) *
                     0.5f);
            sprite_put(&sprite);
            sprite = base;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x14);
            sprite_grid_set(0, 0, 0x30, 0x30, 5, 1);
            if (icon == 1) {
                sprite_set_grid_cell(&sprite, sprite.id, 0, 0);
            } else if (icon == 3) {
                sprite_set_grid_cell(&sprite, sprite.id, 0, 2);
            } else if (icon == 4 || icon == 6) {
                sprite_set_grid_cell(&sprite, sprite.id, 0, 0);
            }
            sprite.flags = 10;
            sprite.x = sprite.x + 34.0f;
            sprite_put(&sprite);
            /* Icon 6: draw the label sprite and fit the caption text. */
            if (icon == 6) {
                sprite = base;
                sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x08);
                sprite.x = sprite.x + 89.0f;
                sprite.x = sprite.x + (f32)label_dx_a[g_language];
                sprite.flags = 9;
                sprite_put(&sprite);
                font_print_reset();
                font_print_add_flags(FONT_PRINT_FLAG_KERN);
                font_print_set_space_scale(0.5f);
                font_print_set_alpha(alpha);
                font_print_set_z(sprite.z);
                font_print_set_vertex_func((void*)sprite_vtx_outline);
                font_print_set_vertex_param(1.0f);
                if (g_language == LANGUAGE_JAPANESE) {
                    font_print_set_pos(320.0f + (f32)(x - 0xB3), 32.0f + sprite.y);
                } else {
                    font_print_set_pos(320.0f + (f32)(x - 0xB3), 32.0f + sprite.y - 12.0f);
                }
                font_print_set_align(1);
                font_print_set_scale(0.5f, 0.5f);
                font_print_fit_width(s_card_texts2[28][g_language], 390.0f);
            }
            break;
        /* Icons 2, 5 and 7: picture 0x18 with picture 0x07 at 70 % over it, the pulsing picture 0x02 and a cell of
         * the sheet 0x14; icon 7 adds a label. */
        case 2:
        case 5:
        case 7:
            sprite = base;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x18);
            sprite.flags = 10;
            sprite.x = sprite.x + -28.0f;
            sprite_put(&sprite);
            sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x07);
            sprite.scale_x = sprite.scale_x * 0.7f;
            sprite.scale_y = sprite.scale_y * 0.7f;
            sprite.z = sprite.z + -2.0f;
            sprite_put(&sprite);
            sprite = base;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x02);
            sprite.flags = 10;
            sprite.alpha =
                sprite.alpha *
                (0.5f +
                 0.5f * (1.0f + mathutil_sin((s16)(s32)(65536.0f * (f32)((u32)g_frame_counter % 120) / 120.0f))) *
                     0.5f);
            sprite_put(&sprite);
            sprite = base;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x14);
            sprite_grid_set(0, 0, 0x30, 0x30, 5, 1);
            if (icon == 2) {
                sprite_set_grid_cell(&sprite, sprite.id, 0, 0);
            } else if (icon == 5 || icon == 7) {
                sprite_set_grid_cell(&sprite, sprite.id, 2, 0);
            }
            sprite.flags = 10;
            sprite.x = sprite.x + 34.0f;
            sprite_put(&sprite);
            if (icon == 7) {
                sprite = base;
                sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x00);
                sprite.x = sprite.x + 89.0f;
                sprite.x = sprite.x + (f32)label_dx_b[g_language];
                sprite.flags = 9;
                sprite_put(&sprite);
            }
            break;
        /* Icons 8 to 11: a cell of the sheet 0x14, and over it a cell of 0x15 that blinks (shown in the second half
         * of every 60 frames). */
        case 8:
        case 9:
        case 10:
        case 11:
            sprite = base;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x14);
            sprite_grid_set(0, 0, 0x30, 0x30, 5, 1);
            sprite_set_grid_cell(&sprite, sprite.id, (icon == 9 || icon == 11) ? 1 : 0, 0);
            sprite.flags = 10;
            sprite_put(&sprite);
            if ((u32)g_frame_counter % 60 > 30) {
                /* the blinking stick / button over it */
                sprite = base;
                sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x15);
                sprite_grid_set(0, 0, 0x12, 0x10, 2, 1);
                sprite_set_grid_cell(&sprite, sprite.id, (icon == 8 || icon == 9) ? 1 : 0, 0);
                sprite.x = sprite.x + -18.0f;
                sprite.y = sprite.y + 2.0f;
                sprite.z = sprite.z + -2.0f;
                sprite_put(&sprite);
            }
            break;
        case 12:
        case 13:
        case 15:
            sprite = base;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x14);
            sprite_grid_set(0, 0, 0x30, 0x30, 5, 1);
            sprite_set_grid_cell(&sprite, sprite.id, 0, 0);
            sprite.flags = 10;
            sprite_put(&sprite);
            break;
        case 14:
            sprite = base;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x14);
            sprite_grid_set(0, 0, 0x30, 0x30, 5, 1);
            sprite_set_grid_cell(&sprite, sprite.id, 2, 0);
            sprite.flags = 10;
            sprite_put(&sprite);
            break;
        case 16:
            sprite = base;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x14);
            sprite_grid_set(0, 0, 0x30, 0x30, 5, 1);
            sprite_set_grid_cell(&sprite, sprite.id, 4, 0);
            sprite.flags = 10;
            sprite_put(&sprite);
            break;
        case 17:
            sprite = base;
            sprite.flags = 10;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x18);
            sprite_put(&sprite);
            sprite.scale_x = sprite.scale_x * 0.7f;
            sprite.scale_y = sprite.scale_y * 0.7f;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x07);
            sprite.z = sprite.z + -2.0f;
            sprite_put(&sprite);
            break;
        case 18:
            sprite = base;
            sprite.flags = 10;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x1A);
            sprite_put(&sprite);
            sprite.scale_x = sprite.scale_x * 0.7f;
            sprite.scale_y = sprite.scale_y * 0.7f;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x07);
            sprite.z = (f32)(depth - 2);
            sprite_put(&sprite);
            break;
        case 19:
            sprite = base;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x14);
            sprite_grid_set(0, 0, 0x30, 0x30, 5, 1);
            sprite_set_grid_cell(&sprite, sprite.id, 3, 0);
            sprite.flags = 10;
            sprite_put(&sprite);
            break;
        default:
            break;
    }
}

/* The memory card bar at the bottom of the card screens (sel_card_all_disp): the frame, the two side pictures, the
 * scrolling lights fading in and out at both ends, and the state of the memory card in slot B ("Now
 * Loading", the load errors, "Playing without the Memory Card" ...). */
/* @orig sel 0x000210F0 */
void sel_memcard_bar_disp(void) {
    FontSprite sprite;
    /* port: read through a volatile pointer, see below */
    u8 (*volatile game_load_requested)(void);
    f32 step;
    f32 alpha;
    s32 result;
    s32 side;
    s32 k;
    u32 mask;
    s16 height;
    u8 n;

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x39);
    sprite.x = 320.0f;
    sprite.y = 344.0f;
    sprite.z = 50.0f;
    sprite.flags = 6;
    sprite_put(&sprite);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x16);
    sprite.x = 150.0f;
    sprite.y = 407.0f;
    sprite.z = 30.0f;
    sprite.flags = 10;
    sprite_put(&sprite);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x1A);
    sprite.x = 500.0f;
    sprite.y = 407.0f;
    sprite.z = 30.0f;
    sprite.flags = 10;
    sprite_put(&sprite);
    /* the lights: n cells of the image's width / n pixels */
    n = (u8)bitmap_get_width(sprite.id);
    step = (f32)(bitmap_get_width(sprite.id) / n);
    for (side = 0; side < 2; side++) {
        mask = side == 0 ? 0x80000 : 0;
        for (k = 0; k < n; k++) {
            if (k < 10) {
                alpha = (f32)k / 10.0f;
            } else if (k > n - 10) {
                alpha = 1.0f - (f32)(k - (n - 10)) / 10.0f;
            } else {
                alpha = 1.0f;
            }
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x06);
            height = (s16)bitmap_get_height(BITMAP_ID(BITMAP_CTGR_SELAF, 0x06));
            sprite_set_sub_image(&sprite, sprite.id, (s16)(s32)(step * (f32)((u32)(g_frame_counter + k) % n)), 0,
                       (s16)(s32)step, height);
            if (side == 0) {
                sprite.x = 20.0f + step * (f32)(n - k);
            } else {
                sprite.x = 544.0f + (f32)k * step;
            }
            sprite.y = 379.0f;
            sprite.z = 20.0f;
            sprite.flags |= mask;
            sprite.alpha = alpha;
            sprite_put(&sprite);
        }
    }
    font_print_reset();
    font_print_set_pos(317.0f, 407.0f);
    font_print_set_align(9);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_space_scale(0.5f);
    font_print_set_scale(0.5833333f, 0.5833333f);
    if (g_memcard_boot_check == 0) {
        font_print_set_scale(0.5416667f, 0.5416667f);
        font_printf(s_card_texts2[19][g_language]);
        return;
    }
    font_print_set_z(1.0f);
    if (memcard_has_card(1) == 0) {
        s_memcard_bar_loaded = 0;
        if (sel_timer_is_off()) {
            font_printf(s_card_texts2[7][g_language]);
            return;
        }
        font_print_set_pos(320.0f, 427.0f);
        if (g_language != LANGUAGE_JAPANESE) {
            font_print_set_scale(0.45833334f, 0.45833334f);
        } else {
            font_print_set_scale(0.5416667f, 0.5416667f);
        }
        font_printf(s_card_texts2[17][g_language]);
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SELAF, 0x23);
        sprite.x = 320.0f;
        sprite.y = 374.0f;
        sprite.z = 40.0f;
        sprite.flags = 6;
        sprite_put(&sprite);
        return;
    }
    /* port: the original tests the address of sel_card_game_load_requested here instead of calling it (it is
     * never NULL), so this text is never shown */
    game_load_requested = sel_card_game_load_requested;
    if (sel_timer_is_off() && game_load_requested == NULL) {
        font_printf(s_card_texts2[7][g_language]);
        return;
    }
    if (CARDProbeEx(1, NULL, NULL) == CARD_RESULT_WRONGDEVICE) {
        if (g_language != LANGUAGE_JAPANESE) {
            font_print_set_pos(329.0f, 407.0f);
        }
        font_printf(s_card_texts2[6][g_language]);
        return;
    }
    if (memcard_get_busy() != 0 || memcard_card_ready(1) == 0) {
        font_printf(s_card_texts2[0][g_language]);
        return;
    }
    if (memcard_is_done() != 0 || sel_card_load_result() != 0) {
        s_memcard_bar_loaded = 1;
        font_print_set_gap(-2.0f, 0.9f);
        if (g_language != LANGUAGE_JAPANESE) {
            font_print_set_pos(317.0f, 417.0f);
        }
        font_printf(s_card_texts2[15][g_language]);
        return;
    }
    result = memcard_get_last_result();
    memcard_forget_game_card();
    switch (result) {
        case CARD_RESULT_BROKEN:
        case MEMCARD_RESULT_BROKEN_DATA:
            if (g_language != LANGUAGE_JAPANESE) {
                font_print_set_pos(335.0f, 407.0f);
                font_print_set_scale(0.5f, 0.5f);
            } else {
                font_print_set_scale(0.5416667f, 0.5416667f);
            }
            font_printf(s_card_texts2[3][g_language]);
            break;
        case CARD_RESULT_NOFILE:
            if (g_language != LANGUAGE_JAPANESE) {
                font_print_set_pos(329.0f, 407.0f);
                font_print_set_scale(0.5f, 0.5f);
            } else {
                font_print_set_scale(0.5f, 0.5f);
            }
            font_printf(s_card_texts2[2][g_language]);
            break;
        case CARD_RESULT_IOERROR:
            if (g_language != LANGUAGE_JAPANESE) {
                font_print_set_pos(328.0f, 407.0f);
                font_print_set_scale(0.45833334f, 0.45833334f);
            } else {
                font_print_set_scale(0.5833333f, 0.5833333f);
            }
            font_printf(s_card_texts2[5][g_language]);
            break;
        case CARD_RESULT_ENCODING:
            font_print_set_scale(0.5f, 0.5f);
            font_printf(s_card_texts2[4][g_language]);
            break;
        default:
            if (g_language != LANGUAGE_JAPANESE) {
                font_print_set_scale(0.5833333f, 0.5833333f);
            } else {
                font_print_set_scale(0.6666667f, 0.6666667f);
            }
            font_printf(s_card_texts2[1][g_language]);
            break;
    }
}

/* The set-up timer of the challenger standby (until sel_challenger_standby_done): a bar of 60 segments
 * along which a wave runs every 320 frames of the scene. */
/* @orig sel 0x00021978 */
void sel_challenger_timer_disp(void) {
    FontSprite sprite;
    s32 i;
    s32 x;
    s32 t;

    if (sel_challenger_standby_done()) {
        return;
    }
    s_standby_timer_shown = 1;
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELAC, 0x1A);
    sprite.flags = 9;
    sprite.y = 240.0f;
    sprite.z = 0.08f;
    x = 0x8C;
    for (i = 0; i < 60; i++) {
        t = (s32)((u32)g_submode_frame_count % 320) - i;
        sprite.x = (f32)x;
        sprite.scale_x = 1.0f;
        if (t > 0 && t < 20) {
            sprite.scale_y = mathutil_sqrt(20.0f / (f32)(t + 1));
            sprite.alpha = (f32)t / 20.0f;
        } else if (t > 220 && t < 240) {
            sprite.scale_y = mathutil_sqrt(20.0f / (f32)(241 - t));
            sprite.alpha = (f32)(240 - t) / 20.0f;
        } else if (t >= 20 && t <= 220) {
            sprite.scale_y = 1.0f;
            sprite.alpha = 1.0f;
        } else if (t <= 0 || t >= 240) {
            sprite.alpha = 0.0f;
        }
        sprite.scale_x = sprite.scale_x * 0.016666668f;
        sprite.u0 = (f32)i / 60.0f;
        sprite.u1 = (f32)(i + 1) / 60.0f;
        sprite_put(&sprite);
        x += 6;
    }
}

/* The text `text` of the module's text table (s_sel_texts) in `language`. */
/* @orig sel 0x00021C20 */
const char* sel_text(s16 text, s16 language) {
    return s_sel_texts[text][language];
}

/* The logo of the machine of the arcade player (left, at 76 / 91) through the noise effect: for the custom
 * machines 45..48 that of their base machine (or the custom logo), for the other custom ids the custom
 * logo. */
/* @orig sel 0x00021C44 */
void sel_machine_logo_ax_disp(s16 machine) {
    static const u32 logos[SEL_MACHINE_NUM] = {
        BITMAP_ID(0x21, 0x00), BITMAP_ID(0x2B, 0x00), BITMAP_ID(0x0F, 0x00), BITMAP_ID(0x15, 0x00),
        BITMAP_ID(0x0E, 0x00), BITMAP_ID(0x2C, 0x00), BITMAP_ID(0x06, 0x00), BITMAP_ID(0x0C, 0x00),
        BITMAP_ID(0x11, 0x00), BITMAP_ID(0x17, 0x00), BITMAP_ID(0x1B, 0x00), BITMAP_ID(0x27, 0x00),
        BITMAP_ID(0x0A, 0x00), BITMAP_ID(0x04, 0x00), BITMAP_ID(0x07, 0x00), BITMAP_ID(0x26, 0x00),
        BITMAP_ID(0x10, 0x00), BITMAP_ID(0x14, 0x00), BITMAP_ID(0x23, 0x00), BITMAP_ID(0x16, 0x00),
        BITMAP_ID(0x1F, 0x00), BITMAP_ID(0x29, 0x00), BITMAP_ID(0x1C, 0x00), BITMAP_ID(0x2A, 0x00),
        BITMAP_ID(0x13, 0x00), BITMAP_ID(0x2D, 0x00), BITMAP_ID(0x1A, 0x00), BITMAP_ID(0x19, 0x00),
        BITMAP_ID(0x08, 0x00), BITMAP_ID(0x05, 0x00), BITMAP_ID(0x0B, 0x00), BITMAP_ID(0x0D, 0x00),
        BITMAP_ID(0x24, 0x00), BITMAP_ID(0x1D, 0x00), BITMAP_ID(0x18, 0x00), BITMAP_ID(0x28, 0x00),
        BITMAP_ID(0x25, 0x00), BITMAP_ID(0x1E, 0x00), BITMAP_ID(0x12, 0x00), BITMAP_ID(0x22, 0x00),
        BITMAP_ID(0x20, 0x00),
    };
    FontSprite sprite;
    CustomMachine* customs;

    sprite = g_font_sprite_default;
    if ((u16)(machine - 45) <= 2 || machine == 48) {
        customs = sel_get_custom_machines();
        if (customs[machine - SEL_MACHINE_CUSTOM_FIRST].flags & CUSTOM_MACHINE_FLAG_PARTS) {
            sprite.id = BITMAP_ID(BITMAP_CTGR_CARDT_CUSTOM, 0x00);
        } else {
            sprite.id = logos[customs[machine - SEL_MACHINE_CUSTOM_FIRST].base_machine];
        }
    } else if (machine >= SEL_MACHINE_CUSTOM_FIRST) {
        sprite.id = BITMAP_ID(BITMAP_CTGR_CARDT_CUSTOM, 0x00);
    } else {
        sprite.id = logos[machine];
    }
    sprite.x = 76.0f;
    sprite.y = 91.0f;
    sprite.z = 50.0f;
    sprite.color = (GXColor){0x00, 0xFF, 0xFF, 0x00};
    sprite.flags = SPRITE_FLAG_VERTEX_FUNC;
    sprite.vertex_func = sel_noise_vertex_func;
    sprite.vertex_param = 1.0f;
    sprite_put(&sprite);
}

/* "Waiting for your opponent's decision." in the centre of the screen (arcade link). */
/* @orig sel 0x00021DA8 */
void sel_wait_opponent_disp(void) {
    const char* text;

    if (g_language == LANGUAGE_JAPANESE) {
        text = s_text_wait_opponent[0];
    } else {
        text = s_text_wait_opponent[1];
    }
    font_print_reset();
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_draw_text_window(NULL, text, 320.0f, 240.0f, 0.1f, 16.0f, 1.0f);
}

/* Display task of SMD_SEL_START_YOUR_ENGINE ("SelStartYourEngineDisp"): the picture, the cup's name and
 * banner and the class, the names sliding in from the sides (s_engine_text_shift, 200 .. 0). The texts are
 * always English with the Japanese language. */
/* @orig sel 0x00021E30 */
void sel_engine_disp(void* arg) {
    static const s16 cup_texts[11] = {23, 24, 25, 26, 27, 28, 29, 30, 31, 33, 34};
    static const s16 class_texts[8] = {17, 18, 19, 20, 21, 18, 19, 20};
    static const u32 cup_banners[11] = {
        BITMAP_ID(BITMAP_CTGR_SELGF, 0x02), BITMAP_ID(BITMAP_CTGR_SELGF, 0x02), BITMAP_ID(BITMAP_CTGR_SELGF, 0x03),
        BITMAP_ID(BITMAP_CTGR_SELGF, 0x04), BITMAP_ID(BITMAP_CTGR_SELGF, 0x05), BITMAP_ID(BITMAP_CTGR_SELGF, 0x06),
        BITMAP_ID(BITMAP_CTGR_SELGF, 0x06), BITMAP_ID(BITMAP_CTGR_SELGF, 0x06), BITMAP_ID(BITMAP_CTGR_SELGF, 0x06),
        BITMAP_ID(BITMAP_CTGR_SELGF, 0x02), BITMAP_ID(BITMAP_CTGR_SELGF, 0x02),
    };
    char text[0x100];
    FontSprite sprite;
    s32 language;
    s16 cup;
    s16 index;
    s16 cls;

    (void)arg;
    language = g_language == LANGUAGE_JAPANESE ? 0 : g_language;
    /* Restart the slide-in on the first frame, then ease the shift toward 0. */
    if ((u32)g_submode_frame_count <= 1) {
        s_engine_text_shift = 200.0f;
    }
    s_engine_text_shift = s_engine_text_shift + 0.02f * -s_engine_text_shift;
    /* The cup of the race course and the class, both clamped to the table ranges. */
    sel_cup_find_course(g_race_setup.course, &cup, &index);
    cup = cup < 0 ? 0 : (cup > 10 ? 10 : cup);
    cls = g_race_setup.race_class < RACE_SETUP_CLASS_NOVICE
              ? RACE_SETUP_CLASS_NOVICE
              : (g_race_setup.race_class > RACE_SETUP_CLASS_STORY_VERY_HARD ? RACE_SETUP_CLASS_STORY_VERY_HARD
                                                                            : g_race_setup.race_class);
    /* The background picture. */
    if (prog_is_wide_screen()) {
        sprite_push_wide();
        sprite_clear_wide();
    }
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_GRA, 0x01);
    sprite.x = 320.0f;
    sprite.y = 240.0f;
    sprite.z = 500.0f;
    sprite.flags = 10;
    sprite_put(&sprite);
    if (prog_is_wide_screen()) {
        sprite_pop_wide();
    }
    /* Print the cup name sliding in from the right. */
    sprintf(text, "[ %s ]", s_mode_menu_texts[cup_texts[cup]][language]);
    font_print_reset();
    font_print_set_font(8);
    font_print_set_vertex_func((void*)sprite_vtx_outline);
    font_print_set_vertex_param(0.0f);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_space_scale(0.5f);
    font_print_set_gap(2.0f, 0.0f);
    font_print_set_scale(1.0833334f, 1.0833334f);
    font_print_set_pos(320.0f + s_engine_text_shift, 122.0f);
    font_print_set_uppercase();
    font_print_set_align(9);
    font_print_set_alpha(1.0f - s_engine_text_shift / 200.0f);
    font_print(text);
    /* Draw the cup banner, frame and glow. */
    sprite = g_font_sprite_default;
    sprite.id = cup_banners[cup];
    sprite.x = 320.0f;
    sprite.y = 240.0f;
    sprite.z = 50.0f;
    sprite.flags = 10;
    sprite_put(&sprite);
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELGF, 0x09);
    sprite.z = 60.0f;
    sprite_put_frame(&sprite, 116.0f, 92.0f, 32.0f, 28.0f);
    sel_disp_cup_glow((u8)cup, 0x140, 0xF0, 0x2D, 1.0f);
    /* Print the class name sliding in from the left. */
    sprintf(text, "[ %s CLASS ]", s_mode_menu_texts[class_texts[cls]][language]);
    font_print_reset();
    font_print_set_font(8);
    font_print_set_vertex_func((void*)sprite_vtx_outline);
    font_print_set_vertex_param(0.0f);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_space_scale(0.5f);
    font_print_set_gap(2.0f, 0.0f);
    font_print_set_scale(0.8333333f, 0.8333333f);
    font_print_set_pos(320.0f - s_engine_text_shift, 354.0f);
    font_print_set_uppercase();
    font_print_set_align(9);
    font_print_set_alpha(1.0f - s_engine_text_shift / 200.0f);
    font_print(text);
}

/* Display task of SMD_SEL_RECORD ("SelRecordDisp"): the course of the record screen, its records
 * (sel_record_disp_course), and either the record codes (sel_record_disp_code, once a code was entered) or the course's
 * banner and the erase confirmation (record.c). */
/* @orig sel 0x0002228C */
void sel_record_disp(void* arg) {
    (void)arg;
    sel_disp_course_preview(g_sel_record_course, 1, 0);
    sel_record_disp_course(sel_scene_base()->show_password == 0);
    if (sel_scene_base()->show_password != 0) {
        sprite_set_wide_center(0x140);
        sel_ranking_disp_title(4, g_sel_record_course);
        sel_record_disp_code();
        sprite_clear_wide();
    } else {
        sel_ranking_disp(6, &g_sel_record_course);
        sel_rec_draw_confirm();
    }
}

/* The time of a time attack record (PROGRESS_TIME format) in milliseconds. */
#define SEL_RECORD_TIME_MS(time)                                                                                       \
    ((u32)(((time) >> 12) & 0xFF) * 1000 + ((u32)(((time) >> 20) & 0xFF) * 60000 + ((time) & 0xFFF)))

/* The course part of the record scene (sel_record_disp): the emblems of the course's cup, the button help
 * (with_help: no record code is shown; it grows in from frame 40 of the scene) and the arrows to the
 * previous / next course of the cup that can be shown (sel_record_can_step). An arrow grows and lights up for 10
 * frames after its flash frame (g_sel_arrow_left_flash_frame / g_sel_arrow_right_flash_frame). */
/* @orig sel 0x00022330 */
void sel_record_disp_course(s32 with_help) {
    char text[0x100];
    FontSprite sprite;
    f32 frame;
    f32 grow;
    f32 flash;
    s16 cup;
    s16 index;

    /* port: the original leaves the text uninitialised on frames 41..45 (it is drawn from frame 41 but
     * only printed from frame 46); start with an empty text instead of stack garbage. */
    text[0] = '\0';
    sel_cup_find_course(g_sel_record_course, &cup, &index);
    sel_disp_cup_emblems(cup, 0x44, 0x39);
    if (with_help != 0) {
        frame = (f32)(u32)g_submode_frame_count;
        if (frame > 45.0f) {
            sprintf(text, s_sel_texts[SEL_STR_RECORD_HELP][(s16)g_language],
                    g_sel_result_toggle != 0 ? s_sel_texts[SEL_STR_MACHINE][(s16)g_language]
                                             : s_sel_texts[SEL_STR_PILOT][(s16)g_language]);
        }
        if (frame > 40.0f) {
            font_print_reset();
            font_print_add_flags(FONT_PRINT_FLAG_KERN);
            font_print_set_space_scale(0.5f);
            grow = (frame - 40.0f) / 5.0f;
            font_draw_text_window(NULL, text, 466.0f, 453.0f, 0.01f, 20.0f,
                       (9.0f + 7.0f * (1.0f >= grow ? grow : 1.0f)) / 24.0f);
        }
    }
    if (sel_record_can_step(-1) != 0) {
        if ((u32)g_frame_counter - g_sel_arrow_left_flash_frame < 10) {
            flash = mathutil_sin(
                (s16)(s32)(65536.0f * (f32)((s32)((u32)g_frame_counter - g_sel_arrow_left_flash_frame) % 20) / 20.0f));
        } else {
            flash = 0.0f;
        }
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SEL, 0x00);
        sprite.y = 232.0f;
        sprite.z = 40.0f;
        sprite.color = (GXColor){0x00, 0xF0, 0xF0, 0xFF};
        sprite.scale_x = sprite.scale_x * (1.0f + 0.14117648f * flash);
        sprite.scale_y = sprite.scale_y * (1.0f + 0.14117648f * flash);
        sprite.color_add.r = sprite.color_add.g = sprite.color_add.b = (u8)(s32)(109.07059f * flash);
        sprite.x = 38.0f - 10.0f * (72.0f * flash / 255.0f);
        sprite.flags = SPRITE_FLAG_FLIP_U | 10; /* mirrored: points left */
        sprite_put(&sprite);
    }
    if (sel_record_can_step(1) != 0) {
        if ((u32)g_frame_counter - g_sel_arrow_right_flash_frame < 10) {
            flash = mathutil_sin(
                (s16)(s32)(65536.0f * (f32)((s32)((u32)g_frame_counter - g_sel_arrow_right_flash_frame) % 20) / 20.0f));
        } else {
            flash = 0.0f;
        }
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SEL, 0x00);
        sprite.y = 232.0f;
        sprite.z = 40.0f;
        sprite.color = (GXColor){0x00, 0xF0, 0xF0, 0xFF};
        sprite.scale_x = sprite.scale_x * (1.0f + 0.14117648f * flash);
        sprite.scale_y = sprite.scale_y * (1.0f + 0.14117648f * flash);
        sprite.color_add.r = sprite.color_add.g = sprite.color_add.b = (u8)(s32)(109.07059f * flash);
        sprite.x = 602.0f + 10.0f * (72.0f * flash / 255.0f);
        sprite.flags = 0xA;
        sprite_put(&sprite);
    }
}

/* Whether the record scene can step from g_sel_record_course to another course of its cup in direction
 * `dir` (-1: previous, 1: next; 0: never): the first course in that direction that exists (AX cup: that
 * is unlocked) and is not the current one. */
/* @orig sel 0x00022760 */
s32 sel_record_can_step(s32 dir) {
    s16 cup = 0;
    s16 index = 0;
    s16 course = -1;

    sel_cup_find_course(g_sel_record_course, &cup, &index);
    if (dir != 0) {
        for (index += dir; index >= 0 && index <= SEL_CUP_COURSE_LAST; index += dir) {
            course = sel_cup_get_course(cup, index);
            if (cup == 5 && ((index == 5 && !progress_is_ax_course_unlocked(0)) ||
                             (index != 5 && !progress_is_ax_course_unlocked(index + 1)))) {
                course = -1;
            }
            if (course != -1) {
                break;
            }
        }
        if (course != -1 && g_sel_record_course != course) {
            return 1;
        }
    }
    return 0;
}

/* The record code panel of the record scene (sel_record_disp, once a code was asked for): makes the
 * record code of the best record of g_sel_record_course (time, machine, custom parts, machine setting,
 * course, the player's name and ID code) and draws the panel (sel_record_disp_code_panel). */
/* @orig sel 0x0002287C */
void sel_record_disp_code(void) {
    ProgressRecordEntry* entry;
    u64 id;
    u8 part0;
    u8 part1;
    u8 part2;

    entry = ranking_get_best_entry(g_sel_record_course);
    id = record_code_make_id();
    if (entry == NULL) {
        sel_record_disp_code_panel(entry);
        return;
    }
    if (entry->machine >= RECORD_CODE_MACHINE_CUSTOM) {
        /* the custom machine's parts as indices of the three part categories */
        part0 = (u8)sel_get_part_index_in_kind(entry->parts[0], 0);
        part1 = (u8)sel_get_part_index_in_kind(entry->parts[1], 1);
        part2 = (u8)sel_get_part_index_in_kind(entry->parts[2], 2);
    } else {
        part2 = 0;
        part1 = 0;
        part0 = 0;
    }
    /* slider: the machine setting (0..100) */
    record_code_set(SEL_RECORD_TIME_MS(entry->time), entry->machine, part0, part1, part2, entry->slider,
                    g_sel_record_course, g_save_data.user_name, id, 0);
    record_code_make();
    sel_record_disp_code_panel(entry);
}

/* Draws the record code panel: the titles, the player's name and ID code, then either why there is no
 * code (no record; a time below the course's minimum (20 s; 80 s on the long courses, 140 s on the longest)
 * or more than 0x3FFFF ms above it) or the record code, the machine (icon, setting slider, name) and the
 * time. */
/* @orig sel 0x00022998 */
void sel_record_disp_code_panel(ProgressRecordEntry* entry) {
    FontSprite sprite;
    f32 pulse;
    f32 width;
    u32 time;
    s32 machine;
    s32 icon;
    u8 setting;
    u8 kind;
    s16 cup;
    s16 index;

    if (entry == NULL) {
        setting = 0;
        time = 0;
        machine = 0;
    } else {
        time = SEL_RECORD_TIME_MS(entry->time);
        machine = entry->machine;
        setting = entry->slider;
    }
    pulse = 0.15f * mathutil_sin((s16)(g_frame_counter * 0x444));
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_PAS, 0x05);
    sprite.x = 38.0f;
    sprite.y = 222.0f;
    sprite.z = 0.101f;
    sprite.flags = 5;
    sprite_put(&sprite);

    font_print_reset();
    font_print_set_color((GXColor){0x00, 0xFF, 0x00, 0x00});
    font_print_set_align(9);
    font_print_set_pos(320.0f, 236.0f);
    font_print_set_scale(0.6666667f, 0.75f);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_printf("Your Record PASSWORD");
    font_print_set_pos(216.0f, 316.0f);
    font_print_set_scale(0.5f, 0.41666666f);
    font_printf("MACHINE DATA");
    font_print_set_pos(460.0f, 316.0f);
    font_printf("BEST TOTAL TIME");

    font_print_reset();
    font_print_set_color((GXColor){0xFF, 0x80, 0x00, 0x00});
    font_print_set_align(9);
    font_print_set_pos(320.0f, 426.0f);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_scale(0.5f, 0.5f);
    font_printf(s_sel_texts[SEL_STR_RECORD_PASSWORD_INFO][(s16)g_language]);
    font_draw_panel(NULL, 320.0f, 426.0f, 504.0f, 32.0f, 0.101f);

    font_print_reset();
    font_print_set_shadow();
    font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
    font_print_set_align(9);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_z(0.09f);
    font_print_set_scale(0.625f, 0.7083333f);
    font_print_set_pos(320.0f, 148.0f);
    font_printf("NAME: %s", g_save_data.user_name);
    font_draw_panel(NULL, 320.0f, 148.0f, 504.0f, 40.0f, 0.101f);
    font_print_set_scale(0.625f, 0.7083333f);
    font_print_set_pos(320.0f, 192.0f);
    font_printf("ID: %s", record_code_get_id_text());
    font_draw_panel(NULL, 320.0f, 192.0f, 504.0f, 40.0f, 0.101f);

    font_print_reset();
    font_print_set_shadow();
    font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
    font_print_set_align(9);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_z(0.09f);
    font_print_set_pos(310.0f, 278.0f);
    font_print_set_scale(1.25f, 1.0833334f);
    sel_cup_find_course(g_sel_record_course, &cup, &index);
    /* the minimum time of the course: 0 = 20 s, 1 = 80 s (the long courses), 2 = 140 s */
    kind = 0;
    switch (cup) {
    case 3: /* Emerald cup */
        switch (index) {
        case 2:
        case 3:
        case 4:
            kind = 1;
            break;
        }
        break;
    case 4: /* Diamond cup */
        switch (index) {
        case 0:
        case 3:
            kind = 1;
            break;
        }
        break;
    case 5: /* AX cup */
        switch (index) {
        case 3:
            kind = 1;
            break;
        case 4:
            kind = 2;
            break;
        }
        break;
    }
    font_print_set_space_scale(0.5f);
    if (entry == NULL) {
        font_print_fit_width(s_sel_texts[SEL_STR_NO_DATA][(s16)g_language], 520.0f);
        return;
    }
    if ((kind == 0 && time < 20000) || (kind == 1 && time < 80000) || (kind == 2 && time < 140000)) {
        font_print_fit_width(s_sel_texts[SEL_STR_DATA_INCORRECT][(s16)g_language], 520.0f);
        return;
    }
    if ((kind == 0 && time > 20000 + 0x3FFFF) || (kind == 1 && time > 80000 + 0x3FFFF) ||
        (kind == 2 && time > 140000 + 0x3FFFF)) {
        font_print_fit_width(s_sel_texts[SEL_STR_TIME_NOT_BEATEN][(s16)g_language], 520.0f);
        return;
    }

    /* the record code, narrowed to at most 500 wide */
    width = font_get_line_width(record_code_get_text());
    if (width > 500.0f) {
        font_print_set_scale(30.0f * (500.0f / width) / 24.0f, 1.0833334f);
    }
    font_printf("%s", record_code_get_text());

    /* the pulsing ring around the machine icon (two mirrored halves) */
    sprite = g_font_sprite_default;
    pulse = 0.3f + pulse;
    sprite.id = BITMAP_ID(BITMAP_CTGR_PAS, 0x04);
    sprite.x = 310.0f;
    sprite.y = 280.0f;
    sprite.z = 0.099f;
    sprite.flags = 0xB;
    sprite.color.r = 0x00;
    sprite.color.g = 0xFF;
    sprite.color.b = 0xFF;
    sprite.alpha = pulse;
    sprite_put(&sprite);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_PAS, 0x04);
    sprite.x = 310.0f;
    sprite.y = 280.0f;
    sprite.z = 0.099f;
    sprite.flags = SPRITE_FLAG_FLIP_U | 9;
    sprite.color.r = 0x00;
    sprite.color.g = 0xFF;
    sprite.color.b = 0xFF;
    sprite.alpha = pulse;
    sprite_put(&sprite);

    /* the machine setting: the slider and its knob ((setting - 50) * 15 / 50 pixels from the middle) */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_PAS, 0x02);
    sprite.x = 336.0f;
    sprite.y = 344.0f;
    sprite.flags = 0xA;
    sprite_put(&sprite);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_PAS, 0x03);
    sprite.x = 336.0f + (f32)(((s32)setting - 50) * 15 / 50) - 0.0f;
    sprite.y = 344.0f;
    sprite.z = sprite.z - 0.001f;
    sprite.flags = 0xA;
    sprite_put(&sprite);

    /* the machine's icon: cell (machine % 6, machine / 6) of a sheet of 6x7 icons of 64x64 */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_PAS, 0x06);
    sprite_grid_set(0, 0, 0x40, 0x40, 6, 7);
    if (machine < 0) {
        icon = 0;
    } else if (machine > 41) {
        icon = 41;
    } else {
        icon = machine;
    }
    sprite_set_grid_cell(&sprite, sprite.id, (s16)(icon % 6), (s16)(icon / 6));
    sprite.x = 276.0f;
    sprite.y = 344.0f;
    sprite.flags = 0xA;
    sprite.z = 0.099f;
    sprite_put(&sprite);

    /* the time */
    font_print_set_pos(460.0f, 344.0f);
    font_print_set_scale(1.0f, 1.0833334f);
    font_printf("%01d'%02d\"%03d", time / 1000 / 60, time / 1000 % 60, time % 1000);
    /* the machine's name (custom machine: its parts) */
    sel_disp_parts_icon(156, 344, 10, (s16)machine, (s16)g_language, entry->parts[0], entry->parts[1], entry->parts[2],
                0.9f, 0.9f, 0.1f);
}

/* Hides the custom machines on the machine map while they are reloaded (s_custom_hidden). */
/* @orig sel 0x0002323C */
void sel_custom_hide(void) { s_custom_hidden = 1; }

/* Shows the custom machines on the machine map again. */
/* @orig sel 0x0002324C */
void sel_custom_show(void) { s_custom_hidden = 0; }
