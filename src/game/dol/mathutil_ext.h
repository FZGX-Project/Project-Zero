/* mathutil_ext.h - the C helpers that follow the engine math library in main.dol
 * (0x8006F038-0x8006FCB4): view matrices from an eye point ("look at"), Euler angles of matrix A,
 * projection of points to the screen, interpolation between two rotation matrices, and two string
 * comparisons (hand-written assembly).
 * The original source file name is not known: the functions have their own float constant pool
 * (main.dol .sdata2 0x801A73F0-0x801A740C) and .sdata (0x801A6618), so they are a separate file between
 * mathutil.c and avsystem.c; the file is named after its purpose.
 * Declares its functions; used by many files of main.dol, main.rel and the menu modules. docs/ARCHITECTURE.md
 * "Floating point". */
/* Subsystem document: docs/game/support.md */
#ifndef FZGX_DOL_MATHUTIL_EXT_H
#define FZGX_DOL_MATHUTIL_EXT_H

#define UNIT_main_mathutil_ext

#include "game.h"

/* Matrix A = the view matrix of a camera at `eye` looking at `at`, rolled by `roll` (16-bit angle). */
void mathutil_mtxA_from_lookat_roll(const Vec* eye, const Vec* at, s16 roll);
/* Matrix A = the view matrix of a camera at `eye` looking at `at` (no roll). */
void mathutil_mtxA_from_lookat(const Vec* eye, const Vec* at);
/* Matrix A = the view matrix of a camera at `eye` looking at `at` with `up` as up direction (the
 * inverse of the camera's placement matrix). Degenerate directions give the translation by `eye`. */
void mathutil_mtxA_from_lookat_up(const Vec* eye, const Vec* up, const Vec* at);
/* The yaw (rotation about Y) of matrix A's Z axis. */
u16 mathutil_mtxA_get_yaw(void);
/* Euler angles of matrix A for a Y, then X, then Z rotation (the -Z axis gives Y and X, the Y axis the
 * Z angle). */
void mathutil_mtxA_to_euler_yxz(s16* rot_y, s16* rot_x, s16* rot_z);
void mathutil_mtxA_to_euler(S16Vec* rot);
/* Euler angles of matrix A for a Z, then Y, then X rotation (the X axis gives Z and Y, the Y axis the
 * X angle). */
void mathutil_mtxA_to_euler_zyx(s16* rot_z, s16* rot_y, s16* rot_x);
void mathutil_mtxA_to_euler_zyx_v(S16Vec* rot);
/* Sets the screen size the projections below map to (default 640 x 448). */
void mathutil_set_screen_size(f32 width, f32 height);
/* `out` = `in` transformed by matrix A, then x/y projected to screen pixels with the focal scale
 * `scale` (z is kept); points on the eye plane give x = y = 10000. */
void mathutil_project_point(const Vec* in, Vec* out, f32 scale);
/* Like mathutil_project_point, but points outside the screen also give x = y = 10000. */
void mathutil_project_point_on_screen(const Vec* in, Vec* out, f32 scale);
/* `out` = `in` transformed by matrix A, then x/y projected to -1..1 (x corrected for the screen's
 * aspect ratio); points on the eye plane give x = y = 10000. */
void mathutil_project_point_ndc(const Vec* in, Vec* out, f32 scale);
/* `out` (3x3 part) = the rotation between those of `a` and `b` at `t`, interpolated as quaternions.
 * Leaves matrix A = that rotation. */
void mathutil_mtx_slerp_sq(const Mtx a, const Mtx b, Mtx out, f32 t);
/* `out` (3x3 part) = rows 0 and 1 of `a` and `b` interpolated linearly at `t`, re-orthogonalised and
 * normalised. `out` may be `a`. */
void mathutil_mtx_lerp_rot(f32 t, const Mtx a, const Mtx b, Mtx out);
/* The same for matrix A and `m` (the result goes to matrix A). */
void mathutil_mtxA_lerp_rot(f32 t, const Mtx m);
/* TRUE if the strings are equal. */
BOOL str_equal(const char* a, const char* b);
/* TRUE if the first `n` characters of the strings are equal (FALSE for n = 0). */
BOOL str_equal_n(const char* a, const char* b, u32 n);

#endif
