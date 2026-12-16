/* emblem.h - emblem.c of the garage module (fze.customize.rel): the emblem editor (SMD_CUST_EMB_MAKER). Its scene
 * (init / update / exit, with the events "emblem_maker_calc" and "emblem_maker_disp"), the help page, the sample
 * emblems (./emblem/sample.bin and the pilot emblems of ./emblem/chara.bin), the undo history and the pixel functions
 * of an emblem image. The empty scene functions of SMD_CUST_EMB_TOPMENU / EMB_MENU / EMB_PRO / EMB_MEM are here too.
 *
 * Source file: the string "emblem.c" (the file name of its allocations, .data 0x3574). Its text runs from 0x1304C to
 * 0x1552B (editor.c follows), its .data from 0x3360 (the help texts) to 0x35AF, its .rodata (float pool) from 0x4E0 to
 * 0x537. Its .bss starts at 0xA1768: the compiler addresses 0xA1768..0xA17D3 from that one base, so the globals
 * there are all emblem.c's, including those other files use (g_emblem_card_images, g_emb_memcard_visible /
 * g_emb_memcard_done of customize/emb_memcard.h); the functions at 0x1307C..0x130C7 (emblem_get_card_index,
 * emblem_set_context, emblem_clear_context) use the same base and belong here too (funcdb put them in
 * emb_paste_editor, see tools/decomp/unit_overrides.csv).
 * Declares EmblemEditor, EmblemHistory and emblem.c's functions and globals; used by emblem.c, editor.c, emb_memcard.c
 * and toolkit.c (and toolkit.h). The module: customize/customize.h; how the menu modules are loaded and linked:
 * docs/ARCHITECTURE.md "Menu modules". */
/* Subsystem document: docs/game/menus.md */
#ifndef FZGX_CUSTOMIZE_EMBLEM_H
#define FZGX_CUSTOMIZE_EMBLEM_H

#define UNIT_customize_emblem

#include "game.h"

struct EventList; /* main/_prolog.h */

/* An emblem image: a 64x64 GX texture (EmblemEditor.image; RGB5A3 or RGB565 texels in 4x4 tiles, written byte by
 * byte in the console byte order). */
#define EMBLEM_WIDTH 64
#define EMBLEM_HEIGHT 64
#define EMBLEM_IMAGE_BYTES 0x2000

/* The sample emblems (emblem_get_sample): up to EMBLEM_SAMPLE_FILE_MAX images of ./emblem/sample.bin, then the
 * unlocked ones of the EMBLEM_PILOT_EMBLEM_MAX pilot emblems of ./emblem/chara.bin. */
#define EMBLEM_SAMPLE_FILE_MAX 194
#define EMBLEM_PILOT_EMBLEM_MAX 44
#define EMBLEM_SAMPLE_MAX (EMBLEM_SAMPLE_FILE_MAX + EMBLEM_PILOT_EMBLEM_MAX)

/* The steps of the undo history (a ring). */
#define EMBLEM_HISTORY_NUM 128

/* EmblemEditor.flags */
#define EMBLEM_EDITOR_FLAG_GRID 0x80000000u     /* the grid is shown (Y toggles it) */
#define EMBLEM_EDITOR_FLAG_CLOSE 0x40000000u    /* leave the editor (emblem_close, the toolkit's "Close the Editor") */
#define EMBLEM_EDITOR_FLAG_CLOSING 0x20000000u  /* the fade-out before the editor ends runs */
#define EMBLEM_EDITOR_FLAG_10000000 0x10000000u /* set by the toolkit when B opens its "Is it OK to quit?" question and
                                                   by emblem_history_record when it records a step */
#define EMBLEM_EDITOR_FLAG_RECORD 0x04000000u   /* emblem_history_record records a step even when nothing changed (set by the
                                                   editor before it calls emblem_history_record, cleared by
                                                   emblem_history_record) */
#define EMBLEM_EDITOR_FLAG_HELP 0x02000000u     /* the help page is shown (START opens it, B closes it); the toolkit
                                                   prints its tool name in front (z 30 instead of 0.1) */

/* EmblemEditor.dirs: the directions pressed this frame (the editor sets them before it runs the "Rotate Emblem" and
 * "Invert Emblem" tools). */
#define EMBLEM_DIR_UP 0x80000000u
#define EMBLEM_DIR_DOWN 0x40000000u
#define EMBLEM_DIR_LEFT 0x20000000u
#define EMBLEM_DIR_RIGHT 0x10000000u

/* emblem_history_step: the step through the undo history. */
#define EMBLEM_HISTORY_UNDO 0x80000000u /* one step back (toward the oldest record) */
#define EMBLEM_HISTORY_REDO 0x40000000u /* one step forward (toward the newest record) */

/* The state of the emblem editor (customize .bss 0xA17A0, emblem_get_editor returns it). */
typedef struct EmblemEditor {
    /* 0x00 */ u32 flags;     /* EMBLEM_EDITOR_FLAG_* */
    /* 0x04 */ u32 dirs;      /* EMBLEM_DIR_* */
    /* 0x08 */ GXColor color; /* the pen colour */
    /* 0x0C */ s16 start_x;   /* where the line / rectangle / circle being drawn started (pixels) */
    /* 0x0E */ s16 start_y;
    /* 0x10 */ s16 cursor_x;  /* the pixel under the cursor */
    /* 0x12 */ s16 cursor_y;
    /* 0x14 */ s16 frame;           /* frames since the editor opened, stops at 120 (the editor fades in with it) */
    /* 0x16 */ s16 history_newest;  /* the undo history (EmblemHistory ring): the last step recorded */
    /* 0x18 */ s16 history_oldest;  /* ... the oldest step that can be restored */
    /* 0x1A */ s16 history_current; /* ... the step shown */
    /* 0x1C */ u8 tool;       /* the tool in use (ToolkitToolId, customize/toolkit.h) */
    /* 0x1D */ u8 pad_1D[0x20 - 0x1D];
    /* 0x20 */ u8* image;     /* the emblem being edited (EMBLEM_IMAGE_BYTES bytes) */
    /* 0x24 */ u8 unused_24[0x28 - 0x24]; /* not used by the game */
    /* 0x28 */ u8 chan;       /* the controller port that controls the editor (0) */
    /* 0x29 */ u8 pad_29[0x2C - 0x29];
} EmblemEditor; /* size = 0x2C (console) */

/* EmblemHistory.flags */
#define EMBLEM_HISTORY_FLAG_INVALID 0x20000000u /* the step is not restored by emblem_history_step */

/* One step of the undo history (emblem.c .bss 0xA17D4: EMBLEM_HISTORY_NUM of them). */
typedef struct EmblemHistory {
    /* 0x00 */ u32 flags; /* EMBLEM_HISTORY_FLAG_* */
    /* 0x04 */ u8 tool;   /* the tool in use when it was recorded */
    /* 0x05 */ u8 pad_05;
    /* 0x06 */ u8 cursor_x; /* the cursor when it was recorded */
    /* 0x07 */ u8 cursor_y;
    /* 0x08 */ GXColor color; /* the pen colour when it was recorded */
    /* 0x0C */ u32 unk_0C;    /* never set (emblem_history_record marks a step invalid when 0 < unk_0C < 0x2000) */
    /* 0x10 */ u32 unk_10;    /* cleared by emblem_history_init, never read */
    /* 0x14 */ u8* image;     /* the emblem (EMBLEM_IMAGE_BYTES bytes) */
} EmblemHistory; /* size = 0x18 (console) */

/* g_emblem_card_images (customize .bss 0xA1784): the emblem images the memory card load / save of emb_memcard.c works
 * on; it uses (*g_emblem_card_images)[emblem_get_card_index()] (the editor: &EmblemEditor.image). */
extern u8** g_emblem_card_images;
/* g_emblem_unk_00 (customize .bss 0xA1768, the first word of emblem.c's .bss pool): cleared by emblem_clear_context,
 * never set or read. */
extern void* g_emblem_unk_00;

/* ---- functions ---- */

/* The scenes of the emblem menus (customize.c's scene table): SMD_CUST_EMB_TOPMENU, SMD_CUST_EMB_MENU,
 * SMD_CUST_EMB_PRO and SMD_CUST_EMB_MEM are empty; SMD_CUST_EMB_MAKER is the editor. */
void emblem_topmenu_init(void);
void emblem_topmenu_update(void);
void emblem_topmenu_exit(void);
void emblem_menu_init(void);
void emblem_menu_update(void);
void emblem_menu_exit(void);
void emblem_pro_init(void);
void emblem_pro_update(void);
void emblem_pro_exit(void);
void emblem_mem_init(void);
void emblem_mem_update(void);
void emblem_mem_exit(void);
void emblem_maker_init(void);
void emblem_maker_update(void);
void emblem_maker_exit(void);

/* The image of g_emblem_card_images the memory card load / save uses. */
u8 emblem_get_card_index(void);
/* Called by the module prolog / epilog: the event lists of the module (and an image list that is never set). */
void emblem_set_context(void* images, struct EventList* events_main, struct EventList* events_disp);
void emblem_clear_context(void);

/* Asks the editor to close (flags |= EMBLEM_EDITOR_FLAG_CLOSE). */
void emblem_close(void);
/* The emblem being edited (EmblemEditor.image). */
u8* emblem_get_image(void);
/* The sample emblem `index` (./emblem/sample.bin, then the unlocked pilot emblems), NULL past the last one. */
u8* emblem_get_sample(u8 index);
/* The number of sample emblems. */
u8 emblem_get_sample_num(void);
/* The editor state. */
EmblemEditor* emblem_get_editor(void);
/* Steps through the undo history (EMBLEM_HISTORY_UNDO / EMBLEM_HISTORY_REDO) and shows that record. */
void emblem_history_step(u32 dir);
/* Nonzero when there is nothing to undo / to redo. */
u8 emblem_history_is_oldest(void);
u8 emblem_history_is_newest(void);
/* Records the emblem in the undo history (unless emblem_history_is_unchanged says nothing changed and
 * EMBLEM_EDITOR_FLAG_RECORD is clear). */
void emblem_history_record(void);
/* Nonzero when the cursor, the pen colour and the tool equal those of the step shown (always 0 while the tool is
 * "Load a Sample", "Load Emblem" or "Save Emblem"). */
u8 emblem_history_is_unchanged(void);
/* Empty (called by the toolkit while the undo / redo tool is chosen). */
void emblem_history_draw(s16 frame);
/* Sets `width` pixels from (x, y) to the right to `color`, clipped to the inside of the image (1 <= x < width - 1,
 * nothing when y is not 1 <= y < height - 1). */
void emblem_draw_hline(u8* image, s16 x, s16 y, s16 width, GXColor color);
/* The size and texture format of the images the pixel functions work on (64, 64, 16 bits, GX_TF_RGB5A3). */
void emblem_set_pixel_format(u16 width, u16 height, u8 bits, GXTexFmt format);
/* Sets the pixel (x, y) to `color`. */
void emblem_set_pixel(u8* image, s16 x, s16 y, GXColor color);
/* The colour of the pixel (x, y). */
GXColor emblem_get_pixel(u8* image, s16 x, s16 y);
/* Sets `width` pixels from (x, y) to the right to `color` (not clipped). */
void emblem_fill_hline(u8* image, s16 x, s16 y, s16 width, GXColor color);
/* Swaps the pixels (xa, ya) and (xb, yb). */
void emblem_swap_pixels(u8* image, s16 xa, s16 ya, s16 xb, s16 yb);
/* Swaps `width` pixels from (xa, ya) to the right with `width` pixels from (xb, yb) to the right. */
void emblem_swap_hlines(u8* image, s16 xa, s16 ya, u16 width, s16 xb, s16 yb);
/* Fills a rectangle with `color`, transposed like the original: the pixels (y, x) for y0 <= y < y1, x0 <= x < x1 (the
 * same as x0 <= x < x1, y0 <= y < y1 for a square such as the whole image). */
void emblem_fill_rect(u8* image, s16 x0, s16 y0, s16 x1, s16 y1, GXColor color);

#endif
