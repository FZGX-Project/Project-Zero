/* avline.c - coloured 3D lines (main.rel); see avline.h. */
/* Subsystem document: docs/game/twod.md */
/* clang-format off */
#include "game.h"
#include "main/avline.h"
#include "dol/mathutil.h"
#include "dol/osalloc.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/_prolog.h"
#include "main/font.h"
#include "dol/gxutil.h"
/* clang-format on */

/* Line width and blend mode of the next lines (s_line_state). */
static AvLineState s_line_state = {
    6,           /* width: one pixel */
    GX_BM_NONE,  /* blend_mode */
    GX_BL_ONE,   /* src_factor */
    GX_BL_ZERO,  /* dst_factor */
    GX_LO_CLEAR, /* logic_op */
    GX_TO_ZERO,  /* tex_offsets */
    0,           /* unused_18 */
};

/* The line strip list: AVLINE_LIST_MAX strips allocated by avline_list_init, and the number in use. */
static AvLineStrip* s_list;
static u16 s_list_count;

static void avline_set_gx_state(void);

/* Sets the width of the next lines (1/6 pixel units). */
/* @orig main_rel 0x00057714 */
void avline_set_width(u8 width) { s_line_state.width = width; }

/* Sets the blend mode of the next lines. */
/* @orig main_rel 0x00057720 */
void avline_set_blend_mode(GXBlendMode mode, GXBlendFactor src_factor, GXBlendFactor dst_factor, GXLogicOp op) {
    s_line_state.blend_mode = mode;
    s_line_state.src_factor = src_factor;
    s_line_state.dst_factor = dst_factor;
    s_line_state.logic_op = op;
}

/* Draws one line from `p0` to `p1` in `color`, transformed by matrix A. */
/* @orig main_rel 0x0005773C */
void avline_draw_line(const Vec* p0, const Vec* p1, GXColor color) {
    avline_set_gx_state();
    GXLoadPosMtxImm(g_mtxa, GX_PNMTX0);
    GXBegin(GX_LINES, GX_VTXFMT0, 2);
    GXPosition3f32(p0->x, p0->y, p0->z);
    GXColor4u8(color.r, color.g, color.b, color.a);
    GXPosition3f32(p1->x, p1->y, p1->z);
    GXColor4u8(color.r, color.g, color.b, color.a);
}

/* Draws a line strip through `count` points in `color`, transformed by matrix A (nothing for less
 * than two points). */
/* @orig main_rel 0x00057810 */
void avline_draw_strip(u16 count, const Vec* points, GXColor color) {
    s32 i;

    if (count >= 2) {
        avline_set_gx_state();
        GXLoadPosMtxImm(g_mtxa, GX_PNMTX0);
        GXBegin(GX_LINESTRIP, GX_VTXFMT0, count);
        for (i = 0; i < count; i++) {
            GXPosition3f32(points[i].x, points[i].y, points[i].z);
            GXColor4u8(color.r, color.g, color.b, color.a);
        }
    }
}

/* Draws one line between two coloured vertices, transformed by matrix A. */
/* @orig main_rel 0x000579A0 */
void avline_draw_line_vtx(const AvLineVertex* v0, const AvLineVertex* v1) {
    avline_set_gx_state();
    GXLoadPosMtxImm(g_mtxa, GX_PNMTX0);
    GXBegin(GX_LINES, GX_VTXFMT0, 2);
    GXPosition3f32(v0->pos.x, v0->pos.y, v0->pos.z);
    GXColor4u8(v0->color.r, v0->color.g, v0->color.b, v0->color.a);
    GXPosition3f32(v1->pos.x, v1->pos.y, v1->pos.z);
    /* the original takes the alpha of the second vertex from the first one */
    GXColor4u8(v1->color.r, v1->color.g, v1->color.b, v0->color.a);
}

/* Draws a line strip through `count` coloured vertices, transformed by matrix A (nothing for less
 * than two vertices). */
/* @orig main_rel 0x00057A70 */
void avline_draw_strip_vtx(u16 count, const AvLineVertex* vtxs) {
    s32 i;

    if (count >= 2) {
        avline_set_gx_state();
        GXLoadPosMtxImm(g_mtxa, GX_PNMTX0);
        GXBegin(GX_LINESTRIP, GX_VTXFMT0, count);
        for (i = 0; i < count; i++) {
            GXPosition3f32(vtxs[i].pos.x, vtxs[i].pos.y, vtxs[i].pos.z);
            GXColor4u8(vtxs[i].color.r, vtxs[i].color.g, vtxs[i].color.b, vtxs[i].color.a);
        }
    }
}

/* Puts one line between two coloured vertices into the ordering table, sorted by the depth of `v0`,
 * with the current line state and matrix A. Nothing happens when the table's pool is full. */
/* @orig main_rel 0x00057BBC */
void avline_ordtbl_add_line(const AvLineVertex* v0, const AvLineVertex* v1) {
    AvLineObj* obj;
    AvLineVertex* vtxs;
    FontOrderNode* entry;

    obj = sprite_work_alloc(sizeof(AvLineObj));
    if (obj == NULL) {
        return;
    }
    vtxs = sprite_work_alloc(2 * sizeof(AvLineVertex));
    if (vtxs == NULL) {
        return;
    }
    entry = sprite_order_bucket_pos(&v0->pos);
    obj->node.draw = avline_obj_draw;
    obj->prim = GX_LINES;
    obj->vtx_count = 2;
    obj->state = s_line_state;
    vtxs[0] = *v0;
    vtxs[1] = *v1;
    obj->vtxs = vtxs;
    mathutil_mtxA_to_mtx(obj->mtx);
    sprite_order_insert(entry, obj);
}

/* Puts `vtx_count` coloured vertices, drawn as separate lines (GX_LINES: one line per pair), into
 * the ordering table, sorted by the depth of the first vertex, with the current line state and
 * matrix A. Nothing happens for less than two vertices or when the table's pool is full. */
/* @orig main_rel 0x00057CD0 */
void avline_ordtbl_add_lines(u16 vtx_count, const AvLineVertex* vtxs) {
    AvLineObj* obj;
    AvLineVertex* copy;
    FontOrderNode* entry;
    u32 size;

    if (vtx_count < 2) {
        return;
    }
    obj = sprite_work_alloc(sizeof(AvLineObj));
    if (obj == NULL) {
        return;
    }
    size = vtx_count * (u32)sizeof(AvLineVertex);
    copy = sprite_work_alloc(size);
    if (copy == NULL) {
        return;
    }
    entry = sprite_order_bucket_pos(&vtxs->pos);
    obj->node.draw = avline_obj_draw;
    obj->prim = GX_LINES;
    obj->vtx_count = vtx_count;
    obj->state = s_line_state;
    mem_copy_fast(copy, vtxs, size);
    obj->vtxs = copy;
    mathutil_mtxA_to_mtx(obj->mtx);
    sprite_order_insert(entry, obj);
}

/* GX state for the lines: line width and blend mode from s_line_state, position + colour vertices,
 * no fog, vertex colour passed through one TEV stage, no texturing. */
/* @orig main_rel 0x00057DC0 */
static void avline_set_gx_state(void) {
    gxutil_set_line_width(s_line_state.width, s_line_state.tex_offsets); /* line width */
    gxutil_set_vtx_desc_direct((1 << GX_VA_POS) | (1 << GX_VA_CLR0));         /* vertex descriptor */
    gxutil_set_blend_mode(s_line_state.blend_mode, s_line_state.src_factor, s_line_state.dst_factor, s_line_state.logic_op);
    gxutil_enable_fog(FALSE); /* fog off */
    gxutil_set_chan_ctrl(GX_COLOR0A0, GX_FALSE, GX_SRC_VTX, GX_SRC_VTX, 0, GX_DF_CLAMP, GX_AF_SPOT);
    gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    gxutil_set_tev_op(GX_TEVSTAGE0, GX_PASSCLR);
    gxutil_set_tev_direct(GX_TEVSTAGE0); /* no indirect texturing in stage 0 */
    gxutil_set_num_tev_stages(1);            /* tev stages */
    gxutil_set_num_tex_gens(0);            /* texture coordinate generators */
    gxutil_set_num_ind_stages(0);            /* indirect stages */
    gxutil_set_num_chans(1);            /* colour channels */
}

/* Draw callback of the line objects in the ordering table: draws the object's lines with its own
 * line state and matrix, depth test and update on. */
/* @orig main_rel 0x00057E84 */
void avline_obj_draw(FontOrderNode* node) {
    AvLineObj* obj = (AvLineObj*)node;
    AvLineState saved = s_line_state;
    const AvLineVertex* vtx;
    s32 i;

    s_line_state = obj->state;
    avline_set_gx_state();                    /* inlined in the original */
    gxutil_set_z_mode(GX_TRUE, GX_LEQUAL, GX_TRUE); /* z mode */
    GXLoadPosMtxImm(obj->mtx, GX_PNMTX0);
    GXBegin(obj->prim, GX_VTXFMT0, obj->vtx_count);
    vtx = obj->vtxs;
    for (i = 0; i < obj->vtx_count; i++, vtx++) {
        GXPosition3f32(vtx->pos.x, vtx->pos.y, vtx->pos.z);
        GXColor4u8(vtx->color.r, vtx->color.g, vtx->color.b, vtx->color.a);
    }
    s_line_state = saved;
}

/* Allocates the line strip list from the main heap. */
/* @orig main_rel 0x00058114 */
void avline_list_init(void) {
    s_list = alloc_malloc(g_main_heap, AVLINE_LIST_MAX * (u32)sizeof(AvLineStrip), "avline.c", 927);
}

/* Frees the line strip list. */
/* @orig main_rel 0x00058158 */
void avline_list_free(void) { alloc_free(g_main_heap, s_list, "avline.c", 934); }

/* Empties the line strip list. */
/* @orig main_rel 0x0005819C */
void avline_list_clear(void) { s_list_count = 0; }

/* Adds a line strip of `vtx_count` vertices to the list; FALSE when the list is full. */
/* @orig main_rel 0x000581AC */
BOOL avline_list_add(u16 width, u16 vtx_count, const AvLineVertex* vtxs) {
    if (s_list_count == AVLINE_LIST_MAX) {
        return FALSE;
    }
    s_list[s_list_count].width = width;
    s_list[s_list_count].vtx_count = vtx_count;
    mem_copy_fast(s_list[s_list_count].vtxs, vtxs, sizeof(s_list[s_list_count].vtxs));
    GXPortInterpQueue(&s_list[s_list_count]); /* port: the frame interpolation's tags (docs/FRAMERATE.md) */
    s_list_count++;
    return TRUE;
}

/* Draws the listed line strips additively with matrix B (matrix A becomes matrix B) and empties
 * the list. The blend mode stays additive afterwards. */
/* @orig main_rel 0x00058248 */
void avline_list_draw(void) {
    AvLineStrip* strip;
    const AvLineVertex* vtx;
    u16 count;
    s32 i;
    s32 j;

    s_line_state.blend_mode = GX_BM_BLEND;
    s_line_state.src_factor = GX_BL_ONE;
    s_line_state.dst_factor = GX_BL_ONE;
    s_line_state.logic_op = GX_LO_CLEAR;
    mathutil_mtxA_from_mtxB();
    gxutil_set_z_mode(GX_TRUE, GX_LEQUAL, GX_TRUE); /* z mode */
    avline_set_gx_state();                    /* inlined in the original */
    GXLoadPosMtxImm(g_mtxa, GX_PNMTX0);
    for (i = 0; i < s_list_count; i++) {
        strip = &s_list[i];
        GXPortInterpDequeue(strip); /* port: the tags of when it was listed (docs/FRAMERATE.md) */
        vtx = strip->vtxs;
        /* the original stores the strip's width in the line state without applying it: every strip
         * is drawn with the width set above, the last one is used by the next avline_set_gx_state */
        s_line_state.width = (u8)strip->width;
        count = strip->vtx_count;
        if (count >= 2) {
            GXBegin(GX_LINESTRIP, GX_VTXFMT0, count);
            for (j = 0; j < count; j++, vtx++) {
                GXPosition3f32(vtx->pos.x, vtx->pos.y, vtx->pos.z);
                GXColor4u8(vtx->color.r, vtx->color.g, vtx->color.b, vtx->color.a);
            }
        }
    }
    s_list_count = 0;
    GXPortInterpDequeue(NULL); /* port: (above) the tags of before the list again */
}
