// The session log; see session_log.h and docs/DIAGNOSTICS.md.
#include "session_log.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

#include "card/storage.h"
#include "diag_util.h"
#include "stall_marker.h"
#include "version.h"

namespace fzgx::app::diag {

namespace {

namespace fs = std::filesystem;
namespace storage = fzgx::port::storage;

// One captured stream (stdout or stderr): the pipe its descriptor now writes into and a copy of the original one.
struct Stream {
  int target = -1;      // 1 or 2
  int saved = -1;       // the original stream (console, a pipe of the caller, a file); -1 if it had none
  int read_fd = -1;     // the pipe's reading end
  bool error = false;   // stderr
  std::string partial;  // the start of a line whose end has not arrived yet
#ifdef _WIN32
  HANDLE read = INVALID_HANDLE_VALUE;
#endif
};

std::mutex g_mu;  // the file and the streams' buffers
std::atomic<std::thread::id> g_mu_owner{};
std::FILE* g_file = nullptr;
std::string g_path;
Stream g_streams[2];
bool g_capturing = false;
std::thread g_thread;
std::mutex g_wake_mu;
std::condition_variable g_wake;
bool g_stop = false;
std::atomic<long> g_frame{-1};

#ifdef _WIN32
int sys_dup(int fd) { return _dup(fd); }
int sys_dup2(int from, int to) { return _dup2(from, to); }
int sys_close(int fd) { return _close(fd); }
void sys_write(int fd, const char* data, size_t n) {
  while (n > 0) {
    const int k = _write(fd, data, static_cast<unsigned>(n > 1u << 20 ? 1u << 20 : n));
    if (k <= 0) return;
    data += k;
    n -= static_cast<size_t>(k);
  }
}
#else
int sys_dup(int fd) { return dup(fd); }
int sys_dup2(int from, int to) { return dup2(from, to); }
int sys_close(int fd) { return close(fd); }
void sys_write(int fd, const char* data, size_t n) {
  while (n > 0) {
    const ssize_t k = write(fd, data, n);
    if (k <= 0) return;
    data += k;
    n -= static_cast<size_t>(k);
  }
}
#endif

// Redirects `target` (1 or 2, with its FILE `f`) into a new pipe. False when `f` does not write into `target`: a
// stream without a descriptor (a window program started without standard handles, before console::setup gave it one)
// would print past the pipe, and the log then says that nothing could be captured instead of silently keeping nothing.
bool capture(Stream& s, int target, std::FILE* f) {
#ifdef _WIN32
  if (_fileno(f) != target) return false;
#else
  if (fileno(f) != target) return false;
#endif
  std::fflush(f);
  int p[2] = {-1, -1};
#ifdef _WIN32
  if (_pipe(p, 1 << 16, _O_BINARY | _O_NOINHERIT) != 0) return false;
#else
  if (pipe(p) != 0) return false;
  fcntl(p[0], F_SETFL, fcntl(p[0], F_GETFL) | O_NONBLOCK);
  fcntl(p[0], F_SETFD, FD_CLOEXEC);
  fcntl(p[1], F_SETFD, FD_CLOEXEC);
#endif
  s.target = target;
  s.error = target == 2;
  s.saved = sys_dup(target);
  if (sys_dup2(p[1], target) < 0) {
    sys_close(p[0]);
    sys_close(p[1]);
    if (s.saved >= 0) sys_close(s.saved), s.saved = -1;
    return false;
  }
  sys_close(p[1]);
  s.read_fd = p[0];
#ifdef _WIN32
  s.read = reinterpret_cast<HANDLE>(_get_osfhandle(p[0]));
  // Win32 writers that ask for the standard handle (GetStdHandle) write into the pipe too
  SetStdHandle(target == 1 ? STD_OUTPUT_HANDLE : STD_ERROR_HANDLE, reinterpret_cast<HANDLE>(_get_osfhandle(target)));
#endif
  std::setvbuf(f, nullptr, _IONBF, 0);  // every printf reaches the pipe at once (nothing waits in a buffer)
  return true;
}

void restore(Stream& s, std::FILE* f) {
  if (s.read_fd < 0) return;
  std::fflush(f);
  if (s.saved < 0) {  // the stream had no destination: from now on it writes into nothing (not a closed pipe)
#ifdef _WIN32
    s.saved = _open("NUL", _O_WRONLY);
#else
    s.saved = open("/dev/null", O_WRONLY);
#endif
  }
  if (s.saved >= 0) {
    sys_dup2(s.saved, s.target);
#ifdef _WIN32
    SetStdHandle(s.target == 1 ? STD_OUTPUT_HANDLE : STD_ERROR_HANDLE,
                 reinterpret_cast<HANDLE>(_get_osfhandle(s.target)));
#endif
    sys_close(s.saved);
    s.saved = -1;
  }
  sys_close(s.read_fd);
  s.read_fd = -1;
}

// Reads what the pipe holds now (never blocks); 0 when empty.
size_t read_available(Stream& s, char* buf, size_t size) {
  if (s.read_fd < 0) return 0;
#ifdef _WIN32
  DWORD avail = 0;
  if (!PeekNamedPipe(s.read, nullptr, 0, nullptr, &avail, nullptr) || avail == 0) return 0;
  DWORD got = 0;
  if (!ReadFile(s.read, buf, avail < size ? avail : static_cast<DWORD>(size), &got, nullptr)) return 0;
  return got;
#else
  const ssize_t got = read(s.read_fd, buf, size);
  return got > 0 ? static_cast<size_t>(got) : 0;
#endif
}

void local_now(std::tm& tm, int& msec) {
  const auto now = std::chrono::system_clock::now();
  const std::time_t t = std::chrono::system_clock::to_time_t(now);
  msec = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000);
#ifdef _WIN32
  localtime_s(&tm, &t);
#else
  localtime_r(&t, &tm);
#endif
}

void write_line(const Stream& s, const char* text, size_t n) {
  if (!g_file) return;
  std::tm tm{};
  int msec = 0;
  local_now(tm, msec);
  const std::string prefix = line_prefix(tm.tm_hour, tm.tm_min, tm.tm_sec, msec, g_frame.load(), s.error);
  std::fwrite(prefix.data(), 1, prefix.size(), g_file);
  for (size_t i = 0; i < n; i++) {
    if (text[i] != '\r') std::fputc(text[i], g_file);
  }
  std::fputc('\n', g_file);
}

// Splits what arrived into lines for the file (the console gets it unchanged).
void take(Stream& s, const char* data, size_t n) {
  if (s.saved >= 0) sys_write(s.saved, data, n);
  size_t start = 0;
  for (size_t i = 0; i < n; i++) {
    if (data[i] != '\n') continue;
    if (s.partial.empty()) {
      write_line(s, data + start, i - start);
    } else {
      s.partial.append(data + start, i - start);
      write_line(s, s.partial.data(), s.partial.size());
      s.partial.clear();
    }
    start = i + 1;
  }
  s.partial.append(data + start, n - start);
  if (s.partial.size() > 8192) {  // a very long line without its end: write what there is
    write_line(s, s.partial.data(), s.partial.size());
    s.partial.clear();
  }
}

// With g_mu held: copies everything the pipes hold; `partial`: also the starts of lines without their end.
void drain_locked(bool partial) {
  static char buf[1 << 16];
  bool any = false;
  for (Stream& s : g_streams) {
    for (;;) {
      const size_t n = read_available(s, buf, sizeof buf);
      if (n == 0) break;
      take(s, buf, n);
      any = true;
    }
    if (partial && !s.partial.empty()) {
      write_line(s, s.partial.data(), s.partial.size());
      s.partial.clear();
      any = true;
    }
  }
  if (any && g_file) std::fflush(g_file);
}

struct Lock {
  explicit Lock(bool fatal) {
    if (g_mu_owner.load() == std::this_thread::get_id()) return;  // a fatal error inside the log itself
    if (!fatal) {
      g_mu.lock();
      locked = true;
    } else {
      for (int i = 0; i < 500 && !locked; i++) {
        locked = g_mu.try_lock();
        if (!locked) std::this_thread::sleep_for(std::chrono::milliseconds(1));
      }
    }
    if (locked) g_mu_owner.store(std::this_thread::get_id());
  }
  ~Lock() {
    if (!locked) return;
    g_mu_owner.store(std::thread::id{});
    g_mu.unlock();
  }
  bool locked = false;
};

void reader() {
  fzgx::stall::name_this_thread("session log");  // (the stall catcher names it so in its lines)
  for (;;) {
    {
      const fzgx::stall::Block blocked("session log write");
      Lock lock(false);
      drain_locked(false);
    }
    std::unique_lock<std::mutex> lk(g_wake_mu);
    if (g_wake.wait_for(lk, std::chrono::milliseconds(4), [] { return g_stop; })) return;
  }
}

std::string list_entry_name(const fs::directory_entry& de) { return storage::to_utf8(de.path().filename()); }

}  // namespace

bool log_open(const std::string& save_dir) {
  if (g_file) return true;
  std::error_code ec;
  const fs::path dir = (storage::from_utf8(save_dir) / "logs").make_preferred();
  fs::create_directories(dir, ec);
  // the last kKeepLogs sessions: the oldest beyond them go (the logs of the versions before 0.1.9, "fzgx-<stamp>.log",
  // count as older than every "ProjectZero-<stamp>.log")
  std::vector<std::string> names;
  for (const fs::directory_entry& de : fs::directory_iterator(dir, ec)) {
    if (de.is_regular_file(ec)) names.push_back(list_entry_name(de));
  }
  const std::vector<std::string> prefixes = {"fzgx-", "ProjectZero-"};
  for (const std::string& old : oldest_beyond(names, prefixes, kKeepLogs))
    fs::remove(dir / storage::from_utf8(old), ec);
  std::tm tm{};
  int msec = 0;
  local_now(tm, msec);
  const std::string st = stamp(tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
  fs::path path = dir / ("ProjectZero-" + st + ".log");
  for (int n = 2; fs::exists(path, ec) && n < 100; n++)
    path = dir / ("ProjectZero-" + st + "-" + std::to_string(n) + ".log");
#ifdef _WIN32
  g_file = _wfopen(path.c_str(), L"w");  // text mode: CR LF line ends for the system's text editors
#else
  g_file = std::fopen(path.c_str(), "w");
#endif
  if (!g_file) {
    std::fprintf(stderr, "cannot write the session log %s\n", storage::to_utf8(path).c_str());
    return false;
  }
  g_path = storage::to_utf8(path);
  std::fprintf(g_file, "Project Zero %s - session log, started %04d-%02d-%02d %02d:%02d:%02d\n", fzgx_version,
               tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
  std::fprintf(g_file, "time         frame   | standard output, ! standard error (docs/DIAGNOSTICS.md)\n");
  std::fflush(g_file);
  g_capturing = capture(g_streams[0], 1, stdout);
  if (g_capturing && !capture(g_streams[1], 2, stderr)) {
    restore(g_streams[0], stdout);
    g_capturing = false;
  }
  if (g_capturing) {
    g_stop = false;
    g_thread = std::thread(reader);
  } else {
    std::fprintf(g_file, "(the console output could not be captured: only the program's own events are logged)\n");
  }
  std::atexit(log_close);
  return true;
}

void log_set_frame(long frame) {
  // what was written during the frame that ended gets its number (the thread alone could be a few frames late in
  // fast headless runs): a quick look into the pipes, a few microseconds when they are empty
  if (g_capturing) {
    const fzgx::stall::Block blocked("session log write");  // the stall catcher's (docs/DIAGNOSTICS.md "Stalls")
    Lock lock(false);
    drain_locked(false);
  }
  g_frame.store(frame);
}
long log_frame() { return g_frame.load(); }

void log_sync() {
  if (!g_file) return;
  std::fflush(stdout);
  std::fflush(stderr);
  Lock lock(true);
  if (!lock.locked) {
    if (g_file) std::fflush(g_file);
    return;
  }
  drain_locked(true);
}

void log_close() {
  if (!g_file) return;
  if (g_thread.joinable()) {
    {
      std::lock_guard<std::mutex> lk(g_wake_mu);
      g_stop = true;
    }
    g_wake.notify_all();
    g_thread.join();
  }
  {
    Lock lock(false);
    drain_locked(true);
    if (g_capturing) {
      restore(g_streams[0], stdout);
      restore(g_streams[1], stderr);
      g_capturing = false;
    }
    std::fclose(g_file);
    g_file = nullptr;
  }
}

std::string log_path() { return g_path; }

bool log_copy(const std::string& dest) {
  if (!g_file) return false;
  std::fflush(stdout);
  std::fflush(stderr);
  Lock lock(false);
  drain_locked(false);
  std::error_code ec;
  fs::copy_file(storage::from_utf8(g_path), storage::from_utf8(dest), fs::copy_options::overwrite_existing, ec);
  return !ec;
}

}  // namespace fzgx::app::diag
