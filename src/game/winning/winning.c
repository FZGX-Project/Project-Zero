/* winning.c - the winning module (fze.winning.rel, source file "winning.c", the file name of its allocations): the
 * ceremony after a Grand Prix in the studio of the "winning" background (bg_win.c). Its sequences (s_flags):
 *  - the GameCube winning run (WINNING_FLAGS_GP, the place of the player in the cup): the player's machine
 *    races through the arena, the result board is shown, then the podium with the first three pilots and
 *    a crowd of the other pilots behind them; the interview follows for the champion;
 *  - the multi-player podium (WINNING_FLAG_VS);
 *  - the arcade first place (WINNING_FLAG_AC_1ST) and the arcade ending with the staff roll
 *    (WINNING_FLAG_AC_END).
 * Started from the title screen the module opens a debug menu (SMD_WIN_MENU) to pick the racers and the
 * sequence. See winning.h. */
/* Subsystem document: docs/game/menus.md */
/* clang-format off */
#include "game.h"
#include "winning/winning.h"
#include "cri/cri_adxt.h"
#include "dol/avdisp_mat.h"
#include "dol/avload.h"
#include "dol/main.h"
#include "dol/mathutil.h"
#include "dol/osalloc.h"
#include "dol/sasnd.h"
#include "dol/screen.h"
#include "dol/screen2d.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/_prolog.h"
#include "main/alloc.h"
#include "main/archive.h"
#include "main/background.h"
#include "main/bg_for.h"
#include "main/bg_win.h"
#include "main/bitmap.h"
#include "main/burner.h"
#include "main/camera.h"
#include "main/car.h"
#include "main/car_marker.h"
#include "main/car_test.h"
#include "main/driver.h"
#include "main/effect.h"
#include "main/enemy_ctrl.h"
#include "main/font.h"
#include "main/game_c.h"
#include "main/get_line.h"
#include "main/light.h"
#include "main/live_camera.h"
#include "main/load.h"
#include "main/memcard.h"
#include "main/motasglist.h"
#include "main/prog.h"
#include "main/ranking.h"
#include "main/rob.h"
#include "main/screen_effect.h"
#include "main/sel_static_disp.h"
#include "main/sound.h"
#include "main/spline.h"
#include "main/stcoli.h"
/* clang-format on */

/* ---------------------------------------------------------------------------------------------- */
/* Constants                                                                                      */
/* ---------------------------------------------------------------------------------------------- */

/* Event lists of the module (event_init) and the screen fades (frames). */
#define WINNING_TASK_NUM 0x80
#define WINNING_FADE_FRAMES 30

/* Bitmaps of the module: scene 14 and two categories (BITMAP_CTGR_INT, BITMAP_CTGR_VIEW). */
#define WINNING_BITMAP_SCENE 14

/* The debug menu (winning_menu_update): rows 0..3 the racers, then the options. */
#define WINNING_MENU_ROW_NUM 9
#define WINNING_MENU_CAR_ROWS 4
#define WINNING_MENU_ROW_SEL 4    /* "SEL: ON" / "SEL: OFF" (WINNING_FLAG_SEL) */
#define WINNING_MENU_ROW_GC_RUN 5 /* "SEQ: GC WINNING RUN" */
#define WINNING_MENU_ROW_GC_VS 6  /* "SEQ: GC VS : <players>" */
#define WINNING_MENU_ROW_AC_1ST 7 /* "SEQ: AC 1st" */
#define WINNING_MENU_ROW_AC_END 8 /* "SEQ: AC END" */

/* print_set_color colours of the debug menu. */
#define WINNING_PRINT_WHITE 0xFF
#define WINNING_PRINT_CURSOR 0x33

/* g_car_race_info.winning_flags as the debug menu sets it (bit 0x2: the multi-player podium; live_camera.c then
 * uses the multi-player winning camera tables). */
#define WINNING_RACE_INFO_191_1 0x1
#define WINNING_RACE_INFO_VS 0x2

/* s_seq_frames entries: frames of the winning run (s_frame). */
#define WINNING_SEQ_BOARD 1      /* the run ends: the result board, the last camera shot */
#define WINNING_SEQ_NOTICE 2     /* the Diamond cup / Master class notice fades in */
#define WINNING_SEQ_NOTICE_END 3 /* the notice is no longer waited for */
#define WINNING_SEQ_END 4        /* the end of the sequence (winning_finish) */

/* s_end_stage: 0 the run; 1 the last camera shot (the result board); 4 the end of the sequence. */
#define WINNING_END_STAGE_BOARD 1
#define WINNING_END_STAGE_END 4

/* Frames of the sequences (s_frame, counting up to WINNING_FRAME_MAX). */
#define WINNING_FRAME_MAX 18000
#define WINNING_FRAME_CARS_GO 350 /* the machines may accelerate (AC_1ST, AC_END) */

/* The parameters every machine of the arcade sequences races with (g_sel_machine_params[6]). */
#define WINNING_AC_MACHINE_PARAM 6

/* Music of the module (sound_bgm_play) and its sound effects. */
#define WINNING_BGM 0x35               /* "BGM: award ceremony GC winning run" (debug menu) */
#define WINNING_BGM_AC 0x11            /* "BGM: award ceremony AC" */
#define WINNING_BGM_AC_END 0x42        /* "BGM: Falcon's theme (AC ending)" */
#define WINNING_SE_START_A 0xA91A0000u /* sasnd_queue_put when a sequence starts */
#define WINNING_SE_START_B 0xA91A0200u
#define WINNING_SE_BOARD 0xA91A0600u  /* the result board appears */
#define WINNING_SE_NOTICE 0xA91A0700u /* the Diamond cup / Master class notice */

/* Output volume of the two streams (ADXT_SetOutVol, 0.1 dB) when the scene starts. */
#define WINNING_STREAM_VOLUME (-80)

/* The images of the result board (BITMAP_ID(BITMAP_CTGR_INT, n)). */
#define WINNING_BMP_BOARD BITMAP_ID(BITMAP_CTGR_INT, 0x04)
#define WINNING_BMP_BOARD_GLOW BITMAP_ID(BITMAP_CTGR_INT, 0x06)

/* FontSprite.flags of the board: centred in x and y. */
#define WINNING_SPRITE_CENTERED (2u | (2u << SPRITE_FLAG_ALIGN_Y_SHIFT))

/* The model sets of the pilot models (rob_create / rob_create_from_disc gma masks). */
#define WINNING_GMA_RACER 0x60000000u   /* a racer of a machine without variants */
#define WINNING_GMA_VARIANT 0x30000000u /* a racer of a machine with variants, and the variants */
#define WINNING_GMA_CROWD 0x10000000u   /* the crowd */

/* SelCar.gma_index of the podium pilots (winning_rob_update_look): the model set shown, by detail (the pilots'
 * model files "_3000", "_1000" and "_500"). The racers load the "_3000" and "_1000" sets (WINNING_GMA_RACER) and
 * show "_3000", during the podium (not VS) "_1000" except the pilot in close-up; the pilots of several figures
 * (ROB_PILOT_SHIO, ROB_PILOT_DAI and their extra models ROB_PILOT_GOMA, _SAN, _GEN) show "_1000" in close-up,
 * else "_500". */
#define WINNING_GMA_INDEX_HIGH 1 /* "_3000" */
#define WINNING_GMA_INDEX_MID 2  /* "_1000" */
#define WINNING_GMA_INDEX_LOW 3  /* "_500" */

/* Per-language text tables (index: g_language, 0 English .. 5 Japanese). */
#define WINNING_LANG_NUM 6

/* The result board of the winning run (winning_result_draw): from frame 300 to 600 the title (the cup emblem,
 * "F-ZERO GRAND PRIX", the cup and the class in a window), then from each frame of s_result_race_frames for
 * WINNING_RESULT_FRAMES frames the player's results of one race (WINNING_RESULT_LINE_NUM lines) and at last of the
 * whole cup (WINNING_RESULT_CUP, WINNING_RESULT_CUP_LINE_NUM lines). */
#define WINNING_TITLE_START 300
#define WINNING_TITLE_END 600
#define WINNING_RESULT_RACE_NUM 6
#define WINNING_RESULT_CUP 5
#define WINNING_RESULT_FRAMES 400
#define WINNING_RESULT_LINE_NUM 7
#define WINNING_RESULT_CUP_LINE_NUM 4

/* The font of the result board and the unlock notices (font_print_set_font). */
#define WINNING_FONT 6
/* The window frame image of the result board (sprite_put_frame_tiled). */
#define WINNING_BMP_FRAME BITMAP_ID(0, 0x02)
/* The venue names of the result board: one row of WINNING_VENUE_ROW_H pixels per venue. */
#define WINNING_BMP_VENUES BITMAP_ID(BITMAP_CTGR_VIEW, 0x00)
#define WINNING_VENUE_ROW_H 36
/* The cup emblems (BITMAP_CTGR_SELGF): 2 Ruby, 3 Sapphire, 4 Emerald, 5 Diamond, 6 AX. */
#define WINNING_BMP_CUP_DIAMOND BITMAP_ID(BITMAP_CTGR_SELGF, 0x05)
/* GameSettings.cup of the Diamond cup; s_class of the Master class. */
#define WINNING_CUP_DIAMOND 4
#define WINNING_CLASS_MASTER 3

/* FontSprite.flags: centred in x, top edge at y. */
#define WINNING_SPRITE_CENTERED_X (2u | (1u << SPRITE_FLAG_ALIGN_Y_SHIFT))

/* One line of the result board (the tables s_result_race_lines / s_result_cup_lines, copied to s_result_lines when
 * the board of a race appears): a label and a value; it slides in from the right towards its x and leaves to the
 * left with growing speed. */
typedef struct WinningResultLine {
    /* 0x00 */ s16 unused_00[2]; /* not used by the game (100, 200 in the first line, else -1) */
    /* 0x04 */ f32 rate;      /* the share of the way to its place covered per frame */
    /* 0x08 */ f32 accel;     /* leaving: speed grows by 10 times this per frame */
    /* 0x0C */ f32 speed;     /* leaving: moved left per frame */
    /* 0x10 */ f32 x;
    /* 0x14 */ f32 y;      /* offset from the top of the board */
    /* 0x18 */ s16 unused_18; /* not used by the game (-1) */
    /* 0x1A */ char label[20];
    /* 0x2E */ char value[50];
} WinningResultLine; /* size = 0x60 */

/* ---------------------------------------------------------------------------------------------- */
/* Data                                                                                           */
/* ---------------------------------------------------------------------------------------------- */

/* .data 0x0-0x2F: the motion of the podium pilots by their place. */
static const char* const s_win_motions[4] = {"WIN_1ST", "WIN_2ND", "WIN_3RD", "WIN_4TH"};

/* .data 0x30-0x5F: the names of the debug menu's clear colours (s_debug_clear_color, winning_debug_draw). */
static const char* const s_debug_clear_color_names[4] = {"BLACK", "GRAY", "BLUE", "WHITE?"};

/* .data 0x60-0x8F: the submodes of the module (index: g_game_submode - SMD_WIN_MENU). */
static const WinningScene s_scenes[SMD_WIN_WINNING - SMD_WIN_MENU + 1] = {
    {"menu", winning_menu_init, winning_menu_update, winning_menu_exit},
    {"winning", winning_scene_init, winning_scene_update, winning_scene_exit},
};

/* .data 0x90: frames of the winning run (WINNING_SEQ_*). */
static const s32 s_seq_frames[5] = {0, 4680, 4860, 4990, 6600};

/* .data 0xA4 */
static const char s_file_name[] = "winning.c";

/* .data 0x36C: the lines of the result board of a race, per language (all six alike): the labels with sample
 * values; winning_result_draw writes the course name and the player's results over them. */
#define WINNING_RESULT_RACE_LINES                                                     \
    {                                                                                 \
        {{100, 200}, 0.1f, 0.07f, 0.0f, 700.0f, 0.0f, -1, "MUTECITY", ""},            \
        {{-1, -1}, 0.09f, 0.08f, 0.0f, 700.0f, 60.0f, -1, "RANK", "1"},               \
        {{-1, -1}, 0.08f, 0.09f, 0.0f, 700.0f, 90.0f, -1, "TIME", "01'59\"980"},      \
        {{-1, -1}, 0.075f, 0.1f, 0.0f, 700.0f, 120.0f, -1, "BEST LAP", "00'12\"882"}, \
        {{-1, -1}, 0.07f, 0.11f, 0.0f, 700.0f, 150.0f, -1, "MAX SPEED", "1024"},      \
        {{-1, -1}, 0.065f, 0.13f, 0.0f, 700.0f, 180.0f, -1, "POINTS", "98"},          \
        {{-1, -1}, 0.06f, 0.16f, 0.0f, 700.0f, 210.0f, -1, "ATTACK", "NONE"},         \
    }
static const WinningResultLine s_result_race_lines[WINNING_LANG_NUM][WINNING_RESULT_LINE_NUM] = {
    WINNING_RESULT_RACE_LINES, WINNING_RESULT_RACE_LINES, WINNING_RESULT_RACE_LINES,
    WINNING_RESULT_RACE_LINES, WINNING_RESULT_RACE_LINES, WINNING_RESULT_RACE_LINES,
};

/* .data 0x132C: the lines of the result board of the whole cup, per language (all six alike). */
#define WINNING_RESULT_CUP_LINES                                                    \
    {                                                                               \
        {{100, 200}, 0.1f, 0.07f, 0.0f, 700.0f, 0.0f, -1, "RUBY CUP", ""},          \
        {{-1, -1}, 0.09f, 0.08f, 0.0f, 700.0f, 60.0f, -1, "TOTAL RANK", "1"},       \
        {{-1, -1}, 0.08f, 0.09f, 0.0f, 700.0f, 90.0f, -1, "TOTAL POINTS", "230"},   \
        {{-1, -1}, 0.06f, 0.16f, 0.0f, 700.0f, 120.0f, -1, "TOTAL ATTACK", "NONE"}, \
    }
static const WinningResultLine s_result_cup_lines[WINNING_LANG_NUM][WINNING_RESULT_CUP_LINE_NUM] = {
    WINNING_RESULT_CUP_LINES, WINNING_RESULT_CUP_LINES, WINNING_RESULT_CUP_LINES,
    WINNING_RESULT_CUP_LINES, WINNING_RESULT_CUP_LINES, WINNING_RESULT_CUP_LINES,
};

/* .data 0x1C80: the cup names per language (index: GameSettings.cup, 1 Ruby .. 5 AX); the European languages have
 * placeholders. */
static const char* const s_cup_names[WINNING_LANG_NUM][6] = {
    {"ALL CUP", "RUBY CUP", "SAPPHIRE CUP", "EMERALD CUP", "DIAMOND CUP", "AX CUP"},
    {"GER", "GER", "GER", "GER", "GER", NULL},
    {"FRA", "FRA", "FRA", "FRA", "FRA", NULL},
    {"SPA", "SPA", "SPA", "SPA", "SPA", NULL},
    {"ITA", "ITA", "ITA", "ITA", "ITA", NULL},
    {"ALL CUP", "RUBY CUP", "SAPPHIRE CUP", "EMERALD CUP", "DIAMOND CUP", "AX CUP"},
};

/* .data 0x1D50: the class names per language (index: s_class). */
static const char* const s_class_names[WINNING_LANG_NUM][4] = {
    {"NOVICE CLASS", "STANDARD CLASS", "EXPERT CLASS", "MASTER CLASS"},
    {"GER", "GER", "GER", "GER"},
    {"FRA", "FRA", "FRA", "FRA"},
    {"SPA", "SPA", "SPA", "SPA"},
    {"ITA", "ITA", "ITA", "ITA"},
    {"NOVICE CLASS", "STANDARD CLASS", "EXPERT CLASS", "MASTER CLASS"},
};

/* .data 0x1DB4 / 0x1DD4: the units of the result board per language. */
static const char* const s_points_unit[WINNING_LANG_NUM] = {"PTS", "PTS", "PTS", "PTS", "PTS", "PTS"};
static const char* const s_speed_unit[WINNING_LANG_NUM] = {"KM/H", "KM/H", "KM/H", "KM/H", "KM/H", "KM/H"};

/* .data 0x1DEC: the frames (s_frame) at which the result board shows each race, the last the whole cup. */
static const s16 s_result_race_frames[WINNING_RESULT_RACE_NUM] = {700, 1100, 1500, 1900, 2300, 2700};

/* .data 0x1E6C / 0x1ECC: the texts of the unlock notices per language. */
static const char* const s_congratulations[WINNING_LANG_NUM] = {
    "CONGRATULATIONS!!",      "CONGRATULATIONS!!(GER)", "CONGRATULATIONS!!(FRA)",
    "CONGRATULATIONS!!(SPA)", "CONGRATULATIONS!!(ITA)", "CONGRATULATIONS!!",
};
static const char* const s_you_got[WINNING_LANG_NUM] = {
    "YOU GOT", "YOU GOT(GER)", "YOU GOT(FRA)", "YOU GOT(SPA)", "YOU GOT(ITA)", "YOU GOT",
};

/* ---------------------------------------------------------------------------------------------- */
/* .bss (zero-initialised)                                                                        */
/* ---------------------------------------------------------------------------------------------- */

/* .bss 0x4: the podium racers whose pilot (a custom machine: its base machine) is ROB_PILOT_SPADE; winning
 * 0x5864 returns it to rob.c while the game is in MD_WINNING. */
static u8 s_spade_count;
/* .bss 0x8: the light registry's buffer (light_init; "LightMain" task). */
static void* s_light_work;
/* .bss 0xC / 0x10: the two event lists of the module. */
static EventList* s_tasks;
static EventList* s_tasks2;
/* .bss 0x14: WINNING_FLAG_* */
static u32 s_flags;
/* .bss 0x18: frames since the sequence started (up to WINNING_FRAME_MAX). */
static s32 s_frame;
/* .bss 0x1C: frames until winning_leave once the closing fade started (WINNING_FLAG_LEAVING). */
static s32 s_leave_timer;
/* .bss 0x20: A/START may end the sequence (winning_scene_update) / leave the debug menu. */
static u8 s_skip_enabled;
/* .bss 0x21: the race of the winning run runs (winning_race_init .. winning_race_free; its task lists
 * s_race_tasks / s_race_tasks2). */
static u8 s_race_active;
/* .bss 0x22: winning_finish has started the unlock notice and waits for it and for the autosave. */
static u8 s_finish_pending;
/* .bss 0x23: the closing fade is slow (480 frames; the end of the winning run). */
static u8 s_slow_fade;
/* .bss 0x24 / 0x28: the event lists of the race (winning_race_init). */
static EventList* s_race_tasks;
static EventList* s_race_tasks2;
/* .bss 0x2C: g_car_race_info. */
static CarRaceInfo* s_race_info;
/* .bss 0x30: the debug menu's row (0..WINNING_MENU_ROW_NUM - 1). */
static s32 s_menu_row;
/* .bss 0x34 / 0x35: the Diamond cup / Master class notices are shown (progress_has_*_notice);
 * .bss 0x36: one of them is still waited for. */
static u8 s_diamond_cup_notice;
static u8 s_master_class_notice;
static u8 s_unlock_notice;
/* .bss 0x38: the racers on the podium (3; VS: the players). */
static s16 s_racer_num;
/* .bss 0x3A: the machines of the race (3; 1 for a place below the third). */
static s16 s_car_num;
/* .bss 0x3C: the class of the Grand Prix (game_get_class). */
static s16 s_class;
/* .bss 0x3E: a racer drives a custom machine made of parts (winning_race_init): the champion gets no
 * interview. */
static u8 s_parts_machine;
/* .bss 0x40: WINNING_END_STAGE_* */
static u16 s_end_stage;
/* .bss 0x44 / 0x48: opacity of the Diamond cup / Master class notice. */
static f32 s_diamond_notice_alpha;
static f32 s_master_notice_alpha;
/* .bss 0x4C: the machines of the race (cars_create). */
static Car* s_cars;
/* .bss 0x50 / 0x54: while s_closeup_active is set the camera shows the podium pilot of place s_closeup_racer
 * (SelCar.slot) close up: it gets the more detailed model set (winning_rob_update_look). */
static s32 s_closeup_racer;
static s32 s_closeup_active;
/* .bss 0x58: the podium is shown (its pilots without SEL_CAR_FLAG_NO_ACCESSORY). */
static s32 s_ceremony_visible;
/* .bss 0x5C: the podium pilots were created: set by winning_robs_create, cleared by winning_run_start; nothing
 * reads it. */
static s32 s_robs_created;
/* .bss 0x60: the size of the result board (grows towards 2 once the last camera shot runs). */
static f32 s_board_scale;
/* .bss 0x64 .. 0x70: the debug menu of WINNING_FLAG_SEL (winning_debug_update / winning_debug_draw): 0x64 not used by
 * the game (winning_setup clears it, nothing reads it), 0x68 the racer of the cursor (the row limited to the racers),
 * 0x6C the row (the racers, then the clear colour, the field of view and the music), 0x70 the screen's clear colour
 * ("BLACK", "GRAY", "BLUE", "WHITE?"). */
static s32 s_debug_unused;
static s32 s_debug_racer;
static s32 s_debug_row;
static s32 s_debug_clear_color;
/* .bss 0x74 / 0x78: the event lists winning_setup was given. */
static EventList* s_list_a;
static EventList* s_list_b;
/* .bss 0x7C: the light direction before and (.bss 0x88) after the rotation by .bss 0x94 / 0x96. */
static Vec s_light_dir_base;
static Vec s_light_dir;
static s16 s_light_rot_x;
static s16 s_light_rot_y;
/* .bss 0x98: the music the debug menu chose (modulo 3: WINNING_BGM_AC, WINNING_BGM, WINNING_BGM_AC_END). */
static s16 s_debug_bgm;
/* .bss 0x9C: the pilot models of the podium (winning_robs_create). */
static SelCar* s_robs[WINNING_ROB_NUM];
/* .bss 0xCC: the pilot models of the crowd created; .bss 0xCE: the next crowd slot (SelCar.slot). */
static s16 s_crowd_count;
static s16 s_crowd_slot;
/* .bss 0xD0: a crowd pilot has variant models (its slot 26 keeps the default place). */
static u8 s_crowd_has_variants;
/* .bss 0xD4: the pilot models of the crowd. */
static SelCar* s_crowd[WINNING_CROWD_NUM];
/* .bss 0x14C: the racers of g_car_race_info after the podium that join the crowd. */
static s16 s_crowd_racer_num;
/* .bss 0x150: the race settings of the race of the sequence (winning_race_init, car_events_init). */
static GameSettings* s_race_settings;
/* .bss 0x154: the race whose results the board shows (0..4; WINNING_RESULT_CUP: the whole cup). */
static s16 s_result_race;
/* .bss 0x158: the lines of the result board (copied from s_result_race_lines / s_result_cup_lines). */
static WinningResultLine s_result_lines[WINNING_RESULT_LINE_NUM];
/* .bss 0x3F8: the light of the pilot models (winning_light_calc_task); the 0x48 bytes after it (.bss 0x438-0x47F)
 * are not used by any code. */
static GXLightObj s_light_obj;

/* ---------------------------------------------------------------------------------------------- */
/* Helpers                                                                                        */
/* ---------------------------------------------------------------------------------------------- */

/* `x` limited to lo..hi (the original's inlined clamps). */
static inline f32 winning_clamp(f32 x, f32 lo, f32 hi) { return x < lo ? lo : (x > hi ? hi : x); }

/* The colour variant of a colour bit (CarRaceInfoEntry.color_bit = 1 << variant). */
static inline s32 winning_color_index(u8 color_bit) { return (31 - ppc_cntlzw(color_bit)) & 3; }

/* The emblem image of a cup (GameSettings.cup 1 Ruby .. 4 Diamond; the others: the AX emblem). */
static inline u32 winning_cup_emblem(u8 cup) {
    switch ((s16)cup) {
        case 1:
            return BITMAP_ID(BITMAP_CTGR_SELGF, 0x02);
        case 2:
            return BITMAP_ID(BITMAP_CTGR_SELGF, 0x03);
        case 3:
            return BITMAP_ID(BITMAP_CTGR_SELGF, 0x04);
        case 4:
            return BITMAP_ID(BITMAP_CTGR_SELGF, 0x05);
        default:
            return BITMAP_ID(BITMAP_CTGR_SELGF, 0x06);
    }
}

/* The machine of a racer entry (a custom machine: the machine whose model it uses). */
static inline u8 winning_entry_machine(const CarRaceInfoEntry* entry, u8 machine) {
    if ((s16)machine >= SEL_MACHINE_NUM) {
        machine = entry->custom->base_machine;
    }
    return machine;
}

/* ---------------------------------------------------------------------------------------------- */
/* Module                                                                                         */
/* ---------------------------------------------------------------------------------------------- */

/* Module start: the event lists, bitmaps and state; the autosave and the driver hooks. */
/* @orig winning 0x00000000 */
void winning_prolog(void) {
    /* port: the console allocates 0x173C bytes, EVENT_LIST_SIZE(0x80) with the console layout. */
    s_tasks = alloc_malloc(g_main_heap, (u32)EVENT_LIST_SIZE(WINNING_TASK_NUM), s_file_name, 344);
    s_tasks2 = alloc_malloc(g_main_heap, (u32)EVENT_LIST_SIZE(WINNING_TASK_NUM), s_file_name, 345);
    event_init(s_tasks, WINNING_TASK_NUM);
    event_init(s_tasks2, WINNING_TASK_NUM);
    bitmap_load_scene(WINNING_BITMAP_SCENE);
    bitmap_load_ctgr(BITMAP_CTGR_INT);
    bitmap_load_ctgr(BITMAP_CTGR_VIEW);
    s_flags = 0;
    s_flags |= WINNING_FLAG_CPU_CONTROL;
    s_frame = 0;
    s_leave_timer = WINNING_FADE_FRAMES;
    s_skip_enabled = 1;
    s_race_active = 0;
    s_finish_pending = 0;
    s_slow_fade = 0;
    g_game_next_submode = SMD_WIN_MENU;
    fade_start(1, WINNING_FADE_FRAMES, s_tasks2);
    memcard_autosave_start();
    g_driver_module_frame = winning_frame;
    g_driver_module_tasks = winning_run_tasks;
    g_driver_scene_start = winning_scene_start;
}

/* Module end. */
/* @orig winning 0x00000124 */
void winning_epilog(void) {
    screen2d_set_fade_alpha(0.0f);
    g_sound_bgm_flags &= ~(u32)(SOUND_BGM_FADE_OUT_1 | SOUND_SE_FADE_OUT);
    event_set_list(s_tasks);
    event_kill_all();
    event_set_list(s_tasks2);
    event_kill_all();
    bitmap_free_scene(WINNING_BITMAP_SCENE);
    bitmap_unload_ctgr(BITMAP_CTGR_INT);
    bitmap_unload_ctgr(BITMAP_CTGR_VIEW);
    alloc_free(g_main_heap, s_tasks, s_file_name, 402);
    alloc_free(g_main_heap, s_tasks2, s_file_name, 403);
}

/* Driver hook, every frame: once the closing fade has run for s_leave_timer frames, leaves. */
/* @orig winning 0x000001F4 */
void winning_frame(void) {
    if (s_flags & WINNING_FLAG_LEAVING) {
        if (s_leave_timer != 0) {
            s_leave_timer--;
        }
        if (s_leave_timer == 0) {
            s_flags &= ~WINNING_FLAG_LEAVING;
            winning_leave();
        }
    }
}

/* Driver hook: runs the first task lists (the race's, then the module's), then per view the camera, the
 * background hook and the second task lists. */
/* @orig winning 0x00000260 */
void winning_run_tasks(void) {
    u8 view_num;
    s16 view;

    if (s_race_active) {
        event_set_list(s_race_tasks);
        event_run();
    }
    event_set_list(s_tasks);
    event_run();
    debug_set_event_flag();
    if (car_get_debug_keys() != 0) {
        get_line_record(car_get(0));
    }
    if (camera_get_state_mode() != 0) {
        camera_state_update();
    }
    view_num = camera_get_view_num();
    for (view = 0; view < view_num; view++) {
        camera_set_view((u8)view);
        bg_call_hook();
        if (s_race_active) {
            event_set_list(s_race_tasks2);
            event_run();
        }
        event_set_list(s_tasks2);
        event_run();
        camera_reset_viewport((u8)view);
    }
}

/* Driver hook: starts the scene g_game_submode (its update and exit functions go to the driver). */
/* @orig winning 0x00000350 */
void winning_scene_start(void) {
    const WinningScene* scene = &s_scenes[g_game_submode - SMD_WIN_MENU];

    g_driver_scene_update = scene->update;
    g_driver_scene_exit = scene->exit;
    scene->init();
}

/* SMD_WIN_MENU start: the state of a sequence. After a race the sequence follows from the Grand Prix
 * (g_car_race_info: the multi-player podium, or the winning run of the player's place); started from the
 * title screen the debug menu fills g_car_race_info itself: racers 0..3 drive machines 0..3, the other
 * 26 random different machines. */
/* @orig winning 0x000003AC */
void winning_menu_init(void) {
    CarRaceInfoEntry* entry;
    u64 used;
    s16 i;

    s_race_info = &g_car_race_info;
    entry = g_car_race_info.entries;
    used = 0;
    s_menu_row = 0;
    s_skip_enabled = 1;
    s_slow_fade = 0;
    s_spade_count = 0;
    s_diamond_cup_notice = 0;
    s_master_class_notice = 0;
    s_unlock_notice = 0;
    s_racer_num = 3;
    load_cancel_all();
    load_free_all();
    if (g_game_prev_mode == MD_TITLE) {
        memset(s_race_info, 0, sizeof(*s_race_info));
        /* port: on the console the main player's cup result lies inside g_car_race_info (0xF0..0x18F) and this
         * memset clears it too; natively it is its own object. The result board reads its placings even here
         * (the rank suffix). */
        memset(&g_game_main_player_result, 0, sizeof(g_game_main_player_result));
        s_car_num = 3;
        s_flags |= WINNING_FLAG_DEBUG_MENU;
        s_race_info->vs_players = 3;
        s_class = 0;
        s_diamond_cup_notice = 1;
        s_master_class_notice = 1;
        s_unlock_notice = 1;
        for (i = 0; i < 4; i++, entry++) {
            entry->pilot = (u8)i;
            entry->machine = (u8)i;
            entry->color_bit = 0x10;
            used |= (u64)1 << sel_machine_get_base(entry->machine);
        }
        for (; i < 30; i++, entry++) {
            u32 seed = g_rand_seed;
            u64 bit;
            s16 machine;

            /* the game's random numbers (g_rand_seed, stepped inline) until a machine not taken yet */
            do {
                seed = seed * 0x676A4B6Bu + 0x33CBu;
                machine = (s16)((s32)((seed >> 16) & 0x7FFF) % SEL_MACHINE_NUM);
                bit = (u64)1 << machine;
            } while ((used & bit) != 0);
            g_rand_seed = seed;
            used |= bit;
            entry->pilot = (u8)machine;
            entry->machine = (u8)machine;
            entry->color_bit = 0x10;
        }
    } else {
        s_flags &= ~0xFFu;
        s_flags |= WINNING_FLAG_RUN;
        s_class = game_get_class();
        if (s_race_info->winning_flags & WINNING_RACE_INFO_VS) {
            s_flags |= WINNING_FLAG_VS;
            s_racer_num = s_race_info->vs_players;
        } else {
            /* the main player's place in the cup */
            switch (g_car_race_info.main_player_rank) {
                case 0:
                    s_flags |= WINNING_FLAG_RANK_1ST;
                    break;
                case 1:
                    s_flags |= WINNING_FLAG_RANK_2ND;
                    break;
                case 2:
                    s_flags |= WINNING_FLAG_RANK_3RD;
                    break;
                default:
                    s_flags |= WINNING_FLAG_RANK_LOW;
                    break;
            }
        }
        s_car_num = (s_flags & WINNING_FLAG_RANK_LOW) ? 1 : 3;
        g_game_next_submode = SMD_WIN_WINNING;
    }
}

/* The debug menu: up/down chooses a row; left/right changes the machine of racers 0..3, switches "SEL"
 * (WINNING_FLAG_SEL) or the players of the VS podium; A starts the sequence of the row (the rows of the
 * racers and "SEL" start the scene without a sequence), START goes back to the title screen. */
/* @orig winning 0x00000644 */
void winning_menu_update(void) {
    CarRaceInfoEntry* entries;
    CarRaceInfoEntry* entry;
    PadButtons* pad;
    char name[0x2C];
    s16 dir;
    s16 i;

    if (!(s_flags & WINNING_FLAG_DEBUG_MENU)) {
        return;
    }
    entries = s_race_info->entries;
    pad = &g_pad_buttons[0];
    /* Read up/down and move the selected row, wrapping around the menu. */
    if ((pad->repeat & PAD_BUTTON_UP) || (pad->stick_repeat & PAD_STICK_UP)) {
        dir = -1;
    } else if ((pad->repeat & PAD_BUTTON_DOWN) || (pad->stick_repeat & PAD_STICK_DOWN)) {
        dir = 1;
    } else {
        dir = 0;
    }
    s_menu_row = (s_menu_row + (dir + WINNING_MENU_ROW_NUM)) % WINNING_MENU_ROW_NUM;
    /* Read left/right for the selected row. */
    if ((pad->repeat & PAD_BUTTON_LEFT) || (pad->stick_repeat & PAD_STICK_LEFT)) {
        dir = -1;
    } else if ((pad->repeat & PAD_BUTTON_RIGHT) || (pad->stick_repeat & PAD_STICK_RIGHT)) {
        dir = 1;
    } else {
        dir = 0;
    }
    if (dir != 0) {
        /* Racer rows: change the pilot; the machine follows the pilot. */
        if (s_menu_row >= 0 && s_menu_row < WINNING_MENU_CAR_ROWS) {
            entry = &entries[s_menu_row];
            entry->pilot = (u8)((dir + (entry->pilot + SEL_MACHINE_NUM)) % SEL_MACHINE_NUM);
            entries[s_menu_row].machine = entries[s_menu_row].pilot;
        } else {
            /* For option rows, toggle SEL or change the VS player count. */
            switch (s_menu_row - WINNING_MENU_ROW_SEL) {
                case WINNING_MENU_ROW_SEL - WINNING_MENU_ROW_SEL:
                    s_flags ^= WINNING_FLAG_SEL;
                    break;
                case WINNING_MENU_ROW_GC_RUN - WINNING_MENU_ROW_SEL:
                    break;
                case WINNING_MENU_ROW_GC_VS - WINNING_MENU_ROW_SEL:
                    s_race_info->vs_players = (u8)(s_race_info->vs_players + dir);
                    if (s_race_info->vs_players == 0) {
                        s_race_info->vs_players = 4;
                    }
                    if (s_race_info->vs_players > 4) {
                        s_race_info->vs_players = 1;
                    }
                    break;
            }
        }
    }

    /* Draw the menu header and the four racer rows. */
    entry = s_race_info->entries;
    print_locate(10, 19);
    print_set_color(WINNING_PRINT_WHITE);
    print_puts("Push <A> to winning run mode!\n");
    for (i = 0; i < WINNING_MENU_CAR_ROWS; i++, entry++) {
        const char* model_name;
        u8 machine;

        if (i == s_menu_row) {
            print_set_color(WINNING_PRINT_CURSOR);
        } else {
            print_set_color(WINNING_PRINT_WHITE);
        }
        machine = entry->pilot;
        print_printf("CAR:%2d, TYPE:%2d ", i, (s16)machine);
        model_name = g_pilot_short_names[sel_machine_get_model(machine)];
        car_get_display_name(sel_find_machine_by_model((s16)machine), 0, name);
        print_printf(" %s(%s) \n", model_name, name);
    }
    /* Draw the remaining option rows (SEL and the sequences). */
    for (; i < WINNING_MENU_ROW_NUM; i++) {
        if (i == s_menu_row) {
            print_set_color(WINNING_PRINT_CURSOR);
        } else {
            print_set_color(WINNING_PRINT_WHITE);
        }
        switch (i - WINNING_MENU_ROW_SEL) {
            case WINNING_MENU_ROW_SEL - WINNING_MENU_ROW_SEL:
                if (s_flags & WINNING_FLAG_SEL) {
                    print_puts("SEL: ON\n");
                } else {
                    print_puts("SEL: OFF\n");
                }
                break;
            case WINNING_MENU_ROW_GC_RUN - WINNING_MENU_ROW_SEL:
                print_puts("SEQ: GC WINNING RUN\n");
                break;
            case WINNING_MENU_ROW_GC_VS - WINNING_MENU_ROW_SEL:
                print_printf("SEQ: GC VS : %1d\n", s_race_info->vs_players);
                break;
            case WINNING_MENU_ROW_AC_1ST - WINNING_MENU_ROW_SEL:
                print_puts("SEQ: AC 1st\n");
                break;
            case WINNING_MENU_ROW_AC_END - WINNING_MENU_ROW_SEL:
                print_puts("SEQ: AC END\n");
                break;
        }
    }
    print_set_color(WINNING_PRINT_WHITE);

    /* A (unless a memcard operation runs) goes to the winning scene: with the selected row's sequence, or without
     * one for the racer and SEL rows. */
    if ((g_pad_buttons_all.pressed & PAD_BUTTON_A) && !memcard_get_busy()) {
        s32 row = s_menu_row;

        g_car_race_info.winning_flags = 0;
        s_flags &= ~0xFFu;
        /* Pick the winning sequence for the selected row. */
        switch (row - WINNING_MENU_ROW_SEL) {
            case WINNING_MENU_ROW_GC_RUN - WINNING_MENU_ROW_SEL:
                s_flags |= WINNING_FLAG_RUN | WINNING_FLAG_RANK_1ST;
                g_car_race_info.winning_flags = WINNING_RACE_INFO_191_1;
                g_game_next_submode = SMD_WIN_WINNING;
                s_skip_enabled = 1;
                break;
            case WINNING_MENU_ROW_GC_VS - WINNING_MENU_ROW_SEL:
                s_flags |= WINNING_FLAG_RUN | WINNING_FLAG_VS;
                g_car_race_info.winning_flags = WINNING_RACE_INFO_VS;
                s_racer_num = s_race_info->vs_players;
                g_game_next_submode = SMD_WIN_WINNING;
                s_skip_enabled = 1;
                for (i = 0; i < s_racer_num; i++) {
                    s_race_info->racer_at_rank[i] = (u8)i;
                }
                break;
            case WINNING_MENU_ROW_AC_1ST - WINNING_MENU_ROW_SEL:
                s_flags |= WINNING_FLAG_RUN | WINNING_FLAG_AC_1ST;
                s_skip_enabled = 1;
                g_game_next_submode = SMD_WIN_WINNING;
                break;
            case WINNING_MENU_ROW_AC_END - WINNING_MENU_ROW_SEL:
                s_flags |= WINNING_FLAG_RUN | WINNING_FLAG_AC_END;
                g_car_race_info.winning_flags = WINNING_RACE_INFO_191_1;
                g_game_next_submode = SMD_WIN_WINNING;
                s_skip_enabled = 0;
                break;
            default:
                s_skip_enabled = 1;
                s_flags &= ~WINNING_FLAG_RUN;
                break;
        }
        /* Grand Prix winning runs (WINNING_FLAGS_GP) start with the screen covered at once (fade_start(0, 0)); the
         * other rows fade in over WINNING_FADE_FRAMES. */
        if (!(s_flags & WINNING_FLAGS_GP)) {
            fade_start(1, WINNING_FADE_FRAMES, s_tasks2);
        } else {
            fade_start(0, 0, s_tasks2);
        }
        g_game_next_submode = SMD_WIN_WINNING;
    }
    /* START leaves the debug menu for the title screen when skip is enabled. */
    if ((g_pad_buttons_all.pressed & PAD_BUTTON_START) && !memcard_get_busy() && s_skip_enabled &&
        (s_flags & WINNING_FLAG_DEBUG_MENU) && g_game_submode == SMD_WIN_MENU) {
        g_game_next_mode = MD_TITLE;
    }
}

/* SMD_WIN_MENU end. */
/* @orig winning 0x00000B8C */
void winning_menu_exit(void) {}

/* The last camera shot of the winning run: the result board (s_end_stage) over a fixed view of the arena. */
static inline void winning_board_shot_start(void) {
    Vec eye = {-345.869f, 504.895f, 656.313f};
    Vec at = {-346.419f, 508.693f, 656.996f};
    Vec up = {0.0f, 1.0f, 0.0f};

    s_end_stage = WINNING_END_STAGE_BOARD;
    s_frame = s_seq_frames[WINNING_SEQ_BOARD];
    camera_state_debug_off();
    camera_set_type(3, 0);
    fix_camera_set(&eye, &at, &up);
    fade_start(1, WINNING_FADE_FRAMES, s_tasks2);
}

/* At the end of the closing fade: after a race the next mode (the interview for the champion of the
 * Grand Prix, else g_car_race_info.next_mode), but first the last camera shot with the result board; from
 * the debug menu back to the menu.
 * port: the original copies the main player's 0xA0-byte cup result at g_car_race_info + 0xF0 to the stack
 * and tests its prev_rank, the byte g_car_race_info.main_player_rank (game.c stores it natively too). */
/* @orig winning 0x00000B90 */
void winning_leave(void) {
    u32 flags;

    g_sound_bgm_flags &= ~(u32)(SOUND_BGM_FADE_OUT_1 | SOUND_SE_FADE_OUT);
    flags = s_flags;
    if (!(flags & WINNING_FLAG_DEBUG_MENU)) {
        if (flags & WINNING_FLAG_VS) {
            g_game_next_mode = s_race_info->next_mode;
        } else if (s_race_info->main_player_rank == 0 && s_parts_machine == 0) {
            g_game_next_mode = MD_INTERVIEW;
        } else if (s_end_stage < WINNING_END_STAGE_BOARD) {
            winning_board_shot_start();
        } else {
            g_game_next_mode = s_race_info->next_mode;
        }
    } else if (flags & WINNING_FLAG_VS) {
        g_game_next_submode = SMD_WIN_MENU;
    } else if (s_end_stage < WINNING_END_STAGE_BOARD) {
        winning_board_shot_start();
    } else {
        g_game_next_submode = SMD_WIN_MENU;
    }
}

/* Ends the sequence (A/START, or the end of the winning run): once no fade runs, not in the first 60
 * frames and not while an unlock notice of the result board is still waited for. Without an interview
 * after the last camera shot the unlock notice (game_notice_start) and the autosave run first. Then the music,
 * the sounds and the screen fade out (480 frames at the end of the winning run) and winning_frame leaves.
 * port: see winning_leave for the cup result. */
/* @orig winning 0x00000DD8 */
void winning_finish(void) {
    u32 flags;
    u32 leaving;
    s32 frames;

    if (fade_is_active() != 0) {
        return;
    }
    flags = s_flags;
    leaving = flags & WINNING_FLAG_LEAVING;
    if (leaving) {
        return;
    }
    if ((flags & WINNING_FLAG_RUN) && s_frame < 60) {
        return;
    }
    if ((s_diamond_cup_notice || s_master_class_notice) && s_unlock_notice && s_end_stage >= WINNING_END_STAGE_BOARD) {
        return;
    }
    frames = WINNING_FADE_FRAMES;
    if (s_slow_fade) {
        frames = 480;
    }
    if ((s_race_info->main_player_rank != 0 || s_parts_machine != 0) && s_end_stage >= WINNING_END_STAGE_BOARD &&
        !(flags & WINNING_FLAG_VS)) {
        if (!s_finish_pending) {
            game_notice_start(s_tasks, s_tasks2);
        }
        s_finish_pending = 1;
        if (g_game_unlock_notice.active != 0) {
            return;
        }
        if (memcard_autosave_update() != 0) {
            return;
        }
        if (memcard_get_busy()) {
            return;
        }
        if (!(s_flags & WINNING_FLAG_LEAVING)) {
            s_leave_timer = (s16)frames;
            s_flags |= WINNING_FLAG_LEAVING;
        }
        s_flags |= WINNING_FLAG_LEAVING;
        g_sound_bgm_flags |= SOUND_SE_FADE_KEEP_0 | SOUND_SE_FADE_OUT | SOUND_BGM_FADE_OUT_1 | SOUND_BGM_FADE_OUT_0;
        sound_fade_start(SOUND_BGM_FADE_OUT_0 | SOUND_BGM_FADE_OUT_1, (s16)frames);
        fade_start(0, (u8)frames, s_tasks2);
        s_finish_pending = 0;
        return;
    }
    if (!leaving) {
        s_leave_timer = (s16)frames;
        s_flags |= WINNING_FLAG_LEAVING;
    }
    g_sound_bgm_flags |= SOUND_SE_FADE_KEEP_0 | SOUND_SE_FADE_OUT | SOUND_BGM_FADE_OUT_1 | SOUND_BGM_FADE_OUT_0;
    sound_fade_start(SOUND_BGM_FADE_OUT_0 | SOUND_BGM_FADE_OUT_1, (s16)frames);
    fade_start(0, (u8)frames, s_tasks2);
}

/* Starts the sequence of s_flags (winning_scene_init after winning_setup): the arcade sequences give every
 * machine the parameters of g_sel_machine_params[WINNING_AC_MACHINE_PARAM] and hold them at the start
 * (the arcade ending also starts the staff roll); the camera follows the machine (the winning run, the
 * arcade first place) or shows the podium (VS); then the result board, the studio without the podium and
 * the start sounds. */
/* @orig winning 0x00000FCC */
void winning_run_start(void) {
    CarParam param;
    Car* car;
    s16 i;

    s_frame = 0;
    s_end_stage = 0;
    s_diamond_notice_alpha = 0.0f;
    s_master_notice_alpha = 0.0f;
    camera_state_debug_on();
    if (s_flags & (WINNING_FLAG_AC_END | WINNING_FLAG_AC_1ST)) {
        car = s_cars;
        for (i = 0; i < s_car_num; i++, car++) {
            mem_copy_fast(&param, &g_sel_machine_params[WINNING_AC_MACHINE_PARAM], sizeof(param));
            coli_car_set_param(car, &param);
            car->grip_limit = 200.0f;
            car->input_accel = 0.0f;
            car->cpu->accel = 0.0f;
            car->start_boost_charge = 0.0f;
            car->flags |= CAR_FLAG_BURNER_FLASH_LONG | CAR_FLAG_HELD | CAR_FLAG_RESTORE;
        }
    }
    if (s_flags & WINNING_FLAG_AC_END) {
        staff_roll_init(1, 1, 1.0f);
        event_set_list(s_tasks);
        event_add("StaffRollMain", staff_roll_main, NULL, 2);
        event_set_list(s_tasks2);
        event_add("StaffRollDisp", staff_roll_disp, NULL, 2);
    }
    s_closeup_racer = 0;
    s_closeup_active = 0;
    s_ceremony_visible = 0;
    s_robs_created = 0;
    if (s_flags & WINNING_FLAGS_GP) {
        s_flags &= ~WINNING_FLAG_CEREMONY;
        s_flags |= WINNING_FLAG_CPU_CONTROL;
        camera_set_type(CAMERA_TYPE_PLAYER, 0);
    } else if (s_flags & WINNING_FLAG_VS) {
        s_flags |= WINNING_FLAG_CEREMONY;
        camera_set_type(CAMERA_TYPE_LIVE_TABLE, 0);
    } else {
        s_flags &= ~(WINNING_FLAG_CPU_CONTROL | WINNING_FLAG_CEREMONY);
        camera_set_type(CAMERA_TYPE_PLAYER, 0);
    }
    winning_result_init();
    bg_win_hide_ceremony();
    ADXT_Pause(g_sound_streams->adxt[0], 0);
    sasnd_queue_put(WINNING_SE_START_A);
    sasnd_queue_put(WINNING_SE_START_B);
}

/* The machines of the arcade sequences: the burners flare, no input until frame WINNING_FRAME_CARS_GO; in
 * frame 1 the racers' machines get CAR_FLAG_STARTED; at WINNING_FRAME_CARS_GO they are no longer held. */
static inline void winning_ac_cars_update(void) {
    Car* car;
    s16 i;

    car = s_cars;
    for (i = 0; i < s_car_num; i++, car++) {
        car->flags |= CAR_FLAG_BURNER_FLASH_LONG;
        if (s_frame <= WINNING_FRAME_CARS_GO) {
            car->input_accel = 0.0f;
            car->start_boost_charge = 0.0f;
        }
    }
}

/* Arcade sequences, first frame: sets CAR_FLAG_STARTED on the first s_racer_num machines (the racers). */
static inline void winning_ac_cars_mark(void) {
    Car* car;
    s16 i;

    car = s_cars;
    for (i = 0; i < s_racer_num; i++, car++) {
        car->flags |= CAR_FLAG_STARTED;
    }
}

/* Arcade sequences, frame WINNING_FRAME_CARS_GO: clears CAR_FLAG_HELD (the hold before the start, set at the
 * sequence start) on every machine, so they may accelerate, and starts the computer control of the race
 * (WINNING_FLAG_CPU_CONTROL). */
static inline void winning_ac_cars_go(void) {
    Car* car;
    s16 i;

    car = s_cars;
    for (i = 0; i < s_car_num; i++, car++) {
        car->flags &= ~CAR_FLAG_HELD;
    }
    s_flags |= WINNING_FLAG_CPU_CONTROL;
}

/* The switch from the race to the podium (after the race was freed): the crowd (unless files are still
 * loading), the podium camera, the fade-in, the podium and the studio with the city. */
static inline void winning_podium_start(BOOL with_crowd) {
    if (!load_is_loading() && with_crowd) {
        winning_crowd_create();
    }
    camera_set_type(CAMERA_TYPE_LIVE_TABLE, 0);
    fade_start(1, 15, s_tasks2);
    winning_ceremony_show();
    bg_win_hide_all_objects();
    bg_win_show_ceremony();
    bg_win_show_city();
    s_ceremony_visible = 1;
}

/* A fade-in over 30 frames that starts at frame `start` (0 before, 1 after). */
static inline f32 winning_fade_in(s32 start) {
    return winning_clamp(1.0f - (f32)(start + 30 - s_frame) / 30.0f, 0.0f, 1.0f);
}

/* Every frame of SMD_WIN_WINNING while a sequence runs: the timeline of the sequence by s_frame (the
 * machines, the fades, the switch from the race to the podium, the close-ups of the podium pilots, the music);
 * the winning run also draws the result board and, after its last camera shot, the board sprites and the
 * Diamond cup / Master class notices. */
/* @orig winning 0x000011DC */
void winning_run_update(void) {
    if (s_flags & WINNING_FLAGS_GP) {
        camera_set_kind(0, 2);
    } else {
        camera_set_kind(0, 2);
    }
    if (s_flags & WINNING_FLAGS_GP) {
        winning_result_draw();
    }
    if (s_flags & WINNING_FLAG_LEAVING) {
        return;
    }

    if (s_flags & WINNING_FLAG_AC_1ST) {
        winning_ac_cars_update();
        if (s_frame == 1) {
            winning_ac_cars_mark();
            s_skip_enabled = 1;
        }
        if (s_frame == WINNING_FRAME_CARS_GO) {
            winning_ac_cars_go();
        }
        if (s_frame == 1029) {
            fade_start(0, 12, s_tasks2);
        }
        if (s_frame == 1041) {
            winning_race_free();
            camera_set_type(CAMERA_TYPE_LIVE_TABLE, 0);
        }
        if (s_frame == 1044) {
            winning_podium_start(TRUE);
        }
        if (s_frame == 2280) {
            fade_start(0, 120, s_tasks2);
            g_sound_bgm_flags |= SOUND_SE_FADE_KEEP_0 | SOUND_SE_FADE_OUT | SOUND_BGM_FADE_OUT_1 | SOUND_BGM_FADE_OUT_0;
            sound_fade_start(SOUND_BGM_FADE_OUT_0 | SOUND_BGM_FADE_OUT_1, 120);
        }
        if (s_frame == 2400) {
            winning_leave();
        }
        if (s_frame == 1219) {
            s_closeup_active = 1;
        }
        if (s_frame == 1393) {
            s_closeup_racer = 1;
        }
        if (s_frame == 1586) {
            s_closeup_racer = 2;
        }
        if (s_frame == 1739) {
            s_closeup_active = 0;
        }
        if (s_frame == 2087) {
            s_closeup_active = 1;
            s_closeup_racer = 0;
        }
    } else if (s_flags & WINNING_FLAG_AC_END) {
        winning_ac_cars_update();
        if (s_frame == 1) {
            winning_ac_cars_mark();
        }
        if (s_frame == WINNING_FRAME_CARS_GO) {
            winning_ac_cars_go();
        }
        if (s_frame == 523) {
            s_skip_enabled = 1;
        }
        if (s_frame == 3292) {
            fade_start(0, 12, s_tasks2);
        }
        if (s_frame == 3304) {
            winning_race_free();
            camera_set_type(CAMERA_TYPE_LIVE_TABLE, 0);
        }
        if (s_frame == 3307) {
            winning_podium_start(TRUE);
        }
        if (s_frame == 4680) {
            bg_win_hide_spots();
        }
        if (s_frame == s_seq_frames[WINNING_SEQ_BOARD]) {
            winning_finish();
        }
        if (s_frame == 3662) {
            s_closeup_active = 1;
        }
        if (s_frame == 4011) {
            s_closeup_active = 0;
        }
    } else if (s_flags & WINNING_FLAGS_GP) {
        s_skip_enabled = 1;
        if (s_frame == 15) {
            fade_start(1, 244, s_tasks2);
        }
        if (s_frame == 3292) {
            fade_start(0, 12, s_tasks2);
        }
        if (s_frame == 3304 && !(s_flags & WINNING_FLAG_RANK_LOW)) {
            winning_race_free();
            camera_set_type(CAMERA_TYPE_LIVE_TABLE, 0);
        }
        if (s_frame == 3307) {
            if (s_flags & WINNING_FLAG_RANK_LOW) {
                /* no podium of the player: the last camera shot follows at once */
                winning_leave();
                return;
            }
            winning_podium_start(!(s_flags & WINNING_FLAG_RANK_LOW));
        }
        if (s_frame == 4680) {
            bg_win_hide_spots();
        }
        if (s_frame == s_seq_frames[WINNING_SEQ_BOARD]) {
            /* port: the original copies the main player's 0xA0-byte cup result at g_car_race_info + 0xF0 to the
             * stack and tests its byte 8 (g_car_race_info.main_player_rank), see winning_leave. */
            if (s_race_info->main_player_rank == 0 && s_parts_machine == 0 && !(s_flags & WINNING_FLAG_DEBUG_MENU)) {
                s_slow_fade = 1;
                winning_finish();
            } else {
                s_end_stage = WINNING_END_STAGE_BOARD;
            }
        }
        if (s_end_stage >= WINNING_END_STAGE_BOARD) {
            CameraState* state = camera_get_state();
            FontSprite sprite;
            f32 alpha;
            f32 scale;

            state->roll += 2;
            if (camera_state_is_pad_on() != 0) {
                camera_get_live_camera()->roll += 2;
            }
            alpha = winning_fade_in(s_seq_frames[WINNING_SEQ_BOARD]);
            if (s_frame >= s_seq_frames[WINNING_SEQ_NOTICE] && (s_diamond_cup_notice || s_master_class_notice)) {
                /* the board fades out for the notice */
                alpha = winning_clamp((f32)(s_seq_frames[WINNING_SEQ_NOTICE] + 30 - s_frame) / 30.0f, 0.0f, 1.0f);
            }
            s_board_scale = s_board_scale + 0.01 * (2.0f - s_board_scale);

            sprite = g_font_sprite_default;
            sprite.x = 320.0f;
            sprite.y = 240.0f;
            sprite.z = 20.0f;
            sprite.id = WINNING_BMP_BOARD;
            sprite.flags = WINNING_SPRITE_CENTERED;
            sprite.alpha = alpha;
            sprite_put(&sprite);

            /* the glow behind the board: grows to twice the size and shrinks back */
            sprite.id = WINNING_BMP_BOARD_GLOW;
            sprite.z = 10.0f;
            if (s_frame > s_seq_frames[WINNING_SEQ_BOARD] + 20) {
                scale = 2.0f * s_board_scale;
                sprite.scale_x = scale;
                sprite.scale_y = scale;
                if (scale > 2.0f) {
                    sprite.scale_y = winning_clamp(2.0f - (scale - 2.0f), 0.0f, 2.0f);
                }
            } else {
                sprite.scale_x = 0.0f;
                sprite.scale_y = 0.0f;
            }
            sprite.alpha = sprite.scale_y * 0.5f;
            sprite_put(&sprite);

            /* a second, orange glow in front: three times the size */
            sprite.z = 30.0f;
            sprite.id = WINNING_BMP_BOARD_GLOW;
            sprite.color = (GXColor){0xFF, 0xC8, 0x00, 0xFF};
            if (s_frame > s_seq_frames[WINNING_SEQ_BOARD] + 20) {
                scale = 3.0f * s_board_scale;
                sprite.scale_x = scale;
                sprite.scale_y = scale;
                if (scale > 3.0f) {
                    sprite.scale_y = winning_clamp(3.0f - (scale - 3.0f), 0.0f, 3.0f);
                }
            } else {
                sprite.scale_x = 0.0f;
                sprite.scale_y = 0.0f;
            }
            sprite.alpha = sprite.scale_y / 3.0f;
            sprite_put(&sprite);

            if (s_frame == s_seq_frames[WINNING_SEQ_BOARD] + 60) {
                ADXT_SetOutVol(g_sound_streams->adxt[1], 0);
                sasnd_send_command(3, (s32)0xA0100000u, 0x7F);
                sound_se_play(WINNING_SE_BOARD);
            }
        } else {
            s_board_scale = 0.0f;
        }

        if (s_frame == s_seq_frames[WINNING_SEQ_NOTICE] + 40 && (s_diamond_cup_notice || s_master_class_notice)) {
            sound_se_play(WINNING_SE_NOTICE);
        }
        if (s_frame >= s_seq_frames[WINNING_SEQ_NOTICE] && s_diamond_cup_notice) {
            u8 notice_active = g_game_unlock_notice.active;

            if (s_frame >= s_seq_frames[WINNING_SEQ_NOTICE_END]) {
                s_unlock_notice = 0;
            } else {
                s_diamond_notice_alpha = winning_fade_in(s_seq_frames[WINNING_SEQ_NOTICE]);
            }
            if (notice_active != 0) {
                /* the unlock notice of game.c is shown: fade out */
                s_diamond_notice_alpha = winning_clamp(s_diamond_notice_alpha - 0.04f, 0.0f, 1.0f);
            }
            winning_diamond_cup_notice_draw(s_diamond_notice_alpha);
        }
        if (s_frame >= s_seq_frames[WINNING_SEQ_NOTICE] && s_master_class_notice && !s_diamond_cup_notice) {
            u8 notice_active = g_game_unlock_notice.active;

            if (s_frame >= s_seq_frames[WINNING_SEQ_NOTICE_END]) {
                s_unlock_notice = 0;
            } else {
                s_master_notice_alpha = winning_fade_in(s_seq_frames[WINNING_SEQ_NOTICE]);
            }
            if (notice_active != 0) {
                s_master_notice_alpha = winning_clamp(s_master_notice_alpha - 0.04f, 0.0f, 1.0f);
            }
            winning_master_class_notice_draw(s_master_notice_alpha);
        }
        if (s_frame == s_seq_frames[WINNING_SEQ_END]) {
            s_end_stage = WINNING_END_STAGE_END;
            s_slow_fade = 1;
            winning_finish();
        }
        if (s_frame == 3517) {
            s_closeup_active = 1;
        }
        if (s_frame == 3866) {
            s_closeup_active = 0;
        }
    } else if (s_flags & WINNING_FLAG_VS) {
        bg_win_hide_all_objects();
        bg_win_show_ceremony();
        bg_win_show_city();
        winning_ceremony_show();
        s_ceremony_visible = 1;
    }
    if (s_frame < WINNING_FRAME_MAX) {
        s_frame++;
    }
}

/* SMD_WIN_WINNING start: the fade-in (the winning run starts black and fades in itself), the scene and the
 * sequence. */
/* @orig winning 0x00001D7C */
void winning_scene_init(void) {
    if (!(s_flags & WINNING_FLAGS_GP)) {
        fade_start(1, WINNING_FADE_FRAMES, s_tasks2);
    } else {
        fade_start(0, 0, s_tasks2);
    }
    winning_setup(s_tasks, s_tasks2);
    if (s_flags & WINNING_FLAG_RUN) {
        winning_run_start();
    }
}

/* SMD_WIN_WINNING every frame: the sequence; A or START of the first player ends it (when allowed and the
 * memory card is idle; winning_finish then keeps being called while it waits); A fast-forwards the unlock
 * notice of game.c. */
/* @orig winning 0x00001DF4 */
void winning_scene_update(void) {
    u16 pressed;

    if (s_flags & WINNING_FLAG_RUN) {
        winning_run_update();
    }
    pressed = g_pad_buttons[g_game_player_pads[0]].pressed;
    if ((((pressed & PAD_BUTTON_A) || (pressed & PAD_BUTTON_START)) && !memcard_get_busy() && s_skip_enabled) ||
        s_finish_pending) {
        winning_finish();
    }
    if (g_game_unlock_notice.active != 0 && (g_pad_buttons[g_game_player_pads[0]].pressed & PAD_BUTTON_A) &&
        g_game_unlock_notice.timer >= 15 && g_game_unlock_notice.timer <= 120) {
        g_game_unlock_notice.timer = 120;
    }
}

/* SMD_WIN_WINNING end. */
/* @orig winning 0x00001EE0 */
void winning_scene_exit(void) {
    winning_cleanup(s_tasks, s_tasks2);
    if (s_flags & WINNING_FLAG_RUN) {
        camera_state_debug_on();
    }
}

/* Builds the scene of SMD_WIN_WINNING on the two event lists: the sounds and effect models, the pilot models
 * (and the crowd), the light registry and the tasks of the module, the stage, the light direction, the two
 * music streams (the music of the module, paused), the cameras, the background and the race of the
 * sequence (not for the VS podium). */
/* @orig winning 0x00001F28 */
void winning_setup(EventList* list_a, EventList* list_b) {
    s_debug_unused = 0;
    s_debug_racer = 0;
    s_debug_row = 0;
    s_debug_clear_color = 0;
    s_parts_machine = 0;
    sound_open();
    game_load_efcmdl();
    s_list_a = list_a;
    s_list_b = list_b;
    winning_robs_create();
    if (!(s_flags & WINNING_FLAG_VS)) {
        winning_crowd_init();
    }
    s_light_work = alloc_malloc(g_main_heap, light_set_limits(32, 32, 64), s_file_name, 1607);
    event_set_list(list_a);
    event_add("WinningCalc", winning_calc_task, NULL, 5);
    event_set_list(list_b);
    light_init(s_light_work);
    event_add("LightMain", light_reset, s_light_work, 3);
    event_add("mot_light_calc", winning_light_calc_task, NULL, 5);
    event_add("WinningDisp", winning_disp_task, NULL, 10);
    event_add("mot_light_disp", winning_light_disp_task, NULL, 11);
    winning_stage_init();

    /* the light from above and behind: (0, 0, 200) turned by 45 degrees about y, then -45 about x */
    s_light_dir = (Vec){0.0f, 0.0f, 200.0f};
    s_light_dir_base = s_light_dir;
    s_light_rot_x = -0x2000;
    s_light_rot_y = 0x2000;
    mathutil_mtxA_from_identity();
    mathutil_mtxA_rotate_y(s_light_rot_y);
    mathutil_mtxA_rotate_x(s_light_rot_x);
    mathutil_mtxA_tf_point(&s_light_dir_base, &s_light_dir);
    avdisp_set_ambient(0.6f, 0.6f, 0.6f);

    if (g_sound_streams->adxt[0] == NULL) {
        g_sound_streams->adxt[0] = ADXT_Create(2, g_sound_streams->work[0], SOUND_ADXT_WORK_SIZE);
    }
    if (g_sound_streams->adxt[1] == NULL) {
        g_sound_streams->adxt[1] = ADXT_Create(2, g_sound_streams->work[1], SOUND_ADXT_WORK_SIZE);
    }
    ADXT_AttachAHX(g_sound_streams->adxt[1], g_sound_streams->ahx_work, sizeof(g_sound_streams->ahx_work));
    sound_bgm_play(g_sound_streams->adxt[0], WINNING_BGM);
    ADXT_Pause(g_sound_streams->adxt[0], 1);
    s_debug_bgm = 0;
    ADXT_SetOutVol(g_sound_streams->adxt[0], WINNING_STREAM_VOLUME);
    ADXT_SetOutVol(g_sound_streams->adxt[1], WINNING_STREAM_VOLUME);
    camera_set_wide_fov_mode(1);
    camera_create(list_a, list_b);
    if (!(s_flags & WINNING_FLAG_RUN)) {
        camera_set_type(CAMERA_TYPE_LIVE_TABLE, 0);
    }
    bg_pre_update();
    if (!(s_flags & WINNING_FLAG_VS)) {
        winning_race_init();
    }
}

/* Task "WinningCalc": the debug menu (SEL: ON), the pilot models, the stage and the race. */
/* @orig winning 0x00002228 */
void winning_calc_task(void* arg) {
    (void)arg;
    if (s_flags & WINNING_FLAG_SEL) {
        winning_debug_update();
    }
    winning_robs_update();
    winning_stage_update();
    if (s_race_active) {
        winning_race_update();
    }
}

/* Task "WinningDisp": the debug menu, the clear colour the debug menu chose (s_debug_clear_color: "BLACK",
 * "GRAY", "BLUE", "WHITE?"; red for other values), the race and the name plates of the VS podium. */
/* @orig winning 0x00002274 */
void winning_disp_task(void* arg) {
    GXColor color;

    (void)arg;
    if (s_flags & WINNING_FLAG_SEL) {
        winning_debug_draw();
    }
    switch (s_debug_clear_color) {
        case 0:
            color = (GXColor){0x00, 0x00, 0x00, 0xFF};
            break;
        case 1:
            color = (GXColor){0x40, 0x40, 0x40, 0xFF};
            break;
        case 2:
            color = (GXColor){0x40, 0x40, 0x88, 0xFF};
            break;
        case 3:
            color = (GXColor){0xAA, 0xAA, 0xAA, 0xFF};
            break;
        default:
            color = (GXColor){0xFF, 0x00, 0x00, 0xFF};
            break;
    }
    /* port: the console passes the colour by value (a copy on the stack) */
    screen_set_clear_color(&color);
    if (s_race_active) {
        winning_race_draw();
    }
    if (s_flags & WINNING_FLAG_VS) {
        winning_plates_draw();
    }
}

/* Frees the scene of winning_setup: the loads, the music streams, the sounds, the pilot models and the
 * crowd, the stage, the race, the light registry, the tasks of both lists, the effect models and the
 * cameras. */
/* @orig winning 0x0000236C */
void winning_cleanup(EventList* list_a, EventList* list_b) {
    load_cancel_all();
    ADXT_Stop(g_sound_streams->adxt[0]);
    ADXT_Stop(g_sound_streams->adxt[1]);
    sound_close();
    winning_robs_free();
    if (!(s_flags & WINNING_FLAG_VS)) {
        winning_crowd_free();
    }
    winning_stage_free();
    if (s_race_active) {
        winning_race_free();
    }
    if (s_light_work != NULL) {
        alloc_free(g_main_heap, s_light_work, s_file_name, 1768);
        s_light_work = NULL;
    }
    event_set_list(list_a);
    event_kill_all();
    event_set_list(list_b);
    event_kill_all();
    game_free_efcmdl();
    camera_destroy();
}

/* Creates pilot model `model` in s_robs[slot] for the racer on place `racer` (g_car_race_info entry; its
 * colour variant) with the model sets of `gma_mask` (a machine with variants: loaded from the disc for the
 * VS podium), plays the winning motion of the place, and adds its tasks ("RobExec", "set_winner_rank" and
 * "RobDispClip"). */
/* @orig winning 0x00002458 */
void winning_rob_create(s16 model, s16 slot, s16 racer, u32 gma_mask) {
    SelCar* rob;
    u32 color_mask;

    /* the colour variant's bit (a switch over 0..3 in the original) */
    color_mask = 0x80000000u >> winning_color_index(s_race_info->entries[racer].color_bit);
    s_robs[slot] = alloc_calloc(g_main_heap, sizeof(SelCar), s_file_name, 1817);
    rob = s_robs[slot];
    if (gma_mask == WINNING_GMA_VARIANT) {
        if (s_flags & WINNING_FLAG_VS) {
            rob_create_from_disc(rob, model, gma_mask, color_mask);
        } else {
            rob_create(rob, model, gma_mask, color_mask);
        }
    } else {
        rob_create(rob, model, gma_mask, color_mask);
    }
    rob_anim_set_by_name(rob, &rob->anim, s_win_motions[racer]);
    rob->flags |= SEL_CAR_FLAG_NO_UPDATE | SEL_CAR_FLAG_HIDDEN;
    rob->slot = (u8)racer;
    event_set_list(s_list_a);
    event_add("RobExec", rob_update, rob, 10);
    event_add("set_winner_rank", winning_rob_place_task, rob, 11);
    event_set_list(s_list_b);
    event_add("RobDispClip", rob_draw_clipped, rob, 10);
}

/* The model set, the accessories and the colour of a podium pilot (see WINNING_GMA_INDEX_*). */
/* @orig winning 0x00002620 */
void winning_rob_update_look(SelCar* rob) {
    s32 color;

    switch (rob->model) {
        case ROB_PILOT_DAI:
        case ROB_PILOT_SAN:
        case ROB_PILOT_GEN:
            if (s_closeup_active != 0 && rob->slot == s_closeup_racer) {
                rob->gma_index = WINNING_GMA_INDEX_MID;
            } else {
                rob->gma_index = WINNING_GMA_INDEX_LOW;
            }
            break;
        case ROB_PILOT_SHIO:
        case ROB_PILOT_GOMA:
            if (s_closeup_active != 0 && rob->slot == s_closeup_racer) {
                rob->gma_index = WINNING_GMA_INDEX_MID;
            } else {
                rob->gma_index = WINNING_GMA_INDEX_LOW;
            }
            break;
        default:
            if ((s_flags & WINNING_FLAG_CEREMONY) && !(s_flags & WINNING_FLAG_VS)) {
                if (s_closeup_active != 0 && rob->slot == s_closeup_racer) {
                    rob->gma_index = WINNING_GMA_INDEX_HIGH;
                } else {
                    rob->gma_index = WINNING_GMA_INDEX_MID;
                }
            } else {
                rob->gma_index = WINNING_GMA_INDEX_HIGH;
            }
            break;
    }
    if (s_ceremony_visible != 0) {
        rob->flags &= ~SEL_CAR_FLAG_NO_ACCESSORY;
    } else {
        rob->flags |= SEL_CAR_FLAG_NO_ACCESSORY;
    }
    /* the colour variant of the racer (a switch over 0..3 in the original) */
    color = winning_color_index(s_race_info->entries[rob->slot].color_bit);
    if (rob->color != color) {
        rob_set_color(rob, (u8)color);
    }
}

/* Task "set_winner_rank" of a podium pilot (argument: its SelCar): stands it on the podium place of its racer
 * (bg_win.c's "WINNER0n" points; places below the third: next to the third), for the VS podium on the
 * places of the number of players (and moves the "WINNER0n" objects with them); then its look. */
/* @orig winning 0x000027D4 */
void winning_rob_place_task(void* arg) {
    SelCar* rob = arg;
    BgWinWork* work = g_bg_work.work;

    switch (rob->slot) {
        case 0:
            rob->pos = work->points.winner[0];
            break;
        case 1:
            rob->pos = work->points.winner[1];
            break;
        case 2:
            rob->pos = work->points.winner[2];
            break;
        default:
            rob->pos = work->points.winner[2];
            rob->pos.x -= 1.0f;
            rob->pos.y -= 0.5f;
            break;
    }
    if (s_flags & WINNING_FLAG_VS) {
        switch (s_race_info->vs_players) {
            case 4:
                switch (rob->slot) {
                    case 0:
                        rob->pos.x = 1.0f + work->points.winner[0].x;
                        rob->pos.y = 0.5f + work->points.winner[0].y;
                        rob->pos.z = 1.5f + work->points.winner[0].z;
                        break;
                    case 1:
                        rob->pos.x = 1.0f + work->points.winner[1].x;
                        rob->pos.y = 0.5f + work->points.winner[1].y;
                        rob->pos.z = 1.5f + work->points.winner[1].z;
                        break;
                    case 2:
                        rob->pos.x = 1.0f + work->points.winner[2].x;
                        rob->pos.y = 0.5f + work->points.winner[2].y;
                        rob->pos.z = 1.5f + work->points.winner[2].z;
                        break;
                    default:
                        rob->pos.x = -0.9f + work->points.winner[2].x;
                        rob->pos.y = work->points.winner[2].y;
                        rob->pos.z = 1.5f + work->points.winner[2].z;
                        break;
                }
                break;
            case 3:
                rob->pos.z += 1.5f;
                break;
            case 2:
                switch (rob->slot) {
                    case 0:
                        rob->pos.x = 1.0f + work->points.winner[0].x;
                        rob->pos.y = work->points.winner[0].y;
                        rob->pos.z = 1.5f + work->points.winner[0].z;
                        break;
                    case 1:
                        rob->pos.x = 1.0f + work->points.winner[2].x;
                        rob->pos.y = work->points.winner[2].y;
                        rob->pos.z = 1.5f + work->points.winner[2].z;
                        break;
                }
                /* the third place stays empty: its object goes to the origin */
                work->winner_obj[2]->pos = (Vec){0.0f, 0.0f, 0.0f};
                break;
        }
        work->winner_obj[rob->slot]->pos = rob->pos;
    }
    rob->scale = 1.0f;
    winning_rob_update_look(rob);
    if (rob->model == 1) {
        rob->flags |= SEL_CAR_FLAG_NO_ACCESSORY;
    }
}

/* Creates the pilot models of the racers on the podium (s_racer_num): a machine with variants also gets its
 * one or two variant models (in the slots after the racers); counts the racers of ROB_PILOT_SPADE. */
/* @orig winning 0x00002AE4 */
void winning_robs_create(void) {
    CarRaceInfoEntry* entries;
    CarRaceInfoEntry* entry;
    s16 i;
    s16 extra;

    s_ceremony_visible = 1;
    entries = s_race_info->entries;
    s_closeup_active = 1;
    s_robs_created = 1;
    s_spade_count = 0;
    for (i = 0; i < WINNING_ROB_NUM; i++) {
        s_robs[i] = NULL;
    }
    entry = entries;
    for (i = 0; i < s_racer_num; i++, entry++) {
        if ((s16)winning_entry_machine(entry, entry->pilot) == ROB_PILOT_SPADE) {
            s_spade_count++;
        }
    }
    entry = entries;
    for (i = 0; i < s_racer_num; i++, entry++) {
        u8 model = winning_entry_machine(entry, entry->pilot);

        switch ((s16)sel_machine_get_kind(model)) {
            case 0:
                winning_rob_create(model, i, i, WINNING_GMA_RACER);
                break;
            case 1:
                extra = (s16)(s_racer_num + i * 2);
                winning_rob_create(model, i, i, WINNING_GMA_VARIANT);
                winning_rob_create((s16)sel_machine_get_variant(model, 0), extra, i, WINNING_GMA_VARIANT);
                break;
            case 2:
                extra = (s16)(s_racer_num + i * 2);
                winning_rob_create(model, i, i, WINNING_GMA_VARIANT);
                winning_rob_create((s16)sel_machine_get_variant(model, 0), extra, i, WINNING_GMA_VARIANT);
                winning_rob_create((s16)sel_machine_get_variant(model, 1), (s16)(extra + 1), i, WINNING_GMA_VARIANT);
                break;
        }
    }
}

/* Every frame (WinningCalc): nothing. */
/* @orig winning 0x00002CEC */
void winning_robs_update(void) {}

/* Frees the pilot models of the podium. */
/* @orig winning 0x00002CF0 */
void winning_robs_free(void) {
    s32 i;

    for (i = 0; i < WINNING_ROB_NUM; i++) {
        if (s_robs[i] != NULL) {
            rob_free(s_robs[i]);
            alloc_free(g_main_heap, s_robs[i], s_file_name, 2255);
            s_robs[i] = NULL;
        }
    }
}

/* The VS podium: the plate with the player's number ("1P".."4P", efcmdl models) over each pilot (bone 1 of
 * its model). */
/* @orig winning 0x00002D74 */
void winning_plates_draw(void) {
    /* the efcmdl models of the plates by player */
    s16 player_models[4] = {0, 3, 4, 6};
    /* turned into view space by every car_marker_draw_plate (the original reuses it too) */
    Vec up = {0.0f, 1.0f, 0.0f};
    Mtx mtx;
    f32 tan_half_fovy;
    SelCar** rob;
    s16 i;

    tan_half_fovy = prog_get_tan_half_fovy();
    rob = s_robs;
    for (i = 0; i < s_racer_num; i++, rob++) {
        MotBone* bones = (*rob)->anim.motion->bones;

        mathutil_mtxA_from_translate(&(*rob)->pos);
        mathutil_mtxA_mult_right(bones[1].mtx);
        mathutil_mtxA_to_mtx(mtx);
        car_marker_draw_plate(mtx, &up, NULL, tan_half_fovy,
                              g_efcmdl_gma->models[player_models[s_race_info->racer_at_rank[i]]].model, 0, 0, 1);
    }
}

/* Prepares the crowd (not for the VS podium): the room left for it (26 pilots less what the machines of
 * the podium racers take: machines 0x10 2, 0x13 3, 0x1E 1, 0x22 6 for the champion / 3, 0x28 1) and
 * starts loading the "_500" model sets of the racers that join it. */
/* @orig winning 0x00002E8C */
void winning_crowd_init(void) {
    CarRaceInfoEntry* entries;
    CarRaceInfoEntry* entry;
    u8 taken;
    s16 i;

    s_crowd_slot = 0;
    entries = s_race_info->entries;
    s_crowd_count = 0;
    s_crowd_has_variants = 0;
    for (i = 0; i < WINNING_CROWD_NUM; i++) {
        s_crowd[i] = NULL;
    }
    /* Count the crowd places the machines of the podium racers take. */
    taken = 0;
    entry = entries;
    for (i = 0; i < s_racer_num; i++, entry++) {
        switch (entry->machine) {
            case 0x10:
                taken += 2;
                break;
            case 0x13:
                taken += 3;
                break;
            case 0x1E:
                taken += 1;
                break;
            case 0x22:
                if (i == 0) {
                    taken += 6;
                } else {
                    taken += 3;
                }
                break;
            case 0x28:
                taken += 1;
                break;
        }
    }
    s_crowd_racer_num = (s16)(26 - taken);
    /* Preload the model sets of the racers that join the crowd (the entries after the podium racers). */
    for (i = 0; i < s_crowd_racer_num; i++) {
        u8 model;

        entry = &entries[i + s_racer_num];
        model = winning_entry_machine(entry, entry->machine);
        switch ((s16)sel_machine_get_kind(model)) {
            case 0:
                rob_preload_files((s16)model, WINNING_GMA_CROWD, 0x80000000u);
                break;
            case 1:
                rob_preload_files((s16)model, WINNING_GMA_CROWD, 0x80000000u);
                rob_preload_files((s16)sel_machine_get_variant(model, 0), WINNING_GMA_CROWD, 0x80000000u);
                break;
            case 2:
                s_crowd_has_variants = 1;
                rob_preload_files((s16)model, WINNING_GMA_CROWD, 0x80000000u);
                rob_preload_files((s16)sel_machine_get_variant(model, 0), WINNING_GMA_CROWD, 0x80000000u);
                rob_preload_files((s16)sel_machine_get_variant(model, 1), WINNING_GMA_CROWD, 0x80000000u);
                break;
        }
    }
}

/* Creates the pilot models of the crowd (the racers after the podium, see winning_crowd_init). */
/* @orig winning 0x000030E8 */
void winning_crowd_create(void) {
    CarRaceInfoEntry* entries = s_race_info->entries;
    s32 i;

    for (i = 0; i < s_crowd_racer_num; i++) {
        CarRaceInfoEntry* entry = &entries[i + s_racer_num];

        winning_crowd_rob_create((s16)winning_entry_machine(entry, entry->machine));
    }
}

/* Task "set_other_rob_pos" of a crowd pilot (argument: its SelCar): its place in the rows behind the podium
 * by its slot (8, 9, 9 and the rest), relative to bg_win.c's "GALDISP" point. */
/* @orig winning 0x00003174 */
void winning_crowd_place_task(void* arg) {
    SelCar* rob = arg;
    BgWinWork* work = g_bg_work.work;
    s16 slot = rob->slot;

    if (slot < 8) {
        rob->pos.x = -1.5f + 0.5f * (f32)slot;
        rob->pos.y = 0.0f;
        rob->pos.z = 0.0f;
    } else if (slot < 17) {
        rob->pos.x = -2.25f + 0.5f * (f32)(slot - 8);
        rob->pos.y = 0.0f;
        rob->pos.z = 0.5f;
    } else if (slot < 26) {
        rob->pos.x = -2.0f + 0.5f * (f32)(slot - 17);
        rob->pos.y = 0.0f;
        rob->pos.z = 1.0f;
    } else {
        rob->pos.x = -2.25f + 0.5f * (f32)(slot - 26);
        rob->pos.y = 0.2f;
        rob->pos.z = 1.5f;
    }
    if (rob->model == ROB_PILOT_DAI || rob->model == ROB_PILOT_SAN || rob->model == ROB_PILOT_GEN) {
        rob->pos.x = -2.2f;
        rob->pos.y = 0.0f;
        rob->pos.z = -0.2f;
    }
    if (slot == 26 && !s_crowd_has_variants) {
        rob->pos.x = -2.0f;
        rob->pos.y = 0.0f;
        rob->pos.z = 0.0f;
    }
    mathutil_mtxA_from_translate(&work->points.gal_disp);
    mathutil_mtxA_tf_point(&rob->pos, &rob->pos);
    rob->scale = 1.0f;
}

/* One crowd pilot: model `model` (its "_500" model set, colour 0) waiting ("WIN_WAIT") in slot s_crowd_slot,
 * with its tasks ("RobExec", "set_other_rob_pos", "RobDispClip"). */
static inline void winning_crowd_rob_add(s16 model) {
    SelCar* rob;

    s_crowd[s_crowd_count] = alloc_calloc(g_main_heap, sizeof(SelCar), s_file_name, 2451);
    rob = s_crowd[s_crowd_count];
    rob_create_from_disc(rob, model, WINNING_GMA_CROWD, 0x80000000u);
    rob_anim_set_by_name(rob, &rob->anim, "WIN_WAIT");
    rob->flags |= SEL_CAR_FLAG_NO_UPDATE | SEL_CAR_FLAG_HIDDEN;
    rob->slot = (u8)s_crowd_slot;
    event_set_list(s_list_a);
    event_add("RobExec", rob_update, rob, 10);
    event_add("set_other_rob_pos", winning_crowd_place_task, rob, 11);
    event_set_list(s_list_b);
    event_add("RobDispClip", rob_draw_clipped, rob, 10);
    s_crowd_count++;
}

/* Creates the crowd pilot of machine `model`, with its variant models (sel_machine_get_kind); the next one
 * takes the next slot (not after a machine with two variants: the original keeps the slot). */
/* @orig winning 0x00003368 */
void winning_crowd_rob_create(s16 model) {
    switch ((s16)sel_machine_get_kind(model)) {
        case 2:
            winning_crowd_rob_add(model);
            winning_crowd_rob_add((s16)sel_machine_get_variant(model, 0));
            winning_crowd_rob_add((s16)sel_machine_get_variant(model, 1));
            break;
        case 1:
            winning_crowd_rob_add(model);
            winning_crowd_rob_add((s16)sel_machine_get_variant(model, 0));
            s_crowd_slot++;
            break;
        case 0:
            winning_crowd_rob_add(model);
            s_crowd_slot++;
            break;
    }
}

/* Frees the crowd (and cancels the loads still running). */
/* @orig winning 0x000038FC */
void winning_crowd_free(void) {
    s16 i;

    load_cancel_all();
    for (i = 0; i < WINNING_CROWD_NUM; i++) {
        if (s_crowd[i] != NULL) {
            rob_free(s_crowd[i]);
            alloc_free(g_main_heap, s_crowd[i], s_file_name, 2522);
            s_crowd[i] = NULL;
        }
    }
}

/* Shows the podium: WINNING_FLAG_CEREMONY, and every pilot model (podium and crowd) is drawn and updated. */
/* @orig winning 0x0000398C */
void winning_ceremony_show(void) {
    s16 i;

    s_flags |= WINNING_FLAG_CEREMONY;
    for (i = 0; i < WINNING_ROB_NUM; i++) {
        if (s_robs[i] != NULL) {
            s_robs[i]->flags &= ~(SEL_CAR_FLAG_NO_UPDATE | SEL_CAR_FLAG_HIDDEN);
        }
    }
    for (i = 0; i < WINNING_CROWD_NUM; i++) {
        if (s_crowd[i] != NULL) {
            s_crowd[i]->flags &= ~(SEL_CAR_FLAG_NO_UPDATE | SEL_CAR_FLAG_HIDDEN);
        }
    }
}

/* port: the console adds these void(void) functions as tasks directly (the task argument goes unused);
 * natively they get wrappers of the EventFunc type. */
#define WINNING_TASK_WRAPPER(name, func) \
    static void name(void* arg) {        \
        (void)arg;                       \
        func();                          \
    }
WINNING_TASK_WRAPPER(winning_stage_calc_task, stage_update)
WINNING_TASK_WRAPPER(winning_bg_calc_task, bg_update)
WINNING_TASK_WRAPPER(winning_fog_main_task, screen_fog_set)
WINNING_TASK_WRAPPER(winning_fog_off_task, screen_fog_off)
WINNING_TASK_WRAPPER(winning_stage_disp_task, stage_draw_mesh_objects)
WINNING_TASK_WRAPPER(winning_bg_disp_task, bg_draw)
WINNING_TASK_WRAPPER(winning_burner_task, burner_update_all)
WINNING_TASK_WRAPPER(winning_burner_disp_task, burner_draw_all)

/* The stage of the module (course WINNING_STAGE: the "winning" background) and its tasks. */
#define WINNING_STAGE 50

/* Part of winning_setup: adds the stage and background calculation tasks to the first list and the fog and display
 * tasks to the second, turns the fog off and loads the stage WINNING_STAGE. */
/* @orig winning 0x00003A14 */
void winning_stage_init(void) {
    /* First list: the stage and background calculation tasks. */
    event_set_list(s_list_a);
    event_add("StageCalc", winning_stage_calc_task, NULL, 21);
    event_add("BackGroundCalc", winning_bg_calc_task, NULL, 23);
    /* Set the fog and display tasks on the second list. */
    event_set_list(s_list_b);
    event_add("FogMain", winning_fog_main_task, NULL, 4);
    event_add("FogOff", winning_fog_off_task, NULL, 29);
    event_add("StageDisp", winning_stage_disp_task, NULL, 7);
    event_add("BackGroundDisp", winning_bg_disp_task, NULL, 10);
    screen_fog_off();
    stage_load(WINNING_STAGE);
}

/* Every frame (WinningCalc): nothing. */
/* @orig winning 0x00003AFC */
void winning_stage_update(void) {}

/* Frees the stage of the winning scene and turns the fog off (winning_cleanup). */
/* @orig winning 0x00003B00 */
void winning_stage_free(void) {
    stage_free();
    screen_fog_off();
}

/* The race of the sequence on its own task lists: the burners, the effects, race settings without a goal,
 * the machines of the first s_car_num places (a place below the third: only the player's) in their colours
 * (a custom machine of parts: its parts; the champion's own machine shows the Diamond cup / Master class
 * notices that progress.c holds), placed on the grid (from the debug menu without a sequence: at speed
 * 1000), the computer control; each machine follows the leader (cpu_script_follow modes 0x22..0x24 with
 * its offset) with the arcade machine parameters. */
/* @orig winning 0x00003B24 */
void winning_race_init(void) {
    CarModelParams params[3];
    CarParam param;
    CarRaceInfo* info;
    CarRaceInfoEntry* entry;
    CarModelParams* p;
    Car* car;
    s16 i;

    info = s_race_info;
    s_race_active = 1;
    /* port: the console allocates 0x173C bytes, EVENT_LIST_SIZE(0x80) with the console layout. */
    s_race_tasks = alloc_malloc(g_main_heap, (u32)EVENT_LIST_SIZE(WINNING_TASK_NUM), s_file_name, 2638);
    s_race_tasks2 = alloc_malloc(g_main_heap, (u32)EVENT_LIST_SIZE(WINNING_TASK_NUM), s_file_name, 2639);
    event_init(s_race_tasks, WINNING_TASK_NUM);
    event_init(s_race_tasks2, WINNING_TASK_NUM);
    burner_init();
    event_set_list(s_race_tasks);
    event_add("Burner", winning_burner_task, NULL, 10);
    event_set_list(s_race_tasks2);
    event_add("BurnerDisp", winning_burner_disp_task, NULL, 21);
    effect_init();
    /* port: 0x14B8 bytes on the console */
    s_race_settings = alloc_calloc(g_main_heap, sizeof(GameSettings), s_file_name, 2662);
    s_race_settings->flags |= GAME_SETTINGS_FLAG_CAR_UPDATE | GAME_SETTINGS_FLAG_RESTORE |
                              GAME_SETTINGS_FLAG_RACE_RUNNING | GAME_SETTINGS_FLAG_NO_GOAL;

    entry = info->entries;
    p = params;
    for (i = 0; i < s_car_num; i++, entry++, p++) {
        CarRaceInfoEntry* racer_entry;
        CustomMachine* custom;
        s16 racer;

        car_model_params_init((s8)entry->machine, p);
        if (s_flags & WINNING_FLAG_RANK_LOW) {
            racer = info->main_player_rank;
        } else {
            racer = i;
        }
        p->player = i;
        racer_entry = &info->entries[racer];
        p->machine = racer_entry->machine;
        p->color_mask = racer_entry->color_bit;
        /* the colour variant's model bit (a switch over 0..3 in the original) */
        p->color_mask = (u8)(0x10 << winning_color_index(p->color_mask));
        p->gma_mask = 2;
        if (p->machine >= SEL_MACHINE_NUM && (custom = racer_entry->custom) != NULL &&
            (custom->flags & CUSTOM_MACHINE_FLAG_VALID)) {
            mem_set_fast(&p->parts, 0, sizeof(*p) - offsetof(CarModelParams, parts));
            if (custom->flags & CUSTOM_MACHINE_FLAG_PARTS) {
                s_parts_machine = 1;
                if (racer == 0) {
                    if (progress_has_diamond_cup_notice()) {
                        s_diamond_cup_notice = 1;
                        s_unlock_notice = 1;
                        progress_clear_diamond_cup_notice();
                    }
                    if (progress_has_master_class_notice()) {
                        s_master_class_notice = 1;
                        s_unlock_notice = 1;
                        progress_clear_master_class_notice();
                    }
                }
                p->flags |= CAR_MODEL_PARAMS_FLAG_PARTS;
                p->parts.parts[0] = custom->parts[0].part_id;
                p->parts.parts[1] = custom->parts[1].part_id;
                p->parts.parts[2] = custom->parts[2].part_id;
            } else {
                p->machine = custom->base_machine;
            }
            p->parts.variant_mask = p->gma_mask;
        }
    }

    car_set_player(0, -1, 0);
    s_cars = cars_create(s_race_tasks, s_race_tasks2, params, (u32)s_car_num);
    car_models_create(s_race_tasks, s_race_tasks2, params, (u32)s_car_num, 1);
    car_events_init(s_race_settings, s_race_tasks, NULL);
    if (!(s_flags & WINNING_FLAG_RUN)) {
        car_grid_place_all_speed(1000.0f);
    } else if (s_flags & WINNING_FLAGS_GP) {
        car_grid_place_all_speed(0.0f);
    } else {
        car_grid_place_all_speed(0.0f);
        car_release_all();
    }
    enemy_ctrl_init(car_get(0));
    event_set_list(s_race_tasks);
    event_add("EnemyTotalControlMain", enemy_ctrl_update, car_get(0), 2);
    event_set_disabled_levels(0);
    cars_cpu_reset();
    if (s_flags & WINNING_FLAG_CPU_CONTROL) {
        enemy_ctrl_set_active(1);
    }

    car = s_cars;
    for (i = 0; i < s_car_num; i++, car++) {
        CarCpu* cpu = car->cpu;
        SelMachineModel* model = car_model_get((s8)i);

        model->model_slot = 1;
        if (!(s_flags & WINNING_FLAGS_GP)) {
            cpu->accel = 0.0f;
        }
        model->flags |= SEL_MACHINE_MODEL_FLAG_NO_POST_ADD;
        cpu->flags |= CAR_CPU_FLAG_SCRIPT_FOLLOW;
        switch (i) {
            case 0:
                cpu->mode = 0x22;
                car->pos.x = 0.0f;
                car->pos.z = 1.0f;
                car->momentum.x = 0.0f;
                car->momentum.y = 0.0f;
                car->momentum.z = 0.0f;
                break;
            case 1:
                cpu->mode = 0x23;
                car->pos.x = 4.0f;
                car->pos.z = 5.0f;
                car->momentum.x = 0.0f;
                car->momentum.y = 0.0f;
                car->momentum.z = 0.0f;
                break;
            case 2:
                cpu->mode = 0x24;
                car->pos.x = -4.0f;
                car->pos.z = 5.0f;
                car->momentum.x = 0.0f;
                car->momentum.y = 0.0f;
                car->momentum.z = 0.0f;
                break;
        }
        mem_copy_fast(&param, &g_sel_machine_params[WINNING_AC_MACHINE_PARAM], sizeof(param));
        coli_car_set_param(car, &param);
        car->grip_limit = 200.0f;
    }
}

/* Every frame (WinningCalc, while the race runs): the computer control runs while WINNING_FLAG_CPU_CONTROL. */
/* @orig winning 0x0000401C */
void winning_race_update(void) {
    if (s_flags & WINNING_FLAG_CPU_CONTROL) {
        enemy_ctrl_set_active(1);
    } else {
        enemy_ctrl_set_active(0);
    }
}

/* Every frame (WinningDisp, while the race runs): nothing. */
/* @orig winning 0x0000405C */
void winning_race_draw(void) {}

/* Frees the race of the sequence (the machines, burners, effects, computer control, its settings and task
 * lists). */
/* @orig winning 0x00004060 */
void winning_race_free(void) {
    cars_destroy();
    burner_exit();
    effect_free();
    enemy_ctrl_free();
    enemy_ctrl_set_active(0);
    alloc_free(g_main_heap, s_race_settings, s_file_name, 2849);
    event_set_list(s_race_tasks);
    event_kill_all();
    event_set_list(s_race_tasks2);
    event_kill_all();
    alloc_free(g_main_heap, s_race_tasks, s_file_name, 2854);
    alloc_free(g_main_heap, s_race_tasks2, s_file_name, 2855);
    s_race_active = 0;
}

/* The debug menu of WINNING_FLAG_SEL (every frame, WinningCalc): up/down chooses the row (the racers, then
 * "background", "perspective" and "BGM"); left/right (not while Y is held) changes the clear colour, the
 * field of view of the menu camera (30..55) or the music. */
/* @orig winning 0x00004124 */
void winning_debug_update(void) {
    CameraState* state = camera_get_state();
    s32 row_num;
    s32 row;
    s32 dir;

    if (g_pad_buttons_all.repeat & PAD_BUTTON_UP) {
        dir = -1;
    } else if (g_pad_buttons_all.repeat & PAD_BUTTON_DOWN) {
        dir = 1;
    } else {
        dir = 0;
    }
    /* The rows wrap over the racers plus three option rows; s_debug_racer is the row clamped to a racer. */
    row_num = s_racer_num + 3;
    row = (s_debug_row + (dir + row_num)) % row_num;
    s_debug_row = row;
    if (row < 0) {
        row = 0;
    } else if (row > s_racer_num - 1) {
        row = s_racer_num - 1;
    }
    s_debug_racer = row;

    if (g_pad_buttons_all.held & PAD_BUTTON_Y) {
        dir = 0;
    } else if (g_pad_buttons_all.repeat & PAD_BUTTON_LEFT) {
        dir = -1;
    } else if (g_pad_buttons_all.repeat & PAD_BUTTON_RIGHT) {
        dir = 1;
    } else {
        dir = 0;
    }
    if (dir == 0) {
        return;
    }
    switch (s_debug_row - s_racer_num) {
        case 0:
            /* Clear colour cycles through the four values. */
            s_debug_clear_color = (s_debug_clear_color + (dir + 4)) % 4;
            break;
        case 1:
            /* Field of view moves by one degree, clamped to 30..55. */
            state->fovy = state->fovy + (f32)dir;
            if (state->fovy > 55.0f) {
                state->fovy = 55.0f;
            }
            if (state->fovy < 30.0f) {
                state->fovy = 30.0f;
            }
            break;
        case 2:
            /* Music cycles through the three winning BGMs. */
            s_debug_bgm += (s16)dir;
            switch (s_debug_bgm % 3) {
                case 0:
                    sound_bgm_play(g_sound_streams->adxt[0], WINNING_BGM_AC);
                    break;
                case 1:
                    sound_bgm_play(g_sound_streams->adxt[0], WINNING_BGM);
                    break;
                default:
                    sound_bgm_play(g_sound_streams->adxt[0], WINNING_BGM_AC_END);
                    break;
            }
            break;
    }
}

/* Text of the WINNING_FLAG_SEL debug menu (every frame, WinningDisp; Japanese texts): one row per podium racer (its
 * place, pilot and machine), then the clear colour ("背景"), the field of view of the menu camera ("パース") and the
 * music; the row of the cursor in green. */
/* @orig winning 0x0000435C */
void winning_debug_draw(void) {
    /* green (the cursor), gray (unused), white */
    GXColor colors[3] = {{0x00, 0xFF, 0x00, 0xFF}, {0x80, 0x80, 0x80, 0xFF}, {0xFF, 0xFF, 0xFF, 0xFF}};
    CameraState* state = camera_get_state();
    char name[40];
    s32 i;

    (void)s_debug_racer;  /* port: never read by the game; silences -Wunused-but-set-global */
    (void)s_debug_unused; /* port: never read by the game; silences -Wunused-but-set-global */
    (void)s_robs_created; /* port: never read by the game; silences -Wunused-but-set-global */
    font_print_reset();
    font_print_set_z(2.0f);
    font_print_set_scale(0.5f, 0.5f);
    font_print_set_shadow();
    font_print_set_pos(10.0f, 40.0f);
    for (i = 0; i < s_racer_num + 3; i++) {
        if (i == s_debug_row) {
            font_print_set_color(colors[0]);
        } else {
            font_print_set_color(colors[2]);
        }
        if (i < s_racer_num) {
            SelCar* car = s_robs[i];
            const char* pilot_name = g_pilot_short_names[sel_machine_get_model((s16)car->model)];

            car_get_display_name(sel_find_machine_by_model(car->model), CAR_LANGUAGE_JAPANESE, name);
            font_printf("%1d\x88\xCA : %s(%s) \n" /* %1d位 : %s(%s) */, i + 1, pilot_name, name);
            continue;
        }
        switch (i - s_racer_num) {
            case 0:
                font_printf(
                    "\x94w\x8Ci \x81"
                    "F %s \n" /* 背景 ： %s */,
                    s_debug_clear_color_names[s_debug_clear_color]);
                break;
            case 1:
                font_printf("\x83p\x81[\x83X: %5.2f\n" /* パース: %5.2f */, state->fovy);
                break;
            case 2:
                switch (s_debug_bgm % 3) {
                    case 0:
                        font_print(
                            "BGM: \x81\xF4\x95\\\x8F\xB2"
                            "AC" /* BGM: ♪表彰AC */);
                        break;
                    case 1:
                        font_print(
                            "BGM: \x81\xF4\x95\\\x8F\xB2"
                            "GC \x83"
                            "E\x83"
                            "C\x83j\x83\x93\x83O\x83\x89\x83\x93"
                            /* BGM: ♪表彰GC ウイニングラン */);
                        break;
                    default:
                        font_print(
                            "BGM: \x81\xF4\x83t\x83@\x83\x8B\x83R\x83\x93\x82\xCC\x83"
                            "e\x81[\x83}\x81iAC\x83G\x83\x93\x83"
                            "f\x83"
                            "B\x83\x93\x83O\x81j" /* BGM: ♪ファルコンのテーマ（ACエンディング） */);
                        break;
                }
                break;
            default:
                font_printf("DUMMY\n");
                break;
        }
    }
}

/* The result board starts with the first race (s_result_race). */
/* @orig winning 0x00004568 */
void winning_result_init(void) { s_result_race = 0; }

/* The result board of the winning run (every frame of a GameCube winning run, winning_run_update): from frame 300
 * to 600 the title (the cup emblem with its glow, "F-ZERO GRAND PRIX", the cup and the class in a window, fading in
 * and out over 60 frames); from each frame of s_result_race_frames for 400 frames the player's results of a race
 * (the venue and course name, rank, time, best lap, top speed, points and machines destroyed), at last of the whole
 * cup (rank, points, machines destroyed, the cup emblem): the lines slide in from the right and leave to the left
 * 60 frames before the end. */
/* @orig winning 0x00004578 */
void winning_result_draw(void) {
    static const GXColor label_color = {0x00, 0xFF, 0xFF, 0xFF};
    static const GXColor value_color = {0xFF, 0xFF, 0xFF, 0xFF};
    GameSettings settings;
    FontSprite sprite;
    WinningResultLine* line;
    const GameRacerResult* result;
    u32 id;
    u8 cup;
    f32 alpha;
    s16 start;
    s16 end;
    s16 leave;
    s16 line_num;
    s32 frame_width;
    s16 i;

    if (!(s_flags & WINNING_FLAGS_GP)) {
        return;
    }
    if (s_flags & WINNING_FLAG_DEBUG_MENU) {
        cup = 1;
    } else {
        game_get_settings(&settings);
        cup = settings.cup;
    }

    if (s_frame >= WINNING_TITLE_START && s_frame < WINNING_TITLE_END) {
        if ((f32)s_frame > 540.0f) {
            alpha = winning_clamp(1.0f - ((f32)s_frame - 540.0f) / 60.0f, 0.0f, 1.0f);
        } else {
            alpha = winning_clamp((f32)(s_frame - WINNING_TITLE_START) / 60.0f, 0.0f, 1.0f);
        }
        id = winning_cup_emblem(cup);
        sprite_push_wide();
        sprite_set_wide_center(320);
        sprite = g_font_sprite_default;
        sprite.id = id;
        sprite.x = 320.0f;
        sprite.y = 234.0f;
        sprite.z = 11.0f;
        sprite.flags = WINNING_SPRITE_CENTERED;
        sprite.alpha = alpha;
        sprite_put(&sprite);
        sel_disp_cup_glow_ex(cup, (s32)sprite.x, (s32)sprite.y, 10, 1.0f, alpha);
        sprite_pop_wide();

        font_print_reset();
        font_print_set_font(WINNING_FONT);
        font_print_add_flags(FONT_PRINT_FLAG_KERN | FONT_PRINT_FLAG_SHADOW);
        font_print_set_align(FONT_ALIGN_CENTER);
        font_print_set_space_scale(0.5f);
        font_print_set_scale(1.5f, 1.5f);
        font_print_set_pos(320.0f, 142.0f);
        font_print_set_alpha(alpha);
        font_print("F-ZERO GRAND PRIX\n");
        font_print_set_pos(320.0f, 296.0f);
        font_print_set_scale(1.5f, 1.5f);
        font_printf("%s\n", s_cup_names[g_language][cup]);
        font_print_set_pos(320.0f, 324.0f);
        font_print_set_scale(0.8f, 0.8f);
        font_printf("%s", s_class_names[g_language][s_class]);

        sprite = g_font_sprite_default;
        sprite.x = 320.0f;
        sprite.y = 240.0f;
        sprite.z = 20.0f;
        sprite.flags = WINNING_SPRITE_CENTERED;
        sprite.id = WINNING_BMP_FRAME;
        sprite.alpha = alpha;
        sprite_put_frame_tiled(&sprite, 18, 45, 940, 234);
    }

    font_print_reset();
    font_print_set_space_scale(0.5f);
    for (i = 0; i < WINNING_RESULT_RACE_NUM; i++) {
        if (s_frame == s_result_race_frames[i]) {
            s_result_race = i;
        }
    }
    start = s_result_race_frames[s_result_race];
    if (start > s_frame || s_frame >= start + WINNING_RESULT_FRAMES) {
        return;
    }
    end = (s16)(start + WINNING_RESULT_FRAMES);
    leave = (s16)((f32)end - 60.0f);
    line_num = WINNING_RESULT_LINE_NUM;
    if (s_result_race == WINNING_RESULT_CUP) {
        line_num = WINNING_RESULT_CUP_LINE_NUM;
    }

    /* port: on the console the main player's cup result lies at g_car_race_info + 0xF0 (see
     * g_game_main_player_result); its prev_rank there is CarRaceInfo.main_player_rank. */
    result = &g_game_main_player_result;
    if (s_frame == start) {
        if (s_result_race == WINNING_RESULT_CUP) {
            memcpy(s_result_lines, s_result_cup_lines[g_language], line_num * sizeof(WinningResultLine));
            sprintf(s_result_lines[0].label, "%s", s_cup_names[g_language][cup]);
            if (!(s_flags & WINNING_FLAG_DEBUG_MENU)) {
                sprintf(s_result_lines[1].value, "%d", s_race_info->main_player_rank + 1);
                sprintf(s_result_lines[2].value, "%d", result->points);
                sprintf(s_result_lines[3].value, "%d", result->destroyed_total);
            }
        } else {
            memcpy(s_result_lines, s_result_race_lines[g_language], line_num * sizeof(WinningResultLine));
            /* the longest course name (Japanese, 20 bytes) puts its terminating NUL into value[0], as on the
             * console */
            sprintf(s_result_lines[0].label, "%s", g_course_names[sel_cup_get_course(cup, s_result_race)][g_language]);
            if (!(s_flags & WINNING_FLAG_DEBUG_MENU)) {
                u32 time;

                sprintf(s_result_lines[1].value, "%d", result->placing[s_result_race] + 1);
                time = result->time[s_result_race];
                sprintf(s_result_lines[2].value, "%02d'%02d\"%03d", (s32)((time >> 20) & 0xFF),
                        (s32)((time >> 12) & 0xFF), (s32)(time & 0xFFF));
                time = result->best_lap[s_result_race];
                sprintf(s_result_lines[3].value, "%02d'%02d\"%03d", (s32)((time >> 20) & 0xFF),
                        (s32)((time >> 12) & 0xFF), (s32)(time & 0xFFF));
                sprintf(s_result_lines[4].value, "%d", result->max_speed[s_result_race]);
                sprintf(s_result_lines[5].value, "%d", result->race_points[s_result_race]);
                sprintf(s_result_lines[6].value, "%d", result->destroyed[s_result_race]);
            }
        }
    }

    frame_width = 940;
    line = s_result_lines;
    for (i = 0; i < line_num; i++, line++) {
        f32 text_x;
        f32 text_y;
        f32 frame_h;
        f32 frame_dy;

        if (s_frame < leave) {
            if (i == 0 || s_result_race == WINNING_RESULT_CUP) {
                line->x = line->x + (320.0f - line->x) * line->rate;
            } else {
                line->x = line->x + (296.0f - line->x) * line->rate;
            }
        } else {
            line->speed = line->speed + 10.0f * line->accel;
            line->x = line->x - line->speed;
        }

        if (i == 0) {
            f32 x = line->x;
            f32 y = line->y;
            f32 top = 103.0f + y;

            if (s_result_race == WINNING_RESULT_CUP) {
                /* the title again, smaller */
                font_print_reset();
                font_print_set_font(WINNING_FONT);
                font_print_add_flags(FONT_PRINT_FLAG_KERN | FONT_PRINT_FLAG_SHADOW);
                font_print_set_align(FONT_ALIGN_CENTER | FONT_ALIGN_MIDDLE);
                font_print_set_space_scale(0.5f);
                font_print_set_scale(1.44f, 1.44f);
                font_print_set_pos(x, 160.0f + y);
                font_print_set_alpha(1.0f);
                font_print("F-ZERO GRAND PRIX\n");
                font_printf("%s", s_cup_names[g_language][cup]);
                text_x = line->x;
                text_y = 211.0f + line->y;
                font_print_set_scale(0.84f, 0.84f);
                font_print_set_pos(text_x, text_y);
                font_printf("%s", s_class_names[g_language][s_class]);
            } else {
                /* the venue name image and the course name */
                s32 venue_row = 0; /* port: the original leaves it unset for venue 0 and venues above 19 */

                switch (g_course_venue[sel_cup_get_course(cup, s_result_race)]) {
                    case 1:
                    case 17:
                    case 18:
                        venue_row = 0;
                        break;
                    case 2:
                    case 3:
                        venue_row = 1;
                        break;
                    case 4:
                    case 5:
                        venue_row = 2;
                        break;
                    case 6:
                    case 7:
                        venue_row = 3;
                        break;
                    case 8:
                    case 9:
                        venue_row = 4;
                        break;
                    case 10:
                        venue_row = 5;
                        break;
                    case 11:
                    case 12:
                        venue_row = 6;
                        break;
                    case 13:
                        venue_row = 7;
                        break;
                    case 14:
                        venue_row = 8;
                        break;
                    case 15:
                        venue_row = 9;
                        break;
                    case 16:
                        venue_row = 10;
                        break;
                    case 19:
                        venue_row = 11;
                        break;
                }
                sprite = g_font_sprite_default;
                sprite.id = WINNING_BMP_VENUES;
                sprite_set_sub_image(&sprite, sprite.id, 0, (s16)(venue_row * WINNING_VENUE_ROW_H),
                                     (s16)bitmap_get_width(WINNING_BMP_VENUES), WINNING_VENUE_ROW_H);
                sprite.x = x;
                sprite.y = top;
                sprite.flags = WINNING_SPRITE_CENTERED_X;
                sprite_put(&sprite);
                hud_draw_course_name(line->label, line->x, 141.0f + line->y, 1.0f);
            }
            continue;
        }

        /* a result: the label right-aligned, the value after it */
        text_x = line->x;
        if (s_result_race == WINNING_RESULT_CUP) {
            text_x = 27.0f + text_x;
            text_y = 180.0f + line->y;
            frame_dy = 0.0f;
            frame_h = 224.0f;
        } else {
            text_y = 117.0f + line->y;
            frame_h = 200.0f;
            frame_dy = 23.0f;
        }
        font_print_reset();
        font_print_add_flags(FONT_PRINT_FLAG_KERN | FONT_PRINT_FLAG_SHADOW);
        font_print_set_font(WINNING_FONT);
        font_print_set_scale(1.3f, 1.3f);
        text_y = 23.0f + text_y;
        font_print_set_pos(text_x, text_y);
        font_print_set_align(FONT_ALIGN_RIGHT | FONT_ALIGN_BOTTOM);
        font_print_set_color(label_color);
        font_printf("%s", line->label);
        font_print_set_space_scale(0.5f);
        font_print_set_pos(text_x, text_y);
        font_print_set_align(FONT_ALIGN_BOTTOM);
        font_print_set_color(value_color);
        font_printf(" : %s", line->value);
        if (i == 1) {
            /* the rank: its ordinal suffix (Japanese: the English one) */
            u32 rank;

            font_print_set_uppercase();
            font_print_set_scale(1.04f, 1.04f);
            if (s_result_race == WINNING_RESULT_CUP) {
                rank = s_race_info->main_player_rank + 1;
            } else {
                rank = result->placing[s_result_race] + 1;
            }
            font_printf(" %s", font_ordinal_suffix_lang(rank, g_language == CAR_LANGUAGE_JAPANESE ? 0 : g_language));
        }
        if (i == 2 && s_result_race == WINNING_RESULT_CUP) {
            font_print_set_scale(1.04f, 1.04f);
            font_printf(" %s", s_points_unit[g_language]);
        }
        if (i == 4) {
            font_print_set_scale(1.04f, 1.04f);
            font_printf(" %s", s_speed_unit[g_language]);
        }
        if (i == 5) {
            font_print_set_scale(1.04f, 1.04f);
            font_printf(" %s", s_points_unit[g_language]);
        }
        if (i == 1) {
            /* the window behind the results: it opens while the first line arrives */
            sprite = g_font_sprite_default;
            sprite.x = 320.0f;
            sprite.y = 240.0f + frame_dy;
            sprite.z = 20.0f;
            sprite.flags = WINNING_SPRITE_CENTERED;
            sprite.id = WINNING_BMP_FRAME;
            alpha = (f32)(fabs(s_result_lines[0].x - 320.0f) / 320.0);
            alpha = winning_clamp(1.0f - alpha, 0.0f, 1.0f);
            sprite.alpha = alpha;
            sprite_put_frame_tiled(&sprite, 18, 45, frame_width, (s32)(frame_h * alpha));

            if (s_result_race == WINNING_RESULT_CUP) {
                /* the cup emblem behind the cup's results */
                f32 scale;

                id = winning_cup_emblem(cup);
                sprite_push_wide();
                sprite_set_wide_center(320);
                sprite = g_font_sprite_default;
                scale = 1.56f * alpha;
                alpha = 0.4f * alpha;
                sprite.id = id;
                sprite.x = 320.0f;
                sprite.y = 250.0f;
                sprite.z = 11.0f;
                sprite.scale_x = scale;
                sprite.scale_y = scale;
                sprite.alpha = alpha;
                sprite.flags = WINNING_SPRITE_CENTERED;
                sprite_put(&sprite);
                sel_disp_cup_glow_ex(cup, (s32)sprite.x, (s32)sprite.y, 10, 1.56f, alpha);
                sprite_pop_wide();
            }
        }
    }
}

/* Task "mot_light_calc" (every frame): the light of the pilot models, a white directional light from s_light_dir
 * (also the specular direction), as light set 1. */
/* @orig winning 0x0000537C */
void winning_light_calc_task(void* arg) {
    GXColor color = {0xFF, 0xFF, 0xFF, 0xFF};

    (void)arg;
    light_add_spec(&s_light_dir);
    GXInitLightPos(&s_light_obj, s_light_dir.x, s_light_dir.y, s_light_dir.z);
    GXInitLightDir(&s_light_obj, s_light_dir.x, s_light_dir.y, s_light_dir.z);
    GXInitLightSpot(&s_light_obj, 0.0f, GX_SP_OFF);
    GXInitLightColor(&s_light_obj, color);
    GXInitLightDistAttn(&s_light_obj, 0.0f, 0.0f, GX_DA_OFF);
    light_add_obj(&s_light_obj, 1);
    light_create_set(1);
}

/* Task "mot_light_disp": nothing. */
/* @orig winning 0x0000545C */
void winning_light_disp_task(void* arg) { (void)arg; }

/* The notice of the Diamond cup unlocked by the winning run (with opacity `alpha`): the Diamond cup emblem with its
 * glow, "CONGRATULATIONS!!", "YOU GOT" and "DIAMOND CUP!!"; with the Master class notice as well, 22 pixels higher
 * and with "MASTER CLASS!!" below. */
/* @orig winning 0x00005460 */
void winning_diamond_cup_notice_draw(f32 alpha) {
    FontSprite sprite;
    f32 dy;

    if (s_master_class_notice) {
        dy = -22.0f;
    } else {
        dy = 0.0f;
    }
    sprite_push_wide();
    sprite_set_wide_center(320);
    sprite = g_font_sprite_default;
    sprite.id = WINNING_BMP_CUP_DIAMOND;
    sprite.x = 320.0f;
    sprite.y = 238.0f + dy;
    sprite.z = 3.0f;
    sprite.scale_x = 1.0f;
    sprite.scale_y = 1.0f;
    sprite.alpha = alpha;
    sprite.flags = WINNING_SPRITE_CENTERED;
    sprite_put(&sprite);
    sel_disp_cup_glow_ex(WINNING_CUP_DIAMOND, (s32)sprite.x, (s32)sprite.y, 2, 1.0f, alpha);
    sprite_pop_wide();

    font_print_reset();
    font_print_set_font(WINNING_FONT);
    font_print_add_flags(FONT_PRINT_FLAG_KERN | FONT_PRINT_FLAG_SHADOW);
    font_print_set_align(FONT_ALIGN_CENTER);
    font_print_set_space_scale(0.5f);
    font_print_set_scale(1.4f, 1.4f);
    font_print_set_pos(320.0f, 146.0f + dy);
    font_print_set_alpha(alpha);
    font_printf("%s", s_congratulations[g_language]);
    dy = 303.0f + dy;
    font_print_set_pos(320.0f, dy);
    font_print_set_scale(1.2f, 1.2f);
    font_printf("%s", s_you_got[g_language]);
    font_print_set_pos(320.0f, dy);
    font_print_set_scale(1.2f, 1.2f);
    if (s_master_class_notice) {
        font_print_set_pos(320.0f, 308.0f);
        font_print_set_scale(1.5f, 1.5f);
        font_printf("%s!!\n", s_cup_names[g_language][WINNING_CUP_DIAMOND]);
        font_print_set_pos(320.0f, 340.0f);
        font_print_set_scale(1.5f, 1.5f);
        font_printf("%s!!", s_class_names[g_language][WINNING_CLASS_MASTER]);
    } else {
        font_print_set_pos(320.0f, 330.0f);
        font_print_set_scale(1.5f, 1.5f);
        font_printf("%s!!\n", s_cup_names[g_language][WINNING_CUP_DIAMOND]);
    }
}

/* The notice of the Master class unlocked by the winning run (with opacity `alpha`): "CONGRATULATIONS!!",
 * "YOU GOT" and "MASTER CLASS!!". */
/* @orig winning 0x00005730 */
void winning_master_class_notice_draw(f32 alpha) {
    font_print_reset();
    font_print_set_font(WINNING_FONT);
    font_print_add_flags(FONT_PRINT_FLAG_KERN | FONT_PRINT_FLAG_SHADOW);
    font_print_set_align(FONT_ALIGN_CENTER);
    font_print_set_space_scale(0.5f);
    font_print_set_scale(1.4f, 1.4f);
    font_print_set_pos(320.0f, 185.0f);
    font_print_set_alpha(alpha);
    font_printf("%s", s_congratulations[g_language]);
    font_print_set_pos(320.0f, 242.0f);
    font_print_set_scale(1.2f, 1.2f);
    font_printf("%s", s_you_got[g_language]);
    font_print_set_pos(320.0f, 270.0f);
    font_print_set_scale(1.5f, 1.5f);
    font_printf("%s!!", s_class_names[g_language][WINNING_CLASS_MASTER]);
}

/* For rob.c (main_rel 0x95950): in MD_WINNING the number of podium racers whose pilot is ROB_PILOT_SPADE, else
 * 0. */
/* @orig winning 0x00005864 */
u8 winning_get_spade_count(void) {
    if (g_game_mode == MD_WINNING) {
        return s_spade_count;
    }
    return 0;
}
