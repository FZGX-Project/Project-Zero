/* game_c.h - game.c of main.rel (unit "game"): the race scene (MD_GAME: game_init, game_update,
 * game_draw, game_exit), its race set-up block g_game_settings, the players of the race, the model
 * archives of the race and the menus, and the race run inside a menu module (game_sub_start /
 * game_sub_update).
 * port: this header is not called main/game.h on purpose: a src/game/main/game.h would be found
 * instead of src/game/game.h by every #include "game.h" of the files in src/game/main/. */
/* Subsystem document: docs/game/race.md */
#ifndef FZGX_MAIN_GAME_C_H
#define FZGX_MAIN_GAME_C_H

#define UNIT_main_rel_game

#include "game.h"
#include "dol/avload.h"
#include "main/archive.h" /* SelCar (ProfileCar), CustomMachine */
#include "main/load.h"    /* LoadRequestFunc (ProfileWork) */
#include "main/spline.h"

/* The machine's course record of car.c (main/car.h). */
typedef struct CarCourse CarCourse;

/* g_efcmdl_gma: the effect models "init/efcmdl.gma" (textures "init/efcmdl.tpl"), loaded by
 * main_rel 0x41048 and freed by main_rel 0x410A0; used by the effect, burner, background and
 * ptclput code. */
extern Gma* g_efcmdl_gma;

/* g_common_gma: the common models "init/common.gma" (textures "init/common.tpl"),
 * loaded by main_rel 0x40F78 (NULL when not loaded). phys.c's debug drawing uses models 3 (cylinder),
 * 4 (sphere), 5 (plane) and 7 (arrow). */
extern Gma* g_common_gma;

/* MotNameList (the name list of game 0x41328 / 0x41418 / 0x41488) and MOT_NAME_LIST_RELOCATED: main/mta_file.h,
 * with the native form of the ".mta" motion files it heads. */
#include "main/mta_file.h"

/* The race set-up block of game.c (g_game_settings, 0x14B8 bytes; game_setup_race fills it,
 * game_get_settings copies it or zeroes the copy). The callback a menu module installs with
 * game_sub_start gets it and may set the hooks below (the title module's attract demo race does).
 * A field the game does not use is unused_<offset>. */
/* The result record of one racer in GameSettings.results (filled by game.c; sel_static_disp.c's ranking tables
 * show it). Races are counted by GameSettings.cup_race (the race of the cup being run). */
#define GAME_RACER_RESULT_NUM 30
#define GAME_RACER_RACE_NUM 5
#define GAME_RACER_LAP_NUM 8 /* GameRacerResult.lap_times */
/* GameRacerResult.placing values that are not a placing. */
#define GAME_RACER_PLACING_DISQUALIFIED 0xFE
#define GAME_RACER_PLACING_RUNNING 0xFF
typedef struct GameRacerResult {
    /* 0x00 */ const char* name; /* the racer's name (the ranking tables print it) */
    /* 0x04 */ u16 points;       /* points of the cup so far (total ranking screens, "%04d"); game_sum_cup_results sums
                                    race_points of the races run (a VS battle: GameSettings.vs_points) */
    /* 0x06 */ u16 destroyed_total; /* game_sum_cup_results: the sum of destroyed[] of the races run */
    /* 0x08 */ u8 prev_rank;                         /* compared with rank: the up / down arrow of the total ranking */
    /* 0x09 */ u8 race_points[GAME_RACER_RACE_NUM];  /* points won per race */
    /* 0x0E */ u8 placing[GAME_RACER_RACE_NUM];      /* placing per race (GAME_RACER_PLACING_*); car.c's start grid
                                                        sorts by it (car_grid_compare) */
    /* 0x13 */ u8 destroyed[GAME_RACER_RACE_NUM];    /* per race: the machines destroyed (Car.ko_count, at most 30;
                                                   game_store_racer_result) */
    /* 0x18 */ u16 max_speed[GAME_RACER_RACE_NUM]; /* per race */
    /* 0x22 */ u16 unk_22; /* cleared by game_create_cars */
    /* 0x24 */ u32 time[GAME_RACER_RACE_NUM];     /* race time per race (PROGRESS_TIME format) */
    /* 0x38 */ u32 best_lap[GAME_RACER_RACE_NUM]; /* best lap time per race (PROGRESS_TIME format) */
    /* 0x4C */ u16 weighted_score[GAME_RACER_RACE_NUM]; /* per race (game_store_racer_result): (Car.race_score +
                                                           twice the race points) times 5, 3, 2 or 1 by the
                                                           placing; only summed (weighted_score_total) and
                                                           copied into the ranking screen's work
                                                           (sel_static_disp.c), which does not read it */
    /* 0x56 */ u8 pad_56[2];
    /* 0x58 */ u32 lap_times[GAME_RACER_LAP_NUM]; /* the times of the laps of the race being run (PROGRESS_TIME
                                                     format; game_car_new_lap) */
    /* 0x78 */ u32 weighted_score_total; /* the sum of weighted_score of the races run (game_sum_cup_results;
                                            game_store_racer_result adds the race's); nothing reads it */
    /* 0x7C */ u8 parts[3]; /* custom machines: the part ids (body, cockpit, booster); 0xFF: none */
    /* 0x7F */ u8 unused_7F; /* not used by the game */
    /* 0x80 */ u8 face;  /* the pilot face icon (bmp_973A.. cells; the record list stores it as
                            ProgressRecordEntry.face); the machine id, for a custom machine its base machine
                            (game_create_cars) */
    /* 0x81 */ u8 slider; /* RaceSetup.slider of the racer, or GameRacerMachine.slider (game_create_cars) */
    /* 0x82 */ u8 machine; /* machine id */
    /* 0x83 */ u8 rank;    /* placing in the total ranking */
    /* 0x84 */ u16 pilot_points[6]; /* 0x84 .. 0x98 are cleared by game_create_cars. The pilot points of the race
                                 (game_calc_pilot_points; read as s16): [0] the placing, [1] the machines destroyed, [2]
                                 the time (race kind 2), [3] cleared, [4] the safe driving, [5] the booster */
    /* 0x90 */ u32 win_points; /* pilot points: the win (game_calc_pilot_points) */
    /* 0x94 */ u32 target_points; /* pilot points: the target time beaten (race kind 2) */
    /* 0x98 */ u16 speed_points; /* pilot points: the top speed (race kind 2; read as s16) */
    /* 0x9A */ u16 unk_9A;
    /* 0x9C */ u16 special_points; /* pilot points: the specials (read as s16) */
    /* 0x9E */ u16 wins; /* shown on the VS total ranking ("%d", at most 99) */
} GameRacerResult;       /* size = 0xA0 (console) */

typedef struct GameSettings GameSettings;
/* A race hook; the return value is a command to the race (the title module returns 0, 2 or 6). */
typedef s32 (*GameSettingsHook)(GameSettings* settings);
/* GameSettings.car_hook. */
struct Car;
typedef void (*GameCarHook)(GameSettings* settings, struct Car* car);
struct GameSettings {
    /* 0x0000 */ u32 flags;            /* GAME_SETTINGS_FLAG_*; bit 2: show the race's "PRESS START" overlay
                                          (game_sub_update draws nothing while it is set) */
    /* 0x0004 */ u8 laps;              /* the laps of the race (game_setup_race); sound.c: the final lap is
                                          CarCourse.laps_done == laps - 1 */
    /* 0x0005 */ u8 race_kind; /* GAME_RACE_KIND_* (g_game_race_kind when game_setup_race ran; the pause menu's quit
                                  question (main_rel 0x2EE3C) says 1: Grand Prix, 2: Time Attack, 5: a story
                                  scenario; 6: a time attack that no longer counts (main_rel 0x2FDBC)); sound.c: no
                                  final-lap music when 3 or 4 */
    /* 0x0006 */ u8 course;   /* course id (sound.c indexes its per-course tables with it); 0 while cup
                                 (0xA6) holds a cup (game_get_course) */
    /* 0x0007 */ u8 next_mode; /* the mode (MD_*) to go to after the race (game_update) */
    /* 0x0008 */ u8 players;   /* the number of players (game_set_players); copied to ReplayPadWork.player_num by
                                  the title module's operation.c */
    /* 0x0009 */ u8 racers;           /* the number of racers (game_setup_race; car_marker.c, car.c's model LOD
                                         functions) */
    /* 0x000A */ u8 racers_in_race;   /* car.c car_rank_update: machines still racing or finished */
    /* 0x000B */ u8 racers_finished;  /* car.c car_rank_update: machines that finished */
    /* 0x000C */ u8 player_states[2]; /* game_car_update: [0] the players at the goal, [1] the players still racing
                                         (game_hook_check_race_end) */
    /* 0x000E */ u8 rank_order[30];          /* machine indexes (sound.c: the first one without car flag
                                                0x200 is the leader), 0xFF: none; car.c car_rank_update: the
                                                machine on each rank */
    /* 0x002C */ CarCourse* rank_course[30]; /* the racer of each rank_order entry (car.c car_rank_update stores
                                                the machine's CarCourse) */
    /* A union of one member: accesses through a union may alias any type, so the compiler keeps the loads and
       stores of these fields in the order of the console's code; a plain struct would let it reorder them. */
    union {
        struct {
            /* 0x00A4 */ u16 time_left; /* the time limit's frames left (game_start_race copies time_limit into
                                           it, game_init clears it, checkpoint bonuses add to it); the race HUD
                                           (enemy_ctrl.c main_rel 0xC6F8C) shows (time_left + 59) / 60 seconds
                                           (at most 99) while GameSettings.flags has 0x40000 */
            /* 0x00A6 */ u8 cup;        /* the cup of a Grand Prix (game_get_course: sel_cup_get_course(cup,
                                           cup_race)), 0xFF: a single course; the interview module and
                                           sel_static_disp.c read it as 1 Ruby .. 5 AX */
            /* 0x00A7 */ u8 cup_race;   /* the race of the cup being run (game_get_course); non-zero: game.c hands
                                           the block to car.c (car_set_grid_settings), whose start grid is sorted
                                           by the racers' results[racer].placing[cup_race - 1] */
        };
    };
    /* The race hooks (game_init clears them and sets race_end_hook to game_hook_check_race_end; the race set-up
       function of a menu module or the story module sets its own). Each gets the block and returns GAME_HOOK_*
       bits, except race_end_hook. */
    /* 0x00A8 */ GameSettingsHook frame_hook;       /* every frame (game_update) */
    /* 0x00AC */ GameSettingsHook race_start_hook;  /* once when the race starts (race state "race_start", init) */
    /* 0x00B0 */ GameSettingsHook countdown_hook;   /* every frame of the start countdown ("race_start", update) */
    /* 0x00B4 */ GameSettingsHook racing_hook;      /* every frame of the race state "race" */
    /* 0x00B8 */ GameSettingsHook result_hook;      /* every frame of the race result ("race_result", update) */
    /* 0x00BC */ GameSettingsHook fail_result_hook; /* every frame of the failed race ("fail_result", update) */
    /* 0x00C0 */ GameSettingsHook leave_hook;       /* once when the race is left (game over, the pause menu's
                                                       way out, the end of the race scene) after race_start_hook
                                                       ran */
    /* 0x00C4 */ GameSettingsHook pause_hook;       /* every frame while the pause menu is open (game_update) */
    /* 0x00C8 */ GameSettingsHook start_grid_hook;  /* at each start or restart, once the machines stand on the
                                                       start grid (game_start_race) */
    /* 0x00CC */ GameSettingsHook race_end_hook;    /* every frame of the race state "race": 0 the race goes on,
                                                       1 finished, -1 retired or failed, -2 back to the title */
    /* 0x00D0 */ GameCarHook car_hook; /* called by the machine hook of game.c (main_rel 0x331EC) for every machine,
                                         every frame */
    /* 0x00D4 */ GameRacerResult results[GAME_RACER_RESULT_NUM]; /* per racer (car index) */
    /* 0x1394 */ u8 total_order[32]; /* racer indexes in the order of the cup total ranking (the total screens of
                                        sel_static_disp.c list them like rank_order; 30 used) */
    /* 0x13B4 */ u32 leader_lap_totals[8]; /* game_car_new_lap: the leader's race time at the end of each lap
                                              (index (lap - 1) & 3; [0..2] cleared by game_reset_race); bg_win.c's
                                              gap display */
    /* 0x13D4 */ u32 second_lap_totals[8]; /* the same for the machine on rank 1 (the second) */
    /* 0x13F4 */ u8 leader_laps;    /* the last lap stored in leader_lap_totals (game_car_new_lap) */
    /* 0x13F5 */ u8 second_laps;    /* the last lap stored in second_lap_totals (game_car_new_lap) */
    /* 0x13F6 */ u8 spare_machines; /* the spare machines of a Grand Prix; game_init: {5, 4, 3, 1}[game_get_class()] */
    /* 0x13F7 */ u8 unused_13F7;    /* not used by the game */
    /* 0x13F8 */ u16 time_limit;    /* the race's time limit in frames (game_set_time_limit: seconds * 60);
                                       game_start_race copies it to time_left */
    /* 0x13FA */ u16 checkpoint_bonus[4]; /* the bonus time (frames) of the four checkpoints of a lap
                                             (GAME_SETTINGS_FLAG_TIME_LIMIT; cleared by game_init unless
                                             s_game_time_limit_set) */
    /* 0x1402 */ u8 bonus_lap_decrease;   /* the seconds the checkpoint bonus shrinks by per lap */
    /* 0x1403 */ u8 bonus_progress;       /* the lap progress (lap * 4 + checkpoint) of the last bonus given */
    /* 0x1404 */ u8 bonus_laps;           /* the laps the bonus shrinks over (game_setup_race, third argument) */
    /* 0x1405 */ u8 car_pos_mask;         /* bit n: car_pos[n] was set this frame (car_update_event) */
    /* 0x1406 */ u8 unused_1406[2];       /* not used by the game */
    /* 0x1408 */ Vec car_pos[5];          /* car_update_event: the positions of the players' machines (0 .. players - 1)
                                             and [4] of the computer machine with the lowest CarCourse.rank */
    /* 0x1444 */ ProgressRecordEntry record; /* with GAME_SETTINGS_FLAG_RECORD: the time attack record
                                                entry of the race just run (ranking.c looks it up in
                                                the course ranking to highlight it) */
    /* 0x1464 */ u32 target_time; /* game_setup_race clears 0x1464 .. 0x1470; race kind 2: the target time
                                     (PROGRESS_TIME format) of the pilot points (game_calc_pilot_points) */
    /* 0x1468 */ u8 screen_lap[4];        /* per player screen: the lap its machine is on (game_car_new_lap) */
    /* 0x146C */ u8 booster_points_from;  /* the booster pilot points count Car.boost_count from it on */
    /* 0x146D */ u8 booster_points_step;  /* the booster pilot points: 10 times it per Car.boost_count */
    /* 0x146E */ u16 speed_points_base;   /* 1500 after game_setup_race; the top speed pilot points count the km/h
                                             above it */
    /* 0x1470 */ u8 points_bonus;         /* the placing, win and target pilot points are 1 + points_bonus / 4
                                             times larger */
    /* 0x1471 */ u8 result_racer;         /* the racer whose results the pilotpoint module shows (0xFF after
                                             game_setup_race) */
    /* 0x1472 */ u8 result_first_racer;   /* non-zero: the pilotpoint module shows racer 0 instead (0xFF after
                                             game_setup_race) */
    /* 0x1473 */ u8 ko_bonus_count;       /* Car.ko_count / 5 when the knock-out bonus spare machines were given (once
                                             per race attempt; cleared by game_start_race) */
    /* 0x1474 */ u32 race_clock; /* the race's frame counter (game_draw); car.c car_course_update counts the lap time
                                    of the machines only while it is non-zero */
    /* 0x1478 */ u16 vs_wins[4];   /* per player: the VS races won (race kind 0); cleared by game_reset_results */
    /* 0x1480 */ u32 vs_points[4]; /* per player: the VS points (race kind 0); cleared by game_reset_results;
                                      game_update: a non-zero entry of a player ends the VS battle with the winning
                                      scene */
    /* 0x1490 */ s64 start_time; /* OSGetTime when the race started (game_start_race) */
    /* 0x1498 */ s64 pause_time; /* OSGetTime ticks the race was paused (game_draw adds them while game_is_race_over) */
    /* 0x14A0 */ s64 draw_time;  /* OSGetTime at the last game_draw */
    /* 0x14A8 */ u32 count_up_frames; /* argument of the "dummy_count_up" event (main_rel 0x2C768): race kind 2
                                         mirrors its frame count here (negated) */
    /* 0x14AC */ u8 unused_14AC[0x14B8 - 0x14AC]; /* not used by the game */
}; /* size = 0x14B8 (console) */
/* GameSettings.flags (game_add_extra_flags / game_remove_extra_flags set and clear them for the menu modules). */
#define GAME_SETTINGS_FLAG_NO_COUNTDOWN 0x1u /* the race starts at once: no course view, no start countdown and
                                                no starter events (the title module's demo and card races) */
#define GAME_SETTINGS_FLAG_PAUSED 0x2u       /* the race is held: set while the pause menu or a result menu is
                                                open and by operation.c during the slow-motion captions of its
                                                controls replay (game_set_race_ended); sound.c mutes the race
                                                effects (game_race_ended), the story module pauses its script
                                                events */
#define GAME_SETTINGS_FLAG_NO_DRAW 0x4u      /* game_sub_update does not call game_draw */
#define GAME_SETTINGS_FLAG_NO_RESULTS 0x8u   /* no race result screens: sel_static_disp.c's (main_rel 0x14A028)
                                                do nothing, bg_win.c draws no finish messages (game over, the
                                                ticket screen, the story and title modules) */
#define GAME_SETTINGS_FLAG_BOOST_FROM_START 0x10u /* the boost is usable from the first lap (the "ex time" message
                                                     at the start, the HUD's boost bar at once); without it a
                                                     player's boost is ignored until the first lap is done */
#define GAME_SETTINGS_FLAG_NO_CARS 0x20u     /* car.c's car_update_event (main_rel 0x850C4) ignores the block */
#define GAME_SETTINGS_FLAG_NO_GOAL 0x40u     /* no goal check of the machines (car_update_event) */
#define GAME_SETTINGS_FLAG_ROLLING_START 0x100u /* the race starts rolling (car_grid_place_all_speed) */
#define GAME_SETTINGS_FLAG_NO_COURSE_VIEW 0x200u /* the race starts in "race_start", not in "course_view" (the story
                                                    module's races after the first, the restarts) */
#define GAME_SETTINGS_FLAG_A_PAUSES 0x400u   /* the A button opens the pause menu too (never set in this game) */
#define GAME_SETTINGS_FLAG_REPLAY_PLAYBACK 0x800u /* a replay is being played back (game_race_start_init: set with
                                                     GAME_SETTINGS_FLAG_REPLAY while replay_is_playing) */
/* GameSettings.flags: record holds the entry of the race just run (ranking.c). */
#define GAME_SETTINGS_FLAG_RECORD 0x1000u
#define GAME_SETTINGS_FLAG_RACE_RUNNING 0x4000u /* the race code runs: set by the start countdown 4 seconds before
                                                   the start, cleared when a race is set up; with it
                                                   car_update_event only skips the goal check while
                                                   GAME_SETTINGS_FLAG_CAR_UPDATE is already set */
/* the menus' "Restore" setting (VS, Practice): a machine that is out (CAR_FLAG_OUT_OF_RACE) stays in the race; car.c
 * car_rank_update ranks it among the racing ones */
#define GAME_SETTINGS_FLAG_RESTORE 0x8000u
#define GAME_SETTINGS_FLAG_HANDICAP 0x20000u /* the VS "Handicap" setting: the players' machines get stronger the
                                                further the leader is ahead (main_rel 0x331EC) */
#define GAME_SETTINGS_FLAG_TIME_LIMIT 0x40000u /* the race has a time limit (game_set_time_limit before game_init);
                                                  checkpoints give bonus time (main_rel 0x32A40) */
#define GAME_SETTINGS_FLAG_ALL_OUT 0x80000u  /* every machine is out of the race (game_car_is_out) and brakes: the
                                                99-minute race clock limit, the story fail_result_hook until the
                                                scenario has ended */
#define GAME_SETTINGS_FLAG_OWN_SCENE 0x100000u /* the race runs as its own scene, not inside a menu module (game_init
                                                  sets it without a menu heap; the story race set-up) */
#define GAME_SETTINGS_FLAG_CAR_UPDATE 0x200000u /* set by car_update_event while it runs without the goal check
                                                   (cleared again unless it was set before) */
#define GAME_SETTINGS_FLAG_WINNING 0x400000u /* the winning scene follows (a cup's end, or a VS battle in which a
                                                player has points; game_update) */
#define GAME_SETTINGS_FLAG_REPLAY 0x800000u  /* the race is recorded as a replay (race kinds 1 and 2;
                                                game_has_replay) */
#define GAME_SETTINGS_FLAG_TITLE_CARD 0x1000000u /* the race runs behind the title module's card screen
                                                    (SMD_TITLE_CARD; game_is_card_race) */
#define GAME_SETTINGS_FLAG_NO_EFFECTS 0x2000000u /* effect.c starts no machine effects (game_set_effects_enabled(0)
                                                    sets it; game_effects_disabled) */
#define GAME_SETTINGS_FLAG_PRACTICE 0x4000000u /* a practice race (race kind 3, or Practice with laps): no VS points
                                                  or ranking, no replay items in the pause menu, no 99-minute
                                                  limit, the result screen at once */
#define GAME_SETTINGS_FLAG_NO_PAUSE 0x8000000u /* the pause menu cannot be opened (the title module's demo race) */
/* The flags game_init sets for race kind 3. */
#define GAME_SETTINGS_FLAGS_FREE_RUN                                                                       \
    (GAME_SETTINGS_FLAG_PRACTICE | GAME_SETTINGS_FLAG_RESTORE | GAME_SETTINGS_FLAG_NO_GOAL |              \
     GAME_SETTINGS_FLAG_BOOST_FROM_START)

/* g_game_race_kind values (GameSettings.race_kind; game_set_race_kind, sel.c per menu mode). */
#define GAME_RACE_KIND_VS 0          /* VS Battle with 2 to 4 players and at most 4 racers */
#define GAME_RACE_KIND_CUP 1         /* a Grand Prix: GameSettings.cup holds a cup (game_setup_race); "Quitting
                                        Grand Prix." */
#define GAME_RACE_KIND_TIME_ATTACK 2 /* "Quitting Time Attack." (game_menu_input) */
#define GAME_RACE_KIND_FREE_RUN 3    /* Practice without laps (Free Run), or VS Battle with one player
                                        (GAME_SETTINGS_FLAGS_FREE_RUN) */
#define GAME_RACE_KIND_SURVIVAL 4    /* no goal; the race ends once one machine is left racing (never set in
                                        this game) */
#define GAME_RACE_KIND_STORY 5       /* "Quitting this scenario." (the story mode, game_menu_input) */
#define GAME_RACE_KIND_PLAIN 6       /* a race without records or VS points: an AX race, VS with more than 4
                                        racers, Practice with laps, the title and replay races, and a time
                                        attack after its events ended (game_event_time_count_dec) */

/* g_game_main_player_result: the cup result of the main player handed to the winning module by game_prepare_winning
 * (with destroyed_total = the machines he destroyed in the cup). port: on the console it is copied to g_car_race_info +
 * 0xF0 (0xA0 bytes over CarRaceInfo.entries[30], main_player_rank (= its prev_rank) and result_tail); natively
 * GameRacerResult holds a pointer and does not fit there, so it is this object (game_prepare_winning stores
 * main_player_rank itself). */
extern GameRacerResult g_game_main_player_result;

/* g_game_settings (the dtk object is 0x14BC bytes): game.c's race set-up block itself
 * (game_get_settings copies it out); sel_static_disp.c's race result screens read its flags. */
extern GameSettings g_game_settings;

/* Entries of the "GameCalcLight" light list table of the venues (g_bg_game_light_lists, light.c
 * g_light_game_list_vNN per venue; game.c main_rel 0x30054 registers them, car.c's car_disp_event takes the
 * ambient colour of the first light of the course's list). The table is declared once, as
 * g_bg_game_light_lists in main/background.h. */
#define GAME_LIGHT_LIST_NUM 21

/* g_game_result_delay (.bss 0x38200): frames before the race result screens start, counted down by
 * game_race_result_update (60 at the race result, 0 for a replay played back); while it is non-zero the race result
 * screens of sel_static_disp.c (main_rel 0x14A028) do not run the per-frame function of their screen. */
extern u8 g_game_result_delay;

/* g_game_leaving (first word of the 0xA8-byte dtk object at .bss 0x25BA0): set once the race fades out to leave
 * (game_hook_end_race, leaving from the pause menu, main_rel 0x3E62C); while it is set a race hook cannot end the
 * race again, the race states stop acting on input, and most race result screens of sel_static_disp.c do nothing. */
extern s32 g_game_leaving;

/* g_game_unk_3C04 (.bss 0x3C04, inside game.c's block addressed from .bss 0x3C00): cleared by game.c main_rel 0x3B11C
 * at the start of the race result; the time attack name entry of sel_static_disp.c sets it to 0x744 or 0x294.
 * Nothing reads it. */
extern s32 g_game_unk_3C04;

/* Entries of g_game_goal_timers: one per player (the dtk object is 0x14 bytes: game.c keeps more variables
 * after the 4 entries, e.g. s_game_race_over at 0x50F8). */
#define GAME_GOAL_TIMER_NUM 4

/* g_game_goal_timers (right after g_game_settings): per player, the frames of the goal display, counting down
 * (game_goal_timer_step; 480 when the player's machine reaches the goal, 180 in the story mode; 0xFFFF after
 * game_reset_race); bg_win.c fades the goal sprite and the result display by it, and while one of the
 * GameSettings.players entries is non-zero the race result screens of sel_static_disp.c do not run the per-frame
 * function of their screen. */
extern u16 g_game_goal_timers[GAME_GOAL_TIMER_NUM];

/* The "new item unlocked" notice of game.c (g_game_unlock_notice, 0x104 bytes): game_notice_start decides after a
 * Grand Prix whether something was unlocked, stores the kind and starts the notice's two tasks (main_rel
 * 0x2DB50 and 0x2D888 get this block as argument). */
typedef struct GameUnlockNotice {
    /* 0x000 */ u16 tickets; /* the tickets won (game_cup_rewards: by the cup's total ranking); non-zero:
                                game_notice_start shows the notice with kind 0; the story module adds
                                the tickets a cleared chapter earns (story_next_init) */
    /* 0x002 */ u8 part_count;  /* number of parts[] (story module: custom parts earned) */
    /* 0x003 */ u8 pilot_count;  /* number of pilots[] (story module: pilots earned) */
    /* 0x004 */ u8 pilots[4]; /* the story module stores pilot numbers here */
    /* 0x008 */ u16 parts[4]; /* the story module stores custom part numbers here */
    /* 0x010 */ s16 x;        /* the story module sets 320, 200 (place of the notice, inferred) */
    /* 0x012 */ s16 y;
    /* 0x014 */ f32 width;  /* the size of the message box: the text's + 80 (game_notice_setup) */
    /* 0x018 */ f32 height; /* the text's + 60 */
    /* 0x01C */ f32 alpha; /* the fade of the message box and its text: 0 -> 1 in 15 frames, back to 0 at the end */
    /* 0x020 */ char text[0xC0]; /* the message (game_notice_setup) */
    /* 0x0E0 */ u8 timer;  /* frames of the message shown (game_event_notice_update holds it at 119 until the interview
                              module sets 120 when A is pressed while it is 15..120) */
    /* 0x0E1 */ u8 kind;   /* GAME_NOTICE_* (set by game_notice_start) */
    /* 0x0E2 */ u8 active; /* 1 from game_notice_start until the notice ends */
    /* 0x0E3 */ u8 course; /* the course of GAME_NOTICE_STAFF_GHOST (its name is shown), 0xFF: none */
    /* 0x0E4 */ u8 ax_course_num; /* the entries of ax_courses (game_cup_rewards) */
    /* 0x0E5 */ u8 next_chapter; /* the story module stores the chapter after the one cleared (on difficulty 0) */
    union {
        /* 0x0E6 */ u8 ax_courses[6]; /* the AX courses a Grand Prix unlocks (game_cup_rewards; a sixth one would be
                                         overwritten by sound_reward) */
        struct {
            /* 0x0E6 */ u8 pad_0E6[5];
            /* 0x0EB */ u8 sound_reward; /* the sound reward of GAME_NOTICE_SOUND (0 "Mute City", 1 "Big Blue";
                                       progress_set_reward), 0xFF: none (game_init); game_cup_rewards sets 1 in the
                                       class 3 once the first four cups are cleared */
        };
    };
    /* 0x0EC */ u8 replay_unsavable; /* cleared by game_start_race; non-zero: the replay of the race cannot be saved
                               (the "disp_fail_record" event game_event_disp_fail_record says so) */
    /* 0x0ED */ u8 pad_0ED[3];
    /* 0x0F0 */ s32 fail_replay;       /* game_event_disp_fail_record: the replay message is shown */
    /* 0x0F4 */ u32 fail_timer;        /* game_event_disp_fail_record: frames of the message shown */
    /* 0x0F8 */ const char* fail_text; /* game_event_disp_fail_record: the message shown (translated), NULL: not chosen
                                          yet */
    /* 0x0FC */ u8 ghost_unsavable; /* cleared by game_init; non-zero: the ghost of the race cannot be saved
                                       (game_event_disp_fail_record) */
    /* 0x0FD */ u8 pad_0FD[3];
    /* 0x100 */ s32 fail_ghost; /* game_event_disp_fail_record: the ghost message is shown */
} GameUnlockNotice; /* size = 0x104 (console) */
/* GameUnlockNotice.kind: what the notice tells (game_notice_setup). */
#define GAME_NOTICE_TICKETS 0     /* the tickets won (GameUnlockNotice.tickets) */
#define GAME_NOTICE_STAFF_GHOST 1 /* the staff ghost of GameUnlockNotice.course */
#define GAME_NOTICE_STORY 2       /* the story chapter GameUnlockNotice.next_chapter */
#define GAME_NOTICE_SOUND 3       /* the sound reward GameUnlockNotice.sound_reward */
#define GAME_NOTICE_ITEMS 4       /* from 4 on: kind - 4 indexes the pilots, then the parts, then the AX courses */

/* g_game_unlock_notice. */
extern GameUnlockNotice g_game_unlock_notice;

/* Entries of g_game_player_pads (the dtk object is 1 byte plus 3 bytes of padding). */
#define GAME_PLAYER_PAD_NUM 4

/* g_game_player_pads: the controller of each player (game.c 0x402E8 and 0x40368
 * test the buttons of the first g_game_settings.players of them); the menu modules read [0]. */
extern u8 g_game_player_pads[GAME_PLAYER_PAD_NUM];

/* GameRacerMachine (a racer's machine as game_set_players_from_records takes it) is defined in main/archive.h with
 * CustomMachine. */

/* g_game_replay_start_func: called after a replay was loaded into the replay
 * buffer and its machines were restored (the title module's operation.c and the replay module set
 * it; operation.c also calls it itself). */
typedef void (*GameReplayStartFunc)(void);
extern GameReplayStartFunc g_game_replay_start_func;

/* Entries of g_game_extra_gma: the archives "init/ptnfz", "init/sel", "init/race", "init/custom",
 * "init/operation", "init/operation_us", "init/story" (the dtk object g_game_extra_gma is 0x54 bytes:
 * the models, the DVD entry numbers and the textures of the 7 archives). */
#define GAME_EXTRA_GMA_NUM 7
#define GAME_EXTRA_GMA_PTNFZ 0
#define GAME_EXTRA_GMA_SEL 1
#define GAME_EXTRA_GMA_RACE 2
#define GAME_EXTRA_GMA_CUSTOM 3
#define GAME_EXTRA_GMA_OPERATION 4
#define GAME_EXTRA_GMA_OPERATION_US 5
#define GAME_EXTRA_GMA_STORY 6

/* g_game_extra_gma: model archives loaded on demand by game_load_extra_gma(index) and
 * freed by game_free_extra_gma(index) (NULL: not loaded); the title module's operation.c loads its models
 * (controls explanation, license cards) into entry 4 with the Japanese language and into entry 5 with the
 * others. */
extern Gma* g_game_extra_gma[GAME_EXTRA_GMA_NUM];

/* Entries of g_game_aram_marks (the dtk object g_game_aram_marks is 0x20 bytes). */
#define GAME_ARAM_MARK_NUM 8

/* g_game_aram_marks: ARAM addresses (load_get_aram_next) recorded by the menu
 * modules between their load requests, so that later requests can start from them again (the sel
 * module records [0] after the machine archive, [1]/[2] after the course data and [3] after the
 * race data, and restarts from [0] with load_request_aram_next). */
extern u32 g_game_aram_marks[GAME_ARAM_MARK_NUM];

/* ProfileWork.flags */
#define PROFILE_FLAG_TO_SEL 0x80000000u    /* leave the module for the menu (MD_SEL) once nothing runs */
#define PROFILE_FLAG_TO_MOVIE 0x40000000u  /* switch to the movie mode (a pilot's ending movie) */
#define PROFILE_FLAG_KEEP 0x20000000u      /* when set, the next start of the module keeps the state
                                              and opens the pilot's page (tested and cleared by
                                              profile_prolog; no code of the game sets it) */
#define PROFILE_FLAG_NO_WAIT 0x10000000u   /* animations do not block input (no code sets it) */

/* ProfileWork.anim_flags: the running screen animation (profile.c starts one with its time going
 * from 0 by anim_step until it reaches anim_end). */
#define PROFILE_ANIM_ACTIVE 0x80000000u
#define PROFILE_ANIM_RIGHT 0x40000000u    /* the pilot list moves to the next pilot */
#define PROFILE_ANIM_LEFT 0x20000000u     /* the pilot list moves to the previous pilot */
#define PROFILE_ANIM_OPEN 0x10000000u     /* the screen slides in */
#define PROFILE_ANIM_CLOSE 0x08000000u    /* the screen slides out */
#define PROFILE_ANIM_PILOT 0x04000000u    /* the pilot model fades in */
#define PROFILE_ANIM_SCROLL 0x02000000u   /* the biography scrolls by a line */
#define PROFILE_ANIM_NO_WAIT 0x00000001u  /* input is accepted while it runs */

/* ProfileWork.load_state: the pilot models of a pilot's page. */
#define PROFILE_LOAD_NONE 0    /* nothing requested */
#define PROFILE_LOAD_LOADING 1 /* the pilot archives are requested */
#define PROFILE_LOAD_LOADED 2  /* the archives have arrived (load_func) */
#define PROFILE_LOAD_CREATED 4 /* the pilot models and their tasks exist */

/* One pilot model of the profile module: a SelCar loaded from a pilot archive (sel_rob_arc_path). */
typedef struct ProfileCar {
    /* 0x000 */ char* arc_path; /* the archive (sel_rob_arc_path's static buffer) */
    /* 0x004 */ s16 load_slot;  /* its load request, -1: none */
    /* 0x006 */ u8 pad_006[2];
    /* 0x008 */ SelCar car;
} ProfileCar; /* size = 0x4E8 (console) */

/* g_profile_work (0x140C bytes): the state of the profile module (fze.profile.rel)
 * that outlives the module (it lies in game.c's .bss; only the profile module uses it). profile.c
 * clears it when the module starts, unless PROFILE_FLAG_KEEP is set. */
typedef struct ProfileWork {
    /* 0x000 */ s16 wait_step; /* step of the pilot's idle motion cycle (0..7) */
    /* 0x002 */ u8 pad_002[2];
    /* 0x004 */ u32 flags;     /* PROFILE_FLAG_* */
    /* 0x008 */ s16 player;    /* controller port (RaceSetup.main_port when the module starts) */
    /* 0x00A */ s16 language;  /* g_language when the module was entered */
    /* 0x00C */ s16 pilot;     /* the pilot shown, -1: none yet */
    /* 0x00E */ s16 bio_line;  /* first line of the biography shown */
    /* 0x010 */ Vec eye;       /* camera of the machine view */
    /* 0x01C */ Vec at;
    /* 0x028 */ s16 rot_x;     /* rotation of the machine model in degrees (0..360) */
    /* 0x02A */ s16 rot_y;
    /* 0x02C */ s32 hide_text; /* machine viewer: the texts are hidden (Z toggles) */
    /* 0x030 */ s16 color;     /* colour variant shown (0..3) */
    /* 0x032 */ u8 pad_032[2];
    /* 0x034 */ Vec pilot_eye; /* camera of the pilot view */
    /* 0x040 */ Vec pilot_at;
    /* 0x04C */ u32 anim_flags; /* PROFILE_ANIM_* */
    /* 0x050 */ s16 anim_step;
    /* 0x052 */ s16 anim_time;
    /* 0x054 */ s16 anim_end;
    /* 0x056 */ u8 pad_056[2];
    /* 0x058 */ s16 load_state; /* the pilot models: PROFILE_LOAD_* */
    /* 0x05A */ s16 load_call;  /* the load_request_call of load_func, -1: none */
    /* 0x05C */ u32 model_size; /* size of the pilot archives (SEL_ROB_ARC_*; 0x80000000: the full
                                   model) and first mask of car 0x8F198 */
    /* 0x060 */ u32 model_mask; /* second mask of car 0x8F198 */
    /* 0x064 */ LoadRequestFunc load_func; /* called once the archives are loaded */
    /* 0x068 */ void* load_arg;
    /* 0x06C */ ProfileCar pilot_car;                        /* the pilot */
    /* 0x554 */ ProfileCar variant_cars[SEL_VARIANT_NUM + 1]; /* its extra models
                                                                (sel_machine_get_variant; the last one
                                                                is not used) */
} ProfileWork; /* size = 0x140C (console) */

extern ProfileWork g_profile_work;

/* g_sel_own_panel_x / g_sel_own_panel_y (g_sel_own_panel_x / g_sel_own_panel_y, s16 each): the centre of the
 * arcade player's own panel on the challenger screens; the sel module's panel display (sel 0x1D314) sets
 * them while that panel shows no entry yet. Nothing else in the program references them. */
extern s16 g_sel_own_panel_x;
extern s16 g_sel_own_panel_y;

/* One lap time of GamePlayerTimes. */
typedef struct GameLapTime {
    /* 0x0 */ u32 frames; /* compared together with frac to find the best lap */
    /* 0x4 */ f32 frac;
    /* 0x8 */ u8 min;
    /* 0x9 */ u8 sec;
    /* 0xA */ u16 msec;
} GameLapTime; /* size = 0xC */

#define GAME_PLAYER_LAP_NUM 8

/* The race times of one player (g_game_player_times; game.c main_rel 0x3F0D8 returns it): on the console a copy
 * of the whole CarCourse (0x1FC bytes, main/car.h) of the player's machine, made when it reaches the goal (main_rel
 * 0x32A40). port: CarCourse holds pointers, so natively only the part from rank on is copied (game_copy_player_times);
 * the offsets are the console ones of both structures. */
typedef struct GamePlayerTimes {
    /* 0x000 */ u8 unused_000[0x115]; /* not used by the game; port: not copied (the course segment and track nodes
                                         of CarCourse) */
    /* 0x115 */ u8 rank; /* the player's place in the race (sel_static_disp.c main_rel 0x149FB4 returns it for
                            the result screens) */
    /* 0x116 */ u8 unk_116;
    /* 0x117 */ u8 best_lap_index; /* CarCourse.best_lap: the lap of best_lap */
    /* 0x118 */ s32 laps_done;     /* CarCourse.laps_done: the laps completed */
    /* 0x11C */ s32 line_crossings;
    /* 0x120 */ u8 unused_120[0x160 - 0x120]; /* not used by the game; port: not copied (track nodes and the last
                                                 safe position) */
    /* 0x160 */ GameLapTime lap;              /* CarCourse.lap_times[0]: the lap being run */
    /* 0x16C */ GameLapTime laps[GAME_PLAYER_LAP_NUM]; /* the laps run (main_rel 0x3F114 returns how many) */
    /* 0x1CC */ GameLapTime best_lap;
    /* 0x1D8 */ GameLapTime total;
    /* 0x1E4 */ GameLapTime race_time; /* CarCourse.race_time */
    /* 0x1F0 */ Vec prev_pos;
} GamePlayerTimes; /* size = 0x1FC (console) */

#define GAME_PLAYER_TIMES_NUM 4

/* g_game_player_speed (.bss 0x26304): the speed of each player's machine in km/h (the
 * race information of sel_static_disp.c prints it). */
extern f32 g_game_player_speed[GAME_PLAYER_TIMES_NUM];
/* g_game_player_times (.bss 0x26314): the lap times of each player. */
extern GamePlayerTimes g_game_player_times[GAME_PLAYER_TIMES_NUM];
/* g_game_screen_destroyed (.bss 0x26B04; the dtk object is 0x14 bytes): per screen, the machines its player's machine
 * destroyed in the race (Car.ko_count, at most 30; set at the goal); sel_static_disp.c shows it as icons (ones as small
 * icons, tens as larger ones). */
extern u8 g_game_screen_destroyed[GAME_PLAYER_TIMES_NUM];
/* g_game_screens_at_goal (first byte of the 0x2E-byte dtk object at .bss 0x26B1E): bit n: the machine of screen n
 * reached the goal (game_car_update); screen n shows the race information of sel_static_disp.c (main_rel 0x1420E0)
 * and bg_win.c the goal display. */
extern u8 g_game_screens_at_goal;

/* ------------------------------------------------------------------------------------------------
 * game.c's globals and functions
 * --------------------------------------------------------------------------------------------- */

struct Car;

/* g_game_race_kind (.data 0x5B7C, initially 1): the kind of the next race
 * (game_set_race_kind); game_setup_race copies it to GameSettings.race_kind. game_init sizes the race heaps
 * by it (GAME_RACE_KIND_VS, _TIME_ATTACK, _STORY) and allocates the capture buffer for GAME_RACE_KIND_CUP. */
extern u8 g_game_race_kind;

/* g_game_player_num (.bss 0x3C00): the number of players of the race (game_set_players);
 * stcoli.c reads it too. */
extern u8 g_game_player_num;

/* g_game_race_state (.bss 0x3C2A): game.c's race state (an SMD_GAME_* value, -1 before the race; game_update compares
 * it with SMD_GAME_RACE_START .. SMD_GAME_RACE_RESULT; game_get_race_state); stcoli.c reads it. */
extern s16 g_game_race_state;

/* g_game_hook_stopped (.bss 0x25B9C): set while the last race hook returned GAME_HOOK_STOP (game_update); stcoli.c
 * reads it. */
extern s32 g_game_hook_stopped;

/* Bits per screen (bit n: screen n) that game_car_stopped sets when the screen's machine stops out of the race, by
 * the reason: g_game_screens_out_race_over CAR_FLAG_RACE_OVER, g_game_screens_out_no_input CAR_FLAG_NO_INPUT,
 * g_game_screens_out_off_course CAR_FLAG_OFF_COURSE (.bss 0x26B18 .. 0x26B1A); bg_win.c picks the finish display by
 * them (main_rel 0x15C36C, 0x15DFD4); game_reset_race clears them. */
extern u8 g_game_screens_out_race_over;
extern u8 g_game_screens_out_no_input;
extern u8 g_game_screens_out_off_course;

/* g_game_record (.bss 0x25CD0): the time attack record of the course of the race
 * (GameProgress.records, or a scratch record for a course outside the cups; game_setup_course).
 * sel_static_disp.c's name entry writes the new record's name into its ranking (it calls the pointer
 * s_sel_name_record_list there). */
extern ProgressRecord* g_game_record;

/* The custom machines of the players (game_get_custom_machines). */
#define GAME_CUSTOM_MACHINE_NUM 4

/* What the race hooks (GameSettingsHook) return. */
#define GAME_HOOK_SKIP 0x1u /* game_update skips the rest of its frame */
#define GAME_HOOK_END 0x2u  /* the race ends (fade out, next mode GameSettings.next_mode) */
#define GAME_HOOK_STOP 0x4u /* g_game_hook_stopped is set for the frame */

/* A set-up function a menu module hands to game_sub_start: called with g_game_settings when the race is
 * set up (main_rel 0x30054); it may install the hooks. */
typedef void (*GameSetupFunc)(GameSettings* settings);

/* A menu widget of the race (the race's pause / result menus; game.c's own one is drawn by the
 * "GameMenuWidgetDisp" event, game_menu_widget_draw). game_menu_widget_init sets one up; stcoli.c's main_rel 0x2EBB8
 * sets one up too. A field the game does not use is unused_<offset>. */
typedef struct GameMenuWidget {
    /* 0x00 */ u8 kind;
    /* 0x01 */ u8 cursor; /* the answer chosen with left / right (0: the left one, YES; 1: the right one) */
    /* 0x02 */ u8 prev_cursor; /* the cursor of the last update (game_menu_widget_update plays the cursor sound when
                                  it changes) */
    /* 0x03 */ u8 flags; /* GAME_MENU_WIDGET_* */
    /* 0x04 */ const char* text; /* the question (translated; game_menu_open: "Quitting Replay. OK?") */
    /* 0x08 */ f32 fade;
    /* 0x0C */ f32 z; /* the depth of the box (the text 0.001 in front) */
    /* 0x10 */ f32 x; /* 320 (the screen centre) */
    /* 0x14 */ f32 y; /* 240 */
    /* 0x18 */ f32 width; /* the size of the box: the question's text + 150, at least 360 (kind 2: 200 x 200) */
    /* 0x1C */ f32 height;
    /* 0x20 */ void* unk_20; /* kind 1: while it is set game_menu_widget_draw draws no sized frame */
    /* 0x24 */ u8 unused_24[4]; /* not used by the game */
    union {
        struct {
            /* 0x28 */ GXColor color2; /* the colour of the left answer ("YES") */
            /* 0x2C */ GXColor color;  /* the colour of the right answer ("NO") */
        };
        /* 0x28 */ GXColor answer_colors[2]; /* kind 2: "YES", "NO" (game_menu_widget_draw_question) */
    };
} GameMenuWidget; /* size = 0x30 */
/* GameMenuWidget.flags */
#define GAME_MENU_WIDGET_SHOWN 0x1u  /* shown (the fade goes up, else down) */
#define GAME_MENU_WIDGET_OK 0x2u     /* answered with the left answer (YES) */
#define GAME_MENU_WIDGET_CANCEL 0x4u /* answered with the right answer, B or START */

/* The items of the pause menu (bit n of the menu argument of game_menu_open shows item n; s_game_menu_texts). */
#define GAME_MENU_ITEM_CONTINUE 0
#define GAME_MENU_ITEM_NEXT 1 /* "Proceed to Next" */
#define GAME_MENU_ITEM_NEXT2 2 /* "Proceed to Next" (a second item with the same text) */
#define GAME_MENU_ITEM_RETRY 3
#define GAME_MENU_ITEM_MISSION 4 /* "Mission Display" */
#define GAME_MENU_ITEM_SETTINGS 5
#define GAME_MENU_ITEM_SELECT_COURSE 6
#define GAME_MENU_ITEM_REPLAY 7
#define GAME_MENU_ITEM_SAVE_REPLAY 8
#define GAME_MENU_ITEM_SAVE_GHOST 9
#define GAME_MENU_ITEM_STATUS 10
#define GAME_MENU_ITEM_FORCE_WIN 11
#define GAME_MENU_ITEM_RESET 12
#define GAME_MENU_ITEM_QUIT 13

void game_event_dummy_count_up(void* arg);
void game_color_step(GXColor* color, const GXColor* target, s32 step);
void game_event_replay_exit_gap(void* arg);
s32 game_replay_pause_hook(GameSettings* settings);
void game_cup_rewards(void);
void game_event_disp_fail_record(void* arg);
void game_notice_setup(GameUnlockNotice* notice);
void game_event_notice_draw(void* arg);
void game_event_notice_update(void* arg);
s32 game_menu_open(u32 menu, u8 kind);
s32 game_menu_input(void);
void game_event_menu_disp(void* arg);
void game_menu_update(void);
void game_event_car_status_check(void* arg);
void game_end_race(void);
void game_event_setting_gap(void* arg);
void game_event_next_stage_gap(void* arg);
void game_event_restart_gap(void* arg);
void game_record_time_attack(s32 race);
void game_result_menu_open(void);
void game_setup_course(void);
void game_create_cars(void);
void game_prepare_winning(s32 to_winning);
s32 game_race_over_update(void);
void game_event_to_gameover(void* arg);
void game_calc_pilot_points(GameRacerResult* result, struct Car* car);
void game_store_racer_result(struct Car* car);
void game_car_stopped(struct Car* car, s8 player);
s32 game_car_is_out(struct Car* car);
void game_car_new_lap(struct Car* car, s8 player);
void game_car_update(struct Car* car);
void game_car_hook(struct Car* car);
s32 game_hook_check_race_end(GameSettings* settings);
void game_menu_handle(void);
void game_pick_cpu_machines(u8* machines, s8 first, s8 count, s32 mode);
void game_preload_cup_machines(void);
void game_set_custom_machine(u8 player, const CustomMachine* machine);
void game_event_sound_init(void* arg);
void game_event_sound_update(void* arg);
void game_event_sound_kill(void* arg, s32 reason);
void game_sound_kill_dummy(void);
void game_event_time_count_dec(void* arg);
void game_setup_racers(void);
void game_reset_race(void);
void game_start_race(void);
void game_init(void);
CustomMachine* game_get_custom_machines(void);
void game_clear_custom_machines(void);
void game_update(void);
void game_draw(void);
void game_exit(void);
void game_course_intro_init(void);
void game_course_intro_update(void);
void game_course_intro_exit(void);
void game_customize_init(void);
void game_customize_update(void);
void game_customize_exit(void);
void game_course_view_init(void);
void game_course_view_update(void);
void game_course_view_exit(void);
void game_event_start_countdown(void* arg);
void game_race_start_init(void);
void game_race_start_update(void);
void game_race_start_exit(void);
void game_race_init(void);
void game_race_update(void);
void game_race_exit(void);
void game_race_result_init(void);
void game_race_result_update(void);
void game_race_result_exit(void);
void game_fail_result_init(void);
void game_fail_result_update(void);
void game_fail_result_exit(void);
void game_over_init(void);
void game_over_update(void);
void game_over_exit(void);
void game_pilotpoint_init(void);
void game_pilotpoint_update(void);
void game_pilotpoint_exit(void);
void game_ticket_init(void);
void game_ticket_update(void);
void game_ticket_exit(void);
void game_set_cpu_racers(u8 count, const u8* machines, const u8* color_bits, const u32* model_flags);
void game_set_players(u8 count, const u8* machines, const u8* color_bits, const u32* model_flags);
void game_set_players_from_records(u8 count, const GameRacerMachine* records);
void game_setup_race(GameSettings* settings, u8 laps, u8 bonus_laps, u8 course, u8 next_mode, u8 racers,
                     u32 flags);
void game_set_demo_player_models(u8 value);
void game_get_settings(GameSettings* out);
void game_set_race_kind(u8 kind);
s32 game_is_race_over(void);
void game_sub_start(GameSetupFunc func, u8 main_heap);
s32 game_sub_update(void);
void game_sub_set_exit_func(GameSetupFunc func);
s16 game_get_race_state(void);
GamePlayerTimes* game_get_player_times(u8 player, f32* speed, u8* count);
u8 game_get_laps(void);
u8 game_get_race_kind(void);
s32 game_is_race_over_dup(void);
s32 game_race_ended(void);
s32 game_get_spare_machines(void);
u8 game_get_course(void);
u8 game_get_racer_machine(u8 racer);
u8 game_get_racer_color_bit(u8 racer);
u8 game_get_racer_slider(u8 racer);
s32 game_get_player_at_rank(u8 rank);
void game_set_time_limit(u16 time, u16 bonus0, u16 bonus1, u16 bonus2, u16 bonus3, u8 bonus_lap_dec);
void game_request_racer_machines(void);
void game_calc_total_ranking(void);
void game_request_player_machines(void);
void game_load_call_mark_aram(void* arg);
s32 game_get_state_timer(void);
u8 game_get_ranked_racer_num(void);
void game_set_target_time(u32 time);
void game_set_booster_points(u8 first, u32 points);
void game_set_points_bonus(u8 bonus);
void game_set_top_speed_base(u16 speed);
u8 game_get_player_count(void);
s32 game_is_own_scene_or_replay(void);
void game_end_now(void);
void game_reset_arrows(void);
void game_event_arrow_draw(void* arg);
void game_wait_loading(void);
s32 game_get_sub_heap(void);
void game_set_race_ended(s32 ended);
u16 game_get_countdown(void);
void game_set_effects_enabled(s32 enabled);
u32 game_has_replay(void);
u8 game_is_race_active(void);
u32 game_is_rolling_start(void);
u32 game_is_card_race(void);
u32 game_effects_disabled(void);
u8 game_get_class(void);
void game_add_extra_flags(u32 flags);
void game_remove_extra_flags(u32 flags);
void game_reset_results(void);
struct EventList;
void game_notice_start(struct EventList* list, struct EventList* list2);
void game_notice_start_in_race(void);
s32 game_is_diamond_cup_unlockable(void);
s32 game_is_master_class_unlockable(void);
s16 game_get_venue_ctgr(s32 course);
s32 game_a_pressed(void);
s32 game_start_pressed(void);
void game_clear_captures(void);
void game_capture_start(u32 frames);
u8 game_get_capture_count(void);
u32 game_get_capture_aram_addr(void);
s32 game_get_state_frame(void);
u8 game_is_gap_waiting(void);
void game_load_common_models(void);
void game_request_efcmdl(void);
void game_load_efcmdl(void);
void game_free_efcmdl(void);
void game_request_extra_gma(s32 index);
void game_request_model_files(s32 index, const char* base);
void game_load_extra_gma(s32 index);
void game_load_model_files(s32 index, const char* base);
void game_free_extra_gma(s32 index);
void mot_name_list_relocate(MotNameList* list);
const char* mot_name_list_get(const MotNameList* list, u32 index);
s32 mot_name_list_find(const MotNameList* list, const char* name);
void game_menu_widget_init(GameMenuWidget* widget);
void game_menu_widget_update(GameMenuWidget* widget);
void game_menu_widget_draw_question(GameMenuWidget* widget);
void game_menu_widget_draw(GameMenuWidget* widget);
u8* game_get_mission_state(void);
s32 game_get_rival(void);
s32 game_is_paused(void);
/* port (docs/WIDESCREEN.md; not in the original): TRUE while a race scene is shown whose picture may be widened for
 * an ultrawide screen (a race is set up and in its course intro, course view, start, race or result state). */
BOOL game_port_wide_scene(void);

#endif
