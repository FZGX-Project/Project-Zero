/* alloc.h - alloc.c of main.rel: the countdown of the delayed frees, the screen fade
 * ("fade_ctrl" event driving the full-screen fade overlay of the DOL screen code), a debug word kept
 * in the debug memory card file, a few debug-only flags and the (unused) DIP switch name tables.
 * The heap / allocation wrappers of the same source file (main_rel 0x4404-0x48E8: alloc_malloc,
 * alloc_free, alloc_free_delayed, ...; their .data at 0x2C70-0x2CCF directly precedes the string
 * "alloc.c", and alloc_free_delayed_update inlines alloc_free) belong to this unit
 * (tools/decomp/unit_overrides.csv), but their code, their globals (s_heap_*, g_free_delay_list) and
 * their declarations are still in main/_prolog.c / main/_prolog.h. */
/* Subsystem document: docs/game/program.md */
#ifndef FZGX_MAIN_ALLOC_H
#define FZGX_MAIN_ALLOC_H

#define UNIT_main_rel_alloc

#include "game.h"

struct EventList; /* main/_prolog.h */

/* ------------------------------------------------------------------------------------------------
 * Delayed frees
 * --------------------------------------------------------------------------------------------- */

/* Counts every held-back block of g_free_delay_list down by one and frees the ones that reach 0.
 * Caller: main_prolog, once per pass of its main loop (after the frame's drawing, before the buffer swap). */
void alloc_free_delayed_update(void);

/* ------------------------------------------------------------------------------------------------
 * Screen fade: a "fade_ctrl" event (in the event list given to fade_start) moves the full-screen
 * overlay of the DOL screen code (screen2d_set_fade_color colour, screen2d_set_fade_alpha level 0..1)
 * between clear (0) and covered (1) in a number of frames.
 * --------------------------------------------------------------------------------------------- */

/* Sets the overlay colour of the next fades; it is taken over whenever the overlay is next set fully
 * clear: a fade_ctrl update whose level is 0 (a fade-in at its end, the first update of a fade-out that
 * starts from clear), a fade-in started with frames 0 or from a level below 0x100 / 0xFFFF, or the event of
 * a running fade-in killed (event_kill as in fade_stop, or event_kill_all of its list). */
void fade_set_color(const GXColor* color);
/* Starts a fade over `frames` frames (0: at once): fade_in != 0 from covered to clear, 0 from clear
 * to covered. A running fade is stopped first and the new one continues from its current level. The
 * event is added to `list` at level 0, unless frames is 0 or the start level is already within 0x100 of
 * the end level (start level below 0x100 for a fade-in, above 0xFF00 for a fade-out, of 0xFFFF): then the
 * overlay is set to the end level at once and no event runs. */
void fade_start(s32 fade_in, u8 frames, struct EventList* list);
/* Kills the running fade event; its kill function puts the overlay at the fade's end level. */
void fade_stop(void);
/* Non-zero while a fade runs. */
s32 fade_is_active(void);
/* Progress of the running fade (frames done / frames, clamped to 0..1), -1.0f when none runs. */
f32 fade_get_progress(void);
/* Non-zero if the last fade started was a fade-in (kept after it ended); 0 after a fade started with
 * frames 0. */
s32 fade_is_fade_in(void);
/* Ends the running fade: its event still sets the overlay at its next update (one frame further
 * than the level shown), then ends itself. */
void fade_end(void);

/* ------------------------------------------------------------------------------------------------
 * Debug word, debug flags and DIP switches (all debug features; the retail program never sets them)
 * --------------------------------------------------------------------------------------------- */

/* g_alloc_check (g_alloc_check): the memory card buffer of the debug file (memcard file type 0,
 * "f_zero_debug", 4 bytes): [0] = the word read from / written to the card; [1] is the rest of the
 * console object. The title module passes it as MemcardRequest.data. */
extern u32 g_alloc_check[2];

/* g_debug_flags (g_debug_flags): debug flags, never set in the retail program.
 * Either of 0x40000000 and 0x10000000 freezes the camera shake (camera.c main_rel 0xB4D4,
 * live_camera.c main_rel 0xFB50); debug_frame_update clears 0xC0000000, 0x20000000 and 0x08000000
 * (bit-field members in the original: a 2-bit field at the top, then single bits). */
extern u32 g_debug_flags;

/* Clears the debug word. Callers: title_epilog, title_prog_update, title_memcard_init. */
void debug_word_clear(void);
/* Caller: main_prolog, once per pass of its main loop. Clears debug flags, counts a debug timer down
 * and, when game_has_replay() is non-zero, copies flag 2 of the race settings' flags to
 * g_replay_pad_work.redo_last_frame. */
void debug_frame_update(void);
/* Puts the debug word into g_alloc_check for writing it to the card; returns 1 if it differs from
 * the word last read from / written to the card (and remembers it), else 0. */
s32 debug_word_save_prepare(void);
/* Takes the word read from the card (g_alloc_check[0]) as the debug word. */
void debug_word_load_apply(void);

/* Number of DIP switches. */
#define DIP_SWITCH_NUM 32

/* Names ("DIP_DEBUG", ...) and Shift-JIS descriptions of the DIP switches of the debug menu
 * (gap_04_00002ECC_data and the table inside lbl_1_data_3210 at .data 0x3224). No code of the retail
 * program uses them; in other Amusement Vision games entry i describes bit i of the DIP switch
 * word. */
extern const char* const g_dip_switch_names[DIP_SWITCH_NUM];
extern const char* const g_dip_switch_descs[DIP_SWITCH_NUM];

#endif
