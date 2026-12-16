// The diagnostics' helpers (src/app/diag_util.h) and the session log (src/app/session_log.h): names, rotation, line
// prefixes, input history to input script, WAV header, picture widening, the lines of settings changed in the in-game
// menu and the header's window state, the stretches in which the game ran slower than the console (FrameRateWatch: the
// rule, what is left out, the limit of one line per 5 s), and a session log written for real in a scratch folder
// (capture of stdout / stderr, frame numbers, keeping the last 20 sessions).
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "diag_util.h"
#include "dolphin/pad.h"
#include "session_log.h"

// version.h symbols (the program gets them from the generated version.c)
extern "C" const char fzgx_version[] = "test";
extern "C" const char fzgx_version_commit[] = "test";
extern "C" const char fzgx_version_commit_date[] = "";
extern "C" const char fzgx_version_build_date[] = "";

static int failures = 0;
#define CHECK(cond)                                                                 \
  do {                                                                              \
    if (!(cond)) {                                                                  \
      std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
      failures++;                                                                   \
    }                                                                               \
  } while (0)

namespace fs = std::filesystem;
using namespace fzgx::app::diag;

static void test_names() {
  CHECK(stamp(2026, 10, 27, 1, 2, 3) == "20261027-010203");
  std::vector<std::string> names = {"ProjectZero-20261027-010000.log", "other.txt", "ProjectZero-20261025-230000.log",
                                    "ProjectZero-20261026-120000.log"};
  CHECK(oldest_beyond(names, "ProjectZero-", 4).empty());  // 3 + the new one
  const std::vector<std::string> del = oldest_beyond(names, "ProjectZero-", 2);
  CHECK(del.size() == 2 && del[0] == "ProjectZero-20261025-230000.log" && del[1] == "ProjectZero-20261026-120000.log");
  CHECK(oldest_beyond(names, "ProjectZero-", 1).size() == 3);
  // the logs of the versions before 0.1.9 (fzgx-<stamp>.log) go first, whatever their stamps say
  names.push_back("fzgx-20261028-000000.log");
  names.push_back("fzgx-20261020-000000.log");
  const std::vector<std::string> prefixes = {"fzgx-", "ProjectZero-"};
  CHECK(oldest_beyond(names, prefixes, 6).empty());  // 5 + the new one
  const std::vector<std::string> del2 = oldest_beyond(names, prefixes, 3);
  CHECK(del2.size() == 3 && del2[0] == "fzgx-20261020-000000.log" && del2[1] == "fzgx-20261028-000000.log" &&
        del2[2] == "ProjectZero-20261025-230000.log");
  CHECK(oldest_beyond(names, prefixes, 1).size() == 5);
  CHECK(line_prefix(1, 2, 3, 4, -1, false) == "01:02:03.004       - | ");
  CHECK(line_prefix(23, 59, 59, 999, 1234567, true) == "23:59:59.999 1234567 ! ");
}

static void test_script() {
  PadInput in;
  CHECK(script_words(0, in).empty());
  CHECK(script_words(1, in) == "P2:stick 0 0");
  in.buttons = PAD_BUTTON_A | PAD_TRIGGER_R | PAD_BUTTON_START;
  in.stick_x = 40;
  in.stick_y = -5;
  in.trigger_r = 255;  // a key or a trigger pressed to its end: the R bit with 255, as a script's "R" gives
  CHECK(script_words(0, in) == "A R START stick 40 -5");
  // the analog triggers' travel (0.8.0): a word "trig L R" where it is not what the buttons give
  in.trigger_r = 248;  // past the click: the R bit, but not 255
  CHECK(script_words(0, in) == "A R START stick 40 -5 trig 0 248");
  in.buttons = PAD_BUTTON_A;
  in.trigger_r = 120;  // half-pressed: no bit
  CHECK(script_words(0, in) == "A stick 40 -5 trig 0 120");
  in.buttons = 0;
  in.stick_x = in.stick_y = 0;
  in.trigger_l = 30;
  in.trigger_r = 0;
  CHECK(script_words(1, in) == "P2:trig 30 0");
  in.trigger_l = 0;
  in.cstick_y = 90;
  CHECK(script_words(3, in) == "P4:cstick 0 90");

  InputHistory h(100);
  PadInput a;
  a.buttons = PAD_BUTTON_A;
  for (long f = 1; f <= 300; f++) {
    h.record(f, 0, f >= 10 && f < 250 ? a : PadInput{});  // A from 10 to 249
    PadInput b;
    if (f >= 260) b.buttons = PAD_BUTTON_B;
    h.record(f, 1, b);
  }
  CHECK(h.changes() == 2);  // the press at 10 left the window; the release at 250 and P2's B at 260 are in it
  const std::string s = h.script(300);
  CHECK(s.find("\n250\n") != std::string::npos);
  CHECK(s.find("\n260 P2:B\n") != std::string::npos);
  CHECK(s.find("\n201 A\n") != std::string::npos);  // the state at the window's start (A was held)
  {
    // --input-history-minutes: a longer window keeps the press at frame 10 too
    InputHistory longer(100);
    longer.set_window(1000);
    for (long f = 1; f <= 300; f++) longer.record(f, 0, f >= 10 && f < 250 ? a : PadInput{});
    CHECK(longer.changes() == 2);  // the press at 10 and the release at 250
    CHECK(longer.script(300).find("\n10 A\n") != std::string::npos);
  }
  {
    // an analog trigger pressed through its travel (0.8.0): every value a change, the header names the word
    InputHistory trig(100);
    for (long f = 1; f <= 10; f++) {
      PadInput t;
      t.trigger_l = static_cast<uint8_t>(f <= 5 ? f * 50 : 0);  // 50, 100, 150, 200, 250 (past the click), released
      if (t.trigger_l >= 242) t.buttons = PAD_TRIGGER_L;
      trig.record(f, 0, t);
    }
    CHECK(trig.changes() == 6);
    const std::string ts = trig.script(10);
    CHECK(ts.find("\"trig L R\"") != std::string::npos);
    CHECK(ts.find("\n1 trig 50 0\n") != std::string::npos && ts.find("\n4 trig 200 0\n") != std::string::npos);
    CHECK(ts.find("\n5 L trig 250 0\n") != std::string::npos && ts.find("\n6\n") != std::string::npos);
  }
  std::istringstream lines(s);
  std::string line;
  long last = -1;
  bool ascending = true;
  while (std::getline(lines, line)) {
    if (line.empty() || line[0] == '#') continue;
    const long f = std::atol(line.c_str());
    ascending = ascending && f >= last;
    last = f;
  }
  CHECK(ascending);
  CHECK(s.find("!boot-logo-hold") == std::string::npos);  // no hold given: no line

  // the session's start-up logo hold (0.5.0): its held retraces are presented frames, so the script carries it and
  // its first line sets it (input_script.h "!boot-logo-hold=N"), before the window's lines
  const std::string held = h.script(300, 40);
  std::istringstream held_lines(held);
  std::string first_line;
  while (std::getline(held_lines, first_line) && (first_line.empty() || first_line[0] == '#')) {
  }
  CHECK(first_line == "0 !boot-logo-hold=40");
  CHECK(held.find("\n201 A\n") != std::string::npos && held.find("\n260 P2:B\n") != std::string::npos);
  CHECK(h.script(300, 0).find("\n0 !boot-logo-hold=0\n") != std::string::npos);
}

static void test_wav_and_widen() {
  const int16_t samples[4] = {1, -1, 0x1234, -0x1234};
  const std::vector<uint8_t> w = wav_bytes(samples, 2, 2, 48000);
  CHECK(w.size() == 44 + 8);
  CHECK(std::memcmp(w.data(), "RIFF", 4) == 0 && std::memcmp(w.data() + 8, "WAVEfmt ", 8) == 0);
  CHECK(w[24] == 0x80 && w[25] == 0xBB);  // 48000
  CHECK(w[40] == 8 && w[44] == 1 && w[46] == 0xFF && w[47] == 0xFF);

  std::vector<uint8_t> rgba(4 * 3 * 2);
  for (size_t i = 0; i < rgba.size(); i++) rgba[i] = static_cast<uint8_t>(i * 10);
  int width = 3;
  widen_to_aspect(rgba, width, 2, 4.0f / 3.0f);  // 4:3 stays
  CHECK(width == 3 && rgba.size() == 24);
  widen_to_aspect(rgba, width, 2, 16.0f / 9.0f);
  CHECK(width == 4 && rgba.size() == 4u * 4 * 2);
  CHECK(rgba[0] == 0 && rgba[12] == 80);  // the first and last pixel of row 0 are the edge pixels (0 and 80)

  // a display copy with 3 EFB columns per native column shown at 16:9: 6 pixels -> 6 * (16/9) / (4/3) / 3 = 2.67 -> 3
  std::vector<uint8_t> wide(4 * 6, 0);
  for (int x = 0; x < 6; x++) wide[x * 4] = static_cast<uint8_t>(x < 2 ? 30 : (x < 4 ? 60 : 90));
  width = 6;
  fit_to_aspect(wide, width, 1, 16.0f / 9.0f, 3, 1);
  CHECK(width == 3 && wide.size() == 12u);
  CHECK(wide[0] == 30 && wide[4] == 60 && wide[8] == 90);  // each output pixel averages its two source pixels
  width = 6;
  wide.assign(4 * 6, 7);
  fit_to_aspect(wide, width, 1, 4.0f, 3, 1);  // 6 * 3 / 3 = 6: unchanged
  CHECK(width == 6 && wide.size() == 24u);

  // --dump-screen (letterbox_to_screen): a 4:3 picture of 4 x 2 pixels on a 21:9 screen: 4 * (21/9) / (4/3) = 7 wide,
  // the picture in columns 1..4 (the extra column of the odd difference goes right), black opaque bars
  std::vector<uint8_t> pic(4 * 4 * 2, 200);
  width = 4;
  int height = 2;
  letterbox_to_screen(pic, width, height, 4.0f / 3.0f, 21.0f / 9.0f);
  CHECK(width == 7 && height == 2 && pic.size() == 4u * 7 * 2);
  CHECK(pic[0] == 0 && pic[3] == 255 && pic[4] == 200 && pic[4 * 4] == 200 && pic[4 * 5] == 0 && pic[4 * 6] == 0);
  CHECK(pic[4 * 7] == 0 && pic[4 * 8] == 200);  // row 1 the same
  // a 32:9 picture of 8 x 2 on a 16:9 screen: as wide, twice as tall, bars above and below
  pic.assign(4 * 8 * 2, 100);
  width = 8;
  height = 2;
  letterbox_to_screen(pic, width, height, 32.0f / 9.0f, 16.0f / 9.0f);
  CHECK(width == 8 && height == 4 && pic[0] == 0 && pic[4 * 8] == 100 && pic[4 * 8 * 2] == 100 && pic[4 * 8 * 3] == 0);
  // the same shape: unchanged
  letterbox_to_screen(pic, width, height, 2.0f, 2.0f);
  CHECK(width == 8 && height == 4);
}

// The session log's "setting changed" lines (ini_changes) and the header's window state.
static void test_setting_changes() {
  const std::string before =
      "; comment = not a setting\n[general]\nversion = 7\n\n[game]\nwhen_not_in_front = keep_running\n"
      "[graphics]\ninternal_scale = 0\nfps_counter_corner = top-right\nedge_smoothing = off\n";
  // nothing changed (comments and spacing do not count)
  CHECK(ini_changes("settings.ini", before, before, 16).empty());
  CHECK(ini_changes("settings.ini", before,
                    "[general]\nversion = 7\n[game]\n  when_not_in_front=keep_running  \n"
                    "[GRAPHICS]\ninternal_scale = 0\nfps_counter_corner = top-right\n"
                    "edge_smoothing = off\n",
                    16)
            .empty());
  // the menu's change of one setting
  std::string after = before;
  after.replace(after.find("keep_running"), 12, "pause");
  std::vector<std::string> lines = ini_changes("settings.ini", before, after, 16);
  CHECK(lines.size() == 1 && lines[0] == "settings.ini [game] when_not_in_front: keep_running -> pause");
  // two changes, in the file's order; a key only the new text has and one only the old text has; empty values
  after =
      "[general]\nversion = 7\n[game]\nwhen_not_in_front = keep_running\n[graphics]\ninternal_scale = 3\n"
      "fps_counter_corner = top-right\nedge_smoothing = ssaa4\ndevice =\n[audio]\ndevice = Speakers (2- USB)\n";
  lines = ini_changes("settings.ini", before + "[audio]\ndevice =\nvolume = 80\n", after, 16);
  CHECK(lines.size() == 4);
  CHECK(lines.size() == 4 && lines[0] == "settings.ini [graphics] internal_scale: 0 -> 3" &&
        lines[1] == "settings.ini [graphics] edge_smoothing: off -> ssaa4" &&
        lines[2] == "settings.ini [audio] device: \"\" -> Speakers (2- USB)" &&
        lines[3] == "settings.ini [audio] volume: 80 -> \"\"");
  // a file without sections (memcard.ini); a key given twice counts with its last value
  lines = ini_changes("memcard.ini", "slot_a = card_a\nslot_b = card_b\n",
                      "slot_a = card_a\nslot_b = none\nslot_a = card_c\n", 16);
  CHECK(lines.size() == 2 && lines[0] == "memcard.ini slot_a: card_a -> card_c" &&
        lines[1] == "memcard.ini slot_b: card_b -> none");
  // the same key in two sections (input.ini's ports)
  lines = ini_changes("input.ini", "[port1]\na.key = X\n[port2]\na.key = X\n",
                      "[port1]\na.key = J\n[port2]\na.key = X\n", 16);
  CHECK(lines.size() == 1 && lines[0] == "input.ini [port1] a.key: X -> J");
  // at most max_lines lines, then one line for the rest
  std::string many_before, many_after;
  for (int i = 0; i < 20; i++) {
    many_before += "k" + std::to_string(i) + " = 0\n";
    many_after += "k" + std::to_string(i) + " = 1\n";
  }
  lines = ini_changes("input.ini", "[port1]\n" + many_before, "[port1]\n" + many_after, 16);
  CHECK(lines.size() == 17 && lines[0] == "input.ini [port1] k0: 0 -> 1" &&
        lines[15] == "input.ini [port1] k15: 0 -> 1" && lines[16] == "input.ini: 4 more settings changed (not listed)");
  lines = ini_changes("input.ini", "[port1]\n" + many_before, "[port1]\n" + many_after, 20);
  CHECK(lines.size() == 20 && lines[19] == "input.ini [port1] k19: 0 -> 1");

  CHECK(std::strcmp(window_state(false, false), "windowed") == 0);
  CHECK(std::strcmp(window_state(false, true), "maximized") == 0);
  CHECK(std::strcmp(window_state(true, false), "fullscreen") == 0);
  CHECK(std::strcmp(window_state(true, true), "fullscreen") == 0);
}

// FrameRateWatch, fed with made-up game frames: `step_ns` apart, `idle_ms` of each idle (waiting for the display).
struct RateFeed {
  FrameRateWatch watch{FrameRateRules{57.0, 0.5, 1.0, 2.0, 150.0, 5.0}};
  FrameRateWatch::Sample s;
  std::vector<FrameRateWatch::Stretch> lines;
  uint64_t scene = 1;
  void next(int64_t step_ns, double idle_ms, int64_t wait_ns = 0, bool minimized = false) {
    s.frame++;
    s.now_ns += step_ns;
    s.idle_ns += static_cast<uint64_t>(idle_ms * 1e6);
    s.wait_ns += wait_ns;
    s.minimized = minimized;
    s.scene = scene;
    s.counters[0] += 2000000;  // 2 ms a frame
    FrameRateWatch::Stretch st;
    if (watch.frame(s, &st)) lines.push_back(st);
  }
  void run(double seconds, int64_t step_ns, double idle_ms) {
    for (int64_t t = 0; t < static_cast<int64_t>(seconds * 1e9); t += step_ns) next(step_ns, idle_ms);
  }
  void finish() {
    FrameRateWatch::Stretch st;
    if (watch.finish(s.now_ns, &st)) lines.push_back(st);
  }
};
constexpr int64_t kAt60 = 16683333;  // a game frame at 59.94 a second (ns)
constexpr int64_t kAt30 = 33366667;
constexpr int64_t kAt40 = 25000000;

// The session log's "frame rate:" stretches (FrameRateWatch).
static void test_frame_rate() {
  {  // the console's speed: no line
    RateFeed f;
    f.run(10, kAt60, 10);
    f.finish();
    CHECK(f.lines.empty());
  }
  {  // 5 s at 30 game frames a second while the game works (idle 3 ms of 33): one line, when the stretch ends
    RateFeed f;
    f.run(3, kAt60, 10);
    f.scene = 2;  // (a scene change inside the stretch does not end it)
    f.run(2.5, kAt30, 3);
    f.scene = 3;
    f.run(2.5, kAt30, 3);
    CHECK(f.lines.empty());  // (still running)
    f.run(3, kAt60, 10);
    CHECK(f.lines.size() == 1);
    if (f.lines.size() == 1) {
      const FrameRateWatch::Stretch& l = f.lines[0];
      CHECK(l.fps() > 29.5 && l.fps() < 36);
      CHECK(l.ns >= 4500000000LL && l.ns <= 6100000000LL);
      CHECK(l.first_frame >= 150 && l.first_frame <= 181);
      CHECK(l.last_frame >= 320 && l.last_frame <= 360);
      CHECK(l.longest_ns == kAt30);
      CHECK(l.first_scene <= 2 && l.last_scene == 3);
      CHECK(l.more == 0);
      CHECK(l.counters[0] == 2000000ull * static_cast<uint64_t>(l.frames));
      CHECK(l.idle_ns < static_cast<uint64_t>(l.ns) / 5);
    }
    f.finish();
    CHECK(f.lines.size() == 1);
  }
  {  // the game's own slow scenes: 40 game frames a second, idle 20 ms of 25 (it waits for the display): no line
    RateFeed f;
    f.run(6, kAt40, 20);
    f.finish();
    CHECK(f.lines.empty());
  }
  {  // a stretch under 2 s: no line (a 200 ms gap first, so that the buckets start with the slow part)
    RateFeed f;
    f.run(2, kAt60, 10);
    f.next(200000000, 0);
    f.run(1.0, kAt30, 3);
    f.run(3, kAt60, 10);
    f.finish();
    CHECK(f.lines.empty());
  }
  {  // a deliberate wait, a minimized window, a time over 150 ms: left out, each ends the stretch (1.5 s + 1.5 s)
    for (int kind = 0; kind < 4; kind++) {
      RateFeed f;
      f.run(2, kAt60, 10);
      f.next(200000000, 0);
      f.run(1.5, kAt30, 3);
      if (kind == 1) f.next(kAt30, 0, 2000000000LL);  // the in-game menu was open 2 s in this frame's time
      if (kind == 2) f.next(kAt30, 3, 0, true);       // minimized
      if (kind == 3) f.next(160000000, 3);            // a freeze of 160 ms
      f.run(1.5, kAt30, 3);
      f.next(200000000, 0);  // (the end of the slow part: no bucket of mixed speeds)
      f.run(3, kAt60, 10);
      f.finish();
      CHECK(f.lines.size() == (kind == 0 ? 1u : 0u));  // (kind 0: nothing between: one stretch of 3 s)
    }
  }
  {  // at most one line per 5 s: the second stretch's line waits; a third one meanwhile is counted into it
    RateFeed f;
    f.run(2, kAt60, 10);
    f.next(200000000, 0);
    f.run(3, kAt30, 3);  // stretch 1
    f.run(1, kAt60, 10);
    CHECK(f.lines.size() == 1);
    f.next(200000000, 0);
    f.run(2, kAt40, 3);  // stretch 2 (40 a second), ended 2.4 s after the first line
    f.next(200000000, 0);
    f.run(2, kAt30, 3);  // stretch 3, ended 4.6 s after it
    f.next(200000000, 0);
    CHECK(f.lines.size() == 1);
    f.run(3, kAt60, 10);  // the 5 s are over: the latest stretch's line, the other one counted
    CHECK(f.lines.size() == 2);
    if (f.lines.size() == 2) {
      CHECK(f.lines[1].fps() > 29.5 && f.lines[1].fps() < 30.5);
      CHECK(f.lines[1].more == 1 && f.lines[1].more_slowest_fps > 39.5 && f.lines[1].more_slowest_fps < 40.5);
    }
    f.finish();
    CHECK(f.lines.size() == 2);
  }
  {  // the end of the program: a stretch still running gets its line, also within 5 s of the last one
    RateFeed f;
    f.run(2, kAt60, 10);
    f.next(200000000, 0);
    f.run(3, kAt30, 3);
    f.next(200000000, 0);
    CHECK(f.lines.size() == 1);
    f.run(2.5, kAt30, 3);
    CHECK(f.lines.size() == 1);
    f.finish();
    CHECK(f.lines.size() == 2 && f.lines.back().more == 0);
  }
}

static std::string read_file(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  std::ostringstream s;
  s << in.rdbuf();
  return s.str();
}

static void test_session_log() {
  const fs::path dir = fs::temp_directory_path() / "fzgx_test_diag";
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(dir / "logs");
  for (int i = 0; i < 10; i++) {  // older sessions of the versions before 0.1.9: they go first
    char name[64];
    std::snprintf(name, sizeof name, "fzgx-20200101-0000%02d.log", i);
    std::ofstream(dir / "logs" / name) << "old\n";
  }
  for (int i = 0; i < 15; i++) {  // older sessions: with the 10 above all but the newest 19 go
    char name[64];
    std::snprintf(name, sizeof name, "ProjectZero-20200102-0000%02d.log", i);
    std::ofstream(dir / "logs" / name) << "old\n";
  }
  CHECK(log_open(dir.string()));
  std::printf("hello from stdout\n");
  std::fprintf(stderr, "oops on stderr\n");
  std::printf("a line in ");
  std::printf("two writes\n");
  log_set_frame(7);
  std::printf("after frame 7\n");
  log_sync();
  const std::string path = log_path();
  const std::string text = read_file(path);
  CHECK(text.find("session log, started") != std::string::npos);
  CHECK(text.find("       - | hello from stdout") != std::string::npos);
  CHECK(text.find("       - ! oops on stderr") != std::string::npos);
  CHECK(text.find("| a line in two writes") != std::string::npos);
  CHECK(text.find("      7 | after frame 7") != std::string::npos);
  size_t logs = 0, old_name = 0, new_name = 0;
  for (const auto& de : fs::directory_iterator(dir / "logs")) {
    logs++;
    const std::string name = de.path().filename().string();
    old_name += name.rfind("fzgx-", 0) == 0;
    new_name += name.rfind("ProjectZero-", 0) == 0;
  }
  CHECK(logs == static_cast<size_t>(kKeepLogs));
  CHECK(old_name == 4 && new_name == 16);  // the 6 oldest fzgx-*.log gone; 15 + the new ProjectZero-*.log
  CHECK(fs::path(path).filename().string().rfind("ProjectZero-", 0) == 0);
  const fs::path copy = dir / "copy.log";
  CHECK(log_copy(copy.string()) && read_file(copy).find("after frame 7") != std::string::npos);
  log_close();
  std::printf("after the log was closed\n");  // the console again
  std::fflush(stdout);
  CHECK(read_file(path).find("after the log was closed") == std::string::npos);
  fs::remove_all(dir, ec);
}

int main() {
  test_names();
  test_script();
  test_wav_and_widen();
  test_setting_changes();
  test_frame_rate();
  test_session_log();
  if (failures)
    std::fprintf(stderr, "%d check(s) failed\n", failures);
  else
    std::printf("diag: all checks passed\n");
  return failures ? 1 : 0;
}
