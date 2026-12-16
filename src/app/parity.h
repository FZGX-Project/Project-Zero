// The state log (parity.cpp; docs/TESTING.md "The state log", tools/test/state_log.py).
#pragma once

#include <string>

namespace fzgx::app::parity {

// --state-log FILE (may be empty: no log) and --race-input FILE (may be empty): installs the PADRead hook that writes the
// state of every frame from race frame 0 on and feeds the race input. False (message on stderr) if a file fails.
bool open(const std::string& state_log, const std::string& race_input);
// --resync ORIGINAL.fzst with --resync-map MAP (development only: the original's state log): at every race frame the
// original's state of that frame replaces ours after ours was written, so the next frame shows one frame of our code
// run on the original's state. False (message on stderr) if a file fails.
bool open_resync(const std::string& oracle_log, const std::string& map);
// The presented frame (the frame numbers of --input scripts): written with every frame of the state log.
void presented(long frame);

}  // namespace fzgx::app::parity
