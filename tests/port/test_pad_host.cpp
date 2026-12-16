// The host's gamepads (src/port/pad/host_gamepads.h), with an SDL virtual gamepad standing in for a real one, in both
// ways: the input thread (the default) and the direct way (FZGX_INPUT_THREAD=0, as before 0.2.1).
// - the gamepad's buttons and axes reach PADRead; the in-game menu's button query (host::button) sees them;
// - rumble requests reach the gamepad (with the input thread: made on that thread, not the caller's);
// - unplugging it (hot-plug): the port reports no controller; plugging it in again: SIProbe sees it, a PADReset
//   brings it back;
// - the gamepad's update made slow on purpose (its update callback sleeps 500 ms inside SDL_UpdateJoysticks with SDL's
//   joystick lock held, as SDL's device detection does after a device change): with the input thread the "game" side
//   (event pump, PADRead, the button query, the list) never waits for it; the direct way's event pump does (the stall
//   the input thread removes);
// - the time from a gamepad change to PADRead seeing it, in a loop shaped like the game's frame (PADRead at the start,
//   4 ms of work, the event pump, the wait for the next 1/60 s): the input thread is at least as quick (it is quicker:
//   the change no longer waits for the event pump, which runs before the wait for the display).
// - with the input thread, during the slow update "the controls stood still" is seen (the time since the last finished
//   update, problem reports' line) and counted once it ended;
// - "Older gamepads (DirectInput)": SDL's gamepads restarted with DirectInput on and off, the gamepad works in both;
// - the gamepads keep their ids across that restart (in both ways): two gamepads that SDL finds again in another order
//   keep their ids, their order and their controllers (no PADReset); SDL's new ids (events) lead to them too; SDL's
//   GUID layout (the driver byte 14) as directinput_device reads it;
// - the setting switched while the input thread is stuck inside SDL: set_directinput gives up after about 2 s, leaves
//   SDL's gamepads alone (kLater), and the gamepads are read again once the stuck update has ended, with their ids; an
//   update still running when the thread stops is counted;
// - an input thread stuck inside SDL: stop() gives up and says so (and every stop until it has ended), the setting
//   switched meanwhile leaves SDL's gamepads alone, no second thread starts before the first ended.
// Real gamepads are left alone: SDL's real gamepad drivers are switched off before SDL starts (DirectInput only lists
// devices when switched on) and only virtual gamepads are opened (FZGX_TEST_VIRTUAL_PAD=none). Also the controller
// layer initialising SDL itself (tools) with the input thread.
#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#include "card/storage.h"
#include "dolphin/pad.h"
#include "dolphin/si.h"
#include "pad/host_gamepads.h"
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

static int64_t now_ns() { return static_cast<int64_t>(SDL_GetTicksNS()); }

// ---- the virtual gamepad
// ---------------------------------------------------------------------------------------------

struct Virtual {
  SDL_JoystickID id = 0;
  SDL_Joystick* joy = nullptr;  // the test's handle (to set its buttons and axes)
  std::atomic<int> slow_ms{0};  // its next update sleeps this long (once)
  std::atomic<int64_t> slow_end_ns{0};
  std::atomic<SDL_ThreadID> update_thread{0};
  std::atomic<int> rumble_calls{0};
  std::atomic<int> rumble_low{-1}, rumble_high{-1};
  std::atomic<SDL_ThreadID> rumble_thread{0};
};
static Virtual g_v;

static void SDLCALL v_update(void*) {
  g_v.update_thread.store(SDL_GetCurrentThreadID());
  if (const int ms = g_v.slow_ms.exchange(0)) {
    SDL_Delay(static_cast<Uint32>(ms));
    g_v.slow_end_ns.store(now_ns());
  }
}

static bool SDLCALL v_rumble(void*, Uint16 low, Uint16 high) {
  g_v.rumble_low.store(low);
  g_v.rumble_high.store(high);
  g_v.rumble_thread.store(SDL_GetCurrentThreadID());
  g_v.rumble_calls++;
  return true;
}

static void attach() {
  SDL_VirtualJoystickDesc desc;
  SDL_INIT_INTERFACE(&desc);
  desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
  desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
  desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
  desc.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1;
  desc.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1;
  desc.name = "pad_host test gamepad";
  desc.Update = v_update;
  desc.Rumble = v_rumble;
  g_v.id = SDL_AttachVirtualJoystick(&desc);
  CHECK(g_v.id != 0);
  g_v.joy = SDL_OpenJoystick(g_v.id);
  CHECK(g_v.joy != nullptr);
}

static void detach() {
  if (g_v.joy) SDL_CloseJoystick(g_v.joy);
  if (g_v.id) SDL_DetachVirtualJoystick(g_v.id);
  g_v.joy = nullptr;
  g_v.id = 0;
}

static std::string guid_of(SDL_JoystickID id) {
  char guid[64];
  SDL_GUIDToString(SDL_GetJoystickGUIDForID(id), guid, sizeof guid);
  return guid;
}

// input.ini: controller 1 = the virtual gamepad (named by its GUID; no keyboard), the others off
static void write_settings(const std::string& guid) {
  Settings s;
  default_settings(s);
  s.port[0].keyboard = false;
  s.port[0].gamepad = guid;
  for (int p = 1; p < PAD_MAX_CONTROLLERS; p++) s.port[p].enabled = false;
  CHECK(save_settings(s, settings_path()));
}

// The app's event pump (with the direct way SDL updates the gamepads in it).
static void pump() {
  SDL_PumpEvents();
  SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
}

// Repeats `step` (pump, then the check) until it is true, at most `ms`; false when it never was.
static bool within(int ms, const std::function<bool()>& check) {
  const int64_t until = now_ns() + static_cast<int64_t>(ms) * 1'000'000;
  do {
    pump();
    if (check()) return true;
    SDL_DelayNS(200'000);
  } while (now_ns() < until);
  return false;
}

static PADStatus read0() {
  PADStatus st[PAD_MAX_CONTROLLERS];
  PADRead(st);
  return st[0];
}

// ---- the latency: a gamepad change to PADRead -----------------------------------------------------------------------

struct Latency {
  int samples = 0;
  double avg_ms = 0, max_ms = 0;
};

// The game's frame, roughly (VIWaitForRetrace pumps the window's events, then waits for the next retrace): PADRead at
// the frame's start, 4 ms of work, the event pump, the wait until the next 1/60 s. A helper thread presses and releases
// the gamepad's A button at irregular times (45-90 ms apart); each change is timed until a PADRead sees it.
static Latency measure_latency(int changes) {
  std::atomic<int64_t> changed_ns{0};
  std::atomic<int> serial{0};
  std::atomic<bool> stop{false};
  std::thread presser([&] {
    uint32_t rng = 12345;
    bool down = false;
    for (int i = 0; i < changes && !stop.load(); i++) {
      rng = rng * 1664525u + 1013904223u;
      SDL_DelayNS(static_cast<Uint64>(45 + (rng >> 16) % 46) * 1'000'000);
      down = !down;
      changed_ns.store(now_ns());
      SDL_SetJoystickVirtualButton(g_v.joy, SDL_GAMEPAD_BUTTON_SOUTH, down);
      serial.store(i + 1);
    }
  });
  constexpr int64_t kFrameNs = 16'683'333;
  Latency l;
  double total = 0;
  bool seen_down = false;
  int seen_serial = 0;
  int64_t next = now_ns() + kFrameNs;
  const int64_t give_up = now_ns() + static_cast<int64_t>(changes) * 120'000'000 + 1'000'000'000;
  while (seen_serial < changes && now_ns() < give_up) {
    const PADStatus s = read0();
    const bool down = (s.button & PAD_BUTTON_A) != 0;
    if (down != seen_down) {
      seen_down = down;
      const int sn = serial.load();
      if (sn == seen_serial + 1) {  // (a change only counts when it was the only one since the last seen)
        const double ms = (now_ns() - changed_ns.load()) / 1e6;
        total += ms;
        l.max_ms = std::max(l.max_ms, ms);
        l.samples++;
      }
      seen_serial = sn;
    }
    SDL_DelayPrecise(4'000'000);  // the game's work
    pump();                       // VIWaitForRetrace: the event pump, then the wait for the retrace
    const int64_t t = now_ns();
    if (next > t) SDL_DelayPrecise(static_cast<Uint64>(next - t));
    next += kFrameNs;
  }
  stop.store(true);
  presser.join();
  SDL_SetJoystickVirtualButton(g_v.joy, SDL_GAMEPAD_BUTTON_SOUTH, false);
  l.avg_ms = l.samples ? total / l.samples : 0;
  return l;
}

// ---- one way, from start to end ------------------------------------------------------------------------------------

static Latency run_mode(host::Mode mode) {
  const bool threaded = mode == host::Mode::kThread;
  const char* name = threaded ? "input thread" : "direct";
  std::printf("-- %s\n", name);
  CHECK(SDL_InitSubSystem(SDL_INIT_GAMEPAD));
  attach();
  write_settings(guid_of(g_v.id));
  CHECK(host::start_with(mode) == mode);
  CHECK(host::mode() == mode);
  const SDL_ThreadID me = SDL_GetCurrentThreadID();

  // The gamepad connected at the start is there at once (the input thread opened it before start_with returned).
  CHECK(PADInit());
  CHECK(read0().err == PAD_ERR_NONE);
  CHECK(SIProbe(0) == SI_GC_CONTROLLER);
  CHECK(host::refresh().size() == 1 && host::refresh()[0].name == "pad_host test gamepad");

  // Buttons and axes reach PADRead; the button query of the menu combination sees them too.
  SDL_SetJoystickVirtualButton(g_v.joy, SDL_GAMEPAD_BUTTON_SOUTH, true);
  SDL_SetJoystickVirtualAxis(g_v.joy, SDL_GAMEPAD_AXIS_LEFTX, 32767);
  CHECK(within(200, [] {
    const PADStatus s = read0();
    return (s.button & PAD_BUTTON_A) && s.stickX == kStickRange;
  }));
  SDL_SetJoystickVirtualButton(g_v.joy, SDL_GAMEPAD_BUTTON_BACK, true);
  CHECK(within(200, [] { return host::button(g_v.id, SDL_GAMEPAD_BUTTON_BACK); }));
  CHECK(!host::button(g_v.id, SDL_GAMEPAD_BUTTON_START));
  // The in-game menu's gamepad combination (ui/game_menu.cpp menu_combo): SDL's event for Start reaches the event
  // queue (with the input thread: pushed by its update), and Back's state is known when it is handled.
  {
    SDL_SetJoystickVirtualButton(g_v.joy, SDL_GAMEPAD_BUTTON_START, true);
    bool event = false, combo = false;
    const int64_t until = now_ns() + 300'000'000;
    while (!event && now_ns() < until) {
      SDL_Event e;
      while (SDL_PollEvent(&e)) {
        if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && e.gbutton.which == g_v.id &&
            e.gbutton.button == SDL_GAMEPAD_BUTTON_START) {
          event = true;
          combo = host::button(e.gbutton.which, SDL_GAMEPAD_BUTTON_BACK);
        }
      }
      SDL_DelayNS(200'000);
    }
    CHECK(event && combo);
    SDL_SetJoystickVirtualButton(g_v.joy, SDL_GAMEPAD_BUTTON_START, false);
  }
  SDL_SetJoystickVirtualButton(g_v.joy, SDL_GAMEPAD_BUTTON_BACK, false);
  SDL_SetJoystickVirtualButton(g_v.joy, SDL_GAMEPAD_BUTTON_SOUTH, false);
  SDL_SetJoystickVirtualAxis(g_v.joy, SDL_GAMEPAD_AXIS_LEFTX, 0);
  CHECK(within(200, [] {
    const PADStatus s = read0();
    return s.button == 0 && s.stickX == 0;
  }));
  if (threaded) CHECK(g_v.update_thread.load() != me);  // SDL's update of the gamepad ran on the input thread

  // Rumble: the game's motor command reaches the gamepad (the input thread makes the call), off again.
  {
    PADStatus st[PAD_MAX_CONTROLLERS];
    CHECK((PADRead(st) & PAD_CHAN0_BIT) != 0);  // the port's controller has a motor
  }
  PADControlMotor(0, PAD_MOTOR_RUMBLE);
  CHECK(within(200, [] { return g_v.rumble_calls.load() > 0 && g_v.rumble_low.load() > 0; }));
  CHECK(g_v.rumble_low.load() == 0xFFFF * 75 / 100 && g_v.rumble_high.load() == 0xFFFF * 75 / 100 / 2);
  CHECK(threaded ? g_v.rumble_thread.load() != me : g_v.rumble_thread.load() == me);
  PADControlMotor(0, PAD_MOTOR_STOP);
  CHECK(within(200, [] { return g_v.rumble_low.load() == 0 && g_v.rumble_high.load() == 0; }));

  // A slow update (500 ms inside SDL_UpdateJoysticks, SDL's joystick lock held, as a device detection).
  {
    g_v.slow_end_ns.store(0);
    const int64_t start = now_ns();
    g_v.slow_ms.store(500);
    int64_t longest = 0, oldest_update = 0;
    std::string report;
    int calls = 0;
    while (now_ns() - start < 650'000'000) {
      const int64_t t0 = now_ns();
      pump();
      PADStatus st[PAD_MAX_CONTROLLERS];
      PADRead(st);
      host::button(g_v.id, SDL_GAMEPAD_BUTTON_START);
      host::refresh();
      longest = std::max(longest, now_ns() - t0);
      // "the controls stood still": the time since the last finished update, problem reports' line meanwhile
      oldest_update = std::max(oldest_update, host::update_age_ns());
      if (report.empty() && host::update_age_ns() >= 300'000'000) report = host::report_line();
      calls++;
      SDL_DelayNS(1'000'000);
    }
    CHECK(g_v.slow_end_ns.load() != 0);  // the slow update did happen meanwhile
    std::printf("slow update of 500 ms: the longest event pump + PADRead + button query took %.1f ms (%d rounds)\n",
                longest / 1e6, calls);
    if (threaded) {
      // never held up by the 500 ms update (far below it: a loaded PC may still be late by some ms, even tens)
      CHECK(longest < 250'000'000);
      // the controls stood still meanwhile: seen while it ran (the age, the report line) and counted once it ended (the
      // "game" read the gamepads all the time)
      CHECK(oldest_update >= 400'000'000);
      std::printf("report line during it: %s\n", report.c_str());
      CHECK(report.find("NO UPDATE FOR") != std::string::npos && report.find("SDL's device scan") != std::string::npos);
      CHECK(within(200, [] { return host::stats().stood_still >= 1; }));
      CHECK(host::stats().longest_still_ns >= 400'000'000);
      CHECK(host::report_line().find("NO UPDATE") == std::string::npos);
    } else {
      CHECK(longest > 400'000'000);           // the direct way: the event pump waited for it (the stall of 0.2.0)
      CHECK(host::stats().stood_still == 0);  // (only the input thread's watch counts)
    }
  }

  // Unplugged: the port reports no controller; plugged in again: SIProbe sees it, a PADReset brings it back.
  detach();
  CHECK(within(300, [] { return read0().err == PAD_ERR_NO_CONTROLLER; }));
  CHECK(SIProbe(0) == SI_ERROR_NO_RESPONSE);
  CHECK(host::refresh().empty());
  attach();
  CHECK(within(300, [] { return SIProbe(0) == SI_GC_CONTROLLER; }));
  CHECK(read0().err == PAD_ERR_NO_CONTROLLER);  // (until the game resets the port, as on the console)
  CHECK(PADReset(PAD_CHAN0_BIT));
  CHECK(read0().err == PAD_ERR_NONE);
  SDL_SetJoystickVirtualButton(g_v.joy, SDL_GAMEPAD_BUTTON_SOUTH, true);
  CHECK(within(200, [] { return (read0().button & PAD_BUTTON_A) != 0; }));
  SDL_SetJoystickVirtualButton(g_v.joy, SDL_GAMEPAD_BUTTON_SOUTH, false);
  CHECK(within(200, [] { return read0().button == 0; }));

  const Latency l = measure_latency(30);
  std::printf("%s: a gamepad change reached PADRead after %.1f ms on average, %.1f ms at most (%d changes)\n", name,
              l.avg_ms, l.max_ms, l.samples);
  CHECK(l.samples >= 20);

  pad::shutdown();
  CHECK(host::stop());
  CHECK(host::mode() == host::Mode::kOff);
  detach();
  SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
  return l;
}

// "Older gamepads (DirectInput)" (docs/INPUT_AND_SAVES.md "Older gamepads"): set_directinput restarts SDL's gamepads
// with SDL's hint (the input thread stopped and started again; SDL reads the hint only when its gamepads start). The
// virtual gamepad goes with SDL's gamepads and is attached again; it works with DirectInput on and off. The PC's own
// gamepads are not opened (FZGX_TEST_VIRTUAL_PAD=none: only virtual ones; DirectInput's detection only lists devices).
static void run_directinput() {
  std::printf("-- older gamepads (DirectInput)\n");
  CHECK(!host::directinput());  // (main switched it off)
  CHECK(SDL_InitSubSystem(SDL_INIT_GAMEPAD));
  attach();
  write_settings(guid_of(g_v.id));
  CHECK(host::start_with(host::Mode::kThread) == host::Mode::kThread);
  CHECK(PADInit());
  auto works = [] {
    CHECK(within(300, [] { return SIProbe(0) == SI_GC_CONTROLLER; }));
    CHECK(PADReset(PAD_CHAN0_BIT));
    SDL_SetJoystickVirtualButton(g_v.joy, SDL_GAMEPAD_BUTTON_SOUTH, true);
    CHECK(within(300, [] { return (read0().button & PAD_BUTTON_A) != 0; }));
    SDL_SetJoystickVirtualButton(g_v.joy, SDL_GAMEPAD_BUTTON_SOUTH, false);
    CHECK(within(300, [] { return read0().button == 0; }));
  };
  works();
  for (const bool on : {true, false}) {
    const uint64_t generation = host::generation();
    const int64_t t0 = now_ns();
    CHECK(host::set_directinput(on) == host::Change::kDone);
    std::printf("DirectInput %s: SDL's gamepads started again in %.0f ms\n", on ? "on" : "off", (now_ns() - t0) / 1e6);
    CHECK(host::directinput() == on);
    CHECK(host::mode() == host::Mode::kThread);
    CHECK(host::generation() != generation);
    // SDL's gamepads were quit: their virtual joysticks with them (the handles are gone, not to be closed here)
    g_v.joy = nullptr;
    g_v.id = 0;
    CHECK(host::refresh().empty());
    CHECK(within(300, [] { return read0().err == PAD_ERR_NO_CONTROLLER; }));
    attach();
    write_settings(guid_of(g_v.id));
    pad::reload_settings();
    works();
  }
  CHECK(host::set_directinput(false) == host::Change::kUnchanged);
  pad::shutdown();
  CHECK(host::stop());
  detach();
  SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
}

// An input thread stuck inside SDL (a device that does not answer; here the virtual gamepad's update sleeps 5 s with
// SDL's joystick lock held): stop() gives up after 2 s and says so (the caller must then not quit SDL), a start
// refuses a second thread while the first is still inside SDL, and starts one once that has ended.
static void run_left_behind() {
  std::printf("-- an input thread stuck inside SDL\n");
  CHECK(SDL_InitSubSystem(SDL_INIT_GAMEPAD));
  attach();
  CHECK(host::start_with(host::Mode::kThread) == host::Mode::kThread);
  CHECK(host::refresh().size() == 1);
  g_v.slow_end_ns.store(0);
  g_v.slow_ms.store(5000);
  CHECK(within(500, [] { return host::update_age_ns() > 50'000'000; }));  // inside the stuck update
  CHECK(!host::stop());                                                   // left inside SDL after 2 s
  CHECK(host::mode() == host::Mode::kOff);
  CHECK(!host::stop());  // still inside SDL: every stop says so (nobody may quit SDL)
  // the setting changed meanwhile: SDL's gamepads are not touched (quitting them would wait for SDL's joystick lock)
  CHECK(host::set_directinput(true) == host::Change::kLater);
  CHECK(SDL_WasInit(SDL_INIT_GAMEPAD) != 0 && !host::directinput());
  CHECK(host::start_with(host::Mode::kThread) == host::Mode::kOff);  // waited 2 s more: still inside SDL
  CHECK(g_v.slow_end_ns.load() == 0);
  CHECK(within(3000, [] { return g_v.slow_end_ns.load() != 0; }));      // the stuck update has ended
  CHECK(host::start_with(host::Mode::kThread) == host::Mode::kThread);  // the first has ended too: a new one
  CHECK(host::refresh().size() == 1);
  SDL_SetJoystickVirtualButton(g_v.joy, SDL_GAMEPAD_BUTTON_SOUTH, true);
  CHECK(within(300, [] { return host::button(g_v.id, SDL_GAMEPAD_BUTTON_SOUTH); }));
  SDL_SetJoystickVirtualButton(g_v.joy, SDL_GAMEPAD_BUTTON_SOUTH, false);
  CHECK(host::stop());
  detach();
  SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
}

// ---- the gamepads keep their ids and controllers across a restart of SDL's gamepads ----

// Two different virtual gamepads with a vendor id (SDL's GUID then has the vendor layout and the driver byte of a
// virtual gamepad), the test's handles to set their buttons.
struct Keep {
  SDL_JoystickID id = 0;
  SDL_Joystick* joy = nullptr;
};
static Keep g_kx, g_ky;  // "X" and "Y"

static void attach_keep(Keep& k, const char* name, Uint16 product) {
  SDL_VirtualJoystickDesc desc;
  SDL_INIT_INTERFACE(&desc);
  desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
  desc.vendor_id = 0x1234;
  desc.product_id = product;
  desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
  desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
  desc.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1;
  desc.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1;
  desc.name = name;
  k.id = SDL_AttachVirtualJoystick(&desc);
  CHECK(k.id != 0);
  k.joy = SDL_OpenJoystick(k.id);
  CHECK(k.joy != nullptr);
}

static void detach_keep(Keep& k) {
  if (k.joy) SDL_CloseJoystick(k.joy);
  if (k.id) SDL_DetachVirtualJoystick(k.id);
  k = Keep{};
}

// set_directinput's restart hook: SDL's detection finds the two gamepads again - in the system's order (X first),
// which is not the order they were connected in before (Y, then X plugged in again), so SDL's new ids sort them the
// other way round.
static void reattach_keep() {
  g_kx = Keep{};  // (their joysticks went with SDL's gamepads)
  g_ky = Keep{};
  attach_keep(g_kx, "pad_host keep X", 1);
  attach_keep(g_ky, "pad_host keep Y", 2);
}

// Which controller ports read A while `k`'s A is held (a bit per port).
static unsigned ports_with_a(Keep& k) {
  SDL_SetJoystickVirtualButton(k.joy, SDL_GAMEPAD_BUTTON_SOUTH, true);
  unsigned ports = 0;
  within(300, [&] {
    PADStatus st[PAD_MAX_CONTROLLERS];
    PADRead(st);
    ports = 0;
    for (int p = 0; p < PAD_MAX_CONTROLLERS; p++)
      if (st[p].err == PAD_ERR_NONE && (st[p].button & PAD_BUTTON_A)) ports |= 1u << p;
    return ports != 0;
  });
  SDL_SetJoystickVirtualButton(k.joy, SDL_GAMEPAD_BUTTON_SOUTH, false);
  within(300, [] {
    PADStatus st[PAD_MAX_CONTROLLERS];
    PADRead(st);
    return !(st[0].button & PAD_BUTTON_A) && !(st[1].button & PAD_BUTTON_A);
  });
  return ports;
}

// Controllers 1 and 2 on "Automatic": Y (connected first) goes to controller 1, X (plugged in again later) to 2. After
// each restart of SDL's gamepads (DirectInput on, then off) the list keeps both ids in their order and every gamepad
// stays on its controller, without a PADReset (a paused VS race goes on with its players' controllers); SDL's events
// carry SDL's new ids, which every lookup takes too.
static void run_keep_ids(host::Mode mode) {
  std::printf("-- the gamepads keep their ids across a restart of SDL's gamepads (%s)\n",
              mode == host::Mode::kThread ? "input thread" : "direct");
  CHECK(SDL_InitSubSystem(SDL_INIT_GAMEPAD));
  attach_keep(g_kx, "pad_host keep X", 1);
  attach_keep(g_ky, "pad_host keep Y", 2);
  detach_keep(g_kx);  // X unplugged and plugged in again: now after Y
  attach_keep(g_kx, "pad_host keep X", 1);
  {
    Settings s;
    default_settings(s);
    s.port[0].keyboard = false;
    for (int p = 2; p < PAD_MAX_CONTROLLERS; p++) s.port[p].enabled = false;
    CHECK(save_settings(s, settings_path()));
  }
  CHECK(host::start_with(mode) == mode);
  CHECK(PADInit());
  pad::reload_settings();
  CHECK(PADReset(PAD_CHAN0_BIT | PAD_CHAN1_BIT));
  const uint32_t x = g_kx.id, y = g_ky.id;
  CHECK(y < x);
  auto ids = [] {
    std::vector<uint32_t> out;
    for (const host::Gamepad& g : host::refresh()) out.push_back(g.id);
    return out;
  };
  CHECK(within(300, [&] { return ids() == std::vector<uint32_t>{y, x}; }));
  CHECK(ports_with_a(g_ky) == 1u);  // controller 1
  CHECK(ports_with_a(g_kx) == 2u);  // controller 2
  // SDL's GUID: its driver byte (byte 14) is the virtual driver's 'v' next to the vendor id (bytes 4-5), as
  // directinput_device reads it; a GUID with DirectInput's 0 there (and a USB bus) counts as a DirectInput gamepad
  {
    const std::string guid = guid_of(g_kx.id);
    CHECK(guid.size() == 32 && guid.substr(8, 4) == "3412" && guid.substr(28, 2) == "76");
    CHECK(!host::directinput_device(guid));
    std::string dinput = guid;
    dinput.replace(0, 2, "03");
    dinput.replace(28, 2, "00");
#ifdef _WIN32
    CHECK(host::directinput_device(dinput));
    CHECK(host::directinput_device(dinput + "/2"));
#else
    CHECK(!host::directinput_device(dinput));
#endif
    std::string xinput = dinput;
    xinput.replace(28, 2, "78");  // 'x'
    CHECK(!host::directinput_device(xinput));
    CHECK(!host::directinput_device("05000000506164204e616d6520000000"));  // a name instead of a vendor id
    CHECK(!host::directinput_device("auto") && !host::directinput_device(""));
  }
  host::set_restart_hook(reattach_keep);
  for (const bool on : {true, false}) {
    CHECK(host::set_directinput(on) == host::Change::kDone);
    CHECK(host::last_change() == host::Change::kDone);
    CHECK(host::mode() == mode);
    // (SDL's new ids: X before Y)
    CHECK(g_kx.id < g_ky.id);
    CHECK(within(300, [&] { return ids() == std::vector<uint32_t>{y, x}; }));  // the ids and their order kept
    const std::vector<host::Gamepad> list = host::refresh();
    CHECK(list.size() == 2 && list[0].name == "pad_host keep Y" && list[1].name == "pad_host keep X");
    // SDL's ids of the events lead to the same gamepads
    CHECK(host::listed_id(g_kx.id) == x && host::listed_id(g_ky.id) == y && host::listed_id(12345) == 12345);
    SDL_SetJoystickVirtualButton(g_ky.joy, SDL_GAMEPAD_BUTTON_BACK, true);
    CHECK(within(300, [] { return host::button(g_ky.id, SDL_GAMEPAD_BUTTON_BACK); }));
    CHECK(host::button(y, SDL_GAMEPAD_BUTTON_BACK) && !host::button(x, SDL_GAMEPAD_BUTTON_BACK));
    SDL_SetJoystickVirtualButton(g_ky.joy, SDL_GAMEPAD_BUTTON_BACK, false);
    // every gamepad on its controller, no PADReset needed (the ports never lost their controller)
    CHECK(read0().err == PAD_ERR_NONE);
    CHECK(ports_with_a(g_ky) == 1u);
    CHECK(ports_with_a(g_kx) == 2u);
    CHECK(host::report_line().find(on ? "DirectInput on" : "DirectInput off") != std::string::npos);
  }
  host::set_restart_hook(nullptr);
  pad::shutdown();
  CHECK(host::stop());
  detach_keep(g_kx);
  detach_keep(g_ky);
  SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
}

// set_directinput while the input thread is stuck inside SDL (the virtual gamepad's update sleeps 3 s): it gives up
// after about 2 s (the window gets no messages meanwhile; Windows calls it "Not Responding" after about 5 s), leaves
// SDL's gamepads as they are (kLater) and reads the gamepads again once the stuck update has ended (refresh), the
// gamepad with its id.
static void run_change_while_stuck() {
  std::printf("-- older gamepads switched while the input thread is stuck inside SDL\n");
  CHECK(SDL_InitSubSystem(SDL_INIT_GAMEPAD));
  attach();
  CHECK(host::start_with(host::Mode::kThread) == host::Mode::kThread);
  CHECK(host::refresh().size() == 1);
  const uint32_t id = host::refresh()[0].id;
  g_v.slow_end_ns.store(0);
  g_v.slow_ms.store(3000);
  CHECK(within(500, [] { return host::update_age_ns() > 50'000'000; }));  // inside the stuck update
  const int64_t t0 = now_ns();
  CHECK(host::set_directinput(true) == host::Change::kLater);
  const double waited = (now_ns() - t0) / 1e9;
  std::printf("set_directinput gave up after %.2f s\n", waited);
  CHECK(waited >= 1.9 && waited < 2.8);
  CHECK(host::last_change() == host::Change::kLater);
  CHECK(SDL_WasInit(SDL_INIT_GAMEPAD) != 0);  // SDL's gamepads not touched
  CHECK(!host::directinput());
  CHECK(host::mode() == host::Mode::kOff);
  CHECK(host::report_line().find("left inside SDL") != std::string::npos);
  // the gamepads are read again once the stuck update has ended (refresh), the gamepad keeps its id
  CHECK(within(3000, [] {
    host::refresh();
    return host::mode() == host::Mode::kThread;
  }));
  CHECK(g_v.slow_end_ns.load() != 0);
  CHECK(within(300, [&] { return host::refresh().size() == 1 && host::refresh()[0].id == id; }));
  SDL_SetJoystickVirtualButton(g_v.joy, SDL_GAMEPAD_BUTTON_SOUTH, true);
  CHECK(within(300, [] { return host::button(g_v.id, SDL_GAMEPAD_BUTTON_SOUTH); }));
  SDL_SetJoystickVirtualButton(g_v.joy, SDL_GAMEPAD_BUTTON_SOUTH, false);
  // an update still running when the thread is stopped counts in the end line's numbers
  g_v.slow_ms.store(400);
  CHECK(within(500, [] { return host::update_age_ns() > 50'000'000; }));
  const host::Stats before = host::stats();
  CHECK(host::stop());
  const host::Stats after = host::stats();
  std::printf("stopped inside a 400 ms update: updates %llu -> %llu, the longest %.0f ms\n",
              static_cast<unsigned long long>(before.updates), static_cast<unsigned long long>(after.updates),
              after.longest_update_ns / 1e6);
  CHECK(after.updates == before.updates + 1);
  CHECK(after.slow_updates == before.slow_updates + 1 && after.longest_update_ns >= 350'000'000);
  detach();
  SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
}

// The controller layer initialises SDL's gamepads itself (tools): the input thread runs, a gamepad plugged in later
// comes through it.
static void run_own_sdl() {
  std::printf("-- the controller layer's own SDL\n");
  CHECK(!SDL_WasInit(SDL_INIT_GAMEPAD));
  CHECK(PADInit());
  CHECK(host::mode() == host::Mode::kThread);
  CHECK(read0().err == PAD_ERR_NO_CONTROLLER);
  attach();
  write_settings(guid_of(g_v.id));
  pad::reload_settings();
  CHECK(within(300, [] { return SIProbe(0) == SI_GC_CONTROLLER; }));
  CHECK(PADReset(PAD_CHAN0_BIT));
  SDL_SetJoystickVirtualButton(g_v.joy, SDL_GAMEPAD_BUTTON_SOUTH, true);
  CHECK(within(200, [] { return (read0().button & PAD_BUTTON_A) != 0; }));
  detach();
  pad::shutdown();  // stops the input thread and SDL's gamepads (its own)
  CHECK(host::mode() == host::Mode::kOff);
  CHECK(!SDL_WasInit(SDL_INIT_GAMEPAD));
}

int main() {
  const fs::path dir = fs::temp_directory_path() / "fzgx_test_pad_host";
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(dir);

  // only SDL's virtual gamepads: the PC's real ones are not opened (nor rumbled) - their drivers are off, and with
  // FZGX_TEST_VIRTUAL_PAD set the host's gamepads open only virtual ones (run_directinput switches DirectInput on)
  for (const char* hint : {SDL_HINT_JOYSTICK_HIDAPI, SDL_HINT_JOYSTICK_DIRECTINPUT, SDL_HINT_XINPUT_ENABLED,
                           SDL_HINT_JOYSTICK_RAWINPUT, SDL_HINT_JOYSTICK_WGI, SDL_HINT_JOYSTICK_GAMEINPUT})
    SDL_SetHint(hint, "0");
#ifdef _WIN32
  _putenv_s("FZGX_TEST_VIRTUAL_PAD", "none");
#else
  setenv("FZGX_TEST_VIRTUAL_PAD", "none", 1);
#endif

  InitOptions opt;
  opt.save_dir = storage::to_utf8(dir);
  opt.virtual_time = true;
  opt.headless = false;  // the controller layer uses SDL's gamepads
  opt.arena_size = 1u << 20;
  init(opt);

  const Latency direct = run_mode(host::Mode::kDirect);
  const Latency thread = run_mode(host::Mode::kThread);
  // The input thread is at least as quick as the direct way (in fact quicker by about the wait for the display).
  CHECK(thread.avg_ms <= direct.avg_ms + 1.0);
  CHECK(thread.max_ms <= direct.max_ms + 5.0);
  run_directinput();
  run_keep_ids(host::Mode::kThread);
  run_keep_ids(host::Mode::kDirect);
  run_change_while_stuck();
  run_left_behind();
  run_own_sdl();

  SDL_Quit();
  fs::remove_all(dir, ec);
  if (failures) {
    std::fprintf(stderr, "%d check(s) failed\n", failures);
    return 1;
  }
  std::printf("all host gamepad tests passed\n");
  return 0;
}
