/* prog.c - screen mode and video set-up (render mode, frame buffer copy, viewport, projection
 * aspect), the current perspective projection, and queries about the progressive-scan prompt.
 * port: the prompt itself (prog_is_wide_screen .. prog_set_screen_mode, main_rel 0xA5DC4-0xA686F)
 * and its data were decompiled in relocation.c; the shared float pool and the string pool show they
 * belong to this file (see tools/decomp/unit_overrides.csv). */
/* Subsystem document: docs/game/program.md */
/* clang-format off */
#include "game.h"
#include "main/prog.h"
#include "dol/avsystem.h"
#include "dol/main_data.h"
#include "main/_prolog.h"
#include "main/alloc.h"
#include "main/font.h"
#include "main/relocation.h"
#include "dol/mathutil.h"
#include "dol/gxutil.h"
#include "main/driver.h"
#include "main/game_c.h"
#include "main/memcard.h"
/* clang-format on */

/* g_prog_debug_overscan: debug switch; while non-zero the main loop (main_prolog) draws the overscan
 * lines (prog_draw_overscan_lines) every frame. Nothing sets it, so it stays 0.
 * port: the original .bss object is 8 bytes; only its first word is ever read. */
s32 g_prog_debug_overscan;

/* s_perspective: the projection set last by prog_set_perspective. */
static ProgPerspective s_perspective;
/* s_perspective_saved: the projection saved by prog_push_perspective. */
static ProgPerspective s_perspective_saved;
/* port: the widening of the current frame for an ultrawide screen (prog_port_wide_frame; 1: none). */
static f32 s_prog_wide_factor = 1.0f;
/* port: prog_port_set_raw_2d */
static BOOL s_prog_raw_2d = FALSE;
/* port: a request of the port's ultrawide option for the game's Wide Screen mode, waiting for a point where the game
 * may switch it (prog_port_screen_mode_request) */
static BOOL s_prog_wide_screen_request = FALSE;
/* port: the 2D view (prog_port_2d_view_select: middle and half width in the 640-wide screen) and the last 2D
 * projection made by prog_port_display_projection: before its transform, and as GXGetProjectionv returns it after. */
static f32 s_prog_2d_center = 320.0f;
static f32 s_prog_2d_half = 320.0f;
static Mtx44 s_prog_2d_base;
static f32 s_prog_2d_loaded[7];
static BOOL s_prog_2d_valid = FALSE;
static ProgPort2dPut s_prog_2d_put = PROG_PORT_2D_VIEWPORT;

/* Field of view limits of prog_set_perspective (degrees). */
#define PROG_FOVY_MIN 0.5
#define PROG_FOVY_MAX 135.0
/* Field of view used when the requested one is not a number. */
#define PROG_FOVY_DEFAULT 55.0f

/* Applies the screen mode *screen_mode (always &g_prog_screen_mode): takes the SDK render mode of the
 * TV format (progressive scan when OSGetProgressiveMode says so), shapes it for the screen mode, adjusts
 * it for overscan into g_render_mode_obj and configures the video with it; then sets the display copy
 * size, clears the frame buffers, refreshes the camera view and the projection with the aspect of the
 * mode, sets the viewport, scissor and copy filter, and keeps the wide-screen flag across resets
 * (g_reboot_flags[3]). The original name comes from its panic message. */
/* @orig main_rel 0x000A6870 */
void init_system(s32* screen_mode) {
    ViewFrustum view;
    f32 fovy;
    f32 aspect;
    f32 near_z;
    f32 far_z;

    switch (VIGetTvFormat()) {
        case VI_NTSC:
            if (OSGetProgressiveMode() != 0) {
                *g_render_mode = GXNtsc480Prog;
            } else {
                *g_render_mode = GXNtsc480IntDf;
            }
            break;
        case VI_PAL:
            *g_render_mode = GXPal528IntDf;
            break;
        case VI_MPAL:
            *g_render_mode = GXMpal480IntDf;
            break;
        default:
            OSPanic("prog.c", 557, "init_system: invalid TV format\n");
            break;
    }

    switch (*screen_mode) {
        case PROG_SCREEN_4_3:
            GXAdjustForOverscan(g_render_mode, &g_render_mode_obj, 0, 16);
            g_render_mode = &g_render_mode_obj;
            VIConfigure(g_render_mode);
            VIWaitForRetrace();
            VIWaitForRetrace();
            VIFlush();
            *screen_mode = PROG_SCREEN_4_3;
            break;
        case PROG_SCREEN_16_9:
            GXAdjustForOverscan(g_render_mode, &g_render_mode_obj, 0, 16);
            g_render_mode = &g_render_mode_obj;
            VIConfigure(g_render_mode);
            VIWaitForRetrace();
            VIWaitForRetrace();
            VIFlush();
            *screen_mode = PROG_SCREEN_16_9;
            break;
        case PROG_SCREEN_16_9_LETTERBOX:
            /* 360 lines in the middle of the 480 */
            g_render_mode->xfbHeight = 360;
            g_render_mode->viHeight = 360;
            g_render_mode->viXOrigin = 40;
            g_render_mode->viYOrigin = 60;
            GXAdjustForOverscan(g_render_mode, &g_render_mode_obj, 0, 12);
            g_render_mode = &g_render_mode_obj;
            VIConfigure(g_render_mode);
            VIWaitForRetrace();
            VIWaitForRetrace();
            VIFlush();
            *screen_mode = PROG_SCREEN_16_9_LETTERBOX;
            break;
        case PROG_SCREEN_4_3_FULL:
            GXAdjustForOverscan(g_render_mode, &g_render_mode_obj, 0, 0);
            g_render_mode = &g_render_mode_obj;
            VIConfigure(g_render_mode);
            VIWaitForRetrace();
            VIWaitForRetrace();
            VIFlush();
            *screen_mode = PROG_SCREEN_4_3_FULL;
            break;
    }

    /* port: the console's video output has no picture aspect (in the 16:9 modes a 16:9 TV stretches the
     * anamorphic picture); the native presentation is told the aspect of the screen mode (vi.h) */
    PORT_NOTE("presentation aspect from the screen mode");
    VISetDisplayAspect(prog_get_aspect());

    /* display copy source and destination (main.dol keeps the last values and skips repeats) */
    gxutil_set_disp_copy_src(0, 0, g_render_mode->fbWidth, g_render_mode->efbHeight);
    gxutil_set_disp_copy_dst(g_render_mode->fbWidth, g_render_mode->xfbHeight);
    GXCopyDisp(g_av_frame_buffers->xfb[0], GX_TRUE);
    GXCopyDisp(g_av_frame_buffers->xfb[1], GX_FALSE);
    GXCopyDisp(g_av_frame_buffers->xfb[0], GX_FALSE);

    view_frustum_get(&view);
    view_frustum_set(&view.eye, &view.rot, view.fovy, prog_get_aspect(), view.shift_x, view.shift_y);
    prog_get_perspective(&fovy, &aspect, &near_z, &far_z);
    prog_set_perspective(fovy, prog_get_aspect(), near_z, far_z);

    GXSetViewport(0.0f, 0.0f, (f32)g_render_mode->fbWidth, (f32)g_render_mode->efbHeight, 0.0f, 1.0f);
    /* scissor (main.dol keeps the last values and skips repeats) */
    gxutil_set_scissor(0, 0, g_render_mode->fbWidth, g_render_mode->efbHeight);
    GXSetCopyFilter(g_render_mode->aa, g_render_mode->sample_pattern, GX_TRUE, g_render_mode->vfilter);

    /* port: the original inlines prog_is_wide_screen here */
    if (prog_is_wide_screen()) {
        g_reboot_flags[REBOOT_FLAG_WIDE_SCREEN] = 1;
    } else {
        g_reboot_flags[REBOOT_FLAG_WIDE_SCREEN] = 0;
    }
}

/* Draws two red horizontal lines across the 640-wide screen at y = 25 and y = 454 when the external
 * frame buffer is 448 lines high (a 480-line mode with the 16-line overscan margins). Caller: main_prolog
 * (its main loop, while g_prog_debug_overscan is non-zero). */
/* @orig main_rel 0x000A6E68 */
void prog_draw_overscan_lines(void) {
    if ((f32)g_render_mode->xfbHeight == 448.0f) {
        GXColor top = {0xFF, 0x00, 0x00, 0xFF};
        GXColor bottom = {0xFF, 0x00, 0x00, 0xFF};

        draw2d_begin();
        draw2d_line(0, 25, 640, 25, &top);
        draw2d_line(0, 454, 640, 454, &bottom);
        draw2d_end();
    }
}

/* The address of the screen mode g_prog_screen_mode (PROG_SCREEN_*). Nothing calls it. */
/* @orig main_rel 0x000A6F10 */
s32* prog_get_screen_mode_ptr(void) { return &g_prog_screen_mode; }

/* The screen mode g_prog_screen_mode (PROG_SCREEN_*). Callers: memcard_save_data_reset, sprite_draw_quad,
 * tex_spr_put_sub. */
/* @orig main_rel 0x000A6F1C */
s32 prog_get_screen_mode(void) { return g_prog_screen_mode; }

/* TRUE while the progressive-scan question is on screen (title submode SMD_TITLE_PROG, prompt
 * asking or restarting). */
/* @orig main_rel 0x000A6F2C */
BOOL prog_prompt_is_shown(void) {
    if (g_game_submode != SMD_TITLE_PROG) {
        return FALSE;
    }
    if (g_prog_prompt->state == PROG_PROMPT_ASK || g_prog_prompt->state == PROG_PROMPT_WAIT) {
        return TRUE;
    }
    return FALSE;
}

/* TRUE while the progressive-scan prompt restarts (prog_prompt_restart, fade running). */
/* @orig main_rel 0x000A6F6C */
BOOL prog_prompt_is_restarting(void) {
    if (g_game_submode != SMD_TITLE_PROG) {
        return FALSE;
    }
    if (g_prog_prompt->state == PROG_PROMPT_WAIT) {
        return TRUE;
    }
    return FALSE;
}

/* Restarts the progressive-scan prompt (reset pressed while it is shown): fades the screen out over
 * 60 frames and waits in PROG_PROMPT_WAIT until the fade is over. */
/* @orig main_rel 0x000A6FA0 */
void prog_prompt_restart(void) {
    fade_start(0, 60, g_prog_title_tasks);
    g_prog_prompt->state = PROG_PROMPT_WAIT;
}

/* Aspect ratio of the screen mode: 16:9 in the wide-screen modes, else 4:3. */
/* @orig main_rel 0x000A6FE8 */
f32 prog_get_aspect(void) {
    if (prog_is_wide_screen()) {
        return 16.0f / 9.0f;
    }
    return 4.0f / 3.0f;
}

/* Sets the perspective projection (GX projection matrix through main.dol) and remembers it; fovy is
 * limited to 0.5 .. 135 degrees (55 when it is not a number). */
/* @orig main_rel 0x000A7024 */
void prog_set_perspective(f32 fovy, f32 aspect, f32 near_z, f32 far_z) {
    f32 tan_half;

    if (fovy < PROG_FOVY_MIN) {
        fovy = PROG_FOVY_MIN;
    } else if (fovy > PROG_FOVY_MAX) {
        fovy = PROG_FOVY_MAX;
    }
    /* the original tests the exponent bits (infinite or NaN) */
    if (!isfinite(fovy)) {
        fovy = PROG_FOVY_DEFAULT;
    }
    /* port: an ultrawide frame shows more to the sides (prog_port_wide_frame); the record below keeps the game's aspect */
    gxutil_set_perspective(fovy, s_prog_wide_factor != 1.0f ? aspect * s_prog_wide_factor : aspect, near_z, far_z);
    s_perspective.fovy = fovy;
    s_perspective.aspect = aspect;
    s_perspective.near_z = near_z;
    s_perspective.far_z = far_z;
    /* half the field of view as an angle (0x10000 = 360 degrees); the float constant is widened to
     * double as in the original */
    tan_half = mathutil_tan((s32)((65536.0f / 360.0f) * (0.5 * fovy)));
    s_perspective.tan_half_fovy = tan_half;
    s_perspective.inv_tan_half_fovy = 1.0 / tan_half;
}

/* Returns the parameters of the current projection; NULL pointers are skipped. */
/* @orig main_rel 0x000A714C */
void prog_get_perspective(f32* fovy, f32* aspect, f32* near_z, f32* far_z) {
    if (fovy != NULL) {
        *fovy = s_perspective.fovy;
    }
    if (aspect != NULL) {
        *aspect = s_perspective.aspect;
    }
    if (near_z != NULL) {
        *near_z = s_perspective.near_z;
    }
    if (far_z != NULL) {
        *far_z = s_perspective.far_z;
    }
}

/* tan of half the vertical field of view of the current projection (prog_set_perspective, after its
 * 0.5 .. 135-degree limit). */
/* @orig main_rel 0x000A71AC */
f32 prog_get_tan_half_fovy(void) { return s_perspective.tan_half_fovy; }

/* 1 / prog_get_tan_half_fovy() of the current projection. Caller: car_marker_draw. */
/* @orig main_rel 0x000A71BC */
f32 prog_get_inv_tan_half_fovy(void) { return s_perspective.inv_tan_half_fovy; }

/* Saves the current projection (main.dol saves its GX projection too); restored by
 * prog_pop_perspective. One level only. */
/* @orig main_rel 0x000A71CC */
void prog_push_perspective(void) {
    gxutil_push_projection();
    s_perspective_saved = s_perspective;
}

/* Restores the projection saved by prog_push_perspective (and main.dol's GX projection). */
/* @orig main_rel 0x000A722C */
void prog_pop_perspective(void) {
    gxutil_pop_projection();
    s_perspective = s_perspective_saved;
}

/* Always FALSE in this version; the car renderer (car.c) asks it with an 8-bit id and skips a
 * drawing branch when it returns FALSE. */
/* @orig main_rel 0x000A728C */
BOOL prog_always_false(u8 id) {
    (void)id;
    return FALSE;
}

/* ---- port: ultrawide pictures (docs/WIDESCREEN.md; not in the original) ------------------------------------------- */

/* The game's aspect in its Wide Screen mode. */
#define PROG_PORT_ASPECT_16_9 (16.0f / 9.0f)

/* Decides the widening of the frame about to be updated and drawn: with the port's option on (VIGetTargetAspect),
 * the game's Wide Screen mode on and a race scene shown (game_port_wide_scene), the displayed aspect / 16:9, else 1;
 * then tells the presentation the aspect of this frame. With the option off nothing happens (the game as on the
 * console). Only the drawing reads the factor: the projection matrices given to GX (prog_set_perspective,
 * prog_port_display_projection) and the culling of drawn objects (view_frustum_test_sphere_display). */
void prog_port_wide_frame(void) {
    f32 target = VIGetTargetAspect();
    f32 factor = 1.0f;

    s_prog_2d_center = 320.0f;
    s_prog_2d_half = 320.0f;
    s_prog_2d_valid = FALSE;
    if (!(target > 0.0f)) {
        s_prog_wide_factor = 1.0f;
        return;
    }
    if (g_prog_screen_mode == PROG_SCREEN_16_9 && target > PROG_PORT_ASPECT_16_9 && game_port_wide_scene()) {
        factor = target / PROG_PORT_ASPECT_16_9;
    }
    s_prog_wide_factor = factor;
    VISetDisplayAspect(prog_get_aspect() * factor);
}

/* The widening of the current frame set by prog_port_wide_frame (1: none). Callers: camera_set_view,
 * car_port_disp_display_only. */
f32 prog_port_wide_factor(void) { return s_prog_wide_factor; }

/* Where the game may switch its screen mode for the port. Never in the start-up: the boot logos, the progressive-scan
 * prompt and the memory card check, which applies the screen mode of the game data it loads (g_title_prog_done is set
 * when the prompt's scene hands over to the check); never while the game may change the mode or its game data itself
 * (a card operation, the options' Screen Mode page) or while a race is set up (of any kind: its cameras took their
 * aspect at its start). Then: between two scenes (the one left has ended, the next one starts after the switch with
 * the new mode: e.g. the end of the start-up's card check, before the title's attract race), and in the scenes of the
 * menus where the game itself offers the option (the title, the mode select's menus, the options). Other scenes show
 * 3D that took its aspect when the scene began (the controls demo, movies, the garage, ceremonies): the switch waits
 * for their end. */
static BOOL prog_port_screen_mode_can_switch(void) {
    if (memcard_get_busy() != 0 || game_is_race_active() || !g_title_prog_done) {
        return FALSE;
    }
    if (g_game_submode == -1 && (g_game_next_submode != -1 || g_game_next_mode != -1)) {
        /* between two scenes (mode_update ended the last one; the next one's init comes in this frame) */
        return g_game_next_submode != SMD_TITLE_MEMCARD && g_game_prev_submode != SMD_OPTION_WIDE;
    }
    switch (g_game_mode) {
        case MD_TITLE:
            /* not in the card check, the attract race, the controls demo with its 3D, the movie, the card scene */
            switch (g_game_submode) {
                case SMD_TITLE_LOGO:
                case SMD_TITLE_WARNING:
                case SMD_TITLE_RATING:
                case SMD_TITLE_MAIN:
                case SMD_TITLE_MENU:
                case SMD_TITLE_RANKING:
                    return TRUE;
                default:
                    return FALSE;
            }
        case MD_SEL:
            /* not while game data is loaded or a race is about to be set up */
            return g_game_submode != -1 && g_game_submode != SMD_SEL_MEMCARD_CHECK &&
                   g_game_submode != SMD_SEL_GAMEDATA_LOAD && g_game_submode != SMD_SEL_CUSTDATA_LOAD &&
                   g_game_submode != SMD_SEL_START_YOUR_ENGINE;
        case MD_OPTION:
            /* not on the Screen Mode page (it keeps its own copy of the mode until the player leaves it) or while game
             * data is loaded or saved */
            return g_game_submode != -1 && g_game_submode != SMD_OPTION_WIDE &&
                   g_game_submode != SMD_OPTION_SAVE_WAIT && g_game_submode != SMD_OPTION_CARD_GDATA;
        default:
            return FALSE;
    }
}

/* The port's ultrawide pictures extend the game's own Wide Screen mode (docs/WIDESCREEN.md "The game's Wide Screen
 * option"). When the player chooses an aspect ratio wider than 16:9 in the port's settings, the application asks for
 * that mode (VITakeWideScreenRequest); here, at the first frame where the game may switch it
 * (prog_port_screen_mode_can_switch), it is switched on the way the OPTIONS > Screen Mode page does it when the player
 * chooses Wide Screen and keeps it: prog_set_screen_mode (init_system: the video, the display copies, the projection,
 * the flag kept across resets) and the game data's screen mode (shown by that page, saved with the game data at the
 * game's next save of it). Called by the main loop before the frame's update, where the options page switches it.
 * The request is dropped when the aspect ratio is no longer wider than 16:9 by then. Nothing switches the mode back:
 * after the switch it is the player's game option again (OPTIONS > Screen Mode). */
void prog_port_screen_mode_request(void) {
    s32 mode;
    s32 saved;

    /* without a request nothing of the game is asked (runs without the port's settings: only this flag is read) */
    if (VITakeWideScreenRequest()) {
        s_prog_wide_screen_request = TRUE;
    }
    if (!s_prog_wide_screen_request || !prog_port_screen_mode_can_switch()) {
        return;
    }
    s_prog_wide_screen_request = FALSE;
    if (!(VIGetTargetAspect() > PROG_PORT_ASPECT_16_9)) {
        return;
    }
    mode = g_prog_screen_mode;
    saved = g_save_data.screen_mode;
    if (mode == PROG_SCREEN_16_9 && saved == PROG_SCREEN_16_9) {
        OSReport("port: ultrawide aspect ratio: the game's Wide Screen option is on already\n");
        return;
    }
    OSReport(
        "port: ultrawide aspect ratio: the game's Wide Screen option switched on (screen mode %d -> 1, the game "
        "data's %d -> 1)\n",
        (int)mode, (int)saved);
    if (mode != PROG_SCREEN_16_9) {
        prog_set_screen_mode(PROG_SCREEN_16_9);
    }
    g_save_data.screen_mode = PROG_SCREEN_16_9;
}

/* While raw is set, prog_port_display_projection(_unrecorded) and prog_port_display_scissor change nothing
 * and prog_port_hud_shift gives 0. Caller: screfc_draw. */
void prog_port_set_raw_2d(BOOL raw) { s_prog_raw_2d = raw; }

/* How far a HUD group centred on center_x moves out towards its side of the current 2D view, in the game's 2D
 * coordinates. 0 at factor 1, with raw 2D, for a group at the view's middle, in a full-width view (half width 0)
 * and while VIGetHudSpread() is not above 0. Callers: tex_spr_put_sub, sprite_draw_quad, stage_draw_map. */
f32 prog_port_hud_shift(f32 center_x) {
    f32 k = s_prog_wide_factor;
    f32 spread;

    if (k == 1.0f || s_prog_raw_2d || center_x == s_prog_2d_center || 0.0f == s_prog_2d_half) {
        return 0.0f;
    }
    spread = VIGetHudSpread();
    if (!(spread > 0.0f)) {
        return 0.0f;
    }
    /* half width * (k - 1) * spread: below 0 (to the left) for a group left of the view's middle, above 0 for one
     * right of it */
    /* the view's edges are at its middle -+ its half width times k in the game's 2D coordinates (the screen: 320 -+
     * 320 k) */
    return (center_x < s_prog_2d_center ? -s_prog_2d_half : s_prog_2d_half) * (k - 1.0f) * spread;
}

/* x' = c + (x - c) / k around the 2D view's middle c, in normalized device coordinates: the x row divided by k plus d
 * times the w row, d = (c - 320) / 320 (1 - 1/k) (the w row is (0 0 0 1) for orthographic projections and (0 0 -1 0)
 * for perspective ones). */
static void prog_port_2d_transform(Mtx44 m, f32 k) {
    f32 d = (s_prog_2d_center - 320.0f) / 320.0f * (1.0f - 1.0f / k);
    s32 j;

    if (0.0f == s_prog_2d_half) {
        return; /* full width */
    }
    for (j = 0; j < 4; j++) {
        m[0][j] = m[0][j] / k + d * m[3][j];
    }
}

/* The projection as gxutil_set_projection hands it to GX (and GXGetProjectionv returns it). */
static GXProjectionType prog_port_2d_record(const Mtx44 m) {
    BOOL persp = 0.0f == m[3][3];

    s_prog_2d_loaded[0] = persp ? (f32)GX_PERSPECTIVE : (f32)GX_ORTHOGRAPHIC;
    s_prog_2d_loaded[1] = m[0][0];
    s_prog_2d_loaded[2] = persp ? m[0][2] : m[0][3];
    s_prog_2d_loaded[3] = m[1][1];
    s_prog_2d_loaded[4] = persp ? m[1][2] : m[1][3];
    s_prog_2d_loaded[5] = m[2][2];
    s_prog_2d_loaded[6] = m[2][3];
    return persp ? GX_PERSPECTIVE : GX_ORTHOGRAPHIC;
}

/* At a widening other than 1 and without raw 2D: transforms m for the current 2D view (prog_port_2d_transform;
 * a full-width view leaves it as it is) and records it as the 2D projection made last, for
 * prog_port_2d_view_select. Callers: car_marker_name_set_ortho, draw2d_begin, sprite_set_projection. */
void prog_port_display_projection(Mtx44 m) {
    f32 k = s_prog_wide_factor;

    if (k != 1.0f && !s_prog_raw_2d) {
        memcpy(s_prog_2d_base, m, sizeof(Mtx44));
        prog_port_2d_transform(m, k);
        prog_port_2d_record(m);
        s_prog_2d_valid = TRUE;
    }
}

/* prog_port_display_projection's transform without its record. Caller: sel_time_disp_machine. */
void prog_port_display_projection_unrecorded(Mtx44 m) {
    f32 k = s_prog_wide_factor;

    /* the same transform; the recorded 2D projection (s_prog_2d_base, s_prog_2d_loaded, s_prog_2d_valid) stays the
     * one the caller loads again afterwards */
    if (k != 1.0f && !s_prog_raw_2d) {
        prog_port_2d_transform(m, k);
    }
}

/* The current 2D view, for a 2D put now: the middle and half width of the GX viewport in the game's 640-wide
 * screen. The whole screen (320, 320) at factor 1, while put as the screen, without a frame buffer width, or for a
 * viewport 639 or more wide or not above 0 wide; half width 0 while put full width (factor not 1).
 * Callers: sprite_put, sprite_put_pixels. */
void prog_port_2d_view_current(ProgPort2dView* view) {
    f32 vp[6];
    f32 fb_width;
    f32 left;
    f32 width;

    view->center_x = 320.0f;
    view->half_width = 320.0f;
    if (s_prog_wide_factor == 1.0f || s_prog_2d_put == PROG_PORT_2D_SCREEN) {
        return;
    }
    if (s_prog_2d_put == PROG_PORT_2D_FULL_WIDTH) {
        view->half_width = 0.0f;
        return;
    }
    /* the viewport's left edge (vp[0]) and width (vp[2]) from frame buffer pixels to the 640-wide screen */
    GXGetViewportv(vp);
    fb_width = (f32)video_get_fb_width();
    if (!(fb_width > 0.0f)) {
        return;
    }
    left = 640.0f * vp[0] / fb_width;
    width = 640.0f * vp[2] / fb_width;
    if (width > 0.0f && width < 639.0f) {
        view->center_x = left + 0.5f * width;
        view->half_width = 0.5f * width;
    }
}

/* How prog_port_2d_view_current places the 2D put from now on. Callers: hud_draw_divider_h,
 * hud_draw_divider_v. */
void prog_port_2d_put_as(ProgPort2dPut how) { s_prog_2d_put = how; }

/* Makes view (NULL: 320 / 320, the whole screen) the current 2D view. Without raw 2D, once
 * prog_port_display_projection has recorded a 2D projection since prog_port_wide_frame and GX still has the one
 * recorded last, loads that 2D projection again transformed for the new view. Nothing at a widening of 1 or when
 * view is the current one. Caller: sprite_queue_draw. */
void prog_port_2d_view_select(const ProgPort2dView* view) {
    f32 k = s_prog_wide_factor;
    f32 center = view != NULL ? view->center_x : 320.0f;
    f32 half = view != NULL ? view->half_width : 320.0f;
    f32 current[7];
    Mtx44 m;
    GXProjectionType type;

    if (k == 1.0f || (center == s_prog_2d_center && half == s_prog_2d_half)) {
        return;
    }
    s_prog_2d_center = center;
    s_prog_2d_half = half;
    if (s_prog_raw_2d || !s_prog_2d_valid) {
        return;
    }
    /* the 2D projection made last is the one loaded: load it again around the new middle */
    GXGetProjectionv(current);
    if (memcmp(current, s_prog_2d_loaded, sizeof(current)) != 0) {
        return;
    }
    memcpy(m, s_prog_2d_base, sizeof(Mtx44));
    prog_port_2d_transform(m, k);
    type = prog_port_2d_record(m);
    gxutil_set_projection(m, type);
}

/* A scissor box edge x (whole frame buffer pixels) moved like the 2D it clips, x' = c + (x - c) / k around the middle c
 * (frame buffer pixels), and rounded to the nearest whole pixel (halves to the right). One function for both edges of
 * every box: an edge that two boxes share in the game's layout (a ranking row's left part ends where its right part
 * begins) lands on the same pixel for both, so they touch exactly, with no column drawn twice and none left out. */
static f32 prog_port_scissor_edge(u32 x, f32 c, f32 k) { return floorf(c + ((f32)x - c) / k + 0.5f); }

/* Moves the scissor box's left edge and width like the widened 2D it clips (see prog.h); nothing at a
 * widening of 1, with raw 2D or a full-width 2D view. Caller: sel_set_scissor_screen. */
void prog_port_display_scissor(u32* left, u32* width) {
    f32 k = s_prog_wide_factor;
    f32 fb_width;
    f32 center;
    f32 x0;
    f32 x1;

    if (k == 1.0f || s_prog_raw_2d || 0.0f == s_prog_2d_half) {
        return;
    }
    fb_width = (f32)video_get_fb_width();
    if (!(fb_width > 0.0f)) {
        return;
    }
    /* the 2D view's middle in frame buffer pixels (the 2D layer's 640 units across the frame buffer's width) */
    center = s_prog_2d_center * fb_width / 640.0f;
    /* GX's scissor box is in whole frame buffer pixels (GXSetScissor; the renderers multiply it by their whole EFB
     * scale), so an edge cannot fall inside a pixel: each edge is at most half a frame buffer pixel from where the 2D
     * has it (docs/WIDESCREEN.md "Result screens") */
    x0 = prog_port_scissor_edge(*left, center, k);
    x1 = prog_port_scissor_edge(*left + *width, center, k);
    /* the left edge at least 0, the right edge at most fb_width and then not left of the left edge (width >= 0) */
    if (x0 < 0.0f) {
        x0 = 0.0f;
    }
    if (x1 > fb_width) {
        x1 = fb_width;
    }
    if (x1 < x0) {
        x1 = x0;
    }
    *left = (u32)x0;
    *width = (u32)(x1 - x0);
}
