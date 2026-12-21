// Diagnostics: the session log's header and events, problem reports, fatal errors; see diag.h and
// docs/DIAGNOSTICS.md.
#include "diag.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/utsname.h>
#endif
#ifdef __APPLE__
#include <sys/sysctl.h>
#endif
#if defined(__x86_64__) || defined(__i386__)
#include <cpuid.h>
#elif defined(_M_X64) || defined(_M_IX86)
#include <intrin.h>
#endif

#include "audio/audio_port.h"
#include "card/card_internal.h"
#include "card/storage.h"
#include "console.h"
#include "crash.h"
#include "diag_game.h"
#include "diag_util.h"
#include "input_script.h"
#include "pad/host_gamepads.h"
#include "port.h"
#include "problem_report.h"
#include "render.h"
#include "session_log.h"
#include "stall.h"
#include "version.h"

namespace fzgx::app::diag {

namespace {

namespace fs = std::filesystem;
namespace storage = fzgx::port::storage;

constexpr double kSlowFrameMs = 50.0;    // a present later than this after the previous one is logged
constexpr double kSlowReportGapS = 2.0;  // ... at most one line per this many seconds (the rest are counted)
// the frame-rate line (diag_util.h FrameRateWatch; real-time runs with a window): a stretch of kRateMinStretchS or more
// in which the game made fewer than kRateSlowFps game frames a second while it was working (idle under
// kRateIdleShareMax of the time), judged per kRateBucketS; times between two frames over kRateGapMs (loading pauses,
// freezes: the stall lines), deliberate waits and a minimized window are left out; at most one line per kRateLineGapS
constexpr double kRateSlowFps = 57.0;
constexpr double kRateIdleShareMax = 0.5;
constexpr double kRateBucketS = 1.0;
constexpr double kRateMinStretchS = 2.0;
constexpr double kRateGapMs = 150.0;
constexpr double kRateLineGapS = 5.0;
FrameRateWatch g_rate({kRateSlowFps, kRateIdleShareMax, kRateBucketS, kRateMinStretchS, kRateGapMs, kRateLineGapS});
uint64_t g_rate_scene = 0xFFFFFFFFull;  // the scene as the session log counts scenes (diag_game_scene_code_settled)
// the time in deliberate waits at the last present (crash::deliberate_wait_ns; check_frame_time leaves it out)
int64_t g_last_wait = 0;

StartInfo g_info;
bool g_started = false;
std::thread g_manifest_check;
// slow frames
std::chrono::steady_clock::time_point g_last_present;
uint64_t g_last_idle = 0;
render::Stats g_last_stats{};
render::Timing g_last_timing{};
std::chrono::steady_clock::time_point g_last_slow_report;
long g_slow_unreported = 0;
double g_slow_unreported_max = 0;
// once per second checks
uint64_t g_underruns = 0, g_dropped = 0, g_unknown_dl = 0;
std::string g_audio_device;     // the sound card's name at the last check (a move of the default device)
uint64_t g_audio_switches = 0;  // ... and the stream's moves of the program's own then
// memory card operations: consecutive equal ones (same operation, slot, file and result) make one line
struct CardOps {
  std::string op, file;
  int chan = -1, result = 0, calls = 0;
  int64_t bytes = 0;
  long last_frame = 0;
};
std::mutex g_card_mu;
CardOps g_card_ops;
// window
std::string g_title;  // the title set last
bool g_resize_pending = false;
int g_report_key = SDL_SCANCODE_F12;  // set_report_key (the Hotkeys page's problem report key)
std::string g_graphics_how;           // set_graphics_api
std::string g_graphics_text;          // graphics_api_text(), made by start() (crash reports read it from their thread)
int g_resize_w = 0, g_resize_h = 0;
std::chrono::steady_clock::time_point g_resize_time;

std::string os_text() {
#ifdef _WIN32
  using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
  OSVERSIONINFOW v{};
  v.dwOSVersionInfoSize = sizeof v;
  if (HMODULE ntdll = GetModuleHandleW(L"ntdll.dll")) {
    if (auto fn = reinterpret_cast<RtlGetVersionFn>(reinterpret_cast<void*>(GetProcAddress(ntdll, "RtlGetVersion")))) {
      fn(&v);
    }
  }
  char buf[96];
  std::snprintf(buf, sizeof buf, "Windows %lu.%lu build %lu", v.dwMajorVersion, v.dwMinorVersion, v.dwBuildNumber);
  return buf;
#else
  utsname u{};
  if (uname(&u) != 0) return SDL_GetPlatform();
  return std::string(u.sysname) + " " + u.release + " " + u.version + " " + u.machine;
#endif
}

std::string cpu_text() {
  std::string brand;
#if defined(__x86_64__) || defined(__i386__) || defined(_M_X64) || defined(_M_IX86)
  unsigned regs[12] = {};
  for (unsigned i = 0; i < 3; i++) {
#if defined(_MSC_VER) && !defined(__clang__)
    int r[4];
    __cpuid(r, static_cast<int>(0x80000002u + i));
    std::memcpy(&regs[4 * i], r, sizeof r);
#else
    __get_cpuid(0x80000002u + i, &regs[4 * i], &regs[4 * i + 1], &regs[4 * i + 2], &regs[4 * i + 3]);
#endif
  }
  char text[49] = {};
  std::memcpy(text, regs, 48);
  brand = text;
  brand.erase(0, brand.find_first_not_of(' '));
  brand.erase(brand.find_last_not_of(' ') + 1);
#endif
#ifdef __APPLE__
  // macOS: the processor's name from the system ("Apple M4")
  char name[64] = {};
  size_t size = sizeof name - 1;
  if (sysctlbyname("machdep.cpu.brand_string", name, &size, nullptr, 0) == 0) brand = name;
#endif
  if (brand.empty()) brand = "CPU";
  return brand + ", " + std::to_string(SDL_GetNumLogicalCPUCores()) + " logical cores";
}

std::string read_text(const fs::path& p, size_t limit) {
  std::FILE* f = nullptr;
#ifdef _WIN32
  f = _wfopen(p.c_str(), L"rb");
#else
  f = std::fopen(p.c_str(), "rb");
#endif
  if (!f) return {};
  std::string s(limit, '\0');
  s.resize(std::fread(s.data(), 1, limit, f));
  std::fclose(f);
  return s;
}

// The data folder's marker and its manifest ("sha1 size path" per file): every file there with its size (the
// contents are not hashed: too slow for every start). Runs on a thread of its own; prints one line.
void check_manifest(std::string data_dir) {
  const fs::path dir = storage::from_utf8(data_dir);
  const std::string manifest = read_text(dir / "manifest.txt", 64u << 20);
  if (manifest.empty()) {
    std::printf("data: no manifest.txt in %s\n", data_dir.c_str());
    return;
  }
  size_t files = 0, missing = 0, wrong = 0;
  std::string first_bad;
  size_t pos = 0;
  while (pos < manifest.size()) {
    size_t end = manifest.find('\n', pos);
    if (end == std::string::npos) end = manifest.size();
    std::string line = manifest.substr(pos, end - pos);
    pos = end + 1;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    const size_t a = line.find(' ');
    const size_t b = a == std::string::npos ? a : line.find(' ', a + 1);
    if (b == std::string::npos) continue;
    files++;
    const uint64_t size = std::strtoull(line.c_str() + a + 1, nullptr, 10);
    const std::string rel = line.substr(b + 1);
    std::error_code ec;
    const uintmax_t have = fs::file_size(dir / storage::from_utf8(rel), ec);
    if (ec)
      missing++;
    else if (have != size)
      wrong++;
    if ((ec || have != size) && first_bad.empty()) first_bad = rel;
  }
  if (missing == 0 && wrong == 0) {
    std::printf("data: manifest checked: all %zu files present with their sizes\n", files);
  } else {
    std::printf(
        "data: manifest check: %zu files, %zu missing, %zu with a wrong size (first: %s); extract the disc "
        "again\n",
        files, missing, wrong, first_bad.c_str());
  }
}

// "[section] key = value; ..." of a settings file, shortened.
std::string ini_summary(const fs::path& p) {
  std::vector<storage::IniEntry> entries;
  if (!storage::read_ini(p, entries)) return "(unreadable)";
  std::string out, section = "\x01";
  for (const storage::IniEntry& e : entries) {
    if (e.section != section) {
      section = e.section;
      if (!out.empty()) out += " ";
      if (!section.empty()) out += "[" + section + "] ";
    } else {
      out += "; ";
    }
    out += e.key + "=" + e.value;
  }
  if (out.size() > 900) out = out.substr(0, 900) + " ...";
  return out.empty() ? "(empty)" : out;
}

void header() {
  std::printf("--- system ---\n");
  std::printf("version: %s (commit %s of %s, built %s)\n", fzgx_version, fzgx_version_commit,
              fzgx_version_commit_date[0] ? fzgx_version_commit_date : "?", fzgx_version_build_date);
  std::printf("os: %s; cpu: %s; ram: %d MB\n", os_text().c_str(), cpu_text().c_str(), SDL_GetSystemRAM());
  const render::DeviceInfo gpu = render::device_info();
  std::printf("gpu: %s (%s), driver %s, %s API %s, vendor 0x%04x device 0x%04x driver version 0x%08x\n",
              gpu.gpu.empty() ? "?" : gpu.gpu.c_str(), gpu.type.c_str(), gpu.driver.c_str(), gpu.backend.c_str(),
              gpu.api.c_str(), gpu.vendor_id, gpu.device_id, gpu.driver_version);
  if (g_info.window) {
    const SDL_DisplayID display = SDL_GetDisplayForWindow(g_info.window);
    const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(display);
    int displays = 0;
    SDL_free(SDL_GetDisplays(&displays));
    const char* dname = SDL_GetDisplayName(display);
    std::printf("display: %s, %dx%d at %.2f Hz, pixel density %.2f, scale %.2f (%d displays)\n", dname ? dname : "?",
                mode ? mode->w : 0, mode ? mode->h : 0, mode ? mode->refresh_rate : 0.0f,
                mode ? mode->pixel_density : 0.0f, SDL_GetWindowDisplayScale(g_info.window), displays);
    int w = 0, h = 0, pw = 0, ph = 0;
    SDL_GetWindowSize(g_info.window, &w, &h);
    SDL_GetWindowSizeInPixels(g_info.window, &pw, &ph);
    const SDL_WindowFlags flags = SDL_GetWindowFlags(g_info.window);
    std::printf("window: %dx%d (%dx%d pixels), %s; video driver %s\n", w, h, pw, ph,
                window_state((flags & SDL_WINDOW_FULLSCREEN) != 0, (flags & SDL_WINDOW_MAXIMIZED) != 0),
                SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : "?");
  } else {
    std::printf("display: none (headless)\n");
  }
  std::printf("graphics API: %s\n", g_graphics_text.c_str());
  std::printf("rendering: internal scale %d (%.2f x 640x480)%s%s\n", g_info.scale,
              render::internal_scale_y_x100() / 100.0,
              render::internal_scale_x100() != render::internal_scale_y_x100() ? "; wider EFB for ultrawide pictures"
                                                                                : "",
              g_info.virtual_time ? "; virtual time (deterministic test run)" : "");
  const port::audio::OutputInfo a = port::audio::output_info();
  if (a.sound_card || a.null_device) {
    // (a sound card: where it plays - the system's default device, the chosen device, or the default instead of it)
    const std::string route = a.sound_card ? "; " + port::audio::output_route_text() : std::string();
    std::printf("audio: %s, %d Hz %d channels, device buffer %d frames, latency about %.0f ms (+ the system mixer)%s\n",
                a.null_device ? "null device (no sound)" : (a.device[0] ? a.device : "sound card"), a.device_rate,
                a.device_channels, a.device_buffer_frames, a.latency_ms, route.c_str());
    g_audio_device = a.device;  // (check_counters: a move of the system's default device)
    g_audio_switches = a.switches;
  } else {
    std::printf("audio: no device (%s)\n", g_info.headless ? "headless" : "could not be opened");
  }
  // (the input thread's list: no SDL gamepad call on the game thread, src/port/pad/host_gamepads.h; headless: none)
  const std::vector<port::pad::host::Gamepad>& pads = port::pad::host::refresh();
  std::printf("gamepads: %d connected", (int)pads.size());
  for (size_t i = 0; i < pads.size(); i++)
    std::printf("%s %s (%s)", i ? "," : ":", pads[i].name.c_str(), pads[i].type.c_str());
  std::printf("\n");
  const fs::path data = storage::from_utf8(g_info.data_dir);
  std::string marker = read_text(data / "fzgx-data.txt", 4096);
  for (char& c : marker) {
    if (c == '\r' || c == '\n') c = ' ';
  }
  marker = storage::trim(marker);
  std::printf("data: %s (%s)\n", g_info.data_dir.c_str(), marker.empty() ? "no fzgx-data.txt" : marker.c_str());
  std::printf("saves: %s\n", g_info.save_dir.c_str());
  std::error_code ec;
  const fs::path save = storage::from_utf8(g_info.save_dir);
  for (const fs::directory_entry& de : fs::directory_iterator(save, ec)) {
    const std::string name = storage::to_utf8(de.path().filename());
    if (de.is_regular_file(ec) && storage::lower(de.path().extension().string()) == ".ini") {
      std::printf("settings %s: %s\n", name.c_str(), ini_summary(de.path()).c_str());
    } else if (de.is_directory(ec) && name != "logs" && name != "reports" && name != "crashes") {
      std::string files;
      int n = 0;
      std::error_code e2;
      for (const fs::directory_entry& f : fs::recursive_directory_iterator(de.path(), e2)) {
        if (!f.is_regular_file(e2)) continue;
        if (n++ < 12)
          files += " " + storage::to_utf8(f.path().lexically_relative(de.path())) + " (" +
                   std::to_string(f.file_size(e2)) + ")";
      }
      std::printf("folder %s: %d files%s%s\n", name.c_str(), n, files.c_str(), n > 12 ? " ..." : "");
    }
  }
  std::printf("--- session ---\n");
  std::fflush(stdout);
}

const char* card_result_name(int r) {
  switch (r) {
    case CARD_RESULT_READY:
      return "READY";
    case CARD_RESULT_BUSY:
      return "BUSY";
    case CARD_RESULT_WRONGDEVICE:
      return "WRONGDEVICE";
    case CARD_RESULT_NOCARD:
      return "NOCARD";
    case CARD_RESULT_NOFILE:
      return "NOFILE";
    case CARD_RESULT_IOERROR:
      return "IOERROR";
    case CARD_RESULT_BROKEN:
      return "BROKEN";
    case CARD_RESULT_EXIST:
      return "EXIST";
    case CARD_RESULT_NOENT:
      return "NOENT";
    case CARD_RESULT_INSSPACE:
      return "INSSPACE";
    case CARD_RESULT_NOPERM:
      return "NOPERM";
    case CARD_RESULT_LIMIT:
      return "LIMIT";
    case CARD_RESULT_NAMETOOLONG:
      return "NAMETOOLONG";
    case CARD_RESULT_ENCODING:
      return "ENCODING";
    case CARD_RESULT_CANCELED:
      return "CANCELED";
    case CARD_RESULT_FATAL_ERROR:
      return "FATAL_ERROR";
    default:
      return "?";
  }
}

// With g_card_mu held: writes the collected operations.
void card_flush_locked() {
  CardOps& o = g_card_ops;
  if (o.calls == 0) return;
  std::string what = "card: " + o.op + " slot " + static_cast<char>(o.chan >= 0 && o.chan < 2 ? 'A' + o.chan : '?');
  if (!o.file.empty()) what += " " + o.file;
  if (o.calls > 1) what += " (" + std::to_string(o.calls) + " times)";
  if (o.bytes > 0) what += ", " + std::to_string(o.bytes) + " bytes";
  std::printf("%s: %s (%d)\n", what.c_str(), card_result_name(o.result), o.result);
  o = CardOps{};
}

void card_op(const char* op, int chan, const char* file, int bytes, int result) {
  std::lock_guard<std::mutex> lk(g_card_mu);
  CardOps& o = g_card_ops;
  if (o.calls > 0 && (o.op != op || o.chan != chan || o.file != file || o.result != result)) card_flush_locked();
  if (o.calls == 0) {
    o.op = op;
    o.chan = chan;
    o.file = file;
    o.result = result;
  }
  o.calls++;
  o.bytes += bytes > 0 ? bytes : 0;
  o.last_frame = log_frame();
}

// Each frame: the collected card operations once none came for half a second.
void card_frame(long frame) {
  std::lock_guard<std::mutex> lk(g_card_mu);
  if (g_card_ops.calls > 0 && frame - g_card_ops.last_frame >= 30) card_flush_locked();
}

void card_flush() {
  std::lock_guard<std::mutex> lk(g_card_mu);
  card_flush_locked();
}

int64_t steady_ns(std::chrono::steady_clock::time_point t) {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(t.time_since_epoch()).count();
}

// "frame rate: the game ran at 27.5 game frames a second for 5.8 s (frames 1390-1552, scene ...): slower than the
// console's 59.94 - ..." (docs/DIAGNOSTICS.md): a stretch of FrameRateWatch's.
void print_frame_rate(const FrameRateWatch::Stretch& s) {
  char scene[200] = "?", change[200] = "";
  diag_game_scene_code_text(s.first_scene, scene, sizeof scene);
  diag_game_scene_code_change(s.first_scene, s.last_scene, change, sizeof change);
  const double frames = static_cast<double>(std::max(1L, s.frames));
  const double idle_ms = std::min(static_cast<double>(s.idle_ns), static_cast<double>(s.ns)) * 1e-6;
  const double ms = static_cast<double>(s.ns) * 1e-6;
  char stages[200] = "";
  if (render::timing_enabled()) {  // (the counters are the renderer's stage times then: check_frame_rate)
    double c[FrameRateWatch::kCounters];
    for (int i = 0; i < FrameRateWatch::kCounters; i++) c[i] = static_cast<double>(s.counters[i]) * 1e-6 / frames;
    std::snprintf(stages, sizeof stages,
                  "; renderer stages: vertices %.1f, draws %.1f, textures %.1f, copies %.1f, readback %.1f, present "
                  "%.1f ms, gpu %.1f ms a frame",
                  c[0], c[1], c[2], c[3], c[4], c[5], c[6]);
  }
  char more[160] = "";
  if (s.more > 0) {
    std::snprintf(more, sizeof more,
                  " (and %d more such %s since the last line, the slowest %.1f game frames a second)", s.more,
                  s.more == 1 ? "stretch" : "stretches", s.more_slowest_fps);
  }
  std::printf(
      "frame rate: the game ran at %.1f game frames a second for %.1f s (frames %ld-%ld, scene %s%s%s): slower than "
      "the console's 59.94 - its frames took longer to make than a display retrace (game and renderer %.1f ms a frame, "
      "waiting %.1f ms, the longest frame %.0f ms%s)%s\n",
      s.fps(), ms / 1000.0, s.first_frame, s.last_frame, scene, change[0] ? ", then " : "", change,
      (ms - idle_ms) / frames, idle_ms / frames, static_cast<double>(s.longest_ns) * 1e-6, stages, more);
}

// Each game frame (real-time runs with a window): stretches in which the game ran slower than the console.
void check_frame_rate(long frame) {
  FrameRateWatch::Sample s;
  s.frame = frame;
  s.now_ns = steady_ns(std::chrono::steady_clock::now());
  s.idle_ns = port::idle_ns();
  s.wait_ns = crash::deliberate_wait_ns();
  s.minimized = crash::window_minimized();
  g_rate_scene = diag_game_scene_code_settled(diag_game_scene_code(), g_rate_scene);
  s.scene = g_rate_scene;
  if (render::timing_enabled()) {
    const render::Timing& t = render::timing();
    for (int i = 0; i < static_cast<int>(render::Stage::Count); i++) s.counters[i] = t.cpu_ns[i];
    s.counters[static_cast<int>(render::Stage::Count)] = t.gpu_ns;
  }
  FrameRateWatch::Stretch stretch;
  if (g_rate.frame(s, &stretch)) print_frame_rate(stretch);
}

// Slow frames: a present much later than the previous one, with what the frame did (logged at most every 2 s). A
// deliberate wait since the previous present (crash.h deliberate_wait_ns: the in-game menu, the window not in front
// with Pause, a message box) is not the frame's time: left out (a frame that is slow only by it gets no line).
void check_frame_time(long frame) {
  const auto now = std::chrono::steady_clock::now();
  const uint64_t idle = port::idle_ns();
  const int64_t wait = crash::deliberate_wait_ns();
  const render::Stats& st = render::stats();
  const render::Timing& t = render::timing();
  const double waited = static_cast<double>(std::max<int64_t>(0, wait - g_last_wait)) * 1e-6;
  const double wall = std::max(0.0, std::chrono::duration<double, std::milli>(now - g_last_present).count() - waited);
  if (frame > 2 && wall > kSlowFrameMs) {
    const double since = std::chrono::duration<double>(now - g_last_slow_report).count();
    if (since >= kSlowReportGapS) {
      const double game = std::max(0.0, wall - static_cast<double>(idle - g_last_idle) * 1e-6);
      char stages[192] = "";
      if (render::timing_enabled()) {
        double s[static_cast<int>(render::Stage::Count)];
        for (int i = 0; i < static_cast<int>(render::Stage::Count); i++) {
          s[i] = static_cast<double>(t.cpu_ns[i] - g_last_timing.cpu_ns[i]) * 1e-6;
        }
        std::snprintf(stages, sizeof stages,
                      "; renderer stages: vertices %.1f, draws %.1f, textures %.1f, copies %.1f, readback %.1f, "
                      "present %.1f ms, gpu %.1f ms",
                      s[0], s[1], s[2], s[3], s[4], s[5], static_cast<double>(t.gpu_ns - g_last_timing.gpu_ns) * 1e-6);
      }
      char more[96] = "";
      if (g_slow_unreported > 0) {
        std::snprintf(more, sizeof more, " (and %ld more slow frames since the last line, longest %.0f ms)",
                      g_slow_unreported, g_slow_unreported_max);
      }
      char left_out[64] = "";
      if (waited >= 1.0)
        std::snprintf(left_out, sizeof left_out, " (and %.0f ms of a deliberate wait left out)", waited);
      std::printf(
          "slow frame: %.1f ms (game and renderer %.1f ms, waiting %.1f ms): %llu draws, %llu batches, %llu "
          "texture uploads, %llu EFB copies, %llu pipelines created (%.1f ms)%s; scene %s%s%s\n",
          wall, game, wall - game, (unsigned long long)(st.draws - g_last_stats.draws),
          (unsigned long long)(st.batches - g_last_stats.batches),
          (unsigned long long)(st.texture_uploads - g_last_stats.texture_uploads),
          (unsigned long long)(st.efb_copies - g_last_stats.efb_copies),
          (unsigned long long)(t.pipelines - g_last_timing.pipelines),
          static_cast<double>(t.pipeline_ns - g_last_timing.pipeline_ns) * 1e-6, stages, diag_game_scene(), left_out,
          more);
      g_last_slow_report = now;
      g_slow_unreported = 0;
      g_slow_unreported_max = 0;
    } else {
      g_slow_unreported++;
      g_slow_unreported_max = std::max(g_slow_unreported_max, wall);
    }
  }
  g_last_present = now;
  g_last_idle = idle;
  g_last_wait = wait;
  g_last_stats = st;
  g_last_timing = t;
}

// Once a second: sound gaps and renderer problems that counters show.
void check_counters() {
  const port::audio::OutputInfo a = port::audio::output_info();
  if (a.underruns > g_underruns || a.dropped > g_dropped) {
    std::printf(
        "audio: %llu underruns (gaps in the sound) and %llu dropped blocks in the last second (total %llu, "
        "%llu)\n",
        (unsigned long long)(a.underruns - g_underruns), (unsigned long long)(a.dropped - g_dropped),
        (unsigned long long)a.underruns, (unsigned long long)a.dropped);
  }
  g_underruns = a.underruns;
  g_dropped = a.dropped;
  // the stream on the default device moved with it (Windows' default changed, or the default was unplugged): SDL does
  // that itself, so only the device's name tells (a move of the program's own is logged where it happens)
  if (a.sound_card && a.switches == g_audio_switches && g_audio_device != a.device &&
      (a.route == port::audio::OutputRoute::system_default || a.route == port::audio::OutputRoute::default_instead ||
       a.route == port::audio::OutputRoute::default_open_failed))
    std::printf("audio: the default device is now %s: the sound plays there\n", a.device);
  g_audio_device = a.device;
  g_audio_switches = a.switches;
  const uint64_t unknown = render::stats().unknown_dl_commands;
  if (unknown > g_unknown_dl) {
    std::fprintf(stderr, "render: warning: %llu unknown display list commands in the last second (total %llu)\n",
                 (unsigned long long)(unknown - g_unknown_dl), (unsigned long long)unknown);
  }
  g_unknown_dl = unknown;
}

const char* window_event_name(SDL_EventType type) {
  switch (type) {
    case SDL_EVENT_WINDOW_MINIMIZED:
      return "minimized";
    case SDL_EVENT_WINDOW_MAXIMIZED:
      return "maximized";
    case SDL_EVENT_WINDOW_RESTORED:
      return "restored";
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
      return "focus gained";
    case SDL_EVENT_WINDOW_FOCUS_LOST:
      return "focus lost";
    case SDL_EVENT_WINDOW_ENTER_FULLSCREEN:
      return "fullscreen";
    case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN:
      return "windowed";
    case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
      return "moved to another display";
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
      return "close requested";
    case SDL_EVENT_WINDOW_OCCLUDED:
      return "hidden behind other windows";
    default:
      return nullptr;
  }
}

}  // namespace

void open(const std::string& save_dir, bool unattended, int argc, char** argv) {
  const bool ok = log_open(save_dir);
  std::string cmd;
  for (int i = 0; i < argc; i++) {
    if (i) cmd += ' ';
    const bool quote = std::strchr(argv[i], ' ') != nullptr;
    cmd += quote ? "\"" + std::string(argv[i]) + "\"" : std::string(argv[i]);
  }
  std::printf("Project Zero %s\n", fzgx_version);
  if (ok) std::printf("session log: %s\n", log_path().c_str());
  std::printf("command line: %s\n", cmd.c_str());
  std::error_code ec;
  std::printf("working folder: %s\n", storage::to_utf8(fs::current_path(ec)).c_str());
  // where the printed lines go besides this log: a pipe or a file (tools, tests, scripts), a console (--console), or
  // none (a window program started from Explorer or a shortcut: this log only; console.h)
  std::printf("output: %s\n", console::describe().c_str());
  std::fflush(stdout);
  // crashes, fatal errors and hangs from here on end with a crash / hang report (crash.h)
  crash::install(save_dir, unattended);
  // input script commands (tests): "!report" makes a problem report as F12 does; "!panic" stops the program with an
  // OSPanic, to test what fatal errors leave in the log (tests/scenarios/check_fatal_log.cmake); "!crash" writes to
  // address 0 and "!hang" stops the game thread for good (crash reports, tests/scenarios/check_crash_report.cmake)
  input_script_add_command("report", [] { request_report("!report"); });
  input_script_add_command("panic", [] { OSPanic("diag.cpp", 574, "!panic: a test of the fatal error path"); });
  input_script_add_command("crash", [] { fzgx_dev_crash(); });
  input_script_add_command("hang", [] { fzgx_dev_hang(); });
  for (const char* kind : {"abort", "throw", "overflow", "thread"})
    input_script_add_command(std::string("crash-") + kind, [kind] { fzgx_dev_crash_kind(kind); });
}

std::string window_title() { return std::string("Project Zero - ") + fzgx_version; }

void start(const StartInfo& info) {
  g_info = info;
  g_started = true;
  {
    const render::DeviceInfo d = render::device_info();
    g_graphics_text = d.backend.empty() ? std::string("none") : d.backend;
    if (!d.api.empty()) g_graphics_text += " " + d.api;
    if (!d.gpu.empty()) g_graphics_text += " on " + d.gpu;
    if (!d.driver.empty()) g_graphics_text += " (" + d.driver + ")";
    if (!g_graphics_how.empty()) g_graphics_text += "; " + g_graphics_how;
  }
  header();
  g_manifest_check = std::thread(check_manifest, info.data_dir);
  port::card::set_op_observer(card_op);
  std::atexit([] {
    // a stretch slower than the console that lasted until the end (or whose line waited): its line now
    FrameRateWatch::Stretch stretch;
    if (!g_info.virtual_time && !g_info.headless &&
        g_rate.finish(steady_ns(std::chrono::steady_clock::now()), &stretch))
      print_frame_rate(stretch);
    card_flush();
    report::finish();
    if (g_manifest_check.joinable()) g_manifest_check.join();
  });
  diag_game_install();
  port::set_fatal_hook(fatal);
  SDL_SetLogOutputFunction(
      [](void*, int, SDL_LogPriority priority, const char* message) {
        std::fprintf(priority >= SDL_LOG_PRIORITY_WARN ? stderr : stdout, "SDL: %s\n", message);
      },
      nullptr);
  report::init(info.save_dir, "");
  g_last_present = g_last_slow_report = std::chrono::steady_clock::now();
  g_last_idle = port::idle_ns();
  g_last_wait = crash::deliberate_wait_ns();
  g_last_stats = render::stats();
  g_last_timing = render::timing();
  // the stall catcher (stall.h): real-time runs with a window only (it never changes what the game sees, but test runs
  // in virtual time have no use for it); the watchdog thread of crash::start runs it
  stall::start(!info.headless && !info.virtual_time && info.window != nullptr);
  crash::start(info.watchdog_seconds);  // last: its end-of-program handler runs first
}

void frame(long frame, float display_aspect) {
  log_set_frame(frame);
  crash::frame_presented(frame);  // the watchdog's sign of life
  if (!g_started) return;
  stall::presented(frame);  // the stall catcher's (and its development switch FZGX_TEST_STALL)
  diag_game_frame(frame);
  card_frame(frame);
  if (!g_info.virtual_time) check_frame_time(frame);
  if (!g_info.virtual_time && !g_info.headless) check_frame_rate(frame);
  if (frame % 60 == 0) check_counters();
  report::frame(frame, display_aspect);
}

void audio(const int16_t* stereo, size_t frames) { report::audio(stereo, frames); }

void set_report_key(int scancode) { g_report_key = scancode; }

void set_graphics_api(const std::string& how) { g_graphics_how = how; }

std::string graphics_api_text() { return g_graphics_text.empty() ? std::string("(not started yet)") : g_graphics_text; }

void event(const SDL_Event& e) {
  if (e.type == SDL_EVENT_KEY_DOWN && g_report_key != 0 && (int)e.key.scancode == g_report_key && !e.key.repeat) {
    request_report(SDL_GetScancodeName(e.key.scancode));
  } else if (e.type == SDL_EVENT_WINDOW_RESIZED) {
    g_resize_pending = true;
    g_resize_w = e.window.data1;
    g_resize_h = e.window.data2;
    g_resize_time = std::chrono::steady_clock::now();
  } else if (const char* what = window_event_name(static_cast<SDL_EventType>(e.type))) {
    std::printf("window: %s\n", what);
    if (e.type == SDL_EVENT_WINDOW_MINIMIZED || e.type == SDL_EVENT_WINDOW_RESTORED)
      crash::set_minimized(e.type == SDL_EVENT_WINDOW_MINIMIZED);
  } else if (e.type == SDL_EVENT_QUIT) {
    std::printf("window: the program is asked to quit\n");
  } else if (e.type == SDL_EVENT_AUDIO_DEVICE_ADDED || e.type == SDL_EVENT_AUDIO_DEVICE_REMOVED) {
    if (!e.adevice.recording) {
      const char* name = SDL_GetAudioDeviceName(e.adevice.which);
      std::printf("audio: playback device %s: %s\n", e.type == SDL_EVENT_AUDIO_DEVICE_ADDED ? "added" : "removed",
                  name ? name : "?");
    }
  } else if (e.type == SDL_EVENT_DISPLAY_ADDED || e.type == SDL_EVENT_DISPLAY_REMOVED ||
             e.type == SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED) {
    const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(e.display.displayID);
    std::printf("display: %s (%dx%d at %.2f Hz)\n",
                e.type == SDL_EVENT_DISPLAY_ADDED     ? "added"
                : e.type == SDL_EVENT_DISPLAY_REMOVED ? "removed"
                                                      : "mode changed",
                mode ? mode->w : 0, mode ? mode->h : 0, mode ? mode->refresh_rate : 0.0f);
  }
}

void pump() {
  if (g_resize_pending &&
      std::chrono::steady_clock::now() - g_resize_time > std::chrono::milliseconds(300)) {  // the size settled
    g_resize_pending = false;
    std::printf("window: resized to %dx%d\n", g_resize_w, g_resize_h);
  }
  if (!g_info.window) return;
  static uint32_t s_indicator = 0;
  if (const uint32_t ind = report::indicator(); ind != s_indicator) {
    s_indicator = ind;
    render::set_indicator(ind);  // the square in the corner: visible in fullscreen too
  }
  const std::string note = report::title_note();
  const std::string title = note.empty() ? window_title() : window_title() + " - " + note;
  if (title != g_title) {
    g_title = title;
    SDL_SetWindowTitle(g_info.window, title.c_str());
  }
}

void request_report(const char* how) { report::request(how); }

void fatal(const char* what) { crash::fatal(what); }

void log_fatal_state(const char* what) {
  if (g_card_mu.try_lock()) {
    card_flush_locked();
    g_card_mu.unlock();
  }
  std::fprintf(stderr, "fatal: %s at frame %ld; the state:\n", what, log_frame());
  log_sync();  // first what happened, in case reading the state fails too
  std::vector<char> summary(8192);
  diag_game_summary(summary.data(), summary.size());
  std::fprintf(stderr, "%s", summary.data());
  std::fflush(stderr);
  log_sync();
}

}  // namespace fzgx::app::diag
