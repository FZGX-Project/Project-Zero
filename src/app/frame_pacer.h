// The frame pacer (docs/FRAMERATE.md): fixed 60 (the console's behaviour, the default) or unlocked frame rates.
//
// The game always steps at 60 Hz (59.94: one game frame per VI retrace); nothing here changes when the game runs.
// Unlocked, the pacer presents pictures to the window on an even grid of `limit` pictures a second: between two game
// pictures it shows the renderer's interpolated replays of the newest one (render.h present_interpolated), placed at
// the moment of the present between the picture the VI showed last and the newest one. The VI's retrace then only
// commits the game's picture (frame dumps, thumbnails and the problem reports still see the game's pictures) instead
// of showing it. Scenes the renderer cannot interpolate (no camera views tagged: menus, movies, loading; the screen
// black) are shown by the VI at its retrace exactly as with fixed 60.
//
// Threading: configure / on_display_changed from the main thread (they read the display through SDL); everything else
// runs on the thread that holds the game's baton (the VI presenter and the pacer's scheduler service).
#pragma once

#include <cstdint>
#include <string>

struct SDL_Window;

namespace fzgx::app::settings {
struct Settings;
}

namespace fzgx::app::pacer {

struct Config {
  bool unlocked = false;  // false: fixed 60 (one picture per game frame, at the VI's retrace)
  int limit = 0;          // unlocked: pictures a second at most (30..1000); 0 = the display's refresh rate
  bool vsync = true;      // the window waits for the display's refresh: the limit is at most the refresh rate
};

// The player's settings ([graphics] frame_rate, frame_rate_limit, vsync).
Config from_settings(const settings::Settings& s);

// Once, after the renderer started and before the game runs: registers the pacer's service. `window` (null when
// headless) tells the display and its refresh rate.
void init(SDL_Window* window);
// Live: the new configuration takes effect at the pacer's next service (switching on: the first interpolated picture
// follows two game pictures later; off: the next retrace shows the game's picture as with fixed 60).
void configure(const Config& c);
// Shorthand for configure(from_settings(s)) (the launcher and the in-game menu after a change).
void apply_settings(const settings::Settings& s);
Config config();
// The window moved to another display or the display mode changed (SDL display / window display events): the refresh
// rate is read again. Main thread.
void on_display_changed();
// The refresh rate of the window's display (Hz; 0 = unknown or headless).
double display_refresh();
// The pictures a second the pacer aims at now (0: fixed 60).
double target_rate();

// The VI presenter's present at a retrace (instead of render::present).
void present_game(bool black);

// While the game is paused by the in-game menu, which presents its own pictures: no paced presents. Counted (nested
// calls are fine).
void suspend(bool on);

// The frame-rate counter (ui/fps_counter.h): called right before every present to the window (the VI's and the pacer's,
// `window` = true) and at every game frame (the VI's present or commit, `game_frame` = true): the hook may hand the
// renderer a UI overlay (render::set_overlay), which that present draws. nullptr (the default): nothing is called.
void set_present_hook(void (*hook)(bool game_frame, bool window));

// Development: called after each present to the window the pacer made. `t` = the place between the shown and the
// newest game picture (1 = the newest itself), `index` = the presents since the last retrace commit (1, 2, ...).
enum class Kind : uint8_t { Game, Interpolated, Latest };
void set_present_observer(void (*fn)(Kind kind, float t, int index));

// Development (--perf-csv): every present to the window (the VI's and the pacer's) as a CSV line in `path` (time,
// interval, kind, t, cost); report() prints the summary of the present intervals (also without a file).
bool open_log(const std::string& path);
void enable_stats();
void report();

// Development (--frame-stress K): an interpolated picture at every K-th service of the scheduler, also at the safe
// points inside the game's own work (deterministic in --virtual-time runs: the test that presenting at any moment never
// changes the game). 0: off.
void set_stress(int every);
// Development (--frame-switch N): switches between unlocked and fixed 60 every N game frames (the live switch of the
// settings, deterministic). 0: off.
void set_switch_every(int frames);

}  // namespace fzgx::app::pacer
