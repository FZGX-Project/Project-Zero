// Controller settings: defaults, validation, the input.ini file, key and gamepad input names.
#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_scancode.h>

#include <algorithm>
#include <cstdlib>
#include <string>

#include "card/storage.h"
#include "pad_internal.h"
#include "port.h"

namespace fzgx::port::pad {

namespace {

struct ActionName {
  const char* key;
  const char* label;
};

constexpr ActionName kActionNames[kActionCount] = {
    {"a", "A"},
    {"b", "B"},
    {"x", "X"},
    {"y", "Y"},
    {"z", "Z"},
    {"start", "Start/Pause"},
    {"l", "L (analog)"},
    {"r", "R (analog)"},
    {"dpad_up", "D-pad up"},
    {"dpad_down", "D-pad down"},
    {"dpad_left", "D-pad left"},
    {"dpad_right", "D-pad right"},
    {"stick_up", "Control stick up"},
    {"stick_down", "Control stick down"},
    {"stick_left", "Control stick left"},
    {"stick_right", "Control stick right"},
    {"cstick_up", "C-stick up"},
    {"cstick_down", "C-stick down"},
    {"cstick_left", "C-stick left"},
    {"cstick_right", "C-stick right"},
};

GpBind button(SDL_GamepadButton b) { return {GpBind::kButton, static_cast<uint8_t>(b)}; }
GpBind axis_pos(SDL_GamepadAxis a) { return {GpBind::kAxisPos, static_cast<uint8_t>(a)}; }
GpBind axis_neg(SDL_GamepadAxis a) { return {GpBind::kAxisNeg, static_cast<uint8_t>(a)}; }

bool parse_int(const std::string& s, int& out) {
  if (s.empty()) return false;
  char* end = nullptr;
  const long v = std::strtol(s.c_str(), &end, 10);
  if (!end || *end) return false;
  out = static_cast<int>(std::clamp(v, -1000000L, 1000000L));
  return true;
}

bool parse_bool(const std::string& s, bool& out) {
  const std::string v = storage::lower(s);
  if (v == "1" || v == "true" || v == "yes" || v == "on") {
    out = true;
    return true;
  }
  if (v == "0" || v == "false" || v == "no" || v == "off") {
    out = false;
    return true;
  }
  return false;
}

int action_from_key(const std::string& key) {
  for (int i = 0; i < kActionCount; i++)
    if (key == kActionNames[i].key) return i;
  return -1;
}

}  // namespace

const char* action_key(int action) { return action >= 0 && action < kActionCount ? kActionNames[action].key : ""; }
const char* action_label(int action) { return action >= 0 && action < kActionCount ? kActionNames[action].label : ""; }

void default_settings(Settings& s) {
  for (int port = 0; port < PAD_MAX_CONTROLLERS; port++) {
    PortSettings& p = s.port[port];
    p = PortSettings{};
    p.keyboard = port == 0;  // the keyboard plays on port 1 next to the first gamepad
    // GameCube button positions on a standard gamepad: A = south (main button), B = west,
    // X = east, Y = north; Z on the right shoulder; L/R on the analog triggers.
    p.gp[kA] = button(SDL_GAMEPAD_BUTTON_SOUTH);
    p.gp[kB] = button(SDL_GAMEPAD_BUTTON_WEST);
    p.gp[kX] = button(SDL_GAMEPAD_BUTTON_EAST);
    p.gp[kY] = button(SDL_GAMEPAD_BUTTON_NORTH);
    p.gp[kZ] = button(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
    p.gp[kStart] = button(SDL_GAMEPAD_BUTTON_START);
    p.gp[kL] = axis_pos(SDL_GAMEPAD_AXIS_LEFT_TRIGGER);
    p.gp[kR] = axis_pos(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);
    p.gp[kDpadUp] = button(SDL_GAMEPAD_BUTTON_DPAD_UP);
    p.gp[kDpadDown] = button(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    p.gp[kDpadLeft] = button(SDL_GAMEPAD_BUTTON_DPAD_LEFT);
    p.gp[kDpadRight] = button(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
    p.gp[kStickUp] = axis_neg(SDL_GAMEPAD_AXIS_LEFTY);
    p.gp[kStickDown] = axis_pos(SDL_GAMEPAD_AXIS_LEFTY);
    p.gp[kStickLeft] = axis_neg(SDL_GAMEPAD_AXIS_LEFTX);
    p.gp[kStickRight] = axis_pos(SDL_GAMEPAD_AXIS_LEFTX);
    p.gp[kCStickUp] = axis_neg(SDL_GAMEPAD_AXIS_RIGHTY);
    p.gp[kCStickDown] = axis_pos(SDL_GAMEPAD_AXIS_RIGHTY);
    p.gp[kCStickLeft] = axis_neg(SDL_GAMEPAD_AXIS_RIGHTX);
    p.gp[kCStickRight] = axis_pos(SDL_GAMEPAD_AXIS_RIGHTX);
    if (port == 0) {
      p.key[kA][0] = SDL_SCANCODE_X;
      p.key[kA][1] = SDL_SCANCODE_SPACE;
      p.key[kB][0] = SDL_SCANCODE_Z;
      p.key[kX][0] = SDL_SCANCODE_C;
      p.key[kY][0] = SDL_SCANCODE_S;
      p.key[kZ][0] = SDL_SCANCODE_D;
      p.key[kStart][0] = SDL_SCANCODE_RETURN;
      p.key[kL][0] = SDL_SCANCODE_Q;
      p.key[kR][0] = SDL_SCANCODE_W;
      p.key[kDpadUp][0] = SDL_SCANCODE_T;
      p.key[kDpadDown][0] = SDL_SCANCODE_G;
      p.key[kDpadLeft][0] = SDL_SCANCODE_F;
      p.key[kDpadRight][0] = SDL_SCANCODE_H;
      p.key[kStickUp][0] = SDL_SCANCODE_UP;
      p.key[kStickDown][0] = SDL_SCANCODE_DOWN;
      p.key[kStickLeft][0] = SDL_SCANCODE_LEFT;
      p.key[kStickRight][0] = SDL_SCANCODE_RIGHT;
      p.key[kCStickUp][0] = SDL_SCANCODE_I;
      p.key[kCStickDown][0] = SDL_SCANCODE_K;
      p.key[kCStickLeft][0] = SDL_SCANCODE_J;
      p.key[kCStickRight][0] = SDL_SCANCODE_L;
    }
  }
}

void sanitize(Settings& s) {
  for (PortSettings& p : s.port) {
    p.deadzone = std::clamp(p.deadzone, 0, 90);
    p.keyboard_stick = std::clamp(p.keyboard_stick, 0, 100);
    p.trigger_click = std::clamp(p.trigger_click, 1, 100);
    p.rumble_strength = std::clamp(p.rumble_strength, 0, 100);
    if (p.gamepad.empty()) p.gamepad = "auto";
    for (int a = 0; a < kActionCount; a++) {
      for (int& k : p.key[a])
        if (k < 0 || k >= SDL_SCANCODE_COUNT) k = 0;
      GpBind& b = p.gp[a];
      const bool bad = (b.type == GpBind::kButton && b.index >= kMaxGpButtons) ||
                       ((b.type == GpBind::kAxisPos || b.type == GpBind::kAxisNeg) && b.index >= kMaxGpAxes) ||
                       b.type > GpBind::kAxisNeg;
      if (bad) b = GpBind{};
    }
  }
}

std::string key_name(int scancode) {
  if (scancode <= 0 || scancode >= SDL_SCANCODE_COUNT) return "none";
  const char* n = SDL_GetScancodeName(static_cast<SDL_Scancode>(scancode));
  if (n && *n) return n;
  return "sc" + std::to_string(scancode);
}

int key_from_name(const std::string& name) {
  const std::string n = storage::trim(name);
  if (n.empty() || storage::lower(n) == "none") return 0;
  if (n.size() > 2 && (n[0] == 's' || n[0] == 'S') && (n[1] == 'c' || n[1] == 'C')) {
    int v = 0;
    if (parse_int(n.substr(2), v) && v > 0 && v < SDL_SCANCODE_COUNT) return v;
  }
  const SDL_Scancode sc = SDL_GetScancodeFromName(n.c_str());
  return sc == SDL_SCANCODE_UNKNOWN ? 0 : static_cast<int>(sc);
}

std::string gp_to_text(const GpBind& b) {
  switch (b.type) {
    case GpBind::kButton: {
      const char* n = SDL_GetGamepadStringForButton(static_cast<SDL_GamepadButton>(b.index));
      return n ? n : "button" + std::to_string(b.index);
    }
    case GpBind::kAxisPos:
    case GpBind::kAxisNeg: {
      const char* n = SDL_GetGamepadStringForAxis(static_cast<SDL_GamepadAxis>(b.index));
      return std::string(b.type == GpBind::kAxisPos ? "+" : "-") + (n ? n : "axis" + std::to_string(b.index));
    }
    default:
      return "none";
  }
}

GpBind gp_from_text(const std::string& text) {
  std::string t = storage::lower(storage::trim(text));
  if (t.empty() || t == "none") return {};
  GpBind::Type axis_type = GpBind::kAxisPos;
  bool signed_axis = false;
  if (t[0] == '+' || t[0] == '-') {
    axis_type = t[0] == '+' ? GpBind::kAxisPos : GpBind::kAxisNeg;
    signed_axis = true;
    t = t.substr(1);
  }
  const SDL_GamepadAxis a = SDL_GetGamepadAxisFromString(t.c_str());
  if (a != SDL_GAMEPAD_AXIS_INVALID && static_cast<int>(a) < kMaxGpAxes) return {axis_type, static_cast<uint8_t>(a)};
  int n = 0;
  if (t.rfind("axis", 0) == 0 && parse_int(t.substr(4), n) && n >= 0 && n < kMaxGpAxes)
    return {axis_type, static_cast<uint8_t>(n)};
  if (signed_axis) return {};
  const SDL_GamepadButton btn = SDL_GetGamepadButtonFromString(t.c_str());
  if (btn != SDL_GAMEPAD_BUTTON_INVALID && static_cast<int>(btn) < kMaxGpButtons)
    return {GpBind::kButton, static_cast<uint8_t>(btn)};
  if (t.rfind("button", 0) == 0 && parse_int(t.substr(6), n) && n >= 0 && n < kMaxGpButtons)
    return {GpBind::kButton, static_cast<uint8_t>(n)};
  return {};
}

std::string settings_path() {
  const std::string& dir = options().save_dir;
  if (dir.empty()) return "";
  return storage::to_utf8(storage::from_utf8(dir) / "input.ini");
}

bool load_settings(Settings& s, const std::string& path) {
  std::vector<storage::IniEntry> ini;
  if (path.empty() || !storage::read_ini(storage::from_utf8(path), ini)) return false;
  for (const storage::IniEntry& e : ini) {
    if (e.section.size() != 5 || e.section.rfind("port", 0) != 0) continue;
    const int port = e.section[4] - '1';
    if (port < 0 || port >= PAD_MAX_CONTROLLERS) continue;
    PortSettings& p = s.port[port];
    const std::string& v = e.value;
    if (e.key == "enabled") {
      parse_bool(v, p.enabled);
    } else if (e.key == "keyboard") {
      parse_bool(v, p.keyboard);
    } else if (e.key == "gamepad") {
      p.gamepad = v;
    } else if (e.key == "deadzone") {
      parse_int(v, p.deadzone);
    } else if (e.key == "keyboard_stick") {
      parse_int(v, p.keyboard_stick);
    } else if (e.key == "trigger_click") {
      parse_int(v, p.trigger_click);
    } else if (e.key == "rumble") {
      parse_bool(v, p.rumble);
    } else if (e.key == "rumble_strength") {
      parse_int(v, p.rumble_strength);
    } else {
      // "<action>.key", "<action>.key2", "<action>.pad"
      const size_t dot = e.key.find('.');
      if (dot == std::string::npos) continue;
      const int act = action_from_key(e.key.substr(0, dot));
      const std::string field = e.key.substr(dot + 1);
      if (act < 0) continue;
      if (field == "key")
        p.key[act][0] = key_from_name(v);
      else if (field == "key2")
        p.key[act][1] = key_from_name(v);
      else if (field == "pad")
        p.gp[act] = gp_from_text(v);
    }
  }
  sanitize(s);
  return true;
}

std::string settings_text(const Settings& s) {
  std::string t;
  t += "; Project Zero: controller settings, one section per GameCube controller port.\n";
  t += "; gamepad = auto (next free gamepad), none, or a gamepad id (SDL GUID; \"GUID/2\" = 2nd identical pad).\n";
  t += "; <action>.key / .key2 = keyboard keys (SDL scancode names, \"none\" = unbound).\n";
  t += "; <action>.pad = gamepad input: button (a b x y back guide start leftstick rightstick\n";
  t += ";   leftshoulder rightshoulder dpup dpdown dpleft dpright ...) or axis direction\n";
  t += ";   (+leftx -leftx +lefty -lefty +rightx -rightx +righty -righty +lefttrigger +righttrigger).\n";
  t += "; deadzone, keyboard_stick, trigger_click and rumble_strength are percentages.\n";
  t += "; Delete this file to restore the defaults.\n";
  for (int port = 0; port < PAD_MAX_CONTROLLERS; port++) {
    const PortSettings& p = s.port[port];
    t += "\n[port" + std::to_string(port + 1) + "]\n";
    t += "enabled = " + std::string(p.enabled ? "1" : "0") + "\n";
    t += "keyboard = " + std::string(p.keyboard ? "1" : "0") + "\n";
    t += "gamepad = " + p.gamepad + "\n";
    t += "deadzone = " + std::to_string(p.deadzone) + "\n";
    t += "keyboard_stick = " + std::to_string(p.keyboard_stick) + "\n";
    t += "trigger_click = " + std::to_string(p.trigger_click) + "\n";
    t += "rumble = " + std::string(p.rumble ? "1" : "0") + "\n";
    t += "rumble_strength = " + std::to_string(p.rumble_strength) + "\n";
    for (int a = 0; a < kActionCount; a++) {
      const std::string k = action_key(a);
      t += k + ".key = " + key_name(p.key[a][0]) + "\n";
      t += k + ".key2 = " + key_name(p.key[a][1]) + "\n";
      t += k + ".pad = " + gp_to_text(p.gp[a]) + "\n";
    }
  }
  return t;
}

bool save_settings(const Settings& s, const std::string& path) {
  if (path.empty()) return false;
  return storage::write_atomic(storage::from_utf8(path), settings_text(s));
}

}  // namespace fzgx::port::pad
