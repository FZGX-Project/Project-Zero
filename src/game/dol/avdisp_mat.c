/* avdisp_mat.c - the material set-up of the AV model renderer of main.dol (from 0x800749B0): the global
 * material switches and, per mesh of a GMA model, the GX lighting channels, the TEV stages of its texture
 * layers (ordinary, alpha-only, bump, environment and specular layers), refraction, the colour multiply /
 * add stages and the blending; see avdisp_mat.h. (No file name string survives for this file; named after
 * its purpose.) */
/* Subsystem document: docs/game/pilots.md */
/* clang-format off */
#include "game.h"
#include "dol/avdisp_mat.h"
#include "dol/avload.h"
#include "dol/avsystem.h"
#include "dol/gxutil.h"
#include "dol/mathutil.h"
#include "dol/mathutil_ext.h"
/* clang-format on */

/* The colour stage inputs of one mesh: the colour / alpha the next stage combines with (the lighting
 * channel at first, then the previous stage) and the TEV modes of the texture layer being set up. */
typedef struct AvdispTevInput {
    /* 0x00 */ s32 color_changed; /* color_in differs from the previous mesh's */
    /* 0x04 */ s32 alpha_changed; /* alpha_in differs from the previous mesh's */
    /* 0x08 */ GXTevColorArg color_in;
    /* 0x0C */ GXTevAlphaArg alpha_in;
    /* 0x10 */ s16 color_mode; /* GmaTexture.tev_modes & GMA_TEX_COLOR_MODE_MASK */
    /* 0x12 */ s16 alpha_mode; /* (GmaTexture.tev_modes >> GMA_TEX_ALPHA_MODE_SHIFT) & GMA_TEX_ALPHA_MODE_MASK */
} AvdispTevInput;              /* size = 0x14 */

/* AvdispMatState.chan_mode: the lighting channel set-up last made */
#define AVDISP_CHAN_NONE 0
#define AVDISP_CHAN_UNLIT 1     /* material colour through TEV register 0 */
#define AVDISP_CHAN_UNLIT_VTX 2 /* vertex colours, no lighting */
#define AVDISP_CHAN_LIT 3       /* lit, register colours */
#define AVDISP_CHAN_LIT_VTX 4   /* lit, vertex colours */

/* TEV stage index meaning "no stage" in AvdispMatState.mult_stage / add_stage */
#define AVDISP_NO_STAGE GX_MAX_TEVSTAGE

/* The material state of the model being drawn (what the GP has from the previous mesh). */
typedef struct AvdispMatState {
    /* 0x00 */ u8 first_mesh;       /* 1 from avdisp_mat_begin_model until the first mesh is set up */
    /* 0x01 */ s8 prev_layer_count; /* texture layers of the previous mesh (0 for a colour-only one; -1: none) */
    /* 0x02 */ u8 chan_mode;        /* AVDISP_CHAN_* */
    /* 0x03 */ u8 unk_003[3];       /* set to -1 by avdisp_mat_begin_model and never read */
    /* 0x06 */ u8 pad_06[2];
    /* 0x08 */ s32 mult_stage;         /* TEV stage set up for the colour multiply (AVDISP_NO_STAGE: none) */
    /* 0x0C */ s32 add_stage;          /* TEV stage for the colour add (never updated, see avdisp_mat_setup) */
    /* 0x10 */ GXColor spec_color;     /* specular colour of the model / last mesh (GmaMesh.spec_color) */
    /* 0x14 */ GXTevColorArg color_in; /* AvdispTevInput.color_in of the previous mesh */
    /* 0x18 */ GXTevAlphaArg alpha_in;
    /* 0x1C */ s32 blend_src; /* GXBlendFactor set last */
    /* 0x20 */ s32 blend_dst;
    /* 0x24 */ s32 layer_flags[4]; /* GMA_TEX_TEV_SPECIAL bits of each layer of the last mesh; -1 ends */
    /* 0x34 */ u16 loaded_tex[3];  /* texture index loaded for each layer (0xFFFF: none) */
    /* 0x3A */ u8 pad_3A[2];
    /* 0x3C */ s32 normal_tex_mtx_loaded; /* GX_TEXMTX0 holds the normal matrix of the model */
    /* 0x40 */ s32 env_mtx_loaded;        /* GX_PTTEXMTX0 holds the environment map projection */
    /* 0x44 */ s32 spec_mtx_loaded;       /* GX_PTTEXMTX1/2 hold the specular projections */
    /* 0x48 */ s32 unk_048;               /* cleared with spec_kcolor_loaded and never read */
    /* 0x4C */ s32 spec_kcolor_loaded;    /* constant colour 1 holds the scaled specular colour */
    /* 0x50 */ Vec view_dir;              /* direction from the eye to the model (view space, normalised) */
    /* 0x5C */ u8 pad_5C[4];
} AvdispMatState; /* size = 0x60 */

/* The ambient colour factors (0x8019F130). */
typedef struct AvdispRgb {
    f32 r, g, b;
} AvdispRgb;

/* Size of the GX_TF_I8 16x4 image of the specular ramp and of the GX_TF_RGBA8 64x64 image of the
 * refraction offsets. */
#define AVDISP_SPEC_IMAGE_SIZE 0x40
#define AVDISP_IND_IMAGE_SIZE 0x4000

/* .data: the eye positions of the environment map projections (three separate zero vectors in the
 * original: 0x8015AD10, 0x8015AD1C, 0x8015AD28) */
static Vec s_env_eye_load = {0.0f, 0.0f, 0.0f};
static Vec s_env_eye_stage = {0.0f, 0.0f, 0.0f};
static Vec s_env_eye_stage_alt = {0.0f, 0.0f, 0.0f};

/* .bss 0x8019F040-0x801A3280 (one block in the original, addressed from one base) */
static GXTexObj s_refraction_tex_obj; /* 0x8019F040: never initialised (nothing turns refraction on) */
static Mtx s_custom_tex_mtx0;         /* 0x8019F060: GX_TEXMTX2 (avdisp_set_custom_tex_mtx 0) */
static Mtx s_custom_tex_mtx[3];       /* 0x8019F090: GX_TEXMTX7..9 (avdisp_set_custom_tex_mtx 1..3) */
static s32 s_custom_tex_mtx_on[3];    /* 0x8019F120 */
static AvdispRgb s_ambient;           /* 0x8019F130 */
f32 g_avdisp_alpha;                   /* 0x8019F13C */
static Vec s_default_view_dir;        /* 0x8019F140: (0, 0, -1) */
static Vec s_spec_light_dir;          /* 0x8019F14C: normalised */
static GXTexObj s_ind_tex_obj;        /* 0x8019F158: refraction offsets (s_ind_image) */
static Mtx s_tex_mtx_identity;        /* 0x8019F178: identity with a z translation of 1 */
static _Alignas(32) u8 s_spec_image[AVDISP_SPEC_IMAGE_SIZE]; /* 0x8019F1C0 */
static GXTexObj s_spec_tex_obj;                              /* 0x8019F200: specular ramp (s_spec_image) */
static _Alignas(32) u8 s_ind_image[AVDISP_IND_IMAGE_SIZE];   /* 0x8019F220 */
static AvdispMatState s_mat_state;                           /* 0x801A3220 */

/* .sbss */
static AvdispMatCallback s_mat_callback; /* 0x801A6D40 */
static s32 s_env_map_alt;                /* 0x801A6D44: environment layers use avdisp_mat_env_stage_alt (never set) */
static s32 s_use_model_pos;              /* 0x801A6D48: view direction towards the model (never set) */
static f32 s_refraction_scale;           /* 0x801A6D4C */
static GXColor s_refraction_color;       /* 0x801A6D50 */
static s32 s_refraction_on;              /* 0x801A6D54: never set */
static s32 s_textures_off;               /* 0x801A6D58 */
static s32 s_blend_dst_override;         /* 0x801A6D5C: -1: the mesh's */
static s32 s_blend_src_override;         /* 0x801A6D60: -1: the mesh's */
static GXAttnFn s_light_attn_fn;         /* 0x801A6D64 */
static f32 s_spec_scale_b;               /* 0x801A6D68 */
static f32 s_spec_scale_g;               /* 0x801A6D6C */
static f32 s_spec_scale_r;               /* 0x801A6D70 */
static u32 s_light_mask;                 /* 0x801A6D74 */
static s32 s_custom_tex_mtx0_on;         /* 0x801A6D78 */
static GXColor s_post_add_color;         /* 0x801A6D7C */
static GXColor s_post_mult_color;        /* 0x801A6D80 */
static s32 s_post_add_on;                /* 0x801A6D84 */
static s32 s_post_mult_on;               /* 0x801A6D88 */

/* Sets custom texture matrix `index` (0: GX_TEXMTX2, 1-3: GX_TEXMTX7-9; see GMA_TEX_MTX_SHIFT) used by the
 * models drawn from now on; NULL goes back to the identity. */
/* @orig main 0x800749B0 */
void avdisp_set_custom_tex_mtx(s32 index, const Mtx mtx) {
    if (index == 0) {
        if (mtx != NULL) {
            mathutil_mtx_copy(mtx, s_custom_tex_mtx0);
            s_custom_tex_mtx0_on = 1;
        } else {
            s_custom_tex_mtx0_on = 0;
        }
    } else if (mtx != NULL) {
        mathutil_mtx_copy(mtx, s_custom_tex_mtx[index - 1]);
        s_custom_tex_mtx_on[index - 1] = 1;
    } else {
        s_custom_tex_mtx_on[index - 1] = 0;
    }
}

/* Forces the blend factors of all meshes (GXBlendFactor; -1 keeps the mesh's own). */
/* @orig main 0x80074A60 */
void avdisp_set_blend_factors(s32 src_factor, s32 dst_factor) {
    s_blend_src_override = src_factor;
    s_blend_dst_override = dst_factor;
}

/* Undoes avdisp_set_blend_factors: every mesh uses its own blend factors again (or GX_BL_SRCALPHA /
 * GX_BL_INVSRCALPHA). Called by bg_for_glow_draw and the ghost drawing functions. */
/* @orig main 0x80074A6C */
void avdisp_reset_blend_factors(void) {
    s_blend_src_override = -1;
    s_blend_dst_override = -1;
}

/* Installs the material callback (NULL: none); returns the previous one. */
/* @orig main 0x80074A7C */
AvdispMatCallback avdisp_set_mat_callback(AvdispMatCallback func) {
    AvdispMatCallback old = s_mat_callback;

    s_mat_callback = func;
    return old;
}

/* Sets the colour the final colour is multiplied with (1, 1, 1, 1: off). */
/* @orig main 0x80074A8C */
void avdisp_set_post_mult_color(f32 r, f32 g, f32 b, f32 a) {
    if (1.0f == r && 1.0f == g && 1.0f == b && 1.0f == a) {
        s_post_mult_on = 0;
        s_post_mult_color.r = 0xFF;
        s_post_mult_color.g = 0xFF;
        s_post_mult_color.b = 0xFF;
        s_post_mult_color.a = 0xFF;
    } else {
        s_post_mult_on = 1;
        s_post_mult_color.r = (u8)(s32)(255.0f * r);
        s_post_mult_color.g = (u8)(s32)(255.0f * g);
        s_post_mult_color.b = (u8)(s32)(255.0f * b);
        s_post_mult_color.a = (u8)(s32)(255.0f * a);
    }
}

/* avdisp_set_post_mult_color with a GXColor (white: off). */
/* @orig main 0x80074B40 */
void avdisp_set_post_mult_gxcolor(GXColor color) {
    if (color.r == 0xFF && color.g == 0xFF && color.b == 0xFF && color.a == 0xFF) {
        s_post_mult_on = 0;
        s_post_mult_color.r = 0xFF;
        s_post_mult_color.g = 0xFF;
        s_post_mult_color.b = 0xFF;
        s_post_mult_color.a = 0xFF;
        return;
    }
    s_post_mult_on = 1;
    s_post_mult_color.r = color.r;
    s_post_mult_color.g = color.g;
    s_post_mult_color.b = color.b;
    s_post_mult_color.a = color.a;
}

/* Sets the colour added to the final colour (0, 0, 0, 0: off). */
/* @orig main 0x80074BC4 */
void avdisp_set_post_add_color(f32 r, f32 g, f32 b, f32 a) {
    if (0.0f == r && 0.0f == g && 0.0f == b && 0.0f == a) {
        s_post_add_on = 0;
        s_post_add_color.r = 0;
        s_post_add_color.g = 0;
        s_post_add_color.b = 0;
        s_post_add_color.a = 0;
    } else {
        s_post_add_on = 1;
        s_post_add_color.r = (u8)(s32)(255.0f * r);
        s_post_add_color.g = (u8)(s32)(255.0f * g);
        s_post_add_color.b = (u8)(s32)(255.0f * b);
        s_post_add_color.a = (u8)(s32)(255.0f * a);
    }
}

/* avdisp_set_post_add_color with a GXColor (black, alpha 0: off). */
/* @orig main 0x80074C74 */
void avdisp_set_post_add_gxcolor(GXColor color) {
    if (color.r == 0 && color.g == 0 && color.b == 0 && color.a == 0) {
        s_post_add_on = 0;
        s_post_add_color.r = 0;
        s_post_add_color.g = 0;
        s_post_add_color.b = 0;
        s_post_add_color.a = 0;
        return;
    }
    s_post_add_on = 1;
    s_post_add_color.r = color.r;
    s_post_add_color.g = color.g;
    s_post_add_color.b = color.b;
    s_post_add_color.a = color.a;
}

/* Sets the factors of the ambient colour (multiplied into the meshes' ambient colours). */
/* @orig main 0x80074CF4 */
void avdisp_set_ambient(f32 r, f32 g, f32 b) {
    s_ambient.r = r;
    s_ambient.g = g;
    s_ambient.b = b;
}

/* Sets the lights (GXLightID mask) of the lit meshes; returns the previous mask. */
/* @orig main 0x80074D08 */
u32 avdisp_set_light_mask(u32 mask) {
    u32 old = s_light_mask;

    s_light_mask = mask;
    return old;
}

/* Lit meshes use specular attenuation (`on`) or spot attenuation (the default) for their lights. */
/* @orig main 0x80074D18 */
void avdisp_enable_spec_attn(s32 on) { s_light_attn_fn = (GXAttnFn)(on == 0); }

/* Sets the direction of the light the specular layers reflect (normalised copy). */
/* @orig main 0x80074D28 */
void avdisp_set_spec_light_dir(const Vec* dir) {
    s_spec_light_dir = *dir;
    mathutil_vec_normalize_len(&s_spec_light_dir);
}

/* Sets the factors of the specular colour. */
/* @orig main 0x80074D68 */
void avdisp_set_spec_color_scale(f32 r, f32 g, f32 b) {
    s_spec_scale_r = r;
    s_spec_scale_g = g;
    s_spec_scale_b = b;
}

/* Turns the texture layers of all meshes on or off (off: material colours only). */
/* @orig main 0x80074D78 */
void avdisp_enable_textures(s32 on) { s_textures_off = (on == 0); }

static void avdisp_mat_set_blend(GmaMesh* mesh);
static void avdisp_mat_layer_stage(AvdispTevState* tev, AvdispTevInput* in);
static void avdisp_mat_env_stage(AvdispTevState* tev, AvdispTevInput* in, u8 level, u32 modulate);
static void avdisp_mat_env_stage_alt(AvdispTevState* tev, AvdispTevInput* in, u8 level);
static void avdisp_mat_load_spec_mtx(void);
static void avdisp_mat_spec_stage(AvdispTevState* tev, AvdispTevInput* in);
static s32 avdisp_mat_texture_stages(GmaMesh* mesh, AvdispTevState* tev, GmaTexture* textures, AvdispTevInput* in);
static void avdisp_mat_color_stage(GmaMesh* mesh, AvdispTevState* tev, AvdispTevInput* in);
static void avdisp_mat_set_lit_chans(GmaMesh* mesh);
static void avdisp_mat_set_unlit_chans(GmaMesh* mesh, AvdispTevInput* in);
static void avdisp_mat_set_spec_color(GmaMesh* mesh);
static void avdisp_mat_post_mult_stage(GXTevStageID stage);
static void avdisp_mat_post_add_stage(GXTevStageID stage);

/* Indirect-texture refraction stage of a GMA_MESH_REFRACTION mesh (only while s_refraction_on, which
 * nothing sets): the RGBA8 offset image distorts the (never initialised) refraction texture. */
/* @orig main 0x80074D88 */
static void avdisp_mat_refraction_stage(GmaMesh* mesh, AvdispTevState* tev, AvdispTevInput* in) {
    f32 ind_mtx[2][3];
    f32 strength;
    GXColor kcolor;

    (void)in;
    if (s_refraction_on == 0) {
        return;
    }
    mathutil_mtxA_push();
    GXLoadTexMtxImm(g_mtxa, GX_TEXMTX0, GX_MTX3x4);
    g_mtxa[2][0] = 0.0f;
    g_mtxa[2][1] = 0.0f;
    g_mtxa[2][2] = 0.0f;
    /* port: the original writes the translation column through the locked-cache base (matrix A) */
    g_mtxa[0][3] = 0.0f;
    g_mtxa[1][3] = 0.0f;
    g_mtxa[2][3] = 1.0f;
    GXLoadTexMtxImm(g_mtxa, GX_TEXMTX5, GX_MTX3x4);
    mathutil_mtxA_from_identity();
    g_mtxa[0][0] = 0.5f * -g_gxutil_projection[1];
    g_mtxa[1][1] = 0.5f * g_gxutil_projection[3];
    g_mtxa[0][2] = 0.5f;
    g_mtxa[1][2] = 0.5f;
    GXLoadTexMtxImm(g_mtxa, GX_PTTEXMTX4, GX_MTX3x4);
    mathutil_mtxA_from_identity();
    g_mtxa[0][0] = 0.5f;
    g_mtxa[1][1] = 0.5f;
    g_mtxa[0][2] = 0.5f;
    g_mtxa[1][2] = 0.5f;
    GXLoadTexMtxImm(g_mtxa, GX_PTTEXMTX3, GX_MTX3x4);
    mathutil_mtxA_pop();

    gxutil_load_tex_obj(&s_ind_tex_obj, tev->tex_map);
    gxutil_set_ind_tex_order(tev->ind_stage, tev->tex_coord, tev->tex_map);
    gxutil_set_tex_coord_gen(tev->tex_coord, GX_TG_MTX3x4, GX_TG_NRM, GX_TEXMTX5, GX_FALSE, GX_PTTEXMTX3);
    strength = mesh->refraction * s_refraction_scale;
    ind_mtx[0][0] = 0.0f;
    ind_mtx[0][1] = 0.0f;
    ind_mtx[1][0] = 0.0f;
    ind_mtx[1][2] = 0.0f;
    ind_mtx[1][1] = 0.5f * strength;
    ind_mtx[0][2] = 0.5f * -strength;
    gxutil_set_ind_tex_mtx(GX_ITM_0, ind_mtx, 1);
    gxutil_set_tev_indirect(tev->tev_stage, tev->ind_stage, GX_ITF_8, GX_ITB_STU, GX_ITM_0, GX_ITW_OFF, GX_ITW_OFF,
                            GX_FALSE, GX_FALSE, GX_ITBA_OFF);
    tev->ind_stage++;
    tev->tex_coord++;
    tev->tex_map++;

    gxutil_load_tex_obj(&s_refraction_tex_obj, tev->tex_map);
    gxutil_set_tex_coord_gen(tev->tex_coord, GX_TG_MTX3x4, GX_TG_POS, GX_TEXMTX0, GX_FALSE, GX_PTTEXMTX4);
    kcolor = s_refraction_color;
    gxutil_set_tev_kcolor(GX_KCOLOR1, kcolor);
    gxutil_set_tev_kcolor_sel(tev->tev_stage, GX_TEV_KCSEL_K1);
    gxutil_set_tev_swap_mode(tev->tev_stage, GX_TEV_SWAP0, GX_TEV_SWAP0);
    gxutil_set_tev_order(tev->tev_stage, tev->tex_coord, tev->tex_map, GX_COLOR0A0);
    gxutil_set_tev_color_in(tev->tev_stage, GX_CC_CPREV, GX_CC_TEXC, GX_CC_KONST, GX_CC_ZERO);
    gxutil_set_tev_color_op(tev->tev_stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(tev->tev_stage, GX_CA_APREV, GX_CA_KONST, GX_CA_KONST, GX_CA_ZERO);
    gxutil_set_tev_alpha_op(tev->tev_stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    tev->tev_stage++;
    tev->tex_coord++;
    tev->tex_map++;
}

/* Sets the material and ambient colours of GX_COLOR0A0 for a lit mesh (scaled by the ambient factors and
 * g_avdisp_alpha). */
/* @orig main 0x80075080 */
static void avdisp_mat_set_chan_colors(GmaMesh* mesh) {
    u32 flags = mesh->flags;
    s32 use_mat_color = 0;
    s32 use_amb_color = 0;
    f32 alpha;
    f32 amb_r;
    f32 amb_g;
    f32 amb_b;
    GXColor amb;
    GXColor mat;

    if (flags & GMA_MESH_MAT_COLORS) {
        use_amb_color = 1;
        use_mat_color = 1;
    } else if (flags & GMA_MESH_COLOR_ONLY) {
        use_mat_color = 1;
    }
    alpha = g_avdisp_alpha;
    if (use_amb_color) {
        amb_r = (f32)mesh->amb_color.r;
        amb_g = (f32)mesh->amb_color.g;
        amb_b = (f32)mesh->amb_color.b;
    } else {
        amb_r = 255.0f;
        amb_g = amb_r;
        amb_b = amb_r;
    }
    amb.r = (u8)(s32)(amb_r * s_ambient.r);
    amb.g = (u8)(s32)(amb_g * s_ambient.g);
    amb.b = (u8)(s32)(amb_b * s_ambient.b);
    amb.a = (u8)(s32)(255.0f * alpha);
    gxutil_set_amb_color(amb);

    if (use_mat_color) {
        mat.r = mesh->mat_color.r;
        mat.g = mesh->mat_color.g;
        mat.b = mesh->mat_color.b;
    } else {
        mat.r = 0xFF;
        mat.g = 0xFF;
        mat.b = 0xFF;
    }
    mat.a = (u8)(s32)(alpha * (f32)mesh->alpha);
    gxutil_set_mat_color(mat);
}

/* Resets the material switches and builds the specular ramp and refraction offset textures. */
/* @orig main 0x80075240 */
void avdisp_mat_init(void) {
    GXColor black = {0, 0, 0, 0};
    GXColor white = {0xFF, 0xFF, 0xFF, 0xFF};
    s32 tile_y;
    s32 tile_x;
    s32 row;
    s32 col;

    s_ambient.b = 1.0f;
    s_ambient.g = 1.0f;
    s_ambient.r = 1.0f;
    s_light_mask = GX_LIGHT0;
    s_custom_tex_mtx0_on = 0;
    s_custom_tex_mtx_on[0] = 0;
    s_custom_tex_mtx_on[1] = 0;
    s_custom_tex_mtx_on[2] = 0;
    mathutil_mtxA_from_translate_xyz(0.0f, 0.0f, 1.0f);
    mathutil_mtxA_to_mtx(s_tex_mtx_identity);
    GXLoadTexMtxImm(s_tex_mtx_identity, GX_TEXMTX1, GX_MTX3x4);
    s_blend_src_override = -1;
    s_blend_dst_override = -1;
    s_spec_light_dir.x = 0.0f;
    s_spec_light_dir.y = 1.0f;
    s_spec_light_dir.z = 0.0f;
    mathutil_vec_normalize_len(&s_spec_light_dir);
    s_spec_scale_r = 1.0f;
    s_spec_scale_g = 1.0f;
    s_spec_scale_b = 1.0f;
    s_light_attn_fn = GX_AF_SPOT;
    s_use_model_pos = 0;
    s_default_view_dir.x = 0.0f;
    s_default_view_dir.y = 0.0f;
    s_default_view_dir.z = -1.0f;

    /* specular ramp: GX_TF_I8 16x4, left tile (x 0-7) white, right tile black */
    memset(s_spec_image, 0xFF, 0x20);
    memset(s_spec_image + 0x20, 0, 0x20);
    DCFlushRange(s_spec_image, AVDISP_SPEC_IMAGE_SIZE);
    GXInitTexObj(&s_spec_tex_obj, s_spec_image, 16, 4, GX_TF_I8, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GXInitTexObjLOD(&s_spec_tex_obj, GX_LINEAR, GX_LINEAR, 0.0f, 0.0f, 0.0f, GX_FALSE, GX_FALSE, GX_ANISO_1);

    /* refraction offsets: GX_TF_RGBA8 64x64 (4x4 texel tiles of 64 bytes: alpha/red pairs, then green/blue
     * pairs); alpha and red 0, green 4 * x, blue 4 * y */
    for (tile_y = 0; tile_y < 16; tile_y++) {
        for (tile_x = 0; tile_x < 16; tile_x++) {
            u8* tile = &s_ind_image[(tile_y * 16 + tile_x) * 64];

            for (row = 0; row < 4; row++) {
                for (col = 0; col < 4; col++) {
                    u8* texel = &tile[(row * 4 + col) * 2];

                    texel[0x00] = 0;
                    texel[0x01] = 0;
                    texel[0x20] = (u8)(((tile_x * 4 + col) & 0x3F) << 2);
                    texel[0x21] = (u8)(tile_y * 16 + row * 4);
                }
            }
        }
    }
    DCFlushRange(s_ind_image, AVDISP_IND_IMAGE_SIZE);
    GXInitTexObj(&s_ind_tex_obj, s_ind_image, 64, 64, GX_TF_RGBA8, GX_MIRROR, GX_MIRROR, GX_FALSE);
    GXInitTexObjLOD(&s_ind_tex_obj, GX_LIN_MIP_NEAR, GX_LINEAR, 0.0f, 0.0f, 0.0f, GX_FALSE, GX_FALSE, GX_ANISO_1);

    s_refraction_on = 0;
    s_refraction_color = white;
    s_refraction_scale = 1.0f;
    gxutil_set_blend_mode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
    gxutil_set_tev_swap_mode_table(GX_TEV_SWAP0, GX_CH_RED, GX_CH_GREEN, GX_CH_BLUE, GX_CH_ALPHA);
    gxutil_set_tev_swap_mode_table(GX_TEV_SWAP1, GX_CH_RED, GX_CH_GREEN, GX_CH_BLUE, GX_CH_RED);
    gxutil_set_tev_swap_mode_table(GX_TEV_SWAP2, GX_CH_RED, GX_CH_GREEN, GX_CH_BLUE, GX_CH_GREEN);
    gxutil_set_tev_swap_mode_table(GX_TEV_SWAP3, GX_CH_RED, GX_CH_GREEN, GX_CH_BLUE, GX_CH_BLUE);
    gxutil_set_tev_kcolor(GX_KCOLOR0, black);
    gxutil_set_tev_kcolor(GX_KCOLOR1, black);
    gxutil_set_tev_kcolor(GX_KCOLOR2, black);
    gxutil_set_tev_kcolor(GX_KCOLOR3, black);
    s_mat_callback = NULL;
    s_textures_off = 0;
    s_env_map_alt = 0;
}

/* Starts drawing a model: loads the custom texture matrices, sets the colours and blending of its first
 * mesh (`mesh`: the start of the model's mesh area) and forgets the material state of the previous model. */
/* @orig main 0x800756B0 */
void avdisp_mat_begin_model(GmaModel* model, GmaMesh* mesh) {
    s32 i;

    s_mat_state.first_mesh = 1;
    /* Effective models start at the first mesh after the skin header. */
    if (model->flags & GMA_MODEL_EFFECTIVE) {
        mesh = gma_skin_first_mesh(mesh);
    }
    /* Custom texture matrix 0 (or the identity) into GX_TEXMTX2. */
    if (s_custom_tex_mtx0_on != 0) {
        GXLoadTexMtxImm(s_custom_tex_mtx0, GX_TEXMTX2, GX_MTX3x4);
    } else {
        GXLoadTexMtxImm(s_tex_mtx_identity, GX_TEXMTX2, GX_MTX3x4);
    }
    /* Custom texture matrices 1-3 (or the identity) into GX_TEXMTX7-9. */
    for (i = 0; i < 3; i++) {
        if (s_custom_tex_mtx_on[i] != 0) {
            GXLoadTexMtxImm(s_custom_tex_mtx[i], (u32)(GX_TEXMTX7 + i * 3), GX_MTX3x4);
        } else {
            GXLoadTexMtxImm(s_tex_mtx_identity, (u32)(GX_TEXMTX7 + i * 3), GX_MTX3x4);
        }
    }
    avdisp_mat_set_chan_colors(mesh);

    /* Start the cached material state over (the specular colour is the first mesh's). */
    s_mat_state.spec_color = mesh->spec_color;
    s_mat_state.chan_mode = AVDISP_CHAN_NONE;
    s_mat_state.color_in = GX_CC_ZERO;
    s_mat_state.alpha_in = GX_CA_ZERO;
    s_mat_state.unk_003[0] = 0xFF;
    s_mat_state.unk_003[1] = 0xFF;
    s_mat_state.unk_003[2] = 0xFF;
    s_mat_state.mult_stage = AVDISP_NO_STAGE;
    s_mat_state.add_stage = AVDISP_NO_STAGE;
    /* Apply the post-multiply and post-add k-colours if enabled. */
    if (s_post_mult_on != 0) {
        gxutil_set_tev_kcolor(GX_KCOLOR2, s_post_mult_color);
    }
    if (s_post_add_on != 0) {
        gxutil_set_tev_kcolor(GX_KCOLOR3, s_post_add_color);
    }

    /* Default blend factors, overridden by the mesh flags. */
    s_mat_state.blend_src = GX_BL_SRCALPHA;
    s_mat_state.blend_dst = GX_BL_INVSRCALPHA;
    if (mesh->flags & GMA_MESH_BLEND_SRC) {
        s_mat_state.blend_src = (s32)(mesh->blend & 0xF);
    }
    if (mesh->flags & GMA_MESH_BLEND_DST) {
        s_mat_state.blend_dst = (s32)((mesh->blend >> 4) & 0xF);
    }
    gxutil_set_blend_mode(GX_BM_BLEND, (GXBlendFactor)s_mat_state.blend_src, (GXBlendFactor)s_mat_state.blend_dst,
                          GX_LO_CLEAR);

    /* Forget the previous layer and texture state. */
    s_mat_state.prev_layer_count = -1;
    s_mat_state.layer_flags[0] = -1;
    s_mat_state.layer_flags[1] = -1;
    s_mat_state.layer_flags[2] = -1;
    s_mat_state.layer_flags[3] = -1;
    s_mat_state.loaded_tex[0] = 0xFFFF;
    s_mat_state.loaded_tex[1] = 0xFFFF;
    s_mat_state.loaded_tex[2] = 0xFFFF;
    s_mat_state.normal_tex_mtx_loaded = 0;
    s_mat_state.env_mtx_loaded = 0;
    s_mat_state.spec_mtx_loaded = 0;
    s_mat_state.unk_048 = 0;
    s_mat_state.spec_kcolor_loaded = 0;
    /* View direction: towards the model with s_use_model_pos (never set), else the default; normalised. */
    if (s_use_model_pos != 0) {
        mathutil_mtxA_tf_point(&model->center, &s_mat_state.view_dir);
        s_mat_state.view_dir.z = s_mat_state.view_dir.z - model->radius;
    } else {
        s_mat_state.view_dir = s_default_view_dir;
    }
    mathutil_vec_normalize_len(&s_mat_state.view_dir);
}

/* Sets up the lighting channel, TEV stages, texture coordinates and blending of one mesh. */
/* @orig main 0x80075908 */
void avdisp_mat_setup(GmaMesh* mesh, GmaTexture* textures) {
    /* port: unused_24 / unused_28 are not initialised by the original (zero here) */
    AvdispTevState tev = {
        GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMTX5, GX_TEXMAP1, GX_INDTEXSTAGE0, GX_PTTEXMTX4, 4, 1, 0, 0, 0};
    AvdispTevInput in;

    avdisp_mat_set_spec_color(mesh);
    if (!(mesh->flags & GMA_MESH_UNLIT)) {
        avdisp_mat_set_chan_colors(mesh);
    }
    gxutil_switch_fog((s32)(((mesh->flags >> 2) & 1) ^ 1));

    in.color_in = GX_CC_RASC;
    in.alpha_in = GX_CA_RASA;
    in.color_mode = 0;
    in.alpha_mode = 0;
    in.color_changed = 0;
    in.alpha_changed = 0;
    if (mesh->flags & GMA_MESH_UNLIT) {
        avdisp_mat_set_unlit_chans(mesh, &in);
    } else {
        avdisp_mat_set_lit_chans(mesh);
    }
    if (s_mat_state.color_in != in.color_in) {
        s_mat_state.color_in = in.color_in;
        in.color_changed = 1;
    }
    if (s_mat_state.alpha_in != in.alpha_in) {
        s_mat_state.alpha_in = in.alpha_in;
        in.alpha_changed = 1;
    }

    if ((mesh->flags & GMA_MESH_COLOR_ONLY) || s_textures_off != 0) {
        avdisp_mat_color_stage(mesh, &tev, &in);
    } else {
        gxutil_set_vtx_attr_fmt(GX_VTXFMT0, GX_VA_NRM, GX_NRM_XYZ, GX_F32, 0);
        if (avdisp_mat_texture_stages(mesh, &tev, textures, &in) == 0) {
            avdisp_mat_color_stage(mesh, &tev, &in);
        }
    }
    if (mesh->flags & GMA_MESH_REFRACTION) {
        avdisp_mat_refraction_stage(mesh, &tev, &in);
    }

    if (s_mat_callback != NULL) {
        AvdispMatCallbackArgs args;

        args.first_mesh = s_mat_state.first_mesh;
        args.mesh = mesh;
        args.textures = textures;
        args.tev = tev;
        s_mat_callback(&args);
        tev = args.tev;
    }

    if (s_post_mult_on != 0) {
        if (s_mat_state.mult_stage != (s32)tev.tev_stage) {
            s_mat_state.mult_stage = (s32)tev.tev_stage;
            avdisp_mat_post_mult_stage(tev.tev_stage);
        }
        tev.tev_stage++;
    }
    if (s_post_add_on != 0) {
        if (s_mat_state.add_stage != (s32)tev.tev_stage) {
            /* sic: the original compares add_stage but stores mult_stage, so the stage is set up every time */
            s_mat_state.mult_stage = (s32)tev.tev_stage;
            avdisp_mat_post_add_stage(tev.tev_stage);
        }
        tev.tev_stage++;
    }
    gxutil_set_num_chans(1);
    gxutil_set_num_tev_stages((u8)tev.tev_stage);
    gxutil_set_num_tex_gens((u8)tev.tex_coord);
    gxutil_set_num_ind_stages((u8)tev.ind_stage);
    avdisp_mat_set_blend(mesh);
    s_mat_state.first_mesh = 0;
    if (mesh->flags & GMA_MESH_COLOR_ONLY) {
        s_mat_state.prev_layer_count = 0;
    } else {
        s_mat_state.prev_layer_count = (s8)mesh->tex_count;
    }
}

/* Sets the blend factors of a mesh (the forced ones of avdisp_set_blend_factors, else the mesh's own or
 * GX_BL_SRCALPHA / GX_BL_INVSRCALPHA). */
/* @orig main 0x80075C78 */
static void avdisp_mat_set_blend(GmaMesh* mesh) {
    s32 src = GX_BL_SRCALPHA;
    s32 dst = GX_BL_INVSRCALPHA;

    if (s_blend_src_override == -1) {
        if (mesh->flags & GMA_MESH_BLEND_SRC) {
            src = (s32)(mesh->blend & 0xF);
        }
    } else {
        src = s_blend_src_override;
    }
    if (s_blend_dst_override == -1) {
        if (mesh->flags & GMA_MESH_BLEND_DST) {
            dst = (s32)((mesh->blend >> 4) & 0xF);
        }
    } else {
        dst = s_blend_dst_override;
    }
    if (s_mat_state.blend_src != src || s_mat_state.blend_dst != dst) {
        gxutil_set_blend_mode(GX_BM_BLEND, (GXBlendFactor)src, (GXBlendFactor)dst, GX_LO_CLEAR);
        s_mat_state.blend_src = src;
        s_mat_state.blend_dst = dst;
    }
}

/* An ordinary texture layer: one stage combining the texture with the colour so far by the layer's TEV
 * modes (decal takes a second stage). */
/* @orig main 0x80075D48 */
static void avdisp_mat_layer_stage(AvdispTevState* tev, AvdispTevInput* in) {
    gxutil_set_tev_direct(tev->tev_stage);
    gxutil_set_tev_swap_mode(tev->tev_stage, GX_TEV_SWAP0, GX_TEV_SWAP0);
    gxutil_set_tev_order(tev->tev_stage, tev->tex_coord, tev->tex_map, GX_COLOR0A0);

    switch (in->color_mode) {
        case 0: /* multiply */
            gxutil_set_tev_color_in(tev->tev_stage, GX_CC_ZERO, GX_CC_TEXC, in->color_in, GX_CC_ZERO);
            gxutil_set_tev_color_op(tev->tev_stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
            break;
        case 1: /* add */
            gxutil_set_tev_color_in(tev->tev_stage, GX_CC_ZERO, GX_CC_TEXC, GX_CC_ONE, in->color_in);
            gxutil_set_tev_color_op(tev->tev_stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
            break;
        case 2: /* subtract */
            gxutil_set_tev_color_in(tev->tev_stage, GX_CC_ZERO, GX_CC_TEXC, GX_CC_ONE, in->color_in);
            gxutil_set_tev_color_op(tev->tev_stage, GX_TEV_SUB, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
            break;
        case 3: /* ignore the texture */
            gxutil_set_tev_color_in(tev->tev_stage, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, in->color_in);
            gxutil_set_tev_color_op(tev->tev_stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
            break;
        case 4: /* decal: texture x lighting into register 2, then blended over the colour by the texture alpha */
            gxutil_set_tev_color_in(tev->tev_stage, GX_CC_ZERO, GX_CC_TEXC, GX_CC_RASC, GX_CC_ZERO);
            gxutil_set_tev_color_op(tev->tev_stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVREG2);
            gxutil_set_tev_alpha_in(tev->tev_stage, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, in->alpha_in);
            gxutil_set_tev_alpha_op(tev->tev_stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
            tev->tev_stage++;
            gxutil_set_tev_direct(tev->tev_stage);
            gxutil_set_tev_swap_mode(tev->tev_stage, GX_TEV_SWAP0, GX_TEV_SWAP0);
            gxutil_set_tev_order(tev->tev_stage, tev->tex_coord, tev->tex_map, GX_COLOR_NULL);
            gxutil_set_tev_color_in(tev->tev_stage, in->color_in, GX_CC_C2, GX_CC_TEXA, GX_CC_ZERO);
            gxutil_set_tev_color_op(tev->tev_stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
            break;
    }

    switch (in->alpha_mode) {
        case 0: /* multiply */
            gxutil_set_tev_alpha_in(tev->tev_stage, GX_CA_ZERO, GX_CA_TEXA, in->alpha_in, GX_CA_ZERO);
            gxutil_set_tev_alpha_op(tev->tev_stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
            break;
        case 1: /* add */
            gxutil_set_tev_alpha_in(tev->tev_stage, GX_CA_TEXA, GX_CA_ZERO, GX_CA_ZERO, in->alpha_in);
            gxutil_set_tev_alpha_op(tev->tev_stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
            break;
        case 2: /* subtract */
            gxutil_set_tev_alpha_in(tev->tev_stage, GX_CA_TEXA, GX_CA_ZERO, GX_CA_ZERO, in->alpha_in);
            gxutil_set_tev_alpha_op(tev->tev_stage, GX_TEV_SUB, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
            break;
        case 3: /* keep */
            gxutil_set_tev_alpha_in(tev->tev_stage, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, in->alpha_in);
            gxutil_set_tev_alpha_op(tev->tev_stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
            break;
        case 4: /* the texture's */
            gxutil_set_tev_alpha_in(tev->tev_stage, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_TEXA);
            gxutil_set_tev_alpha_op(tev->tev_stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
            break;
        case 5: /* opaque */
            gxutil_set_tev_kalpha_sel(tev->tev_stage, GX_TEV_KASEL_1);
            gxutil_set_tev_alpha_in(tev->tev_stage, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_KONST);
            gxutil_set_tev_alpha_op(tev->tev_stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
            break;
    }
    tev->tev_stage++;
    tev->tex_coord++;
}

/* Loads matrix A without its translation as GX_TEXMTX0 (normals to view space for the reflection layers;
 * inlined in the original). */
static inline void avdisp_mat_load_normal_tex_mtx(void) {
    mathutil_mtxA_push();
    g_mtxa[0][3] = 0.0f;
    g_mtxa[1][3] = 0.0f;
    g_mtxa[2][3] = 0.0f;
    GXLoadTexMtxImm(g_mtxa, GX_TEXMTX0, GX_MTX3x4);
    mathutil_mtxA_pop();
}

/* Turns the look-at matrix in matrix A into a projection of view-space directions onto texture coordinates
 * (0.5 + 0.5 * x, 0.5 - 0.5 * y; inlined in the original). */
static inline void avdisp_mat_mtxA_to_tex_proj(void) {
    g_mtxa[0][3] = 0.5f;
    g_mtxa[1][0] = g_mtxa[1][0] * -1.0f;
    g_mtxa[1][1] = g_mtxa[1][1] * -1.0f;
    g_mtxa[1][2] = g_mtxa[1][2] * -1.0f;
    g_mtxa[1][3] = 0.5f;
    g_mtxa[2][0] = 0.0f;
    g_mtxa[2][1] = 0.0f;
    g_mtxa[2][2] = 0.0f;
    g_mtxa[2][3] = 1.0f;
    mathutil_mtxA_scale_s(0.5f);
}

/* Loads the environment map projection (looking from `eye` along the view direction) as GX_PTTEXMTX0
 * (inlined in the original). */
static inline void avdisp_mat_load_env_proj_mtx(const Vec* eye) {
    mathutil_mtxA_push();
    mathutil_mtxA_from_lookat(eye, &s_mat_state.view_dir);
    avdisp_mat_mtxA_to_tex_proj();
    GXLoadTexMtxImm(g_mtxa, GX_PTTEXMTX0, GX_MTX3x4);
    mathutil_mtxA_pop();
}

/* Loads the environment map matrices for matrix A (for models the game draws itself). */
/* @orig main 0x80076134 */
void avdisp_load_env_map_mtx(void) {
    avdisp_mat_load_normal_tex_mtx();
    s_mat_state.normal_tex_mtx_loaded = 1;
    avdisp_mat_load_env_proj_mtx(&s_env_eye_load);
}

/* An environment map layer (GMA_TEX_ENV_MAP): the texture is looked up by the view-space normal and added
 * at strength `level` (or multiplied in with `modulate`). */
/* @orig main 0x80076238 */
static void avdisp_mat_env_stage(AvdispTevState* tev, AvdispTevInput* in, u8 level, u32 modulate) {
    GXColor kcolor;

    gxutil_set_tev_direct(tev->tev_stage);
    gxutil_set_tev_swap_mode(tev->tev_stage, GX_TEV_SWAP0, GX_TEV_SWAP0);
    if (s_mat_state.normal_tex_mtx_loaded == 0) {
        avdisp_mat_load_normal_tex_mtx();
        s_mat_state.normal_tex_mtx_loaded = 1;
    }
    if (s_mat_state.env_mtx_loaded == 0) {
        avdisp_mat_load_env_proj_mtx(&s_env_eye_stage);
        s_mat_state.env_mtx_loaded = 1;
    }
    kcolor.r = level;
    kcolor.g = level;
    kcolor.b = level;
    kcolor.a = level;
    gxutil_set_tev_order(tev->tev_stage, tev->tex_coord, tev->tex_map, GX_COLOR0A0);
    gxutil_set_tev_kcolor(GX_KCOLOR0, kcolor);
    gxutil_set_tev_kcolor_sel(tev->tev_stage, GX_TEV_KCSEL_K0);
    gxutil_set_tex_coord_gen(tev->tex_coord, GX_TG_MTX3x4, GX_TG_NRM, GX_TEXMTX0, GX_TRUE, GX_PTTEXMTX0);
    if (modulate != 0) {
        gxutil_set_tev_color_in(tev->tev_stage, GX_CC_ZERO, GX_CC_TEXC, in->color_in, GX_CC_ZERO);
    } else {
        gxutil_set_tev_color_in(tev->tev_stage, GX_CC_ZERO, GX_CC_TEXC, GX_CC_KONST, in->color_in);
    }
    gxutil_set_tev_color_op(tev->tev_stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(tev->tev_stage, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, in->alpha_in);
    gxutil_set_tev_alpha_op(tev->tev_stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    tev->tev_stage++;
    tev->tex_coord++;
}

/* The environment map layer variant of s_env_map_alt (never used): the reflection goes through register 1
 * and is lit by the rasterised colour before it is added. */
/* @orig main 0x800764A0 */
static void avdisp_mat_env_stage_alt(AvdispTevState* tev, AvdispTevInput* in, u8 level) {
    GXColor kcolor;

    gxutil_set_tev_direct(tev->tev_stage);
    gxutil_set_tev_swap_mode(tev->tev_stage, GX_TEV_SWAP0, GX_TEV_SWAP0);
    if (s_mat_state.normal_tex_mtx_loaded == 0) {
        avdisp_mat_load_normal_tex_mtx();
        s_mat_state.normal_tex_mtx_loaded = 1;
    }
    if (s_mat_state.env_mtx_loaded == 0) {
        avdisp_mat_load_env_proj_mtx(&s_env_eye_stage_alt);
        s_mat_state.env_mtx_loaded = 1;
    }
    kcolor.r = level;
    kcolor.g = level;
    kcolor.b = level;
    kcolor.a = level;
    gxutil_set_tev_order(tev->tev_stage, tev->tex_coord, tev->tex_map, GX_COLOR0A0);
    gxutil_set_tev_kcolor(GX_KCOLOR0, kcolor);
    gxutil_set_tev_kcolor_sel(tev->tev_stage, GX_TEV_KCSEL_K0);
    gxutil_set_tex_coord_gen(tev->tex_coord, GX_TG_MTX3x4, GX_TG_NRM, GX_TEXMTX0, GX_TRUE, GX_PTTEXMTX0);
    gxutil_set_tev_color_in(tev->tev_stage, GX_CC_ZERO, GX_CC_TEXC, GX_CC_KONST, GX_CC_ZERO);
    gxutil_set_tev_color_op(tev->tev_stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVREG1);
    gxutil_set_tev_alpha_in(tev->tev_stage, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, in->alpha_in);
    gxutil_set_tev_alpha_op(tev->tev_stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVREG1);
    tev->tev_stage++;
    tev->tex_coord++;

    gxutil_set_tev_direct(tev->tev_stage);
    gxutil_set_tev_swap_mode(tev->tev_stage, GX_TEV_SWAP0, GX_TEV_SWAP0);
    gxutil_set_tev_order(tev->tev_stage, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR_NULL);
    gxutil_set_tev_color_in(tev->tev_stage, GX_CC_ZERO, GX_CC_C1, GX_CC_RASC, in->color_in);
    gxutil_set_tev_color_op(tev->tev_stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(tev->tev_stage, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_A1);
    gxutil_set_tev_alpha_op(tev->tev_stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    tev->tev_stage++;
}

/* Loads the projections of the specular layers: GX_PTTEXMTX1 maps view-space normals around the half
 * vector between the view and light directions, GX_PTTEXMTX2 onto the specular ramp. */
/* @orig main 0x80076790 */
static void avdisp_mat_load_spec_mtx(void) {
    Vec eye = {0.0f, 0.0f, 0.0f};
    Vec view;
    Vec half;
    Vec up;
    Mtx look;

    mathutil_mtxA_push();
    view = s_mat_state.view_dir;
    half = s_spec_light_dir;
    view.x = view.x * -0.9f;
    view.y = view.y * -0.9f;
    view.z = view.z * -0.9f;
    half.x = 0.5f * (view.x + half.x);
    half.y = 0.5f * (view.y + half.y);
    half.z = 0.5f * (view.z + half.z);
    up.x = half.x - view.x;
    up.y = half.y - view.y;
    up.z = half.z - view.z;
    mathutil_mtxA_from_lookat_up(&eye, &up, &half);
    mathutil_mtxA_to_mtx(look);
    avdisp_mat_mtxA_to_tex_proj();
    GXLoadTexMtxImm(g_mtxa, GX_PTTEXMTX1, GX_MTX3x4);

    mathutil_mtxA_from_identity();
    g_mtxa[0][0] = 0.0f;
    g_mtxa[0][2] = 0.5f;
    g_mtxa[0][3] = 0.5f;
    g_mtxa[1][1] = 0.0f;
    g_mtxa[2][2] = 0.0f;
    g_mtxa[2][3] = 1.0f;
    mathutil_mtxA_mult_right(look);
    GXLoadTexMtxImm(g_mtxa, GX_PTTEXMTX2, GX_MTX3x4);
    mathutil_mtxA_pop();
    s_mat_state.spec_mtx_loaded = 1;
}

/* A specular layer (GMA_TEX_SPECULAR): the highlight from the specular ramp, tinted by the specular colour,
 * goes into register 2 and modulates the layer's texture added to the colour so far (two stages). */
/* @orig main 0x8007698C */
static void avdisp_mat_spec_stage(AvdispTevState* tev, AvdispTevInput* in) {
    GXTevStageID stage;

    if (s_mat_state.spec_kcolor_loaded == 0) {
        GXColor kcolor = s_mat_state.spec_color;

        if (kcolor.r == 0 && kcolor.g == 0 && kcolor.b == 0) {
            kcolor.r = 0xFF;
            kcolor.g = 0xFF;
            kcolor.b = 0xFF;
        }
        kcolor.r = (u8)(s32)((f32)kcolor.r * s_spec_scale_r);
        kcolor.g = (u8)(s32)((f32)kcolor.g * s_spec_scale_g);
        kcolor.b = (u8)(s32)((f32)kcolor.b * s_spec_scale_b);
        gxutil_set_tev_kcolor(GX_KCOLOR1, kcolor);
        s_mat_state.spec_kcolor_loaded = 1;
    }
    if (s_mat_state.normal_tex_mtx_loaded == 0) {
        avdisp_mat_load_normal_tex_mtx();
        s_mat_state.normal_tex_mtx_loaded = 1;
    }
    if (s_mat_state.spec_mtx_loaded == 0) {
        gxutil_load_tex_obj(&s_spec_tex_obj, GX_TEXMAP0);
        avdisp_mat_load_spec_mtx();
    }

    stage = tev->tev_stage;
    gxutil_set_tev_direct(stage);
    gxutil_set_tev_swap_mode(stage, GX_TEV_SWAP0, GX_TEV_SWAP0);
    gxutil_set_tev_kcolor_sel(stage, GX_TEV_KCSEL_K1);
    gxutil_set_tex_coord_gen(tev->tex_coord, GX_TG_MTX3x4, GX_TG_NRM, GX_TEXMTX0, GX_TRUE, GX_PTTEXMTX2);
    gxutil_set_tev_order(stage, tev->tex_coord, GX_TEXMAP0, GX_COLOR0A0);
    gxutil_set_tev_color_in(stage, GX_CC_ZERO, GX_CC_TEXC, GX_CC_KONST, GX_CC_ZERO);
    gxutil_set_tev_color_op(stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVREG2);
    gxutil_set_tev_alpha_in(stage, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, in->alpha_in);
    gxutil_set_tev_alpha_op(stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVREG2);

    gxutil_set_tev_direct((GXTevStageID)(stage + 1));
    gxutil_set_tev_swap_mode((GXTevStageID)(stage + 1), GX_TEV_SWAP0, GX_TEV_SWAP0);
    gxutil_set_tev_kcolor_sel((GXTevStageID)(stage + 1), GX_TEV_KCSEL_K1);
    gxutil_set_tex_coord_gen((GXTexCoordID)(tev->tex_coord + 1), GX_TG_MTX3x4, GX_TG_NRM, GX_TEXMTX0, GX_TRUE,
                             GX_PTTEXMTX1);
    gxutil_set_tev_order((GXTevStageID)(stage + 1), (GXTexCoordID)(tev->tex_coord + 1), tev->tex_map, GX_COLOR0A0);
    gxutil_set_tev_color_in((GXTevStageID)(stage + 1), GX_CC_ZERO, GX_CC_TEXC, GX_CC_C2, in->color_in);
    gxutil_set_tev_color_op((GXTevStageID)(stage + 1), GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in((GXTevStageID)(stage + 1), GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, in->alpha_in);
    gxutil_set_tev_alpha_op((GXTevStageID)(stage + 1), GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    tev->tev_stage += 2;
    tev->tex_coord += 2;
}

/* Sets up the texture layers of a mesh (loading the textures that changed); returns the number of layers
 * set up. A layer whose texture has to be loaded but has no texture object ends the set-up (the original
 * retries the same layer until the count runs out). */
/* @orig main 0x80076CD4 */
static s32 avdisp_mat_texture_stages(GmaMesh* mesh, AvdispTevState* tev, GmaTexture* textures, AvdispTevInput* in) {
    s32 layers_left = mesh->tex_count;
    u16* tex_index = mesh->tex_index;
    s32* layer_flags = s_mat_state.layer_flags;
    u16* loaded_tex = s_mat_state.loaded_tex;
    s32 count = 0;
    GXTexGenSrc src = GX_TG_TEX0;

    for (; layers_left > 0; layers_left--) {
        GmaTexture* tex = &textures[*tex_index];
        u32 flags = tex->flags;
        u32 special = flags & GMA_TEX_TEV_SPECIAL;

        /* The layer's special kind (GMA_TEX_TEV_SPECIAL bits; 0 = ordinary) into the material state. */
        *layer_flags = (s32)special;
        /* Load the texture when this layer last had another one, or with GMA_TEX_ALWAYS_LOAD. */
        if (*loaded_tex != *tex_index || (tex->flags & GMA_TEX_ALWAYS_LOAD)) {
            /* No texture object: the same layer is tried again until layers_left runs out (see the header). */
            if (tex->tex_obj == NULL) {
                continue;
            }
            gxutil_load_tex_obj(tex->tex_obj, tev->tex_map);
            *loaded_tex = *tex_index;
        }
        /* Store the colour and alpha combine modes for this layer. */
        in->color_mode = (s16)(tex->tev_modes & GMA_TEX_COLOR_MODE_MASK);
        in->alpha_mode = (s16)((tex->tev_modes >> GMA_TEX_ALPHA_MODE_SHIFT) & GMA_TEX_ALPHA_MODE_MASK);

        /* Ordinary texture layer: set the coordinate generator and stage. */
        if (special == 0) {
            /* Use a texture matrix when the layer has one. */
            if (tex->flags & GMA_TEX_TEX_MTX) {
                u32 mtx = (tex->tev_modes >> GMA_TEX_MTX_SHIFT) & GMA_TEX_MTX_MASK;

                /* Matrix 1-3: GX_TEXMTX7-9, matrix 0: GX_TEXMTX2 (all custom texture matrices). */
                if (mtx != 0) {
                    gxutil_set_tex_coord_gen(tev->tex_coord, GX_TG_MTX2x4, src, GX_TEXMTX6 + mtx * 3, GX_FALSE,
                                             GX_PTIDENTITY);
                } else {
                    gxutil_set_tex_coord_gen(tev->tex_coord, GX_TG_MTX2x4, src, GX_TEXMTX2, GX_FALSE, GX_PTIDENTITY);
                }
            } else {
                gxutil_set_tex_coord_gen(tev->tex_coord, GX_TG_MTX2x4, src, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
            }
            avdisp_mat_layer_stage(tev, in);
        } else if (flags & GMA_TEX_ALPHA_ONLY) {
            /* one channel of the texture as alpha, through swap table 2 (or 1 for red) */
            flags = tex->flags;
            gxutil_set_tev_direct(tev->tev_stage);
            switch (flags & GMA_TEX_ALPHA_CHAN_MASK) {
                case 1u << GMA_TEX_ALPHA_CHAN_SHIFT:
                    gxutil_set_tev_swap_mode_table(GX_TEV_SWAP2, GX_CH_RED, GX_CH_GREEN, GX_CH_BLUE, GX_CH_GREEN);
                    gxutil_set_tev_swap_mode(tev->tev_stage, GX_TEV_SWAP0, GX_TEV_SWAP2);
                    break;
                case 2u << GMA_TEX_ALPHA_CHAN_SHIFT:
                    gxutil_set_tev_swap_mode_table(GX_TEV_SWAP2, GX_CH_RED, GX_CH_GREEN, GX_CH_BLUE, GX_CH_BLUE);
                    gxutil_set_tev_swap_mode(tev->tev_stage, GX_TEV_SWAP0, GX_TEV_SWAP2);
                    break;
                case 3u << GMA_TEX_ALPHA_CHAN_SHIFT:
                    gxutil_set_tev_swap_mode_table(GX_TEV_SWAP2, GX_CH_RED, GX_CH_GREEN, GX_CH_BLUE, GX_CH_ALPHA);
                    gxutil_set_tev_swap_mode(tev->tev_stage, GX_TEV_SWAP0, GX_TEV_SWAP2);
                    break;
                default:
                    gxutil_set_tev_swap_mode(tev->tev_stage, GX_TEV_SWAP0, GX_TEV_SWAP1);
                    break;
            }
            /* GX_TEXMTX2 (custom matrix 0) with GMA_TEX_TEX_MTX. */
            if (flags & GMA_TEX_TEX_MTX) {
                gxutil_set_tex_coord_gen(tev->tex_coord, GX_TG_MTX2x4, src, GX_TEXMTX2, GX_FALSE, GX_PTIDENTITY);
            } else {
                gxutil_set_tex_coord_gen(tev->tex_coord, GX_TG_MTX2x4, src, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
            }
            /* One stage: the colour input passes, alpha = the texture's alpha times the alpha input. */
            gxutil_set_tev_order(tev->tev_stage, tev->tex_coord, tev->tex_map, GX_COLOR0A0);
            gxutil_set_tev_color_in(tev->tev_stage, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, in->color_in);
            gxutil_set_tev_color_op(tev->tev_stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
            gxutil_set_tev_alpha_in(tev->tev_stage, GX_CA_ZERO, GX_CA_TEXA, in->alpha_in, GX_CA_ZERO);
            gxutil_set_tev_alpha_op(tev->tev_stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
            tev->tev_stage++;
            tev->tex_coord++;
        } else if (flags & GMA_TEX_BUMP) {
            /* emboss bump map: the texture, then the texture shifted along the light (GX_TG_BUMP0) subtracted */
            /* bump map needs normal-binormal-tangent vertex data */
            GXTexGenSrc bump_src = (GXTexGenSrc)(GX_TG_TEXCOORD0 + tev->tex_coord);

            /* first stage: texture colour added to the running colour */
            gxutil_set_vtx_attr_fmt(GX_VTXFMT0, GX_VA_NBT, GX_NRM_NBT, GX_F32, 0);
            gxutil_set_tev_direct(tev->tev_stage);
            gxutil_set_tex_coord_gen(tev->tex_coord, GX_TG_MTX2x4, src, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
            gxutil_set_tev_order(tev->tev_stage, tev->tex_coord, tev->tex_map, GX_COLOR0A0);
            gxutil_set_tev_swap_mode(tev->tev_stage, GX_TEV_SWAP0, GX_TEV_SWAP0);
            gxutil_set_tev_color_in(tev->tev_stage, GX_CC_TEXC, GX_CC_ZERO, GX_CC_ZERO, in->color_in);
            gxutil_set_tev_color_op(tev->tev_stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_FALSE, GX_TEVPREV);
            gxutil_set_tev_alpha_in(tev->tev_stage, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, in->alpha_in);
            gxutil_set_tev_alpha_op(tev->tev_stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
            tev->tev_stage++;
            tev->tex_coord++;
            /* second stage: bump-shifted texture subtracted */
            gxutil_set_tev_direct(tev->tev_stage);
            gxutil_set_tex_coord_gen(tev->tex_coord, GX_TG_BUMP0, bump_src, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
            gxutil_set_tev_order(tev->tev_stage, tev->tex_coord, tev->tex_map, GX_COLOR_NULL);
            gxutil_set_tev_swap_mode(tev->tev_stage, GX_TEV_SWAP0, GX_TEV_SWAP0);
            gxutil_set_tev_color_in(tev->tev_stage, GX_CC_TEXC, GX_CC_ZERO, GX_CC_ZERO, GX_CC_CPREV);
            gxutil_set_tev_color_op(tev->tev_stage, GX_TEV_SUB, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
            gxutil_set_tev_alpha_in(tev->tev_stage, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
            gxutil_set_tev_alpha_op(tev->tev_stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
            tev->tev_stage++;
            tev->tex_coord++;
        } else if (flags & GMA_TEX_ENV_MAP) {
            /* environment map layer: strength from the texture (GMA_TEX_ENV_LEVEL) or 0x80 */
            u8 level = (flags & GMA_TEX_ENV_LEVEL) ? tex->env_level : 0x80;

            if (s_env_map_alt != 0) {
                avdisp_mat_env_stage_alt(tev, in, level);
            } else {
                avdisp_mat_env_stage(tev, in, level, flags & GMA_TEX_ENV_MODULATE);
            }
        } else {
            /* otherwise: specular stage */
            avdisp_mat_spec_stage(tev, in);
        }

        /* advance to the next texture layer */
        tex_index++;
        in->color_in = GX_CC_CPREV;
        layer_flags++;
        loaded_tex++;
        count++;
        in->alpha_in = GX_CA_APREV;
        src++;
        tev->tex_map++;
    }
    *layer_flags = -1;
    return count;
}

/* The stage of a mesh without texture layers: the lighting colour (re-set only when the previous mesh had
 * layers or the inputs changed). */
/* @orig main 0x80077240 */
static void avdisp_mat_color_stage(GmaMesh* mesh, AvdispTevState* tev, AvdispTevInput* in) {
    (void)mesh;
    if (s_mat_state.prev_layer_count != 0 || in->color_changed != 0 || in->alpha_changed != 0) {
        gxutil_set_tev_order(tev->tev_stage, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR0A0);
        gxutil_set_tev_color_in(tev->tev_stage, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, in->color_in);
        gxutil_set_tev_color_op(tev->tev_stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        gxutil_set_tev_alpha_in(tev->tev_stage, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, in->alpha_in);
        gxutil_set_tev_alpha_op(tev->tev_stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    } else if (in->color_changed != 0) {
        /* never reached (the test above already covers both flags); kept as in the original */
        if (in->color_changed != 0) {
            gxutil_set_tev_color_in(tev->tev_stage, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, in->color_in);
        }
        if (in->alpha_changed != 0) {
            gxutil_set_tev_alpha_in(tev->tev_stage, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, in->alpha_in);
        }
    }
    s_mat_state.layer_flags[0] = -1;
    tev->tev_stage++;
}

/* Lighting channels of a lit mesh: GX_COLOR0 lit by the light mask, alpha from the material (or the vertex
 * colours at full g_avdisp_alpha). */
/* @orig main 0x80077384 */
static void avdisp_mat_set_lit_chans(GmaMesh* mesh) {
    if (mesh->flags & GMA_MESH_VTX_COLORS) {
        if (s_mat_state.chan_mode != AVDISP_CHAN_LIT_VTX) {
            s_mat_state.chan_mode = AVDISP_CHAN_LIT_VTX;
            gxutil_set_chan_ctrl(GX_ALPHA0, GX_FALSE, GX_SRC_REG, (1.0f == g_avdisp_alpha) ? GX_SRC_VTX : GX_SRC_REG,
                                 GX_LIGHT_NULL, GX_DF_NONE, GX_AF_NONE);
            gxutil_set_chan_ctrl(GX_COLOR0, GX_TRUE, GX_SRC_REG, GX_SRC_VTX, s_light_mask, GX_DF_CLAMP,
                                 s_light_attn_fn);
        }
    } else if (s_mat_state.chan_mode != AVDISP_CHAN_LIT) {
        s_mat_state.chan_mode = AVDISP_CHAN_LIT;
        gxutil_set_chan_ctrl(GX_ALPHA0, GX_FALSE, GX_SRC_REG, GX_SRC_REG, GX_LIGHT_NULL, GX_DF_NONE, GX_AF_NONE);
        gxutil_set_chan_ctrl(GX_COLOR0, GX_TRUE, GX_SRC_REG, GX_SRC_REG, s_light_mask, GX_DF_CLAMP, s_light_attn_fn);
    }
}

/* Lighting of an unlit mesh: the vertex colours, or the material colour through TEV register 0 (which then
 * becomes the stage input). */
/* @orig main 0x80077488 */
static void avdisp_mat_set_unlit_chans(GmaMesh* mesh, AvdispTevInput* in) {
    u32 flags = mesh->flags;
    GXColor color;

    if (flags & GMA_MESH_VTX_COLORS) {
        if (s_mat_state.chan_mode != AVDISP_CHAN_UNLIT_VTX) {
            s_mat_state.chan_mode = AVDISP_CHAN_UNLIT_VTX;
            if (1.0f == g_avdisp_alpha) {
                gxutil_set_chan_ctrl(GX_COLOR0A0, GX_FALSE, GX_SRC_VTX, GX_SRC_VTX, GX_LIGHT_NULL, GX_DF_NONE,
                                     GX_AF_NONE);
            } else {
                gxutil_set_chan_ctrl(GX_ALPHA0, GX_FALSE, GX_SRC_REG, GX_SRC_REG, GX_LIGHT_NULL, GX_DF_NONE,
                                     GX_AF_NONE);
                gxutil_set_chan_ctrl(GX_COLOR0, GX_FALSE, GX_SRC_VTX, GX_SRC_VTX, GX_LIGHT_NULL, GX_DF_NONE,
                                     GX_AF_NONE);
            }
        }
        return;
    }
    s_mat_state.chan_mode = AVDISP_CHAN_UNLIT;
    if ((flags & (GMA_MESH_MAT_COLORS | GMA_MESH_COLOR_ONLY)) == 0) {
        color.r = 0xFF;
        color.g = 0xFF;
        color.b = 0xFF;
    } else {
        color = mesh->mat_color;
    }
    color.a = (u8)(s32)((f32)mesh->alpha * g_avdisp_alpha);
    GXSetTevColor(GX_TEVREG0, color);
    in->color_in = GX_CC_C0;
    in->alpha_in = GX_CA_A0;
}

/* Takes the specular colour of a mesh (the specular stages re-load their constant colour when it changes). */
/* @orig main 0x800775EC */
static void avdisp_mat_set_spec_color(GmaMesh* mesh) {
    if (s_mat_state.spec_color.r == mesh->spec_color.r && s_mat_state.spec_color.g == mesh->spec_color.g &&
        s_mat_state.spec_color.b == mesh->spec_color.b) {
        return;
    }
    s_mat_state.unk_048 = 0;
    s_mat_state.spec_kcolor_loaded = 0;
    s_mat_state.spec_color.r = mesh->spec_color.r;
    s_mat_state.spec_color.g = mesh->spec_color.g;
    s_mat_state.spec_color.b = mesh->spec_color.b;
}

/* The colour multiply stage: the colour so far times constant colour 2 (avdisp_set_post_mult_color). */
/* @orig main 0x80077654 */
static void avdisp_mat_post_mult_stage(GXTevStageID stage) {
    gxutil_set_tev_kcolor_sel(stage, GX_TEV_KCSEL_K2);
    gxutil_set_tev_kalpha_sel(stage, GX_TEV_KASEL_K2_A);
    gxutil_set_tev_direct(stage);
    gxutil_set_tev_order(stage, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR_NULL);
    gxutil_set_tev_color_in(stage, GX_CC_ZERO, GX_CC_CPREV, GX_CC_KONST, GX_CC_ZERO);
    gxutil_set_tev_color_op(stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(stage, GX_CA_ZERO, GX_CA_APREV, GX_CA_KONST, GX_CA_ZERO);
    gxutil_set_tev_alpha_op(stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
}

/* The colour add stage: the colour so far plus constant colour 3 (avdisp_set_post_add_color). */
/* @orig main 0x80077714 */
static void avdisp_mat_post_add_stage(GXTevStageID stage) {
    gxutil_set_tev_kcolor_sel(stage, GX_TEV_KCSEL_K3);
    gxutil_set_tev_kalpha_sel(stage, GX_TEV_KASEL_K3_A);
    gxutil_set_tev_direct(stage);
    gxutil_set_tev_order(stage, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR_NULL);
    gxutil_set_tev_color_in(stage, GX_CC_CPREV, GX_CC_ZERO, GX_CC_ZERO, GX_CC_KONST);
    gxutil_set_tev_color_op(stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(stage, GX_CA_APREV, GX_CA_ZERO, GX_CA_ZERO, GX_CA_KONST);
    gxutil_set_tev_alpha_op(stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
}
