/*
 * GX graphics API as used by the game. Implemented natively by src/render (Vulkan / OpenGL);
 * there is no GameCube GPU behind it. Enum values follow the original API because the game
 * stores them in its data.
 *
 * Byte order contract (differs from the console, where everything was big-endian):
 *  - Vertex arrays (GXSetArray) and display lists (GXCallDisplayList, GXBeginDisplayList) are in
 *    HOST byte order. Model loaders convert the big-endian data of model files when they load them.
 *  - Texture images (GXInitTexObj*) and palettes (GXInitTlutObj) are in the original GX texel
 *    formats as byte streams, i.e. 16-bit texels/colours big-endian, exactly as stored in TPL files.
 *    Game code that builds textures at run time writes them in that format.
 *  - GXCopyTex destinations are identity handles: the copy stays on the GPU and a later
 *    GXInitTexObj on the same address samples it. Nothing is written to the destination memory unless the game
 *    reads the copy back with GXPortCopyToMemory (a port extension, at the end of this file): then the copy is
 *    written there in its GX texel format and tile layout, 16-bit texels big-endian, as the console's copy writes it.
 */
#ifndef DOLPHIN_GX_H
#define DOLPHIN_GX_H

#include "dolphin/types.h"
#include "dolphin/mtx.h"

DOLPHIN_EXTERN_C_BEGIN

typedef u8 GXBool;
#define GX_TRUE 1
#define GX_FALSE 0
#define GX_ENABLE 1
#define GX_DISABLE 0

/* ---- basic value types ---------------------------------------------------------------- */

typedef struct GXColor {
    u8 r, g, b, a;
} GXColor;

typedef struct GXColorS10 {
    s16 r, g, b, a;
} GXColorS10;

/* Opaque objects. Their contents belong to the renderer; game code only passes them around,
 * so the sizes are free to differ from the original console library.
 * FZGX_CONSOLE_LAYOUT (defined only by the layout tools, tools/test/state_log.py, for the 32-bit console target): the
 * console library's sizes and alignments, so that the offsets of game structures holding these objects come out as
 * on the console. */
#ifdef FZGX_CONSOLE_LAYOUT
typedef struct GXTexObj {
    u32 dummy[8];
} GXTexObj; /* 0x20 */

typedef struct GXTlutObj {
    u32 dummy[3];
} GXTlutObj; /* 0xC */

typedef struct GXLightObj {
    u32 dummy[16];
} GXLightObj; /* 0x40 */

typedef struct GXFifoObj {
    u32 dummy[32];
} GXFifoObj; /* 0x80 */

typedef struct GXTexRegion {
    u32 dummy[4];
} GXTexRegion; /* 0x10 */

typedef struct GXTlutRegion {
    u32 dummy[4];
} GXTlutRegion; /* 0x10 */
#else
typedef struct GXTexObj {
    u64 opaque[8];
} GXTexObj;

typedef struct GXTlutObj {
    u64 opaque[3];
} GXTlutObj;

typedef struct GXLightObj {
    u64 opaque[8];
} GXLightObj;

typedef struct GXFifoObj {
    u64 opaque[16];
} GXFifoObj;

typedef struct GXTexRegion {
    u64 opaque[4];
} GXTexRegion;

typedef struct GXTlutRegion {
    u64 opaque[2];
} GXTlutRegion;
#endif

/* ---- render modes ----------------------------------------------------------------------- */

typedef enum GXTvMode { /* VI TV mode, see vi.h */
    GX_TV_DUMMY
} GXTvMode;

typedef enum GXAnisotropy {
    GX_ANISO_1,
    GX_ANISO_2,
    GX_ANISO_4,
    GX_MAX_ANISOTROPY
} GXAnisotropy;

typedef struct GXRenderModeObj {
    u32 viTVmode;    /* VITVMode */
    u16 fbWidth;
    u16 efbHeight;
    u16 xfbHeight;
    u16 viXOrigin;
    u16 viYOrigin;
    u16 viWidth;
    u16 viHeight;
    u32 xFBmode;     /* VIXFBMode */
    u8 field_rendering;
    u8 aa;
    u8 sample_pattern[12][2];
    u8 vfilter[7];
} GXRenderModeObj;

extern GXRenderModeObj GXNtsc240Ds;
extern GXRenderModeObj GXNtsc240DsAa;
extern GXRenderModeObj GXNtsc240Int;
extern GXRenderModeObj GXNtsc240IntAa;
extern GXRenderModeObj GXNtsc480IntDf;
extern GXRenderModeObj GXNtsc480Int;
extern GXRenderModeObj GXNtsc480IntAa;
extern GXRenderModeObj GXNtsc480Prog;
extern GXRenderModeObj GXNtsc480ProgAa;
extern GXRenderModeObj GXMpal480IntDf;
extern GXRenderModeObj GXPal528IntDf;
extern GXRenderModeObj GXEurgb60Hz480IntDf;

/* ---- vertex format ---------------------------------------------------------------------- */

typedef enum GXPrimitive {
    GX_POINTS = 0xB8,
    GX_LINES = 0xA8,
    GX_LINESTRIP = 0xB0,
    GX_TRIANGLES = 0x90,
    GX_TRIANGLESTRIP = 0x98,
    GX_TRIANGLEFAN = 0xA0,
    GX_QUADS = 0x80
} GXPrimitive;

typedef enum GXVtxFmt {
    GX_VTXFMT0,
    GX_VTXFMT1,
    GX_VTXFMT2,
    GX_VTXFMT3,
    GX_VTXFMT4,
    GX_VTXFMT5,
    GX_VTXFMT6,
    GX_VTXFMT7,
    GX_MAX_VTXFMT
} GXVtxFmt;

typedef enum GXAttr {
    GX_VA_PNMTXIDX = 0,
    GX_VA_TEX0MTXIDX,
    GX_VA_TEX1MTXIDX,
    GX_VA_TEX2MTXIDX,
    GX_VA_TEX3MTXIDX,
    GX_VA_TEX4MTXIDX,
    GX_VA_TEX5MTXIDX,
    GX_VA_TEX6MTXIDX,
    GX_VA_TEX7MTXIDX,
    GX_VA_POS = 9,
    GX_VA_NRM,
    GX_VA_CLR0,
    GX_VA_CLR1,
    GX_VA_TEX0,
    GX_VA_TEX1,
    GX_VA_TEX2,
    GX_VA_TEX3,
    GX_VA_TEX4,
    GX_VA_TEX5,
    GX_VA_TEX6,
    GX_VA_TEX7,
    GX_POS_MTX_ARRAY,
    GX_NRM_MTX_ARRAY,
    GX_TEX_MTX_ARRAY,
    GX_LIGHT_ARRAY,
    GX_VA_NBT,
    GX_VA_MAX_ATTR,
    GX_VA_NULL = 0xFF
} GXAttr;

typedef enum GXAttrType {
    GX_NONE,
    GX_DIRECT,
    GX_INDEX8,
    GX_INDEX16
} GXAttrType;

typedef enum GXCompCnt {
    GX_POS_XY = 0,
    GX_POS_XYZ = 1,
    GX_NRM_XYZ = 0,
    GX_NRM_NBT = 1,
    GX_NRM_NBT3 = 2,
    GX_CLR_RGB = 0,
    GX_CLR_RGBA = 1,
    GX_TEX_S = 0,
    GX_TEX_ST = 1
} GXCompCnt;

typedef enum GXCompType {
    GX_U8 = 0,
    GX_S8 = 1,
    GX_U16 = 2,
    GX_S16 = 3,
    GX_F32 = 4,
    GX_RGB565 = 0,
    GX_RGB8 = 1,
    GX_RGBX8 = 2,
    GX_RGBA4 = 3,
    GX_RGBA6 = 4,
    GX_RGBA8 = 5
} GXCompType;

typedef struct GXVtxDescList {
    GXAttr attr;
    GXAttrType type;
} GXVtxDescList;

typedef struct GXVtxAttrFmtList {
    GXAttr attr;
    GXCompCnt cnt;
    GXCompType type;
    u8 frac;
} GXVtxAttrFmtList;

/* ---- matrices --------------------------------------------------------------------------- */

typedef enum GXPosNrmMtx {
    GX_PNMTX0 = 0,
    GX_PNMTX1 = 3,
    GX_PNMTX2 = 6,
    GX_PNMTX3 = 9,
    GX_PNMTX4 = 12,
    GX_PNMTX5 = 15,
    GX_PNMTX6 = 18,
    GX_PNMTX7 = 21,
    GX_PNMTX8 = 24,
    GX_PNMTX9 = 27
} GXPosNrmMtx;

typedef enum GXTexMtx {
    GX_TEXMTX0 = 30,
    GX_TEXMTX1 = 33,
    GX_TEXMTX2 = 36,
    GX_TEXMTX3 = 39,
    GX_TEXMTX4 = 42,
    GX_TEXMTX5 = 45,
    GX_TEXMTX6 = 48,
    GX_TEXMTX7 = 51,
    GX_TEXMTX8 = 54,
    GX_TEXMTX9 = 57,
    GX_IDENTITY = 60
} GXTexMtx;

typedef enum GXPTTexMtx {
    GX_PTTEXMTX0 = 64,
    GX_PTTEXMTX1 = 67,
    GX_PTTEXMTX2 = 70,
    GX_PTTEXMTX3 = 73,
    GX_PTTEXMTX4 = 76,
    GX_PTTEXMTX5 = 79,
    GX_PTTEXMTX6 = 82,
    GX_PTTEXMTX7 = 85,
    GX_PTTEXMTX8 = 88,
    GX_PTTEXMTX9 = 91,
    GX_PTTEXMTX10 = 94,
    GX_PTTEXMTX11 = 97,
    GX_PTTEXMTX12 = 100,
    GX_PTTEXMTX13 = 103,
    GX_PTTEXMTX14 = 106,
    GX_PTTEXMTX15 = 109,
    GX_PTTEXMTX16 = 112,
    GX_PTTEXMTX17 = 115,
    GX_PTTEXMTX18 = 118,
    GX_PTTEXMTX19 = 121,
    GX_PTIDENTITY = 125
} GXPTTexMtx;

typedef enum GXTexMtxType {
    GX_MTX3x4 = 0,
    GX_MTX2x4
} GXTexMtxType;

typedef enum GXProjectionType {
    GX_PERSPECTIVE,
    GX_ORTHOGRAPHIC
} GXProjectionType;

/* ---- texture coordinates ---------------------------------------------------------------- */

typedef enum GXTexCoordID {
    GX_TEXCOORD0,
    GX_TEXCOORD1,
    GX_TEXCOORD2,
    GX_TEXCOORD3,
    GX_TEXCOORD4,
    GX_TEXCOORD5,
    GX_TEXCOORD6,
    GX_TEXCOORD7,
    GX_MAX_TEXCOORD,
    GX_TEXCOORD_NULL = 0xFF
} GXTexCoordID;

typedef enum GXTexGenType {
    GX_TG_MTX3x4,
    GX_TG_MTX2x4,
    GX_TG_BUMP0,
    GX_TG_BUMP1,
    GX_TG_BUMP2,
    GX_TG_BUMP3,
    GX_TG_BUMP4,
    GX_TG_BUMP5,
    GX_TG_BUMP6,
    GX_TG_BUMP7,
    GX_TG_SRTG
} GXTexGenType;

typedef enum GXTexGenSrc {
    GX_TG_POS,
    GX_TG_NRM,
    GX_TG_BINRM,
    GX_TG_TANGENT,
    GX_TG_TEX0,
    GX_TG_TEX1,
    GX_TG_TEX2,
    GX_TG_TEX3,
    GX_TG_TEX4,
    GX_TG_TEX5,
    GX_TG_TEX6,
    GX_TG_TEX7,
    GX_TG_TEXCOORD0,
    GX_TG_TEXCOORD1,
    GX_TG_TEXCOORD2,
    GX_TG_TEXCOORD3,
    GX_TG_TEXCOORD4,
    GX_TG_TEXCOORD5,
    GX_TG_TEXCOORD6,
    GX_TG_COLOR0,
    GX_TG_COLOR1
} GXTexGenSrc;

/* ---- lighting --------------------------------------------------------------------------- */

typedef enum GXChannelID {
    GX_COLOR0,
    GX_COLOR1,
    GX_ALPHA0,
    GX_ALPHA1,
    GX_COLOR0A0,
    GX_COLOR1A1,
    GX_COLOR_ZERO,
    GX_ALPHA_BUMP,
    GX_ALPHA_BUMPN,
    GX_COLOR_NULL = 0xFF
} GXChannelID;

typedef enum GXColorSrc {
    GX_SRC_REG,
    GX_SRC_VTX
} GXColorSrc;

typedef enum GXLightID {
    GX_LIGHT0 = 0x001,
    GX_LIGHT1 = 0x002,
    GX_LIGHT2 = 0x004,
    GX_LIGHT3 = 0x008,
    GX_LIGHT4 = 0x010,
    GX_LIGHT5 = 0x020,
    GX_LIGHT6 = 0x040,
    GX_LIGHT7 = 0x080,
    GX_MAX_LIGHT = 0x100,
    GX_LIGHT_NULL = 0
} GXLightID;

typedef enum GXDiffuseFn {
    GX_DF_NONE,
    GX_DF_SIGN,
    GX_DF_CLAMP
} GXDiffuseFn;

typedef enum GXAttnFn {
    GX_AF_SPEC,
    GX_AF_SPOT,
    GX_AF_NONE
} GXAttnFn;

typedef enum GXSpotFn {
    GX_SP_OFF,
    GX_SP_FLAT,
    GX_SP_COS,
    GX_SP_COS2,
    GX_SP_SHARP,
    GX_SP_RING1,
    GX_SP_RING2
} GXSpotFn;

typedef enum GXDistAttnFn {
    GX_DA_OFF,
    GX_DA_GENTLE,
    GX_DA_MEDIUM,
    GX_DA_STEEP
} GXDistAttnFn;

/* ---- textures --------------------------------------------------------------------------- */

typedef enum GXTexMapID {
    GX_TEXMAP0,
    GX_TEXMAP1,
    GX_TEXMAP2,
    GX_TEXMAP3,
    GX_TEXMAP4,
    GX_TEXMAP5,
    GX_TEXMAP6,
    GX_TEXMAP7,
    GX_MAX_TEXMAP,
    GX_TEXMAP_NULL = 0xFF,
    GX_TEX_DISABLE = 0x100
} GXTexMapID;

typedef enum GXTexFmt {
    GX_TF_I4 = 0x0,
    GX_TF_I8 = 0x1,
    GX_TF_IA4 = 0x2,
    GX_TF_IA8 = 0x3,
    GX_TF_RGB565 = 0x4,
    GX_TF_RGB5A3 = 0x5,
    GX_TF_RGBA8 = 0x6,
    GX_TF_CMPR = 0xE,
    GX_TF_Z8 = 0x11,
    GX_TF_Z16 = 0x13,
    GX_TF_Z24X8 = 0x16,
    GX_TF_A8 = 0x27,
    GX_CTF_R4 = 0x20,
    GX_CTF_RA4 = 0x22,
    GX_CTF_RA8 = 0x23,
    GX_CTF_YUVA8 = 0x26,
    GX_CTF_A8 = 0x27,
    GX_CTF_R8 = 0x28,
    GX_CTF_G8 = 0x29,
    GX_CTF_B8 = 0x2A,
    GX_CTF_RG8 = 0x2B,
    GX_CTF_GB8 = 0x2C,
    GX_CTF_Z4 = 0x30,
    GX_CTF_Z8M = 0x39,
    GX_CTF_Z8L = 0x3A,
    GX_CTF_Z16L = 0x3C
} GXTexFmt;

typedef enum GXCITexFmt {
    GX_TF_C4 = 0x8,
    GX_TF_C8 = 0x9,
    GX_TF_C14X2 = 0xA
} GXCITexFmt;

typedef enum GXTlutFmt {
    GX_TL_IA8,
    GX_TL_RGB565,
    GX_TL_RGB5A3,
    GX_MAX_TLUTFMT
} GXTlutFmt;

typedef enum GXTlut {
    GX_TLUT0 = 0,
    GX_TLUT1,
    GX_TLUT2,
    GX_TLUT3,
    GX_TLUT4,
    GX_TLUT5,
    GX_TLUT6,
    GX_TLUT7,
    GX_TLUT8,
    GX_TLUT9,
    GX_TLUT10,
    GX_TLUT11,
    GX_TLUT12,
    GX_TLUT13,
    GX_TLUT14,
    GX_TLUT15,
    GX_BIGTLUT0,
    GX_BIGTLUT1,
    GX_BIGTLUT2,
    GX_BIGTLUT3
} GXTlut;

typedef enum GXTexWrapMode {
    GX_CLAMP,
    GX_REPEAT,
    GX_MIRROR,
    GX_MAX_TEXWRAPMODE
} GXTexWrapMode;

typedef enum GXTexFilter {
    GX_NEAR,
    GX_LINEAR,
    GX_NEAR_MIP_NEAR,
    GX_LIN_MIP_NEAR,
    GX_NEAR_MIP_LIN,
    GX_LIN_MIP_LIN
} GXTexFilter;

typedef enum GXTexCacheSize {
    GX_TEXCACHE_32K,
    GX_TEXCACHE_128K,
    GX_TEXCACHE_512K,
    GX_TEXCACHE_NONE
} GXTexCacheSize;

/* ---- TEV -------------------------------------------------------------------------------- */

typedef enum GXTevStageID {
    GX_TEVSTAGE0,
    GX_TEVSTAGE1,
    GX_TEVSTAGE2,
    GX_TEVSTAGE3,
    GX_TEVSTAGE4,
    GX_TEVSTAGE5,
    GX_TEVSTAGE6,
    GX_TEVSTAGE7,
    GX_TEVSTAGE8,
    GX_TEVSTAGE9,
    GX_TEVSTAGE10,
    GX_TEVSTAGE11,
    GX_TEVSTAGE12,
    GX_TEVSTAGE13,
    GX_TEVSTAGE14,
    GX_TEVSTAGE15,
    GX_MAX_TEVSTAGE
} GXTevStageID;

typedef enum GXTevRegID {
    GX_TEVPREV,
    GX_TEVREG0,
    GX_TEVREG1,
    GX_TEVREG2,
    GX_MAX_TEVREG
} GXTevRegID;

typedef enum GXTevMode {
    GX_MODULATE,
    GX_DECAL,
    GX_BLEND,
    GX_REPLACE,
    GX_PASSCLR
} GXTevMode;

typedef enum GXTevColorArg {
    GX_CC_CPREV,
    GX_CC_APREV,
    GX_CC_C0,
    GX_CC_A0,
    GX_CC_C1,
    GX_CC_A1,
    GX_CC_C2,
    GX_CC_A2,
    GX_CC_TEXC,
    GX_CC_TEXA,
    GX_CC_RASC,
    GX_CC_RASA,
    GX_CC_ONE,
    GX_CC_HALF,
    GX_CC_KONST,
    GX_CC_ZERO
} GXTevColorArg;

typedef enum GXTevAlphaArg {
    GX_CA_APREV,
    GX_CA_A0,
    GX_CA_A1,
    GX_CA_A2,
    GX_CA_TEXA,
    GX_CA_RASA,
    GX_CA_KONST,
    GX_CA_ZERO
} GXTevAlphaArg;

typedef enum GXTevOp {
    GX_TEV_ADD = 0,
    GX_TEV_SUB = 1,
    GX_TEV_COMP_R8_GT = 8,
    GX_TEV_COMP_R8_EQ = 9,
    GX_TEV_COMP_GR16_GT = 10,
    GX_TEV_COMP_GR16_EQ = 11,
    GX_TEV_COMP_BGR24_GT = 12,
    GX_TEV_COMP_BGR24_EQ = 13,
    GX_TEV_COMP_RGB8_GT = 14,
    GX_TEV_COMP_RGB8_EQ = 15,
    GX_TEV_COMP_A8_GT = GX_TEV_COMP_RGB8_GT,
    GX_TEV_COMP_A8_EQ = GX_TEV_COMP_RGB8_EQ
} GXTevOp;

typedef enum GXTevBias {
    GX_TB_ZERO,
    GX_TB_ADDHALF,
    GX_TB_SUBHALF,
    GX_MAX_TEVBIAS
} GXTevBias;

typedef enum GXTevScale {
    GX_CS_SCALE_1,
    GX_CS_SCALE_2,
    GX_CS_SCALE_4,
    GX_CS_DIVIDE_2,
    GX_MAX_TEVSCALE
} GXTevScale;

typedef enum GXTevKColorID {
    GX_KCOLOR0,
    GX_KCOLOR1,
    GX_KCOLOR2,
    GX_KCOLOR3,
    GX_MAX_KCOLOR
} GXTevKColorID;

typedef enum GXTevKColorSel {
    GX_TEV_KCSEL_8_8 = 0x00,
    GX_TEV_KCSEL_7_8 = 0x01,
    GX_TEV_KCSEL_6_8 = 0x02,
    GX_TEV_KCSEL_5_8 = 0x03,
    GX_TEV_KCSEL_4_8 = 0x04,
    GX_TEV_KCSEL_3_8 = 0x05,
    GX_TEV_KCSEL_2_8 = 0x06,
    GX_TEV_KCSEL_1_8 = 0x07,
    GX_TEV_KCSEL_1 = GX_TEV_KCSEL_8_8,
    GX_TEV_KCSEL_3_4 = GX_TEV_KCSEL_6_8,
    GX_TEV_KCSEL_1_2 = GX_TEV_KCSEL_4_8,
    GX_TEV_KCSEL_1_4 = GX_TEV_KCSEL_2_8,
    GX_TEV_KCSEL_K0 = 0x0C,
    GX_TEV_KCSEL_K1 = 0x0D,
    GX_TEV_KCSEL_K2 = 0x0E,
    GX_TEV_KCSEL_K3 = 0x0F,
    GX_TEV_KCSEL_K0_R = 0x10,
    GX_TEV_KCSEL_K1_R = 0x11,
    GX_TEV_KCSEL_K2_R = 0x12,
    GX_TEV_KCSEL_K3_R = 0x13,
    GX_TEV_KCSEL_K0_G = 0x14,
    GX_TEV_KCSEL_K1_G = 0x15,
    GX_TEV_KCSEL_K2_G = 0x16,
    GX_TEV_KCSEL_K3_G = 0x17,
    GX_TEV_KCSEL_K0_B = 0x18,
    GX_TEV_KCSEL_K1_B = 0x19,
    GX_TEV_KCSEL_K2_B = 0x1A,
    GX_TEV_KCSEL_K3_B = 0x1B,
    GX_TEV_KCSEL_K0_A = 0x1C,
    GX_TEV_KCSEL_K1_A = 0x1D,
    GX_TEV_KCSEL_K2_A = 0x1E,
    GX_TEV_KCSEL_K3_A = 0x1F
} GXTevKColorSel;

typedef enum GXTevKAlphaSel {
    GX_TEV_KASEL_8_8 = 0x00,
    GX_TEV_KASEL_7_8 = 0x01,
    GX_TEV_KASEL_6_8 = 0x02,
    GX_TEV_KASEL_5_8 = 0x03,
    GX_TEV_KASEL_4_8 = 0x04,
    GX_TEV_KASEL_3_8 = 0x05,
    GX_TEV_KASEL_2_8 = 0x06,
    GX_TEV_KASEL_1_8 = 0x07,
    GX_TEV_KASEL_1 = GX_TEV_KASEL_8_8,
    GX_TEV_KASEL_3_4 = GX_TEV_KASEL_6_8,
    GX_TEV_KASEL_1_2 = GX_TEV_KASEL_4_8,
    GX_TEV_KASEL_1_4 = GX_TEV_KASEL_2_8,
    GX_TEV_KASEL_K0_R = 0x10,
    GX_TEV_KASEL_K1_R = 0x11,
    GX_TEV_KASEL_K2_R = 0x12,
    GX_TEV_KASEL_K3_R = 0x13,
    GX_TEV_KASEL_K0_G = 0x14,
    GX_TEV_KASEL_K1_G = 0x15,
    GX_TEV_KASEL_K2_G = 0x16,
    GX_TEV_KASEL_K3_G = 0x17,
    GX_TEV_KASEL_K0_B = 0x18,
    GX_TEV_KASEL_K1_B = 0x19,
    GX_TEV_KASEL_K2_B = 0x1A,
    GX_TEV_KASEL_K3_B = 0x1B,
    GX_TEV_KASEL_K0_A = 0x1C,
    GX_TEV_KASEL_K1_A = 0x1D,
    GX_TEV_KASEL_K2_A = 0x1E,
    GX_TEV_KASEL_K3_A = 0x1F
} GXTevKAlphaSel;

typedef enum GXTevSwapSel {
    GX_TEV_SWAP0,
    GX_TEV_SWAP1,
    GX_TEV_SWAP2,
    GX_TEV_SWAP3,
    GX_MAX_TEVSWAP
} GXTevSwapSel;

typedef enum GXTevColorChan {
    GX_CH_RED,
    GX_CH_GREEN,
    GX_CH_BLUE,
    GX_CH_ALPHA
} GXTevColorChan;

typedef enum GXCompare {
    GX_NEVER,
    GX_LESS,
    GX_EQUAL,
    GX_LEQUAL,
    GX_GREATER,
    GX_NEQUAL,
    GX_GEQUAL,
    GX_ALWAYS
} GXCompare;

typedef enum GXAlphaOp {
    GX_AOP_AND,
    GX_AOP_OR,
    GX_AOP_XOR,
    GX_AOP_XNOR,
    GX_MAX_ALPHAOP
} GXAlphaOp;

/* ---- indirect texturing ----------------------------------------------------------------- */

typedef enum GXIndTexStageID {
    GX_INDTEXSTAGE0,
    GX_INDTEXSTAGE1,
    GX_INDTEXSTAGE2,
    GX_INDTEXSTAGE3,
    GX_MAX_INDTEXSTAGE
} GXIndTexStageID;

typedef enum GXIndTexFormat {
    GX_ITF_8,
    GX_ITF_5,
    GX_ITF_4,
    GX_ITF_3,
    GX_MAX_ITFORMAT
} GXIndTexFormat;

typedef enum GXIndTexBiasSel {
    GX_ITB_NONE,
    GX_ITB_S,
    GX_ITB_T,
    GX_ITB_ST,
    GX_ITB_U,
    GX_ITB_SU,
    GX_ITB_TU,
    GX_ITB_STU,
    GX_MAX_ITBIAS
} GXIndTexBiasSel;

typedef enum GXIndTexAlphaSel {
    GX_ITBA_OFF,
    GX_ITBA_S,
    GX_ITBA_T,
    GX_ITBA_U,
    GX_MAX_ITBALPHA
} GXIndTexAlphaSel;

typedef enum GXIndTexMtxID {
    GX_ITM_OFF,
    GX_ITM_0,
    GX_ITM_1,
    GX_ITM_2,
    GX_ITM_S0 = 5,
    GX_ITM_S1,
    GX_ITM_S2,
    GX_ITM_T0 = 9,
    GX_ITM_T1,
    GX_ITM_T2
} GXIndTexMtxID;

typedef enum GXIndTexWrap {
    GX_ITW_OFF,
    GX_ITW_256,
    GX_ITW_128,
    GX_ITW_64,
    GX_ITW_32,
    GX_ITW_16,
    GX_ITW_0,
    GX_MAX_ITWRAP
} GXIndTexWrap;

typedef enum GXIndTexScale {
    GX_ITS_1,
    GX_ITS_2,
    GX_ITS_4,
    GX_ITS_8,
    GX_ITS_16,
    GX_ITS_32,
    GX_ITS_64,
    GX_ITS_128,
    GX_ITS_256,
    GX_MAX_ITSCALE
} GXIndTexScale;

/* ---- pixel engine ----------------------------------------------------------------------- */

typedef enum GXBlendMode {
    GX_BM_NONE,
    GX_BM_BLEND,
    GX_BM_LOGIC,
    GX_BM_SUBTRACT,
    GX_MAX_BLENDMODE
} GXBlendMode;

typedef enum GXBlendFactor {
    GX_BL_ZERO,
    GX_BL_ONE,
    GX_BL_SRCCLR,
    GX_BL_INVSRCCLR,
    GX_BL_SRCALPHA,
    GX_BL_INVSRCALPHA,
    GX_BL_DSTALPHA,
    GX_BL_INVDSTALPHA,
    GX_BL_DSTCLR = GX_BL_SRCCLR,
    GX_BL_INVDSTCLR = GX_BL_INVSRCCLR
} GXBlendFactor;

typedef enum GXLogicOp {
    GX_LO_CLEAR,
    GX_LO_AND,
    GX_LO_REVAND,
    GX_LO_COPY,
    GX_LO_INVAND,
    GX_LO_NOOP,
    GX_LO_XOR,
    GX_LO_OR,
    GX_LO_NOR,
    GX_LO_EQUIV,
    GX_LO_INV,
    GX_LO_REVOR,
    GX_LO_INVCOPY,
    GX_LO_INVOR,
    GX_LO_NAND,
    GX_LO_SET
} GXLogicOp;

typedef enum GXCullMode {
    GX_CULL_NONE,
    GX_CULL_FRONT,
    GX_CULL_BACK,
    GX_CULL_ALL
} GXCullMode;

typedef enum GXFogType {
    GX_FOG_NONE = 0x00,
    GX_FOG_PERSP_LIN = 0x02,
    GX_FOG_PERSP_EXP = 0x04,
    GX_FOG_PERSP_EXP2 = 0x05,
    GX_FOG_PERSP_REVEXP = 0x06,
    GX_FOG_PERSP_REVEXP2 = 0x07,
    GX_FOG_ORTHO_LIN = 0x0A,
    GX_FOG_ORTHO_EXP = 0x0C,
    GX_FOG_ORTHO_EXP2 = 0x0D,
    GX_FOG_ORTHO_REVEXP = 0x0E,
    GX_FOG_ORTHO_REVEXP2 = 0x0F,
    GX_FOG_LIN = GX_FOG_PERSP_LIN,
    GX_FOG_EXP = GX_FOG_PERSP_EXP,
    GX_FOG_EXP2 = GX_FOG_PERSP_EXP2,
    GX_FOG_REVEXP = GX_FOG_PERSP_REVEXP,
    GX_FOG_REVEXP2 = GX_FOG_PERSP_REVEXP2
} GXFogType;

typedef enum GXPixelFmt {
    GX_PF_RGB8_Z24,
    GX_PF_RGBA6_Z24,
    GX_PF_RGB565_Z16,
    GX_PF_Z24,
    GX_PF_Y8,
    GX_PF_U8,
    GX_PF_V8,
    GX_PF_YUV420
} GXPixelFmt;

typedef enum GXZFmt16 {
    GX_ZC_LINEAR,
    GX_ZC_NEAR,
    GX_ZC_MID,
    GX_ZC_FAR
} GXZFmt16;

typedef enum GXGamma {
    GX_GM_1_0,
    GX_GM_1_7,
    GX_GM_2_2
} GXGamma;

typedef enum GXFBClamp {
    GX_CLAMP_NONE = 0,
    GX_CLAMP_TOP = 1,
    GX_CLAMP_BOTTOM = 2
} GXFBClamp;

typedef enum GXZTexOp {
    GX_ZT_DISABLE,
    GX_ZT_ADD,
    GX_ZT_REPLACE,
    GX_MAX_ZTEXOP
} GXZTexOp;

typedef enum GXAlphaReadMode {
    GX_READ_00,
    GX_READ_FF,
    GX_READ_NONE
} GXAlphaReadMode;

typedef enum GXClipMode {
    GX_CLIP_ENABLE = 0,
    GX_CLIP_DISABLE = 1
} GXClipMode;

typedef enum GXTexOffset {
    GX_TO_ZERO,
    GX_TO_SIXTEENTH,
    GX_TO_EIGHTH,
    GX_TO_FOURTH,
    GX_TO_HALF,
    GX_TO_ONE,
    GX_MAX_TEXOFFSET
} GXTexOffset;

typedef enum GXPerf0 {
    GX_PERF0_NONE = 0x23
} GXPerf0;

typedef enum GXPerf1 {
    GX_PERF1_NONE = 0x16
} GXPerf1;

/* ---- callbacks -------------------------------------------------------------------------- */

typedef void (*GXDrawSyncCallback)(u16 token);
typedef void (*GXDrawDoneCallback)(void);
typedef GXTexRegion* (*GXTexRegionCallback)(const GXTexObj* t_obj, GXTexMapID id);
typedef GXTlutRegion* (*GXTlutRegionCallback)(u32 idx);

/* ---- functions -------------------------------------------------------------------------- */

/* init / fifo (the native renderer has no command FIFO; these keep the game's bookkeeping
 * consistent) */
GXFifoObj* GXInit(void* base, u32 size);
void GXInitFifoBase(GXFifoObj* fifo, void* base, u32 size);
void GXInitFifoPtrs(GXFifoObj* fifo, void* readPtr, void* writePtr);
void GXSetCPUFifo(GXFifoObj* fifo);
void GXSetGPFifo(GXFifoObj* fifo);
GXFifoObj* GXGetCPUFifo(void);
GXFifoObj* GXGetGPFifo(void);
void GXSaveCPUFifo(GXFifoObj* fifo);
void GXGetGPStatus(GXBool* overhi, GXBool* underlow, GXBool* readIdle, GXBool* cmdIdle, GXBool* brkpt);
void GXGetFifoPtrs(GXFifoObj* fifo, void** readPtr, void** writePtr);
void GXResetWriteGatherPipe(void);
void GXSetMisc(u32 token, u32 val);
void GXFlush(void);
void GXSetDrawSync(u16 token);
u16 GXReadDrawSync(void);
void GXSetDrawDone(void);
void GXWaitDrawDone(void);
void GXDrawDone(void);
GXDrawSyncCallback GXSetDrawSyncCallback(GXDrawSyncCallback cb);
GXDrawDoneCallback GXSetDrawDoneCallback(GXDrawDoneCallback cb);
void __GXSetDirtyState(void);

/* vertex specification */
void GXSetVtxDesc(GXAttr attr, GXAttrType type);
void GXSetVtxDescv(const GXVtxDescList* list);
void GXClearVtxDesc(void);
void GXSetVtxAttrFmt(GXVtxFmt vtxfmt, GXAttr attr, GXCompCnt cnt, GXCompType type, u8 frac);
void GXSetVtxAttrFmtv(GXVtxFmt vtxfmt, const GXVtxAttrFmtList* list);
void GXSetArray(GXAttr attr, const void* base_ptr, u8 stride);
void GXInvalidateVtxCache(void);
void GXSetTexCoordGen2(GXTexCoordID dst_coord, GXTexGenType func, GXTexGenSrc src_param, u32 mtx,
                       GXBool normalize, u32 postmtx);
#define GXSetTexCoordGen(dst, func, src, mtx) GXSetTexCoordGen2((dst), (func), (src), (mtx), GX_FALSE, GX_PTIDENTITY)
void GXSetNumTexGens(u8 nTexGens);

/* immediate-mode drawing */
void GXBegin(GXPrimitive type, GXVtxFmt vtxfmt, u16 nverts);
void GXEnd(void);
void GXPosition3f32(f32 x, f32 y, f32 z);
void GXPosition3s16(s16 x, s16 y, s16 z);
void GXPosition2f32(f32 x, f32 y);
void GXPosition2s16(s16 x, s16 y);
void GXPosition1x16(u16 index);
void GXPosition1x8(u8 index);
void GXNormal3f32(f32 x, f32 y, f32 z);
void GXNormal3s16(s16 x, s16 y, s16 z);
void GXNormal1x16(u16 index);
void GXNormal1x8(u8 index);
void GXColor4u8(u8 r, u8 g, u8 b, u8 a);
void GXColor3u8(u8 r, u8 g, u8 b);
void GXColor1u32(u32 rgba);
void GXColor1x16(u16 index);
void GXColor1x8(u8 index);
void GXTexCoord2f32(f32 s, f32 t);
void GXTexCoord2s16(s16 s, s16 t);
void GXTexCoord2u8(u8 s, u8 t);
void GXTexCoord1x16(u16 index);
void GXTexCoord1x8(u8 index);
void GXMatrixIndex1x8(u8 index);

/* display lists */
void GXBeginDisplayList(void* list, u32 size);
u32 GXEndDisplayList(void);
void GXCallDisplayList(const void* list, u32 nbytes);

/* geometry / transform */
void GXSetLineWidth(u8 width, GXTexOffset texOffsets);
void GXSetPointSize(u8 pointSize, GXTexOffset texOffsets);
void GXEnableTexOffsets(GXTexCoordID coord, GXBool line_enable, GXBool point_enable);
void GXSetCullMode(GXCullMode mode);
void GXSetCoPlanar(GXBool enable);
void GXSetProjection(const Mtx44 mtx, GXProjectionType type);
void GXSetProjectionv(const f32* ptr);
void GXGetProjectionv(f32* ptr);
void GXLoadPosMtxImm(const Mtx mtx, u32 id);
void GXLoadNrmMtxImm(const Mtx mtx, u32 id);
void GXLoadTexMtxImm(const f32 mtx[][4], u32 id, GXTexMtxType type);
void GXSetCurrentMtx(u32 id);
void GXSetViewport(f32 left, f32 top, f32 wd, f32 ht, f32 nearz, f32 farz);
void GXSetViewportJitter(f32 left, f32 top, f32 wd, f32 ht, f32 nearz, f32 farz, u32 field);
void GXGetViewportv(f32* viewport);
void GXSetScissor(u32 left, u32 top, u32 wd, u32 ht);
void GXGetScissor(u32* left, u32* top, u32* wd, u32* ht);
void GXSetScissorBoxOffset(s32 x_off, s32 y_off);
void GXSetClipMode(GXClipMode mode);

/* lighting */
void GXInitLightAttn(GXLightObj* lt_obj, f32 a0, f32 a1, f32 a2, f32 k0, f32 k1, f32 k2);
void GXInitLightSpot(GXLightObj* lt_obj, f32 cutoff, GXSpotFn spot_func);
void GXInitLightDistAttn(GXLightObj* lt_obj, f32 ref_distance, f32 ref_brightness, GXDistAttnFn dist_func);
void GXInitLightPos(GXLightObj* lt_obj, f32 x, f32 y, f32 z);
void GXInitLightDir(GXLightObj* lt_obj, f32 nx, f32 ny, f32 nz);
void GXInitSpecularDir(GXLightObj* lt_obj, f32 nx, f32 ny, f32 nz);
void GXInitLightColor(GXLightObj* lt_obj, GXColor color);
void GXLoadLightObjImm(const GXLightObj* lt_obj, GXLightID light);
void GXSetChanAmbColor(GXChannelID chan, GXColor amb_color);
void GXSetChanMatColor(GXChannelID chan, GXColor mat_color);
void GXSetNumChans(u8 nChans);
void GXSetChanCtrl(GXChannelID chan, GXBool enable, GXColorSrc amb_src, GXColorSrc mat_src, u32 light_mask,
                   GXDiffuseFn diff_fn, GXAttnFn attn_fn);

/* textures */
void GXInitTexObj(GXTexObj* obj, const void* image_ptr, u16 width, u16 height, GXTexFmt format,
                  GXTexWrapMode wrap_s, GXTexWrapMode wrap_t, GXBool mipmap);
void GXInitTexObjCI(GXTexObj* obj, const void* image_ptr, u16 width, u16 height, GXCITexFmt format,
                    GXTexWrapMode wrap_s, GXTexWrapMode wrap_t, GXBool mipmap, u32 tlut_name);
void GXInitTexObjLOD(GXTexObj* obj, GXTexFilter min_filt, GXTexFilter mag_filt, f32 min_lod, f32 max_lod,
                     f32 lod_bias, GXBool bias_clamp, GXBool do_edge_lod, GXAnisotropy max_aniso);
void GXInitTexObjData(GXTexObj* obj, const void* image_ptr);
void GXInitTexObjWrapMode(GXTexObj* obj, GXTexWrapMode s, GXTexWrapMode t);
void GXInitTexObjTlut(GXTexObj* obj, u32 tlut_name);
void* GXGetTexObjData(const GXTexObj* obj);
u16 GXGetTexObjWidth(const GXTexObj* obj);
u16 GXGetTexObjHeight(const GXTexObj* obj);
GXTexFmt GXGetTexObjFmt(const GXTexObj* obj);
void GXGetTexObjAll(const GXTexObj* obj, void** image_ptr, u16* width, u16* height, GXTexFmt* format,
                    GXTexWrapMode* wrap_s, GXTexWrapMode* wrap_t, GXBool* mipmap);
void GXLoadTexObj(const GXTexObj* obj, GXTexMapID id);
void GXInitTlutObj(GXTlutObj* tlut_obj, const void* lut, GXTlutFmt fmt, u16 n_entries);
void GXLoadTlut(const GXTlutObj* tlut_obj, u32 tlut_name);
u32 GXGetTexBufferSize(u16 width, u16 height, u32 format, GXBool mipmap, u8 max_lod);
void GXInvalidateTexAll(void);
void GXInitTexCacheRegion(GXTexRegion* region, GXBool is_32b_mipmap, u32 tmem_even, GXTexCacheSize size_even,
                          u32 tmem_odd, GXTexCacheSize size_odd);
void GXInitTlutRegion(GXTlutRegion* region, u32 tmem_addr, u32 tlut_size);
GXTexRegionCallback GXSetTexRegionCallback(GXTexRegionCallback f);
GXTlutRegionCallback GXSetTlutRegionCallback(GXTlutRegionCallback f);

/* TEV */
void GXSetNumTevStages(u8 nStages);
void GXSetTevOp(GXTevStageID id, GXTevMode mode);
void GXSetTevColorIn(GXTevStageID stage, GXTevColorArg a, GXTevColorArg b, GXTevColorArg c, GXTevColorArg d);
void GXSetTevAlphaIn(GXTevStageID stage, GXTevAlphaArg a, GXTevAlphaArg b, GXTevAlphaArg c, GXTevAlphaArg d);
void GXSetTevColorOp(GXTevStageID stage, GXTevOp op, GXTevBias bias, GXTevScale scale, GXBool clamp,
                     GXTevRegID out_reg);
void GXSetTevAlphaOp(GXTevStageID stage, GXTevOp op, GXTevBias bias, GXTevScale scale, GXBool clamp,
                     GXTevRegID out_reg);
void GXSetTevColor(GXTevRegID id, GXColor color);
void GXSetTevColorS10(GXTevRegID id, GXColorS10 color);
void GXSetTevKColor(GXTevKColorID id, GXColor color);
void GXSetTevKColorSel(GXTevStageID stage, GXTevKColorSel sel);
void GXSetTevKAlphaSel(GXTevStageID stage, GXTevKAlphaSel sel);
void GXSetTevSwapMode(GXTevStageID stage, GXTevSwapSel ras_sel, GXTevSwapSel tex_sel);
void GXSetTevSwapModeTable(GXTevSwapSel table, GXTevColorChan red, GXTevColorChan green, GXTevColorChan blue,
                           GXTevColorChan alpha);
void GXSetTevOrder(GXTevStageID stage, GXTexCoordID coord, GXTexMapID map, GXChannelID color);
void GXSetAlphaCompare(GXCompare comp0, u8 ref0, GXAlphaOp op, GXCompare comp1, u8 ref1);
void GXSetZTexture(GXZTexOp op, GXTexFmt fmt, u32 bias);

/* indirect */
void GXSetNumIndStages(u8 nIndStages);
void GXSetIndTexOrder(GXIndTexStageID ind_stage, GXTexCoordID tex_coord, GXTexMapID tex_map);
void GXSetIndTexCoordScale(GXIndTexStageID ind_state, GXIndTexScale scale_s, GXIndTexScale scale_t);
void GXSetIndTexMtx(GXIndTexMtxID mtx_id, const f32 offset[2][3], s8 scale_exp);
void GXSetTevIndirect(GXTevStageID tev_stage, GXIndTexStageID ind_stage, GXIndTexFormat format,
                      GXIndTexBiasSel bias_sel, GXIndTexMtxID matrix_sel, GXIndTexWrap wrap_s,
                      GXIndTexWrap wrap_t, GXBool add_prev, GXBool ind_lod, GXIndTexAlphaSel alpha_sel);
void GXSetTevDirect(GXTevStageID tev_stage);

/* pixel engine */
void GXSetFog(GXFogType type, f32 startz, f32 endz, f32 nearz, f32 farz, GXColor color);
void GXSetFogRangeAdj(GXBool enable, u16 center, const void* table);
void GXSetBlendMode(GXBlendMode type, GXBlendFactor src_factor, GXBlendFactor dst_factor, GXLogicOp op);
void GXSetColorUpdate(GXBool update_enable);
void GXSetAlphaUpdate(GXBool update_enable);
void GXSetZMode(GXBool compare_enable, GXCompare func, GXBool update_enable);
void GXSetZCompLoc(GXBool before_tex);
void GXSetPixelFmt(GXPixelFmt pix_fmt, GXZFmt16 z_fmt);
void GXSetDither(GXBool dither);
void GXSetDstAlpha(GXBool enable, u8 alpha);
void GXSetFieldMask(GXBool odd_mask, GXBool even_mask);
void GXSetFieldMode(GXBool field_mode, GXBool half_aspect_ratio);

/* frame buffer / copies */
void GXSetDispCopySrc(u16 left, u16 top, u16 wd, u16 ht);
void GXSetTexCopySrc(u16 left, u16 top, u16 wd, u16 ht);
void GXSetDispCopyDst(u16 wd, u16 ht);
void GXSetTexCopyDst(u16 wd, u16 ht, GXTexFmt fmt, GXBool mipmap);
void GXSetDispCopyFrame2Field(u32 mode);
void GXSetCopyClamp(GXFBClamp clamp);
u32 GXSetDispCopyYScale(f32 vscale);
void GXSetCopyClear(GXColor clear_clr, u32 clear_z);
void GXSetCopyFilter(GXBool aa, const u8 sample_pattern[12][2], GXBool vf, const u8 vfilter[7]);
void GXSetDispCopyGamma(GXGamma gamma);
void GXCopyDisp(void* dest, GXBool clear);
void GXCopyTex(void* dest, GXBool clear);
void GXAdjustForOverscan(const GXRenderModeObj* rmin, GXRenderModeObj* rmout, u16 hor, u16 ver);
void GXClearBoundingBox(void);

/* EFB access */
void GXPokeAlphaRead(GXAlphaReadMode mode);
void GXPeekARGB(u16 x, u16 y, u32* color);
void GXPeekZ(u16 x, u16 y, u32* z);

/* performance counters (always zero natively) */
void GXReadGPMetric(u32* cnt0, u32* cnt1);
void GXClearGPMetric(void);

/* debug primitives from the SDK's GXDraw (used by debug displays) */
void GXDrawCylinder(u8 numEdges);
void GXDrawSphere(u8 numMajor, u8 numMinor);

/* Port extension (not console API): identities for the frame interpolation of unlocked frame rates
 * (docs/FRAMERATE.md, "Tags (0.2.0)" there for the id ranges and rules). The game keeps running at 60 frames per
 * second; pictures between two game frames are drawn by the renderer from the newest game picture with the tagged
 * transforms interpolated. The tags only tell the renderer which draws belong to which camera view and object and
 * where those were; they never change the game or its picture. While frame interpolation is off (fixed 60, the
 * default) every call returns after one flag test. Tags never nest: a new object tag replaces the current one.
 *
 * GXPortInterpActive: GX_TRUE while the current game picture is recorded for interpolation (unlocked frame rates, the
 * flag every GXPortInterp call tests first), GX_FALSE with fixed 60. Game code may skip building the matrices or
 * points of its tags when it is false (the tags would ignore them anyway). It does not depend on the development switch
 * FZGX_INTERP_NO_NEW_TAGS (which only makes the 0.2.0 calls below ignore what they get), so a block guarded by it does
 * the same with and without the guard. It changes when the player switches the frame rate: normally between two game
 * pictures, but a change that the frame pacer applies at a safe point inside a game picture (frame_pacer::service)
 * switches it there, which costs at most that one picture's in-between smoothness. Example:
 *     if (GXPortInterpActive()) {
 *         Mtx m;
 *         mathutil_mtx_copy(effect_mtx, m);   (local matrices only: tags never use the matrix A/B or the stack)
 *         m[1][3] += rise;
 *         GXPortInterpObjectEx(0x30000u + (u16)effect->serial, NULL, m, NULL, 0);
 *     }
 *     ... draws ...
 *     GXPortInterpObjectEnd();
 *
 * GXPortInterpView: the draws from here on show camera view `view` (0..3) through `view_mtx` (world -> view; the
 * current projection is the view's camera projection) until GXPortInterpViewEnd. GXPortInterpCut: the camera of
 * `view` jumped in this frame (do not interpolate it).
 *
 * GXPortInterpObject: the draws until GXPortInterpObjectEnd belong to the object `id` (stable between frames, e.g. a
 * machine) placed by `world_mtx` (model -> world); id 0: the object is identified by the address of `world_mtx`
 * instead (a matrix that lives as long as the object, such as a ghost machine's Car.body_mtx). The tags of 0.1.x keep
 * this call; new tags use GXPortInterpObjectEx (the development switch FZGX_INTERP_NO_NEW_TAGS=1 ignores every Ex
 * call).
 * Same as GXPortInterpObjectEx(id, id ? NULL : world_mtx, world_mtx, NULL, 0).
 *
 * GXPortInterpObjectEx: as GXPortInterpObject; the object is identified by (the current camera view, id, key) - one
 * object per view, so per-screen animations of split screens stay apart. `key` (may be NULL) tells objects of the
 * same id apart, e.g. the address of the course object's work struct. Flags:
 *   GX_PORT_INTERP_IN_VIEW: `mtx` is model -> VIEW (matrix A = view * world, e.g. g_mtxa right after the game composed
 *     it; it is only read); the renderer takes world = inverse(the current view's view_mtx) * mtx. Only inside a view.
 *   GX_PORT_INTERP_PREV: `prev_mtx` (model -> world, also with IN_VIEW) is where the object was in the previous game
 *     picture; used only when the previous picture has no tag of this identity (an effect born in this frame).
 * An object that moved more than 60 m or turned by more than 90 degrees in one game frame is not interpolated (a
 * respawn, a reused identity, a pop of its orientation such as the countdown rings'): its draws show the newest
 * picture. GXPortInterpObjectEnd: no object from here on (it also ends GXPortInterpAnchor2D and GXPortInterpTexScroll).
 *
 * GXPortInterpQueue(item): the game queues `item` (an ordering-table node, a particle or line in a list, a sprite of
 * the font's sprite queue) to draw it later: the renderer notes the object, texture scrolls and 2D anchor current now
 * (or none). GXPortInterpDequeue(item), right before the item is drawn: makes what was noted for it current again (an
 * item never queued while recording: what was current at the first Dequeue of the run). GXPortInterpDequeue(NULL)
 * after the last item: back to what was current before the first Dequeue. (font.c sprite_order_insert /
 * sprite_order_draw_chain and sprite_put / sprite_queue_draw, ptclput.c, avline.c do this, so a tag or anchor around
 * the code that QUEUES the draws is enough.)
 *
 * GXPortInterpAnchor2D(x, y, z): the following ORTHOGRAPHIC (2D) draws show something at point (x, y, z) of the
 * current camera view's VIEW space (e.g. the translation column of matrix A of a name plate), belonging to the current
 * object if there is one. The replay moves these draws on the screen as that point moves (camera and object): the
 * change of its projected position becomes a translation of the draws, per view and for any aspect ratio. Perspective
 * draws are not affected. Outside a view's draws the last tagged view is used. The anchor ends at the next
 * GXPortInterpAnchor2D, GXPortInterpAnchor2DEnd, an object tag or ObjectEnd, a Dequeue, View / ViewEnd: END IT after
 * each anchored item (otherwise the next item's text jumps).
 * GXPortInterpAnchor2DEx(x, y, z, weight): the same, but the draws move by `weight` times the point's screen motion
 * (Anchor2D = weight 1). For 2D things placed on a line through a fixed screen point, e.g. lens flare sprites at
 * centre + k * (sun - centre): anchor each to the sun with weight k, and they keep their line.
 * GXPortInterpAnchor2DExXY(x, y, z, wx, wy): the same with a weight per screen axis (Anchor2DEx = wx = wy = weight):
 * the draws move by wx times the point's horizontal and wy times its vertical screen motion. For 2D things that follow
 * a point along one axis only, e.g. the chaser arrow (car_marker.c: x = centre + k * the chaser's projected x, y
 * fixed): wx = k / half the width, wy = 0.
 *
 * GXPortInterpTexScroll(texmtx, du, dv): the texture matrix `texmtx` (GX_TEXMTX0 .. GX_TEXMTX9, as loaded with
 * GXLoadTexMtxImm) of the following draws scrolls by (du, dv) per game frame: du / dv = the change since the previous
 * game frame of entries [0][3] / [1][3] of the matrix the game loads (only the change is used, so a wrap-around of the
 * scroll value is safe: give the change before the wrap). The replay at t subtracts (1 - t) * (du, dv) from them.
 * The scrolling matrices form a set (one entry per matrix); the set stays current for the following draws until
 * GXPortInterpTexScrollEnd (all matrices), ObjectEnd, View / ViewEnd or the end of the picture; TexScroll(texmtx, 0, 0)
 * removes one matrix, another TexScroll of the same matrix replaces its change. A new object tag and Anchor2D /
 * Anchor2DEnd KEEP the set. A Dequeue REPLACES it: with the set noted for the item at its Queue (an item queued
 * without scrolls: none), or the set current at the run's first Dequeue (an item never queued; Dequeue(NULL)).
 * du = dv = 0 ends that matrix's scroll. Example (a course mesh whose texture moves by 0.01 per frame along u):
 *     GXPortInterpTexScroll(GX_TEXMTX1, 0.01f, 0.0f);
 *     GXLoadTexMtxImm(tex_mtx, GX_TEXMTX1, GX_MTX2x4);   ... draws ...
 *     GXPortInterpTexScrollEnd();
 */
#define GX_PORT_INTERP_IN_VIEW 0x1u
#define GX_PORT_INTERP_PREV 0x2u
GXBool GXPortInterpActive(void);
void GXPortInterpView(u32 view, const Mtx view_mtx);
void GXPortInterpViewEnd(void);
void GXPortInterpCut(u32 view);
void GXPortInterpObject(u32 id, const Mtx world_mtx);
void GXPortInterpObjectEx(u32 id, const void* key, const Mtx mtx, const Mtx prev_mtx, u32 flags);
void GXPortInterpObjectEnd(void);
void GXPortInterpQueue(const void* item);
void GXPortInterpDequeue(const void* item);
void GXPortInterpAnchor2D(f32 x, f32 y, f32 z);
void GXPortInterpAnchor2DEx(f32 x, f32 y, f32 z, f32 weight);
void GXPortInterpAnchor2DExXY(f32 x, f32 y, f32 z, f32 wx, f32 wy);
void GXPortInterpAnchor2DEnd(void);
void GXPortInterpTexScroll(u32 texmtx, f32 du, f32 dv);
void GXPortInterpTexScrollEnd(void);

/* Port extension (not console API, 0.4.0): the shadow pass of the port's shadow quality option (docs/RENDERER.md
 * "Shadow pass", docs/SETTINGS.md "Graphics"). GXPortPassBegin(kind) before the game draws a shadow texture into a
 * corner of the EFB and copies it (GXCopyTex), GXPortPassEnd() after the copy: at the higher qualities the renderer
 * sends those draws, clears and copies to a separate target of more pixels (the copy's texture gets them too), so the
 * shadow is sharper; the EFB and every other draw stay as they are. At the normal quality (the default) both return
 * at once. They never change the game or its state. Kinds: */
#define GX_PORT_PASS_CAR_SHADOW 1u  /* shadowmap.c car_shadow_prerender: a machine's 64 x 64 shadow texture */
#define GX_PORT_PASS_ROCK_SHADOW 2u /* phys.c phys_shadow_pre_render: story chapter 2's boulder shadows */
void GXPortPassBegin(u32 kind);
void GXPortPassEnd(void);

/* Port extension (not console API, 0.6.0): an EFB copy read back into memory (docs/RENDERER.md "Copies read by the
 * CPU"). On the console GXCopyTex writes the texels into main memory; natively the copy stays on the GPU (the byte
 * order contract at the top of this file), which is all a copy needs that only the GPU samples. Game code calls
 * GXPortCopyToMemory(dest, size) right where the console's CPU or a DMA reads the copy's memory: the race captures
 * that game.c game_event_capture_store sends to ARAM for the Master-class staff roll. Then:
 *  - the last copy kept at `dest` is read back from the GPU (one wait for the GPU on the calling thread, which the
 *    stall catcher names a readback, "a picture read by the CPU");
 *  - it is reduced to the console's size, the copy's native width x height (320 x 224 for a half-size copy of a
 *    640 x 448 picture), by averaging the internal-resolution pixels of each native texel; of a picture widened for
 *    an ultrawide screen (docs/WIDESCREEN.md) only the middle part is taken, the console's 16:9 view;
 *  - it is written at `dest` in the copy's GX texel format and tile layout as the console's copy writes it (I8:
 *    blocks of 8 x 4 texels, 71680 bytes for 320 x 224), at most `size` bytes;
 *  - the GPU copy is forgotten: from then on the memory is the copy, and a later GXInitTexObj on `dest` samples
 *    those bytes.
 * Returns GX_TRUE when the bytes were written. Returns GX_FALSE, leaving the memory as it was, when no copy is kept at
 * `dest` (also when the game wrote that memory after the copy: the port cannot tell which bytes it wrote, so it keeps
 * them all and drops the copy; on the console the bytes the game did not write would hold the copy's texels, a case
 * the game never makes) or the read-back failed. It changes nothing else: no game state, no picture, no sound. The
 * bytes differ slightly from a console capture (the port's EFB holds 8 bits per colour channel, the console's 6 in
 * the game's RGBA6 pixel format). */
GXBool GXPortCopyToMemory(void* dest, u32 size);

DOLPHIN_EXTERN_C_END

#endif
