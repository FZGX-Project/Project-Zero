/* custom_memcard.h - custom_memcard.c of main.rel (main_rel 0x130EE8-0x131988): the memory card tasks of
 * the garage (custom machines): save / load the garage file (MEMCARD_FILE_GARAGE) of a slot, the automatic
 * save of the game data, and a quiet garage load the emblem editor runs.
 *
 * The functions main_rel 0x13198C-0x1332FB are decompiled in custom_memcard.c too, but they are the
 * first functions of sel_static_disp.c (the machine set-up screen display): their data (.data
 * 0x40F58-0x419DF) lies before the string "sel_static_disp.c" and they share the float pool of
 * sel_static_disp.c. SelMachineViewArg and g_custom_memcard_wait_msg below belong to that file as well. */
/* Subsystem document: docs/game/saves.md */
#ifndef FZGX_MAIN_CUSTOM_MEMCARD_H
#define FZGX_MAIN_CUSTOM_MEMCARD_H

#define UNIT_main_rel_custom_memcard

#include "game.h"

struct EventList;
typedef struct CustomMachine CustomMachine;

/* ---- custom_memcard.c ---------------------------------------------------------------------------- */

/* Custom machines in a garage file (MEMCARD_FILE_GARAGE holds CUSTOM_MEMCARD_MACHINE_NUM CustomMachine). */
#define CUSTOM_MEMCARD_MACHINE_NUM 4
/* Bytes of a garage file's payload (console 0x20700; CustomMachine is in main/archive.h). */
#define CUSTOM_MEMCARD_GARAGE_SIZE (CUSTOM_MEMCARD_MACHINE_NUM * sizeof(CustomMachine))

/* The states of the task (CustomMemcardWork.state, the handlers s_custom_memcard_states; the names are the
 * game's own, g_custom_memcard_state_names). */
enum CustomMemcardState {
    CUSTOM_MEMCARD_NONE = -1,
    CUSTOM_MEMCARD_GAME_INIT = 0,         /* the automatic save of the game data */
    CUSTOM_MEMCARD_GAME_PROCESS = 1,
    CUSTOM_MEMCARD_SAVE_INIT = 2,         /* save a garage */
    CUSTOM_MEMCARD_SAVE_PROCESS = 3,
    CUSTOM_MEMCARD_LOAD_INIT = 4,         /* load a garage */
    CUSTOM_MEMCARD_LOAD_PROCESS = 5,
    CUSTOM_MEMCARD_LIST_LOAD_INIT = 6,    /* list and load the garage files (no request starts it) */
    CUSTOM_MEMCARD_LIST_LOAD_PROCESS = 7,
    CUSTOM_MEMCARD_STATE_NUM
};

/* g_custom_memcard_state_names (.data 0x40E5C): the names of the states (debug; nothing reads them). */
extern const char* g_custom_memcard_state_names[CUSTOM_MEMCARD_STATE_NUM];

/* Starts the tasks "CustomMemcardMain" (in events_main) and "CustomMemcardDisp" (in events_disp); leaves
 * events_disp current. */
void custom_memcard_init(struct EventList* events_main, struct EventList* events_disp);
/* The task (event function): takes a requested state and runs the current one. */
void custom_memcard_main(void* arg);
/* The display task: draws nothing. */
void custom_memcard_disp(void* arg);
/* Ends both tasks. */
void custom_memcard_exit(void);
/* Saves the garage `machines` (CUSTOM_MEMCARD_MACHINE_NUM) to slot `chan` (ignored while a task runs). */
void custom_memcard_save_garage(CustomMachine* machines, s32 chan);
/* Loads the garage file of slot `chan` into `machines` (ignored while a task runs). */
void custom_memcard_load_garage(CustomMachine* machines, s32 chan);
/* Starts the automatic save of the game data (slot A; ignored while a task runs). */
void custom_memcard_save_game(void);
/* Non-zero while a task state runs. */
s32 custom_memcard_is_busy(void);
/* The slot of the last request. */
s32 custom_memcard_get_chan(void);
/* The emblem editor's garage load: loads the garage file of slot A (or B if only B has a card) quietly into
 * a buffer of its own (which is freed again unread). */
void custom_memcard_probe_start(void);
/* Non-zero while that load runs (until custom_memcard_probe_update ended it). */
s32 custom_memcard_probe_is_running(void);
/* Ends that load once the card is idle: 0 if none ran, else 1 (also while it still runs). */
s32 custom_memcard_probe_update(void);

/* ---- sel_static_disp.c (main_rel 0x13198C-0x1332FB, decompiled in custom_memcard.c) -------------- */

/* g_custom_memcard_wait_msg (g_custom_memcard_wait_msg): "Please wait a moment." per g_language ([0] English,
 * the others the Japanese text); the name entry of the title, sel and option modules shows it while
 * the name is saved. */
extern const char* g_custom_memcard_wait_msg[6];

struct SelMachineModel;
struct SelMachineDisp;
struct SelWait;
struct CarView;

/* The argument of the machine view draw callback main_rel 0x131C08, which the sel module and
 * sel_static_disp.c hand to main_rel 0x8D3F8 with a CarView to render a player's machine. Only the fields
 * the sel module fills are named. */
typedef struct SelMachineViewArg {
    /* 0x00 */ s16 player; /* the player whose machine is shown */
    /* 0x02 */ u8 pad_02[2];
    /* 0x04 */ struct SelCar* cars; /* the sel module's machine set-up cars (SelCar[PAD_MAX_CONTROLLERS]) */
    /* 0x08 */ struct SelRob* robs; /* and their extra models (SelRob[PAD_MAX_CONTROLLERS]) */
    /* 0x0C */ struct SelMachineModel* models;     /* the display models of the machines (SEL_MACHINE_NUM) */
    /* 0x10 */ struct SelMachineDisp* custom_disp; /* the part models of the custom machines */
    /* 0x14 */ s16 gma;                            /* which of the models (SelMachineSetup.disp_shift) */
    /* 0x16 */ u8 unused_16[6];
    /* 0x1C */ struct SelWait* waits; /* the players' waits of the current sel scene */
    /* 0x20 */ struct CarView* views;  /* the machine views (sel_static_disp.c renders the players' machines
                                          into them with main_rel 0x131C08) */
    /* 0x24 */ struct CarView* views2; /* the second set (sel_static_disp.c, with main_rel 0x131B90) */
    /* 0x28 */ u8 unused_28[0x10];
    /* 0x38 */ Vec pos;               /* the camera position of the views (main_rel 0x131C08 / 0x131B90 look
                                         from it at look_at) */
    /* 0x44 */ Vec look_at;           /* the point the camera looks at (set with pos by sel_static_disp.c) */
    /* 0x50 */ s32 locked[PAD_MAX_CONTROLLERS]; /* per player: the machine is not unlocked yet */
    /* 0x60 */ u8 unused_60[4];
    /* 0x64 */ s16 link_player; /* AX link: the player whose machine the view shows (ax_link_get_machine); the
                                   arcade map sets it from main_rel 0xD66B0 */
    /* 0x66 */ u8 pad_66[2];
} SelMachineViewArg; /* size = 0x68 */

/* Draws the pilot (cars[player]) and the extra models (robs[player]) of a player's machine, seen from eye
 * looking at at; dimmed if locked is 1. */
void sel_disp_pilot_models(s16 player, Vec eye, Vec at, struct SelCar* cars, struct SelRob* robs, u32 locked);
/* CarViewDrawFunc (arg: SelMachineViewArg): the pilot models of the view's player. Returns 0. */
s32 sel_pilot_view_draw(void* arg);
/* CarViewDrawFunc (arg: SelMachineViewArg): the machine of the view's player, with its emblems. Returns 0. */
s32 sel_machine_view_draw(void* arg);

/* "SelS_MachineConfigDisp" (EventFunc; arg: the SelMachineSetup of archive.c's machine set-up screen, the same
 * object as SelMachineViewArg): the link (RACE_SETUP_FLAG_AX) or the local display. */
void sel_machine_config_disp(void* arg);
/* The machine set-up screen of the AX link mode. */
void sel_machine_config_disp_link(SelMachineViewArg* arg);
/* The machine set-up screen of the console game. */
void sel_machine_config_disp_local(SelMachineViewArg* arg);
/* AX link mode: the name and license of every linked player other than this cabinet's. */
void sel_disp_link_entries(void);

#endif
