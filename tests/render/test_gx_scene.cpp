// Headless pixel tests of synthetic GX scenes: the test drives the GX API like game code would,
// copies the EFB to a display buffer, presents it and checks pixels of the read-back picture.
// Needs a Vulkan 1.3 GPU; exits with 77 (skipped) when there is none. "--opengl": the same scenes with the OpenGL 4.1
// backend (exits with 77 without OpenGL 4.1; FZGX_GL_PLAIN41=1 turns its optional features off).
// "--msaa N" / "--ssaa N" (N = 2, 4, 8): every scene with edge smoothing (docs/RENDERER.md "Edge smoothing": a
// multisampled EFB, resolved for copies, peeks and readbacks; supersampling shades every sample), then the edge scenes
// (run_edge_scenes): smoothed triangle edges, alpha-tested texture edges smoothed by supersampling only, resolved peeks
// on a flat area, and a live switch off and on again.
// "--post fxaa|smaa": only the post-process smoothing scenes (run_post_scenes: a hard diagonal edge smoothed, flat
// areas unchanged, switched off and on, another display copy size). With "--msaa N" / "--ssaa N" as well, the same on
// the multisampled EFB: the edge smoothing must be in use and the post-process smoothing must still change the edge.
//
// 0.4.0 (tests/render/scene_*.cpp, one file per area, included below): "--textures" (the texture options), "--shadow"
// (the shadow quality's pass), "--window" (the picture in the window), "--console-colour" (the console's colours),
// "--v040-all" (every one of them at once, scene_v040_all.cpp) and "--present-bench" (development: the window passes'
// cost) run only their own scenes, with "--opengl", "--wide", "--msaa N" / "--ssaa N" and "--post fxaa|smaa" as given;
// exit code 77 (skipped) while one is not built yet.
// 0.6.0: "--copy-to-memory" (an EFB copy read back into memory, gx.h GXPortCopyToMemory; scene_copy_to_memory.cpp) and
// "--copy-to-memory-bench" (development: its cost) likewise run only their own scenes.
// 0.8.1: "--alpha-rules" (constant destination alpha and copies to RGB5A3; scene_alpha_rules.cpp) likewise.
//
// Set FZGX_TEST_DUMP=<dir> to write every checked frame as a PNG.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "dolphin/gx.h"
#include "render.h"

namespace render = fzgx::render;

static int failures = 0;
static int checks = 0;

namespace {

std::vector<uint8_t> g_img;
int g_w = 0, g_h = 0, g_scale = 1, g_scale_x = 1;  // EFB pixels per native pixel (vertical, horizontal)
int g_samples = 1;     // --msaa / --ssaa: the edge smoothing's samples per pixel (1: off)
bool g_ssaa = false;   // --ssaa: every sample shaded
std::string g_scene;
alignas(32) uint8_t g_xfb[2][640 * 480 * 2];
int g_frame = 0;

void begin_scene(const char* name) {
  g_scene = name;
  GXSetCopyClear(GXColor{10, 20, 30, 255}, 0xFFFFFF);
  GXSetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
  GXSetColorUpdate(GX_TRUE);
  GXSetAlphaUpdate(GX_TRUE);
  GXSetDispCopySrc(0, 0, 640, 480);
  GXCopyDisp(g_xfb[1], GX_TRUE);  // clears the EFB to the clear colour
}

// Copies the EFB out, presents it and reads the picture back.
void finish_frame() {
  void* xfb = g_xfb[g_frame++ & 1];
  GXCopyDisp(xfb, GX_TRUE);
  GXDrawDone();
  render::present(false);
  if (!render::read_last_frame_rgba(g_img, g_w, g_h)) {
    std::fprintf(stderr, "[%s] no frame\n", g_scene.c_str());
    failures++;
    g_w = g_h = 0;
    return;
  }
  if (const char* dir = std::getenv("FZGX_TEST_DUMP")) {
    char name[256];
    std::snprintf(name, sizeof name, "%s/%02d_%s.png", dir, g_frame, g_scene.c_str());
    render::write_png(name, g_img.data(), g_w, g_h);
  }
}

// Checks the colour at native picture coordinates (x, y).
void expect(int x, int y, int r, int g, int b, int tol = 2, const char* what = "") {
  checks++;
  const int px = x * g_scale_x + g_scale_x / 2, py = y * g_scale + g_scale / 2;
  if (px >= g_w || py >= g_h) {
    std::fprintf(stderr, "[%s] %s: (%d,%d) outside the %dx%d picture\n", g_scene.c_str(), what, x, y, g_w, g_h);
    failures++;
    return;
  }
  const uint8_t* p = &g_img[((size_t)py * g_w + px) * 4];
  if (std::abs(p[0] - r) > tol || std::abs(p[1] - g) > tol || std::abs(p[2] - b) > tol) {
    std::fprintf(stderr, "[%s] %s: pixel (%d,%d) = (%d,%d,%d), expected (%d,%d,%d)\n", g_scene.c_str(), what, x, y, p[0],
                 p[1], p[2], r, g, b);
    failures++;
  }
}

void check(bool cond, const char* what) {
  checks++;
  if (!cond) {
    std::fprintf(stderr, "[%s] check failed: %s\n", g_scene.c_str(), what);
    failures++;
  }
}

void ortho_2d() {
  // screen pixels, y down, eye z in [0, -1] -> depth [0, 1]
  Mtx44 m = {};
  m[0][0] = 2.0f / 640.0f;
  m[0][3] = -1.0f;
  m[1][1] = -2.0f / 480.0f;
  m[1][3] = 1.0f;
  m[2][2] = -1.0f;
  m[2][3] = -1.0f;
  m[3][3] = 1.0f;
  GXSetProjection(m, GX_ORTHOGRAPHIC);
  Mtx id = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}};
  GXLoadPosMtxImm(id, GX_PNMTX0);
  GXLoadNrmMtxImm(id, GX_PNMTX0);
  GXSetCurrentMtx(GX_PNMTX0);
  GXSetViewport(0, 0, 640, 480, 0, 1);
  GXSetScissor(0, 0, 640, 480);
  GXSetCullMode(GX_CULL_NONE);
}

// Vertex format 0: position f32 xyz, colour RGBA8, texcoord f32 st (all direct).
void vtx_pos_clr_tex(bool tex) {
  GXClearVtxDesc();
  GXSetVtxDesc(GX_VA_POS, GX_DIRECT);
  GXSetVtxDesc(GX_VA_CLR0, GX_DIRECT);
  if (tex) GXSetVtxDesc(GX_VA_TEX0, GX_DIRECT);
  GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
  GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
  GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);
}

void color_only_tev() {
  GXSetNumChans(1);
  GXSetChanCtrl(GX_COLOR0A0, GX_FALSE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHT_NULL, GX_DF_NONE, GX_AF_NONE);
  GXSetNumTexGens(0);
  GXSetNumTevStages(1);
  GXSetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR0A0);
  GXSetTevOp(GX_TEVSTAGE0, GX_PASSCLR);
  GXSetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
  GXSetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
  GXSetFog(GX_FOG_NONE, 0, 1, 0, 1, GXColor{0, 0, 0, 0});
}

void quad(float x0, float y0, float x1, float y1, float z, GXColor c, bool tex = false, float s0 = 0, float t0 = 0,
          float s1 = 1, float t1 = 1) {
  GXBegin(GX_QUADS, GX_VTXFMT0, 4);
  const float xs[4] = {x0, x1, x1, x0}, ys[4] = {y0, y0, y1, y1}, ss[4] = {s0, s1, s1, s0}, ts[4] = {t0, t0, t1, t1};
  for (int i = 0; i < 4; i++) {
    GXPosition3f32(xs[i], ys[i], z);
    GXColor4u8(c.r, c.g, c.b, c.a);
    if (tex) GXTexCoord2f32(ss[i], ts[i]);
  }
  GXEnd();
}

// 8x8 I8 checkerboard (tiles of 8x4 texels, big-endian GX layout)
alignas(32) uint8_t g_i8[64];
// 4x4 RGBA8 texture: texel (x, y) = (60x, 60y, 200, 255); one 64-byte tile (AR pairs, then GB pairs)
alignas(32) uint8_t g_rgba8[64];
alignas(32) uint8_t g_copy[64 * 64 * 4];
alignas(32) uint8_t g_dl[4096];

void make_textures() {
  for (int y = 0; y < 8; y++)
    for (int x = 0; x < 8; x++) g_i8[(y / 4) * 32 + (y % 4) * 8 + x] = ((x + y) & 1) ? 255 : 0;
  for (int y = 0; y < 4; y++)
    for (int x = 0; x < 4; x++) {
      const int i = y * 4 + x;
      g_rgba8[i * 2] = 255;                  // A
      g_rgba8[i * 2 + 1] = (uint8_t)(x * 60);  // R
      g_rgba8[32 + i * 2] = (uint8_t)(y * 60);  // G
      g_rgba8[32 + i * 2 + 1] = 200;           // B
    }
}

void textured_tev(GXTexObj* obj) {
  GXLoadTexObj(obj, GX_TEXMAP0);
  GXSetNumChans(1);
  GXSetNumTexGens(1);
  GXSetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
  GXSetNumTevStages(1);
  GXSetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
  GXSetTevOp(GX_TEVSTAGE0, GX_REPLACE);
}

void run_scenes() {
  ortho_2d();

  // 1. clear colour
  begin_scene("clear");
  finish_frame();
  expect(5, 5, 10, 20, 30, 0, "clear colour");
  expect(600, 450, 10, 20, 30, 0, "clear colour");

  // 2. vertex colours, interpolation
  begin_scene("vertex_color");
  vtx_pos_clr_tex(false);
  color_only_tev();
  quad(100, 100, 200, 200, 0.0f, GXColor{255, 0, 0, 255});
  GXBegin(GX_TRIANGLESTRIP, GX_VTXFMT0, 4);  // horizontal gradient blue -> green
  GXPosition3f32(300, 100, 0);
  GXColor4u8(0, 0, 255, 255);
  GXPosition3f32(300, 200, 0);
  GXColor4u8(0, 0, 255, 255);
  GXPosition3f32(500, 100, 0);
  GXColor4u8(0, 255, 0, 255);
  GXPosition3f32(500, 200, 0);
  GXColor4u8(0, 255, 0, 255);
  GXEnd();
  finish_frame();
  expect(150, 150, 255, 0, 0, 0, "red quad");
  expect(50, 50, 10, 20, 30, 0, "outside the quad");
  expect(201, 150, 10, 20, 30, 0, "right of the quad");
  expect(400, 150, 0, 128, 127, 3, "gradient middle");

  // 2b. the fraction of a vertex format only scales integer components: float positions and texture coordinates
  // are used as they are (the game's 2D helpers, driver.c draw2d_begin, set GX_F32 positions with frac 8)
  begin_scene("float_frac");
  GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_F32, 8);
  quad(100, 100, 200, 200, 0.0f, GXColor{255, 0, 0, 255});
  finish_frame();
  expect(150, 150, 255, 0, 0, 0, "float positions with frac 8");
  expect(0, 0, 10, 20, 30, 0, "nothing scaled down to the corner");
  vtx_pos_clr_tex(false);

  // 3. culling: clockwise (on screen) is front facing
  begin_scene("cull");
  GXSetCullMode(GX_CULL_BACK);
  quad(100, 100, 200, 200, 0.0f, GXColor{0, 255, 0, 255});
  GXSetCullMode(GX_CULL_FRONT);
  quad(300, 100, 400, 200, 0.0f, GXColor{0, 255, 0, 255});
  GXSetCullMode(GX_CULL_NONE);
  finish_frame();
  expect(150, 150, 0, 255, 0, 0, "clockwise quad with GX_CULL_BACK");
  expect(350, 150, 10, 20, 30, 0, "clockwise quad with GX_CULL_FRONT");

  // 4. textures: I8 checkerboard (nearest) and RGBA8
  begin_scene("texture");
  vtx_pos_clr_tex(true);
  GXTexObj i8, rgba;
  GXInitTexObj(&i8, g_i8, 8, 8, GX_TF_I8, GX_CLAMP, GX_CLAMP, GX_FALSE);
  GXInitTexObjLOD(&i8, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
  textured_tev(&i8);
  quad(0, 0, 80, 80, 0.0f, GXColor{255, 255, 255, 255}, true);
  GXInitTexObj(&rgba, g_rgba8, 4, 4, GX_TF_RGBA8, GX_REPEAT, GX_REPEAT, GX_FALSE);
  GXInitTexObjLOD(&rgba, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
  GXLoadTexObj(&rgba, GX_TEXMAP0);
  quad(100, 0, 180, 80, 0.0f, GXColor{255, 255, 255, 255}, true, 0, 0, 2, 2);  // repeated twice
  finish_frame();
  expect(5, 5, 0, 0, 0, 0, "I8 texel (0,0)");
  expect(15, 5, 255, 255, 255, 0, "I8 texel (1,0)");
  expect(15, 15, 0, 0, 0, 0, "I8 texel (1,1)");
  expect(105, 5, 0, 0, 200, 0, "RGBA8 texel (0,0)");
  expect(135, 25, 180, 120, 200, 0, "RGBA8 texel (3,2)");
  expect(145, 5, 0, 0, 200, 0, "RGBA8 repeat");

  // 5. TEV: konst colour * rasterised colour, then a second stage halving the result
  begin_scene("tev_konst");
  vtx_pos_clr_tex(false);
  color_only_tev();
  GXSetTevKColor(GX_KCOLOR0, GXColor{255, 128, 0, 255});
  GXSetTevKColorSel(GX_TEVSTAGE0, GX_TEV_KCSEL_K0);
  GXSetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_KONST, GX_CC_RASC, GX_CC_ZERO);
  GXSetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
  GXSetNumTevStages(2);
  GXSetTevOrder(GX_TEVSTAGE1, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR0A0);
  GXSetTevColorIn(GX_TEVSTAGE1, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_CPREV);
  GXSetTevColorOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_DIVIDE_2, GX_TRUE, GX_TEVREG0);
  GXSetTevAlphaIn(GX_TEVSTAGE1, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_RASA);
  GXSetTevAlphaOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
  quad(100, 100, 200, 200, 0.0f, GXColor{255, 255, 255, 255});
  // compare mode: d + (a.r > b.r ? c : 0)
  GXSetNumTevStages(1);
  GXSetTevColorIn(GX_TEVSTAGE0, GX_CC_RASC, GX_CC_HALF, GX_CC_ONE, GX_CC_ZERO);
  GXSetTevColorOp(GX_TEVSTAGE0, GX_TEV_COMP_R8_GT, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
  quad(300, 100, 400, 200, 0.0f, GXColor{200, 0, 0, 255});
  quad(400, 100, 500, 200, 0.0f, GXColor{100, 0, 0, 255});
  finish_frame();
  expect(150, 150, 127, 64, 0, 1, "konst * ras / 2 in REG0");
  expect(350, 150, 255, 255, 255, 0, "compare R8 GT pass");
  expect(450, 150, 0, 0, 0, 0, "compare R8 GT fail");
  GXSetTevKColorSel(GX_TEVSTAGE0, GX_TEV_KCSEL_1_4);

  // 6. alpha blending
  begin_scene("blend");
  color_only_tev();
  quad(100, 100, 200, 200, 0.0f, GXColor{0, 0, 255, 255});
  GXSetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
  quad(150, 100, 250, 200, 0.0f, GXColor{255, 0, 0, 128});
  GXSetBlendMode(GX_BM_SUBTRACT, GX_BL_ONE, GX_BL_ONE, GX_LO_CLEAR);
  quad(300, 100, 400, 200, 0.0f, GXColor{5, 10, 10, 255});
  GXSetBlendMode(GX_BM_LOGIC, GX_BL_ONE, GX_BL_ZERO, GX_LO_INV);
  quad(450, 100, 550, 200, 0.0f, GXColor{0, 0, 0, 255});
  GXSetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
  finish_frame();
  expect(125, 150, 0, 0, 255, 0, "opaque blue");
  expect(175, 150, 128, 0, 127, 2, "red over blue at alpha 128");
  expect(225, 150, 133, 10, 15, 2, "red over clear colour at alpha 128");
  expect(350, 150, 5, 10, 20, 0, "subtract");
  expect(500, 150, 245, 235, 225, 0, "logic op invert");

  // 7. depth test and GXPeekZ / GXPeekARGB
  begin_scene("depth");
  quad(100, 100, 200, 200, -0.25f, GXColor{0, 255, 0, 255});
  quad(150, 150, 250, 250, -0.75f, GXColor{255, 0, 0, 255});  // behind: hidden where they overlap
  quad(300, 100, 400, 200, -0.75f, GXColor{255, 0, 0, 255});
  quad(350, 150, 450, 250, -0.25f, GXColor{0, 255, 0, 255});  // in front
  u32 z = 0, argb = 0;
  GXPeekZ(175, 175, &z);
  GXPeekARGB(175, 175, &argb);
  finish_frame();
  expect(175, 175, 0, 255, 0, 0, "front quad wins (drawn first)");
  expect(225, 225, 255, 0, 0, 0, "back quad outside the overlap");
  expect(375, 175, 0, 255, 0, 0, "front quad wins (drawn last)");
  check(std::abs((int)z - (int)(0.25 * 16777215)) < 64, "GXPeekZ returns the depth of the front quad");
  check((argb & 0xFFFFFF) == 0x00FF00, "GXPeekARGB returns the colour of the front quad");

  // 8. alpha compare
  begin_scene("alpha_test");
  GXSetAlphaCompare(GX_GREATER, 100, GX_AOP_AND, GX_ALWAYS, 0);
  quad(100, 100, 200, 200, 0.0f, GXColor{255, 255, 0, 50});
  quad(300, 100, 400, 200, 0.0f, GXColor{255, 255, 0, 150});
  GXSetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
  finish_frame();
  expect(150, 150, 10, 20, 30, 0, "alpha 50 fails GREATER 100");
  expect(350, 150, 255, 255, 0, 0, "alpha 150 passes");

  // 9. display list recording and replay (indexed positions from a host-order array)
  begin_scene("display_list");
  static const float pos[4][3] = {{100, 300, 0}, {200, 300, 0}, {200, 400, 0}, {100, 400, 0}};
  GXClearVtxDesc();
  GXSetVtxDesc(GX_VA_POS, GX_INDEX8);
  GXSetVtxDesc(GX_VA_CLR0, GX_DIRECT);
  GXSetArray(GX_VA_POS, pos, sizeof pos[0]);
  GXBeginDisplayList(g_dl, sizeof g_dl);
  GXBegin(GX_QUADS, GX_VTXFMT0, 4);
  for (u8 i = 0; i < 4; i++) {
    GXPosition1x8(i);
    GXColor4u8(255, 0, 255, 255);
  }
  GXEnd();
  const u32 dl_size = GXEndDisplayList();
  check(dl_size > 0 && dl_size % 32 == 0, "display list size is a multiple of 32");
  GXCallDisplayList(g_dl, dl_size);
  finish_frame();
  expect(150, 350, 255, 0, 255, 0, "display list quad");
  expect(150, 150, 10, 20, 30, 0, "nothing drawn while recording");

  // 10. EFB copy to a texture, sampled afterwards (copy key = destination pointer)
  begin_scene("copy_tex");
  vtx_pos_clr_tex(false);
  quad(0, 0, 32, 64, 0.0f, GXColor{255, 255, 0, 255});
  quad(32, 0, 64, 64, 0.0f, GXColor{0, 255, 255, 255});
  GXSetTexCopySrc(0, 0, 64, 64);
  GXSetTexCopyDst(64, 64, GX_TF_RGBA8, GX_FALSE);
  GXCopyTex(g_copy, GX_TRUE);
  vtx_pos_clr_tex(true);
  GXTexObj ct;
  GXInitTexObj(&ct, g_copy, 64, 64, GX_TF_RGBA8, GX_CLAMP, GX_CLAMP, GX_FALSE);
  GXInitTexObjLOD(&ct, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
  textured_tev(&ct);
  quad(200, 200, 328, 328, 0.0f, GXColor{255, 255, 255, 255}, true);
  finish_frame();
  expect(20, 20, 10, 20, 30, 0, "copy source cleared");
  expect(230, 260, 255, 255, 0, 1, "copied texture, left half");
  expect(300, 260, 0, 255, 255, 1, "copied texture, right half");

  // 11. lighting: one positional light straight in front of the quad
  begin_scene("lighting");
  GXClearVtxDesc();
  GXSetVtxDesc(GX_VA_POS, GX_DIRECT);
  GXSetVtxDesc(GX_VA_NRM, GX_DIRECT);
  GXSetVtxAttrFmt(GX_VTXFMT1, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
  GXSetVtxAttrFmt(GX_VTXFMT1, GX_VA_NRM, GX_NRM_XYZ, GX_F32, 0);
  color_only_tev();
  GXLightObj light;
  GXInitLightPos(&light, 320, 240, 1000);
  GXInitLightColor(&light, GXColor{200, 100, 50, 255});
  GXInitLightAttn(&light, 1, 0, 0, 1, 0, 0);
  GXLoadLightObjImm(&light, GX_LIGHT0);
  GXSetChanCtrl(GX_COLOR0A0, GX_TRUE, GX_SRC_REG, GX_SRC_REG, GX_LIGHT0, GX_DF_CLAMP, GX_AF_NONE);
  GXSetChanAmbColor(GX_COLOR0A0, GXColor{20, 20, 20, 255});
  GXSetChanMatColor(GX_COLOR0A0, GXColor{255, 255, 255, 255});
  GXBegin(GX_QUADS, GX_VTXFMT1, 4);
  const float lx[4] = {220, 420, 420, 220}, ly[4] = {140, 140, 340, 340};
  for (int i = 0; i < 4; i++) {
    GXPosition3f32(lx[i], ly[i], -0.5f);
    GXNormal3f32(0, 0, 1);
  }
  GXEnd();
  finish_frame();
  expect(320, 240, 220, 120, 70, 3, "ambient + light colour * N.L");

  // 12. fog (orthographic linear: fog amount = depth)
  begin_scene("fog");
  vtx_pos_clr_tex(false);
  color_only_tev();
  GXSetFog(GX_FOG_ORTHO_LIN, 0.0f, 1.0f, 0.0f, 1.0f, GXColor{255, 255, 255, 255});
  quad(100, 100, 200, 200, -0.5f, GXColor{0, 0, 0, 255});
  GXSetFog(GX_FOG_NONE, 0, 1, 0, 1, GXColor{0, 0, 0, 0});
  finish_frame();
  expect(150, 150, 128, 128, 128, 3, "half fog");

  // 13. perspective projection: depth and perspective fog
  begin_scene("perspective");
  {
    const float n = 1.0f, f = 100.0f, cot = 1.0f / std::tan(30.0f * 3.14159265f / 180.0f);
    Mtx44 p = {};
    p[0][0] = cot / (4.0f / 3.0f);
    p[1][1] = cot;
    p[2][2] = -n / (f - n);
    p[2][3] = -(f * n) / (f - n);
    p[3][2] = -1.0f;
    GXSetProjection(p, GX_PERSPECTIVE);
    GXSetFog(GX_FOG_PERSP_LIN, 0.0f, 20.0f, n, f, GXColor{255, 255, 255, 255});
    quad(-5, -5, 5, 5, -10.0f, GXColor{0, 0, 0, 255});
    GXSetFog(GX_FOG_NONE, 0, 1, 0, 1, GXColor{0, 0, 0, 0});
    GXPeekZ(320, 240, &z);
    finish_frame();
    // depth = f/(f-n) - f*n/((f-n)*d) at eye distance d = 10; fog = d / 20
    check(std::abs((int)z - (int)((100.0 / 99.0 - 100.0 / 990.0) * 16777215)) < 256, "perspective depth");
    expect(320, 240, 128, 128, 128, 3, "perspective linear fog at half distance");
    expect(50, 240, 10, 20, 30, 0, "outside the projected quad");
    ortho_2d();
  }

  // 14. palette texture (C8 + RGB565 TLUT), mipmaps, colour swap tables
  begin_scene("ci_mip_swap");
  {
    alignas(32) static uint8_t c8[32];
    alignas(32) static uint8_t pal[16];
    for (int i = 0; i < 32; i++) c8[i] = (uint8_t)(i % 8);  // one 8x4 tile, index = x
    const uint16_t colors[8] = {0xF800, 0x07E0, 0x001F, 0x001F, 0x001F, 0x001F, 0x001F, 0x001F};
    for (int i = 0; i < 8; i++) pal[i * 2] = (uint8_t)(colors[i] >> 8), pal[i * 2 + 1] = (uint8_t)colors[i];
    GXTlutObj tl;
    GXInitTlutObj(&tl, pal, GX_TL_RGB565, 8);
    GXLoadTlut(&tl, GX_TLUT0);
    GXTexObj ci;
    GXInitTexObjCI(&ci, c8, 8, 4, GX_TF_C8, GX_CLAMP, GX_CLAMP, GX_FALSE, GX_TLUT0);
    GXInitTexObjLOD(&ci, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
    vtx_pos_clr_tex(true);
    textured_tev(&ci);
    quad(0, 0, 80, 40, 0.0f, GXColor{255, 255, 255, 255}, true);

    // RGBA8 4x4 red, level 1 (2x2) green, level 2 (1x1) blue: one 64-byte tile per level
    alignas(32) static uint8_t mip[192];
    const uint8_t lv[3][3] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}};
    for (int l = 0; l < 3; l++)
      for (int i = 0; i < 16; i++) {
        mip[l * 64 + i * 2] = 255;
        mip[l * 64 + i * 2 + 1] = lv[l][0];
        mip[l * 64 + 32 + i * 2] = lv[l][1];
        mip[l * 64 + 32 + i * 2 + 1] = lv[l][2];
      }
    GXTexObj mt;
    GXInitTexObj(&mt, mip, 4, 4, GX_TF_RGBA8, GX_REPEAT, GX_REPEAT, GX_TRUE);
    GXInitTexObjLOD(&mt, GX_NEAR_MIP_NEAR, GX_NEAR, 0, 2, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
    GXLoadTexObj(&mt, GX_TEXMAP0);
    quad(100, 0, 132, 32, 0.0f, GXColor{255, 255, 255, 255}, true, 0, 0, 8, 8);    // 1 texel per pixel
    quad(140, 0, 172, 32, 0.0f, GXColor{255, 255, 255, 255}, true, 0, 0, 16, 16);  // 2 texels per pixel
    quad(180, 0, 212, 32, 0.0f, GXColor{255, 255, 255, 255}, true, 0, 0, 32, 32);  // 4 texels per pixel

    // ras swap table: red vertex colour shown as blue
    vtx_pos_clr_tex(false);
    color_only_tev();
    GXSetTevSwapModeTable(GX_TEV_SWAP1, GX_CH_BLUE, GX_CH_GREEN, GX_CH_RED, GX_CH_ALPHA);
    GXSetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP1, GX_TEV_SWAP0);
    quad(300, 0, 340, 40, 0.0f, GXColor{255, 0, 0, 255});
    GXSetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GXSetTevSwapModeTable(GX_TEV_SWAP1, GX_CH_RED, GX_CH_RED, GX_CH_RED, GX_CH_ALPHA);
    finish_frame();
    expect(5, 5, 255, 0, 0, 0, "C8 index 0 -> red");
    expect(15, 5, 0, 255, 0, 0, "C8 index 1 -> green");
    expect(25, 5, 0, 0, 255, 0, "C8 index 2 -> blue");
    expect(116, 16, 255, 0, 0, 0, "mip level 0");
    expect(156, 16, 0, 255, 0, 0, "mip level 1");
    expect(196, 16, 0, 0, 255, 0, "mip level 2");
    expect(320, 20, 0, 0, 255, 0, "ras swap table");
  }

  // 15. indirect texturing: constant offset of +2 texels in s
  begin_scene("indirect");
  {
    alignas(32) static uint8_t ind[64];
    for (int i = 0; i < 16; i++) ind[i * 2] = 130, ind[i * 2 + 1] = 0, ind[32 + i * 2] = 0, ind[32 + i * 2 + 1] = 128;
    GXTexObj base, it;
    GXInitTexObj(&base, g_rgba8, 4, 4, GX_TF_RGBA8, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GXInitTexObjLOD(&base, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
    GXInitTexObj(&it, ind, 4, 4, GX_TF_RGBA8, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GXInitTexObjLOD(&it, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
    vtx_pos_clr_tex(true);
    textured_tev(&base);
    GXLoadTexObj(&it, GX_TEXMAP1);
    GXSetNumTexGens(2);
    GXSetTexCoordGen(GX_TEXCOORD1, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
    GXSetNumIndStages(1);
    GXSetIndTexOrder(GX_INDTEXSTAGE0, GX_TEXCOORD1, GX_TEXMAP1);
    GXSetIndTexCoordScale(GX_INDTEXSTAGE0, GX_ITS_1, GX_ITS_1);
    const f32 m[2][3] = {{0.5f, 0.0f, 0.0f}, {0.0f, 0.5f, 0.0f}};
    GXSetIndTexMtx(GX_ITM_0, m, 1);
    GXSetTevIndirect(GX_TEVSTAGE0, GX_INDTEXSTAGE0, GX_ITF_8, GX_ITB_ST, GX_ITM_0, GX_ITW_OFF, GX_ITW_OFF, GX_FALSE,
                     GX_FALSE, GX_ITBA_OFF);
    quad(0, 0, 40, 40, 0.0f, GXColor{255, 255, 255, 255}, true);
    GXSetTevDirect(GX_TEVSTAGE0);
    GXSetNumIndStages(0);
    quad(100, 0, 140, 40, 0.0f, GXColor{255, 255, 255, 255}, true);
    finish_frame();
    expect(5, 5, 120, 0, 200, 0, "texel (0,0) shifted by 2 texels");
    expect(105, 5, 0, 0, 200, 0, "same quad without the indirect stage");
  }

  // 16. z texture, destination alpha with an RGBA6 EFB, XF matrix loads inside a display list
  begin_scene("ztex_dstalpha_xf");
  {
    alignas(32) static uint8_t z8[32];
    std::memset(z8, 0x80, sizeof z8);
    GXTexObj zt;
    GXInitTexObj(&zt, z8, 8, 4, GX_TF_Z8, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GXInitTexObjLOD(&zt, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
    vtx_pos_clr_tex(true);
    textured_tev(&zt);
    GXSetZTexture(GX_ZT_REPLACE, GX_TF_Z8, 0x800000);
    quad(0, 0, 40, 40, 0.0f, GXColor{255, 255, 255, 255}, true);
    GXSetZTexture(GX_ZT_DISABLE, GX_TF_Z8, 0);
    u32 zz = 0;
    GXPeekZ(20, 20, &zz);
    check(std::abs((int)zz - 0x800080) <= 2, "z texture replaces the depth with texel + bias");

    vtx_pos_clr_tex(false);
    color_only_tev();
    GXSetPixelFmt(GX_PF_RGBA6_Z24, GX_ZC_LINEAR);
    GXSetDstAlpha(GX_TRUE, 77);
    quad(100, 0, 140, 40, 0.0f, GXColor{255, 255, 255, 255});
    GXSetDstAlpha(GX_FALSE, 0);
    u32 c = 0;
    GXPeekARGB(120, 20, &c);
    check((c >> 24) == 77, "destination alpha written instead of the TEV alpha");
    GXSetPixelFmt(GX_PF_RGB8_Z24, GX_ZC_LINEAR);

    // display list: load PNMTX0 with a +300 x translation, then draw a quad at x 0..50
    uint8_t* d = g_dl;
    auto put = [&](const void* p, size_t n) {
      std::memcpy(d, p, n);
      d += n;
    };
    const uint8_t xf = 0x10;
    const uint32_t hdr = (11u << 16) | 0x0000;  // 12 words at XF address 0 (PNMTX0)
    const float mtx[12] = {1, 0, 0, 300, 0, 1, 0, 0, 0, 0, 1, 0};
    put(&xf, 1);
    put(&hdr, 4);
    put(mtx, sizeof mtx);
    const uint8_t draw = (uint8_t)((int)GX_QUADS | (int)GX_VTXFMT0);
    const uint16_t nv = 4;
    put(&draw, 1);
    put(&nv, 2);
    const float qx[4] = {0, 50, 50, 0}, qy[4] = {300, 300, 350, 350};
    for (int i = 0; i < 4; i++) {
      const float p3[3] = {qx[i], qy[i], 0.0f};
      const uint8_t col[4] = {255, 128, 0, 255};
      put(p3, sizeof p3);
      put(col, 4);
    }
    while ((d - g_dl) % 32) *d++ = 0;
    GXCallDisplayList(g_dl, (u32)(d - g_dl));
    finish_frame();
    expect(325, 325, 255, 128, 0, 0, "display list with an XF matrix load");
    expect(25, 325, 10, 20, 30, 0, "untranslated position is empty");
    ortho_2d();
    GXDrawSphere(8, 8);  // smoke test of the debug shapes
    GXDrawCylinder(8);
  }

  // 16b. spot light (flat cut-off) and distance attenuation; GX lights per vertex, so fine grids
  begin_scene("spot_light");
  {
    GXClearVtxDesc();
    GXSetVtxDesc(GX_VA_POS, GX_DIRECT);
    GXSetVtxDesc(GX_VA_NRM, GX_DIRECT);
    GXSetVtxAttrFmt(GX_VTXFMT1, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
    GXSetVtxAttrFmt(GX_VTXFMT1, GX_VA_NRM, GX_NRM_XYZ, GX_F32, 0);
    color_only_tev();
    auto lit_grid = [](float cx, float cy, float half, float step) {
      const int n = (int)(2 * half / step);
      GXBegin(GX_QUADS, GX_VTXFMT1, (u16)(n * n * 4));
      for (int j = 0; j < n; j++)
        for (int i = 0; i < n; i++) {
          const float x0 = cx - half + i * step, y0 = cy - half + j * step;
          const float xs[4] = {x0, x0 + step, x0 + step, x0}, ys[4] = {y0, y0, y0 + step, y0 + step};
          for (int k = 0; k < 4; k++) {
            GXPosition3f32(xs[k], ys[k], -0.5f);
            GXNormal3f32(0, 0, 1);
          }
        }
      GXEnd();
    };
    GXLightObj spot, pt;
    GXInitLightPos(&spot, 160, 240, 99.5f);
    GXInitLightDir(&spot, 0, 0, -1);
    GXInitLightColor(&spot, GXColor{200, 100, 50, 255});
    GXInitLightSpot(&spot, 10.0f, GX_SP_FLAT);
    GXInitLightDistAttn(&spot, 100.0f, 0.5f, GX_DA_OFF);
    GXLoadLightObjImm(&spot, GX_LIGHT0);
    GXInitLightPos(&pt, 480, 240, 99.5f);
    GXInitLightDir(&pt, 0, 0, -1);
    GXInitLightColor(&pt, GXColor{200, 100, 50, 255});
    GXInitLightSpot(&pt, 0.0f, GX_SP_OFF);
    GXInitLightDistAttn(&pt, 100.0f, 0.5f, GX_DA_STEEP);
    GXLoadLightObjImm(&pt, GX_LIGHT1);
    GXSetChanAmbColor(GX_COLOR0A0, GXColor{20, 20, 20, 255});
    GXSetChanMatColor(GX_COLOR0A0, GXColor{255, 255, 255, 255});
    GXSetChanCtrl(GX_COLOR0A0, GX_TRUE, GX_SRC_REG, GX_SRC_REG, GX_LIGHT0, GX_DF_CLAMP, GX_AF_SPOT);
    lit_grid(160, 240, 40, 4);
    GXSetChanCtrl(GX_COLOR0A0, GX_TRUE, GX_SRC_REG, GX_SRC_REG, GX_LIGHT1, GX_DF_CLAMP, GX_AF_SPOT);
    lit_grid(480, 240, 40, 4);
    finish_frame();
    expect(160, 240, 255, 255, 255, 0, "inside the flat spot cone");
    expect(196, 240, 20, 20, 20, 1, "outside the spot cone: ambient only");
    expect(480, 240, 120, 70, 45, 3, "steep distance attenuation at the reference distance halves the light");
  }

  // 16c. indirect texturing with a dynamic S matrix: offset = texcoord * s * 2^scale / 256
  begin_scene("indirect_dynamic");
  {
    alignas(32) static uint8_t ind2[64];
    for (int i = 0; i < 16; i++) ind2[i * 2] = 130, ind2[i * 2 + 1] = 0, ind2[32 + i * 2] = 0, ind2[32 + i * 2 + 1] = 128;
    GXTexObj base, it;
    GXInitTexObj(&base, g_rgba8, 4, 4, GX_TF_RGBA8, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GXInitTexObjLOD(&base, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
    GXInitTexObj(&it, ind2, 4, 4, GX_TF_RGBA8, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GXInitTexObjLOD(&it, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
    vtx_pos_clr_tex(true);
    textured_tev(&base);
    GXLoadTexObj(&it, GX_TEXMAP1);
    GXSetNumTexGens(2);
    GXSetTexCoordGen(GX_TEXCOORD1, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
    GXSetNumIndStages(1);
    GXSetIndTexOrder(GX_INDTEXSTAGE0, GX_TEXCOORD1, GX_TEXMAP1);
    GXSetIndTexCoordScale(GX_INDTEXSTAGE0, GX_ITS_1, GX_ITS_1);
    const f32 m[2][3] = {{0.5f, 0.0f, 0.0f}, {0.0f, 0.5f, 0.0f}};
    GXSetIndTexMtx(GX_ITM_S0, m, 7);  // s = 2 after the bias: offset = texcoord * 2 * 128 / 256
    GXSetTevIndirect(GX_TEVSTAGE0, GX_INDTEXSTAGE0, GX_ITF_8, GX_ITB_ST, GX_ITM_S0, GX_ITW_OFF, GX_ITW_OFF, GX_FALSE,
                     GX_FALSE, GX_ITBA_OFF);
    quad(0, 0, 40, 40, 0.0f, GXColor{255, 255, 255, 255}, true);
    GXSetTevDirect(GX_TEVSTAGE0);
    GXSetNumIndStages(0);
    GXSetNumTexGens(1);
    finish_frame();
    expect(7, 7, 60, 60, 200, 0, "texcoord doubled by the dynamic S matrix");
    expect(25, 7, 180, 60, 200, 0, "texcoord doubled and clamped");
  }

  // 16d. wide lines and large points (widths in 1/6 pixel)
  begin_scene("lines_points");
  vtx_pos_clr_tex(false);
  color_only_tev();
  GXSetLineWidth(36, GX_TO_ZERO);
  GXBegin(GX_LINES, GX_VTXFMT0, 2);
  GXPosition3f32(100, 300, 0.0f);
  GXColor4u8(255, 0, 0, 255);
  GXPosition3f32(500, 300, 0.0f);
  GXColor4u8(255, 0, 0, 255);
  GXEnd();
  GXSetPointSize(60, GX_TO_ZERO);
  GXBegin(GX_POINTS, GX_VTXFMT0, 1);
  GXPosition3f32(100, 100, 0.0f);
  GXColor4u8(0, 255, 0, 255);
  GXEnd();
  GXSetLineWidth(6, GX_TO_ZERO);
  GXSetPointSize(6, GX_TO_ZERO);
  finish_frame();
  expect(300, 301, 255, 0, 0, 0, "6 pixel line, 1 pixel below its centre");
  expect(300, 310, 10, 20, 30, 0, "below the line");
  // (points and lines are square in vertical EFB pixels: with wider EFB pixels a 10 pixel point covers 3.3 columns)
  if (g_scale_x == g_scale) expect(103, 103, 0, 255, 0, 0, "10 pixel point, 3 pixels from its centre");
  expect(101, 103, 0, 255, 0, 0, "10 pixel point, 1 / 3 pixels from its centre");
  expect(110, 110, 10, 20, 30, 0, "outside the point");

  // 16e. two EFB copies to the same destination: the texture there is the newest copy
  begin_scene("copy_twice");
  {
    vtx_pos_clr_tex(false);
    color_only_tev();
    quad(0, 0, 64, 64, 0.0f, GXColor{255, 0, 0, 255});
    GXSetTexCopySrc(0, 0, 64, 64);
    GXSetTexCopyDst(64, 64, GX_TF_RGBA8, GX_FALSE);
    GXCopyTex(g_copy, GX_TRUE);
    quad(0, 0, 64, 64, 0.0f, GXColor{0, 0, 255, 255});
    GXCopyTex(g_copy, GX_TRUE);
    vtx_pos_clr_tex(true);
    GXTexObj ct2;
    GXInitTexObj(&ct2, g_copy, 64, 64, GX_TF_RGBA8, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GXInitTexObjLOD(&ct2, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
    textured_tev(&ct2);
    quad(200, 200, 264, 264, 0.0f, GXColor{255, 255, 255, 255}, true);
    finish_frame();
    expect(230, 230, 0, 0, 255, 0, "second copy replaced the first");
    vtx_pos_clr_tex(false);
    color_only_tev();
  }

  // 16e1. a copy repeated to the same destination with the same size overwrites the texture of the last one (no new
  // GPU image per copy); a draw recorded before the second copy still shows the first picture
  begin_scene("copy_reuse");
  {
    GXTexObj ct;
    GXInitTexObj(&ct, g_copy, 64, 64, GX_TF_RGBA8, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GXInitTexObjLOD(&ct, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
    const uint64_t textures_before = render::resources().textures, images_before = render::stats().efb_copy_images;
    for (int i = 0; i < 4; i++) {
      vtx_pos_clr_tex(false);
      color_only_tev();
      quad(0, 0, 64, 64, 0.0f, GXColor{255, 0, 0, 255});
      GXSetTexCopySrc(0, 0, 64, 64);
      GXSetTexCopyDst(64, 64, GX_TF_RGBA8, GX_FALSE);
      GXCopyTex(g_copy, GX_TRUE);
      vtx_pos_clr_tex(true);
      textured_tev(&ct);
      quad(100, 200, 164, 264, 0.0f, GXColor{255, 255, 255, 255}, true);
      vtx_pos_clr_tex(false);
      color_only_tev();
      quad(0, 0, 64, 64, 0.0f, GXColor{0, 0, 255, 255});
      GXCopyTex(g_copy, GX_TRUE);
      vtx_pos_clr_tex(true);
      textured_tev(&ct);
      quad(300, 200, 364, 264, 0.0f, GXColor{255, 255, 255, 255}, true);
      finish_frame();
    }
    expect(130, 230, 255, 0, 0, 0, "draw before the second copy: the first picture");
    expect(330, 230, 0, 0, 255, 0, "draw after the second copy: the second picture");
    check(render::resources().textures == textures_before && render::stats().efb_copy_images == images_before,
          "repeated copies to one destination reuse its texture (no GPU image created and released per copy)");
    vtx_pos_clr_tex(false);
    color_only_tev();
  }

  // 16e2. an EFB copy that is not used for a long time stays valid while its memory is unchanged (the machines'
  // shadows are rendered when a race loads and shown only after the course intro)
  begin_scene("copy_unused");
  {
    alignas(32) static uint8_t dst[64 * 64 * 4];
    std::memset(dst, 0x5A, sizeof dst);  // what the memory holds natively: never the texels
    vtx_pos_clr_tex(false);
    color_only_tev();
    quad(0, 0, 64, 64, 0.0f, GXColor{0, 255, 0, 255});
    GXSetTexCopySrc(0, 0, 64, 64);
    GXSetTexCopyDst(64, 64, GX_TF_RGBA8, GX_FALSE);
    GXCopyTex(dst, GX_TRUE);
    for (int i = 0; i < 20 * 60; i++) GXCopyDisp(g_xfb[0], GX_TRUE);  // 20 s of frames without using it
    vtx_pos_clr_tex(true);
    GXTexObj ct3;
    GXInitTexObj(&ct3, dst, 64, 64, GX_TF_RGBA8, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GXInitTexObjLOD(&ct3, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
    textured_tev(&ct3);
    quad(200, 200, 264, 264, 0.0f, GXColor{255, 255, 255, 255}, true);
    finish_frame();
    expect(230, 230, 0, 255, 0, 0, "copy still sampled after 20 s unused");
    vtx_pos_clr_tex(false);
    color_only_tev();
  }

  // 16f. a texture rewritten in place (same address, format and size, as car_model_change_color does with a
  // TPL) is decoded again on the next frame; an unchanged one is not
  begin_scene("texture_rewrite");
  {
    alignas(32) static uint8_t img[64];  // 4x4 RGBA8: one tile, AR pairs then GB pairs
    auto fill = [](uint8_t r, uint8_t gr, uint8_t b) {
      for (int i = 0; i < 16; i++) {
        img[i * 2] = 255, img[i * 2 + 1] = r;
        img[32 + i * 2] = gr, img[32 + i * 2 + 1] = b;
      }
    };
    fill(255, 0, 0);
    vtx_pos_clr_tex(true);
    GXTexObj obj;
    GXInitTexObj(&obj, img, 4, 4, GX_TF_RGBA8, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GXInitTexObjLOD(&obj, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
    textured_tev(&obj);
    quad(100, 100, 200, 200, 0.0f, GXColor{255, 255, 255, 255}, true);
    finish_frame();
    expect(150, 150, 255, 0, 0, 0, "texture before the rewrite");
    const uint64_t uploads = render::stats().texture_uploads;
    begin_scene("texture_rewrite_same");
    quad(100, 100, 200, 200, 0.0f, GXColor{255, 255, 255, 255}, true);
    finish_frame();
    expect(150, 150, 255, 0, 0, 0, "unchanged texture");
    check(render::stats().texture_uploads == uploads, "an unchanged texture is not decoded again");
    fill(0, 255, 0);
    begin_scene("texture_rewrite_new");
    quad(100, 100, 200, 200, 0.0f, GXColor{255, 255, 255, 255}, true);
    finish_frame();
    expect(150, 150, 0, 255, 0, 0, "texture rewritten in place");
    check(render::stats().texture_uploads == uploads + 1, "a texture rewritten in place is decoded once more");
    vtx_pos_clr_tex(false);
    color_only_tev();
  }

  // 16g. the movie picture of the movie module (movie.c movie_mpeg_play_disp): a luma I8 and a half-size chroma
  // IA8 texture (alpha Cb, intensity Cr) turned into RGB by four TEV stages with signed colour register C0,
  // konstant colours, channel swaps and unclamped intermediate results; a quad with s16 texture coordinates, drawn
  // clockwise (top right, bottom right, bottom left, top left) with back faces culled. Left half grey (Y 128,
  // Cb = Cr = 128), right half red (Y 81, Cb 90, Cr 240).
  begin_scene("movie_yuv");
  {
    alignas(32) static uint8_t luma[16 * 8];       // 16x8 I8: 2x2 tiles of 8x4
    alignas(32) static uint8_t chroma[8 * 4 * 2];  // 8x4 IA8: 2 tiles of 4x4
    for (int ty = 0; ty < 2; ty++)
      for (int tx = 0; tx < 2; tx++)
        for (int i = 0; i < 32; i++) luma[(ty * 2 + tx) * 32 + i] = tx == 0 ? 128 : 81;
    for (int tx = 0; tx < 2; tx++)
      for (int i = 0; i < 16; i++) {
        chroma[tx * 32 + i * 2] = tx == 0 ? 128 : 90;       // A: Cb
        chroma[tx * 32 + i * 2 + 1] = tx == 0 ? 128 : 240;  // I: Cr
      }
    GXTexObj y_tex, c_tex;
    GXInitTexObj(&y_tex, luma, 16, 8, GX_TF_I8, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GXInitTexObj(&c_tex, chroma, 8, 4, GX_TF_IA8, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GXInitTexObjLOD(&y_tex, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
    GXInitTexObjLOD(&c_tex, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
    GXSetNumTexGens(2);
    GXSetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
    GXSetTexCoordGen(GX_TEXCOORD1, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
    GXSetNumTevStages(4);
    GXSetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP1, GX_COLOR_NULL);
    GXSetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_TEXC, GX_CC_KONST, GX_CC_C0);
    GXSetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_FALSE, GX_TEVPREV);
    GXSetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_TEXA, GX_CA_KONST, GX_CA_A0);
    GXSetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_SUB, GX_TB_ZERO, GX_CS_SCALE_1, GX_FALSE, GX_TEVPREV);
    GXSetTevKColorSel(GX_TEVSTAGE0, GX_TEV_KCSEL_K0);
    GXSetTevKAlphaSel(GX_TEVSTAGE0, GX_TEV_KASEL_K0_A);
    GXSetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP1);
    GXSetTevOrder(GX_TEVSTAGE1, GX_TEXCOORD1, GX_TEXMAP0, GX_COLOR_NULL);
    GXSetTevColorIn(GX_TEVSTAGE1, GX_CC_ZERO, GX_CC_TEXC, GX_CC_KONST, GX_CC_CPREV);
    GXSetTevColorOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_FALSE, GX_TEVPREV);
    GXSetTevAlphaIn(GX_TEVSTAGE1, GX_CA_ZERO, GX_CA_TEXA, GX_CA_KONST, GX_CA_APREV);
    GXSetTevAlphaOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_FALSE, GX_TEVPREV);
    GXSetTevKColorSel(GX_TEVSTAGE1, GX_TEV_KCSEL_K1);
    GXSetTevKAlphaSel(GX_TEVSTAGE1, GX_TEV_KASEL_K1_A);
    GXSetTevSwapMode(GX_TEVSTAGE1, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GXSetTevOrder(GX_TEVSTAGE2, GX_TEXCOORD0, GX_TEXMAP1, GX_COLOR_NULL);
    GXSetTevColorIn(GX_TEVSTAGE2, GX_CC_ZERO, GX_CC_TEXC, GX_CC_KONST, GX_CC_CPREV);
    GXSetTevColorOp(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GXSetTevAlphaIn(GX_TEVSTAGE2, GX_CA_ZERO, GX_CA_TEXA, GX_CA_KONST, GX_CA_APREV);
    GXSetTevAlphaOp(GX_TEVSTAGE2, GX_TEV_SUB, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GXSetTevKColorSel(GX_TEVSTAGE2, GX_TEV_KCSEL_K2);
    GXSetTevKAlphaSel(GX_TEVSTAGE2, GX_TEV_KASEL_K2_A);
    GXSetTevSwapMode(GX_TEVSTAGE2, GX_TEV_SWAP0, GX_TEV_SWAP2);
    GXSetTevOrder(GX_TEVSTAGE3, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR_NULL);
    GXSetTevColorIn(GX_TEVSTAGE3, GX_CC_CPREV, GX_CC_APREV, GX_CC_KONST, GX_CC_ZERO);
    GXSetTevColorOp(GX_TEVSTAGE3, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GXSetTevAlphaIn(GX_TEVSTAGE3, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO);
    GXSetTevAlphaOp(GX_TEVSTAGE3, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GXSetTevSwapMode(GX_TEVSTAGE3, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GXSetTevKColorSel(GX_TEVSTAGE3, GX_TEV_KCSEL_K3);
    GXSetTevColorS10(GX_TEVREG0, GXColorS10{-111, 0, -138, 68});
    GXSetTevKColor(GX_KCOLOR0, GXColor{0x66, 0x00, 0xFF, 0x32});
    GXSetTevKColor(GX_KCOLOR1, GXColor{0x94, 0x00, 0x94, 0x94});
    GXSetTevKColor(GX_KCOLOR2, GXColor{0xCB, 0x00, 0x05, 0xCF});
    GXSetTevKColor(GX_KCOLOR3, GXColor{0x00, 0xFF, 0x00, 0x00});
    GXSetTevSwapModeTable(GX_TEV_SWAP0, GX_CH_RED, GX_CH_GREEN, GX_CH_BLUE, GX_CH_ALPHA);
    GXSetTevSwapModeTable(GX_TEV_SWAP1, GX_CH_RED, GX_CH_ALPHA, GX_CH_ALPHA, GX_CH_ALPHA);
    GXSetTevSwapModeTable(GX_TEV_SWAP2, GX_CH_RED, GX_CH_RED, GX_CH_ALPHA, GX_CH_RED);
    GXSetNumChans(0);
    GXSetZMode(GX_TRUE, GX_ALWAYS, GX_FALSE);
    GXSetBlendMode(GX_BM_BLEND, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
    GXLoadTexObj(&y_tex, GX_TEXMAP0);
    GXLoadTexObj(&c_tex, GX_TEXMAP1);
    GXClearVtxDesc();
    GXSetVtxDesc(GX_VA_POS, GX_DIRECT);
    GXSetVtxDesc(GX_VA_TEX0, GX_DIRECT);
    GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
    GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX0, GX_TEX_ST, GX_S16, 0);
    // the projection of screen2d_set_projection: C_MTXOrtho(0, 480, 0, 640, 0, 1000); the quad lies at z = 0.0001,
    // 1e-7 in front of the near plane in clip space (the console draws it)
    Mtx44 proj = {};
    proj[0][0] = 2.0f / 640.0f;
    proj[0][3] = -1.0f;
    proj[1][1] = -2.0f / 480.0f;
    proj[1][3] = 1.0f;
    proj[2][2] = -1.0f / 1000.0f;
    proj[2][3] = -1.0f;
    proj[3][3] = 1.0f;
    GXSetProjection(proj, GX_ORTHOGRAPHIC);
    GXSetCullMode(GX_CULL_BACK);
    GXBegin(GX_QUADS, GX_VTXFMT0, 4);
    GXPosition3f32(400.0f, 100.0f, 0.0001f);
    GXTexCoord2s16(1, 0);
    GXPosition3f32(400.0f, 200.0f, 0.0001f);
    GXTexCoord2s16(1, 1);
    GXPosition3f32(200.0f, 200.0f, 0.0001f);
    GXTexCoord2s16(0, 1);
    GXPosition3f32(200.0f, 100.0f, 0.0001f);
    GXTexCoord2s16(0, 0);
    finish_frame();
    expect(250, 150, 130, 130, 130, 4, "grey (Y 128)");
    expect(350, 150, 254, 0, 0, 5, "red (Y 81, Cb 90, Cr 240)");
    ortho_2d();
    GXSetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
    vtx_pos_clr_tex(false);
    color_only_tev();
  }

  // 17. internal resolution x2
  render::set_internal_scale(2);
  g_scale = 2;
  g_scale_x = render::internal_scale_x100() / 100;
  begin_scene("scale2");
  quad(100, 100, 200, 200, 0.0f, GXColor{255, 0, 0, 255});
  finish_frame();
  check(g_w == 640 * g_scale_x && g_h == 960, "display copy at twice the native size");
  expect(150, 150, 255, 0, 0, 0, "red quad at scale 2");
  expect(99, 150, 10, 20, 30, 0, "left of the quad at scale 2");
  render::set_internal_scale(1);
  g_scale = 1;
  g_scale_x = render::internal_scale_x100() / 100;

  // 18. black presentation (VISetBlack)
  begin_scene("black");
  quad(100, 100, 200, 200, 0.0f, GXColor{255, 0, 0, 255});
  GXCopyDisp(g_xfb[0], GX_TRUE);
  render::present(true);
  render::read_last_frame_rgba(g_img, g_w, g_h);
  expect(150, 150, 0, 0, 0, 0, "black picture");
}

// The pixels of native row y, x in [x0, x1), whose red channel is neither (about) the clear colour's nor full: the
// partly covered pixels of an edge between a red or white shape and the clear colour.
int blended_pixels(int y, int x0, int x1) {
  int n = 0;
  for (int x = x0; x < x1; x++) {
    const int px = x * g_scale_x + g_scale_x / 2, py = y * g_scale + g_scale / 2;
    if (px >= g_w || py >= g_h) continue;
    const int r = g_img[((size_t)py * g_w + px) * 4];
    if (r > 30 && r < 235) n++;
  }
  return n;
}

// The triangle edge and the alpha-tested texture edge with the edge smoothing in use (samples: what the renderer says
// it runs, render::edge_samples).
void edge_scene(const char* name, int samples, bool ssaa) {
  // a red triangle with a diagonal edge; peeks inside it (a flat area: the values without edge smoothing)
  std::string label = std::string(name) + "_triangle";
  begin_scene(label.c_str());
  vtx_pos_clr_tex(false);
  color_only_tev();
  GXBegin(GX_TRIANGLES, GX_VTXFMT0, 3);
  GXPosition3f32(100, 100, -0.5f);
  GXColor4u8(255, 0, 0, 255);
  GXPosition3f32(300, 100, -0.5f);
  GXColor4u8(255, 0, 0, 255);
  GXPosition3f32(100, 300, -0.5f);
  GXColor4u8(255, 0, 0, 255);
  GXEnd();
  u32 z = 0, argb = 0;
  GXPeekZ(150, 150, &z);
  GXPeekARGB(150, 150, &argb);
  finish_frame();
  check(std::abs((int)z - (int)(0.5 * 16777215)) < 64, "resolved GXPeekZ on the flat triangle");
  check((argb & 0xFFFFFF) == 0xFF0000, "resolved GXPeekARGB on the flat triangle");
  expect(150, 150, 255, 0, 0, 0, "inside the triangle");
  expect(250, 250, 10, 20, 30, 0, "outside the triangle");
  // the hypotenuse x + y = 400 crosses row 200 at x = 200 and each row between at one place: partly covered pixels
  int blended = 0;
  for (int y = 150; y < 250; y += 10) blended += blended_pixels(y, 400 - y - 3, 400 - y + 3);
  if (samples > 1)
    check(blended >= 5, "the triangle's diagonal edge is smoothed (partly covered pixels)");
  else
    check(blended == 0, "no edge smoothing: no partly covered pixels");

  // an 8x8 IA8 texture, opaque where x + y > 7, magnified with bilinear filtering onto 160x160 pixels and alpha tested
  // (GREATER 127): the edge the test cuts runs inside the texels. Only supersampling smooths it (MSAA shades a pixel
  // once and the test keeps or drops all of its samples). (The edge runs like the triangle's: the two samples of 2x
  // lie on a line along the other diagonal.)
  alignas(32) static uint8_t ia8[128];
  for (int y = 0; y < 8; y++)
    for (int x = 0; x < 8; x++) {
      const int i = ((y / 4) * 2 + x / 4) * 32 + ((y % 4) * 4 + x % 4) * 2;
      ia8[i] = x + y > 7 ? 255 : 0;  // alpha (the first byte)
      ia8[i + 1] = 255;              // intensity: white wherever the test lets it through
    }
  label = std::string(name) + "_alpha_edge";
  begin_scene(label.c_str());
  vtx_pos_clr_tex(true);
  GXTexObj t;
  GXInitTexObj(&t, ia8, 8, 8, GX_TF_IA8, GX_CLAMP, GX_CLAMP, GX_FALSE);
  GXInitTexObjLOD(&t, GX_LINEAR, GX_LINEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
  textured_tev(&t);
  GXSetAlphaCompare(GX_GREATER, 127, GX_AOP_AND, GX_ALWAYS, 0);
  quad(100, 100, 260, 260, 0.0f, GXColor{255, 255, 255, 255}, true);
  GXSetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
  finish_frame();
  expect(240, 240, 255, 255, 255, 0, "opaque corner of the alpha-tested quad");
  expect(120, 120, 10, 20, 30, 0, "cut-out corner of the alpha-tested quad");
  blended = 0;
  for (int y = 110; y < 250; y += 10) blended += blended_pixels(y, 100, 260);
  if (samples > 1 && ssaa)
    check(blended >= 5, "supersampling smooths the edge the alpha test cuts");
  else
    check(blended == 0, "without supersampling the alpha-tested edge stays hard");
  vtx_pos_clr_tex(false);
  color_only_tev();
}

void run_edge_scenes() {
  const int n = render::edge_samples();
  const bool ss = render::edge_sample_shading();
  // display copies without the vertical (deflicker) filter, which would blend the rows of every edge
  GXSetCopyFilter(GX_FALSE, nullptr, GX_FALSE, nullptr);
  std::printf("edge smoothing: %d samples%s\n", n, ss ? ", every sample shaded" : "");
  check(n > 1 && n <= g_samples, "edge smoothing in use (at most the samples asked for)");
  check(ss == (g_ssaa && n > 1), "sample shading as asked for");
  ortho_2d();
  edge_scene("edge", n, ss);
  // switched off and on again between two frames (the in-game menu's live change): the EFB is made again at once
  render::set_edge_smoothing(1, false);
  check(render::edge_samples() == 1 && !render::edge_sample_shading(), "edge smoothing switched off");
  edge_scene("edge_off", 1, false);
  render::set_edge_smoothing(g_samples, g_ssaa);
  check(render::edge_samples() == n && render::edge_sample_shading() == ss, "edge smoothing switched on again");
  edge_scene("edge_on_again", n, ss);
}

// OpenGL only ("--opengl"): the VI's retrace may present from a game thread while the main thread waits (a GL context
// is current on one thread at a time; src/render/gl/gl_internal.h): drawn on the main thread, presented and read back
// on another one, then drawn and presented on the main thread again.
void run_other_thread_scene() {
  begin_scene("other_thread");
  quad(100, 100, 200, 200, 0.0f, GXColor{0, 255, 0, 255});
  GXCopyDisp(g_xfb[g_frame++ & 1], GX_TRUE);
  GXDrawDone();
  bool ok = false;
  std::thread other([&ok] {
    render::present(false);
    ok = render::read_last_frame_rgba(g_img, g_w, g_h);
  });
  other.join();
  check(ok, "present and readback on another thread");
  expect(150, 150, 0, 255, 0, 0, "green quad presented on another thread");
  expect(50, 50, 10, 20, 30, 0, "clear colour presented on another thread");
  begin_scene("other_thread_back");
  quad(100, 100, 200, 200, 0.0f, GXColor{0, 0, 255, 255});
  finish_frame();
  expect(150, 150, 0, 0, 255, 0, "blue quad on the main thread again");
}

// ---- "--post fxaa|smaa": post-process smoothing of the display copies (docs/RENDERER.md "Post-process smoothing
// (FXAA, SMAA)"). A white triangle on the dark clear colour: its long edge from (500, 100) to (100, 400) is a hard
// diagonal (3 rows for every 4 columns), its other edges are a horizontal line (y 100) and a vertical one (x 100).

// The triangle's scene, drawn and read back (g_img).
void draw_post_scene(const char* name) {
  begin_scene(name);
  vtx_pos_clr_tex(false);
  color_only_tev();
  GXBegin(GX_TRIANGLES, GX_VTXFMT0, 3);
  GXPosition3f32(100, 100, 0);
  GXColor4u8(255, 255, 255, 255);
  GXPosition3f32(500, 100, 0);
  GXColor4u8(255, 255, 255, 255);
  GXPosition3f32(100, 400, 0);
  GXColor4u8(255, 255, 255, 255);
  GXEnd();
  finish_frame();
}

// Distance in picture pixels from picture pixel (px, py) to the triangle's nearest edge (scale_x / scale_y: picture
// pixels per native pixel).
double post_edge_distance(int px, int py, int sx, int sy) {
  const double x = (px + 0.5) / sx, y = (py + 0.5) / sy;  // native coordinates of the pixel centre
  const auto seg = [&](double x0, double y0, double x1, double y1) {
    const double dx = x1 - x0, dy = y1 - y0;
    const double t = std::fmax(0.0, std::fmin(1.0, ((x - x0) * dx + (y - y0) * dy) / (dx * dx + dy * dy)));
    const double ex = (x0 + t * dx - x) * sx, ey = (y0 + t * dy - y) * sy;  // in picture pixels
    return std::sqrt(ex * ex + ey * ey);
  };
  return std::fmin(seg(500, 100, 100, 400), std::fmin(seg(100, 100, 500, 100), seg(100, 100, 100, 400)));
}

// The rows of the diagonal (away from its ends: native rows 120..380), and how many of them have a pixel between the
// background and white within 3 picture pixels of the edge.
void diagonal_rows(const std::vector<uint8_t>& img, int w, int sx, int sy, int& rows, int& smoothed) {
  rows = smoothed = 0;
  for (int py = 120 * sy; py < 380 * sy; py++) {
    const double xe = (500.0 - ((py + 0.5) / sy - 100.0) * 4.0 / 3.0) * sx;  // the edge's x in picture pixels
    rows++;
    for (int px = (int)xe - 3; px <= (int)xe + 3; px++) {
      const uint8_t r = img[((size_t)py * w + px) * 4];
      if (r > 10 + 8 && r < 255 - 8) {
        smoothed++;
        break;
      }
    }
  }
}

// Compares the smoothed picture `aa` with the unsmoothed `off` of the same scene: pixels farther than 3 picture pixels
// from an edge are unchanged (flat areas), the diagonal edge has pixels between the two colours in most rows, and the
// smoothing changed pixels next to the edges - at least as many as the diagonal has rows, so that a pass which writes
// its source unchanged fails. With edge smoothing as well (--msaa / --ssaa with --post) the unsmoothed picture's
// diagonal is smoothed already: it must then show the edge smoothing's partly covered pixels, and the changed pixels
// are what tells that the post-process smoothing ran on top of it.
void check_post_picture(const std::vector<uint8_t>& off, const std::vector<uint8_t>& aa, int w, int h, int sx, int sy,
                        const char* what) {
  char msg[256];
  int far_changed = 0, near_changed = 0, off_between = 0;
  for (int py = 0; py < h; py++)
    for (int px = 0; px < w; px++) {
      const size_t i = ((size_t)py * w + px) * 4;
      const double d = post_edge_distance(px, py, sx, sy);
      if (std::memcmp(&off[i], &aa[i], 3) != 0) (d > 3.0 ? far_changed : near_changed)++;
      // with edge smoothing the edge pixels are mixed already without the post-process smoothing: only pixels away
      // from the edges count then
      if (off[i] != 10 && off[i] != 255 && (g_samples == 1 || d > 1.5)) off_between++;
    }
  std::snprintf(msg, sizeof msg, "%s: the unsmoothed picture has only the two colours%s (%d other pixels)", what,
                g_samples > 1 ? " away from the edges" : "", off_between);
  check(off_between == 0, msg);
  std::snprintf(msg, sizeof msg, "%s: flat areas unchanged (%d pixels farther than 3 from an edge changed)", what,
                far_changed);
  check(far_changed == 0, msg);
  int rows = 0, smoothed = 0;
  diagonal_rows(aa, w, sx, sy, rows, smoothed);
  std::snprintf(msg, sizeof msg, "%s: the diagonal edge is smoothed in %d of %d rows (at least 80 %%)", what, smoothed,
                rows);
  check(smoothed * 5 >= rows * 4, msg);
  if (g_samples > 1) {
    int off_rows = 0, off_smoothed = 0;
    diagonal_rows(off, w, sx, sy, off_rows, off_smoothed);
    std::snprintf(msg, sizeof msg,
                  "%s: without the post-process smoothing the diagonal has the edge smoothing's partly covered pixels "
                  "in %d of %d rows (at least 50 %%)",
                  what, off_smoothed, off_rows);
    check(off_smoothed * 2 >= off_rows, msg);
  }
  std::snprintf(msg, sizeof msg,
                "%s: the post-process smoothing changed %d pixels within 3 of an edge (at least %d: one per row of the "
                "diagonal)",
                what, near_changed, rows);
  std::printf("%s\n", msg);
  check(near_changed >= rows, msg);
}

// With edge smoothing as well (--msaa / --ssaa with --post): the multisampled EFB is in use (the GPU may offer fewer
// samples than asked for, but not one), with sample shading as asked.
void check_post_edge_smoothing(const char* what) {
  if (g_samples == 1) return;
  const int n = render::edge_samples();
  const bool ss = render::edge_sample_shading();
  char msg[160];
  std::snprintf(msg, sizeof msg, "%s: edge smoothing in use with %d samples%s (asked for: %d%s)", what, n,
                ss ? ", every sample shaded" : "", g_samples, g_ssaa ? ", every sample shaded" : "");
  check(n > 1 && n <= g_samples && ss == g_ssaa, msg);
}

void run_post_scenes(render::PostAA mode, const char* name) {
  std::string n = std::string("post_") + name;
  // the program's picture: display copies without the console's deflicker filter (its vertical blur would put grey
  // rows on the edges; docs/RENDERER.md "Display copies: the deflicker filter")
  render::set_copy_filter(false);
  // the mode of Config::post_aa (render::init) from the first display copy on
  draw_post_scene((n + "_init").c_str());
  check_post_edge_smoothing(name);
  const std::vector<uint8_t> aa_init = g_img;
  render::set_post_smoothing(render::PostAA::Off);
  draw_post_scene("post_off");
  const std::vector<uint8_t> off = g_img;
  check_post_picture(off, aa_init, g_w, g_h, g_scale_x, g_scale, name);
  // switched on again (live, as the in-game menu): the same picture (deterministic)
  render::set_post_smoothing(mode);
  draw_post_scene(n.c_str());
  check(g_img == aa_init, "switched on again: the same smoothed picture");
  // switched off: the unsmoothed picture again, byte for byte
  render::set_post_smoothing(render::PostAA::Off);
  draw_post_scene("post_off_again");
  check(g_img == off, "switched off: the picture without smoothing, byte for byte");
  // another display copy size (internal resolution 2x): the passes' images are made again
  render::set_internal_scale(2);
  g_scale = 2;
  g_scale_x *= 2;
  draw_post_scene("post_off_scale2");
  const std::vector<uint8_t> off2 = g_img;
  render::set_post_smoothing(mode);
  draw_post_scene((n + "_scale2").c_str());
  check(g_w == 640 * g_scale_x && g_h == 960, "scale 2: the smoothed picture has the display copy's size");
  check_post_edge_smoothing((n + " at scale 2").c_str());  // (the EFB made again keeps its samples)
  check_post_picture(off2, g_img, g_w, g_h, g_scale_x, g_scale, (n + " at scale 2").c_str());
  render::set_internal_scale(1);
  g_scale = 1;
  g_scale_x /= 2;
  draw_post_scene((n + "_scale1").c_str());
  check(g_img == aa_init, "back at scale 1: the same smoothed picture");
  render::set_post_smoothing(render::PostAA::Off);
}

// "--post-bench" with "--post fxaa|smaa" (development, no ctest; docs/RENDERER.md "Post-process smoothing (FXAA,
// SMAA)", cost): the GPU time a frame takes (render::timing: Vulkan the frames' command buffers, OpenGL the span from a
// frame's first command to its present) with the smoothing off and on, at internal scales 2 and 4, in two scenes: the
// triangle above (few edges) and a field of 1200 small triangles of changing colours (edges everywhere). Blocks of 60
// frames, off and on alternating, 8 of each after 10 frames to settle; prints the medians of the blocks.
void draw_bench_scene(bool edges_everywhere) {
  begin_scene("bench");
  vtx_pos_clr_tex(false);
  color_only_tev();
  if (!edges_everywhere) {
    GXBegin(GX_TRIANGLES, GX_VTXFMT0, 3);
    GXPosition3f32(100, 100, 0);
    GXColor4u8(255, 255, 255, 255);
    GXPosition3f32(500, 100, 0);
    GXColor4u8(255, 255, 255, 255);
    GXPosition3f32(100, 400, 0);
    GXColor4u8(255, 255, 255, 255);
    GXEnd();
  } else {
    GXBegin(GX_TRIANGLES, GX_VTXFMT0, 40 * 30 * 3);
    for (int y = 0; y < 30; y++)
      for (int x = 0; x < 40; x++) {
        const float x0 = x * 16.0f, y0 = y * 16.0f;
        const uint8_t c = (uint8_t)((x * 37 + y * 91) & 255);
        const float px[3] = {x0 + 1.0f, x0 + 15.0f, x0 + 4.0f}, py[3] = {y0 + 2.0f, y0 + 6.0f, y0 + 15.0f};
        for (int i = 0; i < 3; i++) {
          GXPosition3f32(px[i], py[i], 0);
          GXColor4u8(c, (uint8_t)(255 - c), (uint8_t)(c ^ 0x5A), 255);
        }
      }
    GXEnd();
  }
  GXCopyDisp(g_xfb[g_frame++ & 1], GX_TRUE);
  GXDrawDone();
  render::present(false);
}

void run_post_bench(render::PostAA mode, const char* name) {
  render::set_copy_filter(false);
  render::set_timing(true);
  for (int scale : {2, 4}) {
    render::set_internal_scale(scale);
    for (bool edges : {false, true}) {
      std::vector<double> ms[2];  // per frame, of each block: [0] off, [1] on
      for (int block = 0; block < 16; block++) {
        const int on = block & 1;
        render::set_post_smoothing(on ? mode : render::PostAA::Off);
        for (int i = 0; i < 10; i++) draw_bench_scene(edges);  // (the GPU times of earlier frames arrive late)
        const render::Timing a = render::timing();
        for (int i = 0; i < 60; i++) draw_bench_scene(edges);
        const render::Timing b = render::timing();
        ms[on].push_back((double)(b.gpu_ns - a.gpu_ns) / 1e6 / 60.0);
      }
      for (auto& v : ms) std::sort(v.begin(), v.end());
      const double off = (ms[0][3] + ms[0][4]) / 2, on = (ms[1][3] + ms[1][4]) / 2;
      std::printf("post bench %s, scale %d (%dx%d), %s: GPU per frame off %.3f ms, %s %.3f ms (%+.3f ms)\n",
                  render::backend_name(), scale, 640 * scale, 480 * scale, edges ? "edges everywhere" : "few edges",
                  off, name, on, on - off);
    }
  }
  render::set_post_smoothing(render::PostAA::Off);
  render::set_internal_scale(1);
}

// ---- 0.4.0: the scenes of the other graphics options (each returns 0, 1 or 77 = not built yet) ---------------------
#include "scene_colour.cpp"
#include "scene_shadow.cpp"
#include "scene_textures.cpp"
#include "scene_window.cpp"
#include "scene_v040_all.cpp"  // (after the others: it uses their helpers)
// ---- 0.6.0: an EFB copy read back into memory
#include "scene_copy_to_memory.cpp"
// ---- 0.8.1: the EFB alpha's rules (constant destination alpha, copies to RGB5A3)
#include "scene_alpha_rules.cpp"

}  // namespace

int main(int argc, char** argv) {
  bool wide = false, opengl = false, post_bench = false;
  const char* post = nullptr;  // "--post fxaa|smaa": only the post-process smoothing scenes (run_post_scenes)
  // 0.4.0: "--textures", "--shadow", "--window", "--console-colour", "--v040-all", "--present-bench"; 0.6.0:
  // "--copy-to-memory", "--copy-to-memory-bench" (each runs only its own scenes)
  std::string v040;
  for (int i = 1; i < argc; i++) {
    for (const char* f : {"--textures", "--shadow", "--window", "--console-colour", "--v040-all", "--present-bench",
                          "--copy-to-memory", "--copy-to-memory-bench", "--alpha-rules"})
      if (std::strcmp(argv[i], f) == 0) v040 = f + 2;
    wide = wide || std::strcmp(argv[i], "--wide") == 0;
    opengl = opengl || std::strcmp(argv[i], "--opengl") == 0;
    if ((std::strcmp(argv[i], "--msaa") == 0 || std::strcmp(argv[i], "--ssaa") == 0) && i + 1 < argc) {
      g_ssaa = argv[i][2] == 's';
      g_samples = std::atoi(argv[++i]);
      if (g_samples != 2 && g_samples != 4 && g_samples != 8) {
        std::fprintf(stderr, "%s N: 2, 4 or 8\n", argv[i - 1]);
        return 2;
      }
    }
    post_bench = post_bench || std::strcmp(argv[i], "--post-bench") == 0;  // (with --post: run_post_bench)
    if (std::strcmp(argv[i], "--post") == 0 && i + 1 < argc) post = argv[++i];
  }
  render::Config cfg;
  cfg.headless = true;
  cfg.internal_scale = 1;
  cfg.msaa_samples = g_samples;  // (1: off)
  cfg.sample_shading = g_ssaa;
  if (opengl) cfg.backend = render::BackendKind::OpenGL;
  render::PostAA post_mode = render::PostAA::Off;
  if (post) {
    if (std::strcmp(post, "fxaa") == 0) {
      post_mode = render::PostAA::FXAA;
    } else if (std::strcmp(post, "smaa") == 0) {
      post_mode = render::PostAA::SMAA;
    } else {
      std::fprintf(stderr, "--post %s: fxaa or smaa\n", post);
      return 2;
    }
    cfg.post_aa = post_mode;
  }
  if (!render::init(nullptr, cfg)) {
    std::printf("SKIP: no usable %s device\n", opengl ? "OpenGL 4.1" : "Vulkan");
    return 77;
  }
  static uint8_t fifo[64 * 1024];
  GXInit(fifo, sizeof fifo);
  make_textures();
  // "--wide" (ctest render_gx_scene_wide): every scene again with the EFB of the ultrawide option (docs/WIDESCREEN.md):
  // 3 EFB columns per native column at 32:9 (scale 1) and 6 at scale 2; every scene must look the same at native
  // coordinates (copies and their textures, mipmap copies, peeks, scissor, viewports, clears, fog ranges)
  if (wide) {
    render::set_wide_aspect(32.0f / 9.0f);
    g_scale_x = render::internal_scale_x100() / 100;
    check(g_scale_x == 3 && render::internal_scale_y_x100() == 100, "32:9: three EFB columns per native column");
  }
  if (!v040.empty()) {
    const int rc = v040 == "textures" ? run_texture_scenes()
                   : v040 == "shadow" ? run_shadow_scenes()
                   : v040 == "window" ? run_window_scenes()
                   : v040 == "console-colour" ? run_colour_scenes()
                   : v040 == "v040-all"       ? run_v040_all_scenes()
                   : v040 == "copy-to-memory" ? run_copy_to_memory_scenes()
                   : v040 == "copy-to-memory-bench" ? run_copy_to_memory_bench()
                   : v040 == "alpha-rules"          ? run_alpha_rule_scenes()
                                                    : run_present_bench();
    if (rc != 77) std::printf("%d checks, %d failures (%s)\n", checks, failures, v040.c_str());
    render::shutdown();
    return rc == 77 ? 77 : (failures || rc ? 1 : 0);
  }
  if (post) {
    ortho_2d();
    run_post_scenes(post_mode, post);
    if (post_bench) run_post_bench(post_mode, post);
  } else {
    run_scenes();
  }
  if (opengl && !post) run_other_thread_scene();
  if (g_samples > 1 && !post) run_edge_scenes();
  if (wide) {
    check(std::fabs(render::last_frame_aspect() - 4.0f / 3.0f) < 1e-6f, "the shown picture keeps its display aspect");
    render::set_wide_aspect(0.0f);
    check(render::internal_scale_x100() == 100, "back to square EFB pixels");
  }
  const render::Stats st = render::stats();
  std::printf("%d checks, %d failures (frames %llu, batches %llu, texture uploads %llu, efb copies %llu, peeks %llu)\n",
              checks, failures, (unsigned long long)st.frames, (unsigned long long)st.batches,
              (unsigned long long)st.texture_uploads, (unsigned long long)st.efb_copies, (unsigned long long)st.peeks);
  render::shutdown();
  return failures ? 1 : 0;
}
