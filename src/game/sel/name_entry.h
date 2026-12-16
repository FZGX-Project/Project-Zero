/* name_entry.h - name_entry.c of the sel module (fze.sel.rel): the user name entry of the arcade memory card
 * scene SMD_SEL_MAG_NAME_INPUT, read from the main controller. Declares its entry points, which only sel.c calls.
 * It is the same source file as the title module's name entry, compiled into this module as its own copy (own
 * state, own data); the types and constants are therefore the title module's (title/name_entry.h).
 * The functions after it in the module (sel 0x25E1C ..) are record.c's (sel/record.h). */
/* Subsystem document: docs/game/menus.md */
#ifndef FZGX_SEL_NAME_ENTRY_H
#define FZGX_SEL_NAME_ENTRY_H

#define UNIT_sel_name_entry

#include "game.h"
#include "title/name_entry.h"

struct EventList;

/* Starts the name entry: name_entry_main in `list`, the drawing in `disp_list`, read from controller
 * port `pad`. */
void sel_name_entry_init(struct EventList* list, struct EventList* disp_list, u8 pad);
/* Called once per frame while the entry runs: non-zero once the name is entered (END chosen, or the
 * time ran out). */
s32 sel_name_entry_check_done(void);
/* Ends the name entry (the letters and lines free themselves at their next run). */
void sel_name_entry_exit(void);
/* The scene's timer ran out: an empty name becomes the default name, and the entry ends
 * (NAME_ENTRY_FLAG_TIME_UP). */
void sel_name_entry_time_up(void);

#endif
