/* story_mode.c - the story mode module (fze.story.rel, source file "story_mode.c", the file name of its
 * allocations): the scenes of the story mode (s_scenes: the chapter select, the mission screen, the story race,
 * the rewards of a first clear, the movies between the chapters and the ending), the chapter table
 * (s_story_chapters, StoryChapter) and the interpreter of the scenario scripts that drive the story races
 * (story_script_main on StoryScriptState and StoryScriptRunner; the scripts themselves are the g_story_ch*_script*
 * tables at the end of this file). Entry point: story_prolog (module table, dol/modules.c), which installs the
 * driver hooks story_frame, story_run_tasks and story_scene_start; story_race_setup installs the race hooks of
 * GameSettings (story_race_on_start and the others). The declarations and the script commands are in
 * story/story_mode.h, and docs/ARCHITECTURE.md tells how main.rel loads the menu modules. */
/* Subsystem document: docs/game/menus.md */
/* clang-format off */
#include "game.h"
#include "story/story_mode.h"
#include "dol/avfile.h"
#include "dol/disc_texts.h"
#include "dol/main.h"
#include "dol/osalloc.h"
#include "dol/screen2d.h"
#include "main/_prolog.h"
#include "main/alloc.h"
#include "main/archive.h"
#include "main/bitmap.h"
#include "main/burner.h"
#include "main/camera.h"
#include "main/car.h"
#include "main/driver.h"
#include "main/game_c.h"
#include "main/light.h"
#include "main/load.h"
#include "main/memcard.h"
#include "main/sound.h"
#include "main/spline.h"
#include "main/background.h"
#include "main/coli.h"
#include "main/enemy_ctrl.h"
#include "main/font.h"
#include "main/phys.h"
#include "main/prog.h"
#include "main/relocation.h"
#include "main/reset.h"
#include "main/sel_static_disp.h"
#include "main/som.h"
#include "main/stcoli.h"
#include "dol/avdisp_mat.h"
#include "dol/gxutil.h"
#include "dol/mathutil.h"
#include "dol/mathutil_ext.h"
#include "dol/main_data.h"
#include "dolphin/vi.h"
#include "main/ghost.h"
/* clang-format on */

/* ---------------------------------------------------------------------------------------------- */
/* Constants                                                                                      */
/* ---------------------------------------------------------------------------------------------- */

/* Menu sounds (the same as the sel module's). */
#define STORY_SE_CURSOR 0xA9010000u /* a cursor moved */
#define STORY_SE_DECIDE 0xA9010100u /* decided */
#define STORY_SE_CANCEL 0xA9010200u /* went back */

/* Music of the chapter select and the mission screen (sound_bgm_play). */
#define STORY_BGM_MENU 0x2E

/* The first story course (StoryChapter.stage of chapter 1 is 0x25): s_stage_ctgrs is indexed by
 * stage - STORY_STAGE_FIRST, clamped to 0..STORY_STAGE_CTGR_NUM - 1. */
#define STORY_STAGE_FIRST 0x24
#define STORY_STAGE_CTGR_NUM 10

/* The frames a chosen action waits (s_exit_timer) and the fade it starts. */
#define STORY_EXIT_FRAMES 32
#define STORY_FADE_FRAMES 30

/* The slide-in panel of the chapter select and the mission screen (s_panel_pos 0..200). */
#define STORY_PANEL_OPEN 200
#define STORY_PANEL_SPEED 10

/* The mission text scroll of the mission screen (s_text_pos, from 360 down to -101). */
#define STORY_TEXT_START 360
#define STORY_TEXT_SPEED (-4)
#define STORY_TEXT_END (-101)

/* s_mode: what the chapter select / mission screen does. */
#define STORY_MODE_NONE 0    /* mission screen */
#define STORY_MODE_CHAPTER 1 /* the chapter is chosen */
#define STORY_MODE_LEVEL 2   /* the difficulty is chosen */
#define STORY_MODE_START 3   /* the chapter starts (after s_exit_timer) */
#define STORY_MODE_BACK 4    /* back to the menus (after s_exit_timer) */

/* g_race_mode.save_state: the memory card save of the story progress. */
#define STORY_SAVE_REQUESTED 1 /* the chapter select starts the automatic save */
#define STORY_SAVE_RUNNING 2

/* The race results of game.c (game_get_race_state after the race has ended) the story race looks at. */
#define STORY_RACE_END_WON SMD_GAME_RACE_RESULT      /* 42 */
#define STORY_RACE_END_GAMEOVER SMD_GAME_FAIL_RESULT /* 43 */

/* Pilots (machines) a cleared chapter can unlock (story_next_init). */
#define STORY_PILOT_CH9_LEVEL0 30 /* chapter 9 cleared on difficulty 0 */
#define STORY_PILOT_ALL_LEVEL1 34 /* every chapter cleared on difficulty 1 */

/* The value s_load_buffer has while no buffer is allocated. */
#define STORY_LOAD_BUFFER_NONE ((void*)(uintptr_t)-1)

/* The frames the pause menu takes to open and to close (s_pause_timer), and game.c's pause states (the byte
 * game_get_mission_state points at) the pause hook handles. */
#define STORY_PAUSE_FRAMES 10
#define STORY_PAUSE_OPEN 1 /* START was pressed */
#define STORY_PAUSE_SHOWN 2
#define STORY_PAUSE_CLOSING 3

/* story_race_on_start sets s_exit_timer to it (nothing reads it during the race). */
#define STORY_RACE_INTRO_FRAMES 420

/* The plain image of the full-screen sprites. */
#define STORY_BMP_PLAIN BITMAP_ID(0, 0x12)

/* FontSprite.flags of a sprite centred on x and y. */
#define STORY_SPRITE_CENTERED SPRITE_ALIGN(SPRITE_ALIGN_CENTER, SPRITE_ALIGN_CENTER)

/* ---------------------------------------------------------------------------------------------- */
/* Data                                                                                           */
/* ---------------------------------------------------------------------------------------------- */

/* .data 0xBC10 .. 0xBC1F (between the scripts of chapters 4 and 5): what chapter 5's scripts hand to background.c
 * (STORY_ACT_LINKS 5, g_story_links.bg_time_offset: applied once to BackgroundWork.time_offset), per difficulty
 * and a last one. */
static f32 s_story_ch5_bg_time_offsets[4] = {4.25f, -0.75f, -5.75f, 0.2f};

/* .data 0x0 .. 0x12E68: the scenario scripts of the chapters (StoryChapter.scripts): at the end of this file. */

/* .data 0x12E68: the event running the race's scenario script (story_script_main), -1: none. */
static s32 s_script_event = -1;
/* .data 0x12E6C: the event drawing the script's overlays (story_script_disp), -1: none. */
static s32 s_script_disp_event = -1;
/* .data 0x12E70: the event drawing the pause menu (story_pause_menu_disp), -1: none. */
static s32 s_pause_event = -1;
/* .data 0x12E74: a temporary load buffer (story_sel_scn_init), freed by the load callback story_load_buffer_free. */
static void* s_load_buffer = STORY_LOAD_BUFFER_NONE;
/* .data 0x12E78: the s_mode the chapter select switches to once its panel has closed, -1: none. */
static s32 s_next_mode = -1;

/* The movie names and place labels of the chapter table and chapter 0's mission word (.data 0x12E7C .. 0x13A13,
 * between the chapters' texts). port: the chapters' titles, synopses and mission texts are not part of the
 * program: the application reads them from the player's fze.story.rel at start (dol/disc_texts.h), and the
 * table below points at them by their console .data offsets (STORY_TEXT). */
static const char s_movie_after_ch0[] = "movie/story00";
static const char s_place_none[] = "";
static const char s_mission_ch0[] = "start";
static const char s_movie_before_ch1[] = "movie/story01A";
static const char s_movie_after_ch1[] = "movie/story01B";
static const char s_place_ch1[] = "MUTE CITY\nVIRTUAL CIRCUIT";
static const char s_movie_before_ch2[] = "movie/story02A";
static const char s_movie_after_ch2[] = "movie/story02B";
static const char s_place_under_construction[] = "UNDER\nCONSTRUCTION";
static const char s_movie_before_ch3[] = "movie/story03A";
static const char s_movie_after_ch3[] = "movie/story03B";
static const char s_movie_before_ch4[] = "movie/story04A";
static const char s_movie_after_ch4[] = "movie/story04B";
static const char s_movie_before_ch5[] = "movie/story05A";
static const char s_movie_after_ch5[] = "movie/story05B";
static const char s_movie_before_ch6[] = "movie/story06A";
static const char s_movie_after_ch6[] = "movie/story06B";
static const char s_movie_before_ch7[] = "movie/story07A";
static const char s_movie_after_ch7[] = "movie/story07B";
static const char s_movie_before_ch8[] = "movie/story08A";
static const char s_movie_after_ch8[] = "movie/story08B";
static const char s_movie_before_ch9[] = "movie/story09A";
static const char s_movie_after_ch9[] = "movie/story09B";

/* s_stage_ctgrs (.data 0x13A14): the sprite category of each story course (index: see
 * story_stage_ctgr). */
static const s32 s_stage_ctgrs[STORY_STAGE_CTGR_NUM] = {
    0xA4, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8, 0xA9, 0xAA, 0xAB, 0xAC,
};

/* .data 0x13A3C */
static const char s_file_name[] = "story_mode.c";

/* s_scenes (.data 0x13A58): the scenes, indexed by g_game_submode - SMD_STORY_TOP. */
static const StoryScene s_scenes[SMD_STORY_BOTTOM - SMD_STORY_TOP + 1] = {
    {"SMD_STORY_TOP", submode_error_init, submode_error_update, submode_error_exit},
    {"SMD_STORY_START", story_start_init, story_start_update, story_start_exit},
    {"SMD_STORY_SEL_SCN", story_sel_scn_init, story_sel_scn_update, story_sel_scn_exit},
    {"SMD_STORY_OPENING", story_opening_init, story_opening_update, story_opening_exit},
    {"SMD_STORY_MISSION", story_mission_init, story_mission_update, story_mission_exit},
    {"SMD_STORY_CAR_SETTING", story_car_setting_init, story_car_setting_update, story_car_setting_exit},
    {"SMD_STORY_RACE_START", story_race_start_init, story_race_start_update, story_race_start_exit},
    {"SMD_STORY_RACE", story_race_init, story_race_update, story_race_exit},
    {"SMD_STORY_RACE_RESULT", story_race_result_init, story_race_result_update, story_race_result_exit},
    {"SMD_STORY_RACE_FALLOUT", submode_error_init, submode_error_update, submode_error_exit},
    {"SMD_STORY_RACE_BROKEN", submode_error_init, submode_error_update, submode_error_exit},
    {"SMD_STORY_NEXT", story_next_init, story_next_update, story_next_exit},
    {"SMD_STORY_FAIL", submode_error_init, submode_error_update, submode_error_exit},
    {"SMD_STORY_MOVIE", story_movie_init, story_movie_update, story_movie_exit},
    {"SMD_STORY_ENDING", story_ending_init, story_ending_update, story_ending_exit},
    {"SMD_STORY_AFT_ENDING", story_aft_ending_init, story_aft_ending_update, story_aft_ending_exit},
    {"SMD_STORY_GAMEOVER", story_gameover_init, story_gameover_update, story_gameover_exit},
    {"SMD_STORY_DMY1", submode_error_init, submode_error_update, submode_error_exit},
    {"SMD_STORY_BOTTOM", submode_error_init, submode_error_update, submode_error_exit},
};

/* clang-format off */
/* The same text in every language of the chapter table. */
#define STORY_LANGS(text) {text, text, text, text, text}
/* The mission texts of the three difficulties, the same in every language. */
#define STORY_MISSIONS(l0, l1, l2) {{l0, l1, l2}, {l0, l1, l2}, {l0, l1, l2}, {l0, l1, l2}, {l0, l1, l2}}
/* clang-format on */

/* s_story_chapters (.rodata 0x0): the chapters. The titles, mission texts and synopses (colour codes
 * "/bcRRGGBBAA/") are the same in every language, as on the console. */
static const StoryChapter s_story_chapters[STORY_CHAPTER_NUM] = {
    {0,
     0x00,
     {0, 0},
     STORY_LANGS(STORY_TEXT(0x12E7C)),
     NULL,
     s_movie_after_ch0,
     {NULL, NULL, NULL, NULL},
     s_place_none,
     STORY_MISSIONS(s_mission_ch0, s_mission_ch0, s_mission_ch0),
     STORY_LANGS(STORY_TEXT(0x12ED4))},
    {1,
     0x25,
     {0, 0},
     STORY_LANGS(STORY_TEXT(0x12F58)),
     s_movie_before_ch1,
     s_movie_after_ch1,
     {g_story_ch1_script0, g_story_ch1_script1, g_story_ch1_script2, g_story_ch1_script3},
     s_place_ch1,
     STORY_MISSIONS(STORY_TEXT(0x12FCC), STORY_TEXT(0x13034), STORY_TEXT(0x13034)),
     STORY_LANGS(STORY_TEXT(0x1309C))},
    {2,
     0x26,
     {0, 0},
     STORY_LANGS(STORY_TEXT(0x130F4)),
     s_movie_before_ch2,
     s_movie_after_ch2,
     {g_story_ch2_script0, g_story_ch2_script1, g_story_ch2_script2, g_story_ch2_script3},
     s_place_under_construction,
     STORY_MISSIONS(STORY_TEXT(0x13168), STORY_TEXT(0x13168), STORY_TEXT(0x13168)),
     STORY_LANGS(STORY_TEXT(0x1319C))},
    {3,
     0x27,
     {0, 0},
     STORY_LANGS(STORY_TEXT(0x131F4)),
     s_movie_before_ch3,
     s_movie_after_ch3,
     {g_story_ch3_script0, g_story_ch3_script1, g_story_ch3_script2, g_story_ch3_script3},
     s_place_under_construction,
     STORY_MISSIONS(STORY_TEXT(0x13250), STORY_TEXT(0x13250), STORY_TEXT(0x13250)),
     STORY_LANGS(STORY_TEXT(0x13268))},
    {4,
     0x28,
     {0, 0},
     STORY_LANGS(STORY_TEXT(0x132D4)),
     s_movie_before_ch4,
     s_movie_after_ch4,
     {g_story_ch4_script0, g_story_ch4_script1, g_story_ch4_script2, g_story_ch4_script3},
     s_place_under_construction,
     STORY_MISSIONS(STORY_TEXT(0x13334), STORY_TEXT(0x13334), STORY_TEXT(0x13334)),
     STORY_LANGS(STORY_TEXT(0x13384))},
    {5,
     0x29,
     {0, 0},
     STORY_LANGS(STORY_TEXT(0x133EC)),
     s_movie_before_ch5,
     s_movie_after_ch5,
     {g_story_ch5_script0, g_story_ch5_script1, g_story_ch5_script2, g_story_ch5_script3},
     s_place_under_construction,
     STORY_MISSIONS(STORY_TEXT(0x1343C), STORY_TEXT(0x1348C), STORY_TEXT(0x134DC)),
     STORY_LANGS(STORY_TEXT(0x1352C))},
    {6,
     0x2A,
     {0, 0},
     STORY_LANGS(STORY_TEXT(0x13574)),
     s_movie_before_ch6,
     s_movie_after_ch6,
     {g_story_ch6_script0, g_story_ch6_script1, g_story_ch6_script2, g_story_ch6_script3},
     s_place_under_construction,
     STORY_MISSIONS(STORY_TEXT(0x135CC), STORY_TEXT(0x1361C), STORY_TEXT(0x1366C)),
     STORY_LANGS(STORY_TEXT(0x136BC))},
    {7,
     0x2B,
     {0, 0},
     STORY_LANGS(STORY_TEXT(0x13724)),
     s_movie_before_ch7,
     s_movie_after_ch7,
     {g_story_ch7_script0, g_story_ch7_script1, g_story_ch7_script2, g_story_ch7_script3},
     s_place_under_construction,
     STORY_MISSIONS(STORY_TEXT(0x1377C), STORY_TEXT(0x1377C), STORY_TEXT(0x1377C)),
     STORY_LANGS(STORY_TEXT(0x1379C))},
    {8,
     0x2C,
     {0, 0},
     STORY_LANGS(STORY_TEXT(0x137F4)),
     s_movie_before_ch8,
     s_movie_after_ch8,
     {g_story_ch8_script0, NULL, g_story_ch8_script2, g_story_ch8_script3},
     s_place_under_construction,
     STORY_MISSIONS(STORY_TEXT(0x13854), STORY_TEXT(0x13854), STORY_TEXT(0x13854)),
     STORY_LANGS(STORY_TEXT(0x138A4))},
    {9,
     0x2D,
     {0, 0},
     STORY_LANGS(STORY_TEXT(0x1390C)),
     s_movie_before_ch9,
     s_movie_after_ch9,
     {g_story_ch9_script0, g_story_ch9_script1, g_story_ch9_script2, g_story_ch9_script3},
     s_place_under_construction,
     STORY_MISSIONS(STORY_TEXT(0x1396C), STORY_TEXT(0x1396C), STORY_TEXT(0x1396C)),
     STORY_LANGS(STORY_TEXT(0x139BC))},
};

#undef STORY_LANGS
#undef STORY_MISSIONS

/* .bss (one block in the original, addressed from its start) */
static void* s_light_work;              /* 0x00: the light registry buffer (light_init) */
static s32 s_exit_timer;                /* 0x04: frames until the chosen action (s_mode) is carried out */
static s32 s_pause_timer;               /* 0x08: a countdown of the pause menu (story_race_on_pause) */
static s32 s_frame_count;               /* 0x0C: frames since the module started (story_frame); reset
                                           when the difficulty changes */
static RaceMode* s_story;               /* 0x10: g_race_mode, the story state */
static const StoryChapter* s_chapter;   /* 0x14: the chapter being played */
static EventList* s_tasks;              /* 0x18: event list run by story_run_tasks unless paused */
static EventList* s_tasks2;             /* 0x1C: event list run every frame (displays) */
static s32 s_first_race;                /* 0x20: set by story_prolog, cleared by the first race set-up */
static s32 s_tasks_paused;              /* 0x24: non-zero: s_tasks is not run */
static s32 s_panel_pos;                 /* 0x28: the slide-in panel, 0 (closed) .. STORY_PANEL_OPEN */
static s32 s_panel_speed;               /* 0x2C: added to s_panel_pos every frame, 0: still */
static s32 s_mode;                      /* 0x30: STORY_MODE_* */
static s32 s_left_timer;                /* 0x34: frames the left arrow stays lit */
static s32 s_right_timer;               /* 0x38: frames the right arrow stays lit */
static s32 s_text_pos;                  /* 0x3C: the mission text scroll */
static s32 s_text_speed;                /* 0x40: added to s_text_pos every frame, 0: still */
static s32 s_mini_stage_event;          /* 0x44: the course preview event (sel_mini_stage_start) */
static StoryScriptState s_script_state; /* 0x48: the variables of the race's scenario script */
/* .bss 0x29C (a 0x16C4-byte block of which only the first two words are used) */
static s32 s_race_ended;          /* 0x29C: the scenario has ended (story_race_on_result) */
static u32 s_race_settings_flags; /* 0x2A0: GameSettings.flags of the race (the frame hook; not read) */
/* .bss 0x1960 */
static StoryScriptRunner s_script; /* the scenario script interpreter */

/* ---------------------------------------------------------------------------------------------- */
/* Helpers (inlined in the original)                                                              */
/* ---------------------------------------------------------------------------------------------- */

/* The buttons of the story player's controller (g_race_mode.main_port, read as a signed byte). */
static inline PadButtons* story_pad(void) { return &g_pad_buttons[(s8)s_story->main_port]; }

/* The sprite category of the course `stage` (s_stage_ctgrs). */
static inline s32 story_stage_ctgr(s8 stage) {
    s32 i = stage - STORY_STAGE_FIRST;

    if (i < 0) {
        i = 0;
    } else if (i > STORY_STAGE_CTGR_NUM - 1) {
        i = STORY_STAGE_CTGR_NUM - 1;
    }
    return s_stage_ctgrs[i];
}

/* 0x80000000 >> n as the console computes it (srw: 0 for n & 0x20). */
static inline u32 story_bit(u32 n) { return (n & 0x20) ? 0 : 0x80000000u >> (n & 0x1F); }

/* An angle (0x10000 = one turn) going once around every `period` frames of `counter`. */
static inline s16 story_blink_angle(s32 counter, s32 period) {
    return (s16)(s32)(65536.0f * (f32)(counter % period) / (f32)period);
}

/* story_blink_angle a quarter turn ahead. */
static inline s16 story_blink_angle_q(s32 counter, s32 period) {
    return (s16)(s32)(16384.0f + 65536.0f * (f32)(counter % period) / (f32)period);
}

/* The machines an action on machines works on (args[0]: STORY_CARS_ALL, STORY_CARS_ENEMIES or a machine). */
static inline void story_script_cars(const StoryScriptRunner* runner, s32 sel, s32* first, s32* last) {
    if (sel == STORY_CARS_ALL) {
        *last = runner->racers - 1;
        *first = 0;
    } else if (sel == STORY_CARS_ENEMIES) {
        *last = runner->racers - 1;
        *first = 1;
    } else {
        *last = sel;
        *first = sel;
    }
}

/* The default parameters of a movie of the movie mode (g_main_state); the callers change some. */
static inline void story_movie_set_defaults(void) {
    g_main_state.movie_skip_buttons = MAIN_MOVIE_SKIP_A | MAIN_MOVIE_SKIP_B | MAIN_MOVIE_SKIP_START;
    g_main_state.movie_language = (u8)g_language;
    g_main_state.movie_ruby = 1;
    g_main_state.movie_background = 0;
    g_main_state.movie_mode = 0;
    g_main_state.movie_width = 640;
    g_main_state.movie_height = 336;
    g_main_state.movie_x = 0;
    g_main_state.movie_y = 0;
    g_main_state.movie_scale_x = 1.0f;
    g_main_state.movie_scale_y = 1.0f;
    g_main_state.movie_overlay = 0;
    g_main_state.movie_pad = -1;
    g_main_state.movie_volume = -1;
    g_main_state.movie_skip_button = 0;
}

/* ---------------------------------------------------------------------------------------------- */
/* Module                                                                                         */
/* ---------------------------------------------------------------------------------------------- */

/* Module start: the event lists, the light registry and the driver hooks; picks the scene to start
 * with from where the module was left (g_race_mode.start_submode) and from what ran in between. */
/* @orig story 0x00000000 */
void story_prolog(void) {
    s_story = &g_race_mode;
    s_chapter = &s_story_chapters[s_story->kind];
    s_story->machine = 6;
    print_clear();
    /* port: the console allocates 0x5CC bytes, EVENT_LIST_SIZE(4) with the console layout. */
    s_tasks = alloc_malloc(g_main_heap, (u32)EVENT_LIST_SIZE(4), s_file_name, 333);
    s_tasks2 = alloc_malloc(g_main_heap, (u32)EVENT_LIST_SIZE(4), s_file_name, 334);
    event_init(s_tasks, 4);
    event_init(s_tasks2, 4);
    s_first_race = 1;
    g_submode_timer = 0;
    g_submode_cursor = 0;
    if (g_game_prev_mode == MD_SEL && s_story->start_submode == SMD_STORY_START) {
        g_race_mode.save_state = 0;
    }
    if (g_game_prev_mode == MD_MOVIE && s_story->kind == 0) {
        progress_set_story_chapter_cleared(0, 0);
    }
    if (g_game_prev_mode == MD_MOVIE && s_story->start_submode == SMD_STORY_MISSION) {
        /* back from the chapter's first movie: B skipped it - back to the chapter select */
        if (g_main_state.movie_skip_button & MAIN_MOVIE_SKIP_B) {
            g_game_next_submode = SMD_STORY_SEL_SCN;
        } else {
            g_game_next_submode = SMD_STORY_MISSION;
        }
    } else {
        g_game_next_submode = (s16)s_story->start_submode;
    }
    if (g_story_chapter_mask == 0xFFFF) {
        g_game_next_submode = SMD_STORY_START;
        g_story_chapter_mask = g_game_progress.story[0].chapters_unlocked;
    }
    s_light_work = alloc_malloc(g_main_heap, light_set_limits(0x20, 0x20, 0x40), s_file_name, 390);
    light_init(s_light_work);
    event_add("LightMain", light_reset, s_light_work, 2);
    g_driver_module_frame = story_frame;
    g_driver_module_tasks = story_run_tasks;
    g_driver_scene_start = story_scene_start;
}

/* Driver hook, every frame: counts the frames. */
/* @orig story 0x00000244 */
void story_frame(void) { s_frame_count++; }

/* Driver hook: runs s_tasks (unless paused or the memory card is busy) and s_tasks2, the latter
 * around the race camera / background / enemy updates while a screen layout is set up. */
/* @orig story 0x0000025C */
void story_run_tasks(void) {
    if (s_tasks_paused == 0 && memcard_get_busy() == 0) {
        event_set_list(s_tasks);
        event_run();
        if (s_exit_timer > 0) {
            s_exit_timer--;
        }
    }
    if (s_pause_timer > 0) {
        s_pause_timer--;
    }
    debug_set_event_flag();
    event_set_list(s_tasks2);
    if (camera_get_mode() == -1) {
        event_run();
    } else {
        camera_set_view(0);
        bg_call_hook();
        hud_draw_view();
        event_run();
        camera_reset_viewport(0);
        hud_draw_screen();
    }
}

/* Module end: frees the light registry and kills the events of both lists. */
/* @orig story 0x00000318 */
void story_epilog(void) {
    debug_clear_frame_flag();
    print_clear();
    alloc_free(g_main_heap, s_light_work, s_file_name, 478);
    event_set_list(s_tasks);
    event_kill_all();
    event_set_list(s_tasks2);
    event_kill_all();
    sprite_obj_reset_all();
}

/* Driver hook: starts the scene g_game_submode (its update and exit functions go to the driver). */
/* @orig story 0x00000388 */
void story_scene_start(void) {
    const StoryScene* scene = &s_scenes[g_game_submode - SMD_STORY_TOP];

    g_driver_scene_update = scene->update;
    g_driver_scene_exit = scene->exit;
    scene->init();
}

/* ---------------------------------------------------------------------------------------------- */
/* Scene START (SMD_STORY_START): the first chapter not cleared yet on difficulty 0                */
/* ---------------------------------------------------------------------------------------------- */

/* Init of the scene START: waits for the loads, stops the fade (overlay clear), resets the chapter and
 * difficulty fields of s_story and selects the first chapter not cleared yet on difficulty 0. If the first
 * chapter is still locked on difficulty 0 it unlocks it and requests the automatic save. */
/* @orig story 0x000003E4 */
void story_start_init(void) {
    story_wait_loading();
    fade_end();
    screen2d_set_fade_alpha(0.0f);
    s_story->kind = 0;
    s_story->machine = 6;
    s_story->level = 0;
    s_story->rival = -1;
    s_story->show_ranks = 0;
    s_story->kind = 0;
    /* Step past each chapter cleared on difficulty 0 while the next one is unlocked. */
    while (s_story->kind <= STORY_CHAPTER_NUM && progress_is_story_chapter_cleared(0, (u8)s_story->kind) &&
           progress_is_story_chapter_unlocked(0, (u8)(s_story->kind + 1))) {
        s_story->kind++;
    }
    /* Past the last chapter: stay on the last one. */
    if (s_story->kind >= STORY_CHAPTER_NUM) {
        s_story->kind = STORY_CHAPTER_NUM - 1;
    }
    /* First chapter still locked on difficulty 0: unlock it and request the automatic save. */
    if (!progress_is_story_chapter_unlocked(0, 0)) {
        progress_unlock_story_chapter(0, 0);
        g_race_mode.save_state = STORY_SAVE_REQUESTED;
    }
}

/* Update of the scene START: goes on to the chapter select (SMD_STORY_SEL_SCN). */
/* @orig story 0x0000050C */
void story_start_update(void) { g_game_next_submode = SMD_STORY_SEL_SCN; }

/* Exit of the scene START (s_scenes): nothing to do. */
/* @orig story 0x0000051C */
void story_start_exit(void) {}

/* ---------------------------------------------------------------------------------------------- */
/* Scene SEL_SCN (SMD_STORY_SEL_SCN): the chapter select                                          */
/* ---------------------------------------------------------------------------------------------- */

/* Loads the menu sprites and models and queues the movie scripts of all chapters; the panel slides in. */
/* @orig story 0x00000520 */
void story_sel_scn_init(void) {
    s32 prev_heap;
    u32 size;
    u8 i;
    char path[0x38];

    story_wait_loading();
    fade_end();
    screen2d_set_fade_alpha(0.0f);
    sound_open();
    bitmap_load_ctgr(BITMAP_CTGR_STO);
    bitmap_load_ctgr(BITMAP_CTGR_SEL);
    bitmap_load_ctgr(BITMAP_CTGR_SEL1P);
    game_load_extra_gma(GAME_EXTRA_GMA_SEL);
    game_load_extra_gma(GAME_EXTRA_GMA_STORY);
    load_free_all();
    load_request_aram_reset();
    /* port: the console keeps the value alloc_use_game_heap leaves in r3, the previous current heap
     * (returned by heap_set_current), which is g_main_heap before the call. */
    prev_heap = g_main_heap;
    alloc_use_game_heap();
    if (g_race_mode.save_state != STORY_SAVE_REQUESTED) {
        size = (u32)heap_check(g_main_heap) - 0x10000;
        s_load_buffer = alloc_malloc(g_main_heap, size, s_file_name, 607);
        load_request_buffer(s_load_buffer, size);
    }
    bitmap_prefetch_ctgr(BITMAP_CTGR_STO);
    bitmap_prefetch_ctgr(BITMAP_CTGR_SEL);
    bitmap_prefetch_ctgr(BITMAP_CTGR_SEL1P);
    game_request_extra_gma(GAME_EXTRA_GMA_SEL);
    game_request_extra_gma(GAME_EXTRA_GMA_STORY);
    if (s_load_buffer != STORY_LOAD_BUFFER_NONE) {
        load_request_default_buffer();
        load_request_call(story_load_buffer_free, &s_load_buffer);
    }
    heap_set_current(prev_heap);
    sprintf(path, "movie/story00.txt");
    load_request_file(path, 1);
    for (i = 1; i < STORY_CHAPTER_NUM; i++) {
        sprintf(path, "movie/story%02dA.txt", i);
        load_request_file(path, 1);
        sprintf(path, "movie/story%02dB.txt", i);
        load_request_file(path, 1);
    }
    s_panel_pos = 0;
    s_panel_speed = STORY_PANEL_SPEED;
    s_mode = STORY_MODE_CHAPTER;
    s_next_mode = -1;
    s_exit_timer = 0;
    fade_start(1, STORY_FADE_FRAMES, s_tasks2);
    sound_bgm_play(g_sound_streams->adxt[0], STORY_BGM_MENU);
}

/* The chapter select: first the automatic memory card save if one was requested; left / right picks
 * the chapter (only unlocked ones), A goes on to the difficulty (if the chapter was unlocked on a higher
 * one) or starts the chapter, B leaves the story mode. On the difficulty choice left / right picks the
 * difficulty, A starts, B goes back to the chapter. */
/* @orig story 0x0000072C */
void story_sel_scn_update(void) {
    s32 dir = 0;

    story_sel_scn_draw();
    /* Start the automatic memory card save if one was requested. */
    if (g_race_mode.save_state == STORY_SAVE_REQUESTED) {
        memcard_autosave_start();
        g_race_mode.save_state = STORY_SAVE_RUNNING;
    }
    /* Until the save and the memory card are done, nothing else runs; then the request is cleared. */
    if (g_race_mode.save_state == STORY_SAVE_RUNNING) {
        if (memcard_autosave_update() != 0) {
            return;
        }
        if (memcard_get_busy() != 0) {
            return;
        }
        g_race_mode.save_state = 0;
    }
    /* Count down how long the left / right arrows stay lit. */
    if (s_left_timer > 0) {
        s_left_timer--;
    }
    if (s_right_timer > 0) {
        s_right_timer--;
    }
    /* Move the sliding panel; while it moves, input is not handled. */
    if (s_panel_speed != 0) {
        s_panel_pos += s_panel_speed;
        if (s_panel_pos > STORY_PANEL_OPEN) {
            s_panel_pos = STORY_PANEL_OPEN;
            s_panel_speed = 0;
        } else if (s_panel_pos >= 0) {
            return;
        } else {
            /* closed: open it again if a new mode was chosen */
            s_panel_pos = 0;
            if (s_next_mode != -1) {
                s_panel_speed *= -1;
            } else {
                s_panel_speed = 0;
            }
        }
    }
    if (s_next_mode != -1) {
        s_mode = s_next_mode;
        s_next_mode = -1;
    }
    /* Wait out any running fade before handling input. */
    if (fade_is_active()) {
        return;
    }
    /* On the last frame of the exit timer: back to the menus (MD_SEL) or on to the chapter's opening
     * (SMD_STORY_OPENING). */
    if (s_exit_timer == 1) {
        switch (s_mode) {
            case STORY_MODE_BACK:
                g_game_next_mode = MD_SEL;
                break;
            case STORY_MODE_START:
                g_game_next_submode = SMD_STORY_OPENING;
                break;
        }
        return;
    }
    /* While the exit timer runs, ignore input. */
    if (s_exit_timer != 0) {
        return;
    }
    switch (s_mode) {
        case STORY_MODE_CHAPTER:
            if ((story_pad()->repeat & PAD_BUTTON_RIGHT) || (story_pad()->stick_repeat & PAD_STICK_RIGHT)) {
                s_right_timer = 15;
                dir = 1;
                s_left_timer = 0;
            } else if ((story_pad()->repeat & PAD_BUTTON_LEFT) || (story_pad()->stick_repeat & PAD_STICK_LEFT)) {
                s_left_timer = 15;
                dir = -1;
                s_right_timer = 0;
            }
            /* Reject moves outside the chapter range. */
            if (s_story->kind + dir < 0 || s_story->kind + dir > STORY_CHAPTER_NUM - 1) {
                s_left_timer = 0;
                dir = 0;
                s_right_timer = 0;
            }
            /* Reject moves to a chapter not unlocked on difficulty 0. */
            if ((g_game_progress.story[0].chapters_unlocked & (0x8000 >> (s_story->kind + dir))) == 0) {
                s_left_timer = 0;
                dir = 0;
                s_right_timer = 0;
            }
            if (dir != 0) {
                sound_se_play(STORY_SE_CURSOR);
            }
            s_story->kind += dir;
            /* A on an unlocked chapter: open the difficulty choice or start the chapter. */
            if ((story_pad()->pressed & PAD_BUTTON_A) && progress_is_story_chapter_unlocked(0, (u8)s_story->kind)) {
                if (s_story->kind > 0 && progress_is_story_chapter_unlocked(1, (u8)s_story->kind)) {
                    /* unlocked on a higher difficulty: choose it, starting at the first not cleared */
                    s_panel_speed = -STORY_PANEL_SPEED;
                    s_next_mode = STORY_MODE_LEVEL;
                    s_story->level = 0;
                    while (s_story->level < STORY_LEVEL_NUM - 1 &&
                           progress_is_story_chapter_cleared((u8)s_story->level, (u8)s_story->kind)) {
                        s_story->level++;
                    }
                    sound_se_play(STORY_SE_DECIDE);
                } else {
                    /* Unlocked on difficulty 0 only (or the first chapter): start it on difficulty 0. */
                    s_story->level = 0;
                    s_mode = STORY_MODE_START;
                    s_exit_timer = STORY_EXIT_FRAMES;
                    s_panel_speed = -STORY_PANEL_SPEED;
                    fade_start(0, STORY_FADE_FRAMES, s_tasks2);
                    sound_se_play(STORY_SE_DECIDE);
                    g_sound_bgm_flags |= SOUND_BGM_FADE_OUT_0 | SOUND_SE_FADE_OUT;
                }
                return;
            }
            /* B: leave the story mode (back to the menus). */
            if (story_pad()->pressed & PAD_BUTTON_B) {
                g_race_setup.flags = 0;
                s_exit_timer = STORY_EXIT_FRAMES;
                fade_start(0, STORY_FADE_FRAMES, s_tasks2);
                s_next_mode = STORY_MODE_BACK;
                sound_se_play(STORY_SE_CANCEL);
                g_sound_bgm_flags |= SOUND_BGM_FADE_OUT_0 | SOUND_SE_FADE_OUT;
            }
            break;
        /* Difficulty choice: left / right move between the unlocked difficulties. */
        case STORY_MODE_LEVEL:
            if (((story_pad()->repeat & PAD_BUTTON_RIGHT) || (story_pad()->stick_repeat & PAD_STICK_RIGHT)) &&
                s_story->level < STORY_LEVEL_NUM - 1 &&
                progress_is_story_chapter_unlocked((u8)(s_story->level + 1), (u8)s_story->kind)) {
                s_story->level++;
                s_frame_count = 0;
                sound_se_play(STORY_SE_CURSOR);
            } else if (((story_pad()->repeat & PAD_BUTTON_LEFT) || (story_pad()->stick_repeat & PAD_STICK_LEFT)) &&
                       s_story->level > 0 &&
                       progress_is_story_chapter_unlocked((u8)(s_story->level - 1), (u8)s_story->kind)) {
                s_story->level--;
                s_frame_count = 0;
                sound_se_play(STORY_SE_CURSOR);
            }
            /* A starts the chapter; B goes back to the chapter choice. */
            if (story_pad()->pressed & PAD_BUTTON_A) {
                s_mode = STORY_MODE_START;
                s_exit_timer = STORY_EXIT_FRAMES;
                s_panel_speed = -STORY_PANEL_SPEED;
                fade_start(0, STORY_FADE_FRAMES, s_tasks2);
                sound_se_play(STORY_SE_DECIDE);
                s_frame_count = 0;
                g_sound_bgm_flags |= SOUND_BGM_FADE_OUT_0 | SOUND_SE_FADE_OUT;
            } else if (story_pad()->pressed & PAD_BUTTON_B) {
                s_panel_speed = -STORY_PANEL_SPEED;
                s_next_mode = STORY_MODE_CHAPTER;
                sound_se_play(STORY_SE_CANCEL);
            }
            break;
    }
}

/* Frees the menu data, makes the chosen chapter current and queues its course preview. */
/* @orig story 0x00000D20 */
void story_sel_scn_exit(void) {
    char path[0x28];

    game_free_extra_gma(GAME_EXTRA_GMA_STORY);
    game_free_extra_gma(GAME_EXTRA_GMA_SEL);
    bitmap_unload_ctgr(BITMAP_CTGR_CHA_FALCON);
    bitmap_unload_ctgr(BITMAP_CTGR_SEL1P);
    bitmap_unload_ctgr(BITMAP_CTGR_SEL);
    bitmap_unload_ctgr(BITMAP_CTGR_STO);
    s_chapter = &s_story_chapters[s_story->kind];
    story_wait_loading();
    sprintf(path, "stage/selst%02d.tpl.lz", s_chapter->stage);
    load_request_file(path, 1);
    sprintf(path, "stage/selst%02d.gma.lz", s_chapter->stage);
    load_request_file(path, 1);
    bitmap_prefetch_ctgr(story_stage_ctgr(s_chapter->stage));
    sound_close();
}

/* ---------------------------------------------------------------------------------------------- */
/* Scene OPENING (SMD_STORY_OPENING): the chapter's first movie                                    */
/* ---------------------------------------------------------------------------------------------- */

/* Init of the scene OPENING: fades the screen in over STORY_FADE_FRAMES (fade event in s_tasks2). */
/* @orig story 0x00000E50 */
void story_opening_init(void) { fade_start(1, STORY_FADE_FRAMES, s_tasks2); }

/* Plays the chapter's "before" movie in the movie mode (A may skip it once the chapter was played),
 * which comes back to the mission screen; without one, straight to SMD_STORY_NEXT. */
/* @orig story 0x00000E84 */
void story_opening_update(void) {
    RaceMode* story;

    if (s_chapter->movie_before != NULL) {
        strcpy(g_movie_script[0], s_chapter->movie_before);
        strcpy(g_movie_script[1], "end");
        story = s_story;
        story_movie_set_defaults();
        g_main_state.movie_skip_buttons = MAIN_MOVIE_SKIP_B | MAIN_MOVIE_SKIP_START;
        if (g_story_chapter_mask & (0x8000 >> story->kind)) {
            g_main_state.movie_skip_buttons = MAIN_MOVIE_SKIP_B | MAIN_MOVIE_SKIP_START | MAIN_MOVIE_SKIP_A;
        }
        g_game_next_mode = MD_MOVIE;
        story->start_submode = SMD_STORY_MISSION;
    } else {
        g_game_next_submode = SMD_STORY_NEXT;
    }
}

/* Exit of the scene OPENING (s_scenes): nothing to do. */
/* @orig story 0x00000FB0 */
void story_opening_exit(void) {}

/* ---------------------------------------------------------------------------------------------- */
/* Scene MISSION (SMD_STORY_MISSION): the mission screen                                          */
/* ---------------------------------------------------------------------------------------------- */

/* Loads the mission screen (sprites, course preview, the story machine's model) and starts its music. */
/* @orig story 0x00000FB4 */
void story_mission_init(void) {
    CarModelParams params;

    s_exit_timer = 0;
    s_panel_pos = 0;
    s_panel_speed = STORY_PANEL_SPEED;
    s_text_pos = 0;
    s_text_speed = 0;
    s_mode = STORY_MODE_NONE;
    story_wait_loading();
    bitmap_load_ctgr(BITMAP_CTGR_STO);
    bitmap_load_ctgr(BITMAP_CTGR_SEL);
    bitmap_load_ctgr(BITMAP_CTGR_SEL1P);
    bitmap_load_ctgr(story_stage_ctgr(s_chapter->stage));
    load_request_file("vehicle/vehicle_sel.arc.lz", 1);
    game_load_extra_gma(GAME_EXTRA_GMA_SEL);
    /* (the preview only reads the course number through the pointer) */
    sel_mini_stage_start(s_tasks2, &s_mini_stage_event, 7, (u8*)&s_chapter->stage);
    fade_start(1, STORY_FADE_FRAMES, s_tasks2);
    /* port: the console leaves the other fields of params uninitialised (stack contents). */
    memset(&params, 0, sizeof(params));
    params.machine = s_story->machine;
    params.gma_mask = 2;
    params.color_mask = 0x10;
    bitmap_prefetch_ctgr(BITMAP_CTGR_CARNAME_BFALCON);
    avfile_change_dir("vehicle");
    load_request_file("carcmntex.tpl", 1);
    car_model_preload(&params);
    avfile_change_dir("../");
    load_request_file(sel_rob_arc_path(params.machine, (s32)params.gma_mask), 1);
    sound_open();
    sound_bgm_play(g_sound_streams->adxt[0], STORY_BGM_MENU);
    g_sel_bgm_alt_a = 0;
    g_sel_bgm_alt_b = 0;
}

/* The mission screen: the panel slides in, then the mission text scrolls in; A (once the text is in)
 * goes on to the machine settings, B back to the chapter select. */
/* @orig story 0x00001134 */
void story_mission_update(void) {
    story_mission_draw();
    if (s_panel_speed != 0) {
        s_panel_pos += s_panel_speed;
        if (s_panel_pos > STORY_PANEL_OPEN) {
            s_panel_pos = STORY_PANEL_OPEN;
            s_panel_speed = 0;
            s_text_pos = STORY_TEXT_START;
            s_text_speed = STORY_TEXT_SPEED;
        } else if (s_panel_pos >= 0) {
            return;
        } else {
            s_panel_pos = 0;
            s_panel_speed = 0;
        }
    }
    if (s_text_speed != 0) {
        s_text_pos += s_text_speed;
        if (s_text_pos < STORY_TEXT_END) {
            s_text_pos = STORY_TEXT_END;
            s_text_speed = 0;
        }
    }
    if (fade_is_active()) {
        return;
    }
    if (s_exit_timer == 1) {
        g_game_next_submode = (s_mode == STORY_MODE_BACK) ? SMD_STORY_SEL_SCN : SMD_STORY_CAR_SETTING;
        return;
    }
    if (s_exit_timer != 0) {
        return;
    }
    if (s_text_pos == STORY_TEXT_END && (story_pad()->pressed & PAD_BUTTON_A)) {
        s_exit_timer = STORY_EXIT_FRAMES;
        s_panel_speed = -STORY_PANEL_SPEED;
        s_mode = STORY_MODE_START;
        fade_start(0, STORY_FADE_FRAMES, s_tasks2);
        sound_se_play(STORY_SE_DECIDE);
    } else if (story_pad()->pressed & PAD_BUTTON_B) {
        s_exit_timer = STORY_EXIT_FRAMES;
        s_panel_speed = -STORY_PANEL_SPEED;
        s_mode = STORY_MODE_BACK;
        fade_start(0, STORY_FADE_FRAMES, s_tasks2);
        sound_se_play(STORY_SE_CANCEL);
    }
}

/* Exit of the scene MISSION: waits for the loads, stops the mini stage, frees the sel models
 * (GAME_EXTRA_GMA_SEL) and unloads the sprites of the chapter's course and of the story menus. */
/* @orig story 0x000012FC */
void story_mission_exit(void) {
    story_wait_loading();
    sel_mini_stage_stop(s_tasks2, &s_mini_stage_event);
    game_free_extra_gma(GAME_EXTRA_GMA_SEL);
    /* The chapter's course sprites, then the story menu sprites. */
    bitmap_unload_ctgr(story_stage_ctgr(s_chapter->stage));
    bitmap_unload_ctgr(BITMAP_CTGR_SEL1P);
    bitmap_unload_ctgr(BITMAP_CTGR_SEL);
    bitmap_unload_ctgr(BITMAP_CTGR_STO);
}

/* ---------------------------------------------------------------------------------------------- */
/* Scene CAR_SETTING (SMD_STORY_CAR_SETTING): the sel module's machine settings                   */
/* ---------------------------------------------------------------------------------------------- */

/* Init of the scene CAR_SETTING: waits for the loads, clears the sel module's custom machine table
 * (sel_set_custom_machines(NULL)) and the exit timer. */
/* @orig story 0x00001398 */
void story_car_setting_init(void) {
    story_wait_loading();
    sel_set_custom_machines(NULL);
    s_exit_timer = 0;
}

/* Switches to the sel module (machine settings only), which comes back with SMD_STORY_RACE_START. */
/* @orig story 0x000013CC */
void story_car_setting_update(void) {
    g_race_setup.flags = RACE_SETUP_FLAG_STORY_SETUP;
    s_story->start_submode = SMD_STORY_RACE_START;
    g_game_next_mode = MD_SEL;
}

/* Exit of the scene CAR_SETTING (s_scenes): nothing to do. */
/* @orig story 0x000013FC */
void story_car_setting_exit(void) {}

/* ---------------------------------------------------------------------------------------------- */
/* Scene RACE_START (SMD_STORY_RACE_START) and RACE (SMD_STORY_RACE)                               */
/* ---------------------------------------------------------------------------------------------- */

/* Sets up the story race of the chapter (chapter 9: the staff ghost of the difficulty) and starts the
 * chapter's scenario script. */
/* @orig story 0x00001400 */
void story_race_start_init(void) {
    bitmap_load_ctgr(BITMAP_CTGR_STO);
    if (s_chapter->index == 9) {
        switch (s_story->level) {
            case 1:
                ghost_set_story_ghost(1);
                break;
            case 2:
                ghost_set_story_ghost(2);
                break;
            default:
                ghost_set_story_ghost(0);
                break;
        }
    } else {
        ghost_set_story_ghost(-1);
    }
    s_chapter = &s_story_chapters[s_story->kind];
    g_story_chapter_mask |= (u16)(0x8000 >> s_story->kind);
    game_set_race_kind(GAME_RACE_KIND_STORY);
    game_sub_start(story_race_setup, 1);
    s_tasks_paused = 0;
    s_script_state.level = s_story->level;
    story_script_start(&s_script_state, s_chapter->scripts[0], NULL);
    story_script_main(&s_script_state);
    g_game_next_submode = SMD_STORY_RACE;
}

/* Update of the scene RACE_START (s_scenes): nothing to do (its init already goes on to SMD_STORY_RACE). */
/* @orig story 0x00001538 */
void story_race_start_update(void) {}

/* Exit of the scene RACE_START (s_scenes): nothing to do. */
/* @orig story 0x0000153C */
void story_race_start_exit(void) {}

/* Init of the scene RACE (s_scenes): nothing to do. */
/* @orig story 0x00001540 */
void story_race_init(void) {}

/* Runs the race; when it has ended: won - results, game over, otherwise back to the chapter select. */
/* @orig story 0x00001544 */
void story_race_update(void) {
    if (game_sub_update() != 0) {
        switch (game_get_race_state()) {
            case STORY_RACE_END_WON:
                g_game_next_submode = SMD_STORY_RACE_RESULT;
                break;
            case STORY_RACE_END_GAMEOVER:
                g_game_next_submode = SMD_STORY_GAMEOVER;
                break;
            default:
                g_game_next_submode = SMD_STORY_SEL_SCN;
                break;
        }
    }
}

/* Exit of the scene RACE (s_scenes): nothing to do. */
/* @orig story 0x000015B8 */
void story_race_exit(void) {}

/* ---------------------------------------------------------------------------------------------- */
/* Scene RACE_RESULT (SMD_STORY_RACE_RESULT)                                                      */
/* ---------------------------------------------------------------------------------------------- */

/* Stores the race time as the chapter's best time on the difficulty when there is none yet or it is
 * better (and requests a memory card save). */
/* @orig story 0x000015BC */
void story_race_result_init(void) {
    f32 speed;
    u8 rank;
    GamePlayerTimes* times = game_get_player_times((u8)car_get_main_player(), &speed, &rank);
    ProgressStoryTime* best = &g_game_progress.story[s_story->level].best_times[s_story->kind];

    if ((best->min == 0 && best->sec == 0 && best->msec == 0) ||
        times->total.min * 60000 + times->total.sec * 1000 + times->total.msec <
            best->min * 60000 + best->sec * 1000 + best->msec) {
        best->min = times->total.min;
        g_game_progress.story[s_story->level].best_times[s_story->kind].sec = times->total.sec;
        g_game_progress.story[s_story->level].best_times[s_story->kind].msec = times->total.msec;
        g_race_mode.save_state = STORY_SAVE_REQUESTED;
    }
}

/* Update of the scene RACE_RESULT: goes on to SMD_STORY_NEXT. */
/* @orig story 0x000016FC */
void story_race_result_update(void) { g_game_next_submode = SMD_STORY_NEXT; }

/* Exit of the scene RACE_RESULT (s_scenes): nothing to do. */
/* @orig story 0x0000170C */
void story_race_result_exit(void) {}

/* ---------------------------------------------------------------------------------------------- */
/* Scene NEXT (SMD_STORY_NEXT): the rewards of a chapter cleared for the first time               */
/* ---------------------------------------------------------------------------------------------- */

/* Tickets a chapter (1..9) earns per difficulty when it is cleared the first time. */
static const s16 s_reward_tickets[STORY_CHAPTER_NUM - 1][STORY_LEVEL_NUM] = {
    {15, 25, 35}, {15, 25, 35}, {15, 25, 35}, {20, 25, 35}, {20, 25, 35},
    {25, 30, 40}, {25, 30, 40}, {30, 35, 45}, {30, 35, 45},
};
/* Custom parts a chapter (1..9) unlocks when it is cleared on difficulty 1. */
static const s16 s_reward_parts[STORY_CHAPTER_NUM - 1][3] = {
    {31, 16, 71}, {29, 10, 72}, {30, 3, 66},  {35, 2, 59}, {42, 7, 55},
    {33, 21, 63}, {27, 5, 51},  {40, 15, 68}, {43, 4, 56},
};
/* The pilot a chapter (1..9) unlocks when it is cleared on difficulty 2. */
static const s16 s_reward_pilots[STORY_CHAPTER_NUM - 1] = {40, 36, 39, 31, 32, 35, 33, 37, 38};

/* The prologue unlocks chapter 1. A chapter cleared for the first time on a difficulty: tickets,
 * unlocks it on the next difficulty, and difficulty 0: the next chapter is announced (chapter 9: a
 * pilot), 1: three custom parts (tickets instead when they are all available already; every chapter
 * cleared: a pilot), 2: a pilot (tickets instead when available already); game.c shows the notice. */
/* @orig story 0x00001710 */
void story_next_init(void) {
    /* (local copies of .rodata 0x530 .. 0x5B3 in the original) */
    GameUnlockNotice* notice;
    s16 i;
    u8 all_cleared;

    fade_end();
    screen2d_set_fade_alpha(0.0f);
    if (s_story->kind == 0) {
        if (!progress_is_story_chapter_unlocked(0, 1)) {
            g_race_mode.save_state = STORY_SAVE_REQUESTED;
        }
        progress_unlock_story_chapter(0, 1);
        g_game_next_submode = SMD_STORY_MOVIE;
        return;
    }
    {
        s32 first_clear = progress_is_story_chapter_cleared((u8)s_story->level, (u8)s_story->kind) == 0;

        notice = &g_game_unlock_notice;
        notice->x = 320;
        notice->y = 200;
        if (!first_clear) {
            return;
        }
    }
    notice->pilot_count = 0;
    notice->part_count = 0;
    notice->tickets += s_reward_tickets[s_story->kind - 1][s_story->level];
    progress_set_story_chapter_cleared((u8)s_story->level, (u8)s_story->kind);
    if (s_story->level < STORY_LEVEL_NUM - 1) {
        progress_unlock_story_chapter((u8)(s_story->level + 1), (u8)s_story->kind);
    }
    switch (s_story->level) {
        case 0:
            if (s_story->kind < 9) {
                notice->next_chapter = (u8)(s_story->kind + 1);
            } else if (s_story->kind == 9) {
                if (!progress_is_pilot_available(STORY_PILOT_CH9_LEVEL0)) {
                    notice->pilots[notice->pilot_count] = STORY_PILOT_CH9_LEVEL0;
                    notice->pilot_count++;
                }
            }
            break;
        case 1:
            for (i = 0; i < 3; i++) {
                if (!progress_is_part_available(s_reward_parts[s_story->kind - 1][i])) {
                    notice->parts[notice->part_count] = (u16)s_reward_parts[s_story->kind - 1][i];
                    notice->part_count++;
                }
            }
            if (notice->part_count == 0) {
                g_game_unlock_notice.tickets += 10;
            }
            all_cleared = 1;
            for (i = 1; i < STORY_CHAPTER_NUM; i++) {
                if (!progress_is_story_chapter_cleared(1, (u8)i)) {
                    all_cleared = 0;
                }
            }
            if (all_cleared) {
                notice->pilots[notice->pilot_count] = STORY_PILOT_ALL_LEVEL1;
                notice->pilot_count++;
            }
            break;
        case 2:
            if (!progress_is_pilot_available(s_reward_pilots[s_story->kind - 1])) {
                notice->pilots[notice->pilot_count] = (u8)s_reward_pilots[s_story->kind - 1];
                notice->pilot_count++;
            } else {
                g_game_unlock_notice.tickets += 20;
            }
            break;
    }
    game_notice_start(s_tasks, s_tasks2);
    g_race_mode.save_state = STORY_SAVE_REQUESTED;
}

/* Waits for the end of game.c's notice (A shortens it), then the chapter's movie. */
/* @orig story 0x00001BA8 */
void story_next_update(void) {
    GameUnlockNotice* notice = &g_game_unlock_notice;

    if (notice->active != 0 && (g_pad_buttons[0].pressed & PAD_BUTTON_A) && notice->timer >= 15 &&
        notice->timer <= 120) {
        notice->timer = 120;
    }
    if (notice->active == 0) {
        g_game_next_submode = SMD_STORY_MOVIE;
    }
}

/* Exit of the scene NEXT: unloads the story menu sprites (BITMAP_CTGR_STO). */
/* @orig story 0x00001C0C */
void story_next_exit(void) { bitmap_unload_ctgr(BITMAP_CTGR_STO); }

/* ---------------------------------------------------------------------------------------------- */
/* Scene MOVIE (SMD_STORY_MOVIE) and ENDING (SMD_STORY_ENDING)                                    */
/* ---------------------------------------------------------------------------------------------- */

/* After chapter 9 the ending; otherwise the chapter's "after" movie in the movie mode (A skips it unless
 * this is the first time), which comes back to the chapter select (the prologue's first time: to
 * SMD_STORY_START). */
/* @orig story 0x00001C30 */
void story_movie_init(void) {
    if (s_story->kind == 9) {
        g_game_next_submode = SMD_STORY_ENDING;
    } else if (s_chapter->movie_after != NULL) {
        strcpy(g_movie_script[0], s_chapter->movie_after);
        strcpy(g_movie_script[1], "end");
        if (s_story->kind == 0 && g_race_mode.save_state == STORY_SAVE_REQUESTED) {
            s_story->start_submode = SMD_STORY_START;
        } else {
            s_story->start_submode = SMD_STORY_SEL_SCN;
        }
        story_movie_set_defaults();
        g_main_state.movie_skip_buttons = MAIN_MOVIE_SKIP_START;
        if (g_race_mode.save_state != STORY_SAVE_REQUESTED || s_story->level > 0) {
            g_main_state.movie_skip_buttons |= MAIN_MOVIE_SKIP_A;
        }
        g_game_next_mode = MD_MOVIE;
    } else {
        g_game_next_submode = SMD_STORY_SEL_SCN;
    }
}

/* Update of the scene MOVIE (s_scenes): nothing to do. */
/* @orig story 0x00001DB4 */
void story_movie_update(void) {}

/* Exit of the scene MOVIE (s_scenes): nothing to do. */
/* @orig story 0x00001DB8 */
void story_movie_exit(void) {}

/* The ending: chapter 9's movie, then the "after" movies of chapters 1..8 between scenes of the staff
 * credits ("CUTxxxx"), in the movie mode at half size, back to the chapter select. */
/* @orig story 0x00001DBC */
void story_ending_init(void) {
    strcpy(g_movie_script[0], "MAXON");
    strcpy(g_movie_script[1], "BGMED");
    strcpy(g_movie_script[2], s_movie_after_ch9);
    strcpy(g_movie_script[3], "STRL");
    strcpy(g_movie_script[4], "MAXOFF");
    strcpy(g_movie_script[5], "WAIT_0100");
    strcpy(g_movie_script[6], "CUT0010");
    strcpy(g_movie_script[7], s_movie_after_ch1);
    strcpy(g_movie_script[8], "CUT0140");
    strcpy(g_movie_script[9], s_movie_after_ch2);
    strcpy(g_movie_script[10], "CUT0010");
    strcpy(g_movie_script[11], s_movie_after_ch3);
    strcpy(g_movie_script[12], "CUT0065");
    strcpy(g_movie_script[13], s_movie_after_ch4);
    strcpy(g_movie_script[14], "CUT0070");
    strcpy(g_movie_script[15], s_movie_after_ch5);
    strcpy(g_movie_script[16], "CUT0080");
    strcpy(g_movie_script[17], s_movie_after_ch6);
    strcpy(g_movie_script[18], "CUT1190");
    strcpy(g_movie_script[19], s_movie_after_ch7);
    strcpy(g_movie_script[20], "CUT0000");
    strcpy(g_movie_script[21], s_movie_after_ch8);
    strcpy(g_movie_script[22], "BGMOU_0500_0500");
    strcpy(g_movie_script[23], "WAIT_1200");
    strcpy(g_movie_script[24], "end");
    story_movie_set_defaults();
    g_main_state.movie_scale_x = 0.5f;
    g_main_state.movie_scale_y = 0.5f;
    g_main_state.movie_x = 136;
    g_main_state.movie_y = 0;
    g_main_state.movie_language = 0xFF;
    g_main_state.movie_ruby = 0;
    g_main_state.movie_mode = 2;
    g_main_state.movie_volume = 0;
    g_main_state.movie_skip_buttons = MAIN_MOVIE_SKIP_START;
    if (g_race_mode.save_state != STORY_SAVE_REQUESTED || s_story->level > 0) {
        g_main_state.movie_skip_buttons |= MAIN_MOVIE_SKIP_A;
    }
    g_game_next_mode = MD_MOVIE;
    s_story->start_submode = SMD_STORY_SEL_SCN;
}

/* Update of the scene ENDING (s_scenes): nothing to do. */
/* @orig story 0x000020DC */
void story_ending_update(void) {}

/* Exit of the scene ENDING (s_scenes): nothing to do. */
/* @orig story 0x000020E0 */
void story_ending_exit(void) {}

/* ---------------------------------------------------------------------------------------------- */
/* Scene AFT_ENDING (SMD_STORY_AFT_ENDING)                                                        */
/* ---------------------------------------------------------------------------------------------- */

/* Init of the scene AFT_ENDING: goes straight on to the chapter select (SMD_STORY_SEL_SCN). */
/* @orig story 0x000020E4 */
void story_aft_ending_init(void) { g_game_next_submode = SMD_STORY_SEL_SCN; }

/* Update of the scene AFT_ENDING (s_scenes): nothing to do (its init already goes on to the chapter
 * select). */
/* @orig story 0x000020F4 */
void story_aft_ending_update(void) {}

/* Exit of the scene AFT_ENDING (s_scenes): nothing to do. */
/* @orig story 0x000020F8 */
void story_aft_ending_exit(void) {}

/* ---------------------------------------------------------------------------------------------- */
/* Scene GAMEOVER (SMD_STORY_GAMEOVER)                                                            */
/* ---------------------------------------------------------------------------------------------- */

/* Init of the scene GAMEOVER (s_scenes): nothing to do. */
/* @orig story 0x000020FC */
void story_gameover_init(void) {}

/* Back to the chapter select. */
/* @orig story 0x00002100 */
void story_gameover_update(void) { g_game_next_submode = SMD_STORY_SEL_SCN; }

/* Exit of the scene GAMEOVER (s_scenes): nothing to do. */
/* @orig story 0x00002110 */
void story_gameover_exit(void) {}

/* ---------------------------------------------------------------------------------------------- */
/* The story race: set-up and race hooks                                                          */
/* ---------------------------------------------------------------------------------------------- */

/* The set-up of a story race (installed with game_sub_start by story_race_start_init): the hooks that start the
 * scenario scripts; every race but the first of the module gets GAME_SETTINGS_FLAG_NO_COURSE_VIEW. */
/* @orig story 0x00002114 */
void story_race_setup(GameSettings* settings) {
    s_script_state.end_race = 0;
    s_race_ended = 0;
    settings->race_start_hook = story_race_on_start;
    settings->start_grid_hook = story_race_on_start_grid;
    settings->flags |= GAME_SETTINGS_FLAG_OWN_SCENE;
    if (s_first_race != 0) {
        s_first_race = 0;
        return;
    }
    settings->flags |= GAME_SETTINGS_FLAG_NO_COURSE_VIEW;
}

/* Race hook GameSettings.start_grid_hook: runs the chapter's script 1 (if it has one) once. */
/* @orig story 0x00002170 */
s32 story_race_on_start_grid(GameSettings* settings) {
    if (s_chapter->scripts[1] != NULL) {
        story_script_start(&s_script_state, s_chapter->scripts[1], settings);
        story_script_main(&s_script_state);
    }
    return 0;
}

/* Race hook GameSettings.race_start_hook: installs the other hooks, runs the chapter's script 2 (if it has one) once
 * and starts script 3, run every frame by the event "Scenario_Main" (s_tasks) and drawn by "Scenario_Disp" (s_tasks2).
 */
/* @orig story 0x000021C8 */
s32 story_race_on_start(GameSettings* settings) {
    s_script_state.end_race = 0;
    s_race_ended = 0;
    settings->frame_hook = story_race_frame;
    settings->pause_hook = story_race_on_pause;
    settings->countdown_hook = story_race_on_countdown;
    settings->fail_result_hook = story_race_on_fail_result;
    settings->result_hook = story_race_on_result;
    settings->race_end_hook = story_race_check_end;
    settings->leave_hook = story_race_on_leave;
    camera_set_type(0, 0);
    settings->flags |= GAME_SETTINGS_FLAG_NO_RESULTS;
    story_script_events_kill();
    if (s_chapter->scripts[2] != NULL) {
        story_script_start(&s_script_state, s_chapter->scripts[2], settings);
        story_script_main(&s_script_state);
    }
    story_script_start(&s_script_state, s_chapter->scripts[3], settings);
    event_set_list(s_tasks);
    s_script_event = event_add("Scenario_Main", story_script_main, &s_script_state, 1);
    event_set_list(s_tasks2);
    s_script_disp_event = event_add("Scenario_Disp", story_script_disp, &s_script_state, 1);
    event_set_list(s_tasks2);
    s_exit_timer = STORY_RACE_INTRO_FRAMES;
    return 0;
}

/* Race hook GameSettings.countdown_hook (installed by story_race_on_start): does nothing, returns 0. */
/* @orig story 0x00002324 */
s32 story_race_on_countdown(GameSettings* settings) {
    (void)settings;
    return 0;
}

/* The frame hook of the race: GAME_SETTINGS_FLAG_PAUSED pauses the script events (story_run_tasks); returns
 * GAME_HOOK_END once s_script_state.end_race is set. */
/* @orig story 0x0000232C */
s32 story_race_frame(GameSettings* settings) {
    u32 flags = settings->flags;

    s_race_settings_flags = flags;
    (void)s_race_settings_flags; /* port: never read by the game; silences -Wunused-but-set-global */
    s_tasks_paused = (s32)(flags & GAME_SETTINGS_FLAG_PAUSED);
    if (s_script_state.end_race != 0) {
        return GAME_HOOK_END;
    }
    return 0;
}

/* Race hook GameSettings.race_end_hook: the mission result the scripts set (StoryScriptState.result
 * STORY_RESULT_CLEAR: 1, STORY_RESULT_FAIL: -1, else 0). */
/* @orig story 0x0000235C */
s32 story_race_check_end(GameSettings* settings) {
    (void)settings;
    if (s_script_state.result & STORY_RESULT_CLEAR) {
        return 1;
    }
    if (s_script_state.result & STORY_RESULT_FAIL) {
        return -1;
    }
    return 0;
}

/* Race hook GameSettings.fail_result_hook: GAME_SETTINGS_FLAG_ALL_OUT until the scenario has ended. */
/* @orig story 0x00002384 */
s32 story_race_on_fail_result(GameSettings* settings) {
    if (s_race_ended == 0) {
        settings->flags |= GAME_SETTINGS_FLAG_ALL_OUT;
    }
    return 0;
}

/* The pause hook (START during the race): game.c's pause state (game_get_mission_state) 1 opens the pause menu
 * (mission and difficulty, story_pause_menu_disp), A / B / START close it again; returns GAME_HOOK_STOP while the
 * menu is shown. */
/* @orig story 0x000023A8 */
s32 story_race_on_pause(GameSettings* settings) {
    u8* state = game_get_mission_state();

    (void)settings;
    switch (*state) {
        case STORY_PAUSE_OPEN:
            event_set_list(s_tasks2);
            s_pause_event = event_add("disp_pause_menu", story_pause_menu_disp, &s_pause_timer, 5);
            s_pause_timer = STORY_PAUSE_FRAMES;
            *state = STORY_PAUSE_SHOWN;
            return GAME_HOOK_STOP;
        case STORY_PAUSE_SHOWN:
            if (story_pad()->pressed & (PAD_BUTTON_B | PAD_BUTTON_A | PAD_BUTTON_START)) {
                *state = STORY_PAUSE_CLOSING;
                s_pause_timer = STORY_PAUSE_FRAMES;
            }
            return GAME_HOOK_STOP;
        case STORY_PAUSE_CLOSING:
            if (s_pause_timer != 0) {
                return GAME_HOOK_STOP;
            }
            event_set_list(s_tasks2);
            event_kill(s_pause_event);
            *state = 0;
            break;
    }
    return 0;
}

/* Race hook GameSettings.result_hook: the scenario ends (its events are killed once). */
/* @orig story 0x000024D8 */
s32 story_race_on_result(GameSettings* settings) {
    (void)settings;
    if (s_race_ended == 0) {
        s_race_ended = 1;
        story_script_events_kill();
    }
    return GAME_HOOK_END;
}

/* Race hook GameSettings.leave_hook: kills the scenario events. */
/* @orig story 0x00002514 */
s32 story_race_on_leave(GameSettings* settings) {
    (void)settings;
    story_script_events_kill();
    return 0;
}

/* ---------------------------------------------------------------------------------------------- */
/* Displays                                                                                       */
/* ---------------------------------------------------------------------------------------------- */

/* The chapter select, every frame: frame, help bar and title, the chapter's emblem model, the chapter title with
 * "NEW!" for a chapter not played yet, the arrows; on the opened panel the synopsis (choosing the chapter) or the
 * difficulty buttons and the best time (choosing the difficulty). */
/* @orig story 0x00002538 */
void story_sel_scn_draw(void) {
    /* (local copies of .rodata 0x5D4 .. 0x623 in the original) */
    static const s32 emblem_models[STORY_CHAPTER_NUM] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 0};
    static const f32 level_x[2][STORY_LEVEL_NUM] = {{224.0f, 416.0f, 0.0f}, {184.0f, 320.0f, 456.0f}};
    static const GXColor best_time_color = {0xFF, 0xFF, 0x00, 0x00};
    s8 kind = s_story->kind;
    FontSprite sprite;
    Vec eye = {0.0f, 0.0f, -8.5f};
    Vec at = {0.0f, 0.0f, 0.0f};
    Vec emblem_pos = {0.0f, 0.8f, 0.0f};
    Mtx tex_mtx;
    s32 three_levels;
    const ProgressStoryTime* best;

    sel_disp_frame();
    sel_disp_help(SEL_HELP_RETURN | SEL_HELP_ENTER);
    switch (s_mode) {
        case STORY_MODE_CHAPTER:
            sel_disp_title("Select a chapter.");
            break;
        case STORY_MODE_LEVEL:
            sel_disp_title("Select a level.");
            break;
    }
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_STO, 0x16);
    sprite.x = 167.0f;
    sprite.y = 38.0f;
    sprite.z = 90.0f;
    sprite.flags = STORY_SPRITE_CENTERED;
    sprite_put(&sprite);
    sel_disp_bg(0);

    /* the emblem model of the chapter (zooms away while the chapter starts) */
    if (s_mode == STORY_MODE_START) {
        eye.z = -8.5f + 0.3f * (f32)(30 - s_exit_timer);
    }
    mathutil_mtxA_from_lookat_roll(&eye, &at, 0);
    mathutil_mtxA_to_mtxB();
    avdisp_set_light_mask(0);
    sprite_push_wide();
    sprite = g_font_sprite_default;
    sprite_clear_wide();
    sprite.id = STORY_BMP_PLAIN;
    sprite.x = 320.0f;
    sprite.y = 240.0f;
    sprite.scale_x *= 640.0f / (f32)bitmap_get_width(STORY_BMP_PLAIN);
    sprite.scale_y *= 480.0f / (f32)bitmap_get_height(sprite.id);
    sprite.z = 220.0f;
    sprite.flags = STORY_SPRITE_CENTERED;
    sprite.color = (GXColor){0x00, 0x00, 0x00, 0xFF};
    sprite.alpha = 0.3f;
    sprite_draw(&sprite);
    sprite_pop_wide();
    prog_push_perspective();
    if (prog_is_wide_screen()) {
        prog_set_perspective(55.0f, 1.7777778f, 0.1f, 90000.0f);
    } else {
        prog_set_perspective(55.0f, 1.3333334f, 0.1f, 90000.0f);
    }
    objput_set_z_mode(GX_FALSE, GX_ALWAYS, GX_FALSE);
    mathutil_mtxA_from_translate_xyz(0.0f, 0.0f, 0.0f);
    mathutil_mtxA_to_mtx(tex_mtx);
    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_translate(&emblem_pos);
    gxutil_load_mtxa();
    objput_enable_custom_tex_mtx(1);
    objput_set_custom_tex_mtx(0, tex_mtx);
    objput_set_alpha(0.5f);
    objput_draw_model(g_game_extra_gma[GAME_EXTRA_GMA_STORY]->models[(s8)emblem_models[kind]].model);
    objput_enable_custom_tex_mtx(0);
    objput_set_z_mode(GX_TRUE, GX_LEQUAL, GX_TRUE);
    prog_pop_perspective();

    /* the chapter title */
    font_print_reset();
    font_print_set_style(2);
    font_print_set_align(FONT_ALIGN_CENTER | FONT_ALIGN_MIDDLE);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_vertex_func(sprite_vtx_outline);
    font_print_set_vertex_param(8.0f);
    font_print_set_scale(1.0f, 1.1666666f);
    font_print_set_space_scale(0.25f);
    font_print_set_pos(320.0f, 200.0f);
    font_printf_fit_width("%s", 480.0f, s_story_chapters[kind].title[g_language]);
    if ((g_story_chapter_mask & (0x8000 >> kind)) == 0 && progress_is_story_chapter_unlocked(0, (u8)kind)) {
        font_print_reset();
        font_print_set_style(2);
        font_print_set_align(FONT_ALIGN_CENTER);
        font_print_set_vertex_func(sprite_vtx_outline);
        font_print_set_vertex_param(2.0f);
        font_print_set_scale(0.75f, 0.75f);
        font_print_set_pos(320.0f, 250.0f);
        font_print_set_alpha(0.75f + 0.25f * mathutil_sin(story_blink_angle(g_frame_counter, 30)));
        font_printf("NEW!");
    }

    /* the arrows */
    if (kind > 0) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_STO, 0x03);
        sprite.x = 40.0f;
        sprite.y = 200.0f;
        sprite.flags = STORY_SPRITE_CENTERED;
        sprite.scale_y = sprite.scale_x = 1.0f + 0.5f * (f32)s_left_timer / 15.0f;
        sprite_put(&sprite);
    }
    if (kind < STORY_CHAPTER_NUM - 1 && progress_is_story_chapter_unlocked(0, (u8)(kind + 1))) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_STO, 0x03);
        sprite.x = 600.0f;
        sprite.y = 200.0f;
        sprite.flags = STORY_SPRITE_CENTERED;
        sprite.rot_z = -0x8000;
        sprite.scale_y = sprite.scale_x = 1.0f + 0.5f * (f32)s_right_timer / 15.0f;
        sprite_put(&sprite);
    }

    /* the panel */
    three_levels = progress_is_story_chapter_unlocked(2, (u8)kind) != 0;
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_STO, 0x22);
    sprite.x = 320.0f;
    sprite.y = 356.0f;
    sprite.flags = STORY_SPRITE_CENTERED;
    if (s_panel_pos <= STORY_PANEL_OPEN / 2) {
        sprite.scale_y = 0.5f;
        sprite.scale_x = 80.0f * (f32)s_panel_pos / 100.0f;
        sprite_put(&sprite);
    } else {
        sprite_put_frame_tiled(&sprite, 640, 3, 640,
                               (s32)(82.0f * ((f32)(s_panel_pos - STORY_PANEL_OPEN / 2) / 100.0f)));
    }
    if (s_panel_pos != STORY_PANEL_OPEN) {
        return;
    }
    switch (s_mode) {
        case STORY_MODE_CHAPTER:
            font_print_reset();
            font_print_set_shadow();
            font_print_set_style(2);
            font_print_add_flags(FONT_PRINT_FLAG_KERN);
            font_print_set_align(FONT_ALIGN_CENTER);
            font_print_set_scale(0.75f, 0.8333333f);
            font_print_set_gap(0.0f, 16.0f);
            font_print_set_pos(320.0f, 328.0f);
            font_print_set_space_scale(0.5f);
            font_printf_ruby("%s", s_story_chapters[kind].synopsis[g_language]);
            break;
        case STORY_MODE_LEVEL:
            if (!three_levels) {
                story_draw_level_button(BITMAP_ID(BITMAP_CTGR_STO, 0x17), "NORMAL", s_story->level == 0, level_x[0][0],
                                        345.0f);
                story_draw_level_button(BITMAP_ID(BITMAP_CTGR_STO, 0x18), "HARD", s_story->level == 1, level_x[0][1],
                                        345.0f);
            } else {
                story_draw_level_button(BITMAP_ID(BITMAP_CTGR_STO, 0x17), "NORMAL", s_story->level == 0, level_x[1][0],
                                        345.0f);
                story_draw_level_button(BITMAP_ID(BITMAP_CTGR_STO, 0x18), "HARD", s_story->level == 1, level_x[1][1],
                                        345.0f);
                story_draw_level_button(BITMAP_ID(BITMAP_CTGR_STO, 0x19), "VERY HARD", s_story->level == 2,
                                        level_x[1][2], 345.0f);
            }
            /* the blinking cursor on the chosen difficulty */
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(BITMAP_CTGR_STO, 0x1C);
            sprite.x = level_x[three_levels][s_story->level];
            sprite.y = 345.0f;
            sprite.z -= 0.003f;
            sprite.flags = STORY_SPRITE_CENTERED;
            sprite.alpha = 0.5f;
            sprite.color.r = (u8)(s32)(40.0f + 40.0f * mathutil_sin(story_blink_angle_q(s_frame_count, 60)));
            sprite.color.g = (u8)(s32)(80.0f + 80.0f * mathutil_sin(story_blink_angle_q(s_frame_count, 60)));
            sprite.color.b = (u8)(s32)(80.0f + 80.0f * mathutil_sin(story_blink_angle_q(s_frame_count, 60)));
            sprite_put_frame_tiled(&sprite, 7, 7, 128, 24);
            if (kind > 0) {
                font_print_reset();
                font_print_set_font(5);
                font_print_add_flags(FONT_PRINT_FLAG_KERN);
                font_print_set_align(FONT_ALIGN_RIGHT);
                font_print_set_pos(320.0f, 365.0f);
                font_print_set_color(best_time_color);
                font_print_set_space_scale(0.5f);
                font_printf("BEST TIME");
                font_print_reset();
                font_print_set_font(5);
                font_print_set_pos(320.0f, 365.0f);
                best = &g_game_progress.story[s_story->level].best_times[kind];
                if (progress_is_story_chapter_cleared((u8)s_story->level, (u8)kind) &&
                    (best->min != 0 || best->sec != 0 || best->msec != 0)) {
                    font_printf("%2d'%02d\"%03d\n", best->min, best->sec, best->msec);
                } else {
                    font_printf(" -'--\"---\n");
                }
            }
            break;
    }
}

/* A difficulty button of the chapter select at (x, y): the plate, the difficulty's image and its name; a button not
 * chosen is drawn half transparent. */
/* @orig story 0x000031F4 */
void story_draw_level_button(u32 id, const char* text, u8 selected, f32 x, f32 y) {
    FontSprite sprite;
    f32 alpha = 1.0f;

    if (!selected) {
        alpha = 0.5f;
    }
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_STO, 0x21);
    sprite.x = x;
    sprite.y = y;
    sprite.z -= 0.002f;
    sprite.alpha = alpha;
    sprite.flags = SPRITE_ALIGN(SPRITE_ALIGN_END, SPRITE_ALIGN_CENTER);
    sprite_put(&sprite);
    sprite.rot_z = -0x8000;
    sprite_put(&sprite);
    /* the image in four mirrored quarters */
    sprite = g_font_sprite_default;
    sprite.id = id;
    sprite.x = x;
    sprite.y = y;
    sprite.z -= 0.004f;
    sprite.alpha = alpha;
    sprite.flags = SPRITE_ALIGN(SPRITE_ALIGN_END, SPRITE_ALIGN_END);
    sprite_put(&sprite);
    sprite.flags = SPRITE_FLAG_FLIP_V | SPRITE_ALIGN(SPRITE_ALIGN_END, SPRITE_ALIGN_START);
    sprite_put(&sprite);
    sprite.rot_z = -0x8000;
    sprite.flags = SPRITE_ALIGN(SPRITE_ALIGN_END, SPRITE_ALIGN_END);
    sprite_put(&sprite);
    sprite.flags = SPRITE_FLAG_FLIP_V | SPRITE_ALIGN(SPRITE_ALIGN_END, SPRITE_ALIGN_START);
    sprite_put(&sprite);
    font_print_reset();
    font_print_set_style(2);
    font_print_set_align(FONT_ALIGN_CENTER);
    font_print_set_alpha(alpha);
    font_print_set_gap(-1.0f, 0.0f);
    font_print_set_scale(0.5f, 0.5833333f);
    font_print_set_z(0.09f);
    font_print_set_pos(x, y - 7.0f);
    font_printf("%s", text);
}

/* The mission screen, every frame: the panel (moving up while the mission text scrolls in), then the mission frame
 * with its blinking border, the course image, the chapter number and the mission text of the difficulty. */
/* @orig story 0x000033F0 */
void story_mission_draw(void) {
    FontSprite sprite;
    const char* mission;
    s32 y = 233;
    f32 panel_y;
    f32 title_y;
    f32 line_offset;

    if (s_text_pos <= 0) {
        y = s_text_pos + 233;
    }
    panel_y = (f32)y;
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_STO, 0x22);
    sprite.x = 320.0f;
    sprite.y = panel_y;
    sprite.flags = STORY_SPRITE_CENTERED;
    if (s_panel_pos <= STORY_PANEL_OPEN / 2) {
        sprite.scale_y = 0.5f;
        sprite.scale_x = 80.0f * (f32)s_panel_pos / 100.0f;
        sprite_put(&sprite);
    } else {
        sprite_put_frame_tiled(&sprite, 640, 3, 640,
                               (s32)(136.0f * ((f32)(s_panel_pos - STORY_PANEL_OPEN / 2) / 100.0f)));
    }
    if (s_panel_pos != STORY_PANEL_OPEN) {
        return;
    }
    sprite = g_font_sprite_default;
    title_y = 16.0f + panel_y;
    sprite.id = BITMAP_ID(BITMAP_CTGR_STO, 0x1F);
    sprite.x = 320.0f;
    sprite.y = title_y;
    sprite.z -= 0.01f;
    sprite.flags = STORY_SPRITE_CENTERED;
    sprite_put_frame_tiled(&sprite, 7, 7, 474, 90);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_STO, 0x1C);
    sprite.x = 320.0f;
    sprite.y = title_y;
    sprite.z -= 0.03f;
    sprite.alpha = 0.5f;
    sprite.color.r = (u8)(s32)(40.0f + 40.0f * mathutil_sin(story_blink_angle(g_frame_counter, 15)));
    sprite.color.g = (u8)(s32)(80.0f + 80.0f * mathutil_sin(story_blink_angle(g_frame_counter, 15)));
    sprite.color.b = (u8)(s32)(80.0f + 80.0f * mathutil_sin(story_blink_angle(g_frame_counter, 15)));
    sprite.flags = STORY_SPRITE_CENTERED;
    sprite_put_frame_tiled(&sprite, 7, 7, 474, 90);
    /* the mission frame in four mirrored quarters */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_STO, 0x1A);
    sprite.x = 320.0f;
    sprite.y = title_y;
    sprite.z -= 0.04f;
    sprite.scale_y = 1.1621622f;
    sprite.flags = SPRITE_ALIGN(SPRITE_ALIGN_END, SPRITE_ALIGN_END);
    sprite_put(&sprite);
    sprite.flags = SPRITE_FLAG_FLIP_V | SPRITE_ALIGN(SPRITE_ALIGN_END, SPRITE_ALIGN_START);
    sprite_put(&sprite);
    sprite.rot_z = -0x8000;
    sprite.flags = SPRITE_ALIGN(SPRITE_ALIGN_END, SPRITE_ALIGN_END);
    sprite_put(&sprite);
    sprite.flags = SPRITE_FLAG_FLIP_V | SPRITE_ALIGN(SPRITE_ALIGN_END, SPRITE_ALIGN_START);
    sprite_put(&sprite);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_STO, 0x11);
    sprite.x = 197.0f;
    sprite.y = panel_y - 58.0f;
    sprite.z -= 0.01f;
    sprite_put(&sprite);
    /* the chapter number (cells of 36 x 24) */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_STO, 0x12);
    sprite.x = 372.0f;
    sprite.y = panel_y - 58.0f;
    sprite.z -= 0.01f;
    sprite_set_sub_image(&sprite, BITMAP_ID(BITMAP_CTGR_STO, 0x12), (s16)(s_story->kind * 36), 0, 36, 24);
    sprite_put(&sprite);
    font_print_reset();
    font_print_set_shadow();
    font_print_set_style(2);
    font_print_set_z(0.0001f);
    font_print_set_align(FONT_ALIGN_CENTER);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_scale(0.8333333f, 0.8333333f);
    font_print_set_gap(0.0f, 12.0f);
    mission = s_story_chapters[s_story->kind].mission[g_language][s_story->level];
    if (strstr(mission, "\n") != NULL) {
        line_offset = 22.0f;
    } else {
        line_offset = 9.0f;
    }
    font_print_set_pos(320.0f, (14.0f + panel_y) - line_offset);
    font_print_set_space_scale(0.5f);
    font_printf_ruby("%s", s_story_chapters[s_story->kind].mission[g_language][s_story->level]);
}

/* The pause menu of the story race (the event "disp_pause_menu", arg: the countdown s_pause_timer, 10..0): the
 * mission of the chapter and the difficulty, growing in (game.c's pause state 2) and shrinking away (3). */
/* @orig story 0x00003AB0 */
void story_pause_menu_disp(void* arg) {
    /* (local copies of .rodata 0x72C .. 0x743 in the original) */
    static const u32 level_images[STORY_LEVEL_NUM] = {
        BITMAP_ID(BITMAP_CTGR_STO, 0x17),
        BITMAP_ID(BITMAP_CTGR_STO, 0x18),
        BITMAP_ID(BITMAP_CTGR_STO, 0x19),
    };
    static const char* const level_names[STORY_LEVEL_NUM] = {"NORMAL", "HARD", "VERY HARD"};
    const s32* timer = arg;
    FontSprite sprite;
    u8* state = game_get_mission_state();
    f32 t;
    f32 y;
    f32 grow;
    s32 border;

    t = (10.0f - (f32)*timer) / 10.0f;
    if (*state == STORY_PAUSE_CLOSING) {
        t = 1.0f - t;
    }
    t = t * t;
    sprite = g_font_sprite_default;
    border = (s32)(3.0f * (45.0f * t));
    sprite.x = 320.0f;
    sprite.y = 200.0f;
    sprite.z = 1e-06f;
    sprite.flags = STORY_SPRITE_CENTERED;
    sprite.id = BITMAP_ID(0, 0x02);
    sprite.alpha = t;
    if (border > 45) {
        border = 45;
    }
    grow = 1.1f * t;
    if (grow > 1.0f) {
        grow = 1.0f;
    }
    sprite_put_frame_tiled(&sprite, 18, border, 480, (s32)(188.0f * grow));
    /* the course image and the chapter number */
    sprite = g_font_sprite_default;
    y = 200.0f - 60.0f * t;
    sprite.id = BITMAP_ID(BITMAP_CTGR_STO, 0x11);
    sprite.x = 214.0f;
    sprite.y = y;
    sprite.z = 9e-07f;
    sprite.scale_y = t;
    sprite.alpha = t;
    sprite_put(&sprite);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_STO, 0x12);
    sprite.x = 390.0f;
    sprite.y = y;
    sprite.z = 9e-07f;
    sprite.scale_y = t;
    sprite.alpha = t;
    sprite_set_sub_image(&sprite, BITMAP_ID(BITMAP_CTGR_STO, 0x12), (s16)(s_story->kind * 36), 0, 36, 24);
    sprite_put(&sprite);
    font_print_reset();
    font_print_set_shadow();
    font_print_set_z(9e-07f);
    font_print_set_align(FONT_ALIGN_CENTER);
    font_print_set_space_scale(0.4f);
    font_print_set_gap(0.0f, 16.0f);
    font_print_set_style(2);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_font(FONT_ASCII_24);
    font_print_set_scale(0.8f, 0.8f * t);
    font_print_set_alpha(t);
    font_print_set_pos(320.0f, 200.0f + 10.0f * t);
    font_printf_ruby("%s", s_story_chapters[s_story->kind].mission[g_language][s_story->level]);
    if (s_story->level > 0) {
        /* the difficulty button */
        sprite = g_font_sprite_default;
        y = 200.0f - 20.0f * t;
        sprite.id = BITMAP_ID(BITMAP_CTGR_STO, 0x21);
        sprite.x = 320.0f;
        sprite.z = 9e-07f;
        sprite.y = y;
        sprite.scale_y = t;
        sprite.alpha = t;
        sprite.flags = SPRITE_ALIGN(SPRITE_ALIGN_END, SPRITE_ALIGN_CENTER);
        sprite_put(&sprite);
        sprite.rot_z = -0x8000;
        sprite_put(&sprite);
        sprite = g_font_sprite_default;
        sprite.id = level_images[s_story->level];
        sprite.x = 320.0f;
        sprite.y = y;
        sprite.z = 8e-07f;
        sprite.scale_y = t;
        sprite.alpha = t;
        sprite.flags = SPRITE_ALIGN(SPRITE_ALIGN_END, SPRITE_ALIGN_END);
        sprite_put(&sprite);
        sprite.flags = SPRITE_FLAG_FLIP_V | SPRITE_ALIGN(SPRITE_ALIGN_END, SPRITE_ALIGN_START);
        sprite_put(&sprite);
        sprite.rot_z = -0x8000;
        sprite.flags = SPRITE_ALIGN(SPRITE_ALIGN_END, SPRITE_ALIGN_END);
        sprite_put(&sprite);
        sprite.flags = SPRITE_FLAG_FLIP_V | SPRITE_ALIGN(SPRITE_ALIGN_END, SPRITE_ALIGN_START);
        sprite_put(&sprite);
        font_print_reset();
        font_print_set_style(2);
        font_print_set_align(FONT_ALIGN_CENTER);
        font_print_set_alpha(t);
        font_print_set_gap(-1.0f, 0.0f);
        font_print_set_scale(0.5f, 0.5833333f * t);
        font_print_set_z(9e-07f);
        font_print_set_pos(320.0f, 200.0f - 27.0f * t);
        font_printf("%s", level_names[s_story->level]);
    }
}

/* ---------------------------------------------------------------------------------------------- */
/* Events and loading                                                                             */
/* ---------------------------------------------------------------------------------------------- */

/* Kills the events of the race's scenario script (main and display). */
/* @orig story 0x00003FCC */
void story_script_events_kill(void) {
    event_set_list(s_tasks);
    if (s_script_event != -1) {
        event_kill(s_script_event);
        s_script_event = -1;
    }
    event_set_list(s_tasks2);
    if (s_script_disp_event != -1) {
        event_kill(s_script_disp_event);
        s_script_disp_event = -1;
    }
}

/* Waits (frame by frame) until the queued loads and the sound loads are done. */
/* @orig story 0x00004050 */
void story_wait_loading(void) {
    while (load_is_loading() || som_is_busy()) {
        load_update();
        reset_check();
        VIWaitForRetrace();
    }
}

/* Load callback (story_sel_scn_init): frees the temporary load buffer *arg (s_load_buffer) from the game heap. */
/* @orig story 0x00004094 */
void story_load_buffer_free(void* arg) {
    void** buffer = arg;
    /* port: the console keeps the value alloc_use_game_heap leaves in r3, the previous current heap (returned by
     * heap_set_current), which is g_main_heap before the call (as in story_sel_scn_init). */
    s32 prev_heap = g_main_heap;

    alloc_use_game_heap();
    if (*buffer != STORY_LOAD_BUFFER_NONE) {
        alloc_free(g_main_heap, *buffer, s_file_name, 2443);
        *buffer = STORY_LOAD_BUFFER_NONE;
    }
    heap_set_current(prev_heap);
}

/* ---------------------------------------------------------------------------------------------- */
/* The scenario script interpreter                                                                */
/* ---------------------------------------------------------------------------------------------- */

/* Starts `script` (the race's set-up block `settings`): no trigger done, the counters 0, the timers off, no
 * overlays. */
/* @orig story 0x00004108 */
void story_script_start(StoryScriptState* state, const StoryScriptCmd* script, GameSettings* settings) {
    StoryScriptRunner* runner = &s_script;
    GXColor black = {0x00, 0x00, 0x00, 0x00};
    u8 i;

    for (i = 0; i < STORY_TRIGGER_MAX / 32; i++) {
        state->done[i] = 0;
    }
    for (i = 0; i < STORY_COUNTER_NUM; i++) {
        state->counters[i] = 0;
    }
    for (i = 0; i < STORY_TIMER_NUM; i++) {
        state->timers[i] = -1;
    }
    runner->settings = settings;
    runner->time_limit = 0;
    runner->timers_stopped = 0;
    runner->overlay_next = 0;
    for (i = 0; i < STORY_OVERLAY_NUM; i++) {
        runner->overlay_color[i] = black;
        runner->overlay_mode[i] = STORY_OVERLAY_MODE_OFF;
        runner->overlay_speed[i] = 0.0f;
        runner->overlay_alpha[i] = 0.0f;
    }
    runner->mute = 0;
    runner->cmd = script;
}

/* Runs the script once (the event "Scenario_Main", arg: the StoryScriptState; also called directly): counts the
 * timers down, then tests every group of triggers and runs the actions of the groups whose triggers all hold
 * (marking their "once" triggers done), then fades the overlays. */
/* @orig story 0x000041FC */
void story_script_main(void* arg) {
    StoryScriptState* state = arg;
    StoryScriptRunner* runner = &s_script;
    const StoryScriptCmd* cmd = runner->cmd;
    const StoryScriptCmd* trg;
    u32 n;
    u32 k;
    s32 i;
    u8 j;
    s32 run;
    f32 alpha;

    for (i = 0; i < STORY_TIMER_NUM; i++) {
        if (!(runner->timers_stopped & (0x80000000u >> i)) && state->timers[i] >= 0) {
            state->timers[i]--;
        }
    }
    n = 0;
    while (cmd->kind != STORY_CMD_END) {
        run = TRUE;
        while (cmd->kind <= STORY_CMD_TRIGGER_NOT) {
            if (n >= STORY_TRIGGER_MAX) {
                OSReport("Too Many Scenario Trigger\n\n");
                return;
            }
            if (state->done[n >> 5] & (0x80000000u >> (n & 31))) {
                run = FALSE;
                break;
            }
            if (cmd->kind == STORY_CMD_TRIGGER_NOT_ONCE || cmd->kind == STORY_CMD_TRIGGER_NOT) {
                if (story_script_trigger(state, cmd) != 0) {
                    run = FALSE;
                    break;
                }
            } else if (story_script_trigger(state, cmd) == 0) {
                run = FALSE;
                break;
            }
            cmd++;
            n++;
        }
        if (run) {
            /* mark the "once" triggers of the group done, walking back from its last trigger.
             * port: the console starts at cmd - 1 / n - 1 and tests the command's kind before n - 1 != -1, so it reads
             * the word before the script when a script starts with an action; this walk stops at the script's start
             * first (same result) and never points before the array. */
            trg = cmd;
            k = n;
            while (k != 0 && trg[-1].kind <= STORY_CMD_TRIGGER_NOT) {
                trg--;
                k--;
                if (trg->kind == STORY_CMD_TRIGGER_ONCE || trg->kind == STORY_CMD_TRIGGER_NOT_ONCE) {
                    state->done[k >> 5] |= 0x80000000u >> (k & 31);
                }
            }
            while (cmd->kind == STORY_CMD_ACTION) {
                story_script_action(state, cmd);
                cmd++;
            }
        } else {
            /* skip the rest of the group */
            while (cmd->kind <= STORY_CMD_TRIGGER_NOT) {
                cmd++;
                n++;
            }
            while (cmd->kind == STORY_CMD_ACTION) {
                cmd++;
            }
        }
    }
    for (j = 0; j < STORY_OVERLAY_NUM; j++) {
        if (runner->overlay_mode[j] != STORY_OVERLAY_MODE_OFF) {
            runner->overlay_alpha[j] += runner->overlay_speed[j];
            alpha = runner->overlay_alpha[j];
            runner->overlay_alpha[j] = (alpha >= 0.0f) ? ((alpha > 1.0f) ? 1.0f : alpha) : 0.0f;
        }
    }
}

/* Draws the overlays of the script (the event "Scenario_Disp"): full-screen sprites in the overlay's colour. */
/* @orig story 0x000044DC */
void story_script_disp(void* arg) {
    StoryScriptRunner* runner = &s_script;
    FontSprite sprite;
    u8 i;

    (void)arg;
    for (i = 0; i < STORY_OVERLAY_NUM; i++) {
        if (runner->overlay_mode[i] != STORY_OVERLAY_MODE_OFF) {
            sprite = g_font_sprite_default;
            sprite.id = STORY_BMP_PLAIN;
            sprite.x = 0.0f;
            sprite.y = 0.0f;
            sprite.z = 300.0f - (f32)i;
            sprite.flags = SPRITE_ALIGN(SPRITE_ALIGN_START, SPRITE_ALIGN_START);
            sprite.scale_x *= 640.0f / (f32)bitmap_get_width(STORY_BMP_PLAIN);
            /* (the width, not the height) */
            sprite.scale_y *= 480.0f / (f32)bitmap_get_width(STORY_BMP_PLAIN);
            sprite.color = runner->overlay_color[i];
            sprite.alpha = runner->overlay_alpha[i];
            sprite_put(&sprite);
        }
    }
}

/* Tests trigger `cmd` (STORY_TRG_*); non-zero: it holds. */
/* @orig story 0x00004648 */
s32 story_script_trigger(StoryScriptState* state, const StoryScriptCmd* cmd) {
    StoryScriptRunner* runner = &s_script;
    s32 result = 0;

    switch (cmd->op) {
        case STORY_TRG_FLAGS: {
            u32* flags;

            switch (cmd->args[0]) {
                case STORY_VAR_RESULT:
                    flags = &state->result;
                    break;
                case STORY_VAR_FLAGS:
                    flags = &state->flags;
                    break;
                default:
                    /* port: the argument is the pointer itself on the console (STORY_VAR_NONE: the "pointer" -1) */
                    flags = cmd->ptr;
                    break;
            }
            if (flags == NULL) {
                result = 1;
                break;
            }
            if (*flags & (u32)cmd->args[2]) {
                result = cmd->args[1];
            } else {
                result = cmd->args[1] == 0;
            }
            break;
        }
        case STORY_TRG_COUNTER:
            result = story_script_cmp_int(cmd->args[1], state->counters[cmd->args[0]], cmd->args[2]);
            break;
        case STORY_TRG_RACE_STATE:
            if (game_get_race_state() == SMD_GAME_RACE) {
                result = 1;
            }
            break;
        case STORY_TRG_PLAYER_AT_GOAL:
            if (runner->settings->player_states[0] != 0) {
                result = 1;
            }
            break;
        case STORY_TRG_PLAYER_TOP: {
            u8 rank = car_get_course_rank(runner->player_car);
            /* (GameSettings.rank_course holds the CarCourse of the racer on each rank, see car.c car_rank_update) */
            const CarCourse* course = runner->settings->rank_course[rank];

            if (course->rank == 0) {
                result = 1;
            }
            break;
        }
        case STORY_TRG_CAR: {
            s32 sub = cmd->args[0];
            s32 value = cmd->args[1];

            switch (sub) {
                case 0:
                    if (car_get(value)->flags & CAR_FLAG_NO_INPUT) {
                        result = 1;
                    }
                    break;
                case 1:
                    if (car_get(runner->player_car)->ko_count >= value) {
                        result = 1;
                    }
                    break;
                default:
                    OSReport("Trigger Error\n");
                    break;
            }
            break;
        }
        case STORY_TRG_NO_PLAYER_RACING:
            if (runner->settings->player_states[1] == 0) {
                result = 1;
            }
            break;
        case STORY_TRG_TIMER: {
            s32 which = cmd->args[0];
            s32 cmp = cmd->args[1];
            s32 ref = cmd->args[2];
            s32 value;

            if (which == STORY_TIMER_RACE_TIME) {
                /* the player's race time in milliseconds against ref frames */
                const CarTime* time = &car_get_course(runner->player_car)->race_time;

                ref = ref * 1000 / 60;
                value = time->sec * 1000 + (time->min * 60000 + time->msec);
            } else {
                value = state->timers[which];
            }
            result = story_script_cmp_int(cmp, value, ref);
            break;
        }
        case STORY_TRG_PHYS: {
            s32 sub = cmd->args[0];
            s32 kind = cmd->args[1];
            s32 index = cmd->args[2];
            s32 arg = cmd->args[3];
            f32 radius = cmd->value;
            s32 i;

            switch (sub) {
                case STORY_PHYS_REMAINING:
                    result = story_script_cmp_int(index, phys_get_remaining_count((s16)kind), arg);
                    break;
                case STORY_PHYS_HIT_CAR:
                    /* (a rotate on the console: machine arg & 31) */
                    if (index == -1) {
                        for (i = 0; i < phys_get_count((s16)kind); i++) {
                            if ((phys_obj_get_hit_cars(phys_get_obj((s16)kind, (s16)i)) >> (arg & 31)) & 1) {
                                result = 1;
                                break;
                            }
                        }
                    } else {
                        result = ((phys_obj_get_hit_cars(phys_get_obj((s16)kind, (s16)index)) >> (arg & 31)) & 1) != 0;
                    }
                    break;
                case STORY_PHYS_HIT_CARS:
                    if (index == -1) {
                        for (i = 0; i < phys_get_count((s16)kind); i++) {
                            if (phys_obj_get_hit_cars(phys_get_obj((s16)kind, (s16)i)) & (u32)arg) {
                                result = 1;
                                break;
                            }
                        }
                    } else {
                        result = (phys_obj_get_hit_cars(phys_get_obj((s16)kind, (s16)index)) & (u32)arg) != 0;
                    }
                    break;
                case STORY_PHYS_FLAGS_LO:
                    if (phys_get_obj((s16)kind, (s16)index)->flags & (u64)(s64)arg) {
                        result = 1;
                    }
                    break;
                case STORY_PHYS_FLAGS_HI:
                    if (phys_get_obj((s16)kind, (s16)index)->flags & ((u64)(u32)arg << 32)) {
                        result = 1;
                    }
                    break;
                case STORY_PHYS_NEAR: {
                    PhysObj* obj = phys_get_obj((s16)kind, (s16)index);
                    Car* car = car_get(arg);
                    f32 dx = obj->pos.x - car->pos.x;
                    f32 dy = obj->pos.y - car->pos.y;
                    f32 dz = obj->pos.z - car->pos.z;

                    result = story_script_cmp_float(STORY_CMP_LE, ppc_len2(dx, dy, dz), radius * radius);
                    break;
                }
                default:
                    OSReport("Trigger Error\n");
                    break;
            }
            break;
        }
        case STORY_TRG_CAR_SPEED: {
            s32 cmp = cmd->args[1];
            f32 ref = cmd->value;

            result = story_script_cmp_float(cmp, car_get(cmd->args[0])->speed, ref);
            break;
        }
        case STORY_TRG_CAR_NEAR: {
            s32 index = cmd->args[0];
            s32 cmp = cmd->args[2];
            f32 radius = cmd->value;
            const Vec* pos;
            Car* car;
            f32 dx;
            f32 dy;
            f32 dz;

            if (cmd->args[1] == 0) {
                pos = &car_get(runner->player_car)->pos;
            } else {
                pos = cmd->ptr; /* port: the argument is the pointer itself on the console */
            }
            car = car_get(index);
            dx = pos->x - car->pos.x;
            dy = pos->y - car->pos.y;
            dz = pos->z - car->pos.z;
            result = story_script_cmp_float(cmp, ppc_len2(dx, dy, dz), radius * radius);
            break;
        }
        case STORY_TRG_CAR_TRACK: {
            s32 index = cmd->args[0];
            s32 sub = cmd->args[1];
            s32 cmp = cmd->args[2];
            f32 ref = cmd->value;
            s32 node;

            switch (sub) {
                case 0:
                    result = story_script_cmp_int(cmp, car_get_track_node(index), cmd->args[3]);
                    break;
                case 1:
                    /* port: args[3] is the pointer itself on the console */
                    result = story_script_cmp_int(cmp, car_get_track_node(index), *(const s32*)cmd->ptr);
                    break;
                case 2:
                    node = cmd->args[3];
                    if (node == car_get_track_node(index)) {
                        result = story_script_cmp_float(cmp, car_get_track_t(index), ref);
                    }
                    break;
                default:
                    OSReport("Trigger Error\n");
                    break;
            }
            break;
        }
        case STORY_TRG_CAR_VALUE: {
            s32 index = cmd->args[0];
            s32 sub = cmd->args[1];
            s32 cmp = cmd->args[2];
            f32 ref = cmd->value;
            Car* car = car_get(index);
            f32 value = 0.0f; /* port: left undefined (a register's old value) by the console for an unknown sub */

            switch (sub) {
                case 0:
                    value = car->energy;
                    break;
                case 1:
                    value = (f32)car_get_course_rank(index);
                    break;
                default:
                    OSReport("Trigger Error\n");
                    break;
            }
            result = story_script_cmp_float(cmp, value, ref);
            break;
        }
        case STORY_TRG_CAR_FLAGS: {
            s32 expect = cmd->args[1];
            u32 mask = (u32)cmd->args[2];

            if (car_get(cmd->args[0])->flags & mask) {
                result = expect;
            } else {
                result = expect == 0;
            }
            break;
        }
        case STORY_TRG_PAD:
            switch (cmd->args[0]) {
                case 0:
                    result = (g_pad_buttons[runner->player_pad].pressed & (PAD_BUTTON_A | PAD_BUTTON_B)) ? 1 : 0;
                    break;
                case 1:
                    result = (g_pad_buttons[runner->player_pad].pressed & PAD_BUTTON_A) != 0;
                    break;
                case 2:
                    result = (g_pad_buttons[runner->player_pad].pressed & PAD_BUTTON_B) != 0;
                    break;
            }
            break;
        case STORY_TRG_CAR_LAP: {
            s32 cmp = cmd->args[1];
            s32 ref = cmd->args[2];
            u8 rank = car_get_course_rank(cmd->args[0]);
            /* (GameSettings.rank_course holds the CarCourse of the racer on each rank, see car.c car_rank_update) */
            const CarCourse* course = runner->settings->rank_course[rank];

            result = story_script_cmp_int(cmp, course->laps_done, ref);
            break;
        }
        case STORY_TRG_LEVEL:
            result = story_script_cmp_int(cmd->args[0], state->level, cmd->args[1]);
            break;
        case STORY_TRG_GHOST:
            result = (s32)ghost_get_result() == cmd->args[0];
            break;
    }
    return result;
}

/* `value` compared with `ref` (STORY_CMP_*): 1 if it holds. */
/* @orig story 0x00004E28 */
s32 story_script_cmp_int(s32 cmp, s32 value, s32 ref) {
    s32 result = 0;

    switch (cmp) {
        case STORY_CMP_EQ:
            if (value == ref) {
                result = 1;
            }
            break;
        case STORY_CMP_NE:
            if (value != ref) {
                result = 1;
            }
            break;
        case STORY_CMP_GE:
            if (value >= ref) {
                result = 1;
            }
            break;
        case STORY_CMP_GT:
            if (value > ref) {
                result = 1;
            }
            break;
        case STORY_CMP_LE:
            if (value <= ref) {
                result = 1;
            }
            break;
        case STORY_CMP_LT:
            if (value < ref) {
                result = 1;
            }
            break;
        default:
            OSReport("Trigger Error\n");
            break;
    }
    return result;
}

/* `value` compared with `ref` (STORY_CMP_*): 1 if it holds. */
/* @orig story 0x00004EF8 */
s32 story_script_cmp_float(s32 cmp, f32 value, f32 ref) {
    s32 result = 0;

    switch (cmp) {
        case STORY_CMP_EQ:
            if (value == ref) {
                result = 1;
            }
            break;
        case STORY_CMP_NE:
            if (value != ref) {
                result = 1;
            }
            break;
        case STORY_CMP_GE:
            if (value >= ref) {
                result = 1;
            }
            break;
        case STORY_CMP_GT:
            if (value > ref) {
                result = 1;
            }
            break;
        case STORY_CMP_LE:
            if (value <= ref) {
                result = 1;
            }
            break;
        case STORY_CMP_LT:
            if (value < ref) {
                result = 1;
            }
            break;
        default:
            OSReport("Trigger Error\n");
            break;
    }
    return result;
}

/* Runs action `cmd` (STORY_ACT_*). While the screen fades out (or game_is_gap_waiting) the script is muted: no sounds,
 * and the race sound flag 1 is cleared. */
/* @orig story 0x00004FD0 */
void story_script_action(StoryScriptState* state, const StoryScriptCmd* cmd) {
    /* (.rodata 0x7A0 .. 0x7B3 in the original: the colours of the overlays) */
    static const GXColor overlay_black = {0x00, 0x00, 0x00, 0x00};
    static const GXColor overlay_red = {0x40, 0x00, 0x00, 0x00};
    StoryScriptRunner* runner = &s_script;
    s32 first;
    s32 last;
    s32 i;

    if ((fade_is_active() != 0 && fade_is_fade_in() == 0) || game_is_gap_waiting() != 0) {
        runner->mute = 1;
    }
    switch (cmd->op) {
        /* Set, add to, or stop / restart the script timers (one, or all with STORY_TIMER_ALL). */
        case STORY_ACT_TIMER: {
            s32 sub = cmd->args[0];
            s32 which = cmd->args[1];
            s32 value = cmd->args[2];

            switch (sub) {
                case STORY_TIMER_SET:
                    if (which < STORY_TIMER_NUM) {
                        state->timers[which] = value;
                    } else if (which == STORY_TIMER_ALL) {
                        for (i = 0; i < STORY_TIMER_NUM; i++) {
                            state->timers[i] = value;
                        }
                    }
                    break;
                case STORY_TIMER_ADD:
                    if (which < STORY_TIMER_NUM) {
                        state->timers[which] += value;
                    } else if (which == STORY_TIMER_ALL) {
                        for (i = 0; i < STORY_TIMER_NUM; i++) {
                            state->timers[i] += value;
                        }
                    }
                    break;
                case STORY_TIMER_STOP:
                    if (which < STORY_TIMER_NUM) {
                        if (value != 0) {
                            runner->timers_stopped |= story_bit((u32)which);
                        } else {
                            runner->timers_stopped &= ~story_bit((u32)which);
                        }
                    } else if (which == STORY_TIMER_ALL) {
                        /* (the console stops / runs bit `which` eight times, not the eight timers) */
                        for (i = 0; i < STORY_TIMER_NUM; i++) {
                            if (value != 0) {
                                runner->timers_stopped |= story_bit((u32)which);
                            } else {
                                runner->timers_stopped &= ~story_bit((u32)which);
                            }
                        }
                    }
                    break;
                default:
                    OSReport("Action Error\n");
                    break;
            }
            break;
        }
        /* Store one race parameter for STORY_ACT_RACE_SETUP (racers is also used by STORY_ACT_RACERS_SET). */
        case STORY_ACT_RACE_PARAM: {
            s32 value = cmd->args[1];

            switch (cmd->args[0]) {
                case STORY_RACE_PARAM_NEXT_MODE:
                    runner->next_mode = (u8)value;
                    break;
                case STORY_RACE_PARAM_COURSE:
                    runner->course = (u8)value;
                    break;
                case STORY_RACE_PARAM_LAPS:
                    runner->laps = (u8)value;
                    break;
                case STORY_RACE_PARAM_RACERS:
                    runner->racers = (u8)value;
                    break;
                case STORY_RACE_PARAM_TIME_LIMIT:
                    runner->time_limit = (u8)value;
                    break;
                case STORY_RACE_PARAM_CHECKPOINT_BONUS:
                    runner->checkpoint_bonus = (u8)value;
                    break;
                case STORY_RACE_PARAM_FLAGS:
                    runner->race_flags = value;
                    break;
                default:
                    OSReport("Action Error\n");
                    break;
            }
            break;
        }
        /* Build the race from the stored parameters, then set the time limit if any. */
        case STORY_ACT_RACE_SETUP:
            game_setup_race(NULL, runner->laps, 1, runner->course, runner->next_mode, runner->racers,
                            runner->race_flags);
            if (runner->time_limit != 0) {
                game_set_time_limit(runner->time_limit, runner->checkpoint_bonus, 0, 0, 0, 0);
            }
            break;
        /* Clear the player and computer racer lists back to empty. */
        case STORY_ACT_RACERS_CLEAR:
            for (i = 0; i < STORY_PLAYER_NUM; i++) {
                runner->player_machine[i] = 0xFF;
                runner->player_color[i] = 0xFF;
                runner->player_flags[i] = 0;
            }
            for (i = 0; i < STORY_ENEMY_NUM; i++) {
                runner->enemy_machine[i] = 0xFF;
                runner->enemy_color[i] = 0xFF;
                runner->enemy_flags[i] = 0;
            }
            break;
        /* Store the player's controller port (the slot STORY_ACT_RACER_ADD fills). */
        case STORY_ACT_PAD:
            runner->player_pad = *(const u8*)cmd->ptr; /* port: args[0] is the pointer itself on the console */
            break;
        /* Add a racer: sub 0 / 2 the player's machine (slot player_pad), sub 1 / 3 the first free computer slot;
         * sub 2 / 3 also set STORY_RACER_FLAG_COMMON_MODEL. */
        case STORY_ACT_RACER_ADD: {
            s32 sub = cmd->args[0];
            s32 machine = cmd->args[1];
            s32 color = cmd->args[2];

            switch (sub) {
                case 0:
                case 2:
                    runner->player_car = 0;
                    runner->player_machine[runner->player_pad] = (u8)machine;
                    runner->player_color[runner->player_pad] = (u8)color;
                    runner->player_flags[runner->player_pad] = (sub == 2) ? STORY_RACER_FLAG_COMMON_MODEL : 0;
                    break;
                case 1:
                case 3:
                    for (i = 0; i < STORY_ENEMY_NUM && runner->enemy_machine[i] != 0xFF; i++) {
                    }
                    if (i == STORY_ENEMY_NUM) {
                        OSReport("enemy car set error\n");
                    }
                    /* port: with all slots taken the console writes one entry past the lists */
                    if (i < STORY_ENEMY_NUM) {
                        runner->enemy_machine[i] = (u8)machine;
                        runner->enemy_color[i] = (u8)color;
                        runner->enemy_flags[i] = (sub == 3) ? STORY_RACER_FLAG_COMMON_MODEL : 0;
                    }
                    break;
                default:
                    OSReport("Action Error\n");
                    break;
            }
            break;
        }
        /* Hand the racer lists to the race: one player and racers - 1 computer racers. */
        case STORY_ACT_RACERS_SET:
            game_set_players(1, runner->player_machine, runner->player_color, runner->player_flags);
            game_set_cpu_racers((u8)(runner->racers - 1), runner->enemy_machine, runner->enemy_color, runner->enemy_flags);
            break;
        /* Set or clear flag bits of one physics object of `kind`, or of all of them (index -1). */
        case STORY_ACT_PHYS_FLAGS: {
            s32 sub = cmd->args[0];
            s16 kind = (s16)cmd->args[1];
            s32 index = cmd->args[2];
            u32 mask = (u32)cmd->args[3];
            s16 j;

            switch (sub) {
                case STORY_PHYS_FLAGS_SET_LO:
                    if (index != -1) {
                        phys_get_obj(kind, (s16)index)->flags |= mask;
                    } else {
                        for (j = 0; j < phys_get_count(kind); j++) {
                            phys_get_obj(kind, j)->flags |= mask;
                        }
                    }
                    break;
                case STORY_PHYS_FLAGS_SET_HI:
                    if (index != -1) {
                        phys_get_obj(kind, (s16)index)->flags |= (u64)mask << 32;
                    } else {
                        for (j = 0; j < phys_get_count(kind); j++) {
                            phys_get_obj(kind, j)->flags |= (u64)mask << 32;
                        }
                    }
                    break;
                case STORY_PHYS_FLAGS_CLEAR_LO:
                    if (index != -1) {
                        phys_get_obj(kind, (s16)index)->flags &= ~(u64)mask;
                    } else {
                        for (j = 0; j < phys_get_count(kind); j++) {
                            phys_get_obj(kind, j)->flags &= ~(u64)mask;
                        }
                    }
                    break;
                case STORY_PHYS_FLAGS_CLEAR_HI:
                    if (index != -1) {
                        phys_get_obj(kind, (s16)index)->flags &= ~((u64)mask << 32);
                    } else {
                        for (j = 0; j < phys_get_count(kind); j++) {
                            phys_get_obj(kind, j)->flags &= ~((u64)mask << 32);
                        }
                    }
                    break;
                /* Clear PHYS_FLAG_STOP on the objects of `kind` whose `object` equals (index << 4) | mask. */
                case STORY_PHYS_FLAGS_CLEAR_STOP: {
                    u32 key = ((u32)index << 4) | mask;
                    PhysObj* obj;

                    for (i = 0; i < phys_get_count(kind); i++) {
                        obj = phys_get_obj(kind, (s16)i);
                        if ((u32)(s32)obj->object == key) {
                            obj->flags &= ~(u64)PHYS_FLAG_STOP;
                        }
                    }
                    break;
                }
                default:
                    OSReport("Action Error\n");
                    break;
            }
            break;
        }
        /* Set, add to or subtract from a machine value of the machines story_script_cars selects (grid and
         * damage act at once instead). */
        case STORY_ACT_CAR_PARAM: {
            s32 param = cmd->args[1];
            s32 mode = cmd->args[2];
            f32 value = cmd->value;
            u16* top = NULL;
            f32* field = NULL;
            f32 def = 0.0f; /* port: left undefined (a register's old value) by the console for the parameters
                               without a default */
            Car* car;
            const CarParam* params;

            /* (value, mode and the pointers carry over from one machine to the next, as on the console) */
            story_script_cars(runner, cmd->args[0], &first, &last);
            for (i = first; i <= last; i++) {
                car = car_get(i);
                params = &g_sel_machine_params[car->machine];
                /* Pick the parameter, its default and the field to write. */
                switch (param) {
                    case STORY_CAR_PARAM_MASS:
                        def = params->stats[CAR_PARAM_WEIGHT];
                        field = &car->mass;
                        break;
                    case STORY_CAR_PARAM_ACCELERATION:
                        def = params->stats[CAR_PARAM_ACCELERATION];
                        field = &car->acceleration;
                        break;
                    case STORY_CAR_PARAM_TOP_SPEED:
                        def = params->stats[CAR_PARAM_TOP_SPEED];
                        field = &car->top_speed;
                        break;
                    /* Grid: all machines go back on the start grid with speed `value` (once per selected machine). */
                    case STORY_CAR_PARAM_GRID:
                        car_grid_place_all_speed(value);
                        mode = STORY_SET_NONE;
                        break;
                    case STORY_CAR_PARAM_GRIP_LIMIT:
                        def = params->stats[CAR_PARAM_GRIP_LIMIT];
                        field = &car->grip_limit;
                        break;
                    case STORY_CAR_PARAM_SIDE_GRIP_STRENGTH:
                        def = params->stats[CAR_PARAM_SLIDE_GRIP_LIMIT];
                        field = &car->side_grip_strength;
                        break;
                    /* Damage: coli_car_damage(value) at once; no field is written. */
                    case STORY_CAR_PARAM_DAMAGE:
                        coli_car_damage(car, value);
                        mode = STORY_SET_NONE;
                        break;
                    case STORY_CAR_PARAM_TURN_TORQUE:
                        def = params->stats[CAR_PARAM_TURN_TORQUE];
                        field = &car->turn_torque;
                        break;
                    case STORY_CAR_PARAM_THROTTLE_DECAY:
                        def = params->stats[CAR_PARAM_THROTTLE_DECAY];
                        field = &car->throttle_decay;
                        break;
                    /* Energy: STORY_SET sets the value and its top (default 100);
                     * otherwise the default is the top and adding stops at the top. */
                    case STORY_CAR_PARAM_ENERGY:
                        if (mode == STORY_SET) {
                            def = 100.0f;
                            top = &car->energy_max;
                            field = &car->energy;
                        } else {
                            def = (f32)car->energy_max;
                            field = &car->energy;
                            top = NULL;
                            /* adding: at most up to the top */
                            if (mode == STORY_SET_ADD && car->energy + value > (f32)car->energy_max) {
                                value = (f32)car->energy_max - car->energy;
                            }
                        }
                        break;
                    /* Unknown parameter: nothing is written. */
                    default:
                        mode = STORY_SET_NONE;
                        break;
                }
                /* STORY_VALUE_DEFAULT takes the parameter's default. */
                if (value == STORY_VALUE_DEFAULT) {
                    value = def;
                }
                /* The top is only set by Energy with STORY_SET. */
                if (top != NULL) {
                    switch (mode) {
                        case STORY_SET_NONE:
                            break;
                        case STORY_SET:
                            *top = (u16)(s32)value;
                            break;
                        case STORY_SET_ADD:
                            *top = (u16)(*top + (s32)value);
                            break;
                        case STORY_SET_SUB:
                            *top = (u16)(*top - (s32)value);
                            break;
                        default:
                            OSReport("Action Error\n");
                            break;
                    }
                }
                /* Write the value to the chosen field (set / add / subtract); an unknown mode is reported. */
                if (field != NULL) {
                    switch (mode) {
                        case STORY_SET_NONE:
                            break;
                        case STORY_SET:
                            *field = value;
                            break;
                        case STORY_SET_ADD:
                            *field += value;
                            break;
                        case STORY_SET_SUB:
                            *field -= value;
                            break;
                        default:
                            OSReport("Action Error\n");
                            break;
                    }
                }
            }
            break;
        }
        /* Change Car.flags of the selected machines: set the word, one bit on / off, or a mask on / off. */
        case STORY_ACT_CAR_FLAGS: {
            s32 sub = cmd->args[1];
            u32 value = (u32)cmd->args[2];
            u32 bit = story_bit(value);
            Car* car;

            story_script_cars(runner, cmd->args[0], &first, &last);
            for (i = first; i <= last; i++) {
                car = car_get(i);
                switch (sub) {
                    case STORY_BITS_SET:
                        car->flags = value;
                        break;
                    case STORY_BITS_ON:
                        car->flags |= bit;
                        break;
                    case STORY_BITS_OFF:
                        car->flags &= ~bit;
                        break;
                    case STORY_BITS_OR:
                        car->flags |= value;
                        break;
                    case STORY_BITS_AND_NOT:
                        car->flags &= ~value;
                        break;
                    default:
                        OSReport("Action Error\n");
                        break;
                }
            }
            break;
        }
        /* Apply the same bit operations to SelMachineModel.flags. */
        case STORY_ACT_MODEL_FLAGS: {
            s32 sub = cmd->args[1];
            u32 value = (u32)cmd->args[2];
            u32 bit = story_bit(value);
            SelMachineModel* model;

            story_script_cars(runner, cmd->args[0], &first, &last);
            for (i = first; i <= last; i++) {
                model = car_model_get((s8)i);
                switch (sub) {
                    case STORY_BITS_SET:
                        model->flags = value;
                        break;
                    case STORY_BITS_ON:
                        model->flags |= bit;
                        break;
                    case STORY_BITS_OFF:
                        model->flags &= ~bit;
                        break;
                    case STORY_BITS_OR:
                        model->flags |= value;
                        break;
                    case STORY_BITS_AND_NOT:
                        model->flags &= ~value;
                        break;
                    default:
                        OSReport("Action Error\n");
                        break;
                }
            }
            break;
        }
        /* Set the material colour of each selected machine's model. */
        case STORY_ACT_MODEL_COLOR: {
            s32 color = cmd->args[1];

            story_script_cars(runner, cmd->args[0], &first, &last);
            for (i = first; i <= last; i++) {
                car_model_set_mat_color(car_model_get((s8)i), color);
            }
            break;
        }
        /* Place one machine on the course at x = value, z = args[1] (y 1, nearest track node) with speed args[2]. */
        case STORY_ACT_CAR_PLACE: {
            f32 z = (f32)cmd->args[1];
            f32 speed = (f32)cmd->args[2];
            s32 index = cmd->args[0];
            f32 x = cmd->value;
            Car* car = car_get(index);
            u32 flags;

            car_get_course(index);
            flags = car_get_flags(index);
            car_place_on_course(car, -1, speed, x, 1.0f, z);
            car_rank_reset();
            /* Restore the flags from before the placement, keeping CAR_FLAG_STARTED if the placement set it. */
            car->flags = flags | (car->flags & CAR_FLAG_STARTED);
            break;
        }
        /* Place one machine at distance args[1] along the track, value across, with speed args[2]. */
        case STORY_ACT_CAR_PLACE_AT: {
            f32 dist = (f32)cmd->args[1];
            f32 speed = (f32)cmd->args[2];
            s32 index = cmd->args[0];
            f32 across = cmd->value;
            Car* car = car_get(index);
            u32 flags;
            s32 node;
            f32 t;
            Vec pos;

            car_get_course(index);
            flags = car_get_flags(index);
            node = coli_track_find_node_at_dist(&t, 0, dist);
            coli_track_search_node(node, NULL, t);
            coli_seg_get_surface_pos(&coli_get_work()->segs[0], &pos, across);
            car_place_on_course(car, node, speed, pos.x, pos.y, pos.z);
            car_rank_reset();
            /* Restore the flags from before the placement, keeping CAR_FLAG_STARTED if the placement set it. */
            car->flags = flags | (car->flags & CAR_FLAG_STARTED);
            break;
        }
        case STORY_ACT_CPU_MODE: {
            s32 mode = cmd->args[1];
            u32 mask = (u32)cmd->args[2];
            CarCpu* cpu;

            story_script_cars(runner, cmd->args[0], &first, &last);
            for (i = first; i <= last; i++) {
                cpu = car_get(i)->cpu;
                switch (mode) {
                    case STORY_CPU_FLAGS_ON:
                        cpu->flags |= mask;
                        break;
                    case STORY_CPU_FLAGS_OFF:
                        cpu->flags &= ~mask;
                        break;
                    case 0:
                        cpu->flags &= ~CAR_CPU_FLAG_SCRIPT_DRIVE;
                        cpu->mode = 0;
                        break;
                    default:
                        cpu->flags |= CAR_CPU_FLAG_SCRIPT_DRIVE;
                        cpu->mode = (u8)mode;
                        break;
                }
            }
            break;
        }
        case STORY_ACT_RACE_MODE:
            switch (cmd->args[0]) {
                case 0:
                    g_race_mode.rival = (s8)cmd->args[1];
                    break;
                case 1:
                    g_race_mode.show_ranks = (s8)cmd->args[1];
                    break;
                default:
                    OSReport("Action Error\n");
                    break;
            }
            break;
        case STORY_ACT_CAR_RESET: {
            Car* car = car_get(cmd->args[0]);
            Vec momentum = car->momentum;
            Vec saved_vec = car->angular_momentum;
            f32 saved_value = car->throttle_level;
            f32 speed = car->speed;

            coli_car_fall_off(car);
            car->throttle_level = saved_value;
            car->speed = speed;
            car->momentum = momentum;
            car->angular_momentum = saved_vec;
            break;
        }
        case STORY_ACT_LINKS: {
            s32 value = cmd->args[1];

            /* Fill one entry of g_story_links (read by the mission displays and the background): a timer, a machine's
             * speed or course, the race settings, a number or a pointer. */
            switch (cmd->args[0]) {
                case 0:
                    if (value < STORY_TIMER_NUM) {
                        g_story_links.timer = &state->timers[value];
                    } else {
                        OSReport("Action Error\n");
                    }
                    break;
                case 1:
                    g_story_links.speed = &car_get(value)->speed;
                    break;
                case 2:
                    g_story_links.course = car_get(value)->course;
                    break;
                case 3:
                    g_story_links.settings = runner->settings;
                    break;
                case 4:
                    g_story_links.value = value;
                    break;
                case 5:
                    g_story_links.bg_time_offset = cmd->ptr; /* port: args[1] is the pointer itself on the console */
                    break;
                default:
                    OSReport("Action Error\n");
                    break;
            }
            break;
        }
        /* STORY_ACT_PLAYERS_CPU: hand the players' machines to the computer or back. */
        case STORY_ACT_PLAYERS_CPU:
            if (cmd->args[0] != 0) {
                cars_hand_players_to_cpu();
            } else {
                car_debug_return_players();
            }
            break;
        /* Set the camera kind of view 0 (other views are reported as errors). */
        case STORY_ACT_CAMERA:
            if (cmd->args[0] == 0) {
                camera_set_kind(0, (s16)cmd->args[1]);
            } else {
                OSReport("Action Error\n");
            }
            break;
        /* STORY_ACT_COUNTER: set or add to one counter, or all of them. */
        case STORY_ACT_COUNTER: {
            s32 sub = cmd->args[0];
            s32 which = cmd->args[1];
            s32 value = cmd->args[2];

            /* sub 0: set, sub 1: add; which == STORY_COUNTER_NUM means every counter. */
            switch (sub) {
                case 0:
                    if (which < STORY_COUNTER_NUM) {
                        state->counters[which] = value;
                    } else if (which == STORY_COUNTER_NUM) {
                        for (i = 0; i < STORY_COUNTER_NUM; i++) {
                            state->counters[i] = value;
                        }
                    }
                    break;
                case 1:
                    if (which < STORY_COUNTER_NUM) {
                        state->counters[which] += value;
                    } else if (which == STORY_COUNTER_NUM) {
                        for (i = 0; i < STORY_COUNTER_NUM; i++) {
                            state->counters[i] += value;
                        }
                    }
                    break;
                default:
                    OSReport("Action Error\n");
                    break;
            }
            break;
        }
        /* Change a flag word: the script's result or flags, the race settings' flags, or the word at cmd->ptr. */
        case STORY_ACT_FLAGS: {
            s32 sub = cmd->args[0];
            u32 value = (u32)cmd->args[2];
            u32* flags;

            switch (cmd->args[1]) {
                case STORY_VAR_RESULT:
                    flags = &state->result;
                    break;
                case STORY_VAR_FLAGS:
                    flags = &state->flags;
                    break;
                case STORY_VAR_SETTINGS:
                    flags = &runner->settings->flags;
                    break;
                default:
                    flags = cmd->ptr; /* port: args[1] is the pointer itself on the console */
                    break;
            }
            switch (sub) {
                case STORY_BITS_SET:
                    *flags = value;
                    break;
                case STORY_BITS_ON:
                    *flags |= story_bit(value);
                    break;
                case STORY_BITS_OFF:
                    *flags &= ~story_bit(value);
                    break;
                case STORY_BITS_OR:
                    *flags |= value;
                    break;
                case STORY_BITS_AND_NOT:
                    *flags &= ~value;
                    break;
                default:
                    OSReport("Action Error\n");
                    break;
            }
            break;
        }
        /* Play a sound effect or music (not while muted or after the race ended), or add bits to g_sound_bgm_flags. */
        case STORY_ACT_SOUND: {
            s32 sub = cmd->args[0];
            s32 value = cmd->args[1];
            ADXT stream;

            /* Pick the music stream from args[2]. */
            if (cmd->args[2] == 0) {
                stream = g_sound_streams->adxt[0];
            } else {
                stream = g_sound_streams->adxt[1];
            }
            switch (sub) {
                case 0:
                    if (runner->mute == 0 && game_race_ended() == 0) {
                        sound_se_play((u32)value);
                    }
                    break;
                case 1:
                    if (runner->mute == 0 && game_race_ended() == 0) {
                        sound_bgm_play(stream, (u8)value);
                    }
                    break;
                case 2:
                    g_sound_bgm_flags |= (u32)value;
                    break;
            }
            break;
        }
        /* Set up overlay slot overlay_next: off, or black / red with its alpha rising or falling by `speed`
         * every frame. */
        case STORY_ACT_OVERLAY: {
            s32 sub = cmd->args[0];
            f32 speed = cmd->value;
            u8 n = runner->overlay_next;

            switch (sub) {
                case STORY_OVERLAY_OFF:
                    runner->overlay_color[n] = overlay_black;
                    runner->overlay_mode[n] = STORY_OVERLAY_MODE_OFF;
                    runner->overlay_speed[n] = 0.0f;
                    runner->overlay_alpha[n] = 0.0f;
                    break;
                case STORY_OVERLAY_IN:
                    runner->overlay_color[n] = overlay_black;
                    runner->overlay_mode[n] = STORY_OVERLAY_MODE_IN;
                    runner->overlay_alpha[n] = 0.0f;
                    runner->overlay_speed[n] = speed;
                    break;
                case STORY_OVERLAY_OUT:
                    runner->overlay_color[n] = overlay_black;
                    runner->overlay_mode[n] = STORY_OVERLAY_MODE_OUT;
                    runner->overlay_alpha[n] = 1.0f;
                    runner->overlay_speed[n] = -speed;
                    break;
                case STORY_OVERLAY_OUT_RED:
                    runner->overlay_color[n] = overlay_red;
                    runner->overlay_mode[n] = STORY_OVERLAY_MODE_OUT;
                    runner->overlay_alpha[n] = 1.0f;
                    runner->overlay_speed[n] = -speed;
                    break;
                case STORY_OVERLAY_IN_RED:
                    runner->overlay_color[n] = overlay_red;
                    runner->overlay_mode[n] = STORY_OVERLAY_MODE_IN;
                    runner->overlay_alpha[n] = 0.0f;
                    runner->overlay_speed[n] = speed;
                    break;
            }
            /* Next slot; once both are used, the last slot is set up again. */
            runner->overlay_next++;
            if (runner->overlay_next >= STORY_OVERLAY_NUM) {
                runner->overlay_next--;
            }
            break;
        }
        /* Store the race class (g_race_setup.race_class). */
        case STORY_ACT_RACE_CLASS:
            g_race_setup.race_class = (s16)cmd->args[0];
            break;
    }
    /* Muted: clear the race sound flag 1 (g_sound_race_flags, see the header). */
    if (runner->mute != 0) {
        g_sound_race_flags &= ~1u;
    }
}

/* ---------------------------------------------------------------------------------------------- */
/* Data: the scenario scripts of the chapters (.data 0x0 .. 0x12E68)                              */
/* ---------------------------------------------------------------------------------------------- */

/* StoryScriptCmd, the commands and their arguments: story_mode.h; the interpreter: story_script_main. */
/* clang-format off */

/* g_story_ch1_script0 (.data 0x0): chapter 1, StoryChapter.scripts[0] */
const StoryScriptCmd g_story_ch1_script0[28] = {
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_TIME_LIMIT, 80}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_GE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_TIME_LIMIT, 60}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_GE, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_TIME_LIMIT, 60}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_NEXT_MODE, 9}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_COURSE, 37}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_LAPS, 3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_CHECKPOINT_BONUS}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_FLAGS, 0x40000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_RACERS, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_SETUP, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACERS_CLEAR, {0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PAD, {STORY_ARG_PTR}, 0.0f, &g_race_mode.main_port},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {0, 6, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACERS_SET, {0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_MODE, {0, -1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_MODE, {1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_CLASS, {5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_CLASS, {6}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_CLASS, {7}, 0.0f, NULL},
    {STORY_CMD_END, 0, {0}, 0.0f, NULL},
};

/* g_story_ch1_script1 (.data 0x2A0): chapter 1, StoryChapter.scripts[1] */
const StoryScriptCmd g_story_ch1_script1[3] = {
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {0, 15}, 0.0f, NULL},
    {STORY_CMD_END, 0, {0}, 0.0f, NULL},
};

/* g_story_ch1_script2 (.data 0x2E8): chapter 1, StoryChapter.scripts[2] */
const StoryScriptCmd g_story_ch1_script2[4] = {
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_SET}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_SET, STORY_VAR_FLAGS}, 0.0f, NULL},
    {STORY_CMD_END, 0, {0}, 0.0f, NULL},
};

/* g_story_ch1_script3 (.data 0x348): chapter 1, StoryChapter.scripts[3] */
const StoryScriptCmd g_story_ch1_script3[78] = {
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x20000000}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x400000}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x10000000}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x200000}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x20000}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x4000}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_TRIGGER, STORY_TRG_PHYS, {STORY_PHYS_HIT_CAR, 1, -1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 1, 22}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x800}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {0, (s32)0xA90A0400}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {0, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {4}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_TIMER, {1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x800}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {STORY_TIMER_RACE_TIME, STORY_CMP_GT, 4800}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x20000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_GE, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {STORY_TIMER_RACE_TIME, STORY_CMP_GT, 3600}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x20000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_GE, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {STORY_TIMER_RACE_TIME, STORY_CMP_GT, 3600}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x20000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_PLAYER_AT_GOAL, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x20000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_PHYS, {STORY_PHYS_REMAINING, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAMERA, {0, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 6, 120}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {0, 6}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PLAYERS_CPU, {1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x20000}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x200}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x2}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {0, (s32)0xA9011600}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_RESULT, (s32)STORY_RESULT_CLEAR}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_NO_PLAYER_RACING, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 7, 120}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x20000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_SETTINGS, 0x80080}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x80}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 7, 120}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_PAD, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {7, STORY_CMP_LT, 180}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 7}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_PLAYER_AT_GOAL, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_SETTINGS, 0x80080}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x20000}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x80}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x100}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 6, 120}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {0, 6}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_OVERLAY, {STORY_OVERLAY_IN}, 0.016666668f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {6, STORY_CMP_EQ, 118}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {2, 0xA0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {1, 39}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {0, (s32)0xA9011500}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_RESULT, (s32)STORY_RESULT_FAIL}, 0.0f, NULL},
    {STORY_CMD_END, 0, {0}, 0.0f, NULL},
};

/* g_story_ch2_script0 (.data 0xA98): chapter 2, StoryChapter.scripts[0] */
const StoryScriptCmd g_story_ch2_script0[21] = {
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_NEXT_MODE, 9}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_COURSE, 38}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_LAPS, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_RACERS, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_FLAGS, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_SETUP, {0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACERS_CLEAR, {0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PAD, {STORY_ARG_PTR}, 0.0f, &g_race_mode.main_port},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {0, 6, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 4, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACERS_SET, {0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_MODE, {0, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_MODE, {1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_CLASS, {5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_CLASS, {6}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_CLASS, {7}, 0.0f, NULL},
    {STORY_CMD_END, 0, {0}, 0.0f, NULL},
};

/* g_story_ch2_script1 (.data 0xC90): chapter 2, StoryChapter.scripts[1] */
const StoryScriptCmd g_story_ch2_script1[4] = {
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {0, 10}, -2.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {1, 11}, 2.0e1f, NULL},
    {STORY_CMD_END, 0, {0}, 0.0f, NULL},
};

/* g_story_ch2_script2 (.data 0xCF0): chapter 2, StoryChapter.scripts[2] */
const StoryScriptCmd g_story_ch2_script2[9] = {
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_SET}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_SET, STORY_VAR_FLAGS}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {1, STORY_CAR_PARAM_ACCELERATION, STORY_SET}, STORY_VALUE_DEFAULT, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {1, STORY_CAR_PARAM_TOP_SPEED, STORY_SET}, STORY_VALUE_DEFAULT, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {1, STORY_CAR_PARAM_ACCELERATION, STORY_SET_ADD}, 0.5f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {1, STORY_CAR_PARAM_TOP_SPEED, STORY_SET_ADD}, 0.5f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {1, STORY_CAR_PARAM_ENERGY, STORY_SET}, 1.0e4f, NULL},
    {STORY_CMD_END, 0, {0}, 0.0f, NULL},
};

/* g_story_ch2_script3 (.data 0xDC8): chapter 2, StoryChapter.scripts[3] */
const StoryScriptCmd g_story_ch2_script3[194] = {
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x4000000}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x1000000}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x10000000}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x200000}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x1000}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 16}, 0.5f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 6}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 18}, 0.5f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 6}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 20}, 0.5f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 6}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_GE, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {1, 0, STORY_CMP_GE, 37}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {1, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 7}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_GE, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {1, 0, STORY_CMP_GE, 36}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {1, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 7}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GT, 39}, 1.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 2, 180}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 180}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PHYS_FLAGS, {4, 2, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_GE, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 180}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PHYS_FLAGS, {4, 2, 1, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_GE, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 180}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PHYS_FLAGS, {4, 2, 1, 0x2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 2, STORY_CMP_GE}, 0.8f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 2, 780}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 780}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PHYS_FLAGS, {4, 2, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_GE, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 780}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PHYS_FLAGS, {4, 2, 2, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_GE, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 780}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PHYS_FLAGS, {4, 2, 2, 0x2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 2, STORY_CMP_GE, 6}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 2, 1380}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 1380}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PHYS_FLAGS, {4, 2, 3}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_GE, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 1380}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PHYS_FLAGS, {4, 2, 3, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_GE, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 1380}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PHYS_FLAGS, {4, 2, 3, 0x2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 2, STORY_CMP_GE, 10}, 0.3f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 2, 1980}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 1980}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PHYS_FLAGS, {4, 2, 4}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_GE, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 1980}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PHYS_FLAGS, {4, 2, 4, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_GE, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 1980}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PHYS_FLAGS, {4, 2, 4, 0x2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 2, STORY_CMP_GE, 16}, 0.5f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 2, 2580}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 2580}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PHYS_FLAGS, {4, 2, 5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_GE, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 2580}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PHYS_FLAGS, {4, 2, 5, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_GE, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 2580}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PHYS_FLAGS, {4, 2, 5, 0x2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 2, STORY_CMP_GE, 19}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 2, 3180}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 3180}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PHYS_FLAGS, {4, 2, 6}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_GE, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 3180}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PHYS_FLAGS, {4, 2, 6, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_GE, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 3180}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PHYS_FLAGS, {4, 2, 6, 0x2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 2, STORY_CMP_GE, 23}, 0.5f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 2, 3780}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 3780}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PHYS_FLAGS, {4, 2, 7}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_GE, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 3780}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PHYS_FLAGS, {4, 2, 7, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_GE, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 3780}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PHYS_FLAGS, {4, 2, 7, 0x2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 2, STORY_CMP_GE, 28}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 2, 4380}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 4380}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PHYS_FLAGS, {4, 2, 8}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_GE, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 4380}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PHYS_FLAGS, {4, 2, 8, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_GE, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 4380}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PHYS_FLAGS, {4, 2, 8, 0x2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 2, STORY_CMP_GE, 30}, 0.5f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 2, 4980}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 4980}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PHYS_FLAGS, {4, 2, 9}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_GE, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 4980}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PHYS_FLAGS, {4, 2, 9, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_GE, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 4980}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PHYS_FLAGS, {4, 2, 9, 0x2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 2, STORY_CMP_GE, 32}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 2, 5580}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 5580}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PHYS_FLAGS, {4, 2, 10}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_GE, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 5580}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PHYS_FLAGS, {4, 2, 10, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_GE, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 5580}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PHYS_FLAGS, {4, 2, 10, 0x2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_TIMER, {1, STORY_CMP_EQ, 60}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x400}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {0, (s32)0xA9061900}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_TIMER, {1, STORY_CMP_EQ, 54}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x400}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_TRIGGER, STORY_TRG_TIMER, {1, STORY_CMP_EQ, 48}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x400}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_TRIGGER, STORY_TRG_TIMER, {1, STORY_CMP_EQ, 42}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x400}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_TRIGGER, STORY_TRG_TIMER, {1, STORY_CMP_EQ, 36}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x400}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_TRIGGER, STORY_TRG_TIMER, {1, STORY_CMP_EQ, 30}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x400}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_PLAYER_AT_GOAL, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_PLAYER_TOP, {0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {0, STORY_CPU_FLAGS_ON, 0x1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {0, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 6, 120}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {0, 6}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x20000}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x200}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x2}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {0, (s32)0xA9011600}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAMERA, {0, 4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_OVERLAY, {STORY_OVERLAY_IN}, 0.016666668f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_RESULT, (s32)STORY_RESULT_CLEAR}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_NO_PLAYER_RACING, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 7, 120}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_PLAYER_AT_GOAL, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {0, STORY_CPU_FLAGS_ON, 0x1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {0, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 7}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {STORY_TIMER_RACE_TIME, STORY_CMP_GE, 0x1A5E0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 7}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_SETTINGS, 0x80080}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x20000}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x100}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 6, 120}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {0, 6}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_OVERLAY, {STORY_OVERLAY_IN}, 0.016666668f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {6, STORY_CMP_EQ, 118}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {2, 0xA0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {1, 39}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {0, (s32)0xA9011500}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_RESULT, (s32)STORY_RESULT_FAIL}, 0.0f, NULL},
    {STORY_CMD_END, 0, {0}, 0.0f, NULL},
};

/* g_story_ch3_script0 (.data 0x1FF8): chapter 3, StoryChapter.scripts[0] */
const StoryScriptCmd g_story_ch3_script0[30] = {
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_NEXT_MODE, 9}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_COURSE, 39}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_LAPS, 3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_RACERS, 12}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_SETUP, {0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACERS_CLEAR, {0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PAD, {STORY_ARG_PTR}, 0.0f, &g_race_mode.main_port},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {0, 6, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 28, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 9, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 3, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 8, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 13, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 19, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 12, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 14, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 16, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 17, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 10, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACERS_SET, {0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_MODE, {0, -1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_MODE, {1, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_CLASS, {5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_CLASS, {6}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_CLASS, {7}, 0.0f, NULL},
    {STORY_CMD_END, 0, {0}, 0.0f, NULL},
};

/* g_story_ch3_script1 (.data 0x22C8): chapter 3, StoryChapter.scripts[1] */
const StoryScriptCmd g_story_ch3_script1[14] = {
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {0, 32}, -7.5f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {1, 19}, -22.5f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {2, 45}, 7.5f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {3, 58}, 22.5f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {4, 71}, -22.5f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {5, 84}, -7.5f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {6, 97}, 7.5f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {7, 110}, 22.5f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {8, 123}, -22.5f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {9, 136}, -7.5f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {10, 149}, 7.5f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {11, 162}, 22.5f, NULL},
    {STORY_CMD_END, 0, {0}, 0.0f, NULL},
};

/* g_story_ch3_script2 (.data 0x2418): chapter 3, StoryChapter.scripts[2] */
const StoryScriptCmd g_story_ch3_script2[17] = {
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_SET}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_SET, STORY_VAR_FLAGS}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {STORY_CARS_ENEMIES, STORY_CAR_PARAM_TOP_SPEED, STORY_SET}, STORY_VALUE_DEFAULT, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {STORY_CARS_ENEMIES, STORY_CAR_PARAM_ACCELERATION, STORY_SET}, STORY_VALUE_DEFAULT, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {STORY_CARS_ENEMIES, STORY_CAR_PARAM_TOP_SPEED, STORY_SET_ADD}, 0.3f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {STORY_CARS_ENEMIES, STORY_CAR_PARAM_ACCELERATION, STORY_SET_ADD}, 0.4f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {11, STORY_CAR_PARAM_TOP_SPEED, STORY_SET_SUB}, 0.5f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {11, STORY_CAR_PARAM_ACCELERATION, STORY_SET_SUB}, 0.4f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {11, STORY_CAR_PARAM_TOP_SPEED, STORY_SET_SUB}, 0.4f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {11, STORY_CAR_PARAM_ACCELERATION, STORY_SET_SUB}, 0.3f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {11, STORY_CAR_PARAM_TOP_SPEED, STORY_SET_SUB}, 0.3f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {11, STORY_CAR_PARAM_ACCELERATION, STORY_SET_SUB}, 0.2f, NULL},
    {STORY_CMD_END, 0, {0}, 0.0f, NULL},
};

/* g_story_ch3_script3 (.data 0x25B0): chapter 3, StoryChapter.scripts[3] */
const StoryScriptCmd g_story_ch3_script3[687] = {
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x10000000}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {STORY_CARS_ENEMIES, 9}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 9}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 10}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 11}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 5}, 0.5f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {1, 0, STORY_CMP_GE}, 5.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {1, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 13}, 0.5f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {1, 0, STORY_CMP_GE}, 5.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {1, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 20}, 0.5f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {1, 0, STORY_CMP_GE}, 5.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {1, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 22}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 14}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 32}, 0.2f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 12}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 33}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {1, 0, STORY_CMP_GE}, 4.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {1, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 35}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 9}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 35}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 10}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 35}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 11}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 36}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {1, 0, STORY_CMP_GE}, 4.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {1, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 12}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 37}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {1, 0, STORY_CMP_GE}, 3.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {1, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 39}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {1, 0, STORY_CMP_GE}, 3.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {1, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 52}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 14}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 57}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 9}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {1, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 56}, 0.5f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 10}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {1, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 56}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 11}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {1, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {2, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {2, 9}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {2, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {2, 10}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {2, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {2, 11}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {2, 2, STORY_CMP_GE, 5}, 0.5f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {2, 0, STORY_CMP_GE}, 5.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {2, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {2, 2, STORY_CMP_GE, 13}, 0.5f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {2, 0, STORY_CMP_GE}, 5.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {2, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {2, 2, STORY_CMP_GE, 20}, 0.5f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {2, 0, STORY_CMP_GE}, 5.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {2, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {2, 2, STORY_CMP_GE, 22}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {2, 14}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {2, 2, STORY_CMP_GE, 32}, 0.2f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {2, 12}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {2, 2, STORY_CMP_GE, 33}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {2, 0, STORY_CMP_GE}, 4.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {2, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {2, 2, STORY_CMP_GE, 35}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {2, 9}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {2, 2, STORY_CMP_GE, 35}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {2, 10}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {2, 2, STORY_CMP_GE, 35}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {2, 11}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {2, 2, STORY_CMP_GE, 36}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {2, 0, STORY_CMP_GE}, 4.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {2, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {2, 12}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {2, 2, STORY_CMP_GE, 37}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {2, 0, STORY_CMP_GE}, 3.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {2, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {2, 2, STORY_CMP_GE, 39}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {2, 0, STORY_CMP_GE}, 3.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {2, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {2, 2, STORY_CMP_GE, 52}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {2, 14}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {2, 2, STORY_CMP_GE, 57}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {2, 9}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {2, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {2, 2, STORY_CMP_GE, 56}, 0.5f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {2, 10}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {2, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {2, 2, STORY_CMP_GE, 56}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {2, 11}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {2, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {3, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {3, 9}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {3, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {3, 10}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {3, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {3, 11}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {3, 2, STORY_CMP_GE, 5}, 0.5f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {3, 0, STORY_CMP_GE}, 5.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {3, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {3, 2, STORY_CMP_GE, 13}, 0.5f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {3, 0, STORY_CMP_GE}, 5.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {3, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {3, 2, STORY_CMP_GE, 20}, 0.5f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {3, 0, STORY_CMP_GE}, 5.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {3, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {3, 2, STORY_CMP_GE, 22}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {3, 14}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {3, 2, STORY_CMP_GE, 32}, 0.2f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {3, 12}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {3, 2, STORY_CMP_GE, 33}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {3, 0, STORY_CMP_GE}, 4.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {3, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {3, 2, STORY_CMP_GE, 35}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {3, 9}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {3, 2, STORY_CMP_GE, 35}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {3, 10}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {3, 2, STORY_CMP_GE, 35}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {3, 11}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {3, 2, STORY_CMP_GE, 36}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {3, 0, STORY_CMP_GE}, 4.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {3, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {3, 12}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {3, 2, STORY_CMP_GE, 37}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {3, 0, STORY_CMP_GE}, 3.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {3, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {3, 2, STORY_CMP_GE, 39}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {3, 0, STORY_CMP_GE}, 3.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {3, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {3, 2, STORY_CMP_GE, 52}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {3, 14}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {3, 2, STORY_CMP_GE, 57}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {3, 9}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {3, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {3, 2, STORY_CMP_GE, 56}, 0.5f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {3, 10}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {3, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {3, 2, STORY_CMP_GE, 56}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {3, 11}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {3, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {4, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {4, 9}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {4, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {4, 10}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {4, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {4, 11}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {4, 2, STORY_CMP_GE, 5}, 0.5f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {4, 0, STORY_CMP_GE}, 5.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {4, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {4, 2, STORY_CMP_GE, 13}, 0.5f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {4, 0, STORY_CMP_GE}, 5.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {4, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {4, 2, STORY_CMP_GE, 20}, 0.5f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {4, 0, STORY_CMP_GE}, 5.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {4, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {4, 2, STORY_CMP_GE, 22}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {4, 14}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {4, 2, STORY_CMP_GE, 32}, 0.2f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {4, 12}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {4, 2, STORY_CMP_GE, 33}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {4, 0, STORY_CMP_GE}, 4.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {4, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {4, 2, STORY_CMP_GE, 35}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {4, 9}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {4, 2, STORY_CMP_GE, 35}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {4, 10}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {4, 2, STORY_CMP_GE, 35}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {4, 11}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {4, 2, STORY_CMP_GE, 36}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {4, 0, STORY_CMP_GE}, 4.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {4, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {4, 12}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {4, 2, STORY_CMP_GE, 37}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {4, 0, STORY_CMP_GE}, 3.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {4, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {4, 2, STORY_CMP_GE, 39}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {4, 0, STORY_CMP_GE}, 3.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {4, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {4, 2, STORY_CMP_GE, 52}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {4, 14}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {4, 2, STORY_CMP_GE, 57}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {4, 9}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {4, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {4, 2, STORY_CMP_GE, 56}, 0.5f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {4, 10}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {4, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {4, 2, STORY_CMP_GE, 56}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {4, 11}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {4, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {5, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {5, 9}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {5, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {5, 10}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {5, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {5, 11}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {5, 2, STORY_CMP_GE, 5}, 0.5f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {5, 0, STORY_CMP_GE}, 5.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {5, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {5, 2, STORY_CMP_GE, 13}, 0.5f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {5, 0, STORY_CMP_GE}, 5.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {5, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {5, 2, STORY_CMP_GE, 20}, 0.5f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {5, 0, STORY_CMP_GE}, 5.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {5, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {5, 2, STORY_CMP_GE, 22}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {5, 14}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {5, 2, STORY_CMP_GE, 32}, 0.2f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {5, 12}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {5, 2, STORY_CMP_GE, 33}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {5, 0, STORY_CMP_GE}, 4.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {5, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {5, 2, STORY_CMP_GE, 35}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {5, 9}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {5, 2, STORY_CMP_GE, 35}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {5, 10}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {5, 2, STORY_CMP_GE, 35}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {5, 11}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {5, 2, STORY_CMP_GE, 36}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {5, 0, STORY_CMP_GE}, 4.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {5, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {5, 12}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {5, 2, STORY_CMP_GE, 37}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {5, 0, STORY_CMP_GE}, 3.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {5, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {5, 2, STORY_CMP_GE, 39}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {5, 0, STORY_CMP_GE}, 3.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {5, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {5, 2, STORY_CMP_GE, 52}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {5, 14}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {5, 2, STORY_CMP_GE, 57}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {5, 9}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {5, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {5, 2, STORY_CMP_GE, 56}, 0.5f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {5, 10}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {5, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {5, 2, STORY_CMP_GE, 56}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {5, 11}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {5, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {6, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {6, 9}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {6, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {6, 10}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {6, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {6, 11}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {6, 2, STORY_CMP_GE, 5}, 0.5f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {6, 0, STORY_CMP_GE}, 5.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {6, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {6, 2, STORY_CMP_GE, 13}, 0.5f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {6, 0, STORY_CMP_GE}, 5.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {6, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {6, 2, STORY_CMP_GE, 20}, 0.5f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {6, 0, STORY_CMP_GE}, 5.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {6, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {6, 2, STORY_CMP_GE, 22}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {6, 14}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {6, 2, STORY_CMP_GE, 32}, 0.2f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {6, 12}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {6, 2, STORY_CMP_GE, 33}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {6, 0, STORY_CMP_GE}, 4.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {6, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {6, 2, STORY_CMP_GE, 35}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {6, 9}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {6, 2, STORY_CMP_GE, 35}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {6, 10}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {6, 2, STORY_CMP_GE, 35}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {6, 11}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {6, 2, STORY_CMP_GE, 36}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {6, 0, STORY_CMP_GE}, 4.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {6, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {6, 12}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {6, 2, STORY_CMP_GE, 37}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {6, 0, STORY_CMP_GE}, 3.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {6, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {6, 2, STORY_CMP_GE, 39}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {6, 0, STORY_CMP_GE}, 3.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {6, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {6, 2, STORY_CMP_GE, 52}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {6, 14}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {6, 2, STORY_CMP_GE, 57}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {6, 9}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {6, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {6, 2, STORY_CMP_GE, 56}, 0.5f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {6, 10}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {6, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {6, 2, STORY_CMP_GE, 56}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {6, 11}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {6, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {7, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {7, 9}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {7, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {7, 10}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {7, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {7, 11}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {7, 2, STORY_CMP_GE, 5}, 0.5f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {7, 0, STORY_CMP_GE}, 5.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {7, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {7, 2, STORY_CMP_GE, 13}, 0.5f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {7, 0, STORY_CMP_GE}, 5.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {7, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {7, 2, STORY_CMP_GE, 20}, 0.5f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {7, 0, STORY_CMP_GE}, 5.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {7, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {7, 2, STORY_CMP_GE, 22}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {7, 14}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {7, 2, STORY_CMP_GE, 32}, 0.2f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {7, 12}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {7, 2, STORY_CMP_GE, 33}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {7, 0, STORY_CMP_GE}, 4.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {7, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {7, 2, STORY_CMP_GE, 35}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {7, 9}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {7, 2, STORY_CMP_GE, 35}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {7, 10}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {7, 2, STORY_CMP_GE, 35}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {7, 11}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {7, 2, STORY_CMP_GE, 36}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {7, 0, STORY_CMP_GE}, 4.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {7, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {7, 12}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {7, 2, STORY_CMP_GE, 37}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {7, 0, STORY_CMP_GE}, 3.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {7, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {7, 2, STORY_CMP_GE, 39}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {7, 0, STORY_CMP_GE}, 3.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {7, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {7, 2, STORY_CMP_GE, 52}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {7, 14}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {7, 2, STORY_CMP_GE, 57}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {7, 9}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {7, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {7, 2, STORY_CMP_GE, 56}, 0.5f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {7, 10}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {7, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {7, 2, STORY_CMP_GE, 56}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {7, 11}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {7, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {8, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {8, 9}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {8, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {8, 10}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {8, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {8, 11}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {8, 2, STORY_CMP_GE, 5}, 0.5f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {8, 0, STORY_CMP_GE}, 5.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {8, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {8, 2, STORY_CMP_GE, 13}, 0.5f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {8, 0, STORY_CMP_GE}, 5.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {8, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {8, 2, STORY_CMP_GE, 20}, 0.5f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {8, 0, STORY_CMP_GE}, 5.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {8, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {8, 2, STORY_CMP_GE, 22}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {8, 14}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {8, 2, STORY_CMP_GE, 32}, 0.2f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {8, 12}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {8, 2, STORY_CMP_GE, 33}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {8, 0, STORY_CMP_GE}, 4.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {8, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {8, 2, STORY_CMP_GE, 35}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {8, 9}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {8, 2, STORY_CMP_GE, 35}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {8, 10}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {8, 2, STORY_CMP_GE, 35}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {8, 11}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {8, 2, STORY_CMP_GE, 36}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {8, 0, STORY_CMP_GE}, 4.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {8, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {8, 12}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {8, 2, STORY_CMP_GE, 37}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {8, 0, STORY_CMP_GE}, 3.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {8, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {8, 2, STORY_CMP_GE, 39}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {8, 0, STORY_CMP_GE}, 3.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {8, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {8, 2, STORY_CMP_GE, 52}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {8, 14}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {8, 2, STORY_CMP_GE, 57}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {8, 9}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {8, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {8, 2, STORY_CMP_GE, 56}, 0.5f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {8, 10}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {8, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {8, 2, STORY_CMP_GE, 56}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {8, 11}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {8, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {9, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {9, 9}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {9, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {9, 10}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {9, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {9, 11}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {9, 2, STORY_CMP_GE, 5}, 0.5f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {9, 0, STORY_CMP_GE}, 5.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {9, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {9, 2, STORY_CMP_GE, 13}, 0.5f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {9, 0, STORY_CMP_GE}, 5.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {9, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {9, 2, STORY_CMP_GE, 20}, 0.5f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {9, 0, STORY_CMP_GE}, 5.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {9, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {9, 2, STORY_CMP_GE, 22}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {9, 14}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {9, 2, STORY_CMP_GE, 32}, 0.2f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {9, 12}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {9, 2, STORY_CMP_GE, 33}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {9, 0, STORY_CMP_GE}, 4.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {9, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {9, 2, STORY_CMP_GE, 35}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {9, 9}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {9, 2, STORY_CMP_GE, 35}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {9, 10}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {9, 2, STORY_CMP_GE, 35}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {9, 11}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {9, 2, STORY_CMP_GE, 36}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {9, 0, STORY_CMP_GE}, 4.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {9, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {9, 12}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {9, 2, STORY_CMP_GE, 37}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {9, 0, STORY_CMP_GE}, 3.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {9, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {9, 2, STORY_CMP_GE, 39}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {9, 0, STORY_CMP_GE}, 3.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {9, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {9, 2, STORY_CMP_GE, 52}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {9, 14}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {9, 2, STORY_CMP_GE, 57}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {9, 9}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {9, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {9, 2, STORY_CMP_GE, 56}, 0.5f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {9, 10}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {9, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {9, 2, STORY_CMP_GE, 56}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {9, 11}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {9, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {10, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {10, 9}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {10, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {10, 10}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {10, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {10, 11}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {10, 2, STORY_CMP_GE, 5}, 0.5f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {10, 0, STORY_CMP_GE}, 5.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {10, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {10, 2, STORY_CMP_GE, 13}, 0.5f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {10, 0, STORY_CMP_GE}, 5.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {10, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {10, 2, STORY_CMP_GE, 20}, 0.5f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {10, 0, STORY_CMP_GE}, 5.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {10, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {10, 2, STORY_CMP_GE, 22}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {10, 14}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {10, 2, STORY_CMP_GE, 32}, 0.2f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {10, 12}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {10, 2, STORY_CMP_GE, 33}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {10, 0, STORY_CMP_GE}, 4.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {10, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {10, 2, STORY_CMP_GE, 35}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {10, 9}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {10, 2, STORY_CMP_GE, 35}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {10, 10}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {10, 2, STORY_CMP_GE, 35}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {10, 11}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {10, 2, STORY_CMP_GE, 36}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {10, 0, STORY_CMP_GE}, 4.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {10, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {10, 12}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {10, 2, STORY_CMP_GE, 37}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {10, 0, STORY_CMP_GE}, 3.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {10, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {10, 2, STORY_CMP_GE, 39}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {10, 0, STORY_CMP_GE}, 3.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {10, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {10, 2, STORY_CMP_GE, 52}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {10, 14}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {10, 2, STORY_CMP_GE, 57}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {10, 9}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {10, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {10, 2, STORY_CMP_GE, 56}, 0.5f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {10, 10}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {10, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {10, 2, STORY_CMP_GE, 56}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {10, 11}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {10, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {11, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {11, 9}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {11, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {11, 10}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {11, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {11, 11}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {11, 2, STORY_CMP_GE, 5}, 0.5f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {11, 0, STORY_CMP_GE}, 5.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {11, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {11, 2, STORY_CMP_GE, 13}, 0.5f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {11, 0, STORY_CMP_GE}, 5.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {11, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {11, 2, STORY_CMP_GE, 20}, 0.5f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {11, 0, STORY_CMP_GE}, 5.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {11, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {11, 2, STORY_CMP_GE, 22}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {11, 14}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {11, 2, STORY_CMP_GE, 32}, 0.2f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {11, 12}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {11, 2, STORY_CMP_GE, 33}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {11, 0, STORY_CMP_GE}, 4.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {11, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {11, 2, STORY_CMP_GE, 35}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {11, 9}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {11, 2, STORY_CMP_GE, 35}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {11, 10}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {11, 2, STORY_CMP_GE, 35}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {11, 11}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {11, 2, STORY_CMP_GE, 36}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {11, 0, STORY_CMP_GE}, 4.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {11, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {11, 12}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {11, 2, STORY_CMP_GE, 37}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {11, 0, STORY_CMP_GE}, 3.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {11, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {11, 2, STORY_CMP_GE, 39}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {11, 0, STORY_CMP_GE}, 3.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {11, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {11, 2, STORY_CMP_GE, 52}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {11, 14}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {11, 2, STORY_CMP_GE, 57}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {11, 9}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {11, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {11, 2, STORY_CMP_GE, 56}, 0.5f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {11, 10}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {11, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {11, 2, STORY_CMP_GE, 56}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {11, 11}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {11, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_PLAYER_AT_GOAL, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_PLAYER_TOP, {0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 6, 120}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {0, 6}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PLAYERS_CPU, {1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x20000}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x200}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x2}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {0, (s32)0xA9011600}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_RESULT, (s32)STORY_RESULT_CLEAR}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAMERA, {0, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_NO_PLAYER_RACING, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 7, 120}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_PLAYER_AT_GOAL, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 7}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {STORY_TIMER_RACE_TIME, STORY_CMP_GE, 0x1A5E0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 7}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_SETTINGS, 0x80080}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x20000}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x100}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 6, 120}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {0, 6}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_OVERLAY, {STORY_OVERLAY_IN}, 0.016666668f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {6, STORY_CMP_EQ, 118}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {2, 0xA0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {1, 39}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {0, (s32)0xA9011500}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_RESULT, (s32)STORY_RESULT_FAIL}, 0.0f, NULL},
    {STORY_CMD_END, 0, {0}, 0.0f, NULL},
};

/* g_story_ch4_script0 (.data 0x6618): chapter 4, StoryChapter.scripts[0] */
const StoryScriptCmd g_story_ch4_script0[49] = {
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_NEXT_MODE, 9}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_COURSE, 40}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_LAPS, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_RACERS, 30}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_FLAGS, 272}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_SETUP, {0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACERS_CLEAR, {0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PAD, {STORY_ARG_PTR}, 0.0f, &g_race_mode.main_port},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {0, 6, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 23, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 23, 32}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 23, 32}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 23, 32}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 23, 32}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 23, 32}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 23, 32}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 23, 32}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 23, 128}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 23, 128}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 23, 128}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 23, 128}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 23, 64}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 23, 64}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 23, 64}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 23, 64}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 23, 32}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 23, 32}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 23, 64}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 23, 64}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 23, 32}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 23, 32}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 23, 128}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 23, 128}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 23, 128}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 23, 128}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 23, 32}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 23, 32}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 23, 32}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACERS_SET, {0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_MODE, {0, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_MODE, {1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_CLASS, {5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_CLASS, {6}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_CLASS, {7}, 0.0f, NULL},
    {STORY_CMD_END, 0, {0}, 0.0f, NULL},
};

/* g_story_ch4_script1 (.data 0x6AB0): chapter 4, StoryChapter.scripts[1] */
const StoryScriptCmd g_story_ch4_script1[32] = {
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {0, 800, 800}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {1, 510, 800}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {2, 520, 800}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {3, 525, 800}, -5.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {4, 525, 800}, 5.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {5, 530, 800}, -1.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {6, 530, 800}, 1.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {7, 535, 800}, -15.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {8, 535, 800}, 15.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {9, 580, 800}, -8.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {10, 580, 800}, 8.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {11, 580, 800}, -12.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {12, 580, 800}, 12.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {13, 620, 800}, -5.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {14, 620, 800}, 5.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {15, 630, 800}, -12.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {16, 630, 800}, 12.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {17, 630, 800}, -5.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {18, 630, 800}, 5.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {19, 635, 800}, -12.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {20, 635, 800}, 12.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {21, 635, 800}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {22, 645, 800}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {23, 690, 800}, -1.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {24, 690, 800}, 1.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {25, 690, 800}, -5.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {26, 690, 800}, 5.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {27, 730, 800}, -5.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {28, 730, 800}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {29, 730, 800}, 5.0f, NULL},
    {STORY_CMD_END, 0, {0}, 0.0f, NULL},
};

/* g_story_ch4_script2 (.data 0x6DB0): chapter 4, StoryChapter.scripts[2] */
const StoryScriptCmd g_story_ch4_script2[6] = {
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_SET}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_SET, STORY_VAR_FLAGS}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {0, 8}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {0, STORY_BITS_AND_NOT, 0x8000}, 0.0f, NULL},
    {STORY_CMD_END, 0, {0}, 0.0f, NULL},
};

/* g_story_ch4_script3 (.data 0x6E40): chapter 4, StoryChapter.scripts[3] */
const StoryScriptCmd g_story_ch4_script3[830] = {
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_SETTINGS, 0x10}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x11000000}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x1010}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 1, 30}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {STORY_CARS_ENEMIES, 15}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_TIMER, {1, STORY_CMP_EQ, 10}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x10}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_TRIGGER, STORY_TRG_TIMER, {1, STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x10}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 1, 30}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x10}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {STORY_CARS_ENEMIES, STORY_CAR_PARAM_ENERGY, STORY_SET}, 8.0e1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {1, STORY_CAR_PARAM_ENERGY, STORY_SET}, 1.0e4f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {STORY_CARS_ENEMIES, STORY_CAR_PARAM_ENERGY, STORY_SET}, 1.0e2f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {1, STORY_CAR_PARAM_ENERGY, STORY_SET}, 1.0e4f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {STORY_CARS_ENEMIES, STORY_CAR_PARAM_ENERGY, STORY_SET}, 1.2e2f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {1, STORY_CAR_PARAM_ENERGY, STORY_SET}, 1.0e4f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x20000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_NEAR, {2, 0, STORY_CMP_LE}, 1.0e1f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_COUNTER, {0, STORY_CMP_LT, 3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {2, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x20000000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x20000000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, -1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {0, STORY_CAR_PARAM_ENERGY, STORY_SET_ADD}, 2.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x10000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_NEAR, {3, 0, STORY_CMP_LE}, 1.0e1f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_COUNTER, {0, STORY_CMP_LT, 3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {3, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x10000000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 3}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x10000000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, -1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {0, STORY_CAR_PARAM_ENERGY, STORY_SET_ADD}, 2.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x8000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_NEAR, {4, 0, STORY_CMP_LE}, 1.0e1f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_COUNTER, {0, STORY_CMP_LT, 3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {4, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x8000000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 4}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x8000000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, -1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {0, STORY_CAR_PARAM_ENERGY, STORY_SET_ADD}, 2.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x4000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_NEAR, {5, 0, STORY_CMP_LE}, 1.0e1f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_COUNTER, {0, STORY_CMP_LT, 3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {5, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x4000000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x4000000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, -1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 5}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {0, STORY_CAR_PARAM_ENERGY, STORY_SET_ADD}, 2.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x2000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_NEAR, {6, 0, STORY_CMP_LE}, 1.0e1f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_COUNTER, {0, STORY_CMP_LT, 3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {6, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x2000000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 6}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x2000000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, -1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 6}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {0, STORY_CAR_PARAM_ENERGY, STORY_SET_ADD}, 2.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x1000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_NEAR, {7, 0, STORY_CMP_LE}, 1.0e1f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_COUNTER, {0, STORY_CMP_LT, 3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {7, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x1000000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 7}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x1000000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, -1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {0, STORY_CAR_PARAM_ENERGY, STORY_SET_ADD}, 2.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x800000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_NEAR, {8, 0, STORY_CMP_LE}, 1.0e1f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_COUNTER, {0, STORY_CMP_LT, 3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {8, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x800000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 8}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x800000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, -1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 8}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {0, STORY_CAR_PARAM_ENERGY, STORY_SET_ADD}, 2.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x400000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_NEAR, {9, 0, STORY_CMP_LE}, 1.0e1f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_COUNTER, {0, STORY_CMP_LT, 3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {9, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x400000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 9}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x400000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, -1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 9}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {0, STORY_CAR_PARAM_ENERGY, STORY_SET_ADD}, 2.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x200000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_NEAR, {10, 0, STORY_CMP_LE}, 1.0e1f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_COUNTER, {0, STORY_CMP_LT, 3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {10, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x200000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 10}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x200000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, -1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 10}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {0, STORY_CAR_PARAM_ENERGY, STORY_SET_ADD}, 2.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x100000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_NEAR, {11, 0, STORY_CMP_LE}, 1.0e1f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_COUNTER, {0, STORY_CMP_LT, 3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {11, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x100000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 11}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x100000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, -1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 11}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {0, STORY_CAR_PARAM_ENERGY, STORY_SET_ADD}, 2.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x80000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_NEAR, {12, 0, STORY_CMP_LE}, 1.0e1f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_COUNTER, {0, STORY_CMP_LT, 3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {12, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x80000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 12}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x80000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, -1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 12}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {0, STORY_CAR_PARAM_ENERGY, STORY_SET_ADD}, 2.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x40000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_NEAR, {13, 0, STORY_CMP_LE}, 1.0e1f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_COUNTER, {0, STORY_CMP_LT, 3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {13, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x40000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 13}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x40000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, -1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 13}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {0, STORY_CAR_PARAM_ENERGY, STORY_SET_ADD}, 2.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x20000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_NEAR, {14, 0, STORY_CMP_LE}, 1.0e1f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_COUNTER, {0, STORY_CMP_LT, 3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {14, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x20000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 14}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x20000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, -1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 14}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {0, STORY_CAR_PARAM_ENERGY, STORY_SET_ADD}, 2.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x10000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_NEAR, {15, 0, STORY_CMP_LE}, 1.0e1f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_COUNTER, {0, STORY_CMP_LT, 3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {15, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x10000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 15}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x10000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, -1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 15}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {0, STORY_CAR_PARAM_ENERGY, STORY_SET_ADD}, 2.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x8000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_NEAR, {16, 0, STORY_CMP_LE}, 1.0e1f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_COUNTER, {0, STORY_CMP_LT, 3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {16, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x8000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 16}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x8000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, -1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {0, STORY_CAR_PARAM_ENERGY, STORY_SET_ADD}, 2.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x4000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_NEAR, {17, 0, STORY_CMP_LE}, 1.0e1f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_COUNTER, {0, STORY_CMP_LT, 3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {17, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x4000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 17}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x4000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, -1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 17}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {0, STORY_CAR_PARAM_ENERGY, STORY_SET_ADD}, 2.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x2000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_NEAR, {18, 0, STORY_CMP_LE}, 1.0e1f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_COUNTER, {0, STORY_CMP_LT, 3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {18, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x2000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 18}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x2000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, -1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {0, STORY_CAR_PARAM_ENERGY, STORY_SET_ADD}, 2.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x1000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_NEAR, {19, 0, STORY_CMP_LE}, 1.0e1f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_COUNTER, {0, STORY_CMP_LT, 3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {19, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x1000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 19}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x1000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, -1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 19}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {0, STORY_CAR_PARAM_ENERGY, STORY_SET_ADD}, 2.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x800}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_NEAR, {20, 0, STORY_CMP_LE}, 1.0e1f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_COUNTER, {0, STORY_CMP_LT, 3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {20, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x800}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 20}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x800}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, -1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {0, STORY_CAR_PARAM_ENERGY, STORY_SET_ADD}, 2.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x400}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_NEAR, {21, 0, STORY_CMP_LE}, 1.0e1f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_COUNTER, {0, STORY_CMP_LT, 3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {21, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x400}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 21}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x400}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, -1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 21}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {0, STORY_CAR_PARAM_ENERGY, STORY_SET_ADD}, 2.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x200}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_NEAR, {22, 0, STORY_CMP_LE}, 1.0e1f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_COUNTER, {0, STORY_CMP_LT, 3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {22, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x200}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 22}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x200}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, -1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 22}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {0, STORY_CAR_PARAM_ENERGY, STORY_SET_ADD}, 2.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x100}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_NEAR, {23, 0, STORY_CMP_LE}, 1.0e1f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_COUNTER, {0, STORY_CMP_LT, 3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {23, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x100}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 23}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x100}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, -1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 23}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {0, STORY_CAR_PARAM_ENERGY, STORY_SET_ADD}, 2.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x80}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_NEAR, {24, 0, STORY_CMP_LE}, 1.0e1f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_COUNTER, {0, STORY_CMP_LT, 3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {24, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, -1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 24}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {0, STORY_CAR_PARAM_ENERGY, STORY_SET_ADD}, 2.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_NEAR, {25, 0, STORY_CMP_LE}, 1.0e1f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_COUNTER, {0, STORY_CMP_LT, 3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {25, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x40}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 25}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x40}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, -1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 25}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {0, STORY_CAR_PARAM_ENERGY, STORY_SET_ADD}, 2.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x20}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_NEAR, {26, 0, STORY_CMP_LE}, 1.0e1f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_COUNTER, {0, STORY_CMP_LT, 3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {26, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 26}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, -1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 26}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {0, STORY_CAR_PARAM_ENERGY, STORY_SET_ADD}, 2.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x10}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_NEAR, {27, 0, STORY_CMP_LE}, 1.0e1f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_COUNTER, {0, STORY_CMP_LT, 3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {27, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x10}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 27}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x10}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, -1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 27}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {0, STORY_CAR_PARAM_ENERGY, STORY_SET_ADD}, 2.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x8}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_NEAR, {28, 0, STORY_CMP_LE}, 1.0e1f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_COUNTER, {0, STORY_CMP_LT, 3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {28, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x8}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 28}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x8}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, -1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 28}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {0, STORY_CAR_PARAM_ENERGY, STORY_SET_ADD}, 2.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x4}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_NEAR, {29, 0, STORY_CMP_LE}, 1.0e1f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_COUNTER, {0, STORY_CMP_LT, 3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {29, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 29}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, -1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 29}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {0, STORY_CAR_PARAM_ENERGY, STORY_SET_ADD}, 2.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {27, 0, STORY_CMP_GE, 3}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x10}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {27, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x10}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {28, 0, STORY_CMP_GE, 3}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x8}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {28, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x8}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {29, 0, STORY_CMP_GE, 3}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {29, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {23, 0, STORY_CMP_GE, 9}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x100}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {23, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x100}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {24, 0, STORY_CMP_GE, 9}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {24, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {25, 0, STORY_CMP_GE, 9}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x40}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {25, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x40}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {26, 0, STORY_CMP_GE, 9}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {26, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {19, 0, STORY_CMP_GE, 15}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x1000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {19, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x1000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {20, 0, STORY_CMP_GE, 15}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x800}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {20, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x800}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {21, 0, STORY_CMP_GE, 15}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x400}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {21, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x400}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {22, 0, STORY_CMP_GE, 15}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x200}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {22, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x200}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {15, 0, STORY_CMP_GE, 21}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x10000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {15, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x10000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {16, 0, STORY_CMP_GE, 21}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x8000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {16, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x8000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {17, 0, STORY_CMP_GE, 21}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x4000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {17, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x4000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {18, 0, STORY_CMP_GE, 21}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x2000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {18, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x2000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {13, 0, STORY_CMP_GE, 27}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x40000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {13, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x40000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {14, 0, STORY_CMP_GE, 27}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x20000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {14, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x20000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {9, 0, STORY_CMP_GE, 33}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x400000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {9, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x400000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {10, 0, STORY_CMP_GE, 33}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x200000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {10, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x200000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {11, 0, STORY_CMP_GE, 33}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x100000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {11, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x100000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {12, 0, STORY_CMP_GE, 33}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x80000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {12, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x80000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {7, 0, STORY_CMP_GE, 43}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x1000000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {7, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x1000000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {8, 0, STORY_CMP_GE, 43}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x800000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {8, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x800000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {5, 0, STORY_CMP_GE, 52}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x4000000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {5, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x4000000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {6, 0, STORY_CMP_GE, 52}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x2000000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {6, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x2000000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {2, 0, STORY_CMP_GE, 55}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x20000000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {2, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x20000000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {3, 0, STORY_CMP_GE, 55}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x10000000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {3, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x10000000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {4, 0, STORY_CMP_GE, 55}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x8000000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {4, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x8000000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_COUNTER, {1, 0, 5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {1, 0, STORY_CMP_GE, 49}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {1, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 0, STORY_CMP_GE, 49}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 0, STORY_CMP_LE, 51}, 0.1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {1, STORY_CAR_PARAM_ENERGY, STORY_SET}, 1.0e4f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {2, 0, STORY_CMP_GE, 4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {2, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {3, 0, STORY_CMP_GE, 4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {3, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {4, 0, STORY_CMP_GE, 4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {4, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {5, 0, STORY_CMP_GE, 4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {5, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {6, 0, STORY_CMP_GE, 4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {6, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {7, 0, STORY_CMP_GE, 4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {7, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {8, 0, STORY_CMP_GE, 4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {8, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {9, 0, STORY_CMP_GE, 4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {9, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {10, 0, STORY_CMP_GE, 4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {10, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {11, 0, STORY_CMP_GE, 4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {11, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {12, 0, STORY_CMP_GE, 4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {12, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {13, 0, STORY_CMP_GE, 4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {13, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {14, 0, STORY_CMP_GE, 4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {14, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {15, 0, STORY_CMP_GE, 4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {15, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {16, 0, STORY_CMP_GE, 4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {16, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {17, 0, STORY_CMP_GE, 4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {17, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {18, 0, STORY_CMP_GE, 4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {18, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {19, 0, STORY_CMP_GE, 4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {19, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {20, 0, STORY_CMP_GE, 4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {20, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {21, 0, STORY_CMP_GE, 4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {21, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {22, 0, STORY_CMP_GE, 4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {22, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {23, 0, STORY_CMP_GE, 4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {23, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {24, 0, STORY_CMP_GE, 4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {24, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {25, 0, STORY_CMP_GE, 4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {25, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {26, 0, STORY_CMP_GE, 4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {26, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {27, 0, STORY_CMP_GE, 4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {27, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {28, 0, STORY_CMP_GE, 4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {28, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {29, 0, STORY_CMP_GE, 4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {29, STORY_BITS_OR, 0x40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_FLAGS, {2, 1, 0x80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {2, STORY_BITS_OR, 0x8000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_FLAGS, {3, 1, 0x80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {3, STORY_BITS_OR, 0x8000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_FLAGS, {4, 1, 0x80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {4, STORY_BITS_OR, 0x8000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_FLAGS, {5, 1, 0x80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {5, STORY_BITS_OR, 0x8000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_FLAGS, {6, 1, 0x80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {6, STORY_BITS_OR, 0x8000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_FLAGS, {7, 1, 0x80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {7, STORY_BITS_OR, 0x8000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_FLAGS, {8, 1, 0x80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {8, STORY_BITS_OR, 0x8000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_FLAGS, {9, 1, 0x80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {9, STORY_BITS_OR, 0x8000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_FLAGS, {10, 1, 0x80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {10, STORY_BITS_OR, 0x8000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_FLAGS, {11, 1, 0x80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {11, STORY_BITS_OR, 0x8000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_FLAGS, {12, 1, 0x80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {12, STORY_BITS_OR, 0x8000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_FLAGS, {13, 1, 0x80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {13, STORY_BITS_OR, 0x8000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_FLAGS, {14, 1, 0x80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {14, STORY_BITS_OR, 0x8000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_FLAGS, {15, 1, 0x80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {15, STORY_BITS_OR, 0x8000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_FLAGS, {16, 1, 0x80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {16, STORY_BITS_OR, 0x8000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_FLAGS, {17, 1, 0x80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {17, STORY_BITS_OR, 0x8000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_FLAGS, {18, 1, 0x80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {18, STORY_BITS_OR, 0x8000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_FLAGS, {19, 1, 0x80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {19, STORY_BITS_OR, 0x8000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_FLAGS, {20, 1, 0x80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {20, STORY_BITS_OR, 0x8000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_FLAGS, {21, 1, 0x80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {21, STORY_BITS_OR, 0x8000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_FLAGS, {22, 1, 0x80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {22, STORY_BITS_OR, 0x8000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_FLAGS, {23, 1, 0x80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {23, STORY_BITS_OR, 0x8000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_FLAGS, {24, 1, 0x80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {24, STORY_BITS_OR, 0x8000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_FLAGS, {25, 1, 0x80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {25, STORY_BITS_OR, 0x8000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_FLAGS, {26, 1, 0x80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {26, STORY_BITS_OR, 0x8000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_FLAGS, {27, 1, 0x80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {27, STORY_BITS_OR, 0x8000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_FLAGS, {28, 1, 0x80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {28, STORY_BITS_OR, 0x8000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_FLAGS, {29, 1, 0x80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {29, STORY_BITS_OR, 0x8000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 3}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 4}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 6}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 7}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 8}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 9}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 10}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 11}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 12}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 13}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 14}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 15}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 16}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 17}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 18}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 19}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 20}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 21}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 22}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 23}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 25}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 26}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 27}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 28}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 29}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x40000000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 19}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {1, 0, STORY_CMP_GE, 88}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_VALUE, {1, 1, STORY_CMP_LE}, 2.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x40000000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {STORY_CARS_ENEMIES, 18}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 19}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x40000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {1, STORY_CAR_PARAM_ENERGY, STORY_SET}, 3.0e2f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x40000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {1, STORY_CAR_PARAM_ENERGY, STORY_SET}, 4.5e2f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x40000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {1, STORY_CAR_PARAM_ENERGY, STORY_SET}, 6.0e2f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {STORY_CARS_ENEMIES, 19}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GT, 100}, 1.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {2, 2, STORY_CMP_GT, 100}, 1.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {2, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {3, 2, STORY_CMP_GT, 100}, 1.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {3, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {4, 2, STORY_CMP_GT, 100}, 1.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {4, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {5, 2, STORY_CMP_GT, 100}, 1.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {5, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {6, 2, STORY_CMP_GT, 100}, 1.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {6, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {7, 2, STORY_CMP_GT, 100}, 1.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {7, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {8, 2, STORY_CMP_GT, 100}, 1.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {8, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {9, 2, STORY_CMP_GT, 100}, 1.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {9, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {10, 2, STORY_CMP_GT, 100}, 1.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {10, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {11, 2, STORY_CMP_GT, 100}, 1.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {11, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {12, 2, STORY_CMP_GT, 100}, 1.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {12, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {13, 2, STORY_CMP_GT, 100}, 1.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {13, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {14, 2, STORY_CMP_GT, 100}, 1.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {14, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {15, 2, STORY_CMP_GT, 100}, 1.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {15, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {16, 2, STORY_CMP_GT, 100}, 1.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {16, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {17, 2, STORY_CMP_GT, 100}, 1.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {17, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {18, 2, STORY_CMP_GT, 100}, 1.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {18, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {19, 2, STORY_CMP_GT, 100}, 1.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {19, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {20, 2, STORY_CMP_GT, 100}, 1.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {20, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {21, 2, STORY_CMP_GT, 100}, 1.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {21, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {22, 2, STORY_CMP_GT, 100}, 1.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {22, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {23, 2, STORY_CMP_GT, 100}, 1.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {23, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {24, 2, STORY_CMP_GT, 100}, 1.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {24, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {25, 2, STORY_CMP_GT, 100}, 1.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {25, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {26, 2, STORY_CMP_GT, 100}, 1.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {26, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {27, 2, STORY_CMP_GT, 100}, 1.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {27, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {28, 2, STORY_CMP_GT, 100}, 1.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {28, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {29, 2, STORY_CMP_GT, 100}, 1.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {29, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_PLAYER_AT_GOAL, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_PLAYER_TOP, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR, {0, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {0, STORY_CPU_FLAGS_ON, 0x1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {0, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 6, 120}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {0, 6}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x200}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x2}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {0, (s32)0xA9011600}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAMERA, {0, 4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_OVERLAY, {STORY_OVERLAY_IN}, 0.016666668f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_RESULT, (s32)STORY_RESULT_CLEAR}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_NO_PLAYER_RACING, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 7, 120}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_PLAYER_AT_GOAL, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {0, STORY_CPU_FLAGS_ON, 0x1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {0, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 7}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {STORY_TIMER_RACE_TIME, STORY_CMP_GE, 0x1A5E0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 7}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_SETTINGS, 0x80080}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x100}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 6, 120}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {0, 6}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_OVERLAY, {STORY_OVERLAY_IN}, 0.016666668f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {6, STORY_CMP_EQ, 118}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {2, 0xA0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {1, 39}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {0, (s32)0xA9011500}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_RESULT, (s32)STORY_RESULT_FAIL}, 0.0f, NULL},
    {STORY_CMD_END, 0, {0}, 0.0f, NULL},
};

/* g_story_ch5_script0 (.data 0xBC20): chapter 5, StoryChapter.scripts[0] */
const StoryScriptCmd g_story_ch5_script0[27] = {
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_TIME_LIMIT, 50}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_TIME_LIMIT, 45}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_TIME_LIMIT, 40}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_NEXT_MODE, 9}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_COURSE, 41}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_LAPS, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_RACERS, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_CHECKPOINT_BONUS}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_FLAGS, 0x40110}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_SETUP, {0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACERS_CLEAR, {0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PAD, {STORY_ARG_PTR}, 0.0f, &g_race_mode.main_port},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {0, 6, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACERS_SET, {0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_MODE, {0, -1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_MODE, {1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_CLASS, {5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_CLASS, {6}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_CLASS, {7}, 0.0f, NULL},
    {STORY_CMD_END, 0, {0}, 0.0f, NULL},
};

/* g_story_ch5_script1 (.data 0xBEA8): chapter 5, StoryChapter.scripts[1] */
const StoryScriptCmd g_story_ch5_script1[9] = {
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {0, 1570, 800}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {5, STORY_ARG_PTR}, 0.0f, &s_story_ch5_bg_time_offsets[0]},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {5, STORY_ARG_PTR}, 0.0f, &s_story_ch5_bg_time_offsets[1]},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {5, STORY_ARG_PTR}, 0.0f, &s_story_ch5_bg_time_offsets[2]},
    {STORY_CMD_END, 0, {0}, 0.0f, NULL},
};

/* g_story_ch5_script2 (.data 0xBF80): chapter 5, StoryChapter.scripts[2] */
const StoryScriptCmd g_story_ch5_script2[6] = {
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_SET}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_SET, STORY_VAR_FLAGS}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {0, STORY_CAR_PARAM_ACCELERATION, STORY_SET}, STORY_VALUE_DEFAULT, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {0, STORY_CAR_PARAM_TOP_SPEED, STORY_SET}, STORY_VALUE_DEFAULT, NULL},
    {STORY_CMD_END, 0, {0}, 0.0f, NULL},
};

/* g_story_ch5_script3 (.data 0xC010): chapter 5, StoryChapter.scripts[3] */
const StoryScriptCmd g_story_ch5_script3[99] = {
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x20000000}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x4000000}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x1000000}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x400000}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x200000}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x20000}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x1000}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {3}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 2, 150}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_PHYS, {STORY_PHYS_HIT_CAR, 5, -1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 1, 22}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 2, 150}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x800}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {0, (s32)0xA90A0500}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {0, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {4, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_PHYS, {STORY_PHYS_HIT_CAR, 5, -1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {0, STORY_CAR_PARAM_ENERGY, STORY_SET_ADD}, 3.0e1f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_PHYS, {STORY_PHYS_HIT_CAR, 5, -1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {0, STORY_CAR_PARAM_ENERGY, STORY_SET_ADD}, 25.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_PHYS, {STORY_PHYS_HIT_CAR, 5, -1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {0, STORY_CAR_PARAM_ENERGY, STORY_SET_ADD}, 2.0e1f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_TIMER, {1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x800}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {STORY_TIMER_RACE_TIME, STORY_CMP_GT, 3000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x40000000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 3, 60}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {STORY_TIMER_RACE_TIME, STORY_CMP_GT, 2700}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x40000000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 3, 60}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {STORY_TIMER_RACE_TIME, STORY_CMP_GT, 2400}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x40000000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 3, 60}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {3, STORY_CMP_EQ, 60}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {0, STORY_CAR_PARAM_ACCELERATION, STORY_SET}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {0, STORY_CAR_PARAM_TOP_SPEED, STORY_SET}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {0, STORY_CAR_PARAM_ENERGY, STORY_SET_ADD}, -999.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_OVERLAY, {STORY_OVERLAY_IN_RED}, 0.0055555557f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x40000000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {5, STORY_ARG_PTR}, 0.0f, &s_story_ch5_bg_time_offsets[3]},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {3}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x80}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_CAR_RESET, {0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 7, 120}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_PLAYER_AT_GOAL, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_VAR_FLAGS, 0x1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {0, STORY_CPU_FLAGS_ON, 0x1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {0, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAMERA, {0, 4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_OVERLAY, {STORY_OVERLAY_IN}, 0.05f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_STOP, 3, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 6, 120}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {0, 6}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x20000}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x200}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x2}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {0, (s32)0xA9011600}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_RESULT, (s32)STORY_RESULT_CLEAR}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_NO_PLAYER_RACING, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 7, 120}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_SETTINGS, 0x80080}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x20000}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x80}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x100}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 6, 120}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {0, 6}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_OVERLAY, {STORY_OVERLAY_IN}, 0.016666668f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {6, STORY_CMP_EQ, 118}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {2, 0xA0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {1, 39}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {0, (s32)0xA9011500}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_RESULT, (s32)STORY_RESULT_FAIL}, 0.0f, NULL},
    {STORY_CMD_END, 0, {0}, 0.0f, NULL},
};

/* g_story_ch6_script0 (.data 0xC958): chapter 6, StoryChapter.scripts[0] */
const StoryScriptCmd g_story_ch6_script0[55] = {
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {4, 700}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {4, 750}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {4, 800}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_NEXT_MODE, 9}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_COURSE, 42}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_LAPS, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_RACERS, 30}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_FLAGS, 272}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_SETUP, {0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACERS_CLEAR, {0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PAD, {STORY_ARG_PTR}, 0.0f, &g_race_mode.main_port},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {0, 6, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {3, 0, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {3, 0, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {3, 0, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {3, 0, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {3, 0, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {3, 1, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {3, 1, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {3, 1, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {3, 1, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {3, 1, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {3, 0, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {3, 0, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {3, 0, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {3, 0, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {3, 0, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {3, 0, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {3, 1, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {3, 1, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {3, 1, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {3, 1, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {3, 1, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {3, 1, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {3, 0, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {3, 0, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {3, 0, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {3, 1, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {3, 1, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {3, 1, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {3, 1, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACERS_SET, {0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_MODE, {0, -1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_MODE, {1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_CLASS, {5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_CLASS, {6}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_CLASS, {7}, 0.0f, NULL},
    {STORY_CMD_END, 0, {0}, 0.0f, NULL},
};

/* g_story_ch6_script1 (.data 0xCE80): chapter 6, StoryChapter.scripts[1] */
const StoryScriptCmd g_story_ch6_script1[62] = {
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {0, 450, 900}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {STORY_CARS_ENEMIES, STORY_BITS_OR, 0x20000000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {1, 3100}, -0.4f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {2, 3150}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {3, 3200}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {4, 3250}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {5, 3300}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {6, 4120}, -0.4f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {7, 4120}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {8, 4120}, 0.4f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {9, 4130}, -0.2f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {10, 4130}, 0.2f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {11, 5300}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {12, 5340}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {13, 5380}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {14, 5500}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {15, 5540}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {16, 5580}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {17, 4145}, -0.4f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {18, 4140}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {19, 4145}, 0.4f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {20, 4150}, -0.4f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {21, 4155}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {22, 4150}, 0.4f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {23, 6520}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {24, 6560}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {25, 6600}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {26, 4160}, -0.3f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {27, 4165}, -0.1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {28, 4160}, 0.1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {29, 4165}, 0.3f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_MODEL_COLOR, {1, -255}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_MODEL_COLOR, {2, -255}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_MODEL_COLOR, {3, (s32)0xFF00FF01}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_MODEL_COLOR, {4, (s32)0xFF00FF01}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_MODEL_COLOR, {5, (s32)0xFF00FF01}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_MODEL_COLOR, {6, 65281}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_MODEL_COLOR, {7, 0xFF0001}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_MODEL_COLOR, {8, (s32)0xFF000001}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_MODEL_COLOR, {9, (s32)0xFF00FF01}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_MODEL_COLOR, {10, -65535}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_MODEL_COLOR, {11, -65535}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_MODEL_COLOR, {12, -65535}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_MODEL_COLOR, {13, -65535}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_MODEL_COLOR, {14, 0xFFFF01}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_MODEL_COLOR, {15, 0xFFFF01}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_MODEL_COLOR, {16, 0xFFFF01}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_MODEL_COLOR, {17, (s32)0xFF00FF01}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_MODEL_COLOR, {18, 0xFF0001}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_MODEL_COLOR, {19, (s32)0xFF000001}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_MODEL_COLOR, {20, 65281}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_MODEL_COLOR, {21, -65535}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_MODEL_COLOR, {22, 0xFFFF01}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_MODEL_COLOR, {23, -255}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_MODEL_COLOR, {24, -255}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_MODEL_COLOR, {25, -255}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_MODEL_COLOR, {26, 0xFFFF01}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_MODEL_COLOR, {27, (s32)0xFF00FF01}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_MODEL_COLOR, {28, -65535}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_MODEL_COLOR, {29, (s32)0xFF00FF01}, 0.0f, NULL},
    {STORY_CMD_END, 0, {0}, 0.0f, NULL},
};

/* g_story_ch6_script2 (.data 0xD450): chapter 6, StoryChapter.scripts[2] */
const StoryScriptCmd g_story_ch6_script2[5] = {
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_SET}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_SET, STORY_VAR_FLAGS}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {0, STORY_BITS_AND_NOT, 0x8000}, 0.0f, NULL},
    {STORY_CMD_END, 0, {0}, 0.0f, NULL},
};

/* g_story_ch6_script3 (.data 0xD4C8): chapter 6, StoryChapter.scripts[3] */
const StoryScriptCmd g_story_ch6_script3[468] = {
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x3D620000}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x3010}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 1, 30}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {STORY_CARS_ENEMIES, 24}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {STORY_CARS_ENEMIES, STORY_CAR_PARAM_TOP_SPEED, STORY_SET}, 0.01f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {STORY_CARS_ENEMIES, STORY_CAR_PARAM_ACCELERATION, STORY_SET}, 0.4f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {STORY_CARS_ENEMIES, STORY_CAR_PARAM_THROTTLE_DECAY, STORY_SET}, 0.03f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {STORY_CARS_ENEMIES, STORY_CAR_PARAM_TURN_TORQUE, STORY_SET}, 1.8e2f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {STORY_CARS_ENEMIES, STORY_CAR_PARAM_MASS, STORY_SET}, 2.0e3f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {STORY_CARS_ENEMIES, STORY_CAR_PARAM_ENERGY, STORY_SET}, 1.0e4f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 3, 30}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 24}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {2, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {3, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {4, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {5, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {11, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {12, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {13, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {14, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {15, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {16, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {23, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {24, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {25, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {6, 21}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {7, 21}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {8, 21}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {9, 21}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {10, 21}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {17, 21}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {18, 21}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {19, 21}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {20, 21}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {21, 21}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {22, 21}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {26, 21}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {27, 21}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {28, 21}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {29, 21}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_TIMER, {1, STORY_CMP_EQ, 10}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x10}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_TRIGGER, STORY_TRG_TIMER, {1, STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x10}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 1, 30}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_RACE_STATE, {0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_SETTINGS, 0x10}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x10}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {6, 24}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {8, 24}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {17, 24}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {20, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 220}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 280}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {2, 2, STORY_CMP_GE, 222}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 280}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {2, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {3, 2, STORY_CMP_GE, 224}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 280}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {3, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {4, 2, STORY_CMP_GE, 226}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 280}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {4, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {5, 2, STORY_CMP_GE, 228}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 280}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {5, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {6, 2, STORY_CMP_GE, 250}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 280}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {6, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {7, 2, STORY_CMP_GE, 250}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 280}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {7, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {8, 2, STORY_CMP_GE, 251}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 280}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {8, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {9, 2, STORY_CMP_GE, 251}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 280}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {9, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {10, 2, STORY_CMP_GE, 252}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 280}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {10, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {17, 2, STORY_CMP_GE, 252}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 280}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {17, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {18, 2, STORY_CMP_GE, 253}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 280}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {18, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {19, 2, STORY_CMP_GE, 253}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 280}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {19, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {20, 2, STORY_CMP_GE, 254}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 280}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {20, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {21, 2, STORY_CMP_GE, 254}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 280}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {21, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {22, 2, STORY_CMP_GE, 255}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 280}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {22, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {26, 2, STORY_CMP_GE, 255}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 280}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {26, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {27, 2, STORY_CMP_GE, 256}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 280}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {27, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {28, 2, STORY_CMP_GE, 256}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 280}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {28, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {29, 2, STORY_CMP_GE, 257}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 280}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {29, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {11, 2, STORY_CMP_GE, 230}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 280}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {11, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {12, 2, STORY_CMP_GE, 232}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 280}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {12, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {13, 2, STORY_CMP_GE, 234}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 280}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {13, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {14, 2, STORY_CMP_GE, 236}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 280}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {14, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {15, 2, STORY_CMP_GE, 238}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 280}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {15, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {16, 2, STORY_CMP_GE, 240}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 280}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {16, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {23, 2, STORY_CMP_GE, 242}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 280}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {23, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {24, 2, STORY_CMP_GE, 244}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 280}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {24, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {25, 2, STORY_CMP_GE, 246}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 280}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {25, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 400}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 440}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {2, 2, STORY_CMP_GE, 400}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 440}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {2, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {3, 2, STORY_CMP_GE, 401}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 440}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {3, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {4, 2, STORY_CMP_GE, 401}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 440}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {4, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {5, 2, STORY_CMP_GE, 402}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 440}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {5, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {11, 2, STORY_CMP_GE, 402}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 440}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {11, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {12, 2, STORY_CMP_GE, 403}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 440}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {12, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {13, 2, STORY_CMP_GE, 403}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 440}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {13, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {14, 2, STORY_CMP_GE, 404}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 440}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {14, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {15, 2, STORY_CMP_GE, 404}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 440}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {15, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {16, 2, STORY_CMP_GE, 405}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 440}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {16, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {23, 2, STORY_CMP_GE, 405}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 440}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {23, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {24, 2, STORY_CMP_GE, 406}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 440}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {24, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {25, 2, STORY_CMP_GE, 406}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 0, STORY_CMP_LT, 440}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {25, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 571}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {2, 2, STORY_CMP_GE, 571}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {2, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {3, 2, STORY_CMP_GE, 571}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {3, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {4, 2, STORY_CMP_GE, 571}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {4, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {5, 2, STORY_CMP_GE, 571}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {5, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {6, 2, STORY_CMP_GE, 571}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {6, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {7, 2, STORY_CMP_GE, 571}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {7, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {8, 2, STORY_CMP_GE, 571}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {8, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {9, 2, STORY_CMP_GE, 571}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {9, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {10, 2, STORY_CMP_GE, 571}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {10, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {11, 2, STORY_CMP_GE, 571}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {11, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {12, 2, STORY_CMP_GE, 571}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {12, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {13, 2, STORY_CMP_GE, 571}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {13, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {14, 2, STORY_CMP_GE, 571}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {14, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {15, 2, STORY_CMP_GE, 571}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {15, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {16, 2, STORY_CMP_GE, 571}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {16, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {17, 2, STORY_CMP_GE, 571}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {17, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {18, 2, STORY_CMP_GE, 571}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {18, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {19, 2, STORY_CMP_GE, 571}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {19, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {20, 2, STORY_CMP_GE, 571}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {20, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {21, 2, STORY_CMP_GE, 571}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {21, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {22, 2, STORY_CMP_GE, 571}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {22, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {23, 2, STORY_CMP_GE, 571}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {23, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {24, 2, STORY_CMP_GE, 571}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {24, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {25, 2, STORY_CMP_GE, 571}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {25, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {26, 2, STORY_CMP_GE, 571}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {26, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {27, 2, STORY_CMP_GE, 571}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {27, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {28, 2, STORY_CMP_GE, 571}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {28, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {29, 2, STORY_CMP_GE, 571}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {29, 24}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 2, STORY_CMP_GE, 280}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {1, 25100}, -0.4f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {2, 25150}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {2, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {3, 25200}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {3, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {4, 25250}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {4, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {5, 25300}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {5, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {11, 26300}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {11, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {12, 26340}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {12, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {13, 26380}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {13, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {14, 26500}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {14, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {15, 26540}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {15, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {16, 26580}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {16, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {23, 27520}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {23, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {24, 27560}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {24, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {25, 27600}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {25, 20}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_GE, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 2, STORY_CMP_GE, 280}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {1, 25100}, -0.4f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {2, 25150}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {2, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {3, 25200}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {3, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {4, 25250}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {4, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {5, 25300}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {5, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {6, 25120}, -0.4f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {6, 21}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {7, 25120}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {7, 21}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {8, 25120}, 0.4f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {8, 21}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {9, 25130}, -0.2f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {9, 21}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {10, 25130}, 0.2f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {10, 21}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {11, 26300}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {11, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {12, 26340}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {12, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {13, 26380}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {13, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {14, 26500}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {14, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {15, 26540}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {15, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {16, 26580}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {16, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {17, 26145}, -0.4f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {17, 21}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {18, 26140}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {18, 21}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {19, 26145}, 0.4f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {19, 21}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {20, 26150}, -0.4f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {20, 21}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {21, 26155}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {21, 21}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {22, 26150}, 0.4f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {22, 21}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {23, 27520}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {23, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {24, 27560}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {24, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {25, 27600}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {25, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {26, 28160}, -0.3f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {26, 21}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {27, 28165}, -0.1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {27, 21}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {28, 28160}, 0.1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {28, 21}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {29, 28165}, 0.3f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {29, 21}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_TRACK, {0, 2, STORY_CMP_GE, 420}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {1, 41100}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {2, 41150}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {2, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {3, 41200}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {3, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {4, 41250}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {4, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {5, 41300}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {5, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {11, 38500}, 0.3f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {11, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {12, 38540}, -0.2f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {12, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {13, 38580}, -0.3f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {13, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {14, 38600}, 0.2f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {14, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {15, 38640}, -0.2f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {15, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {16, 38680}, 0.2f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {16, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {23, 38020}, 0.25f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {23, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {24, 38060}, -0.25f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {24, 20}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE_AT, {25, 38100}, 0.25f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {25, 20}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_SPEED, {0, STORY_CMP_GE}, 7.0e2f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, (s32)0x80000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_SPEED, {0, STORY_CMP_GE}, 7.5e2f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, (s32)0x80000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_SPEED, {0, STORY_CMP_GE}, 8.0e2f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, (s32)0x80000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_PLAYER_AT_GOAL, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {0, STORY_CPU_FLAGS_ON, 0x1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {0, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAMERA, {0, 4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_OVERLAY, {STORY_OVERLAY_IN}, 0.016666668f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 6, 120}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {0, 6}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x2000}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x200}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x2}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {0, (s32)0xA9011600}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_RESULT, (s32)STORY_RESULT_CLEAR}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_NO_PLAYER_RACING, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 7, 120}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, (s32)0x80000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_SPEED, {0, STORY_CMP_LT}, 7.0e2f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x40000000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 2, 240}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, (s32)0x80000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_SPEED, {0, STORY_CMP_LT}, 7.5e2f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x40000000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 2, 240}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, (s32)0x80000000}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_SPEED, {0, STORY_CMP_LT}, 8.0e2f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x40000000}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 2, 240}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 240}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x400}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {0, (s32)0xA9092700}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {0, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 4}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 192}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x400}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 180}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x400}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {0, (s32)0xA9092700}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 132}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x400}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 120}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x400}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {0, (s32)0xA9092700}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 72}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x400}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_TRIGGER, STORY_TRG_TIMER, {3}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_TIMER, {2, STORY_CMP_LT}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 3, 30}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {0, (s32)0xA90A0600}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_TIMER, {4}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_TIMER, {2, STORY_CMP_GT, 180}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 4, 15}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {0, (s32)0xA90A0600}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_TIMER, {4}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_TIMER, {2, STORY_CMP_GT, 120}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 4, 10}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {0, (s32)0xA90A0600}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_TIMER, {4}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_TIMER, {2, STORY_CMP_GT, 60}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 4, 6}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {0, (s32)0xA90A0600}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x8}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2, STORY_CMP_EQ, 60}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_RESET, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 7, 120}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_SETTINGS, 0x80080}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x100}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 6, 120}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {0, 6}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_OVERLAY, {STORY_OVERLAY_IN}, 0.016666668f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {6, STORY_CMP_EQ, 118}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {2, 0xA0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {1, 39}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {0, (s32)0xA9011500}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_RESULT, (s32)STORY_RESULT_FAIL}, 0.0f, NULL},
    {STORY_CMD_END, 0, {0}, 0.0f, NULL},
};

/* g_story_ch7_script0 (.data 0x100A8): chapter 7, StoryChapter.scripts[0] */
const StoryScriptCmd g_story_ch7_script0[53] = {
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_LAPS, 3}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_LAPS, 4}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_LAPS, 5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_NEXT_MODE, 9}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_COURSE, 43}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_RACERS, 30}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_SETUP, {0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACERS_CLEAR, {0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PAD, {STORY_ARG_PTR}, 0.0f, &g_race_mode.main_port},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {0, 6, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 23, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 24, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 9, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 27, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 28, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 26, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 19, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 10, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 0, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 4, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 5, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 2, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 22, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 8, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 7, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 3, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 1, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 11, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 16, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 15, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 14, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 13, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 12, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 17, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 25, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 21, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 20, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 29, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 18, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACERS_SET, {0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_MODE, {0, -1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_MODE, {1, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_CLASS, {5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_CLASS, {6}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_CLASS, {7}, 0.0f, NULL},
    {STORY_CMD_END, 0, {0}, 0.0f, NULL},
};

/* g_story_ch7_script1 (.data 0x105A0): chapter 7, StoryChapter.scripts[1] */
const StoryScriptCmd g_story_ch7_script1[32] = {
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {0, 370}, 5.476f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {1, 19}, -22.497f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {2, 32}, -13.492f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {3, 45}, -4.483f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {4, 58}, 4.527f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {5, 71}, 13.541f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {6, 84}, 22.557f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {7, 97}, -22.427f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {8, 110}, -13.403f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {9, 123}, -4.38f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {10, 136}, 4.646f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {11, 149}, 13.675f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {12, 162}, 22.705f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {13, 175}, -22.262f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {14, 188}, -13.227f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {15, 201}, -4.189f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {16, 214}, 4.85f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {17, 227}, 13.892f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {18, 240}, 22.935f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {19, 253}, -22.019f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {20, 266}, -12.971f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {21, 279}, -3.922f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {22, 292}, 5.13f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {23, 305}, 14.183f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {24, 318}, 23.238f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {25, 331}, -21.705f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {26, 344}, -12.646f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {27, 357}, -3.586f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {28, 383}, 14.539f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {29, 396}, 23.604f, NULL},
    {STORY_CMD_END, 0, {0}, 0.0f, NULL},
};

/* g_story_ch7_script2 (.data 0x108A0): chapter 7, StoryChapter.scripts[2] */
const StoryScriptCmd g_story_ch7_script2[12] = {
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_SET}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_SET, STORY_VAR_FLAGS}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {STORY_CARS_ENEMIES, STORY_CAR_PARAM_ACCELERATION, STORY_SET}, STORY_VALUE_DEFAULT, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {STORY_CARS_ENEMIES, STORY_CAR_PARAM_TOP_SPEED, STORY_SET}, STORY_VALUE_DEFAULT, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {6, STORY_CAR_PARAM_ACCELERATION, STORY_SET_ADD}, -0.1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {6, STORY_CAR_PARAM_TOP_SPEED, STORY_SET_ADD}, -0.1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {17, STORY_CAR_PARAM_ACCELERATION, STORY_SET_ADD}, -0.1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {17, STORY_CAR_PARAM_TOP_SPEED, STORY_SET_ADD}, -0.1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {28, STORY_CAR_PARAM_ACCELERATION, STORY_SET_ADD}, -0.25f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {28, STORY_CAR_PARAM_TOP_SPEED, STORY_SET_ADD}, -0.25f, NULL},
    {STORY_CMD_END, 0, {0}, 0.0f, NULL},
};

/* g_story_ch7_script3 (.data 0x109C0): chapter 7, StoryChapter.scripts[3] */
const StoryScriptCmd g_story_ch7_script3[114] = {
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x10000000}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {STORY_CARS_ENEMIES, 25}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {28, STORY_CAR_PARAM_ENERGY, STORY_SET}, 1.8e2f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {2, STORY_CAR_PARAM_ENERGY, STORY_SET}, 1.5e2f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {28, STORY_CAR_PARAM_ENERGY, STORY_SET}, 1.8e2f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {2, STORY_CAR_PARAM_ENERGY, STORY_SET}, 1.5e2f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {28, STORY_CAR_PARAM_ENERGY, STORY_SET}, 1.8e2f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {2, STORY_CAR_PARAM_ENERGY, STORY_SET}, 1.5e2f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {2, 0, STORY_CMP_EQ, 30}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {2, STORY_CPU_FLAGS_ON, 0x4}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {2, 0, STORY_CMP_EQ, 54}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {2, STORY_CPU_FLAGS_OFF, 0x4}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {2, 0, STORY_CMP_EQ, 85}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {2, STORY_CPU_FLAGS_ON, 0x4}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {2, 0, STORY_CMP_EQ, 107}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {2, STORY_CPU_FLAGS_OFF, 0x4}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_LAP, {2, STORY_CMP_LE, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {2, 1, STORY_CMP_GE}, 2.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {2, STORY_CAR_PARAM_ACCELERATION, STORY_SET}, STORY_VALUE_DEFAULT, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {2, STORY_CAR_PARAM_TOP_SPEED, STORY_SET}, STORY_VALUE_DEFAULT, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {2, STORY_CAR_PARAM_ACCELERATION, STORY_SET_ADD}, 0.2f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {2, STORY_CAR_PARAM_TOP_SPEED, STORY_SET_ADD}, 0.2f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {2, 28}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_LAP, {2, STORY_CMP_LE, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {2, 1, STORY_CMP_LE}, 1.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {2, STORY_CAR_PARAM_ACCELERATION, STORY_SET}, STORY_VALUE_DEFAULT, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {2, STORY_CAR_PARAM_TOP_SPEED, STORY_SET}, STORY_VALUE_DEFAULT, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {2, 27}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_LAP, {2, STORY_CMP_EQ, 3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {2, STORY_CAR_PARAM_ACCELERATION, STORY_SET_ADD}, -0.1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {2, STORY_CAR_PARAM_TOP_SPEED, STORY_SET_ADD}, -0.1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {2, 29}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_LAP, {2, STORY_CMP_EQ, 4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {2, STORY_CAR_PARAM_ACCELERATION, STORY_SET}, STORY_VALUE_DEFAULT, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {2, STORY_CAR_PARAM_TOP_SPEED, STORY_SET}, STORY_VALUE_DEFAULT, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {2, 28}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {28, 0, STORY_CMP_EQ, 30}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {28, STORY_CPU_FLAGS_ON, 0x4}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {28, 0, STORY_CMP_EQ, 54}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {28, STORY_CPU_FLAGS_OFF, 0x4}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {28, 0, STORY_CMP_EQ, 85}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {28, STORY_CPU_FLAGS_ON, 0x4}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {28, 0, STORY_CMP_EQ, 107}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {28, STORY_CPU_FLAGS_OFF, 0x4}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_LAP, {28, STORY_CMP_LE, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {28, 1, STORY_CMP_GE}, 2.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {28, STORY_CAR_PARAM_ACCELERATION, STORY_SET}, STORY_VALUE_DEFAULT, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {28, STORY_CAR_PARAM_TOP_SPEED, STORY_SET}, STORY_VALUE_DEFAULT, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {28, STORY_CAR_PARAM_ACCELERATION, STORY_SET_ADD}, 0.2f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {28, STORY_CAR_PARAM_TOP_SPEED, STORY_SET_ADD}, 0.2f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {28, 28}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_LAP, {28, STORY_CMP_LE, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {28, 1, STORY_CMP_LE}, 1.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {28, STORY_CAR_PARAM_ACCELERATION, STORY_SET}, STORY_VALUE_DEFAULT, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {28, STORY_CAR_PARAM_TOP_SPEED, STORY_SET}, STORY_VALUE_DEFAULT, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {28, 27}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_CAR_LAP, {28, STORY_CMP_EQ, 3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {28, STORY_CAR_PARAM_ACCELERATION, STORY_SET_ADD}, -0.1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {28, STORY_CAR_PARAM_TOP_SPEED, STORY_SET_ADD}, -0.1f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {28, 29}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_LAP, {28, STORY_CMP_EQ, 4}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {28, STORY_CAR_PARAM_ACCELERATION, STORY_SET}, STORY_VALUE_DEFAULT, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {28, STORY_CAR_PARAM_TOP_SPEED, STORY_SET}, STORY_VALUE_DEFAULT, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {28, 28}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_PLAYER_AT_GOAL, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_PLAYER_TOP, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 6, 120}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {0, 6}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PLAYERS_CPU, {1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_SETTINGS, 0x80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x20000}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x200}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x2}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {0, (s32)0xA9011600}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_RESULT, (s32)STORY_RESULT_CLEAR}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_NO_PLAYER_RACING, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 7, 120}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_PLAYER_AT_GOAL, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 7}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {STORY_TIMER_RACE_TIME, STORY_CMP_GE, 0x1A5E0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 7}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_SETTINGS, 0x80080}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x20000}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x100}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 6, 120}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {0, 6}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_OVERLAY, {STORY_OVERLAY_IN}, 0.016666668f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {6, STORY_CMP_EQ, 118}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {2, 0xA0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {1, 39}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {0, (s32)0xA9011500}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_RESULT, (s32)STORY_RESULT_FAIL}, 0.0f, NULL},
    {STORY_CMD_END, 0, {0}, 0.0f, NULL},
};

/* g_story_ch8_script0 (.data 0x11470): chapter 8, StoryChapter.scripts[0] */
const StoryScriptCmd g_story_ch8_script0[26] = {
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_LAPS, 3}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_LAPS, 4}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_LAPS, 5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_NEXT_MODE, 9}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_COURSE, 44}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_RACERS, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_SETUP, {0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACERS_CLEAR, {0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PAD, {STORY_ARG_PTR}, 0.0f, &g_race_mode.main_port},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {0, 6, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {1, 30, 16}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACERS_SET, {0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_MODE, {0, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_MODE, {1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_CLASS, {5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_CLASS, {6}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_CLASS, {7}, 0.0f, NULL},
    {STORY_CMD_END, 0, {0}, 0.0f, NULL},
};

/* g_story_ch8_script2 (.data 0x116E0): chapter 8, StoryChapter.scripts[2] */
const StoryScriptCmd g_story_ch8_script2[9] = {
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_SET}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_SET, STORY_VAR_FLAGS}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {1, STORY_CAR_PARAM_ENERGY, STORY_SET}, 5.0e2f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {1, STORY_CAR_PARAM_GRIP_LIMIT, STORY_SET}, STORY_VALUE_DEFAULT, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {1, STORY_CAR_PARAM_GRIP_LIMIT, STORY_SET_ADD}, 0.2f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {1, STORY_CAR_PARAM_TOP_SPEED, STORY_SET}, STORY_VALUE_DEFAULT, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_FLAGS, {1, STORY_BITS_OR, 0x1}, 0.0f, NULL},
    {STORY_CMD_END, 0, {0}, 0.0f, NULL},
};

/* g_story_ch8_script3 (.data 0x117B8): chapter 8, StoryChapter.scripts[3] */
const StoryScriptCmd g_story_ch8_script3[169] = {
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x10000000}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 30}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 60}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 30}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 31}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 160}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 30}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 190}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 31}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 240}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 30}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 260}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 31}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_LAP, {1, STORY_CMP_LE, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 33}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_LAP, {1, STORY_CMP_LE, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 60}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 32}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_LAP, {1, STORY_CMP_LE, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 31}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_LAP, {1, STORY_CMP_LE, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 160}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 32}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_LAP, {1, STORY_CMP_LE, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 190}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 31}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_LAP, {1, STORY_CMP_LE, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 240}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 32}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_LAP, {1, STORY_CMP_LE, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 260}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 31}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_LAP, {1, STORY_CMP_LE, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 33}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_LAP, {1, STORY_CMP_LE, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 60}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 32}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_LAP, {1, STORY_CMP_LE, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 31}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_LAP, {1, STORY_CMP_LE, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 160}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 32}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_LAP, {1, STORY_CMP_LE, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 190}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 30}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_LAP, {1, STORY_CMP_LE, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 240}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 32}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_LAP, {1, STORY_CMP_LE, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 260}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 30}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_LAP, {1, STORY_CMP_LE, 3}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 33}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_LAP, {1, STORY_CMP_LE, 3}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 60}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 31}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_LAP, {1, STORY_CMP_LE, 3}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 30}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_LAP, {1, STORY_CMP_LE, 3}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 160}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 31}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_LAP, {1, STORY_CMP_LE, 3}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 190}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 30}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_LAP, {1, STORY_CMP_LE, 3}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 240}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 31}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_LAP, {1, STORY_CMP_LE, 3}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 260}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 31}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_LAP, {1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 33}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_LAP, {1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 60}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 33}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_LAP, {1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 31}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_LAP, {1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 160}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 33}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_LAP, {1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 190}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 31}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_LAP, {1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 240}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 33}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_LAP, {1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_TRACK, {1, 2, STORY_CMP_GE, 260}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CPU_MODE, {1, 31}, 0.0f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {1, 1, STORY_CMP_GE}, 1.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {1, STORY_CAR_PARAM_TOP_SPEED, STORY_SET_ADD}, 0.01f, NULL},
    {STORY_CMD_TRIGGER, STORY_TRG_CAR_VALUE, {0, 1, STORY_CMP_GE}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PARAM, {1, STORY_CAR_PARAM_TOP_SPEED, STORY_SET}, STORY_VALUE_DEFAULT, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_PLAYER_AT_GOAL, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_PLAYER_TOP, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 7}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 6, 120}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {0, 6}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PLAYERS_CPU, {1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAMERA, {0, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x200}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x2}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {0, (s32)0xA9011600}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_RESULT, (s32)STORY_RESULT_CLEAR}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_NO_PLAYER_RACING, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 7, 120}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_PLAYER_AT_GOAL, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 7}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {STORY_TIMER_RACE_TIME, STORY_CMP_GE, 0x1A5E0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 7}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_SETTINGS, 0x80080}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x100}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 6, 120}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {0, 6}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_OVERLAY, {STORY_OVERLAY_IN}, 0.016666668f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {6, STORY_CMP_EQ, 118}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {2, 0xA0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {1, 39}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {0, (s32)0xA9011500}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_RESULT, (s32)STORY_RESULT_FAIL}, 0.0f, NULL},
    {STORY_CMD_END, 0, {0}, 0.0f, NULL},
};

/* g_story_ch9_script0 (.data 0x12790): chapter 9, StoryChapter.scripts[0] */
const StoryScriptCmd g_story_ch9_script0[19] = {
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_NEXT_MODE, 9}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_COURSE, 45}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_LAPS, 3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_PARAM, {STORY_RACE_PARAM_RACERS, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_SETUP, {0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACERS_CLEAR, {0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PAD, {STORY_ARG_PTR}, 0.0f, &g_race_mode.main_port},
    {STORY_CMD_ACTION, STORY_ACT_RACER_ADD, {0, 6, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACERS_SET, {0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_MODE, {0, -2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_MODE, {1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_CLASS, {5}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_CLASS, {6}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_LEVEL, {STORY_CMP_EQ, 2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_RACE_CLASS, {7}, 0.0f, NULL},
    {STORY_CMD_END, 0, {0}, 0.0f, NULL},
};

/* g_story_ch9_script1 (.data 0x12958): chapter 9, StoryChapter.scripts[1] */
const StoryScriptCmd g_story_ch9_script1[3] = {
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_CAR_PLACE, {0, 30}, 8.0f, NULL},
    {STORY_CMD_END, 0, {0}, 0.0f, NULL},
};

/* g_story_ch9_script2 (.data 0x129A0): chapter 9, StoryChapter.scripts[2] */
const StoryScriptCmd g_story_ch9_script2[4] = {
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_SET}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_SET, STORY_VAR_FLAGS}, 0.0f, NULL},
    {STORY_CMD_END, 0, {0}, 0.0f, NULL},
};

/* g_story_ch9_script3 (.data 0x12A00): chapter 9, StoryChapter.scripts[3] */
const StoryScriptCmd g_story_ch9_script3[47] = {
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_NONE, 1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x10000000}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_AND_NOT, STORY_ARG_PTR, 0x200000}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_PLAYER_AT_GOAL, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_GHOST, {1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x2}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 6, 120}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {0, 6}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_PLAYERS_CPU, {1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_SETTINGS, 0x80}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x200}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x2}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {0, (s32)0xA9011600}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x2}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_RESULT, (s32)STORY_RESULT_CLEAR}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_NO_PLAYER_RACING, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 7, 120}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_PLAYER_AT_GOAL, {0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 7}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {STORY_TIMER_RACE_TIME, STORY_CMP_GE, 0x1A5E0}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 0, 0x3}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_FLAGS, 0x1}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 7}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_SETTINGS, 0x80080}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_ARG_PTR, 0x100}, 0.0f, &g_enemy_ctrl_work.flags},
    {STORY_CMD_ACTION, STORY_ACT_TIMER, {STORY_TIMER_SET, 6, 120}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_LINKS, {0, 6}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_OVERLAY, {STORY_OVERLAY_IN}, 0.016666668f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {6, STORY_CMP_EQ, 118}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {2, 0xA0}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {1, 39}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_SOUND, {0, (s32)0xA9011500}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_FLAGS, {STORY_VAR_FLAGS, 1, 0x1}, 0.0f, NULL},
    {STORY_CMD_TRIGGER_ONCE, STORY_TRG_TIMER, {7}, 0.0f, NULL},
    {STORY_CMD_ACTION, STORY_ACT_FLAGS, {STORY_BITS_OR, STORY_VAR_RESULT, (s32)STORY_RESULT_FAIL}, 0.0f, NULL},
    {STORY_CMD_END, 0, {0}, 0.0f, NULL},
};

/* clang-format on */
