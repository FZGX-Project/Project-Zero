/* operation.h - operation.c of the title module (fze.title.rel): the attract-mode information screens
 * that title.c runs as its "operation", "card" and "ranking" scenes - the controls explanation (replays
 * of race techniques with captions and a model of the steering wheel, paddles and pedals), the
 * presentation of the F-ZERO license card and the course ranking display.
 * Declares operation.c's functions; used by operation.c and title.c. */
/* Subsystem document: docs/game/menus.md */
#ifndef FZGX_TITLE_OPERATION_H
#define FZGX_TITLE_OPERATION_H

#define UNIT_title_operation

#include "game.h"

struct FontSprite;
struct FontVertex;
struct GameSettings;

/* The controls explanation (title_operation_init / update / exit). */
void operation_init(void);
void operation_update(void);
void operation_exit(void);

/* The license card presentation (title_card_init / update / exit); operation_card_disp is the
 * "OperationCardDisp" event title_card_init installs. */
void operation_card_init(void);
void operation_card_update(void);
void operation_card_exit(void);
void operation_card_disp(void* arg);

/* The ranking display (title_ranking_init / update / exit). */
void operation_ranking_init(void);
void operation_ranking_update(void);
void operation_ranking_exit(void);

/* Race set-up callbacks (game_sub_start), race exit callbacks (game_sub_set_exit_func) and the race hooks they
 * install (GameSettings.frame_hook, race_start_hook, pause_hook, race_end_hook). */
void operation_watch_race_setup(struct GameSettings* settings);
void operation_card_race_setup(struct GameSettings* settings);
void operation_ranking_race_setup(struct GameSettings* settings);
void operation_watch_race_exit(struct GameSettings* settings);
void operation_card_race_exit(struct GameSettings* settings);
void operation_ranking_race_exit(struct GameSettings* settings);
s32 operation_race_frame(struct GameSettings* settings);
s32 operation_race_check_end(struct GameSettings* settings);
s32 operation_race_on_pause(struct GameSettings* settings);
s32 operation_race_on_start(struct GameSettings* settings);
s32 operation_ranking_race_frame(struct GameSettings* settings);
s32 operation_ranking_race_check_end(struct GameSettings* settings);
s32 operation_ranking_race_on_pause(struct GameSettings* settings);
s32 operation_ranking_race_on_start(struct GameSettings* settings);

/* Installed in g_game_replay_start_func: reads the racer records of the replay in the replay buffer. */
void operation_replay_read_racers(void);

/* Exit function of the "menu" scene of the original's (unreferenced) scene table; empty. */
void operation_menu_exit(void);

/* Cleared by the race set-up callbacks; not read by the module (kept as in the original). */
extern s32 g_operation_unk_2B4;

/* Text vertex function (font_print_set_vertex_func): slants a text sprite by its FontSprite.vertex_param. */
void operation_text_slant(struct FontSprite* sprite, struct FontVertex* vertices);

#endif
