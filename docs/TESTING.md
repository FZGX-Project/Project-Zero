# Testing

How to run the tests, what each tier holds, and the state log with the tests that check the game state against the
original game's. How to build: [BUILDING.md](BUILDING.md). Every test by name: [SETTINGS.md](SETTINGS.md) (the
launcher's and the settings' tests), [DIAGNOSTICS.md](DIAGNOSTICS.md#tests) and the comments of `tests/CMakeLists.txt`.

## Running the tests

Most tests play the game from scripted input (`tests/scenarios`) and need the data the program extracted from your
disc: set `FZGX_DATA` to that folder. Without it the game tests are **skipped**, and ctest still says "100% tests
passed", so look at the skipped count. The tests run headless or in hidden windows, without sound.

```bash
FZGX_DATA=<data folder> ctest --test-dir build/windows-clang -L "^quick$" -j 4               # quick
FZGX_DATA=<data folder> ctest --test-dir build/windows-clang -L "^full$" -LE "^long$" -j 4   # full without long
FZGX_DATA=<data folder> ctest --test-dir build/windows-clang -L "^long$" -j 6                # long, alone on the PC
ctest --test-dir build/windows-clang -L "^ci$" -j 4                                          # ci: no game data
```

In PowerShell, set the folder first: `$env:FZGX_DATA = "<data folder>"`. The anchors `^...$` keep one label from
matching another (`long` would also match a label that contains it). While the PC is busy with other things (a game
being played, another build), use `-j 4`. On a MacBook use `-j 2`: the game tests share its graphics chip, and with
four at once some run out of their time. The scenarios have three times the time there (`fzgx_scenario_timeout`), and
`scenario_edge_switch` expects 4 samples where it asks for 8, the most an Apple GPU has.

### The tiers

The tiers are ctest labels, given at the end of `tests/CMakeLists.txt` and in `tests/ci_tests.cmake`. The configure
step prints `Test tiers: N tests (full), Q quick, L long, K known_problem, S sweep` and writes every test's labels to
`<build>/fzgx_tests.txt`.

- **quick** (label `quick`, about 270 tests): every test that takes under 20 s, plus one long representative per main
  area: a time attack race run twice and compared, the same on OpenGL, a Grand Prix race, a story chapter, a VS
  battle, a race against a ghost, the garage, the race against the original's state digests, the unlocked frame rate's
  replayed pictures, the in-game menu, the problem report, and the game's 4:3 setting with the ultrawide option. Run it
  while you work on a change.
- **full** (label `full`, about 560 tests, the long group included; plain `ctest` runs it all): before a change is
  finished, run full without the long group, and the long group for any change of the game's code (`src/game`,
  `src/port`: physics, computer drivers, floats; its frame-by-frame comparisons with the original and its whole cups
  break on those) and for changes of rewards, cups and story progress.
- **long** (labels `long` and `full`, never `quick`; about 100 tests): the whole cups, unlock chains, the digest tests
  and other runs of 3 minutes or more (a scenario of 50,000 frames or more gets the label by itself,
  `fzgx_scenario_timeout` in `tests/CMakeLists.txt`). It runs alone on the PC. Before a version is tagged, full without
  long and then the long group both end with 0 failed and 0 not run on a clean copy of the repository (never both at
  once: full has tests in real time that need a quiet PC). 1.0.0 is the one exception: its only change of the game's
  code moves the long texts out of the program, and [STATUS.md](STATUS.md) ("How 1.0.0 is checked") says what was
  checked instead.
- **ci** (label `ci`, about 80 tests, also in `full`): the tests that need no game data, no graphics card and no setting
  of the PC: the program's options and files without a window, the platform layer, the formats and the console's
  maths, the game's converters, the repository's checks (documents, headers, line lengths, public text, the structure
  layouts) and the play folder's release layout and licences. GitHub Actions runs them
  ([BUILDING.md](BUILDING.md#the-automatic-build-github-actions)); `tools/ci/build_and_test.sh` runs them the same
  way on a PC, every `FZGX_*` variable unset. A ci test cannot skip: `tools/test/check_ci_results.py` fails when one was
  skipped or did not run. The tests that open a window are left out (they need a graphics card). On Linux
  (`tools/ci/build_and_test_linux.sh`, [BUILDING.md](BUILDING.md#linux-development)) and macOS
  (`tools/ci/build_and_test_macos.sh`, [BUILDING.md](BUILDING.md#macos)) the list also leaves out the tests of
  Windows' own parts, which `tests/ci_tests.cmake` names.
- **sweep** (label `sweep` only): breadth runs of hours, such as every machine's interview and ending and the staff
  ghosts of every cup. They exist only in a build configured with `-DFZGX_SWEEP_TESTS=ON` (default off; use a build
  folder of its own) and run alone on the PC with `ctest -L "^sweep$" -j 6`; their scripts are in
  `tests/scenarios/sweep`. They are in no other tier, so full and long are the same with the option on or off.
- **known_problem**: a test that shows a problem of the game recorded in [PROBLEMS.md](PROBLEMS.md). It passes while
  the problem is exactly as recorded and fails when it changes or is fixed (its script's `# known-problem:` markers,
  `tests/scenarios/run_scenario.cmake`). `ctest -LE known_problem` runs the rest, `ctest -L known_problem -N` lists
  them.

The quick list and its rule are at the end of `tests/CMakeLists.txt`. A new test is in `full` only until someone adds
it to the list: add it when it takes under 20 s (`<build>/Testing/Temporary/CTestCostData.txt` has the durations), or
when it is the first test of an area the list does not cover. A ci test is added to `tests/ci_tests.cmake` (its rules
are at the top of that file).

### What the configure step checks

- Every script of `tests/scenarios` (with the sweep option also `tests/scenarios/sweep`) is run by a test: in the full
  build, a script run by no test stops the configure step with an error. A script whose tests exist only in the
  Windows build (`fzgx_scenario_scripts_elsewhere`) is listed as "(Windows only)" in `<build>/fzgx_scenarios.txt` of
  another system's build.
- A build without the game or without Python 3 leaves tests out and only lists the scripts they would run.
- A build without Git Bash (Git for Windows' bash; the Windows Subsystem for Linux's `bash.exe` is not taken) leaves
  out the play folder's tests `package_play_folder`, `package_play_folder_update`, `package_folder_launcher_smoke` and
  `package_folder_detached_smoke`, and says so.
- Every name of the ci list is a test of the build, none of them can skip, and none is long or a sweep test.

### The documents and the play folder

- `package_licenses_table`: the About page's licence table against `third_party`. The four `package_*` tests above
  (`tests/cmake/v090_package.cmake`): the release folder, its zip and the symbols archive, an update of a player's
  folder, the folder's program started as a player starts it.
- `docs_check` and `docs_check_selftest` (`tools/test/check_docs.py`): the settings, options and environment variables
  the documents must list, and every relative link of the Markdown files.
- `public_text` and `public_text_selftest` (`tools/test/check_public_text.py`): no private paths, development-notes
  wording or machine names in the files.
- `problems_list` (`tools/test/check_problems.py`): [PROBLEMS.md](PROBLEMS.md)'s index against its entries, the
  `known-problem` markers of the tests against its open entries, and the checklist of [STATUS.md](STATUS.md).

### Looking at the results

- A scenario test keeps the run's standard output and standard error in `OUT/out.txt` and `OUT/err.txt` under the
  build folder (`tests/scenario_<name>/`), also when it fails.
- Two runs give the same files (virtual time): `cmake -DBUILD_A=<build> -DBUILD_B=<second build of the same commit>
  -P tests/scenarios/compare_runs.cmake` compares every long test's `OUT` folder of the two builds (memory cards,
  settings, frame dumps, sound) after both ran the long group (`-DTESTS=<regex>` for other tests).
- `python -I tools/test/contact_sheet.py <out folder> --build <build>` puts the frame dumps of the long tests (most
  dump every 1200 frames) on contact sheets, 30 pictures to a sheet at a quarter of their size, and lists the frames
  that look black or flat, to look at after a run of the long group.

### Long play

Long play is not a ctest: it plays for hours per session.

    python -I tools/perf/longplay.py run --exe <ProjectZero.exe> --data <data folder> --out <new scratch folder>
        [--sessions attract,gp,gpcups,menus,story] [--minutes 180] [--renderer opengl] [--args="<more arguments>"]
        [--realtime] [--window hidden|none] [--timeout-minutes M]

It plays generated sessions in a window that is never shown (`--window none`: headless; either way unattended: a
crash, a fatal error or a hang ends the session with its report, never with a message box), stops a session still
running at its wall-clock limit (by default three times its game time plus 10 minutes) as failed, after keeping a
minidump of it and the stacks of its threads (`timeout.dmp`, `timeout_stacks.txt` read by lldb), and writes a report
per session (`tools/perf/longplay_report.py`): our own memory, handles, renderer and sound resources and the per-frame
cost must not grow; the process totals, which include the graphics driver, may grow by 64 MB per session (from the
level at minute 15, or at a fifth of a session shorter than 75 minutes) and 8 MB in its last hour; a run must not print
fatal, error, save-recovery or renderer error lines, nor a renderer line on no list (docs/STATUS.md LP-01); the report
counts the scenes entered.

## The state log

The tests of the program (`tests/scenarios`) check that it does not crash and looks right. A decompilation mistake
that makes physics, the computer drivers, timers or scoring slightly different passes all of them. The state log
catches those: the program writes the game state of every race frame into a file, and the tests compare it with
another run, or with the original game's state recorded as per-frame digests.

These are development options; nothing of them runs unless given:

    ProjectZero --state-log FILE     the game state of every frame from the race start on (FZST, below)
    ProjectZero --race-input TABLE   the controllers from the race start on (a race input table, below)

The code is `src/app/parity.cpp` (the options, the race input) and `src/app/parity_game.c` (the objects of the game
it writes). The tool for the logs is `tools/test/state_log.py` (Python 3; it needs clang for the structure layouts:
FZGX_CLANG, else the PATH):

    python -I tools/test/state_log.py input RACE.txt -o RACE.rin [--end N]     race input script -> table
    python -I tools/test/state_log.py compare A.fzst B.fzst [--frames N] [--only REGEX] [--ignore REGEX] [--errors N]
    python -I tools/test/state_log.py show LOG.fzst --frame N [--obj cars] [--index 0] [--only REGEX]
    python -I tools/test/state_log.py digest LOG.fzst -o DIGESTS [--ignore REGEX]   per-frame digests of the state
    python -I tools/test/state_log.py digest-check LOG.fzst DIGESTS [--ignore REGEX]  a log against recorded digests
    python -I tools/test/state_log.py layouts                                 the compared structures' sizes
    python -I tools/test/state_log.py lint [--all] [--objects] [--verbose]    offset comments vs the console layout

### The race input

- Race frame 0 is the first frame of the start countdown (`!align countdown`, the default: game.c's race state
  `SMD_GAME_RACE_START`, its counter at 419, not the title's attract demo). The frames between the race start and the
  countdown depend on how fast the countdown's movie loads, so they are not compared. Other alignments: `race_start`,
  `race` (`SMD_GAME_RACE`), `title` (a race of the title's attract demo).
- The menus are driven by a normal input script (`--input`, src/app/input_script.h); the race input takes over every
  controller it names at race frame 0. Race input scripts use the syntax of `src/app/input_script.h` with frames
  counted from race frame 0, plus `!pin NAME VALUE` (set at every frame up to race frame 0), `!set NAME VALUE` (set
  once, at race frame 0 before its state is written), `!poke NAME VALUE` (set after the frame's state was written),
  `!align KIND`, `!object NAME` (an optional object of the log, below) and `!end` (the program stops after writing
  that frame). `state_log.py input --end N` ends a race input at race frame N instead of at its own `!end`.
- Names: `rand_seed` (main.dol's `g_rand_seed`), `enemy_rand_seed` (enemy_ctrl.c's seed), `effect_rand_seed`
  (effect.c's own seed), `frame_counter` (`g_frame_counter`), `car_debug_keys`, `car_lod_cost` (car.c's measured
  model draw times, docs/FLOATS.md "Timing measured by the game"), `progress_pilots_hi` / `_lo`,
  `progress_parts0_hi` / `_lo`, `progress_parts1_hi` / `_lo` (the unlocked pilots and custom parts, `GameProgress` u64
  fields as the console's two words), `progress_diamond`, `progress_master` (the Diamond cup and the Master class:
  `GameProgressExtra` bytes, 1 = unlocked) and `progress_ax` (the AX courses bought, `GameProgress.ax_courses`),
  `progress_story_n` / `_h` / `_vh` (the story chapters playable on each difficulty,
  `GameProgress.story[0..2].chapters_unlocked`) and `cpu_start_delay_1` ... `_29` (machine N's start delay,
  `CarCpu.start_delay`, through the machine's computer-driver pointer: only for machines that exist and have one).
- Everything the race depends on that the menus may leave different is made equal at race frame 0: both random seeds
  are pinned (the game seeds them from `OSGetTick`); the frame counter (`!set frame_counter 0x100000`: the hover bob of
  the machines' bodies, `coli_car_update_body_mtx`, and animations use it) and effect.c's seed (`!set effect_rand_seed
  1`: it is never reset before a race, and some effects decide with it when to draw numbers from `g_rand_seed`) are set
  once. The computer can drive player 1 (the original's debug keys: X on controller 2 while `s_car_debug_keys` is
  set; `tests/parity/race_short.txt`).

### The format (FZST)

`"FZST"`, u32 version 1, u8 byte order of the objects (1 = big endian, as on the console), u8 pointer size, 2 bytes;
then per frame `"FRM1"`, u32 race frame, u32 host frame (the presented frame), u32 object count, and per object: name,
type (u8 length + text each), u32 count, u32 element size, and per element a u8 "present" flag and the element's
bytes in the program's own layout.

The objects (`state_log.py` `OBJECTS`, `parity_game.c`): `pad_raw`, `pad_control_f`, `rand_seed`, `enemy_rand_seed`,
`effect_rand_seed`, `frame_counter`, `submode`, `race_state`, `countdown`, `game_settings`, `cars` (`Car[]`), `course`
(each machine's `CarCourse`), `cpu` (`CarCpu`, missing for a player's machine), `car_lod` (the model detail level each
machine is drawn with, `SelMachineModel.model_slot`), `cameras` (the four game cameras); optional objects, only when
the race input switches them on (`!object NAME`, written into the input table as a comment line `#object NAME`; the
digests recorded without them stay valid): `progress` (`GameProgress`: tickets, unlocks, story clears and best times,
records) and `ember` (`EmberWork`, the ember particles of the background types 11 and 12, the background's work block:
only for a course with such a background).

`state_log.py` pairs the fields of the console's layout and of this program's layout by name (clang's record layouts
for both machines: `tools/test/layout_types.c`; unions by their largest, most typed member) and compares floats bit
for bit. A digest is the SHA-256 (16 hex digits) of the console image of every compared object of a frame: each paired
field's value written big-endian at its console offset into a zeroed element (pointers, padding, unpaired fields and
the fields that differ between two runs of the same race in another program, `state_log.py HARNESS_IGNORE`, stay
zero). A log in the console's layout and ours give the same digests for the same state, whatever the byte order,
pointer size or field names; a structure change that pairs more or fewer bytes changes them (they must then be
recorded again).

### Development switches

These help find the function behind a difference; they need state logs of the original game, which the unpublished
development tool makes:

- `--resync ORIGINAL.fzst --resync-map MAP`: at every race frame the original's state of that frame replaces ours
  after ours was written, so the next frame shows what one frame of our code makes of the original's state: rounding
  stays at a few units in the last place, while a wrong function shows up at once and in its own fields.
- `FZGX_PARITY_JITTER=N`: moves every float field of every machine by N units in the last place after the resync, to
  see how much rounding noise alone can change (docs/SETTINGS.md).
- `FZGX_PARITY_DEBUG=<from>,<to>`: in those race frames the program calls the empty function `parity_debug_frame`
  (src/app/parity.cpp) with machine 0, a place for a debugger's breakpoint and watchpoints.

## The digest tests

The digests in `tests/parity/*.digest` are the original game's state in every race frame of a scenario, recorded from
the original game's code with a development tool that is not published. The tests run the scenario natively and check
every frame against them:

- `parity_layout_lint`: the `/* 0x.. */` offset comments of every structure of the game against clang's console layout
  (`state_log.py lint --all`: the headers of `src/game` and `include` in one translation unit and every `.c` file of
  `src/game` that defines a structure with offset comments, its own structures only; 574 structures in 48 translation
  units, about 20 s). The console layout is clang's 32-bit PowerPC layout with `-DFZGX_CONSOLE_LAYOUT`, which gives the
  SDK's opaque objects their console sizes (GXTexObj 0x20, GXTlutObj 0xC, GXTexRegion 0x10, DVDCommandBlock 0x30,
  DVDFileInfo 0x3C, OSThread 0x318; include/dolphin); the digests use it too. A comment is the offset in the structure
  the field is declared in; several fields on one line carry the offset of the first; the comment on the `struct {` /
  `union {` line of an anonymous member is checked against the member's offset; bit-fields against the byte holding
  their first bit. `lint --objects`: only the compared structures; `lint` alone: the structures `layout_types.c` sees;
  `--verbose` lists commented fields that cannot be checked. A field is found in its line by its name as a whole word.
- `parity_state_log`: a time attack race of 600 frames with `--state-log` and `--race-input` (Split Oval, the computer
  driving from frame 480; `tests/parity/check_state_log.cmake`), twice; both logs must be identical, and every frame
  must be the original's state bit for bit: its digests against `tests/parity/ta_split_oval_short.digest` (about 1
  minute).
- `parity_digest_<scenario>` (the long group; tests/cmake/v070_parity.cmake): each scenario of the sweep (below) once
  natively (`check_state_log.cmake` with `-DSCENARIO`, `-DRACE`, `-DDIGEST`, `-DFRAMES` and `-DRUNS=1`), every race
  frame against `tests/parity/<scenario>.digest`: 1-4 minutes each (the digests of a frame take about 11 ms with four
  machines and 14 ms with 30). The test removes its state log when it passes.
- `parity_digest_story_<scenario>` (the long group; tests/cmake/v080_parity.cmake): the same for the story scenarios,
  race frames `"digest_from"`..`"digest_frames"`.
- `game_msl_math`: main.dol's C library math (`src/game/dol/msl_math.c`): the hash of our results for 24000 fixed
  arguments per function against the hash of the original code's results, special values, and agreement with the
  host's C library within one or two units in the last place (docs/FLOATS.md).

Other tests use the state log to show that something changes nothing the game sees (the in-game menu, the
ultrawide option, the graphics options, the sound device, the focus pause, an imported save): two runs, compared
with `state_log.py compare`.

### The sweep

The scenarios of `tests/parity/sweep.json` race every course of the game and the computer drivers of every class: four
Grand Prix first races with 30 machines (the Sapphire cup on Standard, the Emerald cup on Expert, the Diamond cup on
Master, the AX cup on Expert), practice on 18 more courses against three computer rivals (Standard, Expert and Master in
turn), and the story missions of chapters 2-9 on Normal, chapter 8 on Very Hard and chapter 9 on Hard and Very Hard.
Each scenario has its menus (`<scenario>.menu.txt`), a race input (`race_sweep.txt`: the computer drives player 1 from
race frame 480, and three pins open the Diamond cup, the Master class and every AX course; the story missions:
`race_<scenario>.txt`) and its digests. The fields of a scenario:

- `"end"`: the race frame the scenario ends at (`state_log.py input --end`): the last computer rival's finish and 600
  frames, rounded up to 100;
- `"digest_ignore"`: the fields its digests leave out (a regex on the field names, as `state_log.py digest --ignore`).
  On seven courses and in some story missions the backgrounds' particles (Lightning's flash points and rain, Sand
  Ocean's dust, Fire Field's embers, Outer Space's meteors, the lava cave's embers) run during race state 39, which
  waits for the countdown's movie to load, so they start race frame 0 in another state than in the original's run and
  draw `g_rand_seed` a different number of times; nothing of the race uses these numbers, so the digests leave both
  seeds out (docs/PROBLEMS.md "Observations");
- `"digest_from"`, `"digest_frames"`: the first and last race frame the digests hold (race frame 0 can still hold a
  value of the frame before the alignment, which each program computes with its own clock);
- `"known_first_diff"`, `"known_differ"`, `"known_problem"`: a recorded difference (docs/PROBLEMS.md "Markers"): the
  test passes only while the first differing race frame is that one and exactly that many race frames differ, and gets
  the label `known_problem`;
- `"known_field"`, `"known_field_original"`, `"known_field_shows"`, `"known_problem"`: a recorded difference in one
  field that the digests leave out (`check_state_log.cmake -DKNOWN_FIELD=<object>.<field> -DKNOWN_FIELD_ORIGINAL=<value>
  -DKNOWN_FIELD_SHOWS=<value>`): the test passes only while that field of race frame 0 is the recorded wrong value,
  fails with "looks fixed" when it is the original's and with "a changed wrong value" when it is any other; a change of
  the data layout may change a value read past a table: look at it, then record the new one.

In the story missions the race start seeds the computer drivers' random numbers from the clock (game.c
`game_start_race` -> `cars_cpu_reset` -> `enemy_ctrl_reset`: `replay_get_tick`) in the same frame in which the rivals
draw their start delay and their course marks (enemy_ctrl.c), before the pins of race frame 0 act; the race inputs set
every rival's start delay back to "not drawn" at race frame 0 (`!set cpu_start_delay_N 255`), so it is drawn again
in race frame 0 from the pinned seed. The story scenarios log `progress` (its `crypt_key`, the save data's key made
from the clock, is left out), chapter 8 also `ember`.
