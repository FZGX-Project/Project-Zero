// The launcher's loop in the window and its headless development dumps (launcher.h, docs/SETTINGS.md).
#include "launcher.h"

#include <imgui.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>

#include "card/storage.h"
#include "render.h"
#include "ui.h"

namespace fzgx::app::ui {

namespace fs = std::filesystem;
namespace storage = fzgx::port::storage;

void load_all(const std::string& save_dir, settings::Settings& app, pad::Settings& pad, card::SlotSettings& slots) {
  std::vector<std::string> warnings;
  const std::string path = settings::file_path(save_dir);
  if (!settings::load(path, app, &warnings)) app = settings::Settings{};
  for (const std::string& w : warnings) std::printf("%s (%s)\n", w.c_str(), path.c_str());
  pad::default_settings(pad);
  pad::load_settings(pad, storage::to_utf8(storage::from_utf8(save_dir) / "input.ini"));
  pad::sanitize(pad);
  slots = card::SlotSettings{};
  card::load_slot_settings(save_dir, slots);
}

namespace {

// FZGX_LAUNCHER_TEST=script:FILE (launcher.h): the script's lines and the next one to run, kept for the launcher's next
// opening in the same run.
struct TestScript {
  std::string path;
  std::vector<std::string> lines;
  size_t next = 0;
  bool loaded = false;
};
TestScript g_test_script;

bool read_lines(const std::string& path, std::vector<std::string>& lines) {
  std::ifstream f(storage::from_utf8(path));
  if (!f) return false;
  std::string line;
  while (std::getline(f, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    lines.push_back(line);
  }
  return true;
}

// The launcher driven by the test script in the (hidden) window: every frame is presented as the launcher's loop does.
LauncherResult run_test_script(SettingsUi& screen, const std::string& path) {
  TestScript& t = g_test_script;
  if (!t.loaded || t.path != path) {
    t = TestScript{path, {}, 0, true};
    if (!read_lines(path, t.lines)) {
      std::fprintf(stderr, "launcher: cannot read the test script %s\n", path.c_str());
      return LauncherResult::Quit;
    }
  }
  UiScript script(screen, screen.env().save_dir, screen.env().save_dir);
  LauncherResult result = LauncherResult::Quit;
  script.on_action = [&](SettingsUi::Action a) {
    result = a == SettingsUi::Action::Start ? LauncherResult::Start : LauncherResult::Quit;
    script.stop = true;
  };
  script.after_frame = [&script] {
    SDL_Event e;
    while (SDL_PollEvent(&e))
      if (e.type == SDL_EVENT_QUIT) script.stop = true;
    render::present(true);
  };
  if (!script.run_lines(t.lines, t.next, path)) std::printf("launcher: the test script %s FAILED\n", path.c_str());
  return result;
}

}  // namespace

LauncherResult run_launcher(SDL_Window* window, SettingsUi& screen, int test_frames, bool test_start,
                            const std::string& test_script) {
  screen.on_live_change = [window](const settings::Settings& before, const settings::Settings& after) {
    apply_live(window, before, after);  // the picture's settings show at once on the launcher's black picture too
  };
  LauncherResult result = LauncherResult::Quit;
  bool done = false;
  int frames = 0;
  std::printf("launcher: open\n");  // the session log shows whether the launcher came up
  std::fflush(stdout);
  if (!test_script.empty()) {  // development: FZGX_LAUNCHER_TEST=script:FILE
    result = run_test_script(screen, test_script);
    done = true;
  }
  auto last = std::chrono::steady_clock::now();
  while (!done) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
        done = true;
        continue;
      }
      if (e.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) render::on_window_resized();
      if (screen.handle_event(e)) continue;
      // the fullscreen key works here too: window <-> borderless fullscreen (in the launcher always borderless; the
      // game's key switches to the fullscreen mode chosen on the Graphics page, game_menu.cpp)
      if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && (int)e.key.scancode == screen.app().key_fullscreen &&
          screen.app().key_fullscreen != 0) {
        const settings::Settings before = screen.app();
        screen.app().window_mode =
            before.window_mode == settings::kWindowed ? settings::kBorderless : settings::kWindowed;
        apply_window(window, screen.app());
        continue;
      }
      ui::process_event(e);
    }
    if (done) break;
    const SDL_WindowFlags flags = SDL_GetWindowFlags(window);
    if ((flags & SDL_WINDOW_MINIMIZED) || ((flags & SDL_WINDOW_HIDDEN) && test_frames <= 0)) {
      SDL_Delay(30);
      continue;
    }
    ui::begin_frame();
    screen.draw();
    ui::end_frame();
    render::present(true);  // a black picture with the UI over it
    SettingsUi::Action action = screen.take_action();
    if (test_frames > 0 && ++frames >= test_frames)
      action = test_start ? SettingsUi::Action::Start : SettingsUi::Action::Quit;
    switch (action) {
      case SettingsUi::Action::Start:
        result = LauncherResult::Start;
        done = true;
        break;
      case SettingsUi::Action::Quit:
        done = true;
        break;
      default:
        break;
    }
    // without vertical sync the presents do not wait: keep the launcher near 120 pictures a second
    const auto next = last + std::chrono::microseconds(8333);
    const auto now = std::chrono::steady_clock::now();
    if (now < next) std::this_thread::sleep_for(next - now);
    last = std::max(now, next);
  }
  std::string error;
  if (!screen.save_all(error)) std::fprintf(stderr, "launcher: %s\n", error.c_str());
  std::printf("launcher: %s\n", result == LauncherResult::Start ? "start the game" : "quit");
  return result;
}

// ---- development dumps and UI scripts
// -----------------------------------------------------------------------------------------------

UiScript::UiScript(SettingsUi& screen, std::string dump_dir, std::string save_dir)
    : screen_(screen), dump_dir_(std::move(dump_dir)), save_dir_(std::move(save_dir)) {}

void UiScript::frame() {
  ui::begin_frame();
  screen_.draw();
  ui::end_frame();
  if (after_frame) after_frame();
  const SettingsUi::Action a = screen_.take_action();
  if (a == SettingsUi::Action::None) return;
  if (on_action) {
    on_action(a);
    return;
  }
  std::printf("ui-dump: action %s\n", a == SettingsUi::Action::Start  ? "start"
                                      : a == SettingsUi::Action::Quit ? "quit"
                                                                      : "restart");
}

bool UiScript::dump(const std::string& name) {
  frame();  // the draw data of a complete frame
  std::vector<uint8_t> rgba;
  int w = 0, h = 0;
  if (!render::render_overlay_rgba(ImGui::GetDrawData(), rgba, w, h)) {
    std::fprintf(stderr, "ui-dump: the UI could not be drawn\n");
    return false;
  }
  std::error_code ec;
  fs::create_directories(storage::from_utf8(dump_dir_), ec);
  const std::string path = storage::to_utf8(storage::from_utf8(dump_dir_) / (name + ".png"));
  if (!render::write_png(path, rgba.data(), w, h)) {
    std::fprintf(stderr, "ui-dump: cannot write %s\n", path.c_str());
    return false;
  }
  std::printf("ui-dump: %s (%dx%d)\n", path.c_str(), w, h);
  return true;
}

// the window's events for a key: to the settings screen (captures, the test view) and to ImGui (navigation)
void UiScript::key(SDL_Scancode sc, bool down) {
  SDL_Event e{};
  e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
  e.key.scancode = sc;
  e.key.down = down;
  if (on_key && on_key(e)) return;
  if (!screen_.handle_event(e)) ui::headless_key(sc, down);
}

bool UiScript::click_at(float x, float y) {
  ui::headless_mouse(x, y, false);
  frame();
  ui::headless_mouse(x, y, true);
  frame();
  ui::headless_mouse(x, y, false);
  frame();
  return true;
}

// The middle of the widget the UI tagged `name` (ui::tag), in view.
bool UiScript::find_widget(const std::string& name, float& x, float& y) {
  // a frame first: a popup opened by the last click is hidden in its first frame (ImGui sizes it), its widgets are
  // where they show from the next one
  frame();
  float x0, y0, x1, y1;
  if (!ui::tagged_rect(name, x0, y0, x1, y1)) {
    std::fprintf(stderr, "ui-dump: no widget named %s\n", name.c_str());
    return false;
  }
  // a widget of the page (named "<page>.", or a form row's label "row:<label>") outside the page's visible part (a
  // small window, a big UI scale): the page scrolls to it first, as the player would (not while a list or question is
  // open: its items are where they are)
  float v0, v1, v2, v3;
  const bool of_page =
      name.rfind(std::string(SettingsUi::page_name(screen_.page())) + ".", 0) == 0 || name.rfind("row:", 0) == 0;
  if (of_page && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) && ui::tagged_rect("page.view", v0, v1, v2, v3) &&
      (y0 < v1 || y1 > v3)) {
    screen_.scroll_page((y0 + y1) * 0.5f - (v1 + v3) * 0.5f);
    frame();  // the scroll is asked for
    frame();  // ... and the widgets are drawn where it put them
    if (!ui::tagged_rect(name, x0, y0, x1, y1)) return false;
  }
  x = (x0 + x1) * 0.5f;
  y = (y0 + y1) * 0.5f;
  return true;
}

bool UiScript::run_line(const std::string& line) {
  std::istringstream in(line);
  std::string cmd;
  in >> cmd;
  if (cmd.empty() || cmd[0] == '#') return true;
  if (extra) {
    std::string rest;
    std::getline(in >> std::ws, rest);
    const int r = extra(cmd, rest);
    if (r >= 0) return r != 0;
    in.clear();
    in.str(line);
    in >> cmd;
  }
  if (cmd == "size") {
    int w = 0, h = 0;
    in >> w >> h;
    ui::set_headless_size(w, h);
    return w > 0 && h > 0;
  }
  if (cmd == "page") {
    std::string name;
    in >> name;
    for (int p = 0; p < (int)SettingsUi::Page::Count; p++)
      if (name == SettingsUi::page_name((SettingsUi::Page)p)) {
        screen_.set_page((SettingsUi::Page)p);
        frame();
        return true;
      }
    return false;
  }
  if (cmd == "frames") {
    int n = 1;
    in >> n;
    for (int i = 0; i < n; i++) frame();
    return true;
  }
  if (cmd == "click") {
    std::string a, b;
    in >> a >> b;
    if (!b.empty()) return click_at(std::stof(a), std::stof(b));
    float x = 0, y = 0;
    return find_widget(a, x, y) && click_at(x, y);
  }
  if (cmd == "mouse-down") {  // the button pressed on the widget and held (a slider dragged) until "mouse-up"
    std::string name;
    in >> name;
    if (!find_widget(name, held_x_, held_y_)) return false;
    ui::headless_mouse(held_x_, held_y_, false);
    frame();
    ui::headless_mouse(held_x_, held_y_, true);
    frame();
    frame();  // (the widget is active from the press on; what follows its first frame sees it so)
    return true;
  }
  if (cmd == "mouse-up") {
    ui::headless_mouse(held_x_, held_y_, false);
    frame();
    return true;
  }
  if (cmd == "status") {  // the bottom bar's status line shows TEXT (its layout at every length)
    std::string text;
    std::getline(in >> std::ws, text);
    screen_.set_status(text);
    frame();
    return true;
  }
  if (cmd == "hover") {  // the mouse rests on the widget (its tooltip shows after ImGui's delay)
    // (the rest of the line: a form row's label "row:<label>" has spaces)
    std::string name;
    std::getline(in >> std::ws, name);
    const int frames = 40;  // (ImGui's tooltip delay at 60 frames a second, and some more)
    float x = 0, y = 0;
    if (!find_widget(name, x, y)) return false;
    for (int i = 0; i < frames; i++) {
      ui::headless_mouse(x, y, false);
      frame();
    }
    return true;
  }
  if (cmd == "key" || cmd == "hold" || cmd == "release") {
    std::string name;
    std::getline(in >> std::ws, name);
    const SDL_Scancode sc = SDL_GetScancodeFromName(name.c_str());
    if (sc == SDL_SCANCODE_UNKNOWN) {
      std::fprintf(stderr, "ui-dump: unknown key %s\n", name.c_str());
      return false;
    }
    if (cmd != "release") key(sc, true);
    frame();
    if (cmd != "hold") key(sc, false), frame();
    return true;
  }
  if (cmd == "text") {
    std::string text;
    std::getline(in >> std::ws, text);
    ui::headless_text(text);
    frame();
    return true;
  }
  if (cmd == "dump") {
    std::string name;
    in >> name;
    return !name.empty() && dump(name);
  }
  if (cmd == "save") {
    std::string error;
    if (!screen_.save_all(error)) std::fprintf(stderr, "ui-dump: %s\n", error.c_str());
    return error.empty();
  }
  if (cmd == "expect-file") {
    std::string file, text;
    in >> file;
    std::getline(in >> std::ws, text);
    std::vector<uint8_t> bytes;
    storage::read_all(storage::from_utf8(save_dir_) / storage::from_utf8(file), bytes);
    const bool ok = std::string(bytes.begin(), bytes.end()).find(text) != std::string::npos;
    std::printf("ui-dump: expect %s contains \"%s\": %s\n", file.c_str(), text.c_str(), ok ? "ok" : "FAILED");
    if (!ok) failures++;
    return true;
  }
  if (cmd == "wait-idle") {  // an extraction or the restore walk runs: frames until it has finished
    int n = 6000;
    in >> n;
    for (int i = 0; i < n && screen_.busy(); i++) {
      SDL_Delay(5);
      frame();
    }
    frame();
    return !screen_.busy();
  }
  if (cmd == "expect-ready") {
    int want = 0;
    in >> want;
    const bool ok = screen_.data_ready() == (want != 0);
    std::printf("ui-dump: expect game data ready %d: %s\n", want, ok ? "ok" : "FAILED");
    if (!ok) failures++;
    return true;
  }
  if (cmd == "expect-capturing") {
    int want = 0;
    in >> want;
    const bool ok = screen_.capturing() == (want != 0);
    std::printf("ui-dump: expect capturing %d: %s\n", want, ok ? "ok" : "FAILED");
    if (!ok) failures++;
    return true;
  }
  if (cmd == "expect-restart") {  // settings that apply at the next start were changed (the graphics API, the data)
    int want = 0;
    in >> want;
    const bool ok = screen_.restart_pending() == (want != 0);
    std::printf("ui-dump: expect restart %d: %s\n", want, ok ? "ok" : "FAILED");
    if (!ok) failures++;
    return true;
  }
  if (cmd == "expect-backend") {  // the Graphics page's choice of the graphics API
    std::string want;
    in >> want;
    const std::string is = screen_.app().backend == settings::kBackendOpenGL ? "opengl" : "vulkan";
    const bool ok = is == want;
    std::printf("ui-dump: expect graphics API choice %s: %s\n", want.c_str(),
                ok ? "ok" : ("FAILED (" + is + ")").c_str());
    if (!ok) failures++;
    return true;
  }
  if (cmd == "expect-api") {  // the API the renderer runs now
    std::string want;
    in >> want;
    const std::string is = render::backend_name();
    const bool ok = is == want;
    std::printf("ui-dump: expect graphics API in use %s: %s\n", want.c_str(),
                ok ? "ok" : ("FAILED (" + is + ")").c_str());
    if (!ok) failures++;
    return true;
  }
  if (cmd == "expect-notice") {  // the graphics API notice (a fallback, a failed switch) contains the text
    std::string text;
    std::getline(in >> std::ws, text);
    const std::string& notice = screen_.env().backend_notice;
    const bool ok = !text.empty() && notice.find(text) != std::string::npos;
    std::printf("ui-dump: expect notice \"%s\": %s\n", text.c_str(),
                ok ? "ok" : ("FAILED (\"" + notice + "\")").c_str());
    if (!ok) failures++;
    return true;
  }
  if (cmd == "expect-audio-notice") {  // the Audio page's line under Output device contains the text ("none": no line)
    std::string text;
    std::getline(in >> std::ws, text);
    const std::string notice = screen_.audio_device_notice();
    const bool ok = text == "none" ? notice.empty() : !text.empty() && notice.find(text) != std::string::npos;
    std::printf("ui-dump: expect audio notice \"%s\": %s\n", text.c_str(),
                ok ? "ok" : ("FAILED (\"" + notice + "\")").c_str());
    if (!ok) failures++;
    return true;
  }
  if (cmd == "expect-page") {  // the page shown
    std::string want;
    in >> want;
    const std::string is = SettingsUi::page_name(screen_.page());
    const bool ok = is == want;
    std::printf("ui-dump: expect page %s: %s\n", want.c_str(), ok ? "ok" : ("FAILED (" + is + ")").c_str());
    if (!ok) failures++;
    return true;
  }
  // The virtual gamepad of FZGX_TEST_VIRTUAL_PAD (pad/host_gamepads.h; the launcher's test mode in a window): "pad
  // NAME" presses a button and lets it go (SDL's names: a, b, x, y, back, start, dpup, dpdown, dpleft, dpright, ...),
  // "pad-hold NAME" / "pad-release NAME" one half of it. Each half waits until the input thread's snapshot has the
  // change (at most 1 s; a slow update of the gamepad holds it up), then draws one frame, whose gamepad navigation reads
  // it (ui.cpp). No frames meanwhile: "pad" is then one frame with the button down, never a held button that ImGui's
  // navigation repeats (a release held up by a slow update made two or three moves of one press).
  if (cmd == "pad" || cmd == "pad-hold" || cmd == "pad-release") {
    std::string name;
    std::string number;  // the virtual gamepad (FZGX_TEST_VIRTUAL_PAD=2 attaches two: "pad a 2" presses the second's A)
    in >> name >> number;
    const int which = number.empty() ? 1 : std::atoi(number.c_str());
    const SDL_GamepadButton b = SDL_GetGamepadButtonFromString(name.c_str());
    if (b == SDL_GAMEPAD_BUTTON_INVALID) {
      std::fprintf(stderr, "ui-dump: unknown gamepad button %s\n", name.c_str());
      return false;
    }
    auto change = [&](bool down) {
      if (!pad::host::test_pad_button(b, down, which - 1)) {
        std::fprintf(stderr, "ui-dump: no test gamepad %d (FZGX_TEST_VIRTUAL_PAD)\n", which);
        return false;
      }
      const uint64_t until = SDL_GetTicks() + 1000;
      while (SDL_GetTicks() < until) {
        pad::host::refresh();  // (main thread: as the UI's frame does)
        if (pad::host::button(pad::host::test_pad_id(which - 1), b) == down) {
          frame();  // (the frame's UI reads the snapshot: seen before, so the UI has it)
          return true;
        }
        SDL_Delay(1);
      }
      std::fprintf(stderr, "ui-dump: test gamepad %d's %s did not change within 1 s (%d gamepads open)\n", which,
                   name.c_str(), (int)pad::host::refresh().size());
      return false;
    };
    if (cmd != "pad-release" && !change(true)) return false;
    if (cmd != "pad-hold" && !change(false)) return false;
    return true;
  }
  if (cmd == "expect-smooth") {  // N frames, none longer than MS ms (the UI never waits for SDL's gamepads)
    int n = 0, ms = 0;
    in >> n >> ms;
    int64_t longest = 0;
    for (int i = 0; i < n; i++) {
      const uint64_t t0 = SDL_GetTicksNS();
      frame();
      longest = std::max(longest, (int64_t)(SDL_GetTicksNS() - t0));
    }
    const bool ok = n > 0 && longest <= (int64_t)ms * 1'000'000;
    std::printf("ui-dump: expect %d frames of at most %d ms each: %s (the longest %.1f ms)\n", n, ms,
                ok ? "ok" : "FAILED", longest / 1e6);
    if (!ok) failures++;
    return true;
  }
  std::fprintf(stderr, "ui-dump: unknown command %s\n", cmd.c_str());
  return false;
}

bool UiScript::run_lines(const std::vector<std::string>& lines, size_t& next, const std::string& name) {
  frame();
  while (!stop && next < lines.size()) {
    const std::string& line = lines[next++];
    if (!run_line(line)) {
      std::fprintf(stderr, "ui-dump: %s:%zu: failed: %s\n", name.c_str(), next, line.c_str());
      return false;
    }
  }
  return failures == 0;
}

bool UiScript::run_file(const std::string& path) {
  std::vector<std::string> lines;
  if (!read_lines(path, lines)) {
    std::fprintf(stderr, "ui-dump: cannot read %s\n", path.c_str());
    return false;
  }
  size_t next = 0;
  return run_lines(lines, next, path);
}

int run_ui_dump(const DumpOptions& o) {
  render::Config rc;
  rc.headless = true;
  if (o.opengl) rc.backend = render::BackendKind::OpenGL;
  if (!render::init(nullptr, rc)) return 1;
  ui::set_headless_size(o.width, o.height);
  if (!ui::init(nullptr)) return 1;
  settings::Settings app;
  pad::Settings pad;
  card::SlotSettings slots;
  load_all(o.save_dir, app, pad, slots);
  SettingsUi::Env env;
  env.save_dir = o.save_dir;
  env.default_data_dir = o.default_data_dir;
  env.program = o.program;
  env.backend_in_use = o.opengl ? settings::kBackendOpenGL : settings::kBackendVulkan;
  int code = 0;
  {
    SettingsUi screen(env, app, pad, slots);
    UiScript script(screen, o.dir, o.save_dir);
    if (o.script.empty()) {
      for (int p = 0; p < (int)SettingsUi::Page::Count && code == 0; p++) {
        screen.set_page((SettingsUi::Page)p);
        for (int i = 0; i < 3; i++) script.frame();  // layout settles (tables, auto-sized windows)
        if (!script.dump(std::string("launcher_") + SettingsUi::page_name((SettingsUi::Page)p))) code = 1;
      }
    } else if (!script.run_file(o.script)) {
      code = 1;
    }
  }
  ui::shutdown();
  render::shutdown();
  return code;
}

}  // namespace fzgx::app::ui
