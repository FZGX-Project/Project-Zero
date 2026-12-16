/* Hands main.dol's objects to the game (dol_assets.h): the start-up logo and the synthesized waves. */
#include "dol_assets.h"

#include "dol/main.h"
#include "dol/sasnd.h"

void dol_assets_game_apply(const void* boot_logo, const void* synth_waves) {
    if (boot_logo != NULL) {
        g_boot_logo_image = boot_logo;
    }
    if (synth_waves != NULL) {
        g_sasnd_synth_waves = synth_waves;
    }
}
