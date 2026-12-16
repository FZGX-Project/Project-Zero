/* enemy_ctrl.h - enemy_ctrl.c of main.rel (funcdb unit "enemy_ctrl", main_rel 0xC39FC-0xD123B), decompiled in
 * steps:
 * - the computer driven machines (0xC39FC-0xC6F8B, enemy_ctrl.c itself): their driving lines and course
 *   marks (enemy_ctrl_init), the per-frame relations between the machines (enemy_ctrl_update, event of
 *   game.c) and the driving of each machine (enemy_control_main, the event "EnemyControlMain" of
 *   car.c); the driving state is CarCpu (car.h);
 * - the race HUD (0xC6F8C-0xD123B; a source file of its own on the console whose name is not known: its
 *   .data 0x3D290-0x3D66F starts with a copy of the link state name table that face.c has too). */
/* Subsystem document: docs/game/drivers.md */
#ifndef FZGX_MAIN_ENEMY_CTRL_H
#define FZGX_MAIN_ENEMY_CTRL_H

#define UNIT_main_rel_enemy_ctrl

#include "game.h"

typedef struct Car Car;

/* ---------------------------------------------------------------------------------------------
 * The race HUD */

/* State of the race HUD per screen (g_enemy_ctrl_work, .data 0x3D544, 0x10 bytes; read and written by
 * the HUD, game.c, bg_win.c, screen_effect.c, and by the story module's data). */
typedef struct EnemyCtrlWork {
    union {
        struct {
            /* 0x0 */ u32 flags; /* bit 0x40000000: set every frame by the title module's controls
                                    explanation */
            /* 0x4 */ u8 other_screens[0xC]; /* the bytes of screen_flags[1..3]; not used under this name */
        };
        /* 0x0 */ u32 screen_flags[4]; /* the same words per screen; screen_effect.c (stage_draw_map) reads
                                          ENEMY_CTRL_SCREEN_MAP of each */
    };
} EnemyCtrlWork; /* size = 0x10 */

/* EnemyCtrlWork.screen_flags: the course map is shown on that screen (screen_effect.c) */
#define ENEMY_CTRL_SCREEN_MAP 0x00800000u
/* EnemyCtrlWork.screen_flags: the elements of the race HUD shown on that screen (enemy_ctrl.c's HUD functions; the
 * story scripts and game.c switch them). */
#define ENEMY_CTRL_SCREEN_FACES 0x80000000u        /* the pilot faces of the first placings (first screen only) */
#define ENEMY_CTRL_SCREEN_ENERGY 0x40000000u       /* the energy meter (hud_draw_energy) */
#define ENEMY_CTRL_SCREEN_RANK 0x20000000u         /* the placing (hud_draw_rank) */
#define ENEMY_CTRL_SCREEN_SPARE 0x10000000u        /* the spare machines (hud_draw_spare_machines) */
#define ENEMY_CTRL_SCREEN_SPEED 0x08000000u        /* the speed (hud_draw_speed) */
#define ENEMY_CTRL_SCREEN_LAP_COUNT 0x04000000u    /* the lap counter (hud_draw_lap_count) */
#define ENEMY_CTRL_SCREEN_RACE_TIME 0x02000000u    /* the race time (hud_draw_race_time) */
#define ENEMY_CTRL_SCREEN_LAP_TIMES 0x01000000u    /* the lap times (hud_draw_lap_time, hud_draw_lap_times; bg_win.c's lap time) */
#define ENEMY_CTRL_SCREEN_KO_COUNT 0x00200000u     /* the destroyed machines (hud_draw_ko_count) */
#define ENEMY_CTRL_SCREEN_BOOST_FLASH 0x00100000u  /* the boost flash (hud_draw_energy) */
#define ENEMY_CTRL_SCREEN_WRONG_WAY 0x00080000u    /* the wrong-way warning (hud_draw_wrong_way) */
#define ENEMY_CTRL_SCREEN_TIME_LIMIT 0x00020000u   /* the time limit (hud_draw_time_limit) */
#define ENEMY_CTRL_SCREEN_REMOVED_PANEL 0x00010000u /* a removed panel (hud_draw_removed_panel draws nothing for it) */
/* the story mode's displays (hud_draw_story_mission, hud_draw_story_messages) */
#define ENEMY_CTRL_SCREEN_STORY_OBJECTS 0x00004000u  /* the objects collected */
#define ENEMY_CTRL_SCREEN_STORY_SPEED 0x00002000u    /* the speed against the speed to keep */
#define ENEMY_CTRL_SCREEN_STORY_DISTANCE 0x00001000u /* the distance left */
#define ENEMY_CTRL_SCREEN_STORY_FLY_IN 0x00000800u   /* a sign flying into the middle */
#define ENEMY_CTRL_SCREEN_STORY_SIGN_A 0x00000400u   /* sign BITMAP_ID(0xBA, 0x0B) */
#define ENEMY_CTRL_SCREEN_STORY_SIGN_B 0x00000200u   /* sign BITMAP_ID(0xBA, 0x09) with the glow */
#define ENEMY_CTRL_SCREEN_STORY_SIGN_C 0x00000100u   /* sign BITMAP_ID(0xBA, 0x0C) */
#define ENEMY_CTRL_SCREEN_STORY_SIGN_D 0x00000080u   /* sign BITMAP_ID(0xBA, 0x15) */
#define ENEMY_CTRL_SCREEN_STORY_LOSE 0x00000040u     /* "YOU LOSE!" */
#define ENEMY_CTRL_SCREEN_STORY_BOMB 0x00000020u     /* "BOMB!" */
#define ENEMY_CTRL_SCREEN_STORY_SIGN_E 0x00000010u   /* sign BITMAP_ID(0xBA, 0x01) */
#define ENEMY_CTRL_SCREEN_STORY_COUNTDOWN 0x00000008u /* the countdown */
#define ENEMY_CTRL_SCREEN_STORY_CLEAR_TIME 0x00000002u /* the clear time */
/* EnemyCtrlWork.screen_flags: when set, hud_draw_screen inverts all the flags of that screen once (a mask written
 * with bit 0 selects the elements it does NOT name) */
#define ENEMY_CTRL_SCREEN_INVERT 0x00000001u
/* g_enemy_ctrl_work.screen_flags at the start of every race (hud_reset) and at boot. */
#define ENEMY_CTRL_SCREEN_RACE_DEFAULT 0xFFFB8004u
#define ENEMY_CTRL_SCREEN_BOOT_DEFAULT 0xFF9FFFFFu

/* g_enemy_ctrl_work */
extern EnemyCtrlWork g_enemy_ctrl_work;

/* A face of the race HUD as hud_draw_faces draws it (defined in sel_static_disp.h). */
typedef struct SelHudFaceSlot SelHudFaceSlot;
typedef struct SpriteObj SpriteObj;

/* A time drawn with the digit images (hud_draw_time): lap number, minutes, seconds, milliseconds, right-aligned
 * at x. */
typedef struct HudTimeDraw {
    /* 0x00 */ f32 x; /* the right edge (640x480 screen, mapped onto the viewport) */
    /* 0x04 */ f32 y;
    /* 0x08 */ f32 scale_x;
    /* 0x0C */ f32 scale_y;
    /* 0x10 */ f32 fade;  /* opacity, also scales the width */
    /* 0x14 */ u32 time;  /* min << 20 | sec << 12 | msec */
    /* 0x18 */ s32 lap;   /* the lap number shown in front of the time is lap + 1 (-1: none) */
    /* 0x1C */ GXColor color_add;
    /* 0x20 */ GXColor color; /* alpha: transparency of the outline (hud_draw_time) */
} HudTimeDraw; /* size = 0x24 */

void hud_draw_screen(void);
void hud_draw_view(void);
void hud_draw_single_view(void);
void hud_draw_split_view(void);
void hud_draw_link_view(void);
void hud_draw_divider_v(void);
void hud_draw_divider_h(void);
void hud_draw_face_corners(s16 x, s16 y, s16 z, s32 hud, f32 scale_x, f32 scale_y);
s16 hud_draw_faces(const SelHudFaceSlot* slots, u8 count, s32 hud);
void hud_draw_energy(s32 index);
void hud_draw_split_energy(s32 index, s32 x, s32 y);
void hud_boost_flash_update(SpriteObj* obj);
void hud_draw_rank(s32 index);
void hud_draw_split_rank(s32 index, s32 x, s32 y);
void hud_draw_link_rank(s32 index, s32 x, s32 y);
void hud_draw_spare_machines(s32 index);
void hud_draw_ko_count(s32 index, s32 x, s32 dy);
void hud_draw_speed(s32 index);
void hud_draw_split_speed(s32 index, s32 x, s32 y);
void hud_draw_lap_times(s32 x, s32 y);
void hud_start_lap_scroll(u8 view);
void hud_draw_lap_time(s32 x, s32 y, s32 view);
void hud_draw_time(const HudTimeDraw* draw);
void hud_draw_race_time(s32 x, s32 y, s32 min, s32 sec, s32 msec);
void hud_draw_split_none(s32 index, s32 x, s32 y);
void hud_draw_lap_count(s32 x, s32 y, s32 lap, s32 laps);
void hud_draw_split_lap_count(s32 index, s32 x, s32 y);
void hud_draw_split_player_tag(s32 index, s32 x, s32 y);
void hud_draw_wrong_way(s32 index);
void hud_wrong_way_update(SpriteObj* obj);
void hud_draw_course_out(s32 index);
void hud_draw_story_mission(void);
void hud_draw_story_messages(void);
void hud_draw_time_limit(s32 unused);
u8 hud_draw_removed_panel(s32 x, s32 y);
void hud_draw_empty_view(s32 x, s32 y);
void hud_draw_venue_name(s16 timer, f32 alpha);
void hud_draw_course_name(const char* name, f32 x, f32 y, f32 alpha);
void hud_draw_laps_info(s32 unused, s16 laps, f32 alpha);
void hud_draw_course_record(s32 no_record, s16 index, f32 alpha);
void hud_draw_course_view(void);
void hud_reset(void);
void hud_hide_all(void);
void hud_set_lap_time(u8 view, u32 time);
void hud_set_best_lap_time(u8 view, u32 time);
void hud_draw_map_markers(f32 fov, f32 x, f32 y);
void hud_draw_car_energy(s32 index);
u32 hud_pixel_peek_is_enabled(void);
u16* hud_pixel_peek_x_ptr(void);
u16* hud_pixel_peek_y_ptr(void);
s16* hud_pixel_peek_screen_y_ptr(void);
u32* hud_pixel_peek_z_ptr(void);
u16* hud_pixel_peek_width_ptr(void);
u16* hud_pixel_peek_height_ptr(void);
u16* hud_pixel_peek_zoom_ptr(void);
u16* hud_pixel_peek_draw_x_ptr(void);
u16* hud_pixel_peek_draw_y_ptr(void);
u32* hud_pixel_peek_enabled_ptr(void);
u8* hud_pixel_peek_a_ptr(void);
u8* hud_pixel_peek_r_ptr(void);
u8* hud_pixel_peek_g_ptr(void);
u8* hud_pixel_peek_b_ptr(void);
void hud_pixel_peek_read(void);
void hud_pixel_peek_draw(void);

/* ---------------------------------------------------------------------------------------------
 * The computer driven machines */

/* The driving lines of the computer machines (EnemyCtrl.lines in enemy_ctrl.c; get_line.c records them). */
/* Points of a driving line (one per 1/512 of the course length). */
#define ENEMY_LINE_POINT_NUM 512
/* Driving lines per course. */
#define ENEMY_LINE_NUM 4
/* A line point that is not driven (enemy_control_main skips it). */
#define ENEMY_LINE_SKIP (-128)

/* g_course_unit_length (enemy_ctrl.c .bss 0x7AC88): 1/512 of the length of the course (one point of the
 * driving lines); stcoli.c (coli_course_load) sets it. Also declared in bg_common.h. */
extern f32 g_course_unit_length;
/* g_course_units_per_length (enemy_ctrl.c .bss 0x7AC9C): 512 divided by the length of the course;
 * stcoli.c (coli_course_load) sets it. Also declared in get_line.h. */
extern f32 g_course_units_per_length;

/* One driving line: the lateral offset of each point (1/256 course widths; ENEMY_LINE_SKIP: not driven). */
typedef s8 EnemyLine[ENEMY_LINE_POINT_NUM];

u32 enemy_get_rand_seed(void);
/* port: sets the seed (development helper of the state log, docs/TESTING.md; not in the original). */
void enemy_set_rand_seed(u32 seed);
void enemy_ctrl_init(Car* cars);
void enemy_ctrl_reset(Car* cars);
void enemy_ctrl_update(void* arg);
void enemy_ctrl_free(void);
void enemy_car_init(Car* car);
void enemy_car_reset(Car* car);
void enemy_control_main(void* arg);
void enemy_car_apply_input(Car* car);
EnemyLine* enemy_ctrl_get_lines(void);
void enemy_ctrl_set_active(u8 active);

#endif
