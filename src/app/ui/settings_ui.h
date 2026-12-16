// The settings screen (docs/SETTINGS.md): the pages of the launcher -- Game, Graphics, Audio, Controls, Saves,
// Diagnostics, Hotkeys, About -- over the three settings files (settings.ini: settings.h; input.ini: pad::Settings;
// memcard.ini: card::SlotSettings). The launcher shows it before the game starts; the in-game menu shows the same
// pages over the running game (Env::game_running: settings that need a restart say so).
//
// Main thread only. Nothing here touches the game: the Controls page reads gamepads and keys itself and maps them with
// the controller layer's own (pure) mapping for its live test view.
#pragma once

#include <SDL3/SDL.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "card/card_internal.h"
#include "pad/host_gamepads.h"
#include "pad/pad_internal.h"
#include "settings.h"

namespace fzgx::app::ui {

namespace pad = fzgx::port::pad;
namespace card = fzgx::port::card;

class SettingsUi {
 public:
  struct Env {
    SDL_Window* window = nullptr;  // nullptr: headless (development dumps)
    std::string save_dir;          // the save folder (fixed for the run: --save, else "save" next to the program)
    std::string default_data_dir;  // the folder "data" next to the program
    std::string program;           // this program's path (the save-restore walk runs it with --restore-saves)
    bool game_running = false;     // the in-game menu: settings that need a restart say so
    // The in-game menu: the settings the running program started with (the restart notes and "Restart now" compare
    // with them; nullptr: the settings the screen was opened with).
    const settings::Settings* started = nullptr;
    // The graphics API (settings::Backend) the renderer runs now (-1: unknown) and, after a fallback, the chosen one
    // that could not start (-1: none) with one line for the player (docs/SETTINGS.md "Graphics API"): the Graphics page
    // shows them (the launcher also under its title), and choosing either of the two needs no restart. The launcher's
    // notice also tells of a switch at Start game that failed (main.cpp).
    int backend_in_use = -1, backend_failed = -1;
    std::string backend_notice;
  };
  enum class Page : int { Game, Graphics, Audio, Controls, Saves, Diagnostics, Hotkeys, About, Count };
  // Start: Start game (launcher) / Back to the game (in-game menu); Quit (the in-game menu asks first); Restart: the
  // in-game menu's "Restart now" for settings that apply at the next start (asked first).
  enum class Action { None, Start, Quit, Restart };

  SettingsUi(const Env& env, const settings::Settings& app, const pad::Settings& pad, const card::SlotSettings& slots);
  ~SettingsUi();
  SettingsUi(const SettingsUi&) = delete;
  SettingsUi& operator=(const SettingsUi&) = delete;

  // Before the UI sees an event: the "press a key / button" capture, gamepads coming and going, the keys of the live
  // test view. True if the event was used up (do not give it to the UI).
  bool handle_event(const SDL_Event& e);
  // Draws the whole screen (one ImGui frame's worth; between ui::begin_frame and ui::end_frame).
  void draw();
  // What the buttons asked for since the last call (Start game / Quit).
  Action take_action();

  void set_page(Page p) { page_ = p; }
  const Env& env() const { return env_; }
  Page page() const { return page_; }
  static const char* page_name(Page p);  // "game", "graphics", ... (dumps, scripts)

  const settings::Settings& app() const { return app_; }
  settings::Settings& app() { return app_; }
  const pad::Settings& pad_settings() const { return pad_; }
  pad::Settings& pad_settings() { return pad_; }
  const card::SlotSettings& slot_settings() const { return slots_; }

  std::string data_dir() const;  // the data folder in use (settings, else the default)
  bool data_ready() const;       // it holds the extracted game data
  bool busy() const;             // an extraction, the restore walk or a save import is running

  // Writes settings.ini, input.ini and memcard.ini; false with `error` if one could not be written.
  bool save_all(std::string& error) const;
  // Prints a line "<who>: setting changed: <file> [section] key: old -> new" (the session log) for every setting of the
  // three files that differs from what the screen was opened with: the net change of this visit (a value changed and
  // changed back gives none); at most 16 lines per file. The program's own note [graphics] wide_screen_request is left
  // out.
  void log_changes(const char* who) const;

  // Called when a setting that applies at once changed (the launcher moves / resizes the window, the in-game menu
  // also applies the picture, the sound and the controllers).
  std::function<void(const settings::Settings& before, const settings::Settings& after)> on_live_change;

  // Called by save_all with the copy of the settings it writes to settings.ini (the program puts back the saved
  // values of settings a command-line option replaced for this run only).
  std::function<void(settings::Settings& to_save)> before_save;

  // A line in the status bar.
  void set_status(const std::string& text, bool error = false);

  // Development (UI scripts' "click", launcher.h): the page scrolls by `dy` (display units) in the next frame. Each
  // frame tags the page's visible part "page.view".
  void scroll_page(float dy) { scroll_page_ += dy; }

  // Development (dumps' scripts): whether a capture waits for a key or button.
  bool capturing() const { return cap_.active; }
  // The in-game menu's question before Quit / Restart now is open (Escape closes it, not the menu).
  bool asking() const { return confirm_ != Action::None; }
  // The mouse pointer rested on the Controls page's controller picture in the last frame (moved there since the last
  // keyboard or gamepad navigation): a gamepad's buttons only light the picture up (the in-game menu's Start too).
  bool test_view_hovered() const { return test_view_hovered_; }
  // Settings that differ from those the program started with and apply only at the next start (the launcher: a
  // changed graphics API, which applies when the player presses Start game).
  bool restart_pending() const;
  // The Audio page's line under Output device ("" = none): in the game, where the sound plays instead of a chosen
  // device that is not connected or does not open (the stream follows the devices: audio_port.h check_output_device);
  // in the launcher (no stream yet), whether the chosen device is in the list. UI scripts: "expect-audio-notice".
  std::string audio_device_notice() const;

 private:
  // a connected gamepad (read through pad/host_gamepads.h: the input thread's snapshot, no SDL gamepad call here)
  struct Gamepad {
    SDL_JoystickID id = 0;
    std::string guid, key, name;
    bool rumble = false;
  };
  // "press a key / button" for a controller input (port, action, slot 0/1 = keys, 2 = gamepad) or a hotkey
  struct Capture {
    bool active = false;
    int port = 0, action = 0, slot = 0;
    int* hotkey = nullptr;  // a hotkey of app_ instead of a controller input
    std::string what;       // shown while waiting
    uint64_t start_ms = 0;
  };
  struct Extraction;
  struct FileDialog {
    std::mutex m;
    bool done = false;
    std::string path;
    std::vector<std::string> paths;  // every file chosen (a dialog that allows several: the save import)
    int target = 0;                  // what the dialog was for (kDialog*)
  };

  // Where the status line goes this frame: beside "Show this launcher at start", in the space the buttons leave (up to
  // two lines, wrapped), or - when it does not fit there (a narrow window, Restart now shown) - on lines of its own
  // above the bar. The buttons never move for it (they stay at the bar's right end, whole).
  struct BarStatus {
    bool shown = false;   // a status line is shown (errors stay, other messages for 8 s)
    bool above = false;   // on lines of its own above the bar (else beside the checkbox)
    float width = 0.0f;   // the width it wraps at
    float height = 0.0f;  // its height (above: the space the page leaves for it, spacing included)
  };
  BarStatus bar_status() const;
  float bar_buttons_width(bool restart) const;  // the buttons at the bar's right end, spacing included
  void draw_header();
  void draw_sidebar();
  void draw_bottom_bar(const BarStatus& bar);
  void page_game();
  void page_graphics();
  void page_audio();
  void page_controls();
  void page_saves();
  void page_diagnostics();
  void page_hotkeys();
  void page_about();

  // controls page parts (controls_page.cpp)
  void controls_port(int port);
  void controls_bindings(int port);
  void controls_test_view(int port);
  void start_capture(int port, int action, int slot);
  void start_hotkey_capture(int* target, const std::string& what);
  void finish_capture();
  void directinput_status(bool applied, pad::host::Change change);  // the status line after the older gamepads click
  void refresh_gamepads();
  void close_gamepads();
  std::vector<pad::Device> devices() const;
  const Gamepad* port_gamepad(int port) const;  // the gamepad the port gets (assign_ports), nullptr if none
  PADStatus port_state(int port) const;         // the port's input now, as the game would receive it

  void open_dialog(int target, bool folder, const std::string& start);
  void take_dialog_result();
  void identify_disc();
  void start_extraction();
  void poll_background();
  void open_folder(const std::string& path);
  void start_restore_walk();
  // the save import (ProjectZero --import-save, save_notices.h) of the .gci files `files` in its own process
  void start_import(const std::vector<std::string>& files);
  void live_changed(const settings::Settings& before);
  bool restart_note(const char* section, const char* key);  // in-game: "takes effect at the next start"
  settings::Settings restart_base() const;                  // what the restart notes compare app_ with

  Env env_;
  settings::Settings app_, app_at_start_;
  pad::Settings pad_;
  card::SlotSettings slots_;
  // the three files' settings when the screen was opened (log_changes)
  settings::Settings app_opened_;
  pad::Settings pad_opened_;
  card::SlotSettings slots_opened_;
  Page page_ = Page::Game;
  float scroll_page_ = 0.0f;  // scroll_page
  int port_tab_ = 0;
  Action action_ = Action::None;
  std::string status_;
  bool status_error_ = false;
  uint64_t status_ms_ = 0;

  // disc and data
  std::string disc_checked_;  // the disc path disc_ok_ / disc_text_ describe
  bool disc_ok_ = false;
  std::string disc_text_;
  mutable std::string data_checked_;
  mutable bool data_valid_ = false;
  std::unique_ptr<Extraction> extraction_;
  std::shared_ptr<FileDialog> dialog_;
  SDL_Process* restore_ = nullptr;  // the restore walk or the save import (one helper process at a time)
  bool restore_is_import_ = false;  // restore_ is the save import

  // controls
  std::map<SDL_JoystickID, Gamepad> pads_;
  uint64_t pads_generation_ = ~0ull;  // pad::host::generation() of pads_ (another one: refresh_gamepads)
  bool keys_[SDL_SCANCODE_COUNT] = {};
  Capture cap_;
  bool nav_pad_suppressed_ = false;  // gamepad navigation off until the captured button is released
  bool test_view_hovered_ = false;   // the mouse pointer rested on the Controls page's controller picture last frame
  uint64_t rumble_until_ms_ = 0;

  // in-game menu: the question before Quit / Restart now (Action::None: none)
  Action confirm_ = Action::None;
  // in-game menu: the Sharpening or Brightness slider is held (draw: the menu mostly see-through in the next frame)
  bool see_through_ = false;
  void draw_confirm();
};

// Puts the window into the mode, size and display the settings say.
void apply_window(SDL_Window* window, const settings::Settings& s);

// Applies the settings that differ between `before` and `after` and apply at once (settings::Apply::Live): the window,
// vertical sync, the internal resolution, the scaling, the volume and the sound card, the aspect ratio and HUD
// placement, the frame rate, the problem report key, the frame-rate counter. The launcher and the in-game menu call it
// at every change; on the game context while the game runs (the in-game menu: the game is paused).
void apply_live(SDL_Window* window, const settings::Settings& before, const settings::Settings& after);
// The picture settings in the renderer (render.h): the window's stretch, scaling, sharpening and brightness
// (set_presentation), the texture options, the shadow quality and the console colours (0.4.0). At start (after the
// renderer starts, and after the launcher) and from apply_live; a change of the shadow quality has the game draw its
// machines' shadows again (car_port_shadows_redraw). On the game context while the game runs.
void apply_picture_options(const settings::Settings& s);
// The aspect ratio and the HUD placement of the ultrawide option (port/vi set_target_aspect, set_hud_spread; "auto":
// the window's shape) / the frame rate (the hook below): at start and from apply_live. A target wider than 16:9 asks
// the game to switch its own Wide Screen option on (vi::request_wide_screen; docs/WIDESCREEN.md) only when `chosen`
// (the player picked the aspect ratio: in the launcher before this start, or in the in-game menu), or the first time
// the window becomes wider than 16:9 after the player chose "auto"; never again until the next choice
// (the game's own setting wins, a player who sets the game back to 4:3 keeps it). After
// wide_screen_request_setup the request of a choice (and the arm of "auto") is also kept in settings.ini (below).
void apply_aspect(SDL_Window* window, const settings::Settings& s, bool chosen = false);
// The Wide Screen request kept until the game has saved it (docs/WIDESCREEN.md "The game's Wide
// Screen option"): a new memory card saves its game data before the game takes the request, so a request ended with
// the program would be lost. A player's run (and the launcher's test mode) calls wide_screen_request_setup with its
// save folder at start, before apply_aspect: from then on a choice that asks the game (or arms "auto") writes
// settings.ini's [graphics] wide_screen_request = pending, a choice of an aspect ratio not wider than 16:9 clears it,
// and a start with it pending asks again (main.cpp passes chosen = true: wide_screen_request_pending()).
// wide_screen_request_frame, after every presented frame (the game thread), watches the game's state
// (settings::WideScreenWatch) and clears it when the game data has Wide Screen on in a frame whose save time changed
// (game data saved with Wide Screen and loaded from the card, or a new game file made with it), or when the player
// leaves OPTIONS > Screen Mode with Normal (4:3) set there (the game's own setting wins); game data loaded from a card
// is no choice. Without the setup (headless and scripted runs) nothing is kept.
void wide_screen_request_setup(const std::string& save_dir);
bool wide_screen_request_pending();
void wide_screen_request_frame();
void apply_frame_rate(const settings::Settings& s);
// The frame rate's applier (the frame pacer, docs/FRAMERATE.md: pacer::apply_settings); none: the setting is only
// saved.
void set_frame_rate_hook(std::function<void(const settings::Settings&)> hook);

}  // namespace fzgx::app::ui
