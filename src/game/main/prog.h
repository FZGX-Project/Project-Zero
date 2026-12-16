/* prog.h - prog.c of main.rel: applies the screen mode to the video set-up (render mode, frame
 * buffer copy, viewport, projection aspect), keeps the current perspective projection, and small
 * queries about the progressive-scan prompt (whose data and logic live in relocation.c). */
/* Subsystem document: docs/game/program.md */
#ifndef FZGX_MAIN_PROG_H
#define FZGX_MAIN_PROG_H

#define UNIT_main_rel_prog

#include "game.h"

/* Screen modes (g_prog_screen_mode, relocation.h; PROG_SCREEN_MODE_NUM modes). */
enum {
    PROG_SCREEN_4_3 = 0,            /* 4:3, picture inside a 16-line overscan margin */
    PROG_SCREEN_16_9 = 1,           /* 16:9 (anamorphic), same video as PROG_SCREEN_4_3 */
    PROG_SCREEN_16_9_LETTERBOX = 2, /* 16:9 in 360 of the 480 lines (12-line overscan margin) */
    PROG_SCREEN_4_3_FULL = 3,       /* 4:3 without overscan margin */
};

/* The perspective projection set with prog_set_perspective. */
typedef struct ProgPerspective {
    /* 0x00 */ f32 fovy;   /* vertical field of view, degrees */
    /* 0x04 */ f32 aspect; /* width / height */
    /* 0x08 */ f32 near_z;
    /* 0x0C */ f32 far_z;
    /* 0x10 */ f32 tan_half_fovy;     /* tan(fovy / 2) */
    /* 0x14 */ f32 inv_tan_half_fovy; /* 1 / tan(fovy / 2) */
} ProgPerspective;                    /* size = 0x18 */

/* g_prog_debug_overscan (an 8-byte .bss object of prog.c, of which only the first word is read): when
 * non-zero the main loop (main_prolog) draws the overscan lines (prog_draw_overscan_lines) every frame.
 * No code sets it. */
extern s32 g_prog_debug_overscan;

void init_system(s32* screen_mode);
void prog_draw_overscan_lines(void);
s32* prog_get_screen_mode_ptr(void);
s32 prog_get_screen_mode(void);
BOOL prog_prompt_is_shown(void);
BOOL prog_prompt_is_restarting(void);
void prog_prompt_restart(void);
f32 prog_get_aspect(void);
void prog_set_perspective(f32 fovy, f32 aspect, f32 near_z, f32 far_z);
void prog_get_perspective(f32* fovy, f32* aspect, f32* near_z, f32* far_z);
f32 prog_get_tan_half_fovy(void);
f32 prog_get_inv_tan_half_fovy(void);
void prog_push_perspective(void);
void prog_pop_perspective(void);
BOOL prog_always_false(u8 id);

/* port: ultrawide pictures (docs/WIDESCREEN.md; not in the original). With the port's option on (VIGetTargetAspect)
 * and the game's own Wide Screen mode on, a race scene is drawn for the player's wider screen: the 3D views see more
 * to the sides (the same vertical field of view: "Hor+"), the 2D layer keeps its 16:9 layout in the middle and the
 * presentation aspect becomes the screen's. Everything the game computes keeps the game's own 16:9 aspect (cameras,
 * view frustums, prog_get_aspect, prog_get_perspective), so no game state depends on the option. */
void prog_port_wide_frame(void); /* once per frame, before the frame's update and drawing */
f32 prog_port_wide_factor(void); /* the widening of this frame: displayed aspect / the game's aspect (1: none) */
/* Once per frame, before the frame's update: switches the game's own Wide Screen option on when the port's ultrawide
 * option asked for it (VITakeWideScreenRequest) and the game may switch it now (docs/WIDESCREEN.md "The game's Wide
 * Screen option"; nothing happens without the request). */
void prog_port_screen_mode_request(void);
/* The display transform of a projection built for the game's 640 x 480 screen (2D layer, sprites, markers): its x
 * row divided by the widening, so that the game's screen sits in the middle of the wider picture (no-op at 1). */
void prog_port_display_projection(Mtx44 m);
/* The same transform without recording m as the 2D projection made last (prog_port_2d_view_select): for a projection
 * loaded only for a moment and replaced afterwards by the one saved before it (sel_time_disp_machine's machine model),
 * so that the 2D projection loaded again is still the recorded one and a later view selection re-centres it. */
void prog_port_display_projection_unrecorded(Mtx44 m);
/* While set, prog_port_display_projection leaves projections as they are: 2D drawn in the frame buffer's own
 * coordinates (the screen effects copy a part of the frame and draw it back at the same place). */
void prog_port_set_raw_2d(BOOL raw);
/* The move of a HUD group whose wide-screen squeeze is centred on center_x (sprite_set_wide_center: left groups
 * below the middle of the current 2D view, right groups above) towards its side of the widened view
 * (VIGetHudSpread); 0 at factor 1. */
f32 prog_port_hud_shift(f32 center_x);
/* Split screens: the HUD of a view is put while that view's viewport is set (enemy_ctrl.c, positions mapped into it by
 * sprite_viewport_x) and drawn later over the whole screen (sprite_queue_draw). Widened around the screen's middle it
 * would slide towards the middle of the screen; it is widened around its own view's middle instead. A 2D view is the
 * middle and half the width of a viewport in the game's 640-wide screen. */
typedef struct ProgPort2dView {
    f32 center_x;
    f32 half_width; /* 0: full width (drawn across the whole widened picture, not kept at 16:9) */
} ProgPort2dView;
/* The current GX viewport as a 2D view (the whole screen: 320, 320; always so at factor 1), or what
 * prog_port_2d_put_as says. */
void prog_port_2d_view_current(ProgPort2dView* view);
/* How the 2D put from now on is placed (prog_port_2d_view_current): by the viewport (default), as the whole screen's
 * 2D (the split screens' vertical divider), or full width (the horizontal divider: from edge to edge of the widened
 * picture). */
typedef enum ProgPort2dPut { PROG_PORT_2D_VIEWPORT, PROG_PORT_2D_SCREEN, PROG_PORT_2D_FULL_WIDTH } ProgPort2dPut;
void prog_port_2d_put_as(ProgPort2dPut how);
/* The 2D drawn from now on belongs to `view` (NULL: the whole screen): prog_port_display_projection widens around its
 * middle and prog_port_hud_shift moves groups towards its edges; a 2D projection made by prog_port_display_projection
 * that is loaded in GX is loaded again for the new view. Nothing at factor 1. */
void prog_port_2d_view_select(const ProgPort2dView* view);
/* The display transform of a scissor box in the frame buffer's coordinates of the game's 640-wide screen that clips
 * 2D drawn with a projection of prog_port_display_projection (the result screens' rows and machine panel,
 * sel_static_disp.c sel_set_scissor_screen): its left edge and width are moved like that 2D, x' = c + (x - c) / k
 * around the middle c of the current 2D view, each edge rounded to the nearest whole frame buffer pixel the same way
 * (so that boxes that touch in the game's layout touch exactly: no overlap, no gap). The top and height stay. Nothing
 * at factor 1, with raw 2D or a full-width 2D view. */
void prog_port_display_scissor(u32* left, u32* width);

#endif
