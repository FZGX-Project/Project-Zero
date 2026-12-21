// OS API: init, time, arena, interrupts, reports, caches, reset, threads.
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>
#include <mutex>

#if defined(__x86_64__) || defined(_M_X64)
#include <xmmintrin.h>
#endif
#ifdef __APPLE__
#include <sys/sysctl.h>
#endif
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

#include "dolphin/os.h"
#include "os_internal.h"
#include "port.h"

namespace fzgx::port {

namespace {

InitOptions g_options;
std::chrono::steady_clock::time_point g_start;
std::atomic<int64_t> g_virtual_ticks{0};
OSTime g_time_base = 0;  // console_time() at now() == 0

// Days from 1970-01-01 to the given civil date (proleptic Gregorian; month 1-12).
constexpr int64_t days_from_civil(int64_t y, int m, int d) {
  y -= m <= 2;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const int64_t yoe = y - era * 400;
  const int64_t doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
  const int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + doe - 719468;
}

// Civil date of a day count from 1970-01-01 (inverse of days_from_civil).
void civil_from_days(int64_t z, int& y, int& m, int& d) {
  z += 719468;
  const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const int64_t doe = z - era * 146097;
  const int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const int64_t mp = (5 * doy + 2) / 153;
  d = static_cast<int>(doy - (153 * mp + 2) / 5 + 1);
  m = static_cast<int>(mp < 10 ? mp + 3 : mp - 9);
  y = static_cast<int>(yoe + era * 400 + (m <= 2));
}

constexpr int64_t kDays2000 = days_from_civil(2000, 1, 1);

// Seconds since 2000-01-01 00:00 of a local date and time.
constexpr int64_t seconds_since_2000(int y, int mon, int d, int h, int min, int sec) {
  return (days_from_civil(y, mon, d) - kDays2000) * 86400 + h * 3600 + min * 60 + sec;
}

// The host's local wall-clock time as console ticks since 2000-01-01 00:00.
OSTime local_ticks_since_2000() {
  const auto wall = std::chrono::system_clock::now();
  const std::time_t t = std::chrono::system_clock::to_time_t(wall);
  std::tm lt{};
#if defined(_WIN32)
  localtime_s(&lt, &t);
#else
  localtime_r(&t, &lt);
#endif
  const int64_t s = seconds_since_2000(lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday, lt.tm_hour, lt.tm_min, lt.tm_sec);
  int64_t us = std::chrono::duration_cast<std::chrono::microseconds>(wall.time_since_epoch()).count() % 1000000;
  if (us < 0) us += 1000000;
  return OSSecondsToTicks(static_cast<OSTime>(s)) + OSMicrosecondsToTicks(static_cast<OSTime>(us));
}

uint8_t* g_arena_block = nullptr;
uint8_t* g_arena_lo = nullptr;
uint8_t* g_arena_hi = nullptr;
bool g_arena_placed = false;  // FZGX_ARENA_AT: the block is VirtualAlloc's (freed with VirtualFree)

// Development (docs/SETTINGS.md): FZGX_ARENA_AT=<hex address> places the arena (the game's memory: its heaps and their
// cell headers, which hold host pointers, src/game/dol/osalloc.h) at that address instead of where the C heap puts it,
// so that every value the game reads from an address (a read past the end of a heap block, P-301, P-920) is the same in
// every run; two runs at two addresses show such reads (tests/cmake/v081_fix.cmake). Windows only; zeroed like calloc.
// Stops the program when the address cannot be had.
uint8_t* place_arena(size_t bytes) {
  const char* at = std::getenv("FZGX_ARENA_AT");
  if (!at || !*at) return nullptr;
  const uintptr_t want = static_cast<uintptr_t>(std::strtoull(at, nullptr, 16));
#ifdef _WIN32
  void* p = VirtualAlloc(reinterpret_cast<void*>(want), bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
  if (p != reinterpret_cast<void*>(want) || want == 0) {
    std::fprintf(stderr, "FZGX_ARENA_AT=%s: the arena cannot be placed at 0x%llx (VirtualAlloc gave %p, error %lu)\n",
                 at, static_cast<unsigned long long>(want), p, static_cast<unsigned long>(GetLastError()));
    std::exit(1);
  }
  g_arena_placed = true;
  std::printf("arena: at 0x%llx (FZGX_ARENA_AT, development)\n", static_cast<unsigned long long>(want));
  return static_cast<uint8_t*>(p);
#else
  (void)bytes;
  (void)want;
  std::fprintf(stderr, "FZGX_ARENA_AT=%s: only on Windows so far\n", at);
  std::exit(1);
#endif
}

alignas(32) uint8_t g_locked_cache[16 * 1024];

u32 g_sound_mode = OS_SOUND_MODE_STEREO;
u32 g_progressive = 0;
u32 g_reset_code = 0;

}  // namespace

void init(const InitOptions& opt) {
  g_options = opt;
  g_start = std::chrono::steady_clock::now();
  g_virtual_ticks = 0;
  const int* v = kVirtualStartDate;
  g_time_base = opt.virtual_time
                    ? OSSecondsToTicks(static_cast<OSTime>(seconds_since_2000(v[0], v[1], v[2], v[3], v[4], v[5])))
                    : local_ticks_since_2000();
  if (!g_arena_block) {
    g_arena_block = place_arena(opt.arena_size + 64);
    if (!g_arena_block) g_arena_block = static_cast<uint8_t*>(std::calloc(opt.arena_size + 64, 1));
    g_arena_lo = reinterpret_cast<uint8_t*>((reinterpret_cast<uintptr_t>(g_arena_block) + 31) & ~uintptr_t{31});
    g_arena_hi = g_arena_lo + (opt.arena_size & ~31u);
  }
  enter_main_context();
}

void shutdown() {
#ifdef _WIN32
  if (g_arena_placed) {
    VirtualFree(g_arena_block, 0, MEM_RELEASE);
  } else {
    std::free(g_arena_block);
  }
#else
  std::free(g_arena_block);
#endif
  g_arena_placed = false;
  g_arena_block = g_arena_lo = g_arena_hi = nullptr;
}

const InitOptions& options() { return g_options; }

bool virtual_time() { return g_options.virtual_time; }

namespace {
// set_clock_paused: host time spent paused (left out of now()), and the clock's value while it is paused (-1: runs)
std::atomic<int64_t> g_paused_ns{0};
std::atomic<int64_t> g_frozen_ns{-1};

int64_t host_ns_since_start() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - g_start).count();
}
}  // namespace

OSTime now() {
  if (g_options.virtual_time) return g_virtual_ticks.load();
  int64_t ns = g_frozen_ns.load();
  if (ns < 0) ns = host_ns_since_start() - g_paused_ns.load();
  // ticks = ns * 40.5e6 / 1e9 = ns * 81 / 2000 (split to avoid overflow)
  return static_cast<OSTime>((ns / 2000) * 81 + ((ns % 2000) * 81) / 2000);
}

void set_clock_paused(bool paused) {
  static std::mutex m;
  std::lock_guard<std::mutex> lock(m);
  const int64_t frozen = g_frozen_ns.load();
  if (paused && frozen < 0) {
    g_frozen_ns.store(host_ns_since_start() - g_paused_ns.load());
  } else if (!paused && frozen >= 0) {
    // the clock goes on from the value it stopped at: first the new offset, then running again (a reader in between
    // still sees the frozen value)
    g_paused_ns.store(host_ns_since_start() - frozen);
    g_frozen_ns.store(-1);
  }
}

void advance_virtual_time(OSTime ticks) { g_virtual_ticks += ticks; }

OSTime console_time() { return g_time_base + now(); }

namespace {
std::atomic<void (*)(const char*)> g_fatal_hook{nullptr};
std::atomic<bool> g_fatal_running{false};
}  // namespace

void set_fatal_hook(void (*hook)(const char* what)) { g_fatal_hook.store(hook); }

// OSPanic and the not-decompiled stand-ins: the application's hook, once (a fatal error inside it aborts directly).
void run_fatal_hook(const char* what) {
  void (*hook)(const char*) = g_fatal_hook.load();
  if (hook && !g_fatal_running.exchange(true)) hook(what);
}

// ---- the console's non-IEEE float mode (FPSCR[NI]) ----------------------------------------------
//
// The console: OSInit (main.dol 0x8000A3B0) calls PPCSetFpNonIEEEMode (0x8000A0F4, `mtfsb1 29`) at 0x8000A430, and
// every thread computes with it: a new thread's context does not carry an FPSCR of its own (OSInitContext 0x8000BFEC
// leaves its "FPU saved" state bit clear, so __OSLoadFPUContext 0x8000BBAC loads nothing and the thread keeps the
// FPSCR of the FPU's previous owner; OSCreateThread writes `(enable bits & 0xF8) | NI` itself, 0x80010928-0x80010934,
// only when an FPE error handler is installed). With NI, a single- or double-precision result (also of the
// paired-single instructions, frsp and the fused forms) that would be a denormal is a zero of the result's sign;
// denormal operands (only a load of such bits can make one) are used as they are. The Dolphin emulator's model
// (Interpreter_FPUtils.h ForceSingle / ForceDouble, x64FPURoundMode.cpp: FTZ without DAZ) does the same; its
// psq_st (ConvertToSingleFTZ) zeroes a denormal single even without NI.
//
// x86-64: MXCSR.FTZ (results only; DAZ, which would zero denormal operands, stays off). MXCSR belongs to the thread;
// the game's threads are the only ones that get it (the main thread from OSInit on, so its host work - the window,
// the renderer's recording, the menus - computes with it too: denormals mean nothing there). One difference remains,
// too rare to matter: Dolphin's interpreter (from hardware tests) zeroes a single result whose value before the
// rounding to single precision is below 2^-126 even when it rounds up to 2^-126; MXCSR.FTZ decides after the rounding
// (a band of a relative width of 2^-25 below 2^-126; Dolphin's JIT does as the port, docs/FLOATS.md).
namespace {
// FPSCR[NI] is on (OSInit has run). Development switches, for comparisons only: FZGX_IEEE_DENORMALS=1 leaves it off
// (the host's IEEE floats with their denormals, as the port computed before 0.8.1); FZGX_DENORMAL_OPERANDS_ZERO=1 also
// zeroes denormal operands (MXCSR.DAZ, which the console does not do: what ARM64's FPCR.FZ would do, docs/FLOATS.md).
std::atomic<bool> g_console_float_mode{false};
#if defined(__x86_64__) || defined(_M_X64)
constexpr unsigned kMxcsrFtz = 0x8000u, kMxcsrDaz = 0x0040u, kMxcsrRoundingControl = 0x6000u;
std::atomic<unsigned> g_mxcsr_mode{kMxcsrFtz};  // the bits the mode sets (FTZ, + DAZ with the development switch)
#elif defined(__aarch64__)
// ARM64: FPCR.FZ alone zeroes denormal operands as well as results; with FPCR.AH (FEAT_AFP: Apple's M4, A18 and newer)
// it zeroes results only, as the console does. A processor without it zeroes both, which leaves every race the
// original's (docs/FLOATS.md "The non-IEEE mode").
constexpr uint64_t kFpcrAh = uint64_t{1} << 1, kFpcrFz = uint64_t{1} << 24, kFpcrRoundingMode = uint64_t{3} << 22;
std::atomic<uint64_t> g_fpcr_mode{kFpcrFz};  // the bits the mode sets (start_console_float_mode)

// The thread's floating-point control register (FPCR).
uint64_t read_fpcr() {
  uint64_t fpcr;
  __asm__ volatile("mrs %0, fpcr" : "=r"(fpcr));
  return fpcr;
}

// Sets the thread's floating-point control register (FPCR).
void write_fpcr(uint64_t fpcr) { __asm__ volatile("msr fpcr, %0" : : "r"(fpcr)); }

// FPCR.AH exists (FEAT_AFP).
bool has_alternate_float_mode() {
#ifdef __APPLE__
  int have = 0;
  size_t size = sizeof have;
  return sysctlbyname("hw.optional.arm.FEAT_AFP", &have, &size, nullptr, 0) == 0 && have != 0;
#else
  return false;
#endif
}
#endif

void enter_console_float_mode() {
#if defined(__x86_64__) || defined(_M_X64)
  _mm_setcsr((_mm_getcsr() & ~(kMxcsrFtz | kMxcsrDaz)) | g_mxcsr_mode.load(std::memory_order_relaxed));
#elif defined(__aarch64__)
  write_fpcr((read_fpcr() & ~(kFpcrFz | kFpcrAh)) | g_fpcr_mode.load(std::memory_order_relaxed));
#else
#error "the console's non-IEEE float mode (FPSCR[NI]) is not written for this processor yet (docs/FLOATS.md)"
#endif
}
}  // namespace

void enter_console_float_mode_if_on() {
  if (g_console_float_mode.load(std::memory_order_acquire)) enter_console_float_mode();
}

void keep_console_float_mode() {
  if (!g_console_float_mode.load(std::memory_order_acquire)) return;
  if (!current_context()) return;  // (only the game's threads have the console's mode; others keep the host's)
#if defined(__x86_64__) || defined(_M_X64)
  const unsigned csr = _mm_getcsr();
  const unsigned want =
      (csr & ~(kMxcsrFtz | kMxcsrDaz | kMxcsrRoundingControl)) | g_mxcsr_mode.load(std::memory_order_relaxed);
  if (csr == want) return;
  _mm_setcsr(want);
  static std::atomic<int> s_reported{0};
  if (s_reported.fetch_add(1) < 3)
    log("float mode: the thread's MXCSR was %04x after host code, the console's float mode restored (%04x)\n", csr,
        want);
#elif defined(__aarch64__)
  const uint64_t fpcr = read_fpcr();
  const uint64_t want = (fpcr & ~(kFpcrFz | kFpcrAh | kFpcrRoundingMode)) | g_fpcr_mode.load(std::memory_order_relaxed);
  if (fpcr == want) return;
  write_fpcr(want);
  static std::atomic<int> s_reported{0};
  if (s_reported.fetch_add(1) < 3)
    log("float mode: the thread's FPCR was %08llx after host code, the console's float mode restored (%08llx)\n",
        static_cast<unsigned long long>(fpcr), static_cast<unsigned long long>(want));
#endif
}

void start_console_float_mode() {
  const char* ieee = std::getenv("FZGX_IEEE_DENORMALS");
  if (ieee && std::strcmp(ieee, "1") == 0) {
    log("float mode: FZGX_IEEE_DENORMALS=1 (development): IEEE floats with denormals, not the console's float "
        "mode\n");
    return;
  }
#if defined(__x86_64__) || defined(_M_X64)
  const char* daz = std::getenv("FZGX_DENORMAL_OPERANDS_ZERO");
  if (daz && std::strcmp(daz, "1") == 0) {
    g_mxcsr_mode.store(kMxcsrFtz | kMxcsrDaz, std::memory_order_relaxed);
    log("float mode: FZGX_DENORMAL_OPERANDS_ZERO=1 (development): denormal operands are zero too (MXCSR.DAZ)\n");
  }
#elif defined(__aarch64__)
  const char* daz = std::getenv("FZGX_DENORMAL_OPERANDS_ZERO");
  if (daz && std::strcmp(daz, "1") == 0) {
    log("float mode: FZGX_DENORMAL_OPERANDS_ZERO=1 (development): denormal operands are zero too (FPCR.FZ)\n");
  } else if (has_alternate_float_mode()) {
    g_fpcr_mode.store(kFpcrFz | kFpcrAh, std::memory_order_relaxed);
  } else {
    log("float mode: this processor has no FPCR.AH (FEAT_AFP): denormal operands are zero too\n");
  }
#endif
  g_console_float_mode.store(true, std::memory_order_release);
  enter_console_float_mode();
}

}  // namespace fzgx::port

using namespace fzgx::port;

extern "C" {

// ---- time -------------------------------------------------------------------------------------

// In virtual time every clock read by the game costs 1 us: on the console time passes while code
// spins, and loops that poll the clock (the AX frame wait in sound.c, timeouts) depend on that.
static OSTime game_clock_read() {
  if (virtual_time()) advance_virtual_time(OS_TIMER_CLOCK / 1000000);
  return now();
}

// The console clock counts from 2000-01-01 (port.h console_time()).
OSTime OSGetTime(void) { return g_time_base + game_clock_read(); }
OSTick OSGetTick(void) { return static_cast<OSTick>(g_time_base + game_clock_read()); }

// Like the console: `ticks` counts from 2000-01-01 00:00 local time (OSGetTime, or seconds of a memory-card
// time stamp times OS_TIMER_CLOCK); no time zones.
void OSTicksToCalendarTime(OSTime ticks, OSCalendarTime* td) {
  const OSTime per_second = OSSecondsToTicks(OSTime{1});
  OSTime frac = ticks % per_second;
  if (frac < 0) frac += per_second;
  const OSTime us = OSTicksToMicroseconds(frac);
  td->usec = static_cast<int>(us % 1000);
  td->msec = static_cast<int>(us / 1000 % 1000);
  const int64_t secs = (ticks - frac) / per_second;
  int64_t days = secs / 86400, rest = secs % 86400;
  if (rest < 0) {
    days--;
    rest += 86400;
  }
  int y = 0, m = 0, d = 0;
  civil_from_days(kDays2000 + days, y, m, d);
  td->year = y;
  td->mon = m - 1;
  td->mday = d;
  td->yday = static_cast<int>(kDays2000 + days - days_from_civil(y, 1, 1));
  td->wday = static_cast<int>(((kDays2000 + days) % 7 + 11) % 7);  // 1970-01-01 was a Thursday (4)
  td->hour = static_cast<int>(rest / 3600);
  td->min = static_cast<int>(rest / 60 % 60);
  td->sec = static_cast<int>(rest % 60);
}

// ---- init / reports / reset ---------------------------------------------------------------

void OSInit(void) {
  // The platform layer is initialised by the application before the game starts. What remains of the console's
  // OSInit here is its non-IEEE float mode (above): from now on every game thread computes with it.
  start_console_float_mode();
}

void OSVReport(const char* msg, va_list list) {
  std::vfprintf(stdout, msg, list);
  std::fflush(stdout);
}

void OSReport(const char* msg, ...) {
  va_list ap;
  va_start(ap, msg);
  OSVReport(msg, ap);
  va_end(ap);
}

void OSPanic(const char* file, int line, const char* msg, ...) {
  va_list ap;
  va_start(ap, msg);
  char text[512];
  const int n = std::snprintf(text, sizeof text, "PANIC %s:%d: ", file, line);
  std::vsnprintf(text + n, sizeof text - n, msg, ap);
  va_end(ap);
  std::fprintf(stderr, "%s\n", text);
  std::fflush(stderr);
  fzgx::port::run_fatal_hook(text);
  std::abort();
}

void OSResetSystem(int reset, u32 resetCode, BOOL forceMenu) {
  // A console reset restarts the game (or returns to the system menu). The application layer
  // decides; until it registers a handler this ends the program cleanly.
  log("OSResetSystem(%d, 0x%x, %d)\n", reset, resetCode, forceMenu);
  g_reset_code = resetCode;
  std::exit(0);
}

u32 OSGetResetCode(void) { return g_reset_code; }
BOOL OSGetResetSwitchState(void) { return FALSE; }

u32 OSGetSoundMode(void) { return g_sound_mode; }
void OSSetSoundMode(u32 mode) { g_sound_mode = mode ? OS_SOUND_MODE_STEREO : OS_SOUND_MODE_MONO; }
u32 OSGetProgressiveMode(void) { return g_progressive; }
void OSSetProgressiveMode(u32 on) { g_progressive = on ? 1 : 0; }

// ---- arena --------------------------------------------------------------------------------

void* OSGetArenaHi(void) { return g_arena_hi; }
void* OSGetArenaLo(void) { return g_arena_lo; }
void OSSetArenaHi(void* addr) { g_arena_hi = static_cast<uint8_t*>(addr); }
void OSSetArenaLo(void* addr) { g_arena_lo = static_cast<uint8_t*>(addr); }

void* OSAllocFromArenaLo(u32 size, u32 align) {
  const uintptr_t a = align ? align : 1;
  uintptr_t p = (reinterpret_cast<uintptr_t>(g_arena_lo) + a - 1) & ~(a - 1);
  g_arena_lo = reinterpret_cast<uint8_t*>((p + size + a - 1) & ~(a - 1));
  return reinterpret_cast<void*>(p);
}

void* OSAllocFromArenaHi(u32 size, u32 align) {
  const uintptr_t a = align ? align : 1;
  uintptr_t p = (reinterpret_cast<uintptr_t>(g_arena_hi) & ~(a - 1)) - size;
  p &= ~(a - 1);
  g_arena_hi = reinterpret_cast<uint8_t*>(p);
  return reinterpret_cast<void*>(p);
}

u32 OSGetPhysicalMemSize(void) { return 24u << 20; }
u32 OSGetConsoleSimulatedMemSize(void) { return 24u << 20; }

// ---- interrupts -----------------------------------------------------------------------------

BOOL OSDisableInterrupts(void) { return set_interrupts(false) ? TRUE : FALSE; }

BOOL OSEnableInterrupts(void) {
  const bool old = set_interrupts(true);
  safe_point();
  return old ? TRUE : FALSE;
}

BOOL OSRestoreInterrupts(BOOL level) {
  const bool old = set_interrupts(level != FALSE);
  if (level) safe_point();
  return old ? TRUE : FALSE;
}

// ---- caches ---------------------------------------------------------------------------------

void DCFlushRange(void*, u32) {}
void DCFlushRangeNoSync(void*, u32) {}
void DCStoreRange(void*, u32) {}
void DCInvalidateRange(void*, u32) {}
void ICInvalidateRange(void*, u32) {}
void LCEnable(void) {}
void LCDisable(void) {}
void* LCGetBase(void) { return g_locked_cache; }

u32 LCLoadBlocks(void* destTag, void* srcAddr, u32 numBlocks) {
  std::memmove(destTag, srcAddr, (numBlocks ? numBlocks : 128u) * 32u);
  return 0;
}

u32 LCStoreBlocks(void* destAddr, void* srcTag, u32 numBlocks) {
  std::memmove(destAddr, srcTag, (numBlocks ? numBlocks : 128u) * 32u);
  return 0;
}

void LCQueueWait(u32) {}

// ---- threads ----------------------------------------------------------------------------------

static_assert(sizeof(OSThread) >= sizeof(void*), "OSThread must hold a pointer");

static Context*& context_of(OSThread* t) { return *reinterpret_cast<Context**>(t->opaque); }

BOOL OSCreateThread(OSThread* thread, void* (*func)(void*), void* param, void*, u32, OSPriority priority, u16 attr) {
  if (priority < OS_PRIORITY_MIN || priority > OS_PRIORITY_MAX) return FALSE;
  // The game re-creates its worker in the same OSThread every time it finished; release the old one.
  if (Context* old = context_of(thread); old && old->state == Context::Done) {
    unregister_context(old);
    delete old;
  }
  std::memset(thread, 0, sizeof *thread);
  Context* c = new Context;
  c->priority = priority;
  c->func = func;
  c->arg = param;
  c->detached = (attr & OS_THREAD_ATTR_DETACH) != 0;
  context_of(thread) = c;
  register_context(c);
  return TRUE;
}

s32 OSResumeThread(OSThread* thread) {
  Context* c = context_of(thread);
  if (!c || c->state != Context::New) return 0;
  start_game_thread(c);
  make_ready(c);
  safe_point();  // a higher-priority thread starts right away
  return 1;
}

void OSCancelThread(OSThread* thread) {
  // Threads cannot be killed safely on the host. The game only cancels its background worker
  // after setting a "stop" flag the worker checks; wait for it to finish.
  Context* c = context_of(thread);
  if (!c) return;
  c->cancel_requested = true;
  if (c->state != Context::Done && c->state != Context::New) block_on_context(c);
}

BOOL OSIsThreadTerminated(OSThread* thread) {
  safe_point();
  Context* c = context_of(thread);
  return (!c || c->state == Context::Done) ? TRUE : FALSE;
}

OSThread* OSGetCurrentThread(void) { return nullptr; }

// ---- modules: the menu modules are linked into the executable -----------------------------------

BOOL OSLink(OSModuleInfo*, void*) { return TRUE; }
BOOL OSLinkFixed(OSModuleInfo*, void*) { return TRUE; }
BOOL OSUnlink(OSModuleInfo*) { return TRUE; }
void OSSetStringTable(const void*) {}

static void* g_save_region_start = nullptr;
static void* g_save_region_end = nullptr;
void OSSetSaveRegion(void* start, void* end) {
  g_save_region_start = start;
  g_save_region_end = end;
}
void OSGetSaveRegion(void** start, void** end) {
  *start = g_save_region_start;
  *end = g_save_region_end;
}

// ---- system font --------------------------------------------------------------------------------
// The console's font lives in the IPL ROM, which the port does not have. The game uses it only for the disc error
// screens of main.dol (dvderr_init renders the glyphs at start-up, dvderr_check draws them), and those never appear:
// the port's DVDGetDriveStatus (src/port/dvd/dvd.cpp) never reports a cover, disc or drive problem, so the empty
// glyphs below are never drawn. A data file that cannot be read is not shown as the console's error text either:
// dvderr_read then waits for good and the watchdog writes a hang report (docs/DIAGNOSTICS.md).
u16 OSGetFontEncode(void) { return OS_FONT_ENCODE_ANSI; }
u32 OSLoadFont(void*, void*) { return 0; }
const char* OSGetFontTexel(const char* string, void*, s32, s32, s32* width) {
  if (width) *width = 0;
  return (string && *string) ? string + 1 : string;
}

// The report of a game function that is not decompiled (game.h); no game code calls it: every function is
// decompiled.
void fzgx_not_decompiled(const char* name, const char* module, unsigned address) {
  char text[256];
  std::snprintf(text, sizeof text, "not decompiled yet: %s (%s 0x%08X)", name, module, address);
  std::fprintf(stderr, "%s\n", text);
  std::fflush(stderr);
  fzgx::port::run_fatal_hook(text);
  std::abort();
}

}  // extern "C"
