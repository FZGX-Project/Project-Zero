/* editor.h - editor.c of the garage module (fze.customize.rel): the drawing area of the emblem editor
 * (SMD_CUST_EMB_MAKER, customize/emblem.h) and, after it, the colour palette of the editor.
 *
 * The drawing area shows the emblem being edited (EmblemEditor.image, 4 screen pixels per emblem pixel, enlarged 1x,
 * 2x or 4x around the cursor by the "Enlarge the Edit Screen" tool) over a checkerboard, a small 1:1 preview, the
 * cursor and an overlay image (the pen dot under the cursor, the line / circle / rectangle being drawn) that the
 * editor redraws every frame. The control stick / control pad move the cursor, A uses the tool chosen in the palette
 * (customize/toolkit.h), X picks the colour under the cursor, B goes back to the palette.
 *
 * Source file: the string "editor.c" (.data 0x35B0, the file name of its allocations). Its text runs from 0x1552C to
 * 0x17097, its .rodata (float pool and colour initializers) from 0x538 to 0x5EF, its .bss from 0xA23E8 to 0xA240F.
 *
 * The functions from 0x17098 to 0x1857B (emb_palette_*: the colour palette right of the drawing area, a 4 x 4 grid of
 * colours and R / G / B sliders, moved with the C stick) come from another source file that has no name string:
 * they use their own float pool (.rodata 0x5F0..0x69F, which repeats 0.0f, 1.0f and the int -> float constants of
 * editor.c's pool), their own .data after the string "editor.c" (the 16 colours at 0x35C0 and the "R%3u" / "G%3u" /
 * "B%3u" formats) and their own .bss (0xA2410..0xA2437). editor.c holds them after its own functions (as toolkit.c
 * holds the cdisp_ functions).
 * Declares the functions of the drawing area and of the palette; used by editor.c, emblem.c and toolkit.c. The module:
 * customize/customize.h; how the menu modules are loaded and linked: docs/ARCHITECTURE.md "Menu modules". */
/* Subsystem document: docs/game/menus.md */
#ifndef FZGX_CUSTOMIZE_EDITOR_H
#define FZGX_CUSTOMIZE_EDITOR_H

#define UNIT_customize_editor

#include "game.h"

/* ---- the drawing area (editor.c) ---- */

/* g_editor_cursor_moved (customize .bss 0xA23E8): set when the cursor moved, never read. */
extern u8 g_editor_cursor_moved;

/* Allocates the overlay images, puts the cursor in the middle of the emblem; the palette has the input. */
void editor_init(void);
/* A tool was chosen in the palette: the drawing area takes the input (editor_activate_brush: Draw / Erase, which draw
 * from the second A press on). */
void editor_activate(void);
void editor_activate_brush(void);
/* Frees the overlay images. */
void editor_free(void);
/* "Enlarge the Edit Screen": the next zoom (1x, 2x, 4x, then 1x again). */
void editor_next_zoom(void);
/* Once per frame while the palette is closed: the cursor, the tool in use, the colour pick, the overlay image. */
void editor_update(void);
/* Draws the drawing area (`frame` is not used). */
void editor_draw(s16 frame);

/* ---- the colour palette (another source file, see above) ---- */

/* The palette starts on the colour grid with its first colour as the pen colour. */
void emb_palette_init(void);
/* Once per frame: the palette's input (C stick). */
void emb_palette_update(void);
/* Sets the pen colour; while the palette follows a picked colour (emb_palette_begin_pick) the R / G / B values take it
 * over. */
void emb_palette_set_color(GXColor color);
/* The pen colour. */
GXColor emb_palette_get_color(void);
/* A colour from outside the palette (X on the emblem, an undo step) follows: the next emb_palette_set_color sets the R
 * / G / B values to it and the colour preview blends over to it. */
void emb_palette_begin_pick(void);
/* Draws the palette (`frame` is not used). */
void emb_palette_draw(s16 frame);

#endif
