// The in-game menu (game_menu.h, docs/SETTINGS.md "The in-game menu").
#include "game_menu.h"

#include <imgui.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <thread>
#include <utility>

#include "audio/audio_port.h"
#include "card/backup.h"
#include "card/card_internal.h"
#include "card/storage.h"
#include "crash.h"
#include "diag.h"
#include "extract.h"
#include "fps_counter.h"
#include "frame_pacer.h"
#include "launcher.h"
#include "menu_combo.h"
#include "pad/host_gamepads.h"
#include "pad/pad_internal.h"
#include "port.h"
#include "render.h"
#include "settings_ui.h"
#include "stall_marker.h"
#include "ui.h"
#include "vi/vi_port.h"

namespace fzgx::app::ui {

namespace {

namespace fs = std::filesystem;
namespace storage = fzgx::port::storage;
using settings::Settings;

enum class Result { Back, Quit, Restart };

struct State {
  bool ready = false;
  GameMenuSetup setup;
  Settings started;  // what the program started with (restart notes, Restart now)
  Settings run;      // this run's settings now
  // (also set by the stall catcher's watchdog thread: game_menu_request_open)
  std::atomic<bool> open_requested{false};
  std::string script;  // development: the UI script of the next opening
  void (*pause_hook)(bool) = nullptr;
  int fullscreen_mode = settings::kBorderless;  // the fullscreen key's mode (the last non-window mode chosen)
  bool restart = false;                         // Restart now: start the program again at its end
  std::vector<std::string> restart_args;
  MenuCombo combo;  // the gamepad combination (menu_combo.h): every event of the game's pump and of the menu's loop
  // development "!not-in-front=N" (game_menu_simulate_not_in_front): the checks of the simulated absence still to come,
  // and with Keep running whether its start was said
  int away_test = 0;
  bool away_test_said = false;
};
State g;

// The data folder of `s` as SettingsUi::data_dir() makes it (relative folders are next to the program).
std::string data_dir_of(const Settings& s) {
  if (s.data_dir.empty()) return g.setup.default_data_dir;
  const fs::path p = storage::from_utf8(s.data_dir);
  if (p.is_absolute() || g.setup.default_data_dir.empty()) return s.data_dir;
  return storage::to_utf8(storage::from_utf8(g.setup.default_data_dir).parent_path() / p);
}

// What settings.ini gets: the file's values of the options the command line set for this run, unless the player
// changed them (as the launcher saves).
void keep_command_line(Settings& s) {
  if (g.setup.data_given && s.data_dir == g.started.data_dir) s.data_dir = g.setup.file.data_dir;
  if (g.setup.disc_given && s.disc == g.started.disc) s.disc = g.setup.file.disc;
  if (g.setup.scale_given && s.internal_scale == g.started.internal_scale)
    s.internal_scale = g.setup.file.internal_scale;
  if (g.setup.fullscreen_given && s.window_mode == g.started.window_mode) s.window_mode = g.setup.file.window_mode;
  if (g.setup.aspect_given && s.aspect_ratio == g.started.aspect_ratio) s.aspect_ratio = g.setup.file.aspect_ratio;
  if (g.setup.hud_given && s.hud_position == g.started.hud_position) s.hud_position = g.setup.file.hud_position;
  if (g.setup.frame_rate_given && s.frame_rate == g.started.frame_rate) s.frame_rate = g.setup.file.frame_rate;
  if (g.setup.frame_limit_given && s.frame_rate_limit == g.started.frame_rate_limit)
    s.frame_rate_limit = g.setup.file.frame_rate_limit;
  if (g.setup.backend_given && s.backend == g.started.backend) s.backend = g.setup.file.backend;
  if (g.setup.edge_given && s.edge_smoothing == g.started.edge_smoothing)
    s.edge_smoothing = g.setup.file.edge_smoothing;
  if (g.setup.post_given && s.post_smoothing == g.started.post_smoothing)
    s.post_smoothing = g.setup.file.post_smoothing;
  for (size_t k = 0; k < g.setup.picture_given.size() && k < settings::run_options().size(); k++) {  // (0.4.0)
    const settings::RunOption& ro = settings::run_options()[k];
    if (g.setup.picture_given[k] && settings::run_option_value(ro, s) == settings::run_option_value(ro, g.started))
      settings::set_run_option(ro, s, settings::run_option_value(ro, g.setup.file));
  }
}

// The 0.4.0 graphics option of a command-line switch whose setting the player changed in the menu (Restart now
// leaves it out), nullptr if `x` is none or its setting is unchanged.
const settings::RunOption* changed_run_option(const std::string& x, const Settings& now) {
  for (const settings::RunOption& ro : settings::run_options())
    if (x == ro.option)
      return settings::run_option_value(ro, now) != settings::run_option_value(ro, g.started) ? &ro : nullptr;
  return nullptr;
}

void save_settings_file() {
  // headless and scripted runs never write the player's settings outside the menu (development: the frame-rate
  // counter's tests, FZGX_FPS_TEST=1, check that its hotkey's toggle is saved)
  if (!g.setup.hotkeys && !fps_counter_test_mode()) return;
  Settings s = g.run;
  keep_command_line(s);
  if (!settings::save(settings::file_path(g.setup.save_dir), s))
    std::fprintf(stderr, "menu: could not write %s\n", settings::file_path(g.setup.save_dir).c_str());
}

// The window <-> fullscreen key, as in the launcher (the mode is saved).
void toggle_fullscreen() {
  const Settings before = g.run;
  g.run.window_mode = before.window_mode == settings::kWindowed ? g.fullscreen_mode : settings::kWindowed;
  apply_live(g.setup.window, before, g.run);
  save_settings_file();
}

// The gamepad combination: the event says it completes it (the other button from the events seen and the input
// thread's snapshot: no SDL gamepad call on the game thread, whose event pump runs this; menu_combo.h)
bool menu_combo(const SDL_Event& e) { return g.combo.event(e, g.run.menu_pad_combo, fzgx::port::pad::host::button); }

// The window got a new size: the automatic internal resolution and aspect ratio follow it.
void window_resized() {
  render::on_window_resized();
  if (g.run.internal_scale == 0) render::set_internal_scale(0);
  if (settings::aspect_value(g.run.aspect_ratio) == -2.0f) apply_aspect(g.setup.window, g.run);
}

// The frame-rate counter's key (fps_counter.h): on <-> off, saved like a setting of the menu.
void toggle_fps_counter() {
  g.run.fps_counter = !g.run.fps_counter;
  fps_counter_apply(g.run);
  save_settings_file();
}

// Pauses / resumes the game around the menu and while the window is not in front (game_menu.h). At the resume
// (`on` false): `mask_held` - every host button held now reads as released until it is let go (the menu: the button
// that closed it must not reach the game; the window coming back to the front pressed nothing, so a button held through
// that pause goes on as it was); `quitting` - the program ends next (quit, restart): the sound device stays paused, so
// the sound prepared before the pause is not heard after the player closed the game.
void pause(bool on, bool mask_held = true, bool quitting = false) {
  if (on) {
    fzgx::port::set_clock_paused(true);
    fzgx::port::audio::set_paused(true);
    fzgx::port::pad::set_paused(true);
    if (g.pause_hook) g.pause_hook(true);
    fps_counter_pause(true);
    crash::wait_begin();
  } else {
    crash::wait_end();
    fps_counter_pause(false);
    if (g.pause_hook) g.pause_hook(false);
    fzgx::port::pad::set_paused(false, mask_held);
    if (!quitting) fzgx::port::audio::set_paused(false);
    fzgx::port::set_clock_paused(false);
  }
}

bool ensure_ui() {
  if (ui::initialized()) return true;
  if (!g.setup.window) ui::set_headless_size(1280, 720);
  if (!ui::init(g.setup.window)) {
    std::fprintf(stderr, "menu: the UI could not start\n");
    return false;
  }
  return true;
}

// The menu in the window until it closes.
Result run_window(SettingsUi& screen) {
  SDL_Window* window = g.setup.window;
  auto last = std::chrono::steady_clock::now();
  int test_frames = 0;  // development: FZGX_MENU_TEST=close:N / restart:N (game_menu.h)
  bool test_restart = false;
  if (const char* t = std::getenv("FZGX_MENU_TEST")) {
    if (std::sscanf(t, "restart:%d", &test_frames) == 1)
      test_restart = true;
    else if (std::sscanf(t, "close:%d", &test_frames) != 1)
      test_frames = 0;
  }
  for (int frame = 1;; frame++) {
    if (test_frames > 0 && frame > test_frames) return test_restart ? Result::Restart : Result::Back;
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      const bool combo = menu_combo(e);  // (every event: the combination's buttons are tracked, also their release)
      if (!screen.capturing()) diag::event(e);            // the session log's window events; the problem report key
      if (e.type == SDL_EVENT_QUIT) return Result::Quit;  // closing the window quits, as during the game
      if (e.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) window_resized();
      if (e.type == SDL_EVENT_WINDOW_DISPLAY_CHANGED || e.type == SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED)
        pacer::on_display_changed();  // the refresh rate for the frame rate's limit (as the game's event pump)
      if (screen.handle_event(e)) continue;  // a "press a key / button" capture, the controls' test view
      const bool free =
          !screen.asking() && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) && !ImGui::GetIO().WantTextInput;
      if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) {
        const int sc = (int)e.key.scancode;
        if ((sc == screen.app().key_menu && sc != 0) || (sc == SDL_SCANCODE_ESCAPE && free)) return Result::Back;
        if (sc == screen.app().key_fullscreen && sc != 0) {
          const Settings before = screen.app();
          screen.app().window_mode =
              before.window_mode == settings::kWindowed ? g.fullscreen_mode : settings::kWindowed;
          apply_live(window, before, screen.app());
          continue;
        }
        if (sc == screen.app().key_fps_counter && sc != 0 && fps_counter_allowed()) {  // the frame-rate counter
          const Settings before = screen.app();
          screen.app().fps_counter = !before.fps_counter;
          apply_live(window, before, screen.app());
          continue;
        }
      }
      // (Start or the combination; not while the pointer rests on the Controls page's controller picture: a button test)
      if (gamepad_closes_menu(e, combo, screen.asking(), screen.test_view_hovered())) return Result::Back;
      ui::process_event(e);
    }
    // a sound card unplugged or plugged in while the menu is open: the (paused) stream follows, the Audio page says so
    fzgx::port::audio::check_output_device();
    const SDL_WindowFlags flags = SDL_GetWindowFlags(window);
    if ((flags & SDL_WINDOW_MINIMIZED) && test_frames <= 0) {
      SDL_Delay(30);
      continue;
    }
    ui::begin_frame();
    screen.draw();
    fps_counter_draw_paused();  // the frame-rate counter stays in its corner over the menu (fps_counter.h)
    ui::end_frame();
    render::present_paused();  // the game's last picture with the menu over it
    switch (screen.take_action()) {
      case SettingsUi::Action::Start:
        return Result::Back;
      case SettingsUi::Action::Quit:
        return Result::Quit;
      case SettingsUi::Action::Restart:
        return Result::Restart;
      default:
        break;
    }
    // without vertical sync the presents do not wait: about 120 pictures a second
    const auto next = last + std::chrono::microseconds(8333);
    const auto now = std::chrono::steady_clock::now();
    if (now < next) std::this_thread::sleep_for(next - now);
    last = std::max(now, next);
  }
}

// The menu closes after a change of the anti-aliasing (or, 0.4.0, of the shadow quality with edge smoothing on): before
// the game goes on, the renderer finishes what the change started (render.h pipelines_pending: Vulkan's worker thread
// makes the new edge smoothing's and post-process smoothing's pipelines and the shadow pass's single-sample ones,
// OpenGL makes the post-process smoothing's programs). Otherwise the game thread would make the
// ones it needs itself right as the race resumes - about 40 ms each for supersampling, 271 ms for the four of FXAA and
// SMAA, when the driver's shader cache does not have them yet: the freeze players notice. At most kGraphicsWaitMs; the
// paused picture and the menu stay in the window meanwhile, with "Preparing graphics..." once the wait is longer than a
// moment (the menu greyed behind it). Nothing on the screen reacts during the wait: the menu has already applied and
// saved its settings (run_menu), so a change made now would run without being saved. Its frames take no input (no
// gamepad, the mouse away, SDL's events stay in SDL's queue for the game) and draw the menu disabled. A headless
// (scripted) menu waits the same way without drawing. OpenGL makes its programs at the first try, on this thread: a
// short pause, no notice.
constexpr int kGraphicsWaitMs = 2000;
constexpr int kGraphicsNoticeMs = 150;

void wait_for_graphics(SettingsUi& screen) {
  if (!render::pipelines_pending()) return;
  using clock = std::chrono::steady_clock;
  const auto t0 = clock::now();
  const auto ms_since = [&] {
    return (int)std::chrono::duration_cast<std::chrono::milliseconds>(clock::now() - t0).count();
  };
  bool ready = false, notice = false;
  if (!g.setup.window || !ui::initialized()) {
    ready = render::wait_pipelines_ready(kGraphicsWaitMs);
  } else {
    ui::reset_input();  // (no key or button the UI saw before counts as held)
    while (!(ready = render::wait_pipelines_ready(16)) && ms_since() < kGraphicsWaitMs) {
      SDL_PumpEvents();  // (the window stays responsive; the events wait in SDL's queue for the game)
      ui::begin_frame(false);  // no input: no gamepad, the mouse away
      // the menu as it was, disabled (nothing in it can be hovered, pressed or changed, whatever input came); greyed
      // only while the notice shows, so that a wait of a few frames does not flash it
      if (ms_since() >= kGraphicsNoticeMs) notice = true;
      ImGui::PushStyleVar(ImGuiStyleVar_DisabledAlpha, notice ? ImGui::GetStyle().DisabledAlpha : 1.0f);
      ImGui::BeginDisabled();
      screen.draw();
      ImGui::EndDisabled();
      ImGui::PopStyleVar();
      if (notice) {
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.5f),
                                ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::Begin("##preparing_graphics", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
                         ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_NoFocusOnAppearing);
        ImGui::TextUnformatted("Preparing graphics...");
        ImGui::End();
      }
      fps_counter_draw_paused();
      ui::end_frame();
      render::present_paused();
    }
  }
  std::printf("menu: %s the graphics of the new options (%d ms%s)\n", ready ? "prepared" : "stopped waiting for",
              ms_since(), notice ? "; \"Preparing graphics...\" shown" : "");
  std::fflush(stdout);
}

// Development: the UI script in the menu ("close" or Back to the game ends it; its end closes the menu too).
Result run_script(SettingsUi& screen, const std::string& path) {
  const std::string dump_dir = g.setup.dump_dir.empty() ? g.setup.save_dir : g.setup.dump_dir;
  UiScript script(screen, dump_dir, g.setup.save_dir);
  Result result = Result::Back;
  script.on_action = [&](SettingsUi::Action a) {
    result = a == SettingsUi::Action::Quit      ? Result::Quit
             : a == SettingsUi::Action::Restart ? Result::Restart
                                                : Result::Back;
    script.stop = true;
  };
  script.extra = [&](const std::string& cmd, const std::string&) {
    if (cmd != "close") return -1;
    script.stop = true;
    return 1;
  };
  if (!script.run_file(path)) std::printf("menu: the script %s FAILED\n", path.c_str());
  if (g.setup.window) render::present_paused();
  return result;
}

// The restart's command line: this run's, but without the options whose settings the player changed (the new settings
// win) and with --no-launcher when the game data is there.
std::vector<std::string> restart_command(const Settings& now) {
  std::vector<std::string> out{g.setup.program};
  const std::vector<std::string>& a = g.setup.args;
  for (size_t i = 0; i < a.size(); i++) {
    const std::string& x = a[i];
    const bool value = i + 1 < a.size();
    if (x == "--launcher" || x == "--no-launcher") continue;
    if (x == "--fullscreen" && now.window_mode != g.started.window_mode) continue;
    if ((x == "--data" && now.data_dir != g.started.data_dir) || (x == "--disc" && now.disc != g.started.disc) ||
        (x == "--scale" && now.internal_scale != g.started.internal_scale) ||
        (x == "--renderer" && now.backend != g.started.backend) ||
        (x == "--aspect" && now.aspect_ratio != g.started.aspect_ratio) ||
        ((x == "--hud-spread" || x == "--hud-position") && now.hud_position != g.started.hud_position) ||
        ((x == "--frame-rate" || x == "--frame-limit") &&
         (now.frame_rate != g.started.frame_rate || now.frame_rate_limit != g.started.frame_rate_limit)) ||
        (x == "--edge-smoothing" && now.edge_smoothing != g.started.edge_smoothing) ||
        (x == "--post-smoothing" && now.post_smoothing != g.started.post_smoothing) ||
        changed_run_option(x, now) != nullptr) {
      if (value) i++;
      continue;
    }
    out.push_back(x);
  }
  if (fzgx::data_folder_is_valid(data_dir_of(now))) out.push_back("--no-launcher");
  return out;
}

void restart_at_exit() {
  if (!g.restart || g.restart_args.empty()) return;
  if (const char* t = std::getenv("FZGX_MENU_TEST"); t && std::strcmp(t, "dry-restart") == 0) {  // development
    std::string line;
    for (const std::string& s : g.restart_args) line += " " + s;
    std::printf("menu: restart (dry run):%s\n", line.c_str());
    std::fflush(stdout);
    return;
  }
  // development: the restarted program of FZGX_MENU_TEST=restart:N closes its menu instead of restarting again
  if (const char* t = std::getenv("FZGX_MENU_TEST"); t && std::strncmp(t, "restart:", 8) == 0)
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "FZGX_MENU_TEST", (std::string("close:") + (t + 8)).c_str(), true);
  std::printf("menu: the program starts again\n");
  std::fflush(stdout);
  std::vector<const char*> argv;
  for (const std::string& s : g.restart_args) argv.push_back(s.c_str());
  argv.push_back(nullptr);
  SDL_Process* p = SDL_CreateProcess(argv.data(), false);
  if (!p) {
    std::fprintf(stderr, "menu: the program could not be started again: %s\n", SDL_GetError());
    return;
  }
  SDL_DestroyProcess(p);  // it runs on by itself
}

bool run_menu() {
  const std::string script = std::exchange(g.script, std::string());
  if (!g.setup.window && script.empty()) return true;
  // the whole visit is a deliberate wait (crash.h), its first opening's start of the UI too: the session log's stall,
  // slow-frame and frame-rate lines leave its time out
  const crash::Wait visit;
  if (!ensure_ui()) return true;
  std::printf("menu: open (the game is paused)\n");
  std::fflush(stdout);
  pause(true);
  ui::reset_input();
  Result result;
  {
    // the game waits here on purpose while the menu is open: the stall catcher's marker (stall_marker.h; the pause is
    // also a deliberate wait, crash.h)
    const fzgx::stall::Block open_menu(fzgx::stall::kInGameMenu);
    SettingsUi::Env env;
    env.window = g.setup.window;
    env.save_dir = g.setup.save_dir;
    env.default_data_dir = g.setup.default_data_dir;
    env.program = g.setup.program;
    env.game_running = true;
    env.started = &g.started;
    env.backend_in_use = g.setup.backend_in_use;
    env.backend_failed = g.setup.backend_failed;
    env.backend_notice = g.setup.backend_notice;
    card::SlotSettings slots;
    card::load_slot_settings(g.setup.save_dir, slots);  // the defaults when there is no memcard.ini
    const card::SlotSettings slots_before = slots;
    pad::Settings pads = pad::settings();
    SettingsUi screen(env, g.run, pads, slots);
    if (!g.setup.window) screen.set_page(SettingsUi::Page::Graphics);
    Settings applied = g.run;  // what is applied now
    screen.before_save = keep_command_line;
    screen.on_live_change = [&applied](const Settings&, const Settings& after) {
      apply_live(g.setup.window, applied, after);
      applied = after;
      if (after.window_mode != settings::kWindowed) g.fullscreen_mode = after.window_mode;
    };
    result = script.empty() ? run_window(screen) : run_script(screen, script);
    // closing: everything the screen changed applies and is saved
    apply_live(g.setup.window, applied, screen.app());
    g.run = screen.app();
    if (g.run.window_mode != settings::kWindowed) g.fullscreen_mode = g.run.window_mode;
    std::string error;
    if (!screen.save_all(error)) std::fprintf(stderr, "menu: %s\n", error.c_str());
    // the session log: what this visit changed ("menu: setting changed: ...")
    screen.log_changes("menu");
    pad::reload_settings();  // the controllers as input.ini says now
    const card::SlotSettings& now = screen.slot_settings();
    for (int chan = 0; chan < CARD_NUM_CHANS; chan++)
      if (now.slot[chan] != slots_before.slot[chan]) card::set_slot_folder(chan, now.slot[chan]);
    if (now.backup_count != slots_before.backup_count) card::backup::set_count(now.backup_count);
    if (result == Result::Restart) {
      g.restart = true;
      g.restart_args = restart_command(g.run);
      // (restart_at_exit's own line comes after the session log has closed: this one is in the log)
      std::printf("menu: restart: the program starts again when this one has ended\n");
    }
    if (result == Result::Back) wait_for_graphics(screen);  // (the game goes on: its new pipelines first)
  }
  ui::reset_input();
  pause(false, true, result != Result::Back);
  std::printf("menu: closed (%s)\n", result == Result::Back   ? "back to the game"
                                     : result == Result::Quit ? "quit"
                                                              : "restart");
  std::fflush(stdout);
  return result == Result::Back;
}

// ---- "When the game window is not in front" (game_menu.h) -----------------------------------------------------------

constexpr int kAwayWaitMs = 100;  // a window: the longest wait for its next event while the game waits for it
constexpr int kAwayCheckMs = 10;  // development ("!not-in-front=N"): one check of a simulated absence

// The game's window is in front: it has the keyboard focus and is not minimized.
bool window_in_front() {
  const SDL_WindowFlags flags = SDL_GetWindowFlags(g.setup.window);
  return (flags & SDL_WINDOW_INPUT_FOCUS) != 0 && (flags & SDL_WINDOW_MINIMIZED) == 0;
}

// While the game waits for its window: the picture of the last frame again with a notice over it (nothing while the
// window is minimized). Drawn once and again when the window shows more of itself or changes its size: no picture a
// second is made for a window nobody looks at.
void draw_not_in_front() {
  SDL_Window* window = g.setup.window;
  if ((SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) != 0) return;
  if (ensure_ui()) {
    ui::begin_frame(false);  // no input: the notice cannot be hovered or pressed
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.5f),
                            ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::Begin("##not_in_front", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
                     ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing);
    ImGui::TextUnformatted("Paused: the game goes on when its window is in front again");
    ImGui::End();
    fps_counter_draw_paused();  // (the frame-rate counter stays in its corner, as over the menu)
    ui::end_frame();
  }
  render::present_paused();
}

// Pause: the game waits here, paused as the menu pauses it (the console clock, the sound, the controllers' rumble, the
// frame pacer; a deliberate wait for the hang watchdog and the stall catcher), until its window is in front again -
// or, simulated, for the checks of "!not-in-front=N" (headless: about 10 ms each). The window's events are read one at
// a time: the session log notes them, closing the window ends the game, a new size or display is followed. The wait
// ends as soon as the window is in front (SDL sets the window's focus when it reads the system's message, before the
// event is queued): the one event that woke the wait (the focus, or one queued before it) goes to the session log
// here, the keys after it stay queued for the game's own event pump. False: the program is asked to quit (the game
// ends as when the window is closed).
bool run_not_in_front(bool simulated) {
  SDL_Window* window = g.setup.window;
  const char* how = simulated ? " (simulated)" : "";
  const unsigned retrace = (unsigned)fzgx::port::vi::retrace_count();
  std::printf("focus: the game window is not in front%s: the game is paused (retrace %u)\n", how, retrace);
  std::fflush(stdout);
  pause(true);
  if (!simulated && g.setup.focus_test_quit_ms > 0) {  // development (game_menu.h GameMenuSetup::focus_test_quit_ms)
    std::printf("focus: development (FZGX_FOCUS_TEST): the program is asked to quit in %d ms\n",
                g.setup.focus_test_quit_ms);
    std::fflush(stdout);
    SDL_AddTimer(
        (Uint32)g.setup.focus_test_quit_ms,
        [](void*, SDL_TimerID, Uint32) -> Uint32 {
          SDL_Event e;
          SDL_zero(e);
          e.type = SDL_EVENT_QUIT;
          SDL_PushEvent(&e);
          return 0;  // (once)
        },
        nullptr);
  }
  const auto t0 = std::chrono::steady_clock::now();
  bool quit = false;
  int checks = 0;
  {
    // the game waits here on purpose (pause() marks the deliberate wait; the marker names it for the stall catcher)
    const fzgx::stall::Block away("game window not in front (the game is paused)");
    bool redraw = true;
    for (;;) {
      if (simulated ? g.away_test <= 0 : window_in_front()) break;
      if (simulated) g.away_test--;
      checks++;
      if (!window) {  // (headless: only the development command gets here)
        SDL_Delay(kAwayCheckMs);
        continue;
      }
      if (redraw) {
        draw_not_in_front();
        redraw = false;
      }
      SDL_Event e;
      if (SDL_WaitEventTimeout(&e, simulated ? kAwayCheckMs : kAwayWaitMs)) {
        menu_combo(e);   // (the gamepad combination's buttons stay tracked)
        diag::event(e);  // the session log's window events
        if (e.type == SDL_EVENT_QUIT) {
          quit = true;
          break;
        }
        if (e.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) window_resized();
        if (e.type == SDL_EVENT_WINDOW_DISPLAY_CHANGED || e.type == SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED)
          pacer::on_display_changed();  // the refresh rate for the frame rate's limit (as the game's event pump)
        if (e.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED || e.type == SDL_EVENT_WINDOW_EXPOSED ||
            e.type == SDL_EVENT_WINDOW_RESTORED || e.type == SDL_EVENT_WINDOW_SHOWN ||
            e.type == SDL_EVENT_WINDOW_DISPLAY_CHANGED)
          redraw = true;
      }
      fzgx::port::audio::check_output_device();  // (a sound card unplugged or plugged in meanwhile: audio_port.h)
      diag::pump();                              // (the window's title)
    }
  }
  pause(false, false, quit);
  const long ms =
      (long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
  if (quit)
    std::printf("focus: the program is asked to quit while the game is paused (after %ld ms)\n", ms);
  else if (simulated)
    std::printf("focus: the game window is in front again%s: the game goes on (retrace %u, paused %ld ms, %d checks)\n",
                how, (unsigned)fzgx::port::vi::retrace_count(), ms, checks);
  else
    std::printf("focus: the game window is in front again: the game goes on (retrace %u, paused %ld ms)\n",
                (unsigned)fzgx::port::vi::retrace_count(), ms);
  std::fflush(stdout);
  return !quit;
}

// At the end of each event pump, after the menu: the setting "When the game window is not in front".
bool poll_not_in_front() {
  const bool pause_setting = g.run.when_not_in_front == settings::kPauseNotInFront;
  if (g.away_test > 0) {  // development: "!not-in-front=N"
    if (pause_setting) return run_not_in_front(true);
    // Keep running: the game runs on for N event pumps
    if (!g.away_test_said) {
      std::printf("focus: the game window is not in front (simulated): the game keeps running (retrace %u)\n",
                  (unsigned)fzgx::port::vi::retrace_count());
      std::fflush(stdout);
      g.away_test_said = true;
    }
    if (--g.away_test == 0) {
      std::printf("focus: the game window is in front again (simulated; the game ran on: retrace %u)\n",
                  (unsigned)fzgx::port::vi::retrace_count());
      std::fflush(stdout);
      g.away_test_said = false;
    }
    return true;
  }
  if (!pause_setting || !g.setup.focus_pause || window_in_front()) return true;
  return run_not_in_front(false);
}

}  // namespace

void game_menu_setup(const GameMenuSetup& setup) {
  g.setup = setup;
  g.started = setup.run;
  g.run = setup.run;
  if (setup.run.window_mode != settings::kWindowed) g.fullscreen_mode = setup.run.window_mode;
  g.ready = true;
  if (setup.run.when_not_in_front == settings::kPauseNotInFront && !setup.focus_pause) {
    std::printf("focus: the setting Pause (when the game window is not in front) does not apply to this run: %s\n",
                setup.no_focus_pause.empty() ? "no window" : setup.no_focus_pause.c_str());
    std::fflush(stdout);
  }
}

bool game_menu_event(const SDL_Event& e) {
  if (!g.ready || !g.setup.window) return false;
  const bool combo = menu_combo(e);  // (every event: the combination's buttons are tracked, also their release)
  switch (e.type) {
    case SDL_EVENT_KEY_DOWN:
      if (e.key.repeat) return false;
      if (g.setup.hotkeys && g.run.key_menu != 0 && (int)e.key.scancode == g.run.key_menu) {
        g.open_requested = true;
        return true;
      }
      if (g.run.key_fullscreen != 0 && (int)e.key.scancode == g.run.key_fullscreen) {
        toggle_fullscreen();
        return true;
      }
      if (g.run.key_fps_counter != 0 && (int)e.key.scancode == g.run.key_fps_counter && fps_counter_allowed()) {
        toggle_fps_counter();
        return true;
      }
      return false;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
      if (g.setup.hotkeys && combo) {
        g.open_requested = true;
        return true;
      }
      return false;
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
      window_resized();
      return true;
    default:
      return false;
  }
}

bool game_menu_poll() {
  if (!g.ready) return true;
  if (g.open_requested || !g.script.empty()) {
    g.open_requested = false;
    if (!run_menu()) return false;
  }
  return poll_not_in_front();
}

void game_menu_simulate_not_in_front(int checks) {
  g.away_test = checks > 0 ? checks : 0;
  g.away_test_said = false;
}

void game_menu_request_script(const std::string& path) { g.script = path; }

void game_menu_request_open() {
  if (g.setup.window) g.open_requested = true;
}

const settings::Settings& game_menu_settings() { return g.run; }

void game_menu_set_pause_hook(void (*hook)(bool paused)) { g.pause_hook = hook; }

void game_menu_install_restart() { std::atexit(restart_at_exit); }

}  // namespace fzgx::app::ui
