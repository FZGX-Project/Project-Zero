// The game state of the state log (parity_game.c; docs/TESTING.md "The state log").
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Receives one object: `count` elements of `elem_size` bytes each (elems[i] NULL: missing) of the C type `type`.
typedef void (*ParityObjectFn)(void* ctx, const char* name, const char* type, uint32_t count, uint32_t elem_size,
                               const void* const* elems);

// Hands every object of the comparison to `fn`, in the order of tools/test/state_log.py's OBJECTS.
void parity_game_objects(ParityObjectFn fn, void* ctx);
// Machine `index` of the race (NULL: none).
void* parity_game_car(int index);
// The current submode of the game (SMD_*).
int parity_game_submode(void);
// game.c's race state (SMD_GAME_*, -1 before the race).
int parity_game_race_state(void);
// Which frame is race frame 0 (race input table line "align <name>"; the recorded digests use the same conditions).
enum {
  PARITY_ALIGN_COUNTDOWN,   // "countdown" (default): the first frame of the start countdown
  PARITY_ALIGN_RACE_START,  // "race_start": the first frame of the start grid (race state SMD_GAME_RACE_START)
  PARITY_ALIGN_RACE,        // "race": the first frame of the race (SMD_GAME_RACE)
  PARITY_ALIGN_TITLE        // "title": the start of a race of the title's attract demo
};
// Non-zero on race frame 0.
int parity_game_aligned(int kind);
// Non-zero when the PADRead with this status buffer is the main loop's (one per frame).
int parity_game_is_frame_read(const void* status);
// Sets a value a race input names ("<frame> poke <name> <value>"); 0 for an unknown name.
int parity_game_poke(const char* name, uint32_t value);
// Adds an optional object to the state log (race input table line "#object <name>"; tools/test/state_log.py
// OPTIONAL_OBJECTS): "progress" (the game progress, GameProgress), "ember" (the ember particles of the background
// types 11 and 12, EmberWork). 0 for an unknown name.
int parity_game_enable_object(const char* name);

#ifdef __cplusplus
}
#endif
