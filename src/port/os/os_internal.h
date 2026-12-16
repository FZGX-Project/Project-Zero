// Scheduler internals shared by the os/ sources.
#pragma once

#include <condition_variable>
#include <functional>

#include "dolphin/os.h"

namespace fzgx::port {

struct Context {
  enum State { New, Ready, Running, Blocked, Done };
  State state = New;
  int priority = 16;               // 0 = highest, 31 = lowest (console semantics)
  OSTime wait_deadline = -1;       // while Blocked on time
  std::condition_variable cv;      // signalled when the baton is handed to this context
  // game-thread specific
  void* (*func)(void*) = nullptr;
  void* arg = nullptr;
  void* result = nullptr;
  bool detached = false;
  bool cancel_requested = false;
};

Context* current_context();
void register_context(Context* c);
void unregister_context(Context* c);
void make_ready(Context* c);
void run_as_context(Context* self, const std::function<void()>& body);
void start_game_thread(Context* c);  // runs `c` on a host thread that waits for a game thread, or a new one
void block_on_context(Context* other);
bool set_interrupts(bool enabled);

// The console's non-IEEE floating-point mode (FPSCR[NI], os.cpp): OSInit switches it on for the calling thread, and
// every game context started after that (run_as_context) takes it over, as the console's threads do.
void enter_console_float_mode_if_on();
void start_console_float_mode();  // OSInit

}  // namespace fzgx::port
