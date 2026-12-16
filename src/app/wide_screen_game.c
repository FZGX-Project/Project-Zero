/* The game's state that the ultrawide option's Wide Screen request watches (wide_screen_game.h). */
#include "wide_screen_game.h"

#include <string.h>

#include "main/_prolog.h"
#include "main/memcard.h"
#include "main/relocation.h"

void wide_screen_game_state(WideScreenGameState* state) {
    u32 time = 0;

    state->data_mode = (int32_t)g_save_data.screen_mode;
    if (g_save_header != NULL) {
        /* only 2-byte aligned (memcard.h): copied, not read as a u32 */
        memcpy(&time, (const void*)g_save_header, sizeof(time));
    }
    state->save_time = (uint32_t)time;
    state->screen_mode = (int32_t)g_prog_screen_mode;
    state->screen_mode_page = g_game_mode == MD_OPTION && g_game_submode == SMD_OPTION_WIDE;
}
