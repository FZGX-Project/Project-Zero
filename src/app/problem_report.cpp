// Problem reports; see problem_report.h and docs/DIAGNOSTICS.md.
#include "problem_report.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "audio/audio_port.h"
#include "card/storage.h"
#include "diag.h"
#include "diag_game.h"
#include "diag_util.h"
#include "dolphin/pad.h"
#include "pad/host_gamepads.h"
#include "pad/pad_internal.h"
#include "render.h"
#include "session_log.h"
#include "stall.h"
#include "stall_marker.h"
#include "ui/fps_counter.h"
#include "version.h"
#include "vi/vi_port.h"

namespace fzgx::app::diag::report {

namespace {

namespace fs = std::filesystem;
namespace storage = fzgx::port::storage;

struct Picture {
  long frame = -1;
  int w = 0, h = 0;
  std::vector<uint8_t> rgb;
};

// What a report holds, collected at once in the presenter; written by a worker thread.
struct Job {
  fs::path dir;
  std::string name, how;
  long frame = 0;
  std::vector<uint8_t> shot;  // RGBA, as the screen shows it
  int shot_w = 0, shot_h = 0;
  std::vector<Picture> pictures;
  std::vector<int16_t> audio;
  size_t audio_frames = 0;
  std::string input, state;
  std::chrono::steady_clock::time_point start;
};

bool g_enabled = false;  // set_enabled (--problem-reports), before init: read-only while the game runs
std::string g_save_dir;
std::string g_log_note;
// small pictures (presenter only)
std::vector<Picture> g_pictures(kThumbs);
size_t g_picture_next = 0;
long g_thumb_frame = -1;  // the frame the outstanding request will show
// sound (audio capture: the game side; the presenter takes a copy)
std::mutex g_audio_mu;
std::vector<int16_t> g_audio;
size_t g_audio_pos = 0, g_audio_filled = 0;  // frames
// input
InputHistory g_input(kInputFrames);
std::atomic<float> g_last_aspect{4.0f / 3.0f};  // the display aspect at the last present (crash reports)
// requests and the writer
std::atomic<const char*> g_request{nullptr};
std::thread g_worker;
std::atomic<bool> g_busy{false};    // the worker writes a report
std::atomic<bool> g_making{false};  // make() collects one (on the game thread)
std::mutex g_note_mu;
std::string g_note;
uint32_t g_note_color = 0;
std::chrono::steady_clock::time_point g_note_until;

constexpr uint32_t kColorSaving = 0xFFC000;  // amber
constexpr uint32_t kColorSaved = 0x30E040;   // green

void set_note(const std::string& text, int seconds, uint32_t color) {
  std::lock_guard<std::mutex> lk(g_note_mu);
  g_note = text;
  g_note_color = color;
  g_note_until = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
}

std::string local_stamp(std::string* readable) {
  const std::time_t t = std::time(nullptr);
  std::tm tm{};
#ifdef _WIN32
  localtime_s(&tm, &t);
#else
  localtime_r(&t, &tm);
#endif
  if (readable) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%04d-%02d-%02d %02d:%02d:%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                  tm.tm_hour, tm.tm_min, tm.tm_sec);
    *readable = buf;
  }
  return stamp(tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
}

bool write_file(const fs::path& path, const void* data, size_t size) {
#ifdef _WIN32
  std::FILE* f = _wfopen(path.c_str(), L"wb");
#else
  std::FILE* f = std::fopen(path.c_str(), "wb");
#endif
  if (!f) return false;
  const bool ok = std::fwrite(data, 1, size, f) == size;
  return std::fclose(f) == 0 && ok;
}

bool write_text(const fs::path& path, const std::string& text) { return write_file(path, text.data(), text.size()); }

// The settings files and the memory card folders, copied in the presenter (the game does not write them meanwhile;
// card writes still on their way to the disk are waited for first).
int copy_saves(const fs::path& to) {
  storage::wait_pending();
  std::error_code ec;
  const fs::path save = storage::from_utf8(g_save_dir);
  int copied = 0;
  for (const fs::directory_entry& de : fs::directory_iterator(save, ec)) {
    const std::string name = storage::to_utf8(de.path().filename());
    if (de.is_regular_file(ec) && storage::lower(de.path().extension().string()) == ".ini") {
      fs::create_directories(to / "settings", ec);
      fs::copy_file(de.path(), to / "settings" / de.path().filename(), fs::copy_options::overwrite_existing, ec);
      copied += !ec;
    } else if (de.is_directory(ec) && name != "logs" && name != "reports" && name != "crashes") {
      fs::create_directories(to / "save" / de.path().filename(), ec);
      fs::copy(de.path(), to / "save" / de.path().filename(),
               fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
      copied += !ec;
    }
  }
  return copied;
}

int write_buffer_files(const fs::path& dir, const Job& job, uint64_t& bytes);

void write_job(Job job) {
  int files = 0;
  uint64_t bytes = 0;
  auto count = [&files, &bytes](const fs::path& p) {
    std::error_code ec;
    files++;
    bytes += fs::file_size(p, ec);
  };
  if (!job.shot.empty()) {
    const fs::path p = job.dir / "screenshot.png";
    if (render::write_png(storage::to_utf8(p), job.shot.data(), job.shot_w, job.shot_h)) count(p);
  }
  files += write_buffer_files(job.dir, job, bytes);
  if (write_text(job.dir / "state.txt", job.state)) count(job.dir / "state.txt");
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - job.start).count();
  std::printf("report: saved %s (%d files written in %.0f ms, %.1f MB; and the settings and memory cards)\n",
              storage::to_utf8(job.dir).c_str(), files + 1, ms, bytes / 1048576.0);
  std::fflush(stdout);
  log_copy(storage::to_utf8(job.dir / "session.log"));
  set_note("problem report saved: " + job.name, 6, kColorSaved);
  g_busy.store(false);
}

// frames/, audio.wav and input.txt of a report (problem, crash or hang report); returns the number of files written
// and adds their size to `bytes`.
int write_buffer_files(const fs::path& dir, const Job& job, uint64_t& bytes) {
  int files = 0;
  auto count = [&files, &bytes](const fs::path& p) {
    std::error_code ec;
    files++;
    bytes += fs::file_size(p, ec);
  };
  std::error_code ec;
  fs::create_directories(dir / "frames", ec);
  std::vector<uint8_t> rgba;
  for (const Picture& pic : job.pictures) {
    rgba.resize(static_cast<size_t>(pic.w) * pic.h * 4);
    for (size_t i = 0, n = static_cast<size_t>(pic.w) * pic.h; i < n; i++) {
      rgba[4 * i] = pic.rgb[3 * i];
      rgba[4 * i + 1] = pic.rgb[3 * i + 1];
      rgba[4 * i + 2] = pic.rgb[3 * i + 2];
      rgba[4 * i + 3] = 255;
    }
    char name[48];
    std::snprintf(name, sizeof name, "frame_%07ld.png", pic.frame);
    const fs::path p = dir / "frames" / name;
    if (render::write_png(storage::to_utf8(p), rgba.data(), pic.w, pic.h)) count(p);
  }
  const std::vector<uint8_t> wav = wav_bytes(job.audio.data(), job.audio_frames, 2, port::audio::kOutRate);
  if (write_file(dir / "audio.wav", wav.data(), wav.size())) count(dir / "audio.wav");
  if (write_text(dir / "input.txt", job.input)) count(dir / "input.txt");
  return files;
}

// The 0.4.0 graphics options the renderer runs that are not at their defaults (render.h), e.g. "area scaling,
// sharpening 60 %, brightness +10, texture filter nearest, texture sharpness +4, anisotropic 16x, shadows 4x, console
// colours"; "" with the defaults.
std::string picture_options_text() {
  std::string t;
  auto add = [&t](const std::string& x) { t += (t.empty() ? "" : ", ") + x; };
  const render::Presentation p = render::presentation();
  if (p.filter == render::ScaleFilter::Area) add("area scaling");
  if (p.sharpen_pct != 0) add("sharpening " + std::to_string(p.sharpen_pct) + " %");
  if (p.brightness != 0) add(std::string("brightness ") + (p.brightness > 0 ? "+" : "") + std::to_string(p.brightness));
  const render::TextureOptions o = render::texture_options();
  if (o.filter != render::TexFilter::Game)
    add(std::string("texture filter ") + (o.filter == render::TexFilter::Nearest ? "nearest" : "bilinear"));
  if (o.sharpness_q != 0)
    add(std::string("texture sharpness ") + (o.sharpness_q > 0 ? "+" : "") + std::to_string(o.sharpness_q));
  if (o.aniso != 0)
    add("anisotropic " + std::to_string(o.aniso) + "x (" + std::to_string(render::anisotropy_in_use()) + "x in use)");
  if (render::shadow_quality() > 1) add("shadows " + std::to_string(render::shadow_quality()) + "x");
  if (render::console_colour() != 0) add("console colours");
  return t;
}

// The state summary of state.txt: the game (scene, race, players, the last scene changes), the renderer, the audio
// and the controllers' last input.
std::string state_body(float aspect) {
  std::string s;
  char line[512];
  std::vector<char> summary(16384);
  diag_game_summary(summary.data(), summary.size());
  s += summary.data();
  const render::Stats& st = render::stats();
  s += "\ngraphics API: " + diag::graphics_api_text();
  std::snprintf(line, sizeof line,
                "\nrenderer: internal scale %.2f, display aspect %.3f, %llu display copies, %llu draws, %llu texture "
                "uploads, %llu EFB copies, %llu unknown display list commands\n",
                render::internal_scale_x100() / 100.0, aspect, (unsigned long long)st.frames,
                (unsigned long long)st.draws, (unsigned long long)st.texture_uploads, (unsigned long long)st.efb_copies,
                (unsigned long long)st.unknown_dl_commands);
  s += line;
  // the 0.4.0 graphics options that are not at their defaults, also those of the window only, which the screenshots
  // (the display copies) do not show
  if (const std::string o = picture_options_text(); !o.empty()) s.insert(s.size() - 1, ", options: " + o);
  s += ui::fps_counter_report_line() + "\n";  // its last numbers (or "off": ui/fps_counter.h)
  const port::audio::OutputInfo ai = port::audio::output_info();
  std::snprintf(line, sizeof line,
                "audio: %s, %d Hz, %d channels, latency %.0f ms, %llu underruns, %llu dropped blocks\n",
                ai.sound_card    ? (ai.device[0] ? ai.device : "sound card")
                : ai.null_device ? "null device"
                                 : "no device",
                ai.device_rate, ai.device_channels, ai.latency_ms, (unsigned long long)ai.underruns,
                (unsigned long long)ai.dropped);
  s += line;
  // where the sound card's stream plays: the system's default, the chosen device, or the default instead of it
  if (ai.sound_card) s.insert(s.size() - 1, "; output device: " + port::audio::output_route_text());
  s += "controllers (at the last read):";
  for (int port = 0; port < PAD_MAX_CONTROLLERS; port++) {
    PADStatus raw{};
    const bool on = port::pad::last_input(port, &raw);
    PadInput in;
    in.buttons = raw.button;
    in.stick_x = raw.stickX, in.stick_y = raw.stickY, in.cstick_x = raw.substickX, in.cstick_y = raw.substickY;
    in.trigger_l = raw.triggerLeft, in.trigger_r = raw.triggerRight;
    const std::string words = script_words(0, in);
    std::snprintf(line, sizeof line, " %d: %s;", port + 1,
                  !on             ? "none"
                  : words.empty() ? "connected, nothing pressed"
                                  : words.c_str());
    s += line;
  }
  s += "\n";
  // how the gamepads are read, and whether they stand still now (pad/host_gamepads.h "the controls stood still")
  s += port::pad::host::report_line() + "\n";
  s += stall::recent_text();  // the last stalls the stall catcher looked at (stall.h)
  return s;
}

// The buffers' copies for a report: the small pictures (oldest first), the sound (with `audio_lock` held; none
// without), the input script of the window ending at `frame` - 1.
void copy_buffers(Job& job, long frame, const std::unique_lock<std::mutex>& audio_lock) {
  for (size_t i = 0; i < g_pictures.size(); i++) {
    const Picture& p = g_pictures[(g_picture_next + i) % g_pictures.size()];
    if (p.frame >= 0) job.pictures.push_back(p);
  }
  const size_t cap = g_audio.size() / 2;
  if (audio_lock.owns_lock() && cap > 0) {
    job.audio.resize(g_audio_filled * 2);
    const size_t first = (g_audio_pos + cap - g_audio_filled) % cap;
    for (size_t i = 0; i < g_audio_filled; i++) {
      const size_t k = (first + i) % cap;
      job.audio[2 * i] = g_audio[2 * k];
      job.audio[2 * i + 1] = g_audio[2 * k + 1];
    }
    job.audio_frames = g_audio_filled;
  }
  job.input = g_input.script(frame - 1, static_cast<long>(port::vi::boot_logo_hold()));  // (input_script.h)
}

void make(long frame, float aspect, const char* how) {
  if (g_busy.load()) {
    std::printf("report: %s ignored: the previous problem report is still being written\n", how);
    return;
  }
  // the game waits here while the screen is read and the buffers are copied: not a stall to examine (stall.h)
  const fzgx::stall::Block blocked(fzgx::stall::kProblemReport);
  g_making.store(true);
  struct Done {
    ~Done() { g_making.store(false); }
  } done;
  if (g_worker.joinable()) g_worker.join();
  std::error_code ec;
  const fs::path reports = storage::from_utf8(g_save_dir) / "reports";
  fs::create_directories(reports, ec);
  std::vector<std::string> names;
  for (const fs::directory_entry& de : fs::directory_iterator(reports, ec)) {
    if (de.is_directory(ec)) names.push_back(storage::to_utf8(de.path().filename()));
  }
  for (const std::string& old : oldest_beyond(names, "report-", kKeepReports)) {
    fs::remove_all(reports / storage::from_utf8(old), ec);
  }
  std::string when;
  Job job;
  job.start = std::chrono::steady_clock::now();
  job.name = "report-" + local_stamp(&when);
  job.dir = (reports / job.name).make_preferred();
  for (int n = 2; fs::exists(job.dir, ec) && n < 100; n++) job.dir = reports / (job.name + "-" + std::to_string(n));
  job.name = storage::to_utf8(job.dir.filename());
  fs::create_directories(job.dir, ec);
  if (ec) {
    std::fprintf(stderr, "report: cannot create %s: %s\n", storage::to_utf8(job.dir).c_str(), ec.message().c_str());
    return;
  }
  job.how = how;
  job.frame = frame;
  std::printf("report: problem report asked for (%s) at frame %ld; scene %s; writing %s\n", how, frame,
              diag_game_scene(), storage::to_utf8(job.dir).c_str());
  // the picture on the screen now, as the window shows it
  if (render::read_last_frame_rgba(job.shot, job.shot_w, job.shot_h)) {
    fit_to_aspect(job.shot, job.shot_w, job.shot_h, aspect, render::internal_scale_x100(),
                  render::internal_scale_y_x100());
  } else {
    job.shot.clear();
  }
  {
    std::unique_lock<std::mutex> audio_lock(g_audio_mu);
    copy_buffers(job, frame, audio_lock);
  }
  // the state summary
  std::string& s = job.state;
  char line[512];
  std::snprintf(line, sizeof line,
                "Project Zero %s\nproblem report %s: asked for with %s at %s, presented frame %ld (%.1f s of "
                "60 Hz frames into the session)\nsession log: %s%s\n\n",
                fzgx_version, job.name.c_str(), how, when.c_str(), frame, frame / 60.0, log_path().c_str(),
                g_log_note.c_str());
  s += line;
  s += state_body(aspect);
  s += "\nfiles: screenshot.png (the picture on the screen), frames/ (the last 30 s, 2 per second), audio.wav (the "
       "last 30 s of sound), input.txt (the input of the last 2 minutes as an input script), session.log (the log "
       "so far), settings/ (the settings files), save/ (the memory card folders and backups)\n";
  const int copied = copy_saves(job.dir);
  if (copied == 0) s += "(no settings files or memory card folders found)\n";
  g_busy.store(true);
  set_note("saving a problem report...", 30, kColorSaving);
  g_worker = std::thread(write_job, std::move(job));
}

}  // namespace

void set_enabled(bool on) { g_enabled = on; }

void set_input_minutes(int minutes) {
  if (minutes <= 0) return;
  g_input.set_window(std::min(minutes, 60) * 3600L);  // presented frames at 60 a second
}

void init(const std::string& save_dir, const std::string& log_dir_note) {
  g_save_dir = save_dir;
  g_log_note = log_dir_note;
  if (!g_enabled) return;  // (no sound buffer: audio() keeps nothing)
  std::lock_guard<std::mutex> lk(g_audio_mu);
  g_audio.assign(static_cast<size_t>(kAudioSeconds) * port::audio::kOutRate * 2, 0);
}

void frame(long frame, float aspect) {
  g_last_aspect.store(aspect);
  if (!g_enabled) return;
  // a small picture finished by the GPU (asked for kThumbEvery frames earlier)
  static std::vector<uint8_t> rgba;
  int w = 0, h = 0;
  if (render::take_thumbnail(rgba, w, h) && g_thumb_frame >= 0) {
    Picture& p = g_pictures[g_picture_next];
    g_picture_next = (g_picture_next + 1) % g_pictures.size();
    p.frame = g_thumb_frame;
    p.w = w;
    p.h = h;
    p.rgb.resize(static_cast<size_t>(w) * h * 3);
    for (size_t i = 0, n = static_cast<size_t>(w) * h; i < n; i++) {
      p.rgb[3 * i] = rgba[4 * i];
      p.rgb[3 * i + 1] = rgba[4 * i + 1];
      p.rgb[3 * i + 2] = rgba[4 * i + 2];
    }
  }
  if (frame % kThumbEvery == 0) {
    const int thumb_w = aspect > 1.5f ? static_cast<int>(std::lround(kThumbHeight * aspect)) : kThumbHeight * 4 / 3;
    render::request_thumbnail(thumb_w, kThumbHeight);
    g_thumb_frame = frame + 1;  // served by the next present
  }
  for (int port = 0; port < PAD_MAX_CONTROLLERS; port++) {
    PADStatus raw{};
    PadInput in;
    if (port::pad::last_input(port, &raw)) {
      in.buttons = raw.button;
      in.stick_x = raw.stickX, in.stick_y = raw.stickY, in.cstick_x = raw.substickX, in.cstick_y = raw.substickY;
      in.trigger_l = raw.triggerLeft, in.trigger_r = raw.triggerRight;  // the analog travel (0.8.0: "trig L R")
    }
    // what the game read since the last present was set by an input script at the previous one: recorded at that
    // frame, the script plays it again at the same moment
    g_input.record(frame - 1, port, in);
  }
  if (const char* how = g_request.exchange(nullptr)) make(frame, aspect, how);
}

void audio(const int16_t* stereo, size_t frames) {
  std::lock_guard<std::mutex> lk(g_audio_mu);
  const size_t cap = g_audio.size() / 2;
  if (cap == 0) return;
  for (size_t i = 0; i < frames; i++) {
    g_audio[2 * g_audio_pos] = stereo[2 * i];
    g_audio[2 * g_audio_pos + 1] = stereo[2 * i + 1];
    g_audio_pos = (g_audio_pos + 1) % cap;
  }
  g_audio_filled = std::min(cap, g_audio_filled + frames);
}

void request(const char* how) {
  if (!g_enabled) {
    std::printf("report: problem report asked for (%s), but problem reports are off: start the game with "
                "--problem-reports to make them\n", how);
    return;
  }
  g_request.store(how);
}

bool busy() { return g_busy.load() || g_making.load(); }

std::string title_note() {
  std::lock_guard<std::mutex> lk(g_note_mu);
  if (g_note.empty() || std::chrono::steady_clock::now() > g_note_until) return {};
  return g_note;
}

uint32_t indicator() {
  std::lock_guard<std::mutex> lk(g_note_mu);
  if (g_note.empty() || std::chrono::steady_clock::now() > g_note_until) return 0;
  return g_note_color;
}

void finish() {
  if (g_worker.joinable()) g_worker.join();
}

std::string state_text() { return state_body(g_last_aspect.load()); }

int write_buffers(const std::string& dir_utf8, long frame) {
  if (!g_enabled) return 0;  // (nothing was kept: the report has no frames/, audio.wav or input.txt)
  Job job;
  // the sound: the audio thread holds the lock only for a moment; one that stopped while holding it leaves no sound
  std::unique_lock<std::mutex> audio_lock(g_audio_mu, std::defer_lock);
  for (int i = 0; i < 100 && !audio_lock.try_lock(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(5));
  copy_buffers(job, frame + 1, audio_lock);
  if (audio_lock.owns_lock()) audio_lock.unlock();
  uint64_t bytes = 0;
  return write_buffer_files(storage::from_utf8(dir_utf8), job, bytes);
}

}  // namespace fzgx::app::diag::report
