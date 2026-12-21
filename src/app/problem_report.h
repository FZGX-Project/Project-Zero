// Problem reports (diag.h, docs/DIAGNOSTICS.md): memory ring buffers of the last moments of the session and the
// writer of <save_dir>/reports/report-<YYYYMMDD-HHMMSS>/. Internal to src/app (diag.cpp drives it).
//
// Memory: pictures 60 x up to 384x216 RGB (about 15 MB), sound 30 s of 48 kHz stereo s16 (5.5 MB), input changes of
// the last 2 minutes (a few hundred KB at most): about 21 MB.
//
// Off unless the game is started with --problem-reports (1.0.1): then nothing is kept in memory (no pictures, sound or
// input), the problem report key and the input script's "!report" make no report (the session log says why), and the
// crash and hang reports have no frames/, audio.wav or input.txt.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace fzgx::app::diag::report {

constexpr int kThumbEvery = 30;    // presented frames between two small pictures (2 per second)
constexpr int kThumbs = 60;        // ... the last 30 seconds
constexpr int kThumbHeight = 216;  // their height; 288 wide at 4:3, 384 at 16:9
constexpr int kAudioSeconds = 30;
constexpr long kInputFrames = 7200;  // 2 minutes of input
constexpr int kKeepReports = 20;

// --input-history-minutes N: input.txt keeps the last N minutes (1..60) instead of 2, so a whole race recorded by a
// player can be played again (call it before the first frame; 0 keeps the default).
void set_input_minutes(int minutes);
// --problem-reports: the buffers and the problem reports on (call it before init; off by default).
void set_enabled(bool on);
void init(const std::string& save_dir, const std::string& log_dir_note);
void frame(long frame, float display_aspect);
void audio(const int16_t* stereo, size_t frames);
void request(const char* how);
// "" or a note for the window title ("saving a problem report...", "problem report saved: report-...").
std::string title_note();
// The colour of the square in the window's corner that goes with the note (render::set_indicator): amber while a
// report is written, green for a few seconds when it was saved; 0: none.
uint32_t indicator();
// Waits for a report being written (program end).
void finish();
// A report is being made or written (the stall catcher's lines say so: stall.h).
bool busy();

// Crash and hang reports (crash.h), from their writer thread while the game stands still:
// the state summary of state.txt (the game, the renderer, the audio, the controllers' last input) ...
std::string state_text();
// ... and frames/, audio.wav and input.txt of the buffers in `dir_utf8` (the input script up to `frame`; no GPU work:
// the picture on the screen is not read). Returns the number of files written.
int write_buffers(const std::string& dir_utf8, long frame);

}  // namespace fzgx::app::diag::report
