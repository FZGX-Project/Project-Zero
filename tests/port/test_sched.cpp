// Tests for the execution model: baton, safe points, game threads (and the host threads they run on), virtual time.
#include <chrono>
#include <cstdio>
#include <thread>
#include <vector>

#include "dolphin/os.h"
#include "port.h"

static int failures = 0;
#define CHECK(cond)                                                                    \
  do {                                                                                 \
    if (!(cond)) {                                                                     \
      std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond);    \
      failures++;                                                                      \
    }                                                                                  \
  } while (0)

static std::vector<int> g_order;
static volatile int g_worker_done = 0;

static void* worker(void* arg) {
  g_order.push_back(*static_cast<int*>(arg));
  g_worker_done = 1;
  return nullptr;
}

// Waits (host time, at most 10 s) until every host thread started for game threads waits for its next game thread.
static bool host_threads_waiting() {
  const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  while (std::chrono::steady_clock::now() < end) {
    if (fzgx::port::game_host_threads_waiting() == fzgx::port::game_host_threads_started()) return true;
    std::this_thread::yield();
  }
  return false;
}

static volatile int g_runs = 0;
static void* count_run(void* arg) {
  g_runs = g_runs + 1;
  return arg;
}

// A high-priority game thread that waits 16 ms of the console clock in the middle.
static void* waiting_worker(void*) {
  g_order.push_back(2);
  fzgx::port::wait_until(fzgx::port::now() + OSMillisecondsToTicks(16));
  g_order.push_back(4);
  return nullptr;
}

int main() {
  fzgx::port::InitOptions opt;
  opt.virtual_time = true;
  opt.headless = true;
  opt.arena_size = 1u << 20;
  fzgx::port::init(opt);

  // Events run at safe points only while interrupts are enabled.
  int fired = 0;
  fzgx::port::post_event([&] { fired++; });
  BOOL level = OSDisableInterrupts();
  fzgx::port::safe_point();
  CHECK(fired == 0);
  OSRestoreInterrupts(level);
  CHECK(fired == 1);

  // A low-priority thread runs only when the main context blocks.
  static OSThread thread;
  static int id = 7;
  CHECK(OSIsThreadTerminated(&thread));
  CHECK(OSCreateThread(&thread, worker, &id, nullptr, 0, 30, OS_THREAD_ATTR_DETACH));
  CHECK(!OSIsThreadTerminated(&thread));
  OSResumeThread(&thread);
  g_order.push_back(1);  // main continues first: the worker has lower priority
  const OSTime t0 = fzgx::port::now();
  fzgx::port::wait_until(t0 + OSMillisecondsToTicks(16));
  CHECK(g_worker_done == 1);
  CHECK(g_order.size() == 2 && g_order[0] == 1 && g_order[1] == 7);
  CHECK(OSIsThreadTerminated(&thread));
  // virtual time jumped exactly to the deadline
  CHECK(fzgx::port::now() - t0 == OSMillisecondsToTicks(16));
  // each clock read by the game costs 1 us of virtual time (busy-waits on the clock terminate)
  const OSTime r0 = OSGetTime();
  CHECK(OSGetTime() - r0 == OS_TIMER_CLOCK / 1000000);

  // Re-creating the finished thread in the same storage works (the game does this every frame).
  CHECK(OSCreateThread(&thread, worker, &id, nullptr, 0, 30, OS_THREAD_ATTR_DETACH));
  OSResumeThread(&thread);
  fzgx::port::wait_until(-1, [] { return g_worker_done == 1; });
  fzgx::port::wait_until(fzgx::port::now() + 1);
  CHECK(OSIsThreadTerminated(&thread));

  // Game threads run on host threads used again (docs/PROBLEMS.md P-921: the game starts a thread for every frame of
  // the race start, and some graphics drivers keep memory for every host thread that ever ran in the process): 100
  // game threads one after another, each started when the one before has ended and every host thread waits, start
  // no new host thread.
  CHECK(host_threads_waiting());
  const int hosts_before = fzgx::port::game_host_threads_started();
  int runs_seen = 0;
  for (int i = 0; i < 100; i++) {
    const int runs = g_runs;
    CHECK(OSCreateThread(&thread, count_run, nullptr, nullptr, 0, 30, OS_THREAD_ATTR_DETACH));
    OSResumeThread(&thread);
    fzgx::port::wait_until(-1, [runs] { return g_runs == runs + 1; });
    fzgx::port::wait_until(fzgx::port::now() + 1);
    if (OSIsThreadTerminated(&thread) && g_runs == runs + 1) runs_seen++;
    CHECK(host_threads_waiting());
  }
  const int hosts_new = fzgx::port::game_host_threads_started() - hosts_before;
  std::printf("100 game threads one after another: %d run(s) seen, %d new host thread(s), %d host thread(s) in all\n",
              runs_seen, hosts_new, fzgx::port::game_host_threads_started());
  CHECK(runs_seen == 100);
  CHECK(hosts_before >= 1 && hosts_new == 0);

  // Two game threads alive at once: a high-priority one starts at once, waits, and another one (low priority) starts
  // and ends meanwhile on a second host thread; then the first one ends. A game thread started afterwards uses one of
  // the waiting host threads again.
  {
    static OSThread high, low;
    static int id_low = 3;
    g_order.clear();
    CHECK(host_threads_waiting());
    const OSTime t1 = fzgx::port::now();
    CHECK(OSCreateThread(&high, waiting_worker, nullptr, nullptr, 0, 8, OS_THREAD_ATTR_DETACH));
    OSResumeThread(&high);  // higher priority than the main context: it runs until it waits
    CHECK(OSCreateThread(&low, worker, &id_low, nullptr, 0, 30, OS_THREAD_ATTR_DETACH));
    OSResumeThread(&low);  // lower priority: it runs when the main context waits
    g_order.push_back(1);
    fzgx::port::wait_until(t1 + OSMillisecondsToTicks(32));
    CHECK(OSIsThreadTerminated(&high) && OSIsThreadTerminated(&low));
    CHECK(g_order.size() == 4 && g_order[0] == 2 && g_order[1] == 1 && g_order[2] == 3 && g_order[3] == 4);
    CHECK(fzgx::port::game_host_threads_started() >= 2);  // the waiting game thread kept its host thread
    CHECK(host_threads_waiting());
    const int hosts = fzgx::port::game_host_threads_started();
    const int runs = g_runs;
    CHECK(OSCreateThread(&thread, count_run, nullptr, nullptr, 0, 30, OS_THREAD_ATTR_DETACH));
    OSResumeThread(&thread);
    fzgx::port::wait_until(-1, [runs] { return g_runs == runs + 1; });
    fzgx::port::wait_until(fzgx::port::now() + 1);
    CHECK(OSIsThreadTerminated(&thread));
    std::printf("two game threads at once: order %d %d %d %d, %d host thread(s); one more game thread: %d\n",
                g_order.size() > 0 ? g_order[0] : -1, g_order.size() > 1 ? g_order[1] : -1,
                g_order.size() > 2 ? g_order[2] : -1, g_order.size() > 3 ? g_order[3] : -1, hosts,
                fzgx::port::game_host_threads_started());
    CHECK(fzgx::port::game_host_threads_started() == hosts);
  }

  // The console clock counts from 2000-01-01 00:00; virtual time starts at a fixed date (port.h).
  OSCalendarTime td{};
  OSTicksToCalendarTime(0, &td);
  CHECK(td.year == 2000 && td.mon == 0 && td.mday == 1 && td.hour == 0 && td.wday == 6 && td.yday == 0);
  OSTicksToCalendarTime(OSSecondsToTicks(OSTime{59 * 86400 + 3723}) + OSMillisecondsToTicks(OSTime{250}), &td);
  CHECK(td.year == 2000 && td.mon == 1 && td.mday == 29 && td.yday == 59 && td.wday == 2);  // leap day, a Tuesday
  CHECK(td.hour == 1 && td.min == 2 && td.sec == 3 && td.msec == 250 && td.usec == 0);
  OSTicksToCalendarTime(OSSecondsToTicks(OSTime{-1}), &td);  // before 2000
  CHECK(td.year == 1999 && td.mon == 11 && td.mday == 31 && td.hour == 23 && td.min == 59 && td.sec == 59);
  OSTicksToCalendarTime(OSGetTime(), &td);
  const int* start = fzgx::port::kVirtualStartDate;
  CHECK(td.year == start[0] && td.mon + 1 == start[1] && td.mday == start[2] && td.hour == start[3]);
  const OSTime read = OSGetTime();  // a clock read costs 1 us of virtual time
  const OSTime base = read - fzgx::port::now();
  CHECK(fzgx::port::console_time() - fzgx::port::now() == base);

  // Arena allocations are aligned and move the bounds.
  char* lo = static_cast<char*>(OSGetArenaLo());
  void* p = OSAllocFromArenaLo(100, 32);
  CHECK(reinterpret_cast<uintptr_t>(p) % 32 == 0);
  CHECK(static_cast<char*>(OSGetArenaLo()) >= lo + 100);

  if (failures) {
    std::fprintf(stderr, "%d check(s) failed\n", failures);
    return 1;
  }
  std::printf("all scheduler tests passed\n");
  return 0;
}
