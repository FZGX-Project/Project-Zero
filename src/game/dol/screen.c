/* screen.c - screen-space drawing helpers of the AV engine (main.dol 0x80007A44-0x80007CDB,
 * 0x80007F70-0x80008BA7); see screen.h. */
/* Subsystem document: docs/game/twod.md */
/* clang-format off */
#include "game.h"
#include "dol/screen.h"
#include "dol/main_data.h"
#include "dol/gxutil.h"
#include "dol/mathutil.h"
/* clang-format on */

/* Z value the frame buffer copy clears to (the far end of the 24-bit Z range). */
#define SCREEN_CLEAR_Z 0x00FFFFFF
/* Number of values GXGetProjectionv returns (type, then the six projection parameters). */
#define SCREEN_PROJECTION_SIZE 7

/* s_clear_color (.sdata): the colour the frame buffer is cleared to. */
static GXColor s_clear_color = {0x00, 0x00, 0x00, 0xFF};
/* s_clear_color_custom: set when a scene chose the clear colour (screen_set_clear_color), cleared when it is
 * reset to black (screen_init_clear_color, screen_reset_clear_color). */
static s32 s_clear_color_custom;

static void screen_set_tex_rect_state(GXTexObj* tex, const ScreenRect* rect);
static void screen_set_rect_frame_state(const ScreenRect* rect);

/* Black clear colour (GX copy clear colour, Z at the far end) and a black far-plane quad over the
 * whole screen. */
/* @orig main 0x80007A44 */
void screen_init_clear_color(void) {
    GXColor black = {0x00, 0x00, 0x00, 0xFF}; /* main.dol 0x801A6F00 */

    s_clear_color = black;
    gxutil_set_copy_clear(s_clear_color, SCREEN_CLEAR_Z);
    screen_fill_far(&s_clear_color);
    s_clear_color_custom = 0;
}

/* Sets the clear colour (and fills the screen with it) when it changes, and marks it as chosen. */
/* @orig main 0x80007AB4 */
void screen_set_clear_color(const GXColor* color) {
    if (s_clear_color.r != color->r || s_clear_color.g != color->g || s_clear_color.b != color->b ||
        s_clear_color.a != color->a) {
        s_clear_color = *color;
        gxutil_set_copy_clear(s_clear_color, SCREEN_CLEAR_Z);
        screen_fill_far(&s_clear_color);
    }
    s_clear_color_custom = 1;
}

/* screen_set_clear_color with black (the disc error screen). */
/* @orig main 0x80007B68 */
void screen_set_clear_color_black(void) {
    GXColor black = {0x00, 0x00, 0x00, 0xFF}; /* main.dol 0x801A6F04 */

    /* inlined in the original */
    screen_set_clear_color(&black);
}

/* Gives the clear colour to GX again (after something else changed the copy clear colour). */
/* @orig main 0x80007C2C */
void screen_apply_clear_color(void) {
    gxutil_set_copy_clear(s_clear_color, SCREEN_CLEAR_Z);
}

/* Back to a black clear colour (without filling the screen) unless a scene chose one; `force` resets
 * it in any case. */
/* @orig main 0x80007C60 */
void screen_reset_clear_color(BOOL force) {
    if (force != 0 || s_clear_color_custom == 0) {
        GXColor black = {0x00, 0x00, 0x00, 0xFF}; /* main.dol 0x801A6F08 */

        s_clear_color = black;
        gxutil_set_copy_clear(s_clear_color, SCREEN_CLEAR_Z);
    }
    s_clear_color_custom = 0;
}

/* A colour swinging between `a` and `b` along a sine wave: frame & 0x3F gives the phase (one period
 * per 64 frames at `speed` 1). Each channel is interpolated from the larger towards the smaller value;
 * the channels of `a` and `b` are swapped in place where `a` is the smaller. */
/* @orig main 0x80007F70 */
GXColor color_pulse(GXColor* a, GXColor* b, s32 frame, f32 speed) {
    f32 f = 0.5f * (1.0f + mathutil_sin((s16)(s32)(speed * (f32)((frame & 0x3F) << 10))));
    f32 t_r;
    f32 t_g;
    f32 t_b;
    f32 t_a;
    GXColor out;
    u8 tmp;

    if (a->r < b->r) {
        tmp = a->r;
        a->r = b->r;
        b->r = tmp;
        t_r = (f32)(1.0 - f);
    } else {
        t_r = f;
    }
    if (a->g < b->g) {
        tmp = a->g;
        a->g = b->g;
        b->g = tmp;
        t_g = (f32)(1.0 - f);
    } else {
        t_g = f;
    }
    if (a->b < b->b) {
        tmp = a->b;
        a->b = b->b;
        b->b = tmp;
        t_b = (f32)(1.0 - f);
    } else {
        t_b = f;
    }
    if (a->a < b->a) {
        tmp = a->a;
        a->a = b->a;
        b->a = tmp;
        t_a = (f32)(1.0 - f);
    } else {
        t_a = f;
    }
    out.r = (u8)(a->r - (u8)(s32)(t_r * ((f32)a->r - (f32)b->r)));
    out.g = (u8)(a->g - (u8)(s32)(t_g * ((f32)a->g - (f32)b->g)));
    out.b = (u8)(a->b - (u8)(s32)(t_b * ((f32)a->b - (f32)b->b)));
    out.a = (u8)(a->a - (u8)(s32)(t_a * ((f32)a->a - (f32)b->a)));
    return out;
}

/* color_pulse of copies of `a` and `b` at the current frame (g_frame_counter). */
/* @orig main 0x800081C8 */
GXColor color_pulse_now(const GXColor* a, const GXColor* b, f32 speed) {
    GXColor color_b = *b;
    GXColor color_a = *a;

    return color_pulse(&color_a, &color_b, g_frame_counter, speed);
}

/* Fills the whole screen with `color` by drawing a quad just in front of the far plane of the current
 * projection (Z test always passes and writes Z), untextured, unlit, no fog, no blending. */
/* @orig main 0x80008204 */
void screen_fill_far(const GXColor* color) {
    GXColor kcolor = *color;
    GXColor zero = {0x00, 0x00, 0x00, 0x00}; /* main.dol 0x801A7910, 0x801A7914 */
    f32 proj[SCREEN_PROJECTION_SIZE];
    f32 near_far;
    f32 x_left;
    f32 x_right;
    f32 y_top;
    f32 y_bottom;
    f32 z;

    gxutil_set_vtx_desc_direct(1 << GX_VA_POS);
    gxutil_set_cull_mode(GX_CULL_NONE);
    gxutil_set_tev_direct(GX_TEVSTAGE0);
    gxutil_set_tev_kalpha_sel(GX_TEVSTAGE0, GX_TEV_KASEL_K0_A);
    gxutil_set_tev_kcolor_sel(GX_TEVSTAGE0, GX_TEV_KCSEL_K0);
    gxutil_set_tev_kcolor(GX_KCOLOR0, kcolor);
    gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    gxutil_set_mat_color(zero); /* channel 0 material colour */
    gxutil_set_amb_color(zero); /* channel 0 ambient colour */
    gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_KONST);
    gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_KONST);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_num_tev_stages(1);  /* tev stages */
    gxutil_set_num_chans(1);  /* colour channels */
    gxutil_set_num_tex_gens(0);  /* texture coordinate generators */
    gxutil_set_num_ind_stages(0);  /* indirect stages */
    gxutil_set_blend_mode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
    gxutil_set_z_mode(GX_TRUE, GX_ALWAYS, GX_TRUE);
    gxutil_enable_fog(FALSE); /* fog off */
    GXGetProjectionv(proj);
    near_far = proj[6] / proj[5];
    if ((u32)proj[0] == GX_PERSPECTIVE) {
        f32 scale_x;
        f32 scale_y;

        /* view-space depth one Z step (2^-24) in front of the far plane */
        z = -(near_far - (near_far - proj[6] / (proj[5] - 1.0f)) / 16777216.0f);
        scale_x = z / proj[1];
        scale_y = z / proj[3];
        x_right = (1.0f - proj[2]) * scale_x;
        x_left = (-1.0f - proj[2]) * scale_x;
        y_top = (1.0f - proj[4]) * scale_y;
        y_bottom = (-1.0f - proj[4]) * scale_y;
    } else {
        f32 scale_x = 1.0f / proj[1];
        f32 scale_y = 1.0f / proj[3];

        z = -(near_far - (near_far - -(1.0f + proj[6]) / proj[5]) / 16777216.0f);
        x_right = (1.0f - proj[2]) * scale_x;
        x_left = (-1.0f - proj[2]) * scale_x;
        y_top = (1.0f - proj[4]) * scale_y;
        y_bottom = (-1.0f - proj[4]) * scale_y;
    }
    mathutil_mtxA_push();
    mathutil_mtxA_from_identity();
    GXLoadPosMtxImm(g_mtxa, GX_PNMTX0);
    mathutil_mtxA_pop();
    GXBegin(GX_QUADS, GX_VTXFMT0, 4);
    GXPosition3f32(x_left, y_top, z);
    GXPosition3f32(x_right, y_top, z);
    GXPosition3f32(x_right, y_bottom, z);
    GXPosition3f32(x_left, y_bottom, z);
    GXEnd(); /* port: inline no-op on the console; the port submits the quad here */
}

/* Draws `tex` on the rectangle `rect` (in front of the camera, identity model-view matrix), then its
 * one-pixel frame in rect->frame_color and, with rect->show_corners, the outline of rect->corners and
 * a line from each of them to the matching corner of the rectangle. */
/* @orig main 0x800084E8 */
void screen_draw_tex_rect(GXTexObj* tex, const ScreenRect* rect) {
    f32 proj[SCREEN_PROJECTION_SIZE];
    f32 scale_x;
    f32 scale_y;
    f32 x0;
    f32 x1;
    f32 y0;
    f32 y1;
    f32 z;

    screen_set_tex_rect_state(tex, rect);
    mathutil_mtxA_push();
    mathutil_mtxA_from_identity();
    gxutil_load_mtxa(); /* matrix A -> position and normal matrix 0 */
    mathutil_mtxA_pop();
    GXGetProjectionv(proj);
    scale_x = -1.0f / proj[1];
    scale_y = 1.0f / proj[3];
    x0 = scale_x * (rect->left * rect->z);
    x1 = scale_x * (rect->right * rect->z);
    y0 = scale_y * (rect->top * rect->z);
    y1 = scale_y * (rect->bottom * rect->z);
    GXBegin(GX_QUADS, GX_VTXFMT0, 4);
    GXPosition3f32(x0, y0, rect->z);
    GXTexCoord2f32(0.0f, 0.0f);
    GXPosition3f32(x1, y0, rect->z);
    GXTexCoord2f32(1.0f, 0.0f);
    GXPosition3f32(x1, y1, rect->z);
    GXTexCoord2f32(1.0f, 1.0f);
    GXPosition3f32(x0, y1, rect->z);
    GXTexCoord2f32(0.0f, 1.0f);
    GXEnd(); /* port: inline no-op on the console; the port submits the quad here, before the frame state */

    screen_set_rect_frame_state(rect);
    z = rect->z;
    GXBegin(GX_LINESTRIP, GX_VTXFMT0, 5);
    GXPosition3f32(x0, y0, z);
    GXPosition3f32(x1, y0, z);
    GXPosition3f32(x1, y1, z);
    GXPosition3f32(x0, y1, z);
    GXPosition3f32(x0, y0, z);
    GXEnd(); /* port: inline no-op on the console; the port submits the frame here, with its state */
    if (rect->show_corners != 0) {
        GXBegin(GX_LINESTRIP, GX_VTXFMT0, 5);
        GXPosition3f32(rect->corners[0].x, rect->corners[0].y, rect->corners[0].z);
        GXPosition3f32(rect->corners[1].x, rect->corners[1].y, rect->corners[1].z);
        GXPosition3f32(rect->corners[2].x, rect->corners[2].y, rect->corners[2].z);
        GXPosition3f32(rect->corners[3].x, rect->corners[3].y, rect->corners[3].z);
        GXPosition3f32(rect->corners[0].x, rect->corners[0].y, rect->corners[0].z);
        GXEnd(); /* port: inline no-op on the console; the port submits the outline here */
        GXBegin(GX_LINES, GX_VTXFMT0, 8);
        GXPosition3f32(rect->corners[0].x, rect->corners[0].y, rect->corners[0].z);
        GXPosition3f32(x0, y0, z);
        GXPosition3f32(rect->corners[1].x, rect->corners[1].y, rect->corners[1].z);
        GXPosition3f32(x1, y0, z);
        GXPosition3f32(rect->corners[2].x, rect->corners[2].y, rect->corners[2].z);
        GXPosition3f32(x1, y1, z);
        GXPosition3f32(rect->corners[3].x, rect->corners[3].y, rect->corners[3].z);
        GXPosition3f32(x0, y1, z);
        GXEnd(); /* port: inline no-op on the console; the port submits the lines here */
    }
}

/* GX state for the textured rectangle: `tex` in map 0, Z test less-or-equal with update, no blending,
 * no fog, no culling, one textured stage as selected by rect->mode; vertices with position and
 * texture coordinate. */
/* @orig main 0x800087F4 */
static void screen_set_tex_rect_state(GXTexObj* tex, const ScreenRect* rect) {
    gxutil_load_tex_obj(tex, GX_TEXMAP0);
    gxutil_set_blend_mode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
    gxutil_set_z_mode(GX_TRUE, GX_LEQUAL, GX_TRUE);
    gxutil_enable_fog(FALSE); /* fog off */
    gxutil_set_cull_mode(GX_CULL_NONE);
    switch (rect->mode) {
    case SCREEN_RECT_MODE_TEXTURE:
        gxutil_set_tev_direct(GX_TEVSTAGE0);
        gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
        gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
        gxutil_set_tev_kalpha_sel(GX_TEVSTAGE0, GX_TEV_KASEL_8_8);
        gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_TEXC, GX_CC_ONE, GX_CC_ZERO);
        gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_KONST);
        gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        gxutil_set_num_tev_stages(1); /* tev stages */
        gxutil_set_num_tex_gens(1); /* texture coordinate generators */
        gxutil_set_num_ind_stages(0); /* indirect stages */
        gxutil_set_num_chans(0); /* colour channels */
        break;
    case SCREEN_RECT_MODE_ALPHA: {
        /* port: the console leaves the alpha of this colour uninitialised (stack contents); the stage
         * takes its alpha from GX_TEV_KASEL_8_8, so the value is never used */
        GXColor red = {0xFF, 0x00, 0x00, 0xFF};

        gxutil_set_tev_direct(GX_TEVSTAGE0);
        gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
        gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
        gxutil_set_tev_kcolor(GX_KCOLOR0, red);
        gxutil_set_tev_kcolor_sel(GX_TEVSTAGE0, GX_TEV_KCSEL_K0);
        gxutil_set_tev_kalpha_sel(GX_TEVSTAGE0, GX_TEV_KASEL_8_8);
        gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_KONST, GX_CC_ZERO, GX_CC_TEXA, GX_CC_ZERO);
        gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_KONST);
        gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        gxutil_set_num_tev_stages(1); /* tev stages */
        gxutil_set_num_tex_gens(1); /* texture coordinate generators */
        gxutil_set_num_ind_stages(0); /* indirect stages */
        gxutil_set_num_chans(0); /* colour channels */
        break;
    }
    default:
        break;
    }
    gxutil_set_vtx_desc_direct((1 << GX_VA_POS) | (1 << GX_VA_TEX0));
}

/* GX state for the frame lines of screen_draw_tex_rect: one-pixel lines in rect->frame_color, Z test
 * less-or-equal with update, no blending, no fog, no culling; vertices with a position only. */
/* @orig main 0x80008A4C */
static void screen_set_rect_frame_state(const ScreenRect* rect) {
    gxutil_set_blend_mode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
    gxutil_set_z_mode(GX_TRUE, GX_LEQUAL, GX_TRUE);
    gxutil_enable_fog(FALSE); /* fog off */
    gxutil_set_line_width(6, GX_TO_ZERO); /* line width 1 pixel (in 1/6 pixel units) */
    gxutil_set_cull_mode(GX_CULL_NONE);
    gxutil_set_tev_direct(GX_TEVSTAGE0);
    gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
    gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
    gxutil_set_tev_kcolor(GX_KCOLOR0, rect->frame_color);
    gxutil_set_tev_kcolor_sel(GX_TEVSTAGE0, GX_TEV_KCSEL_K0);
    gxutil_set_tev_kalpha_sel(GX_TEVSTAGE0, GX_TEV_KASEL_K0_A);
    gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_KONST);
    gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_KONST);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_num_tev_stages(1); /* tev stages */
    gxutil_set_num_tex_gens(1); /* texture coordinate generators */
    gxutil_set_num_ind_stages(0); /* indirect stages */
    gxutil_set_num_chans(0); /* colour channels */
    gxutil_set_vtx_desc_direct(1 << GX_VA_POS);
}
