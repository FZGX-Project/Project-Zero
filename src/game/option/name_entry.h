/* name_entry.h - name_entry.c of the option module (fze.option.rel): the user name entry of the game data
 * scenes (option.c: SMD_OPTION_CARD_GDATA when a new game file is saved, SMD_OPTION_SAVE_WAIT when the card
 * in slot A has no game data yet). It is the same source file as the title module's name entry, compiled
 * into this module as its own copy (own state, own data); the types and constants are therefore the title
 * module's (title/name_entry.h).
 * Declares its entry points; used by option/_prolog.c and name_entry.c. */
/* Subsystem document: docs/game/menus.md */
#ifndef FZGX_OPTION_NAME_ENTRY_H
#define FZGX_OPTION_NAME_ENTRY_H

#define UNIT_option_name_entry

#include "game.h"
#include "title/name_entry.h"

struct EventList;

/* Starts the name entry: name_entry_main in `list`, the drawing in `disp_list`, read from controller
 * port `pad`. */
void option_name_entry_init(struct EventList* list, struct EventList* disp_list, u8 pad);
/* Called once per frame while the entry runs: non-zero once the name is entered (END chosen). */
s32 option_name_entry_check_done(void);
/* Ends the name entry (the letters and lines free themselves at their next run). */
void option_name_entry_exit(void);
/* Copies the entered name (2-byte characters) to dst. */
void option_name_entry_get_name(char* dst);
/* Goes back to editing the name (the player answered NO to "Register this name?"). */
void option_name_entry_resume(void);

#endif
