/* The diagnostics' view of the game (docs/DIAGNOSTICS.md): scene changes, module loads, race start / end for the
 * session log, and the state summary of problem reports and fatal errors. It only reads the game's state (never
 * writes it), so runs stay identical with or without it. */
#ifndef FZGX_APP_DIAG_GAME_H
#define FZGX_APP_DIAG_GAME_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Logs every module (REL) load from now on. */
void diag_game_install(void);
/* After each presented frame: logs scene (mode / submode) changes, race start, the players' finish (with the finish
 * time the game shows), retirement or race left unfinished, and race end. */
void diag_game_frame(long frame);
/* The state summary: scene, race set-up, the players' machines (place, lap, race timer, speed, energy) and the last
 * scene changes; text lines, cut to `size`. Returns the length. */
size_t diag_game_summary(char* buf, size_t size);
/* "MD_GAME / SMD_GAME_RACE": the scene now (a static buffer). */
const char* diag_game_scene(void);
/* The scene of the stall catcher (stall.h; any thread): the game's mode, submode, race state and whether a race runs,
 * read from the game's own state at the moment of the call and packed into one number (the game thread records it with
 * each picture; the watchdog thread reads it again during a stall, when the game thread may be inside a state change's
 * loading loop: game.c sets the new race state, and _prolog.c the new mode, before the new one's init loads). */
unsigned long long diag_game_scene_code(void);
/* What the race was doing in a scene code: 2 the race itself ran (game.c's race state SMD_GAME_RACE: the machines race,
 * a race the players drive), 3 the race state SMD_GAME_RACE of a race nobody plays (the title screen's attract race,
 * MD_TITLE / SMD_TITLE_DEMO, and replays watched in MD_REPLAY), 1 the rest of a race scene (course intro, machine
 * settings, countdown, results), 0 no race. */
int diag_game_scene_code_kind(unsigned long long code);
/* `code` with the mode and submode of `last` when its own are not both set (-1 between two scenes: _prolog.c clears
 * them at a scene's end, the next one's init comes in a later frame), as the session log's "scene:" lines count scenes;
 * the race fields stay `code`'s. The stall catcher keeps it per picture, so that a stall after a scene's last picture
 * names that scene. */
unsigned long long diag_game_scene_code_settled(unsigned long long code, unsigned long long last);
/* "MD_GAME / SMD_GAME_TOP, race state SMD_GAME_RACE" (the race state during a race; "-" for a mode or submode of -1,
 * between two of them). */
void diag_game_scene_code_text(unsigned long long code, char* buf, size_t size);
/* What changed from `before` to `after`, for "..., then <it>": "" (nothing), "race state SMD_GAME_RACE_RESULT", "no
 * race" (the race ended in the same scene), the whole scene "MD_SEL / -" when the mode or the submode changed (a new
 * mode whose first submode has not begun: "-"), or "the next scene" between two modes (the mode -1). */
void diag_game_scene_code_change(unsigned long long before, unsigned long long after, char* buf, size_t size);

#ifdef __cplusplus
}
#endif

#endif
