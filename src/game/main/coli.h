/* coli.h - points on the surface of a track segment found by the course collision search (part of
 * coli.c; the rest of that file is the dtk unit "stcoli", see stcoli.h). A surface point is given
 * by its lateral coordinate u (-0.5 .. 0.5 across the whole width of the cross-section, measured
 * along the surface). */
/* Subsystem document: docs/game/collision.md */
#ifndef FZGX_MAIN_COLI_H
#define FZGX_MAIN_COLI_H

#define UNIT_main_rel_coli

#include "game.h"
#include "main/stcoli.h"

/* Width of the surface of `seg` measured along its cross-section (the arc length for round and
 * stadium cross-sections); stores the curvature (scale.y / scale.x, 0 when below 0.05, 1 for flat
 * segments) in `out_aspect` if it is not NULL. */
f32 coli_seg_get_surface_width(const ColiSegment* seg, f32* out_aspect);

/* Matrix A = the frame of the surface of `seg` at lateral coordinate `u` (`width` and `aspect` as
 * returned by coli_seg_get_surface_width). With `get_pos` the position is also stored in
 * `out_pos`; without it the frame is turned upside down where the surface is seen from the other
 * side, so that its y axis points away from the surface. */
void coli_seg_calc_surface_mtx(const ColiSegment* seg, BOOL get_pos, Vec* out_pos, f32 u, f32 width, f32 aspect);

/* Position of the surface of `seg` at lateral coordinate `u` (also leaves its frame in matrix A). */
void coli_seg_get_surface_pos(const ColiSegment* seg, Vec* out_pos, f32 u);

#endif
