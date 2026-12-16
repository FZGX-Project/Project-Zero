/* mathutil.h - the engine math library of main.dol (mathutil.c, 0x8006CFF8-0x8006F038): square roots
 * that test the FPSCR result class, sine/cosine/tangent/arctangent of 16-bit angles (0x10000 = full
 * turn) from tables, vector helpers, the "matrix A" routines (build, multiply, rotate, transform
 * points and vectors), quaternions and Euler angles. Most of it is hand-written paired-single assembly
 * (0x8006D044-0x8006E5FC) working on a block at the start of the locked cache: matrix A (the current
 * matrix), matrix B and the matrix stack.
 * Declares the scratch block (MathutilScratch), the sine / cosine pair (MathutilSinCos) and mathutil.c's functions;
 * used by most files of main.dol, main.rel and the menu modules. How the floats match the console:
 * docs/ARCHITECTURE.md "Floating point" and docs/FLOATS.md. */
/* Subsystem document: docs/game/support.md */
#ifndef FZGX_DOL_MATHUTIL_H
#define FZGX_DOL_MATHUTIL_H
#define UNIT_main_mathutil

#include "game.h"

/* The mathutil block at the start of the locked cache (console 0xE0000000; avsystem reserves its
 * first 0x1C0 bytes for it and points g_mtxa at it). Natively it is the start of LCGetBase(). The two
 * stack pointers are 8 bytes each natively, so the native offsets from 0x98 on are 8 larger and the
 * block is 0x1C8 bytes: the locked-cache allocation of avsystem must reserve sizeof(MathutilScratch). */
typedef struct MathutilScratch {
    /* 0x000 */ Mtx mtxa;            /* matrix A: the matrix the mtxA routines read and write */
    /* 0x030 */ Mtx mtxb;            /* matrix B */
    /* 0x060 */ u8 spare_mtx[0x30];  /* room for one more Mtx: not used by the hand-written routines; game
                                      * code borrows it as a temporary matrix (cast to MtxPtr) */
    /* 0x090 */ Mtx* mtx_stack_base; /* bottom of the matrix stack (avsystem 0x80070AC0 allocates it) */
    /* 0x094 */ Mtx* mtx_stack_top;  /* the last pushed matrix: a push moves it down by one Mtx; it starts
                                      * at base + depth (empty stack) */
    /* 0x098 */ u8 work[0x100];      /* scratch of the hand-written routines: float <-> integer moves and
                                      * the register save area of the matrix inverse (unused natively) */
    /* 0x198 */ f32 zero;            /* 0.0f - these constants are set by avsystem 0x80070A58; the */
    /* 0x19C */ f32 one;             /* 1.0f   native routines use literals instead */
    /* 0x1A0 */ f32 half;            /* 0.5f   (Newton step of the reciprocal square root) */
    /* 0x1A4 */ f32 one_and_half;    /* 1.5f */
    /* 0x1A8 */ s32 minus_one;       /* -1, set with the constants above; read by no routine of the game */
    /* 0x1AC */ u8 ps_consts[4];     /* {0, 1, 1, 0}: loaded as u8 pairs (GQR2) to make the pairs (0, 1)
                                      * and (1, 0) */
    /* 0x1B0 */ u8 unused_1B0[0x10]; /* not used by the game */
} MathutilScratch; /* size = 0x1C0 on the console (0x1C8 natively on 64-bit) */

/* The mathutil block (what the hand-written routines address as 0xE0000000). */
static inline MathutilScratch* mathutil_scratch(void) { return (MathutilScratch*)LCGetBase(); }

/* Sine and cosine of one angle: the register pair f1/f2 that main.dol 0x8006D1C4 returns. */
typedef struct MathutilSinCos {
    f32 sin;
    f32 cos;
} MathutilSinCos;

/* --- part 1: 0x8006CFF8-0x8006D95C --------------------------------------------------------------- */

void mathutil_init(void);
f32 mathutil_sqrt(f32 x);
f32 mathutil_rsqrt(f32 x);
f32 mathutil_rsqrt_and_sqrt(f32 x, f32* sqrt_out);
f32 mathutil_sin(s16 angle);
void mathutil_sin_cos_v(s16 angle, f32 sin_cos[2]);
void mathutil_sin_cos(s16 angle, f32* sin_out, f32* cos_out);
MathutilSinCos mathutil_sin_cos_pair(s16 angle);
f32 mathutil_tan(s16 angle);
s16 mathutil_atan2(f32 y, f32 x);
s16 mathutil_atan(f32 x);
s16 mathutil_asin(f32 x);
s16 mathutil_acos(f32 x);
f32 mathutil_vec_dot_normalized_safe(const Vec* a, const Vec* b);
void mathutil_vec_lerp(f32 t, const Vec* a, const Vec* b, Vec* out);
void mathutil_vec_set_len(const Vec* src, Vec* dst, f32 len);
f32 mathutil_vec_normalize_len(Vec* v);
f32 mathutil_vec_dot_normalized(const Vec* a, const Vec* b);
void mathutil_mtxA_from_identity(void);
void mathutil_mtx_from_identity(Mtx m);
void mathutil_mtxA_sq_from_identity(void);
void mathutil_mtxA_from_translate(const Vec* v);
void mathutil_mtxA_from_translate_xyz(f32 x, f32 y, f32 z);
void mathutil_mtxA_from_scale(const Vec* s);
void mathutil_mtxA_from_scale_s(f32 s);
void mathutil_mtxA_from_scale_xyz(f32 x, f32 y, f32 z);
void mathutil_mtxA_from_rotate_x(s16 angle);
void mathutil_mtxA_from_rotate_x_sin_cos(f32 sin_val, f32 cos_val);
void mathutil_mtxA_from_rotate_y(s16 angle);
void mathutil_mtxA_from_rotate_y_sin_cos(f32 sin_val, f32 cos_val);
void mathutil_mtxA_from_rotate_z(s16 angle);

/* --- part 2: 0x8006D95C-0x8006E1B0 --------------------------------------------------------------- */

void mathutil_mtxA_sq_from_rotate_y(s16 angle);
void mathutil_mtxA_sq_from_rotate_z(s16 angle);
void mathutil_mtxA_from_mtxB_translate(const Vec* v);
void mathutil_mtxA_from_mtxB_translate_xyz(f32 x, f32 y, f32 z);
void mathutil_mtxA_normalize_basis(void);
void mathutil_mtxA_push(void);
void mathutil_mtxA_pop(void);
void mathutil_mtxA_to_mtx(Mtx dst);
void mathutil_mtxA_from_mtx(const Mtx src);
void mathutil_mtxA_peek(void);
void mathutil_mtx_stack_drop(void);
void mathutil_mtxA_sq_to_mtx(Mtx dst);
void mathutil_mtxA_sq_from_mtx(const Mtx src);
void mathutil_mtxA_from_mtxB(void);
void mathutil_mtxA_to_mtxB(void);
void mathutil_mtx_copy(const Mtx src, Mtx dst);
void mathutil_mtx_sq_copy(const Mtx src, Mtx dst);
void mathutil_mtxA_invert(void);
void mathutil_mtxA_rigid_invert(void);
void mathutil_mtxA_mult_right(const Mtx m);
void mathutil_mtxA_mult_left(const Mtx m);
void mathutil_mtxA_from_mtxB_mult_mtx(const Mtx m);
void mathutil_mtx_mult(const Mtx a, const Mtx b, Mtx ab);
void mathutil_mtxA_translate(const Vec* v);
void mathutil_mtxA_translate_xyz(f32 x, f32 y, f32 z);
void mathutil_mtxA_translate_neg(const Vec* v);
void mathutil_mtxA_translate_neg_xyz(f32 x, f32 y, f32 z);
void mathutil_mtxA_scale(const Vec* v);
void mathutil_mtxA_scale_s(f32 s);
void mathutil_mtxA_scale_xyz(f32 x, f32 y, f32 z);

/* --- part 3: 0x8006E1B0-0x8006F038 --------------------------------------------------------------- */

void mathutil_mtxA_tf_point(const Vec* src, Vec* dst);
void mathutil_mtxA_tf_vec(const Vec* src, Vec* dst);
void mathutil_mtxA_tf_point_xyz(Vec* dst, f32 x, f32 y, f32 z);
void mathutil_mtxA_tf_vec_xyz(Vec* dst, f32 x, f32 y, f32 z);
void mathutil_mtxA_rigid_inv_tf_point(const Vec* src, Vec* dst);
void mathutil_mtxA_rigid_inv_tf_point_xyz(Vec* dst, f32 x, f32 y, f32 z);
void mathutil_mtxA_rigid_inv_tf_tl(Vec* dst);
void mathutil_mtxA_rigid_inv_tf_vec(const Vec* src, Vec* dst);
void mathutil_mtxA_rigid_inv_tf_vec_xyz(Vec* dst, f32 x, f32 y, f32 z);
void mathutil_mtxA_rotate_x(s16 angle);
void mathutil_mtxA_rotate_x_sin_cos(f32 sin_val, f32 cos_val);
void mathutil_mtxA_rotate_y(s16 angle);
void mathutil_mtxA_rotate_z(s16 angle);
void mathutil_mtxA_rotate_z_sin_cos(f32 sin_val, f32 cos_val);
void mathutil_mtxA_from_quat(const Quaternion* q);
void mathutil_quat_mult(Quaternion* out, const Quaternion* a, const Quaternion* b);
void mathutil_quat_scale_by_len2_xyzw(Quaternion* dst, f32 x, f32 y, f32 z, f32 w);
void mathutil_quat_scale_by_len2(Quaternion* q);
void mathutil_mtxA_to_quat(Quaternion* q);
void mathutil_quat_from_axis_angle(Quaternion* q, const Vec* axis, s16 angle);
void mathutil_quat_normalize(Quaternion* q);
void mathutil_quat_from_dirs(Quaternion* q, const Vec* from, const Vec* to);
void mathutil_quat_slerp(Quaternion* out, const Quaternion* a, const Quaternion* b, f32 t);
void mathutil_ray_to_euler(const Vec* start, const Vec* end, S16Vec* rot);
void mathutil_ray_to_euler_xy(const Vec* start, const Vec* end, s16* rot_x, s16* rot_y);
void mathutil_vec_to_euler(const Vec* v, S16Vec* rot);
void mathutil_vec_to_euler_xy(const Vec* v, s16* rot_x, s16* rot_y);
void mathutil_euler_to_vec(const S16Vec* rot, Vec* out, f32 len);

#endif
