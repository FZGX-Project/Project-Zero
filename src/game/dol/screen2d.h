/* screen2d.h - the 2D screen layer of main.dol (0x8006CCC8-0x8006CFF7, original file name unknown):
 * the size of the 2D screen (the VI size of the render mode, or what a scene sets), its orthographic
 * projection, and a full-screen colour drawn over everything for fades (main.rel alloc.c fade_* sets
 * its colour and opacity).
 * Declares screen2d.c's functions; used by files of main.dol, main.rel and the menu modules. Wider screens:
 * docs/WIDESCREEN.md. */
/* Subsystem document: docs/game/twod.md */
#ifndef FZGX_DOL_SCREEN2D_H
#define FZGX_DOL_SCREEN2D_H

#define UNIT_main_screen2d

#include "game.h"

void screen2d_init(void);
void screen2d_set_size(f32 width, f32 height);
void screen2d_get_size(f32* width, f32* height);
f32 screen2d_set_height(f32 height);
void screen2d_set_projection(void);
void screen2d_draw(void);
void screen2d_set_fade_color(GXColor color);
void screen2d_set_fade_alpha(f32 alpha);

#endif
