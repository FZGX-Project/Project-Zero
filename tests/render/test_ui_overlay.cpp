// Tests of the renderer's UI overlay (render.h "UI overlay": the launcher and the in-game menu are Dear ImGui drawn by
// the backend's own ImGui renderer). Headless: a UI frame with solid rectangles at known places, a window with text
// (the font texture) and a line drawn with render_overlay_rgba; the rectangles' colours and places (the picture's top
// row first, as every readback) are checked. Options:
//   --opengl   the OpenGL 4.1 backend (default Vulkan; exit 77 = skipped without the API)
//   --window   (OpenGL) a hidden window instead of headless: the UI drawn over presented pictures (present with
//              set_overlay, present_paused), and a GX scene drawn after each of them must look as without the UI (the
//              UI renderer sets GL state through the backend's state cache, which must still be right afterwards)
//   --compare  the same UI frame drawn by Vulkan and by OpenGL in one process: the pictures must match (a tolerance for
//              the anti-aliased edges, see below)
//   --gl-init-failure  the OpenGL backend made to fail at each stage of its start (FZGX_GL_FAIL_AT, gl_device.cpp):
//              render::init returns false and leaves nothing behind (SDL's video subsystem stopped again), then Vulkan
//              and OpenGL both start in the same process and draw a picture (the fallback of src/app/main.cpp)
// FZGX_TEST_DUMP=<dir> writes the pictures as PNG files.
#include <SDL3/SDL.h>
#include <imgui.h>

#include <algorithm>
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

int g_checks = 0, g_failures = 0;
constexpr int kW = 640, kH = 360;

void check(bool cond, const char* what) {
  g_checks++;
  if (!cond) {
    std::fprintf(stderr, "check failed: %s\n", what);
    g_failures++;
  }
}

void dump(const char* name, const std::vector<uint8_t>& rgba, int w, int h) {
  if (const char* dir = std::getenv("FZGX_TEST_DUMP")) {
    const std::string path = std::string(dir) + "/" + name + ".png";
    render::write_png(path.c_str(), rgba.data(), w, h);
  }
}

// The colour at (x, y) of a top-row-first RGBA picture.
void expect(const std::vector<uint8_t>& img, int w, int x, int y, int r, int g, int b, const char* what) {
  g_checks++;
  const uint8_t* p = &img[((size_t)y * w + x) * 4];
  if (std::abs(p[0] - r) > 1 || std::abs(p[1] - g) > 1 || std::abs(p[2] - b) > 1) {
    std::fprintf(stderr, "%s: pixel (%d,%d) = (%d,%d,%d), expected (%d,%d,%d)\n", what, x, y, p[0], p[1], p[2], r, g,
                 b);
    g_failures++;
  }
}

// One UI frame: a red rectangle at the top left, a green one at the bottom right, a blue one in the middle, a window
// with text and a button (the font texture), a diagonal line (anti-aliased).
ImDrawData* ui_frame() {
  ImGuiIO& io = ImGui::GetIO();
  io.DisplaySize = ImVec2((float)kW, (float)kH);
  io.DeltaTime = 1.0f / 60.0f;
  render::overlay_new_frame();
  ImGui::NewFrame();
  ImGui::SetNextWindowPos(ImVec2(200, 60));
  ImGui::SetNextWindowSize(ImVec2(260, 120));
  ImGui::Begin("Overlay test", nullptr, ImGuiWindowFlags_NoSavedSettings);
  ImGui::TextUnformatted("F-Zero GX: the UI overlay");
  ImGui::Button("Restart now");
  ImGui::End();
  ImDrawList* dl = ImGui::GetForegroundDrawList();
  dl->AddRectFilled(ImVec2(10, 10), ImVec2(90, 50), IM_COL32(255, 0, 0, 255));
  dl->AddRectFilled(ImVec2(540, 300), ImVec2(630, 350), IM_COL32(0, 255, 0, 255));
  dl->AddRectFilled(ImVec2(280, 200), ImVec2(360, 240), IM_COL32(0, 0, 255, 255));
  dl->AddRectFilled(ImVec2(400, 200), ImVec2(480, 240), IM_COL32(255, 255, 255, 128));  // half transparent over black
  dl->AddLine(ImVec2(20, 340), ImVec2(200, 260), IM_COL32(255, 255, 0, 255), 3.0f);
  ImGui::Render();
  return ImGui::GetDrawData();
}

void check_ui_picture(const std::vector<uint8_t>& img, int w, int h, const char* api) {
  check(w == kW && h == kH, "the UI picture has the display size");
  if (w != kW || h != kH) return;
  std::string what = std::string(api) + ": ";
  expect(img, w, 50, 30, 255, 0, 0, (what + "red rectangle at the top left").c_str());
  expect(img, w, 585, 325, 0, 255, 0, (what + "green rectangle at the bottom right").c_str());
  expect(img, w, 320, 220, 0, 0, 255, (what + "blue rectangle in the middle").c_str());
  expect(img, w, 440, 220, 128, 128, 128, (what + "half transparent white over black").c_str());
  expect(img, w, 5, 5, 0, 0, 0, (what + "black around").c_str());
  expect(img, w, 600, 20, 0, 0, 0, (what + "black around (top right)").c_str());
  // the window's text: some pixels of the window's area differ from its background (the font texture was uploaded)
  int lit = 0;
  for (int y = 85; y < 110; y++)
    for (int x = 205; x < 450; x++) lit += img[((size_t)y * w + x) * 4] > 200;
  check(lit > 50, "the window's text is drawn (font texture)");
}

bool init_imgui() {
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.LogFilename = nullptr;
  io.Fonts->AddFontDefaultVector();
  ImGui::StyleColorsDark();
  return true;
}

// A small GX scene (a coloured quad on the clear colour), presented; returns the picture read back.
alignas(32) uint8_t g_xfb[2][640 * 480 * 2];
int g_frame = 0;

bool gx_scene(GXColor quad, std::vector<uint8_t>& img, int& w, int& h, bool with_ui) {
  GXSetCopyClear(GXColor{10, 20, 30, 255}, 0xFFFFFF);
  GXSetDispCopySrc(0, 0, 640, 480);
  GXSetDispCopyDst(640, 480);
  GXCopyDisp(g_xfb[1], GX_TRUE);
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
  GXSetCurrentMtx(GX_PNMTX0);
  GXSetViewport(0, 0, 640, 480, 0, 1);
  GXSetScissor(0, 0, 640, 480);
  GXSetCullMode(GX_CULL_NONE);
  GXSetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
  GXSetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
  GXSetColorUpdate(GX_TRUE);
  GXSetAlphaUpdate(GX_TRUE);
  GXSetNumChans(1);
  GXSetChanCtrl(GX_COLOR0A0, GX_FALSE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHT_NULL, GX_DF_NONE, GX_AF_NONE);
  GXSetNumTexGens(0);
  GXSetNumTevStages(1);
  GXSetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR0A0);
  GXSetTevOp(GX_TEVSTAGE0, GX_PASSCLR);
  GXClearVtxDesc();
  GXSetVtxDesc(GX_VA_POS, GX_DIRECT);
  GXSetVtxDesc(GX_VA_CLR0, GX_DIRECT);
  GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
  GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
  GXBegin(GX_QUADS, GX_VTXFMT0, 4);
  GXPosition3f32(100, 100, -0.5f);
  GXColor4u8(quad.r, quad.g, quad.b, 255);
  GXPosition3f32(300, 100, -0.5f);
  GXColor4u8(quad.r, quad.g, quad.b, 255);
  GXPosition3f32(300, 300, -0.5f);
  GXColor4u8(quad.r, quad.g, quad.b, 255);
  GXPosition3f32(100, 300, -0.5f);
  GXColor4u8(quad.r, quad.g, quad.b, 255);
  GXEnd();
  GXCopyDisp(g_xfb[g_frame++ & 1], GX_TRUE);
  GXDrawDone();
  if (with_ui) render::set_overlay(ui_frame());
  render::present(false);
  return render::read_last_frame_rgba(img, w, h);
}

// Draws the UI frame with the given API (headless) into `img`; false: the API is not available.
bool draw_with(bool opengl, std::vector<uint8_t>& img, int& w, int& h) {
  render::Config cfg;
  cfg.headless = true;
  cfg.internal_scale = 1;
  if (opengl) cfg.backend = render::BackendKind::OpenGL;
  if (!render::init(nullptr, cfg)) return false;
  bool ok = render::overlay_init();
  check(ok, "overlay_init");
  if (ok) {
    for (int i = 0; i < 2; i++) ok = render::render_overlay_rgba(ui_frame(), img, w, h) && ok;  // (2nd: textures ready)
    check(ok, "render_overlay_rgba");
  }
  render::overlay_shutdown();
  render::shutdown();
  return true;
}

void set_env(const char* name, const char* value) {  // value nullptr: removed
#ifdef _WIN32
  _putenv_s(name, value ? value : "");
#else
  if (value)
    setenv(name, value, 1);
  else
    unsetenv(name);
#endif
}

// Starts the renderer headless with the API, draws and presents a GX scene, checks the picture, stops the renderer.
// False: the API did not start.
bool start_and_draw(bool opengl, const char* what) {
  render::Config cfg;
  cfg.headless = true;
  cfg.internal_scale = 1;
  if (opengl) cfg.backend = render::BackendKind::OpenGL;
  if (!render::init(nullptr, cfg)) return false;
  static uint8_t fifo[64 * 1024];
  GXInit(fifo, sizeof fifo);
  std::vector<uint8_t> img;
  int w = 0, h = 0;
  const bool ok = gx_scene(GXColor{255, 128, 0, 255}, img, w, h, false);
  check(ok, (std::string(what) + ": picture read back").c_str());
  if (ok) {
    expect(img, w, 200, 200, 255, 128, 0, (std::string(what) + ": the quad").c_str());
    expect(img, w, 50, 50, 10, 20, 30, (std::string(what) + ": the clear colour").c_str());
  }
  render::shutdown();
  return true;
}

// --gl-init-failure (top of the file). Returns false when OpenGL 4.1 is not available at all (skipped).
bool gl_init_failure() {
  static const char* const kStages[] = {"context", "features", "buffers", "programs", "efb"};
  const bool video_before = SDL_WasInit(SDL_INIT_VIDEO) != 0;
  for (const char* stage : kStages) {
    set_env("FZGX_GL_FAIL_AT", stage);
    render::Config cfg;
    cfg.headless = true;
    cfg.internal_scale = 1;
    cfg.backend = render::BackendKind::OpenGL;
    const bool started = render::init(nullptr, cfg);
    set_env("FZGX_GL_FAIL_AT", nullptr);
    const std::string s = std::string("OpenGL made to fail after its ") + stage;
    check(!started, (s + ": render::init returns false").c_str());
    if (started) render::shutdown();
    check(!render::is_initialized(), (s + ": no renderer left").c_str());
    check((SDL_WasInit(SDL_INIT_VIDEO) != 0) == video_before, (s + ": SDL's video subsystem as before").c_str());
    // the fallback: the other API in the same process, then OpenGL itself again
    if (!start_and_draw(false, (s + ", then Vulkan").c_str()))
      std::printf("(no Vulkan 1.3 device: the Vulkan start after the failure is not tested)\n");
    if (!start_and_draw(true, (s + ", then OpenGL again").c_str())) return false;
  }
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  bool opengl = false, window = false, compare = false, init_failure = false;
  for (int i = 1; i < argc; i++) {
    opengl = opengl || std::strcmp(argv[i], "--opengl") == 0;
    window = window || std::strcmp(argv[i], "--window") == 0;
    compare = compare || std::strcmp(argv[i], "--compare") == 0;
    init_failure = init_failure || std::strcmp(argv[i], "--gl-init-failure") == 0;
  }
  init_imgui();
  if (init_failure) {
    if (!gl_init_failure()) {
      std::printf("SKIP: no usable OpenGL 4.1 device\n");
      ImGui::DestroyContext();
      return 77;
    }
  } else if (compare) {
    std::vector<uint8_t> vk, gl;
    int vw = 0, vh = 0, gw = 0, gh = 0;
    if (!draw_with(false, vk, vw, vh) || !draw_with(true, gl, gw, gh)) {
      std::printf("SKIP: Vulkan 1.3 and OpenGL 4.1 are both needed\n");
      ImGui::DestroyContext();
      return 77;
    }
    check_ui_picture(vk, vw, vh, "Vulkan");
    check_ui_picture(gl, gw, gh, "OpenGL");
    dump("ui_vulkan", vk, vw, vh);
    dump("ui_opengl", gl, gw, gh);
    if (vw == gw && vh == gh && !vk.empty() && vk.size() == gl.size()) {
      // ImGui draws the same triangles with the same texture: the rasterisers may still round the anti-aliasing
      // fringes and the font texture's filtering a little differently (one or two of 255 on edge pixels)
      int differ = 0, big = 0;
      for (size_t i = 0; i < vk.size(); i += 4) {
        int d = 0;
        for (int c = 0; c < 3; c++) d = std::max(d, std::abs(vk[i + c] - gl[i + c]));
        differ += d > 0;
        big += d > 8;
      }
      std::printf("Vulkan vs OpenGL: %d of %d pixels differ, %d by more than 8 of 255\n", differ, vw * vh, big);
      check(big * 1000 <= vw * vh, "Vulkan and OpenGL draw the UI alike (at most 0.1 % of the pixels by more than 8)");
    }
  } else if (!window) {
    std::vector<uint8_t> img;
    int w = 0, h = 0;
    if (!draw_with(opengl, img, w, h)) {
      std::printf("SKIP: no usable %s device\n", opengl ? "OpenGL 4.1" : "Vulkan");
      ImGui::DestroyContext();
      return 77;
    }
    check_ui_picture(img, w, h, opengl ? "OpenGL" : "Vulkan");
    dump(opengl ? "ui_opengl" : "ui_vulkan", img, w, h);
  } else {
    // a hidden window (never shown): the UI over presented pictures
    if (!SDL_Init(SDL_INIT_VIDEO)) {
      std::printf("SKIP: no video (%s)\n", SDL_GetError());
      return 77;
    }
    SDL_Window* win =
        SDL_CreateWindow("fzgx test", 800, 600, (opengl ? SDL_WINDOW_OPENGL : SDL_WINDOW_VULKAN) | SDL_WINDOW_HIDDEN);
    render::Config cfg;
    cfg.internal_scale = 1;
    cfg.vsync = false;
    if (opengl) cfg.backend = render::BackendKind::OpenGL;
    if (!win || !render::init(win, cfg)) {
      std::printf("SKIP: no usable %s device with a window\n", opengl ? "OpenGL 4.1" : "Vulkan");
      if (win) SDL_DestroyWindow(win);
      SDL_Quit();
      return 77;
    }
    static uint8_t fifo[64 * 1024];
    GXInit(fifo, sizeof fifo);
    check(render::overlay_init(), "overlay_init");
    std::vector<uint8_t> img;
    int w = 0, h = 0;
    const GXColor colours[4] = {{255, 0, 0, 255}, {0, 255, 0, 255}, {0, 0, 255, 255}, {255, 255, 0, 255}};
    for (int i = 0; i < 8; i++) {
      // every other picture with the UI over it in the window; the next picture must not notice
      const GXColor c = colours[i & 3];
      const bool ok = gx_scene(c, img, w, h, (i & 1) == 0);
      check(ok, "picture read back");
      if (!ok) continue;
      dump(("window_" + std::to_string(i)).c_str(), img, w, h);
      expect(img, w, 200, 200, c.r, c.g, c.b, "the quad after a present with the UI");
      expect(img, w, 50, 50, 10, 20, 30, "the clear colour after a present with the UI");
      expect(img, w, 400, 400, 10, 20, 30, "the clear colour (outside the quad)");
      if (i == 3) {  // the in-game menu: the last picture again with the UI, several times
        for (int k = 0; k < 3; k++) {
          render::set_overlay(ui_frame());
          render::present_paused();
        }
      }
    }
    std::vector<uint8_t> ui;
    check(render::render_overlay_rgba(ui_frame(), ui, w, h), "render_overlay_rgba with a window");
    if (!ui.empty()) check_ui_picture(ui, w, h, opengl ? "OpenGL (window)" : "Vulkan (window)");
    render::overlay_shutdown();
    render::shutdown();
    SDL_DestroyWindow(win);
    SDL_Quit();
  }
  ImGui::DestroyContext();
  std::printf("%d checks, %d failures\n", g_checks, g_failures);
  return g_failures ? 1 : 0;
}
