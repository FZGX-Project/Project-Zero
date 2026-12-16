// The session log (docs/DIAGNOSTICS.md): every run writes <save_dir>/logs/ProjectZero-<YYYYMMDD-HHMMSS>.log, the
// last kKeepLogs sessions are kept (the "fzgx-<stamp>.log" files of the versions before 0.1.9 count among them, as the
// oldest). Everything the program writes to its standard output and standard error (the application, the platform
// layer, the renderer, the audio, the game's OSReport, the C runtime) goes on to the console as before and into the
// log, each line prefixed with the wall-clock time and the presented frame:
//   "14:02:31.517    8123 | text" (standard output), "14:02:31.517    8123 ! text" (standard error).
// The capture: both streams are redirected into pipes (unbuffered); what arrives is copied to the original streams
// and the file, which is flushed after each piece, by a thread every few milliseconds and by the presenter at every
// frame (log_set_frame), so a crash loses at most those milliseconds; log_sync() copies everything written so far
// at once (fatal errors, the end).
#pragma once

#include <string>

namespace fzgx::app::diag {

constexpr int kKeepLogs = 20;

// Starts the log in <save_dir>/logs (created) and the capture; false (the program runs on without a log) if the file
// cannot be written. Call once, early.
bool log_open(const std::string& save_dir);
// The presented frame the following lines belong to (the presenter sets it after each present; what was written
// before is copied out first, so it gets the frame it was written in).
void log_set_frame(long frame);
long log_frame();
// Everything written to stdout / stderr so far is in the file (flushed) and on the console. Safe to call from any
// thread, also on the way out of a fatal error (gives up after a short wait if the log is busy in this thread).
void log_sync();
// Ends the capture (stdout / stderr write to the console directly again) and closes the file; registered with
// atexit by log_open.
void log_close();
// The file (UTF-8 path; "" without a log).
std::string log_path();
// Copies the log written so far to `dest` (problem reports); false on failure.
bool log_copy(const std::string& dest);

}  // namespace fzgx::app::diag
