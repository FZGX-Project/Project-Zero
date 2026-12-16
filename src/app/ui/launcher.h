// The launcher (docs/SETTINGS.md): the settings screen in the game's window before the game starts, and the
// development dumps of its pages (headless PNGs, driven by a small script).
#pragma once

#include <SDL3/SDL.h>

#include <functional>
#include <string>
#include <vector>

#include "settings_ui.h"

namespace fzgx::app::ui {

// The three settings files of the save folder (defaults for those that are missing; problems of settings.ini are
// logged).
void load_all(const std::string& save_dir, settings::Settings& app, pad::Settings& pad, card::SlotSettings& slots);

enum class LauncherResult { Start, Quit };

// Runs the launcher in `window` (the renderer and ui::init are up; the window is shown) until the player starts the
// game or quits (also by closing the window). The settings are saved either way; `screen` holds them afterwards.
// (A changed graphics API is the caller's: main.cpp switches the window and the renderer to it at Start game.)
// Development (docs/SETTINGS.md "Tests"; tests keep the window hidden, the launcher draws anyway):
// FZGX_LAUNCHER_TEST=start:N or quit:N: `test_frames` > 0 presses Start game (`test_start`) or Quit after that many
// frames. FZGX_LAUNCHER_TEST=script:FILE: `test_script` = FILE, a UI script (the commands below; "click start" / "click
// quit" leave the launcher, each frame is presented in the window): when the launcher opens again in the same run (a
// switch of the graphics API that failed) the script goes on after the line that left it; its end = Quit.
LauncherResult run_launcher(SDL_Window* window, SettingsUi& screen, int test_frames = 0, bool test_start = false,
                            const std::string& test_script = std::string());

// Development: ProjectZero --ui-dump DIR [--ui-script FILE] [--ui-size WxH]. Draws the launcher headless (no window) and
// writes its pages as PNG files (DIR/launcher_<page>.png), or runs the script: one command per line ('#' comments):
//   size W H              the UI's size (before the first frame)
//   page NAME             game, graphics, audio, controls, saves, diagnostics, hotkeys, about
//   frames N              draws N frames
//   click NAME | click X Y   a mouse click on the widget the UI tagged NAME (ui::tag) or at X, Y (a widget of the
//                         page outside its visible part: the page scrolls to it first)
//   key NAME              a key press and release (SDL key name), as the window would deliver it
//   hold NAME / release NAME   a key held down / let go (the controls page's test view sees it)
//   text TEXT             typed text (into the focused text field)
//   dump NAME             writes DIR/NAME.png
//   save                  writes the three settings files (as leaving the launcher does)
//   expect-file FILE TEXT the save folder's FILE contains TEXT (else the run fails)
//   expect-capturing 0|1  whether a "press a key" capture is waiting
//   wait-idle [N]         draws frames until the extraction (or the restore walk) has finished (at most N frames)
//   expect-ready 0|1      whether the data folder holds the extracted game data
//   expect-restart 0|1    whether the screen offers Restart now (in-game menu) / a changed graphics API waits for
//                         Start game (launcher)
//   expect-backend NAME   the Graphics page's choice of the graphics API: vulkan or opengl
//   expect-api NAME       the graphics API the renderer runs now: Vulkan or OpenGL (render::backend_name)
//   expect-notice TEXT    the screen's graphics API notice (after a fallback or a failed switch) contains TEXT
//   expect-audio-notice TEXT | none   the Audio page's line under Output device (SettingsUi::audio_device_notice)
//                         contains TEXT / there is none
//   expect-page NAME      the page shown
//   hover NAME            the mouse rests on the widget (NAME: the rest of the line; a settings form's row label is
//                         "row:<label>") for 40 frames: its tooltip shows (a dump next)
//   status TEXT           the bottom bar's status line shows TEXT (its place at any length: beside the checkbox or
//                         above the bar)
//   pad NAME [P] / pad-hold NAME [P] / pad-release NAME [P]   a button of FZGX_TEST_VIRTUAL_PAD's virtual gamepad P
//                         (default 1; SDL's names: a, b, back, start, dpup, dpdown, ...) pressed and let go / held /
//                         let go; each waits until the UI's gamepad navigation has the change
//                         (pad/host_gamepads.h test_pad_button; a window only)
//   expect-smooth N MS    draws N frames, none may take longer than MS ms (the UI never waits for SDL's gamepads)
//   mouse-down NAME / mouse-up   the mouse button pressed on the widget's middle and held there (a slider dragged:
//                         the commands after it, a dump among them, see it held) / let go
// Returns the exit code (0: every command worked and every expectation held).
// The commands of those scripts, one line at a time, on a settings screen drawn headless (also the in-game menu's
// development scripts, game_menu.h).
class UiScript {
 public:
  UiScript(SettingsUi& screen, std::string dump_dir, std::string save_dir);
  bool run_line(const std::string& line);  // false: the command failed (a failed expectation counts in `failures`)
  bool run_file(const std::string& path);  // every line until one fails or `stop` is set; true: all done, no failures
  // The lines from `next` on (it is left after the last line run), `name` for messages; as run_file.
  bool run_lines(const std::vector<std::string>& lines, size_t& next, const std::string& name);
  void frame();                            // one UI frame
  bool dump(const std::string& name);      // a frame into <dump_dir>/<name>.png
  int failures = 0;
  bool stop = false;  // run_file ends after the current line
  // Further commands: extra(cmd, rest of the line) returns 1 (done), 0 (failed) or -1 (not its command).
  std::function<int(const std::string& cmd, const std::string& rest)> extra;
  // The buttons' actions (Start / Back to the game, Quit, Restart now); without: printed.
  std::function<void(SettingsUi::Action)> on_action;
  // A key event of the script before the screen sees it (true: used).
  std::function<bool(const SDL_Event&)> on_key;
  // After each frame (the launcher's test mode presents it in the window).
  std::function<void()> after_frame;

 private:
  void key(SDL_Scancode sc, bool down);
  bool click_at(float x, float y);
  bool find_widget(const std::string& name, float& x, float& y);  // a tagged widget's middle (the page scrolls to it)
  SettingsUi& screen_;
  std::string dump_dir_, save_dir_;
  float held_x_ = 0.0f, held_y_ = 0.0f;  // "mouse-down": where the button is held
};

struct DumpOptions {
  std::string dir, script, save_dir, default_data_dir, program;
  int width = 1280, height = 720;
  bool opengl = false;  // --renderer opengl: the pages drawn by the OpenGL backend's overlay
};
int run_ui_dump(const DumpOptions& o);

}  // namespace fzgx::app::ui
