/* game.c - the race scene of main.rel (MD_GAME): game_init sets up the heaps, event lists, players
 * and machines of a race from the set-up block g_game_settings, game_update runs the race hooks and
 * the race states, game_draw draws the views, game_exit tears the race down. The menu modules run a
 * race inside their own scene with game_sub_start / game_sub_update (title attract demo, replays,
 * story mode). game.c also loads the model archives of the race and the menus (g_common_gma,
 * g_efcmdl_gma, g_game_extra_gma). */
/* Subsystem document: docs/game/race.md */
/* clang-format off */
#include "game.h"
#include "main/game_c.h"
#include "dolphin/arq.h"
#include "dolphin/dvd.h"
#include "dolphin/gx.h"
#include "dolphin/os.h"
#include "dolphin/vi.h"
#include "dol/avfile.h"
#include "dol/avload.h"
#include "dol/avsystem.h"
#include "dol/gxutil.h"
#include "dol/main.h"
#include "dol/mathutil.h"
#include "dol/mmu.h"
#include "dol/osalloc.h"
#include "dol/sasnd.h"
#include "dol/screen2d.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/_prolog.h"
#include "main/alloc.h"
#include "main/archive.h"
#include "main/bitmap.h"
#include "main/burner.h"
#include "main/camera.h"
#include "main/car.h"
#include "main/car_marker.h"
#include "main/driver.h"
#include "main/enemy_ctrl.h"
#include "main/effect.h"
#include "main/face.h"
#include "main/font.h"
#include "main/get_line.h"
#include "main/ghost.h"
#include "main/light.h"
#include "main/background.h"
#include "main/bg_for.h"
#include "main/bg_win.h"
#include "main/live_camera.h"
#include "main/load.h"
#include "main/mdlload.h"
#include "main/memcard.h"
#include "main/phys.h"
#include "main/prog.h"
#include "main/ranking.h"
#include "main/replay.h"
#include "main/rep_memcard.h"
#include "main/reset.h"
#include "main/screen_effect.h"
#include "main/sel_static_disp.h"
#include "main/som.h"
#include "main/spline.h"
#include "main/stcoli.h"
#include "main/sound.h"
/* clang-format on */

/* The file name and line numbers of the allocations (alloc_malloc / alloc_calloc). */
#define GAME_FILE "game.c"

/* Events of the event lists game_init allocates (EVENT_LIST_SIZE). */
#define GAME_EVENT_NUM 200
#define GAME_EVENT2_NUM 120
#define GAME_EVENT3_NUM 20

/* Number of racers of a race (GameSettings.rank_order, the per-racer tables of this file). */
#define GAME_RACER_NUM 30

/* Number of heaps of the heap system (s_game_heap_free). */
#define GAME_HEAP_NUM 8

/* The AX cup (GameSettings.cup, RaceSetup.cup). */
#define GAME_CUP_AX 5

/* The AX courses (course ids 31 .. 36): their course view plays "course_view_ac.adx" and lasts a fixed time. */
#define GAME_COURSE_AX_FIRST 31
#define GAME_COURSE_AX_END 37 /* the first id after them */

/* The music of the course view (sound.c's music table). */
#define GAME_BGM_COURSE_VIEW 6    /* "course_view.adx" */
#define GAME_BGM_COURSE_VIEW_AC 7 /* "course_view_ac.adx" (AX courses, story mode) */
#define GAME_BGM_GOAL 0x10          /* "goal.adx" */

/* s_game_cup_unlocks entries that are not a pilot. */
#define GAME_UNLOCK_PARTS 0xFFFEu /* the parts of s_game_cup_unlock_parts */
#define GAME_UNLOCK_NONE 0xFFFFu
#define GAME_BGM_MISSION_CLEAR 0x18 /* "missionclear.adx" (race kind 5) */

/* Frames of the course view of the AX courses and the story mode (else the length of the live camera table). */
#define GAME_COURSE_VIEW_AX_FRAMES 350
/* Frames of the course view when the live camera has no table. */
#define GAME_COURSE_VIEW_DEFAULT_FRAMES 240
/* The course view fades out during its last frames (A / START skip to them). */
#define GAME_COURSE_VIEW_FADE_FRAMES 30

/* The courses that use the special light list (g_light_game_list_special). */
#define GAME_COURSE_SPECIAL_LIGHT_A 5
#define GAME_COURSE_SPECIAL_LIGHT_B 21

/* Courses per cup in GameProgress.records. */
#define GAME_CUP_COURSE_NUM 6

/* Size of the capture buffer of a cup race (a 320 x 224 GX_TF_I8 image). */
#define GAME_CAPTURE_WIDTH 320
#define GAME_CAPTURE_HEIGHT 224
/* The captures of the race (game_capture_start starts one, the "game_capture" event takes it): copies of the frame at
 * half size (GAME_CAPTURE_WIDTH x GAME_CAPTURE_HEIGHT, GX_TF_I8), one after the other in ARAM from
 * GAME_CAPTURE_ARAM_BASE (the region of the ghost slots, GHOST_ARAM_BASE). The count (game_get_capture_count, read by
 * the movie module) stops at GAME_CAPTURE_MAX, so a further capture replaces the last one. */
#define GAME_CAPTURE_ARAM_BASE 0xF24000u
#define GAME_CAPTURE_ARAM_END 0xF95FFFu
#define GAME_CAPTURE_MAX 6
/* The countdown of a capture lasts at least this many frames; the capture is not taken during its last ones unless
 * the countdown runs out. */
#define GAME_CAPTURE_MIN_FRAMES 5
/* The player's machine is a good subject of a capture when its size on the screen is in this range. */
#define GAME_CAPTURE_SIZE_MIN 80.0f
#define GAME_CAPTURE_SIZE_MAX 400.0f

/* The heap block sizes of game_init (s_game_block_size, s_game_block2_size). */
#define GAME_BLOCK_SIZE_KIND0 0xA00000u
#define GAME_BLOCK_SIZE 0x630000u
#define GAME_BLOCK2_SIZE_OPERATION 0x480CC0u /* SMD_TITLE_OPERATION, SMD_TITLE_CARD */
#define GAME_BLOCK2_SIZE_RANKING 0x300880u   /* SMD_TITLE_RANKING */
#define GAME_BLOCK2_SIZE_KIND0 0x231100u
#define GAME_BLOCK2_SIZE_KIND2 0x190440u
#define GAME_BLOCK2_SIZE 0x601100u
/* port: added to both block sizes. The console's sizes leave a few hundred KB free at most (story chapter 7: the
 * models and collision data of course 43 and the Mute City background take 5.8 MB of its 5.96 MB block). Natively the
 * same files take more room in the race heaps: the course collision data is converted into native structures
 * (main/coli_file.c; the file buffer and the native block exist together while it loads), the models get native
 * headers with 64-bit pointers (dol/avload.c). Without the extra room the background of story chapters 7 and 8 did
 * not fit (bg_load got no model and crashed). The arena has room to spare (port.h arena_size). */
#define GAME_BLOCK_PORT_EXTRA 0x800000u

/* The part of the locked-cache scratch area (g_lc_work) game.c uses. */
typedef struct GameLcWork {
    /* 0x000 */ u8 pad_000[0x8B4]; /* the rest of g_lc_work (used by other modules) */
    /* 0x8B4 */ u8 goal_min;  /* the time of the completed laps of the player's machine when it reached the goal
                                (minutes, seconds, milliseconds; "car_status_check" game_event_car_status_check), 0 0 0
                                before */
    /* 0x8B5 */ u8 goal_sec;
    /* 0x8B6 */ u16 goal_msec;
} GameLcWork;

/* Items of the pause menu (s_game_menu_texts). */
#define GAME_MENU_ITEM_NUM 14

/* Sound effects of the pause menu (sound_se_play_unmuted). */
#define GAME_SE_MENU_MOVE 0xA9011300u
#define GAME_SE_MENU_OK 0xA9011100u
#define GAME_SE_MENU_BACK 0xA9011000u

/* A state of the race (SMD_GAME_*; game_update switches between them). */
typedef struct GameState {
    void (*init)(void);
    void (*update)(void);
    void (*exit)(void);
    const char* name;
} GameState;

/* ---- .data ---- */

u8 g_game_race_kind = GAME_RACE_KIND_CUP; /* 0x5B7C */
/* 0x5B80: g_game_settings.flags is masked with it by game_init. */
static u32 s_game_flags_mask = 0xFFFFFFFFu;
/* 0x5B84: the results of the cup are cleared at the next game_init even in race kind 0. */
static u8 s_game_new_cup = 1;
/* 0x644B: the first attract demo race of the title uses machine 6 */
static u8 s_game_demo_first = 1;
/* 0x5B88, 0x5B8C: the "Face" and "FaceDisp" events (-1: not added yet) */
static s32 s_game_face_event = -1;
static s32 s_game_face_disp_event = -1;
/* 0x5B86: the race state before the current one (g_game_race_state) */
static s16 s_game_prev_state = -1;
/* 0x5ABC: the race states SMD_GAME_TOP .. SMD_GAME_TICKET */
static const GameState s_game_states[] = {
    {NULL, NULL, NULL, NULL},
    {game_course_intro_init, game_course_intro_update, game_course_intro_exit, "course_intro"},
    {game_customize_init, game_customize_update, game_customize_exit, "customize"},
    {game_course_view_init, game_course_view_update, game_course_view_exit, "course_view"},
    {game_race_start_init, game_race_start_update, game_race_start_exit, "race_start"},
    {game_race_init, game_race_update, game_race_exit, "race"},
    {game_race_result_init, game_race_result_update, game_race_result_exit, "race_result"},
    {game_fail_result_init, game_fail_result_update, game_fail_result_exit, "fail_result"},
    {game_pilotpoint_init, game_pilotpoint_update, game_pilotpoint_exit, "pilotpoint"},
    {game_over_init, game_over_update, game_over_exit, "over"},
    {game_ticket_init, game_ticket_update, game_ticket_exit, "ticket"},
};
/* 0x5B6C: [0], [1]: the place of the pause menu (game_update moves it for replays); [2], [3]: the place of its
 * "Is this OK?" box */
static f32 s_game_menu_rect[4] = {320.0f, 160.0f, 320.0f, 280.0f};
/* 0x5ED0: the items of the pause menu (s_game_menu_items selects them). */
static const char* const s_game_menu_texts[14] = {
    "Continue", "Proceed to Next", "Proceed to Next", "Retry", "Mission Display", "Settings", "Select Course",
    "Replay",   "Save Replay",     "Save Ghost",      "Status", "Force Win",       "Reset",    "Quit",
};
/* 0x5BF8: the messages of the "disp_fail_record" event (game_event_disp_fail_record): 0 replay and ghost, 1 replay, 2
 * ghost; 3..5 the same ones chosen at the race result (texts .data 0x5B94, 0x5BBC, 0x5BDC). */
static const char* const s_game_fail_texts[6] = {
    "This replay and ghost\n cannot be saved.", "This replay cannot be saved.", "This ghost cannot be saved.",
    "This replay and ghost\n cannot be saved.", "This replay cannot be saved.", "This ghost cannot be saved.",
};

/* 0x5C68 .. 0x5E38: the messages of the unlock notice (game_notice_setup; translated with lang_gettext; each pointer
 * follows its text). */
static const char* const s_game_msg_parts =
    "New parts have just arrived!\n/bc00ffff/%s/bcffffff/\nYou can purchase them in the shop.";
static const char* const s_game_msg_machine =
    "Machine\n/bc00ffff/%s/bcffffff/\nhas arrived.\nYou can purchase it at the shop.";
static const char* const s_game_msg_staff_ghosts =
    "/bc00ffff/%s/bcffffff/\nStaff Ghosts have arrived.\nYou can purchase them at the shop.";
static const char* const s_game_msg_ax_courses =
    "/bc00ffff/%s/bcffffff/\narcade courses have arrived.\nYou can purchase them at the shop.";
static const char* const s_game_msg_story =
    "Story\n/bc00ffff/%s/bcffffff/\nhas arrived.\nYou can purchase it at the shop.";
static const char* const s_game_msg_sounds =
    "/bc00ffff/%s/bcffffff/\nsounds have arrived.\nYou can purchase them at the shop.";
static const char* const s_game_msg_tickets = "You acquired %d Tickets.";

/* 0x66A0: the model archives of g_game_extra_gma (without the extensions ".gma" / ".tpl"). */
static const char* const s_game_extra_paths[GAME_EXTRA_GMA_NUM] = {
    "init/ptnfz", "init/sel", "init/race", "init/custom", "init/operation", "init/operation_us", "init/story",
};

/* ---- .rodata ---- */

/* 0x0: added to GAME_BLOCK_SIZE in race kind 5, by g_race_mode.kind. */
static const s32 s_game_block_size_kind5[10] = {0, 0, 0, 0, 0, 0, 0, -0x80000, 0, 0};
/* 0x28: added to GAME_BLOCK2_SIZE in race kind 5, by g_race_mode.kind. */
static const s32 s_game_block2_size_kind5[10] = {
    0, -0x100000, -0x100000, -0x100000, -0x100000, -0x100000, -0x100000, -0x40000, -0x100000, -0x100000,
};
/* 0xC30: the names of the story chapters per language (the unlock notice, game_notice_setup; texts .data 0x5F6C ..). */
#define GAME_STORY_CHAPTER_NUM 10
#define GAME_STORY_NAME_LANG_NUM 5
#define GAME_STORY_CHAPTER_NAME(text) {text, text, text, text, text}
static const char* const s_game_story_chapter_names[GAME_STORY_CHAPTER_NUM][GAME_STORY_NAME_LANG_NUM] = {
    GAME_STORY_CHAPTER_NAME("/bc7fffff/Prologue/bcffffff/     Black Shadow's Disgrace"),
    GAME_STORY_CHAPTER_NAME("/bc7fffff/Chapter 1/bcffffff/     Captain Falcon Trains"),
    GAME_STORY_CHAPTER_NAME("/bc7fffff/Chapter 2/bcffffff/     Goroh: The Vengeful Samurai"),
    GAME_STORY_CHAPTER_NAME("/bc7fffff/Chapter 3/bcffffff/     High Stakes in Mute City"),
    GAME_STORY_CHAPTER_NAME("/bc7fffff/Chapter 4/bcffffff/     Challenge of the Bloody Chain"),
    GAME_STORY_CHAPTER_NAME("/bc7fffff/Chapter 5/bcffffff/     Save Jody!"),
    GAME_STORY_CHAPTER_NAME("/bc7fffff/Chapter 6/bcffffff/     Black Shadow's Trap"),
    GAME_STORY_CHAPTER_NAME("/bc7fffff/Chapter 7/bcffffff/     The F-ZERO Grand Prix"),
    GAME_STORY_CHAPTER_NAME("/bc7fffff/Chapter 8/bcffffff/     Secrets of the Champion Belt"),
    GAME_STORY_CHAPTER_NAME("/bc7fffff/Chapter 9/bcffffff/     Finale: Enter the Creators"),
};
/* 0xCF8: the names of the sound rewards (GameUnlockNotice.sound_reward; texts .data 0x61BC, 0x61C8). */
static const char* const s_game_sound_reward_names[2] = {"Mute City", "Big Blue"};
/* 0xDB38: the race points by the placing (outside race kind 0; game_store_racer_result). */
static const u8 s_game_race_points[GAME_RACER_NUM] = {
    100, 93, 87, 81, 76, 71, 66, 62, 58, 54, 50, 47, 44, 41, 38,
    35,  33, 31, 29, 27, 25, 23, 22, 21, 20, 19, 18, 17, 16, 15,
};
/* 0xDB58: the placing pilot points by the placing (race kinds 1 and 6; game_calc_pilot_points). */
static const u16 s_game_cup_place_points[GAME_RACER_NUM] = {
    2500, 2000, 1600, 1200, 1000, 800, 700, 600, 500, 400, 390, 380, 370, 360, 350,
    340,  330,  320,  310,  300,  290, 280, 270, 260, 250, 240, 230, 220, 210, 200,
};
/* 0xDB94: the placing pilot points of race kind 0 with up to 4 machines, by 4 - players + placing
 * (game_calc_pilot_points). */
static const u16 s_game_vs_place_points[4] = {1500, 1000, 500, 300};
/* 0xDB9C: the pilot points by the number of machines destroyed (0..30; game_calc_pilot_points). */
static const u16 s_game_destroy_points[31] = {
    0,    200,  300,  400,  500,  600,  800,  900,  1000, 1100, 1200, 1400, 1500, 1600, 1700, 1800,
    2000, 2200, 2400, 2600, 2800, 4000, 4200, 4400, 4600, 4800, 6800, 7000, 7200, 7400, 10000,
};
/* 0xDBE4: the tickets of a Grand Prix (game_cup_rewards) by class, cup and player 1's place in the total ranking
 * (1st, 2nd, 3rd, 4th-9th, 10th-19th, 20th-30th). */
static const u16 s_game_cup_tickets[4][5][6] = {
    {{15, 10, 9, 7, 6, 5}, {15, 10, 9, 7, 6, 5}, {17, 10, 10, 8, 7, 6}, {20, 15, 12, 9, 8, 7}, {20, 15, 12, 9, 8, 7}},
    {{20, 14, 12, 8, 7, 5}, {20, 14, 12, 8, 7, 5}, {24, 17, 15, 10, 8, 6}, {30, 24, 20, 14, 12, 7},
     {30, 24, 20, 14, 12, 7}},
    {{30, 22, 20, 14, 12, 6}, {30, 22, 20, 14, 12, 6}, {35, 26, 24, 18, 15, 7}, {42, 34, 30, 22, 20, 8},
     {42, 34, 30, 22, 20, 8}},
    {{40, 32, 30, 24, 20, 6}, {40, 32, 30, 24, 20, 6}, {46, 36, 33, 25, 22, 7}, {55, 43, 40, 32, 28, 8},
     {55, 43, 40, 32, 28, 8}},
};
/* 0xDCD4: GameSettings.spare_machines by game_get_class(), one entry per Grand Prix class. Story mode sets the class to
 * its computer level 5, 6 or 7 (enemy_ctrl.c), and the original then reads past the table into the next object,
 * s_game_cup_unlocks (0xDCDC): game_class_spare_machines. */
static const u16 s_game_class_spare_machines[4] = {5, 4, 3, 1};
/* 0xDCDC: the pilots a Grand Prix unlocks (game_cup_rewards) by class and cup: [1] (checked first) only when player 1
 * won the cup, [0] always; GAME_UNLOCK_PARTS: the parts of s_game_cup_unlock_parts instead, GAME_UNLOCK_NONE:
 * nothing. */
static const u16 s_game_cup_unlocks[4][5][2] = {
    {{10, 11}, {16, 17}, {12, 19}, {GAME_UNLOCK_NONE, GAME_UNLOCK_NONE}, {GAME_UNLOCK_NONE, GAME_UNLOCK_NONE}},
    {{27, 9}, {22, 20}, {26, 21}, {GAME_UNLOCK_NONE, GAME_UNLOCK_NONE}, {GAME_UNLOCK_NONE, GAME_UNLOCK_NONE}},
    {{GAME_UNLOCK_NONE, 24},
     {GAME_UNLOCK_NONE, 15},
     {GAME_UNLOCK_NONE, 29},
     {GAME_UNLOCK_NONE, GAME_UNLOCK_PARTS},
     {GAME_UNLOCK_NONE, GAME_UNLOCK_NONE}},
    {{GAME_UNLOCK_NONE, GAME_UNLOCK_NONE},
     {GAME_UNLOCK_NONE, GAME_UNLOCK_NONE},
     {GAME_UNLOCK_NONE, GAME_UNLOCK_NONE},
     {GAME_UNLOCK_NONE, GAME_UNLOCK_NONE},
     {GAME_UNLOCK_NONE, GAME_UNLOCK_NONE}},
};
/* 0xDD2C: the custom parts of GAME_UNLOCK_PARTS (game_cup_rewards). */
static const u16 s_game_cup_unlock_parts[3] = {0, 25, 50};
/* 0xDD34: the custom parts of the reward levels 1..5 of a Grand Prix (game_cup_rewards). */
static const u16 s_game_cup_parts[5][3] = {
    {6, 28, 54}, {12, 41, 65}, {18, 39, 58}, {24, 47, 74}, {23, 36, 60},
};
/* 0xE2C: the engine sound kind (SoundPlayer.sound_kind) of the controllers without a player. */
static const u16 s_game_sound_kinds[PAD_MAX_CONTROLLERS] = {0, 1, 2, 0};
/* 0xEB4: the bitmap category of each venue (g_bg_venue_group 1..13; game_get_venue_ctgr); the last entry is not
 * used. */
static const s16 s_game_venue_ctgrs[14] = {
    0xB5, 0xB6, 0xAD, 0xB3, 0xB8, 0xB2, 0xB1, 0xAE, 0xB4, 0xB9, 0xB0, 0xAF, 0xB7, -1,
};

/* ---- .bss ---- */

static u8 s_game_unk_17AC;            /* 0x17AC */
u8 g_game_player_num;                 /* 0x3C00 */
s32 g_game_unk_3C04;                  /* 0x3C04 */
static u32 s_game_extra_flags;        /* 0x3C08: ORed into g_game_settings.flags by game_init */
static u32 s_game_leave_hook_due; /* 0x3C0C: the race hook leave_hook is still to run: game_update,
                                     game_event_to_gameover and leaving the race run it and clear it */
static u8 s_game_sub_main_heap;       /* 0x3C10: the race of game_sub_start uses the main heap */
static u8 s_game_sub_init;            /* 0x3C11: game_sub_update calls game_init first */
static u8 s_game_race_active;         /* 0x3C12: a race is set up (game_init .. game_exit) */
static s32 s_game_enemy_event;        /* 0x3C14: the "EnemyTotalControlMain" event */
static s32 s_game_unk_3C18;           /* 0x3C18: an event of s_game_event_list2 (game_exit kills it) */
static void* s_game_capture_buf;      /* 0x3C1C: a 320 x 224 I8 image (race kind GAME_RACE_KIND_CUP);
                                        GAME_CAPTURE_BUF_LOGO: the memory of the start-up logo (MD_INTERVIEW) */
static u8 s_game_pause_port;          /* 0x3C20: the controller that opened the pause menu */
static void* s_game_light_buf;        /* 0x3C24: the light work of light_init */
s16 g_game_race_state;                  /* 0x3C2A */
GameSettings g_game_settings;         /* 0x3C30 */
static s16 s_game_state;              /* 0x50E8: SMD_GAME_* the race starts in */
u16 g_game_goal_timers[GAME_GOAL_TIMER_NUM]; /* 0x50EC: per player, 0xFFFF after game_reset_race */
static u8 s_game_screens_finished; /* 0x50F4: bit n: the player of screen n finished the race (at the goal, or the
                                      race ended for him); counted into GameSettings.player_states[0] */
static s32 s_game_race_over;          /* 0x50F8 */
static s16 s_game_live_target;        /* 0x50FC: the machine the live camera of a replay follows */
static EventList* s_game_event_list3; /* 0x5100 */
static s8 s_game_menu_item;            /* 0x5104: the item of the pause menu chosen (s_game_menu_texts index;
                                         game_menu_open starts at the first one), -1: the menu is closed */
static GameMenuWidget s_game_menu_widget; /* 0x5108: drawn by the "GameMenuWidgetDisp" event */
GameUnlockNotice g_game_unlock_notice; /* 0x5138 */
static u8 s_game_racer_color_bit[32]; /* 0x523C: per racer, 1 << colour variant */
static s16 s_game_next_mode;          /* 0x53F4: the mode after the race (MD_*), -1: none */
static GameRacerMachine* s_game_racer_records[GAME_RACER_NUM]; /* 0x53F8: per racer, its recorded machine (NULL:
                                                                  none) */
CustomMachine g_game_custom_machines[GAME_CUSTOM_MACHINE_NUM]; /* 0x5480 */
GameRacerResult g_game_main_player_result; /* port: g_car_race_info + 0xF0 on the console (game_prepare_winning) */
static u16 s_game_time_out_frames;          /* 0x25B80: frames counted by the race while its clock has run out
                                         (game_car_is_out) */
static u32 s_game_followed_at_goal; /* 0x25B84: s_game_followed_goal_timer belongs to a machine that reached the goal
                                       (the goal music and the white fade follow it) */
static EventList* s_game_event_list;  /* 0x25B88: the race's main event list */
static u16* s_game_followed_goal_timer; /* 0x25B8C: the g_game_goal_timers entry of the first player at the goal */
static s32 s_game_players_handed;          /* 0x25B90: counts the players handed to the computer (game_car_update) */
static u32 s_game_followed_goal_timer_copy; /* 0x25B94: 0xFFFF at the race reset, then *s_game_followed_goal_timer
                                               of each frame game_race_over_update does not end the race; nothing
                                               reads it */
static u16 s_game_one_left_frames;          /* 0x25B98: frames with one player left racing (game_hook_check_race_end) */
s32 g_game_hook_stopped;                 /* 0x25B9C */
s32 g_game_leaving;                 /* 0x25BA0 */
static u32 s_game_gameover_started; /* 0x25BA4: "to_gameover_event" was started (game_init clears it); the result
                                       menu does nothing while it is set */
static u8 s_game_race_placing[32];    /* 0x25BA8: per racer, its placing in the race (results[].placing of the race
                                         by the race_start exit) */
static u8 s_game_race_destroyed[GAME_RACER_NUM]; /* 0x25BC8: per racer, the machines it destroyed in the race
                                                    (results[].destroyed of the race, kept by the race_result
                                                    exit; game_leave_course stores it back) */
static u16 s_game_menu_items;         /* 0x25BE6: bit n: item n of s_game_menu_texts is in the pause menu */
static u16 s_game_menu_disabled;      /* 0x25BE8: bit n: item n of the pause menu cannot be chosen (game_menu_input) */
static u8 s_game_menu_kind;           /* 0x25BEA: the kind the pause menu was opened with (game_menu_open) */
static s32 s_game_menu_choice;        /* 0x25BEC: the item of the pause menu chosen (1 << item), -2: none */
static s32 s_game_menu_save_paused; /* 0x25BF0: the replay played back is paused while the pause menu saves the ghost
                                       or the replay */
static s32 s_game_menu_confirm;       /* 0x25BF4: the "Is this OK?" box of the pause menu is open */
static f32 s_game_menu_fade;          /* 0x25BF8: the pause menu fades in (0..1) */
static f32 s_game_menu_confirm_fade;  /* 0x25BFC: the "Is this OK?" box fades in (0..1) */
static GXColor s_game_menu_item_colors[10]; /* 0x25C00: the colour of each item shown (in menu order) */
static GXColor s_game_menu_answer_colors[2]; /* 0x25C28: the colours of "YES" and "NO" */
static f32 s_game_replay_menu_width;          /* 0x25C30: width of the replay's pause menu */
static f32 s_game_replay_menu_height;          /* 0x25C34: its height */
static s32 s_game_menu_answer;        /* 0x25C38: the answer of the "Is this OK?" box: 0 YES, 1 NO */
static const char* s_game_menu_confirm_text;   /* 0x25C3C: the question of the "Is this OK?" box */
static GameMenuWidget* s_game_menu_widget_cur; /* 0x25C40: a menu widget drawn by game_menu_disp until it has faded
                                                  out */
static u32 s_game_menu_updated;       /* 0x25C44: the pause menu was updated this frame (game_menu_update) */
static u16 s_game_racer_slider[GAME_RACER_NUM]; /* 0x25C48: RaceSetup.slider of each player */
static s32 s_game_heap_free[GAME_HEAP_NUM];     /* 0x25C84: heap_check of the heaps after game_init set them up */
static EventList* s_game_event_list2;           /* 0x25CA4 */
static s32 s_game_ev_game_light;                /* 0x25CA8: event ids of game_setup_course */
static s32 s_game_ev_game_light2;               /* 0x25CAC */
static s32 s_game_ev_car_light;                 /* 0x25CB0 */
static s32 s_game_ev_stage_calc;                /* 0x25CB4 */
static s32 s_game_ev_bg_calc;                   /* 0x25CB8 */
static s32 s_game_ev_fog;                       /* 0x25CBC */
static s32 s_game_ev_stage_disp;                /* 0x25CC0 */
static s32 s_game_ev_bg_disp;                   /* 0x25CC4 */
static s32 s_game_single_player;                    /* 0x25CC8: one player outside the title and replay modes */
static s32 s_game_heap2;                        /* 0x25CCC: heap in s_game_block */
ProgressRecord* g_game_record;                  /* 0x25CD0 */
static ProgressRecord s_game_record_buf;        /* 0x25CD4: the record of a course outside the cups */
static s32 s_game_ev_arrow;                     /* 0x25E54 */
static s32 s_game_ev_phys_disp;                 /* 0x25E58 */
static s32 s_game_ev_phys_post_disp;            /* 0x25E5C */
static s32 s_game_ev_phys_shadow;               /* 0x25E60 */
static s32 s_game_ev_phys_calc;                 /* 0x25E64 */
static u32 s_game_course_seed; /* 0x25E68: a random number of game_setup_course; game_start_race seeds g_rand_seed
                                   from it */
static s32 s_game_go_next;     /* 0x25E6C: set by "Proceed to Next" to the next stage (game_menu_handle) */
static s32 s_game_go_settings;                    /* 0x25E70: set by "Settings" (game_menu_handle) */
static GameSetupFunc s_game_sub_func;           /* 0x25E74: set-up function of game_sub_start */
static s32 s_game_restart_replay;               /* 0x25E78: the race restarts as its replay ("Replay",
                                                   game_menu_handle) */
static s32 s_game_countdown_event;                    /* 0x25E7C: the "start_countdown" event, -1: none */
static s32 s_game_starter_event;                    /* 0x25E80: the "Starter" event, -1: none */
static s32 s_game_starter_disp_event;                    /* 0x25E84: the "StarterDisp" event, -1: none */
static s32 s_game_face_active;                  /* 0x25E88 */
static s32 s_game_gap_timer;                    /* 0x25E8C: frames until a "*_gap" event of the pause menu acts */
static u8 s_game_gap_wait;                      /* 0x25E90: a "*_gap" event is counting down */
static s32 s_game_race_ending; /* 0x25E94: the race has ended (race_end_hook returned 1) and game_race_over_update
                                  has not returned 1 yet (game_race_update): the pause menu does not open
                                  (game_update); game_init and game_start_race clear it */
u8 g_game_player_pads[GAME_PLAYER_PAD_NUM];     /* 0x25E98 */
static CarModelParams s_game_car_params[GAME_RACER_NUM]; /* 0x25E9C: the machine models of the racers */
static u8 s_game_racer_machine[32];             /* 0x2625C: per racer, machine id */
static u32 s_game_racer_model_flags[GAME_RACER_NUM]; /* 0x2627C: per racer, the CarModelParams.flags its machine
                                                        model starts with (game_create_cars); the story module
                                                        gives them (game_set_players, game_set_cpu_racers:
                                                        StoryScriptRunner.player_flags / enemy_flags), every
                                                        other caller gives none (0) */
static u8 s_game_demo_player_models; /* 0x262F4: in a race without players, the first racers (at least one) that load
                                        a player's model slots (car_get_gma_mask(0)); game_setup_race sets 1, the
                                        title and operation modules set it (game_set_demo_player_models) */
static s32 s_game_heap3;                        /* 0x262F8: heap in s_game_block2 (game_get_sub_heap) */
static u8 s_game_screen_player[4];              /* 0x262FC: the player each screen follows */
static s16 s_game_status_check_event; /* 0x26300: the "car_status_check" event, -1: none (a time attack without it
                                          counts as a plain race) */
f32 g_game_player_speed[GAME_PLAYER_TIMES_NUM];  /* 0x26304 */
GamePlayerTimes g_game_player_times[GAME_PLAYER_TIMES_NUM]; /* 0x26314 */
u8 g_game_screen_destroyed[GAME_PLAYER_TIMES_NUM];       /* 0x26B04 */
static u32 s_game_record_rank;                  /* 0x26B08: the place of the time attack time in the course record, 10:
                                                   none (game_record_time_attack) */
static s32 s_game_record_best_lap;              /* 0x26B0C: the best lap is a new course record
                                                   (game_record_time_attack) */
static s32 s_game_record_max_speed;             /* 0x26B10: the top speed is a new course record
                                                   (game_record_time_attack) */
static s32 s_game_result_menu;                  /* 0x26B14: the menu of the race result was opened
                                                   (game_result_menu_open) */
u8 g_game_screens_out_race_over;                /* 0x26B18 */
u8 g_game_screens_out_no_input;                            /* 0x26B19 */
u8 g_game_screens_out_off_course;                            /* 0x26B1A */
static u8 s_game_screens_stopped; /* 0x26B1B: bit n: the machine of screen n stopped out of the race
                                     (game_car_stopped); counted into GameSettings.player_states */
static u8 s_game_players_fallen; /* 0x26B1C: bit n: the machine with Car.player n has been out of the race with
                                    CAR_FLAG2_FALLEN for more than 60 frames (game_car_stopped,
                                    Car.fallen_frames); game_car_update then gives its wheel no force feedback
                                    input, as before the start; game_start_race clears it */
static u8 s_game_time_out_checks; /* 0x26B1D: counts the times game_car_is_out has tested a machine with the race
                                     clock run out (GAME_SETTINGS_FLAG_TIME_LIMIT, time_left 0; one for each
                                     machine it is asked about, so not frames; 8 bits, it wraps): a stopped
                                     machine gets CAR_FLAG_RACE_OVER only while the count is above 30;
                                     game_init and game_start_race clear it */
u8 g_game_screens_at_goal;                            /* 0x26B1E */
static u8 s_game_racer_at_goal[GAME_RACER_NUM]; /* 0x26B20: per racer (Car.index), 1 once game_car_update has
                                                   seen its machine with CAR_FLAG_FINISHED (not while a replay
                                                   is played back; game_reset_race clears them, not then
                                                   either): in the race state "race_result" game_car_hook
                                                   sets CAR_FLAG_RESTORE on it */
static f32 s_game_energy_at_hook; /* 0x26B40: time attack: Car.energy as game_car_hook last saw it (100 from
                                     game_start_race on). game_car_update gives a player's machine that has not
                                     finished CAR_FLAG2_TIME_ATTACK_VOID when its energy is exactly 100 and not
                                     above this value while Car.boost_burn_timer runs without CAR_FLAG3_PIT
                                     (not while a replay is played back) */
static f32 s_game_energy_at_update; /* 0x26B44: time attack: Car.energy at the end of game_car_update for a machine
                                       that has not finished (100 from game_start_race on). game_car_hook gives
                                       such a machine CAR_FLAG2_TIME_ATTACK_VOID when its energy is above this
                                       value or above 100 */
static u32 s_game_take_pad_kinds; /* 0x26B48: game_car_hook takes the players' controller kinds (Car.control_mode)
                                     while it is set: set by the start countdown between 4 and 1 seconds (with a
                                     replay only at 239 frames, after replay_start), cleared by game_init and
                                     game_reset_race */
static s32 s_game_state_frame;                  /* 0x26B4C: frames in the current race state */
static s32 s_game_menu_hold; /* 0x26B50: this frame the pause menu holds the race: game_update, which clears it
                                first, does not run the race state, and game_is_race_over returns 1 while a
                                race is set up. Set outside a replay playback when the menu opens and while
                                the race pause menu is handled (game_menu_handle); with the menu open also
                                in a replay playback while ghost_is_saving or rep_memcard_is_busy and the
                                frame after that, and with GAME_SETTINGS_FLAG_PAUSED while
                                g_game_hook_stopped is set */
static u8 s_game_mission_state;                 /* 0x26B54: the mission display of the pause menu: "Mission
                                                   Display" sets it to 1 (game_menu_handle), the story module's
                                                   pause hook steps it on (game_get_mission_state) */
static s32 s_game_unk_26B58;                    /* 0x26B58: set by "Status" of the pause menu (game_menu_handle) */
static u8 s_game_cup_machines[GAME_RACER_NUM];  /* 0x26B5C: the machines of the racers of the cup */
static s16 s_game_count_up_event; /* 0x26B7A: the "dummy_count_up" event, -1: none (a time attack without it
                                     counts as a plain race) */
static u8 s_game_cpu_racers;                     /* 0x26B7C: computer racers set by game_set_cpu_racers */
CarRacerEntry g_car_racer_entries[CAR_RACER_ENTRY_NUM]; /* 0x26B80 (30 entries on the console) */
static u8 s_game_unk_26C16;                     /* 0x26C16 */
static void* s_game_block2;                     /* 0x26C18 */
static u32 s_game_racers_set_up; /* 0x26C1C: game_setup_racers has run (game_init clears it before): only then
                                    game_exit takes down the cameras, the light buffer, the pilot faces, the
                                    machines and burners, s_game_heap3 with its block and the effects */
static u32 s_game_time_count;                   /* 0x26C20: argument of the "time_count_dec" event */
static u8 s_game_unk_26C24;                     /* 0x26C24 */
static s32 s_game_state_timer;                    /* 0x26C28: a frame count-down of the race states (course view:
                                                   frames left; race start: 60); game_get_state_timer returns it */
static u32 s_game_end_now_due;                    /* 0x26C2C: end the race now (game_end_now) */
static s32 s_game_heap;                         /* 0x26C30: the heap of the race */
static u32 s_game_capture_size;                 /* 0x26C34 */
static s32 s_game_sound_init_event;             /* 0x26C38 */
static u32 s_game_block_size;                   /* 0x26C3C */
static void* s_game_block;                      /* 0x26C40 */
static u32 s_game_block2_size;                  /* 0x26C44 */
static f32 s_game_fovy;                         /* 0x26C48: the perspective when the race was set up */
static f32 s_game_aspect;                       /* 0x26C4C */
static f32 s_game_near;                         /* 0x26C50 */
static f32 s_game_far;                          /* 0x26C54 */
static u8 s_game_sub_done;                      /* 0x26C58: the race of game_sub_start has ended */
static s32 s_game_time_limit_set; /* 0x26C5C: game_set_time_limit was called for the next race (game_init sets
                                     GAME_SETTINGS_FLAG_TIME_LIMIT; game_setup_race clears it) */
GameReplayStartFunc g_game_replay_start_func;   /* 0x26C60 */
static GameSetupFunc s_game_sub_exit_func;      /* 0x26C64: called with g_game_settings by game_exit */
static s16 s_game_countdown;                    /* 0x26C68: the start countdown in frames (argument of "start_countdown"
                                                   and "Starter") */
static u8 s_game_cup_intro_ended; /* 0x26C6A: set when "course_intro" ends in a Grand Prix (game_course_intro_exit) */
static s32 s_game_mini_stage_event;             /* 0x26C6C: the event of the course's mini stage of "course_intro"
                                                   (sel_mini_stage_start) */
/* 0x26C70 .. 0x381F4: the machine settings screen of the race state "customize" (sel_machine_setup_*, archive.c);
 * the dtk object at 0x26C68 covers all of it. */
static SelMachineSetup s_game_setup;                                           /* 0x26C70 */
static SelWait s_game_setup_waits[PAD_MAX_CONTROLLERS];                        /* 0x26CD8 */
static SelCar s_game_setup_cars[PAD_MAX_CONTROLLERS];                          /* 0x26D48 */
static SelRob s_game_setup_robs[PAD_MAX_CONTROLLERS];                          /* 0x280C8 */
static SelMachineModel s_game_setup_models[SEL_MACHINE_NUM];                   /* 0x2A7E0 */
static SelMachineDisp s_game_setup_disp[PAD_MAX_CONTROLLERS];                  /* 0x35620 */
static CarView s_game_setup_views[PAD_MAX_CONTROLLERS];                        /* 0x37EA0 */
static CarView s_game_setup_views2[PAD_MAX_CONTROLLERS];                       /* 0x38030 */
static s32 s_game_setup_car_tasks[PAD_MAX_CONTROLLERS];                        /* 0x381C0 */
static s32 s_game_setup_rob_tasks[PAD_MAX_CONTROLLERS * SEL_VARIANT_NUM];      /* 0x381D0 */
static s32 s_game_setup_disp_task;                                             /* 0x381F0 */
static u8 s_game_own_scene_taken; /* 0x381F4: GAME_SETTINGS_FLAG_OWN_SCENE was set when "customize" or
                                     "race_result" started: the state's init takes the flag away and its exit
                                     sets it again */
static s8 s_game_course_view_paused;           /* 0x381F5: the course view waits for its music (paused at the
                                                   start) before its events and the live camera run */
static s32 s_game_story_ghost_event;            /* 0x381F8: the "StoryGhostStartDisp" event */
static s32 s_game_unk_381FC;                    /* 0x381FC: cleared by the race init */
u8 g_game_result_delay;                            /* 0x38200 */
static u16 s_game_arrow_timer[4];               /* 0x38204: per view, frames the machine has been facing away from
                                                   the course direction (0..110; the "yajirushi_disp" arrow) */
static u8 s_game_capture_count;                 /* 0x3820C: the captures in ARAM (game_init clears it,
                                                   game_clear_captures) */
static u32 s_game_capture_timer;                /* 0x38210: frames left of the capture countdown (game_capture_start) */
static u32 s_game_capture_start;                /* 0x38214: the capture may be taken once the countdown is below it */
static ARQRequest s_game_capture_arq;           /* 0x38218: the copy of the capture into ARAM (the dtk object is 0x238
                                                   bytes; nothing references the rest) */
/* port: on the console the capture of the interview mode is written over the start-up logo image (main.dol
 * g_boot_logo_image, 0x25800 bytes, free after the start-up), which s_game_capture_buf marks with (void*)-1; the
 * port gives it a buffer of its own of the same size and marks it with the address of s_game_capture_logo_tag. */
static _Alignas(32) u8 s_game_capture_logo_image[0x25800];
static u8 s_game_capture_logo_tag;
#define GAME_CAPTURE_BUF_LOGO ((void*)&s_game_capture_logo_tag)
static Tpl* s_game_common_tpl;                  /* 0x38450 */
Gma* g_common_gma;                              /* 0x38454 */
Gma* g_efcmdl_gma;                              /* 0x38458 */
static Tpl* s_game_efcmdl_tpl;                  /* 0x3845C */
Gma* g_game_extra_gma[GAME_EXTRA_GMA_NUM];      /* 0x38460 */
static s32 s_game_extra_entrynum[GAME_EXTRA_GMA_NUM]; /* 0x3847C: DVD entry number of the loaded archive */
static Tpl* s_game_extra_tpl[GAME_EXTRA_GMA_NUM];     /* 0x38498 */
static s32 s_game_rumble_event;                       /* 0x7F04C: the "RumbleMain" event */
u32 g_game_aram_marks[GAME_ARAM_MARK_NUM];            /* 0x8B5F4 */
ProfileWork g_profile_work;                           /* 0x8B614 */
s16 g_sel_own_panel_y;                                /* 0x8CA20 */
s16 g_sel_own_panel_x;                                /* 0x8CA22 */

/* The next value of the game's random numbers (0 .. 0x7FFF; inlined in the original, dol/main_data.h). */
static inline u32 game_rand(void) {
    g_rand_seed = g_rand_seed * 0x676A4B6Bu + 0x33CBu;
    return (g_rand_seed >> 16) & 0x7FFF;
}

/* port: these event functions are declared without the event argument by their units; the events of
 * game.c call them through these wrappers. */
#define GAME_EVENT_WRAPPER(wrapper, func)     static void wrapper(void* arg) {              (void)arg;                                func();                               }
GAME_EVENT_WRAPPER(game_event_effect_update, effect_update)
GAME_EVENT_WRAPPER(game_event_effect_pre_draw, effect_hboard_plane_pre_draw)
GAME_EVENT_WRAPPER(game_event_effect_draw, effect_draw)
GAME_EVENT_WRAPPER(game_event_effect_post_draw, effect_hboard_plane_draw)
GAME_EVENT_WRAPPER(game_event_car_marker_update, car_marker_update)
GAME_EVENT_WRAPPER(game_event_car_marker_draw, car_marker_draw)
GAME_EVENT_WRAPPER(game_event_sprite_order_draw, sprite_order_draw)
GAME_EVENT_WRAPPER(game_event_fog_off, screen_fog_off)
GAME_EVENT_WRAPPER(game_event_burner_update, burner_update_all)
GAME_EVENT_WRAPPER(game_event_burner_draw, burner_draw_all)
GAME_EVENT_WRAPPER(game_event_result_update, sel_result_update)
GAME_EVENT_WRAPPER(game_event_result_draw, race_msg_draw)
GAME_EVENT_WRAPPER(game_event_car_lod, car_models_budget_lod)
GAME_EVENT_WRAPPER(game_event_stage_calc, stage_update)
GAME_EVENT_WRAPPER(game_event_bg_update, bg_update)
GAME_EVENT_WRAPPER(game_event_fog_main, screen_fog_set)
GAME_EVENT_WRAPPER(game_event_stage_draw, stage_draw_mesh_objects)
GAME_EVENT_WRAPPER(game_event_bg_draw, bg_draw)
GAME_EVENT_WRAPPER(game_event_phys_draw, phys_draw)
GAME_EVENT_WRAPPER(game_event_phys_draw_post_bg, phys_draw_post_bg)
GAME_EVENT_WRAPPER(game_event_phys_shadow, phys_shadow_pre_render)
GAME_EVENT_WRAPPER(game_event_phys_update, phys_update)

/* "GameMenuWidgetDisp": draws the menu widget given as the event argument. */
static void game_event_menu_widget_draw(void* arg) { game_menu_widget_draw(arg); }

/* A race hook asked to end the race (GAME_HOOK_END): fades out towards GameSettings.next_mode; a VS
 * battle (race kind 0) in which a player has points (GameSettings.vs_points) goes to the winning scene with the
 * places of the players (g_car_race_info). Inlined after every hook call in the original. */
static inline void game_hook_end_race(void) {
    s32 i;
    s32 j;
    u8 rank;

    s_game_next_mode = g_game_settings.next_mode;
    if (g_game_settings.race_kind == GAME_RACE_KIND_VS) {
        for (i = 0; i < g_game_settings.players; i++) {
            if (g_game_settings.vs_points[i] == 0) {
                continue;
            }
            if (!(g_game_settings.flags & GAME_SETTINGS_FLAG_WINNING)) {
                game_calc_total_ranking();
                if (g_game_race_state <= SMD_GAME_RACE) {
                    for (j = 0; j < g_game_settings.players; j++) {
                        rank = g_game_settings.results[j].rank;
                        g_car_race_info.entries[rank].pilot = g_game_settings.results[j].face;
                        g_car_race_info.entries[rank].color_bit = s_game_racer_color_bit[j];
                        g_car_race_info.racer_at_rank[rank] = (u8)j;
                    }
                } else {
                    for (j = 0; j < g_game_settings.players; j++) {
                        rank = g_game_settings.results[j].prev_rank;
                        g_car_race_info.entries[rank].pilot = g_game_settings.results[j].face;
                        g_car_race_info.entries[rank].color_bit = s_game_racer_color_bit[j];
                        g_car_race_info.racer_at_rank[rank] = (u8)j;
                    }
                }
                g_car_race_info.winning_flags |= 2;
                g_car_race_info.vs_players = g_game_settings.players;
                g_car_race_info.next_mode = g_game_settings.next_mode;
                g_game_settings.flags |= GAME_SETTINGS_FLAG_WINNING;
                s_game_next_mode = MD_WINNING;
            }
            break;
        }
    }
    fade_start(0, 30, s_game_event_list3);
    g_sound_bgm_flags |= SOUND_BGM_FADE_OUT_0 | SOUND_BGM_FADE_OUT_1 | SOUND_SE_FADE_OUT;
    g_game_leaving = 1;
    if (g_game_settings.race_kind == GAME_RACE_KIND_VS) {
        s_game_new_cup = 1;
    }
    load_cancel_all();
    car_set_debug_keys(0);
}

/* Calls a race hook with g_game_settings (when there is one) and handles its result; returns it (0 without
 * a hook). Inlined in the original. */
static inline u32 game_run_hook(GameSettingsHook hook) {
    u32 ret;

    g_game_hook_stopped = 0;
    if (hook == NULL) {
        return 0;
    }
    ret = (u32)hook(&g_game_settings);
    if (ret & GAME_HOOK_STOP) {
        g_game_hook_stopped = 1;
    }
    if ((ret & GAME_HOOK_END) && g_game_leaving == 0) {
        game_hook_end_race();
    }
    return ret;
}

/* "dummy_count_up" (the argument is GameSettings.count_up_frames): counts the frames of the race while it runs; in
 * race kind 2 the race becomes kind 6 once the count differs from the race clock (GameSettings.race_clock). */
/* @orig main_rel 0x0002C768 */
void game_event_dummy_count_up(void* arg) {
    u32* count = arg;

    if (g_game_race_state != SMD_GAME_RACE) {
        return;
    }
    if (g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY_PLAYBACK) {
        return;
    }
    if (g_game_settings.race_kind == GAME_RACE_KIND_TIME_ATTACK && *count != g_game_settings.race_clock) {
        g_game_settings.race_kind = GAME_RACE_KIND_PLAIN;
    }
    (*count)++;
}

/* Moves one channel of a colour towards its target by step (the target at most). Inlined in the original. */
static inline void game_color_step_channel(u8* value, u8 target, s32 step) {
    if (*value == target) {
        return;
    }
    if (*value > target) {
        if (*value > target + step) {
            *value = (u8)(*value - step);
        } else {
            *value = target;
        }
    } else {
        if (*value < target - step) {
            *value = (u8)(*value + step);
        } else {
            *value = target;
        }
    }
}

/* Moves a colour towards a target colour by step per channel (the pause menu's item colours). */
/* @orig main_rel 0x0002C7C4 */
void game_color_step(GXColor* color, const GXColor* target, s32 step) {
    game_color_step_channel(&color->r, target->r, step);
    game_color_step_channel(&color->g, target->g, step);
    game_color_step_channel(&color->b, target->b, step);
    game_color_step_channel(&color->a, target->a, step);
}

/* "replay_exit_gap" (game_replay_pause_hook): once the white fade-out has ended, ends the replay: the race result
 * follows (flag 0x1000, the first player at the goal), the ghost stops (state 4) and the event ends itself. */
/* @orig main_rel 0x0002C908 */
void game_event_replay_exit_gap(void* arg) {
    (void)arg;
    if (fade_is_active() != 0) {
        return;
    }
    g_game_settings.flags |= GAME_SETTINGS_FLAG_RECORD;
    s_game_state = SMD_GAME_RACE_RESULT;
    g_game_goal_timers[0] = 0;
    s_game_screens_finished |= 1;
    s_game_race_over = 0;
    s_game_live_target = 0;
    ghost_set_state(4);
    event_end_self();
}

/* The pause hook of a replay (GameSettings.pause_hook, installed by game_menu_open): the "Quitting Replay. OK?" widget
 * s_game_menu_widget - left / right choose the answer, B or START cancel, A answers. Yes during the race starts the
 * white fade-out and "replay_exit_gap" (in a cup race the live camera's flag Car.camera_index goes back to machine 0);
 * every answer closes the pause menu and removes the hook. Returns GAME_HOOK_STOP (0 while the widget is hidden). */
/* @orig main_rel 0x0002C97C */
s32 game_replay_pause_hook(GameSettings* settings) {
    GameMenuWidget* widget;
    const PadButtons* pad;
    u16 pressed;
    s32 cancel;
    s32 ok;
    s16 i;
    GXColor white;

    (void)settings;
    /* While a fade runs, the hook does nothing. */
    if (fade_is_active() != 0) {
        return GAME_HOOK_STOP;
    }
    widget = &s_game_menu_widget;
    if (!(widget->flags & GAME_MENU_WIDGET_SHOWN)) {
        return 0;
    }
    pad = &g_pad_buttons[s_game_pause_port];
    /* Left puts the cursor on YES (0), right on NO (1). */
    if ((pad->repeat & PAD_BUTTON_LEFT) || (pad->stick_repeat & PAD_STICK_LEFT)) {
        widget->cursor = 0;
        return GAME_HOOK_STOP;
    }
    if ((pad->repeat & PAD_BUTTON_RIGHT) || (pad->stick_repeat & PAD_STICK_RIGHT)) {
        widget->cursor = 1;
        return GAME_HOOK_STOP;
    }
    /* A answers the chosen side; B or START cancels. */
    pressed = pad->pressed;
    cancel = 0;
    ok = 0;
    if ((pressed & PAD_BUTTON_B) || (pressed & PAD_BUTTON_START)) {
        cancel = 1;
    } else if (pressed & PAD_BUTTON_A) {
        if (widget->cursor == 0) {
            ok = 1;
        } else {
            cancel = 1;
        }
    }
    /* An answer marks the widget; YES during the race also starts the white fade-out. */
    if (cancel != 0 || ok != 0) {
        if (cancel != 0) {
            widget->flags |= GAME_MENU_WIDGET_CANCEL;
        } else if (ok != 0) {
            widget->flags |= GAME_MENU_WIDGET_OK;
            if (g_game_race_state == SMD_GAME_RACE) {
                /* "replay_exit_gap" ends the replay once the fade is over. */
                event_set_list(s_game_event_list3);
                event_add("replay_exit_gap", game_event_replay_exit_gap, NULL, 13);
                white = (GXColor){0xFF, 0xFF, 0xFF, 0x00};
                fade_set_color(&white);
                /* 120 frames when the race runs on the main heap (game_sub_start), else 30. */
                if (s_game_sub_main_heap != 0) {
                    fade_start(0, 120, s_game_event_list3);
                } else {
                    fade_start(0, 30, s_game_event_list3);
                }
                if (g_game_settings.race_kind == GAME_RACE_KIND_CUP) {
                    car_get(0)->camera_index = 0;
                    for (i = 1; i < (s8)car_get_num(); i++) {
                        car_get(i)->camera_index = -1;
                    }
                }
            }
        }
        s_game_menu_item = -1;
        g_game_settings.pause_hook = NULL;
    }
    game_menu_widget_update(widget);
    return GAME_HOOK_STOP;
}

/* The rewards of a Grand Prix after its last race (race kind GAME_RACE_KIND_CUP, GameSettings.cup_race >= 4), for
 * player 1 (results[0]) by his place in the cup's total ranking (game_calc_total_ranking): a win clears the cup at the
 * class (progress_set_cup_cleared), may unlock the Diamond cup (game_is_diamond_cup_unlockable), the Master class
 * (class 2, game_is_master_class_unlockable), the machine's ending movie (class 3) and AX course 0 (the AX cup). Then
 * the notice g_game_unlock_notice gets the first pilot of s_game_cup_unlocks[class][cup] not available yet (both
 * entries when he won, else only the first; 0xFFFE: the parts s_game_cup_unlock_parts), else the custom parts of the
 * reward level (s_game_cup_parts; level 5: all three missing, else the first missing one), and the tickets by his place
 * (s_game_cup_tickets). In the class 3 with the first four cups cleared it also gets the AX courses 1..5 not available
 * yet (sound_reward = 1). */
/* @orig main_rel 0x0002CBAC */
void game_cup_rewards(void) {
    const u16* row;
    u8 game_class;
    s32 cup;
    u8 rank;
    u8 machine;
    s32 found;
    s32 parts_found;
    s32 n;
    s32 i;
    s32 j;
    s32 level;
    s32 ticket;
    s32 all;
    s32 cleared2;
    s32 cleared3;
    u16 id;
    s16 part;

    if (g_game_settings.race_kind != GAME_RACE_KIND_CUP || g_game_settings.cup_race < 4) {
        return;
    }
    found = 0;
    game_class = game_get_class();
    cup = g_game_settings.cup - 1;
    game_calc_total_ranking();
    rank = g_game_settings.results[0].prev_rank;
    if (rank == 0) {
        machine = g_game_settings.results[0].machine;
        progress_set_cup_cleared(game_class, (u8)cup);
        if (game_is_diamond_cup_unlockable() != 0) {
            progress_unlock_diamond_cup();
        }
        if (game_class == 2 && game_is_master_class_unlockable() != 0) {
            progress_unlock_master_class();
        }
        if (game_class == 3) {
            progress_unlock_ending_movie(machine);
        }
        if ((u8)cup + 1 == GAME_CUP_AX && progress_is_ax_course_available(0) == 0) {
            g_game_unlock_notice.ax_courses[g_game_unlock_notice.ax_course_num++] = 0;
        }
        n = 2;
    } else {
        n = 1;
    }

    /* a pilot (or the parts of s_game_cup_unlock_parts) */
    for (i = n; i > 0; i--) {
        id = s_game_cup_unlocks[game_class][cup][i - 1];
        if (id == GAME_UNLOCK_PARTS) {
            found = 0;
            for (j = 0; j < (s32)ARRAY_COUNT(s_game_cup_unlock_parts); j++) {
                part = (s16)s_game_cup_unlock_parts[j];
                if (progress_is_part_available(part) == 0) {
                    found = 1;
                    g_game_unlock_notice.parts[g_game_unlock_notice.part_count++] = (u16)part;
                }
            }
            if (found != 0) {
                break;
            }
        } else if (id != GAME_UNLOCK_NONE && progress_is_pilot_available((s16)id) == 0) {
            found = 1;
            g_game_unlock_notice.pilots[g_game_unlock_notice.pilot_count++] = (u8)id;
            break;
        }
    }

    /* else custom parts */
    if (found == 0) {
        level = 1;
        if (rank == 0) {
            if (game_class == 0) {
                level = 2;
            } else if (game_class == 1) {
                level = 4;
            } else {
                for (i = 0; i < 3; i++) {
                    cleared2 = progress_is_cup_cleared(2, (u8)i);
                    cleared3 = progress_is_cup_cleared(3, (u8)i);
                    if ((s16)cup != i && cleared2 == 0 && cleared3 == 0) {
                        break;
                    }
                }
                if (i == 3) {
                    level = 5;
                } else {
                    level = 4;
                }
            }
        } else if (game_class > 0) {
            level = 2;
        }
        parts_found = 0;
        for (n = level; n > 0; n--) {
            if (level == 2 && rank == 0 && n == level) {
                row = s_game_cup_parts[2];
            } else {
                row = s_game_cup_parts[n - 1];
            }
            for (j = 0; j < 3; j++) {
                part = (s16)row[j];
                if (progress_is_part_available(part) == 0) {
                    parts_found = 1;
                    g_game_unlock_notice.parts[g_game_unlock_notice.part_count++] = (u16)part;
                    if (n != 5) {
                        break;
                    }
                }
            }
            if (parts_found != 0) {
                break;
            }
        }
    }

    /* the tickets */
    if (rank == 0) {
        ticket = 0;
    } else if (rank == 1) {
        ticket = 1;
    } else if (rank == 2) {
        ticket = 2;
    } else if (rank < 9) {
        ticket = 3;
    } else if (rank < 19) {
        ticket = 4;
    } else {
        ticket = 5;
    }
    g_game_unlock_notice.tickets = s_game_cup_tickets[game_class][cup][ticket];

    /* the AX courses */
    if (game_class == 3) {
        all = 1;
        for (i = 0; i < 4; i++) {
            if (progress_is_cup_cleared(3, (u8)i) == 0) {
                all = 0;
            }
        }
        if (all != 0) {
            for (i = 1; i < 6; i++) {
                sel_cup_get_course(6, (s16)i); /* (the result is not used) */
                if (progress_is_ax_course_available((u8)i) == 0) {
                    g_game_unlock_notice.ax_courses[g_game_unlock_notice.ax_course_num] = (u8)i;
                    g_game_unlock_notice.ax_course_num++;
                }
            }
            g_game_unlock_notice.sound_reward = 1;
        }
    }
}

/* "disp_fail_record" (game_setup_racers): tells for a while that the replay (GameUnlockNotice.replay_unsavable, or the
 * replay ran out) and/or the ghost (GameUnlockNotice.ghost_unsavable, or race kind 2) of the race cannot be saved; the
 * message stays at the race result until the save menu opens. */
/* @orig main_rel 0x0002D038 */
void game_event_disp_fail_record(void* arg) {
    FontSprite sprite;
    s32 started = 0;
    s32 msg = -1;
    f32 t;
    f32 frame_scale;
    f32 frame_size;
    f32 text_alpha;
    f32 width;
    f32 height;
    f32 x;

    (void)arg;
    /* decide whether the replay message should be shown */
    if (!(g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY) ||
        (replay_is_not_ended() != 0 && g_game_unlock_notice.replay_unsavable == 0)) {
        g_game_unlock_notice.fail_replay = 0;
    } else {
        if (g_game_unlock_notice.fail_timer == 0) {
            g_game_unlock_notice.fail_replay = 1;
            started = 1;
        } else if (g_game_unlock_notice.fail_replay == 0 && g_game_unlock_notice.fail_timer >= 180) {
            g_game_unlock_notice.fail_replay = 1;
            g_game_unlock_notice.fail_timer = 0;
            g_game_unlock_notice.fail_text = NULL;
        }
        if (g_game_unlock_notice.fail_timer == 0 && g_game_unlock_notice.fail_replay != 0) {
            msg = 1;
        }
    }
    /* decide whether the ghost message should be shown */
    if (g_game_unlock_notice.ghost_unsavable != 0 ||
        (g_game_settings.race_kind == GAME_RACE_KIND_TIME_ATTACK && ghost_is_rec_overflow() != 0)) {
        if (g_game_unlock_notice.fail_timer == 0) {
            g_game_unlock_notice.fail_ghost = 1;
            started++;
        } else if (g_game_unlock_notice.fail_ghost == 0 && g_game_unlock_notice.fail_timer >= 180) {
            g_game_unlock_notice.fail_ghost = 1;
            g_game_unlock_notice.fail_timer = 0;
            g_game_unlock_notice.fail_text = NULL;
        }
        if (started == 2) {
            msg = 0;
            g_game_unlock_notice.fail_text = NULL;
        } else if (g_game_unlock_notice.fail_timer == 0 && g_game_unlock_notice.fail_ghost != 0 && msg == -1) {
            msg = 2;
        }
    } else {
        g_game_unlock_notice.fail_ghost = 0;
    }
    /* nothing to show: clear the notice */
    if (g_game_unlock_notice.fail_replay == 0 && g_game_unlock_notice.fail_ghost == 0) {
        g_game_unlock_notice.fail_timer = 0;
        g_game_unlock_notice.fail_text = NULL;
        return;
    }

    if (ghost_is_saving() != 0 || rep_memcard_is_busy() != 0) {
        /* the save menu is open: fade out */
        if (g_game_unlock_notice.fail_timer == 0) {
            return;
        }
        if (g_game_unlock_notice.fail_timer > 15) {
            g_game_unlock_notice.fail_timer = 15;
        } else {
            g_game_unlock_notice.fail_timer--;
        }
    } else if (g_game_race_state >= SMD_GAME_RACE_RESULT) {
        /* From the race result on: only while no result screen is up (g_sel_result_screen 10); the timer stops at
         * 60. */
        if (g_sel_result_screen != 10) {
            g_game_unlock_notice.fail_timer = 0;
            return;
        }
        if (g_game_unlock_notice.fail_timer == 0) {
            msg += 3;
        }
        g_game_unlock_notice.fail_timer += (g_game_unlock_notice.fail_timer < 60);
    } else {
        /* Before the race result: nothing is shown. */
        g_game_unlock_notice.fail_timer = 0;
        g_game_unlock_notice.fail_text = NULL;
        return;
    }

    /* t: 0 to 1 over the first 15 frames, back to 0 from frame 165 on. */
    if (g_game_unlock_notice.fail_timer < 15) {
        t = (f32)g_game_unlock_notice.fail_timer / 15.0f;
    } else if (g_game_unlock_notice.fail_timer > 165) {
        t = 1.0f - (f32)(g_game_unlock_notice.fail_timer - 165) / 15.0f;
    } else {
        t = 1.0f;
    }
    /* frame_scale is full at t 0.1, frame_size at t 0.9; the text fades in above t 0.9. */
    frame_scale = 10.0f * t;
    if (frame_scale > 1.0f) {
        frame_scale = 1.0f;
    }
    frame_size = 1.25f * (t - 0.1f);
    if (frame_size < 0.0f) {
        frame_size = 0.0f;
    }
    text_alpha = 10.0f * (t - 0.9f);
    if (text_alpha < 0.0f) {
        text_alpha = 0.0f;
    }
    font_print_reset();
    font_print_set_shadow();
    font_print_set_z(0.0006f);
    font_print_set_space_scale(0.4f);
    font_print_set_scale(0.75f, 0.75f);
    font_print_set_align(FONT_ALIGN_CENTER);
    font_print_set_alpha(text_alpha);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    /* The text is chosen and translated once per message. */
    if (g_game_unlock_notice.fail_text == NULL) {
        /* port: msg is 0..5 here (a text is chosen only in the frame a message starts) */
        g_game_unlock_notice.fail_text = lang_gettext(s_game_fail_texts[msg]);
    }
    width = font_get_text_width(g_game_unlock_notice.fail_text);
    height = font_get_text_height(g_game_unlock_notice.fail_text);
    x = 70.0f + width * 0.5f;
    font_print_set_pos(x, 36.0f);
    font_print(g_game_unlock_notice.fail_text);
    /* Draw the tiled frame around the text. */
    sprite = g_font_sprite_default;
    sprite.x = x;
    sprite.y = 16.0f + 0.5f * (45.0f + height);
    sprite.z = 0.0008f;
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite.alpha = t;
    sprite.id = 2;
    sprite_put_frame_tiled(&sprite, (s32)(18.0f * frame_scale), (s32)(45.0f * frame_scale),
                           (s32)((50.0f + width) * frame_size), (s32)((45.0f + height) * frame_size));
}

/* Builds the message of the "new item unlocked" notice (its text and size) for its kind and makes the item
 * available: 0 the tickets won (added to the progress), 1 the staff ghost of a course (ghost.c
 * ghost_staff_set_available), 2 a story chapter, 3 a sound reward (progress_set_reward), from 4 on the pilots (their
 * machines), then the custom parts, then the AX courses of the notice. Plays the notice sound. */
/* @orig main_rel 0x0002D524 */
void game_notice_setup(GameUnlockNotice* notice) {
    char machine_name[64]; /* port: 32 bytes on the console */
    char part_name[64];    /* port: 60 bytes on the console */
    const char* format;
    const char* name;
    u32 tickets;
    u16 index;
    s32 prev;

    if (notice->kind == GAME_NOTICE_TICKETS) {
        tickets = progress_get_tickets();
        sprintf(notice->text, lang_gettext(s_game_msg_tickets), notice->tickets);
        progress_set_tickets(tickets + notice->tickets);
        notice->tickets = 0;
    } else if (notice->kind == GAME_NOTICE_STAFF_GHOST) {
        name = g_course_names[notice->course][g_language];
        sprintf(notice->text, lang_gettext(s_game_msg_staff_ghosts), name);
        ghost_staff_set_available(g_game_settings.course);
    } else if (notice->kind == GAME_NOTICE_STORY) {
        format = lang_gettext(s_game_msg_story);
        sprintf(notice->text, format, s_game_story_chapter_names[notice->next_chapter & 0xF][g_language]);
        progress_make_story_chapter_available(notice->next_chapter & 0xF);
        progress_set_story_chapter_new(notice->next_chapter & 0xF);
    } else if (notice->kind == GAME_NOTICE_SOUND) {
        name = lang_gettext(s_game_sound_reward_names[notice->sound_reward]);
        sprintf(notice->text, lang_gettext(s_game_msg_sounds), name);
        progress_set_reward(notice->sound_reward);
    } else {
        index = (u16)(notice->kind - GAME_NOTICE_ITEMS);
        if (index < notice->pilot_count) {
            car_get_display_name(notice->pilots[index], (s16)g_language, machine_name);
            sprintf(notice->text, lang_gettext(s_game_msg_machine), machine_name);
            progress_make_pilot_available(notice->pilots[index]);
        } else if (index < notice->pilot_count + notice->part_count) {
            index = (u16)(index - notice->pilot_count);
            sel_get_part_name_first((s16)notice->parts[index], part_name, (s16)g_language);
            sprintf(notice->text, lang_gettext(s_game_msg_parts), part_name);
            progress_make_part_available((s16)notice->parts[index]);
        } else {
            index = (u16)(index - (notice->pilot_count + notice->part_count));
            name = g_course_names[sel_cup_get_course(6, notice->ax_courses[index])][g_language];
            sprintf(notice->text, lang_gettext(s_game_msg_ax_courses), name);
            progress_make_ax_course_available(notice->ax_courses[index]);
        }
    }
    font_print_reset();
    font_print_set_scale(0.8f, 0.8f);
    font_print_set_space_scale(0.4f);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_align(FONT_ALIGN_CENTER);
    prev = font_set_proportional(1);
    notice->width = 80.0f + font_get_text_width(notice->text);
    notice->height = 60.0f + font_get_text_height(notice->text);
    font_set_proportional(prev);
    sound_se_play_unmuted(0xA9011700);
}

/* The draw event of the unlock notice (the argument is the notice; game_notice_start adds it): ends itself once the
 * notice is no longer active; else draws its message (fading in with GameUnlockNotice.alpha), the A button mark below
 * it and its frame (growing in). */
/* @orig main_rel 0x0002D888 */
void game_event_notice_draw(void* arg) {
    GameUnlockNotice* notice = arg;
    FontSprite sprite;
    f32 corner_scale;
    f32 frame_scale;
    f32 text_alpha;
    u32 width;
    u32 height;
    u32 corner_h;
    s32 prev;
    f32 t;

    if (notice->active == 0) {
        event_end_self();
        return;
    }
    t = notice->alpha;
    corner_scale = 10.0f * t;
    if (corner_scale > 1.0f) {
        corner_scale = 1.0f;
    }
    frame_scale = 1.25f * (t - 0.1f);
    if (frame_scale < 0.0f) {
        frame_scale = 0.0f;
    }
    text_alpha = 10.0f * (t - 0.9f);
    if (text_alpha < 0.0f) {
        text_alpha = 0.0f;
    }
    font_print_reset();
    font_print_set_shadow();
    font_print_set_z(0.0006f);
    font_print_set_align(FONT_ALIGN_CENTER);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_space_scale(0.4f);
    font_print_set_alpha(text_alpha);
    font_print_set_scale(0.8f, 0.8f);
    font_print_set_pos((f32)(u16)notice->x, (f32)(u16)notice->y);
    prev = font_set_ruby_display(0);
    font_print_ruby(notice->text);
    font_set_ruby_display(prev);
    font_print_set_pos((f32)(u16)notice->x, ((f32)(u16)notice->y + notice->height) - 45.0f);
    font_print_set_scale(1.0f, 1.0f);
    font_print("\x83\x9F"); /* the A button mark */
    width = (u32)(notice->width * frame_scale);
    height = (u32)(notice->height * frame_scale);
    sprite = g_font_sprite_default;
    sprite.x = (f32)(u16)notice->x;
    sprite.y = (f32)((u16)notice->y - 10) + 0.5f * notice->height;
    sprite.z = 0.0008f;
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite.alpha = notice->alpha;
    sprite.id = 2;
    corner_h = (u32)(45.0f * corner_scale);
    sprite_put_frame_tiled(&sprite, (s32)(u32)(18.0f * corner_scale), (s32)corner_h, (s32)width,
                           (s32)height);
}

/* The update event of the unlock notice (the argument is the notice; game_notice_start adds it): counts its timer; the
 * message grows in during the first 15 frames, then the timer is held at 119 until the interview module sets it to
 * 120 (A pressed; the sound plays), then the message shrinks within 15 frames and the next kind follows (the staff
 * ghost, the story chapter and the sound reward only when there is one that is not available yet; then the pilots,
 * parts and AX courses). After the last one the notice is reset and the event ends itself. */
/* @orig main_rel 0x0002DB50 */
void game_event_notice_update(void* arg) {
    GameUnlockNotice* notice = arg;
    f32 t;
    u8 last;
    s32 show;

    /* The timer is 120 only after A was pressed (see above): the sound plays. */
    if (notice->timer == 120) {
        sound_se_play_unmuted(0xA9011100);
    }
    notice->timer++;
    /* After the hold, the message fades out and the next unlock kind is chosen. */
    if (notice->timer > 120) {
        t = (f32)(notice->timer - 120);
        /* Once the fade is done, advance to the next notice or reset and end. */
        if (t > 15.0f) {
            /* last is the kind index past the final item notice. */
            last = (u8)(notice->part_count + (notice->pilot_count + notice->ax_course_num + GAME_NOTICE_ITEMS));
            notice->timer = 0;
            notice->kind++;
            /* The staff ghost: only with a course set and its staff ghost not available yet. */
            if (notice->kind == GAME_NOTICE_STAFF_GHOST) {
                show = 0;
                if (notice->course != 0xFF) {
                    show = ghost_staff_is_available(g_game_settings.course) != 0 ? 0 : 1;
                }
                if (show == 0) {
                    notice->kind = GAME_NOTICE_STORY;
                }
            }
            /* The story chapter: only a next chapter that is not available yet. */
            if (notice->kind == GAME_NOTICE_STORY) {
                if (notice->next_chapter == 0xFF) {
                    show = 0;
                } else {
                    show = progress_is_story_chapter_available(notice->next_chapter & 0xF) != 0 ? 0 : 1;
                }
                if (show == 0) {
                    notice->kind = GAME_NOTICE_SOUND;
                }
            }
            /* The sound reward: only one the player does not have yet. */
            if (notice->kind == GAME_NOTICE_SOUND) {
                if (notice->sound_reward == 0xFF) {
                    show = 0;
                } else {
                    show = progress_has_reward(notice->sound_reward) != 0 ? 0 : 1;
                }
                if (show == 0) {
                    notice->kind = GAME_NOTICE_ITEMS;
                }
            }
            /* No more unlocks: reset the notice and end the event. */
            if (notice->kind >= last) {
                /* port: 0xEC bytes on the console (the fields before replay_unsavable) */
                mem_set_fast(&g_game_unlock_notice, 0, (u32)offsetof(GameUnlockNotice, replay_unsavable));
                g_game_unlock_notice.x = 320;
                g_game_unlock_notice.y = 180;
                g_game_unlock_notice.kind = GAME_NOTICE_TICKETS;
                g_game_unlock_notice.timer = 0;
                g_game_unlock_notice.tickets = 0;
                g_game_unlock_notice.part_count = 0;
                g_game_unlock_notice.pilot_count = 0;
                g_game_unlock_notice.alpha = 0.0f;
                g_game_unlock_notice.text[0] = '\0';
                g_game_unlock_notice.active = 0;
                g_game_unlock_notice.course = 0xFF;
                g_game_unlock_notice.ax_course_num = 0;
                g_game_unlock_notice.next_chapter = 0xFF;
                g_game_unlock_notice.sound_reward = 0xFF;
                event_end_self();
                return;
            }
            /* The next message starts (alpha 0 this frame). */
            t = 15.0f;
            game_notice_setup(notice);
        }
        notice->alpha = 1.0f - t / 15.0f;
    } else {
        /* Fade the message in during the first 15 frames. */
        t = (f32)notice->timer / 15.0f;
        notice->alpha = t;
        /* Hold the message at full alpha until A is pressed. */
        if (t > 1.0f) {
            notice->alpha = 1.0f;
            if (notice->timer == 120) {
                notice->timer = 119;
            }
        }
    }
}

/* Prepares the winning scene / interview of a cup (unless done already, GAME_SETTINGS_FLAG_WINNING): ranks the
 * racers (game_calc_total_ranking), fills g_car_race_info.entries by the total ranking (pilot, machine, colour, custom
 * machine of the racers with a recorded machine), sums up the machines the main player destroyed in the cup and hands
 * his cup result to the winning module (g_game_main_player_result). With to_winning the race goes to the winning scene
 * afterwards (g_car_race_info.next_mode = GameSettings.next_mode, GAME_SETTINGS_FLAG_WINNING). */
/* @orig main_rel 0x0002DE00 */
void game_prepare_winning(s32 to_winning) {
    GameRacerResult* result;
    CarRaceInfoEntry* entry;
    u8 racers;
    s32 i;

    if (g_game_settings.flags & GAME_SETTINGS_FLAG_WINNING) {
        return;
    }
    game_calc_total_ranking();
    racers = g_game_settings.racers;
    g_car_race_info.vs_players = 0;
    for (i = 0; i < GAME_RACER_NUM && i < racers; i++) {
        result = &g_game_settings.results[i];
        entry = &g_car_race_info.entries[result->prev_rank];
        entry->pilot = result->face;
        entry->machine = result->machine;
        entry->color_bit = s_game_racer_color_bit[i];
        if (s_game_racer_records[i] != NULL) {
            entry->custom = &g_game_custom_machines[i];
        } else {
            entry->custom = NULL;
        }
    }
    result = &g_game_settings.results[car_get_main_player()];
    result->destroyed_total = 0;
    result->destroyed_total += result->destroyed[0];
    result->destroyed_total += result->destroyed[1];
    result->destroyed_total += result->destroyed[2];
    result->destroyed_total += result->destroyed[3];
    result->destroyed_total += result->destroyed[4];
    /* port: the console copies the result over g_car_race_info + 0xF0 (0xA0 bytes: entries[30], main_player_rank = its
     * prev_rank, result_tail); natively GameRacerResult is larger (it holds a pointer), so it goes to its own object
     * and main_player_rank is stored separately. */
    mem_copy_fast(&g_game_main_player_result, result, sizeof(GameRacerResult));
    g_car_race_info.main_player_rank = result->prev_rank;
    g_car_race_info.winning_flags = 0;
    if (to_winning != 0) {
        g_car_race_info.next_mode = g_game_settings.next_mode;
        g_game_settings.flags |= GAME_SETTINGS_FLAG_WINNING;
    }
}

/* Called every frame of the race state "race" (game_race_update) once the race is over: closes the pause menu (a
 * replay's "Quitting Replay. OK?" widget and pause hook too); once a player has finished (s_game_followed_at_goal)
 * switches from the final lap music to the goal music ("missionclear.adx" in race kind 5; in a cup race also the event
 * of game_capture_start(300)); then, when enough players are out of the race (s_game_players_handed; one less in race
 * kind 0), looks at the count of the first player at the goal (*s_game_followed_goal_timer): at 16 fades out (from
 * white, or from black in race kind 5, after a finish). Returns 1 when the race ends (no player at the goal yet, or at
 * the count 0: in race kind 0 once more players than needed are out), else 0. */
/* @orig main_rel 0x0002DF98 */
s32 game_race_over_update(void) {
    EventList* prev;
    GXColor color;
    s32 players;
    u16 count;

    /* Close the pause menu and the replay quit hook. */
    s_game_menu_item = -1;
    if ((g_game_settings.flags & (GAME_SETTINGS_FLAG_REPLAY | GAME_SETTINGS_FLAG_REPLAY_PLAYBACK)) ==
        (GAME_SETTINGS_FLAG_REPLAY | GAME_SETTINGS_FLAG_REPLAY_PLAYBACK)) {
        g_game_settings.pause_hook = NULL;
        s_game_menu_widget.flags &= ~GAME_MENU_WIDGET_SHOWN;
    }
    /* Once the followed player has finished, switch to the goal music. */
    if (g_sound_goal_bgm_pending != 0 && s_game_followed_at_goal != 0) {
        if (g_game_race_kind == GAME_RACE_KIND_STORY) {
            sound_bgm_play(g_sound_streams->adxt[0], GAME_BGM_MISSION_CLEAR);
        } else {
            sound_bgm_play(g_sound_streams->adxt[0], GAME_BGM_GOAL);
        }
        ADXT_Stop(g_sound_streams->adxt[1]);
        g_sound_goal_bgm_pending = 0;
        if (g_game_race_kind == GAME_RACE_KIND_CUP) {
            prev = event_set_list(s_game_event_list);
            game_capture_start(300);
            event_set_list(prev);
        }
    }
    /* The players that must be out of the race: all of them, one less in a VS race. */
    players = g_game_settings.players;
    if (players < 1) {
        players = 1;
    }
    if (s_game_followed_goal_timer == NULL) {
        return 1;
    }
    if (g_game_settings.race_kind == GAME_RACE_KIND_VS) {
        players--;
    }
    if (s_game_players_handed < players) {
        return 0;
    }
    /* At the goal count 16, fade out; at 0, end the race. */
    count = *s_game_followed_goal_timer;
    if (count == 16) {
        if (s_game_followed_at_goal != 0) {
            if (g_game_race_kind == GAME_RACE_KIND_STORY) {
                color = (GXColor){0x00, 0x00, 0x00, 0x00};
                fade_set_color(&color);
            } else {
                color = (GXColor){0xFF, 0xFF, 0xFF, 0x00};
                fade_set_color(&color);
            }
        }
        fade_start(0, 15, s_game_event_list3);
    } else if (count == 0) {
        if (g_game_settings.race_kind == GAME_RACE_KIND_VS) {
            return s_game_players_handed > players;
        }
        return 1;
    }
    s_game_followed_goal_timer_copy = *s_game_followed_goal_timer;
    return 0;
}

/* "to_gameover_event" (fail_result): once the fade-out has ended, goes to the race state "over"; when the race hook
 * leave_hook is due (s_game_leave_hook_due) runs it (GAME_HOOK_STOP: g_game_hook_stopped; GAME_HOOK_END: game_end_race;
 * GAME_HOOK_SKIP: the event stays for the next frame) and clears s_game_leave_hook_due; then the event ends itself. */
/* @orig main_rel 0x0002E1B8 */
void game_event_to_gameover(void* arg) {
    GameSettingsHook hook;
    u32 ret;

    (void)arg;
    if (fade_is_active() != 0) {
        return;
    }
    s_game_state = SMD_GAME_OVER;
    if (s_game_leave_hook_due != 0) {
        g_game_hook_stopped = 0;
        hook = g_game_settings.leave_hook;
        if (hook != NULL) {
            ret = (u32)hook(&g_game_settings);
            if (ret & GAME_HOOK_STOP) {
                g_game_hook_stopped = 1;
            }
            if (ret & GAME_HOOK_END) {
                game_end_race();
            }
            if (ret & GAME_HOOK_SKIP) {
                return;
            }
        }
        s_game_leave_hook_due = 0;
    }
    event_end_self();
}

/* Sums up the cup results before a race (game_reset_race): the points (a VS battle, race kind 0:
 * GameSettings.vs_points, the wins vs_wins and the rank) and the other per-race values of the races run so far;
 * marks this race's placing as running; then the ranking (game_calc_total_ranking in a cup after the first race,
 * else the racers' race ranks). */
/* @orig main_rel 0x0002E268 */
void game_sum_cup_results(void) {
    GameRacerResult* result;
    s32 i;
    s32 race;

    for (i = 0; i < g_game_settings.racers; i++) {
        result = &g_game_settings.results[i];
        result->points = 0;
        result->weighted_score_total = 0;
        result->destroyed_total = 0;
        if (g_game_settings.race_kind == GAME_RACE_KIND_VS) {
            /* port: vs_points / vs_wins have an entry per player only; for the racers after them the console reads
             * the variables that follow (garbage), natively they get 0 */
            if (i < (s32)ARRAY_COUNT(g_game_settings.vs_points)) {
                result->points = (u16)g_game_settings.vs_points[i];
                result->wins = g_game_settings.vs_wins[i];
            } else {
                result->points = 0;
                result->wins = 0;
            }
            result->rank = result->prev_rank;
        } else {
            for (race = 0; race < g_game_settings.cup_race; race++) {
                result->points += result->race_points[race];
                result->destroyed_total += result->destroyed[race];
                result->weighted_score_total += result->weighted_score[race];
            }
        }
        result->placing[g_game_settings.cup_race] = GAME_RACER_PLACING_RUNNING;
    }
    if (g_game_settings.cup_race != 0) {
        game_calc_total_ranking();
    } else {
        for (i = 0; i < g_game_settings.racers; i++) {
            u8 rank = g_game_settings.rank_course[i]->rank;

            g_game_settings.total_order[rank] = (u8)i;
            g_game_settings.results[i].prev_rank = rank;
        }
    }
}

/* The difference of two PROGRESS_TIME times in milliseconds (the later minus the earlier). Inlined in the
 * original. */
static inline s32 game_time_diff_ms(u32 a, u32 b) {
    u32 later;
    u32 earlier;
    s32 msec;
    s32 sec;
    s32 min;

    if (a > b) {
        later = a;
        earlier = b;
    } else {
        later = b;
        earlier = a;
    }
    msec = (s32)(later & 0xFFF) - (s32)(earlier & 0xFFF);
    min = (s32)((later >> 20) & 0xFF) - (s32)((earlier >> 20) & 0xFF);
    sec = (s32)((later >> 12) & 0xFF) - (s32)((earlier >> 12) & 0xFF);
    if (msec < 0) {
        sec--;
        msec += 1000;
    }
    if (sec < 0) {
        min--;
        sec += 60;
    }
    return msec + (sec + min * 60) * 1000;
}

/* Computes the pilot points of a racer's race (the pilotpoint module shows them; GameSettings.points_bonus raises the
 * placing and target bonuses by a quarter each): result->pilot_points[0] the placing (by the number of players in a
 * race kind 0 of up to 4 machines, else s_game_cup_place_points; 100 when the machine did not finish or in the other
 * race kinds), pilot_points[2] the time against the target time in race kind 2, pilot_points[1] the machines destroyed.
 * For a machine at the goal (CAR_FLAG_FINISHED) also pilot_points[5] the booster, speed_points the top speed (race kind
 * 2), win_points the win, special_points the specials, target_points the target time beaten (race kind 2) and
 * pilot_points[4] the safe driving. */
/* @orig main_rel 0x0002E3B4 */
void game_calc_pilot_points(GameRacerResult* result, struct Car* car) {
    /* the safe driving points by Car.respawn_count */
    const s16 safe_points[6] = {1000, -300, -400, -500, -500, -500};
    f32 bonus;
    u8 placing;
    u32 at_goal;
    u32 time;
    u32 target;
    u32 points;
    s32 penalty;
    s16 value;

    bonus = 1.0f + 0.25f * (f32)g_game_settings.points_bonus;
    placing = result->placing[g_game_settings.cup_race];
    at_goal = car->flags & CAR_FLAG_FINISHED;
    result->pilot_points[2] = 0;
    if (placing == GAME_RACER_PLACING_DISQUALIFIED || placing == GAME_RACER_PLACING_RUNNING) {
        if (g_game_settings.race_kind == GAME_RACE_KIND_TIME_ATTACK) {
            result->pilot_points[2] = 100;
            result->pilot_points[0] = 0;
        } else {
            result->pilot_points[0] = 100;
        }
    } else {
        switch (g_game_settings.race_kind) {
        case GAME_RACE_KIND_VS:
            if (g_game_settings.racers <= 4) {
                if (placing == 0 && g_game_settings.players == 2) {
                    result->pilot_points[0] = 500;
                } else {
                    result->pilot_points[0] = s_game_vs_place_points[(4 - g_game_settings.players) + placing];
                }
                break;
            }
            /* fallthrough */
        case GAME_RACE_KIND_CUP:
        case GAME_RACE_KIND_PLAIN:
            result->pilot_points[0] = (u16)(s32)(bonus * (f32)s_game_cup_place_points[placing]);
            break;
        case GAME_RACE_KIND_TIME_ATTACK:
            target = g_game_settings.target_time;
            time = result->time[g_game_settings.cup_race];
            if (target >= time) {
                points = (u32)game_time_diff_ms(target, time) / 2 + 1000;
                if (points > 30000) {
                    points = 30000;
                }
                result->pilot_points[2] = (u16)points;
            } else {
                penalty = 850 - game_time_diff_ms(target, time) / 50;
                if (penalty < 100) {
                    penalty = 100;
                }
                result->pilot_points[2] = (u16)penalty;
            }
            result->pilot_points[0] = 0;
            break;
        default:
            result->pilot_points[0] = 100;
            break;
        }
    }
    result->pilot_points[1] = s_game_destroy_points[result->destroyed[g_game_settings.cup_race]];
    if (at_goal != 0) {
        if (car->boost_count >= g_game_settings.booster_points_from) {
            value = (s16)(car->boost_count - g_game_settings.booster_points_from);
            value = (s16)(value * (g_game_settings.booster_points_step * 10));
            result->pilot_points[5] = (u16)(value + 500);
        } else {
            result->pilot_points[5] = 0;
        }
        if (car->max_speed >= (f32)g_game_settings.speed_points_base) {
            value = (s16)(s32)(car->max_speed - (f32)g_game_settings.speed_points_base);
            if (value > 1000) {
                value = 1000;
            }
            value = (s16)(value * 2);
            result->speed_points = (u16)(value + 200);
        } else {
            result->speed_points = 0;
        }
        if (g_game_settings.race_kind != GAME_RACE_KIND_TIME_ATTACK) {
            result->speed_points = 0;
        }
        result->win_points = 0;
        if (result->placing[g_game_settings.cup_race] == 0) {
            result->win_points = (u32)(s32)(10000.0f * bonus);
        }
        result->special_points = 0;
        if (!(car->flags2 & CAR_FLAG2_USED_PIT)) {
            result->special_points += 1000;
        }
        if (car->flags & CAR_FLAG_NO_INPUT) {
            result->special_points += 500;
        }
        if (car->machine >= 41) { /* after the Rainbow Phoenix (the custom machines) */
            result->special_points += 1000;
        }
        if ((result->time[g_game_settings.cup_race] & 0xFFF) == 0) {
            result->special_points += 5000;
        }
        if ((result->time[g_game_settings.cup_race] & 0xFFF) == 777) {
            result->special_points += 7777;
        }
        if (g_game_settings.race_kind == GAME_RACE_KIND_TIME_ATTACK &&
            result->time[g_game_settings.cup_race] <= g_game_settings.target_time) {
            result->target_points = (u32)(s32)(15000.0f * bonus);
        }
        if (car->respawn_count >= 6) {
            result->pilot_points[4] = (u16)-1000;
        } else {
            result->pilot_points[4] = (u16)safe_points[car->respawn_count];
        }
        if ((s16)result->pilot_points[4] > car->wall_hits * 5) {
            result->pilot_points[4] = (u16)((s16)result->pilot_points[4] - car->wall_hits * 5);
        } else {
            result->pilot_points[4] = 0;
        }
    } else {
        result->pilot_points[5] = 0;
        result->speed_points = 0;
        result->win_points = 0;
        result->special_points = 0;
        result->pilot_points[4] = 0;
        result->target_points = 0;
    }
    result->unk_9A = 0;
    result->pilot_points[3] = 0;
}

/* Stores the result of a racer's race once its machine has stopped racing (game_car_update; the placing still says
 * running or disqualified): the race time, the best lap, the top speed (at most 9999), the machines destroyed (at
 * most 30); a machine that did not reach the goal (no CAR_FLAG_FINISHED) is disqualified (no points outside race
 * kind 0), one at the goal gets its place among the racers (GameSettings.rank_order), its race points (outside race
 * kind 0) and weighted_score. Then its pilot points (game_calc_pilot_points). */
/* @orig main_rel 0x0002E928 */
void game_store_racer_result(struct Car* car) {
    GameRacerResult* result;
    CarCourse* course;
    u8 race;
    u8 destroyed;
    u8 placing;
    s32 rank;
    s32 factor;

    result = &g_game_settings.results[car->index];
    race = g_game_settings.cup_race;
    course = car->course;
    placing = result->placing[race];
    /* Only while the placing still says running or disqualified. */
    if (placing != GAME_RACER_PLACING_DISQUALIFIED && placing != GAME_RACER_PLACING_RUNNING) {
        return;
    }
    /* Store the race time and best lap in packed PROGRESS_TIME format. */
    result->time[race] = PROGRESS_TIME(course->total_time.min, course->total_time.sec, course->total_time.msec);
    result->best_lap[race] =
        PROGRESS_TIME(course->best_lap_time.min, course->best_lap_time.sec, course->best_lap_time.msec);
    if (car->max_speed > 9999.0f) {
        result->max_speed[race] = 9999;
    } else {
        result->max_speed[race] = (u16)(s32)car->max_speed;
    }
    destroyed = car->ko_count;
    if (destroyed > 30) {
        result->destroyed[race] = 30;
    } else {
        result->destroyed[race] = destroyed;
    }
    /* A machine that did not finish is disqualified. */
    if (!(car->flags & CAR_FLAG_FINISHED)) {
        result->placing[race] = GAME_RACER_PLACING_DISQUALIFIED;
        if (g_game_settings.race_kind != GAME_RACE_KIND_VS) {
            result->race_points[race] = 0;
            result->weighted_score[race] = 0;
        }
    } else {
        /* Find this racer's placing in the rank order. */
        for (rank = 0; rank < g_game_settings.racers; rank++) {
            if (car->index == g_game_settings.rank_order[rank]) {
                break;
            }
        }
        result->placing[race] = (u8)rank;
        result->weighted_score[race] = 0;
        if (g_game_settings.race_kind != GAME_RACE_KIND_VS) {
            if (rank < GAME_RACER_NUM) {
                result->race_points[race] = s_game_race_points[rank];
            } else {
                result->race_points[race] = 0;
            }
        }
        result->points += result->race_points[race];
        factor = 4 - result->placing[race];
        if (factor < 1) {
            factor = 1;
        } else if (factor == 4) {
            factor++;
        }
        result->weighted_score[race] = (u16)(factor * (car->race_score + result->race_points[race] * 2));
        result->weighted_score_total += result->weighted_score[race];
    }
    game_calc_pilot_points(result, car);
}

/* Opens the pause menu with the items of menu (bit n: s_game_menu_texts[n]) unless it is open. kind 0 in a replay
 * (GAME_SETTINGS_FLAG_REPLAY_PLAYBACK) also shows the "Quitting Replay. OK?" widget with its pause hook
 * game_replay_pause_hook. In a cup race without spare machines (GameSettings.spare_machines) "Retry" and "Settings" are
 * left out, with GAME_SETTINGS flag 0x04000000 "Save Replay". Resets the menu's state and colours, sizes it to the
 * widest item (at least 200) and moves it up by 10 per item; returns its height (30 + 24 per item). */
/* @orig main_rel 0x0002EBB8 */
s32 game_menu_open(u32 menu, u8 kind) {
    GXColor white = {0xFF, 0xFF, 0xFF, 0x00};
    f32 max_width;
    f32 width;
    f32 height;
    s32 count;
    s32 i;

    if (s_game_menu_item != -1) {
        return 0;
    }
    /* Replay playback: show the Quitting Replay widget and install its pause hook. */
    if (kind == 0 && (g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY_PLAYBACK)) {
        game_menu_widget_init(&s_game_menu_widget);
        s_game_menu_widget.text = lang_gettext("Quitting Replay. OK?");
        s_game_menu_widget.kind = 2;
        s_game_menu_widget.cursor = 1;
        g_game_settings.pause_hook = game_replay_pause_hook;
    }
    /* Items that do not apply: "Retry" and "Settings" in a cup race without spare machines, "Replay" and "Save
     * Replay" in practice (GAME_SETTINGS_FLAG_PRACTICE). */
    if (g_game_settings.spare_machines == 0 && g_game_settings.race_kind == GAME_RACE_KIND_CUP) {
        menu &= ~((1u << GAME_MENU_ITEM_RETRY) | (1u << GAME_MENU_ITEM_SETTINGS));
    }
    if (g_game_settings.flags & GAME_SETTINGS_FLAG_PRACTICE) {
        menu &= ~((1u << GAME_MENU_ITEM_REPLAY) | (1u << GAME_MENU_ITEM_SAVE_REPLAY));
    }
    /* Reset the menu state, colours and font for the items. */
    for (i = 0; i < (s32)ARRAY_COUNT(s_game_menu_item_colors); i++) {
        s_game_menu_item_colors[i] = white;
    }
    s_game_menu_items = (u16)menu;
    s_game_menu_disabled = 0;
    s_game_menu_kind = kind;
    s_game_menu_choice = -2;
    s_game_menu_save_paused = 0;
    s_game_menu_confirm = 0;
    s_game_menu_fade = 0.0f;
    s_game_menu_confirm_fade = 0.0f;
    s_game_menu_rect[0] = 320.0f;
    s_game_menu_rect[1] = 240.0f;
    s_game_menu_rect[2] = 320.0f;
    s_game_menu_rect[3] = 280.0f;
    s_game_menu_answer_colors[1] = (GXColor){0x80, 0x80, 0x80, 0x00};
    s_game_menu_answer_colors[0] = (GXColor){0x80, 0x80, 0x80, 0x00};
    font_print_reset();
    font_print_set_shadow();
    font_print_set_align(FONT_ALIGN_CENTER);
    font_print_set_space_scale(0.4f);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_font(0x2A);
    font_print_set_scale(0.75f, 0.75f);
    /* Measure the widest item, count the shown items, then size the menu and move it up per item. */
    max_width = 0.0f;
    count = 0;
    for (i = (s32)ARRAY_COUNT(s_game_menu_texts); i > 0; i--) {
        if (menu & (1u << (i - 1))) {
            s_game_menu_item = (s8)(i - 1);
            count++;
            width = font_get_text_width(lang_gettext(s_game_menu_texts[i - 1]));
            if (!(max_width >= width)) {
                max_width = width;
            }
        }
    }
    if (max_width < 200.0f) {
        max_width = 200.0f;
    }
    s_game_replay_menu_width = 40.0f + max_width;
    height = 30.0f + (f32)(count * 24);
    s_game_replay_menu_height = height;
    s_game_menu_rect[1] = s_game_menu_rect[1] - (f32)(count * 10);
    return (s32)height;
}

/* Opens the "Is this OK?" box of the pause menu for the item under the cursor, with the question text and NO
 * selected. Inlined in game_menu_input. */
static inline void game_menu_ask(const char* text) {
    s_game_menu_confirm = 1;
    s_game_menu_answer = 1;
    s_game_menu_choice = -2;
    s_game_menu_confirm_text = text;
}

/* The input of the pause menu while it shows its items (game_menu_update): first works out the items that cannot be
 * chosen ("Save Replay" / "Save Ghost" without a memory card, or when the replay / ghost cannot be saved; "Replay"
 * when the replay cannot be shown). Up / down move the cursor to the previous / next item shown (wrapping around).
 * A on an item that can be chosen chooses it (s_game_menu_choice = 1 << item) - "Quit", "Select Course", "Reset"
 * and, before the race result, "Retry" and "Settings" open the "Is this OK?" box instead; B or START choose
 * "Continue" when the menu has it. Returns 1 when an item was chosen. */
/* @orig main_rel 0x0002EE3C */
s32 game_menu_input(void) {
    PadButtons* pad;
    const char* text;
    s32 chosen;
    s32 pos;
    s32 item;
    s32 n;
    u32 bit;

    chosen = 0;
    s_game_menu_disabled &= (u16)~((1u << GAME_MENU_ITEM_SAVE_REPLAY) | (1u << GAME_MENU_ITEM_SAVE_GHOST));
    if (s_game_menu_items & ((1u << GAME_MENU_ITEM_SAVE_REPLAY) | (1u << GAME_MENU_ITEM_SAVE_GHOST))) {
        /* Without a memory card in either slot both save items are off. */
        if (memcard_has_card(0) == 0 && memcard_has_card(1) == 0) {
            s_game_menu_disabled |= (1u << GAME_MENU_ITEM_SAVE_REPLAY) | (1u << GAME_MENU_ITEM_SAVE_GHOST);
        } else {
            /* "Save Replay" is off when the replay ran out (replay_is_not_ended() == 0) or cannot be saved. */
            if (replay_is_not_ended() == 0 || g_game_unlock_notice.replay_unsavable != 0) {
                s_game_menu_disabled |= 1u << GAME_MENU_ITEM_SAVE_REPLAY;
            }
            /* "Save Ghost" is off when the ghost recording overflowed; that also sets
             * GameUnlockNotice.ghost_unsavable. */
            if (ghost_is_rec_overflow() != 0 || g_game_unlock_notice.ghost_unsavable != 0) {
                g_game_unlock_notice.ghost_unsavable = 1;
                s_game_menu_disabled |= 1u << GAME_MENU_ITEM_SAVE_GHOST;
            }
        }
    }
    /* "Replay" is off under the same two conditions as "Save Replay". */
    if (s_game_menu_items & (1u << GAME_MENU_ITEM_REPLAY)) {
        if (replay_is_not_ended() == 0 || g_game_unlock_notice.replay_unsavable != 0) {
            s_game_menu_disabled |= 1u << GAME_MENU_ITEM_REPLAY;
        }
    }

    pad = &g_pad_buttons[s_game_pause_port];
    /* Move the cursor up to the previous shown item. */
    if ((pad->repeat & PAD_BUTTON_UP) || (pad->stick_repeat & PAD_STICK_UP)) {
        pos = s_game_menu_item + (GAME_MENU_ITEM_NUM - 1);
        for (n = GAME_MENU_ITEM_NUM - 1; n > 0; n--) {
            item = pos % GAME_MENU_ITEM_NUM;
            if (s_game_menu_items & (1 << item)) {
                s_game_menu_item = (s8)item;
                break;
            }
            pos--;
        }
        sound_se_play_unmuted(GAME_SE_MENU_MOVE);
    } else if ((pad->repeat & PAD_BUTTON_DOWN) || (pad->stick_repeat & PAD_STICK_DOWN)) {
        /* Move the cursor down to the next shown item. */
        pos = s_game_menu_item + 1;
        for (n = GAME_MENU_ITEM_NUM - 1; n > 0; n--) {
            item = pos % GAME_MENU_ITEM_NUM;
            if (s_game_menu_items & (1 << item)) {
                s_game_menu_item = (s8)item;
                break;
            }
            pos++;
        }
        sound_se_play_unmuted(GAME_SE_MENU_MOVE);
    }

    /* A chooses the item under the cursor when it is not disabled. */
    if ((g_pad_buttons[s_game_pause_port].pressed & PAD_BUTTON_A) &&
        !(s_game_menu_disabled & (1u << s_game_menu_item))) {
        bit = 1u << s_game_menu_item;
        s_game_menu_choice = (s32)bit;
        chosen = 1;
        if (bit == (1u << GAME_MENU_ITEM_CONTINUE)) {
            sound_se_play_unmuted(GAME_SE_MENU_BACK);
        } else {
            sound_se_play_unmuted(GAME_SE_MENU_OK);
        }
        /* These items open the "Is this OK?" box first: nothing is chosen yet. */
        switch (s_game_menu_choice) {
        case 1 << GAME_MENU_ITEM_QUIT:
            /* Pick the quit message for the current race kind. */
            switch (g_game_settings.race_kind) {
            case GAME_RACE_KIND_CUP:
                text = "Quitting Grand Prix.";
                break;
            case GAME_RACE_KIND_TIME_ATTACK:
                text = "Quitting Time Attack.";
                break;
            case GAME_RACE_KIND_STORY:
                text = "Quitting this scenario.";
                break;
            default:
                text = "Quitting the race.";
                break;
            }
            game_menu_ask(text);
            chosen = 0;
            break;
        case 1 << GAME_MENU_ITEM_RETRY:
            /* "Retry" and "Settings" ask only before the race result; from the result on they are chosen at once. */
            if (g_game_race_state < SMD_GAME_RACE_RESULT) {
                game_menu_ask("Starting race over.");
                chosen = 0;
            }
            break;
        case 1 << GAME_MENU_ITEM_SETTINGS:
            if (g_game_race_state < SMD_GAME_RACE_RESULT) {
                game_menu_ask("Entering Settings screen.");
                chosen = 0;
            }
            break;
        case 1 << GAME_MENU_ITEM_SELECT_COURSE:
            game_menu_ask("Entering Select Course screen.");
            chosen = 0;
            break;
        case 1 << GAME_MENU_ITEM_RESET:
            game_menu_ask("System reset");
            chosen = 0;
            break;
        }
    } else if (g_pad_buttons[s_game_pause_port].pressed & (PAD_BUTTON_B | PAD_BUTTON_START)) {
        /* B or START chooses Continue when the menu has it. */
        if (s_game_menu_items & (1u << GAME_MENU_ITEM_CONTINUE)) {
            s_game_menu_choice = 1 << GAME_MENU_ITEM_CONTINUE;
            chosen = 1;
            sound_se_play_unmuted(GAME_SE_MENU_BACK);
        }
    }
    /* The box was opened just now (game_menu_ask): both answers start grey. */
    if (s_game_menu_confirm != 0) {
        s_game_menu_answer_colors[1] = (GXColor){0x80, 0x80, 0x80, 0x00};
        s_game_menu_answer_colors[0] = (GXColor){0x80, 0x80, 0x80, 0x00};
    }
    return chosen;
}

/* "game_menu_disp" (game_setup_racers): draws the pause menu (fading in while it is open, s_game_menu_item != -1
 * and s_game_menu_updated) with its items, the "F-ZERO GX [ MENU ]" title and frame, and its "Is this OK?" box
 * with YES / NO; also the menu widget s_game_menu_widget_cur until it has faded out. */
/* @orig main_rel 0x0002F294 */
void game_event_menu_disp(void* arg) {
    const char* answers[2] = {"YES", "NO"};
    FontSprite sprite;
    GameMenuWidget* widget;
    const char* text;
    s32 shown;
    s32 i;
    s32 n;
    s32 corner_h;
    f32 fade;
    f32 alpha;
    f32 max_width;
    f32 title_h;
    f32 offset;
    f32 frame_h;
    f32 text_w;

    (void)arg;
    widget = s_game_menu_widget_cur;
    if (widget != NULL) {
        shown = widget->flags & 1;
        game_menu_widget_draw(widget);
        if (shown == 0 && s_game_menu_widget_cur->fade == 0.0f) {
            s_game_menu_widget_cur = NULL;
        }
    }
    if (s_game_menu_fade == 0.0f) {
        for (i = 0; i < (s32)ARRAY_COUNT(s_game_menu_item_colors); i++) {
            s_game_menu_item_colors[i] = (GXColor){0xFF, 0xFF, 0xFF, 0x00};
        }
        s_game_menu_answer_colors[1] = (GXColor){0x80, 0x80, 0x80, 0x00};
        s_game_menu_answer_colors[0] = (GXColor){0x80, 0x80, 0x80, 0x00};
        return;
    }
    if (s_game_menu_item == -1 || s_game_menu_updated == 0) {
        s_game_menu_fade -= 0.05f;
        if (s_game_menu_fade < 0.0f) {
            s_game_menu_fade = 0.0f;
            return;
        }
    } else {
        s_game_menu_fade += 0.15f;
        if (s_game_menu_fade > 1.0f) {
            s_game_menu_fade = 1.0f;
        }
    }
    if (s_game_menu_confirm != 0) {
        s_game_menu_confirm_fade += 0.08f;
        if (s_game_menu_confirm_fade > 1.0f) {
            s_game_menu_confirm_fade = 1.0f;
        }
    } else {
        s_game_menu_confirm_fade -= 0.08f;
        if (s_game_menu_confirm_fade < 0.0f) {
            s_game_menu_confirm_fade = 0.0f;
        }
    }

    /* the items */
    font_print_reset();
    font_print_set_shadow();
    font_print_set_z(0.0006f);
    font_print_set_align(FONT_ALIGN_CENTER);
    font_print_set_space_scale(0.4f);
    fade = 2.0f * (s_game_menu_fade - 0.5f);
    if (fade < 0.0f) {
        fade = 0.0f;
    }
    fade = fade * (1.0f - s_game_menu_confirm_fade);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_font(0x2A);
    font_print_set_scale(0.75f, 0.75f * fade);
    n = 0;
    max_width = 0.0f;
    fade = 4.0f * (fade - 0.75f);
    for (i = 0; i < (s32)ARRAY_COUNT(s_game_menu_texts); i++) {
        if (!(s_game_menu_items & (1 << i))) {
            continue;
        }
        font_print_set_color(s_game_menu_item_colors[n]);
        alpha = fade;
        if (fade < 0.0f) {
            alpha = 0.0f;
        }
        font_print_set_alpha(alpha * ((f32)s_game_menu_item_colors[n].a / 255.0f));
        font_print_set_pos(s_game_menu_rect[0], 10.0f + (s_game_menu_rect[1] + (f32)(n * 24)));
        text = lang_gettext(s_game_menu_texts[i]);
        font_print(text);
        text_w = font_get_text_width(text);
        if (max_width < text_w) {
            max_width = text_w;
        }
        n++;
    }

    /* the title */
    title_h = (f32)(n * 12 + 40);
    font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
    fade = 1.1f * (s_game_menu_fade * (1.0f - s_game_menu_confirm_fade));
    if (fade > 1.0f) {
        fade = 1.0f;
    }
    font_print_set_alpha(fade * fade);
    font_print_set_font(5);
    offset = (1.0f - fade) * title_h;
    font_print_set_pos(s_game_menu_rect[0], (s_game_menu_rect[1] - 38.0f) + offset);
    font_print_set_scale(1.0f, 1.0f);
    font_print("F-ZERO GX");
    font_print_set_pos(s_game_menu_rect[0], (s_game_menu_rect[1] - 20.0f) + offset);
    font_print("[ MENU ]");

    /* the frame */
    sprite = g_font_sprite_default;
    sprite.x = s_game_menu_rect[0];
    sprite.y = (s_game_menu_rect[1] + title_h) - 50.0f;
    sprite.z = 0.0008f;
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite.id = 2;
    sprite.alpha = s_game_menu_fade * (1.0f - s_game_menu_confirm_fade);
    if (max_width < 180.0f) {
        max_width = 180.0f;
    }
    max_width = max_width + 30.0f;
    corner_h = (s32)(3.0f * (45.0f * s_game_menu_fade));
    if (corner_h > 45) {
        corner_h = 45;
    }
    frame_h = (1.1f * s_game_menu_fade) * (1.0f - s_game_menu_confirm_fade);
    if (frame_h > 1.0f) {
        frame_h = 1.0f;
    }
    sprite_put_frame_tiled(&sprite, 18, corner_h, (s32)max_width, (s32)(frame_h * (80.0f + (f32)(n * 24))));

    /* the "Is this OK?" box */
    if (s_game_menu_confirm_fade > 0.0f) {
        font_print_set_font(0x2A);
        font_print_set_scale(0.75f, 0.75f * s_game_menu_confirm_fade);
        font_print_set_align(FONT_ALIGN_CENTER);
        alpha = 2.0f * (s_game_menu_confirm_fade * s_game_menu_fade - 0.5f);
        if (alpha < 0.0f) {
            alpha = 0.0f;
        }
        font_print_set_z(0.0002f);
        font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
        font_print_set_alpha(alpha);
        offset = 1.0f - alpha;
        font_print_set_pos(s_game_menu_rect[2], (30.0f + s_game_menu_rect[3]) + 50.0f * offset);
        font_print(lang_gettext(s_game_menu_confirm_text));
        font_print_set_pos(s_game_menu_rect[2], (60.0f + s_game_menu_rect[3]) + 20.0f * offset);
        font_print(lang_gettext("Is this OK?"));
        offset = 30.0f * alpha;
        for (i = 0; i < 2; i++) {
            f32 answer_alpha;

            font_print_set_color(s_game_menu_answer_colors[i]);
            answer_alpha = 2.0f * (alpha * ((f32)s_game_menu_answer_colors[i].a / 255.0f) - 0.5f);
            if (answer_alpha < 0.0f) {
                answer_alpha = 0.0f;
            }
            font_print_set_alpha(answer_alpha);
            font_print_set_pos((s_game_menu_rect[2] - 100.0f) + (f32)(i * 200), (70.0f + s_game_menu_rect[3]) + offset);
            font_print(lang_gettext(answers[i]));
        }
        sprite.x = s_game_menu_rect[2];
        sprite.y = 75.0f + s_game_menu_rect[3];
        sprite.z = 0.0004f;
        sprite.alpha = s_game_menu_confirm_fade * s_game_menu_fade;
        sprite_put_frame_tiled(&sprite, 18, (s32)((45.0f * s_game_menu_confirm_fade) * s_game_menu_fade), 400,
                               (s32)((150.0f * s_game_menu_confirm_fade) * s_game_menu_fade));
    }
    font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
    font_print_clear_shadow();
}

/* Updates the open pause menu (game_menu_handle, every frame): its input (the items with game_menu_input, or the "Is
 * this OK?" box: left / right choose YES / NO, A answers - YES chooses the item under the cursor -, B / START close
 * the box), then the colours of the items (the cursor yellow, the others fade to white or, when they cannot be
 * chosen, to grey) and of YES / NO. Closes the menu (s_game_menu_item = -1) when an item was chosen
 * (s_game_menu_choice). */
/* @orig main_rel 0x0002FAA0 */
void game_menu_update(void) {
    PadButtons* pad;
    GXColor* color;
    s32 chosen;
    s32 confirmed;
    s32 i;
    u32 bit;

    s_game_menu_choice = -2;
    chosen = 0;
    s_game_menu_updated = 1;
    if (s_game_menu_items == 0) {
        GAME_PANIC_AT("game.c", 2983, "GAME: menu mask is zero.\n");
    }
    /* No input once the race fades out to leave (g_game_leaving). */
    if (g_game_leaving == 0) {
        /* The "Is this OK?" box: left/right pick YES/NO, A answers, B/START closes it. */
        if (s_game_menu_confirm != 0) {
            pad = &g_pad_buttons[s_game_pause_port];
            confirmed = 0;
            if ((pad->repeat & PAD_BUTTON_LEFT) || (pad->stick_repeat & PAD_STICK_LEFT)) {
                if (s_game_menu_answer == 1) {
                    sound_se_play_unmuted(GAME_SE_MENU_MOVE);
                }
                s_game_menu_answer = 0;
            } else if ((pad->repeat & PAD_BUTTON_RIGHT) || (pad->stick_repeat & PAD_STICK_RIGHT)) {
                if (s_game_menu_answer == 0) {
                    sound_se_play_unmuted(GAME_SE_MENU_MOVE);
                }
                s_game_menu_answer = 1;
            }
            if (g_pad_buttons[s_game_pause_port].pressed & PAD_BUTTON_A) {
                if (s_game_menu_answer == 0) {
                    confirmed = 1;
                    s_game_menu_choice = 1 << s_game_menu_item;
                    sound_se_play_unmuted(GAME_SE_MENU_OK);
                } else {
                    s_game_menu_confirm = 0;
                    sound_se_play_unmuted(GAME_SE_MENU_BACK);
                }
            } else if (g_pad_buttons[s_game_pause_port].pressed & (PAD_BUTTON_B | PAD_BUTTON_START)) {
                s_game_menu_confirm = 0;
                sound_se_play_unmuted(GAME_SE_MENU_BACK);
            }
            chosen = confirmed;
        } else {
            chosen = game_menu_input();
        }
    }

    /* Fade the item colours: cursor yellow, others to white or grey. */
    color = s_game_menu_item_colors;
    for (i = 0; i < GAME_MENU_ITEM_NUM; i++) {
        bit = 1u << i;
        if (!(s_game_menu_items & bit)) {
            continue;
        }
        if (s_game_menu_item == i) {
            *color = (GXColor){0xFF, 0xF2, 0x00, 0xFF};
        } else if (color->r == 0xFF && color->g == 0xF2 && color->b == 0x00) {
            /* the item the cursor just left */
            color->b = 10;
        } else if (s_game_menu_disabled & bit) {
            game_color_step(color, &(GXColor){0x80, 0x80, 0x80, 0x80}, 20);
        } else {
            game_color_step(color, &(GXColor){0xFF, 0xFF, 0xFF, 0x96}, 20);
        }
        color++;
    }
    /* The chosen answer is yellow, the other fades to white. */
    if (s_game_menu_confirm != 0) {
        if (s_game_menu_answer != 0) {
            s_game_menu_answer_colors[1] = (GXColor){0xFF, 0xF2, 0x00, 0xFF};
            color = &s_game_menu_answer_colors[0];
        } else {
            s_game_menu_answer_colors[0] = (GXColor){0xFF, 0xF2, 0x00, 0xFF};
            color = &s_game_menu_answer_colors[1];
        }
        game_color_step(color, &(GXColor){0xFF, 0xFF, 0xFF, 0x96}, 20);
    }
    /* The menu's fade-in starts (s_game_menu_fade leaves 0). */
    if (s_game_menu_fade == 0.0f) {
        s_game_menu_fade = 0.01f;
    }
    /* Close the menu when an item was chosen. */
    if (chosen != 0) {
        s_game_menu_item = -1;
    }
}

/* "car_status_check" (race kind 2, game_create_cars; the argument is the player's machine): while the race runs
 * (not in a replay) checks that the time attack is genuine: before the goal the machine's parameters must still be
 * those of its machine with the player's balance slider (car_get_param, coli_car_param_apply_slider), at the goal its
 * race time must be at least 20 seconds and agree with the frames counted (to 20 frames). Otherwise the race no longer
 * counts as a time attack (race kind 6). */
/* @orig main_rel 0x0002FDBC */
void game_event_car_status_check(void* arg) {
    Car* car;
    CarParam param;
    GameLcWork* lc;
    s32 bad;
    s32 sum;

    car = arg;
    bad = 0;
    /* Nothing once the race is over, outside the race state, or in a replay. */
    if (game_is_race_over() != 0) {
        return;
    }
    if (g_game_race_state != SMD_GAME_RACE) {
        return;
    }
    if (g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY_PLAYBACK) {
        return;
    }
    lc = (GameLcWork*)g_lc_work;
    /* sum is 0 while no goal time has been noted. */
    sum = lc->goal_min + lc->goal_sec + lc->goal_msec;
    /* Before the goal: the six parameters must be those of the machine with the player's slider. */
    if (!(car->flags & CAR_FLAG_FINISHED)) {
        car_get_param(car->player, car->machine, &param);
        if (s_game_racer_records[0] != NULL) {
            coli_car_param_apply_slider(&param, (f32)s_game_racer_records[0]->slider * 0.01f);
        } else {
            coli_car_param_apply_slider(&param, (f32)(s16)s_game_racer_slider[0] * 0.01f);
        }
        if (param.stats[CAR_PARAM_WEIGHT] != car->mass) {
            bad = 1;
        }
        if (param.stats[CAR_PARAM_GRIP_LIMIT] != car->grip_limit) {
            bad = 1;
        }
        if (param.stats[CAR_PARAM_TURN_TORQUE] != car->turn_torque) {
            bad = 1;
        }
        if (param.stats[CAR_PARAM_DRIFT_FACTOR] != car->drift_factor) {
            bad = 1;
        }
        if (param.stats[CAR_PARAM_ACCELERATION] != car->acceleration) {
            bad = 1;
        }
        if (param.stats[CAR_PARAM_TOP_SPEED] != car->top_speed) {
            bad = 1;
        }
    } else if (sum == 0) {
        /* At the goal (once): the time is noted; it must be at least 20 seconds and within 20 frames of the frames
         * counted. */
        lc->goal_min = car->course->total_time.min;
        lc->goal_sec = car->course->total_time.sec;
        lc->goal_msec = car->course->total_time.msec;
        if (lc->goal_min == 0 && lc->goal_sec < 20) {
            bad = 1;
        }
        if (fabsf(((f32)(lc->goal_sec + lc->goal_min * 60) * 60.0f + (60.0f * (f32)lc->goal_msec) / 1000.0f) -
                  (f32)car->course->race_time.frames) > 20.0) {
            bad = 1;
        }
    }
    /* A race that fails a test is a plain race from here on (no time attack record). */
    if (bad != 0) {
        g_game_settings.race_kind = GAME_RACE_KIND_PLAIN;
    }
}

/* Sets up the course of the race (game_init): the lights, the stage and background events, the race models,
 * the time attack record of the course, the physics objects and the computer drivers, then calls the set-up
 * function of game_sub_start. */
/* @orig main_rel 0x00030054 */
void game_setup_course(void) {
    LightDesc** lights;
    s32 prev;
    s16 cup;
    s16 index;

    /* The light events: two courses use the special light list, the others the list of their venue. */
    event_set_list(s_game_event_list2);
    if (g_game_settings.course == GAME_COURSE_SPECIAL_LIGHT_A || g_game_settings.course == GAME_COURSE_SPECIAL_LIGHT_B) {
        lights = g_light_game_list_special;
    } else {
        lights = g_bg_game_light_lists[g_course_venue[g_game_settings.course]];
    }
    s_game_ev_game_light = event_add("GameCalcLight", light_event_game, lights, 5);
    if (g_game_settings.course == GAME_COURSE_SPECIAL_LIGHT_A || g_game_settings.course == GAME_COURSE_SPECIAL_LIGHT_B) {
        lights = g_light_game_list_special;
    } else {
        lights = g_bg_game_light_lists[g_course_venue[g_game_settings.course]];
    }
    s_game_ev_game_light2 = event_add("GameCalcLight", light_event_game, lights, 24);
    s_game_ev_car_light =
        event_add("CarCalcLight", light_event_car, g_bg_car_light_lists[g_course_venue[g_game_settings.course]], 16);
    /* Stage and background calc/draw events. */
    event_set_list(s_game_event_list);
    s_game_ev_stage_calc = event_add("StageCalc", game_event_stage_calc, NULL, 21);
    s_game_ev_bg_calc = event_add("BackGroundCalc", game_event_bg_update, NULL, 23);
    event_set_list(s_game_event_list2);
    s_game_ev_fog = event_add("FogMain", game_event_fog_main, NULL, 4);
    s_game_ev_stage_disp = event_add("StageDisp", game_event_stage_draw, NULL, 7);
    s_game_ev_bg_disp = event_add("BackGroundDisp", game_event_bg_draw, NULL, 10);
    if (g_game_mode != MD_TITLE && g_game_mode != MD_REPLAY) {
        load_request_aram_next(g_game_aram_marks[1]);
        g_game_aram_marks[4] = g_game_aram_marks[1];
        game_wait_loading();
        if (s_game_single_player != 0 && g_game_race_kind != GAME_RACE_KIND_TIME_ATTACK) {
            face_preload((const s8*)s_game_racer_color_bit);
        }
        load_request_call(game_load_call_mark_aram, &g_game_aram_marks[5]);
    }
    /* The extra race models, then the stage (loaded with s_game_heap2 current). */
    game_load_extra_gma(GAME_EXTRA_GMA_RACE);
    prev = heap_set_current(s_game_heap2);
    stage_load(g_game_settings.course);
    heap_set_current(prev);
    /* g_game_record: the course's record in the progress data, or a scratch record for a course in no cup. */
    sel_cup_find_course(g_game_settings.course, &cup, &index);
    if (cup != -1) {
        g_game_record = &g_game_progress.records[cup * GAME_CUP_COURSE_NUM + index];
    } else {
        g_game_record = &s_game_record_buf;
        s_game_record_buf.unk_163 = 0;
    }
    /* Arrows and physics events. */
    game_reset_arrows();
    event_set_list(s_game_event_list2);
    s_game_ev_arrow = event_add("yajirushi_disp", game_event_arrow_draw, NULL, 28);
    phys_init();
    event_set_list(s_game_event_list2);
    s_game_ev_phys_disp = event_add("PhysObjDisp", game_event_phys_draw, NULL, 9);
    s_game_ev_phys_post_disp = event_add("PhysObjPostDisp", game_event_phys_draw_post_bg, NULL, 11);
    s_game_ev_phys_shadow = event_add("PhysShadowPreRend", game_event_phys_shadow, NULL, 0);
    event_set_list(s_game_event_list);
    s_game_ev_phys_calc = event_add("PhysObjCalc", game_event_phys_update, NULL, 8);
    /* The replay memory-card events and the computer drivers' event. */
    rep_memcard_init(s_game_event_list2);
    enemy_ctrl_init(car_get(0));
    event_set_list(s_game_event_list);
    event_set_group(0x101);
    s_game_enemy_event = event_add("EnemyTotalControlMain", enemy_ctrl_update, car_get(0), 2);
    event_clear_group();
    /* The pause menu's requests are cleared, the course seed is drawn, and the set-up function of game_sub_start
     * runs. */
    s_game_go_next = 0;
    s_game_course_seed = game_rand();
    s_game_go_settings = 0;
    g_game_settings.flags &= ~GAME_SETTINGS_FLAG_RACE_RUNNING;
    if (s_game_sub_func != NULL) {
        s_game_sub_func(&g_game_settings);
    }
}

/* Ends the race unless it is ending already (g_game_leaving): fades out towards GameSettings.next_mode (a Grand
 * Prix that a player has finished goes to the winning scene; game_hook_end_race). game_event_to_gameover and the
 * pause menu call it; game_run_hook and the "*_gap" events have it inlined. */
/* @orig main_rel 0x000304A8 */
void game_end_race(void) {
    if (g_game_leaving != 0) {
        return;
    }
    game_hook_end_race();
}

/* The race state the race starts in after the course intro / the settings: "race_start" with
 * GAME_SETTINGS_FLAG_NO_COURSE_VIEW or GAME_SETTINGS_FLAG_NO_COUNTDOWN, else "course_view" (inlined in the
 * original). */
static inline s16 game_start_state(void) {
    if (g_game_settings.flags & (GAME_SETTINGS_FLAG_NO_COURSE_VIEW | GAME_SETTINGS_FLAG_NO_COUNTDOWN)) {
        return SMD_GAME_RACE_START;
    }
    return SMD_GAME_COURSE_VIEW;
}

/* Ends the pilot faces of the HUD (the "Face" and "FaceDisp" events, face_exit) when they run. Inlined in the
 * original. */
static inline void game_face_end(void) {
    if (s_game_face_active != 0) {
        event_set_list(s_game_event_list);
        if (s_game_face_event != -1) {
            event_kill(s_game_face_event);
            s_game_face_event = -1;
        }
        event_set_list(s_game_event_list2);
        if (s_game_face_disp_event != -1) {
            event_kill(s_game_face_disp_event);
            s_game_face_disp_event = -1;
        }
        face_exit();
        s_game_face_active = 0;
    }
}

/* A recorded / played race (GAME_SETTINGS_FLAG_REPLAY) stops its replay: ends the replay's per-frame event (a
 * recording marks the players finished first) and pauses the replay. Inlined in the original (the event list must
 * be the race's main list). */
static inline void game_replay_stop(void) {
    if (g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY) {
        if (g_replay_pad_work.event_id != 0) {
            if (replay_is_not_playing() != 0) {
                replay_racer_add_finish();
            }
            event_kill(g_replay_pad_work.event_id);
            g_replay_pad_work.event_id = 0;
        }
        replay_pause();
    }
}

/* What the "*_gap" events of the pause menu (game_event_setting_gap, game_event_next_stage_gap, game_event_restart_gap)
 * do once their count-down has run out, before they go to another race state (inlined in each): stops the replay's
 * per-frame event (a recording marks the players finished first), the rumble event, sets the replay mode for the next
 * race (s_game_restart_replay), resets the camera, the physics objects and the ghost, ends the pilot faces, stops the
 * race clock and runs the race hook leave_hook when it is due (s_game_leave_hook_due; it stays due while the hook
 * returns GAME_HOOK_SKIP). */
static inline void game_gap_leave_race(void) {
    EventList* list;

    list = event_get_list();
    if ((g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY) && g_replay_pad_work.event_id != 0) {
        if (replay_is_not_playing() != 0) {
            replay_racer_add_finish();
        }
        event_set_list(s_game_event_list);
        event_kill(g_replay_pad_work.event_id);
        g_replay_pad_work.event_id = 0;
    }
    if (s_game_rumble_event != 0) {
        event_set_list(s_game_event_list);
        event_kill(s_game_rumble_event);
        rumble_disable();
        s_game_rumble_event = 0;
    }
    if (g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY) {
        if (s_game_restart_replay != 0) {
            replay_set_mode(1);
        } else {
            replay_set_mode(0);
        }
    }
    event_set_list(list);
    camera_set_type(CAMERA_TYPE_PLAYER, 0);
    phys_reset();
    ghost_race_finish(0);
    game_face_end();
    g_game_settings.race_clock = 0;
    if (s_game_leave_hook_due != 0) {
        if (!(game_run_hook(g_game_settings.leave_hook) & GAME_HOOK_SKIP)) {
            s_game_leave_hook_due = 0;
        }
    }
}

/* "setting_gap" ("Settings" of the pause menu, game_menu_handle): counts s_game_gap_timer down (s_game_gap_wait while
 * it runs), then goes to the race state "customize" (the machine settings) with the race left (game_gap_leave_race);
 * in a Grand Prix that costs a spare machine. Plays the music 0x2D and ends itself. */
/* @orig main_rel 0x00030824 */
void game_event_setting_gap(void* arg) {
    (void)arg;
    if (--s_game_gap_timer != 0) {
        s_game_gap_wait = 1;
        return;
    }
    s_game_state = SMD_GAME_CUSTOMIZE;
    game_gap_leave_race();
    if (g_game_settings.race_kind == GAME_RACE_KIND_CUP) {
        g_game_settings.spare_machines--;
    }
    event_end_self();
    sound_bgm_play(g_sound_streams->adxt[0], 0x2D);
    s_game_gap_wait = 0;
}

/* "next_stage_gap" (the second "Proceed to Next" of the pause menu, game_menu_handle): counts s_game_gap_timer down,
 * then goes to the race state "course_intro" (the next race of the cup) with the race left (game_gap_leave_race)
 * and ends itself. */
/* @orig main_rel 0x00030D84 */
void game_event_next_stage_gap(void* arg) {
    (void)arg;
    if (--s_game_gap_timer != 0) {
        return;
    }
    s_game_state = SMD_GAME_COURSE_INTRO;
    game_gap_leave_race();
    event_end_self();
}

/* "GameRestart_gap" ("Retry" and "Replay" of the pause menu, game_menu_handle; the argument is non-zero for "Replay"):
 * counts s_game_gap_timer down (s_game_gap_wait while it runs), then starts the race again from "race_start" with
 * the race left (game_gap_leave_race); a retry of a Grand Prix race costs a spare machine. Ends itself. */
/* @orig main_rel 0x0003129C */
void game_event_restart_gap(void* arg) {
    u32 no_course_view;

    if (--s_game_gap_timer != 0) {
        s_game_gap_wait = 1;
        return;
    }
    /* the race state that follows the race's top state (game_update) with GAME_SETTINGS_FLAG_NO_COURSE_VIEW set for the
     * test: always "race_start" */
    no_course_view = g_game_settings.flags & GAME_SETTINGS_FLAG_NO_COURSE_VIEW;
    g_game_settings.flags |= GAME_SETTINGS_FLAG_NO_COURSE_VIEW;
    s_game_state = game_start_state();
    g_game_settings.flags &= ~GAME_SETTINGS_FLAG_NO_COURSE_VIEW;
    g_game_settings.flags |= no_course_view;
    game_gap_leave_race();
    if (arg == NULL && g_game_settings.race_kind == GAME_RACE_KIND_CUP) {
        g_game_settings.spare_machines--;
    }
    event_end_self();
    s_game_gap_wait = 0;
}

/* Creates the machines of the racers: their model parameters (the players' machines with their custom
 * machines and colours), the machines themselves, and their entries in the cup results. */
/* @orig main_rel 0x0003181C */
void game_create_cars(void) {
    u32 player_flags[PAD_MAX_CONTROLLERS] = {0x80000000u, 0x40000000u, 0x20000000u, 0x10000000u};
    s8 port_players[PAD_MAX_CONTROLLERS];
    CarModelParams* params;
    GameRacerResult* result;
    GameRacerMachine* record;
    CustomMachine* custom;
    Car* cars;
    Car* car;
    s32 prev;
    s32 i;
    s16 slot;

    /* The player of each controller port (-1: none). */
    car_get_port_players(port_players);
    /* Build the model parameters for each racer. */
    for (i = 0; i < g_game_settings.racers; i++) {
        /* Start from the racer's machine defaults. */
        params = &s_game_car_params[i];
        car_model_params_init((s8)s_game_racer_machine[i], params);
        params->player = (s16)i;
        params->color_mask = s_game_racer_color_bit[i];
        params->flags = s_game_racer_model_flags[i];
        params->gma_mask = car_get_gma_mask(1);
        slot = -1;
        /* slot: the controller port of this racer, -1 for a racer without one. */
        if (port_players[0] == i) {
            port_players[0] = -1;
            slot = 0;
        }
        if (port_players[1] == i) {
            port_players[1] = -1;
            slot = 1;
        }
        if (port_players[2] == i) {
            port_players[2] = -1;
            slot = 2;
        }
        if (port_players[3] == i) {
            port_players[3] = -1;
            slot = 3;
        }
        /* The players: in split screen the other colour sets, alone the player's flag; a player with a port gets
         * the parts of that port's custom machine. */
        if (i < g_game_settings.players) {
            if (g_game_settings.players > 1) {
                /* split screen: the players' machines use the other colour sets */
                params->gma_mask = car_get_gma_mask(2);
                switch (params->color_mask) {
                case 1:
                    params->color_mask = 0x10;
                    break;
                case 2:
                    params->color_mask = 0x20;
                    break;
                case 4:
                    params->color_mask = 0x40;
                    break;
                case 8:
                    params->color_mask = 0x80;
                    break;
                }
            } else {
                params->gma_mask = car_get_gma_mask(0);
                params->flags |= player_flags[i];
            }
            if (slot != -1) {
                sel_model_params_set_parts(params, game_get_custom_machines() + slot);
            }
        }
        /* A race without players: the first racers (s_game_demo_player_models, at least racer 0) load a player's model
         * slots. */
        if (g_game_settings.players == 0 && (i < s_game_demo_player_models || i == 0)) {
            params->gma_mask = car_get_gma_mask(0);
            params->flags |= 0x80000000u;
            params->color_mask = 1;
        }
    }

    /* The machines are created with s_game_heap3 current. */
    prev = heap_set_current(s_game_heap3);
    cars = cars_create(s_game_event_list, s_game_event_list2, s_game_car_params, g_game_settings.racers);
    heap_set_current(prev);

    /* Fill the result record for each racer. */
    for (i = 0; i < g_game_settings.racers; i++) {
        car = &cars[i];
        result = &g_game_settings.results[i];
        result->name = car->name;
        /* The screen whose camera follows this machine shows this player. */
        if (car->camera_index != -1) {
            s_game_screen_player[car->camera_index] = (u8)car->player;
        }
        g_game_settings.total_order[i] = (u8)i;
        g_game_settings.rank_course[i] = car->course;
        /* The result starts with the machine, no custom parts and no points. */
        result->parts[0] = 0xFF;
        result->parts[1] = 0xFF;
        result->parts[2] = 0xFF;
        result->face = (u8)car->machine;
        result->machine = (u8)car->machine;
        result->slider = (u8)s_game_racer_slider[i];
        result->unk_22 = 0;
        result->pilot_points[0] = 0;
        result->pilot_points[3] = 0;
        result->pilot_points[1] = 0;
        result->pilot_points[2] = 0;
        result->pilot_points[4] = 0;
        result->pilot_points[5] = 0;
        result->speed_points = 0;
        result->win_points = 0;
        result->target_points = 0;
        result->unk_9A = 0;
        result->special_points = 0;
        /* A time attack: the "car_status_check" event watches machine 0. */
        if (g_game_settings.race_kind == GAME_RACE_KIND_TIME_ATTACK && i == 0) {
            event_set_list(s_game_event_list);
            s_game_status_check_event = (s16)event_add("car_status_check", game_event_car_status_check, cars, 30);
        }
        /* A racer with a recorded machine (s_game_racer_records) takes the slider and the machine from it. */
        record = s_game_racer_records[i];
        if (record != NULL) {
            result->slider = record->slider;
            /* A custom machine: the base machine, the id and the parts of the player's custom machine. */
            if (record->machine >= SEL_MACHINE_NUM) {
                if (car->player != -1) {
                    custom = &g_game_custom_machines[car->player];
                    result->face = custom->base_machine;
                    result->machine = custom->id;
                    result->parts[0] = custom->parts[0].part_id;
                    result->parts[1] = custom->parts[1].part_id;
                    result->parts[2] = custom->parts[2].part_id;
                }
            } else {
                result->machine = record->machine;
                result->face = record->machine;
            }
        }
    }
}

/* Copies player 1's machine, pilot, slider and custom parts of the race into a time attack record entry. */
#define GAME_RECORD_SET_MACHINE(entry, result)                                                                         \
    do {                                                                                                               \
        (entry)->machine = (result)->machine;                                                                          \
        (entry)->face = (result)->face;                                                                              \
        (entry)->slider = (result)->slider;                                                                            \
        (entry)->parts[0] = (result)->parts[0];                                                                       \
        (entry)->parts[1] = (result)->parts[1];                                                                       \
        (entry)->parts[2] = (result)->parts[2];                                                                       \
    } while (0)

/* Enters player 1's time attack race (race `race` of his GameRacerResult) into the record of the course
 * (g_game_record): its place among the 10 fastest times (s_game_record_rank, 10: none; the slower entries move
 * down), the best lap (s_game_record_best_lap) and the top speed (s_game_record_max_speed) when they are new
 * records; GameSettings.record gets the entry of the race (its time from the goal time of "car_status_check"). Then
 * the course ranking is reloaded with the new place, and the staff ghost notices: 25 tickets the first time the
 * ghost's time is beaten (ghost_get_staff_result / ghost_staff_is_beaten / ghost_staff_set_beaten), 10 tickets and the
 * staff ghost of the course (GAME_NOTICE_STAFF_GHOST) when ghost_is_near_staff_time accepts the time and the ghost has
 * not been unlocked. */
/* @orig main_rel 0x00031C3C */
void game_record_time_attack(s32 race) {
    GameRacerResult* result;
    ProgressRecord* record;
    GameLcWork* lc;
    u32 time;
    u32 best_lap;
    u32 i;

    result = &g_game_settings.results[0];
    time = result->time[race];
    best_lap = result->best_lap[race];
    record = g_game_record;
    /* Find the first ranking slot slower than this time. */
    for (i = 0; i < PROGRESS_RECORD_RANK_NUM; i++) {
        if (time < record->ranking[i].time) {
            break;
        }
    }
    s_game_record_rank = i;
    /* Move the slower entries down to make room. */
    for (i = PROGRESS_RECORD_RANK_NUM - 1; i > s_game_record_rank; i--) {
        g_game_record->ranking[i] = g_game_record->ranking[i - 1];
    }
    /* Insert the new entry if it makes the top 10. */
    if (s_game_record_rank < PROGRESS_RECORD_RANK_NUM) {
        g_game_record->ranking[s_game_record_rank].time = time;
        g_game_record->ranking[s_game_record_rank].best_lap = best_lap;
        g_game_record->ranking[s_game_record_rank].max_speed = result->max_speed[race];
        GAME_RECORD_SET_MACHINE(&g_game_record->ranking[s_game_record_rank], result);
    }
    /* Record a new best lap. */
    if (best_lap < g_game_record->lap_record.time) {
        s_game_record_best_lap = 1;
        g_game_record->lap_record.time = best_lap;
        g_game_record->lap_record.best_lap = best_lap;
        g_game_record->lap_record.max_speed = result->max_speed[race];
        GAME_RECORD_SET_MACHINE(&g_game_record->lap_record, result);
    } else {
        s_game_record_best_lap = 0;
    }
    /* Record a new top speed. */
    if (g_game_record->max_speed < result->max_speed[race]) {
        s_game_record_max_speed = 1;
        g_game_record->max_speed = result->max_speed[race];
        g_game_record->max_speed_machine = result->machine;
        g_game_record->max_speed_face = result->face;
        g_game_record->max_speed_slider = result->slider;
        g_game_record->max_speed_parts[0] = result->parts[0];
        g_game_record->max_speed_parts[1] = result->parts[1];
        g_game_record->max_speed_parts[2] = result->parts[2];
    } else {
        s_game_record_max_speed = 0;
    }
    /* GameSettings.record: the entry of this race. */
    g_game_settings.record.best_lap = best_lap;
    g_game_settings.record.max_speed = result->max_speed[race];
    GAME_RECORD_SET_MACHINE(&g_game_settings.record, result);
    /* Its time is the goal time "car_status_check" noted. */
    lc = (GameLcWork*)g_lc_work;
    g_game_settings.record.time = PROGRESS_TIME(lc->goal_min, lc->goal_sec, lc->goal_msec);
    /* Reload the course ranking and mark the new record. */
    ranking_init();
    ranking_load(g_race_setup.course);
    if (s_game_record_rank < PROGRESS_RECORD_RANK_NUM) {
        ranking_set_new_record(1);
        ranking_set_new_record_rank((s32)s_game_record_rank);
    } else {
        ranking_set_new_record(0);
        ranking_set_new_record_rank(-1);
    }
    /* Award tickets for beating the staff ghost for the first time. */
    if (ghost_get_staff_result() == 1) {
        if (ghost_staff_is_beaten(g_game_settings.course) == 0) {
            g_game_unlock_notice.tickets = 25;
            ghost_staff_set_beaten(g_game_settings.course);
        }
    }
    /* A time ghost_is_near_staff_time accepts: 10 tickets and the staff ghost notice, unless the ghost is
     * available already. */
    if ((u8)ghost_is_near_staff_time(g_game_settings.course, time) != 0) {
        if (ghost_staff_is_available(g_game_settings.course) == 0) {
            g_game_unlock_notice.course = g_game_settings.course;
            g_game_unlock_notice.tickets = 10;
        }
    }
}

/* Whether the race is the last race of a Grand Prix (inlined in the original). */
static inline s32 game_is_cup_last_race(void) {
    if (g_game_settings.race_kind != GAME_RACE_KIND_CUP) {
        return 0;
    }
    if (g_game_settings.cup_race < 4) {
        return 0;
    }
    return 1;
}

/* Opens the menu of the race result (sel_static_disp.c's result screens, kind 2 of game_menu_open) on the right of
 * the screen for the first player's controller: "Retry", "Settings" and "Quit", "Replay" / "Save Replay" when the
 * race was recorded (not in the story mode); a Grand Prix race "Proceed to Next" instead (the first one - to the
 * winning scene, without "Quit" - after the last race of the cup, else the second one); other races "Select
 * Course", a time attack "Save Ghost" too. */
/* @orig main_rel 0x000320A4 */
void game_result_menu_open(void) {
    u32 menu;
    s32 height;

    menu = (1u << GAME_MENU_ITEM_RETRY) | (1u << GAME_MENU_ITEM_SETTINGS) | (1u << GAME_MENU_ITEM_QUIT);
    if (g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY) {
        menu |= (1u << GAME_MENU_ITEM_REPLAY) | (1u << GAME_MENU_ITEM_SAVE_REPLAY);
    }
    if (g_game_settings.race_kind == GAME_RACE_KIND_CUP) {
        if (game_is_cup_last_race()) {
            menu |= 1u << GAME_MENU_ITEM_NEXT;
            menu &= ~(1u << GAME_MENU_ITEM_QUIT);
        } else {
            menu |= 1u << GAME_MENU_ITEM_NEXT2;
        }
        menu &= ~((1u << GAME_MENU_ITEM_RETRY) | (1u << GAME_MENU_ITEM_SETTINGS));
    } else {
        menu |= 1u << GAME_MENU_ITEM_SELECT_COURSE;
        if (g_game_settings.race_kind == GAME_RACE_KIND_TIME_ATTACK) {
            menu |= 1u << GAME_MENU_ITEM_SAVE_GHOST;
        }
    }
    if (g_game_settings.race_kind == GAME_RACE_KIND_STORY) {
        menu &= ~((1u << GAME_MENU_ITEM_REPLAY) | (1u << GAME_MENU_ITEM_SAVE_REPLAY));
    }
    s_game_menu_item = -1;
    height = game_menu_open(menu, 2);
    s_game_menu_rect[0] = 620.0f - s_game_replay_menu_width * 0.5f;
    s_game_menu_rect[1] = (f32)(450 - height);
    s_game_menu_rect[3] = 140.0f;
    if (g_game_settings.players != 0) {
        s_game_pause_port = g_game_player_pads[0];
    } else {
        s_game_pause_port = 0;
    }
    s_game_result_menu = 1;
}

/* One step of a player's goal timer g_game_goal_timers (game_car_stopped, inlined): counts it down to 0; above limit it
 * is set to `over`, the player counts as out of the race (s_game_players_handed) and, unless one player is left racing
 * (s_game_one_left_frames), becomes the timer s_game_followed_goal_timer watches when that one has run out or was not
 * watched. */
static inline void game_goal_timer_step(const Car* car, u16 limit, u16 over) {
    u16* timer;

    timer = &g_game_goal_timers[car->camera_index];
    if (*timer > limit) {
        *timer = over;
        s_game_players_handed++;
        if (s_game_one_left_frames == 0) {
            if (s_game_followed_goal_timer == NULL || *s_game_followed_goal_timer == 0 ||
                s_game_followed_at_goal == 0) {
                s_game_followed_goal_timer = &g_game_goal_timers[car->camera_index];
                s_game_followed_at_goal = 0;
            }
        }
    } else {
        *timer = (u16)(*timer - (*timer != 0));
    }
}

/* A machine that stopped racing (game_car_update; player: the screen that follows it, -1: none): for a machine a
 * screen follows, how its race ended for the result display (g_game_screens_out_race_over: CAR_FLAG_RACE_OVER
 * (game_car_is_out), g_game_screens_out_no_input: CAR_FLAG_NO_INPUT, g_game_screens_out_off_course:
 * CAR_FLAG_OFF_COURSE), its goal timer (300 frames after one of those, else 60) and its race HUD (cleared outside the
 * story mode); the screen's bit in s_game_screens_stopped, and in s_game_players_fallen after 60 frames with
 * CAR_FLAG2_FALLEN.
 * A player's machine gets CAR_FLAG_OUT_OF_RACE. Then its result (game_store_racer_result). */
/* @orig main_rel 0x00032200 */
void game_car_stopped(struct Car* car, s8 player) {
    u8 bit;
    u8 kind;

    if (car->camera_index != -1) {
        bit = (u8)(1 << car->camera_index);
        kind = 0xFF;
        if (car->flags & CAR_FLAG_RACE_OVER) {
            g_game_screens_out_race_over |= bit;
            kind = 2;
        } else if (car->flags & CAR_FLAG_NO_INPUT) {
            g_game_screens_out_no_input |= bit;
            kind = 0;
        } else if (car->flags & CAR_FLAG_OFF_COURSE) {
            g_game_screens_out_off_course |= bit;
            kind = 1;
        }
        switch (kind) {
        case 0:
        case 1:
        case 2:
            game_goal_timer_step(car, 300, 300);
            break;
        default:
            game_goal_timer_step(car, 60, 0);
            break;
        }
        if (g_game_race_kind != GAME_RACE_KIND_STORY) {
            g_enemy_ctrl_work.screen_flags[car->camera_index] = 0;
        }
    }
    if (player != -1) {
        bit = (u8)(1 << player);
        s_game_screens_stopped |= bit;
        if (car->flags2 & CAR_FLAG2_FALLEN) {
            car->fallen_frames++;
            if (car->fallen_frames > 60) {
                car->fallen_frames = 60;
                s_game_players_fallen |= bit;
            }
        }
    }
    if (car->index < g_game_settings.players) {
        car->flags |= CAR_FLAG_OUT_OF_RACE;
    }
    game_store_racer_result(car);
}

/* Whether a machine is out of the race (game_car_update hands it to game_car_stopped then): unless
 * GAME_SETTINGS_FLAG_RESTORE, a machine with CAR_FLAG_OUT_OF_RACE or CAR_FLAG2_FALLEN, one off the course, or one
 * without controls (in race kind 5, or when it is not a player's machine or slower than 1 km/h) - those two also
 * hide the race messages of their player. With GAME_SETTINGS_FLAG_TIME_LIMIT once the race clock has run out: a
 * machine that has stopped (below 1 km/h, after 300 frames 10 km/h, after 600 frames every machine), is on
 * CarCourse.safe_node (Car.respawn_timer) or off the course, once more than 30 of these tests have run
 * (s_game_time_out_checks; CAR_FLAG_RACE_OVER). With
 * GAME_SETTINGS_FLAG_ALL_OUT every machine (CAR_FLAG_RACE_OVER). Else a player's machine without CAR_FLAG_FINISHED
 * once the last player has raced alone for 420 frames (s_game_one_left_frames). */
/* @orig main_rel 0x00032600 */
s32 game_car_is_out(struct Car* car) {
    u32 flags;
    u32 stopped;
    f32 speed;
    f32 limit;

    /* Without GAME_SETTINGS_FLAG_RESTORE: machines out of the race, fallen, off the course or without controls. */
    if (!(g_game_settings.flags & GAME_SETTINGS_FLAG_RESTORE)) {
        if (car->flags & CAR_FLAG_OUT_OF_RACE) {
            return 1;
        }
        if (car->flags2 & CAR_FLAG2_FALLEN) {
            return 1;
        }
        if (car->flags & CAR_FLAG_OFF_COURSE) {
            if (car->camera_index != -1) {
                race_msg_hide(car->camera_index);
            }
            return 1;
        }
        if (car->flags & CAR_FLAG_NO_INPUT) {
            if (car->camera_index != -1) {
                race_msg_hide(car->camera_index);
            }
            if (g_game_settings.race_kind == GAME_RACE_KIND_STORY) {
                return 1;
            }
            if ((car->flags & CAR_FLAG_NOT_PLAYER) || car->speed < 1.0f) {
                return 1;
            }
        }
    }
    flags = g_game_settings.flags;
    /* The race clock has run out: a stopped machine gets CAR_FLAG_RACE_OVER once this test has run more than 30
     * times (s_game_time_out_checks). */
    if ((flags & GAME_SETTINGS_FLAG_TIME_LIMIT) && g_game_settings.time_left == 0) {
        speed = car->speed;
        if (s_game_time_out_frames < 300) {
            limit = 1.0f;
        } else if (s_game_time_out_frames < 600) {
            limit = 10.0f;
        } else {
            limit = 100.0f;
            speed = 0.0f;
        }
        stopped = (u32)(speed < limit) | (u32)(car->respawn_timer != 0);
        if (car->flags & CAR_FLAG_OFF_COURSE) {
            stopped = 1;
        }
        s_game_time_out_checks++;
        if (stopped != 0 && s_game_time_out_checks > 30) {
            car->flags |= CAR_FLAG_RACE_OVER;
            return 1;
        }
    }
    /* GAME_SETTINGS_FLAG_ALL_OUT: every machine is out. */
    if (flags & GAME_SETTINGS_FLAG_ALL_OUT) {
        car->flags |= CAR_FLAG_RACE_OVER;
        return 1;
    }
    /* A player's machine that has not finished: out once the last player has raced alone for 420 frames. */
    if (!(car->flags & (CAR_FLAG_FINISHED | CAR_FLAG_NOT_PLAYER)) && s_game_one_left_frames > 420) {
        return 1;
    }
    return 0;
}

/* A machine started a new lap (game_car_update; player: the screen that follows it, -1: none). For a machine a
 * screen follows the HUD messages: the extra time after the first lap (unless GAME_SETTINGS_FLAG_BOOST_FROM_START), the
 * final lap (not in race kind 3), the best lap time (hud_set_best_lap_time) and hud_start_lap_scroll, then the lap
 * time. Stores the lap per screen (GameSettings.screen_lap) and the lap time in the racer's result. While the race
 * clock is below 0x56FF4 frames the leader's and the second's times of the completed laps
 * (GameSettings.leader_lap_totals, second_lap_totals; 0 for a machine with CAR_FLAG_OUT_OF_RACE) and the gap messages
 * of bg_win.c. */
/* @orig main_rel 0x000327F8 */
void game_car_new_lap(struct Car* car, s8 player) {
    CarCourse* course;
    u32 lap_time;
    u32 total;
    u32 lap;

    course = car->course;
    lap_time = PROGRESS_TIME(course->lap_times[1].min, course->lap_times[1].sec, course->lap_times[1].msec);
    total = PROGRESS_TIME(course->total_time.min, course->total_time.sec, course->total_time.msec);
    lap = (u32)course->laps_done;
    if (car->camera_index != -1) {
        if (lap == 1 && !(g_game_settings.flags & GAME_SETTINGS_FLAG_BOOST_FROM_START)) {
            race_msg_start_ex_time_a(car->camera_index, s_game_event_list);
        }
        if (lap == (u32)(g_game_settings.laps - 1) && g_game_settings.race_kind != GAME_RACE_KIND_FREE_RUN) {
            race_msg_start_ex_time_b(car->camera_index, s_game_event_list);
        }
        hud_set_best_lap_time((u8)car->camera_index, (s32)PROGRESS_TIME(course->best_lap_time.min,
                                                                         course->best_lap_time.sec,
                                                                         course->best_lap_time.msec));
        hud_start_lap_scroll((u8)car->camera_index);
    }
    if (player != -1) {
        g_game_settings.screen_lap[player] = (u8)lap;
    }
    if (lap < GAME_RACER_LAP_NUM) {
        g_game_settings.results[car->index].lap_times[lap] = lap_time;
    }
    if (car->camera_index != -1) {
        race_msg_set_lap_time(car->camera_index, lap_time, (u8)lap, s_game_event_list);
    }
    if (g_game_settings.race_clock > 0x56FF4u) {
        return;
    }
    if (car->flags & CAR_FLAG_OUT_OF_RACE) {
        total = 0;
    }
    if (course->rank == 0) {
        if (lap > g_game_settings.leader_laps) {
            g_game_settings.leader_lap_totals[(lap - 1) & 3] = total;
            g_game_settings.leader_laps = (u8)lap;
            race_msg_set_lap_leader(car->camera_index, total);
        }
    } else {
        if (course->rank == 1 && lap > g_game_settings.second_laps) {
            g_game_settings.second_lap_totals[(lap - 1) & 3] = total;
            g_game_settings.second_laps = (u8)lap;
            race_msg_set_lead_gap_list(s_game_event_list);
        }
        if (car->camera_index != -1) {
            race_msg_start_lap_gap(car->camera_index, total, s_game_event_list);
        }
    }
}

/* port: copies a race time of car.c (CarTime) into a GameLapTime (the same layout). */
static inline void game_copy_lap_time(GameLapTime* dst, const CarTime* src) {
    dst->frames = src->frames;
    dst->frac = src->frac;
    dst->min = src->min;
    dst->sec = src->sec;
    dst->msec = src->msec;
}

/* port: the console copies the whole CarCourse of the machine (0x1FC bytes) into the player's GamePlayerTimes; the
 * native CarCourse holds pointers, so the part from the rank on is copied field by field (game_c.h). */
static void game_copy_player_times(GamePlayerTimes* times, const CarCourse* course) {
    s32 i;

    times->rank = course->rank;
    times->unk_116 = course->unk_116;
    times->best_lap_index = course->best_lap;
    times->laps_done = course->laps_done;
    times->line_crossings = course->line_crossings;
    game_copy_lap_time(&times->lap, &course->lap_times[0]);
    for (i = 0; i < GAME_PLAYER_LAP_NUM; i++) {
        game_copy_lap_time(&times->laps[i], &course->lap_times[i + 1]);
    }
    game_copy_lap_time(&times->best_lap, &course->best_lap_time);
    game_copy_lap_time(&times->total, &course->total_time);
    game_copy_lap_time(&times->race_time, &course->race_time);
    times->prev_pos = course->prev_pos;
}

/* Stores the times, speed and count (Car.ko_count, at most 30) of the machine of a screen's player for the result
 * display, unless they are stored already (speed below 1). Inlined in the original. */
static inline void game_store_player_result(Car* car) {
    if (car->camera_index != -1 && g_game_player_speed[car->camera_index] < 1.0f) {
        game_copy_player_times(&g_game_player_times[car->camera_index], car->course);
        g_game_player_speed[car->camera_index] = car->max_speed;
        if (car->ko_count > 30) {
            g_game_screen_destroyed[car->camera_index] = 30;
        } else {
            g_game_screen_destroyed[car->camera_index] = car->ko_count;
        }
    }
}

/* The per-machine race function of game.c (car_events_init): the force feedback of a player's wheel; when a player's
 * machine reaches the goal its times and speed for the result display, the hand-over to the computer and the goal
 * rumble; otherwise the time bonus of the checkpoints (GAME_SETTINGS_FLAG_TIME_LIMIT), the new lap and the lap time of
 * the HUD; the cup's bonus count (race kind GAME_RACE_KIND_CUP) and the count of the players racing. */
/* @orig main_rel 0x00032A40 */
void game_car_update(struct Car* car) {
    WheelFfbInput input;
    CarCourse* course;
    s32 player;
    s32 enable;
    s32 rumble;
    s32 active;
    s32 screen;
    s32 bonus;
    s32 i;
    u32 progress;
    u32 lap;
    u8 bit;
    u8 count;
    u8 diff;

    player = car->player;
    if (player != -1 && !(g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY_PLAYBACK)) {
        /* the force feedback of the player's wheel */
        enable = 0;
        input.flags = 0;
        input.local_momentum_y = 0.0f;
        input.road_wave = (u8)(car->machine % 5);
        if ((car->flags & CAR_FLAG_STARTED) && !(s_game_players_fallen & (1 << player))) {
            enable = 1;
        }
        rumble = 0;
        if (enable && ((g_save_data.rumble_mask >> car->player) & 1)) {
            rumble = 1;
        }
        active = 0;
        if (rumble && g_game_race_state != SMD_GAME_RACE_RESULT) {
            active = 1;
        }
        if (active) {
            if (car->flags & CAR_FLAG_HELD) {
                input.flags |= WHEEL_FFB_INPUT_ROAD_ALT;
            } else {
                input.flags &= ~WHEEL_FFB_INPUT_ROAD_ALT;
            }
            input.mass = car->mass;
            input.speed = car->speed;
            input.side_grip_force = car->side_grip_force;
            input.angular_momentum_y = car->angular_momentum_y;
            input.throttle_level = car->throttle_level;
            if (car->flags & (CAR_FLAG_DASH_START | CAR_FLAG_ACTION_Y)) {
                input.flags |= WHEEL_FFB_INPUT_BUMP;
            }
            if (car->flags & CAR_FLAG_LANDED) {
                input.flags |= WHEEL_FFB_INPUT_LANDING;
                input.local_momentum_y = car->local_momentum_y;
            }
            if (car->flags & (CAR_FLAG_CAR_HIT | CAR_FLAG_WALL_HIT)) {
                input.flags |= WHEEL_FFB_INPUT_SIDE_HIT;
            }
            if (car->flags3 & CAR_FLAG3_DIRT) {
                input.flags |= WHEEL_FFB_INPUT_RUMBLE;
            }
            if (car->flags & CAR_FLAG_NO_INPUT) {
                if (car->flags & CAR_FLAG_JUST_FELL) {
                    input.flags |= WHEEL_FFB_INPUT_JOLT_A;
                }
                if (!(car->flags2 & CAR_FLAG2_FALLEN) && car->wreck_frames == 0xEF) {
                    input.flags |= WHEEL_FFB_INPUT_JOLT_B;
                }
                input.flags |= WHEEL_FFB_INPUT_NO_INPUT;
            }
        } else {
            input.mass = 0.0f;
        }
        wheel_ffb_set_input(car->player, &input);
        wheel_ffb_update(car->player);
        if (g_game_settings.race_kind == GAME_RACE_KIND_TIME_ATTACK && !(car->flags & CAR_FLAG_FINISHED) &&
            !(s_game_energy_at_hook < car->energy) && car->energy == 100.0f && car->boost_burn_timer[0] != 0 &&
            !(car->flags3 & CAR_FLAG3_PIT)) {
            car->flags2 |= CAR_FLAG2_TIME_ATTACK_VOID;
        }
    }

    if (g_game_settings.flags & GAME_SETTINGS_FLAG_CAR_UPDATE) {
        return;
    }
    player = car->player;
    if (car->flags & CAR_FLAG_FINISHED) {
        /* at the goal */
        screen = car->camera_index;
        if (screen != -1) {
            bit = (u8)(1 << screen);
            if (!(g_game_screens_at_goal & bit)) {
                g_game_screens_at_goal |= bit;
                game_store_player_result(car);
                if (g_game_settings.race_kind == GAME_RACE_KIND_STORY) {
                    g_game_goal_timers[car->camera_index] = 180;
                } else {
                    g_game_goal_timers[car->camera_index] = 480;
                }
                if (!(car->flags & CAR_FLAG_CPU)) {
                    car_hand_to_cpu(car);
                }
                s_game_players_handed++;
                if (s_game_one_left_frames == 0) {
                    s_game_followed_goal_timer = &g_game_goal_timers[car->camera_index];
                    s_game_followed_at_goal = 1;
                }
                if (s_game_live_target == -1) {
                    s_game_live_target = car->camera_index;
                }
                g_enemy_ctrl_work.screen_flags[car->camera_index] = 0;
            } else if (g_game_goal_timers[screen] != 0) {
                g_game_goal_timers[screen]--;
            }
        }
        if (player != -1) {
            bit = (u8)(1 << player);
            if (!(s_game_screens_finished & bit)) {
                rumble_request_car(player, 5, 0);
            }
            s_game_screens_finished |= bit;
            g_game_settings.screen_lap[player] = g_game_settings.laps;
            wheel_ffb_reset(player);
        }
        if (!(g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY_PLAYBACK)) {
            s_game_racer_at_goal[car->index] = 1;
        }
        car->flags |= CAR_FLAG_RESTORE;
        game_store_racer_result(car);
    } else if (game_car_is_out(car) != 0) {
        game_car_stopped(car, (s8)player);
    } else {
        course = car->course;
        if (!(car->flags & (CAR_FLAG_OUT_OF_RACE | CAR_FLAG_NOT_PLAYER)) &&
            (g_game_settings.flags & GAME_SETTINGS_FLAG_TIME_LIMIT)) {
            /* a checkpoint passed for the first time: bonus time */
            progress = (u32)car_get_lap_progress(car->index);
            if (g_game_settings.bonus_progress < progress) {
                lap = progress >> 2;
                if (lap >= g_game_settings.bonus_laps) {
                    lap = g_game_settings.bonus_laps - 1;
                }
                bonus = (s32)(g_game_settings.checkpoint_bonus[progress & 3] -
                              g_game_settings.bonus_lap_decrease * lap * 60);
                if (bonus < 0) {
                    bonus = 0;
                }
                if (bonus != 0) {
                    g_game_settings.bonus_progress = (u8)progress;
                    g_game_settings.time_left += bonus;
                    if (car->camera_index != -1) {
                        race_msg_start_notice(car->camera_index, s_game_event_list);
                    }
                }
            }
        }
        if (car->flags & CAR_FLAG_NEW_LAP) {
            game_car_new_lap(car, (s8)player);
        }
        if (car->camera_index != -1) {
            hud_set_lap_time(car->camera_index, ((u32)course->lap_times[0].min << 20) |
                                               ((u32)course->lap_times[0].sec << 12) | course->lap_times[0].msec);
        }
    }

    if (g_game_settings.race_kind == GAME_RACE_KIND_TIME_ATTACK && !(car->flags & CAR_FLAG_FINISHED)) {
        if (car->flags2 & CAR_FLAG2_TIME_ATTACK_VOID) {
            g_game_settings.race_kind = GAME_RACE_KIND_PLAIN;
        }
        s_game_energy_at_update = car->energy;
    }
    if (car->player != -1 && g_game_settings.race_kind == GAME_RACE_KIND_CUP) {
        count = (u8)(car->ko_count / 5);
        if (!(g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY_PLAYBACK) && g_game_settings.ko_bonus_count == 0) {
            diff = (u8)(count - g_game_settings.ko_bonus_count);
            g_game_settings.ko_bonus_count = count;
            g_game_settings.spare_machines += diff;
            if (diff != 0) {
                sound_se_play(0xA9092800);
            }
        }
    }
    if (g_game_settings.flags & GAME_SETTINGS_FLAG_NO_CARS) {
        return;
    }
    /* the players at the goal and the players still racing */
    g_game_settings.player_states[0] = 0;
    g_game_settings.player_states[1] = g_game_settings.players;
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        if (s_game_screens_finished & (1 << i)) {
            g_game_settings.player_states[0]++;
        }
        if (s_game_screens_stopped & (1 << i)) {
            g_game_settings.player_states[1]--;
        }
    }
}

/* The machine hook of game.c (car_set_hook; every machine, every frame before its controls are used): the race
 * hook GameSettings.car_hook, holding the machines at the start (no controls; rolling start: accelerating), the
 * controller kind of the players (recorded in / taken from the replay; a change makes the replay unsavable), the
 * machine's parameters with its slider (coli_car_param_apply_slider) and the catch-up of GameSettings flag 0x20000, and
 * stopping the machines at the race result. */
/* @orig main_rel 0x000331EC */
void game_car_hook(struct Car* car) {
    CarParam param;
    GameRacerMachine* record;
    CarCourse* lead;
    CarCourse* own;
    s32 rolling = 0;
    s32 player;
    s16 machine;
    s16 i;
    s8 kind;
    f32 gap;

    if (!(g_game_settings.flags & GAME_SETTINGS_FLAG_BOOST_FROM_START) && car->course->laps_done < 1) {
        car->flags &= ~CAR_FLAG_ACTION_Y;
    }
    if (g_game_settings.car_hook != NULL) {
        g_game_settings.car_hook(&g_game_settings, car);
    }
    if (g_game_settings.time_left != 0) {
        car->flags &= ~CAR_FLAG_RACE_OVER;
    }
    if (g_game_settings.race_kind == GAME_RACE_KIND_TIME_ATTACK) {
        if (!(car->flags & CAR_FLAG_FINISHED) && (car->energy > 100.0f || car->energy > s_game_energy_at_update)) {
            car->flags2 |= CAR_FLAG2_TIME_ATTACK_VOID;
        }
        s_game_energy_at_hook = car->energy;
    }

    /* the controls of the machines while the race does not run */
    if ((g_game_settings.flags & GAME_SETTINGS_FLAG_TIME_LIMIT) && g_game_settings.time_left == 0 &&
        !(car->flags & CAR_FLAG_NOT_PLAYER)) {
        if (car->speed < 1.0f) {
            car->input_steer = 0.0f;
        }
        car->input_pitch = 0.0f;
        car->input_brake = 0.5f;
        car->input_strafe = 0.0f;
        car->input_accel = 0.0f;
        car->flags &= ~(CAR_FLAG_BURNER_FLASH | CAR_FLAG_ACCEL_PRESSED);
        car->flags &= ~(CAR_FLAG_SIDE_ATTACK | CAR_FLAG_SPIN_ATTACK);
        car->flags |= CAR_FLAG_RACE_OVER;
    } else if ((g_game_settings.flags & 0x80u) && !(car->flags & CAR_FLAG_NOT_PLAYER)) {
        if (car->speed < 1.0f) {
            car->input_steer = 0.0f;
        }
        car->input_pitch = 0.0f;
        car->input_brake = 1.0f;
        car->input_strafe = 0.0f;
        car->input_accel = 0.0f;
        car->flags &= ~(CAR_FLAG_BURNER_FLASH | CAR_FLAG_ACCEL_PRESSED);
        car->flags &= ~(CAR_FLAG_SIDE_ATTACK | CAR_FLAG_SPIN_ATTACK);
    } else if (g_game_race_state <= SMD_GAME_RACE_START) {
        car->input_steer = 0.0f;
        car->input_pitch = 0.0f;
        car->input_strafe = 0.0f;
        if (g_game_settings.flags & GAME_SETTINGS_FLAG_ROLLING_START) {
            /* rolling start */
            rolling = 1;
            if (!(car->flags & CAR_FLAG_NON_RACER)) {
                car->input_accel = 0.6f;
            }
            car->input_brake = 0.0f;
            car->flags &= ~(CAR_FLAG_BURNER_FLASH | CAR_FLAG_ACCEL_PRESSED | CAR_FLAG_ACTION_Y);
            car->flags &= ~(CAR_FLAG_SIDE_ATTACK | CAR_FLAG_SPIN_ATTACK);
        }
    } else if (g_game_settings.flags & GAME_SETTINGS_FLAG_ALL_OUT) {
        car->input_steer = 0.0f;
        car->input_pitch = 0.0f;
        car->input_brake = 0.3f;
        car->input_strafe = 0.0f;
        car->input_accel = 0.0f;
        car->flags &= ~(CAR_FLAG_BURNER_FLASH | CAR_FLAG_ACCEL_PRESSED);
        car->flags &= ~(CAR_FLAG_SIDE_ATTACK | CAR_FLAG_SPIN_ATTACK);
    }
    if (g_game_settings.race_kind == GAME_RACE_KIND_TIME_ATTACK && !(car->flags & CAR_FLAG_FINISHED) &&
        (car->flags2 & CAR_FLAG2_TIME_ATTACK_VOID)) {
        g_game_settings.race_kind = GAME_RACE_KIND_PLAIN;
    }

    /* the controller kind of a player */
    if (car->player != -1 && s_game_take_pad_kinds != 0 && car->control_mode == 0) {
        if (g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY) {
            if (replay_is_playing() == 0) {
                car->control_mode = pad_get_kind(car->player);
                g_replay_pad_work.control_mode[car->index] = car->control_mode;
                g_replay_pad_work.ax_controls[car->index] = g_pad_ax_controls[car->index];
                g_car_strafe_ramp[car->index] = g_pad_ax_controls[car->index];
            } else {
                car->control_mode = g_replay_pad_work.control_mode[car->index];
                g_car_strafe_ramp[car->index] = g_replay_pad_work.ax_controls[car->index];
            }
        } else {
            g_car_strafe_ramp[car->index] = g_pad_ax_controls[car->index];
            car->control_mode = pad_get_kind(car->player);
        }
    } else if (!(g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY_PLAYBACK) && s_game_take_pad_kinds != 0 &&
               car->player != -1) {
        kind = (s8)pad_get_kind(car->player);
        if (kind != 0 && car->control_mode != kind) {
            g_game_unlock_notice.replay_unsavable = 1;
            car->control_mode = (u8)kind;
        }
    }

    /* the machine's parameters */
    player = car->player;
    machine = car->machine;
    if (player == -1) {
        for (i = 0; i < 4; i++) {
            if (car->index == car_get_debug_cpu_car(i)) {
                player = i;
                break;
            }
        }
    }
    car_get_param((s16)player, machine, &param);
    if (rolling && !(car->flags & CAR_FLAG_CPU)) {
        car->acceleration = param.stats[CAR_PARAM_ACCELERATION];
        car->top_speed = param.stats[CAR_PARAM_TOP_SPEED];
    } else {
        record = s_game_racer_records[car->index];
        if (record != NULL) {
            coli_car_param_apply_slider(&param, (f32)record->slider * 0.01f);
        } else {
            coli_car_param_apply_slider(&param, (f32)(s16)s_game_racer_slider[car->index] * 0.01f);
        }
    }
    if ((g_game_settings.flags & GAME_SETTINGS_FLAG_HANDICAP) && !(car->flags & (CAR_FLAG_CPU | CAR_FLAG_NOT_PLAYER))) {
        /* catch-up: the further the leader is ahead (at most 3000), the stronger the machine */
        lead = g_game_settings.rank_course[0];
        own = car->course;
        gap = (lead->lap_distance + (f32)lead->line_crossings * lead->lap_length) -
              (own->lap_distance + (f32)own->line_crossings * own->lap_length);
        if (gap > 3000.0f) {
            gap = 3000.0f;
        }
        gap = gap * 0.00033333333f;
        param.stats[CAR_PARAM_TOP_SPEED] = param.stats[CAR_PARAM_TOP_SPEED] + 1.1f * gap;
        param.stats[CAR_PARAM_ACCELERATION] = param.stats[CAR_PARAM_ACCELERATION] + 0.3f * gap;
        param.stats[CAR_PARAM_GRIP_LIMIT] =
            param.stats[CAR_PARAM_GRIP_LIMIT] + 0.3f * (param.stats[CAR_PARAM_GRIP_LIMIT] * gap);
        param.stats[CAR_PARAM_DAMAGE_FACTOR] =
            param.stats[CAR_PARAM_DAMAGE_FACTOR] - 0.7f * (param.stats[CAR_PARAM_DAMAGE_FACTOR] * gap);
        param.stats[CAR_PARAM_BOOST_STRENGTH] =
            param.stats[CAR_PARAM_BOOST_STRENGTH] + 0.2f * (param.stats[CAR_PARAM_BOOST_STRENGTH] * gap);
        car->boost_burn_factor = 1.0f - 0.2f * gap;
    }
    if (!(car->flags & CAR_FLAG_CPU) && rolling == 0) {
        coli_car_set_param(car, &param);
    }

    /* with the "Restore" setting, and at the race result once its result is stored, the machine is put back on the
     * course when it falls off or runs out of energy (CAR_FLAG_RESTORE) */
    if (g_game_settings.flags & GAME_SETTINGS_FLAG_RESTORE) {
        car->flags |= CAR_FLAG_RESTORE;
    }
    if (s_game_racer_at_goal[car->index] != 0 && g_game_race_state == SMD_GAME_RACE_RESULT) {
        car->flags |= CAR_FLAG_RESTORE;
    }
}

/* The race hook race_end_hook (game_init): whether the race ends. Not while the race fades out (g_game_leaving) or
 * with GAME_SETTINGS_FLAG_REPLAY_PLAYBACK. Race kind 4: once a player is still racing and one machine races; kind 2:
 * once a player has finished; kinds 0, 1 and 6: once every player still racing has finished (GAME_SETTINGS flag 0x10000
 * when a player retired, s_game_followed_at_goal), and in a VS race (kind 0) also while just one player still races
 * (counting those frames in s_game_one_left_frames) - all 1. Otherwise -1 (every GAME_HOOK_* bit) once no player races
 * any more, or (without GAME_SETTINGS flag 0x04000000) once the race clock passes 99 minutes
 * (GAME_SETTINGS_FLAG_ALL_OUT); else 0. GameSettings.player_states[0]: the players at the goal, [1]: the players still
 * racing (game_car_update). */
/* @orig main_rel 0x00033890 */
s32 game_hook_check_race_end(GameSettings* settings) {
    u32 flags;
    u8 at_goal;
    u8 racing;

    if (g_game_leaving != 0) {
        return 0;
    }
    flags = g_game_settings.flags;
    if (flags & GAME_SETTINGS_FLAG_REPLAY_PLAYBACK) {
        return 0;
    }
    switch (settings->race_kind) {
    case GAME_RACE_KIND_SURVIVAL:
        if (settings->player_states[1] != 0 && settings->racers_in_race == 1) {
            return 1;
        }
        break;
    case GAME_RACE_KIND_TIME_ATTACK:
        if (settings->player_states[0] != 0) {
            return 1;
        }
        break;
    case GAME_RACE_KIND_VS:
    case GAME_RACE_KIND_CUP:
    case GAME_RACE_KIND_PLAIN:
        at_goal = settings->player_states[0];
        if (at_goal == 0) {
            break;
        }
        racing = settings->player_states[1];
        if (racing <= at_goal) {
            if (s_game_followed_at_goal != 0) {
                g_game_settings.flags |= 0x10000u;
            }
            return 1;
        }
        if (g_game_settings.race_kind == GAME_RACE_KIND_VS && racing - at_goal <= 1) {
            s_game_one_left_frames++;
            return 1;
        }
        break;
    }
    if (g_game_settings.players != 0) {
        if (g_game_settings.player_states[1] == 0) {
            return -1;
        }
    } else if (g_game_settings.racers_in_race == 0) {
        return -1;
    }
    if (!(flags & GAME_SETTINGS_FLAG_PRACTICE) && g_game_settings.race_clock > 99 * 60 * 60) {
        g_game_settings.flags |= GAME_SETTINGS_FLAG_ALL_OUT;
        return -1;
    }
    return 0;
}

/* The item chosen in the pause menu if it was opened with `kind` (game_menu_open), else -2 (inlined in the
 * original). */
static inline s32 game_menu_get_choice(u8 kind) {
    if (s_game_menu_kind != kind) {
        return -2;
    }
    return s_game_menu_choice;
}

/* Opens the pause menu again with the cursor on the item chosen (the highest bit of s_game_menu_choice, else the
 * first item shown) and pauses the race again (GAME_SETTINGS_FLAG_PAUSED); nothing when no item was chosen.
 * Inlined in the original. */
static inline void game_menu_reopen(void) {
    s32 i;

    if (s_game_menu_choice == -2) {
        return;
    }
    g_game_settings.flags |= GAME_SETTINGS_FLAG_PAUSED;
    for (i = GAME_MENU_ITEM_NUM - 1; i > 0; i--) {
        if (s_game_menu_choice & (1 << i)) {
            s_game_menu_item = (s8)i;
            return;
        }
    }
    for (i = 0; i < GAME_MENU_ITEM_NUM; i++) {
        if (s_game_menu_items & (1 << i)) {
            s_game_menu_item = (s8)i;
            return;
        }
    }
}

/* The pause menu item leaves the race for another race state (inlined in game_menu_handle): the race is ending
 * (g_game_leaving), fades out with the music and sounds, s_game_restart_replay for the next race, frees the sprite
 * objects and (outside the title and replay modes) the pilot face textures of the main player's machine and the
 * race textures (categories 0x97, 0x99; 0x94 is loaded into the heap instead), and resets the course arrows. */
static inline void game_menu_leave_race(s32 replay) {
    struct SelMachineModel* model;

    g_game_leaving = 1;
    fade_start(0, 30, s_game_event_list3);
    s_game_restart_replay = replay;
    g_sound_bgm_flags |= SOUND_BGM_FADE_OUT_0 | SOUND_BGM_FADE_OUT_1 | SOUND_SE_FADE_OUT;
    sprite_obj_free_all();
    if (g_game_mode != MD_TITLE && g_game_mode != MD_REPLAY) {
        model = car_model_find_player((s8)car_get_main_player());
        if (model == NULL) {
            model = car_model_get(0);
        }
        bitmap_unload_ctgr_keep_heap(g_bitmap_cha_ctgrs[sel_machine_get_model(model->machine)]);
        bitmap_unload_ctgr_keep_heap(0x97);
        bitmap_unload_ctgr_keep_heap(0x99);
        bitmap_load_ctgr_to_heap(0x94, 1);
    }
    game_reset_arrows();
}

/* Adds one of the "*_gap" events of the pause menu to the event list s_game_event_list3; it acts in 60 frames. */
static inline void game_menu_add_gap_event(const char* name, EventFunc func, void* arg) {
    EventList* prev;

    s_game_gap_timer = 60;
    prev = event_set_list(s_game_event_list3);
    event_add(name, func, arg, 2);
    event_set_list(prev);
}

/* The actions of the pause menu items that leave the race (inlined in game_menu_handle and game_race_result_update);
 * nothing while the race is ending already (g_game_leaving). */

/* "Proceed to Next" after the last race of a Grand Prix: the winning scene. */
static inline void game_menu_to_winning(void) {
    if (g_game_leaving != 0) {
        return;
    }
    game_prepare_winning(1);
    g_game_settings.next_mode = MD_WINNING;
    game_end_race();
}

/* "Proceed to Next" during a Grand Prix: the next race of the cup ("next_stage_gap"); the placings of the cup
 * ranking go back to the ones before this race. */
static inline void game_menu_to_next_stage(void) {
    s32 i;

    if (g_game_leaving != 0) {
        return;
    }
    game_menu_leave_race(0);
    s_game_go_next = 1;
    game_menu_add_gap_event("next_stage_gap", game_event_next_stage_gap, NULL);
    for (i = 0; i < g_game_settings.racers; i++) {
        g_game_settings.results[i].rank = g_game_settings.results[i].prev_rank;
    }
}

/* "Retry" (replay 0) and "Replay" (replay 1): the race again ("GameRestart_gap"). */
static inline void game_menu_restart(s32 replay) {
    if (g_game_leaving != 0) {
        return;
    }
    game_menu_leave_race(replay);
    /* port: the event argument is only tested against NULL ("Replay": no spare machine is used up) */
    game_menu_add_gap_event("GameRestart_gap", game_event_restart_gap, (void*)(uintptr_t)replay);
}

/* "Settings": the machine settings ("setting_gap"). */
static inline void game_menu_to_settings(void) {
    if (g_game_leaving != 0) {
        return;
    }
    game_menu_leave_race(0);
    s_game_go_settings = 1;
    game_menu_add_gap_event("setting_gap", game_event_setting_gap, NULL);
}

/* "Select Course": back to the menus (MD_SEL, RACE_SETUP_FLAG_START_COURSE). */
static inline void game_menu_to_select_course(void) {
    if (g_game_leaving != 0) {
        return;
    }
    s_game_next_mode = MD_SEL;
    g_race_setup.flags |= RACE_SETUP_FLAG_START_COURSE;
    fade_start(0, 30, s_game_event_list3);
    g_game_leaving = 1;
    g_sound_bgm_flags |= SOUND_BGM_FADE_OUT_0 | SOUND_BGM_FADE_OUT_1 | SOUND_SE_FADE_OUT;
    if (g_game_settings.race_kind == GAME_RACE_KIND_VS) {
        s_game_new_cup = 0;
    }
    car_set_debug_keys(0);
}

/* The race's own pause menu (kind 0) while it is open (game_update): stops the wheels' force feedback while it is
 * shown, updates it (game_menu_update) and acts on the item chosen (the race is no longer paused,
 * GAME_SETTINGS_FLAG_PAUSED cleared): "Proceed to Next" goes to the winning scene or (the second one) to the next
 * race of the cup, "Retry" / "Replay" start the race again (as its replay), "Settings" goes to the machine settings,
 * "Select Course" back to the menus (MD_SEL), "Mission Display" / "Save Replay" / "Save Ghost" open the menu again
 * after their action, "Status" sets s_game_unk_26B58, "Force Win" ends the race of the players as if they had
 * finished, "Reset" resets the game, "Quit" ends the race (game_end_race); "Continue" resumes the replay and the
 * sounds. */
/* @orig main_rel 0x00033A20 */
void game_menu_handle(void) {
    Car* car;
    s32 choice;
    s32 i;
    u8 racer;

    /* While the menu is shown (its fade is above 0) the wheels' force feedback stops. */
    if (s_game_menu_fade > 0.0f) {
        for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
            wheel_ffb_reset(i);
        }
    }
    game_menu_update();
    /* Only the race pause menu (kind 0) is handled here. */
    if (s_game_menu_kind != 0) {
        return;
    }
    if (!(g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY_PLAYBACK)) {
        s_game_menu_hold = 1;
    }
    choice = game_menu_get_choice(0);
    /* No item chosen: leave the menu open. */
    if (choice == -2) {
        return;
    }
    /* The race is no longer paused once an item is chosen. */
    g_game_settings.flags &= ~GAME_SETTINGS_FLAG_PAUSED;
    switch (choice) {
    /* "Proceed to Next": the winning scene. */
    case 1 << GAME_MENU_ITEM_NEXT:
        game_menu_to_winning();
        break;
    /* "Mission Display": the mission display is asked for; the menu opens again. */
    case 1 << GAME_MENU_ITEM_MISSION:
        s_game_mission_state = 1;
        game_menu_reopen();
        break;
    /* The second "Proceed to Next": the next race of the cup. */
    case 1 << GAME_MENU_ITEM_NEXT2:
        game_menu_to_next_stage();
        break;
    /* "Retry": the race starts again. */
    case 1 << GAME_MENU_ITEM_RETRY:
        game_menu_restart(0);
        break;
    /* "Replay": the race starts again as its replay. */
    case 1 << GAME_MENU_ITEM_REPLAY:
        game_menu_restart(1);
        break;
    /* "Settings": the machine settings. */
    case 1 << GAME_MENU_ITEM_SETTINGS:
        game_menu_to_settings();
        break;
    /* "Select Course": back to the menus. */
    case 1 << GAME_MENU_ITEM_SELECT_COURSE:
        game_menu_to_select_course();
        break;
    case 1 << GAME_MENU_ITEM_STATUS:
        s_game_unk_26B58 = 1;
        break;
    /* "Force Win": every player's result is stored and the race result state follows, as at the goal. */
    case 1 << GAME_MENU_ITEM_FORCE_WIN:
        for (racer = 0; racer < g_game_settings.players; racer++) {
            car = car_get(racer);
            game_store_player_result(car);
        }
        g_game_screens_at_goal |= 1;
        s_game_state = SMD_GAME_RACE_RESULT;
        g_game_goal_timers[0] = 0;
        s_game_screens_finished |= 1;
        s_game_race_over = 0;
        g_game_settings.flags |= GAME_SETTINGS_FLAG_RECORD;
        s_game_live_target = 0;
        ghost_set_state(4);
        break;
    case 1 << GAME_MENU_ITEM_RESET:
        reset_now();
        break;
    case 1 << GAME_MENU_ITEM_QUIT:
        game_end_race();
        break;
    /* "Save Replay": the replay is packed for rep_memcard.c, whose save sequence starts; the menu opens again. */
    case 1 << GAME_MENU_ITEM_SAVE_REPLAY:
        replay_save();
        rep_memcard_set_state(0);
        game_menu_reopen();
        break;
    /* "Save Ghost": the ghost's save sequence starts (GHOST_STATE_SAVE_CHECK); the menu opens again. */
    case 1 << GAME_MENU_ITEM_SAVE_GHOST:
        ghost_set_state(11);
        game_menu_reopen();
        break;
    default:
        /* "Continue" */
        if ((g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY) &&
            !(g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY_PLAYBACK)) {
            replay_resume();
        }
        s_game_race_over = 0;
        sound_race_se_resume();
        break;
    }
}

/* "start_countdown" (game_race_start_init; the argument is s_game_countdown): counts the start countdown down
 * (not while the ghosts load, nor while the pause menu is open unless GAME_SETTINGS_FLAG_REPLAY_PLAYBACK). Between 4
 * and 1 seconds it enables the events (GAME_SETTINGS_FLAG_RACE_RUNNING) and lets game_car_hook take the players'
 * controller kinds (s_game_take_pad_kinds; a replay starts at 239 frames, and sets it then), and it announces the
 * seconds. At 0 it ends itself and the starter events and, with
 * GAME_SETTINGS_FLAG_BOOST_FROM_START, starts the "ex time" message of every player. */
/* @orig main_rel 0x00034924 */
void game_event_start_countdown(void* arg) {
    u16* count = arg;
    s8 i;
    struct Car* car;

    if (ghost_is_loading() != 0) {
        return;
    }
    if (!(g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY_PLAYBACK) && s_game_menu_item != -1) {
        return;
    }
    (*count)--;
    if (*count != 0) {
        if (*count > 60 && *count < 240) {
            event_set_disabled_levels(0);
            g_game_settings.flags |= GAME_SETTINGS_FLAG_RACE_RUNNING;
            if (g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY) {
                if (*count == 239) {
                    replay_start();
                    s_game_take_pad_kinds = 1;
                }
            } else {
                s_game_take_pad_kinds = 1;
            }
        }
        sound_race_countdown((u8)(*count / 60));
        return;
    }
    event_end_self();
    s_game_countdown_event = -1;
    event_set_list(s_game_event_list);
    if (s_game_starter_event != -1) {
        event_kill(s_game_starter_event);
        bg_compo_unload();
    }
    s_game_starter_event = -1;
    event_set_list(s_game_event_list2);
    if (s_game_starter_disp_event != -1) {
        event_kill(s_game_starter_disp_event);
    }
    s_game_starter_disp_event = -1;
    if (g_game_settings.flags & GAME_SETTINGS_FLAG_BOOST_FROM_START) {
        for (i = 0; i < g_game_settings.players; i++) {
            car = car_get(i);
            if (car->camera_index != -1) {
                race_msg_start_ex_time_a(car->camera_index, s_game_event_list);
            }
        }
    }
}

/* Picks the machines of the computer racers machines[first .. count - 1] at random: machines that are
 * not taken by the racers before (unless there are more racers than shown pilots) and that are shown on
 * the machine maps. In the AX cup (mode 0: the race's cup, mode 1: the cup chosen in the sel module) the
 * AX pilots come first, shuffled. */
/* @orig main_rel 0x00034AC0 */
void game_pick_cpu_machines(u8* machines, s8 first, s8 count, s32 mode) {
    u64 used = 0;
    s32 any = 0;
    s16 i;
    s16 n;
    s16 pilot;
    s16 a;
    s16 b;
    u8 swap;

    if (count > car_pilot_count_shown()) {
        any = 1;
    }
    if (first == 0) {
        first = 1;
    }
    for (i = 0; i < first; i++) {
        used |= 1ull << sel_machine_get_base((s8)machines[i]);
    }
    n = first;
    if ((mode == 0 && g_game_settings.race_kind == GAME_RACE_KIND_CUP && g_game_settings.cup == GAME_CUP_AX) ||
        (mode == 1 && g_race_setup.mode == RACE_SETUP_MODE_GRAND_PRIX && g_race_setup.cup == GAME_CUP_AX)) {
        for (pilot = 0; pilot < SEL_MACHINE_NUM; pilot++) {
            if ((car_pilot_get_flags(pilot) & CAR_PILOT_FLAG_AX) && n < count &&
                (any || (used & (1ull << pilot)) == 0)) {
                s_game_racer_model_flags[n] = 0;
                machines[n] = (u8)pilot;
                used |= 1ull << pilot;
                n++;
            }
        }
        for (i = 0; i < 30; i++) {
            a = (s16)((s32)game_rand() % n);
            b = (s16)((s32)game_rand() % n);
            if (a >= first && b >= first && a != b) {
                swap = machines[a];
                machines[a] = machines[b];
                machines[b] = swap;
            }
        }
    }
    while (n < count) {
        do {
            pilot = (s16)((s32)game_rand() % SEL_MACHINE_NUM);
        } while ((!any && (used & (1ull << pilot)) != 0) || car_pilot_is_shown(pilot) == 0);
        s_game_racer_model_flags[n] = 0;
        machines[n] = (u8)pilot;
        used |= 1ull << pilot;
        n++;
    }
}

/* Loads the machines of a Grand Prix while the sel module starts (sel_engine_init): the first player's machine (a
 * custom machine counts as its base machine, or machine 50 with CUSTOM_MACHINE_FLAG_PARTS) and 29 computer
 * machines picked for the cup (s_game_cup_machines); requests the common machine textures and the machine
 * archives (the player's "<name>_p.arc.lz", the others' "<name>_e.arc.lz") from "vehicle/". */
/* @orig main_rel 0x00034E08 */
void game_preload_cup_machines(void) {
    char name[0x20];
    char path[0x30];
    CustomMachine* custom;
    s16 machine;
    s16 i;

    machine = g_race_setup.players[0].machine;
    if (machine > 40) {
        custom = game_get_custom_machines();
        machine = 50;
        if (!(custom->flags & CUSTOM_MACHINE_FLAG_PARTS)) {
            machine = custom->base_machine;
        }
    }
    s_game_cup_machines[0] = (u8)machine;
    game_pick_cpu_machines(s_game_cup_machines, 1, GAME_RACER_NUM, 1);
    car_preload_crash_model();
    archive_change_dir("vehicle/");
    load_request_file("carcmntex.tpl", 1);
    for (i = 0; i < GAME_RACER_NUM; i++) {
        if (i == 0) {
            sprintf(path, "%s_p.arc.lz", car_get_file_name((s8)s_game_cup_machines[i], name, 0));
        } else {
            sprintf(path, "%s_e.arc.lz", car_get_file_name((s8)s_game_cup_machines[i], name, 0));
        }
        load_request_file(path, 1);
    }
    archive_change_dir("..");
}

/* "sound_init" (first frame of the race; the argument is g_sound_streams): creates the music players,
 * sets up the sound driver for the race (the engine sound kind of each player's machine by its mass),
 * then continues as the race's sound update (game_event_sound_update). */
/* @orig main_rel 0x00034F38 */
void game_event_sound_init(void* arg) {
    SoundStreams* streams = arg;
    s8 i;

    if (streams != NULL) {
        if (streams->adxt[0] == NULL) {
            streams->adxt[0] = ADXT_Create(2, streams->work[0], SOUND_ADXT_WORK_SIZE);
        }
        if (streams->adxt[1] == NULL) {
            streams->adxt[1] = ADXT_Create(2, streams->work[1], SOUND_ADXT_WORK_SIZE);
        }
    }
    sound_driver_command(0x10, 0xA0100000, 0x7F);
    sound_driver_command(0x10, 0xA0110000, 0);
    sasnd_send_control(1, 0xF, (s32)0xB0270000, 0x7F);
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        if (i < g_game_settings.players) {
            Car* car = car_get(i);

            if (car->mass <= 1100.0f) {
                g_sound_players[i].sound_kind = 4;
            } else if (car->mass <= 1900.0f) {
                g_sound_players[i].sound_kind = 0;
            } else {
                g_sound_players[i].sound_kind = 5;
            }
        } else {
            g_sound_players[i].sound_kind = s_game_sound_kinds[i];
        }
        sound_se_send(i, 0xA5000000, g_sound_players[i].sound_kind);
    }
    sound_se_send(4, 0xA5000000, 10);
    sound_se_send(5, 0xA5000000, 9);
    sound_se_send(7, 0xA5000000, 6);
    sound_se_send(6, 0xA5000000, 7);
    for (i = 0; i < 16; i++) {
        sound_se_send(i, 0xA6000000, 0);
        sound_se_send(i, 0xA5100000, 0);
    }
    event_change_func(game_event_sound_update);
}

/* The race's sound update (the "sound_init" event after its first frame). */
/* @orig main_rel 0x00035124 */
void game_event_sound_update(void* arg) {
    (void)arg;
    OSGetTick();
    sound_race_update();
    OSGetTick();
}

/* Kill function of the "sound_init" event. */
/* @orig main_rel 0x0003514C */
void game_event_sound_kill(void* arg, s32 reason) {
    (void)arg;
    if (reason == EVENT_KILL_REASON_KILL) {
        game_sound_kill_dummy();
    }
}

/* (empty) */
/* @orig main_rel 0x00035174 */
void game_sound_kill_dummy(void) {}

/* "time_count_dec" (the argument is a frame counter): counts down once per frame of the race. In race
 * kind 2 the counter is mirrored into GameSettings.count_up_frames (negated), and the race becomes kind 6 once the
 * "dummy_count_up" or the "car_status_check" event has ended. */
/* @orig main_rel 0x00035178 */
void game_event_time_count_dec(void* arg) {
    u32* count = arg;

    if (game_is_race_over() != 0) {
        return;
    }
    if (g_game_race_state != SMD_GAME_RACE) {
        return;
    }
    if (g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY_PLAYBACK) {
        return;
    }
    if (g_game_settings.race_kind == GAME_RACE_KIND_TIME_ATTACK) {
        if (g_game_settings.count_up_frames != -*count) {
            g_game_settings.count_up_frames = -*count;
        }
        if (s_game_count_up_event == -1 || s_game_status_check_event == -1) {
            g_game_settings.race_kind = GAME_RACE_KIND_PLAIN;
        }
    }
    (*count)--;
}

/* Sets up the racers, the machines and the race's events (game_init). */
/* @orig main_rel 0x0003522C */
void game_setup_racers(void) {
    s32 i;
    s32 prev;

    /* The players and the racers (at most GAME_RACER_NUM, at least the players). */
    g_game_settings.players = g_game_player_num;
    if (g_game_settings.racers > GAME_RACER_NUM) {
        g_game_settings.racers = GAME_RACER_NUM;
    } else if (g_game_player_num > g_game_settings.racers) {
        g_game_settings.racers = g_game_player_num;
    }
    g_game_settings.racers_in_race = g_game_settings.racers;
    g_game_settings.racers_finished = 0;
    g_game_settings.player_states[0] = 0;
    g_game_settings.race_kind = g_game_race_kind;
    g_game_settings.player_states[1] = g_game_settings.players;
    /* The rank order starts as the racer order. */
    for (i = 0; i < g_game_settings.racers; i++) {
        g_game_settings.rank_order[i] = (u8)i;
    }

    if (g_game_mode == MD_REPLAY || g_game_submode == SMD_TITLE_OPERATION) {
        /* the recorded race: the players, then the computer machines of the replay */
        for (i = 0; i < g_game_player_num; i++) {
            car_set_player((u8)(s8)i, (s8)g_game_player_pads[i], (s8)i);
        }
        for (i = g_game_player_num; i < g_game_settings.racers; i++) {
            s_game_racer_color_bit[i] = 0x10;
            s_game_racer_machine[i] = g_car_racer_entries[i].machine;
        }
    } else {
        /* Any other race: the players first. */
        if (g_game_player_num != 0) {
            for (i = 0; i < g_game_player_num; i++) {
                car_set_player((u8)(s8)i, (s8)g_game_player_pads[i], (s8)i);
            }
        } else {
            /* no player (attract demo): racer 0 is a computer machine */
            car_set_player(0, -1, 0);
            if (g_game_mode == MD_GAME) {
                s_game_racer_machine[0] = 6;
            } else if (g_game_mode == MD_TITLE) {
                if (s_game_demo_first != 0) {
                    s_game_racer_machine[0] = 6;
                    s_game_demo_first = 0;
                } else {
                    s_game_racer_machine[0] = (u8)((s32)game_rand() % g_game_settings.racers);
                }
            } else {
                s_game_racer_machine[0] = (u8)((s32)game_rand() % g_game_settings.racers);
            }
            s_game_racer_color_bit[0] = 0x10;
            s_game_racer_slider[0] = 50;
        }
        /* A Grand Prix takes the cup's machine list; other races pick the computer machines. */
        if (g_game_mode == MD_GAME && g_game_race_kind == GAME_RACE_KIND_CUP) {
            mem_copy_fast(s_game_racer_machine, s_game_cup_machines, GAME_RACER_NUM);
        } else {
            game_pick_cpu_machines(s_game_racer_machine, (s8)(g_game_player_num + s_game_cpu_racers),
                       (s8)g_game_settings.racers, 0);
        }
    }
    game_create_cars();

    /* Fewer than two players outside the title and replay modes: s_game_single_player. */
    if (g_game_settings.players < 2 && g_game_mode != MD_TITLE && g_game_mode != MD_REPLAY) {
        s_game_single_player = 1;
    } else {
        s_game_single_player = 0;
    }
    /* Start effects and the count-up event. */
    effect_init();
    event_set_list(s_game_event_list);
    s_game_count_up_event =
        (s16)event_add("dummy_count_up", game_event_dummy_count_up, &g_game_settings.count_up_frames, 13);
    /* The effect events, unless the race runs behind the title module's card screen. */
    if (!(g_game_settings.flags & GAME_SETTINGS_FLAG_TITLE_CARD)) {
        event_set_list(s_game_event_list);
        event_add("Effect", game_event_effect_update, NULL, 11);
        event_set_list(s_game_event_list2);
        event_add("EffectDispBefore", game_event_effect_pre_draw, NULL, 0);
        event_set_list(s_game_event_list2);
        event_add("EffectDisp", game_event_effect_draw, NULL, 22);
        event_set_list(s_game_event_list2);
        event_add("EffectDispAfter", game_event_effect_post_draw, NULL, 27);
    }
    /* The machine markers (car_marker.c) outside the title and replay modes. */
    if (g_game_mode != MD_TITLE && g_game_mode != MD_REPLAY) {
        car_marker_init();
        event_set_list(s_game_event_list);
        event_add("Check", game_event_car_marker_update, NULL, 12);
        event_set_list(s_game_event_list2);
        event_add("CheckDisp", game_event_car_marker_draw, NULL, 22);
    }
    /* The light buffer, the event that resets the lights each frame, the sprite order draw and "FogOff". */
    s_game_light_buf = alloc_malloc(g_main_heap, light_set_limits(32, 32, 64), GAME_FILE, 6063);
    light_init(s_game_light_buf);
    event_set_list(s_game_event_list2);
    event_add("LightMain", light_reset, s_game_light_buf, 3);
    event_set_list(s_game_event_list2);
    event_add("DrawOrdSys", game_event_sprite_order_draw, NULL, 25);
    event_add("FogOff", game_event_fog_off, NULL, 29);
    /* The narrower wide-screen field of view (mode 1), the cameras (fixed at first) and the background. */
    camera_set_wide_fov_mode(1);
    camera_create(s_game_event_list, s_game_event_list2);
    camera_set_type(CAMERA_TYPE_FIX, 0);
    bg_pre_update();
    /* The title's race and a Grand Prix race create the burners, the machine models, the machine events and the
     * result events here. */
    if (g_game_mode == MD_TITLE || (g_game_mode == MD_GAME && g_game_race_kind == GAME_RACE_KIND_CUP)) {
        /* s_game_heap3 is current for the burners and the models. */
        prev = heap_set_current(s_game_heap3);
        burner_init();
        event_set_list(s_game_event_list);
        event_add("Burner", game_event_burner_update, NULL, 10);
        event_set_list(s_game_event_list2);
        event_add("BurnerDisp", game_event_burner_draw, NULL, 21);
        archive_set_saved_heap(prev);
        car_models_create(s_game_event_list, s_game_event_list2, s_game_car_params, g_game_settings.racers, 1);
        archive_clear_saved_heap();
        car_events_init(&g_game_settings, s_game_event_list, game_car_update);
        car_set_hook(game_car_hook);
        heap_set_current(prev);
        /* The result screen, its two events, and the model draw costs measured for "SetAllCarLOD". */
        sel_result_reset();
        event_set_list(s_game_event_list);
        event_add("GameResultCtrl", game_event_result_update, &g_game_settings, 25);
        event_set_list(s_game_event_list2);
        event_add("GameResultDisp", game_event_result_draw, &g_game_settings, 28);
        event_set_list(s_game_event_list2);
        car_models_measure_lod();
        event_add("SetAllCarLOD", game_event_car_lod, NULL, 1);
    }
    /* The pause menu's requests are cleared; its draw event and the widget's draw event are added. */
    s_game_racers_set_up = 1;
    s_game_menu_hold = 0;
    s_game_go_next = 0;
    s_game_go_settings = 0;
    s_game_restart_replay = 0;
    s_game_menu_save_paused = 0;
    s_game_unk_26C16 = 0;
    event_set_list(s_game_event_list3);
    event_add("game_menu_disp", game_event_menu_disp, NULL, 30);
    game_menu_widget_init(&s_game_menu_widget);
    s_game_menu_widget.flags &= ~1;
    event_add("GameMenuWidgetDisp", game_event_menu_widget_draw, &s_game_menu_widget, 30);
    /* Clear the unlock notice fields and add the fail-record message event. */
    mem_set_fast(&g_game_unlock_notice, 0, offsetof(GameUnlockNotice, replay_unsavable));
    g_game_unlock_notice.x = 320;
    g_game_unlock_notice.y = 180;
    g_game_unlock_notice.kind = 0;
    g_game_unlock_notice.timer = 0;
    g_game_unlock_notice.tickets = 0;
    g_game_unlock_notice.part_count = 0;
    g_game_unlock_notice.pilot_count = 0;
    g_game_unlock_notice.alpha = 0.0f;
    g_game_unlock_notice.text[0] = '\0';
    g_game_unlock_notice.active = 0;
    g_game_unlock_notice.course = 0xFF;
    g_game_unlock_notice.ax_course_num = 0;
    g_game_unlock_notice.next_chapter = 0xFF;
    g_game_unlock_notice.sound_reward = 0xFF;
    event_add("disp_fail_record", game_event_disp_fail_record, NULL, 1);
}

/* Resets the race state for a (re)start: the stage, camera, background, effects and burners, the players'
 * race displays, the ranking (racers in car rank order) and the race flags. */
/* @orig main_rel 0x000359B8 */
void game_reset_race(void) {
    s32 i;

    s_game_unk_17AC = 1;
    stage_restart();
    camera_restart();
    bg_pre_update();
    effect_reset();
    car_flash_timers_clear();
    burner_reset_all();
    s_game_take_pad_kinds = 0;
    g_game_screens_at_goal = 0;
    s_game_screens_finished = 0;
    g_game_screens_out_no_input = 0;
    g_game_screens_out_off_course = 0;
    s_game_screens_stopped = 0;
    g_game_screens_out_race_over = 0;
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        g_game_goal_timers[i] = 0xFFFF;
        g_game_player_speed[i] = 0.0f;
        g_game_settings.screen_lap[i] = 0;
    }
    for (i = 0; i < 3; i++) {
        g_game_settings.leader_lap_totals[i] = 0;
        g_game_settings.second_lap_totals[i] = 0;
    }
    g_game_settings.leader_laps = 0;
    g_game_settings.second_laps = 0;
    g_game_settings.car_pos_mask = 0;
    g_game_settings.flags &= ~(GAME_SETTINGS_FLAG_ALL_OUT | GAME_SETTINGS_FLAG_RACE_RUNNING | 0x80u |
                               GAME_SETTINGS_FLAG_NO_CARS | GAME_SETTINGS_FLAG_NO_DRAW | GAME_SETTINGS_FLAG_PAUSED);
    race_msg_reset();
    g_sel_result_screen = 0;
    if (!(g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY_PLAYBACK)) {
        game_sum_cup_results();
    }
    for (i = 0; i < g_game_settings.racers; i++) {
        g_game_settings.rank_order[car_get_course_rank(i)] = (u8)i;
    }
    if (!(g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY_PLAYBACK)) {
        for (i = 0; i < g_game_settings.racers; i++) {
            s_game_racer_at_goal[i] = 0;
        }
    }
}

/* Starts (or restarts) the race: the faces, the rumble, the replay playback camera, the start grid, the
 * race hook start_grid_hook, the race state and the race clock, then fades in. */
/* @orig main_rel 0x00035BC4 */
void game_start_race(void) {
    u32 flags;
    GameLcWork* lc;

    /* The file loads and the sound streams must be done first. */
    game_wait_loading();
    if (g_game_mode != MD_TITLE && g_game_mode != MD_REPLAY) {
        load_request_aram_next(g_game_aram_marks[5]);
    }
    /* Seed the game random numbers from the course seed. */
    g_rand_seed = s_game_course_seed ^ 0xCAE87FB5u;
    /* Set up the single-player faces and their events. */
    if (s_game_single_player != 0) {
        s_game_face_active = 1;
        face_init();
        if (s_game_face_event == -1) {
            event_set_list(s_game_event_list);
            s_game_face_event = event_add("Face", face_update, NULL, 12);
        }
        if (s_game_face_disp_event == -1) {
            event_set_list(s_game_event_list2);
            s_game_face_disp_event = event_add("FaceDisp", face_disp, NULL, 0);
        }
        face_get_heap();
    }
    /* The rumble event: outside the title and replay modes, and not while a replay is played back. */
    s_game_rumble_event = 0;
    if (g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY) {
        if (g_game_mode != MD_TITLE && g_game_mode != MD_REPLAY && replay_is_playing() == 0) {
            event_set_list(s_game_event_list);
            rumble_init();
            s_game_rumble_event = event_add("RumbleMain", rumble_event, NULL, 31);
        }
    } else if (g_game_mode != MD_TITLE && g_game_mode != MD_REPLAY) {
        event_set_list(s_game_event_list);
        rumble_init();
        s_game_rumble_event = event_add("RumbleMain", rumble_event, NULL, 31);
    }

    /* Clear the playback flag, then set the live camera for a replay. */
    flags = g_game_settings.flags;
    g_game_settings.flags = flags & ~GAME_SETTINGS_FLAG_REPLAY_PLAYBACK;
    if (flags & GAME_SETTINGS_FLAG_REPLAY) {
        if (replay_is_playing() != 0) {
            /* a replay is played back: the live camera */
            g_game_settings.flags |= GAME_SETTINGS_FLAG_REPLAY_PLAYBACK;
            if (g_game_mode == MD_REPLAY) {
                s_game_live_target = 0;
            }
            camera_set_type(CAMERA_TYPE_LIVE, s_game_live_target);
        } else {
            g_game_unlock_notice.ghost_unsavable = 0;
            g_game_settings.flags &= ~(GAME_SETTINGS_FLAG_RECORD | GAME_SETTINGS_FLAG_REPLAY_PLAYBACK);
        }
    } else {
        g_game_settings.flags &= ~(GAME_SETTINGS_FLAG_RECORD | GAME_SETTINGS_FLAG_REPLAY_PLAYBACK);
    }

    /* The start grid: sorted by the cup's results from the second cup race on; standing, or at speed 1000 for a
     * rolling start. */
    event_set_list(s_game_event_list);
    cars_cpu_reset();
    car_debug_return_players();
    if (g_game_settings.cup_race != 0) {
        car_set_grid_settings(&g_game_settings);
    } else {
        car_set_grid_settings(NULL);
    }
    if (!(g_game_settings.flags & GAME_SETTINGS_FLAG_ROLLING_START)) {
        car_grid_place_all_still();
    } else {
        car_grid_place_all_speed(1000.0f);
    }
    /* start_grid_hook may skip the rest (GAME_HOOK_SKIP). */
    if (game_run_hook(g_game_settings.start_grid_hook) & GAME_HOOK_SKIP) {
        return;
    }

    /* Hold the machines still unless the race starts rolling. */
    if (!(g_game_settings.flags & GAME_SETTINGS_FLAG_ROLLING_START)) {
        car_hold_all();
    }
    game_reset_race();
    if (s_game_single_player != 0) {
        face_setup();
    }
    lc = (GameLcWork*)g_lc_work;
    /* Clear the race bookkeeping and menu/fade state. */
    s_game_time_count = 0;
    g_game_unlock_notice.replay_unsavable = 0;
    s_game_unk_26C24 = 0;
    s_game_time_out_checks = 0;
    s_game_countdown_event = -1;
    s_game_starter_event = -1;
    s_game_starter_disp_event = -1;
    s_game_race_over = 0;
    g_game_leaving = 0;
    s_game_menu_item = -1;
    s_game_restart_replay = 0;
    s_game_players_handed = 0;
    s_game_followed_goal_timer = NULL;
    s_game_followed_at_goal = 0;
    s_game_live_target = -1;
    s_game_followed_goal_timer_copy = 0xFFFF;
    s_game_race_ending = 0;
    s_game_menu_fade = 0.0f;
    s_game_time_out_frames = 0;
    s_game_one_left_frames = 0;
    s_game_energy_at_hook = 100.0f;
    s_game_energy_at_update = 100.0f;
    /* The goal time "car_status_check" notes starts at 0. */
    lc->goal_min = 0;
    lc->goal_sec = 0;
    lc->goal_msec = 0;
    s_game_players_fallen = 0;
    mode_set_draw_early(1);
    /* Clear the race-running, pause, draw and out flags so the race can begin. */
    g_game_settings.flags &= ~(GAME_SETTINGS_FLAG_ALL_OUT | GAME_SETTINGS_FLAG_RACE_RUNNING | 0x80u |
                               GAME_SETTINGS_FLAG_NO_CARS | GAME_SETTINGS_FLAG_NO_DRAW | GAME_SETTINGS_FLAG_PAUSED);
    /* Set the race counters and player states for the start. */
    g_game_settings.racers_in_race = g_game_settings.racers;
    g_game_settings.racers_finished = 0;
    g_game_settings.player_states[0] = 0;
    g_game_settings.player_states[1] = g_game_settings.players;
    g_game_settings.time_left = g_game_settings.time_limit;
    g_game_settings.bonus_progress = 0;
    g_game_settings.ko_bonus_count = 0;
    /* Start the race clock and count-up timer. */
    g_game_settings.race_clock = 0;
    g_game_settings.start_time = OSGetTime();
    g_game_settings.count_up_frames = 0;
    /* Clear cup_race unless this is a Grand Prix. */
    if (g_game_settings.race_kind != GAME_RACE_KIND_CUP) {
        g_game_settings.cup_race = 0;
    }
    if (!(g_game_settings.flags & GAME_SETTINGS_FLAG_NO_COUNTDOWN)) {
        event_set_list(s_game_event_list);
        if (!(g_game_settings.flags & GAME_SETTINGS_FLAG_ROLLING_START)) {
            event_set_disabled_levels(0x2C0);
        } else {
            event_set_disabled_levels(0);
        }
    }
    /* The computer drivers are switched on; the picture fades in over 30 frames. */
    enemy_ctrl_set_active(1);
    fade_start(1, 30, s_game_event_list3);
}

/* GameSettings.spare_machines of `game_class` as the original reads it (game_init).
 * port: the original (game_init, main_rel 0x3680C..0x36834: `clrlslwi` of the class, `lhzx` from .rodata 0xDCD4) has
 * no bound, and a story race's class 5, 6 or 7 (Normal, Hard, Very Hard) reads the halfwords that follow the
 * four-entry table: the first ones of s_game_cup_unlocks (.rodata 0xDCDC, 10, 11, 16, 17 for the classes 4..7). The
 * port reads the same halfwords of its own copy of that table (docs/PROBLEMS.md P-800, found by the frame-by-frame
 * comparison with the original; before 0.8.1 the port's table had six entries and the classes 6 and 7 read past it).
 * The class is at most 7 (three bits in a replay, 5..7 in story mode, 0..3 in the other modes); a class past
 * s_game_cup_unlocks, where the original would read the next .rodata objects, gives 0. */
static u16 game_class_spare_machines(u8 game_class) {
    const u32 per_cup = ARRAY_COUNT(s_game_cup_unlocks[0][0]);
    const u32 per_class = ARRAY_COUNT(s_game_cup_unlocks[0]) * per_cup;
    u32 past;

    if (game_class < ARRAY_COUNT(s_game_class_spare_machines)) {
        return s_game_class_spare_machines[game_class];
    }
    past = game_class - (u32)ARRAY_COUNT(s_game_class_spare_machines);
    if (past < ARRAY_COUNT(s_game_cup_unlocks) * per_class) {
        return s_game_cup_unlocks[past / per_class][past % per_class / per_cup][past % per_cup];
    }
    return 0;
}

/* Sets up a race scene (MD_GAME init; game_sub_update calls it for the race of a menu module). */
/* @orig main_rel 0x00036330 */
void game_init(void) {
    s32 heap;
    GameLcWork* lc;

    s_game_race_active = 1;
    fade_end();
    game_wait_loading();
    if (g_game_mode != MD_TITLE && g_game_mode != MD_REPLAY &&
        !(g_game_mode == MD_GAME && g_game_race_kind == GAME_RACE_KIND_CUP)) {
        load_free_temporary();
    }
    s_game_end_now_due = 0;
    if (s_game_sub_main_heap == 0) {
        s_game_heap = alloc_reset_game_heap();
        g_game_submode = SMD_GAME_TOP;
    } else {
        s_game_heap = g_main_heap;
    }
    heap = s_game_heap;
    s_game_heap_free[heap] = heap_check(heap);
    print_clear();
    s_game_event_list = alloc_malloc(g_main_heap, EVENT_LIST_SIZE(GAME_EVENT_NUM), GAME_FILE, 6545);
    s_game_event_list2 = alloc_malloc(g_main_heap, EVENT_LIST_SIZE(GAME_EVENT2_NUM), GAME_FILE, 6546);
    s_game_event_list3 = alloc_malloc(g_main_heap, EVENT_LIST_SIZE(GAME_EVENT3_NUM), GAME_FILE, 6547);
    event_init(s_game_event_list3, GAME_EVENT3_NUM);
    event_init(s_game_event_list, GAME_EVENT_NUM);
    event_set_disabled_levels(0x2C0);
    event_init(s_game_event_list2, GAME_EVENT2_NUM);
    game_load_efcmdl();
    if (g_game_race_kind == GAME_RACE_KIND_CUP) {
        s_game_capture_size =
            (GXGetTexBufferSize(GAME_CAPTURE_WIDTH, GAME_CAPTURE_HEIGHT, GX_TF_I8, GX_FALSE, 0) + 31) & ~31u;
        s_game_capture_buf = alloc_malloc(g_main_heap, s_game_capture_size, GAME_FILE, 6564);
        DCInvalidateRange(s_game_capture_buf, s_game_capture_size);
    }
    heap = alloc_get_resident_heap();
    s_game_heap_free[heap] = heap_check(heap);
    event_set_list(s_game_event_list);
    sound_open();
    s_game_sound_init_event = event_add("sound_init", game_event_sound_init, g_sound_streams, 5);
    event_set_kill_func(s_game_sound_init_event, game_event_sound_kill);
    alloc_get_resident_heap();

    if (g_game_race_kind == GAME_RACE_KIND_STORY) {
        s_game_block_size = s_game_block_size_kind5[g_race_mode.kind] + GAME_BLOCK_SIZE;
    } else if (g_game_race_kind == GAME_RACE_KIND_VS) {
        s_game_block_size = GAME_BLOCK_SIZE_KIND0;
    } else {
        s_game_block_size = GAME_BLOCK_SIZE;
    }
    s_game_block_size += GAME_BLOCK_PORT_EXTRA; /* port: see GAME_BLOCK_PORT_EXTRA */
    s_game_block = alloc_calloc(g_main_heap, s_game_block_size, GAME_FILE, 6596);
    s_game_heap2 = heap_create_sub(s_game_block, (u8*)s_game_block + s_game_block_size);
    s_game_heap_free[s_game_heap2] = heap_check(s_game_heap2);

    if (g_game_submode == SMD_TITLE_OPERATION || g_game_submode == SMD_TITLE_CARD) {
        s_game_block2_size = GAME_BLOCK2_SIZE_OPERATION;
    } else if (g_game_submode == SMD_TITLE_RANKING) {
        s_game_block2_size = GAME_BLOCK2_SIZE_RANKING;
    } else if (g_game_race_kind == GAME_RACE_KIND_VS) {
        s_game_block2_size = GAME_BLOCK2_SIZE_KIND0;
    } else if (g_game_race_kind == GAME_RACE_KIND_TIME_ATTACK) {
        s_game_block2_size = GAME_BLOCK2_SIZE_KIND2;
    } else if (g_game_race_kind == GAME_RACE_KIND_STORY) {
        s_game_block2_size = s_game_block2_size_kind5[g_race_mode.kind] + GAME_BLOCK2_SIZE;
    } else {
        s_game_block2_size = GAME_BLOCK2_SIZE;
    }
    s_game_block2_size += GAME_BLOCK_PORT_EXTRA; /* port: see GAME_BLOCK_PORT_EXTRA */
    s_game_block2 = alloc_malloc(g_main_heap, s_game_block2_size, GAME_FILE, 6626);
    s_game_heap3 = heap_create_sub(s_game_block2, (u8*)s_game_block2 + s_game_block2_size);
    s_game_heap_free[s_game_heap3] = heap_check(s_game_heap3);

    prog_get_perspective(&s_game_fovy, &s_game_aspect, &s_game_near, &s_game_far);
    face_heap_create();
    heap = face_get_heap();
    s_game_heap_free[heap] = heap_check(heap);
    face_get_heap();
    if (g_game_mode == MD_REPLAY) {
        bitmap_load_ctgr(150);
    } else {
        bitmap_load_scene(g_game_mode);
    }

    s_game_count_up_event = -1;
    s_game_status_check_event = -1;
    s_game_race_over = 0;
    s_game_racers_set_up = 0;
    s_game_menu_item = -1;
    s_game_next_mode = -1;
    hud_reset();
    lc = (GameLcWork*)g_lc_work;
    s_game_gameover_started = 0;
    s_game_race_ending = 0;
    s_game_take_pad_kinds = 0;
    s_game_menu_fade = 0.0f;
    s_game_menu_confirm_fade = 0.0f;
    s_game_time_out_frames = 0;
    s_game_one_left_frames = 0;
    s_game_leave_hook_due = 0;
    s_game_menu_widget_cur = NULL;
    g_game_unlock_notice.ghost_unsavable = 0;
    s_game_unk_26C24 = 0;
    s_game_time_out_checks = 0;
    lc->goal_min = 0;
    lc->goal_sec = 0;
    lc->goal_msec = 0;
    s_game_gap_wait = 0;
    g_game_settings.frame_hook = NULL;
    g_game_settings.start_grid_hook = NULL;
    g_game_settings.race_start_hook = NULL;
    g_game_settings.countdown_hook = NULL;
    g_game_settings.racing_hook = NULL;
    g_game_settings.result_hook = NULL;
    g_game_settings.fail_result_hook = NULL;
    g_game_settings.leave_hook = NULL;
    g_game_settings.pause_hook = NULL;
    g_game_settings.race_end_hook = game_hook_check_race_end;
    g_game_settings.cup_race = 0;
    g_game_race_state = -1;
    g_game_settings.spare_machines = (u8)game_class_spare_machines(game_get_class());
    s_game_sub_done = 0;

    switch (g_game_race_kind) {
    case GAME_RACE_KIND_FREE_RUN:
        g_game_settings.flags |= GAME_SETTINGS_FLAGS_FREE_RUN;
        break;
    case GAME_RACE_KIND_SURVIVAL:
        g_game_settings.flags |= GAME_SETTINGS_FLAG_NO_GOAL;
        break;
    case GAME_RACE_KIND_CUP:
    case GAME_RACE_KIND_TIME_ATTACK:
        g_game_settings.flags |= GAME_SETTINGS_FLAG_REPLAY;
        break;
    }
    if (s_game_time_limit_set != 0) {
        g_game_settings.flags |= GAME_SETTINGS_FLAG_TIME_LIMIT;
    } else {
        g_game_settings.time_left = 0;
        g_game_settings.checkpoint_bonus[0] = 0;
        g_game_settings.checkpoint_bonus[1] = 0;
        g_game_settings.checkpoint_bonus[2] = 0;
        g_game_settings.checkpoint_bonus[3] = 0;
        g_game_settings.bonus_lap_decrease = 0;
    }
    if (g_game_settings.race_kind != GAME_RACE_KIND_VS || s_game_new_cup != 0) {
        game_reset_results();
    }
    s_game_new_cup = 1;
    g_game_settings.flags |= s_game_extra_flags;
    if (g_game_submode == SMD_TITLE_CARD) {
        g_game_settings.flags |= GAME_SETTINGS_FLAG_TITLE_CARD;
    }
    if ((g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY) && g_game_player_num != 0 &&
        g_game_race_kind != GAME_RACE_KIND_STORY) {
        /* console: the call passes g_game_player_num and g_game_player_pads, which main_rel 0xF2780 does not
         * read */
        replay_init();
        if (g_game_mode == MD_REPLAY || g_game_submode == SMD_TITLE_OPERATION) {
            replay_set_mode(REPLAY_MODE_PLAY);
            g_game_replay_start_func();
        } else {
            replay_set_mode(REPLAY_MODE_RECORD);
        }
    }
    avfile_change_dir("game");
    avfile_change_dir("..");
    if (s_game_sub_main_heap == 0) {
        g_game_settings.flags |= GAME_SETTINGS_FLAG_OWN_SCENE;
    }
    g_game_settings.flags &= s_game_flags_mask;
    game_setup_racers();
    if (g_game_settings.players == 0 || g_game_race_kind != GAME_RACE_KIND_CUP) {
        game_setup_course();
        if (g_game_settings.flags & (GAME_SETTINGS_FLAG_NO_COURSE_VIEW | GAME_SETTINGS_FLAG_NO_COUNTDOWN)) {
            s_game_state = SMD_GAME_RACE_START;
        } else {
            s_game_state = SMD_GAME_COURSE_VIEW;
        }
    } else {
        s_game_state = SMD_GAME_COURSE_INTRO;
        s_game_go_settings = 1;
    }
    ghost_race_init(s_game_event_list, s_game_event_list2, g_game_race_kind, g_game_settings.course);
    if (g_game_race_kind == GAME_RACE_KIND_STORY) {
        game_get_sub_heap();
    }
    game_clear_captures();
    event_set_list(s_game_event_list3);
    event_add("time_count_dec", game_event_time_count_dec, &s_game_time_count, 2);
}

/* Sets a player's custom machine for the race (the sel module copies the machine chosen). */
/* @orig main_rel 0x00036A94 */
void game_set_custom_machine(u8 player, const CustomMachine* machine) {
    /* port: mem_copy_fast of sizeof(CustomMachine) (0x81C0 bytes on the console) */
    g_game_custom_machines[player] = *machine;
}

/* The custom machines of the players (GAME_CUSTOM_MACHINE_NUM). */
/* @orig main_rel 0x00036AD0 */
CustomMachine* game_get_custom_machines(void) { return g_game_custom_machines; }

/* Clears the custom machines of the players (the winning module at its start). */
/* @orig main_rel 0x00036ADC */
void game_clear_custom_machines(void) { mem_set_fast(g_game_custom_machines, 0, sizeof(g_game_custom_machines)); }

/* One frame of the race scene (MD_GAME update): the race hooks, the pause menu, leaving the scene once
 * the fade-out after the race has ended, and the race states (SMD_GAME_*). */
/* @orig main_rel 0x00036B10 */
void game_update(void) {
    s32 i;
    s32 can_pause;
    u32 menu;

    s_game_menu_hold = 0;
    s_game_menu_updated = 0;
    if (game_run_hook(g_game_settings.frame_hook) & GAME_HOOK_SKIP) {
        return;
    }

    if (s_game_menu_item != -1) {
        /* the pause menu is open */
        if (game_run_hook(g_game_settings.pause_hook) & GAME_HOOK_SKIP) {
            return;
        }
        if (ghost_is_saving() != 0 || rep_memcard_is_busy() != 0) {
            if (g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY_PLAYBACK) {
                if (s_game_menu_save_paused == 0) {
                    if (g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY) {
                        replay_pause();
                    }
                    s_game_menu_save_paused = 1;
                }
                s_game_menu_hold = 1;
            }
        } else if (s_game_menu_save_paused != 0) {
            if (g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY) {
                replay_resume();
            }
            s_game_menu_save_paused = 0;
            s_game_menu_hold = 1;
        } else if (g_game_hook_stopped == 0) {
            game_menu_handle();
        } else if (g_game_settings.flags & GAME_SETTINGS_FLAG_PAUSED) {
            s_game_menu_hold = 1;
        }
    } else {
        /* START opens the pause menu during the race */
        if (g_game_race_state >= SMD_GAME_RACE_RESULT) {
            can_pause = 0;
        } else if (g_game_race_state < SMD_GAME_RACE_START) {
            can_pause = 0;
        } else if (g_game_leaving != 0 || s_game_race_ending != 0) {
            can_pause = 0;
        } else if (s_game_menu_fade > 0.0f) {
            can_pause = 0;
        } else if (ghost_is_saving() != 0 || rep_memcard_is_busy() != 0) {
            can_pause = 0;
        } else if (g_game_settings.flags & GAME_SETTINGS_FLAG_NO_PAUSE) {
            can_pause = 0;
        } else if ((g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY_PLAYBACK) &&
                   g_game_race_state <= SMD_GAME_RACE_START) {
            can_pause = 0;
        } else if (game_start_pressed() != 0) {
            can_pause = 1;
        } else if ((g_game_settings.flags & GAME_SETTINGS_FLAG_A_PAUSES) && game_a_pressed() != 0) {
            can_pause = 1;
        } else {
            can_pause = 0;
        }
        if (can_pause) {
            menu = 0x2029;
            if (g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY_PLAYBACK) {
                switch (g_game_settings.race_kind) {
                case GAME_RACE_KIND_CUP:
                    if (g_game_settings.flags & GAME_SETTINGS_FLAG_RECORD) {
                        if (g_game_settings.cup_race < 4) {
                            menu |= 0x4;
                        } else {
                            menu |= 0x2;
                            menu &= ~0x2000u;
                        }
                        menu &= ~0x28u;
                    }
                    break;
                default:
                    if (g_game_settings.race_kind == GAME_RACE_KIND_TIME_ATTACK) {
                        menu |= 0x200;
                    }
                    menu |= 0x40;
                    break;
                }
                if (g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY) {
                    menu |= 0x180;
                }
                s_game_menu_rect[0] = 620.0f - s_game_replay_menu_width * 0.5f;
                s_game_menu_rect[1] = 450.0f - s_game_replay_menu_height;
            }
            if (g_game_settings.race_kind == GAME_RACE_KIND_STORY) {
                menu = (menu & ~0x180u) | 0x10;
            } else if (g_game_settings.race_kind != GAME_RACE_KIND_CUP) {
                menu |= 0x40;
            }
            if (game_menu_open(menu, 0) != 0) {
                if (!(g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY_PLAYBACK)) {
                    s_game_race_over = 1;
                    if (g_game_settings.players != 0) {
                        for (i = 0; i < g_game_settings.players; i++) {
                            if (g_pad_buttons[g_game_player_pads[i]].pressed & PAD_BUTTON_START) {
                                s_game_pause_port = g_game_player_pads[i];
                                break;
                            }
                        }
                    } else if (g_pad_buttons[0].pressed & PAD_BUTTON_START) {
                        s_game_pause_port = 0;
                    } else if (g_pad_buttons[1].pressed & PAD_BUTTON_START) {
                        s_game_pause_port = 1;
                    } else if (g_pad_buttons[2].pressed & PAD_BUTTON_START) {
                        s_game_pause_port = 2;
                    } else if (g_pad_buttons[3].pressed & PAD_BUTTON_START) {
                        s_game_pause_port = 3;
                    }
                    if (g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY) {
                        replay_pause();
                    }
                    s_game_menu_hold = 1;
                    g_game_settings.flags |= GAME_SETTINGS_FLAG_PAUSED;
                    sound_race_se_stop();
                }
                if (g_game_settings.flags & GAME_SETTINGS_FLAG_OWN_SCENE) {
                    sound_se_play_unmuted(0xA9011200);
                }
            }
        }
    }

    /* leave the race once its fade-out has ended */
    if ((s_game_next_mode != -1 && fade_is_active() == 0) || s_game_end_now_due != 0) {
        if (s_game_leave_hook_due != 0) {
            if (game_run_hook(g_game_settings.leave_hook) & GAME_HOOK_SKIP) {
                return;
            }
            s_game_leave_hook_due = 0;
        }
        mode_set_draw_early(0);
        s_game_sub_done = 1;
        if (s_game_sub_main_heap == 0) {
            g_game_next_mode = s_game_next_mode;
        }
    }

    if (s_game_menu_hold != 0) {
        return;
    }
    if (s_game_gap_timer != 0) {
        return;
    }
    if (g_game_settings.flags & GAME_SETTINGS_FLAG_NO_DRAW) {
        return;
    }
    /* port: the original tests g_pad_buttons_all.held & 0x400 here without using the result */
    if (s_game_state != -1) {
        if (s_game_state == SMD_GAME_TOP) {
            if (g_game_settings.flags & (GAME_SETTINGS_FLAG_NO_COURSE_VIEW | GAME_SETTINGS_FLAG_NO_COUNTDOWN)) {
                s_game_state = SMD_GAME_RACE_START;
            } else {
                s_game_state = SMD_GAME_COURSE_VIEW;
            }
        }
        if (g_game_race_state != -1) {
            s_game_states[g_game_race_state - SMD_GAME_TOP].exit();
        }
        s_game_prev_state = g_game_race_state;
        g_game_race_state = s_game_state;
        s_game_states[g_game_race_state - SMD_GAME_TOP].init();
        s_game_state = -1;
        s_game_state_frame = 0;
    }
    s_game_states[g_game_race_state - SMD_GAME_TOP].update();
    s_game_state_frame++;
}

/* Draws a frame of the race scene (MD_GAME draw): runs the event lists (the race only while it is not over; the
 * frames a replay has to catch up), counts the race clock (GameSettings.race_clock) or the paused time, draws each
 * view, and the blinking "REPLAY" letters while a replay is played back. */
/* @orig main_rel 0x00037AA8 */
void game_draw(void) {
    FontSprite sprite;
    OSTime now;
    s32 over;
    u32 filter;
    u32 view_num;
    u32 i;
    s32 phase;
    s32 offset;
    f32 wave;

    over = game_is_race_over();
    event_set_list(s_game_event_list3);
    event_run();
    now = OSGetTime();
    if (over == 0) {
        event_set_list(s_game_event_list);
        event_run();
        if ((g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY) && g_replay_pad_work.extra_frames != 0) {
            /* frames the replay has to catch up */
            filter = event_get_group_filter();
            event_set_group_filter(1);
            print_disable();
            while (g_replay_pad_work.extra_frames != 0) {
                pad_update();
                event_set_list(s_game_event_list);
                event_run();
                g_replay_pad_work.extra_frames--;
            }
            print_enable();
            event_set_group_filter(filter);
        }
        if (g_game_race_state >= SMD_GAME_RACE && g_game_settings.race_clock < CAR_TIME_FRAMES_MAX) {
            g_game_settings.race_clock++;
        }
    } else {
        rumble_stop_all();
        g_game_settings.pause_time += now - g_game_settings.draw_time;
    }
    g_game_settings.draw_time = now;
    debug_set_event_flag();
    event_set_list(s_game_event_list2);
    if (car_get_debug_keys() != 0) {
        get_line_record(car_get(0));
    }
    if (camera_get_state_mode() != 0) {
        camera_state_update();
    }
    view_num = camera_get_view_num();
    for (i = 0; i < view_num; i++) {
        camera_set_view((u8)i);
        bg_call_hook();
        if (s_game_sub_main_heap == 0) {
            hud_draw_view();
        }
        event_run();
        camera_reset_viewport((u8)i);
    }

    /* "REPLAY" while a replay is played back */
    if ((g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY) && g_game_race_state < SMD_GAME_RACE_RESULT &&
        (g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY_PLAYBACK) && g_game_mode != MD_REPLAY &&
        g_game_mode != MD_TITLE) {
        sprite = g_font_sprite_default;
        if (bitmap_is_loaded(0x94)) {
            sprite.id = BITMAP_ID(0x94, 0x2A);
        } else if (bitmap_is_loaded(0x97)) {
            sprite.id = BITMAP_ID(0x97, 0x22);
        } else {
            goto done;
        }
        sprite.y = 470.0f;
        sprite.scale_x = 0.0625f;
        sprite.flags = 0xD; /* x anchored at the left edge, y at the bottom */
        phase = (s32)((g_frame_counter % 60) * 0x444);
        offset = 0;
        for (i = 0; i < 16; i++) {
            wave = 1.0f + mathutil_sin((s16)(phase - offset));
            sprite.color_add.r = (u8)(s32)(127.0f * (0.5f * wave));
            sprite.color_add.b = (u8)(s32)(127.0f * (0.25f * wave));
            sprite.x = 14.0f + 10.0f * (f32)i;
            sprite.u0 = sprite.scale_x * (f32)i;
            sprite.u1 = sprite.scale_x * (f32)(i + 1);
            sprite_put(&sprite);
            offset += 0x800;
        }
    }
done:
    hud_draw_screen();
}

/* Tears the race scene down (MD_GAME exit; game_sub_update after the race of a menu module, the title and winning
 * modules): the race state, the exit hooks, the machines, cameras, lights, effects, heaps and event lists of
 * game_init, the replay, and restores the perspective. */
/* @orig main_rel 0x00037E98 */
void game_exit(void) {
    s32 prev;

    /* Nothing to tear down if no race is active. */
    if (s_game_race_active == 0) {
        return;
    }
    /* Machines the debug keys gave to the computer go back to their players. */
    event_set_list(s_game_event_list);
    car_debug_return_players();
    /* Time Attack also kills its status-check event. */
    if (g_game_settings.race_kind == GAME_RACE_KIND_TIME_ATTACK) {
        event_set_list(s_game_event_list3);
        event_kill(s_game_status_check_event);
    }
    /* The exit function of the current race state. */
    if (g_game_race_state != -1) {
        s_game_states[g_game_race_state - SMD_GAME_TOP].exit();
    }
    /* The exit function of game_sub_start (s_game_sub_exit_func). */
    if (s_game_sub_exit_func != NULL) {
        s_game_sub_exit_func(&g_game_settings);
    }
    fade_set_color(&(GXColor){0x00, 0x00, 0x00, 0x00});
    /* Run the race's leave hook. */
    if (g_game_settings.leave_hook != NULL) {
        g_game_settings.leave_hook(&g_game_settings);
    }
    ghost_race_exit();
    if (s_game_racers_set_up != 0) {
        if (g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY) {
            replay_pause();
        }
        /* The wide-screen field of view back to normal, rumble off, the cameras destroyed, the light buffer freed. */
        camera_set_wide_fov_mode(0);
        rumble_disable();
        camera_destroy();
        alloc_free(g_main_heap, s_game_light_buf, GAME_FILE, 6148);
        s_game_light_buf = NULL;
        /* Kill the Face events and exit the face scene. */
        if (s_game_face_active != 0) {
            event_set_list(s_game_event_list);
            if (s_game_face_event != -1) {
                event_kill(s_game_face_event);
                s_game_face_event = -1;
            }
            event_set_list(s_game_event_list2);
            if (s_game_face_disp_event != -1) {
                event_kill(s_game_face_disp_event);
                s_game_face_disp_event = -1;
            }
            face_exit();
            s_game_face_active = 0;
        }
        /* The machines and burners are destroyed with s_game_heap3 current; the heap, its block and the effects are
         * freed. */
        prev = heap_set_current(s_game_heap3);
        cars_destroy();
        burner_exit();
        heap_set_current(prev);
        heap_destroy(s_game_heap3);
        alloc_free(g_main_heap, s_game_block2, GAME_FILE, 5986);
        effect_free();
        /* The custom machines are cleared, except in the title and replay modes and before the winning scene. */
        if (g_game_mode != MD_TITLE && g_game_mode != MD_REPLAY && !(g_game_settings.flags & GAME_SETTINGS_FLAG_WINNING)) {
            mem_set_fast(g_game_custom_machines, 0, sizeof(g_game_custom_machines));
        }
    }
    /* rep_memcard.c and the computer drivers. */
    rep_memcard_exit();
    enemy_ctrl_free();
    event_set_list(s_game_event_list);
    if (s_game_enemy_event != 0) {
        event_kill(s_game_enemy_event);
        s_game_enemy_event = 0;
    }
    event_set_list(s_game_event_list2);
    if (s_game_unk_3C18 != 0) {
        event_kill(s_game_unk_3C18);
        s_game_unk_3C18 = 0;
    }
    enemy_ctrl_set_active(0);
    /* The stage is freed with s_game_heap2 current. */
    prev = heap_set_current(s_game_heap2);
    stage_free();
    heap_set_current(prev);
    /* The extra race models and the physics objects. */
    game_free_extra_gma(GAME_EXTRA_GMA_RACE);
    phys_free();
    /* Clear every event in the three lists. */
    event_set_list(s_game_event_list2);
    event_kill_all();
    event_set_list(s_game_event_list);
    event_kill_all();
    event_set_list(s_game_event_list3);
    event_kill_all();
    alloc_free(g_main_heap, s_game_event_list3, GAME_FILE, 7345);
    alloc_free(g_main_heap, s_game_event_list, GAME_FILE, 7346);
    alloc_free(g_main_heap, s_game_event_list2, GAME_FILE, 7347);
    /* A race recorded as a replay: the replay ends. */
    if (g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY) {
        replay_exit();
        g_game_settings.flags &= ~GAME_SETTINGS_FLAG_REPLAY;
    }
    sound_close();
    avdisp_enable_spec_attn(0);
    screfc_end_all();
    /* The bitmaps: category 150 in the replay mode, else bitmap heap 1 and its categories. */
    if (g_game_mode == MD_REPLAY) {
        bitmap_unload_ctgr(150);
    } else {
        bitmap_unload_heap_ctgrs(1);
        bitmap_heap_destroy(1);
    }
    /* Free sprite objects and restore the perspective. */
    sprite_obj_free_all();
    prog_set_perspective(s_game_fovy, s_game_aspect, s_game_near, s_game_far);
    /* The capture buffer, if there is one. */
    if (s_game_capture_buf != NULL) {
        alloc_free(g_main_heap, s_game_capture_buf, GAME_FILE, 7380);
        s_game_capture_buf = NULL;
    }
    /* The effect models, then s_game_heap2 and its block. */
    game_free_efcmdl();
    heap_destroy(s_game_heap2);
    alloc_free(g_main_heap, s_game_block, GAME_FILE, 7392);
    /* The face heap; unless the race used the main heap (game_sub_start), the winning scene is prepared
     * (game_prepare_winning(0)). */
    face_heap_destroy();
    if (s_game_sub_main_heap == 0) {
        game_prepare_winning(0);
    }
    /* The functions and flags of game_sub_start are cleared; no race is set up any more. */
    s_game_countdown = 0;
    game_add_extra_flags(0);
    game_remove_extra_flags(0);
    s_game_sub_func = NULL;
    s_game_sub_exit_func = NULL;
    s_game_sub_main_heap = 0;
    s_game_race_active = 0;
    /* With GAME_SETTINGS_FLAG_WINNING the winning scene follows (SMD_WIN_WINNING). */
    ranking_exit();
    if (g_game_settings.flags & GAME_SETTINGS_FLAG_WINNING) {
        g_game_next_submode = SMD_WIN_WINNING;
    }
}

/* The "StoryGhostStartDisp" event of the race start: the story ghost at the start (ghost.c).
 * port: the original adds ghost_story_draw (main_rel 0xF23E8) itself as the event function; an event function takes
 * the event's argument (NULL here), so this wrapper calls it (a function pointer cast would be undefined behaviour). */
static void game_event_story_ghost_draw(void* arg) {
    (void)arg;
    ghost_story_draw();
}

/* Leaves the course when it is done with (s_game_go_next / s_game_go_settings): stores the placings of the race into
 * the cup results and frees the course (the computer drivers, the stage, the race models, the physics objects and
 * the course events of game_setup_course); counts the race of the cup. Inlined in the race_start and race exits. */
static inline void game_leave_course(void) {
    s32 prev;
    s32 i;

    if (s_game_go_next != 0) {
        s_game_go_settings = 1;
    }
    if (s_game_go_settings != 0) {
        for (i = 0; i < g_game_settings.racers; i++) {
            g_game_settings.results[i].placing[g_game_settings.cup_race] = s_game_race_placing[i];
            g_game_settings.results[i].destroyed[g_game_settings.cup_race] = s_game_race_destroyed[i];
        }
        g_game_settings.target_time = 0;
        g_game_settings.booster_points_from = 0;
        g_game_settings.booster_points_step = 0;
        g_game_settings.points_bonus = 0;
        g_game_settings.speed_points_base = 1500;
        rep_memcard_exit();
        enemy_ctrl_free();
        event_set_list(s_game_event_list);
        if (s_game_enemy_event != 0) {
            event_kill(s_game_enemy_event);
            s_game_enemy_event = 0;
        }
        event_set_list(s_game_event_list2);
        if (s_game_unk_3C18 != 0) {
            event_kill(s_game_unk_3C18);
            s_game_unk_3C18 = 0;
        }
        enemy_ctrl_set_active(0);
        prev = heap_set_current(s_game_heap2);
        stage_free();
        heap_set_current(prev);
        game_free_extra_gma(GAME_EXTRA_GMA_RACE);
        phys_free();
        event_set_list(s_game_event_list);
        event_kill(s_game_ev_stage_calc);
        event_kill(s_game_ev_bg_calc);
        event_kill(s_game_ev_phys_calc);
        event_set_list(s_game_event_list2);
        event_kill(s_game_ev_game_light);
        event_kill(s_game_ev_game_light2);
        event_kill(s_game_ev_car_light);
        event_kill(s_game_ev_fog);
        event_kill(s_game_ev_stage_disp);
        event_kill(s_game_ev_bg_disp);
        event_kill(s_game_ev_phys_disp);
        event_kill(s_game_ev_phys_post_disp);
        event_kill(s_game_ev_phys_shadow);
        event_kill(s_game_ev_arrow);
    }
    if (s_game_go_next != 0) {
        g_game_settings.cup_race++;
    }
}

/* What the inits of the menu race states "course_intro" and "customize" reset (inlined in both): the effects,
 * flashes and burners, s_game_state_timer, the events below the top levels (the race's lists), the computer drivers,
 * the pause menu, the replay restart and the race flags of the last race; in a Grand Prix the camera follows the
 * first machine only (Car.camera_index). */
static inline void game_menu_state_reset(void) {
    s16 i;

    effect_reset();
    car_flash_timers_clear();
    burner_reset_all();
    s_game_state_timer = 0;
    event_set_list(s_game_event_list);
    event_set_disabled_levels(0xBFFFFFFEu);
    event_set_list(s_game_event_list2);
    event_set_disabled_levels(0xBFFFFFF6u);
    hud_hide_all();
    g_game_settings.flags &= ~(GAME_SETTINGS_FLAG_REPLAY_PLAYBACK | GAME_SETTINGS_FLAG_RECORD | 0x2000u |
                               GAME_SETTINGS_FLAG_RACE_RUNNING);
    s_game_menu_item = -1;
    s_game_restart_replay = 0;
    s_game_race_over = 0;
    g_game_settings.flags &= ~(GAME_SETTINGS_FLAG_ALL_OUT | GAME_SETTINGS_FLAG_RACE_RUNNING | 0x80u |
                               GAME_SETTINGS_FLAG_NO_CARS | GAME_SETTINGS_FLAG_NO_DRAW | GAME_SETTINGS_FLAG_PAUSED);
    if (g_game_settings.race_kind == GAME_RACE_KIND_CUP) {
        car_get(0)->camera_index = 0;
        for (i = 1; i < (s8)car_get_num(); i++) {
            car_get(i)->camera_index = -1;
        }
    }
}

/* Race state "course_intro" (SMD_GAME_COURSE_INTRO), init: the course of the race (game_get_course), fades in,
 * resets the effects, flashes and burners, stops the events below the top levels, clears the pause / replay /
 * race flags, gives the first machine of a Grand Prix the camera (Car.camera_index), shows the course overview camera,
 * restarts the loads and loads the textures of the intro (0x9A, 0x9B with one player else 0x9D, 0xA1 and the
 * course's, game_get_venue_ctgr) and the "init/sel" models into the race heap, starts the course's mini stage, requests
 * the players' machines and plays the music 0x2D. */
/* @orig main_rel 0x000382C4 */
void game_course_intro_init(void) {
    s32 prev;

    print_clear();
    g_game_settings.course = game_get_course();
    screen2d_set_fade_alpha(0.0f);
    fade_start(1, 30, s_game_event_list3);
    game_menu_state_reset();
    camera_set_type(CAMERA_TYPE_FIX, 0);
    game_wait_loading();
    load_free_all();
    load_request_aram_reset();
    bitmap_prefetch_ctgr(0x9A);
    bitmap_prefetch_ctgr(0x9B);
    bitmap_prefetch_ctgr(0xA1);
    game_request_extra_gma(GAME_EXTRA_GMA_SEL);
    game_wait_loading();
    prev = heap_set_current(s_game_heap2);
    bitmap_load_ctgr(0x9A);
    if (g_game_settings.players == 1) {
        bitmap_load_ctgr(0x9B);
    } else {
        bitmap_load_ctgr(0x9D);
    }
    bitmap_load_ctgr(0xA1);
    bitmap_load_ctgr(game_get_venue_ctgr(g_game_settings.course));
    game_load_extra_gma(GAME_EXTRA_GMA_SEL);
    sel_mini_stage_start(s_game_event_list2, &s_game_mini_stage_event, 7, &g_game_settings.course);
    heap_set_current(prev);
    bitmap_pool_open_heap(2, 0, 1);
    event_set_disabled_levels(0xFFFFFF77u);
    game_request_player_machines();
    sound_bgm_play(g_sound_streams->adxt[0], 0x2D);
    sound_race_se_stop();
    g_sel_bgm_alt_a = 0;
    g_sel_bgm_alt_b = 0;
}

/* Race state "course_intro", update: the course's mini stage and its alternative music (Z); once the fade-in has
 * ended, A (game_a_pressed) plays the decide sound and, once nothing loads any more, fades out; after the fade-out
 * goes to "customize". */
/* @orig main_rel 0x000384E8 */
void game_course_intro_update(void) {
    sel_mini_stage_nop();
    if (fade_is_active() != 0) {
        return;
    }
    sel_update_bgm_alt(g_game_settings.course);
    if (s_game_state_timer == 2) {
        if (load_is_loading() == 0) {
            fade_start(0, 30, s_game_event_list3);
            s_game_state_timer = 1;
        }
    } else if (s_game_state_timer != 0) {
        s_game_state = SMD_GAME_CUSTOMIZE;
    } else if (game_a_pressed() != 0) {
        sound_se_play(0xA9010100u);
        s_game_state_timer = 2;
    }
}

/* Race state "course_intro", exit: frees what the init loaded (the bitmap pool, the mini stage, the "init/sel"
 * models, the textures), waits for the loads; in a Grand Prix sets s_game_cup_intro_ended. */
/* @orig main_rel 0x000385A4 */
void game_course_intro_exit(void) {
    s32 prev;

    print_clear();
    bitmap_pool_close(2);
    prev = heap_set_current(s_game_heap2);
    sel_mini_stage_stop(s_game_event_list2, &s_game_mini_stage_event);
    game_free_extra_gma(GAME_EXTRA_GMA_SEL);
    bitmap_unload_ctgr(0xA1);
    bitmap_unload_ctgr(game_get_venue_ctgr(g_game_settings.course));
    if (g_game_settings.players == 1) {
        bitmap_unload_ctgr(0x9B);
    } else {
        bitmap_unload_ctgr(0x9D);
    }
    bitmap_unload_ctgr(0x9A);
    heap_set_current(prev);
    game_wait_loading();
    if (g_game_race_kind == GAME_RACE_KIND_CUP) {
        s_game_cup_intro_ended = 1;
    }
}

/* 0xE40: SelMachineSetup.gma_mask of the settings screen by the number of players (GameSettings.players). */
static const u32 s_game_setup_masks[5] = {0x40000000u, 0x40000000u, 0x40000000u, 0x20000000u, 0x20000000u};

/* Race state "customize" (SMD_GAME_CUSTOMIZE: the machine settings before a race), init: fades in and sets up the
 * settings screen of the sel module (s_game_setup with its waits, pilots, machine models and part displays; the
 * players' machine models are copied in with the colour each player saved last, or the one shown), loads its
 * textures (0x9A, 0x9B with one player else 0x9D) and the "init/sel" models into the race heap; after a course
 * intro of a Grand Prix (s_game_cup_intro_ended) requests the course's stage and background files for good; resets the
 * race state (game_menu_state_reset) and takes GAME_SETTINGS_FLAG_OWN_SCENE away until the exit. */
/* @orig main_rel 0x0003867C */
void game_customize_init(void) {
    RaceSetupPlayer saved[PAD_MAX_CONTROLLERS];
    struct SelMachineModel* model;
    s32 prev;
    s16 i;
    s16 j;
    s8 one_player;

    one_player = (s8)(g_game_settings.players == 1);
    camera_set_type(CAMERA_TYPE_FIX, 0);
    game_wait_loading();
    bitmap_unload_heap_ctgrs(1);
    print_clear();
    fade_start(1, 30, s_game_event_list3);
    s_game_setup.waits = s_game_setup_waits;
    s_game_setup.cars = s_game_setup_cars;
    s_game_setup.robs = s_game_setup_robs;
    mem_set_fast(s_game_setup_models, 0, sizeof(s_game_setup_models));
    mem_set_fast(s_game_setup_disp, 0, sizeof(s_game_setup_disp));
    for (i = 0; i < SEL_MACHINE_NUM; i++) {
        s_game_setup_models[i].archive = -1;
        s_game_setup_models[i].machine = -1;
    }
    s_game_setup.models = s_game_setup_models;
    s_game_setup.disp_shift = (s16)(one_player == 0);
    s_game_setup.model_shift = (s16)(one_player != 0 ? 0 : 4);
    s_game_setup.gma_mask = s_game_setup_masks[g_game_settings.players];
    s_game_setup.views = s_game_setup_views;
    s_game_setup.views2 = s_game_setup_views2;
    s_game_setup.car_task_priority = 30;
    s_game_setup.disp_task_priority = 30;
    s_game_setup.disp = s_game_setup_disp;
    s_game_setup.color_mask = 0xF0000000u;
    s_game_setup.load_from_archives = 1;
    s_game_setup.unk_60 = 1;
    sel_set_custom_machines(g_game_custom_machines);
    sel_clear_stamps();
    mem_copy_fast(saved, memcard_save_header()->players, sizeof(saved));
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        model = car_model_find_player((s8)i);
        sel_wait_clear(&s_game_setup.waits[i]);
        if (model == NULL) {
            continue;
        }
        if (model->machine == saved[i].machine && g_game_mode != MD_STORY) {
            g_race_setup.players[i].color_bit = saved[i].color_bit;
        } else {
            g_race_setup.players[i].color_bit = (u8)(1 << (model->color % 4));
        }
        if (!(model->flags & SEL_MACHINE_MODEL_FLAG_PARTS)) {
            if (model->archive != -1) {
                car_model_change_color(model, model->color, s_game_setup.model_shift);
            }
            /* port: mem_copy_fast of the 0x440-byte console record */
            s_game_setup_models[model->machine] = *model;
        } else {
            for (j = 0; j < 8; j++) {
                if (g_race_setup.players[i].color_bit & (1 << j)) {
                    break;
                }
            }
            sel_apply_part_colors(i, j);
            /* port: mem_copy_fast of the 0xA20-byte console record */
            s_game_setup_disp[i] = *model->custom;
        }
    }
    prev = heap_set_current(s_game_heap2);
    sel_machine_setup_init(&s_game_setup, s_game_event_list, s_game_event_list2, s_game_setup_car_tasks,
                           s_game_setup_rob_tasks, &s_game_setup_disp_task);
    bitmap_load_ctgr(0x9A);
    if (one_player != 0) {
        bitmap_load_ctgr(0x9B);
    } else {
        bitmap_load_ctgr(0x9D);
    }
    game_load_extra_gma(GAME_EXTRA_GMA_SEL);
    heap_set_current(prev);
    bitmap_pool_open_heap(2, 0, 1);
    game_wait_loading();
    if (s_game_cup_intro_ended != 0) {
        load_request_call(game_load_call_mark_aram, &g_game_aram_marks[0]);
        load_set_permanent_mode(TRUE);
        stage_request_files(g_game_settings.course, TRUE);
        bg_request_files(g_game_settings.course, TRUE);
        load_request_call(game_load_call_mark_aram, &g_game_aram_marks[1]);
        load_set_permanent_mode(FALSE);
        s_game_cup_intro_ended = 0;
    }
    game_menu_state_reset();
    if (g_game_settings.flags & GAME_SETTINGS_FLAG_OWN_SCENE) {
        g_game_settings.flags &= ~GAME_SETTINGS_FLAG_OWN_SCENE;
        s_game_own_scene_taken = 1;
    } else {
        s_game_own_scene_taken = 0;
    }
}

/* Race state "customize", update: once the fade-in has ended runs the players' waits and the settings screen; once
 * it is done (1) fades out (music and sounds too) and prefetches the textures 0x94; after the fade-out goes to the
 * race start (game_start_state), or back to "course_intro" when the screen was left backwards
 * (s_game_state_timer -1). */
/* @orig main_rel 0x00038BBC */
void game_customize_update(void) {
    s16 ret;
    s16 i;

    if (fade_is_active() != 0) {
        return;
    }
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        sel_wait_update(&s_game_setup.waits[i]);
    }
    ret = (s16)sel_machine_setup_update(&s_game_setup, s_game_event_list, s_game_event_list2, s_game_setup_car_tasks,
                                        s_game_setup_rob_tasks, &s_game_setup_disp_task, 0);
    if (fade_is_active() == 0) {
        if (s_game_state_timer == 1) {
            game_wait_loading();
            s_game_state = game_start_state();
        } else if (s_game_state_timer == -1) {
            game_wait_loading();
            s_game_state = SMD_GAME_COURSE_INTRO;
        }
    }
    if (ret == 1 && s_game_state_timer == 0) {
        s_game_state_timer = 1;
        fade_start(0, 30, s_game_event_list3);
        g_sound_bgm_flags |= SOUND_BGM_FADE_OUT_0 | SOUND_BGM_FADE_OUT_1 | SOUND_SE_FADE_OUT;
        bitmap_prefetch_ctgr(0x94);
    }
}

/* Race state "customize", exit: stores the balance sliders of the players (their recorded machines' or
 * s_game_racer_slider; a time attack also in player 1's result), binds the colour textures of the machine models
 * chosen, ends the settings screen, applies each player's colour choice to his machine model and pilot
 * (s_game_racer_color_bit), frees the screen's textures and models; after "Settings" of the pause menu sets the
 * course up again (game_setup_course); when the race had already started it starts again from "race_start". */
/* @orig main_rel 0x00038CF4 */
void game_customize_exit(void) {
    struct SelMachineModel* model;
    Gma* gma;
    u32 no_course_view;
    s32 prev;
    s16 i;
    s16 j;
    u8 bit;
    s8 one_player;

    /* With several players the colour bits are shifted to the second colour sets (bits 4..7) below. */
    one_player = (s8)(g_game_settings.players == 1);
    for (i = 0; i < g_game_settings.players; i++) {
        if (s_game_racer_records[i] == NULL) {
            s_game_racer_slider[i] = g_race_setup.slider[i];
        } else {
            s_game_racer_records[i]->slider = g_race_setup.slider[i];
        }
    }
    if (g_game_settings.race_kind == GAME_RACE_KIND_TIME_ATTACK) {
        if (s_game_racer_records[0] == NULL) {
            g_game_settings.results[0].slider = (u8)s_game_racer_slider[0];
        } else {
            g_game_settings.results[0].slider = s_game_racer_records[0]->slider;
        }
    }
    /* The models without custom parts get the textures of their chosen colour. */
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        model = car_model_find_player((s8)i);
        if (model == NULL || (model->flags & SEL_MACHINE_MODEL_FLAG_PARTS)) {
            continue;
        }
        s_game_setup_models[model->machine].color = model->color;
        for (j = 0; j < SEL_MACHINE_GMA_NUM; j++) {
            gma = model->gmas[j].gma;
            if (gma != NULL) {
                avload_gma_init_textures(gma, model->tex[model->color % 4]);
                car_gma_bind_common_tex(gma);
            }
        }
    }
    /* The settings screen ends (with s_game_heap2 current). */
    prev = heap_set_current(s_game_heap2);
    sel_machine_setup_exit(&s_game_setup, s_game_event_list, s_game_event_list2, s_game_setup_car_tasks,
                           s_game_setup_rob_tasks, &s_game_setup_disp_task);
    heap_set_current(prev);
    /* Apply each player's colour choice to his machine model and pilot. */
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        model = car_model_find_player((s8)i);
        if (model == NULL) {
            continue;
        }
        bit = (u8)(1 << model->color);
        if (g_race_setup.players[i].color_bit != bit) {
            if (model->flags & SEL_MACHINE_MODEL_FLAG_PARTS) {
                for (j = 0; j < 8; j++) {
                    if ((1 << j) == g_race_setup.players[i].color_bit) {
                        break;
                    }
                }
                model->color = j;
            } else {
                car_model_change_color_bits(model, bit,
                                            (u8)(g_race_setup.players[i].color_bit << (one_player != 0 ? 0 : 4)));
            }
        }
        for (j = 0; j < 32; j++) {
            if ((1 << j) == g_race_setup.players[i].color_bit) {
                break;
            }
        }
        driver_load_color(model, j);
        s_game_racer_color_bit[i] = (u8)(1 << model->color);
    }
    /* Free the settings screen's textures and models. */
    bitmap_pool_close(2);
    bitmap_unload_ctgr(0xA1);
    prev = heap_set_current(s_game_heap2);
    game_free_extra_gma(GAME_EXTRA_GMA_SEL);
    if (one_player != 0) {
        bitmap_unload_ctgr(0x9B);
    } else {
        bitmap_unload_ctgr(0x9D);
    }
    bitmap_unload_ctgr(0x9A);
    heap_set_current(prev);
    print_clear();
    /* After "Settings" of the pause menu, set the course up again. */
    if (s_game_go_settings != 0) {
        game_setup_course();
    }
    /* If the race had already started, start it again from "race_start". */
    if (s_game_prev_state >= SMD_GAME_RACE_START) {
        no_course_view = g_game_settings.flags & GAME_SETTINGS_FLAG_NO_COURSE_VIEW;
        g_game_settings.flags |= GAME_SETTINGS_FLAG_NO_COURSE_VIEW;
        s_game_state = game_start_state();
        g_game_settings.flags &= ~GAME_SETTINGS_FLAG_NO_COURSE_VIEW;
        g_game_settings.flags |= no_course_view;
    }
    /* The player cameras again; the emblem frames are reset. */
    camera_set_type(CAMERA_TYPE_PLAYER, 0);
    emblem_reset_frames();
    if (s_game_own_scene_taken != 0) {
        g_game_settings.flags |= GAME_SETTINGS_FLAG_OWN_SCENE;
    }
}

/* Whether course is one of the AX courses (inlined in the original). */
static inline u8 game_course_is_ax(u8 course) {
    return (course < GAME_COURSE_AX_END && course >= GAME_COURSE_AX_FIRST) ? 1 : 0;
}

/* Race state "course_view" (SMD_GAME_COURSE_VIEW), init: stops the events, puts the machines on the start grid,
 * resets the race sounds and the computer drivers, starts the course view music paused (the update starts it once
 * it is ready) and sets the length of the view (the live camera's table; a fixed time on the AX courses and in the
 * story mode). In a cup race loads the bitmap category 0xBB. */
/* @orig main_rel 0x0003908C */
void game_course_view_init(void) {
    u8 ax;

    event_set_list(s_game_event_list);
    event_set_disabled_levels(0xFFFFFFFFu);
    event_set_list(s_game_event_list2);
    event_set_disabled_levels(0xFFFFFFFFu);
    car_grid_place_all_still();
    ax = game_course_is_ax(g_game_settings.course);
    sound_race_reset();
    hud_hide_all();
    s_game_menu_item = -1;
    s_game_state_timer = live_camera_get_table_length();
    if (s_game_state_timer < 0) {
        s_game_state_timer = GAME_COURSE_VIEW_DEFAULT_FRAMES;
    }
    if (g_game_mode == MD_STORY || ax) {
        s_game_state_timer = GAME_COURSE_VIEW_AX_FRAMES;
        sound_bgm_play(g_sound_streams->adxt[0], GAME_BGM_COURSE_VIEW_AC);
    } else {
        sound_bgm_play(g_sound_streams->adxt[0], GAME_BGM_COURSE_VIEW);
    }
    g_game_settings.race_clock = 0;
    s_game_course_view_paused = 1;
    ADXT_Pause(g_sound_streams->adxt[0], 1);
    if (g_game_settings.race_kind == GAME_RACE_KIND_CUP) {
        bitmap_load_ctgr_to_heap(0xBB, 1);
    }
}

/* Race state "course_view", update: once the music is ready starts it, the events and the live camera table
 * (fading in; outside a cup race also requests the machine files of the racers, game_request_racer_machines); counts
 * the view down (A or START skip to its last GAME_COURSE_VIEW_FADE_FRAMES frames once nothing loads), fades out at the
 * end and goes to the race start. */
/* @orig main_rel 0x000391F0 */
void game_course_view_update(void) {
    s32 ready;
    u8 ax;
    u16 pressed;

    if (g_sound_bgm_locked != 0) {
        ready = 1;
    } else {
        ready = ADXT_IsReadyPlayStart(g_sound_streams->adxt[0]);
    }
    if (ready == 0 && s_game_course_view_paused != 0) {
        return;
    }
    if (s_game_course_view_paused != 0) {
        ax = game_course_is_ax(g_game_settings.course);
        ADXT_Pause(g_sound_streams->adxt[0], 0);
        event_set_list(s_game_event_list);
        event_set_disabled_levels(0);
        event_set_list(s_game_event_list2);
        event_set_disabled_levels(0);
        event_set_disabled_levels(0x10020000u);
        event_set_list(s_game_event_list);
        event_set_disabled_levels(0x2C3u);
        s_game_course_view_paused = 0;
        fade_start(1, 142, s_game_event_list3);
        camera_set_type(CAMERA_TYPE_LIVE_TABLE, 0);
        if (ax) {
            s_game_state_timer = GAME_COURSE_VIEW_AX_FRAMES;
        } else {
            s_game_state_timer = live_camera_get_table_length();
        }
        if (g_game_settings.race_kind != GAME_RACE_KIND_CUP) {
            game_request_racer_machines();
        }
    }
    s_game_state_timer--;
    if (!load_is_loading() && ghost_is_loading() == 0 && fade_is_active() == 0) {
        pressed = g_pad_buttons[g_game_player_pads[0]].pressed;
        if (((pressed & PAD_BUTTON_A) || (pressed & PAD_BUTTON_START)) &&
            s_game_state_timer > GAME_COURSE_VIEW_FADE_FRAMES) {
            s_game_state_timer = GAME_COURSE_VIEW_FADE_FRAMES;
        }
    }
    if (s_game_state_timer == GAME_COURSE_VIEW_FADE_FRAMES) {
        fade_start(0, GAME_COURSE_VIEW_FADE_FRAMES, s_game_event_list3);
        g_sound_bgm_flags |= SOUND_BGM_FADE_OUT_0 | SOUND_BGM_FADE_OUT_1;
    }
    if (s_game_state_timer == 0) {
        s_game_state = SMD_GAME_RACE_START;
    }
}

/* Race state "course_view", exit: stops the live camera (game cameras again), waits for the loads and, outside a
 * cup race (where the race init did it), creates the burners, the machine models and their events, and the race
 * result events (s_game_unk_26C16 = 1). */
/* @orig main_rel 0x00039420 */
void game_course_view_exit(void) {
    s32 prev;

    print_clear();
    event_set_list(s_game_event_list);
    event_set_disabled_levels(0);
    camera_set_type(CAMERA_TYPE_PLAYER, 0);
    game_wait_loading();
    if (g_game_settings.race_kind != GAME_RACE_KIND_CUP) {
        prev = heap_set_current(s_game_heap3);
        burner_init();
        event_set_list(s_game_event_list);
        event_add("Burner", game_event_burner_update, NULL, 10);
        event_set_list(s_game_event_list2);
        event_add("BurnerDisp", game_event_burner_draw, NULL, 21);
        archive_set_saved_heap(prev);
        car_models_create(s_game_event_list, s_game_event_list2, s_game_car_params, g_game_settings.racers, 1);
        archive_clear_saved_heap();
        car_events_init(&g_game_settings, s_game_event_list, game_car_update);
        car_set_hook(game_car_hook);
        heap_set_current(prev);
        sel_result_reset();
        event_set_list(s_game_event_list);
        event_add("GameResultCtrl", game_event_result_update, &g_game_settings, 25);
        event_set_list(s_game_event_list2);
        event_add("GameResultDisp", game_event_result_draw, &g_game_settings, 28);
        event_set_list(s_game_event_list2);
        car_models_measure_lod();
        event_add("SetAllCarLOD", game_event_car_lod, NULL, 1);
        s_game_unk_26C16 = 1;
    }
    event_set_list(s_game_event_list2);
    event_set_disabled_levels(0);
}

/* Race state "race_start" (SMD_GAME_RACE_START), init: starts the race (game_start_race), the race HUD, the race
 * hook race_start_hook (once), the replay recording or playback events, the start countdown events ("start_countdown",
 * "Starter", "StarterDisp"; none with GAME_SETTINGS_FLAG_NO_COUNTDOWN), the race music and the story ghost display. */
/* @orig main_rel 0x000395CC */
void game_race_start_init(void) {
    u32 i;

    /* No event level of the two lists is disabled any more; the race sounds resume and the race starts. */
    event_set_list(s_game_event_list);
    event_set_disabled_levels(0);
    event_set_list(s_game_event_list2);
    event_set_disabled_levels(0);
    sound_race_se_resume();
    s_game_unk_17AC = 1;
    game_start_race();
    /* A replay played back has no HUD; otherwise the HUD is reset. */
    if (g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY_PLAYBACK) {
        hud_hide_all();
    } else {
        hud_reset();
        if (g_game_settings.race_kind == GAME_RACE_KIND_FREE_RUN) {
            for (i = 0; i < camera_get_view_num(); i++) {
                g_enemy_ctrl_work.screen_flags[i] &= ~0x04000000u;
            }
        }
        if (g_game_settings.racers == 1) {
            for (i = 0; i < camera_get_view_num(); i++) {
                g_enemy_ctrl_work.screen_flags[i] &= ~0x20000000u;
            }
        }
    }
    /* Run the race start hook once; if it asks to skip, stop here. */
    if (s_game_leave_hook_due == 0) {
        if (game_run_hook(g_game_settings.race_start_hook) & GAME_HOOK_SKIP) {
            return;
        }
        s_game_leave_hook_due = 1;
    }
    s_game_state_timer = 60;
    event_set_list(s_game_event_list);
    /* A race with a replay: the playback event while a replay is playing, else the recording event. */
    if (g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY) {
        if (replay_is_playing() != 0) {
            g_replay_pad_work.event_id = event_add("ReplayInfoDecode", replay_play_update, &g_replay_pad_work, 0);
            replay_play_init();
        } else if (replay_is_not_playing() != 0) {
            g_replay_pad_work.event_id = event_add("ReplayInfoEncode", replay_record_update, &g_replay_pad_work, 0);
            replay_record_init();
        } else {
            g_replay_pad_work.event_id = 0;
        }
        g_replay_pad_work.frame = 0;
    }
    if (g_game_mode != MD_TITLE && g_game_mode != MD_REPLAY) {
        bitmap_unload_ctgr_keep_heap(0xBB);
        bitmap_load_ctgr_to_heap(0x94, 1);
    }
    ghost_race_finish(1);
    /* The start countdown (420 frames) and the starter events, unless the race starts at once. */
    if (!(g_game_settings.flags & GAME_SETTINGS_FLAG_NO_COUNTDOWN)) {
        s_game_countdown = 420;
        load_set_permanent_mode(TRUE);
        bg_compo_load();
        load_set_permanent_mode(FALSE);
        event_set_list(s_game_event_list);
        event_set_group(1);
        event_set_list(s_game_event_list);
        s_game_countdown_event = event_add("start_countdown", game_event_start_countdown, &s_game_countdown, 13);
        s_game_starter_event = event_add("Starter", bg_compo_update, &s_game_countdown, 13);
        event_set_list(s_game_event_list2);
        s_game_starter_disp_event = event_add("StarterDisp", bg_compo_draw, NULL, 26);
        event_clear_group();
    } else {
        s_game_countdown = 0;
        s_game_countdown_event = -1;
        s_game_starter_event = -1;
        s_game_starter_disp_event = -1;
        event_set_list(s_game_event_list);
        event_set_disabled_levels(0);
    }
    /* The race messages and sounds start over, the course's music plays, and the story ghost's draw event is
     * added. */
    race_msg_reset();
    sound_race_reset();
    sound_bgm_play_course(g_game_settings.course);
    game_request_player_machines();
    s_game_story_ghost_event = -1;
    event_set_list(s_game_event_list2);
    s_game_story_ghost_event = event_add("StoryGhostStartDisp", game_event_story_ghost_draw, NULL, 26);
    ghost_story_reset_frames();
}

/* Race state "race_start", update: waits for the ghosts, runs the race hook countdown_hook, prepares the final lap
 * music and goes to the race once the countdown is below one second (at once with GAME_SETTINGS_FLAG_NO_COUNTDOWN). */
/* @orig main_rel 0x00039C60 */
void game_race_start_update(void) {
    if (ghost_is_loading() != 0) {
        return;
    }
    if (game_run_hook(g_game_settings.countdown_hook) & GAME_HOOK_SKIP) {
        return;
    }
    sound_bgm_prepare_final_lap(g_game_settings.course);
    if ((u16)s_game_countdown < 60 || (g_game_settings.flags & GAME_SETTINGS_FLAG_NO_COUNTDOWN)) {
        s_game_state = SMD_GAME_RACE;
    }
}

/* Race state "race_start", exit: when the course is left (s_game_go_settings) stores the placings of the race into
 * the cup results and frees the course (the computer drivers, the stage, the race models, the physics objects and
 * the course events of game_setup_course); counts the race of the cup; and when the race does not start (the state
 * after it is not the race) removes the countdown events. */
/* @orig main_rel 0x0003A044 */
void game_race_start_exit(void) {
    if (s_game_story_ghost_event != -1) {
        event_set_list(s_game_event_list2);
        event_kill(s_game_story_ghost_event);
    }
    print_clear();
    game_leave_course();
    if (s_game_state != SMD_GAME_RACE) {
        event_set_list(s_game_event_list);
        if (s_game_countdown_event != -1) {
            event_kill(s_game_countdown_event);
        }
        if (s_game_starter_event != -1) {
            event_kill(s_game_starter_event);
            bg_compo_unload();
        }
        event_set_list(s_game_event_list2);
        if (s_game_starter_disp_event != -1) {
            event_kill(s_game_starter_disp_event);
        }
        s_game_countdown_event = -1;
        s_game_starter_event = -1;
        s_game_starter_disp_event = -1;
        if (g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY) {
            replay_pause();
        }
    }
}

/* Race state "race" (SMD_GAME_RACE), init: lets the machines go, starts the ghost and the race clock. */
/* @orig main_rel 0x0003A2C4 */
void game_race_init(void) {
    OSTime now;

    car_release_all();
    s_game_unk_381FC = 0;
    ghost_set_state(1);
    now = OSGetTime();
    g_game_settings.draw_time = now;
    g_game_settings.start_time = now;
    g_game_settings.pause_time = 0;
    g_game_result_delay = 0xFF;
}

/* Race state "race", update: the race time limit of GAME_SETTINGS_FLAG_TIME_LIMIT (a beep in each of the last 10
 * seconds), the end of a replay played back, the race hook racing_hook, the race HUD and the race hook race_end_hook,
 * whose result ends the race: 1 finished (to the race result), -1 retired / failed (to the fail result), -2 to the
 * title. */
/* @orig main_rel 0x0003A330 */
void game_race_update(void) {
    s32 running;
    s32 ret;
    s16 n;
    u16 time;
    u8 i;
    u32 frame_count;

    if (g_game_settings.players == 0) {
        camera_switch_target_dpad();
    }
    if (g_game_settings.flags & GAME_SETTINGS_FLAG_TIME_LIMIT) {
        /* the time limit runs while players are racing */
        running = 1;
        if (g_game_settings.player_states[1] == 0) {
            running = 0;
        } else if (g_game_settings.player_states[1] <= g_game_settings.player_states[0]) {
            running = 0;
            if (g_game_settings.time_left == 0) {
                g_game_settings.time_left = 1;
            }
        }
        if (running && g_game_settings.time_left != 0) {
            time = --g_game_settings.time_left;
            if (time % 60 == 0 && (u16)(time / 60) < 10) {
                sound_se_play(0xA9092700);
            }
        } else if (running && g_game_settings.time_left == 0) {
            s_game_time_out_frames++;
        }
    }
    if ((g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY_PLAYBACK) && fade_is_active() == 0) {
        /* the replay played back has ended */
        replay_get_frame_count();
        frame_count = replay_get_frame_count();
        if ((replay_get_frame() >= frame_count || g_replay_pad_work.desync != 0) &&
            g_game_race_state == SMD_GAME_RACE) {
            event_set_list(s_game_event_list3);
            event_add("replay_exit_gap", game_event_replay_exit_gap, NULL, 13);
            fade_set_color(&(GXColor){0xFF, 0xFF, 0xFF, 0x00});
            if (s_game_sub_main_heap != 0) {
                fade_start(0, 120, s_game_event_list3);
            } else {
                fade_start(0, 30, s_game_event_list3);
            }
            if (g_game_settings.race_kind == GAME_RACE_KIND_CUP) {
                car_get(0)->camera_index = 0;
                for (n = 1; n < (s8)car_get_num(); n++) {
                    car_get(n)->camera_index = -1;
                }
            }
        }
    }
    if (game_run_hook(g_game_settings.racing_hook) & GAME_HOOK_SKIP) {
        return;
    }
    race_msg_update();
    if (g_game_settings.race_end_hook == NULL) {
        return;
    }
    ret = g_game_settings.race_end_hook(&g_game_settings);
    if (ret == 0) {
        return;
    }
    if (ret > 0) {
        if (ret >= 2) {
            return;
        }
        /* finished */
        ghost_set_state(4);
        ghost_set_rec_invalid(0);
        if (game_race_over_update() != 0) {
            for (i = 0; i < g_game_settings.players; i++) {
                game_store_player_result(car_get(i));
            }
            s_game_state = SMD_GAME_RACE_RESULT;
            s_game_race_ending = 0;
        } else {
            s_game_race_ending = 1;
        }
        s_game_unk_26C24 = 1;
    } else if (ret == -2) {
        /* back to the title */
        g_game_settings.next_mode = MD_TITLE;
        if (g_game_leaving == 0) {
            game_hook_end_race();
        }
    } else if (ret == -1) {
        /* retired */
        ghost_set_state(4);
        ghost_set_rec_invalid(1);
        for (i = 0; i < g_game_settings.players; i++) {
            game_store_player_result(car_get(i));
        }
        if (g_game_settings.race_kind == GAME_RACE_KIND_STORY) {
            ADXT_Stop(g_sound_streams->adxt[1]);
            g_sound_retire_bgm_pending = 0;
        } else if (g_sound_retire_bgm_pending != 0) {
            sound_bgm_play(g_sound_streams->adxt[0], 0x27);
            ADXT_Stop(g_sound_streams->adxt[1]);
            g_sound_retire_bgm_pending = 0;
            g_sound_race_flags |= 1;
        }
        /* (the original tests GameSettings.players > 1 here; both branches go to the fail result) */
        s_game_state = SMD_GAME_FAIL_RESULT;
    }
}

/* Race state "race", exit: removes the countdown events, pauses the replay (unless the race result follows) and
 * leaves the course when it is done with. */
/* @orig main_rel 0x0003AEC4 */
void game_race_exit(void) {
    event_set_list(s_game_event_list);
    if (s_game_countdown_event != -1) {
        event_kill(s_game_countdown_event);
    }
    if (s_game_starter_event != -1) {
        event_kill(s_game_starter_event);
        bg_compo_unload();
    }
    event_set_list(s_game_event_list2);
    if (s_game_starter_disp_event != -1) {
        event_kill(s_game_starter_disp_event);
    }
    s_game_countdown_event = -1;
    s_game_starter_event = -1;
    s_game_starter_disp_event = -1;
    if ((g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY) && s_game_state != SMD_GAME_RACE_RESULT) {
        replay_pause();
    }
    print_clear();
    game_leave_course();
}

/* 0xDBDC: the race points of a VS race (race kind 0) by the placing (u16 each). */
static const u16 s_game_vs_race_points[4] = {10, 5, 3, 0};

/* Race state "race_result" (SMD_GAME_RACE_RESULT), init: hands the players' machines to the computer, the camera
 * follows s_game_live_target, the race sounds, wheels and rumble stop, the replay recording ends (its racers marked
 * finished) and pauses; takes GAME_SETTINGS_FLAG_OWN_SCENE away (s_game_own_scene_taken), fades in from black and
 * marks the race done (GAME_SETTINGS_FLAG_RECORD). A replay (GAME_SETTINGS_FLAG_REPLAY_PLAYBACK) run as its own race
 * ends (game_end_race), else it shows the "to menu" result screen with the widget hidden. Otherwise, unless flag
 * 0x04000000: race kind 0 hands out the VS race points and wins (GameSettings.vs_points, vs_wins) and shows the VS
 * ranking with up to 4 racers (also race kind 6), a time attack enters its record (game_record_time_attack), the story
 * mode shows the mission result, a Grand Prix race sets the pilot's course flag. Then (not in the title or replay
 * modes) loads the result textures and the main player's pilot face. g_game_result_delay: 60 frames before the result
 * screens run (none for a replay). */
/* @orig main_rel 0x0003B11C */
void game_race_result_init(void) {
    struct SelMachineModel* model;
    GameRacerResult* result;
    s16 pilot_model;
    s32 i;
    u8 racer;

    event_set_list(s_game_event_list);
    cars_hand_players_to_cpu();
    camera_set_type(CAMERA_TYPE_LIVE, s_game_live_target);
    sound_race_se_stop();
    sel_result_clear_scroll();
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        wheel_ffb_reset(i);
    }
    rumble_stop_all();
    if (g_game_settings.flags & GAME_SETTINGS_FLAG_OWN_SCENE) {
        g_game_settings.flags &= ~GAME_SETTINGS_FLAG_OWN_SCENE;
        s_game_own_scene_taken = 1;
    } else {
        s_game_own_scene_taken = 0;
    }
    game_replay_stop();
    if (s_game_rumble_event != 0) {
        event_set_list(s_game_event_list);
        event_kill(s_game_rumble_event);
        rumble_disable();
        s_game_rumble_event = 0;
    }
    s_game_result_menu = 0;
    hud_hide_all();
    mode_set_draw_early(0);
    fade_set_color(&(GXColor){0x00, 0x00, 0x00, 0x00});
    fade_start(1, 30, s_game_event_list3);
    g_game_unk_3C04 = 0;
    g_game_settings.flags |= GAME_SETTINGS_FLAG_RECORD;
    if (g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY_PLAYBACK) {
        if (s_game_sub_main_heap != 0) {
            game_end_race();
        } else {
            s_game_menu_item = -1;
            g_sel_result_screen = SEL_RESULT_TO_MENU;
            g_game_settings.pause_hook = NULL;
            game_menu_widget_init(&s_game_menu_widget);
            s_game_menu_widget.flags &= (u8)~GAME_MENU_WIDGET_SHOWN;
        }
    } else if (!(g_game_settings.flags & GAME_SETTINGS_FLAG_PRACTICE)) {
        switch (g_game_settings.race_kind) {
        case GAME_RACE_KIND_VS:
            /* port: the table has 4 entries; a VS race has at most 4 racers */
            for (i = 0; i < g_game_settings.racers; i++) {
                racer = g_game_settings.rank_order[i];
                g_game_settings.vs_points[racer] += s_game_vs_race_points[i];
                result = &g_game_settings.results[racer];
                if (i == 0) {
                    g_game_settings.vs_wins[racer]++;
                }
                result->race_points[0] = (u8)s_game_vs_race_points[i];
            }
            /* fall through */
        case GAME_RACE_KIND_PLAIN:
            if (g_game_settings.racers <= 4) {
                g_sel_result_screen = SEL_RESULT_VS_RANK;
            }
            break;
        case GAME_RACE_KIND_TIME_ATTACK:
            game_record_time_attack(0);
            break;
        case GAME_RACE_KIND_STORY:
            g_sel_result_screen = SEL_RESULT_MISSION;
            break;
        case GAME_RACE_KIND_CUP:
            progress_set_pilot_course_flag(g_game_settings.results[0].machine, game_get_class(),
                                           (u8)(g_game_settings.cup - 1), g_game_settings.cup_race);
            break;
        }
    }
    if (g_game_mode != MD_TITLE && g_game_mode != MD_REPLAY && bitmap_is_loaded(0x97) == 0) {
        model = car_model_find_player((s8)car_get_main_player());
        if (model == NULL) {
            model = car_model_get(0);
        }
        pilot_model = sel_machine_get_model(model->machine);
        bitmap_unload_ctgr_keep_heap(0x94);
        bitmap_load_ctgr_to_heap(0x97, 1);
        bitmap_load_ctgr_to_heap(0x99, 1);
        bitmap_load_ctgr_to_heap(g_bitmap_cha_ctgrs[pilot_model], 1);
    }
    car_set_debug_keys(0);
    g_game_result_delay = (g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY_PLAYBACK) ? 0 : 60;
}

/* Race state "race_result", update: the race hook result_hook (GAME_HOOK_SKIP: nothing else this frame), counts
 * g_game_result_delay down; once the result menu is open (s_game_result_menu, game_result_menu_open; kind 2) and the
 * race is not ending, acts on the item chosen there - while the ghost or the replay is being saved the race stays
 * paused (GAME_SETTINGS_FLAG_PAUSED). The menu is opened again at the item chosen first; then "Proceed to Next",
 * "Retry", "Replay", "Settings", "Select Course" and "Quit" leave the race like in the pause menu (game_menu_handle),
 * "Save Replay" and "Save Ghost" start saving. */
/* @orig main_rel 0x0003B7D4 */
void game_race_result_update(void) {
    s32 choice;

    /* Let the race hook run first; if it asks to skip, do nothing this frame. */
    if (game_run_hook(g_game_settings.result_hook) & GAME_HOOK_SKIP) {
        return;
    }
    if (g_game_result_delay != 0) {
        g_game_result_delay--;
    }
    /* Nothing more while the race is leaving, no result menu is open, or the game over has started. */
    if (g_game_leaving != 0) {
        return;
    }
    if (s_game_result_menu == 0) {
        return;
    }
    if (s_game_gameover_started != 0) {
        return;
    }
    choice = game_menu_get_choice(2);
    /* While a ghost or replay is being saved, keep the race paused and wait. */
    if (ghost_is_saving() != 0 || rep_memcard_is_busy() != 0) {
        g_game_settings.flags |= GAME_SETTINGS_FLAG_PAUSED;
        return;
    }
    g_game_settings.flags &= ~GAME_SETTINGS_FLAG_PAUSED;
    if (choice == -2) {
        return;
    }
    /* The menu is opened again at the chosen item before the item acts. */
    event_set_list(s_game_event_list);
    game_menu_reopen();
    switch (choice) {
    case 1 << GAME_MENU_ITEM_NEXT:
        game_menu_to_winning();
        break;
    case 1 << GAME_MENU_ITEM_NEXT2:
        game_menu_to_next_stage();
        break;
    case 1 << GAME_MENU_ITEM_RETRY:
        game_menu_restart(0);
        break;
    case 1 << GAME_MENU_ITEM_SETTINGS:
        game_menu_to_settings();
        break;
    case 1 << GAME_MENU_ITEM_SELECT_COURSE:
        game_menu_to_select_course();
        break;
    case 1 << GAME_MENU_ITEM_REPLAY:
        game_menu_restart(1);
        break;
    case 1 << GAME_MENU_ITEM_SAVE_REPLAY:
        /* The replay is packed for rep_memcard.c, whose save sequence starts. */
        replay_save();
        rep_memcard_set_state(0);
        game_menu_reopen();
        break;
    case 1 << GAME_MENU_ITEM_SAVE_GHOST:
        /* The ghost's save sequence starts (GHOST_STATE_SAVE_CHECK). */
        ghost_set_state(11);
        break;
    case 1 << GAME_MENU_ITEM_QUIT:
        game_end_race();
        break;
    }
}

/* Race state "race_result", exit: the wheels, rumble and race sounds stop, the players get their machines back,
 * clears the HUD texts. Unless the race was a replay: the racers still running get their place in the race (no
 * points outside race kind 0 from 30 on), the placings and the machines destroyed of the race are kept for the cup
 * results (s_game_race_placing, s_game_race_destroyed) and the cup rewards follow (game_cup_rewards). Then leaves
 * the course when done (game_leave_course), ends the pilot faces, clears GAME_SETTINGS_FLAG_TITLE_CARD and gives
 * GAME_SETTINGS_FLAG_OWN_SCENE back. */
/* @orig main_rel 0x0003C880 */
void game_race_result_exit(void) {
    GameRacerResult* result;
    s32 rank;
    s32 i;
    u8 race;

    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        wheel_ffb_reset(i);
    }
    rumble_stop_all();
    sound_race_se_resume();
    event_set_list(s_game_event_list);
    car_debug_return_players();
    print_clear();
    if (!(g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY_PLAYBACK)) {
        for (i = 0; i < g_game_settings.racers; i++) {
            result = &g_game_settings.results[i];
            race = g_game_settings.cup_race;
            if (result->placing[race] != GAME_RACER_PLACING_RUNNING) {
                continue;
            }
            for (rank = 0; rank < g_game_settings.racers; rank++) {
                if (i == g_game_settings.rank_order[rank]) {
                    break;
                }
            }
            result->placing[race] = (u8)rank;
            result->weighted_score[g_game_settings.cup_race] = 0;
            if (g_game_settings.race_kind != GAME_RACE_KIND_VS) {
                if (rank < GAME_RACER_NUM) {
                    result->race_points[g_game_settings.cup_race] = s_game_race_points[rank];
                } else {
                    result->race_points[g_game_settings.cup_race] = 0;
                }
            }
            result->points += result->race_points[g_game_settings.cup_race];
        }
        for (i = 0; i < g_game_settings.racers; i++) {
            s_game_race_placing[g_game_settings.rank_order[i]] = (u8)i;
        }
        for (i = 0; i < g_game_settings.racers; i++) {
            s_game_race_destroyed[i] = g_game_settings.results[i].destroyed[g_game_settings.cup_race];
        }
        game_cup_rewards();
    }
    game_leave_course();
    game_face_end();
    g_game_settings.flags &= ~GAME_SETTINGS_FLAG_TITLE_CARD;
    if (s_game_own_scene_taken != 0) {
        g_game_settings.flags |= GAME_SETTINGS_FLAG_OWN_SCENE;
    }
}

/* Race state "fail_result" (SMD_GAME_FAIL_RESULT: the race was lost, e.g. no spare machine left), init: the computer
 * drivers stop (not in the story mode), the race is marked failed (flag 0x2000), the replay stops, the pause menu is
 * closed and taken over by the first player's controller. */
/* @orig main_rel 0x0003CDB0 */
void game_fail_result_init(void) {
    mode_set_draw_early(0);
    if (g_game_settings.race_kind != GAME_RACE_KIND_STORY) {
        hud_hide_all();
    }
    g_game_settings.flags |= 0x2000u;
    event_set_list(s_game_event_list);
    game_replay_stop();
    s_game_menu_item = -1;
    if (g_game_settings.players != 0) {
        s_game_pause_port = g_game_player_pads[0];
    } else {
        s_game_pause_port = 0;
    }
    s_game_state_timer = 0;
}

/* Race state "fail_result", update: the race hook fail_result_hook (GAME_HOOK_SKIP: nothing else this frame). Without
 * spare machines left (GameSettings.spare_machines) A after 300 frames adds "to_gameover_event" (the race state "over")
 * and fades out. Otherwise, once no player's goal timer runs, opens the result menu (kind 1: "Retry", "Settings",
 * "Quit", and "Select Course" outside a Grand Prix and the story mode) on the right of the screen and acts on the item
 * chosen like the race result (game_race_result_update); while the ghost or the replay is being saved the race stays
 * paused (GAME_SETTINGS_FLAG_PAUSED). */
/* @orig main_rel 0x0003CE94 */
void game_fail_result_update(void) {
    EventList* prev;
    u32 menu;
    s32 height;
    s32 ok;
    s32 choice;
    s32 i;

    /* Race hook: skip the rest of the frame if it says to. */
    if (game_run_hook(g_game_settings.fail_result_hook) & GAME_HOOK_SKIP) {
        return;
    }
    /* No spare machines left: wait 300 frames, then go to game over on A. */
    if (g_game_settings.spare_machines == 0) {
        s_game_state_timer++;
        if (s_game_state_timer > 300) {
            s_game_state_timer = 300;
        }
        if (s_game_state_timer < 300) {
            return;
        }
        if (game_a_pressed() == 0) {
            return;
        }
        if (g_game_leaving != 0 || s_game_state == SMD_GAME_OVER || g_game_race_state == SMD_GAME_OVER) {
            return;
        }
        if (fade_is_active() != 0 || s_game_gameover_started != 0) {
            return;
        }
        s_game_gameover_started = 1;
        prev = event_set_list(s_game_event_list3);
        event_add("to_gameover_event", game_event_to_gameover, NULL, 13);
        fade_start(0, 30, s_game_event_list3);
        g_sound_bgm_flags |= SOUND_BGM_FADE_OUT_0 | SOUND_BGM_FADE_OUT_1 | SOUND_SE_FADE_OUT;
        event_set_list(prev);
        return;
    }
    /* Open the result menu once, once no player's goal timer runs. */
    if (s_game_menu_item == -1 && s_game_state_timer == 0) {
        menu = (1u << GAME_MENU_ITEM_RETRY) | (1u << GAME_MENU_ITEM_SETTINGS) | (1u << GAME_MENU_ITEM_QUIT);
        if (g_game_settings.race_kind != GAME_RACE_KIND_STORY && g_game_settings.race_kind != GAME_RACE_KIND_CUP) {
            menu |= 1u << GAME_MENU_ITEM_SELECT_COURSE;
        }
        ok = 1;
        for (i = 0; i < g_game_settings.players; i++) {
            if (g_game_goal_timers[i] != 0) {
                ok = 0;
                break;
            }
        }
        if (ok == 0) {
            return;
        }
        height = game_menu_open(menu, 1);
        s_game_state_timer = 1;
        s_game_menu_rect[0] = 620.0f - s_game_replay_menu_width * 0.5f;
        s_game_menu_rect[1] = (f32)(450 - height);
    }
    /* Nothing more while the race is leaving or the game over has started. */
    if (g_game_leaving != 0 || s_game_gameover_started != 0) {
        return;
    }
    /* Hold the race while a ghost or a replay is being saved. */
    if (ghost_is_saving() != 0 || rep_memcard_is_busy() != 0) {
        g_game_settings.flags |= GAME_SETTINGS_FLAG_PAUSED;
        return;
    }
    g_game_settings.flags &= ~GAME_SETTINGS_FLAG_PAUSED;
    /* Act on the item chosen in the result menu. */
    choice = game_menu_get_choice(1);
    switch (choice) {
    case 1 << GAME_MENU_ITEM_RETRY:
        game_menu_restart(0);
        break;
    case 1 << GAME_MENU_ITEM_SETTINGS:
        game_menu_to_settings();
        break;
    case 1 << GAME_MENU_ITEM_SELECT_COURSE:
        game_menu_to_select_course();
        break;
    case 1 << GAME_MENU_ITEM_REPLAY:
        game_menu_restart(1);
        break;
    case 1 << GAME_MENU_ITEM_SAVE_REPLAY:
        replay_save();
        rep_memcard_set_state(0);
        game_menu_reopen();
        break;
    case 1 << GAME_MENU_ITEM_QUIT:
        game_end_race();
        break;
    }
}

/* Race state "fail_result", exit: the wheels and rumble stop, the race is no longer marked failed (flag 0x2000),
 * clears the HUD texts and leaves the course when done (game_leave_course). */
/* @orig main_rel 0x0003DB9C */
void game_fail_result_exit(void) {
    s32 i;

    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        wheel_ffb_reset(i);
    }
    rumble_stop_all();
    g_game_settings.flags &= ~0x2000u;
    print_clear();
    game_leave_course();
}

/* Race state "over" (SMD_GAME_OVER: the game-over screen), init: fades in, the course overview camera, resets the
 * race messages and the computer drivers, fades the music out, hides the race result screens
 * (GAME_SETTINGS_FLAG_NO_RESULTS), loads the textures 0x8A instead of 0x94, stops the events of the levels 0x20000
 * (display list) and 0x2C3 (main list) and plays the music 0x1E. */
/* @orig main_rel 0x0003DDAC */
void game_over_init(void) {
    fade_start(1, 30, s_game_event_list3);
    camera_set_type(CAMERA_TYPE_FIX, 0);
    race_msg_reset();
    s_game_state_timer = 0;
    hud_hide_all();
    g_sound_bgm_flags |= SOUND_BGM_FADE_OUT_0 | SOUND_BGM_FADE_OUT_1 | SOUND_SE_FADE_OUT;
    g_game_settings.flags |= GAME_SETTINGS_FLAG_NO_RESULTS;
    bitmap_unload_ctgr_keep_heap(0x94);
    bitmap_load_ctgr_to_heap(0x8A, 1);
    event_set_list(s_game_event_list2);
    event_set_disabled_levels(0x20000u);
    event_set_list(s_game_event_list);
    event_set_disabled_levels(0x2C3u);
    sound_bgm_play(g_sound_streams->adxt[0], 0x1E);
}

/* The opacity of a sprite of the game-over screen: its fade-in, clamped to 0..1 (inlined). */
static inline f32 game_over_alpha(f32 t) {
    if (t < 0.0f) {
        return 0.0f;
    }
    if (t > 1.0f) {
        return 1.0f;
    }
    return t;
}

/* Race state "over", update: keeps the burners and effects off, moves the fixed camera along the course over the
 * first 600 frames (s_game_state_timer, counted up to 1200) and draws the game-over screen: a black backdrop over the
 * whole screen (image 0x12) and a dark red band (0x8A01) fading in after 4 seconds, and the game-over text (0x8A00)
 * fading in after 1 second. A pressed after 1 second ends the race (game_end_race). */
/* @orig main_rel 0x0003DE80 */
void game_over_update(void) {
    FontSprite sprite;
    Vec eye;
    Vec at;
    Vec up;
    f32 t;
    u16 size;

    burner_reset_all();
    effect_reset();
    game_set_effects_enabled(0);
    t = (f32)s_game_state_timer / 600.0f;
    if (t > 1.0f) {
        t = 1.0f;
    }
    eye.x = 30.0f + -60.0f * t;
    eye.y = 3.0f + -1.0f * t;
    eye.z = 35.0f + -11.0f * t;
    at.x = 16.0f;
    at.y = 0.5f + 3.5f * t;
    at.z = 3.0f + -10.0f * t;
    up.x = 0.0f;
    up.y = 1.0f;
    up.z = 0.0f;
    fix_camera_set(&eye, &at, &up);
    s_game_state_timer++;
    if (s_game_state_timer > 1200) {
        s_game_state_timer = 1200;
    }

    /* the backdrop, stretched over the screen */
    sprite = g_font_sprite_default;
    sprite.id = 0x12;
    sprite.x = 320.0f;
    sprite.y = 240.0f;
    size = bitmap_get_width(0x12);
    sprite.scale_x = sprite.scale_x * (640.0f / (f32)size);
    size = bitmap_get_height(sprite.id);
    t = (0.25f * (f32)(s_game_state_timer - 240)) / 60.0f;
    sprite.scale_y = sprite.scale_y * (480.0f / (f32)size);
    sprite.color = (GXColor){0x00, 0x00, 0x00, 0x00};
    sprite.flags = 10;
    sprite.alpha = game_over_alpha(t);
    sprite.z = 60.0f;
    sprite_put(&sprite);

    /* the band */
    sprite = g_font_sprite_default;
    sprite.id = 0x8A01;
    sprite.x = 320.0f;
    sprite.y = 240.0f;
    t = (0.25f * (f32)(s_game_state_timer - 240)) / 60.0f;
    sprite.scale_x = sprite.scale_x * 6.5f;
    sprite.scale_y = sprite.scale_y * 3.0f;
    sprite.color = (GXColor){0x50, 0x00, 0x00, 0x00};
    sprite.flags = 10;
    sprite.alpha = game_over_alpha(t);
    sprite.z = 50.0f;
    sprite_put(&sprite);

    /* the text */
    sprite = g_font_sprite_default;
    sprite.id = 0x8A00;
    sprite.x = 320.0f;
    sprite.y = 240.0f;
    t = (0.5f * (f32)(s_game_state_timer - 60)) / 60.0f;
    sprite.flags = 10;
    sprite.alpha = game_over_alpha(t);
    sprite.z = 40.0f;
    sprite_put(&sprite);

    if (g_game_leaving == 0 && s_game_state_timer > 60 && game_a_pressed() != 0) {
        game_end_race();
    }
}

/* Race state "over", exit: lets every event run again, frees the textures 0x8A and clears the HUD texts. */
/* @orig main_rel 0x0003E5D0 */
void game_over_exit(void) {
    event_set_list(s_game_event_list);
    event_set_disabled_levels(0);
    event_set_list(s_game_event_list2);
    event_set_disabled_levels(0);
    bitmap_unload_ctgr_keep_heap(0x8A);
    print_clear();
}

/* Race state "pilotpoint" (SMD_GAME_PILOTPOINT), init: nothing. */
/* @orig main_rel 0x0003E628 */
void game_pilotpoint_init(void) {
}

/* Race state "pilotpoint", update: ends the race at once towards the pilot point scene (MD_PILOTPOINT), fading the
 * music and the sound effects out. */
/* @orig main_rel 0x0003E62C */
void game_pilotpoint_update(void) {
    if (g_game_leaving != 0) {
        return;
    }
    g_game_leaving = 1;
    g_sound_bgm_flags |= SOUND_BGM_FADE_OUT_0 | SOUND_BGM_FADE_OUT_1 | SOUND_SE_FADE_OUT;
    s_game_next_mode = MD_PILOTPOINT;
}

/* Race state "pilotpoint", exit: nothing. */
/* @orig main_rel 0x0003E66C */
void game_pilotpoint_exit(void) {
}

/* Race state "ticket" (SMD_GAME_TICKET), init: fades in, hides the race HUD, fades the music and the sound effects
 * out and stops the race result screens of sel_static_disp.c (GAME_SETTINGS_FLAG_NO_RESULTS). */
/* @orig main_rel 0x0003E670 */
void game_ticket_init(void) {
    fade_start(1, 30, s_game_event_list3);
    s_game_state_timer = 0;
    hud_hide_all();
    g_sound_bgm_flags |= SOUND_BGM_FADE_OUT_0 | SOUND_BGM_FADE_OUT_1 | SOUND_SE_FADE_OUT;
    g_game_settings.flags |= GAME_SETTINGS_FLAG_NO_RESULTS;
}

/* Race state "ticket", update: A (on any controller) ends the race like a race hook does (GAME_HOOK_END). */
/* @orig main_rel 0x0003E6D8 */
void game_ticket_update(void) {
    if (g_game_leaving == 0 && (g_pad_buttons_all.pressed & PAD_BUTTON_A) && g_game_leaving == 0) {
        game_hook_end_race();
    }
}

/* Race state "ticket", exit: clears the debug texts. */
/* @orig main_rel 0x0003EA70 */
void game_ticket_exit(void) { print_clear(); }

/* Sets `count` computer racers of the next race behind the players (racers g_game_player_num ..): their machines
 * (machines[i]), colours (color_bits[i]; 0x10 when there is none or it is 0xFF), model flags
 * (s_game_racer_model_flags: model_flags[i], 0 without) and the slider 50. The story module sets the racers of its
 * scenarios with it;
 * game_create_cars picks the machines of the other computer racers after them. */
/* @orig main_rel 0x0003EA90 */
void game_set_cpu_racers(u8 count, const u8* machines, const u8* color_bits, const u32* model_flags) {
    u8 first = g_game_player_num;
    s32 i;

    for (i = 0; i < count; i++) {
        s_game_racer_machine[first + i] = machines[i];
        if (color_bits == NULL || color_bits[i] == 0xFF) {
            s_game_racer_color_bit[first + i] = 0x10;
        } else {
            s_game_racer_color_bit[first + i] = color_bits[i];
        }
        if (model_flags == NULL) {
            s_game_racer_model_flags[first + i] = 0;
        } else {
            s_game_racer_model_flags[first + i] = model_flags[i];
        }
        s_game_racer_slider[first + i] = 50;
    }
    s_game_cpu_racers = count;
}

/* Sets the players of the next race: the first `count` controllers (of 4) with a machine
 * (machines[port] != 0xFF) become players 0, 1, ... with their colour (color_bits[port], 1 when none
 * or 0xFF), model flags (s_game_racer_model_flags: model_flags[port], 0 without) and RaceSetup.slider. */
/* @orig main_rel 0x0003EB78 */
void game_set_players(u8 count, const u8* machines, const u8* color_bits, const u32* model_flags) {
    s32 n = 0;
    s32 port;

    for (port = 0; n < count && port < PAD_MAX_CONTROLLERS; port++) {
        if (machines[port] == 0xFF) {
            continue;
        }
        s_game_racer_machine[n] = machines[port];
        if (color_bits == NULL || color_bits[port] == 0xFF) {
            s_game_racer_color_bit[n] = 1;
        } else {
            s_game_racer_color_bit[n] = color_bits[port];
        }
        if (model_flags == NULL) {
            s_game_racer_model_flags[n] = 0;
        } else {
            s_game_racer_model_flags[n] = model_flags[port];
        }
        g_game_player_pads[n] = (u8)port;
        s_game_racer_slider[n] = g_race_setup.slider[port];
        n++;
    }
    g_game_player_num = (u8)n;
    g_game_settings.players = (u8)n;
}

/* Sets the players of the next race from recorded racers (a replay; the title module's attract replay, the replay
 * module, the sel module): the first `count` of records[0..3] with a machine (machine != 0xFF) become players 0, 1,
 * ... (controller = record index) with their machine and colour; each record is copied into the players' custom
 * machine (CustomMachine.racer), which becomes the racer's recorded machine. */
/* @orig main_rel 0x0003EC88 */
void game_set_players_from_records(u8 count, const GameRacerMachine* records) {
    CustomMachine* custom = g_game_custom_machines;
    s16 n = 0;
    s16 i;

    for (i = 0; n < count && i < PAD_MAX_CONTROLLERS; i++, records++) {
        if (records->machine == 0xFF) {
            continue;
        }
        s_game_racer_machine[n] = records->machine;
        if (records->color_bit == 0xFF) {
            s_game_racer_color_bit[n] = 1;
        } else {
            s_game_racer_color_bit[n] = records->color_bit;
        }
        g_game_player_pads[n] = (u8)i;
        s_game_racer_model_flags[n] = 0;
        mem_copy_fast(&custom->racer, records, sizeof(GameRacerMachine));
        s_game_racer_records[n] = &custom->racer;
        custom++;
        n++;
    }
    g_game_player_num = (u8)n;
    g_game_settings.players = (u8)n;
}

/* Fills the race set-up block `settings` (NULL: g_game_settings) for the next race. With race kind
 * GAME_RACE_KIND_CUP `course` is the cup. Clears the per-racer tables (racer i: machine i). */
/* @orig main_rel 0x0003ED8C */
void game_setup_race(GameSettings* settings, u8 laps, u8 bonus_laps, u8 course, u8 next_mode, u8 racers,
                     u32 flags) {
    s32 i;

    if (settings == NULL) {
        settings = &g_game_settings;
    }
    settings->flags = flags;
    settings->laps = laps;
    settings->bonus_laps = bonus_laps;
    settings->race_kind = g_game_race_kind;
    if (g_game_race_kind == GAME_RACE_KIND_CUP) {
        settings->cup = course;
        settings->course = 0;
    } else {
        settings->cup = 0xFF;
        settings->course = course;
    }
    settings->next_mode = next_mode;
    settings->racers = racers;
    settings->players = 0;
    settings->target_time = 0;
    settings->booster_points_from = 0;
    settings->booster_points_step = 0;
    settings->points_bonus = 0;
    settings->speed_points_base = 1500;
    s_game_time_limit_set = 0;
    s_game_cpu_racers = 0;
    g_game_player_num = 0;
    s_game_demo_player_models = 1;
    for (i = 0; i < GAME_RACER_NUM; i++) {
        s_game_racer_color_bit[i] = 0x10;
        s_game_racer_machine[i] = (u8)i;
        s_game_racer_model_flags[i] = 0;
        s_game_racer_records[i] = NULL;
    }
    settings->result_racer = 0xFF;
    settings->result_first_racer = 0xFF;
}

/* Sets how many racers of a race without players load a player's model slots (title module 1, operation module 0). */
/* @orig main_rel 0x0003EF08 */
void game_set_demo_player_models(u8 value) { s_game_demo_player_models = value; }

/* Copies the race set-up block to `out` while a race is set up (or in the pilot point, winning,
 * title and interview modes); zeroes `out` otherwise. */
/* @orig main_rel 0x0003EF14 */
void game_get_settings(GameSettings* out) {
    if (s_game_race_active != 0 || g_game_mode == MD_PILOTPOINT || g_game_mode == MD_WINNING ||
        g_game_mode == MD_TITLE || g_game_mode == MD_INTERVIEW) {
        mem_copy_fast(out, &g_game_settings, sizeof(GameSettings));
    } else {
        mem_set_fast(out, 0, sizeof(GameSettings));
    }
}

/* Sets the kind of the next race (ignored while a race is set up). */
/* @orig main_rel 0x0003EF8C */
void game_set_race_kind(u8 kind) {
    if (s_game_race_active == 0) {
        g_game_race_kind = kind;
    }
}

/* Whether the race is over (a race is set up and it has ended or is ending). */
/* @orig main_rel 0x0003EFA8 */
s32 game_is_race_over(void) {
    if (s_game_race_over != 0 || (g_game_settings.flags & GAME_SETTINGS_FLAG_PAUSED) || s_game_menu_hold != 0) {
        if (s_game_race_active != 0) {
            return 1;
        }
    }
    return 0;
}

/* Starts a race inside the scene of a menu module: `func` is called with g_game_settings when the race is
 * set up; with main_heap the race uses the main heap (not the game heap). game_sub_update then runs it. */
/* @orig main_rel 0x0003EFF0 */
void game_sub_start(GameSetupFunc func, u8 main_heap) {
    s_game_sub_func = func;
    s_game_sub_main_heap = main_heap;
    s_game_sub_init = 1;
    s_game_sub_done = 0;
    s_game_sub_exit_func = NULL;
}

/* Sets the function game_exit calls with g_game_settings when the race of game_sub_start ends (the title module's
 * operation.c sets its race exit functions). */
/* @orig main_rel 0x0003F02C */
void game_sub_set_exit_func(GameSetupFunc func) { s_game_sub_exit_func = func; }

/* One frame of the race of game_sub_start: sets it up on the first call, runs and draws it; returns 1
 * once it has ended (game_exit was called). */
/* @orig main_rel 0x0003F038 */
s32 game_sub_update(void) {
    if (s_game_sub_done != 0) {
        return 1;
    }
    if (s_game_sub_init != 0) {
        game_init();
        s_game_sub_init = 0;
    }
    game_update();
    debug_set_mode_draw_flag();
    if (!(g_game_settings.flags & GAME_SETTINGS_FLAG_NO_DRAW)) {
        game_draw();
    }
    if (s_game_sub_done != 0) {
        game_exit();
        return 1;
    }
    return 0;
}

/* The race state (g_game_race_state, SMD_GAME_*; -1 before the race). */
/* @orig main_rel 0x0003F0C8 */
s16 game_get_race_state(void) { return g_game_race_state; }

/* The race times of a player (g_game_player_times[player], copied when his machine reached the goal); also his speed
 * in km/h (*speed) and g_game_screen_destroyed[player] (*count). */
/* @orig main_rel 0x0003F0D8 */
GamePlayerTimes* game_get_player_times(u8 player, f32* speed, u8* count) {
    *speed = g_game_player_speed[player];
    *count = g_game_screen_destroyed[player];
    return &g_game_player_times[player];
}

/* The laps of the race (GameSettings.laps), 0 while no race is set up. */
/* @orig main_rel 0x0003F114 */
u8 game_get_laps(void) {
    if (s_game_race_active != 0) {
        return g_game_settings.laps;
    }
    return 0;
}

/* The race kind of the race (GameSettings.race_kind, GAME_RACE_KIND_*), 0xFF while no race is set up. */
/* @orig main_rel 0x0003F13C */
u8 game_get_race_kind(void) {
    if (s_game_race_active != 0) {
        return g_game_settings.race_kind;
    }
    return 0xFF;
}

/* The same test as game_is_race_over (a second copy in the original). */
/* @orig main_rel 0x0003F164 */
s32 game_is_race_over_dup(void) {
    if (s_game_race_over != 0 || (g_game_settings.flags & GAME_SETTINGS_FLAG_PAUSED) || s_game_menu_hold != 0) {
        if (s_game_race_active != 0) {
            return 1;
        }
    }
    return 0;
}

/* Whether the race has ended (GAME_SETTINGS_FLAG_PAUSED while a race is set up); sound.c mutes the race
 * effects then. */
/* @orig main_rel 0x0003F1AC */
s32 game_race_ended(void) {
    if (s_game_race_active == 0) {
        return 0;
    }
    return (g_game_settings.flags >> 1) & 1;
}

/* In a cup race GameSettings.spare_machines ({5, 4, 3, 1} by the class, set by game_init; the race HUD of enemy_ctrl.c
 * prints it - apparently the spare machines), else -1. */
/* @orig main_rel 0x0003F1D4 */
s32 game_get_spare_machines(void) {
    if (g_game_settings.race_kind == GAME_RACE_KIND_CUP) {
        return g_game_settings.spare_machines;
    }
    return -1;
}

/* The course of the race (the course of the cup's current race in a cup). */
/* @orig main_rel 0x0003F1F8 */
u8 game_get_course(void) {
    if (g_game_settings.cup != 0xFF) {
        return (u8)sel_cup_get_course(g_game_settings.cup, g_game_settings.cup_race);
    }
    return g_game_settings.course;
}

/* The machine id of a racer (the replay records it). */
/* @orig main_rel 0x0003F23C */
u8 game_get_racer_machine(u8 racer) { return s_game_racer_machine[racer]; }

/* The colour bit of a racer (1 << colour variant). */
/* @orig main_rel 0x0003F250 */
u8 game_get_racer_color_bit(u8 racer) { return s_game_racer_color_bit[racer]; }

/* The slider setting of a racer: of his recorded machine (GameRacerMachine.slider) when he has one, else his
 * RaceSetup.slider. */
/* @orig main_rel 0x0003F264 */
u8 game_get_racer_slider(u8 racer) {
    if (s_game_racer_records[racer] != NULL) {
        return s_game_racer_records[racer]->slider;
    }
    return (u8)s_game_racer_slider[racer];
}

/* Ranks the racers by their points (race kind 0: the players by GameSettings.vs_points, which also become their
 * results' points and vs_wins their wins; else all racers by results[].points); equal points keep the order of
 * GameSettings.rank_order. Stores the racers in ranking order into GameSettings.total_order and each racer's place into
 * results[].prev_rank (and, outside race kind 0 before the cup's first race is set, into results[].rank). */
/* @orig main_rel 0x0003F2A0 */
void game_calc_total_ranking(void) {
    GameRacerResult* result;
    s32 count;
    s32 idx;
    s32 n;
    s32 j;
    s32 points;
    s32 other_points;
    s32 rank;
    u8 racer;
    u8 other;

    if (g_game_settings.race_kind == GAME_RACE_KIND_VS) {
        count = g_game_settings.players;
    } else {
        count = g_game_settings.racers;
    }
    for (n = 0, idx = 0; n < count; n++, idx++) {
        if (g_game_settings.race_kind == GAME_RACE_KIND_VS) {
            /* only the players */
            while (g_game_settings.rank_order[idx] >= count) {
                idx++;
            }
        }
        racer = g_game_settings.rank_order[idx];
        result = &g_game_settings.results[racer];
        rank = 0;
        if (g_game_settings.race_kind == GAME_RACE_KIND_VS) {
            points = (s32)g_game_settings.vs_points[racer];
            result->points = (u16)points;
            result->wins = g_game_settings.vs_wins[racer];
        } else {
            points = result->points;
        }
        for (j = 0; j < g_game_settings.racers; j++) {
            if (idx == j) {
                continue;
            }
            other = g_game_settings.rank_order[j];
            if (g_game_settings.race_kind == GAME_RACE_KIND_VS) {
                if (other >= count) {
                    continue;
                }
                other_points = (s32)g_game_settings.vs_points[other];
            } else {
                other_points = g_game_settings.results[other].points;
            }
            if (points < other_points) {
                rank++;
            } else if (points == other_points && idx > j) {
                rank++;
            }
        }
        g_game_settings.total_order[rank] = racer;
        result->prev_rank = (u8)rank;
        if (g_game_settings.cup_race == 0 && g_game_settings.race_kind != GAME_RACE_KIND_VS) {
            result->rank = (u8)rank;
        }
    }
}

/* The player on place rank of the race (GameSettings.rank_order[rank] when it is a player's machine, i.e. below the
 * number of players), else -1; face.c shows the faces of the players by it. */
/* @orig main_rel 0x0003F440 */
s32 game_get_player_at_rank(u8 rank) {
    u8 racer;

    if (rank > GAME_RACER_NUM - 1) {
        GAME_PANIC_AT("game.c", 9812, "Error: Rank is wrong.\n");
    }
    racer = g_game_settings.rank_order[rank];
    if (g_game_settings.players > racer) {
        return racer;
    }
    return -1;
}

/* Gives the next race a time limit (GAME_SETTINGS_FLAG_TIME_LIMIT at game_init): `time` seconds
 * (GameSettings.time_limit), the bonus time of the four checkpoints of a lap in seconds (checkpoint_bonus), which
 * shrinks by bonus_lap_dec seconds per lap (bonus_lap_decrease). The sel module (AX courses) and the story module
 * set it. */
/* @orig main_rel 0x0003F4B8 */
void game_set_time_limit(u16 time, u16 bonus0, u16 bonus1, u16 bonus2, u16 bonus3, u8 bonus_lap_dec) {
    g_game_settings.bonus_lap_decrease = bonus_lap_dec;
    g_game_settings.checkpoint_bonus[0] = (u16)(bonus0 * 60);
    g_game_settings.checkpoint_bonus[1] = (u16)(bonus1 * 60);
    s_game_time_limit_set = 1;
    g_game_settings.time_limit = (u16)(time * 60);
    g_game_settings.checkpoint_bonus[2] = (u16)(bonus2 * 60);
    g_game_settings.checkpoint_bonus[3] = (u16)(bonus3 * 60);
}

/* Queues the machine archives of the racers into the ARAM cache (outside a cup race, by the course view): from
 * "vehicle/" the common machine texture and per racer "<machine>_p.arc.lz" (a player's machine) or
 * "<machine>_e.arc.lz" (a computer machine). */
/* @orig main_rel 0x0003F4FC */
void game_request_racer_machines(void) {
    char name[32];
    char path[64]; /* port: 40 bytes on the console */
    const CarModelParams* params;
    s16 i;
    s32 common;

    archive_change_dir("vehicle/");
    load_request_file("carcmntex.tpl", LOAD_REQ_FILE);
    params = s_game_car_params;
    for (i = 0; i < g_game_settings.racers; i++) {
        common = 0;
        if (params->flags & CAR_MODEL_PARAMS_FLAG_COMMON) {
            common = 1;
        }
        if (params->flags & CAR_MODEL_PARAMS_FLAG_PLAYER) {
            sprintf(path, "%s_p.arc.lz", car_get_file_name(params->machine, name, common));
        } else {
            sprintf(path, "%s_e.arc.lz", car_get_file_name(params->machine, name, common));
        }
        load_request_file(path, LOAD_REQ_FILE);
        params++;
    }
    archive_change_dir("..");
}

/* Queues the files of the players' machines into the ARAM cache (not in the title and replay modes): each player's
 * pilot archive (smaller with more players), and from "vehicle/" the machine's model and its 4 colour textures (the
 * split-screen colours 4..7 with more than one player). */
/* @orig main_rel 0x0003F5F8 */
void game_request_player_machines(void) {
    u32 sizes[5] = {SEL_ROB_ARC_DETAIL_HIGH, SEL_ROB_ARC_DETAIL_HIGH, SEL_ROB_ARC_DETAIL_HIGH,
                    SEL_ROB_ARC_DETAIL_MEDIUM, SEL_ROB_ARC_DETAIL_MEDIUM};
    char tpl_name[64];
    char file_name[64];
    s16 first_color = 4;
    s16 color;
    s8 i;
    s8 machine;
    u32 size;

    if (g_game_settings.players == 1) {
        first_color = 0;
    }
    size = sizes[g_game_settings.players];
    if (g_game_mode == MD_TITLE || g_game_mode == MD_REPLAY) {
        return;
    }
    for (i = 0; i < g_game_settings.players; i++) {
        machine = (s8)s_game_racer_machine[i];
        if (machine > 40) {
            continue;
        }
        load_request_file(sel_rob_arc_path(machine, (s32)size), LOAD_REQ_FILE);
        avfile_change_dir("vehicle/");
        avfile_change_dir(car_get_file_name(machine, file_name, 0));
        for (color = first_color; color <= first_color + 3; color++) {
            load_request_file(car_get_tpl_name(machine, tpl_name, (u8)color, 0), LOAD_REQ_FILE);
        }
        avfile_change_dir("../../");
    }
}

/* Waits until the file loads and the sound streams are done. */
/* @orig main_rel 0x0003F75C */
void game_wait_loading(void) {
    while (load_is_loading() != 0 || som_is_busy() != 0) {
        load_update();
        reset_check();
        VIWaitForRetrace();
    }
}

/* Load call (load_request_call): stores the next free ARAM address of the load cache into *arg (a
 * g_game_aram_marks entry). */
/* @orig main_rel 0x0003F7A0 */
void game_load_call_mark_aram(void* arg) { *(u32*)arg = load_get_aram_next(); }

/* The frame count-down of the race state (s_game_state_timer). */
/* @orig main_rel 0x0003F7D0 */
s32 game_get_state_timer(void) { return s_game_state_timer; }

/* The number of machines ranked in the race: with GAME_SETTINGS_FLAG_RESTORE all racers (GameSettings.racers),
 * else the machines still racing or finished (racers_in_race). The race HUD and car_marker.c use it. */
/* @orig main_rel 0x0003F7E0 */
u8 game_get_ranked_racer_num(void) {
    if (g_game_settings.flags & GAME_SETTINGS_FLAG_RESTORE) {
        return g_game_settings.racers;
    }
    return g_game_settings.racers_in_race;
}

/* Sets the target time of the race's pilot points (GameSettings.target_time, PROGRESS_TIME format; the sel module sets
 * it for the AX courses). */
/* @orig main_rel 0x0003F800 */
void game_set_target_time(u32 time) { g_game_settings.target_time = time; }

/* Sets the booster pilot points: counted from Car.boost_count = first on (GameSettings.booster_points_from),
 * `points` per unit (GameSettings.booster_points_step holds points / 10). */
/* @orig main_rel 0x0003F810 */
void game_set_booster_points(u8 first, u32 points) {
    g_game_settings.booster_points_from = first;
    g_game_settings.booster_points_step = (u8)(points / 10);
}

/* Sets GameSettings.points_bonus: the placing, win and target pilot points are 1 + bonus / 4 times larger. */
/* @orig main_rel 0x0003F834 */
void game_set_points_bonus(u8 bonus) { g_game_settings.points_bonus = bonus; }

/* Sets the speed in km/h above which the top speed pilot points count (GameSettings.speed_points_base, 1500 by
 * default). */
/* @orig main_rel 0x0003F844 */
void game_set_top_speed_base(u16 speed) { g_game_settings.speed_points_base = speed; }

/* The number of players of the race. */
/* @orig main_rel 0x0003F854 */
u8 game_get_player_count(void) { return g_game_settings.players; }

/* Whether the race runs as its own scene (GAME_SETTINGS_FLAG_OWN_SCENE) or in the replay mode. */
/* @orig main_rel 0x0003F864 */
s32 game_is_own_scene_or_replay(void) {
    if ((g_game_settings.flags & GAME_SETTINGS_FLAG_OWN_SCENE) || g_game_mode == MD_REPLAY) {
        return 1;
    }
    return 0;
}

/* Ends the race at once, without waiting for a fade (s_game_end_now_due), towards GameSettings.next_mode (the title
 * module's operation.c leaves its races with it). */
/* @orig main_rel 0x0003F894 */
void game_end_now(void) {
    g_game_leaving = 1;
    s_game_next_mode = g_game_settings.next_mode;
    s_game_end_now_due = 1;
}

/* The heap of the race in its second block (s_game_heap3; ghost.c and the title module's operation.c allocate their
 * race data from it). */
/* @orig main_rel 0x0003F8C0 */
s32 game_get_sub_heap(void) { return s_game_heap3; }

/* Resets the wrong-way arrows of the views (game_setup_course and the race states). */
/* @orig main_rel 0x0003F8D0 */
void game_reset_arrows(void) {
    s_game_arrow_timer[0] = 0;
    s_game_arrow_timer[1] = 0;
    s_game_arrow_timer[2] = 0;
    s_game_arrow_timer[3] = 0;
}

/* The spare matrix of the mathutil block (MathutilScratch.spare_mtx; g_mtxa + 0x60 on the console). */
static inline MtxPtr game_spare_mtx(void) { return (MtxPtr)(void*)mathutil_scratch()->spare_mtx; }

/* "yajirushi_disp" (the arrow): while the machine a game view follows faces away from the course direction for more
 * than a second, fades in an arrow model (race models, model 33) in front of the camera that points along the
 * course, its texture scrolling. */
/* @orig main_rel 0x0003F8EC */
void game_event_arrow_draw(void* arg) {
    Vec v;
    Car* car;
    CarCourse* course;
    s32 frames;
    s32 alpha_frames;
    s16 rot_y;
    s16 rot_x;
    s16 target;
    u8 view;

    (void)arg;
    if (camera_get_state_mode() != 0) {
        return;
    }
    if ((s16)camera_get_current_view_kind() != 1) {
        return;
    }
    if (g_game_race_state >= SMD_GAME_RACE_RESULT) {
        return;
    }
    view = camera_get_current_view();
    target = camera_get_game_target(view);
    if (target == -1) {
        return;
    }
    car = car_get(target);
    if (car == NULL) {
        return;
    }
    if (car->flags & CAR_FLAG_OFF_COURSE) {
        return;
    }
    course = car_get_course(target);
    if (course == NULL) {
        return;
    }
    /* the machine's forward direction against the course direction */
    mathutil_mtxA_from_mtx(car->orientation);
    v.x = mathutil_scratch()->mtxa[0][2] * -1.0f;
    v.y = mathutil_scratch()->mtxa[1][2] * -1.0f;
    v.z = mathutil_scratch()->mtxa[2][2] * -1.0f;
    if (car->respawn_timer == 0 && mathutil_vec_dot_normalized(&v, &course->forward) < 0.5) {
        if (s_game_arrow_timer[view] < 110) {
            s_game_arrow_timer[view]++;
        }
    } else if (s_game_arrow_timer[view] != 0) {
        s_game_arrow_timer[view]--;
    }
    frames = s_game_arrow_timer[view] - 60;
    if (frames < 0) {
        alpha_frames = 0;
    } else if (frames > 20) {
        alpha_frames = 20;
    } else {
        alpha_frames = frames;
    }
    if (alpha_frames == 0) {
        return;
    }

    /* the direction to a point far ahead along the course, seen from the camera */
    v.x = course->forward.x * 1000000.0f;
    v.y = course->forward.y * 1000000.0f;
    v.z = course->forward.z * 1000000.0f;
    v.x = car->pos.x + v.x;
    v.y = car->pos.y + v.y;
    v.z = car->pos.z + v.z;
    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_tf_point(&v, &v);
    mathutil_vec_to_euler_xy(&v, &rot_x, &rot_y);
    mathutil_mtxA_from_translate_xyz(0.0f, (f32)(g_frame_counter % 15) / 14.0f, 0.0f);
    mathutil_mtxA_to_mtx(game_spare_mtx());
    mathutil_mtxA_from_translate_xyz(0.0f, -0.1f, -2.0f);
    mathutil_mtxA_rotate_y(rot_y);
    mathutil_mtxA_rotate_x(rot_x);
    mathutil_mtxA_rigid_inv_tf_tl(&v);
    mathutil_mtxA_rotate_z((s16)-mathutil_atan2(v.x, v.y));
    gxutil_load_mtxa();
    if (alpha_frames < 20) {
        objput_set_alpha((f32)alpha_frames / 20.0f);
    }
    objput_enable_custom_tex_mtx(1);
    objput_set_custom_tex_mtx(0, game_spare_mtx());
    objput_draw_model(g_game_extra_gma[GAME_EXTRA_GMA_RACE]->models[33].model);
    objput_enable_custom_tex_mtx(0);
}

/* Sets (ended != 0) or clears GAME_SETTINGS_FLAG_PAUSED, the flag of a race that has ended (game_race_ended,
 * game_is_race_over); the title module's operation.c sets it during the slow-motion captions of its controls
 * explanation replay. */
/* @orig main_rel 0x0003FBF4 */
void game_set_race_ended(s32 ended) {
    u32 flags = g_game_settings.flags & ~GAME_SETTINGS_FLAG_PAUSED;

    if (ended != 0) {
        flags = g_game_settings.flags | GAME_SETTINGS_FLAG_PAUSED;
    }
    g_game_settings.flags = flags;
}

/* The start countdown in frames (s_game_countdown). */
/* @orig main_rel 0x0003FC18 */
u16 game_get_countdown(void) { return (u16)s_game_countdown; }

/* Non-zero when the race is recorded as a replay. */
/* @orig main_rel 0x0003FC28 */
u32 game_has_replay(void) { return g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY; }

/* Whether a race is set up. */
/* @orig main_rel 0x0003FC38 */
u8 game_is_race_active(void) { return s_game_race_active; }

/* Non-zero when the race starts rolling (GAME_SETTINGS_FLAG_ROLLING_START). */
/* @orig main_rel 0x0003FC48 */
u32 game_is_rolling_start(void) { return g_game_settings.flags & GAME_SETTINGS_FLAG_ROLLING_START; }

/* Non-zero while the race runs behind the title module's card screen. */
/* @orig main_rel 0x0003FC58 */
u32 game_is_card_race(void) { return g_game_settings.flags & GAME_SETTINGS_FLAG_TITLE_CARD; }

/* Allows (enabled != 0) or forbids (GAME_SETTINGS_FLAG_NO_EFFECTS) the machine effects of effect.c; the game over
 * state and the title module's attract demo forbid them. */
/* @orig main_rel 0x0003FC68 */
void game_set_effects_enabled(s32 enabled) {
    u32 flags = g_game_settings.flags | GAME_SETTINGS_FLAG_NO_EFFECTS;

    if (enabled != 0) {
        flags = g_game_settings.flags & ~GAME_SETTINGS_FLAG_NO_EFFECTS;
    }
    g_game_settings.flags = flags;
}

/* Non-zero while GAME_SETTINGS_FLAG_NO_EFFECTS is set: effect.c starts no machine effects. */
/* @orig main_rel 0x0003FC8C */
u32 game_effects_disabled(void) { return g_game_settings.flags & GAME_SETTINGS_FLAG_NO_EFFECTS; }

/* The class of the race (RaceSetup.race_class, RACE_SETUP_CLASS_*). */
/* @orig main_rel 0x0003FC9C */
u8 game_get_class(void) { return (u8)g_race_setup.race_class; }

/* Adds flags that game_init ORs into GameSettings.flags of the next races (0 clears them; the sel module and the
 * replay module set them, game_exit clears them). */
/* @orig main_rel 0x0003FCB0 */
void game_add_extra_flags(u32 flags) {
    if (flags == 0) {
        s_game_extra_flags = 0;
    } else {
        s_game_extra_flags |= flags;
    }
}

/* Removes flags from the races' GameSettings.flags (game_init ANDs them with s_game_flags_mask; 0 lets all flags
 * through again). */
/* @orig main_rel 0x0003FCD4 */
void game_remove_extra_flags(u32 flags) {
    if (flags == 0) {
        s_game_flags_mask = 0xFFFFFFFFu;
    } else {
        s_game_flags_mask &= ~flags;
    }
}

/* Clears the points and placings of the cup results. */
/* @orig main_rel 0x0003FCF8 */
void game_reset_results(void) {
    s32 i;

    for (i = 0; i < 4; i++) {
        g_game_settings.vs_points[i] = 0;
        g_game_settings.vs_wins[i] = 0;
    }
    for (i = 0; i < GAME_RACER_RESULT_NUM; i++) {
        g_game_settings.results[i].rank = 0;
        g_game_settings.results[i].prev_rank = 0;
        g_game_settings.results[i].points = 0;
    }
    /* port: the console calls mmu_set_read_only(0x80000000, 0x2000, TRUE) here (the 8 KB of low-memory OS
     * globals); DBAT0 maps that range and takes precedence over the page table, so the protection has no effect
     * there either, and the low-memory globals do not exist natively (they are OS APIs) - left out like
     * _prolog.c's call. */
    PORT_NOTE("mmu_set_read_only of the console low-memory globals left out");
}

/* Starts the unlock notice after a Grand Prix, a story chapter, an interview or the winning scene when it has
 * something to tell: the tickets won, else the first of the staff ghost, the story chapter and the sound reward that
 * is not available yet, else the pilots, parts and AX courses; adds its update event ("ticket_control") to `list` and
 * its draw event ("disp_ticket_message") to `list2` and sets up its first message. */
/* @orig main_rel 0x0003FDA8 */
void game_notice_start(EventList* list, EventList* list2) {
    GameUnlockNotice* notice = &g_game_unlock_notice;
    EventList* prev;
    s32 show;

    if (notice->tickets != 0) {
        notice->kind = GAME_NOTICE_TICKETS;
    } else {
        if (notice->course == 0xFF) {
            show = 0;
        } else {
            show = ghost_staff_is_available(g_game_settings.course) != 0 ? 0 : 1;
        }
        if (show != 0) {
            notice->kind = GAME_NOTICE_STAFF_GHOST;
        } else {
            if (notice->next_chapter == 0xFF) {
                show = 0;
            } else {
                show = progress_is_story_chapter_available(notice->next_chapter & 0xF) != 0 ? 0 : 1;
            }
            if (show != 0) {
                notice->kind = GAME_NOTICE_STORY;
            } else {
                if (notice->sound_reward == 0xFF) {
                    show = 0;
                } else {
                    show = progress_has_reward(notice->sound_reward) != 0 ? 0 : 1;
                }
                if (show != 0) {
                    notice->kind = GAME_NOTICE_SOUND;
                } else if (notice->pilot_count + (notice->part_count + notice->ax_course_num) != 0) {
                    notice->kind = GAME_NOTICE_ITEMS;
                } else {
                    return;
                }
            }
        }
    }
    prev = event_set_list(list);
    event_add("ticket_control", game_event_notice_update, notice, 30);
    event_set_list(list2);
    event_add("disp_ticket_message", game_event_notice_draw, notice, 30);
    event_set_list(prev);
    notice->active = 1;
    game_notice_setup(notice);
}

/* game_notice_start with the race's event lists (s_game_event_list, s_game_event_list2); sel_static_disp.c's "to menu"
 * screen calls it after a time attack. Inlined in the original. */
/* @orig main_rel 0x0003FF90 */
void game_notice_start_in_race(void) { game_notice_start(s_game_event_list, s_game_event_list2); }

/* Whether the Diamond cup is (or becomes) available: it already is, or each of the cups 0..2 has been cleared in
 * one of the classes 1..3. */
/* @orig main_rel 0x0004017C */
s32 game_is_diamond_cup_unlockable(void) {
    s32 cup;
    s32 cleared1;
    s32 cleared2;
    s32 cleared3;

    if (progress_is_diamond_cup_unlocked() != 0) {
        return 1;
    }
    for (cup = 0; cup < 3; cup++) {
        cleared1 = progress_is_cup_cleared(1, (u8)cup);
        cleared2 = progress_is_cup_cleared(2, (u8)cup);
        cleared3 = progress_is_cup_cleared(3, (u8)cup);
        if (cleared1 == 0 && cleared2 == 0 && cleared3 == 0) {
            return 0;
        }
    }
    return 1;
}

/* Whether the Master class is (or becomes) available: it already is, or the cups 0..2 have been cleared in the
 * class 2. */
/* @orig main_rel 0x00040224 */
s32 game_is_master_class_unlockable(void) {
    if (progress_is_master_class_unlocked() != 0) {
        return 1;
    }
    if (progress_is_cup_cleared(2, 0) == 0) {
        return 0;
    }
    if (progress_is_cup_cleared(2, 1) == 0) {
        return 0;
    }
    return progress_is_cup_cleared(2, 2) != 0;
}

/* The bitmap category (bitmap_load_ctgr) of the venue of a course: its course name textures for "course_intro". */
/* @orig main_rel 0x000402A4 */
s16 game_get_venue_ctgr(s32 course) {
    u8 group = g_bg_venue_group[g_course_venue[course]];

    if (group == 0) {
        /* port: the original reads the two bytes in front of the table (0) */
        return 0;
    }
    return s_game_venue_ctgrs[group - 1];
}

/* Whether A was pressed on the controller of a player (with no players: START on controller 0); the race states
 * that wait for the player (course intro, race result, game over) go on then. */
/* @orig main_rel 0x000402D4 */
s32 game_a_pressed(void) {
    u8* pad;
    s32 n;

    if (g_game_settings.players != 0) {
        pad = g_game_player_pads;
        for (n = g_game_settings.players; n > 0; n--) {
            if (g_pad_buttons[*pad].pressed & PAD_BUTTON_A) {
                return 1;
            }
            pad++;
        }
    } else if (g_pad_buttons[0].pressed & PAD_BUTTON_START) {
        return 1;
    }
    return 0;
}

/* Whether START was pressed on the controller of a player (with no players: on controller 0); game_update opens
 * the pause menu then. */
/* @orig main_rel 0x00040354 */
s32 game_start_pressed(void) {
    u8* pad;
    s32 n;

    if (g_game_settings.players != 0) {
        pad = g_game_player_pads;
        for (n = g_game_settings.players; n > 0; n--) {
            if (g_pad_buttons[*pad].pressed & PAD_BUTTON_START) {
                return 1;
            }
            pad++;
        }
    } else if (g_pad_buttons[0].pressed & PAD_BUTTON_START) {
        return 1;
    }
    return 0;
}

/* Draws the contents of a question widget (kind 2, game_menu_widget_draw): the question (translated) and below it
 * the answers "YES" and "NO" in answer_colors[0] / [1], sliding into place with the fade; sizes the widget to the
 * question (at least 360 wide). */
/* @orig main_rel 0x000403D4 */
void game_menu_widget_draw_question(GameMenuWidget* widget) {
    const char* answers[2] = {"YES", "NO"};
    GXColor white = {0xFF, 0xFF, 0xFF, 0x00};
    const char* text;
    f32 fade;
    f32 text_h;
    f32 box_h;
    f32 offset;
    f32 slide;
    f32 alpha;
    s32 i;

    fade = widget->fade;
    text = lang_gettext(widget->text);
    font_print_reset();
    font_print_set_shadow();
    font_print_set_z(widget->z - 0.001f);
    font_print_set_align(FONT_ALIGN_CENTER);
    font_print_set_space_scale(0.4f);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_font(0x2A);
    font_print_set_scale(0.75f, 0.75f * widget->fade);
    widget->width = (f32)(s32)(150.0f + font_get_text_width(text));
    if (widget->width < 360.0f) {
        widget->width = 360.0f;
    }
    text_h = font_get_text_height(text);
    box_h = 30.0f + text_h;
    offset = text_h * 0.3f;
    widget->height = 90.0f + box_h;
    font_print_set_color(white);
    font_print_set_alpha(widget->fade);
    slide = 1.0f - fade;
    font_print_set_pos(widget->x, offset + ((widget->y - box_h) + slide * box_h));
    font_print(text);
    font_print_set_pos(widget->x, offset + ((widget->y - 10.0f) + 10.0f * slide));

    slide = 20.0f * fade;
    for (i = 0; i < 2; i++) {
        font_print_set_color(widget->answer_colors[i]);
        alpha = fade * ((f32)widget->answer_colors[i].a / 255.0f);
        if (alpha < 0.0f) {
            alpha = 0.0f;
        }
        font_print_set_alpha(alpha);
        font_print_set_pos((widget->x - 90.0f) + (f32)(i * 180), offset + (widget->y + slide));
        font_print(lang_gettext(answers[i]));
    }
}

/* Sets up a menu widget (shown, centred, 200 x 200). */
/* @orig main_rel 0x0004068C */
void game_menu_widget_init(GameMenuWidget* widget) {
    mem_set_fast(widget, 0, sizeof(GameMenuWidget));
    widget->z = 0.0006f;
    widget->color = (GXColor){0xFF, 0xFF, 0xFF, 0x96};
    widget->color2 = widget->color;
    widget->x = 320.0f;
    widget->y = 240.0f;
    widget->width = 200.0f;
    widget->height = 200.0f;
    widget->flags |= 1;
}

/* Updates a menu widget after its input (game_replay_pause_hook): kind 2 (a question) shows the chosen answer
 * (cursor 0: color2, the left one; 1: color, the right one) in yellow and fades the other one towards white with
 * alpha 150 by 20 per frame; every kind plays the cursor sound when the cursor moved (prev_cursor keeps the last
 * cursor), and the OK / back sound when it was answered with OK / cancelled, which hides it. Other kinds do nothing. */
/* @orig main_rel 0x00040710 */
void game_menu_widget_update(GameMenuWidget* widget) {
    const GXColor chosen = {0xFF, 0xF2, 0x00, 0xFF};
    const GXColor dim = {0xFF, 0xFF, 0xFF, 0x96};
    GXColor* other;

    switch (widget->kind) {
    case 2:
        widget->cursor &= 1;
        if (widget->cursor != 0) {
            widget->color = chosen;
            other = &widget->color2;
        } else {
            widget->color2 = chosen;
            other = &widget->color;
        }
        if (other->r < dim.r - 20) {
            other->r += 20;
        } else {
            other->r = dim.r;
        }
        if (other->g < dim.g - 20) {
            other->g += 20;
        } else {
            other->g = dim.g;
        }
        if (other->b < dim.b - 20) {
            other->b += 20;
        } else {
            other->b = dim.b;
        }
        if (other->a > dim.a + 20) {
            other->a -= 20;
        } else {
            other->a = dim.a;
        }
        /* fallthrough */
    case 0:
    case 1:
        if (widget->cursor != widget->prev_cursor) {
            sound_se_play_unmuted(GAME_SE_MENU_MOVE);
            widget->prev_cursor = widget->cursor;
        }
        if (widget->flags & GAME_MENU_WIDGET_OK) {
            sound_se_play_unmuted(GAME_SE_MENU_OK);
            widget->flags &= (u8)~(GAME_MENU_WIDGET_SHOWN | GAME_MENU_WIDGET_OK);
        } else if (widget->flags & GAME_MENU_WIDGET_CANCEL) {
            sound_se_play_unmuted(GAME_SE_MENU_BACK);
            widget->flags &= (u8)~(GAME_MENU_WIDGET_SHOWN | GAME_MENU_WIDGET_CANCEL);
        }
        break;
    default:
        break;
    }
}

/* "GameMenuWidgetDisp": fades the menu widget in (shown, flags bit 0) or out and draws its window frame (kind 0: the
 * size scaled with the fade; kind 1: the same, unless unk_20 is set; kind 2: game_menu_widget_draw_question draws its
 * contents, the height scaled with the fade). */
/* @orig main_rel 0x000408E8 */
void game_menu_widget_draw(GameMenuWidget* widget) {
    FontSprite sprite;
    f32 scale;
    s32 corner_w;
    s32 corner_h;
    s32 width = 0;  /* port: the original leaves the size undefined for kind 1 with unk_20 set */
    s32 height = 0;

    if (widget->flags & 1) {
        if (widget->fade < 0.92f) {
            widget->fade = widget->fade + 0.08f;
        } else {
            widget->fade = 1.0f;
        }
    } else if (widget->fade > 0.08f) {
        widget->fade = widget->fade - 0.08f;
    } else {
        widget->fade = 0.0f;
        return;
    }
    scale = 1.1f * widget->fade;
    if (scale > 1.0f) {
        scale = 1.0f;
    }
    switch (widget->kind) {
    case 1:
        if (widget->unk_20 != NULL) {
            break;
        }
        /* fallthrough */
    case 0:
        width = (s32)(widget->width * scale);
        height = (s32)(widget->height * scale);
        break;
    case 2:
        game_menu_widget_draw_question(widget);
        width = (s32)widget->width;
        height = (s32)(widget->height * scale);
        break;
    default:
        return;
    }
    sprite = g_font_sprite_default;
    sprite.x = widget->x;
    sprite.y = widget->y;
    sprite.z = widget->z;
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite.id = 2;
    sprite.alpha = widget->fade;
    corner_w = (s32)(3.0f * (18.0f * widget->fade));
    corner_h = (s32)(3.0f * (45.0f * widget->fade));
    if (corner_w > 18 || width > 18) {
        corner_w = 18;
    }
    if (corner_h > 45 || height > 45) {
        corner_h = 45;
    }
    sprite_put_frame_tiled(&sprite, corner_w, corner_h, width, height);
    font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
    font_print_clear_shadow();
}

/* The mission display state of the pause menu (s_game_mission_state): "Mission Display" sets it to 1; the story
 * module's pause hook (story_race_on_pause) opens its mission window then and steps it through its states. */
/* @orig main_rel 0x00040B14 */
u8* game_get_mission_state(void) { return &s_game_mission_state; }

/* The rival of the player: in race kind 5 g_race_mode.rival; in a cup race after its first race the first computer
 * machine of the cup's total ranking (GameSettings.total_order) that is not disqualified in the current race
 * (results[].placing[cup_race]); else (or when there is none) -1. car_marker.c marks it. */
/* @orig main_rel 0x00040B20 */
s32 game_get_rival(void) {
    const u8* order;
    u8 race;
    u8 players;
    u8 racer;
    s32 n;

    if (g_game_settings.race_kind == GAME_RACE_KIND_STORY) {
        return g_race_mode.rival;
    }
    if (g_game_settings.race_kind != GAME_RACE_KIND_CUP) {
        return -1;
    }
    race = g_game_settings.cup_race;
    if (race == 0) {
        return -1;
    }
    players = g_game_settings.players;
    order = g_game_settings.total_order;
    for (n = g_game_settings.racers; n > 0; n--) {
        racer = *order;
        if (racer >= players && g_game_settings.results[racer].placing[race] != GAME_RACER_PLACING_DISQUALIFIED) {
            return racer;
        }
        order++;
    }
    return -1;
}

/* Whether the pause menu is open (s_game_menu_item != -1); the live camera does not move then. */
/* @orig main_rel 0x00040BB4 */
s32 game_is_paused(void) { return s_game_menu_item != -1; }

/* port: ultrawide pictures (docs/WIDESCREEN.md; not in the original): the race scenes whose picture prog.c may widen.
 * The machine settings before a race (SMD_GAME_CUSTOMIZE) and the menus are 2D layouts and stay at the game's aspect. */
BOOL game_port_wide_scene(void) {
    if (s_game_race_active == 0) {
        return FALSE;
    }
    switch (g_game_race_state) {
        case SMD_GAME_COURSE_INTRO:
        case SMD_GAME_COURSE_VIEW:
        case SMD_GAME_RACE_START:
        case SMD_GAME_RACE:
        case SMD_GAME_RACE_RESULT:
        case SMD_GAME_FAIL_RESULT:
            return TRUE;
        default:
            return FALSE;
    }
}

/* Clears the count of the captures in ARAM (game_init). */
/* @orig main_rel 0x00040BD4 */
void game_clear_captures(void) { s_game_capture_count = 0; }

static void game_event_capture_store(void* arg);

/* The "game_capture" event (game_capture_start starts it): while the countdown runs it copies the frame into the
 * capture buffer every frame (a SCREFC_KIND_CAPTURE screen effect on the whole screen at half size) and counts down;
 * once the countdown is below s_game_capture_start while player 1's machine is a good subject (in MD_GAME: its size on
 * the screen is between GAME_CAPTURE_SIZE_MIN and GAME_CAPTURE_SIZE_MAX; in the other modes always), or when the
 * countdown runs out, game_event_capture_store stores the copy in the next frame. */
/* @orig main_rel 0x00040BE4 */
static void game_event_capture(void* arg) {
    ScreenEffectRect rect = {0, 0, 640, 480, 0, 0, 1};
    u8 good = 1;
    f32 size;
    u8 id;

    (void)arg;
    if (g_game_mode == MD_GAME) {
        /* (sic: machine SEL_MACHINE_NUM, the first custom machine, is measured as a stock one) */
        if (car_get(0)->machine > SEL_MACHINE_NUM) {
            size = car_model_get_screen_size(car_model_get(0), 0, 1, 0.5f);
        } else {
            size = car_model_get_screen_size(car_model_get(0), 0, 0, 0.5f);
        }
        if (size < GAME_CAPTURE_SIZE_MIN || size > GAME_CAPTURE_SIZE_MAX) {
            good = 0;
        }
    }
    if (s_game_capture_timer != 0) {
        id = screfc_set_mode(SCREFC_KIND_CAPTURE, &rect, FALSE);
        if (s_game_capture_buf == GAME_CAPTURE_BUF_LOGO) {
            screfc_set_image(id, 0, s_game_capture_logo_image);
        } else {
            screfc_set_image(id, 0, s_game_capture_buf);
        }
        s_game_capture_timer--;
        if ((s_game_capture_timer < s_game_capture_start && good) || s_game_capture_timer == 0) {
            event_change_func(game_event_capture_store);
        }
    }
}

/* The "game_capture" event after the capture (game_event_capture): copies the captured image into the next capture slot
 * in ARAM (game_get_capture_aram_addr), counts it (the count stops at GAME_CAPTURE_MAX, and is set to it when the slot
 * written starts at GAME_CAPTURE_ARAM_END or beyond) and ends. The logo buffer of the interview mode is given up
 * (s_game_capture_buf cleared). */
/* @orig main_rel 0x00040D44 */
static void game_event_capture_store(void* arg) {
    u32 aram = game_get_capture_aram_addr();
    void* image;

    (void)arg;
    if (s_game_capture_buf == GAME_CAPTURE_BUF_LOGO) {
        s_game_capture_buf = NULL;
        image = s_game_capture_logo_image;
    } else {
        image = s_game_capture_buf;
    }
    /* port: on the console the copy is already in this memory; natively GXCopyTex keeps it on the GPU, so it is read
     * back first (include/dolphin/gx.h GXPortCopyToMemory: the console's texels, of a picture widened for an
     * ultrawide screen the middle 16:9 part). Without a copy kept at `image` the memory stays as it was. */
    GXPortCopyToMemory(image, s_game_capture_size);
    ARQPostRequest(&s_game_capture_arq, 0, ARQ_TYPE_MRAM_TO_ARAM, ARQ_PRIORITY_HIGH, (uintptr_t)image, aram,
                   s_game_capture_size, NULL);
    s_game_capture_count++;
    if (s_game_capture_count > GAME_CAPTURE_MAX || aram >= GAME_CAPTURE_ARAM_END) {
        s_game_capture_count = GAME_CAPTURE_MAX;
    }
    event_end_self();
}

/* Starts a capture of the race (game_race_over_update: 300 frames; the interview module: 1): a countdown of `frames`
 * frames (at least GAME_CAPTURE_MIN_FRAMES) run by the "game_capture" event (game_event_capture). The capture is
 * allowed once the countdown is below s_game_capture_start: half of it plus a random part of the other half, but at
 * least GAME_CAPTURE_MIN_FRAMES frames after its start. In the interview mode the image goes into the memory of the
 * start-up logo. */
/* @orig main_rel 0x00040E08 */
void game_capture_start(u32 frames) {
    u32 half;

    if (g_game_mode == MD_INTERVIEW) {
        s_game_capture_buf = GAME_CAPTURE_BUF_LOGO;
    }
    s_game_capture_timer = frames;
    if (frames < GAME_CAPTURE_MIN_FRAMES) {
        s_game_capture_timer = GAME_CAPTURE_MIN_FRAMES;
    }
    half = s_game_capture_timer >> 1;
    s_game_capture_start = half + game_rand() % half;
    if (s_game_capture_start > s_game_capture_timer - GAME_CAPTURE_MIN_FRAMES) {
        s_game_capture_start = s_game_capture_timer - GAME_CAPTURE_MIN_FRAMES;
    }
    event_add("game_capture", game_event_capture, NULL, 1);
}

/* The number of captures in ARAM (the movie module shows them). */
/* @orig main_rel 0x00040ED4 */
u8 game_get_capture_count(void) { return s_game_capture_count; }

/* The ARAM address of the next capture: slot s_game_capture_count of GAME_CAPTURE_WIDTH x GAME_CAPTURE_HEIGHT I8
 * images (rounded up to 32 bytes) from GAME_CAPTURE_ARAM_BASE. */
/* @orig main_rel 0x00040EE4 */
u32 game_get_capture_aram_addr(void) {
    u32 size = (GXGetTexBufferSize(GAME_CAPTURE_WIDTH, GAME_CAPTURE_HEIGHT, GX_TF_I8, GX_FALSE, 0) + 31) & ~31u;

    return s_game_capture_count * size + GAME_CAPTURE_ARAM_BASE;
}

/* Frames in the current race state (s_game_state_frame; the course information of sel_static_disp.c animates by
 * it). */
/* @orig main_rel 0x00040F34 */
s32 game_get_state_frame(void) { return s_game_state_frame; }

/* Whether a "*_gap" event of the pause menu is counting down (s_game_gap_wait; the story module mutes its script
 * then). */
/* @orig main_rel 0x00040F44 */
u8 game_is_gap_waiting(void) { return s_game_gap_wait; }

/* Allocation function of game_load_common_models: the top of the extended memory. */
/* @orig main_rel 0x00040F54 */
static void* game_common_alloc(u32 size) { return alloc_ext_mem_top(size, 32); }

/* Loads the common models (g_common_gma) into the extended memory of development hardware; without it
 * they are not loaded. */
/* @orig main_rel 0x00040F78 */
void game_load_common_models(void) {
    AvLoadAllocFunc prev;

    if (!(g_av_flags & AV_FLAG_EXT_MEM_IN_ARENA)) {
        s_game_common_tpl = NULL;
        g_common_gma = NULL;
        return;
    }
    prev = avload_set_alloc_func(game_common_alloc);
    s_game_common_tpl = mdlload_tpl("init/common.tpl");
    g_common_gma = mdlload_gma("init/common.gma", s_game_common_tpl);
    avload_set_alloc_func(prev);
}

/* Queues the effect models into the ARAM cache. */
/* @orig main_rel 0x0004100C */
void game_request_efcmdl(void) {
    load_request_file("init/efcmdl.tpl", LOAD_REQ_FILE);
    load_request_file("init/efcmdl.gma", LOAD_REQ_FILE);
}

/* Loads the effect models (g_efcmdl_gma) unless they are loaded. */
/* @orig main_rel 0x00041048 */
void game_load_efcmdl(void) {
    if (g_efcmdl_gma == NULL) {
        s_game_efcmdl_tpl = mdlload_tpl("init/efcmdl.tpl");
        g_efcmdl_gma = mdlload_gma("init/efcmdl.gma", s_game_efcmdl_tpl);
    }
}

/* Frees the effect models (g_efcmdl_gma, game_load_efcmdl). */
/* @orig main_rel 0x000410A0 */
void game_free_efcmdl(void) {
    if (g_efcmdl_gma != NULL) {
        avload_free_gma(g_efcmdl_gma);
        g_efcmdl_gma = NULL;
    }
    if (s_game_efcmdl_tpl != NULL) {
        avload_free_tpl(s_game_efcmdl_tpl);
        s_game_efcmdl_tpl = NULL;
    }
}

/* Queues the files of the archive g_game_extra_gma[index] into the ARAM cache. */
/* @orig main_rel 0x00041104 */
void game_request_extra_gma(s32 index) { game_request_model_files(index, s_game_extra_paths[index]); }

/* Queues "<base>.tpl" and "<base>.gma" into the ARAM cache (`index` is not used). */
/* @orig main_rel 0x00041134 */
void game_request_model_files(s32 index, const char* base) {
    char path[128];

    (void)index;
    sprintf(path, "%s.tpl", base);
    load_request_file(path, LOAD_REQ_FILE);
    sprintf(path, "%s.gma", base);
    load_request_file(path, LOAD_REQ_FILE);
}

/* Loads the archive g_game_extra_gma[index] (unless that file is loaded there already). */
/* @orig main_rel 0x000411A4 */
void game_load_extra_gma(s32 index) { game_load_model_files(index, s_game_extra_paths[index]); }

/* Loads "<base>.gma" with its textures "<base>.tpl" into g_game_extra_gma[index], freeing what was
 * loaded there, unless the same file is loaded there already. */
/* @orig main_rel 0x000411D4 */
void game_load_model_files(s32 index, const char* base) {
    char gma_path[128];
    char tpl_path[128];
    s32 entrynum;

    sprintf(gma_path, "%s.gma", base);
    entrynum = DVDConvertPathToEntrynum(gma_path);
    if (g_game_extra_gma[index] != NULL && entrynum == s_game_extra_entrynum[index]) {
        return;
    }
    game_free_extra_gma(index);
    s_game_extra_entrynum[index] = entrynum;
    sprintf(tpl_path, "%s.tpl", base);
    s_game_extra_tpl[index] = mdlload_tpl(tpl_path);
    g_game_extra_gma[index] = mdlload_gma(gma_path, s_game_extra_tpl[index]);
}

/* Frees the archive g_game_extra_gma[index]. */
/* @orig main_rel 0x000412A0 */
void game_free_extra_gma(s32 index) {
    if (s_game_extra_tpl[index] != NULL) {
        avload_free_tpl(s_game_extra_tpl[index]);
    }
    if (g_game_extra_gma[index] != NULL) {
        avload_free_gma(g_game_extra_gma[index]);
    }
    s_game_extra_tpl[index] = NULL;
    g_game_extra_gma[index] = NULL;
    s_game_extra_entrynum[index] = -1;
}

/* Relocates a name list loaded from a file in place (once; bit 31 of count marks it): on the console the count + 1
 * words after count (the names and one motion per name) are offsets from the list and become pointers.
 * port: the native MotNameList is built with real pointers by the loaders of the ".mta" files (mot_mta_load,
 * main/mta_file.h: rob.c main_rel 0x9617C, background.c main_rel 0x9D420), so only the relocated flag is set
 * here; the callers (main_rel 0x9617C, 0x41C18, 0x426E4) are unchanged. */
/* @orig main_rel 0x00041328 */
void mot_name_list_relocate(MotNameList* list) {
    if (list->count & MOT_NAME_LIST_RELOCATED) {
        return;
    }
    PORT_NOTE("the pointers of the native MotNameList are real already (main/mta_file.h)");
    list->count |= MOT_NAME_LIST_RELOCATED;
}

/* The name number `index` of a name list (NULL when there is no such name). */
/* @orig main_rel 0x00041418 */
const char* mot_name_list_get(const MotNameList* list, u32 index) {
    const char* name = list->names;

    if (index >= (list->count & ~MOT_NAME_LIST_RELOCATED)) {
        return NULL;
    }
    while (index != 0) {
        name += strlen(name) + 1;
        index--;
    }
    return name;
}

/* The number of the name `name` in a name list, -1 when it is not in the list. */
/* @orig main_rel 0x00041488 */
s32 mot_name_list_find(const MotNameList* list, const char* name) {
    u32 count = list->count & ~MOT_NAME_LIST_RELOCATED;
    const char* entry = list->names;
    u32 i;

    for (i = 0; i < count; i++) {
        if (strcmp(name, entry) == 0) {
            return (s32)i;
        }
        entry += strlen(entry) + 1;
    }
    return -1;
}
