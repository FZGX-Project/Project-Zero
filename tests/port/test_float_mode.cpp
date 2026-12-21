// The console's non-IEEE float mode (FPSCR[NI], src/port/os/os.cpp; docs/FLOATS.md): OSInit switches it on
// for the calling thread and every game thread started afterwards has it. A single- or double-precision result that
// would be a denormal is a zero of the result's sign; a denormal operand is used as it is (no "denormals are zero").
//   test_float_mode        the console's mode after OSInit (ctest float_mode)
//   test_float_mode ieee   with FZGX_IEEE_DENORMALS=1 (ctest float_mode_ieee): the development switch keeps IEEE floats
//   test_float_mode daz    with FZGX_DENORMAL_OPERANDS_ZERO=1 (ctest float_mode_daz): the development switch that also
//                          zeroes denormal operands (MXCSR.DAZ: ARM64's FPCR.FZ, not the console)
// Also (x86-64): the keeper restores the mode right after a present, before the game's post-retrace callback runs
// (a presenter that changes MXCSR, as a driver or an overlay hooked into the present could), not only at the end of
// VIWaitForRetrace; and a game thread that runs on a host thread used again (src/port/os/sched.cpp) starts with a new
// host thread's float state, whatever the game thread before it on that host thread left behind.
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <thread>

#if defined(__x86_64__) || defined(_M_X64)
#include <xmmintrin.h>
#endif

#include "dolphin/os.h"
#include "dolphin/vi.h"
#include "port.h"
#include "vi/vi_port.h"

static int failures = 0;
#define CHECK(cond)                                                                    \
  do {                                                                                 \
    if (!(cond)) {                                                                     \
      std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond);    \
      failures++;                                                                      \
    }                                                                                  \
  } while (0)

static uint32_t bits_of(float f) {
  uint32_t u;
  std::memcpy(&u, &f, sizeof u);
  return u;
}
static uint64_t bits_of(double d) {
  uint64_t u;
  std::memcpy(&u, &d, sizeof u);
  return u;
}
static float float_of(uint32_t u) {
  float f;
  std::memcpy(&f, &u, sizeof f);
  return f;
}

// Operands through volatile, so that the compiler cannot fold the operations: they run with the thread's mode.
static volatile float g_tiny = 1e-20f;          // its square, 1e-40, is a single denormal
static volatile float g_neg_tiny = -1e-20f;
static volatile double g_tiny_d = 1e-160;       // its square is a double denormal
static volatile float g_two_24 = 16777216.0f;
static volatile uint32_t g_denormal_bits = 0x00000100u;  // a single denormal, 2^-141, as a load would bring it

struct Results {
  uint32_t square;         // 1e-20f * 1e-20f
  uint32_t neg_square;     // -1e-20f * 1e-20f
  uint64_t square_d;       // 1e-160 * 1e-160
  uint32_t narrowed;       // (float)(1e-20 * 1e-20): a double result rounded to single precision (frsp)
  uint32_t denormal_in;    // denormal * 2^24: a denormal operand with a normal result
};

static Results compute() {
  Results r;
  r.square = bits_of(g_tiny * g_tiny);
  r.neg_square = bits_of(g_neg_tiny * g_tiny);
  r.square_d = bits_of(g_tiny_d * g_tiny_d);
  r.narrowed = bits_of(static_cast<float>(static_cast<double>(g_tiny) * static_cast<double>(g_tiny)));
  r.denormal_in = bits_of(float_of(g_denormal_bits) * g_two_24);
  return r;
}

static bool g_daz = false;  // FZGX_DENORMAL_OPERANDS_ZERO=1

static void check_console(const Results& r, const char* where) {
  std::printf("%s: square %08x, -square %08x, double square %016llx, narrowed %08x, denormal operand %08x\n", where,
              (unsigned)r.square, (unsigned)r.neg_square, (unsigned long long)r.square_d, (unsigned)r.narrowed,
              (unsigned)r.denormal_in);
  CHECK(r.square == 0x00000000u);      // +0
  CHECK(r.neg_square == 0x80000000u);  // -0: the result's sign
  CHECK(r.square_d == 0);
  CHECK(r.narrowed == 0x00000000u);
  // 2^-141 * 2^24 = 2^-117: the operand was not zeroed (no DAZ); with the development switch it was
  CHECK(r.denormal_in == (g_daz ? 0x00000000u : 0x05000000u));
}

static void check_ieee(const Results& r, const char* where) {
  std::printf("%s (IEEE): square %08x, -square %08x, double square %016llx, narrowed %08x, denormal operand %08x\n",
              where, (unsigned)r.square, (unsigned)r.neg_square, (unsigned long long)r.square_d, (unsigned)r.narrowed,
              (unsigned)r.denormal_in);
  CHECK(r.square != 0 && (r.square & 0x7F800000u) == 0);  // a denormal
  CHECK((r.neg_square & 0x80000000u) != 0 && (r.neg_square & 0x7F800000u) == 0 && (r.neg_square & 0x7FFFFFu) != 0);
  CHECK(r.square_d != 0 && (r.square_d & 0x7FF0000000000000ull) == 0);
  CHECK(r.narrowed != 0 && (r.narrowed & 0x7F800000u) == 0);
  CHECK(r.denormal_in == 0x05000000u);
}

static Results g_thread_results;
static volatile int g_thread_done = 0;

#if defined(__x86_64__) || defined(_M_X64)
static volatile unsigned g_post_retrace_csr = 0;  // MXCSR in the post-retrace callback after a present
static volatile int g_presents = 0;
static void post_retrace(u32) {
  if (g_presents > 0 && g_post_retrace_csr == 0) g_post_retrace_csr = _mm_getcsr() | 0x10000u;  // (bit 16: recorded)
}
#endif

static void* worker(void*) {
  g_thread_results = compute();
  g_thread_done = 1;
  return nullptr;
}

// Waits (host time, at most 10 s) until every host thread started for game threads waits for its next game thread.
[[maybe_unused]] static bool host_threads_waiting() {
  const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  while (std::chrono::steady_clock::now() < end) {
    if (fzgx::port::game_host_threads_waiting() == fzgx::port::game_host_threads_started()) return true;
    std::this_thread::yield();
  }
  return false;
}

#if (defined(__x86_64__) || defined(_M_X64)) && (defined(__GNUC__) || defined(__clang__))
#define FLOAT_STATE_TEST 1
static unsigned short x87_control_word() {
  unsigned short cw;
  __asm__ __volatile__("fnstcw %0" : "=m"(cw));
  return cw;
}
static void set_x87_control_word(unsigned short cw) { __asm__ __volatile__("fldcw %0" : : "m"(cw)); }

struct FloatState {
  unsigned csr;       // MXCSR
  unsigned short cw;  // the x87 control word
};
static FloatState g_dirty_state, g_next_state;
static volatile float g_one = 1.0f;
static volatile int g_dirty_done = 0, g_next_done = 0;

// A game thread that leaves its float state changed: rounding up, denormals-are-zero on, flush-to-zero off, the
// precision flag set; the x87 unit at single precision, rounding toward zero.
static void* dirty_worker(void*) {
  _mm_setcsr((_mm_getcsr() & ~(0x8000u | 0x6000u)) | 0x4000u | 0x0040u);
  volatile float third = g_one / 3.0f;
  (void)third;
  set_x87_control_word(0x0C7F);
  g_dirty_state = FloatState{_mm_getcsr(), x87_control_word()};
  g_dirty_done = 1;
  return nullptr;
}
// The game thread after it on the same host thread: its float state at the start, then the mode's results.
static void* next_worker(void*) {
  g_next_state = FloatState{_mm_getcsr(), x87_control_word()};
  g_thread_results = compute();
  g_next_done = 1;
  return nullptr;
}
#endif

int main(int argc, char** argv) {
  const bool ieee = argc > 1 && std::strcmp(argv[1], "ieee") == 0;
  g_daz = argc > 1 && std::strcmp(argv[1], "daz") == 0;
  fzgx::port::InitOptions opt;
  opt.virtual_time = true;
  opt.headless = true;
  opt.arena_size = 1u << 20;
  fzgx::port::init(opt);

  // before OSInit: the host's IEEE floats (the console sets NI in OSInit)
  check_ieee(compute(), "before OSInit");

  OSInit();
  if (ieee) {
    check_ieee(compute(), "after OSInit, FZGX_IEEE_DENORMALS=1");
  } else {
    check_console(compute(), "after OSInit");
  }

  // a game thread created afterwards computes with the same mode
  static OSThread thread;
  CHECK(OSCreateThread(&thread, worker, nullptr, nullptr, 0, 30, OS_THREAD_ATTR_DETACH));
  OSResumeThread(&thread);
  fzgx::port::wait_until(-1, [] { return g_thread_done == 1; });
  if (ieee) {
    check_ieee(g_thread_results, "game thread, FZGX_IEEE_DENORMALS=1");
  } else {
    check_console(g_thread_results, "game thread");
  }

#ifdef FLOAT_STATE_TEST
  // A game thread on a host thread used again starts with the float state of a new host thread (then the console's
  // mode, as every game thread): nothing of the game thread before it on that host thread carries over.
  {
    FloatState fresh{};
    std::thread([&fresh] { fresh = FloatState{_mm_getcsr(), x87_control_word()}; }).join();
    const unsigned want = (fresh.csr & ~(0x8000u | 0x0040u)) | (ieee ? 0u : 0x8000u) | (g_daz ? 0x0040u : 0u);
    static OSThread dirty, next;
    CHECK(host_threads_waiting());
    CHECK(OSCreateThread(&dirty, dirty_worker, nullptr, nullptr, 0, 30, OS_THREAD_ATTR_DETACH));
    OSResumeThread(&dirty);
    fzgx::port::wait_until(-1, [] { return g_dirty_done == 1; });
    fzgx::port::wait_until(fzgx::port::now() + 1);
    CHECK(OSIsThreadTerminated(&dirty));
    CHECK(host_threads_waiting());
    CHECK(OSCreateThread(&next, next_worker, nullptr, nullptr, 0, 30, OS_THREAD_ATTR_DETACH));
    OSResumeThread(&next);
    fzgx::port::wait_until(-1, [] { return g_next_done == 1; });
    fzgx::port::wait_until(fzgx::port::now() + 1);
    CHECK(OSIsThreadTerminated(&next));
    std::printf(
        "a new host thread: MXCSR %04x, x87 %04x; the game thread before: MXCSR %04x, x87 %04x; the next game "
        "thread on the same host thread: MXCSR %04x (wanted %04x), x87 %04x; %d host thread(s)\n",
        fresh.csr, fresh.cw, g_dirty_state.csr, g_dirty_state.cw, g_next_state.csr, want, g_next_state.cw,
        fzgx::port::game_host_threads_started());
    // one host thread ran all three game threads (each started when the one before had ended and its host waited)
    CHECK(fzgx::port::game_host_threads_started() == 1);
    CHECK(g_dirty_state.csr != want && g_dirty_state.cw != fresh.cw);
    CHECK(g_next_state.csr == want);
    CHECK(g_next_state.cw == fresh.cw);
    if (ieee) {
      check_ieee(g_thread_results, "the next game thread, FZGX_IEEE_DENORMALS=1");
    } else {
      check_console(g_thread_results, "the next game thread");
    }
  }
#endif

#if defined(__x86_64__) || defined(_M_X64)
  // host code that changed the thread's float control (flush to zero off, denormals-are-zero on, rounding up): the
  // once-a-frame keeper restores the console's mode (and leaves IEEE floats alone under FZGX_IEEE_DENORMALS=1)
  const unsigned before = _mm_getcsr();
  _mm_setcsr((before & ~0x8000u) | 0x0040u | 0x4000u);
  fzgx::port::keep_console_float_mode();
  const unsigned after = _mm_getcsr();
  std::printf("keeper: MXCSR %04x -> %04x\n", (before & ~0x8000u) | 0x0040u | 0x4000u, after);
  if (ieee) {
    CHECK(after == ((before & ~0x8000u) | 0x0040u | 0x4000u));
  } else {
    CHECK(after == before);  // with DAZ when the development switch asked for it
    check_console(compute(), "after the keeper");
  }
  _mm_setcsr(before);

  // a present that turns flush-to-zero off (host code hooked into it): the game's post-retrace callback of the same
  // retrace already computes in the console's mode again
  fzgx::port::vi::set_presenter([](bool) {
    _mm_setcsr(_mm_getcsr() & ~0x8000u);
    g_presents = g_presents + 1;
  });
  VISetPostRetraceCallback(post_retrace);
  VIFlush();
  VIWaitForRetrace();
  VISetPostRetraceCallback(nullptr);
  fzgx::port::vi::set_presenter(nullptr);
  const unsigned post = g_post_retrace_csr & 0xFFFFu;
  std::printf("present that clears FTZ: %d present(s), MXCSR in the post-retrace callback %04x\n", (int)g_presents,
              post);
  CHECK(g_presents == 1);
  CHECK((g_post_retrace_csr & 0x10000u) != 0);
  if (ieee) {
    CHECK((post & 0x8000u) == 0);  // (IEEE floats: the keeper leaves them alone)
  } else {
    CHECK((post & 0x8000u) != 0);
  }
  _mm_setcsr(before);
#endif

  if (failures) std::fprintf(stderr, "%d check(s) failed\n", failures);
  return failures ? 1 : 0;
}
