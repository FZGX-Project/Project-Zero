# gekko_estimates

`gekko_estimates.h`: the results of the GameCube CPU's floating-point estimate instructions (`frsqrte` / `ps_rsqrte`,
`fres` / `ps_res`) and the 25-bit rounding of the frC operand of its single-precision multiplies, so that the game code
computes what the console computes, to the last bit (docs/FLOATS.md).

- **Source:** the [Dolphin emulator](https://dolphin-emu.org) - the base/decrement tables `frsqrte_expected` and
  `fres_expected` and the functions `ApproximateReciprocalSquareRoot` and `ApproximateReciprocal` of
  `Source/Core/Common/FloatUtils.cpp`, and `Force25Bit` of `Source/Core/Core/PowerPC/Interpreter/Interpreter_FPUtils.h`
  (Dolphin's measurements of the hardware). Translated from C++ to C; the tables and the arithmetic are unchanged.
- **Copyright:** 2018 Dolphin Emulator Project.
- **License:** GPL-2.0-or-later (`SPDX-License-Identifier: GPL-2.0-or-later`), distributed here under the GPL-2.0 of
  this repository (the license text is the repository's `LICENSE`).
- **Approval:** this is the project's one exception to "Dolphin is a reading reference only".

The game code uses it through `src/game/game.h` (`ppc_frsqrte`, `ppc_fres`, `ppc_fmuls_d`); the test
`tests/game/test_gekko_float.c` checks it.
