# Coding rules

## Everyone

- No asset data in the repository, ever: no files or blobs from the disc (models, textures, audio,
  movies, courses, fonts, sprite sheets, data files). The pre-commit hook
  (`scripts/check-no-game-data.sh`) enforces the obvious cases. Tables, strings and constants that are
  part of the program itself are decompiled into typed C initializers (never as opaque byte blobs).
- No code copied from other projects unless its license is GPL-2.0 compatible and it is vendored
  under `third_party/` with its license. Dolphin, rayanht/fzgx and GxUtils are **reading references
  only** (one approved exception: Dolphin's measured CPU estimate tables, `third_party/gekko_estimates/`).
- New third-party code is added only after its licence and source are checked and written down in CREDITS.md.
- The About page's source link is `FZGX_SOURCE_LINK` in `src/app/version.h`: the repository and the tag of the version
  being released ("https://github.com/FZGX-Project/Project-Zero (tag vX.Y.Z)"; a release candidate names the version
  it becomes). The version commit of every new version changes the tag in the same commit as the project version.
- Format with the repository `.clang-format` (4 spaces in C, 2 in C++, 120 columns; `src/game`: see "Clean code",
  Format).
- README.md is the landing page for players: short, with the details in linked documents (docs/FEATURES.md,
  docs/BUILDING.md, docs/TESTING.md, docs/SETTINGS.md). When a version adds, removes or changes something a player sees
  (a mode, a setting, its default, a hotkey, a file in the save folder), update docs/FEATURES.md (and the README's
  short feature list when an area is new) in the same commit as `tools/package/HOW_TO_PLAY.txt`, and give a new
  visible feature a screenshot slot (`docs/images/SCREENSHOTS.md`). A new version also updates the README's "Latest
  version" line. The README has no badges. It describes what exists today: no plans, no version schedule, no private
  paths or names.

## Game code (`src/game`, C11)

- One `.c` file per original source file (`camera.c`, `car.c`, ... as embedded in the game's
  strings), grouped by module: `src/game/dol/`, `src/game/main/`, `src/game/<menu module>/`.
- Use names that explain behaviour. Keep the original function name when the game reveals it
  (debug strings, asserts). Unknown fields may be `unk_14` until understood, but types must be
  right (pointers are pointers, sizes match usage). A file that is declared clean follows "Clean code" below.
- Never use raw offsets or hard-coded console addresses. Structures are typed; arrays use
  `sizeof`; console memory-mapped registers and low-memory globals go through `src/port` APIs.
- 64-bit clean: no pointer <-> `u32` casts, no assumptions about `sizeof(void*)`.
- Structures read from disc files are only produced by loaders that parse bytes (the file converters of the game
  code such as `src/game/main/coli_file.c`, or `src/port`); game logic sees native structures.
- Keep the original control flow and arithmetic order of physics/gameplay code (float results
  must match the original as closely as possible). Mark deliberate deviations with
  `/* port: ... */` and explain why.
- Floats exactly as on the console (docs/FLOATS.md): write a fused multiply-add wherever the assembly has
  one and nowhere else (the compiler never fuses: `-ffp-contract=off`), with game.h's `ppc_fmadds` / `ppc_fmsubs` /
  `ppc_fnmadds` / `ppc_fnmsubs` (double: `ppc_fmadd` ...; one call per paired-single lane, also a lane that
  multiplies by 1 or 0) in the instruction's operand order (frA * frC +- frB), and keep each intermediate single or
  double as the assembly does. `frsqrte` / `fres` are `ppc_frsqrte` / `ppc_fres` (the console's estimates); a
  single-precision multiply with such a double operand is `ppc_fmuls_d`, a single fused operation with a double
  addend `ppc_fmadds_d` / `ppc_fmsubs_d`; square roots are
  `mathutil_sqrt` / `mathutil_rsqrt`, MSL's inline `sqrt` of main.dol `ppc_msl_sqrt`; the C library's math functions
  the game calls are main.dol's own (`dol/msl_math.h`: `msl_acos`, `msl_sin`, `msl_cos`, `msl_pow`, `msl_log`,
  `msl_log10`, `msl_sinf` ...), never the host's (`floor`, `ldexp`, `fabs` are exact and stay). Every converted unit
  has as many fused operations per function as the assembly (docs/FLOATS.md). Static helpers without an @orig marker
  count where they are called (code the original inlined); code of hand-written assembly that several entries share (a
  subroutine called with `bl`, a tail others branch into) gets an @orig marker of its own.
- Game code runs only on the game's threads, which compute in the console's non-IEEE float mode (FPSCR[NI]: a
  result that would be a denormal is zero; src/port/os/os.cpp, docs/ARCHITECTURE.md "Floating point"). A host thread
  that has to run game code is a game context started through the scheduler (`OSCreateThread` / `run_as_context`,
  which give it the mode); nothing else changes MXCSR (or FPCR) on a game thread.
- The C library's `rand` and `qsort` are main.dol's own too (`dol/msl_stdlib.h`: `msl_rand`, MSL's generator with
  the console's seed 1; `msl_qsort`, MSL's heapsort, which leaves elements that compare equal in the console's order),
  never the host's `rand`, `srand` or `qsort`: their numbers and their orders of equal elements differ from the
  console's and between Windows and Linux. Keep each comparator exactly as the original's (also one that is not
  consistent, e.g. a NaN distance). `tools/check_game_libc.py` (ctest `game_libc_guard`) fails on any of these
  names or their C library variants (`qsort_s`, `qsort_r`, `rand_s`, `rand_r`) in src/game (`.c`, `.h`, `.inc`)
  outside dol/msl_stdlib.c and on host C library calls whose results could differ between C libraries (float
  parsing, `bsearch`) that it does not list with a reason.
- A read or write past the end of an array or a heap block (or of a block already given back) that the original makes
  finds other bytes natively than on the console. Where the console's result matters, the port gives it at that read
  or write (`/* port: ... */` naming the console's bytes and where they come from), and nowhere else; the checking
  build finds such sites and tells how to read its reports (docs/OUT_OF_BOUNDS.md).
- Every decompiled function carries a one-line comment with its original location right above it:
  `/* @orig <module> 0x<address> */` (for example `/* @orig main_rel 0x0007F254 */`). These markers are a permanent
  part of the code, also after any cleanup: they tie each function to the original's assembly, and the tools rely on
  them (`tools/decomp/decomp.py`, the fused-operation count of docs/FLOATS.md, the progress table's check in
  `tools/test/check_docs.py`).

## Clean code

A file of `src/game` is clean when `tools/decomp/clean_check.py` passes for it, every function and every long
function's parts are commented as below (the tool checks that the comments are there, a review that they are true), and
a review found no wrong name or comment in it. `tools/decomp/clean_files.txt` lists the files that must stay clean
(ctest `clean_check`); `clean_check.py --summary` gives the numbers of docs/STATUS.md. A file is clean by the names
it declares: it may still use unknown names that other files declare (main.rel's structures and globals) until those
files are named; `clean_check.py --report` counts them per file as `foreign_unknown`. Cleaning never changes what the
program does: renames, comments, named constants and moved code only, each proven to give the same machine code
(`tools/test/same_code.py`, below).

Names
- Functions: `snake_case` with the subsystem or module prefix (`sel_`, `winning_`, `avdisp_`), named by what they do;
  the usual verbs: `_init` (once at start), `_update` (once per frame, called by the module or its scene table),
  `_main` (an event-list task named after the game's `XxxMain` / `xxx_main` event string), `_load`, `_free`, and for
  drawing `_disp` and `_draw`: `_disp` is a display task of an event list (the game's own `XxxDisp` / `xxx_disp`
  event names; `_disp_task` where the module names its other tasks `_task` too), `_draw` a function that draws part
  of a screen and is called by one (option, story, interview, winning, profile). Two modules keep one word for all
  their drawing functions: the sel module `_disp` (its display tasks are `SelXxxDisp`), the garage module's
  `cdisp_*_draw` (the display tasks of its `CD_XxxDisp` events). Keep the original's name when the game's own strings
  reveal it: a function whose name equals one of the
  game's strings (`event_add("colchg_chgcol_disp", colchg_chgcol_disp, ...)`) already has the original's name and is
  not renamed. Hooks and callbacks are named by what they do or when they run (`story_race_on_result`,
  `story_race_check_end`), never by an
  offset or a kind number (`_hook_c8`, `_cb_cc`, `_kind3`, `fade2`); a number stays only when it is the game's own
  meaning (`_2p`, `_4p`). A new, narrow rule of `clean_check.py` applies this to rob.c's pilot model sets: the
  tables `s_rob_bones_<set>_*` and `s_rob_parts_<set>_*` (set 1000, 500, 100), `s_rob_parts_<set>` and
  `s_rob_part_num_<set>` (set 1000, 500; set 100 uses `g_pilot_parts`) carry the game's own model-set suffix (the file
  names "_1000", "_500", "_100" of the display-list slots 2, 3 and 4), and the rule holds only while the code keeps that
  link (its self-test checks the chain). No name is named after a bit (`flag10`, `bit3`): a flag is named for what the
  bit means. A table may be named by a script from the game's own strings: bitmap.c's sprite tables
  `s_bitmap_names_<name>` / `s_bitmap_ids_<name>` take the name of their sprite category's string (`BMP_<NAME>`).
- Types `CamelCase`. Fields `snake_case`, a noun for what the field holds, with its unit when it is not obvious
  (`_frames`, `_deg`); booleans read as a statement (`is_open`, `has_ghost`). A count of frames that runs down to 0
  is a `_timer` (`Car.boost_timer`: frames left of the boost), also one that runs both ways; one that only counts
  up, or a length in frames, has `_frames` (`Car.air_frames`). The types the parity state log names
  (`PADStatus`, `PadControlF`, `GameSettings`, `Car`, `CarCourse`, `CarCpu`, `Camera`, `GameProgress`, `EmberWork`,
  `SelMachineModel`, `BackgroundWork`: src/app/parity_game.c, tools/test/state_log.py) keep their names.
- Globals `g_snake_case`, file statics `s_snake_case`; no offsets or addresses in names (`s_str_6DB8`,
  `s_cam_path_001A4`); data tables are named by what they hold.
- Constants `UPPER_CASE` with the prefix of the structure or module they belong to (`RACE_SETUP_FLAG_...`,
  `SEL_SCENE_...`), never named by their value (`..._40000000`, `..._184`, `..._91` for 0x91), by an offset (`..._08`)
  or with a number that only tells them apart from a twin (`..._END_2` next to `..._END`) or from the other members of
  a set without a base name (`..._DRAW_STATE_0` / `..._DRAW_STATE_1`). A constant that replaces a literal keeps the type
  of the expression: `0x10u` stays unsigned and a plain literal stays a signed int, the width too; a plain literal
  used only as an operand of an unsigned field or variable of the same width may take `u` (the usual conversions give
  the expression the same type), never where the type of the expression would change (`& 1u` on a `u16` field). The
  per-commit code comparison proves that the code stays the same. One name per idea: a value
  that several modules use (a sprite category `BITMAP_CTGR_<name>`, a sprite anchor `SPRITE_ALIGN`) is defined once,
  in the header of the code that owns it, not copied per module.
- What is still unknown: a field (or a run of bytes) the game never reads or writes is `unused_<offset>` with the
  comment "not used by the game" (no use in the code, none through a macro, an `offsetof` or a `Type.field` text, and no
  byte copy or computed index of the game that reaches its bytes); padding, and the bytes of a shared work area that
  another unit's view of it describes, are `pad_<offset>` (the comment names that view); a field, global or file static
  whose meaning no use tells (set or cleared, never read) keeps its `unk_<offset>` name (`g_<module>_unk_<offset>` for a
  global), and a flag whose meaning no use tells keeps its value in its name, written at the whole width of its flags
  field (`..._FLAG_10000000`, `..._FLAG_00000001` for bit 0 of a 32-bit field), and a constant that selects a field
  whose meaning is not known yet is named after that field's offset (`<MODULE>_PARAM_<offset>`), only when
  `tools/decomp/clean_allow.csv` lists it with its reason (for example "cleared by sasnd_reset and never read"). A clean
  file declares no other `unk`, offset-named or value-named name. A field that is written but never read is named for
  what is written when the written value says it (`Car.frame_start_pos`, the position at the start of the physics
  frame); when it does not (a 0, a start value, a scaled amount that nothing uses), the reason in the list says so. A
  member of a union that only one kind of the record uses is named by what it holds, with the kind's word in front where
  the name would not tell it otherwise (`Effect.spark_unk_A0`, `repair_unk_B0`). A port loader or byte-order converter
  of a game file that copies the console's layout field by field (for example `main/fzc_file.c` for the op_fzc demo
  files, `main/coli_file.c` for the course collision files, `src/app/save_import.c` for imported save files, bitmap.c's
  conversion of a texture file's image table) is no use by the game: such a field is still `unused_<offset>`, with the
  comment "not used by the game; <file> copies it" (for example "not used by the game; coli_file.c copies it"; for a
  pointer to a structure of unknown layout that the converter leaves NULL: "not used by the game; coli_file.c leaves it
  NULL"; for a list or table the converter rebuilds: "not used by the game; coli_file.c converts it"). In a run of such
  fields, a field may point to the first one of its kind with "as <field>" (`ColiMesh.unused_0C0`: "as unused_0B8").
  This holds for any port byte-order converter of a game file and its tests (also `main/fmi_file.c`, `main/mta_file.c`
  and `tests/game/test_fmi.cpp` / `test_mta.cpp`) and for a converter function of a game file read by name
  (dol/avdisp.c's GMA loader, motasglist.c's `.mal` reader, live_camera.c's `live_camera_key_from_be`): a field that any
  other game code reads or writes is used.
- A name says what the code proves, and nothing more: what the code does with the value at every place that writes or
  reads it (its role: `Car.wall_push` for the vector the wall response moves the machine by), where the value comes from
  (a machine parameter slot, a file field, another named field), or the game's own strings. A value seen in a recorded
  state log or read from the game's files alone never makes a name, and a physical meaning (mass, grip, drag, speed,
  boost, turn) only when the code proves it. A role name says what the code does, and the field's comment says the same;
  a field with neither a proven meaning nor a role that holds at all its uses keeps its `unk_<offset>` name with a
  `clean_allow.csv` row.
- Types are named for what the record holds: no `<Record>Unk<offset>` type (`clean_check.py` rule `unk_type`), unless
  `clean_allow.csv` lists it with its reason (`ColiCourseUnk78`: nothing in the game reads its entries, so no use tells
  what they are). A function named after a field's offset (`car_get_unk_<offset>`) is renamed with the field.
- A union member kept only as an earlier name of another member ("(earlier name)") goes once no code uses it: its
  uses switch first to the member that stays, which must have the same type and alignment (the same offset, so the
  same code); a member that is the union's largest or most aligned one stays (it decides the union's size and
  alignment) and gets a name. The union itself stays, also with one member left, when a member is not a byte type:
  an access through a union may alias any type, and the compiler orders its loads and stores differently for a
  plain field (the comment at such a union says so). A union is flattened only when the code comparison stays the
  same.
- Structures whose layout is a file or another program's view (save files, ghost and replay files, the op_fzc demo
  files, the structures of the parity state log) get names only: no change of a type, size, field order, array
  length or union. In a structure whose layout is a file, a second view of the same bytes (a union member) stays and
  is named for its use, or `unused_<offset>` if nothing uses it.
- A rename updates in the same commit every use (the compiler lists them), the names registry
  (`tools/decomp/names/units/*.csv`) for functions and globals, `tools/test/state_log.py` (`OBJECTS`,
  `HARNESS_IGNORE`), test code and the comments of tests and scenarios, and the docs (a function,
  global or constant name everywhere, also in old notes; a field name in its `Type.field` form). The game's own
  strings never change. A field of a structure the parity state log names is also renamed in the object paths of the
  state log tool, tests and docs (`cars.<field>`, `course[0].<field>`, `game_settings[0].<field>`). A rename keeps a
  field's offset comment where it is (a trailing `/* 0x14 */` stays trailing: `state_log.py lint` counts the fields by
  it), keeps an `OOB-<number>` tag on the first line of its statement, and changes only comment lines of a scenario
  (never its `!` command lines or `# expect:` lines).

Comments
- Every function (with `@orig` or a static helper) has a comment above it that says what it does and when it runs
  (each frame, at module start, as a hook of ..., called by ...), what its parameters and its return value mean when
  the names do not say it, and the globals it changes when that matters. Not "returns nothing", no restating of the
  signature. A correct comment that is already there stays as it is; only missing, wrong or stale comments are
  written.
- A function longer than about 60 lines has a short comment at the start of each part (each phase, each state of a
  state machine, each big branch), so a reader can skim it. About one comment line per 30-40 lines of code is the
  guide; never one comment per line, never a comment that only restates the code.
- Comments explain why, where the code is odd: `/* port: ... */` for every deliberate difference from the console,
  console details the reader needs (big-endian files, fixed-point units, the console's own bugs the port keeps).
- What a comment claims, the code proves; every comment added from 0.15.0 on, and the 0.14.0 comments 0.15.0
  reused, was checked by these rules, and an older comment found wrong is corrected by them: the
  callers of a function are named only from the complete list of its callers ("only" when there is one); "each
  frame" only with the chain of calls from a caller that runs each frame; a flag by its mask or its name, never "bit
  N" alone, and a unit from the definition; every "all", "every", "never" and every merged case holds on each path,
  with the condition of each branch; a sign, range or direction with its operands, the conditions and limits in
  force and the axis and space, a cross product in the code's operand order; no claim about state the function
  does not set (the current matrix, the current camera) unless its setter is named on every path; a gloss in
  brackets agrees with the definition it glosses. Where the code is vector maths that is hard to read, the comment
  says less. A comment that corrects another is a new claim and is checked again like one.
- Plain English, present tense. No source line numbers, no dates, no history ("was", "fixed in"), no private paths.
  `funcdb` and `unitdb` in a comment are the decompilation's function and unit databases
  (`tools/decomp/build_funcdb.py`, `build_unitdb.py`; built in the work folder, not in the repository, docs/DECOMP.md):
  "funcdb unit" is the source unit the database gives a function. The original's labels (`lbl_<address>`,
  `fn_<address>`) may be named in a comment that points at the original's data or code; never in the code. A parameter
  the original passes on unchanged may keep a generic name (`arg1`, `arg2`) when a comment says what it holds or that it
  is not read; so may a record field whose meaning differs per command (`MovieCmd.arg1` / `arg2`, with a field comment
  saying so) and a parameter that is not read (its comment says so).
- Lines the tools read stay byte for byte: `/* @orig <module> 0x<address> */` (the last comment line directly above
  each decompiled function, permanent), `/* port: ... */`, `/* fusecheck: unrolled N */` and the `OOB-<number>` tags
  of docs/OUT_OF_BOUNDS.md. The fused-operation count counts code only, so a comment may name any function.
- Structure fields keep their `/* 0x14 */` offset comment and get a short meaning comment when the name alone is not
  enough (range, unit, which flags it holds, who writes it).
- No `__LINE__` or `__FILE__` in `src/game` outside game.h's `GAME_ASSERT_LINE`: a line number is written as a number,
  so that a comment added above it does not change the code.

Constants
- Bit flags: `#define NAME 0x...u` (the expression keeps its type, as "Names" says, so the machine code stays the same),
  next to the field that holds them, in the owning header. A constant that only one `.c` file uses (for its file
  statics or its own tables) stays at the top of that file. A flag that nothing sets keeps a name for what its tests
  do, and its comment says "nothing sets it".
- Slots of a parameter array (the machine parameters `CarParam`): index constants next to the structure, one per
  slot that holds one value and one for the first slot of each block of points read with computed indexes; the array
  keeps its type and length (other code walks it in loops).
- States, modes, scene and screen ids, table ids: an `enum` of named constants (or `#define`s when they must be
  unsigned), in the owning header. The field or variable keeps its integer type (`s16`, `u8`): never an enum-typed
  field (it would change its size and sign).
- Numbers that are not codes (sizes, positions, colours, angles, frame counts, menu rows, table sizes) stay numbers,
  with a comment where their meaning is not obvious; `sizeof` and array counts as before.

File headers
- The first comment of every file: the file name and what it does; which original module it comes from (main.dol,
  main.rel, `fze.<name>.rel`) and the original source file name when the game reveals it; the main structures and the
  entry points other files call (or the module's prolog); where to read more, when a docs file covers it. For a
  header: what it declares and who uses it. Every file of `src/game` has, right after its header comment, the line
  `/* Subsystem document: docs/game/<doc>.md */` naming the document whose file map (docs/game/README.md) lists it
  (ctest `header_lines`: `python -I tools/decomp/header_lines.py check <repo>`). A `.c` file whose header holds all that
  may point to it in one line (screen2d.c: "see screen2d.h"). No dates, no history, no plans.

Format
- Comment lines of `src/game` are at most 120 columns (ctest `line_lengths`: `python -I tools/decomp/line_lengths.py
  check <repo>`; its `wrap` re-wraps comment text only, so the code stays the same). The comments the tools read byte
  for byte (those holding `port:`, `fusecheck:` or an `OOB-` tag) are not re-wrapped, also when a line is longer.
- A code line over 120 columns (539 lines, counted by the same tool) is an exception: the decompiled statements,
  tables and initialisers keep their form, and re-formatting them changes no name and no comment. A code line is
  re-formatted only in a commit whose code comparison stays the same.

Proving that the code stays the same
- `tools/test/same_code.py fingerprint <build> -o <file>` records the machine code and data of every object linked into
  ProjectZero.exe and of the exe; `compare <a> <b>` says whether two builds have the same code and data (names may
  differ; the renames it saw are listed and must be one to one). Build both with `-DFZGX_VERSION_PIN=proof` (the
  version text holds the commit and the date otherwise) and with `-ffile-prefix-map=<source folder>/=` in
  `CMAKE_C_FLAGS` and `CMAKE_CXX_FLAGS` (commits before 1.0.0 have the source folder in `__FILE__`; since then the top
  CMakeLists.txt maps it with `-fmacro-prefix-map`, so the flag changes nothing there). A commit that moves definitions
  between files is compared with `compare --by-symbol`. ctest `same_code_selftest` keeps the tool honest.
- `compare` may also find every object the same but their places in the exe's `.text` different: a renamed global can
  change the order in which the linker takes the members of the game library. Such a result counts as the same code
  ("layout only") when `compare --by-symbol` finds every symbol the same and none moved; anything else is a change.
- Each commit of a cleaning is compared with the one before it, and checked further: every rename `compare` lists is
  one the commit meant, and no old name is left anywhere in the repository (registry, `tools/test/state_log.py`,
  tests, docs); `state_log.py lint --all` (ctest `parity_layout_lint`), the fused-operation count (0 functions
  differing), `decomp.py syncnames --check`, the `@orig` markers (same count,
  all distinct), `clean_check.py` with `--ratchet` (no file's counts go up), `docs_check`.

## Port and renderer (`src/port`, `src/render`, C++20)

- Implement the API exactly as declared in `include/dolphin/*.h` / `include/cri/*.h`; document any
  behaviour that deviates from the console library in the header.
- No GameCube hardware emulation: no register files, no FIFO byte streams except where the *data
  format itself* is GX command bytes (display lists stored in models).
- The code is built with clang only (llvm-mingw's clang on Windows x64; docs/BUILDING.md); platform
  specifics stay behind small interfaces.
- Unit tests in `tests/` for every format decoder and API with logic. Every test gets the ctest label `full`; one
  that takes under 20 s also goes into the `quick` list at the end of `tests/CMakeLists.txt`, and a scenario of
  50,000 frames or more gets `long` by itself (never quick). docs/TESTING.md: `ctest -L "^quick$"` while you work;
  before a change is finished `ctest -L "^full$" -LE "^long$" -j 4`, and the long group `ctest -L "^long$" -j 6` alone
  on the PC for any change of the game's code (`src/game`, `src/port`: physics, computer drivers, floats; the long
  group holds the frame-by-frame comparisons with the original of every course and the whole cups) and for changes of
  rewards, cups and story progress (1.0.0's move of the long texts is the one exception: docs/STATUS.md "How 1.0.0
  is checked"). A test that runs an input script registers it where it is added
  (`fzgx_scenario_test` / `fzgx_scenario_scripts_used`, the top of `tests/CMakeLists.txt`): every script of
  `tests/scenarios` must be run by a test. A breadth run of hours (every machine's ending, every cup's staff ghosts)
  is a sweep test instead (0.8.0): added only with `-DFZGX_SWEEP_TESTS=ON`, script in `tests/scenarios/sweep`, named
  with `fzgx_sweep_test` either way; it gets the label `sweep` and no other tier, and runs with `ctest -L "^sweep$"`
  in a build folder of its own, once per version's check.
- A test that needs no game data, no graphics card and no setting of the PC (no `FZGX_*` variable), and never skips,
  also goes into the `ci` list (`tests/ci_tests.cmake`, its rules at the top): GitHub Actions runs those
  (`.github/workflows/windows.yml` through `tools/ci/build_and_test.sh`, which runs them the same way on a
  development PC), and `tools/test/check_ci_results.py` fails when one of them was skipped or did not run.
- A problem of the game that a test finds while it is only being tested (not fixed) gets an entry in
  `docs/PROBLEMS.md` and stays in the test with a strict marker (`# known-problem: P-NNN expect: / shows:`), so the
  suite stays green and the test fails when the problem changes; never weaken or skip a check to make a test pass.
