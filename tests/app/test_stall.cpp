// The stall catcher's pieces that need no game (src/app/stall.h, src/render/stall_marker.h; docs/DIAGNOSTICS.md
// "Stalls"): the stall markers (nesting, a thread's slot as another thread reads it, the slot freed when its thread
// ends), and the stack capture of another thread: a helper thread sleeps inside a function with a known name and a
// marker; its stack, captured while it sleeps, must name that function, and the thread must have stood still only for
// a short time; a second helper's stack whose top page was taken out of memory must be copied up to that page only
// (its frames below it named, the thread's start in it not read). Then two stacks made to mislead the walk
// (no crash, no read outside the copy): a thread spins in code without unwind data (like a hook or JIT stub) with a
// frame pointer that points at memory nobody may read, and its top stack slot holds (a) a stale code address inside a
// function that uses a frame pointer, not after a call, or (b) a real return address into that function. The first
// version of the walk unwound that function with the bad frame pointer and read the forbidden memory (the program ended
// with a crash report); now (a) is not taken as a return address and (b) ends the walk before the bad frame. Windows
// x64 only for the capture (elsewhere capture_stack returns nothing: that part is skipped).
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <malloc.h>
#include <windows.h>
#else
#include <pthread.h>
#endif

#include "stall.h"
#include "stall_marker.h"

#if defined(_MSC_VER) && !defined(__clang__)
#define TEST_NOINLINE __declspec(noinline)
#else
#define TEST_NOINLINE __attribute__((noinline))
#endif

#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
#define TEST_CAPTURE 1
#include <intrin.h>  // __rdtsc (test 9)

#include <cmath>
#endif

namespace {

int g_failures = 0;

void check(bool ok, const char* what) {
  if (!ok) {
    std::printf("FAILED: %s\n", what);
    g_failures++;
  }
}

std::atomic<bool> g_sleeping{false};
std::atomic<bool> g_wake{false};
std::atomic<uint64_t> g_helper_id{0};

uint64_t thread_id() {
#ifdef _WIN32
  return GetCurrentThreadId();
#else
  // a different number for each running thread, as the program's own (src/app/crash.cpp current_thread_id)
  return static_cast<uint64_t>(reinterpret_cast<uintptr_t>(reinterpret_cast<void*>(pthread_self())));
#endif
}

#ifdef TEST_CAPTURE
std::atomic<uint64_t> g_return_in_frame_function{0};
std::atomic<bool> g_deep_sleeping{false};
std::atomic<uint64_t> g_deep_id{0}, g_deep_stack_top{0};
#endif

}  // namespace

// The helper thread's function (a known name on its stack): sleeps inside a marker until told to end.
extern "C" TEST_NOINLINE void stall_test_sleeper(void) {
  const fzgx::stall::Block blocked("unit test sleep");
  g_sleeping.store(true);
  while (!g_wake.load()) std::this_thread::sleep_for(std::chrono::milliseconds(5));
  g_sleeping.store(false);
}

#ifdef TEST_CAPTURE
// A second helper thread sleeps 24 KB below the top of its stack (a large local array in between), so that the top page
// of its stack holds only the thread's start (the outer frames).
extern "C" TEST_NOINLINE void stall_test_deep_sleeper(void) {
  g_deep_sleeping.store(true);
  while (!g_wake.load()) std::this_thread::sleep_for(std::chrono::milliseconds(5));
  g_deep_sleeping.store(false);
}
extern "C" TEST_NOINLINE void stall_test_deep(int bytes) {
  // (alloca with a size known only at run time: the compiler keeps all of it, every page touched)
  volatile char* pad = static_cast<volatile char*>(alloca(static_cast<size_t>(bytes)));
  for (int i = 0; i < bytes; i += 4096) pad[i] = 1;
  stall_test_deep_sleeper();
  pad[1] = pad[0];
}

// A function with a frame pointer (alloca: its unwind data names RBP as the frame register) that calls another one,
// which remembers its return address (a real return address inside the frame function).
extern "C" TEST_NOINLINE void stall_test_record_return(void) {
  g_return_in_frame_function.store(reinterpret_cast<uint64_t>(__builtin_return_address(0)));
}
extern "C" TEST_NOINLINE int stall_test_frame_function(int n) {
  volatile char* p = static_cast<volatile char*>(alloca(static_cast<size_t>(n)));
  p[0] = 1;
  p[n - 1] = 2;
  stall_test_record_return();
  return p[0] + p[n - 1];
}

namespace {

// A thread that spins in a code stub without unwind data, with RBP = `bad_rbp` and `top_slot` pushed as its top stack
// slot: its stack captured while it spins (the thread is ended after it).
size_t capture_misleading_stack(uint64_t top_slot, uint64_t bad_rbp, uint64_t* frames, size_t max,
                                fzgx::app::stall::CaptureInfo& info) {
  uint8_t* stub = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
  if (!stub) return 0;
  static volatile uint8_t ready;
  ready = 0;
  uint8_t* c = stub;
  auto imm64 = [&c](uint64_t v) {
    std::memcpy(c, &v, 8);
    c += 8;
  };
  *c++ = 0x48, *c++ = 0xBD, imm64(bad_rbp);                             // mov rbp, bad_rbp
  *c++ = 0x48, *c++ = 0xB8, imm64(top_slot);                            // mov rax, top_slot
  *c++ = 0x50;                                                          // push rax
  *c++ = 0x48, *c++ = 0xB9, imm64(reinterpret_cast<uint64_t>(&ready));  // mov rcx, &ready
  *c++ = 0xC6, *c++ = 0x01, *c++ = 0x01;                                // mov byte [rcx], 1
  *c++ = 0xEB, *c++ = 0xFE;                                             // jmp $ (spins)
  FlushInstructionCache(GetCurrentProcess(), stub, 4096);
  DWORD tid = 0;
  HANDLE t = CreateThread(nullptr, 0, reinterpret_cast<LPTHREAD_START_ROUTINE>(reinterpret_cast<void*>(stub)), nullptr,
                          0, &tid);
  size_t n = 0;
  if (t) {
    for (int i = 0; i < 400 && !ready; i++) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    if (ready) n = fzgx::app::stall::capture_stack(t, frames, max, &info);
    TerminateThread(t, 0);
    WaitForSingleObject(t, 5000);
    CloseHandle(t);
  }
  VirtualFree(stub, 0, MEM_RELEASE);
  return n;
}

// A code stub with unwind data registered at run time (RtlAddFunctionTable), to stop a thread in its epilogue:
//   0x00 push rbx; 0x01 sub rsp, 0x20; 0x05 nop; 0x06 add rsp, 0x20; 0x0A pop rbx; 0x0B ret
// unwind codes: ALLOC_SMALL 0x20 at 5, PUSH_NONVOL rbx at 1.
struct EpilogueStub {
  uint8_t* base = nullptr;
  RUNTIME_FUNCTION* table = nullptr;
  bool make() {
    base = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!base) return false;
    const uint8_t code[] = {0x53, 0x48, 0x83, 0xEC, 0x20, 0x90, 0x48, 0x83, 0xC4, 0x20, 0x5B, 0xC3};
    std::memcpy(base, code, sizeof code);
    const uint8_t info[] = {0x01, 0x05, 0x02, 0x00, 0x05, 0x32, 0x01, 0x30};  // version 1, prolog 5, 2 codes
    std::memcpy(base + 0x40, info, sizeof info);
    table = reinterpret_cast<RUNTIME_FUNCTION*>(base + 0x80);
    table->BeginAddress = 0;
    table->EndAddress = sizeof code;
    table->UnwindData = 0x40;
    FlushInstructionCache(GetCurrentProcess(), base, 4096);
    if (RtlAddFunctionTable(table, 1, reinterpret_cast<DWORD64>(base))) return true;
    table = nullptr;
    return false;
  }
  ~EpilogueStub() {
    if (table) RtlDeleteFunctionTable(table);
    if (base) VirtualFree(base, 0, MEM_RELEASE);
  }
};

DWORD WINAPI never_runs(void*) { return 0; }

// A thread created suspended, its registers set to `rip` and a stack holding `slots` (innermost first) and RBP to
// memory nobody may read: its stack captured, then the thread ended.
size_t capture_planted(uint64_t rip, const uint64_t* slots, int nslots, uint64_t* frames, size_t max) {
  DWORD tid = 0;
  HANDLE t = CreateThread(nullptr, 0, never_runs, nullptr, CREATE_SUSPENDED, &tid);
  if (!t) return 0;
  alignas(16) CONTEXT c;
  std::memset(&c, 0, sizeof c);
  c.ContextFlags = CONTEXT_FULL;
  size_t n = 0;
  if (GetThreadContext(t, &c)) {
    const uint64_t sp = (c.Rsp - 0x200) & ~static_cast<uint64_t>(15);
    std::memcpy(reinterpret_cast<void*>(sp), slots, sizeof(uint64_t) * static_cast<size_t>(nslots));
    c.Rip = rip;
    c.Rsp = sp;
    c.Rbp = 0x10;
    if (SetThreadContext(t, &c)) n = fzgx::app::stall::capture_stack(t, frames, max);
  }
  TerminateThread(t, 0);
  WaitForSingleObject(t, 5000);
  CloseHandle(t);
  return n;
}

// A short-lived thread: computes for the given number of microseconds, then ends.
DWORD WINAPI short_lived(void* arg) {
  const auto end = std::chrono::steady_clock::now() + std::chrono::microseconds(reinterpret_cast<intptr_t>(arg));
  while (std::chrono::steady_clock::now() < end) {
  }
  return 0;
}

void spin_us(int us) {
  const auto end = std::chrono::steady_clock::now() + std::chrono::microseconds(us);
  while (std::chrono::steady_clock::now() < end) {
  }
}

}  // namespace
#endif

#ifdef TEST_CAPTURE
// A chain of calls whose stack the capture must walk exactly as the system does (RtlCaptureStackBackTrace, taken by
// the thread itself just before it sleeps): a function with a frame pointer (alloca) and one that keeps values in
// callee-saved registers.
std::atomic<int> g_chain_frames{0};
void* g_chain[32];
std::atomic<bool> g_chain_sleeping{false};
extern "C" TEST_NOINLINE void stall_test_chain_sleeper(void) {
  g_chain_frames.store(RtlCaptureStackBackTrace(0, 32, g_chain, nullptr));
  g_chain_sleeping.store(true);
  while (!g_wake.load()) std::this_thread::sleep_for(std::chrono::milliseconds(5));
}
extern "C" TEST_NOINLINE int stall_test_chain_saves(int a, int b) {
  const int x = a * 3, y = b * 5, z = a + b;  // (kept across the call: callee-saved registers)
  stall_test_chain_sleeper();
  return x + y + z;
}
extern "C" TEST_NOINLINE int stall_test_chain_frame(int n) {
  volatile char* p = static_cast<volatile char*>(alloca(static_cast<size_t>(n)));
  p[0] = 1;
  const int r = stall_test_chain_saves(n, p[0]);
  return r + p[0];
}

// The callback that a module of "another program" (tests/app/stall_foreign.c, built into a folder of its own) calls:
// sleeps until told to end, so that the module is on the thread's stack.
std::atomic<bool> g_foreign_sleeping{false};
extern "C" TEST_NOINLINE void stall_test_foreign_callback(void) {
  g_foreign_sleeping.store(true);
  while (!g_wake.load()) std::this_thread::sleep_for(std::chrono::milliseconds(5));
}
#endif

int main() {
  fzgx::stall::g_thread_id_source.store(&thread_id);
  fzgx::app::stall::start_cpu_clock();

  // 1. markers: nesting on this thread, read as another thread would
  {
    fzgx::stall::Slot* self = fzgx::stall::this_thread_slot();
    check(self != nullptr, "this thread gets a slot");
    check(reinterpret_cast<uintptr_t>(self) % 64 == 0, "a slot has a cache line of its own");
    fzgx::stall::name_this_thread("test main");
    fzgx::stall::SlotCopy c;
    {
      const fzgx::stall::Block outer("outer wait");
      {
        const fzgx::stall::Block inner("inner wait");
        check(self && fzgx::stall::read_slot(*self, c), "a slot can be read");
        check(c.depth == 2 && std::strcmp(c.what[0], "outer wait") == 0 && std::strcmp(c.what[1], "inner wait") == 0,
              "two nested markers, outer first");
        check(c.since_ns[1] >= c.since_ns[0] && c.since_ns[0] > 0, "the markers' times");
        check(c.label && std::strcmp(c.label, "test main") == 0, "the thread's name");
        check(c.thread_id == thread_id(), "the slot carries the thread's id");
      }
      check(self && fzgx::stall::read_slot(*self, c) && c.depth == 1 && std::strcmp(c.what[0], "outer wait") == 0,
            "the inner marker left");
    }
    check(self && fzgx::stall::read_slot(*self, c) && c.depth == 0, "no marker left");
    // deeper than kept: counted, the kept ones unchanged
    {
      const fzgx::stall::Block a("a"), b("b"), d("c"), e("d"), f("e");
      check(self && fzgx::stall::read_slot(*self, c) && c.depth == 5 && std::strcmp(c.what[3], "d") == 0,
            "markers deeper than kMaxDepth are counted");
    }
    check(self && fzgx::stall::read_slot(*self, c) && c.depth == 0, "no marker left after the deep ones");
    // the cost of a marker (entered and left): printed; generous limit (a loaded PC)
    constexpr int kRounds = 200000;
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < kRounds; i++) {
      const fzgx::stall::Block timed("timed marker");
    }
    const double ns = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count() / kRounds;
    std::printf("a marker costs %.1f ns (entered and left)\n", ns);
    check(ns < 2000.0, "a marker costs less than 2 us");
  }

  // 2. another thread: its slot, its stack
  g_wake.store(false);
  std::thread helper([] {
    g_helper_id.store(thread_id());
    stall_test_sleeper();
  });
  for (int i = 0; i < 400 && !g_sleeping.load(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(5));
  check(g_sleeping.load(), "the helper thread sleeps");
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  const uint64_t helper_id = g_helper_id.load();
  {
    bool found = false;
    for (const fzgx::stall::Slot& s : fzgx::stall::g_slots) {
      if (!s.used.load() || s.thread_id.load() != helper_id) continue;
      fzgx::stall::SlotCopy c;
      found = fzgx::stall::read_slot(s, c) && c.depth == 1 && std::strcmp(c.what[0], "unit test sleep") == 0;
    }
    check(found, "the helper thread's marker is seen from this thread");
  }
#ifdef TEST_CAPTURE
  {
    HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE,
                          static_cast<DWORD>(helper_id));
    check(h != nullptr, "the helper thread can be opened");
    uint64_t frames[48];
    fzgx::app::stall::CaptureInfo info;
    const size_t n = h ? fzgx::app::stall::capture_stack(h, frames, 48, &info) : 0;
    // module+offset only (the program's ending lines when no stack was named before): no symbol table used
    check(!fzgx::app::stall::stacks_named_yet(), "no stack named yet");
    const std::string plain = fzgx::app::stall::stack_text_plain(frames, n);
    std::printf("helper thread's stack without names: %s\n", plain.c_str());
    check(plain.find("test_stall+0x") != std::string::npos && plain.find("ntdll+0x") != std::string::npos &&
              plain.find('!') == std::string::npos,
          "the stack without names is module+offset (this program's and the system's modules)");
    check(!fzgx::app::stall::stacks_named_yet(), "stack_text_plain names nothing");
    const std::string text = fzgx::app::stall::stack_text(frames, n, 20);
    check(fzgx::app::stall::stacks_named_yet(), "stack_text names the stack");
    std::printf("helper thread's stack (%zu frames, the thread stood still %.0f us, %zu bytes of stack copied): %s\n",
                n, info.suspended_us, info.stack_bytes, text.c_str());
    check(n >= 3, "the captured stack has frames");
    check(text.find("stall_test_sleeper") != std::string::npos, "the stack names the sleeping function");
    check(info.suspended_us > 0 && info.suspended_us < 50000, "the thread stood still for less than 50 ms");
    check(info.stack_bytes > 0 && !info.cut_at_paged_out, "its stack was copied (all of it in memory)");
    // the first frame is in the system's sleep (a module other than this program's)
    const std::string first = n > 0 ? fzgx::app::stall::frame_text(frames[0], true) : std::string();
    check(first.find('!') != std::string::npos || first.find('+') != std::string::npos,
          "the first frame is named as module+offset or module!function");
    // again (the copy buffer is reused)
    const size_t n2 = h ? fzgx::app::stall::capture_stack(h, frames, 48, &info) : 0;
    check(fzgx::app::stall::stack_text(frames, n2, 20).find("stall_test_sleeper") != std::string::npos,
          "a second capture names it too");
    if (h) CloseHandle(h);
  }
#else
  std::printf("stack capture: not on this system (stall.h: Windows only for now)\n");
#endif
#ifdef TEST_CAPTURE
  // the copy stops at a stack page that is not in memory: the deep helper's top page is taken out of the working
  // set (VirtualUnlock of an unlocked page does that; the next touch brings it back)
  {
    std::thread deep([] {
      g_deep_id.store(thread_id());
      g_deep_stack_top.store(reinterpret_cast<uint64_t>(reinterpret_cast<NT_TIB*>(NtCurrentTeb())->StackBase));
      volatile int bytes = 24 * 1024;
      stall_test_deep(bytes);
    });
    for (int i = 0; i < 400 && !g_deep_sleeping.load(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE,
                          static_cast<DWORD>(g_deep_id.load()));
    check(h != nullptr, "the deep helper thread can be opened");
    VirtualUnlock(reinterpret_cast<void*>(g_deep_stack_top.load() - 4096), 4096);
    uint64_t frames[48];
    fzgx::app::stall::CaptureInfo info;
    const size_t n = h ? fzgx::app::stall::capture_stack(h, frames, 48, &info) : 0;
    const std::string text = fzgx::app::stall::stack_text(frames, n, 20);
    std::printf("deep helper's stack with its top page out of memory (%zu frames, %zu bytes copied, cut: %s): %s\n", n,
                info.stack_bytes, info.cut_at_paged_out ? "yes" : "no", text.c_str());
    check(info.cut_at_paged_out, "the copy stopped at the page that was not in memory");
    check(
        text.find("stall_test_deep_sleeper") != std::string::npos && text.find("stall_test_deep+") != std::string::npos,
        "the frames below that page are walked");
    check(text.find("BaseThreadInitThunk") == std::string::npos, "the thread's start (in that page) is not read");
    g_wake.store(true);
    deep.join();
    if (h) CloseHandle(h);
  }
#endif
  g_wake.store(true);
  helper.join();
  // the helper's slot is free again (its thread ended)
  {
    bool still = false;
    for (const fzgx::stall::Slot& s : fzgx::stall::g_slots) still |= s.used.load() && s.thread_id.load() == helper_id;
    check(!still, "the slot of an ended thread is free");
  }

#ifdef TEST_CAPTURE
  // 3. stacks that would mislead the walk: no crash, no frame from the bad frame pointer
  {
    volatile int size = 64;
    stall_test_frame_function(size);
    const uint64_t ret = g_return_in_frame_function.load();
    DWORD64 base = 0;
    const PRUNTIME_FUNCTION fn = ret ? RtlLookupFunctionEntry(ret, &base, nullptr) : nullptr;
    const uint8_t* unwind = fn ? reinterpret_cast<const uint8_t*>(base + fn->UnwindData) : nullptr;
    check(unwind && (unwind[3] & 0xF) == 5, "the frame function uses RBP as its frame register (test set-up)");
    // memory nobody may read: reserved, never committed
    uint8_t* forbidden = static_cast<uint8_t*>(VirtualAlloc(nullptr, 1 << 20, MEM_RESERVE, PAGE_NOACCESS));
    const uint64_t bad_rbp = reinterpret_cast<uint64_t>(forbidden) + (512 << 10);
    // (a) a stale address inside the frame function past its prologue with no call instruction before it (none of the
    // 7 bytes before it is E8 or FF)
    uint64_t stale = 0;
    if (unwind) {
      const uint64_t begin = base + fn->BeginAddress, end = base + fn->EndAddress;
      for (uint64_t a = begin + unwind[1] + 8; a < end && !stale; a++) {
        bool call_like = false;
        for (int k = 1; k <= 7; k++) {
          const uint8_t b = *reinterpret_cast<const uint8_t*>(a - k);
          call_like |= b == 0xE8 || b == 0xFF;
        }
        if (!call_like && a < ret) stale = a;
      }
    }
    check(stale != 0, "a stale address in the frame function was found (test set-up)");
    uint64_t frames[48];
    fzgx::app::stall::CaptureInfo info;
    if (stale && forbidden) {
      const size_t n = capture_misleading_stack(stale, bad_rbp, frames, 48, info);
      std::printf("(a) a stale code address in the top slot: %zu frame(s)\n", n);
      check(n == 1, "(a) the stale address is not taken as a return address: the walk ends after the first frame");
    }
    if (ret && forbidden) {
      const size_t n = capture_misleading_stack(ret, bad_rbp, frames, 48, info);
      std::printf("(b) a return address with a bad frame pointer: %zu frame(s): %s\n", n,
                  fzgx::app::stall::stack_text(frames, n, 20).c_str());
      check(n == 2 && frames[1] == ret, "(b) the walk takes the return address and ends before the bad frame");
    }
    if (forbidden) VirtualFree(forbidden, 0, MEM_RELEASE);
  }
#endif

  // 4. which modules are ours (shown by name with the privacy setting off): the program's own folder (not a folder
  // below it) and the Windows folder
  {
    using fzgx::app::stall::our_module_path;
    const std::string prog = "C:\\Games\\Project Zero", win = "C:\\Windows";
    check(our_module_path("C:\\Games\\Project Zero\\SDL3.dll", prog, win), "a module next to the program is ours");
    check(our_module_path("c:/games/project zero/ProjectZero.exe", prog, win), "case and slashes do not matter");
    check(!our_module_path("C:\\Games\\Project Zero\\plugins\\x.dll", prog, win),
          "a folder below the program's is not");
    check(!our_module_path("C:\\Games\\Project Zero 2\\x.dll", prog, win), "a folder with a longer name is not");
    check(our_module_path("C:\\Windows\\System32\\ntdll.dll", prog, win), "the system's modules are ours");
    check(our_module_path("C:\\Windows\\System32\\DriverStore\\FileRepository\\gpu_drv.inf_amd64\\gfxdrv64.dll", prog,
                          win),
          "the graphics driver's modules (DriverStore) are ours");
    check(our_module_path("\\\\?\\C:\\Windows\\System32\\user32.dll", prog, win), "a long-path prefix is understood");
    check(!our_module_path("C:\\WindowsApps\\x.dll", prog, win), "a folder that only begins like Windows is not");
    check(!our_module_path("C:\\Program Files\\Example Recorder\\plugins\\capture\\example-hook64.dll", prog,
                           win),
          "an overlay's hook is another program's");
  }

#ifdef TEST_CAPTURE
  // 5. the walk against the system's own (RtlCaptureStackBackTrace taken by the thread): from the sleeping function's
  // caller on, the same return addresses (a frame pointer function, saved registers, the thread's start)
  {
    g_wake.store(false);
    std::thread chain([] {
      volatile int n = 96;
      stall_test_chain_frame(n);
    });
    for (int i = 0; i < 400 && !g_chain_sleeping.load(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE,
                          GetThreadId(chain.native_handle()));
    uint64_t frames[48];
    const size_t n = h ? fzgx::app::stall::capture_stack(h, frames, 48) : 0;
    const int m = g_chain_frames.load();
    size_t at = 0;
    while (at < n && m > 1 && frames[at] != reinterpret_cast<uint64_t>(g_chain[1])) at++;
    int same = 0;
    for (int k = 1; k < m && at + static_cast<size_t>(k - 1) < n; k++) {
      if (frames[at + static_cast<size_t>(k - 1)] != reinterpret_cast<uint64_t>(g_chain[k])) break;
      same++;
    }
    std::printf("walk against RtlCaptureStackBackTrace: %d of %d return addresses the same (%zu frames captured): %s\n",
                same, m - 1, n, fzgx::app::stall::stack_text(frames, n, 20).c_str());
    check(m >= 5 && same == m - 1, "the walk gives the system's return addresses (frame pointer, saved registers)");
    g_wake.store(true);
    chain.join();
    if (h) CloseHandle(h);
  }

  // 6. the first frame in an epilogue (a stub with unwind data): at its `pop rbx` the `add rsp` already ran, so only
  // the epilogue's rest may be run; in its body and at the epilogue's start the prologue's codes give the same frame
  {
    EpilogueStub stub;
    const uint64_t ret = g_return_in_frame_function.load();
    if (stub.make() && ret) {
      const uint64_t b = reinterpret_cast<uint64_t>(stub.base);
      uint64_t frames[8];
      const uint64_t mid[] = {0x1111, ret};  // the saved rbx, the return address
      size_t n = capture_planted(b + 0x0A, mid, 2, frames, 8);
      check(n >= 2 && frames[1] == ret, "(c) in the epilogue after `add rsp`: the return address is found");
      const uint64_t body[] = {0, 0, 0, 0, 0x2222, ret};  // 0x20 bytes of locals, the saved rbx, the return address
      n = capture_planted(b + 0x05, body, 6, frames, 8);
      check(n >= 2 && frames[1] == ret, "(d) in the body: the prologue's codes find the return address");
      n = capture_planted(b + 0x06, body, 6, frames, 8);
      check(n >= 2 && frames[1] == ret, "(e) at the epilogue's start: the return address is found");
    } else {
      check(false, "the epilogue stub was made (test set-up)");
    }
  }

  // 7. a thread that ends right around the capture (F1 of 0.2.1: its TEB is freed when it ends, an open handle does not
  // keep it): never a crash; a thread that has ended gives no frames
  {
    int got = 0, none = 0;
    for (int i = 0; i < 400; i++) {
      DWORD tid = 0;
      HANDLE t = CreateThread(nullptr, 0, short_lived, reinterpret_cast<void*>(static_cast<intptr_t>(i % 40)), 0, &tid);
      if (!t) continue;
      spin_us((i * 37) % 300);
      uint64_t frames[16];
      (fzgx::app::stall::capture_stack(t, frames, 16) > 0 ? got : none)++;
      WaitForSingleObject(t, 5000);
      if (i % 20 == 0) check(fzgx::app::stall::capture_stack(t, frames, 16) == 0, "an ended thread gives no frames");
      CloseHandle(t);
    }
    std::printf("threads that end around the capture: %d captured, %d gone (400 tries, no crash)\n", got, none);
  }

  // 8. opening a thread by its id: not one created after the id was read (a thread that reused the id)
  {
    const uint64_t before = fzgx::app::stall::system_time_now();
    std::this_thread::sleep_for(std::chrono::milliseconds(40));  // (thread creation times may be coarse: 16 ms)
    g_wake.store(false);
    std::atomic<uint64_t> id{0};
    std::thread later([&id] {
      id.store(thread_id());
      while (!g_wake.load()) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    });
    while (id.load() == 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    void* refused = fzgx::app::stall::open_thread(id.load(), before);
    check(refused == nullptr, "a thread created after the id was read is not opened");
    fzgx::app::stall::close_thread(refused);
    void* h = fzgx::app::stall::open_thread(id.load(), fzgx::app::stall::system_time_now());
    check(h != nullptr, "the thread is opened with a time after its creation");
    fzgx::app::stall::close_thread(h);
    g_wake.store(true);
    later.join();
  }

  // 9. the CPU time (QueryThreadCycleTime). (a) cycles_to_ms converts the processor's time stamp counter (the unit
  // QueryThreadCycleTime counts in) at its rate: the counter's count over a measured 100 ms is 100 ms within 1 % and
  // 0.5 ms. This does not depend on the PC's load: the counter runs at a fixed rate whether this thread runs or not,
  // and each reading of it is taken between two reads of the steady clock that are close together (else read again),
  // so that no preemption comes between the counter and the clock.
  {
    auto reading = [](uint64_t& tsc, int64_t& ns) {
      int64_t best = INT64_MAX;
      for (int i = 0; i < 50 && best > 20000; i++) {
        const int64_t a = fzgx::stall::now_ns();
        const uint64_t t = __rdtsc();
        const int64_t b = fzgx::stall::now_ns();
        if (b - a < best) {
          best = b - a;
          tsc = t;
          ns = a + (b - a) / 2;
        }
      }
    };
    uint64_t t0 = 0, t1 = 0;
    int64_t n0 = 0, n1 = 0;
    reading(t0, n0);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    reading(t1, n1);
    const double ms = fzgx::app::stall::cycles_to_ms(t1 - t0);
    const double wall = static_cast<double>(n1 - n0) / 1e6;
    std::printf("the time stamp counter over %.2f ms: %.2f ms\n", wall, ms);
    check(ms > 0 && std::fabs(ms - wall) <= 0.01 * wall + 0.5,
          "cycles_to_ms converts the processor's time stamp counter at its rate");
  }
  // (b) a thread that computes for 300 ms, then (c) sleeps for 200 ms
  {
    std::atomic<int> phase{0};
    std::thread worker([&phase] {
      while (phase.load() == 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
      spin_us(300000);
      phase.store(2);
      while (phase.load() != 3) std::this_thread::sleep_for(std::chrono::milliseconds(1));
      std::this_thread::sleep_for(std::chrono::milliseconds(200));
      phase.store(4);
    });
    HANDLE th = OpenThread(THREAD_QUERY_INFORMATION, FALSE, GetThreadId(worker.native_handle()));
    uint64_t c0 = 0, c1 = 0, c2 = 0;
    FILETIME cr, ex, k0, u0, k1, u1;
    auto ft = [](const FILETIME& f) { return (static_cast<uint64_t>(f.dwHighDateTime) << 32) | f.dwLowDateTime; };
    const int64_t w0 = fzgx::stall::now_ns();
    const bool ok0 = th && fzgx::app::stall::thread_cycles(th, &c0) && GetThreadTimes(th, &cr, &ex, &k0, &u0);
    phase.store(1);
    while (phase.load() < 2) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const bool ok1 = th && fzgx::app::stall::thread_cycles(th, &c1) && GetThreadTimes(th, &cr, &ex, &k1, &u1);
    const double wall = static_cast<double>(fzgx::stall::now_ns() - w0) / 1e6;  // (the time between the readings)
    phase.store(3);
    while (phase.load() < 4) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const bool ok2 = th && fzgx::app::stall::thread_cycles(th, &c2);
    worker.join();
    if (th) CloseHandle(th);
    const double busy = ok0 && ok1 ? fzgx::app::stall::cycles_to_ms(c1 - c0) : -1;
    const double ticks = ok0 && ok1 ? static_cast<double>(ft(k1) + ft(u1) - ft(k0) - ft(u0)) / 1e4 : -1;
    const double asleep = ok1 && ok2 ? fzgx::app::stall::cycles_to_ms(c2 - c1) : -1;
    std::printf(
        "CPU time of 300 ms computing: %.1f ms (GetThreadTimes: %.1f ms; %.1f ms between the readings); of 200 ms "
        "asleep: %.2f ms\n",
        busy, ticks, wall, asleep);
    // A thread cannot compute longer than the time (the 1 % and 1 ms: the rate's measurement, checked in (a)).
    check(busy > 0 && busy <= 1.01 * wall + 1, "the cycle time of a computing thread is not longer than the time");
    // GetThreadTimes counts whole clock ticks of 15.6 ms, each given to the thread that runs when it comes: a sample.
    // A thread that shares the processors with many others (a full ctest run beside builds) is preempted many times
    // and its ticks can be a few off its real time either way, and QueryThreadCycleTime also counts the interrupts
    // served while the thread ran (more of them under load): 291 against 250 ms was seen in a full ctest run, which
    // failed the old bound of 40 ms. The bound: 3 ticks and 15 % of the tick count. The errors this check is for are
    // far outside it: the conversion (a factor; checked to 1 % in (a)), the count of the wrong thread (this one, which
    // sleeps: about 0 ms of 300) and a count that includes sleeping (c).
    const double tolerance = 3 * 15.625 + 0.15 * ticks;
    check(busy > 0 && std::fabs(busy - ticks) <= tolerance,
          "the cycle time of a computing thread agrees with GetThreadTimes (within 3 clock ticks and 15 %)");
    check(asleep >= 0 && asleep < 20, "a sleeping thread has almost no CPU time");
  }

  // 10. a module of another program on the stack: named with the names on, "(another program's module)+offset" off
  {
    HMODULE dll = LoadLibraryA(STALL_FOREIGN_DLL);
    check(dll != nullptr, "the test module of another program loads (" STALL_FOREIGN_DLL ")");
    using Call = int (*)(void (*)(void));
    const Call call =
        dll ? reinterpret_cast<Call>(reinterpret_cast<void*>(GetProcAddress(dll, "stall_foreign_call"))) : nullptr;
    if (call) {
      g_wake.store(false);
      std::thread t([call] { call(&stall_test_foreign_callback); });
      for (int i = 0; i < 400 && !g_foreign_sleeping.load(); i++)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
      HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE,
                            GetThreadId(t.native_handle()));
      uint64_t frames[48];
      const size_t n = h ? fzgx::app::stall::capture_stack(h, frames, 48) : 0;
      const std::string named = fzgx::app::stall::stack_text(frames, n, 20, true);
      const std::string unnamed = fzgx::app::stall::stack_text(frames, n, 20, false);
      std::printf("a module of another program, named: %s\n  not named: %s\n", named.c_str(), unnamed.c_str());
      check(named.find("stall_test_foreign!") != std::string::npos ||
                named.find("stall_test_foreign+") != std::string::npos,
            "with the names on the module is named");
      check(unnamed.find("stall_test_foreign!") == std::string::npos &&
                unnamed.find("stall_test_foreign+") == std::string::npos &&
                unnamed.find(std::string(fzgx::app::stall::kOtherProgramsModule) + "+0x") != std::string::npos,
            "with the names off it is (another program's module)+offset");
      check(unnamed.find("stall_test_foreign_callback") != std::string::npos &&
                (unnamed.find("KERNELBASE!") != std::string::npos || unnamed.find("ntdll!") != std::string::npos),
            "with the names off the program's and the system's frames keep their names");
      const std::string plain_named = fzgx::app::stall::stack_text_plain(frames, n, true);
      const std::string plain_unnamed = fzgx::app::stall::stack_text_plain(frames, n, false);
      check(plain_named.find("stall_test_foreign+0x") != std::string::npos &&
                plain_unnamed.find("stall_test_foreign") == std::string::npos &&
                plain_unnamed.find(std::string(fzgx::app::stall::kOtherProgramsModule) + "+0x") != std::string::npos &&
                plain_unnamed.find("test_stall+0x") != std::string::npos,
            "without names too, another program's module is hidden when the names are off");
      g_wake.store(true);
      t.join();
      if (h) CloseHandle(h);
    }
  }
#endif

  if (g_failures == 0) std::printf("stall: all checks passed\n");
  return g_failures == 0 ? 0 : 1;
}
