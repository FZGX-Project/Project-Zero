/* avline.h - avline.c of main.rel: coloured 3D lines drawn with the GX line primitives, with a line
 * width and a blend mode kept by avline.c (avline_set_width / avline_set_blend_mode). Lines are
 * either drawn at once (avline_draw_*), put into the depth-sorted ordering table of translucent
 * objects (avline_ordtbl_add_*, drawn later by avline_obj_draw), or collected in a per-frame list of
 * line strips (avline_list_*) that avline_list_draw draws additively. */
/* Subsystem document: docs/game/twod.md */
#ifndef FZGX_MAIN_AVLINE_H
#define FZGX_MAIN_AVLINE_H

#define UNIT_main_rel_avline

#include "game.h"
#include "main/font.h"

/* Capacity of the line strip list and vertices per listed strip. */
#define AVLINE_LIST_MAX 100
#define AVLINE_STRIP_VTX_MAX 16

/* One vertex of a coloured line. */
typedef struct AvLineVertex {
    /* 0x00 */ Vec pos;
    /* 0x0C */ GXColor color;
} AvLineVertex; /* size = 0x10 */

/* Line width and blend mode the lines are drawn with. */
typedef struct AvLineState {
    /* 0x00 */ u8 width;               /* GXSetLineWidth, in 1/6 pixel */
    /* 0x04 */ GXBlendMode blend_mode; /* GXSetBlendMode */
    /* 0x08 */ GXBlendFactor src_factor;
    /* 0x0C */ GXBlendFactor dst_factor;
    /* 0x10 */ GXLogicOp logic_op;
    /* 0x14 */ GXTexOffset tex_offsets; /* GXSetLineWidth */
    /* 0x18 */ s32 unused_18;           /* not used by the game (only copied with the whole state) */
} AvLineState;                          /* size = 0x1C */

/* A line object in font.c's 2D ordering table (allocated from its per-frame work buffer, console size
 * 0x60). */
typedef struct AvLineObj {
    /* 0x00 */ FontOrderNode node; /* draw = avline_obj_draw */
    /* 0x08 */ Mtx mtx;            /* matrix A when the object was added */
    /* 0x38 */ GXPrimitive prim;                    /* GX_LINES */
    /* 0x3C */ u16 vtx_count;
    /* 0x40 */ AvLineVertex* vtxs; /* copy of the vertices, from the ordering table pool */
    /* 0x44 */ AvLineState state;  /* line state when the object was added */
} AvLineObj;

/* A line strip of the per-frame list. */
typedef struct AvLineStrip {
    /* 0x000 */ u16 width; /* see avline_list_draw */
    /* 0x002 */ u16 vtx_count;
    /* 0x004 */ AvLineVertex vtxs[AVLINE_STRIP_VTX_MAX];
} AvLineStrip; /* size = 0x104 */

void avline_set_width(u8 width);
void avline_set_blend_mode(GXBlendMode mode, GXBlendFactor src_factor, GXBlendFactor dst_factor, GXLogicOp op);
void avline_draw_line(const Vec* p0, const Vec* p1, GXColor color);
void avline_draw_strip(u16 count, const Vec* points, GXColor color);
void avline_draw_line_vtx(const AvLineVertex* v0, const AvLineVertex* v1);
void avline_draw_strip_vtx(u16 count, const AvLineVertex* vtxs);
void avline_ordtbl_add_line(const AvLineVertex* v0, const AvLineVertex* v1);
void avline_ordtbl_add_lines(u16 vtx_count, const AvLineVertex* vtxs);
void avline_obj_draw(FontOrderNode* node);
void avline_list_init(void);
void avline_list_free(void);
void avline_list_clear(void);
/* Always copies AVLINE_STRIP_VTX_MAX vertices (0x100 bytes) from `vtxs`, whatever `vtx_count` is
 * (the only caller, main_rel 0x59EE4, passes a vertex count of 12 and a stack buffer): callers in the port
 * must pass an AvLineVertex[AVLINE_STRIP_VTX_MAX] array. */
BOOL avline_list_add(u16 width, u16 vtx_count, const AvLineVertex* vtxs);
void avline_list_draw(void);

#endif
