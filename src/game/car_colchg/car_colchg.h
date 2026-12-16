/* car_colchg.h - the car colour change module (fze.car_colchg.rel, mode MD_CARCOLCHG, source file "car_colchg.c"):
 * a debug tool to try colours on the materials of a machine; declares its structures and the functions of
 * car_colchg.c. Its submodes (SMD_CARCOLCHG_MENU .. SMD_CARCOLCHG_EZSEL, the scene
 * table s_colchg_scenes):
 *  - MENU: a menu with one entry ("machine select");
 *  - SELCAR: choose the machine (left / right); both views show it turning;
 *  - SELMATE ("SELTEX" in the scene table): choose one of the machine's colour patches
 *    (g_car_color_patches, car.h); the chosen patch blinks black / white;
 *  - CHGCOL: change the R, G, B components of the chosen patch's colour;
 *  - EZSEL: a text-only machine select; LOAD / SAVE: placeholders ("Select Load Data", "Save?").
 * START (any submode) goes to SAVE, B in SAVE back to the title screen.
 * Used by car_colchg.c and the module table (dol/modules.c); how the menu modules are loaded and linked:
 * docs/ARCHITECTURE.md "Menu modules". */
/* Subsystem document: docs/game/menus.md */
#ifndef FZGX_CAR_COLCHG_CAR_COLCHG_H
#define FZGX_CAR_COLCHG_CAR_COLCHG_H

#define UNIT_car_colchg_car_colchg

#include "game.h"

/* The editing state (s_colchg_state, allocated and cleared by car_colchg_prolog). */
typedef struct ColchgState {
    /* 0x0 */ s16 machine;   /* the machine (0..SEL_MACHINE_NUM - 1); its patches: g_car_color_patches[0][machine] */
    /* 0x2 */ s16 mat_id;    /* CarColorPatch.mat_id of the chosen patch (shown by colchg_selmate_disp) */
    /* 0x4 */ s16 patch;     /* index of the chosen patch */
    /* 0x6 */ s16 component; /* the colour component CHGCOL changes: 0 R, 1 G, 2 B */
    /* 0x8 */ u8 unused_8[4]; /* not used by the game (zero: car_colchg_prolog clears the block) */
    /* 0xC */ s16 slot; /* model slot the views draw (car_model_draw); never set by the module (0) */
    /* 0xE */ u8 unused_E[2]; /* not used by the game */
} ColchgState; /* size = 0x10 */

/* One submode of the module (SMD_CARCOLCHG_TOP .. SMD_CARCOLCHG_BOTTOM): its name and functions. */
typedef struct ColchgScene {
    /* 0x00 */ char name[0x20];
    /* 0x20 */ void (*init)(void);
    /* 0x24 */ void (*update)(void);
    /* 0x28 */ void (*exit)(void);
} ColchgScene; /* size = 0x2C */

/* Module entry points (called through the module table, see dol/modules.c). */
void car_colchg_prolog(void);
void car_colchg_epilog(void);

/* Driver hooks (g_driver_module_frame, g_driver_module_tasks). */
void colchg_frame(void);
void colchg_run_tasks(void);

/* The submodes: init / update / exit (s_colchg_scenes) and their display events (event argument: the machine
 * models, or NULL). */
void colchg_menu_init(void);
void colchg_menu_update(void);
void colchg_menu_exit(void);
void colchg_selcar_init(void);
void colchg_selcar_update(void);
void colchg_selcar_exit(void);
void colchg_selmate_init(void);
void colchg_selmate_update(void);
void colchg_selmate_exit(void);
void colchg_chgcol_init(void);
void colchg_chgcol_update(void);
void colchg_chgcol_exit(void);
void colchg_ezsel_init(void);
void colchg_ezsel_update(void);
void colchg_ezsel_exit(void);
void colchg_save_init(void);
void colchg_save_update(void);
void colchg_save_exit(void);
void colchg_load_init(void);
void colchg_load_update(void);
void colchg_load_exit(void);
void colchg_menu_disp(void* arg);
void colchg_selcar_disp(void* arg);
void colchg_selmate_disp(void* arg);
void colchg_chgcol_disp(void* arg);
void colchg_ezsel_disp(void* arg);
void colchg_save_disp(void* arg);
void colchg_load_disp(void* arg);

/* "light_calc" event (event list 2, level 3): the scene's light. */
void colchg_light_calc(void* arg);

/* Fills s_colchg_models with the models of all machines (SELCAR and LOAD start). */
void colchg_load_models(void);

/* Driver hook g_driver_scene_start: starts the submode g_game_submode (s_colchg_scenes). */
void colchg_scene_start(void);

/* What the two machine views draw (CarViewDrawFunc; argument: the machine's SelMachineModel). */
s32 colchg_draw_view_top(void* arg);
s32 colchg_draw_view_bottom(void* arg);

#endif
