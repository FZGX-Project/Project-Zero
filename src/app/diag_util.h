// Pure helpers of the diagnostics (session log, problem reports; docs/DIAGNOSTICS.md), kept apart so that the unit
// tests (tests/app/test_diag.cpp) can check them without the program around them.
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace fzgx::app::diag {

// "YYYYMMDD-HHMMSS": the time stamp in the names of session logs and problem reports (sorts by time).
std::string stamp(int year, int month, int day, int hour, int minute, int second);

// The entries of a folder whose names start with `prefix` (session logs "ProjectZero-<stamp>.log", problem reports
// "report-<stamp>"): the oldest ones (by name, i.e. by their time stamp) to delete so that `keep` remain once one more
// is added. Names without the prefix are never chosen.
std::vector<std::string> oldest_beyond(std::vector<std::string> names, const std::string& prefix, size_t keep);
// The same over several prefixes, oldest kind first: every name with prefixes[i] counts as older than every name with
// prefixes[i + 1] (session logs: "fzgx-<stamp>.log" of the versions before 0.1.9, then "ProjectZero-<stamp>.log"), by
// name within one prefix.
std::vector<std::string> oldest_beyond(const std::vector<std::string>& names, const std::vector<std::string>& prefixes,
                                       size_t keep);

// The start of a session log line: "HH:MM:SS.mmm  frame | " for standard output and "HH:MM:SS.mmm  frame ! " for
// standard error (frame < 0, before the first presented frame: "-").
std::string line_prefix(int hour, int minute, int second, int msec, long frame, bool error_stream);

// The settings that differ between two texts of one settings file (settings.ini, input.ini, memcard.ini: "[section]"
// and "key = value" lines, read as the program reads them: storage::parse_ini), for the session log's "setting changed"
// lines: one entry per section and key whose value differs, in the order of `after_text`, then the keys only
// `before_text` has; "<file> [section] key: old -> new" ("<file> key: old -> new" outside any section). A missing key
// counts as an empty value, which shows as "". A key given twice counts with its last value. At most `max_lines`
// entries: when more keys differ, one last entry "<file>: N more settings changed (not listed)" instead of the rest.
std::vector<std::string> ini_changes(const std::string& file, const std::string& before_text,
                                     const std::string& after_text, size_t max_lines);

// The window's state in the session log's header: "fullscreen", "maximized" or "windowed" (a fullscreen window that
// SDL also reports as maximized is fullscreen).
const char* window_state(bool fullscreen, bool maximized);

// The session log's line for a stretch in which the game ran slower than the console ("frame rate: the game ran at 27.5
// game frames a second for 5.8 s ..."; diag.cpp feeds it once per game frame in real-time runs with a window). The time
// from one game frame to the next counts unless it held a deliberate wait (crash.h deliberate_wait_ns: the in-game
// menu, the window not in front with Pause, a message box), the window was minimized at either end, or it was longer
// than `gap_ms` (a loading pause or a freeze: the stall lines say those) - such a time is left out and ends the current
// stretch. The counted time is cut into buckets of at least `bucket_s`; a bucket is slow when
// it had fewer than `slow_fps` game frames a second while the game was working: idle (the scheduler's idle time, port.h
// idle_ns: waiting for the display) less than `idle_share_max` of it - the scenes the game itself paces below 60 wait
// most of the time and are not slow. A stretch is a run of slow buckets (a scene change does not end it); it ends with
// a bucket that is not slow, a left-out time, or finish(), and gets a line when it lasted `min_stretch_s` or more. At
// most one line per `line_gap_s`: a stretch that ends sooner is held and gets its line when that time is over (or at
// finish); when another one ends meanwhile, the latest gets the line and the others are counted into it (`more`).
struct FrameRateRules {
  double slow_fps = 0;        // a bucket below this many game frames a second ...
  double idle_share_max = 0;  // ... with the game idle less than this share of its time is slow
  double bucket_s = 0;        // the buckets' length (at least)
  double min_stretch_s = 0;   // a stretch this long or longer gets a line
  double gap_ms = 0;          // a time between two game frames longer than this is left out
  double line_gap_s = 0;      // at most one line per this many seconds
};
class FrameRateWatch {
 public:
  static constexpr int kCounters = 8;  // running totals the line averages per frame (diag.cpp: the renderer's stages)

  // One game frame: its number, when it came (a steady clock, ns), and the totals so far of the scheduler's idle time
  // and of the deliberate waits (ns), whether the window is minimized, the game's scene then and the counters' totals.
  struct Sample {
    long frame = 0;
    int64_t now_ns = 0;
    uint64_t idle_ns = 0;
    int64_t wait_ns = 0;
    bool minimized = false;
    uint64_t scene = 0;
    uint64_t counters[kCounters] = {};
  };
  // A stretch whose line is due.
  struct Stretch {
    long first_frame = 0, last_frame = 0;  // the frames of its first time's start and of its end
    long frames = 0;                       // game frames in it
    int64_t ns = 0;                        // its time
    uint64_t idle_ns = 0;                  // the scheduler's idle time in it
    int64_t longest_ns = 0;                // the longest time from one game frame to the next
    uint64_t first_scene = 0, last_scene = 0;
    uint64_t counters[kCounters] = {};  // the counters' growth over it
    int more = 0;                       // the stretches counted into this line (ended since the last line)
    double more_slowest_fps = 0;        // ... the slowest of them
    double fps() const { return ns > 0 ? static_cast<double>(frames) * 1e9 / static_cast<double>(ns) : 0; }
  };

  explicit FrameRateWatch(const FrameRateRules& rules) : rules_(rules) {}
  // Each game frame; returns a stretch when its line is due now.
  bool frame(const Sample& s, Stretch* out);
  // The end of the program: the current stretch ends; returns the line still due (also inside `line_gap_s`).
  bool finish(int64_t now_ns, Stretch* out);

 private:
  struct Bucket {
    long frames = 0;
    int64_t ns = 0;
    uint64_t idle_ns = 0;
    int64_t longest_ns = 0;
    Sample first, last;  // the samples at its start and its end
  };
  bool end_stretch(int64_t now_ns, Stretch* out);
  bool emit_held(int64_t now_ns, bool any_time, Stretch* out);

  FrameRateRules rules_;
  bool have_prev_ = false;
  Sample prev_;
  Bucket bucket_;
  bool in_stretch_ = false;
  Stretch stretch_;
  uint64_t stretch_start_[kCounters] = {};  // the counters at the current stretch's start
  bool held_ = false;                       // a stretch whose line waits for line_gap_s
  Stretch held_stretch_;
  bool lined_ = false;   // a line was given ...
  int64_t line_ns_ = 0;  // ... at this time
};

// One controller's input as an input script line can set it (src/app/input_script.h): the digital buttons
// (PAD_BUTTON_* / PAD_TRIGGER_* bits), the control stick and the C stick, and (0.8.0) the analog L and R triggers'
// travel 0..255 (PADStatus triggerLeft / triggerRight: a gamepad's analog trigger passes half-pressed values on its
// way, which the game's strafe reads; a key or a digital button gives 255 with the L / R bit).
struct PadInput {
  uint16_t buttons = 0;
  int8_t stick_x = 0, stick_y = 0, cstick_x = 0, cstick_y = 0;
  uint8_t trigger_l = 0, trigger_r = 0;
  bool operator==(const PadInput&) const = default;
};

// A picture as the screen shows it: in the game's 16:9 mode (display aspect above 4:3) the anamorphic display copy is
// widened by aspect / (4/3), as main.cpp does for frame dumps (RGBA8, linear filter in 16.16 fixed point).
void widen_to_aspect(std::vector<uint8_t>& rgba, int& width, int height, float aspect);
// The same for a display copy made with different horizontal and vertical EFB scales (render.h
// internal_scale_x100 / internal_scale_y_x100; docs/WIDESCREEN.md "Renderer"): its width becomes
// width * aspect / (4/3) * scale_y / scale_x (widened as above, narrowed by averaging, 16.16 fixed point: dumps stay
// byte-identical between runs). With scale_x == scale_y exactly widen_to_aspect.
void fit_to_aspect(std::vector<uint8_t>& rgba, int& width, int height, float aspect, int scale_x, int scale_y);
// A picture (as fit_to_aspect made it: the shape of `picture_aspect`) as a screen of `screen_aspect` shows it: put
// unscaled in the middle of a black canvas of the screen's shape in the same pixel units - bars left and right when the
// screen is wider than the picture, above and below when it is narrower - as the window's presentation fits each
// picture at its own aspect (frame dumps with --dump-screen, docs/WIDESCREEN.md: e.g. a 4:3 race on a 21:9 screen).
// Unchanged when both shapes agree.
void letterbox_to_screen(std::vector<uint8_t>& rgba, int& width, int& height, float picture_aspect,
                         float screen_aspect);

// A WAV file's bytes: 16-bit PCM, `channels` interleaved, at `rate`.
std::vector<uint8_t> wav_bytes(const int16_t* samples, size_t frames, int channels, int rate);

// The words of an input script line that set controller `port` (0-based) to `in`, without the frame number:
// "A R stick 30 -5", "P2:B cstick 0 90", "P3:stick 0 0" (released); "" for controller 1 released. The analog
// triggers get a word "trig L R" only where they are not what the L / R buttons give in a script (pressed: 255,
// else 0), e.g. "stick 10 0 trig 120 0" for R half-pressed (0.8.0).
std::string script_words(int port, const PadInput& in);

// The controllers' input of the last `window` frames, kept as changes (problem reports write it as an input script,
// so the situation can be played again approximately: tests/scenarios format, one line per change).
class InputHistory {
 public:
  static constexpr int kPorts = 4;
  explicit InputHistory(long window_frames) : window_(window_frames) {}
  // A longer (or shorter) window from now on (--input-history-minutes; set it before the first record).
  void set_window(long window_frames) { window_ = window_frames; }

  // Called every presented frame for every port with what the port delivered; stores changes only.
  void record(long frame, int port, const PadInput& in);
  // The input script of the window ending at `now`: a comment header, the line "0 !boot-logo-hold=N" with the
  // session's start-up logo hold `boot_logo_hold` (its held retraces are presented frames too, so a script played
  // again with the same hold meets the game at the same frames; none when it is negative), then the state of every
  // port that was not released at the window's start (at its first frame), then one line per change, frames as
  // recorded (the session's presented frames).
  std::string script(long now, long boot_logo_hold = -1) const;
  size_t changes() const { return changes_.size(); }

 private:
  struct Change {
    long frame;
    int port;
    PadInput in;
  };
  long window_;
  std::deque<Change> changes_;
  PadInput last_[kPorts] = {};  // the last recorded state of each port
  PadInput base_[kPorts] = {};  // each port's state before the oldest kept change
};

}  // namespace fzgx::app::diag
