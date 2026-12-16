/* util.c - small helpers of the AV engine (main.dol 0x80007CDC-0x80007F6C, 0x80008BA8-0x80008E33); see
 * util.h. */
/* Subsystem document: docs/game/support.md */
/* clang-format off */
#include "game.h"
#include "dol/util.h"
#include "dol/main_data.h"
#include "dol/mathutil.h"
#include "dol/lcmem.h"
/* clang-format on */

/* Whether `f` is an infinity or a NaN (all exponent bits set; the original tests the bits). */
static BOOL util_f32_is_not_finite(f32 f) {
    u32 bits;

    memcpy(&bits, &f, sizeof(bits));
    return (bits & 0x7F800000u) == 0x7F800000u;
}

/* TRUE if a component of `v` is infinite or NaN. */
/* @orig main 0x80007CDC */
BOOL vec_is_not_finite(const Vec* v) {
    return util_f32_is_not_finite(v->x) || util_f32_is_not_finite(v->y) || util_f32_is_not_finite(v->z);
}

/* TRUE if an element of `m` is infinite or NaN (tested row by row in the 3x3 part, then the
 * translation column). */
/* @orig main 0x80007D58 */
BOOL mtx_is_not_finite(const Mtx m) {
    return util_f32_is_not_finite(m[0][0]) || util_f32_is_not_finite(m[0][1]) || util_f32_is_not_finite(m[0][2]) ||
           util_f32_is_not_finite(m[1][0]) || util_f32_is_not_finite(m[1][1]) || util_f32_is_not_finite(m[1][2]) ||
           util_f32_is_not_finite(m[2][0]) || util_f32_is_not_finite(m[2][1]) || util_f32_is_not_finite(m[2][2]) ||
           util_f32_is_not_finite(m[0][3]) || util_f32_is_not_finite(m[1][3]) || util_f32_is_not_finite(m[2][3]);
}

/* memcpy that uses the fast copies of main.dol when `dst` and `src` are both 4-byte aligned (word
 * copy) or 32-byte aligned (copy through the locked cache). */
/* @orig main 0x80008BA8 */
void mem_copy_fast(void* dst, const void* src, u32 size) {
    uintptr_t align = (uintptr_t)dst | (uintptr_t)src;

    if (align & 3) {
        memcpy(dst, src, size);
    } else if (align & 31) {
        lcmem_copy_words(dst, src, size);
    } else {
        lcmem_copy(dst, src, size);
    }
}

/* memset that uses the locked-cache fill of main.dol when `dst` is 32-byte aligned. */
/* @orig main 0x80008BEC */
void mem_set_fast(void* dst, s32 value, u32 size) {
    if (((uintptr_t)dst & 31) == 0) {
        lcmem_fill(dst, (u8)value, size);
    } else {
        memset(dst, (u8)value, size);
    }
}

/* Matrix A = the matrix that places an object (a camera) at `pos` looking along `dir` with `up` as up
 * direction: columns x = up x z, y = z x x, z = -dir (normalised), translation `pos`. When a direction
 * degenerates (zero length) matrix A becomes the translation by `pos` only. */
/* @orig main 0x80008C20 */
void mtxa_from_pos_dir_up(const Vec* pos, const Vec* up, const Vec* dir) {
    Vec z;
    Vec y;
    Vec x;

    z.x = -dir->x;
    z.y = -dir->y;
    z.z = -dir->z;
    if (0.0f == mathutil_vec_normalize_len(&z)) {
        mathutil_mtxA_from_translate(pos);
        return;
    }
    /* the cross products use fused multiply-subtracts (fnmsubs: -(a * c - b), rounded once) */
    x.x = -fmaf(up->z, z.y, -(up->y * z.z));
    x.y = -fmaf(up->x, z.z, -(up->z * z.x));
    x.z = -fmaf(up->y, z.x, -(up->x * z.y));
    if (0.0f == mathutil_vec_normalize_len(&x)) {
        mathutil_mtxA_from_translate(pos);
        return;
    }
    y.x = -fmaf(z.z, x.y, -(z.y * x.z));
    y.y = -fmaf(z.x, x.z, -(z.z * x.x));
    y.z = -fmaf(z.y, x.x, -(z.x * x.y));
    if (0.0f == mathutil_vec_normalize_len(&y)) {
        mathutil_mtxA_from_translate(pos);
        return;
    }
    g_mtxa[0][0] = x.x;
    g_mtxa[0][1] = y.x;
    g_mtxa[0][2] = z.x;
    g_mtxa[0][3] = pos->x;
    g_mtxa[1][0] = x.y;
    g_mtxa[1][1] = y.y;
    g_mtxa[1][2] = z.y;
    g_mtxa[1][3] = pos->y;
    g_mtxa[2][0] = x.z;
    g_mtxa[2][1] = y.z;
    g_mtxa[2][2] = z.z;
    g_mtxa[2][3] = pos->z;
}

/* `out` = the rotation between those of `a` and `b` at `t` (0: a, 1: b), interpolated as quaternions
 * (no translation). Leaves matrix A = `b`. */
/* @orig main 0x80008DB4 */
void mtx_slerp_rotation(const Mtx a, const Mtx b, Mtx out, f32 t) {
    Quaternion q;
    Quaternion qb;
    Quaternion qa;

    mathutil_mtxA_from_mtx(a);
    mathutil_mtxA_to_quat(&qa);
    mathutil_mtxA_from_mtx(b);
    mathutil_mtxA_to_quat(&qb);
    mathutil_quat_slerp(&q, &qa, &qb, t); /* slerp */
    PSMTXQuat(out, &q);
}

/* Empty (a debug function compiled out of the retail game); main.rel live_camera.c calls it with a
 * pointer. */
/* @orig main 0x80008E30 */
void debug_nop(const void* arg) {
    (void)arg;
}
