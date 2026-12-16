/* enemy_ctrl.c - the computer driven machines (main.rel 0xC39FC-0xC6F8B) and the race HUD (0xC6F8C-0xD123B, a
 * source file of its own on the console; see enemy_ctrl.h).
 *
 * Every course has four driving lines (enemy_line/line<course>.bin: 512 points each, a lateral offset per
 * point; enemy_ctrl_init turns them into positions on the course surface). A computer machine follows its
 * line (CarCpu.line), boosts, drives into the pit areas when it is low on energy and onto the dash plates it
 * chose at the start of the lap (the course marks), overtakes and attacks the machines around it, and speeds
 * up or slows down depending on where it is against the players' machines (the level parameters). */
/* Subsystem document: docs/game/drivers.md */
/* clang-format off */
#include "game.h"
#include <float.h>
#include "main/enemy_ctrl.h"
#include "main/car.h"
#include "main/_prolog.h"
#include "main/archive.h"
#include "main/game_c.h"
#include "main/load.h"
#include "main/replay.h"
#include "main/stcoli.h"
#include "main/coli.h"
#include "dol/avfile.h"
#include "dol/lcmem.h"
#include "dol/mathutil.h"
#include "dol/mathutil_ext.h"
#include "dol/msl_math.h"
#include "dol/osalloc.h"
#include "dol/util.h"
#include "main/ax_data.h"
#include "main/background.h"
#include "main/bg_win.h"
#include "main/bitmap.h"
#include "main/burner.h"
#include "main/camera.h"
#include "main/effect.h"
#include "main/face.h"
#include "main/font.h"
#include "main/ghost.h"
#include "main/live_camera.h"
#include "main/phys.h"
#include "main/screen_effect.h"
#include "main/sel_static_disp.h"
#include "main/driver.h"
#include "main/relocation.h"
#include "main/ranking.h"
#include "main/prog.h"
#include "dol/main.h"
#include "dol/main_data.h"
/* clang-format on */

/* =============================================================================================
 * The computer driven machines
 * ============================================================================================= */

/* ENEMY_LINE_POINT_NUM, ENEMY_LINE_NUM, ENEMY_LINE_SKIP and EnemyLine: enemy_ctrl.h. */
/* Machines the relation bit masks have room for. */
#define ENEMY_CAR_NUM 30

/* The level parameters (percent; EnemyCtrl.params holds them / 100). */
enum {
    ENEMY_PARAM_ACCEL_MAX,  /* acceleration of the states AVOID, ATTACK and in the air; the upper limit */
    ENEMY_PARAM_ACCEL,      /* acceleration of the rank states */
    ENEMY_PARAM_ACCEL_LEAD, /* acceleration when far ahead of the players (CAR_CPU_STATE_LEADING), at least in
                               CAR_CPU_STATE_OVERTAKE */
    ENEMY_PARAM_MARGIN,     /* scales EnemyPersonality.margin (CarCpu.margin) */
    ENEMY_PARAM_STEER,      /* the steering */
    ENEMY_PARAM_STRAFE,     /* the strafing */
    ENEMY_PARAM_BOOST,      /* how often the machines boost and take the dash plates */
    ENEMY_PARAM_ATTACK,     /* how often the machines attack */
    ENEMY_PARAM_NUM
};

/* A machine's personality (s_enemy_personalities, per machine id). */
typedef struct EnemyPersonality {
    /* 0x0 */ u8 line;       /* the driving line (with ENEMY_PERSONALITY_FIXED_LINE; else shifted by the course) */
    /* 0x1 */ u8 boost;      /* percent: how often it boosts */
    /* 0x2 */ u8 dash;       /* percent: how often it takes the dash plates (course marks) */
    /* 0x3 */ u8 margin;     /* CarCpu.margin = 0.2 * (100 - ENEMY_PARAM_MARGIN * margin) */
    /* 0x4 */ u8 attack;     /* how often it attacks */
    /* 0x5 */ u8 pit_energy; /* below this energy it drives to the pits, above it boosts */
    /* 0x6 */ u8 unused_6;   /* 100 for every machine; not used by the game */
    /* 0x7 */ u8 pad_7;      /* alignment (0 for every machine) */
    /* 0x8 */ u32 flags; /* ENEMY_PERSONALITY_* */
} EnemyPersonality; /* size = 0xC */

/* EnemyPersonality.flags: every machine has exactly one of the four. */
#define ENEMY_PERSONALITY_PLAIN 0x80000000u /* the machines with none of the three below; nothing reads it */
#define ENEMY_PERSONALITY_FIXED_LINE 0x40000000u
#define ENEMY_PERSONALITY_FAST 0x20000000u /* CAR_CPU_FLAG_FAST */
#define ENEMY_PERSONALITY_SLOW 0x10000000u /* CAR_CPU_FLAG_SLOW */

/* A dash plate area of the course (ColiSurfaceArea not of kind COLI_AREA_PIT) with the position of its
 * middle; enemy_ctrl_init makes one per area, the machines draw lots for each at the start of every lap. */
typedef struct EnemyMark {
    /* 0x00 */ s32 area; /* index of the ColiSurfaceArea */
    /* 0x04 */ Vec pos;  /* the middle of the area on the course surface */
    /* 0x10 */ u32 cars; /* 0x80000000 >> machine: the machine drives onto it */
} EnemyMark; /* size = 0x14 */

/* Which machines are near each other (EnemyCtrl.rel, enemy_ctrl_update): per machine bit masks of the other
 * machines (0x80000000 >> machine). */
typedef struct EnemyRelations {
    /* 0x000 */ u32 ahead[ENEMY_CAR_NUM];    /* less than 10 ahead */
    /* 0x078 */ u32 behind[ENEMY_CAR_NUM];   /* less than 10 behind */
    /* 0x0F0 */ u32 side_neg[ENEMY_CAR_NUM]; /* less than 5 aside, on the negative side */
    /* 0x168 */ u32 side_pos[ENEMY_CAR_NUM]; /* less than 5 aside, on the positive side */
    /* 0x1E0 */ u8 branch[ENEMY_CAR_NUM];    /* the course branch of the machine (CarCourse.seg_index) */
    /* 0x1FE */ u8 off_line[ENEMY_CAR_NUM];  /* frames the machine has been on another branch than its line */
} EnemyRelations; /* size = 0x21C */

/* State of the computer machines (enemy_ctrl.c .bss 0x7AC48-0x7AC9F; the code addresses it as one block
 * that also holds g_course_unit_length at 0x40 and g_course_units_per_length at 0x54). The offsets below are
 * those of the structure: from `areas` on, the offsets in the block are 4 more. */
typedef struct EnemyCtrl {
    /* 0x00 */ EnemyMark* marks;
    /* 0x04 */ u16 mark_count;
    /* 0x06 */ u8 pad_06[2]; /* alignment */
    /* 0x08 */ EnemyRelations* rel;
    /* 0x0C */ EnemyLine* lines; /* the driving lines: lateral offsets (1/256 course widths) */
    /* 0x10 */ Vec (*line_pos)[ENEMY_LINE_POINT_NUM]; /* the points of the lines on the course surface */
    /* 0x14 */ u8 unused_14[4];                       /* not used by the game */
    /* 0x18 */ const f32* no_pass; /* the course's no-pass zones (s_enemy_no_pass_zones; NULL: none) */
    /* 0x1C */ u8 level;           /* the level (s_enemy_level_params): 0..3 races, 5..7 story mode */
    /* 0x1D */ u8 course;          /* the course id */
    /* 0x1E */ u8 no_dash;         /* the machines leave the dash plates alone (course 0x21) */
    /* 0x1F */ u8 no_pit;          /* the machines do not drive to the pits (courses 0x19, 0x1B, 0x1C, 0x21) */
    /* 0x20 */ f32 params[ENEMY_PARAM_NUM]; /* the level parameters / 100 */
    /* (block 0x40: g_course_unit_length) */
    /* 0x40 */ ColiSurfaceArea* areas; /* block 0x44: the areas of the course (coli_course_get_areas) */
    /* 0x44 */ u8 active;              /* enemy_ctrl_set_active: the machines are driven */
    /* 0x45 */ u8 players_best_rank;   /* car_get_players_best_rank, every frame */
    /* 0x46 */ u8 players_worst_rank;  /* car_get_players_worst_rank */
    /* 0x48 */ f32 players_best_distance;  /* car_get_players_best_distance */
    /* 0x4C */ f32 players_worst_distance; /* car_get_players_worst_distance (block 0x50) */
    /* (block 0x54: g_course_units_per_length) */
} EnemyCtrl;

/* ---- .data 0x3D138-0x3D28F ----
 * 0x3D138-0x3D19F: a copy of the replay camera event names ("OVERTAKE", "JUMP", ...; see live_camera.c) that
 * a shared header gives every source file including it; nothing here uses it. */

/* 0x3D1A0 (with the lists at .rodata 0x5394-0x57E3): per course id the zones (pairs of distances along the
 * course, from / to, ended by -1, -1) in which the machines neither overtake nor attack. */
static const f32 s_enemy_no_pass_03[] = {1800.0f, 1900.0f, 2800.0f, 3260.0f, 3700.0f, 3800.0f, 4200.0f,
                                         4280.0f, 4700.0f, 5400.0f, 6000.0f, 7980.0f, -1.0f,   -1.0f};
static const f32 s_enemy_no_pass_05[] = {580.0f,   800.0f,   2200.0f,  2900.0f, 4000.0f, 4500.0f,
                                         5800.0f,  6700.0f,  8000.0f,  8700.0f, 13200.0f, 14900.0f,
                                         15200.0f, 15450.0f, -1.0f,    -1.0f};
static const f32 s_enemy_no_pass_07[] = {5700.0f, 6500.0f, 11700.0f, 12300.0f, -1.0f, -1.0f};
static const f32 s_enemy_no_pass_08[] = {5050.0f, 5150.0f, 5800.0f, 5900.0f, -1.0f, -1.0f};
static const f32 s_enemy_no_pass_09[] = {1.0f,    400.0f,  3700.0f,  4900.0f,  6700.0f, 7700.0f, 8200.0f,
                                         8700.0f, 9000.0f, 9300.0f, 16200.0f, 17700.0f, -1.0f,   -1.0f};
static const f32 s_enemy_no_pass_10[] = {1900.0f,  2850.0f,  10600.0f, 11600.0f,
                                         12600.0f, 14400.0f, -1.0f,    -1.0f};
static const f32 s_enemy_no_pass_13[] = {1.0f,     670.0f,   6200.0f,  6500.0f,  7000.0f, 7300.0f, 7800.0f,
                                         8100.0f,  12500.0f, 14200.0f, 14400.0f, 15250.0f, -1.0f,  -1.0f};
static const f32 s_enemy_no_pass_14[] = {1500.0f, 1900.0f, 2800.0f, 3300.0f, 5200.0f,
                                         5550.0f, 6700.0f, 6800.0f, -1.0f,   -1.0f};
static const f32 s_enemy_no_pass_15[] = {50.0f, 500.0f, 15900.0f, 17200.0f, -1.0f, -1.0f};
static const f32 s_enemy_no_pass_16[] = {3600.0f, 3900.0f, -1.0f, -1.0f};
static const f32 s_enemy_no_pass_17[] = {13220.0f, 13630.0f, -1.0f, -1.0f};
static const f32 s_enemy_no_pass_21[] = {440.0f,   810.0f,   1720.0f,  2170.0f,  3090.0f,  6770.0f,
                                         8900.0f,  10800.0f, 11890.0f, 12470.0f, 16560.0f, 16800.0f,
                                         17600.0f, 18400.0f, -1.0f,    -1.0f};
static const f32 s_enemy_no_pass_24[] = {175.0f,   430.0f,   5200.0f,  5400.0f,  10100.0f, 10300.0f, 12830.0f,
                                         15000.0f, 16400.0f, 16600.0f, 20300.0f, 20500.0f, -1.0f,    -1.0f};
static const f32 s_enemy_no_pass_25[] = {
    530.0f,  821.0f,  2300.0f,  2500.0f,  3290.0f,  3500.0f,  5210.0f,  5450.0f,  5210.0f,  5550.0f,  5900.0f,
    6130.0f, 6630.0f, 6860.0f,  7710.0f,  7870.0f,  8120.0f,  8400.0f,  8660.0f,  8850.0f,  9640.0f,  9830.0f,
    10240.0f, 10430.0f, 10840.0f, 11030.0f, 12600.0f, 14000.0f, 15200.0f, 15830.0f, -1.0f, -1.0f};
static const f32 s_enemy_no_pass_26[] = {1500.0f, 1700.0f, -1.0f, -1.0f};
static const f32 s_enemy_no_pass_27[] = {320.0f,   1980.0f,  2200.0f,  3170.0f,  3960.0f, 4140.0f, 4540.0f,
                                         5580.0f,  6740.0f,  6900.0f,  7390.0f,  8570.0f, 11350.0f, 12360.0f,
                                         14450.0f, 15280.0f, 17950.0f, 18130.0f, -1.0f,   -1.0f};
static const f32 s_enemy_no_pass_28[] = {4100.0f,  4270.0f,  5100.0f,  5200.0f,  5800.0f,  6000.0f,  6850.0f,
                                         6950.0f,  8300.0f,  8490.0f,  8900.0f,  9000.0f,  9300.0f,  9400.0f,
                                         10450.0f, 10580.0f, 10990.0f, 11120.0f, 11790.0f, 11890.0f, -1.0f, -1.0f};
static const f32 s_enemy_no_pass_29[] = {930.0f,   1200.0f,  3600.0f,  6600.0f,  8200.0f, 9300.0f,
                                         11700.0f, 12000.0f, 19050.0f, 20100.0f, -1.0f,   -1.0f};
static const f32 s_enemy_no_pass_32[] = {200.0f, 500.0f, 7000.0f, 7200.0f, -1.0f, -1.0f};
static const f32 s_enemy_no_pass_33[] = {0.01f,    50.0f,    7500.0f,  8000.0f,  8900.0f, 9600.0f,
                                         13900.0f, 14100.0f, 14600.0f, 15000.0f, -1.0f,   -1.0f};
static const f32 s_enemy_no_pass_34[] = {1200.0f,  1850.0f,  3500.0f,  4000.0f,  6400.0f,  7120.0f,
                                         7700.0f,  8100.0f,  9400.0f,  10560.0f, 12100.0f, 12500.0f,
                                         12900.0f, 13600.0f, 15000.0f, 15300.0f, -1.0f,    -1.0f};
static const f32 s_enemy_no_pass_35[] = {4400.0f,  4700.0f,  7300.0f,  7700.0f,  8400.0f,  8500.0f,
                                         8400.0f,  8500.0f,  12100.0f, 12600.0f, 14500.0f, 15500.0f,
                                         17600.0f, 18100.0f, 20800.0f, 21100.0f, -1.0f,    -1.0f};

#define ENEMY_COURSE_NUM 36
static const f32* const s_enemy_no_pass_zones[ENEMY_COURSE_NUM] = {
    NULL,               NULL,               NULL,               s_enemy_no_pass_03, NULL,
    s_enemy_no_pass_05, NULL,               s_enemy_no_pass_07, s_enemy_no_pass_08, s_enemy_no_pass_09,
    s_enemy_no_pass_10, NULL,               NULL,               s_enemy_no_pass_13, s_enemy_no_pass_14,
    s_enemy_no_pass_15, s_enemy_no_pass_16, s_enemy_no_pass_17, NULL,               NULL,
    NULL,               s_enemy_no_pass_21, NULL,               NULL,               s_enemy_no_pass_24,
    s_enemy_no_pass_25, s_enemy_no_pass_26, s_enemy_no_pass_27, s_enemy_no_pass_28, s_enemy_no_pass_29,
    NULL,               NULL,               s_enemy_no_pass_32, s_enemy_no_pass_33, s_enemy_no_pass_34,
    s_enemy_no_pass_35,
};

/* 0x3D230: the seed of this file's random numbers (enemy_ctrl_reset takes it from the replay code: replays
 * repeat the machines' decisions). */
static u32 s_enemy_rand_seed = 1;

/* 0x3D234-0x3D26B: the strings of this file; 0x3D26C: the jump table of enemy_control_main's acceleration
 * switch. 0x3D288: five bytes {9, 10, 11, 12, 13} nothing references. */

/* ---- .rodata 0x5168-0x5393 ---- */

/* 0x5168: the level parameters (ENEMY_PARAM_*, percent) per level (EnemyCtrl.level; 4 is not used). */
static const u8 s_enemy_level_params[8][ENEMY_PARAM_NUM] = {
    {98, 85, 45, 70, 100, 100, 10, 0},    {100, 90, 50, 80, 110, 110, 20, 5},
    {102, 94, 60, 90, 125, 125, 35, 20},  {103, 96, 70, 100, 135, 135, 55, 30},
    {100, 100, 100, 100, 100, 100, 100, 100}, {102, 95, 50, 80, 130, 130, 30, 10},
    {105, 100, 65, 90, 140, 140, 40, 20}, {108, 102, 75, 100, 150, 150, 50, 40},
};

/* 0x51A8: the personality of each machine id (custom machines use 0..3). */
#define ENEMY_PERSONALITY_NUM 41
#define EP_N ENEMY_PERSONALITY_PLAIN
#define EP_L ENEMY_PERSONALITY_FIXED_LINE
#define EP_F ENEMY_PERSONALITY_FAST
#define EP_S ENEMY_PERSONALITY_SLOW
static const EnemyPersonality s_enemy_personalities[ENEMY_PERSONALITY_NUM] = {
    {2, 75, 70, 75, 0, 25, 100, 0, EP_N},  {1, 80, 90, 75, 0, 30, 100, 0, EP_N},  {2, 70, 100, 80, 0, 30, 100, 0, EP_N},
    {3, 80, 95, 85, 20, 25, 100, 0, EP_N}, {0, 85, 90, 90, 80, 25, 100, 0, EP_F}, {1, 100, 85, 95, 80, 10, 100, 0, EP_N},
    {0, 100, 100, 100, 0, 25, 100, 0, EP_L}, {3, 70, 90, 95, 0, 30, 100, 0, EP_N}, {2, 90, 90, 95, 0, 20, 100, 0, EP_F},
    {3, 75, 85, 80, 0, 30, 100, 0, EP_N},  {1, 80, 80, 70, 0, 30, 100, 0, EP_N},  {3, 90, 95, 75, 0, 30, 100, 0, EP_N},
    {1, 70, 100, 80, 0, 25, 100, 0, EP_N}, {2, 80, 95, 85, 0, 30, 100, 0, EP_N},  {1, 75, 90, 90, 20, 35, 100, 0, EP_N},
    {0, 100, 85, 95, 0, 30, 100, 0, EP_N}, {2, 90, 100, 90, 0, 30, 100, 0, EP_N}, {3, 75, 80, 95, 0, 30, 100, 0, EP_S},
    {0, 80, 80, 90, 0, 25, 100, 0, EP_N},  {2, 75, 85, 80, 0, 30, 100, 0, EP_N},  {0, 90, 95, 75, 0, 30, 100, 0, EP_N},
    {3, 100, 100, 70, 0, 20, 100, 0, EP_N}, {2, 70, 80, 80, 0, 30, 100, 0, EP_N}, {0, 80, 95, 85, 50, 30, 100, 0, EP_N},
    {1, 75, 90, 90, 80, 30, 100, 0, EP_N}, {1, 90, 85, 95, 0, 30, 100, 0, EP_N},  {2, 80, 80, 90, 0, 30, 100, 0, EP_N},
    {2, 70, 80, 95, 0, 30, 100, 0, EP_N},  {3, 80, 80, 90, 0, 30, 100, 0, EP_N},  {0, 80, 70, 95, 80, 15, 100, 0, EP_L},
    {0, 100, 100, 80, 80, 15, 100, 0, EP_L}, {0, 100, 100, 90, 80, 20, 100, 0, EP_N}, {1, 70, 100, 80, 0, 30, 100, 0, EP_N},
    {0, 80, 85, 85, 0, 30, 100, 0, EP_N},  {3, 75, 90, 90, 0, 30, 100, 0, EP_N},  {0, 100, 95, 95, 0, 30, 100, 0, EP_N},
    {1, 80, 80, 90, 0, 30, 100, 0, EP_N},  {1, 70, 90, 95, 0, 30, 100, 0, EP_N},  {3, 80, 80, 90, 0, 30, 100, 0, EP_N},
    {0, 75, 85, 80, 0, 30, 100, 0, EP_N},  {2, 95, 100, 95, 0, 30, 100, 0, EP_N},
};
#undef EP_N
#undef EP_L
#undef EP_F
#undef EP_S

/* ---- .bss 0x7AC48-0x7AC9F ---- */
static EnemyCtrl s_enemy_ctrl;
/* 0x7AC88 */ f32 g_course_unit_length;
/* 0x7AC9C */ f32 g_course_units_per_length;

/* port: the reads of enemy_control_main past the end of the driving lines. The original indexes
 * lines[line][point] and line_pos[line][point] with point = (s32)(distance * g_course_units_per_length)
 * unchecked (main_rel 0xC5DBC-0xC5DF4, 0xC5EC0-0xC5ED4): in the last fraction of a lap (distance * 512 /
 * course length rounding down to 512, e.g. Dragon Slope, race frame 11936 of the parity sweep's
 * practice_dragon_slope) point 512 of the last line is the first byte or Vec after its block, the header of the
 * next heap cell. On the console that header holds console addresses and a size (measured in the original's code on
 * Dragon Slope: bytes 0x81 0x45 0xC9 0x00 after `lines`, the words 0x8145CA80 0x814568E0 0x00000180 after
 * `line_pos`); the port's header holds host pointers, which change from run to run (address space layout
 * randomization), so the race differed in some runs. These two give what the console read there on Dragon Slope:
 * the byte 0x81, which is not ENEMY_LINE_SKIP, and a point whose coordinates are floats of at most about 4e-38,
 * which mathutil_mtxA_rigid_inv_tf_point's subtraction from the machine's position absorbs exactly as it absorbs the
 * origin. The byte is the top byte of the console address of the heap cell allocated after line_pos (the header's
 * `prev` link, osalloc.h): 0x81 for a cell at 0x81000000 or above, as measured; a cell below 0x81000000 would give
 * 0x80 = ENEMY_LINE_SKIP (the console would skip back to point 511), no such cell 0x00. Only Dragon Slope was
 * measured (docs/PROBLEMS.md P-301: the other courses' heap layouts are an open question of the out-of-bounds read
 * audit). (Lines 0-2 read the next line's first point there, as on the console.) */
static inline s8 enemy_line_offset(s32 line, s32 point) {
    if (line * ENEMY_LINE_POINT_NUM + point >= ENEMY_LINE_NUM * ENEMY_LINE_POINT_NUM) {
        return (s8)0x81; /* the console on Dragon Slope: the top byte of the next heap cell's link (0x8145C900) */
    }
    return s_enemy_ctrl.lines[line][point];
}
/* The point `point` of driving line `line` on the course surface (enemy_control_main); past the end of the lines a
 * zero point (see above). */
static inline const Vec* enemy_line_point(s32 line, s32 point) {
    static const Vec s_past_the_end = {0.0f, 0.0f, 0.0f};

    if (line * ENEMY_LINE_POINT_NUM + point >= ENEMY_LINE_NUM * ENEMY_LINE_POINT_NUM) {
        return &s_past_the_end;
    }
    return &s_enemy_ctrl.line_pos[line][point];
}

/* The random numbers of this file (the C library's rand(), inlined with this file's own seed). */
static inline s32 enemy_rand(void) {
    s_enemy_rand_seed = s_enemy_rand_seed * 1103515245u + 12345u;
    return (s32)((s_enemy_rand_seed >> 16) & 0x7FFF);
}

/* a % b of the console's divw / mullw / subf sequence: a division by zero leaves `a` (the quotient is 0 or -1
 * on the console). */
static inline s32 enemy_rem(s32 a, s32 b) {
    PORT_NOTE("divw by zero: the console's quotient is 0 / -1, the remainder `a`");
    return (b != 0) ? a % b : a;
}

/* Whether `dist` lies outside every no-pass zone of the course (inlined on the console). */
static inline BOOL enemy_outside_no_pass_zones(f32 dist) {
    const f32* zone = s_enemy_ctrl.no_pass;

    if (zone == NULL) {
        return TRUE;
    }
    do {
        if (dist > zone[0] && dist < zone[1]) {
            return FALSE;
        }
        zone += 2;
    } while (zone[0] > 0.0);
    return TRUE;
}

/* The machine draws lots for each course mark (dash plate): it drives onto it with the probability
 * ENEMY_PARAM_BOOST * EnemyPersonality.dash (inlined twice on the console). */
static inline void enemy_car_draw_marks(Car* car, const EnemyPersonality* pers) {
    EnemyMark* mark = s_enemy_ctrl.marks;
    u32 limit = (u32)(32767.0f * s_enemy_ctrl.params[ENEMY_PARAM_BOOST] * (0.01 * pers->dash));
    u32 i;

    for (i = 0; i < s_enemy_ctrl.mark_count; i++) {
        if (limit < (u32)enemy_rand()) {
            mark->cars &= ~(0x80000000u >> car->index);
        } else {
            mark->cars |= 0x80000000u >> car->index;
        }
        mark++;
    }
}

/* The seed of the random numbers (the replay code stores it). */
/* @orig main_rel 0x000C39FC */
u32 enemy_get_rand_seed(void) { return s_enemy_rand_seed; }

/* port: development helper of the state log (docs/TESTING.md): the seed comes from
 * OSGetTick (enemy_ctrl_reset, replay_get_tick), whose value differs between two programs. Not in the original. */
void enemy_set_rand_seed(u32 seed) { s_enemy_rand_seed = seed; }

/* Sets up the machines' control for the race: the driving lines of the course (enemy_line/line<course>.bin; on
 * a development system first from the host's file system; four straight lines when there is no file), their
 * positions on the course surface, the level and its parameters, the course marks (dash plate areas); then
 * enemy_ctrl_reset. */
/* @orig main_rel 0x000C3A0C */
void enemy_ctrl_init(Car* cars) {
    char path[32];
    LoadFile file;
    FILE* fp;
    ColiWork* work;
    ColiSurfaceArea* area;
    s32 loaded;
    s32 node;
    s32 point;
    s32 line;
    u32 count;
    u32 i;
    u32 n;
    f32 t;
    f32 u;
    s32 seg;
    u8 branch;

    loaded = 0;
    s_enemy_ctrl.rel = alloc_malloc(g_main_heap, sizeof(EnemyRelations), "enemy_ctrl.c", 663);
    s_enemy_ctrl.lines = alloc_malloc(g_main_heap, sizeof(s8[ENEMY_LINE_NUM][ENEMY_LINE_POINT_NUM]), "enemy_ctrl.c",
                                      664);
    s_enemy_ctrl.line_pos =
        alloc_malloc(g_main_heap, sizeof(Vec[ENEMY_LINE_NUM][ENEMY_LINE_POINT_NUM]), "enemy_ctrl.c", 665);
    sprintf(path, "line%02d.bin", game_get_course());
    /* port: the console only finds such a file on a development system (host file system) */
    fp = fopen(path, "rb");
    if (fp != NULL) {
        fread(s_enemy_ctrl.lines, sizeof(s8[ENEMY_LINE_NUM][ENEMY_LINE_POINT_NUM]), 1, fp);
        fflush(fp);
        fclose(fp);
        loaded = 1;
    }
    if (loaded == 0) {
        avfile_change_dir("enemy_line");
        if (load_open(path, &file)) {
            load_read(&file, s_enemy_ctrl.lines, sizeof(s8[ENEMY_LINE_NUM][ENEMY_LINE_POINT_NUM]), 0);
            load_close(&file);
        } else {
            /* no file: straight lines at -75, -25, 25 and 75 / 256 of the width */
            s8* p = s_enemy_ctrl.lines[0];
            s32 value = -75;

            for (i = 0; i < ENEMY_LINE_NUM; i++) {
                s32 j;

                for (j = 0; j < ENEMY_LINE_POINT_NUM; j++) {
                    *p++ = (s8)value;
                }
                value += 50;
            }
        }
        avfile_change_dir("..");
    }

    work = coli_get_work();
    node = 0;
    for (point = 0; point < ENEMY_LINE_POINT_NUM; point++) {
        node = coli_track_find_node_at_dist(&t, node, (f32)point * g_course_unit_length);
        coli_track_search_node(node, NULL, t);
        for (line = 0; line < ENEMY_LINE_NUM; line++) {
            if (work->seg_count == 1) {
                seg = 0;
            } else {
                seg = line % (work->seg_count - 1) + 1;
            }
            coli_seg_get_surface_pos(&work->segs[seg], &s_enemy_ctrl.line_pos[line][point],
                                     (f32)(s_enemy_ctrl.lines[line][point] * (1.0 / 256.0)));
        }
    }

    s_enemy_ctrl.areas = coli_course_get_areas();
    if (g_game_mode == MD_STORY) {
        if (g_race_setup.race_class < RACE_SETUP_CLASS_STORY_NORMAL ||
            g_race_setup.race_class > RACE_SETUP_CLASS_STORY_VERY_HARD) {
            g_race_setup.race_class = RACE_SETUP_CLASS_STORY_NORMAL;
        }
        s_enemy_ctrl.level = (u8)g_race_setup.race_class;
    } else {
        if (g_race_setup.race_class < RACE_SETUP_CLASS_NOVICE || g_race_setup.race_class > RACE_SETUP_CLASS_MASTER) {
            g_race_setup.race_class = RACE_SETUP_CLASS_STANDARD;
        }
        s_enemy_ctrl.level = (u8)g_race_setup.race_class;
        if (g_game_mode == MD_TITLE) {
            s_enemy_ctrl.level = 2;
        }
    }
    for (i = 0; i < ENEMY_PARAM_NUM; i++) {
        s_enemy_ctrl.params[i] = (f32)(0.01 * s_enemy_level_params[s_enemy_ctrl.level][i]);
    }

    s_enemy_ctrl.course = game_get_course();
    if (s_enemy_ctrl.course <= 0x23) {
        s_enemy_ctrl.no_pass = s_enemy_no_pass_zones[s_enemy_ctrl.course];
    } else {
        s_enemy_ctrl.no_pass = NULL;
    }
    s_enemy_ctrl.no_dash = 0;
    s_enemy_ctrl.no_pit = 0;
    switch (s_enemy_ctrl.course) {
    case 0x21:
        s_enemy_ctrl.no_dash = 1;
        /* fallthrough */
    case 0x19:
    case 0x1B:
    case 0x1C:
        s_enemy_ctrl.no_pit = 1;
        break;
    }

    /* one mark per area that is not a pit */
    count = 0;
    for (area = s_enemy_ctrl.areas; area->dist_to > -1.0; area++) {
        if (area->kind != COLI_AREA_PIT) {
            count++;
        }
    }
    s_enemy_ctrl.mark_count = (u16)count;
    if (count != 0) {
        s_enemy_ctrl.marks = alloc_malloc(g_main_heap, count * sizeof(EnemyMark), "enemy_ctrl.c", 873);
        i = 0;
        n = 0;
        for (area = s_enemy_ctrl.areas; area->dist_to > -1.0; area++, i++) {
            if (area->kind == COLI_AREA_PIT) {
                continue;
            }
            if (area->lateral_from > area->lateral_to) {
                /* wraps around a round course */
                u = (f32)(0.5 * (area->lateral_from + (f32)(1.0 + area->lateral_to)));
                if (u > 0.5) {
                    u = (f32)(u - 1.0);
                }
            } else {
                u = (f32)(0.5 * (area->lateral_from + area->lateral_to));
            }
            branch = area->branch;
            node = coli_track_find_node_at_dist(&t, 0, area->dist_from);
            coli_track_search_node(node, NULL, t);
            work = coli_get_work();
            if (branch == 0 && work->seg_count > 1) {
                branch = 1;
            }
            coli_seg_get_surface_pos(&work->segs[branch], &s_enemy_ctrl.marks[n].pos, u);
            s_enemy_ctrl.marks[n].area = (s32)i;
            s_enemy_ctrl.marks[n].cars = 0;
            n++;
        }
    }
    enemy_ctrl_reset(cars);
}

/* Resets the machines' control (car.c cars_cpu_reset): the random seed (from the replay code), the relations,
 * every computer machine's line (its personality's, shifted by the course unless it is fixed) and on courses 1
 * and 0x10 at levels 2 and 3 faster level parameters. */
/* @orig main_rel 0x000C40A0 */
void enemy_ctrl_reset(Car* cars) {
    Car* car = cars;
    const EnemyPersonality* pers;
    CarCpu* cpu;
    const u8* level;
    s32 shift;
    u32 n;
    u32 i;

    s_enemy_rand_seed = replay_get_tick();
    lcmem_fill(s_enemy_ctrl.rel, 0, sizeof(EnemyRelations));
    if (g_game_mode == MD_STORY) {
        return;
    }
    n = (u32)(s32)(s8)car_get_num();
    shift = s_enemy_ctrl.course % 4;
    for (i = 0; i < n; i++) {
        if (car->flags & CAR_FLAG_CPU) {
            cpu = car->cpu;
            pers = &s_enemy_personalities[cpu->personality];
            if (pers->flags & ENEMY_PERSONALITY_FIXED_LINE) {
                cpu->line = pers->line;
            } else {
                cpu->line = (u8)((shift + pers->line) & 3);
            }
        }
        car++;
    }
    switch (s_enemy_ctrl.course) {
    case 1:
        if (s_enemy_ctrl.level == 2 || s_enemy_ctrl.level == 3) {
            level = s_enemy_level_params[s_enemy_ctrl.level];
            s_enemy_ctrl.params[ENEMY_PARAM_BOOST] = (f32)(1.2 * (0.01 * level[ENEMY_PARAM_BOOST]));
            s_enemy_ctrl.params[ENEMY_PARAM_ACCEL_MAX] = (f32)(1.1 * (0.01 * level[ENEMY_PARAM_ACCEL_MAX]));
            s_enemy_ctrl.params[ENEMY_PARAM_ACCEL] = (f32)(1.05 * (0.01 * level[ENEMY_PARAM_ACCEL]));
            s_enemy_ctrl.params[ENEMY_PARAM_ACCEL_LEAD] = (f32)(1.025 * (0.01 * level[ENEMY_PARAM_ACCEL_LEAD]));
        }
        break;
    case 0x10:
        if (s_enemy_ctrl.level == 2 || s_enemy_ctrl.level == 3) {
            level = s_enemy_level_params[s_enemy_ctrl.level];
            s_enemy_ctrl.params[ENEMY_PARAM_BOOST] = (f32)(1.1 * (0.01 * level[ENEMY_PARAM_BOOST]));
        }
        break;
    }
}

/* Event of game.c ("arg": the machines): which machines are near each other (EnemyCtrl.rel), the timers of
 * the computer machines and their line on branching courses (a machine on another branch than its line
 * takes that branch's line after 60 frames, in the air or when it is hit), the players' best and worst
 * ranks and distances. Debug: with the debug keys, A on controller 2 writes the lines to the host's file
 * system. */
/* @orig main_rel 0x000C42F4 */
void enemy_ctrl_update(void* arg) {
    char path[32];
    Car* car = arg;
    Car* other;
    CarCpu* cpu;
    CarCourse* course;
    EnemyRelations* rel;
    FILE* fp;
    f32 dist;
    f32 lat;
    u32 bit_a;
    u32 n;
    u32 a;
    u32 b;

    if (!s_enemy_ctrl.active) {
        return;
    }
    if (game_is_race_over_dup() != 0) {
        return;
    }
    n = (u32)(s32)(s8)car_get_num();
    mem_set_fast(s_enemy_ctrl.rel, 0, sizeof(u32[4][ENEMY_CAR_NUM]));
    for (a = 0; a < n; a++) {
        s_enemy_ctrl.rel->branch[a] = (u8)car_get_course((s32)a)->seg_index;
        bit_a = 0x80000000u >> a;
        for (b = a + 1; b < n; b++) {
            dist = car_pair_get_distance(a, b);
            lat = car_pair_get_lateral(a, b);
            if (fabsf(dist) < 10.0) {
                rel = s_enemy_ctrl.rel;
                if (dist < 0.0) {
                    rel->behind[a] |= 0x80000000u >> b;
                    rel->ahead[b] |= bit_a;
                } else {
                    rel->behind[b] |= bit_a;
                    rel->ahead[a] |= 0x80000000u >> b;
                }
            }
            if (fabsf(lat) < 5.0) {
                rel = s_enemy_ctrl.rel;
                if (lat < 0.0f) {
                    rel->side_neg[a] |= 0x80000000u >> b;
                    rel->side_pos[b] |= bit_a;
                } else {
                    rel->side_neg[b] |= bit_a;
                    rel->side_pos[a] |= 0x80000000u >> b;
                }
            }
        }
    }

    for (a = 0; a < n; a++, car++) {
        if (!(car->flags & CAR_FLAG_CPU)) {
            continue;
        }
        cpu = car->cpu;
        if (cpu->flags & CAR_CPU_FLAG_KEEP_LINE) {
            cpu->keep_line_timer--;
            if (cpu->keep_line_timer == 0 || (cpu->keep_line_timer < 120 && enemy_rand() < 0x111)) {
                cpu->flags &= ~CAR_CPU_FLAG_KEEP_LINE;
                cpu->keep_line_timer = 0;
            }
        }
        if (cpu->start_timer != 0) {
            cpu->start_timer--;
        }
        course = car_get_course((s32)a);
        if (cpu->request_line != 0xFF) {
            s_enemy_ctrl.rel->off_line[a] = 0;
            cpu->flags &= ~CAR_CPU_FLAG_OFF_LINE;
            if (cpu->saved_line == 0xFF) {
                cpu->saved_line = cpu->line;
            }
            cpu->line = cpu->request_line;
            cpu->request_line = 0xFF;
        } else if (course->seg_count > 1 && course->seg_index != cpu->line % (course->seg_count - 1) + 1) {
            /* on another branch than the line */
            other = car_get((s32)a);
            s_enemy_ctrl.rel->off_line[a]++;
            cpu->flags |= CAR_CPU_FLAG_OFF_LINE;
            if (s_enemy_ctrl.rel->off_line[a] > 60 || (other->flags & CAR_FLAG_AIRBORNE) ||
                (other->flags & CAR_FLAG_WALL_HIT)) {
                s_enemy_ctrl.rel->off_line[a] = 0;
                cpu->flags &= ~CAR_CPU_FLAG_OFF_LINE;
                if (cpu->saved_line == 0xFF) {
                    cpu->saved_line = cpu->line;
                } else if (cpu->saved_line == course->seg_index - 1) {
                    cpu->saved_line = 0xFF;
                }
                cpu->line = (u8)(course->seg_index - 1);
            }
        } else if (!(cpu->flags & CAR_CPU_FLAG_TO_PIT)) {
            s_enemy_ctrl.rel->off_line[a] = 0;
            cpu->flags &= ~CAR_CPU_FLAG_OFF_LINE;
            if (cpu->saved_line != 0xFF && course->seg_count == 1) {
                cpu->line = cpu->saved_line;
                cpu->saved_line = 0xFF;
            }
        }
    }

    s_enemy_ctrl.players_best_rank = car_get_players_best_rank();
    s_enemy_ctrl.players_worst_rank = car_get_players_worst_rank();
    s_enemy_ctrl.players_best_distance = car_get_players_best_distance();
    s_enemy_ctrl.players_worst_distance = car_get_players_worst_distance();
    if (car_get_debug_keys() && (g_pad_buttons[1].pressed & PAD_BUTTON_A)) {
        sprintf(path, "line%02d.bin", s_enemy_ctrl.course);
        /* port: the console writes to the host's file system (development systems) */
        fp = fopen(path, "wb");
        if (fp != NULL) {
            fwrite(s_enemy_ctrl.lines, sizeof(s8[ENEMY_LINE_NUM][ENEMY_LINE_POINT_NUM]), 1, fp);
            fflush(fp);
            fclose(fp);
        }
    }
}

/* Frees what enemy_ctrl_init allocated. */
/* @orig main_rel 0x000C47B4 */
void enemy_ctrl_free(void) {
    if (s_enemy_ctrl.marks != NULL) {
        alloc_free(g_main_heap, s_enemy_ctrl.marks, "enemy_ctrl.c", 1199);
    }
    alloc_free(g_main_heap, s_enemy_ctrl.line_pos, "enemy_ctrl.c", 1200);
    alloc_free(g_main_heap, s_enemy_ctrl.lines, "enemy_ctrl.c", 1201);
    alloc_free(g_main_heap, s_enemy_ctrl.rel, "enemy_ctrl.c", 1202);
    s_enemy_ctrl.marks = NULL;
    s_enemy_ctrl.line_pos = NULL;
    s_enemy_ctrl.lines = NULL;
    s_enemy_ctrl.rel = NULL;
}

/* A machine becomes a computer machine (car.c cars_create, car_hand_to_cpu). */
/* @orig main_rel 0x000C487C */
void enemy_car_init(Car* car) { enemy_car_reset(car); }

/* Resets a computer machine's driving state (CarCpu, keeping its heap) from its personality and its machine
 * parameters. */
/* @orig main_rel 0x000C489C */
void enemy_car_reset(Car* car) {
    CarCpu* cpu = car->cpu;
    s32 heap = cpu->heap;
    const EnemyPersonality* pers;
    f32 margin;

    lcmem_fill(cpu, 0, sizeof(CarCpu));
    cpu->heap = heap;
    if (car->machine >= ENEMY_PERSONALITY_NUM) {
        cpu->personality = (u8)(car->machine % 4);
    } else {
        cpu->personality = (u8)car->machine;
    }
    if (car->cpu_takeover == 0) {
        cpu->flags |= CAR_CPU_FLAG_START;
    } else {
        car->cpu_takeover = 0;
    }
    cpu->state = CAR_CPU_STATE_RACING;
    cpu->target_car = CAR_CPU_NO_CAR;
    cpu->start_delay = 0xFF;
    pers = &s_enemy_personalities[cpu->personality];
    cpu->margin = (f32)(0.2 * (100.0 - s_enemy_ctrl.params[ENEMY_PARAM_MARGIN] * pers->margin));
    margin = cpu->margin;
    cpu->margin = (f32)((margin < 0.0) ? 0.0 : ((margin > 20.0) ? 20.0 : margin));
    if (car->drift_factor > 1.0) {
        cpu->flags |= CAR_CPU_FLAG_SCRAPE_OK;
    }
    if (car->drift_factor > 1.6) {
        cpu->flags |= CAR_CPU_FLAG_ALWAYS_BRAKE;
    }
    if (car->strafe_thrust_angle < 21.0) {
        cpu->flags |= CAR_CPU_FLAG_SLOW_STEER;
    }
    if (car->boost_strength > 15.0) {
        cpu->flags |= CAR_CPU_FLAG_BOOSTER;
    }
    if (s_enemy_personalities[cpu->personality].flags & ENEMY_PERSONALITY_FAST) {
        cpu->flags |= CAR_CPU_FLAG_FAST;
    } else {
        cpu->flags &= ~CAR_CPU_FLAG_FAST;
    }
    if (s_enemy_personalities[cpu->personality].flags & ENEMY_PERSONALITY_SLOW) {
        cpu->flags |= CAR_CPU_FLAG_SLOW;
    } else {
        cpu->flags &= ~CAR_CPU_FLAG_SLOW;
    }
    cpu->area = 0xFF;
    cpu->area_kind = 0xFF;
    cpu->line = s_enemy_personalities[cpu->personality].line;
    cpu->saved_line = 0xFF;
    cpu->request_line = 0xFF;
}

/* The cross-sections on which the course surface goes all the way round (the lateral position wraps). */
#define ENEMY_SEG_WRAPS (COLI_SEG_FLAG_STADIUM | COLI_SEG_FLAG_ROUND_CLOSED)
/* Car flags of a machine that is being hit (car_set_glow_color flashes it). */
#define ENEMY_CAR_HIT_FLAGS 0x03800000u

/* The event "EnemyControlMain" of a computer machine (`arg`: the Car; car.c cars_create): its controls for
 * the frame (CarCpu; enemy_car_apply_input hands them to the machine). Waits for the start; the scripted
 * drivers take over with CAR_CPU_FLAG_SCRIPT_DRIVE / FOLLOW. Otherwise picks the state (rank states, avoid,
 * recover, overtake, attack), the lateral position to drive to (the line ahead, a pit or dash plate area,
 * beside the overtaken machine), the boosts, then steers and strafes towards it. */
/* @orig main_rel 0x000C4ABC */
void enemy_control_main(void* arg) {
    Car* car = arg;
    CarCpu* cpu;
    CarCourse* course;
    const EnemyPersonality* pers;
    ColiSurfaceArea* area;
    MathutilScratch* ms;
    Vec cur;  /* the line point at the machine (machine space) */
    Vec look; /* the point the machine heads for (machine space) */
    Vec next;
    Vec prev;
    Vec axis;
    f32 t;
    f32 width;
    f32 inv_width;
    f32 ahead;
    f32 target_lat;
    f32 pair_lat;
    f32 side;
    f32 off_abs;
    f32 boost;
    f32 lo;
    f32 soft;
    f32 hard;
    s32 done;
    s16 angle;
    s16 angle_abs;
    s16 dir;

    target_lat = 0.0f;
    done = 0;
    pair_lat = target_lat;
    if (!s_enemy_ctrl.active) {
        return;
    }
    if (game_is_race_over_dup() != 0) {
        return;
    }
    cpu = car->cpu;
    if (cpu == NULL) {
        return;
    }

    /* the start: wait a random time after the signal, draw lots for the course marks */
    if ((cpu->flags & CAR_CPU_FLAG_START) && (car->flags & CAR_FLAG_HELD)) {
        if (cpu->start_delay == 0xFF) {
            cpu->start_delay = (u8)((enemy_rand() * 120) / 32767);
            enemy_car_draw_marks(car, &s_enemy_personalities[car->cpu->personality]);
        }
        if (cpu->start_delay != 0) {
            cpu->accel = 0.0f;
            if (g_game_settings.flags & GAME_SETTINGS_FLAG_RACE_RUNNING) {
                cpu->start_delay--;
            }
        } else {
            cpu->accel = 1.0f;
        }
        return;
    }
    if (cpu->flags & CAR_CPU_FLAG_SCRIPT_DRIVE) {
        cpu_script_drive(car);
        return;
    }
    if (cpu->flags & CAR_CPU_FLAG_SCRIPT_FOLLOW) {
        cpu_script_follow(car);
        return;
    }

    /* matrix A: the machine's frame */
    mathutil_mtxA_sq_from_mtx(car->orientation);
    ms = mathutil_scratch();
    ms->mtxa[0][3] = car->pos.x;
    ms->mtxa[1][3] = car->pos.y;
    ms->mtxa[2][3] = car->pos.z;
    course = car_get_course(car->index);
    width = course->surface_width;
    inv_width = 1.0f / width;
    cpu->prev_lateral = cpu->lateral;
    cpu->lateral = course->lateral * inv_width;
    cpu->node = coli_track_find_node_at_dist(&t, cpu->node, course->lap_distance);
    if (car->flags & CAR_FLAG_NEW_LAP) {
        enemy_car_draw_marks(car, &s_enemy_personalities[cpu->personality]);
    }

    angle = (s16)course->angle;
    if (angle > 0) {
        dir = 1;
    } else {
        dir = (s16)(angle >> 31);
    }
    if ((course->seg_flags & ENEMY_SEG_WRAPS) && fabs(cpu->lateral) > 0.25) {
        dir = (s16)(dir * -1);
    }
    angle_abs = (s16)((angle < 0) ? -angle : angle);

    switch (cpu->state) {
    case CAR_CPU_STATE_RECOVER:
        cpu->state_timer--;
        if (car->flags & CAR_FLAG_WALL_HIT) {
            cpu->state_timer = 4;
            if (cpu->hit_count < 10) {
                cpu->hit_count++;
            }
        }
        if (cpu->state_timer == 0) {
            cpu->flags |= CAR_CPU_FLAG_RANK_RESET;
            cpu->state = CAR_CPU_STATE_RACING;
            cpu->hit_count = 0;
        }
        break;
    case CAR_CPU_STATE_AVOID:
        if (angle_abs < 0x3000 && cpu->avoid_timer == 0) {
            f32 lat = cpu->lateral;

            cpu->target_lateral = (f32)((lat < -0.42) ? -0.42 : ((lat > 0.42) ? 0.42 : lat));
            cpu->avoid_timer = 120;
        }
        if (cpu->avoid_timer != 0) {
            cpu->avoid_timer--;
            if (cpu->avoid_timer == 0) {
                cpu->state = CAR_CPU_STATE_RACING;
            }
        }
        break;
    case CAR_CPU_STATE_OVERTAKE:
    case CAR_CPU_STATE_ATTACK:
        if (!enemy_outside_no_pass_zones(course->lap_distance)) {
            cpu->state_timer = 0;
            cpu->flags |= CAR_CPU_FLAG_RANK_RESET;
            cpu->state = CAR_CPU_STATE_RACING;
            cpu->target_car = CAR_CPU_NO_CAR;
        } else {
            cpu->state_timer--;
            if (cpu->state_timer == 0) {
                cpu->flags |= CAR_CPU_FLAG_RANK_RESET;
                cpu->state = CAR_CPU_STATE_RACING;
                cpu->target_car = CAR_CPU_NO_CAR;
            }
        }
        break;
    }

    if (cpu->state >= CAR_CPU_STATE_OVERTAKE || cpu->state < CAR_CPU_STATE_AVOID) {
        if (car->flags & CAR_FLAG_WALL_HIT) {
            /* hit */
            if ((cpu->flags & CAR_CPU_FLAG_AREA) && cpu->area_kind != COLI_AREA_PIT) {
                cpu->flags &= ~CAR_CPU_FLAG_AREA;
                cpu->area = 0xFF;
                cpu->area_kind = 0xFF;
            }
            cpu->state_timer = 4;
            cpu->hit_count = 1;
            cpu->state = CAR_CPU_STATE_RECOVER;
            cpu->state_delay = 0;
        } else {
            if (angle_abs > 0x3800 && !(cpu->flags & CAR_CPU_FLAG_OFF_LINE)) {
                /* turned away from the course */
                cpu->target_lateral = (cpu->lateral < 0.0) ? 0.4f : -0.4f;
                cpu->state = CAR_CPU_STATE_AVOID;
                cpu->state_delay = 0;
            }
            if (cpu->state != CAR_CPU_STATE_ATTACK && !(cpu->flags & CAR_CPU_FLAG_AREA) &&
                !(car->flags & CAR_FLAG_AIRBORNE) && enemy_outside_no_pass_zones(course->lap_distance)) {
                /* the nearest machine on the same branch to overtake (ahead within 4 aside and slower) or to
                 * attack (ahead or behind within 10 aside; by lot) */
                EnemyRelations* rel;
                f32 best_dist = 100000.0f;
                f32 best_lat = 0.0f;
                f32 dist;
                f32 lat;
                u32 target = CAR_CPU_NO_CAR;
                u32 kind = 0;
                u32 k;
                u32 n = (u32)(s32)(s8)car_get_num();
                u32 i;

                for (i = 0; i < n; i++) {
                    k = 0;
                    if ((u32)car->index == i) {
                        continue;
                    }
                    if (cpu->target_car == i && cpu->state_timer != 0) {
                        continue;
                    }
                    if (s_enemy_ctrl.rel->branch[car->index] != s_enemy_ctrl.rel->branch[i]) {
                        continue;
                    }
                    dist = car_pair_get_distance((u32)car->index, i);
                    if (fabs(best_dist) < fabs(dist)) {
                        continue;
                    }
                    lat = car_pair_get_lateral((u32)car->index, i);
                    rel = s_enemy_ctrl.rel;
                    if ((rel->ahead[car->index] & (0x80000000u >> i)) && fabs(lat) < 4.0 &&
                        car->speed > car_get_speed((s32)i)) {
                        k = 1;
                    }
                    rel = s_enemy_ctrl.rel;
                    if (((rel->ahead[car->index] & (0x80000000u >> i)) ||
                         (rel->behind[car->index] & (0x80000000u >> i))) &&
                        fabs(lat) < 10.0) {
                        s32 r = enemy_rand();

                        if ((32767.0f * (s_enemy_ctrl.params[ENEMY_PARAM_ATTACK] *
                                         s_enemy_personalities[cpu->personality].attack)) /
                                6000.0f >
                            (f32)r) {
                            k = 2;
                        }
                    }
                    if (k != 0) {
                        best_dist = dist;
                        target = i;
                        best_lat = lat;
                        kind = k;
                    }
                }
                if (target != CAR_CPU_NO_CAR && !(cpu->flags & CAR_CPU_FLAG_NO_OVERTAKE)) {
                    f32 tl;

                    cpu->state_delay = 0;
                    cpu->state_timer = 60;
                    if (kind == 1) {
                        cpu->state = CAR_CPU_STATE_OVERTAKE;
                    } else {
                        cpu->state = CAR_CPU_STATE_ATTACK;
                    }
                    cpu->target_car = (u8)target;
                    tl = car_get_course((s32)target)->lateral;
                    target_lat = (f32)((fabs(tl) < 1e-05) ? 1e-05 : tl);
                    pair_lat = (f32)((fabs(best_lat) < 1e-05) ? 1e-05 : best_lat);
                }
            }
        }
    }

    /* the rank states: against the players' machines (changes wait 60 frames) */
    if (cpu->state < CAR_CPU_STATE_AVOID) {
        u8 rank = course->rank;
        u8 state;

        if (s_enemy_ctrl.players_best_rank >= rank) {
            state = CAR_CPU_STATE_LEADING;
        } else if (s_enemy_ctrl.players_worst_rank > rank) {
            state = CAR_CPU_STATE_RACING;
        } else {
            state = CAR_CPU_STATE_CHASING;
        }
        if (cpu->flags & CAR_CPU_FLAG_RANK_RESET) {
            cpu->flags &= ~CAR_CPU_FLAG_RANK_RESET;
            cpu->state = state;
            cpu->state_delay = 0;
        } else if (state != cpu->state) {
            if (cpu->state_delay == 0) {
                cpu->next_state = state;
                cpu->state_delay = 60;
            } else {
                cpu->state_delay--;
                if (cpu->state_delay == 0) {
                    cpu->state = cpu->next_state;
                }
            }
        } else {
            cpu->state_delay = 0;
        }
    }

    /* the lateral position to drive to */
    if (cpu->flags & CAR_CPU_FLAG_START) {
        done = 1;
        cpu->target_lateral = cpu->lateral;
        cpu->flags &= ~CAR_CPU_FLAG_START;
        cpu->keep_line_timer = 180;
        cpu->start_timer = 0xFF;
        cpu->flags |= CAR_CPU_FLAG_KEEP_LINE;
    }
    if (!done && cpu->state == CAR_CPU_STATE_AVOID) {
        done = 1;
    }
    if (!done && cpu->state == CAR_CPU_STATE_ATTACK) {
        done = 1;
        cpu->target_lateral = inv_width * car_get_course(cpu->target_car)->lateral;
    }
    if (!done && 0.0 != target_lat) {
        /* beside the machine to overtake */
        f32 off = 0.0f;
        s32 ok = 0;

        if (fabs(pair_lat) > 2.0) {
            off = (f32)(5.0 * (f32)((pair_lat < 0.0) ? 1.0 : -1.0) + target_lat);
            if (fabs(off) < 0.5 * width - 5.0) {
                ok = 1;
            }
        }
        if (ok == 0) {
            off = (f32)((f32)((target_lat < 0.0) ? -1.0 : 1.0) * (fabs(target_lat) - 5.0));
        }
        done = 1;
        cpu->target_lateral = off * inv_width;
    }
    if (!done && (cpu->flags & CAR_CPU_FLAG_KEEP_LINE)) {
        done = 1;
    }
    if (cpu->area_delay != 0) {
        cpu->area_delay--;
    }
    if (!done && cpu->area_delay == 0) {
        f32 best;
        f64 edge;
        f64 wrap_lim;
        u32 i;

        pers = &s_enemy_personalities[cpu->personality];
        if (car->energy < (f32)pers->pit_energy && !(cpu->flags & CAR_CPU_FLAG_NO_PIT) && !s_enemy_ctrl.no_pit &&
            !(cpu->flags & (CAR_CPU_FLAG_AREA | CAR_CPU_FLAG_TO_PIT))) {
            /* low on energy: a pit area ahead */
            for (area = s_enemy_ctrl.areas; area->dist_to > -1.0; area++) {
                if (area->kind != COLI_AREA_PIT) {
                    continue;
                }
                if (area->dist_to < course->lap_distance) {
                    continue;
                }
                if (area->branch == enemy_rem(cpu->line, course->seg_count - 1) + 1) {
                    cpu->flags |= CAR_CPU_FLAG_TO_PIT;
                    continue;
                }
                if (course->seg_count <= 1) {
                    cpu->request_line = (u8)(area->branch - 1);
                    cpu->flags |= CAR_CPU_FLAG_TO_PIT;
                    break;
                }
            }
        }
        if (car->energy > 95.0 && (cpu->flags & CAR_CPU_FLAG_TO_PIT)) {
            cpu->flags &= ~CAR_CPU_FLAG_TO_PIT;
        }

        /* the course areas ahead: a pit or a dash plate the machine drew */
        best = cpu->target_lateral;
        edge = 0.5 - 10.0 * inv_width;
        wrap_lim = 0.4 * width;
        i = 0;
        for (area = s_enemy_ctrl.areas; area->dist_to > -1.0; area++, i++) {
            if (cpu->area == i) {
                continue;
            }
            if (course->seg_index != 0 && area->branch != course->seg_index) {
                continue;
            }
            if ((cpu->flags & CAR_CPU_FLAG_SPIN) && area->kind != COLI_AREA_PIT) {
                continue;
            }
            if (area->dist_from - 150.0 > course->lap_distance) {
                continue;
            }
            if (area->kind == COLI_AREA_PIT && !(cpu->flags & CAR_CPU_FLAG_NO_PIT)) {
                f32 lat;

                if (s_enemy_ctrl.no_pit) {
                    continue;
                }
                if (area->dist_to < course->lap_distance) {
                    continue;
                }
                if (car->energy > 95.0) {
                    continue;
                }
                if ((course->seg_flags & COLI_SEG_FLAG_STADIUM) && fabs(cpu->lateral) > 0.25) {
                    continue;
                }
                lat = cpu->lateral;
                if (lat > area->lateral_from && lat < area->lateral_to) {
                    t = lat;
                } else {
                    f32 a_lo;
                    f32 a_hi;

                    if (!(course->seg_flags & ENEMY_SEG_WRAPS)) {
                        f32 m = (f32)edge;

                        a_lo = area->lateral_from;
                        if (a_lo < -m) {
                            a_lo = -m;
                        } else if (a_lo > m) {
                            a_lo = m;
                        }
                        a_hi = area->lateral_to;
                        a_hi = (a_hi < -m) ? -m : ((a_hi > m) ? m : a_hi);
                    } else {
                        a_lo = area->lateral_from;
                        a_hi = area->lateral_to;
                    }
                    if (lat < a_lo) {
                        a_hi = (f32)(a_lo + 0.5 * (a_hi - a_lo));
                    }
                    if (lat > a_hi) {
                        a_lo = (f32)(a_lo + 0.5 * (a_hi - a_lo));
                    }
                    t = a_lo + (a_hi - a_lo) * ((f32)enemy_rand() / 32767.0f);
                }
                if (cpu->flags & CAR_CPU_FLAG_AREA) {
                    if (cpu->area_kind == COLI_AREA_DASH || fabs(cpu->lateral - t) < fabs(cpu->lateral - best)) {
                        best = t;
                        cpu->area = (u8)i;
                        cpu->area_kind = area->kind;
                    }
                    continue;
                }
            } else if (area->kind == COLI_AREA_DASH) {
                EnemyMark* mark;
                u32 cars;
                s32 a;
                u32 k;
                s16 idx;

                if (cpu->area_kind == COLI_AREA_PIT) {
                    continue;
                }
                if (s_enemy_ctrl.no_dash) {
                    continue;
                }
                if (area->dist_from < course->lap_distance) {
                    continue;
                }
                if (car->flags & CAR_FLAG_AIRBORNE) {
                    continue;
                }
                idx = -1;
                mark = s_enemy_ctrl.marks;
                for (k = 0; k < s_enemy_ctrl.mark_count; k++, mark++) {
                    if (i == (u32)mark->area) {
                        idx = (s16)k;
                        break;
                    }
                }
                if (idx == -1) {
                    cars = 0;
                } else {
                    cars = s_enemy_ctrl.marks[idx].cars;
                }
                if (!(cars & (0x80000000u >> car->index))) {
                    continue;
                }
                t = (f32)(width * (0.5 * (area->lateral_from + area->lateral_to)));
                if (course->seg_flags & ENEMY_SEG_WRAPS) {
                    f32 alt;

                    if (t < 0.0) {
                        alt = t + width;
                    } else {
                        alt = t - width;
                    }
                    t = t - course->lateral;
                    alt = alt - course->lateral;
                    if (!(fabs(t) < fabs(alt))) {
                        t = alt;
                    }
                    if (fabs(t) > wrap_lim) {
                        continue;
                    }
                } else {
                    t = t - course->lateral;
                }
                a = mathutil_atan2(t, area->dist_to - course->lap_distance);
                if (((a < 0) ? -a : a) > 0x1000) {
                    continue;
                }
                t = (f32)(0.5 * (area->lateral_to + area->lateral_from));
                if (cpu->flags & CAR_CPU_FLAG_AREA) {
                    if (cpu->area_kind == COLI_AREA_PIT) {
                        continue;
                    }
                    if (fabs(cpu->lateral - t) < fabs(cpu->lateral - best)) {
                        cpu->area = (u8)i;
                        best = t;
                        cpu->area_kind = area->kind;
                    }
                    continue;
                }
            } else {
                continue;
            }
            /* the first area chosen */
            best = t;
            cpu->area = (u8)i;
            cpu->area_kind = area->kind;
            cpu->flags |= CAR_CPU_FLAG_AREA;
            if (area->kind == COLI_AREA_PIT) {
                cpu->flags &= ~CAR_CPU_FLAG_TO_PIT;
            }
            if (cpu->state == CAR_CPU_STATE_OVERTAKE || cpu->state == CAR_CPU_STATE_ATTACK) {
                cpu->state_timer = 0;
                cpu->state = CAR_CPU_STATE_RACING;
                cpu->target_car = CAR_CPU_NO_CAR;
            }
        }
        if (cpu->state != CAR_CPU_STATE_OVERTAKE) {
            cpu->target_lateral = best;
        }
    }
    if (!done && cpu->state == CAR_CPU_STATE_OVERTAKE) {
        done = 1;
    }
    if (!done && (cpu->flags & CAR_CPU_FLAG_AREA) && cpu->area_kind == COLI_AREA_PIT) {
        /* keeps to the pit area while it is ahead on this branch and the energy is not full */
        done = 1;
        area = &s_enemy_ctrl.areas[cpu->area];
        if ((course->seg_index != 0 && area->branch != course->seg_index) || car->energy > 99.0 ||
            area->dist_to < course->lap_distance ||
            ((course->seg_flags & COLI_SEG_FLAG_STADIUM) && fabs(cpu->lateral) > 0.25)) {
            cpu->flags &= ~CAR_CPU_FLAG_AREA;
            done = 0;
            cpu->area = 0xFF;
            cpu->area_kind = 0xFF;
        }
    }

    if (!done) {
        /* head for a point ahead: the dash plate's mark or the line */
        s32 use_line = 1;

        if ((cpu->flags & CAR_CPU_FLAG_AREA) && cpu->area_kind == COLI_AREA_DASH) {
            EnemyMark* mark = s_enemy_ctrl.marks;
            s16 idx = -1;
            u32 k;

            for (k = 0; k < s_enemy_ctrl.mark_count; k++, mark++) {
                if (cpu->area == (u32)mark->area) {
                    idx = (s16)k;
                    break;
                }
            }
            area = &s_enemy_ctrl.areas[cpu->area];
            if (!(course->seg_flags & ENEMY_SEG_WRAPS) && fabs(cpu->lateral) > fabs(cpu->prev_lateral) &&
                fabs(cpu->lateral) > 0.4 && !(car->flags & CAR_FLAG_AIRBORNE)) {
                /* drifting outwards: give up */
                cpu->flags &= ~CAR_CPU_FLAG_AREA;
                cpu->area = 0xFF;
                cpu->area_kind = 0xFF;
                cpu->area_delay = 5;
            } else if ((course->seg_index != 0 && area->branch != course->seg_index) ||
                       area->dist_from < course->lap_distance) {
                cpu->flags &= ~CAR_CPU_FLAG_AREA;
                cpu->area = 0xFF;
                cpu->area_kind = 0xFF;
            } else {
                mathutil_mtxA_rigid_inv_tf_point(&car->pos, &cur);
                mathutil_mtxA_rigid_inv_tf_point(&s_enemy_ctrl.marks[idx].pos, &look);
                use_line = 0;
            }
        }
        if (use_line) {
            /* the line: the points around the machine and a few points ahead (skipping the ones marked
             * ENEMY_LINE_SKIP), interpolated by the machine's position between the points */
            f32 dist = course->lap_distance;
            s8* row = s_enemy_ctrl.lines[cpu->line];
            s32 skipped = 0;
            s32 p = (s32)(dist * g_course_units_per_length);
            s32 nx;
            s32 nx2;
            s32 pv;
            s32 k;
            f32 frac;

            while (enemy_line_offset(cpu->line, p) == ENEMY_LINE_SKIP) { /* (port: row[p], past the end above) */
                skipped++;
                if (--p < 0) {
                    p += ENEMY_LINE_POINT_NUM;
                }
            }
            frac = g_course_units_per_length * (dist - g_course_unit_length * (f32)(p + skipped));
            nx = p;
            do {
                if (++nx >= ENEMY_LINE_POINT_NUM) {
                    nx -= ENEMY_LINE_POINT_NUM;
                }
            } while (row[nx] == ENEMY_LINE_SKIP);
            nx2 = 0;
            for (k = 1; k < 30; k++) {
                s32 q = k + nx;

                if (q >= ENEMY_LINE_POINT_NUM) {
                    q -= ENEMY_LINE_POINT_NUM;
                }
                if (s_enemy_ctrl.lines[cpu->line][q] != ENEMY_LINE_SKIP) {
                    nx2 = q;
                    break;
                }
            }
            if (k > 2) {
                frac = 0.0f;
            }
            pv = nx2;
            do {
                if (--pv < 0) {
                    pv += ENEMY_LINE_POINT_NUM;
                }
            } while (row[pv] == ENEMY_LINE_SKIP);
            mathutil_mtxA_rigid_inv_tf_point(enemy_line_point(cpu->line, p), &cur); /* (port: past the end above) */
            mathutil_mtxA_rigid_inv_tf_point(&s_enemy_ctrl.line_pos[cpu->line][nx], &next);
            mathutil_mtxA_rigid_inv_tf_point(&s_enemy_ctrl.line_pos[cpu->line][pv], &prev);
            mathutil_mtxA_rigid_inv_tf_point(&s_enemy_ctrl.line_pos[cpu->line][nx2], &look);
            cur.x = (f32)(cur.x * (1.0 - frac) + next.x * frac);
            cur.y = (f32)(cur.y * (1.0 - frac) + next.y * frac);
            cur.z = (f32)(cur.z * (1.0 - frac) + next.z * frac);
            look.x = (f32)(prev.x * (1.0 - frac) + look.x * frac);
            look.y = (f32)(prev.y * (1.0 - frac) + look.y * frac);
            look.z = (f32)(prev.z * (1.0 - frac) + look.z * frac);
        }
        side = (f32)((look.x > 0.0) ? 1.0 : ((look.x < 0.0) ? -1.0 : 0.0));
        off_abs = fabsf(look.x);
        {
            f32 dy = cur.y - look.y;
            f32 dz = cur.z - look.z;

            angle = (s16)-mathutil_atan2(cur.x - look.x, mathutil_sqrt(fmaf(dz, dz, dy * dy)));
        }
        if (angle > 0) {
            dir = 1;
        } else {
            dir = (s16)(angle >> 31);
        }
        angle_abs = (s16)((angle < 0) ? -angle : angle);
        cpu->target_lateral = cpu->lateral + look.x * inv_width;
        ahead = -look.z;
    } else {
        /* towards target_lateral */
        f32 tw = cpu->target_lateral * width;
        f32 off = tw - course->lateral;

        if (course->seg_flags & ENEMY_SEG_WRAPS) {
            f32 off_a = tw - (course->lateral + width);
            f32 off_b = tw - (course->lateral - width);

            if (fabsf(off) > fabsf(off_a)) {
                off = off_a;
            }
            if (fabsf(off) > fabsf(off_b)) {
                off = off_b;
            }
        }
        side = (f32)((off > 0.0) ? 1.0 : ((off < 0.0) ? -1.0 : 0.0));
        off_abs = fabsf(off);
        ahead = 0.0f;
    }

    /* boosting: more often behind, at low speed and the further the next pit area is */
    if (cpu->state == CAR_CPU_STATE_RECOVER || (cpu->state == CAR_CPU_STATE_AVOID && cpu->avoid_timer == 0) ||
        (cpu->state == CAR_CPU_STATE_ATTACK && car_pair_get_distance((u32)car->index, cpu->target_car) < 0.0) ||
        cpu->start_timer != 0 || (cpu->flags & CAR_CPU_FLAG_NO_BOOST)) {
        boost = 0.0f;
    } else {
        f32 gap = 1e7f;
        f32 first_from = 0.0f;
        s32 none = 1;
        s32 first = 1;

        for (area = s_enemy_ctrl.areas; area->dist_to > -1.0; area++) {
            u8 branch;

            if (area->kind != COLI_AREA_PIT) {
                continue;
            }
            branch = area->branch;
            if (branch != 0 && course->seg_index != 0 && branch != course->seg_index) {
                continue;
            }
            if (first) {
                first_from = area->dist_from;
                first = 0;
            }
            if (area->dist_to < course->lap_distance) {
                continue;
            }
            if (area->dist_from < course->lap_distance && area->dist_to > course->lap_distance &&
                (branch == 0 || branch == course->seg_index)) {
                gap = 0.0f;
                none = 0;
                break;
            }
            if (area->dist_from - course->lap_distance < gap) {
                gap = area->dist_from - course->lap_distance;
                none = 0;
            }
        }
        if (none) {
            if (course->laps_done == g_game_settings.laps - 1 && s_enemy_ctrl.level > 1 && s_enemy_ctrl.level < 5) {
                gap = g_coli_course->length[0] - course->lap_distance;
            } else if (first == 0) {
                gap = g_coli_course->length[0] + first_from - course->lap_distance;
            } else {
                gap = 10000.0f;
            }
        }
        if (s_enemy_ctrl.level == 0) {
            gap = (f32)((gap > 3000.0) ? gap : 3000.0);
        } else if (s_enemy_ctrl.level == 1) {
            gap = (f32)((gap > 1000.0) ? gap : 1000.0);
        } else if (s_enemy_ctrl.level == 2) {
            gap = (f32)((gap > 500.0) ? gap : 500.0);
        }
        boost = (f32)(s_enemy_personalities[cpu->personality].boost / 100.0);
        if (gap > 0.0) {
            boost = (f32)(boost * ((car->energy / 20.0f) / (gap / 5.555555555555555)));
        }
        switch (cpu->state) {
        case CAR_CPU_STATE_LEADING:
            boost = (f32)(boost * 0.8);
            /* fallthrough */
        case CAR_CPU_STATE_RACING:
            boost = (f32)(boost * 0.8);
            /* fallthrough */
        case CAR_CPU_STATE_CHASING:
        case CAR_CPU_STATE_OVERTAKE:
        case CAR_CPU_STATE_ATTACK:
            if (car->speed < 200.0) {
                boost = (f32)(boost * 2.0);
            } else if (car->speed < 400.0) {
                boost = (f32)(boost * 1.5);
            } else if (car->speed < 800.0) {
                boost = (f32)(boost * 1.25);
            }
            boost *= s_enemy_ctrl.params[ENEMY_PARAM_BOOST];
            if (cpu->flags & CAR_CPU_FLAG_BOOSTER) {
                boost = (f32)(boost * 1.5);
            }
            break;
        }
    }

    if (cpu->state == CAR_CPU_STATE_AVOID && cpu->avoid_timer == 0) {
        cpu->brake = 1.0f;
    } else {
        cpu->brake = 0.0f;
    }

    /* the acceleration */
    switch (cpu->state) {
    case CAR_CPU_STATE_LEADING: {
        f32 lead = (f32)((course->distance - s_enemy_ctrl.players_best_distance) - 50.0);

        lead = (f32)((lead < 0.0) ? 0.0 : ((lead > 300.0) ? 300.0 : lead));
        if (s_enemy_ctrl.players_best_rank == course->rank) {
            cpu->accel = 1.0f;
        } else {
            cpu->accel = (f32)(s_enemy_ctrl.params[ENEMY_PARAM_ACCEL] +
                               (lead / 300.0) *
                                   (s_enemy_ctrl.params[ENEMY_PARAM_ACCEL_LEAD] - s_enemy_ctrl.params[ENEMY_PARAM_ACCEL]));
        }
        break;
    }
    case CAR_CPU_STATE_CHASING: {
        f32 lag = (f32)((s_enemy_ctrl.players_worst_distance - course->distance) - 50.0);

        lag = (f32)((lag < 0.0) ? 0.0 : ((lag > 300.0) ? 300.0 : lag));
        cpu->accel = (f32)(s_enemy_ctrl.params[ENEMY_PARAM_ACCEL] +
                           (lag / 300.0) *
                               (s_enemy_ctrl.params[ENEMY_PARAM_ACCEL_MAX] - s_enemy_ctrl.params[ENEMY_PARAM_ACCEL]));
        break;
    }
    case CAR_CPU_STATE_RECOVER:
        cpu->accel = 0.5f;
        break;
    case CAR_CPU_STATE_AVOID:
        if (angle_abs < 0x4000) {
            cpu->accel = s_enemy_ctrl.params[ENEMY_PARAM_ACCEL_MAX];
        } else {
            cpu->accel = 0.0f;
        }
        break;
    case CAR_CPU_STATE_OVERTAKE:
        if (cpu->accel < s_enemy_ctrl.params[ENEMY_PARAM_ACCEL_LEAD]) {
            cpu->accel = s_enemy_ctrl.params[ENEMY_PARAM_ACCEL_LEAD];
        }
        break;
    case CAR_CPU_STATE_ATTACK:
        if (car_pair_get_distance((u32)car->index, cpu->target_car) > 0.0f) {
            cpu->accel = s_enemy_ctrl.params[ENEMY_PARAM_ACCEL_MAX];
        } else {
            cpu->accel = 0.0f;
        }
        break;
    case CAR_CPU_STATE_RACING:
    default:
        cpu->accel = s_enemy_ctrl.params[ENEMY_PARAM_ACCEL];
        break;
    }
    if (cpu->state < CAR_CPU_STATE_AVOID) {
        if (cpu->flags & CAR_CPU_FLAG_FAST) {
            cpu->accel = (f32)(cpu->accel * 1.1);
        } else if (cpu->flags & CAR_CPU_FLAG_SLOW) {
            cpu->accel = (f32)(cpu->accel * 0.9);
        }
    }
    if (!(cpu->flags & CAR_CPU_FLAG_SCRAPE_OK) || (car->flags & ENEMY_CAR_HIT_FLAGS)) {
        if (car_any_point_scraping(car->index)) {
            /* scraping: the accelerator blinks, no boost */
            if (cpu->blink > 0xFE) {
                cpu->blink = 0xFD;
            }
            cpu->blink++;
            if (cpu->blink & 1) {
                cpu->accel = 0.0f;
            }
            boost = 0.0f;
        }
    }
    if (cpu->flags & CAR_CPU_FLAG_ALWAYS_BRAKE) {
        cpu->flags |= CAR_CPU_FLAG_BRAKE;
    }
    if (boost < FLT_EPSILON) {
        cpu->flags &= ~CAR_CPU_FLAG_BOOST_WAIT;
    } else if (car->energy > (f32)s_enemy_personalities[cpu->personality].pit_energy) {
        if (car->boost_timer == 0 && (cpu->flags & CAR_CPU_FLAG_BOOST_WAIT)) {
            cpu->flags |= CAR_CPU_FLAG_BOOST;
            cpu->flags &= ~CAR_CPU_FLAG_BOOST_WAIT;
        } else if ((f32)enemy_rand() / 32767.0f < boost) {
            if (car->boost_timer != 0) {
                cpu->flags |= CAR_CPU_FLAG_BOOST_WAIT;
            } else {
                cpu->flags |= CAR_CPU_FLAG_BOOST;
            }
        }
    }

    /* how far off the steering and strafing start */
    lo = 0.0f;
    soft = 8.0f;
    hard = 20.0f;
    if (cpu->flags & CAR_CPU_FLAG_SLOW_STEER) {
        soft = (f32)(soft * ((0.8 * car->strafe_thrust_angle) / 20.0));
    }
    if (cpu->flags & CAR_CPU_FLAG_TURNING) {
        if (off_abs < soft) {
            cpu->flags &= ~CAR_CPU_FLAG_TURNING;
        }
    } else if (off_abs > 20.0f) {
        cpu->flags |= CAR_CPU_FLAG_TURNING;
    }
    if (cpu->flags & CAR_CPU_FLAG_ANGLED) {
        if (angle_abs < 0x600) {
            cpu->flags &= ~CAR_CPU_FLAG_ANGLED;
        }
    } else if (angle_abs > 0x2000) {
        cpu->flags |= CAR_CPU_FLAG_ANGLED;
    }
    if (!(cpu->flags & CAR_CPU_FLAG_AREA)) {
        lo = cpu->margin;
        if (!(course->seg_flags & ENEMY_SEG_WRAPS)) {
            f64 out = width * fabs(cpu->lateral);
            f64 lim = 0.5 * width - 10.0;

            if (lo + out > lim) {
                f32 rest = (f32)(lim - out);

                lo = 0.0f;
                if (rest > lo) {
                    lo = rest;
                }
            }
        }
        soft += lo;
        hard += lo;
    }

    /* the steering */
    if (cpu->state == CAR_CPU_STATE_RECOVER) {
        if (angle_abs < 0x2000) {
            cpu->steer_input = (f32)(0.025 * s_enemy_ctrl.params[ENEMY_PARAM_STEER] + fabs(cpu->steer_input));
        } else {
            cpu->steer_input = (f32)(fabs(cpu->steer_input) - 0.1 * s_enemy_ctrl.params[ENEMY_PARAM_STEER]);
        }
        dir = (s16)side;
    } else if (cpu->state == CAR_CPU_STATE_AVOID && cpu->avoid_timer == 0) {
        if (car->speed < 400.0) {
            cpu->steer_input = s_enemy_ctrl.params[ENEMY_PARAM_STEER];
            dir = (s16)-side;
        } else {
            cpu->steer_input = 0.0f;
        }
    } else if (cpu->flags & CAR_CPU_FLAG_TURNING) {
        if (off_abs > hard) {
            dir = (s16)side;
            cpu->steer_input = s_enemy_ctrl.params[ENEMY_PARAM_STEER];
        } else if (off_abs > soft) {
            dir = (s16)side;
            cpu->steer_input = s_enemy_ctrl.params[ENEMY_PARAM_STEER] * ((off_abs - soft) / (hard - soft));
        } else {
            cpu->steer_input = 0.0f;
        }
    } else if (angle_abs > 0x1000) {
        cpu->steer_input = s_enemy_ctrl.params[ENEMY_PARAM_STEER];
    } else {
        cpu->steer_input = ((f32)angle_abs / 4096.0f) * s_enemy_ctrl.params[ENEMY_PARAM_STEER];
    }

    /* the strafing */
    if (cpu->state == CAR_CPU_STATE_RECOVER) {
        cpu->strafe = s_enemy_ctrl.params[ENEMY_PARAM_STRAFE];
    } else if (cpu->state == CAR_CPU_STATE_AVOID && cpu->avoid_timer == 0) {
        if (car->speed < 400.0) {
            cpu->strafe = -s_enemy_ctrl.params[ENEMY_PARAM_STRAFE];
        } else {
            cpu->strafe = 0.0f;
        }
    } else {
        if (cpu->flags & CAR_CPU_FLAG_ANGLED) {
            if (angle_abs > 0x1000) {
                cpu->strafe = s_enemy_ctrl.params[ENEMY_PARAM_STRAFE];
            } else {
                cpu->strafe = ((f32)angle_abs / 4096.0f) * s_enemy_ctrl.params[ENEMY_PARAM_STRAFE];
            }
            side = (f32)dir;
        } else if (off_abs < lo) {
            cpu->strafe = 0.0f;
        } else if (off_abs < soft) {
            cpu->strafe = s_enemy_ctrl.params[ENEMY_PARAM_STRAFE] * ((off_abs - lo) / (soft - lo));
        } else {
            cpu->strafe = s_enemy_ctrl.params[ENEMY_PARAM_STRAFE];
        }
        if (!(cpu->flags & CAR_CPU_FLAG_ANGLED) && ahead > 50.0) {
            /* less strafing the further ahead the point is */
            f32 scale = (f32)(1.3 + -0.006 * ahead);

            cpu->strafe = (f32)(cpu->strafe * ((scale < 0.1) ? 0.1 : ((scale > 1.0) ? 1.0 : (f64)scale)));
        }
    }

    /* the pitch: in the air, level the machine with the course */
    if (car->flags & CAR_FLAG_AIRBORNE) {
        if (cpu->last_distance != course->lap_distance && fabs(cpu->lateral) < 0.45) {
            cpu->pitch = 1.0f;
        } else {
            f32 pitch;

            mathutil_mtxA_rigid_inv_tf_vec(&car->ground_up, &axis);
            pitch = (f32)mathutil_atan2(-axis.z, axis.y) / 2048.0f;
            cpu->pitch = (f32)((pitch < -1.0) ? -1.0 : ((pitch > 1.0) ? 1.0 : pitch));
            cpu->accel = s_enemy_ctrl.params[ENEMY_PARAM_ACCEL_MAX];
        }
    } else {
        cpu->pitch = 0.0f;
    }
    if (cpu->state == CAR_CPU_STATE_ATTACK) {
        cpu->flags |= CAR_CPU_FLAG_SPIN;
    }

    /* limits, then the directions */
    {
        f32 v = cpu->steer_input;
        f32 m = s_enemy_ctrl.params[ENEMY_PARAM_STEER];

        cpu->steer_input = (v < -m) ? -m : ((v > m) ? m : v);
    }
    cpu->pitch = (f32)((cpu->pitch < -1.0) ? -1.0 : ((cpu->pitch > 1.0) ? 1.0 : cpu->pitch));
    {
        f32 v = cpu->strafe;
        f32 m = s_enemy_ctrl.params[ENEMY_PARAM_STRAFE];

        cpu->strafe = (v < -m) ? -m : ((v > m) ? m : v);
    }
    cpu->accel = (f32)((cpu->accel < 0.0) ? 0.0
                                          : ((cpu->accel > s_enemy_ctrl.params[ENEMY_PARAM_ACCEL_MAX])
                                                 ? s_enemy_ctrl.params[ENEMY_PARAM_ACCEL_MAX]
                                                 : cpu->accel));
    cpu->brake = (f32)((cpu->brake < 0.0) ? 0.0 : ((cpu->brake > 1.0) ? 1.0 : cpu->brake));
    cpu->steer_input = cpu->steer_input * (f32)dir;
    cpu->strafe = cpu->strafe * side;
    cpu->last_distance = course->lap_distance;
}

/* Hands the controls of a computer machine to it (car.c car_calc_event) and turns the requests into its flags. */
/* @orig main_rel 0x000C6ED4 */
void enemy_car_apply_input(Car* car) {
    CarCpu* cpu = car->cpu;

    car->input_steer = cpu->steer_input;
    car->input_pitch = cpu->pitch;
    car->input_accel = cpu->accel;
    car->input_brake = cpu->brake;
    car->input_strafe = cpu->strafe;
    if (cpu->flags & CAR_CPU_FLAG_BOOST) {
        car->flags |= CAR_FLAG_ACTION_Y;
        cpu->flags &= ~CAR_CPU_FLAG_BOOST;
    }
    if (cpu->flags & CAR_CPU_FLAG_BRAKE) {
        car->flags |= CAR_FLAG_BRAKE;
        cpu->flags &= ~CAR_CPU_FLAG_BRAKE;
    }
    if (cpu->flags & CAR_CPU_FLAG_SPIN) {
        car->flags |= CAR_FLAG_SPIN_ATTACK;
        cpu->flags &= ~CAR_CPU_FLAG_SPIN;
    }
}

/* The driving lines of the course (get_line.c records new ones into them). */
/* @orig main_rel 0x000C6F70 */
EnemyLine* enemy_ctrl_get_lines(void) { return s_enemy_ctrl.lines; }

/* Starts / stops the driving of the computer machines (and enemy_ctrl_update). */
/* @orig main_rel 0x000C6F80 */
void enemy_ctrl_set_active(u8 active) { s_enemy_ctrl.active = active; }

/* =============================================================================================
 * The race HUD (main.rel 0xC6F8C-0xD123B; a source file of its own on the console)
 * ============================================================================================= */

/* The panels of the course view (SMD_GAME_COURSE_VIEW, hud_draw_course_view): they slide in from the edges of the
 * screen; hud_draw_screen puts them back at their start positions in every other state. */
typedef struct HudCourseView {
    /* 0x00 */ f32 venue_x; /* the venue name (hud_draw_venue_name): from 632 to 232 */
    /* 0x04 */ f32 name_x;  /* the course name (hud_draw_course_name): from -68 to 232 */
    /* (the five below are only set back to their start values by hud_draw_screen; nothing reads them) */
    /* 0x08 */ f32 unk_08;  /* 429 */
    /* 0x0C */ f32 unk_0C;  /* 460 */
    /* 0x10 */ f32 unk_10;  /* 91 */
    /* 0x14 */ f32 unk_14;  /* 160 */
    /* 0x18 */ f32 unk_18;  /* 160 */
} HudCourseView; /* size = 0x1C */

/* The lap times of one screen (s_hud_lap_times). */
typedef struct HudLapTime {
    /* 0x0 */ u32 time;      /* the time of the current lap, every frame (hud_set_lap_time; CarTime as min << 20 |
                                sec << 12 | msec) */
    /* 0x4 */ u32 best_time; /* the best lap time, at every new lap (hud_set_best_lap_time; 0: none yet) */
    /* 0x8 */ u8 scroll_timer; /* 15 at a new lap (hud_start_lap_scroll): the oldest of the listed laps shrinks away */
    /* 0x9 */ u8 best_index;   /* the lap (index into RaceMsg.lap_times) shown as the best one */
    /* 0xA */ u8 prev_best_index; /* the lap that was the best one before */
    /* 0xB */ u8 best_flash_timer; /* 60 when the best lap changes: prev_best_index fades from yellow to white */
} HudLapTime; /* size = 0xC */

/* The pixel inspector of the debug tools (s_hud_pixel_peek; main.c reads the pixel at x, y of the frame
 * (hud_pixel_peek_read: GXPeekARGB, GXPeekZ) and draws it magnified (hud_pixel_peek_draw) while `enabled` is set; the
 * debug window module sets the fields through the getters hud_pixel_peek_x_ptr.. (hud_pixel_peek_enabled_ptr returns
 * &enabled)). */
typedef struct HudPixelPeek {
    /* 0x00 */ u32 enabled;
    /* 0x04 */ u16 x; /* the pixel (EFB coordinates) */
    /* 0x06 */ u16 y;
    /* 0x08 */ s16 screen_y; /* y on the 480 lines high screen */
    /* 0x0A */ u8 pad_0A[2];
    /* 0x0C */ u32 z; /* its depth (GXPeekZ) */
    /* 0x10 */ u16 width; /* the pixels shown around it */
    /* 0x12 */ u16 height;
    /* 0x14 */ u16 zoom;   /* screen pixels per pixel */
    /* 0x16 */ u16 draw_x; /* where the magnified pixels are drawn */
    /* 0x18 */ u16 draw_y;
    /* 0x1A */ u8 pad_1A[2];
    /* 0x1C */ u32 argb; /* its colour (GXPeekARGB) */
    /* 0x20 */ u8 a;    /* the colour split up */
    /* 0x21 */ u8 r;
    /* 0x22 */ u8 g;
    /* 0x23 */ u8 b;
    /* 0x24 */ u8 unused_24[4]; /* not used by the game */
} HudPixelPeek; /* size = 0x28 */

/* ---- .data 0x3D290-0x3D66F ----
 * 0x3D290-0x3D543: a copy of the 45 link state names ("NON", "MASTER RECV", ..., "ERROR") and their pointer table
 * that a shared header gives every source file including it (see _prolog.c g_link_state_names); nothing in the
 * HUD uses it. */

/* 0x3D544 */
EnemyCtrlWork g_enemy_ctrl_work = {.screen_flags = {ENEMY_CTRL_SCREEN_BOOT_DEFAULT, ENEMY_CTRL_SCREEN_BOOT_DEFAULT,
                                                    ENEMY_CTRL_SCREEN_BOOT_DEFAULT, ENEMY_CTRL_SCREEN_BOOT_DEFAULT}};
/* 0x3D554 (dtk splits it at 0x3D558, which hud_draw_course_view addresses directly) */
static HudCourseView s_hud_course_view = {632.0f, -68.0f, 429.0f, 460.0f, 91.0f, 160.0f, 160.0f};
/* 0x3D570-0x3D647: the format strings, the texts of hud_draw_story_messages and the jump tables of hud_draw_time /
 * hud_draw_venue_name */
/* 0x3D648 */
static HudPixelPeek s_hud_pixel_peek = {0, 320, 240, 240, {0}, 0, 25, 25, 6, 100, 100, {0}, 0xFF000000u, 0, 0, 0, 0, {0}};

/* ---- .bss ---- */
/* 0x7ACA0 */ static HudLapTime s_hud_lap_times[4];
/* 0x7ACD0 */ static s32 s_hud_map_frames; /* frames the map markers have been shown (at most 60) */

/* The HUD drawn once per frame over all the screens (game_draw, the story module): the pilot faces of the
 * first placings and the time limit; in the course view the course panels instead. */
/* @orig main_rel 0x000C6F8C */
void hud_draw_screen(void) {
    s32 seconds = 0; /* port: uninitialised on the console when there is no time limit (hud_draw_time_limit ignores it) */
    u32* flags;
    s32 i;

    if (g_game_mode == MD_GAME &&
        (game_get_race_state() == SMD_GAME_COURSE_INTRO || game_get_race_state() == SMD_GAME_CUSTOMIZE)) {
        return;
    }
    if (g_game_mode == MD_GAME && game_get_race_state() == SMD_GAME_COURSE_VIEW) {
        hud_draw_course_view();
    } else {
        s_hud_course_view.venue_x = 632.0f;
        s_hud_course_view.name_x = -68.0f;
        s_hud_course_view.unk_08 = 429.0f;
        s_hud_course_view.unk_0C = 460.0f;
        s_hud_course_view.unk_10 = 91.0f;
        s_hud_course_view.unk_14 = 160.0f;
        s_hud_course_view.unk_18 = 160.0f;
    }

    flags = g_enemy_ctrl_work.screen_flags;
    for (i = 0; i < 4; i++) {
        if (flags[i] & ENEMY_CTRL_SCREEN_INVERT) {
            flags[i] = ~flags[i];
        }
    }

    if (!bitmap_is_loaded(0x94)) {
        return;
    }
    if (camera_get_view_num() == 1) {
        sprite_set_wide_center(96);
    }
    if ((g_enemy_ctrl_work.flags & ENEMY_CTRL_SCREEN_FACES) && camera_get_state_mode() == 0 &&
        g_game_settings.players < 2) {
        u8 count = face_get_slot_count();

        if (!(g_race_setup.flags & RACE_SETUP_FLAG_AX)) {
            /* .rodata 0x59C0 */
            SelHudFaceSlot slots[FACE_SLOT_NUM] = {
                {0x18, 0x18, 72.0f, 0x12, 0x18},   {0x18, 0x66, 64.0f, 0x12, 0x66},
                {0x18, 0xAC, 64.0f, 0x12, 0xAC},   {0x18, 0xF2, 56.0f, 0x14, 0xF2},
                {0x18, 0x130, 56.0f, 0x14, 0x130}, {0x18, 0x16E, 56.0f, 0x14, 0x16E},
            };
            hud_draw_faces(slots, count, TRUE);
        } else {
            /* .rodata 0x5A08 */
            SelHudFaceSlot slots[FACE_SLOT_NUM] = {
                {0x14, 0x15, 72.0f, 0x12, 0x15},   {0x14, 0x64, 58.0f, 0x11, 0x64},
                {0x14, 0xA4, 58.0f, 0x11, 0xA4},   {0x14, 0xE4, 50.0f, 0x13, 0xE4},
                {0x14, 0x11C, 50.0f, 0x13, 0x11C}, {0x14, 0x153, 50.0f, 0x13, 0x153},
            };
            hud_draw_faces(slots, count, TRUE);
        }
    }
    sprite_clear_wide();
    if (camera_get_view_num() == 1) {
        sprite_set_wide_center(320);
    }
    if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
        if (g_game_settings.flags & GAME_SETTINGS_FLAG_TIME_LIMIT) {
            s32 left = (g_game_settings.time_left + 59) / 60;

            seconds = 99;
            if (left < 99) {
                seconds = left;
            }
        }
        hud_draw_time_limit(seconds);
    }
    sprite_clear_wide();
}

/* The HUD of the current camera view (game_draw calls it for every view, the story module too). */
/* @orig main_rel 0x000C7224 */
void hud_draw_view(void) {
    if (g_game_mode == MD_GAME &&
        (game_get_race_state() == SMD_GAME_COURSE_INTRO || game_get_race_state() == SMD_GAME_CUSTOMIZE)) {
        return;
    }
    if (!bitmap_is_loaded(0x94)) {
        return;
    }
    if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
        hud_draw_link_view();
    } else if (camera_get_view_num() == 1) {
        if (!(g_race_setup.flags & RACE_SETUP_FLAG_AX)) {
            hud_draw_single_view();
        } else {
            hud_draw_link_view();
        }
    } else {
        hud_draw_split_view();
    }
}

/* The HUD of a single view (one player): spare machines, placing, wrong-way warning, the story mode's
 * displays, energy meter, speed, laps, race time, current lap time, lap times and destroyed machines of the
 * machine the camera follows; each part is centred for the wide-screen squeeze on its own x. */
/* @orig main_rel 0x000C72D4 */
void hud_draw_single_view(void) {
    s16 target = camera_get_current_target();
    CarCourse* course;
    s32 dy;

    if (target == -1) {
        return;
    }
    if (target < 0) {
        return;
    }
    course = car_get_course(target);
    if (course == NULL) {
        return;
    }
    if (camera_get_view_num() == 1) {
        sprite_set_wide_center(96);
    }
    hud_draw_spare_machines(target);
    sprite_clear_wide();
    if (camera_get_view_num() == 1) {
        sprite_set_wide_center(320);
    }
    hud_draw_rank(target);
    hud_draw_wrong_way(target);
    hud_draw_story_mission();
    hud_draw_story_messages();
    sprite_clear_wide();
    if (camera_get_view_num() == 1) {
        sprite_set_wide_center(544);
    }
    dy = 0;
    hud_draw_energy(target);
    hud_draw_speed(target);
    hud_draw_lap_count(410, 24, course->laps_done + 1, (u8)game_get_laps());
    if (hud_draw_removed_panel(616, 67)) {
        dy = 37;
    }
    hud_draw_race_time(444, dy + 67, course->race_time.min, course->race_time.sec, course->race_time.msec);
    hud_draw_lap_time(617, dy + 110, camera_get_current_view());
    hud_draw_lap_times(617, dy + 150);
    hud_draw_ko_count(target, 616, dy);
    sprite_clear_wide();
}

/* A position of the split-screen HUD (hud_draw_split_view); the third value is 0 everywhere and not read. */
typedef struct HudSplitPos {
    /* 0x0 */ f32 x;
    /* 0x4 */ f32 y;
    /* 0x8 */ f32 unused_8; /* 0 everywhere; not used by the game */
} HudSplitPos; /* size = 0xC */

/* The HUD of a view of the split screen (2 to 4 players on one console): the six elements of the machine the
 * camera follows (each at its place in the view, the wide-screen squeeze centred on the left or right edge of
 * the view), the wrong-way warning and the dividers between the views. Layouts by camera_get_mode: 0 = two
 * views one above the other, 1 = two views side by side, 2 = four views. Without a machine to follow (the
 * empty fourth view of three players) hud_draw_empty_view fills the view. */
/* @orig main_rel 0x000C742C */
void hud_draw_split_view(void) {
    /* .rodata 0x5A68: the elements */
    static void (*const funcs[6])(s32 index, s32 x, s32 y) = {hud_draw_split_player_tag, hud_draw_split_lap_count,
                                                              hud_draw_split_energy,     hud_draw_split_none,
                                                              hud_draw_split_rank,       hud_draw_split_speed};
    /* .rodata 0x5A80: the top left corner of each view per layout */
    static const HudSplitPos view_pos[3][4] = {
        {{20.0f, 20.0f, 0.0f}, {20.0f, 260.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}},
        {{16.0f, 24.0f, 0.0f}, {336.0f, 24.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}},
        {{16.0f, 20.0f, 0.0f}, {336.0f, 20.0f, 0.0f}, {16.0f, 260.0f, 0.0f}, {336.0f, 260.0f, 0.0f}},
    };
    /* .rodata 0x5B10: the position of each element in the view per layout */
    static const HudSplitPos elem_pos[3][6] = {
        {{0.0f, 0.0f, 0.0f},
         {388.0f, 0.0f, 0.0f},
         {464.0f, 0.0f, 0.0f},
         {478.0f, 39.0f, 0.0f},
         {0.0f, 160.0f, 0.0f},
         {503.0f, 179.0f, 0.0f}},
        {{0.0f, 0.0f, 0.0f},
         {75.0f, 0.0f, 0.0f},
         {151.0f, 0.0f, 0.0f},
         {164.0f, 39.0f, 0.0f},
         {0.0f, 392.0f, 0.0f},
         {190.0f, 411.0f, 0.0f}},
        {{0.0f, 0.0f, 0.0f},
         {75.0f, 0.0f, 0.0f},
         {151.0f, 0.0f, 0.0f},
         {164.0f, 39.0f, 0.0f},
         {0.0f, 160.0f, 0.0f},
         {190.0f, 179.0f, 0.0f}},
    };
    /* .rodata 0x5BE8: the x (640x480 screen, mapped onto the viewport) the squeeze of each element is centred on */
    static const s32 wide_center[6] = {0, 640, 640, 640, 0, 640};
    s16 target = camera_get_current_target();
    u8 view = camera_get_current_view();
    s32 layout;
    s32 i;

    if (target == -1 || target < 0) {
        const HudSplitPos* pos = &view_pos[2][view];

        if (camera_get_layout_3p() == 3) {
            hud_draw_empty_view((s32)pos->x, (s32)pos->y);
        }
        return;
    }
    switch (camera_get_mode()) {
    case 1:
        layout = 0;
        break;
    case 2:
        layout = 1;
        break;
    case 6:
    case 7:
    case 8:
        layout = 2;
        break;
    default:
        return;
    }
    for (i = 0; i < 6; i++) {
        f32 x = elem_pos[layout][i].x + view_pos[layout][view].x;
        f32 y = elem_pos[layout][i].y + view_pos[layout][view].y;

        sprite_set_wide_center((s32)sprite_viewport_x((f32)wide_center[i]));
        funcs[i](target, (s32)x, (s32)y);
        sprite_clear_wide();
    }
    hud_draw_wrong_way(target);
    switch (camera_get_mode()) {
    case 1:
        hud_draw_divider_h();
        break;
    case 2:
        hud_draw_divider_v();
        break;
    case 6:
    case 7:
    case 8:
        hud_draw_divider_h();
        hud_draw_divider_v();
        break;
    }
}

/* The HUD of a linked race (RACE_SETUP_FLAG_AX, one player per console): like hud_draw_single_view, but with the
 * link race's placing panel (hud_draw_link_rank) and the course-out sign (hud_draw_course_out) instead of the spare
 * machines, the placing and the story mode's displays. */
/* @orig main_rel 0x000C771C */
void hud_draw_link_view(void) {
    s16 target = camera_get_current_target();
    CarCourse* course;
    s32 dy;

    if (target == -1) {
        return;
    }
    if (target < 0) {
        return;
    }
    course = car_get_course(target);
    if (course == NULL) {
        return;
    }
    if (camera_get_view_num() == 1) {
        sprite_set_wide_center(96);
    }
    hud_draw_link_rank(target, 24, 412);
    sprite_clear_wide();
    if (camera_get_view_num() == 1) {
        sprite_set_wide_center(320);
    }
    hud_draw_wrong_way(target);
    hud_draw_course_out(target);
    sprite_clear_wide();
    if (camera_get_view_num() == 1) {
        sprite_set_wide_center(544);
    }
    dy = 0;
    hud_draw_energy(target);
    hud_draw_speed(target);
    hud_draw_lap_count(410, 24, course->laps_done + 1, (u8)game_get_laps());
    if (hud_draw_removed_panel(616, 67)) {
        dy = 37;
    }
    hud_draw_race_time(444, dy + 67, course->race_time.min, course->race_time.sec, course->race_time.msec);
    hud_draw_lap_time(617, dy + 110, camera_get_current_view());
    hud_draw_lap_times(617, dy + 150);
    hud_draw_ko_count(target, 616, dy);
    sprite_clear_wide();
}

/* The divider between the left and right views of the split screen: a line down the middle of the screen
 * (the left half of image BITMAP_ID(0x94, 0x57), turned by 90 degrees) with twelve rivets (its right half). */
/* @orig main_rel 0x000C7874 */
void hud_draw_divider_v(void) {
    /* .rodata 0x5C08 */
    static const s32 rivet_y[12] = {28, 35, 62, 69, 218, 225, 252, 259, 408, 415, 442, 449};
    FontSprite sprite;
    u32 i;

    /* port: ultrawide split screens: the divider is the screen's, not the view's (prog.h) */
    prog_port_2d_put_as(PROG_PORT_2D_SCREEN);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x94, 0x57);
    sprite_set_sub_image(&sprite, BITMAP_ID(0x94, 0x57), 0, 0, 4, 8);
    sprite.x = 320.0f;
    sprite.y = 240.0f;
    sprite.scale_x *= 120.0f;
    sprite.z = 11.0f;
    sprite.rot_z = 0x4000;
    sprite.flags = 0xA; /* centred */
    sprite_put(&sprite);

    for (i = 0; i < 12; i++) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x94, 0x57);
        sprite_set_sub_image(&sprite, BITMAP_ID(0x94, 0x57), 4, 0, 4, 8);
        sprite.x = 320.0f;
        sprite.z = 10.0f;
        sprite.y = (f32)rivet_y[i];
        sprite.rot_z = 0x4000;
        sprite.flags = 0xA;
        sprite_put(&sprite);
    }
    prog_port_2d_put_as(PROG_PORT_2D_VIEWPORT); /* port: (above) */
}

/* The divider between the upper and lower views of the split screen: a line across the middle of the screen
 * with twelve rivets (see hud_draw_divider_v). */
/* @orig main_rel 0x000C7AA0 */
void hud_draw_divider_h(void) {
    /* .rodata 0x5C4C */
    static const s32 rivet_x[12] = {28, 35, 62, 69, 298, 305, 332, 339, 568, 575, 602, 609};
    FontSprite sprite;
    u32 i;

    /* port: ultrawide split screens: the divider goes from edge to edge of the widened picture (prog.h) */
    prog_port_2d_put_as(PROG_PORT_2D_FULL_WIDTH);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x94, 0x57);
    sprite_set_sub_image(&sprite, BITMAP_ID(0x94, 0x57), 0, 0, 4, 8);
    sprite.x = 320.0f;
    sprite.scale_x *= 160.0f;
    sprite.z = 13.0f;
    sprite.y = 240.0f;
    sprite.flags = 0xA; /* centred */
    sprite_put(&sprite);

    for (i = 0; i < 12; i++) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x94, 0x57);
        sprite_set_sub_image(&sprite, BITMAP_ID(0x94, 0x57), 4, 0, 4, 8);
        sprite.y = 240.0f;
        sprite.z = 12.0f;
        sprite.x = (f32)rivet_x[i];
        sprite.flags = 0xA;
        sprite_put(&sprite);
    }
    prog_port_2d_put_as(PROG_PORT_2D_VIEWPORT); /* port: (above) */
}

/* The four corner brackets around a highlighted face (hud_draw_faces): each corner is an outline image and a
 * coloured fill image one z step in front (the race HUD's images, or the selection screens' with hud 0). */
/* @orig main_rel 0x000C7CBC */
void hud_draw_face_corners(s16 x, s16 y, s16 z, s32 hud, f32 scale_x, f32 scale_y) {
    GXColor color = {0xF0, 0x8C, 0x14, 0xFF}; /* orange */
    FontSprite sprite;
    u32 outline_id;
    u32 fill_id;
    f32 offset;
    f32 left;
    f32 top;
    f32 right;
    f32 bottom;
    s32 z_front;

    outline_id = BITMAP_ID(0x97, 0x29);
    if (hud) {
        outline_id = BITMAP_ID(0x94, 0x38);
    }
    fill_id = BITMAP_ID(0x97, 0x2A);
    if (hud) {
        fill_id = BITMAP_ID(0x94, 0x39);
    }
    offset = 0.3f * (8.0f * scale_x);

    /* top left */
    sprite = g_font_sprite_default;
    left = (f32)x - offset;
    top = (f32)y - offset;
    sprite.id = outline_id;
    sprite.x = left;
    sprite.y = top;
    sprite.z = (f32)z;
    sprite.scale_x *= scale_x;
    sprite.scale_y *= scale_y;
    sprite.flags = 0xF; /* anchored at the bottom right corner */
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    z_front = z + 1;
    sprite.id = fill_id;
    sprite.x = left;
    sprite.y = top;
    sprite.z = (f32)z_front;
    sprite.scale_x *= scale_x;
    sprite.scale_y *= scale_y;
    sprite.flags = 0xF;
    sprite.color = color;
    sprite_put(&sprite);

    /* top right */
    sprite = g_font_sprite_default;
    right = (f32)x + offset;
    sprite.id = outline_id;
    sprite.x = right;
    sprite.y = top;
    sprite.z = (f32)z;
    sprite.scale_x *= scale_x;
    sprite.scale_y *= scale_y;
    sprite.flags = SPRITE_FLAG_FLIP_U | 0xD;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = fill_id;
    sprite.x = right;
    sprite.y = top;
    sprite.z = (f32)z_front;
    sprite.scale_x *= scale_x;
    sprite.scale_y *= scale_y;
    sprite.flags = SPRITE_FLAG_FLIP_U | 0xD;
    sprite.color = color;
    sprite_put(&sprite);

    /* bottom left */
    sprite = g_font_sprite_default;
    bottom = (f32)y + offset;
    sprite.id = outline_id;
    sprite.x = left;
    sprite.y = bottom;
    sprite.z = (f32)z;
    sprite.scale_x *= scale_x;
    sprite.scale_y *= scale_y;
    sprite.flags = SPRITE_FLAG_FLIP_V | 0x7;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = fill_id;
    sprite.x = left;
    sprite.y = bottom;
    sprite.z = (f32)z_front;
    sprite.scale_x *= scale_x;
    sprite.scale_y *= scale_y;
    sprite.flags = SPRITE_FLAG_FLIP_V | 0x7;
    sprite.color = color;
    sprite_put(&sprite);

    /* bottom right */
    sprite = g_font_sprite_default;
    sprite.id = outline_id;
    sprite.x = right;
    sprite.y = bottom;
    sprite.z = (f32)z;
    sprite.scale_x *= scale_x;
    sprite.scale_y *= scale_y;
    sprite.flags = SPRITE_FLAG_FLIP_U | SPRITE_FLAG_FLIP_V | 0x5;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = fill_id;
    sprite.x = right;
    sprite.y = bottom;
    sprite.z = (f32)z_front;
    sprite.scale_x *= scale_x;
    sprite.scale_y *= scale_y;
    sprite.flags = SPRITE_FLAG_FLIP_U | SPRITE_FLAG_FLIP_V | 0x5;
    sprite.color = color;
    sprite_put(&sprite);
}

/* Draws the pilot faces of the first `count` placings (at most six) into the slots: frame, face texture,
 * placing number; the face of the racer that is followed (the player, see the code) blinks and gets the
 * corner brackets; the rival gets a mark. hud: the race HUD's images (else the selection screens', by
 * sel_time_disp_faces). Returns the placing of the followed racer's face (-1: none, or more than one view). */
/* @orig main_rel 0x000C8294 */
s16 hud_draw_faces(const SelHudFaceSlot* slots, u8 count, s32 hud) {
    GXColor number_color;
    FontSprite mask;
    FontSprite sprite;
    s16 result = -1;
    u32 mask_id;
    u32 blink_id;
    u32 frame_id;
    u32 back_id;
    u32 border_id;
    s32 font;
    const SelHudFaceSlot* slot;
    s32 n;
    s32 i;

    mask_id = BITMAP_ID(0x97, 0x28);
    if (hud) {
        mask_id = BITMAP_ID(0x94, 0x37);
    }
    blink_id = BITMAP_ID(0x97, 0x2F);
    if (hud) {
        blink_id = BITMAP_ID(0x94, 0x4C);
    }
    frame_id = BITMAP_ID(0x97, 0x34);
    if (hud) {
        frame_id = BITMAP_ID(0x94, 0x54);
    }
    back_id = BITMAP_ID(0x97, 0x14);
    if (hud) {
        back_id = BITMAP_ID(0x94, 0x53);
    }
    border_id = BITMAP_ID(0x97, 0x14);
    if (hud) {
        border_id = BITMAP_ID(0x94, 0x18);
    }
    font = 0x14;
    if (hud) {
        font = 0xB;
    }

    if (camera_get_view_num() > 1) {
        return -1;
    }
    if (face_get_slot(0) == NULL) {
        return -1;
    }

    /* the round mask the face textures are cut with (sprite_use_secondary) */
    mask = g_font_sprite_default;
    mask.id = mask_id;
    sprite_put_secondary(&mask);

    if (count > FACE_SLOT_NUM) {
        count = FACE_SLOT_NUM;
    }
    n = count;
    slot = slots;
    for (i = 0; i < n; i++, slot++) {
        FaceSlot* face = face_find_slot_by_rank((u32)i);
        BOOL followed = FALSE;
        s32 shake_x;
        s32 shake_y;
        s16 dx;
        s16 dy;
        s16 cx;
        s16 cy;
        f32 half;

        if (face == NULL) {
            continue;
        }
        if (face != NULL && face->lead_timer == 0 && face->shake_timer != 0) {
            f32 shake = (f32)(7.0 * ((f32)face->shake_timer / 10.0f));

            shake_x = (s32)(shake * ((f32)(u16)effect_rand() / 32767.0f - 0.5));
            shake_y = (s32)(shake * ((f32)(u16)effect_rand() / 32767.0f - 0.5));
        } else {
            shake_x = 0;
            shake_y = 0;
        }
        dx = (s16)shake_x;
        dy = (s16)shake_y;
        half = slot->size * 0.5f;
        cx = (s16)((s32)((f32)slot->x + half) + dx);
        cy = (s16)((s32)((f32)slot->y + half) + dy);

        /* the frame */
        sprite = g_font_sprite_default;
        sprite.id = frame_id;
        sprite.x = (f32)cx;
        sprite.y = (f32)cy;
        sprite.z = (f32)(i * 10 + 7);
        sprite.scale_x *= slot->size / (f32)bitmap_get_width(frame_id);
        sprite.scale_y *= slot->size / (f32)bitmap_get_height(frame_id);
        sprite.flags = 0xA; /* centred */
        sprite_put(&sprite);

        if (face_is_players_only()) {
            if (face->racer == 0) {
                followed = TRUE;
            }
        } else {
            if (face->racer != -1) {
                followed = TRUE;
            }
        }
        if (followed) {
            /* a yellow highlight pulsing twice a second (the frame image's size) */
            sprite = g_font_sprite_default;
            sprite.id = blink_id;
            sprite.x = (f32)cx;
            sprite.y = (f32)cy;
            sprite.z = (f32)(i * 10 + 6);
            sprite.scale_x *= slot->size / (f32)bitmap_get_width(frame_id);
            sprite.scale_y *= slot->size / (f32)bitmap_get_height(frame_id);
            sprite.color.r = 0xFF;
            sprite.color.g = 0xFF;
            sprite.color.b = 0x00;
            sprite.color.a = 0xFF;
            sprite.alpha =
                (f32)(0.75 + 0.25 * mathutil_sin((s16)(s32)(65536.0f * (f32)((u32)g_frame_counter % 30) / 30.0f)));
            sprite.flags = 0xA;
            sprite_put(&sprite);
        }

        /* the face (64 x 64 RGB5A3, rendered by face.c), cut with the mask */
        if (face != NULL && face->tex != NULL) {
            f32 scale = slot->size * 0.015625f;

            sprite = g_font_sprite_default;
            sprite.x = (f32)cx;
            sprite.y = (f32)cy;
            sprite.z = (f32)(i * 10 + 5);
            sprite.scale_x *= scale;
            sprite.scale_y *= scale;
            sprite.flags = 0xA;
            sprite_use_secondary(&sprite);
            sprite_put_pixels(&sprite, GX_TF_RGB5A3, 64, 64, face->tex);
        }

        /* the background behind the face (the frame image's size) */
        sprite = g_font_sprite_default;
        sprite.id = back_id;
        sprite.x = (f32)cx;
        sprite.y = (f32)cy;
        sprite.z = (f32)(i * 10 + 4);
        sprite.scale_x *= slot->size / (f32)bitmap_get_width(frame_id);
        sprite.scale_y *= slot->size / (f32)bitmap_get_height(frame_id);
        sprite.flags = 0xA;
        sprite_put(&sprite);

        /* the border (the frame image's size); the followed face pulses and gets the corner brackets */
        sprite = g_font_sprite_default;
        sprite.id = border_id;
        sprite.x = (f32)cx;
        sprite.y = (f32)cy;
        sprite.z = (f32)(i * 10 + 3);
        sprite.scale_x *= slot->size / (f32)bitmap_get_width(frame_id);
        sprite.scale_y *= slot->size / (f32)bitmap_get_height(frame_id);
        sprite.flags = 0xA;
        if (followed) {
            f32 corner_scale = 2.0f * (2.0f * slot->size) / 255.0f;

            sprite_color_pulse(60, 50, &sprite.color_add, &sprite.color, 0.85f);
            hud_draw_face_corners(cx, cy, (s16)(i * 10 + 5), hud, corner_scale, corner_scale);
        }
        sprite_put(&sprite);

        /* the rival's mark */
        if (face->car == (u32)game_get_rival()) {
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(0x94, 0x07);
            sprite.x = (f32)cx;
            sprite.y = 29.0f + (f32)cy;
            sprite.z = (f32)(i * 10 + 2);
            sprite.flags = 0xA;
            sprite_put(&sprite);
        }

        /* the placing */
        font_print_reset();
        font_print_set_font((s16)font);
        font_print_set_pos((f32)(dx + slot->frame_x), (f32)(dy + slot->frame_y));
        font_print_set_z((f32)(i * 10 + 2));
        number_color.r = 0x00;
        number_color.g = 0xFF;
        number_color.b = 0xFF;
        number_color.a = 0xFF;
        font_print_set_color(number_color);
        if (!hud) {
            font_print_set_scale(1.1f, 1.1f);
        }
        font_printf("%1d", i + 1);
        if (followed) {
            result = (s16)i;
        }
    }
    return result;
}

/* The energy meter of machine `index` (top right): the bar of its energy (blinking below 25 in the race),
 * from the second lap on the part of it that can be spent on boosts, and the boost flash when Y is
 * pressed (a sprite object, hud_boost_flash_update). */
/* @orig main_rel 0x000C8DC0 */
void hud_draw_energy(s32 index) {
    CarCourse* course = car_get_course(index);
    GXColor add;
    FontSprite sprite;
    s32 prev_lap_ms;
    s32 race_ms;
    BOOL valid;
    s32 diff;
    u32 marker;
    f32 energy;
    f32 bar_width;
    f32 blink;
    f32 width;
    BOOL below;
    SpriteObj* obj;

    /* port: the console reads the times before the NULL test below */
    if (course != NULL) {
        prev_lap_ms = course->lap_times[1].min * 60000 + (course->lap_times[1].sec * 1000 + course->lap_times[1].msec);
        race_ms = course->race_time.min * 60000 + (course->race_time.sec * 1000 + course->race_time.msec);
    } else {
        prev_lap_ms = 0;
        race_ms = 0;
    }
    valid = FALSE;
    if (prev_lap_ms != 0 && !(g_game_settings.flags & GAME_SETTINGS_FLAG_BOOST_FROM_START)) {
        valid = TRUE;
    }
    diff = 9999;
    if (valid) {
        diff = race_ms - prev_lap_ms;
    }
    marker = (u32)(0.5f * (f32)(u32)diff);
    energy = car_get_energy(index);
    bar_width = (f32)bitmap_get_width(BITMAP_ID(0x94, 0x16)) * energy / 100.0f;
    below = (f32)marker < bar_width - 16.0f;
    blink = 1.0f;

    if (!(g_enemy_ctrl_work.screen_flags[camera_get_current_view()] & ENEMY_CTRL_SCREEN_ENERGY)) {
        return;
    }
    if (course == NULL) {
        return;
    }
    if (below) {
        add.b = 0x50;
        add.g = 0x50;
        add.r = 0x50;
    } else {
        add.b = 0;
        add.g = 0;
        add.r = 0;
    }
    add.a = 0; /* port: not set on the console */

    energy = car_get_energy(index);
    if (energy < 25.0f && game_get_race_state() == SMD_GAME_RACE) {
        s32 period = 30;
        f32 t;

        if (energy < 15.0f) {
            period = 15;
        }
        t = (f32)((u32)g_frame_counter % (u32)period) / (f32)period;
        if (t < 0.1f) {
            blink = 0.1f;
        } else if (t > 1.0f) {
            blink = 1.0f;
        } else {
            blink = t;
        }
    }

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x94, 0x00);
    sprite.x = 569.0f;
    sprite.y = 50.0f;
    sprite_put_viewport(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x94, 0x17);
    sprite.x = 480.0f;
    sprite.y = 24.0f;
    sprite.z = 50.0f;
    sprite_put_viewport(&sprite);

    /* the boost part of the bar (from the second lap on) */
    if (course->laps_done + 1 >= 2 || (g_game_settings.flags & GAME_SETTINGS_FLAG_BOOST_FROM_START)) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x94, 0x16);
        if (below) {
            width = (f32)(marker + 16) * car_get_energy(index) / 100.0f;
        } else {
            width = bar_width;
        }
        sprite_set_sub_image(&sprite, sprite.id, 0, 0, (s16)(s32)width,
                             (s16)bitmap_get_height(BITMAP_ID(0x94, 0x16)));
        sprite.color.r = (u8)(s32)((f32)sprite.color.r * blink);
        sprite.color.g = (u8)(s32)((f32)sprite.color.g * blink);
        sprite.color.b = (u8)(s32)((f32)sprite.color.b * blink);
        sprite.x = 484.0f;
        sprite.y = 28.0f;
        sprite.color_add = add;
        sprite.z = 38.0f;
        sprite_put_viewport(&sprite);
    }

    /* the energy bar (red) */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x94, 0x36);
    sprite.x = 484.0f;
    sprite.y = 28.0f;
    sprite.color.r = 0xE6;
    sprite.color.g = 0x00;
    sprite.color.b = 0x00;
    sprite.color.a = 0xFF;
    sprite.scale_x *= bar_width / (f32)bitmap_get_width(BITMAP_ID(0x94, 0x36));
    sprite.scale_y *= 2.0f;
    {
        s32 sum;

        sum = sprite.color.r + add.r;
        sprite.color.r = (sum < 255) ? sum : 255;
        sum = sprite.color.g + add.g;
        sprite.color.g = (sum < 255) ? sum : 255;
        sum = sprite.color.b + add.b;
        sprite.color.b = (sum < 255) ? sum : 255;
    }
    sprite.color.r = (u8)(s32)((f32)sprite.color.r * blink);
    sprite.color.g = (u8)(s32)((f32)sprite.color.g * blink);
    sprite.color.b = (u8)(s32)((f32)sprite.color.b * blink);
    sprite.z = 40.0f;
    sprite_put_viewport(&sprite);

    /* the back of the bar, stretched over the whole bar width */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x94, 0x51);
    sprite.x = 484.0f;
    sprite.y = 28.0f;
    {
        s32 cell_w = bitmap_get_width(BITMAP_ID(0x94, 0x51));
        s32 full_w = bitmap_get_width(BITMAP_ID(0x94, 0x16));

        sprite.z = 35.0f;
        sprite.scale_x *= (f32)(full_w / cell_w);
    }
    sprite_put_viewport(&sprite);

    if (below) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x94, 0x50);
        sprite.x = (f32)(marker + 484);
        sprite.y = 28.0f;
        sprite.z = 30.0f;
        sprite_put_viewport(&sprite);
    }

    /* the boost flash */
    if (!(g_enemy_ctrl_work.screen_flags[camera_get_current_view()] & ENEMY_CTRL_SCREEN_BOOST_FLASH)) {
        return;
    }
    if (!(car_get_flags(index) & CAR_FLAG_ACTION_Y)) {
        return;
    }
    if (car_get_flags(index) & CAR_FLAG_OFF_COURSE) {
        return;
    }
    obj = sprite_obj_alloc();
    if (obj == NULL) {
        return;
    }
    obj->sprite.id = BITMAP_ID(0x94, 0x10);
    obj->sprite.x = 472.0f;
    obj->sprite.y = 12.0f;
    obj->sprite.z = 28.0f;
    if (camera_get_view_num() == 1 && g_sprite_wide_enabled != 0) {
        obj->sprite.flags |= SPRITE_FLAG_WIDE;
        obj->sprite.wide_center_x = (f32)g_sprite_wide_center_x;
    }
    obj->frames = 0;
    obj->update = hud_boost_flash_update;
    sprite_obj_map_to_viewport(obj);
}

/* The energy meter of machine `index` in a view of the split screen (an element of hud_draw_split_view, at x, y):
 * like hud_draw_energy, smaller (the bar 12 pixels high), drawn with sprite_put, the boost part from the second
 * lap on whatever GAME_SETTINGS_FLAG_BOOST_FROM_START says, and the boost flash a plain sprite object (squeezed for the
 * wide screen whenever the squeeze is on). */
/* @orig main_rel 0x000C96A4 */
void hud_draw_split_energy(s32 index, s32 x, s32 y) {
    CarCourse* course = car_get_course(index);
    GXColor add;
    FontSprite sprite;
    s32 prev_lap_ms;
    s32 race_ms;
    s32 diff;
    u32 marker;
    f32 energy;
    f32 bar_width;
    f32 blink;
    f32 width;
    BOOL below;
    SpriteObj* obj;

    if (course == NULL) {
        return; /* port: the console reads the times through the NULL pointer (hud_draw_split_view only draws the
                   views that follow a machine) */
    }
    prev_lap_ms = course->lap_times[1].min * 60000 + (course->lap_times[1].sec * 1000 + course->lap_times[1].msec);
    race_ms = course->race_time.min * 60000 + (course->race_time.sec * 1000 + course->race_time.msec);
    diff = 9999;
    if (prev_lap_ms != 0) {
        diff = race_ms - prev_lap_ms;
    }
    marker = (u32)(0.5f * (f32)(u32)diff);
    energy = car_get_energy(index);
    bar_width = (f32)bitmap_get_width(BITMAP_ID(0x94, 0x16)) * energy / 100.0f;
    below = (f32)marker < bar_width - 16.0f;
    blink = 1.0f;

    if (!(g_enemy_ctrl_work.screen_flags[camera_get_current_view()] & ENEMY_CTRL_SCREEN_ENERGY)) {
        return;
    }
    if (below) {
        add.b = 0x50;
        add.g = 0x50;
        add.r = 0x50;
    } else {
        add.b = 0;
        add.g = 0;
        add.r = 0;
    }
    add.a = 0; /* port: not set on the console */

    energy = car_get_energy(index);
    if (energy < 25.0f && game_get_race_state() == SMD_GAME_RACE) {
        s32 period = 30;
        f32 t;

        if (energy < 15.0f) {
            period = 15;
        }
        t = (f32)((u32)g_frame_counter % (u32)period) / (f32)period;
        if (t < 0.1f) {
            blink = 0.1f;
        } else if (t > 1.0f) {
            blink = 1.0f;
        } else {
            blink = t;
        }
    }

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x94, 0x00);
    sprite.x = (f32)(x + 89);
    sprite.y = (f32)(y + 22);
    sprite_put(&sprite);

    /* the frame: the top and the bottom 10 lines of image BITMAP_ID(0x94, 0x17) */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x94, 0x17);
    sprite_set_sub_image(&sprite, sprite.id, 0, 0, (s16)bitmap_get_width(BITMAP_ID(0x94, 0x17)), 10);
    sprite.x = (f32)x;
    sprite.z = 50.0f;
    sprite.y = (f32)y;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x94, 0x17);
    sprite_set_sub_image(&sprite, sprite.id, 0, 14, (s16)bitmap_get_width(BITMAP_ID(0x94, 0x17)), 10);
    sprite.x = (f32)x;
    sprite.z = 51.0f;
    sprite.y = (f32)(y + 10);
    sprite_put(&sprite);

    /* the boost part of the bar (from the second lap on) */
    if (course->laps_done + 1 >= 2) {
        s16 height;

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x94, 0x16);
        if (below) {
            width = (f32)(marker + 16) * car_get_energy(index) / 100.0f;
        } else {
            width = bar_width;
        }
        height = (s16)bitmap_get_height(BITMAP_ID(0x94, 0x16));
        sprite_set_sub_image(&sprite, sprite.id, 0, 0, (s16)(s32)width, height);
        sprite.color.r = (u8)(s32)((f32)sprite.color.r * blink);
        sprite.color.g = (u8)(s32)((f32)sprite.color.g * blink);
        sprite.color.b = (u8)(s32)((f32)sprite.color.b * blink);
        sprite.x = (f32)(x + 4);
        sprite.y = (f32)(y + 4);
        sprite.color_add = add;
        sprite.z = 38.0f;
        sprite.scale_y *= 12.0f / (f32)bitmap_get_height(sprite.id);
        sprite_put(&sprite);
    }

    /* the energy bar (red) */
    sprite = g_font_sprite_default;
    sprite.x = (f32)(x + 4);
    sprite.y = (f32)(y + 4);
    sprite.id = BITMAP_ID(0x94, 0x36);
    sprite.scale_x *= bar_width / (f32)bitmap_get_width(sprite.id);
    sprite.scale_y *= 12.0f / (f32)bitmap_get_height(sprite.id);
    sprite.color.r = 0xE6;
    sprite.color.g = 0x00;
    sprite.color.b = 0x00;
    sprite.color.a = 0xFF;
    {
        s32 sum;

        sum = sprite.color.r + add.r;
        sprite.color.r = (sum < 255) ? sum : 255;
        sum = sprite.color.g + add.g;
        sprite.color.g = (sum < 255) ? sum : 255;
        sum = sprite.color.b + add.b;
        sprite.color.b = (sum < 255) ? sum : 255;
    }
    sprite.color.r = (u8)(s32)((f32)sprite.color.r * blink);
    sprite.color.g = (u8)(s32)((f32)sprite.color.g * blink);
    sprite.color.b = (u8)(s32)((f32)sprite.color.b * blink);
    sprite.z = 40.0f;
    sprite_put(&sprite);

    /* the back of the bar, stretched over the whole bar width */
    sprite = g_font_sprite_default;
    sprite.x = (f32)(x + 4);
    sprite.y = (f32)(y + 4);
    sprite.id = BITMAP_ID(0x94, 0x51);
    {
        s32 cell_w = bitmap_get_width(sprite.id);
        s32 full_w = bitmap_get_width(BITMAP_ID(0x94, 0x16));

        sprite.scale_x *= (f32)(full_w / cell_w);
    }
    sprite.z = 35.0f;
    sprite.scale_y *= 12.0f / (f32)bitmap_get_height(sprite.id);
    sprite_put(&sprite);

    /* the marker of the previous lap's energy use */
    if (below) {
        sprite = g_font_sprite_default;
        sprite.x = (f32)(x + marker + 4);
        sprite.y = (f32)(y + 4);
        sprite.z = 30.0f;
        sprite.id = BITMAP_ID(0x94, 0x50);
        sprite.scale_y *= 12.0f / (f32)bitmap_get_height(sprite.id);
        sprite_put(&sprite);
    }

    /* the boost flash */
    if (!(g_enemy_ctrl_work.screen_flags[camera_get_current_view()] & ENEMY_CTRL_SCREEN_BOOST_FLASH)) {
        return;
    }
    if (!(car_get_flags(index) & CAR_FLAG_ACTION_Y)) {
        return;
    }
    if (car_get_flags(index) & CAR_FLAG_OFF_COURSE) {
        return;
    }
    obj = sprite_obj_alloc();
    if (obj == NULL) {
        return;
    }
    obj->sprite.id = BITMAP_ID(0x94, 0x10);
    obj->sprite.x = (f32)(x - 8);
    obj->sprite.y = (f32)(y - 12);
    obj->sprite.z = 28.0f;
    obj->sprite.scale_y *= 0.75f;
    if (g_sprite_wide_enabled != 0) {
        obj->sprite.flags |= SPRITE_FLAG_WIDE;
        obj->sprite.wide_center_x = (f32)g_sprite_wide_center_x;
    }
    obj->frames = 0;
    obj->update = hud_boost_flash_update;
}

/* Update of the boost flash object (hud_draw_energy): seven images, two frames each, then the object is freed. */
/* @orig main_rel 0x000CA218 */
void hud_boost_flash_update(SpriteObj* obj) {
    u32 ids[7] = {BITMAP_ID(0x94, 0x0F), BITMAP_ID(0x94, 0x10), BITMAP_ID(0x94, 0x11), BITMAP_ID(0x94, 0x12),
                  BITMAP_ID(0x94, 0x13), BITMAP_ID(0x94, 0x14), BITMAP_ID(0x94, 0x15)};

    if (obj->frames < 14) {
        obj->sprite.id = ids[obj->frames / 2];
        obj->frames++;
    } else {
        obj->active = 0;
    }
}

/* The placing of machine `index` and the number of racers ("03 / 30", top middle). */
/* @orig main_rel 0x000CA2A4 */
void hud_draw_rank(s32 index) {
    FontSprite sprite;
    s32 rank;
    s32 total;

    if (!(g_enemy_ctrl_work.screen_flags[camera_get_current_view()] & ENEMY_CTRL_SCREEN_RANK)) {
        return;
    }
    rank = car_get_course_rank(index) + 1;
    total = game_get_ranked_racer_num();
    if (rank > total) {
        return;
    }
    font_print_reset();
    font_print_set_font(12);
    font_print_set_pos(320.0f, 24.0f);
    font_print_set_align(FONT_ALIGN_CENTER);
    font_print_set_fit_viewport(1);
    font_printf("%02d", rank);

    font_print_reset();
    font_print_set_font(13);
    font_print_set_pos(334.0f, 79.0f);
    font_print_set_fit_viewport(1);
    font_printf("%02d", total);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x94, 0x29);
    sprite.x = 321.0f;
    sprite.y = 80.0f;
    sprite_put_viewport(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x94, 0x05);
    sprite.x = 275.0f;
    sprite.y = 80.0f;
    sprite_put_viewport(&sprite);
}

/* The placing of machine `index` in a view of the split screen (an element of hud_draw_split_view): the number and
 * its ordinal suffix ("st", "nd", "rd", "th") at x, y. */
/* @orig main_rel 0x000CA440 */
void hud_draw_split_rank(s32 index, s32 x, s32 y) {
    FontSprite sprite;
    s32 rank;
    s32 n;
    s32 suffix;
    BOOL th;

    if (!(g_enemy_ctrl_work.screen_flags[camera_get_current_view()] & ENEMY_CTRL_SCREEN_RANK)) {
        return;
    }
    rank = car_get_course_rank(index) + 1;
    {
        /* .rodata 0x5D70 */
        u32 suffixes[4] = {BITMAP_ID(0x94, 0x08), BITMAP_ID(0x94, 0x04), BITMAP_ID(0x94, 0x06), BITMAP_ID(0x94, 0x09)};

        font_print_reset();
        font_print_set_font(12);
        font_print_set_scale(0.72727275f, 0.73214287f);
        font_print_set_pos((f32)x, (f32)y);
        font_printf("%1d", rank);

        sprite = g_font_sprite_default;
        /* 11th to 20th (and 111th..) and the numbers ending in 0 or 4-9 take "th" */
        n = rank % 100;
        th = FALSE;
        if (n >= 10 && n <= 20) {
            th = TRUE;
        }
        if (th) {
            suffix = 3;
        } else {
            th = FALSE;
            if (n % 10 >= 4 || n % 10 == 0) {
                th = TRUE;
            }
            if (th) {
                suffix = 3;
            } else {
                suffix = n % 10 - 1;
            }
        }
        sprite.id = suffixes[suffix];
        sprite.x = (f32)(x + 34);
        sprite.y = (f32)(y + 29);
        sprite_put(&sprite);
    }
}

/* The placing panel of a linked race (hud_draw_link_view, at 24, 412): the placing of machine `index` and the
 * number of racers, like hud_draw_rank but smaller, at x, y. */
/* @orig main_rel 0x000CA690 */
void hud_draw_link_rank(s32 index, s32 x, s32 y) {
    FontSprite sprite;
    s32 rank;
    s32 total;

    if (!(g_enemy_ctrl_work.screen_flags[camera_get_current_view()] & ENEMY_CTRL_SCREEN_RANK)) {
        return;
    }
    rank = car_get_course_rank(index) + 1;
    font_print_reset();
    font_print_set_font(12);
    font_print_set_pos((f32)x, (f32)y);
    font_print_set_scale(0.8181818f, 0.78571427f);
    font_print_set_gap(2.0f, 0.0f);
    font_print_set_fit_viewport(1);
    font_printf("%02d", rank);

    total = game_get_ranked_racer_num();
    font_print_reset();
    font_print_set_font(13);
    font_print_set_pos((f32)(x + 92), (f32)(y + 26));
    font_print_set_fit_viewport(1);
    font_printf("%02d", total);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x94, 0x29);
    sprite.x = (f32)(x + 78);
    sprite.y = (f32)(y + 26);
    sprite_put_viewport(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x94, 0x05);
    sprite.x = (f32)(x + 78);
    sprite.y = (f32)(y + 13);
    sprite_put_viewport(&sprite);
}

/* The spare machines left (bottom left, two digits). `index` is not used. */
/* @orig main_rel 0x000CA8FC */
void hud_draw_spare_machines(s32 index) {
    u32 digits[10] = {BITMAP_ID(0x94, 0x40), BITMAP_ID(0x94, 0x41), BITMAP_ID(0x94, 0x42), BITMAP_ID(0x94, 0x43),
                      BITMAP_ID(0x94, 0x44), BITMAP_ID(0x94, 0x45), BITMAP_ID(0x94, 0x46), BITMAP_ID(0x94, 0x47),
                      BITMAP_ID(0x94, 0x48), BITMAP_ID(0x94, 0x49)};
    FontSprite sprite;
    s32 spare;
    s32 i;
    s32 offset;

    (void)index;
    spare = game_get_spare_machines();
    if (spare == -1) {
        return;
    }
    if (!(g_enemy_ctrl_work.screen_flags[camera_get_current_view()] & ENEMY_CTRL_SCREEN_SPARE)) {
        return;
    }
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x94, 0x2D);
    sprite.x = 24.0f;
    sprite.y = 432.0f;
    sprite_put_viewport(&sprite);

    sprite = g_font_sprite_default;
    sprite.y = 432.0f;
    for (i = 0, offset = 0; i <= 1; i++, offset += 22) {
        s32 power = (s32)msl_pow(10.0, (f64)i);

        sprite.id = digits[(spare / power) % 10];
        sprite.x = (f32)(64 - offset);
        sprite_put_viewport(&sprite);
        /* the digit's outline */
        sprite.id = BITMAP_ID(0x94, 0x30);
        sprite.z += 0.01f;
        sprite_put_viewport(&sprite);
    }
}

/* The machines machine `index` has destroyed (up to 30; right edge, below the lap times when they are
 * shown): an icon per ten, then an icon per one. `x` is not used (616 is). */
/* @orig main_rel 0x000CAB38 */
void hud_draw_ko_count(s32 index, s32 x, s32 dy) {
    FontSprite sprite;
    s32 count;
    s32 y;
    s32 n;
    s32 i;
    s32 offset;

    (void)x;
    count = car_get_ko_count(index);
    if (!(g_enemy_ctrl_work.screen_flags[camera_get_current_view()] & ENEMY_CTRL_SCREEN_KO_COUNT)) {
        return;
    }
    if (g_enemy_ctrl_work.screen_flags[camera_get_current_view()] & ENEMY_CTRL_SCREEN_LAP_TIMES) {
        f32 progress;

        /* the lap times list grows downwards while a new lap time comes in */
        if (race_msg_get_progress(camera_get_current_view()) < 0.0f) {
            progress = 0.0f;
        } else if (race_msg_get_progress(camera_get_current_view()) > 4.0f) {
            progress = 4.0f;
        } else {
            progress = race_msg_get_progress(camera_get_current_view());
        }
        y = (s32)((f32)dy + (150.0f + 22.0f * progress));
    } else {
        y = dy + 108;
    }

    sprite = g_font_sprite_default;
    sprite.y = (f32)y;
    if (count > 30) {
        count = 30;
    }
    n = count / 10;
    if (n > 0) {
        sprite.id = BITMAP_ID(0x94, 0x0D);
        for (i = 0, offset = 0; i < n; i++, offset += 18) {
            sprite.x = (f32)(616 - offset);
            sprite.flags = 7; /* right edge at x */
            sprite_put_viewport(&sprite);
        }
        sprite.y += 23.0f;
    }
    n = count % 10;
    sprite.id = BITMAP_ID(0x94, 0x0E);
    for (i = 0, offset = 0; i < n; i++, offset += 17) {
        sprite.x = (f32)(616 - offset);
        sprite.flags = 7;
        sprite_put_viewport(&sprite);
    }
}

/* The speed of machine `index` (bottom right, km/h). */
/* @orig main_rel 0x000CADC4 */
void hud_draw_speed(s32 index) {
    FontSprite sprite;
    s32 speed = (s32)car_get_speed(index);

    if (!(g_enemy_ctrl_work.screen_flags[camera_get_current_view()] & ENEMY_CTRL_SCREEN_SPEED)) {
        return;
    }
    font_print_reset();
    font_print_set_font(15);
    font_print_set_pos(484.0f, 424.0f);
    font_print_set_gap(2.0f, 0.0f);
    font_print_set_fit_viewport(1);
    font_printf("%4d", speed);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x94, 0x01);
    sprite.x = 588.0f;
    sprite.y = 443.0f;
    sprite_put_viewport(&sprite);
}

/* The speed of machine `index` in a view of the split screen (an element of hud_draw_split_view; km/h, at x, y). */
/* @orig main_rel 0x000CAEBC */
void hud_draw_split_speed(s32 index, s32 x, s32 y) {
    FontSprite sprite;
    s32 speed = (s32)car_get_speed(index);

    if (!(g_enemy_ctrl_work.screen_flags[camera_get_current_view()] & ENEMY_CTRL_SCREEN_SPEED)) {
        return;
    }
    font_print_reset();
    font_print_set_font(15);
    font_print_set_pos((f32)x, (f32)y);
    font_print_set_scale(0.6666667f, 0.6875f);
    font_print_set_gap(1.0f, 0.0f);
    font_printf("%4d", speed);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x94, 0x01);
    sprite.x = (f32)(x + 69);
    sprite.y = (f32)(y + 10);
    sprite_put(&sprite);
}

/* The times of the laps driven on the current screen (right edge, below the current lap time; the last four):
 * the best lap is yellow (a lap that stops being the best one fades back to white), the newest lap fades in,
 * and when a fifth lap comes in the oldest one shrinks away. */
/* @orig main_rel 0x000CB028 */
void hud_draw_lap_times(s32 x, s32 y) {
    GXColor last_color = {0xFF, 0xFF, 0xFF, 0x00};
    HudTimeDraw draw;
    RaceMsg* msg;
    HudLapTime* laps;
    f32 first_fade = 1.0f;
    f32 last_fade;
    f32 first_step;
    u32 last_time;
    s32 count;
    s32 first;
    s32 last;
    s32 i;

    if (!(g_enemy_ctrl_work.screen_flags[camera_get_current_view()] & ENEMY_CTRL_SCREEN_LAP_TIMES)) {
        return;
    }
    msg = race_msg_get(camera_get_current_view());
    laps = &s_hud_lap_times[camera_get_current_view()];
    last_fade = 1.0f - (f32)msg->lap_timer / 15.0f;
    count = msg->lap;
    if (count < 1) {
        return;
    }
    if (count > 4) {
        first = count - 4;
        if (laps->scroll_timer != 0) {
            last_fade = 1.0f;
            first--;
            first_fade = (f32)laps->scroll_timer / 15.0f;
        }
        count = 4;
    } else {
        first = 0;
    }

    draw.x = (f32)x;
    draw.y = (f32)y;
    draw.scale_x = 0.7f;
    draw.scale_y = 0.8f;
    draw.fade = 1.0f;
    draw.lap = -1;
    draw.color_add.r = 0x00;
    draw.color_add.g = 0x00;
    draw.color_add.b = 0x00;
    draw.color_add.a = 0x00;
    draw.color.r = 0xFF;
    draw.color.g = 0xFF;
    draw.color.b = 0xFF;
    draw.color.a = 0x00;
    if (laps->scroll_timer != 0) {
        laps->scroll_timer--;
    }

    /* the newest lap */
    last = count + first - 1;
    last_time = msg->lap_times[last % RACE_MSG_LAP_NUM];
    if (last_time == laps->best_time) {
        if (laps->best_index != last) {
            laps->prev_best_index = laps->best_index;
            laps->best_flash_timer = 60;
            laps->best_index = (u8)last;
        }
        last_color.r = 0xFF;
        last_color.g = 0xFF;
        last_color.b = 0x00;
        last_color.a = 0x00;
    }

    /* the laps before it */
    draw.lap = first;
    first_step = 22.0f * first_fade;
    for (i = 0; i < count - 1; i++) {
        s32 lap = i + first;

        draw.time = msg->lap_times[lap % RACE_MSG_LAP_NUM];
        if (i == 0) {
            draw.scale_y = first_fade;
        } else {
            draw.scale_y = 1.0f;
        }
        draw.scale_y *= 0.8f;
        if (laps->best_index == lap) {
            draw.color.r = 0xFF;
            draw.color.g = 0xFF;
            draw.color.b = 0x00;
            draw.color.a = 0x00;
        } else if (laps->prev_best_index == lap && laps->best_flash_timer != 0) {
            draw.color.r = 0xFF;
            draw.color.g = 0xFF;
            draw.color.b = (u8)(s32)((1.0f - (f32)laps->best_flash_timer / 60.0f) * 255.0f);
        } else {
            draw.color.r = 0xFF;
            draw.color.g = 0xFF;
            draw.color.b = 0xFF;
            draw.color.a = 0x00;
        }
        hud_draw_time(&draw);
        if (i == 0) {
            draw.y += first_step;
        } else {
            draw.y += 22.0f;
        }
        draw.lap++;
    }
    if (laps->best_flash_timer != 0) {
        laps->best_flash_timer--;
    }
    draw.time = last_time;
    draw.color = last_color;
    draw.fade = last_fade;
    hud_draw_time(&draw);
}

/* A new lap on screen `view` (game.c): the oldest of the listed lap times shrinks away (hud_draw_lap_times). */
/* @orig main_rel 0x000CB404 */
void hud_start_lap_scroll(u8 view) { s_hud_lap_times[view].scroll_timer = 15; }

/* The time of the current lap of screen `view` (right edge): label and time; for the first second of every lap
 * but the first it flashes white. */
/* @orig main_rel 0x000CB424 */
void hud_draw_lap_time(s32 x, s32 y, s32 view) {
    HudLapTime* lap = &s_hud_lap_times[view];
    FontSprite sprite;
    HudTimeDraw draw;

    if (!(g_enemy_ctrl_work.screen_flags[camera_get_current_view()] & ENEMY_CTRL_SCREEN_LAP_TIMES)) {
        return;
    }
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x94, 0x02);
    sprite.x = 560.0f;
    sprite.y = (f32)y;
    sprite_put_viewport(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x94, 0x0A);
    sprite.x = 586.0f;
    sprite.y = (f32)y;
    sprite_put_viewport(&sprite);

    draw.x = (f32)x;
    draw.y = (f32)(y + 14);
    draw.scale_x = 0.7f;
    draw.scale_y = 0.8f;
    draw.fade = 1.0f;
    draw.lap = -1;
    draw.color_add.r = 0x00;
    draw.color_add.g = 0x00;
    draw.color_add.b = 0x00;
    draw.color_add.a = 0x00;
    draw.color.r = 0xFF;
    draw.color.g = 0xFF;
    draw.color.b = 0xFF;
    draw.color.a = 0x00;
    draw.time = lap->time;
    if (lap->best_time != 0 && (lap->time & 0xFFFFF000u) == 0) {
        f32 t = (f32)(lap->time & 0xFFF) / 1000.0f;
        f32 outline = 2.0f * t;
        u8 white = (u8)(s32)(255.0f * (1.0f - t));

        draw.color_add.r = white;
        draw.color_add.g = white;
        draw.color_add.b = white;
        if (outline > 1.0f) {
            outline = 1.0f;
        }
        draw.color.a = (u8)(s32)(255.0f * (1.0f - outline));
    }
    hud_draw_time(&draw);
}

/* Draws a time with the digit images, right-aligned at draw->x (mapped onto the viewport): the lap number
 * (draw->lap + 1, one or two digits; none with -1), a gap, minutes, ', seconds, ", milliseconds; every
 * character gets an outline on top whose opacity is 1 - draw->color.a / 255. */
/* @orig main_rel 0x000CB6D8 */
void hud_draw_time(const HudTimeDraw* draw) {
    u32 digits[10] = {BITMAP_ID(0x94, 0x40), BITMAP_ID(0x94, 0x41), BITMAP_ID(0x94, 0x42), BITMAP_ID(0x94, 0x43),
                      BITMAP_ID(0x94, 0x44), BITMAP_ID(0x94, 0x45), BITMAP_ID(0x94, 0x46), BITMAP_ID(0x94, 0x47),
                      BITMAP_ID(0x94, 0x48), BITMAP_ID(0x94, 0x49)};
    /* the width of each character position (lap tens, lap units, gap, minutes, ', seconds, ", milliseconds) */
    f32 widths[12] = {22.0f, 16.0f, 25.0f, 22.0f, 22.0f, 10.0f, 22.0f, 22.0f, 10.0f, 22.0f, 22.0f, 22.0f};
    FontSprite sprite;
    s32 lap;
    u32 time;
    s32 first;
    s32 lap_number;
    u32 min;
    u32 sec;
    u32 msec;
    s32 i;

    lap = draw->lap;
    time = draw->time;
    first = 0;
    sprite = g_font_sprite_default;
    sprite.x = sprite_viewport_x(draw->x);
    sprite.y = sprite_viewport_y(draw->y);
    sprite.scale_x = draw->fade * draw->scale_x * ((camera_get_view_num() == 1) ? 1.0f : 0.8f);
    sprite.scale_y = draw->scale_y * ((camera_get_view_num() == 1) ? 1.0f : 0.8f);
    sprite.flags = 5;
    sprite.alpha = draw->fade;
    sprite.color_add = draw->color_add;
    if (camera_get_view_num() > 1) {
        if (camera_get_current_view() & 1) {
            sprite.x -= 9.0f;
        } else {
            sprite.x += 5.0f;
        }
    }
    if (lap == -1) {
        first = 3;
    } else if (lap < 9) {
        first = 1;
    }

    lap_number = lap + 1;
    min = (time >> 20) & 0xFF;
    sec = (time >> 12) & 0xFF;
    msec = time & 0xFFF;
    for (i = 11; i >= first; i--) {
        sprite.x -= draw->scale_x * (draw->fade * widths[i]) * ((camera_get_view_num() == 1) ? 1.0f : 0.8f);
        if (i == 2) {
            continue;
        }
        sprite.color = draw->color;
        switch (i) {
        case 0:
            sprite.id = digits[(lap_number / 10) % 10];
            sprite.color.r = 0xFF;
            sprite.color.g = 0xFF;
            sprite.color.b = 0xFF;
            sprite.color.a = 0x00;
            break;
        case 1:
            sprite.id = digits[lap_number % 10];
            sprite.color.r = 0xFF;
            sprite.color.g = 0xFF;
            sprite.color.b = 0xFF;
            sprite.color.a = 0x00;
            break;
        case 3:
            sprite.id = digits[min / 10];
            break;
        case 4:
            sprite.id = digits[min % 10];
            break;
        case 5:
            sprite.id = BITMAP_ID(0x94, 0x3E); /* ' */
            break;
        case 6:
            sprite.id = digits[sec / 10];
            break;
        case 7:
            sprite.id = digits[sec % 10];
            break;
        case 8:
            sprite.id = BITMAP_ID(0x94, 0x3F); /* " */
            break;
        case 9:
            sprite.id = digits[msec / 100];
            break;
        case 10:
            sprite.id = digits[(msec / 10) % 10];
            break;
        case 11:
            sprite.id = digits[msec % 10];
            break;
        default:
            sprite.id = BITMAP_ID(0x94, 0x40);
            break;
        }
        sprite.alpha = draw->fade;
        sprite_put(&sprite);
        if (sprite.id == BITMAP_ID(0x94, 0x3E) || sprite.id == BITMAP_ID(0x94, 0x3F)) {
            sprite.z += 0.01f;
            sprite.id = BITMAP_ID(0x94, 0x2F);
            sprite.color.r = 0xFF;
            sprite.color.g = 0xFF;
            sprite.color.b = 0xFF;
            sprite.color.a = 0x00;
            sprite.alpha = 1.0f - (f32)draw->color.a / 255.0f;
            sprite_put_viewport(&sprite);
        } else {
            sprite.z += 0.01f;
            sprite.id = BITMAP_ID(0x94, 0x30);
            sprite.color.r = 0xFF;
            sprite.color.g = 0xFF;
            sprite.color.b = 0xFF;
            sprite.color.a = 0x00;
            sprite.alpha = 1.0f - (f32)draw->color.a / 255.0f;
            sprite_put_viewport(&sprite);
        }
    }
}

/* The race time (right edge, top) with the digit images: minutes ' seconds " milliseconds, every digit with
 * its outline. */
/* @orig main_rel 0x000CBC24 */
void hud_draw_race_time(s32 x, s32 y, s32 min, s32 sec, s32 msec) {
    u32 digits[10] = {BITMAP_ID(0x94, 0x40), BITMAP_ID(0x94, 0x41), BITMAP_ID(0x94, 0x42), BITMAP_ID(0x94, 0x43),
                      BITMAP_ID(0x94, 0x44), BITMAP_ID(0x94, 0x45), BITMAP_ID(0x94, 0x46), BITMAP_ID(0x94, 0x47),
                      BITMAP_ID(0x94, 0x48), BITMAP_ID(0x94, 0x49)};
    FontSprite sprite;

    if (!(g_enemy_ctrl_work.screen_flags[camera_get_current_view()] & ENEMY_CTRL_SCREEN_RACE_TIME)) {
        return;
    }
    sprite = g_font_sprite_default;
    sprite.y = (f32)(y + 14);
    sprite.x = (f32)x;
    sprite.id = digits[(min / 10) % 10];
    sprite_put_viewport(&sprite);
    sprite.id = BITMAP_ID(0x94, 0x30);
    sprite.z += 0.01f;
    sprite_put_viewport(&sprite);

    sprite.x = (f32)(x + 22);
    sprite.id = digits[min % 10];
    sprite_put_viewport(&sprite);
    sprite.id = BITMAP_ID(0x94, 0x30);
    sprite.z += 0.01f;
    sprite_put_viewport(&sprite);

    sprite.x = (f32)(x + 44);
    sprite.id = BITMAP_ID(0x94, 0x3E); /* ' */
    sprite_put_viewport(&sprite);
    sprite.id = BITMAP_ID(0x94, 0x2F);
    sprite.z += 0.01f;
    sprite_put_viewport(&sprite);

    sprite.x = (f32)(x + 54);
    sprite.id = digits[(sec / 10) % 10];
    sprite_put_viewport(&sprite);
    sprite.id = BITMAP_ID(0x94, 0x30);
    sprite.z += 0.01f;
    sprite_put_viewport(&sprite);

    sprite.x = (f32)(x + 78);
    sprite.id = digits[sec % 10];
    sprite_put_viewport(&sprite);
    sprite.id = BITMAP_ID(0x94, 0x30);
    sprite.z += 0.01f;
    sprite_put_viewport(&sprite);

    sprite.x = (f32)(x + 98);
    sprite.id = BITMAP_ID(0x94, 0x3F); /* " */
    sprite_put_viewport(&sprite);
    sprite.id = BITMAP_ID(0x94, 0x2F);
    sprite.z += 0.01f;
    sprite_put_viewport(&sprite);

    sprite.x = (f32)(x + 108);
    sprite.id = digits[(msec / 100) % 10];
    sprite_put_viewport(&sprite);
    sprite.id = BITMAP_ID(0x94, 0x30);
    sprite.z += 0.01f;
    sprite_put_viewport(&sprite);

    sprite.x = (f32)(x + 130);
    sprite.id = digits[(msec / 10) % 10];
    sprite_put_viewport(&sprite);
    sprite.id = BITMAP_ID(0x94, 0x30);
    sprite.z += 0.01f;
    sprite_put_viewport(&sprite);

    sprite.x = (f32)(x + 152);
    sprite.id = digits[msec % 10];
    sprite_put_viewport(&sprite);
    sprite.id = BITMAP_ID(0x94, 0x30);
    sprite.z += 0.01f;
    sprite_put_viewport(&sprite);

    /* the label */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x94, 0x0A);
    sprite.x = 586.0f;
    sprite.y = (f32)y;
    sprite_put_viewport(&sprite);
}

/* An element of the split-screen HUD (hud_draw_split_view's table) that draws nothing. */
/* @orig main_rel 0x000CC27C */
void hud_draw_split_none(s32 index, s32 x, s32 y) {
    (void)index;
    (void)x;
    (void)y;
}

/* The lap counter ("lap / laps", top middle); with ten laps or more both numbers get two digits and the
 * first digit is narrower. The outlines go through sprite_put (not mapped onto the viewport). */
/* @orig main_rel 0x000CC280 */
void hud_draw_lap_count(s32 x, s32 y, s32 lap, s32 laps) {
    u32 digits[10] = {BITMAP_ID(0x94, 0x40), BITMAP_ID(0x94, 0x41), BITMAP_ID(0x94, 0x42), BITMAP_ID(0x94, 0x43),
                      BITMAP_ID(0x94, 0x44), BITMAP_ID(0x94, 0x45), BITMAP_ID(0x94, 0x46), BITMAP_ID(0x94, 0x47),
                      BITMAP_ID(0x94, 0x48), BITMAP_ID(0x94, 0x49)};
    FontSprite sprite;

    if (!(g_enemy_ctrl_work.screen_flags[camera_get_current_view()] & ENEMY_CTRL_SCREEN_LAP_COUNT)) {
        return;
    }
    if (laps < 10) {
        sprite = g_font_sprite_default;
        sprite.x = (f32)x;
        sprite.id = digits[lap % 10];
        sprite.y = (f32)y;
        sprite_put_viewport(&sprite);
        sprite.id = BITMAP_ID(0x94, 0x30);
        sprite.z += 0.01f;
        sprite_put(&sprite);

        sprite.x = (f32)(x + 22);
        sprite.y = (f32)y;
        sprite.id = BITMAP_ID(0x94, 0x1E); /* / */
        sprite_put_viewport(&sprite);

        sprite.id = digits[laps % 10];
        sprite.x = (f32)(x + 34);
        sprite.y = (f32)y;
        sprite_put_viewport(&sprite);
        sprite.id = BITMAP_ID(0x94, 0x30);
        sprite.z += 0.01f;
        sprite_put(&sprite);

        sprite.x = (f32)(x + 30);
        sprite.y = (f32)(y + 26);
        sprite.id = BITMAP_ID(0x94, 0x02); /* the label */
        sprite_put_viewport(&sprite);
    } else {
        sprite = g_font_sprite_default;
        sprite.scale_x *= 0.8f;
        sprite.id = digits[lap / 10];
        sprite.x = (f32)(x - 16);
        sprite.y = (f32)y;
        sprite_put_viewport(&sprite);
        sprite.id = BITMAP_ID(0x94, 0x30);
        sprite.z += 0.01f;
        sprite_put(&sprite);

        sprite.id = digits[lap % 10];
        sprite.x = (f32)(x + 1);
        sprite.y = (f32)y;
        sprite_put_viewport(&sprite);
        sprite.id = BITMAP_ID(0x94, 0x30);
        sprite.z += 0.01f;
        sprite_put(&sprite);

        sprite.x = (f32)(x + 20);
        sprite.y = (f32)y;
        sprite.id = BITMAP_ID(0x94, 0x1E);
        sprite_put_viewport(&sprite);

        sprite.id = digits[laps / 10];
        sprite.x = (f32)(x + 31);
        sprite.y = (f32)y;
        sprite_put_viewport(&sprite);
        sprite.id = BITMAP_ID(0x94, 0x30);
        sprite.z += 0.01f;
        sprite_put(&sprite);

        sprite.id = digits[laps % 10];
        sprite.x = (f32)(x + 48);
        sprite.y = (f32)y;
        sprite_put_viewport(&sprite);
        sprite.id = BITMAP_ID(0x94, 0x30);
        sprite.z += 0.01f;
        sprite_put(&sprite);

        sprite.id = BITMAP_ID(0x94, 0x02);
        sprite.x = (f32)(x + 41);
        sprite.y = (f32)(y + 26);
        sprite.scale_x = 1.0f;
        sprite_put_viewport(&sprite);
    }
}

/* Puts `sprite` scaled to width x height pixels (the split-screen HUD). */
static inline void hud_put_sized(FontSprite* sprite, f32 width, f32 height) {
    sprite->scale_x *= width / (f32)bitmap_get_width(sprite->id);
    sprite->scale_y *= height / (f32)bitmap_get_height(sprite->id);
    sprite_put(sprite);
}

/* The lap counter of a view of the split screen (an element of hud_draw_split_view, at x, y): like
 * hud_draw_lap_count with the digits 16 x 20 pixels; with ten laps or more both numbers get two digits. */
/* @orig main_rel 0x000CC8E4 */
void hud_draw_split_lap_count(s32 index, s32 x, s32 y) {
    /* .rodata 0x5EE8 */
    u32 digits[10] = {BITMAP_ID(0x94, 0x40), BITMAP_ID(0x94, 0x41), BITMAP_ID(0x94, 0x42), BITMAP_ID(0x94, 0x43),
                      BITMAP_ID(0x94, 0x44), BITMAP_ID(0x94, 0x45), BITMAP_ID(0x94, 0x46), BITMAP_ID(0x94, 0x47),
                      BITMAP_ID(0x94, 0x48), BITMAP_ID(0x94, 0x49)};
    CarCourse* course = car_get_course(index);
    FontSprite sprite;
    s32 lap;
    s32 laps;

    if (course == NULL) {
        return; /* port: the console reads the lap through the NULL pointer (hud_draw_split_view only draws the
                   views that follow a machine) */
    }
    lap = course->laps_done + 1;
    laps = game_get_laps();
    if (!(g_enemy_ctrl_work.screen_flags[camera_get_current_view()] & ENEMY_CTRL_SCREEN_LAP_COUNT)) {
        return;
    }
    if (laps < 10) {
        sprite = g_font_sprite_default;
        sprite.x = (f32)(x + 3);
        sprite.id = digits[lap % 10];
        sprite.y = (f32)y;
        hud_put_sized(&sprite, 16.0f, 20.0f);
        sprite.id = BITMAP_ID(0x94, 0x30); /* the digit's outline */
        sprite.z += 0.01f;
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.x = (f32)(x + 18);
        sprite.y = (f32)y;
        sprite.id = BITMAP_ID(0x94, 0x1E); /* / */
        hud_put_sized(&sprite, 10.0f, 20.0f);

        sprite = g_font_sprite_default;
        sprite.x = (f32)(x + 28);
        sprite.id = digits[laps % 10];
        sprite.y = (f32)y;
        hud_put_sized(&sprite, 16.0f, 20.0f);
        sprite.id = BITMAP_ID(0x94, 0x30);
        sprite.z += 0.01f;
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.x = (f32)(x + 45);
        sprite.y = (f32)(y + 9);
        sprite.id = BITMAP_ID(0x94, 0x02); /* the label */
        sprite_put(&sprite);
    } else {
        sprite = g_font_sprite_default;
        sprite.id = digits[lap / 10];
        sprite.x = (f32)(x - 29);
        sprite.y = (f32)y;
        hud_put_sized(&sprite, 16.0f, 20.0f);
        sprite.id = BITMAP_ID(0x94, 0x30);
        sprite.z += 0.01f;
        sprite_put(&sprite);

        /* the second digit keeps the scale and the outline's z of the first */
        sprite.id = digits[lap % 10];
        sprite.x = (f32)(x - 13);
        sprite.y = (f32)y;
        sprite_put(&sprite);
        sprite.id = BITMAP_ID(0x94, 0x30);
        sprite.z += 0.01f;
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.x = (f32)(x + 2);
        sprite.y = (f32)y;
        sprite.id = BITMAP_ID(0x94, 0x1E);
        hud_put_sized(&sprite, 10.0f, 20.0f);

        sprite = g_font_sprite_default;
        sprite.id = digits[laps / 10];
        sprite.x = (f32)(x + 12);
        sprite.y = (f32)y;
        hud_put_sized(&sprite, 16.0f, 20.0f);
        sprite.id = BITMAP_ID(0x94, 0x30);
        sprite.z += 0.01f;
        sprite_put(&sprite);

        sprite.id = digits[laps % 10];
        sprite.x = (f32)(x + 28);
        sprite.y = (f32)y;
        sprite_put(&sprite);
        sprite.id = BITMAP_ID(0x94, 0x30);
        sprite.z += 0.01f;
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.x = (f32)(x + 45);
        sprite.y = (f32)(y + 9);
        sprite.id = BITMAP_ID(0x94, 0x02);
        sprite_put(&sprite);
    }
}

/* The player tag of a view of the split screen (an element of hud_draw_split_view, at x, y): the view's cell of
 * the 2 x 2 sheet BITMAP_ID(0x94, 0x21) (24 x 20 pixels each, one per player) and image BITMAP_ID(0x94, 0x22)
 * centred on it. `index` is not used. */
/* @orig main_rel 0x000CD36C */
void hud_draw_split_player_tag(s32 index, s32 x, s32 y) {
    FontSprite sprite;
    u8 view = camera_get_current_view();

    (void)index;
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x94, 0x21);
    sprite_grid_set(0, 0, 24, 20, 2, 2);
    sprite.x = (f32)x;
    sprite.y = (f32)y;
    sprite.z = 10.0f;
    sprite_set_grid_cell(&sprite, sprite.id, (s16)(view % 2), (s16)(view / 2));
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x94, 0x22);
    sprite.x = (f32)(x + 12);
    sprite.y = (f32)(y + 10);
    sprite.z = 20.0f;
    sprite.flags = 0xA; /* centred on x, y */
    sprite_put(&sprite);
}

/* The wrong-way warning: when machine `index` has just turned to drive the wrong way, a blinking sign
 * (a sprite object, hud_wrong_way_update) in the middle of its view. */
/* @orig main_rel 0x000CD51C */
void hud_draw_wrong_way(s32 index) {
    CarCourse* course;
    SpriteObj* obj;

    if (!(g_enemy_ctrl_work.screen_flags[camera_get_current_view()] & ENEMY_CTRL_SCREEN_WRONG_WAY)) {
        return;
    }
    course = car_get_course(index);
    if (course == NULL) {
        return;
    }
    if (course->wrong_way == 0) {
        return;
    }
    if (course->wrong_way_changed == 0) {
        return;
    }
    obj = sprite_obj_alloc();
    if (obj == NULL) {
        return;
    }
    obj->sprite.id = BITMAP_ID(0x94, 0x35);
    obj->sprite.x = 320.0f;
    obj->sprite.y = 240.0f;
    obj->sprite.z = 999.0f;
    obj->sprite.scale_x *= (camera_get_view_num() == 1) ? 1.0f : 0.8f;
    obj->sprite.scale_y *= (camera_get_view_num() == 1) ? 1.0f : 0.8f;
    obj->sprite.flags = 0xA;
    obj->sprite.color.r = 0xFF;
    obj->sprite.color.g = 0x88;
    obj->sprite.color.b = 0x33;
    obj->sprite.color.a = 0xFF;
    if (camera_get_view_num() == 1 && g_sprite_wide_enabled != 0) {
        obj->sprite.flags |= SPRITE_FLAG_WIDE;
        obj->sprite.wide_center_x = (f32)g_sprite_wide_center_x;
    }
    obj->frames = 0;
    obj->update = hud_wrong_way_update;
    obj->index = index;
    obj->sprite.x = sprite_viewport_x(obj->sprite.x);
    obj->sprite.y = sprite_viewport_y(obj->sprite.y);
}

/* Update of the wrong-way sign (hud_draw_wrong_way; SpriteObj.index: the machine): on for 30 frames, off for 30;
 * freed when the machine is reset (Car.respawn_timer) or, every second, when it no longer drives the wrong way or
 * has one of CAR_FLAG_NO_INPUT, CAR_FLAG_OFF_COURSE, CAR_FLAG_FINISHED, CAR_FLAG_RACE_OVER. */
/* @orig main_rel 0x000CD6C0 */
void hud_wrong_way_update(SpriteObj* obj) {
    s32 next = obj->frames + 1;

    if (next > 59) {
        obj->frames = 0;
    } else {
        obj->frames = (next < 0) ? 59 : next;
    }
    if (obj->frames < 30) {
        obj->sprite.alpha = 1.0f;
    } else {
        obj->sprite.alpha = 0.0f;
    }
    if (car_get_respawn_timer(obj->index) != 0) {
        obj->sprite.alpha = 0.0f;
        obj->active = 0;
    }
    if (obj->frames == 30) {
        s32 index = obj->index;
        CarCourse* course = car_get_course(index);

        if (course != NULL) {
            if (course->wrong_way == 0) {
                obj->active = 0;
            }
            if (car_get_flags(index) &
                (CAR_FLAG_NO_INPUT | CAR_FLAG_OFF_COURSE | CAR_FLAG_FINISHED | CAR_FLAG_RACE_OVER)) {
                obj->active = 0;
            }
        }
    }
}

/* The course-out sign of a linked race (hud_draw_link_view): while machine `index` is being put back onto the
 * course (Car.respawn_timer counts down from 180 after it fell off; drawn between 169 and 21) image BITMAP_ID(0x94,
 * 0x0C) in the middle of the view, cut into 13 strips of 1/13 of its height, 4 pixels apart. Each strip flies in one
 * frame after the one above it (stretched from its left or right edge, the upper six from the other side than
 * the lower seven), stays, and shrinks away again at the end. */
/* @orig main_rel 0x000CD7BC */
void hud_draw_course_out(s32 index) {
    FontSprite sprite;
    s32 timer;
    s32 t;
    s32 i;

    if (car_get_flags(index) & (CAR_FLAG_RACE_OVER | CAR_FLAG_FINISHED | CAR_FLAG_NO_INPUT)) {
        return;
    }
    timer = car_get_respawn_timer(index);
    if (timer <= 20 || timer >= 170) {
        return;
    }
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x94, 0x0C);
    sprite.z = 999.0f;
    sprite.scale_x *= (camera_get_view_num() == 1) ? 1.0f : 0.8f;
    sprite.scale_y *= (camera_get_view_num() == 1) ? 1.0f : 0.8f; /* overwritten in the loop */
    t = timer - 20;
    sprite.alpha = 0.0f;
    for (i = 0; i < 13; i++) {
        s32 k;

        sprite.scale_y = 1.0f;
        k = t - i;
        if (i < 6) {
            if (k > 0 && k < 10) {
                sprite.flags = 9; /* left edge at x */
                sprite.x = 320.0f - (f32)(bitmap_get_width(sprite.id) / 2);
            } else {
                sprite.flags = 11; /* right edge at x */
                sprite.x = 320.0f + (f32)(bitmap_get_width(sprite.id) / 2);
            }
        } else {
            if (k > 0 && k < 10) {
                sprite.flags = 11;
                sprite.x = 320.0f + (f32)(bitmap_get_width(sprite.id) / 2);
            } else {
                sprite.flags = 9;
                sprite.x = 320.0f - (f32)(bitmap_get_width(sprite.id) / 2);
            }
        }
        sprite.y = (f32)(i * 4) + (240.0f - (f32)(bitmap_get_height(sprite.id) / 2));
        if (k > 0 && k < 10) {
            /* the width keeps growing from strip to strip */
            sprite.scale_x *= mathutil_sqrt(10.0f / (f32)(k + 1));
            sprite.alpha = (f32)k / 10.0f;
        } else if (k > 130 && k < 150) {
            sprite.scale_x *= mathutil_sqrt(20.0f / (f32)(151 - k));
            sprite.alpha = (f32)(150 - k) / 20.0f;
        } else if (k >= 10 && k <= 130) {
            sprite.scale_x = 1.0f;
            sprite.alpha = 1.0f;
        } else if (k <= 0 || k >= 150) {
            sprite.alpha = 0.0f;
        }
        sprite.scale_y *= 0.07692308f; /* 1/13 */
        sprite.v0 = (f32)i / 13.0f;
        sprite.v1 = (f32)(i + 1) / 13.0f;
        sprite_put(&sprite);
    }
}

/* The story mode's mission displays (g_story_links, set by the story script): the objects collected (left of
 * total, a digit pops in when it changes), the speed against the speed to keep (a gauge and the numbers) and
 * the distance left to drive (bigger below 1000). Also the time limit (hud_draw_time_limit). */
/* @orig main_rel 0x000CDC8C */
void hud_draw_story_mission(void) {
    FontSprite sprite;
    s32 arg;

    arg = 0;
    if (g_story_links.timer != NULL) {
        arg = *g_story_links.timer;
    }
    hud_draw_time_limit(arg);

    /* the objects collected */
    if (g_enemy_ctrl_work.screen_flags[camera_get_current_view()] & ENEMY_CTRL_SCREEN_STORY_OBJECTS) {
        s8 total;
        s8 left;
        s8 shown;
        f32 pop;
        s32 digit;

        if (camera_get_view_num() == 1) {
            sprite_set_wide_center(160);
        }
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0xBA, 0x0D);
        sprite.x = 108.0f;
        sprite.y = 24.0f;
        sprite_put(&sprite);

        total = (s8)phys_get_count(1);
        left = (s8)(total - phys_get_remaining_count(1));
        pop = 1.0f;
        shown = left;
        if (g_story_links.timer != NULL && *g_story_links.timer > 0) {
            shown = (s8)(left - 1);
            if (*g_story_links.timer <= 15) {
                pop = (f32)*g_story_links.timer / 15.0f;
            }
        }

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0xBA, 0x1D);
        digit = shown / 10;
        sprite_set_sub_image(&sprite, BITMAP_ID(0xBA, 0x1D), (s16)((s8)digit * 18), 0, 18, 24);
        sprite.x = 133.0f;
        sprite.y = 36.0f;
        sprite.flags = 9;
        if ((s8)digit != (s8)(left / 10)) {
            sprite.scale_y = pop;
            sprite.alpha = pop;
        }
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0xBA, 0x1D);
        digit = shown % 10;
        sprite_set_sub_image(&sprite, BITMAP_ID(0xBA, 0x1D), (s16)((s8)digit * 18), 0, 18, 24);
        sprite.x = 149.0f;
        sprite.y = 36.0f;
        sprite.flags = 9;
        if ((s8)digit != (s8)(left % 10)) {
            sprite.scale_y = pop;
            sprite.alpha = pop;
        }
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0xBA, 0x1D);
        sprite_set_sub_image(&sprite, BITMAP_ID(0xBA, 0x1D), (s16)((s8)(total / 10) * 18), 0, 18, 24);
        sprite.x = 181.0f;
        sprite.y = 36.0f;
        sprite.flags = 9;
        sprite.color.r = 0xFF;
        sprite.color.g = 0xF2;
        sprite.color.b = 0x00;
        sprite.color.a = 0xFF;
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0xBA, 0x1D);
        sprite_set_sub_image(&sprite, BITMAP_ID(0xBA, 0x1D), (s16)((s8)(total % 10) * 18), 0, 18, 24);
        sprite.x = 197.0f;
        sprite.y = 36.0f;
        sprite.flags = 9;
        sprite.color.r = 0xFF;
        sprite.color.g = 0xF2;
        sprite.color.b = 0x00;
        sprite.color.a = 0xFF;
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0xBA, 0x1E); /* / */
        sprite.x = 168.0f;
        sprite.y = 26.0f;
        sprite.color.r = 0xFF;
        sprite.color.g = 0xF2;
        sprite.color.b = 0x00;
        sprite.color.a = 0xFF;
        sprite_put(&sprite);
        sprite_clear_wide();
    }

    /* the speed against the speed to keep */
    if (g_enemy_ctrl_work.screen_flags[camera_get_current_view()] & ENEMY_CTRL_SCREEN_STORY_SPEED) {
        s32 speed = 0;
        s32 target = 800;
        f32 y;
        s32 i;

        if (camera_get_view_num() == 1) {
            sprite_set_wide_center(0);
        }
        if (g_story_links.speed != NULL) {
            speed = (s32)*g_story_links.speed;
        }
        if (g_story_links.value != 0) {
            target = g_story_links.value;
        }
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0xBA, 0x10);
        sprite.x = 30.0f;
        sprite.y = 117.0f;
        sprite.z -= 0.01f;
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0xBA, 0x14);
        sprite.x = 24.0f;
        sprite.y = 432.0f;
        sprite.z -= 0.05f;
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0xBA, 0x0F);
        sprite.x = 34.0f;
        sprite.y = 121.0f;
        sprite.z -= 0.02f;
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0xBA, 0x20);
        sprite.x = 34.0f;
        sprite.y = 121.0f;
        sprite.z -= 0.03f;
        sprite.scale_y = 40.5f;
        sprite_put(&sprite);

        /* the gauge: 309 pixels for 300 km/h around the speed to keep */
        y = 430.0f - 309.0f * (f32)(speed - target) / 300.0f;
        if (y < 116.0f) {
            y = 116.0f;
        } else if (y > 430.0f) {
            y = 430.0f;
        }
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0xBA, 0x02);
        sprite.x = 19.0f;
        sprite.y = y - 5.0f;
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0xBA, 0x02);
        sprite.x = 49.0f;
        sprite.y = y - 5.0f;
        sprite.rot_z = -0x8000;
        sprite.flags = 0xF;
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0xBA, 0x1B);
        sprite.x = 30.0f;
        sprite.y = y;
        sprite.z -= 0.04f;
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0xBA, 0x07);
        sprite.x = 131.0f;
        sprite.y = y - 4.0f;
        sprite_put(&sprite);

        /* the speed (20 x 20 digit cells, at least one digit) */
        y -= 13.0f;
        for (i = 0; (i < 5 && speed > 0) || (i == 0 && speed <= 0); i++) {
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(0xBA, 0x04);
            sprite_set_sub_image(&sprite, BITMAP_ID(0xBA, 0x04), (s16)((s8)(speed % 10) * 20), 0, 20, 20);
            sprite.y = y;
            sprite.x = 110.0f - 18.0f * (f32)i;
            sprite_put(&sprite);
            speed /= 10;
        }
        /* the speed to keep (12 x 12 digit cells) */
        for (i = 0; i < 3 && target > 0; i++) {
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(0xBA, 0x05);
            sprite_set_sub_image(&sprite, BITMAP_ID(0xBA, 0x05), (s16)((s8)(target % 10) * 12), 0, 12, 12);
            sprite.y = 439.0f;
            sprite.scale_y = 1.5f;
            sprite.x = 83.0f - 12.0f * (f32)i;
            sprite_put(&sprite);
            target /= 10;
        }
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0xBA, 0x00);
        sprite.x = 95.0f;
        sprite.y = 445.0f;
        sprite_put(&sprite);
        sprite_clear_wide();
    }

    /* the distance left */
    if (g_enemy_ctrl_work.screen_flags[camera_get_current_view()] & ENEMY_CTRL_SCREEN_STORY_DISTANCE) {
        f32 distance = 0.0f;
        f32 x;
        f32 y;
        f32 scale;
        s32 n;
        s32 i;

        if (camera_get_view_num() == 1) {
            sprite_set_wide_center(160);
        }
        if (g_story_links.settings != NULL && g_story_links.course != NULL) {
            distance =
                g_story_links.course->lap_length * (f32)g_story_links.settings->laps - g_story_links.course->distance;
        }
        x = 105.0f;
        y = 24.0f;
        scale = 1.0f;
        if (distance < 1000.0f) {
            x = 200.0f;
            y = 128.0f;
            scale = 1.5f;
        }
        n = (s32)distance;

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0xBA, 0x13);
        sprite.x = x;
        sprite.y = y;
        sprite.scale_x *= scale;
        sprite.scale_y *= scale;
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0xBA, 0x08);
        sprite.scale_x *= scale;
        sprite.y = y + 9.0f * scale;
        sprite.x = x + 130.0f * scale;
        sprite.scale_y *= scale;
        sprite_put(&sprite);

        for (i = 0; (i < 5 && n > 0) || (i == 0 && n <= 0); i++) {
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(0xBA, 0x04);
            sprite_set_sub_image(&sprite, BITMAP_ID(0xBA, 0x04), (s16)((s8)(n % 10) * 20), 0, 20, 20);
            sprite.scale_x *= scale;
            sprite.scale_y *= scale;
            sprite.y = y;
            sprite.x = x + (109.0f - 19.0f * (f32)i) * scale;
            sprite_put(&sprite);
            n /= 10;
        }
        sprite_clear_wide();
    }
}

/* The story mode's messages in the middle of the screen (each with its EnemyCtrlWork.screen_flags bit; the
 * story script's timer g_story_links.timer animates them): a sign that flies from one of two corners into
 * the middle, two signs, "YOU LOSE!", "BOMB!", a countdown (one 60 x 52 cell per second, zooming out in the
 * second half), two signs that zoom away after 105 frames (one of them with a glowing wave before), the
 * clear time of the main player and one more sign. */
/* @orig main_rel 0x000CEB38 */
void hud_draw_story_messages(void) {
    FontSprite sprite;

    if (g_enemy_ctrl_work.screen_flags[camera_get_current_view()] & ENEMY_CTRL_SCREEN_STORY_FLY_IN) {
        f32 from_x[2] = {149.0f, 480.0f};
        f32 from_y[2] = {36.0f, 36.0f};
        s32 corner = 0;
        f32 timer = 0.0f;
        f32 t;

        if (g_story_links.timer != NULL) {
            timer = (f32)*g_story_links.timer;
        }
        if (g_story_links.value != 0) {
            corner = g_story_links.value;
        }
        if (timer > 15.0f) {
            t = 1.0f;
        } else {
            t = timer / 15.0f;
        }
        sprite = g_font_sprite_default;
        sprite.scale_x = (32.0f + 112.0f * t) / 144.0f;
        sprite.scale_y = sprite.scale_x;
        sprite.id = BITMAP_ID(0xBA, 0x0E);
        sprite.x = from_x[corner] + t * (320.0f - from_x[corner]);
        sprite.y = from_y[corner] + t * (240.0f - from_y[corner]);
        sprite.alpha = (t < 0.2f) ? 0.2f : t;
        sprite.flags = 0xA;
        sprite_put(&sprite);
    }

    if (g_enemy_ctrl_work.screen_flags[camera_get_current_view()] & ENEMY_CTRL_SCREEN_STORY_SIGN_A) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0xBA, 0x0B);
        sprite.x = 320.0f;
        sprite.y = 240.0f;
        if (g_enemy_ctrl_work.screen_flags[camera_get_current_view()] & ENEMY_CTRL_SCREEN_STORY_COUNTDOWN) {
            sprite.y -= 44.0f; /* above the countdown */
        }
        sprite.flags = 0xA;
        sprite_put(&sprite);
    }

    if (g_enemy_ctrl_work.screen_flags[camera_get_current_view()] & ENEMY_CTRL_SCREEN_STORY_SIGN_D) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0xBA, 0x15);
        sprite.x = 320.0f;
        sprite.y = 240.0f;
        sprite.flags = 0xA;
        sprite_put(&sprite);
    }

    if (g_enemy_ctrl_work.screen_flags[camera_get_current_view()] & ENEMY_CTRL_SCREEN_STORY_LOSE) {
        font_print_reset();
        font_print_set_pos(320.0f, 240.0f);
        font_print_set_align(FONT_ALIGN_CENTER | FONT_ALIGN_MIDDLE);
        font_printf("YOU LOSE!");
    }

    if (g_enemy_ctrl_work.screen_flags[camera_get_current_view()] & ENEMY_CTRL_SCREEN_STORY_BOMB) {
        font_print_reset();
        font_print_set_pos(320.0f, 240.0f);
        font_print_set_align(FONT_ALIGN_CENTER | FONT_ALIGN_MIDDLE);
        font_printf("BOMB!");
    }

    /* the countdown */
    if (g_enemy_ctrl_work.screen_flags[camera_get_current_view()] & ENEMY_CTRL_SCREEN_STORY_COUNTDOWN) {
        s32 timer = 0;
        s32 frame;
        f32 over;

        if (g_story_links.timer != NULL) {
            timer = *g_story_links.timer;
        }
        frame = timer % 60;
        sprite = g_font_sprite_default;
        over = (f32)((frame > 30) ? frame - 30 : 0);
        sprite.id = BITMAP_ID(0xBA, 0x0A);
        sprite.x = 320.0f;
        sprite.y = 240.0f;
        sprite.z -= 0.01f;
        sprite.flags = 0xA;
        sprite.scale_x = 1.0f + over / 10.0f;
        sprite.scale_y = 1.0f + over / 10.0f;
        sprite.alpha = 1.0f - over / 30.0f;
        sprite_set_sub_image(&sprite, BITMAP_ID(0xBA, 0x0A), (s16)((timer / 60) * 60), 0, 60, 52);
        sprite_put(&sprite);
    }

    if (g_enemy_ctrl_work.screen_flags[camera_get_current_view()] & ENEMY_CTRL_SCREEN_STORY_SIGN_B) {
        s32 timer;

        sprite = g_font_sprite_default;
        timer = 0;
        if (g_story_links.timer != NULL) {
            timer = *g_story_links.timer;
        }
        sprite.id = BITMAP_ID(0xBA, 0x09);
        if ((f64)timer > 105.0) {
            /* zooms away */
            f32 t = (f32)((f64)timer - 105.0) / 15.0f;

            sprite.x = 320.0f;
            sprite.y = 240.0f;
            sprite.flags = 0xA;
            sprite.alpha = 1.0f - t;
            sprite.scale_y = 1.0f + 9.0f * t;
            sprite.scale_x = 1.0f + 9.0f * t;
            sprite_put(&sprite);
        } else {
            /* sixteen vertical strips with a glow running through them */
            s32 n;
            s32 phase;
            u32 i;
            s32 offset;

            sprite.flags = 9;
            sprite.scale_x = 0.0625f;
            n = (s32)((f64)timer - 105.0);
            phase = 0x10000 - (n % 60) * 0x444;
            for (i = 0, offset = 0; i < 16; i++, offset += 0x800) {
                u8 glow = (u8)(s32)(255.0f * (0.5f * (1.0f + mathutil_sin((s16)(phase - offset)))));

                sprite.x = 100.0f + 27.5f * (f32)i;
                sprite.y = 240.0f;
                sprite.u0 = sprite.scale_x * (f32)i;
                sprite.u1 = sprite.scale_x * (f32)(i + 1);
                sprite.color_add.r = glow;
                sprite.color_add.g = glow;
                sprite.color_add.b = glow;
                sprite_put(&sprite);
            }
        }
    }

    if (g_enemy_ctrl_work.screen_flags[camera_get_current_view()] & ENEMY_CTRL_SCREEN_STORY_SIGN_C) {
        s32 timer;

        sprite = g_font_sprite_default;
        timer = 0;
        if (g_story_links.timer != NULL) {
            timer = *g_story_links.timer;
        }
        sprite.id = BITMAP_ID(0xBA, 0x0C);
        if ((f64)timer > 105.0) {
            f32 t = (f32)((f64)timer - 105.0) / 15.0f;

            sprite.x = 320.0f;
            sprite.y = 240.0f;
            sprite.flags = 0xA;
            sprite.alpha = 1.0f - t;
            sprite.scale_y = 1.0f + 9.0f * t;
            sprite.scale_x = 1.0f + 9.0f * t;
            sprite_put(&sprite);
        } else {
            sprite.x = 320.0f;
            sprite.y = 240.0f;
            sprite.flags = 0xA;
            sprite_put(&sprite);
        }
    }

    /* the clear time */
    if (g_enemy_ctrl_work.screen_flags[camera_get_current_view()] & ENEMY_CTRL_SCREEN_STORY_CLEAR_TIME) {
        GXColor yellow;
        f32 speed;
        u8 rank;
        GamePlayerTimes* times = game_get_player_times((u8)car_get_main_player(), &speed, &rank);

        font_print_reset();
        font_print_set_font(5);
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_align(FONT_ALIGN_RIGHT);
        font_print_set_pos(320.0f, 320.0f);
        yellow.r = 0xFF;
        yellow.g = 0xFF;
        yellow.b = 0x00;
        yellow.a = 0x00;
        font_print_set_color(yellow);
        font_print_set_space_scale(0.5f);
        font_print_set_scale(1.5f, 1.5f);
        font_printf("CLEAR TIME");

        font_print_reset();
        font_print_set_font(5);
        font_print_set_scale(1.5f, 1.5f);
        font_print_set_pos(320.0f, 320.0f);
        font_printf("%2d'%02d\"%03d\n", times->total.min, times->total.sec, times->total.msec);
    }

    if (g_enemy_ctrl_work.screen_flags[camera_get_current_view()] & ENEMY_CTRL_SCREEN_STORY_SIGN_E) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0xBA, 0x01);
        sprite.x = 320.0f;
        sprite.y = 240.0f;
        sprite.flags = 0xA;
        sprite_put(&sprite);
    }
}

/* Prints a number of the time limit display (three or two digits) twice: the digits and their shadow. */
static inline void hud_print_time_limit_digits(s32 seconds) {
    if (seconds > 99) {
        font_print_set_scale(0.67f, 1.0f);
        font_print_set_pos(280.0f, 49.0f);
        font_printf("%1d", seconds / 100);
        font_print_set_pos(320.0f, 49.0f);
        font_printf("%1d", (seconds / 10) % 10);
        font_print_set_pos(360.0f, 49.0f);
        font_printf("%1d", seconds % 10);
    } else {
        font_print_set_pos(290.0f, 49.0f);
        font_printf("%1d", seconds / 10);
        font_print_set_pos(350.0f, 49.0f);
        font_printf("%1d", seconds % 10);
    }
}

/* The time limit (top middle, red below ten seconds): the seconds left of GameSettings.time_left. The callers
 * pass a value the function does not use (hud_draw_screen the seconds, hud_draw_story_mission the story timer). */
/* @orig main_rel 0x000CF5B0 */
void hud_draw_time_limit(s32 unused) {
    GXColor color;
    FontSprite sprite;
    BOOL warn;
    s32 left;
    s32 seconds;

    (void)unused;
    if (!(g_enemy_ctrl_work.screen_flags[camera_get_current_view()] & ENEMY_CTRL_SCREEN_TIME_LIMIT)) {
        return;
    }
    /* port: copies the block onto itself (or clears it outside of a race), as the console does */
    game_get_settings(&g_game_settings);
    if (!(g_game_settings.flags & GAME_SETTINGS_FLAG_TIME_LIMIT)) {
        return;
    }
    warn = FALSE;
    left = (g_game_settings.time_left + 59) / 60;
    if (left < 0) {
        seconds = 0;
    } else {
        seconds = 999;
        if (left <= 999) {
            seconds = left;
        }
    }
    if (seconds < 10) {
        warn = TRUE;
    }

    font_print_reset();
    if (warn) {
        color.r = 0xFF;
        color.g = 0x00;
        color.b = 0x00;
        color.a = 0xFF;
        font_print_set_color(color);
    }
    font_print_set_font(0x10);
    font_print_set_align(FONT_ALIGN_CENTER | FONT_ALIGN_MIDDLE);
    hud_print_time_limit_digits(seconds);

    /* the shadow */
    font_print_reset();
    font_print_set_font(0x11);
    font_print_set_align(FONT_ALIGN_CENTER | FONT_ALIGN_MIDDLE);
    color.r = 0x00;
    color.g = 0x00;
    color.b = 0x00;
    color.a = 0x00;
    font_print_set_color(color);
    font_print_set_alpha(0.5f);
    hud_print_time_limit_digits(seconds);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x94, 0x0A);
    sprite.x = 262.0f;
    sprite.y = 80.0f;
    sprite_put(&sprite);
}

/* A panel at x, y of its own screen flag (ENEMY_CTRL_SCREEN_REMOVED_PANEL) that was taken out: draws nothing and
 * returns FALSE either way (hud_draw_single_view would move the HUD below it down by 37 otherwise). */
/* @orig main_rel 0x000CFA0C */
u8 hud_draw_removed_panel(s32 x, s32 y) {
    (void)x;
    (void)y;
    if (g_enemy_ctrl_work.screen_flags[camera_get_current_view()] & ENEMY_CTRL_SCREEN_REMOVED_PANEL) {
        return FALSE;
    }
    return FALSE;
}

/* The view of the split screen without a machine to follow (the fourth view of three players): image
 * BITMAP_ID(0x94, 0x1C) at the top right of the view (x, y: the view's top left corner), the wide-screen squeeze
 * centred on the right edge of the screen. */
/* @orig main_rel 0x000CFA4C */
void hud_draw_empty_view(s32 x, s32 y) {
    FontSprite sprite;

    sprite_push_wide();
    sprite_set_wide_center(640);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x94, 0x1C);
    sprite.x = (f32)(x + 304);
    sprite.y = (f32)(y - 11);
    sprite.z = 7.0f;
    sprite.flags = 7; /* right edge at x */
    sprite_put(&sprite);
    sprite_pop_wide();
}

/* The venue name of the course view (its cell of image sheet 0xBB, 36 pixels high per venue), sliding from the
 * right to x 232. `timer` is not used. */
/* @orig main_rel 0x000CFB28 */
void hud_draw_venue_name(s16 timer, f32 alpha) {
    FontSprite sprite;
    s32 cell = 0; /* port: not set on the console for background 0 and unknown ones */

    (void)timer;
    switch (g_bg_work.bg_id) {
    case 1:
    case 17:
    case 18:
        cell = 0;
        break;
    case 2:
    case 3:
        cell = 1;
        break;
    case 4:
    case 5:
        cell = 2;
        break;
    case 6:
    case 7:
        cell = 3;
        break;
    case 8:
    case 9:
        cell = 4;
        break;
    case 10:
        cell = 5;
        break;
    case 11:
    case 12:
        cell = 6;
        break;
    case 13:
        cell = 7;
        break;
    case 14:
        cell = 8;
        break;
    case 15:
        cell = 9;
        break;
    case 16:
        cell = 10;
        break;
    case 19:
        cell = 11;
        break;
    default:
        break;
    }
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0xBB, 0x00);
    sprite_set_sub_image(&sprite, sprite.id, 0, (s16)(cell * 36), (s16)bitmap_get_width(BITMAP_ID(0xBB, 0x00)), 36);
    s_hud_course_view.venue_x = (f32)(s_hud_course_view.venue_x + 0.04 * (232.0f - s_hud_course_view.venue_x));
    sprite.y = 188.0f;
    sprite.z = 1.0f;
    sprite.alpha = alpha;
    sprite.flags = 0xA;
    sprite.x = s_hud_course_view.venue_x;
    sprite_put(&sprite);
}

/* Prints `name` (a course name) centred at x, y with three glow layers (z 4, 3, 2; colours and spreads below)
 * and the text itself masked by image 5 rotated by 90 degrees (sprite_vtx_mask); the course view, the winning
 * module. */
/* @orig main_rel 0x000CFCA4 */
void hud_draw_course_name(const char* name, f32 x, f32 y, f32 alpha) {
    GXColor glow0 = {0x32, 0x49, 0x64, 0x00};
    GXColor glow1 = {0xA3, 0xAD, 0xB9, 0x00};
    GXColor glow2 = {0x44, 0x49, 0x4E, 0x00};
    GXColor text = {0xA0, 0xFF, 0xFF, 0x00};
    FontSprite mask;
    f32 alpha0 = 0.2f * alpha;
    f32 alpha1 = 0.25f * alpha;
    f32 alpha2 = 0.3f * alpha;
    s32 ix;
    s32 iy;

    font_print_reset();
    font_print_set_align(FONT_ALIGN_CENTER);
    font_print_add_flags(FONT_PRINT_FLAG_Z_STEP);
    font_print_set_scale(0.8333333f, 0.8333333f);
    if (g_language == LANGUAGE_JAPANESE) {
        font_print_set_gap(-2.0f, 0.0f);
    } else {
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
    }
    font_print_set_color(glow0);
    font_print_set_vertex_param(0.21f);
    font_print_set_alpha(alpha0);
    ix = (s32)x;
    iy = (s32)y;
    font_printf_glow(ix, iy, 4.0f, name);

    font_print_set_color(glow1);
    font_print_set_vertex_param(0.17f);
    font_print_set_alpha(alpha1);
    font_printf_glow(ix, iy, 3.0f, name);

    font_print_set_color(glow2);
    font_print_set_vertex_param(0.12f);
    font_print_set_alpha(alpha2);
    font_printf_glow(ix, iy, 2.0f, name);

    mask = g_font_sprite_default;
    mask.id = 5;
    mask.rot_z = -0x4000;
    mask.y = 1.0f;
    sprite_put_secondary(&mask);

    font_print_set_color(text);
    font_print_set_vertex_param(0.0f);
    font_print_set_alpha(alpha);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_pos(x, y);
    font_print_set_vertex_func(sprite_vtx_mask);
    font_print_set_z(1.0f);
    font_printf(name);
}

/* The number of laps of the course view (bottom right; lower in Time Attack). `unused` is not used. */
/* @orig main_rel 0x000CFF94 */
void hud_draw_laps_info(s32 unused, s16 laps, f32 alpha) {
    FontSprite sprite;
    s16 y;
    s16 dx;
    s16 text_dx;

    (void)unused;
    if (laps == 0) {
        return;
    }
    y = 28;
    if (g_game_settings.race_kind != GAME_RACE_KIND_TIME_ATTACK) {
        y = 60;
    }
    if (g_language == LANGUAGE_JAPANESE) {
        dx = (laps >= 10) ? 50 : 0;
    } else {
        dx = (laps >= 10) ? -25 : -29;
    }
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0xBB, 0x01);
    sprite.alpha = alpha;
    sprite.flags = 0xA;
    sprite.x = (f32)(529 - dx);
    sprite.y = (f32)(y + 360);
    sprite.z = 3.0f;
    sprite_put(&sprite);

    if (g_language == LANGUAGE_JAPANESE) {
        text_dx = (laps >= 10) ? 27 : 0;
    } else {
        text_dx = (laps >= 10) ? 133 : 106;
    }
    font_print_reset();
    font_print_set_font(0x28);
    font_print_set_pos((f32)(590 - text_dx), (f32)(y + 355));
    font_print_set_align(FONT_ALIGN_CENTER | FONT_ALIGN_MIDDLE);
    font_print_set_z(4.0f);
    font_print_set_alpha(alpha);
    font_printf("%d", laps);
}

/* The record panel of the course view in time attack (bottom right): the frame (the first and third of the three
 * cells of image BITMAP_ID(0xBB, 0x03)) and the course's best time (green, with a shadow). The callers' no_record
 * and index are not used. */
/* @orig main_rel 0x000D01B0 */
void hud_draw_course_record(s32 no_record, s16 index, f32 alpha) {
    RankingEntry lap;
    RankingEntry speed;
    RankingEntry best;
    FontSprite sprite;
    GXColor color;
    u32 time;
    s16 cell_h;

    (void)no_record;
    (void)index;
    ranking_get_course_records(g_game_settings.course, &best, &speed, &lap);
    time = best.record.time;

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0xBB, 0x03);
    cell_h = (s16)(bitmap_get_height(sprite.id) / 3);
    sprite_grid_set(0, 0, (s16)bitmap_get_width(sprite.id), cell_h, 1, 3);
    sprite_set_grid_cell(&sprite, sprite.id, 0, 0);
    sprite.alpha = alpha;
    sprite.x = 290.0f;
    sprite.y = 412.0f;
    sprite.z = 2.0f;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0xBB, 0x03);
    cell_h = (s16)(bitmap_get_height(sprite.id) / 3);
    sprite_grid_set(0, 0, (s16)bitmap_get_width(sprite.id), cell_h, 1, 3);
    sprite_set_grid_cell(&sprite, sprite.id, 0, 2);
    sprite.alpha = alpha;
    sprite.x = 372.0f;
    sprite.y = 412.0f;
    sprite.z = 3.0f;
    sprite_put(&sprite);

    font_print_reset();
    font_print_set_font(0x29);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_scale(0.75f, 0.75f);
    font_print_set_pos(452.0f, 409.0f);
    font_print_set_z(4.0f);
    font_print_set_alpha(alpha);
    color.r = 0x00;
    color.g = 0xFF;
    color.b = 0x00;
    color.a = 0x00;
    font_print_set_color(color);
    font_print_set_shadow();
    /* ';' and '<' are the minute and second marks of font 0x29 */
    font_printf("%02d;%02d<%03d", (time >> 20) & 0xFF, (time >> 12) & 0xFF, time & 0xFFF);
}

/* The course view (SMD_GAME_COURSE_VIEW) between frame 20 and the end of its live camera shots: venue and
 * course name, the laps and (Time Attack) the record panel (hud_draw_course_record); fading in from frame 10 to 40 and
 * out during the last 120 frames. */
/* @orig main_rel 0x000D0428 */
void hud_draw_course_view(void) {
    GameSettings settings;
    AxRecord record;
    s16 cup;
    s16 index;
    s32 timer;
    s32 length;
    BOOL show;
    s32 laps;
    BOOL no_record;
    s32 record_ms;
    s32 target_ms;
    f32 alpha;
    s16 course;

    /* Shown from frame 20 of the state until the live camera's table ends. */
    timer = game_get_state_timer();
    length = live_camera_get_table_length();
    if (timer > length) {
        show = FALSE;
    } else {
        show = timer >= 20;
    }
    if (!show) {
        return;
    }
    game_get_settings(&settings);
    laps = game_get_laps();
    sel_cup_find_course(settings.course, &cup, &index);
    no_record = FALSE;
    ax_get_record((u8)index, &record);
    /* The AX record of the course and the target time in milliseconds. */
    record_ms = record.seconds * 1000 + (record.minutes * 60000 + record.milliseconds);
    target_ms = ((settings.target_time >> 12) & 0xFF) * 1000 +
                (((settings.target_time >> 20) & 0xFF) * 60000 + (settings.target_time & 0xFFF));
    if (record.runs == 0 || record_ms == 0x7FFFF) {
        no_record = TRUE;
    }
    if (record_ms > target_ms) {
        no_record = TRUE;
    }

    /* alpha: down to 0 over the last 120 frames, up from 0 to 1 between frames 10 and 40. */
    if (timer > length) {
        show = FALSE;
    } else {
        show = timer >= length - 120;
    }
    if (show) {
        alpha = (f32)(length - timer) / 120.0f;
    } else {
        if (timer > 40) {
            show = FALSE;
        } else {
            show = timer >= 10;
        }
        if (show) {
            alpha = 1.0f - (f32)(40 - timer) / 30.0f;
        } else if (timer < 10) {
            alpha = 0.0f;
        } else {
            alpha = 1.0f;
        }
    }

    /* The venue name; the course name slides towards x 232. */
    sprite_set_wide_center(96);
    hud_draw_venue_name((s16)timer, alpha);
    s_hud_course_view.name_x = (f32)(s_hud_course_view.name_x + 0.04 * (232.0f - s_hud_course_view.name_x));
    /* Clamp the loaded course id to the valid name table range. */
    if (stage_get_course() < 0) {
        course = 0;
    } else if (stage_get_course() > COURSE_NAME_NUM - 1) {
        course = COURSE_NAME_NUM - 1;
    } else {
        course = stage_get_course();
    }
    hud_draw_course_name(g_course_names[course][g_language], s_hud_course_view.name_x, 210.0f, alpha);
    sprite_set_wide_center(544);
    hud_draw_laps_info(no_record, (u8)laps, alpha);
    if (settings.race_kind == GAME_RACE_KIND_TIME_ATTACK) {
        hud_draw_course_record(no_record, index, alpha);
    }
    sprite_clear_wide();
}

/* Resets the HUD at the start of a race: the default elements on every screen, no lap times. */
/* @orig main_rel 0x000D0728 */
void hud_reset(void) {
    s32 i;

    for (i = 0; i < 4; i++) {
        g_enemy_ctrl_work.screen_flags[i] = ENEMY_CTRL_SCREEN_RACE_DEFAULT;
        s_hud_lap_times[i].time = 0;
        s_hud_lap_times[i].best_time = 0;
        s_hud_lap_times[i].scroll_timer = 0;
        s_hud_lap_times[i].best_index = 0;
    }
}

/* Hides the whole HUD (every screen). */
/* @orig main_rel 0x000D0790 */
void hud_hide_all(void) {
    g_enemy_ctrl_work.screen_flags[0] = 0;
    g_enemy_ctrl_work.screen_flags[1] = 0;
    g_enemy_ctrl_work.screen_flags[2] = 0;
    g_enemy_ctrl_work.screen_flags[3] = 0;
}

/* The time of the current lap of screen `view` (game.c, every frame; min << 20 | sec << 12 | msec). */
/* @orig main_rel 0x000D07AC */
void hud_set_lap_time(u8 view, u32 time) { s_hud_lap_times[view].time = time; }

/* The best lap time of screen `view` (game.c, at every new lap; min << 20 | sec << 12 | msec). */
/* @orig main_rel 0x000D07C4 */
void hud_set_best_lap_time(u8 view, u32 time) { s_hud_lap_times[view].best_time = time; }

/* The markers on the course map (stage_draw_map in screen_effect.c, with mtxA and the screen size set to the
 * map): the players' machines and the leading computer machine (GameSettings.car_pos; the marker on top changes
 * every 32 frames; a white flash fading over the first 60 frames any of them is shown) and the ghosts (two half
 * markers each). fov: the map camera's field of view in degrees; x, y: the map's position. */
/* @orig main_rel 0x000D07E0 */
void hud_draw_map_markers(f32 fov, f32 x, f32 y) {
    FontSprite sprite;
    Vec screen;
    Vec ghost_screen;
    f32 tan_half;
    s32 count;
    s32 i;
    u32 g;

    tan_half = mathutil_tan((s16)(s32)(182.04445f * (0.5f * fov)));
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x94, 0x25);
    sprite_grid_set(0, 0, 16, 14, 2, 5);

    count = 0;
    if (g_game_settings.car_pos_mask & (1 << 0)) {
        count = 1;
    }
    if (g_game_settings.car_pos_mask & (1 << 1)) {
        count++;
    }
    if (g_game_settings.car_pos_mask & (1 << 2)) {
        count++;
    }
    if (g_game_settings.car_pos_mask & (1 << 3)) {
        count++;
    }
    if (g_game_settings.car_pos_mask & (1 << 4)) {
        count++;
    }
    if (count == 0) {
        s_hud_map_frames = 0;
    } else if (s_hud_map_frames < 60) {
        s_hud_map_frames++;
    }

    for (i = 0; i < 5; i++) {
        u32 order;
        u8 flash;

        if (!(g_game_settings.car_pos_mask & (1 << i))) {
            continue;
        }
        sprite = g_font_sprite_default;
        order = ((u32)i + ((u32)count - (((u32)g_frame_counter >> 5) % (u32)count))) % (u32)count;
        flash = (u8)(s32)(255.0f * (1.0f - (f32)s_hud_map_frames / 60.0f));
        sprite.id = BITMAP_ID(0x94, 0x25);
        sprite.color_add.a = 0;
        sprite.color_add.r = flash;
        sprite.color_add.g = flash;
        sprite.color_add.b = flash;
        sprite.z = (g_font_sprite_default.z - 0.05f) + 0.01f * (f32)(s32)order;
        mathutil_project_point(&g_game_settings.car_pos[i], &screen, tan_half);
        sprite.x = x + screen.x;
        sprite.flags = 0xA;
        sprite.y = y + screen.y;
        if (i == 4) {
            sprite_set_grid_cell(&sprite, sprite.id, 1, 4);
        } else {
            sprite_set_grid_cell(&sprite, sprite.id, (s16)(i % 2), (s16)(i / 2));
        }
        sprite_put(&sprite);
    }

    for (g = 0; g < (u32)ghost_get_count(); g++) {
        Vec* pos = ghost_get_pos(g);
        f32 depth;

        if (pos == NULL) {
            continue;
        }
        depth = (f32)(((u32)g_frame_counter - (g * 60) / 2) % ((u32)(ghost_get_count() * 60) / 2));
        depth = (f32)(depth / (f32)((u32)(ghost_get_count() * 60) / 2) * 0.01);
        sprite_grid_set(0, 0, 8, 14, 4, 5);

        /* left half */
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x94, 0x25);
        sprite_set_grid_cell(&sprite, BITMAP_ID(0x94, 0x25), 2, 2);
        sprite.z = g_font_sprite_default.z - depth;
        mathutil_project_point(pos, &ghost_screen, tan_half);
        sprite.flags = 0xA;
        sprite.y = y + ghost_screen.y;
        sprite.x = (x + ghost_screen.x) - 4.0f;
        sprite_put(&sprite);

        /* right half: the ghost's own cell */
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x94, 0x25);
        sprite_set_grid_cell(&sprite, BITMAP_ID(0x94, 0x25), (s16)((g + 3) & 3), (s16)(((g + 3) >> 2) + 2));
        sprite.z = g_font_sprite_default.z - depth;
        mathutil_project_point(pos, &ghost_screen, tan_half);
        sprite.flags = 0xA;
        sprite.y = y + ghost_screen.y;
        sprite.x = 4.0f + (x + ghost_screen.x);
        sprite_put(&sprite);
    }
}

/* The energy meter of machine `index` for other modules (the title module's controls explanation). */
/* @orig main_rel 0x000D0D68 */
void hud_draw_car_energy(s32 index) { hud_draw_energy(index); }

/* Whether the pixel inspector of the debug tools is on (main.c's frame end then reads and shows the pixel). */
/* @orig main_rel 0x000D0D88 */
u32 hud_pixel_peek_is_enabled(void) { return s_hud_pixel_peek.enabled; }

/* The fields of the pixel inspector for the debug tools (nothing in the game calls these getters). */
/* @orig main_rel 0x000D0D98 */
u16* hud_pixel_peek_x_ptr(void) { return &s_hud_pixel_peek.x; }

/* The pixel's y (EFB coordinates). */
/* @orig main_rel 0x000D0DA8 */
u16* hud_pixel_peek_y_ptr(void) { return &s_hud_pixel_peek.y; }

/* The pixel's y on the 480 lines high screen. */
/* @orig main_rel 0x000D0DB8 */
s16* hud_pixel_peek_screen_y_ptr(void) { return &s_hud_pixel_peek.screen_y; }

/* The pixel's depth. */
/* @orig main_rel 0x000D0DC8 */
u32* hud_pixel_peek_z_ptr(void) { return &s_hud_pixel_peek.z; }

/* The width of the area shown around the pixel. */
/* @orig main_rel 0x000D0DD8 */
u16* hud_pixel_peek_width_ptr(void) { return &s_hud_pixel_peek.width; }

/* Its height. */
/* @orig main_rel 0x000D0DE8 */
u16* hud_pixel_peek_height_ptr(void) { return &s_hud_pixel_peek.height; }

/* The screen pixels per pixel shown. */
/* @orig main_rel 0x000D0DF8 */
u16* hud_pixel_peek_zoom_ptr(void) { return &s_hud_pixel_peek.zoom; }

/* Where the magnified pixels are drawn: x, */
/* @orig main_rel 0x000D0E08 */
u16* hud_pixel_peek_draw_x_ptr(void) { return &s_hud_pixel_peek.draw_x; }

/* and y. */
/* @orig main_rel 0x000D0E18 */
u16* hud_pixel_peek_draw_y_ptr(void) { return &s_hud_pixel_peek.draw_y; }

/* Whether the inspector is on. */
/* @orig main_rel 0x000D0E28 */
u32* hud_pixel_peek_enabled_ptr(void) { return &s_hud_pixel_peek.enabled; }

/* The pixel's colour split up: alpha, */
/* @orig main_rel 0x000D0E34 */
u8* hud_pixel_peek_a_ptr(void) { return &s_hud_pixel_peek.a; }

/* red, */
/* @orig main_rel 0x000D0E44 */
u8* hud_pixel_peek_r_ptr(void) { return &s_hud_pixel_peek.r; }

/* green, */
/* @orig main_rel 0x000D0E54 */
u8* hud_pixel_peek_g_ptr(void) { return &s_hud_pixel_peek.g; }

/* blue. */
/* @orig main_rel 0x000D0E64 */
u8* hud_pixel_peek_b_ptr(void) { return &s_hud_pixel_peek.b; }

/* The pixel inspector's read (main.c's frame end while it is on): the colour and depth of the pixel at x, y of the
 * embedded frame buffer, the colour split up, and y on the 480 lines high screen. */
/* @orig main_rel 0x000D0E74 */
void hud_pixel_peek_read(void) {
    u32 argb;

    GXPokeAlphaRead(GX_READ_NONE);
    GXPeekARGB(s_hud_pixel_peek.x, s_hud_pixel_peek.y, &s_hud_pixel_peek.argb);
    argb = s_hud_pixel_peek.argb;
    s_hud_pixel_peek.a = (u8)(argb >> 24);
    s_hud_pixel_peek.r = (u8)(argb >> 16);
    s_hud_pixel_peek.g = (u8)(argb >> 8);
    s_hud_pixel_peek.b = (u8)argb;
    GXPeekZ(s_hud_pixel_peek.x, s_hud_pixel_peek.y, &s_hud_pixel_peek.z);
    s_hud_pixel_peek.screen_y = (s16)(s32)(480.0f * (f32)s_hud_pixel_peek.y / (f32)video_get_xfb_height());
}

/* The pixel inspector's display (main.c's frame end while it is on): the width x height pixels around x, y read
 * again from the embedded frame buffer and drawn as zoom x zoom squares at draw_x, draw_y (the middle one framed
 * in white), and a white frame around the inspected area on the screen. */
/* @orig main_rel 0x000D0F60 */
void hud_pixel_peek_draw(void) {
    s32 width = s_hud_pixel_peek.width;
    s32 height = s_hud_pixel_peek.height;
    s32 half_w = width / 2;
    s32 half_h = height / 2;
    s32 draw_x = s_hud_pixel_peek.draw_x;
    s32 draw_y = s_hud_pixel_peek.draw_y;
    s32 zoom = s_hud_pixel_peek.zoom;
    GXColor frame_color;
    s32 frame_h;
    s32 frame_y;
    s32 dx;
    s32 dy;

    draw2d_begin();
    for (dx = -half_w; dx <= half_w; dx++) {
        for (dy = -half_h; dy <= half_h; dy++) {
            s32 px = s_hud_pixel_peek.x + dx;
            s32 py;
            BOOL inside;

            inside = ((f32)px > 639.0f) ? FALSE : (px >= 0);
            if (!inside) {
                continue;
            }
            py = s_hud_pixel_peek.y + dy;
            inside = (py > video_get_xfb_height() - 1) ? FALSE : (py >= 0);
            if (!inside) {
                continue;
            }
            {
                u32 argb;
                GXColor color;

                GXPeekARGB((u16)px, (u16)py, &argb);
                color.r = (u8)(argb >> 16);
                color.g = (u8)(argb >> 8);
                color.b = (u8)argb;
                color.a = (u8)(argb >> 24);
                draw2d_rect_fill((s16)(draw_x + (dx * zoom + 1)), (s16)(draw_y + (dy * zoom + 1)), (s16)(zoom - 1),
                                 (s16)(zoom - 1), &color);
            }
            if (dx == 0 && dy == 0) {
                GXColor white = {0xFF, 0xFF, 0xFF, 0xFF};

                draw2d_rect_frame((s16)(draw_x - 1), (s16)(draw_y - 1), (s16)(zoom + 2), (s16)(zoom + 2), &white);
            }
        }
    }
    frame_color.r = 0xFF;
    frame_color.g = 0xFF;
    frame_color.b = 0xFF;
    frame_color.a = 0xFF;
    frame_h = (s32)(480.0f * (f32)(height + 2) / (f32)video_get_xfb_height());
    frame_y = (s32)(480.0f * (f32)(s_hud_pixel_peek.y - half_h - 1) / (f32)video_get_xfb_height());
    draw2d_rect_frame((s16)(s_hud_pixel_peek.x - half_w - 1), (s16)frame_y, (s16)(width + 2), (s16)frame_h,
                      &frame_color);
    draw2d_end();
}
