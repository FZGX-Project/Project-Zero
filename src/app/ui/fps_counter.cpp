// The frame-rate counter (fps_counter.h, docs/SETTINGS.md "The frame-rate counter").
#include "fps_counter.h"

#include <imgui.h>

#include <algorithm>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#include "card/storage.h"
#include "frame_pacer.h"
#include "port.h"
#include "problem_report.h"
#include "render.h"
#include "ui.h"

namespace fzgx::app::ui {

namespace {

namespace storage = fzgx::port::storage;
using Clock = std::chrono::steady_clock;
constexpr double kAverageSeconds = 0.5;  // the numbers change about twice a second
constexpr const char* kCornerNames[] = {"top-left", "top-right", "bottom-left", "bottom-right"};
constexpr const char* kDot = " \xC2\xB7 ";  // " · " between the details (UTF-8 middle dot)

struct Numbers {
  bool valid = false;
  double fps = 0.0;   // presents to the window a second
  double game = 0.0;  // game frames a second
  double ms = 0.0;    // work per game frame
};

struct State {
  bool ready = false;  // fps_counter_setup ran
  SDL_Window* window = nullptr;
  bool allowed = false;
  bool test = false;  // FZGX_FPS_TEST=1
  bool on = false;
  int detail = settings::kFpsDetails;
  int corner = settings::kTopRight;
  int key = SDL_SCANCODE_F10;
  bool hooked = false;  // the pacer calls present_hook
  bool failed = false;  // the UI could not start: the counter stays off for this run
  bool paused = false;  // the in-game menu is open
  // the averages, taken at game frames
  bool started = false;
  Clock::time_point start;
  uint64_t idle_start = 0;
  uint64_t presents = 0, frames = 0;
  Numbers shown;
  // the overlay frame handed to the renderer at each present
  bool dirty = true;
  ImDrawData* draw_data = nullptr;
  ImGuiContext* context = nullptr;
  int frame_count = -1;  // ImGui's frame count of draw_data (another UI frame since then: it is gone)
  int pw = 0, ph = 0;    // the window's size in pixels it was made for
  // the problem report's square (render::set_indicator) when draw_data was made: shown, the picture's aspect then
  bool indicator = false;
  float aspect = 0.0f;
  bool stretch = false;  // the picture fills the window (settings "picture shape"), as the renderer presents it
  // the last drawing (fps-check): the counter's box, the problem report's square if it showed
  float box[4] = {};
  bool square_shown = false;
  float square[4] = {};
  std::string lines[2];
};
State g;

std::mutex g_report_mu;
std::string g_report = "frame-rate counter: off";  // fps_counter_report_line

const char* corner_name(int c) { return kCornerNames[std::clamp(c, 0, 3)]; }

// "3x"; "3x (4x wide)" when the ultrawide option gives the EFB more horizontal pixels.
std::string scale_text() {
  auto one = [](int x100) {
    char b[32];
    if (x100 % 100 == 0)
      std::snprintf(b, sizeof b, "%dx", x100 / 100);
    else
      std::snprintf(b, sizeof b, "%.1fx", (double)x100 / 100.0);
    return std::string(b);
  };
  const int y = render::internal_scale_y_x100(), x = render::internal_scale_x100();
  return x == y ? one(y) : one(y) + " (" + one(x) + " wide)";
}

// The anti-aliasing the GPU runs (docs/SETTINGS.md "Anti-aliasing"): "MSAA 4x" / "SSAA 4x" (edge smoothing: the samples
// in use, fewer than chosen when the GPU offers fewer), "FXAA" / "SMAA" (post-process smoothing, unless the GPU cannot
// run the mode chosen), "MSAA 4x+FXAA" with both; empty when both are off.
std::string smoothing_text() {
  std::string t;
  if (const int n = render::edge_samples(); n > 1)
    t = std::string(render::edge_sample_shading() ? "SSAA " : "MSAA ") + std::to_string(n) + "x";
  if (const render::PostAA p = render::post_smoothing_in_use(); p != render::PostAA::Off)
    t += std::string(t.empty() ? "" : "+") + (p == render::PostAA::FXAA ? "FXAA" : "SMAA");
  return t;
}

// The texture options the GPU runs when they are not as the game asks (0.4.0; docs/SETTINGS.md "Graphics"): "AF 16x"
// (anisotropic filtering forced, as limited by the graphics card; nothing without any on the card), "nearest" /
// "bilinear" (the texture filter), "AF 16x · nearest" with both; empty with the defaults.
std::string texture_text() {
  std::string t;
  if (const int n = render::anisotropy_in_use(); n > 0) t = "AF " + std::to_string(n) + "x";
  const render::TexFilter f = render::texture_options().filter;
  if (f != render::TexFilter::Game)
    t += std::string(t.empty() ? "" : kDot) + (f == render::TexFilter::Nearest ? "nearest" : "bilinear");
  return t;
}

// The counter's two lines: "144 fps" and (detail "details") "game 60 · 2.7 ms · 3x · Vulkan" (with anti-aliasing:
// "game 60 · 2.7 ms · 3x · MSAA 4x · Vulkan"; with texture options: "... · 3x · AF 16x · nearest · Vulkan");
// while the game is paused
// the second line says "paused" instead of the game's frames (with the detail "fps": "paused" alone).
void make_lines(bool paused, std::string& l1, std::string& l2) {
  const Numbers& n = g.shown;
  char b[64];
  if (n.valid)
    std::snprintf(b, sizeof b, "%.0f fps", n.fps);
  else
    std::snprintf(b, sizeof b, "-- fps");
  l1 = b;
  l2.clear();
  if (g.detail == settings::kFpsDetails) {
    char game[32], ms[32];
    if (n.valid) {
      std::snprintf(game, sizeof game, "game %.0f", n.game);
      std::snprintf(ms, sizeof ms, "%.1f ms", n.ms);
    } else {
      std::snprintf(game, sizeof game, "game --");
      std::snprintf(ms, sizeof ms, "-- ms");
    }
    const std::string aa = smoothing_text(), tex = texture_text();
    l2 = std::string(paused ? "paused" : game) + kDot + ms + kDot + scale_text() + (aa.empty() ? "" : kDot + aa) +
         (tex.empty() ? "" : kDot + tex) + kDot + render::backend_name();
  } else if (paused) {
    l2 = "paused";
  }
}

void update_report() {
  char b[512];
  if (!g.hooked) {
    std::snprintf(b, sizeof b, "frame-rate counter: off");
  } else if (!g.shown.valid) {
    std::snprintf(b, sizeof b, "frame-rate counter: on (%s, %s), no numbers yet", corner_name(g.corner),
                  g.detail == settings::kFpsDetails ? "details" : "fps only");
  } else {
    std::snprintf(b, sizeof b,
                  "frame-rate counter: %.1f pictures a second, %.2f game frames a second, %.2f ms of work a game "
                  "frame, internal resolution %s%s%s, %s (shown %s, %s)",
                  g.shown.fps, g.shown.game, g.shown.ms, scale_text().c_str(), smoothing_text().empty() ? "" : ", ",
                  smoothing_text().c_str(), render::backend_name(),
                  corner_name(g.corner), g.detail == settings::kFpsDetails ? "details" : "fps only");
  }
  std::lock_guard<std::mutex> lock(g_report_mu);
  g_report = b;
}

// The counter's size: 1 up to a 900-pixel-high window (17 / 12 pixel text), then growing with the window's height
// (1440 pixels: 1.625), or the display's scale when that is more (high-DPI, as the UI's pages); in steps of 1/8, so a
// window being resized makes few font sizes.
float counter_scale(float h) {
  float ds = g.window ? SDL_GetWindowDisplayScale(g.window) : 1.0f;
#ifdef __APPLE__
  if (g.window) ds /= SDL_GetWindowPixelDensity(g.window);  // (h is in points)
#endif
  if (!(ds > 0.0f)) ds = 1.0f;
  const float s = std::max(h / 900.0f, ds);
  return std::clamp(std::round(s * 8.0f) / 8.0f, 1.0f, 4.0f);
}

// The problem report's square as the renderers draw it (render::set_indicator; vk_device.cpp / gl_present.cpp
// present_to_window): in the top right corner of the picture (fitted into the window at its aspect with black bars,
// or filling it), s = max(8, picture height / 24) pixels wide and high, s pixels from the picture's top and right
// edges; none in a picture under 64 pixels. In display units (the UI's coordinates) of a w x h window.
bool indicator_rect(float w, float h, float r[4]) {
  const ImVec2 fs = ImGui::GetIO().DisplayFramebufferScale;
  const float fx = fs.x > 0.0f ? fs.x : 1.0f, fy = fs.y > 0.0f ? fs.y : 1.0f;
  const int ww = (int)std::lround(w * fx), wh = (int)std::lround(h * fy);
  if (ww <= 0 || wh <= 0) return false;
  int dw = ww, dh = wh;
  const float aspect = g.aspect > 0.0f ? g.aspect : 4.0f / 3.0f;
  if (!g.stretch) {
    if ((float)dw / (float)dh > aspect)
      dw = (int)((float)dh * aspect + 0.5f);
    else
      dh = (int)((float)dw / aspect + 0.5f);
  }
  if (dw < 64 || dh < 64) return false;
  const int dx = (ww - dw) / 2, dy = (wh - dh) / 2, sz = std::max(8, dh / 24);
  r[0] = (float)(dx + dw - 2 * sz) / fx, r[1] = (float)(dy + sz) / fy;
  r[2] = (float)(dx + dw - sz) / fx, r[3] = (float)(dy + 2 * sz) / fy;
  return true;
}

// Whether the problem report's square shows now (and the picture's aspect): a change makes the counter's frame again.
void poll_indicator() {
  const bool on = diag::report::indicator() != 0;
  const float aspect = on ? render::last_frame_aspect() : 0.0f;
  if (on != g.indicator || aspect != g.aspect) {
    g.indicator = on;
    g.aspect = aspect;
    g.dirty = true;
  }
}

// Draws the counter into the foreground of the UI frame being made (a window of w x h display units): a translucent
// dark box in the chosen corner of the window with the big number and the small line of details.
void draw(float w, float h, bool paused) {
  ImGuiIO& io = ImGui::GetIO();
  ImFont* font = io.Fonts->Fonts.empty() ? nullptr : io.Fonts->Fonts[0];
  if (!font || w <= 0.0f || h <= 0.0f) return;
  std::string l1, l2;
  make_lines(paused, l1, l2);
  const float s = counter_scale(h);
  const float big = std::round(17.0f * s), small = std::round(12.0f * s);
  ImDrawList* dl = ImGui::GetForegroundDrawList();
  // every glyph the counter can show, at both sizes, outside the window (no vertices: the text is clipped): they are
  // made in the first frame of a size, one texture upload instead of one for each digit that appears later
  static const char kGlyphs[] = "0123456789.-( )fpsgamewidxuVulkanOpenGLMSAFX+\xC2\xB7";
  dl->AddText(font, big, ImVec2(-100000.0f, 0.0f), IM_COL32_WHITE, kGlyphs);
  dl->AddText(font, small, ImVec2(-100000.0f, 0.0f), IM_COL32_WHITE, kGlyphs);
  const ImVec2 t1 = font->CalcTextSizeA(big, FLT_MAX, 0.0f, l1.c_str());
  const ImVec2 t2 = l2.empty() ? ImVec2(0.0f, 0.0f) : font->CalcTextSizeA(small, FLT_MAX, 0.0f, l2.c_str());
  const float pad_x = std::round(7.0f * s), pad_y = std::round(4.0f * s), gap = std::round(1.0f * s);
  const float margin = std::round(8.0f * s);
  const float bw = std::ceil(std::max(t1.x, t2.x)) + 2.0f * pad_x;
  const float bh = std::ceil(t1.y + (l2.empty() ? 0.0f : gap + t2.y)) + 2.0f * pad_y;
  const bool right = g.corner == settings::kTopRight || g.corner == settings::kBottomRight;
  const bool bottom = g.corner == settings::kBottomLeft || g.corner == settings::kBottomRight;
  const float x0 = std::max(0.0f, right ? std::floor(w - margin - bw) : margin);
  float y0 = std::max(0.0f, bottom ? std::floor(h - margin - bh) : margin);
  // the problem report's square (a few seconds after F12, in the picture's top right corner) where the box would be:
  // the box moves below it (above it in a bottom corner) while it shows
  float sq[4];
  const float room = std::round(4.0f * s);  // (closer than this counts as in the way)
  g.square_shown = g.indicator && indicator_rect(w, h, sq);
  if (g.square_shown) std::copy(sq, sq + 4, g.square);
  if (g.square_shown && x0 < sq[2] + room && x0 + bw > sq[0] - room && y0 < sq[3] + room && y0 + bh > sq[1] - room)
    y0 = std::max(0.0f, bottom ? std::floor(sq[1] - margin - bh) : std::ceil(sq[3] + margin));
  dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + bw, y0 + bh), IM_COL32(8, 10, 18, 160), std::round(4.0f * s));
  // right corners: the lines end at the box's right edge (the numbers grow towards the middle of the window)
  auto line_x = [&](float tw) { return right ? std::round(x0 + bw - pad_x - tw) : x0 + pad_x; };
  float y = y0 + pad_y;
  dl->AddText(font, big, ImVec2(line_x(t1.x), y), IM_COL32(255, 255, 255, 255), l1.c_str());
  if (!l2.empty()) {
    y += std::round(t1.y + gap);
    dl->AddText(font, small, ImVec2(line_x(t2.x), y), IM_COL32(200, 208, 224, 255), l2.c_str());
  }
  g.box[0] = x0, g.box[1] = y0, g.box[2] = x0 + bw, g.box[3] = y0 + bh;
  g.lines[0] = l1, g.lines[1] = l2;
}

// The draw data of the last overlay frame is still there and fits the window.
bool current(int pw, int ph) {
  ImGuiContext* ctx = ImGui::GetCurrentContext();
  return !g.dirty && g.draw_data && ctx && ctx == g.context && ImGui::GetFrameCount() == g.frame_count && pw == g.pw &&
         ph == g.ph;
}

// A new overlay frame with the counter alone.
bool build(int pw, int ph) {
  g.draw_data = nullptr;
  if (!ImGui::GetCurrentContext() || !ui::begin_overlay_frame(g.window)) return false;
  const ImGuiIO& io = ImGui::GetIO();
  draw(io.DisplaySize.x, io.DisplaySize.y, g.paused);
  ImDrawData* dd = ui::end_overlay_frame();
  if (!dd || !dd->Valid) return false;
  g.draw_data = dd;
  g.context = ImGui::GetCurrentContext();
  g.frame_count = ImGui::GetFrameCount();
  g.pw = pw, g.ph = ph;
  g.dirty = false;
  return true;
}

// At a game frame: counts it; about every half second the averages since the last ones.
void game_frame() {
  const Clock::time_point now = Clock::now();
  if (!g.started) {  // (just switched on, or the game resumed): the averages start at this game frame
    g.started = true;
    g.start = now;
    g.idle_start = port::idle_ns();
    g.presents = 0;
    g.frames = 0;
    return;
  }
  g.frames++;
  const double dt = std::chrono::duration<double>(now - g.start).count();
  if (dt < kAverageSeconds) return;
  const uint64_t idle = port::idle_ns();
  Numbers n;
  n.valid = true;
  n.fps = (double)g.presents / dt;
  n.game = (double)g.frames / dt;
  n.ms = std::max(0.0, dt * 1000.0 - (double)(idle - g.idle_start) * 1e-6) / (double)g.frames;
  g.shown = n;
  g.dirty = true;
  g.start = now;
  g.idle_start = idle;
  g.presents = 0;
  g.frames = 0;
  update_report();
}

// The frame pacer's present hook (frame_pacer.h set_present_hook): before every present to the window the counter's
// overlay goes to the renderer (render::set_overlay: drawn once, by that present).
void present_hook(bool is_game_frame, bool window) {
  if (is_game_frame) game_frame();
  if (!window) return;
  g.presents++;
  int pw = 0, ph = 0;
  SDL_GetWindowSizeInPixels(g.window, &pw, &ph);
  if (pw <= 0 || ph <= 0) return;  // minimised: nothing is shown
  poll_indicator();
  if (!current(pw, ph) && !build(pw, ph)) return;
  render::set_overlay(g.draw_data);
}

bool ensure_ui() {
  if (ui::initialized()) return true;
  if (g.failed) return false;
  if (!ui::init(g.window)) {
    g.failed = true;
    port::log("frame-rate counter: the UI could not start; the counter stays off\n");
    return false;
  }
  return true;
}

// The pacer's hook while the counter is on in a run that may show it (the ImGui context is made the first time).
void update_hook() {
  const bool want = g.ready && g.allowed && g.on && !g.failed && ensure_ui();
  if (want != g.hooked) {
    pacer::set_present_hook(want ? &present_hook : nullptr);
    g.hooked = want;
    g.started = false;
    g.shown = Numbers{};
    g.draw_data = nullptr;
  }
  g.dirty = true;
  update_report();
}

void log_state() {
  if (g.hooked)
    port::log("frame-rate counter: on (%s, %s)\n", corner_name(g.corner),
              g.detail == settings::kFpsDetails ? "details" : "fps only");
  else
    port::log("frame-rate counter: off\n");
}

void take(const settings::Settings& s) {
  g.on = s.fps_counter;
  g.detail = s.fps_counter_detail == settings::kFpsOnly ? settings::kFpsOnly : settings::kFpsDetails;
  g.corner = std::clamp(s.fps_counter_corner, 0, 3);
  g.key = s.key_fps_counter;
  g.stretch = s.stretch;
}

}  // namespace

void fps_counter_setup(SDL_Window* window, bool allowed, const settings::Settings& s) {
  const char* t = std::getenv("FZGX_FPS_TEST");
  g.test = t && *t && *t != '0';
  g.window = window;
  g.allowed = window != nullptr && allowed;
  take(s);
  g.ready = true;
  update_hook();
  if (g.hooked) log_state();
}

void fps_counter_apply(const settings::Settings& s) {
  const bool was_hooked = g.hooked;
  const int detail = g.detail, corner = g.corner;
  take(s);
  if (!g.ready) return;
  update_hook();
  if (g.hooked != was_hooked || (g.hooked && (g.detail != detail || g.corner != corner))) log_state();
}

bool fps_counter_allowed() { return g.allowed; }

bool fps_counter_test_mode() {
  if (g.ready) return g.test;
  const char* t = std::getenv("FZGX_FPS_TEST");
  return t && *t && *t != '0';
}

void fps_counter_pause(bool paused) {
  g.paused = paused;
  g.dirty = true;
  if (!paused) g.started = false;  // the next average starts at the next game frame (the paused time is left out)
}

void fps_counter_draw_paused() {
  if (!g.hooked || !ImGui::GetCurrentContext()) return;
  const ImGuiIO& io = ImGui::GetIO();
  poll_indicator();
  draw(io.DisplaySize.x, io.DisplaySize.y, true);
}

std::string fps_counter_report_line() {
  std::lock_guard<std::mutex> lock(g_report_mu);
  return g_report;
}

void fps_counter_inject_key() {
  const int sc = g.key;
  const std::string name = settings::key_name(sc);
  if (sc <= 0 || !g.window) {
    std::printf("fps counter: no key to press (key %s)\n", name.c_str());
    std::fflush(stdout);
    return;
  }
#ifdef _WIN32
  // as Windows delivers the key: F10 (the key that would open a window's menu bar) as WM_SYSKEYDOWN / WM_SYSKEYUP
  HWND hwnd =
      (HWND)SDL_GetPointerProperty(SDL_GetWindowProperties(g.window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
  if (hwnd && sc >= SDL_SCANCODE_F1 && sc <= SDL_SCANCODE_F12) {
    static const UINT kScan[12] = {0x3B, 0x3C, 0x3D, 0x3E, 0x3F, 0x40, 0x41, 0x42, 0x43, 0x44, 0x57, 0x58};
    const int i = sc - SDL_SCANCODE_F1;
    const UINT vk = VK_F1 + (UINT)i;
    const bool sys = vk == VK_F10;
    const LPARAM down = (LPARAM)1 | ((LPARAM)kScan[i] << 16);
    const LPARAM up = down | ((LPARAM)1 << 30) | ((LPARAM)1 << 31);
    PostMessageW(hwnd, sys ? WM_SYSKEYDOWN : WM_KEYDOWN, vk, down);
    PostMessageW(hwnd, sys ? WM_SYSKEYUP : WM_KEYUP, vk, up);
    std::printf("fps counter: key %s posted to the window (%s)\n", name.c_str(), sys ? "WM_SYSKEYDOWN" : "WM_KEYDOWN");
    std::fflush(stdout);
    return;
  }
#endif
  SDL_Event e{};
  e.type = SDL_EVENT_KEY_DOWN;
  e.key.windowID = SDL_GetWindowID(g.window);
  e.key.scancode = (SDL_Scancode)sc;
  e.key.key = SDL_GetKeyFromScancode((SDL_Scancode)sc, SDL_KMOD_NONE, false);
  e.key.down = true;
  SDL_PushEvent(&e);
  e.type = SDL_EVENT_KEY_UP;
  e.key.down = false;
  SDL_PushEvent(&e);
  std::printf("fps counter: key %s pushed as SDL key events\n", name.c_str());
  std::fflush(stdout);
}

void fps_counter_check(const std::string& label, const std::string& dir) {
  int pw = 0, ph = 0;
  if (g.window) SDL_GetWindowSizeInPixels(g.window, &pw, &ph);
  if (!g.hooked || pw <= 0 || ph <= 0 || (!current(pw, ph) && !build(pw, ph))) {
    std::printf("fps counter: check %s: hidden\n", label.c_str());
    std::fflush(stdout);
    return;
  }
  std::vector<uint8_t> rgba;
  int w = 0, h = 0;
  if (!render::render_overlay_rgba(g.draw_data, rgba, w, h) || w <= 0 || h <= 0) {
    std::printf("fps counter: check %s: FAILED: the overlay could not be drawn\n", label.c_str());
    std::fflush(stdout);
    return;
  }
  // the text's pixels: brighter than the translucent box over the black picture
  int x0 = w, y0 = h, x1 = -1, y1 = -1;
  for (int y = 0; y < h; y++) {
    const uint8_t* p = &rgba[(size_t)y * w * 4];
    for (int x = 0; x < w; x++, p += 4) {
      if (std::max({p[0], p[1], p[2]}) <= 96) continue;
      x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x), y1 = std::max(y1, y);
    }
  }
  if (!dir.empty()) {
    const std::string path =
        storage::to_utf8(storage::from_utf8(dir) / storage::from_utf8("fps_counter_" + label + ".png"));
    if (!render::write_png(path, rgba.data(), w, h))
      std::fprintf(stderr, "fps counter: cannot write %s\n", path.c_str());
  }
  if (x1 < 0) {
    std::printf("fps counter: check %s: FAILED: no text in the overlay (window %dx%d)\n", label.c_str(), w, h);
    std::fflush(stdout);
    return;
  }
  const bool right = (x0 + x1) / 2 >= w / 2, bottom = (y0 + y1) / 2 >= h / 2;
  const char* where = bottom ? (right ? "bottom-right" : "bottom-left") : (right ? "top-right" : "top-left");
  char square[96] = "";  // the problem report's square, while it shows
  if (g.square_shown)
    std::snprintf(square, sizeof square, "; the problem report's square %.0f,%.0f - %.0f,%.0f", g.square[0],
                  g.square[1], g.square[2], g.square[3]);
  std::printf(
      "fps counter: check %s: shown in the %s corner of the window %dx%d (box %.0f,%.0f - %.0f,%.0f; text pixels "
      "%d,%d - %d,%d%s): \"%s\" | \"%s\"\n",
      label.c_str(), where, w, h, g.box[0], g.box[1], g.box[2], g.box[3], x0, y0, x1, y1, square, g.lines[0].c_str(),
      g.lines[1].c_str());
  std::fflush(stdout);
}

}  // namespace fzgx::app::ui
