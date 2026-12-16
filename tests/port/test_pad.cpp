// Controller layer tests: the console's clamp math, analog modes, host input mapping, settings file,
// port assignment, and the PAD/SI API with injected input (headless, no SDL devices).
#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_scancode.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "card/storage.h"
#include "dolphin/pad.h"
#include "dolphin/si.h"
#include "pad/pad_internal.h"
#include "port.h"

using namespace fzgx::port;
using namespace fzgx::port::pad;
namespace fs = std::filesystem;

static int failures = 0;
#define CHECK(cond)                                                                 \
  do {                                                                              \
    if (!(cond)) {                                                                  \
      std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
      failures++;                                                                   \
    }                                                                               \
  } while (0)

static PADStatus stick(int x, int y, int cx = 0, int cy = 0, int l = 0, int r = 0) {
  PADStatus s{};
  s.stickX = static_cast<s8>(x);
  s.stickY = static_cast<s8>(y);
  s.substickX = static_cast<s8>(cx);
  s.substickY = static_cast<s8>(cy);
  s.triggerLeft = static_cast<u8>(l);
  s.triggerRight = static_cast<u8>(r);
  return s;
}

static bool sticks_are(const PADStatus& s, int x, int y, int cx, int cy) {
  return s.stickX == x && s.stickY == y && s.substickX == cx && s.substickY == cy;
}

static void test_clamp() {
  // Octagon (PADClamp): dead zone 15, axis limit 72 (substick 59), diagonal limit 40 (31).
  struct Case {
    int x, y, cx, cy, ex, ey, ecx, ecy;
  };
  const Case cases[] = {
      {87, 0, 74, 0, 72, 0, 59, 0},                // full deflection along an axis = exactly the gate
      {87, 87, 74, 74, 40, 40, 31, 31},            // diagonal corner of the octagon
      {10, -5, 15, -15, 0, 0, 0, 0},               // dead zone (<= 15 on both axes)
      {-50, 30, 16, 0, -35, 15, 1, 0},             // inside the gate: only the dead zone is removed
      {-128, -128, -128, 127, -40, -40, -31, 30},  // 1829 * 112 / 6639 = 30
      {0, 127, 0, -128, 0, 72, 0, -59},
  };
  for (const Case& c : cases) {
    PADStatus s = stick(c.x, c.y, c.cx, c.cy);
    clamp_octagon(s);
    CHECK(sticks_are(s, c.ex, c.ey, c.ecx, c.ecy));
  }
  // Triggers: 0 up to 30, then value - 30 up to 180 - 30.
  const int trig_in[] = {0, 30, 31, 100, 180, 200, 255};
  const int trig_out[] = {0, 0, 1, 70, 150, 150, 150};
  for (size_t i = 0; i < std::size(trig_in); i++) {
    PADStatus s = stick(0, 0, 0, 0, trig_in[i], trig_in[i]);
    clamp_octagon(s);
    CHECK(s.triggerLeft == trig_out[i] && s.triggerRight == trig_out[i]);
  }
  // Circle (PADClampCircle): dead zone 15, radius 56 (substick 44), integer division.
  {
    PADStatus s = stick(87, 0, 0, 74);
    clamp_circle(s);
    CHECK(sticks_are(s, 56, 0, 0, 44));
    s = stick(20, 20, -20, 5);
    clamp_circle(s);
    CHECK(sticks_are(s, 5, 5, -5, 0));
    s = stick(-87, -87);
    clamp_circle(s);  // (-72,-72): length 101 -> -72 * 56 / 101 = -39 (truncated)
    CHECK(sticks_are(s, -39, -39, 0, 0));
  }
  // PADClamp / PADClampCircle skip ports that reported an error.
  PADStatus four[4] = {stick(87, 87), stick(87, 87), stick(87, 87), stick(87, 87)};
  four[2].err = PAD_ERR_NO_CONTROLLER;
  PADClamp(four);
  CHECK(sticks_are(four[0], 40, 40, 0, 0) && sticks_are(four[3], 40, 40, 0, 0));
  CHECK(sticks_are(four[2], 87, 87, 0, 0));
  PADStatus four_c[4] = {stick(87, 0), stick(87, 0), stick(87, 0), stick(87, 0)};
  four_c[1].err = PAD_ERR_TRANSFER;
  PADClampCircle(four_c);
  CHECK(four_c[0].stickX == 56 && four_c[1].stickX == 87);
}

static void test_analog_modes() {
  PADStatus base = stick(-3, 20, 37, -37, 0x7F, 0x81);
  base.analogA = 0x5A;
  base.analogB = 0xA5;
  PADStatus s = base;
  apply_analog_mode(s, PAD_MODE_3);  // the game's mode: everything at 8 bits, no analog A/B
  CHECK(sticks_are(s, -3, 20, 37, -37) && s.triggerLeft == 0x7F && s.triggerRight == 0x81);
  CHECK(s.analogA == 0 && s.analogB == 0);
  s = base;
  apply_analog_mode(s, PAD_MODE_0);  // triggers and A/B at 4 bits
  CHECK(s.triggerLeft == 0x70 && s.triggerRight == 0x80 && s.analogA == 0x50 && s.analogB == 0xA0);
  CHECK(sticks_are(s, -3, 20, 37, -37));
  s = base;
  apply_analog_mode(s, PAD_MODE_1);  // substick at 4 bits (of the raw 0..255 value)
  CHECK(s.substickX == 32 && s.substickY == -48 && s.triggerLeft == 0x7F);
  s = base;
  apply_analog_mode(s, PAD_MODE_4);  // no triggers
  CHECK(s.triggerLeft == 0 && s.triggerRight == 0 && s.analogA == 0x5A);
}

static void test_mapping() {
  Settings set;
  default_settings(set);
  const PortSettings& p = set.port[0];
  bool keys[SDL_SCANCODE_COUNT] = {};

  // Nothing pressed: all centred, no buttons.
  PADStatus s = map_input(p, keys, SDL_SCANCODE_COUNT, nullptr);
  CHECK(s.button == 0 && sticks_are(s, 0, 0, 0, 0) && s.triggerLeft == 0 && s.err == PAD_ERR_NONE);

  // Keys: right + up = diagonal on the circle (87 * 0.7071 = 61.5 -> 62), +y is up.
  keys[SDL_SCANCODE_RIGHT] = keys[SDL_SCANCODE_UP] = true;
  keys[SDL_SCANCODE_X] = true;       // A
  keys[SDL_SCANCODE_RETURN] = true;  // Start
  keys[SDL_SCANCODE_Q] = true;       // L: full press including the digital click
  keys[SDL_SCANCODE_J] = true;       // C-stick left
  s = map_input(p, keys, SDL_SCANCODE_COUNT, nullptr);
  CHECK(s.stickX == 62 && s.stickY == 62);
  CHECK(s.substickX == -kSubstickRange && s.substickY == 0);
  CHECK(s.button == (PAD_BUTTON_A | PAD_BUTTON_START | PAD_TRIGGER_L));
  CHECK(s.triggerLeft == 255 && s.triggerRight == 0);
  // Keys are ignored for a port without keyboard bindings, and with a too-short key array.
  s = map_input(set.port[1], keys, SDL_SCANCODE_COUNT, nullptr);
  CHECK(s.button == 0 && s.stickX == 0);
  s = map_input(p, keys, 4, nullptr);
  CHECK(s.button == 0);

  // Gamepad: full right on the left stick, half trigger, dead zone, buttons.
  GamepadState g;
  g.axis[SDL_GAMEPAD_AXIS_LEFTX] = 1.0f;
  g.axis[SDL_GAMEPAD_AXIS_LEFTY] = 0.05f;  // small down component, kept (radial dead zone)
  g.axis[SDL_GAMEPAD_AXIS_RIGHTX] = 0.05f;
  g.axis[SDL_GAMEPAD_AXIS_RIGHTY] = -1.0f;  // up
  g.axis[SDL_GAMEPAD_AXIS_LEFT_TRIGGER] = 0.5f;
  g.axis[SDL_GAMEPAD_AXIS_RIGHT_TRIGGER] = 1.0f;
  g.button[SDL_GAMEPAD_BUTTON_SOUTH] = true;           // A
  g.button[SDL_GAMEPAD_BUTTON_WEST] = true;            // B
  g.button[SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER] = true;  // Z
  g.button[SDL_GAMEPAD_BUTTON_DPAD_LEFT] = true;
  s = map_input(set.port[1], nullptr, 0, &g);
  CHECK(s.stickX == 87 && s.stickY >= -5 && s.stickY <= 0);
  CHECK(s.substickY == kSubstickRange);
  CHECK(s.triggerLeft == 128 && s.triggerRight == 255);
  CHECK(s.button == (PAD_BUTTON_A | PAD_BUTTON_B | PAD_TRIGGER_Z | PAD_TRIGGER_R | PAD_BUTTON_LEFT));
  GamepadState small;
  small.axis[SDL_GAMEPAD_AXIS_LEFTX] = 0.08f;
  small.axis[SDL_GAMEPAD_AXIS_LEFTY] = -0.05f;
  s = map_input(set.port[1], nullptr, 0, &small);
  CHECK(s.stickX == 0 && s.stickY == 0);
  // Origin capture is limited to a small tolerance; values stay in range.
  const Origin o = capture_origin(stick(30, -3, 2, 0, 100, 5));
  CHECK(o.stick_x == kStickOriginTolerance && o.stick_y == -3 && o.sub_x == 2 && o.trig_l == kTriggerOriginTolerance &&
        o.trig_r == 5);
  s = stick(-128, 127, 0, 0, 3, 255);
  apply_origin(s, o);
  CHECK(s.stickX == -128 && s.stickY == 127 && s.triggerLeft == 0 && s.triggerRight == 250);
}

static void test_names_and_settings(const fs::path& dir) {
  // Key names round-trip, including names that look like INI syntax.
  const int sample_keys[] = {SDL_SCANCODE_X,           SDL_SCANCODE_SPACE, SDL_SCANCODE_SEMICOLON, SDL_SCANCODE_EQUALS,
                             SDL_SCANCODE_LEFTBRACKET, SDL_SCANCODE_KP_8,  SDL_SCANCODE_RETURN};
  for (int k : sample_keys) CHECK(key_from_name(key_name(k)) == k);
  CHECK(key_name(0) == "none" && key_from_name("none") == 0 && key_from_name("") == 0);
  CHECK(key_from_name("x") == SDL_SCANCODE_X);  // case-insensitive

  const GpBind binds[] = {{GpBind::kButton, SDL_GAMEPAD_BUTTON_SOUTH},
                          {GpBind::kButton, SDL_GAMEPAD_BUTTON_DPAD_UP},
                          {GpBind::kAxisPos, SDL_GAMEPAD_AXIS_LEFT_TRIGGER},
                          {GpBind::kAxisNeg, SDL_GAMEPAD_AXIS_LEFTY},
                          {GpBind::kNone, 0}};
  for (const GpBind& b : binds) {
    const GpBind r = gp_from_text(gp_to_text(b));
    CHECK(r.type == b.type && (b.type == GpBind::kNone || r.index == b.index));
  }
  CHECK(gp_from_text("lefttrigger").type == GpBind::kAxisPos);
  CHECK(gp_from_text("+a").type == GpBind::kNone);  // a sign needs an axis
  CHECK(gp_from_text("garbage").type == GpBind::kNone);

  // Settings file round trip.
  Settings a;
  default_settings(a);
  a.port[0].key[kZ][1] = SDL_SCANCODE_SEMICOLON;
  a.port[1].keyboard = true;
  a.port[1].key[kStart][0] = SDL_SCANCODE_KP_ENTER;
  a.port[2].gamepad = "03000000de280000ff11000001000000/2";
  a.port[2].deadzone = 25;
  a.port[3].enabled = false;
  a.port[3].rumble = false;
  a.port[3].gp[kA] = {GpBind::kAxisNeg, SDL_GAMEPAD_AXIS_RIGHTX};
  const std::string path = storage::to_utf8(dir / "input_roundtrip.ini");
  CHECK(save_settings(a, path));
  Settings b;
  default_settings(b);
  CHECK(load_settings(b, path));
  for (int port = 0; port < PAD_MAX_CONTROLLERS; port++) {
    const PortSettings& x = a.port[port];
    const PortSettings& y = b.port[port];
    CHECK(x.enabled == y.enabled && x.keyboard == y.keyboard && x.gamepad == y.gamepad && x.deadzone == y.deadzone);
    CHECK(x.keyboard_stick == y.keyboard_stick && x.trigger_click == y.trigger_click && x.rumble == y.rumble &&
          x.rumble_strength == y.rumble_strength);
    for (int act = 0; act < kActionCount; act++) {
      CHECK(x.key[act][0] == y.key[act][0] && x.key[act][1] == y.key[act][1]);
      CHECK(x.gp[act].type == y.gp[act].type && x.gp[act].index == y.gp[act].index);
    }
  }
  // Out-of-range values are clamped; unknown lines ignored.
  CHECK(storage::write_atomic(
      dir / "input_bad.ini",
      std::string("[port1]\ndeadzone = 400\nbogus = 1\nz.pad = nonsense\n[port9]\nenabled = 0\n")));
  Settings c;
  default_settings(c);
  CHECK(load_settings(c, storage::to_utf8(dir / "input_bad.ini")));
  CHECK(c.port[0].deadzone == 90 && c.port[0].gp[kZ].type == GpBind::kNone && c.port[3].enabled);
  CHECK(!load_settings(c, storage::to_utf8(dir / "missing.ini")));
}

static void test_assignment() {
  Settings s;
  default_settings(s);
  std::vector<Device> devs = {{10, "pad-a"}, {11, "pad-b"}, {12, "pad-a/2"}};
  uint32_t as[4] = {};
  assign_ports(devs, s, as);
  CHECK(as[0] == 10 && as[1] == 11 && as[2] == 12 && as[3] == 0);
  // Sticky: a pad keeps its port when an earlier one disappears.
  devs.erase(devs.begin());
  assign_ports(devs, s, as);
  CHECK(as[0] == 0 && as[1] == 11 && as[2] == 12);
  // Named pads go to their port and are never handed to an "auto" port.
  s.port[3].gamepad = "pad-b";
  uint32_t as2[4] = {};
  assign_ports(devs, s, as2);
  CHECK(as2[3] == 11 && as2[0] == 12 && as2[1] == 0 && as2[2] == 0);
  s.port[0].gamepad = "none";
  s.port[1].enabled = false;
  uint32_t as3[4] = {};
  assign_ports(devs, s, as3);
  CHECK(as3[0] == 0 && as3[1] == 0 && as3[2] == 12 && as3[3] == 11);
}

static void test_api(const fs::path& dir) {
  CHECK(PADInit());
  CHECK(fs::exists(dir / "input.ini"));  // defaults written for the user on first run
  PADStatus st[4];
  std::memset(st, 0x55, sizeof st);
  CHECK(PADRead(st) == 0);
  for (const PADStatus& s : st) CHECK(s.err == PAD_ERR_NO_CONTROLLER && s.button == 0 && s.stickX == 0);
  CHECK(SIProbe(1) == SI_ERROR_NO_RESPONSE);

  // Plugging a controller in: SIProbe sees it at once, PAD only after the game resets the port.
  PADStatus raw = stick(5, -2, 0, 0, 10, 0);
  set_injected_input(1, &raw);
  CHECK(SIProbe(1) == SI_GC_CONTROLLER);
  CHECK((SIProbe(1) & 0xFFFF0000u) != SI_GC_STEERING);
  PADRead(st);
  CHECK(st[1].err == PAD_ERR_NO_CONTROLLER);
  CHECK(PADReset(PAD_CHAN1_BIT));
  PADRead(st);
  CHECK(st[1].err == PAD_ERR_NONE && st[0].err == PAD_ERR_NO_CONTROLLER);
  CHECK(st[1].stickX == 0 && st[1].stickY == 0 && st[1].triggerLeft == 0);  // origin taken at the reset

  // Values are origin-relative; buttons pass through; PADClamp applies the gate.
  raw = stick(87 + 5, 87 - 2, 0, 0, 255, 0);
  raw.button = PAD_BUTTON_A | PAD_TRIGGER_L;
  set_injected_input(1, &raw);
  PADRead(st);
  CHECK(st[1].stickX == 87 && st[1].stickY == 87 && st[1].triggerLeft == 245 && st[1].button == raw.button);
  PADClamp(st);
  CHECK(st[1].stickX == 40 && st[1].stickY == 40 && st[1].triggerLeft == 150);

  // Analog mode applies to the reported values.
  PADSetAnalogMode(PAD_MODE_0);
  raw = stick(5, -2, 0, 0, 0x4F, 0);
  set_injected_input(1, &raw);
  PADRead(st);
  CHECK(st[1].triggerLeft == 0x40 - 10);  // 0x4F at 4 bits, minus the origin taken in mode 3
  PADSetAnalogMode(PAD_MODE_3);

  // Recalibrate takes a new origin.
  raw = stick(3, 3);
  set_injected_input(1, &raw);
  CHECK(PADRecalibrate(PAD_CHAN1_BIT));
  PADRead(st);
  CHECK(st[1].stickX == 0 && st[1].stickY == 0);

  // Unplugging: NO_CONTROLLER, and the port needs a reset after re-plugging.
  set_injected_input(1, nullptr);
  PADRead(st);
  CHECK(st[1].err == PAD_ERR_NO_CONTROLLER);
  set_injected_input(1, &raw);
  PADRead(st);
  CHECK(st[1].err == PAD_ERR_NO_CONTROLLER);
  PADReset(PAD_CHAN1_BIT);
  PADRead(st);
  CHECK(st[1].err == PAD_ERR_NONE);

  // Rumble commands on ports without a motor are accepted and ignored.
  PADControlMotor(1, PAD_MOTOR_RUMBLE);
  const u32 cmds[4] = {PAD_MOTOR_STOP, PAD_MOTOR_STOP_HARD, PAD_MOTOR_STOP, PAD_MOTOR_STOP};
  PADControlAllMotors(cmds);
  PADControlMotor(7, PAD_MOTOR_RUMBLE);
  set_injected_input(1, nullptr);

  // Steering wheel library: never a wheel.
  static int wheel_calls = 0;
  static s32 wheel_result = 0;
  CHECK(SIResetSteeringAsync(0, [](s32 chan, s32 r) {
          wheel_calls++;
          wheel_result = r + chan * 100;
        }) == SI_STEERING_ERR_NONE);
  CHECK(SIResetSteeringAsync(0, nullptr) == SI_STEERING_ERR_BUSY);
  CHECK(wheel_calls == 0);
  safe_point();
  CHECK(wheel_calls == 1 && wheel_result == SI_STEERING_ERR_NO_CONTROLLER);
  SISteeringStatus ws{};
  CHECK(SIReadSteering(2, &ws) == SI_STEERING_ERR_NO_CONTROLLER && ws.err == SI_STEERING_ERR_NO_CONTROLLER);
  CHECK(SIReadSteering(2, nullptr) == SI_STEERING_ERR_NO_CONTROLLER);
  SISteeringPollCallback cb = [] {};
  CHECK(SISetSteeringCallback(cb) == nullptr && SISetSteeringCallback(nullptr) == cb);
  SIControlSteering(0, 0x600, 200);

  pad::shutdown();
}

int main() {
  const fs::path dir = fs::temp_directory_path() / "fzgx_test_pad";
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(dir);

  InitOptions opt;
  opt.save_dir = storage::to_utf8(dir);
  opt.virtual_time = true;
  opt.headless = true;
  opt.arena_size = 1u << 20;
  init(opt);

  test_clamp();
  test_analog_modes();
  test_mapping();
  test_names_and_settings(dir);
  test_assignment();
  test_api(dir);

  fs::remove_all(dir, ec);
  if (failures) {
    std::fprintf(stderr, "%d check(s) failed\n", failures);
    return 1;
  }
  std::printf("all pad tests passed\n");
  return 0;
}
