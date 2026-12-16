/* emb_memcard.h - emb_memcard.c of the garage module (fze.customize.rel): the memory card load / save of a single
 * emblem from the emblem editor (customize .text 0xBD98..0xC3FF, .data 0x1958..0x1A3F, .bss 0x7ED58..0x7EDBF).
 *
 * The toolkit's "Save Emblem" / "Load Emblem" tools (toolkit.c) start it with emb_memcard_save_init /
 * emb_memcard_load_init, run emb_memcard_update once per frame until g_emb_memcard_done is set, then call
 * emb_memcard_exit. It opens the memory card file browser (main/memcard.h) on the emblem files of both slots; the
 * chosen action saves the image (*g_emblem_card_images)[emblem_get_card_index()] of customize/emblem.h, loads an emblem
 * file into it, or erases a file.
 * Declares its entry points and globals; used by emb_memcard.c, emblem.c and toolkit.c. The module:
 * customize/customize.h; how the menu modules are loaded and linked: docs/ARCHITECTURE.md "Menu modules". */
/* Subsystem document: docs/game/menus.md */
#ifndef FZGX_CUSTOMIZE_EMB_MEMCARD_H
#define FZGX_CUSTOMIZE_EMB_MEMCARD_H

#define UNIT_customize_emb_memcard

#include "game.h"

/* The states of the operation (index of emb_memcard.c's state function table). */
enum EmbMemcardState {
    EMB_MEMCARD_NONE = -1,
    EMB_MEMCARD_WAIT = 0,        /* the file browser runs */
    EMB_MEMCARD_ACTION_INIT = 1, /* the chosen action starts */
    EMB_MEMCARD_SAVE_PROC = 2,   /* the save runs */
    EMB_MEMCARD_LOAD_PROC = 3,   /* the loaded emblem is copied */
    EMB_MEMCARD_DEL_PROC = 4,    /* the erase runs, then back to the browser */
    EMB_MEMCARD_FINISH = 5,      /* the operation ends */
    EMB_MEMCARD_STATE_NUM
};

/* Both globals below are DEFINED in emblem.c (they lie in emblem.c's .bss pool 0xA1768..0xA17D3, which
 * emblem_maker_init clears from one base register); emb_memcard.c only uses them. */

/* g_emb_memcard_visible (customize .bss 0xA1798): emb_memcard_draw draws the browser screen - set by the toolkit
 * while its load / save tool runs a memory card operation. */
extern s32 g_emb_memcard_visible;
/* g_emb_memcard_done (customize .bss 0xA179C): the memory card operation has ended (set by the WAIT state when the
 * player leaves the browser and by the FINISH state, cleared by the toolkit when it takes the result). */
extern s32 g_emb_memcard_done;

/* The names of the states (.data 0x19F8, debug; not referenced by the code). */
extern const char* const g_emb_memcard_state_names[EMB_MEMCARD_STATE_NUM];

void emb_memcard_save_init(void);
void emb_memcard_load_init(void);
void emb_memcard_update(void);
void emb_memcard_exit(void);
void emb_memcard_draw(void);

#endif
