// Development sampling profiler, see profiler.h.
#include "profiler.h"

#include <cstdio>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <thread>
#include <unordered_map>
#include <vector>

namespace fzgx::app {

namespace {

constexpr int kMaxDepth = 48;

struct Sample {
  uint32_t tid;
  uint32_t depth;
  long frame;
  uint64_t pc[kMaxDepth];
};

std::string g_path;
int g_interval_us = 1000;
std::atomic<bool> g_run{false};
std::atomic<long> g_frame{0};
std::thread g_thread;
std::vector<Sample>* g_samples = nullptr;  // preallocated chunks: no allocation while a thread is suspended
std::vector<std::vector<Sample>*> g_chunks;
size_t g_used = 0;
constexpr size_t kChunk = 1 << 14;

Sample* next_slot() {
  if (!g_samples || g_used == g_samples->size()) {
    g_samples = new std::vector<Sample>(kChunk);  // only while no thread is suspended
    g_chunks.push_back(g_samples);
    g_used = 0;
  }
  return &(*g_samples)[g_used];
}

// Walks the stack of a suspended thread with the x64 unwind tables (every module built for Windows
// x64 has them, also mingw/clang code), starting from its captured context.
uint32_t walk(CONTEXT ctx, uint64_t* out) {
  uint32_t n = 0;
  while (n < kMaxDepth && ctx.Rip) {
    out[n++] = ctx.Rip;
    DWORD64 image_base = 0;
    PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(ctx.Rip, &image_base, nullptr);
    if (!fn) {  // leaf function without unwind data: the return address is on top of the stack
      if (n > 1 || !ctx.Rsp) break;  // (deeper down: unknown code, stop rather than guess)
      ctx.Rip = *reinterpret_cast<DWORD64*>(ctx.Rsp);
      ctx.Rsp += 8;
      continue;
    }
    void* handler_data = nullptr;
    DWORD64 establisher = 0;
    RtlVirtualUnwind(UNW_FLAG_NHANDLER, image_base, ctx.Rip, fn, &ctx, &handler_data, &establisher, nullptr);
  }
  return n;
}

void sampler() {
  const DWORD self = GetCurrentThreadId();
  const DWORD pid = GetCurrentProcessId();
  HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
  std::vector<std::pair<DWORD, HANDLE>> threads;
  int refresh = 0;
  while (g_run.load()) {
    if (timer) {
      LARGE_INTEGER due;
      due.QuadPart = -10LL * g_interval_us;
      SetWaitableTimerEx(timer, &due, 0, nullptr, nullptr, nullptr, 0);
      WaitForSingleObject(timer, INFINITE);
    } else {
      Sleep(1);
    }
    if (refresh-- <= 0) {  // the thread list changes rarely
      refresh = 200;
      for (auto& t : threads) CloseHandle(t.second);
      threads.clear();
      HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
      THREADENTRY32 te{};
      te.dwSize = sizeof te;
      if (snap != INVALID_HANDLE_VALUE && Thread32First(snap, &te)) {
        do {
          if (te.th32OwnerProcessID != pid || te.th32ThreadID == self) continue;
          HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, te.th32ThreadID);
          if (h) threads.emplace_back(te.th32ThreadID, h);
        } while (Thread32Next(snap, &te));
      }
      if (snap != INVALID_HANDLE_VALUE) CloseHandle(snap);
    }
    for (auto& [tid, h] : threads) {
      Sample* s = next_slot();
      if (SuspendThread(h) == (DWORD)-1) continue;
      CONTEXT ctx{};
      ctx.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
      if (GetThreadContext(h, &ctx)) {
        s->tid = tid;
        s->frame = g_frame.load(std::memory_order_relaxed);
        s->depth = walk(ctx, s->pc);
        ResumeThread(h);
        g_used++;
      } else {
        ResumeThread(h);
      }
    }
  }
  for (auto& t : threads) CloseHandle(t.second);
  if (timer) CloseHandle(timer);
}

std::string module_of(uint64_t addr, uint64_t& offset) {
  HMODULE m = nullptr;
  if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          reinterpret_cast<LPCWSTR>(addr), &m) ||
      !m) {
    offset = addr;
    return "?";
  }
  char name[MAX_PATH];
  DWORD n = GetModuleFileNameA(m, name, sizeof name);
  std::string s(name, n);
  const size_t slash = s.find_last_of("\\/");
  if (slash != std::string::npos) s = s.substr(slash + 1);
  offset = addr - reinterpret_cast<uint64_t>(m);
  return s;
}

}  // namespace

bool profiler_start(const std::string& path, int interval_us) {
  if (g_run.load()) return true;
  g_path = path;
  g_interval_us = interval_us > 50 ? interval_us : 50;
  g_run = true;
  g_thread = std::thread(sampler);
  std::atexit([] { profiler_stop(); });
  return true;
}

void profiler_set_frame(long frame) { g_frame.store(frame, std::memory_order_relaxed); }

void profiler_stop() {
  if (!g_run.exchange(false)) return;
  if (g_thread.joinable()) g_thread.join();
  std::FILE* f = std::fopen(g_path.c_str(), "w");
  if (!f) {
    std::fprintf(stderr, "profiler: cannot write %s\n", g_path.c_str());
    return;
  }
  // address -> "module+offset" (each address resolved once)
  std::unordered_map<uint64_t, std::string> names;
  size_t total = 0;
  for (std::vector<Sample>* chunk : g_chunks) {
    const size_t used = chunk == g_samples ? g_used : chunk->size();
    for (size_t i = 0; i < used; i++) {
      const Sample& s = (*chunk)[i];
      std::fprintf(f, "s %u %ld", s.tid, s.frame);
      for (uint32_t k = 0; k < s.depth; k++) {
        auto it = names.find(s.pc[k]);
        if (it == names.end()) {
          uint64_t off = 0;
          const std::string mod = module_of(s.pc[k], off);
          char buf[300];
          std::snprintf(buf, sizeof buf, "%s+0x%llx", mod.c_str(), (unsigned long long)off);
          it = names.emplace(s.pc[k], buf).first;
        }
        std::fprintf(f, " %s", it->second.c_str());
      }
      std::fprintf(f, "\n");
      total++;
    }
  }
  std::fclose(f);
  std::fprintf(stderr, "profiler: %zu samples written to %s\n", total, g_path.c_str());
}

}  // namespace fzgx::app

#else

namespace fzgx::app {
bool profiler_start(const std::string&, int) {
  std::fprintf(stderr, "profiler: only available on Windows\n");
  return false;
}
void profiler_stop() {}
void profiler_set_frame(long) {}
}  // namespace fzgx::app

#endif
