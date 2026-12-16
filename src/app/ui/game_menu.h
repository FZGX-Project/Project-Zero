// The in-game menu (docs/SETTINGS.md "The in-game menu"): the launcher's pages over the running game. F1 (the Hotkeys
// page's key) or the gamepad combination (hold Back and press Start, or the Guide button) opens it; the game waits at
// the safe point where the window's events are pumped (its VIWaitForRetrace) while the menu is open: the console clock
// stands still, the sound pauses, the rumble stops and the picture of the last frame stays behind the menu. Closing
// it (Back to the game, F1, Escape, Start) resumes the game where it was paused; the key or button that closed it
// reaches the game only after it was let go (pad::set_paused). The Start of the gamepad combination usually reached
// the game already, in the frame the menu opened: the game reads the gamepads right after the retrace wait, and the
// window's events that complete the combination are pumped at the frame's end; in a race the game's own pause menu is
// then open behind ours (kept as it is: docs/PROBLEMS.md P-970). Settings that apply at once do so while the menu is
// open; those that need a restart offer "Restart now".
//
// Headless and scripted runs never open it by a key; development scripts can (input scripts' "!menu=FILE": the UI
// script FILE, launcher.h's commands plus "close", runs in the menu), which keeps every test independent of it.
//
// The setting "When the game window is not in front" (settings.h WhenNotInFront; docs/SETTINGS.md): with Pause the
// game waits at the same safe point, paused as the menu pauses it, while its window is not in front (another window
// has the keyboard focus) or is minimized; it goes on when the window is in front again. The picture of the last frame
// stays in the window with a "Paused" notice; the window's events are still read (closing the window ends the game, the
// session log notes the window's changes). Keep running (the default) changes nothing. Only a player's window that is
// shown can pause: headless runs, scripted runs and windows nobody sees never do (development: "!not-in-front=N",
// game_menu_simulate_not_in_front).
//
// Threading: the game context that pumps the window's events (the VI's event pump).
#pragma once

#include <SDL3/SDL.h>

#include <string>
#include <vector>

#include "settings.h"

namespace fzgx::app::ui {

struct GameMenuSetup {
  SDL_Window* window = nullptr;   // nullptr: headless (only development scripts open the menu)
  bool hotkeys = false;           // the menu key and the gamepad combination open it (a player at the screen)
  std::string save_dir;           // the settings files' folder
  std::string default_data_dir;   // the folder "data" next to the program
  std::string program;            // this program's file (Restart now, the save restore walk)
  std::vector<std::string> args;  // the command line after the program's name (Restart now starts it so again)
  std::string dump_dir;           // development scripts' "dump NAME" (the run's --dump folder, else the save folder)
  settings::Settings run;         // this run's settings: the file's with the command line's options over them
  settings::Settings file;        // the file's (saving keeps them for the options the command line set, if unchanged)
  bool data_given = false, disc_given = false, scale_given = false, fullscreen_given = false;
  bool aspect_given = false, hud_given = false;              // --aspect, --hud-spread
  bool frame_rate_given = false, frame_limit_given = false;  // --frame-rate, --frame-limit
  bool edge_given = false, post_given = false;               // --edge-smoothing, --post-smoothing
  std::vector<bool> picture_given;  // --scaling, --sharpening, ... (0.4.0; settings::run_options(), in its order)
  // The graphics API (settings::Backend; docs/SETTINGS.md "Graphics API"): `run.backend` is this run's choice; given =
  // not the file's (--renderer, or a headless / scripted run): saved only when the player changes it; in use = the API
  // the renderer runs (after a fallback: the other one), failed = the chosen one that could not start (-1: none), and
  // the fallback's line for the Graphics page.
  bool backend_given = false;
  int backend_in_use = -1, backend_failed = -1;
  std::string backend_notice;
  // "When the game window is not in front": the setting can pause this run (a player's window that is shown), else why
  // not ("headless (no window)", "a window nobody sees", "a scripted run"; said once in the session log when the
  // setting is Pause)
  bool focus_pause = false;
  std::string no_focus_pause;
  // development (FZGX_FOCUS_TEST=MS, main.cpp): focus_pause also for a window nobody sees or a scripted run's, and the
  // program is asked to quit MS ms after a real pause began (SDL's quit event, as closing the window); 0: off
  int focus_test_quit_ms = 0;
};

// Once, before the game starts (after the launcher).
void game_menu_setup(const GameMenuSetup& setup);

// Every window event of the running game (the VI's event pump) first: true if it was the menu's (the menu key, the
// gamepad combination, the fullscreen key; the game does not need it). Window size changes are noted and passed on.
bool game_menu_event(const SDL_Event& e);

// At the end of each event pump: runs the menu if it was asked for and returns when it closes; then, with the setting
// Pause, waits while the game's window is not in front (the header's top). False: the player quit (or restarts the
// program); the game ends as when the window is closed.
bool game_menu_poll();

// Development (input scripts' "!not-in-front=N", also headless): the window counts as not in front for N checks. With
// the setting Pause the game waits at the next event pump for N checks of about 10 ms (headless; a window: until its
// next event or 10 ms), with Keep running it runs on for N event pumps. The session log says so ("focus: the game
// window is not in front (simulated): the game is paused (retrace R)", "... in front again (simulated): the game goes
// on (retrace R, paused T ms, N checks)"; with Keep running "...: the game keeps running (retrace R)" and "focus: the
// game window is in front again (simulated; the game ran on: retrace R2)"), R being the display's retrace count.
void game_menu_simulate_not_in_front(int checks);

// Development (input scripts' "!menu=FILE"): the menu opens at the next event pump and runs the UI script `path`.
void game_menu_request_script(const std::string& path);
// Development (input scripts' "!menu"): the menu opens at the next event pump as F1 opens it (a window only). With the
// environment variable FZGX_MENU_TEST=close:N it presses "Back to the game" after N frames (tests in a hidden window),
// with restart:N "Restart now" (the restarted program gets close:N). Any thread (also the stall catcher's test switch
// FZGX_TEST_STALL ":menu-in-loading", stall.h).
void game_menu_request_open();

// The settings of this run as the menu left them.
const settings::Settings& game_menu_settings();

// Called when the menu pauses (true) and resumes (false) the game, after the platform layer's own pause (the frame
// pacer: no paced presents while the menu draws).
void game_menu_set_pause_hook(void (*hook)(bool paused));

// "Restart now": the program starts again when it ends. Call first thing in main (the new program starts after
// everything of this one has ended: saves flushed, the memory card session closed). Development:
// FZGX_MENU_TEST=dry-restart prints the restart's command line ("menu: restart (dry run): ...") instead of starting it.
void game_menu_install_restart();

}  // namespace fzgx::app::ui
