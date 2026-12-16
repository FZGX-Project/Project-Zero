# Reads and writes past the end of an object: the checking build

The decompiled game sometimes reads (and in a few places writes) past the end of an array or a heap block, or reads a
block it has already given back, as the original does. On the console the bytes there are whatever the console's memory
holds at that address: the next variable, a heap cell header, the rest of a block used earlier. Natively the same read
finds other bytes (another variable, a host pointer, the port's own data), so the game can behave differently from the
original there, sometimes differently from one run to the next (docs/PROBLEMS.md P-301, P-920).

The checking build finds such reads and writes while the game runs. It is a development tool: it is never shipped, and
the release build is not changed by it (the same compiler flags; the hooks it uses are empty there).

## Building it

The checking build needs clang (the llvm-mingw toolchain of docs/BUILDING.md). Use a build folder of its own:

```
cmake -S . -B build/checking -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_C_COMPILER=clang \
      -DCMAKE_CXX_COMPILER=clang++ -DFZGX_SANITIZE=address
cmake --build build/checking
```

`FZGX_SANITIZE=address` (top CMakeLists.txt) compiles everything with

- the address sanitizer (`-fsanitize=address`), which keeps a "shadow" of the memory and reports a read or a write of
  bytes that are not part of an object;
- the array-bounds check (`-fsanitize=array-bounds`), which reports an index past the declared size of an array, also
  of an array inside a struct (`-fstrict-flex-arrays=1`: only `[0]`, `[1]` and `[]` count as open-ended);
- `-fsanitize-recover` for both: a report does not stop the program, so one run finds every site it passes;
- frame pointers and DWARF debug information, so that the reports name functions, files and lines.

On Windows every program of the build gets the sanitizer's runtime `libclang_rt.asan_dynamic-x86_64.dll` next to it.
The checked program is slower and needs more memory (the shadow): `title_to_race` for 14000 frames with `--headless
--virtual-time` takes about 52 s and 640 MB at most against 18 s and 270 MB, the quick tier at `-j 4` about 6 minutes
against about 4.

What the checking build changes besides the checks, each needed for it to play the same game:

- the menu modules' statics (src/game/<module>/, dol/modules.c) get no red zones (`-mllvm -asan-globals=0`,
  src/game/CMakeLists.txt): with them the sanitizer would move the initialised statics out of the module's own section
  and every module load would keep the last load's values;
- the game's heap allocator (src/game/dol/osalloc.c) calls the heap guard (below);
- the port's own reads of game memory that are deliberate are not checked: the renderer's check whether the game
  overwrote an EFB copy (src/render/gx/gx_texture.cpp, it hashes memory the game may have freed) and the heap
  statistics of `--mem-log` (src/app/dev_memory.c, it walks the cell headers).

A run of the checking build plays the same game as the release build: `title_to_race` with `--headless
--virtual-time` for 14000 frames gives the same pictures, memory card files and output (but
folder names and times) with both programs.

## The heap guard and FZGX_DEV_HEAP_GUARD

The game's heaps are one big host allocation, so the address sanitizer alone cannot tell a heap block from its
neighbours. The heap guard (src/port/os/heap_guard.h, .c) tells it: when a heap is made, all of it is poisoned (not to
be touched); a block handed out is unpoisoned for the size the game asked for; a block given back is poisoned again. A
read or a write of a cell header, of a free cell or of a block's tail (from the size asked for to the end of its cell,
which is rounded to 32 bytes) is then reported, and the guard adds a line after the sanitizer's report:

```
[heap-guard] frame 4345 pc 0x7ff6... READ size 4, heap 2 (innermost), allocated cell 0x... (size 0x6e0, request 0x6c0):
block offset +1728; 8 bytes: e0 06 00 00 00 00 00 00
```

frame is the game's frame counter, heap the innermost heap that holds the address (a heap made inside a block of
another heap is the inner one), the cell and its size, the size the game asked for, where the access lies from the
block's start (negative: in the cell's header) and the 8 bytes there in this run, the port's value. The guard keeps the
sizes asked for in a table of its own: the heaps hold the same bytes as in the release build.

The development switch `FZGX_DEV_HEAP_GUARD` (docs/SETTINGS.md "Development switches") chooses what is poisoned:
`2` (the default) cell headers, free cells and tails; `1` headers and free cells only; `0` nothing.

## Running it

The tests: `ctest --test-dir build/checking -L "^quick$" -LE "^no_sanitizer$" -j 4` (with `FZGX_DATA` set, as for the
release build). In the checking build (tests/cmake/v0110_sanitize.cmake) every test's time limit is three times the
release build's, and every test passes the sanitizers' options to the programs it starts: go on after a report, no
leak check, the reports into `build/checking/sanitizer_logs/<test>.<process id>`. The label `no_sanitizer` marks the
tests that cannot pass there: the crash reports (the sanitizer takes the deliberate crash itself), the play folder (the
program needs the sanitizer's DLL, which is no part of a release) and the Silver Rat heap tests at fixed arena addresses
(the sanitizer's shadow memory takes those addresses). The test `sanitizer_heap_selftest` (only in the checking build)
checks the heap guard's reports in an arena of its own.

The program by hand (Git Bash): the same options in the environment, the log path in single quotes (a drive letter's
colon would end the value otherwise), e.g.

```
ASAN_OPTIONS="halt_on_error=0 detect_leaks=0 log_path='runs/one/asan'" \
UBSAN_OPTIONS="halt_on_error=0 print_stacktrace=1 log_path='runs/one/asan'" \
build/checking/src/app/ProjectZero.exe --data <data folder> --save runs/one/save --headless --virtual-time \
    --frames 14000 --input tests/scenarios/title_to_race.txt
```

Without `log_path` the reports go to standard error.

## Reading the reports: tools/audit/triage.py

```
python -I tools/audit/triage.py build/checking/sanitizer_logs [more folders] [--new-only]
```

prints one line per site (the kind, the access and the first source line in the project's code), sorted by file and
line, then `triage: N sites, M known, K new`:

```
known index - - src/game/main/car.c:1981 car_input_strafe_direct caller - | index -1 out of bounds for type
    'PadControlF[4]' (aka 'struct PadControlF[4]') | tests 21: ... | frame - | bytes -
```

- known or NEW: known when the site is in the table below, or when its source line or one of the five lines above it
  carries an `OOB-<number>` tag;
- the kind: the address sanitizer's (`global-buffer-overflow`: past a static; `use-after-poison`: a heap cell header,
  free cell or tail; `heap-buffer-overflow`: past one of the port's own C allocations; ...), `index` for the
  array-bounds check, or `hw-read` when the port's code (src/port, src/render) read memory the game handed it: the
  site is then the game's call below it;
- the access and its size (READ or WRITE; `-` for an index report);
- the function, and for a site in a helper (dol/mathutil.c and the like) or in the port's code the game function below
  it (`caller`);
- what was hit: the static next to the address, the array type of an index report, or the heap guard's heap, cell,
  request and block offset;
- the tests whose runs reported it, the first frame and the 8 bytes from the heap guard's line.

A site the sanitizer reports is not yet a problem: whether the value read matters, and what the console reads there,
needs a look at the original (docs/TESTING.md). A WRITE past an object is always worth a look: the console overwrites
its neighbour there, the port another one.

## What each tool sees, and what it cannot see

| reads and writes ... | seen by |
|---|---|
| past a static of main.dol, main.rel or the port (a red zone after each static) | the address sanitizer |
| past a direct subscript of an array whose size is declared, also an array inside a struct and the menu modules' statics | the array-bounds check |
| in a heap cell header, a free heap cell, a block's tail past its request | the address sanitizer with the heap guard |
| past the port's own C allocations (malloc, new) and stack arrays, after they were freed | the address sanitizer |

Not seen:

- an index through a pointer that stays inside the same object or heap block (`p[i]` into the next member, or into the
  next element of a table in the same block);
- reads past the menu modules' statics through a pointer (they have no red zones);
- the bytes past a file's end in a DVD read buffer: the port fills them with zeros where the console reads the disc's
  following bytes (no guard for them);
- the alignment tail of the arena's bump allocations (OSAllocFromArenaLo / Hi) and the statics of a menu module that is
  not loaded (on the console a freed heap block): no guard for them either;
- code no test runs;
- whether a reported read changes anything: the checking build says where, not what the console reads there.

## Sites the checking build reports today

Reads the quick tier of the checking build reports and that are not changed (the original reads the same bytes on the
console; what the console's bytes are was not looked at). Each site carries its tag as a comment on the reading line (or
on the line of the call it continues), so it stays known for triage.py when lines above it move; the table names the
tags, not line numbers.

| site | function | what | note |
|---|---|---|---|
| `OOB-1`, `OOB-2` in src/game/main/car.c | car_input_strafe_direct | index -1 of `g_pad_control_f[4]` and `g_pad_control[4]` (the car's pad number is -1) | reads the 4-byte neighbour before each table |
| `OOB-3`, `OOB-4` in src/game/main/bg_lig.c | bg_lig_flash_update | index 5 of an `s32[5]` and an `f32[5]` | reads the next member |
| `OOB-5` in src/game/main/replay.c | replay_record_update | index 4 of a `u8[4]` | reads the next member |
| `OOB-6` in src/game/customize/customize.c | customize_edit_model_create | index -25 of `g_customize_part_disps` (`SelMachineDisp[25]`) when the garage machine's parts are copied | a menu module static: no red zones, what is read was not looked at |
| `OOB-7` in src/game/dol/gxutil.c | gxutil_set_num_chans (from ptclput_draw) | `hw-read`: the renderer hashes a texture of the draw before (src/render/gx/gx_texture.cpp resolve_textures) whose image lies in a free heap cell | scenario_story_chapter5 only, frame 3205 |

### Reads found by reading the code

Reads past an object that the table above does not list: found by reading the code, compared with the original's code
and kept as the original (what the console reads there was not looked at).

| function | what | note |
|---|---|---|
| camera_get_zoom and camera_is_chase_view (src/game/main/camera.c), given `Car.camera_index` as a `u8` | a machine that no screen follows has `camera_index` -1, so the view is 255: `s_game_cameras[255].zoom` and `.kind`, past the CAMERA_GAME_NUM (4) game cameras of their heap block | without a test for -1: effect_car_collide, effect_car_bomb_hit and effect_car_hit_update (camera_get_zoom: whether effect_car_hit_flash runs), effect_repair_init and effect_repair_update (both: the repair effect's colour, and EFFECT_FLAG_HOLD in the init), car_get_alpha and burner_get_camera_fade (camera_is_chase_view only: their test against the current view keeps the rest from running); effect_arc_draw, effect_flare_update, effect_break_ball_update, effect_car_boost_arcs and effect_car_boost_flame test for -1 first |
