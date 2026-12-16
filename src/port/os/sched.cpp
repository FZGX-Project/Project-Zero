// Execution model: exactly one game context (main thread, game thread or interrupt-style callback)
// runs game code at a time. See docs/ARCHITECTURE.md "Execution model".
#include <algorithm>
#include <atomic>
#include <cfenv>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

#if defined(__x86_64__) || defined(_M_X64)
#include <xmmintrin.h>
#endif
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
#endif

#include "os_internal.h"
#include "port.h"
#include "stall_marker.h"

// Development: the idle freeze of FZGX_TEST_STALL=<ms>@<frame>:idle (defined at the end of this file).
extern "C" void fzgx_test_idle_freeze(int milliseconds);

namespace fzgx::port {

namespace {

// Sleeps about `us` microseconds. Windows rounds ordinary sleeps up to the system timer tick (15.6 ms unless some
// program raised the timer resolution), which made idle waits overshoot the retrace by a whole tick and the game
// miss every fourth frame or so; a high-resolution waitable timer (Windows 10 1803+) wakes within about 0.5 ms.
void host_sleep_us(int us) {
#ifdef _WIN32
  thread_local HANDLE timer = [] {
    HANDLE t = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    return t;
  }();
  if (timer) {
    LARGE_INTEGER due;
    due.QuadPart = -10LL * us;  // relative, 100 ns units
    if (SetWaitableTimerEx(timer, &due, 0, nullptr, nullptr, nullptr, 0)) {
      WaitForSingleObject(timer, INFINITE);
      return;
    }
  }
#endif
  std::this_thread::sleep_for(std::chrono::microseconds(us));
}

std::mutex g_mutex;                       // guards everything in this file
Context* g_running = nullptr;             // the context holding the baton
std::vector<Context*> g_contexts;         // every live game context
std::deque<std::function<void()>> g_events;
std::vector<void (*)()> g_services;
bool g_irq_enabled = true;                // console MSR[EE] equivalent (only touched with the baton)
bool g_in_dispatch = false;
thread_local Context* t_self = nullptr;
std::atomic<uint64_t> g_idle_ns{0};
std::atomic<OSTime> g_service_deadline{-1};  // set_service_deadline

// The idle loop's sleep: about 250 us, but a service deadline (set_service_deadline) is met on time: when it is less
// than kServiceSpinUs away, the rest is waited for by yielding (Windows' high-resolution timer wakes up to ~0.5 ms late;
// at most kServiceSpinUs of host time, also while the clock is paused).
constexpr int64_t kServiceSpinUs = 700;
void idle_sleep() {
  const OSTime sd = g_service_deadline.load(std::memory_order_relaxed);
  if (sd < 0 || virtual_time()) {
    host_sleep_us(250);
    return;
  }
  const int64_t left_us = (sd - now()) * 1000000 / OS_TIMER_CLOCK;
  if (left_us > kServiceSpinUs + 250) {
    host_sleep_us(250);
  } else if (left_us > kServiceSpinUs) {
    host_sleep_us((int)(left_us - kServiceSpinUs));
  } else if (left_us > 0) {
    const auto stop = std::chrono::steady_clock::now() + std::chrono::microseconds(left_us);
    while (now() < sd && std::chrono::steady_clock::now() < stop) std::this_thread::yield();
  }
}

// Highest-priority ready context (lower number = higher priority, ties: first registered).
Context* best_ready_locked() {
  Context* best = nullptr;
  for (Context* c : g_contexts)
    if (c->state == Context::Ready && (!best || c->priority < best->priority)) best = c;
  return best;
}

// The host threads of the game contexts (g_mutex), for the stall catcher only: a context's thread is known from the
// moment it entered enter_main_context / run_as_context.
struct Host {
  Context* context;
  uint64_t thread;
};
std::vector<Host> g_hosts;

// The system's id of the calling thread, as the stall markers' slots carry it (0 without the application's source).
uint64_t this_host_thread() {
  uint64_t (*id)() = fzgx::stall::g_thread_id_source.load(std::memory_order_acquire);
  return id ? id() : 0;
}

// Sets the baton's holder and tells the stall catcher who it is (stall_marker.h g_baton_thread; the game never reads
// it). `thread`: the holder's host thread when the caller knows it (the holder itself), else looked up.
void set_running_locked(Context* c, uint64_t thread = 0) {
  g_running = c;
  if (c && thread == 0) {
    for (const Host& h : g_hosts) {
      if (h.context == c) {
        thread = h.thread;
        break;
      }
    }
  }
  fzgx::stall::g_baton_thread.store(c ? thread : 0, std::memory_order_relaxed);
  fzgx::stall::g_baton_priority.store(c ? c->priority : -1, std::memory_order_relaxed);
}

void hand_baton_locked(Context* next) {
  set_running_locked(next);
  if (next) {
    next->state = Context::Running;
    next->cv.notify_one();
  }
}

// Waits until the baton is handed to `self`.
void take_baton_locked(std::unique_lock<std::mutex>& lock, Context* self) {
  if (g_running != self) {
    // (the stall catcher: this thread waits while another game context runs game code; the catcher samples the
    // holder)
    const fzgx::stall::Block waiting(fzgx::stall::kBatonWait);
    while (g_running != self) {
      if (g_running == nullptr && best_ready_locked() == self) {
        hand_baton_locked(self);
        break;
      }
      self->cv.wait(lock);
    }
  }
  // the holder's thread for certain: the one that has it now (it may have been handed the baton before its thread
  // started, when its thread was not known yet)
  set_running_locked(self, this_host_thread());
}

// Development: FZGX_TEST_STALL=<ms>@<frame>:idle (stall_marker.h test_freeze_idle): the armed time and the thread whose
// next idle wait stands still (0: none armed). One relaxed load per idle wait of a real-time run when not armed.
std::atomic<int> g_test_freeze_ms{0};
std::atomic<uint64_t> g_test_freeze_thread{0};

// Runs queued events and services. Called with the baton held and without the mutex.
void dispatch_pending() {
  if (!g_irq_enabled || g_in_dispatch) return;
  g_in_dispatch = true;
  g_irq_enabled = false;
  for (;;) {
    std::function<void()> fn;
    {
      std::lock_guard<std::mutex> lock(g_mutex);
      if (g_events.empty()) break;
      fn = std::move(g_events.front());
      g_events.pop_front();
    }
    fn();
  }
  std::vector<void (*)()> services;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    services = g_services;
  }
  for (auto* s : services) s();
  g_irq_enabled = true;
  g_in_dispatch = false;
}

}  // namespace

Context* current_context() { return t_self; }

uint64_t idle_ns() { return g_idle_ns.load(); }

SchedUsage sched_usage() {
  std::lock_guard<std::mutex> lock(g_mutex);
  return SchedUsage{g_contexts.size(), g_events.size()};
}

void register_context(Context* c) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_contexts.push_back(c);
}

void unregister_context(Context* c) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_contexts.erase(std::remove(g_contexts.begin(), g_contexts.end(), c), g_contexts.end());
  g_hosts.erase(std::remove_if(g_hosts.begin(), g_hosts.end(), [c](const Host& h) { return h.context == c; }),
                g_hosts.end());
}

void enter_main_context() {
  static Context main_ctx;
  main_ctx.priority = 16;  // the console's default thread priority
  main_ctx.state = Context::Running;
  t_self = &main_ctx;
  std::lock_guard<std::mutex> lock(g_mutex);
  g_contexts.push_back(&main_ctx);
  g_hosts.push_back({&main_ctx, this_host_thread()});
  set_running_locked(&main_ctx);
}

void run_as_context(Context* self, const std::function<void()>& body) {
  t_self = self;
  enter_console_float_mode_if_on();  // a new host thread starts with IEEE floats; the console's thread has NI (os.cpp)
  {
    std::unique_lock<std::mutex> lock(g_mutex);
    g_hosts.push_back({self, this_host_thread()});
    take_baton_locked(lock, self);
  }
  body();
  std::unique_lock<std::mutex> lock(g_mutex);
  self->state = Context::Done;
  g_hosts.erase(std::remove_if(g_hosts.begin(), g_hosts.end(), [self](const Host& h) { return h.context == self; }),
                g_hosts.end());
  hand_baton_locked(best_ready_locked());
  for (Context* c : g_contexts) c->cv.notify_all();  // joiners re-check
}

// The host threads of the game threads. A game thread runs on a host thread (run_as_context); when it has ended, that
// host thread waits here for the next game thread instead of ending. The game starts a thread for every frame of some
// of its work (the race start's gate-panel picture decoder, bg_common.c: about 420 in every race start), and some
// graphics drivers keep memory for every host thread that ever ran in the process: one vendor's OpenGL driver with its
// threaded optimization kept about 60-70 KB for each one, about 30 MB a race start, never given back
// (docs/PROBLEMS.md P-921). A game thread must end by returning through run_as_context: an OSExitThread or
// OSJoinThread added later must never end or join the host thread (ExitThread, _endthreadex, pthread_exit), because the
// host thread is used again.
namespace {

std::atomic<int> g_game_host_threads{0};  // host threads started for game threads (game_host_threads_started)

struct HostWorker {
  std::mutex mutex;
  std::condition_variable cv;
  Context* next = nullptr;  // the game thread to run
};

// The host threads that wait for a game thread (never destroyed: the waiting host threads outlive the static
// destructors at the end of the program).
std::mutex& idle_workers_mutex() {
  static auto* m = new std::mutex;
  return *m;
}
std::vector<HostWorker*>& idle_workers() {
  static auto* v = new std::vector<HostWorker*>;
  return *v;
}

void host_worker_main(HostWorker* w) {
  // Every game thread starts with the floating-point state of a new host thread; run_as_context then sets the
  // console's float mode, which changes only the flush bits, so the rounding mode, masks and flags that the game
  // thread before left must not carry over. (fesetenv changes nothing and returns non-zero when it cannot restore the
  // state; the SSE control and status register is restored on its own in any case.)
  std::fenv_t fresh;
  bool fenv_ok = std::fegetenv(&fresh) == 0;
  if (!fenv_ok) log("scheduler: the floating-point state of a new host thread cannot be read (fegetenv)\n");
#if defined(__x86_64__) || defined(_M_X64)
  const unsigned fresh_csr = _mm_getcsr();
#endif
  for (;;) {
    Context* c = nullptr;
    {
      std::unique_lock<std::mutex> lock(w->mutex);
      w->cv.wait(lock, [w] { return w->next != nullptr; });
      c = std::exchange(w->next, nullptr);
    }
    if (fenv_ok && std::fesetenv(&fresh) != 0) {
      fenv_ok = false;
      log("scheduler: the floating-point state of a reused host thread cannot be reset (fesetenv)\n");
    }
#if defined(__x86_64__) || defined(_M_X64)
    _mm_setcsr(fresh_csr);
#endif
    run_as_context(c, [c] { c->result = c->func(c->arg); });
    t_self = nullptr;  // (a waiting host thread is no game thread)
    std::lock_guard<std::mutex> lock(idle_workers_mutex());
    idle_workers().push_back(w);
  }
}

}  // namespace

void start_game_thread(Context* c) {
  HostWorker* w = nullptr;
  {
    std::lock_guard<std::mutex> lock(idle_workers_mutex());
    if (!idle_workers().empty()) {
      w = idle_workers().back();
      idle_workers().pop_back();
    }
  }
  if (!w) {
    w = new HostWorker;
    g_game_host_threads.fetch_add(1, std::memory_order_relaxed);
    std::thread(host_worker_main, w).detach();
  }
  {
    std::lock_guard<std::mutex> lock(w->mutex);
    w->next = c;
  }
  w->cv.notify_one();
}

int game_host_threads_started() { return g_game_host_threads.load(std::memory_order_relaxed); }

int game_host_threads_waiting() {
  std::lock_guard<std::mutex> lock(idle_workers_mutex());
  return static_cast<int>(idle_workers().size());
}

void make_ready(Context* c) {
  std::lock_guard<std::mutex> lock(g_mutex);
  if (c->state == Context::Blocked || c->state == Context::New) c->state = Context::Ready;
  if (g_running == nullptr) hand_baton_locked(best_ready_locked());
}

void post_event(std::function<void()> fn) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_events.push_back(std::move(fn));
}

void set_service_deadline(OSTime deadline) { g_service_deadline.store(deadline); }

void add_service(void (*fn)()) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_services.push_back(fn);
}

bool interrupts_enabled() { return g_irq_enabled; }
bool set_interrupts(bool enabled) {
  const bool old = g_irq_enabled;
  g_irq_enabled = enabled;
  return old;
}

void safe_point() {
  dispatch_pending();
  Context* self = t_self;
  if (!self || !g_irq_enabled) return;
  std::unique_lock<std::mutex> lock(g_mutex);
  Context* best = best_ready_locked();
  if (best && best->priority < self->priority) {  // a higher-priority thread became ready
    self->state = Context::Ready;
    hand_baton_locked(best);
    take_baton_locked(lock, self);
  }
}

void wait_until(OSTime deadline, const std::function<bool()>& done) {
  Context* self = t_self;
  // `done` may take g_mutex itself, so it is only ever evaluated without holding it.
  auto finished = [&] { return (done && done()) || (deadline >= 0 && now() >= deadline); };
  {
    std::unique_lock<std::mutex> lock(g_mutex);
    self->state = Context::Blocked;
    self->wait_deadline = deadline;
    hand_baton_locked(best_ready_locked());
  }
  for (;;) {
    if (finished()) break;
    // Nobody runs game code: act as the interrupt context so events and audio keep flowing.
    bool idle;
    {
      std::unique_lock<std::mutex> lock(g_mutex);
      idle = g_running == nullptr && best_ready_locked() == nullptr;
      if (idle) set_running_locked(self, this_host_thread());
    }
    if (idle) {
      dispatch_pending();
      const bool still_waiting = !finished();
      OSTime jump_to = -1;
      {
        std::unique_lock<std::mutex> lock(g_mutex);
        set_running_locked(nullptr);
        Context* next = best_ready_locked();
        if (next) {
          hand_baton_locked(next);
          idle = false;  // a game context runs while this one sleeps
        } else if (still_waiting && virtual_time()) {
          // Deterministic mode: nobody can run, so time jumps to the earliest pending deadline.
          for (Context* c : g_contexts)
            if (c->state == Context::Blocked && c->wait_deadline >= 0 && (jump_to < 0 || c->wait_deadline < jump_to))
              jump_to = c->wait_deadline;
        }
      }
      if (jump_to > now()) advance_virtual_time(jump_to - now());
      if (!still_waiting) break;
      if (jump_to >= 0) continue;
    }
    if (idle && g_test_freeze_ms.load(std::memory_order_relaxed) != 0 &&
        g_test_freeze_thread.load(std::memory_order_relaxed) == this_host_thread()) {
      const int ms = g_test_freeze_ms.exchange(0);  // (development: test_freeze_idle armed it for this thread)
      if (ms > 0) fzgx_test_idle_freeze(ms);
    }
    const auto t0 = std::chrono::steady_clock::now();
    idle_sleep();
    if (idle)
      g_idle_ns += (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count();
  }
  std::unique_lock<std::mutex> lock(g_mutex);
  self->state = Context::Ready;
  self->wait_deadline = -1;
  if (g_running == nullptr) hand_baton_locked(best_ready_locked());
  take_baton_locked(lock, self);
  lock.unlock();
  dispatch_pending();
}

void block_on_context(Context* other) {
  wait_until(-1, [other] {
    std::lock_guard<std::mutex> lock(g_mutex);
    return other->state == Context::Done;
  });
}

// Development: FZGX_TEST_STALL=<ms>@<frame>:baton (stall_marker.h). A game context of the highest priority on a new
// host thread becomes ready; the scheduler hands it the baton at the calling context's next safe point or wait, and it
// keeps it, asleep, for `milliseconds`. Real-time development runs only (the time it holds the baton is wall time).
static void test_hold_baton_impl(int milliseconds) {
  auto* holder = new Context;
  holder->priority = 0;
  register_context(holder);
  std::thread([holder, milliseconds] {
    run_as_context(holder, [milliseconds] {
      fzgx::stall::name_this_thread("test baton holder");
      const fzgx::stall::Block holding("test baton holder (keeps the baton, asleep)");
      std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
    });
    unregister_context(holder);
    delete holder;
  }).detach();
  make_ready(holder);
}

// Development: FZGX_TEST_STALL=<ms>@<frame>:idle (stall_marker.h): arms the idle freeze for the calling thread's next
// idle wait in wait_until (above).
static void test_freeze_idle_impl(int milliseconds) {
  g_test_freeze_thread.store(this_host_thread(), std::memory_order_relaxed);
  g_test_freeze_ms.store(milliseconds);
}

void log(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  std::vfprintf(stdout, fmt, ap);
  va_end(ap);
  std::fflush(stdout);
}

}  // namespace fzgx::port

void fzgx::stall::test_hold_baton(int milliseconds) { fzgx::port::test_hold_baton_impl(milliseconds); }
void fzgx::stall::test_freeze_idle(int milliseconds) { fzgx::port::test_freeze_idle_impl(milliseconds); }

#if defined(_MSC_VER) && !defined(__clang__)
#define FZGX_SCHED_NOINLINE __declspec(noinline)
#else
#define FZGX_SCHED_NOINLINE __attribute__((noinline))
#endif

// The idle freeze of test_freeze_idle (named, so that the stall line's stack shows it): with the scheduler's lock held
// (no other game context can run, so the retrace service runs nowhere), asleep in steps of about 1 ms, each added to
// the scheduler's idle time as it passes (as the idle loop's sleeps are, but at once: the catcher looks meanwhile).
extern "C" FZGX_SCHED_NOINLINE void fzgx_test_idle_freeze(int milliseconds) {
  using clock = std::chrono::steady_clock;
  const std::lock_guard<std::mutex> lock(fzgx::port::g_mutex);
  const auto end = clock::now() + std::chrono::milliseconds(milliseconds);
  for (auto t = clock::now(); t < end;) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const auto t2 = clock::now();
    fzgx::port::g_idle_ns += (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(t2 - t).count();
    t = t2;
  }
}
