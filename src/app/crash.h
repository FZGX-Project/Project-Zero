// Crash and hang reports (docs/DIAGNOSTICS.md "Crash and hang reports"). When the program crashes (an exception on
// Windows, a fatal signal on Linux / macOS), stops on a fatal error (OSPanic, a function not decompiled yet, abort,
// std::terminate, the C runtime's invalid parameter handler) or hangs (the watchdog: no new picture for
// watchdog_seconds while the game is not legitimately waiting), it writes
//   <save_dir>/reports/crash-<YYYYMMDD-HHMMSS>/   (hang-<...>/ for a hang; the newest 20 of each are kept)
// with crash.txt / hang.txt (what happened, where as module+offset and function, the stack of the thread(s)), a
// minidump ProjectZero.dmp (Windows), state.txt, the problem report buffers (frames/, audio.wav, input.txt) and
// session.log, ends the session log with a final line, shows a short message box (never in an unattended run:
// --headless, or a window that is never shown) and ends the program: exit code = the exception code (Windows),
// 128 + the signal (POSIX), 3 for a fatal error, 124 for a hang.
// The work is done by a report writer thread made at install(), so the faulting thread's state stays intact (and a
// stack overflow still has a stack to write with); a writer that faults or stalls in one step is replaced by another
// that goes on with the next step.
#pragma once

#include <cstdint>
#include <string>

namespace fzgx::app::crash {

constexpr int kKeepCrashReports = 20;  // of each kind (crash-*, hang-*)
constexpr double kDefaultWatchdogSeconds = 10.0;
constexpr double kFirstFrameSeconds = 30.0;  // the watchdog's limit before the session's first picture
constexpr int kExitFatal = 3;                // as the C runtime's abort
constexpr int kExitHang = 124;               // as the timeout command

// Right after the session log is open (diag::open): the handlers of exceptions / fatal signals, std::terminate,
// SIGABRT and the C runtime's invalid parameter handler, and the report writer thread. `unattended` (--headless, or a
// window that is never shown: nobody can click): no message box, the report is written and the program ends at once.
void install(const std::string& save_dir, bool unattended);
// When the game starts (diag::start): installs the handlers again (graphics drivers and other libraries loaded since
// may have put their own in place) and starts the watchdog (`watchdog_seconds` <= 0: none).
void start(double watchdog_seconds);

// After every present (the watchdog's sign of life; also remembers the presenting thread).
void frame_presented(long frame);
// The window is minimized (the watchdog does not count while it is).
void set_minimized(bool minimized);

// What the stall catcher (stall.h) asks when a picture is late: the window is minimized (set_minimized), a crash or
// hang report is being written, a debugger is attached; the id of the main thread (the one that called install()).
bool window_minimized();
bool report_in_progress();
bool debugger_present();
uint64_t main_thread_id();

// A legitimate wait without new pictures: the watchdog does not count the time inside wait_begin / wait_end (nested
// pairs allowed): the window event pump (the system's modal loop while the player drags or resizes the window),
// native message boxes, the in-game menu. `deliberate`: the game waits on purpose (a message box the player reads, the
// in-game menu): the stall catcher (stall.h) does not look either. The event pump is not deliberate: a slow
// SDL_PollEvent (device detection) is a stall to examine; the system's modal loop inside it the catcher recognises
// itself.
void wait_begin(bool deliberate = true);
void wait_end(bool deliberate = true);
struct Wait {
  explicit Wait(bool deliberate = true) : deliberate_(deliberate) { wait_begin(deliberate); }
  ~Wait() { wait_end(deliberate_); }
  Wait(const Wait&) = delete;
  Wait& operator=(const Wait&) = delete;

 private:
  bool deliberate_;
};
// A deliberate wait (above) is in progress (the stall catcher).
bool deliberate_wait();
// How many deliberate waits have ended so far: a gap between two pictures in which this changed held a deliberate wait,
// also one too short for any of the stall catcher's looks to see it (the stall catcher leaves such a gap out).
uint64_t deliberate_waits_ended();
// The time spent inside deliberate waits so far (steady clock, nanoseconds), the one running now included up to this
// moment; nested waits count once. The difference of two readings is the paused time between them: the stall
// catcher's lines (stall.h), the slow-frame lines and the frame-rate lines (diag.cpp) leave it out (the game was paused
// on purpose: the in-game menu, the window not in front with Pause, a message box). Any thread (a short lock); not
// from the crash handler.
int64_t deliberate_wait_ns();
// The CPU cycles (stall.h thread_cycles) that the thread with this id spent inside the deliberate waits it began and
// ended itself (the outermost of nested ones); the running one is not in it until it ends. The stall catcher takes them
// out of the game thread's CPU time (the in-game menu draws on the game thread). Any thread; not from the crash
// handler.
uint64_t deliberate_wait_cycles(uint64_t thread);

// A fatal error that is not an exception (the platform layer's fatal hook via diag::fatal, abort, std::terminate):
// the game's state goes to the log, the crash report is written, the program ends. Never returns.
[[noreturn]] void fatal(const char* what);

}  // namespace fzgx::app::crash

// Development commands of input scripts (diag.cpp registers them; only reachable with --input): "!crash" writes to
// address 0 on the game thread, "!hang" stops the game thread for good (the watchdog's report follows); the other
// ways to end, for checking the handlers on a system: "!crash-abort" (std::abort), "!crash-throw" (a C++ exception
// nobody catches), "!crash-overflow" (a stack overflow), "!crash-thread" (the write to address 0 on another thread).
extern "C" void fzgx_dev_crash(void);
extern "C" void fzgx_dev_hang(void);
extern "C" void fzgx_dev_crash_kind(const char* kind);  // "abort", "throw", "overflow", "thread"
