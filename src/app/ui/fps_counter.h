// The frame-rate counter (docs/SETTINGS.md "The frame-rate counter"): a small text in a corner of the game's window -
// the pictures shown a second and, with the detail "details", the game's frames a second, the work per game frame in
// ms, the internal resolution and the graphics API - for a player who wants to see how the game runs at different
// places and settings. Off by default; the Graphics page (launcher, in-game menu) and the hotkey (F10) switch it, live.
//
// It is drawn with Dear ImGui through the renderer's UI overlay (render.h set_overlay) right before each present to the
// window - the VI's present and, with unlocked frame rates, the pacer's presents (frame_pacer.h set_present_hook) - so
// it is only in the window: never in frame dumps, readbacks, thumbnails or problem-report pictures. Its ImGui frame
// (text in the foreground draw list, no ImGui window: no focus, no input, no keys or gamepad taken) is made again only
// when its numbers change (about twice a second), the window's size changes or another UI frame (the in-game menu) was
// made since; every other present hands the same draw data to the renderer again. Off, nothing runs: no hook, no
// ImGui frame, no clock read.
//
// The numbers, averaged over about half a second (from game frame to game frame, so the averages hold whole game
// frames):
// - fps: presents to the window a second (60 with the frame rate fixed 60, up to the limit when unlocked);
// - game: the game's frames a second (the VI's presents and commits: 60 while the game keeps up);
// - ms: the work per game frame - the time between two game frames minus the time the game waited for the next one
//   (nothing to run: port::idle_ns), i.e. the game's code, the renderer, the sound mixing and (unlocked) the in-between
//   pictures; the game keeps 60 while it stays under 16.7 ms (the same measure as the "cpu" column of --perf);
// - the internal resolution (EFB pixels per console pixel, "3x"; "3x (4x wide)" when the ultrawide option widens the
//   EFB) and the graphics API.
// While the in-game menu is open (the game paused) the counter stays in its corner over the menu with the numbers of
// the moment the game was paused (the resolution and the API as they are now: a change in the menu shows at once), and
// its second line says "paused".
//
// Headless and scripted runs (--headless, --input, --frames) never show it (a player's run only; FZGX_FPS_TEST=1 lets a
// scripted run with a window show it: development tests). Threading: the thread that holds the game's baton (the VI
// presenter, the pacer, the window's event pump, the in-game menu); fps_counter_report_line from any thread.
#pragma once

#include <SDL3/SDL.h>

#include <string>

#include "settings.h"

namespace fzgx::app::ui {

// Once, after the renderer started and before the game runs: the game's window and whether this run may show the
// counter (a player's run with a window, or FZGX_FPS_TEST=1); `s` = this run's settings.
void fps_counter_setup(SDL_Window* window, bool allowed, const settings::Settings& s);
// Live: the counter's settings of `s` (on / off, detail, corner, its key); the rest of `s` is ignored. Before
// fps_counter_setup only kept.
void fps_counter_apply(const settings::Settings& s);
// This run may show it (fps_counter_setup's `allowed`).
bool fps_counter_allowed();
// FZGX_FPS_TEST=1 (development): the counter is allowed in a scripted run with a window, and its hotkey's toggle is
// saved there too.
bool fps_counter_test_mode();
// The in-game menu pauses (true) / resumes (false) the game: the numbers freeze and say "paused"; at the resume the
// next average starts afresh (the paused time is not counted).
void fps_counter_pause(bool paused);
// Inside the in-game menu's UI frame (between its ImGui::NewFrame and ImGui::Render): the counter over the menu.
void fps_counter_draw_paused();

// The problem reports' line (state.txt): the counter's last numbers, or that it is off. Any thread.
std::string fps_counter_report_line();

// Development (input scripts, main.cpp): "!fps-key" presses the counter's hotkey the way the system delivers it (on
// Windows: WM_SYSKEYDOWN / WM_SYSKEYUP posted to the window for F10, as Windows sends F10, WM_KEYDOWN / WM_KEYUP for
// the other F keys; else an SDL key event); "!fps-check=LABEL" prints where the counter is ("fps counter: check LABEL:
// shown in the top-right corner of the window WxH (box x0,y0 - x1,y1; text pixels x0,y0 - x1,y1): "60 fps" | "game 60
// ..."", or "... hidden") and writes its overlay alone (render::render_overlay_rgba) as `dir`/fps_counter_LABEL.png.
void fps_counter_inject_key();
void fps_counter_check(const std::string& label, const std::string& dir);

}  // namespace fzgx::app::ui
