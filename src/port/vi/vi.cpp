// Video interface: retrace timing and frame presentation.
//
// The console's VI raises a retrace interrupt 59.94 times per second whether or not the game waits
// for it. Here the retrace is a periodic service of the execution model: whenever the scheduler
// dispatches (safe points, or while every game context is blocked) and the next retrace time has
// passed, the retrace happens: present the frame the game copied out (if any), run the pre/post
// retrace callbacks, advance the counter. VIWaitForRetrace blocks until the counter moves.
#include <atomic>
#include <cstdlib>
#include <mutex>
#include <vector>

#include "dolphin/vi.h"
#include "port.h"
#include "render.h"
#include "vi_port.h"

namespace fzgx::port::vi {

namespace {

// NTSC field rate 59.94 Hz = 60000/1001 retraces per second, in console timer ticks.
constexpr OSTime kRetracePeriod = OSTime(OS_TIMER_CLOCK) * 1001 / 60000;

OSTime g_next_retrace = -1;
std::atomic<u32> g_retrace_count{0};
VIRetraceCallback g_pre = nullptr;
VIRetraceCallback g_post = nullptr;
bool g_black = true;
bool g_frame_requested = false;  // VISetNextFrameBuffer + VIFlush since the last retrace
GXRenderModeObj g_mode{};
std::function<bool()> g_pump;     // pumps window events on the main thread; false = quit requested
std::function<void(bool black)> g_present;
std::atomic<float> g_display_aspect{kAspect4x3};  // VISetDisplayAspect (read by the presenter)
std::vector<void (*)()> g_present_observers;      // development tools (add_present_observer)
std::atomic<float> g_target_aspect{-1.0f};        // ultrawide option (set_target_aspect); -1 = not read yet
std::atomic<float> g_hud_spread{-1.0f};           // ultrawide HUD placement (set_hud_spread); -1 = not read yet
std::atomic<bool> g_wide_screen_request{false};   // request_wide_screen, taken by VITakeWideScreenRequest
std::atomic<bool> g_lod_costs_measured{false};    // set_lod_costs_measured (--lod-costs measured)
std::atomic<u32> g_boot_logo_hold{0};             // set_boot_logo_hold (VIHoldBootLogo's retraces)

void retrace_service() {
  if (g_next_retrace < 0) g_next_retrace = now() + kRetracePeriod;
  int guard = 0;
  while (now() >= g_next_retrace && guard++ < 4) {  // after a long stall, do not replay every missed retrace
    if (g_pre) g_pre(g_retrace_count.load() + 1);
    if (g_frame_requested && g_present) {
      g_present(g_black);
      for (void (*fn)() : g_present_observers) fn();
      keep_console_float_mode();  // the present ran host code on this game thread; the post-retrace callback, the
                                  // audio frame and the events after it are the game's code again (port.h)
    }
    g_frame_requested = false;
    g_retrace_count++;
    if (g_post) g_post(g_retrace_count.load());
    g_next_retrace += kRetracePeriod;
  }
  if (now() >= g_next_retrace) g_next_retrace = now() + kRetracePeriod;
}

bool g_registered = false;

void ensure_registered() {
  if (g_registered) return;
  g_registered = true;
  add_service(&retrace_service);
}

}  // namespace

void set_event_pump(std::function<bool()> pump) { g_pump = std::move(pump); }
void set_presenter(std::function<void(bool black)> present) { g_present = std::move(present); }
const GXRenderModeObj& render_mode() { return g_mode; }
void add_present_observer(void (*fn)()) { g_present_observers.push_back(fn); }
OSTime next_retrace_time() { return g_next_retrace >= 0 ? g_next_retrace : now() + kRetracePeriod; }
u32 retrace_count() { return g_retrace_count.load(); }
float display_aspect() { return g_display_aspect.load(); }

// FZGX_ASPECT: "W:H" or a number; anything not above 16:9 (or unreadable) is off.
static float parse_target_aspect(const char* text) {
  if (text == nullptr || *text == 0) return 0.0f;
  char* end = nullptr;
  double value = std::strtod(text, &end);
  if (end != nullptr && *end == ':') {
    const double den = std::strtod(end + 1, nullptr);
    value = den > 0.0 ? value / den : 0.0;
  }
  return value > 16.0 / 9.0 + 1e-4 && value < 10.0 ? (float)value : 0.0f;
}

void set_target_aspect(float aspect) { g_target_aspect.store(aspect > 16.0f / 9.0f + 1e-4f ? aspect : 0.0f); }

void request_wide_screen() { g_wide_screen_request.store(true); }

void set_hud_spread(float spread) { g_hud_spread.store(spread > 0.0f ? (spread < 1.0f ? spread : 1.0f) : 0.0f); }

void set_lod_costs_measured(bool measured) { g_lod_costs_measured.store(measured); }
bool lod_costs_measured() { return g_lod_costs_measured.load(); }

void set_boot_logo_hold(u32 retraces) { g_boot_logo_hold.store(retraces); }
u32 boot_logo_hold() { return g_boot_logo_hold.load(); }

float hud_spread() {
  float value = g_hud_spread.load();
  if (value < 0.0f) {
    const char* text = std::getenv("FZGX_HUD_SPREAD");
    set_hud_spread(text != nullptr ? (float)std::strtod(text, nullptr) : 0.0f);
    value = g_hud_spread.load();
  }
  return value;
}

float target_aspect() {
  float value = g_target_aspect.load();
  if (value < 0.0f) {
    value = parse_target_aspect(std::getenv("FZGX_ASPECT"));
    g_target_aspect.store(value);
  }
  return value;
}

}  // namespace fzgx::port::vi

using namespace fzgx::port;

extern "C" {

void VIInit(void) { vi::ensure_registered(); }

void VIConfigure(const GXRenderModeObj* rm) {
  vi::ensure_registered();
  if (rm) vi::g_mode = *rm;
}

void VIFlush(void) { vi::g_frame_requested = true; }

void VISetNextFrameBuffer(void*) { vi::g_frame_requested = true; }

void VISetBlack(BOOL black) { vi::g_black = black != FALSE; }

void VIWaitForRetrace(void) {
  vi::ensure_registered();
  if (vi::g_pump && !vi::g_pump()) std::exit(0);  // window closed
  const u32 start = vi::g_retrace_count.load();
  if (vi::g_next_retrace < 0) vi::g_next_retrace = now() + vi::kRetracePeriod;
  wait_until(vi::g_next_retrace, [start] { return vi::g_retrace_count.load() != start; });
  // In real time the deadline can pass before the service ran; make sure the retrace happened.
  safe_point();
  keep_console_float_mode();  // the window's events and menus above ran host code on this thread (port.h)
}

u32 VIGetRetraceCount(void) { return vi::g_retrace_count.load(); }
u32 VIGetNextField(void) { return (vi::g_retrace_count.load() & 1) ? VI_FIELD_BELOW : VI_FIELD_ABOVE; }
u32 VIGetTvFormat(void) { return VI_NTSC; }
u32 VIGetDTVStatus(void) { return 0; }

VIRetraceCallback VISetPreRetraceCallback(VIRetraceCallback callback) {
  BOOL level = OSDisableInterrupts();
  VIRetraceCallback old = vi::g_pre;
  vi::g_pre = callback;
  OSRestoreInterrupts(level);
  return old;
}

VIRetraceCallback VISetPostRetraceCallback(VIRetraceCallback callback) {
  BOOL level = OSDisableInterrupts();
  VIRetraceCallback old = vi::g_post;
  vi::g_post = callback;
  OSRestoreInterrupts(level);
  return old;
}

void VISetDisplayAspect(f32 aspect) {
  if (!(aspect > 0.0f)) return;  // also rejects NaN
  vi::g_display_aspect.store(aspect);
  fzgx::render::set_display_aspect(aspect);  // the display copies made from now on are shown at it
}

f32 VIGetTargetAspect(void) {
  // The game asks once per frame (prog.c prog_port_wide_frame), on its own thread: the renderer's EFB follows the
  // option here (render.h set_wide_aspect: more horizontal EFB pixels for wider pictures; resized between frames).
  static float s_render_wide = 0.0f;
  const float target = vi::target_aspect();
  if (target != s_render_wide && fzgx::render::is_initialized()) {
    s_render_wide = target;
    fzgx::render::set_wide_aspect(target);
  }
  return target;
}
f32 VIGetHudSpread(void) { return vi::hud_spread(); }

BOOL VITakeWideScreenRequest(void) { return vi::g_wide_screen_request.exchange(false) ? TRUE : FALSE; }

BOOL VIGetLodCostsMeasured(void) { return vi::lod_costs_measured() ? TRUE : FALSE; }

void VIHoldBootLogo(void) {
  // the picture of the last display copy (the logo) is presented again at every retrace: the window, the frame dumps
  // and the stall catcher see a new picture each time, as during the game's own logo frames
  for (u32 n = vi::boot_logo_hold(); n > 0; n--) {
    VIFlush();
    VIWaitForRetrace();
  }
}

}  // extern "C"
