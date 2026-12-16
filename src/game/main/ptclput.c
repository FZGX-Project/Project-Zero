/* ptclput.c - textured squares for the effects (main.rel), see ptclput.h. */
/* Subsystem document: docs/game/courses.md */
/* clang-format off */
#include "game.h"
#include "main/ptclput.h"
#include "dol/avload.h"
#include "dol/osalloc.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/game_c.h"
#include "main/_prolog.h"
#include "dol/mathutil.h"
#include "dol/gxutil.h"
/* clang-format on */

/* The queues of ptclput_put_quad / ptclput_put_point (s_ptclput..lbl_1_bss_6EA96). */
typedef struct PtclPutWork {
    /* 0x00 */ PtclPutQuad* quads;    /* PTCLPUT_QUAD_MAX */
    /* 0x04 */ GmaModel* quad_models; /* PTCLPUT_QUAD_MAX: copy of the model header of each queued
                                         quad (its texture) */
    /* 0x08 */ PtclPutPoint* points;  /* PTCLPUT_POINT_MAX */
    /* 0x0C */ u16 quad_count;
    /* 0x0E */ u16 point_count;
} PtclPutWork; /* size = 0x10 (console) */

static PtclPutWork s_ptclput;

/* Model of g_efcmdl_gma whose first texture the queued points are drawn with. */
#define PTCLPUT_POINT_MODEL 20

/* ---------------------------------------------------------------------------------------------
 * Pieces every draw function of this file repeats (inlined on the console). Matrix A, matrix B and
 * the matrix stack are those of mathutil (dol/mathutil.h). */

/* Position matrix 0 = identity (the vertices are transformed on the CPU); matrix A is kept. */
static void ptclput_load_identity_pos_mtx(void) {
    mathutil_mtxA_push();
    mathutil_mtxA_from_identity();
    GXLoadPosMtxImm(g_mtxa, GX_PNMTX0);
    mathutil_mtxA_pop();
}

/* Eight vertices at the origin with texture coordinate (0, 0) as triangles: a primitive that
 * covers no pixel, sent after every change of the konstant colour. */
static void ptclput_send_empty_triangles(void) {
    s32 i;

    GXBegin(GX_TRIANGLES, GX_VTXFMT0, 8);
    for (i = 0; i < 8; i++) {
        GXPosition3f32(0.0f, 0.0f, 0.0f);
        GXTexCoord2f32(0.0f, 0.0f);
    }
}

/* The corners (-size,-size) (size,-size) (size,size) (-size,size) of the XY plane, transformed by
 * matrix A. */
static void ptclput_square_corners(Vec corners[4], f32 size) {
    f32 neg_size = -size;

    mathutil_mtxA_tf_point_xyz(&corners[0], neg_size, neg_size, 0.0f);
    mathutil_mtxA_tf_point_xyz(&corners[1], size, neg_size, 0.0f);
    mathutil_mtxA_tf_point_xyz(&corners[2], size, size, 0.0f);
    mathutil_mtxA_tf_point_xyz(&corners[3], neg_size, size, 0.0f);
}

/* The four vertices of a square (inside GXBegin(GX_QUADS, ...)). */
static void ptclput_send_square(const Vec corners[4]) {
    GXPosition3f32(corners[0].x, corners[0].y, corners[0].z);
    GXTexCoord2f32(0.0f, 0.0f);
    GXPosition3f32(corners[1].x, corners[1].y, corners[1].z);
    GXTexCoord2f32(1.0f, 0.0f);
    GXPosition3f32(corners[2].x, corners[2].y, corners[2].z);
    GXTexCoord2f32(1.0f, 1.0f);
    GXPosition3f32(corners[3].x, corners[3].y, corners[3].z);
    GXTexCoord2f32(0.0f, 1.0f);
}

/* ------------------------------------------------------------------------------------------- */

/* Draws `count` points facing the view (the rotation of matrix A is dropped at each point). The
 * caller sets the TEV and blend state and binds the texture. Visible points of the same colour
 * that follow each other are sent as one primitive. */
/* @orig main_rel 0x0009E608 */
void ptclput_draw_point_list(s32 count, PtclPutPoint* points) {
    PtclPutPoint* point;
    PtclPutPoint* first;
    s32 left;
    s32 visible;
    s32 run;
    GXColor color;
    Vec corners[4];

    visible = 0;
    for (point = points, left = count; left > 0; left--, point++) {
        if (view_frustum_test_sphere_display(&point->pos, point->radius)) {
            visible++;
            point->flags &= ~PTCLPUT_POINT_CULLED;
        } else {
            point->flags |= PTCLPUT_POINT_CULLED;
        }
    }
    if (visible == 0) {
        return;
    }

    gxutil_nop();
    gxutil_set_vtx_desc_direct((1 << GX_VA_POS) | (1 << GX_VA_TEX0));
    ptclput_load_identity_pos_mtx();

    point = points;
    left = count;
    while (left > 0) {
        while (left > 0 && (point->flags & PTCLPUT_POINT_CULLED)) {
            left--;
            point++;
        }
        if (left == 0) {
            return;
        }

        color = point->color;
        gxutil_set_tev_kcolor(GX_KCOLOR0, color);
        ptclput_send_empty_triangles();

        /* the run: this point and the following visible points of the same colour */
        first = point;
        left--;
        point++;
        run = 1;
        for (; left > 0; left--, point++) {
            if (point->flags & PTCLPUT_POINT_CULLED) {
                continue;
            }
            if (color.r != point->color.r || color.g != point->color.g || color.b != point->color.b ||
                color.a != point->color.a) {
                break;
            }
            run++;
        }

        GXBegin(GX_QUADS, GX_VTXFMT0, (u16)(run * 4));
        for (; run > 0; first++) {
            if (first->flags & PTCLPUT_POINT_CULLED) {
                continue;
            }
            mathutil_mtxA_push();
            mathutil_mtxA_translate(&first->pos);
            mathutil_mtxA_sq_from_identity();
            if (first->angle != 0) {
                mathutil_mtxA_rotate_z(first->angle);
            }
            ptclput_square_corners(corners, first->radius);
            mathutil_mtxA_pop();
            run--;
            ptclput_send_square(corners);
        }
    }
}

/* Draws one point (in the space of matrix A, not turned to the view). The caller sets the TEV and
 * blend state and binds the texture. */
/* @orig main_rel 0x0009EA94 */
void ptclput_draw_point(PtclPutPoint* point) {
    GXColor color;
    Vec corners[4];

    if (!view_frustum_test_sphere_display(&point->pos, point->radius)) {
        point->flags |= PTCLPUT_POINT_CULLED;
        return;
    }
    point->flags &= ~PTCLPUT_POINT_CULLED;

    gxutil_nop();
    gxutil_set_vtx_desc_direct((1 << GX_VA_POS) | (1 << GX_VA_TEX0));
    ptclput_load_identity_pos_mtx();

    color = point->color;
    gxutil_set_tev_kcolor(GX_KCOLOR0, color);
    ptclput_send_empty_triangles();

    GXBegin(GX_QUADS, GX_VTXFMT0, 4);
    mathutil_mtxA_push();
    mathutil_mtxA_translate(&point->pos);
    if (point->angle != 0) {
        mathutil_mtxA_rotate_z(point->angle);
    }
    ptclput_square_corners(corners, point->radius);
    mathutil_mtxA_pop();
    ptclput_send_square(corners);
}

/* Draws one quad. The caller sets the TEV and blend state and binds the texture. */
/* @orig main_rel 0x0009EDE8 */
void ptclput_draw_quad(PtclPutQuad* quad) {
    Vec center;
    f32 radius;
    GXColor color;
    Vec corners[4];

    center.x = quad->mtx[0][3];
    center.y = quad->mtx[1][3];
    center.z = quad->mtx[2][3];
    if (quad->flags & PTCLPUT_QUAD_CULL_RADIUS) {
        radius = quad->cull_radius;
    } else {
        radius = quad->size;
    }
    if (!(quad->flags & PTCLPUT_QUAD_NO_CULL) && !view_frustum_test_sphere_display(&center, radius)) {
        quad->flags |= PTCLPUT_QUAD_CULLED;
        return;
    }
    quad->flags &= ~PTCLPUT_QUAD_CULLED;

    gxutil_nop();
    gxutil_set_vtx_desc_direct((1 << GX_VA_POS) | (1 << GX_VA_TEX0));
    ptclput_load_identity_pos_mtx();

    color = quad->color;
    gxutil_set_tev_kcolor(GX_KCOLOR0, color);
    ptclput_send_empty_triangles();

    GXBegin(GX_QUADS, GX_VTXFMT0, 4);
    mathutil_mtxA_push();
    mathutil_mtxA_mult_right(quad->mtx);
    ptclput_square_corners(corners, quad->size);
    mathutil_mtxA_pop();
    ptclput_send_square(corners);
}

/* ptclput_draw_quad without the vertex descriptor / position matrix setup (ptclput_draw did it). */
/* @orig main_rel 0x0009F164 */
static void ptclput_batch_draw_quad(PtclPutQuad* quad) {
    Vec center;
    f32 radius;
    GXColor color;
    Vec corners[4];

    center.x = quad->mtx[0][3];
    center.y = quad->mtx[1][3];
    center.z = quad->mtx[2][3];
    if (quad->flags & PTCLPUT_QUAD_CULL_RADIUS) {
        radius = quad->cull_radius;
    } else {
        radius = quad->size;
    }
    if (!(quad->flags & PTCLPUT_QUAD_NO_CULL) && !view_frustum_test_sphere_display(&center, radius)) {
        quad->flags |= PTCLPUT_QUAD_CULLED;
        return;
    }
    quad->flags &= ~PTCLPUT_QUAD_CULLED;

    color = quad->color;
    gxutil_set_tev_kcolor(GX_KCOLOR0, color);
    ptclput_send_empty_triangles();

    GXBegin(GX_QUADS, GX_VTXFMT0, 4);
    mathutil_mtxA_push();
    mathutil_mtxA_mult_right(quad->mtx);
    ptclput_square_corners(corners, quad->size);
    mathutil_mtxA_pop();
    ptclput_send_square(corners);
}

/* ptclput_draw_point without the vertex descriptor / position matrix setup (ptclput_draw did it). */
/* @orig main_rel 0x0009F4B4 */
static void ptclput_batch_draw_point(PtclPutPoint* point) {
    GXColor color;
    Vec corners[4];

    if (!view_frustum_test_sphere_display(&point->pos, point->radius)) {
        point->flags |= PTCLPUT_POINT_CULLED;
        return;
    }
    point->flags &= ~PTCLPUT_POINT_CULLED;

    color = point->color;
    gxutil_set_tev_kcolor(GX_KCOLOR0, color);
    ptclput_send_empty_triangles();

    GXBegin(GX_QUADS, GX_VTXFMT0, 4);
    mathutil_mtxA_push();
    mathutil_mtxA_translate(&point->pos);
    if (point->angle != 0) {
        mathutil_mtxA_rotate_z(point->angle);
    }
    ptclput_square_corners(corners, point->radius);
    mathutil_mtxA_pop();
    ptclput_send_square(corners);
}

/* Allocates the queues from the main heap. */
/* @orig main_rel 0x0009F7DC */
void ptclput_init(void) {
    PtclPutWork* work = &s_ptclput;

    /* port: sizes from sizeof (console 0x4000, 0x4000, 0x1800) */
    work->quads = alloc_malloc(g_main_heap, PTCLPUT_QUAD_MAX * (u32)sizeof(PtclPutQuad), "ptclput.c", 1217);
    work->quad_models = alloc_malloc(g_main_heap, PTCLPUT_QUAD_MAX * (u32)sizeof(GmaModel), "ptclput.c", 1218);
    work->points = alloc_malloc(g_main_heap, PTCLPUT_POINT_MAX * (u32)sizeof(PtclPutPoint), "ptclput.c", 1219);
}

/* Frees the queues. */
/* @orig main_rel 0x0009F870 */
void ptclput_free(void) {
    PtclPutWork* work = &s_ptclput;

    alloc_free(g_main_heap, work->quads, "ptclput.c", 1226);
    alloc_free(g_main_heap, work->quad_models, "ptclput.c", 1227);
    alloc_free(g_main_heap, work->points, "ptclput.c", 1228);
}

/* Empties both queues. */
/* @orig main_rel 0x0009F8FC */
void ptclput_clear(void) {
    s_ptclput.quad_count = 0;
    s_ptclput.point_count = 0;
}

/* Queues a copy of `quad`, drawn with the first texture of `model` (a copy of its header is kept);
 * returns 0 when the queue is full, 1 otherwise. */
/* @orig main_rel 0x0009F914 */
s32 ptclput_put_quad(const PtclPutQuad* quad, const GmaModel* model) {
    PtclPutWork* work = &s_ptclput;

    if (work->quad_count == PTCLPUT_QUAD_MAX) {
        return 0;
    }
    mem_copy_fast(&work->quads[work->quad_count], quad, sizeof(PtclPutQuad));
    mem_copy_fast(&work->quad_models[work->quad_count], model, sizeof(GmaModel));
    GXPortInterpQueue(&work->quads[work->quad_count]); /* port: the frame interpolation's tags (docs/FRAMERATE.md) */
    work->quad_count++;
    return 1;
}

/* Queues a copy of `point`; returns 0 when the queue is full, 1 otherwise. */
/* @orig main_rel 0x0009F9A4 */
s32 ptclput_put_point(const PtclPutPoint* point) {
    if (s_ptclput.point_count == PTCLPUT_POINT_MAX) {
        return 0;
    }
    s_ptclput.points[s_ptclput.point_count] = *point;
    GXPortInterpQueue(&s_ptclput.points[s_ptclput.point_count]); /* port: (as ptclput_put_quad) */
    s_ptclput.point_count++;
    return 1;
}

/* Draws and empties both queues with additive blending, Z test without Z writes, no culling:
 * the quads as texture * konstant colour (each with its model's first texture), then the points
 * as konstant colour with konstant alpha * the alpha of the first texture of model PTCLPUT_POINT_MODEL
 * of g_efcmdl_gma, facing the view and, when farther than radius + 0.1 from the eye, pulled towards the
 * camera by their radius. */
/* @orig main_rel 0x0009FA18 */
void ptclput_draw(void) {
    PtclPutWork* work = &s_ptclput;
    GmaModel* model = NULL;
    PtclPutPoint point;
    Vec view_pos;
    Mtx mtx;
    f32 radius;
    f32 dist;
    s32 i;

    gxutil_set_num_chans(0);
    gxutil_set_cull_mode(GX_CULL_NONE);
    gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
    gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
    gxutil_set_tev_swap_mode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    gxutil_set_tev_kcolor_sel(GX_TEVSTAGE0, GX_TEV_KCSEL_K0);
    gxutil_set_tev_kalpha_sel(GX_TEVSTAGE0, GX_TEV_KASEL_K0_A);
    gxutil_set_tev_direct(GX_TEVSTAGE0);
    gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_KONST, GX_CC_TEXC, GX_CC_ZERO);
    gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_KONST, GX_CA_TEXA, GX_CA_ZERO);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_num_tev_stages(1);
    gxutil_set_num_tex_gens(1);
    gxutil_set_z_mode(GX_TRUE, GX_LEQUAL, GX_FALSE);
    gxutil_enable_fog(0);
    gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_ONE, GX_BL_ONE, GX_LO_CLEAR);
    mathutil_mtxA_from_identity();
    GXLoadPosMtxImm(g_mtxa, GX_PNMTX0);
    gxutil_nop();
    gxutil_set_vtx_desc_direct((1 << GX_VA_POS) | (1 << GX_VA_TEX0));

    for (i = 0; i < work->quad_count; i++) {
        gxutil_load_tex_obj(work->quad_models[i].tex_objs, GX_TEXMAP0);
        GXPortInterpDequeue(&work->quads[i]); /* port: the tags of when it was queued (docs/FRAMERATE.md) */
        ptclput_batch_draw_quad(&work->quads[i]);
    }
    work->quad_count = 0;

    gxutil_set_num_chans(0);
    gxutil_set_cull_mode(GX_CULL_NONE);
    gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
    gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
    gxutil_set_tev_swap_mode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    gxutil_set_tev_kcolor_sel(GX_TEVSTAGE0, GX_TEV_KCSEL_K0);
    gxutil_set_tev_kalpha_sel(GX_TEVSTAGE0, GX_TEV_KASEL_K0_A);
    gxutil_set_tev_direct(GX_TEVSTAGE0);
    gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_KONST);
    gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_KONST, GX_CA_TEXA, GX_CA_ZERO);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_num_tev_stages(1);
    gxutil_set_num_tex_gens(1);
    gxutil_set_z_mode(GX_TRUE, GX_LEQUAL, GX_FALSE);
    gxutil_enable_fog(0);
    gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_ONE, GX_LO_CLEAR);

    if (work->point_count != 0) {
        model = g_efcmdl_gma->models[PTCLPUT_POINT_MODEL].model;
        gxutil_load_tex_obj(model->tex_objs, GX_TEXMAP0);
    }

    for (i = 0; i < work->point_count; i++) {
        GXPortInterpDequeue(&work->points[i]); /* port: (as the quads) */
        point = work->points[i];
        radius = point.radius;

        /* matrix A: at the point in view space, facing the view */
        mathutil_mtxA_from_mtxB_translate(&point.pos);
        mathutil_mtxA_sq_from_identity();
        view_pos.x = mathutil_scratch()->mtxa[0][3];
        view_pos.y = mathutil_scratch()->mtxa[1][3];
        view_pos.z = mathutil_scratch()->mtxa[2][3];
        dist = mathutil_sqrt(ppc_len2(view_pos.x, view_pos.y, view_pos.z));
        if (dist > 0.1f + radius) {
            /* pull it towards the camera by its radius */
            mathutil_mtxA_to_mtx(mtx);
            mathutil_mtxA_from_scale_s((dist - radius) / dist);
            mathutil_mtxA_mult_right(mtx);
        }

        point.pos = model->center;
        point.radius = 0.70710677f * radius;
        ptclput_batch_draw_point(&point);
    }
    work->point_count = 0;
    GXPortInterpDequeue(NULL); /* port: (above) the tags of before the queues again */
}
