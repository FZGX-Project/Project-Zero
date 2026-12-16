/* reset.h - reset.c of main.rel: the console reset. Watches the reset button and the B + X + START
 * pad combination (pads read by _prolog.c), and restarts the game with OSResetSystem from the
 * places that poll for it (reset_check: main_prolog's main loop and its disc-error wait function, the
 * file reads and loading waits of load.c, som.c, bg_common.c, game.c, sel.c and story_mode.c, and
 * profile_epilog) once no memory card write is in progress. While the progressive-scan prompt is shown
 * (and no disc error screen waits) a reset request restarts the prompt instead. */
/* Subsystem document: docs/game/program.md */
#ifndef FZGX_MAIN_RESET_H
#define FZGX_MAIN_RESET_H

#define UNIT_main_rel_reset

#include "game.h"

/* Pad buttons that request a reset when held together on any port (B + X + START). */
#define RESET_PAD_BUTTONS (PAD_BUTTON_B | PAD_BUTTON_X | PAD_BUTTON_START)
/* reset_watch_input requests a reset once the combination was held for more than this many reads. */
#define RESET_HOLD_FRAMES 30.0

/* Reset code passed to OSResetSystem (read back with OSGetResetCode after the restart). */
#define RESET_CODE_PAD 1    /* the pad combination */
#define RESET_CODE_BUTTON 2 /* the console's reset button was pressed and released */

void reset_check(void);
void reset_watch_input(const PADStatus* status);
void reset_now(void);
u8 reset_is_requested(void);

#endif
