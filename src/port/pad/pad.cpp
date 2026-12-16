// PAD API on SDL3: four GameCube controller ports fed by host gamepads and the keyboard
// (docs/INPUT_AND_SAVES.md). Console semantics kept: a port reports PAD_ERR_NO_CONTROLLER until a
// PADReset/PADRecalibrate finds a controller in it (PADInit resets all four), values are relative to
// the origin taken at that reset, PADRead does not clamp (the game calls PADClamp), PADRead returns
// the mask of ports whose controller has a rumble motor.
//
// SDL use: the app initialises SDL (with SDL_INIT_GAMEPAD) and pumps events on its main thread. The gamepads are
// read by the input thread (host_gamepads.h): PADRead takes their state from its snapshot and queues rumble requests
// to it, so no SDL gamepad call runs on the game thread (FZGX_INPUT_THREAD=0: the calls are made here, as before
// 0.2.1). The keyboard's state is read here (SDL's keyboard state array, which the app's event pump keeps). Without an
// initialised gamepad subsystem PADInit initialises it itself. Headless runs (tests) use no SDL devices at all; input
// comes from set_injected_input().
#include "dolphin/pad.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "host_gamepads.h"
#include "pad_internal.h"
#include "port.h"

namespace fzgx::port::pad {

namespace {

constexpr uint32_t kRumbleDurationMs = 250;  // SDL rumble length; refreshed while the motor runs
constexpr uint64_t kRumbleRefreshMs = 100;

struct PortState {
  bool enabled = false;  // a reset found a controller here (console: the channel is being polled)
  Origin origin;
  u32 motor = PAD_MOTOR_STOP;
  uint64_t rumble_issued_ms = 0;
  bool injected = false;
  PADStatus injected_raw{};
  PADStatus last_raw{};    // sample() of the last PADRead (last_input)
  bool last_read = false;  // ... and whether the port had a controller then
  u16 held_at_resume = 0;  // set_paused(false, mask_held): host buttons read as released until let go
};

struct OpenPad {
  std::string guid;
  std::string name;  // for the session log
  bool rumble = false;
};

bool g_initialized = false;
bool g_sdl = false;       // SDL gamepad subsystem usable
bool g_own_sdl = false;   // initialised by us: nobody else pumps SDL events
bool g_keyboard = false;  // keyboard input available (not headless)
Settings g_settings;
void (*g_read_hook)(PADStatus* status) = nullptr;  // set_read_hook
u32 g_analog_mode = PAD_MODE_3;                    // the console library's default
PortState g_port[PAD_MAX_CONTROLLERS];
uint32_t g_assigned[PAD_MAX_CONTROLLERS] = {};
std::map<uint32_t, OpenPad> g_pads;  // the connected gamepads by SDL_JoystickID = connection order
uint64_t g_pads_generation = 0;      // host::refresh()'s generation that g_pads and g_devices show
std::vector<Device> g_devices;       // g_pads with their stable keys (assign_ports)
bool g_paused = false;               // set_paused: the motors are off
bool g_test_keyboard = false;        // set_test_keyboard in use (else the real keyboard)
bool g_test_key_buf[SDL_SCANCODE_COUNT] = {};

constexpr u32 chan_bit(int chan) { return PAD_CHAN0_BIT >> chan; }

void load_settings_file() {
  default_settings(g_settings);
  const std::string path = settings_path();
  if (!path.empty() && !load_settings(g_settings, path)) {
    // First run: write the defaults so the user can edit them.
    if (!save_settings(g_settings, path)) log("pad: could not write %s\n", path.c_str());
  }
  sanitize(g_settings);
  // the session log: what feeds each controller port
  std::string ports;
  for (int port = 0; port < PAD_MAX_CONTROLLERS; port++) {
    const PortSettings& p = g_settings.port[port];
    ports += (port ? "; " : "") + std::to_string(port + 1) + " " +
             (!p.enabled ? std::string("off") : (p.keyboard ? "keyboard + " : "") + std::string("gamepad ") + p.gamepad);
  }
  log("pad: controller ports: %s\n", ports.c_str());
}

void refresh_devices() {
  if (!g_sdl) {
    std::fill(std::begin(g_assigned), std::end(g_assigned), 0u);
    return;
  }
  // The input thread: its latest list (no SDL call). Direct (FZGX_INPUT_THREAD=0): SDL's gamepads are checked now, on
  // this thread, inside the stall catcher's marker "gamepad check (SDL)" (docs/DIAGNOSTICS.md "Stalls").
  uint64_t generation = 0;
  const std::vector<host::Gamepad>& list = host::refresh(&generation);
  if (generation != g_pads_generation) {
    g_pads_generation = generation;
    for (auto it = g_pads.begin(); it != g_pads.end();) {
      const uint32_t id = it->first;
      if (std::none_of(list.begin(), list.end(), [id](const host::Gamepad& g) { return g.id == id; })) {
        log("pad: gamepad disconnected: %s (%s)\n", it->second.name.c_str(), it->second.guid.c_str());
        it = g_pads.erase(it);
      } else {
        ++it;
      }
    }
    for (const host::Gamepad& g : list) {
      if (g_pads.count(g.id)) continue;
      g_pads[g.id] = OpenPad{g.guid, g.name, g.rumble};
      log("pad: gamepad connected: %s (%s, type %s, %s)\n", g.name.c_str(), g.guid.c_str(), g.type.c_str(),
          g.rumble ? "rumble" : "no rumble");
    }
    // Stable keys: the GUID, with "/2", "/3" for further identical pads in connection order.
    g_devices.clear();
    std::map<std::string, int> seen;
    for (const auto& [id, op] : g_pads) {
      const int n = ++seen[op.guid];
      g_devices.push_back({id, n == 1 ? op.guid : op.guid + "/" + std::to_string(n)});
    }
  }
  assign_ports(g_devices, g_settings, g_assigned);
  // the session log shows every change of the gamepads' ports
  static uint32_t s_logged[PAD_MAX_CONTROLLERS] = {};
  for (int port = 0; port < PAD_MAX_CONTROLLERS; port++) {
    if (g_assigned[port] == s_logged[port]) continue;
    s_logged[port] = g_assigned[port];
    const auto it = g_pads.find(g_assigned[port]);
    if (it != g_pads.end()) {
      log("pad: controller %d <- gamepad %s\n", port + 1, it->second.name.c_str());
    } else {
      log("pad: controller %d <- no gamepad%s\n", port + 1, g_settings.port[port].keyboard ? " (keyboard)" : "");
    }
  }
}

const OpenPad* pad_of(int port) {
  if (!g_assigned[port]) return nullptr;
  const auto it = g_pads.find(g_assigned[port]);
  return it == g_pads.end() ? nullptr : &it->second;
}

bool present(int port) {
  const PortSettings& p = g_settings.port[port];
  if (!p.enabled) return false;
  return g_port[port].injected || (p.keyboard && (g_keyboard || g_test_keyboard)) || pad_of(port) != nullptr;
}

bool has_motor(int port) {
  if (g_port[port].injected) return false;
  const OpenPad* op = pad_of(port);
  return op && op->rumble;
}

// Host input of a port, mapped and reduced to the current analog mode (before the origin).
PADStatus sample(int port) {
  PADStatus raw{};
  if (g_port[port].injected) {
    raw = g_port[port].injected_raw;
  } else {
    const PortSettings& p = g_settings.port[port];
    GamepadState gs;
    const GamepadState* gp = nullptr;
    if (pad_of(port)) {
      host::state(g_assigned[port], gs);  // (a pad that went since the last refresh: all released, as SDL reports it)
      gp = &gs;
    }
    const bool* keys = nullptr;
    int num_keys = 0;
    if (p.keyboard && g_test_keyboard) {
      keys = g_test_key_buf;
      num_keys = SDL_SCANCODE_COUNT;
    } else if (p.keyboard && g_keyboard) {
      keys = SDL_GetKeyboardState(&num_keys);
    }
    raw = map_input(p, keys, num_keys, gp);
  }
  g_port[port].last_raw = raw;
  apply_analog_mode(raw, g_analog_mode);
  raw.err = PAD_ERR_NONE;
  return raw;
}

void apply_motor(int port, bool refresh_only) {
  PortState& st = g_port[port];
  const OpenPad* op = pad_of(port);
  if (!op || !op->rumble || st.injected) return;
  const PortSettings& p = g_settings.port[port];
  const bool on = st.motor == PAD_MOTOR_RUMBLE && p.rumble && p.rumble_strength > 0 && !g_paused;
  const uint64_t t = SDL_GetTicks();
  if (on) {
    if (refresh_only && t - st.rumble_issued_ms < kRumbleRefreshMs) return;
    // The GameCube motor is either on or off; both host motors run at the chosen strength (the
    // high-frequency one at half, which feels closer to the controller's single motor).
    // (the input thread carries the request out; direct: SDL_RumbleGamepad here, inside a stall marker)
    const auto low = static_cast<uint16_t>(0xFFFF * p.rumble_strength / 100);
    host::rumble(g_assigned[port], low, static_cast<uint16_t>(low / 2), kRumbleDurationMs);
    st.rumble_issued_ms = t;
  } else if (!refresh_only) {
    host::rumble(g_assigned[port], 0, 0, 0);
  }
}

void reset_ports(u32 mask) {
  refresh_devices();
  for (int port = 0; port < PAD_MAX_CONTROLLERS; port++) {
    if (!(mask & chan_bit(port))) continue;
    PortState& st = g_port[port];
    if (st.motor != PAD_MOTOR_STOP) {
      st.motor = PAD_MOTOR_STOP;
      apply_motor(port, false);
    }
    st.enabled = present(port);
    st.origin = st.enabled ? capture_origin(sample(port)) : Origin{};
  }
}

}  // namespace

void set_injected_input(int port, const PADStatus* raw) {
  if (port < 0 || port >= PAD_MAX_CONTROLLERS) return;
  g_port[port].injected = raw != nullptr;
  g_port[port].injected_raw = raw ? *raw : PADStatus{};
}

void set_read_hook(void (*hook)(PADStatus* status)) { g_read_hook = hook; }

bool last_input(int port, PADStatus* raw) {
  if (port < 0 || port >= PAD_MAX_CONTROLLERS) return false;
  if (raw) *raw = g_port[port].last_raw;
  return g_port[port].last_read;
}

bool port_connected(int port) {
  if (port < 0 || port >= PAD_MAX_CONTROLLERS) return false;
  refresh_devices();
  return present(port);
}

const Settings& settings() { return g_settings; }

void reload_settings() {
  load_settings_file();
  refresh_devices();
}

void set_paused(bool paused, bool mask_held) {
  if (paused == g_paused) return;
  g_paused = paused;
  refresh_devices();
  for (int port = 0; port < PAD_MAX_CONTROLLERS; port++) {
    PortState& st = g_port[port];
    if (paused) {
      apply_motor(port, false);  // off now; the game's command (st.motor) runs again at the resume
      continue;
    }
    st.held_at_resume = 0;
    if (!mask_held || st.injected || !present(port)) continue;
    const PADStatus keep = st.last_raw;  // last_input() keeps what the game read
    st.held_at_resume = sample(port).button;
    st.last_raw = keep;
  }
}

void set_test_keyboard(const bool* keys, int count) {
  std::fill(std::begin(g_test_key_buf), std::end(g_test_key_buf), false);
  g_test_keyboard = false;
  if (!keys) return;
  for (int i = 0; i < count && i < SDL_SCANCODE_COUNT; i++) g_test_key_buf[i] = keys[i];
  g_test_keyboard = true;
}

void shutdown() {
  for (int port = 0; port < PAD_MAX_CONTROLLERS; port++) {
    g_port[port].motor = PAD_MOTOR_STOP;
    apply_motor(port, false);
    g_port[port] = PortState{};
    g_assigned[port] = 0;
  }
  g_pads.clear();
  g_devices.clear();
  g_pads_generation = 0;
  if (g_own_sdl) {
    // (the app's host gamepads run on until the app stops them; a thread left inside SDL: SDL stays as it is)
    if (host::stop()) SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
  }
  g_sdl = g_own_sdl = g_keyboard = false;
  g_analog_mode = PAD_MODE_3;
  g_initialized = false;
}

}  // namespace fzgx::port::pad

using namespace fzgx::port;
using namespace fzgx::port::pad;

extern "C" {

BOOL PADInit(void) {
  if (g_initialized) return TRUE;
  g_initialized = true;
  load_settings_file();
  g_keyboard = !options().headless;
  if (!options().headless) {
    if (SDL_WasInit(SDL_INIT_GAMEPAD)) {
      g_sdl = true;
    } else if (SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
      g_sdl = g_own_sdl = true;
    } else {
      log("pad: no gamepad support: %s\n", SDL_GetError());
    }
    // the app started the host gamepads already (right after SDL_Init); a tool or test that did not: here
    if (g_sdl) host::start(g_own_sdl);
  }
  g_analog_mode = PAD_MODE_3;
  reset_ports(PAD_CHAN0_BIT | PAD_CHAN1_BIT | PAD_CHAN2_BIT | PAD_CHAN3_BIT);
  return TRUE;
}

BOOL PADReset(u32 mask) {
  if (!g_initialized) PADInit();
  reset_ports(mask);
  return TRUE;
}

BOOL PADRecalibrate(u32 mask) {
  if (!g_initialized) PADInit();
  reset_ports(mask);
  return TRUE;
}

u32 PADRead(PADStatus* status) {
  if (!g_initialized) PADInit();
  if (g_read_hook) g_read_hook(status);
  refresh_devices();
  host::game_read();  // the watch of "the controls stood still" (host_gamepads.h; only logs)
  u32 motors = 0;
  for (int port = 0; port < PAD_MAX_CONTROLLERS; port++) {
    PADStatus& s = status[port];
    PortState& st = g_port[port];
    if (!present(port)) st.enabled = false;  // unplugged: the game must reset the port again
    st.last_read = st.enabled;
    if (!st.enabled) {
      std::memset(&s, 0, sizeof s);
      s.err = PAD_ERR_NO_CONTROLLER;
      continue;
    }
    s = sample(port);
    if (st.held_at_resume != 0) {  // set_paused(false): what was held at the resume reads as released until let go
      st.held_at_resume &= s.button;
      s.button &= static_cast<u16>(~st.held_at_resume);
    }
    apply_origin(s, st.origin);
    if (has_motor(port)) motors |= chan_bit(port);
    apply_motor(port, true);
  }
  return motors;
}

void PADClamp(PADStatus* status) {
  for (int port = 0; port < PAD_MAX_CONTROLLERS; port++)
    if (status[port].err == PAD_ERR_NONE) clamp_octagon(status[port]);
}

void PADClampCircle(PADStatus* status) {
  for (int port = 0; port < PAD_MAX_CONTROLLERS; port++)
    if (status[port].err == PAD_ERR_NONE) clamp_circle(status[port]);
}

void PADControlMotor(s32 chan, u32 command) {
  if (chan < 0 || chan >= PAD_MAX_CONTROLLERS) return;
  if (command > PAD_MOTOR_STOP_HARD) command = PAD_MOTOR_STOP;
  g_port[chan].motor = command;
  apply_motor(chan, false);
}

void PADControlAllMotors(const u32* commandArray) {
  for (int chan = 0; chan < PAD_MAX_CONTROLLERS; chan++) PADControlMotor(chan, commandArray[chan]);
}

void PADSetAnalogMode(u32 mode) { g_analog_mode = mode & 7; }

}  // extern "C"
