/* archive.h - funcdb unit "archive" of main.rel. It holds two original source files:
 *
 * archive.c (main_rel 0x12A290-0x12AF64): up to 64 archives ("U8" .arc files, optionally LZ
 * compressed as .arc.lz) loaded into main memory, one of them "current". While archive mode is on
 * (archive_set_enabled), files, textures (TPL) and models are taken from the current archive
 * instead of the disc.
 *
 * sel_static.c (main_rel 0x12AF7C-, the strings "sel_static.c", "SelS_MachineConfigDisp", ...): the
 * machine set-up screen shown before a race (machine models, colour choice, the per-player slider,
 * the "ready" waits), the race set-up record g_race_setup and the machine id helpers. funcdb
 * attributes these functions to "archive" as well; they stay in archive.c until the units are
 * split. Also the course lists, the alternative music toggles and the "SelS_MiniStageDisp" event.
 *
 * Scripted computer drivers (main_rel 0x12F4A8-0x130EE8): CarCpu.mode 1..0x24 for enemy_ctrl.c.
 * No string names their source file (they may still be sel_static.c's).
 *
 * The functions after them up to 0x131154 belong to custom_memcard.c (tools/decomp/unit_overrides). */
/* Subsystem document: docs/game/files.md */
#ifndef FZGX_MAIN_ARCHIVE_H
#define FZGX_MAIN_ARCHIVE_H

#define UNIT_main_rel_archive

#include "game.h"
#include "dol/arc.h"
#include "main/_prolog.h"
#include "main/car.h"
#include "main/fmi_file.h" /* MachineFmi (SelMachineModel, SelMachineDispRecord) */
#include "main/motasglist.h" /* MotAsgList, MotAsgState (SelCar) */

/* ------------------------------------------------------------------------------------------------
 * archive.c
 * --------------------------------------------------------------------------------------------- */

/* Number of archive slots. */
#define ARCHIVE_SLOT_NUM 64

/* One loaded archive. */
typedef struct ArchiveSlot {
    /* 0x00 */ s32 used;         /* 1 while the slot holds an archive */
    /* 0x04 */ u8 unused_04[0x48]; /* not used by the game */
    /* 0x4C */ ARCHandle handle; /* console size 0x1C */
    /* 0x68 */ void* data;       /* the archive in main memory (allocated from g_main_heap) */
} ArchiveSlot;                   /* size = 0x6C (console) */

void* archive_get_data(s32 id);
void archive_set_enabled(s32 enabled);
void archive_set_disc_fallback(s32 enabled);
void ArchiveSetCurrent(s32 id);
s32 archive_alloc(const char* path);
s32 ArchiveAllocARC(const char* path, BOOL high);
void* archive_get_file_addr(const char* name);
void ArchiveFreeARC(s32 id);
BOOL archive_read_file(const char* path, void* dst, u32 size);
BOOL archive_alloc_read(const char* path, void** out);
BOOL archive_alloc_read_try(const char* path, void** out);
u32 archive_get_read_length(const char* path); /* port */
u32 archive_get_file_length(const char* name);
void archive_change_dir(const char* path);
void archive_free(void* ptr);
void* archive_load_tpl(const char* name);
void* archive_load_tpl_ex(const char* name, void** copy, u32* size);
struct Tpl; /* dol/avload.h */
void* archive_load_model(const char* name, struct Tpl* tpl);
void* archive_load_model_ex(const char* name, struct Tpl* tpl, void** copy, u32* size);
s32 archive_set_saved_heap(s32 heap);
s32 archive_clear_saved_heap(void);

/* ------------------------------------------------------------------------------------------------
 * sel_static.c
 * --------------------------------------------------------------------------------------------- */

/* Sound effects (sound_se_play) of the machine set-up screen and of the sel module's menus (sel/sel.h has the
 * rest of that module's). */
#define SEL_SE_CURSOR 0xA9010000u /* a menu cursor moved; the set-up screen: the machine colour changed, the
                                     alternative course music was switched off */
#define SEL_SE_DECIDE 0xA9010100u /* decided */
#define SEL_SE_CANCEL 0xA9010200u /* went back */

/* Machines with a model of their own have the ids 0..40; ids from 41 on are custom (garage)
 * machines whose base machine is looked up in the CustomMachine records. */
#define SEL_MACHINE_NUM 41
/* Base machine returned for an unknown custom machine. */
#define SEL_MACHINE_DEFAULT 6
/* The two machines that have extra model variants (sel_machine_get_variant). */
#define SEL_MACHINE_VARIANT_A 0x15 /* variant 0x29 */
#define SEL_MACHINE_VARIANT_B 0x21 /* variants 0x2A, 0x2B */
/* Machine id whose part colours are taken from the part colour table (sel_set_custom_part_colors)
 * on the colour choice. */
#define SEL_MACHINE_COLOR_TABLE 0x31
/* Colour variants of a machine. */
#define SEL_COLOR_NUM 4
/* Parts of a custom machine (CustomMachine.parts). */
#define SEL_PART_NUM 3
/* Colours of a part (CustomMachinePart.color; the loops over them run once). */
#define SEL_PART_COLOR_NUM 1

/* CustomMachine.flags */
#define CUSTOM_MACHINE_FLAG_VALID 0x80000000u /* the record holds a machine */
/* the machine is built from parts (CustomMachine.parts; the customize mode's "saved" callbacks): else it is a stock
 * machine (base_machine) with emblems */
#define CUSTOM_MACHINE_FLAG_PARTS 0x40000000u

/* One part (body, cockpit, booster) of a custom machine. */
typedef struct CustomMachinePart {
    union {
        /* 0x00 */ u8 color_id; /* row of the part colour table (bg_aur 0x151BE8) */
        /* 0x00 */ u8 part_id;  /* the same byte: the part id (bodies 0..24, cockpits 25..49, boosters
                                   50..74; sel_static_disp.c 0x14FEAC names the combination from it) */
    };
    /* 0x01 */ u8 unused_01[3]; /* not used by the game */
    /* 0x04 */ GXColor color[SEL_PART_COLOR_NUM];
} CustomMachinePart; /* size = 0x8 */

/* CustomEmblem.flags */
#define CUSTOM_EMBLEM_FLAG_USED 0x80000000u /* the slot holds an emblem */
/* Emblems on a custom machine (CustomMachine.emblems). */
#define CUSTOM_EMBLEM_NUM 4

/* An emblem placed on a custom machine (drawn by bg_cas.c as a texture projected from `eye` towards
 * `at`, see bg_cas.h). */
typedef struct CustomEmblem {
    /* 0x0000 */ s16 part;          /* the part it is placed on (CustomMachine.parts) */
    /* 0x0002 */ u8 pad_0002[2];
    /* 0x0004 */ u32 flags;         /* CUSTOM_EMBLEM_FLAG_* */
    union {
        struct {
            /* 0x0008 */ s16 rot_x; /* projector rotation about x after the look-at */
            /* 0x000A */ s16 rot_y; /* then about y */
            /* 0x000C */ u8 unused_000C[4]; /* not used by the game by this name (its first two bytes are rot.z) */
        };
        /* 0x0008 */ S16Vec rot; /* rot_x, rot_y and the next s16 (the emblem paste editor, customize
                                    emb_paste_editor.c, copies the three as one S16Vec) */
    };
    /* 0x0010 */ f32 fade_scale;    /* edge fade: s = z * fade_scale + fade_offset (0.5 .. < 1) */
    /* 0x0014 */ f32 fade_offset;   /* (> 0 .. 0.5) */
    /* 0x0018 */ u8 unused_0018[0x10]; /* not used by the game */
    /* 0x0028 */ Vec eye;           /* projector position */
    /* 0x0034 */ Vec at;            /* projector target */
    /* 0x0040 */ f32 half_width;    /* half size of the projected image (0: the emblem is dropped) */
    /* 0x0044 */ f32 half_height;
    /* 0x0048 */ u8 unused_0048[0x18]; /* not used by the game */
    /* 0x0060 */ u8 image[64 * 64 * 2]; /* 64x64 GX_TF_RGB5A3 texels (big-endian) */
} CustomEmblem; /* size = 0x2060 */

/* A custom (garage) machine. game.c keeps one per player (g_game_custom_machines, returned by
 * main_rel 0x36AD0); sel_static.c also works on a table of 9 of them (sel_get_custom_machines). The type lives
 * here because the game unit's header cannot be called main/game.h (it would hide src/game/game.h
 * from the headers in main/). */
/* A racer's machine as game.c main_rel 0x3EC88 takes it (an array of them, one per recorded racer, e.g. from a
 * replay): the same 12 bytes as CustomMachine 0x4..0xF (CustomMachine.racer). Used by game.c (main/game_c.h). */
typedef struct GameRacerMachine {
    /* 0x0 */ u8 unk_0; /* written 0 by sel.c and the replay / demo set-ups, never read */
    /* 0x1 */ u8 machine;   /* machine id */
    /* 0x2 */ u8 color_bit; /* 1 << colour variant */
    /* 0x3 */ u8 emblem_counts[3]; /* [0]: CustomMachine.emblem_count, [1]: CustomMachine.emblem_part_count (sel.c
                                      copies them; 0 without a custom machine), [2]: 0 */
    /* 0x6 */ u8 text[5]; /* five characters nothing reads: "AV   " (sel.c), 'A' x5 when the replay holds no
                             custom machine for the racer */
    /* 0xB */ u8 slider; /* the racer's setting 0..100 (RaceSetup.slider; game.c applies it to the machine) */
} GameRacerMachine; /* size = 0xC */

typedef struct CustomMachine {
    /* 0x0000 */ u32 flags; /* CUSTOM_MACHINE_FLAG_* */
    union {
        struct {
            /* 0x0004 */ u8 unused_0004; /* not used by the game by this name (racer.unk_0) */
            /* 0x0005 */ u8 id; /* machine id (>= SEL_MACHINE_NUM) */
            /* 0x0006 */ u8 unused_0006; /* not used by the game by this name (racer.color_bit) */
            /* 0x0007 */ u8 emblem_count; /* the emblems placed (CUSTOM_EMBLEM_FLAG_USED; the emblem paste
                                             editor counts them): the emblem views and models are made
                                             only while it is 1..4 */
            /* 0x0008 */ u8 emblem_part_count; /* the parts an emblem can be placed on (CustomEmblem.part):
                                                  3 for a machine built from parts, a stock machine's emblem
                                                  models (FIRE STINGRAY 2, RAINBOW PHOENIX 3, others 1) */
            /* 0x0009 */ u8 unused_0009[0x17]; /* not used by the game by this name (0x9..0xF: racer.emblem_counts[2],
                                                  text and slider) */
        };
        /* 0x0004 */ GameRacerMachine racer; /* game.c main_rel 0x3EC88 copies a racer record of a replay here */
    };
    /* 0x0020 */ CustomEmblem emblems[CUSTOM_EMBLEM_NUM];
    /* 0x81A0 */ u8 base_machine; /* machine (0..40) whose model it uses */
    /* 0x81A1 */ u8 unused_81A1[3]; /* not used by the game */
    /* 0x81A4 */ CustomMachinePart parts[SEL_PART_NUM];
    /* 0x81BC */ u8 unused_81BC[4]; /* not used by the game */
} CustomMachine; /* size = 0x81C0 */

/* RaceSetup.flags: how the sel module starts, what its menus show and which mode follows it. Several bits are
 * variants of the menus that the module still tests but that nothing in the game sets (debug and arcade cabinet
 * variants). */
/* no machine or pilot models: the machine map is printed as text (nothing sets it) */
#define RACE_SETUP_FLAG_NO_MODELS 0x80000000u
/* the arcade (F-Zero AX) mode: its mode menu, course lists 6..8, machine map, card and challenger screens and
 * set-up timer; this version never enters it (pilotpoint.c sets it only around one sel_timer_set call) */
#define RACE_SETUP_FLAG_AX 0x40000000u
/* one player (sel_setup_racers; always in the arcade mode and the story set-up) */
#define RACE_SETUP_FLAG_ONE_PLAYER 0x20000000u
/* the players may not pick the same machine (nothing sets it) */
#define RACE_SETUP_FLAG_UNIQUE_MACHINES 0x10000000u
/* leave the module: to the mode of a RACE_SETUP_FLAG_TO_* bit, else to the race (sel_frame) */
#define RACE_SETUP_FLAG_LEAVE 0x08000000u
/* leave the module to the title (B on the mode menu, the arcade screens) */
#define RACE_SETUP_FLAG_BACK_TO_TITLE 0x04000000u
/* the story mode's machine set-up (story_car_setting_update): only SMD_SEL_CONFIG with the chapter's course, then
 * back to the story (RACE_SETUP_FLAG_BACK_TO_STORY) */
#define RACE_SETUP_FLAG_STORY_SETUP 0x02000000u
/* leave the story set-up back to the story mode (the race starts or B) */
#define RACE_SETUP_FLAG_BACK_TO_STORY 0x01000000u
/* players of the same machine get different colours (archive.c; nothing sets it) */
#define RACE_SETUP_FLAG_DIFFERENT_COLORS 0x00800000u
/* Grand Prix was chosen on the mode menu: the machine map goes on to SMD_SEL_START_YOUR_ENGINE instead of
 * SMD_SEL_CONFIG */
#define RACE_SETUP_FLAG_GRAND_PRIX 0x00400000u
/* with RACE_SETUP_FLAG_LEAVE: to the story mode (mode menu items, sel_mode_leave) */
#define RACE_SETUP_FLAG_TO_STORY 0x00200000u
/* with RACE_SETUP_FLAG_LEAVE: to the options */
#define RACE_SETUP_FLAG_TO_OPTIONS 0x00100000u
/* with RACE_SETUP_FLAG_LEAVE: to the customize mode */
#define RACE_SETUP_FLAG_TO_CUSTOMIZE 0x00080000u
/* two players (sel_setup_racers) */
#define RACE_SETUP_FLAG_TWO_PLAYERS 0x00040000u
/* machine maps (bg_aur.c): locked machines cannot be picked (nothing sets it) */
#define RACE_SETUP_FLAG_MAP_SKIP_LOCKED 0x00020000u
/* machine maps: each player moves in the row / column he remembers (machine_map_move_player; nothing sets it) */
#define RACE_SETUP_FLAG_MAP_PER_PLAYER 0x00010000u
/* as RACE_SETUP_FLAG_MAP_PER_PLAYER, and the remembered row / column follows the cursor after three moves along the
 * other axis (bg_aur.c; nothing sets it) */
#define RACE_SETUP_FLAG_MAP_FOLLOW 0x00008000u
/* with RACE_SETUP_FLAG_AX: B may still go back (nothing sets it) */
#define RACE_SETUP_FLAG_AX_MAY_CANCEL 0x00004000u
/* with RACE_SETUP_FLAG_AX: a challenger: the module starts at SMD_SEL_CHALLENGER_WAIT (else the caution screen) and
 * the card data screen goes on to SMD_SEL_CHALLENGER_STANDBY (else the mode menu) */
#define RACE_SETUP_FLAG_AX_CHALLENGER 0x00002000u
/* with RACE_SETUP_FLAG_AX: the pilot views are drawn at full size and the pilots play their waiting and deciding
 * motions (nothing sets it) */
#define RACE_SETUP_FLAG_AX_PILOT_MOTIONS 0x00001000u
/* no tick sound in the last five seconds of the set-up timer (the card data and caution screens) */
#define RACE_SETUP_FLAG_NO_COUNTDOWN_SE 0x00000800u
/* with a memory card in a slot the course menu and the machine map go to SMD_SEL_CUST_LOAD, the custom machines of
 * the card (nothing sets it) */
#define RACE_SETUP_FLAG_LOAD_CARD_CUSTOMS 0x00000400u
/* the debug variant of the menus: every player count, course list 0 (every course id), debug texts (sel_prolog
 * clears it; nothing sets it) */
#define RACE_SETUP_FLAG_DEBUG_MENUS 0x00000200u
/* the pilots are shown as pictures, not as models (sel_prolog sets it outside the arcade mode) */
#define RACE_SETUP_FLAG_PILOT_PICTURES 0x00000100u
/* with RACE_SETUP_FLAG_LEAVE: to the replay mode */
#define RACE_SETUP_FLAG_TO_REPLAY 0x00000080u
/* with RACE_SETUP_FLAG_LEAVE: to the pilot profiles */
#define RACE_SETUP_FLAG_TO_PROFILE 0x00000040u
/* the module starts at the course menu and keeps the chosen mode ("Select Course" of the race's pause menu, game.c) */
#define RACE_SETUP_FLAG_START_COURSE 0x00000020u
/* the module starts at the machine map and keeps the chosen mode (nothing sets it) */
#define RACE_SETUP_FLAG_START_MACHINE 0x00000010u
/* the scenes go on while the transition counter runs (sel_scene_busy; nothing sets it) */
#define RACE_SETUP_FLAG_NO_TRANS_HOLD 0x00000008u
/* the second item of Time Attack's menu: the course menu goes on to the records (SMD_SEL_RECORD) */
#define RACE_SETUP_FLAG_RECORDS 0x00000004u
/* course list 0 steps only through the existing courses (s_course_exists) and at most the pilots shown race
 * (nothing sets it) */
#define RACE_SETUP_FLAG_EXISTING_ONLY 0x00000002u

/* RaceSetup.mode: the mode chosen on the mode menu of the sel module (= its item, SelSceneWork.cursor). */
#define RACE_SETUP_MODE_NONE (-1)         /* no mode chosen yet */
#define RACE_SETUP_MODE_VS_BATTLE 0       /* VS Battle (players and racers menus) */
#define RACE_SETUP_MODE_GRAND_PRIX 1      /* Grand Prix (class menu) */
#define RACE_SETUP_MODE_TIME_ATTACK 2     /* Time Attack (time attack or records) */
#define RACE_SETUP_MODE_PRACTICE 3        /* Practice */
#define RACE_SETUP_MODE_STORY 4           /* Story: leaves the module */
#define RACE_SETUP_MODE_CUSTOMIZE 5       /* Customize: leaves the module */
#define RACE_SETUP_MODE_OPTIONS 6         /* Options: leaves the module */
#define RACE_SETUP_MODE_REPLAY 7          /* Replay: leaves the module */
#define RACE_SETUP_MODE_PROFILES 8        /* Pilot Profiles: leaves the module */
#define RACE_SETUP_MODE_AX_RACE 9         /* the arcade mode's race */
#define RACE_SETUP_MODE_AX_TIME_ATTACK 10 /* the arcade mode's time attack */
#define RACE_SETUP_MODE_ONE_COURSE 11     /* one course of a cup (class menu; not on the GameCube mode menu) */

/* RaceSetup.race_class: the class of the race. The menus choose 0..3 (the master class once it is unlocked); the
 * story mode's script sets its levels 5..7 (enemy_ctrl.c falls back to the first of them). */
#define RACE_SETUP_CLASS_NOVICE 0
#define RACE_SETUP_CLASS_STANDARD 1 /* also the arcade mode's and the fall-back outside the story mode */
#define RACE_SETUP_CLASS_EXPERT 2
#define RACE_SETUP_CLASS_MASTER 3
#define RACE_SETUP_CLASS_STORY_NORMAL 5
#define RACE_SETUP_CLASS_STORY_HARD 6
#define RACE_SETUP_CLASS_STORY_VERY_HARD 7

/* RaceSetup.event: the screen on which a player last pressed A or B (sel_set_player_event; event_arg: 1 for A,
 * 0 for B). The displays read the cup, course, machine set-up and race settings events. */
#define RACE_SETUP_EVENT_MAP 0           /* the machine map; also the arcade mode's card data screens (A / START) */
#define RACE_SETUP_EVENT_MODE 1          /* the mode menu */
#define RACE_SETUP_EVENT_CLASS 2         /* the class menu; also the arcade mode's card, caution and machine screens */
#define RACE_SETUP_EVENT_PLAYERS 3       /* the players menu of VS Battle, the Time Attack menu */
#define RACE_SETUP_EVENT_RACERS 4        /* the racers menu of VS Battle (RACE_SETUP_FLAG_DEBUG_MENUS) */
#define RACE_SETUP_EVENT_CUP 5           /* the cup menu */
#define RACE_SETUP_EVENT_COURSE 6        /* the course menu */
#define RACE_SETUP_EVENT_SETUP_DECIDED 7 /* the machine set-up: decided (sel_player_is_decided) */
#define RACE_SETUP_EVENT_SETUP_BACK 8    /* the machine set-up: went back */
#define RACE_SETUP_EVENT_SETTINGS 9      /* the race settings menu */

/* RaceSetup.ax_ghost: the ghost menu of the arcade time attack (the sel module's texts 11..15). */
#define RACE_SETUP_AX_GHOST_NONE 0
#define RACE_SETUP_AX_GHOST_FASTER 1       /* a ghost a bit faster than the player's best time (bonus 1000) */
#define RACE_SETUP_AX_GHOST_MACHINE_BEST 2 /* the fastest ghost of each machine (bonus 2000) */
#define RACE_SETUP_AX_GHOST_TOP_RANKING 3  /* the top ranking ghost (bonus 3000) */
#define RACE_SETUP_AX_GHOST_STAFF 5        /* the staff ghost: TOP_RANKING while the analog L trigger is held */

/* Per-player part of RaceSetup. */
typedef struct RaceSetupPlayer {
    /* 0x00 */ u8 unused_00[2]; /* unused_*: nothing reads or writes them by name; they are copied with the
                                   record (game.c, the replay file's header, the records) */
    /* 0x02 */ s16 machine; /* machine id, -1: no player */
    /* 0x04 */ u8 unused_04[4];
    /* 0x08 */ u8 color_bit; /* 1 << chosen colour variant (0..3) */
    /* 0x09 */ u8 unused_09[0x17];
} RaceSetupPlayer; /* size = 0x20 */

/* A cell of the machine map of the sel module (RaceSetup.map_pos). */
typedef struct SelMapPos {
    /* 0x0 */ s16 row;
    /* 0x2 */ s16 col;
} SelMapPos; /* size = 0x4 */

/* RaceSetupTrans.flags: the counter runs, and what appears or disappears with it (the starter's value). */
#define RACE_SETUP_TRANS_ACTIVE 0x80000000u
#define RACE_SETUP_TRANS_NO_HOLD 0x40000000u /* the screens are not held while it runs (nothing sets it) */
#define RACE_SETUP_TRANS_FADE_OUT 0x01u      /* the part disappears with the counter */
#define RACE_SETUP_TRANS_FADE_IN 0x02u       /* the part appears with the counter */
#define RACE_SETUP_TRANS_CLASS 0x04u         /* part: the class menu of the mode menu (Grand Prix, One Course) */
#define RACE_SETUP_TRANS_PLAYERS 0x08u       /* part: the players / racers menu of the mode menu (VS Battle) */
#define RACE_SETUP_TRANS_TIME_ATTACK 0x10u   /* part: the menu of Time Attack on the mode menu */
#define RACE_SETUP_TRANS_SETTINGS 0x20u      /* part: the race settings window of the machine set-up */

/* RaceSetup.trans: a counter the sel module runs between two screens (sel 0xCFAC starts it, sel
 * 0xCFDC steps it once per frame). */
typedef struct RaceSetupTrans {
    /* 0x0 */ u32 flags; /* RACE_SETUP_TRANS_* | the value given by the starter */
    /* 0x4 */ s16 step;  /* added to pos once per frame */
    /* 0x6 */ s16 pos;
    /* 0x8 */ s16 end;   /* the counter stops once pos reaches it */
    /* 0xA */ u8 unused_A[2]; /* nothing reads or writes it */
} RaceSetupTrans; /* size = 0xC */

/* g_race_setup: the race set-up the sel module's menus build (the mode, the players with their machines and
 * colours, the class, the course, the race settings) for sel_setup_race, the race and the replays; the story mode
 * and the arcade mode set it too. The sel module keeps the state of its menus here as well: the cursor rows, the
 * machine map, the scene work records, the players' events and the countdown. main_init_race_setup sets the
 * values at boot. */
typedef struct RaceSetup {
    /* 0x00 */ s16 mode;         /* RACE_SETUP_MODE_*: the item chosen on the sel module's mode menu (-1 at boot) */
    /* 0x02 */ s16 last_mode;    /* the mode when the mode menu was left (-1 at boot): its cursor starts there */
    /* 0x04 */ s16 player_count; /* the players (1; 2..4 in VS Battle; 0.. with RACE_SETUP_FLAG_DEBUG_MENUS): the
                                    machine map and set-up go on once that many are ready */
    /* 0x06 */ s16 racer_count;  /* the machines in the race, players included (30 at boot; VS Battle: the players) */
    /* 0x08 */ s16 race_class;   /* RACE_SETUP_CLASS_*: the class of the race, the computer machines' level */
    /* 0x0A */ s16 chosen_class; /* the class chosen on the menus (-1 at boot); sel_prolog restores race_class from
                                    it (the story mode, replays and the arcade mode set race_class) */
    /* 0x0C */ RaceSetupPlayer players[PAD_MAX_CONTROLLERS];
    /* 0x8C */ s16 cup;        /* course list (sel_cup_*) chosen on the course menu */
    /* 0x8E */ s16 cup_course; /* index of the course in the list */
    /* 0x90 */ s16 course;     /* course id */
    /* 0x92 */ s16 settings_row; /* SEL_RACE_SETTING_*: the cursor row of the sel module's race settings menu (the
                                    Time Attack menu of the mode menu keeps its row here too, 1: the records) */
    /* 0x94 */ u32 flags;       /* RACE_SETUP_FLAG_* */
    /* 0x98 */ u32 cancel_mask; /* 0x80000000 >> player: that player may go back with B */
    /* 0x9C */ s16 ax_ghost;    /* RACE_SETUP_AX_GHOST_*: the ghost chosen with the analog L / R triggers on the
                                   course menu of the arcade time attack (sel_course_course_menu); pilotpoint.c
                                   adds its bonus for beating it and clears it */
    /* 0x9E */ u8 main_port;    /* the controller port that leads the menus (its Z toggles the alternative music,
                                   sel_update_bgm_alt; it may go back with B, cancel_mask) */
    /* 0x9F */ u8 slider[PAD_MAX_CONTROLLERS]; /* per-player setting 0..100 (machine set-up screen) */
    /* 0xA3 */ u8 unused_A3;
    /* 0xA4 */ void* scene_work; /* the sel module's SelSceneWork records, one per scene (sel/sel.h; set by
                                    sel_prolog, NULL at boot) */
    /* 0xA8 */ u8 unused_A8[8];
    /* 0xB0 */ SelMapPos map_pos[PAD_MAX_CONTROLLERS];     /* each player's cell of the sel module's machine map */
    /* 0xC0 */ SelMapPos map_follow_count[PAD_MAX_CONTROLLERS]; /* per coordinate: the moves along the other axis
                                                                   that left it unchanged; at three
                                                                   map_remembered follows the cursor
                                                                   (RACE_SETUP_FLAG_MAP_FOLLOW) */
    /* 0xD0 */ SelMapPos map_remembered[PAD_MAX_CONTROLLERS];   /* the row a move between columns keeps and the
                                                                   column a move between rows keeps
                                                                   (machine_map_move_player; map_pos at the start
                                                                   of the screen) */
    /* 0xE0 */ s32 player_frame[PAD_MAX_CONTROLLERS]; /* g_frame_counter at sel_stamp_player */
    /* 0xF0 */ s32 event_frame[PAD_MAX_CONTROLLERS];  /* g_frame_counter at sel_set_player_event */
    /* 0x100 */ s32 event[PAD_MAX_CONTROLLERS];       /* RACE_SETUP_EVENT_*: the screen of the last A / B */
    /* 0x110 */ s32 event_arg[PAD_MAX_CONTROLLERS];   /* 1: A (decided), 0: B (went back) */
    /* 0x120 */ s32 ready_frame;                      /* g_frame_counter at sel_stamp_ready (0: none) */
    /* 0x124 */ s32 timer;  /* countdown of the set-up screen with RACE_SETUP_FLAG_AX (sel_timer_*), -1: off */
    /* 0x128 */ u8 timer_stopped; /* while set the countdown does not run (sel_frame); sel_timer_set clears it,
                                     nothing sets it */
    /* 0x129 */ u8 help_icons_on; /* the help bar shows its button icons and captions (sel_disp_help_icons): set
                                     when a screen starts, cleared once its choice is decided */
    /* 0x12A */ u8 unk_12A[2];    /* the arcade mode's set-up writes 1 and 0; nothing reads them */
    /* The race settings menu of the sel module (sel_vs_settings_menu, sel_practice_settings_menu; drawn by
     * sel_disp_race_settings): the vs_ settings are VS Battle's, the practice_ ones Practice's. sel_setup_race
     * hands them to game.c. */
    /* 0x12C */ s16 practice_cpu_count;   /* the computer machines, 0..29 (0 at boot) */
    /* 0x12E */ s16 vs_monitor_shows_map; /* three players: the fourth part of the screen shows the course map, else
                                             the live camera (0 at boot) */
    /* 0x130 */ s16 vs_with_cpu;          /* "CPU With": computer machines fill the race up to four (0 at boot) */
    /* 0x132 */ s16 vs_handicap_on;       /* "Handicap" (1 at boot; game_add_extra_flags 0x20000) */
    /* 0x134 */ s16 vs_split_is_vertical; /* two players: the screen is split vertically, else horizontally (1 at
                                             boot) */
    /* 0x136 */ s16 practice_restore_on;  /* "Restore" (1 at boot; game_add_extra_flags 0x8000) */
    /* 0x138 */ s16 vs_restore_on;        /* "Restore" (1 at boot; game_add_extra_flags 0x8000) */
    /* 0x13A */ s16 practice_laps;        /* 1..20, 0: "Free Run" (0 at boot) */
    /* 0x13C */ s16 vs_laps;              /* 1..20 (3 at boot) */
    /* 0x13E */ u8 unused_13E[2];
    /* 0x140 */ RaceSetupTrans trans;
} RaceSetup; /* size = 0x14C (console) */

extern RaceSetup g_race_setup;

/* Wait of one player on the machine set-up screen. */
typedef struct SelWait SelWait;
struct SelWait {
    /* 0x00 */ s16 state; /* SEL_WAIT_* */
    /* 0x04 */ s32 frames;
    /* 0x08 */ u8 active; /* sel_wait_update polls `poll` while set */
    /* 0x0C */ u8 (*poll)(SelWait* wait, void* arg);
    /* 0x10 */ void* poll_arg;
    /* 0x14 */ s32 (*done)(SelWait* wait, void* arg); /* called once poll returned 1 */
    /* 0x18 */ void* done_arg;
};
/* SelWait.state */
#define SEL_WAIT_CHOOSING 0                                 /* the player still chooses */
#define SEL_WAIT_DECIDED 1                                  /* decided; the deciding motion plays */
#define SEL_WAIT_READY 2 /* ready (the motion has ended) */ /* size = 0x1C */

/* The pilot model objects of rob.c (main_rel 0x8E4A4-0x981C4; the types live here because the set-up
 * screen code of this unit declared them first; rob.c owns them). */

/* The motion player of a SelCar's model: a MotModel of motasglist.c (main/motasglist.h), one per motion
 * slot. The field names rob.c, accessory.c and the interview module use (bones, motions, blend_step, blend_length,
 * flags (bit 0x1 set with the "SEL_DEC" motion: MOT_PLAY_ONCE; bit 0x4: MOT_PLAY_LOOPED, rob.c 0x8F62C then
 * re-reads the root place / restarts the blink timer), start (first frame), end (last frame),
 * frame_prev (the playback speed), frame, frame_end (rob 0x95120: the motion has ended once frame >=
 * frame_end)) are kept there. */
typedef struct MotModel SelCarMotion;

/* Motion slot of a SelCar (rob 0x933D8 starts a motion by index, 0x934CC by name, 0x935E4 by name with
 * blending): the body, the hands, the face, the lips, the eyes and the props (SelCar.anim ... acce). */
struct MotNameList; /* main/mta_file.h */

typedef struct SelCarAnim {
    /* 0x00 */ u16 index; /* the motion playing: its index in `names` (rob 0x933D8 sets it) */
    /* 0x02 */ u8 pad_02[2];
    /* 0x04 */ void* skl; /* the body slot: the "<pilot>.skl" skeleton file (rob 0x95950) */
    /* 0x08 */ SelCarMotion* motion;
    /* 0x0C */ const struct MotNameList* names; /* the ".mta" motion file; it starts with the names of its
                                                   motions (game 0x41418 returns the n-th; the interview's camera
                                                   debug menu counts them) */
    /* 0x10 */ MotAsgState state; /* the last report of the slot's MotAsgList channel (rob 0x8F62C) */
    /* 0x1C */ s32 hold;          /* non-zero: the slot keeps playing its own motion instead of following
                                     the MotAsgList (rob 0x93734 sets it for the motions named after the body
                                     motion, the debug menu for the motions it picks) */
} SelCarAnim; /* size = 0x20 */

/* Lip synchronisation of a pilot (SelCar.lip_sync; rob 0x97288 runs it from a ".lip" file while a voice
 * plays). */
typedef struct SelCarLip {
    /* 0x00 */ s8 active;     /* rob 0x8F62C poses the lip motion from it while set */
    /* 0x01 */ s8 start;      /* starts the voice on the next update */
    /* 0x02 */ s8 shape;      /* current mouth shape (0..7, the "LIP_A".. motions) */
    /* 0x03 */ s8 shape_prev; /* the shape blended from */
    /* 0x04 */ s32 shape_frames;
    /* 0x08 */ s32 blend_frames;
    /* 0x0C */ f32 blend; /* weight of shape_prev (1 -> 0) */
    /* 0x10 */ f32 level;
    /* 0x14 */ f32 level_prev;
    /* 0x18 */ s32 pos;   /* current sample of `data` */
    /* 0x1C */ s32 arc_id;     /* the archive of the pilot's lip files ("lip/<pilot>.lip.arc", rob 0x97F1C);
                                  kept when the lip sync is cleared (rob 0x98104) */
    /* 0x20 */ const void* file; /* the voice's ".ltt" file (rob 0x97F80): a big-endian word count, then
                                    `count` big-endian words */
    /* 0x24 */ s32 count; /* samples in `data` */
    /* 0x28 */ const u32* data; /* the samples (in `file`; big-endian, read with read_be_u32): bits 29-31 the
                                   mouth shape (the "LIP_A".. motions), bits 0-28 the level times 65536 */
    /* 0x2C */ char* voice; /* name of the voice (its ".ahx" file; a copy allocated by rob 0x97F80) */
} SelCarLip; /* size = 0x30 */

/* SelCar.flags */
#define SEL_CAR_FLAG_NO_UPDATE 0x80000000u /* rob_update does nothing for the model while it is set (no motion, no
                                              pose); cleared when a motion starts, set at the end of "SEL_DEC" in
                                              MD_GAME and by the winning module */
#define SEL_CAR_FLAG_HIDDEN 0x40000000u   /* rob 0x92554 draws nothing */
#define SEL_CAR_FLAG_NO_ACCESSORY 0x20000000u /* rob 0x8F62C does not run accessory_update */
#define SEL_CAR_FLAG_LOOK 0x10000000u     /* rob 0x8F62C turns the head (bone 5) towards SelCar.look_at */
#define SEL_CAR_FLAG_PLAIN 0x08000000u    /* rob 0x92554: the "_BOARD" part is drawn without scrolling its
                                             textures, and the skin matrices are reset after each part */

/* Model sets of a SelCar (SelCar.gmas): the full model and the "_3000", "_1000", "_500", "_100" ones. */
#define SEL_CAR_GMA_NUM 5
/* Colour variants of a pilot model (SelCar.tpls: "", "_cv1", "_cv2", "_cv3"). */
#define SEL_CAR_COLOR_NUM 4
/* Prop motion slots (SelCar.acce). */
#define SEL_CAR_ACCE_NUM 20

struct Gma; /* dol/avload.h */
struct Tpl; /* dol/avload.h */

/* A part of a pilot model (SelCar.parts, rob.c data): the model of that name in the pilot's gma (the
 * interview module draws the "_BOARD" part on its own). The same tables as driver.c's CarPilotPart. */
typedef CarPilotPart SelCarPart;

/* Pilot model object of the set-up screen and the menus (rob.c), initialised by rob 0x8F198. */
typedef struct SelCar {
    /* 0x000 */ s32 active;                   /* set up (rob 0x8E7D0); rob 0x8F494 frees it */
    /* 0x004 */ s32 arc_ids[SEL_CAR_GMA_NUM]; /* archive of each model set (-1: none) */
    /* 0x018 */ u32 flags;                    /* SEL_CAR_FLAG_* */
    /* 0x01C */ MotAsgList* mal;              /* drives the hand / face / lip motions (rob 0x967A8) */
    /* 0x020 */ void* mal_file;               /* the "<pilot>_common.mal" file */
    /* 0x024 */ u32 unk_024;               /* cleared by rob_setup, never read */
    /* The number of the rest motion of each motion slot that follows the MotAsgList ("TE_R", "FACE", "LIP",
       "EYE", "ACCE"), set when the list's motion names are resolved (rob 0x96968 ...; 0: no motion file). */
    /* One-member unions: these fields were union members, and clang's type-based alias rules treat a union member
       differently from a plain field, so flattening them would change the generated code. */
    union {
        /* 0x028 */ s32 hand_rest;
    };
    union {
        struct {
            /* 0x02C */ s32 face_rest;
            /* 0x030 */ s32 lip_rest;
            /* 0x034 */ s32 eye_rest;
            /* 0x038 */ s32 acce_rest[SEL_CAR_ACCE_NUM];
        };
    };
    /* 0x088 */ s32 model; /* model id (sel_machine_get_model / _get_variant): the pilot (rob.c tables) */
    /* 0x08C */ s32 gma_index;      /* which of gmas is shown (rob 0x8E7D0 sets 0..4 from gma_mask) */
    /* 0x090 */ s32 gma_index_prev; /* gma_index the accessories of accessory.c were created for */
    /* 0x094 */ u32 gma_mask;       /* model sets loaded: bit 0x80000000 >> n for gmas[n] */
    /* 0x098 */ u8 color; /* colour variant set with rob 0x8E728 (the interview module compares before setting) */
    /* 0x099 */ u8 pad_099[3];
    /* 0x09C */ u32 color_mask; /* colour variants loaded: bit 0x80000000 >> n for variant n */
    /* 0x0A0 */ s16 rot_y; /* orientation and placement of the model (accessory.c draws with them) */
    /* 0x0A2 */ s16 rot_x;
    /* 0x0A4 */ s16 rot_z;
    /* 0x0A6 */ u8 pad_0A6[2];
    /* 0x0A8 */ Vec pos;
    /* 0x0B4 */ f32 y_offset; /* added to pos.y when the model is placed (rob_setup clears it, nothing else
                                 writes it) */
    /* 0x0B8 */ f32 scale;
    /* 0x0BC */ const SelCarPart* parts[SEL_CAR_GMA_NUM]; /* per model set: its parts (rob.c data) */
    /* 0x0D0 */ s32 part_counts[SEL_CAR_GMA_NUM];
    /* 0x0E4 */ struct Gma* gmas[SEL_CAR_GMA_NUM]; /* the model sets; accessory.c finds the accessory models
                                                    (named "..._vtx") in gmas[gma_index] */
    /* 0x0F8 */ struct Tpl* tpls[SEL_CAR_GMA_NUM][SEL_CAR_COLOR_NUM]; /* textures per model set and colour */
    /* 0x148 */ SelCarAnim anim;   /* the body ("<pilot>_win.mta" / "<pilot>_test.mta") */
    /* 0x168 */ SelCarAnim hand_r; /* "<pilot>_hand.mta" */
    /* 0x188 */ SelCarAnim hand_l; /* the same motion file as hand_r */
    /* 0x1A8 */ SelCarAnim face;   /* "<pilot>_face.mta" */
    /* 0x1C8 */ SelCarAnim lip;    /* "<pilot>_lip.mta" */
    /* 0x1E8 */ SelCarAnim eye;    /* "<pilot>_eye.mta" */
    /* 0x208 */ SelCarAnim acce[SEL_CAR_ACCE_NUM]; /* the props (rob.c's prop motion table) */
    /* 0x488 */ SelCarLip lip_sync;
    /* 0x4B8 */ u32 blink_timer; /* frames until the eye motion plays again */
    union {
        /* 0x4BC */ u32 tex_scroll[4]; /* texture scroll counters of the "_BOARD" part (rob 0x92554, interview
                                          0x613C): entry n grows per frame for the textures that use texture
                                          matrix n, which is translated by (entry % 1000) / 1000; rob 0x8E7D0
                                          clears 0x4BC and 0x4C0 as words and 0x4C4 as a byte */
        struct {
            /* 0x4BC */ u8 pad_4BC[8];
#if !defined(__BYTE_ORDER__) || __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
            /* port: on the console `slot` is the most significant byte of the big-endian word tex_scroll[2] (the
               board's texture scroll counter of matrix 2 carries into it, and its value is part of that counter);
               keep the same aliasing on little-endian hosts instead of overlapping the low byte, which the
               scrolling would change every frame */
            u8 pad_4C4[3];
#endif
            /* 0x4C4 */ u8 slot; /* the winning module: the racer (entry of g_car_race_info) the model belongs to;
                                    its "set_winner_rank" / "set_other_rob_pos" tasks place the model by it */
        };
    };
    /* 0x4CC */ u8 unused_4CC[8]; /* not used by the game */
    /* 0x4D4 */ Vec look_at; /* SEL_CAR_FLAG_LOOK: where the head looks */
} SelCar; /* size = 0x4E0 (console) */

/* Extra model objects of the machines with variants (sel_machine_get_kind: up to 2). */
#define SEL_VARIANT_NUM 2

/* Per-player objects of a machine's extra models (sel_machine_get_variant), each a SelCar run by
 * its own "RobExec" task (car 0x8F62C) and loaded from a pilot archive (sel_rob_arc_path). */
typedef struct SelRob {
    /* 0x000 */ SelCar variants[SEL_VARIANT_NUM];
} SelRob; /* size = 0x9C0 */

/* Models of a machine (SelMachineModel.gmas; the sel module indexes them with
 * SelMachineSetup.disp_shift). Six slots: car.c 0x80294 loads models into the first five; in a race
 * car.c 0x83D28 picks a slot by comparing the machine's size on the screen with their lod_size values (slot 5:
 * nothing drawn, see bg_cas.c emblem_view_is_ready_race). */
#define SEL_MACHINE_GMA_NUM 6
struct Gma;
struct GmaModel;
typedef struct SelMachineGma {
    /* 0x0 */ struct GmaModel** part_models; /* the models of gma by index (car.c 0x80294 copies
                                                gma->models[i].model; bg_cas.c draws a part's model) */
    /* 0x4 */ struct Gma* gma;
    /* 0x8 */ s16 lod_size; /* the slot is drawn while the machine's size on the screen is larger (car.c
                               car_model_select_lod); 50, 30, 20, 4, -1, -1 (car.c 0x80294) */
    /* 0xA */ u8 pad_A[2];
} SelMachineGma; /* size = 0xC (console) */

/* SelMachineModel.flags */
#define SEL_MACHINE_MODEL_FLAG_PARTS 0x04000000u    /* a custom machine made of parts: its models are the
                                                       SelMachineDisp `custom` (sel_static_disp.c) */
/* the machine is a wreck: car.c draws its crash model ("init/crashmdl.gma") instead of the machine, without its
 * pilot, glow and shadow, bg_cas.c no emblems, and a machine that hits it makes it fall off; stcoli.c sets it when
 * a wrecked or stopped machine comes to rest; it is cleared when the model is hidden (coli_car_fall_off,
 * coli_car_destroy), when the machine has controls again (effect_car_update), when the machines are placed on the
 * grid (car_grid_place_all) and by the menus' machine view (sel_machine_view_draw) */
#define SEL_MACHINE_MODEL_FLAG_WRECK 0x00200000u
#define SEL_MACHINE_MODEL_FLAG_LOADED 0x00400000u /* car.c 0x80294 has set the model up (player, LOD
                                                     distances, .fmi file); 0x7F658 clears it */
#define SEL_MACHINE_MODEL_FLAG_COMMON 0x00100000u /* a generic machine: its files are "cmn_a/b/c"
                                                     (car.c 0x801F8) and driver.c creates no pilots */
#define SEL_MACHINE_MODEL_FLAG_PARAMS 0xF0000000u /* copied from CarModelParams.flags by car.c 0x80294 */
#define SEL_MACHINE_MODEL_FLAG_HIDDEN 0x01000000u   /* car.c car_disp_event draws nothing (car_grid_place_all
                                                     clears it) */
/* car.c car_disp_event resets the post-add colour (black) after the glow colour is set, before drawing the machine
 * (the winning module sets it on the podium) */
#define SEL_MACHINE_MODEL_FLAG_NO_POST_ADD 0x00040000u

/* Size of the console's buffer of a machine's .fmi file (SelMachineModel.fmi, main/fmi_file.h) and of the part
 * matrices allocated after it (SelMachineModel.part_mtxs, fmi.part_num of them: sizeof(Mtx)). */
#define SEL_MACHINE_FMI_SIZE FMI_FILE_SIZE
#define SEL_MACHINE_FMI_RECORD_SIZE 0x30
/* Texture / model copies a machine may keep (car.c 0x80294 with keep_copies: SelMachineModel.tpl_copies,
 * gma_copies). */
#define SEL_MACHINE_TPL_COPY_NUM 8
#define SEL_MACHINE_GMA_COPY_NUM 5

struct Tpl;
struct CarEmblemSet;

/* Display model of one machine (SEL_MACHINE_NUM of them), filled by car 0x80294. */
typedef struct SelMachineModel {
    /* 0x000 */ MachineFmi fmi; /* the machine's "<name>.fmi" file (car.c 0x80294; port: converted into the native
                                   structure by fmi_file_read, main/fmi_file.h): its part positions (car.c's part
                                   poses) and burners (burner.c) */
    /* 0x320 */ s16 player; /* index of the machine's player / racer, copied by car.c 0x80294 from its
                               first argument (bg_cas.c: emblems only for players 0..3) */
    /* 0x322 */ u8 pad_322[2];
    /* 0x324 */ s32 archive; /* archive slot of the machine, -1: none */
    /* 0x328 */ s8 machine;  /* machine id, -1: not loaded */
    /* 0x329 */ u8 pad_329[3];
    /* 0x32C */ Car* car; /* the machine's racer (car.c 0x82724 points it at its Car); driver.c poses the
                             pilots by it */
    /* 0x330 */ union { /* one member: kept a union so the generated code stays the same (see SelCar) */
        Mtx* part_mtxs; /* fmi.part_num matrices (SEL_MACHINE_FMI_RECORD_SIZE bytes each; car.c 0x80294 allocates
                           them, not cleared): where each extra part model of the machine (the models of a
                           model slot after the body, see car.c car_model_draw_parts) is drawn; car.c sets them
                           from the part positions of the .fmi file, posed per machine in a race */
    };
    /* 0x334 */ SelMachineGma gmas[SEL_MACHINE_GMA_NUM]; /* the machine's models */
    /* 0x37C */ struct Tpl* tex[SEL_COLOR_NUM]; /* TPL of each colour variant (colour n: tex[n % 4]) */
    /* 0x38C */ u8 gma_mask;                    /* bit n: gmas[n] was requested (CarModelParams.gma_mask) */
    /* 0x38D */ u8 pad_38D[3];
    /* 0x390 */ u32 flags; /* SEL_MACHINE_MODEL_FLAG_*; bit 0x00100000: driver.c creates no pilots */
    /* 0x394 */ struct Driver* drivers[1 + SEL_VARIANT_NUM]; /* the pilot and the extra models (driver.c,
                                                                sel_machine_get_model / _get_variant) */
    /* 0x3A0 */ struct SelMachineDisp* custom; /* the part models of a custom machine (driver.c and sound.c
                                                  read the part ids of its records) */
    /* 0x3A4 */ struct CarEmblemSet* emblem_set; /* the emblem models of the machine (car.c 0x7F254 loads them:
                                                 the sel module, car.c 0x82C70); NULL: none */
    /* 0x3A8 */ s32 tex_size;  /* debug statistics of the last load (car.c 0x80294): bytes of texture data */
    /* 0x3AC */ f32 tex_pct;   /* tex_size in percent of the arena */
    /* 0x3B0 */ s32 gma_size;  /* bytes of model vertex data */
    /* 0x3B4 */ f32 gma_pct;   /* gma_size in percent of the arena */
    /* 0x3B8 */ s16 color;     /* colour variant shown */
    /* 0x3BA */ s16 model_slot; /* the model slot drawn (gmas[] index, 0..4; CAR_LOD_NONE: not drawn;
                                   car_model_select_lod picks it by the size on the screen); driver.c animates
                                   and draws the pilots only while it is 0 or 1; the emblem models are loaded
                                   for this slot (car.c 0x82C70) */
    /* 0x3BC */ s32 mat_color;  /* car_model_set_mat_color (the story module): 0xRRGGBBxx, the colour the meshes
                                   of colour index xx get as ambient and material colour (car_model_mat_callback);
                                   -1: none (car.c 0x80294) */
    /* 0x3C0 */ void* tpl_copies[SEL_MACHINE_TPL_COPY_NUM]; /* per colour: a copy of the TPL file kept by
                                                              archive_load_tpl_ex (NULL: none) */
    /* 0x3E0 */ u32 tpl_copy_sizes[SEL_MACHINE_TPL_COPY_NUM];
    /* 0x400 */ void* gma_copies[SEL_MACHINE_GMA_COPY_NUM]; /* per model slot: a copy of the GMA file */
    /* 0x414 */ u32 gma_copy_sizes[SEL_MACHINE_GMA_COPY_NUM];
    /* 0x428 */ u8 unused_428[0x18]; /* not used by the game */
} SelMachineModel; /* size = 0x440 (console) */

/* Machine display of the set-up screen (sel_static_disp 0x14DB48 / 0x14DBCC). */
/* The part records of a body part's .fmi file (MachineFmi.parts): where the booster and the cockpit sit on the
 * body. */
#define SEL_PART_FMI_POS_BOOSTER 0
#define SEL_PART_FMI_POS_COCKPIT 1
#define SEL_PART_FMI_POS_NUM 2
/* One part (body, cockpit, booster) of a SelMachineDisp. */
typedef struct SelMachineDispRecord {
    /* 0x000 */ s16 part_id; /* the part shown */
    /* 0x002 */ u8 unused_002[0x1E]; /* not used by the game */
    /* 0x020 */ MachineFmi fmi; /* the part's "parts_<name>.fmi" file (sel_static_disp 0x14D728; port: converted
                                   by fmi_file_read like SelMachineModel.fmi): the booster's burners
                                   (burner_create_car), the positions of the booster and the cockpit on a body
                                   (part records SEL_PART_FMI_POS_*) */
    /* 0x340 */ struct Tpl* tpl; /* the part's textures (car.c 0x7F658 / 0x80294 test and measure it) */
    /* 0x344 */ void* models[SEL_MACHINE_GMA_NUM]; /* model (Gma) of each model slot (SelPartsSpec.variant_mask
                                                       bit n; NULL: not loaded). The sel module and bg_cas.c
                                                       use the first four */
    /* 0x35C */ u8 unused_35C[4]; /* not used by the game */
} SelMachineDispRecord; /* size = 0x360 (console) */

/* The models of a machine made of parts (a custom machine): one record per part (sel_static_disp.c). */
typedef struct SelMachineDisp {
    /* 0x000 */ SelMachineDispRecord records[SEL_PART_NUM];
} SelMachineDisp; /* size = 0xA20 (console) */

/* The machine set-up screen (one instance in game.c's work block, its waits, cars and pilots follow
 * it there). */
typedef struct SelMachineSetup {
    /* 0x00 */ u8 unused_00[4];       /* not used by the game */
    /* 0x04 */ SelCar* cars;            /* [PAD_MAX_CONTROLLERS] */
    /* 0x08 */ SelRob* robs;            /* [PAD_MAX_CONTROLLERS] */
    /* 0x0C */ SelMachineModel* models; /* [SEL_MACHINE_NUM] */
    /* 0x10 */ SelMachineDisp* disp;    /* [PAD_MAX_CONTROLLERS] */
    /* 0x14 */ s16 disp_shift;          /* bit number passed to the displays and car models */
    /* 0x16 */ s16 model_shift;         /* bit number of the car model parameters */
    /* 0x18 */ u32 gma_mask;            /* the pilot model sets to load (SelCar.gma_mask: SEL_ROB_ARC_DETAIL_*,
                                           0x80000000 the full model), chosen by the number of players */
    /* 0x1C */ SelWait* waits;          /* [PAD_MAX_CONTROLLERS] */
    /* 0x20 */ CarView* views;          /* one per view (up to 4) */
    /* 0x24 */ CarView* views2;         /* one per view (up to 4) */
    /* 0x28 */ s32 car_task_priority;   /* priority of the car / pilot tasks */
    /* 0x2C */ s32 disp_task_priority;  /* priority of the SelS_MachineConfigDisp task */
    /* 0x30 */ u32 color_mask;          /* the pilot models' colour variants to load (SelCar.color_mask;
                                           sel_robs_create; 0xF0000000: all four) */
    /* 0x34 */ s32 load_from_archives;  /* non-zero: the pilot models come from the pilot archives, 0: from the
                                           disc (sel_robs_create, sel_robs_free) */
    /* 0x38 */ u8 unused_38[0x28];      /* not used by the game */
    /* 0x60 */ s32 unk_60;              /* set to 1 by the sel module and game.c, never read */
    /* 0x64 */ u8 unused_64[4];         /* not used by the game */
} SelMachineSetup;                      /* size = 0x68 (console; the sel module's instance) */

void sel_init_part_colors(void);
void sel_machine_setup_init(SelMachineSetup* setup, void* car_tasks, void* disp_tasks, s32* car_task_ids,
                            s32* rob_task_ids, s32* disp_task_id);
s32 sel_machine_setup_update(SelMachineSetup* setup, void* car_tasks, void* disp_tasks, s32* car_task_ids,
                             s32* rob_task_ids, s32* disp_task_id, s32 no_load_wait);
void sel_machine_setup_exit(SelMachineSetup* setup, void* car_tasks, void* disp_tasks, s32* car_task_ids,
                            s32* rob_task_ids, s32* disp_task_id);
void sel_set_custom_part_colors(s16 record, s16 variant);
void sel_apply_part_colors(s16 record, s16 variant);
void sel_views_init(CarView* views, s16 num, u16 width, u16 height);
void sel_views_free(CarView* views, s16 num);
s32 sel_wait_update(SelWait* wait);
void sel_wait_clear(SelWait* wait);
void sel_free_unused_textures(SelMachineModel* models);
void sel_machine_models_clear(SelMachineModel* models);
void sel_machine_disp_free(SelMachineDisp* disp);
s16 sel_find_machine_by_model(s32 model);
s16 sel_machine_get_base(s16 machine);
s16 sel_machine_get_model(s16 machine);
s32 sel_machine_get_kind(s16 machine);
s32 sel_machine_get_variant(s16 machine, s16 index);

/* The reduced model sets of a pilot (the model set bits of SelCar.gma_mask: 0x80000000 >> n for gmas[n]; the full
 * model 0x80000000 has no suffix) and the size suffix of their archive (sel_rob_arc_path). More players get the
 * smaller sets (game.c, sel.c). */
#define SEL_ROB_ARC_DETAIL_HIGH 0x40000000   /* "_3000" */
#define SEL_ROB_ARC_DETAIL_MEDIUM 0x20000000 /* "_1000" */
#define SEL_ROB_ARC_DETAIL_LOW 0x10000000    /* "_500" */

/* The course lists (sel_cup_*): SEL_CUP_NUM lists of up to SEL_CUP_COURSE_NUM course ids, -1: none.
 * Lists 1..4 are the four grand prix cups, SEL_CUP_AX the AX cup (whose courses count once
 * unlocked). */
#define SEL_CUP_NUM 11
#define SEL_CUP_COURSE_NUM 6
#define SEL_CUP_AX 5

/* The alternative music of two venues, toggled with Z on the course choice (sel_update_bgm_alt) once
 * unlocked; sound.c then plays music 0x2C (g_sel_bgm_alt_a, venues 1 and 0x11) or 0x2B
 * (g_sel_bgm_alt_b, venue 4) instead of the course music. game.c clears both. */
extern u8 g_sel_bgm_alt_a;
extern u8 g_sel_bgm_alt_b;

void sel_rob_init(s16 machine, SelRob* rob, u32 mask, u32 mask2, s32 load);
char* sel_rob_arc_path(s32 model, s32 size);
void sel_play_wait_motion(s16 player, s16 machine, SelCar* car, SelRob* rob, s32 when_ended, const char** names,
                          u8 name_num);
void sel_play_decide_motion(s16 player, s16 machine, SelCar* car, SelRob* rob, SelWait* wait);
s16 sel_cup_get_course(s16 cup, s16 index);
void sel_cup_find_course(s16 course, s16* cup, s16* index);
s16 sel_cup_count_courses(s16 cup);
void sel_set_custom_machines(CustomMachine* machines);
CustomMachine* sel_get_custom_machines(void);
void sel_stamp_player(s16 player);
void sel_set_player_event(s16 player, s32 event, s32 arg);
void sel_stamp_ready(void);
void sel_clear_stamps(void);
void sel_timer_set(s32 frames);
BOOL sel_timer_is_off(void);
s32 sel_timer_get(void);
void sel_mini_stage_start(EventList* events, s32* event_id, s32 level, u8* course);
void sel_mini_stage_nop(void);
void sel_mini_stage_stop(EventList* events, s32* event_id);
void sel_update_bgm_alt(s16 course);

/* ------------------------------------------------------------------------------------------------
 * Scripted computer drivers (main_rel 0x12F4A8-0x130EE8; no strings name the source file, the code
 * lies between sel_static.c and custom_memcard.c)
 * --------------------------------------------------------------------------------------------- */

void cpu_script_drive(Car* car);
void cpu_script_follow(Car* car);

/* The functions of rob.c that work on SelCar (most users of SelCar call them). */
#include "main/rob.h"

#endif
