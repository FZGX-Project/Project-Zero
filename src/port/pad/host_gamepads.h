// The host's gamepads (SDL3) for the controller layer (pad.cpp) and the settings screens (docs/INPUT_AND_SAVES.md
// "Threads / SDL").
//
// Two ways to read them:
// - The input thread (the default). A thread of its own makes every SDL call that reads, detects, opens or closes
//   joysticks and gamepads: SDL's device detection and gamepad update (SDL_UpdateJoysticks; on Windows, after a device
//   change, DirectInput asks every HID device for its name, which took 150 ms to over 1 s on a player's PC), opening
//   and closing gamepads as they come and go, reading their buttons and axes up to 1000 times a second (800-960
//   measured with a gamepad open) into a snapshot, and the rumble requests. Everybody else (the game thread's PADRead,
//   the in-game menu's gamepad combination, the settings screens and their gamepad navigation) reads the snapshot (a
//   few atomic loads: no lock, no SDL call) and queues rumble requests, so a slow detection never holds up the game or
//   the menus. SDL's own gamepad update inside the event pump is switched off (SDL_HINT_AUTO_UPDATE_JOYSTICKS = 0), so
//   SDL_PollEvent no longer runs the detection either; SDL's gamepad events (button presses, a pad added or removed)
//   still reach the event queue: the input thread's updates push them. The main thread (which initialised SDL) only
//   starts and stops SDL's gamepad subsystem: at the program's start and end, and when the setting "Older gamepads
//   (DirectInput)" changes (set_directinput, with the input thread stopped meanwhile).
// - Direct (development: FZGX_INPUT_THREAD=0, the way it worked before 0.2.1, kept for comparisons): every call is
//   made on the calling thread - SDL updates the gamepads inside SDL_PollEvent, refresh() opens and closes them,
//   state() and button() ask SDL, rumble() calls SDL_RumbleGamepad.
//
// A gamepad's id: SDL's id of its connection (SDL_JoystickID, unique per connection, never reused). When SDL's
// gamepads start again (set_directinput) SDL gives every gamepad a new id; the gamepads found again keep the id they
// had (matched by SDL's GUID plus the device's path, else its serial number, else the order of identical ones), so
// the controller layer keeps every gamepad on the controller it had and the settings screens see the same list. Then
// a gamepad's id and SDL's differ: SDL's events carry SDL's id. Every function here takes either (listed_id gives the
// list's).
//
// "The controls stood still": while SDL's update runs (a device detection holds SDL's joystick lock), no gamepad is
// read and the snapshot keeps its last state. When the game read the gamepads while the last finished update was 250 ms
// old or older, the input thread logs it once the update has ended ("gamepads: no update for N ms (SDL's device scan)
// - the controls kept their last state"); a scan that has not ended after 5 s is logged by the game thread at once;
// problem reports' state.txt show the state (report_line).
//
// Development (tests, docs/INPUT_AND_SAVES.md "Threads / SDL"): FZGX_TEST_VIRTUAL_PAD=1 attaches a virtual SDL gamepad
// ("Project Zero test gamepad") at the start; FZGX_TEST_VIRTUAL_PAD=slow:<ms>[@<period ms>] also makes its update -
// which SDL runs inside SDL_UpdateJoysticks with its joystick lock held, like a slow device detection - sleep <ms> once
// every <period> ms (default 1000), the first time one period after the start; FZGX_TEST_VIRTUAL_PAD=2 (up to 4)
// attaches that many identical ones (",pads:<n>" after a slow spec: the first one is the slow one);
// FZGX_TEST_VIRTUAL_PAD=none attaches none. With FZGX_TEST_VIRTUAL_PAD set (any value) only SDL's virtual gamepads are
// opened: the PC's own gamepads are left alone whatever SDL's drivers find (DirectInput opens its devices for
// exclusive use).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "pad_internal.h"

namespace fzgx::port::pad::host {

enum class Mode { kOff, kDirect, kThread };

// One connected gamepad.
struct Gamepad {
  uint32_t id = 0;   // its id (above: SDL's id of its connection, kept across a restart of SDL's gamepads); the list
                     // is in id order = connection order
  std::string guid;  // SDL's GUID as text (the stable part of a pad's key in input.ini)
  std::string name;
  std::string type;    // SDL_GetGamepadStringForType ("ps5", "xbox360", ...)
  std::string path;    // the device's path on the system (SDL_GetGamepadPath; "" when SDL knows none, e.g. virtual)
  std::string serial;  // its serial number (SDL_GetGamepadSerial; "" when it reports none)
  bool rumble = false;
};

// "Older gamepads (DirectInput)" (settings.ini [controls] older_gamepads, docs/INPUT_AND_SAVES.md "Older gamepads"):
// whether SDL's DirectInput detection runs. SDL reads its hint SDL_JOYSTICK_DIRECTINPUT when its joystick subsystem
// starts, so the app calls this before SDL_Init; `why` says where the choice came from (the log line "gamepads:
// DirectInput off (...)"). An environment variable SDL_JOYSTICK_DIRECTINPUT wins over the setting (development, tests;
// the log line says so).
void set_directinput_at_start(bool on, const char* why);
// Whether SDL's DirectInput detection runs (SDL's hint as it applies now: the setting, or the environment variable).
// Main thread (it asks SDL); report_line keeps its own copy.
bool directinput();
// The setting changed while the program runs (the launcher, the in-game menu: on the main thread, which initialised
// SDL; SDL_InitSubSystem must run there): SDL reads the hint only when its gamepads start, so the input thread is
// stopped (its gamepads closed), SDL's gamepad subsystem is quit and started again with the new hint (switching
// DirectInput on runs its first detection here: up to about a second on some PCs), and the input thread starts again;
// the gamepads found again keep their ids (above). Nothing to restart before SDL's gamepads started (then only the
// hint).
// - kDone: done (or only the hint, before SDL's gamepads started).
// - kUnchanged: DirectInput is already so, or the environment variable SDL_JOYSTICK_DIRECTINPUT decides.
// - kLater: the setting applies at the next start; DirectInput stays as it is. The input thread did not end within
//   2 s (SDL's scan does not end; the gamepads are not read until it has ended, then the input thread starts again
//   by itself, refresh()), or an input thread an earlier stop left inside SDL is still there (SDL's gamepads are not
//   touched: quitting them would wait for SDL's joystick lock), or somebody else keeps SDL's joysticks running.
// - kFailed: SDL's gamepads did not start with the new hint; they were started again with the old one (mode() says
//   whether that worked: kOff = no gamepads until the next start).
enum class Change { kDone, kUnchanged, kLater, kFailed };
Change set_directinput(bool on);
// What the last set_directinput returned, and how often it was called so far (the settings screens' status line: a
// change of the setting that did not reach set_directinput leaves `calls` as it was).
Change last_change(uint64_t* calls = nullptr);
// Whether a gamepad key of input.ini (SDL's GUID as text, "GUID/2" for a further identical pad) names a gamepad that
// only SDL's DirectInput detection finds: on Windows SDL's GUID of a DirectInput device has the driver byte (byte 14)
// 0 next to a USB or Bluetooth vendor id; XInput's is 'x', HIDAPI's 'h', Raw Input's 'r', WGI's 'w', a virtual
// gamepad's 'v'. False elsewhere and for anything else (a GUID that holds the device's name instead of a vendor id).
bool directinput_device(const std::string& key);

// Starts reading the host's gamepads, on the thread that initialised SDL's gamepad subsystem (the main thread), after
// SDL_Init(SDL_INIT_GAMEPAD): the input thread, or direct with FZGX_INPUT_THREAD=0. `own_sdl`: the controller layer
// initialised the subsystem itself (tools and tests: no event pump updates SDL's gamepads, so the direct way updates
// them at each refresh()). The input thread has opened the gamepads connected at the start before this returns (it
// waits up to 2 s for that). Does nothing when it runs already or the gamepad subsystem is not initialised (headless
// runs: kOff). After a stop() that left the thread behind (stuck in SDL), it waits up to 2 s more for that thread to
// end and returns kOff when it has not (never two input threads). Writes one line to the log.
Mode start(bool own_sdl = false);
// The same with the way given (tests).
Mode start_with(Mode wanted, bool own_sdl = false);
// Stops the input thread (its last rumble requests are carried out, its gamepads closed: rumble stops) or closes the
// direct way's gamepads. Also run at the program's end (atexit). The thread gets 2 s to end, then it is left to the
// system (a log line says so). Returns false while a thread left behind (now or by an earlier stop) has not ended -
// it may still be inside SDL, so the caller must not quit SDL (SDL_Quit or quitting the gamepad subsystem would wait
// for SDL's joystick lock, forever when the thread is stuck); true otherwise (also when nothing ran).
bool stop();
Mode mode();

// The connected gamepads in connection order, and the list's generation (a number that changes whenever the list
// does; equal numbers: the same list). Direct: SDL's gamepads are checked now, on the calling thread (opened when new,
// closed when gone). The input thread: its latest list (no SDL call). The reference stays valid until the next
// refresh() on this thread or stop(). Main thread only: after a set_directinput that gave up waiting (kLater), it
// starts the input thread again once the thread left inside SDL has ended.
const std::vector<Gamepad>& refresh(uint64_t* generation = nullptr);
// The generation of the list refresh() returns (direct: of its last check). Cheap: the settings screens look at it
// every frame.
uint64_t generation();
// The list's id of the gamepad whose id or SDL's id (an SDL event's `which`) is `which`; `which` itself when no
// listed gamepad has it.
uint32_t listed_id(uint32_t which);
// The gamepad's buttons and axes now (axes -1..1, triggers 0..1, as SDL_GetGamepadAxis / 32767); false when it is not
// connected (any more). `id`: the list's id or SDL's (above), as for button() and rumble().
bool state(uint32_t id, GamepadState& out);
// One button (SDL_GamepadButton numbering) of the gamepad; false when it is not connected.
bool button(uint32_t id, int button);
// Rumble as SDL_RumbleGamepad (0, 0: off). The input thread carries it out within about a millisecond; the last
// request wins.
void rumble(uint32_t id, uint16_t low, uint16_t high, uint32_t duration_ms);

// PADRead (the game thread) read the gamepads now: the watch of "the controls stood still" (above) knows the game ran
// on, and logs at once when the input thread's update has not ended for 5 s.
void game_read();
// The time since the input thread's last update finished (ns; 0 when the input thread does not run).
int64_t update_age_ns();
// One line for problem reports' and crash reports' state.txt: how the gamepads are read, DirectInput, the input
// thread's numbers, and "NO UPDATE FOR N ms so far" while the controls stand still. Any thread (the report writer):
// it makes no SDL call (a thread stuck inside SDL may hold SDL's locks).
std::string report_line();

// The input thread's numbers (log lines, tests). An update that was still running when the thread was stopped counts
// too (it ended before the thread did).
struct Stats {
  uint64_t updates = 0;           // SDL_UpdateJoysticks calls
  uint64_t slow_updates = 0;      // ... that took over 100 ms (device detection after a device change)
  int64_t longest_update_ns = 0;  // the longest one
  uint64_t stood_still = 0;       // times the game read the gamepads while no update had come for 250 ms or more
  int64_t longest_still_ns = 0;   // the longest of those times without an update
  int test_pad_slow = 0;          // FZGX_TEST_VIRTUAL_PAD's slow updates so far
  int64_t cpu_ns = -1;            // the input thread's CPU time, known once it ended (stop()); -1: not known
};
Stats stats();

// Development (UI scripts' "pad" commands, src/app/ui/launcher.h): presses (or lets go) a button (SDL_GamepadButton
// numbering) of FZGX_TEST_VIRTUAL_PAD's virtual gamepad number `pad` (0 = the first); the input thread sets it before
// its next update. False when there is no such gamepad. (A window without keyboard focus, as the tests' hidden ones,
// gets the change only with SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS=1: SDL drops gamepad changes otherwise.)
bool test_pad_button(int button, bool down, int pad = 0);
// SDL's id of FZGX_TEST_VIRTUAL_PAD's virtual gamepad number `pad` (0: none).
uint32_t test_pad_id(int pad = 0);
// Tests: called by set_directinput right after SDL's gamepads started again with the new hint, before the gamepads are
// read again (a test attaches its virtual gamepads there, as SDL's detection finds real ones); nullptr: none.
void set_restart_hook(void (*hook)());

}  // namespace fzgx::port::pad::host
