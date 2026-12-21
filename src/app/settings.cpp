// The application's settings model and its file (settings.h, docs/SETTINGS.md).
#include "settings.h"

#include <SDL3/SDL_keyboard.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>

#include "card/storage.h"

namespace fzgx::app::settings {

namespace storage = fzgx::port::storage;

int edge_samples(int e) {
  static const int samples[] = {1, 2, 4, 8, 2, 4, 8};
  return e >= kEdgeOff && e <= kEdgeSsaa8 ? samples[e] : 1;
}

bool edge_sample_shading(int e) { return e >= kEdgeSsaa2 && e <= kEdgeSsaa8; }

int aniso_count(int a) {
  static const int counts[] = {0, 1, 2, 4, 8, 16};
  return a >= kAnisoGame && a <= kAniso16x ? counts[a] : 0;
}

int shadow_scale(int q) { return q == kShadowVeryHigh ? 4 : q == kShadowHigh ? 2 : 1; }

namespace {

constexpr const char* kBackendNames[] = {"vulkan", "opengl"};
constexpr const char* kWindowModeNames[] = {"windowed", "fullscreen", "borderless"};
constexpr const char* kFrameRateNames[] = {"fixed60", "unlocked"};
constexpr const char* kComboNames[] = {"back+start", "guide", "none"};
constexpr const char* kHudPositionNames[] = {"centered", "edges"};
constexpr const char* kFpsDetailNames[] = {"fps", "details"};
constexpr const char* kCornerNames[] = {"top-left", "top-right", "bottom-left", "bottom-right"};
constexpr const char* kWideRequestNames[] = {"none", "pending"};
constexpr const char* kWhenNotInFrontNames[] = {"keep_running", "pause"};
constexpr const char* kEdgeSmoothingNames[] = {"off", "msaa2", "msaa4", "msaa8", "ssaa2", "ssaa4", "ssaa8"};
constexpr const char* kPostSmoothingNames[] = {"off", "fxaa", "smaa"};
constexpr const char* kScalingFilterNames[] = {"bilinear", "area"};
constexpr const char* kTextureFilterNames[] = {"game", "bilinear", "nearest"};
constexpr const char* kAnisotropicNames[] = {"game", "1x", "2x", "4x", "8x", "16x"};
constexpr const char* kShadowQualityNames[] = {"normal", "high", "very_high"};
constexpr const char* kConsoleColourNames[] = {"off", "on"};
constexpr const char* kScalingModeNames[] = {"smooth", "area", "sharp"};  // --scaling (ScalingMode)

template <size_t N>
Field choice(const char* section, const char* key, Apply apply, const char* help, const char* const (&names)[N],
             int Settings::* member) {
  Field f{section, key, Field::kChoice, apply, help};
  f.names = names;
  f.name_count = (int)N;
  f.i = member;
  return f;
}
Field boolean(const char* section, const char* key, Apply apply, const char* help, bool Settings::* member) {
  Field f{section, key, Field::kBool, apply, help};
  f.b = member;
  return f;
}
Field number(const char* section, const char* key, Apply apply, const char* help, int min, int max,
             int Settings::* member) {
  Field f{section, key, Field::kInt, apply, help};
  f.min = min;
  f.max = max;
  f.i = member;
  return f;
}
Field text(const char* section, const char* key, Apply apply, const char* help, std::string Settings::* member) {
  Field f{section, key, Field::kText, apply, help};
  f.s = member;
  return f;
}
Field key(const char* section, const char* key, Apply apply, const char* help, int Settings::* member) {
  Field f{section, key, Field::kKey, apply, help};
  f.i = member;
  return f;
}

std::vector<Field> make_fields() {
  using A = Apply;
  return {
      boolean("launcher", "show_at_start", A::Live,
              "1: the launcher opens at every start (--launcher / --no-launcher decide for one run)",
              &Settings::show_launcher),
      text("game", "disc", A::Restart, "your F-Zero GX (USA) disc image the game data is extracted from",
           &Settings::disc),
      text("game", "data_dir", A::Restart, "the extracted game data (empty: the folder \"data\" next to the program)",
           &Settings::data_dir),
      choice("game", "when_not_in_front", A::Live,
             "when the game's window is not in front (another window is, or it is minimized): keep_running (the "
             "default) or pause (the game and its sound wait until the window is in front again)",
             kWhenNotInFrontNames, &Settings::when_not_in_front),
      choice("graphics", "backend", A::Restart,
             "graphics API: vulkan (the default) or opengl (try it if the game does not start or shows wrong "
             "pictures)",
             kBackendNames, &Settings::backend),
      choice("graphics", "window_mode", A::Live,
             "windowed, fullscreen (the display's own mode) or borderless (a window covering the display)",
             kWindowModeNames, &Settings::window_mode),
      number("graphics", "window_width", A::Live, "the window's width in windowed mode (pixels)", 320, 16384,
             &Settings::window_width),
      number("graphics", "window_height", A::Live, "the window's height in windowed mode (pixels)", 240, 16384,
             &Settings::window_height),
      number("graphics", "display", A::Live, "the display: 0 = the primary display, else its number in the list", 0, 63,
             &Settings::display),
      number("graphics", "internal_scale", A::Live,
             "internal resolution: N x 640x480 (1..8), 0 = automatic (from the window's height)", 0, 8,
             &Settings::internal_scale),
      boolean("graphics", "vsync", A::Live, "1: wait for the display's refresh (no tearing)", &Settings::vsync),
      boolean("graphics", "smooth_scaling", A::Live,
              "1: the picture is scaled into the window smoothly, 0: sharp (nearest pixel)", &Settings::linear_filter),
      choice("graphics", "scaling_filter", A::Live,
             "with smooth_scaling = 1: bilinear (as before) or area (each window pixel the average of the picture "
             "pixels it covers: even when the size changes a lot)",
             kScalingFilterNames, &Settings::scaling_filter),
      boolean("graphics", "stretch", A::Live, "1: the picture fills the window, 0: its shape is kept (black bars)",
              &Settings::stretch),
      choice("graphics", "edge_smoothing", A::Live,
             "smoother edges of the 3D models: off; msaa2 / msaa4 / msaa8 = multisampling with 2, 4 or 8 samples; "
             "ssaa2 / ssaa4 / ssaa8 = supersampling (every sample shaded: also the edges inside see-through "
             "textures; costs more)",
             kEdgeSmoothingNames, &Settings::edge_smoothing),
      choice("graphics", "post_smoothing", A::Live,
             "smoothing of the finished picture: off; fxaa = NVIDIA FXAA 3.11 (fastest); smaa = SMAA 1x (keeps "
             "more detail); works with edge_smoothing",
             kPostSmoothingNames, &Settings::post_smoothing),
      number("graphics", "sharpening", A::Live,
             "sharpening of the picture in the window in % (0 = off .. 100; the same strength at every internal "
             "resolution)",
             0, 100, &Settings::sharpening),
      choice("graphics", "texture_filter", A::Live,
             "the 3D world's textures: game = as the game asks (trilinear), bilinear (the detail levels not blended), "
             "nearest (pixelated up close); menus, text and the HUD never change",
             kTextureFilterNames, &Settings::texture_filter),
      number("graphics", "texture_sharpness", A::Live,
             "the textures' detail level in quarter levels: 0 = as the game asks, 1..8 sharper (+0.25 .. +2 levels), "
             "-1..-8 softer",
             -8, 8, &Settings::texture_sharpness),
      choice("graphics", "anisotropic", A::Live,
             "anisotropic filtering of the 3D world's textures: game = as the game asks (4x on track surfaces), 1x "
             "(off), 2x, 4x, 8x or 16x (at most what the graphics card offers)",
             kAnisotropicNames, &Settings::anisotropic),
      choice("graphics", "shadow_quality", A::Live,
             "the machines' shadows: normal (follows the internal resolution), high (2x) or very_high (4x; also story "
             "chapter 2's boulders at full resolution)",
             kShadowQualityNames, &Settings::shadow_quality),
      number("graphics", "brightness", A::Live,
             "brightness of the picture in the window: 0 = as the game, -50 (darker) .. 50 (brighter); black and white "
             "stay",
             -50, 50, &Settings::brightness),
      choice("graphics", "console_colour", A::Live,
             "off (smooth colours) or on (the console's 6-bit colours with its dithering, an approximation: applied "
             "once to the finished picture, so see-through layers band less than on a GameCube)",
             kConsoleColourNames, &Settings::console_colour),
      text("graphics", "aspect_ratio", A::Live,
           "game = 4:3 / 16:9 as the game says; wider races: auto (the window's shape), 21:9, 32:9 or W:H (only in "
           "the game's own Wide Screen mode; choosing one switches it on; docs/WIDESCREEN.md)",
           &Settings::aspect_ratio),
      choice("graphics", "hud_position", A::Live,
             "with a wider aspect ratio: centered = the race's HUD in the 16:9 middle, edges = at the screen's edges",
             kHudPositionNames, &Settings::hud_position),
      choice("graphics", "wide_screen_request", A::Live,
             "the program's own note, not a choice: pending = an aspect ratio wider than 16:9 was chosen and the game "
             "has not saved its Wide Screen option on yet; the next start asks the game again (docs/WIDESCREEN.md)",
             kWideRequestNames, &Settings::wide_screen_request),
      choice("graphics", "frame_rate", A::Live,
             "fixed60 = 60 pictures a second as on the console; unlocked = more (the game still runs at 60)",
             kFrameRateNames, &Settings::frame_rate),
      number("graphics", "frame_rate_limit", A::Live,
             "with frame_rate = unlocked: pictures a second at most (30..1000; 0 = the display's refresh rate)", 0,
             1000, &Settings::frame_rate_limit),
      boolean("graphics", "fps_counter", A::Live,
              "1: a small frame-rate counter in a corner of the window (the hotkey fps_counter switches it too)",
              &Settings::fps_counter),
      choice("graphics", "fps_counter_detail", A::Live,
             "fps = only the pictures a second; details = also the game's frames a second, the work per game frame "
             "in ms, the internal resolution and the graphics API",
             kFpsDetailNames, &Settings::fps_counter_detail),
      choice("graphics", "fps_counter_corner", A::Live,
             "the window's corner of the frame-rate counter: top-left, top-right, bottom-left or bottom-right",
             kCornerNames, &Settings::fps_counter_corner),
      number("audio", "volume", A::Live, "the volume of the sound in % (0..100)", 0, 100, &Settings::volume),
      text("audio", "device", A::Live, "the sound card by its name (empty: the system's default)",
           &Settings::audio_device),
      number("audio", "latency_ms", A::Live,
             "how far ahead the sound is prepared, in ms (20..250; less = sooner, more = fewer gaps)", 20, 250,
             &Settings::audio_latency_ms),
      boolean("controls", "older_gamepads", A::Live,
              "1: SDL's DirectInput detection finds older gamepads too (generic PC gamepads in D-input mode, many "
              "arcade sticks, wheels, GameCube-to-USB adapters in PC mode, PlayStation 3 gamepads); 0: not needed for "
              "Xbox, PlayStation 4 / 5 and Switch Pro gamepads, and no pause of the controls when Windows reports a device change",
              &Settings::older_gamepads),
      key("hotkeys", "menu", A::Live, "opens the in-game menu (SDL key names, none = no key)", &Settings::key_menu),
      key("hotkeys", "fullscreen", A::Live, "switches between the window and fullscreen", &Settings::key_fullscreen),
      key("hotkeys", "problem_report", A::Live, "saves a problem report (docs/DIAGNOSTICS.md)", &Settings::key_report),
      key("hotkeys", "fps_counter", A::Live, "shows / hides the frame-rate counter", &Settings::key_fps_counter),
      choice("hotkeys", "menu_gamepad", A::Live,
             "a gamepad's way to open the in-game menu: back+start (hold both), guide, none", kComboNames,
             &Settings::menu_pad_combo),
      boolean("diagnostics", "name_other_programs", A::Live,
              "1: the session log's stall lines (docs/DIAGNOSTICS.md \"Stalls\") name the 5 other programs that used "
              "the most CPU during a stall; 0 (the default): only the whole system's CPU use",
              &Settings::name_other_programs),
  };
}

bool parse_int(const std::string& v, int& out) {
  if (v.empty()) return false;
  char* end = nullptr;
  const long n = std::strtol(v.c_str(), &end, 10);
  if (!end || *end) return false;
  out = (int)std::clamp(n, -1000000000L, 1000000000L);
  return true;
}

bool parse_bool(const std::string& v, bool& out) {
  const std::string l = storage::lower(v);
  if (l == "1" || l == "true" || l == "yes" || l == "on") return out = true, true;
  if (l == "0" || l == "false" || l == "no" || l == "off") return out = false, true;
  return false;
}

// Older versions of the file: a later version that renames or changes a key converts it here (`version` = the file's
// version, 0 when it has none). Version 2 (2026-10-28): [graphics] hud_spread (0..100 %) became hud_position
// (centered / edges): 0 -> centered, anything else -> edges; the old key is dropped (also from a hand-edited file of
// any version, unless it has hud_position too). Version 3 (1.0.1): [diagnostics] name_other_programs became opt-in (off
// by default); files of versions 1 and 2 hold the old default 1 whether or not the player chose it, so it starts off
// (a hand-made file without a version keeps what it says).
void migrate(int version, Settings& s, bool has_hud_position) {
  for (auto it = s.extra.begin(); it != s.extra.end();) {
    if (it->section == "graphics" && it->key == "hud_spread") {
      int spread = 0;
      if (!has_hud_position) s.hud_position = parse_int(it->value, spread) && spread > 0 ? kHudEdges : kHudCentered;
      it = s.extra.erase(it);
    } else {
      ++it;
    }
  }
  if (version >= 1 && version < 3) s.name_other_programs = false;
}

}  // namespace

const std::vector<Field>& fields() {
  static const std::vector<Field> table = make_fields();
  return table;
}

const Field* find_field(const std::string& section, const std::string& key) {
  for (const Field& f : fields())
    if (section == f.section && key == f.key) return &f;
  return nullptr;
}

std::string file_path(const std::string& save_dir) {
  if (save_dir.empty()) return "";
  return storage::to_utf8(storage::from_utf8(save_dir) / "settings.ini");
}

std::string key_name(int scancode) {
  if (scancode <= 0 || scancode >= SDL_SCANCODE_COUNT) return "none";
  const char* n = SDL_GetScancodeName((SDL_Scancode)scancode);
  if (n && *n) return n;
  return "sc" + std::to_string(scancode);
}

int key_from_name(const std::string& name) {
  const std::string n = storage::trim(name);
  if (n.empty() || storage::lower(n) == "none") return 0;
  if (n.size() > 2 && (n[0] == 's' || n[0] == 'S') && (n[1] == 'c' || n[1] == 'C')) {
    int v = 0;
    if (parse_int(n.substr(2), v) && v > 0 && v < SDL_SCANCODE_COUNT) return v;
  }
  const SDL_Scancode sc = SDL_GetScancodeFromName(n.c_str());
  return sc == SDL_SCANCODE_UNKNOWN ? -1 : (int)sc;
}

void validate(Settings& s) {
  const Settings d;
  for (const Field& f : fields()) {
    switch (f.kind) {
      case Field::kInt:
        s.*f.i = std::clamp(s.*f.i, f.min, f.max);
        break;
      case Field::kChoice:
        if (s.*f.i < 0 || s.*f.i >= f.name_count) s.*f.i = d.*f.i;
        break;
      case Field::kKey:
        if (s.*f.i < 0 || s.*f.i >= SDL_SCANCODE_COUNT) s.*f.i = d.*f.i;
        break;
      case Field::kText:
        s.*f.s = storage::trim(s.*f.s);
        break;
      case Field::kBool:
        break;
    }
  }
  if (s.aspect_ratio.empty() || aspect_value(s.aspect_ratio) == 0.0f) s.aspect_ratio = d.aspect_ratio;
  if (s.frame_rate_limit > 0 && s.frame_rate_limit < 30) s.frame_rate_limit = 30;
  s.version = kVersion;
}

float aspect_value(const std::string& text) {
  const std::string t = storage::lower(storage::trim(text));
  if (t == "game") return -1.0f;
  if (t == "auto") return -2.0f;
  char* end = nullptr;
  double v = std::strtod(t.c_str(), &end);
  if (end == t.c_str()) return 0.0f;
  while (*end == ' ') end++;
  if (*end == ':') {
    const char* den_text = end + 1;
    const double den = std::strtod(den_text, &end);
    if (end == den_text || !(den > 0.0)) return 0.0f;
    v /= den;
  }
  while (*end == ' ') end++;
  if (*end != 0 || !(v >= 1.0 && v <= 8.0)) return 0.0f;
  return (float)v;
}

float hud_spread_of(int hud_position) { return hud_position == kHudEdges ? 1.0f : 0.0f; }

int scaling_mode(const Settings& s) {
  if (!s.linear_filter) return kScalingSharp;
  return s.scaling_filter == kScaleArea ? kScalingArea : kScalingSmooth;
}

void set_scaling_mode(Settings& s, int mode) {
  s.linear_filter = mode != kScalingSharp;
  // (sharp keeps the smooth filter chosen before, as the file's two keys do)
  if (mode == kScalingSmooth) s.scaling_filter = kScaleBilinear;
  if (mode == kScalingArea) s.scaling_filter = kScaleArea;
}

const std::vector<RunOption>& run_options() {
  static const std::vector<RunOption> options = {
      {"--scaling", "scaling", ""},
      {"--sharpening", "sharpening", "sharpening"},
      {"--texture-filter", "texture-filter", "texture_filter"},
      {"--texture-sharpness", "texture-sharpness", "texture_sharpness"},
      {"--anisotropic", "anisotropic", "anisotropic"},
      {"--shadow-quality", "shadow-quality", "shadow_quality"},
      {"--brightness", "brightness", "brightness"},
      {"--console-colour", "console-colour", "console_colour"},
  };
  return options;
}

namespace {
const Field* run_option_field(const RunOption& o) { return *o.key ? find_field("graphics", o.key) : nullptr; }
}  // namespace

int run_option_value(const RunOption& o, const Settings& s) {
  const Field* f = run_option_field(o);
  return f ? s.*f->i : scaling_mode(s);
}

void set_run_option(const RunOption& o, Settings& s, int value) {
  if (const Field* f = run_option_field(o))
    s.*f->i = value;
  else
    set_scaling_mode(s, value);
}

bool parse_run_option(const RunOption& o, const std::string& text, int& value) {
  const Field* f = run_option_field(o);
  const char* const* names = f ? f->names : kScalingModeNames;
  const int count = f ? f->name_count : 3;
  if (f && f->kind == Field::kInt) {
    int v = 0;
    if (!parse_int(storage::trim(text), v) || v < f->min || v > f->max) return false;
    value = v;
    return true;
  }
  const std::string l = storage::lower(storage::trim(text));
  for (int k = 0; k < count; k++)
    if (l == names[k]) return value = k, true;
  return false;
}

std::string run_option_name(const RunOption& o, int value) {
  const Field* f = run_option_field(o);
  if (f && f->kind == Field::kInt) return std::to_string(value);
  const char* const* names = f ? f->names : kScalingModeNames;
  const int count = f ? f->name_count : 3;
  return value >= 0 && value < count ? names[value] : "?";
}

std::string run_option_values(const RunOption& o) {
  const Field* f = run_option_field(o);
  if (f && f->kind == Field::kInt) return std::to_string(f->min) + ".." + std::to_string(f->max);
  const char* const* names = f ? f->names : kScalingModeNames;
  const int count = f ? f->name_count : 3;
  std::string t;
  for (int k = 0; k < count; k++) t += std::string(k == 0 ? "" : k + 1 == count ? " or " : ", ") + names[k];
  return t;
}

float target_aspect(const std::string& text, int window_width, int window_height) {
  float a = aspect_value(text);
  if (a == -2.0f) a = window_width > 0 && window_height > 0 ? (float)window_width / (float)window_height : 0.0f;
  return a > 16.0f / 9.0f + 1e-3f ? a : 0.0f;
}

std::string to_text(const Settings& s) {
  std::string t;
  t += "; Project Zero: settings of the program (docs/SETTINGS.md). The launcher and the in-game menu write this\n";
  t += "; file; it can be edited by hand while the program is closed. Missing keys take their defaults, values out\n";
  t += "; of range are corrected. The controller ports are in input.ini, the memory cards in memcard.ini.\n";
  t += "; Delete this file to restore the defaults.\n";
  t += "\n[general]\nversion = " + std::to_string(kVersion) + "\n";
  std::string section = "general";
  auto put_extra = [&](const std::string& sec) {
    for (const Settings::Extra& e : s.extra)
      if (e.section == sec) t += e.key + " = " + e.value + "\n";
  };
  for (const Field& f : fields()) {
    if (section != f.section) {
      put_extra(section);
      section = f.section;
      t += "\n[" + section + "]\n";
    }
    t += "; " + std::string(f.help) + (f.apply == Apply::Restart ? " (takes effect at the next start)" : "") + "\n";
    std::string v;
    switch (f.kind) {
      case Field::kBool:
        v = s.*f.b ? "1" : "0";
        break;
      case Field::kInt:
        v = std::to_string(s.*f.i);
        break;
      case Field::kChoice: {
        const int c = s.*f.i;
        v = c >= 0 && c < f.name_count ? f.names[c] : f.names[0];
        break;
      }
      case Field::kText:
        v = s.*f.s;
        break;
      case Field::kKey:
        v = key_name(s.*f.i);
        break;
    }
    t += std::string(f.key) + " = " + v + "\n";
  }
  put_extra(section);
  // sections only a newer program knows
  std::vector<std::string> other;
  for (const Settings::Extra& e : s.extra) {
    bool known = e.section == "general";
    for (const Field& f : fields()) known = known || e.section == f.section;
    if (!known && std::find(other.begin(), other.end(), e.section) == other.end()) other.push_back(e.section);
  }
  for (const std::string& sec : other) {
    t += "\n[" + sec + "]\n";
    put_extra(sec);
  }
  return t;
}

Settings from_text(const std::string& text, std::vector<std::string>* warnings) {
  Settings s;
  int file_version = 0;
  bool has_hud_position = false;
  auto warn = [&](const std::string& w) {
    if (warnings) warnings->push_back(w);
  };
  for (const storage::IniEntry& e : storage::parse_ini(text)) {
    if (e.section == "general" && e.key == "version") {
      if (!parse_int(e.value, file_version)) warn("settings: [general] version: not a number: " + e.value);
      continue;
    }
    const Field* f = find_field(e.section, e.key);
    if (f && f->i == &Settings::hud_position) has_hud_position = true;
    if (!f) {
      s.extra.push_back({e.section, e.key, e.value});
      continue;
    }
    bool ok = true;
    switch (f->kind) {
      case Field::kBool:
        ok = parse_bool(e.value, s.*f->b);
        break;
      case Field::kInt:
        ok = parse_int(e.value, s.*f->i);
        break;
      case Field::kChoice: {
        ok = false;
        const std::string v = storage::lower(e.value);
        for (int c = 0; c < f->name_count; c++)
          if (v == f->names[c]) s.*f->i = c, ok = true;
        break;
      }
      case Field::kText:
        s.*f->s = e.value;
        if (f->s == &Settings::aspect_ratio && !storage::trim(e.value).empty())
          ok = aspect_value(storage::trim(e.value)) != 0.0f;  // validate() puts the default back
        break;
      case Field::kKey: {
        const int k = key_from_name(e.value);
        ok = k >= 0;
        if (ok) s.*f->i = k;
        break;
      }
    }
    if (!ok) warn("settings: [" + e.section + "] " + e.key + " = " + e.value + ": not understood, the default is kept");
  }
  if (file_version > kVersion)
    warn("settings: the file was written by a newer version (" + std::to_string(file_version) +
         "); its unknown keys are kept");
  migrate(file_version, s, has_hud_position);
  validate(s);
  return s;
}

bool load(const std::string& path, Settings& s, std::vector<std::string>* warnings) {
  s = Settings{};
  std::vector<uint8_t> bytes;
  if (path.empty() || !storage::read_all(storage::from_utf8(path), bytes)) return false;
  s = from_text(std::string(bytes.begin(), bytes.end()), warnings);
  return true;
}

bool save(const std::string& path, const Settings& s) {
  if (path.empty()) return false;
  std::error_code ec;
  std::filesystem::create_directories(storage::from_utf8(path).parent_path(), ec);
  Settings out = s;
  Settings file;
  load(path, file);  // (the defaults when there is no file)
  out.wide_screen_request = file.wide_screen_request;
  return storage::write_atomic(storage::from_utf8(path), to_text(out));
}

bool save_wide_screen_request(const std::string& path, bool pending) {
  if (path.empty()) return false;
  Settings s;
  load(path, s);
  s.wide_screen_request = pending ? kWideRequestPending : kWideRequestNone;
  std::error_code ec;
  std::filesystem::create_directories(storage::from_utf8(path).parent_path(), ec);
  return storage::write_atomic(storage::from_utf8(path), to_text(s));
}

WideScreenWatch::Result WideScreenWatch::frame(const WideScreenGame& now) {
  Result r = kNone;
  if (now.data_mode == 1 && now.save_time != 0 && now.save_time != last.save_time) {
    r = kSaved;  // game data with Wide Screen loaded from the card, or a new game file made with it
  } else if (now.screen_mode_page) {
    if (!last.screen_mode_page) normal_set = false;  // the page opened
    // the mode shown set to Normal on the page (A on Normal, or "Save changes?" NO restoring the game data's Normal)
    if (last.screen_mode_page && last.screen_mode != 0 && now.screen_mode == 0) normal_set = true;
  } else if (last.screen_mode_page) {  // the page was left
    if (normal_set && now.data_mode == 0 && now.screen_mode == 0) r = kNormal;
    normal_set = false;
  } else if (last.data_mode == 1 && now.data_mode == 0) {
    r = kLoaded;  // game data in Normal loaded from a memory card: no choice of the player
  }
  last = now;
  return r;
}

std::vector<const Field*> restart_needed(const Settings& a, const Settings& b) {
  std::vector<const Field*> out;
  for (const Field& f : fields()) {
    if (f.apply != Apply::Restart) continue;
    bool differ = false;
    switch (f.kind) {
      case Field::kBool:
        differ = a.*f.b != b.*f.b;
        break;
      case Field::kInt:
      case Field::kChoice:
      case Field::kKey:
        differ = a.*f.i != b.*f.i;
        break;
      case Field::kText:
        differ = a.*f.s != b.*f.s;
        break;
    }
    if (differ) out.push_back(&f);
  }
  return out;
}

const char* not_in_front_pause_off(bool window, bool scripted, bool unattended) {
  if (!window) return "headless (no window)";
  if (scripted) return "a scripted run";
  if (unattended) return "a window nobody sees";
  return nullptr;
}

}  // namespace fzgx::app::settings
