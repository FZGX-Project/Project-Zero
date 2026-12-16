/* screen2d.c - the 2D screen layer of main.dol (0x8006CCC8-0x8006CFF7; see screen2d.h). */
/* Subsystem document: docs/game/twod.md */
/* clang-format off */
#include "game.h"
#include "dol/screen2d.h"
#include "dol/mathutil.h"
#include "dol/main_data.h"
#include "dol/gxutil.h"
/* clang-format on */

/* Far plane of the 2D projection; the fade is drawn at z = SCREEN2D_FADE_Z. */
#define SCREEN2D_FAR 1000.0f
#define SCREEN2D_FADE_Z -1.0f

/* s_screen2d_height (.sbss) */
static f32 s_screen2d_height;
/* s_screen2d_width (.sbss) */
static f32 s_screen2d_width;
/* s_screen2d_fade_color (.sbss): colour drawn over the screen; nothing is drawn while its alpha is 0. */
static GXColor s_screen2d_fade_color;
/* s_screen2d_draw_callback (.sbss): drawn by screen2d_draw before the fade. Nothing in this program
 * sets it (screen2d_init clears it). */
static void (*s_screen2d_draw_callback)(void);

static void screen2d_draw_fade(void);

/* Opaque black fade, no callback, the screen size of the render mode. */
/* @orig main 0x8006CCC8 */
void screen2d_init(void) {
    s_screen2d_draw_callback = NULL;
    s_screen2d_fade_color = (GXColor){0x00, 0x00, 0x00, 0xFF}; /* main.dol 0x801A7398 */
    s_screen2d_width = (f32)g_render_mode->viWidth;
    s_screen2d_height = (f32)g_render_mode->viHeight;
}

/* Sets the 2D screen size used by screen2d_set_projection and the fade (screen2d_init starts with the
 * VI size); the option calibration screens widen it on a wide screen and put it back. */
/* @orig main 0x8006CD20 */
void screen2d_set_size(f32 width, f32 height) {
    s_screen2d_width = width;
    s_screen2d_height = height;
}

/* Copies the 2D screen size into *width and *height (the option calibration screens save it this way). */
/* @orig main 0x8006CD2C */
void screen2d_get_size(f32* width, f32* height) {
    *width = s_screen2d_width;
    *height = s_screen2d_height;
}

/* Sets the screen height; returns the previous one. */
/* @orig main 0x8006CD40 */
f32 screen2d_set_height(f32 height) {
    f32 prev = s_screen2d_height;

    s_screen2d_height = height;
    return prev;
}

/* Orthographic projection over the screen (x 0..width, y 0..height downwards, z 0..-1000) and an
 * identity position matrix. */
/* @orig main 0x8006CD50 */
void screen2d_set_projection(void) {
    Mtx44 proj;

    C_MTXOrtho(proj, 0.0f, s_screen2d_height, 0.0f, s_screen2d_width, 0.0f, SCREEN2D_FAR);
    gxutil_set_projection(proj, GX_ORTHOGRAPHIC);
    mathutil_mtxA_from_identity();
    GXLoadPosMtxImm(g_mtxa, GX_PNMTX0);
}

/* Draws the 2D layer: the callback (if any) and the fade, each with an identity position matrix. */
/* @orig main 0x8006CDA8 */
void screen2d_draw(void) {
    mathutil_mtxA_from_identity();
    GXLoadPosMtxImm(g_mtxa, GX_PNMTX0);
    if (s_screen2d_draw_callback != NULL) {
        s_screen2d_draw_callback();
    }
    mathutil_mtxA_from_identity();
    GXLoadPosMtxImm(g_mtxa, GX_PNMTX0);
    screen2d_draw_fade();
}

/* Sets the fade colour (its alpha is kept). */
/* @orig main 0x8006CDFC */
void screen2d_set_fade_color(GXColor color) {
    s_screen2d_fade_color.r = color.r;
    s_screen2d_fade_color.g = color.g;
    s_screen2d_fade_color.b = color.b;
}

/* Sets the fade opacity, 0 (none) .. 1 (the screen is covered). */
/* @orig main 0x8006CE1C */
void screen2d_set_fade_alpha(f32 alpha) { s_screen2d_fade_color.a = (u8)(s32)(255.0f * alpha); }

/* Draws the fade colour over the whole screen (no Z test or update, blended by its alpha). */
/* @orig main 0x8006CE44 */
static void screen2d_draw_fade(void) {
    if (s_screen2d_fade_color.a == 0) {
        return;
    }
    gxutil_set_z_mode(GX_FALSE, GX_ALWAYS, GX_FALSE);
    gxutil_set_num_chans(1); /* colour channels */
    gxutil_set_num_tex_gens(0); /* texture coordinate generators */
    gxutil_set_num_tev_stages(1); /* tev stages */
    gxutil_set_num_ind_stages(0); /* indirect stages */
    gxutil_set_tev_direct(GX_TEVSTAGE0);
    gxutil_set_chan_ctrl(GX_COLOR0A0, GX_FALSE, GX_SRC_REG, GX_SRC_REG, GX_LIGHT_NULL, GX_DF_CLAMP, GX_AF_NONE);
    gxutil_set_tev_swap_mode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_C0);
    gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_A0);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
    gxutil_set_cull_mode(GX_CULL_BACK);
    gxutil_set_vtx_desc_direct(1 << GX_VA_POS);
    GXSetTevColor(GX_TEVREG0, s_screen2d_fade_color);
    GXBegin(GX_QUADS, GX_VTXFMT7, 4);
    GXPosition3f32(0.0f, 0.0f, SCREEN2D_FADE_Z);
    GXPosition3f32(s_screen2d_width, 0.0f, SCREEN2D_FADE_Z);
    GXPosition3f32(s_screen2d_width, s_screen2d_height, SCREEN2D_FADE_Z);
    GXPosition3f32(0.0f, s_screen2d_height, SCREEN2D_FADE_Z);
}
