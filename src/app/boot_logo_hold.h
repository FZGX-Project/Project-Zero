// How long the start-up logo (the Nintendo / SEGA screen) stays: the retraces VIHoldBootLogo (dolphin/vi.h) presents
// it again after the game's own logo frames, and why (main.cpp asks once before game_main and writes the answer to the
// session log; ctest app_dol_assets checks the rule, app_boot_logo_hold the pictures).
#pragma once

namespace fzgx::app {

// The retraces the logo is held in a player's real-time run, so that it stays as long as on the console. Measured in
// virtual time (0.5.0), from the first picture of the logo to the first different one (main.rel's cross-fade into the
// AV logo): the port without a hold 9 retraces (6 pictures: retraces 2-6 and 10; main.rel starts in between), the
// original game's code (measured with a development tool that is not published) 49 retraces (its logo from input
// poll 19, the cross-fade from poll 68: the busy loops and the loader's disc reads, decryption and linking).
// 49 - 9 = 40: the logo stays about 0.8 s.
constexpr long kBootLogoHoldRetraces = 40;

// What decides the hold of a run (main.cpp fills it from the command line, the input script and the launcher).
struct BootLogoRun {
  bool headless = false;
  bool input_script = false;  // --input FILE
  long frames = 0;            // --frames N (0: no limit)
  bool virtual_time = false;
  bool launcher_test = false;  // the launcher's test mode
  long option = -1;            // --boot-logo-hold N (-1: not given)
  long script = -1;            // the input script's "!boot-logo-hold=N" (-1: none; input_script.h)
};

struct BootLogoHold {
  long retraces;
  const char* why;  // the reason, for the session log line
};

// The hold of `run`: --boot-logo-hold N wins; then the input script's "!boot-logo-hold=N" (a problem report's input.txt
// carries the hold of its session, so that the script played again meets the game at the same frames); then
// kBootLogoHoldRetraces in a player's real-time run (a window, no input script, no --frames, no virtual time, not the
// launcher's test mode); else 0: headless, scripted and deterministic runs and the launcher's test mode keep the
// game's timeline (no recorded drive, test picture or parity run moves).
constexpr BootLogoHold boot_logo_hold_for(const BootLogoRun& run) {
  if (run.option >= 0) return {run.option, "--boot-logo-hold"};
  if (run.script >= 0) return {run.script, "the input script's !boot-logo-hold"};
  if (run.headless) return {0, "a headless run"};
  if (run.input_script) return {0, "a run with an input script"};
  if (run.frames != 0) return {0, "a run with --frames"};
  if (run.virtual_time) return {0, "a run in virtual time"};
  if (run.launcher_test) return {0, "the launcher's test mode"};
  return {kBootLogoHoldRetraces, "a player's real-time run, as long as on the console"};
}

}  // namespace fzgx::app
