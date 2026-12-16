/* bg_aur.h - bg_aur.c of main.rel: the code of background id 16 (models bg/bg_ele, entry 16 of
 * background.c's function table): its spot lights, the sparks falling from points of the course and the
 * elevators that start moving late in the race.
 * bg_aur.c also holds (until its own file name is known) the functions main_rel 0x151AF0-0x153987 of the
 * source file that follows bg_aur.c: JPEG image decoding, the default part colours of the machines and
 * the machine maps of the selection screens (see the comment at the top of bg_aur.c). */
/* Subsystem document: docs/game/courses.md */
#ifndef FZGX_MAIN_BG_AUR_H
#define FZGX_MAIN_BG_AUR_H

#define UNIT_main_rel_bg_aur

#include "game.h"
#include "main/bg_common.h"
#include "dol/avdisp_mat.h"

typedef struct ColiObject ColiObject;
typedef struct CustomMachine CustomMachine;

/* ---- bg_aur.c ---- */

#define BG_AUR_SPARK_MAX 32 /* emitters with a timer (the original does not check the bound) */
#define BG_AUR_SPOT_MAX 32
#define BG_AUR_ELEV_MAX 64

/* An elevator (or a moving texture) of the background: a scene object registered by
 * bg_aur_object_func with object kinds 4..8 (the kind flags below). */
typedef struct BgAurElev {
    /* 0x00 */ f32 offset;          /* added to base_y (kinds up / down) */
    /* 0x04 */ f32 speed;           /* change of offset per frame */
    /* 0x08 */ f32 stopped;         /* 1.0: the elevator reached its end */
    /* 0x0C */ f32 base_y;          /* the object's y when registered (0 for kind down) */
    /* 0x10 */ f32 scroll[3];       /* texture scroll offset of the object's texture layers 0..2 */
    /* 0x1C */ f32 scroll_speed[3]; /* added to scroll once per frame */
    /* 0x28 */ f32 scroll_base[3];  /* the model's own scroll speeds (ColiObjectScroll.v / 60) */
    /* 0x34 */ ColiObject* obj;
    /* 0x38 */ u8 kind_up;   /* kinds 4, 5: moves from up_start down to up_end; object flag 0x80000000 until then */
    /* 0x39 */ u8 kind_down; /* kind 6: moves from down_start down to down_end; its textures scroll */
    /* 0x3A */ u8 kind_7;    /* its textures scroll, slowing down later */
    /* 0x3B */ u8 kind_8;    /* object flag 0x80000000 cleared, set once the elevators move */
} BgAurElev;                 /* size = 0x3C (console) */

/* The work block of background 16 (BackgroundWork.work). */
typedef struct BgAurWork {
    /* 0x0000 */ s32 initialized; /* set at the end of bg_aur_init: objects registered before keep their
                                   * starting y and scroll speeds */
    /* 0x0004 */ s32 spark_timer[BG_AUR_SPARK_MAX]; /* per ColiCourse.points point: frames of sparks left */
    /* 0x0084 */ s32 spot_count;
    /* 0x0088 */ BgSpotLight spots[BG_AUR_SPOT_MAX];
    /* 0x1608 */ u8 unused_1608[0x21C];
    /* 0x1824 */ BgAurElev elevs[BG_AUR_ELEV_MAX];
    /* 0x2724 */ s32 elev_count;
    /* 0x2728 */ s32 elev_moving;     /* 0: waiting, 1: the elevators move */
    /* 0x272C */ s32 elev_timer;      /* -1: not triggered yet; then frames until they move (1000) */
    /* 0x2730 */ f32 up_start;        /* 12250 */
    /* 0x2734 */ f32 up_end;          /* 0 */
    /* 0x2738 */ f32 down_start;      /* 0 */
    /* 0x273C */ f32 down_end;        /* -12250 */
    /* 0x2740 */ f32 elev_time;       /* frames since they started moving (0..1000) */
    /* 0x2744 */ f32 elev_accel_time; /* 300: frames of the first phase */
} BgAurWork;                          /* size = 0x2748 (console) */

void bg_aur_load(void);
void bg_aur_init(void);
void bg_aur_pre_update(void);
void bg_aur_free(void);
void bg_aur_update(void);
void bg_aur_draw(void);
void bg_aur_unused_hook(void);
s32 bg_aur_model_func(s32 index, void* item);
s32 bg_aur_object_func(s32 index, void* item);

/* ---- the source file after bg_aur.c (name unknown) ---- */

/* One cell of a machine map (the selection screens keep the machines they offer as a grid of `rows` x
 * `cols` cells; sel.h SelCarMapCell has the same layout). The two types stay apart because the machine_map_*
 * functions take the map as void*: the selection screens (sel.c) keep SelCarMapCell maps, the garage and
 * customize menus MachineMapCell maps; MACHINE_MAP_* and SEL_MAP_CELL_* are the same bits. */
typedef struct MachineMapCell {
    /* 0x0 */ s16 machine; /* -1: empty */
    /* 0x2 */ u8 pad_2[2];
    /* 0x4 */ u32 flags; /* MACHINE_MAP_* */
} MachineMapCell;        /* size = 0x8 */

/* MachineMapCell.flags */
#define MACHINE_MAP_LOCKED 0x80000000u         /* shown but cannot be picked */
#define MACHINE_MAP_HIDDEN 0x40000000u         /* every cell starts hidden */
#define MACHINE_MAP_CUSTOM 0x20000000u         /* a custom machine (id 41 or more) */
#define MACHINE_MAP_UNLOCKED_PILOT 0x08000000u /* machine_map_init_available: its pilot is unlocked */

/* Number of rows of the default part colour table (machine_color_get_default). */
#define MACHINE_COLOR_ROW_NUM 75
#define MACHINE_COLOR_VARIANT_NUM 4

s32 jpeg_decode_image(const void* jpeg, s32 mode, void* out0, void* out1, void* out2, void* work);
void machine_color_set_custom(CustomMachine* machine);
u32 machine_color_get_default(s16 row, s16 variant);
void machine_color_begin(s16 part, s16 row);
void machine_color_end(void);
s32 machine_color_get_component(u32 color, s16 index);
void machine_color_set_component(u32* color, s16 index, u32 value);
void machine_map_init(const s16* machines, s16 count, void* map, s16 rows, s16 cols);
void machine_map_init_unlocked(const s16* machines, s16 count, void* map, s16 rows, s16 cols);
void machine_map_init_available(const s16* machines, s16 count, void* map, s16 rows, s16 cols);
s32 machine_map_contains(s16 machine, void* map, s16 rows, s16 cols);
s32 machine_map_get(s16 row, s16 col, void* map, s16 rows, s16 cols);
s32 machine_map_find(s16* row, s16* col, s16 machine, u32 skip_flags, void* map, s16 rows, s16 cols);
s16 machine_map_move_wrap(s16 machine, s16 drow, s16 dcol, void* map, s16 rows, s16 cols);
s16 machine_map_move_clamp(s16 machine, s16 drow, s16 dcol, void* map, s16 rows, s16 cols);
s16 machine_map_move_player(s16 player, s16 machine, s16 drow, s16 dcol, void* map, s16 rows, s16 cols);

#endif
