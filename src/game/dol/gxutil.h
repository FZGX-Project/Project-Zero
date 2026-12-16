/* gxutil.h - the GX state cache of main.dol (wrappers around GX calls that skip redundant state
 * changes; main.dol 0x80071D30-0x800749B0): fog, projection, channel colours, vertex formats and
 * descriptors, display lists and the locked-cache GX state cache. The drawing code of main.dol and
 * main.rel sets much of its GX state through these wrappers.
 * Declares the cache records (GxCache*) and the wrappers; used by most drawing code of main.dol, main.rel and the menu
 * modules. The GX API underneath: docs/RENDERER.md. */
/* Subsystem document: docs/game/support.md */
#ifndef FZGX_DOL_GXUTIL_H
#define FZGX_DOL_GXUTIL_H

#include "game.h"

typedef struct GxStateCache GxStateCache;

/* The GX state cache (g_gx_state_cache, in the locked cache): the GX state the wrappers below last
 * set, so that they can skip redundant changes. gxutil_init_state_cache / gxutil_invalidate_state_cache
 * fill it with 0xFF bytes, which no real state matches (enum fields then hold -1, GXBool fields 0xFF),
 * so the next call of every wrapper reaches the GP. The layout (all fields 1, 2 or 4 bytes) is the
 * console one, natively too. */

/* GXSetTevColorOp / GXSetTevAlphaOp arguments of one TEV stage */
typedef struct GxCacheTevOp {
    /* 0x00 */ GXTevOp op;
    /* 0x04 */ GXTevBias bias;
    /* 0x08 */ GXTevScale scale;
    /* 0x0C */ GXBool clamp;
    /* 0x0D */ u8 pad_0D[3];
    /* 0x10 */ GXTevRegID out_reg;
} GxCacheTevOp; /* size = 0x14 */

/* GXSetTevOrder arguments of one TEV stage, with the size of the texture loaded into `map` then
 * (GXSetTevOrder derives the texture coordinate scale from it) */
typedef struct GxCacheTevOrder {
    /* 0x00 */ GXTexCoordID coord;
    /* 0x04 */ GXTexMapID map; /* GX_TEXMAP_NULL for every map >= GX_MAX_TEXMAP */
    /* 0x08 */ GXChannelID color;
    /* 0x0C */ u16 tex_width; /* 0 without a texture map */
    /* 0x0E */ u16 tex_height;
} GxCacheTevOrder; /* size = 0x10 */

/* A texture map (GXLoadTexObj, gxutil_load_tex_obj) */
typedef struct GxCacheTexMap {
    /* 0x00 */ u8 unused_00[0x20]; /* not used by the game (the size of a console GXTexObj) */
    /* 0x20 */ u16 width;       /* of the texture last loaded into the map */
    /* 0x22 */ u16 height;
} GxCacheTexMap; /* size = 0x24 */

/* GXSetIndTexOrder arguments of one indirect stage, with the texture size as in GxCacheTevOrder */
typedef struct GxCacheIndTexOrder {
    /* 0x00 */ GXTexCoordID coord;
    /* 0x04 */ GXTexMapID map;
    /* 0x08 */ u16 tex_width;
    /* 0x0A */ u16 tex_height;
} GxCacheIndTexOrder; /* size = 0xC */

/* GXSetIndTexMtx arguments of one indirect matrix (GX_ITM_0..2; the S and T variants share them) */
typedef struct GxCacheIndTexMtx {
    /* 0x00 */ f32 offset[2][3];
    /* 0x18 */ s8 scale_exp;
    /* 0x19 */ u8 pad_19[3];
} GxCacheIndTexMtx; /* size = 0x1C */

/* GXSetTevIndirect arguments of one TEV stage */
typedef struct GxCacheTevIndirect {
    /* 0x00 */ GXIndTexStageID ind_stage;
    /* 0x04 */ GXIndTexFormat format;
    /* 0x08 */ GXIndTexBiasSel bias_sel;
    /* 0x0C */ GXIndTexMtxID matrix_sel;
    /* 0x10 */ GXIndTexWrap wrap_s;
    /* 0x14 */ GXIndTexWrap wrap_t;
    /* 0x18 */ GXBool add_prev;
    /* 0x19 */ GXBool utc_lod;
    /* 0x1A */ u8 pad_1A[2];
    /* 0x1C */ GXIndTexAlphaSel alpha_sel;
} GxCacheTevIndirect; /* size = 0x20 */

/* GXSetTexCoordGen2 arguments of one texture coordinate (main.dol 0x800745A4) */
typedef struct GxCacheTexCoordGen {
    /* 0x00 */ GXTexGenType func;
    /* 0x04 */ GXTexGenSrc src_param;
    /* 0x08 */ u32 mtx;
    /* 0x0C */ GXBool normalize;
    /* 0x0D */ u8 pad_0D[3];
    /* 0x10 */ u32 pt_texmtx;
    /* 0x14 */ u8 unused_14[0xC]; /* not used by the game */
} GxCacheTexCoordGen; /* size = 0x20 */

/* GXSetChanCtrl arguments of one channel (main.dol 0x800747D0) */
typedef struct GxCacheChanCtrl {
    /* 0x00 */ GXBool enable;
    /* 0x01 */ u8 pad_01[3];
    /* 0x04 */ GXColorSrc amb_src;
    /* 0x08 */ GXColorSrc mat_src;
    /* 0x0C */ u32 light_mask;
    /* 0x10 */ GXDiffuseFn diff_fn;
    /* 0x14 */ GXAttnFn attn_fn;
} GxCacheChanCtrl; /* size = 0x18 */

struct GxStateCache {
    /* 0x000 */ GXBool z_compare_enable; /* GXSetZMode (main.dol 0x80074918) */
    /* 0x001 */ u8 pad_001[3];
    /* 0x004 */ GXCompare z_func;
    /* 0x008 */ GXBool z_update_enable;
    /* 0x009 */ u8 line_width; /* GXSetLineWidth (main.dol 0x800746A8) */
    /* 0x00A */ u8 pad_00A[2];
    /* 0x00C */ GXTexOffset line_tex_offsets;
    /* 0x010 */ u8 point_size; /* GXSetPointSize (main.dol 0x80074718) */
    /* 0x011 */ u8 pad_011[3];
    /* 0x014 */ GXTexOffset point_tex_offsets;
    /* 0x018 */ GXCullMode cull_mode;
    /* 0x01C */ GXBlendMode blend_type;
    /* 0x020 */ GXBlendFactor blend_src;
    /* 0x024 */ GXBlendFactor blend_dst;
    /* 0x028 */ GXLogicOp blend_op;
    /* 0x02C */ GXTevColorChan swap_table[GX_MAX_TEVSWAP][4]; /* red, green, blue, alpha */
    /* 0x06C */ GXTevSwapSel swap_mode[GX_MAX_TEVSTAGE][2];    /* ras_sel, tex_sel */
    /* 0x0EC */ GXBool color_update;
    /* 0x0ED */ GXBool alpha_update;
    /* 0x0EE */ GXBool z_comp_loc;
    /* 0x0EF */ u8 pad_0EF;
    /* 0x0F0 */ GXTevColorArg tev_color_in[GX_MAX_TEVSTAGE][4]; /* a, b, c, d */
    /* 0x1F0 */ GXTevAlphaArg tev_alpha_in[GX_MAX_TEVSTAGE][4];
    /* 0x2F0 */ GxCacheTevOp tev_color_op[GX_MAX_TEVSTAGE];
    /* 0x430 */ GxCacheTevOp tev_alpha_op[GX_MAX_TEVSTAGE];
    /* 0x570 */ GxCacheTevOrder tev_order[GX_MAX_TEVSTAGE];
    /* 0x670 */ GXTevKColorSel kcolor_sel[GX_MAX_TEVSTAGE];
    /* 0x6B0 */ GXTevKAlphaSel kalpha_sel[GX_MAX_TEVSTAGE];
    /* 0x6F0 */ u8 num_tev_stages;
    /* 0x6F1 */ u8 pad_6F1[3];
    /* 0x6F4 */ s32 kcolor_invalid[GX_MAX_KCOLOR]; /* nonzero: kcolor[i] is not what the GP has */
    /* 0x704 */ GXColor kcolor[GX_MAX_KCOLOR];
    /* 0x714 */ u8 unused_714[0xC]; /* not used by the game */
    /* 0x720 */ GxCacheTexMap tex_map[GX_MAX_TEXMAP];
    /* 0x840 */ u8 num_ind_stages;
    /* 0x841 */ u8 pad_841[3];
    /* 0x844 */ GxCacheIndTexOrder ind_tex_order[GX_MAX_INDTEXSTAGE];
    /* 0x874 */ GXIndTexScale ind_tex_coord_scale[GX_MAX_INDTEXSTAGE][2]; /* scale_s, scale_t */
    /* 0x894 */ GxCacheIndTexMtx ind_tex_mtx[3];
    /* 0x8E8 */ GxCacheTevIndirect tev_indirect[GX_MAX_TEVSTAGE];
    /* 0xAE8 */ u32 scissor[4]; /* left, top, wd, ht */
    /* 0xAF8 */ u8 unused_AF8[4];     /* not used by the game */
    /* 0xAFC */ u16 disp_copy_src[4]; /* left, top, wd, ht */
    /* 0xB04 */ u16 disp_copy_dst[2]; /* wd, ht */
    /* 0xB08 */ u16 tex_copy_src[4];  /* left, top, wd, ht */
    /* 0xB10 */ u16 tex_copy_dst[2];  /* wd, ht */
    /* 0xB14 */ GXTexFmt tex_copy_fmt;
    /* 0xB18 */ GXBool tex_copy_mipmap;
    /* 0xB19 */ u8 pad_B19[7];
    /* 0xB20 */ GXColor copy_clear_color; /* GXSetCopyClear (main.dol 0x800744F8) */
    /* 0xB24 */ u32 copy_clear_z;
    /* 0xB28 */ GxCacheTexCoordGen tex_coord_gen[GX_MAX_TEXCOORD];
    /* 0xC28 */ u8 num_tex_gens; /* GXSetNumTexGens (main.dol 0x80074660) */
    /* 0xC29 */ u8 unused_C29[5]; /* not used by the game */
    /* 0xC2E */ u8 num_chans;    /* GXSetNumChans (main.dol 0x80074788) */
    /* 0xC2F */ u8 pad_C2F;
    /* 0xC30 */ GxCacheChanCtrl chan_ctrl[4]; /* by GXChannelID: GX_COLOR0, GX_COLOR1, GX_ALPHA0, GX_ALPHA1 */
    /* 0xC90 */ u8 unused_C90[0x10];          /* not used by the game */
};                                            /* size = 0xCA0 */

/* Bytes avsystem.c (main.dol 0x80070158) reserves for the GX state cache in the locked cache (0xCA0, the
 * console size, natively too). */
#define GX_STATE_CACHE_SIZE sizeof(GxStateCache)

/* g_gx_state_cache (.sbss): the GX state cache; avsystem.c (av_init_locked_cache) points
 * it into the locked cache right after the AV frame buffer block. The variable is defined in
 * avsystem.c (do not define it again here). */
extern GxStateCache* g_gx_state_cache;

/* GxUtilState.flags: the fog is on (gxutil_set_fog / gxutil_enable_fog) */
#define GXUTIL_FLAG_FOG 0x1u

/* The fog, projection and channel colour state of gxutil (main.dol .bss 0x8019E250). The fog
 * register values are the game's own copies of what it wrote to the GP (fog_reg3: BP register 0xF1 =
 * fog C parameter, projection bit 20 and fog type bits 21-23; fog_color_reg: BP register 0xF2). */
typedef struct GxUtilState {
    /* 0x00 */ u8 unk_000[4];      /* cleared by gxutil_init and never read */
    /* 0x04 */ f32 proj_near;      /* near plane of the projection set by gxutil_set_perspective /
                                      gxutil_set_projectionv */
    /* 0x08 */ f32 proj_far;       /* far plane of that projection */
    /* 0x0C */ GXFogType fog_type; /* the fog type of gxutil_set_fog */
    /* 0x10 */ f32 fog_startz;
    /* 0x14 */ f32 fog_endz;
    /* 0x18 */ f32 fog_farz;  /* proj_far when the fog was set */
    /* 0x1C */ f32 fog_nearz; /* proj_near when the fog was set */
    /* 0x20 */ GXColor fog_color;
    /* 0x24 */ u32 fog_reg3;
    /* 0x28 */ u32 fog_color_reg;
    /* 0x2C */ u32 flags;         /* GXUTIL_FLAG_* */
    /* 0x30 */ GXColor mat_color; /* material colour of GX_COLOR0A0 (main.dol 0x800725DC) */
    /* 0x34 */ GXColor amb_color; /* ambient colour of GX_COLOR0A0 (main.dol 0x80072614) */
    /* 0x38 */ u8 unk_038[16][8]; /* 16 entries; gxutil_init sets bytes 0-5 of each to 0xFF; never read */
} GxUtilState;                    /* size = 0xB8 */

/* g_gxutil_state (.bss 0x8019E250) */
extern GxUtilState g_gxutil_state;

/* g_gxutil_vtx_attr_fmt_cache (.bss 0x8019E308): the vertex attribute formats last set per vertex
 * format (main.dol 0x8007264C / 0x800726C0); gxutil_init fills it with 0xFF bytes (nothing cached). */
extern GXVtxAttrFmtList g_gxutil_vtx_attr_fmt_cache[GX_MAX_VTXFMT][GX_VA_MAX_ATTR];

/* g_gxutil_projection (.bss 0x8019F008): the projection in use in GXSetProjectionv form ([0]: the
 * GXProjectionType as a float, [1..6]: the matrix elements). */
extern f32 g_gxutil_projection[7];

/* g_gxutil_vtx_desc (.sbss 0x801A6D28): the attributes (bit n = GXAttr n) last given GX_DIRECT
 * descriptors by main.dol 0x8007245C; 0: nothing cached. */
extern u32 g_gxutil_vtx_desc;

void gxutil_init(void);
void gxutil_set_fog(GXFogType type, f32 startz, f32 endz);
void gxutil_set_fog_color(GXColor color);
void gxutil_enable_fog(s32 on);
void gxutil_switch_fog(s32 on);
void gxutil_set_perspective(f32 fovy, f32 aspect, f32 near_z, f32 far_z);
void gxutil_set_projectionv(const f32* v);
void gxutil_push_projection(void);
void gxutil_pop_projection(void);
void gxutil_begin_display_list(void* list, u32 size);
u32 gxutil_end_display_list(void);
void gxutil_reset_vtx_desc_cache(void);
u32 gxutil_get_vtx_size(u32 attrs, s32 compressed);
void gxutil_set_vtx_desc_direct(u32 attrs);
void gxutil_nop(void);
void gxutil_load_pos_nrm_mtx(const Mtx m, u32 slot);
void gxutil_load_mtxa(void);
void gxutil_set_mat_color(GXColor color);
void gxutil_set_amb_color(GXColor color);
void gxutil_set_vtx_attr_fmt(GXVtxFmt fmt, GXAttr attr, GXCompCnt cnt, GXCompType type, u8 frac);
void gxutil_set_vtx_attr_fmtv(GXVtxFmt fmt, const GXVtxAttrFmtList* list);
s32 gxutil_init_state_cache(void);
void gxutil_invalidate_state_cache(void);
void gxutil_set_cull_mode(GXCullMode mode);
void gxutil_set_blend_mode(GXBlendMode type, GXBlendFactor src_factor, GXBlendFactor dst_factor, GXLogicOp op);
void gxutil_set_tev_swap_mode_table(GXTevSwapSel table, GXTevColorChan red, GXTevColorChan green, GXTevColorChan blue,
                                    GXTevColorChan alpha);
void gxutil_force_tev_swap_mode_table(GXTevSwapSel table, GXTevColorChan red, GXTevColorChan green,
                                      GXTevColorChan blue, GXTevColorChan alpha);
void gxutil_set_tev_swap_mode(GXTevStageID stage, GXTevSwapSel ras_sel, GXTevSwapSel tex_sel);
void gxutil_set_color_update(GXBool update_enable);
void gxutil_set_alpha_update(GXBool update_enable);
void gxutil_set_z_comp_loc(GXBool before_tex);
void gxutil_set_tev_color_in(GXTevStageID stage, GXTevColorArg a, GXTevColorArg b, GXTevColorArg c, GXTevColorArg d);
void gxutil_set_tev_alpha_in(GXTevStageID stage, GXTevAlphaArg a, GXTevAlphaArg b, GXTevAlphaArg c, GXTevAlphaArg d);
void gxutil_set_tev_color_op(GXTevStageID stage, GXTevOp op, GXTevBias bias, GXTevScale scale, GXBool clamp,
                             GXTevRegID out_reg);
void gxutil_set_tev_alpha_op(GXTevStageID stage, GXTevOp op, GXTevBias bias, GXTevScale scale, GXBool clamp,
                             GXTevRegID out_reg);
void gxutil_set_tev_op(GXTevStageID stage, GXTevMode mode);
void gxutil_set_tev_order(GXTevStageID stage, GXTexCoordID coord, GXTexMapID map, GXChannelID color);
void gxutil_set_tev_kcolor_sel(GXTevStageID stage, GXTevKColorSel sel);
void gxutil_set_tev_kalpha_sel(GXTevStageID stage, GXTevKAlphaSel sel);
void gxutil_set_num_tev_stages(u8 num_stages);
void gxutil_set_tev_kcolor(GXTevKColorID id, GXColor color);
void gxutil_load_tex_obj(GXTexObj* obj, GXTexMapID map);
void gxutil_set_projection(Mtx44 m, GXProjectionType type);
void gxutil_set_num_ind_stages(u8 num_stages);
void gxutil_set_ind_tex_order(GXIndTexStageID ind_stage, GXTexCoordID tex_coord, GXTexMapID tex_map);
void gxutil_set_ind_tex_coord_scale(GXIndTexStageID ind_stage, GXIndTexScale scale_s, GXIndTexScale scale_t);
void gxutil_set_ind_tex_mtx(GXIndTexMtxID mtx_id, const f32 offset[2][3], s8 scale_exp);
void gxutil_set_tev_indirect(GXTevStageID tev_stage, GXIndTexStageID ind_stage, GXIndTexFormat format,
                             GXIndTexBiasSel bias_sel, GXIndTexMtxID matrix_sel, GXIndTexWrap wrap_s,
                             GXIndTexWrap wrap_t, GXBool add_prev, GXBool utc_lod, GXIndTexAlphaSel alpha_sel);
void gxutil_set_tev_direct(GXTevStageID tev_stage);
void gxutil_set_tev_ind_warp(GXTevStageID tev_stage, GXIndTexStageID ind_stage, GXBool signed_offsets,
                             GXBool replace_mode, GXIndTexMtxID matrix_sel);
void gxutil_set_tev_ind_tile(GXTevStageID tev_stage, GXIndTexStageID ind_stage, u16 tilesize_s, u16 tilesize_t,
                             u16 tilespacing_s, u16 tilespacing_t, GXIndTexFormat format, GXIndTexMtxID matrix_sel,
                             GXIndTexBiasSel bias_sel, GXIndTexAlphaSel alpha_sel);
void gxutil_set_scissor(u32 left, u32 top, u32 wd, u32 ht);
void gxutil_set_disp_copy_src(u16 left, u16 top, u16 wd, u16 ht);
void gxutil_set_tex_copy_src(u16 left, u16 top, u16 wd, u16 ht);
void gxutil_set_disp_copy_dst(u16 wd, u16 ht);
void gxutil_set_tex_copy_dst(u16 wd, u16 ht, GXTexFmt fmt, GXBool mipmap);
void gxutil_set_copy_clear(GXColor color, u32 z);
void gxutil_set_tex_coord_gen(GXTexCoordID dst_coord, GXTexGenType func, GXTexGenSrc src_param, u32 mtx,
                              GXBool normalize, u32 pt_texmtx);
void gxutil_set_num_tex_gens(u8 num_tex_gens);
void gxutil_set_line_width(u8 width, GXTexOffset tex_offsets);
void gxutil_set_point_size(u8 size, GXTexOffset tex_offsets);
void gxutil_set_num_chans(u8 num_chans);
void gxutil_set_chan_ctrl(GXChannelID chan, GXBool enable, GXColorSrc amb_src, GXColorSrc mat_src, u32 light_mask,
                          GXDiffuseFn diff_fn, GXAttnFn attn_fn);
void gxutil_set_z_mode(GXBool compare_enable, GXCompare func, GXBool update_enable);

#endif
