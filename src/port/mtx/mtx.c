/* Matrix / vector library (the SDK's MTX/VEC API) in plain C. The console versions used paired
 * singles; results agree to float rounding. */
#include <math.h>

#include "dolphin/mtx.h"
#include "../../../third_party/gekko_estimates/gekko_estimates.h"
#ifdef __APPLE__
#include "fused_apple.h"
#endif

void C_MTXIdentity(Mtx m) {
    m[0][0] = 1.0f; m[0][1] = 0.0f; m[0][2] = 0.0f; m[0][3] = 0.0f;
    m[1][0] = 0.0f; m[1][1] = 1.0f; m[1][2] = 0.0f; m[1][3] = 0.0f;
    m[2][0] = 0.0f; m[2][1] = 0.0f; m[2][2] = 1.0f; m[2][3] = 0.0f;
}

void C_MTXCopy(const Mtx src, Mtx dst) {
    if (src == (const f32(*)[4])dst) return;
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 4; c++) dst[r][c] = src[r][c];
}

void C_MTXConcat(const Mtx a, const Mtx b, Mtx ab) {
    Mtx t;
    for (int r = 0; r < 3; r++) {
        t[r][0] = a[r][0] * b[0][0] + a[r][1] * b[1][0] + a[r][2] * b[2][0];
        t[r][1] = a[r][0] * b[0][1] + a[r][1] * b[1][1] + a[r][2] * b[2][1];
        t[r][2] = a[r][0] * b[0][2] + a[r][1] * b[1][2] + a[r][2] * b[2][2];
        t[r][3] = a[r][0] * b[0][3] + a[r][1] * b[1][3] + a[r][2] * b[2][3] + a[r][3];
    }
    C_MTXCopy((const f32(*)[4])t, ab);
}

u32 C_MTXInverse(const Mtx src, Mtx inv) {
    const f32 det = src[0][0] * src[1][1] * src[2][2] + src[0][1] * src[1][2] * src[2][0] +
                    src[0][2] * src[1][0] * src[2][1] - src[2][0] * src[1][1] * src[0][2] -
                    src[1][0] * src[0][1] * src[2][2] - src[0][0] * src[2][1] * src[1][2];
    if (det == 0.0f) return 0;
    const f32 d = 1.0f / det;
    Mtx t;
    t[0][0] = (src[1][1] * src[2][2] - src[2][1] * src[1][2]) * d;
    t[0][1] = -(src[0][1] * src[2][2] - src[2][1] * src[0][2]) * d;
    t[0][2] = (src[0][1] * src[1][2] - src[1][1] * src[0][2]) * d;
    t[1][0] = -(src[1][0] * src[2][2] - src[2][0] * src[1][2]) * d;
    t[1][1] = (src[0][0] * src[2][2] - src[2][0] * src[0][2]) * d;
    t[1][2] = -(src[0][0] * src[1][2] - src[1][0] * src[0][2]) * d;
    t[2][0] = (src[1][0] * src[2][1] - src[2][0] * src[1][1]) * d;
    t[2][1] = -(src[0][0] * src[2][1] - src[2][0] * src[0][1]) * d;
    t[2][2] = (src[0][0] * src[1][1] - src[1][0] * src[0][1]) * d;
    for (int r = 0; r < 3; r++)
        t[r][3] = -t[r][0] * src[0][3] - t[r][1] * src[1][3] - t[r][2] * src[2][3];
    C_MTXCopy((const f32(*)[4])t, inv);
    return 1;
}

void C_MTXTranspose(const Mtx src, Mtx xpose) {
    Mtx t;
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++) t[r][c] = src[c][r];
    t[0][3] = t[1][3] = t[2][3] = 0.0f;
    C_MTXCopy((const f32(*)[4])t, xpose);
}

void C_MTXScale(Mtx m, f32 xs, f32 ys, f32 zs) {
    C_MTXIdentity(m);
    m[0][0] = xs;
    m[1][1] = ys;
    m[2][2] = zs;
}

void C_MTXTrans(Mtx m, f32 xt, f32 yt, f32 zt) {
    C_MTXIdentity(m);
    m[0][3] = xt;
    m[1][3] = yt;
    m[2][3] = zt;
}

void C_MTXRotRad(Mtx m, char axis, f32 rad) {
    const f32 s = sinf(rad), c = cosf(rad);
    C_MTXIdentity(m);
    switch (axis) {
        case 'x': case 'X':
            m[1][1] = c; m[1][2] = -s; m[2][1] = s; m[2][2] = c;
            break;
        case 'y': case 'Y':
            m[0][0] = c; m[0][2] = s; m[2][0] = -s; m[2][2] = c;
            break;
        case 'z': case 'Z':
            m[0][0] = c; m[0][1] = -s; m[1][0] = s; m[1][1] = c;
            break;
        default:
            break;
    }
}

void C_MTXQuat(Mtx m, const Quaternion* q) {
    const f32 n = q->x * q->x + q->y * q->y + q->z * q->z + q->w * q->w;
    const f32 s = n > 0.0f ? 2.0f / n : 0.0f;
    const f32 xs = q->x * s, ys = q->y * s, zs = q->z * s;
    const f32 wx = q->w * xs, wy = q->w * ys, wz = q->w * zs;
    const f32 xx = q->x * xs, xy = q->x * ys, xz = q->x * zs;
    const f32 yy = q->y * ys, yz = q->y * zs, zz = q->z * zs;
    m[0][0] = 1.0f - (yy + zz); m[0][1] = xy - wz; m[0][2] = xz + wy; m[0][3] = 0.0f;
    m[1][0] = xy + wz; m[1][1] = 1.0f - (xx + zz); m[1][2] = yz - wx; m[1][3] = 0.0f;
    m[2][0] = xz - wy; m[2][1] = yz + wx; m[2][2] = 1.0f - (xx + yy); m[2][3] = 0.0f;
}

/* The console's PSMTXQuat (main.dol 0x80015B78; util.c's mtx_slerp_rotation, used by the collision code and the
 * cameras): s = 2 / |q|^2 from the reciprocal estimate fres refined by one Newton step, the products rounded and the
 * multiply-adds fused lane by lane as its paired-single instructions do, so that the matrix is the console's to the
 * last bit (docs/FLOATS.md). fmaf is exact with or without FMA instructions; nothing here may be contracted
 * by the compiler. */
#pragma STDC FP_CONTRACT OFF
void PSMTXQuat(Mtx m, const Quaternion* q) {
    const f32 x = q->x, y = q->y, z = q->z, w = q->w;
    const f32 xx = x * x, yy = y * y, zz = z * z; /* ps_mul (x, y)^2; ps_mul (z, w)^2 */
    const f32 yw = y * w, xw = x * w, zw = z * w; /* ps_muls1 (y, x) * w; ps_muls1 (z, w) * w */
    const f32 zz_xx = fmaf(z, z, xx);              /* ps_madd: (z * z + xx, w * w + yy) */
    const f32 ww_yy = fmaf(w, w, yy);
    const f32 n = zz_xx + ww_yy;           /* ps_sum0 */
    const f32 est = (f32)gekko_fres(n);    /* fres (a float) */
    const f32 t = -fmaf(n, est, -2.0f);    /* ps_nmsub: 2 - n * est */
    const f32 s = (est * t) * 2.0f;        /* ps_mul, fmuls */
    const f32 xz_yw = fmaf(x, z, yw);      /* ps_madds0: (x * z + yw, y * z + xw) */
    const f32 yz_xw = fmaf(y, z, xw);

    m[0][0] = -fmaf(zz + yy, s, -1.0f); /* ps_sum1, then ps_nmsub: 1 - (zz + yy) * s */
    m[0][1] = fmaf(x, y, -zw) * s;      /* ps_msub */
    m[0][2] = xz_yw * s;
    m[0][3] = 0.0f;
    m[1][0] = fmaf(x, y, zw) * s; /* ps_madd */
    m[1][1] = -fmaf(zz_xx, s, -1.0f);
    m[1][2] = -fmaf(xw, 2.0f, -yz_xw) * s; /* ps_nmsub: yz_xw - 2 * xw */
    m[1][3] = 0.0f;
    m[2][0] = -fmaf(yw, 2.0f, -xz_yw) * s;
    m[2][1] = yz_xw * s;
    m[2][2] = -fmaf(xx + yy, s, -1.0f); /* ps_sum0 */
    m[2][3] = 0.0f;
}
#pragma STDC FP_CONTRACT DEFAULT

void C_MTXLookAt(Mtx m, const Vec* camPos, const Vec* camUp, const Vec* target) {
    Vec look, right, up;
    look.x = camPos->x - target->x;
    look.y = camPos->y - target->y;
    look.z = camPos->z - target->z;
    C_VECNormalize(&look, &look);
    C_VECCrossProduct(camUp, &look, &right);
    C_VECNormalize(&right, &right);
    C_VECCrossProduct(&look, &right, &up);
    m[0][0] = right.x; m[0][1] = right.y; m[0][2] = right.z;
    m[0][3] = -(camPos->x * right.x + camPos->y * right.y + camPos->z * right.z);
    m[1][0] = up.x; m[1][1] = up.y; m[1][2] = up.z;
    m[1][3] = -(camPos->x * up.x + camPos->y * up.y + camPos->z * up.z);
    m[2][0] = look.x; m[2][1] = look.y; m[2][2] = look.z;
    m[2][3] = -(camPos->x * look.x + camPos->y * look.y + camPos->z * look.z);
}

void C_MTXMultVec(const Mtx m, const Vec* src, Vec* dst) {
    Vec t;
    t.x = m[0][0] * src->x + m[0][1] * src->y + m[0][2] * src->z + m[0][3];
    t.y = m[1][0] * src->x + m[1][1] * src->y + m[1][2] * src->z + m[1][3];
    t.z = m[2][0] * src->x + m[2][1] * src->y + m[2][2] * src->z + m[2][3];
    *dst = t;
}

/* ---- projections ------------------------------------------------------------------------------ */

void C_MTXFrustum(Mtx44 m, f32 t, f32 b, f32 l, f32 r, f32 n, f32 f) {
    const f32 rl = 1.0f / (r - l), tb = 1.0f / (t - b), fn = 1.0f / (f - n);
    m[0][0] = 2.0f * n * rl; m[0][1] = 0.0f; m[0][2] = (r + l) * rl; m[0][3] = 0.0f;
    m[1][0] = 0.0f; m[1][1] = 2.0f * n * tb; m[1][2] = (t + b) * tb; m[1][3] = 0.0f;
    m[2][0] = 0.0f; m[2][1] = 0.0f; m[2][2] = -n * fn; m[2][3] = -(f * n) * fn;
    m[3][0] = 0.0f; m[3][1] = 0.0f; m[3][2] = -1.0f; m[3][3] = 0.0f;
}

void C_MTXPerspective(Mtx44 m, f32 fovY, f32 aspect, f32 n, f32 f) {
    const f32 angle = fovY * 0.5f * (3.14159265358979323846f / 180.0f);
    const f32 cot = 1.0f / tanf(angle);
    const f32 fn = 1.0f / (f - n);
    m[0][0] = cot / aspect; m[0][1] = 0.0f; m[0][2] = 0.0f; m[0][3] = 0.0f;
    m[1][0] = 0.0f; m[1][1] = cot; m[1][2] = 0.0f; m[1][3] = 0.0f;
    m[2][0] = 0.0f; m[2][1] = 0.0f; m[2][2] = -n * fn; m[2][3] = -(f * n) * fn;
    m[3][0] = 0.0f; m[3][1] = 0.0f; m[3][2] = -1.0f; m[3][3] = 0.0f;
}

void C_MTXOrtho(Mtx44 m, f32 t, f32 b, f32 l, f32 r, f32 n, f32 f) {
    const f32 rl = 1.0f / (r - l), tb = 1.0f / (t - b), fn = 1.0f / (f - n);
    m[0][0] = 2.0f * rl; m[0][1] = 0.0f; m[0][2] = 0.0f; m[0][3] = -(r + l) * rl;
    m[1][0] = 0.0f; m[1][1] = 2.0f * tb; m[1][2] = 0.0f; m[1][3] = -(t + b) * tb;
    m[2][0] = 0.0f; m[2][1] = 0.0f; m[2][2] = -1.0f * fn; m[2][3] = -f * fn;
    m[3][0] = 0.0f; m[3][1] = 0.0f; m[3][2] = 0.0f; m[3][3] = 1.0f;
}

void C_MTXLightFrustum(Mtx m, f32 t, f32 b, f32 l, f32 r, f32 n, f32 scaleS, f32 scaleT, f32 transS, f32 transT) {
    const f32 rl = 1.0f / (r - l), tb = 1.0f / (t - b);
    m[0][0] = (2.0f * n * rl) * scaleS; m[0][1] = 0.0f;
    m[0][2] = ((r + l) * rl) * scaleS - transS; m[0][3] = 0.0f;
    m[1][0] = 0.0f; m[1][1] = (2.0f * n * tb) * scaleT;
    m[1][2] = ((t + b) * tb) * scaleT - transT; m[1][3] = 0.0f;
    m[2][0] = 0.0f; m[2][1] = 0.0f; m[2][2] = -1.0f; m[2][3] = 0.0f;
}

void C_MTXLightPerspective(Mtx m, f32 fovY, f32 aspect, f32 scaleS, f32 scaleT, f32 transS, f32 transT) {
    const f32 angle = fovY * 0.5f * (3.14159265358979323846f / 180.0f);
    const f32 cot = 1.0f / tanf(angle);
    m[0][0] = (cot / aspect) * scaleS; m[0][1] = 0.0f; m[0][2] = -transS; m[0][3] = 0.0f;
    m[1][0] = 0.0f; m[1][1] = cot * scaleT; m[1][2] = -transT; m[1][3] = 0.0f;
    m[2][0] = 0.0f; m[2][1] = 0.0f; m[2][2] = -1.0f; m[2][3] = 0.0f;
}

void C_MTXLightOrtho(Mtx m, f32 t, f32 b, f32 l, f32 r, f32 scaleS, f32 scaleT, f32 transS, f32 transT) {
    const f32 rl = 1.0f / (r - l), tb = 1.0f / (t - b);
    m[0][0] = 2.0f * rl * scaleS; m[0][1] = 0.0f; m[0][2] = 0.0f;
    m[0][3] = (-(r + l) * rl) * scaleS + transS;
    m[1][0] = 0.0f; m[1][1] = 2.0f * tb * scaleT; m[1][2] = 0.0f;
    m[1][3] = (-(t + b) * tb) * scaleT + transT;
    m[2][0] = 0.0f; m[2][1] = 0.0f; m[2][2] = 0.0f; m[2][3] = 1.0f;
}

/* ---- vectors ---------------------------------------------------------------------------------- */

void C_VECAdd(const Vec* a, const Vec* b, Vec* ab) {
    ab->x = a->x + b->x;
    ab->y = a->y + b->y;
    ab->z = a->z + b->z;
}

void C_VECSubtract(const Vec* a, const Vec* b, Vec* a_b) {
    a_b->x = a->x - b->x;
    a_b->y = a->y - b->y;
    a_b->z = a->z - b->z;
}

void C_VECScale(const Vec* src, Vec* dst, f32 scale) {
    dst->x = src->x * scale;
    dst->y = src->y * scale;
    dst->z = src->z * scale;
}

void C_VECNormalize(const Vec* src, Vec* unit) {
    const f32 mag = sqrtf(src->x * src->x + src->y * src->y + src->z * src->z);
    const f32 inv = mag > 0.0f ? 1.0f / mag : 0.0f;
    unit->x = src->x * inv;
    unit->y = src->y * inv;
    unit->z = src->z * inv;
}

f32 C_VECMag(const Vec* v) { return sqrtf(v->x * v->x + v->y * v->y + v->z * v->z); }

f32 C_VECDotProduct(const Vec* a, const Vec* b) { return a->x * b->x + a->y * b->y + a->z * b->z; }

void C_VECCrossProduct(const Vec* a, const Vec* b, Vec* axb) {
    Vec t;
    t.x = a->y * b->z - a->z * b->y;
    t.y = a->z * b->x - a->x * b->z;
    t.z = a->x * b->y - a->y * b->x;
    *axb = t;
}
