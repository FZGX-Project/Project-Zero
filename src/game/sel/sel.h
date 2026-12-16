/* sel.h - sel.c of the sel module (fze.sel.rel): the menus before a race (mode menu, course menu, machine map,
 * machine set-up / race settings, memory card and record screens). main.rel's module driver runs one submode
 * ("scene", SMD_SEL_MODE .. SMD_SEL_START_YOUR_ENGINE) at a time; most of the menu state lives in main.rel's
 * g_race_setup (main/archive.h) so that it survives the module.
 * Declares the module's sound effects, the scene work record (SelSceneWork with its step cursors and the players'
 * SelWait states, RaceSetup.scene_work), the machine map (SelCarMap, g_sel_car_map), the module's prolog and
 * epilog (sel_prolog, sel_epilog: the module table in dol/modules.c), the hooks it installs in main.rel's driver
 * and sel.c's scene, menu and display functions. Used by the sel module's other files (record.c), main.rel's
 * custom_memcard.c (the scene work's waits and steps) and the port's dev commands (src/app/dev_commands.c).
 * How the menu modules are loaded and linked: docs/ARCHITECTURE.md "Menu modules". */
/* Subsystem document: docs/game/menus.md */
#ifndef FZGX_SEL_SEL_H
#define FZGX_SEL_SEL_H

#define UNIT_sel_sel

#include "game.h"
#include "main/archive.h"

/* ---------------------------------------------------------------------------------------------- */
/* Constants                                                                                      */
/* ---------------------------------------------------------------------------------------------- */

/* The scenes with a work record (SelSceneWork): SMD_SEL_MODE .. SMD_SEL_START_YOUR_ENGINE. */
#define SEL_SCENE_FIRST 14 /* SMD_SEL_MODE */
#define SEL_SCENE_NUM 21

/* Sound effects (sound_se_play); SEL_SE_CURSOR, SEL_SE_DECIDE and SEL_SE_CANCEL are in main/archive.h. */
#define SEL_SE_COUNTDOWN 0xA9010C00u /* every second of the last five of the set-up timer */
#define SEL_SE_BGM_ALT 0xA9000400u   /* the alternative course music was unlocked */
#define SEL_SE_CONFIG 0xA9120500u    /* 30 frames into the race settings */
#define SEL_SE_MACHINE 0xA9122600u   /* the machine map opened with a memory card file */

/* The custom (garage) machines of the machine map: records 0..7 are the machines 41..48 of the two
 * memory cards (4 each), record 8 is the arcade machine (machine 0x31). */
#define SEL_CUSTOM_NUM 9
#define SEL_CUSTOM_AX 8
#define SEL_MACHINE_AX 0x31
#define SEL_MACHINE_CUSTOM_FIRST 41 /* SEL_MACHINE_NUM */
#define SEL_MACHINE_CUSTOM_LAST 48

/* The machine map: up to SEL_MAP_ROWS rows of SEL_MAP_COLS cells (g_sel_car_map_rows /
 * g_sel_car_map_cols). With RACE_SETUP_FLAG_AX only SEL_MAP_ROWS_AX rows are used unless
 * g_sel_map_full is set. */
#define SEL_MAP_COLS 19
#define SEL_MAP_ROWS 6
#define SEL_MAP_ROWS_AX 2

/* SelCarMapCell.flags */
#define SEL_MAP_CELL_HIDDEN 0x40000000u /* set for every cell by bg_aur 0x151EF8 */
#define SEL_MAP_CELL_CUSTOM 0x20000000u /* a custom machine's cell */
#define SEL_MAP_CELL_PLAYER_CUSTOM 0x10000000u /* a player's own custom machine: half size, shown even while hidden */
#define SEL_MAP_CELL_LOCKED 0x80000000u   /* the machine is not unlocked yet ("???") */

/* ---------------------------------------------------------------------------------------------- */
/* Types                                                                                          */
/* ---------------------------------------------------------------------------------------------- */

/* The menu cursor of one step of a scene (SelSceneWork.steps). */
typedef struct SelStepCursor {
    /* 0x0 */ s16 cursor;
    /* 0x2 */ u8 unused_2[2]; /* not used by the game */
} SelStepCursor; /* size = 0x4 */

/* Steps of a scene with a cursor of their own. */
#define SEL_SCENE_STEP_NUM 5

/* The work record of a scene (one per scene, SEL_SCENE_NUM of them, allocated by sel_prolog;
 * g_race_setup.scene_work points at the first). */
typedef struct SelSceneWork {
    union {
        /* 0x00 */ s16 cursor;                              /* the menu cursor of step 0 (-1: none yet) */
        /* 0x00 */ SelStepCursor steps[SEL_SCENE_STEP_NUM]; /* the menu cursor of each step (sel_mode_menu) */
    };
    /* 0x14 */ s16 step; /* the scene's state (sel_scene_get_step ...) */
    /* 0x16 */ u8 unk_16;           /* the memory card scene SMD_SEL_CARD_ALL: START (or the timer) was seen */
    /* 0x17 */ u8 to_name_entry;    /* SMD_SEL_CARD_ALL: go on to the name entry, else to the card data (never set) */
    /* 0x18 */ u8 unused_18;        /* not used by the game */
    /* 0x19 */ u8 waiting_opponent; /* the arcade standby timed out: "Waiting for your opponent's decision." */
    /* 0x1A */ u8 course_se_played; /* the course menu: the decide / cancel sound was played */
    /* 0x1B */ u8 unused_1B[5];     /* not used by the game */
    /* 0x20 */ u16 card_se_timer;   /* SMD_SEL_CARD_ALL: frames until its sound (79 at the start) */
    /* 0x22 */ u8 show_password;    /* the record scene: the cup's code was entered, the ranking password is shown */
    /* 0x23 */ u8 unused_23;        /* not used by the game */
    /* 0x24 */ SelWait waits[PAD_MAX_CONTROLLERS];
} SelSceneWork; /* size = 0x94 (console) */

/* One cell of the machine map: the same cell as bg_aur.h MachineMapCell (see there why there are two types). */
typedef struct SelCarMapCell {
    /* 0x0 */ s16 machine; /* -1: empty */
    /* 0x2 */ u8 pad_2[2];
    /* 0x4 */ u32 flags; /* SEL_MAP_CELL_* */
} SelCarMapCell;         /* size = 0x8 */

/* The machine map (filled from a machine table by bg_aur 0x151EF8, searched by 0x152970 and
 * 0x152840). */
typedef struct SelCarMap {
    /* 0x000 */ SelCarMapCell cells[SEL_MAP_ROWS][SEL_MAP_COLS];
    /* 0x390 */ u8 unused_390[0x14]; /* not used by the game */
} SelCarMap; /* size = 0x3A4 */

/* The button codes of the record scene, handed to bg_win 0x15BB34. Each code is a list of words
 * (SEL_CODE_KEY) ended by SEL_CODE_END; bg_win 0x15BBC4 returns the index of the code entered. */
typedef struct SelCodeSet {
    /* 0x0 */ u32 num;
    /* 0x4 */ u32** codes;
} SelCodeSet; /* size = 0x8 (console) */

/* A key of a button code: kind (2: held together with the next keys), buttons, controller (1..4). */
#define SEL_CODE_KEY(kind, buttons, pad) (((u32)(kind) << 24) | ((u32)(buttons) << 4) | (u32)(pad))
#define SEL_CODE_END 0xFFFFFFFFu

/* ---------------------------------------------------------------------------------------------- */
/* Globals other units use                                                                        */
/* ---------------------------------------------------------------------------------------------- */

/* The machine map and its size (also read by sel 0x0, unit _prolog). */
extern s16 g_sel_car_map_cols;
extern s16 g_sel_car_map_rows;
extern SelCarMap g_sel_car_map;
/* The names of the link (cabinet network) states (unused). */
extern const char* const g_sel_link_state_names[45];
/* g_sel_record_course: the course of the record scene (also used by name_entry.c and record.c). */
extern u8 g_sel_record_course;

/* ---------------------------------------------------------------------------------------------- */
/* Functions                                                                                      */
/* ---------------------------------------------------------------------------------------------- */

/* Module entry points (called through the module table, see dol/modules.c). */
void sel_prolog(void);
void sel_epilog(void);

/* Hooks the module installs in main.rel's driver. */
void sel_frame(void);
void sel_run_tasks(void);

void sel_setup_race(void);

/* Scene functions (the submode table of the module). */
void sel_mode_init(void);
void sel_mode_update(void);
void sel_mode_exit(void);
void sel_course_init(void);
void sel_course_update(void);
void sel_course_exit(void);
void sel_machine_init(void);
void sel_machine_update(void);
void sel_machine_exit(void);
void sel_engine_init(void);
void sel_engine_update(void);
void sel_engine_exit(void);
void sel_record_init(void);
void sel_record_update(void);
void sel_record_exit(void);
void sel_com_init(void);
void sel_com_update(void);
void sel_com_exit(void);
void sel_config_init(void);
void sel_config_update(void);
void sel_config_exit(void);
void sel_magcard_init(void);
void sel_magcard_update(void);
void sel_magcard_exit(void);

/* The machine map and the custom machines. */
s16 sel_map_find(s16* col, s16* row, s16 machine, u32 skip_flags);
void sel_init_ax_machine(void);
void sel_map_show_ax_machine(void);
void sel_map_mark_custom_machines(void);
void sel_map_mark_player_customs(void);
s16 sel_memcard_slots(void);
void sel_custom_view_create(u8 player, CustomMachine* machines, s16 color);
s16 sel_pick_machine(s16 player, s16 count);
void sel_check_machines(void);

/* The race settings menu. */
void sel_settings_reset_row(RaceSetup* setup);
s16 sel_practice_settings_menu(RaceSetup* setup);
s16 sel_vs_settings_menu(RaceSetup* setup);

/* The memory card and arcade link scenes (SMD_SEL_MAGCARD_DATA .. SMD_SEL_CARD_ALL). */
void sel_magcard_data_init(void);
void sel_magcard_data_update(void);
void sel_magcard_data_exit(void);
void sel_magcard_buy_init(void);
void sel_magcard_buy_update(void);
void sel_magcard_buy_exit(void);
void sel_name_input_init(void);
void sel_name_input_update(void);
void sel_name_input_exit(void);
void sel_challenger_standby_init(void);
void sel_challenger_standby_update(void);
u8 sel_challenger_standby_done(void);
void sel_challenger_standby_exit(void);
void sel_challenger_wait_init(void);
void sel_challenger_wait_update(void);
void sel_challenger_wait_exit(void);
void sel_caution_init(void);
void sel_caution_update(void);
void sel_caution_exit(void);
void sel_card_all_init(void);
void sel_card_all_update(void);
void sel_card_all_exit(void);

/* Controllers, machine models and displays. */
s16 sel_count_controllers(void);
void sel_machine_models_load(SelMachineModel* models);
void sel_machine_disps_create(SelMachineDisp* custom_disp, SelMachineDisp* player_disp);
void sel_machine_models_free(SelMachineModel* models);
void sel_machine_disps_free(SelMachineDisp* custom_disp, SelMachineDisp* player_disp);

/* The menus of the mode, course and machine scenes. */
void sel_mode_menu(RaceSetup* setup);
s16 sel_mode_time_attack_menu(RaceSetup* setup);
void sel_mode_players_menu(RaceSetup* setup);
void sel_mode_racers_menu(RaceSetup* setup);
void sel_mode_class_menu(RaceSetup* setup);
s32 sel_cup_is_open(s16 cup);
void sel_course_cup_menu(RaceSetup* setup);
void sel_course_select_first(RaceSetup* setup);
void sel_course_course_menu(RaceSetup* setup);
s16 sel_machine_map_update(RaceSetup* setup);
void sel_setup_racers(RaceSetup* setup);
void sel_course_exit_hook(RaceSetup* setup);
void sel_machine_exit_hook(RaceSetup* setup);

/* Racers, scene steps, loading, the transition counter. */
void sel_com_setup_racers(RaceSetup* setup);
void sel_config_setup_racers(RaceSetup* setup);
void sel_scene_reset(RaceSetup* setup, s16 submode);
s16 sel_scene_get_step(RaceSetup* setup, s16 submode);
void sel_scene_next_step(RaceSetup* setup, s16 submode);
void sel_scene_prev_step(RaceSetup* setup, s16 submode);
void sel_wait_loading(void);
void sel_load_buffer_free(void* arg);
void sel_aram_mark(void* arg);
void sel_scene_start(void);
void sel_trans_start(s16 step, s16 pos, s16 end, u32 flags);
void sel_trans_update(void);

/* The memory card scenes (SMD_SEL_CUST_LOAD, SMD_SEL_MEMCARD_CHECK .. SMD_SEL_SINGLECHECK). */
void sel_cust_load_init(void);
void sel_cust_load_update(void);
void sel_cust_load_exit(void);
s32 sel_card_load_result(void);
u8 sel_card_game_load_requested(void);
void sel_memcard_load_calc(void* arg);
void sel_memcard_check_init(void);
void sel_memcard_check_update(void);
void sel_memcard_check_exit(void);
void sel_gamedata_load_init(void);
void sel_gamedata_load_update(void);
void sel_gamedata_load_exit(void);
void sel_custdata_load_init(void);
void sel_custdata_load_update(void);
void sel_custdata_load_exit(void);
void sel_magcard_succeed_init(void);
void sel_magcard_succeed_update(void);
void sel_magcard_succeed_exit(void);
void sel_singlecheck_init(void);
void sel_singlecheck_update(void);
void sel_singlecheck_exit(void);
void sel_card_next_scene(u32 mask);
void sel_card_mark(s32 n);

/* The display of the mode menu. */
void sel_mode_players_disp(void);
void sel_mode_class_disp(void);
void sel_mode_time_attack_disp(void);
void sel_mode_debug_text(RaceSetup* setup);

/* The arcade courses an entry has records of (SelEntryRow; ax_course_index). */
#define SEL_ENTRY_COURSE_NUM 6

/* An entry (a player of the arcade link) as the ghost list rows of the arcade course menu (sel_ax_entry_row_disp) and
 * the four panels of the challenger screens (sel_challenger_panel_disp) show it. The callers build it on the stack
 * (only with sample data in this module: sel_ax_sample_rows_disp, sel_challenger_disp). */
typedef struct SelEntryRow {
    /* 0x00 */ s32 slot;          /* the row / panel (0..3) */
    /* 0x04 */ s32 port;          /* the player (shown plus 1: "No.%d", "%dP") */
    /* 0x08 */ s32 can_join;      /* 0: "No.%d ... is playing. You can not join this race." */
    /* 0x0C */ s32 has_card;      /* 0: "NO CARD" */
    /* 0x10 */ s32 entered;       /* 0: "NO ENTRY" / "Waiting for challengers." */
    /* 0x14 */ s32 mode_selected; /* 0: "Selecting a mode." */
    /* 0x18 */ s32 unk_18;
    /* 0x1C */ u8 unused_1C[4]; /* not used by the game */
    /* 0x20 */ s16 unk_20;
    /* 0x22 */ s16 unk_22;
    /* 0x24 */ u16 plays[SEL_ENTRY_COURSE_NUM]; /* per arcade course: races run */
    /* 0x30 */ u16 wins[SEL_ENTRY_COURSE_NUM];  /* races won */
    /* 0x3C */ u8 best[SEL_ENTRY_COURSE_NUM];   /* best place (0: none) */
    /* 0x42 */ u8 unused_42;                    /* not used by the game */
    /* 0x43 */ char name[0x11];
    /* 0x54 */ u8 unused_54[4]; /* not used by the game */
} SelEntryRow; /* size = 0x58 (at most) */

/* A line of the card data screen (sel_magcard_info_line_disp): the label, the printf format of the value and the width
 * of the bar under the value. */
typedef struct SelInfoLine {
    /* 0x0 */ f32 width;
    /* 0x4 */ const char* label;
    /* 0x8 */ const char* format;
} SelInfoLine; /* size = 0xC (console) */

/* Functions of later parts of sel.c (prototypes from their call sites). */
void sel_ax_entry_row_disp(SelEntryRow* row);
void sel_custom_hide(void);
void sel_custom_show(void);
/* The text `text` (a row of the module's text table, .data 0x1E80) in `language`. */
const char* sel_text(s16 text, s16 language);
void sel_machine_panel_pilots_disp(void);

/* The displays of the mode, course and machine scenes. */
void sel_mode_menu_disp(void);
void sel_mode_ax_disp(void);
void sel_ax_lever_disp(s32 x, s16 angle);
void sel_map_debug_text(RaceSetup* setup, f32 x, f32 y, f32 dx, f32 dy);
void sel_car_map_ax_disp(void);
void sel_car_map_full_disp(void);
void sel_machine_panels_disp(void);
void sel_title_mode_disp(void);
void sel_title_cup_disp(void);
void sel_title_course_disp(void);
void sel_title_machine_disp(void);
void sel_machine_view_rings_disp(void);
void sel_car_map_icons_disp(void);
void sel_car_map_ax_icons_disp(void);
void sel_car_map_cursors_disp(void);
void sel_car_map_models_disp(void);
struct FontSprite;
struct FontVertex;
void sel_noise_vertex_func(struct FontSprite* sprite, struct FontVertex* vertices);
s32 sel_car_map_models_draw(void* arg);
void sel_machine_panel_numbers_disp(void);
void sel_machine_panel_info_disp(s16 player, u8 slot, s32 locked);
void sel_mode_items_disp(void);
void sel_cursor_corners_disp(s32 x, s32 y, s32 dx, s32 dy, f32 alpha);
void sel_cup_list_disp(RaceSetup* setup);
void sel_course_list_disp(RaceSetup* setup, s32 may_cancel);
s32 sel_course_is_unlocked(s16 course);
void sel_course_ax_disp(RaceSetup* setup, s32 may_cancel);
void sel_course_preview_disp(RaceSetup* setup, s32 x);
void sel_ax_sample_rows_disp(void);
void sel_ax_ghost_menu_disp(s32 active);
void sel_ax_ghost_info_disp(RaceSetup* setup, s32 x, s32 y);
void sel_side_arrows_disp(RaceSetup* setup, s32 y);
void sel_side_arrow_disp(s32 x, s32 y, s32 left, f32 pop);
void sel_machine_view_disp(void);
void sel_machine_view_ax_disp(void);
void sel_machine_view_vertex_func(struct FontSprite* sprite, struct FontVertex* vertices);
void sel_machine_pilot_disp(void);

/* Display tasks of the scenes (event functions). */
void sel_mode_disp(void* arg);
void sel_course_disp(void* arg);
void sel_car_map_disp(void* arg);
void sel_com_disp(void* arg);
void sel_singlecheck_disp(void* arg);
void sel_magcard_data_disp(void* arg);
void sel_caution_disp(void* arg);
void sel_memcard_check_disp(void* arg);
void sel_magcard_buy_disp(void* arg);
void sel_magcard_succeed_disp(void* arg);
void sel_name_input_disp(void* arg);
void sel_challenger_standby_disp(void* arg);
void sel_challenger_wait_disp(void* arg);
void sel_card_all_disp(void* arg);
void sel_engine_disp(void* arg);
void sel_record_disp(void* arg);

/* The parts of the record scene display (sel_record_disp). */
struct ProgressRecordEntry;
void sel_record_disp_course(s32 with_help);
s32 sel_record_can_step(s32 dir);
void sel_record_disp_code(void);
void sel_record_disp_code_panel(struct ProgressRecordEntry* entry);

/* The pilots and the panels of the machine map and the race settings. */
s32 sel_pilot_model_draw(void* arg);
s32 sel_pilot_model_ax_draw(void* arg);
void sel_machine_pilot_ax_disp(void);
void sel_panel_shutter_vertex_func(struct FontSprite* sprite, struct FontVertex* vertices);
void sel_panel_plate_vertex_func(struct FontSprite* sprite, struct FontVertex* vertices);
void sel_machine_panel_shutters_disp(s16 player, u8 slot);
s32 sel_panel_pilot_model_draw(void* arg);
void sel_magcard_window_disp(s16 x, s16 y);
void sel_challenger_disp(void);
void sel_card_all_bg_disp(void);
void sel_magcard_info_line_disp(s32 x, s32 y, const SelInfoLine* line, ...);
void sel_challenger_panel_disp(SelEntryRow* row);

/* A button of a card question window (sel_card_button_disp). */
typedef struct SelCardButton {
    /* 0x00 */ s32 x;             /* horizontal shift (the window slides) */
    /* 0x04 */ s32 y;
    /* 0x08 */ s32 height;        /* of the frame of a titled button */
    /* 0x0C */ const char* title; /* NULL: a plain frame */
    /* 0x10 */ const char* text;  /* NULL: no button */
    /* 0x14 */ s32 icon;          /* sel_card_icon_disp */
    /* 0x18 */ s32 icon_y;
    /* 0x1C */ s32 fade; /* 10 .. 0 */
    /* 0x20 */ s32 anim; /* 1: lit and in front, 2: fades in with fade */
} SelCardButton;         /* size = 0x24 (console) */

/* A card question window (sel_card_screen_setup, sel_card_screen_disp). */
typedef struct SelCardScreen {
    /* 0x00 */ s32 slide; /* 1: slides out to the left, 2: slides in from the right */
    /* 0x04 */ const char* title;
    /* 0x08 */ SelCardButton buttons[2];
} SelCardScreen; /* size = 0x50 (console) */

void sel_challenger_header_disp(void);
s32 sel_card_all_kind(s32 step, s32 alt, s32 active);
void sel_card_all_title_disp(const char* text);
s32 sel_card_screen_setup(s32 kind, SelCardScreen* screen);
void sel_card_screen_disp(s32 kind, s32 fade, s32 leaving, f32 alpha);
void sel_card_button_disp(SelCardButton* button, f32 alpha);
void sel_card_lever_disp(s32 kind, s32 prev, s32 fade);
void sel_card_choices_disp(s32 x, u32 flags, f32 alpha);
void sel_card_message_disp(s32 kind, s32 fade, s32 arg2);
void sel_card_icon_disp(s32 icon, s32 x, s32 y, s32 depth, f32 alpha);
void sel_memcard_bar_disp(void);
void sel_challenger_timer_disp(void);
void sel_machine_logo_ax_disp(s16 machine);
void sel_wait_opponent_disp(void);

#endif
