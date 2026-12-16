// GX state API: initialisation, FIFO/sync bookkeeping, transform, lighting, texture coordinate
// generation, TEV, indirect texturing, pixel engine, EFB copies and peeks.
//
// Every setter flushes the pending batch first (gx_vertex.cpp) and then writes the uniform blocks
// the shaders read (uniforms.h). Nothing here models GameCube registers.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "dolphin/vi.h"
#include "../render.h"
#include "gx_internal.h"
#include "interp.h"
#include "texdecode.h"

namespace fzgx::render::gx {

State g;

namespace {

GXFifoObj g_fifo_obj;

inline FifoObj& fifo_of(GXFifoObj* f) { return *reinterpret_cast<FifoObj*>(f); }

uint32_t chan_word(GXBool enable, GXColorSrc amb_src, GXColorSrc mat_src, u32 light_mask, GXDiffuseFn diff_fn,
                   GXAttnFn attn_fn) {
  // the console library forces "no diffuse function" for specular lights
  if (attn_fn == GX_AF_SPEC) diff_fn = GX_DF_NONE;
  const uint32_t attn = attn_fn == GX_AF_SPEC ? 1u : (attn_fn == GX_AF_SPOT ? 2u : 0u);
  return (enable ? kChanLighting : 0u) | (mat_src == GX_SRC_VTX ? kChanMatVtx : 0u) |
         (amb_src == GX_SRC_VTX ? kChanAmbVtx : 0u) | ((light_mask & 0xFFu) << kChanLightShift) |
         (((uint32_t)diff_fn & 3u) << kChanDiffShift) | (attn << kChanAttnShift);
}

// ---- TEV stage word layout (see gx.frag) -------------------------------------------------------
// stage.x colour: a 0-3, b 4-7, c 8-11, d 12-15, bias 16-17, sub 18, clamp 19, scale 20-21, dest 22-23
// stage.y alpha:  a 0-2, b 3-5, c 6-8,  d 9-11,  bias 16-17, sub 18, clamp 19, scale 20-21, dest 22-23
// stage.z order:  texcoord 0-3 (15 none), texmap 4-7 (15 none), ras 8-10, kcsel 11-15, kasel 16-20,
//                 ras swap 21-22, tex swap 23-24
// stage.w indirect: stage 0-1, format 2-3, bias 4-6, alpha 7-8, matrix 9-12, wrap s 13-15,
//                 wrap t 16-18, lod 19, add prev 20
inline void set_bits(uint32_t& w, int lo, int n, uint32_t v) {
  const uint32_t m = ((1u << n) - 1u) << lo;
  w = (w & ~m) | ((v << lo) & m);
}

void set_op(uint32_t& w, GXTevOp op, GXTevBias bias, GXTevScale scale, GXBool clamp, GXTevRegID out) {
  uint32_t b, sub, sc;
  if ((uint32_t)op <= GX_TEV_SUB) {
    b = (uint32_t)bias & 3u;
    sub = (uint32_t)op & 1u;
    sc = (uint32_t)scale & 3u;
  } else {  // compare modes: bias field 3, the scale field selects the comparison
    b = 3;
    sub = (uint32_t)op & 1u;
    sc = ((uint32_t)op >> 1) & 3u;
  }
  set_bits(w, 16, 2, b);
  set_bits(w, 18, 1, sub);
  set_bits(w, 19, 1, clamp ? 1u : 0u);
  set_bits(w, 20, 2, sc);
  set_bits(w, 22, 2, (uint32_t)out & 3u);
}

uint32_t ras_sel(GXChannelID c) {
  switch (c) {
    case GX_COLOR0: case GX_ALPHA0: case GX_COLOR0A0: return 0;
    case GX_COLOR1: case GX_ALPHA1: case GX_COLOR1A1: return 1;
    case GX_ALPHA_BUMP: return 5;
    case GX_ALPHA_BUMPN: return 6;
    default: return 7;  // zero
  }
}

inline void color4(float* d, GXColor c) {
  d[0] = c.r / 255.0f, d[1] = c.g / 255.0f, d[2] = c.b / 255.0f, d[3] = c.a / 255.0f;
}

bool is_depth_copy(uint32_t fmt) {
  switch (fmt) {
    case GX_TF_Z8: case GX_TF_Z16: case GX_TF_Z24X8: case GX_CTF_Z4: case GX_CTF_Z8M: case GX_CTF_Z8L:
    case GX_CTF_Z16L: return true;
    default: return false;
  }
}

void clear_rect(const uint16_t r[4]) {
  Backend* be = backend();
  if (!be) return;
  const bool efb_alpha = g.pixel_fmt == GX_PF_RGBA6_Z24;
  uint8_t rgba[4] = {g.clear_color[0], g.clear_color[1], g.clear_color[2], efb_alpha ? g.clear_color[3] : (uint8_t)255};
  // formats without alpha keep the EFB alpha at 255 so destination-alpha blending reads 1
  const bool alpha = efb_alpha ? g.alpha_update : true;
  be->clear_efb(Rect{r[0], r[1], r[2], r[3]}, g.color_update, alpha, g.z_enable && g.z_update, rgba, g.clear_z);
  if (interp::g_recording)
    interp::record_clear(Rect{r[0], r[1], r[2], r[3]}, g.color_update, alpha, g.z_enable && g.z_update, rgba, g.clear_z);
}

uint32_t xfb_lines(uint32_t efb_height, uint32_t iscale) {
  if (!iscale) return efb_height;
  const uint32_t count = (efb_height - 1) * 0x100;
  uint32_t real = count / iscale + 1;
  uint32_t s = iscale;
  if (s > 0x80 && s < 0x100) {
    while (s % 2 == 0) s /= 2;
    if (efb_height % s == 0) real++;
  }
  return std::min(real, 0x400u);
}

void draw_debug_shape(void (*emit)(int), int arg) {
  // the SDK's debug shapes use vertex format 3 with direct f32 position and normal
  uint8_t desc[GX_VA_MAX_ATTR];
  std::memcpy(desc, g.vtx_desc, sizeof desc);
  const bool nbt = g.nbt;
  AttrFmt vat3[GX_VA_MAX_ATTR];
  std::memcpy(vat3, g.vat[GX_VTXFMT3], sizeof vat3);
  GXClearVtxDesc();
  GXSetVtxDesc(GX_VA_POS, GX_DIRECT);
  GXSetVtxDesc(GX_VA_NRM, GX_DIRECT);
  GXSetVtxAttrFmt(GX_VTXFMT3, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
  GXSetVtxAttrFmt(GX_VTXFMT3, GX_VA_NRM, GX_NRM_XYZ, GX_F32, 0);
  emit(arg);
  flush();
  std::memcpy(g.vtx_desc, desc, sizeof desc);
  g.nbt = nbt;
  std::memcpy(g.vat[GX_VTXFMT3], vat3, sizeof vat3);
  g.vtx_layout_version++;
}

void emit_cylinder(int edges) {
  edges = std::max(edges, 3);
  const float step = 6.2831853f / (float)edges;
  GXBegin(GX_TRIANGLESTRIP, GX_VTXFMT3, (u16)((edges + 1) * 2));
  for (int i = 0; i <= edges; i++) {
    const float c = std::cos(i * step), s = std::sin(i * step);
    GXPosition3f32(c, s, -1.0f);
    GXNormal3f32(c, s, 0.0f);
    GXPosition3f32(c, s, 1.0f);
    GXNormal3f32(c, s, 0.0f);
  }
  GXEnd();
  for (int cap = 0; cap < 2; cap++) {
    const float z = cap ? 1.0f : -1.0f;
    GXBegin(GX_TRIANGLEFAN, GX_VTXFMT3, (u16)(edges + 2));
    GXPosition3f32(0.0f, 0.0f, z);
    GXNormal3f32(0.0f, 0.0f, z);
    for (int i = 0; i <= edges; i++) {
      const int k = cap ? i : edges - i;
      GXPosition3f32(std::cos(k * step), std::sin(k * step), z);
      GXNormal3f32(0.0f, 0.0f, z);
    }
    GXEnd();
  }
}

int g_sphere_minor = 8;
void emit_sphere(int major) {
  major = std::max(major, 2);
  const int minor = std::max(g_sphere_minor, 3);
  for (int i = 0; i < major; i++) {
    const float a0 = 3.14159265f * ((float)i / major - 0.5f), a1 = 3.14159265f * ((float)(i + 1) / major - 0.5f);
    GXBegin(GX_TRIANGLESTRIP, GX_VTXFMT3, (u16)((minor + 1) * 2));
    for (int j = 0; j <= minor; j++) {
      const float b = 6.2831853f * (float)j / minor;
      for (const float a : {a1, a0}) {
        const float x = std::cos(a) * std::cos(b), y = std::cos(a) * std::sin(b), z = std::sin(a);
        GXPosition3f32(x, y, z);
        GXNormal3f32(x, y, z);
      }
    }
    GXEnd();
  }
}

}  // namespace

void update_fog_range_disabled() { g.pu.fog_info[2] = 0; }

void set_default_state(const GXRenderModeObj* rm) {
  static const float ident[3][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}};
  const u16 w = rm ? rm->fbWidth : 640, h = rm ? rm->efbHeight : 480;
  g.vu = VertexUniforms{};
  g.pu = PixelUniforms{};
  g.vu_version++;
  g.pu_version++;

  for (int i = 0; i < 8; i++) GXSetTexCoordGen2((GXTexCoordID)i, GX_TG_MTX2x4, (GXTexGenSrc)(GX_TG_TEX0 + i), GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
  GXSetNumTexGens(1);
  GXClearVtxDesc();
  for (int f = 0; f < GX_MAX_VTXFMT; f++)
    for (int a = 0; a < GX_VA_MAX_ATTR; a++) g.vat[f][a] = AttrFmt{};
  for (auto& a : g.arrays) a = ArrayDesc{};
  g.vtx_layout_version++;
  GXSetLineWidth(6, GX_TO_ZERO);
  GXSetPointSize(6, GX_TO_ZERO);
  for (int i = 0; i < 8; i++) GXEnableTexOffsets((GXTexCoordID)i, GX_FALSE, GX_FALSE);

  GXLoadPosMtxImm(ident, GX_PNMTX0);
  GXLoadNrmMtxImm(ident, GX_PNMTX0);
  GXLoadTexMtxImm(ident, GX_IDENTITY, GX_MTX3x4);
  GXLoadTexMtxImm(ident, GX_PTIDENTITY, GX_MTX3x4);
  GXSetCurrentMtx(GX_PNMTX0);
  GXSetViewport(0.0f, 0.0f, (f32)w, (f32)h, 0.0f, 1.0f);
  static const Mtx44 ortho = {{2.0f / 640, 0, 0, -1}, {0, -2.0f / 480, 0, 1}, {0, 0, -1, 0}, {0, 0, 0, 1}};
  GXSetProjection(ortho, GX_ORTHOGRAPHIC);
  GXSetCoPlanar(GX_FALSE);
  GXSetCullMode(GX_CULL_BACK);
  GXSetClipMode(GX_CLIP_ENABLE);
  GXSetScissor(0, 0, w, h);
  GXSetScissorBoxOffset(0, 0);

  GXSetNumChans(0);
  GXSetChanCtrl(GX_COLOR0A0, GX_FALSE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHT_NULL, GX_DF_NONE, GX_AF_NONE);
  GXSetChanCtrl(GX_COLOR1A1, GX_FALSE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHT_NULL, GX_DF_NONE, GX_AF_NONE);
  GXSetChanAmbColor(GX_COLOR0A0, GXColor{0, 0, 0, 0});
  GXSetChanAmbColor(GX_COLOR1A1, GXColor{0, 0, 0, 0});
  GXSetChanMatColor(GX_COLOR0A0, GXColor{255, 255, 255, 255});
  GXSetChanMatColor(GX_COLOR1A1, GXColor{255, 255, 255, 255});

  for (auto& t : g.texmap) t = TexObj{};
  for (bool& l : g.texmap_loaded) l = false;
  GXInvalidateTexAll();

  for (int s = 0; s < 16; s++) {
    if (s < 8)
      GXSetTevOrder((GXTevStageID)s, (GXTexCoordID)s, (GXTexMapID)s, GX_COLOR0A0);
    else
      GXSetTevOrder((GXTevStageID)s, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR_NULL);
    GXSetTevOp((GXTevStageID)s, GX_REPLACE);
    GXSetTevKColorSel((GXTevStageID)s, GX_TEV_KCSEL_1_4);
    GXSetTevKAlphaSel((GXTevStageID)s, GX_TEV_KASEL_1);
    GXSetTevSwapMode((GXTevStageID)s, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GXSetTevDirect((GXTevStageID)s);
  }
  GXSetNumTevStages(1);
  GXSetTevSwapModeTable(GX_TEV_SWAP0, GX_CH_RED, GX_CH_GREEN, GX_CH_BLUE, GX_CH_ALPHA);
  GXSetTevSwapModeTable(GX_TEV_SWAP1, GX_CH_RED, GX_CH_RED, GX_CH_RED, GX_CH_ALPHA);
  GXSetTevSwapModeTable(GX_TEV_SWAP2, GX_CH_GREEN, GX_CH_GREEN, GX_CH_GREEN, GX_CH_ALPHA);
  GXSetTevSwapModeTable(GX_TEV_SWAP3, GX_CH_BLUE, GX_CH_BLUE, GX_CH_BLUE, GX_CH_ALPHA);
  for (int r = 0; r < 4; r++) GXSetTevColor((GXTevRegID)r, GXColor{255, 255, 255, 255});
  for (int k = 0; k < 4; k++) GXSetTevKColor((GXTevKColorID)k, GXColor{0, 0, 0, 0});
  GXSetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
  GXSetZTexture(GX_ZT_DISABLE, GX_TF_Z8, 0);
  GXSetNumIndStages(0);
  for (int i = 0; i < 4; i++) {
    GXSetIndTexOrder((GXIndTexStageID)i, (GXTexCoordID)i, (GXTexMapID)i);
    GXSetIndTexCoordScale((GXIndTexStageID)i, GX_ITS_1, GX_ITS_1);
  }

  GXSetFog(GX_FOG_NONE, 0.0f, 1.0f, 0.1f, 1.0f, GXColor{0, 0, 0, 0});
  GXSetFogRangeAdj(GX_FALSE, 0, nullptr);
  GXSetBlendMode(GX_BM_NONE, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
  GXSetColorUpdate(GX_TRUE);
  GXSetAlphaUpdate(GX_TRUE);
  GXSetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
  GXSetZCompLoc(GX_TRUE);
  GXSetDither(GX_TRUE);
  GXSetDstAlpha(GX_FALSE, 0);
  GXSetPixelFmt(GX_PF_RGB8_Z24, GX_ZC_LINEAR);
  GXPokeAlphaRead(GX_READ_FF);

  GXSetDispCopySrc(0, 0, w, h);
  GXSetDispCopyDst(w, h);
  GXSetDispCopyYScale(1.0f);
  GXSetCopyClamp((GXFBClamp)(GX_CLAMP_TOP | GX_CLAMP_BOTTOM));
  GXSetCopyFilter(rm ? rm->aa : GX_FALSE, rm ? rm->sample_pattern : nullptr, GX_TRUE, rm ? rm->vfilter : nullptr);
  GXSetDispCopyGamma(GX_GM_1_0);
  GXSetDispCopyFrame2Field(0);
  GXSetTexCopySrc(0, 0, w, h);
  GXSetTexCopyDst(w, h, GX_TF_RGBA8, GX_FALSE);
  GXSetCopyClear(GXColor{64, 64, 64, 255}, 0xFFFFFF);
  g.pu.efb[0] = 1.0f;
}

// ---- the shadow pass (0.4.0, gx.h GXPortPassBegin / GXPortPassEnd; docs/RENDERER.md "Shadow pass") ---------------
// The machines' shadow textures are the console's 64 x 64 copy of a 128 x 128 corner of the EFB (shadowmap.c), story
// chapter 2's boulder shadows a 320 x 224 view drawn over the screen at twice its size (phys.c). At the higher shadow
// qualities their draws, clears and copies go to a target of their own of `mult` times the internal resolution
// (Backend::begin_pass), so their textures get that many more pixels; the EFB keeps its contents (the backend clears
// the corner as the game's copies do), so that nothing outside the shadows changes.
ShadowPass g_pass;

namespace {

// The pass target's side at most this many pixels: a machine's shadow texture (half of it: the game's mipmap copy) at
// most 1024 (30 machines at Very high and the internal resolution 3x: 768 x 768 with their detail levels, 94 MB).
constexpr int kPassMaxSide = 2048;

// The scissor box in native EFB pixels, as a draw gets it (gx_vertex.cpp flush).
Rect scissor_rect() {
  int x0 = (int)g.scissor[0] - g.scissor_offset[0], y0 = (int)g.scissor[1] - g.scissor_offset[1];
  int x1 = x0 + (int)g.scissor[2], y1 = y0 + (int)g.scissor[3];
  x0 = std::max(x0, 0), y0 = std::max(y0, 0);
  x1 = std::min(x1, 640), y1 = std::min(y1, 528);
  return Rect{x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0)};
}

Rect union_rect(const Rect& a, const Rect& b) {
  if (a.w <= 0 || a.h <= 0) return b;
  if (b.w <= 0 || b.h <= 0) return a;
  const int x0 = std::min(a.x, b.x), y0 = std::min(a.y, b.y);
  const int x1 = std::max(a.x + a.w, b.x + b.w), y1 = std::max(a.y + a.h, b.y + b.h);
  return Rect{x0, y0, x1 - x0, y1 - y0};
}

// The log line of a pass whose kind, multiple or size is new (the shadow quality tests look for it).
void report_pass(uint32_t kind, int mult, const Rect& r) {
  static int last[3][3] = {};
  const int k = kind == GX_PORT_PASS_ROCK_SHADOW ? 2 : kind == GX_PORT_PASS_CAR_SHADOW ? 1 : 0;
  Backend* be = backend();
  const int w = (r.x + r.w) * be->scale_x() * mult, h = (r.y + r.h) * be->scale_y() * mult;
  if (last[k][0] == mult && last[k][1] == w && last[k][2] == h) return;
  last[k][0] = mult, last[k][1] = w, last[k][2] = h;
  std::printf("render: shadow pass (%s) at %dx the internal resolution: a %dx%d target\n",
              k == 2 ? "the boulders' shadows" : k == 1 ? "a machine's shadow" : "other", mult, w, h);
  std::fflush(stdout);
}

void pass_end() {
  g_pass.pending = false;
  if (!g_pass.on) return;
  flush();  // (the pass's last draws go to its target)
  if (Backend* be = backend()) be->end_pass();
  g_pass.on = false;
  if (interp::g_recording) interp::record_pass(0, Rect{});
}

}  // namespace

void pass_start(const Rect& first) {
  g_pass.pending = false;
  Backend* be = backend();
  const int quality = shadow_quality();
  if (!be || quality <= 1 || first.w <= 0 || first.h <= 0) return;
  int mult = quality;
  if (g_pass.kind == GX_PORT_PASS_ROCK_SHADOW) {
    mult = 2;  // the boulders' view is half the screen's resolution: High and Very high draw it at full resolution
  } else {
    const int scale = std::max(be->scale_x(), be->scale_y()), side = std::max(first.x + first.w, first.y + first.h);
    while (mult > 1 && side * scale * mult > kPassMaxSide) mult--;
  }
  if (mult <= 1 || !be->begin_pass(mult, first)) return;
  g_pass.on = true;
  g_pass.mult = mult;
  g_pass.rect = first;
  report_pass(g_pass.kind, mult, first);
  if (interp::g_recording) interp::record_pass(mult, first);
}

bool pass_suspend() {
  if (!g_pass.on) return false;
  if (Backend* be = backend()) be->end_pass();
  return true;
}

void pass_resume() {
  Backend* be = backend();
  if (!be || !be->begin_pass(g_pass.mult, g_pass.rect)) g_pass.on = false;  // (the rest draws into the EFB)
}

}  // namespace fzgx::render::gx

using namespace fzgx::render;
using namespace fzgx::render::gx;

extern "C" {

// ---- render modes (values of the console library's standard modes) ----------------------------

#define FZGX_SP6 {{6, 6}, {6, 6}, {6, 6}, {6, 6}, {6, 6}, {6, 6}, {6, 6}, {6, 6}, {6, 6}, {6, 6}, {6, 6}, {6, 6}}
#define FZGX_SPAA {{3, 2}, {9, 6}, {3, 10}, {3, 2}, {9, 6}, {3, 10}, {9, 2}, {3, 6}, {9, 10}, {9, 2}, {3, 6}, {9, 10}}
GXRenderModeObj GXNtsc240Ds = {VI_TVMODE_NTSC_DS, 640, 240, 240, 40, 0, 640, 480, VI_XFBMODE_SF, 0, 0, FZGX_SP6, {0, 0, 21, 22, 21, 0, 0}};
GXRenderModeObj GXNtsc240DsAa = {VI_TVMODE_NTSC_DS, 640, 240, 240, 40, 0, 640, 480, VI_XFBMODE_SF, 0, 1, FZGX_SPAA, {0, 0, 21, 22, 21, 0, 0}};
GXRenderModeObj GXNtsc240Int = {VI_TVMODE_NTSC_INT, 640, 240, 240, 40, 0, 640, 480, VI_XFBMODE_SF, 1, 0, FZGX_SP6, {0, 0, 21, 22, 21, 0, 0}};
GXRenderModeObj GXNtsc240IntAa = {VI_TVMODE_NTSC_INT, 640, 240, 240, 40, 0, 640, 480, VI_XFBMODE_SF, 1, 1, FZGX_SPAA, {0, 0, 21, 22, 21, 0, 0}};
GXRenderModeObj GXNtsc480IntDf = {VI_TVMODE_NTSC_INT, 640, 480, 480, 40, 0, 640, 480, VI_XFBMODE_DF, 0, 0, FZGX_SP6, {8, 8, 10, 12, 10, 8, 8}};
GXRenderModeObj GXNtsc480Int = {VI_TVMODE_NTSC_INT, 640, 480, 480, 40, 0, 640, 480, VI_XFBMODE_DF, 0, 0, FZGX_SP6, {0, 0, 21, 22, 21, 0, 0}};
GXRenderModeObj GXNtsc480IntAa = {VI_TVMODE_NTSC_INT, 640, 242, 480, 40, 0, 640, 480, VI_XFBMODE_DF, 0, 1, FZGX_SPAA, {4, 8, 12, 16, 12, 8, 4}};
GXRenderModeObj GXNtsc480Prog = {VI_TVMODE_NTSC_PROG, 640, 480, 480, 40, 0, 640, 480, VI_XFBMODE_SF, 0, 0, FZGX_SP6, {0, 0, 21, 22, 21, 0, 0}};
GXRenderModeObj GXNtsc480ProgAa = {VI_TVMODE_NTSC_PROG, 640, 242, 480, 40, 0, 640, 480, VI_XFBMODE_SF, 0, 1, FZGX_SPAA, {4, 8, 12, 16, 12, 8, 4}};
GXRenderModeObj GXMpal480IntDf = {VI_TVMODE_MPAL_INT, 640, 480, 480, 40, 0, 640, 480, VI_XFBMODE_DF, 0, 0, FZGX_SP6, {8, 8, 10, 12, 10, 8, 8}};
GXRenderModeObj GXPal528IntDf = {VI_TVMODE_PAL_INT, 640, 528, 528, 40, 0, 640, 528, VI_XFBMODE_DF, 0, 0, FZGX_SP6, {8, 8, 10, 12, 10, 8, 8}};
GXRenderModeObj GXEurgb60Hz480IntDf = {VI_TVMODE_EURGB60_INT, 640, 480, 480, 40, 0, 640, 480, VI_XFBMODE_DF, 0, 0, FZGX_SP6, {8, 8, 10, 12, 10, 8, 8}};

// ---- init / FIFO / sync ------------------------------------------------------------------------

GXFifoObj* GXInit(void* base, u32 size) {
  flush();
  g = State{};
  g.initialized = true;
  set_default_state(&GXNtsc480IntDf);
  GXInitFifoBase(&g_fifo_obj, base, size);
  GXSetCPUFifo(&g_fifo_obj);
  GXSetGPFifo(&g_fifo_obj);
  return &g_fifo_obj;
}

void GXInitFifoBase(GXFifoObj* fifo, void* base, u32 size) {
  if (!fifo) return;
  FifoObj& f = fifo_of(fifo);
  f.base = base;
  f.size = size;
  f.read = f.write = base;
}

void GXInitFifoPtrs(GXFifoObj* fifo, void* readPtr, void* writePtr) {
  if (!fifo) return;
  fifo_of(fifo).read = readPtr;
  fifo_of(fifo).write = writePtr;
}

void GXSetCPUFifo(GXFifoObj* fifo) { g.cpu_fifo = fifo; }
void GXSetGPFifo(GXFifoObj* fifo) { g.gp_fifo = fifo; }
GXFifoObj* GXGetCPUFifo(void) { return g.cpu_fifo; }
GXFifoObj* GXGetGPFifo(void) { return g.gp_fifo; }
void GXSaveCPUFifo(GXFifoObj*) {}

void GXGetGPStatus(GXBool* overhi, GXBool* underlow, GXBool* readIdle, GXBool* cmdIdle, GXBool* brkpt) {
  // commands execute immediately: the "GPU" is always idle and its FIFO empty
  if (overhi) *overhi = GX_FALSE;
  if (underlow) *underlow = GX_TRUE;
  if (readIdle) *readIdle = GX_TRUE;
  if (cmdIdle) *cmdIdle = GX_TRUE;
  if (brkpt) *brkpt = GX_FALSE;
}

void GXGetFifoPtrs(GXFifoObj* fifo, void** readPtr, void** writePtr) {
  void* r = fifo ? fifo_of(fifo).read : nullptr;
  void* w = fifo ? fifo_of(fifo).write : nullptr;
  if (readPtr) *readPtr = r;
  if (writePtr) *writePtr = w;
}

void GXResetWriteGatherPipe(void) {}
void GXSetMisc(u32, u32) {}
void GXFlush(void) { flush(); }
void __GXSetDirtyState(void) {}

void GXSetDrawSync(u16 token) {
  flush();
  g.draw_sync_token = token;
  if (g.draw_sync_cb) run_interrupt(g.draw_sync_cb, token);
}

u16 GXReadDrawSync(void) { return g.draw_sync_token; }

void GXSetDrawDone(void) {
  flush();
  if (g.draw_done_cb) run_interrupt_done(g.draw_done_cb);
}

void GXWaitDrawDone(void) { flush(); }

void GXDrawDone(void) {
  GXSetDrawDone();
  GXWaitDrawDone();
}

GXDrawSyncCallback GXSetDrawSyncCallback(GXDrawSyncCallback cb) {
  GXDrawSyncCallback old = g.draw_sync_cb;
  g.draw_sync_cb = cb;
  return old;
}

GXDrawDoneCallback GXSetDrawDoneCallback(GXDrawDoneCallback cb) {
  GXDrawDoneCallback old = g.draw_done_cb;
  g.draw_done_cb = cb;
  return old;
}

// ---- texture coordinate generation ----------------------------------------------------------------

void GXSetTexCoordGen2(GXTexCoordID dst_coord, GXTexGenType func, GXTexGenSrc src_param, u32 mtx, GXBool normalize,
                       u32 postmtx) {
  if (dst_coord >= GX_MAX_TEXCOORD) return;
  const uint32_t t[2] = {((uint32_t)func & 15u) | (((uint32_t)src_param & 31u) << 4) | ((normalize ? 1u : 0u) << 9),
                         postmtx >= GX_PTTEXMTX0 ? std::min<u32>(postmtx - GX_PTTEXMTX0, 61) : 61u};
  vu_write(g.vu.texgen[dst_coord], t, sizeof t);
  g.texgen_mtx[dst_coord] = std::min<u32>(mtx, 60);  // applied when vertices are decoded
}

void GXSetNumTexGens(u8 nTexGens) { vu_set(g.vu.counts[1], (uint32_t)std::min<u8>(nTexGens, 8)); }

// ---- geometry / transform -------------------------------------------------------------------------

void GXSetLineWidth(u8 width, GXTexOffset texOffsets) {
  vu_changed();
  g.line_width = width;
  g.line_tex_offset = (uint8_t)texOffsets;
  g.vu.raster[0] = width / 6.0f;
}

void GXSetPointSize(u8 pointSize, GXTexOffset texOffsets) {
  vu_changed();
  g.point_size = pointSize;
  g.point_tex_offset = (uint8_t)texOffsets;
  g.vu.raster[1] = pointSize / 6.0f;
}

void GXEnableTexOffsets(GXTexCoordID coord, GXBool line_enable, GXBool point_enable) {
  if (coord >= GX_MAX_TEXCOORD) return;
  vu_changed();
  g.tex_offset_enable[coord] = (line_enable ? 1 : 0) | (point_enable ? 2 : 0);
  g.vu.texgen[coord][2] = g.tex_offset_enable[coord];
}

void GXSetCullMode(GXCullMode mode) { raster_set(g.cull, (uint8_t)mode); }

void GXSetCoPlanar(GXBool enable) { g.coplanar = enable != 0; }

void GXSetProjection(const Mtx44 m, GXProjectionType type) {
  f32 v[7];
  v[0] = (f32)type;
  v[1] = m[0][0];
  v[3] = m[1][1];
  v[5] = m[2][2];
  v[6] = m[2][3];
  if (type == GX_PERSPECTIVE) {
    v[2] = m[0][2];
    v[4] = m[1][2];
  } else {
    v[2] = m[0][3];
    v[4] = m[1][3];
  }
  GXSetProjectionv(v);
}

void GXSetProjectionv(const f32* p) {
  const uint32_t type = p[0] != 0.0f ? GX_ORTHOGRAPHIC : GX_PERSPECTIVE;
  float d[8];
  for (int i = 0; i < 6; i++) d[i] = p[1 + i];
  d[6] = type == GX_ORTHOGRAPHIC ? 1.0f : 0.0f;
  d[7] = 0.0f;
  // a change ends the pending batch first (vu_write), so that its draws keep the projection type they were made with:
  // the texture options apply to 3D (perspective) draws only, decided when the batch's textures are resolved
  // (gx_texture.cpp resolve_textures)
  vu_write(g.vu.proj, d, sizeof d);
  g.proj_type = type;
  for (int i = 0; i < 6; i++) g.proj[i] = p[1 + i];
}

void GXGetProjectionv(f32* p) {
  p[0] = (f32)g.proj_type;
  for (int i = 0; i < 6; i++) p[1 + i] = g.proj[i];
}

void GXLoadPosMtxImm(const Mtx mtx, u32 id) {
  if (id > 61) return;
  for (int r = 0; r < 3; r++)
    for (int c = 0; c < 4; c++) g.xf_pos[id + r][c] = mtx[r][c];
  vu_write(g.vu.posmtx[id], g.xf_pos[id], sizeof(float) * 12);
}

void GXLoadNrmMtxImm(const Mtx mtx, u32 id) {
  if (id > 29) return;
  for (int r = 0; r < 3; r++)
    for (int c = 0; c < 3; c++) g.xf_nrm[id * 3 + r * 3 + c] = mtx[r][c];
  vu_write(reinterpret_cast<float*>(g.vu.nrmmtx) + id * 3, g.xf_nrm + id * 3, sizeof(float) * 9);
}

void GXLoadTexMtxImm(const f32 mtx[][4], u32 id, GXTexMtxType type) {
  if (id >= GX_PTTEXMTX0) {  // post-transform matrices are always 3x4
    const u32 row = id - GX_PTTEXMTX0;
    if (row > 61) return;
    for (int r = 0; r < 3; r++)
      for (int c = 0; c < 4; c++) g.xf_post[row + r][c] = mtx[r][c];
    vu_write(g.vu.postmtx[row], g.xf_post[row], sizeof(float) * 12);
    return;
  }
  if (id > 61) return;
  const int rows = type == GX_MTX2x4 ? 2 : 3;
  for (int r = 0; r < rows; r++)
    for (int c = 0; c < 4; c++) g.xf_pos[id + r][c] = mtx[r][c];
  vu_write(g.vu.posmtx[id], g.xf_pos[id], sizeof(float) * 4 * rows);
}

void GXSetCurrentMtx(u32 id) {  // applied to vertices when they are decoded: no flush
  g.cur_pnmtx = std::min<u32>(id, 61);
}

void GXSetViewport(f32 left, f32 top, f32 wd, f32 ht, f32 nearz, f32 farz) {
  const float vp[6] = {left, top, wd, ht, nearz, farz};
  if (std::memcmp(g.viewport, vp, sizeof vp) != 0) {
    flush();
    std::memcpy(g.viewport, vp, sizeof vp);
  }
  const float size[2] = {wd, ht};
  vu_write(&g.vu.raster[2], size, sizeof size);
}

void GXSetViewportJitter(f32 left, f32 top, f32 wd, f32 ht, f32 nearz, f32 farz, u32 field) {
  if (field == 0) top -= 0.5f;
  GXSetViewport(left, top, wd, ht, nearz, farz);
}

void GXGetViewportv(f32* vp) {
  for (int i = 0; i < 6; i++) vp[i] = g.viewport[i];
}

void GXSetScissor(u32 left, u32 top, u32 wd, u32 ht) {
  const uint32_t sc[4] = {left, top, wd, ht};
  if (std::memcmp(g.scissor, sc, sizeof sc) == 0) return;
  flush();
  std::memcpy(g.scissor, sc, sizeof sc);
}

void GXGetScissor(u32* left, u32* top, u32* wd, u32* ht) {
  if (left) *left = g.scissor[0];
  if (top) *top = g.scissor[1];
  if (wd) *wd = g.scissor[2];
  if (ht) *ht = g.scissor[3];
}

void GXSetScissorBoxOffset(s32 x_off, s32 y_off) {
  if (g.scissor_offset[0] == x_off && g.scissor_offset[1] == y_off) return;
  flush();
  g.scissor_offset[0] = x_off;
  g.scissor_offset[1] = y_off;
}

void GXSetClipMode(GXClipMode mode) { g.clip_mode = (uint8_t)mode; }

// ---- lighting ----------------------------------------------------------------------------------------

void GXInitLightAttn(GXLightObj* lt_obj, f32 a0, f32 a1, f32 a2, f32 k0, f32 k1, f32 k2) {
  LightObj* l = reinterpret_cast<LightObj*>(lt_obj);
  l->a[0] = a0, l->a[1] = a1, l->a[2] = a2;
  l->k[0] = k0, l->k[1] = k1, l->k[2] = k2;
}

void GXInitLightSpot(GXLightObj* lt_obj, f32 cutoff, GXSpotFn spot_func) {
  LightObj* l = reinterpret_cast<LightObj*>(lt_obj);
  if (cutoff <= 0.0f || cutoff > 90.0f) spot_func = GX_SP_OFF;
  const float cr = std::cos(cutoff * 3.14159265f / 180.0f);
  float a0 = 1.0f, a1 = 0.0f, a2 = 0.0f;
  switch (spot_func) {
    case GX_SP_FLAT: a0 = -1000.0f * cr, a1 = 1000.0f, a2 = 0.0f; break;
    case GX_SP_COS: a0 = -cr / (1.0f - cr), a1 = 1.0f / (1.0f - cr), a2 = 0.0f; break;
    case GX_SP_COS2: a0 = 0.0f, a1 = -cr / (1.0f - cr), a2 = 1.0f / (1.0f - cr); break;
    case GX_SP_SHARP: {
      const float d = (1.0f - cr) * (1.0f - cr);
      a0 = cr * (cr - 2.0f) / d, a1 = 2.0f / d, a2 = -1.0f / d;
      break;
    }
    case GX_SP_RING1: {
      const float d = (1.0f - cr) * (1.0f - cr);
      a0 = -4.0f * cr / d, a1 = 4.0f * (1.0f + cr) / d, a2 = -4.0f / d;
      break;
    }
    case GX_SP_RING2: {
      const float d = (1.0f - cr) * (1.0f - cr);
      a0 = 1.0f - 2.0f * cr * cr / d, a1 = 4.0f * cr / d, a2 = -2.0f / d;
      break;
    }
    default: break;
  }
  l->a[0] = a0, l->a[1] = a1, l->a[2] = a2;
}

void GXInitLightDistAttn(GXLightObj* lt_obj, f32 ref_dist, f32 ref_br, GXDistAttnFn dist_func) {
  LightObj* l = reinterpret_cast<LightObj*>(lt_obj);
  if (ref_dist < 0.0f || ref_br <= 0.0f || ref_br >= 1.0f) dist_func = GX_DA_OFF;
  float k0 = 1.0f, k1 = 0.0f, k2 = 0.0f;
  switch (dist_func) {
    case GX_DA_GENTLE: k1 = (1.0f - ref_br) / (ref_br * ref_dist); break;
    case GX_DA_MEDIUM:
      k1 = 0.5f * (1.0f - ref_br) / (ref_br * ref_dist);
      k2 = 0.5f * (1.0f - ref_br) / (ref_br * ref_dist * ref_dist);
      break;
    case GX_DA_STEEP: k2 = (1.0f - ref_br) / (ref_br * ref_dist * ref_dist); break;
    default: break;
  }
  l->k[0] = k0, l->k[1] = k1, l->k[2] = k2;
}

void GXInitLightPos(GXLightObj* lt_obj, f32 x, f32 y, f32 z) {
  LightObj* l = reinterpret_cast<LightObj*>(lt_obj);
  l->pos[0] = x, l->pos[1] = y, l->pos[2] = z;
}

void GXInitLightDir(GXLightObj* lt_obj, f32 nx, f32 ny, f32 nz) {
  LightObj* l = reinterpret_cast<LightObj*>(lt_obj);
  l->dir[0] = -nx, l->dir[1] = -ny, l->dir[2] = -nz;
}

void GXInitSpecularDir(GXLightObj* lt_obj, f32 nx, f32 ny, f32 nz) {
  LightObj* l = reinterpret_cast<LightObj*>(lt_obj);
  // half-angle vector between the light direction and the view direction (0, 0, 1)
  float hx = -nx, hy = -ny, hz = -nz + 1.0f;
  const float mag = std::sqrt(hx * hx + hy * hy + hz * hz);
  if (mag > 0.0f) hx /= mag, hy /= mag, hz /= mag;
  l->dir[0] = hx, l->dir[1] = hy, l->dir[2] = hz;
  constexpr float kFar = 1.0e18f;  // the light sits "at infinity" opposite to its direction
  l->pos[0] = -nx * kFar, l->pos[1] = -ny * kFar, l->pos[2] = -nz * kFar;
}

void GXInitLightColor(GXLightObj* lt_obj, GXColor color) {
  LightObj* l = reinterpret_cast<LightObj*>(lt_obj);
  l->color[0] = color.r, l->color[1] = color.g, l->color[2] = color.b, l->color[3] = color.a;
}

void GXLoadLightObjImm(const GXLightObj* lt_obj, GXLightID light) {
  int i = 0;
  while (i < 8 && !((uint32_t)light & (1u << i))) i++;
  if (i >= 8) return;
  const LightObj* l = reinterpret_cast<const LightObj*>(lt_obj);
  float d[5][4];
  std::memcpy(d, g.vu.lights[i], sizeof d);  // keeps the unused w components
  for (int c = 0; c < 4; c++) d[0][c] = l->color[c] / 255.0f;
  for (int c = 0; c < 3; c++) {
    d[1][c] = l->a[c];
    d[2][c] = l->k[c];
    d[3][c] = l->pos[c];
    d[4][c] = l->dir[c];
  }
  vu_write(g.vu.lights[i], d, sizeof d);
}

void GXSetChanAmbColor(GXChannelID chan, GXColor c) {
  float v[4];
  color4(v, c);
  const int i = (chan == GX_COLOR1 || chan == GX_ALPHA1 || chan == GX_COLOR1A1) ? 1 : 0;
  float n[4];
  std::memcpy(n, g.vu.amb[i], sizeof n);
  if (chan == GX_COLOR0 || chan == GX_COLOR1 || chan == GX_COLOR0A0 || chan == GX_COLOR1A1)
    for (int k = 0; k < 3; k++) n[k] = v[k];
  if (chan == GX_ALPHA0 || chan == GX_ALPHA1 || chan == GX_COLOR0A0 || chan == GX_COLOR1A1) n[3] = v[3];
  vu_write(g.vu.amb[i], n, sizeof n);
}

void GXSetChanMatColor(GXChannelID chan, GXColor c) {
  float v[4];
  color4(v, c);
  const int i = (chan == GX_COLOR1 || chan == GX_ALPHA1 || chan == GX_COLOR1A1) ? 1 : 0;
  float n[4];
  std::memcpy(n, g.vu.mat[i], sizeof n);
  if (chan == GX_COLOR0 || chan == GX_COLOR1 || chan == GX_COLOR0A0 || chan == GX_COLOR1A1)
    for (int k = 0; k < 3; k++) n[k] = v[k];
  if (chan == GX_ALPHA0 || chan == GX_ALPHA1 || chan == GX_COLOR0A0 || chan == GX_COLOR1A1) n[3] = v[3];
  vu_write(g.vu.mat[i], n, sizeof n);
}

void GXSetNumChans(u8 nChans) { vu_set(g.vu.counts[0], (uint32_t)std::min<u8>(nChans, 2)); }

void GXSetChanCtrl(GXChannelID chan, GXBool enable, GXColorSrc amb_src, GXColorSrc mat_src, u32 light_mask,
                   GXDiffuseFn diff_fn, GXAttnFn attn_fn) {
  const uint32_t w = chan_word(enable, amb_src, mat_src, light_mask, diff_fn, attn_fn);
  uint32_t c[4];
  std::memcpy(c, g.vu.chan_ctrl, sizeof c);
  switch (chan) {
    case GX_COLOR0: c[0] = w; break;
    case GX_COLOR1: c[1] = w; break;
    case GX_ALPHA0: c[2] = w; break;
    case GX_ALPHA1: c[3] = w; break;
    case GX_COLOR0A0: c[0] = c[2] = w; break;
    case GX_COLOR1A1: c[1] = c[3] = w; break;
    default: break;
  }
  vu_write(g.vu.chan_ctrl, c, sizeof c);
}

// ---- TEV ----------------------------------------------------------------------------------------------

void GXSetNumTevStages(u8 nStages) { pu_set(g.pu.misc[0], (uint32_t)std::clamp<u8>(nStages, 1, 16)); }

void GXSetTevOp(GXTevStageID id, GXTevMode mode) {
  if (id >= GX_MAX_TEVSTAGE) return;
  const GXTevColorArg cin = id == GX_TEVSTAGE0 ? GX_CC_RASC : GX_CC_CPREV;
  const GXTevAlphaArg ain = id == GX_TEVSTAGE0 ? GX_CA_RASA : GX_CA_APREV;
  switch (mode) {
    case GX_MODULATE:
      GXSetTevColorIn(id, GX_CC_ZERO, GX_CC_TEXC, cin, GX_CC_ZERO);
      GXSetTevAlphaIn(id, GX_CA_ZERO, GX_CA_TEXA, ain, GX_CA_ZERO);
      break;
    case GX_DECAL:
      GXSetTevColorIn(id, cin, GX_CC_TEXC, GX_CC_TEXA, GX_CC_ZERO);
      GXSetTevAlphaIn(id, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, ain);
      break;
    case GX_BLEND:
      GXSetTevColorIn(id, cin, GX_CC_ONE, GX_CC_TEXC, GX_CC_ZERO);
      GXSetTevAlphaIn(id, GX_CA_ZERO, GX_CA_TEXA, ain, GX_CA_ZERO);
      break;
    case GX_REPLACE:
      GXSetTevColorIn(id, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_TEXC);
      GXSetTevAlphaIn(id, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_TEXA);
      break;
    default:  // GX_PASSCLR
      GXSetTevColorIn(id, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, cin);
      GXSetTevAlphaIn(id, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, ain);
      break;
  }
  GXSetTevColorOp(id, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
  GXSetTevAlphaOp(id, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
}

void GXSetTevColorIn(GXTevStageID s, GXTevColorArg a, GXTevColorArg b, GXTevColorArg c, GXTevColorArg d) {
  if (s >= GX_MAX_TEVSTAGE) return;
  uint32_t w = g.pu.stage[s][0];
  set_bits(w, 0, 4, a);
  set_bits(w, 4, 4, b);
  set_bits(w, 8, 4, c);
  set_bits(w, 12, 4, d);
  pu_set(g.pu.stage[s][0], w);
}

void GXSetTevAlphaIn(GXTevStageID s, GXTevAlphaArg a, GXTevAlphaArg b, GXTevAlphaArg c, GXTevAlphaArg d) {
  if (s >= GX_MAX_TEVSTAGE) return;
  uint32_t w = g.pu.stage[s][1];
  set_bits(w, 0, 3, a);
  set_bits(w, 3, 3, b);
  set_bits(w, 6, 3, c);
  set_bits(w, 9, 3, d);
  pu_set(g.pu.stage[s][1], w);
}

void GXSetTevColorOp(GXTevStageID s, GXTevOp op, GXTevBias bias, GXTevScale scale, GXBool clamp, GXTevRegID out) {
  if (s >= GX_MAX_TEVSTAGE) return;
  uint32_t w = g.pu.stage[s][0];
  set_op(w, op, bias, scale, clamp, out);
  pu_set(g.pu.stage[s][0], w);
}

void GXSetTevAlphaOp(GXTevStageID s, GXTevOp op, GXTevBias bias, GXTevScale scale, GXBool clamp, GXTevRegID out) {
  if (s >= GX_MAX_TEVSTAGE) return;
  uint32_t w = g.pu.stage[s][1];
  set_op(w, op, bias, scale, clamp, out);
  pu_set(g.pu.stage[s][1], w);
}

void GXSetTevColor(GXTevRegID id, GXColor c) {
  if (id >= GX_MAX_TEVREG) return;
  const int32_t v[4] = {c.r, c.g, c.b, c.a};
  pu_write(g.pu.regs[id], v, sizeof v);
}

void GXSetTevColorS10(GXTevRegID id, GXColorS10 c) {
  if (id >= GX_MAX_TEVREG) return;
  auto s11 = [](s16 v) { return (int32_t)std::clamp<int>(v, -1024, 1023); };
  const int32_t v[4] = {s11(c.r), s11(c.g), s11(c.b), s11(c.a)};
  pu_write(g.pu.regs[id], v, sizeof v);
}

void GXSetTevKColor(GXTevKColorID id, GXColor c) {
  if (id >= GX_MAX_KCOLOR) return;
  const int32_t v[4] = {c.r, c.g, c.b, c.a};
  pu_write(g.pu.konst[id], v, sizeof v);
}

void GXSetTevKColorSel(GXTevStageID s, GXTevKColorSel sel) {
  if (s >= GX_MAX_TEVSTAGE) return;
  uint32_t w = g.pu.stage[s][2];
  set_bits(w, 11, 5, sel);
  pu_set(g.pu.stage[s][2], w);
}

void GXSetTevKAlphaSel(GXTevStageID s, GXTevKAlphaSel sel) {
  if (s >= GX_MAX_TEVSTAGE) return;
  uint32_t w = g.pu.stage[s][2];
  set_bits(w, 16, 5, sel);
  pu_set(g.pu.stage[s][2], w);
}

void GXSetTevSwapMode(GXTevStageID s, GXTevSwapSel ras_sel, GXTevSwapSel tex_sel) {
  if (s >= GX_MAX_TEVSTAGE) return;
  uint32_t w = g.pu.stage[s][2];
  set_bits(w, 21, 2, ras_sel);
  set_bits(w, 23, 2, tex_sel);
  pu_set(g.pu.stage[s][2], w);
}

void GXSetTevSwapModeTable(GXTevSwapSel table, GXTevColorChan red, GXTevColorChan green, GXTevColorChan blue,
                           GXTevColorChan alpha) {
  if (table >= GX_MAX_TEVSWAP) return;
  const uint32_t v[4] = {red & 3u, green & 3u, blue & 3u, alpha & 3u};
  pu_write(g.pu.swap[table], v, sizeof v);
}

void GXSetTevOrder(GXTevStageID s, GXTexCoordID coord, GXTexMapID map, GXChannelID color) {
  if (s >= GX_MAX_TEVSTAGE) return;
  uint32_t w = g.pu.stage[s][2];
  const uint32_t m = (uint32_t)map;
  const bool tex_on = m != GX_TEXMAP_NULL && !(m & GX_TEX_DISABLE) && (m & 0xFF) < 8;
  set_bits(w, 0, 4, coord < GX_MAX_TEXCOORD ? (uint32_t)coord : 15u);
  set_bits(w, 4, 4, tex_on ? (m & 7u) : 15u);
  set_bits(w, 8, 3, ras_sel(color));
  pu_set(g.pu.stage[s][2], w);
}

void GXSetAlphaCompare(GXCompare comp0, u8 ref0, GXAlphaOp op, GXCompare comp1, u8 ref1) {
  const uint32_t at[4] = {comp0 & 7u, ref0, op & 3u, comp1 & 7u};
  if (std::memcmp(g.pu.alpha_test, at, sizeof at) == 0 && g.pu.pe[3] == ref1) return;
  pu_changed();
  std::memcpy(g.pu.alpha_test, at, sizeof at);
  g.pu.pe[3] = ref1;
}

void GXSetZTexture(GXZTexOp op, GXTexFmt fmt, u32 bias) {
  pu_changed();
  g.ztex_op = (uint8_t)op;
  g.pu.misc[2] = ((uint32_t)op & 3u) | ((uint32_t)fmt << 4);
  g.pu.misc[3] = bias & 0xFFFFFFu;
}

// ---- indirect texturing ----------------------------------------------------------------------------

void GXSetNumIndStages(u8 n) { pu_set(g.pu.misc[1], (uint32_t)std::min<u8>(n, 4)); }

void GXSetIndTexOrder(GXIndTexStageID st, GXTexCoordID coord, GXTexMapID map) {
  if (st >= GX_MAX_INDTEXSTAGE) return;
  pu_changed();
  g.pu.ind_order[st][0] = coord < GX_MAX_TEXCOORD ? (uint32_t)coord : 0u;
  g.pu.ind_order[st][1] = ((uint32_t)map & 0xFF) < 8 ? ((uint32_t)map & 7u) : 15u;
}

void GXSetIndTexCoordScale(GXIndTexStageID st, GXIndTexScale scale_s, GXIndTexScale scale_t) {
  if (st >= GX_MAX_INDTEXSTAGE) return;
  pu_changed();
  g.pu.ind_order[st][2] = scale_s;
  g.pu.ind_order[st][3] = scale_t;
}

void GXSetIndTexMtx(GXIndTexMtxID mtx_id, const f32 offset[2][3], s8 scale_exp) {
  int i;
  switch (mtx_id) {
    case GX_ITM_0: case GX_ITM_1: case GX_ITM_2: i = mtx_id - GX_ITM_0; break;
    // the dynamic matrices have no values of their own: like the console library, they write the
    // static matrix slot whose scale exponent they use (S0/T0 -> slot 0, ...)
    case GX_ITM_S0: case GX_ITM_S1: case GX_ITM_S2: i = mtx_id - GX_ITM_S0; break;
    case GX_ITM_T0: case GX_ITM_T1: case GX_ITM_T2: i = mtx_id - GX_ITM_T0; break;
    default: return;
  }
  pu_changed();
  for (int r = 0; r < 2; r++) {
    for (int c = 0; c < 3; c++)
      g.pu.ind_mtx[i][r][c] = std::clamp((int32_t)std::lround(offset[r][c] * 1024.0f), -1024, 1023);
    g.pu.ind_mtx[i][r][3] = scale_exp;
  }
}

void GXSetTevIndirect(GXTevStageID s, GXIndTexStageID ind_stage, GXIndTexFormat format, GXIndTexBiasSel bias_sel,
                      GXIndTexMtxID matrix_sel, GXIndTexWrap wrap_s, GXIndTexWrap wrap_t, GXBool add_prev,
                      GXBool ind_lod, GXIndTexAlphaSel alpha_sel) {
  if (s >= GX_MAX_TEVSTAGE) return;
  const uint32_t w = ((uint32_t)ind_stage & 3u) | (((uint32_t)format & 3u) << 2) | (((uint32_t)bias_sel & 7u) << 4) |
                     (((uint32_t)alpha_sel & 3u) << 7) | (((uint32_t)matrix_sel & 15u) << 9) |
                     (((uint32_t)wrap_s & 7u) << 13) | (((uint32_t)wrap_t & 7u) << 16) | ((ind_lod ? 1u : 0u) << 19) |
                     ((add_prev ? 1u : 0u) << 20);
  pu_set(g.pu.stage[s][3], w);
}

void GXSetTevDirect(GXTevStageID s) {
  if (s >= GX_MAX_TEVSTAGE) return;
  pu_set(g.pu.stage[s][3], 0u);
}

// ---- pixel engine ------------------------------------------------------------------------------------

void GXSetFog(GXFogType type, f32 startz, f32 endz, f32 nearz, f32 farz, GXColor color) {
  const bool ortho = ((uint32_t)type & 8u) != 0;
  float a = 0.0f, b = 0.5f, c = 0.0f;
  if (farz != nearz && endz != startz) {
    if (ortho) {
      a = (farz - nearz) / (endz - startz);
      b = 0.0f;
      c = (startz - nearz) / (endz - startz);
    } else {
      a = (farz * nearz) / ((farz - nearz) * (endz - startz));
      b = farz / (farz - nearz);
      c = startz / (endz - startz);
    }
  }
  const float fog[4] = {a, b, c, 0.0f};
  const uint32_t info[2] = {(uint32_t)type & 7u, ortho ? 1u : 0u};
  const float fc[4] = {(float)color.r, (float)color.g, (float)color.b, (float)color.a};
  if (std::memcmp(g.pu.fog, fog, sizeof fog) == 0 && std::memcmp(g.pu.fog_info, info, sizeof info) == 0 &&
      std::memcmp(g.pu.fog_color, fc, sizeof fc) == 0)
    return;
  pu_changed();
  std::memcpy(g.pu.fog, fog, sizeof fog);
  std::memcpy(g.pu.fog_info, info, sizeof info);
  std::memcpy(g.pu.fog_color, fc, sizeof fc);
}

void GXSetFogRangeAdj(GXBool enable, u16 center, const void* table) {
  pu_changed();
  g.pu.fog_info[2] = enable && table ? 1u : 0u;
  g.pu.fog_info[3] = center;
  if (enable && table) {
    const u16* r = static_cast<const u16*>(table);  // GXFogAdjTable: 10 u16 factors (host order)
    for (int i = 0; i < 10; i++) g.pu.fog_range[i >> 2][i & 3] = r[i];
  }
}

void GXSetBlendMode(GXBlendMode type, GXBlendFactor src_factor, GXBlendFactor dst_factor, GXLogicOp op) {
  if (g.blend_type == (uint8_t)type && g.blend_src == (uint8_t)src_factor && g.blend_dst == (uint8_t)dst_factor &&
      g.logic_op == (uint8_t)op)
    return;
  raster_changed();
  g.blend_type = (uint8_t)type;
  g.blend_src = (uint8_t)src_factor;
  g.blend_dst = (uint8_t)dst_factor;
  g.logic_op = (uint8_t)op;
}

void GXSetColorUpdate(GXBool update_enable) {
  raster_set(g.color_update, update_enable != 0);
}

void GXSetAlphaUpdate(GXBool update_enable) {
  raster_set(g.alpha_update, update_enable != 0);
}

void GXSetZMode(GXBool compare_enable, GXCompare func, GXBool update_enable) {
  if (g.z_enable == (compare_enable != 0) && g.z_func == (uint8_t)func && g.z_update == (update_enable != 0)) return;
  raster_changed();
  g.z_enable = compare_enable != 0;
  g.z_func = (uint8_t)func;
  g.z_update = update_enable != 0;
}

void GXSetZCompLoc(GXBool before_tex) { g.z_comp_before_tex = before_tex != 0; }

void GXSetPixelFmt(GXPixelFmt pix_fmt, GXZFmt16 z_fmt) {
  raster_changed();
  g.pixel_fmt = (uint8_t)pix_fmt;
  g.z_fmt = (uint8_t)z_fmt;
  g.pu.pe[2] = pix_fmt == GX_PF_RGBA6_Z24 ? 1u : 0u;
  g.pu_version++;
}

void GXSetDither(GXBool dither) { g.dither = dither != 0; }

void GXSetDstAlpha(GXBool enable, u8 alpha) {
  if (g.dst_alpha_enable == (enable != 0) && g.dst_alpha == alpha && g.pu.pe[0] == (enable ? 1u : 0u) &&
      g.pu.pe[1] == alpha)
    return;
  pu_changed();
  g.dst_alpha_enable = enable != 0;
  g.dst_alpha = alpha;
  g.pu.pe[0] = enable ? 1u : 0u;
  g.pu.pe[1] = alpha;
}

void GXSetFieldMask(GXBool, GXBool) {}
void GXSetFieldMode(GXBool, GXBool) {}

// ---- copies --------------------------------------------------------------------------------------------

void GXSetDispCopySrc(u16 left, u16 top, u16 wd, u16 ht) {
  g.disp_src[0] = left, g.disp_src[1] = top, g.disp_src[2] = wd, g.disp_src[3] = ht;
}

void GXSetTexCopySrc(u16 left, u16 top, u16 wd, u16 ht) {
  g.tex_src[0] = left, g.tex_src[1] = top, g.tex_src[2] = wd, g.tex_src[3] = ht;
}

void GXSetDispCopyDst(u16 wd, u16 ht) { g.disp_dst[0] = wd, g.disp_dst[1] = ht; }

void GXSetTexCopyDst(u16 wd, u16 ht, GXTexFmt fmt, GXBool mipmap) {
  g.tex_dst[0] = wd, g.tex_dst[1] = ht;
  g.tex_copy_fmt = (uint32_t)fmt;
  g.tex_copy_mip = mipmap != 0;
}

void GXSetDispCopyFrame2Field(u32 mode) { g.frame2field = mode; }
void GXSetCopyClamp(GXFBClamp clamp) { g.copy_clamp = (uint8_t)clamp; }

u32 GXSetDispCopyYScale(f32 vscale) {
  if (!(vscale > 0.0f)) vscale = 1.0f;
  const u32 iscale = (u32)(256.0f / vscale) & 0x1FF;
  g.disp_yscale = iscale ? 256.0f / (float)iscale : 1.0f;
  return xfb_lines(g.disp_src[3], iscale);
}

void GXSetCopyClear(GXColor clear_clr, u32 clear_z) {
  g.clear_color[0] = clear_clr.r, g.clear_color[1] = clear_clr.g;
  g.clear_color[2] = clear_clr.b, g.clear_color[3] = clear_clr.a;
  g.clear_z = clear_z & 0xFFFFFF;
}

void GXSetCopyFilter(GXBool aa, const u8 sample_pattern[12][2], GXBool vf, const u8 vfilter[7]) {
  (void)sample_pattern;
  g.copy_aa = aa != 0;
  g.copy_vf = vf != 0 && vfilter;
  static const uint8_t pass[7] = {0, 0, 21, 22, 21, 0, 0};
  std::memcpy(g.copy_vfilter, g.copy_vf ? vfilter : pass, 7);
}

void GXSetDispCopyGamma(GXGamma gamma) { g.copy_gamma = (uint8_t)gamma; }

void GXCopyDisp(void* dest, GXBool clear) {
  flush();
  if (g_pass.on || g_pass.pending) pass_end();  // (a shadow pass the game did not end: never across a picture)
  StageScope scope(Stage::Copies);
  Backend* be = backend();
  if (be) {
    EfbCopy c;
    c.src = Rect{g.disp_src[0], g.disp_src[1], g.disp_src[2], g.disp_src[3]};
    c.format = GX_TF_RGBA8;
    c.efb_alpha = g.pixel_fmt == GX_PF_RGBA6_Z24;
    c.gamma = g.copy_gamma;
    c.yscale = g.disp_yscale;
    c.vfilter_on = g.copy_vf;
    std::memcpy(c.vfilter, g.copy_vfilter, 7);
    if (c.vfilter_on && !copy_filter()) {
      // without the deflicker filter (render.h set_copy_filter): all of the filter's weight on the line itself, none
      // on the lines above and below; the sum stays (a filter that changes the brightness keeps doing so)
      int sum = 0;
      for (uint8_t w : c.vfilter) sum += w;
      sum = std::min(sum, 3 * 255);
      c.vfilter[0] = c.vfilter[1] = c.vfilter[5] = c.vfilter[6] = 0;
      c.vfilter[2] = c.vfilter[4] = (uint8_t)(sum / 3);
      c.vfilter[3] = (uint8_t)(sum - 2 * (sum / 3));
    }
    c.clamp = g.copy_clamp;
    c.aspect = copy_aspect();
    // console colours (0.4.0, render.h set_console_colour): 6 bits a channel as the console's RGBA6 EFB, dithered as
    // the game asks (GXSetDither); nothing changes while the option is off
    c.six_bit = console_colour() != 0 && g.pixel_fmt == GX_PF_RGBA6_Z24;
    c.dither = c.six_bit && g.dither;
    be->copy_to_display(c, dest);
    if (interp::g_recording) interp::record_copy_disp(c, dest);  // ends the picture's recording
    apply_pending_efb_size();  // (the new EFB gets the game's clear below)
    if (clear) clear_rect(g.disp_src);
  }
  on_display_copy(dest);
}

void GXCopyTex(void* dest, GXBool clear) {
  flush();
  StageScope scope(Stage::Copies);
  Backend* be = backend();
  if (!be) return;
  EfbCopy c;
  c.src = Rect{g.tex_src[0], g.tex_src[1], g.tex_src[2], g.tex_src[3]};
  c.format = g.tex_copy_fmt;
  c.half = g.tex_copy_mip;
  c.depth = is_depth_copy(g.tex_copy_fmt);
  c.intensity = !c.depth && g.tex_copy_fmt <= GX_TF_IA8;
  c.efb_alpha = g.pixel_fmt == GX_PF_RGBA6_Z24;
  c.clamp = g.copy_clamp;
  c.six_bit = console_colour() != 0 && !c.depth && g.pixel_fmt == GX_PF_RGBA6_Z24;  // (console colours, as GXCopyDisp)
  c.dither = c.six_bit && g.dither;
  // the shadow pass asked for starts with its first copy (its rectangle: the scissor box and the copy's source); a
  // mipmap copy made in the pass gets the rest of its detail levels from the backend (Backend::begin_pass)
  if (g_pass.pending) pass_start(union_rect(scissor_rect(), c.src));
  const bool mips = g_pass.on && c.half;
  int w = 0, h = 0;
  const TexId old = efb_copy_at(dest);
  const TexId id = be->copy_to_texture(c, w, h, interp::copy_reuse(old, c));
  if (interp::g_recording) interp::record_copy_tex(c, id);
  stats_mut().efb_copies++;
  if (id && id != old) stats_mut().efb_copy_images++;
  const int nw = std::max(1, c.half ? c.src.w / 2 : c.src.w), nh = std::max(1, c.half ? c.src.h / 2 : c.src.h);
  // (the source rectangle and the picture's display aspect: for a read-back into memory, GXPortCopyToMemory)
  if (id)
    register_efb_copy(dest, id, nw, nh, g.tex_copy_fmt, tex::level_bytes(g.tex_copy_fmt, nw, nh), c.src, copy_aspect(),
                      mips);
  if (clear) clear_rect(g.tex_src);
}

void GXAdjustForOverscan(const GXRenderModeObj* rmin, GXRenderModeObj* rmout, u16 hor, u16 ver) {
  if (!rmin || !rmout) return;
  const u16 hor2 = (u16)(hor * 2), ver2 = (u16)(ver * 2);
  if (rmin != rmout) *rmout = *rmin;
  rmout->fbWidth = (u16)(rmin->fbWidth - hor2);
  const u32 verf = rmin->xfbHeight ? (u32)(ver2 * rmin->efbHeight) / rmin->xfbHeight : 0;
  rmout->efbHeight = (u16)(rmin->efbHeight - verf);
  const bool single_field = rmin->xFBmode == VI_XFBMODE_SF && (rmin->viTVmode & 2) != 2;
  rmout->xfbHeight = (u16)(rmin->xfbHeight - (single_field ? ver : ver2));
  rmout->viWidth = (u16)(rmin->viWidth - hor2);
  rmout->viHeight = (u16)(rmin->viHeight - ver2);
  rmout->viXOrigin = (u16)(rmin->viXOrigin + hor);
  rmout->viYOrigin = (u16)(rmin->viYOrigin + ver);
}

// ---- 0.4.0 port extensions (gx.h GXPortPassBegin / GXPortPassEnd; docs/RENDERER.md "Shadow pass") ------------------
// The shadow pass of the shadow quality option: at "normal" (render.h shadow_quality() 1, the default) both return at
// once and the game's shadow draws go into the EFB as on the console. The higher qualities send the draws, clears and
// copies between them to a separate target of the pass's size times the quality (gx_internal.h ShadowPass,
// Backend::begin_pass). The pass ends at GXPortPassEnd whatever the quality is by then (it may change on another
// thread meanwhile).
void GXPortPassBegin(u32 kind) {
  if (shadow_quality() <= 1) return;
  if (!backend()) return;
  if (g_pass.on || g_pass.pending) pass_end();  // (one without its end before it)
  flush();  // what the game drew before goes to the EFB
  g_pass.pending = true;
  g_pass.kind = kind;
}

void GXPortPassEnd(void) {
  if (g_pass.on || g_pass.pending) pass_end();
}

// ---- 0.6.0 port extension (gx.h GXPortCopyToMemory; docs/RENDERER.md "Copies read by the CPU") ---------------------
// An EFB copy read back into memory where the game's CPU or a DMA reads it (the race captures for the staff roll):
// the pending batch of draws goes to the backend first (as before every peek), then gx_texture.cpp copy_to_memory reads
// the copy's texture back (one wait for the GPU, which the --perf "readback" stage counts and the stall catcher sees
// as the backend's "GPU readback" / "GL readback" wait), reduces it to the console's size, encodes and writes it. The
// development dump of FZGX_CAPTURE_DUMP is written after the stage, so --perf's readback_ms stays the read-back's.
GXBool GXPortCopyToMemory(void* dest, u32 size) {
  flush();
  bool written;
  {
    StageScope scope(Stage::Readback);
    written = copy_to_memory(dest, size);
  }
  write_copy_readback_dump();
  return written ? GX_TRUE : GX_FALSE;
}

void GXClearBoundingBox(void) {}

// ---- EFB access ------------------------------------------------------------------------------------

void GXPokeAlphaRead(GXAlphaReadMode mode) { g.alpha_read = (uint8_t)mode; }

void GXPeekARGB(u16 x, u16 y, u32* color) {
  flush();
  StageScope scope(Stage::Readback);
  uint8_t c[4] = {0, 0, 0, 0};
  Backend* be = backend();
  if (be && be->peek_color(x, y, c)) stats_mut().peeks++;
  if (g.pixel_fmt != GX_PF_RGBA6_Z24) {
    if (g.alpha_read == GX_READ_00) c[3] = 0;
    else if (g.alpha_read == GX_READ_FF) c[3] = 255;
  }
  if (color) *color = ((u32)c[3] << 24) | ((u32)c[0] << 16) | ((u32)c[1] << 8) | c[2];
}

void GXPeekZ(u16 x, u16 y, u32* z) {
  flush();
  StageScope scope(Stage::Readback);
  uint32_t v = 0xFFFFFF;
  Backend* be = backend();
  if (be && be->peek_depth(x, y, v)) stats_mut().peeks++;
  if (z) *z = v;
}

// ---- performance counters ------------------------------------------------------------------------

void GXReadGPMetric(u32* cnt0, u32* cnt1) {
  if (cnt0) *cnt0 = 0;
  if (cnt1) *cnt1 = 0;
}

void GXClearGPMetric(void) {}

// ---- debug shapes ----------------------------------------------------------------------------------

void GXDrawCylinder(u8 numEdges) { draw_debug_shape(emit_cylinder, numEdges); }

void GXDrawSphere(u8 numMajor, u8 numMinor) {
  g_sphere_minor = numMinor;
  draw_debug_shape(emit_sphere, numMajor);
}

}  // extern "C"
