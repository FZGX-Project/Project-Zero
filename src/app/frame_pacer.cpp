// The frame pacer (frame_pacer.h, docs/FRAMERATE.md "Pacing").
//
// Time line (unlocked): the VI's retrace at R commits the newest game picture B (render::commit: it is what fixed 60
// would show from R on). The game then copies out the next picture C at the start of its next frame (the renderer's
// recording of C closes). The pacer's service presents at the deadlines of an even grid (1 / rate); a deadline T
// between R and the next retrace shows C's recording replayed at t = (T - R) / retrace period between B and C, i.e.
// what the screen shows is never later than with fixed 60 and reaches C when fixed 60 would show it. A deadline
// before C exists (or after the game is late) shows the newest picture itself (present_latest).
#include "frame_pacer.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <map>
#include <mutex>
#include <vector>

#include "dolphin/os.h"
#include "port.h"
#include "render.h"
#include "settings.h"
#include "vi/vi_port.h"

namespace fzgx::app::pacer {

namespace {

constexpr OSTime kRetrace = OSTime(OS_TIMER_CLOCK) * 1001 / 60000;  // the VI's retrace period (59.94 Hz)
constexpr OSTime kRetry = OSTime(OS_TIMER_CLOCK) / 4000;            // 0.25 ms: next try while the display is busy

std::mutex g_cfg_mutex;
Config g_cfg;                          // requested (configure)
std::atomic<bool> g_cfg_dirty{false};  // ... not applied yet
SDL_Window* g_window = nullptr;
std::atomic<double> g_refresh{0.0};
std::atomic<double> g_rate{0.0};
std::atomic<int> g_suspend{0};

// applied state: only touched with the game's baton (the service and the VI presenter)
bool g_registered = false;
bool g_active = false;         // unlocked: the pacer presents to the window
bool g_we_enabled = false;     // the pacer turned the renderer's interpolation on
OSTime g_interval = 0;         // ticks between two presents
OSTime g_next = -1;            // the next present's deadline
uint64_t g_commit_serial = 0;  // the newest recorded picture at the last retrace commit
OSTime g_commit_time = -1;     // ... and the retrace's time
int g_index = 0;               // presents since then
uint64_t g_vi_frames = 0;      // the VI's presents and commits (the game frames shown; the CSV's "frame")
int g_stress = 0;
uint64_t g_stress_calls = 0;
int g_switch_every = 0;  // development: --frame-switch N
void (*g_observer)(Kind, float, int) = nullptr;
void (*g_present_hook)(bool, bool) = nullptr;  // the frame-rate counter (set_present_hook)

// statistics (development: --perf, --perf-csv)
struct Stats {
  bool on = false;
  std::FILE* csv = nullptr;
  std::chrono::steady_clock::time_point start, last;
  bool have_last = false;
  uint64_t presents = 0, by_kind[3] = {};
  uint64_t missed = 0, busy = 0, dropped = 0;
  double interp_cost_ms = 0;
  // the intervals between two presents to the window (ms), in a fixed amount of memory (0.8.1, P-850: the list of
  // every interval grew by 4 bytes a frame for the whole run): count, sum, squares, min, max, and how many of each
  // whole microsecond (below kDenseUs in a table made at the first one, the rare longer ones in a map) for the
  // percentiles and the long ones of the report
  static constexpr uint32_t kDenseUs = 100000;  // 100 ms
  uint64_t n_intervals = 0;
  double sum_ms = 0, sum_sq_ms = 0, min_ms = 0, max_ms = 0;
  std::vector<uint32_t> per_us;          // [us] count, us < kDenseUs
  std::map<uint32_t, uint64_t> long_us;  // us >= kDenseUs -> count
  double rate_sum = 0;                   // target rate at each interval (the expected interval)
  void add_interval(double ms) {
    if (per_us.empty()) per_us.assign(kDenseUs, 0);
    const uint32_t us = (uint32_t)std::min(std::llround(std::max(0.0, ms) * 1000.0), (long long)UINT32_MAX);
    if (us < kDenseUs)
      per_us[us]++;
    else
      long_us[us]++;
    min_ms = n_intervals ? std::min(min_ms, ms) : ms;
    max_ms = n_intervals ? std::max(max_ms, ms) : ms;
    n_intervals++;
    sum_ms += ms;
    sum_sq_ms += ms * ms;
  }
  // the interval (ms, to the microsecond) at rank `k` (0 = the shortest) of the sorted intervals
  double interval_at(uint64_t k) const {
    uint64_t seen = 0;
    for (uint32_t us = 0; us < per_us.size(); us++)
      if ((seen += per_us[us]) > k) return us / 1000.0;
    for (const auto& [us, count] : long_us)
      if ((seen += count) > k) return us / 1000.0;
    return max_ms;
  }
  // how many intervals are longer than `ms` (to the microsecond)
  uint64_t longer_than(double ms) const {
    const double limit_us = ms * 1000.0;
    uint64_t n = 0;
    for (uint32_t us = 0; us < per_us.size(); us++)
      if (us > limit_us) n += per_us[us];
    for (const auto& [us, count] : long_us)
      if (us > limit_us) n += count;
    return n;
  }
} g_stats;

double query_refresh() {
  if (!g_window) return 0.0;
  const SDL_DisplayID d = SDL_GetDisplayForWindow(g_window);
  const SDL_DisplayMode* m = d ? SDL_GetCurrentDisplayMode(d) : nullptr;
  if (!m) return 0.0;
  if (m->refresh_rate_numerator > 0 && m->refresh_rate_denominator > 0)
    return (double)m->refresh_rate_numerator / (double)m->refresh_rate_denominator;
  return m->refresh_rate > 0.0f ? (double)m->refresh_rate : 0.0;
}

void log_present(Kind kind, float t, double cost_ms, double late_ms = 0.0) {
  if (!g_stats.on) return;
  const auto now = std::chrono::steady_clock::now();
  double interval = 0;
  if (g_stats.have_last) {
    interval = std::chrono::duration<double, std::milli>(now - g_stats.last).count();
    g_stats.add_interval(interval);
    const double rate = g_rate.load();
    g_stats.rate_sum += g_active && rate > 0 ? rate : 60000.0 / 1001.0;
  }
  g_stats.last = now;
  g_stats.have_last = true;
  g_stats.presents++;
  g_stats.by_kind[(int)kind]++;
  if (kind == Kind::Interpolated) g_stats.interp_cost_ms += cost_ms;
  if (g_stats.csv) {
    static const char* names[] = {"game", "interpolated", "latest"};
    std::fprintf(g_stats.csv, "%llu,%.3f,%.3f,%s,%.4f,%d,%.3f,%.3f,%llu\n", (unsigned long long)g_stats.presents,
                 std::chrono::duration<double, std::milli>(now - g_stats.start).count(), interval, names[(int)kind], t,
                 g_index, cost_ms, late_ms, (unsigned long long)g_vi_frames);
  }
}

void pacing_hook();

void deactivate() {
  if (!g_active) return;
  fzgx::render::set_pacing_hook(nullptr);
  if (g_we_enabled) fzgx::render::set_interpolation(false);
  g_we_enabled = false;
  g_active = false;
  g_next = -1;
  fzgx::port::set_service_deadline(-1);
}

void apply_config() {
  Config c;
  {
    std::lock_guard<std::mutex> lock(g_cfg_mutex);
    c = g_cfg;
    g_cfg_dirty.store(false);
  }
  double rate = 0.0;
  if (c.unlocked) {
    const double refresh = g_refresh.load();
    rate = c.limit > 0 ? (double)c.limit : (refresh > 0.0 ? refresh : 120.0);
    if (c.vsync && refresh > 0.0) rate = std::min(rate, refresh);
    rate = std::clamp(rate, 30.0, 1000.0);
  }
  const double before = g_rate.exchange(rate);
  if (rate != before) {  // (the session log shows what the player's pictures were)
    if (rate <= 0.0)
      fzgx::port::log("frame rate: fixed 60 (one picture per game frame)\n");
    else
      fzgx::port::log(
          "frame rate: unlocked, %.2f pictures a second (limit %d, the display's refresh rate %.2f Hz, "
          "vertical sync %s)\n",
          rate, c.limit, g_refresh.load(), c.vsync ? "on" : "off");
  }
  if (rate <= 0.0) {
    deactivate();
    return;
  }
  g_interval = std::max<OSTime>(1, (OSTime)std::llround((double)OS_TIMER_CLOCK / rate));
  if (!g_active) {
    fzgx::render::set_pacing_hook(&pacing_hook);
    if (!fzgx::render::interpolation_enabled()) {
      fzgx::render::set_interpolation(true);
      g_we_enabled = true;
    }
    g_active = true;
    g_next = fzgx::port::now() + g_interval;
  }
  fzgx::port::set_service_deadline(g_stress > 0 ? -1 : g_next);
}

// Presents for the moment T: the newest picture replayed between the committed one and itself, or itself.
void present_at(OSTime T) {
  const auto t0 = std::chrono::steady_clock::now();
  const double late_ms = (double)(fzgx::port::now() - T) * 1000.0 / (double)OS_TIMER_CLOCK;  // the present's lateness
  if (g_present_hook) g_present_hook(false, true);
  float t = 1.0f;
  if (g_commit_time >= 0 && fzgx::render::interp_stats().pictures == g_commit_serial + 1)
    t = std::clamp((float)((double)(T - g_commit_time) / (double)kRetrace), 0.0f, 1.0f);
  Kind kind = Kind::Latest;
  if (t < 1.0f && fzgx::render::present_interpolated(t)) {
    kind = Kind::Interpolated;
  } else {
    fzgx::render::present_latest();
    t = 1.0f;
  }
  g_index++;
  // the present ran host code (the driver, overlays) on this game thread, often in the middle of the game's frame
  // (the service's safe points, the renderer's hook): the console's float mode for the rest of it (port.h)
  fzgx::port::keep_console_float_mode();
  log_present(kind, t, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(),
              late_ms);
  if (g_observer) g_observer(kind, t, g_index);
}

// The present of a deadline that passed (the service, or the renderer's hook while the game draws).
void present_due() {
  const OSTime now = fzgx::port::now();
  if (now < g_next) return;
  OSTime deadline = g_next;
  if (now - deadline >= g_interval) {  // a whole interval late (a stall): the missed presents are left out
    const OSTime n = (now - deadline) / g_interval;
    g_stats.missed += (uint64_t)n;
    deadline += n * g_interval;
  }
  if (!fzgx::render::can_interpolate()) {  // this scene is shown by the VI at its retrace, as with fixed 60
    g_next = deadline + g_interval;
    fzgx::port::set_service_deadline(g_next);
    return;
  }
  if (!fzgx::render::present_ready()) {  // vertical sync: the display has not taken the last picture yet
    g_stats.busy++;
    if (now - deadline > g_interval / 2) {  // too late for this one
      g_stats.dropped++;
      g_next = deadline + g_interval;
      fzgx::port::set_service_deadline(g_next);
    } else {
      g_next = deadline;
      fzgx::port::set_service_deadline(now + kRetry);
    }
    return;
  }
  present_at(deadline);
  g_next = deadline + g_interval;
  fzgx::port::set_service_deadline(g_next);
}

bool g_busy = false;  // in the service, the hook or the VI's present: not again from inside

void service() {
  if (g_busy) return;
  if (g_cfg_dirty.load()) apply_config();
  if (!g_active || g_suspend.load() > 0) return;
  g_busy = true;
  if (g_stress > 0) {  // development: a picture at every K-th service, wherever it runs
    if (++g_stress_calls % (uint64_t)g_stress == 0 && fzgx::render::can_interpolate()) {
      const uint64_t k = g_stress_calls / (uint64_t)g_stress;
      present_at(g_commit_time + (OSTime)((double)kRetrace * (double)(k % 4 + 1) / 5.0));
    }
  } else if (!fzgx::port::virtual_time()) {  // (virtual time: present_game presents the passed deadlines)
    present_due();
  }
  g_busy = false;
}

// After each draw batch of the game (render.h set_pacing_hook): while the game draws, the scheduler's safe points are
// rare, so a deadline that passes then is presented from here (the time is read at every 4th batch).
unsigned g_hook_calls = 0;
void pacing_hook() {
  if (!g_active || g_busy || g_stress > 0 || (++g_hook_calls & 3) != 0 || g_suspend.load() > 0 ||
      fzgx::port::virtual_time())
    return;
  g_busy = true;
  present_due();
  g_busy = false;
}

}  // namespace

Config from_settings(const settings::Settings& s) {
  Config c;
  c.unlocked = s.frame_rate == settings::kFrameRateUnlocked;
  c.limit = s.frame_rate_limit;
  c.vsync = s.vsync;
  return c;
}

void init(SDL_Window* window) {
  g_window = window;
  g_refresh.store(query_refresh());
  if (!g_registered) {
    g_registered = true;
    fzgx::port::add_service(&service);
  }
}

void configure(const Config& c) {
  {
    std::lock_guard<std::mutex> lock(g_cfg_mutex);
    g_cfg = c;
    g_cfg.limit = c.limit <= 0 ? 0 : std::clamp(c.limit, 30, 1000);
  }
  g_cfg_dirty.store(true);
}

void apply_settings(const settings::Settings& s) { configure(from_settings(s)); }

Config config() {
  std::lock_guard<std::mutex> lock(g_cfg_mutex);
  return g_cfg;
}

void on_display_changed() {
  const double r = query_refresh();
  if (r != g_refresh.load()) {
    g_refresh.store(r);
    g_cfg_dirty.store(true);
  }
}

double display_refresh() { return g_refresh.load(); }

double target_rate() { return g_rate.load(); }

void present_game(bool black) {
  if (g_switch_every > 0 && g_vi_frames > 0 && g_vi_frames % (uint64_t)g_switch_every == 0) {
    // development (--frame-switch N): unlocked <-> fixed 60 every N game frames, as the in-game menu switches it
    Config c = config();
    c.unlocked = !c.unlocked;
    configure(c);
  }
  if (g_cfg_dirty.load()) apply_config();
  g_busy = true;
  g_vi_frames++;
  const OSTime retrace = fzgx::port::vi::next_retrace_time();  // inside the presenter: this retrace's time
  if (g_active && g_stress == 0 && g_suspend.load() == 0 && fzgx::port::virtual_time()) {
    // Virtual time (deterministic runs): the clock only jumps from retrace to retrace (services must not change the
    // game's timeline), so the deadlines that passed since the last retrace are presented here, in order, before this
    // retrace commits the next picture - the same pictures a real-time run shows at those moments.
    if (retrace - g_next > kRetrace) g_next += ((retrace - kRetrace - g_next) / g_interval + 1) * g_interval;
    for (; g_next < retrace; g_next += g_interval)
      if (fzgx::render::can_interpolate()) present_at(g_next);
  }
  if (!g_active || g_stress > 0 || g_suspend.load() > 0 || black || !fzgx::render::can_interpolate()) {
    const auto t0 = std::chrono::steady_clock::now();
    if (g_present_hook) g_present_hook(true, true);
    fzgx::render::present(black);
    if (g_stats.on)
      log_present(Kind::Game, 1.0f,
                  std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
  } else {
    if (g_present_hook) g_present_hook(true, false);
    fzgx::render::commit(false);  // the pacer's presents show it
  }
  g_commit_serial = fzgx::render::interp_stats().pictures;
  g_commit_time = retrace;
  g_index = 0;
  g_busy = false;
}

void suspend(bool on) { g_suspend.fetch_add(on ? 1 : -1); }

void set_present_observer(void (*fn)(Kind, float, int)) { g_observer = fn; }

void set_present_hook(void (*hook)(bool, bool)) { g_present_hook = hook; }

void enable_stats() {
  if (g_stats.on) return;
  g_stats.on = true;
  g_stats.start = std::chrono::steady_clock::now();
}

bool open_log(const std::string& path) {
  enable_stats();
  g_stats.csv = std::fopen(path.c_str(), "w");
  if (!g_stats.csv) return false;
  std::fprintf(g_stats.csv, "present,time_ms,interval_ms,kind,t,index,cost_ms,late_ms,frame\n");
  return true;
}

void report() {
  if (!g_stats.on) return;
  if (g_stats.csv) {
    std::fclose(g_stats.csv);
    g_stats.csv = nullptr;
  }
  const double rate = g_rate.load();
  std::printf("[pacer] %s: %llu presents to the window (game %llu, interpolated %llu, latest %llu)",
              rate > 0 ? "unlocked" : "fixed 60", (unsigned long long)g_stats.presents,
              (unsigned long long)g_stats.by_kind[0], (unsigned long long)g_stats.by_kind[1],
              (unsigned long long)g_stats.by_kind[2]);
  if (rate > 0) std::printf(" at %.2f a second", rate);
  std::printf("\n");
  if (const uint64_t n = g_stats.n_intervals) {
    const double mean = g_stats.sum_ms / (double)n;
    const double var = std::max(0.0, g_stats.sum_sq_ms / (double)n - mean * mean);
    const double expected = 1000.0 * (double)n / g_stats.rate_sum;
    const uint64_t long_ones = g_stats.longer_than(1.5 * expected);
    auto pct = [&](double p) { return g_stats.interval_at(std::min(n - 1, (uint64_t)(p * (double)(n - 1) + 0.5))); };
    std::printf(
        "[pacer] interval %.3f ms (expected %.3f): sd %.3f, min %.3f, p1 %.3f, median %.3f, p99 %.3f, max %.3f; "
        "longer than 1.5x: %llu\n",
        mean, expected, std::sqrt(var), g_stats.min_ms, pct(0.01), pct(0.5), pct(0.99), g_stats.max_ms,
        (unsigned long long)long_ones);
  }
  if (g_stats.by_kind[1]) {
    const fzgx::render::InterpStats& is = fzgx::render::interp_stats();
    const double n = is.presented ? (double)is.presented : 1.0;
    std::printf(
        "[pacer] %.3f ms per interpolated picture (replay %.3f, present %.3f; uploads %.2f MB vertices, %.2f MB "
        "uniforms); deadlines missed %llu, display busy %llu (dropped %llu)\n",
        g_stats.interp_cost_ms / (double)g_stats.by_kind[1], (double)is.replay_ns / 1e6 / n,
        (double)is.present_ns / 1e6 / n, (double)is.vertex_bytes / n / 1048576.0,
        (double)is.uniform_bytes / n / 1048576.0, (unsigned long long)g_stats.missed, (unsigned long long)g_stats.busy,
        (unsigned long long)g_stats.dropped);
  }
  std::fflush(stdout);
}

void set_stress(int every) {
  g_stress = std::max(0, every);
  g_cfg_dirty.store(true);
}

void set_switch_every(int frames) { g_switch_every = std::max(0, frames); }

}  // namespace fzgx::app::pacer
