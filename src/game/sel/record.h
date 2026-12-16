/* record.h - record.c of the sel module (fze.sel.rel): the records of a course (scene SMD_SEL_RECORD of
 * sel.c: sel_record_init / _update / _exit call sel_rec_init / _update / _exit), with Y opening a
 * YES / NO confirmation that erases the course's record. Declares record.c's functions and globals (global in
 * the original); only sel.c calls in.
 * port: funcdb gives sel 0x25E1C .. 0x26550 to name_entry.c; by the data layout they are record.c's (the
 * .rodata pool at 0x1D70 that starts after name_entry.c's, shared with record.c's 0x266AC; the .data
 * 0x6A48 .. 0x6BCC before the string "record.c"; the .bss 0x55CE0 .. 0x55CE2 after name_entry.c's), see
 * tools/decomp/unit_overrides.csv. The record unit's own functions 0x26554 and 0x266AC follow them. */
/* Subsystem document: docs/game/menus.md */
#ifndef FZGX_SEL_RECORD_H
#define FZGX_SEL_RECORD_H

#define UNIT_sel_record

#include "game.h"

/* g_sel_rec_confirm: the erase confirmation is shown (sel_rec_draw_confirm draws it). */
extern u8 g_sel_rec_confirm;
/* g_sel_rec_confirm_choice: its selection, 0: YES, 1: NO. */
extern u8 g_sel_rec_confirm_choice;
/* g_sel_rec_erase_msgs: "OK to erase this course record?" per g_language. */
extern const char* const g_sel_rec_erase_msgs[6];
/* g_sel_record_course (the course whose records are shown) is record.c's too, but it
 * is defined in sel.c and declared in sel/sel.h. */

/* Loads the record display of the course list chosen on the course menu (g_race_setup.cup) and picks
 * its first open course (g_sel_record_course). */
void sel_rec_init(void);
/* One frame of the record screen; returns 0 while the records are shown, else the result of the erase
 * confirmation that ended this frame (1: erased, 2: cancelled). */
u8 sel_rec_update(void);
/* Unloads what sel_rec_init loaded. */
void sel_rec_exit(void);
/* Draws the YES / NO choice of the erase confirmation at height y, the selected one (0: YES, 1: NO)
 * highlighted. */
void sel_rec_draw_yes_no(s32 y, u8 choice);
/* Selects NO (when the confirmation opens). */
void sel_rec_confirm_reset(void);
/* The controls of the erase confirmation (controller port 0): left / right choose, A decides, B
 * cancels. Returns 0 while undecided, 1: YES, 2: NO or cancelled. */
u8 sel_rec_confirm_update(void);
/* Erases the record of g_sel_record_course (progress_init_record) and, with a memory card in slot A,
 * saves the game data (the save header also gets g_race_setup's sliders, course choice and players). */
void sel_rec_erase_record(void);
/* Dims the screen while the memory card is busy or the erase confirmation is shown, and draws the
 * confirmation (window, question, YES / NO). Called by the record scene's display function. */
void sel_rec_draw_confirm(void);

#endif
