/* story_mode.h - the declarations of the story mode module (fze.story.rel, "story_mode.c"): the chapter select,
 * the mission screen, the story races, the rewards and the movies between them, and the scenario scripts that
 * drive the story races (their commands STORY_CMD_* / STORY_TRG_* / STORY_ACT_* and structures). Used by
 * story_mode.c and by the module table (dol/modules.c, story_prolog / story_epilog).
 *
 * The module runs one submode ("scene") at a time (SMD_STORY_TOP .. SMD_STORY_BOTTOM, main/_prolog.h);
 * main.rel's driver calls the scene's update and exit functions, story_scene_start starts the scene of
 * the current submode:
 *   START        picks the first chapter not cleared yet (first start of the module);
 *   SEL_SCN      the chapter select: chapter (left / right), then difficulty, A starts, B leaves;
 *   OPENING      plays the chapter's "before" movie (movie mode), then MISSION;
 *   MISSION      the mission screen of the chapter (course preview, mission text);
 *   CAR_SETTING  hands over to the sel module's machine settings, which comes back to RACE_START;
 *   RACE_START   sets up the race and starts the chapter's scenario script; RACE runs it;
 *   RACE_RESULT  stores the best time; NEXT gives the rewards of a first clear;
 *   MOVIE        plays the chapter's "after" movie; ENDING the ending (after chapter 9);
 *   AFT_ENDING / GAMEOVER.
 *
 * The story state that survives the module (the chapter, difficulty, controller, the submode to come
 * back to, ...) lives in main.rel's g_race_mode (main/burner.h): kind = chapter, level = difficulty,
 * main_port = controller port, save_state = memory card save state (1 requested, 2 saving), machine,
 * start_submode = the submode the module starts with when it is loaded again (after the movie or sel module).
 * How the menu modules are loaded and linked: docs/ARCHITECTURE.md "Menu modules". */
/* Subsystem document: docs/game/menus.md */
#ifndef FZGX_STORY_STORY_MODE_H
#define FZGX_STORY_STORY_MODE_H

#define UNIT_story_story_mode

#include "game.h"

struct GameSettings;

/* Chapters: 0 the prologue, 1..9. */
#define STORY_CHAPTER_NUM 10
/* Difficulties (g_race_mode.level): 0..2 (GameProgress.story). */
#define STORY_LEVEL_NUM 3
/* Text languages of the chapter table (the US game has the English text in all of them). */
#define STORY_LANG_NUM 5
/* Scenario scripts of a chapter (StoryChapter.scripts). */
#define STORY_SCRIPT_NUM 4

/* ---- the scenario scripts ------------------------------------------------------------------------ */

/* A chapter's scenario scripts ("Scenario", story_script_main) drive its story race: the set-up of the
 * race, the computer machines, timers, the course objects, the mission result. A script is a list of
 * groups, each group some triggers (conditions, STORY_CMD_TRIGGER*) followed by the actions that run
 * when all of them hold (STORY_CMD_ACTION); STORY_CMD_END ends the script. A group whose triggers
 * include a "once" trigger runs only once: the triggers of a group that ran are marked done
 * (StoryScriptState.done) and a done trigger never holds again. */

/* StoryScriptCmd.kind */
#define STORY_CMD_TRIGGER_ONCE 0     /* a trigger that is marked done when its group runs */
#define STORY_CMD_TRIGGER 1          /* a trigger tested every time */
#define STORY_CMD_TRIGGER_NOT_ONCE 2 /* negated STORY_CMD_TRIGGER_ONCE */
#define STORY_CMD_TRIGGER_NOT 3      /* negated STORY_CMD_TRIGGER */
#define STORY_CMD_ACTION 4
#define STORY_CMD_END 5

/* StoryScriptCmd.op of the triggers (story_script_trigger). Comparisons use STORY_CMP_*. */
/* (*var & args[2]) != 0 is args[1]; var args[0]: STORY_VAR_*, STORY_VAR_NONE (holds) */
#define STORY_TRG_FLAGS 0
#define STORY_TRG_COUNTER 1     /* counters[args[0]] compared (args[1]) with args[2] */
#define STORY_TRG_RACE_STATE 2  /* the race state (game_get_race_state) is SMD_GAME_RACE: the race is on */
#define STORY_TRG_PLAYER_AT_GOAL 3 /* a player has reached the goal (GameSettings.player_states[0] is not 0) */
#define STORY_TRG_PLAYER_TOP 4  /* the racer at the player's rank has rank 0 */
/* args[0] 0: machine args[1] has CAR_FLAG_NO_INPUT; 1: Car.ko_count of the player >= args[1] */
#define STORY_TRG_CAR 5
#define STORY_TRG_NO_PLAYER_RACING 6 /* no player is still racing (GameSettings.player_states[1] is 0) */
/* timers[args[0]] (8: the player's race time in ms against args[2] frames) compared (args[1]) with args[2] */
#define STORY_TRG_TIMER 7
#define STORY_TRG_PHYS 8      /* physics objects of kind args[1] (STORY_PHYS_*) */
#define STORY_TRG_CAR_SPEED 9 /* the speed of machine args[0] compared (args[1]) with value */
/* squared distance from machine args[0] to *ptr (args[1] 0: the player) compared (args[2]) with value * value */
#define STORY_TRG_CAR_NEAR 10
/* the track node of machine args[0] (args[1] 0: compared (args[2]) with args[3], 1: with *ptr, 2: the node is
 * args[3] and its position compared with value) */
#define STORY_TRG_CAR_TRACK 11
/* Car.energy (args[1] 0) or the rank (1) of machine args[0] compared (args[2]) with value */
#define STORY_TRG_CAR_VALUE 12
#define STORY_TRG_CAR_FLAGS 13 /* (Car.flags of machine args[0] & args[2]) != 0 is args[1] */
#define STORY_TRG_PAD 14       /* the player pressed (args[0]) 0: A or B, 1: A, 2: B */
/* the lap of the racer at the rank of machine args[0] compared (args[1]) with args[2] */
#define STORY_TRG_CAR_LAP 15
#define STORY_TRG_LEVEL 16 /* the difficulty compared (args[0]) with args[1] */
#define STORY_TRG_GHOST 17 /* the staff ghost (ghost_get_result) is args[0] */

/* StoryScriptCmd.op of the actions (story_script_action). */
/* args[0] 0: timers[args[1]] = args[2], 1: += args[2], 2: stop (args[2] != 0) or run timer args[1]; args[1]
 * STORY_TIMER_ALL: all of them */
#define STORY_ACT_TIMER 0
#define STORY_ACT_RACE_PARAM 1   /* a race set-up parameter: args[0] STORY_RACE_PARAM_*, value args[1] */
#define STORY_ACT_RACE_SETUP 2   /* sets the race up with the parameters (game_setup_race, game_set_time_limit) */
#define STORY_ACT_RACERS_CLEAR 3 /* clears the racer lists */
#define STORY_ACT_PAD 4          /* the player's controller port: *(u8*)ptr */
/* args[0] 0/2: the player's machine, 1/3: a computer machine (2/3 with STORY_RACER_FLAG_COMMON_MODEL): machine
 * args[1], colour args[2] */
#define STORY_ACT_RACER_ADD 5
#define STORY_ACT_RACERS_SET 6 /* hands the racer lists to game.c (game_set_players, game_set_cpu_racers) */
#define STORY_ACT_PHYS_FLAGS 7 /* flags of physics objects (STORY_PHYS_FLAGS_*) */
/* a parameter of machines args[0] (STORY_CARS_*): args[1] STORY_CAR_PARAM_*, mode args[2] (STORY_SET_*), value
 * (STORY_VALUE_DEFAULT: the machine's default) */
#define STORY_ACT_CAR_PARAM 8
#define STORY_ACT_CAR_FLAGS 9     /* Car.flags of machines args[0]: STORY_BITS_* args[1], value args[2] */
#define STORY_ACT_MODEL_FLAGS 10  /* SelMachineModel.flags of machines args[0]: STORY_BITS_* args[1], value args[2] */
#define STORY_ACT_MODEL_COLOR 11  /* material colour args[1] of the models of machines args[0] */
#define STORY_ACT_CAR_PLACE 12    /* places machine args[0] (car_place_on_course: speed args[2], x value, z args[1]) */
#define STORY_ACT_CAR_PLACE_AT 13 /* places machine args[0] args[1] along the course (speed args[2], across value) */
#define STORY_ACT_CPU_MODE 14     /* CarCpu of machines args[0]: args[1] STORY_CPU_*, or the scripted mode (0: none) */
#define STORY_ACT_RACE_MODE 15    /* g_race_mode.rival (args[0] 0) or show_ranks (1) = args[1] */
#define STORY_ACT_CAR_RESET 16    /* coli_car_fall_off on machine args[0], keeping its motion */
#define STORY_ACT_LINKS 17        /* g_story_links.timer .. bg_time_offset (args[0] 0..5) */
#define STORY_ACT_PLAYERS_CPU 18  /* args[0] != 0: the computer drives the players' machines, 0: back to the players */
#define STORY_ACT_CAMERA 19       /* args[0] 0: camera_set_kind(0, args[1]) */
#define STORY_ACT_COUNTER 20      /* args[0] 0: counters[args[1]] = args[2], 1: += args[2]; args[1] 8: all of them */
/* a flag word args[1] (STORY_VAR_*, STORY_VAR_SETTINGS or STORY_ARG_PTR): STORY_BITS_* args[0], value args[2] */
#define STORY_ACT_FLAGS 21
/* args[0] 0: sound effect args[1], 1: music args[1] on stream args[2], 2: g_sound_bgm_flags |= args[1] */
#define STORY_ACT_SOUND 22
#define STORY_ACT_OVERLAY 23       /* a full-screen colour overlay (STORY_OVERLAY_*), fade speed value */
#define STORY_ACT_RACE_CLASS 24    /* g_race_setup.race_class = args[0] */

/* Comparisons of the triggers (story_script_cmp_int / story_script_cmp_float): value cmp reference. */
#define STORY_CMP_EQ 0
#define STORY_CMP_NE 1
#define STORY_CMP_GE 2
#define STORY_CMP_GT 3
#define STORY_CMP_LE 4
#define STORY_CMP_LT 5

/* Flag words of STORY_TRG_FLAGS / STORY_ACT_FLAGS. */
#define STORY_VAR_RESULT 0   /* StoryScriptState.result */
#define STORY_VAR_FLAGS 1    /* StoryScriptState.flags */
#define STORY_VAR_SETTINGS 2 /* STORY_ACT_FLAGS: GameSettings.flags of the race */
#define STORY_VAR_NONE (-1)  /* STORY_TRG_FLAGS: no flag word, the trigger holds */

/* The bit operations of STORY_ACT_CAR_FLAGS, STORY_ACT_MODEL_FLAGS and STORY_ACT_FLAGS. */
#define STORY_BITS_SET 0     /* = value */
#define STORY_BITS_ON 1      /* |= 0x80000000 >> value */
#define STORY_BITS_OFF 2     /* &= ~(0x80000000 >> value) */
#define STORY_BITS_OR 3      /* |= value */
#define STORY_BITS_AND_NOT 4 /* &= ~value */

/* Machine selections of the actions on machines (args[0]); otherwise one machine index. */
#define STORY_CARS_ALL 99     /* every racer */
#define STORY_CARS_ENEMIES 98 /* every racer but machine 0 */

/* STORY_ACT_CAR_PARAM modes and parameters. */
#define STORY_SET_NONE 0
#define STORY_SET 1
#define STORY_SET_ADD 2
#define STORY_SET_SUB 3
#define STORY_CAR_PARAM_MASS 0         /* Car.mass (default: CarParam.stats[CAR_PARAM_WEIGHT]) */
#define STORY_CAR_PARAM_ACCELERATION 1 /* Car.acceleration (default: CarParam.stats[CAR_PARAM_ACCELERATION]) */
#define STORY_CAR_PARAM_TOP_SPEED 2    /* Car.top_speed (default: CarParam.stats[CAR_PARAM_TOP_SPEED]) */
#define STORY_CAR_PARAM_GRID 3         /* car_grid_place_all_speed(value) */
#define STORY_CAR_PARAM_GRIP_LIMIT 4   /* Car.grip_limit (default: CarParam.stats[CAR_PARAM_GRIP_LIMIT]) */
/* Car.side_grip_strength; its default is CarParam.stats[CAR_PARAM_SLIDE_GRIP_LIMIT], the slot of Car.slide_grip_limit
 * (coli_car_set_param copies CAR_PARAM_SIDE_GRIP_STRENGTH into side_grip_strength) */
#define STORY_CAR_PARAM_SIDE_GRIP_STRENGTH 5
#define STORY_CAR_PARAM_DAMAGE 6         /* coli_car_damage(car, value) */
#define STORY_CAR_PARAM_TURN_TORQUE 7    /* Car.turn_torque (default: CarParam.stats[CAR_PARAM_TURN_TORQUE]) */
#define STORY_CAR_PARAM_THROTTLE_DECAY 8 /* Car.throttle_decay (default: CarParam.stats[CAR_PARAM_THROTTLE_DECAY]) */
/* Car.energy, the energy (mode STORY_SET: also its top Car.energy_max; default 100 / the top) */
#define STORY_CAR_PARAM_ENERGY 9
/* StoryScriptCmd.value of STORY_ACT_CAR_PARAM: take the machine's default. */
#define STORY_VALUE_DEFAULT (-10000000.0f)

/* STORY_ACT_CPU_MODE args[1] (other values: the scripted driving mode CarCpu.mode, 0: none). */
#define STORY_CPU_FLAGS_ON (-99)  /* CarCpu.flags |= args[2] */
#define STORY_CPU_FLAGS_OFF (-98) /* CarCpu.flags &= ~args[2] */

/* STORY_ACT_TIMER args[0]; args[1] STORY_TIMER_ALL: all timers. */
#define STORY_TIMER_SET 0
#define STORY_TIMER_ADD 1
#define STORY_TIMER_STOP 2
#define STORY_TIMER_ALL 9
/* STORY_TRG_TIMER args[0]: the player's race time instead of a timer. */
#define STORY_TIMER_RACE_TIME 8

/* STORY_ACT_RACE_PARAM args[0]: StoryScriptRunner fields. */
/* game_setup_race argument 4 (the sel module passes 1, the title module 10) */
#define STORY_RACE_PARAM_NEXT_MODE 0
#define STORY_RACE_PARAM_COURSE 1
#define STORY_RACE_PARAM_LAPS 2
#define STORY_RACE_PARAM_RACERS 3
#define STORY_RACE_PARAM_TIME_LIMIT 4 /* seconds; non-zero: game_set_time_limit sets the time limit up */
/* the seconds the first checkpoint of a lap adds to the time limit (game_set_time_limit's bonus0) */
#define STORY_RACE_PARAM_CHECKPOINT_BONUS 5
#define STORY_RACE_PARAM_FLAGS 6      /* game_setup_race argument 6 */

/* STORY_TRG_PHYS args[0] (objects of kind args[1], index args[2] or -1: any of them). */
#define STORY_PHYS_REMAINING 0 /* phys_get_remaining_count(kind) compared (args[2]) with args[3] */
#define STORY_PHYS_HIT_CAR 1   /* the object was hit by machine args[3] */
#define STORY_PHYS_HIT_CARS 2  /* the object was hit by one of the machines of mask args[3] */
#define STORY_PHYS_FLAGS_LO 3  /* PhysObj.flags & (s64)args[3] */
#define STORY_PHYS_FLAGS_HI 4  /* PhysObj.flags & ((u64)args[3] << 32) */
#define STORY_PHYS_NEAR 5      /* machine args[3] is within value of the object */

/* STORY_ACT_PHYS_FLAGS args[0] (objects of kind args[1], index args[2] or -1: all, mask args[3]). */
#define STORY_PHYS_FLAGS_SET_LO 0
#define STORY_PHYS_FLAGS_SET_HI 1
#define STORY_PHYS_FLAGS_CLEAR_LO 2
#define STORY_PHYS_FLAGS_CLEAR_HI 3
/* clears PHYS_FLAG_STOP of the objects whose PhysObj.object is args[2] << 4 | args[3] (they start to move) */
#define STORY_PHYS_FLAGS_CLEAR_STOP 4

/* STORY_ACT_OVERLAY args[0]. */
#define STORY_OVERLAY_OFF 0
#define STORY_OVERLAY_IN 1  /* black, fades in (alpha 0 -> 1) */
#define STORY_OVERLAY_OUT 2 /* black, fades out (alpha 1 -> 0) */
#define STORY_OVERLAY_IN_RED 3
#define STORY_OVERLAY_OUT_RED 4
/* StoryScriptRunner.overlay_mode */
#define STORY_OVERLAY_MODE_OFF 0
#define STORY_OVERLAY_MODE_OUT 1
#define STORY_OVERLAY_MODE_IN 2

/* port: StoryScriptCmd.args value of an argument that is a pointer (on the console the pointer itself, an address
 * >= 0x80000000, i.e. negative and never -1); natively the pointer is StoryScriptCmd.ptr. */
#define STORY_ARG_PTR INT32_MIN

/* One command of a scenario script (0x18 bytes on the console). The meaning of the arguments depends on kind and
 * op (STORY_TRG_*, STORY_ACT_*). */
typedef struct StoryScriptCmd {
    /* 0x00 */ u16 kind; /* STORY_CMD_* */
    /* 0x02 */ u16 op;   /* STORY_TRG_* / STORY_ACT_* */
    /* 0x04 */ s32 args[4];
    /* 0x14 */ f32 value;
    /* port */ void* ptr; /* the pointer argument (STORY_ARG_PTR) of STORY_TRG_FLAGS, STORY_TRG_CAR_NEAR,
                             STORY_TRG_CAR_TRACK, STORY_ACT_PAD, STORY_ACT_LINKS and STORY_ACT_FLAGS */
} StoryScriptCmd;         /* size = 0x18 (console) */

/* Triggers a script may have at most (StoryScriptState.done bits). */
#define STORY_TRIGGER_MAX 0x1000
/* Timers and counters of a script. */
#define STORY_TIMER_NUM 8
#define STORY_COUNTER_NUM 8

/* The variables of the scenario scripts of the current race (s_script_state, .bss 0x48, 0x254 bytes;
 * story_script_start resets done, timers and counters). */
typedef struct StoryScriptState {
    /* 0x000 */ u32 done[STORY_TRIGGER_MAX / 32]; /* trigger n (counted from the start of the script) is done:
                                                     bit 0x80000000 >> (n % 32) of done[n / 32] */
    /* 0x200 */ s32 timers[STORY_TIMER_NUM];      /* count down once per frame while >= 0 (-1: off) */
    /* 0x220 */ s32 counters[STORY_COUNTER_NUM];
    /* 0x240 */ u32 flags;  /* STORY_VAR_FLAGS */
    /* 0x244 */ u32 result; /* STORY_VAR_RESULT: STORY_RESULT_* */
    /* 0x248 */ s16 level;  /* the difficulty of the race (story_race_start_init) */
    /* 0x24A */ u8 unused_24A[6]; /* not used by the game */
    /* 0x250 */ s32 end_race;     /* non-zero: the frame hook ends the race (GAME_HOOK_END); the race set-up hooks
                                     clear it and nothing sets it */
} StoryScriptState;          /* size = 0x254 */

/* StoryScriptState.result: the mission result the scripts set; the race hook race_end_hook returns 1 / -1 for it. */
#define STORY_RESULT_CLEAR 0x80000000u
#define STORY_RESULT_FAIL 0x40000000u

/* Overlays (STORY_ACT_OVERLAY), player racers and computer racers of the script runner. */
#define STORY_OVERLAY_NUM 2
#define STORY_PLAYER_NUM 4
#define STORY_ENEMY_NUM 30

/* The scenario script interpreter (s_script, .bss 0x1960; 0x111 bytes reserved). */
typedef struct StoryScriptRunner {
    /* 0x00 */ u8 overlay_next; /* the overlay STORY_ACT_OVERLAY sets up next (0, then 1) */
    /* 0x01 */ u8 pad_01[3];
    /* 0x04 */ struct GameSettings* settings; /* the race's set-up block (NULL for the script run at the race
                                                 start) */
    /* 0x08 */ u8 time_limit; /* STORY_RACE_PARAM_TIME_LIMIT: seconds, non-zero: game_set_time_limit is called with
                                 it */
    /* 0x09 */ u8 pad_09[3];
    /* 0x0C */ u32 timers_stopped; /* bit 0x80000000 >> n: timers[n] does not count down */
    /* 0x10 */ GXColor overlay_color[STORY_OVERLAY_NUM];
    /* 0x18 */ u8 overlay_mode[STORY_OVERLAY_NUM]; /* STORY_OVERLAY_MODE_* */
    /* 0x1A */ u8 pad_1A[2];
    /* 0x1C */ f32 overlay_alpha[STORY_OVERLAY_NUM];
    /* 0x24 */ f32 overlay_speed[STORY_OVERLAY_NUM]; /* added to the alpha every frame (clamped to 0..1) */
    /* 0x2C */ u8 mute; /* set while fading out or game_is_gap_waiting: no sounds, the race sound flag 1 is cleared */
    /* 0x2D */ u8 pad_2D[3];
    /* 0x30 */ const StoryScriptCmd* cmd; /* the script */
    /* 0x34 */ u8 player_car;             /* the player's machine (STORY_ACT_RACER_ADD sets 0) */
    /* 0x35 */ u8 player_pad;             /* the player's controller port (STORY_ACT_PAD) */
    /* 0x36 */ u8 course;                 /* STORY_RACE_PARAM_*: the arguments of the race set-up (game_setup_race) */
    /* 0x37 */ u8 laps;
    /* 0x38 */ u8 racers;
    /* 0x39 */ u8 next_mode;
    /* 0x3A */ u8 checkpoint_bonus; /* STORY_RACE_PARAM_CHECKPOINT_BONUS (game_set_time_limit's bonus0) */
    /* 0x3B */ u8 pad_3B;
    /* 0x3C */ s32 race_flags;
    /* 0x40 */ u8 player_machine[STORY_PLAYER_NUM]; /* per controller port, 0xFF: none (game_set_players) */
    /* 0x44 */ u8 player_color[STORY_PLAYER_NUM];
    /* 0x48 */ u32 player_flags[STORY_PLAYER_NUM];
    /* 0x58 */ u8 enemy_machine[STORY_ENEMY_NUM]; /* the computer racers, 0xFF: none (game_set_cpu_racers) */
    /* 0x76 */ u8 pad_76[2];
    /* 0x78 */ u8 enemy_color[STORY_ENEMY_NUM];
    /* 0x96 */ u8 pad_96[2];
    /* 0x98 */ u32 enemy_flags[STORY_ENEMY_NUM];
} StoryScriptRunner; /* size = 0x110 */

/* StoryScriptRunner.player_flags / enemy_flags of STORY_ACT_RACER_ADD 2 / 3 (game.c hands them to the machine's
 * CarModelParams.flags): CAR_MODEL_PARAMS_FLAG_COMMON, the machine loads its generic "cmn" model files. */
#define STORY_RACER_FLAG_COMMON_MODEL 0x00100000u

/* A chapter (s_story_chapters, .rodata 0x0, one per chapter). */
typedef struct StoryChapter {
    /* 0x00 */ u8 index; /* the chapter */
    /* 0x01 */ s8 stage; /* its course (0x25..0x2D for chapters 1..9; 0 for the prologue): the course
                            preview "stage/selst%02d", sel_mini_stage_start, sprite category */
    /* 0x02 */ u8 pad_02[2];
    /* 0x04 */ const char* title[STORY_LANG_NUM];                    /* "Chapter n  <name>" with colour codes */
    /* 0x18 */ const char* movie_before;                             /* movie played before the mission (NULL: none) */
    /* 0x1C */ const char* movie_after;                              /* movie played after the chapter is won */
    /* 0x20 */ const StoryScriptCmd* scripts[STORY_SCRIPT_NUM];      /* [0]: started by story_race_start_init */
    /* 0x30 */ const char* place;                                    /* course name text */
    /* 0x34 */ const char* mission[STORY_LANG_NUM][STORY_LEVEL_NUM]; /* mission text per difficulty */
    /* 0x70 */ const char* synopsis[STORY_LANG_NUM];
} StoryChapter; /* size = 0x84 (console) */

/* One submode of the module (s_scenes): its name (not used by the code) and functions. */
typedef struct StoryScene {
    /* 0x00 */ char name[0x20];
    /* 0x20 */ void (*init)(void);
    /* 0x24 */ void (*update)(void);
    /* 0x28 */ void (*exit)(void);
} StoryScene; /* size = 0x2C */

/* ---- functions ---------------------------------------------------------------------------------- */

/* Module entry points (called through the module table, see dol/modules.c). */
void story_prolog(void);
void story_epilog(void);

/* Driver hooks (g_driver_module_frame, g_driver_module_tasks, g_driver_scene_start). */
void story_frame(void);
void story_run_tasks(void);
void story_scene_start(void);

/* The scenes (s_scenes). */
void story_start_init(void);
void story_start_update(void);
void story_start_exit(void);
void story_sel_scn_init(void);
void story_sel_scn_update(void);
void story_sel_scn_exit(void);
void story_opening_init(void);
void story_opening_update(void);
void story_opening_exit(void);
void story_mission_init(void);
void story_mission_update(void);
void story_mission_exit(void);
void story_car_setting_init(void);
void story_car_setting_update(void);
void story_car_setting_exit(void);
void story_race_start_init(void);
void story_race_start_update(void);
void story_race_start_exit(void);
void story_race_init(void);
void story_race_update(void);
void story_race_exit(void);
void story_race_result_init(void);
void story_race_result_update(void);
void story_race_result_exit(void);
void story_next_init(void);
void story_next_update(void);
void story_next_exit(void);
void story_movie_init(void);
void story_movie_update(void);
void story_movie_exit(void);
void story_ending_init(void);
void story_ending_update(void);
void story_ending_exit(void);
void story_aft_ending_init(void);
void story_aft_ending_update(void);
void story_aft_ending_exit(void);
void story_gameover_init(void);
void story_gameover_update(void);
void story_gameover_exit(void);

/* The race set-up callback (game_sub_start) and the race hooks it installs (GameSettings). */
void story_race_setup(struct GameSettings* settings);
s32 story_race_on_start_grid(struct GameSettings* settings);
s32 story_race_on_start(struct GameSettings* settings);
s32 story_race_on_countdown(struct GameSettings* settings);
s32 story_race_frame(struct GameSettings* settings);
s32 story_race_check_end(struct GameSettings* settings);
s32 story_race_on_fail_result(struct GameSettings* settings);
s32 story_race_on_pause(struct GameSettings* settings);
s32 story_race_on_result(struct GameSettings* settings);
s32 story_race_on_leave(struct GameSettings* settings);

/* The displays of the chapter select, the mission screen and the pause menu. */
void story_sel_scn_draw(void);
void story_draw_level_button(u32 id, const char* text, u8 selected, f32 x, f32 y);
void story_mission_draw(void);
void story_pause_menu_disp(void* arg);

void story_script_events_kill(void);
void story_wait_loading(void);
void story_load_buffer_free(void* arg);

/* The scenario script interpreter. */
void story_script_start(StoryScriptState* state, const StoryScriptCmd* script, struct GameSettings* settings);
void story_script_main(void* arg);
void story_script_disp(void* arg);
s32 story_script_trigger(StoryScriptState* state, const StoryScriptCmd* cmd);
s32 story_script_cmp_int(s32 cmp, s32 value, s32 ref);
s32 story_script_cmp_float(s32 cmp, f32 value, f32 ref);
void story_script_action(StoryScriptState* state, const StoryScriptCmd* cmd);

/* ---- data ----------------------------------------------------------------------------------------- */

/* The scenario scripts of the chapters (.data 0x0 .. 0x12E68, StoryChapter.scripts; story_mode_scripts.inc). */
extern const StoryScriptCmd g_story_ch1_script0[28];
extern const StoryScriptCmd g_story_ch1_script1[3];
extern const StoryScriptCmd g_story_ch1_script2[4];
extern const StoryScriptCmd g_story_ch1_script3[78];
extern const StoryScriptCmd g_story_ch2_script0[21];
extern const StoryScriptCmd g_story_ch2_script1[4];
extern const StoryScriptCmd g_story_ch2_script2[9];
extern const StoryScriptCmd g_story_ch2_script3[194];
extern const StoryScriptCmd g_story_ch3_script0[30];
extern const StoryScriptCmd g_story_ch3_script1[14];
extern const StoryScriptCmd g_story_ch3_script2[17];
extern const StoryScriptCmd g_story_ch3_script3[687];
extern const StoryScriptCmd g_story_ch4_script0[49];
extern const StoryScriptCmd g_story_ch4_script1[32];
extern const StoryScriptCmd g_story_ch4_script2[6];
extern const StoryScriptCmd g_story_ch4_script3[830];
extern const StoryScriptCmd g_story_ch5_script0[27];
extern const StoryScriptCmd g_story_ch5_script1[9];
extern const StoryScriptCmd g_story_ch5_script2[6];
extern const StoryScriptCmd g_story_ch5_script3[99];
extern const StoryScriptCmd g_story_ch6_script0[55];
extern const StoryScriptCmd g_story_ch6_script1[62];
extern const StoryScriptCmd g_story_ch6_script2[5];
extern const StoryScriptCmd g_story_ch6_script3[468];
extern const StoryScriptCmd g_story_ch7_script0[53];
extern const StoryScriptCmd g_story_ch7_script1[32];
extern const StoryScriptCmd g_story_ch7_script2[12];
extern const StoryScriptCmd g_story_ch7_script3[114];
extern const StoryScriptCmd g_story_ch8_script0[26];
extern const StoryScriptCmd g_story_ch8_script2[9];
extern const StoryScriptCmd g_story_ch8_script3[169];
extern const StoryScriptCmd g_story_ch9_script0[19];
extern const StoryScriptCmd g_story_ch9_script1[3];
extern const StoryScriptCmd g_story_ch9_script2[4];
extern const StoryScriptCmd g_story_ch9_script3[47];

#endif
