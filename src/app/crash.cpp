// Crash and hang reports; see crash.h and docs/DIAGNOSTICS.md "Crash and hang reports".
//
// Flow: the thread that finds the problem (an exception filter / signal handler, crash::fatal, the watchdog) copies
// what it knows into g_job (no allocation), wakes the report writer thread made at install() and supervises it: the
// writer runs the steps below one after the other; a step that faults (the writer's own exception lands in the same
// handler) or makes no progress for kStepTimeout is given up and a new writer thread goes on with the next step. The
// last steps show the message box and end the process. A second problem meanwhile (another thread) waits for that end.
#include "crash.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <exception>
#include <filesystem>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
// after windows.h
#include <dbghelp.h>
#include <shellapi.h>
#include <tlhelp32.h>
#else
#include <SDL3/SDL.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#if __has_include(<execinfo.h>)
#include <execinfo.h>
#define FZGX_HAVE_BACKTRACE 1
#endif
#if defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <sys/sysctl.h>
#endif
#endif

#include "card/storage.h"
#include "crash_util.h"
#include "diag.h"
#include "diag_util.h"
#include "problem_report.h"
#include "session_log.h"
#include "stall.h"
#include "stall_marker.h"
#include "version.h"

#if defined(_MSC_VER) && !defined(__clang__)
#define FZGX_NOINLINE __declspec(noinline)
#else
#define FZGX_NOINLINE __attribute__((noinline))
#endif

namespace fzgx::app::crash {

namespace {

namespace fs = std::filesystem;
namespace storage = fzgx::port::storage;

enum class Kind { kCrash, kFatal, kHang };

constexpr int kMaxFrames = 64;
constexpr auto kStepTimeout = std::chrono::seconds(15);
constexpr auto kTotalTimeout = std::chrono::seconds(180);

std::string g_save_dir;
bool g_unattended = false;  // nobody can click a message box (install)
bool g_installed = false;

// What the thread that found the problem knows; filled before the writer starts, then only read.
struct Job {
  Kind kind = Kind::kCrash;
  char what[640] = {};  // one line: what happened (and where, for a crash)
  long frame = -1;      // the session's presented frames at that moment
  int exit_code = 0;
  uint64_t thread_id = 0;  // the faulting / hung thread
#ifdef _WIN32
  EXCEPTION_RECORD record{};
  CONTEXT context{};
  bool has_context = false;
#else
  int sig = 0, code = 0;
  uint64_t fault_address = 0, pc = 0;
  void* frames[kMaxFrames] = {};
  int nframes = 0;
#endif
};
Job g_job;

std::atomic<int> g_reporting{0};           // 0: none; 1: a report is being written (later problems wait for the end)
std::atomic<int> g_step{-1};               // the step the current writer is in
std::atomic<int> g_generation{0};          // the current writer (a faulted or stalled one is replaced)
std::atomic<bool> g_writer_failed{false};  // the current writer faulted in its step
std::atomic<int> g_failed_steps{0};        // bit per step that faulted or stalled
thread_local bool t_is_writer = false;
uint64_t g_main_thread = 0;
std::atomic<uint64_t> g_watchdog_thread{0};

// the writer's results (shared by a writer and its continuations; one at a time in practice)
fs::path g_dir;
std::string g_name, g_when, g_report_text;
int g_files = 0;

// watchdog
std::thread g_watchdog;
// (never destroyed: a watchdog thread left running at the end of the program - stop_watchdog - still takes them while
// the end destroys static objects)
std::mutex& g_wd_mu = *new std::mutex;
std::condition_variable& g_wd_cv = *new std::condition_variable;
bool g_wd_stop = false;
bool g_wd_ended = false;  // (g_wd_mu) the watchdog thread left its loop: stop_watchdog may join it
double g_watchdog_seconds = 0;
std::atomic<long> g_last_frame{-1};
std::atomic<uint64_t> g_presenter_thread{0};
std::atomic<int> g_waits{0};
std::atomic<int> g_deliberate_waits{0};
std::atomic<uint64_t> g_deliberate_ended{0};  // the deliberate waits that have ended (deliberate_waits_ended)  // the deliberate ones among them (the stall catcher does not look either)
// the time spent inside deliberate waits (deliberate_wait_ns): the ended ones' total, and the start of the one running
// now (nested waits count once: from the outermost wait_begin to its wait_end). Never destroyed, as g_wd_mu: the
// watchdog thread's last lines read it while the end of the program destroys static objects.
std::mutex& g_wait_time_mu = *new std::mutex;
int g_wait_depth = 0;         // (g_wait_time_mu) deliberate waits running now
int64_t g_wait_total_ns = 0;  // (g_wait_time_mu) the ended ones' time
int64_t g_wait_since_ns = 0;  // (g_wait_time_mu) when the running one began (steady clock)
// ... and the CPU cycles that threads spent inside the deliberate waits they began and ended themselves
// (deliberate_wait_cycles: the game thread's in-game menu and pauses, a message box's thread)
struct WaitCycles {
  uint64_t thread = 0, cycles = 0;
};
WaitCycles g_wait_cycles[4];    // (g_wait_time_mu) per thread (a few threads ever wait on purpose)
uint64_t g_wait_thread = 0;     // (g_wait_time_mu) the thread that began the running wait
uint64_t g_wait_cycles_at = 0;  // (g_wait_time_mu) its CPU cycles then
bool g_wait_cycles_ok = false;  // (g_wait_time_mu) ... read
std::atomic<bool> g_minimized{false};

#ifdef _WIN32
HANDLE g_go = nullptr;  // wakes the writer made at install
#else
int g_go[2] = {-1, -1};
std::atomic<pthread_t> g_presenter_pthread{};
std::atomic<bool> g_presenter_known{false};
std::atomic<bool> g_hang_captured{false};
pthread_t g_main_pthread{};
#if defined(__linux__) || defined(__APPLE__)
char g_build_id[48] = "";  // the program's build id (elf_build_id, macho_build_id), read once at install
#endif
#endif

uint64_t current_thread_id() {
#ifdef _WIN32
  return GetCurrentThreadId();
#else
  return static_cast<uint64_t>(reinterpret_cast<uintptr_t>(reinterpret_cast<void*>(pthread_self())));
#endif
}

[[noreturn]] void end_process(int code) {
#ifdef _WIN32
  TerminateProcess(GetCurrentProcess(), static_cast<UINT>(code));
#endif
  _exit(code);
}

// A thread that has nothing more to do until the process ends (a second problem, a replaced writer).
[[noreturn]] void park_forever() {
  for (;;) {
#ifdef _WIN32
    Sleep(INFINITE);
#else
    pause();
#endif
  }
}

// The first problem writes the report; a later one (another thread) waits for the process to end.
void begin_or_park() {
  int expected = 0;
  if (!g_reporting.compare_exchange_strong(expected, 1)) park_forever();
}

std::string first_line(const char* s) {
  const char* nl = std::strchr(s, '\n');
  return nl ? std::string(s, nl) : std::string(s);
}

// The report's kind: "crash" (also for fatal errors) or "hang"; the first log line's word: "crash", "fatal", "hang".
const char* kind_word() { return g_job.kind == Kind::kHang ? "hang" : "crash"; }
const char* headline_word() {
  return g_job.kind == Kind::kHang ? "hang" : g_job.kind == Kind::kFatal ? "fatal" : "crash";
}

// ---- the writer's steps -------------------------------------------------------------------------------------------

bool write_text(const fs::path& path, const std::string& text) {
#ifdef _WIN32
  std::FILE* f = _wfopen(path.c_str(), L"wb");
#else
  std::FILE* f = std::fopen(path.c_str(), "wb");
#endif
  if (!f) return false;
  const bool ok = std::fwrite(text.data(), 1, text.size(), f) == text.size();
  return std::fclose(f) == 0 && ok;
}

std::string local_stamp(std::string* readable) {
  const std::time_t t = std::time(nullptr);
  std::tm tm{};
#ifdef _WIN32
  localtime_s(&tm, &t);
#else
  localtime_r(&t, &tm);
#endif
  char buf[32];
  std::snprintf(buf, sizeof buf, "%04d-%02d-%02d %02d:%02d:%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                tm.tm_hour, tm.tm_min, tm.tm_sec);
  *readable = buf;
  return diag::stamp(tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
}

// The report's folder (the oldest beyond kKeepCrashReports of its kind go) and the first log line.
void step_folder() {
  std::error_code ec;
  const fs::path reports = (storage::from_utf8(g_save_dir) / "reports").make_preferred();
  fs::create_directories(reports, ec);
  const std::string prefix = std::string(kind_word()) + "-";
  std::vector<std::string> names;
  for (const fs::directory_entry& de : fs::directory_iterator(reports, ec)) {
    if (de.is_directory(ec)) names.push_back(storage::to_utf8(de.path().filename()));
  }
  for (const std::string& old : diag::oldest_beyond(names, prefix, kKeepCrashReports)) {
    fs::remove_all(reports / storage::from_utf8(old), ec);
  }
  g_name = prefix + local_stamp(&g_when);
  g_dir = reports / g_name;
  for (int n = 2; fs::exists(g_dir, ec) && n < 100; n++) g_dir = reports / (g_name + "-" + std::to_string(n));
  g_name = storage::to_utf8(g_dir.filename());
  fs::create_directories(g_dir, ec);
  std::fprintf(stderr, "%s: %s\n%s report: writing %s\n", headline_word(), g_job.what, kind_word(),
               storage::to_utf8(g_dir).c_str());
  diag::log_sync();
}

#ifdef _WIN32
uint64_t g_main_module = 0;

BOOL CALLBACK dump_callback(PVOID, const PMINIDUMP_CALLBACK_INPUT in, PMINIDUMP_CALLBACK_OUTPUT out) {
  // the data segments (globals) of the program itself only: those of the system's and the drivers' libraries would
  // make the file several times larger
  if (in && out && in->CallbackType == ModuleCallback && in->Module.BaseOfImage != g_main_module) {
    out->ModuleWriteFlags &= ~ModuleWriteDataSeg;
  }
  return TRUE;
}
#endif

// The minidump (Windows): every thread with its stack, the program's globals, memory around the pointers on the
// stacks; written from this thread, so the faulting thread is dumped as it stopped.
void step_minidump() {
#ifdef _WIN32
  const fs::path path = g_dir / "ProjectZero.dmp";
  HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (f == INVALID_HANDLE_VALUE) {
    std::fprintf(stderr, "%s report: cannot write ProjectZero.dmp (error %lu)\n", kind_word(), GetLastError());
    return;
  }
  g_main_module = reinterpret_cast<uint64_t>(GetModuleHandleW(nullptr));
  EXCEPTION_POINTERS pointers{&g_job.record, &g_job.context};
  MINIDUMP_EXCEPTION_INFORMATION exception{};
  exception.ThreadId = static_cast<DWORD>(g_job.thread_id);
  exception.ExceptionPointers = &pointers;
  exception.ClientPointers = FALSE;
  MINIDUMP_CALLBACK_INFORMATION callback{};
  callback.CallbackRoutine = dump_callback;
  const auto type = static_cast<MINIDUMP_TYPE>(MiniDumpWithDataSegs | MiniDumpWithIndirectlyReferencedMemory |
                                               MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules |
                                               MiniDumpWithProcessThreadData | 0x00020000 /*IgnoreInaccessibleMemory*/);
  // dbghelp is single-threaded: not while the watchdog names a stall's stack (a lock not free within 2 s: its holder
  // stopped; written anyway)
  std::unique_lock<std::timed_mutex> dbghelp(dbghelp_mutex(), std::chrono::seconds(2));
  const BOOL ok = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), f, type,
                                    g_job.has_context ? &exception : nullptr, nullptr, &callback);
  if (dbghelp.owns_lock()) dbghelp.unlock();
  const DWORD error = ok ? 0 : GetLastError();
  LARGE_INTEGER size{};
  GetFileSizeEx(f, &size);
  CloseHandle(f);
  if (ok) {
    g_files++;
    std::fprintf(stderr, "%s report: minidump ProjectZero.dmp written (%.1f MB)\n", kind_word(),
                 static_cast<double>(size.QuadPart) / 1048576.0);
  } else {
    std::fprintf(stderr, "%s report: the minidump failed (error 0x%08lX)\n", kind_word(), error);
  }
#else
  std::fprintf(stderr, "%s report: no minidump on this system (a core dump has the same: ulimit -c unlimited)\n",
               kind_word());
#endif
}

struct ThreadStack {
  uint64_t id = 0;
  std::string note;  // "the main thread", "presented the last picture", its name
  uint64_t frames[kMaxFrames] = {};
  size_t n = 0;
};

std::string thread_note(uint64_t id) {
  std::string note;
  if (id == g_main_thread) note = "the main thread";
  if (id == g_presenter_thread.load()) note += std::string(note.empty() ? "" : "; ") + "presented the last picture";
  return note;
}

#ifdef _WIN32
std::string thread_name(HANDLE h) {
  using Fn = HRESULT(WINAPI*)(HANDLE, PWSTR*);
  static const Fn get = reinterpret_cast<Fn>(
      reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetThreadDescription")));
  PWSTR name = nullptr;
  if (!get || FAILED(get(h, &name)) || !name) return {};
  std::string s = storage::to_utf8(fs::path(name));
  LocalFree(name);
  return s;
}

// Every thread of the process but the writer's and the watchdog's (hang reports): suspended one at a time while its
// stack is walked (no allocation meanwhile).
std::vector<ThreadStack> all_stacks() {
  std::vector<DWORD> ids;
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
  THREADENTRY32 te{};
  te.dwSize = sizeof te;
  if (snap != INVALID_HANDLE_VALUE && Thread32First(snap, &te)) {
    do {
      if (te.th32OwnerProcessID == GetCurrentProcessId() && te.th32ThreadID != GetCurrentThreadId() &&
          te.th32ThreadID != g_watchdog_thread.load())
        ids.push_back(te.th32ThreadID);
    } while (Thread32Next(snap, &te));
  }
  if (snap != INVALID_HANDLE_VALUE) CloseHandle(snap);
  // the game's thread first, then the main thread, then the rest
  std::stable_sort(ids.begin(), ids.end(), [](DWORD a, DWORD b) {
    auto rank = [](DWORD t) { return t == g_job.thread_id ? 0 : t == g_main_thread ? 1 : 2; };
    return rank(a) < rank(b);
  });
  std::vector<ThreadStack> stacks(ids.size());
  std::vector<std::string> names(ids.size());
  for (size_t i = 0; i < ids.size(); i++) {
    stacks[i].id = ids[i];
    HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_LIMITED_INFORMATION, FALSE, ids[i]);
    if (!h) continue;
    if (SuspendThread(h) != static_cast<DWORD>(-1)) {
      CONTEXT ctx{};
      ctx.ContextFlags = CONTEXT_FULL;
      if (GetThreadContext(h, &ctx)) stacks[i].n = walk_stack(&ctx, stacks[i].frames, kMaxFrames);
      ResumeThread(h);
    }
    names[i] = thread_name(h);
    CloseHandle(h);
  }
  for (size_t i = 0; i < ids.size(); i++) {
    stacks[i].note = thread_note(ids[i]);
    if (!names[i].empty()) stacks[i].note += std::string(stacks[i].note.empty() ? "" : "; ") + "\"" + names[i] + "\"";
  }
  return stacks;
}
#endif

// What happened in detail (the exception's parameters, the signal's code).
std::string details() {
  char buf[256] = "";
#ifdef _WIN32
  const EXCEPTION_RECORD& r = g_job.record;
  if (g_job.kind != Kind::kCrash) return g_job.what;
  std::string s = exception_name(r.ExceptionCode);
  std::snprintf(buf, sizeof buf, " (0x%08lX)", static_cast<unsigned long>(r.ExceptionCode));
  s += buf;
  if ((r.ExceptionCode == EXCEPTION_ACCESS_VIOLATION || r.ExceptionCode == EXCEPTION_IN_PAGE_ERROR) &&
      r.NumberParameters >= 2) {
    const ULONG_PTR op = r.ExceptionInformation[0];
    std::snprintf(buf, sizeof buf, ": %s address 0x%016llx",
                  op == 0   ? "reading"
                  : op == 1 ? "writing"
                  : op == 8 ? "executing"
                            : "accessing",
                  static_cast<unsigned long long>(r.ExceptionInformation[1]));
    s += buf;
  }
  return s;
#else
  if (g_job.kind != Kind::kCrash) return g_job.what;
  std::string s = signal_name(g_job.sig);
  std::snprintf(buf, sizeof buf, ", code %d, address 0x%016llx", g_job.code,
                static_cast<unsigned long long>(g_job.fault_address));
  return s + buf;
#endif
}

// Fatal errors (no exception): the place to name is the first frame of the program outside the fatal error's own
// path (this file, diag::fatal, the platform layer's fatal hook, OSPanic, the stand-ins' fzgx_not_decompiled, the C++
// runtime's terminate / exception machinery; frames of other modules such as the C runtime's abort and raise).
size_t first_frame_outside_fatal_path(Symbolizer& sym, const uint64_t* frames, size_t n) {
  static const char* const kPath[] = {"fzgx::app::crash::",
                                      "fzgx::app::diag::fatal",
                                      "fzgx::port::run_fatal_hook",
                                      "OSPanic",
                                      "fzgx_not_decompiled",
                                      "std::terminate",
                                      "std::__terminate",
                                      "std::__1::terminate",
                                      "__cxa_",
                                      "__cxxabiv1::",
                                      "abort_message",
                                      "demangling_terminate_handler",
                                      "std::__1::__throw_",
                                      "std::__throw_",
                                      "_Unwind_"};
  const CodeAddress self = sym.describe(reinterpret_cast<uint64_t>(&first_frame_outside_fatal_path));
  for (size_t i = 0; i < n; i++) {
    const CodeAddress a = sym.describe(i == 0 ? frames[i] : frames[i] - 1);
    if (a.module_base != self.module_base) continue;
    bool on_path = false;
    for (const char* prefix : kPath) on_path |= a.function.rfind(prefix, 0) == 0;
    if (!on_path) return i;
  }
  return 0;
}

void add_stack(std::string& out, Symbolizer& sym, const char* title, const uint64_t* frames, size_t n,
               std::vector<uint64_t>& own_offsets) {
  out += title;
  out += "\n";
  if (n == 0) out += "   (no stack)\n";
  for (size_t i = 0; i < n; i++) {
    // return addresses point after their call: the call is one byte earlier (for the names and the source lines)
    const uint64_t pc = i == 0 ? frames[i] : frames[i] - 1;
    const CodeAddress a = sym.describe(pc);
    char head[16];
    std::snprintf(head, sizeof head, "  #%-3zu ", i);
    out += head + format_address(a) + "\n";
    if (a.module_base == 0) continue;
#ifdef _WIN32
    if (a.module_base == reinterpret_cast<uint64_t>(GetModuleHandleW(nullptr)) && own_offsets.size() < 40)
      own_offsets.push_back(a.offset);
#else
    (void)own_offsets;
#endif
  }
}

// crash.txt / hang.txt: what happened, where, the stack(s) with names (also into the log).
void step_stack() {
  Symbolizer sym;
  std::string& s = g_report_text;
  char line[1024];
  std::snprintf(line, sizeof line,
                "Project Zero %s\n%s report %s, written %s at presented frame %ld (%.1f s of 60 Hz frames into the "
                "session)\nsession log: %s\n\n",
                fzgx_version, kind_word(), g_name.c_str(), g_when.c_str(), g_job.frame, g_job.frame / 60.0,
                diag::log_path().c_str());
  s = line;
  s += "what: " + details() + "\n";
  std::vector<uint64_t> own;  // offsets in the program (for the llvm-symbolizer command)
  std::string exe_path;
  std::string build_id;
#ifdef _WIN32
  {
    wchar_t w[MAX_PATH * 2];
    const DWORD n = GetModuleFileNameW(nullptr, w, MAX_PATH * 2);
    exe_path = storage::to_utf8(fs::path(std::wstring(w, n)));
    build_id = pe_build_id(GetModuleHandleW(nullptr));
  }
  if (g_job.kind != Kind::kHang) {
    ThreadStack st;
    st.n = walk_stack(&g_job.context, st.frames, kMaxFrames);
    // an uncaught C++ exception reaches this filter from RaiseException (Windows): the place is the code that threw
    const bool thrown = g_job.record.ExceptionCode == 0x20474343u || g_job.record.ExceptionCode == 0xE06D7363u;
    if (g_job.kind == Kind::kFatal || thrown) {
      const size_t at = first_frame_outside_fatal_path(sym, st.frames, st.n);
      s += "where: " + format_address(sym.describe(at == 0 ? st.frames[0] : st.frames[at] - 1)) + "  (frame #" +
           std::to_string(at) + ": the first one outside the " + (thrown ? "exception's" : "fatal error's") +
           " own path)\n";
    } else {
      const CodeAddress where = sym.describe(reinterpret_cast<uint64_t>(g_job.record.ExceptionAddress));
      s += "where: " + format_address(where) + "\n";
      // a fault inside a library (the C runtime, a driver): the program's code that called it
      const uint64_t program = reinterpret_cast<uint64_t>(GetModuleHandleW(nullptr));
      for (size_t i = 1; where.module_base != program && i < st.n; i++) {
        const CodeAddress a = sym.describe(st.frames[i] - 1);
        if (a.module_base != program) continue;
        s += "called from: " + format_address(a) + "  (frame #" + std::to_string(i) + ")\n";
        break;
      }
    }
    std::snprintf(line, sizeof line, "thread: %llu%s%s%s\n", static_cast<unsigned long long>(g_job.thread_id),
                  thread_note(g_job.thread_id).empty() ? "" : " (", thread_note(g_job.thread_id).c_str(),
                  thread_note(g_job.thread_id).empty() ? "" : ")");
    s += line;
    std::snprintf(line, sizeof line, "\nstack of thread %llu%s:", static_cast<unsigned long long>(g_job.thread_id),
                  g_job.kind == Kind::kFatal ? " (the first frames are the fatal error's own path)" : "");
    add_stack(s, sym, line, st.frames, st.n, own);
    const CONTEXT& c = g_job.context;
#if defined(_M_X64) || defined(__x86_64__)
    std::snprintf(line, sizeof line,
                  "registers: rip %016llx rsp %016llx rbp %016llx rax %016llx rbx %016llx rcx %016llx rdx %016llx "
                  "rsi %016llx rdi %016llx r8 %016llx r9 %016llx r10 %016llx r11 %016llx r12 %016llx r13 %016llx "
                  "r14 %016llx r15 %016llx eflags %08lx\n",
                  (unsigned long long)c.Rip, (unsigned long long)c.Rsp, (unsigned long long)c.Rbp,
                  (unsigned long long)c.Rax, (unsigned long long)c.Rbx, (unsigned long long)c.Rcx,
                  (unsigned long long)c.Rdx, (unsigned long long)c.Rsi, (unsigned long long)c.Rdi,
                  (unsigned long long)c.R8, (unsigned long long)c.R9, (unsigned long long)c.R10,
                  (unsigned long long)c.R11, (unsigned long long)c.R12, (unsigned long long)c.R13,
                  (unsigned long long)c.R14, (unsigned long long)c.R15, (unsigned long)c.EFlags);
    s += line;
#else
    (void)c;
#endif
  } else {
    s += "\nthe stacks of all threads (the one that presented the last picture first):\n";
    for (const ThreadStack& t : all_stacks()) {
      std::snprintf(line, sizeof line, "\nthread %llu%s%s%s:", static_cast<unsigned long long>(t.id),
                    t.note.empty() ? "" : " (", t.note.c_str(), t.note.empty() ? "" : ")");
      add_stack(s, sym, line, t.frames, t.n, own);
    }
  }
#else
  {
#ifdef __APPLE__
    exe_path = macho_program_file();
    build_id = g_build_id;
#else
    char buf[4096];
    const ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
    exe_path = n > 0 ? std::string(buf, static_cast<size_t>(n)) : "ProjectZero";
#if defined(__linux__)
    build_id = g_build_id;
#endif
#endif
  }
  uint64_t frames[kMaxFrames];
  const size_t n = static_cast<size_t>(std::max(0, g_job.nframes));
  for (size_t i = 0; i < n; i++) frames[i] = reinterpret_cast<uint64_t>(g_job.frames[i]);
  if (g_job.kind == Kind::kCrash) {
    s += "where: " + format_address(sym.describe(g_job.pc)) + "\n";
  } else if (g_job.kind == Kind::kFatal && n > 0) {
    const size_t at = first_frame_outside_fatal_path(sym, frames, n);
    s += "where: " + format_address(sym.describe(at == 0 ? frames[0] : frames[at] - 1)) + "  (frame #" +
         std::to_string(at) + ": the first one outside the fatal error's own path)\n";
  }
  // the thread as the Windows reports name it: "thread: <id> (<role>)", a hang's stack under "thread <id> (<role>):"
  const std::string note = thread_note(g_job.thread_id);
  const char* role_open = note.empty() ? "" : " (";
  const char* role_close = note.empty() ? "" : ")";
  const auto thread_id = static_cast<unsigned long long>(g_job.thread_id);
  std::snprintf(line, sizeof line, "thread: %llu%s%s%s\n", thread_id, role_open, note.c_str(), role_close);
  s += line;
  if (g_job.kind == Kind::kHang) {
    s += "\nthe stack of the thread that presented the last picture (the other threads' stacks: Windows only):\n";
    std::snprintf(line, sizeof line, "\nthread %llu%s%s%s:", thread_id, role_open, note.c_str(), role_close);
    add_stack(s, sym, line, frames, n, own);
  } else {
    add_stack(s, sym, "\nstack (the first frames are the signal handler's own):", frames, n, own);
  }
#endif
  // how to get the source lines (docs/DIAGNOSTICS.md "Reading a crash report"): the full program in symbols/<build id>
  // next to the program (a play folder updated without a symbols archive), else the program itself, which is right for
  // a development build (debug information) but not for a play folder's program: the developers keep its full program
  // by build id (tools/package/make_play_folder.sh --symbols)
  const fs::path exe = storage::from_utf8(exe_path);
  fs::path symbols = exe.parent_path() / "symbols" / build_id / exe.filename();
  std::error_code ec;
  if (build_id.empty() || !fs::exists(symbols, ec)) symbols = exe;
  s += "\nprogram: " + exe_path + (build_id.empty() ? "" : ", build id " + build_id) + "\n";
  s += "symbols with source lines: " + storage::to_utf8(symbols);
  if (symbols == exe)
    s += " (the program itself if it has debug information; a play folder's program has none" +
         (build_id.empty() ? std::string() : ": the developers keep the full program of build id " + build_id) + ")";
  s += "\n";
  if (!own.empty()) {
    s += "source lines: llvm-symbolizer --obj=\"" + storage::to_utf8(symbols) + "\" --relative-address";
    for (uint64_t off : own) {
      std::snprintf(line, sizeof line, " 0x%llx", static_cast<unsigned long long>(off));
      s += line;
    }
    s += "\n";
  }
#ifdef _WIN32
  s += "minidump: lldb -c \"" + storage::to_utf8(g_dir / "ProjectZero.dmp") + "\" \"" + storage::to_utf8(symbols) +
       "\"   (then: bt, frame select N, frame variable)\n";
#endif
  if (write_text(g_dir / (std::string(kind_word()) + ".txt"), s)) g_files++;
  std::fprintf(stderr, "%s", s.c_str());
  diag::log_sync();
}

// The game's state into the log and state.txt (as the problem reports' state summary).
void step_state() {
  // "fatal: PANIC ...", "fatal: crash: EXCEPTION_...", "fatal: hang: no new picture ..."
  diag::log_fatal_state(g_job.kind == Kind::kFatal ? g_job.what
                                                   : (std::string(headline_word()) + ": " + g_job.what).c_str());
  std::string s = "Project Zero " + std::string(fzgx_version) + "\n" + kind_word() + " report " + g_name + ": " +
                  g_job.what + "\n\n";
  s += diag::report::state_text();
  if (write_text(g_dir / "state.txt", s)) g_files++;
}

// The problem reports' buffers: the last 30 s of pictures and sound, the input of the last 2 minutes.
void step_buffers() { g_files += diag::report::write_buffers(storage::to_utf8(g_dir), g_job.frame); }

// Saves the game finished but whose writing to the disk is still on its way (real-time play) reach the disk.
void step_saves() { storage::wait_pending(); }

// The last line of the session log, then its copy into the report.
void step_log_end() {
  std::string failed;
  static const char* const kStepNames[] = {"folder", "minidump", "stack", "state", "buffers", "saves", "log end"};
  for (int i = 0; i < static_cast<int>(sizeof kStepNames / sizeof kStepNames[0]); i++) {
    if (g_failed_steps.load() & (1 << i)) failed += std::string(failed.empty() ? "" : ", ") + kStepNames[i];
  }
  char code[32];
  std::snprintf(code, sizeof code, g_job.exit_code < 0 || g_job.exit_code > 255 ? "0x%08X" : "%d",
                static_cast<unsigned>(g_job.exit_code));
  std::fprintf(stderr, "%s report: saved %s (%d files%s%s); the program ends (exit code %s)\n", kind_word(),
               storage::to_utf8(g_dir).c_str(), g_files + 1,
               failed.empty() ? "" : "; these parts failed: ", failed.c_str(), code);
  diag::log_sync();
  diag::log_copy(storage::to_utf8(g_dir / "session.log"));
}

#if defined(__APPLE__)
// An error box that the system shows for the program: SDL's is shown by the main thread, which may be the one that
// stopped.
void show_alert(const std::string& text) {
  CFStringRef message = CFStringCreateWithCString(nullptr, text.c_str(), kCFStringEncodingUTF8);
  CFOptionFlags answer = 0;
  CFUserNotificationDisplayAlert(0, kCFUserNotificationStopAlertLevel, nullptr, nullptr, nullptr, CFSTR("Project Zero"),
                                 message, nullptr, nullptr, nullptr, &answer);
  if (message) CFRelease(message);
}
#endif

// The message box (never in an unattended run: --headless, or a window that is never shown).
void step_box() {
  if (g_unattended) return;
  const std::string where = storage::to_utf8(g_dir);
  std::string text;
  if (g_job.kind == Kind::kHang) {
    char secs[32];
    std::snprintf(secs, sizeof secs, "%.0f", g_watchdog_seconds);
    text = "Project Zero stopped responding (no new picture for " + std::string(secs) +
           " seconds) and has to close.\n\nA hang report was saved in:\n" + where;
  } else if (g_job.kind == Kind::kFatal) {
    text = "Project Zero stopped on an error and has to close:\n" + first_line(g_job.what) +
           "\n\nA crash report was saved in:\n" + where;
  } else {
    text = "Project Zero crashed and has to close.\n\nA crash report was saved in:\n" + where;
  }
  text +=
      "\n\nPlease send this folder with your description of what happened (HOW_TO_PLAY.txt, \"When something goes "
      "wrong\"). Your saves are kept.";
#ifdef _WIN32
  text += "\n\nOpen the folder now?";
  const std::wstring wtext = storage::from_utf8(text).wstring();
  const int answer = MessageBoxW(nullptr, wtext.c_str(), L"Project Zero",
                                 MB_YESNO | MB_ICONERROR | MB_TOPMOST | MB_SETFOREGROUND | MB_TASKMODAL);
  if (answer == IDYES) ShellExecuteW(nullptr, L"open", g_dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#else
#if defined(__APPLE__)
  show_alert(text);
#else
  SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Project Zero", text.c_str(), nullptr);
#endif
#endif
}

void step_exit() { end_process(g_job.exit_code); }

struct Step {
  void (*run)();
  bool timed;  // false: no time limit (the player reads the message box)
};
const Step kSteps[] = {{step_folder, true},  {step_minidump, true}, {step_stack, true},
                       {step_state, true},   {step_buffers, true},  {step_saves, true},
                       {step_log_end, true}, {step_box, false},     {step_exit, true}};
constexpr int kStepCount = static_cast<int>(sizeof kSteps / sizeof kSteps[0]);

void run_steps(int from, int generation) {
  t_is_writer = true;
  for (int i = from; i < kStepCount; i++) {
    if (g_generation.load() != generation) park_forever();  // replaced by another writer
    g_step.store(i);
    kSteps[i].run();
  }
  end_process(g_job.exit_code);
}

struct Continuation {
  int from, generation;
};

#ifdef _WIN32
DWORD WINAPI continue_writer(LPVOID p) {
  const Continuation c = *static_cast<Continuation*>(p);
  delete static_cast<Continuation*>(p);
  run_steps(c.from, c.generation);
  return 0;
}
#endif

// A new writer that goes on with step `from` (the current one faulted or stalled).
void replace_writer(int from) {
  const int generation = g_generation.fetch_add(1) + 1;
  auto* c = new Continuation{from, generation};
#ifdef _WIN32
  HANDLE h = CreateThread(nullptr, 1 << 20, continue_writer, c, 0, nullptr);
  if (h)
    CloseHandle(h);
  else
    end_process(g_job.exit_code);
#else
  std::thread([c] {
    const Continuation k = *c;
    delete c;
    run_steps(k.from, k.generation);
  }).detach();
#endif
}

// The thread that found the problem: starts the writer and watches it (see the top of the file). Never returns.
[[noreturn]] void write_report() {
#ifdef _WIN32
  SetEvent(g_go);
#else
  const char go = 1;
  if (write(g_go[1], &go, 1) != 1) replace_writer(0);
#endif
  using clock = std::chrono::steady_clock;
  const clock::time_point start = clock::now();
  clock::time_point since = start;
  int last = -1;
  for (;;) {
#ifdef _WIN32
    Sleep(50);
#else
    const timespec ts{0, 50 * 1000 * 1000};
    nanosleep(&ts, nullptr);
#endif
    const clock::time_point now = clock::now();
    const int step = g_step.load();
    if (step != last) {
      last = step;
      since = now;
    }
    const bool failed = g_writer_failed.exchange(false);
    if (!failed && step >= 0 && !kSteps[step].timed) continue;  // the message box: as long as the player reads it
    if (failed || now - since > kStepTimeout) {
      if (step >= 0) g_failed_steps.fetch_or(1 << step);
      std::fprintf(stderr, "%s report: the step %d %s; going on with the next one\n", kind_word(), step,
                   failed ? "failed (a fault while writing)" : "made no progress for 15 s");
      replace_writer(step + 1);
      since = now;
    }
    if (now - start > kTotalTimeout) end_process(g_job.exit_code);
  }
}

// The writer made at install: waits until a report is asked for.
void writer_main() {
#ifdef _WIN32
  WaitForSingleObject(g_go, INFINITE);
#else
  char go = 0;
  while (read(g_go[0], &go, 1) != 1) {
  }
#endif
  run_steps(0, 0);
}

// ---- handlers -----------------------------------------------------------------------------------------------------

#ifdef _WIN32
LONG WINAPI on_exception(EXCEPTION_POINTERS* ep) {
  if (t_is_writer) {  // the writer itself faulted: the supervisor goes on with the next step
    g_writer_failed.store(true);
    park_forever();
  }
  begin_or_park();
  g_job.kind = Kind::kCrash;
  g_job.record = *ep->ExceptionRecord;
  g_job.record.ExceptionRecord = nullptr;  // (a nested record would point into the faulting thread's stack)
  g_job.context = *ep->ContextRecord;
  g_job.has_context = true;
  g_job.thread_id = GetCurrentThreadId();
  g_job.frame = diag::log_frame();
  g_job.exit_code = static_cast<int>(ep->ExceptionRecord->ExceptionCode);
  HMODULE m = nullptr;
  char where[300] = "?";
  wchar_t wname[MAX_PATH];
  if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         static_cast<LPCWSTR>(ep->ExceptionRecord->ExceptionAddress), &m) &&
      m) {
    const DWORD n = GetModuleFileNameW(m, wname, MAX_PATH);
    const wchar_t* base = wname;
    for (DWORD i = 0; i < n; i++) {
      if (wname[i] == L'\\' || wname[i] == L'/') base = wname + i + 1;
    }
    std::snprintf(where, sizeof where, "%ls+0x%llx", base,
                  static_cast<unsigned long long>(reinterpret_cast<uint64_t>(ep->ExceptionRecord->ExceptionAddress) -
                                                  reinterpret_cast<uint64_t>(m)));
  }
  const char* name = exception_text(ep->ExceptionRecord->ExceptionCode);
  std::snprintf(g_job.what, sizeof g_job.what, "%s%s0x%08lX at %s on thread %lu", name ? name : "",
                name ? " " : "exception ", static_cast<unsigned long>(ep->ExceptionRecord->ExceptionCode), where,
                GetCurrentThreadId());
  write_report();
}

void on_invalid_parameter(const wchar_t*, const wchar_t*, const wchar_t*, unsigned, uintptr_t) {
  fatal("an invalid parameter was passed to a C runtime function");
}
#else
uint64_t context_pc(void* uctx) {
  (void)uctx;
#if defined(__linux__) && defined(__x86_64__)
  return static_cast<uint64_t>(static_cast<ucontext_t*>(uctx)->uc_mcontext.gregs[REG_RIP]);
#elif defined(__linux__) && defined(__aarch64__)
  return static_cast<uint64_t>(static_cast<ucontext_t*>(uctx)->uc_mcontext.pc);
#elif defined(__APPLE__) && defined(__x86_64__)
  return static_cast<uint64_t>(static_cast<ucontext_t*>(uctx)->uc_mcontext->__ss.__rip);
#elif defined(__APPLE__) && defined(__aarch64__)
  return static_cast<uint64_t>(static_cast<ucontext_t*>(uctx)->uc_mcontext->__ss.__pc);
#else
  return 0;
#endif
}

void on_signal(int sig, siginfo_t* info, void* uctx) {
  if (t_is_writer) {
    g_writer_failed.store(true);
    park_forever();
  }
  if (sig == SIGABRT) fatal("the program aborts (SIGABRT)");
  begin_or_park();
  g_job.kind = Kind::kCrash;
  g_job.sig = sig;
  g_job.code = info ? info->si_code : 0;
  g_job.fault_address = info ? reinterpret_cast<uint64_t>(info->si_addr) : 0;
  g_job.pc = context_pc(uctx);
  g_job.thread_id = current_thread_id();
  g_job.frame = diag::log_frame();
  g_job.exit_code = 128 + sig;
#ifdef FZGX_HAVE_BACKTRACE
  g_job.nframes = backtrace(g_job.frames, kMaxFrames);
#endif
  const char* name = signal_text(sig);
  std::snprintf(g_job.what, sizeof g_job.what, "%s (signal %d) at address 0x%llx, program counter 0x%llx",
                name ? name : "a fatal signal", sig, static_cast<unsigned long long>(g_job.fault_address),
                static_cast<unsigned long long>(g_job.pc));
  write_report();
}

// Hang reports: the thread that presented the last picture records its own stack.
void on_hang_capture(int) {
#ifdef FZGX_HAVE_BACKTRACE
  g_job.nframes = backtrace(g_job.frames, kMaxFrames);
#endif
  g_hang_captured.store(true);
}

void install_signals() {
  static bool alt_stack = false;
  if (!alt_stack) {  // the main thread's handler runs on a stack of its own (a stack overflow leaves none)
    alt_stack = true;
    stack_t ss{};
    ss.ss_size = 256 * 1024;
    ss.ss_sp = std::malloc(ss.ss_size);
    if (ss.ss_sp) sigaltstack(&ss, nullptr);
  }
  struct sigaction sa{};
  sa.sa_sigaction = on_signal;
  sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
  sigemptyset(&sa.sa_mask);
  for (int sig : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGTRAP}) sigaction(sig, &sa, nullptr);
  struct sigaction hang{};
  hang.sa_handler = on_hang_capture;
  sigemptyset(&hang.sa_mask);
  sigaction(SIGUSR2, &hang, nullptr);
}
#endif

#ifdef _WIN32
void on_abort_signal(int) { fatal("the program aborts (SIGABRT)"); }
#endif

void on_terminate() {
  std::string what = "std::terminate";
  if (std::exception_ptr e = std::current_exception()) {
    try {
      std::rethrow_exception(e);
    } catch (const std::exception& x) {
      what += ": an uncaught C++ exception: " + std::string(x.what());
    } catch (...) {
      what += ": an uncaught C++ exception of an unknown type";
    }
  } else {
    what += " (no exception)";
  }
  fatal(what.c_str());
}

void install_handlers() {
#ifdef _WIN32
  SetUnhandledExceptionFilter(on_exception);
  _set_invalid_parameter_handler(on_invalid_parameter);
  std::signal(SIGABRT, on_abort_signal);
#else
  install_signals();
#endif
  std::set_terminate(on_terminate);
}

// ---- watchdog -----------------------------------------------------------------------------------------------------

bool debugger_attached() {
#ifdef _WIN32
  return IsDebuggerPresent() != FALSE;
#elif defined(__linux__)
  std::FILE* f = std::fopen("/proc/self/status", "r");
  if (!f) return false;
  char line[256];
  bool traced = false;
  while (std::fgets(line, sizeof line, f)) {
    if (std::strncmp(line, "TracerPid:", 10) == 0) traced = std::atoi(line + 10) != 0;
  }
  std::fclose(f);
  return traced;
#elif defined(__APPLE__)
  int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, getpid()};
  kinfo_proc info{};
  size_t size = sizeof info;
  return sysctl(mib, 4, &info, &size, nullptr, 0) == 0 && (info.kp_proc.p_flag & P_TRACED) != 0;
#else
  return false;
#endif
}

[[noreturn]] void report_hang(double stalled, long last_frame) {
  begin_or_park();
  g_job.kind = Kind::kHang;
  g_job.frame = last_frame;
  g_job.exit_code = kExitHang;
  const uint64_t presenter = g_presenter_thread.load();
  g_job.thread_id = presenter ? presenter : g_main_thread;
  std::snprintf(g_job.what, sizeof g_job.what,
                "no new picture for %.1f s (the last one was frame %ld); the game is not waiting for anything known",
                stalled, last_frame);
#ifdef _WIN32
  // the hung thread's registers for the minidump's exception record (debuggers show that thread first)
  if (HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, static_cast<DWORD>(g_job.thread_id))) {
    if (SuspendThread(h) != static_cast<DWORD>(-1)) {
      g_job.context.ContextFlags = CONTEXT_FULL;
      g_job.has_context = GetThreadContext(h, &g_job.context) != FALSE;
      ResumeThread(h);
    }
    CloseHandle(h);
  }
  g_job.record.ExceptionCode = kCodeHang;
#if defined(_M_X64) || defined(__x86_64__)
  g_job.record.ExceptionAddress = reinterpret_cast<void*>(g_job.context.Rip);
#endif
#else
  if (g_presenter_known.load()) {
    g_hang_captured.store(false);
    pthread_kill(g_presenter_pthread.load(), SIGUSR2);
    for (int i = 0; i < 100 && !g_hang_captured.load(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
#endif
  write_report();
}

// The watchdog thread looks every 25 ms: the stall catcher (stall.h) at every look, the hang report's count at every
// 10th (every 250 ms, as it always did).
constexpr auto kWatchdogLook = std::chrono::milliseconds(25);
constexpr int kHangLookEvery = 10;

void watchdog_main() {
  g_watchdog_thread.store(current_thread_id());
  using clock = std::chrono::steady_clock;
  long seen = g_last_frame.load();
  double stalled = 0;
  clock::time_point last = clock::now();
  int look = 0;
  std::unique_lock<std::mutex> lk(g_wd_mu);
  while (!g_wd_cv.wait_for(lk, kWatchdogLook, [] { return g_wd_stop; })) {
    lk.unlock();
    stall::poll();  // (a look at a stall takes some milliseconds: not under the lock that stops this thread)
    lk.lock();
    if (g_wd_stop) break;
    if (g_watchdog_seconds <= 0 || ++look < kHangLookEvery) continue;
    look = 0;
    const clock::time_point now = clock::now();
    // at most 1 s per look: time in which this thread did not run (the computer asleep, the process stopped by a
    // debugger) does not count
    const double dt = std::min(1.0, std::chrono::duration<double>(now - last).count());
    last = now;
    const long frame = g_last_frame.load();
    if (frame != seen) {
      seen = frame;
      stalled = 0;
      continue;
    }
    if (g_waits.load() > 0 || g_minimized.load() || g_reporting.load() != 0 || debugger_attached()) continue;
    stalled += dt;
    const double limit = seen < 0 ? std::max(kFirstFrameSeconds, g_watchdog_seconds) : g_watchdog_seconds;
    if (stalled >= limit) {
      lk.unlock();
      report_hang(stalled, seen);
    }
  }
  // the end of the program (g_wd_stop): the stall catcher's lines of looks already taken, if stall::stop did not wait
  // for them (this thread was inside a look then); within stop_watchdog's wait, not under the lock
  lk.unlock();
  stall::last_poll();
  lk.lock();
  g_wd_ended = true;  // (lk held: both ways out of the loop hold it)
  g_wd_cv.notify_all();
}

// The end of the program: the watchdog thread is joined when it leaves its loop within about 1 s; else it is left
// running and the process's end stops it. (It may be stuck on the way out, e.g. in the C runtime's exit lock, which
// exit() holds while it runs this handler: a first-time static of the stall catcher once did exactly that, and the
// program never ended. Its last stall lines are then missing; the end goes on.)
constexpr auto kWatchdogJoinWait = std::chrono::milliseconds(1000);

void stop_watchdog() {
  bool ended = false;
  {
    std::unique_lock<std::mutex> lk(g_wd_mu);
    g_wd_stop = true;
    g_wd_cv.notify_all();
    if (!g_watchdog.joinable()) return;
    ended = g_wd_cv.wait_for(lk, kWatchdogJoinWait, [] { return g_wd_ended; });
  }
  if (ended) {
    g_watchdog.join();
  } else {
    stall::abandon();  // (from now on it writes no stall line: the end goes on and closes the session log)
    std::printf("watchdog: its thread did not end within %.0f s at the end of the program: left to the system\n",
                std::chrono::duration<double>(kWatchdogJoinWait).count());
    std::fflush(stdout);
    g_watchdog.detach();
  }
}

}  // namespace

void install(const std::string& save_dir, bool unattended) {
  if (g_installed) return;
  g_installed = true;
  g_save_dir = save_dir;
  g_unattended = unattended;
  g_main_thread = current_thread_id();
  // the stall markers' slots carry their thread's id from now on (the catcher matches them to the sampled thread)
  fzgx::stall::g_thread_id_source.store(+[]() -> uint64_t { return current_thread_id(); });
  fzgx::stall::name_this_thread("main thread");
#ifdef _WIN32
  g_go = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  ULONG guarantee = 64 * 1024;  // the main thread's exception filter still has a stack after a stack overflow
  SetThreadStackGuarantee(&guarantee);
#else
  g_main_pthread = pthread_self();
#if defined(__linux__)
  std::snprintf(g_build_id, sizeof g_build_id, "%s", elf_build_id().c_str());
#elif defined(__APPLE__)
  std::snprintf(g_build_id, sizeof g_build_id, "%s", macho_build_id().c_str());
#endif
  if (pipe(g_go) == 0) {
    fcntl(g_go[0], F_SETFD, FD_CLOEXEC);
    fcntl(g_go[1], F_SETFD, FD_CLOEXEC);
  }
#ifdef FZGX_HAVE_BACKTRACE
  void* warm[4];
  backtrace(warm, 4);  // loads the unwinder now, not in a signal handler
#endif
#endif
  std::thread(writer_main).detach();
  install_handlers();
}

void start(double watchdog_seconds) {
  if (!g_installed) return;
  install_handlers();
  g_watchdog_seconds = watchdog_seconds;
  if (watchdog_seconds > 0) {
    std::printf("watchdog: a hang report after %.0f s without a new picture (%.0f s before the first one)\n",
                watchdog_seconds, std::max(kFirstFrameSeconds, watchdog_seconds));
  } else {
    std::printf("watchdog: off\n");
  }
  // the same thread runs the stall catcher (stall.h), with or without hang reports
  if (watchdog_seconds > 0 || stall::active()) {
    g_watchdog = std::thread(watchdog_main);
    std::atexit(stop_watchdog);  // registered after the other diagnostics: runs before them at the end
  }
}

void frame_presented(long frame) {
  g_last_frame.store(frame);
  g_presenter_thread.store(current_thread_id());
#ifndef _WIN32
  g_presenter_pthread.store(pthread_self());
  g_presenter_known.store(true);
#endif
}

void set_minimized(bool minimized) { g_minimized.store(minimized); }

bool window_minimized() { return g_minimized.load(); }
bool report_in_progress() { return g_reporting.load() != 0; }
bool debugger_present() { return debugger_attached(); }
uint64_t main_thread_id() { return g_main_thread; }

namespace {
int64_t steady_ns() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
      .count();
}
}  // namespace

void wait_begin(bool deliberate) {
  g_waits.fetch_add(1);
  if (deliberate) {
    {
      std::lock_guard<std::mutex> lk(g_wait_time_mu);
      if (g_wait_depth++ == 0) {
        g_wait_since_ns = steady_ns();
        g_wait_thread = current_thread_id();
        g_wait_cycles_ok = stall::thread_cycles(nullptr, &g_wait_cycles_at);
      }
    }
    g_deliberate_waits.fetch_add(1);
  }
}
void wait_end(bool deliberate) {
  if (deliberate) {
    {
      std::lock_guard<std::mutex> lk(g_wait_time_mu);
      if (g_wait_depth > 0 && --g_wait_depth == 0) {
        g_wait_total_ns += steady_ns() - g_wait_since_ns;
        uint64_t cycles = 0;
        if (g_wait_cycles_ok && current_thread_id() == g_wait_thread && stall::thread_cycles(nullptr, &cycles) &&
            cycles >= g_wait_cycles_at) {
          for (WaitCycles& w : g_wait_cycles) {
            if (w.thread != 0 && w.thread != g_wait_thread) continue;
            w.thread = g_wait_thread;
            w.cycles += cycles - g_wait_cycles_at;
            break;
          }
        }
      }
    }
    g_deliberate_ended.fetch_add(1);  // (first: a gap is seen either in the wait or with the count changed)
    g_deliberate_waits.fetch_sub(1);
  }
  g_waits.fetch_sub(1);
}
bool deliberate_wait() { return g_deliberate_waits.load() > 0; }
uint64_t deliberate_waits_ended() { return g_deliberate_ended.load(); }
int64_t deliberate_wait_ns() {
  std::lock_guard<std::mutex> lk(g_wait_time_mu);
  return g_wait_total_ns + (g_wait_depth > 0 ? steady_ns() - g_wait_since_ns : 0);
}
uint64_t deliberate_wait_cycles(uint64_t thread) {
  std::lock_guard<std::mutex> lk(g_wait_time_mu);
  for (const WaitCycles& w : g_wait_cycles)
    if (w.thread == thread && thread != 0) return w.cycles;
  return 0;
}

void fatal(const char* what) {
  if (t_is_writer) {  // a fatal error inside the writer: the supervisor goes on with the next step
    g_writer_failed.store(true);
    park_forever();
  }
  begin_or_park();
  g_job.kind = Kind::kFatal;
  std::snprintf(g_job.what, sizeof g_job.what, "%s", what);
  g_job.thread_id = current_thread_id();
  g_job.frame = diag::log_frame();
  g_job.exit_code = kExitFatal;
  if (!g_installed) {
    std::fprintf(stderr, "fatal: %s\n", what);
    end_process(kExitFatal);
  }
#ifdef _WIN32
  RtlCaptureContext(&g_job.context);
  g_job.has_context = true;
  g_job.record.ExceptionCode = kCodeFatalError;
#if defined(_M_X64) || defined(__x86_64__)
  g_job.record.ExceptionAddress = reinterpret_cast<void*>(g_job.context.Rip);
#endif
#elif defined(FZGX_HAVE_BACKTRACE)
  g_job.nframes = backtrace(g_job.frames, kMaxFrames);
#endif
  write_report();
}

}  // namespace fzgx::app::crash

// ---- development commands ("!crash", "!hang"; diag.cpp) -------------------------------------------------------------

namespace {
int* volatile g_no_memory = nullptr;  // the compiler cannot know it is null
}

extern "C" FZGX_NOINLINE void fzgx_dev_crash(void) {
  std::fprintf(stderr, "dev: !crash: writing to address 0 on purpose\n");
  *g_no_memory = 0x46A1;
}

extern "C" FZGX_NOINLINE void fzgx_dev_hang(void) {
  std::fprintf(stderr, "dev: !hang: the game thread stops here on purpose\n");
  for (;;) std::this_thread::sleep_for(std::chrono::milliseconds(100));
}

namespace {
// deep enough recursion that is not turned into a loop (the array is used after the call)
FZGX_NOINLINE int dev_recurse(int depth) {
  volatile char block[4096];
  block[depth & 4095] = static_cast<char>(depth);
  if (depth > (1 << 30)) return 0;  // never: the stack ends long before
  return dev_recurse(depth + 1) + block[(depth * 7) & 4095];
}
}  // namespace

extern "C" FZGX_NOINLINE void fzgx_dev_crash_kind(const char* kind) {
  std::fprintf(stderr, "dev: !crash-%s on purpose\n", kind);
  if (std::strcmp(kind, "abort") == 0) std::abort();
  if (std::strcmp(kind, "throw") == 0) throw std::runtime_error("!crash-throw: an exception nobody catches");
  if (std::strcmp(kind, "overflow") == 0) std::fprintf(stderr, "%d\n", dev_recurse(0));
  if (std::strcmp(kind, "thread") == 0) std::thread([] { fzgx_dev_crash(); }).join();
}
