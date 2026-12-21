# Plan

Goal of **Project Zero**: a complete decompilation of F-Zero GX (USA, `GFZE01`) into clean C/C++ that compiles and runs
natively on Windows x64, Linux x86-64 and macOS (Apple Silicon) with Vulkan and OpenGL, with
every game feature reimplemented. Not an emulator: the shipped program contains no CPU interpreter/recompiler and no
emulated hardware. No game data is ever committed; the program extracts what it needs from the user's own disc image.

## Decisions

| topic | decision |
|---|---|
| repo | this repository (sources only, git). Bulky work data (the Ghidra project, traces, builds, dumps) stays outside it, never in git |
| matching vs functional | **functional** decompilation: behaves like the original, verified by tests; byte-matching with the original Metrowerks compiler is not a goal |
| languages | C11 for decompiled game code; C++20 for platform layer, renderer, tools |
| graphics | Vulkan + OpenGL 4.1 core (the fallback for older drivers); no MoltenVK requirement |
| platforms | **Windows x64, Linux x86-64** (since the Linux release of 1.0.0) **and macOS on Apple Silicon** (experimental, since the macOS release of 1.0.0: tests could only be made on a MacBook Neo, where performance is minimal; Vulkan through MoltenVK; no Intel Macs); OpenGL 4.1 core, macOS' newest, stays as the fallback for older drivers |
| assets/data | every asset file (models, textures, audio, movies, courses, fonts, sprite sheets, the game's data files) is extracted from the user's disc at first run. Small tables, strings and constants that are part of the program itself are written as C initializers in the decompiled source (standard decompilation-port practice) |
| own earlier work | API-level pieces of an earlier development tool of the project (not published; TEV shader logic, texture decoders, Vulkan backend, mixing math, input mapping) may be reused and reworked; nothing that emulates CPU or hardware registers |
| references | a development tool that runs the original game's code (not published) and Dolphin are development references only (behaviour comparison), never shipped or linked |
| scope | faithful port of the US version, all modes (Grand Prix, Story, Time Attack, Versus 2-4 players, Practice, Customize/garage, replays, ghosts, movies, saves as files). Extras (widescreen, high frame rate, .gci save import) after parity |
| license | GPL-2.0 (`LICENSE`); third-party code keeps its own permissive license |
| rayanht/fzgx (CC0 matching decomp, ~30%) | **reference only**: read for names and knowledge like Dolphin; all code in this repo is written here |

## What the disc contains (measured)

| part | functions | what it is | treatment |
|---|---|---|---|
| `sys/main.dol` | ~2200 | loader, Nintendo SDK (OS, DVD, GX, VI, PAD, AX/AI/AR/DSP, CARD, EXI, SI, MTX), MSL C library, MetroTRK, CRI ADX | replaced by `src/port` (native API implementations); game-specific DOL code (if any) decompiled |
| `main.rel` (stored encrypted + LZ-compressed as `files/enemy_line/line__.bin`) | ~3230 | the game: engine, physics, machines, AI, camera, courses, race logic, HUD, sound driver | **decompiled** |
| `fze.movie_module.rel` | ~790 | CRI Sofdec movie player | replaced (`src/port/cri/mwsfd.cpp`: pl_mpeg for MPEG-1, own ADX decoder) |
| other `fze.*.rel` (title, sel, story, customize, option, profile, replay, interview, pilotpoint, winning, car_colchg, movie, sample) | ~1100 | menus, story, garage, records, ... (`sample` = decrypt/link stub) | **decompiled** (sample replaced by the extractor) |
| assets (~1.4 GB) | - | tpl textures, gma models (with GX display lists), AV-LZ, arc, skl/mta skeletal anim, adx music, ahx voices, sfd movies, course/collision data, text | extracted from the disc, parsed by native loaders |

So **4813 game functions** are decompiled (all of them: docs/progress.csv); the rest (~3000) is library code
replaced by native implementations of the APIs the game calls.

## Architecture

```
user's disc ──> extractor (tools/extract, also runs inside the game on first start)
                 verify GFZE01 + hashes, decrypt/decompress main.rel, decompress AV-LZ,
                 copy files to a local data folder (never into the repo)

game (src/game, C11)  ──calls──>  port layer (src/port, C++20)
  engine, race, menus              OS: heap, threads, timers, interrupts-as-callbacks
                                   DVD: file reads from the data folder
                                   GX/VI: GX API -> render state -> src/render (Vulkan | OpenGL)
                                   PAD: SDL3 keyboard/gamepads, rumble
                                   CARD: save files
                                   AX/AI: native voice mixer -> SDL3 audio
                                   CRI: ADX/AHX decoders, Sofdec movies (MPEG-1)
                                   MTX/VEC: math in C
```

Hard problems and how they are handled:

1. **64-bit pointers.** Original structures hold 32-bit pointers, and files from the disc are
   relocated in place (offsets turned into pointers). Native builds use real pointers; every file
   format gets a loader that builds native structures (e.g. GMA display lists become GPU vertex/index
   buffers once at load). Code is written against typed structures, never raw offsets.
2. **Endianness.** Disc data is big-endian; loaders convert while parsing. Game code is
   endian-neutral.
3. **Program data.** Initialized data of the program (tables, strings, floats) is decompiled into
   typed C initializers like the code. Asset files are never committed.
4. **GameCube-specific code.** Paired-single math, cache/locked-cache tricks, FPSCR/FPRF tests,
   hard-wired low-memory globals, page-table mapping of the machine data, REL linking, OS threads and
   alarms are rewritten as plain portable C (e.g. sqrt routine -> `sqrtf`, locked-cache scratch ->
   arrays, REL modules -> statically linked with explicit init/exit calls).
5. **Floating point.** PowerPC fused multiply-add and estimate instructions differ slightly from
   x86/ARM. The game code computes floats exactly as the console does: the original operation order, a fused
   multiply-add wherever the assembly has one and nowhere else, the console's estimate tables, MSL's own math
   functions and the console's non-IEEE float mode (docs/ARCHITECTURE.md "Floating point", docs/CODING.md); the
   frame-by-frame comparison with the original is bit-exact in its standard races (docs/TESTING.md), and PC runs
   are deterministic.

## Phases

| # | phase | output | done when |
|---|---|---|---|
| 0 | repo + infrastructure | git repo, GPL-2.0, CMake presets, docs, asset guard hook | builds an empty app; guard rejects asset files |
| 1 | static program reconstruction | own C++ extractor: disc reader (CISO/ISO/GCM), `line__.bin` decryption + AV-LZ, REL parsing/relocation; one Ghidra project with DOL + main.rel + all RELs at link addresses; symbol DB (names from SDK signatures, strings, reference project) and translation-unit splits; per-function progress list | extractor output hashes match the known-good hashes; every function listed with module/TU/status |
| 2 | library boundary | every SDK/MSL/TRK/CRI function classified; the exact API surface the game uses (calls, arguments, callbacks) = spec for `src/port` | 100% of call targets classified |
| 3 | bulk decompilation | m2c (ppc-mwcc) + Ghidra decompiler per function, run in parallel; automatic cleanup to compilable C; struct/type recovery; naming | every game function compiles natively |
| 4 | verification | function-level differential tests against traces recorded from the reference build; whole-game state comparison per frame (positions, speeds, timers, RNG) and screenshots under scripted input | agreed scenarios pass |
| 5 | platform layer + renderer (parallel to 3) | OS/DVD/PAD/CARD/VI, GX API -> Vulkan + OpenGL, AX mixer, ADX/AHX, Sofdec/MPEG-1 | each API has unit tests; renderer draws GMA/TPL test scenes |
| 6 | native bring-up + feature parity | boot -> menus -> races -> every mode, saves, movies, 4-player split screen | every checklist line in STATUS.md green, "code compared only" or "not tested" (no open problem) |
| 7 | release builds (Windows x64 only for now, see Decisions: platforms) | CMake presets, CI (GitHub Actions, Windows), packaging | builds + headless tests pass on Windows |
| 8 | clean code | the decompiled game (`src/game`, and the game's names in `include/`): names, types, comments, named constants, file headers, no decompiler artefacts, per-subsystem docs (docs/game); the port's own code (`src/port`, `src/render`, `src/app`, the tests) is not decompiled code and is outside it | every line of STATUS.md "Checklist (phase 8)" green, each with its public or developer evidence |

Progress is tracked in `docs/STATUS.md` (versions, phases, numbers) and `docs/progress.csv`.

## Tools (all local)

Ghidra 12.1.4 (+GhidraMCP), m2c (`ppc-mwcc` target), decomp-toolkit `dtk` 1.8.4 (a local copy), Dolphin (reference + GDB
stub), an earlier tool chain of the project (not published: the original's code as a reference build, RAM dumps,
tracing), llvm-mingw clang, CMake, Ninja, Vulkan SDK, SDL3, Git. REA only where it fits (its Ghidra provider handles
x86/x64 PE, i.e. our own native build).
