// The settings screen's Controls page (settings_ui.h, docs/SETTINGS.md): four controller ports, what feeds each
// (keyboard, a gamepad), every GameCube input's keys and gamepad input with "press a key / button" capture, the dead
// zone, the rumble, and a live view of the GameCube controller as the game would see it (the controller layer's own
// mapping, pad::map_input, over the keys and gamepads this screen reads itself).
#include <imgui.h>
#include <imgui_internal.h>  // (ImGuiContext::NavHighlightItemUnderNav: the test view's hover rule)

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "settings_ui.h"
#include "ui.h"

namespace fzgx::app::ui {

namespace {

const ImVec4 kAccent(1.00f, 0.55f, 0.12f, 1.0f);
const ImVec4 kGood(0.45f, 0.85f, 0.45f, 1.0f);
const ImVec4 kWarn(1.00f, 0.75f, 0.30f, 1.0f);

float S() { return ui::scale(); }

void hint(const char* text) {
  ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
  ImGui::TextWrapped("%s", text);
  ImGui::PopStyleColor();
}

ImU32 col(float r, float g, float b, float a = 1.0f) { return ImGui::GetColorU32(ImVec4(r, g, b, a)); }

// A gamepad input in words a player knows from any gamepad (input.ini keeps SDL's names: "a", "+lefty", ...).
std::string pad_input_label(const pad::GpBind& b) {
  if (b.type == pad::GpBind::kButton) {
    switch (b.index) {
      case SDL_GAMEPAD_BUTTON_SOUTH: return "Bottom button";
      case SDL_GAMEPAD_BUTTON_EAST: return "Right button";
      case SDL_GAMEPAD_BUTTON_WEST: return "Left button";
      case SDL_GAMEPAD_BUTTON_NORTH: return "Top button";
      case SDL_GAMEPAD_BUTTON_BACK: return "Back";
      case SDL_GAMEPAD_BUTTON_GUIDE: return "Guide";
      case SDL_GAMEPAD_BUTTON_START: return "Start";
      case SDL_GAMEPAD_BUTTON_LEFT_STICK: return "Left stick press";
      case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return "Right stick press";
      case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return "Left shoulder";
      case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return "Right shoulder";
      case SDL_GAMEPAD_BUTTON_DPAD_UP: return "D-pad up";
      case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return "D-pad down";
      case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return "D-pad left";
      case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return "D-pad right";
      default: return pad::gp_to_text(b);
    }
  }
  if (b.type == pad::GpBind::kAxisPos || b.type == pad::GpBind::kAxisNeg) {
    const bool pos = b.type == pad::GpBind::kAxisPos;
    switch (b.index) {
      case SDL_GAMEPAD_AXIS_LEFTX: return pos ? "Left stick right" : "Left stick left";
      case SDL_GAMEPAD_AXIS_LEFTY: return pos ? "Left stick down" : "Left stick up";
      case SDL_GAMEPAD_AXIS_RIGHTX: return pos ? "Right stick right" : "Right stick left";
      case SDL_GAMEPAD_AXIS_RIGHTY: return pos ? "Right stick down" : "Right stick up";
      case SDL_GAMEPAD_AXIS_LEFT_TRIGGER: return pos ? "Left trigger" : "-Left trigger";
      case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER: return pos ? "Right trigger" : "-Right trigger";
      default: return pad::gp_to_text(b);
    }
  }
  return "none";
}

}  // namespace

// ---- gamepads
// ----------------------------------------------------------------------------------------------------------

// The connected gamepads as the controller layer sees them (pad/host_gamepads.h: the input thread's list, or with
// FZGX_INPUT_THREAD=0 SDL's, checked now); the gamepads stay open there (the controller layer reads the same ones).
void SettingsUi::refresh_gamepads() {
  uint64_t generation = 0;
  const std::vector<pad::host::Gamepad>& list = pad::host::refresh(&generation);
  pads_generation_ = generation;
  pads_.clear();
  for (const pad::host::Gamepad& h : list) {
    Gamepad g;
    g.id = (SDL_JoystickID)h.id;
    g.guid = h.guid;
    g.name = h.name == "?" ? "Gamepad" : h.name;
    g.rumble = h.rumble;
    pads_[g.id] = g;
  }
  // the controller layer's stable keys: the GUID, "GUID/2" for a second identical pad (pad.cpp refresh_devices)
  std::map<std::string, int> seen;
  for (auto& [id, g] : pads_) {
    const int n = ++seen[g.guid];
    g.key = n == 1 ? g.guid : g.guid + "/" + std::to_string(n);
  }
}

void SettingsUi::close_gamepads() {
  if (rumble_until_ms_)  // the rumble test's motors off
    for (auto& [id, g] : pads_) pad::host::rumble(id, 0, 0, 0);
  pads_.clear();
}

std::vector<pad::Device> SettingsUi::devices() const {
  std::vector<pad::Device> out;
  for (const auto& [id, g] : pads_) out.push_back({(uint32_t)id, g.key});
  return out;
}

const SettingsUi::Gamepad* SettingsUi::port_gamepad(int port) const {
  uint32_t assigned[PAD_MAX_CONTROLLERS] = {};
  pad::assign_ports(devices(), pad_, assigned);
  const auto it = pads_.find((SDL_JoystickID)assigned[port]);
  return it == pads_.end() ? nullptr : &it->second;
}

PADStatus SettingsUi::port_state(int port) const {
  const pad::PortSettings& p = pad_.port[port];
  if (!p.enabled) return PADStatus{};
  pad::GamepadState gs;
  const pad::GamepadState* gp = nullptr;
  if (const Gamepad* g = port_gamepad(port)) {
    pad::host::state(g->id, gs);  // the live test's view: the input thread's snapshot, as PADRead's
    gp = &gs;
  }
  return pad::map_input(p, p.keyboard ? keys_ : nullptr, SDL_SCANCODE_COUNT, gp);
}

// ---- capture
// -------------------------------------------------------------------------------------------------------------

void SettingsUi::start_capture(int port, int action, int slot) {
  cap_ = Capture{};
  cap_.active = true;
  cap_.port = port;
  cap_.action = action;
  cap_.slot = slot;
  cap_.what = std::string("Controller ") + std::to_string(port + 1) + ", " + pad::action_label(action) +
              (slot == 0   ? ": key"
               : slot == 1 ? ": second key"
                           : ": gamepad");
  cap_.start_ms = SDL_GetTicks();
}

void SettingsUi::start_hotkey_capture(int* target, const std::string& what) {
  cap_ = Capture{};
  cap_.active = true;
  cap_.hotkey = target;
  cap_.what = what;
  cap_.start_ms = SDL_GetTicks();
}

void SettingsUi::finish_capture() {
  cap_ = Capture{};
  set_status("Changed. The settings are saved when you leave this screen.");
}

bool SettingsUi::handle_event(const SDL_Event& e) {
  switch (e.type) {
    case SDL_EVENT_GAMEPAD_ADDED:
    case SDL_EVENT_GAMEPAD_REMOVED:
      refresh_gamepads();
      break;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
      if (e.key.scancode > 0 && e.key.scancode < SDL_SCANCODE_COUNT)
        keys_[e.key.scancode] = e.type == SDL_EVENT_KEY_DOWN;
      break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
      std::fill(std::begin(keys_), std::end(keys_), false);
      break;
    default:
      break;
  }
  if (!cap_.active) return false;
  if (e.type == SDL_EVENT_KEY_DOWN) {
    if (e.key.repeat) return true;
    const SDL_Scancode sc = e.key.scancode;
    if (sc == SDL_SCANCODE_ESCAPE) {
      cap_ = Capture{};
      set_status("Unchanged.");
      return true;
    }
    const bool clear = sc == SDL_SCANCODE_DELETE || sc == SDL_SCANCODE_BACKSPACE;
    if (cap_.hotkey) {
      const settings::Settings before = app_;
      *cap_.hotkey = clear ? 0 : (int)sc;
      finish_capture();
      live_changed(before);
    } else if (cap_.slot < 2) {
      pad_.port[cap_.port].key[cap_.action][cap_.slot] = clear ? 0 : (int)sc;
      finish_capture();
    } else if (clear) {
      pad_.port[cap_.port].gp[cap_.action] = pad::GpBind{};
      finish_capture();
    }
    return true;
  }
  if (e.type == SDL_EVENT_KEY_UP || e.type == SDL_EVENT_TEXT_INPUT || e.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
      e.type == SDL_EVENT_MOUSE_BUTTON_UP)
    return true;  // nothing else reacts while the capture waits
  if (cap_.hotkey || cap_.slot != 2) return false;
  // a gamepad input: from the port's own gamepad, or any when the port has none yet (an event carries SDL's id, which
  // differs from the list's after a restart of SDL's gamepads: pad/host_gamepads.h listed_id)
  const Gamepad* own = port_gamepad(cap_.port);
  auto from_port = [&](SDL_JoystickID which) {
    const auto id = (SDL_JoystickID)pad::host::listed_id((uint32_t)which);
    return !own || pads_.count(id) == 0 || &pads_.at(id) == own;
  };
  if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && from_port(e.gbutton.which)) {
    if (e.gbutton.button < pad::kMaxGpButtons) {
      pad_.port[cap_.port].gp[cap_.action] = {pad::GpBind::kButton, e.gbutton.button};
      nav_pad_suppressed_ = true;
      finish_capture();
    }
    return true;
  }
  if (e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION && from_port(e.gaxis.which) && e.gaxis.axis < pad::kMaxGpAxes) {
    const float v = (float)e.gaxis.value / 32767.0f;
    const bool trigger =
        e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || e.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
    if (trigger ? v > 0.5f : std::fabs(v) > 0.6f) {
      pad_.port[cap_.port].gp[cap_.action] = {v > 0 ? pad::GpBind::kAxisPos : pad::GpBind::kAxisNeg, e.gaxis.axis};
      nav_pad_suppressed_ = true;
      finish_capture();
    }
    return true;
  }
  return false;
}

// ---- the page
// ------------------------------------------------------------------------------------------------------------

// The status line after a click on "Older gamepads (DirectInput)": what set_directinput did (`applied`: it was called;
// not in the development dumps, which have no gamepads).
void SettingsUi::directinput_status(bool applied, pad::host::Change change) {
  using Change = pad::host::Change;
  const char* env = std::getenv("SDL_JOYSTICK_DIRECTINPUT");
  const bool on = pad::host::directinput();
  if (!applied) {
    set_status("Older gamepads: applies at the next start.");
  } else if (change == Change::kDone || (change == Change::kUnchanged && on == app_.older_gamepads)) {
    set_status(on ? "DirectInput is on: older gamepads are found now." : "DirectInput is off.");
  } else if (change == Change::kUnchanged && env && *env) {
    set_status("SDL_JOYSTICK_DIRECTINPUT (environment) decides for this run.");
  } else if (change == Change::kLater) {
    set_status("The gamepads are busy: this applies at the next start.");
  } else if (pad::host::mode() != pad::host::Mode::kOff) {  // kFailed, the gamepads run as before
    set_status("DirectInput could not be switched now: it applies at the next start.", true);
  } else {  // kFailed, and SDL's gamepads did not start again
    set_status("The gamepads could not start again: none until the next start.", true);
  }
}

void SettingsUi::page_controls() {
  // "Older gamepads (DirectInput)": the program's (settings.ini [controls]), for all four ports; applies at once (SDL's
  // gamepads start again with it: apply_live, pad/host_gamepads.h set_directinput)
  {
    const settings::Settings before = app_;
    if (ImGui::Checkbox("Older gamepads (DirectInput)", &app_.older_gamepads)) {
      uint64_t calls_before = 0, calls = 0;
      pad::host::last_change(&calls_before);
      live_changed(before);
      const pad::host::Change change = pad::host::last_change(&calls);
      directinput_status(calls != calls_before, change);
    }
    tag("controls.older_gamepads");
    ui::item_tooltip(
        "Also finds older gamepads through DirectInput: generic PC gamepads in D-input mode, many arcade sticks, "
        "wheels, GameCube-to-USB adapters in PC mode and PlayStation 3 gamepads need it. Xbox gamepads (XInput) and "
        "PlayStation 4 / 5 and Switch Pro gamepads never do.\nOn some PCs it can make the controls pause for a moment (up to about a second) when "
        "Windows reports a device change, such as a USB or Bluetooth device connected or removed.");
    if (!app_.older_gamepads)
      hint("Off: Xbox, PlayStation 4 / 5 and Switch Pro gamepads work; other gamepads may need this.");
  }
  if (ImGui::BeginTabBar("##ports")) {
    for (int port = 0; port < PAD_MAX_CONTROLLERS; port++) {
      char label[32];
      std::snprintf(label, sizeof label, "Controller %d", port + 1);
      if (ImGui::BeginTabItem(label)) {
        port_tab_ = port;
        controls_port(port);
        ImGui::EndTabItem();
      }
      tag((std::string("controls.port") + std::to_string(port + 1)).c_str());
    }
    ImGui::EndTabBar();
  }
}

void SettingsUi::controls_port(int port) {
  pad::PortSettings& p = pad_.port[port];
  const float view_w = 320.0f * S();
  ImGui::BeginChild("##portsettings",
                    ImVec2(ImGui::GetContentRegionAvail().x - view_w - ImGui::GetStyle().ItemSpacing.x, 0));
  ImGui::Checkbox("Plugged in", &p.enabled);
  tag("controls.enabled");
  ui::item_tooltip("Off: the console sees no controller in this port.");
  ImGui::BeginDisabled(!p.enabled);
  ImGui::SameLine(0, 30.0f * S());
  ImGui::Checkbox("Keyboard", &p.keyboard);
  tag("controls.keyboard");
  ui::item_tooltip("The keyboard plays on this controller (by default controller 1).");
  ImGui::SameLine(0, 30.0f * S());
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted("Gamepad");
  ImGui::SameLine();
  {
    // "auto", "none", a connected pad's key, or a remembered key of a pad that is not connected
    auto label_of = [&](const std::string& key) -> std::string {
      if (key.empty() || key == "auto") return "Automatic (the next free gamepad)";
      if (key == "none") return "None";
      for (const auto& [id, g] : pads_)
        if (g.key == key) return g.name;
      return "Not connected (" + key.substr(0, 12) + "...)";
    };
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::BeginCombo("##gamepad", label_of(p.gamepad).c_str())) {
      if (ImGui::Selectable("Automatic (the next free gamepad)", p.gamepad == "auto")) p.gamepad = "auto";
      if (ImGui::Selectable("None", p.gamepad == "none")) p.gamepad = "none";
      for (const auto& [id, g] : pads_) {
        const std::string label = g.name + "##" + g.key;
        if (ImGui::Selectable(label.c_str(), p.gamepad == g.key)) p.gamepad = g.key;
      }
      ImGui::EndCombo();
    }
  }
  // the gamepad chosen for this controller (not Automatic / None) is not connected, and its GUID says only DirectInput
  // finds it (pad/host_gamepads.h directinput_device): with the setting off, that is the likely reason
  const bool chosen_missing =
      p.gamepad != "auto" && p.gamepad != "none" && !p.gamepad.empty() &&
      std::none_of(pads_.begin(), pads_.end(), [&](const auto& e) { return e.second.key == p.gamepad; });
  if (const Gamepad* g = port_gamepad(port)) {
    ImGui::TextColored(kGood, "Gamepad now: %s", g->name.c_str());
  } else if (chosen_missing && !app_.older_gamepads && pad::host::directinput_device(p.gamepad)) {
    ImGui::PushStyleColor(ImGuiCol_Text, kWarn);
    ImGui::TextWrapped(
        "Its gamepad is not connected. It is a DirectInput gamepad: it may need 'Older gamepads "
        "(DirectInput)' (above).");
    ImGui::PopStyleColor();
  } else {
    hint(!pads_.empty()        ? "No gamepad goes to this controller now."
         : app_.older_gamepads ? "No gamepad is connected."
                               : "No gamepad found? Older gamepads need 'Older gamepads (DirectInput)' (above).");
  }

  if (ImGui::BeginTable("##tuning", 2, ImGuiTableFlags_SizingStretchSame)) {
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::SliderInt("##deadzone", &p.deadzone, 0, 90, "Stick dead zone %d %%");
    ui::item_tooltip("Stick movements smaller than this are ignored (worn sticks drift).");
    ImGui::TableSetColumnIndex(1);
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::SliderInt("##kbstick", &p.keyboard_stick, 0, 100, "Stick keys move it %d %%");
    ui::item_tooltip("How far a key of the control stick tilts it.");
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::SliderInt("##click", &p.trigger_click, 1, 100, "L / R click at %d %%");
    ui::item_tooltip("How far an analog trigger travels before L or R clicks (the console's digital press).");
    ImGui::TableSetColumnIndex(1);
    ImGui::Checkbox("Rumble", &p.rumble);
    ImGui::SameLine();
    ImGui::BeginDisabled(!p.rumble);
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 80.0f * S());
    ImGui::SliderInt("##rumble", &p.rumble_strength, 0, 100, "%d %%");
    ImGui::SameLine();
    const Gamepad* g = port_gamepad(port);
    ImGui::BeginDisabled(!g || !g->rumble);
    if (ImGui::Button("Test", ImVec2(-FLT_MIN, 0)) && g) {
      const auto low = (Uint16)(0xFFFF * p.rumble_strength / 100);
      pad::host::rumble(g->id, low, (Uint16)(low / 2), 600);
      rumble_until_ms_ = SDL_GetTicks() + 600;
    }
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    ImGui::EndTable();
  }
  controls_bindings(port);
  ImGui::EndDisabled();
  if (ImGui::Button("Reset this controller to the defaults")) {
    pad::Settings d;
    pad::default_settings(d);
    p = d.port[port];
    set_status("Controller " + std::to_string(port + 1) + " has its default settings again.");
  }
  tag("controls.reset");
  ImGui::EndChild();
  ImGui::SameLine();
  ImGui::BeginChild("##portview", ImVec2(view_w, 0), ImGuiChildFlags_Borders);
  controls_test_view(port);
  // (SettingsUi::draw turns the gamepads' navigation off in the next frame while the pointer rests here - once the mouse
  // was moved or clicked since the last keyboard or gamepad navigation: a pointer only parked where the picture shows
  // up, while a gamepad moves through the menu, does not stop the gamepads; ImGui sets NavHighlightItemUnderNav at
  // every navigation move and clears it when the mouse moves or clicks)
  test_view_hovered_ =
      ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && !ImGui::GetCurrentContext()->NavHighlightItemUnderNav;
  ImGui::EndChild();
  tag("controls.portview");
}

void SettingsUi::controls_bindings(int port) {
  pad::PortSettings& p = pad_.port[port];
  hint("Click an input and press the key, or the gamepad's button, stick or trigger (Escape: cancel, Delete: none).");
  const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY |
                                ImGuiTableFlags_SizingStretchProp;
  const float h =
      ImGui::GetContentRegionAvail().y - ImGui::GetFrameHeightWithSpacing() - ImGui::GetStyle().ItemSpacing.y;
  if (!ImGui::BeginTable("##bindings", 4, flags, ImVec2(0, std::max(h, 120.0f * S())))) return;
  ImGui::TableSetupScrollFreeze(0, 1);
  ImGui::TableSetupColumn("GameCube controller", ImGuiTableColumnFlags_WidthStretch, 1.4f);
  ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthStretch, 1.0f);
  ImGui::TableSetupColumn("Second key", ImGuiTableColumnFlags_WidthStretch, 1.0f);
  ImGui::TableSetupColumn("Gamepad", ImGuiTableColumnFlags_WidthStretch, 1.1f);
  ImGui::TableHeadersRow();
  for (int a = 0; a < pad::kActionCount; a++) {
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(pad::action_label(a));
    for (int slot = 0; slot < 3; slot++) {
      ImGui::TableSetColumnIndex(slot + 1);
      std::string text = slot < 2 ? pad::key_name(p.key[a][slot]) : pad_input_label(p.gp[a]);
      if (text == "none") text = "-";
      const bool waiting = cap_.active && !cap_.hotkey && cap_.port == port && cap_.action == a && cap_.slot == slot;
      if (waiting) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.85f, 0.42f, 0.06f, 1.0f));
      char id[64];
      std::snprintf(id, sizeof id, "%s##b%d_%d_%d", waiting ? "..." : text.c_str(), port, a, slot);
      if (ImGui::Button(id, ImVec2(-FLT_MIN, 0))) start_capture(port, a, slot);
      if (waiting) ImGui::PopStyleColor();
      const std::string t = std::string("controls.") + pad::action_key(a) +
                            (slot == 0   ? ".key"
                             : slot == 1 ? ".key2"
                                         : ".pad");
      tag(t.c_str());
    }
  }
  ImGui::EndTable();
}

// A GameCube controller drawn from the port's state: the sticks in their octagonal gates, the analog triggers with
// their click, the buttons lit while pressed.
void SettingsUi::controls_test_view(int port) {
  const PADStatus s = port_state(port);
  ImGui::TextColored(kAccent, "Controller %d test", port + 1);
  const pad::PortSettings& p = pad_.port[port];
  const Gamepad* g = port_gamepad(port);
  std::string source;
  if (!p.enabled)
    source = "not plugged in";
  else if (p.keyboard && g)
    source = "keyboard + " + g->name;
  else if (p.keyboard)
    source = "keyboard";
  else if (g)
    source = g->name;
  else
    source = "nothing connected";
  hint(source.c_str());
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 o = ImGui::GetCursorScreenPos();
  const float u = (ImGui::GetContentRegionAvail().x) / 300.0f;  // drawing units: 300 wide
  auto P = [&](float x, float y) { return ImVec2(o.x + x * u, o.y + y * u); };
  const ImU32 frame = col(0.35f, 0.42f, 0.58f), dim = col(0.16f, 0.20f, 0.30f), lit = col(1.0f, 0.55f, 0.12f);
  auto pressed = [&](u16 bit) { return (s.button & bit) != 0; };
  // triggers
  auto trigger = [&](float x0, u8 v, bool click, const char* name) {
    dl->AddRectFilled(P(x0, 4), P(x0 + 110, 20), dim, 4 * u);
    dl->AddRectFilled(P(x0, 4), P(x0 + 110 * v / 255.0f, 20), click ? lit : col(0.55f, 0.62f, 0.78f), 4 * u);
    dl->AddText(P(x0 + 4, 22), ImGui::GetColorU32(ImGuiCol_Text), name);
  };
  trigger(10, s.triggerLeft, pressed(PAD_TRIGGER_L), "L");
  trigger(180, s.triggerRight, pressed(PAD_TRIGGER_R), "R");
  // Z (a label in the middle of its bar)
  dl->AddRectFilled(P(205, 44), P(285, 60), pressed(PAD_TRIGGER_Z) ? col(0.62f, 0.45f, 0.95f) : dim, 8 * u);
  {
    const ImVec2 ts = ImGui::CalcTextSize("Z"), c = P(245, 52);
    dl->AddText(ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f), ImGui::GetColorU32(ImGuiCol_Text), "Z");
  }
  // a stick in its octagonal gate
  auto stick = [&](float cx, float cy, float r, int x, int y, int range, ImU32 knob) {
    ImVec2 pts[8];
    for (int i = 0; i < 8; i++) {
      const float a = (float)i * 3.14159265f / 4.0f;
      pts[i] = P(cx + r * std::cos(a), cy + r * std::sin(a));
    }
    dl->AddConvexPolyFilled(pts, 8, dim);
    dl->AddPolyline(pts, 8, frame, 1.5f * u, ImDrawFlags_Closed);
    const float kx = std::clamp((float)x / range, -1.0f, 1.0f), ky = std::clamp((float)y / range, -1.0f, 1.0f);
    dl->AddLine(P(cx, cy), P(cx + kx * r, cy - ky * r), frame, 1.0f * u);
    dl->AddCircleFilled(P(cx + kx * r, cy - ky * r), r * 0.32f, knob);
  };
  stick(70, 115, 46, s.stickX, s.stickY, pad::kStickRange, col(0.85f, 0.87f, 0.92f));
  stick(205, 215, 32, s.substickX, s.substickY, pad::kSubstickRange, col(1.0f, 0.85f, 0.15f));
  // buttons
  auto button = [&](float x, float y, float r, bool on, ImU32 on_col, const char* name) {
    dl->AddCircleFilled(P(x, y), r * u, on ? on_col : dim);
    dl->AddCircle(P(x, y), r * u, frame, 0, 1.5f * u);
    const ImVec2 ts = ImGui::CalcTextSize(name);
    dl->AddText(ImVec2(P(x, y).x - ts.x * 0.5f, P(x, y).y - ts.y * 0.5f), ImGui::GetColorU32(ImGuiCol_Text), name);
  };
  button(232, 128, 22, pressed(PAD_BUTTON_A), col(0.20f, 0.75f, 0.45f), "A");
  button(190, 160, 13, pressed(PAD_BUTTON_B), col(0.90f, 0.25f, 0.25f), "B");
  button(274, 116, 13, pressed(PAD_BUTTON_X), col(0.80f, 0.82f, 0.88f), "X");
  button(226, 86, 13, pressed(PAD_BUTTON_Y), col(0.80f, 0.82f, 0.88f), "Y");
  button(140, 115, 8, pressed(PAD_BUTTON_START), lit, "");
  {
    const ImVec2 ts = ImGui::CalcTextSize("Start"), c = P(140, 132);
    dl->AddText(ImVec2(c.x - ts.x * 0.5f, c.y), ImGui::GetColorU32(ImGuiCol_TextDisabled), "Start");
  }
  // D-pad
  auto dpad = [&](float x0, float y0, float x1, float y1, bool on) {
    dl->AddRectFilled(P(x0, y0), P(x1, y1), on ? lit : dim, 2 * u);
  };
  dpad(77, 190, 93, 208, pressed(PAD_BUTTON_UP));
  dpad(77, 224, 93, 242, pressed(PAD_BUTTON_DOWN));
  dpad(59, 208, 77, 224, pressed(PAD_BUTTON_LEFT));
  dpad(93, 208, 111, 224, pressed(PAD_BUTTON_RIGHT));
  ImGui::Dummy(ImVec2(300 * u, 252 * u));
  ImGui::Text("Stick %+4d %+4d   C %+4d %+4d", s.stickX, s.stickY, s.substickX, s.substickY);
  ImGui::Text("L %3u   R %3u", s.triggerLeft, s.triggerRight);
  hint("What the game receives (before the console's own stick limits).");
  hint("Move the mouse pointer here: gamepad buttons then only light up this picture (the menu does not move).");
}

}  // namespace fzgx::app::ui
