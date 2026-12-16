/* replay_mode.h - the replay read from the replay buffer (.text 0x0-0xA3F) and the "menu" and "wait" scenes
 * (.text 0xBCC-0xFAB) of the replay module (fze.replay.rel):
 * the player picks a replay saved on the memory card ("menu", the replay memory card menu of main.rel
 * rep_memcard), then a few frames' pause ("wait") before the replay race or the return to the menu. The
 * scene table is in replay/_prolog.c (see replay/_prolog.h). Source file name: "replay_mode.c" (the file
 * name of the allocations).
 * Declares replay_mode.c's functions and global; replay/_prolog.h includes it. */
/* Subsystem document: docs/game/menus.md */
#ifndef FZGX_REPLAY_REPLAY_MODE_H
#define FZGX_REPLAY_REPLAY_MODE_H

#define UNIT_replay_replay_mode

#include "game.h"

/* Reading the replay copied into the replay buffer: the header, then the race that plays it back is set
 * up (called by the "wait" scene; name registered: replay_read_header), and the racer records and events
 * behind it (g_game_replay_start_func of the "watch" scene; name registered: replay_read_racers). */
void replay_read_header(void);
void replay_read_racers(void);

/* The "menu" scene (SMD_REPLAY_MENU): init, update, exit (names registered: replay_menu_init,
 * replay_menu_update, replay_menu_exit). */
void replay_menu_init(void);
void replay_menu_update(void);
void replay_menu_exit(void);

/* The "wait" scene (SMD_REPLAY_WAIT): init, update, exit (names registered: replay_wait_init,
 * replay_wait_update, replay_wait_exit). */
void replay_wait_init(void);
void replay_wait_update(void);
void replay_wait_exit(void);

/* g_replay_copied: what rep_memcard_take_replay returned when the "menu" scene ended (1: the picked
 * replay was copied into the replay buffer); nothing in the game reads it. */
extern s32 g_replay_copied;

#endif
