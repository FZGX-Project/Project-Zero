/* winning.h - the winning module (fze.winning.rel, source file "winning.c"): after a Grand Prix the
 * ceremony in the studio of the "winning" background (bg_win.c): the GameCube "winning run" (the
 * player's machine races alone through the arena while the result board is shown, then the podium
 * with the first three pilots and a crowd of the other pilots), the multi-player podium (VS), the
 * arcade first place and arcade ending (with the staff roll), and the debug menu of the module
 * (SMD_WIN_MENU, entered from the title screen). See winning.c.
 * Declares WinningScene, the module's constants and winning.c's functions; used by winning.c, the module table
 * (dol/modules.c) and main.rel's rob.c; how the menu modules are loaded and linked: docs/ARCHITECTURE.md "Menu
 * modules". */
/* Subsystem document: docs/game/menus.md */
#ifndef FZGX_WINNING_WINNING_H
#define FZGX_WINNING_WINNING_H

#define UNIT_winning_winning

#include "game.h"

struct EventList;
struct SelCar;

/* ---- flags (s_flags) ---------------------------------------------------------------------------- */

#define WINNING_FLAG_RUN 0x00000001u      /* a sequence runs (winning_run_start / winning_run_update) */
#define WINNING_FLAG_AC_END 0x00000002u   /* the arcade ending: the staff roll ("SEQ: AC END") */
#define WINNING_FLAG_AC_1ST 0x00000004u   /* the arcade first place ("SEQ: AC 1st") */
#define WINNING_FLAG_RANK_1ST 0x00000008u /* the GameCube winning run of the Grand Prix champion */
#define WINNING_FLAG_RANK_2ND 0x00000010u /* ... of the second */
#define WINNING_FLAG_RANK_3RD 0x00000020u /* ... of the third */
#define WINNING_FLAG_RANK_LOW 0x00000040u /* ... of a lower place: no podium of the player */
#define WINNING_FLAGS_GP 0x00000078u      /* one of the four: the GameCube winning run */
#define WINNING_FLAG_VS 0x00000080u       /* the multi-player podium (g_car_race_info.vs_players players) */
/* The podium is shown (winning_ceremony_show; the VS podium from the start): the pilots not in close-up use a
 * less detailed model set. */
#define WINNING_FLAG_CEREMONY 0x04000000u
#define WINNING_FLAG_LEAVING 0x10000000u    /* the closing fade runs; winning_leave follows (winning_frame) */
#define WINNING_FLAG_DEBUG_MENU 0x20000000u /* the module was started from the title screen */
/* Set by winning_prolog; winning_run_start sets it for the winning run and clears it for the arcade sequences,
 * which set it when the machines start (frame 350). While it is set the computer control of the race runs
 * (winning_race_update). */
#define WINNING_FLAG_CPU_CONTROL 0x40000000u
#define WINNING_FLAG_SEL 0x80000000u /* debug menu "SEL: ON": winning_debug_update / winning_debug_draw run */

/* ---- tables ------------------------------------------------------------------------------------- */

/* One submode of the module (SMD_WIN_MENU, SMD_WIN_WINNING). */
typedef struct WinningScene {
    /* 0x00 */ const char* name;
    /* 0x04 */ void (*init)(void);
    /* 0x08 */ void (*update)(void);
    /* 0x0C */ void (*exit)(void);
} WinningScene; /* size = 0x10 (console) */

/* Pilot models (s_robs): the racers on the podium (s_racer_num) and the extra models of machines with
 * variants (sel_machine_get_kind). */
#define WINNING_ROB_NUM 12
/* Pilot models of the crowd behind the podium (s_crowd). */
#define WINNING_CROWD_NUM 29

/* ---- functions ---------------------------------------------------------------------------------- */

/* Module entry points (called through the module table, see dol/modules.c). */
void winning_prolog(void);
void winning_epilog(void);

/* Driver hooks (g_driver_module_frame, g_driver_module_tasks, g_driver_scene_start). */
void winning_frame(void);
void winning_run_tasks(void);
void winning_scene_start(void);

/* SMD_WIN_MENU */
void winning_menu_init(void);
void winning_menu_update(void);
void winning_menu_exit(void);

void winning_leave(void);
void winning_finish(void);
void winning_run_start(void);
void winning_run_update(void);

/* SMD_WIN_WINNING */
void winning_scene_init(void);
void winning_scene_update(void);
void winning_scene_exit(void);

void winning_setup(struct EventList* list_a, struct EventList* list_b);
void winning_calc_task(void* arg);
void winning_disp_task(void* arg);
void winning_cleanup(struct EventList* list_a, struct EventList* list_b);

/* The pilot models of the podium. */
void winning_rob_create(s16 model, s16 slot, s16 racer, u32 gma_mask);
void winning_rob_update_look(struct SelCar* rob);
void winning_rob_place_task(void* arg);
void winning_robs_create(void);
void winning_robs_update(void);
void winning_robs_free(void);
void winning_plates_draw(void);

/* The crowd of the other pilots. */
void winning_crowd_init(void);
void winning_crowd_create(void);
void winning_crowd_place_task(void* arg);
void winning_crowd_rob_create(s16 model);
void winning_crowd_free(void);

void winning_ceremony_show(void);

/* The stage, the race of the winning run and the debug menu. */
void winning_stage_init(void);
void winning_stage_update(void);
void winning_stage_free(void);
void winning_race_init(void);
void winning_race_update(void);
void winning_race_draw(void);
void winning_race_free(void);
void winning_debug_update(void);
void winning_debug_draw(void);

/* The result board of the winning run and the unlock notices. */
void winning_result_init(void);
void winning_result_draw(void);
void winning_diamond_cup_notice_draw(f32 alpha);
void winning_master_class_notice_draw(f32 alpha);

/* For rob.c: in MD_WINNING the number of podium racers with pilot 34, else 0. */
u8 winning_get_spade_count(void);

/* The light of the pilot models ("mot_light_calc", "mot_light_disp"). */
void winning_light_calc_task(void* arg);
void winning_light_disp_task(void* arg);

#endif
