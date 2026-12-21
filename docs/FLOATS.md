# Floats: how the port computes as the console does

The race physics is chaotic. A difference of one unit in the last place of a float grows to millimetres within a
few hundred frames and to a different race within seconds (a machine scraping a wall), and some code turns it into a
large difference at once: `coli_car_kick_spin` (stcoli.c) takes "random" kicks from the bits of the position and
angular momentum floats, the contact forces subtract nearly equal positions, and the collision test of two machines
driving side by side at the touching distance flips. Two programs that round differently part within the first
seconds of every race, however good the decompilation is.

So the port follows the console's float behaviour exactly: the game state of every race frame is the original's, bit
for bit, and every remaining difference is a mistake. The digest tests check this (docs/TESTING.md "The digest
tests"). The sources of rounding differences and what the port does about each are below; the rules for new code are
in docs/CODING.md.

## Fused multiply-add

The console's compiler fuses `a * b + c` into one rounding (fmadds, fnmsubs, paired-single ps_madd ... ) in about 2150
places of the decompiled functions (each half of a paired-single instruction counted once). It does not fuse everywhere
it could (coli_car_sweep_spheres has none), so the compiler must never fuse by itself (game code: `-ffp-contract=off`;
clang's own contraction moved the machine's start position): the fused operations are written where the assembly has
them, with `ppc_fmadds`, `ppc_fnmsubs`, `ppc_len2`, `ppc_dot3` ... of game.h. On x86-64 the game code is compiled with
FMA3 (`-mfma`) so that each is one instruction (the host's `fmaf` is exact too, but a library call); the program refuses
a processor without FMA3 at startup with a message (src/app/cpu_check.cpp; ctest `app_cpu_check`).

On macOS every file is compiled with `-ffp-contract=off` (CMakeLists.txt), the port layer too: ARM64 always has fused
instructions, so clang may fuse there what the x86-64 programs round twice. Clang also compiles `-fmaf(a, c, b)` to one
`fnmadd`, which computes `(-(a * c)) - b`: +0 where the negated result is -0. Two zeros of the camera's view matrix had
the wrong sign because of it, in race frames 0 to 188 of Split Oval (ctest `parity_state_log`). `include/fused_apple.h`
keeps the negation apart; `game_gekko_float` checks the signs.

The fused operations of the C were counted against the assembly with a development tool that is not published: it
counts a paired-single fused instruction as two (its two halves), `ps_sum0/1` not at all (additions), a static helper
without an @orig marker where it is called (code the original inlined), and it splits the assembly's functions at
every @orig marker of the C (hand-written code that several entries share: a subroutine called with bl, a tail the
others branch into, mathutil.c 0x8006D088 / 0x8006D2F0 / 0x8006E0F0 / 0x8006E5C8). Every decompiled function has as
many fused operations as its assembly: 2274 of 2274. A comment that starts with `fusecheck:` in the game code is a
note for that count (for example "fusecheck: unrolled 24": a loop the assembly unrolls).

## The estimates and the square root

main.dol's `mathutil_sqrt` / `mathutil_rsqrt` take the hardware estimate (frsqrte) and two single-precision Newton
steps: over every float, 24 % of the reciprocal square roots and 36 % of the square roots differ from the correctly
rounded `1 / sqrtf` / `sqrtf` by a unit. The estimate is the console's: `ppc_frsqrte` / `ppc_fres` of game.h, from the
Dolphin emulator's measured tables (`third_party/gekko_estimates`, GPL-2.0-or-later, docs/CREDITS.md; test
`game_gekko_float`). Every use in the game: mathutil.c's reciprocal square root (the subroutine 0x8006D088 and the copy
inside mathutil_vec_normalize_len), MSL's inline double `sqrt` in main.dol's sound code (`ppc_msl_sqrt`: frsqrte and
four double Newton steps; sasnd_voice.c / sasnd_se.c pan levels) and the SDK's `PSMTXQuat` (fres and one Newton step,
src/port/mtx/mtx.c, used by util.c's mtx_slerp_rotation: collision and cameras). No game code uses ps_rsqrte /
ps_res; the remaining frsqrte users are library code the port replaces (CRI ADX) and MSL's acos and pow (msl_math.c:
their inline sqrt is `ppc_msl_sqrt`).

## Gekko details

A single-precision multiply rounds its frC operand to 25 significant bits: that only changes something when frC is a
double that is not a float, which compiled code never passes (it rounds with frsp first); in this game only the
frsqrte estimate in the reciprocal square root's first Newton multiply. There `ppc_fmuls_d` does it (and fres results
are floats): it changes the result of `mathutil_rsqrt` for 1.56 % of all arguments (an exhaustive comparison).
Without it the race of the time attack test parts from the original's at race frame 184 of Split Oval
(`mathutil_vec_dot_normalized` gives -0.99999994 instead of the console's -1.0, the wall push of the standing machine
then differs by a unit). `stfs` of a double that is not a float truncates: never happens in the game code (the
hand-written code stores only single results).

## The non-IEEE mode (FPSCR[NI])

OSInit (main.dol 0x8000A3B0) calls PPCSetFpNonIEEEMode (0x8000A0F4, `mtfsb1 29`), and every thread keeps it (a new
thread's context has no FPU state of its own: __OSLoadFPUContext 0x8000BBAC loads nothing for it, so it computes with
the FPSCR the FPU has; OSCreateThread writes NI into the context itself only when an FPE handler is installed,
0x80010928). With NI, a single- or double-precision result that would be a denormal is a zero of its sign (the Dolphin
emulator's hardware model, Interpreter_FPUtils.h `ForceSingle` / `ForceDouble`: every arithmetic, paired-single, `frsp`
and fused result; denormal operands are used as they are, no "denormals are zero"; its `psq_st` of a float zeroes a
denormal even without NI).

Since 0.8.1 the port does the same (P-300 in docs/PROBLEMS.md): from the game's OSInit on, MXCSR.FTZ on the main thread
and on every game thread (src/port/os/os.cpp; it is restored right after every present on a game thread and once a
frame by VIWaitForRetrace if host code changed it; ctest `float_mode`). Development switches (docs/SETTINGS.md):
`FZGX_IEEE_DENORMALS=1` keeps the IEEE floats of 0.8.0 (the session log says so), `FZGX_DENORMAL_OPERANDS_ZERO=1` also
zeroes denormal operands (MXCSR.DAZ: what ARM64's FPCR.FZ does).

On ARM64 (macOS on Apple Silicon) the mode is FPCR.FZ together with FPCR.AH (FEAT_AFP: the M4, the A18 and newer): with
AH, FZ zeroes results only, as MXCSR.FTZ does. A processor without AH (the M1, for example) zeroes
denormal operands too, as with `FZGX_DENORMAL_OPERANDS_ZERO=1` (below: the races stay the original's). The ctest
`float_mode` checks the mode's results on both processor families; its checks of MXCSR and the x87 unit are x86-64's.

Without the mode the state holds denormals in most frames of every race (`Car.local_push_x`, which decays by 0.8 per
frame, from race frame 594 of Split Oval, `bob_level`, `strafe_bank_sum`, `strafe_bank`, `boost_lift`, camera drops
...); with it they are zeros and nothing else of the compared state changes, and the race is the original's in every
frame. What is not modelled: Dolphin's interpreter zeroes a single result whose value before rounding lies just below
2^-126 even when it rounds up to 2^-126 (MXCSR.FTZ decides after the rounding: a band of a relative width of 2^-25;
Dolphin's JIT, whose x64FPURoundMode.cpp `SetSIMDMode` turns NI into MXCSR.FTZ alone, does as the port), and `psq_st`'s
zero for a denormal that was only loaded and stored (a copy; no denormal reaches the compared state).

With `FZGX_DENORMAL_OPERANDS_ZERO=1` (MXCSR.DAZ too) the races are still the original's in every frame (denormal
operands never reach the compared state). clang's `-fdenormal-fp-math=preserve-sign,ieee` (constant folding as the
mode computes) changes the code of five functions (msl_kernel_cos, bg_smoke_spawn, car_course_update, ghost_draw_race,
game_menu_widget_draw_question: an add of zero kept, a sign test kept, operands swapped), none of it a result, and no
constant the compiler folds is a denormal, so the build does not use it.

## The C library's double functions

The game calls main.dol's MSL (fdlibm) `acos`, `sin`, `cos`, `pow` and `log10` (and `log`, `sinf`, `cosf`, `powf`,
`tanf` through the SDK and the movie code): mathutil_quat_slerp (stcoli.c, motion blending, splines, util.c),
spline.c's quaternion log / exp / slerp, steer_force.c's force-feedback tables, enemy_ctrl.c's powers of ten, ghost.c's
powers of two, sel_static_disp.c, and the sound code (sasnd*.c: levels in decibels with `log10`, pitches with
`pow(2, cents)`). Measured with the host's functions (seven races of 10800 frames each): per race 21000-250000 `acos`
calls (0-5 results differing from MSL's in the last bit), 64000-750000 `sin` calls (51-342 differing), 300000-620000
`pow` (2-5 % differing) and 0.77-2.2 million `log10` (about 28 % differing); no differing result changed a float of
the compared state (the double results are rounded to float, which hides almost all of them), but they changed sound
levels and pitches and could change a race any time.

So they are decompiled from main.dol: `src/game/dol/msl_math.c` = __ieee754_acos / log / log10 / pow / rem_pio2,
__kernel_sin / cos / rem_pio2, sin, cos and the wrappers, with CodeWarrior's fused operations (127 of 127;
__kernel_rem_pio2's loops are unrolled in the assembly: "fusecheck: unrolled 24") and MSL's inline sqrt and errno /
NaN deviations; all game calls use them. Checked against main.dol's own code with a development tool that is not
published: identical results for 2.8 million arguments (special values, the game's ranges, every reduction branch,
random doubles); ctest `game_msl_math` checks recorded hashes of the original's results. Not decompiled: `tan` /
`__kernel_tan` / `tanf` (only the SDK's C_MTXPerspective and C_MTXLightPerspective use them: the port's src/port/mtx,
a projection matrix for the renderer) and the exact functions floor, ldexp, frexp, modf, copysign (the host's give the
same results for every argument).

## Timing measured by the game

car.c's `car_models_measure_lod` times the draw of every machine model slot with `OSGetTick` when a race loads;
`car_models_budget_lod` lowers the machines' model detail while the sum is above a budget, and effects
(effect_car_update, the boosters' flames) draw random numbers depending on that detail. The times come from each
program's clock and can never be the same on two machines; since 0.4.0 the port stores 0 for every slot by
construction (the same race on every PC; the clock is still read as in the original), and the state log holds the
detail levels as `car_lod` (docs/TESTING.md "The state log"). The development switch `--lod-costs measured` stores the
measured times as before.
