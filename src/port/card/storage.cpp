// Crash-safe file replacement and INI parsing (see storage.h).
#include "storage.h"

#include <atomic>
#include <cctype>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <mutex>
#include <system_error>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <io.h>
#include <windows.h>
#else
#include <errno.h>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

#include "stall_marker.h"

namespace fs = std::filesystem;

namespace fzgx::port::storage {

namespace {

FILE* open_file(const fs::path& p, bool write) {
#ifdef _WIN32
  return _wfopen(p.c_str(), write ? L"wb" : L"rb");
#else
  return std::fopen(p.c_str(), write ? "wb" : "rb");
#endif
}

bool flush_to_disk(FILE* f) {
  if (std::fflush(f) != 0) return false;
#ifdef _WIN32
  return _commit(_fileno(f)) == 0;
#else
  return fsync(fileno(f)) == 0;
#endif
}

bool replace_file(const fs::path& from, const fs::path& to) {
#ifdef _WIN32
  return MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
  if (std::rename(from.c_str(), to.c_str()) != 0) return false;
  // Make the rename itself durable.
  const fs::path dir = to.has_parent_path() ? to.parent_path() : fs::path(".");
  const int fd = open(dir.c_str(), O_RDONLY);
  if (fd >= 0) {
    fsync(fd);
    close(fd);
  }
  return true;
#endif
}

}  // namespace

// ---- session lock (storage.h) -------------------------------------------------------------------------------------

namespace {
#ifdef _WIN32
HANDLE g_session_lock = INVALID_HANDLE_VALUE;
#else
int g_session_lock = -1;
#endif
}  // namespace

bool hold_session_lock(const fs::path& path) {
  release_session_lock();
#ifdef _WIN32
  // Others may read and delete it, nobody may open it for writing while this handle is open.
  g_session_lock = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
  return g_session_lock != INVALID_HANDLE_VALUE;
#else
  g_session_lock = open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (g_session_lock < 0) return false;
  if (flock(g_session_lock, LOCK_EX | LOCK_NB) != 0) {
    close(g_session_lock);
    g_session_lock = -1;
    return false;
  }
  return true;
#endif
}

void release_session_lock() {
#ifdef _WIN32
  if (g_session_lock != INVALID_HANDLE_VALUE) CloseHandle(g_session_lock);
  g_session_lock = INVALID_HANDLE_VALUE;
#else
  if (g_session_lock >= 0) close(g_session_lock);
  g_session_lock = -1;
#endif
}

bool holding_session_lock() {
#ifdef _WIN32
  return g_session_lock != INVALID_HANDLE_VALUE;
#else
  return g_session_lock >= 0;
#endif
}

bool session_lock_held_elsewhere(const fs::path& path) {
#ifdef _WIN32
  const HANDLE h =
      CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                  nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h != INVALID_HANDLE_VALUE) {
    CloseHandle(h);
    return false;
  }
  return GetLastError() == ERROR_SHARING_VIOLATION;
#else
  const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0) return false;
  const bool held = flock(fd, LOCK_EX | LOCK_NB) != 0 && errno == EWOULDBLOCK;
  close(fd);  // also releases a lock taken just now
  return held;
#endif
}

// ---- deferred durability (storage.h) --------------------------------------------------------------

namespace {

struct Replacement {
  fs::path tmp, target;  // tmp empty: remove target (remove_ordered)
};

// Never destroyed: the worker may still wait on them while static objects are destroyed at exit.
struct Shared {
  std::mutex mutex;
  std::condition_variable cv;  // work queued / queue drained
  std::deque<Replacement> queue;
  bool working = false;  // the worker holds a job outside the queue
  uint64_t seq = 0;
};
Shared& sh() {
  static Shared* s = new Shared;
  return *s;
}
std::atomic<bool> g_deferred{false};
std::atomic<bool> g_started{false};

// Flushes `tmp` to the disk and renames it over `target`; on failure the target stays as it was.
bool finish(const Replacement& r) {
#ifdef _WIN32
  FILE* f = _wfopen(r.tmp.c_str(), L"r+b");
#else
  FILE* f = std::fopen(r.tmp.c_str(), "r+b");
#endif
  bool ok = f != nullptr;
  if (f) {
    ok = flush_to_disk(f);
    ok = std::fclose(f) == 0 && ok;
  }
  ok = ok && replace_file(r.tmp, r.target);
  if (!ok) {
    std::error_code ec;
    fs::remove(r.tmp, ec);
    std::fprintf(stderr, "storage: could not save %s\n", to_utf8(r.target).c_str());
  }
  return ok;
}

void worker() {
  fzgx::stall::name_this_thread("save writer");  // (the stall catcher names it so in its lines)
  Shared& s = sh();
  std::unique_lock<std::mutex> lock(s.mutex);
  for (;;) {
    s.cv.wait(lock, [&s] { return !s.queue.empty(); });
    const Replacement r = s.queue.front();
    s.queue.pop_front();
    s.working = true;
    lock.unlock();
    const fzgx::stall::Block blocked("save file flush to the disk");
    if (r.tmp.empty()) {
      std::error_code ec;
      fs::remove(r.target, ec);
      if (ec) std::fprintf(stderr, "storage: could not remove %s\n", to_utf8(r.target).c_str());
    } else {
      finish(r);
    }
    lock.lock();
    s.working = false;
    s.cv.notify_all();
  }
}

}  // namespace

void set_deferred_durability(bool on) {
  if (!on) wait_pending();
  std::lock_guard<std::mutex> lock(sh().mutex);
  if (on && !g_started.exchange(true)) {
    std::thread(worker).detach();  // lives until the process ends; the exit waits for the queue (below)
    std::atexit(wait_pending);
  }
  g_deferred = on;
}

void wait_pending() {
  if (!g_started.load()) return;
  const fzgx::stall::Block blocked("waiting for saves to reach the disk");  // the stall catcher's (DIAGNOSTICS.md)
  Shared& s = sh();
  std::unique_lock<std::mutex> lock(s.mutex);
  s.cv.wait(lock, [&s] { return s.queue.empty() && !s.working; });
}

bool write_atomic(const fs::path& path, const void* data, size_t size) {
  const bool deferred = g_deferred.load();
  fs::path tmp = path;
  if (deferred) {
    std::lock_guard<std::mutex> lock(sh().mutex);
    tmp += "." + std::to_string(++sh().seq);  // replacements of one file may be queued at the same time
  }
  tmp += kTempSuffix;
  const fzgx::stall::Block blocked("save file write");
  FILE* f = open_file(tmp, true);
  if (!f) return false;
  bool ok = size == 0 || std::fwrite(data, 1, size, f) == size;
  ok = (deferred ? std::fflush(f) == 0 : flush_to_disk(f)) && ok;
  ok = std::fclose(f) == 0 && ok;
  if (ok && deferred) {
    Shared& s = sh();
    std::lock_guard<std::mutex> lock(s.mutex);
    s.queue.push_back({tmp, path});
    s.cv.notify_all();
    return true;
  }
  ok = ok && replace_file(tmp, path);
  if (!ok) {
    std::error_code ec;
    fs::remove(tmp, ec);
  }
  return ok;
}

bool remove_ordered(const fs::path& path) {
  if (g_deferred.load()) {
    Shared& s = sh();
    std::lock_guard<std::mutex> lock(s.mutex);
    s.queue.push_back({fs::path(), path});
    s.cv.notify_all();
    return true;
  }
  std::error_code ec;
  fs::remove(path, ec);
  return !ec;
}

bool write_atomic(const fs::path& path, const std::string& text) {
  return write_atomic(path, text.data(), text.size());
}

bool read_all(const fs::path& path, std::vector<uint8_t>& out) {
  wait_pending();
  out.clear();
  FILE* f = open_file(path, false);
  if (!f) return false;
  uint8_t buf[65536];
  size_t n;
  while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) out.insert(out.end(), buf, buf + n);
  const bool ok = !std::ferror(f);
  std::fclose(f);
  return ok;
}

fs::path from_utf8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

std::string to_utf8(const fs::path& p) {
  const std::u8string u = p.u8string();
  return std::string(u.begin(), u.end());
}

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

std::string trim(const std::string& s) {
  size_t b = 0, e = s.size();
  while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) b++;
  while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) e--;
  return s.substr(b, e - b);
}

std::vector<IniEntry> parse_ini(const std::string& text) {
  std::vector<IniEntry> out;
  std::string section;
  size_t pos = 0;
  while (pos <= text.size()) {
    size_t end = text.find('\n', pos);
    if (end == std::string::npos) end = text.size();
    const std::string line = trim(text.substr(pos, end - pos));
    pos = end + 1;
    if (line.empty() || line[0] == ';' || line[0] == '#') continue;
    if (line[0] == '[') {
      const size_t close = line.find(']');
      section = lower(trim(line.substr(1, close == std::string::npos ? std::string::npos : close - 1)));
      continue;
    }
    const size_t eq = line.find('=');
    if (eq == std::string::npos) continue;
    out.push_back({section, lower(trim(line.substr(0, eq))), trim(line.substr(eq + 1))});
  }
  return out;
}

bool read_ini(const fs::path& path, std::vector<IniEntry>& out) {
  std::vector<uint8_t> bytes;
  if (!read_all(path, bytes)) return false;
  out = parse_ini(std::string(bytes.begin(), bytes.end()));
  return true;
}

}  // namespace fzgx::port::storage
