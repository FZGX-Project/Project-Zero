/* sasnd_voice.h - sasnd voices: key-on of the MIDI channels, voice release/free and the message
 * dispatcher (main.dol 0x8005C298-0x800605FF, sasnd_voice.c; see sasnd.h). Declares the functions sasnd.c and
 * sasnd_se.c call.
 * No UNIT_ define: the functions are in the function database's unit "?" (0x8005C298-0x8005D5A4:
 * "RNARES_Create", class "cri"; see tools/decomp/unit_overrides.csv).
 * More: docs/AUDIO.md ("sasnd sound-effect banks"). */
/* Subsystem document: docs/game/sound.md */
#ifndef FZGX_DOL_SASND_VOICE_H
#define FZGX_DOL_SASND_VOICE_H

#include "game.h"
#include "dol/sasnd.h"

void sasnd_voice_update_modulation(u32 voice, u8 controller);
void sasnd_voice_update_pitch(u32 voice);
void sasnd_voice_update_aux(u32 voice);
void sasnd_voice_update_pan(u32 voice);
void sasnd_voice_update_level(u32 voice);
void sasnd_voices_stop(u32 command);
s16 sasnd_tone_level(SasndLayer* layer, SasndTone* tone, u8 channel, u8 velocity, f32* out_level_db, s16* out_base);
s32 sasnd_exclusive_check(SasndTone* tone);
void sasnd_pan_levels(s16 pan, s16 base, s16* out_left, s16* out_right, f32 level_db);
void sasnd_key_on(const u8* layer_offset, u8 channel);
void sasnd_voice_release(u32 voice);
void sasnd_voice_free(u32 voice);
void sasnd_execute_message(u32 msg);

#endif
