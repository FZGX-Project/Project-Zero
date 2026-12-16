# Problems found by the tests

The mega testing (every mode checked against the rules taken from the original's code, frame-by-frame comparisons
with the original, pictures, sound and costs) records what it finds here instead of changing the game on the spot.
Each problem has an ID, a way to reproduce it, what the original does, what the port does, and a test that keeps
showing it: the test passes while the problem is exactly as recorded, and fails when it changes or goes away (then
the problem is looked at again, fixed or closed). `ctest -L known_problem -N` lists those tests, `ctest -LE
known_problem` runs the problem-free rest. tools/test/check_problems.py (ctest `problems_list`) keeps this file, the
tests and the checklist in docs/STATUS.md ("Checklist (phase 6)") in step.

## Index

| id | kind | area | found by | state |
|---|---|---|---|---|
| [P-001](#p-001) | T | diagnostics: the memory log's heap histogram | reading src/app/mem_log.cpp | ✅ fixed in 03d2dfc |
| [P-002](#p-002) | D | renderer: the race capture's read-back on OpenGL | the read-back cost runs (`--perf`) | ❌ still not fixed |
| [P-300](#p-300) | B | floats: single-precision denormals the console turns into zero (Cylinder Knot) | the parity sweep, `gp_emerald_expert` | ✅ fixed in 57569ec |
| [P-301](#p-301) | N | computer drivers: the last driving line read past its end (Dragon Slope) | the parity sweep's digest test, `parity_digest_practice_dragon_slope` | ✅ fixed in 1d1d9a5 |
| [P-800](#p-800) | B | story mode on Hard and Very Hard: the spare-machine count read past the class table | the parity story sweep, `story_chapter8_vh`, `story_chapter9_h`, `story_chapter9_vh` | ✅ fixed in ff1f794 |
| [P-850](#p-850) | M | long play: the process's private memory beyond the long-play limits (one allocation outside the program's heaps grows with the number of frames) | the long-play batches B1 and B2 | ✅ fixed in 8cc3672 |
| [P-860](#p-860) | C | renderer: constant destination alpha (Golden Fox's right-side decals on black squares in a close-up) | the 0.8.0 release's look at the sweep pictures, `scenario_gp_ending_02_golden_fox` | ✅ fixed in c382c3a |
| [P-920](#p-920) | N | winner ceremony: one corner of Super Arrow's cape lit or dark, run to run (a read past a heap block; pictures only) | the 0.8.1 check's comparison of two sweep builds, `scenario_gp_ending_35_silver_rat` | ✅ fixed in c24b221 |
| [P-921](#p-921) | M | OpenGL with a window: about 20 MB of the graphics driver's memory kept at every race countdown (a new host thread for every game thread) | the 0.8.1 long play's B4 (OpenGL sessions in a hidden window) | ✅ fixed in 172e4ba |
| [P-922](#p-922) | M | OpenGL with an unlocked frame rate: the private bytes rise by up to 1.4 GB in race scenes (the title screen's demo race, the course view before a race's countdown) and are given back afterwards (known behaviour) | the cost runs of P-921's fix with an unlocked frame rate (0.8.1) | ❌ still not fixed |
| [P-950](#p-950) | A | renderer: OpenGL supersampling 4x with several runs at once, a hang report at the course select (the graphics driver does not return from a frame's end; known behaviour) | the full tier of 0.9.0's window program, `scenario_edge_ssaa4_gl` | ❌ still not fixed |
| [P-970](#p-970) | U | the in-game menu: the Start of its gamepad combination (hold Back, press Start) reaches the game too, so in a race the game's own pause screen opens behind the menu (known behaviour) | the hands-on checklist of 0.9.0, with a real gamepad | ❌ still not fixed |
| [P-971](#p-971) | U | sound: a sound device chosen by its name, unplugged during play: silence instead of the default device, and still silent when it is plugged in again | the hands-on checklist of 0.9.0, with a real USB sound device | ✅ fixed in 07ce8f9 |
| [P-980](#p-980) | D | sound: a move of the sound onto another device holds the game while that device opens (about a quarter of a second on a USB sound device that is slow to open; known behaviour) | the real sound card runs of 0.9.1's sound-device fix, and the re-check of 0.9.1 | ❌ still not fixed |
| [P-1000](#p-1000) | A | save import: a save of a GameCube or Dolphin whose checksum reads the same in both byte orders (about one file in 256), copied by hand straight into a card folder, is taken for a Project Zero save (importing it works) | reading the code while the save import was made (0.10.0) | ✅ fixed in 58f4ed6 |
| [P-1020](#p-1020) | C | sound: a sound slot without a machine (car 255) read the flags and speed of a machine past the car array and counted its timers up past the end of their tables | the checking build's quick tier (0.11.0) | ✅ fixed in 07208a3 |

## What is recorded

**Kinds**

- **A, program failure** (always a problem): a non-zero exit; a crash or hang report (watchdog); PANIC or "not
  decompiled yet"; a fallback to the other graphics API; a missing or damaged memory card file; "script: not finished"
  with the session log showing the game stuck in one scene.
- **B, wrong game result**: a field the rules checker disputes, after the checker was compared with the original's
  assembly; tickets wrong for the place; a missing or extra unlock; a course order or class different from the
  original's tables; spare machines different from the rules; a ceremony, interview or ending movie missing after a
  win; a frame-by-frame difference with the original after race frame 0, after the field's code was checked against the
  original's assembly (or another reference of the original's behaviour). A difference that comes from the comparison
  program's side (the development tool that runs the original game's code, which is not published) is recorded as
  such and is not a problem of the port.
- **C, picture or sound**: a black, flat or garbled frame; a picture difference against the accepted baselines that is
  not listed as intended; the wrong music; a movie that stops without a press; a broken audio/video sync rule.
- **D, cost**: the speed check out of its band, or a stall or slow frame in a run made alone on a quiet machine.
- **N, nondeterminism**: two runs of one scenario differ (memory cards, last frame, audio), or the Vulkan and OpenGL
  game states differ.
- **M, long-play growth**: the program's own values (C heap, game heaps, renderer and audio resources, handles,
  threads) grow over a long session beyond the long-play report's thresholds, or the process totals beyond their
  stated limit.
- **T, test harness or development tool**: only when it cannot be fixed in the test itself.
- **U, the program's own controls and devices**: a key, a gamepad button or combination, a sound device or a window
  that does something else than these documents say, in the launcher, the in-game menu, the hotkeys or the program's
  handling of gamepads, sound devices and windows; found by a person with real devices (no test of ours drives them).

**Not problems** (kept out of the list): a cell of the checklist the computer driver cannot win (a tooling limit, said
on the checklist line with the best result); computer-driven falls and destroyed machines (the Observations table
below); fields the frame-by-frame comparison ignores on purpose (tools/test/state_log.py `HARNESS_IGNORE`); the VS
computer racers' points (game.c); a setup mismatch at race frame 0 (the scenario files are fixed); the listed picture
differences; driver memory steps within the limit; in long play (since 0.8.1), a one-off step inside the graphics
driver's own reservation that takes a session beyond a limit and does not come again when that session is run once
more (an observation); a wait that came earlier or later (it only shows that a race ended sooner or later). Mistakes in
the tests themselves (a wait, an expect line, a time limit, a wrong menu press) are fixed in the test, with no entry.

**IDs** are given in blocks per area of the testing, so that work done side by side never takes the same number:
P-001..P-019 the test infrastructure, P-020..P-099 the scenario files, P-100..P-299 the Grand Prix, P-300..P-499 the
frame-by-frame sweep, P-500..P-599 the checks and reviews (0.7.0); P-600..P-609 the test infrastructure, P-610..P-699
story mode, P-700..P-749 the staff ghosts, tickets and pilot points, P-750..P-799 the interviews and endings,
P-800..P-849 the frame-by-frame story sweep, P-850..P-899 the checks and reviews (0.8.0); P-900..P-919 the integration
of the fixes, P-920..P-949 the checks, reviews, long play and fixes (0.8.1); P-950..P-959 the work on the program,
the play folder and the documentation and its integration, P-960..P-969 the checks, reviews and fixes, P-970..P-979
the hands-on checklist and the test on a fresh PC (0.9.0); P-980..P-989 the work on the fixes and its integration,
P-990..P-999 the checks, reviews and fixes (0.9.1); from 0.10.0 on, IDs have four digits: P-1000..P-1009 the work
on the save import and its documentation, P-1010..P-1019 its checks, reviews and fixes (0.10.0); P-1020..P-1039
reads and writes past the end of objects and their fixes, P-1100..P-1119 their checks, reviews and fixes (0.11.0).
P-000 is the made-up problem of the markers' self-tests and is never an entry. An ID is never reused.

**An entry** has these fields: **found** (date, build: the version text with its commit, and the test, comparison
scenario or look that found it); **reproduce** (the full command, and the frame or the printed line); **expected**
(what the original does, and the source: a table of docs/STATUS.md, a game.c line with the original's address, a
frame-by-frame run); **seen** (the exact output line, or the picture or sound described); **how sure** (twice
identical, against the original, or once); **evidence** ("kept outside the repository": the run's output, session log,
sound, frame dumps around the frame, a problem report made at that frame); **test** (the ctest and its marker, or
"none" and why); **state** (open, ✅ fixed in `<commit>`, not a problem (why), or ❌ still not fixed: recorded and
left for a version after 1.0.0).

## Markers

A scenario test keeps its problem in sight with lines in its input script, read by tests/scenarios/run_scenario.cmake:

- `# known-problem: P-NNN expect: TEXT` or `# known-problem: P-NNN expect-regex: REGEX`: the right behaviour that is
  missing now. The run requires it to be still missing ("known problem P-NNN still there"); when it appears, the test
  fails with "P-NNN looks fixed: make it an expect line and close the entry".
- `# known-problem: P-NNN shows: REGEX`: the signature of the wrong behaviour as the run shows it now (standard
  output, standard error, or the output of the test's POST_CHECK). It must match, or the test fails. A problem with an
  `expect` marker always has a `shows` marker too, so that a changed wrong value fails as well.
- A run that ends with a non-zero exit (a crash, PANIC, a function not decompiled yet) passes only when a `shows`
  signature matches its standard error; the checks that need the whole run are then reported "not checked (the run
  ended by P-NNN)". A rules checker run as POST_CHECK that fails passes only when every difference it prints (each
  on a line with the word `DIFF`, as `check_rewards: DIFF ...`) is matched by a `shows` signature, so a second, new
  difference of the same check fails the test (a checker output without a `DIFF` line needs one signature to
  match).
- Every other check of the script stays as strict as without markers, so a second, new problem still fails the test.
- If a crash in a long scenario would hide later checks, the crash gets a short script of its own with the `shows`
  marker.

Such a test gets the ctest label `known_problem` by itself (tests/CMakeLists.txt reads the markers of the scripts it
knows). Tests that do not run through run_scenario.cmake check the recorded wrong output themselves (or get WILL_FAIL)
and get the label where they are added, with the P-NNN in a comment; a frame-by-frame digest test uses
`-DKNOWN_FIRST_DIFF=<frame> -DKNOWN_DIFFER=<count>` (the first differing race frame and how many race frames differ,
both exact); a single field that the digests leave out: `-DKNOWN_FIELD=<object.field> -DKNOWN_FIELD_ORIGINAL=<v>
-DKNOWN_FIELD_SHOWS=<v>` (tests/parity/sweep.json `known_field*`; docs/TESTING.md), exact both ways. A problem that no
deterministic test can show (a real-time cost) has "test: none" and the reason. When a problem is fixed, its markers
become ordinary `# expect:` lines, the entry and its index say "✅ fixed in `<commit>`", and the test loses the label.

## Problems

### P-001

**The memory log's heap histogram writes a region file whose header has 7 columns, but each row has 6 values.**

- **kind:** T (a development tool of the program: the switch `FZGX_HEAP_HISTO` of the memory log, docs/STATUS.md
  "long-play"); no player sees it.
- **found:** 2026-11-10, while planning the long-play checks, by reading src/app/mem_log.cpp; shown by the test on
  2026-11-11 (build Project Zero 0.5.0 a61aef6).
- **reproduce:** `FZGX_HEAP_HISTO=300 ProjectZero --data <data> --save <empty folder> --headless --virtual-time
  --frames 400 --mem-log <folder>/mem.csv`, then look at `<folder>/mem.csv.vm_300.csv`.
- **expected:** one value per column of the header. (Not a behaviour of the original: the file is the port's own
  diagnostics.)
- **seen:** the header line `alloc_base,base,size_kb,type,protect,heap,module` (7 names, src/app/mem_log.cpp
  `write_heap_histogram`), but each region's row is written with 6 values (`%p,%p,%zu,%s,0x%lx,%d`): the header
  promises a `module` column (the module a region belongs to) that no row has.
- **how sure:** read in the code; the test shows it in every run (deterministic).
- **evidence:** kept outside the repository (problems/P-001).
- **test:** `diag_mem_log_heap_histo` (tests/app/check_mem_log_histo.cmake): until 0.8.1 with `-DKNOWN_PROBLEM=P-001`
  (passed while the header had 7 columns and every row 6 values); since the fix it requires as many values in every
  row as names in the header, "-" as the module of a private region and at least one mapped region that names its
  file.
- **state:** ✅ fixed in 03d2dfc (0.8.1: the module column is the file a mapped region maps, "-" for private memory and
  for a mapped section without a file; the heap column also counts a heap's large blocks, which the heap reserves on
  their own outside its segments).

### P-002

**OpenGL at internal scale 6 with a 32:9 picture: the race capture's read-back makes one frame of about 38 ms at the
end of each Grand Prix race.**

- **kind:** D (cost).
- **found:** 2026-11-11, the read-back cost runs of the race captures (the staff roll's photos) in the game, three
  runs per setting with `--perf` on a quiet PC (build Project Zero 0.5.0 830803f, with the race captures).
- **reproduce:** `ProjectZero --data <data> --save <empty folder> --headless --virtual-time --frames 13000 --input
  <tests/scenarios/capture_store.txt with the line "2050 !wide-screen" added> --perf --perf-csv <folder>/perf.csv
  --scale 6 --aspect 32:9 --renderer opengl`; the capture is stored at frame 11097 (65 frames after player 1's finish
  of Grand Prix race 1).
- **expected:** the read-back fits in one frame (16.7 ms at 60 Hz), as with Vulkan at the same setting (read-back
  9.6 ms, that frame 13.8 ms) and as docs/RENDERER.md's cost table measured for OpenGL on its bench scene (13.2 ms).
  (No behaviour of the original: the console reads the copy from its own memory.)
- **seen:** the session log's line `render: EFB copy read back to memory: 320x224 I8 from 5120x1344, the middle
  1/2.00 (the 16:9 view of a picture shown at 3.56:1), picture 11097, 33.2 ms` (33.0 / 33.2 / 33.4 ms in three runs),
  and that frame 38.0 ms in the perf CSV, where the other race frames take 15-17 ms. At this setting OpenGL is
  GPU-bound (about 13 ms of each race frame wait in the present), and the read first waits for the frame's queued GPU
  work before it reads the pixels. At 60 Hz the frame misses one or two retraces, once per race end. An asynchronous
  read started at the copy (a pixel buffer and a fence) would hide it.
- **how sure:** three runs on a quiet PC, medians; a real-time cost (it depends on the PC and the GPU's load).
- **evidence:** kept outside the repository (problems/P-002).
- **test:** none (a real-time cost: no deterministic test can show it; the speed check of a version is where it would
  show).
- **state:** ❌ still not fixed (a short hitch once per race end on OpenGL at this setting); the hitch stays as recorded.

### P-300

**The port keeps single-precision denormals where the console's floating-point unit gives zero: on Cylinder Knot the
course records of the machines differ from the original's from race frame 2262 on, and with them the computer
drivers' aim by a unit in the last place.**

- **kind:** B (a frame-by-frame difference with the original; the code of the field compared with the original's
  assembly, and the console's floating-point behaviour taken from the Dolphin emulator's hardware model).
- **found:** November 2026, build Project Zero 0.5.0 8ca644a-dirty (the sweep's tree, committed as 5e359ef), the
  parity sweep's scenario `gp_emerald_expert` (Grand Prix Emerald cup on Expert, race 1, FIRE FIELD Cylinder Knot,
  30 machines, the computer driving player 1; docs/TESTING.md "The sweep").
- **reproduce:** the scenario run by the development tool that runs the original game's code (not published) and by
  the native build; with the recorded digests: `ctest -R
  parity_digest_gp_emerald_expert`, which prints `first differing race frames: 2262 ...`.
- **expected:** at race frame 2262 machine 2's course record has `CarCourse.mtx[1][3]` = 0 and `origin.y` = 0, as in the
  original game's code. The console runs the game with FPSCR[NI] set (OSInit calls PPCSetFpNonIEEEMode, main.dol
  0x8000A0F4: `mtfsb1 29`; every thread of OSCreateThread gets it): a single-precision result that would be a denormal
  is zero. The segment's frame is built in matrix A with paired-single arithmetic (`mathutil_mtxA_translate_xyz`,
  main.dol 0x8006E0B4, its common tail 0x8006E0F0: `ps_mul`, `ps_madd`, `ps_sum0`, then `stfs` of the translation),
  copied into the record with paired-single loads and stores (`mathutil_mtxA_to_mtx`, main.dol 0x8006DB74: `psq_l` /
  `psq_st`), and `origin` is read from matrix A's translation (stcoli.c `coli_track_seg_search`, main_rel 0x18784). The
  Dolphin emulator's interpreter (built from hardware tests) gives zero for a single-precision or paired-single result
  that would be a denormal when NI is set, and its `psq_st` of a float writes a denormal as zero; the original
  game's code gives zero here too.
- **seen:** `course[2].mtx[1][3]` and `course[2].origin.y` are 1.58052454e-41 (a denormal) natively from race frame
  2262 on; machines passing that stretch of the course carry such values (1.55e-41 at race frame 2578). Free running
  (the random seeds and the harness fields left out), the course records differ in 1969 of 12701 frames, and otherwise
  only the computer drivers' aim: `CarCpu.target_lateral` of some machines by 1 or 2 units in the last place in 420
  frames from race frame 2578 on, and machine 20's strafe input by 10 units at race frames 2672-2673
  (`cars[20].input_strafe`, `cpu[20].steer`); no position or other field ever differs, so the race does not part. One
  frame from the original's state (`--resync`): the course records' denormals in 1961 frames and `target_lateral` one
  unit apart in 299 frames, always while the course records hold a denormal (that these follow from it is likely, not
  shown). The port computes with the host's IEEE floats, which keep denormals (docs/FLOATS.md, FPSCR[NI]:
  not followed so far because no earlier comparison showed a difference).
- **how sure:** against the original, free running and one frame from the original's state; the original's code path
  read in its assembly. Which of the console's operations makes the zero first (the paired-single arithmetic or the
  store) is not pinned down; both give zero on the console's model and in the original game's code. Deterministic: the
  native run is the same each time.
- **evidence:** kept outside the repository (problems/P-300).
- **test:** `parity_digest_gp_emerald_expert` (the original's digests of every race frame without the random seeds,
  `"digest_ignore"`): since 0.8.1 it requires every race frame to be the original's (until then `"known_first_diff":
  2262` and `"known_differ": 1969` kept the difference in sight); `float_mode` / `float_mode_ieee` check the mode itself.
- **fix (0.8.1):** the port follows NI (src/port/os/os.cpp: MXCSR.FTZ from the game's OSInit on, on the main thread and
  every game thread; docs/FLOATS.md). The development tool that runs the original game's code did not before 0.8.1:
  it kept every denormal of its arithmetic and only zeroed those of `psq_st`, so its state logs held denormals in most
  frames of every race (`Car.local_push_x` and a few more fields), which the console zeroes; it computes in the
  console's float mode now, and every digest of tests/parity was recorded again from it. Measured against it:
  `gp_emerald_expert` free running and with resync differs only in the background's random seed (the comparison's
  side, as before); Split Oval: the tool without NI gives a log identical byte for byte to its 0.8.0 log, with
  NI only the four denormal fields change (10207 of 10801 frames), and the port is identical to it.
- **state:** ✅ fixed in 57569ec (0.8.1, the console's float mode; the digests recorded again from the original's code
  with NI in 6a0c1ee, 399d578 and fad38a8).

### P-301

**On Dragon Slope a computer driver steers by bytes past the end of its driving line, which hold host pointers in the
port: the race differs from the original's from race frame 11936 on in about half of the runs.**

- **kind:** N (two runs of one scenario differ), and with it a frame-by-frame difference with the original (B); the
  code compared with the original's assembly.
- **found:** 2026-11-13, build Project Zero 0.8.0 343eba6-dirty (during the 0.8.1 work), `ctest -R
  parity_digest_practice_dragon_slope` (practice, Dragon Slope, three computer rivals of the Master class;
  docs/TESTING.md "The sweep"): it failed with the console's float mode, then passed in another run of the same build.
- **reproduce:** run `ctest -R parity_digest_practice_dragon_slope` (or the build's native run of the scenario) several
  times: before the fix about half of the runs print `665 differ ... first differing race frames: 11936 ...`, with the
  floats of 0.8.0 as well (`FZGX_IEEE_DENORMALS=1`: 4 of 6 runs against the 0.8.0 digests).
- **expected:** as the original: `enemy_control_main` (enemy_ctrl.c, main_rel 0xC4ABC) takes the point of the machine's
  driving line as `(s32)(distance * g_course_units_per_length)` without a check (main_rel 0xC5DBC-0xC5DD4) and reads
  `lines[line][point]` (0xC5DEC) and `line_pos[line][point]` (0xC5EC0-0xC5ED4). Machine 1 drives line 3 (the last);
  at race frame 11936 its distance 18843.19 times 512 / 18843.4 rounds down to 512, one past the end: the original reads
  the first byte after the `lines` block and the 12 bytes after the `line_pos` block, the next heap cell's header. The
  original game's code shows them (its state log with extra fields `[S6+0x7AC54]+0x800` and `[S6+0x7AC58]+0x6000`): the
  byte 0x81 (not ENEMY_LINE_SKIP) and the words 0x8145CA80 0x814568E0 0x00000180 (console addresses and a size: as
  floats -3.6e-38, -3.6e-38 and 5.4e-43), which the transform into the machine's frame turns into the machine's own
  position (the subtraction absorbs them as it absorbs the origin): the steering 156/4096 of the level's maximum.
- **seen:** the port's heap cell header holds host pointers (the arena is a C heap block, its addresses change with
  each run), so the point read is any float: the steering at race frame 11936 was 0.0557 (an angle of 169), 0 (0) or
  the full strafe 1.35 with the flag 0x80000 in the runs that failed, and the race parts from the original's from there
  on (665 frames to the end). The one-frame difference at race frame 11936 of the sweep's resync run (one frame from
  the original's state) was the same read.
- **how sure:** against the original: the values printed from an instrumented copy of enemy_ctrl.c (the point, the
  bytes read, the angle) in passing and failing runs, and the original's bytes in its state log; the original's code read
  in its assembly. 8 of 8 runs with the fix identical to the original (its code with NI), 2 of 2 with
  `FZGX_IEEE_DENORMALS=1` identical to the 0.8.0 digests.
- **evidence:** kept outside the repository (problems/P-301).
- **test:** `parity_digest_practice_dragon_slope` (every race frame the original's; without the fix it fails in about
  half of the runs).
- **fix (0.8.1):** enemy_ctrl.c `enemy_line_offset` / `enemy_line_point`: past the end of the last line they give what
  the console read there on Dragon Slope (the byte 0x81, which is not ENEMY_LINE_SKIP, and a point whose transform is
  the console's), the other three lines read the next line's first point as on the console. The byte is the top byte
  of the console address of the heap cell allocated after `line_pos` (its header's `prev` link): 0x81 for a cell at
  0x81000000 or above, as measured; a cell below 0x81000000 would give 0x80 (ENEMY_LINE_SKIP: the console skips back
  to point 511 there), no such cell 0x00. Open question: only Dragon Slope was measured; whether another course's (or
  mode's) heap puts that cell below 0x81000000 is not known (it matters only when a machine reaches point 512 of line 3,
  as on Dragon Slope; the 33 parity digests pass). The original's other reads past its tables (P-800) are separate.
  Such reads (past the end of an array or a heap block, which in the port find other data than on the console) get a
  full audit of the game code in a version of their own, before the clean-code work, which also measures this byte on
  every course.
- **state:** ✅ fixed in 1d1d9a5.

### P-800

**Story races on Hard and Very Hard: `GameSettings.spare_machines` (the spare machines of a Grand Prix) is 103 or 109 in
the port and 16 or 17 in the original, because both read past the end of the class table and find different
data there.**

- **kind:** B (a frame-by-frame difference with the original, from race frame 0 on; the field's code compared with the
  original's assembly and data). No visible effect is known. The field's readers in game.c: `game_event_setting_gap`,
  `game_event_restart_gap` and `game_car_update` (cup races only: the pause menu's Settings and a retry cost a spare
  machine, `game_car_update` adds machines as `Car.ko_count` / 5 grows), the tests for 0 (`game_menu_open`, cup races
  only: the pause menu without Retry and Settings; `game_fail_result_update`: the GAME OVER wait; bg_win.c's
  `race_msg_draw_goal`, main_rel 0x15DD7C: the goal sprite's fade) and `game_get_spare_machines` (main_rel 0x3F1D4: cup
  races only, the race HUD's count). In a story race neither value is 0 and the cup-only code does not run, so nothing
  changes for a player (unchanged by the fix: both values non-zero / cup only).
- **found:** November 2026, build Project Zero 0.7.0 4dcfabe-dirty (the story sweep's tree), the parity story sweep's
  scenarios `story_chapter8_vh`, `story_chapter9_h` and `story_chapter9_vh` (docs/TESTING.md "The sweep").
- **reproduce:** the scenario run by the development tool that runs the original game's code (not published) and by
  the native build; with the recorded digests: `ctest -R
  parity_digest_story_chapter9_h`, which prints `known problem P-800 still there (game_settings.spare_machines is 103 at
  race frame 0, the original's 16)`.
- **expected:** 16 on Hard and 17 on Very Hard, as in the original game's code. `game_init` (main_rel 0x36330) stores
  `s_game_class_spare_machines[game_get_class()]` with `lhzx` from .rodata 0xDCD4 and no bounds check; the table has
  four entries ({5, 4, 3, 1}, one per Grand Prix class), and a story race sets the class (`RaceSetup.race_class`) to its
  computer level 5, 6 or 7 (story_mode.c's script, enemy_ctrl.c's clamp to 5..7: Normal, Hard, Very Hard). The
  original then reads the next object, `s_game_cup_unlocks` at 0xDCDC, whose first halfwords are 10, 11, 16, 17.
- **seen:** `game_settings[0].spare_machines` is 103 on Hard and 109 on Very Hard natively (16 and 17 in the original)
  in every race frame; Normal (class 5) is 11 in both. The port's table holds six entries ({5, 4, 3, 1, 10, 11}: the two
  values the original reads for the classes 4 and 5 were added when an earlier comparison found that the Normal story
  race read past the native array), so the classes 6 and 7 still read past the port's own array and get whatever the
  build placed after it. Nothing else of these races differs because of it.
- **how sure:** against the original (three scenarios, the original's value at every frame); the original's code and
  data read in its assembly (`fn_1_36330` at 0x3680C-0x36834 and `lbl_1_rodata_DCD4` / `lbl_1_rodata_DCDC` of the dtk
  split). The native value is deterministic for one build but can change with any change of the program's data
  layout.
- **evidence:** kept outside the repository (problems/P-800: the original's code and data, the values of the three
  scenarios).
- **test:** `parity_digest_story_chapter8_vh`, `parity_digest_story_chapter9_h`, `parity_digest_story_chapter9_vh`.
  Until 0.8.1 (open): the digests left the field out (`"digest_ignore"`) and `"known_field"` / `"known_field_original"`
  / `"known_field_shows"` in tests/parity/sweep.json made check_state_log.cmake require race frame 0's value to be the
  recorded wrong one (103 on chapter 9 Hard, 109 on chapter 8 and 9 Very Hard). Since the fix: the three scenarios'
  digests (tests/parity/story_chapter8_vh.digest, story_chapter9_h.digest, story_chapter9_vh.digest) were recorded again
  with the field from the original's logs in the console's float mode (P-300; `state_log.py digest`, the other ignored
  fields unchanged: chapter 8 on Very Hard still leaves the random seeds and `ember` out), and `"known_field*"` /
  `"known_problem"` are gone: each test requires the original's value (16 on Hard, 17 on Very Hard) in every race frame
  0..3600 with every other compared field, and has no label known_problem.
- **state:** ✅ fixed in ff1f794 (0.8.1): game.c `game_class_spare_machines` (used by `game_init`, main_rel 0x36330)
  reads the halfwords the original reads past the four-entry table: the first ones of its own copy of
  `s_game_cup_unlocks` (.rodata 0xDCDC: 10, 11, 16, 17 for the classes 4..7), and the table has the original's four
  entries again; the three digests with the field in fad38a8.

### P-850

**Long play: the process's private memory rises more than the long-play limits allow (the 3-hour sessions broke the
8 MB last-hour rule, the 6-hour one the 64 MB session rule), in steps of one allocation outside the program's own heaps
that grows with the number of frames.**

- **kind:** M (long-play growth: the process totals beyond their stated limits). The program's own values (C heap, the
  game's heaps, renderer and audio resources, handles, threads) stay within their thresholds.
- **found:** November 2026, build Project Zero 0.7.0 be8f43a (0.8.0 in the making, a clean copy), the long-play batches
  of 0.8.0 (tools/perf/longplay.py; headless, virtual time, scale 1, Vulkan; an NVIDIA graphics card, the test PC):
  B1 (attract, gp, menus, story, 180 minutes each, four at once) and B2 (Grand Prix, 360 minutes).
- **reproduce:** `python -I tools/perf/longplay.py run --exe <ProjectZero> --data <data> --out <new folder> --sessions
  menus --minutes 180 --window none` (headless, as 0.8.0's long play ran; the default since 0.8.1, a hidden window that
  presents every picture, does not show the growth; any session; menus is the quickest, about 10 minutes) with
  `FZGX_HEAP_HISTO=6000,12000,...` set (the memory log's region files `<mem log>.vm_<frame>.csv`); compare the region
  files around frames ~140000 / 210000 / 315000 / 471000: one private PAGE_READWRITE reservation outside every heap
  steps by about 1.5 times each time. Whether the session's report.txt, section 4, then shows "last hour +N > 8"
  depends on whether the old block is kept after each step: the 4-wide B1 and the region-check run kept it (+11.8..+18.2
  in the last hour), the 2-wide menus control run released it one memory-log line later and stayed within both limits
  (last hour +4.4 / +4.8, session +12.4 / +9.8).
- **expected:** the process totals (private bytes, working set, committed address space; they include the graphics
  driver) rise at most 64 MB over a session (from its 15-minute level; a session shorter than 75 minutes from a fifth
  of its length) and 8 MB over its last hour (docs/STATUS.md LP-01). Not a behaviour of the original: the port's
  own process.
- **seen:** last hour +13.0 MB (attract), +13.0 (Grand Prix), +11.8 (menus), +18.2 (story) in B1 (their sessions
  +26.9..+44.4: within 64); the 6-hour Grand Prix of B2 +68.1 MB over the session (last hour +0.1). The rise is one
  private read-write reservation outside every process heap (protection PAGE_READWRITE, no heap of the process; the
  process heap's busy blocks and the GPU memory blocks of the program's allocator do not change at its steps). It is
  committed in steps at nearly the same frame numbers in every session, whatever the session plays (about frames
  140000, 210000, 315000, 471000 and 696000: +3.3, +4.8, +7.3, +11.1 and about +18 MB), each step about 1.5 times the
  one before: an array in a container that grows by half its size (each step is about 1.5 times 16 bytes times the
  frame number: the whole array copied into a new block). In some runs the part before each step is released at the
  next memory-log line (the control runs: +7.4 then -4.9 MB, net +2.5), in others the whole step stays (B1, the
  region-check run). The same growth without `--perf-csv` (no GPU timestamp queries, no present statistics). The
  reservation grows from about 21 MB to 46-54 MB in 3 hours (the region-check run), the session totals +27..+44 MB;
  over 6 hours +68 MB.
  0.8.1, the cause: the graphics driver's list of the GPU times of every submission, kept until the next present.
  Every long-play run of 0.8.0 was headless (`--headless`: no window, no present), so the list grew for the whole
  run: two 64-bit GPU timestamps per submission with command buffers, one submission a frame, 16 bytes a frame
  (about 3.5 MB of array an hour; with the older copies the driver's allocator keeps, up to about 11 MB an hour
  committed). Any present empties it (Vulkan and OpenGL): with a window, shown or hidden (`FZGX_HIDDEN_WINDOW=1`),
  the list never holds more than the submissions since the last present (34-64 timestamps) and the process totals
  stay flat. The same menus session of 180 minutes with the same build: in a hidden window private bytes -9.7 MB over
  the session and +0.6 MB in the last hour; headless +10.1 and +3.8, the driver's reservation 20.1 -> 30.6 MB in
  steps. Hidden-window sessions of 180 minutes: attract +9.0 / -0.1, Grand Prix +9.4 / +4.0, menus -9.7 / +0.6 (session
  / last hour), all within the limits; story +28.6 / +22.0 (beyond the last-hour limit): the driver's reservation
  +19.9 MB at once at minute 128 (a new block of 15.6 MB with NVIDIA shader compiler data: compiler strings, no
  timestamps; the program's pipelines stayed 24, all built at the start) and a write-combined region +4.0 MB at frame
  510000 (the headless story session of 0.8.0 had the same +4.0 MB at that frame); the compiler block did not come
  again in a second story run of 135 minutes (+3.4 / +0.0, nothing grows). A player's window that is minimized does not present either (Vulkan: no swapchain for a window
  without a size, `create_swapchain`; OpenGL: no swap, `GlBackend::present_to_window`): an experiment that skipped the
  presents of 147000 frames (41 minutes) in a hidden window as a minimized window does grew the driver's reservation
  by 2.1 MB (Vulkan; one rising list of 157094 timestamps) and 4.5 MB (OpenGL); the first presents after it
  committed 2.1 / 2.5 MB more and later gave back 0.5 / 3.3 MB (net +3.8 / +3.7 MB at the end of the run). A second,
  smaller rise was the program's own: the frame pacer's list of present intervals (only with `--perf`, `--perf-csv`
  or `--frame-rate`), 4 bytes a frame (the C heap's blocks of 1, 2 and 4 MB in B1's control run with `--perf-csv`).
- **how sure:** 9 sessions in four batches (B1 4 at once, a region-check run of 2 and a control run of 2, B2 alone),
  and the first two steps again in B4's 60-minute options run on Vulkan; the steps at nearly the same frame counts
  each time (B1's menus session, 4 at once, later: 415200 / 621600). Whose allocation it is (0.8.1, proven): a
  debugger on a headless run (lldb, a breakpoint on `NtAllocateVirtualMemory` for 1 MB or more) caught every step
  (MEM_COMMIT, PAGE_READWRITE, 0x110000 / 0x180000 / 0x250000 / 0x350000 bytes) inside `vkQueueSubmit` of
  `VulkanBackend::end_frame` (from `VulkanBackend::present`, the frame pacer's game present), in the NVIDIA driver
  (its DLL); a copy of the newest block at frame 61000 holds a 0x88-byte header and then 122891 rising
  64-bit GPU timestamps (Unix nanoseconds) from the run's start. What empties the list: a present (measured with a
  shown window, a hidden one and on OpenGL); what does not: `vkQueueWaitIdle` after every submission,
  `vkDeviceWaitIdle` every 60, an empty `vkQueueSubmit` after each (prototype switches, not kept). Measured on one
  machine and driver (the test PC); other GPUs and drivers are not known. The long play of 0.8.1 (LP-01, every
  session in a hidden window, the region files every 6000 frames): B1's four 180-minute sessions +41.7 (attract),
  +5.7 (Grand Prix), -10.3 (menus) and +7.0 MB (story) over the session and -0.6, +1.2, -0.1 and +4.5 MB in the last
  hour, B2's 360 minutes of Grand Prix +11.1 and +0.9 MB: all within the limits; the driver's reservation stayed at
  23-27 MB in every session, without a step of 1.5 times (attract's rise is the program's GPU memory allocator's ninth
  block of 32 MB at minute 23, flat after it).
- **evidence:** kept outside the repository (problems/P-850: the reports and memory logs of B1, B2, the region-check
  and the control runs, the region files around two steps, the region diffs; problems/P-850/v081_memory: the
  debugger's allocation stacks, the timestamp array, the timestamp counts of every experiment, the hidden-window and
  headless sessions of 0.8.1; problems/P-850/v081_longplay: the reports, memory logs and region steps of 0.8.1's B1
  and B2).
- **test:** none (a long-play measurement of hours: tools/perf/longplay.py; no ctest can show it).
- **state:** ✅ fixed in 8cc3672 (our part: the frame pacer kept every present interval); the growth 0.8.0's long play
  measured was the NVIDIA driver's list of GPU times, which only a present empties: long play presents every picture
  in a hidden window since 8f017a3; a minimized game still grows that list by a few MB per hour: accepted as known
  behaviour

### P-860

**Golden Fox's right-side decals (the number "03" and the red GF emblem) drawn on black squares in the FINISH
close-up.**

- **kind:** C (picture). Vulkan and OpenGL alike.
- **found:** 2026-11-12, build Project Zero 0.8.0 2ed21b5, the 0.8.0 release's look at the sweep pictures
  (`scenario_gp_ending_02_golden_fox`, frame 10800: P1 finished Mute City Twist Road at 10712, the camera close to the
  machine's right side).
- **reproduce:** `ProjectZero --data <data> --save <empty folder> --headless --virtual-time --frames 11100 --input
  tests/scenarios/sweep/gp_ending_02_golden_fox.txt --dump <folder> --dump-every 10 --dump-from 10700` (and with
  `--renderer opengl`); frames 10790-10820. `FZGX_DRAW_TRACE=10810 FZGX_DRAW_PROBE=488,276` (docs/RENDERER.md "Constant
  destination alpha") shows the draws at a black pixel.
- **expected:** the decals' transparent texels show the yellow body, as on the left side (frame 30000) and in the menus.
  The machines are drawn with the constant destination alpha 0xFF (car.c `objput_set_dst_alpha(1, 0xFF)`), which the
  GX hardware writes as the EFB alpha of every pixel a draw writes, whatever the draw's own alpha (the Dolphin
  emulator's VideoCommon RenderState: with destination alpha the alpha blend writes the constant); the machine's shadow
  (shadowmap.c `car_shadow_sprite_draw`, main_rel 0x571E8: a black quad blended with 1 - destination alpha and
  destination alpha, drawn over everything when the camera is nearer than 6.1 units, `car_shadow_draw` main_rel
  0x5745C) then leaves every pixel of the machine alone.
- **seen:** the decals' quads black where their texels are transparent, the digits' strokes dark olive. The decal
  meshes (one 64 x 64 RGB5A3 texture per digit, texel alpha 0 around and 219 in the strokes; colour x lighting and
  texture alpha x vertex alpha, blended with the source alpha) left the EFB alpha at the TEV's alpha times the constant
  (0 around the digits, 219 in the strokes): both renderers made the constant destination alpha with the blend factor
  `CONSTANT_ALPHA` on the source alpha, right only for opaque draws. The shadow drawn next darkened those pixels by
  1 - their alpha. The same on the lower edge of the cockpit glass (translucent) in that close-up; only where the
  shadow quad covers the machine (the right side, from the camera of this finish).
- **how sure:** deterministic (the dumps bit-identical in two runs), Vulkan and OpenGL, also at `--scale 1` and with
  `--texture-filter nearest`; the draw trace of frame 10810: after the decal's draw the EFB alpha at a stroke pixel was
  0xDB (the texel's 219 times 0xFF), after the fix 0xFF; after the fix the frame shows the decals as the left side does.
- **evidence:** kept outside the repository (problems/P-860: crops, dumps, the look notes, the commands; the draw
  traces and before / after crops made for 0.8.1).
- **test:** `render_gx_scene_alpha_rules` (+ `_gl`, `_gl_plain41`; tests/render/scene_alpha_rules.cpp): the constant
  is the EFB alpha after a translucent, a transparent, an unblended and a subtracting draw, the colour is blended by
  the TEV's alpha, the alpha test tests the TEV's alpha, and a draw blended like the shadow sees the constant; fails
  with the rule before the fix.
- **state:** ✅ fixed in c382c3a (0.8.1: dual-source blending, the shader writes the constant as its alpha and the
  TEV's alpha as the second output that the colour's blend factors use; docs/RENDERER.md "Constant destination alpha").

### P-920

**The winner ceremony: one corner of Super Arrow's cape on the podium is lit in one run and dark in another (the
light of one vertex, read past the end of a heap block).**

- **kind:** N (nondeterminism). Only the pictures: the sound, the memory cards and every other frame of the run are
  the same.
- **found:** 2026-11-13, build Project Zero 0.8.0 7cbeb0f (0.8.1 in the making), the check's comparison of two sweep
  builds of the same game code (tests/scenarios/compare_runs.cmake with BUILD_A / BUILD_B and the label "sweep"):
  45 of 46 sweep tests identical, `scenario_gp_ending_35_silver_rat` differs only in its frame dump 74400, the winner
  ceremony after Silver Rat's Master win: the lower corner of the orange cape of the pilot on the right-hand podium
  (Super Arrow, third).
- **reproduce:** run `ProjectZero --data <data> --save <empty folder> --headless --virtual-time --frames 74800 --input
  tests/scenarios/sweep/gp_ending_35_silver_rat.txt --dump <folder> --dump-every 20 --dump-from 72000` several times
  (each run a new process) and compare the dumps: frames 73780-73940 and 74400-74780 (the shots that show the cape)
  come in two versions. Every time (0.8.1): the same run with the game's memory at two fixed addresses
  (`FZGX_ARENA_AT=30000000000` and `FZGX_ARENA_AT=300E0000000`, docs/SETTINGS.md): frames 73780-73960 and 74400-74600
  differ.
- **expected:** as the original, whose result is the same in every run: `accessory_calc_normals` (accessory.c,
  main_rel 0x108128) makes the normal of the last node of the last row from its neighbour above and the node after it
  (main_rel 0x10826C `psq_l f3, 0x54(r28)`, 0x108270 `lfs f1, 0x5c(r28)`), for the last node `nodes[node_num]`.
  `accessory_build_nodes` sizes the node block by the model's vertices (main_rel 0x108650: vtx_count * 0x44), so that
  entry is a cleared spare node (the origin) when the model has more vertices than nodes, but lies past the block when
  every vertex is its own node: Super Arrow's cape of the podium set ("_1000": 66 vertices, 66 nodes) and Spade's
  capes of every set (144 and 72). For Super Arrow's podium cape its x and y are then the block's uncleared tail and
  its z the first word of the next heap cell's header, the `prev` link: on the console a console address, as a float
  of the order of 1e-38 (at most about 5e-38 for an address below 0x81800000), which the subtraction from the node's
  position absorbs: the corner lit like the rest of the cape.
- **seen:** in the port the heap cell's header holds 64-bit host pointers (src/game/dol/osalloc.h) and the arena is a
  block of the C library's heap, whose address changes with every run: the z is the low half of a pointer. When it reads
  as a float of 2^64 or more, the squared length overflows and `mathutil_vec_normalize_len` gives a zero normal; a large
  float of one sign turns the normal away: the corner gets the ambient light only (about 0.53 of its lit colour). Of 9
  runs (3 with the 0.8.1 build, 3 with a build of v0.8.0, the two sweep runs and the v0.8.0 sweep run) 3 showed the
  dark corner, 6 the lit one, with both builds alike (so older than 0.8.1): 9 to 1196 pixels a frame, up to 83 levels,
  one Gouraud triangle that peaks at the hem corner. The cape's outline is the same in every run: one vertex's light
  differs, not a position (the first wording of this entry, "the lower edge lies in one of two places", was wrong).
- **how sure:** against the original: the read, the allocation and the cell layout compared with its assembly, the
  vertex and node counts of every cape model read from the disc's models (only node 65 of Super Arrow's podium cape
  reads past its block in this scene). Shown with fixed arena addresses: without the fix the address 0x30000000000 (the
  low half of every pointer a small number, as a console address) gives the lit corner and 0x300E0000000 (a float of
  2^65 or more) the dark one, the same in two runs at each address (frames 74400 and 74540 byte for byte those of the
  lit and of the dark runs above), the sound identical; with the fix both addresses give the lit corner (frame 74400
  byte for byte the lit runs'), and the whole Silver Rat ending is identical under both (memory cards, frames, sound).
  Spade's capes (the commands of `scenario_gp_ending_34_magic_seagull`, frames every 1200): identical under both
  addresses with and without the fix (there the port read the next cell's size and padding, not a pointer); the fix
  changes one of its 70 frames, the Grand Prix's machine settings screen with Spade: 218 pixels of the cape's lower
  corner, by up to 93 levels.
- **evidence:** kept outside the repository (problems/P-920: the two sweep runs' frame 74400 and the v0.8.0 one, crops,
  the frames of four repeated runs, the comparison log, the repetition script and its results; the runs under the two
  arena addresses with and without the fix).
- **test:** `scenario_gp_ending_35_silver_rat_heap_same` (sweep tier): the Silver Rat ending run under the arena
  addresses 0x30000000000 and 0x300E0000000 (`scenario_gp_ending_35_silver_rat_heap_30000000000`, `_300E0000000`),
  the memory cards, the frames (every 1200) and the sound compared; without the fix its frame 74400 differs.
- **fix (0.8.1):** accessory.c `accessory_next_node`: where the node after the last one would lie past the node block
  (its index not below the model's vertex count), the origin, as a cleared spare node gives on every other cape and
  in substance what the console's tiny link word gives; the read stays the original's everywhere else, so every
  other cape is unchanged bit for bit. Spade's capes (every set) take the same path. The console's other 8 bytes there
  (x and y: whatever its heap held before) are not reproducible. Reads of this kind (past the end of an array or a heap
  block, as in P-301) get the out-of-bounds read audit of the game code before the clean-code work, which can run the
  whole sweep under two `FZGX_ARENA_AT` addresses to find them.
- **state:** ✅ fixed in c24b221.

### P-921

**OpenGL with a window: every race's countdown left about 20 MB more of the graphics driver's memory, never given
back (over a 60-minute session from its start level on, the Grand Prix +304 MB and story mode +790 MB; about +470 and
+1150 MB a game hour): the driver keeps memory for every host thread that ever ran, and the port started a new one for
every game thread.**

- **kind:** M (long-play growth: the process totals beyond their stated limits). Only OpenGL with a window: the
  program's own values (the C heap, the game's heaps, the renderer's and the sound's resources, handles, threads) stay
  within their thresholds, and Vulkan does not have it.
- **found:** 2026-11-13, build Project Zero 0.8.0 5345e12 (0.8.1 in the making), the long play's B4
  (tools/perf/longplay.py `--renderer opengl`, every session in a hidden window, `--window hidden`; virtual time,
  scale 1; an NVIDIA graphics card, the test PC): the Grand Prix and story sessions of 60 minutes and the Grand Prix
  with the graphics options.
- **reproduce:** `python -I tools/perf/longplay.py run --exe <ProjectZero> --data <data> --out <new folder> --sessions
  gp --minutes 20 --renderer opengl` (a hidden window, the default; about 7 minutes of machine time): report.txt,
  section 4, shows the private bytes rising; in mem.csv private_mb steps up by about 20 MB between the scene line of
  race state 40 (`SMD_GAME_RACE_START`, the countdown) and the next one (41, `SMD_GAME_RACE`, GO), at every race. With
  `--window none` (headless) it does not. Quicker (0.8.1, about 15 seconds): ctest `app_gl_countdown_memory`
  (tests/app/check_gl_countdown_memory.cmake: four race starts of a time attack retried three times, OpenGL in a hidden
  window without vertical sync, the memory log at every scene change).
- **expected:** the process totals rise at most 64 MB over a session (from its 15-minute level; a session shorter than
  75 minutes from a fifth of its length) and 8 MB over its last hour (docs/STATUS.md LP-01, LP-02), as on Vulkan,
  where the same sessions stay flat (every countdown +0.0..+0.1 MB).
- **seen:** OpenGL, 60 minutes in a hidden window (virtual time, as every long-play session but LP-03's): Grand Prix
  +304.2 MB over the session (16 countdowns, +18.3 MB each), story +789.8 MB (40 countdowns, +20.2 each), the Grand
  Prix with the graphics options +311.1 MB; the rerun of the two sessions gave the same (+304.5, +774.1). Attract (its
  demo races have no countdown) +14.6 and menus -2.9: within the limits. The rise is one private read-write
  reservation outside every process heap and module, committed further by 20-30 MB at each countdown (in the story
  hour to about 1 GB, then a second one). Grand Prix runs of 20 minutes, per countdown: headless (`--window none`) +0.2
  MB; the v0.8.0 program in a hidden window +17.7 (so older than 0.8.1: the long play of 0.8.0 ran OpenGL headless
  only); a hidden window with vertical sync on +15.4. In real time with vertical sync (60 frames a second) a
  countdown keeps about 26 MB (+23.9..+26.2, apart from the driver's lower steps of +6.7 and +9.0).
- **how sure:** the cause is measured, not only correlated. The game starts a thread for every frame of a race start:
  the gate panel's picture decoder (bg_common.c `bg_compo_dma_done`) runs `OSCreateThread` + `OSResumeThread` for
  every finished frame copy of the 420-frame start sequence, about 420 threads a race start (a counter in an
  experiment build: 400 to 425). The port ran each one on a new host thread (src/port/os/os.cpp `OSResumeThread`), and
  NVIDIA's OpenGL driver with its threaded optimization keeps about 60-70 KB for every host thread that ever ran in
  the process, also after it has ended: about 30 MB a race start, 25.7 of them between race states 40 and 41.
  Experiment builds (not kept): an empty host thread started and ended every frame grows the process by about 58 KB a
  thread in every game state, the menus included; with host threads used again nothing grows; turning the driver's
  threaded optimization off (synchronous debug output, `GL_DEBUG_OUTPUT_SYNCHRONOUS`, as `FZGX_GL_DEBUG=1` asks for)
  also takes the growth to 0, but costs about 30-50 % more CPU time on the game thread in every state (rejected);
  Vulkan runs, and headless OpenGL runs (no swaps there: the driver's threaded mode never starts), stay flat. The
  prediction from the threads matches the long play: per game hour the Grand Prix starts 15 races (about 6300 threads,
  446 MB predicted, +466..476 measured), story 39 (about 16400 threads, 1158 MB predicted, +1134..1157 measured); the
  sessions' +304.2 and +789.8 MB (seen) are their growth after the start level, about 43 game minutes with 10 and 27
  race starts. A debugger on a hidden-window run (lldb, a breakpoint on `NtAllocateVirtualMemory` for 1 MB or more)
  caught the larger commits into the growing reservation (1.1 to 4.7 MB, MEM_COMMIT, PAGE_READWRITE) all on one thread
  of the NVIDIA OpenGL driver (its own worker thread). The earlier reading of this entry, that the
  presenter thread (src/render/gl/gl_present.cpp) or the driver's processing of the countdown's draws kept the memory,
  was wrong: syncing the presenter after every swap only seemed to help in virtual time (at about 300 swaps a second);
  in real time it grows as before, and so does a run without the presenter thread. Measured in a window that is never
  shown (`FZGX_HIDDEN_WINDOW`); a shown window was not measured (it would open on the desktop), but it is made, composed
  and swapped the same way. One machine and driver (the test PC).
- **evidence:** kept outside the repository (problems/P-921: the reports and memory logs of B4's OpenGL sessions, the
  rerun and the classification runs, the countdown steps of every long-play run, the region steps and the
  reservation's sub-regions, the debugger's commits with their stacks, the scripts; problems/P-921/fix_v081: the
  fix's measurements and the long-play rerun).
- **test:** `app_gl_countdown_memory` (full tier, Windows): the private bytes at the fourth race start's GO less than
  30 MB above the first one's; without the fix +73.8 MB, with it -10.2 MB (it only catches a driver that keeps
  memory for every host thread). `sched` (quick, every machine): 100 game threads one after another start no new host
  thread, two alive at once use two, and a later one uses a waiting host thread again; without the fix 100 new host
  threads. `float_mode`, `float_mode_ieee`, `float_mode_daz` (quick): a game thread on a host thread used again starts
  with a new host thread's float state (MXCSR and the x87 control word) and then the console's float mode, whatever
  the game thread before it left; without that reset its rounding mode, flags and denormal bits carry over.
- **fix (0.8.1):** game threads run on host threads used again (src/port/os/sched.cpp `start_game_thread`): a host
  thread whose game thread has ended waits for the next game thread instead of ending, and resets its floating-point
  state (`fesetenv` and MXCSR) before each; a session starts 1-2 host threads for its game threads in all
  (`game_host_threads_started`). Measured one run at a time against the same program without the fix, OpenGL in a
  hidden window: in real time with vertical sync +23.9..+26.2 MB a countdown before, 0.0 after (with an occasional
  fall of 5.6-8.8 MB); the memory goes nowhere else (the address space, the working set, the GPU memory and the
  handles flat; one host thread more, the waiting one). In separate virtual-time runs with frame dumps and the sound
  written out (the script of `app_gl_countdown_memory`, four race starts in 7000 frames, and
  `grand_prix_retry_last.txt`, 9000 frames) the pictures and the sound are identical byte for byte on OpenGL and on
  Vulkan. In the real-time runs no cost was measurable (the countdown's frames 0.05-0.2 ms cheaper, as no thread starts
  there every frame; with an unlocked frame rate the time per in-between picture within the noise; an unlocked frame
  rate on OpenGL has a separate swing in race scenes, the title screen's demo race and the course view, P-922). The long
  play's sessions again (LP-02, 172e4ba, 60 minutes each in hidden windows, virtual time): every run exit 0 with no
  failing line and nothing of the program's own growing; the process totals on OpenGL in attract +18.4 MB, the Grand
  Prix +5.1, menus +0.3, story +9.6, the Grand Prix with the graphics options +4.4 (on Vulkan +0.6), against +14.6,
  +304.2, -2.9, +789.8 and +311.1 before; every race countdown on OpenGL between -27.6 and +0.9 MB (the Grand Prix's 16
  together -70.3, story's 40 -20.5).
- **state:** ✅ fixed in 172e4ba.

### P-922

**OpenGL with an unlocked frame rate: the process's private bytes rise by up to 1.4 GB during the title screen's demo
race and again by 0.2-0.5 GB in the first course's view before its countdown, and are given back after each (known
behaviour).**

- **kind:** M (the process totals: inside one scene up to 1.4 GB above their level, beyond the long play's 64 MB limit,
  and given back after it). Only OpenGL with an unlocked frame rate (docs/FRAMERATE.md); OpenGL at a fixed 60 frames a
  second does not have it; Vulkan with an unlocked frame rate rose +15..+19 MB over the demo race, but +147 MB in the
  course view in one of its two runs (given back at the countdown); the long play, which runs at a fixed 60, does not
  show it.
- **found:** 2026-11-16, the cost runs of P-921's fix with an unlocked frame rate (one run at a time, in real time,
  a window that is never shown): build Project Zero 0.8.0 d155cf0 (0.8.1 in the making), the same with the fix of
  P-921, and an experiment build that switches that fix on and off; an NVIDIA graphics card on the test PC, the
  frame pacer at the display's rate.
- **reproduce:** a save folder with a settings.ini of `[graphics]` `window_mode = windowed`, `window_width = 640`,
  `window_height = 480`, `internal_scale = 1`, `vsync = 0`; `FZGX_HIDDEN_WINDOW=1 ProjectZero --data <data> --save
  <that folder> --no-launcher --null-audio --renderer opengl --scale 1 --frame-rate unlocked --frame-limit 1000
  --frames 4800 --input tests/app/countdown_retry_loop.txt --mem-log <folder>/mem.csv --mem-every 1200` (real time,
  about 85 seconds): the title screen's demo race runs from frame 1447 (race state 41) to 2117 (the scene change after
  the script's START at frame 2100), the first course's view from frame 3510 (race state 39,
  `SMD_GAME_COURSE_VIEW`) to 4351 (40, the countdown); in mem.csv compare private_mb at the scene rows of frames 1447
  and 2117, and of 3510 and 4351.
- **expected:** the process totals stay near their level over these scenes, as with OpenGL at a fixed 60 (in eight
  runs +3..+18 MB over the demo race and -12..+0.5 MB over the course view) and with Vulkan and an unlocked frame rate
  over the demo race (+15 and +19 MB). (No behaviour of the original: the console has no unlocked frame rate.)
- **seen:** private_mb from 756-831 MB at frame 1447 to 899-2176 MB at frame 2117 in 12 runs: +95, +310, +369, +464,
  +480, +543, +558, +578, +653, +712, +768 and +1394 MB, a random size, the same with and without P-921's fix. The
  virtual private bytes follow; the working set and the C heap rise by only 4-70 and 14-42 MB, and the GPU memory
  stays flat. The memory comes back over the menus (at the time attack's course view, frame 3510, 787-832 MB again;
  one run 976). In the first course's view (race state 39, frames 3510-4351) it rises again by +218..+469 MB in all
  12 runs (OpenGL at a fixed 60: -12..+0.5 MB), and that is given back at the countdown (a step of -263..-391 MB).
- **how sure:** 12 OpenGL runs of three builds of the same code, two Vulkan runs and eight OpenGL runs at a fixed 60,
  each alone on the machine. The cause was not looked at (only the memory log's values were measured: memory
  committed in the process that the working set barely touches). Not compared with the v0.8.0 program; a shown
  window, other drivers and GPUs not measured. One machine and driver (the test PC).
- **evidence:** kept outside the repository (problems/P-922: the memory logs of the 14 runs with their commands and
  settings, the measuring notes).
- **test:** none (a real-time memory level with an unlocked frame rate; no deterministic test shows it).
- **state:** ❌ still not fixed (the memory is given back afterwards); recorded as known behaviour.

### P-950

**OpenGL with supersampling 4x, several runs at once: a run can end with a hang report at frame 2952 (the course
select), the graphics driver not returning from the frame's end for 10 s; alone the test passes (known behaviour).**

- **kind:** A (a hang report of the watchdog, exit code 124). Seen only while several OpenGL runs share the GPU (the
  full tier with `ctest -j 4`, a stress of four runs at once); older than 0.9.0 (the v0.8.1 program has it too); a
  player runs one game at a time.
- **found:** 2026-11-23, the full tier without the long tests (`ctest -L "^full$" -LE "^long$" -j 4`) of the window
  program in the making (build Project Zero 0.8.1 68de280, 0.9.0's first step): `scenario_edge_ssaa4_gl` ended with a
  hang report and `scenario_edge_ssaa4_gl_same` (its comparison, which needs both runs) did not run; the same test had
  passed in every full-tier run of 0.8.0 and 0.8.1.
- **reproduce:** the test's own run, four at the same time and again and again: `ProjectZero --data <data> --save
  <empty folder> --headless --virtual-time --frames 5000 --input tests/scenarios/edge_race.txt --dump <folder>/dump
  --dump-every 200 --dump-from 4200 --audio-out <folder>/audio.wav --renderer opengl --edge-smoothing ssaa4`; or
  `ctest -R "^scenario_edge_(msaa4|ssaa4)_gl(_again)?$" -j 4 --repeat until-fail:4`.
- **expected:** the run plays its 5000 frames and ends with exit code 0, as it does alone and as the same run on
  Vulkan does. (No behaviour of the original: the console has neither OpenGL nor supersampling.)
- **seen:** "hang: no new picture for 10.1 s (the last one was frame 2952); the game is not waiting for anything
  known", exit code 124; the main thread inside the OpenGL graphics driver (its DLL, `DrvPresentBuffers` or
  `SwitchToThread` on top) called from `GlBackend::end_of_frame` (src/render/gl/gl_device.cpp) at the present of frame
  2952, in the course select (`MD_SEL / SMD_SEL_COURSE`), before the race; every hang at that frame. The test and the
  two others of its group (`_again`, `_same`), run again two at a time without the other tests, passed. Stresses of
  the four OpenGL edge tests (`ctest -j 4 --repeat until-fail:4`): the window program hung once in its first round,
  then passed four rounds; the 0.9.0 build before the window change (a console program) passed four rounds. A stress
  of the test's run alone (6 rounds per pair of programs, each round two runs of each program at the same time, 12
  runs each): 1 hang in 12 runs of the console build and 0 in 12 of the window program; 2 hangs in 12 runs of the
  v0.8.1 program (da15cef) and 0 in 12 of the window program.
- **how sure:** 5 hangs in all (the full tier, the ctest stress, 3 in the 48 runs of the second stress), always at
  frame 2952, with the window program, the console build and the v0.8.1 program: 0.9.0's changes did not bring it.
  The cause inside the driver was not looked at, nor what the game draws at frame 2952. One machine and driver
  (the test PC).
- **evidence:** kept outside the repository (problems/P-950: the three hang reports of the second stress with their
  minidumps, session logs and output, its script and results, the logs of the full tier, of its rerun and of the
  ctest stresses).
- **test:** none (a flake under load: no deterministic test shows it; the test that found it passes alone and in most
  runs under load).
- **state:** ❌ still not fixed (a flake of the graphics driver under load); recorded as known behaviour. The test stays
  as it is: a hang report
  of `scenario_edge_ssaa4_gl` at frame 2952 while several OpenGL runs share the GPU is this problem (a hang at another
  frame, of another test, or of a run alone is not).

### P-970

**The in-game menu opened with a gamepad's Back + Start: the Start press reaches the game too, so in a race the game's
own pause screen opens behind the menu and is still there when the menu closes (known behaviour).**

- **kind:** U (the program's own controls). Only the gamepad combination: F1 and the Guide button (the Hotkeys page's
  other choice) are not mapped to a GameCube button, so the game never sees them. The other order (hold Start, then
  press Back) gives the game its Start press long before the combination is complete, every time.
- **found:** 2026-11-30, build Project Zero 0.9.0 f0c3dec, the hands-on checklist of 0.9.0 with a real gamepad (a
  standard gamepad, Windows 11): in a Time Attack race, Back + Start and then Start to close the menu, three times; the game's
  pause screen was there each time. A problem report made later in that session holds the game's input of those frames.
- **reproduce:** a gamepad, the default Hotkeys (Back + Start); a Time Attack race; hold Back and press Start: the
  in-game menu opens; close it with Start (or "Back to the game"): the game's pause screen (Continue, Retry, ...) is on
  the screen. F12 in that race: the report's input.txt has `START` in the frame the session log's `menu: open` line
  names.
- **expected:** what the program's documents said up to 0.9.0: the menu opens over the race and the race goes on when it
  closes. (No behaviour of the original: the console has no such menu; there Start opens the game's pause.)
- **seen:** in input.txt `3603 A START`, `3750 START` and `3932 START` (the buttons the game read; A is the held
  accelerator) in the frames of the three `menu: open` lines (frames 3603, 3750, 3932); the game's pause screen opened
  in each, the in-game menu after that frame's event pump. The Start that closed the menu did not reach the game (it is
  masked until let go, so it did not choose Continue in the game's pause).
- **how sure:** three of three in one session, and the input history of the problem report; the cause read in the code:
  the game reads the gamepads (`PADRead`, the input thread's newest state, src/port/pad/pad.cpp) right after the retrace
  wait, and the window's events, where the program sees the combination, are pumped before that wait (src/port/vi/vi.cpp
  `VIWaitForRetrace`, src/app/ui/game_menu.cpp): a Start pressed during the wait, most of a frame, reaches the game one
  frame before the menu opens. The mask at the resume (`pad::set_paused`) covers only buttons held then; it cannot take
  back a press the game has read. On other screens it acts like any Start press (from the code; not tried there).
- **evidence:** kept outside the repository (problems/P-970: the session log and the problem report of that session).
- **test:** none (when the press lands against the event pump decides it, so no deterministic test shows it; the in-game
  menu's tests open it with the development command `!menu`, which sends no gamepad input).
- **state:** ❌ still not fixed (kept as it is for now). A player who wants the menu without the game's pause
  opens it with F1, or chooses the Guide button on the Hotkeys page.

### P-971

**A sound device chosen by its name (Audio > Output device) and unplugged while the game runs: silence instead of the
default device, although the Audio page said "Not connected now: the default device plays instead."; plugged in
again, it stayed silent until another device and then it were chosen again in the menu.**

- **kind:** U (the program's own handling of sound devices). Only a device chosen by its name: "The system's default
  device" (the default setting) follows Windows' default device and its unplugging, as SDL moves a stream opened on
  the default by itself.
- **found:** 2026-11-30, build Project Zero 0.9.0 f0c3dec, the hands-on checklist of 0.9.0 (a USB sound device chosen
  by its name, unplugged during a race and plugged in again; Windows 11): the session log had
  `audio: playback device removed: ...` twice, 75 s later one `added` line, and no line saying where the sound played.
- **reproduce:** a USB or Bluetooth sound device: F1 > Audio > Output device: that device by its name, Back to the
  game; unplug it (or switch it off) during a race: silence; F1 > Audio says the default device plays; plug it in
  again and wait 10 s in the race: still silence. Without such a device: the fix's ctest `audio_device_switch` (SDL's
  silent dummy driver) fails in 9 checks when the fix's device check is left out.
- **expected:** what the Audio page says: while the chosen device is not connected the default device plays, and the
  chosen device plays again when it is connected (also one that was not connected when the game started). (No
  behaviour of the original: the console has one sound output.)
- **seen:** silence from the unplugging until the device was chosen again in the menu, also in the 52 s between its
  plugging in again and that choice; no underrun line meanwhile.
- **how sure:** one session; the cause read from the code and SDL's documentation: a stream opened on a device chosen
  by its name stays bound to that device when it goes (SDL moves only streams opened on the system's default device,
  SDL_audio.h "Logical audio devices"); the program only logged SDL's device events (src/app/diag.cpp) and opened the
  stream again only when the chosen name changed (src/port/audio/output.cpp `set_output_device`). A chosen device
  missing at the start and plugged in later stayed unused for the same reason (code reading; not seen).
- **evidence:** kept outside the repository (problems/P-971: the session log of that session and the check of its
  lines against the code).
- **test:** `audio_device_switch` (quick: SDL's silent dummy driver, a test list of the connected devices and SDL
  device events pushed as Windows sends them: the chosen device missing at the start and plugged in, unplugged with
  two events at once, another device coming, plugged in while the sound is paused, a device of that name that does
  not open, the system's default), `audio` (the choice of the device by its name: kept while connected, the last of
  two devices of one name, not a device that just failed to open, a name Windows changed is another device),
  `app_audio_device_follow` (full: a race in a window that is never shown, on the dummy driver, the device gone and
  back by the input script: the Audio page's line, the session log's lines, and the game state and the sound written
  out identical to the same race without the device's moves), `app_launcher_audio_notice` (quick: the launcher's
  Audio page with a device chosen by a name that is not connected). A real device can only be tried by hand.
- **fix (0.9.1):** SDL's playback device events set a flag (an event watch); at the end of every event pump of the
  game thread (the game's, the in-game menu's, the paused game's while its window is not in front)
  `audio::check_output_device` looks at the connected devices: the chosen device gone - the stream moves to the
  system's default device (which then follows Windows' default); a device with the chosen name connected - the
  stream moves to it. A move opens the new stream first (SDL opens it paused), destroys the old one, then starts the
  new one unless the game is paused; a chosen device that does not open leaves the default playing and is tried
  again (in 2 s, three times, then at the next device event). The Audio page says what plays; the session log has a
  line after every move (`audio: output device now ...`), its header and the problem report's state.txt say where the
  sound plays. A device that Windows names differently when it comes back (another USB port can change the number in
  its name) is another device: it is chosen again in the menu.
- **state:** ✅ fixed in 07ce8f9.

### P-980

**A move of the sound onto another device (the chosen device unplugged, plugged in again, or chosen in the menu) holds
the game thread while SDL opens the new device: one hitch of 40-290 ms, the longest on a USB sound device whose opening
takes a quarter of a second (known behaviour).**

- **kind:** D (cost: one slow frame per move). Only the moments the sound moves to another device; the sound itself
  and the frames between moves are not touched. Older than 0.9.1 for a choice in the menu (it opened the device in
  the same way, while the game was paused, so nothing showed); 0.9.1's following of an unplugged device brings the
  same opening into a running race.
- **found:** 2026-12-01, the real sound card runs of the fix of P-971 (Windows' own sound driver, WASAPI, a race in
  real time in a hidden window at volume 0; build Project Zero 0.9.0 with that fix, 0.9.1 in the making); seen again
  in the re-check of 0.9.1 (Project Zero 0.9.1 034a660, a wireless sound device chosen by name, unplugged
  and connected again during a race).
- **reproduce:** a sound device chosen by its name in F1 > Audio > Output device, then unplug it during a race (the
  sound moves to Windows' default device) and plug it in again (it moves back): the session log has `audio: output
  device now ...` and, at the same frame, a `slow frame:` line of the move's length, or a stall line naming
  `audio device switch (SDL)` with `WASAPI_OpenDevice` on the stack.
- **expected:** none from the original (the console has one sound output); a move without a visible hitch would need
  the new device opened away from the game thread.
- **seen:** onto a virtual playback device 42-43 ms; onto a USB sound device that is Windows' default 274-275 ms every
  time (slow-frame lines of 272-286 ms); in the re-check a move onto the default device 146 ms and back onto the
  wireless device 58-63 ms. The opening alone, measured apart (a paused stream, five times each): that USB device
  255-257 ms, an HD Audio device 20-29 ms, the virtual device 14-23 ms; closing a device about 21 ms.
  `SDL_OpenAudioDeviceStream` returns when the device is open, and the program calls it on the game thread
  (src/port/audio/output.cpp).
- **how sure:** measured on one PC (Windows 11, several playback devices); the cost is the
  device's own opening in Windows' sound driver, not the program's work around it.
- **evidence:** kept outside the repository (the sound-device fix's measuring notes and session logs, the re-check's
  session logs).
- **test:** none (only a real sound card has the opening time; SDL's dummy driver opens at once).
- **state:** ❌ still not fixed (a short hitch only when the sound moves onto such a device); recorded as known
  behaviour. A way to remove it, if it is ever wanted: open the new stream on a helper thread (SDL opens it paused) and
  switch to it at a later event pump of the game thread.

### P-1000

**A save of a GameCube or Dolphin whose checksum reads the same in both byte orders (about one file in 256), copied by
hand straight into a card folder, is taken for a Project Zero save: the program does not point to "Import .gci
files...", and the game reads the file in the wrong byte order. Importing the same file works.**

- **kind:** A (a memory card file the game cannot use, kept on the card as intact). This is only about a console file
  put into a card folder by hand. The import ("Import .gci files...", `--import-save`) is not affected. Emblems and
  replays are the same bytes in both formats, so a hand copy of one of them works as if it had been imported. Game
  data, a garage and a ghost do not.
- **found:** 2026-12-07, reading the code while the save import was made. The behaviour is older than 0.10.0: before
  it, the card layer read every file in the host's byte order. Such a file counted as intact then too, and the other
  console files were reported damaged. Seen in Project Zero 0.10.0 691e9bc.
- **reproduce:** make a console save with equal checksum bytes the way `test_palindromes`
  (tests/app/test_save_import.cpp) makes them. tests/app/save_import_console.h `gci_file(kind, "GFZE", name,
  version_of(kind), console_payload(kind, plain), true, 1)` changes two padding bytes until the checksum's two bytes
  are equal. `save_import_tool make` cannot be used because it always makes the bytes different. Good examples are a
  game data `f_zero.dat` and a ghost whose record says 600 frames. `save_import_tool check FILE` prints `intact` for
  such a file; a console file with different checksum bytes prints `console`. `save_import_tool import SAVE_DIR FILE`
  imports it. Copy the file into `<save folder>/card_a` in place of the port's file of the same name and start
  `ProjectZero --save <save folder> --data <data folder> --headless --virtual-time --frames 1200`. Before the fix the
  session log had no line `card: card_a: ... (it is a save of a GameCube or Dolphin ...)` and the file stayed (run in
  the test `scenario_ghost_from_card` with the fix taken out). The ghost's overrun: `save_import_tool set-frames
  NATIVE.gci 22530 OUT.gci` (a ghost of the port whose record says 22530 frames, as a console ghost of 600 frames read
  in the wrong order), copied into a card folder and chosen in a time attack ("Load Ghost"), ended in an access
  violation in `ghost_list_take_selection`; records of 0, 1 and 2 frames crashed in `ghost_load_cards` and
  `spline_make_table` or were raced with 2 frames.
- **expected:** the original gives no reference here, because a console reads its saves in its own byte order. For the
  other 255 files in 256, the card layer recognises a console file (`SaveCheck::kConsoleFile`). It puts the file's
  backup back, or moves the file aside as `<name>.bad`, and the message "Project Zero - GameCube / Dolphin save" says
  to import it (docs/INPUT_AND_SAVES.md "Importing GameCube / Dolphin saves").
- **seen:** from the code.
  - **Card check.** src/app/save_check.c `save_check_game_file` first reads the stored checksum in the host's byte
    order and calls the file intact when it matches. Only when that fails does it try a big-endian read, and a match
    there makes the file a console file. A checksum whose two bytes are equal matches both ways, so the file counts as
    intact. It stayed on the card with no log line and no message, and the game read it in the host's order.
  - **Game data.** The game's own load finds a card serial number that is not this card's: the file holds another
    card's number, read in the wrong order. The game reports the game data broken and offers to delete it (memcard.c
    `memcard_mode_load_update`, main_rel 0xB03CC).
  - **Garage.** The flag that marks a slot as holding a machine (0x80000000) is read as 0x00000080, so the game finds
    no machine there.
  - **Ghost.** The frame count is read in the wrong order. For most counts it becomes far too big: 600 becomes 22530.
    When that ghost is chosen for a race, the game copies that many 16-byte frames from a buffer of 1000 frames into
    another one with no bound (ghost.c `ghost_list_take_selection`, main_rel 0xEC910). The result was a read and a
    write far past two heap blocks. The race start's walk over the frames (ghost.c `ghost_load_cards`) also
    reads past them. A count whose byte-swapped value is 1000 or less stays inside both blocks.
  - **Emblems and replays** are read right.
- **how sure:** read from the code (save_check.c, the card layer's mount, memcard.c, ghost.c, customize.c) and from the
  import's tests. The hand copy itself was not run. The chance comes from the checksum: a CRC-16 has 65536 values, and
  256 of them have two equal bytes. Saves with different contents spread their checksums evenly over the values, so
  about one file in 256 is affected. A card with many ghosts, replays and emblems holds such a file more often.
  Since the fix, both sides were run: the card's check of such files in the save import test, and a hand-copied
  console ghost and over-long and too-short ghost records in a real start of the game (`scenario_ghost_from_card`).
- **evidence:** none kept outside the repository (the tests below reproduce it).
- **test:** `save_import` (its test_card_palindromes: made-up console game data, a ghost of 600 frames and a garage
  with equal checksum bytes are console saves, a mount moves them aside as `<name>.bad`; the port's own palindromic
  game data and ghost, emblems, replays and contents that cannot tell stay intact; every ghost frame count the game
  writes, 1 to 999, reads as the port's. Before the fix: 8 failed checks) and `scenario_ghost_from_card` (a ghost the
  game saved, written in the console's format with equal checksum bytes, is moved aside at the next start; ghosts whose
  record says 22530, 0, 1 or 2 frames are raced with 1000, 3, 3 and 3 frames. Before the fix: the console ghost
  stayed, 22530 and 0 and 1 crashed, 2 was raced with 2 frames). The import side stays covered by test_palindromes.
- **fix (0.11.0):** the card layer asks the import's rule (save_import.c `save_import_equal_checksum_order`, the same
  rule as the import: the game data's progress decrypted with its key read both ways, a ghost's frame count, the
  garage's machine flags) about a file whose two checksum bytes are equal. A console verdict makes it a GameCube /
  Dolphin save like any other: its backup is put back or it is moved aside as `<name>.bad`, and the message says to
  import it. Emblems and replays stay (the same bytes in both formats), and so does a file whose contents cannot tell
  (a ghost with one of a few frame counts, a garage without machines): the game reads it as a Project Zero save. The
  game's copy of a chosen ghost is bounded to 3..1000 frames (ghost.c `ghost_list_take_selection`; the original copies
  the count unchecked, main_rel 0xECCF0; fewer than 3 frames make the ghost's spline tables read and write past their
  blocks), so no card file makes it read or write past a block; a console ghost of 256 or 512 frames with equal
  checksum bytes cannot be told apart, stays, and is read as a 3-frame ghost.
- **state:** ✅ fixed in 58f4ed6.

### P-1020

**A sound slot without a machine (car 255) in a race: the race sound updates read the flags and the speed of machine
255, past the end of the car array, and counted its sound timers up past the end of their tables.**

- **kind:** C (sound). Nothing was heard differently in any test: the writes landed on other variables of the port
  (whatever the compiler placed after the timer tables), the reads on whatever the host's heap held past the cars.
- **found:** 2026-12-08, the checking build (docs/OUT_OF_BOUNDS.md) of Project Zero 0.10.0 with the 0.11.0 work
  (bce5df2), its quick tier read by tools/audit/triage.py: new sites in sound.c `sound_race_update` (reads and writes
  of `s_sound_car_hit_counts` and `s_sound_car_scrape_counts` with index 255), `sound_race_landing_update` (the same of
  `s_sound_car_landing_counts`) and car.c `car_get_flags` (a read in a free heap cell, from sound.c
  `sound_race_input_update`), in 19 tests with races (`scenario_grand_prix`, `scenario_time_attack_ghost`,
  `scenario_versus_2p`, `parity_state_log` and others).
- **reproduce:** build with `-DFZGX_SANITIZE=address` (docs/OUT_OF_BOUNDS.md "Building it"), run the quick tier and
  `python -I tools/audit/triage.py` on its logs; before the fix the sites above are listed as new. Without the checking
  build: `game_sound_no_car` with the fix taken out ends in an access violation in `car_get_flags`, and with only the
  reads fixed its timer checks fail.
- **expected:** as the original. A sound slot holds "no machine" (`SoundPlayer.car` = 0xFF) in the first frames after
  `sound_race_reset` (main_rel 0xA11EC) and when `camera_sound_update_cars` (main_rel 0x739C) gives an extra slot back
  because its machine went silent; the three updates (main_rel 0xA0978, 0xA3A1C and `sound_race_input_update`, which
  tests 0xFF only after the read) loop over the slots without testing it. The console indexes its `s8[30][2]` timer
  tables with 255: entry 255 lies 0x1FE bytes past each table's start in main.rel's .bss, on `s_sound_slider` bytes
  0x2E..0x2F (hit timer) and 0x6A..0x6B (scrape timer) and on bytes 2 and 3 of `s_camera_car_dist[16]` (the flag-0x10
  timer), and counts them up; traces of the original game's code show exactly these bytes counting. `car_get_flags(255)`
  and `car_get_speed(255)` (main_rel 0x864E8, 0x8652C) read the main heap 0x61BE0 bytes past the car array: whatever
  lies there, different per scene (0x82E67AC6, then 0x0DDD0DDD in a time attack on Split Oval; 0x3FD388DA in the
  Ruby cup's first race), with a tiny float as the speed.
- **seen:** the port's timer writes of car 255 landed on other variables of the port, and its reads past the car
  array on host heap data (a free heap cell in the checking build).
- **how sure:** the loops, the tables and their neighbours compared with the original's assembly and its symbol map;
  the bytes the console counts and its heap words seen in traces of the original game's code in the two races above.
  The console's heap word cannot be reproduced (the port's heap layout differs). In both traces every slot without a
  machine had volume 0, so the only sound the read decides (the effect 0xA9090800 / 0xA9090700 of
  `sound_race_landing_update`, which needs a volume, flag 0x10 and a speed above 5) could not play; with the fix the
  sound written out (`--audio-out`) and the pictures of every compared scenario are unchanged.
- **evidence:** none kept outside the repository (the test below reproduces it).
- **test:** `game_sound_no_car` (quick: the three updates with slots that hold no machine; the timers of car 255 land
  on the console's bytes of `s_sound_slider` and `s_camera_car_dist`, the slot's machine reads as flags 0 and speed 0,
  nothing else changes. With the fix taken out: an access violation in `car_get_flags`; with only the reads fixed: the
  timer checks fail).
- **fix (0.11.0):** the timers of car 255 go to the console's bytes (sound.c `sound_car_counter`, camera.c
  `camera_car_dist_orig_byte` for the camera's floats in the console's byte order), and the three callers take flags 0
  and speed 0 for car 255 instead of reading past the car array (car.c is unchanged). Only the rare effect above can
  differ from the console, which decides it by an arbitrary heap word.
- **state:** ✅ fixed in 07208a3.

## Observations

Things seen during the testing that are not problems (yet): computer-driven falls and destroyed machines (course, lap,
frame), and differences that still have to be checked against the original's code before they can be called a
problem.

| what | where | seen | next |
|---|---|---|---|
| The machine's shadow on the grid floor at the end of Grand Prix race 1 looks darker and larger than in the original game's picture of the same moment | race 1 of grand_prix.txt, the capture's store (frame 11097 natively, race frame 5879) | the race captures' comparison with the original: the same shot, the shadow under and behind the Blue Falcon darker and larger in the port's picture; the same in every race picture | **checked in November 2026: the comparison program's side, not a problem of the port (closed).** The game draws the shadow as a black quad whose alpha is the shadow texture's intensity (alpha test > 79), blended with (1 - destination alpha, destination alpha) (shadowmap.c `car_shadow_sprite_draw`, main_rel 0x571E8): it darkens the floor by the alpha the floor left in the EFB, and the course's grid model is drawn with the constant destination alpha 0x80 (background.c), so the shadow halves the grid's colour. The console writes the constant destination alpha also when blending is on (the hardware model of the Dolphin emulator, VideoCommon RenderState: with destination alpha the alpha blend writes the constant); the port does so (its Vulkan and OpenGL pipelines write the blend constant; until 0.8.1 only for a draw whose own alpha is 1, as the grid's is: P-860). The development tool's renderer (which runs the original game's code) writes the constant only when blending is off (a simplification its own shader states), so the blended grid keeps the source alpha and the shadow vanishes there and shows only on other floor. Measured on Grand Prix Ruby race 1 (`gp_ruby_mute_city`'s menus and race input, the game state identical in both programs for 1505 frames), race frame 1500 over the grid: no shadow in the original's picture; in ours 876 pixels under the machine darker (mean 0.64 of the original's brightness, the darkest tenth 0.52: the constant's one half), the floor beside it identical (median ratio 1.000). The comparison program stays unchanged. |
| Player 1 driven by the computer (`!autopilot`, the class's driving level) falls off or is knocked out in Grand Prix races (0.7.0, the Grand Prix runs; the race is raced again with a spare machine) | Screw Drive lap 1 (AX Novice, Fire Stingray); Undulation lap 1 and 2 (Diamond Expert and Novice, Fire Stingray); Double Branches lap 1 (Emerald Novice, Fire Stingray); Mobius Ring lap 1 (Sapphire Novice at full strength, Blue Falcon) and lap 3 (Sapphire Standard, Fire Stingray); Intersection lap 2 and Double Branches seven times in a row, lap 2 or 3 (Emerald Master, Golden Fox: GAME OVER in race 3); Split Oval lap 3, then lap 2 (Ruby Master at full strength, Fire Stingray: GAME OVER in race 2) | the session log's "race: P1 out of the race" lines (course, lap, race timer; the frames are in each run's log); every other race of these cups ended over the line | a computer-driven fall is not a problem by itself (the scripts use another machine). 0.8.1 (Double Branches with Golden Fox at the master level, the first to replay against the original): natively the fall comes back without the development commands, with the rivals at full strength: the Emerald cup on Master started at its third race (the race index `GameSettings.cup_race` pinned to 2 up to race frame 0, a harness change kept outside the repository; player 1 starts on place 1 of 30), the original's debug keys handing Golden Fox to the computer at race frame 480: "race: P1 out of the race: Golden Fox (machine 2), lap 3" (race timer 3'33"365); a practice race on Double Branches with 3 or 29 Master rivals (player 1 starting last) ends over the line (4th of 4 in 3'34"593, 27th of 30 in 3'40"382). Not compared with the original: the pin did not reach the original game's code, which chose the course (`game_course_intro_init`) with the race index still 0 and raced Cylinder Knot (course 15, the race index 2 at race frame 0): most likely `game_init` (which sets the index to 0) and the course choice run between the same two frame ticks of the harness there (not traced), while natively a tick comes between them. The computer drivers are the original's in every compared race (GP-25, GP-26, ST-16, the nine parity scenarios), so the fall is very likely the original's too (not shown). Replaying it needs the original's code to hold a value against the game's own store (a pin that follows the store) |
| The game's random seed (`g_rand_seed`; on Outer Space effect.c's own seed) differs from the original's in some frames of the parity sweep on seven courses, while every machine, course record, computer driver and camera stays the original's | the parity sweep (docs/TESTING.md "The sweep"): LIGHTNING Loop Cross, Half Pipe, Thunder Road and SAND OCEAN Lateral Shift (from race frame 30 / 2 / 21 / 4; one frame from the original's state only until race frame 577 / 585 / 957 / 292, then identical to the end); FIRE FIELD Undulation and Cylinder Knot (from race frame 1, in about one frame of five all race long); OUTER SPACE Meteor Stream (effect.c's seed from race frame 1, almost every frame) | the backgrounds draw a different number of random numbers in those frames: 6 apart (one lightning flash point or dust particle placed, bg_lig.c / bg_san.c), 3 (one rain drop placed, bg_common.c), 9 (one ember particle, spline.c `ember_update`), the meteors and sparks of Outer Space (bg_cas.c `bg_met`, effect.c's seed); nothing of the race uses these numbers (free running every compared race field is the original's, the seeds left out) | **checked in November 2026: the comparison's side, not a problem of the port.** The backgrounds run their update during race state 39 (before the countdown), which waits for the countdown's movie to load: 845 frames in the original game's code and 856 in ours (Loop Cross; a trace of the original's race state and of the Lightning background's timers), the loading speed of each program's clock (docs/TESTING.md "The race input"). Their particles and timers (the meteors' timer counts from the course load) are therefore in another state at race frame 0, where the comparison starts, and the harness neither logs nor aligns the backgrounds' work; on Lightning and Sand Ocean the particles placed before race frame 0 are all replaced after some hundred frames and the draws become the original's again, embers and meteors keep their offset. The sweep's digests of these seven scenarios leave the two seeds out (`"digest_ignore"` in tests/parity/sweep.json); a native option that holds race state 39 for the original's number of frames would align them (tool work, not planned). |
| One frame of Dragon Slope differs one frame from the original's state, although the race free running is the original's in every frame | the parity sweep's `practice_dragon_slope` (AEROPOLIS Dragon Slope, three Master rivals), race frame 11936, machine 1 | `--resync` only: machine 1's momentum, position, collision points and contact fields (`cars[1].steer_frame_momentum.x` -69.96 against -1.81, `input_steer` 0.0514 against 0) in that one frame; free running all 12601 frames are identical, and so are the comparison's digests | the comparison's side (the resync run writes the original's state over ours every frame, but not every byte of it: pointers and unlogged state stay ours); not a problem of the port. |
| Six computer machines do not finish Trident on Master | the parity sweep's `gp_diamond_master` (Grand Prix Diamond cup race 1, COSMO TERMINAL Trident, 30 machines, Master); the same in the original and in ours (identical races) | machine 1 stops on lap 1 (race frame 3678), 9 and 22 on lap 2 (6780, 9041), 6, 13 and 18 on lap 3 (12185, 12165, 12001); their course distance never grows again, and at the end (race frame 14300) their `Car.flags` have the no-controls and no-goal-check bits (`CAR_FLAG_NO_INPUT`, 0x08000000) | computer-driven falls or destroyed machines on Trident; nothing to check (the original does the same). |
| One computer machine does not finish Screw Drive on Expert | the parity sweep's `gp_ax_expert` (Grand Prix AX cup race 1, Screw Drive, 30 machines, Expert); the same in the original and in ours (identical races) | machine 20 stops on lap 2 at race frame 3237 (its course distance never grows again); at the end (race frame 6700) its `Car.flags` have the no-controls and no-goal-check bits (`CAR_FLAG_NO_INPUT`, 0x08000000) | a computer-driven fall or destroyed machine; nothing to check (the original does the same). |
| The game's random seed differs from the original's in the parity story sweep on four courses, and after player 1's machine explodes the camera's shake does too, while every machine, course record and computer driver stays the original's | the parity story sweep (docs/TESTING.md "The sweep"): chapter 2 (the canyon road, the Sand Ocean background: from race frame 1), chapter 5 (the power plant, the Lightning background: from 24), chapter 6 (the rainy night course, the Port Town background: from 1), chapter 8 on Normal and Very Hard (the lava cave, the ember background: from 1); the camera from race frame 4946 (chapter 2), 2643 (chapter 5) and 988 (chapter 6), and in chapter 6 the model detail level of one machine for 4 frames after it | the backgrounds draw `g_rand_seed` a different number of times (one dust particle 6 draws, a flash point 6, a rain drop 3, an ember 9); the lava cave's ember particles (state-log object `ember`) differ already at race frame 0; effect_car.c `effect_car_explode` shakes the camera in a random direction for a random time with four `g_rand_seed` draws, and the detail level follows the camera's distance; the resync run, which takes the original's cameras, shows only the seeds | **checked in November 2026: the comparison's side, not a problem of the port**, as the 0.7.0 sweep's seeds: race state 39 waits for the countdown's movie (356 polls in the original, 357-361 natively: each program's clock), so the backgrounds start race frame 0 in another state; the ember background is also set up again by the race start (`game_start_race` -> `game_reset_race` -> `stage_restart` -> `bg_init`) in the frame before race frame 0, from a seed the other backgrounds advanced differently. The story digests leave the seeds (and `ember`) out, and those of chapters 5 and 6 end before the explosion. |
| Race frame 0 of three story missions holds values that each program computed with its own clock | the parity story sweep: chapter 4 (`car_lod[0]` 2 against 0), chapter 7 (`car_lod[0]`, and `cpu[17].accel` 1 against 0), chapter 6 (`cars[1].body_mtx[1][3]`, 71 units in the last place) | only race frame 0, free running and one frame from the original's state; every later frame identical | **checked: the comparison's side.** Race frame 0's state is what the frame before the alignment left: the model detail levels come from each program's measured draw times (`car_lod_cost` is pinned from race frame 0 on), a rival's throttle from its start delay drawn with the clock's seed (set back to "not drawn" at race frame 0, `cpu_start_delay_N`), a moving machine's hover bob from the frame counter (set at race frame 0). These digests begin at race frame 1 (`"digest_from"`). |
| Story chapter 9 on Normal: after the race result the states come 15 race frames later in ours | the parity story sweep's `story_chapter9` (MISSION CLEAR), from race frame 9509 | the load after the race result takes longer natively (each program's clock); with that shift of 15 race frames the remaining 279 frames are identical, through the story's result and the first-clear rewards | **checked in November 2026: the comparison's side** (the frames spent loading depend on each program's clock, docs/TESTING.md "The race input"). |
| Player 1 driven by the computer is knocked out or falls in five story missions (the parity story sweep: the computer drives player 1 from race frame 480; identical in both programs) | chapter 2 (crushed under a boulder, race frame 4886), chapter 3 (lap 3, 5537), chapter 4 (3697), chapter 5 (about 2583; the computer has no driving lines there), chapter 6 (988) | `Car.flags` 0x08000000 (no goal check) on machine 0 at those race frames; the rivals race on; a machine the computer drives never ends the mission | a computer-driven fall or knock-out; nothing to check (the original does the same). |
| The renderer keeps more EFB copies in some story chapters than in others (a long-play flag of the story session, known before 0.8.0's long play; not growth) | long play, the story session (tools/perf/longplay.py: the nine chapters on Normal one after the other, again and again) | the memory log's EFB copies kept (`efb_copies`) at each GO: 30 at the title's attract race, 34-66 in chapters 1-5, 91-93 in chapter 6, 62-69 after it, 66-80 in the second loop's first chapters (a story session, Vulkan); longplay_report flagged "EFB copies kept 30 -> 91" in a 20-minute OpenGL story session, with the same values in a Vulkan run of the same session | a copy the game makes again to the same destination with the same size reuses its texture; a chapter with more copy destinations keeps more of them, and the count falls again in the next chapters. A flag of EFB copies kept up to 128 in the story session is this one (0.8.0: chapter 6 91, then 121 each round, the most 128); a higher value is new. 0.8.0's long play (the story session of 180 minutes on Vulkan, 60 minutes on OpenGL): each chapter's count rises over the first two rounds of the nine chapters and then repeats exactly every round (chapter 6 at its GO: 91, 121, 121, ...; the most, 128, at the same moment of every round), and the report flags nothing |
| The free space of the Grand Prix's scene heaps falls over a cup's races and comes back at the next cup (a long-play flag of the Grand Prix session, known before 0.8.0's long play; not growth) | long play, the Grand Prix session (tools/perf/longplay.py: the AX cup on Novice, cup after cup) | the memory log's scene heaps free (`scene_free_kb`) at each GO of a cup: 244763, 244156, 243299, 243157, 243424 KB over its five races (-1.3 MB), then 244648 at the next cup's first race; every cup of the 3-hour session of 2026-10-26 repeats this fall, its first race between 244648 and 244952 KB with no trend from cup to cup (Vulkan); longplay_report flagged "scene heaps free -1.3 MB over the first five courses" in the 20-minute OpenGL Grand Prix session of 2026-10-28 (one cup), with the same values in Vulkan | the game's own use of its scene heaps by course (each course's objects), back to the same level at every cup's start: not a leak. A flag of up to -1.6 MB within a cup is this one (0.8.0's B3: the Emerald cup's five courses in a 25-minute one-cup session, first visits, -1.6 MB; B3b with the courses repeated: flat); a fall that goes on from cup to cup, or a larger one, is new |
| The C heap rises once by about 35 MB when the stall catcher names a stack for the first time (a long-play flag of a real-time session, 0.8.1; not growth) | long play, the Grand Prix session in real time (tools/perf/longplay.py `--realtime`, B5 of 0.8.1, a hidden window, the region files every 6000 frames) | "heap allocated MB 302 -> 341.1 GROWS": one step of +35.4 MB between frames 174000 and 174061 (84 blocks of 24240 bytes and about 40 of 300-850 KB), flat before and after; at frame 174008 the session's only stall line with a stack ("the game thread is in no marked call ... it computes"; the frame before took 282.5 ms: the frame dump, the region file and the heap walk of frame 174000 at a race result); the other 101 stall lines are loading pauses without a stack. The rerun of the session had no stall line with a stack and nothing grew (+0.2 MB) | the stall catcher makes its symbolizer at its first named stack and keeps it (src/app/stall_stack.cpp, crash_util.cpp: SymInitialize with every module's symbols): a one-off load by design, not a leak. A step of about this size at a session's first named stack is this one; a second step, or one without a named stack, is new |
