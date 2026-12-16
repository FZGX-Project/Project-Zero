/* _prolog.h - the module glue of the replay module (fze.replay.rel, "replay mode" of the main menu):
 * entry points, the driver hooks, the scene table, the "watch" scene and the hooks of the replay race.
 *
 * The module runs one submode ("scene") at a time (SMD_REPLAY_MENU .. SMD_REPLAY_WAIT, main/_prolog.h):
 *   "menu"  (replay_mode.c) the player picks a replay saved on the memory card;
 *   "wait"  (replay_mode.c) a few frames' pause; frees the menu's buffer and, when the next scene is
 *           "watch", sets up the race from the replay (main_rel game.c, game_sub_start + replay_race_setup);
 *   "watch" the replay runs as a race until it ends, then back to "menu" through "wait".
 * main.rel's driver calls the scene's update and exit functions; replay_scene_start starts the scene of
 * the current submode.
 *
 * Source file: the module has no file name string for this code. The .bss accesses show that the
 * whole module is one translation unit in the original (replay_mode.c addresses the variables at .bss
 * 0x3C..0x50 and replay_read_header those at 0x0..0x37 from the same base, .bss 0x0), so this file (0xA40-0xBCB)
 * and replay_mode.c (0xBCC-0xFAB, replay_read_header/replay_read_racers at 0x0-0xA3F) are one file in the original.
 * Declares ReplayScene, the module's globals and _prolog.c's functions; used by _prolog.c, replay_mode.c and the
 * module table (dol/modules.c); how the menu modules are loaded and linked: docs/ARCHITECTURE.md "Menu modules". */
/* Subsystem document: docs/game/menus.md */
#ifndef FZGX_REPLAY__PROLOG_H
#define FZGX_REPLAY__PROLOG_H

#define UNIT_replay__prolog

#include "game.h"

struct GameSettings;

/* One submode of the replay module (SMD_REPLAY_MENU .. SMD_REPLAY_WAIT): name (unused by the code) and
 * its functions. */
typedef struct ReplayScene {
    /* 0x00 */ const char* name;
    /* 0x04 */ void (*init)(void);
    /* 0x08 */ void (*update)(void);
    /* 0x0C */ void (*exit)(void);
} ReplayScene; /* size = 0x10 */

/* Module entry points (called through the module table, see dol/modules.c). */
void replay_prolog(void);
void replay_epilog(void);

/* Hooks the module installs in main.rel's driver (g_driver_module_frame, g_driver_module_tasks,
 * g_driver_scene_start); the first two do nothing. */
void replay_frame(void);
void replay_run_tasks(void);
void replay_scene_start(void);

/* The race that plays a replay back: its set-up (installed with game_sub_start by replay_read_header) and the hooks it
 * installs in the race set-up block (GameSettings.race_end_hook, GameSettings.race_start_hook). */
void replay_race_setup(struct GameSettings* settings);
s32 replay_race_check_end(struct GameSettings* settings);
s32 replay_race_on_start(struct GameSettings* settings);

/* The "watch" scene (SMD_REPLAY_WATCH). */
void replay_watch_init(void);
void replay_watch_update(void);
void replay_watch_exit(void);

/* g_replay_watch_done (lbl_13_bss_3C): set when a replay has been watched to its end, cleared when the
 * module starts; the "menu" scene (replay_mode.c) starts with a different fade-in when it is set. */
extern u8 g_replay_watch_done;

/* g_replay_next_submode (lbl_13_bss_40): the scene the "wait" scene switches to (SMD_REPLAY_WATCH after
 * a replay was picked in the menu, SMD_REPLAY_MENU after watching one). The dtk object is 0xC bytes:
 * the console layout puts two variables of replay_mode.c right behind it (only addressed from the
 * module's .bss base): a pointer at 0x44 (the menu's buffer) and a u8 at 0x48. */
extern s32 g_replay_next_submode;

/* The functions of the "menu" and "wait" scenes that the scene table in _prolog.c refers to. Included last
 * (after everything this header declares) so that replay_mode.h may include this header. */
#include "replay/replay_mode.h"

#endif
