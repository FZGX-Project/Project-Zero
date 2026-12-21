// Project Zero (ProjectZero.exe; CMake target fzgx): F-Zero GX as a native program. Application shell: options,
// first-run extraction of the user's disc, window, platform layer, then the game's own entry point (game_main, the
// decompiled main()).
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#include "boot_logo_hold.h"
#include "card/card_internal.h"
#include "card/storage.h"
#include "console.h"
#include "cpu_check.h"
#include "crash.h"
#include "diag.h"
#include "diag_util.h"
#include "problem_report.h"
#include "disc_texts.h"
#include "dol_assets.h"
#include "frame_pacer.h"
#include "dolphin/pad.h"
#include "extract.h"
#include "input_script.h"
#include "mem_log.h"
#include "pad/host_gamepads.h"
#include "parity.h"
#include "port.h"
#include "profiler.h"
#include "save_notices.h"
#include "settings.h"
#include "stall.h"
#include "stall_marker.h"
#include "ui/fps_counter.h"
#include "ui/game_menu.h"
#include "ui/launcher.h"
#include "ui/ui.h"
#include "version.h"
#include "vi/vi_port.h"

#if __has_include("render.h")
#include "render.h"
#define FZGX_HAVE_RENDER 1
#endif
#if __has_include("audio/audio_port.h")
#include "audio/audio_port.h"
#include "cri/cri_port.h"
#define FZGX_HAVE_AUDIO 1
#endif

extern "C" void game_main(void);  // the game's main() from main.dol (src/game/dol)
// The original's debug keys (main.rel car.c; the retail game never turns them on, game.c turns them off when a
// race starts or ends): X on controller 2 hands the players' machines to the computer and back.
extern "C" void car_set_debug_keys(uint8_t on);
// 0.4.0 development checks (src/game/main/car.c, shadowmap.c): the measured model draw times that are not 0 and the
// largest ("!expect-lod-costs"), and the machines' shadows drawn again after a change of the shadow quality, the
// internal resolution or the edge smoothing (car_port_shadows_redraw asks for it: shadows_follow_efb below)
extern "C" void car_port_lod_cost_stats(uint32_t* nonzero, uint32_t* largest);
extern "C" uint32_t car_port_shadows_redrawn(void);
extern "C" void car_port_shadows_redraw(void);
// Development commands that change the game's state (dev_commands.c): "!unlock-all".
extern "C" void dev_unlock_all(void);
// "!tickets=N" sets the ticket count, "!progress" prints the shop's part of the game progress (dev_commands.c).
extern "C" void dev_set_tickets(uint32_t tickets);
extern "C" void dev_print_progress(const char* label);
extern "C" void dev_print_music(const char* label);
extern "C" void dev_print_records_panel(const char* label);
extern "C" void dev_unlock_diamond_cup(void);
// "!captions", "!spares", "!car", "!bgm" print, "!rivals-energy=N" sets the computer machines' energy, "!ko=N" player
// 1's knock-outs (dev_commands.c; docs/STATUS.md "Hidden features and techniques").
extern "C" void dev_print_captions(const char* label);
extern "C" void dev_print_spares(const char* label);
extern "C" void dev_print_car(const char* label);
// "!record[=LABEL]": the time attack record of the race's course and player 1's place in it (dev_commands.c)
extern "C" void dev_print_record(const char* label);
// "!standings[=LABEL]": the total ranking of the race's players / racers with their points (dev_commands.c)
extern "C" void dev_print_standings(const char* label);
extern "C" void dev_set_rivals_energy(uint32_t energy);
extern "C" void dev_set_ko(uint32_t count);
extern "C" void* dev_music_player(void);
extern "C" int32_t dev_autopilot_frame(void);
extern "C" void dev_autopilot_reset(void);
// the commands of the unlock checks (dev_commands.c; docs/STATUS.md "Unlock conditions"): dev_command(name, run)
// knows / runs "!unlocks", "!cup-cleared", "!part-available", "!story-unlock", "!unlock-master-class", "!rivals-weak"
// and "!captures" / "!staff-roll" (the race captures of the staff roll and the staff roll, 0.6.0), "!results" and
// "!ax-course" (0.7.0), "!story-cleared", "!staff-ghost" and "!ghosts" (0.8.0); dev_frame() once per frame
extern "C" int32_t dev_command(const char* command, int32_t run);
extern "C" void dev_frame(void);
// "!wait-EVENT" of input scripts (input_script.h): has the game event happened (poll 0: is it known)?
extern "C" int32_t dev_wait_event(const char* event, int32_t poll);
// "!pilot" (dev_pilot.c): the stick X with which player 1 steers this frame, kDevPilotNoRace when he drives nothing.
extern "C" int32_t dev_pilot_frame(long frame);
constexpr int32_t kDevPilotNoRace = 0x7FFF;
constexpr int32_t kDevPilotSpin = 0x10000;  // dev_pilot.c DEV_PILOT_SPIN: Z held too (a spin attack)
constexpr int32_t kDevPilotIdle = 0x20000;  // dev_pilot.c DEV_PILOT_IDLE: no A
constexpr int32_t kDevPilotL = 0x40000;      // dev_pilot.c DEV_PILOT_L: L held too ("!pilot-snake")
constexpr int32_t kDevPilotR = 0x80000;      // dev_pilot.c DEV_PILOT_R: R held too
constexpr int32_t kDevPilotBoost = 0x100000; // dev_pilot.c DEV_PILOT_BOOST: Y (a boost)
// "!pilot-hunt" (dev_pilot.c): the pilot aims at the nearest computer machine and spin-attacks it when it is close.
extern "C" void dev_pilot_set_hunt(int32_t on);
// "!pilot-snake" (dev_pilot.c): the pilot snakes on the straights and boosts (staff ghost time attacks).
extern "C" void dev_pilot_set_snake(int32_t on);

namespace {

namespace fs = std::filesystem;

struct Options {
  std::string data_dir;
  std::string save_dir;
  std::string disc;
  bool headless = false;
  // nobody can answer a message box: --headless, or a window that is never shown (window_never_shown). Decided once
  // in main: a crash, a fatal error or a hang writes its report and ends the program with its exit code without a box,
  // the system's error windows are off, and start-up errors go to standard error only (docs/DIAGNOSTICS.md)
  bool unattended = false;
  bool restore_saves = false;  // --restore-saves: restore save backups by choice instead of playing
  // --import-save F (repeatable): import GameCube / Dolphin saves instead of playing
  std::vector<std::string> import_saves;
  bool virtual_time = false;
  bool fullscreen = false;
  int scale = 2;
  // --renderer vulkan|opengl: the graphics API for this run, exactly that one (wins over the settings, never falls
  // back to the other API); empty: a player's setting, Vulkan for headless and scripted runs (docs/SETTINGS.md
  // "Graphics API")
  std::string renderer;
  // the launcher (docs/SETTINGS.md): --launcher shows it although it is switched off, --no-launcher skips it; options
  // given on the command line win over the settings file for this run (and are not saved into it)
  bool launcher = false, no_launcher = false;
  bool data_given = false, disc_given = false, scale_given = false;
  std::string aspect;       // --aspect: the ultrawide option's aspect_ratio for this run (docs/WIDESCREEN.md)
  int hud_spread = -1;      // --hud-spread N / --hud-position P: its HUD placement 0..100 (-1: not given)
  std::string hud_option;   // ... the option's name as given (left out of the in-game menu's restart when changed)
  // development / bring-up
  long frames = 0;          // exit after this many presented frames (0: run normally)
  std::string dump_dir;     // save presented frames as PNG here
  long dump_every = 60;     // ... every N frames
  long dump_from = 0;       // ... from this frame on
  float dump_screen = 0.0f; // ... as a screen of this aspect shows them (--dump-screen; 0: the picture alone)
  std::string input_script; // scripted controller input (input_script.h)
  std::string audio_out;    // write the mixed audio output to this WAV file
  bool null_audio = false;  // audio into a silent device that plays like a sound card (audio_port.h)
  std::string movie_sync;   // A/V sync log of the movies (cri_port.h)
  bool perf = false;        // print frame timing once per second
  std::string perf_csv;     // write the timing of every presented frame to this CSV file
  std::string profile;      // sampling profiler output (profiler.h)
  long profile_from = 0;    // ... sampling starts at this presented frame
  long profile_to = 0;      // ... and stops after this one (0: at exit)
  std::string mem_log;      // memory and resource log of a long session (mem_log.h)
  long mem_every = 600;     // ... a line every N presented frames (and at every scene change)
  double watchdog = 10.0;   // hang report after this many seconds without a new picture (crash.h); 0: off
  std::string state_log;   // frame-by-frame comparison with the original: the state of every race frame (parity.h)
  std::string race_input;   // ... and the controllers from race frame 0 on
  std::string resync;       // ... the original's state log that replaces ours at every race frame
  std::string resync_map;   // ... and the field map for it (development only)
  std::string ui_dump;      // the launcher's pages as PNG files into this folder (headless; ui/launcher.h)
  std::string ui_script;    // ... driven by this script
  int ui_width = 1280, ui_height = 720;
  int interp = 0;           // --interp N: N-1 interpolated pictures per game picture (prototype, docs/FRAMERATE.md)
  bool interp_residual = false;  // --interp-residual: each newest picture replayed at t = 0 against the one before
  // frame rate (docs/FRAMERATE.md): --frame-rate fixed60 / unlocked and --frame-limit N win over the settings (-1: the
  // settings; headless and scripted runs without them: fixed 60); --frame-stress K (development)
  int frame_rate = -1, frame_limit = -1, frame_stress = 0, frame_switch = 0;
  // --deflicker: display copies with the console's deflicker filter, as the game asks (development: the console look;
  // players always get the sharp picture without it, docs/RENDERER.md "Display copies: the deflicker filter")
  bool deflicker = false;
  // --edge-smoothing / --post-smoothing: the anti-aliasing settings for this run (settings::EdgeSmoothing /
  // PostSmoothing; -1: not given - headless runs then have both off, windowed runs, scripted ones included, take
  // settings.ini's values like the other picture settings)
  int edge_smoothing = -1, post_smoothing = -1;
  // --scaling, --sharpening, --texture-filter, --texture-sharpness, --anisotropic, --shadow-quality, --brightness,
  // --console-colour (0.4.0; settings::run_options(), in its order): the graphics options for this run, as the
  // anti-aliasing ones above (not given: the settings, headless runs the defaults)
  struct Given {
    bool given = false;
    int value = 0;  // settings::run_option_value
  };
  std::vector<Given> picture = std::vector<Given>(fzgx::app::settings::run_options().size());
  // --lod-costs zero|measured (development): the machines' draw times measured at a race's start
  // are stored as measured (as 0.3.0) instead of 0 (port/vi set_lod_costs_measured)
  bool lod_costs_measured = false;
  // --boot-logo-hold N (development): the retraces the start-up logo is held after the game's own logo frames
  // (VIHoldBootLogo), in any run; -1: not given (boot_logo_hold.h: the rule)
  long boot_logo_hold = -1;
  // --input-history-minutes N: a problem report's input.txt keeps the last N minutes (1..60; 0: the default 2), so a
  // whole race a player recorded can be played again (docs/DIAGNOSTICS.md "Problem reports")
  int input_history_minutes = 0;
  // --problem-reports (1.0.1): problem reports (the report key, F12) and the memory buffers of the last moments they and
  // the crash and hang reports save (pictures, sound, input); off without it (docs/DIAGNOSTICS.md "Problem reports")
  bool problem_reports = false;
};

#ifdef FZGX_HAVE_RENDER
// --perf / --perf-csv: timing of every presented frame. "frame" = host time between two presents, "cpu" = the part
// of it in which game code (or the renderer called by it) ran, i.e. not waiting for the retrace or the disc; the
// renderer's stages are part of "cpu"; "gpu" = GPU time of the command buffers finished in that interval.
class PerfMeter {
 public:
  static constexpr int kStages = (int)fzgx::render::Stage::Count;
  static constexpr double kBudgetMs = 1000.0 * 1001.0 / 60000.0;  // one NTSC retrace (16.68 ms)

  bool open(const Options& o) {
    print_ = o.perf;
    if (!o.perf_csv.empty()) {
      csv_ = std::fopen(o.perf_csv.c_str(), "w");
      if (!csv_) return false;
      std::fprintf(csv_, "frame,frame_ms,cpu_ms,vertices_ms,draws_ms,textures_ms,copies_ms,readback_ms,present_ms,gpu_ms,"
                         "primitives,batches,texture_uploads\n");
    }
    fzgx::render::set_timing(true);
    last_ = std::chrono::steady_clock::now();
    return true;
  }

  // Called after each present.
  void frame(long frame) {
    const auto now = std::chrono::steady_clock::now();
    const uint64_t idle = fzgx::port::idle_ns();
    const fzgx::render::Timing& t = fzgx::render::timing();
    const fzgx::render::Stats& st = fzgx::render::stats();
    const double wall = std::chrono::duration<double, std::milli>(now - last_).count();
    const double cpu = std::max(0.0, wall - (double)(idle - last_idle_) * 1e-6);
    double stage[kStages], render = 0;
    for (int i = 0; i < kStages; i++) render += stage[i] = (double)(t.cpu_ns[i] - last_t_.cpu_ns[i]) * 1e-6;
    const double gpu = (double)(t.gpu_ns - last_t_.gpu_ns) * 1e-6;
    if (csv_)
      std::fprintf(csv_, "%ld,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%llu,%llu,%llu\n", frame, wall, cpu, stage[0],
                   stage[1], stage[2], stage[3], stage[4], stage[5], gpu, (unsigned long long)(st.draws - last_stats_.draws),
                   (unsigned long long)(st.batches - last_stats_.batches),
                   (unsigned long long)(st.texture_uploads - last_stats_.texture_uploads));
    win_.add(wall, cpu, render, stage, gpu);
    all_.add(wall, cpu, render, stage, gpu);
    if (print_ && win_.n >= 60) {
      report("perf", frame, win_);
      win_ = Acc{};
    }
    last_ = now;
    last_idle_ = idle;
    last_t_ = t;
    last_stats_ = st;
  }

  void finish(long frame) {
    if (print_) {
      report("perf total", frame, all_);
      const fzgx::render::Timing& t = fzgx::render::timing();
      std::printf("[perf] pipelines created %llu (%.1f ms)\n", (unsigned long long)t.pipelines,
                  (double)t.pipeline_ns * 1e-6);
      if (t.efb_resolves)  // edge smoothing (docs/RENDERER.md "Edge smoothing")
        std::printf("[perf] EFB resolves %llu\n", (unsigned long long)t.efb_resolves);
      std::fflush(stdout);
    }
    if (csv_) std::fclose(csv_), csv_ = nullptr;
  }

 private:
  struct Acc {
    long n = 0, cpu_over = 0, missed = 0;
    double wall = 0, wall_max = 0, cpu = 0, cpu_max = 0, render = 0, stage[kStages] = {}, gpu = 0;
    void add(double w, double c, double r, const double* s, double g) {
      n++;
      wall += w, cpu += c, render += r, gpu += g;
      wall_max = std::max(wall_max, w), cpu_max = std::max(cpu_max, c);
      for (int i = 0; i < kStages; i++) stage[i] += s[i];
      if (c > kBudgetMs) cpu_over++;
      if (w > 1.5 * kBudgetMs) missed++;
    }
  };

  static void report(const char* what, long frame, const Acc& a) {
    if (!a.n) return;
    const double n = (double)a.n;
    std::printf("[%s %ld] %.1f fps | frame %.2f max %.2f | cpu %.2f max %.2f | renderer %.2f (vtx %.2f draw %.2f tex %.2f "
                "copy %.2f read %.2f present %.2f) | gpu %.2f | cpu>16.7ms %ld | missed retraces %ld\n",
                what, frame, a.wall > 0 ? 1000.0 * n / a.wall : 0.0, a.wall / n, a.wall_max, a.cpu / n, a.cpu_max,
                a.render / n, a.stage[0] / n, a.stage[1] / n, a.stage[2] / n, a.stage[3] / n, a.stage[4] / n, a.stage[5] / n,
                a.gpu / n, a.cpu_over, a.missed);
    std::fflush(stdout);
  }

  bool print_ = false;
  std::FILE* csv_ = nullptr;
  std::chrono::steady_clock::time_point last_;
  uint64_t last_idle_ = 0;
  fzgx::render::Timing last_t_{};
  fzgx::render::Stats last_stats_{};
  Acc win_, all_;
};
PerfMeter g_perf;
#endif

#ifdef FZGX_HAVE_AUDIO
// --audio-out: the mixed output (48 kHz stereo s16, what the device would play) as a WAV file. The header is
// completed when the program ends (also through std::exit at --frames).
struct WavWriter {
  std::FILE* f = nullptr;
  uint64_t frames = 0;

  bool open(const std::string& path) {
    f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    uint8_t header[44] = {};
    std::fwrite(header, 1, sizeof header, f);  // written again by close()
    return true;
  }
  void write(const int16_t* stereo, size_t n) {
    if (!f) return;
    uint8_t buf[4 * 512];
    while (n > 0) {
      const size_t k = n < 512 ? n : 512;
      for (size_t i = 0; i < 2 * k; i++) {
        const uint16_t v = static_cast<uint16_t>(stereo[i]);
        buf[2 * i] = static_cast<uint8_t>(v);
        buf[2 * i + 1] = static_cast<uint8_t>(v >> 8);
      }
      std::fwrite(buf, 4, k, f);
      frames += k;
      stereo += 2 * k;
      n -= k;
    }
  }
  void close() {
    if (!f) return;
    const uint32_t rate = fzgx::port::audio::kOutRate, data = static_cast<uint32_t>(frames * 4);
    uint8_t h[44];
    auto put32 = [&h](int at, uint32_t v) {
      for (int i = 0; i < 4; i++) h[at + i] = static_cast<uint8_t>(v >> (8 * i));
    };
    auto put16 = [&h](int at, uint16_t v) {
      h[at] = static_cast<uint8_t>(v);
      h[at + 1] = static_cast<uint8_t>(v >> 8);
    };
    std::memcpy(h, "RIFF", 4);
    put32(4, 36 + data);
    std::memcpy(h + 8, "WAVEfmt ", 8);
    put32(16, 16);
    put16(20, 1);  // PCM
    put16(22, 2);  // stereo
    put32(24, rate);
    put32(28, rate * 4);
    put16(32, 4);
    put16(34, 16);
    std::memcpy(h + 36, "data", 4);
    put32(40, data);
    std::fseek(f, 0, SEEK_SET);
    std::fwrite(h, 1, sizeof h, f);
    std::fclose(f);
    f = nullptr;
  }
};
WavWriter g_wav;
#endif

// "!autopilot" of input scripts (dev_commands.c)
bool g_autopilot = false;
// "!pilot" (1: drives player 1) / "!pilot-log" (2: only prints what it would do, FZGX_PILOT_LOG=1) of input scripts
int g_pilot = 0;
// "!pilot-resume": "!pilot" that gives controller 1 back to the script's own line when it stops steering
bool g_pilot_resume = false;

// Development commands of the settings (docs/SETTINGS.md "Tests"), each also asked as "name?" while the script loads:
// "!menu" opens the in-game menu as F1 does (a window only); "!menu=FILE" opens it at the game's next frame and runs
// the UI script FILE (relative to the input script's folder; ui/launcher.h's commands plus "close") while the game
// waits; "!host=N" gives controller N back to the host's devices (the keyboard below, as input.ini maps it) until a
// script line for it; "!keys=K1,K2" holds these keys (SDL key names, "none": no key) on a test keyboard that replaces
// the real one (also headless); "!pad[=LABEL]" prints what the game read from each controller at its last PADRead:
// "pad LABEL: 1[A START] 2[-] 3[off] 4[off]". The frame-rate counter (ui/fps_counter.h; shown in a scripted run only
// with FZGX_FPS_TEST=1): "!fps-key" presses its hotkey as the system delivers it, "!fps-check=LABEL" prints where it is
// and writes its overlay as fps_counter_LABEL.png into the --dump folder (else the save folder). "!edge-smoothing=MODE"
// and "!post-smoothing=MODE" switch the anti-aliasing, "!expect-edge[=MODE]" and "!expect-post[=MODE]" check what the
// renderer runs (below). The other graphics options (0.4.0): "!scaling=MODE", "!sharpening=N", "!texture-filter=MODE",
// "!texture-sharpness=N", "!anisotropic=MODE", "!shadow-quality=Q", "!brightness=N", "!console-colour=MODE" switch them
// live (the values of their command-line switches), "!expect-texture-filter[=MODE]", "!expect-anisotropic[=MODE]",
// "!expect-shadow[=Q]" and "!expect-console-colour[=MODE]" check what the renderer runs, "!window-dump=NAME" writes the
// picture as the window shows it, and "!expect-lod-costs" checks the machines' stored draw times (below).
// "!not-in-front=N" (1..100000; also headless): the game's window counts as not in front for N checks, as if the player
// had switched to another window: with the setting "When the game window is not in front" = Pause the game waits N
// checks of about 10 ms at its next event pump, with Keep running it runs on (ui/game_menu.h
// game_menu_simulate_not_in_front; a test never sees a real window's focus).
// "!audio-device=gone" / "!audio-device=back" (a sound card's stream only; elsewhere nothing happens): no playback
// device counts as connected, as if the player had unplugged the chosen sound card / SDL's list counts again; the sound
// follows at the next event pump (audio_port.h check_output_device, detail::set_output_devices_for_test; a test never
// unplugs a real device).
std::string g_input_script_dir;
std::string g_dev_dump_dir;  // --dump, else --save
// The failed "!expect-edge=MODE" / "!expect-post=MODE" checks of the input script: the run goes on to its end and then
// exits with code 1 instead of 0 (tests see the reason on standard error).
int g_dev_expect_failures = 0;
// The 0.4.0 graphics options the input script's commands switch ("!sharpening=N", ...): the run's settings at the
// first such command (the in-game menu's, ui/game_menu.h), then changed by them; the window of "!window-dump" (none:
// headless).
fzgx::app::settings::Settings g_dev_picture;
bool g_dev_picture_set = false;
SDL_Window* g_dev_window = nullptr;

// "!expect-...=NAME" of an option: prints "<what> in use: <name of what runs>" and counts a failure (the run ends with
// exit code 1) when NAME is given and differs; false when NAME is no value of the option.
bool dev_expect(const std::string& c, bool probe, const char* command, const char* what, const std::string& in_use,
                const std::vector<std::string>& names) {
  const std::string head = std::string("expect-") + command;
  if (c != head && c.rfind(head + "=", 0) != 0) return false;
  std::string want;
  if (c.size() > head.size()) {
    want = c.substr(head.size() + 1);
    if (std::find(names.begin(), names.end(), want) == names.end()) return false;
  }
  if (probe) return true;
  std::printf("%s in use: %s\n", what, in_use.c_str());
  std::fflush(stdout);
  if (!want.empty() && want != in_use) {
    std::fprintf(stderr, "%s=%s failed: the renderer runs %s\n", head.c_str(), want.c_str(), in_use.c_str());
    std::fflush(stderr);
    g_dev_expect_failures++;
  }
  return true;
}

bool settings_dev_command(const std::string& command) {
  const bool probe = !command.empty() && command.back() == '?';
  const std::string c = probe ? command.substr(0, command.size() - 1) : command;
  if (c == "fps-key") {
    if (!probe) fzgx::app::ui::fps_counter_inject_key();
    return true;
  }
  if (c.rfind("fps-check=", 0) == 0 && c.size() > 10) {
    if (!probe) fzgx::app::ui::fps_counter_check(c.substr(10), g_dev_dump_dir);
    return true;
  }
#ifdef FZGX_HAVE_RENDER
  // "!edge-smoothing=MODE" (off, msaa2 .. ssaa8): the setting switched live as the in-game menu does it (tests of a
  // switch during a race; docs/RENDERER.md "Edge smoothing"); settings.ini is not changed
  if (c.rfind("edge-smoothing=", 0) == 0) {
    namespace sts = fzgx::app::settings;
    const sts::Field* f = sts::find_field("graphics", "edge_smoothing");
    int mode = -1;
    for (int k = 0; f && k < f->name_count; k++)
      if (c.compare(15, std::string::npos, f->names[k]) == 0) mode = k;
    if (mode < 0) return false;
    if (!probe) {
      fzgx::render::set_edge_smoothing(sts::edge_samples(mode), sts::edge_sample_shading(mode));
      std::printf("edge smoothing: %s\n", f->names[mode]);
      std::fflush(stdout);
    }
    return true;
  }
  // "!post-smoothing=MODE" (off, fxaa, smaa): switches the post-process smoothing as the in-game menu does, from the
  // next display copy on (render.h set_post_smoothing; the renderer only, the settings stay; ctest
  // scenario_post_smoothing_live)
  if (c.rfind("post-smoothing=", 0) == 0) {
    const fzgx::app::settings::Field* f = fzgx::app::settings::find_field("graphics", "post_smoothing");
    int mode = -1;
    for (int k = 0; f && k < f->name_count; k++)
      if (c.substr(15) == f->names[k]) mode = k;
    if (mode < 0) return false;
    if (!probe) fzgx::render::set_post_smoothing((fzgx::render::PostAA)mode);
    return true;
  }
  // "!expect-edge=MODE" (off, msaa2 .. ssaa8): the edge smoothing the renderer runs (render::edge_samples and
  // edge_sample_shading, not the setting) must be MODE, else the run fails (g_dev_expect_failures; also on a GPU that
  // offers fewer samples: for tests). A switch takes effect between two frames or after the next display copy: check a
  // few frames after "!edge-smoothing". Prints "edge smoothing in use: MODE" (what runs); "!expect-edge" without a mode
  // only prints that line (run_scenario.cmake -DEDGE=MODE expects it with the mode of --edge-smoothing).
  // "!expect-post=MODE" / "!expect-post" (off, fxaa, smaa): the same for the post-process smoothing the display copies
  // get (render::post_smoothing_in_use: off when the mode set cannot run, its pipelines, programs or textures could not
  // be made; "post-process smoothing in use: MODE"). Check after the next display copy, which takes the mode.
  if (c == "expect-edge" || c.rfind("expect-edge=", 0) == 0 || c == "expect-post" || c.rfind("expect-post=", 0) == 0) {
    namespace sts = fzgx::app::settings;
    const bool edge = c.compare(0, 11, "expect-edge") == 0;
    const sts::Field* f = sts::find_field("graphics", edge ? "edge_smoothing" : "post_smoothing");
    int want = -1;  // (-1: no mode given)
    if (c.size() > 11) {  // "=MODE" (an empty or unknown MODE is no command)
      for (int k = 0; f && k < f->name_count; k++)
        if (c.compare(12, std::string::npos, f->names[k]) == 0) want = k;
      if (want < 0) return false;
    }
    if (probe) return true;
    int in_use = -1;
    const int samples = fzgx::render::edge_samples();
    const bool shading = fzgx::render::edge_sample_shading();
    if (!edge) {
      in_use = (int)fzgx::render::post_smoothing_in_use();
    } else {
      for (int k = 0; f && k < f->name_count; k++)
        if (sts::edge_samples(k) == samples && sts::edge_sample_shading(k) == shading) in_use = k;
    }
    char runs[64];
    if (f && in_use >= 0 && in_use < f->name_count)
      std::snprintf(runs, sizeof runs, "%s", f->names[in_use]);
    else  // (a sample count of no setting)
      std::snprintf(runs, sizeof runs, "%d samples%s", samples, shading ? ", every sample shaded" : "");
    std::printf("%s in use: %s\n", edge ? "edge smoothing" : "post-process smoothing", runs);
    std::fflush(stdout);
    if (want >= 0 && want != in_use) {
      std::fprintf(stderr, "expect-%s=%s failed: the renderer runs %s\n", edge ? "edge" : "post", f->names[want], runs);
      std::fflush(stderr);
      g_dev_expect_failures++;
    }
    return true;
  }
  {  // 0.4.0: "!sharpening=60" ... (the options of settings::run_options), live as the in-game menu switches them
    namespace sts = fzgx::app::settings;
    for (const sts::RunOption& ro : sts::run_options()) {
      const std::string head = std::string(ro.command) + "=";
      if (c.rfind(head, 0) != 0) continue;
      int value = 0;
      if (!sts::parse_run_option(ro, c.substr(head.size()), value)) return false;
      if (probe) return true;
      if (!g_dev_picture_set) g_dev_picture = fzgx::app::ui::game_menu_settings(), g_dev_picture_set = true;
      sts::set_run_option(ro, g_dev_picture, value);
      fzgx::app::ui::apply_picture_options(g_dev_picture);  // (settings.ini is not changed)
      std::printf("%s: %s\n", ro.command, sts::run_option_name(ro, value).c_str());
      std::fflush(stdout);
      return true;
    }
    // "!expect-texture-filter[=MODE]", "!expect-anisotropic[=MODE]", "!expect-shadow[=Q]", "!expect-console-colour
    // [=MODE]": what the renderer runs (anisotropic: "game" while the game's own is in use, else the count forced as
    // limited by the graphics card, so 16x forced on plain OpenGL 4.1 runs "1x"); "!expect-shadow" also prints the
    // shadows drawn again since the start ("shadows drawn again: N")
    const fzgx::render::TextureOptions t = fzgx::render::texture_options();
    static const std::vector<std::string> filters = {"game", "bilinear", "nearest"};
    if (dev_expect(c, probe, "texture-filter", "texture filter", filters[std::min<int>((int)t.filter, 2)], filters))
      return true;
    static const std::vector<std::string> anisos = {"game", "1x", "2x", "4x", "8x", "16x"};
    const int aniso = t.aniso > 0 ? std::min(t.aniso, fzgx::render::max_anisotropy()) : 0;
    if (dev_expect(c, probe, "anisotropic", "anisotropic filtering",
                   aniso == 0 ? "game" : std::to_string(aniso) + "x", anisos))
      return true;
    static const std::vector<std::string> shadows = {"normal", "high", "very_high"};
    const int mult = fzgx::render::shadow_quality();
    if (dev_expect(c, probe, "shadow", "shadow quality", shadows[mult >= 4 ? 2 : mult >= 2 ? 1 : 0], shadows)) {
      if (!probe) std::printf("shadows drawn again: %u\n", (unsigned)car_port_shadows_redrawn());
      return true;
    }
    static const std::vector<std::string> colours = {"off", "on"};
    if (dev_expect(c, probe, "console-colour", "console colours", colours[fzgx::render::console_colour() ? 1 : 0],
                   colours))
      return true;
  }
  // "!window-dump=NAME": the picture as the window shows it now (render.h read_window_rgba: the window's options
  // applied, no UI) into window_NAME.png of the --dump folder (else the save folder); the window's size, headless
  // 1280 x 960
  if (c.rfind("window-dump=", 0) == 0 && c.size() > 12) {
    if (probe) return true;
    int ww = 1280, wh = 960;
    if (g_dev_window) SDL_GetWindowSizeInPixels(g_dev_window, &ww, &wh);
    std::vector<uint8_t> rgba;
    int w = 0, h = 0;
    const std::string name = c.substr(12);
    if (fzgx::render::read_window_rgba(ww, wh, rgba, w, h)) {
      fzgx::render::write_png((fs::path(g_dev_dump_dir) / ("window_" + name + ".png")).string(), rgba.data(), w, h);
      std::printf("window dump %s: %dx%d\n", name.c_str(), w, h);
    } else {
      std::printf("window dump %s: not available (the renderer cannot compose the window's picture)\n", name.c_str());
    }
    std::fflush(stdout);
    return true;
  }
#endif
  // "!expect-lod-costs": the machines' draw times stored at the race's start (car.c
  // car_models_measure_lod) must all be 0, or with --lod-costs measured some must not be ("lod costs (MODE): N not 0,
  // largest L us"); else the run fails at its end (g_dev_expect_failures). After the race has started.
  if (c == "expect-lod-costs") {
    if (probe) return true;
    uint32_t nonzero = 0, largest = 0;
    car_port_lod_cost_stats(&nonzero, &largest);
    const bool measured = fzgx::port::vi::lod_costs_measured();
    std::printf("lod costs (%s): %u not 0, largest %u us\n", measured ? "measured" : "zero", (unsigned)nonzero,
                (unsigned)largest);
    std::fflush(stdout);
    if (measured ? nonzero == 0 : nonzero != 0) {
      std::fprintf(stderr, "expect-lod-costs failed: %s\n",
                   measured ? "--lod-costs measured stored no time" : "a draw time is not 0");
      std::fflush(stderr);
      g_dev_expect_failures++;
    }
    return true;
  }
  if (c == "menu") {  // as F1 (a window only; FZGX_MENU_TEST=close:N closes it again, game_menu.h)
    if (!probe) fzgx::app::ui::game_menu_request_open();
    return true;
  }
  if (c.rfind("not-in-front=", 0) == 0) {  // the window not in front for N checks (above)
    char* end = nullptr;
    const long n = std::strtol(c.c_str() + 13, &end, 10);
    if (c.size() == 13 || *end != 0 || n < 1 || n > 100000) return false;
    if (!probe) fzgx::app::ui::game_menu_simulate_not_in_front((int)n);
    return true;
  }
#ifdef FZGX_HAVE_AUDIO
  if (c == "audio-device=gone" || c == "audio-device=back") {  // the chosen sound card unplugged / back (above)
    if (probe) return true;
    namespace dev_audio = fzgx::port::audio::detail;
    const bool gone = c == "audio-device=gone";
    if (gone)
      dev_audio::set_output_devices_for_test([] { return std::vector<dev_audio::OutputDevice>(); });
    else
      dev_audio::set_output_devices_for_test({});
    std::printf("audio test: %s\n", gone ? "no playback device is connected" : "SDL's playback devices again");
    std::fflush(stdout);
    return true;
  }
#endif
  if (c.rfind("menu=", 0) == 0) {
    fs::path p = fzgx::port::storage::from_utf8(c.substr(5));
    if (p.is_relative()) p = fzgx::port::storage::from_utf8(g_input_script_dir) / p;
    std::error_code ec;
    if (probe) return fs::is_regular_file(p, ec);
    fzgx::app::ui::game_menu_request_script(fzgx::port::storage::to_utf8(p));
    return true;
  }
  if (c.rfind("host=", 0) == 0) {
    const int port = std::atoi(c.c_str() + 5);
    if (port < 1 || port > PAD_MAX_CONTROLLERS) return false;
    if (!probe) fzgx::port::pad::set_injected_input(port - 1, nullptr);
    return true;
  }
  if (c.rfind("keys=", 0) == 0) {
    static bool keys[SDL_SCANCODE_COUNT];
    std::fill(std::begin(keys), std::end(keys), false);
    std::string list = c.substr(5) + ",";
    for (size_t at = 0, comma; (comma = list.find(',', at)) != std::string::npos; at = comma + 1) {
      const std::string name = list.substr(at, comma - at);
      if (name.empty() || name == "none") continue;
      const SDL_Scancode sc = SDL_GetScancodeFromName(name.c_str());
      if (sc == SDL_SCANCODE_UNKNOWN) return false;
      keys[sc] = true;
    }
    if (!probe) fzgx::port::pad::set_test_keyboard(keys, SDL_SCANCODE_COUNT);
    return true;
  }
  if (c == "pad" || c.rfind("pad=", 0) == 0) {
    if (probe) return true;
    static const struct {
      uint16_t bit;
      const char* name;
    } kButtons[] = {{PAD_BUTTON_A, "A"},       {PAD_BUTTON_B, "B"},         {PAD_BUTTON_X, "X"},
                    {PAD_BUTTON_Y, "Y"},       {PAD_TRIGGER_Z, "Z"},        {PAD_BUTTON_START, "START"},
                    {PAD_TRIGGER_L, "L"},      {PAD_TRIGGER_R, "R"},        {PAD_BUTTON_UP, "UP"},
                    {PAD_BUTTON_DOWN, "DOWN"}, {PAD_BUTTON_LEFT, "LEFT"},   {PAD_BUTTON_RIGHT, "RIGHT"}};
    std::string line = "pad" + (c.size() > 4 ? " " + c.substr(4) : std::string()) + ":";
    for (int port = 0; port < PAD_MAX_CONTROLLERS; port++) {
      PADStatus s{};
      std::string held;
      if (!fzgx::port::pad::last_input(port, &s)) {
        held = "off";
      } else {
        for (const auto& b : kButtons)
          if (s.button & b.bit) held += (held.empty() ? "" : " ") + std::string(b.name);
        if (held.empty()) held = "-";
      }
      line += " " + std::to_string(port + 1) + "[" + held + "]";
    }
    std::printf("%s\n", line.c_str());
    std::fflush(stdout);
    return true;
  }
  return false;
}

// Frame dumps show the picture as the screen shows it: in the game's 16:9 mode (VISetDisplayAspect) the anamorphic
// display copy is widened by aspect / (4/3) (640x448 -> 853x448 at --scale 1), as a 16:9 TV stretches it; 4:3
// pictures are written unchanged. With the ultrawide option the EFB has more columns than rows per native pixel
// (render.h set_wide_aspect): the copy is then resized to the shape of its aspect (diag_util.h fit_to_aspect; linear
// filter / averaging in 16.16 fixed point: dumps stay byte-identical between runs).
// With --dump-screen A the picture is then put on a black canvas of the shape of a screen of aspect A, as a window of
// that shape shows it (diag_util.h letterbox_to_screen: e.g. a 4:3 race on a 21:9 screen has bars left and right).
float g_dump_screen = 0.0f;
void widen_rgba(std::vector<uint8_t>& rgba, int& w, int& h, float aspect) {
#ifdef FZGX_HAVE_RENDER
  fzgx::app::diag::fit_to_aspect(rgba, w, h, aspect, fzgx::render::internal_scale_x100(),
                                 fzgx::render::internal_scale_y_x100());
#else
  fzgx::app::diag::widen_to_aspect(rgba, w, h, aspect);
#endif
  if (g_dump_screen > 0.0f) fzgx::app::diag::letterbox_to_screen(rgba, w, h, aspect, g_dump_screen);
}

#ifdef FZGX_HAVE_RENDER
// --dump with an unlocked frame rate (docs/FRAMERATE.md): the pacer's pictures after game frame F are written as
// frame_<F>_<i>.png next to the game's own frame_<F>.png (only for the frames --dump writes).
const Options* g_dump_opt = nullptr;
long g_presented_frame = 0;  // the VI presenter's frame count
long g_interp_checked = 0, g_interp_differ = 0;  // --interp 1: game pictures replayed and compared, and those differing
#ifdef __APPLE__
// An Apple GPU does not draw the same picture the same way twice: single pixels along triangle edges vary (docs/
// FRAMERATE.md "macOS"). A replayed picture counts as differing from one pixel in kInterpNoise on.
constexpr size_t kInterpNoise = 500;
long g_interp_noisy = 0;         // pictures that differ in fewer pixels
size_t g_interp_noise_most = 0;  // the most pixels of one of them
#endif
// --interp-residual (docs/FRAMERATE.md "Tags (0.2.0)"): the previous game picture, the pictures recorded until then,
// and the sum / number of the residuals
std::vector<uint8_t> g_residual_prev;
int g_residual_w = 0, g_residual_h = 0;
uint64_t g_residual_pictures_seen = 0;
double g_residual_sum = 0.0;
long g_residual_count = 0;
void dump_paced_picture(fzgx::app::pacer::Kind kind, float, int index) {
  const Options& o = *g_dump_opt;
  const long f = g_presented_frame;
  if (kind != fzgx::app::pacer::Kind::Interpolated || f < o.dump_from || f % o.dump_every != 0) return;
  std::vector<uint8_t> rgba;
  int w = 0, h = 0;
  if (!fzgx::render::read_last_frame_rgba(rgba, w, h)) return;
  widen_rgba(rgba, w, h, fzgx::render::last_frame_aspect());
  char name[64];
  std::snprintf(name, sizeof(name), "frame_%06ld_%02d.png", f, index);
  fzgx::render::write_png((fs::path(o.dump_dir) / name).string(), rgba.data(), w, h);
}

// 0.4.0 (docs/SETTINGS.md "The other graphics options (0.4.0)", docs/RENDERER.md "Shadow pass"): the machines' shadow
// textures are drawn once per race, at the internal resolution and with the edge smoothing of that moment. When
// either changes while a race runs (the in-game menu, or the automatic internal resolution following a new window
// size), the game draws them again at its next frame (car.c car_port_shadows_redraw); before 0.4.0 they kept the old
// sharpness until the next race. Called after each game picture, when a change asked in the middle of a frame has
// been made (render.h set_internal_scale). The internal resolution counts vertically: the ultrawide option's wider
// EFB columns are not a new resolution. Also drawn again when the renderer drew them at normal quality for a while
// after the shadow quality was raised (render.h take_shadow_redraw: Vulkan with edge smoothing on, until its worker
// thread had made the shadow pass's pipelines).
void shadows_follow_efb() {
  static int s_scale = -1, s_samples = -1;
  static bool s_shading = false;
  const int scale = fzgx::render::internal_scale_y_x100(), samples = fzgx::render::edge_samples();
  const bool shading = fzgx::render::edge_sample_shading();
  const bool pass_ready = fzgx::render::take_shadow_redraw();
  if (pass_ready || (s_scale >= 0 && (scale != s_scale || samples != s_samples || shading != s_shading)))
    car_port_shadows_redraw();
  s_scale = scale, s_samples = samples, s_shading = shading;
}
#endif

void usage() {
  std::printf(
      "Project Zero %s: F-Zero GX (GameCube, USA) decompiled and rebuilt as a native program\n"
      "usage: ProjectZero [options]\n"
      "  --disc FILE       your F-Zero GX (USA) disc image (.ciso/.iso/.gcm); extracted on first start\n"
      "  --data DIR        extracted game data folder (default: data next to the program)\n"
      "  --save DIR        saves and settings (default: save next to the program)\n"
      "  --scale N         internal resolution = N x 640x480 (default: the settings, 2)\n"
      "  --renderer API    the graphics API: vulkan or opengl (default: the settings, and the other one when the chosen\n"
      "                    one cannot start; headless and scripted runs: Vulkan, and they stop when it cannot start;\n"
      "                    with this option only that one)\n"
      "  --fullscreen      start in fullscreen\n"
      "  --aspect A        wider race pictures: game, auto, 21:9, 32:9, W:H or a number; only while the game's own\n"
      "                    Screen Mode is Wide Screen (its Normal 4:3 stays 4:3 with bars; choosing a wider aspect\n"
      "                    in the launcher or the in-game menu switches the game's option on)\n"
      "  --hud-position P  with --aspect: the race HUD centered (in the 16:9 middle) or at the screen's edges\n"
      "  --hud-spread N    the same for scripts: 0 = centered .. 100 = at the edges (values between: part of the way)\n"
      "  --launcher        show the launcher (the settings screen) before the game, also when it is switched off\n"
      "  --no-launcher     start the game at once\n"
      "  --headless        no window and no sound (tests)\n"
      "  --restore-saves   put an earlier version of a save back from the backups (asks; the game must be closed)\n"
      "  --import-save F   import the GameCube / Dolphin save F (.gci; experimental; repeatable; asks; game closed)\n"
      "  --virtual-time    deterministic time (tests)\n"
      "  --help, -h        this list\n"
      "development:\n"
      "  --console         the program's messages in a text window: the command prompt's it was started from (cmd:\n"
      "                    start /wait ProjectZero --console), else a new one; closing that window ends the program\n"
      "  --frames N        exit after N presented frames (prints render statistics)\n"
      "  --dump DIR        save presented frames as PNG files in DIR\n"
      "  --dump-every N    with --dump: every Nth frame (default 60)\n"
      "  --dump-from N     with --dump: only from frame N on\n"
      "  --dump-screen A   with --dump: the pictures as a screen of aspect A (W:H or a number) shows them: fitted at\n"
      "                    their own aspect on black (e.g. a 4:3 race with bars left and right on 21:9)\n"
      "  --input FILE      scripted controller input (see src/app/input_script.h)\n"
      "  --audio-out FILE  write the mixed audio output to FILE (WAV, 48 kHz stereo; also headless)\n"
      "  --null-audio      audio into a silent device that plays like a sound card (no sound; also headless)\n"
      "  --movie-sync FILE log each movie's picture against its sound at the speaker (CSV, docs/AUDIO.md)\n"
      "  --perf            print frame timing once per second (frame, game CPU, renderer stages, GPU)\n"
      "  --perf-csv FILE   write the timing of every presented frame to FILE\n"
      "  --profile FILE    sampling profiler: the call stacks of the program's threads about every millisecond,\n"
      "                    written to FILE at exit (Windows; tools/perf/profile_report.py makes the report)\n"
      "  --profile-from N  with --profile: sampling starts at presented frame N (default: the first)\n"
      "  --profile-to N    with --profile: sampling stops after presented frame N (default: at exit)\n"
      "  --interp N        frame interpolation prototype: N-1 interpolated pictures after each game picture\n"
      "                    (dumped with --dump as frame_<previous>_<i>.png; docs/FRAMERATE.md)\n"
      "  --interp-residual development: each game picture from --dump-from on replayed at t = 0 and compared with\n"
      "                    the game picture before it: \"[residual] frame F: N pixels\" (N = pixels differing by\n"
      "                    more than 40 levels) and the mean at exit (docs/FRAMERATE.md; not with --interp)\n"
      "  --edge-smoothing M anti-aliasing of the edges: off, msaa2, msaa4, msaa8 (multisampling), ssaa2, ssaa4,\n"
      "                    ssaa8 (supersampling); wins over the settings, also in headless and scripted runs\n"
      "  --post-smoothing M anti-aliasing of the finished picture: off, fxaa or smaa (as --edge-smoothing)\n"
      "  --scaling M       the picture into the window: smooth, area (smooth and even) or sharp (as --edge-smoothing)\n"
      "  --sharpening N    sharpening of the picture in the window, 0 (off) .. 100 %% (as --edge-smoothing)\n"
      "  --brightness N    brightness of the picture in the window, -50 .. 50 (0: as the game; as --edge-smoothing)\n"
      "  --texture-filter M the 3D world's textures: game, bilinear or nearest (as --edge-smoothing)\n"
      "  --texture-sharpness N the textures' detail level in quarter levels, -8 .. 8 (0: as the game asks)\n"
      "  --anisotropic M   anisotropic filtering: game, 1x, 2x, 4x, 8x or 16x (as --edge-smoothing)\n"
      "  --shadow-quality Q the machines' shadows: normal, high or very_high (as --edge-smoothing)\n"
      "  --console-colour M the console's 6-bit colours with dithering: off or on (as --edge-smoothing)\n"
      "  --lod-costs M     development: zero (the default: the machines' draw times stored as 0) or measured (as\n"
      "                    measured at a race's start, as 0.3.0: the models chosen depend on the PC)\n"
      "  --frame-rate MODE fixed60 (60 pictures a second, as the console) or unlocked (up to --frame-limit; the game\n"
      "                    still runs at 60); wins over the settings, also in headless and scripted runs\n"
      "  --frame-limit N   unlocked: pictures a second at most (30..1000; 0 = the display's refresh rate)\n"
      "  --frame-stress K  development: an interpolated picture at every K-th scheduler service (docs/FRAMERATE.md)\n"
      "  --frame-switch N  development: switches between unlocked and fixed 60 every N frames (docs/FRAMERATE.md)\n"
      "  --boot-logo-hold N development: the start-up logo stays N more retraces after the game's own logo frames\n"
      "                    (default: as long as on the console in a player's run; 0 in tests and scripted runs)\n"
      "  --problem-reports problem reports on: the report key (F12) saves one, and the last 30 s of pictures and sound\n"
      "                    and the last minutes of input are kept for it and for crash and hang reports (about 21 MB)\n"
      "  --input-history-minutes N  a problem report (F12) keeps the last N minutes of input (1..60, default 2), so\n"
      "                    a whole recorded race can be played again\n"
      "  --deflicker       development: the console's deflicker filter on the display copies, as the game asks (each\n"
      "                    line mixed with the lines above and below it, made for TVs; without it: the sharp picture)\n"
      "  --mem-log FILE    log memory, handles, renderer/audio resources and game heaps to FILE (CSV)\n"
      "  --mem-every N     with --mem-log: a line every N frames (default 600) and at every scene change\n"
      "  --watchdog S      hang report after S seconds without a new picture (default 10; 0: off, e.g. debugging)\n"
      "  --state-log FILE  write the game state of every frame from the race start on (docs/TESTING.md)\n"
      "  --race-input FILE controllers from the race start on (race input table, docs/TESTING.md)\n"
      "  --resync FILE     with --resync-map MAP: the original's state log replaces ours every race frame\n"
      "  --ui-dump DIR     draw the launcher's pages into DIR as PNG files (no window); --ui-script FILE drives it,\n"
      "                    --ui-size WxH sets its size (src/app/ui/launcher.h)\n",
      fzgx_version);
}

// The 0.4.0 graphics option of a command-line switch ("--sharpening"), nullptr if `a` is none.
const fzgx::app::settings::RunOption* run_option_of(const std::string& a) {
  for (const fzgx::app::settings::RunOption& ro : fzgx::app::settings::run_options())
    if (a == ro.option) return &ro;
  return nullptr;
}

#ifdef __APPLE__
// The program's name and id, as in the Info.plist of ProjectZero.app (tools/package/make_app_macos.sh).
constexpr char kMacAppName[] = "Project Zero";
constexpr char kMacAppId[] = "io.github.FZGX-Project.ProjectZero";

// The program is ProjectZero.app (its base path is then the app's Resources folder), not a build folder's program.
bool runs_from_app_bundle() {
  const char* base = SDL_GetBasePath();
  return base && std::string(base).ends_with(".app/Contents/Resources/");
}

// Where the folders "data" and "save" are when no option names them: next to the program as on Windows and Linux, but
// for ProjectZero.app in the user's Application Support folder (an app's own folder is signed, and macOS may run a
// downloaded app from a read-only copy).
fs::path player_folder() {
  if (runs_from_app_bundle()) {
    if (char* folder = SDL_GetPrefPath("", kMacAppName)) {
      const fs::path p = folder;
      SDL_free(folder);
      return p;
    }
  }
  return SDL_GetBasePath() ? SDL_GetBasePath() : ".";
}
#endif

bool parse(int argc, char** argv, Options& o) {
#ifdef __APPLE__
  const fs::path base = player_folder();
#else
  const fs::path base = fs::path(SDL_GetBasePath() ? SDL_GetBasePath() : ".");
#endif
  o.data_dir = (base / "data").string();
  o.save_dir = (base / "save").string();
  for (int i = 1; i < argc; i++) {
    const std::string a = argv[i];
    auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : std::string(); };
    if (a == "--disc") o.disc = next(), o.disc_given = true;
    else if (a == "--data") o.data_dir = next(), o.data_given = true;
    else if (a == "--save") o.save_dir = next();
    else if (a == "--scale") o.scale = std::max(1, std::atoi(next().c_str())), o.scale_given = true;
    else if (a == "--fullscreen") o.fullscreen = true;
    else if (a == "--renderer") {
      o.renderer = next();
      if (o.renderer != "vulkan" && o.renderer != "opengl") {
        std::fprintf(stderr, "--renderer %s: vulkan or opengl\n", o.renderer.c_str());
        return false;
      }
    }
    else if (a == "--aspect") o.aspect = next();
    else if (a == "--hud-spread") o.hud_spread = std::clamp(std::atoi(next().c_str()), 0, 100), o.hud_option = a;
    else if (a == "--hud-position") {
      const std::string p = next();
      if (p != "centered" && p != "edges") {
        std::fprintf(stderr, "--hud-position %s: centered or edges\n", p.c_str());
        return false;
      }
      o.hud_spread = p == "edges" ? 100 : 0, o.hud_option = a;
    }
    else if (a == "--launcher") o.launcher = true;
    else if (a == "--no-launcher") o.no_launcher = true;
    else if (a == "--ui-dump") o.ui_dump = next(), o.headless = true;
    else if (a == "--ui-script") o.ui_script = next();
    else if (a == "--ui-size") {
      const std::string v = next();
      if (std::sscanf(v.c_str(), "%dx%d", &o.ui_width, &o.ui_height) != 2) o.ui_width = 1280, o.ui_height = 720;
    }
    else if (a == "--headless") o.headless = true;
    else if (a == "--console") {}  // (console::setup has read it: the first step of main)
    else if (a == "--restore-saves") o.restore_saves = true;
    else if (a == "--import-save") o.import_saves.push_back(next());
    else if (a == "--virtual-time") o.virtual_time = true;
    else if (a == "--frames") o.frames = std::atol(next().c_str());
    else if (a == "--dump") o.dump_dir = next();
    else if (a == "--input") o.input_script = next();
    else if (a == "--dump-every") o.dump_every = std::max(1L, std::atol(next().c_str()));
    else if (a == "--dump-from") o.dump_from = std::atol(next().c_str());
    else if (a == "--dump-screen") {
      const std::string v = next();
      o.dump_screen = fzgx::app::settings::aspect_value(v);  // W:H or a number; "game", "auto" and the rest: none
      if (!(o.dump_screen > 0.0f)) {
        std::fprintf(stderr, "--dump-screen %s: W:H or a number\n", v.c_str());
        return false;
      }
    }
    else if (a == "--audio-out") o.audio_out = next();
    else if (a == "--null-audio") o.null_audio = true;
    else if (a == "--movie-sync") o.movie_sync = next();
    else if (a == "--perf") o.perf = true;
    else if (a == "--perf-csv") o.perf_csv = next();
    else if (a == "--interp") o.interp = std::max(0, std::atoi(next().c_str()));
    else if (a == "--interp-residual") o.interp_residual = true;
    else if (a == "--frame-rate") {
      const std::string m = next();
      if (m != "fixed60" && m != "unlocked") {
        std::fprintf(stderr, "--frame-rate: fixed60 or unlocked\n");
        return false;
      }
      o.frame_rate = m == "unlocked" ? 1 : 0;
    }
    else if (a == "--frame-limit") o.frame_limit = std::max(0, std::atoi(next().c_str()));
    else if (a == "--frame-stress") o.frame_stress = std::max(0, std::atoi(next().c_str()));
    else if (a == "--frame-switch") o.frame_switch = std::max(0, std::atoi(next().c_str()));
    else if (a == "--deflicker") o.deflicker = true;
    else if (a == "--edge-smoothing" || a == "--post-smoothing") {
      const bool edge = a == "--edge-smoothing";
      const std::string v = next();
      const fzgx::app::settings::Field* f =
          fzgx::app::settings::find_field("graphics", edge ? "edge_smoothing" : "post_smoothing");
      int found = -1;
      for (int k = 0; f && k < f->name_count; k++)
        if (v == f->names[k]) found = k;
      if (found < 0) {
        std::fprintf(stderr, "%s %s: %s\n", a.c_str(), v.c_str(),
                     edge ? "off, msaa2, msaa4, msaa8, ssaa2, ssaa4 or ssaa8" : "off, fxaa or smaa");
        return false;
      }
      (edge ? o.edge_smoothing : o.post_smoothing) = found;
    }
    else if (a == "--lod-costs") {
      const std::string v = next();
      if (v != "zero" && v != "measured") {
        std::fprintf(stderr, "--lod-costs %s: zero or measured\n", v.c_str());
        return false;
      }
      o.lod_costs_measured = v == "measured";
    }
    else if (const fzgx::app::settings::RunOption* ro = run_option_of(a)) {  // --scaling, --sharpening, ... (0.4.0)
      const std::string v = next();
      Options::Given& g = o.picture[ro - fzgx::app::settings::run_options().data()];
      if (!fzgx::app::settings::parse_run_option(*ro, v, g.value)) {
        std::fprintf(stderr, "%s %s: %s\n", a.c_str(), v.c_str(), fzgx::app::settings::run_option_values(*ro).c_str());
        return false;
      }
      g.given = true;
    }
    else if (a == "--boot-logo-hold") o.boot_logo_hold = std::max(0L, std::atol(next().c_str()));
    else if (a == "--problem-reports") o.problem_reports = true;
    else if (a == "--input-history-minutes") o.input_history_minutes = std::clamp(std::atoi(next().c_str()), 0, 60);
    else if (a == "--profile") o.profile = next();
    else if (a == "--profile-from") o.profile_from = std::atol(next().c_str());
    else if (a == "--profile-to") o.profile_to = std::atol(next().c_str());
    else if (a == "--mem-log") o.mem_log = next();
    else if (a == "--mem-every") o.mem_every = std::max(1L, std::atol(next().c_str()));
    else if (a == "--watchdog") o.watchdog = std::max(0.0, std::atof(next().c_str()));
    else if (a == "--state-log") o.state_log = next();
    else if (a == "--race-input") o.race_input = next();
    else if (a == "--resync") o.resync = next();
    else if (a == "--resync-map") o.resync_map = next();
    else if (a == "--help" || a == "-h") {
      usage();
      return false;
    } else {
      std::fprintf(stderr, "unknown option %s\n", a.c_str());
      usage();
      return false;
    }
  }
  return true;
}

void error_box(const std::string& msg, bool unattended) {
  std::fprintf(stderr, "%s\n", msg.c_str());
  if (!unattended) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Project Zero", msg.c_str(), nullptr);
}

// Asks for the disc image with the system file dialog (blocks until the user picks or cancels).
std::string pick_disc() {
  struct Result {
    std::string path;
    bool done = false;
  } result;
  static const SDL_DialogFileFilter filters[] = {{"GameCube disc image", "ciso;iso;gcm"}, {"All files", "*"}};
  SDL_ShowOpenFileDialog(
      [](void* user, const char* const* files, int) {
        auto* r = static_cast<Result*>(user);
        if (files && files[0]) r->path = files[0];
        r->done = true;
      },
      &result, nullptr, filters, 2, nullptr, false);
  while (!result.done) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
    }
    SDL_Delay(10);
  }
  return result.path;
}

bool ensure_data(Options& o) {
  if (fzgx::data_folder_is_valid(o.data_dir)) return true;
  if (o.disc.empty() && !o.unattended) {
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "Project Zero",
                             "This program needs your own copy of F-Zero GX (USA).\n"
                             "Please select your disc image (.ciso, .iso or .gcm).\n"
                             "The game data is extracted once to the 'data' folder.",
                             nullptr);
    o.disc = pick_disc();
  }
  if (o.disc.empty()) {
    error_box("No game data found and no disc image given (--disc).", o.unattended);
    return false;
  }
  fzgx::ExtractOptions eo;
  eo.disc_path = o.disc;
  eo.out_dir = o.data_dir;
  eo.log = [](const std::string& s) { std::printf("%s\n", s.c_str()); };
  std::string err;
  if (!fzgx::extract_game_data(eo, err)) {
    error_box("Could not use this disc image:\n" + err, o.unattended);
    return false;
  }
  return true;
}

// ---- the player's settings and the launcher (docs/SETTINGS.md) -----------------------------------------------------

namespace st = fzgx::app::settings;

// ---- the graphics API (docs/SETTINGS.md "Graphics API", docs/RENDERER.md "OpenGL backend") --------------------------

// The graphics API of this run: --renderer (exactly that one), else a player's setting, else Vulkan (headless and
// scripted runs). When the chosen API cannot start (its window cannot be made, no Vulkan 1.3 device, no OpenGL 4.1 core
// context), a player at the screen gets the other one - for this run only: the settings keep the player's choice (a
// driver being updated, a remote desktop or another GPU can make an API fail once), and he is told once and can make
// the other API his choice. Never with --renderer, and never in headless or scripted runs (tests and development runs
// ask for one API: they stop with "<API> could not start: <reason>" and a non-zero exit code); the launcher's test mode
// (FZGX_LAUNCHER_TEST) is a player's start. In the launcher, Start game after a change of the API switches to it at
// once (switch_graphics).
struct GraphicsApi {
  bool opengl = false;         // the API this run uses (after a fallback: the other one)
  bool chosen_opengl = false;  // the API --renderer, the player's setting or the default chose
  bool explicit_api = false;   // --renderer
  bool from_setting = false;   // the player's setting chose it (a windowed run that is not scripted)
  bool player = false;         // a player at the screen (a window, not scripted, or the launcher's test mode)
  bool fallback = false;       // the chosen API could not start: the other one runs
  const char* switched_from = nullptr;  // the launcher's Start game switched from this API to the chosen one
  int backend() const { return opengl ? st::kBackendOpenGL : st::kBackendVulkan; }
  int chosen() const { return chosen_opengl ? st::kBackendOpenGL : st::kBackendVulkan; }
  static const char* name(bool gl) { return gl ? "OpenGL" : "Vulkan"; }
  bool may_fall_back() const { return player && !explicit_api && !fallback; }
  void fall_back(const std::string& why) {
    std::printf("fallback: %s could not start (%s); %s is tried for this run%s\n", name(chosen_opengl), why.c_str(),
                name(!opengl),
                from_setting ? (chosen_opengl ? " (the setting stays opengl)" : " (the setting stays vulkan)") : "");
    std::fflush(stdout);
    fallback = true;
    opengl = !opengl;
  }
  // why this API runs (the session log, problem and crash reports)
  std::string how() const {
    const char* source = explicit_api ? "--renderer" : from_setting ? "the setting" : "the default";
    if (fallback)
      return std::string("fallback: ") + name(chosen_opengl) + ", " + source + ", could not start; this run only";
    if (switched_from) return std::string(source) + ", switched from " + switched_from + " in the launcher";
    return source;
  }
  // one line for the player after a fallback ("" without one)
  std::string notice() const {
    if (!fallback) return std::string();
    return std::string(name(chosen_opengl)) + " could not start on this computer: this run uses " + name(opengl) +
           (from_setting ? std::string(" (your Graphics API setting stays ") + name(chosen_opengl) + ")" : ".");
  }
};

// Development: FZGX_FORCE_VULKAN_FAIL=1 / FZGX_FORCE_OPENGL_FAIL=1 make that API's renderer fail to start on purpose
// (the fallback's tests; its window is made and destroyed as for a real failure).
bool forced_failure(bool opengl) {
  const char* e = std::getenv(opengl ? "FZGX_FORCE_OPENGL_FAIL" : "FZGX_FORCE_VULKAN_FAIL");
  return e && *e && std::strcmp(e, "0") != 0;
}

// Where a window is: the launcher's switch of the graphics API makes the new window at the old one's place.
struct WindowPlace {
  bool valid = false;
  int x = 0, y = 0, w = 0, h = 0;
  SDL_WindowFlags flags = 0;
  std::string text() const {  // "1280x960 at 320,60, windowed" (the session log)
    char s[96];
    const char* mode = (flags & SDL_WINDOW_FULLSCREEN)  ? "fullscreen"
                       : (flags & SDL_WINDOW_MAXIMIZED) ? "maximized"
                                                        : "windowed";
    std::snprintf(s, sizeof s, "%dx%d at %d,%d, %s", w, h, x, y, mode);
    return s;
  }
};
WindowPlace window_place(SDL_Window* window) {
  WindowPlace p;
  if (!window) return p;
  p.valid = true;
  SDL_GetWindowPosition(window, &p.x, &p.y);
  SDL_GetWindowSize(window, &p.w, &p.h);
  p.flags = SDL_GetWindowFlags(window);
  return p;
}

#ifdef __linux__
// The program's name on Linux desktops: the menu entry of tools/package/add-to-menu.sh is named by this application id,
// and the desktop finds the entry (its name and icon) by the id of the window (Wayland's app id, X11's window class).
constexpr char kLinuxAppName[] = "Project Zero";
constexpr char kLinuxAppId[] = "io.github.FZGX_Project.ProjectZero";
// The window's icon, next to the program in the play folder (tools/package/make_play_folder_linux.sh).
constexpr char kLinuxIconFile[] = "ProjectZero.png";

// Names the program for the desktop and the sound server (the mixer shows the name); before SDL_Init.
void set_linux_app_metadata() { SDL_SetAppMetadata(kLinuxAppName, fzgx_version, kLinuxAppId); }

// The window's icon from ProjectZero.png next to the program, where there is one (the play folder; a build folder has
// none and keeps the desktop's own icon). On Windows the program's icon resource gives the window its icon.
void set_linux_window_icon(SDL_Window* window) {
  const char* base = SDL_GetBasePath();
  SDL_Surface* icon = SDL_LoadPNG((fs::path(base ? base : ".") / kLinuxIconFile).string().c_str());
  if (!icon) return;
  SDL_SetWindowIcon(window, icon);
  SDL_DestroySurface(icon);
}
#endif

// The game's window for one graphics API (SDL makes a window for Vulkan or for OpenGL), hidden, in the mode, size and
// display the settings say; with `place` (the window it replaces) at that window's position and size when it was not
// fullscreen.
SDL_Window* create_window(const st::Settings& s, bool opengl, const WindowPlace& place = {}) {
  SDL_Window* w = SDL_CreateWindow(fzgx::app::diag::window_title().c_str(), s.window_width, s.window_height,
                                   (opengl ? SDL_WINDOW_OPENGL : SDL_WINDOW_VULKAN) | SDL_WINDOW_RESIZABLE |
#ifdef __APPLE__
                                       SDL_WINDOW_HIGH_PIXEL_DENSITY |  // (else a Retina display doubles the pixels)
#endif
                                       SDL_WINDOW_HIDDEN);
  if (!w) return nullptr;
#ifdef __linux__
  set_linux_window_icon(w);
#endif
  fzgx::app::ui::apply_window(w, s);
  if (place.valid && !(place.flags & SDL_WINDOW_FULLSCREEN) && !(place.flags & SDL_WINDOW_MAXIMIZED)) {
    SDL_SetWindowSize(w, place.w, place.h);
    SDL_SetWindowPosition(w, place.x, place.y);
  }
  return w;
}

#ifdef FZGX_HAVE_RENDER
// The run's save folder for the renderer (render::Config::save_dir: its learned pipeline list) and whether its time is
// virtual (Config::deterministic: --virtual-time); main sets them before the renderer starts.
std::string g_render_save_dir;
bool g_render_deterministic = false;

// The anti-aliasing settings in the renderer's start-up settings.
void smoothing_config(const st::Settings& s, fzgx::render::Config& rc) {
  rc.msaa_samples = st::edge_samples(s.edge_smoothing);
  rc.sample_shading = st::edge_sample_shading(s.edge_smoothing);
  rc.post_aa = (fzgx::render::PostAA)s.post_smoothing;
}

// The renderer's start-up settings of a windowed run (the player's picture settings).
fzgx::render::Config render_config(const st::Settings& s) {
  fzgx::render::Config rc;
  rc.save_dir = g_render_save_dir;
  rc.deterministic = g_render_deterministic;
  rc.internal_scale = s.internal_scale;
  rc.vsync = s.vsync;
  rc.stretch = s.stretch;
  rc.linear_scaling = s.linear_filter;
  smoothing_config(s, rc);
  return rc;
}

// render::init with the API's backend; false with the reason in `why` (the backend's details are on stderr).
bool start_renderer(SDL_Window* window, fzgx::render::Config rc, bool opengl, std::string& why) {
  if (opengl) rc.backend = fzgx::render::BackendKind::OpenGL;
  if (forced_failure(opengl)) {
    why = std::string("made to fail on purpose (") + (opengl ? "FZGX_FORCE_OPENGL_FAIL" : "FZGX_FORCE_VULKAN_FAIL") +
          ")";
    std::fprintf(stderr, "render: %s %s\n", GraphicsApi::name(opengl), why.c_str());
    return false;
  }
  if (fzgx::render::init(window, rc)) return true;
  why = opengl ? "no usable OpenGL 4.1 core context" : "no usable Vulkan 1.3 device";
  return false;
}

// The window (none headless) and the renderer of one API: the window is made for it (create_window, at `place` when
// given), shown when `show` (a maximized window is maximized again), and the renderer started in it. False with the
// reason in `why`: nothing of it runs (the window is destroyed again). The fallback at start and the launcher's switch
// both use it.
bool open_graphics(SDL_Window*& window, bool headless, const st::Settings& s, const fzgx::render::Config& rc,
                   bool opengl, bool show, const WindowPlace& place, std::string& why) {
  window = nullptr;
  using Clock = std::chrono::steady_clock;
  const Clock::time_point t_start = Clock::now();
  if (!headless) {
    window = create_window(s, opengl, place);
    if (!window) {
      why = std::string("its window could not be made: ") + SDL_GetError();
      return false;
    }
    if (show) {
      SDL_ShowWindow(window);
      if (place.valid && (place.flags & SDL_WINDOW_MAXIMIZED) && !(place.flags & SDL_WINDOW_FULLSCREEN))
        SDL_MaximizeWindow(window);
    }
  }
  const Clock::time_point t_window = Clock::now();
  if (start_renderer(window, rc, opengl, why)) {
    if (window) {  // how long the start took (the session log; the renderer's own line has its parts on OpenGL)
      const Clock::time_point t_end = Clock::now();
      const auto ms = [](Clock::duration d) {
        return (long long)std::chrono::duration_cast<std::chrono::milliseconds>(d).count();
      };
      std::printf("graphics: %s started in %lld ms (the window %lld ms, the renderer %lld ms)\n",
                  GraphicsApi::name(opengl), ms(t_end - t_start), ms(t_window - t_start), ms(t_end - t_window));
      std::fflush(stdout);
    }
    return true;
  }
  if (window) SDL_DestroyWindow(window);
  window = nullptr;
  return false;
}
#endif

// The message when the graphics cannot start: neither API (after a fallback), or the one API a run without a fallback
// asked for ("<API> could not start: <reason>").
std::string graphics_failure(const GraphicsApi& api, const std::string& why) {
  if (api.fallback)
    return "Could not start the graphics: neither Vulkan 1.3 nor OpenGL 4.1 is available on this computer.\n"
           "Updating the graphics driver may help.";
  return std::string(GraphicsApi::name(api.opengl)) + " could not start: " + why +
         (api.player ? (api.explicit_api ? " (--renderer: no other graphics API is tried)" : "")
                     : " (headless and scripted runs do not fall back to the other graphics API)");
}

#ifdef FZGX_HAVE_RENDER
// The graphics of this run (the window, unless headless, and the renderer): the chosen API, else - a player at the
// screen only - the other one. False when the run cannot go on: the message is on stderr (in the session log) and, for
// a player who can see it, in a message box.
bool start_graphics(SDL_Window*& window, bool headless, const st::Settings& s, const fzgx::render::Config& rc,
                    GraphicsApi& api, bool show, bool unseen) {
  std::string why;
  if (open_graphics(window, headless, s, rc, api.opengl, show, {}, why)) return true;
  if (api.may_fall_back()) {
    api.fall_back(why);
    if (open_graphics(window, headless, s, rc, api.opengl, show, {}, why)) return true;
    std::fprintf(stderr, "%s could not start either: %s\n", GraphicsApi::name(api.opengl), why.c_str());
  }
  const std::string msg = graphics_failure(api, why);
  if (api.player)
    error_box(msg, unseen);
  else
    std::fprintf(stderr, "%s\n", msg.c_str());
  return false;
}
#endif

// The session log's line of the API that runs, when the launcher is left with Quit (the log's header, which says it
// otherwise, is not written then).
void log_graphics_api(const GraphicsApi& api) {
  std::printf("graphics API: %s (%s)\n", GraphicsApi::name(api.opengl), api.how().c_str());
  std::fflush(stdout);
}

// A folder next to the program (parse's defaults: "data", "save").
std::string beside_program(const char* name) {
#ifdef __APPLE__
  return (player_folder() / name).string();
#else
  return (fs::path(SDL_GetBasePath() ? SDL_GetBasePath() : ".") / name).string();
#endif
}

// This program's file (the launcher runs it again for the save restore walk).
std::string program_path(const char* argv0) {
#ifdef _WIN32
  static wchar_t buf[32768];
  const DWORD n = GetModuleFileNameW(nullptr, buf, 32768);
  if (n > 0 && n < 32768) return fzgx::port::storage::to_utf8(fs::path(buf));
#endif
  fs::path p = argv0 ? argv0 : "ProjectZero";
  if (!p.has_parent_path()) p = fs::path(beside_program(".")) / p;
  return p.string();
}

// Interactive runs only (headless and scripted runs never read the settings files): the three settings files, and the
// settings of this run = the file's with the command line's options over them.
struct PlayerSettings {
  st::Settings file, run;
  fzgx::port::pad::Settings pad;
  fzgx::port::card::SlotSettings slots;
};

// The command line's graphics API, ultrawide and frame-rate options over a settings record (they win for this run).
void command_line_over(const Options& o, st::Settings& s) {
  if (!o.renderer.empty()) s.backend = o.renderer == "opengl" ? st::kBackendOpenGL : st::kBackendVulkan;
  if (!o.aspect.empty()) s.aspect_ratio = o.aspect;
  if (o.hud_spread >= 0) s.hud_position = o.hud_spread > 0 ? st::kHudEdges : st::kHudCentered;
  if (o.frame_rate >= 0) s.frame_rate = o.frame_rate == 1 ? st::kFrameRateUnlocked : st::kFrameRateFixed60;
  if (o.frame_limit >= 0) s.frame_rate_limit = o.frame_limit;
  if (o.edge_smoothing >= 0) s.edge_smoothing = o.edge_smoothing;
  if (o.post_smoothing >= 0) s.post_smoothing = o.post_smoothing;
  for (size_t k = 0; k < o.picture.size(); k++)  // --scaling, --sharpening, ... (0.4.0)
    if (o.picture[k].given) st::set_run_option(st::run_options()[k], s, o.picture[k].value);
}

// Options the player overrode in the launcher (their settings changed there): left out of the in-game menu's restart.
std::vector<std::string> g_options_dropped;

void load_player_settings(Options& o, PlayerSettings& ps) {
  fzgx::app::ui::load_all(o.save_dir, ps.file, ps.pad, ps.slots);
  ps.run = ps.file;
  if (o.data_given)
    ps.run.data_dir = o.data_dir;
  else if (!ps.file.data_dir.empty())  // a relative folder is next to the program (as the launcher shows it)
    o.data_dir = fs::path(ps.file.data_dir).is_absolute() ? ps.file.data_dir : beside_program(ps.file.data_dir.c_str());
  if (o.disc_given)
    ps.run.disc = o.disc;
  else
    o.disc = ps.file.disc;  // used when the data is missing and the launcher is off
  if (o.scale_given) ps.run.internal_scale = o.scale;
  if (o.fullscreen) ps.run.window_mode = st::kBorderless;
  command_line_over(o, ps.run);  // the launcher shows what this run will use
}

// Development: FZGX_LAUNCHER_TEST=start:N or quit:N (docs/SETTINGS.md "Tests") shows the launcher in a window that stays
// hidden, also in scripted runs, and presses Start game or Quit after N frames; FZGX_LAUNCHER_TEST=script:FILE runs the
// UI script FILE in it instead (ui/launcher.h). Either counts as a player's start (the graphics API may fall back).
struct LauncherTest {
  int frames = 0;
  bool start = false;
  std::string script;
  bool active() const { return frames > 0 || !script.empty(); }
};
LauncherTest launcher_test() {
  LauncherTest t;
  const char* e = std::getenv("FZGX_LAUNCHER_TEST");
  if (!e) return t;
  if (std::strncmp(e, "script:", 7) == 0) {
    t.script = e + 7;
    return t;
  }
  int n = 0;
  if (std::sscanf(e, "start:%d", &n) == 1)
    t.start = true;
  else if (std::sscanf(e, "quit:%d", &n) != 1)
    n = 0;
  t.frames = std::max(0, n);
  return t;
}

// A window that is never shown: FZGX_HIDDEN_WINDOW (set: development and test runs nobody watches, e.g. long play) or
// the launcher's test mode (docs/SETTINGS.md "Tests"). Such a run is unattended (Options::unattended).
bool window_never_shown() { return launcher_test().active() || std::getenv("FZGX_HIDDEN_WINDOW") != nullptr; }

#ifdef FZGX_HAVE_RENDER
// The launcher's Start game after the player chose another graphics API (docs/SETTINGS.md "Graphics API"): the game
// starts on it at once. The launcher's UI is shut down already; the renderer stops, the window is destroyed and made
// again for the new API at the old one's position and size (or in its fullscreen mode), the renderer starts in it.
// 1: done. 0: the new API could not start (`why`): the old one runs again the same way. -1: neither starts any more
// (the message was given).
int switch_graphics(SDL_Window*& window, const st::Settings& s, GraphicsApi& api, bool show, bool unseen,
                    std::string& why) {
  const bool to_gl = s.backend == st::kBackendOpenGL;
  const char* from = GraphicsApi::name(api.opengl);
  const WindowPlace place = window_place(window);
  std::printf("launcher: the graphics API switches from %s to %s (window %s)\n", from, GraphicsApi::name(to_gl),
              place.text().c_str());
  std::fflush(stdout);
  const fzgx::render::Config rc = render_config(s);
  fzgx::render::shutdown();
  SDL_DestroyWindow(window);
  window = nullptr;
  if (open_graphics(window, false, s, rc, to_gl, show, place, why)) {
    api.switched_from = from;
    api.opengl = api.chosen_opengl = to_gl;
    api.explicit_api = false;  // the launcher's choice is the setting now (the launcher saved it)
    api.from_setting = true;
    std::printf("launcher: the game runs on %s (window %s)\n", GraphicsApi::name(to_gl),
                window_place(window).text().c_str());
    std::fflush(stdout);
    return 1;
  }
  std::printf("launcher: %s could not start (%s); back to %s\n", GraphicsApi::name(to_gl), why.c_str(), from);
  std::fflush(stdout);
  std::string again;
  if (open_graphics(window, false, s, rc, api.opengl, show, place, again)) return 0;
  error_box(std::string("Could not start the graphics: ") + GraphicsApi::name(to_gl) + " could not start (" + why +
                "), and " + from + " no longer starts (" + again + ").",
            unseen);
  return -1;
}

// The launcher in the window; false when the player quit. The settings it saves keep the file's values of the options
// the command line set for this run (unless the player changed them). Start game after a change of the graphics API
// switches to it (switch_graphics); when it cannot start, the launcher opens again on the old API and says so, and the
// settings keep the API that runs (what the player picked is kept only if it started).
bool run_launcher(Options& o, PlayerSettings& ps, SDL_Window*& window, const char* argv0, const LauncherTest& test,
                  GraphicsApi& api, bool show, bool unseen) {
  std::string switch_notice;  // after a switch that failed: the launcher's notice
  int page = -1;              // the page the launcher showed when it closed (it opens there again)
  for (;;) {
    if (!fzgx::app::ui::init(window)) {
      std::fprintf(stderr, "launcher: the UI could not start; the game starts with the saved settings\n");
      return true;
    }
    fzgx::app::ui::LauncherResult result;
    const st::Settings file = ps.file;  // settings.ini before this launcher saves it
    const std::string renderer_before = o.renderer;
    const size_t dropped_before = g_options_dropped.size();
    {
      fzgx::app::ui::SettingsUi::Env env;
      env.window = window;
      env.save_dir = o.save_dir;
      env.default_data_dir = beside_program("data");
      env.program = program_path(argv0);
      env.backend_in_use = api.backend();  // the API the launcher is drawn with; a change switches at Start game
      env.backend_failed = api.fallback ? api.chosen() : -1;
      env.backend_notice = switch_notice.empty() ? api.notice() : switch_notice;
      fzgx::app::ui::SettingsUi screen(env, ps.run, ps.pad, ps.slots);
      if (page >= 0) screen.set_page((fzgx::app::ui::SettingsUi::Page)page);
      const Options& opt = o;
      const st::Settings start = ps.run;  // the file's with the command line's options over them
      // the graphics API of --renderer or of a scripted run (Vulkan) is not the file's choice: saved only when changed
      const bool backend_given = !api.from_setting;
      screen.before_save = [&opt, file, start, backend_given](st::Settings& s) {
        if (backend_given && s.backend == start.backend) s.backend = file.backend;
        if (opt.data_given && s.data_dir == opt.data_dir) s.data_dir = file.data_dir;
        if (opt.disc_given && s.disc == opt.disc) s.disc = file.disc;
        if (opt.scale_given && s.internal_scale == opt.scale) s.internal_scale = file.internal_scale;
        if (opt.fullscreen && s.window_mode == st::kBorderless) s.window_mode = file.window_mode;
        if (!opt.aspect.empty() && s.aspect_ratio == start.aspect_ratio) s.aspect_ratio = file.aspect_ratio;
        if (opt.hud_spread >= 0 && s.hud_position == start.hud_position) s.hud_position = file.hud_position;
        if (opt.frame_rate >= 0 && s.frame_rate == start.frame_rate) s.frame_rate = file.frame_rate;
        if (opt.frame_limit >= 0 && s.frame_rate_limit == start.frame_rate_limit)
          s.frame_rate_limit = file.frame_rate_limit;
        if (opt.edge_smoothing >= 0 && s.edge_smoothing == start.edge_smoothing) s.edge_smoothing = file.edge_smoothing;
        if (opt.post_smoothing >= 0 && s.post_smoothing == start.post_smoothing) s.post_smoothing = file.post_smoothing;
        for (size_t k = 0; k < opt.picture.size(); k++) {  // --scaling, --sharpening, ... (0.4.0)
          const st::RunOption& ro = st::run_options()[k];
          if (opt.picture[k].given && st::run_option_value(ro, s) == st::run_option_value(ro, start))
            st::set_run_option(ro, s, st::run_option_value(ro, file));
        }
      };
      result = fzgx::app::ui::run_launcher(window, screen, test.frames, test.start, test.script);
      page = (int)screen.page();
      ps.run = screen.app();
      ps.pad = screen.pad_settings();
      ps.slots = screen.slot_settings();
      o.data_dir = screen.data_dir();
      o.disc = ps.run.disc;
      // A command-line option whose setting the player changed in the launcher no longer applies: the launcher saved
      // the player's choice, and the rest of the run, the in-game menu and its Restart now follow the settings.
      const auto drop = [](bool& given, const char* name) {
        if (given) g_options_dropped.push_back(name);
        given = false;
      };
      bool aspect_given = !o.aspect.empty(), hud_given = o.hud_spread >= 0, rate_given = o.frame_rate >= 0,
           limit_given = o.frame_limit >= 0, renderer_given = !o.renderer.empty();
      if (ps.run.backend != start.backend) drop(renderer_given, "--renderer"), o.renderer.clear();
      if (ps.run.data_dir != start.data_dir) drop(o.data_given, "--data");
      if (ps.run.disc != start.disc) drop(o.disc_given, "--disc");
      if (ps.run.internal_scale != start.internal_scale) drop(o.scale_given, "--scale");
      if (ps.run.window_mode != start.window_mode) drop(o.fullscreen, "--fullscreen");
      if (ps.run.aspect_ratio != start.aspect_ratio) drop(aspect_given, "--aspect"), o.aspect.clear();
      if (ps.run.hud_position != start.hud_position) drop(hud_given, o.hud_option.c_str()), o.hud_spread = -1;
      if (ps.run.frame_rate != start.frame_rate) drop(rate_given, "--frame-rate"), o.frame_rate = -1;
      if (ps.run.frame_rate_limit != start.frame_rate_limit) drop(limit_given, "--frame-limit"), o.frame_limit = -1;
      bool edge_given = o.edge_smoothing >= 0, post_given = o.post_smoothing >= 0;
      if (ps.run.edge_smoothing != start.edge_smoothing) drop(edge_given, "--edge-smoothing"), o.edge_smoothing = -1;
      if (ps.run.post_smoothing != start.post_smoothing) drop(post_given, "--post-smoothing"), o.post_smoothing = -1;
      for (size_t k = 0; k < o.picture.size(); k++) {  // --scaling, --sharpening, ... (0.4.0)
        const st::RunOption& ro = st::run_options()[k];
        if (st::run_option_value(ro, ps.run) != st::run_option_value(ro, start)) drop(o.picture[k].given, ro.option);
      }
      st::load(st::file_path(o.save_dir), ps.file);  // what the launcher saved (the in-game menu keeps it so)
    }
    fzgx::app::ui::shutdown();
    if (result != fzgx::app::ui::LauncherResult::Start) return false;
    // Start game: on another graphics API than the launcher's? (After a fallback the API that failed is the setting
    // and needs no switch: it is tried first at the next start.)
    const bool want_gl = ps.run.backend == st::kBackendOpenGL;
    if (want_gl == api.opengl || (api.fallback && ps.run.backend == api.chosen())) return true;
    std::string why;
    const int switched = switch_graphics(window, ps.run, api, show, unseen, why);
    if (switched > 0) return true;
    if (switched < 0) std::exit(1);
    // The new API could not start: the launcher opens again on the old one with a notice; the settings and the
    // command line's --renderer stay as they were before the player's pick.
    switch_notice = std::string(GraphicsApi::name(want_gl)) + " could not start on this computer (" + why +
                    "): the game stays on " + GraphicsApi::name(api.opengl) + ".";
    ps.run.backend = api.backend();
    ps.file.backend = file.backend;
    if (!st::save(st::file_path(o.save_dir), ps.file))
      std::fprintf(stderr, "launcher: could not write %s\n", st::file_path(o.save_dir).c_str());
    o.renderer = renderer_before;
    for (size_t i = g_options_dropped.size(); i-- > dropped_before;)
      if (g_options_dropped[i] == "--renderer") g_options_dropped.erase(g_options_dropped.begin() + (std::ptrdiff_t)i);
  }
}
#endif

// The fallback's notice for a player at the screen without the launcher: one message box; "Use <API> from now on" makes
// the API that runs the player's choice (settings.ini), "OK" keeps the setting (tried first again at the next start).
void fallback_message(SDL_Window* window, const GraphicsApi& api, const Options& o, PlayerSettings& ps) {
  const std::string text = api.notice() +
                           "\n\nUpdating the graphics driver may help. The Graphics API can be chosen on the Graphics "
                           "page of the launcher or of the in-game menu (F1).";
  const std::string use = std::string("Use ") + GraphicsApi::name(api.opengl) + " from now on";
  const SDL_MessageBoxButtonData buttons[] = {
      {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT | SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "OK"},
      {0, 1, use.c_str()}};
  SDL_MessageBoxData box{};
  box.flags = SDL_MESSAGEBOX_WARNING;
  box.window = window;
  box.title = "Project Zero";
  box.message = text.c_str();
  box.numbuttons = 2;
  box.buttons = buttons;
  int pressed = 0;
  if (!SDL_ShowMessageBox(&box, &pressed) || pressed != 1) return;
  ps.file.backend = ps.run.backend = api.backend();
  if (st::save(st::file_path(o.save_dir), ps.file))
    std::printf("settings: the graphics API is %s from now on (the player's choice, settings.ini)\n",
                GraphicsApi::name(api.opengl));
  else
    std::fprintf(stderr, "settings: could not write %s\n", st::file_path(o.save_dir).c_str());
}

}  // namespace

// "!captures" (dev_commands.c dev_print_captures): `grey` (width x height bytes, one per pixel) as the RGB picture
// `name` in the --dump folder (else the save folder); 1 when it was written.
extern "C" int32_t dev_write_grey_png(const char* name, const uint8_t* grey, int32_t width, int32_t height) {
#ifdef FZGX_HAVE_RENDER
  if (width <= 0 || height <= 0 || g_dev_dump_dir.empty()) return 0;
  std::vector<uint8_t> rgba((size_t)width * (size_t)height * 4u, 255);
  for (size_t i = 0; i < (size_t)width * (size_t)height; i++) rgba[4 * i] = rgba[4 * i + 1] = rgba[4 * i + 2] = grey[i];
  std::error_code ec;
  fs::create_directories(g_dev_dump_dir, ec);
  return fzgx::render::write_png((fs::path(g_dev_dump_dir) / name).string(), rgba.data(), width, height) ? 1 : 0;
#else
  (void)name, (void)grey, (void)width, (void)height;
  return 0;
#endif
}

int main(int argc, char** argv) {
  // where the program's messages go (console.h: a window program has no standard handles when Explorer starts it)
  fzgx::app::console::setup(argc, argv);
  Options opt;
  if (!parse(argc, argv, opt)) {
    // a wrong option typed in a command prompt: its message went into NUL (no standard handles); printed again in that
    // prompt's console when there is one (console.h: never a new window, never a message box)
    if (fzgx::app::console::attach_for_message()) {
      Options again;
      parse(argc, argv, again);
    }
    return 2;
  }
  opt.unattended = opt.headless || window_never_shown();
  g_dump_screen = opt.dump_screen;
  // the in-game menu's "Restart now" starts the program again at its very end (registered first: runs last)
  fzgx::app::ui::game_menu_install_restart();
  if (opt.restore_saves) {  // asks with message boxes: not for unattended runs
    if (opt.unattended)
      return std::fprintf(stderr, "--restore-saves asks the player; it cannot run %s\n",
                          opt.headless ? "--headless" : "in a window that is never shown"),
             2;
    return fzgx::app::run_restore_saves(opt.data_dir, opt.save_dir);
  }
  if (!opt.import_saves.empty()) {  // asks with message boxes: not for unattended runs
    if (opt.unattended)
      return std::fprintf(stderr, "--import-save asks the player; it cannot run %s\n",
                          opt.headless ? "--headless" : "in a window that is never shown"),
             2;
    return fzgx::app::run_import_saves(opt.data_dir, opt.save_dir, opt.import_saves);
  }
#ifdef _WIN32
  if (opt.unattended) {
    // Unattended runs (tests, scripts, a window nobody sees): a crash or abort must end the process with an exit code
    // and a message on stderr, not open a Windows error window that waits for a click.
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    // the C runtime's own error messages (a failed assert() in a build with asserts, ...): a window program's C runtime
    // shows them in a message box by default; here they go to standard error (the session log)
    _set_error_mode(_OUT_TO_STDERR);
  }
#endif
  // The session log <save>/logs/ProjectZero-<date>-<time>.log keeps everything printed from here on, and a crash, fatal
  // error or hang from here on ends with a report in <save>/reports (docs/DIAGNOSTICS.md).
  fzgx::app::diag::open(opt.save_dir, opt.unattended, argc, argv);
  if (opt.unattended && !opt.headless) {  // (the session log says so: a run in a window nobody sees)
    std::printf(
        "unattended: the window is never shown (%s): a crash, a fatal error or a hang writes its report and "
        "ends the program without a message box\n",
        launcher_test().active() ? "FZGX_LAUNCHER_TEST" : "FZGX_HIDDEN_WINDOW");
    std::fflush(stdout);
  }
#ifdef _WIN32
  if (opt.unattended) {  // (set before diag::open above; said here so that the session log has it)
    std::printf("unattended: the C runtime's error messages (a failed assert() and the like) go to standard error, "
                "not into a message box\n");
    std::fflush(stdout);
  }
#endif
  // --lod-costs (development): the machines' draw times stored as measured, else 0
  fzgx::port::vi::set_lod_costs_measured(opt.lod_costs_measured);
#ifdef FZGX_HAVE_RENDER
  g_render_save_dir = opt.save_dir;
  g_render_deterministic = opt.virtual_time;
  // The console's deflicker filter only with --deflicker: without it the display copies stay sharp (docs/RENDERER.md
  // "Display copies: the deflicker filter")
  fzgx::render::set_copy_filter(opt.deflicker);
#endif
  // The game code is compiled with FMA3 instructions (cpu_check.h): on a processor without them, say so and stop
  // before any of it runs (the message goes to the session log as well).
  if (std::string cpu_message; !fzgx::app::cpu_can_run_game(cpu_message)) {
    error_box(cpu_message, opt.unattended);
    return 3;
  }

#ifdef FZGX_HAVE_RENDER
  if (!opt.ui_dump.empty()) {  // development: the launcher's pages as PNG files, headless
    fzgx::app::ui::DumpOptions d;
    d.dir = opt.ui_dump;
    d.script = opt.ui_script;
    d.save_dir = opt.save_dir;
    d.default_data_dir = opt.data_given ? opt.data_dir : beside_program("data");  // --data: the dumps' data folder
    d.program = program_path(argv[0]);
    d.width = opt.ui_width;
    d.height = opt.ui_height;
    d.opengl = opt.renderer == "opengl";
    return fzgx::app::ui::run_ui_dump(d);
  }
#endif

  // "Older gamepads (DirectInput)" (settings.ini [controls] older_gamepads; docs/INPUT_AND_SAVES.md "Older gamepads"):
  // SDL reads it when its gamepads start, so before SDL_Init. A player's run (and the launcher's test mode) takes the
  // setting; scripted runs keep the default (off), as they read no settings.
  if (!opt.headless) {
    const bool player_run = (opt.input_script.empty() && opt.frames == 0) || launcher_test().active();
    st::Settings file;
    if (player_run) st::load(st::file_path(opt.save_dir), file);
    fzgx::port::pad::host::set_directinput_at_start(
        player_run && file.older_gamepads,
        player_run ? "the setting Older gamepads (DirectInput)" : "the default of scripted runs");
  }
  const SDL_InitFlags flags = opt.headless ? 0 : (SDL_INIT_VIDEO | SDL_INIT_GAMEPAD | SDL_INIT_AUDIO | SDL_INIT_EVENTS);
#ifdef __linux__
  set_linux_app_metadata();
#endif
#ifdef __APPLE__
  // the program's name for macOS (the menu bar, the Dock), and MoltenVK as the Vulkan library SDL loads
  SDL_SetAppMetadata(kMacAppName, fzgx_version, kMacAppId);
  SDL_SetHint(SDL_HINT_VULKAN_LIBRARY, fzgx::render::kMoltenVkLibrary);
#endif
  if (!SDL_Init(flags)) {
    error_box(std::string("SDL_Init failed: ") + SDL_GetError(), opt.unattended);
    return 1;
  }
  // a Ctrl+C or the closing of the program's console (--console) ends it as closing its window does (console.h)
  fzgx::app::console::set_quit_ready((flags & SDL_INIT_EVENTS) != 0);
  // The gamepads: the input thread reads them from now on (also for the launcher), and SDL's device detection runs
  // there instead of inside the event pump (docs/INPUT_AND_SAVES.md "Threads / SDL"; FZGX_INPUT_THREAD=0: as before).
  if (!opt.headless) fzgx::port::pad::host::start();
  // A player at the screen: the settings (docs/SETTINGS.md), the window, the renderer and the launcher come first. Headless
  // and scripted runs never read the settings nor show the launcher; headless runs start as they always did.
  PlayerSettings ps;
  SDL_Window* window = nullptr;
  bool render_ready = false;
  // the graphics API (GraphicsApi above): --renderer, else a player's setting (below), else Vulkan
  GraphicsApi api;
  api.explicit_api = !opt.renderer.empty();
  api.chosen_opengl = api.opengl = opt.renderer == "opengl";
  const bool scripted = !opt.input_script.empty() || opt.frames > 0;
  if (opt.headless) {
    if (!ensure_data(opt)) return 1;
    fs::create_directories(opt.save_dir);
  } else {
    fs::create_directories(opt.save_dir);
    load_player_settings(opt, ps);
    // the aspect ratio before the launcher (the file's, or --aspect): a different one after it is the player's choice
    const std::string aspect_before_launcher = ps.run.aspect_ratio;
    const LauncherTest test = launcher_test();
    // a player at the screen (not scripted; the launcher's test mode plays one): his setting chooses the graphics API
    // (scripted runs keep Vulkan unless --renderer), and it may fall back to the other API; headless and scripted runs
    // stop instead (docs/SETTINGS.md "Graphics API")
    api.player = !scripted || test.active();
    if (opt.renderer.empty() && api.player) {
      api.from_setting = true;
      api.chosen_opengl = api.opengl = ps.run.backend == st::kBackendOpenGL;
    }
    ps.run.backend = api.chosen();  // the run's choice (the launcher and the in-game menu show it)
    // a window nobody sees (window_never_shown: the launcher's test mode, FZGX_HIDDEN_WINDOW): never shown, and an
    // unattended run (no message boxes either)
    const bool unseen = opt.unattended;
    const bool show = !unseen;
#ifdef FZGX_HAVE_RENDER
    if (!start_graphics(window, false, ps.run, render_config(ps.run), api, show, unseen)) return 1;
    render_ready = true;
    fzgx::app::ui::apply_picture_options(ps.run);  // (0.4.0: the window's, the textures' and the shadows' options)
    const bool launcher =
        test.active() || (!scripted && !opt.no_launcher &&
                          (opt.launcher || ps.run.show_launcher || !fzgx::data_folder_is_valid(opt.data_dir)));
    // the fallback's one notice: in the launcher, else a message box for a player at the screen
    if (api.fallback && !launcher && !scripted && !unseen) fallback_message(window, api, opt, ps);
    if (launcher) {
      if (!run_launcher(opt, ps, window, argv[0], test, api, show, unseen)) {
        log_graphics_api(api);  // (the session log's header that says it otherwise is not written)
        fzgx::render::shutdown();
        SDL_DestroyWindow(window);
        // (an input thread left inside SDL: no SDL_Quit, which would wait for SDL's joystick lock)
        fzgx::app::console::set_quit_ready(false);
        if (fzgx::port::pad::host::stop()) SDL_Quit();
        return 0;
      }
      // what the player chose for the picture (the window is already as chosen)
      fzgx::render::set_internal_scale(ps.run.internal_scale);
      fzgx::render::set_vsync(ps.run.vsync);
      fzgx::app::ui::apply_picture_options(ps.run);  // the window's stretch and scaling and the 0.4.0 options
      fzgx::render::set_edge_smoothing(st::edge_samples(ps.run.edge_smoothing),
                                       st::edge_sample_shading(ps.run.edge_smoothing));
      fzgx::render::set_post_smoothing((fzgx::render::PostAA)ps.run.post_smoothing);
    }
    opt.scale = fzgx::render::internal_scale_y_x100() / 100;  // the session log's header (the setting)
#endif
    if (!ensure_data(opt)) return 1;
    fzgx::app::diag::set_report_key(ps.run.key_report);
    fzgx::app::stall::set_name_other_programs(ps.run.name_other_programs);  // the stall lines' privacy setting
    // the ultrawide option (docs/WIDESCREEN.md): a player's settings; scripted runs keep the development variables. An
    // aspect wider than 16:9 chosen in the launcher just now switches the game's own Wide Screen option on at the
    // game's first menu; an unchanged setting does not (the game's own setting, saved in its game data, wins: a player
    // who set the game back to 4:3 keeps it) - unless the request of an earlier choice is still
    // pending in settings.ini because the game has not saved its Wide Screen option on yet (a new
    // memory card saves the game data before the game takes the request). Scripts set the game's option themselves
    // ("!wide-screen"); the launcher's test mode plays a player's start (tests/app/run_launcher.cmake "aspect*").
    if ((opt.input_script.empty() && opt.frames == 0) || test.active()) {
      fzgx::app::ui::wide_screen_request_setup(opt.save_dir);
      fzgx::app::ui::apply_aspect(window, ps.run,
                                  ps.run.aspect_ratio != aspect_before_launcher ||
                                      fzgx::app::ui::wide_screen_request_pending());
    }
  }

  fzgx::port::InitOptions po;
  po.data_dir = opt.data_dir;
  po.save_dir = opt.save_dir;
  po.headless = opt.headless;
  po.virtual_time = opt.virtual_time;
  fzgx::port::init(po);
  // Saves: the game's check of its files, the crash mark (the start after a crash checks every save and repairs
  // damaged ones from the backups) and the damaged-save messages - only for a player at the screen, never in
  // unattended or scripted runs (save_notices.h; docs/INPUT_AND_SAVES.md "Damaged saves: what the player sees").
  if (!fzgx::app::saves_begin(window, !opt.unattended && opt.input_script.empty() && opt.frames == 0)) return 1;
  // Real-time play: saving does not wait for the disk (card/storage.h); deterministic runs keep every write
  // synchronous.
  if (!opt.virtual_time) fzgx::port::storage::set_deferred_durability(true);

#ifdef FZGX_HAVE_RENDER
  if (!render_ready) {  // headless (windows started their renderer before the launcher); never a fallback
    fzgx::render::Config rc;
    rc.headless = opt.headless;
    rc.deterministic = opt.virtual_time;
    rc.save_dir = opt.save_dir;
    rc.internal_scale = opt.scale;
    st::Settings cl;  // --edge-smoothing / --post-smoothing and the 0.4.0 options (headless: the command line only)
    command_line_over(opt, cl);
    smoothing_config(cl, rc);
    if (!start_graphics(window, true, ps.run, rc, api, false, true)) return 1;
    fzgx::app::ui::apply_picture_options(cl);
  }
  fzgx::app::diag::set_graphics_api(api.how());  // the log's header, problem and crash reports
  if (!opt.dump_dir.empty()) fs::create_directories(opt.dump_dir);
  // Development commands of input scripts: "!debug-keys" / "!debug-keys-off" turn the original's debug keys on and
  // off (scenarios let the computer drive player 1's machine with "!debug-keys P2:X" and take it back the same way;
  // while the keys are on and player 1 drives, the original also records his driving line, get_line.c).
  // "!unlock-all" unlocks everything the game unlocks by playing (dev_commands.c; run it at the mode select).
  // "!unlock-diamond-cup" unlocks only the Diamond Cup, "!tickets=N" sets the ticket count, "!progress[=LABEL]" prints
  // the shop's part of the game progress (pilots, parts, AX courses, sound items, tickets) as one "progress:" line and
  // "!music[=LABEL]" whether the next race plays a cover version, "!records-panel[=LABEL]" whether the records screen
  // shows the password panel of a cup's button code (docs/STATUS.md "Cheat codes"). "!captions[=LABEL]" prints the
  // movie caption option, "!spares[=LABEL]" the spare machines and player 1's knock-outs, "!car[=LABEL]" player 1's
  // speed, distance, height, wrong way and energy, "!record[=LABEL]" the course's time attack record and the last time
  // attack's place in it, "!standings[=LABEL]" the total ranking with the points, "!bgm[=LABEL]" the file of the
  // music player; "!rivals-energy=N" sets the energy of the
  // computer machines, "!ko=N" player 1's knock-outs and "!pilot-hunt" makes "!pilot" chase and spin-attack the
  // computer machines (docs/STATUS.md "Hidden features and techniques").
  // "!debug-keys-return" is the port's return-only mode (car.h CAR_DEBUG_KEYS_RETURN_ONLY): in a race with computer
  // rivals only "!debug-keys-return P2:X" hands the machines back to the players.
  // "!autopilot" / "!autopilot-off": from then on the computer drives player 1 through every race and gives the
  // machine back on the final straight, both with those debug keys (dev_commands.c; the presenter below presses X on
  // controller 2 for it). "!wait-EVENT" and "!end" are the input script's own words (input_script.h; the events are
  // dev_commands.c dev_wait_event).
  g_input_script_dir = opt.input_script.empty()
                           ? std::string()
                           : fzgx::port::storage::to_utf8(fs::absolute(opt.input_script).parent_path());
  g_dev_dump_dir = opt.dump_dir.empty() ? opt.save_dir : opt.dump_dir;
  fzgx::app::input_script_set_command_handler([](const std::string& command) {
    if (settings_dev_command(command)) return true;  // "!menu=FILE", "!host=N", "!keys=...", "!pad"
    if (command == "debug-keys?" || command == "debug-keys-off?" || command == "debug-keys-return?" ||
        command == "unlock-all?" || command == "autopilot?" || command == "autopilot-off?" || command == "pilot?" ||
        command == "pilot-log?" || command == "pilot-off?" || command == "pilot-hunt?" || command == "pilot-snake?" ||
        command == "pilot-resume?")
      return true;
    // "!pilot": dev_pilot.c steers player 1 (holding A) and every change is printed as a script line "[pilot] FRAME A
    // stick X 0", from which a scenario can be made (story_chapter1_clear.txt); "!pilot-log" / "!pilot-off".
    // "!pilot-resume": the same, and whenever the pilot stops steering (the computer drives, the race is over)
    // controller 1 goes back to the script's own last line with its pulses (input_script_resume; with "!pilot" the
    // pilot's last buttons stay until the next script line for controller 1: scripts that pulse A through the menus
    // between "!autopilot" races then need a pulse line every few hundred frames).
    if (command == "pilot" || command == "pilot-log" || command == "pilot-off" || command == "pilot-hunt" ||
        command == "pilot-snake" || command == "pilot-resume") {
      g_pilot = command == "pilot-log" ? 2 : command == "pilot-off" ? 0 : 1;
      g_pilot_resume = command == "pilot-resume";
      dev_pilot_set_hunt(command == "pilot-hunt");
      dev_pilot_set_snake(command == "pilot-snake");
      return true;
    }
    if (command == "autopilot" || command == "autopilot-off") {
      g_autopilot = command == "autopilot";
      dev_autopilot_reset();
      return true;
    }
    if (command == "debug-keys" || command == "debug-keys-off" || command == "debug-keys-return") {
      car_set_debug_keys(command == "debug-keys" ? 1 : command == "debug-keys-return" ? 2 : 0);
      return true;
    }
    if (command == "unlock-all") {
      dev_unlock_all();
      return true;
    }
    if (command == "unlock-diamond-cup?" || command == "unlock-diamond-cup") {
      if (command == "unlock-diamond-cup") dev_unlock_diamond_cup();
      return true;
    }
    // "!progress", "!music", "!records-panel", each also as "!name=LABEL" (LABEL: letters, digits, '-', '_'): one line
    // "name LABEL: ..." of the game state for the "# expect:" lines of scenarios.
    static const struct {
      const char* name;
      void (*print)(const char* label);
    } kPrints[] = {{"progress", dev_print_progress},
                   {"music", dev_print_music},
                   {"records-panel", dev_print_records_panel},
                   {"captions", dev_print_captions},
                   {"spares", dev_print_spares},
                   {"car", dev_print_car},
                   {"record", dev_print_record},
                   {"standings", dev_print_standings},
                   // "!bgm[=LABEL]": the file the game's music player plays ("bgm[ LABEL]: /snd/..." or "-" when none)
                   {"bgm", [](const char* label) {
#ifdef FZGX_HAVE_AUDIO
                      const std::string file = fzgx::port::cri::stream_file(dev_music_player());
#else
                      const std::string file;
#endif
                      std::printf("bgm%s%s: %s\n", label[0] != '\0' ? " " : "", label,
                                  file.empty() ? "-" : file.c_str());
                      std::fflush(stdout);
                    }}};
    for (const auto& print : kPrints) {
      const size_t n = std::strlen(print.name);
      if (command.compare(0, n, print.name) != 0) continue;
      std::string label = command.substr(n);
      const bool probe = !label.empty() && label.back() == '?';
      if (probe) label.pop_back();
      if (!label.empty()) {
        if (label[0] != '=' || label.size() == 1 ||
            label.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_", 1) !=
                std::string::npos)
          return false;
        label.erase(0, 1);
      }
      if (!probe) print.print(label.c_str());
      return true;
    }
    // "!rivals-energy=N" (N decimal, at most 999): the energy of every computer machine of the race; "!ko=N" (at most
    // 30): player 1's knock-outs in this race (dev_commands.c)
    static const struct {
      const char* prefix;
      void (*set)(uint32_t value);
    } kSets[] = {{"rivals-energy=", dev_set_rivals_energy}, {"ko=", dev_set_ko}};
    for (const auto& set : kSets) {
      const size_t n = std::strlen(set.prefix);
      if (command.compare(0, n, set.prefix) != 0) continue;
      std::string number = command.substr(n);
      const bool probe = !number.empty() && number.back() == '?';
      if (probe) number.pop_back();
      if (number.empty() || number.size() > 3 || number.find_first_not_of("0123456789") != std::string::npos)
        return false;
      if (!probe) set.set(static_cast<uint32_t>(std::stoul(number)));
      return true;
    }
    // "!tickets=N" (N decimal, at most 99999: GameProgress.tickets)
    if (command.rfind("tickets=", 0) == 0) {
      std::string number = command.substr(8);
      const bool probe = !number.empty() && number.back() == '?';
      if (probe) number.pop_back();
      if (number.empty() || number.size() > 5 || number.find_first_not_of("0123456789") != std::string::npos)
        return false;
      if (!probe) dev_set_tickets(static_cast<uint32_t>(std::stoul(number)));
      return true;
    }
    // the commands of the unlock checks (dev_commands.c dev_command: "!unlocks[=LABEL]", "!cup-cleared=CLASS-CUP",
    // "!part-available=N", "!story-unlock=D-C", "!unlock-master-class", "!rivals-weak=N"; docs/STATUS.md "Unlock
    // conditions"), "!captures[=LABEL]" and "!staff-roll" (the race captures of the staff roll and the staff roll;
    // docs/DIAGNOSTICS.md), "!results[=LABEL]" (the cup results: placings, race points, totals, the total ranking, the
    // pilot points), "!ax-course=N" (AX course N bought), "!story-cleared=D-C" (a story chapter marked cleared),
    // "!staff-ghost=COURSE" (a staff ghost on sale), "!ghosts[=LABEL]" (the race's ghosts), "!interviews[=LABEL]" (the
    // interview questions asked), "!balance=N" (controller 1's balance slider) and "!wide-screen" (the game's Wide
    // Screen mode; docs/SETTINGS.md "Development commands of input scripts"); a value out of range is refused like an
    // unknown command
    {
      const bool probe = !command.empty() && command.back() == '?';
      const std::string name = probe ? command.substr(0, command.size() - 1) : command;
      if (dev_command(name.c_str(), probe ? 0 : 1) != 0) return true;
    }
    return false;
  });
  fzgx::app::input_script_set_wait_handler(
      [](const std::string& event, int poll) { return dev_wait_event(event.c_str(), poll) != 0; });
  if (!opt.input_script.empty() && !fzgx::app::input_script_load(opt.input_script)) return 1;
  const bool perf = opt.perf || !opt.perf_csv.empty();
  if (perf && !g_perf.open(opt)) {
    std::fprintf(stderr, "cannot write %s\n", opt.perf_csv.c_str());
    return 1;
  }
  if ((!opt.state_log.empty() || !opt.race_input.empty()) && !fzgx::app::parity::open(opt.state_log, opt.race_input))
    return 1;
  if (!opt.resync.empty() && !fzgx::app::parity::open_resync(opt.resync, opt.resync_map)) return 1;
  if (!opt.mem_log.empty()) {
    if (!fzgx::app::mem_log_open(opt.mem_log, opt.mem_every)) {
      std::fprintf(stderr, "cannot write %s\n", opt.mem_log.c_str());
      return 1;
    }
    std::atexit([] { fzgx::app::mem_log_close(); });
  }
  if (opt.interp_residual) {  // development (docs/FRAMERATE.md "Tags (0.2.0)")
    if (opt.interp > 0) {
      std::fprintf(stderr, "--interp-residual: not with --interp\n");
      return 2;
    }
    fzgx::render::set_interpolation(true);
    std::atexit([] {
      std::printf("[residual] mean %.1f pixels over %ld pictures (%dx%d, differing by more than 40)\n",
                  g_residual_count ? g_residual_sum / (double)g_residual_count : 0.0, g_residual_count, g_residual_w,
                  g_residual_h);
    });
  }
  if (opt.interp > 0) {  // prototype (docs/FRAMERATE.md)
    fzgx::render::set_interpolation(true);
    std::atexit([] {
      const fzgx::render::InterpStats& is = fzgx::render::interp_stats();
      const double n = is.presented ? (double)is.presented : 1.0;
      std::printf("[interp] pictures %llu interpolated %llu: %.3f ms each (replay %.3f, present %.3f); cuts %llu, "
                  "corrected runs %llu (objects %llu), draws of older EFB copies %llu, copies kept %llu; "
                  "replayed and compared %ld, differ %ld\n",
                  (unsigned long long)is.pictures, (unsigned long long)is.presented, (double)is.cpu_ns / 1e6 / n,
                  (double)is.replay_ns / 1e6 / n, (double)is.present_ns / 1e6 / n, (unsigned long long)is.cuts,
                  (unsigned long long)is.fixed_runs, (unsigned long long)is.object_draws,
                  (unsigned long long)is.stale_copy_draws, (unsigned long long)is.copies_kept, g_interp_checked,
                  g_interp_differ);
#ifdef __APPLE__
      std::printf("[interp] %ld more pictures differ in up to %zu pixels (the GPU's own variation)\n", g_interp_noisy,
                  g_interp_noise_most);
#endif
    });
  }
  // the frame rate (docs/FRAMERATE.md): a player's settings, or the command line (also in headless and scripted runs)
  {
    fzgx::app::pacer::Config pc;
    if (!opt.headless && opt.input_script.empty() && opt.frames == 0) pc = fzgx::app::pacer::from_settings(ps.run);
    if (opt.frame_rate >= 0) pc.unlocked = opt.frame_rate == 1;
    if (opt.frame_limit >= 0) pc.limit = opt.frame_limit;
    if (opt.headless) pc.vsync = false;
    fzgx::app::pacer::init(window);
    fzgx::app::pacer::set_stress(opt.frame_stress);
    fzgx::app::pacer::set_switch_every(opt.frame_switch);
    fzgx::app::pacer::configure(pc);
    if (perf || opt.frame_rate >= 0) fzgx::app::pacer::enable_stats();
    if (!opt.perf_csv.empty()) {  // <name>.presents.csv: the time of every picture shown
      fs::path pp = opt.perf_csv;
      pp.replace_extension(".presents.csv");
      if (!fzgx::app::pacer::open_log(pp.string())) std::fprintf(stderr, "cannot write %s\n", pp.string().c_str());
    }
    if (perf || opt.frame_rate >= 0) std::atexit([] { fzgx::app::pacer::report(); });
    g_dump_opt = &opt;
    if (!opt.dump_dir.empty()) fzgx::app::pacer::set_present_observer(&dump_paced_picture);
  }
  fzgx::port::vi::set_presenter([&opt, perf](bool black) {
    static long frame = 0;
    fzgx::app::pacer::present_game(black);  // fixed 60: render::present; unlocked: the pacer shows it (frame_pacer.h)
    shadows_follow_efb();  // a new internal resolution or edge smoothing: the shadows drawn again (0.4.0)
    // the shown picture's aspect (its display copy's, VISetDisplayAspect: 16:9 in the game's wide screen mode, wider in
    // the ultrawide option's race pictures)
    const float aspect = fzgx::render::last_frame_aspect();
    frame++;
    g_presented_frame = frame;
    fzgx::app::diag::frame(frame, aspect);  // session log events, problem report buffers
    fzgx::app::ui::wide_screen_request_frame();  // a pending Wide Screen request: saved by the game yet?
    fzgx::app::parity::presented(frame);    // the frame number of --input scripts in the --state-log
    if (perf) g_perf.frame(frame);
    if (!opt.mem_log.empty()) fzgx::app::mem_log_frame(frame);
    if (!opt.profile.empty()) fzgx::app::profiler_set_frame(frame + 1);  // samples from now on belong to the next frame
    if (!opt.profile.empty() && frame == std::max(1L, opt.profile_from)) fzgx::app::profiler_start(opt.profile, 1000);
    if (!opt.profile.empty() && frame == opt.profile_to) fzgx::app::profiler_stop();
    if (!opt.input_script.empty()) {
      fzgx::app::input_script_frame(frame);
      dev_frame();  // "!rivals-weak" (dev_commands.c)
      // "!autopilot": like "!debug-keys P2:X" / "!debug-keys-return P2:X" (debug keys off again the next frame, X held
      // for 10 frames, asked again after 20 frames); A held on controller 1 from the return to the line
      static long press_frame = -1;
      if (press_frame >= 0 && frame == press_frame + 1) {
        car_set_debug_keys(0);
      } else if (press_frame >= 0 && frame == press_frame + 10) {
        fzgx::app::input_script_set_extra(1, 0);
      } else if (press_frame >= 0 && frame >= press_frame + 20) {
        press_frame = -1;
      }
      if (g_autopilot) {
        const int32_t todo = dev_autopilot_frame();
        const int32_t mode = todo & 3;
        fzgx::app::input_script_set_extra(0, (todo & 4) ? PAD_BUTTON_A : 0);
        if (mode != 0 && press_frame < 0) {
          press_frame = frame;
          car_set_debug_keys(static_cast<uint8_t>(mode));
          fzgx::app::input_script_set_extra(1, PAD_BUTTON_X);
          std::printf("[frame %ld] autopilot: %s\n", frame,
                      mode == 1 ? "the computer drives player 1" : "player 1 drives again");
        }
      } else {
        fzgx::app::input_script_set_extra(0, 0);
      }
      // "!pilot": player 1 holds A and steers as dev_pilot.c says; each change is printed as the script line that
      // does the same
      static int32_t pilot_stick = kDevPilotNoRace;
      if (g_pilot != 0) {
        const int32_t stick = dev_pilot_frame(frame);
        if (g_pilot == 1 && stick != kDevPilotNoRace && stick != pilot_stick) {
          // values above kDevPilotNoRace are kDevPilotSpin (Z held: a spin attack of "!pilot-hunt") and / or
          // kDevPilotIdle (no A: FZGX_PILOT_MAXSPEED) with the stick X + 128
          const bool flags = stick > kDevPilotNoRace;
          const bool spin = flags && (stick & kDevPilotSpin) != 0;
          const bool idle = flags && (stick & kDevPilotIdle) != 0;
          // ("!pilot-snake": kDevPilotL / kDevPilotR hold L / R, kDevPilotBoost presses Y)
          const bool left = flags && (stick & kDevPilotL) != 0;
          const bool right = flags && (stick & kDevPilotR) != 0;
          const bool boost = flags && (stick & kDevPilotBoost) != 0;
          const int32_t x = flags ? (stick & 0xFF) - 128 : stick;
          fzgx::app::input_script_set(0,
                                      (idle ? 0 : PAD_BUTTON_A) | (spin ? PAD_TRIGGER_Z : 0) |
                                          (left ? PAD_TRIGGER_L : 0) | (right ? PAD_TRIGGER_R : 0) |
                                          (boost ? PAD_BUTTON_Y : 0),
                                      x, 0);
          std::printf("[pilot] %ld%s%s%s%s%s stick %d 0\n", frame, idle ? "" : " A", spin ? " Z" : "",
                      left ? " L" : "", right ? " R" : "", boost ? " Y" : "", static_cast<int>(x));
        }
        if (g_pilot == 1 && g_pilot_resume && stick == kDevPilotNoRace && pilot_stick != kDevPilotNoRace) {
          fzgx::app::input_script_resume(0);  // "!pilot-resume"
          std::printf("[pilot] %ld script\n", frame);
        }
        pilot_stick = stick;
      } else {
        pilot_stick = kDevPilotNoRace;
      }
    }
    // the last frame: --frames N, or the input script's "!end"
    const bool script_end = !opt.input_script.empty() && fzgx::app::input_script_ended();
    const bool last = (opt.frames > 0 && frame >= opt.frames) || script_end;
    if (last && !script_end && !opt.input_script.empty()) fzgx::app::input_script_report_unfinished(frame);
    if (!opt.dump_dir.empty() && ((frame >= opt.dump_from && frame % opt.dump_every == 0) || last)) {
      std::vector<uint8_t> rgba;
      int w = 0, h = 0;
      if (fzgx::render::read_last_frame_rgba(rgba, w, h)) {
        widen_rgba(rgba, w, h, aspect);
        char name[64];
        std::snprintf(name, sizeof(name), "frame_%06ld.png", frame);
        fzgx::render::write_png((fs::path(opt.dump_dir) / name).string(), rgba.data(), w, h);
      }
    }
    // --interp 1 (prototype, docs/FRAMERATE.md): every game picture is replayed unchanged (t = 1) and must equal the
    // game's own picture
    if (opt.interp == 1 && fzgx::render::can_interpolate()) {
      long& checked = g_interp_checked;
      long& differ = g_interp_differ;
      std::vector<uint8_t> game, replay;
      int gw = 0, gh = 0, rw = 0, rh = 0;
      if (fzgx::render::read_last_frame_rgba(game, gw, gh) && fzgx::render::present_interpolated(1.0f) &&
          fzgx::render::read_last_frame_rgba(replay, rw, rh)) {
        checked++;
        if (gw != rw || gh != rh || game != replay) {
          differ++;
          size_t px = 0;
          int most = 0;  // the largest difference of a colour channel
          for (size_t i = 0; gw == rw && gh == rh && i < game.size(); i += 4) {
            if (std::memcmp(&game[i], &replay[i], 4) == 0) continue;
            px++;
            for (int k = 0; k < 3; k++) most = std::max(most, std::abs((int)game[i + k] - (int)replay[i + k]));
          }
#ifdef __APPLE__
          if (gw == rw && gh == rh && px < (size_t)gw * gh / kInterpNoise) {
            differ--;
            g_interp_noisy++;
            g_interp_noise_most = std::max(g_interp_noise_most, px);
          }
#endif
          // (the first 20 from --dump-from on are printed and, with --dump, written)
          static int shown = 0;
          const bool show = frame >= opt.dump_from && shown < 20;
          if (show) {
            shown++;
            std::printf("[interp] frame %ld: the replayed picture differs (%zu pixels, by up to %d)\n", frame, px, most);
          }
          if (show && !opt.dump_dir.empty()) {
            char name[64];
            std::snprintf(name, sizeof(name), "frame_%06ld_replay.png", frame);
            fzgx::render::write_png((fs::path(opt.dump_dir) / name).string(), replay.data(), rw, rh);
            std::snprintf(name, sizeof(name), "frame_%06ld_game.png", frame);
            fzgx::render::write_png((fs::path(opt.dump_dir) / name).string(), game.data(), gw, gh);
          }
        }
        if (checked % 600 == 0) std::printf("[interp] %ld pictures replayed, %ld differ\n", checked, differ);
      }
    }
    // --interp-residual (development, docs/FRAMERATE.md "Tags (0.2.0)"): the newest game picture replayed at t = 0
    // should look like the game picture before it; the pixels differing by more than 40 levels in a colour channel
    // measure what the tags miss (and what moves without being interpolated)
    if (opt.interp_residual) {
      std::vector<uint8_t> game, replay;
      int gw = 0, gh = 0, rw = 0, rh = 0;
      const uint64_t pictures = fzgx::render::interp_stats().pictures;
      const bool one_new = pictures == g_residual_pictures_seen + 1;  // exactly one game picture since the last one
      g_residual_pictures_seen = pictures;
      if (fzgx::render::read_last_frame_rgba(game, gw, gh)) {
        if (one_new && frame >= opt.dump_from && fzgx::render::can_interpolate() && !g_residual_prev.empty() &&
            gw == g_residual_w && gh == g_residual_h && fzgx::render::present_interpolated(0.0f) &&
            fzgx::render::read_last_frame_rgba(replay, rw, rh) && rw == gw && rh == gh) {
          size_t px = 0;
          for (size_t i = 0; i < game.size(); i += 4) {
            int most = 0;
            for (int k = 0; k < 3; k++)
              most = std::max(most, std::abs((int)g_residual_prev[i + k] - (int)replay[i + k]));
            px += most > 40;
          }
          std::printf("[residual] frame %ld: %zu pixels\n", frame, px);
          g_residual_sum += (double)px;
          g_residual_count++;
        }
        g_residual_prev = std::move(game);
        g_residual_w = gw;
        g_residual_h = gh;
      }
    }
    // --interp N: the pictures between the previous game picture and this one
    if (opt.interp > 1 && fzgx::render::can_interpolate()) {
      for (int i = 1; i < opt.interp; i++) {
        if (!fzgx::render::present_interpolated((float)i / (float)opt.interp)) break;
        const long prev = frame - 1;
        if (!opt.dump_dir.empty() && prev >= opt.dump_from && prev % opt.dump_every == 0) {
          std::vector<uint8_t> rgba;
          int w = 0, h = 0;
          if (fzgx::render::read_last_frame_rgba(rgba, w, h)) {
            widen_rgba(rgba, w, h, aspect);
            char name[64];
            std::snprintf(name, sizeof(name), "frame_%06ld_%02d.png", prev, i);
            fzgx::render::write_png((fs::path(opt.dump_dir) / name).string(), rgba.data(), w, h);
          }
        }
      }
    }
    if ((opt.frames > 0 && frame % 600 == 0) || last) {
      const fzgx::render::Stats& st = fzgx::render::stats();
      std::printf("[frame %ld] copies %llu draws %llu vertices %llu textures %llu efb copies %llu (images %llu)", frame,
                  (unsigned long long)st.frames, (unsigned long long)st.draws, (unsigned long long)st.vertices,
                  (unsigned long long)st.texture_uploads, (unsigned long long)st.efb_copies,
                  (unsigned long long)st.efb_copy_images);
#ifdef FZGX_HAVE_AUDIO
      // position in the --audio-out file (AX frames of 5 ms)
      std::printf(" audio %.2f s", fzgx::port::audio::frames_run() * 0.005);
#endif
      std::printf("\n");
      // 0.4.0 counters on lines of their own, only when they counted something (the line above stays as it was)
      if (last && car_port_shadows_redrawn() > 0)
        std::printf("shadows drawn again: %u\n", (unsigned)car_port_shadows_redrawn());
      std::fflush(stdout);
    }
    if (last) {
      if (perf) g_perf.finish(frame);
      if (g_dev_expect_failures > 0) {  // "!expect-edge=MODE" / "!expect-post=MODE" of the input script
        std::fprintf(stderr, "%d \"!expect-...\" check(s) of the input script failed\n", g_dev_expect_failures);
        std::exit(1);
      }
      std::exit(0);
    }
  });
  // GX draw-sync / draw-done callbacks arrive like interrupts: at the next safe point.
  fzgx::render::set_interrupt_dispatcher([](std::function<void()> fn) { fzgx::port::post_event(std::move(fn)); });
#endif
#ifdef FZGX_HAVE_AUDIO
  if (opt.null_audio) fzgx::port::audio::use_null_device();
  if (!opt.headless) {  // the player's sound settings (docs/SETTINGS.md)
    fzgx::port::audio::set_output_device(ps.run.audio_device);
    fzgx::port::audio::set_output_latency_ms(ps.run.audio_latency_ms);
    fzgx::port::audio::set_volume((float)ps.run.volume / 100.0f);
  }
  fzgx::port::audio::init(opt.headless);
  if (!opt.movie_sync.empty()) fzgx::port::cri::set_movie_sync_log(opt.movie_sync);
  if (!opt.audio_out.empty()) {
    if (!g_wav.open(opt.audio_out)) {
      std::fprintf(stderr, "cannot write %s\n", opt.audio_out.c_str());
      return 1;
    }
    std::atexit([] { g_wav.close(); });
  }
  // every output block: the --audio-out file and the last 30 s of the problem reports (diag.h)
  fzgx::port::audio::set_capture([](const int16_t* stereo, size_t n) {
    g_wav.write(stereo, n);
    fzgx::app::diag::audio(stereo, n);
  });
#endif

  // The in-game menu (docs/SETTINGS.md, ui/game_menu.h): F1 or the gamepad combination for a player at the screen; in
  // headless and scripted runs only the input scripts' "!menu=FILE" opens it. The frame rate and the frame pacer's
  // pause follow the menu.
  {
    fzgx::app::ui::GameMenuSetup ms;
    ms.window = window;
    const bool scripted = !opt.input_script.empty() || opt.frames != 0;
    ms.hotkeys = window && !scripted;
    // "When the game window is not in front" (Pause): only a player's window that is shown has a focus to lose
    // (settings.h not_in_front_pause_off: why not, said once in the session log when the setting is Pause)
    const char* no_focus_pause = st::not_in_front_pause_off(window != nullptr, scripted, opt.unattended);
    ms.focus_pause = no_focus_pause == nullptr;
    ms.no_focus_pause = no_focus_pause ? no_focus_pause : "";
    // development (docs/SETTINGS.md "Tests"): FZGX_FOCUS_TEST=MS - Pause applies also to a window nobody sees or a
    // scripted run's (such a window never has the keyboard focus: with Pause set the game pauses for real at its next
    // event pump), and MS ms after such a pause began the program is asked to quit, as when its window is closed
    if (const char* t = std::getenv("FZGX_FOCUS_TEST"); t && window) {
      ms.focus_pause = true;
      ms.no_focus_pause.clear();
      ms.focus_test_quit_ms = std::max(1, std::atoi(t));
    }
    ms.save_dir = opt.save_dir;
    ms.default_data_dir = beside_program("data");
    ms.program = program_path(argv[0]);
    for (int i = 1; i < argc; i++) {  // without the options the player overrode in the launcher (and their values)
      const std::string a = argv[i];
      if (std::find(g_options_dropped.begin(), g_options_dropped.end(), a) != g_options_dropped.end()) {
        if (a != "--fullscreen") i++;
        continue;
      }
      ms.args.push_back(a);
    }
    ms.dump_dir = opt.dump_dir;
    ms.run = ps.run;
    ms.file = ps.file;
    if (opt.headless) {  // headless runs start from the command line only
      ms.run.internal_scale = opt.scale;
      if (opt.data_given) ms.run.data_dir = opt.data_dir;
    }
    command_line_over(opt, ms.run);  // --renderer, --aspect, --hud-*, --frame-rate, --frame-limit (below) for this run
    if (opt.headless) ms.run.backend = api.chosen();  // (windowed runs: ps.run has the run's choice, or the launcher's)
    ms.backend_given = !api.from_setting;  // --renderer, headless or scripted: not the file's choice (saved if changed)
    ms.backend_in_use = api.backend();
    ms.backend_failed = api.fallback ? api.chosen() : -1;
    ms.backend_notice = api.notice();
    ms.aspect_given = !opt.aspect.empty();
    ms.hud_given = opt.hud_spread >= 0;
    ms.frame_rate_given = opt.frame_rate >= 0;
    ms.frame_limit_given = opt.frame_limit >= 0;
    ms.edge_given = opt.edge_smoothing >= 0;
    ms.post_given = opt.post_smoothing >= 0;
    for (const Options::Given& g : opt.picture) ms.picture_given.push_back(g.given);  // (0.4.0)
    g_dev_window = window;  // ("!window-dump")
    ms.data_given = opt.data_given;
    ms.disc_given = opt.disc_given;
    ms.scale_given = opt.scale_given;
    ms.fullscreen_given = opt.fullscreen;
    fzgx::app::ui::game_menu_setup(ms);
#ifdef FZGX_HAVE_RENDER
    fzgx::app::ui::set_frame_rate_hook([](const st::Settings& s) { fzgx::app::pacer::apply_settings(s); });
    fzgx::app::ui::game_menu_set_pause_hook(&fzgx::app::pacer::suspend);
    // the frame-rate counter (ui/fps_counter.h): a player's window only (development tests: FZGX_FPS_TEST=1 in a
    // scripted run with a window); nothing runs while it is off
    fzgx::app::ui::fps_counter_setup(window, window && (!scripted || fzgx::app::ui::fps_counter_test_mode()), ms.run);
#endif
  }
  // --aspect / --hud-spread / --hud-position (also in headless and scripted runs, which never read the settings): the
  // ultrawide option for this run, over the settings file's (docs/WIDESCREEN.md); the renderer's EFB follows
  // (VIGetTargetAspect). Here they never switch the game's own Wide Screen option (scripts do that themselves with
  // "!wide-screen"; a player's choice in the launcher asked for it above).
  if (!opt.aspect.empty()) {
    int ww = 0, wh = 0;
    if (window) SDL_GetWindowSizeInPixels(window, &ww, &wh);
    if (st::aspect_value(opt.aspect) == 0.0f)
      std::fprintf(stderr, "--aspect %s: not understood\n", opt.aspect.c_str());
    fzgx::port::vi::set_target_aspect(st::target_aspect(opt.aspect, ww, wh));
  }
  if (opt.hud_spread >= 0) fzgx::port::vi::set_hud_spread((float)opt.hud_spread / 100.0f);
  fzgx::port::vi::set_event_pump([]() {
    // the system's modal loop while the player drags or resizes the window runs inside SDL_PollEvent: not a hang (not a
    // deliberate wait for the stall catcher either: a slow SDL_PollEvent is a stall to look at; the catcher recognises
    // the modal loop itself, crash.h)
    const fzgx::app::crash::Wait not_a_hang(false);
    SDL_Event e;
    {
      // (the stall catcher's marker: the system's modal loop runs inside SDL_PollEvent; SDL's gamepad update and device
      // detection no longer do - the input thread runs them, src/port/pad/host_gamepads.h - except with
      // FZGX_INPUT_THREAD=0)
      const fzgx::stall::Block pumping("window event pump (SDL_PollEvent)");
      while (SDL_PollEvent(&e)) {
        fzgx::app::diag::event(e);  // logs window changes; F12 (the problem report key): problem report
        if (e.type == SDL_EVENT_QUIT) {
          fzgx::app::stall::stop();  // the program ends: no stall lines on the way out
          return false;
        }
        // the menu key, the gamepad combination, the fullscreen key (F11), window size changes
        if (fzgx::app::ui::game_menu_event(e)) continue;
#ifdef FZGX_HAVE_RENDER
        if (e.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) fzgx::render::on_window_resized();
        if (e.type == SDL_EVENT_WINDOW_DISPLAY_CHANGED || e.type == SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED)
          fzgx::app::pacer::on_display_changed();  // the refresh rate for the frame rate's limit
#endif
      }
    }
#ifdef FZGX_HAVE_AUDIO
    // a sound card chosen by name that was unplugged or plugged in again: the sound follows (audio_port.h; here, in the
    // pump, so that VIWaitForRetrace's keep_console_float_mode runs after SDL's host code)
    fzgx::port::audio::check_output_device();
#endif
    fzgx::app::diag::pump();
    // the in-game menu when asked for: the game waits there until it closes (ui/game_menu.cpp: paused on purpose,
    // marked for the stall catcher); Quit and Restart now end the program
    const bool go_on = fzgx::app::ui::game_menu_poll();
    if (!go_on) fzgx::app::stall::stop();
    return go_on;
  });

  fzgx::app::diag::report::set_enabled(opt.problem_reports);  // before diag::start (report::init)
  fzgx::app::diag::report::set_input_minutes(opt.input_history_minutes);  // before the first frame is recorded
  fzgx::app::diag::start(
      {window, opt.data_dir, opt.save_dir, opt.scale, opt.headless, opt.virtual_time, opt.watchdog});
  // (development, FZGX_TEST_STALL ":menu-in-loading": the stall catcher opens the in-game menu in a loading pause)
  fzgx::app::stall::set_test_menu_opener(&fzgx::app::ui::game_menu_request_open);
  // main.dol's objects for the game (dol_assets.h): the start-up logo and the synthesized sound waves from the user's
  // sys/main.dol (a black logo and silent waves when it cannot be read; one session-log line either way)
  fzgx::app::dol_assets::load(opt.data_dir);
  dol_assets_game_apply(fzgx::app::dol_assets::boot_logo(), fzgx::app::dol_assets::synth_waves());
  // the long texts of the profile, story and interview modules (disc_texts.h) from the user's data folder: checked
  // above (data_folder_is_valid), so a failure here is rare (a file changed or locked since); the game never runs with
  // empty texts
  if (!fzgx::app::disc_texts::load_or_tell(opt.data_dir, opt.unattended)) {
    fzgx::app::stall::stop();
    fzgx::port::shutdown();
    fzgx::app::console::set_quit_ready(false);
    if (fzgx::port::pad::host::stop()) SDL_Quit();
    return 1;
  }
  // The start-up logo stays as long as on the console in a player's real-time run only (boot_logo_hold.h: the rule);
  // the session log says how long, and a problem report's input.txt carries it ("!boot-logo-hold=N").
  fzgx::app::BootLogoRun logo_run;
  logo_run.headless = opt.headless;
  logo_run.input_script = !opt.input_script.empty();
  logo_run.frames = opt.frames;
  logo_run.virtual_time = opt.virtual_time;
  logo_run.launcher_test = launcher_test().active();
  logo_run.option = opt.boot_logo_hold;
  logo_run.script = fzgx::app::input_script_boot_logo_hold();
  const fzgx::app::BootLogoHold logo_hold = fzgx::app::boot_logo_hold_for(logo_run);
  fzgx::port::vi::set_boot_logo_hold((u32)logo_hold.retraces);
  std::printf("start-up logo: held %ld more retraces after the game's own logo frames (%s)\n", logo_hold.retraces,
              logo_hold.why);
  game_main();  // does not return in normal play (the game exits through OSResetSystem / window close)

  fzgx::port::shutdown();
  fzgx::app::console::set_quit_ready(false);
  if (fzgx::port::pad::host::stop()) SDL_Quit();  // (an input thread left inside SDL: no SDL_Quit)
  return 0;
}
