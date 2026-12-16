/* coli.c (part) - points on the surface of a track segment found by the course collision search. */
/* Subsystem document: docs/game/collision.md */
/* clang-format off */
#include "game.h"
#include "main/coli.h"
#include "main/stcoli.h"
#include "dol/mathutil.h"
/* clang-format on */

/* ---------------------------------------------------------------------------------------------
 * Matrix A helpers that the console inlines (it addresses matrix A directly at 0xE0000000, the
 * start of the mathutil block: natively mathutil_scratch()->mtxa). The out-of-line matrix A
 * routines are called from dol/mathutil.c. */

/* Matrix A = matrix A * translation (x, 0, 0). */
static void coli_mtxa_translate_x(f32 x) {
    MtxPtr m = mathutil_scratch()->mtxa;

    m[0][3] = ppc_fmadds(m[0][0], x, m[0][3]);
    m[1][3] = ppc_fmadds(m[1][0], x, m[1][3]);
    m[2][3] = ppc_fmadds(m[2][0], x, m[2][3]);
}

/* Matrix A = matrix A * translation (0, y, 0). */
static void coli_mtxa_translate_y(f32 y) {
    MtxPtr m = mathutil_scratch()->mtxa;

    m[0][3] = ppc_fmadds(m[0][1], y, m[0][3]);
    m[1][3] = ppc_fmadds(m[1][1], y, m[1][3]);
    m[2][3] = ppc_fmadds(m[2][1], y, m[2][3]);
}

/* ---------------------------------------------------------------------------------------------
 * Surface points. */

/* See coli.h. Callers: coli_seg_get_surface_pos and get_line.c. */
/* @orig main_rel 0x00020258 */
f32 coli_seg_get_surface_width(const ColiSegment* seg, f32* out_aspect) {
    u32 flags = seg->flags;
    f32 aspect;
    f32 width;

    /* Curved shapes: scale.y / scale.x, below 0.05 taken as 0 (the width and the frame then treat the
     * segment as flat); flat shapes: 1. */
    if (flags & COLI_SEG_SHAPE_CURVED) {
        aspect = seg->scale.y / seg->scale.x;
        if (aspect < 0.05) {
            aspect = 0.0f;
        }
    } else if (flags & COLI_SEG_SHAPE_FLAT) {
        aspect = 1.0f;
    } else {
        OSReport("ERROR in coli.c (0) m_search: %08x\n", flags);
        GAME_PANIC_AT("coli.c", 5712, "???");
        aspect = 0.0f; /* port: OSPanic does not return; the console leaves it uninitialised */
    }

    /* Flat (or aspect 0): the plain width; round and stadium: their curved part counts (1 + (pi - 1) *
     * aspect) times its straight width (2.1415927 = pi - 1). */
    flags = seg->flags;
    if ((flags & COLI_SEG_SHAPE_FLAT) || aspect == 0.0f) {
        width = seg->width;
    } else if (flags & COLI_SEG_SHAPE_ROUND) {
        /* the part of an ellipse arc: 1 (flat) .. pi (half circle) times the width */
        width = (1.0f + 2.1415927f * aspect) * (seg->arc * seg->width);
    } else if (flags & COLI_SEG_FLAG_STADIUM) {
        width = (f32)(2.0 * seg->flat_width + (1.0f + 2.1415927f * aspect) * (seg->width - seg->flat_width));
    } else {
        OSReport("ERROR in coli.c (1) m_search: %08x\n", flags);
        GAME_PANIC_AT("coli.c", 5729, "???\n");
        width = 0.0f; /* port: OSPanic does not return; the console leaves it uninitialised */
    }

    if (out_aspect != NULL) {
        *out_aspect = aspect;
    }
    return width;
}

/* See coli.h. Only caller: coli_seg_get_surface_pos, with get_pos TRUE. */
/* @orig main_rel 0x000203E4 */
void coli_seg_calc_surface_mtx(const ColiSegment* seg, BOOL get_pos, Vec* out_pos, f32 u, f32 width, f32 aspect) {
    MtxPtr mtxa = mathutil_scratch()->mtxa; /* matrix A (console: 0xE0000000) */
    u32 flags;

    /* Aspect 0 (a curved segment flatter than 0.05, treated as flat; flat shapes have aspect 1): the
     * frame's 3x3 part placed at the centre of the cross-section; else the whole frame. */
    if (aspect == 0.0f) {
        mathutil_mtxA_sq_from_mtx(seg->mtx);
        mtxa[0][3] = seg->center.x;
        mtxa[1][3] = seg->center.y;
        mtxa[2][3] = seg->center.z;
    } else {
        mathutil_mtxA_from_mtx(seg->mtx);
    }

    flags = seg->flags;
    if (flags & COLI_SEG_FLAG_OUTSIDE) {
        aspect = -aspect;
    }

    /* Flat and zero-aspect surfaces translate straight along x. */
    if ((flags & COLI_SEG_SHAPE_FLAT) || aspect == 0.0f) {
        coli_mtxa_translate_x(u * width);
    } else if (flags & COLI_SEG_SHAPE_ROUND) {
        /* Round: y scaled by the aspect, turned about z by the point's angle, then moved half the width
         * along the turned -y axis. */
        mathutil_mtxA_scale_xyz(1.0f, aspect, 1.0f);
        /* u = -0.5 .. 0.5 turns by -arc .. arc half turns (0x8000 = half a turn) */
        mathutil_mtxA_rotate_z((s16)(s32)(32768.0 * (2.0 * u * seg->arc)));
        coli_mtxa_translate_y((f32)(0.5 * -seg->width));
        if (!get_pos && (seg->flags & COLI_SEG_FLAG_OUTSIDE)) {
            mathutil_mtxA_rotate_z_sin_cos(0.0f, -1.0f);
        }
    } else if (flags & COLI_SEG_FLAG_STADIUM) {
        /* Stadium surfaces split into a flat bottom, a flat top, and half-circle sides. */
        /* half the flat part, as a part of the whole width */
        f32 half_flat = (f32)(0.5 * (seg->flat_width / width));
        f32 side = (u > 0.0f) ? 1.0f : -1.0f;

        if (aspect != 1.0f) {
            mathutil_mtxA_scale_xyz(1.0f, aspect, 1.0f);
        }
        if (fabsf(u) < half_flat) {
            /* the flat bottom */
            mathutil_mtxA_translate_xyz(u * width, (f32)(0.5 * -seg->height), 0.0f);
        } else if (fabsf(u) > 0.5 - half_flat) {
            /* the flat top (upside down) */
            mathutil_mtxA_translate_xyz((f32)(width * (0.5 * side - u)), (f32)(0.5 * seg->height), 0.0f);
            if (!get_pos) {
                mathutil_mtxA_rotate_z_sin_cos(0.0f, -1.0f);
            }
        } else {
            /* the half circle on this side: 0 .. 1 from the bottom to the top */
            f32 t = (f32)((u - side * half_flat) / (0.5 - 2.0 * half_flat));

            coli_mtxa_translate_x((f32)(0.5 * (side * seg->flat_width)));
            mathutil_mtxA_rotate_z((s16)(s32)(32768.0f * t));
            coli_mtxa_translate_y((f32)(0.5 * -seg->height));
        }
        if (!get_pos && (seg->flags & COLI_SEG_FLAG_OUTSIDE)) {
            mathutil_mtxA_rotate_z_sin_cos(0.0f, -1.0f);
        }
    } else {
        OSReport("ERROR in coli.c (2) m_search: %08x\n", flags);
        GAME_PANIC_AT("coli.c", 5797, "???\n");
    }

    if (get_pos) {
        out_pos->x = mtxa[0][3];
        out_pos->y = mtxa[1][3];
        out_pos->z = mtxa[2][3];
    }
}

/* See coli.h. Callers: enemy_ctrl.c (its line points and area marks) and story_mode.c. */
/* @orig main_rel 0x000207DC */
void coli_seg_get_surface_pos(const ColiSegment* seg, Vec* out_pos, f32 u) {
    f32 aspect;
    f32 width;

    /* inlined on the console (same assert lines) */
    width = coli_seg_get_surface_width(seg, &aspect);
    coli_seg_calc_surface_mtx(seg, TRUE, out_pos, u, width, aspect);
}
