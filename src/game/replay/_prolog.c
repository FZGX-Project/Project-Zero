/* _prolog.c - the module glue of the replay module (fze.replay.rel): entry points, driver hooks, scene
 * table, the "watch" scene and the hooks of the replay race (see replay/_prolog.h). */
/* Subsystem document: docs/game/menus.md */
/* clang-format off */
#include "game.h"
#include "replay/_prolog.h"
#include "main/_prolog.h"
#include "main/driver.h"
#include "main/game_c.h"
#include "main/enemy_ctrl.h"
/* clang-format on */

/* ---------------------------------------------------------------------------------------------- */
/* Data                                                                                           */
/* ---------------------------------------------------------------------------------------------- */

/* Number of submodes of the replay module (SMD_REPLAY_MENU .. SMD_REPLAY_WAIT). */
#define REPLAY_SCENE_NUM (SMD_REPLAY_BOTTOM - SMD_REPLAY_MENU)

/* s_scenes (lbl_13_data_18; names lbl_13_data_0, _8, _10): the scenes, indexed by
 * g_game_submode - SMD_REPLAY_MENU. "menu" and "wait" are in replay_mode.c. */
static const ReplayScene s_scenes[REPLAY_SCENE_NUM] = {
    {"menu", replay_menu_init, replay_menu_update, replay_menu_exit},
    {"watch", replay_watch_init, replay_watch_update, replay_watch_exit},
    {"wait", replay_wait_init, replay_wait_update, replay_wait_exit},
};

/* s_replay_unk_38 (lbl_13_bss_38): cleared by replay_race_setup and never read, so no use tells what it is. */
static s32 s_replay_unk_38;

/* .bss 0x3C */
u8 g_replay_watch_done;

/* .bss 0x40 (see replay/_prolog.h for the rest of the dtk object) */
s32 g_replay_next_submode;

/* ---------------------------------------------------------------------------------------------- */
/* The replay race                                                                                */
/* ---------------------------------------------------------------------------------------------- */

/* Race hook GameSettings.race_end_hook: 0, the race never ends by itself (it ends when the replay has run out,
 * game_race_update). */
/* @orig replay 0x00000A40 */
s32 replay_race_check_end(GameSettings* settings) {
    (void)settings;
    return 0;
}

/* Race hook GameSettings.race_start_hook: hides the race HUD (hud_hide_all clears enemy_ctrl.c's 16-byte block). */
/* @orig replay 0x00000A48 */
s32 replay_race_on_start(GameSettings* settings) {
    (void)settings;
    hud_hide_all();
    return 0;
}

/* Set-up of the race that plays the replay back (installed with game_sub_start by replay_read_header): its hooks. */
/* @orig replay 0x00000A6C */
void replay_race_setup(GameSettings* settings) {
    settings->race_end_hook = replay_race_check_end;
    settings->race_start_hook = replay_race_on_start;
    s_replay_unk_38 = 0;
}

/* ---------------------------------------------------------------------------------------------- */
/* Module                                                                                         */
/* ---------------------------------------------------------------------------------------------- */

/* Module start: the driver hooks; the module starts with the menu scene. */
/* @orig replay 0x00000A94 */
void replay_prolog(void) {
    g_driver_module_frame = replay_frame;
    g_driver_module_tasks = replay_run_tasks;
    g_driver_scene_start = replay_scene_start;
    g_game_next_submode = SMD_REPLAY_MENU;
    print_clear();
    g_replay_watch_done = 0;
}

/* Driver hook, every frame: nothing to do. */
/* @orig replay 0x00000AFC */
void replay_frame(void) {}

/* Driver hook: the module has no task lists of its own. */
/* @orig replay 0x00000B00 */
void replay_run_tasks(void) {}

/* Module end: nothing to release (the scenes free what they allocate). */
/* @orig replay 0x00000B04 */
void replay_epilog(void) {}

/* Driver hook: starts the scene g_game_submode (its update and exit functions go to the driver). */
/* @orig replay 0x00000B08 */
void replay_scene_start(void) {
    const ReplayScene* scene = &s_scenes[g_game_submode - SMD_REPLAY_MENU];

    g_driver_scene_update = scene->update;
    g_driver_scene_exit = scene->exit;
    scene->init();
}

/* ---------------------------------------------------------------------------------------------- */
/* Scene "watch" (SMD_REPLAY_WATCH)                                                               */
/* ---------------------------------------------------------------------------------------------- */

/* The race was set up by the "wait" scene (replay_read_header); replay_read_racers restores the racers from the replay
 * once main.rel has loaded it into the replay buffer. */
/* @orig replay 0x00000B64 */
void replay_watch_init(void) {
    g_game_replay_start_func = replay_read_racers;
}

/* Exit function of the replay "watch" scene; it has nothing to undo. */
/* @orig replay 0x00000B78 */
void replay_watch_exit(void) {}

/* Runs the race a frame (game_sub_update, nonzero once it has ended); at its end, back to the menu through
 * the "wait" scene. */
/* @orig replay 0x00000B7C */
void replay_watch_update(void) {
    if (game_sub_update() != 0) {
        g_replay_watch_done = 1;
        g_game_next_submode = SMD_REPLAY_WAIT;
        g_replay_next_submode = SMD_REPLAY_MENU;
    }
}
