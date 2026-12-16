// Stall markers (docs/DIAGNOSTICS.md "Stalls"). A marker is a scoped object put around a call that can block the
// thread that makes it - a GPU fence wait, a swapchain call, a file read, the window event pump:
//
//   {
//     const fzgx::stall::Block blocked("vk fence wait");
//     vkWaitForFences(...);
//   }
//
// While the call runs, the stall catcher (src/app/stall.h, run by the watchdog thread of src/app/crash.cpp) can see
// "this thread is blocked in <what>, since <time>", so the line it writes when the game is late with a picture says
// what the game thread waits for. A marker costs a few nanoseconds: one thread-local slot, one clock read and a few
// plain stores. Nothing is allocated, locked or logged, and nothing the game sees changes.
//
// Markers nest (a disc read inside a music read): each thread keeps its innermost kMaxDepth markers. The text must be
// a string that lives as long as the program (a literal). The header lives in src/render because that is the one
// source folder that the platform layer (src/port), the renderer (src/render) and the application (src/app) all
// include; it has no .cpp file, so any program that includes it links without anything else (test_hold_baton, a
// development switch at the end, is defined in the platform layer and only called by the application).
//
// How the catcher reads a slot without a lock: each slot is written by its own thread only, with a sequence counter
// around the writes (odd while writing); a reader copies the slot and takes the copy only when the counter was even
// and did not change meanwhile (a "seqlock"). On x86-64 the writes are plain stores.
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>

namespace fzgx::stall {

constexpr int kMaxSlots = 64;  // threads that hold a slot at the same time (a slot is freed when its thread ends)
constexpr int kMaxDepth = 4;   // nested markers kept per thread (deeper ones are counted, not kept)

// The markers of one thread. Written by that thread only (a cache line of its own: threads never share one).
struct alignas(64) Slot {
  std::atomic<uint32_t> seq{0};  // odd while the owner writes
  std::atomic<int> depth{0};     // markers entered and not left (may exceed kMaxDepth)
  std::atomic<const char*> what[kMaxDepth] = {};
  std::atomic<int64_t> since_ns[kMaxDepth] = {};  // now_ns() when the marker was entered
  std::atomic<uint64_t> thread_id{0};             // the system's thread id (0: unknown, see set_thread_id_source)
  std::atomic<const char*> label{nullptr};        // a name for the thread ("GL presenter"), or nullptr
  std::atomic<bool> used{false};
};

inline Slot g_slots[kMaxSlots];
// The application installs the system's "current thread id" function here at start-up (crash::install): the slots of
// threads that start using markers afterwards carry their thread id, so the catcher can match a slot to the thread it
// samples. Without it (tools, unit tests) the ids stay 0.
inline std::atomic<uint64_t (*)()> g_thread_id_source{nullptr};

// The clock of the markers (steady, nanoseconds; the same as std::chrono::steady_clock).
inline int64_t now_ns() noexcept {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

inline Slot* claim_slot() noexcept {
  for (Slot& s : g_slots) {
    bool expected = false;
    if (!s.used.load(std::memory_order_relaxed) &&
        s.used.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
      s.depth.store(0, std::memory_order_relaxed);
      s.label.store(nullptr, std::memory_order_relaxed);
      uint64_t (*id)() = g_thread_id_source.load(std::memory_order_acquire);
      s.thread_id.store(id ? id() : 0, std::memory_order_release);
      return &s;
    }
  }
  return nullptr;  // all taken: this thread's markers are not seen
}

// The slot of the calling thread (claimed at its first marker, freed when the thread ends); nullptr when all are taken,
// and after the thread's thread-local objects were destroyed (markers in the program's end handlers, which run after
// the main thread's: the freed slot may belong to another thread by then).
inline Slot* this_thread_slot() noexcept {
  struct Owner {
    Slot* slot = nullptr;
    bool ended = false;
    ~Owner() {
      if (slot) {
        slot->thread_id.store(0, std::memory_order_relaxed);
        slot->depth.store(0, std::memory_order_relaxed);
        slot->used.store(false, std::memory_order_release);
      }
      slot = nullptr;
      ended = true;
    }
  };
  thread_local Owner owner;
  if (!owner.slot && !owner.ended) owner.slot = claim_slot();
  return owner.slot;
}

// Names the calling thread for the catcher's lines ("GL presenter", "save writer"); `label` must live for good.
// Also (re)reads the thread id (for a thread that used a marker before the id source was installed).
inline void name_this_thread(const char* label) noexcept {
  if (Slot* s = this_thread_slot()) {
    s->label.store(label, std::memory_order_relaxed);
    if (uint64_t (*id)() = g_thread_id_source.load(std::memory_order_acquire)) {
      s->thread_id.store(id(), std::memory_order_release);
    }
  }
}

// The scoped marker. `what` is a short plain description of the blocking call ("vk fence wait", "disc file read").
// Development: a build with the compile definition FZGX_STALL_MARKERS_OFF has empty markers, to measure what they
// cost (vk_guard's perf runs of a build with and one without them; docs/DIAGNOSTICS.md "Stalls", "Cost").
#ifdef FZGX_STALL_MARKERS_OFF
class Block {
 public:
  explicit Block(const char*) noexcept {}
  Block(const Block&) = delete;
  Block& operator=(const Block&) = delete;
};
#else
class Block {
 public:
  explicit Block(const char* what) noexcept : slot_(this_thread_slot()) {
    if (!slot_) return;
    const int64_t t = now_ns();
    const int d = slot_->depth.load(std::memory_order_relaxed);
    const uint32_t q = slot_->seq.load(std::memory_order_relaxed);
    slot_->seq.store(q + 1, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
    if (d >= 0 && d < kMaxDepth) {
      slot_->what[d].store(what, std::memory_order_relaxed);
      slot_->since_ns[d].store(t, std::memory_order_relaxed);
    }
    slot_->depth.store(d + 1, std::memory_order_relaxed);
    slot_->seq.store(q + 2, std::memory_order_release);
  }
  ~Block() {
    if (!slot_) return;
    const int d = slot_->depth.load(std::memory_order_relaxed);
    const uint32_t q = slot_->seq.load(std::memory_order_relaxed);
    slot_->seq.store(q + 1, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
    slot_->depth.store(d > 0 ? d - 1 : 0, std::memory_order_relaxed);
    slot_->seq.store(q + 2, std::memory_order_release);
  }
  Block(const Block&) = delete;
  Block& operator=(const Block&) = delete;

 private:
  Slot* slot_;
};
#endif

// A consistent copy of a slot (the catcher's side).
struct SlotCopy {
  int depth = 0;  // markers entered and not left; what[] / since_ns[] hold the first min(depth, kMaxDepth)
  const char* what[kMaxDepth] = {};
  int64_t since_ns[kMaxDepth] = {};
  uint64_t thread_id = 0;
  const char* label = nullptr;
};

// Copies `s`; false when its thread kept writing (or a slot in the middle of a write: never call this while the
// slot's thread is suspended - copy before suspending or after resuming).
inline bool read_slot(const Slot& s, SlotCopy& out) noexcept {
  for (int tries = 0; tries < 1000; tries++) {
    const uint32_t q1 = s.seq.load(std::memory_order_acquire);
    if (q1 & 1u) continue;
    out.depth = s.depth.load(std::memory_order_relaxed);
    for (int i = 0; i < kMaxDepth; i++) {
      out.what[i] = s.what[i].load(std::memory_order_relaxed);
      out.since_ns[i] = s.since_ns[i].load(std::memory_order_relaxed);
    }
    out.thread_id = s.thread_id.load(std::memory_order_relaxed);
    out.label = s.label.load(std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_acquire);
    if (s.seq.load(std::memory_order_relaxed) == q1) return true;
  }
  return false;
}

// Markers the catcher treats specially (compared by address: one definition for the whole program).
// The in-game menu is open: the game is paused on purpose (main.cpp, around the menu's loop) - not a stall.
inline constexpr char kInGameMenu[] = "in-game menu (the game is paused)";
// A problem report (F12) reads the screen and copies its buffers on the game thread (problem_report.cpp).
inline constexpr char kProblemReport[] = "problem report (reading the picture and the buffers)";
// A game context waits for the baton (src/port/os/sched.cpp: one game context runs game code at a time) while another
// one runs: the catcher then also names and samples the thread that holds it (g_baton_thread below).
inline constexpr char kBatonWait[] = "game baton wait (another game context runs game code)";

// Who holds the baton, published by sched.cpp at every hand-over (only read by the catcher, never by the game): the
// system's thread id of the host thread of the context that holds it (0: nobody, or a context whose thread has not
// taken it yet) and that context's console priority (-1: nobody).
inline std::atomic<uint64_t> g_baton_thread{0};
inline std::atomic<int> g_baton_priority{-1};

// Development (FZGX_TEST_STALL=<ms>@<frame>:baton, stall.h; defined in src/port/os/sched.cpp): a game context of the
// highest priority on a new host thread ("test baton holder") becomes ready and keeps the baton for `milliseconds`
// once it has it (asleep inside a marker), so that the game thread waits for it in kBatonWait. Call from game code's
// thread (a game context).
void test_hold_baton(int milliseconds);

// Development (FZGX_TEST_STALL=<ms>@<frame>:idle, stall.h; defined in src/port/os/sched.cpp): the calling thread's next
// idle wait in the scheduler (the game thread's wait for the display's retrace) stands still for `milliseconds` in
// fzgx_test_idle_freeze with the scheduler's lock held - no game context runs and no retrace comes meanwhile - and the
// time counts as the scheduler's idle time as it passes, as the idle loop's own sleeps do: what the stall catcher sees
// when the whole program or the PC stands still while the game waits for the display. Call from a game thread.
void test_freeze_idle(int milliseconds);

}  // namespace fzgx::stall
