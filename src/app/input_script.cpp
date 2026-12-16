// Scripted controller input for development runs; see input_script.h.
#include "input_script.h"

#include <cstdio>
#include <fstream>
#include <functional>
#include <sstream>
#include <utility>
#include <vector>

#include "dolphin/pad.h"
#include "pad/pad_internal.h"

namespace fzgx::app {

namespace {

// A button pressed only `on` frames out of every `period` (counted from the entry's frame).
struct Pulse {
  u16 bit = 0;
  int on = 0;
  int period = 1;
};

struct Entry {
  long frame = 0;
  int port = 0;
  int line = 0;  // line number in the file (messages)
  PADStatus status{};
  std::vector<Pulse> pulses;
  std::vector<std::string> commands;  // "!name" words
  std::string wait;                   // "!wait-EVENT": the line applies when EVENT happened
  bool end = false;                   // "!end": the run ends at this line
  bool only_commands = false;         // a line with commands only (or a wait / end only) leaves the controllers alone
  long applied = 0;                   // the presented frame at which it applied (pulses count from it)
};

std::vector<Entry> g_entries;
size_t g_next = 0;
long g_shift = 0;          // frames the lines after the last wait move (event frame - the frame its line expected)
long g_wait_from = -1;     // the frame the current wait started checking its event (-1: not waiting)
bool g_has_end = false;    // the script has an "!end"
bool g_ended = false;      // "!end" ran
long g_boot_logo_hold = -1;  // "!boot-logo-hold=N": the start-up logo's hold for the whole run (-1: none)
std::string g_path;
std::function<bool(const std::string&, int)> g_wait_handler;
const Entry* g_current[PAD_MAX_CONTROLLERS] = {};  // last entry of each controller (for pulses)
const Entry* g_script_line[PAD_MAX_CONTROLLERS] = {};  // the script's own last line of each controller (resume)
long g_frame = 0;                                     // the frame of the last input_script_frame
PADStatus g_applied[PAD_MAX_CONTROLLERS] = {};      // what the script set last (without g_extra)
u16 g_extra[PAD_MAX_CONTROLLERS] = {};              // buttons held on top of the script (input_script_set_extra)

// Hands controller `port` what the script set plus the extra buttons to the PAD library.
void inject(int port) {
  PADStatus st = g_applied[port];
  st.button |= g_extra[port];
  if (g_extra[port] & PAD_BUTTON_A) st.analogA = 255;
  if (g_extra[port] & PAD_BUTTON_B) st.analogB = 255;
  port::pad::set_injected_input(port, &st);
}
std::function<bool(const std::string&)> g_command_handler;
std::vector<std::pair<std::string, std::function<void()>>> g_commands;  // input_script_add_command

// Runs development command `name` ("name?": whether it exists).
bool run_command(const std::string& name) {
  const bool ask = !name.empty() && name.back() == '?';
  const std::string bare = ask ? name.substr(0, name.size() - 1) : name;
  for (const auto& [n, fn] : g_commands) {
    if (n != bare) continue;
    if (!ask) fn();
    return true;
  }
  return g_command_handler && g_command_handler(name);
}

void apply(const Entry& e, long frame) {
  PADStatus st = e.status;
  for (const Pulse& p : e.pulses) {
    if ((frame - e.applied) % p.period < p.on) {
      st.button |= p.bit;
      if (p.bit == PAD_TRIGGER_L) st.triggerLeft = 255;
      if (p.bit == PAD_TRIGGER_R) st.triggerRight = 255;
      if (p.bit == PAD_BUTTON_A) st.analogA = 255;
      if (p.bit == PAD_BUTTON_B) st.analogB = 255;
    }
  }
  g_applied[e.port] = st;
  inject(e.port);
}

bool button_bit(const std::string& name, u16& bit) {
  static const struct {
    const char* name;
    u16 bit;
  } kButtons[] = {
      {"A", PAD_BUTTON_A},       {"B", PAD_BUTTON_B},         {"X", PAD_BUTTON_X},
      {"Y", PAD_BUTTON_Y},       {"Z", PAD_TRIGGER_Z},        {"L", PAD_TRIGGER_L},
      {"R", PAD_TRIGGER_R},      {"START", PAD_BUTTON_START}, {"UP", PAD_BUTTON_UP},
      {"DOWN", PAD_BUTTON_DOWN}, {"LEFT", PAD_BUTTON_LEFT},   {"RIGHT", PAD_BUTTON_RIGHT},
  };
  for (const auto& b : kButtons) {
    if (name == b.name) {
      bit = b.bit;
      return true;
    }
  }
  return false;
}

}  // namespace

bool input_script_load(const std::string& path) {
  std::ifstream in(path);
  if (!in) {
    std::fprintf(stderr, "cannot read input script %s\n", path.c_str());
    return false;
  }
  std::string line;
  int line_no = 0;
  while (std::getline(in, line)) {
    line_no++;
    if (const size_t hash = line.find('#'); hash != std::string::npos) line.erase(hash);
    std::istringstream words(line);
    Entry e;
    if (!(words >> e.frame)) continue;
    e.line = line_no;
    std::string w;
    bool first = true;
    bool had_input = false;  // a button, pulse, stick or cstick word (a line with none releases the controller)
    bool had_setting = false;  // "!boot-logo-hold=N": read here, nothing to do at its frame
    int trig_l = -1, trig_r = -1;  // "trig L R": the analog triggers' travel (applied after the buttons' 255)
    while (words >> w) {
      if (first && w.size() > 3 && (w[0] == 'P' || w[0] == 'p') && w[2] == ':' && w[1] >= '1' && w[1] <= '4') {
        e.port = w[1] - '1';
        w = w.substr(3);
      }
      first = false;
      if (w == "!end") {
        e.end = true;
        g_has_end = true;
        continue;
      }
      if (w.rfind("!wait-", 0) == 0 && w.size() > 6) {
        if (!e.wait.empty() || !g_wait_handler || !g_wait_handler(w.substr(6), 0)) {
          std::fprintf(stderr, "%s:%d: unknown event or a second wait in a line: '%s'\n", path.c_str(), line_no,
                       w.c_str());
          return false;
        }
        e.wait = w.substr(6);
        continue;
      }
      if (w.rfind("!boot-logo-hold=", 0) == 0) {
        char rest = 0;
        long n = -1;
        if (e.frame != 0 || std::sscanf(w.c_str() + 16, "%ld%c", &n, &rest) != 1 || n < 0) {
          std::fprintf(stderr, "%s:%d: '%s': a number of retraces (0 or more) on a line of frame 0\n", path.c_str(),
                       line_no, w.c_str());
          return false;
        }
        g_boot_logo_hold = n;
        had_setting = true;
        continue;
      }
      if (w.size() > 1 && w[0] == '!') {
        if (!run_command(w.substr(1) + "?")) {
          std::fprintf(stderr, "%s:%d: unknown command '%s'\n", path.c_str(), line_no, w.c_str());
          return false;
        }
        e.commands.push_back(w.substr(1));
        continue;
      }
      if (w == "stick" || w == "cstick") {
        int x = 0, y = 0;
        if (!(words >> x >> y)) {
          std::fprintf(stderr, "%s:%d: %s needs X and Y\n", path.c_str(), line_no, w.c_str());
          return false;
        }
        had_input = true;
        if (w == "stick") {
          e.status.stickX = static_cast<s8>(x);
          e.status.stickY = static_cast<s8>(y);
        } else {
          e.status.substickX = static_cast<s8>(x);
          e.status.substickY = static_cast<s8>(y);
        }
        continue;
      }
      if (w == "trig") {
        if (!(words >> trig_l >> trig_r) || trig_l < 0 || trig_l > 255 || trig_r < 0 || trig_r > 255) {
          std::fprintf(stderr, "%s:%d: trig needs L and R (0..255)\n", path.c_str(), line_no);
          return false;
        }
        had_input = true;
        continue;
      }
      Pulse pulse;
      const size_t colon = w.find(':');
      if (colon != std::string::npos) {
        if (std::sscanf(w.c_str() + colon + 1, "%d/%d", &pulse.on, &pulse.period) != 2 || pulse.on < 0 ||
            pulse.period < 1) {
          std::fprintf(stderr, "%s:%d: bad pulse '%s' (BUTTON:ON/PERIOD)\n", path.c_str(), line_no, w.c_str());
          return false;
        }
        w.erase(colon);
      }
      u16 bit = 0;
      if (!button_bit(w, bit)) {
        std::fprintf(stderr, "%s:%d: unknown button '%s'\n", path.c_str(), line_no, w.c_str());
        return false;
      }
      if (colon != std::string::npos) {
        pulse.bit = bit;
        e.pulses.push_back(pulse);
        continue;
      }
      e.status.button |= bit;
      if (bit == PAD_TRIGGER_L) e.status.triggerLeft = 255;
      if (bit == PAD_TRIGGER_R) e.status.triggerRight = 255;
      if (bit == PAD_BUTTON_A) e.status.analogA = 255;
      if (bit == PAD_BUTTON_B) e.status.analogB = 255;
    }
    // whatever order the words came in, the travel wins over the held buttons' 255 / 0; a pulsed L / R
    // (L:ON/PERIOD) still presses its trigger fully (255) on its on frames (apply)
    if (trig_l >= 0) {
      e.status.triggerLeft = static_cast<u8>(trig_l);
      e.status.triggerRight = static_cast<u8>(trig_r);
    }
    e.only_commands = (!e.commands.empty() || !e.wait.empty() || e.end) && e.status.button == 0 &&
                      e.pulses.empty() && !had_input;
    if (had_setting && e.commands.empty() && e.wait.empty() && !e.end && e.status.button == 0 && e.pulses.empty() &&
        !had_input) {
      continue;  // a line with only the setting: no entry (it would release the controller)
    }
    if (!g_entries.empty() && e.frame < g_entries.back().frame) {
      std::fprintf(stderr, "%s:%d: warning: frame %ld comes after frame %ld (lines apply in file order: it waits)\n",
                   path.c_str(), line_no, e.frame, g_entries.back().frame);
    }
    g_entries.push_back(e);
  }
  g_path = path;
  // all four controllers report "connected, nothing pressed" until their first entry
  for (int port = 0; port < PAD_MAX_CONTROLLERS; port++) {
    g_applied[port] = PADStatus{};
    inject(port);
  }
  return true;
}

void input_script_set_command_handler(std::function<bool(const std::string&)> handler) {
  g_command_handler = std::move(handler);
}

void input_script_frame(long frame) {
  g_frame = frame;
  while (g_next < g_entries.size() && !g_ended) {
    Entry& e = g_entries[g_next];
    if (!e.wait.empty()) {
      // a wait: checks its event every frame from now on; the line and the rest of the script go on when it happened
      const int poll = g_wait_from < 0 ? 1 : 2;
      if (g_wait_from < 0) g_wait_from = frame;
      if (!g_wait_handler(e.wait, poll)) break;
      const long expected = e.frame + g_shift;
      g_shift += frame - expected;
      g_wait_from = -1;
      std::printf("[frame %ld] script: %s (expected at frame %ld: %+ld)\n", frame, e.wait.c_str(), expected,
                  frame - expected);
      std::fflush(stdout);
    } else if (e.frame + g_shift > frame) {
      break;
    }
    g_next++;
    e.applied = frame;
    for (const std::string& c : e.commands) run_command(c);
    if (e.end) {
      g_ended = true;
      std::printf("[frame %ld] script: end (line %d, frame %ld of the script, %+ld frames after its waits)\n", frame,
                  e.line, e.frame, g_shift);
      std::fflush(stdout);
    }
    if (e.only_commands) continue;
    g_current[e.port] = &e;
    g_script_line[e.port] = &e;
    apply(e, frame);
  }
  for (const Entry* e : g_current) {
    if (e != nullptr && !e->pulses.empty() && e->applied != frame) apply(*e, frame);
  }
}

void input_script_set_wait_handler(std::function<bool(const std::string& event, int poll)> handler) {
  g_wait_handler = std::move(handler);
}

bool input_script_ended() { return g_ended; }

long input_script_boot_logo_hold() { return g_boot_logo_hold; }

void input_script_report_unfinished(long frame) {
  if (g_ended || g_next >= g_entries.size() || (!g_has_end && g_wait_from < 0)) return;
  const Entry& e = g_entries[g_next];
  if (g_wait_from >= 0) {
    std::printf("script: not finished at frame %ld: waiting for %s since frame %ld (%s:%d, expected at frame %ld)\n",
                frame, e.wait.c_str(), g_wait_from, g_path.c_str(), e.line, e.frame + g_shift);
  } else {
    std::printf("script: not finished at frame %ld: next line %s:%d at frame %ld\n", frame, g_path.c_str(), e.line,
                e.frame + g_shift);
  }
  std::fflush(stdout);
}

void input_script_add_command(const std::string& name, std::function<void()> fn) {
  g_commands.emplace_back(name, std::move(fn));
}

void input_script_set_extra(int port, unsigned buttons) {
  if (g_extra[port] == buttons) return;
  g_extra[port] = static_cast<u16>(buttons);
  inject(port);
}

void input_script_set(int port, unsigned buttons, int stick_x, int stick_y) {
  PADStatus st{};  // as input_script_load fills an entry
  st.button = static_cast<u16>(buttons);
  if (buttons & PAD_TRIGGER_L) st.triggerLeft = 255;
  if (buttons & PAD_TRIGGER_R) st.triggerRight = 255;
  if (buttons & PAD_BUTTON_A) st.analogA = 255;
  if (buttons & PAD_BUTTON_B) st.analogB = 255;
  st.stickX = static_cast<s8>(stick_x);
  st.stickY = static_cast<s8>(stick_y);
  g_current[port] = nullptr;  // no pulses of the last entry
  g_applied[port] = st;
  inject(port);
}

void input_script_resume(int port) {
  if (port < 0 || port >= PAD_MAX_CONTROLLERS || g_script_line[port] == nullptr) return;
  g_current[port] = g_script_line[port];
  apply(*g_current[port], g_frame);
}

}  // namespace fzgx::app
