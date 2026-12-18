/* spline.h - funcdb unit "spline" of main.rel (main_rel 0xF4F08-0xFA6C0). Named after the only file
 * name string of the area ("spline.c", used by spline_make_table); like the reference decompilation the
 * unit covers several original source files whose names the game does not reveal:
 * - the cubic spline table and quaternion helpers (spline.c proper),
 * - the ember particles of background types 11 and 12 (functions of the background table),
 * - controller rumble requests,
 * - loading light descriptor lists into GX light objects,
 * - the game progress (unlocks and records saved on the memory card),
 * - the shop items besides machines and parts (story chapters, AX courses, staff ghosts, sounds).
 * main_rel 0xFA6C0-0xFB794 (background 13, Casino Palace, and its dice) are the start of bg_cas.c and
 * moved to that unit (tools/decomp/unit_overrides.csv). */
/* Subsystem document: docs/game/collision.md */
#ifndef FZGX_MAIN_SPLINE_H
#define FZGX_MAIN_SPLINE_H

#define UNIT_main_rel_spline

#include "game.h"
#include "main/_prolog.h"
#include "main/light.h"

/* ------------------------------------------------------------------------------------------------
 * Spline table and quaternion helpers
 * --------------------------------------------------------------------------------------------- */

/* spline_eval and spline_quat_squad are also called by ghost.c (the same names here and at its
 * callers) */
f32 spline_eval(u32 n, const f32* x, const f32* y, const f32* z, f32 t);
void spline_make_table(u32 n, const f32* x, const f32* y, f32* z);
void spline_quat_squad(Quaternion* out, u32 n, const f32* times, const Quaternion* rots, f32 t);
void spline_quat_squad_point(Quaternion* out, const Quaternion* prev, const Quaternion* cur, const Quaternion* next);
void spline_quat_slerp(Quaternion* out, const Quaternion* a, const Quaternion* b, f32 t);

/* ------------------------------------------------------------------------------------------------
 * Ember particles of background types 11 and 12: EMBER_PARTICLE_NUM orange glowing particles that
 * drift upwards in a EMBER_CELL_SIZE cube which is repeated 3x3x3 times around the camera; they are
 * stretched along their screen motion when the camera moves fast.
 * --------------------------------------------------------------------------------------------- */

#define EMBER_PARTICLE_NUM 36
#define EMBER_CELL_SIZE 6.0f

typedef struct EmberParticle {
    /* 0x00 */ Vec pos;      /* inside the cell: 0 .. EMBER_CELL_SIZE */
    /* 0x0C */ Vec prev_pos; /* pos of the previous frame */
    /* 0x18 */ Vec vel;
    /* 0x24 */ f32 alpha;     /* 0 .. 1 */
    /* 0x28 */ f32 size;      /* half the width of the drawn quad */
    /* 0x2C */ f32 base_size; /* size flickers below this */
    /* 0x30 */ s32 life;      /* frames left; 0: free */
} EmberParticle;              /* size = 0x34 */

/* The work block (BackgroundWork.work of g_bg_work). */
typedef struct EmberWork {
    /* 0x00 */ GXTexObj* tex;  /* the particle texture: model 20 of init/efcmdl.gma */
    /* 0x04 */ GXTexObj* tex2; /* the same texture (not used here) */
    /* 0x08 */ f32 cam_speed;  /* distance the camera moved since the last frame */
    /* 0x0C */ f32 density;    /* eases from 0 to 1: share of the particles that are spawned */
    /* 0x10 */ s32 active;     /* the effect runs (only with fewer than 2 screens) */
    /* 0x14 */ EmberParticle particles[EMBER_PARTICLE_NUM];
} EmberWork; /* size = 0x764 (console) */

/* The nine entries of background types 11 and 12 in the background function table of burner.c
 * (s_bg_funcs, 9 functions per type; entry 2 is called every frame by main_rel 0x9A578). */
void bg_ember_nop0(void);
void bg_ember_init(void);
void bg_ember_nop2(void);
void bg_ember_update(void);
void bg_ember_nop4(void);
void bg_ember_draw(void);
void bg_ember_nop6(void);
s32 bg_ember_query7(s32 index, void* item);
s32 bg_ember_query8(s32 index, void* item);

/* ------------------------------------------------------------------------------------------------
 * Controller rumble. Requests are collected per controller port and applied by rumble_event (an
 * event of game.c / the option module) once per frame.
 * --------------------------------------------------------------------------------------------- */

/* Rumble kinds: 1-4 rumble for a number of frames (1 has the highest priority; 3 and 4 pulse every
 * other frame), 5 and 6 stop the motor (PAD_MOTOR_STOP_HARD / PAD_MOTOR_STOP). RUMBLE_STEADY_HARD ends
 * with PAD_MOTOR_STOP_HARD; RUMBLE_PULSE_HARD uses PAD_MOTOR_STOP_HARD between its pulses and ends with
 * PAD_MOTOR_STOP. */
#define RUMBLE_NONE 0
#define RUMBLE_STEADY_HARD 1 /* runs all the time, ends with PAD_MOTOR_STOP_HARD */
#define RUMBLE_STEADY 2      /* runs all the time, ends with PAD_MOTOR_STOP */
#define RUMBLE_PULSE 3       /* every other frame, PAD_MOTOR_STOP in between */
#define RUMBLE_PULSE_HARD 4  /* every other frame, PAD_MOTOR_STOP_HARD in between */
#define RUMBLE_STOP_HARD 5
#define RUMBLE_STOP 6
/* Longest rumble a request may ask for (frames). */
#define RUMBLE_TIME_MAX 180

void rumble_init(void);
void rumble_event(void* arg);
void rumble_disable(void);
void rumble_request_car(s32 car, s32 kind, s32 time);
void rumble_request(s32 port, s32 kind, s32 time);
void rumble_set_port_mask(u8 mask);
u8 rumble_get_port_mask(void);
void rumble_stop_all(void);

/* ------------------------------------------------------------------------------------------------
 * Light descriptor lists (light.h LightDesc)
 * --------------------------------------------------------------------------------------------- */

void light_load_single(LightDesc* desc);
void light_event_game(void* list);
void light_event_car(void* list);

/* ------------------------------------------------------------------------------------------------
 * Game progress: what the player unlocked and the time attack records. Saved on the memory card
 * encrypted (MemcardSaveData.progress of memcard.h); progress_decrypt (main_rel 0xF8918) decrypts
 * it, progress_encrypt (0xF85A0) encrypts it.
 *
 * Pilots (machines, 0 .. MAIN_PILOT_NUM-1) and custom parts (0 .. PROGRESS_PART_NUM-1) each have
 * three bit sets: "available" (sold in the shop of the customize module), "unlocked" (bought: can
 * be used) and "new" (shown as new; set when an item becomes available, cleared when it is
 * unlocked). The per-item flag words used for the defaults come from main_rel 0x8D5F0 (car.c,
 * pilots) and 0x14D6D8 (custom parts): bit 31 (pilots: unlocked from the start; parts: a part
 * group, see progress_add_ax_garage_parts), bit 30 (parts: unlocked from the start), bit 29
 * (available from the start, never marked new), bit 28 (left out of the bulk "make available"
 * functions).
 * --------------------------------------------------------------------------------------------- */

/* Custom parts handled by the progress (CARDATA_PART_CATEGORY_NUM * CARDATA_PART_NUM of
 * _prolog.h). Parts 0..63 use bit n of word [0] of the part bit sets, parts 64.. bit (n - 64) of
 * word [1]. */
#define PROGRESS_PART_NUM 75

/* Number of time attack records (GameProgress.records): 8 groups (cups) of 6 courses, initialised from
 * the staff ghost times (progress_reset passes i / 6 and i % 6 to progress_init_record; the sel
 * module's record screen resets one). */
#define PROGRESS_RECORD_NUM 48

/* Times are packed as (minutes << 20) | (seconds << 12) | milliseconds. */
#define PROGRESS_TIME(min, sec, msec) (((u32)(min) << 20) | ((u32)(sec) << 12) | (u32)(msec))
/* The slowest time (9'59"999): the default time of ProgressRecord.lap_record. */
#define PROGRESS_TIME_MAX PROGRESS_TIME(9, 59, 999)

/* Entries of the ranking of a ProgressRecord. */
#define PROGRESS_RECORD_RANK_NUM 10
/* Length of a ProgressRecordEntry name (not always NUL-terminated: filled with strncpy). */
#define PROGRESS_RECORD_NAME_LEN 16

/* One entry of a time attack record. */
typedef struct ProgressRecordEntry {
    /* 0x00 */ u32 time;   /* PROGRESS_TIME format; defaults: 4x the staff ghost time (whole seconds) */
    /* 0x04 */ u32 best_lap; /* PROGRESS_TIME format: the best lap of the run (GameRacerResult.best_lap); defaults:
                                1.5x the staff ghost time (whole seconds) */
    /* 0x08 */ char name[PROGRESS_RECORD_NAME_LEN]; /* Shift-JIS */
    /* 0x18 */ u16 max_speed; /* the top speed of the run (GameRacerResult.max_speed); 0 in the defaults */
    /* 0x1A */ u8 machine;    /* machine id (0-based) */
    /* 0x1B */ u8 face;       /* the pilot face icon (GameRacerResult.face); the machine id in the defaults */
    /* 0x1C */ u8 slider;     /* the machine setting slider, 0..100 (GameRacerResult.slider); 50 in the defaults */
    /* 0x1D */ u8 parts[3];   /* custom machine part ids (GameRacerResult.parts); 0xFF: none, as in the defaults */
} ProgressRecordEntry;        /* size = 0x20 */

/* The time attack record of one course (main_rel 0xFA1D8 fills in the defaults). */
typedef struct ProgressRecord {
    /* 0x000 */ ProgressRecordEntry ranking[PROGRESS_RECORD_RANK_NUM]; /* fastest first */
    /* 0x140 */ ProgressRecordEntry lap_record; /* the run with the best lap: time and best_lap hold that lap
                                                   (game.c); default: time PROGRESS_TIME_MAX, no name, machine 6 */
    /* 0x160 */ u16 max_speed;            /* the top speed reached on the course; 0 in the defaults */
    /* 0x162 */ u8 max_speed_machine;     /* machine id of the top speed run; 6 in the defaults */
    /* 0x163 */ u8 unk_163;               /* 1 in the defaults, 0 in game.c's scratch record; never read */
    /* 0x164 */ u8 max_speed_face;        /* its pilot face icon; 6 in the defaults */
    /* 0x165 */ u8 max_speed_slider;      /* its machine setting slider; 50 in the defaults */
    /* 0x166 */ u8 max_speed_parts[3];    /* its custom machine part ids; 0xFF in the defaults */
    /* 0x169 */ u8 unused_169[0x180 - 0x169]; /* not used by the game */
} ProgressRecord; /* size = 0x180 */

/* Story mode: chapter 0 (the prologue) and chapters 1..9, each with a bit (0x8000 >> chapter) in the
 * ProgressStory bit sets; three difficulties (GameProgress.story). Clearing a chapter on difficulty
 * d unlocks it on difficulty d + 1 (story module). */
#define PROGRESS_STORY_CHAPTER_NUM 10
#define PROGRESS_STORY_DIFFICULTY_NUM 3

/* The best time of a story chapter (ProgressStory.best_times); all zero: none yet. The story module
 * (story_race_result_init) stores the race time when it is the first or a better one. */
typedef struct ProgressStoryTime {
    /* 0x0 */ u8 min;
    /* 0x1 */ u8 sec;
    /* 0x2 */ u16 msec;
} ProgressStoryTime; /* size = 0x4 */

/* The story mode progress of one difficulty. */
typedef struct ProgressStory {
    /* 0x00 */ u16 chapters_unlocked; /* bit (0x8000 >> chapter): can be played (difficulty 0: bought in
                                         the shop, see shop_item_unlock) */
    /* 0x02 */ u16 chapters_cleared;  /* bit (0x8000 >> chapter) */
    /* 0x04 */ u16 chapters_available; /* only used in story[0]: the chapter is sold in the shop (made
                                          available after a grand prix, stcoli main_rel 0x2D524) */
    /* 0x06 */ u16 chapters_new;       /* only used in story[0]: the shop shows the chapter as new */
    /* 0x08 */ union {
        u8 best_times_bytes[0x28]; /* best_times as bytes: progress_clear_story_cleared clears them together
                                      with chapters_cleared */
        ProgressStoryTime best_times[PROGRESS_STORY_CHAPTER_NUM]; /* per chapter */
    };
} ProgressStory; /* size = 0x30 */

/* Bits of GameProgressExtra.master_class and .diamond_cup. */
#define PROGRESS_UNLOCK_DONE 0x01   /* unlocked */
#define PROGRESS_UNLOCK_NOTICE 0x02 /* set when it gets unlocked; the winning / interview modules show
                                       the announcement and clear it */

/* Grand prix difficulties (GameProgressExtra.cups_cleared): 0 Novice, 1 Standard, 2 Expert,
 * 3 Master. */
#define PROGRESS_GP_DIFFICULTY_NUM 4

/* The block at GameProgress + 0x4B5C (s_progress_extra points at it). */
typedef struct GameProgressExtra {
    /* 0x000 */ u8 unk_000;      /* 0x7C after progress_reset; never read */
    /* 0x001 */ u8 master_class; /* PROGRESS_UNLOCK_*: the Master difficulty (unlocked by winning the
                                    first three cups on Expert, game.c main_rel 0x40224) */
    /* 0x002 */ u8 diamond_cup;  /* PROGRESS_UNLOCK_*: the Diamond Cup (unlocked by winning the first
                                    three cups on Standard or higher, game.c main_rel 0x4017C) */
    /* 0x003 */ u8 cups_cleared[PROGRESS_GP_DIFFICULTY_NUM]; /* bit (1 << cup): grand prix cup (0-based)
                                                               won on that difficulty */
    /* 0x007 */ u8 unused_007; /* not used by the game */
    /* 0x008 */ u8 camera_mode; /* the race camera view the player chose last (camera.c main_rel 0x90E0
                                   stores it, 0x8D08 starts one-screen races with it); 1 after
                                   progress_reset */
    /* 0x009 */ u8 pad_009;
    /* 0x00A */ u16 interview_flags[MAIN_PILOT_NUM]; /* per pilot: bit n set by the interview module (one
                                                       bit per question; meaning inferred) */
    /* 0x05C */ u8 ending_movie[MAIN_PILOT_NUM]; /* per pilot: 1 after a Master class grand prix was won
                                                    with the pilot (stcoli main_rel 0x2CBAC); the profile
                                                    module tests it (the pilot's ending movie) */
    /* 0x085 */ u8 captions; /* bit 0 (PROGRESS_CAPTIONS_ON): the interview module and the replay
                                memory card screen draw their text boxes; the movie and interview
                                modules toggle it with a button (meaning inferred from those uses) */
    /* 0x086 */ u8 unused_086[0x804 - 0x86]; /* not used by the game */
} GameProgressExtra; /* size = 0x804 */

/* GameProgressExtra.captions */
#define PROGRESS_CAPTIONS_ON 0x01

/* Largest ticket count (GameProgress.tickets). */
#define PROGRESS_TICKETS_MAX 99999

/* The game progress (g_game_progress, 0x5360 bytes). */
typedef struct GameProgress {
    /* 0x0000 */ u64 pilots_unlocked;    /* bit n: pilot / machine n (0 .. MAIN_PILOT_NUM-1) can be used */
    /* 0x0008 */ u64 parts_unlocked[2];  /* custom parts that can be used (see PROGRESS_PART_NUM) */
    /* 0x0018 */ u64 pilots_available;   /* bit n: pilot n is sold in the shop (progress_make_pilot_available) */
    /* 0x0020 */ u64 parts_available[2]; /* custom parts sold in the shop */
    /* 0x0030 */ u8 unused_0030[0x18]; /* not used by the game */
    /* 0x0048 */ u64 pilots_new;   /* bit n: pilot n is shown as new; cleared by progress_unlock_pilot */
    /* 0x0050 */ u64 parts_new[2]; /* custom parts shown as new; cleared by progress_unlock_part */
    /* 0x0060 */ u32 crypt_key;    /* key of the save data encryption, stored in the clear (progress_encrypt) */
    /* 0x0064 */ ProgressStory story[PROGRESS_STORY_DIFFICULTY_NUM];
    /* 0x00F4 */ u32 unk_00F4; /* set to 0 by progress_reset; never read */
    /* 0x00F8 */ ProgressRecord records[PROGRESS_RECORD_NUM];
    /* 0x48F8 */ u32 tickets; /* the shop's currency, at most PROGRESS_TICKETS_MAX (progress_get_tickets) */
    /* 0x48FC */ u8 unused_48FC[4]; /* not used by the game */
    /* 0x4900 */ u32 ax_courses;           /* bit (0x80000000 >> n), n 0..5: AX course n was bought in the
                                              shop and can be selected (n 0 is the last course of the cup,
                                              n 1..5 courses 1..5); bits (0x80000000 >> (16 + n)): the shop
                                              shows AX course n as new */
    /* 0x4904 */ u32 ax_courses_available; /* bit (0x80000000 >> n): AX course n is sold in the shop
                                              (announced after a grand prix, stcoli main_rel 0x2D524) */
    /* 0x4908 */ u8 unused_4908[8]; /* not used by the game */
    /* 0x4910 */ u32 reward_flags; /* two bits per sound item n of the shop (index announced after a grand
                                      prix, stcoli main_rel 0x2D524): bit (1 << 2n) it is sold in the
                                      shop, bit (1 << (2n + 1)) the shop shows it as new */
    /* 0x4914 */ u32 bgm_unlocked; /* bit (1 << n): the cover version of n = 0 Mute City's theme,
                                      1 Big Blue's theme was bought and can be chosen */
    /* 0x4918 */ u8 unused_4918[0x20]; /* not used by the game */
    /* 0x4938 */ u8 staff_ghost_flags[0x1E]; /* one byte per staff ghost (ghost.c main_rel 0xF2060..0xF21B8,
                                                index (a - 1) * 6 + b from main_rel 0x12EF80): bit 0 sold
                                                in the shop, bit 1 seen in the shop (not new), bit 2 bought */
    /* 0x4956 */ u8 pilot_course_flags[0x4B5C - 0x4956]; /* bit array, see progress_set_pilot_course_flag */
    /* 0x4B5C */ GameProgressExtra extra;
} GameProgress; /* size = 0x5360 */

/* g_game_progress (g_game_progress) */
extern GameProgress g_game_progress;

/* g_story_chapter_mask (g_story_chapter_mask, initial value 0xFFFF): bit (0x8000 >> chapter) is tested by
 * the story module; progress_load_from_save sets all bits. (By data layout it lies right before the
 * "main.c" string of main.rel, so it may belong to main.c, unit _prolog.) */
extern u16 g_story_chapter_mask;

s32 progress_differs_from_save(void);
s32 progress_store_to_save(void);
void progress_load_from_save(void);
void progress_reset(void);
s16 progress_count_unlocked_pilots(void);
s32 progress_is_pilot_unlocked(s16 pilot);
s32 progress_is_pilot_new(s16 pilot);
void progress_unlock_pilot(s16 pilot);
void progress_add_non_ax_pilots(void);
void progress_add_ax_pilots(void);
void progress_add_non_ax_garage_parts(void);
void progress_add_ax_garage_parts(void);
s32 progress_is_pilot_available(s16 pilot);
void progress_make_pilot_available(s16 pilot);
void progress_clear_new_pilots(void);
s32 progress_is_part_unlocked(s16 part);
s32 progress_is_part_new(s16 part);
void progress_unlock_part(s16 part);
s32 progress_is_part_available(s16 part);
void progress_make_part_available(s16 part);
void progress_clear_new_parts(void);
s32 progress_is_ax_course_unlocked(u8 course);
s32 progress_is_ax_course_available(u8 course);
void progress_make_ax_course_available(u8 course);
void progress_set_ax_course_mark(u8 course);
void progress_set_first_reward_only(void);
void progress_set_reward(u32 reward);
u8 progress_has_reward(u32 reward);
void progress_set_reward_mark(u32 reward);
u8 progress_is_bgm_unlocked(u32 bgm);
u32 progress_get_tickets(void);
void progress_set_tickets(u32 tickets);
s32 progress_is_story_chapter_unlocked(u8 difficulty, u8 chapter);
void progress_unlock_story_chapter(u8 difficulty, u8 chapter);
s32 progress_is_story_chapter_available(u8 chapter);
void progress_make_story_chapter_available(u8 chapter);
void progress_set_story_chapter_new(u8 chapter);
s32 progress_is_story_chapter_cleared(u8 difficulty, u8 chapter);
void progress_set_story_chapter_cleared(u8 difficulty, u8 chapter);
void progress_set_pilot_course_flag(u8 pilot, u8 difficulty, u8 cup, u8 course);
void progress_unlock_master_class(void);
s32 progress_is_master_class_unlocked(void);
s32 progress_has_master_class_notice(void);
void progress_clear_master_class_notice(void);
void progress_unlock_diamond_cup(void);
s32 progress_is_diamond_cup_unlocked(void);
s32 progress_has_diamond_cup_notice(void);
void progress_clear_diamond_cup_notice(void);
s32 progress_is_ax_cup_available(s32 all_courses);
void progress_set_cup_cleared(u8 difficulty, u8 cup);
s32 progress_is_cup_cleared(u8 difficulty, u8 cup);
void progress_init_record(u32 cup, u32 course, ProgressRecord* record);
void progress_set_camera_mode(s16 mode);
u8 progress_get_camera_mode(void);
void progress_set_interview_flag(s16 pilot, u8 bit);
s32 progress_get_interview_flag(s16 pilot, u8 bit);
s32 progress_get_captions(void);
void progress_toggle_captions(void);
void progress_unlock_ending_movie(s32 pilot);
u8 progress_get_ending_movie(s32 pilot);
s32 progress_is_ending_movie_unlocked(s16 pilot);

/* ------------------------------------------------------------------------------------------------
 * Shop items: what the shop of the customize module sells besides machines and custom parts (story
 * chapters, AX courses, staff ghosts and sound tracks). Each item maps to bits of the game progress;
 * the item's "rank" is its position among the items of its type.
 * --------------------------------------------------------------------------------------------- */

/* ShopItem.type */
#define SHOP_ITEM_STORY 0  /* story chapter <rank> (ProgressStory bits of difficulty 0) */
#define SHOP_ITEM_COURSE 1 /* AX course <rank> (GameProgress.ax_courses ...) */
#define SHOP_ITEM_GHOST 2  /* the staff ghost of course <course> (GameProgress.staff_ghost_flags) */
#define SHOP_ITEM_SOUND 3  /* sound track <rank> (GameProgress.bgm_unlocked, .reward_flags) */
#define SHOP_ITEM_TYPE_NUM 4

/* Number of shop items. */
#define SHOP_ITEM_NUM 44
/* Languages of the item names: English, German, French, Spanish, Italian, Japanese (only English and
 * Japanese are filled in; the others are empty). */
#define SHOP_ITEM_LANG_NUM 6
#define SHOP_ITEM_LANG_JAPANESE 5

/* One shop item (main_rel .rodata 0x6E38). */
typedef struct ShopItem {
    /* 0x0 */ s16 id;     /* the item's index */
    /* 0x2 */ s16 type;   /* SHOP_ITEM_* */
    /* 0x4 */ s16 price;  /* in tickets (customize module) */
    /* 0x6 */ s16 param;  /* course id (SHOP_ITEM_COURSE), venue / background id whose name the item name
                             shows (SHOP_ITEM_SOUND), not used here for SHOP_ITEM_GHOST; -1: none */
    /* 0x8 */ s16 course; /* SHOP_ITEM_GHOST: the course id of the staff ghost; -1: none */
} ShopItem;               /* size = 0xA */

void shop_item_get(s16 index, ShopItem* out);
void shop_item_get_type_name(s16 type, s16 lang, char* out);
char* shop_item_get_name(s16 index, s16 lang, char* out);
s32 shop_item_is_unlocked(s16 index);
s32 shop_item_is_available(s16 index);
void shop_item_unlock(s16 index);
s32 shop_item_is_new(s16 index);
void shop_item_clear_new(s16 index);
void shop_item_clear_all_new(void);

#endif
