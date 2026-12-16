// Host input -> GameCube controller values, analog modes, origin, the console's clamping, and the
// assignment of gamepads to ports. Pure functions (no SDL calls), covered by tests/port/test_pad.cpp.
#include <algorithm>
#include <cmath>

#include "pad_internal.h"

namespace fzgx::port::pad {

namespace {

int round_to_int(float v) { return static_cast<int>(std::lround(v)); }

// ---- the console's clamp (main.dol 0x8001C0C0 ClampStick, 0x8001C1F0 PADClamp) ---------------
// Region constants: rodata 0x8008FF40 = {minTrigger 30, maxTrigger 180, minStick 15, maxStick 72,
// xyStick 40, minSubstick 15, maxSubstick 59, xySubstick 31, radStick 56, radSubstick 44}.
constexpr int kMinTrigger = 30, kMaxTrigger = 180;
constexpr int kMinStick = 15, kMaxStick = 72, kXYStick = 40;
constexpr int kMinSubstick = 15, kMaxSubstick = 59, kXYSubstick = 31;
constexpr int kRadStick = 56, kRadSubstick = 44;

// Octagonal gate: dead zone `min`, axis limit `max`, diagonal limit (xy, xy).
void clamp_stick(s8* px, s8* py, int max, int xy, int min) {
  int x = *px, y = *py;
  int sign_x, sign_y;
  if (x >= 0) {
    sign_x = 1;
  } else {
    sign_x = -1;
    x = -x;
  }
  if (y >= 0) {
    sign_y = 1;
  } else {
    sign_y = -1;
    y = -y;
  }
  x = x <= min ? 0 : x - min;
  y = y <= min ? 0 : y - min;
  if (x == 0 && y == 0) {
    *px = *py = 0;
    return;
  }
  if (xy * y <= xy * x) {
    const int d = xy * x + (max - xy) * y;
    if (xy * max < d) {
      x = static_cast<s8>(xy * max * x / d);
      y = static_cast<s8>(xy * max * y / d);
    }
  } else {
    const int d = xy * y + (max - xy) * x;
    if (xy * max < d) {
      x = static_cast<s8>(xy * max * x / d);
      y = static_cast<s8>(xy * max * y / d);
    }
  }
  *px = static_cast<s8>(sign_x * x);
  *py = static_cast<s8>(sign_y * y);
}

// Circular gate (PADClampCircle; not linked into this game, behaviour of the SDK library).
void clamp_stick_circle(s8* px, s8* py, int radius, int min) {
  int x = *px, y = *py;
  if (-min < x && x < min) x = 0;
  else if (x > 0) x -= min;
  else x += min;
  if (-min < y && y < min) y = 0;
  else if (y > 0) y -= min;
  else y += min;
  const int squared = x * x + y * y;
  if (radius * radius < squared) {
    const int length = static_cast<int>(std::sqrt(static_cast<float>(squared)));
    x = x * radius / length;
    y = y * radius / length;
  }
  *px = static_cast<s8>(x);
  *py = static_cast<s8>(y);
}

void clamp_trigger(u8* pt, int min, int max) {
  int t = *pt;
  if (t <= min) {
    t = 0;
  } else {
    if (max < t) t = max;
    t -= min;
  }
  *pt = static_cast<u8>(t);
}

struct Vec2 {
  float x = 0, y = 0;
};

float length(Vec2 v) { return std::sqrt(v.x * v.x + v.y * v.y); }

Vec2 clamp_unit(Vec2 v) {
  const float m = length(v);
  if (m > 1.0f) {
    v.x /= m;
    v.y /= m;
  }
  return v;
}

}  // namespace

// ---- mapping -------------------------------------------------------------------------------------

PADStatus map_input(const PortSettings& p, const bool* keys, int num_keys, const GamepadState* gp) {
  auto key_down = [&](int act) {
    if (!keys) return false;
    for (int i = 0; i < 2; i++) {
      const int sc = p.key[act][i];
      if (sc > 0 && sc < num_keys && keys[sc]) return true;
    }
    return false;
  };
  // Gamepad value of an action, 0..1, before any dead zone.
  auto pad_value = [&](int act) -> float {
    if (!gp) return 0.0f;
    const GpBind& b = p.gp[act];
    switch (b.type) {
      case GpBind::kButton:
        return b.index < kMaxGpButtons && gp->button[b.index] ? 1.0f : 0.0f;
      case GpBind::kAxisPos:
      case GpBind::kAxisNeg: {
        if (b.index >= kMaxGpAxes) return 0.0f;
        const float v = b.type == GpBind::kAxisPos ? gp->axis[b.index] : -gp->axis[b.index];
        return std::clamp(v, 0.0f, 1.0f);
      }
      default:
        return 0.0f;
    }
  };

  PADStatus s{};
  auto digital = [&](int act, u16 bit) {
    if (key_down(act) || pad_value(act) >= 0.5f) s.button |= bit;
  };
  digital(kA, PAD_BUTTON_A);
  digital(kB, PAD_BUTTON_B);
  digital(kX, PAD_BUTTON_X);
  digital(kY, PAD_BUTTON_Y);
  digital(kZ, PAD_TRIGGER_Z);
  digital(kStart, PAD_BUTTON_START);
  digital(kDpadUp, PAD_BUTTON_UP);
  digital(kDpadDown, PAD_BUTTON_DOWN);
  digital(kDpadLeft, PAD_BUTTON_LEFT);
  digital(kDpadRight, PAD_BUTTON_RIGHT);

  // Triggers: analog travel; a key or button is a full press. The digital bit clicks at the end of
  // the travel, like the console controller.
  const float click = std::clamp(p.trigger_click, 1, 100) / 100.0f;
  auto trigger = [&](int act, u16 bit, u8& analog) {
    const float t = key_down(act) ? 1.0f : pad_value(act);
    analog = static_cast<u8>(std::clamp(round_to_int(t * kTriggerRange), 0, 255));
    if (t >= click) s.button |= bit;
  };
  trigger(kL, PAD_TRIGGER_L, s.triggerLeft);
  trigger(kR, PAD_TRIGGER_R, s.triggerRight);

  // Sticks: the gamepad vector gets a radial dead zone (rescaled so the response starts at 0);
  // keys give `keyboard_stick` % along their direction (diagonals on the circle). The stronger of
  // the two wins.
  const float dz = std::clamp(p.deadzone, 0, 90) / 100.0f;
  const float kb = std::clamp(p.keyboard_stick, 0, 100) / 100.0f;
  auto stick = [&](int up, int down, int left, int right, int range, s8& out_x, s8& out_y) {
    Vec2 g{pad_value(right) - pad_value(left), pad_value(up) - pad_value(down)};
    g = clamp_unit(g);
    const float gm = length(g);
    if (gm <= dz) {
      g = {};
    } else {
      const float scale = (gm - dz) / (1.0f - dz) / gm;
      g.x *= scale;
      g.y *= scale;
    }
    Vec2 k{(key_down(right) ? 1.0f : 0.0f) - (key_down(left) ? 1.0f : 0.0f),
           (key_down(up) ? 1.0f : 0.0f) - (key_down(down) ? 1.0f : 0.0f)};
    k = clamp_unit(k);
    k.x *= kb;
    k.y *= kb;
    const Vec2 v = length(k) > length(g) ? k : g;
    out_x = static_cast<s8>(std::clamp(round_to_int(v.x * range), -128, 127));
    out_y = static_cast<s8>(std::clamp(round_to_int(v.y * range), -128, 127));
  };
  stick(kStickUp, kStickDown, kStickLeft, kStickRight, kStickRange, s.stickX, s.stickY);
  stick(kCStickUp, kCStickDown, kCStickLeft, kCStickRight, kSubstickRange, s.substickX, s.substickY);

  s.analogA = 0;  // GameCube A/B have no analog sensor worth reporting
  s.analogB = 0;
  s.err = PAD_ERR_NONE;
  return s;
}

void apply_analog_mode(PADStatus& s, uint32_t mode) {
  auto q4u = [](u8& v) { v = static_cast<u8>(v & 0xF0); };
  auto q4s = [](s8& v) { v = static_cast<s8>(((v + 128) & 0xF0) - 128); };
  switch (mode) {
    case PAD_MODE_1:  // substick 4 bit, triggers 8 bit, A/B 4 bit
      q4s(s.substickX);
      q4s(s.substickY);
      q4u(s.analogA);
      q4u(s.analogB);
      break;
    case PAD_MODE_2:  // substick 4 bit, triggers 4 bit, A/B 8 bit
      q4s(s.substickX);
      q4s(s.substickY);
      q4u(s.triggerLeft);
      q4u(s.triggerRight);
      break;
    case PAD_MODE_3:  // everything 8 bit, no A/B (the game's mode)
      s.analogA = s.analogB = 0;
      break;
    case PAD_MODE_4:  // substick 8 bit, no triggers, A/B 8 bit
      s.triggerLeft = s.triggerRight = 0;
      break;
    default:  // modes 0, 5-7: triggers and A/B at 4 bit
      q4u(s.triggerLeft);
      q4u(s.triggerRight);
      q4u(s.analogA);
      q4u(s.analogB);
      break;
  }
}

// ---- origin -------------------------------------------------------------------------------------

Origin capture_origin(const PADStatus& raw) {
  auto st = [](int v) { return std::clamp(v, -kStickOriginTolerance, kStickOriginTolerance); };
  auto tr = [](int v) { return std::clamp(v, 0, kTriggerOriginTolerance); };
  Origin o;
  o.stick_x = st(raw.stickX);
  o.stick_y = st(raw.stickY);
  o.sub_x = st(raw.substickX);
  o.sub_y = st(raw.substickY);
  o.trig_l = tr(raw.triggerLeft);
  o.trig_r = tr(raw.triggerRight);
  return o;
}

void apply_origin(PADStatus& s, const Origin& o) {
  auto st = [](int v) { return static_cast<s8>(std::clamp(v, -128, 127)); };
  auto tr = [](int v) { return static_cast<u8>(std::clamp(v, 0, 255)); };
  s.stickX = st(s.stickX - o.stick_x);
  s.stickY = st(s.stickY - o.stick_y);
  s.substickX = st(s.substickX - o.sub_x);
  s.substickY = st(s.substickY - o.sub_y);
  s.triggerLeft = tr(s.triggerLeft - o.trig_l);
  s.triggerRight = tr(s.triggerRight - o.trig_r);
}

// ---- clamping -------------------------------------------------------------------------------------

void clamp_octagon(PADStatus& s) {
  clamp_stick(&s.stickX, &s.stickY, kMaxStick, kXYStick, kMinStick);
  clamp_stick(&s.substickX, &s.substickY, kMaxSubstick, kXYSubstick, kMinSubstick);
  clamp_trigger(&s.triggerLeft, kMinTrigger, kMaxTrigger);
  clamp_trigger(&s.triggerRight, kMinTrigger, kMaxTrigger);
}

void clamp_circle(PADStatus& s) {
  clamp_stick_circle(&s.stickX, &s.stickY, kRadStick, kMinStick);
  clamp_stick_circle(&s.substickX, &s.substickY, kRadSubstick, kMinSubstick);
  clamp_trigger(&s.triggerLeft, kMinTrigger, kMaxTrigger);
  clamp_trigger(&s.triggerRight, kMinTrigger, kMaxTrigger);
}

// ---- port assignment --------------------------------------------------------------------------------

void assign_ports(const std::vector<Device>& devices, const Settings& s, uint32_t assigned[PAD_MAX_CONTROLLERS]) {
  auto index_of = [&](uint32_t id) {
    for (size_t i = 0; i < devices.size(); i++)
      if (devices[i].id == id) return static_cast<int>(i);
    return -1;
  };
  auto is_auto = [&](int port) {
    const std::string& g = s.port[port].gamepad;
    return g.empty() || g == "auto";
  };
  auto allowed = [&](int port, const Device& d) {
    const PortSettings& p = s.port[port];
    if (!p.enabled || p.gamepad == "none") return false;
    return is_auto(port) || p.gamepad == d.key;
  };
  // A pad some port asks for by name is never handed to an "auto" port.
  auto claimed = [&](const Device& d) {
    for (int port = 0; port < PAD_MAX_CONTROLLERS; port++)
      if (s.port[port].enabled && s.port[port].gamepad == d.key) return true;
    return false;
  };
  std::vector<bool> used(devices.size(), false);
  for (int port = 0; port < PAD_MAX_CONTROLLERS; port++) {
    const int i = assigned[port] ? index_of(assigned[port]) : -1;
    if (i < 0 || used[i] || !allowed(port, devices[i]) || (is_auto(port) && claimed(devices[i]))) {
      assigned[port] = 0;
    } else {
      used[i] = true;
    }
  }
  for (int port = 0; port < PAD_MAX_CONTROLLERS; port++) {
    if (assigned[port] || is_auto(port) || !s.port[port].enabled) continue;
    for (size_t i = 0; i < devices.size(); i++)
      if (!used[i] && devices[i].key == s.port[port].gamepad) {
        assigned[port] = devices[i].id;
        used[i] = true;
        break;
      }
  }
  for (int port = 0; port < PAD_MAX_CONTROLLERS; port++) {
    if (assigned[port] || !is_auto(port) || !s.port[port].enabled) continue;
    for (size_t i = 0; i < devices.size(); i++)
      if (!used[i] && !claimed(devices[i])) {
        assigned[port] = devices[i].id;
        used[i] = true;
        break;
      }
  }
}

}  // namespace fzgx::port::pad
