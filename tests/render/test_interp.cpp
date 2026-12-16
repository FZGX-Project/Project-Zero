// Headless test of the frame interpolation's tags of 0.2.0 (gx.h GXPortInterp*, src/render/gx/interp.cpp,
// docs/FRAMERATE.md "Tags (0.2.0)"): two synthetic game pictures A and B, recorded as the game's are, with
//   - a 3D object tagged with GXPortInterpObjectEx (red) and one with the 0.1.x GXPortInterpObject (yellow),
//   - an orthographic 2D draw anchored to a point of the red object (GXPortInterpAnchor2D, green) and an unanchored
//     one drawn after the anchor ended (magenta, must stay); a "lens flare" sprite halfway between the screen centre
//     and that point (GXPortInterpAnchor2DEx with weight 0.5, cyan),
//   - a texture matrix that scrolls (GXPortInterpTexScroll),
//   - a draw queued while its object was current and drawn later without a tag (GXPortInterpQueue / Dequeue, blue),
//   - a second camera view in the bottom-right quarter (split screen) with an object (orange) and a 2D sprite anchored
//     to it but drawn through the whole screen's viewport and orthographic projection (purple),
//   - a bar that turns by 40 degrees about the view axis (light green), with an "arrow" sprite anchored to a point
//     that turns with it, along x only (GXPortInterpAnchor2DExXY, wx 0.5, wy 0: the chaser arrow's case, brown),
//   - a bar that pops by 160 degrees, mirrored and with a scale per axis (light blue: the countdown rings' case).
// Replayed at t = 0.5 every one of them must be halfway between A and B, at t = 0 where A has it - but the popping
// bar, which is not interpolated (it turned by more than 90 degrees): every replay shows it where B has it - and the
// replay at t = 1 must be byte-identical to B. "--no-new-tags" (ctest sets FZGX_INTERP_NO_NEW_TAGS=1): the new tags are ignored,
// so their draws stay where B has them, while the 0.1.x tag still moves. "--opengl": the OpenGL 4.1 backend.
// "--msaa N": with edge smoothing (N samples; the replays' second EFB is multisampled too, docs/RENDERER.md "Edge
// smoothing"): the renderer must run N samples before and after the replays.
// At the end the interpolation goes off (render::set_interpolation(false), as a switch to the fixed 60 frame rate):
// the replays' second EFB must be given back (backend.h drop_replay_target; Vulkan frees its images once the GPU has
// finished the frames that used them, OpenGL at once): the GPU bytes of the resources report fall by its size.
// Exits with 77 (skipped) without the graphics API. FZGX_TEST_DUMP=<dir> writes the pictures as PNG files.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "dolphin/gx.h"
#include "render.h"

namespace render = fzgx::render;

namespace {

int failures = 0, checks = 0;
std::vector<uint8_t> g_img;
int g_w = 0, g_h = 0;
std::string g_what;
alignas(32) uint8_t g_xfb[2][640 * 480 * 2];
int g_frame = 0;
alignas(32) uint8_t g_stripes[32];  // 8x4 I8: texel columns 0..3 black, 4..7 white
GXTexObj g_tex;

constexpr float kCot = 1.7320508f;  // 1 / tan(30 degrees): 60 degrees vertical field of view
constexpr float kAspect = 4.0f / 3.0f;
constexpr float kZ = -10.0f;  // the 3D quads' depth in view space

// the screen position (native pixels) of a view-space point
float screen_x(float x, float z) { return 320.0f + 320.0f * (kCot / kAspect) * x / -z; }
float screen_y(float y, float z) { return 240.0f - 240.0f * kCot * y / -z; }

// a lens flare sprite's coordinate: halfway between the screen centre and the anchor point's
float flare(float anchor, float centre) { return centre + 0.5f * (anchor - centre); }

void dump(const char* name) {
  if (const char* dir = std::getenv("FZGX_TEST_DUMP")) {
    char path[512];
    std::snprintf(path, sizeof path, "%s/interp_%s.png", dir, name);
    render::write_png(path, g_img.data(), g_w, g_h);
  }
}

void read_back(const char* name) {
  if (!render::read_last_frame_rgba(g_img, g_w, g_h) || g_w != 640 || g_h != 480) {
    std::fprintf(stderr, "[%s] no 640x480 picture\n", name);
    failures++;
    g_w = g_h = 0;
  }
  g_what = name;
  dump(name);
}

void check(bool cond, const char* what) {
  checks++;
  if (!cond) {
    std::fprintf(stderr, "[%s] check failed: %s\n", g_what.c_str(), what);
    failures++;
  }
}

void expect(float fx, float fy, int r, int g, int b, const char* what) {
  checks++;
  const int x = (int)std::lround(fx), y = (int)std::lround(fy);
  if (x < 0 || y < 0 || x >= g_w || y >= g_h) {
    std::fprintf(stderr, "[%s] %s: (%d,%d) outside the picture\n", g_what.c_str(), what, x, y);
    failures++;
    return;
  }
  const uint8_t* p = &g_img[((size_t)y * g_w + x) * 4];
  if (std::abs(p[0] - r) > 3 || std::abs(p[1] - g) > 3 || std::abs(p[2] - b) > 3) {
    std::fprintf(stderr, "[%s] %s: pixel (%d,%d) = (%d,%d,%d), expected (%d,%d,%d)\n", g_what.c_str(), what, x, y, p[0],
                 p[1], p[2], r, g, b);
    failures++;
  }
}

void perspective() {
  const float n = 1.0f, f = 1000.0f;
  Mtx44 p = {};
  p[0][0] = kCot / kAspect;
  p[1][1] = kCot;
  p[2][2] = -n / (f - n);
  p[2][3] = -(f * n) / (f - n);
  p[3][2] = -1.0f;
  GXSetProjection(p, GX_PERSPECTIVE);
}

void ortho() {  // screen pixels, y down
  Mtx44 m = {};
  m[0][0] = 2.0f / 640.0f;
  m[0][3] = -1.0f;
  m[1][1] = -2.0f / 480.0f;
  m[1][3] = 1.0f;
  m[2][2] = -1.0f;
  m[2][3] = -1.0f;
  m[3][3] = 1.0f;
  GXSetProjection(m, GX_ORTHOGRAPHIC);
}

void load_mtx(const Mtx m) {
  GXLoadPosMtxImm(m, GX_PNMTX0);
  GXSetCurrentMtx(GX_PNMTX0);
}

void translation(Mtx m, float x, float y, float z) {
  const Mtx t = {{1, 0, 0, x}, {0, 1, 0, y}, {0, 0, 1, z}};
  std::memcpy(m, t, sizeof(Mtx));
}

void color_state() {
  GXClearVtxDesc();
  GXSetVtxDesc(GX_VA_POS, GX_DIRECT);
  GXSetVtxDesc(GX_VA_CLR0, GX_DIRECT);
  GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
  GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
  GXSetNumChans(1);
  GXSetChanCtrl(GX_COLOR0A0, GX_FALSE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHT_NULL, GX_DF_NONE, GX_AF_NONE);
  GXSetNumTexGens(0);
  GXSetNumTevStages(1);
  GXSetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR0A0);
  GXSetTevOp(GX_TEVSTAGE0, GX_PASSCLR);
}

void texture_state() {
  GXClearVtxDesc();
  GXSetVtxDesc(GX_VA_POS, GX_DIRECT);
  GXSetVtxDesc(GX_VA_TEX0, GX_DIRECT);
  GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
  GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);
  GXLoadTexObj(&g_tex, GX_TEXMAP0);
  GXSetNumChans(0);
  GXSetNumTexGens(1);
  GXSetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX0);
  GXSetNumTevStages(1);
  GXSetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
  GXSetTevOp(GX_TEVSTAGE0, GX_REPLACE);
}

// a quad centred on (x, y) with half size h, in the current matrix's space
void quad(float x, float y, float z, float h, GXColor c) {
  GXBegin(GX_QUADS, GX_VTXFMT0, 4);
  const float xs[4] = {x - h, x + h, x + h, x - h}, ys[4] = {y - h, y - h, y + h, y + h};
  for (int i = 0; i < 4; i++) {
    GXPosition3f32(xs[i], ys[i], z);
    GXColor4u8(c.r, c.g, c.b, c.a);
  }
  GXEnd();
}

// The scene of game picture k (0 = A, 1 = B), drawn the way the game draws: a camera view, tagged objects, a queue.
struct Scene {
  float red_x, yellow_x, blue_x, scroll_u, orange_x;
};
const Scene kScenes[2] = {{-5.0f, 1.0f, 1.0f, 0.0f, -4.0f}, {-1.0f, 5.0f, 5.0f, 0.25f, 4.0f}};
constexpr float kRedY = 3.0f, kYellowY = 3.0f, kBlueY = -3.0f, kAnchorDy = -1.5f, kOrangeY = -1.0f;
int g_red_key, g_blue_key, g_orange_key;  // the objects' keys (addresses that live as long as the objects)

// view 1 shows the same camera in the bottom-right quarter of the screen: native screen position of a view point
float quarter_x(float x, float z) { return 320.0f + 0.5f * screen_x(x, z); }
float quarter_y(float y, float z) { return 240.0f + 0.5f * screen_y(y, z); }
Mtx g_queued_mtx;  // the queued item: its matrix (view * world) noted when it was queued

// the turning bars (view 0): pivots in view space, bars of kBarLen along the model's x; their angles about the view axis
// in A and B. The popping bar is mirrored (x) and scaled per axis: model -> view = T(pivot) Rz(angle) diag(-sx, sy, 1).
constexpr float kBarLen = 0.8f, kBarHalf = 0.06f, kBarY = 4.5f, kTurnPivotX = -5.5f, kPopPivotX = 3.0f;
constexpr float kPopSx = 1.5f, kPopSy = 0.7f;
constexpr float kPi = 3.14159265f;
const float kTurnDeg[2] = {90.0f, 130.0f}, kPopDeg[2] = {0.0f, 160.0f};
constexpr float kArrowR = 2.5f, kArrowY = 420.0f;  // the arrow's anchor: 2.5 from the pivot along the turning bar
int g_turn_key, g_pop_key;

void turned(Mtx m, float px, float py, float deg, float sx, float sy) {
  const float c = std::cos(deg * kPi / 180.0f), s = std::sin(deg * kPi / 180.0f);
  const Mtx t = {{c * sx, -s * sy, 0, px}, {s * sx, c * sy, 0, py}, {0, 0, 1, kZ}};
  std::memcpy(m, t, sizeof(Mtx));
}

// a quad from (0, -h) to (len, h) in the current matrix's space
void bar(float len, float h, GXColor c) {
  GXBegin(GX_QUADS, GX_VTXFMT0, 4);
  const float xs[4] = {0, len, len, 0}, ys[4] = {-h, -h, h, h};
  for (int i = 0; i < 4; i++) {
    GXPosition3f32(xs[i], ys[i], 0.0f);
    GXColor4u8(c.r, c.g, c.b, c.a);
  }
  GXEnd();
}

// the arrow's x: half way from the screen centre to its anchor point's projection (y stays at kArrowY)
float arrow_x(float deg) {
  return flare(screen_x(kTurnPivotX + kArrowR * std::cos(deg * kPi / 180.0f), kZ), 320.0f);
}

void draw_picture(int k) {
  const Scene& s = kScenes[k];
  const Mtx view = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}};  // the camera stays (world = view space)
  GXSetViewport(0, 0, 640, 480, 0, 1);
  GXSetScissor(0, 0, 640, 480);
  GXSetCullMode(GX_CULL_NONE);
  GXSetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
  GXSetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
  perspective();
  GXPortInterpView(0, view);
  color_state();
  Mtx m;
  // red: an object of 0.2.0 (GXPortInterpObjectEx), with a 2D marker anchored below it (green)
  translation(m, s.red_x, kRedY, kZ);
  GXPortInterpObjectEx(0x50000u, &g_red_key, m, nullptr, 0);
  load_mtx(m);
  quad(0, 0, 0, 0.5f, GXColor{255, 0, 0, 255});
  const float ax = s.red_x, ay = kRedY + kAnchorDy;
  GXPortInterpAnchor2D(ax, ay, kZ);  // (view space)
  ortho();
  const Mtx id = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}};
  load_mtx(id);
  quad(screen_x(ax, kZ), screen_y(ay, kZ), 0.0f, 10.0f, GXColor{0, 255, 0, 255});
  GXPortInterpAnchor2DEnd();
  quad(600.0f, 50.0f, 0.0f, 10.0f, GXColor{255, 0, 255, 255});  // after the anchor ended: stays
  GXPortInterpAnchor2DEx(ax, ay, kZ, 0.5f);  // a flare sprite at centre + 0.5 (point - centre): keeps its line
  quad(flare(screen_x(ax, kZ), 320.0f), flare(screen_y(ay, kZ), 240.0f), 0.0f, 6.0f, GXColor{0, 255, 255, 255});
  GXPortInterpAnchor2DEnd();
  perspective();
  // light green: a bar turning by 40 degrees, and the arrow anchored to a point turning with it, along x only
  turned(m, kTurnPivotX, kBarY, kTurnDeg[k], 1.0f, 1.0f);
  GXPortInterpObjectEx(0x50010u, &g_turn_key, m, nullptr, 0);
  load_mtx(m);
  bar(kBarLen, kBarHalf, GXColor{128, 255, 128, 255});
  {
    const float r = kTurnDeg[k] * kPi / 180.0f;
    GXPortInterpAnchor2DExXY(kTurnPivotX + kArrowR * std::cos(r), kBarY + kArrowR * std::sin(r), kZ, 0.5f, 0.0f);
    ortho();
    load_mtx(id);
    quad(arrow_x(kTurnDeg[k]), kArrowY, 0.0f, 4.0f, GXColor{200, 100, 50, 255});
    GXPortInterpAnchor2DEnd();
    perspective();
  }
  // light blue: a mirrored, scaled bar popping by 160 degrees (not interpolated)
  turned(m, kPopPivotX, kBarY, kPopDeg[k], -kPopSx, kPopSy);
  GXPortInterpObjectEx(0x50011u, &g_pop_key, m, nullptr, 0);
  load_mtx(m);
  bar(kBarLen / kPopSx, kBarHalf / kPopSy, GXColor{128, 128, 255, 255});
  GXPortInterpObjectEnd();
  // blue: queued while its object is current, drawn later without a tag
  translation(m, s.blue_x, kBlueY, kZ);
  GXPortInterpObjectEx(0x40000u, &g_blue_key, m, nullptr, 0);
  std::memcpy(g_queued_mtx, m, sizeof(Mtx));  // (view * world, view = identity)
  GXPortInterpQueue(&g_queued_mtx);
  GXPortInterpObjectEnd();
  // yellow: an object with the 0.1.x tag
  translation(m, s.yellow_x, kYellowY, kZ);
  GXPortInterpObject(0x10000u, m);
  load_mtx(m);
  quad(0, 0, 0, 0.5f, GXColor{255, 255, 0, 255});
  GXPortInterpObjectEnd();
  // a scrolling texture (2D): u moves by 0.25 per game frame
  ortho();
  load_mtx(id);
  texture_state();
  GXPortInterpTexScroll(GX_TEXMTX0, 0.25f, 0.0f);
  const Mtx tm = {{1, 0, 0, s.scroll_u}, {0, 1, 0, 0}, {0, 0, 1, 0}};
  GXLoadTexMtxImm(tm, GX_TEXMTX0, GX_MTX2x4);
  GXBegin(GX_QUADS, GX_VTXFMT0, 4);
  const float xs[4] = {100, 300, 300, 100}, ys[4] = {300, 300, 340, 340}, ss[4] = {0, 1, 1, 0};
  for (int i = 0; i < 4; i++) {
    GXPosition3f32(xs[i], ys[i], 0.0f);
    GXTexCoord2f32(ss[i], 0.5f);
  }
  GXEnd();
  GXPortInterpTexScrollEnd();
  // the queue is drawn: the blue item with the tags of when it was queued
  perspective();
  color_state();
  GXPortInterpDequeue(&g_queued_mtx);
  load_mtx(g_queued_mtx);
  quad(0, 0, 0, 0.5f, GXColor{0, 0, 255, 255});
  GXPortInterpDequeue(nullptr);
  GXPortInterpViewEnd();
  // view 1 (split screen): the bottom-right quarter; a 2D sprite through the whole screen follows its object
  GXSetViewport(320, 240, 320, 240, 0, 1);
  GXSetScissor(320, 240, 320, 240);
  perspective();
  GXPortInterpView(1, view);
  translation(m, s.orange_x, kOrangeY, kZ);
  GXPortInterpObjectEx(0x50002u, &g_orange_key, m, nullptr, 0);
  load_mtx(m);
  quad(0, 0, 0, 0.5f, GXColor{255, 128, 0, 255});
  GXPortInterpAnchor2D(s.orange_x, kOrangeY + kAnchorDy, kZ);
  GXSetViewport(0, 0, 640, 480, 0, 1);
  GXSetScissor(0, 0, 640, 480);
  ortho();
  load_mtx(id);
  quad(quarter_x(s.orange_x, kZ), quarter_y(kOrangeY + kAnchorDy, kZ), 0.0f, 6.0f, GXColor{128, 0, 255, 255});
  GXPortInterpAnchor2DEnd();
  GXPortInterpObjectEnd();
  GXPortInterpViewEnd();
}

void game_picture(int k, const char* name) {
  draw_picture(k);
  GXCopyDisp(g_xfb[g_frame++ & 1], GX_TRUE);  // ends the picture's recording (and clears the EFB for the next one)
  GXDrawDone();
  render::present(false);
  read_back(name);
}

// a point 0.6 along a bar at `deg` (sign -1: the mirrored bar, which points along -x of its turn)
float bar_x(float pivot, float deg, float sign) { return screen_x(pivot + sign * 0.6f * std::cos(deg * kPi / 180.0f), kZ); }
float bar_y(float deg, float sign) { return screen_y(kBarY + sign * 0.6f * std::sin(deg * kPi / 180.0f), kZ); }

// the checks of a replay at t (0, 0.5) or of a game picture (t = 0: A, 1: B); `moved` = the new tags work, `replay` =
// a replay (the popping bar shows B's pose in every replay)
void check_positions(float t, bool moved, bool replay) {
  const float tn = moved ? t : 1.0f;  // where the draws of the new tags are
  const float red = kScenes[0].red_x + (kScenes[1].red_x - kScenes[0].red_x) * tn;
  const float yellow = kScenes[0].yellow_x + (kScenes[1].yellow_x - kScenes[0].yellow_x) * t;
  const float blue = kScenes[0].blue_x + (kScenes[1].blue_x - kScenes[0].blue_x) * tn;
  const float orange = kScenes[0].orange_x + (kScenes[1].orange_x - kScenes[0].orange_x) * tn;
  const float u = kScenes[1].scroll_u - (1.0f - tn) * 0.25f;
  const int bg[3] = {10, 20, 30};
  expect(screen_x(red, kZ), screen_y(kRedY, kZ), 255, 0, 0, "red object (ObjectEx)");
  expect(screen_x(red, kZ), screen_y(kRedY + kAnchorDy, kZ), 0, 255, 0, "green marker anchored to the red object");
  expect(600, 50, 255, 0, 255, "magenta 2D quad after the anchor ended");
  expect(flare(screen_x(red, kZ), 320.0f), flare(screen_y(kRedY + kAnchorDy, kZ), 240.0f), 0, 255, 255,
         "cyan flare sprite (Anchor2DEx, weight 0.5)");
  expect(screen_x(yellow, kZ), screen_y(kYellowY, kZ), 255, 255, 0, "yellow object (0.1.x tag)");
  expect(screen_x(blue, kZ), screen_y(kBlueY, kZ), 0, 0, 255, "blue queued item");
  expect(quarter_x(orange, kZ), quarter_y(kOrangeY, kZ), 255, 128, 0, "orange object of view 1 (quarter)");
  expect(quarter_x(orange, kZ), quarter_y(kOrangeY + kAnchorDy, kZ), 128, 0, 255,
         "purple 2D sprite (whole screen) anchored in view 1");
  // the turning bar and its arrow (x halfway, y fixed); the popping bar where B has it in replays
  const float turn = kTurnDeg[0] + (kTurnDeg[1] - kTurnDeg[0]) * tn;
  const float pop = replay ? kPopDeg[1] : kPopDeg[0] + (kPopDeg[1] - kPopDeg[0]) * t;
  expect(bar_x(kTurnPivotX, turn, 1.0f), bar_y(turn, 1.0f), 128, 255, 128, "light green bar turning by 40 degrees");
  expect(arrow_x(turn), kArrowY, 200, 100, 50, "brown arrow anchored along x only (Anchor2DExXY)");
  expect(bar_x(kPopPivotX, pop, -1.0f), bar_y(pop, -1.0f), 128, 128, 255, "light blue bar popping by 160 degrees");
  for (int k = 0; k < 2; k++) {
    if (std::fabs(kTurnDeg[k] - turn) > 10.0f) {
      expect(bar_x(kTurnPivotX, kTurnDeg[k], 1.0f), bar_y(kTurnDeg[k], 1.0f), bg[0], bg[1], bg[2], "no bar here");
      expect(arrow_x(kTurnDeg[k]), kArrowY, bg[0], bg[1], bg[2], "no arrow here");
    }
  }
  for (float d : {kPopDeg[0], 0.5f * (kPopDeg[0] + kPopDeg[1])}) {  // A's pose, and a sweep's
    if (std::fabs(d - pop) > 10.0f)
      expect(bar_x(kPopPivotX, d, -1.0f), bar_y(d, -1.0f), bg[0], bg[1], bg[2], "no popping bar here");
  }
  for (int k = 0; k < 2; k++) {  // where A and B have the objects, if far enough from now
    if (std::fabs(screen_x(kScenes[k].red_x, kZ) - screen_x(red, kZ)) > 40.0f) {
      expect(screen_x(kScenes[k].red_x, kZ), screen_y(kRedY, kZ), bg[0], bg[1], bg[2], "no red object here");
      expect(screen_x(kScenes[k].red_x, kZ), screen_y(kRedY + kAnchorDy, kZ), bg[0], bg[1], bg[2], "no marker here");
    }
    if (std::fabs(screen_x(kScenes[k].blue_x, kZ) - screen_x(blue, kZ)) > 40.0f)
      expect(screen_x(kScenes[k].blue_x, kZ), screen_y(kBlueY, kZ), bg[0], bg[1], bg[2], "no blue item here");
    if (std::fabs(quarter_x(kScenes[k].orange_x, kZ) - quarter_x(orange, kZ)) > 30.0f) {
      expect(quarter_x(kScenes[k].orange_x, kZ), quarter_y(kOrangeY, kZ), bg[0], bg[1], bg[2], "no orange object here");
      expect(quarter_x(kScenes[k].orange_x, kZ), quarter_y(kOrangeY + kAnchorDy, kZ), bg[0], bg[1], bg[2],
             "no purple sprite here");
    }
    if (std::fabs(screen_x(kScenes[k].yellow_x, kZ) - screen_x(yellow, kZ)) > 40.0f)
      expect(screen_x(kScenes[k].yellow_x, kZ), screen_y(kYellowY, kZ), bg[0], bg[1], bg[2], "no yellow object here");
  }
  // the stripes: texel u = s + scroll; white where frac(u) >= 0.5 (s = 0..1 over x = 100..300)
  for (int x = 104; x < 300; x += 8) {
    const float sc = (x + 0.5f - 100.0f) / 200.0f;
    const float fu = sc + u - std::floor(sc + u);
    if (std::fabs(fu - 0.5f) < 0.03f || fu < 0.03f || fu > 0.97f) continue;  // (too close to an edge)
    const int v = fu >= 0.5f ? 255 : 0;
    expect((float)x, 320.0f, v, v, v, "scrolling texture");
  }
}

}  // namespace

int main(int argc, char** argv) {
  bool opengl = false, no_new = false;
  int samples = 1;
  for (int i = 1; i < argc; i++) {
    opengl = opengl || std::strcmp(argv[i], "--opengl") == 0;
    no_new = no_new || std::strcmp(argv[i], "--no-new-tags") == 0;
    if (std::strcmp(argv[i], "--msaa") == 0 && i + 1 < argc) samples = std::atoi(argv[++i]);
  }
  if (no_new) {
    const char* e = std::getenv("FZGX_INTERP_NO_NEW_TAGS");
    if (!e || e[0] != '1') {
      std::fprintf(stderr, "--no-new-tags needs FZGX_INTERP_NO_NEW_TAGS=1\n");
      return 2;
    }
  }
  render::Config cfg;
  cfg.headless = true;
  cfg.internal_scale = 1;
  cfg.msaa_samples = samples;
  if (opengl) cfg.backend = render::BackendKind::OpenGL;
  if (!render::init(nullptr, cfg)) {
    std::printf("SKIP: no usable %s device\n", opengl ? "OpenGL 4.1" : "Vulkan");
    return 77;
  }
  // "--msaa N": the edge smoothing in use (render::edge_samples: what the renderer runs, not what was asked for)
  char what[160];
  std::snprintf(what, sizeof what, "edge smoothing: %d samples in use (asked for: %d)", render::edge_samples(),
                samples);
  check(render::edge_samples() == samples, what);
  static uint8_t fifo[64 * 1024];
  GXInit(fifo, sizeof fifo);
  for (int y = 0; y < 4; y++)
    for (int x = 0; x < 8; x++) g_stripes[y * 8 + x] = x >= 4 ? 255 : 0;
  GXInitTexObj(&g_tex, g_stripes, 8, 4, GX_TF_I8, GX_REPEAT, GX_CLAMP, GX_FALSE);
  GXInitTexObjLOD(&g_tex, GX_NEAR, GX_NEAR, 0.0f, 0.0f, 0.0f, GX_FALSE, GX_FALSE, GX_ANISO_1);
  GXSetCopyClear(GXColor{10, 20, 30, 255}, 0xFFFFFF);
  GXSetDispCopySrc(0, 0, 640, 480);
  GXSetColorUpdate(GX_TRUE);
  GXSetAlphaUpdate(GX_TRUE);

  render::set_interpolation(true);
  GXCopyDisp(g_xfb[1], GX_TRUE);  // clears the EFB (an empty picture)
  game_picture(0, "A");
  check_positions(0.0f, true, false);
  game_picture(1, "B");
  check_positions(1.0f, true, false);
  const std::vector<uint8_t> b = g_img;
  check(render::can_interpolate(), "the two pictures can be interpolated");

  const float ts[3] = {0.5f, 0.0f, 1.0f};
  const char* names[3] = {"t050", "t000", "t100"};
  for (int i = 0; i < 3; i++) {
    g_what = names[i];
    check(render::present_interpolated(ts[i]), "present_interpolated");
    read_back(names[i]);
    if (ts[i] < 1.0f) check_positions(ts[i], !no_new, true);
  }
  check(g_img == b, "the replay at t = 1 is byte-identical to the newest game picture");
  std::snprintf(what, sizeof what, "after the replays: %d samples in use (asked for: %d)", render::edge_samples(),
                samples);
  check(render::edge_samples() == samples, what);
  const render::InterpStats st = render::interp_stats();  // (a copy: the switch off below drops the recordings)

  // the switch off gives the second EFB back (its colour + depth, 8 bytes a pixel, and with edge smoothing its
  // multisampled images, 8 bytes a sample); a few game pictures after it let Vulkan free what the GPU no longer uses
  std::vector<uint8_t> efb;
  int efb_w = 0, efb_h = 0;
  render::read_efb_rgba(efb, efb_w, efb_h);
  const uint64_t alt_bytes = (uint64_t)efb_w * (uint64_t)efb_h * 8u * (samples > 1 ? (uint64_t)samples + 1u : 1u);
  const render::Resources on = render::resources();
  render::set_interpolation(false);
  for (int i = 0; i < 4; i++) {
    GXCopyDisp(g_xfb[g_frame++ & 1], GX_TRUE);
    GXDrawDone();
    render::present(false);
  }
  const render::Resources off = render::resources();
  g_what = "interpolation off";
  std::snprintf(what, sizeof what, "the second EFB (%llu bytes) is given back: GPU bytes %llu -> %llu",
                (unsigned long long)alt_bytes, (unsigned long long)on.gpu_bytes, (unsigned long long)off.gpu_bytes);
  check(efb_w > 0 && on.gpu_bytes >= off.gpu_bytes + alt_bytes, what);
  std::printf("%s\n", what);

  std::printf("%s%s: %d checks, %d failures (pictures %llu, interpolated %llu, corrected runs %llu, objects %llu)\n",
              opengl ? "OpenGL" : "Vulkan", no_new ? ", FZGX_INTERP_NO_NEW_TAGS=1" : "", checks, failures,
              (unsigned long long)st.pictures, (unsigned long long)st.presented, (unsigned long long)st.fixed_runs,
              (unsigned long long)st.object_draws);
  render::shutdown();
  return failures ? 1 : 0;
}
