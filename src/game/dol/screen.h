/* screen.h - screen-space drawing helpers of the AV engine (main.dol 0x80007A44-0x80007CDB and
 * 0x80007F70-0x80008BA7; the functions in between are in util.c): the clear
 * colour of the frame buffer (GX copy clear colour, plus a quad drawn over the whole screen at the far
 * plane), blinking colours, and a textured rectangle with a frame drawn in front of the camera.
 * The original source file name is not known; the file is named after its purpose.
 * Declares ScreenRect and the functions; used by files of main.dol, main.rel and the menu modules. The GX calls:
 * docs/RENDERER.md. */
/* Subsystem document: docs/game/twod.md */
#ifndef FZGX_DOL_SCREEN_H
#define FZGX_DOL_SCREEN_H

#define UNIT_main_screen

#include "game.h"

/* A textured rectangle facing the camera, drawn by screen_draw_tex_rect (used by main.rel car.c). */
typedef struct ScreenRect {
    /* 0x00 */ f32 z;      /* view-space depth of the rectangle (negative: in front of the camera) */
    /* 0x04 */ f32 left;   /* edges in normalised screen units (-1..1 across the view), scaled by z */
    /* 0x08 */ f32 top;
    /* 0x0C */ f32 right;
    /* 0x10 */ f32 bottom;
    /* 0x14 */ s32 mode;   /* SCREEN_RECT_MODE_* */
    /* 0x18 */ GXColor frame_color;
    /* 0x1C */ s32 show_corners; /* also draw corners[] and lines from them to the rectangle */
    /* 0x20 */ Vec corners[4];   /* view-space points */
} ScreenRect;                    /* size = 0x50 */

/* ScreenRect.mode */
#define SCREEN_RECT_MODE_TEXTURE 0 /* the texture's colour, opaque */
#define SCREEN_RECT_MODE_ALPHA 1   /* red where the texture is transparent (red * (1 - texture alpha)) */

void screen_init_clear_color(void);
void screen_set_clear_color(const GXColor* color);
void screen_set_clear_color_black(void);
void screen_apply_clear_color(void);
void screen_reset_clear_color(BOOL force);
GXColor color_pulse(GXColor* a, GXColor* b, s32 frame, f32 speed);
GXColor color_pulse_now(const GXColor* a, const GXColor* b, f32 speed);
void screen_fill_far(const GXColor* color);
void screen_draw_tex_rect(GXTexObj* tex, const ScreenRect* rect);

#endif
