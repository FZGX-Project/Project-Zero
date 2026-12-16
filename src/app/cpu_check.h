// The processor check at startup (main.cpp, before any game code runs). The game code is compiled with fused
// multiply-add instructions (FMA3 on x86-64: src/game/CMakeLists.txt, docs/FLOATS.md), which a processor from
// before 2013 does not have: there the program says so and stops instead of crashing. This file is compiled without
// those instructions.
#pragma once

#include <string>

namespace fzgx::app {

// True when this processor can run the game code (x86-64: FMA3 and AVX, with the operating system saving the AVX
// registers; ARM64 and others: always). Otherwise `message` is the text for the player. The environment variable
// FZGX_FAKE_CPU_WITHOUT_FMA=1 (development, tests) makes it answer as on a processor without FMA3.
bool cpu_can_run_game(std::string& message);

}  // namespace fzgx::app
