/* The game's state that the ultrawide option's Wide Screen request watches (ui/settings_ui.h
 * wide_screen_request_frame, settings.h WideScreenWatch, docs/WIDESCREEN.md "The game's Wide Screen option"). It only
 * reads the game's state (never writes it), so runs stay identical with or without it. */
#ifndef FZGX_APP_WIDE_SCREEN_GAME_H
#define FZGX_APP_WIDE_SCREEN_GAME_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct WideScreenGameState {
    /* the game data's screen mode (g_save_data.screen_mode: 0 Normal, 1 Wide Screen): what the game saves with its game
     * data and applies when it loads it */
    int32_t data_mode;
    /* the game data's save time (the first word of the block g_save_header points at; 0 while there is none): set when
     * game data is loaded from the card and when a new game file is made with a name (the name entry, OPTIONS >
     * Memory Card > Manage Game Data > Save on a card without game data), not at the game's other saves */
    uint32_t save_time;
    /* the screen mode the game shows (g_prog_screen_mode: 0 Normal, 1 Wide Screen) */
    int32_t screen_mode;
    /* 1 while the scene is OPTIONS > Screen Mode (MD_OPTION / SMD_OPTION_WIDE), else 0 */
    int32_t screen_mode_page;
} WideScreenGameState;

/* Reads the state above. Called on the game thread (the presenter). */
void wide_screen_game_state(WideScreenGameState* state);

#ifdef __cplusplus
}
#endif

#endif
