/* ranking.h - ranking.c of main.rel (unit "ranking"). The unit holds several parts of the original
 * program in address order:
 *  - the time attack ranking of a course (main_rel 0x1554D0-0x1563E7, file name string "ranking.c"):
 *    a working copy of the course's records of the game progress (GameProgress.records, spline.h)
 *    that the selection screens filter by machine and sort, plus the entry of the race just run;
 *  - a CRC-16 used for the memory card files (0x1563E8);
 *  - the mode / submode functions of the arcade set-up mode MD_ACSETUP (0x1564D0-0x15659B; empty in
 *    the GameCube game: the arcade version's motor, communication, magnetic card, DIMM and calibration
 *    screens);
 *  - the force feedback of the steering wheels during a race (0x15659C-0x1577CF, one WheelFfb per
 *    controller port, built on the effects of dol/steering.h);
 *  - the staff roll of the movie and winning modules (0x1577D0-0x1586A7);
 *  - the code of background 19, Phantom Road (0x1586A8-0x15943F);
 *  - bitmap pools: categories loaded on demand from archives in ARAM (0x159440-0x1598C3);
 *  - the record / ID codes of the time attack records for the ranking web site (0x1598C4-).
 * The original file names of the parts after ranking.c are unknown. */
/* Subsystem document: docs/game/menus.md */
#ifndef FZGX_MAIN_RANKING_H
#define FZGX_MAIN_RANKING_H

#define UNIT_main_rel_ranking

#include "game.h"
#include "main/spline.h"
#include "dol/steering.h"
#include "dol/steer_force.h"

/* ------------------------------------------------------------------------------------------------
 * Time attack ranking
 * --------------------------------------------------------------------------------------------- */

/* Entries of a ranking (= PROGRESS_RECORD_RANK_NUM). */
#define RANKING_ENTRY_NUM PROGRESS_RECORD_RANK_NUM

/* Machine filters of ranking_build: a machine id (0 .. MAIN_PILOT_NUM-1) keeps the entries made with
 * that machine; these two keep the entries of the custom machines (machine id above
 * RANKING_MACHINE_CUSTOM) or every entry. */
#define RANKING_MACHINE_CUSTOM MAIN_PILOT_NUM    /* 0x29 */
#define RANKING_MACHINE_ALL (MAIN_PILOT_NUM + 1) /* 0x2A */

/* Sort orders of ranking_build. ProgressRecordEntry.max_speed is sorted from the largest value, the two
 * times from the smallest; zero values always go last. */
#define RANKING_SORT_TIME 0      /* ProgressRecordEntry.time (every value other than 1 and 2 too) */
#define RANKING_SORT_MAX_SPEED 1 /* ProgressRecordEntry.max_speed, largest first */
#define RANKING_SORT_BEST_LAP 2  /* ProgressRecordEntry.best_lap */

/* Time of the placeholder entries that fill a filtered ranking up to RANKING_ENTRY_NUM: 99'59"999. */
#define RANKING_TIME_NONE PROGRESS_TIME(99, 59, 999)

/* One entry of the ranking work lists: a copy of a ProgressRecordEntry plus the filter flag. The
 * three output buffers of ranking_get_course_records have this type as well (all callers pass 0x38
 * byte buffers). */
typedef struct RankingEntry {
    /* 0x00 */ ProgressRecordEntry record;
    /* 0x20 */ u8 unk_20; /* 0xFF in the placeholder entries; copied along, never set from a record */
    /* 0x21 */ u8 pad_21[0xF];
    /* 0x30 */ u8 shown; /* 1: the entry passes the machine filter of ranking_build */
    /* 0x31 */ u8 pad_31[7];
} RankingEntry; /* size = 0x38 (console; copied as 8-byte words) */

/* g_ranking_list (.bss 0x8EF68, in ranking.c's block at s_ranking_entries + 0x48): the list the ranking tables
 * show - ranking_build puts the sorted course ranking there, the result screens of sel_static_disp.c the
 * race results (dtk split it off ranking.c's block; it is one object). */
extern RankingEntry g_ranking_list[RANKING_ENTRY_NUM];

void ranking_init(void);
void ranking_exit(void);
s32 ranking_load(s32 course);
void ranking_build(u8 machine, u8 sort);
s32 ranking_is_new_record(void);
s32 ranking_get_new_record_rank(void);
void ranking_set_new_record(s32 found);
void ranking_set_new_record_rank(s32 rank);
void ranking_set_new_record_name(const char* name);
ProgressRecordEntry* ranking_get_best_entry(s16 course);
s32 ranking_get_course_records(s16 course, RankingEntry* best, RankingEntry* speed, RankingEntry* lap);

/* ------------------------------------------------------------------------------------------------
 * CRC-16 (reflected polynomial 0x8408, initial value 0xFFFF, result inverted: CRC-16/X-25) of the
 * memory card files.
 * --------------------------------------------------------------------------------------------- */

u16 crc16_calc(const void* data, s32 size);

/* ------------------------------------------------------------------------------------------------
 * Arcade set-up mode (MD_ACSETUP) and its submodes (SMD_ACSETUP_*): the entries of the mode and
 * submode tables of _prolog.c.
 * --------------------------------------------------------------------------------------------- */

/* g_acsetup_magcard_state: cleared by acsetup_magcard_init, otherwise unused (g_acsetup_magcard_state). */
extern u8 g_acsetup_magcard_state;

void acsetup_init(void);
void acsetup_update(void);
void acsetup_draw(void);
void acsetup_exit(void);
void acsetup_motor_init(void);
void acsetup_motor_update(void);
void acsetup_motor_exit(void);
void acsetup_com_init(void);
void acsetup_com_update(void);
void acsetup_com_exit(void);
void acsetup_magcard_init(void);
void acsetup_magcard_update(void);
void acsetup_magcard_exit(void);
void acsetup_dimmclear_init(void);
void acsetup_dimmclear_update(void);
void acsetup_dimmclear_exit(void);
void acsetup_calibration_init(void);
void acsetup_calibration_update(void);
void acsetup_calibration_exit(void);

/* ------------------------------------------------------------------------------------------------
 * Steering wheel force feedback (one WheelFfb per controller port, s_wheel_ffb). _prolog.c opens a
 * channel when it finds a wheel in a port (wheel_ffb_open) and forgets it when the wheel is gone
 * (wheel_ffb_close); during a race game.c passes the state of the player's machine every frame
 * (wheel_ffb_set_input) and runs wheel_ffb_update, which keeps a set of steer effects going.
 * --------------------------------------------------------------------------------------------- */

#define WHEEL_FFB_NUM 4         /* channels (controller ports) */
#define WHEEL_FFB_EFFECT_NUM 10 /* WheelFfb.effect */

/* Slots of WheelFfb.effect. The names describe the effects (the machine states that trigger them, see
 * WheelFfbInput, are not all understood yet). */
#define WHEEL_FFB_SPRING 0    /* centring spring (wheel_ffb_start_spring) */
#define WHEEL_FFB_STEER 1     /* constant force from the machine's side forces (wheel_ffb_update_steer) */
#define WHEEL_FFB_LANDING 2   /* sine, strength from the vertical momentum (wheel_ffb_landing) */
#define WHEEL_FFB_BUMP 3      /* short triangle wave (wheel_ffb_bump) */
#define WHEEL_FFB_ROAD 4      /* endless wave of the road surface (wheel_ffb_update_road) */
#define WHEEL_FFB_SIDE_HIT 5  /* short saw wave pushing to one side (wheel_ffb_side_hit) */
#define WHEEL_FFB_RUMBLE 6    /* endless sine, stronger with the speed (wheel_ffb_update_rumble) */
#define WHEEL_FFB_SHAKE 7     /* the option module's test shake (wheel_ffb_play_shake) */
#define WHEEL_FFB_JOLT_A 8    /* triangle wave (wheel_ffb_jolt_a) */
#define WHEEL_FFB_JOLT_B 9    /* triangle wave (wheel_ffb_jolt_b) */

/* WheelFfb.flags: the effects that were started (and not stopped since). The shake has no bit. */
#define WHEEL_FFB_SPRING_PLAYING 0x001u
#define WHEEL_FFB_STEER_PLAYING 0x002u
#define WHEEL_FFB_LANDING_PLAYING 0x004u
#define WHEEL_FFB_BUMP_PLAYING 0x008u
#define WHEEL_FFB_ROAD_PLAYING 0x010u
#define WHEEL_FFB_SIDE_HIT_PLAYING 0x020u
#define WHEEL_FFB_RUMBLE_PLAYING 0x040u
#define WHEEL_FFB_JOLT_A_PLAYING 0x080u
#define WHEEL_FFB_JOLT_B_PLAYING 0x100u

/* WheelFfbInput.flags (game.c main_rel 0x32A40 sets them from the machine: Car.flags bits unless
 * noted) */
#define WHEEL_FFB_INPUT_ROAD_ALT 0x01u /* CAR_FLAG_HELD: other strength formula of the road wave */
#define WHEEL_FFB_INPUT_JOLT_B 0x02u   /* with NO_INPUT: Car.wreck_frames == 0xEF and not CAR_FLAG2_FALLEN */
#define WHEEL_FFB_INPUT_LANDING 0x04u  /* CAR_FLAG_LANDED (WheelFfbInput.local_momentum_y is only set then) */
#define WHEEL_FFB_INPUT_BUMP 0x08u     /* CAR_FLAG_DASH_START or CAR_FLAG_ACTION_Y */
#define WHEEL_FFB_INPUT_SIDE_HIT 0x10u /* CAR_FLAG_CAR_HIT or CAR_FLAG_WALL_HIT */
#define WHEEL_FFB_INPUT_RUMBLE 0x20u   /* CAR_FLAG3_DIRT (Car.flags3) */
#define WHEEL_FFB_INPUT_JOLT_A 0x40u   /* with NO_INPUT: CAR_FLAG_JUST_FELL */
#define WHEEL_FFB_INPUT_NO_INPUT 0x80u /* CAR_FLAG_NO_INPUT: wheel_ffb_update stops the driving effects
                                          (wheel_ffb_stop_drive_effects) and keeps only the centring spring */

/* The state of the player's machine that game.c (main_rel 0x32A40) builds every frame of a race for
 * the force feedback. */
typedef struct WheelFfbInput {
    /* 0x00 */ f32 mass;               /* Car.mass; 0.0f: no feedback (wheel_ffb_update resets the wheel to the
                                          spring) */
    /* 0x04 */ f32 side_grip_force;    /* Car.side_grip_force: added to the steer force; its sign gives the side
                                          of the side hit */
    /* 0x08 */ f32 angular_momentum_y; /* Car.angular_momentum_y (the pilot leans with it): steer force
                                          -1.9 * angular_momentum_y */
    /* 0x0C */ f32 speed;              /* Car.speed (km/h) */
    /* 0x10 */ f32 throttle_level;     /* Car.throttle_level: strength of the road wave */
    /* 0x14 */ f32 local_momentum_y;   /* Car.local_momentum_y (with WHEEL_FFB_INPUT_LANDING, else 0):
                                          -local_momentum_y / mass sets the landing strength */
    /* 0x18 */ u8 flags;               /* WHEEL_FFB_INPUT_* */
    /* 0x19 */ u8 road_wave;           /* Car.machine % 5: wave form of the road wave (s_wheel_ffb_road_waves) */
    /* 0x1A */ u8 pad_1A[2];
} WheelFfbInput; /* size = 0x1C */

/* The force feedback of one wheel. */
typedef struct WheelFfb {
    /* 0x00 */ u32 flags;      /* WHEEL_FFB_*_PLAYING bits */
    /* 0x04 */ SteerHandle handle; /* the wheel (steer_open), -1: none */
    /* 0x08 */ s32 effect[WHEEL_FFB_EFFECT_NUM]; /* steer effect ids (WHEEL_FFB_SPRING ...), -1: not created */
    /* 0x30 */ u8 rumble_level; /* magnitude of the playing rumble (wheel_ffb_update_rumble) */
    /* 0x31 */ u8 pad_31[3];
    /* 0x34 */ WheelFfbInput input; /* wheel_ffb_set_input */
} WheelFfb; /* size = 0x50 */

void wheel_ffb_init(void);
void wheel_ffb_open(SteerHandle handle, s32 chan);
void wheel_ffb_set_input(s32 chan, const WheelFfbInput* input);
void wheel_ffb_close(s32 chan);
void wheel_ffb_reset(s32 chan);
void wheel_ffb_update(s32 chan);
void wheel_ffb_shake(s32 chan);
void wheel_ffb_start_spring(WheelFfb* ff);
void wheel_ffb_stop_spring(WheelFfb* ff);
void wheel_ffb_stop_effects(WheelFfb* ff);
void wheel_ffb_stop_drive_effects(WheelFfb* ff);
void wheel_ffb_update_steer(WheelFfb* ff);
void wheel_ffb_update_road(WheelFfb* ff);
void wheel_ffb_bump(WheelFfb* ff);
void wheel_ffb_landing(WheelFfb* ff);
void wheel_ffb_side_hit(WheelFfb* ff);
void wheel_ffb_update_rumble(WheelFfb* ff);
void wheel_ffb_play_shake(WheelFfb* ff);
void wheel_ffb_jolt_a(WheelFfb* ff);
void wheel_ffb_jolt_b(WheelFfb* ff);

/* ------------------------------------------------------------------------------------------------
 * Staff roll (the credits of the movie and winning modules; main_rel 0x1577D0-0x1586A7, original
 * file name unknown). The module calls staff_roll_init and adds the two events "StaffRollMain"
 * (staff_roll_main) and the drawing one (staff_roll_disp); the credits are a script of
 * StaffRollLine entries shown in one of two styles:
 *  - STAFF_ROLL_SCROLL: lines scroll up the screen; StaffRollLine.pos is the distance (pixels) from
 *    the previous line;
 *  - STAFF_ROLL_PAGES: blocks of lines fade in and out at fixed places; pos is the frame time the block
 *    appears, length how long it stays; the lines that follow with pos STAFF_ROLL_CONT belong to the
 *    block, their x / y relative to the line before.
 * --------------------------------------------------------------------------------------------- */

#define STAFF_ROLL_SCROLL 0 /* StaffRoll.style */
#define STAFF_ROLL_PAGES 1

/* StaffRollLine.pos */
#define STAFF_ROLL_END (-2)  /* the end of the script; its length is the time the credits end */
#define STAFF_ROLL_CONT (-1) /* STAFF_ROLL_PAGES: one more line of the block */

/* StaffRollLine.kind (the jump tables of staff_roll_draw_*) */
#define STAFF_ROLL_TEXT 0       /* slanted text (vertex function main_rel 0x5233C, slant 5), size / 24 */
#define STAFF_ROLL_TEXT_FONT5 1 /* text in font 5, size / 18 */
#define STAFF_ROLL_TEXT_SLANT3 2 /* slanted text, slant 3, size / 24 */
#define STAFF_ROLL_IMAGE_A 3    /* the part 0,0 120x16 of image BITMAP_ID(1, 0) */
#define STAFF_ROLL_IMAGE_B 4    /* the part 0,18 248x16 of image BITMAP_ID(1, 0) */
#define STAFF_ROLL_IMAGE_LOGO 5 /* image BITMAP_ID(0x87, 0) (the lines have empty text) */
#define STAFF_ROLL_TEXT_SLANT1 6 /* slanted text, slant 1, size / 24, font_print_set_style(2) (the copyright lines);
                                  * STAFF_ROLL_SCROLL prints it with font_printf (no width limit) */

/* One line of a staff roll script. */
typedef struct StaffRollLine {
    /* 0x00 */ s16 pos;    /* see the styles above; STAFF_ROLL_END / STAFF_ROLL_CONT */
    /* 0x02 */ s16 length; /* STAFF_ROLL_PAGES: frames the block stays; STAFF_ROLL_END: the end time */
    /* 0x04 */ s16 x;
    /* 0x06 */ s16 y;      /* STAFF_ROLL_PAGES */
    /* 0x08 */ s32 align;  /* text alignment (font_print_set_align) */
    /* 0x0C */ s16 size_x; /* character size */
    /* 0x0E */ s16 size_y; /* character size; STAFF_ROLL_SCROLL fades lines in / out over it */
    /* 0x10 */ s32 kind;   /* STAFF_ROLL_TEXT ... */
    /* 0x14 */ GXColor color;
    /* 0x18 */ const char* text;
} StaffRollLine; /* size = 0x1C (console) */

/* The state of the staff roll (s_staff_roll; dtk splits off running and finished). */
typedef struct StaffRoll {
    /* 0x00 */ s8 style; /* STAFF_ROLL_SCROLL / STAFF_ROLL_PAGES */
    /* 0x01 */ u8 pad_01[3];
    /* 0x04 */ f32 time;  /* advanced by speed every frame */
    /* 0x08 */ f32 speed;
    /* 0x0C */ const StaffRollLine* script;
    /* 0x10 */ s32 running;  /* (lbl_1_bss_8F578) the events end when it is 0 */
    /* 0x14 */ s32 finished; /* (lbl_1_bss_8F57C) STAFF_ROLL_SCROLL reached the end: time stops, the
                                last screen stays until A is pressed or wait runs out */
    /* 0x18 */ s32 wait;     /* frames left at the end (600); the lines fade out over the last 30 */
    /* 0x1C */ u8 pad_1C[4];
} StaffRoll; /* size = 0x20 */

void staff_roll_init(s8 style, s8 script, f32 speed);
void staff_roll_main(void* arg);
void staff_roll_disp(void* arg);
s32 staff_roll_is_running(void);
s32 staff_roll_is_finished(void);
void staff_roll_stop(void);


/* ------------------------------------------------------------------------------------------------
 * Background 19 (Phantom Road, models bg/bg_rai; entry 19 of background.c's function table,
 * main_rel 0x1586A8-0x15943F, original file name unknown): the scene objects matching its object
 * pattern float through a box around the camera (wrapping at its sides), bounce off each other and
 * spin on lap 2.
 * --------------------------------------------------------------------------------------------- */

typedef struct ColiObject ColiObject;

#define BG_RAI_OBJ_MAX 400     /* BgRaiWork.objs (bg_rai_object_func does not check the bound) */
#define BG_RAI_ACTIVE_START 50 /* objects that move from the start */
#define BG_RAI_GRID_X 20
#define BG_RAI_GRID_Y 20
#define BG_RAI_GRID_Z 40

/* One floating object. */
typedef struct BgRaiObject {
    /* 0x00 */ s32 active; /* moving; cleared when it hits another one, which wakes up the next object */
    /* 0x04 */ s32 timer;  /* frames before it can hit another object (60 when woken up) */
    /* 0x08 */ Vec vel;    /* 8..10 units per frame along one axis, random sign */
    /* 0x14 */ Vec spin;   /* lap 2: sines of the frame counter (periods 300, 600, 900) that turn it */
    /* 0x20 */ Vec unk_20; /* (0, 0, 0), not used */
    /* 0x2C */ s32 cell_x; /* grid cell of the start position (BgRaiWork.grid) */
    /* 0x30 */ s32 cell_y;
    /* 0x34 */ s32 cell_z;
    /* 0x38 */ ColiObject* obj;
} BgRaiObject; /* size = 0x3C (console) */

/* The work block of background 19 (BackgroundWork.work).
 * port: background.c must allocate sizeof(BgRaiWork) (the console size 0x157CC is too small for the
 * native pointers). */
typedef struct BgRaiWork {
    /* 0x00000 */ s32 count; /* objects registered */
    /* 0x00004 */ s32 lap;   /* CarCourse.laps_done + 1 of the first screen's machine with one */
    /* 0x00008 */ s32 next;  /* index of the object woken up by the next hit */
    /* 0x0000C */ s32 grid[BG_RAI_GRID_X][BG_RAI_GRID_Y][BG_RAI_GRID_Z]; /* 1: an object starts in the
                                                                           cell (not read) */
    /* 0x0FA0C */ BgRaiObject objs[BG_RAI_OBJ_MAX];
} BgRaiWork; /* size = 0x157CC (console) */

void bg_rai_load(void);
void bg_rai_init(void);
void bg_rai_pre_update(void);
void bg_rai_update(void);
void bg_rai_free(void);
void bg_rai_draw(void);
void bg_rai_unused_hook(void);
s32 bg_rai_model_func(s32 index, void* item);
s32 bg_rai_object_func(s32 index, void* item);

/* ------------------------------------------------------------------------------------------------
 * Bitmap pools (main_rel 0x159440-0x1598C3, original file name unknown): sets of bitmap categories
 * kept in an archive in ARAM (bmp_cardt.arc, bmp_carname.arc, bmp_stg.arc) of which at most `max`
 * are loaded at a time; bitmap_pool_request (font.c, before a sprite is drawn) loads the category of
 * a sprite, unloading the least recently used one of its pool when the pool is full.
 * --------------------------------------------------------------------------------------------- */

#define BITMAP_POOL_NUM 4      /* s_bitmap_pools; pool 0 is not used (s_bitmap_pool_of_ctgr 0: none) */
#define BITMAP_POOL_RING 16    /* BitmapPool.ring */
#define BITMAP_POOL_CARDT 1    /* bmp_cardt.arc */
#define BITMAP_POOL_CARNAME 2  /* bmp_carname.arc */
#define BITMAP_POOL_STG 3      /* bmp_stg.arc */

typedef struct BitmapPool {
    /* 0x00 */ const char* arc_name;
    /* 0x04 */ const s16* ctgrs; /* the categories in the archive, ended by -1 */
    /* 0x08 */ s16 ring[BITMAP_POOL_RING]; /* loaded categories from head (oldest) to tail; empty when
                                              tail + 1 == head (mod 16) */
    /* 0x28 */ s16 head;
    /* 0x2A */ s16 tail;
    /* 0x2C */ u8 max; /* categories loaded at a time (should be below 16) */
    /* 0x2D */ u8 pad_2D[3];
    /* 0x30 */ s32 default_heap; /* bitmap heap id for bitmap_pool_open */
    /* 0x34 */ s32 heap;         /* bitmap heap id the categories are loaded into */
    /* 0x38 */ s32 permanent;    /* the archive was requested permanent (bitmap_pool_close makes it
                                    temporary again) */
} BitmapPool; /* size = 0x3C (console) */

void bitmap_pool_open(s32 pool, s32 permanent);
void bitmap_pool_open_heap(s32 pool, s32 permanent, s32 heap);
s32 bitmap_pool_request(u32 sprite_id);
void bitmap_pool_close(s32 pool);


/* ------------------------------------------------------------------------------------------------
 * Record codes (main_rel 0x1598C4-, original file name unknown): the codes the sel and pilotpoint
 * modules show for a time attack record, to be entered on the official ranking web site: an ID code
 * of the player (record_code_make_id: the save time, the user name and the console's chip id, digits
 * scrambled with random numbers seeded from its first digits) and the record code of a course record
 * (record_code_make: time, machine, custom parts and machine setting packed with a checksum over all
 * of it, the course and the player's name and ID, then scrambled and written as decimal digits in a
 * mixed order).
 * --------------------------------------------------------------------------------------------- */

#define RECORD_CODE_MACHINE_CUSTOM 41 /* RecordCode.machine of the custom machines and above */

/* The input and the texts of the codes (s_record_code). */
typedef struct RecordCode {
    /* 0x00 */ char name[16];    /* the player's name (two bytes per character; cleared after the end) */
    /* 0x10 */ u64 id;           /* the player's ID code (record_code_make_id) */
    /* 0x18 */ char id_text[25]; /* the ID code, "dddd-dddd-dddd-dddd-dddd" */
    /* 0x31 */ u8 pad_31[3];
    /* 0x34 */ u32 time;         /* the record time in ms (18 bits) */
    /* 0x38 */ u8 ax;            /* non-zero: AX machines get codes of their own (ax_machine_index) */
    /* 0x39 */ u8 machine;       /* machine id, RECORD_CODE_MACHINE_CUSTOM and above: custom machines */
    /* 0x3A */ u8 parts[3];      /* custom machine: part of each of the three part categories */
    /* 0x3D */ u8 course;
    /* 0x3E */ u8 setting;       /* the machine setting (0..100) in ten steps */
    /* 0x3F */ char text[19];    /* the record code (13, 14 or 18 characters) */
    /* 0x52 */ u8 pad_52[6];
} RecordCode; /* size = 0x58 */

void record_code_set(u32 time, u8 machine, u8 part0, u8 part1, u8 part2, u8 setting, u8 course, const char* name,
                     u64 id, u8 ax);
void record_code_make(void);
char* record_code_get_text(void);
u64 record_code_make_id(void);
u8 record_code_get_part0(void);
u8 record_code_get_part1(void);
u8 record_code_get_part2(void);
char* record_code_get_id_text(void);

#endif
