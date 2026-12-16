/* driver.h - funcdb unit "driver" of main.rel. It holds several original source files:
 *
 * driver.c (main_rel 0xA7294-0xA8D4B, the string "driver.c"): the pilots sitting in the machines. Each
 * machine model (SelMachineModel) has up to three pilot models (the pilot and the extra models of
 * sel_machine_get_variant), loaded from "chara/<name>_100.gma/.tpl". A pilot is posed every frame from
 * its machine: the chest and the head lean with the machine's motion, the arms are solved (two-bone
 * inverse kinematics) so that the hands hold the steering wheel, which turns with the steering. The
 * pose works on ten bone matrices (s_driver_bone_ids) that the pilot's models are skinned with.
 *
 * Retrace callbacks (main_rel 0xA8D4C-0xA8DD3): a retrace counter and the controller poll after every
 * retrace. No string names their source file.
 *
 * print.c (main_rel 0xA8DD4-0xA96FB, the strings "[ERROR] print.c : ..."): debug text output. Texts
 * are collected in a list of up to PRINT_ENTRY_MAX entries (position, colour, layer) and drawn with the
 * font of their layer by print_draw; print_begin_frame (once per frame, main loop) drops every entry
 * that is not marked PRINT_FLAG_KEEP and the older of two entries at the same place.
 *
 * The module modes (main_rel 0xA96FC-): the modes run by a menu module (fze.<name>.rel) load it and
 * call its hooks (g_driver_module_frame ...). No string names their source file.
 *
 * 2D drawing (main_rel 0xA9868-0xAA58F): untextured lines, rectangles and triangle strips in screen
 * pixels (debug overlays, the overscan lines, editor frames). No string names their source file.
 *
 * main_rel 0xAA590 (the memory card work initialisation) belongs to memcard.c (unit_overrides.csv). */
/* Subsystem document: docs/game/race.md */
#ifndef FZGX_MAIN_DRIVER_H
#define FZGX_MAIN_DRIVER_H

#define UNIT_main_rel_driver

#include "game.h"
#include "dol/avload.h"
#include "main/archive.h"
#include "main/car.h"

/* ------------------------------------------------------------------------------------------------
 * driver.c
 * --------------------------------------------------------------------------------------------- */

/* Bone matrices of a pilot (Driver.bone_mtx; s_driver_bone_ids gives the model bone of each):
 * 0 root, 1 chest, 2 head, 3/4 right upper arm/forearm, 5/6 left upper arm/forearm (mirrored 3/4),
 * 7 a bone below the chest, 9 and 8 a mirrored pair (probably the legs). */
#define DRIVER_BONE_NUM 10
#define DRIVER_BONE_ROOT 0
#define DRIVER_BONE_CHEST 1
#define DRIVER_BONE_HEAD 2
#define DRIVER_BONE_ARM_R_UPPER 3
#define DRIVER_BONE_ARM_R_LOWER 4
#define DRIVER_BONE_ARM_L_UPPER 5
#define DRIVER_BONE_ARM_L_LOWER 6
#define DRIVER_BONE_LOWER 7
#define DRIVER_BONE_SIDE_L 8 /* mirror of DRIVER_BONE_SIDE_R */
#define DRIVER_BONE_SIDE_R 9

/* Number of pilot models (model ids 0..43, sel_machine_get_model / sel_machine_get_variant). */
#define DRIVER_MODEL_NUM 44

/* Pilot models of a machine (SelMachineModel.drivers: the pilot and the extra models). */
#define DRIVER_PER_MACHINE (1 + SEL_VARIANT_NUM)

/* Cockpit parts of custom machines (SelMachineDisp.records[1].part_id, the machine's SelMachineModel.custom): part
 * ids DRIVER_COCKPIT_FIRST .. DRIVER_COCKPIT_FIRST + DRIVER_COCKPIT_NUM - 1 have a seat position of their own. */
#define DRIVER_COCKPIT_FIRST 25
#define DRIVER_COCKPIT_NUM 25

/* A pilot model sitting in a machine (allocated by driver_create_all, 0x30C bytes). */
typedef struct Driver {
    /* 0x000 */ Mtx chest_rest; /* bone matrix 1 (chest) of the rest pose: the pose starts from it */
    /* 0x030 */ Mtx shoulder_r; /* rest pose of bone 3 relative to bone 1 */
    /* 0x060 */ Mtx shoulder_l; /* rest pose of bone 5 relative to bone 1 */
    /* 0x090 */ Mtx neck;       /* rest pose of bone 2 relative to bone 1 */
    /* 0x0C0 */ Vec hand_r;     /* where the right hand holds the wheel (model space) */
    /* 0x0CC */ Vec hand_l;     /* where the left hand holds the wheel */
    /* 0x0D8 */ f32 head_rot_z; /* degrees, eased towards the machine's motion */
    /* 0x0DC */ f32 chest_rot_y;
    /* 0x0E0 */ f32 chest_rot_x;
    /* 0x0E4 */ f32 chest_rot_z;
    /* 0x0E8 */ u8 model;  /* pilot model id (0..DRIVER_MODEL_NUM - 1) */
    /* 0x0E9 */ u8 custom; /* the machine is a custom one (id >= SEL_MACHINE_NUM) */
    /* 0x0EA */ s16 rot_y; /* orientation of the seat (from the machine's matrix) */
    /* 0x0EC */ s16 rot_x;
    /* 0x0EE */ s16 rot_z;
    /* 0x0F0 */ Vec pos;             /* position of the seat */
    /* 0x0FC */ CarPilotPart* parts; /* the models drawn (g_pilot_parts[model]) */
    /* 0x100 */ s32 part_num;
    /* 0x104 */ Gma* gma; /* "<name>_100.gma" */
    /* 0x108 */ Tpl* tpl; /* "<name>_100.tpl" */
    /* 0x10C */ f32 upper_arm_len;
    /* 0x110 */ f32 forearm_len;
    /* 0x114 */ Vec seat;                      /* position of the seat in the machine */
    /* 0x120 */ Vec seat_adjust;               /* extra seat offset of some pilots in custom machines */
    /* 0x12C */ Mtx bone_mtx[DRIVER_BONE_NUM]; /* model space */
} Driver;                                      /* size = 0x30C (console) */

void driver_create_all(SelMachineModel* models, u32 num);
void driver_load_colors(SelMachineModel* models, u32 num);
void driver_load_color(SelMachineModel* model, s32 color);
void driver_free_machine(SelMachineModel* model);
void driver_update_machine(SelMachineModel* model);
void driver_draw_machine(SelMachineModel* model, s32 scaled);
void driver_gallery_alloc(void);
void driver_gallery_create(void);
void driver_gallery_draw(s32 model, const Vec* seat);
void driver_gallery_free(void);
void driver_get_cockpit_seat(s32 part, Vec* seat);

/* ------------------------------------------------------------------------------------------------
 * Retrace callbacks
 * --------------------------------------------------------------------------------------------- */

void retrace_init(void);
u32 retrace_get_count(void);

/* ------------------------------------------------------------------------------------------------
 * print.c
 * --------------------------------------------------------------------------------------------- */

/* Entries of the text list (the last one is never used: a text is refused when the count would
 * reach PRINT_ENTRY_MAX). */
#define PRINT_ENTRY_MAX 256
/* Bytes of the text buffer (all texts of the list with their terminators). */
#define PRINT_TEXT_SIZE 0x1000
/* Layers (each drawn with its font, s_print_layer_font). */
#define PRINT_LAYER_NUM 3

/* PrintEntry.flags */
#define PRINT_FLAG_KEEP 0x1  /* the entry survives print_begin_frame (nothing sets it) */
#define PRINT_FLAG_PIXEL 0x2 /* x / y / column are pixels; otherwise character cells */

/* One text of the list; s_print_cur holds the settings of the next one. Colours have 2 bits per
 * channel: r (bits 7-6), g (5-4), b (3-2), a (1-0); each channel is expanded as (bits << 6) | 0x3F. */
typedef struct PrintEntry {
    /* 0x0 */ u8 layer;
    /* 0x1 */ u8 color;
    /* 0x2 */ u8 flags; /* PRINT_FLAG_* */
    /* 0x3 */ u8 pad_3; /* alignment */
    /* 0x4 */ s16 x;
    /* 0x6 */ s16 y;
    /* 0x8 */ s16 column; /* offset from x where the text starts: the end of the previous text */
    /* 0xA */ u8 pad_A[2]; /* alignment */
    /* 0xC */ char* text; /* in s_print_text; for s_print_cur: where the next text is stored */
} PrintEntry;             /* size = 0x10 (console) */

void print_printf(const char* format, ...);
void print_puts(const char* text);
void print_locate(s32 x, s32 y);
void print_locate_pixel(s32 x, s32 y);
void print_set_color(u8 color);
void print_clear(void);
void print_begin_frame(void);
void print_draw(u8 layer);
void print_cur_set_layer(u8 layer);
void print_cur_set_color(u8 color);
void print_cur_locate(s32 x, s32 y);
void print_cur_locate_pixel(s32 x, s32 y);
s32 print_cur_puts(const char* text);
void print_clear_all(void);
void print_enable(void);
void print_disable(void);

/* ------------------------------------------------------------------------------------------------
 * Module modes
 * --------------------------------------------------------------------------------------------- */

typedef void (*DriverFunc)(void);

/* g_driver_module_frame: called every frame (main_rel 0xA9764). */
extern DriverFunc g_driver_module_frame;
/* g_driver_module_tasks: runs the module's task lists. */
extern DriverFunc g_driver_module_tasks;
/* g_driver_scene_start: starts the module's current submode; sets
 * g_driver_scene_update and g_driver_scene_exit. */
extern DriverFunc g_driver_scene_start;
/* g_driver_scene_update: update of the current submode (main_rel 0xA9810). */
extern DriverFunc g_driver_scene_update;
/* g_driver_scene_exit: end of the current submode (main_rel 0xA983C). */
extern DriverFunc g_driver_scene_exit;

/* g_module_mode_heap: the scene heap module_mode_init made for the current mode (nothing reads it). */
extern s32 g_module_mode_heap;

/* The functions of the menu module modes in the mode table (ModeEntry: init, update, draw, exit) and
 * of their submodes (SubmodeEntry: init, update, exit). */
void module_mode_init(void);
void module_mode_update(void);
void module_mode_run_tasks(void);
void module_mode_exit(void);
void module_submode_init(void);
void module_submode_update(void);
void module_submode_exit(void);

/* ------------------------------------------------------------------------------------------------
 * 2D drawing (main_rel 0xA9868-0xAA58F)
 * --------------------------------------------------------------------------------------------- */

/* Untextured 2D primitives in screen pixels (640 x 480, origin top left), one colour per vertex
 * (GXColor4u8). draw2d_begin sets up the GX state and an orthographic projection; draw2d_end puts
 * back the perspective projection that was set before. The primitives draw nothing before the first
 * draw2d_begin. Lines and rectangles are drawn through the pixel centres (+0.5). Colours are passed by
 * address (the console code takes them by value, i.e. a copy passed by address). */
void draw2d_begin(void);
void draw2d_line(s16 x0, s16 y0, s16 x1, s16 y1, const GXColor* color);
void draw2d_rect_frame(s16 x, s16 y, s16 w, s16 h, const GXColor* color);
void draw2d_rect_fill(s16 x, s16 y, s16 w, s16 h, const GXColor* color);
void draw2d_rect_gradient(s16 x, s16 y, s16 w, s16 h, const GXColor* color_tl, const GXColor* color_tr,
                          const GXColor* color_br, const GXColor* color_bl);
void draw2d_triangle_strip(const s16* xs, const s16* ys, const GXColor* colors, u16 num);
void draw2d_end(void);

#endif
