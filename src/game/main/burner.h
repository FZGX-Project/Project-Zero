/* burner.h - burner.c of main.rel (main_rel 0x981C4-0x9A1E4): the jet flames ("burners") at the back of
 * the machines. car.c creates one Burner per burner record of a machine's .fmi file; every frame they
 * follow the machine, glow up while it boosts (CAR_FLAG_BOOSTING) or flashes (CAR_FLAG_BURNER_FLASH /
 * CAR_FLAG_BURNER_FLASH_LONG) and are drawn through the ordering table as additive sprites (ptclput.c): a core
 * glow, a halo, a lens flare and a trail of points that remembers the last four frames.
 *
 * The globals further down (RaceMode, StoryLinks, g_course_venue) are not burner.c's: an earlier pass
 * put them here (ownership heuristic of the reference); they stay because other units include this
 * header for them. */
/* Subsystem document: docs/game/machines.md */
#ifndef FZGX_MAIN_BURNER_H
#define FZGX_MAIN_BURNER_H

#define UNIT_main_rel_burner

#include "game.h"

struct Car;
struct MachineFmi;

/* Number of burners that can exist at the same time (BurnerWork slots). */
#define BURNER_NUM 120
/* Frames of trail history (the frame counter s_burner_frame runs 0..BURNER_TRAIL_FRAME_NUM-1). */
#define BURNER_TRAIL_FRAME_NUM 4
/* Points of one trail frame (the drawing uses at most 20: power is at most 10, one point per 0.5). */
#define BURNER_TRAIL_POINT_NUM 21

/* Burner.kind: index into the kind function table of burner.c (only kind 0 has functions). */
#define BURNER_KIND_FLAME 0
#define BURNER_KIND_NUM 2

/* Burner.state */
#define BURNER_STATE_IDLE 0
#define BURNER_STATE_BOOST 1 /* the machine boosts (CAR_FLAG_BOOSTING) */
#define BURNER_STATE_FLASH 2 /* CAR_FLAG_BURNER_FLASH_LONG: the flame flares with flash_time */

/* Node of the doubly linked list of active burners. The list head (BurnerWork.list) is a node too: the
 * first burner's prev points at it, so unlinking never needs a special case. */
typedef struct BurnerLink {
    /* 0x0 */ struct BurnerLink* prev;
    /* 0x4 */ struct BurnerLink* next;
} BurnerLink; /* size = 0x8 (console) */

/* One burner of a machine (car.c: burner_create_car from the .fmi file). */
typedef struct Burner {
    /* 0x000 */ BurnerLink link;
    /* 0x008 */ s32 kind;        /* BURNER_KIND_* */
    /* 0x00C */ Vec offset;      /* position in the machine's space */
    /* 0x018 */ Vec dir;         /* direction of the flame in the machine's space */
    /* 0x024 */ f32 size;        /* size of the flame sprites */
    /* 0x028 */ Vec color;       /* colour of the flame (components 0..255) */
    /* 0x034 */ Vec boost_color; /* colour while the machine boosts or flashes */
    /* 0x040 */ s32 state;       /* BURNER_STATE_* */
    /* 0x044 */ s32 frame;       /* frame counter (starts at random 0 or 1); bit 0 makes the flame flicker */
    /* 0x048 */ struct Car* car; /* the machine */
    /* 0x04C */ Vec world_dir;   /* dir in world space (unit length) */
    /* 0x058 */ Vec world_pos;   /* offset in world space */
    /* 0x064 */ Vec world_vel;   /* world_pos minus the one of the previous frame */
    /* 0x070 */ s16 angle;       /* random rotation of the flame sprites, new every frame */
    /* 0x072 */ u8 pad_072[2];
    /* 0x074 */ f32 power; /* length / brightness of the flame, 0..10 (eases towards the machine's
                            * acceleration) */
    /* 0x078 */ Vec trail[BURNER_TRAIL_FRAME_NUM][BURNER_TRAIL_POINT_NUM]; /* the trail points of the last frames
                                                                            * (camera-aligned space around world_pos),
                                                                            * [s_burner_frame] is the current one */
    /* 0x468 */ Vec cur_color;  /* colour shown: eases towards color or boost_color */
    /* 0x474 */ Mtx mtx;        /* transform of the machine (Car.body_mtx; custom machines: moved to their booster
                                 * part) */
    /* 0x4A4 */ f32 fade;       /* > 0: brightness of the flame unless the camera fades it (burner_set_fade) */
    /* 0x4A8 */ s32 flash_time; /* frames of the flash left (CAR_FLAG_BURNER_FLASH: 30,
                                   CAR_FLAG_BURNER_FLASH_LONG: 60) */
} Burner;                       /* size = 0x4AC (console) */

/* All burners (allocated by burner_init). */
typedef struct BurnerWork {
    /* 0x00 */ BurnerLink list;     /* list.next: the first active burner (list.prev is not used) */
    /* 0x08 */ s8 used[BURNER_NUM]; /* non-zero: burners[i] is in use */
    /* 0x80 */ Burner burners[BURNER_NUM];
} BurnerWork; /* size = 0x23120 (console) */

/* The functions of a burner kind (s_burner_kinds). */
typedef struct BurnerKind {
    /* 0x00 */ void (*init)(Burner* burner);
    /* 0x04 */ void (*destroy)(Burner* burner);
    /* 0x08 */ void (*update)(Burner* burner);
    /* 0x0C */ void (*draw)(Burner* burner);
    /* 0x10 */ void (*unused_10)(Burner* burner); /* not used by the game (never called) */
} BurnerKind;                                     /* size = 0x14 (console) */

void burner_init(void);
void burner_update_all(void);
void burner_exit(void);
void burner_draw_all(void);
void burner_create_car(struct Car* car, const struct MachineFmi* fmi);
void burner_destroy_car(struct Car* car);
void burner_reset_all(void);
void burner_reset_car(struct Car* car);
void burner_set_fade(f32 fade);
void burner_create(const Burner* tmpl);
Burner* burner_alloc(void);
void burner_release(Burner* burner);
void burner_link(Burner* burner);
void burner_unlink(Burner* burner);
f32 burner_get_camera_fade(struct Car* car);

/* ---- not burner.c's (see the top of this file) ---- */

/* The state of the story mode that outlives the story module (g_race_mode; the story module works on it through
 * a pointer, the sel module and the race code set and read single fields). */
typedef struct RaceMode {
    /* 0x0 */ s8 kind;       /* the story chapter (index of the story module's chapter table); compared with 5 and 6
                                by game.c, car.c, ... */
    /* 0x1 */ s8 level;      /* the difficulty of the chapter; scales the scripted computer drivers
                                (cpu_script_drive: 0, 1, 2, ...) */
    /* 0x2 */ u8 main_port;  /* the story player's controller port: the sel module stores RaceSetup.main_port, the
                                story module reads the buttons with it (as a signed byte) and its scripts copy it
                                (STORY_ACT_PAD) */
    /* 0x3 */ s8 save_state; /* the automatic save of the story progress: 0 or the story module's STORY_SAVE_* */
    /* 0x4 */ s16 machine;   /* the machine id of the mission screen's model (the sel and the story module only
                                ever store 6) */
    /* 0x6 */ s8 rival;      /* story races: what game_get_rival returns (the racer car_marker.c marks, -1: none);
                                -2: car_marker.c marks the first ghost instead. The chapter scripts set it
                                (STORY_ACT_RACE_MODE 0); -1 at the story's start */
    /* 0x7 */ s8 show_ranks; /* story races: non-zero lets car_marker.c float the rank icons over the first three
                                machines (STORY_ACT_RACE_MODE 1); 0 at the story's start */
    /* 0x8 */ s32 start_submode; /* the scene (SMD_STORY_*) the story module starts with (story_prolog): stored by
                                    the sel module when it switches to the story mode and by the story module
                                    before it hands over to another mode */
} RaceMode;              /* size = 0xC */

/* g_race_mode (with lbl_1_bss_9E that dtk splits off) */
extern RaceMode g_race_mode;

/* Pointers the story mode script (story module story_script_action, action STORY_ACT_LINKS) hands to the race code
 * (g_story_links, g_story_links, 0x18 bytes; enemy_ctrl.c reads timer .. value). */
struct CarCourse;
struct GameSettings;
typedef struct StoryLinks {
    /* 0x00 */ s32* timer;                    /* a timer of the story script (StoryScriptState.timers); the mission
                                               * displays show and animate with it */
    /* 0x04 */ f32* speed;                    /* &Car.speed of a machine (the mission's speed display) */
    /* 0x08 */ struct CarCourse* course;      /* Car.course of a machine (the mission's distance display) */
    /* 0x0C */ struct GameSettings* settings; /* the race's set-up block (its laps, for the distance display) */
    /* 0x10 */ s32 value;                     /* a number: the speed to keep of the speed display (chapter 6: 700 /
                                               * 750 / 800 km/h), the corner the fly-in sign starts from */
    /* 0x14 */ f32* bg_time_offset;           /* if set (story mode): background.c applies it once - its init sets
                                               * BackgroundWork.time_offset to it, else the object animation
                                               * subtracts it - and clears the pointer */
} StoryLinks;               /* size = 0x18 (console) */

/* g_story_links */
extern StoryLinks g_story_links;

/* Number of course ids (g_course_venue). */
#define COURSE_ID_NUM 112

/* g_course_venue: the venue (stage set, also the light set of light.c) of each
 * course id. */
extern u8 g_course_venue[COURSE_ID_NUM];

#endif
