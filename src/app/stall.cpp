// The stall catcher; see stall.h and docs/DIAGNOSTICS.md "Stalls".
//
// Threads: presented() runs on the game thread (after each present) and only stores a record of the picture (its
// time, the thread's CPU cycles, the scheduler's idle time, the page faults, the renderer's pipeline counters);
// everything else runs on the watchdog thread (crash.cpp: poll() every 25 ms), which keeps its state in g_watch
// without locks. Every stall (no game picture for 150 ms) gets a line: the game's own loading pauses a compact one
// ("loading"), the others a full look (the game thread suspended for some microseconds by capture_stack, its stack,
// the baton's holder, the other programs) within a limit per minute and kind (in races / elsewhere), else a short line
// (the published marker and the CPU time: nothing suspended). A line is written once the stall ended (a full look's at
// least 0.1 s after the look, so that the other programs' CPU use is measured over a useful time), or 1 s after the
// look if the stall goes on (a loading pause's when it ends). The kind is checked again at the second look and at the
// stall's end, with the time of the game's own disc reads left out (sample_reads: no retrace runs during a read).
#include "stall.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
// after windows.h
#include <psapi.h>
#include <tlhelp32.h>
#endif

#include "card/storage.h"
#include "crash.h"
#include "crash_util.h"
#include "diag_game.h"
#include "port.h"
#include "problem_report.h"
#include "render.h"
#include "stall_marker.h"
#include "vi/vi_port.h"

#if defined(_MSC_VER) && !defined(__clang__)
#define FZGX_STALL_NOINLINE __declspec(noinline)
#else
#define FZGX_STALL_NOINLINE __attribute__((noinline))
#endif

// The busy loop of FZGX_TEST_STALL (stall.h): computes until the time is over.
extern "C" FZGX_STALL_NOINLINE void fzgx_test_stall_busy(int milliseconds) {
  const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(milliseconds);
  volatile uint64_t spin = 0;
  while (std::chrono::steady_clock::now() < end) {
    for (int i = 0; i < 1000; i++) spin = spin + 1;
  }
}

namespace fzgx::app::stall {

namespace {

namespace storage = fzgx::port::storage;
using fzgx::stall::now_ns;

constexpr int64_t kMs = 1000000;              // nanoseconds
constexpr int kMaxFrames = 48;                // return addresses kept per look
constexpr int kStallsPerMinuteDefault = 4;    // full looks per minute, separately in races and elsewhere
constexpr int64_t kFullEveryNs = 5000 * kMs;  // ... and one at least this often (a long slowdown)
constexpr int kLoadingPerMinuteDefault = 20;  // loading lines per minute
constexpr int64_t kMinute = 60000 * kMs;
constexpr int64_t kMeasureNs = 100 * kMs;          // the other programs' CPU use: measured over at least this long
constexpr int64_t kWriteLateNs = 1000 * kMs;       // a look's line is written this long after it if the stall goes on
constexpr int64_t kLoadingLateNs = 30000 * kMs;    // a loading pause's line, if it goes on that long
constexpr double kLoadingIdleShare = 0.5;          // the game was idle at least this share of a stall: loading, if ...
constexpr double kLoadingRetraceShare = 0.5;       // ... at least this share of the display retraces due came meanwhile
constexpr double kRetraceNs = 1e9 * 1001 / 60000;  // the display's retrace period (59.94 Hz, port/vi/vi.cpp)
constexpr int64_t kQuietNs = 100 * kMs;  // the catcher's own thread did not run this long (it looks every 25 ms): said
constexpr int kRecentLines = 5;          // state.txt
constexpr double kLongSuspendUs = 2000;  // a stack capture that kept the thread still this long says so
constexpr int kKnownThreads = 8;         // presenting threads whose handles are kept (KnownThread)
constexpr size_t kMaxReadSpans = 512;    // the game's disc reads kept per stall (sample_reads; the rest not counted)

bool g_enabled = false;
int g_stalls_per_minute = kStallsPerMinuteDefault;    // (FZGX_STALL_PER_MINUTE: tests)
int g_loading_per_minute = kLoadingPerMinuteDefault;  // (FZGX_STALL_LOADING_PER_MINUTE: tests; 0 = none listed)
int g_looks = 2;                                      // looks per stall (FZGX_STALL_MS: one or two limits)
int64_t g_limit_ns[2] = {150 * kMs, 300 * kMs};
std::atomic<bool> g_name_programs{false};  // set_name_other_programs (the player's privacy setting; opt-in)
std::atomic<bool> g_stopping{false};      // stop(): the program ends
std::atomic<bool> g_flushed{false};       // the watchdog wrote the last lines after stop()
std::atomic<bool> g_watching{false};      // poll() has run (the watchdog thread exists)
// page faults of the catcher's own work so far (the other programs' list maps the system's process list into this
// program; the stack copy, the names): left out of the lines' count
std::atomic<uint64_t> g_own_faults{0};

// What the game thread publishes at each present: a record of the picture in a ring of the last kPictures (so that the
// watchdog, which looks every 25 ms, finds the first picture after a stall even when several came between two polls).
// `frame` is written last; -1 while the record is written (a reader takes a record only when its frame was the same
// before and after it read the rest).
struct Picture {
  std::atomic<long> frame{-1};
  std::atomic<int64_t> ns{0};       // when (now_ns)
  std::atomic<uint64_t> thread{0};  // the presenting thread
  std::atomic<bool> cpu_ok{false};
  std::atomic<uint64_t> cpu{0};       // its CPU cycles (thread_cycles)
  std::atomic<uint64_t> idle{0};      // the scheduler's idle time (port::idle_ns: no game context could run)
  std::atomic<uint32_t> retraces{0};  // the display retraces so far (port::vi::retrace_count)
  std::atomic<bool> faults_ok{false};
  std::atomic<uint64_t> faults{0};      // the program's page faults
  std::atomic<uint64_t> own_faults{0};  // g_own_faults then
  std::atomic<uint64_t> pipelines{0}, pipeline_ns{0}, pipeline_waits{0}, pipeline_wait_ns{0};  // render::Timing
  std::atomic<uint64_t> scene{0};  // the game's scene then (diag_game_scene_code: mode, submode, race state)
  std::atomic<uint64_t> waits_ended{0};  // crash::deliberate_waits_ended() then
  // the time in deliberate waits so far (crash::deliberate_wait_ns) and this thread's CPU cycles inside them
  // (crash::deliberate_wait_cycles) then: left out of the lines of the stalls that held such a wait
  std::atomic<int64_t> wait_ns{0};
  std::atomic<uint64_t> wait_cycles{0};
};
constexpr long kPictures = 16;
Picture g_pictures[kPictures];
std::atomic<long> g_frame{-1};  // the newest picture's frame

// A consistent copy of a Picture (the watchdog's side).
struct PictureCopy {
  long frame = -1;
  int64_t ns = 0;
  uint64_t thread = 0;
  bool cpu_ok = false, faults_ok = false;
  uint64_t cpu = 0, idle = 0, faults = 0, own_faults = 0;
  uint32_t retraces = 0;
  uint64_t pipelines = 0, pipeline_ns = 0, pipeline_waits = 0, pipeline_wait_ns = 0;
  uint64_t scene = 0;
  uint64_t waits_ended = 0;
  int64_t wait_ns = 0;
  uint64_t wait_cycles = 0;
};

bool read_picture(long frame, PictureCopy& c) {
  if (frame < 0) return false;
  const Picture& p = g_pictures[frame % kPictures];
  if (p.frame.load(std::memory_order_acquire) != frame) return false;
  c.frame = frame;
  c.ns = p.ns.load(std::memory_order_relaxed);
  c.thread = p.thread.load(std::memory_order_relaxed);
  c.cpu_ok = p.cpu_ok.load(std::memory_order_relaxed);
  c.cpu = p.cpu.load(std::memory_order_relaxed);
  c.idle = p.idle.load(std::memory_order_relaxed);
  c.retraces = p.retraces.load(std::memory_order_relaxed);
  c.faults_ok = p.faults_ok.load(std::memory_order_relaxed);
  c.faults = p.faults.load(std::memory_order_relaxed);
  c.own_faults = p.own_faults.load(std::memory_order_relaxed);
  c.pipelines = p.pipelines.load(std::memory_order_relaxed);
  c.pipeline_ns = p.pipeline_ns.load(std::memory_order_relaxed);
  c.pipeline_waits = p.pipeline_waits.load(std::memory_order_relaxed);
  c.pipeline_wait_ns = p.pipeline_wait_ns.load(std::memory_order_relaxed);
  c.scene = p.scene.load(std::memory_order_relaxed);
  c.waits_ended = p.waits_ended.load(std::memory_order_relaxed);
  c.wait_ns = p.wait_ns.load(std::memory_order_relaxed);
  c.wait_cycles = p.wait_cycles.load(std::memory_order_relaxed);
  std::atomic_thread_fence(std::memory_order_acquire);
  return p.frame.load(std::memory_order_relaxed) == frame;
}

// The first picture after `frame` still in the ring (the missed stalls' loop in poll: it may be many frames later when
// the ring wrapped; a stall's end is only the next frame itself: read_picture(frame + 1)).
bool first_picture_after(long frame, PictureCopy& out) {
  bool found = false;
  for (long i = 0; i < kPictures; i++) {
    PictureCopy c;
    const long f = g_pictures[i].frame.load(std::memory_order_acquire);
    if (f <= frame || (found && f >= out.frame) || !read_picture(f, c)) continue;
    out = c;
    found = true;
  }
  return found;
}

// FZGX_TEST_STALL (parsed at start, read-only after).
struct TestStall {
  long frame = 0;
  long to = 0;  // the last frame of a range "<ms>@<from>-<to>" (= frame for one frame)
  int ms = 0;
  std::string marker;  // "" = busy in fzgx_test_stall_busy; "baton", "minimized", "idle", "end-hang": stall.h
};
// (never destroyed, as the other objects below that the watchdog thread uses: crash.cpp leaves that thread running when
// it does not end within about 1 s at the end of the program, and the end of the program destroys static objects;
// abandon() then stops its writing)
std::vector<TestStall>& g_tests = *new std::vector<TestStall>;
std::atomic<int> g_test_end_hang_ms{0};  // FZGX_TEST_STALL ":end-hang": the watchdog's last flush then waits this long
std::atomic<int> g_test_catcher_sleep_ms{0};  // FZGX_TEST_STALL ":idle-all": the watchdog's next poll waits this long
// FZGX_TEST_STALL ":clock-back": the catcher reads the system's clock this much early (100 ns units), as after the
// clock was set back
std::atomic<uint64_t> g_test_clock_back{0};
// FZGX_TEST_STALL ":suspend-in-loading": at the next loading pause's first look, the game thread is suspended this long
std::atomic<int> g_test_suspend_in_loading_ms{0};
// FZGX_TEST_STALL ":slow-read-in-loading": at the next loading pause's first look, the game's next disc read is held
// this long
std::atomic<int> g_test_slow_read_in_loading_ms{0};
// FZGX_TEST_STALL ":menu-in-loading": at the next loading pause's first look, the in-game menu is asked to open (with
// the function main.cpp gave: set_test_menu_opener)
std::atomic<bool> g_test_menu_in_loading{false};
std::atomic<void (*)()> g_test_menu_opener{nullptr};

// The system's time for open_thread's check (system_time_now, or earlier: g_test_clock_back).
uint64_t look_time() { return system_time_now() - g_test_clock_back.load(std::memory_order_relaxed); }

// The last lines (state.txt): each as written, and without the other programs' names (shown when the player turned
// the names off since: the privacy setting covers the reports too). The game's loading pauses only as a count.
struct Recent {
  std::string named, unnamed;
};
std::mutex& g_recent_mu = *new std::mutex;
std::deque<Recent>& g_recent = *new std::deque<Recent>;  // (g_recent_mu)
long g_loading_pauses = 0;                               // (g_recent_mu)
double g_loading_longest_ms = 0;                         // (g_recent_mu)
char g_loading_longest_where[300] = "";                  // (g_recent_mu)
// abandon(): the program ends without waiting for the watchdog thread any more: no more lines
std::atomic<bool> g_abandoned{false};

uint64_t this_thread_id() {
#ifdef _WIN32
  return GetCurrentThreadId();
#else
  return 0;
#endif
}

std::string format(const char* fmt, ...)
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((format(printf, 1, 2)))
#endif
    ;
std::string format(const char* fmt, ...) {
  char buf[512];
  va_list ap;
  va_start(ap, fmt);
  std::vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  return buf;
}

// Writes a line to the session log (stdout) and keeps it for state.txt (`unnamed`: the same line without the other
// programs' names; "" = the same as `line`).
void write_line(const std::string& line, const std::string& unnamed = "") {
  if (g_abandoned.load()) return;
  std::printf("%s\n", line.c_str());
  std::fflush(stdout);
  std::lock_guard<std::mutex> lk(g_recent_mu);
  g_recent.push_back(Recent{line, unnamed.empty() ? line : unnamed});
  while (g_recent.size() > static_cast<size_t>(kRecentLines)) g_recent.pop_front();
}

// A handle of the thread with this id (kept open: an open handle keeps the id from being reused; another id closes
// it). open_thread refuses a thread created after `seen` (the moment the id was read: a thread that reused the id of
// one that ended) and other programs' threads.
struct ThreadRef {
  uint64_t id = 0;
  void* h = nullptr;
  void* get(uint64_t want, uint64_t seen) {
    if (want == id && h) return h;
    close_thread(h);
    id = want;
    h = open_thread(want, seen);
    return h;
  }
};

// The handles of the threads that live as long as the program: the main thread's (opened at start) and each presenting
// thread's (the game thread: opened by that thread itself at its first picture, so it is certainly the thread with
// that id). Never closed (an open handle keeps its thread's id from being reused, even after the thread ended), so
// these need no creation-time check against the system's clock (open_thread's, for the short-lived baton holders: a
// clock set back would make it refuse threads made before the change). Written once per slot (handle, then id with
// release); read by the watchdog.
struct KnownThread {
  std::atomic<uint64_t> id{0};
  std::atomic<void*> handle{nullptr};
};
KnownThread g_known[kKnownThreads];
std::atomic<int> g_known_count{0};

void keep_known(uint64_t id, void* handle) {
  if (id == 0 || !handle) return;
  const int i = g_known_count.fetch_add(1);
  if (i >= kKnownThreads) {  // (more presenting threads than slots: those are opened by id at each look)
    close_thread(handle);
    return;
  }
  g_known[i].handle.store(handle, std::memory_order_relaxed);
  g_known[i].id.store(id, std::memory_order_release);
}

void* known_handle(uint64_t id) {
  if (id == 0) return nullptr;
  for (const KnownThread& k : g_known) {
    if (k.id.load(std::memory_order_acquire) == id) return k.handle.load(std::memory_order_relaxed);
  }
  return nullptr;
}

// The handle for capturing and timing the thread with this id: a known one, else opened by id (`ref`; `seen`:
// open_thread's).
void* thread_handle(ThreadRef& ref, uint64_t id, uint64_t seen) {
  if (void* h = known_handle(id)) return h;
  return ref.get(id, seen);
}

#ifdef _WIN32
// ---- Windows: counters, other programs ---------------------------------------------------------------------

// "gfxdrv64.dll" -> "gfxdrv64"
std::string program_name(const std::string& m) {
  const size_t dot = m.rfind('.');
  return dot == std::string::npos || dot == 0 ? m : m.substr(0, dot);
}

uint64_t ft64(const FILETIME& f) { return (static_cast<uint64_t>(f.dwHighDateTime) << 32) | f.dwLowDateTime; }

uint64_t process_faults(bool* ok = nullptr) {
  PROCESS_MEMORY_COUNTERS pm{};
  pm.cb = sizeof pm;
  const bool got = K32GetProcessMemoryInfo(GetCurrentProcess(), &pm, sizeof pm) != FALSE;
  if (ok) *ok = got;
  return got ? pm.PageFaultCount : 0;
}

// The system's times (100 ns; its kernel time includes the idle time).
bool system_times(uint64_t& idle, uint64_t& total) {
  FILETIME i, k, u;
  if (!GetSystemTimes(&i, &k, &u)) return false;
  idle = ft64(i);
  total = ft64(k) + ft64(u);
  return true;
}

// The CPU time of every process (the other programs' share at a look).
struct ProcessTime {
  DWORD pid = 0;
  uint64_t created = 0, cpu = 0;  // 100 ns
  std::string name;
};

void snapshot_processes(std::vector<ProcessTime>& out) {
  out.clear();
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snap == INVALID_HANDLE_VALUE) return;
  PROCESSENTRY32W pe{};
  pe.dwSize = sizeof pe;
  const DWORD self = GetCurrentProcessId();
  for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
    if (pe.th32ProcessID == 0 || pe.th32ProcessID == self) continue;
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
    if (!p) continue;  // (protected system processes)
    FILETIME create, exit, kernel, user;
    if (GetProcessTimes(p, &create, &exit, &kernel, &user)) {
      ProcessTime t;
      t.pid = pe.th32ProcessID;
      t.created = ft64(create);
      t.cpu = ft64(kernel) + ft64(user);
      t.name = program_name(storage::to_utf8(std::filesystem::path(pe.szExeFile)));
      out.push_back(std::move(t));
    }
    CloseHandle(p);
  }
  CloseHandle(snap);
}

int logical_cpus() {
  static const int n = [] {
    const DWORD all = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    return all > 0 ? static_cast<int>(all) : 1;
  }();
  return n;
}

// "clang++ (6) 45 %, example.exe 6 %": the programs that used the most CPU between the two snapshots, as shares of the
// whole machine (as the Task Manager shows them; processes of the same name added up; under 1 % left out).
std::string top_processes(const std::vector<ProcessTime>& a, int64_t a_ns, const std::vector<ProcessTime>& b,
                          int64_t b_ns) {
  const double wall = static_cast<double>(b_ns - a_ns) / 100.0;  // 100 ns units
  if (wall <= 0 || a.empty() || b.empty()) return "";
  std::map<DWORD, const ProcessTime*> before;
  for (const ProcessTime& t : a) before[t.pid] = &t;
  struct Use {
    double cpu = 0;
    int count = 0;
  };
  std::map<std::string, Use> by_name;
  for (const ProcessTime& t : b) {
    const auto it = before.find(t.pid);
    if (it == before.end() || it->second->created != t.created || t.cpu < it->second->cpu) continue;
    Use& u = by_name[t.name];
    u.cpu += static_cast<double>(t.cpu - it->second->cpu);
    u.count++;
  }
  std::vector<std::pair<double, std::string>> list;
  for (const auto& [name, u] : by_name) {
    const double share = 100.0 * u.cpu / (wall * logical_cpus());
    if (share < 1.0) continue;
    list.emplace_back(share, u.count > 1 ? name + " (" + std::to_string(u.count) + ")" : name);
  }
  std::sort(list.begin(), list.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
  std::string out;
  for (size_t i = 0; i < list.size() && i < 5; i++) {
    out += format("%s%s %.0f %%", i ? ", " : "", list[i].second.c_str(), list[i].first);
  }
  return out.empty() ? "none above 1 %" : out;
}

// The thread runs the system's modal loop: the player drags or resizes the window, or a window menu is open (the
// thread waits there on purpose, inside SDL_PollEvent).
bool in_modal_loop(uint64_t thread) {
  if (thread == 0) return false;
  GUITHREADINFO gi{};
  gi.cbSize = sizeof gi;
  return GetGUIThreadInfo(static_cast<DWORD>(thread), &gi) &&
         (gi.flags & (GUI_INMOVESIZE | GUI_INMENUMODE | GUI_SYSTEMMENUMODE | GUI_POPUPMENUMODE)) != 0;
}
#endif  // _WIN32

// ---- the watch (watchdog thread) -----------------------------------------------------------------------------------

// The kinds of stalls (their limits per minute are separate): elsewhere, in a race (the race itself: diag_game.h's
// racing state of a race the players drive; the title's attract race counts as elsewhere), and the game's own loading
// pauses (compact lines, never a full look).
enum Kind : int { kElsewhere = 0, kRace = 1, kLoading = 2 };

// Another thread that was inside a marker for the whole stall (the GL presenter in its swap, a save being written).
struct OtherThread {
  uint64_t id = 0;
  const char* label = nullptr;
  const char* what = nullptr;
  int64_t since_ns = 0;
};

// One look at a stall, until its line is written.
struct Look {
  bool pending = false;
  int which = 0;  // 1: the first look, 2: the second
  int kind = kElsewhere;
  bool full = false;                  // a full look (stacks, the other programs); else a short line or a loading line
  int full_looks = 0;                 // a short line: the full looks of its kind in the last minute
  int loading_unlisted = 0;           // a loading line: loading pauses left out (the limit per minute) before it
  long frame = 0;                     // the last picture
  int64_t picture_ns = 0, at_ns = 0;  // the last picture's time, the look's
  int64_t measure_ns = 0;             // the other programs' CPU use is measured from here (after the look's work)
  char scene[300] = {};
  bool minimized = false;       // the window was minimized at the look
  bool report_writing = false;  // a problem report was being written in the background at the look
  // the game thread: the one that presented the last picture
  uint64_t thread = 0;
  bool is_main = false;
  uint64_t frames[kMaxFrames] = {};
  size_t nframes = 0;
  CaptureInfo capture;
  fzgx::stall::SlotCopy marks;
  bool has_marks = false;
  // the main thread, when another thread presented the last picture
  uint64_t main_frames[16] = {};
  size_t main_nframes = 0;
  fzgx::stall::SlotCopy main_marks;
  bool has_main_marks = false;
  // the baton's holder, when the game thread waits for the baton (stall_marker.h kBatonWait)
  bool baton_wait = false;
  uint64_t holder = 0;
  int holder_priority = -1;
  uint64_t holder_after = 0;  // the published holder again, after the captures
  uint64_t holder_frames[16] = {};
  size_t holder_nframes = 0;
  fzgx::stall::SlotCopy holder_marks;
  bool has_holder_marks = false;
  OtherThread others[3];
  int nothers = 0;
  // since the last picture (the page faults without those of the catcher's own work)
  double cpu_ms = -1;
  double idle_share = -1;      // the scheduler's idle time / the time since the last picture
  uint32_t retraces = 0;       // the display retraces that came since the last picture ...
  double retraces_due = -1;    // ... and how many were due (the time / the retrace period); -1: not known
  bool retraces_came = false;  // ... at least half of them (kLoadingRetraceShare)
  // a second look: whether the retraces came since the first look (1) or not (0), the game's disc reads left out of
  // those due (sample_reads); -1 not known; and the time in those reads
  int recent_came = -1;
  double since_read_ms = 0;
  // a second look: at least half of the retraces due since the last picture came, the disc reads left out (the later
  // checks' rule: waited_outside_reads)
  bool came_outside_reads = false;
  // the game's disc reads during the stall (sample_reads), from the last picture to the stall's end: set when the end
  // was seen (at least: a read's end is the last poll that saw it); -1 not known
  int64_t read_ns = -1;
  // a loading look over the loading lines' limit (at most g_loading_per_minute a minute): no line (it was counted at
  // the look; its length counts for the longest when it ends), but checked again at the second look as a listed one
  bool unlisted = false;
  // the race's racing state (SMD_GAME_RACE, also the title's attract race and replays) at the look, read from the
  // game's own state then (diag_game_scene_code: a state change's loading loop runs before the next picture): never a
  // loading pause
  bool racing = false;
  // the first look: the game was idle and the retraces came - a loading pause but for the racing state; the line
  // becomes a loading line after all when the race left its racing state by the next picture (write_look)
  bool racing_veto = false;
  // a full look counted against its kind's limit (taken back when the stall turns out a loading pause), and the time of
  // the last full look before it
  bool full_counted = false;
  int64_t last_full_before = 0;
  bool loading_counted = false;  // a loading look counted against the loading lines' limit (at at_ns)
  // the first look found a loading pause, but the retraces stopped by the second (this look replaces it): its numbers
  bool after_loading = false;
  double first_ms = 0, first_idle = 0, first_due = 0, since_due = 0;
  uint32_t first_retraces = 0, since_retraces = 0;
  long long faults = -1;
  double system_pct = -1;
  int64_t quiet_ns = 0;  // the longest time the catcher's own thread did not run during the stall (so far)
  bool missed = false;   // the stall was over before the catcher looked (seen at the next picture: no look taken)
  PictureCopy base;      // the last picture (its counters)
#ifdef _WIN32
  // the system's times at the stall's start (the watchdog's first look after the last picture) and at its end (a
  // loading line's system CPU over the whole pause)
  bool sys0_ok = false, sys1_ok = false;
  uint64_t sys_idle0 = 0, sys_total0 = 0, sys_idle1 = 0, sys_total1 = 0;
#endif
#ifdef _WIN32
  std::vector<ProcessTime> processes;  // (only with the names on; the vector's capacity is kept from look to look)
#endif
  // the stall's end (the next picture), when it came before the line was written; `end_unseen`: the stall ended, but
  // its next picture was no longer in the ring when the watchdog saw the newer ones (its own thread did not run for
  // more than 16 pictures): end_ns is then the newest picture's time (the stall ended before it)
  int64_t end_ns = 0;
  PictureCopy end;
  bool end_ok = false;
  bool end_unseen = false;
  // the time in deliberate waits (crash::deliberate_wait_ns) at the stall's end: its next picture's record (the newest
  // picture's, or the moment the end was seen, when that one was no longer in the ring); wait_in
  int64_t end_wait_ns = 0;
};

// A loading pause over the loading lines' limit (not listed): its length counts for the longest of the session
// (state.txt) when it ends.
struct UnlistedPause {
  bool pending = false;
  long frame = 0;
  int64_t picture_ns = 0;
  int64_t wait_ns = 0;  // the time in deliberate waits at the last picture (left out of its length)
  char scene[300] = {};
};

struct Watch {
  long seen = -2;         // the last picture's frame
  int64_t seen_ns = 0;    // its time (the game thread's clock at that present)
  int looks = 0;          // looks taken at the stall since that picture
  int max_looks = 0;      // looks this stall gets (set at its first look: two for a full look, else one)
  bool left_out = false;  // this stall gets no more looks (not a stall, skipped)
  PictureCopy base;       // the last picture's record
  bool base_ok = false;
  Look look[2];
  std::deque<int64_t> full_looks[2];  // when full looks were taken: [kElsewhere], [kRace]
  int64_t last_full[2] = {0, 0};
  std::deque<int64_t> loading_lines;  // when loading lines were listed
  int loading_unlisted = 0;
  UnlistedPause unlisted;
  ThreadRef game, main, holder;
  // the catcher's own thread: when its last poll ended, and the longest time it did not run (no poll) since the last
  // picture (it polls every 25 ms; much longer means it was not given a processor: the whole program or the PC stood
  // still, or the computer slept)
  int64_t poll_end_ns = 0;
  int64_t quiet_ns = 0;
  // the game's disc reads seen during the current stall (sample_reads): each one's thread, its start (the marker's own
  // time) and the last poll that saw it; cleared at each new picture (its capacity is kept: reserved at start)
  struct ReadSpan {
    uint64_t thread = 0;
    int64_t since = 0, seen = 0;
  };
  std::vector<ReadSpan> reads;
#ifdef _WIN32
  // the system's times at the first poll after the last picture (GetSystemTimes costs a few microseconds: not on the
  // game thread; the system's share of a stall is a percentage, the up to 25 ms after the picture hardly change it)
  bool system_ok = false;
  uint64_t idle = 0, total = 0;
  std::vector<ProcessTime> spare;  // the second list of the system's processes (reused: its capacity is kept)
#endif
};
Watch& g_watch = *new Watch;  // (never destroyed: g_tests)

// Counts the page faults of the catcher's own work `fn` (g_own_faults).
template <typename Fn>
void own_work(Fn&& fn) {
#ifdef _WIN32
  const uint64_t before = process_faults();
  fn();
  const uint64_t after = process_faults();
  if (after > before) g_own_faults.fetch_add(after - before, std::memory_order_relaxed);
#else
  fn();
#endif
}

bool has_marker(const fzgx::stall::SlotCopy& c, const char* what) {
  const int n = std::min(c.depth, fzgx::stall::kMaxDepth);
  for (int i = 0; i < n; i++) {
    if (c.what[i] == what) return true;
  }
  return false;
}

// The markers of the thread with this id; false when it has no slot (never used a marker) or no id is known.
bool marks_of(uint64_t id, fzgx::stall::SlotCopy& out) {
  if (id == 0) return false;
  for (const fzgx::stall::Slot& s : fzgx::stall::g_slots) {
    if (!s.used.load(std::memory_order_acquire) || s.thread_id.load(std::memory_order_acquire) != id) continue;
    return fzgx::stall::read_slot(s, out);
  }
  return false;
}

// Whether the innermost marker is one of the game's disc reads: "disc file read (open, seek, read)" (port/dvd/dvd.cpp)
// or "music stream read (ADX)" (port/cri/adxt.cpp), compared by their text (the literals are defined there). Such a
// read blocks the game context that makes it - the port reads the host file at once, where the console's disc drive
// worked beside the display's retraces - so neither the scheduler's idle loop nor the retrace service runs meanwhile,
// and after it the retrace service runs at most 4 of the retraces missed (port/vi/vi.cpp). The game loads that way:
// its loading pauses read the disc a chunk per retrace, and a cold file cache or a slow drive makes a read long.
bool in_disc_read(const fzgx::stall::SlotCopy& c, int64_t* since = nullptr) {
  if (c.depth <= 0 || c.depth > fzgx::stall::kMaxDepth) return false;  // (deeper than kept: the innermost not known)
  const char* what = c.what[c.depth - 1];
  if (!what || (std::strncmp(what, "disc file read", 14) != 0 && std::strncmp(what, "music stream read", 17) != 0))
    return false;
  if (since) *since = c.since_ns[c.depth - 1];
  return true;
}

// At each poll without a new picture: the game's disc read in progress, if any - in the game thread (the one that
// presented the last picture) or the baton's holder (the game context that runs game code; one at a time, so their
// reads never overlap) - added to the stall's list, or the one seen before extended to now. A read is known from its
// start (its marker's time) to the last poll that saw it: up to a poll interval (25 ms) of its end, and reads shorter
// than that between two polls, are not counted - the time is a lower limit. No allocation (the list's capacity is
// reserved at start), a few atomic loads.
void sample_reads(int64_t now) {
  Watch& w = g_watch;
  if (!w.base_ok) return;
  const uint64_t holder = fzgx::stall::g_baton_thread.load(std::memory_order_acquire);
  const uint64_t threads[2] = {w.base.thread, holder != w.base.thread ? holder : 0};
  for (const uint64_t t : threads) {
    fzgx::stall::SlotCopy c;
    int64_t since = 0;
    if (t == 0 || !marks_of(t, c) || !in_disc_read(c, &since)) continue;
    bool known = false;
    for (auto it = w.reads.rbegin(); it != w.reads.rend(); ++it) {
      if (it->thread == t && it->since == since) {
        it->seen = std::max(it->seen, now);
        known = true;
        break;
      }
    }
    if (!known && w.reads.size() < kMaxReadSpans) w.reads.push_back(Watch::ReadSpan{t, since, now});
  }
}

// The time of the stall's disc reads (sample_reads) inside [from, to] (overlaps counted once).
int64_t read_ns_in(int64_t from, int64_t to) {
  std::vector<Watch::ReadSpan>& reads = g_watch.reads;
  if (reads.empty() || to <= from) return 0;
  std::sort(reads.begin(), reads.end(),
            [](const Watch::ReadSpan& a, const Watch::ReadSpan& b) { return a.since < b.since; });
  int64_t total = 0, covered = from;  // (the time up to `covered` is counted)
  for (const Watch::ReadSpan& r : reads) {
    const int64_t a = std::max(r.since, covered), b = std::min(r.seen, to);
    if (b > a) {
      total += b - a;
      covered = b;
    }
  }
  return total;
}

// "in disc file read (open, seek, read) for 288 ms, within music stream read (ADX)" or "" (no marker). (Markers are
// around calls that can block; the CPU time of the line says whether the thread waited or worked meanwhile.)
std::string blocked_text(const fzgx::stall::SlotCopy& c, int64_t at_ns) {
  const int n = std::min(c.depth, fzgx::stall::kMaxDepth);
  if (n <= 0) return "";
  const int inner = n - 1;
  std::string s = format("in %s for %.0f ms", c.what[inner], static_cast<double>(at_ns - c.since_ns[inner]) / kMs);
  for (int i = inner - 1; i >= 0; i--) s += std::string(i == inner - 1 ? ", within " : " within ") + c.what[i];
  return s;
}

std::string thread_name(uint64_t id, const char* label) {
  return label ? std::string(label) : format("thread %llu", static_cast<unsigned long long>(id));
}

// "; its CPU time 4 ms of 312 (it waits)": the game thread's CPU time (precise: thread_cycles) against the time; under
// half of it: it waits (blocked, or not given a processor), else it computes. "" when not measured.
std::string cpu_text(double cpu_ms, double of_ms) {
  if (cpu_ms < 0 || of_ms <= 0) return "";
  return format("; its CPU time %.0f ms of %.0f (%s)", cpu_ms, of_ms,
                cpu_ms >= 0.5 * of_ms ? "it computes" : "it waits");
}

// The game thread's CPU time from the picture `b` to now (ms, at most `limit_ms`; -1: not measured).
double cpu_since(void* game_handle, const PictureCopy& b, bool base_ok, double limit_ms) {
  uint64_t cycles = 0;
  if (!base_ok || !b.cpu_ok || !game_handle || !thread_cycles(game_handle, &cycles) || cycles < b.cpu) return -1;
  const double ms = cycles_to_ms(cycles - b.cpu);
  return ms < 0 ? -1 : std::min(ms, limit_ms);
}

bool is_racing(int race_kind) { return race_kind == 2 || race_kind == 3; }

// At least half of the display retraces due came (`due`: the time / the retrace period; -1 not known).
bool came(uint32_t retraces, double due) { return due >= 0 && retraces >= kLoadingRetraceShare * due; }

// The loading rule's "the game waited for the display" over `span_ns` from a picture on - idle at least half of the
// time and at least half of the retraces due came - with the game's disc reads in it (`read_ns`, sample_reads) left out
// of the time: during a read neither the idle time nor the retraces can grow, and the read is part of the game's own
// loading. The later checks use it (the second look, the stall's end); the first look takes the time as it is (a stall
// that starts with a long read gets a look that names it). `came_out`: whether the retraces came (the idle share left
// aside). Under one retrace period outside the reads there is nothing to judge by: the callers' first look found the
// game waiting, so it still counts as waiting.
bool waited_outside_reads(int64_t span_ns, uint64_t idle_ns, uint32_t retraces, int64_t read_ns,
                          bool* came_out = nullptr) {
  const double outside = static_cast<double>(span_ns - std::clamp<int64_t>(read_ns, 0, std::max<int64_t>(span_ns, 0)));
  const bool too_short = outside < kRetraceNs;
  const bool c = too_short || came(retraces, outside / kRetraceNs);
  if (came_out) *came_out = c;
  return c && (too_short || static_cast<double>(idle_ns) / outside >= kLoadingIdleShare);
}

// The scene of a line: the picture's before the stall, and what changed by `after` (a scene code: the game's state at
// the look, or the next picture's), as "MD_GAME / SMD_GAME_TOP, race state SMD_GAME_RACE, then race state
// SMD_GAME_RACE_RESULT" (diag_game_scene_code_change).
void scene_text(char* out, size_t size, const PictureCopy& before, bool before_ok, uint64_t after) {
  char a[200] = "?", change[200] = "";
  if (before_ok) {
    diag_game_scene_code_text(before.scene, a, sizeof a);
    diag_game_scene_code_change(before.scene, after, change, sizeof change);
  } else {
    diag_game_scene_code_text(after, a, sizeof a);
  }
  if (change[0]) {
    std::snprintf(out, size, "%s, then %s", a, change);
  } else {
    std::snprintf(out, size, "%s", a);
  }
}

// A loading pause's length for state.txt's longest.
void note_longest(double ms, long frame, const char* scene) {
  std::lock_guard<std::mutex> lk(g_recent_mu);
  if (ms > g_loading_longest_ms) {
    g_loading_longest_ms = ms;
    std::snprintf(g_loading_longest_where, sizeof g_loading_longest_where, "after frame %ld, scene %s", frame, scene);
  }
}

// Deliberate waits (crash.h deliberate_wait_ns: the in-game menu, the window not in front with Pause, a native message
// box - the game was paused on purpose) inside a stall are not the game's time: the lines leave their time out (the
// length, the idle share, the display retraces due, the CPU time) and say how much. The time between two pictures'
// records:
int64_t game_wait(const PictureCopy& a, const PictureCopy& b) { return std::max<int64_t>(0, b.wait_ns - a.wait_ns); }
// ... from a look's last picture to its stall's end, or to `now` while it goes on (at most the stall's time).
int64_t wait_in(const Look& l, int64_t now) {
  const int64_t to = l.end_ns != 0 ? l.end_wait_ns : crash::deliberate_wait_ns();
  const int64_t span = (l.end_ns != 0 ? l.end_ns : now) - l.picture_ns;
  return std::clamp<int64_t>(to - l.base.wait_ns, 0, std::max<int64_t>(span, 0));
}
// ... and the game thread's CPU time inside them (ms; the waits that have ended: crash::deliberate_wait_cycles).
double wait_cpu_ms(const Look& l) {
  const uint64_t to =
      l.end_ok && l.end.thread == l.thread ? l.end.wait_cycles : crash::deliberate_wait_cycles(l.thread);
  return to > l.base.wait_cycles ? std::max(0.0, cycles_to_ms(to - l.base.wait_cycles)) : 0;
}
// " | and 3407 ms of a deliberate wait left out (...)": a loading line's (write_loading); "" under 1 ms.
std::string wait_left_out_text(int64_t wait_ns) {
  if (wait_ns < kMs) return "";
  return format(
      " | and %.0f ms of a deliberate wait left out (the in-game menu, the window not in front with Pause, or a "
      "message box: the game was paused)",
      static_cast<double>(wait_ns) / kMs);
}
// "3407 ms of them a deliberate wait: ...": in a full or short line, about the time until the next picture (look_text:
// its look was taken before the wait began); "" under 1 ms.
std::string wait_of_them_text(int64_t wait_ns) {
  if (wait_ns < kMs) return "";
  return format(
      "%.0f ms of them a deliberate wait: the in-game menu, the window not in front with Pause, or a message box",
      static_cast<double>(wait_ns) / kMs);
}

// A loading pause over the loading lines' limit, counted: the next loading line and state.txt say so (give_back takes
// it back from an unlisted look whose pause turned into a freeze).
void count_unlisted_pause() {
  g_watch.loading_unlisted++;
  std::lock_guard<std::mutex> lk(g_recent_mu);
  g_loading_pauses++;
}

// A loading pause over the loading lines' limit: counted (count_unlisted_pause), and its length kept for the longest
// (`len_ms`, the deliberate waits left out; -1: it has not ended yet - then when it ends, at the next picture: poll;
// `wait_ns`: the time in deliberate waits at its last picture).
void count_unlisted(long frame, int64_t picture_ns, int64_t wait_ns, const char* scene, double len_ms) {
  Watch& w = g_watch;
  count_unlisted_pause();
  if (len_ms >= 0) {
    note_longest(len_ms, frame, scene);
  } else {
    w.unlisted.pending = true;
    w.unlisted.frame = frame;
    w.unlisted.picture_ns = picture_ns;
    w.unlisted.wait_ns = wait_ns;
    std::snprintf(w.unlisted.scene, sizeof w.unlisted.scene, "%s", scene);
  }
}

// Whether a loading line may be listed now (at most g_loading_per_minute a minute); counted at `now` when it may.
bool list_loading(int64_t now) {
  std::deque<int64_t>& times = g_watch.loading_lines;
  while (!times.empty() && now - times.front() > kMinute) times.pop_front();
  if (static_cast<int>(times.size()) >= g_loading_per_minute) return false;
  times.push_back(now);
  return true;
}

void erase_time(std::deque<int64_t>& times, int64_t at) {
  for (auto it = times.end(); it != times.begin();) {
    --it;
    if (*it == at) {
      times.erase(it);
      return;
    }
  }
}

// Takes a first look's counts back from the limits (its stall turned out another kind than the look said).
void give_back(Look& l) {
  Watch& w = g_watch;
  if (l.full_counted) {
    erase_time(w.full_looks[l.kind], l.at_ns);
    if (w.last_full[l.kind] == l.at_ns) w.last_full[l.kind] = l.last_full_before;
    l.full_counted = false;
  }
  if (l.loading_counted) {
    erase_time(w.loading_lines, l.at_ns);
    w.loading_unlisted += l.loading_unlisted;  // (the next loading line says them)
    l.loading_unlisted = 0;
    l.loading_counted = false;
  }
  if (l.unlisted) {  // (a loading pause over the limit, counted at its look: count_unlisted_pause)
    if (w.loading_unlisted > 0) w.loading_unlisted--;
    std::lock_guard<std::mutex> lk(g_recent_mu);
    if (g_loading_pauses > 0) g_loading_pauses--;
    l.unlisted = false;
  }
}

// A full or short look's stall that turned out one of the game's loading pauses (the race left its racing state during
// it, and the game only waited for the display): its line becomes a loading line, its full look is taken back from the
// limit. False when the loading lines' limit leaves it out (counted; `len_ms` as count_unlisted's).
bool make_loading(Look& f, int64_t now, double len_ms) {
  give_back(f);
  f.kind = kLoading;
  f.full = false;
  if (!list_loading(now)) {
    f.pending = false;
    count_unlisted(f.frame, f.picture_ns, f.base.wait_ns, f.scene, len_ms);
    return false;
  }
  f.loading_unlisted = g_watch.loading_unlisted;
  g_watch.loading_unlisted = 0;
  return true;
}

#ifdef _WIN32
// (development, FZGX_TEST_STALL ":suspend-in-loading" / ":slow-read-in-loading") A helper thread holds a thread of the
// game still for `ms` during the current stall; it gives up when the stall ends first (a new picture) or after 5 s.
// `in_read` false: the game thread `game`, outside a disc read - a freeze while the game waits for the display (inside
// a read it would be a slow read, which the later checks count as part of the loading); true: the thread that makes
// the game's next disc read (the game thread or the baton's holder: in_disc_read), inside that read - a slow disc (a
// cold file cache, a drive that spins up). The thread is suspended first and its markers read after (a slot is
// readable only while its thread does not write it: one suspended in the middle of a write is let go and tried again).
void test_hold(uint64_t game, int ms, bool in_read) {
  const long frame = g_frame.load();
  std::thread([game, ms, in_read, frame] {
    const int64_t give_up = now_ns() + 5000 * kMs;
    while (g_frame.load() == frame && now_ns() < give_up) {
      uint64_t id = game;
      if (in_read) {  // (watched without a pause: a read from the system's file cache lasts some microseconds)
        id = 0;
        const uint64_t holder = fzgx::stall::g_baton_thread.load(std::memory_order_acquire);
        for (const uint64_t t : {game, holder}) {
          fzgx::stall::SlotCopy c;
          if (t != 0 && marks_of(t, c) && in_disc_read(c)) {
            id = t;
            break;
          }
        }
        if (id == 0) {
          std::this_thread::yield();
          continue;
        }
      }
      void* h = open_thread(id, 0);
      if (!h) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        continue;
      }
      SuspendThread(static_cast<HANDLE>(h));
      fzgx::stall::SlotCopy c;
      const bool readable = marks_of(id, c);
      if (readable && in_disc_read(c) == in_read) {
        std::this_thread::sleep_for(std::chrono::milliseconds(ms));
        ResumeThread(static_cast<HANDLE>(h));
        close_thread(h);
        if (!g_stopping.load()) {
          std::printf("stall test: %s (thread %llu) was held still for %d ms\n",
                      in_read ? "the game's disc read" : "the game thread", static_cast<unsigned long long>(id), ms);
          std::fflush(stdout);
        }
        return;
      }
      ResumeThread(static_cast<HANDLE>(h));
      close_thread(h);
      if (!in_read) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    if (!g_stopping.load()) {
      std::printf("stall test: %s was not held (the stall ended first)\n",
                  in_read ? "the game's disc read" : "the game thread");
      std::fflush(stdout);
    }
  }).detach();
}
#endif

void take_look(int which, int64_t now) {
  Watch& w = g_watch;
  if (crash::report_in_progress()) {  // a crash or hang report: it says everything
    w.left_out = true;
    return;
  }
  const uint64_t seen = look_time();  // (before any thread id is read: open_thread)
  const uint64_t game = w.base.thread;
  const uint64_t main = crash::main_thread_id();
  // a deliberate wait: a native message box, the in-game menu, the system's modal loop (the window dragged or resized)
#ifdef _WIN32
  const bool modal = in_modal_loop(game) || in_modal_loop(main);
#else
  const bool modal = false;
#endif
  fzgx::stall::SlotCopy marks;
  const bool has_marks = marks_of(game, marks);
  // ... or one that has ended since the last picture (a pause shorter than the first look: the window back in front
  // after about 0.15 s; the game's next picture then comes a frame later)
  const bool wait_ended = w.base_ok && crash::deliberate_waits_ended() != w.base.waits_ended;
  if (modal || crash::deliberate_wait() || wait_ended ||
      (has_marks && has_marker(marks, fzgx::stall::kInGameMenu))) {
    w.left_out = true;
    return;
  }
  // the race now, from the game's own state: a state change's loading loop runs before the next picture (game.c sets
  // the new race state - the result, the machine settings - and _prolog.c the new mode before the new one's init
  // loads), so the racing state of the last picture says nothing about the pause after it
  const uint64_t live = diag_game_scene_code();
  const int race_kind = diag_game_scene_code_kind(live);
  const bool racing = is_racing(race_kind);  // (3: the title's attract race, a replay)
  char scene[300];
  scene_text(scene, sizeof scene, w.base, w.base_ok, live);
  const double late_ms = static_cast<double>(now - w.seen_ns) / kMs;
  // how idle the game was since its last picture (no game context could run: the scheduler's idle loop) and how many
  // of the display's retraces came meanwhile (the retrace service runs in that loop)
  double idle_share = -1, retraces_due = -1;
  uint32_t retraces = 0;
  uint64_t idle_since = 0;  // the idle time since the last picture
  bool idle_known = false;
  if (w.base_ok && now > w.base.ns) {
    const uint64_t idle_now = port::idle_ns();
    if (idle_now >= w.base.idle) {
      idle_since = idle_now - w.base.idle;
      idle_known = true;
      idle_share = static_cast<double>(idle_since) / static_cast<double>(now - w.base.ns);
    }
    retraces = port::vi::retrace_count() - w.base.retraces;
    retraces_due = static_cast<double>(now - w.base.ns) / kRetraceNs;
  }
  const bool idle = idle_share >= kLoadingIdleShare;
  const bool retraces_came = came(retraces, retraces_due);
  // the second look: the stall may have changed its nature since the first
  bool after_loading = false;
  int recent_came = -1;
  double first_ms = 0, first_idle = 0, first_due = 0, since_due = -1, since_read_ms = 0;
  uint32_t first_retraces = 0, since_retraces = 0;
  bool waited = false, came_outside_reads = false;
  if (which == 2) {
    Look& f = w.look[0];
    const bool same = f.pending && f.which == 1 && f.frame == w.seen;
    if (same) {
      // the retraces since the first look, the game's disc reads meanwhile left out of those due (sample_reads: a
      // loading pause reads the disc, and no retrace runs during a read; a freeze anywhere else still stops them)
      since_retraces = retraces >= f.retraces ? retraces - f.retraces : 0;
      const int64_t read = read_ns_in(f.at_ns, now);
      since_read_ms = static_cast<double>(read) / kMs;
      since_due = static_cast<double>(now - f.at_ns - read) / kRetraceNs;
      if (since_due >= 1) recent_came = came(since_retraces, since_due) ? 1 : 0;
    }
    // the game waited for the display since its last picture, the disc reads left out (the later checks' rule)
    if (w.base_ok && idle_known) {
      waited =
          waited_outside_reads(now - w.base.ns, idle_since, retraces, read_ns_in(w.base.ns, now), &came_outside_reads);
    }
    if (same && f.kind == kLoading) {
      // a loading pause at the first look: still one while the retraces keep coming (no second look); when they
      // stopped, it turned into a freeze - a look as at a first one replaces it and says so
      if (recent_came != 0) {
        w.looks = 2;
        return;
      }
      after_loading = true;
      first_ms = static_cast<double>(f.at_ns - f.picture_ns) / kMs;
      first_idle = f.idle_share;
      first_retraces = f.retraces;
      first_due = f.retraces_due;
      give_back(f);
      f.pending = false;
      which = 1;
    } else if (same && f.racing_veto && !racing && waited && recent_came != 0) {
      // the race left its racing state since the first look, and the game only waited for the display: one of its
      // loading pauses after all (the first look taken back from the limit; no second look)
      std::snprintf(f.scene, sizeof f.scene, "%s", scene);
      make_loading(f, now, -1);
      w.looks = 2;
      return;
    }
  }
  Look& l = w.look[which - 1];
  if (which == 1) {
    // the game's own pause: it waited for the display's retrace without drawing, as in its loading loops - idle most
    // of the time since its last picture, and the retraces it waited for kept coming (about one per 16.7 ms). Idle
    // alone is not enough: the idle time counts whole sleeps of the idle loop, so when the whole program or the PC
    // stands still while the game waits there (a driver, the system, another program; at a wake-up), the freeze
    // counts as idle too - but then no retrace comes (the retrace service runs in that same loop). Never while a race
    // is in its racing state: the game does not load there.
    const int kind = !after_loading && idle && retraces_came && !racing ? kLoading
                     : race_kind == 2                                   ? kRace
                                                                        : kElsewhere;
    const char* reason = nullptr;
    if (kind != kLoading && has_marks && has_marker(marks, fzgx::stall::kProblemReport)) {
      reason = "a problem report reads the picture and the buffers";
    } else if (kind != kLoading && crash::debugger_present()) {
      reason = "a debugger is attached";
    }
    if (reason) {
      write_line(format("stall: %.0f ms without a game picture (after frame %ld, scene %s) while %s: not examined",
                        late_ms, w.seen, scene, reason));
      w.left_out = true;
      return;
    }
    int loading_unlisted = 0;
    bool full = false, unlisted = false;
    int full_looks = 0;
    int64_t last_full_before = 0;
    if (kind == kLoading) {
      if (list_loading(now)) {
        loading_unlisted = w.loading_unlisted;
        w.loading_unlisted = 0;
      } else {
        // over the loading lines' limit: no line, counted now (the next loading line and state.txt say so), but still
        // checked again at the second look as a listed one - when its retraces stop, a look replaces it
        unlisted = true;
        count_unlisted_pause();
      }
    } else {
      std::deque<int64_t>& times = w.full_looks[kind];
      while (!times.empty() && now - times.front() > kMinute) times.pop_front();
      full_looks = static_cast<int>(times.size());
      full = full_looks < g_stalls_per_minute || now - w.last_full[kind] >= kFullEveryNs;
      if (full) {
        times.push_back(now);
        last_full_before = w.last_full[kind];
        w.last_full[kind] = now;
      }
    }
#ifdef _WIN32
    std::vector<ProcessTime> keep = std::move(l.processes);  // (its capacity: no new allocation at each look)
    keep.clear();
#endif
    l = Look{};
#ifdef _WIN32
    l.processes = std::move(keep);
#endif
    l.kind = kind;
    l.full = full;
    l.full_looks = full_looks;
    l.loading_unlisted = loading_unlisted;
    l.full_counted = full;
    l.last_full_before = last_full_before;
    l.loading_counted = kind == kLoading && !unlisted;
    l.unlisted = unlisted;
    l.racing_veto = !after_loading && idle && retraces_came && racing;
    l.after_loading = after_loading;
    l.first_ms = first_ms;
    l.first_idle = first_idle;
    l.first_retraces = first_retraces;
    l.first_due = first_due;
    l.since_retraces = since_retraces;
    l.since_due = since_due;
    l.since_read_ms = since_read_ms;
    // a full look gets a second look; a loading pause a second check of its retraces (above); a look that replaced
    // a loading pause at the second look's time nothing more
    w.max_looks = after_loading ? 1 : full || kind == kLoading ? g_looks : 1;
  } else {
    // the second look of a full look's stall
#ifdef _WIN32
    std::vector<ProcessTime> keep = std::move(l.processes);
    keep.clear();
#endif
    const int kind = w.look[0].kind;
    l = Look{};
#ifdef _WIN32
    l.processes = std::move(keep);
#endif
    l.kind = kind;
    l.full = true;
    l.recent_came = recent_came;
    l.since_read_ms = since_read_ms;
    l.came_outside_reads = came_outside_reads;
  }
  l.pending = true;
  l.which = which;
  l.frame = w.seen;
  l.picture_ns = w.seen_ns;
  l.at_ns = now;
  l.idle_share = idle_share;
  l.retraces = retraces;
  l.retraces_due = retraces_due;
  l.retraces_came = retraces_came;
  l.racing = racing;
  l.quiet_ns = w.quiet_ns;
#ifdef _WIN32
  l.sys0_ok = w.system_ok;
  l.sys_idle0 = w.idle;
  l.sys_total0 = w.total;
#endif
  std::snprintf(l.scene, sizeof l.scene, "%s", scene);
  l.minimized = crash::window_minimized();
  l.report_writing = diag::report::busy();
  l.thread = game;
  l.is_main = game == main;
  l.marks = marks;
  l.has_marks = has_marks;
  l.base = w.base;
  if (!w.base_ok) {  // (its deliberate waits from now on: none runs now, the look would be left out)
    l.base.wait_ns = crash::deliberate_wait_ns();
    l.base.wait_cycles = crash::deliberate_wait_cycles(game);
  }
  void* game_handle = thread_handle(w.game, game, seen);
  if (l.full) {
    l.baton_wait = has_marks && has_marker(marks, fzgx::stall::kBatonWait);
    if (l.baton_wait) {
      l.holder = fzgx::stall::g_baton_thread.load(std::memory_order_acquire);
      l.holder_priority = fzgx::stall::g_baton_priority.load(std::memory_order_relaxed);
    }
    own_work([&] {
      if (game_handle) l.nframes = capture_stack(game_handle, l.frames, kMaxFrames, &l.capture);
      if (!l.is_main) {
        l.has_main_marks = marks_of(main, l.main_marks);
        if (void* h = thread_handle(w.main, main, seen)) l.main_nframes = capture_stack(h, l.main_frames, 16);
      }
      // the thread the game thread waits for (the baton's holder)
      if (l.holder != 0 && l.holder != game) {
        l.has_holder_marks = marks_of(l.holder, l.holder_marks);
        if (void* h = thread_handle(w.holder, l.holder, seen)) l.holder_nframes = capture_stack(h, l.holder_frames, 16);
      }
    });
    // the holder again: it may have given the baton up (or ended) meanwhile
    if (l.baton_wait) l.holder_after = fzgx::stall::g_baton_thread.load(std::memory_order_acquire);
  }
  l.cpu_ms = cpu_since(game_handle, w.base, w.base_ok, late_ms);
#ifdef _WIN32
  bool faults_ok = false;
  const uint64_t faults = process_faults(&faults_ok);
  const uint64_t own = g_own_faults.load(std::memory_order_relaxed);
  const PictureCopy& b = w.base;
  if (w.base_ok && faults_ok && b.faults_ok && faults >= b.faults && own >= b.own_faults) {
    const uint64_t mine = own - b.own_faults;
    l.faults = faults - b.faults >= mine ? static_cast<long long>(faults - b.faults - mine) : 0;
  }
  uint64_t idle_sys = 0, total = 0;
  if (w.system_ok && system_times(idle_sys, total) && total > w.total && idle_sys >= w.idle)
    l.system_pct = 100.0 * (1.0 - static_cast<double>(idle_sys - w.idle) / static_cast<double>(total - w.total));
  if (l.full && g_name_programs.load(std::memory_order_relaxed)) own_work([&] { snapshot_processes(l.processes); });
#endif
  l.measure_ns = now_ns();
  // other threads inside a marker since before the last picture: the longest first
  if (l.full) {
    for (const fzgx::stall::Slot& s : fzgx::stall::g_slots) {
      if (!s.used.load(std::memory_order_acquire)) continue;
      fzgx::stall::SlotCopy c;
      if (!fzgx::stall::read_slot(s, c) || c.depth <= 0 || c.thread_id == game) continue;
      if (!l.is_main && c.thread_id == main) continue;
      if (l.holder != 0 && c.thread_id == l.holder) continue;  // (named with the baton)
      const int inner = std::min(c.depth, fzgx::stall::kMaxDepth) - 1;
      if (c.since_ns[inner] > w.seen_ns) continue;
      OtherThread o{c.thread_id, c.label, c.what[inner], c.since_ns[inner]};
      if (l.nothers < 3) {
        l.others[l.nothers++] = o;
      } else if (o.since_ns < l.others[2].since_ns) {
        l.others[2] = o;
      }
      std::sort(l.others, l.others + l.nothers,
                [](const OtherThread& x, const OtherThread& y) { return x.since_ns < y.since_ns; });
    }
  }
  w.looks = which;
#ifdef _WIN32
  // (development, FZGX_TEST_STALL ":suspend-in-loading": a loading pause that turns into a freeze - the game thread is
  // held still by a helper thread from this first look on, outside a disc read, so its waits for the display end and
  // no retrace comes, as when the whole program or the PC stands still in the middle of a loading pause;
  // ":slow-read-in-loading": the game's next disc read in this loading pause is held still instead, as a slow disc -
  // still the game's own loading)
  if (which == 1 && l.kind == kLoading) {
    if (const int ms = g_test_suspend_in_loading_ms.exchange(0); ms > 0) {
      std::printf("stall test: the game thread is suspended for %d ms from the first look at a loading pause\n", ms);
      std::fflush(stdout);
      test_hold(game, ms, false);
    }
    if (const int ms = g_test_slow_read_in_loading_ms.exchange(0); ms > 0) {
      std::printf(
          "stall test: the game's next disc read is held for %d ms from the first look at a loading pause (a slow "
          "disc)\n",
          ms);
      std::fflush(stdout);
      test_hold(game, ms, true);
    }
  }
#endif
  // (development, FZGX_TEST_STALL ":menu-in-loading": the player opens the in-game menu during a loading pause - the
  // game waits in the menu from its next event pump on, a deliberate wait that the loading line leaves out)
  if (which == 1 && l.kind == kLoading && g_test_menu_in_loading.exchange(false)) {
    void (*open_menu)() = g_test_menu_opener.load();
    std::printf("stall test: the in-game menu is asked to open at the first look at a loading pause%s\n",
                open_menu ? "" : " (no menu in this run)");
    std::fflush(stdout);
    if (open_menu) open_menu();
  }
}

// " | pipelines meanwhile: 1 made on the game thread (188.0 ms), 1 waited for (made by the worker thread: 12.3 ms)"
// or "" (none).
std::string pipelines_text(const PictureCopy& a, const PictureCopy& b) {
  std::string parts;
  if (b.pipelines > a.pipelines) {
    parts +=
        format("%llu made on the game thread (%.1f ms)", static_cast<unsigned long long>(b.pipelines - a.pipelines),
               static_cast<double>(b.pipeline_ns - a.pipeline_ns) / kMs);
  }
  if (b.pipeline_waits > a.pipeline_waits) {
    parts += format("%s%llu waited for (made by the worker thread: %.1f ms)", parts.empty() ? "" : ", ",
                    static_cast<unsigned long long>(b.pipeline_waits - a.pipeline_waits),
                    static_cast<double>(b.pipeline_wait_ns - a.pipeline_wait_ns) / kMs);
  }
  return parts.empty() ? "" : " | pipelines meanwhile: " + parts;
}

// The program's page faults from the picture `a` to a count `faults_b` (`own_b`: g_own_faults then), without those of
// the catcher's own work; -1: not known.
long long faults_between(const PictureCopy& a, bool ok_b, uint64_t faults_b, uint64_t own_b) {
  if (!a.faults_ok || !ok_b || faults_b < a.faults || own_b < a.own_faults) return -1;
  const uint64_t mine = own_b - a.own_faults;
  return faults_b - a.faults >= mine ? static_cast<long long>(faults_b - a.faults - mine) : 0;
}

#ifdef _WIN32
// The whole machine's CPU load (%) between two readings of the system's times; -1: not known.
double system_pct_between(bool ok0, uint64_t idle0, uint64_t total0, bool ok1, uint64_t idle1, uint64_t total1) {
  if (!ok0 || !ok1 || total1 <= total0 || idle1 < idle0) return -1;
  return 100.0 * (1.0 - static_cast<double>(idle1 - idle0) / static_cast<double>(total1 - total0));
}
#endif

/// " | idle 95 % of it, 0 of about 9 display retraces came (not a loading pause: the retraces stopped)": why a stall in
// which the game was idle most of the time is not one of its loading pauses (stall.h); "" when it was not that idle.
// A look that replaced a loading pause (the retraces stopped after the first look) says that instead.
std::string not_loading_text(const Look& l) {
  if (l.after_loading) {
    // (the retraces due since the first look leave the game's disc reads out: said when there were some)
    const std::string reads =
        l.since_read_ms >= 1 ? format(", outside %.0f ms of the game's disc reads", l.since_read_ms) : "";
    return format(
        " | idle %.0f %% of it, %u of about %.0f display retraces came (a loading pause at the first look after %.0f "
        "ms: idle %.0f %%, %u of about %.0f retraces; then the retraces stopped: %u of about %.0f since%s)",
        100.0 * std::min(1.0, std::max(0.0, l.idle_share)), l.retraces, std::max(0.0, l.retraces_due), l.first_ms,
        100.0 * std::min(1.0, std::max(0.0, l.first_idle)), l.first_retraces, std::max(0.0, l.first_due),
        l.since_retraces, std::max(0.0, l.since_due), reads.c_str());
  }
  if (l.idle_share < kLoadingIdleShare || l.retraces_due < 0) return "";
  const char* why = nullptr;
  if (!l.retraces_came) {
    // (a second look whose retraces came again since the first: they stopped for a while)
    const bool again = l.recent_came == 1;
    why = l.racing ? (again ? "a race ran and the retraces stopped for a while" : "a race ran and the retraces stopped")
                   : (again ? "the retraces stopped for a while" : "the retraces stopped");
  } else {
    // (a second look of a stall whose retraces had stopped at the first look and came again since)
    why = l.racing ? "a race ran" : "the retraces had stopped at the first look";
  }
  return format(" | idle %.0f %% of it, %u of about %.0f display retraces came (not a loading pause: %s)",
                100.0 * std::min(1.0, l.idle_share), l.retraces, l.retraces_due, why);
}

// " | the catcher's own thread did not run for 380 ms of it (...)": the watchdog thread polls every 25 ms; a much
// longer time without a poll means it was not given a processor either. "" under kQuietNs.
std::string quiet_text(int64_t quiet_ns) {
  if (quiet_ns < kQuietNs) return "";
  return format(
      " | the catcher's own thread did not run for %.0f ms of it (it got no processor: the whole program or the PC "
      "stood still, or other work kept every processor busy)",
      static_cast<double>(quiet_ns) / kMs);
}

// The game's own loading pause, one compact line when it ended: its length, the scene, how idle the game was, how many
// of the display's retraces came, its CPU time, the program's page faults and the system's CPU load over the whole
// pause (from the pictures' records and the system's times at its start and end), and the pauses left out before it.
// A deliberate wait during it (the player opened the in-game menu in the pause: the game was paused) is left out of
// the length, the idle share, the retraces due and the CPU time, and the line says how long it was.
void write_loading(const Look& l, int64_t now, bool ending) {
  if (g_abandoned.load()) return;
  const bool ended = l.end_ns != 0;
  const int64_t until = ended ? l.end_ns : now;
  const int64_t wait = wait_in(l, now);
  const double len = static_cast<double>(until - l.picture_ns - wait) / kMs;
  if (l.unlisted) {  // (over the loading lines' limit: no line; counted at its look, its length for the longest)
    note_longest(len, l.frame, l.scene);
    return;
  }
  // the game's disc reads during the pause (sample_reads; a lower limit), and those inside the time of `due` below
  const int64_t reads = !ended          ? (l.frame == g_watch.seen ? read_ns_in(l.picture_ns, now) : 0)
                        : l.read_ns > 0 ? l.read_ns
                                        : 0;
  int64_t reads_in_due = 0;
  double idle = l.idle_share, cpu = -1, due = l.retraces_due, system = -1;
  uint32_t retraces = l.retraces;
  long long faults = l.faults;
  if (ended && l.end_ok && l.base.ns + wait < l.end.ns) {
    reads_in_due = reads;
    const double span = static_cast<double>(l.end.ns - l.base.ns - wait);
    if (l.end.idle >= l.base.idle) idle = static_cast<double>(l.end.idle - l.base.idle) / span;
    if (l.end.cpu_ok && l.base.cpu_ok && l.end.cpu >= l.base.cpu)
      cpu = std::max(0.0, cycles_to_ms(l.end.cpu - l.base.cpu) - wait_cpu_ms(l));
    retraces = l.end.retraces - l.base.retraces;
    due = span / kRetraceNs;
    faults = faults_between(l.base, l.end.faults_ok, l.end.faults, l.end.own_faults);
  } else if (!ended) {
    cpu = cpu_since(thread_handle(g_watch.game, l.thread, look_time()), l.base, true,
                    len + static_cast<double>(wait) / kMs);
    if (cpu >= 0) cpu = std::max(0.0, cpu - wait_cpu_ms(l));
    if (now > l.base.ns + wait) {
      reads_in_due = reads;
      const double span = static_cast<double>(now - l.base.ns - wait);
      const uint64_t idle_now = port::idle_ns();
      if (idle_now >= l.base.idle) idle = static_cast<double>(idle_now - l.base.idle) / span;
      retraces = port::vi::retrace_count() - l.base.retraces;
      due = span / kRetraceNs;
    }
#ifdef _WIN32
    bool ok = false;
    const uint64_t f = process_faults(&ok);
    faults = faults_between(l.base, ok, f, g_own_faults.load(std::memory_order_relaxed));
#endif
  }
#ifdef _WIN32
  if (ended) {
    system = system_pct_between(l.sys0_ok, l.sys_idle0, l.sys_total0, l.sys1_ok, l.sys_idle1, l.sys_total1);
  } else {
    uint64_t si = 0, st = 0;
    const bool ok = system_times(si, st);
    system = system_pct_between(l.sys0_ok, l.sys_idle0, l.sys_total0, ok, si, st);
  }
#endif
  if (cpu > len) cpu = len;
  // (`or less`: the next picture's time was not seen - the stall ended before the newest picture the watchdog saw)
  std::string s = format(
      "stall: %.0f ms%s without a game picture (after frame %ld, scene %s, loading): the game's own "
      "pause - it waited for the display without drawing (idle %.0f %% of it, %u of about %.0f display retraces",
      len,
      !ended         ? " or more"
      : l.end_unseen ? " or less"
                     : "",
      l.frame, l.scene, 100.0 * std::min(1.0, std::max(0.0, idle)), retraces, std::max(0.0, due));
  s += cpu_text(cpu, len) + ")";
  if (faults >= 0) s += format(" | page faults +%lld", faults);
  if (system >= 0) s += format(" | system CPU %.0f %%", system);
  if (reads >= kMs) {
    s += format(" | disc reads at least %.0f ms of it (no display retrace runs during a read)",
                static_cast<double>(reads) / kMs);
  }
  // (a pause that the second look still found loading, but whose retraces stopped later: something stood still too;
  // the time of the game's disc reads is left out of those due)
  const double due_outside = due - static_cast<double>(reads_in_due) / kRetraceNs;
  if (due_outside >= 1 && !came(retraces, due_outside)) {
    s += " | the retraces stopped during it (fewer than half of those due came: not only the game's own wait)";
  }
  s += quiet_text(l.quiet_ns);
  if (l.loading_unlisted > 0) {
    s += format(" | %d loading pause(s) before this one not listed (at most %d a minute)", l.loading_unlisted,
                g_loading_per_minute);
  }
  s += wait_left_out_text(wait);
  if (!ended) {
    s += ending ? " | the program ended before the next picture" : " | still no picture";
  }
  if (g_abandoned.load()) return;
  std::printf("%s\n", s.c_str());
  std::fflush(stdout);
  {
    std::lock_guard<std::mutex> lk(g_recent_mu);
    g_loading_pauses++;
  }
  note_longest(len, l.frame, l.scene);
}

// The line of a stall that was over before the catcher looked (seen at the next picture): its length, the game thread's
// CPU time, page faults and the system's load over it, why it was no loading pause, the catcher's own pause.
std::string missed_text(const Look& l) {
  const double len = static_cast<double>(l.end_ns - l.picture_ns) / kMs;
  std::string s = format(
      "stall: %.0f ms without a game picture (after frame %ld, scene %s%s): over before the catcher "
      "looked (the next picture came first)",
      len, l.frame, l.scene, l.kind == kRace ? ", in a race" : "");
  s += cpu_text(l.cpu_ms, len);
  if (l.faults >= 0) s += format(" | page faults +%lld", l.faults);
  if (l.system_pct >= 0) s += format(" | system CPU %.0f %%", l.system_pct);
  s += not_loading_text(l) + quiet_text(l.quiet_ns);
  if (l.end_ok) s += pipelines_text(l.base, l.end);
  return s;
}

// A full look's or a short line's text. `names`: the other programs (their list `others`, and other programs' modules
// on the stacks) named. `plain`: the stacks as module+offset only (stack_text_plain: the program ends and no stack was
// named before in this session).
std::string look_text(const Look& l, int64_t now, bool ending, bool names, const std::string& others, bool plain) {
  if (l.missed) return missed_text(l);
  const double late = static_cast<double>(l.at_ns - l.picture_ns) / kMs;
  std::string s = format("stall: %.0f ms without a game picture%s (after frame %ld, scene %s%s)%s%s: ", late,
                         l.which == 2 ? ", second look" : "", l.frame, l.scene, l.kind == kRace ? ", in a race" : "",
                         l.minimized ? " (the window is minimized)" : "",
                         l.report_writing ? " (a problem report is being written)" : "");
  s += l.is_main ? "the game thread is " : "the game thread (it presented the last picture; not the main thread) is ";
  const std::string blocked = l.has_marks ? blocked_text(l.marks, l.at_ns) : "";
  s += blocked.empty() ? "in no marked call" : blocked;
  s += cpu_text(l.cpu_ms, late);
  if (l.full) {
    std::string stack, main_stack, holder_stack;
    auto name = [&](const uint64_t* frames, size_t n, int max_program) {
      return plain ? stack_text_plain(frames, n, names) : stack_text(frames, n, max_program, names);
    };
    own_work([&] {
      stack = name(l.frames, l.nframes, 10);
      if (!l.is_main) main_stack = name(l.main_frames, l.main_nframes, 4);
      if (l.baton_wait && l.holder != 0 && l.holder != l.thread)
        holder_stack = name(l.holder_frames, l.holder_nframes, 6);
    });
    s += " | stack: " + stack;
    if (plain && l.nframes > 0) s += " (module+offset only: the program ended before any stack was named)";
    if (l.capture.cut_at_paged_out) s += " (the rest of the stack was not in memory: not read)";
    if (!l.is_main) {
      const std::string mb = l.has_main_marks ? blocked_text(l.main_marks, l.at_ns) : "";
      s += " | main thread: " + (mb.empty() ? std::string("in no marked call") : mb) + ", stack: " + main_stack;
    }
    if (l.baton_wait) {
      if (l.holder == 0) {
        s += " | baton holder: none yet (handed to a game context whose thread has not taken it)";
      } else if (l.holder == l.thread) {
        s += " | baton holder: the game thread itself (it took the baton meanwhile)";
      } else {
        const std::string hb = l.has_holder_marks ? blocked_text(l.holder_marks, l.at_ns) : "";
        s += " | baton holder: " + thread_name(l.holder, l.has_holder_marks ? l.holder_marks.label : nullptr) +
             format(" (game context priority %d): ", l.holder_priority) +
             (hb.empty() ? std::string("in no marked call") : hb) + ", stack: " + holder_stack;
      }
      if (l.holder_after != l.holder) {
        s += l.holder_after == 0 ? " (the baton was given up during the look)"
                                 : format(" (the baton changed hands during the look: now thread %llu)",
                                          static_cast<unsigned long long>(l.holder_after));
      }
    }
    for (int i = 0; i < l.nothers; i++) {
      const OtherThread& o = l.others[i];
      s += format(" | %s: in %s for %.0f ms", thread_name(o.id, o.label).c_str(), o.what,
                  static_cast<double>(l.at_ns - o.since_ns) / kMs);
    }
  }
  if (l.faults >= 0) s += format(" | page faults +%lld", l.faults);
  if (l.system_pct >= 0) s += format(" | system CPU %.0f %%", l.system_pct);
  s += not_loading_text(l) + quiet_text(l.quiet_ns);
  if (names && !others.empty()) s += " | other programs: " + others;
  // (the look was taken before any deliberate wait of the stall began: a wait after it, e.g. the in-game menu opened
  // during the stall, is said with the time until the next picture)
  const std::string wait = wait_of_them_text(wait_in(l, now));
  const std::string in_parens = wait.empty() ? "" : " (" + wait + ")";
  if (l.end_ns != 0) {
    if (l.end_ok) s += pipelines_text(l.base, l.end);
    if (l.end_unseen) {
      s += format(
          " | the next picture came within %.0f ms%s (when exactly was not seen: the catcher's own thread did not run "
          "while more than 16 pictures came)",
          static_cast<double>(l.end_ns - l.picture_ns) / kMs, in_parens.c_str());
    } else {
      s += format(" | the next picture came after %.0f ms%s", static_cast<double>(l.end_ns - l.picture_ns) / kMs,
                  in_parens.c_str());
    }
  } else if (ending) {
    s += format(" | the program ended before the next picture (%.0f ms after the last one%s)",
                static_cast<double>(now - l.picture_ns) / kMs, wait.empty() ? "" : (", " + wait).c_str());
  } else {
    s += format(" | still no picture %.0f ms after the last one%s", static_cast<double>(now - l.picture_ns) / kMs,
                in_parens.c_str());
  }
  if (!l.full) {
    s += format(" | short line (%d full looks %s in the last minute)", l.full_looks,
                l.kind == kRace ? "in races" : "outside races");
  }
  if (l.capture.suspended_us >= kLongSuspendUs) {
    s += format(" | stack taken in %.1f ms (the game thread stood still that long for it)",
                l.capture.suspended_us / 1000.0);
  } else if (l.capture.suspended_us > 0) {
    s += format(" | stack taken in %.0f us", l.capture.suspended_us);
  }
  return s;
}

// Whether a first look's stall that only the race's racing state kept from being a loading pause (racing_veto) was one
// after all: its next picture came outside the racing state (the race ended or the scene changed, and the game loaded:
// a state change's loading loop can come after the look read the state, e.g. a module loaded before the old mode
// ends), the game idle half of the whole stall or more, and the retraces coming throughout (at least half of those due
// over the whole stall, and at a second look) - the game's disc reads left out of the time (waited_outside_reads).
bool loading_after_all(const Look& l) {
  if (l.kind == kLoading || l.missed || l.which != 1 || !l.racing_veto || !l.end_ok || l.end_unseen) return false;
  if (is_racing(diag_game_scene_code_kind(l.end.scene))) return false;
  const Look& second = g_watch.look[1];
  if (&l != &second && second.pending && second.which == 2 && second.frame == l.frame &&
      (!second.came_outside_reads || second.recent_came == 0))
    return false;
  const PictureCopy& a = l.base;
  const PictureCopy& b = l.end;
  if (b.ns <= a.ns || b.idle < a.idle) return false;
  return waited_outside_reads(b.ns - a.ns, b.idle - a.idle, b.retraces - a.retraces, l.read_ns);
}

void write_look(Look& l, int64_t now, bool ending) {
  if (loading_after_all(l)) {
    // a loading line instead (its second look, if any, has no line; the scene says what changed by the next picture)
    Look& second = g_watch.look[1];
    if (&l != &second && second.pending && second.which == 2 && second.frame == l.frame) second.pending = false;
    scene_text(l.scene, sizeof l.scene, l.base, true, l.end.scene);
    if (!make_loading(l, now, static_cast<double>(l.end_ns - l.picture_ns - wait_in(l, now)) / kMs)) return;
  }
  if (l.kind == kLoading) {
    write_loading(l, now, ending);
    return;
  }
  std::string others;
  const bool names = g_name_programs.load(std::memory_order_relaxed);
#ifdef _WIN32
  if (names && l.full && !l.processes.empty()) {
    own_work([&] {
      snapshot_processes(g_watch.spare);
      others = top_processes(l.processes, l.measure_ns, g_watch.spare, now_ns());
    });
  }
#endif
  // the program ends: names only if stacks were named before (a first use of the naming code must not come now:
  // stacks_named_yet)
  const bool plain = ending && !stacks_named_yet();
  const std::string line = look_text(l, now, ending, names, others, plain);
  // (state.txt: the same line without the names, for when the player turns them off later)
  write_line(line, names && l.full ? look_text(l, now, ending, false, "", plain) : "");
}

// The looks whose lines are due (all with `force`), in order. (A loading pause's line that waits for its end: after
// kLoadingLateNs of the game's time - a deliberate wait during it, the in-game menu left open, does not count.)
void write_due(int64_t now, bool force, bool ending = false) {
  for (Look& l : g_watch.look) {
    if (!l.pending) continue;
    const bool ended = l.end_ns != 0 && (!l.full || now - l.measure_ns >= kMeasureNs);
    const bool due =
        force || ended ||
        (l.kind == kLoading ? now - l.at_ns - wait_in(l, now) >= kLoadingLateNs : now - l.at_ns >= kWriteLateNs);
    if (!due) break;
    write_look(l, now, ending);
    l.pending = false;
  }
}

// A stall that was over before the catcher looked (no poll found it late: it ended between two polls, or the
// catcher's own thread did not run meanwhile), from the picture `b` to the next one `next`: its line from the
// pictures' records - a loading line (the same rule and limit as at a look), else a short line (missed_text).
// `quiet`: the catcher's own pause during it; `sys_*`: the system's times now (the system's CPU use from the watch's
// first poll after the last picture it saw). Called before the watch moves on to the newest picture.
void note_missed(const PictureCopy& b, const PictureCopy& next, int64_t now, int64_t quiet, bool sys_ok,
                 uint64_t sys_idle, uint64_t sys_total) {
  Watch& w = g_watch;
  if (crash::report_in_progress() || crash::deliberate_wait() || crash::debugger_present()) return;
  if (next.waits_ended != b.waits_ended) return;  // a deliberate wait (the in-game menu, a pause) ended in between
  // the race's racing state during the stall: at its end, the next picture (a state change's loading loop runs before
  // it: take_look); the scene: the picture's before the stall and what changed by the next one
  const int race_kind = diag_game_scene_code_kind(next.scene);
  const bool racing = is_racing(race_kind);
  char scene[300];
  scene_text(scene, sizeof scene, b, true, next.scene);
  const double span = static_cast<double>(next.ns - b.ns);
  const double idle_share = next.idle >= b.idle ? static_cast<double>(next.idle - b.idle) / span : -1;
  const uint32_t retraces = next.retraces - b.retraces;
  const double due = span / kRetraceNs;
  const bool loading = idle_share >= kLoadingIdleShare && came(retraces, due) && !racing;
  int loading_unlisted = 0;
  if (loading) {
    if (!list_loading(now)) {
      count_unlisted(b.frame, b.ns, b.wait_ns, scene, (span - static_cast<double>(game_wait(b, next))) / kMs);
      return;
    }
    loading_unlisted = w.loading_unlisted;
    w.loading_unlisted = 0;
  }
  write_due(now, true);  // an earlier stall's lines first
  Look& l = w.look[0];
#ifdef _WIN32
  std::vector<ProcessTime> keep = std::move(l.processes);  // (its capacity)
  keep.clear();
#endif
  l = Look{};
#ifdef _WIN32
  l.processes = std::move(keep);
#endif
  l.pending = true;
  l.which = 1;
  l.kind = loading ? kLoading : race_kind == 2 ? kRace : kElsewhere;
  l.missed = !loading;
  l.loading_unlisted = loading_unlisted;
  l.frame = b.frame;
  l.picture_ns = b.ns;
  l.at_ns = next.ns;
  l.measure_ns = now;
  std::snprintf(l.scene, sizeof l.scene, "%s", scene);
  l.thread = b.thread;
  l.is_main = b.thread == crash::main_thread_id();
  l.idle_share = idle_share;
  l.retraces = retraces;
  l.retraces_due = due;
  l.retraces_came = came(retraces, due);
  l.racing = racing;
  l.quiet_ns = quiet;
  l.base = b;
  l.end = next;
  l.end_ok = true;
  l.end_ns = next.ns;
  if (b.cpu_ok && next.cpu_ok && next.cpu >= b.cpu) l.cpu_ms = std::min(cycles_to_ms(next.cpu - b.cpu), span / kMs);
  l.faults = faults_between(b, next.faults_ok, next.faults, next.own_faults);
#ifdef _WIN32
  l.sys0_ok = w.system_ok;
  l.sys_idle0 = w.idle;
  l.sys_total0 = w.total;
  l.sys1_ok = sys_ok;
  l.sys_idle1 = sys_idle;
  l.sys_total1 = sys_total;
  l.system_pct = system_pct_between(w.system_ok, w.idle, w.total, sys_ok, sys_idle, sys_total);
#else
  (void)sys_ok;
  (void)sys_idle;
  (void)sys_total;
#endif
}

// "150,300" (or "200" for one look; "0" = off): the limits in ms; false when off.
bool parse_limits(const char* text) {
  if (!text || !*text) return true;
  char* end = nullptr;
  const double a = std::strtod(text, &end);
  if (!(a > 0)) return false;
  g_limit_ns[0] = static_cast<int64_t>(a * kMs);
  g_looks = 1;
  if (end && *end == ',') {
    const double b = std::strtod(end + 1, nullptr);
    if (b > a) {
      g_limit_ns[1] = static_cast<int64_t>(b * kMs);
      g_looks = 2;
    }
  }
  return true;
}

// FZGX_TEST_STALL=<ms>@<frame>[-<to>][:<marker>][;<ms>@<frame>[-<to>][:<marker>]...]: entries separated by ';', or by a
// comma that starts a new entry (digits, then '@'): any other comma belongs to the marker's name ("disc file read
// (open, seek, read)"). Entries with <ms> 0 or less, or a frame below 1, are left out.
void parse_tests(const char* text) {
  if (!text) return;
  const std::string all = text;
  auto entry_starts = [&all](size_t at) {
    size_t i = at;
    while (i < all.size() && all[i] == ' ') i++;
    const size_t digits = i;
    while (i < all.size() && all[i] >= '0' && all[i] <= '9') i++;
    return i > digits && i < all.size() && all[i] == '@';
  };
  size_t pos = 0;
  while (pos < all.size()) {
    size_t end = pos;
    while (end < all.size() && all[end] != ';' && !(all[end] == ',' && entry_starts(end + 1))) end++;
    const std::string item = all.substr(pos, end - pos);
    pos = end + 1;
    TestStall t;
    const size_t at = item.find('@');
    if (at == std::string::npos) continue;
    t.ms = std::atoi(item.c_str());
    const size_t colon = item.find(':', at);
    // "220" or "220-380"
    const std::string frames = item.substr(at + 1, colon == std::string::npos ? std::string::npos : colon - at - 1);
    t.frame = std::atol(frames.c_str());
    const size_t dash = frames.find('-');
    t.to = dash == std::string::npos ? t.frame : std::atol(frames.c_str() + dash + 1);
    if (colon != std::string::npos) t.marker = item.substr(colon + 1);
    if (t.ms > 0 && t.frame > 0 && t.to >= t.frame) g_tests.push_back(std::move(t));
  }
}

// One entry at `frame` (a range at each of its frames: its "stall test:" line at the first only; the entries that arm
// something for later arm it at the first frame only).
void run_test(const TestStall& t, long frame) {
  const bool first = frame == t.frame;
  if (t.marker == "menu-in-loading") {
    if (!first) return;
    std::printf(
        "stall test: the in-game menu will be asked to open at the next loading pause's first look (armed at frame "
        "%ld)\n",
        frame);
    std::fflush(stdout);
    g_test_menu_in_loading.store(true);
    return;
  }
  if (!first && (t.marker == "end-hang" || t.marker == "suspend-in-loading" || t.marker == "slow-read-in-loading" ||
                 t.marker == "clock-back"))
    return;
  if (t.marker == "end-hang") {
    std::printf(
        "stall test: at the end of the program the watchdog thread will stay in its last flush for %d ms "
        "(armed at frame %ld)\n",
        t.ms, frame);
    std::fflush(stdout);
    g_test_end_hang_ms.store(t.ms);
    return;
  }
  if (t.marker == "suspend-in-loading") {
    std::printf(
        "stall test: the game thread will be suspended for %d ms at the next loading pause's first look (armed at "
        "frame %ld)\n",
        t.ms, frame);
    std::fflush(stdout);
    g_test_suspend_in_loading_ms.store(t.ms);
    return;
  }
  if (t.marker == "slow-read-in-loading") {
    std::printf(
        "stall test: the game's next disc read in the next loading pause will be held for %d ms from its first look "
        "(armed at frame %ld)\n",
        t.ms, frame);
    std::fflush(stdout);
    g_test_slow_read_in_loading_ms.store(t.ms);
    return;
  }
  if (t.marker == "clock-back") {
    std::printf(
        "stall test: from frame %ld the catcher reads the system's clock 1 day early (as after the clock was "
        "set back)\n",
        frame);
    std::fflush(stdout);
    g_test_clock_back.store(24ull * 3600 * 10000000);  // (100 ns units)
    return;
  }
  const char* how =
      t.marker.empty()          ? "busy in fzgx_test_stall_busy"
      : t.marker == "baton"     ? "waiting for the baton held by a test game context"
      : t.marker == "minimized" ? "asleep while the catcher is told the window is minimized"
      : t.marker == "idle"
          ? "at its next wait for the display: the scheduler and the retraces held back, the time counted as idle"
      : t.marker == "idle-all" ? "at its next wait for the display: the scheduler and the retraces held back, the time "
                                 "counted as idle; the catcher's own thread stands still as long"
                               : nullptr;
  if (first && t.to > t.frame) {
    std::printf("stall test: the game thread stops for %d ms at every frame from %ld to %ld (%s)\n", t.ms, t.frame,
                t.to, how ? how : ("in the marker \"" + t.marker + "\"").c_str());
    std::fflush(stdout);
  } else if (first) {
    std::printf("stall test: the game thread stops for %d ms at frame %ld (%s)\n", t.ms, frame,
                how ? how : ("in the marker \"" + t.marker + "\"").c_str());
    std::fflush(stdout);
  }
  if (t.marker == "idle" || t.marker == "idle-all") {
    fzgx::stall::test_freeze_idle(t.ms);  // (it stands still at its next idle wait: sched.cpp)
    if (t.marker == "idle-all") g_test_catcher_sleep_ms.store(t.ms);
  } else if (t.marker.empty()) {
    fzgx_test_stall_busy(t.ms);
  } else if (t.marker == "baton") {
    // the holder takes the baton at this context's next safe point or wait, and keeps it for t.ms
    fzgx::stall::test_hold_baton(t.ms);
  } else if (t.marker == "minimized") {
    crash::set_minimized(true);
    {
      const fzgx::stall::Block blocked("test stall while minimized");
      std::this_thread::sleep_for(std::chrono::milliseconds(t.ms));
    }
    crash::set_minimized(false);
  } else {
    const fzgx::stall::Block blocked(t.marker.c_str());  // (g_tests is not changed after start: the text lives)
    std::this_thread::sleep_for(std::chrono::milliseconds(t.ms));
  }
}

// Removes the " | other programs: ..." part of a line (a line kept before the player turned the names off).
std::string without_other_programs(std::string s) {
  const std::string part = " | other programs: ";
  const size_t at = s.find(part);
  if (at == std::string::npos) return s;
  const size_t next = s.find(" | ", at + part.size());
  s.erase(at, next == std::string::npos ? std::string::npos : next - at);
  return s;
}

}  // namespace

void start(bool real_time_window) {
  parse_tests(std::getenv("FZGX_TEST_STALL"));
  const char* force = std::getenv("FZGX_STALL_FORCE");
  const bool forced = force && *force && std::strcmp(force, "0") != 0;
  const bool on = parse_limits(std::getenv("FZGX_STALL_MS"));
  if (const char* n = std::getenv("FZGX_STALL_PER_MINUTE"); n && std::atoi(n) > 0) g_stalls_per_minute = std::atoi(n);
  if (const char* n = std::getenv("FZGX_STALL_LOADING_PER_MINUTE"); n && *n && std::atoi(n) >= 0)
    g_loading_per_minute = std::atoi(n);
#ifndef _WIN32
  (void)real_time_window;
  (void)forced;
  (void)on;
  // Linux / macOS: the stack capture (suspend a thread, copy its registers and stack) needs a signal-based design;
  // not done yet. The markers compile and cost nothing.
  std::printf("stall catcher: not on this system yet (Windows only)\n");
#else
  if (!on) {
    std::printf("stall catcher: off (FZGX_STALL_MS=0)\n");
  } else if (!real_time_window && !forced) {
    std::printf("stall catcher: off (virtual time or no window; FZGX_STALL_FORCE=1 turns it on)\n");
  } else {
    g_enabled = true;
    start_cpu_clock();
    g_watch.reads.reserve(kMaxReadSpans);  // (sample_reads allocates nothing at a look)
    // the main thread's handle, kept for the whole run (KnownThread; it lives as long as the program, so the id read
    // at crash::install is still its own)
    keep_known(crash::main_thread_id(), open_thread(crash::main_thread_id(), 0));
    std::string limits = format("%.0f ms", static_cast<double>(g_limit_ns[0]) / kMs);
    if (g_looks == 2) limits += format(" and %.0f ms", static_cast<double>(g_limit_ns[1]) / kMs);
    std::printf(
        "stall catcher: looks at the game thread when no game picture came for %s: a line for every stall (a full look "
        "at most %d times a minute in races and %d elsewhere, and at least every %.0f s; else a short line; the game's "
        "loading pauses a compact one); other programs %s (docs/DIAGNOSTICS.md \"Stalls\")\n",
        limits.c_str(), g_stalls_per_minute, g_stalls_per_minute, static_cast<double>(kFullEveryNs) / (1000 * kMs),
        g_name_programs.load() ? "named" : "not named (only the system's CPU use)");
  }
#endif
  std::fflush(stdout);
}

bool active() { return g_enabled; }

void set_test_menu_opener(void (*open_menu)()) { g_test_menu_opener.store(open_menu); }

void set_name_other_programs(bool on) {
  if (g_name_programs.exchange(on) != on && g_enabled) {
    std::printf("stall catcher: other programs %s from now on\n",
                on ? "named" : "not named (only the system's CPU use)");
    std::fflush(stdout);
  }
}

void abandon() { g_abandoned.store(true); }

void last_poll() {
  if (!g_enabled) return;
  g_stopping.store(true);
  poll();
}

void stop() {
  if (!g_enabled || g_stopping.exchange(true)) return;
  // the watchdog writes the lines of the looks already taken at its next poll (every 25 ms)
  for (int i = 0; i < 10 && g_watching.load() && !g_flushed.load(); i++)
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
}

void presented(long frame) {
  if (g_enabled && !g_stopping.load(std::memory_order_relaxed)) {
    // the first picture: the end of the program stops the catcher before the other end-of-program handlers run
    // (registered after them, so it runs before them: the end's own waits are not stalls)
    static const bool registered = [] { return std::atexit([] { stop(); }) == 0; }();
    (void)registered;
    // this thread's handle, opened by itself at its first picture (KnownThread: certainly this thread; the main
    // thread's is kept from start)
    thread_local bool t_known = false;
    if (!t_known) {
      t_known = true;
      const uint64_t self = this_thread_id();
      if (!known_handle(self)) keep_known(self, open_thread(self, 0));
    }
    const render::Timing& t = render::timing();
    Picture& p = g_pictures[frame >= 0 ? frame % kPictures : 0];
    p.frame.store(-1, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
    p.ns.store(now_ns(), std::memory_order_relaxed);
    p.thread.store(this_thread_id(), std::memory_order_relaxed);
    uint64_t cycles = 0;
    const bool cpu_ok = thread_cycles(nullptr, &cycles);
    p.cpu_ok.store(cpu_ok, std::memory_order_relaxed);
    p.cpu.store(cycles, std::memory_order_relaxed);
    p.idle.store(port::idle_ns(), std::memory_order_relaxed);
    p.retraces.store(port::vi::retrace_count(), std::memory_order_relaxed);
#ifdef _WIN32
    bool faults_ok = false;
    p.faults.store(process_faults(&faults_ok), std::memory_order_relaxed);
    p.faults_ok.store(faults_ok, std::memory_order_relaxed);
#endif
    p.own_faults.store(g_own_faults.load(std::memory_order_relaxed), std::memory_order_relaxed);
    p.pipelines.store(t.pipelines, std::memory_order_relaxed);
    p.pipeline_ns.store(t.pipeline_ns, std::memory_order_relaxed);
    p.pipeline_waits.store(t.pipeline_waits, std::memory_order_relaxed);
    p.pipeline_wait_ns.store(t.pipeline_wait_ns, std::memory_order_relaxed);
    // (the scene as the session log counts scenes: between two of them the one that ends)
    static uint64_t settled = 0xFFFFFFFFull;  // (the game thread: presented() runs there)
    settled = diag_game_scene_code_settled(diag_game_scene_code(), settled);
    p.scene.store(settled, std::memory_order_relaxed);
    p.waits_ended.store(crash::deliberate_waits_ended(), std::memory_order_relaxed);
    p.wait_ns.store(crash::deliberate_wait_ns(), std::memory_order_relaxed);
    p.wait_cycles.store(crash::deliberate_wait_cycles(this_thread_id()), std::memory_order_relaxed);
    p.frame.store(frame, std::memory_order_release);
    g_frame.store(frame, std::memory_order_release);
  }
  for (const TestStall& t : g_tests) {
    if (frame >= t.frame && frame <= t.to) run_test(t, frame);
  }
}

void poll() {
  if (!g_enabled || g_abandoned.load()) return;
  g_watching.store(true);
  Watch& w = g_watch;
  if (g_stopping.load()) {  // the program ends: the lines of the looks already taken, then nothing more
    if (!g_flushed.load()) {
      write_due(now_ns(), true, true);
      g_flushed.store(true);
      // (development, FZGX_TEST_STALL ":end-hang": this thread stays here, as if stuck on its way out)
      if (const int ms = g_test_end_hang_ms.exchange(0); ms > 0) {
        std::printf("stall test: the watchdog thread stays in its last flush for %d ms\n", ms);
        std::fflush(stdout);
        std::this_thread::sleep_for(std::chrono::milliseconds(ms));
      }
    }
    return;
  }
  // (development, FZGX_TEST_STALL ":idle-all": this thread does not run for a while, before it reads anything)
  if (const int ms = g_test_catcher_sleep_ms.exchange(0); ms > 0)
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
  const long frame = g_frame.load(std::memory_order_acquire);
  const int64_t now = now_ns();
  // the part of [from, to] since the end of the last poll: this thread did not run then (it sleeps 25 ms between polls;
  // much longer: it was not given a processor)
  const int64_t quiet_from = w.poll_end_ns;
  auto quiet_in = [quiet_from, now](int64_t from, int64_t to) -> int64_t {
    if (quiet_from == 0) return 0;
    const int64_t a = std::max(quiet_from, from), b = std::min(now, to);
    return b > a ? b - a : 0;
  };
  if (frame != w.seen) {  // a new picture: the end of a stall, the start of the next one's measurements
    PictureCopy newest;
    const bool ok = read_picture(frame, newest);
#ifdef _WIN32
    uint64_t sys_idle = 0, sys_total = 0;
    const bool sys_ok = system_times(sys_idle, sys_total);
#else
    const bool sys_ok = false;
    const uint64_t sys_idle = 0, sys_total = 0;
#endif
    // a pending look's stall ended with the picture after it: its next frame (when the ring still has it; else the
    // stall ended before the newest picture, and when exactly is not known)
    for (Look& l : w.look) {
      if (!l.pending || l.end_ns != 0) continue;
      PictureCopy next;
      if (read_picture(l.frame + 1, next)) {
        l.end = next;
        l.end_ok = true;
        l.end_ns = next.ns;
        l.end_wait_ns = next.wait_ns;
      } else {
        l.end_unseen = true;
        l.end_ns = ok ? newest.ns : now;
        l.end_wait_ns = ok ? newest.wait_ns : crash::deliberate_wait_ns();
      }
      l.quiet_ns = std::max({l.quiet_ns, w.quiet_ns, quiet_in(l.picture_ns, l.end_ns)});
      // (the reads list is the stall's since its last picture: this look's)
      if (l.frame == w.seen) l.read_ns = read_ns_in(l.picture_ns, l.end_ns);
#ifdef _WIN32
      l.sys1_ok = sys_ok;
      l.sys_idle1 = sys_idle;
      l.sys_total1 = sys_total;
#endif
    }
    // a loading pause over the loading lines' limit (no line) ended: its length for the longest
    if (w.unlisted.pending) {
      w.unlisted.pending = false;
      PictureCopy next;
      const bool next_ok = read_picture(w.unlisted.frame + 1, next);
      const int64_t end = next_ok ? next.ns : ok ? newest.ns : now;
      // (the deliberate waits during it left out, as in a loading line)
      const int64_t end_wait = next_ok ? next.wait_ns : ok ? newest.wait_ns : crash::deliberate_wait_ns();
      const int64_t wait = std::clamp<int64_t>(end_wait - w.unlisted.wait_ns, 0, end - w.unlisted.picture_ns);
      note_longest(static_cast<double>(end - w.unlisted.picture_ns - wait) / kMs, w.unlisted.frame, w.unlisted.scene);
    }
    // stalls that no look saw, between any two pictures since the last one seen: over before the first look was due
    // at a poll (between two polls, or this thread did not run meanwhile - then the whole program or the PC stood
    // still; the pictures after the one seen were then never this watch's "last picture"). Only two pictures in a row:
    // when this thread did not run for more than the ring's 16 pictures, the first one after `a` still in the ring
    // can be many frames later - that gap is no stall (the game presented every frame; a test: the catcher held
    // back 600 ms in a race gave "384 ms ... in a race: over before the catcher looked"), and what happened in it is
    // not known.
    if (w.base_ok) {
      PictureCopy a = w.base, b;
      for (int i = 0; i < kPictures && a.frame < frame && first_picture_after(a.frame, b); i++) {
        const bool looked = i == 0 && (w.left_out || w.looks > 0);
        if (b.frame == a.frame + 1 && a.frame >= 3 && !looked && b.ns - a.ns >= g_limit_ns[0]) {
          const int64_t quiet = std::max(i == 0 ? w.quiet_ns : 0, quiet_in(a.ns, b.ns));
          note_missed(a, b, now, quiet, sys_ok, sys_idle, sys_total);
        }
        a = b;
      }
    }
    w.seen = frame;
    w.seen_ns = ok ? newest.ns : now;
    w.base = newest;
    w.base_ok = ok;
    w.looks = 0;
    w.max_looks = g_looks;
    w.left_out = false;
    w.quiet_ns = quiet_in(w.seen_ns, now);
    w.reads.clear();
#ifdef _WIN32
    w.system_ok = sys_ok;
    w.idle = sys_idle;
    w.total = sys_total;
#endif
  } else {
    w.quiet_ns = std::max(w.quiet_ns, quiet_in(w.seen_ns, now));
    for (Look& l : w.look) {
      if (l.pending && l.end_ns == 0) l.quiet_ns = std::max(l.quiet_ns, w.quiet_ns);
    }
    // the game's disc read in progress (the later checks leave the reads' time out: waited_outside_reads)
    if (!w.left_out) sample_reads(now);
    if (w.seen >= 3 && !w.left_out && w.looks < w.max_looks && now - w.seen_ns >= g_limit_ns[w.looks]) {
      if (w.looks == 0) write_due(now, true);  // an earlier stall's lines first
      take_look(w.looks + 1, now);
    }
  }
  write_due(now, false);
  w.poll_end_ns = now_ns();
}

std::string recent_text() {
  std::unique_lock<std::mutex> lk(g_recent_mu, std::defer_lock);
  // (a crash report's writer reads this: a thread that stopped while holding the lock must not stop the report)
  for (int i = 0; i < 20 && !lk.try_lock(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(5));
  if (!lk.owns_lock()) return "stalls: (not readable now)\n";
  if (!g_enabled && g_recent.empty()) return "stalls: the stall catcher is off in this run\n";
  std::string s;
  const bool names = g_name_programs.load(std::memory_order_relaxed);
  if (g_recent.empty()) {
    s = "stalls: none in this session\n";
  } else {
    s = "stalls (the last " + std::to_string(g_recent.size()) + "; docs/DIAGNOSTICS.md \"Stalls\"):\n";
    for (const Recent& r : g_recent) s += "  " + (names ? r.named : without_other_programs(r.unnamed)) + "\n";
  }
  if (g_loading_pauses > 0) {
    s += format("loading pauses (the game's own, not listed above): %ld in this session, the longest %.0f ms (%s)\n",
                g_loading_pauses, g_loading_longest_ms, g_loading_longest_where);
  }
  return s;
}

}  // namespace fzgx::app::stall
