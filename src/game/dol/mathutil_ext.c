/* mathutil_ext.c - the C helpers that follow the engine math library in main.dol
 * (0x8006F038-0x8006FCB4); see mathutil_ext.h. The sums of squares the original computes with
 * fmuls + fmadds are explicit fmaf (rounded once, as on the console; the game code is built with
 * -ffp-contract=off); the cross products are plain arithmetic (see the port notes). */
/* Subsystem document: docs/game/support.md */
/* clang-format off */
#include <float.h>
#include "game.h"
#include "dol/mathutil_ext.h"
#include "dol/mathutil.h"
#include "dol/main_data.h"
/* clang-format on */

/* Half the screen size the projections map to (main.dol .sdata 0x801A6618, 0x801A661C). */
static f32 s_screen_half_width = 320.0f;
static f32 s_screen_half_height = 224.0f;

/* Row `row` (first three elements) of `m` as a vector.
 * port: the console passes the rows to the vector routines in place ((Vec*)m[row]); the port copies
 * them so that no float array is accessed through a Vec. */
static inline Vec mtx_row(const Mtx m, s32 row) {
    Vec v;

    v.x = m[row][0];
    v.y = m[row][1];
    v.z = m[row][2];
    return v;
}

/* Writes v into the first three columns of row `row` of m; the fourth column stays. */
static inline void mtx_set_row(Mtx m, s32 row, const Vec* v) {
    m[row][0] = v->x;
    m[row][1] = v->y;
    m[row][2] = v->z;
}

/* Builds the view matrix in matrix A for a camera at eye looking at at, rolled by roll. */
/* @orig main 0x8006F038 */
void mathutil_mtxA_from_lookat_roll(const Vec* eye, const Vec* at, s16 roll) {
    f32 dx = eye->x - at->x;
    f32 dz = eye->z - at->z;
    f32 dy = at->y - eye->y;
    /* Pitch from the vertical offset over the horizontal distance. */
    s16 rot_x = mathutil_atan2(dy, mathutil_sqrt(ppc_fmadds(dz, dz, dx * dx)));
    /* Yaw from the horizontal offset. */
    s16 rot_y = mathutil_atan2(dx, dz);

    /* Roll, then the inverse pitch and yaw, then move eye to the origin. */
    mathutil_mtxA_from_rotate_z((s16)-roll);
    mathutil_mtxA_rotate_x((s16)-rot_x);
    mathutil_mtxA_rotate_y((s16)-rot_y);
    mathutil_mtxA_translate_neg(eye);
}

/* Builds the view matrix in matrix A for a camera at eye looking at at, without roll. */
/* @orig main 0x8006F120 */
void mathutil_mtxA_from_lookat(const Vec* eye, const Vec* at) {
    /* Pitch from the eye-to-target direction, yaw from the target-to-eye offset (the view's z axis). */
    f32 dx = eye->x - at->x;
    f32 dz = eye->z - at->z;
    f32 dy = at->y - eye->y;
    s16 rot_x = mathutil_atan2(dy, mathutil_sqrt(ppc_fmadds(dz, dz, dx * dx)));
    s16 rot_y = mathutil_atan2(dx, dz);

    mathutil_mtxA_from_rotate_x((s16)-rot_x);
    mathutil_mtxA_rotate_y((s16)-rot_y);
    mathutil_mtxA_translate_neg(eye);
}

/* The cross products use fused multiply-subtracts (fnmsubs), as on the console. */
/* @orig main 0x8006F1F0 */
void mathutil_mtxA_from_lookat_up(const Vec* eye, const Vec* up, const Vec* at) {
    Vec z;
    Vec y;
    Vec x;

    z.x = eye->x - at->x;
    z.y = eye->y - at->y;
    z.z = eye->z - at->z;
    if (0.0f == mathutil_vec_normalize_len(&z)) {
        mathutil_mtxA_from_translate(eye);
        return;
    }
    x.x = ppc_fnmsubs(up->z, z.y, up->y * z.z);
    x.y = ppc_fnmsubs(up->x, z.z, up->z * z.x);
    x.z = ppc_fnmsubs(up->y, z.x, up->x * z.y);
    if (0.0f == mathutil_vec_normalize_len(&x)) {
        mathutil_mtxA_from_translate(eye);
        return;
    }
    y.x = ppc_fnmsubs(z.z, x.y, z.y * x.z);
    y.y = ppc_fnmsubs(z.x, x.z, z.z * x.x);
    y.z = ppc_fnmsubs(z.y, x.x, z.x * x.y);
    if (0.0f == mathutil_vec_normalize_len(&y)) {
        mathutil_mtxA_from_translate(eye);
        return;
    }
    g_mtxa[0][0] = x.x;
    g_mtxa[0][1] = y.x;
    g_mtxa[0][2] = z.x;
    g_mtxa[0][3] = eye->x;
    g_mtxa[1][0] = x.y;
    g_mtxa[1][1] = y.y;
    g_mtxa[1][2] = z.y;
    g_mtxa[1][3] = eye->y;
    g_mtxa[2][0] = x.z;
    g_mtxa[2][1] = y.z;
    g_mtxa[2][2] = z.z;
    g_mtxa[2][3] = eye->z;
    mathutil_mtxA_rigid_invert();
}

/* Returns the yaw of matrix A: the angle of its z axis in the x-z plane (car.c uses it for the course angle). */
/* @orig main 0x8006F394 */
u16 mathutil_mtxA_get_yaw(void) {
    MtxPtr m = mathutil_scratch()->mtxa;
    Vec z;

    /* matrix A applied to (0, 0, 1) */
    z.x = m[0][2] * 1.0f;
    z.y = m[1][2] * 1.0f;
    z.z = m[2][2] * 1.0f;
    return (u16)mathutil_atan2(z.x, z.z);
}

/* Splits the rotation of matrix A into Y-X-Z Euler angles (yaw, pitch, roll); matrix A is left unchanged. */
/* @orig main 0x8006F3E4 */
void mathutil_mtxA_to_euler_yxz(s16* rot_y, s16* rot_x, s16* rot_z) {
    MtxPtr m;
    Vec up;
    Vec fwd;

    mathutil_mtxA_push();
    up.x = 0.0f;
    up.y = 1.0f;
    up.z = 0.0f;
    m = mathutil_scratch()->mtxa;
    /* matrix A applied to (0, 0, -1) */
    fwd.x = m[0][2] * -1.0f;
    fwd.y = m[1][2] * -1.0f;
    fwd.z = m[2][2] * -1.0f;
    mathutil_mtxA_tf_vec(&up, &up);
    /* pitch from the forward vector */
    *rot_x = mathutil_atan2(fwd.y, mathutil_sqrt(ppc_fmadds(fwd.z, fwd.z, fwd.x * fwd.x)));
    /* Yaw of the forward vector, turned by half a circle (0x8000). */
    *rot_y = (s16)(mathutil_atan2(fwd.x, fwd.z) - 0x8000);
    /* Undo yaw and pitch on the up vector; what is left is the roll. */
    mathutil_mtxA_from_rotate_y(*rot_y);
    mathutil_mtxA_rotate_x(*rot_x);
    mathutil_mtxA_rigid_inv_tf_vec(&up, &up);
    *rot_z = (s16)-mathutil_atan2(up.x, up.y);
    mathutil_mtxA_pop();
}

/* Like mathutil_mtxA_to_euler_yxz, with the angles in rot (x pitch, y yaw, z roll); matrix A is left unchanged. */
/* @orig main 0x8006F4E0 */
void mathutil_mtxA_to_euler(S16Vec* rot) {
    MtxPtr m;
    Vec fwd;
    Vec up;

    mathutil_mtxA_push();
    up.x = 0.0f;
    up.y = 1.0f;
    up.z = 0.0f;
    m = mathutil_scratch()->mtxa;
    /* matrix A applied to (0, 0, -1) */
    fwd.x = m[0][2] * -1.0f;
    fwd.y = m[1][2] * -1.0f;
    fwd.z = m[2][2] * -1.0f;
    mathutil_mtxA_tf_vec(&up, &up);
    /* pitch from the forward vector */
    rot->x = mathutil_atan2(fwd.y, mathutil_sqrt(ppc_fmadds(fwd.z, fwd.z, fwd.x * fwd.x)));
    /* yaw from the forward vector, offset by 0x8000 */
    rot->y = (s16)(mathutil_atan2(fwd.x, fwd.z) - 0x8000);
    mathutil_mtxA_from_rotate_y(rot->y);
    mathutil_mtxA_rotate_x(rot->x);
    /* undo yaw and pitch on the up vector to get roll */
    mathutil_mtxA_rigid_inv_tf_vec(&up, &up);
    rot->z = (s16)-mathutil_atan2(up.x, up.y);
    mathutil_mtxA_pop();
}

/* Splits the rotation of matrix A into Z-Y-X Euler angles; matrix A is left unchanged. */
/* @orig main 0x8006F5C4 */
void mathutil_mtxA_to_euler_zyx(s16* rot_z, s16* rot_y, s16* rot_x) {
    Vec x_axis;
    Vec y_axis;

    mathutil_mtxA_push();
    x_axis.y = 0.0f;
    x_axis.x = 1.0f;
    x_axis.z = 0.0f;
    y_axis.x = 0.0f;
    y_axis.y = 1.0f;
    y_axis.z = 0.0f;
    mathutil_mtxA_tf_vec(&x_axis, &x_axis);
    mathutil_mtxA_tf_vec(&y_axis, &y_axis);
    *rot_z = mathutil_atan2(x_axis.y, x_axis.x);
    *rot_y = (s16)-mathutil_atan2(x_axis.z, mathutil_sqrt(ppc_fmadds(x_axis.x, x_axis.x, x_axis.y * x_axis.y)));
    /* Undo the z and y rotations on the y axis; what is left is the x rotation. */
    mathutil_mtxA_from_rotate_z(*rot_z);
    mathutil_mtxA_rotate_y(*rot_y);
    mathutil_mtxA_rigid_inv_tf_vec(&y_axis, &y_axis);
    *rot_x = mathutil_atan2(y_axis.z, y_axis.y);
    mathutil_mtxA_pop();
}

/* Like mathutil_mtxA_to_euler_zyx, with the angles in rot; matrix A is left unchanged. */
/* @orig main 0x8006F6A8 */
void mathutil_mtxA_to_euler_zyx_v(S16Vec* rot) {
    Vec y_axis;
    Vec x_axis;

    mathutil_mtxA_push();
    x_axis.y = 0.0f;
    x_axis.x = 1.0f;
    x_axis.z = 0.0f;
    y_axis.x = 0.0f;
    y_axis.y = 1.0f;
    y_axis.z = 0.0f;
    mathutil_mtxA_tf_vec(&x_axis, &x_axis);
    mathutil_mtxA_tf_vec(&y_axis, &y_axis);
    /* The transformed x axis gives the Z and Y angles. */
    rot->z = mathutil_atan2(x_axis.y, x_axis.x);
    rot->y = (s16)-mathutil_atan2(x_axis.z, mathutil_sqrt(ppc_fmadds(x_axis.x, x_axis.x, x_axis.y * x_axis.y)));
    /* Rebuild a Z-then-Y rotation and transform y back to get the X angle. */
    mathutil_mtxA_from_rotate_z(rot->z);
    mathutil_mtxA_rotate_y(rot->y);
    mathutil_mtxA_rigid_inv_tf_vec(&y_axis, &y_axis);
    rot->x = mathutil_atan2(y_axis.z, y_axis.y);
    mathutil_mtxA_pop();
}

/* Sets the screen size of the point projections (kept as half width and half height): 640 x 480, changed by
 * screen_effect for scaled pictures. */
/* @orig main 0x8006F774 */
void mathutil_set_screen_size(f32 width, f32 height) {
    s_screen_half_width = width * 0.5f;
    s_screen_half_height = height * 0.5f;
}

/* The original compares |z| (single precision) with the double FLT_EPSILON (2^-23, exact in both). */
/* @orig main 0x8006F78C */
void mathutil_project_point(const Vec* in, Vec* out, f32 scale) {
    f32 k;

    mathutil_mtxA_tf_point(in, out);
    if (fabsf(out->z) > FLT_EPSILON) {
        k = s_screen_half_height / (out->z * scale);
        out->x = s_screen_half_width + -out->x * k;
        out->y = s_screen_half_height + out->y * k;
    } else {
        out->x = 10000.0f;
        out->y = 10000.0f;
    }
}

/* Projects a point through matrix A to screen pixels (scale: tangent of half the vertical field of view).
 * A point off screen or at depth zero gives (10000, 10000). */
/* @orig main 0x8006F828 */
void mathutil_project_point_on_screen(const Vec* in, Vec* out, f32 scale) {
    f32 k;

    mathutil_mtxA_tf_point(in, out);
    if (fabsf(out->z) > FLT_EPSILON) {
        k = s_screen_half_height / (out->z * scale);
        out->x = s_screen_half_width + -out->x * k;
        out->y = s_screen_half_height + out->y * k;
        if (out->x < 2.0f * s_screen_half_width && out->x > 0.0f && out->y < 2.0f * s_screen_half_height &&
            out->y > 0.0f) {
            return;
        }
    }
    out->x = 10000.0f;
    out->y = 10000.0f;
}

/* Projects a point through matrix A to normalized coordinates (scale: tangent of half the vertical field of
 * view; x is corrected by the screen aspect). Depth zero gives (10000, 10000). */
/* @orig main 0x8006F900 */
void mathutil_project_point_ndc(const Vec* in, Vec* out, f32 scale) {
    f32 k;

    mathutil_mtxA_tf_point(in, out);
    if (fabsf(out->z) > FLT_EPSILON) {
        k = -1.0f / (out->z * scale);
        out->x = k * (out->x * ((2.0f * s_screen_half_height) / (2.0f * s_screen_half_width)));
        out->y = out->y * k;
    } else {
        out->x = 10000.0f;
        out->y = 10000.0f;
    }
}

/* Blends the rotations of matrices a and b by t (quaternion slerp) into out; uses matrix A. */
/* @orig main 0x8006F9A4 */
void mathutil_mtx_slerp_sq(const Mtx a, const Mtx b, Mtx out, f32 t) {
    Quaternion q;
    Quaternion qb;
    Quaternion qa;

    mathutil_mtxA_from_mtx(a);
    mathutil_mtxA_to_quat(&qa);
    mathutil_mtxA_from_mtx(b);
    mathutil_mtxA_to_quat(&qb);
    mathutil_quat_slerp(&q, &qa, &qb, t);
    mathutil_mtxA_from_quat(&q);
    mathutil_mtxA_sq_to_mtx(out);
}

/* The rows: 0 and 1 interpolated, 2 = 0 x 1, 1 = 2 x 0, then all three normalised.
 * The cross products use fused multiply-subtracts (fnmsubs), as on the console. */
/* @orig main 0x8006FA24 */
void mathutil_mtx_lerp_rot(f32 t, const Mtx a, const Mtx b, Mtx out) {
    Vec va;
    Vec vb;
    Vec v;
    s32 i;

    va = mtx_row(a, 0);
    vb = mtx_row(b, 0);
    mathutil_vec_lerp(t, &va, &vb, &v);
    mtx_set_row(out, 0, &v);
    va = mtx_row(a, 1);
    vb = mtx_row(b, 1);
    mathutil_vec_lerp(t, &va, &vb, &v);
    mtx_set_row(out, 1, &v);
    out[2][0] = ppc_fnmsubs(out[0][2], out[1][1], out[0][1] * out[1][2]);
    out[2][1] = ppc_fnmsubs(out[0][0], out[1][2], out[0][2] * out[1][0]);
    out[2][2] = ppc_fnmsubs(out[0][1], out[1][0], out[0][0] * out[1][1]);
    out[1][0] = ppc_fnmsubs(out[2][2], out[0][1], out[2][1] * out[0][2]);
    out[1][1] = ppc_fnmsubs(out[2][0], out[0][2], out[2][2] * out[0][0]);
    out[1][2] = ppc_fnmsubs(out[2][1], out[0][0], out[2][0] * out[0][1]);
    for (i = 0; i < 3; i++) {
        v = mtx_row(out, i);
        mathutil_vec_normalize_len(&v);
        mtx_set_row(out, i, &v);
    }
}

/* The cross products use fused multiply-subtracts (fnmsubs), as on the console. */
/* @orig main 0x8006FB20 */
void mathutil_mtxA_lerp_rot(f32 t, const Mtx m) {
    MtxPtr a = g_mtxa;
    Vec va;
    Vec vb;
    Vec v;
    s32 i;

    va = mtx_row(a, 0);
    vb = mtx_row(m, 0);
    mathutil_vec_lerp(t, &va, &vb, &v);
    mtx_set_row(a, 0, &v);
    va = mtx_row(a, 1);
    vb = mtx_row(m, 1);
    mathutil_vec_lerp(t, &va, &vb, &v);
    mtx_set_row(a, 1, &v);
    a[2][0] = ppc_fnmsubs(a[0][2], a[1][1], a[0][1] * a[1][2]);
    a[2][1] = ppc_fnmsubs(a[0][0], a[1][2], a[0][2] * a[1][0]);
    a[2][2] = ppc_fnmsubs(a[0][1], a[1][0], a[0][0] * a[1][1]);
    a[1][0] = ppc_fnmsubs(a[2][2], a[0][1], a[2][1] * a[0][2]);
    a[1][1] = ppc_fnmsubs(a[2][0], a[0][2], a[2][2] * a[0][0]);
    a[1][2] = ppc_fnmsubs(a[2][1], a[0][0], a[2][0] * a[0][1]);
    for (i = 0; i < 3; i++) {
        v = mtx_row(a, i);
        mathutil_vec_normalize_len(&v);
        mtx_set_row(a, i, &v);
    }
}

/* Hand-written assembly. The characters are compared as unsigned bytes.
 * port: the console only stops at a terminator from the second character on, so for two empty
 * strings it goes on comparing the bytes that follow them; the port stops at the terminator (two
 * empty strings are equal). */
/* @orig main 0x8006FC1C */
BOOL str_equal(const char* a, const char* b) {
    const u8* pa = (const u8*)a;
    const u8* pb = (const u8*)b;

    for (;;) {
        if (*pa != *pb) {
            return FALSE;
        }
        if (*pa == 0) {
            return TRUE;
        }
        pa++;
        pb++;
    }
}

/* Hand-written assembly; see str_equal. FALSE for n = 0, TRUE when the first `n` characters (up to
 * a terminator) are equal.
 * port: the console only stops at a terminator from the second character on (see str_equal). */
/* @orig main 0x8006FC5C */
BOOL str_equal_n(const char* a, const char* b, u32 n) {
    const u8* pa = (const u8*)a;
    const u8* pb = (const u8*)b;

    if (n == 0) {
        return FALSE;
    }
    for (;;) {
        if (*pa != *pb) {
            return FALSE;
        }
        if (--n == 0) {
            return TRUE;
        }
        if (*pa == 0) {
            return TRUE;
        }
        pa++;
        pb++;
    }
}
