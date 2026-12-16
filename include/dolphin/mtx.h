/* Matrix / vector library (SDK MTX). Implemented in plain C by src/port. */
#ifndef DOLPHIN_MTX_H
#define DOLPHIN_MTX_H

#include "dolphin/types.h"

DOLPHIN_EXTERN_C_BEGIN

typedef f32 Mtx[3][4];
typedef f32 Mtx44[4][4];
typedef f32 (*MtxPtr)[4];

typedef struct Vec {
    f32 x, y, z;
} Vec;

typedef struct S16Vec {
    s16 x, y, z;
} S16Vec;

typedef struct Quaternion {
    f32 x, y, z, w;
} Quaternion;

void C_MTXIdentity(Mtx m);
void C_MTXCopy(const Mtx src, Mtx dst);
void C_MTXConcat(const Mtx a, const Mtx b, Mtx ab);
u32 C_MTXInverse(const Mtx src, Mtx inv);
void C_MTXTranspose(const Mtx src, Mtx xpose);
void C_MTXScale(Mtx m, f32 xs, f32 ys, f32 zs);
void C_MTXTrans(Mtx m, f32 xt, f32 yt, f32 zt);
void C_MTXRotRad(Mtx m, char axis, f32 rad);
void C_MTXQuat(Mtx m, const Quaternion* q);
/* The console's paired-single PSMTXQuat (the version the game links), computed as on the console to the last bit
 * (its reciprocal estimate fres and fused multiply-adds; docs/FLOATS.md). */
void PSMTXQuat(Mtx m, const Quaternion* q);
void C_MTXLookAt(Mtx m, const Vec* camPos, const Vec* camUp, const Vec* target);
void C_MTXMultVec(const Mtx m, const Vec* src, Vec* dst);

void C_MTXFrustum(Mtx44 m, f32 t, f32 b, f32 l, f32 r, f32 n, f32 f);
void C_MTXPerspective(Mtx44 m, f32 fovY, f32 aspect, f32 n, f32 f);
void C_MTXOrtho(Mtx44 m, f32 t, f32 b, f32 l, f32 r, f32 n, f32 f);

void C_MTXLightFrustum(Mtx m, f32 t, f32 b, f32 l, f32 r, f32 n, f32 scaleS, f32 scaleT, f32 transS, f32 transT);
void C_MTXLightPerspective(Mtx m, f32 fovY, f32 aspect, f32 scaleS, f32 scaleT, f32 transS, f32 transT);
void C_MTXLightOrtho(Mtx m, f32 t, f32 b, f32 l, f32 r, f32 scaleS, f32 scaleT, f32 transS, f32 transT);

void C_VECAdd(const Vec* a, const Vec* b, Vec* ab);
void C_VECSubtract(const Vec* a, const Vec* b, Vec* a_b);
void C_VECScale(const Vec* src, Vec* dst, f32 scale);
void C_VECNormalize(const Vec* src, Vec* unit);
f32 C_VECMag(const Vec* v);
f32 C_VECDotProduct(const Vec* a, const Vec* b);
void C_VECCrossProduct(const Vec* a, const Vec* b, Vec* axb);

/* The console library had paired-single versions with the same behaviour (PSMTXQuat: see above). */
#define PSMTXIdentity C_MTXIdentity
#define PSMTXCopy C_MTXCopy
#define PSMTXConcat C_MTXConcat
#define PSMTXInverse C_MTXInverse
#define PSMTXTranspose C_MTXTranspose
#define PSMTXScale C_MTXScale
#define PSMTXTrans C_MTXTrans
#define PSMTXRotRad C_MTXRotRad
#define PSMTXMultVec C_MTXMultVec
#define PSVECAdd C_VECAdd
#define PSVECSubtract C_VECSubtract
#define PSVECScale C_VECScale
#define PSVECNormalize C_VECNormalize
#define PSVECMag C_VECMag
#define PSVECDotProduct C_VECDotProduct
#define PSVECCrossProduct C_VECCrossProduct

#define MTXIdentity C_MTXIdentity
#define MTXCopy C_MTXCopy
#define MTXConcat C_MTXConcat
#define MTXInverse C_MTXInverse
#define MTXScale C_MTXScale
#define MTXTrans C_MTXTrans
#define MTXQuat PSMTXQuat
#define MTXOrtho C_MTXOrtho
#define MTXPerspective C_MTXPerspective
#define MTXFrustum C_MTXFrustum
#define MTXLightOrtho C_MTXLightOrtho
#define MTXLightPerspective C_MTXLightPerspective
#define MTXLightFrustum C_MTXLightFrustum

DOLPHIN_EXTERN_C_END

#endif
