// Diagnostics for players' bug reports (docs/DIAGNOSTICS.md): the session log (session_log.h) with a system header
// and the events of the session, and the problem report key (F12, "!report" in input scripts) that saves the last
// half minute of pictures and sound, the input of the last two minutes, the game's state, the log, the settings and
// the memory cards into <save_dir>/reports/report-<YYYYMMDD-HHMMSS>/. main.cpp calls these at the points named.
// Nothing here changes what the game does: --virtual-time runs stay identical.
#pragma once

#include <SDL3/SDL.h>

#include <cstddef>
#include <cstdint>
#include <string>

namespace fzgx::app::diag {

// Right after the options are read: starts the session log (also headless), writes the command line and installs
// the crash handlers (crash.h; `unattended`: --headless or a window that is never shown, no message box when the
// program crashes or hangs).
void open(const std::string& save_dir, bool unattended, int argc, char** argv);

// The window title: "Project Zero - <version>".
std::string window_title();

struct StartInfo {
  SDL_Window* window = nullptr;  // nullptr when headless
  std::string data_dir, save_dir;
  int scale = 2;
  bool headless = false, virtual_time = false;
  double watchdog_seconds = 10.0;  // hang reports after this long without a new picture (crash.h); <= 0: none
};
// When the platform layer, the renderer and the audio are up, just before the game starts: the log's system header,
// the event hooks (module loads, fatal errors, SDL's messages) and the problem report buffers.
void start(const StartInfo& info);

// The presenter, after every present: frame number of the log, the game's scene / race events, slow frames, stretches
// in which the game ran slower than the console (real-time runs with a window: "frame rate: the game ran at ..."),
// audio gaps, renderer problems, the problem report buffers and a requested report. The slow-frame and frame-rate lines
// leave deliberate waits out (crash.h deliberate_wait_ns: the in-game menu, the window not in front with Pause, a
// message box).
void frame(long frame, float display_aspect);

// Every output block of the audio (main.cpp's capture sink; interleaved stereo s16 at 48 kHz).
void audio(const int16_t* stereo, size_t frames);

// Every event of the event pump (main thread): window changes are logged, F12 asks for a problem report.
void event(const SDL_Event& e);
// The graphics API of this run and why (main.cpp, before start(): "the default", "the setting", "--renderer", "Vulkan
// (the setting) could not start, this run only"; docs/SETTINGS.md "Graphics API").
void set_graphics_api(const std::string& how);
// "<API> <version> on <GPU> (<driver>); <why>" (render::device_info() of the running renderer, made once by start()):
// the "graphics API:" line of the log's header, of problem reports' and of crash reports' state.txt.
std::string graphics_api_text();
// The problem report key (SDL scancode, 0 = none; default F12): the settings' Hotkeys page (docs/SETTINGS.md).
void set_report_key(int scancode);
// The event pump after its events (main thread): applies window title changes.
void pump();

// Asks for a problem report at the next present (`how`: "F12", "!report").
void request_report(const char* how);

// A fatal error (OSPanic, a function not decompiled yet): the crash report (crash::fatal: the game's state into the
// log, the report, the end of the program). Installed as the platform layer's fatal hook by start(). Never returns.
[[noreturn]] void fatal(const char* what);

// "fatal: <what> at frame N; the state:" and the game's state summary into the log, written out (crash reports).
void log_fatal_state(const char* what);

}  // namespace fzgx::app::diag
