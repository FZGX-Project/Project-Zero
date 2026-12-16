// The state log (docs/TESTING.md "The state log"): --state-log FILE writes the game state of every frame from the race
// start on (race frame 0 = the first frame of the start countdown by default), --race-input FILE feeds the controllers
// from race frame 0 on. Two logs, or a log and the original's recorded digests, are compared field by field
// (tools/test/state_log.py compare / digest-check).
#include "parity.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "dolphin/pad.h"
#include "pad/pad_internal.h"
#include "parity_game.h"

namespace fzgx::app::parity {

namespace {

struct Event {
  long frame = 0;
  enum Kind { PAD, POKE, END } kind = PAD;
  int port = 0;
  PADStatus pad{};
  std::string name;
  uint32_t value = 0;
};

std::FILE* g_out = nullptr;
std::vector<Event> g_events;
std::vector<Event> g_pins;  // "<frame> pin <name> <value>": set at every frame up to race frame 0 (before its state)
// "<frame> set <name> <value>": set once, at race frame 0 before its state (the frame counter, effect.c's seed)
std::vector<Event> g_sets;
size_t g_next = 0;
bool g_aligned = false;
int g_align = PARITY_ALIGN_COUNTDOWN;  // race input table line "align <name>"
long g_frame = 0;
long g_presented = 0;  // presented(): the --input script's frame number
PADStatus g_port[PAD_MAX_CONTROLLERS] = {};
bool g_port_set[PAD_MAX_CONTROLLERS] = {};

// --resync: the original's state of each race frame replaces ours after our state of the frame was written (the
// fields of the --resync-map, made by a development tool that is not published; pointers stay ours). The next frame
// then shows what one frame of our code makes of the original's state: rounding stays at a few units in the last place,
// while a wrong function shows up at once and in its own fields.
struct Leaf {
  uint32_t coff, noff, size;
  char kind;  // f float, i/u integer, b bytes
};
std::map<std::string, std::vector<Leaf>> g_map;  // type -> leaves
std::FILE* g_resync = nullptr;
// (the u32 / s32 objects go through parity_game_poke: a name it does not know is not copied)
const std::set<std::string> kResyncObjects = {"cars",      "course",          "cpu",           "cameras",
                                              "rand_seed", "enemy_rand_seed", "frame_counter", "effect_rand_seed"};

bool load_map(const std::string& path) {
  std::FILE* f = std::fopen(path.c_str(), "r");
  if (!f) return false;
  char line[256];
  std::vector<Leaf>* cur = nullptr;
  while (std::fgets(line, sizeof line, f)) {
    char name[128];
    Leaf l{};
    if (std::sscanf(line, "type %127s", name) == 1) {
      cur = &g_map[name];
    } else if (cur && std::sscanf(line, "%u %u %u %c", &l.coff, &l.noff, &l.size, &l.kind) == 4) {
      cur->push_back(l);
    }
  }
  std::fclose(f);
  return !g_map.empty();
}

uint32_t get32(std::FILE* f) {
  uint32_t v = 0;
  if (std::fread(&v, 4, 1, f) != 1) return 0;
  return v;
}

std::string get_str(std::FILE* f) {
  uint8_t n = 0;
  if (std::fread(&n, 1, 1, f) != 1) return {};
  std::string s(n, 0);
  if (n && std::fread(s.data(), 1, n, f) != n) return {};
  return s;
}

uint64_t load_be(const uint8_t* p, uint32_t size) {
  uint64_t v = 0;
  for (uint32_t k = 0; k < size; k++) v = (v << 8) | p[k];
  return v;
}

struct Live {
  std::map<std::string, std::vector<void*>> elems;
};

void capture_object(void* ctx, const char* name, const char*, uint32_t count, uint32_t, const void* const* elems) {
  std::vector<void*>& v = static_cast<Live*>(ctx)->elems[name];
  for (uint32_t i = 0; i < count; i++) v.push_back(const_cast<void*>(elems[i]));
}

// The original's record of race frame `frame` replaces our state.
void resync(long frame) {
  char tag[4];
  if (std::fread(tag, 1, 4, g_resync) != 4 || std::memcmp(tag, "FRM1", 4) != 0) {
    std::fprintf(stderr, "[parity] resync: the oracle log ends before race frame %ld\n", frame);
    std::fclose(g_resync);
    g_resync = nullptr;
    return;
  }
  const long oframe = static_cast<long>(get32(g_resync));
  get32(g_resync);
  const uint32_t nobj = get32(g_resync);
  Live live;
  parity_game_objects(capture_object, &live);
  for (uint32_t o = 0; o < nobj; o++) {
    const std::string name = get_str(g_resync), type = get_str(g_resync);
    const uint32_t count = get32(g_resync), elem = get32(g_resync);
    std::vector<uint8_t> raw(static_cast<size_t>(count) * (elem + 1));
    if (!raw.empty() && std::fread(raw.data(), 1, raw.size(), g_resync) != raw.size()) return;
    if (oframe != frame || !kResyncObjects.count(name)) continue;
    if (type == "u32" || type == "s32") {  // the random seeds and the frame counter: through the pokes
      if (count && raw[0] && !parity_game_poke(name.c_str(), static_cast<uint32_t>(load_be(&raw[1], 4))))
        std::fprintf(stderr, "[parity] resync: %s cannot be set\n", name.c_str());
      continue;
    }
    const auto m = g_map.find(type);
    const auto l = live.elems.find(name);
    if (m == g_map.end() || l == live.elems.end()) continue;
    for (uint32_t i = 0; i < count && i < l->second.size(); i++) {
      const uint8_t* src = &raw[static_cast<size_t>(i) * (elem + 1)];
      uint8_t* dst = static_cast<uint8_t*>(l->second[i]);
      if (!src[0] || !dst) continue;
      src++;
      for (const Leaf& leaf : m->second) {
        if (leaf.coff + leaf.size > elem) continue;
        if (leaf.kind == 'b') {
          std::memcpy(dst + leaf.noff, src + leaf.coff, leaf.size);
          continue;
        }
        const uint64_t v = load_be(src + leaf.coff, leaf.size);
        std::memcpy(dst + leaf.noff, &v, leaf.size);  // little-endian host: the low bytes
      }
    }
  }
  // FZGX_PARITY_JITTER=N (noise calibration, docs/SETTINGS.md): every float field of every machine moved by N units in
  // the last place after the resync, so a comparison with an unjittered run shows how much rounding noise can change
  static const int s_jitter = std::getenv("FZGX_PARITY_JITTER") ? std::atoi(std::getenv("FZGX_PARITY_JITTER")) : 0;
  const auto cars = live.elems.find("cars");
  const auto car_map = g_map.find("Car");
  if (s_jitter && cars != live.elems.end() && car_map != g_map.end()) {
    for (void* elem : cars->second) {
      uint8_t* car = static_cast<uint8_t*>(elem);
      if (!car) continue;
      for (const Leaf& leaf : car_map->second) {
        if (leaf.kind != 'f' || leaf.size != 4) continue;
        int32_t bits;
        std::memcpy(&bits, car + leaf.noff, 4);
        if ((bits & 0x7F800000) == 0x7F800000 || (bits & 0x7FFFFFFF) == 0) continue;  // keep inf, NaN and zeros
        bits += s_jitter;
        std::memcpy(car + leaf.noff, &bits, 4);
      }
    }
  }
  if (oframe != frame) std::fprintf(stderr, "[parity] resync: oracle frame %ld at race frame %ld\n", oframe, frame);
}

void put32(uint32_t v) { std::fwrite(&v, 4, 1, g_out); }

}  // namespace

// Debugger hook: called at every race frame after its state was written (and replaced by the original's with
// --resync), with machine 0; a debugger breaks here to set watchpoints on the machine's fields.
extern "C" __attribute__((noinline)) void parity_debug_frame(long frame, void* car0) {
  __asm__ volatile("" : : "r"(frame), "r"(car0) : "memory");
}

namespace {

void put_str(const char* s) {
  const size_t n = std::strlen(s);
  const uint8_t len = static_cast<uint8_t>(n > 255 ? 255 : n);
  std::fwrite(&len, 1, 1, g_out);
  std::fwrite(s, 1, len, g_out);
}

void put_object(void*, const char* name, const char* type, uint32_t count, uint32_t elem_size,
                const void* const* elems) {
  static std::vector<uint8_t> zero;
  if (zero.size() < elem_size) zero.assign(elem_size, 0);
  put_str(name);
  put_str(type);
  put32(count);
  put32(elem_size);
  for (uint32_t i = 0; i < count; i++) {
    const uint8_t present = elems[i] != nullptr;
    std::fwrite(&present, 1, 1, g_out);
    std::fwrite(present ? elems[i] : zero.data(), 1, elem_size, g_out);
  }
}

uint32_t count_objects() {
  uint32_t n = 0;
  parity_game_objects([](void* ctx, const char*, const char*, uint32_t, uint32_t, const void* const*) {
    ++*static_cast<uint32_t*>(ctx);
  }, &n);
  return n;
}

void on_read(PADStatus* status) {
  if (!parity_game_is_frame_read(status)) return;
  if (!g_aligned) {
    for (const Event& e : g_pins)
      if (!parity_game_poke(e.name.c_str(), e.value)) std::fprintf(stderr, "[parity] unknown pin %s\n", e.name.c_str());
    static int s_submode = -1000;
    static long s_ticks = 0;
    s_ticks++;
    if (parity_game_race_state() != s_submode) {
      s_submode = parity_game_race_state();
      std::printf("[parity] tick %ld: race state %d\n", s_ticks, s_submode);
    }
    if (!parity_game_aligned(g_align)) return;
    g_aligned = true;
    g_frame = 0;
    std::printf("[parity] race frame 0\n");
    for (const Event& e : g_sets)
      if (!parity_game_poke(e.name.c_str(), e.value)) std::fprintf(stderr, "[parity] unknown set %s\n", e.name.c_str());
  }
  if (g_out) {
    std::fwrite("FRM1", 1, 4, g_out);
    put32(static_cast<uint32_t>(g_frame));
    put32(static_cast<uint32_t>(g_presented));
    put32(count_objects());
    parity_game_objects(put_object, nullptr);
  }
  if (g_resync) resync(g_frame);
  // FZGX_PARITY_DEBUG=from,to: the debugger hook only for those race frames (each stop of the debugger is slow)
  static long s_debug_from = -1, s_debug_to = -1;
  static bool s_debug_init = false;
  if (!s_debug_init) {
    s_debug_init = true;
    if (const char* d = std::getenv("FZGX_PARITY_DEBUG")) std::sscanf(d, "%ld,%ld", &s_debug_from, &s_debug_to);
  }
  if (g_frame >= s_debug_from && g_frame <= s_debug_to) parity_debug_frame(g_frame, parity_game_car(0));
  bool end = false;
  for (; g_next < g_events.size() && g_events[g_next].frame <= g_frame; g_next++) {
    const Event& e = g_events[g_next];
    if (e.kind == Event::PAD) {
      g_port[e.port] = e.pad;
      g_port_set[e.port] = true;
    } else if (e.kind == Event::POKE) {
      if (!parity_game_poke(e.name.c_str(), e.value)) std::fprintf(stderr, "[parity] unknown poke %s\n", e.name.c_str());
    } else {
      end = true;
    }
  }
  if (end) {
    if (g_out) std::fclose(g_out);
    g_out = nullptr;
    std::printf("[parity] end at race frame %ld\n", g_frame);
    std::fflush(stdout);
    std::exit(0);
  }
  // the race input of this frame (again every frame: the --input script may inject between frames)
  for (int port = 0; port < PAD_MAX_CONTROLLERS; port++)
    if (g_port_set[port]) port::pad::set_injected_input(port, &g_port[port]);
  g_frame++;
}

bool load_input(const std::string& path) {
  std::FILE* f = std::fopen(path.c_str(), "r");
  if (!f) return false;
  char line[512];
  int n = 0;
  while (std::fgets(line, sizeof line, f)) {
    n++;
    char kind[32] = {};
    char name[64] = {};
    long frame = 0;
    if (std::strncmp(line, "align ", 6) == 0) {
      static const char* const kNames[] = {"countdown", "race_start", "race", "title"};
      char what[32] = {};
      std::sscanf(line + 6, "%31s", what);
      g_align = -1;
      for (int k = 0; k < 4; k++)
        if (std::strcmp(what, kNames[k]) == 0) g_align = k;
      if (g_align < 0) {
        std::fprintf(stderr, "%s:%d: unknown alignment %s\n", path.c_str(), n, what);
        std::fclose(f);
        return false;
      }
      continue;
    }
    // "#object <name>": an optional object of the state log (parity_game_enable_object; written as a comment so that
    // other readers of the table can skip it)
    if (std::strncmp(line, "#object ", 8) == 0) {
      char what[64] = {};
      std::sscanf(line + 8, "%63s", what);
      if (!parity_game_enable_object(what)) {
        std::fprintf(stderr, "%s:%d: unknown object %s\n", path.c_str(), n, what);
        std::fclose(f);
        return false;
      }
      continue;
    }
    if (line[0] == '#' || std::sscanf(line, "%ld %31s", &frame, kind) != 2) continue;
    Event e;
    e.frame = frame;
    const char* rest = std::strstr(line, kind) + std::strlen(kind);
    if (std::strcmp(kind, "pad") == 0) {
      int port, buttons, sx, sy, cx, cy, l, r;
      if (std::sscanf(rest, "%d %i %d %d %d %d %d %d", &port, &buttons, &sx, &sy, &cx, &cy, &l, &r) != 8 || port < 0 ||
          port >= PAD_MAX_CONTROLLERS) {
        std::fprintf(stderr, "%s:%d: bad pad line\n", path.c_str(), n);
        std::fclose(f);
        return false;
      }
      e.kind = Event::PAD;
      e.port = port;
      e.pad.button = static_cast<u16>(buttons);
      e.pad.stickX = static_cast<s8>(sx);
      e.pad.stickY = static_cast<s8>(sy);
      e.pad.substickX = static_cast<s8>(cx);
      e.pad.substickY = static_cast<s8>(cy);
      e.pad.triggerLeft = static_cast<u8>(l);
      e.pad.triggerRight = static_cast<u8>(r);
    } else if (std::strcmp(kind, "poke") == 0 || std::strcmp(kind, "pin") == 0 || std::strcmp(kind, "set") == 0) {
      char value[64] = {};
      if (std::sscanf(rest, "%63s %63s", name, value) != 2) {
        std::fprintf(stderr, "%s:%d: bad poke line\n", path.c_str(), n);
        std::fclose(f);
        return false;
      }
      e.kind = Event::POKE;
      e.name = name;
      e.value = static_cast<uint32_t>(std::strtoul(value, nullptr, 0));
      if (kind[1] == 'i') {
        g_pins.push_back(e);
        continue;
      }
      if (kind[0] == 's') {
        g_sets.push_back(e);
        continue;
      }
    } else if (std::strcmp(kind, "end") == 0) {
      e.kind = Event::END;
    } else {
      std::fprintf(stderr, "%s:%d: unknown event %s\n", path.c_str(), n, kind);
      std::fclose(f);
      return false;
    }
    if (!g_events.empty() && e.frame < g_events.back().frame) {
      std::fprintf(stderr, "%s:%d: frames must ascend\n", path.c_str(), n);
      std::fclose(f);
      return false;
    }
    g_events.push_back(e);
  }
  std::fclose(f);
  return true;
}

}  // namespace

void presented(long frame) { g_presented = frame; }

bool open_resync(const std::string& oracle_log, const std::string& map) {
  if (!load_map(map)) {
    std::fprintf(stderr, "cannot read the resync map %s\n", map.c_str());
    return false;
  }
  g_resync = std::fopen(oracle_log.c_str(), "rb");
  char head[12];
  if (!g_resync || std::fread(head, 1, 12, g_resync) != 12 || std::memcmp(head, "FZST", 4) != 0 || head[8] != 1) {
    std::fprintf(stderr, "cannot read the oracle state log %s\n", oracle_log.c_str());
    return false;
  }
  return true;
}

bool open(const std::string& state_log, const std::string& race_input) {
  if (!race_input.empty() && !load_input(race_input)) {
    std::fprintf(stderr, "cannot read the race input %s\n", race_input.c_str());
    return false;
  }
  if (!state_log.empty()) {
    g_out = std::fopen(state_log.c_str(), "wb");
    if (!g_out) {
      std::fprintf(stderr, "cannot write %s\n", state_log.c_str());
      return false;
    }
    static const char header[12] = {'F', 'Z', 'S', 'T', 1, 0, 0, 0, 0 /* little endian */,
                                    static_cast<char>(sizeof(void*)), 0, 0};
    std::fwrite(header, 1, sizeof header, g_out);
  }
  port::pad::set_read_hook(on_read);
  return true;
}

}  // namespace fzgx::app::parity
