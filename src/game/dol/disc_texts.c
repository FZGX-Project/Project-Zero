/* disc_texts.c - the buffers of the long texts the application reads from the player's data folder at start
 * (disc_texts.h). The original has no such file: on the console the texts are part of the menu modules' .data.
 * The biographies' buffer has the type of the profile module's text record, so profile.c reads it as that record. */
/* Subsystem document: docs/game/menus.md */
#include "dol/disc_texts.h"
#include "profile/profile.h"

_Static_assert(sizeof(ProfileTextData) == DISC_TEXTS_PROFILE_SIZE, "ProfileTextData");

_Alignas(32) ProfileTextData g_disc_texts_profile;
_Alignas(32) char g_disc_texts_story[DISC_TEXTS_STORY_SIZE];
_Alignas(32) char g_disc_texts_interview[DISC_TEXTS_INTERVIEW_SIZE];
