// The application's settings model (src/app/settings.h, docs/SETTINGS.md): defaults, the file's text and back, round
// trips through the file, validation of every kind of value, keys of a newer program kept, older versions migrated,
// what needs a restart, and the memory card slots file of a settings UI (card::load_slot_settings /
// save_slot_settings).
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "card/card_internal.h"
#include "card/storage.h"
#include "settings.h"

static int failures = 0;
#define CHECK(cond)                                                                 \
  do {                                                                              \
    if (!(cond)) {                                                                  \
      std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
      failures++;                                                                   \
    }                                                                               \
  } while (0)

namespace fs = std::filesystem;
namespace st = fzgx::app::settings;
namespace storage = fzgx::port::storage;

static bool same(const st::Settings& a, const st::Settings& b) { return st::to_text(a) == st::to_text(b); }

static void test_defaults_and_round_trip() {
  const st::Settings d;
  CHECK(d.version == st::kVersion);
  CHECK(d.show_launcher && d.backend == st::kBackendVulkan && d.window_mode == st::kWindowed);
  CHECK(d.window_width == 1280 && d.window_height == 960 && d.internal_scale == 2 && d.vsync);
  CHECK(d.volume == 100 && d.audio_latency_ms == 50 && d.frame_rate == st::kFrameRateFixed60);
  CHECK(d.aspect_ratio == "game" && d.hud_position == st::kHudCentered);
  CHECK(d.key_menu == SDL_SCANCODE_F1 && d.key_fullscreen == SDL_SCANCODE_F11 && d.key_report == SDL_SCANCODE_F12);
  // the frame-rate counter (docs/SETTINGS.md "The frame-rate counter"): off, with details, top right, F10
  CHECK(!d.fps_counter && d.fps_counter_detail == st::kFpsDetails && d.fps_counter_corner == st::kTopRight &&
        d.key_fps_counter == SDL_SCANCODE_F10);
  // the defaults survive their own text, and so does a changed set of every kind of field
  CHECK(same(st::from_text(st::to_text(d)), d));
  st::Settings c;
  c.show_launcher = false;
  c.disc = "D:/games/F-Zero GX (USA).ciso";
  c.data_dir = "E:/fzgx data";
  c.window_mode = st::kBorderless;
  c.window_width = 2560;
  c.window_height = 1080;
  c.display = 1;
  c.internal_scale = 0;
  c.vsync = false;
  c.linear_filter = false;
  c.stretch = true;
  c.aspect_ratio = "21:9";
  c.hud_position = st::kHudEdges;
  c.frame_rate = st::kFrameRateUnlocked;
  c.frame_rate_limit = 144;
  c.volume = 35;
  c.audio_device = "Speakers (Example Audio)";
  c.audio_latency_ms = 80;
  c.key_menu = SDL_SCANCODE_F2;
  c.key_fullscreen = 0;
  c.key_report = SDL_SCANCODE_PRINTSCREEN;
  c.menu_pad_combo = st::kComboGuide;
  c.fps_counter = true;
  c.fps_counter_detail = st::kFpsOnly;
  c.fps_counter_corner = st::kBottomLeft;
  c.key_fps_counter = SDL_SCANCODE_F9;
  std::vector<std::string> warnings;
  const st::Settings r = st::from_text(st::to_text(c), &warnings);
  CHECK(warnings.empty());
  CHECK(same(r, c));
  CHECK(r.disc == c.disc && r.data_dir == c.data_dir && r.audio_device == c.audio_device);
  CHECK(r.window_mode == st::kBorderless && r.key_fullscreen == 0 && r.key_report == SDL_SCANCODE_PRINTSCREEN);
  CHECK(r.menu_pad_combo == st::kComboGuide && r.frame_rate_limit == 144 && r.stretch);
  CHECK(r.aspect_ratio == "21:9" && r.hud_position == st::kHudEdges);
  CHECK(r.fps_counter && r.fps_counter_detail == st::kFpsOnly && r.fps_counter_corner == st::kBottomLeft &&
        r.key_fps_counter == SDL_SCANCODE_F9);
  // the file is readable: sections, names, comments
  const std::string t = st::to_text(c);
  CHECK(t.find("[graphics]\n") != std::string::npos && t.find("window_mode = borderless\n") != std::string::npos);
  CHECK(t.find("menu = F2\n") != std::string::npos && t.find("fullscreen = none\n") != std::string::npos);
  CHECK(t.find("hud_position = edges\n") != std::string::npos && t.find("hud_spread") == std::string::npos);
  CHECK(t.find("(takes effect at the next start)") != std::string::npos);
  // the frame-rate counter's keys: [graphics] fps_counter, fps_counter_detail, fps_counter_corner, [hotkeys]
  // fps_counter
  CHECK(t.find("\nfps_counter = 1\n") != std::string::npos &&
        t.find("\nfps_counter_detail = fps\n") != std::string::npos);
  CHECK(t.find("\nfps_counter_corner = bottom-left\n") != std::string::npos);
  CHECK(t.find("\nfps_counter = F9\n") != std::string::npos && t.find("[hotkeys]") < t.find("\nfps_counter = F9\n"));
  {
    const st::Settings f = st::from_text(
        "[graphics]\nfps_counter = 1\nfps_counter_detail = Details\nfps_counter_corner = TOP-LEFT\n"
        "[hotkeys]\nfps_counter = none\n");
    CHECK(f.fps_counter && f.fps_counter_detail == st::kFpsDetails && f.fps_counter_corner == st::kTopLeft &&
          f.key_fps_counter == 0);
    std::vector<std::string> w;
    const st::Settings b = st::from_text("[graphics]\nfps_counter_corner = middle\nfps_counter_detail = all\n", &w);
    CHECK(b.fps_counter_corner == st::kTopRight && b.fps_counter_detail == st::kFpsDetails && w.size() == 2);
    for (const char* key : {"fps_counter", "fps_counter_detail", "fps_counter_corner"}) {
      const st::Field* f = st::find_field("graphics", key);
      CHECK(f && f->apply == st::Apply::Live);
    }
    const st::Field* k = st::find_field("hotkeys", "fps_counter");
    CHECK(k && k->kind == st::Field::kKey && k->apply == st::Apply::Live);
  }
  // "Older gamepads (DirectInput)" (0.2.1): [controls] older_gamepads, off by default, applies at once (SDL's gamepads
  // start again with it), round trip both ways; [controls] sits between [audio] and [hotkeys]
  {
    const st::Settings d;
    CHECK(!d.older_gamepads);
    const std::string td = st::to_text(d);
    CHECK(td.find("\n[controls]\n") != std::string::npos && td.find("\nolder_gamepads = 0\n") != std::string::npos);
    CHECK(td.find("[audio]") < td.find("[controls]") && td.find("[controls]") < td.find("[hotkeys]"));
    CHECK(td.find("[controls]") < td.find("\nolder_gamepads = 0\n"));
    st::Settings on = d;
    on.older_gamepads = true;
    std::vector<std::string> w;
    const st::Settings r2 = st::from_text(st::to_text(on), &w);
    CHECK(w.empty() && r2.older_gamepads && same(r2, on));
    CHECK(!st::from_text(st::to_text(d)).older_gamepads);
    CHECK(st::from_text("[controls]\nolder_gamepads = 1\n").older_gamepads);
    CHECK(!st::from_text("[general]\nversion = 2\n[audio]\nvolume = 50\n").older_gamepads);  // an older file: off
    const st::Field* f = st::find_field("controls", "older_gamepads");
    CHECK(f && f->kind == st::Field::kBool && f->apply == st::Apply::Live);
  }
  // the graphics API (docs/SETTINGS.md "Graphics API"): both choices by name, a restart setting, no "comes later"
  c.backend = st::kBackendOpenGL;
  const std::string g = st::to_text(c);
  CHECK(g.find("backend = opengl\n") != std::string::npos && g.find("comes later") == std::string::npos);
  CHECK(g.find("graphics API: vulkan (the default) or opengl") != std::string::npos);
  CHECK(st::from_text(g).backend == st::kBackendOpenGL && same(st::from_text(g), c));
  CHECK(st::from_text("[graphics]\nbackend = OpenGL\n").backend == st::kBackendOpenGL);  // names: any case
  CHECK(st::from_text("[graphics]\nbackend = vulkan\n").backend == st::kBackendVulkan);
  {
    std::vector<std::string> w;
    CHECK(st::from_text("[graphics]\nbackend = metal\n", &w).backend == st::kBackendVulkan && w.size() == 1);
  }
  const st::Field* api = st::find_field("graphics", "backend");
  CHECK(api && api->kind == st::Field::kChoice && api->apply == st::Apply::Restart && api->name_count == 2);
  CHECK(api && std::string(api->names[st::kBackendVulkan]) == "vulkan" &&
        std::string(api->names[st::kBackendOpenGL]) == "opengl");
}

static void test_validation() {
  std::vector<std::string> warnings;
  const st::Settings s = st::from_text(
      "[graphics]\nwindow_mode = huge\nwindow_width = 99999\nwindow_height = 10\ninternal_scale = -3\n"
      "vsync = maybe\nframe_rate_limit = 5\naspect_ratio =\n"
      "[audio]\nvolume = 250\nlatency_ms = abc\n[hotkeys]\nmenu = NoSuchKey\nproblem_report = sc70\n"
      "[launcher]\nshow_at_start = off\n",
      &warnings);
  const st::Settings d;
  CHECK(s.window_mode == d.window_mode);                     // unknown name: the default
  CHECK(s.window_width == 16384 && s.window_height == 240);  // clamped
  CHECK(s.internal_scale == 0);                              // clamped to automatic
  CHECK(s.vsync == d.vsync);                                 // not understood: the default
  CHECK(s.frame_rate_limit == 30 && s.volume == 100);        // clamped
  CHECK(s.audio_latency_ms == d.audio_latency_ms);           // not a number: the default
  CHECK(s.key_menu == d.key_menu && s.key_report == 70);     // unknown key name; "scNN" = scancode NN
  CHECK(s.aspect_ratio == d.aspect_ratio);                   // empty: the default
  CHECK(!s.show_launcher);
  CHECK(warnings.size() == 4);  // window_mode, vsync, latency_ms, menu
  // validate() on a model changed in code
  st::Settings v;
  v.backend = 7;
  v.display = -1;
  v.key_menu = 100000;
  v.audio_device = "  padded  ";
  st::validate(v);
  CHECK(v.backend == st::kBackendVulkan && v.display == 0 && v.key_menu == SDL_SCANCODE_F1 &&
        v.audio_device == "padded");
}

static void test_versions() {
  // a file of a newer program: its unknown keys and sections are kept and written back
  const st::Settings n =
      st::from_text("[general]\nversion = 9\n[graphics]\nhdr = 1\nvsync = 0\n[netplay]\nserver = example.org\n");
  CHECK(!n.vsync && n.extra.size() == 2);
  const std::string t = st::to_text(n);
  CHECK(t.find("hdr = 1\n") != std::string::npos && t.find("[netplay]\nserver = example.org\n") != std::string::npos);
  CHECK(t.find("version = " + std::to_string(st::kVersion) + "\n") != std::string::npos);  // this program's version
  CHECK(same(st::from_text(t), n));                     // and stable from then on
  // an older file (no version) is read and gets the current version
  const st::Settings o = st::from_text("[graphics]\ninternal_scale = 4\n");
  CHECK(o.internal_scale == 4 && o.version == st::kVersion && o.extra.empty());
  // version 3 (1.0.1): naming other programs in stall lines is opt-in; a file of versions 1 and 2 holds the old default
  // (1) without the player choosing it, so it starts off; a file of version 3 and a hand-made one keep their value
  CHECK(!st::Settings{}.name_other_programs && st::kVersion == 3);
  for (const char* v : {"1", "2"})
    CHECK(!st::from_text(std::string("[general]\nversion = ") + v + "\n[diagnostics]\nname_other_programs = 1\n")
               .name_other_programs);
  CHECK(st::from_text("[general]\nversion = 3\n[diagnostics]\nname_other_programs = 1\n").name_other_programs);
  CHECK(st::from_text("[diagnostics]\nname_other_programs = 1\n").name_other_programs);
  // version 1's HUD spread (0..100 %) becomes the HUD position: 0 = centered, anything else = at the edges; the old key
  // is not written back
  for (const char* value : {"0", "1", "50", "100", "-5", "abc"}) {
    std::vector<std::string> warnings;
    const st::Settings m =
        st::from_text(std::string("[general]\nversion = 1\n[graphics]\nhud_spread = ") + value + "\n", &warnings);
    const bool edges = std::string(value) != "0" && std::string(value) != "-5" && std::string(value) != "abc";
    CHECK(m.hud_position == (edges ? st::kHudEdges : st::kHudCentered) && m.extra.empty() && warnings.empty());
    const std::string mt = st::to_text(m);
    CHECK(mt.find("hud_spread") == std::string::npos &&
          mt.find(edges ? "hud_position = edges\n" : "hud_position = centered\n") != std::string::npos);
    CHECK(same(st::from_text(mt), m));
  }
  // a file without a version (hand-made) is migrated the same way; a hud_position next to it wins
  CHECK(st::from_text("[graphics]\nhud_spread = 100\n").hud_position == st::kHudEdges);
  CHECK(st::from_text("[graphics]\nhud_position = centered\nhud_spread = 100\n").hud_position == st::kHudCentered);
  CHECK(st::from_text("[graphics]\nhud_spread = 100\nhud_position = centered\n").hud_position == st::kHudCentered);
  // an unknown HUD position: the default, with a warning
  std::vector<std::string> w;
  CHECK(st::from_text("[graphics]\nhud_position = left\n", &w).hud_position == st::kHudCentered && w.size() == 1);
  CHECK(st::hud_spread_of(st::kHudCentered) == 0.0f && st::hud_spread_of(st::kHudEdges) == 1.0f);
}

static void test_restart_and_fields() {
  st::Settings a, b;
  CHECK(st::restart_needed(a, b).empty());
  b.vsync = false;
  b.window_mode = st::kFullscreen;
  b.volume = 10;
  b.audio_device = "Headphones";  // the in-game menu moves the sound to it at once
  b.audio_latency_ms = 100;
  b.aspect_ratio = "21:9";
  b.hud_position = st::kHudEdges;
  b.frame_rate = st::kFrameRateUnlocked;
  b.fps_counter = true;
  b.fps_counter_detail = st::kFpsOnly;
  b.fps_counter_corner = st::kBottomRight;
  b.key_fps_counter = SDL_SCANCODE_F8;
  b.older_gamepads = true;                  // SDL's gamepads start again with it at once
  CHECK(st::restart_needed(a, b).empty());  // all live
  // the aspect ratio's text
  CHECK(st::aspect_value("game") == -1.0f && st::aspect_value("Auto") == -2.0f && st::aspect_value("nonsense") == 0.0f);
  CHECK(std::fabs(st::aspect_value("21:9") - 21.0f / 9.0f) < 1e-6f && st::aspect_value("2.37") == 2.37f);
  CHECK(st::aspect_value("21:0") == 0.0f && st::aspect_value("12") == 0.0f && st::aspect_value("32:9x") == 0.0f);
  CHECK(st::target_aspect("game", 3440, 1440) == 0.0f && st::target_aspect("16:9", 3440, 1440) == 0.0f);
  CHECK(std::fabs(st::target_aspect("auto", 3440, 1440) - 3440.0f / 1440.0f) < 1e-6f);
  CHECK(st::target_aspect("auto", 1920, 1080) == 0.0f && st::target_aspect("32:9", 0, 0) == 32.0f / 9.0f);
  {
    st::Settings v;
    v.aspect_ratio = "wide please";
    st::validate(v);
    CHECK(v.aspect_ratio == "game");
  }
  b.backend = st::kBackendOpenGL;
  b.data_dir = "elsewhere";
  const auto r = st::restart_needed(a, b);
  CHECK(r.size() == 2 && std::string(r[0]->key) == "data_dir" && std::string(r[1]->key) == "backend");
  // every field has a unique name and a member
  for (const st::Field& f : st::fields()) {
    CHECK(st::find_field(f.section, f.key) == &f);
    CHECK(f.b || f.i || f.s);
  }
  CHECK(st::key_from_name("F11") == SDL_SCANCODE_F11 && st::key_from_name("none") == 0 &&
        st::key_from_name("x?y") == -1);
  CHECK(st::key_name(0) == "none" && st::key_name(SDL_SCANCODE_F1) == "F1");
}

static void test_files() {
  const fs::path dir = fs::temp_directory_path() / "fzgx_test_settings";
  std::error_code ec;
  fs::remove_all(dir, ec);
  const std::string save = storage::to_utf8(dir);
  // settings.ini
  st::Settings s;
  CHECK(!st::load(st::file_path(save), s));  // missing: false, the defaults
  CHECK(same(s, st::Settings{}));
  s.volume = 42;
  s.disc = "C:/discs/\xC3\xA9t\xC3\xA9.iso";  // UTF-8 paths stay as they are
  CHECK(st::save(st::file_path(save), s));
  st::Settings l;
  CHECK(st::load(st::file_path(save), l) && same(l, s) && l.disc == s.disc);
  // memcard.ini through the card module's settings functions: defaults, round trip, values out of range
  namespace card = fzgx::port::card;
  card::SlotSettings slots;
  CHECK(!card::load_slot_settings(save, slots));
  CHECK(slots.slot[0] == "card_a" && slots.slot[1] == "card_b" && slots.new_card_size_mbit == 16 &&
        slots.backup_count == 3);
  slots.slot[1] = "none";
  slots.slot[0] = "D:/my cards/a";
  slots.new_card_size_mbit = 64;
  slots.backup_count = 7;
  CHECK(card::save_slot_settings(save, slots));
  card::SlotSettings r;
  CHECK(card::load_slot_settings(save, r));
  CHECK(r.slot[0] == "D:/my cards/a" && r.slot[1] == "none" && r.new_card_size_mbit == 64 && r.backup_count == 7);
  slots.new_card_size_mbit = 5;  // not a card size: written as the default
  slots.backup_count = 1000;
  slots.slot[0] = "   ";  // blank: an empty slot
  CHECK(card::save_slot_settings(save, slots));
  CHECK(card::load_slot_settings(save, r) && r.new_card_size_mbit == 16 && r.backup_count == 3 && r.slot[0] == "none");
  fs::remove_all(dir, ec);
}

// The Wide Screen request kept until the game has saved it (docs/WIDESCREEN.md "The game's Wide
// Screen option"): the file's key, save() keeping the file's value, save_wide_screen_request, and the watch that ends
// the request.
static void test_wide_screen_request() {
  CHECK(st::Settings{}.wide_screen_request == st::kWideRequestNone);
  std::vector<std::string> w;
  const st::Settings f = st::from_text("[graphics]\nwide_screen_request = pending\n", &w);
  CHECK(f.wide_screen_request == st::kWideRequestPending && w.empty());
  CHECK(st::from_text("[graphics]\nwide_screen_request = maybe\n", &w).wide_screen_request == st::kWideRequestNone &&
        w.size() == 1);
  st::Settings p;
  p.wide_screen_request = st::kWideRequestPending;
  CHECK(st::to_text(p).find("\nwide_screen_request = pending\n") != std::string::npos);
  CHECK(same(st::from_text(st::to_text(p)), p));

  const fs::path dir = fs::temp_directory_path() / "fzgx_test_settings_wide";
  std::error_code ec;
  fs::remove_all(dir, ec);
  const std::string path = st::file_path(storage::to_utf8(dir));
  st::Settings s, l;
  // save() keeps the file's value (none without a file), whatever its copy says
  CHECK(st::save(path, p));
  CHECK(st::load(path, l) && l.wide_screen_request == st::kWideRequestNone);
  // save_wide_screen_request sets it and keeps the rest of the file
  s.volume = 33;
  CHECK(st::save(path, s));
  CHECK(st::save_wide_screen_request(path, true));
  CHECK(st::load(path, l) && l.wide_screen_request == st::kWideRequestPending && l.volume == 33);
  // a copy loaded before (the in-game menu's) saved later: the volume changes, the request stays as the file has it
  s.volume = 44;
  CHECK(st::save(path, s));
  CHECK(st::load(path, l) && l.wide_screen_request == st::kWideRequestPending && l.volume == 44);
  CHECK(st::save_wide_screen_request(path, false));
  CHECK(st::load(path, l) && l.wide_screen_request == st::kWideRequestNone && l.volume == 44);
  fs::remove_all(dir, ec);

  using W = st::WideScreenWatch;
  // the game's state of one frame: the game data's screen mode and save time, the mode shown, OPTIONS > Screen Mode
  const auto at = [](int data_mode, uint32_t save_time, int screen_mode, bool page) {
    st::WideScreenGame g;
    g.data_mode = data_mode;
    g.save_time = save_time;
    g.screen_mode = screen_mode;
    g.screen_mode_page = page;
    return g;
  };
  {  // a new memory card: made in Normal, the request switches it on; the game's later saves keep the save time
    W watch;
    CHECK(watch.frame(at(0, 0, 0, false)) == W::kNone);         // boot: no game data yet
    CHECK(watch.frame(at(0, 0x123456, 0, false)) == W::kNone);  // made on the card (Normal) at the name entry
    CHECK(watch.frame(at(1, 0x123456, 1, false)) == W::kNone);  // the request taken: Wide Screen in memory only
    // saved with Wide Screen (the Screen Mode page's "Save changes?", a save after a race): the save time stays, so
    // nothing ends in this session
    CHECK(watch.frame(at(1, 0x123456, 1, false)) == W::kNone);
    W next;  // the next start: the card's game data, saved with Wide Screen, is loaded
    CHECK(next.frame(at(0, 0, 0, false)) == W::kNone);
    CHECK(next.frame(at(1, 0x123456, 1, false)) == W::kSaved);
    // a new game file made with a name (OPTIONS > Memory Card > Manage Game Data > Save on a card without game data)
    // while Wide Screen is on: a new save time
    CHECK(watch.frame(at(1, 0x123499, 1, false)) == W::kSaved);
  }
  {  // a card whose game data was saved with Wide Screen: loaded at the start
    W watch;
    CHECK(watch.frame(at(0, 0, 0, false)) == W::kNone);
    CHECK(watch.frame(at(1, 0x200000, 1, false)) == W::kSaved);
  }
  {  // the same card loaded again after the request was taken: no choice of the player
    W watch;
    CHECK(watch.frame(at(0, 0x200000, 0, false)) == W::kNone);  // loaded at the start (Normal)
    CHECK(watch.frame(at(1, 0x200000, 1, false)) == W::kNone);  // the request taken
    // OPTIONS > Memory Card > Manage Game Data > Load: the card's Normal and the same save time, applied
    CHECK(watch.frame(at(0, 0x200000, 0, false)) == W::kLoaded);
    CHECK(watch.frame(at(0, 0x200000, 0, false)) == W::kNone);
    CHECK(watch.frame(at(1, 0x200000, 1, false)) == W::kNone);  // asked again at the next start: taken
    // the mode select's load from the card in slot B: the game data's Normal, the mode shown stays Wide Screen
    CHECK(watch.frame(at(0, 0x200000, 1, false)) == W::kLoaded);
    // then OPTIONS > Screen Mode visited without a change (it shows the game data's Normal): no choice either
    CHECK(watch.frame(at(0, 0x200000, 1, true)) == W::kNone);
    CHECK(watch.frame(at(0, 0x200000, 1, false)) == W::kNone);
  }
  {  // the player's Normal on OPTIONS > Screen Mode
    W watch;
    CHECK(watch.frame(at(0, 0x200000, 0, false)) == W::kNone);
    CHECK(watch.frame(at(1, 0x200000, 1, false)) == W::kNone);  // the request taken
    CHECK(watch.frame(at(1, 0x200000, 1, true)) == W::kNone);   // the page
    CHECK(watch.frame(at(1, 0x200000, 1, true)) == W::kNone);
    CHECK(watch.frame(at(1, 0x200000, 0, true)) == W::kNone);     // LEFT A: Normal set (4:3 at once)
    CHECK(watch.frame(at(0, 0x200000, 0, true)) == W::kNone);     // B: "Save changes?" YES
    CHECK(watch.frame(at(0, 0x200000, 0, false)) == W::kNormal);  // the page left (its save): the request ends
    CHECK(watch.frame(at(0, 0x200000, 0, false)) == W::kNone);
  }
  {  // on the page, choices that end with Wide Screen, or visits without a choice
    W watch;
    CHECK(watch.frame(at(1, 0x200000, 1, false)) == W::kSaved);
    CHECK(watch.frame(at(1, 0x200000, 1, true)) == W::kNone);
    CHECK(watch.frame(at(1, 0x200000, 0, true)) == W::kNone);  // Normal set
    CHECK(watch.frame(at(1, 0x200000, 1, true)) == W::kNone);  // "Save changes?" NO: the game data's Wide Screen
    CHECK(watch.frame(at(1, 0x200000, 1, false)) == W::kNone);
    CHECK(watch.frame(at(1, 0x200000, 1, true)) == W::kNone);
    CHECK(watch.frame(at(1, 0x200000, 0, true)) == W::kNone);  // Normal set
    CHECK(watch.frame(at(1, 0x200000, 1, true)) == W::kNone);  // Wide Screen set again: no question
    CHECK(watch.frame(at(1, 0x200000, 1, false)) == W::kNone);
    CHECK(watch.frame(at(1, 0x200000, 1, true)) == W::kNone);  // a visit without a choice
    CHECK(watch.frame(at(1, 0x200000, 1, false)) == W::kNone);
  }
  {  // another card loaded after the request was taken: no wrong drop, and the player's Normal after it counts
    W watch;
    CHECK(watch.frame(at(0, 0x200000, 0, false)) == W::kNone);
    CHECK(watch.frame(at(1, 0x200000, 1, false)) == W::kNone);    // the request taken
    CHECK(watch.frame(at(0, 0x300000, 0, false)) == W::kLoaded);  // another card's game data in Normal loaded
    CHECK(watch.frame(at(0, 0x300000, 0, false)) == W::kNone);
    CHECK(watch.frame(at(0, 0x300000, 0, true)) == W::kNone);  // the page shows Normal
    CHECK(watch.frame(at(0, 0x300000, 1, true)) == W::kNone);  // Wide Screen set
    CHECK(watch.frame(at(0, 0x300000, 0, true)) == W::kNone);  // Normal set again: no question
    CHECK(watch.frame(at(0, 0x300000, 0, false)) == W::kNormal);
    // the same with "Save changes?" NO after Wide Screen was set: the game data's Normal kept
    W no;
    CHECK(no.frame(at(0, 0x300000, 0, false)) == W::kNone);
    CHECK(no.frame(at(0, 0x300000, 0, true)) == W::kNone);
    CHECK(no.frame(at(0, 0x300000, 1, true)) == W::kNone);
    CHECK(no.frame(at(0, 0x300000, 0, true)) == W::kNone);
    CHECK(no.frame(at(0, 0x300000, 0, false)) == W::kNormal);
    // ... and with "Save changes?" YES: the game data's Wide Screen saved, so no Normal
    W yes;
    CHECK(yes.frame(at(0, 0x300000, 0, true)) == W::kNone);
    CHECK(yes.frame(at(0, 0x300000, 1, true)) == W::kNone);
    CHECK(yes.frame(at(1, 0x300000, 1, true)) == W::kNone);
    CHECK(yes.frame(at(1, 0x300000, 1, false)) == W::kNone);
    // another card's game data with Wide Screen: the request is done
    CHECK(yes.frame(at(1, 0x400000, 1, false)) == W::kSaved);
  }
  {  // no memory card: no save time ever
    W watch;
    CHECK(watch.frame(at(0, 0, 0, false)) == W::kNone && watch.frame(at(1, 0, 1, false)) == W::kNone);
    CHECK(watch.frame(at(1, 0, 1, true)) == W::kNone && watch.frame(at(1, 0, 0, true)) == W::kNone);
    CHECK(watch.frame(at(1, 0, 0, true)) == W::kNone);
    CHECK(watch.frame(at(0, 0, 0, true)) == W::kNone && watch.frame(at(0, 0, 0, false)) == W::kNormal);
  }
}

// The other graphics options (0.4.0; docs/SETTINGS.md "Graphics"): every new key's default (as 0.3.0 drew), names,
// ranges and clamping, unknown values (a warning, the default), a settings.ini of 0.3.0 (its exact text,
// tests/app/settings_v030.ini) loading with all its values and the new defaults, round trips, the scaling mode of the
// two scaling keys, and the command-line switches / input script commands (settings::run_options).
static void test_v040() {
  const st::Settings d;
  CHECK(d.version == st::kVersion);  // new keys take their defaults in older files
  CHECK(d.linear_filter && d.scaling_filter == st::kScaleBilinear && st::scaling_mode(d) == st::kScalingSmooth);
  CHECK(d.sharpening == 0 && d.brightness == 0 && d.texture_sharpness == 0);
  CHECK(d.texture_filter == st::kTexFilterGame && d.anisotropic == st::kAnisoGame);
  CHECK(d.shadow_quality == st::kShadowNormal && d.console_colour == st::kConsoleColourOff);
  const std::string td = st::to_text(d);
  for (const char* line : {"\nscaling_filter = bilinear\n", "\nsharpening = 0\n", "\ntexture_filter = game\n",
                           "\ntexture_sharpness = 0\n", "\nanisotropic = game\n", "\nshadow_quality = normal\n",
                           "\nbrightness = 0\n", "\nconsole_colour = off\n"})
    CHECK(td.find(line) != std::string::npos && td.find("[graphics]") < td.find(line) &&
          td.find(line) < td.find("[audio]"));
  // every new key: [graphics], applies at once, its kind, names and range
  struct Key {
    const char* key;
    st::Field::Kind kind;
    int min, max;  // kInt
    std::vector<std::string> names;
  };
  const Key keys[] = {
      {"scaling_filter", st::Field::kChoice, 0, 0, {"bilinear", "area"}},
      {"sharpening", st::Field::kInt, 0, 100, {}},
      {"texture_filter", st::Field::kChoice, 0, 0, {"game", "bilinear", "nearest"}},
      {"texture_sharpness", st::Field::kInt, -8, 8, {}},
      {"anisotropic", st::Field::kChoice, 0, 0, {"game", "1x", "2x", "4x", "8x", "16x"}},
      {"shadow_quality", st::Field::kChoice, 0, 0, {"normal", "high", "very_high"}},
      {"brightness", st::Field::kInt, -50, 50, {}},
      {"console_colour", st::Field::kChoice, 0, 0, {"off", "on"}},
  };
  for (const Key& k : keys) {
    const st::Field* f = st::find_field("graphics", k.key);
    CHECK(f && f->kind == k.kind && f->apply == st::Apply::Live);
    if (!f) continue;
    if (k.kind == st::Field::kInt) CHECK(f->min == k.min && f->max == k.max);
    CHECK(f->name_count == (int)k.names.size());
    for (int i = 0; i < f->name_count && i < (int)k.names.size(); i++) CHECK(k.names[i] == f->names[i]);
  }
  CHECK(st::aniso_count(st::kAnisoGame) == 0 && st::aniso_count(st::kAniso1x) == 1 &&
        st::aniso_count(st::kAniso16x) == 16 && st::aniso_count(99) == 0);
  CHECK(st::shadow_scale(st::kShadowNormal) == 1 && st::shadow_scale(st::kShadowHigh) == 2 &&
        st::shadow_scale(st::kShadowVeryHigh) == 4);
  // names in any case, numbers clamped to their ranges, unknown names: the default with a warning
  {
    std::vector<std::string> w;
    const st::Settings r = st::from_text(
        "[graphics]\nscaling_filter = AREA\nsharpening = 250\ntexture_filter = Nearest\ntexture_sharpness = -12\n"
        "anisotropic = 16X\nshadow_quality = very_high\nbrightness = 51\nconsole_colour = ON\n",
        &w);
    CHECK(w.empty());
    CHECK(r.scaling_filter == st::kScaleArea && r.sharpening == 100 && r.texture_filter == st::kTexFilterNearest);
    CHECK(r.texture_sharpness == -8 && r.anisotropic == st::kAniso16x && r.shadow_quality == st::kShadowVeryHigh);
    CHECK(r.brightness == 50 && r.console_colour == st::kConsoleColourOn);
    std::vector<std::string> w2;
    const st::Settings b = st::from_text(
        "[graphics]\nscaling_filter = bicubic\nsharpening = lots\ntexture_filter = trilinear\n"
        "texture_sharpness = 0.5\nanisotropic = 32x\nshadow_quality = ultra\nbrightness = +\n"
        "console_colour = 8bit\n",
        &w2);
    CHECK(w2.size() == 8);
    CHECK(same(b, d));  // every one the default
  }
  // a settings.ini of 0.3.0 (its exact text, made by 0.3.0's to_text): every value of it kept, the new keys' defaults
  {
    std::vector<uint8_t> bytes;
    CHECK(storage::read_all(storage::from_utf8(FZGX_SETTINGS_V030), bytes) && !bytes.empty());
    const std::string text(bytes.begin(), bytes.end());
    CHECK(text.find("sharpening") == std::string::npos && text.find("edge_smoothing = msaa4") != std::string::npos);
    std::vector<std::string> w;
    const st::Settings o = st::from_text(text, &w);
    CHECK(w.empty() && o.extra.empty());
    CHECK(!o.show_launcher && o.disc == "D:/games/F-Zero GX (USA).ciso" && o.window_mode == st::kBorderless);
    CHECK(o.window_width == 2560 && o.window_height == 1080 && o.internal_scale == 3 && !o.vsync);
    CHECK(!o.linear_filter && o.stretch && o.edge_smoothing == st::kEdgeMsaa4 && o.post_smoothing == st::kPostSmaa);
    CHECK(o.aspect_ratio == "21:9" && o.hud_position == st::kHudEdges && o.frame_rate == st::kFrameRateUnlocked);
    CHECK(o.frame_rate_limit == 144 && o.fps_counter && o.volume == 80 && o.older_gamepads);
    // the new keys: their defaults (sharp scaling stays sharp: the smooth filter is the default bilinear)
    CHECK(o.scaling_filter == st::kScaleBilinear && st::scaling_mode(o) == st::kScalingSharp);
    CHECK(o.sharpening == 0 && o.brightness == 0 && o.texture_sharpness == 0 && o.texture_filter == st::kTexFilterGame);
    CHECK(o.anisotropic == st::kAnisoGame && o.shadow_quality == st::kShadowNormal &&
          o.console_colour == st::kConsoleColourOff);
    // written back: every line of the 0.3.0 file is still there (keys, values, comments), plus the new keys; but for
    // version 3 (1.0.1): the version, and name_other_programs, now opt-in (off, and its comment says so)
    CHECK(!o.name_other_programs);
    const std::string t = st::to_text(o);
    CHECK(t.find("\nversion = 3\n") != std::string::npos && t.find("\nname_other_programs = 0\n") != std::string::npos);
    size_t from = 0, lines = 0, missing = 0;
    while (from < text.size()) {
      size_t end = text.find('\n', from);
      if (end == std::string::npos) end = text.size();
      const std::string line = text.substr(from, end - from);
      const bool changed_in_v3 = line == "version = 2" || line == "name_other_programs = 1" ||
                                 line.rfind("; 1: the session log's stall lines", 0) == 0;
      if (!line.empty() && !changed_in_v3 && t.find(line + "\n") == std::string::npos) {
        std::fprintf(stderr, "a line of the 0.3.0 file is not written back: %s\n", line.c_str());
        missing++;
      }
      lines++;
      from = end + 1;
    }
    CHECK(lines > 60 && missing == 0);
    CHECK(t.find("\nsharpening = 0\n") != std::string::npos && same(st::from_text(t), o));
    // and a file of this version read by 0.3.0 keeps the new keys as unknown ones: here, unknown keys of [graphics]
    // stay (settings.h "Extra")
    const st::Settings n = st::from_text("[graphics]\nsharpening = 40\nfuture_option = 3\n");
    CHECK(n.sharpening == 40 && n.extra.size() == 1 && st::to_text(n).find("future_option = 3\n") != std::string::npos);
  }
  // a round trip of every new key changed
  {
    st::Settings c;
    c.scaling_filter = st::kScaleArea;
    c.sharpening = 60;
    c.texture_filter = st::kTexFilterBilinear;
    c.texture_sharpness = -3;
    c.anisotropic = st::kAniso8x;
    c.shadow_quality = st::kShadowHigh;
    c.brightness = -15;
    c.console_colour = st::kConsoleColourOn;
    std::vector<std::string> w;
    const st::Settings r = st::from_text(st::to_text(c), &w);
    CHECK(w.empty() && same(r, c));
    CHECK(r.scaling_filter == st::kScaleArea && r.sharpening == 60 && r.texture_filter == st::kTexFilterBilinear);
    CHECK(r.texture_sharpness == -3 && r.anisotropic == st::kAniso8x && r.shadow_quality == st::kShadowHigh);
    CHECK(r.brightness == -15 && r.console_colour == st::kConsoleColourOn);
    CHECK(st::restart_needed(d, c).empty());  // all live
  }
  // the scaling mode of the two keys
  {
    st::Settings m;
    st::set_scaling_mode(m, st::kScalingArea);
    CHECK(m.linear_filter && m.scaling_filter == st::kScaleArea && st::scaling_mode(m) == st::kScalingArea);
    st::set_scaling_mode(m, st::kScalingSharp);
    CHECK(!m.linear_filter && m.scaling_filter == st::kScaleArea && st::scaling_mode(m) == st::kScalingSharp);
    st::set_scaling_mode(m, st::kScalingSmooth);
    CHECK(m.linear_filter && m.scaling_filter == st::kScaleBilinear && st::scaling_mode(m) == st::kScalingSmooth);
  }
  // the command-line switches and input script commands: one per option, values by name or number in range
  {
    const auto& ro = st::run_options();
    CHECK(ro.size() == 8);
    for (const st::RunOption& o : ro) {
      CHECK(std::string(o.option) == std::string("--") + o.command);
      CHECK(!*o.key || st::find_field("graphics", o.key) != nullptr);
    }
    auto find = [&ro](const char* option) -> const st::RunOption* {
      for (const st::RunOption& o : ro)
        if (std::string(option) == o.option) return &o;
      return nullptr;
    };
    const st::RunOption* scaling = find("--scaling");
    const st::RunOption* sharp = find("--sharpening");
    const st::RunOption* bright = find("--brightness");
    const st::RunOption* aniso = find("--anisotropic");
    const st::RunOption* shadow = find("--shadow-quality");
    CHECK(scaling && sharp && bright && aniso && shadow && find("--texture-filter") && find("--texture-sharpness") &&
          find("--console-colour"));
    if (scaling && sharp && bright && aniso && shadow) {
      int v = -1;
      CHECK(st::parse_run_option(*scaling, "area", v) && v == st::kScalingArea);
      CHECK(st::parse_run_option(*scaling, "Sharp", v) && v == st::kScalingSharp);
      CHECK(!st::parse_run_option(*scaling, "bicubic", v));
      CHECK(st::run_option_values(*scaling) == "smooth, area or sharp");
      CHECK(st::parse_run_option(*sharp, "60", v) && v == 60 && !st::parse_run_option(*sharp, "101", v));
      CHECK(!st::parse_run_option(*sharp, "-5", v) && !st::parse_run_option(*sharp, "6x", v));
      CHECK(st::parse_run_option(*bright, "-50", v) && v == -50 && !st::parse_run_option(*bright, "-51", v));
      CHECK(st::run_option_values(*bright) == "-50..50" && st::run_option_name(*bright, -5) == "-5");
      CHECK(st::parse_run_option(*aniso, "16x", v) && v == st::kAniso16x && st::run_option_name(*aniso, v) == "16x");
      CHECK(st::parse_run_option(*shadow, "very_high", v) && v == st::kShadowVeryHigh);
      CHECK(st::run_option_values(*shadow) == "normal, high or very_high");
      st::Settings x;
      st::set_run_option(*scaling, x, st::kScalingArea);
      st::set_run_option(*sharp, x, 35);
      st::set_run_option(*shadow, x, st::kShadowHigh);
      CHECK(st::scaling_mode(x) == st::kScalingArea && x.sharpening == 35 && x.shadow_quality == st::kShadowHigh);
      CHECK(st::run_option_value(*scaling, x) == st::kScalingArea && st::run_option_value(*sharp, x) == 35);
      CHECK(st::run_option_value(*bright, x) == 0);
    }
  }
}

int main() {
  test_defaults_and_round_trip();
  test_validation();
  test_versions();
  test_restart_and_fields();
  test_files();
  test_wide_screen_request();
  test_v040();
  if (failures)
    std::fprintf(stderr, "%d check(s) failed\n", failures);
  else
    std::printf("settings: all checks passed\n");
  return failures ? 1 : 0;
}
