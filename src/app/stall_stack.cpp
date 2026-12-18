// The stall catcher's Windows pieces (stall.h): the capture of another thread's stack (suspended only while its
// registers and stack are copied) and its walk, the frames' names for the session log line, the threads' CPU time and
// the opening of a thread by its id. Kept apart from stall.cpp so that the unit test (tests/app/test_stall.cpp) checks
// them without the rest of the program.
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
// after windows.h
#include <psapi.h>
#if defined(_M_X64) || defined(__x86_64__)
#include <intrin.h>
#endif
#endif

#include "card/storage.h"
#include "crash_util.h"
#include "stall.h"
#include "stall_marker.h"

namespace fzgx::app::stall {

namespace {

std::string format(const char* fmt, ...)
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((format(printf, 1, 2)))
#endif
    ;
std::string format(const char* fmt, ...) {
  char buf[256];
  va_list ap;
  va_start(ap, fmt);
  std::vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  return buf;
}

// The line names functions short: "fzgx::render::(anonymous namespace)::Backend::wait(int)" -> "render::Backend::wait",
// template arguments and parameters left out ("std::__1::__function::__func<...>::operator()(bool&&)" ->
// "std::function call").
std::string short_function(std::string f) {
  const std::string anon = "(anonymous namespace)::";
  for (size_t at; (at = f.find(anon)) != std::string::npos;) f.erase(at, anon.size());
  // template arguments (balanced <...>; not the "<" / "<<" of an operator name)
  std::string out;
  int depth = 0;
  for (size_t i = 0; i < f.size(); i++) {
    const char ch = f[i];
    if (ch == '<' && !(i >= 8 && f.compare(i - 8, 8, "operator") == 0)) {
      depth++;
    } else if (ch == '>' && depth > 0) {
      depth--;
    } else if (depth == 0) {
      out += ch;
    }
  }
  f = out;
  // the parameters: after "operator()", else from the first "("
  const size_t call = f.find("operator()");
  const size_t paren = call != std::string::npos ? call + 10 : f.find('(');
  if (paren != std::string::npos && paren > 0) f.erase(paren);
  if (f.rfind("std::__1::__function::", 0) == 0) return "std::function call";
  if (f.rfind("std::__1::", 0) == 0) f.erase(5, 5);  // "std::__1::x" -> "std::x"
  if (f.rfind("fzgx::", 0) == 0) f.erase(0, 6);
  return f;
}

// "gfxdrv64.dll" -> "gfxdrv64"
std::string module_short(const std::string& m) {
  const size_t dot = m.rfind('.');
  return dot == std::string::npos || dot == 0 ? m : m.substr(0, dot);
}

// The objects below are made at their first use and never destroyed: the first use can come while the program ends
// (stop() inside exit(): the watchdog writes the line of a look taken just before), and a destructor registered then
// (atexit) would wait for the C runtime's exit lock, which exit() holds while it waits for the watchdog thread.
std::atomic<bool> g_named{false};  // symbolizer() was used (stacks_named_yet)
crash::Symbolizer& symbolizer() {
  static crash::Symbolizer& s = *new crash::Symbolizer;  // the watchdog thread (and the unit test) only
  g_named.store(true, std::memory_order_relaxed);
  return s;
}

// A path as our_module_path compares it: lower case (ASCII), backslashes, no "\\?\" prefix, no trailing backslash.
std::string comparable_path(std::string p) {
  for (char& c : p) c = c == '/' ? '\\' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  if (p.rfind("\\\\?\\", 0) == 0) p.erase(0, 4);
  while (p.size() > 3 && p.back() == '\\') p.pop_back();
  return p;
}

// The program's own folder and the Windows folder (comparable_path; "" when unknown), for our_module.
struct OwnFolders {
  std::string program, windows;
};
const OwnFolders& own_folders() {
  static const OwnFolders& f = *new OwnFolders([] {  // (never destroyed: symbolizer above)
    OwnFolders o;
#ifdef _WIN32
    wchar_t buf[MAX_PATH * 2];
    DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(sizeof buf / sizeof buf[0]));
    if (n > 0 && n < sizeof buf / sizeof buf[0])
      o.program = comparable_path(port::storage::to_utf8(std::filesystem::path(std::wstring(buf, n)).parent_path()));
    n = GetSystemWindowsDirectoryW(buf, static_cast<UINT>(sizeof buf / sizeof buf[0]));
    if (n > 0 && n < sizeof buf / sizeof buf[0])
      o.windows = comparable_path(port::storage::to_utf8(std::filesystem::path(std::wstring(buf, n))));
#endif
    return o;
  }());
  return f;
}

// Whether the module with this full path is ours (our_module_path), remembered per path (the watchdog thread only).
bool our_module(const std::string& path) {
  static std::map<std::string, bool>& known = *new std::map<std::string, bool>;  // (never destroyed: symbolizer)
  const auto it = known.find(path);
  if (it != known.end()) return it->second;
  const OwnFolders& f = own_folders();
  const bool ours = our_module_path(path, f.program, f.windows);
  if (known.size() < 256) known.emplace(path, ours);
  return ours;
}

struct FrameName {
  bool program = false;  // in the program itself
  bool named = false;
  std::string module, text;
};

// A guessed name (the nearest exported function before the address) further away than this is no name: drivers export
// few functions, so the nearest one can be megabytes away from the code that runs.
constexpr uint64_t kFarExport = 0x10000;

FrameName describe_frame(uint64_t address, bool first, bool name_other_programs) {
  // return addresses point after their call: the call is one byte earlier (as in crash reports)
  const crash::CodeAddress a = symbolizer().describe(first ? address : address - 1);
  FrameName f;
  if (a.module == "?") {
    f.module = "?";
    f.text = format("0x%llx", static_cast<unsigned long long>(address));
    return f;
  }
#ifdef _WIN32
  f.program = a.module_base == reinterpret_cast<uint64_t>(GetModuleHandleW(nullptr));
#endif
  if (!name_other_programs && !f.program && !our_module(a.module_path)) {
    // another program's module loaded into ours (an overlay's hook, a Vulkan layer, an antivirus hook): not named
    f.module = kOtherProgramsModule;
    f.text = f.module + format("+0x%llx", static_cast<unsigned long long>(a.offset));
    return f;
  }
  f.module = module_short(a.module);
  f.named = !a.function.empty() && !(a.guessed && !f.program && a.function_offset >= kFarExport);
  if (f.named) {
    f.text = (f.program ? "" : f.module + "!") + short_function(a.function) +
             format("+0x%llx", static_cast<unsigned long long>(a.function_offset));
  } else {
    f.text = f.module + format("+0x%llx", static_cast<unsigned long long>(a.offset));
  }
  return f;
}

}  // namespace

bool our_module_path(const std::string& path, const std::string& program_folder, const std::string& windows_folder) {
  const std::string p = comparable_path(path);
  const std::string program = comparable_path(program_folder), windows = comparable_path(windows_folder);
  const size_t slash = p.rfind('\\');
  if (!program.empty() && slash != std::string::npos && p.compare(0, slash, program) == 0 && slash == program.size())
    return true;  // in the program's folder itself (not in a folder below it)
  return !windows.empty() && p.size() > windows.size() && p.compare(0, windows.size(), windows) == 0 &&
         p[windows.size()] == '\\';
}

// "ntdll!NtWaitForSingleObject+0x14 <- gfxdrv64 (5 frames) <- render::VulkanBackend::begin_frame+0x5a <- ...":
// innermost first; runs of unnamed frames of one module collapsed (a single one as module+offset); at most
// `max_program` frames of the program.
std::string stack_text(const uint64_t* frames, size_t n, int max_program, bool name_other_programs) {
  if (n == 0) return "(no stack)";
  std::string out;
  std::string run_module, run_first;
  int run = 0, program = 0, tokens = 0;
  auto add = [&](const std::string& t) {
    out += (out.empty() ? "" : " <- ") + t;
    tokens++;
  };
  auto flush_run = [&] {
    if (run == 1) add(run_first);
    if (run > 1) add(run_module + " (" + std::to_string(run) + " frames)");
    run = 0;
  };
  size_t i = 0;
  for (; i < n && program < max_program && tokens < 18; i++) {
    const FrameName f = describe_frame(frames[i], i == 0, name_other_programs);
    if (!f.program && !f.named) {
      if (run > 0 && f.module != run_module) flush_run();
      if (run == 0) {
        run_module = f.module;
        run_first = f.text;
      }
      run++;
      continue;
    }
    flush_run();
    add(f.text);
    if (f.program) program++;
  }
  flush_run();
  if (i < n) out += " <- ...";
  return out;
}

std::string frame_text(uint64_t address, bool first, bool name_other_programs) {
  return describe_frame(address, first, name_other_programs).text;
}

bool stacks_named_yet() { return g_named.load(std::memory_order_relaxed); }

std::string stack_text_plain(const uint64_t* frames, size_t n, bool name_other_programs) {
  if (n == 0) return "(no stack)";
#ifdef _WIN32
  // the program's folder and the Windows folder, read now (nothing is kept between calls: our_module's)
  std::string program, windows;
  wchar_t buf[MAX_PATH * 2];
  DWORD len = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(sizeof buf / sizeof buf[0]));
  if (len > 0 && len < sizeof buf / sizeof buf[0])
    program = port::storage::to_utf8(std::filesystem::path(std::wstring(buf, len)).parent_path());
  len = GetSystemWindowsDirectoryW(buf, static_cast<UINT>(sizeof buf / sizeof buf[0]));
  if (len > 0 && len < sizeof buf / sizeof buf[0])
    windows = port::storage::to_utf8(std::filesystem::path(std::wstring(buf, len)));
  const HMODULE exe = GetModuleHandleW(nullptr);
  std::string out;
  size_t i = 0;
  for (; i < n && i < 16; i++) {
    // return addresses point after their call: the call is one byte earlier (as stack_text's offsets)
    const uint64_t at = i == 0 ? frames[i] : frames[i] - 1;
    HMODULE m = nullptr;
    std::string text = format("0x%llx", static_cast<unsigned long long>(frames[i]));
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(at), &m) &&
        m) {
      len = GetModuleFileNameW(m, buf, static_cast<DWORD>(sizeof buf / sizeof buf[0]));
      const std::string path = len > 0 && len < sizeof buf / sizeof buf[0]
                                   ? port::storage::to_utf8(std::filesystem::path(std::wstring(buf, len)))
                                   : "";
      const size_t slash = path.find_last_of("\\/");
      const std::string module = module_short(slash == std::string::npos ? path : path.substr(slash + 1));
      const bool shown = name_other_programs || m == exe || our_module_path(path, program, windows);
      text = (module.empty() ? std::string("?")
              : shown        ? module
                             : std::string(kOtherProgramsModule)) +
             format("+0x%llx", static_cast<unsigned long long>(at - reinterpret_cast<uint64_t>(m)));
    }
    out += (out.empty() ? "" : " <- ") + text;
  }
  if (i < n) out += " <- ...";
  return out;
#else
  (void)frames;
  (void)name_other_programs;
  return format("(%zu frames)", n);
#endif
}

// ---- threads: their CPU time, opening one by its id -----------------------------------------------------------------

namespace {
#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
// The processor's time stamp counter at start_cpu_clock, and the steady clock then: its rate is measured over the time
// since (QueryThreadCycleTime counts in its cycles).
std::atomic<uint64_t> g_tsc0{0};
std::atomic<int64_t> g_ns0{0};

// The time stamp counter and the steady clock read together: the counter between two clock reads, taken when they are
// at most 20 us apart (the thread was not preempted in between: on a busy PC a thread can lose the processor for tens
// of milliseconds between two reads, which would put that much error into the measured rate - 3 % over the 1.2 s of
// the stall_capture test); the clock is the middle of the two. Up to 20 tries, else the closest pair.
void read_tsc_and_ns(uint64_t* tsc, int64_t* ns) {
  int64_t best_gap = INT64_MAX;
  for (int i = 0; i < 20; i++) {
    const int64_t a = fzgx::stall::now_ns();
    const uint64_t t = __rdtsc();
    const int64_t b = fzgx::stall::now_ns();
    if (b - a < best_gap) {
      best_gap = b - a;
      *tsc = t;
      *ns = a + (b - a) / 2;
    }
    if (best_gap <= 20000) return;
  }
}
#endif
}  // namespace

void start_cpu_clock() {
#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
  if (g_ns0.load() != 0) return;
  uint64_t tsc = 0;
  int64_t ns = 0;
  read_tsc_and_ns(&tsc, &ns);
  g_tsc0.store(tsc);
  g_ns0.store(ns != 0 ? ns : 1);
#endif
}

bool thread_cycles(void* thread_handle, uint64_t* cycles) {
#ifdef _WIN32
  ULONG64 c = 0;
  if (!QueryThreadCycleTime(thread_handle ? static_cast<HANDLE>(thread_handle) : GetCurrentThread(), &c)) return false;
  *cycles = c;
  return true;
#else
  (void)thread_handle;
  (void)cycles;
  return false;
#endif
}

double cycles_to_ms(uint64_t cycles) {
#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
  const int64_t ns0 = g_ns0.load();
  if (ns0 == 0) return -1;
  uint64_t tsc = 0;
  int64_t now = 0;
  read_tsc_and_ns(&tsc, &now);
  const int64_t ns = now - ns0;
  if (ns < 1000000 || tsc <= g_tsc0.load()) return -1;  // (under 1 ms since the start: not measured well yet)
  const double per_ns = static_cast<double>(tsc - g_tsc0.load()) / static_cast<double>(ns);
  return static_cast<double>(cycles) / per_ns / 1e6;
#else
  (void)cycles;
  return -1;
#endif
}

uint64_t system_time_now() {
#ifdef _WIN32
  FILETIME f;
  GetSystemTimePreciseAsFileTime(&f);
  return (static_cast<uint64_t>(f.dwHighDateTime) << 32) | f.dwLowDateTime;
#else
  return 0;
#endif
}

void* open_thread(uint64_t id, uint64_t seen) {
#ifdef _WIN32
  if (id == 0) return nullptr;
  HANDLE h =
      OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, static_cast<DWORD>(id));
  if (!h) return nullptr;
  FILETIME create, exit, kernel, user;
  bool ok = GetProcessIdOfThread(h) == GetCurrentProcessId();  // (an id is reused by any program's threads)
  if (ok && seen != 0) {
    // a thread made after the id was read is another thread that reused it (the one it was read for had ended)
    ok = GetThreadTimes(h, &create, &exit, &kernel, &user) &&
         ((static_cast<uint64_t>(create.dwHighDateTime) << 32) | create.dwLowDateTime) <= seen;
  }
  if (!ok) {
    CloseHandle(h);
    return nullptr;
  }
  return h;
#else
  (void)id;
  (void)seen;
  return nullptr;
#endif
}

void close_thread(void* thread_handle) {
#ifdef _WIN32
  if (thread_handle) CloseHandle(static_cast<HANDLE>(thread_handle));
#else
  (void)thread_handle;
#endif
}

// ---- the capture --------------------------------------------------------------------------------------------------

namespace {

#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
constexpr size_t kPage = 4096;
constexpr size_t kStackCopy = 1u << 20;  // as large as a thread's stack (1 MB, the program's default)
constexpr size_t kStackPages = kStackCopy / kPage;
constexpr size_t kStackMargin = 64u << 10;  // zeros after the copy (an unwind reads a little above the last frame)
alignas(64) uint8_t g_stack[kStackCopy + kStackMargin];
PSAPI_WORKING_SET_EX_INFORMATION g_resident[kStackPages];  // which of the stack's pages are in memory
std::mutex g_stack_mu;  // the copy buffer and g_resident (the watchdog thread; the unit test)

// Reads this process's memory without trusting it: false (never a fault) when any of it is not readable - a thread's
// TEB is freed when the thread ends, also while a handle of it is still open.
bool read_memory(const void* at, void* out, size_t size, size_t* got = nullptr) {
  SIZE_T n = 0;
  const bool ok = ReadProcessMemory(GetCurrentProcess(), at, out, size, &n) != FALSE;
  if (got) *got = ok ? size : static_cast<size_t>(n);
  return ok && n == size;
}

// The address of a thread's TEB (its NT_TIB: StackBase, the top of its stack; StackLimit, the lowest committed
// address, which moves down as the stack grows), from NtQueryInformationThread (ThreadBasicInformation). Only read with
// read_memory: the thread may end at any moment.
const void* thread_teb(HANDLE thread) {
  struct BasicInformation {
    LONG exit_status;
    PVOID teb;
    PVOID process_id, thread_id;  // CLIENT_ID
    ULONG_PTR affinity;
    LONG priority, base_priority;
  };
  using Query = LONG(WINAPI*)(HANDLE, int, PVOID, ULONG, PULONG);
  static const Query query = reinterpret_cast<Query>(
      reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationThread")));
  BasicInformation info{};
  if (!query || query(thread, 0 /*ThreadBasicInformation*/, &info, sizeof info, nullptr) < 0) return nullptr;
  return info.teb;
}

// Before the suspend: which of the committed stack pages [limit, top) are in the program's memory (g_resident[i] is
// the page [top - (i+1) pages, top - i pages)). Returns the number of pages known (0: unknown, the query failed).
// Under memory pressure the system takes rarely used pages out (the deep, old frames of a stack too): reading one
// while the thread stands still could keep it suspended for a disk read, during the very stalls being measured.
size_t query_resident(uint64_t top, uint64_t limit) {
  if (top <= limit) return 0;
  const size_t pages = static_cast<size_t>(std::min<uint64_t>((top - limit) / kPage, kStackPages));
  for (size_t i = 0; i < pages; i++) g_resident[i].VirtualAddress = reinterpret_cast<void*>(top - kPage * (i + 1));
  if (pages == 0 ||
      !K32QueryWorkingSetEx(GetCurrentProcess(), g_resident, static_cast<DWORD>(sizeof g_resident[0] * pages)))
    return 0;
  return pages;
}

// The leaf guess (a first frame without unwind data, as ntdll's system call stubs): its stack's top slot is taken as a
// return address only if it points right after a call instruction in a loaded module's code. Overlay hooks,
// trampolines and JIT stubs have no unwind data either; a stale code address left in that slot would make the walk
// unwind a wrong function with wrong registers.
bool after_call(uint64_t ret) {
  if (ret < 16) return false;
  MEMORY_BASIC_INFORMATION mbi{};
  if (!VirtualQuery(reinterpret_cast<const void*>(ret - 1), &mbi, sizeof mbi) || mbi.State != MEM_COMMIT ||
      mbi.Type != MEM_IMAGE)
    return false;
  const DWORD exec = PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
  if (!(mbi.Protect & exec)) return false;
  uint8_t c[8];
  if (!read_memory(reinterpret_cast<const void*>(ret - 8), c, sizeof c)) return false;
  auto before = [&c](int k) { return c[8 - k]; };  // the byte k bytes before `ret`
  if (before(5) == 0xE8) return true;              // call rel32
  // call r/m64 (FF /2): FF, ModRM, an optional SIB byte and a displacement must end exactly at `ret` (a REX prefix
  // before FF changes nothing after it)
  for (int len = 2; len <= 7; len++) {
    if (before(len) != 0xFF) continue;
    const uint8_t modrm = before(len - 1);
    if (((modrm >> 3) & 7) != 2) continue;
    const int mod = modrm >> 6, rm = modrm & 7;
    int size = 2;
    if (mod != 3 && rm == 4) {
      if (len < 3) continue;
      size++;                                                 // SIB
      if (mod == 0 && (before(len - 2) & 7) == 5) size += 4;  // SIB without a base: disp32
    }
    if (mod == 1) size += 1;
    if (mod == 2 || (mod == 0 && rm == 5)) size += 4;  // disp32, or RIP-relative
    if (size == len) return true;
  }
  return false;
}

// The general-purpose registers in the x64 numbering of the unwind data (0 Rax .. 15 R15; 4 is Rsp).
constexpr DWORD64 CONTEXT::* kRegisters[16] = {&CONTEXT::Rax, &CONTEXT::Rcx, &CONTEXT::Rdx, &CONTEXT::Rbx,
                                               &CONTEXT::Rsp, &CONTEXT::Rbp, &CONTEXT::Rsi, &CONTEXT::Rdi,
                                               &CONTEXT::R8,  &CONTEXT::R9,  &CONTEXT::R10, &CONTEXT::R11,
                                               &CONTEXT::R12, &CONTEXT::R13, &CONTEXT::R14, &CONTEXT::R15};

// The walk's reads: 8 bytes inside the copy of the stack and its zero margin, else false (the walk ends there).
struct CopyReader {
  uint64_t lo = 0, hi = 0;  // [lo, hi): the copy and its margin
  bool read(uint64_t at, uint64_t& v) const {
    if (at < lo || at > hi - 8) return false;
    std::memcpy(&v, reinterpret_cast<const void*>(at), 8);
    return true;
  }
};

// x64 unwind data (UNWIND_INFO; Microsoft's "x64 exception handling").
enum UnwindOp : uint8_t {
  kPushNonvol = 0,
  kAllocLarge = 1,
  kAllocSmall = 2,
  kSetFpreg = 3,
  kSaveNonvol = 4,
  kSaveNonvolFar = 5,
  kEpilog = 6,  // version 2: describes the epilogues (not an unwind step; one slot)
  kSpareCode = 7,
  kSaveXmm128 = 8,
  kSaveXmm128Far = 9,
  kPushMachframe = 10,
};
constexpr uint8_t kChainInfo = 0x4;  // UNW_FLAG_CHAININFO: a parent RUNTIME_FUNCTION follows the codes

// The first frame only: when the instruction at Rip is in the function's epilogue (an optional `add rsp, n` or
// `lea rsp, [frame register + n]`, pops of registers, then `ret`), the rest of the epilogue is run on the registers
// (as the system's unwind does): true when it was one. The code is read with read_memory; every stack read inside the
// copy (`stack`). `ok` false: an epilogue whose reads leave the copy.
bool unwind_epilogue(CONTEXT& ctx, const CopyReader& stack, bool& ok) {
  ok = true;
  uint8_t code[32];
  size_t got = 0;
  read_memory(reinterpret_cast<const void*>(ctx.Rip), code, sizeof code, &got);
  if (got < 4) return false;  // (no code to read: not taken as an epilogue)
  // the instructions first (nothing changed until all of them are known)
  size_t pc = 0;
  int64_t add = 0;
  int lea_reg = -1;
  if ((code[0] & 0xF8) == 0x48) {
    if (code[0] == 0x48 && code[1] == 0x81 && code[2] == 0xC4 && got >= 7) {  // add rsp, imm32
      int32_t imm;
      std::memcpy(&imm, code + 3, 4);
      add = imm;
      pc = 7;
    } else if (code[0] == 0x48 && code[1] == 0x83 && code[2] == 0xC4) {  // add rsp, imm8
      add = static_cast<int8_t>(code[3]);
      pc = 4;
    } else if (code[1] == 0x8D && !(code[0] & 0x06) && ((code[2] >> 3) & 7) == 4 && (code[2] & 7) != 4) {
      lea_reg = (code[2] & 7) + (code[0] & 1) * 8;  // lea rsp, [reg + disp8 / disp32]
      if ((code[2] >> 6) == 1) {
        add = static_cast<int8_t>(code[3]);
        pc = 4;
      } else if ((code[2] >> 6) == 2 && got >= 7) {
        int32_t imm;
        std::memcpy(&imm, code + 3, 4);
        add = imm;
        pc = 7;
      } else {
        return false;
      }
    }
  }
  int pops[16];
  int npops = 0;
  for (;;) {
    if (pc >= got) return false;
    int rex = 0;
    if ((code[pc] & 0xF0) == 0x40) rex = code[pc++] & 0xF;
    if (pc >= got) return false;
    const uint8_t op = code[pc];
    if (op >= 0x58 && op <= 0x5F && npops < 16) {
      pops[npops++] = (op - 0x58) + (rex & 1) * 8;
      pc++;
      continue;
    }
    if (op == 0xC3 || (op == 0xF3 && pc + 1 < got && code[pc + 1] == 0xC3)) break;  // ret, rep ret
    return false;
  }
  // it is one: run it on the copy
  uint64_t sp = lea_reg >= 0 ? ctx.*kRegisters[lea_reg] : ctx.Rsp;
  sp += static_cast<uint64_t>(add);
  for (int i = 0; i < npops; i++, sp += 8) {
    uint64_t v;
    if (!stack.read(sp, v)) return ok = false, true;
    ctx.*kRegisters[pops[i]] = v;
  }
  uint64_t ret;
  if (!stack.read(sp, ret)) return ok = false, true;
  ctx.Rip = ret;
  ctx.Rsp = sp + 8;
  return true;
}

// One unwind step of the function `fn` (its unwind codes, then its chained parents'), as the system's
// RtlVirtualUnwind does it but with every stack read inside the copy (the stack pointer, the frame register and the
// values in the copy may be anything: a misread frame, a register that holds something else). `first`: the first
// frame (the instruction pointer itself, which may be in an epilogue). False when a read would leave the copy or the
// unwind data is not understood: the walk ends.
bool unwind_step(uint64_t image_base, const RUNTIME_FUNCTION* fn, CONTEXT& ctx, bool first, const CopyReader& stack) {
  const uint8_t* info = reinterpret_cast<const uint8_t*>(image_base + fn->UnwindData);
  const uint64_t rip = ctx.Rip;
  const uint64_t at = rip - (image_base + fn->BeginAddress);  // the offset in the function (its prologue's)
  // the frame base (the "establisher frame"): the frame register minus its offset once the prologue set it up
  uint64_t frame_base = ctx.Rsp;
  {
    const int reg = info[3] & 0xF;
    const bool chained = (info[0] >> 3) & kChainInfo;
    if (reg != 0) {
      bool set = at >= info[1] || chained;
      for (int i = 0; !set && i < info[2];) {  // in the prologue: is the SET_FPREG code done?
        const uint8_t* c = info + 4 + 2 * i;
        const int op = c[1] & 0xF, op_info = c[1] >> 4;
        if (op == kSetFpreg && c[0] <= at) set = true;
        i += op == kAllocLarge                              ? (op_info == 0 ? 2 : 3)
             : op == kSaveNonvol || op == kSaveXmm128       ? 2
             : op == kSaveNonvolFar || op == kSaveXmm128Far ? 3
                                                            : 1;
      }
      if (set) frame_base = ctx.*kRegisters[reg] - 16u * (info[3] >> 4);
    }
    if (first && !chained && at >= info[1]) {
      bool ok = true;
      if (unwind_epilogue(ctx, stack, ok)) return ok;
    }
  }
  bool machine_frame = false;
  for (int depth = 0;; depth++) {
    if (depth == 32) return false;
    info = reinterpret_cast<const uint8_t*>(image_base + fn->UnwindData);
    const int version = info[0] & 7, flags = info[0] >> 3;
    if (version != 1 && version != 2) return false;
    const uint8_t count = info[2];
    const uint8_t* code = info + 4;
    auto slot = [code](int k) {
      return static_cast<uint64_t>(code[2 * k]) | static_cast<uint64_t>(code[2 * k + 1]) << 8;
    };
    // a code runs when its instruction ran (its offset is the end of that instruction in the prologue); a chained
    // parent's all (the instruction pointer is past its prologue)
    const uint64_t here = depth == 0 ? at : ~0ull;
    for (int i = 0; i < count;) {
      const uint8_t offset = code[2 * i], op = code[2 * i + 1] & 0xF, op_info = code[2 * i + 1] >> 4;
      int slots = 1;
      const bool run = here >= offset;
      uint64_t v = 0;
      switch (op) {
        case kPushNonvol:
          if (run) {
            if (!stack.read(ctx.Rsp, v)) return false;
            ctx.*kRegisters[op_info] = v;
            ctx.Rsp += 8;
          }
          break;
        case kAllocLarge:
          slots = op_info == 0 ? 2 : 3;
          if (run) ctx.Rsp += op_info == 0 ? slot(i + 1) * 8 : (slot(i + 1) | slot(i + 2) << 16);
          break;
        case kAllocSmall:
          if (run) ctx.Rsp += 8u * op_info + 8;
          break;
        case kSetFpreg:
          if (run) ctx.Rsp = ctx.*kRegisters[info[3] & 0xF] - 16u * (info[3] >> 4);
          break;
        case kSaveNonvol:
        case kSaveNonvolFar:
          slots = op == kSaveNonvol ? 2 : 3;
          if (run) {
            const uint64_t off = op == kSaveNonvol ? slot(i + 1) * 8 : (slot(i + 1) | slot(i + 2) << 16);
            if (!stack.read(frame_base + off, v)) return false;
            ctx.*kRegisters[op_info] = v;
          }
          break;
        case kSaveXmm128:  // (the vector registers are not needed for the walk)
          slots = 2;
          break;
        case kSaveXmm128Far:
          slots = 3;
          break;
        case kEpilog:  // (one slot each: llvm-readobj --unwind of Windows 11's ntdll shows them so)
          if (version != 2) return false;
          break;
        case kPushMachframe:
          if (run) {
            // the interrupted context's RIP and RSP (an error code first when op_info is 1)
            if (op_info) ctx.Rsp += 8;
            uint64_t sp = 0;
            if (!stack.read(ctx.Rsp, v) || !stack.read(ctx.Rsp + 24, sp)) return false;
            ctx.Rip = v;
            ctx.Rsp = sp;
            machine_frame = true;
          }
          break;
        default:
          return false;
      }
      i += slots;
    }
    if (!(flags & kChainInfo)) break;
    fn = reinterpret_cast<const RUNTIME_FUNCTION*>(code + 2 * ((count + 1) & ~1));
  }
  if (!machine_frame) {
    uint64_t ret = 0;
    if (!stack.read(ctx.Rsp, ret)) return false;
    ctx.Rip = ret;
    ctx.Rsp += 8;
  }
  return true;
}
#endif  // Windows x64

}  // namespace

size_t capture_stack(void* thread_handle, uint64_t* out, size_t max, CaptureInfo* info) {
  if (info) *info = CaptureInfo{};
#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
  HANDLE h = static_cast<HANDLE>(thread_handle);
  if (!h || max == 0 || GetThreadId(h) == GetCurrentThreadId()) return 0;  // (suspending itself would never end)
  // its TEB: read without trusting it - the thread may end at any moment (a game context's short-lived thread), and
  // Windows frees a thread's TEB when it ends (an open handle keeps the thread object, not its TEB)
  const void* teb = thread_teb(h);
  NT_TIB tib;
  if (!teb || !read_memory(teb, &tib, sizeof tib)) return 0;
  std::lock_guard<std::mutex> lk(g_stack_mu);
  // which pages of its stack are in memory (asked before the suspend: a system call, which may take locks)
  const size_t resident =
      query_resident(reinterpret_cast<uint64_t>(tib.StackBase), reinterpret_cast<uint64_t>(tib.StackLimit));
  CONTEXT ctx;
  std::memset(&ctx, 0, sizeof ctx);
  ctx.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
  size_t copied = 0;
  bool cut = false;
  LARGE_INTEGER t0, t1, freq;
  QueryPerformanceCounter(&t0);
  // ---- the thread stands still from here to ResumeThread: no allocation, no lock, no logging, no symbol lookup, no
  // unwind-table lookup (it may hold the heap's, the loader's, the log's or the function tables' lock). Its memory is
  // read with read_memory only (a system call that fails cleanly: the thread may have ended just before the suspend)
  if (SuspendThread(h) == static_cast<DWORD>(-1)) return 0;  // (an ended thread cannot be suspended)
  bool got = GetThreadContext(h, &ctx) != FALSE;             // (also waits until the thread really stopped)
  // its stack's limits now (the stack may have grown since the first read)
  got = got && read_memory(teb, &tib, sizeof tib);
  // the committed part of its stack only: a function that just lowered the stack pointer may not have touched the
  // stack's guard page below StackLimit yet - touching it from here would take the guard away from the thread's stack
  const uint64_t top = reinterpret_cast<uint64_t>(tib.StackBase);
  const uint64_t limit = reinterpret_cast<uint64_t>(tib.StackLimit);
  if (got && ctx.Rsp >= limit && ctx.Rsp < top && top - ctx.Rsp <= kStackCopy) {
    // from the stack pointer up to the first page that is not in memory (the outer frames above it are left out;
    // pages below the ones asked about were committed since, by the thread itself: in memory)
    uint64_t end = top;
    if (resident > 0) {
      for (size_t i = static_cast<size_t>((top - 1 - ctx.Rsp) / kPage) + 1; i-- > 0;) {
        if (i < resident && !g_resident[i].VirtualAttributes.Valid) {
          end = top - kPage * (i + 1);
          cut = true;
          break;
        }
      }
    }
    if (end > ctx.Rsp) {
      size_t n = 0;
      read_memory(reinterpret_cast<const void*>(ctx.Rsp), g_stack, static_cast<size_t>(end - ctx.Rsp), &n);
      copied = n & ~static_cast<size_t>(7);
    }
  }
  ResumeThread(h);
  // ---- running again
  QueryPerformanceCounter(&t1);
  QueryPerformanceFrequency(&freq);
  if (info) {
    info->suspended_us = static_cast<double>(t1.QuadPart - t0.QuadPart) * 1e6 / static_cast<double>(freq.QuadPart);
    info->stack_bytes = copied;
    info->cut_at_paged_out = cut;
  }
  if (!got) return 0;
  size_t n = 0;
  out[n++] = ctx.Rip;
  if (copied == 0) return n;
  std::memset(g_stack + copied, 0, kStackMargin);
  // the copy stands for the stack: values that point into the copied range (saved frame pointers, the stack pointer)
  // now point into the copy
  const uint64_t lo = ctx.Rsp, hi = ctx.Rsp + copied;
  const uint64_t copy = reinterpret_cast<uint64_t>(g_stack);
  auto moved = [&](uint64_t v) { return v >= lo && v < hi ? v - lo + copy : v; };
  for (size_t i = 0; i + 8 <= copied; i += 8) {
    uint64_t v;
    std::memcpy(&v, g_stack + i, 8);
    if (v >= lo && v < hi) {
      v = moved(v);
      std::memcpy(g_stack + i, &v, 8);
    }
  }
  for (DWORD64 CONTEXT::* r : kRegisters) ctx.*r = moved(ctx.*r);
  // the walk with the unwind tables, on the copy: our own interpreter of the unwind codes (unwind_step), every read
  // inside the copy and its zero margin. (A wrong value - a stale return address, a register that holds something
  // else, a misread frame - ends the walk; the system's RtlVirtualUnwind would read wherever it points.)
  const uint64_t copy_end = copy + copied;
  const CopyReader stack{copy, copy_end + kStackMargin};
  while (n < max) {
    if (ctx.Rsp < copy || ctx.Rsp + 8 > copy_end) break;
    const DWORD64 last_sp = ctx.Rsp;
    DWORD64 image_base = 0;
    PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(ctx.Rip, &image_base, nullptr);
    if (!fn) {
      // no unwind data: a leaf function (the system call stubs of ntdll), whose return address is the top slot - if
      // that is a return address at all; deeper down unknown code: stop
      if (n > 1) break;
      uint64_t ret = 0;
      if (!stack.read(ctx.Rsp, ret) || !after_call(ret)) break;
      ctx.Rip = ret;
      ctx.Rsp += 8;
    } else if (!unwind_step(image_base, fn, ctx, n == 1, stack)) {
      break;
    }
    if (ctx.Rip == 0 || ctx.Rsp <= last_sp) break;
    out[n++] = ctx.Rip;
  }
  return n;
#else
  (void)thread_handle;
  (void)out;
  (void)max;
  return 0;
#endif
}

}  // namespace fzgx::app::stall
