/* avdisp_mat.h - the material set-up of the AV model renderer of main.dol (0x800749B0-0x800777D4, before
 * avdisp.c): it turns the meshes and textures of a GMA model (dol/avload.h) into GX lighting channels,
 * TEV stages, texture coordinates and blending, and keeps the global material switches the game sets
 * (ambient colour, alpha, light mask, colour multiply / add, custom texture matrices, a material
 * callback, ...). No file name string survives for this file (its own float pool starts at .sdata2
 * 0x801A7480, avdisp.c's at 0x801A74A8); named after its purpose.
 * Declares the TEV state record (AvdispTevState), the material callback's arguments and avdisp_mat.c's functions and
 * switches; used by avdisp.c and the drawing code of main.rel and the menu modules. The GX calls it makes:
 * docs/RENDERER.md. */
/* Subsystem document: docs/game/pilots.md */
#ifndef FZGX_DOL_AVDISP_MAT_H
#define FZGX_DOL_AVDISP_MAT_H
#define UNIT_main_avdisp_mat

#include "game.h"
#include "dol/avload.h"

/* The TEV / texture resources the material set-up of one mesh has used so far (the next free ones). */
typedef struct AvdispTevState {
    /* 0x00 */ GXTevStageID tev_stage;
    /* 0x04 */ GXTexCoordID tex_coord;
    /* 0x08 */ u32 tex_mtx;        /* GX_TEXMTX5 at first (nothing in main.dol reads it); read and raised by
                                      main.rel's bg_lig_ripples_mat_callback (loads its matrix at tex_mtx + 3,
                                      adds 6), phys_shadow_mat_callback (loads at tex_mtx, adds 1) and
                                      tex_anim_mat_callback (at least 3 past each matrix it loads) */
    /* 0x0C */ GXTexMapID tex_map; /* starts at GX_TEXMAP1: GX_TEXMAP0 is kept for the specular ramp */
    /* 0x10 */ GXIndTexStageID ind_stage;
    /* 0x14 */ u32 pt_tex_mtx; /* GX_PTTEXMTX4 (nothing in main.dol reads it) */
    /* 0x18 */ u32 unused_18;  /* 4; not used by the game */
    /* 0x1C */ u32 ind_mtx;    /* GXIndTexMtxID, GX_ITM_0 at first (nothing in main.dol reads it; the material
                                  callbacks of main.rel bg_cas.c and bg_common.c take their indirect matrices
                                  from here and count up) */
    /* 0x20 */ u32 unused_20;  /* 0; not used by the game */
    /* 0x24 */ u32 unused_24;  /* not initialised by the original; not used by the game */
    /* 0x28 */ u32 unused_28;  /* not initialised by the original; not used by the game */
} AvdispTevState;              /* size = 0x2C */

/* What the material callback (avdisp_set_mat_callback) gets for every mesh, after the TEV stages of the
 * mesh have been set up; the callback may add stages (the updated `tev` is used afterwards). */
typedef struct AvdispMatCallbackArgs {
    /* 0x00 */ u32 first_mesh; /* 1 for the first mesh of a model */
    /* 0x04 */ GmaMesh* mesh;
    /* 0x08 */ GmaTexture* textures; /* the model's texture descriptors */
    /* 0x0C */ AvdispTevState tev;
} AvdispMatCallbackArgs; /* size = 0x38 (console) */

typedef void (*AvdispMatCallback)(AvdispMatCallbackArgs* args);

/* g_avdisp_alpha (.bss 0x8019F13C, inside the dtk object s_ambient): opacity factor of the models drawn
 * (multiplies the mesh alpha; 1.0 also lets vertex colours supply the alpha). avdisp.c sets it. */
extern f32 g_avdisp_alpha;

void avdisp_set_custom_tex_mtx(s32 index, const Mtx mtx);
void avdisp_set_blend_factors(s32 src_factor, s32 dst_factor);
void avdisp_reset_blend_factors(void);
AvdispMatCallback avdisp_set_mat_callback(AvdispMatCallback func);
void avdisp_set_post_mult_color(f32 r, f32 g, f32 b, f32 a);
void avdisp_set_post_mult_gxcolor(GXColor color);
void avdisp_set_post_add_color(f32 r, f32 g, f32 b, f32 a);
void avdisp_set_post_add_gxcolor(GXColor color);
void avdisp_set_ambient(f32 r, f32 g, f32 b);
u32 avdisp_set_light_mask(u32 mask);
void avdisp_enable_spec_attn(s32 on);
void avdisp_set_spec_light_dir(const Vec* dir);
void avdisp_set_spec_color_scale(f32 r, f32 g, f32 b);
void avdisp_enable_textures(s32 on);
void avdisp_mat_init(void);
void avdisp_mat_begin_model(GmaModel* model, GmaMesh* mesh);
void avdisp_mat_setup(GmaMesh* mesh, GmaTexture* textures);
void avdisp_load_env_map_mtx(void);

#endif
