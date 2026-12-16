// Internal interface shared by the platform-layer modules (not used by game code).
#pragma once

#include <cstdint>
#include <functional>
#include <string>

#include "dolphin/os.h"

namespace fzgx::port {

// ---- start-up ------------------------------------------------------------------------------

struct InitOptions {
  std::string data_dir;       // folder written by the extractor (sys/, files/)
  std::string save_dir;       // memory-card folders, settings
  bool virtual_time = false;  // deterministic time for tests: idle waits jump to the next deadline (retraces
                              // every 1/60 s) and each OSGetTime/OSGetTick read by the game costs 1 us
  bool headless = false;      // no window / audio device
  uint32_t arena_size = 256u << 20;
};

void init(const InitOptions& opt);
void shutdown();
const InitOptions& options();
// The console's non-IEEE float mode (FPSCR[NI]; os.cpp, docs/ARCHITECTURE.md "Floating point") on the calling game
// thread after OSInit: restores it when host code it called (a driver, another program's overlay DLL) changed the
// thread's float control (MXCSR: flush to zero on, denormals-are-zero off, rounding to nearest), and logs it (the
// first 3 times). Called right after every present on a game thread - the VI's retrace (vi.cpp retrace_service, before
// the post-retrace callback) and the frame pacer's presents between retraces (src/app/frame_pacer.cpp present_at) -
// and once a frame by VIWaitForRetrace after the window's events and menus. Does nothing on a thread that is not a
// game thread, or before OSInit.
void keep_console_float_mode();

// ---- time ------------------------------------------------------------------------------------

OSTime now();                    // console timer ticks since start (40.5 MHz)
void advance_virtual_time(OSTime ticks);
bool virtual_time();
// The in-game menu (docs/SETTINGS.md): while the clock is paused now() stands still (in real time; virtual time only
// moves when the game waits anyway), so the game resumes exactly where it was: its timers, retraces, alarms and the
// sound clock see no time pass. Any thread; nested calls are not counted (the last call wins).
void set_clock_paused(bool paused);
// The console clock (what OSGetTime returns): ticks since 2000-01-01 00:00 local time, like the console's time
// base, which the IPL sets from the real-time clock. Starts at the host's local time, or in virtual time at a
// fixed date (kVirtualStartDate) so that saves, file names and dates are the same in every run.
// Reading it here does not cost virtual time (OSGetTime does).
OSTime console_time();
constexpr int kVirtualStartDate[6] = {2003, 8, 25, 12, 0, 0};  // the game's US release day, 12:00:00

// ---- execution model (see docs/ARCHITECTURE.md) -----------------------------------------------

// Queues `fn` to run on the game side at the next safe point, as an interrupt would (interrupts
// disabled while it runs). Callable from any host thread.
void post_event(std::function<void()> fn);

// Runs pending events if interrupts are enabled, services audio, and lets a higher-priority game
// thread run if one became ready. Called by every API that the game may poll or block on.
void safe_point();

// Blocks the calling game context until `deadline` (now() ticks, or no limit if < 0) has passed
// or `done()` returns true (checked without the baton; must be thread-safe). Other game threads run
// meanwhile; pending events are dispatched while nobody runs game code.
void wait_until(OSTime deadline, const std::function<bool()>& done = {});

// Host time (ns) spent while no game context could run (waiting for the retrace, the disc, ...); the
// development timing of `fzgx --perf` uses it to tell game CPU time from idle time.
uint64_t idle_ns();

// Host threads started so far to run game threads (OSResumeThread). A game thread runs on a host thread whose earlier
// game thread has ended, so this stays at 1-2 for a whole session (the tests read it; docs/PROBLEMS.md P-921).
int game_host_threads_started();
// Of those, the host threads that wait for their next game thread (tests: all of them once every game thread ended).
int game_host_threads_waiting();

// Periodic services run at safe points and while all game contexts are blocked (audio mixing).
void add_service(void (*fn)());

// The next moment (now() ticks; < 0: none) a service wants to run at (the frame pacer's next present,
// docs/FRAMERATE.md). In real time idle waits wake for it: the idle sleep ends then (the last fraction of a millisecond
// is waited for without sleeping, the host's timers wake late). Virtual time ignores it (the clock only jumps to the
// game contexts' deadlines: services never change the game's timeline). Without one (the default) nothing changes.
void set_service_deadline(OSTime deadline);

bool interrupts_enabled();

// Registers the calling host thread as the main game context (the one that called init()).
void enter_main_context();

// Development (fzgx --mem-log): game contexts (main + game threads, finished ones not yet released) and events
// waiting for a safe point.
struct SchedUsage {
  size_t contexts = 0;
  size_t events = 0;
};
SchedUsage sched_usage();

// ---- logging --------------------------------------------------------------------------------

// A message of the platform layer (one or more whole lines) on stdout; the session log (docs/DIAGNOSTICS.md) keeps
// everything written to stdout and stderr.
void log(const char* fmt, ...)
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((format(printf, 1, 2)))
#endif
    ;

// Called by OSPanic and by the stand-ins of functions that are not decompiled yet, after their message (on stderr) and
// before the program aborts: the application adds the game's state to the session log and writes it out
// (docs/DIAGNOSTICS.md). `what` is the message's first line.
void set_fatal_hook(void (*hook)(const char* what));

}  // namespace fzgx::port
