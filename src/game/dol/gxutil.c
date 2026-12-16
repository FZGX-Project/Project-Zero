/* gxutil.c - the GX state cache of main.dol (from 0x80071D30): wrappers around GX calls that skip
 * redundant state changes - fog, projection, channel colours, vertex formats and descriptors, display
 * lists; see gxutil.h. (No file name string survives for this file; named after its purpose.) */
/* Subsystem document: docs/game/support.md */
/* clang-format off */
#include "game.h"
#include "dol/gxutil.h"
#include "dol/mathutil.h"
#include "dol/lcmem.h"
/* clang-format on */

/* The BP register numbers in bits 24-31 of the fog register values. */
#define GXUTIL_BP_FOG3 0xF1u
#define GXUTIL_BP_FOG_COLOR 0xF2u

/* Fog type field (bits 21-23) and projection bit (bit 20) of the fog register 0xF1. */
#define GXUTIL_FOG3_TYPE_SHIFT 21
#define GXUTIL_FOG3_TYPE_MASK 0x00E00000u
#define GXUTIL_FOG3_ORTHO 0x00100000u

/* The vertex attribute bytes of gxutil_get_vtx_size per GXAttr (PNMTXIDX .. TEX7) with float
 * components (main.dol .data 0x8015AC68) and with the 16-bit components of GX_VTXFMT1 (0x8015ACBC). */
static const u32 s_vtx_attr_size_f32[21] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 12, 12, 4, 4, 8, 8, 8, 8, 8, 8, 8, 8};
static const u32 s_vtx_attr_size_s16[21] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 6, 6, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4};

/* .bss */
GxUtilState g_gxutil_state;                                                  /* 0x8019E250 */
GXVtxAttrFmtList g_gxutil_vtx_attr_fmt_cache[GX_MAX_VTXFMT][GX_VA_MAX_ATTR]; /* 0x8019E308 */
f32 g_gxutil_projection[7];                                                  /* 0x8019F008 */
static f32 s_saved_projection[7]; /* 0x8019F024: gxutil_push_projection / gxutil_pop_projection */

/* .sbss */
u32 g_gxutil_vtx_desc;    /* 0x801A6D28 */
static u8 (*s_gxutil_unk_038_ptr)[8]; /* 0x801A6D2C: points at g_gxutil_state.unk_038 (never read) */

/* port: the fog the GP has, as GXSetFog arguments (see gxutil_port_write_fog_reg). */
static GXFogType s_port_fog_type;
static GXColor s_port_fog_color;

/* port: the console writes the fog register value `reg` (BP 0xF1: fog type and C parameter, 0xF2:
 * colour) into the GX FIFO itself. Natively the register is decoded and GXSetFog is called again with
 * the fog the GP then has: the parameters of the last gxutil_set_fog (the A, B and C the registers
 * hold; C is computed the same way here and in GXSetFog) with the type or colour of `reg`. If the game
 * changed the fog with GXSetFog directly in between (boot_draw_logo does at boot), A and B differ from
 * the console's until the next gxutil_set_fog. */
static void gxutil_port_write_fog_reg(u32 reg) {
    if ((reg >> 24) == GXUTIL_BP_FOG_COLOR) {
        s_port_fog_color.r = (u8)(reg >> 16);
        s_port_fog_color.g = (u8)(reg >> 8);
        s_port_fog_color.b = (u8)reg;
    } else {
        s_port_fog_type = (GXFogType)(((reg & GXUTIL_FOG3_ORTHO) ? 8 : 0) |
                                      ((reg & GXUTIL_FOG3_TYPE_MASK) >> GXUTIL_FOG3_TYPE_SHIFT));
    }
    GXSetFog(s_port_fog_type, g_gxutil_state.fog_startz, g_gxutil_state.fog_endz, g_gxutil_state.fog_nearz,
             g_gxutil_state.fog_farz, s_port_fog_color);
}

/* Resets the cached state and sets the defaults: perspective 60 degrees 4:3 0.01-2000, fog off,
 * white material and ambient colours. Called by av_init_gx. */
/* @orig main 0x80071D30 */
void gxutil_init(void) {
    GxUtilState* s = &g_gxutil_state;
    GXColor black = {0x00, 0x00, 0x00, 0x00}; /* main.dol 0x801A7920 */
    GXColor white = {0xFF, 0xFF, 0xFF, 0xFF}; /* main.dol 0x801A7448 */
    s32 i;

    s->flags = 0;
    s->unk_000[0] = 0;
    s->unk_000[1] = 0;
    s->unk_000[2] = 0;
    s->unk_000[3] = 0;
    s_gxutil_unk_038_ptr = s->unk_038;
    for (i = 0; i < 16; i++) {
        s->unk_038[i][0] = 0xFF;
        s->unk_038[i][1] = 0xFF;
        s->unk_038[i][2] = 0xFF;
        s->unk_038[i][3] = 0xFF;
        s->unk_038[i][4] = 0xFF;
        s->unk_038[i][5] = 0xFF;
    }
    (void)s_gxutil_unk_038_ptr; /* port: never read by the game; silences -Wunused-but-set-global */
    lcmem_fill(g_gxutil_vtx_attr_fmt_cache, 0xFF, sizeof(g_gxutil_vtx_attr_fmt_cache));
    s->fog_color = black;
    s->mat_color = black;
    s->amb_color = black;
    gxutil_set_perspective(60.0f, 1.3333334f, 0.01f, 2000.0f);
    gxutil_set_fog(GX_FOG_PERSP_EXP, 0.0f, 0.0f);
    gxutil_enable_fog(FALSE);
    gxutil_set_mat_color(white);
    gxutil_set_amb_color(white);
}

/* Sets the fog (type, start and end depth) for the projection in use, unless nothing changed; type
 * GX_FOG_NONE switches the fog off (keeping the parameters). Also turns the fog on. */
/* @orig main 0x80071ED4 */
void gxutil_set_fog(GXFogType type, f32 startz, f32 endz) {
    GxUtilState* s = &g_gxutil_state;
    f32 nearz = s->proj_near;
    f32 farz = s->proj_far;
    union {
        f32 f;
        u32 u;
    } c;
    u32 reg;

    if (endz == s->fog_endz && startz == s->fog_startz && farz == s->fog_farz && nearz == s->fog_nearz &&
        type == s->fog_type) {
        return;
    }
    if (type == GX_FOG_NONE) {
        gxutil_enable_fog(FALSE);
        return;
    }
    s->fog_type = type;
    s->fog_startz = startz;
    s->fog_endz = endz;
    s->fog_farz = farz;
    s->fog_nearz = nearz;
    s->flags |= GXUTIL_FLAG_FOG;
    GXSetFog(type, startz, endz, nearz, farz, s->fog_color);
    s_port_fog_type = type;          /* port: see gxutil_port_write_fog_reg */
    s_port_fog_color = s->fog_color; /* port */
    /* the game's copy of register 0xF1: C = start / (end - start) as the GP's float format, perspective;
     * the type field keeps its old value */
    if (startz == endz) {
        c.f = 0.0f;
    } else {
        c.f = startz / (endz - startz);
    }
    reg = s->fog_reg3;
    reg = (reg & ~0x7FFu) | ((c.u >> 12) & 0x7FF);
    reg = (reg & ~0x7F800u) | (((c.u >> 23) & 0xFF) << 11);
    reg = (reg & ~0x80000u) | ((c.u >> 31) << 19);
    reg &= ~GXUTIL_FOG3_ORTHO;
    reg = (reg & 0xFFFFFF) | (GXUTIL_BP_FOG3 << 24);
    s->fog_reg3 = reg;
}

/* Sets the fog colour unless it is the same. */
/* @orig main 0x80072014 */
void gxutil_set_fog_color(GXColor color) {
    GxUtilState* s = &g_gxutil_state;
    u32 reg;

    if (s->fog_color.r == color.r && s->fog_color.g == color.g && s->fog_color.b == color.b) {
        return;
    }
    s->fog_color.b = color.b;
    s->fog_color.r = color.r;
    s->fog_color.g = color.g;
    reg = (GXUTIL_BP_FOG_COLOR << 24) | ((u32)color.r << 16) | ((u32)color.g << 8) | color.b;
    s->fog_color_reg = reg;
    gxutil_port_write_fog_reg(reg); /* port: the console writes the BP register */
}

/* Turns the fog of the last gxutil_set_fog on or off. */
/* @orig main 0x800720B0 */
void gxutil_enable_fog(s32 on) {
    GxUtilState* s = &g_gxutil_state;
    u32 reg;

    if (on) {
        if (s->flags & GXUTIL_FLAG_FOG) {
            return;
        }
        s->flags |= GXUTIL_FLAG_FOG;
        if (((s->fog_reg3 >> GXUTIL_FOG3_TYPE_SHIFT) & 7) == (u32)s->fog_type) {
            return;
        }
        reg = (s->fog_reg3 & ~GXUTIL_FOG3_TYPE_MASK) | ((u32)s->fog_type << GXUTIL_FOG3_TYPE_SHIFT);
        s->fog_reg3 = reg;
        gxutil_port_write_fog_reg(reg); /* port: the console writes the BP register */
    } else {
        if (!(s->flags & GXUTIL_FLAG_FOG)) {
            return;
        }
        s->flags &= ~GXUTIL_FLAG_FOG;
        if (((s->fog_reg3 >> GXUTIL_FOG3_TYPE_SHIFT) & 7) == 0) {
            return;
        }
        reg = s->fog_reg3 & ~GXUTIL_FOG3_TYPE_MASK;
        s->fog_reg3 = reg;
        gxutil_port_write_fog_reg(reg); /* port: the console writes the BP register */
    }
}

/* While the fog is on, switches it off for the following draws or back on (the fog stays "on" for
 * gxutil_enable_fog). */
/* @orig main 0x80072168 */
void gxutil_switch_fog(s32 on) {
    GxUtilState* s = &g_gxutil_state;
    u32 reg;

    if (!(s->flags & GXUTIL_FLAG_FOG)) {
        return;
    }
    if (on) {
        if (((s->fog_reg3 >> GXUTIL_FOG3_TYPE_SHIFT) & 7) == (u32)s->fog_type) {
            return;
        }
        reg = (s->fog_reg3 & ~GXUTIL_FOG3_TYPE_MASK) | ((u32)s->fog_type << GXUTIL_FOG3_TYPE_SHIFT);
        s->fog_reg3 = reg;
        gxutil_port_write_fog_reg(reg); /* port: the console writes the BP register */
    } else {
        if (((s->fog_reg3 >> GXUTIL_FOG3_TYPE_SHIFT) & 7) == 0) {
            return;
        }
        reg = s->fog_reg3 & ~GXUTIL_FOG3_TYPE_MASK;
        s->fog_reg3 = reg;
        gxutil_port_write_fog_reg(reg); /* port: the console writes the BP register */
    }
}

/* Sets a perspective projection (fovy in degrees, aspect = width / height). */
/* @orig main 0x800721FC */
void gxutil_set_perspective(f32 fovy, f32 aspect, f32 near_z, f32 far_z) {
    Mtx44 m;

    g_gxutil_state.proj_near = near_z;
    g_gxutil_state.proj_far = far_z;
    C_MTXPerspective(m, fovy, aspect, near_z, far_z);
    g_gxutil_projection[0] = 0.0f; /* GX_PERSPECTIVE */
    g_gxutil_projection[1] = m[0][0];
    g_gxutil_projection[2] = m[0][2];
    g_gxutil_projection[3] = m[1][1];
    g_gxutil_projection[4] = m[1][2];
    g_gxutil_projection[5] = m[2][2];
    g_gxutil_projection[6] = m[2][3];
    GXSetProjectionv(g_gxutil_projection);
}

/* Sets the projection `v` (GXSetProjectionv form) and takes its near and far planes from it. */
/* @orig main 0x80072270 */
void gxutil_set_projectionv(const f32* v) {
    if (0.0f == v[0]) {
        /* perspective: p22 = -n / (f - n), p23 = -f n / (f - n) */
        g_gxutil_state.proj_near = fabsf(v[6] / (v[5] - 1.0f));
    } else {
        /* orthographic: p22 = -1 / (f - n), p23 = -f / (f - n) */
        g_gxutil_state.proj_near = fabsf((1.0f + v[6]) / v[5]);
    }
    g_gxutil_state.proj_far = v[6] / v[5];
    g_gxutil_projection[0] = v[0];
    g_gxutil_projection[1] = v[1];
    g_gxutil_projection[2] = v[2];
    g_gxutil_projection[3] = v[3];
    g_gxutil_projection[4] = v[4];
    g_gxutil_projection[5] = v[5];
    g_gxutil_projection[6] = v[6];
    GXSetProjectionv(g_gxutil_projection);
}

/* Saves the projection in use (one level). */
/* @orig main 0x80072344 */
void gxutil_push_projection(void) { memcpy(s_saved_projection, g_gxutil_projection, sizeof(s_saved_projection)); }

/* Restores the projection saved by gxutil_push_projection (not its near and far planes). */
/* @orig main 0x80072378 */
void gxutil_pop_projection(void) {
    memcpy(g_gxutil_projection, s_saved_projection, sizeof(g_gxutil_projection));
    GXSetProjectionv(g_gxutil_projection);
}

/* GXBeginDisplayList: `size` bytes at `list`. avdisp records a model's mesh display lists with it
 * (GMA_MODEL_DL_RECORD). */
/* @orig main 0x800723B8 */
void gxutil_begin_display_list(void* list, u32 size) { GXBeginDisplayList(list, size); }

/* GXEndDisplayList: ends the list and returns its size in bytes (0 if it did not fit); avdisp keeps it
 * as the mesh's recorded list size. */
/* @orig main 0x800723D8 */
u32 gxutil_end_display_list(void) { return GXEndDisplayList(); }

/* Forgets the cached vertex descriptors (the next main.dol 0x8007245C sets them again). */
/* @orig main 0x800723F8 */
void gxutil_reset_vtx_desc_cache(void) { g_gxutil_vtx_desc = 0; }

/* Bytes of a vertex with the attributes `attrs` (bit n = GXAttr n; only PNMTXIDX .. TEX3 are counted)
 * in the float format (GX_VTXFMT0) or, with `compressed`, the 16-bit one (GX_VTXFMT1). */
/* @orig main 0x80072404 */
u32 gxutil_get_vtx_size(u32 attrs, s32 compressed) {
    u32 size = 0;
    s32 i;

    for (i = 0; i < 17; i++) {
        if (attrs & 1) {
            if (compressed) {
                size += s_vtx_attr_size_s16[i];
            } else {
                size += s_vtx_attr_size_f32[i];
            }
        }
        attrs >>= 1;
    }
    return size;
}

/* Gives the attributes `attrs` (bit n = GXAttr n) GX_DIRECT descriptors and clears all others, unless
 * they are the ones set last. */
/* @orig main 0x8007245C */
void gxutil_set_vtx_desc_direct(u32 attrs) {
    u32 i;

    if (attrs == g_gxutil_vtx_desc) {
        return;
    }
    GXClearVtxDesc();
    g_gxutil_vtx_desc = attrs;
    for (i = 0; i < GX_VA_MAX_ATTR; i++) {
        if (attrs & 1) {
            GXSetVtxDesc((GXAttr)i, GX_DIRECT);
        }
        attrs >>= 1;
    }
}

/* Does nothing (compiled out on the console); the font, particle and shadow code call it after setting
 * up their GX state. */
/* @orig main 0x800724C8 */
void gxutil_nop(void) {}

/* Loads `m` as position matrix and its 3x3 part as normal matrix GX_PNMTX0 + 3 * slot. */
/* @orig main 0x800724CC */
void gxutil_load_pos_nrm_mtx(const Mtx m, u32 slot) {
    /* port: the console writes the two XF loads into the FIFO itself (position matrix at XF address
     * 12 * slot, the normal matrix rows m[i][0..2] at 0x400 + 9 * slot) */
    GXLoadPosMtxImm(m, GX_PNMTX0 + slot * 3);
    GXLoadNrmMtxImm(m, GX_PNMTX0 + slot * 3);
}

/* Loads matrix A (the mathutil current matrix) as position and normal matrix GX_PNMTX0. */
/* @orig main 0x80072558 */
void gxutil_load_mtxa(void) {
    /* port: the console reads matrix A at 0xE0000000 (the locked cache) and writes the XF loads into
     * the FIFO itself */
    GXLoadPosMtxImm(mathutil_scratch()->mtxa, GX_PNMTX0);
    GXLoadNrmMtxImm(mathutil_scratch()->mtxa, GX_PNMTX0);
}

/* Sets the material colour of GX_COLOR0A0 unless it is the same. */
/* @orig main 0x800725DC */
void gxutil_set_mat_color(GXColor color) {
    GxUtilState* s = &g_gxutil_state;

    if (s->mat_color.r == color.r && s->mat_color.g == color.g && s->mat_color.b == color.b &&
        s->mat_color.a == color.a) {
        return;
    }
    s->mat_color = color;
    GXSetChanMatColor(GX_COLOR0A0, color); /* port: the console writes XF register 0x100C itself */
}

/* Sets the ambient colour of GX_COLOR0A0 unless it is the same. */
/* @orig main 0x80072614 */
void gxutil_set_amb_color(GXColor color) {
    GxUtilState* s = &g_gxutil_state;

    if (s->amb_color.r == color.r && s->amb_color.g == color.g && s->amb_color.b == color.b &&
        s->amb_color.a == color.a) {
        return;
    }
    s->amb_color = color;
    GXSetChanAmbColor(GX_COLOR0A0, color); /* port: the console writes XF register 0x100A itself */
}

/* GXSetVtxAttrFmt unless the same attribute format was set last for `fmt`. Only one entry per vertex
 * format is used (g_gxutil_vtx_attr_fmt_cache[fmt][0], whatever the attribute): as on the console. */
/* @orig main 0x8007264C */
void gxutil_set_vtx_attr_fmt(GXVtxFmt fmt, GXAttr attr, GXCompCnt cnt, GXCompType type, u8 frac) {
    GXVtxAttrFmtList* cached = &g_gxutil_vtx_attr_fmt_cache[fmt][0];

    if (cached->attr == attr && cached->cnt == cnt && cached->type == type && cached->frac == frac) {
        return;
    }
    cached->attr = attr;
    cached->cnt = cnt;
    cached->type = type;
    cached->frac = frac;
    GXSetVtxAttrFmt(fmt, attr, cnt, type, frac);
}

/* gxutil_set_vtx_attr_fmt for each entry of `list` (up to an attribute >= GX_VA_MAX_ATTR, normally
 * GX_VA_NULL). */
/* @orig main 0x800726C0 */
void gxutil_set_vtx_attr_fmtv(GXVtxFmt fmt, const GXVtxAttrFmtList* list) {
    GXVtxAttrFmtList* cached = &g_gxutil_vtx_attr_fmt_cache[fmt][0];

    for (; (s32)list->attr < GX_VA_MAX_ATTR; list++) {
        GXAttr attr = list->attr;
        u8 frac = list->frac;
        GXCompType type = list->type;
        GXCompCnt cnt = list->cnt;

        if (cached->attr == attr && cached->cnt == cnt && cached->type == type && cached->frac == frac) {
            continue;
        }
        cached->attr = attr;
        cached->cnt = cnt;
        cached->type = type;
        cached->frac = frac;
        GXSetVtxAttrFmt(fmt, attr, cnt, type, frac);
    }
}

/* Forgets the whole GX state cache (the next call of every wrapper reaches the GP) and sets the four
 * TEV swap tables: SWAP0 = RGBA, SWAP1 = RGBR, SWAP2 = RGBG, SWAP3 = RGBB. Returns TRUE. */
/* @orig main 0x80072778 */
s32 gxutil_init_state_cache(void) {
    memset(g_gx_state_cache, 0xFF, sizeof(GxStateCache));
    gxutil_force_tev_swap_mode_table(GX_TEV_SWAP0, GX_CH_RED, GX_CH_GREEN, GX_CH_BLUE, GX_CH_ALPHA);
    gxutil_force_tev_swap_mode_table(GX_TEV_SWAP1, GX_CH_RED, GX_CH_GREEN, GX_CH_BLUE, GX_CH_RED);
    gxutil_force_tev_swap_mode_table(GX_TEV_SWAP2, GX_CH_RED, GX_CH_GREEN, GX_CH_BLUE, GX_CH_GREEN);
    gxutil_force_tev_swap_mode_table(GX_TEV_SWAP3, GX_CH_RED, GX_CH_GREEN, GX_CH_BLUE, GX_CH_BLUE);
    return TRUE;
}

/* Forgets the whole GX state cache (after code that changed the GX state directly) and sets the TEV
 * swap tables SWAP0 = RGBA and SWAP1 = RGBR. */
/* @orig main 0x80072808 */
void gxutil_invalidate_state_cache(void) {
    memset(g_gx_state_cache, 0xFF, sizeof(GxStateCache));
    gxutil_force_tev_swap_mode_table(GX_TEV_SWAP0, GX_CH_RED, GX_CH_GREEN, GX_CH_BLUE, GX_CH_ALPHA);
    gxutil_force_tev_swap_mode_table(GX_TEV_SWAP1, GX_CH_RED, GX_CH_GREEN, GX_CH_BLUE, GX_CH_RED);
}

/* GXSetCullMode unless it is the mode set last. */
/* @orig main 0x80072864 */
void gxutil_set_cull_mode(GXCullMode mode) {
    if (mode == g_gx_state_cache->cull_mode) {
        return;
    }
    GXSetCullMode(mode);
    g_gx_state_cache->cull_mode = mode;
}

/* GXSetBlendMode unless nothing that matters changed: for GX_BM_LOGIC only the mode and the logic
 * operation are compared, otherwise the mode and the two factors (as on the console). */
/* @orig main 0x800728A8 */
void gxutil_set_blend_mode(GXBlendMode type, GXBlendFactor src_factor, GXBlendFactor dst_factor, GXLogicOp op) {
    if (type == GX_BM_LOGIC) {
        if (g_gx_state_cache->blend_type == GX_BM_LOGIC && g_gx_state_cache->blend_op == op) {
            return;
        }
        GXSetBlendMode(GX_BM_LOGIC, src_factor, dst_factor, op);
        g_gx_state_cache->blend_type = GX_BM_LOGIC;
        g_gx_state_cache->blend_src = src_factor;
        g_gx_state_cache->blend_dst = dst_factor;
        g_gx_state_cache->blend_op = op;
        return;
    }
    if (g_gx_state_cache->blend_type == type && g_gx_state_cache->blend_src == src_factor &&
        g_gx_state_cache->blend_dst == dst_factor) {
        return;
    }
    GXSetBlendMode(type, src_factor, dst_factor, op);
    g_gx_state_cache->blend_type = type;
    g_gx_state_cache->blend_src = src_factor;
    g_gx_state_cache->blend_dst = dst_factor;
    g_gx_state_cache->blend_op = op;
}

/* GXSetTevSwapModeTable unless `table` already has these channels (gxutil_force_tev_swap_mode_table
 * sets it without the check). */
/* @orig main 0x800729B0 */
void gxutil_set_tev_swap_mode_table(GXTevSwapSel table, GXTevColorChan red, GXTevColorChan green, GXTevColorChan blue,
                                    GXTevColorChan alpha) {
    GXTevColorChan* cached = g_gx_state_cache->swap_table[table];

    if (cached[0] == red && cached[1] == green && cached[2] == blue && cached[3] == alpha) {
        return;
    }
    GXSetTevSwapModeTable(table, red, green, blue, alpha);
    cached[0] = red;
    cached[1] = green;
    cached[2] = blue;
    cached[3] = alpha;
}

/* GXSetTevSwapModeTable without looking at the cache (records it). */
/* @orig main 0x80072A50 */
void gxutil_force_tev_swap_mode_table(GXTevSwapSel table, GXTevColorChan red, GXTevColorChan green,
                                      GXTevColorChan blue, GXTevColorChan alpha) {
    GXTevColorChan* cached = g_gx_state_cache->swap_table[table];

    GXSetTevSwapModeTable(table, red, green, blue, alpha);
    cached[0] = red;
    cached[1] = green;
    cached[2] = blue;
    cached[3] = alpha;
}

/* GXSetTevSwapMode unless `stage` already uses these rasterized-colour and texture swap tables. */
/* @orig main 0x80072AB0 */
void gxutil_set_tev_swap_mode(GXTevStageID stage, GXTevSwapSel ras_sel, GXTevSwapSel tex_sel) {
    GXTevSwapSel* cached = g_gx_state_cache->swap_mode[stage];

    if (cached[0] == ras_sel && cached[1] == tex_sel) {
        return;
    }
    GXSetTevSwapMode(stage, ras_sel, tex_sel);
    cached[0] = ras_sel;
    cached[1] = tex_sel;
}

/* GXSetColorUpdate unless it is the value set last. */
/* @orig main 0x80072B28 */
void gxutil_set_color_update(GXBool update_enable) {
    u8 cached = g_gx_state_cache->color_update;

    if (cached != 0xFF && cached == update_enable) {
        return;
    }
    GXSetColorUpdate(update_enable);
    g_gx_state_cache->color_update = update_enable;
}

/* GXSetAlphaUpdate unless it is the value set last. */
/* @orig main 0x80072B7C */
void gxutil_set_alpha_update(GXBool update_enable) {
    u8 cached = g_gx_state_cache->alpha_update;

    if (cached != 0xFF && cached == update_enable) {
        return;
    }
    GXSetAlphaUpdate(update_enable);
    g_gx_state_cache->alpha_update = update_enable;
}

/* GXSetZCompLoc (GX_TRUE: depth test before texturing) unless it is the value set last. */
/* @orig main 0x80072BD0 */
void gxutil_set_z_comp_loc(GXBool before_tex) {
    u8 cached = g_gx_state_cache->z_comp_loc;

    if (cached != 0xFF && cached == before_tex) {
        return;
    }
    GXSetZCompLoc(before_tex);
    g_gx_state_cache->z_comp_loc = before_tex;
}

/* GXSetTevColorIn unless `stage` already has these four colour inputs. */
/* @orig main 0x80072C24 */
void gxutil_set_tev_color_in(GXTevStageID stage, GXTevColorArg a, GXTevColorArg b, GXTevColorArg c, GXTevColorArg d) {
    GXTevColorArg* cached = g_gx_state_cache->tev_color_in[stage];

    if (cached[0] == a && cached[1] == b && cached[2] == c && cached[3] == d) {
        return;
    }
    GXSetTevColorIn(stage, a, b, c, d);
    cached[0] = a;
    cached[1] = b;
    cached[2] = c;
    cached[3] = d;
}

/* GXSetTevAlphaIn unless `stage` already has these four alpha inputs. */
/* @orig main 0x80072CC4 */
void gxutil_set_tev_alpha_in(GXTevStageID stage, GXTevAlphaArg a, GXTevAlphaArg b, GXTevAlphaArg c, GXTevAlphaArg d) {
    GXTevAlphaArg* cached = g_gx_state_cache->tev_alpha_in[stage];

    if (cached[0] == a && cached[1] == b && cached[2] == c && cached[3] == d) {
        return;
    }
    GXSetTevAlphaIn(stage, a, b, c, d);
    cached[0] = a;
    cached[1] = b;
    cached[2] = c;
    cached[3] = d;
}

/* GXSetTevColorOp unless `stage` already has this colour operation, bias, scale, clamp and output. */
/* @orig main 0x80072D64 */
void gxutil_set_tev_color_op(GXTevStageID stage, GXTevOp op, GXTevBias bias, GXTevScale scale, GXBool clamp,
                             GXTevRegID out_reg) {
    GxCacheTevOp* cached = &g_gx_state_cache->tev_color_op[stage];

    if (cached->out_reg == out_reg && cached->scale == scale && cached->clamp == clamp && cached->op == op &&
        cached->bias == bias) {
        return;
    }
    GXSetTevColorOp(stage, op, bias, scale, clamp, out_reg);
    cached->op = op;
    cached->bias = bias;
    cached->scale = scale;
    cached->clamp = clamp;
    cached->out_reg = out_reg;
}

/* GXSetTevAlphaOp unless `stage` already has this alpha operation, bias, scale, clamp and output. */
/* @orig main 0x80072E20 */
void gxutil_set_tev_alpha_op(GXTevStageID stage, GXTevOp op, GXTevBias bias, GXTevScale scale, GXBool clamp,
                             GXTevRegID out_reg) {
    GxCacheTevOp* cached = &g_gx_state_cache->tev_alpha_op[stage];

    if (cached->out_reg == out_reg && cached->scale == scale && cached->clamp == clamp && cached->op == op &&
        cached->bias == bias) {
        return;
    }
    GXSetTevAlphaOp(stage, op, bias, scale, clamp, out_reg);
    cached->op = op;
    cached->bias = bias;
    cached->scale = scale;
    cached->clamp = clamp;
    cached->out_reg = out_reg;
}

/* The game's GXSetTevOp through the cache. The inputs follow the SDK except GX_BLEND, which the game
 * builds as (C, 0, TEXC, TEXC) = C * (1 - TEXC) + TEXC (the SDK: (C, 1, TEXC, 0)). Stage 0 takes the
 * rasterized colour, the others the previous stage. The operation is always ADD, scale 1, clamp, to
 * GX_TEVPREV (also for an unknown mode, which sets no inputs). */
/* @orig main 0x80072EDC */
void gxutil_set_tev_op(GXTevStageID stage, GXTevMode mode) {
    GXTevColorArg carg;
    GXTevAlphaArg aarg;

    if (stage == GX_TEVSTAGE0) {
        carg = GX_CC_RASC;
        aarg = GX_CA_RASA;
    } else {
        carg = GX_CC_CPREV;
        aarg = GX_CA_APREV;
    }
    switch (mode) {
    case GX_DECAL:
        gxutil_set_tev_color_in(stage, carg, GX_CC_TEXC, GX_CC_TEXA, GX_CC_ZERO);
        gxutil_set_tev_alpha_in(stage, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, aarg);
        break;
    case GX_MODULATE:
        gxutil_set_tev_color_in(stage, GX_CC_ZERO, GX_CC_TEXC, carg, GX_CC_ZERO);
        gxutil_set_tev_alpha_in(stage, GX_CA_ZERO, GX_CA_TEXA, aarg, GX_CA_ZERO);
        break;
    case GX_REPLACE:
        gxutil_set_tev_color_in(stage, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_TEXC);
        gxutil_set_tev_alpha_in(stage, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_TEXA);
        break;
    case GX_PASSCLR:
        gxutil_set_tev_color_in(stage, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, carg);
        gxutil_set_tev_alpha_in(stage, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, aarg);
        break;
    case GX_BLEND:
        gxutil_set_tev_color_in(stage, carg, GX_CC_ZERO, GX_CC_TEXC, GX_CC_TEXC);
        gxutil_set_tev_alpha_in(stage, GX_CA_ZERO, GX_CA_TEXA, aarg, GX_CA_ZERO);
        break;
    default:
        break;
    }
    gxutil_set_tev_color_op(stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_op(stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
}

/* GXSetTevOrder unless nothing changed; with a texture map the size of the texture loaded into it
 * (gxutil_load_tex_obj) counts too, because GXSetTevOrder derives the coordinate scale from it. */
/* @orig main 0x800734A8 */
void gxutil_set_tev_order(GXTevStageID stage, GXTexCoordID coord, GXTexMapID map, GXChannelID color) {
    GxCacheTevOrder* cached = &g_gx_state_cache->tev_order[stage];
    GxCacheTexMap* tex;

    if ((s32)map >= GX_MAX_TEXMAP) {
        if (cached->coord == coord && cached->map == GX_TEXMAP_NULL && cached->color == color) {
            return;
        }
        GXSetTevOrder(stage, coord, map, color);
        cached->coord = coord;
        cached->map = GX_TEXMAP_NULL;
        cached->color = color;
        cached->tex_width = 0;
        cached->tex_height = 0;
        return;
    }
    tex = &g_gx_state_cache->tex_map[map];
    if (cached->coord == coord && cached->map == map && cached->color == color && cached->tex_width == tex->width &&
        cached->tex_height == tex->height) {
        return;
    }
    GXSetTevOrder(stage, coord, map, color);
    cached->coord = coord;
    cached->map = map;
    cached->color = color;
    cached->tex_width = tex->width;
    cached->tex_height = tex->height;
}

/* GXSetTevKColorSel unless `stage` already uses this constant colour selection. */
/* @orig main 0x800735C8 */
void gxutil_set_tev_kcolor_sel(GXTevStageID stage, GXTevKColorSel sel) {
    if (g_gx_state_cache->kcolor_sel[stage] == sel) {
        return;
    }
    GXSetTevKColorSel(stage, sel);
    g_gx_state_cache->kcolor_sel[stage] = sel;
}

/* GXSetTevKAlphaSel unless `stage` already uses this constant alpha selection. */
/* @orig main 0x80073620 */
void gxutil_set_tev_kalpha_sel(GXTevStageID stage, GXTevKAlphaSel sel) {
    if (g_gx_state_cache->kalpha_sel[stage] == sel) {
        return;
    }
    GXSetTevKAlphaSel(stage, sel);
    g_gx_state_cache->kalpha_sel[stage] = sel;
}

/* GXSetNumTevStages unless it is the count set last. */
/* @orig main 0x80073678 */
void gxutil_set_num_tev_stages(u8 num_stages) {
    if (g_gx_state_cache->num_tev_stages == num_stages) {
        return;
    }
    GXSetNumTevStages(num_stages);
    g_gx_state_cache->num_tev_stages = num_stages;
}

/* GXSetTevKColor unless constant colour `id` already holds `color`. After the cache was forgotten
 * (kcolor_invalid set) the colour is always sent, also one that equals the cleared cache bytes. */
/* @orig main 0x800736C0 */
void gxutil_set_tev_kcolor(GXTevKColorID id, GXColor color) {
    GXColor* cached = &g_gx_state_cache->kcolor[id];

    if (cached->r == color.r && cached->g == color.g && cached->b == color.b && cached->a == color.a &&
        g_gx_state_cache->kcolor_invalid[id] == 0) {
        return;
    }
    GXSetTevKColor(id, color);
    g_gx_state_cache->kcolor_invalid[id] = 0;
    g_gx_state_cache->kcolor[id] = color;
}

/* GXLoadTexObj, recording the texture size for gxutil_set_tev_order / gxutil_set_ind_tex_order. */
/* @orig main 0x80073778 */
void gxutil_load_tex_obj(GXTexObj* obj, GXTexMapID map) {
    GxCacheTexMap* tex = &g_gx_state_cache->tex_map[map];

    tex->width = GXGetTexObjWidth(obj);
    tex->height = GXGetTexObjHeight(obj);
    GXLoadTexObj(obj, map);
}

/* GXSetProjection through gxutil_set_projectionv (which also records the near and far planes). */
/* @orig main 0x800737E4 */
void gxutil_set_projection(Mtx44 m, GXProjectionType type) {
    f32 v[7];

    v[0] = (f32)(s32)type;
    if (type == GX_PERSPECTIVE) {
        v[1] = m[0][0];
        v[2] = m[0][2];
        v[3] = m[1][1];
        v[4] = m[1][2];
        v[5] = m[2][2];
        v[6] = m[2][3];
    } else {
        v[1] = m[0][0];
        v[2] = m[0][3];
        v[3] = m[1][1];
        v[4] = m[1][3];
        v[5] = m[2][2];
        v[6] = m[2][3];
    }
    gxutil_set_projectionv(v);
}

/* GXSetNumIndStages unless it is the count set last. */
/* @orig main 0x80073898 */
void gxutil_set_num_ind_stages(u8 num_stages) {
    if (g_gx_state_cache->num_ind_stages == num_stages) {
        return;
    }
    GXSetNumIndStages(num_stages);
    g_gx_state_cache->num_ind_stages = num_stages;
}

/* GXSetIndTexOrder unless nothing changed (texture size as in gxutil_set_tev_order). As on the console,
 * the cached texture coordinate is compared with the stage number instead of `tex_coord`, so a change
 * of the coordinate alone can be skipped. */
/* @orig main 0x800738E0 */
void gxutil_set_ind_tex_order(GXIndTexStageID ind_stage, GXTexCoordID tex_coord, GXTexMapID tex_map) {
    GxCacheIndTexOrder* cached = &g_gx_state_cache->ind_tex_order[ind_stage];
    GxCacheTexMap* tex;

    if ((s32)tex_map >= GX_MAX_TEXMAP) {
        if ((s32)cached->coord == (s32)ind_stage && cached->map == tex_map) {
            return;
        }
        GXSetIndTexOrder(ind_stage, tex_coord, tex_map);
        cached->coord = tex_coord;
        cached->map = tex_map;
        cached->tex_width = 0;
        cached->tex_height = 0;
        return;
    }
    tex = &g_gx_state_cache->tex_map[tex_map];
    if ((s32)cached->coord == (s32)ind_stage && cached->map == tex_map && cached->tex_width == tex->width &&
        cached->tex_height == tex->height) {
        return;
    }
    GXSetIndTexOrder(ind_stage, tex_coord, tex_map);
    cached->coord = tex_coord;
    cached->map = tex_map;
    cached->tex_width = tex->width;
    cached->tex_height = tex->height;
}

/* GXSetIndTexCoordScale unless `ind_stage` already has these S and T scales. */
/* @orig main 0x800739E0 */
void gxutil_set_ind_tex_coord_scale(GXIndTexStageID ind_stage, GXIndTexScale scale_s, GXIndTexScale scale_t) {
    GXIndTexScale* cached = g_gx_state_cache->ind_tex_coord_scale[ind_stage];

    if (cached[0] == scale_s && cached[1] == scale_t) {
        return;
    }
    GXSetIndTexCoordScale(ind_stage, scale_s, scale_t);
    cached[0] = scale_s;
    cached[1] = scale_t;
}

/* The cache entry of an indirect matrix: GX_ITM_n, GX_ITM_Sn and GX_ITM_Tn share entry n (inlined into
 * both users on the console). */
static GxCacheIndTexMtx* gxutil_ind_tex_mtx_entry(GXIndTexMtxID mtx_id) {
    if ((s32)mtx_id <= GX_ITM_2) {
        return &g_gx_state_cache->ind_tex_mtx[mtx_id - GX_ITM_0];
    }
    if ((s32)mtx_id <= GX_ITM_S2) {
        /* port: the invalid id 4 would address the entry before the first one */
        return ((s32)mtx_id < GX_ITM_S0) ? NULL : &g_gx_state_cache->ind_tex_mtx[mtx_id - GX_ITM_S0];
    }
    if ((s32)mtx_id <= GX_ITM_T2) {
        /* port: the same for the invalid id 8 */
        return ((s32)mtx_id < GX_ITM_T0) ? NULL : &g_gx_state_cache->ind_tex_mtx[mtx_id - GX_ITM_T0];
    }
    return NULL; /* port: the console goes on with an unset pointer (no such matrix) */
}

/* GXSetIndTexMtx unless the matrix and scale are the ones set last (GX_ITM_OFF: nothing). */
/* @orig main 0x80073A58 */
void gxutil_set_ind_tex_mtx(GXIndTexMtxID mtx_id, const f32 offset[2][3], s8 scale_exp) {
    GxCacheIndTexMtx* cached;

    if (mtx_id == GX_ITM_OFF) {
        return;
    }
    cached = gxutil_ind_tex_mtx_entry(mtx_id);
    if (cached == NULL) {
        return; /* port: see gxutil_ind_tex_mtx_entry */
    }
    if (cached->scale_exp == scale_exp && memcmp(cached->offset, offset, sizeof(cached->offset)) == 0) {
        return;
    }
    GXSetIndTexMtx(mtx_id, offset, scale_exp);
    lcmem_copy_words(cached->offset, offset, sizeof(cached->offset));
    cached->scale_exp = scale_exp;
}

/* GXSetTevIndirect unless `tev_stage` already has all these settings (the cache entry is shared with
 * gxutil_set_tev_ind_tile). */
/* @orig main 0x80073B50 */
void gxutil_set_tev_indirect(GXTevStageID tev_stage, GXIndTexStageID ind_stage, GXIndTexFormat format,
                             GXIndTexBiasSel bias_sel, GXIndTexMtxID matrix_sel, GXIndTexWrap wrap_s,
                             GXIndTexWrap wrap_t, GXBool add_prev, GXBool utc_lod, GXIndTexAlphaSel alpha_sel) {
    GxCacheTevIndirect* cached = &g_gx_state_cache->tev_indirect[tev_stage];

    if (cached->ind_stage == ind_stage && cached->format == format && cached->bias_sel == bias_sel &&
        cached->matrix_sel == matrix_sel && cached->wrap_s == wrap_s && cached->wrap_t == wrap_t &&
        cached->add_prev == add_prev && cached->utc_lod == utc_lod && cached->alpha_sel == alpha_sel) {
        return;
    }
    GXSetTevIndirect(tev_stage, ind_stage, format, bias_sel, matrix_sel, wrap_s, wrap_t, add_prev, utc_lod,
                     alpha_sel);
    cached->ind_stage = ind_stage;
    cached->format = format;
    cached->bias_sel = bias_sel;
    cached->matrix_sel = matrix_sel;
    cached->wrap_s = wrap_s;
    cached->wrap_t = wrap_t;
    cached->add_prev = add_prev;
    cached->utc_lod = utc_lod;
    cached->alpha_sel = alpha_sel;
}

/* GXSetTevDirect through the cache. */
/* @orig main 0x80073C6C */
void gxutil_set_tev_direct(GXTevStageID tev_stage) {
    GxCacheTevIndirect* cached = &g_gx_state_cache->tev_indirect[tev_stage];

    if (cached->ind_stage == GX_INDTEXSTAGE0 && cached->format == GX_ITF_8 && cached->bias_sel == GX_ITB_NONE &&
        cached->matrix_sel == GX_ITM_OFF && cached->wrap_s == GX_ITW_OFF && cached->wrap_t == GX_ITW_OFF &&
        cached->add_prev == GX_FALSE && cached->utc_lod == GX_FALSE && cached->alpha_sel == GX_ITBA_OFF) {
        return;
    }
    GXSetTevIndirect(tev_stage, GX_INDTEXSTAGE0, GX_ITF_8, GX_ITB_NONE, GX_ITM_OFF, GX_ITW_OFF, GX_ITW_OFF, GX_FALSE,
                     GX_FALSE, GX_ITBA_OFF);
    cached->ind_stage = GX_INDTEXSTAGE0;
    cached->format = GX_ITF_8;
    cached->bias_sel = GX_ITB_NONE;
    cached->matrix_sel = GX_ITM_OFF;
    cached->wrap_s = GX_ITW_OFF;
    cached->wrap_t = GX_ITW_OFF;
    cached->add_prev = GX_FALSE;
    cached->utc_lod = GX_FALSE;
    cached->alpha_sel = GX_ITBA_OFF;
}

/* GXSetTevIndWarp through the cache. */
/* @orig main 0x80073D60 */
void gxutil_set_tev_ind_warp(GXTevStageID tev_stage, GXIndTexStageID ind_stage, GXBool signed_offsets,
                             GXBool replace_mode, GXIndTexMtxID matrix_sel) {
    GXIndTexWrap wrap = replace_mode ? GX_ITW_0 : GX_ITW_OFF;
    GXIndTexBiasSel bias = signed_offsets ? GX_ITB_STU : GX_ITB_NONE;
    GxCacheTevIndirect* cached = &g_gx_state_cache->tev_indirect[tev_stage];

    if (cached->ind_stage == ind_stage && cached->format == GX_ITF_8 && cached->bias_sel == bias &&
        cached->matrix_sel == matrix_sel && cached->wrap_s == wrap && cached->wrap_t == wrap &&
        cached->add_prev == GX_FALSE && cached->utc_lod == GX_FALSE && cached->alpha_sel == GX_ITBA_OFF) {
        return;
    }
    GXSetTevIndirect(tev_stage, ind_stage, GX_ITF_8, bias, matrix_sel, wrap, wrap, GX_FALSE, GX_FALSE, GX_ITBA_OFF);
    cached->ind_stage = ind_stage;
    cached->format = GX_ITF_8;
    cached->bias_sel = bias;
    cached->matrix_sel = matrix_sel;
    cached->wrap_s = wrap;
    cached->wrap_t = wrap;
    cached->add_prev = GX_FALSE;
    cached->utc_lod = GX_FALSE;
    cached->alpha_sel = GX_ITBA_OFF;
}

/* GXSetTevIndTile through the cache: the tile sizes give the wrap modes, the tile spacings the indirect
 * matrix (spacing / 1024, scale exponent 10, set unless matrix_sel is GX_ITM_OFF). */
/* @orig main 0x80073E8C */
void gxutil_set_tev_ind_tile(GXTevStageID tev_stage, GXIndTexStageID ind_stage, u16 tilesize_s, u16 tilesize_t,
                             u16 tilespacing_s, u16 tilespacing_t, GXIndTexFormat format, GXIndTexMtxID matrix_sel,
                             GXIndTexBiasSel bias_sel, GXIndTexAlphaSel alpha_sel) {
    GXIndTexWrap wrap_s;
    GXIndTexWrap wrap_t;
    f32 mtx[2][3];
    GxCacheIndTexMtx* cached_mtx;
    GxCacheTevIndirect* cached;

    /* The wrap modes from the tile sizes (16 to 256; any other size: GX_ITW_OFF). */
    switch (tilesize_s) {
    case 256:
        wrap_s = GX_ITW_256;
        break;
    case 128:
        wrap_s = GX_ITW_128;
        break;
    case 64:
        wrap_s = GX_ITW_64;
        break;
    case 32:
        wrap_s = GX_ITW_32;
        break;
    case 16:
        wrap_s = GX_ITW_16;
        break;
    default:
        wrap_s = GX_ITW_OFF;
        break;
    }
    switch (tilesize_t) {
    case 256:
        wrap_t = GX_ITW_256;
        break;
    case 128:
        wrap_t = GX_ITW_128;
        break;
    case 64:
        wrap_t = GX_ITW_64;
        break;
    case 32:
        wrap_t = GX_ITW_32;
        break;
    case 16:
        wrap_t = GX_ITW_16;
        break;
    default:
        wrap_t = GX_ITW_OFF;
        break;
    }
    /* The indirect matrix: spacing / 1024 on the diagonal. */
    mtx[0][0] = (f32)tilespacing_s * 0.0009765625f;
    mtx[0][1] = 0.0f;
    mtx[0][2] = 0.0f;
    mtx[1][0] = 0.0f;
    mtx[1][1] = (f32)tilespacing_t * 0.0009765625f;
    mtx[1][2] = 0.0f;
    /* Load it with scale exponent 10, unless matrix_sel is GX_ITM_OFF or the cache already holds it. */
    if (matrix_sel != GX_ITM_OFF) {
        cached_mtx = gxutil_ind_tex_mtx_entry(matrix_sel);
        /* port: NULL check, see gxutil_ind_tex_mtx_entry */
        if (cached_mtx != NULL &&
            !(cached_mtx->scale_exp == 10 && memcmp(cached_mtx->offset, mtx, sizeof(cached_mtx->offset)) == 0)) {
            GXSetIndTexMtx(matrix_sel, (const f32(*)[3])mtx, 10);
            lcmem_copy_words(cached_mtx->offset, mtx, sizeof(cached_mtx->offset));
            cached_mtx->scale_exp = 10;
        }
    }
    /* The stage's indirect setup (add_prev always off, utc_lod always on), unless the cache already has it. */
    cached = &g_gx_state_cache->tev_indirect[tev_stage];
    if (cached->ind_stage == ind_stage && cached->format == format && cached->bias_sel == bias_sel &&
        cached->matrix_sel == matrix_sel && cached->wrap_s == wrap_s && cached->wrap_t == wrap_t &&
        cached->add_prev == GX_FALSE && cached->utc_lod == GX_TRUE && cached->alpha_sel == alpha_sel) {
        return;
    }
    GXSetTevIndirect(tev_stage, ind_stage, format, bias_sel, matrix_sel, wrap_s, wrap_t, GX_FALSE, GX_TRUE, alpha_sel);
    cached->ind_stage = ind_stage;
    cached->format = format;
    cached->bias_sel = bias_sel;
    cached->matrix_sel = matrix_sel;
    cached->wrap_s = wrap_s;
    cached->wrap_t = wrap_t;
    cached->add_prev = GX_FALSE;
    cached->utc_lod = GX_TRUE;
    cached->alpha_sel = alpha_sel;
}

/* GXSetScissor (EFB pixels: left, top, width, height) unless it is the rectangle set last. */
/* @orig main 0x80074188 */
void gxutil_set_scissor(u32 left, u32 top, u32 wd, u32 ht) {
    u32* cached = g_gx_state_cache->scissor;

    if (cached[0] == left && cached[1] == top && cached[2] == wd && cached[3] == ht) {
        return;
    }
    GXSetScissor(left, top, wd, ht);
    g_gx_state_cache->scissor[0] = left;
    g_gx_state_cache->scissor[1] = top;
    g_gx_state_cache->scissor[2] = wd;
    g_gx_state_cache->scissor[3] = ht;
}

/* GXSetDispCopySrc (EFB rectangle: left, top, width, height) unless it is the rectangle set last. Both
 * callers (init_system and prog.c) pass the whole EFB, fbWidth x efbHeight. */
/* @orig main 0x8007423C */
void gxutil_set_disp_copy_src(u16 left, u16 top, u16 wd, u16 ht) {
    u16* cached = g_gx_state_cache->disp_copy_src;

    if (cached[0] == left && cached[1] == top && cached[2] == wd && cached[3] == ht) {
        return;
    }
    GXSetDispCopySrc(left, top, wd, ht);
    g_gx_state_cache->disp_copy_src[0] = left;
    g_gx_state_cache->disp_copy_src[1] = top;
    g_gx_state_cache->disp_copy_src[2] = wd;
    g_gx_state_cache->disp_copy_src[3] = ht;
}

/* GXSetTexCopySrc (EFB rectangle: left, top, width, height) unless it is the rectangle set last. */
/* @orig main 0x80074300 */
void gxutil_set_tex_copy_src(u16 left, u16 top, u16 wd, u16 ht) {
    u16* cached = g_gx_state_cache->tex_copy_src;

    if (cached[0] == left && cached[1] == top && cached[2] == wd && cached[3] == ht) {
        return;
    }
    GXSetTexCopySrc(left, top, wd, ht);
    g_gx_state_cache->tex_copy_src[0] = left;
    g_gx_state_cache->tex_copy_src[1] = top;
    g_gx_state_cache->tex_copy_src[2] = wd;
    g_gx_state_cache->tex_copy_src[3] = ht;
}

/* GXSetDispCopyDst unless it is the size set last. Both callers (init_system and prog.c) pass the
 * XFB size, fbWidth x xfbHeight. */
/* @orig main 0x800743C4 */
void gxutil_set_disp_copy_dst(u16 wd, u16 ht) {
    u16* cached = g_gx_state_cache->disp_copy_dst;

    if (cached[0] == wd && cached[1] == ht) {
        return;
    }
    GXSetDispCopyDst(wd, ht);
    g_gx_state_cache->disp_copy_dst[0] = wd;
    g_gx_state_cache->disp_copy_dst[1] = ht;
}

/* GXSetTexCopyDst unless the size, format and mipmap flag are the ones set last. */
/* @orig main 0x80074438 */
void gxutil_set_tex_copy_dst(u16 wd, u16 ht, GXTexFmt fmt, GXBool mipmap) {
    GxStateCache* c = g_gx_state_cache;

    if (c->tex_copy_dst[0] == wd && c->tex_copy_dst[1] == ht && c->tex_copy_fmt == fmt &&
        c->tex_copy_mipmap == mipmap) {
        return;
    }
    GXSetTexCopyDst(wd, ht, fmt, mipmap);
    g_gx_state_cache->tex_copy_dst[0] = wd;
    g_gx_state_cache->tex_copy_dst[1] = ht;
    g_gx_state_cache->tex_copy_fmt = fmt;
    g_gx_state_cache->tex_copy_mipmap = mipmap;
}

/* GXSetCopyClear (the colour and depth a copy with clear leaves in the EFB) unless both are the ones
 * set last. */
/* @orig main 0x800744F8 */
void gxutil_set_copy_clear(GXColor color, u32 z) {
    GxStateCache* c = g_gx_state_cache;

    if (c->copy_clear_color.r == color.r && c->copy_clear_color.g == color.g && c->copy_clear_color.b == color.b &&
        c->copy_clear_color.a == color.a && c->copy_clear_z == z) {
        return;
    }
    GXSetCopyClear(color, z);
    g_gx_state_cache->copy_clear_color = color;
    g_gx_state_cache->copy_clear_z = z;
}

/* GXSetTexCoordGen2 unless `dst_coord` already has these settings. */
/* @orig main 0x800745A4 */
void gxutil_set_tex_coord_gen(GXTexCoordID dst_coord, GXTexGenType func, GXTexGenSrc src_param, u32 mtx,
                              GXBool normalize, u32 pt_texmtx) {
    GxCacheTexCoordGen* cached = &g_gx_state_cache->tex_coord_gen[dst_coord];

    if (cached->func == func && cached->src_param == src_param && cached->mtx == mtx &&
        cached->normalize == normalize && cached->pt_texmtx == pt_texmtx) {
        return;
    }
    GXSetTexCoordGen2(dst_coord, func, src_param, mtx, normalize, pt_texmtx);
    cached->func = func;
    cached->src_param = src_param;
    cached->mtx = mtx;
    cached->normalize = normalize;
    cached->pt_texmtx = pt_texmtx;
}

/* GXSetNumTexGens unless it is the count set last. */
/* @orig main 0x80074660 */
void gxutil_set_num_tex_gens(u8 num_tex_gens) {
    if (g_gx_state_cache->num_tex_gens == num_tex_gens) {
        return;
    }
    GXSetNumTexGens(num_tex_gens);
    g_gx_state_cache->num_tex_gens = num_tex_gens;
}

/* GXSetLineWidth (width in 1/6 pixel units) unless the width and texture offsets are the ones set last. */
/* @orig main 0x800746A8 */
void gxutil_set_line_width(u8 width, GXTexOffset tex_offsets) {
    GxStateCache* c = g_gx_state_cache;

    if (c->line_width == width && c->line_tex_offsets == tex_offsets) {
        return;
    }
    GXSetLineWidth(width, tex_offsets);
    g_gx_state_cache->line_width = width;
    g_gx_state_cache->line_tex_offsets = tex_offsets;
}

/* GXSetPointSize (size in 1/6 pixel units) unless the size and texture offsets are the ones set last. */
/* @orig main 0x80074718 */
void gxutil_set_point_size(u8 size, GXTexOffset tex_offsets) {
    GxStateCache* c = g_gx_state_cache;

    if (c->point_size == size && c->point_tex_offsets == tex_offsets) {
        return;
    }
    GXSetPointSize(size, tex_offsets);
    g_gx_state_cache->point_size = size;
    g_gx_state_cache->point_tex_offsets = tex_offsets;
}

/* GXSetNumChans unless it is the count set last. */
/* @orig main 0x80074788 */
void gxutil_set_num_chans(u8 num_chans) {
    if (g_gx_state_cache->num_chans == num_chans) {
        return;
    }
    GXSetNumChans(num_chans); /* OOB-7 */
    g_gx_state_cache->num_chans = num_chans;
}

/* GX_COLOR0A0 / GX_COLOR1A1 set the colour channel (through this function) and then the alpha channel. */
/* @orig main 0x800747D0 */
void gxutil_set_chan_ctrl(GXChannelID chan, GXBool enable, GXColorSrc amb_src, GXColorSrc mat_src, u32 light_mask,
                          GXDiffuseFn diff_fn, GXAttnFn attn_fn) {
    GxCacheChanCtrl* cached;

    switch (chan) {
        case GX_COLOR0:
            cached = &g_gx_state_cache->chan_ctrl[GX_COLOR0];
            break;
        case GX_COLOR1:
            cached = &g_gx_state_cache->chan_ctrl[GX_COLOR1];
            break;
        case GX_ALPHA0:
            cached = &g_gx_state_cache->chan_ctrl[GX_ALPHA0];
            break;
        case GX_COLOR0A0:
            gxutil_set_chan_ctrl(GX_COLOR0, enable, amb_src, mat_src, light_mask, diff_fn, attn_fn);
            chan = GX_ALPHA0;
            cached = &g_gx_state_cache->chan_ctrl[GX_ALPHA0];
            break;
        case GX_COLOR1A1:
            gxutil_set_chan_ctrl(GX_COLOR1, enable, amb_src, mat_src, light_mask, diff_fn, attn_fn);
            chan = GX_ALPHA1;
            cached = &g_gx_state_cache->chan_ctrl[GX_ALPHA1];
            break;
        default:
            /* port: the original has no case for GX_ALPHA1 (or other values) and then uses an uninitialised
         *
             * pointer; GX_ALPHA1 uses its own entry here and anything else goes to GX uncached. */
            if (chan == GX_ALPHA1) {
                cached = &g_gx_state_cache->chan_ctrl[GX_ALPHA1];
                break;
            }
            GXSetChanCtrl(chan, enable, amb_src, mat_src, light_mask, diff_fn, attn_fn);
            return;
    }

    if (cached->enable == enable && cached->amb_src == amb_src && cached->mat_src == mat_src &&
        cached->light_mask == light_mask && cached->diff_fn == diff_fn && cached->attn_fn == attn_fn) {
        return;
    }
    GXSetChanCtrl(chan, enable, amb_src, mat_src, light_mask, diff_fn, attn_fn);
    cached->enable = enable;
    cached->amb_src = amb_src;
    cached->mat_src = mat_src;
    cached->light_mask = light_mask;
    cached->diff_fn = diff_fn;
    cached->attn_fn = attn_fn;
}

/* GXSetZMode unless the compare enable, compare function and update enable are the ones set last. */
/* @orig main 0x80074918 */
void gxutil_set_z_mode(GXBool compare_enable, GXCompare func, GXBool update_enable) {
    GxStateCache* c = g_gx_state_cache;

    if (c->z_compare_enable == compare_enable && c->z_func == func && c->z_update_enable == update_enable) {
        return;
    }
    GXSetZMode(compare_enable, func, update_enable);
    g_gx_state_cache->z_compare_enable = compare_enable;
    g_gx_state_cache->z_func = func;
    g_gx_state_cache->z_update_enable = update_enable;
}
