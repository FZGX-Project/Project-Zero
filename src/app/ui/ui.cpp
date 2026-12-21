// The UI host: Dear ImGui's context, style, scale and input (ui.h).
#include "ui.h"

#include <imgui.h>
#include <imgui_impl_sdl3.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

#include "pad/host_gamepads.h"
#include "render.h"

namespace fzgx::app::ui {

namespace {

SDL_Window* g_window = nullptr;
bool g_init = false;
bool g_platform = false;  // imgui_impl_sdl3 runs (a window)
int g_headless_w = 1280, g_headless_h = 720;
float g_scale = 0.0f;  // applied to the style (0: not yet)
ImGuiStyle g_base_style;

struct Rect {
  float x0, y0, x1, y1;
};
std::unordered_map<std::string, Rect> g_tags, g_tags_last;

// The look: dark blue panels, orange accents (F-Zero GX's menus), rounded corners.
void make_style(ImGuiStyle& s) {
  ImGui::StyleColorsDark(&s);
  s.WindowRounding = 6.0f;
  s.ChildRounding = 6.0f;
  s.FrameRounding = 5.0f;
  s.GrabRounding = 5.0f;
  s.PopupRounding = 5.0f;
  s.TabRounding = 5.0f;
  s.ScrollbarRounding = 6.0f;
  s.WindowPadding = ImVec2(14, 12);
  s.FramePadding = ImVec2(10, 6);
  s.ItemSpacing = ImVec2(10, 8);
  s.ItemInnerSpacing = ImVec2(8, 6);
  s.ScrollbarSize = 16.0f;
  s.WindowBorderSize = 0.0f;
  s.FrameBorderSize = 0.0f;
  s.FontSizeBase = 18.0f;
  ImVec4* c = s.Colors;
  const ImVec4 accent(1.00f, 0.55f, 0.12f, 1.00f);
  const ImVec4 accent_dim(0.85f, 0.42f, 0.06f, 1.00f);
  c[ImGuiCol_Text] = ImVec4(0.93f, 0.95f, 1.00f, 1.00f);
  c[ImGuiCol_TextDisabled] = ImVec4(0.50f, 0.54f, 0.62f, 1.00f);
  c[ImGuiCol_WindowBg] = ImVec4(0.055f, 0.071f, 0.125f, 0.97f);
  c[ImGuiCol_ChildBg] = ImVec4(0.075f, 0.098f, 0.165f, 1.00f);
  c[ImGuiCol_PopupBg] = ImVec4(0.075f, 0.098f, 0.165f, 0.98f);
  c[ImGuiCol_Border] = ImVec4(0.20f, 0.26f, 0.40f, 0.60f);
  c[ImGuiCol_FrameBg] = ImVec4(0.13f, 0.17f, 0.27f, 1.00f);
  c[ImGuiCol_FrameBgHovered] = ImVec4(0.18f, 0.24f, 0.38f, 1.00f);
  c[ImGuiCol_FrameBgActive] = ImVec4(0.22f, 0.29f, 0.45f, 1.00f);
  c[ImGuiCol_TitleBg] = c[ImGuiCol_WindowBg];
  c[ImGuiCol_TitleBgActive] = c[ImGuiCol_WindowBg];
  c[ImGuiCol_CheckMark] = accent;
  c[ImGuiCol_SliderGrab] = accent_dim;
  c[ImGuiCol_SliderGrabActive] = accent;
  c[ImGuiCol_Button] = ImVec4(0.16f, 0.22f, 0.36f, 1.00f);
  c[ImGuiCol_ButtonHovered] = ImVec4(0.24f, 0.32f, 0.50f, 1.00f);
  c[ImGuiCol_ButtonActive] = accent_dim;
  c[ImGuiCol_Header] = ImVec4(0.18f, 0.25f, 0.40f, 1.00f);
  c[ImGuiCol_HeaderHovered] = ImVec4(0.25f, 0.33f, 0.52f, 1.00f);
  c[ImGuiCol_HeaderActive] = accent_dim;
  c[ImGuiCol_Separator] = ImVec4(0.20f, 0.26f, 0.40f, 1.00f);
  c[ImGuiCol_Tab] = ImVec4(0.13f, 0.17f, 0.27f, 1.00f);
  c[ImGuiCol_TabHovered] = ImVec4(0.25f, 0.33f, 0.52f, 1.00f);
  c[ImGuiCol_TabSelected] = ImVec4(0.22f, 0.30f, 0.48f, 1.00f);
  c[ImGuiCol_TabSelectedOverline] = accent;
  c[ImGuiCol_PlotHistogram] = accent;
  c[ImGuiCol_NavCursor] = accent;
  c[ImGuiCol_TableHeaderBg] = ImVec4(0.11f, 0.15f, 0.24f, 1.00f);
  c[ImGuiCol_TableRowBgAlt] = ImVec4(1.00f, 1.00f, 1.00f, 0.03f);
}

// The scale: a 720-pixel-high window is 1; the display's own scale (high-DPI) when that is more; but never so large
// that the UI's 900x560 design does not fit into the window.
float compute_scale(float w, float h, float display_scale) {
  float s = std::max(h / 720.0f, display_scale);
  s = std::min({s, w / 900.0f, h / 560.0f});
  return std::clamp(std::round(s * 8.0f) / 8.0f, 0.6f, 4.0f);
}

void apply_scale(float s) {
  if (s == g_scale) return;
  g_scale = s;
  ImGuiStyle& style = ImGui::GetStyle();
  style = g_base_style;
  style.ScaleAllSizes(s);
  style.FontScaleDpi = s;
}

ImGuiKey to_imgui_key(SDL_Scancode k) {
  switch (k) {
    case SDL_SCANCODE_TAB:
      return ImGuiKey_Tab;
    case SDL_SCANCODE_LEFT:
      return ImGuiKey_LeftArrow;
    case SDL_SCANCODE_RIGHT:
      return ImGuiKey_RightArrow;
    case SDL_SCANCODE_UP:
      return ImGuiKey_UpArrow;
    case SDL_SCANCODE_DOWN:
      return ImGuiKey_DownArrow;
    case SDL_SCANCODE_RETURN:
      return ImGuiKey_Enter;
    case SDL_SCANCODE_ESCAPE:
      return ImGuiKey_Escape;
    case SDL_SCANCODE_SPACE:
      return ImGuiKey_Space;
    case SDL_SCANCODE_BACKSPACE:
      return ImGuiKey_Backspace;
    case SDL_SCANCODE_DELETE:
      return ImGuiKey_Delete;
    case SDL_SCANCODE_HOME:
      return ImGuiKey_Home;
    case SDL_SCANCODE_END:
      return ImGuiKey_End;
    case SDL_SCANCODE_PAGEUP:
      return ImGuiKey_PageUp;
    case SDL_SCANCODE_PAGEDOWN:
      return ImGuiKey_PageDown;
    case SDL_SCANCODE_LSHIFT:
      return ImGuiKey_LeftShift;
    case SDL_SCANCODE_LCTRL:
      return ImGuiKey_LeftCtrl;
    default:
      if (k >= SDL_SCANCODE_A && k <= SDL_SCANCODE_Z) return (ImGuiKey)(ImGuiKey_A + (k - SDL_SCANCODE_A));
      if (k >= SDL_SCANCODE_F1 && k <= SDL_SCANCODE_F12) return (ImGuiKey)(ImGuiKey_F1 + (k - SDL_SCANCODE_F1));
      return ImGuiKey_None;
  }
}

// The UI's gamepad navigation from the input thread's snapshot (pad/host_gamepads.h): ImGui's SDL3 backend runs in its
// manual mode with no gamepads (init), so it makes no SDL gamepad call on this thread - those wait for SDL's joystick
// lock, which a slow device detection on the input thread holds (the launcher and the in-game menu froze meanwhile).
// The same keys and values as the backend's own reading, of every connected gamepad merged as the backend's "all
// gamepads" mode does (ImGui_ImplSDL3_GamepadMode_AutoAll: a button is down when it is down on any of them, an analog
// value is the largest of theirs), so every player can move in the launcher and the in-game menu (player 2 opens the
// menu with Back + Start on their gamepad and moves in it with the same one).
void feed_gamepad(ImGuiIO& io) {
  namespace host = fzgx::port::pad::host;
  const std::vector<host::Gamepad>& pads = host::refresh();
  std::vector<fzgx::port::pad::GamepadState> states;
  for (const host::Gamepad& g : pads) {
    fzgx::port::pad::GamepadState st;
    if (host::state(g.id, st)) states.push_back(st);
  }
  if (states.empty()) return;  // (the backend has cleared ImGuiBackendFlags_HasGamepad)
  io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
  auto button = [&](ImGuiKey key, SDL_GamepadButton b) {
    bool down = false;
    for (const auto& st : states) down |= st.button[b];
    io.AddKeyEvent(key, down);
  };
  // (raw SDL values again: from v0 to v1 is 0..1, pressed above 0.1)
  auto analog = [&](ImGuiKey key, SDL_GamepadAxis a, float v0, float v1) {
    float v = 0.0f;
    for (const auto& st : states) v = std::max(v, std::clamp((st.axis[a] * 32767.0f - v0) / (v1 - v0), 0.0f, 1.0f));
    io.AddKeyAnalogEvent(key, v > 0.1f, v);
  };
  constexpr float kDead = 8000.0f;  // the sticks' dead zone (the backend's, as SDL_gamepad.h suggests)
  button(ImGuiKey_GamepadStart, SDL_GAMEPAD_BUTTON_START);
  button(ImGuiKey_GamepadBack, SDL_GAMEPAD_BUTTON_BACK);
  button(ImGuiKey_GamepadFaceLeft, SDL_GAMEPAD_BUTTON_WEST);
  button(ImGuiKey_GamepadFaceRight, SDL_GAMEPAD_BUTTON_EAST);
  button(ImGuiKey_GamepadFaceUp, SDL_GAMEPAD_BUTTON_NORTH);
  button(ImGuiKey_GamepadFaceDown, SDL_GAMEPAD_BUTTON_SOUTH);
  button(ImGuiKey_GamepadDpadLeft, SDL_GAMEPAD_BUTTON_DPAD_LEFT);
  button(ImGuiKey_GamepadDpadRight, SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
  button(ImGuiKey_GamepadDpadUp, SDL_GAMEPAD_BUTTON_DPAD_UP);
  button(ImGuiKey_GamepadDpadDown, SDL_GAMEPAD_BUTTON_DPAD_DOWN);
  button(ImGuiKey_GamepadL1, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
  button(ImGuiKey_GamepadR1, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
  analog(ImGuiKey_GamepadL2, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 0.0f, 32767.0f);
  analog(ImGuiKey_GamepadR2, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 0.0f, 32767.0f);
  button(ImGuiKey_GamepadL3, SDL_GAMEPAD_BUTTON_LEFT_STICK);
  button(ImGuiKey_GamepadR3, SDL_GAMEPAD_BUTTON_RIGHT_STICK);
  analog(ImGuiKey_GamepadLStickLeft, SDL_GAMEPAD_AXIS_LEFTX, -kDead, -32768.0f);
  analog(ImGuiKey_GamepadLStickRight, SDL_GAMEPAD_AXIS_LEFTX, kDead, 32767.0f);
  analog(ImGuiKey_GamepadLStickUp, SDL_GAMEPAD_AXIS_LEFTY, -kDead, -32768.0f);
  analog(ImGuiKey_GamepadLStickDown, SDL_GAMEPAD_AXIS_LEFTY, kDead, 32767.0f);
  analog(ImGuiKey_GamepadRStickLeft, SDL_GAMEPAD_AXIS_RIGHTX, -kDead, -32768.0f);
  analog(ImGuiKey_GamepadRStickRight, SDL_GAMEPAD_AXIS_RIGHTX, kDead, 32767.0f);
  analog(ImGuiKey_GamepadRStickUp, SDL_GAMEPAD_AXIS_RIGHTY, -kDead, -32768.0f);
  analog(ImGuiKey_GamepadRStickDown, SDL_GAMEPAD_AXIS_RIGHTY, kDead, 32767.0f);
}

}  // namespace

bool init(SDL_Window* window) {
  if (g_init) return true;
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;  // no imgui.ini: the UI's layout is fixed
  io.LogFilename = nullptr;
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
  io.Fonts->AddFontDefaultVector();  // ImGui's own scalable font (no font files needed)
  make_style(g_base_style);
  ImGui::GetStyle() = g_base_style;
  g_scale = 0.0f;
  g_window = window;
  if (window) {
    // imgui_impl_sdl3 for the graphics API the window was made for (both only set up the platform side: events, mouse,
    // gamepads; the UI is drawn by the render backend's overlay, render.h)
    const bool opengl = std::strcmp(render::backend_name(), "OpenGL") == 0;
    if (!(opengl ? ImGui_ImplSDL3_InitForOpenGL(window, SDL_GL_GetCurrentContext())
                 : ImGui_ImplSDL3_InitForVulkan(window))) {
      std::fprintf(stderr, "ui: the SDL3 platform backend of the UI could not start\n");
      ImGui::DestroyContext();
      return false;
    }
    // no gamepads of the backend's own: begin_frame feeds the navigation from the input thread's snapshot
    ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_Manual, nullptr, 0);
    g_platform = true;
  } else {
    io.DisplaySize = ImVec2((float)g_headless_w, (float)g_headless_h);
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;  // synthetic gamepad navigation is not used; harmless
  }
  if (!render::overlay_init()) {
    std::fprintf(stderr, "ui: the renderer cannot draw the UI\n");
    if (g_platform) ImGui_ImplSDL3_Shutdown();
    g_platform = false;
    ImGui::DestroyContext();
    return false;
  }
  g_init = true;
  return true;
}

void shutdown() {
  if (!g_init) return;
  render::overlay_shutdown();
  if (g_platform) {
    ImGui_ImplSDL3_Shutdown();
    SDL_StopTextInput(g_window);  // a text field may have started it; the game wants no text input
  }
  g_platform = false;
  ImGui::DestroyContext();
  g_init = false;
  g_window = nullptr;
}

bool initialized() { return g_init; }

bool process_event(const SDL_Event& e) {
  if (!g_init || !g_platform) return false;
  ImGui_ImplSDL3_ProcessEvent(&e);
  const ImGuiIO& io = ImGui::GetIO();
  switch (e.type) {
    case SDL_EVENT_MOUSE_MOTION:
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
    case SDL_EVENT_MOUSE_WHEEL:
      return io.WantCaptureMouse;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
    case SDL_EVENT_TEXT_INPUT:
      return io.WantCaptureKeyboard;
    default:
      return false;
  }
}

void begin_frame(bool take_input) {
  ImGuiIO& io = ImGui::GetIO();
  render::overlay_new_frame();
  float w = (float)g_headless_w, h = (float)g_headless_h, display_scale = 1.0f;
  if (g_platform) {
    ImGui_ImplSDL3_NewFrame();
    if (take_input)
      feed_gamepad(io);
    else  // (queued after the backend's own reading of the mouse position: the frame's last position counts)
      io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
    w = io.DisplaySize.x;
    h = io.DisplaySize.y;
    display_scale = SDL_GetWindowDisplayScale(g_window);
#ifdef __APPLE__
    display_scale /= SDL_GetWindowPixelDensity(g_window);  // (the UI's units are points: DisplayFramebufferScale)
#endif
    if (!(display_scale > 0.0f)) display_scale = 1.0f;
  } else {
    io.DisplaySize = ImVec2(w, h);
    io.DeltaTime = 1.0f / 60.0f;
  }
  apply_scale(compute_scale(std::max(w, 1.0f), std::max(h, 1.0f), display_scale));
  g_tags_last.swap(g_tags);
  g_tags.clear();
  ImGui::NewFrame();
}

void end_frame() {
  ImGui::Render();
  render::set_overlay(ImGui::GetDrawData());
}

bool begin_overlay_frame(SDL_Window* window) {
  if (!g_init || !window) return false;
  int w = 0, h = 0, pw = 0, ph = 0;
  SDL_GetWindowSize(window, &w, &h);
  SDL_GetWindowSizeInPixels(window, &pw, &ph);
  if (w <= 0 || h <= 0 || pw <= 0 || ph <= 0 || (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED)) return false;
  ImGuiIO& io = ImGui::GetIO();
  io.DisplaySize = ImVec2((float)w, (float)h);
  io.DisplayFramebufferScale = ImVec2((float)pw / (float)w, (float)ph / (float)h);
  static uint64_t last = 0;
  const uint64_t now = SDL_GetTicksNS();
  io.DeltaTime = last && now > last ? std::max((float)((double)(now - last) * 1e-9), 1e-4f) : 1.0f / 60.0f;
  last = now;
  render::overlay_new_frame();
  ImGui::NewFrame();
  return true;
}

ImDrawData* end_overlay_frame() {
  ImGui::Render();
  return ImGui::GetDrawData();
}

void reset_input() {
  if (!g_init) return;
  ImGuiIO& io = ImGui::GetIO();
  io.ClearInputKeys();
  io.ClearInputMouse();
  if (g_platform && g_window) SDL_StopTextInput(g_window);
}

float scale() { return g_scale > 0.0f ? g_scale : 1.0f; }

float tooltip_width() { return std::min(ImGui::GetMainViewport()->WorkSize.x * 0.6f, 600.0f * scale()); }

void item_tooltip(const char* text) {
  if (!text || !*text || !ImGui::BeginItemTooltip()) return;
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + tooltip_width());
  ImGui::TextUnformatted(text);
  ImGui::PopTextWrapPos();
  ImGui::EndTooltip();
}

void set_headless_size(int width, int height) {
  g_headless_w = std::clamp(width, 320, 8192);
  g_headless_h = std::clamp(height, 240, 8192);
}

void headless_mouse(float x, float y, bool down) {
  ImGuiIO& io = ImGui::GetIO();
  io.AddMousePosEvent(x, y);
  io.AddMouseButtonEvent(0, down);
}

void headless_key(SDL_Scancode key, bool down) {
  const ImGuiKey k = to_imgui_key(key);
  if (k != ImGuiKey_None) ImGui::GetIO().AddKeyEvent(k, down);
}

void headless_text(const std::string& utf8) { ImGui::GetIO().AddInputCharactersUTF8(utf8.c_str()); }

void tag(const char* name) {
  const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
  g_tags[name] = {a.x, a.y, b.x, b.y};
}

void tag_rect(const char* name, float x0, float y0, float x1, float y1) { g_tags[name] = {x0, y0, x1, y1}; }

bool tagged_rect(const std::string& name, float& x0, float& y0, float& x1, float& y1) {
  // the widgets of the frame being drawn, else those of the last one
  auto it = g_tags.find(name);
  if (it == g_tags.end()) {
    it = g_tags_last.find(name);
    if (it == g_tags_last.end()) return false;
  }
  x0 = it->second.x0, y0 = it->second.y0, x1 = it->second.x1, y1 = it->second.y1;
  return true;
}

}  // namespace fzgx::app::ui
