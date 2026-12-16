// VI timing in virtual time: retraces every 1001/60000 s, callbacks in order, presenter called once per flushed frame;
// the start-up logo's hold (VIHoldBootLogo, port extension): N retraces with a present each, none (and no wait) with 0.
#include <cstdio>
#include <vector>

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

static std::vector<int> g_log;

int main() {
  fzgx::port::InitOptions opt;
  opt.virtual_time = true;
  opt.headless = true;
  opt.arena_size = 1u << 20;
  fzgx::port::init(opt);
  int presents = 0;
  fzgx::port::vi::set_presenter([&](bool) { presents++; });
  VIInit();
  VISetPreRetraceCallback([](u32 n) { g_log.push_back(static_cast<int>(n) * 10 + 1); });
  VISetPostRetraceCallback([](u32 n) { g_log.push_back(static_cast<int>(n) * 10 + 2); });
  const OSTime t0 = OSGetTime();
  for (int i = 0; i < 60; i++) {
    if (i % 2 == 0) {
      VISetNextFrameBuffer(nullptr);
      VIFlush();
    }
    VIWaitForRetrace();
  }
  CHECK(VIGetRetraceCount() == 60);
  CHECK(presents == 30);
  CHECK(g_log.size() == 120 && g_log[0] == 11 && g_log[1] == 12 && g_log[118] == 601 && g_log[119] == 602);
  const OSTime elapsed = OSGetTime() - t0;
  const OSTime expected = OSTime(OS_TIMER_CLOCK) * 1001 / 1000;  // 60 retraces = 1.001 s
  CHECK(elapsed >= expected - 2 * (OSTime(OS_TIMER_CLOCK) / 60) && elapsed <= expected + OSTime(OS_TIMER_CLOCK) / 60);
  // display aspect (port extension): 4:3 until the game sets one; values that are not > 0 are ignored
  CHECK(fzgx::port::vi::display_aspect() == fzgx::port::vi::kAspect4x3);
  VISetDisplayAspect(16.0f / 9.0f);
  CHECK(fzgx::port::vi::display_aspect() == 16.0f / 9.0f);
  VISetDisplayAspect(0.0f);
  VISetDisplayAspect(-1.0f);
  CHECK(fzgx::port::vi::display_aspect() == 16.0f / 9.0f);
  VISetDisplayAspect(4.0f / 3.0f);
  CHECK(fzgx::port::vi::display_aspect() == fzgx::port::vi::kAspect4x3);
  // the start-up logo's hold: 0 (the default) returns at once, without a retrace or a present
  CHECK(fzgx::port::vi::boot_logo_hold() == 0);
  const u32 retraces = VIGetRetraceCount();
  const int presents_before = presents;
  const OSTime before = OSGetTime();
  VIHoldBootLogo();
  CHECK(VIGetRetraceCount() == retraces && presents == presents_before);
  CHECK(OSGetTime() - before < OSTime(OS_TIMER_CLOCK) / 1000);
  // 3: three retraces, each presenting the last picture again
  fzgx::port::vi::set_boot_logo_hold(3);
  CHECK(fzgx::port::vi::boot_logo_hold() == 3);
  VIHoldBootLogo();
  CHECK(VIGetRetraceCount() == retraces + 3);
  CHECK(presents == presents_before + 3);
  // the hold is not used up: the same again (the game calls it once, at the end of its logo screen)
  VIHoldBootLogo();
  CHECK(VIGetRetraceCount() == retraces + 6 && presents == presents_before + 6);
  fzgx::port::vi::set_boot_logo_hold(0);
  VIHoldBootLogo();
  CHECK(VIGetRetraceCount() == retraces + 6 && presents == presents_before + 6);
  if (failures) {
    std::fprintf(stderr, "%d check(s) failed\n", failures);
    return 1;
  }
  std::printf("all vi tests passed\n");
  return 0;
}
