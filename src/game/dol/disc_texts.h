/* disc_texts.h - the long texts of three menu modules, read from the player's data folder: the pilots' biographies
 * with each machine's engine and maker (profile.c), the story chapters' titles, synopses and mission texts
 * (story_mode.c) and the reporter's lines with the news headlines of the interview (interview.c).
 *
 * port: on the console these texts are part of each module's .data (fze.profile.rel, fze.story.rel,
 * fze.interview.rel). They are the game's prose, so the program does not carry them: at start, before game_main, the
 * application reads one window of each module's .data from the player's extracted files and copies it into the
 * buffers below (src/app/disc_texts.cpp, tools/extract/text_windows.h: the windows, each checked by its SHA-1; a data
 * folder without them is not ready and is extracted again). The buffers are main.dol's (dol/ is not a menu module), so
 * no module load resets them; they keep their bytes for the whole run.
 * STORY_TEXT and INTERVIEW_TEXT take a text's offset in its module's .data on the console and give its address in the
 * buffer: an address constant, so the static tables that point at the texts keep their initializers. */
/* Subsystem document: docs/game/menus.md */
#ifndef FZGX_DOL_DISC_TEXTS_H
#define FZGX_DOL_DISC_TEXTS_H

#include "game.h"

/* ProfileTextData: profile/profile.h. */
struct ProfileTextData;

/* The windows: fze.profile.rel .data 0x0 (0x82B00 bytes: ProfileTextData), fze.story.rel .data 0x12E7C (0xB98 bytes)
 * and fze.interview.rel .data 0x5EE90 (0x2FC4 bytes). */
#define DISC_TEXTS_PROFILE_SIZE 0x82B00
#define DISC_TEXTS_STORY_START 0x12E7C
#define DISC_TEXTS_STORY_SIZE 0xB98
#define DISC_TEXTS_INTERVIEW_START 0x5EE90
#define DISC_TEXTS_INTERVIEW_SIZE 0x2FC4

/* The buffers (zero until the application has copied the windows in). */
extern struct ProfileTextData g_disc_texts_profile;
extern char g_disc_texts_story[DISC_TEXTS_STORY_SIZE];
extern char g_disc_texts_interview[DISC_TEXTS_INTERVIEW_SIZE];

/* The text at fze.story.rel / fze.interview.rel .data offset `offset` (inside the window). */
#define STORY_TEXT(offset) (&g_disc_texts_story[(offset) - DISC_TEXTS_STORY_START])
#define INTERVIEW_TEXT(offset) (&g_disc_texts_interview[(offset) - DISC_TEXTS_INTERVIEW_START])

#endif
