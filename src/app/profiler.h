// Development sampling profiler (fzgx --profile FILE): a background thread interrupts the program's
// other threads about every `interval_us` microseconds and records their call stacks (return
// addresses). At exit the samples are written to FILE as text ("s THREAD FRAME addresses..."), with each
// address resolved to its module ("ProjectZero.exe+0x1234"); tools/perf/profile_report.py turns the file into a flat
// and an inclusive per-function profile (llvm-symbolizer). Windows only; elsewhere it reports that it is
// not available.
#pragma once

#include <string>

namespace fzgx::app {

bool profiler_start(const std::string& path, int interval_us);
// Stops sampling and writes the file (also done automatically at exit).
void profiler_stop();
// Number of the frame being produced (samples are tagged with it, so slow frames can be examined alone).
void profiler_set_frame(long frame);

}  // namespace fzgx::app
