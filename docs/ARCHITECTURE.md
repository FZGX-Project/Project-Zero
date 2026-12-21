# Architecture

How the native port is put together. Read [PLAN.md](PLAN.md) first for the goals and decisions. What the game's
own code in `src/game` does, subsystem by subsystem, and which document covers each of its files:
[game/README.md](game/README.md).

## What makes it different

- **The game's own logic, as source code.** All 4,813 game functions are decompiled: the engine (502), the main
  program (3,230) and the menu modules (1,081). Each one carries a marker with its address in the original program
  (`/* @orig <module> 0x<address> */`), so it can be checked against the original. The roughly 370 library functions
  the game calls (Nintendo's SDK, CRI's middleware, the C library) are replaced by native code.
- **Not an emulator.** An emulator imitates the GameCube's processor and chips and runs the original machine code on
  them. Project Zero has no CPU interpreter, no recompiler and no emulated hardware: the decompiled game is compiled
  for the PC and calls a native platform layer directly.
- **The console's floating-point math.** The port follows the GameCube processor's arithmetic: a fused multiply-add
  wherever the original has one (2,274 of 2,274; this is why the program needs a processor with FMA3), the processor's
  own estimate tables for reciprocals and reciprocal square roots, and its non-IEEE mode, in which a result too small
  for a normal float becomes zero ([FLOATS.md](FLOATS.md), "Floating point" below).
- **Checked against the original.** The repository holds digests of the original game's state in the race frames of
  34 race scenarios (a time attack race, every other course of the game with the computer drivers of every class, and
  story chapters 2 to 9; on seven courses and in some story missions without the random seeds that the backgrounds'
  particles draw), recorded from the
  original game's code with a development tool that is not published. Tests play these races natively and check each
  of those frames against them ([TESTING.md](TESTING.md#the-digest-tests)); what still differs, and why, is in
  [PROBLEMS.md](PROBLEMS.md).
- **PC extras around the game.** Higher resolutions, ultrawide races and unlocked frame rates are added around the
  game. The game itself still steps 60 times a second, so races, times, records, ghosts and replays stay exactly the
  same. Tests compare the game state with and without these extras.
- **Deterministic and tested.** In test mode the program runs on a virtual clock ("Time" below): two runs with the same
  scripted input write byte-identical saves, pictures and sound. More than 500 automated tests (and a sweep tier of 49
  more) check the program; most of them play the game from scripted controller input (about 140 play sessions: every
  mode, the menus, unlocks, cheat codes, story mode, the endings, problem and crash reports). [TESTING.md](TESTING.md)
- **Your disc, your data.** "Pictures, models, sounds, music, movies, courses and the game's long texts (pilot
  biographies, story and interview texts) are read from your own disc. The program itself contains the game's menu
  texts and number tables, as decompiled code." ("Data" below.) A pre-commit guard
  (`scripts/check-no-game-data.sh`, through `.githooks`) refuses game files in the repository.

## How it works

```mermaid
flowchart LR
    disc["Your disc image<br/>.iso / .gcm / .ciso"] -->|"first start:<br/>checked and extracted"| data["data folder<br/>about 1.4 GB"]
    subgraph exe["ProjectZero.exe"]
        game["Game code, C11<br/>decompiled from the disc"]
        port["Platform layer, C++20<br/>OS, disc, controllers,<br/>memory cards, sound, movies"]
        gx["GX renderer, C++20"]
        game --> port
        game --> gx
        gx --> vk["Vulkan 1.3"]
        gx --> gl["OpenGL 4.1"]
    end
    data --> port
    port --> sdl["SDL3: window,<br/>input, sound"]
```

- **The extractor** (`tools/extract`) reads the disc image, checks that it is F-Zero GX USA revision 0, and writes the
  game's files into the data folder. The main program, which the disc keeps encrypted and compressed, is recovered on
  the way.
- **The game code** (`src/game`, C11) is the decompiled game: one `.c` file per original source file, named as in the
  game's own debug strings where it has them. It calls the console's library APIs as the original did; deliberate
  changes (for example for wider screens and in-between pictures) are marked in the code.
- **The platform layer** (`src/port`, C++20) implements those APIs natively: the operating system (threads, time,
  events), the disc, video timing, controllers, memory cards, the sound DSP and its effects, CRI's ADX / AHX audio and
  Sofdec movies. The game runs one context at a time, like on the console, which keeps it deterministic.
- **The renderer** (`src/render`, C++20) takes the GX graphics API calls and draws them with Vulkan or OpenGL at the
  internal resolution the player chooses, with its own shaders for the console's texture and color stages.

## Repository layout

| Path | Contents |
|---|---|
| `src/game/` | the decompiled game code (C11), one `.c` file per original source file: `dol/` (the engine, main.dol), `main/` (the main program, main.rel) and one folder per menu module |
| `src/port/` | native implementations of the library APIs the game calls: `os`, `dvd`, `vi`, `pad`, `card`, `audio`, `cri` (ADX / AHX, Sofdec movies), `jpeg`, `mtx` |
| `src/render/` | the GX API on Vulkan and OpenGL: `gx/` (state, textures, in-between pictures), `vulkan/`, `gl/`, `shaders/` |
| `src/app/` | the program: entry point, settings, launcher and in-game menu (`ui/`), first-start extraction, the long texts read from the disc, frame pacing, diagnostics |
| `include/` | the library API headers the game uses: `dolphin/` (GameCube SDK), `cri/`, `jpeg/`; `fused_apple.h`, fma / fmaf for macOS (docs/FLOATS.md) |
| `tools/extract/` | the disc reader and extractor (built into the program, also the `fzgx-extract` tool) |
| `tools/decomp/` | the decompilation pipeline: analysis and first-draft scripts, name lists, progress tracking, the clean-code checks ([DECOMP.md](DECOMP.md)) |
| `tools/render/`, `tools/perf/` | picture comparison and the Vulkan no-regression check; long-play and profile reports |
| `tools/package/` | `make_play_folder.sh` (the play folder and the release zip), `check_play_folder.py` (checks a folder against the licence table) and `HOW_TO_PLAY.txt` |
| `tools/ci/` | the automatic build on GitHub Actions: fetching the tools, the build and the ci tests, the check of what a run keeps ([BUILDING.md](BUILDING.md#the-automatic-build-github-actions)) |
| `tools/scenario/`, `tools/test/` | input scripts made by a tool (the endings sweep, a drive recorded in a problem report played again); the state log tool (`state_log.py`: the game state frame by frame, the structure layout check), the documentation, public-text and problems-list checks, contact sheets of frame dumps |
| `tools/audit/` | sorts the checking build's reports into one line per site ([OUT_OF_BOUNDS.md](OUT_OF_BOUNDS.md)) |
| `tools/*.py` | source checks the tests run: the game code's C library calls, the menu modules' sections, the port's open TODO markers |
| `tests/` | unit tests, data converter tests, the scripted play sessions (`scenarios/`) and the original's state digests (`parity/`) |
| `docs/` | the documentation |
| `third_party/` | bundled libraries, each with its license ([third_party/README.md](../third_party/README.md)) |
| `scripts/`, `.githooks/` | the pre-commit guard that refuses game data |
| `.github/` | GitHub's own files: the workflow of the automatic build, the problem-report form for Issues and its settings |

## Layers

```
src/app        the program: entry point, settings, the launcher and the in-game menu, first-run disc extraction,
               window, frame pacing, diagnostics (session logs, problem and crash reports); starts the game thread
src/game       decompiled game code (C11). Calls only the SDK-style APIs below + the C library (but main.dol's
               own math, rand and qsort: dol/msl_math.h, dol/msl_stdlib.h, docs/CODING.md).
include/dolphin, include/cri   API contracts the game uses (our own declarations)
src/port       native implementation of those APIs: os, dvd, vi, pad, card, audio (ax/axfx/ai/ar/arq),
               cri (adx/ahx/sofdec), jpeg (main.dol's JPEG decoder library), mtx
src/render     GX API -> renderer: state tracking, vertex assembly, display lists, textures,
               EFB copies; backends: Vulkan 1.3 (the default) and OpenGL 4.1 core (docs/RENDERER.md)
tools/extract  disc reader + extractor, linked into the app for the first-run setup
```

Library targets: `fzgx_port` (C++20), `fzgx_render` (C++20), `fzgx_game` (C11), executable target `fzgx` (the file
`ProjectZero.exe`: on Windows a window program, so no text window opens with it; `src/app/console.h`, the first step
of `main`, gives its standard output and error a place - the pipe or file of a tool or test, a console with
`--console`, else NUL - and the session log, once it is open, keeps every line (not those of `--help`, a wrong
option or `--restore-saves`, which end before it), docs/DIAGNOSTICS.md "Session log"). Third-party code:
SDL3 (window, input, audio), volk + VMA (Vulkan), Dear ImGui (the launcher and the in-game menu), pl_mpeg (MPEG-1
video of the Sofdec movies), FXAA 3.11 and SMAA (post-process smoothing) and the GameCube CPU's estimate tables from
Dolphin (`third_party/gekko_estimates`): all GPL-2.0 compatible, permissively licensed except the estimate tables
(GPL-2.0-or-later) (`third_party/README.md`, docs/CREDITS.md).

## Execution model: one game context at a time

The GameCube runs the game on one CPU core. Interrupt handlers and OS threads interleave with the
main thread, but never run in parallel with it, and the game relies on that (critical sections are
"disable interrupts"). The port keeps this property instead of making the game thread-safe:

- **Baton.** A global lock (`port::Baton`) is held by whichever game context runs: the main thread,
  a game-created `OSThread`, or a callback. Exactly one context executes game code at any time.
- **Safe points.** Asynchronous events (DVD read finished, memory-card operation finished, retrace,
  alarms, audio frame due) are queued by host threads and **dispatched at safe points on the
  running game context**, exactly as if the interrupt had arrived at that moment:
  `OSRestoreInterrupts(TRUE)`, `OSEnableInterrupts`, every blocking SDK call (`VIWaitForRetrace`,
  synchronous DVD/CARD calls, thread sleep/join) and status polls (`DVDGetCommandBlockStatus`,
  `CARDGetResultCode`, `ARGetDMAStatus`, ...). Inside `OSDisableInterrupts` nothing is dispatched.
- **Threads.** A game thread (`OSCreateThread` + `OSResumeThread`) runs on a host thread of the scheduler: one whose
  earlier game thread has ended and that waits for the next, or a new one. It runs game code only while it holds the
  baton, and every game thread starts with a new host thread's floating-point state and then the console's float mode
  ("Floating point" below). Host threads are used again because some graphics drivers keep memory for every host
  thread that ever ran in the process (docs/PROBLEMS.md P-921).
  Switching happens at blocking calls, like the console's priority scheduler with no time slicing.
- Busy-wait loops in game code that poll a variable set by a callback without calling any SDK
  function must get an explicit `OSYieldPoint()` (port extension) when decompiled. Such places are
  marked `/* port: safe point */`.

This is deterministic for a given input stream, which also makes replays and tests reproducible.

## Time

`OSGetTime`/`OSGetTick` count in console timer ticks (40.5 MHz) derived from the host's monotonic
clock, so game constants stay valid. Like the console's time base they count from 2000-01-01 00:00
local time (start: the host's local time), so `OSTicksToCalendarTime` is the console's pure
conversion and works on stored times too (memory-card time stamps). Frame pacing: `VIWaitForRetrace`
waits for the next retrace of a host timer at the console's 59.94 Hz (`src/port/vi/vi.cpp`; the pictures are shown
by the frame pacer, docs/FRAMERATE.md). A headless/test mode uses virtual time: when no game context can run, the
clock jumps to the next deadline (the next retrace, 1/59.94 s later), each clock read by the game adds 1 us, and
the clock starts at a fixed date (2003-08-25 12:00, `port.h`
`kVirtualStartDate`); new memory cards get fixed serial numbers. Two runs of a scenario are
byte-identical (saves, ghosts, frames, audio; ctest `scenario_title_to_race_same`).

## Video

`VIConfigure`/`VISetNextFrameBuffer`/`VIFlush`/`VIWaitForRetrace` drive presentation: the GX
renderer draws into an offscreen "EFB" render target at the configured internal resolution
(native 640x480 times a user scale factor, or any resolution); `GXCopyDisp` marks the frame ready,
the next retrace presents it to the window (letterboxed, 4:3 or the user's aspect setting).
`GXCopyTex` copies an EFB rectangle into a texture the game can sample (render-to-texture effects);
the game's destination memory is only an identity handle for that texture.

## Audio

The AX API (voices, mixing parameters, aux effects) is implemented natively. The mixer runs
**pull-based on the game side**: at safe points the port computes how many 5 ms AX frames are due
(48 kHz output clock), and for each one runs the game's AX user callback (`AXRegisterCallback`, the
sound driver) and mixes all voices into a ring buffer. The SDL audio callback only copies PCM from the
ring buffer (`[audio] latency_ms`, 50 ms by default, absorbs frame hitches). ARAM is a 16 MB host buffer; ARQ/AR DMA are
`memcpy` with completion callbacks delivered at safe points. Sample formats: DSP-ADPCM, PCM8/16.
CRI ADX/AHX streams (music, voices) are decoded natively and fed into the mixer as stream voices.

## Data

All game data comes from the folder the extractor wrote from the user's disc
(`sys/main.dol`, `sys/main.rel`, `files/...`). `DVDOpen` maps disc paths to that folder.
main.dol objects read at start (the start-up logo and the sound driver's synthesized waves, found by their console
address through the DOL header and checked by SHA-1; a black logo and silent waves without them):
`src/app/dol_assets.cpp`.
The long texts of three menu modules (the pilots' biographies with the machines' engine and maker lines, the story
chapters' texts, the interview's reporter lines and headlines) are read at start too, not compiled in (except the
champion headline of the interview's ticker, one short line per language, and main.rel's own copies of the chapter
titles, which stay in the program as short menu texts): one window of the .data section of `files/fze.profile.rel`, `fze.story.rel` and
`fze.interview.rel` each, found through the REL section table (`tools/extract/rel.h`, `text_windows.h`), checked by
SHA-1 and copied into the game's buffers (`src/app/disc_texts.cpp`, `src/game/dol/disc_texts.h`). A data folder whose
files are missing or whose windows have other bytes is not ready (`data_folder_is_valid`): the program extracts the
disc again, as at the first start (the saves are in their own folder and are not touched). If they still cannot be
read the program stops with a message; the game never runs with empty texts.
Program data the game had compiled in (tables, strings, constants) is decompiled into typed C
initializers next to the code that uses it, except the long texts above; asset files are never committed.

## Memory and pointers

Native 64-bit pointers everywhere. Structures that the game reads from disc files (models, textures,
courses, ...) are parsed by format-specific loaders into native structures (with endian
conversion); game code never casts raw file bytes to structures that contain pointers. The arena
(`OSGetArenaLo/Hi`) is a large host allocation so the game's own heap code keeps working.
GameCube-only tricks are rewritten as plain C: the locked-cache scratch area becomes a static
buffer, the page-table mapping of machine data at 0x23800000 becomes a normal pointer, the sqrt
routine that tested FPSCR flags becomes `sqrtf`, paired-single code becomes scalar or SIMD C.

## Menu modules

main.rel loads the menu modules (`fze.title.rel`, `fze.sel.rel`, ...) from the disc each time their mode starts, so
a module always begins with the initial values of its .data and a zeroed .bss. Natively the modules are linked into
the executable (`src/game/dol/modules.c`, `modules_find`), and the same fresh start is given to them generically, with
no clearing code in the game sources:

- The build force-includes `src/game/dol/module_sections.h` (`-include`, `-DFZGX_MODULE=<name>`;
  `fzgx_module_sources` in `src/game/CMakeLists.txt`) into every C file of `src/game/<module>/`. Its
  `#pragma clang section data=... bss=...` puts every non-const object with static storage of the file (globals,
  file statics, function-local statics) into the module's own sections. const data stays read-only.
- PE/COFF: grouped sections `.data$fzm_<module>_m` / `.bss$fzm_<module>_m`; the linker merges `.data$*` into `.data`
  sorted by the text after `$`, so marker variables in `..._a` and `..._z` sections (`modules.c`) bracket each module.
  ELF: sections `fzm_<module>_data` / `fzm_<module>_bss` (C identifiers), bounds `__start_<section>` /
  `__stop_<section>` from the linker (declared weak). Mach-O: `__DATA,fzmd_<module>` / `__DATA,fzmb_<module>` (at
  most 16 characters), bounds `section$start$__DATA$<section>` / `section$end$...`. The ELF variant is checked at
  link level (ld.lld), the Mach-O one only compiles so far.
- A constructor in `modules.c` copies every module's .data once at program start; `modules_fresh_data`, called by the
  module loader (`rel_load`) right before the module's `_prolog`, copies it back and zeroes the module's .bss.
  main.dol and main.rel (`src/game/dol`, `src/game/main`) are loaded once on the console and keep their statics.
- Checks: `tests/game/test_module_data.c` (a module's statics changed, then restored on the next load),
  ctest `game_module_sections` (`tools/check_module_sections.py`: no other data in the module sections, no module
  static outside them, ranges disjoint), `scenario_options_twice_same` (OPTIONS entered a second time renders exactly
  like a first visit at the same frame). Needs clang (`#pragma clang section`); other compilers build without
  `FZGX_MODULE_SECTIONS` (modules then keep their statics between loads); `-DFZGX_MODULE_FRESH_DATA=OFF` turns the
  mechanism off for comparisons.

## Floating point

The game code computes floats exactly as the console does (docs/FLOATS.md): it is compiled with
`-ffp-contract=off` (the compiler never fuses) and writes every fused multiply-add of the original's assembly with
game.h's `ppc_fmadds` & co.; the console's reciprocal / square-root estimates come from Dolphin's measured tables
(`third_party/gekko_estimates`). On x86-64 the game code is compiled with FMA3 (`-mfma`;
`fzgx_game_floats` in src/game/CMakeLists.txt) so that a fused operation is one instruction; the program checks the
processor before any game code runs and refuses one without FMA3 with a message (src/app/cpu_check.cpp, compiled
without those flags; FMA3: Intel Core from Haswell (2013) on, AMD from Piledriver (2012) on; some low-cost Pentium,
Celeron and Atom models lack it). ARM64 has fused multiply-add in its base instruction set.

The console runs the game in its non-IEEE float mode (FPSCR[NI], set by OSInit; every thread keeps it): a result that
would be a denormal is a zero of its sign. The port does the same from the game's OSInit on (src/port/os/os.cpp:
x86-64 MXCSR.FTZ, results only, no "denormals are zero") on the main thread and on every game thread
(`run_as_context`); MXCSR belongs to a thread, so a host thread that runs game code must be started through the
scheduler (docs/CODING.md). The main thread's host work (window, renderer recording, menus) computes with it too.
ARM64 (not built yet): FPCR.FZ also zeroes denormal operands, which the console does not (FEAT_AFP's FPCR.AH / FIZ
separate the two): to be decided when it is built; os.cpp stops the build on another processor until then.
