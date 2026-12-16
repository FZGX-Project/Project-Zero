// Controller layer internals: settings, host -> GameCube mapping (pure, unit-tested), device
// bookkeeping. See docs/INPUT_AND_SAVES.md.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "dolphin/pad.h"

namespace fzgx::port::pad {

// ---- GameCube value ranges ---------------------------------------------------------------------
// Full deflection along an axis, origin-relative. These are the console's own clamp limits
// (PADClamp region: max + dead zone = 72 + 15 and 59 + 15), i.e. what an official controller's
// octagonal gate delivers.
constexpr int kStickRange = 87;
constexpr int kSubstickRange = 74;
constexpr int kTriggerRange = 255;
// PADReset/PADRecalibrate take the current position as origin, but natively only within this
// tolerance (host gamepads are already calibrated; a stick held during a reset must not skew the
// center).
constexpr int kStickOriginTolerance = 8;
constexpr int kTriggerOriginTolerance = 24;

// ---- actions and bindings ----------------------------------------------------------------------

enum Action {
  kA,
  kB,
  kX,
  kY,
  kZ,
  kStart,
  kL,
  kR,
  kDpadUp,
  kDpadDown,
  kDpadLeft,
  kDpadRight,
  kStickUp,
  kStickDown,
  kStickLeft,
  kStickRight,
  kCStickUp,
  kCStickDown,
  kCStickLeft,
  kCStickRight,
  kActionCount
};

const char* action_key(int action);    // INI key: "a", "dpad_up", "stick_left", ...
const char* action_label(int action);  // human name

// Gamepad source: SDL gamepad button or half axis (SDL_GamepadButton / SDL_GamepadAxis numbering).
struct GpBind {
  enum Type : uint8_t { kNone, kButton, kAxisPos, kAxisNeg };
  Type type = kNone;
  uint8_t index = 0;
};

constexpr int kMaxGpButtons = 32;
constexpr int kMaxGpAxes = 8;
// SDL axis numbering of the triggers (SDL_GAMEPAD_AXIS_LEFT_TRIGGER / RIGHT_TRIGGER).
constexpr int kAxisLeftTrigger = 4;
constexpr int kAxisRightTrigger = 5;

struct PortSettings {
  bool enabled = true;           // port can be connected at all
  bool keyboard = false;         // keyboard feeds this port
  std::string gamepad = "auto";  // "auto", "none" or a gamepad key (SDL GUID, "GUID/2" for the 2nd)
  int deadzone = 10;             // % radial dead zone on host sticks (before the console's own)
  int keyboard_stick = 100;      // % deflection for stick keys
  int trigger_click = 95;        // % trigger travel where the digital L/R click happens
  bool rumble = true;
  int rumble_strength = 75;       // %
  int key[kActionCount][2] = {};  // SDL scancodes (0 = none), two per action
  GpBind gp[kActionCount];
};

struct Settings {
  PortSettings port[PAD_MAX_CONTROLLERS];
};

void default_settings(Settings& s);
void sanitize(Settings& s);
bool load_settings(Settings& s, const std::string& path);  // false if the file does not exist
bool save_settings(const Settings& s, const std::string& path);
std::string settings_text(const Settings& s);  // input.ini's text as save_settings writes it
std::string settings_path();                   // <save_dir>/input.ini ("" without a save folder)

std::string key_name(int scancode);
int key_from_name(const std::string& name);
std::string gp_to_text(const GpBind& b);
GpBind gp_from_text(const std::string& text);

// ---- mapping -----------------------------------------------------------------------------------

// One gamepad's state: buttons pressed, axes normalised to -1..1 (sticks; +y = down as in SDL)
// and 0..1 (triggers).
struct GamepadState {
  bool button[kMaxGpButtons] = {};
  float axis[kMaxGpAxes] = {};
};

// Maps host input to GameCube values (origin-relative, before PADClamp): sticks +-kStickRange /
// +-kSubstickRange with +y = up, triggers 0..255 with the digital bit at trigger_click. `keys` is
// the SDL scancode state array (may be null), `gp` the assigned gamepad (may be null).
PADStatus map_input(const PortSettings& p, const bool* keys, int num_keys, const GamepadState* gp);

// Reduces precision as the console's analog report modes do (mode 3 keeps everything at 8 bits).
void apply_analog_mode(PADStatus& s, uint32_t mode);

// Origin handling: values relative to the captured origin, clamped to the s8/u8 ranges.
struct Origin {
  int stick_x = 0, stick_y = 0, sub_x = 0, sub_y = 0, trig_l = 0, trig_r = 0;
};
Origin capture_origin(const PADStatus& raw);
void apply_origin(PADStatus& s, const Origin& o);

// Console clamping (PADClamp / PADClampCircle) of one controller's values.
void clamp_octagon(PADStatus& s);
void clamp_circle(PADStatus& s);

// ---- port assignment ---------------------------------------------------------------------------

struct Device {
  uint32_t id = 0;  // SDL_JoystickID (unique per connection)
  std::string key;  // stable identity for the INI: GUID, "GUID/2" for a second identical pad
};

// Sticky assignment of gamepads to ports: a port keeps its pad while it stays connected; ports
// naming a key get that pad; free "auto" ports get the remaining pads in connection order.
// `assigned` holds device ids (0 = none) and is updated in place.
void assign_ports(const std::vector<Device>& devices, const Settings& s, uint32_t assigned[PAD_MAX_CONTROLLERS]);

// ---- runtime (pad.cpp) ---------------------------------------------------------------------------
// Everything below runs on the game context (the PAD API is not called from host threads).

// Feeds `raw` (host-mapped values as map_input() returns them: origin-relative, before the analog
// mode, the origin and PADClamp) to `port` in place of the host devices; the port counts as a
// connected controller without rumble. nullptr returns the port to host input. For tests, scripted
// input and replays.
void set_injected_input(int port, const PADStatus* raw);
// A controller is plugged into `port` (host device, keyboard or injected input); SIProbe's answer.
bool port_connected(int port);
// Diagnostics (problem reports' input history, docs/DIAGNOSTICS.md): what `port` delivered at the last PADRead, in the
// form set_injected_input() takes (map_input()'s values, before the analog mode, the origin and PADClamp), so that an
// input script can play it again; false when no controller was connected to the port then.
bool last_input(int port, PADStatus* raw);
// The active settings; reload_settings() re-reads input.ini (after a settings UI saved it).
const Settings& settings();
void reload_settings();
// The in-game menu (docs/SETTINGS.md): while paused the rumble motors are off (the game's motor commands are kept and
// run again at the resume); at the resume the buttons the host's keys and gamepads hold then (the key or button that
// closed the menu) read as released until they are let go, so they do not reach the game. A press the game read before
// the menu opened is not taken back: the Start of the gamepad combination usually reaches the game in the frame the
// menu opens (pressed during the retrace wait, it is in the input thread's state that PADRead reads right after the
// wait, and its window event, which completes the combination, is pumped only at the frame's end, VIWaitForRetrace;
// docs/PROBLEMS.md P-970, kept as it is). Injected input (scripts, replays) is never changed.
void set_paused(bool paused, bool mask_held = true);
// Development (input scripts' "!keys=...", headless tests of the controls): `keys` (SDL scancode state, `count`
// entries; copied) replaces the host keyboard for every port with the keyboard on, also headless; nullptr: back to
// the real keyboard (none headless).
void set_test_keyboard(const bool* keys, int count);
// Closes host devices and forgets all state (PADInit starts over). For tests and shut-down.
void shutdown();
// Development hook (the state log's race input, docs/TESTING.md): called at the start of every
// PADRead with the game's status buffer, before the ports are sampled, so that it can set this read's injected input.
// nullptr: none.
void set_read_hook(void (*hook)(PADStatus* status));

}  // namespace fzgx::port::pad
