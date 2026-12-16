/* ptclput.h - ptclput.c of main.rel: textured squares for the effects ("particles"), drawn at once
 * (ptclput_draw_point_list, ptclput_draw_point, ptclput_draw_quad, with the caller's TEV/blend
 * state) or queued during the frame (ptclput_put_quad, ptclput_put_point) and drawn together, with
 * additive blending, by ptclput_draw.
 *
 * Every square is tested against the view first (main_rel 0x54E34; not the quads with
 * PTCLPUT_QUAD_NO_CULL); a square outside it is not drawn and gets its CULLED flag set. Vertices are
 * transformed on the CPU by matrix A (the mathutil current matrix) and sent with an identity position
 * matrix, texture coordinates (0,0) (1,0) (1,1) (0,1); the colour comes from TEV konstant colour 0. */
/* Subsystem document: docs/game/courses.md */
#ifndef FZGX_MAIN_PTCLPUT_H
#define FZGX_MAIN_PTCLPUT_H

#define UNIT_main_rel_ptclput

#include "game.h"
#include "dol/avload.h"

/* Capacity of the queues (ptclput_put_quad / ptclput_put_point return 0 when full). */
#define PTCLPUT_QUAD_MAX 256
#define PTCLPUT_POINT_MAX 256

/* PtclPutQuad.flags */
#define PTCLPUT_QUAD_CULLED 0x1u      /* set by the draw functions when the square is outside the view */
#define PTCLPUT_QUAD_CULL_RADIUS 0x2u /* the view test uses cull_radius instead of size */
#define PTCLPUT_QUAD_NO_CULL 0x4u     /* drawn without the view test */

/* A square of side 2 * size in the XY plane of its own matrix (matrix A * mtx). */
typedef struct PtclPutQuad {
    /* 0x00 */ f32 size;        /* half the side; also the radius of the view test */
    /* 0x04 */ f32 cull_radius; /* radius of the view test with PTCLPUT_QUAD_CULL_RADIUS */
    /* 0x08 */ Mtx mtx;         /* placement after matrix A; its translation is the centre */
    /* 0x38 */ u32 flags;       /* PTCLPUT_QUAD_* */
    /* 0x3C */ GXColor color;   /* TEV konstant colour 0 */
} PtclPutQuad;                  /* size = 0x40 */

/* PtclPutPoint.flags */
#define PTCLPUT_POINT_CULLED 0x1u /* set by the draw functions when the square is outside the view */

/* A square of side 2 * radius around a point (queued points: 2 * 0.70710677 * radius, see ptclput_draw). */
typedef struct PtclPutPoint {
    /* 0x00 */ Vec pos;       /* centre: in the space of matrix A when drawn at once, of matrix B when
                                 queued (ptclput_draw offsets it by the point model's centre) */
    /* 0x0C */ f32 radius;    /* half the side; also the radius of the view test */
    /* 0x10 */ s16 angle;     /* rotation about the Z axis (0x10000 = full turn), 0 = none */
    /* 0x12 */ u16 flags;     /* PTCLPUT_POINT_* */
    /* 0x14 */ GXColor color; /* TEV konstant colour 0 */
} PtclPutPoint;               /* size = 0x18 */

void ptclput_draw_point_list(s32 count, PtclPutPoint* points);
void ptclput_draw_point(PtclPutPoint* point);
void ptclput_draw_quad(PtclPutQuad* quad);
void ptclput_init(void);
void ptclput_free(void);
void ptclput_clear(void);
s32 ptclput_put_quad(const PtclPutQuad* quad, const GmaModel* model);
s32 ptclput_put_point(const PtclPutPoint* point);
void ptclput_draw(void);

#endif
