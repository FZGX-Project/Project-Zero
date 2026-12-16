// The host's gamepads: the input thread, or the direct way (host_gamepads.h, docs/INPUT_AND_SAVES.md "Threads / SDL").
#include "host_gamepads.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>

#include "port.h"
#include "stall_marker.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <time.h>
#endif

namespace fzgx::port::pad::host {

namespace {

constexpr int kSlots = 16;                     // gamepads connected at the same time (more are left out, logged)
constexpr int64_t kPeriodNs = 1'000'000;       // an update every millisecond while a gamepad is open
constexpr int64_t kIdlePeriodNs = 10'000'000;  // every 10 ms while none is (only SDL's device detection runs)
constexpr int kListCheckEvery = 8;  // the gamepad list is checked every 8th update (each one while none is open, and
                                    // after slow ones)
constexpr int64_t kSlowUpdateNs = 100'000'000;      // an update this long is a slow one (counted, logged)
constexpr int64_t kSlowLogEveryNs = 5'000'000'000;  // at most one log line about slow updates in 5 s
constexpr int64_t kStillNs =
    250'000'000;  // the game read the gamepads this long after the last update: they stood still
constexpr int kStillLinesPerMinute = 10;     // "no update for N ms" lines at most (the next one counts the others)
constexpr int64_t kStuckNs = 5'000'000'000;  // an update not ended after this long: the game thread logs it at once
// start() waits this long for the first update, stop() for the end - also set_directinput, on the main thread, whose
// window gets no messages meanwhile (Windows calls a window "Not Responding" after about 5 s)
constexpr int64_t kWaitNs = 2'000'000'000;
constexpr int64_t kKeepIdsNs = 3'000'000'000;  // after a restart of SDL's gamepads, gamepads opened within this time
                                               // may get their earlier ids back (keep_id)
constexpr int kMaxTestPads = 4;
constexpr int kButtons = std::min<int>(kMaxGpButtons, SDL_GAMEPAD_BUTTON_COUNT);
constexpr int kAxes = std::min<int>(kMaxGpAxes, SDL_GAMEPAD_AXIS_COUNT);

int64_t now_ns() { return stall::now_ns(); }

const char* on_off(bool on) { return on ? "on" : "off"; }

// ---- the input thread's snapshot
// -------------------------------------------------------------------------------------

// One open gamepad's state as the input thread read it last. Only the input thread writes `id`, `buttons` and `axis`.
// Readers load `id` before and after the rest: a slot that another gamepad took over meanwhile is noticed (ids are
// never given to two gamepads; the state stores are releases and the loads acquires, so a reader that saw any of the
// new gamepad's state also sees the slot's id change). Buttons and axes are separate atomics: a read may combine two
// consecutive updates a millisecond apart, which for input is the same as a change arriving a millisecond later.
// Rumble requests go the other way: the requester writes `rumble_id` and `rumble`, then bumps `rumble_serial`; the
// input thread carries out the newest request when the serial changed and the request is for the slot's gamepad.
// (`id` and `rumble_id` are the list's ids, host_gamepads.h.)
struct alignas(64) Slot {
  std::atomic<uint32_t> id{0};  // 0: free
  std::atomic<uint32_t> buttons{0};
  std::atomic<int16_t> axis[kMaxGpAxes] = {};
  std::atomic<uint32_t> rumble_id{0};
  std::atomic<uint64_t> rumble{0};  // low | high << 16 | duration_ms << 32
  std::atomic<uint32_t> rumble_serial{0};
};

// A list of the connected gamepads: never changed once published, kept until stop() (readers may hold one).
struct List {
  uint64_t generation = 0;
  std::vector<Gamepad> pads;  // in id order
  std::vector<int> slot;      // the slot of pads[i]
  std::vector<uint32_t> sdl;  // SDL's id of pads[i] (pads[i].id, unless a restart of SDL's gamepads kept the id)
};

// Everything an input thread that stop() left behind (stuck inside SDL at the program's end) may still touch is never
// destroyed: the objects with destructors below are made with `*new` (the program's exit would destroy ordinary
// statics under it), the rest are atomics and plain values.
std::atomic<Mode> g_mode{Mode::kOff};  // (atomic: report_line reads it on the report writer's thread)
bool g_own_sdl = false;
std::atomic<uint64_t> g_generations{0};  // the last generation handed out (start / stop cycles go on counting)
const std::vector<Gamepad>& kNoPads = *new std::vector<Gamepad>();

Slot g_slots[kSlots];
std::atomic<const List*> g_list{nullptr};
// every list published (the input thread adds, stop() frees)
std::vector<std::unique_ptr<List>>& g_lists = *new std::vector<std::unique_ptr<List>>();
std::thread* g_thread = nullptr;
// stop() left the thread inside SDL: no new one before it ended (written on the main thread; report_line reads it)
std::atomic<bool> g_left_behind{false};
// set_directinput gave up waiting for the input thread: the way to start again once the thread left inside SDL has
// ended (refresh(); main thread only)
Mode g_resume = Mode::kOff;
bool g_resume_own = false;
int64_t g_thread_start_ns = 0;
std::atomic<bool> g_stop{false};     // reset only when no input thread runs (never while one was left behind)
std::atomic<bool> g_started{false};  // the thread's first update is done
std::atomic<bool> g_ended{false};
std::atomic<uint64_t> g_updates{0};
std::atomic<uint64_t> g_slow_updates{0};
std::atomic<int64_t> g_longest_ns{0};
std::atomic<int64_t> g_cpu_ns{-1};  // the input thread's CPU time, measured when it ends (-1: unknown)
// "the controls stood still" (host_gamepads.h)
std::atomic<int64_t> g_last_end_ns{0};      // the last update finished (the thread's start before the first one)
std::atomic<int64_t> g_update_begin_ns{0};  // SDL_UpdateJoysticks runs since then (0: not inside it)
std::atomic<int64_t> g_game_read_ns{0};     // the game's last PADRead (game_read)
std::atomic<uint64_t> g_stood_still{0};
std::atomic<int64_t> g_longest_still_ns{0};
// DirectInput as SDL's hint said when the main thread last asked (report_line: no SDL call on the report writer's
// thread)
std::atomic<bool> g_directinput{true};
// set_directinput's last result and its calls (main thread only)
Change g_last_change = Change::kUnchanged;
uint64_t g_change_calls = 0;
void (*g_restart_hook)() = nullptr;

// ---- the direct way
// ----------------------------------------------------------------------------------------------------

struct Direct {
  SDL_Gamepad* pad = nullptr;
  Gamepad info;  // info.id: the list's id (SDL's, unless a restart kept an earlier one)
};
// the open gamepads by SDL's id
std::map<SDL_JoystickID, Direct>& g_direct = *new std::map<SDL_JoystickID, Direct>();
std::vector<Gamepad>& g_direct_list = *new std::vector<Gamepad>();
uint64_t g_direct_generation = 0;

Gamepad describe(SDL_JoystickID id, SDL_Gamepad* gp) {
  Gamepad g;
  g.id = static_cast<uint32_t>(id);
  char guid[64];
  SDL_GUIDToString(SDL_GetGamepadGUIDForID(id), guid, sizeof guid);
  g.guid = guid;
  g.rumble = SDL_GetBooleanProperty(SDL_GetGamepadProperties(gp), SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN, false);
  const char* name = SDL_GetGamepadName(gp);
  g.name = name ? name : "?";
  const char* type = SDL_GetGamepadStringForType(SDL_GetGamepadType(gp));
  g.type = type ? type : "?";
  const char* path = SDL_GetGamepadPath(gp);
  g.path = path ? path : "";
  const char* serial = SDL_GetGamepadSerial(gp);
  g.serial = serial ? serial : "";
  return g;
}

// ---- the gamepads' ids across a restart of SDL's gamepads (host_gamepads.h "A gamepad's id")
// ------------------------

// A gamepad of the list before the restart.
struct Known {
  uint32_t sdl = 0;  // SDL's id then
  uint32_t id = 0;   // the list's id then (kept)
  std::string guid, path, serial, name;
  bool taken = false;
};
// filled by set_directinput (main thread) before it stops the input thread; read by whoever opens gamepads (the input
// thread, or refresh() in the direct way) in the first kKeepIdsNs after the next start (a start of its own forgets it)
std::mutex& g_known_mutex = *new std::mutex();
std::vector<Known>& g_known = *new std::vector<Known>();
std::atomic<int64_t> g_known_until_ns{0};
bool g_known_for_next_start = false;  // (main thread)

// The current list's gamepads become the ones to find again (set_directinput, before the input thread stops).
void remember_gamepads() {
  std::vector<Known> known;
  if (g_mode == Mode::kThread) {
    if (const List* list = g_list.load(std::memory_order_acquire))
      for (size_t i = 0; i < list->pads.size(); i++) {
        const Gamepad& g = list->pads[i];
        known.push_back({list->sdl[i], g.id, g.guid, g.path, g.serial, g.name});
      }
  } else if (g_mode == Mode::kDirect) {
    for (const auto& [sdl, d] : g_direct)
      known.push_back({static_cast<uint32_t>(sdl), d.info.id, d.info.guid, d.info.path, d.info.serial, d.info.name});
  }
  std::lock_guard<std::mutex> lock(g_known_mutex);
  g_known = std::move(known);
  g_known_for_next_start = true;
}

// The id of a gamepad just opened (SDL's id `sdl`, described as `g`): SDL's id, or the earlier id of the same gamepad
// before a restart of SDL's gamepads - the same SDL id (no restart happened: a thread started again after one left
// inside SDL), else the same GUID and path, else the same GUID and serial number, else the next one of that GUID in the
// earlier order where a path is missing (SDL's virtual gamepads, devices without one).
uint32_t keep_id(SDL_JoystickID sdl, const Gamepad& g) {
  std::lock_guard<std::mutex> lock(g_known_mutex);
  if (g_known.empty()) return static_cast<uint32_t>(sdl);
  if (now_ns() > g_known_until_ns.load(std::memory_order_relaxed)) {
    g_known.clear();
    return static_cast<uint32_t>(sdl);
  }
  auto find = [&](auto&& same) -> Known* {
    for (Known& k : g_known)
      if (!k.taken && same(k)) return &k;
    return nullptr;
  };
  Known* k = find([&](const Known& k) { return k.sdl == static_cast<uint32_t>(sdl); });
  if (!k) k = find([&](const Known& k) { return k.guid == g.guid && !k.path.empty() && k.path == g.path; });
  if (!k) k = find([&](const Known& k) { return k.guid == g.guid && !k.serial.empty() && k.serial == g.serial; });
  if (!k) k = find([&](const Known& k) { return k.guid == g.guid && (k.path.empty() || g.path.empty()); });
  if (!k) return static_cast<uint32_t>(sdl);
  k->taken = true;
  if (k->sdl != static_cast<uint32_t>(sdl))
    log("pad: gamepad %s is the one from before SDL's gamepads started again: it keeps its id %u (and its "
        "controller)\n",
        g.name.c_str(), k->id);
  return k->id;
}

// ---- development: FZGX_TEST_VIRTUAL_PAD
// ----------------------------------------------------------------------------------

struct TestPads {
  bool only_virtual = false;  // FZGX_TEST_VIRTUAL_PAD is set: only virtual gamepads are opened
  int count = 0;              // attached now
  SDL_JoystickID id[kMaxTestPads] = {};
  int slow_ms = 0;  // the first one's slow update
  int64_t period_ns = 1'000'000'000;
  std::atomic<int64_t> next_slow_ns{0};
  std::atomic<int> slow_count{0};
  std::atomic<uint32_t> want[kMaxTestPads] = {};  // the buttons test_pad_button asked for
  uint32_t applied[kMaxTestPads] = {};            // ... and those set (the thread that reads the gamepads)
};
TestPads g_test;

std::vector<SDL_JoystickID> sdl_gamepads() {
  int count = 0;
  SDL_JoystickID* ids = SDL_GetGamepads(&count);
  std::vector<SDL_JoystickID> present;
  for (int i = 0; ids && i < count; i++)
    if (!g_test.only_virtual || SDL_IsJoystickVirtual(ids[i])) present.push_back(ids[i]);
  SDL_free(ids);
  std::sort(present.begin(), present.end());
  return present;
}

// SDL calls it inside SDL_UpdateJoysticks for the first virtual gamepad, with its joystick lock held.
void SDLCALL test_pad_update(void* user) {
  auto* t = static_cast<TestPads*>(user);
  if (t->slow_ms <= 0 || now_ns() < t->next_slow_ns.load()) return;
  SDL_Delay(static_cast<Uint32>(t->slow_ms));
  t->slow_count++;
  t->next_slow_ns.store(now_ns() + t->period_ns);
}

bool SDLCALL test_pad_rumble(void*, Uint16, Uint16) { return true; }

void attach_test_pad() {
  const char* spec = std::getenv("FZGX_TEST_VIRTUAL_PAD");
  g_test.only_virtual = spec && *spec;
  if (!spec || !*spec || std::string(spec) == "none" || g_test.count) return;
  // "1".."4", "slow:<ms>[@<period>]" with an optional ",pads:<n>"
  int slow = 0, period = 1000, pads = 1;
  if (std::sscanf(spec, "slow:%d@%d", &slow, &period) < 1) {
    slow = 0;
    if (std::sscanf(spec, "%d", &pads) != 1) pads = 1;
  }
  if (const char* p = std::strstr(spec, "pads:")) std::sscanf(p, "pads:%d", &pads);
  pads = std::clamp(pads, 1, kMaxTestPads);
  g_test.slow_ms = std::max(slow, 0);
  g_test.period_ns = static_cast<int64_t>(std::max(period, 1)) * 1'000'000;
  g_test.next_slow_ns.store(now_ns() + g_test.period_ns);
  for (int i = 0; i < pads; i++) {
    g_test.want[i].store(0);
    g_test.applied[i] = 0;
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1;
    desc.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1;
    desc.name = "Project Zero test gamepad";
    desc.userdata = &g_test;
    desc.Update = i == 0 ? test_pad_update : nullptr;
    desc.Rumble = test_pad_rumble;
    const SDL_JoystickID id = SDL_AttachVirtualJoystick(&desc);
    if (!id) {
      log("pad test: virtual gamepad %d could not be attached: %s\n", i + 1, SDL_GetError());
      break;
    }
    g_test.id[g_test.count++] = id;
  }
  if (g_test.count == 1)
    log("pad test: virtual gamepad attached (FZGX_TEST_VIRTUAL_PAD=%s)\n", spec);
  else if (g_test.count > 1)
    log("pad test: virtual gamepad attached (FZGX_TEST_VIRTUAL_PAD=%s: %d identical ones)\n", spec, g_test.count);
}

void detach_test_pad() {
  if (!g_test.count) return;
  log("pad test: the virtual gamepad's update was slow %d times (%d ms each)\n", g_test.slow_count.load(),
      g_test.slow_ms);
  for (int i = 0; i < g_test.count; i++) {
    if (SDL_WasInit(SDL_INIT_JOYSTICK)) SDL_DetachVirtualJoystick(g_test.id[i]);
    g_test.id[i] = 0;
  }
  g_test.count = 0;
}

// The buttons test_pad_button asked for, on the test gamepad `i` (open as `pad`; the thread that reads the gamepads).
void apply_test_pad(int i, SDL_Gamepad* pad) {
  const uint32_t want = g_test.want[i].load(std::memory_order_acquire);
  if (want == g_test.applied[i]) return;
  SDL_Joystick* joy = SDL_GetGamepadJoystick(pad);
  for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; b++)
    if (((want ^ g_test.applied[i]) >> b) & 1u) SDL_SetJoystickVirtualButton(joy, b, ((want >> b) & 1u) != 0);
  g_test.applied[i] = want;
}

// ---- the input thread
// ----------------------------------------------------------------------------------------------------

struct Open {
  SDL_Gamepad* pad = nullptr;
  int slot = 0;
  Gamepad info;                // info.id: the list's id
  uint32_t rumble_serial = 0;  // the last request carried out
  uint32_t buttons = 0;        // the state published last
  int16_t axis[kMaxGpAxes] = {};
};

void read_pad(SDL_Gamepad* pad, uint32_t& buttons, int16_t (&axis)[kMaxGpAxes]) {
  buttons = 0;
  for (int b = 0; b < kButtons; b++)
    if (SDL_GetGamepadButton(pad, static_cast<SDL_GamepadButton>(b))) buttons |= 1u << b;
  for (int a = 0; a < kAxes; a++) axis[a] = SDL_GetGamepadAxis(pad, static_cast<SDL_GamepadAxis>(a));
}

void write_slot(Slot& s, const Open& o) {
  s.buttons.store(o.buttons, std::memory_order_release);
  for (int a = 0; a < kAxes; a++) s.axis[a].store(o.axis[a], std::memory_order_release);
}

void publish_list(const std::map<SDL_JoystickID, Open>& open) {
  if (g_stop.load(std::memory_order_acquire)) return;  // stop() asked (and may have given up waiting): nothing new
  std::vector<std::pair<SDL_JoystickID, const Open*>> by_id;
  for (const auto& [sdl, o] : open) by_id.push_back({sdl, &o});
  std::sort(by_id.begin(), by_id.end(),
            [](const auto& a, const auto& b) { return a.second->info.id < b.second->info.id; });
  auto list = std::make_unique<List>();
  list->generation = ++g_generations;
  for (const auto& [sdl, o] : by_id) {
    list->pads.push_back(o->info);
    list->slot.push_back(o->slot);
    list->sdl.push_back(static_cast<uint32_t>(sdl));
  }
  g_list.store(list.get(), std::memory_order_release);
  g_lists.push_back(std::move(list));
}

// Opens the gamepads that came, closes those that went; a new list when anything changed.
void check_list(std::map<SDL_JoystickID, Open>& open, std::set<SDL_JoystickID>& no_slot) {
  const std::vector<SDL_JoystickID> present = sdl_gamepads();
  bool changed = false;
  bool used[kSlots] = {};
  for (auto it = open.begin(); it != open.end();) {
    if (std::binary_search(present.begin(), present.end(), it->first)) {
      used[it->second.slot] = true;
      ++it;
      continue;
    }
    g_slots[it->second.slot].id.store(0, std::memory_order_release);
    {
      const stall::Block blocked("gamepad close (SDL)");
      SDL_CloseGamepad(it->second.pad);
    }
    it = open.erase(it);
    changed = true;
  }
  for (SDL_JoystickID id : present) {
    if (open.count(id)) continue;
    const int slot = static_cast<int>(std::find(std::begin(used), std::end(used), false) - std::begin(used));
    if (slot >= kSlots) {
      if (no_slot.insert(id).second) log("pad: more than %d gamepads: gamepad %u is left out\n", kSlots, id);
      continue;
    }
    SDL_Gamepad* gp = nullptr;
    {
      const stall::Block blocked("gamepad open (SDL)");
      gp = SDL_OpenGamepad(id);
    }
    if (!gp) continue;  // tried again at the next check
    Open o;
    o.pad = gp;
    o.slot = slot;
    o.info = describe(id, gp);
    o.info.id = keep_id(id, o.info);
    Slot& s = g_slots[slot];
    o.rumble_serial = s.rumble_serial.load(std::memory_order_acquire);  // older requests were for another gamepad
    read_pad(gp, o.buttons, o.axis);
    write_slot(s, o);
    s.id.store(o.info.id, std::memory_order_release);  // after its state: a reader sees both
    used[slot] = true;
    open[id] = o;
    changed = true;
  }
  if (changed || !g_list.load(std::memory_order_relaxed)) publish_list(open);
}

void publish_states(std::map<SDL_JoystickID, Open>& open) {
  if (open.empty()) return;
  struct Read {
    uint32_t buttons = 0;
    int16_t axis[kMaxGpAxes] = {};
  };
  Read now[kSlots];
  SDL_LockJoysticks();  // one consistent picture of all of them (SDL's lock is free again before the stores below)
  for (auto& [id, o] : open) read_pad(o.pad, now[o.slot].buttons, now[o.slot].axis);
  SDL_UnlockJoysticks();
  for (auto& [id, o] : open) {
    const Read& r = now[o.slot];
    if (r.buttons == o.buttons && std::equal(r.axis, r.axis + kAxes, o.axis)) continue;
    o.buttons = r.buttons;
    std::copy(r.axis, r.axis + kAxes, o.axis);
    write_slot(g_slots[o.slot], o);
  }
}

void carry_out_rumble(std::map<SDL_JoystickID, Open>& open) {
  for (auto& [id, o] : open) {
    Slot& s = g_slots[o.slot];
    const uint32_t serial = s.rumble_serial.load(std::memory_order_acquire);
    if (serial == o.rumble_serial) continue;
    o.rumble_serial = serial;
    if (s.rumble_id.load(std::memory_order_relaxed) != o.info.id) continue;
    const uint64_t r = s.rumble.load(std::memory_order_relaxed);
    const stall::Block blocked("gamepad rumble (SDL)");
    SDL_RumbleGamepad(o.pad, static_cast<Uint16>(r & 0xFFFF), static_cast<Uint16>((r >> 16) & 0xFFFF),
                      static_cast<Uint32>(r >> 32));
  }
}

// An update has finished (`update_ns` in SDL_UpdateJoysticks, `list_ns` opening and closing gamepads): the "last update
// finished" time, the counts; the controls stood still when the game read the gamepads while no update had come for
// 250 ms or more (one line per time, at most 10 a minute), else a slow update gets its own line (at most one in 5 s).
// Both lines come after the update, when its length is known (host_gamepads.h; a scan that does not end: game_read).
// `lines` false: counted only (the thread is stopping: its end line, stop_waiting, has the numbers; a thread stop()
// left behind may come here while the program ends).
void finished(int64_t update_ns, int64_t list_ns, bool lines) {
  const int64_t end = now_ns();
  const int64_t prev = g_last_end_ns.exchange(end, std::memory_order_acq_rel);
  g_updates.fetch_add(1, std::memory_order_relaxed);
  if (update_ns > g_longest_ns.load(std::memory_order_relaxed))
    g_longest_ns.store(update_ns, std::memory_order_relaxed);
  if (update_ns >= kSlowUpdateNs) g_slow_updates.fetch_add(1, std::memory_order_relaxed);
  const int64_t gap = end - prev;
  if (gap >= kStillNs && g_game_read_ns.load(std::memory_order_acquire) >= prev + kStillNs) {
    g_stood_still.fetch_add(1, std::memory_order_relaxed);
    if (gap > g_longest_still_ns.load(std::memory_order_relaxed))
      g_longest_still_ns.store(gap, std::memory_order_relaxed);
    if (!lines) return;
    static int64_t s_minute_ns = 0;  // (the input thread only)
    static int s_lines = 0, s_unlogged = 0;
    if (end - s_minute_ns >= 60'000'000'000) {
      s_minute_ns = end;
      s_lines = 0;
    }
    if (s_lines >= kStillLinesPerMinute) {
      s_unlogged++;
      return;
    }
    s_lines++;
    char more[80] = "";
    if (s_unlogged) std::snprintf(more, sizeof more, " (and %d more times not logged before)", s_unlogged);
    s_unlogged = 0;
    const char* why = update_ns * 2 >= gap ? "SDL's device scan"
                      : list_ns * 2 >= gap ? "opening or closing a gamepad"
                                           : "the input thread did not get to run: the PC was busy";
    log("gamepads: no update for %lld ms (%s) - the controls kept their last state%s\n",
        static_cast<long long>(gap / 1'000'000), why, more);
    return;
  }
  if (update_ns < kSlowUpdateNs || !lines) return;
  static int64_t s_logged_ns = 0;  // (the input thread only)
  static int s_unlogged = 0;
  if (s_logged_ns != 0 && end - s_logged_ns < kSlowLogEveryNs) {
    s_unlogged++;
    return;
  }
  char more[64] = "";
  if (s_unlogged) std::snprintf(more, sizeof more, " (and %d more since the last line)", s_unlogged);
  log("gamepads: SDL's gamepad update took %lld ms on the input thread (device detection after a device change) - "
      "the gamepads' state stood still meanwhile; nothing else waited for it%s\n",
      static_cast<long long>(update_ns / 1'000'000), more);
  s_logged_ns = end;
  s_unlogged = 0;
}

// The calling thread's CPU time (ns; -1: unknown).
int64_t thread_cpu_ns() {
#ifdef _WIN32
  FILETIME created, exited, kernel, user;
  if (!GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user)) return -1;
  auto ticks = [](const FILETIME& f) { return (static_cast<int64_t>(f.dwHighDateTime) << 32) | f.dwLowDateTime; };
  return (ticks(kernel) + ticks(user)) * 100;
#else
  timespec ts{};
  if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) != 0) return -1;
  return static_cast<int64_t>(ts.tv_sec) * 1'000'000'000 + ts.tv_nsec;
#endif
}

void thread_main() {
  stall::name_this_thread("input thread");
  std::map<SDL_JoystickID, Open> open;
  std::set<SDL_JoystickID> no_slot;
  int since_check = kListCheckEvery;
  int64_t next = now_ns();
  while (!g_stop.load(std::memory_order_acquire)) {
    for (int i = 0; i < g_test.count; i++) {  // development: the buttons test_pad_button asked for
      const auto it = open.find(g_test.id[i]);
      if (it != open.end()) apply_test_pad(i, it->second.pad);
    }
    const int64_t start = now_ns();
    g_update_begin_ns.store(start, std::memory_order_relaxed);
    {
      const stall::Block blocked("gamepad update (SDL: device detection, reads)");
      SDL_UpdateJoysticks();
    }
    const int64_t took = now_ns() - start;
    g_update_begin_ns.store(0, std::memory_order_relaxed);
    // stop() asked meanwhile (after a stuck update it may have given up waiting and the program be ending): the update
    // is counted (the end line), nothing more is published or logged
    if (g_stop.load(std::memory_order_acquire)) {
      finished(took, 0, false);
      break;
    }
    int64_t took_list = 0;
    if (++since_check >= (open.empty() ? 1 : kListCheckEvery) || took >= kSlowUpdateNs) {
      since_check = 0;
      const int64_t t0 = now_ns();
      check_list(open, no_slot);
      took_list = now_ns() - t0;
      // the same after opening and closing gamepads (an open or close that hung in SDL until stop() gave up)
      if (g_stop.load(std::memory_order_acquire)) {
        finished(took, took_list, false);
        break;
      }
    }
    publish_states(open);
    carry_out_rumble(open);
    finished(took, took_list, true);
    g_started.store(true, std::memory_order_release);
    next += open.empty() ? kIdlePeriodNs : kPeriodNs;
    const int64_t t = now_ns();
    if (next <= t)
      next = t;  // late (a slow update): no burst of updates to catch up
    else
      SDL_DelayNS(static_cast<Uint64>(next - t));
  }
  carry_out_rumble(open);  // the last requests (the motors off at the end)
  for (auto& [id, o] : open) {
    g_slots[o.slot].id.store(0, std::memory_order_release);
    SDL_CloseGamepad(o.pad);
  }
  g_cpu_ns.store(thread_cpu_ns());
  g_ended.store(true, std::memory_order_release);
}

// Waits (a millisecond at a time) until `flag` is set, at most `wait_ns`.
bool wait_for(const std::atomic<bool>& flag, int64_t wait_ns = kWaitNs) {
  const int64_t until = now_ns() + wait_ns;
  while (!flag.load(std::memory_order_acquire)) {
    if (now_ns() > until) return false;
    SDL_Delay(1);
  }
  return true;
}

// The thread an earlier stop left inside SDL has ended (g_ended): its lists and the test gamepads go (main thread).
void forget_left_behind() {
  g_left_behind = false;
  g_list.store(nullptr);
  g_lists.clear();
  detach_test_pad();
}

// stop() with the time the input thread gets to end.
bool stop_waiting(int64_t wait_ns) {
  g_resume = Mode::kOff;  // (a stop of its own: nothing starts again by itself; set_directinput sets it after this)
  const Mode mode = g_mode.load();
  bool ended = true;
  if (mode == Mode::kThread) {
    g_stop.store(true, std::memory_order_release);
    // (never joined: at the program's end, inside exit(), waiting for a thread's system end is not worth the risk;
    // after g_ended it touches nothing of this file)
    if (wait_for(g_ended, wait_ns)) {
      g_list.store(nullptr);
      g_lists.clear();
      // what it cost (the session log); an update that was still running at the stop is counted (finished)
      const double seconds = (now_ns() - g_thread_start_ns) / 1e9;
      const int64_t cpu = g_cpu_ns.load();
      char cpu_text[80] = "unknown";
      if (cpu >= 0)
        std::snprintf(cpu_text, sizeof cpu_text, "%lld ms (%.2f %% of one core)",
                      static_cast<long long>(cpu / 1'000'000), seconds > 0 ? cpu / 1e7 / seconds : 0.0);
      log("pad: the input thread ran %.0f s: %llu gamepad updates (slow ones: %llu, the longest %lld ms; times the "
          "controls stood still: %llu, the longest %lld ms), CPU time %s\n",
          seconds, static_cast<unsigned long long>(g_updates.load()),
          static_cast<unsigned long long>(g_slow_updates.load()),
          static_cast<long long>(g_longest_ns.load() / 1'000'000),
          static_cast<unsigned long long>(g_stood_still.load()),
          static_cast<long long>(g_longest_still_ns.load() / 1'000'000), cpu_text);
      // the event pump updates SDL's gamepads again (nothing holds SDL's joystick lock any more)
      SDL_ResetHint(SDL_HINT_AUTO_UPDATE_JOYSTICKS);
    } else {
      // stuck in SDL (a device that does not answer): left to the system with everything it may still touch (never
      // destroyed, see above); its stop flag stays set, so it ends as soon as SDL returns, without publishing. SDL's
      // own update stays off in the event pump (it would wait for the lock the thread holds), and nobody may quit SDL
      // (the return value, also of every stop until the thread has ended).
      const int64_t begin = g_update_begin_ns.load(std::memory_order_relaxed);
      char where[96] = "it is inside SDL";
      if (begin != 0)
        std::snprintf(where, sizeof where, "it is inside SDL's gamepad update, for %lld ms so far",
                      static_cast<long long>((now_ns() - begin) / 1'000'000));
      log("pad: the input thread did not end within %lld s (left to the system: %s)\n",
          static_cast<long long>(wait_ns / 1'000'000'000), where);
      g_left_behind = true;
      ended = false;
    }
    g_thread->detach();
    delete g_thread;
    g_thread = nullptr;
  } else if (mode == Mode::kDirect) {
    for (auto& [id, d] : g_direct) SDL_CloseGamepad(d.pad);
    g_direct.clear();
    g_direct_list.clear();
    g_direct_generation = ++g_generations;
  } else if (g_left_behind) {
    // nothing runs, but a thread an earlier stop left inside SDL may still be there (no new wait: it is reported)
    if (g_ended.load(std::memory_order_acquire))
      forget_left_behind();
    else
      ended = false;
  }
  if (mode != Mode::kOff && ended) detach_test_pad();  // (left behind: SDL's lock may be held, the pads stay)
  g_mode = Mode::kOff;
  return ended;
}

// After a set_directinput that gave up waiting for the input thread (kLater): once the thread left inside SDL has
// ended, the gamepads are read again as before (DirectInput unchanged until the next start). Main thread (refresh).
void resume_if_left_ended() {
  if (g_resume == Mode::kOff || g_mode != Mode::kOff || !g_left_behind || !g_ended.load(std::memory_order_acquire))
    return;
  const Mode way = g_resume;
  g_resume = Mode::kOff;
  log("pad: the input thread that was left inside SDL has ended: the gamepads are read again (DirectInput stays %s "
      "until the next start)\n",
      on_off(g_directinput.load()));
  {
    std::lock_guard<std::mutex> lock(g_known_mutex);  // (the gamepads keep their ids: the same SDL ids)
    for (Known& k : g_known) k.taken = false;
  }
  start_with(way, g_resume_own);
}

// set_directinput without the bookkeeping of last_change.
Change change_directinput(bool on) {
  if (directinput() == on) return Change::kUnchanged;
  if (const char* env = std::getenv("SDL_JOYSTICK_DIRECTINPUT"); env && *env) {
    log("gamepads: DirectInput stays %s: the environment variable SDL_JOYSTICK_DIRECTINPUT=%s decides\n",
        on_off(directinput()), env);
    return Change::kUnchanged;
  }
  if (!(SDL_WasInit(SDL_INIT_GAMEPAD) & SDL_INIT_GAMEPAD)) {  // SDL reads the hint when its gamepads start
    SDL_SetHint(SDL_HINT_JOYSTICK_DIRECTINPUT, on ? "1" : "0");
    log("gamepads: DirectInput %s (the setting changed; SDL's gamepads have not started)\n", on_off(directinput()));
    return Change::kDone;
  }
  // an input thread an earlier stop left inside SDL may hold SDL's joystick lock: quitting SDL's gamepads would wait
  // for it (the window would hang), so they are not touched
  if (g_left_behind && !g_ended.load(std::memory_order_acquire)) {
    log("gamepads: DirectInput stays %s until the next start (an input thread is still inside SDL)\n",
        on_off(directinput()));
    return Change::kLater;
  }
  const Mode was = g_mode;
  const bool own = g_own_sdl;
  const int64_t t0 = now_ns();
  remember_gamepads();  // the gamepads found again keep their ids (keep_id)
  if (!stop()) {        // 2 s (the window gets no messages meanwhile)
    g_resume = was;     // read again once the thread has ended (refresh)
    g_resume_own = own;
    log("gamepads: DirectInput stays %s until the next start (the input thread did not end: no gamepads until it "
        "has)\n",
        on_off(directinput()));
    return Change::kLater;
  }
  SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
  if (SDL_WasInit(SDL_INIT_JOYSTICK)) {  // somebody else keeps SDL's joysticks running: they would not read the hint
    SDL_InitSubSystem(SDL_INIT_GAMEPAD);
    if (was != Mode::kOff) start_with(was, own);
    log("gamepads: DirectInput stays %s until the next start (SDL's joysticks are in use elsewhere)\n",
        on_off(directinput()));
    return Change::kLater;
  }
  SDL_SetHint(SDL_HINT_JOYSTICK_DIRECTINPUT, on ? "1" : "0");
  bool ok = false;
  {
    // (switching DirectInput on runs its first device detection here, on this thread)
    const stall::Block blocked("gamepad restart (SDL: the older gamepads setting)");
    ok = SDL_InitSubSystem(SDL_INIT_GAMEPAD);
  }
  if (!ok) {
    log("gamepads: SDL's gamepads could not start with DirectInput %s: %s\n", on_off(on), SDL_GetError());
    SDL_SetHint(SDL_HINT_JOYSTICK_DIRECTINPUT, on ? "0" : "1");  // as they ran before
    if (SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
      log("gamepads: SDL's gamepads started again with DirectInput %s (as before)\n", on_off(directinput()));
      if (was != Mode::kOff) start_with(was, own);
    } else {
      log("gamepads: SDL's gamepads could not start again either: %s (no gamepads until the next start)\n",
          SDL_GetError());
      directinput();
    }
    return Change::kFailed;
  }
  log("gamepads: DirectInput %s (the setting changed: SDL's gamepads started again in %lld ms)\n",
      on_off(directinput()), static_cast<long long>((now_ns() - t0) / 1'000'000));
  if (g_restart_hook) g_restart_hook();  // tests: their virtual gamepads, as SDL's detection finds real ones
  if (was != Mode::kOff) start_with(was, own);
  return Change::kDone;
}

// The gamepad of the list whose id or SDL's id is `id` (-1: none).
int find_in(const List* list, uint32_t id) {
  if (!list) return -1;
  for (size_t i = 0; i < list->pads.size(); i++)
    if (list->pads[i].id == id || list->sdl[i] == id) return static_cast<int>(i);
  return -1;
}

// The direct way's gamepad whose id or SDL's id is `id`.
Direct* find_direct(uint32_t id) {
  for (auto& [sdl, d] : g_direct)
    if (d.info.id == id || static_cast<uint32_t>(sdl) == id) return &d;
  return nullptr;
}

}  // namespace

// ---- older gamepads (DirectInput)
// -----------------------------------------------------------------------------------------

bool directinput() {
  const bool on = SDL_GetHintBoolean(SDL_HINT_JOYSTICK_DIRECTINPUT, true);
  g_directinput.store(on);
  return on;
}

void set_directinput_at_start(bool on, const char* why) {
  SDL_SetHint(SDL_HINT_JOYSTICK_DIRECTINPUT, on ? "1" : "0");  // (normal priority: an environment variable wins)
#ifdef _WIN32
  const char* env = std::getenv("SDL_JOYSTICK_DIRECTINPUT");
  if (env && *env && directinput() != on)
    log("gamepads: DirectInput %s (the environment variable SDL_JOYSTICK_DIRECTINPUT=%s decides over %s: %s)\n",
        on_off(directinput()), env, why, on_off(on));
  else
    log("gamepads: DirectInput %s (%s)\n", on_off(directinput()), why);
#else
  directinput();
  log("gamepads: DirectInput %s (%s; only Windows has DirectInput)\n", on_off(on), why);
#endif
}

Change set_directinput(bool on) {
  g_last_change = change_directinput(on);
  g_change_calls++;
  return g_last_change;
}

Change last_change(uint64_t* calls) {
  if (calls) *calls = g_change_calls;
  return g_last_change;
}

bool directinput_device(const std::string& key) {
#ifdef _WIN32
  const std::string text = key.substr(0, key.find('/'));
  if (text.size() != 32 || text.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) return false;
  const SDL_GUID guid = SDL_StringToGUID(text.c_str());
  const Uint8* d = guid.data;
  // SDL's layout with a vendor id (SDL_CreateJoystickGUID): bus, CRC of the name, vendor, 0, product, 0, version, then
  // the driver's signature byte and its own byte. Without a vendor id the bytes from 4 on hold the device's name.
  const unsigned bus = d[0] | d[1] << 8, vendor = d[4] | d[5] << 8;
  const bool vendor_layout = vendor != 0 && d[6] == 0 && d[7] == 0 && d[10] == 0 && d[11] == 0;
  return vendor_layout && (bus == 0x03 || bus == 0x05) && d[14] == 0;  // USB or Bluetooth, DirectInput's 0
#else
  (void)key;
  return false;
#endif
}

// ---- start / stop
// ------------------------------------------------------------------------------------------------------

Mode start(bool own_sdl) {
  const char* env = std::getenv("FZGX_INPUT_THREAD");
  return start_with(env && std::string(env) == "0" ? Mode::kDirect : Mode::kThread, own_sdl);
}

Mode start_with(Mode wanted, bool own_sdl) {
  if (g_mode != Mode::kOff || wanted == Mode::kOff) return g_mode;
  if (!(SDL_WasInit(SDL_INIT_GAMEPAD) & SDL_INIT_GAMEPAD)) return Mode::kOff;
  if (g_left_behind) {  // never two input threads: the one stop() left inside SDL must have ended first
    if (!wait_for(g_ended)) {
      log("pad: the earlier input thread is still inside SDL: no gamepads now\n");
      return Mode::kOff;
    }
    forget_left_behind();
  }
  static const bool s_at_exit = std::atexit([] { stop(); }) == 0;  // the program's end: the thread stops first
  (void)s_at_exit;
  g_own_sdl = own_sdl;
  directinput();  // (report_line's copy)
  {
    // the gamepads of before a restart of SDL's gamepads get their ids back (keep_id); any other start forgets them
    std::lock_guard<std::mutex> lock(g_known_mutex);
    if (g_known_for_next_start)
      g_known_until_ns.store(now_ns() + kKeepIdsNs);
    else
      g_known.clear();
    g_known_for_next_start = false;
  }
  attach_test_pad();
  if (wanted == Mode::kDirect) {
    g_mode = Mode::kDirect;
    log("pad: gamepads are read on the game thread (FZGX_INPUT_THREAD=0: SDL's gamepad update and device detection "
        "run inside the event pump)\n");
    return g_mode;
  }
  // SDL_PollEvent no longer updates the gamepads (SDL: "this hint can be set anytime"); the input thread does. (Over an
  // environment variable SDL_AUTO_UPDATE_JOYSTICKS, which would otherwise win.)
  SDL_SetHintWithPriority(SDL_HINT_AUTO_UPDATE_JOYSTICKS, "0", SDL_HINT_OVERRIDE);
  for (Slot& s : g_slots) {
    s.id.store(0);
    s.rumble_id.store(0);
  }
  g_stop.store(false);
  g_started.store(false);
  g_ended.store(false);
  g_updates.store(0);
  g_slow_updates.store(0);
  g_longest_ns.store(0);
  g_cpu_ns.store(-1);
  g_stood_still.store(0);
  g_longest_still_ns.store(0);
  g_update_begin_ns.store(0);
  g_game_read_ns.store(0);
  g_thread_start_ns = now_ns();
  g_last_end_ns.store(g_thread_start_ns);
  try {
    g_thread = new std::thread(thread_main);
  } catch (const std::exception& e) {  // (no thread could be made: the direct way)
    SDL_ResetHint(SDL_HINT_AUTO_UPDATE_JOYSTICKS);
    g_mode = Mode::kDirect;
    log("pad: the input thread could not start (%s): gamepads are read on the game thread\n", e.what());
    return g_mode;
  }
  g_mode = Mode::kThread;
  const bool started = wait_for(g_started);
  log("pad: gamepads are read on the input thread (up to %lld updates a second; SDL's device detection runs there, "
      "not in the event pump)%s\n",
      static_cast<long long>(1'000'000'000 / kPeriodNs),
      started ? "" : "; its first update took over 2 s (the gamepads come when it is done)");
  return g_mode;
}

bool stop() { return stop_waiting(kWaitNs); }

Mode mode() { return g_mode; }

// ---- reading
// -----------------------------------------------------------------------------------------------------------

const std::vector<Gamepad>& refresh(uint64_t* generation) {
  resume_if_left_ended();
  if (g_mode == Mode::kThread) {
    const List* list = g_list.load(std::memory_order_acquire);
    if (generation) *generation = list ? list->generation : 0;
    return list ? list->pads : kNoPads;
  }
  if (g_mode == Mode::kDirect) {
    const stall::Block blocked("gamepad check (SDL)");  // the stall catcher's (docs/DIAGNOSTICS.md "Stalls")
    for (int i = 0; i < g_test.count; i++) {            // development: the buttons test_pad_button asked for
      const auto it = g_direct.find(g_test.id[i]);
      if (it != g_direct.end()) apply_test_pad(i, it->second.pad);
    }
    if (g_own_sdl) SDL_UpdateGamepads();
    const std::vector<SDL_JoystickID> present = sdl_gamepads();
    bool changed = false;
    for (auto it = g_direct.begin(); it != g_direct.end();) {
      if (!std::binary_search(present.begin(), present.end(), it->first)) {
        SDL_CloseGamepad(it->second.pad);
        it = g_direct.erase(it);
        changed = true;
      } else {
        ++it;
      }
    }
    for (SDL_JoystickID id : present) {
      if (g_direct.count(id)) continue;
      if (SDL_Gamepad* gp = SDL_OpenGamepad(id)) {
        Direct d;
        d.pad = gp;
        d.info = describe(id, gp);
        d.info.id = keep_id(id, d.info);
        g_direct[id] = d;
        changed = true;
      }
    }
    if (changed) {
      g_direct_list.clear();
      for (const auto& [id, d] : g_direct) g_direct_list.push_back(d.info);
      std::sort(g_direct_list.begin(), g_direct_list.end(),
                [](const Gamepad& a, const Gamepad& b) { return a.id < b.id; });
      g_direct_generation = ++g_generations;
    }
  }
  if (generation) *generation = g_direct_generation;
  return g_direct_list;
}

uint64_t generation() {
  if (g_mode == Mode::kThread) {
    const List* list = g_list.load(std::memory_order_acquire);
    return list ? list->generation : 0;
  }
  return g_direct_generation;
}

uint32_t listed_id(uint32_t which) {
  if (g_mode == Mode::kThread) {
    const List* list = g_list.load(std::memory_order_acquire);
    const int i = find_in(list, which);
    return i < 0 ? which : list->pads[i].id;
  }
  const Direct* d = find_direct(which);
  return d ? d->info.id : which;
}

bool state(uint32_t id, GamepadState& out) {
  out = GamepadState{};
  if (g_mode == Mode::kThread) {
    const List* list = g_list.load(std::memory_order_acquire);
    const int i = find_in(list, id);
    if (i < 0) return false;
    const uint32_t listed = list->pads[i].id;
    const Slot& s = g_slots[list->slot[i]];
    if (s.id.load(std::memory_order_acquire) != listed) return false;
    const uint32_t buttons = s.buttons.load(std::memory_order_acquire);
    int16_t axis[kMaxGpAxes] = {};
    for (int a = 0; a < kAxes; a++) axis[a] = s.axis[a].load(std::memory_order_acquire);
    if (s.id.load(std::memory_order_acquire) != listed) return false;
    for (int b = 0; b < kButtons; b++) out.button[b] = (buttons >> b) & 1u;
    for (int a = 0; a < kAxes; a++) out.axis[a] = std::clamp(axis[a] / 32767.0f, -1.0f, 1.0f);
    return true;
  }
  const Direct* d = find_direct(id);
  if (!d) return false;
  for (int b = 0; b < kButtons; b++) out.button[b] = SDL_GetGamepadButton(d->pad, static_cast<SDL_GamepadButton>(b));
  for (int a = 0; a < kAxes; a++) {
    const float v = SDL_GetGamepadAxis(d->pad, static_cast<SDL_GamepadAxis>(a)) / 32767.0f;
    out.axis[a] = std::clamp(v, -1.0f, 1.0f);
  }
  return true;
}

bool button(uint32_t id, int button) {
  if (button < 0 || button >= kButtons) return false;
  if (g_mode == Mode::kThread) {
    GamepadState s;
    return state(id, s) && s.button[button];
  }
  // (the direct way, as before: any gamepad SDL has open, also one opened by somebody else)
  const Direct* d = find_direct(id);
  SDL_Gamepad* gp = d ? d->pad : SDL_GetGamepadFromID(static_cast<SDL_JoystickID>(id));
  return gp && SDL_GetGamepadButton(gp, static_cast<SDL_GamepadButton>(button));
}

void rumble(uint32_t id, uint16_t low, uint16_t high, uint32_t duration_ms) {
  if (g_mode == Mode::kThread) {
    const List* list = g_list.load(std::memory_order_acquire);
    const int i = find_in(list, id);
    if (i < 0) return;
    Slot& s = g_slots[list->slot[i]];
    s.rumble_id.store(list->pads[i].id, std::memory_order_relaxed);
    s.rumble.store(low | static_cast<uint64_t>(high) << 16 | static_cast<uint64_t>(duration_ms) << 32,
                   std::memory_order_relaxed);
    s.rumble_serial.fetch_add(1, std::memory_order_release);
    return;
  }
  Direct* d = find_direct(id);
  if (!d) return;
  const stall::Block blocked(low || high ? "gamepad rumble (SDL)" : "gamepad rumble off (SDL)");
  SDL_RumbleGamepad(d->pad, low, high, duration_ms);
}

// ---- "the controls stood still"
// -------------------------------------------------------------------------------------------

void game_read() {
  if (g_mode != Mode::kThread) return;
  const int64_t t = now_ns();
  g_game_read_ns.store(t, std::memory_order_release);
  const int64_t last = g_last_end_ns.load(std::memory_order_acquire);
  if (t - last < kStuckNs) return;
  static int64_t s_logged_for = 0;  // (the game thread) the update whose end this line waits for
  if (s_logged_for == last) return;
  s_logged_for = last;
  log("gamepads: no update for %lld ms so far (%s) - the controls keep their last state until it ends\n",
      static_cast<long long>((t - last) / 1'000'000),
      g_update_begin_ns.load(std::memory_order_relaxed) != 0
          ? "SDL's device scan has not ended: a gamepad or another device that does not answer?"
          : "the input thread is held up");
}

int64_t update_age_ns() {
  if (g_mode != Mode::kThread) return 0;
  return std::max<int64_t>(0, now_ns() - g_last_end_ns.load(std::memory_order_acquire));
}

std::string report_line() {
  // (no SDL call: the report writer's thread; a thread stuck inside SDL may hold SDL's locks)
  char line[512];
  const Mode mode = g_mode.load();
  const char* di = on_off(g_directinput.load());
  if (mode == Mode::kOff) {
    std::snprintf(line, sizeof line, "gamepads: not read (headless, or SDL's gamepads did not start)%s; DirectInput %s",
                  g_left_behind ? " - an input thread was left inside SDL" : "", di);
    return line;
  }
  if (mode == Mode::kDirect) {
    std::snprintf(line, sizeof line, "gamepads: read on the game thread (FZGX_INPUT_THREAD=0); DirectInput %s", di);
    return line;
  }
  const List* list = g_list.load(std::memory_order_acquire);
  const int64_t age = update_age_ns();
  char now[200];
  if (age >= kStillNs)
    std::snprintf(
        now, sizeof now, "NO UPDATE FOR %lld ms so far (%s) - the controls keep their last state",
        static_cast<long long>(age / 1'000'000),
        g_update_begin_ns.load(std::memory_order_relaxed) != 0 ? "SDL's device scan" : "the input thread is held up");
  else
    std::snprintf(now, sizeof now, "the last update %lld ms ago", static_cast<long long>(age / 1'000'000));
  std::snprintf(
      line, sizeof line,
      "gamepads: input thread, %d connected, DirectInput %s; %s; %llu updates, slow ones: %llu (the longest "
      "%lld ms), times the controls stood still: %llu (the longest %lld ms)",
      list ? static_cast<int>(list->pads.size()) : 0, di, now, static_cast<unsigned long long>(g_updates.load()),
      static_cast<unsigned long long>(g_slow_updates.load()), static_cast<long long>(g_longest_ns.load() / 1'000'000),
      static_cast<unsigned long long>(g_stood_still.load()),
      static_cast<long long>(g_longest_still_ns.load() / 1'000'000));
  return line;
}

Stats stats() {
  Stats s;
  s.updates = g_updates.load();
  s.slow_updates = g_slow_updates.load();
  s.longest_update_ns = g_longest_ns.load();
  s.stood_still = g_stood_still.load();
  s.longest_still_ns = g_longest_still_ns.load();
  s.test_pad_slow = g_test.slow_count.load();
  s.cpu_ns = g_cpu_ns.load();
  return s;
}

bool test_pad_button(int button, bool down, int pad) {
  if (pad < 0 || pad >= g_test.count || button < 0 || button >= SDL_GAMEPAD_BUTTON_COUNT) return false;
  if (down)
    g_test.want[pad].fetch_or(1u << button, std::memory_order_release);
  else
    g_test.want[pad].fetch_and(~(1u << button), std::memory_order_release);
  return true;
}

uint32_t test_pad_id(int pad) { return pad >= 0 && pad < g_test.count ? static_cast<uint32_t>(g_test.id[pad]) : 0; }

void set_restart_hook(void (*hook)()) { g_restart_hook = hook; }

}  // namespace fzgx::port::pad::host
