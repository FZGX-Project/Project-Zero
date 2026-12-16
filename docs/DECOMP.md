# Decompiling a unit - the procedure

Every game function is decompiled (4813 of 4813, docs/progress.csv) and compiles; no stand-in is left. This file is
the procedure by which a decompiled function is reviewed or fixed against the original's assembly, and the reference
for the tools and the console idioms that work needs. Making a file clean (names, comments, named constants) follows
docs/CODING.md "Clean code" and its proof that the machine code stays the same.

Read `docs/CODING.md` first. The steps below let several people work on different units at the same time and the
results fit together.

## Inputs (all outside the repository - derived from the game, read them, never commit them)

Work folder `<work>`, a private folder outside the repository (paths below are relative to it):

| what | where |
|---|---|
| work package for a unit (functions, sizes, which ran during a real play session and when, callers/callees, owned data) | `packages/<module>__<unit>.md` - regenerate with `python -I tools/decomp/decomp.py package <work> <module> <unit>` |
| m2c first draft of each function, known names applied | `drafts_named/<module>/<symbol>.c` |
| assembly of a function (the ground truth) | `python -I tools/decomp/showfn.py <work>/dtk/out <symbol> [...]` |
| initial values of data | `dtk/out/<module>/asm/auto_*_data.s`, `_rodata.s` (DOL: `dtk/out/asm/`), search `.obj <symbol>` |
| every function | `funcdb.csv` (module, address, size, symbol, name, unit, class) |
| units, data ownership, dependencies | `unitdb/units.csv`, `unitdb/data.csv`, `unitdb/unit_deps.csv` |
| functions that ran in a scripted session (boot, menus, a race) | `coverage_session1.csv` |
| library functions the game calls | `api_surface.csv` and the repo's `docs/api/api_surface.csv` |
| a data object as words / floats / pointers / strings (ASCII and Shift-JIS, C-escaped) | `python -I tools/decomp/dataobj.py <work> <module> <symbol>` (`<symbol>+0x6B0`: the object a pool access `0x6b0(rN)` really reads; `<work> --selftest` checks the decoder against the dtk .o files) |
| who calls / references / points at a symbol (all modules) | `python -I tools/decomp/xref.py <work> <symbol> [...]` |

Module names: `main` (main.dol, code goes to `src/game/dol/`), `main_rel` (the main program,
`src/game/main/`), menu modules `title`, `sel`, `story`, `customize`, `option`, `profile`, `replay`,
`interview`, `pilotpoint`, `winning`, `car_colchg`, `movie` (`src/game/<module>/`).

Reading references (never copy code): the reference decompilation rayanht/fzgx, a local clone
(names, structure knowledge), the Dolphin emulator's source (SDK semantics).

## Output

What a unit consists of (every unit has all of it now; a review or fix keeps it so):

1. `src/game/<dir>/<unit>.c` - every function of the unit, in address order, each preceded by
   `/* @orig <module> 0x<address> */` (address as in funcdb, e.g. `/* @orig main_rel 0x0004A00C */`).
   This marker ties the function to the original's assembly; the tools count and find functions by
   it. Include order: `"game.h"`, the unit's own header, then the headers of other units it uses
   (clang-format is configured not to reorder includes). Helpers in game.h: `ppc_cntlzw`,
   `GAME_PANIC_AT(file, line, msg)` (asserts must keep the original file name string and line number),
   `read_be_*`.
2. `src/game/<dir>/<unit>.h` - include guard `FZGX_<DIR>_<UNIT>_H`, then
   `#define UNIT_<module>_<unit>` (a marker of the unit's own header; no code tests it), the
   unit's types, its public functions (called from other units or through pointers), its public
   globals (`extern`).
3. `tools/decomp/names/units/<module>__<unit>.csv` (`module,symbol,name`): every function and
   global you gave a name. Names: functions `snake_case` with a subsystem prefix
   (`camera_update`, `sound_play_se`), keep original names the game reveals (strings, asserts);
   types `CamelCase`; globals `g_snake_case`, file-static `s_snake_case`; constants `UPPER_CASE`. The full naming,
   comment and constant rules of a clean file are docs/CODING.md "Clean code".
4. A short report with the change: functions changed, names, types added or changed in other
   units' headers, open questions, anything left as `PORT TODO` (with its `ALLOWED` entry, see Rules).

## Rules

- **Complete and faithful.** Every function of the unit, including debug and unused ones. The
  result must behave exactly like the assembly: same control flow, arithmetic, signedness,
  `float` vs `double`, evaluation order of side effects, loop bounds, early returns, call
  arguments. The m2c draft is only a hint and is often wrong (pointer arithmetic, signedness,
  merged variables, missing casts) - check against the assembly whenever in doubt. No `M2C_*`
  macros or `?` types remain.
- **Types.** No raw offsets (`*(s32*)(p + 0x14)`): define structures. Give every field an
  original-offset comment `/* 0x14 */` (the offset in the console layout, relative to the structure itself: a
  structure that sits inside a bigger block says so in its own comment, e.g. "console g_lc_work + 0x30"; several
  fields on one line carry the offset of the first). ctest `parity_layout_lint` (`tools/test/state_log.py lint --all`)
  checks every such comment against clang's console layout, with the SDK's objects (GXTexObj, DVDFileInfo, OSThread,
  ...) at their console sizes (`FZGX_CONSOLE_LAYOUT`); a port-only field goes after the console fields. Unknown fields are
  `unk_14`. Pointers are typed pointers. Arrays and strides use `sizeof`/indexing, never byte
  arithmetic. Big static blocks that the code addresses as "base + offset" are several separate
  variables or one struct - split them into what they really are.
- **Shared types / other units' headers.** A type belongs in the header of the unit that owns it
  (allocates or manages it). If you need a type, prototype or global of another unit and its header
  is missing or incomplete, add it there **under the lock protocol**: `mkdir src/game/.locks/<unit>.lock`
  (if that fails someone else holds it: wait a few seconds, retry), edit, run the syntax check on
  that header, `rmdir` the lock. Never delete or rename what others added; extend, and report the
  change. Do not change other units' `.c` files.
- **Calls to other units' functions** go through the callee's own header: every game function is
  decompiled and declared there. If that prototype is wrong, correct it in the callee's header (under
  the lock protocol) and report it. Only the owning unit's own header ever declares its functions.
- **Globals** are declared `extern` with their real type in their unit's header
  (`src/game/<dir>/<unit>.h`; the main.dol globals that main.rel's main loop and the menu modules share
  in `dol/main_data.h`) and defined once, in their unit's `.c` file with their real initial values. The zero-initialised globals
  that no function file defines are kept in two data files: `src/game/dol/main_data.c` (main.dol's
  `.sbss`) and `src/game/main/rel_data.c` (main.rel's `.bss`); never put such a global into a menu
  module's folder (a menu module's statics start again at every load, docs/ARCHITECTURE.md "Menu
  modules"). Register every name in your names csv.
- **Wrong unit attribution.** If a function clearly belongs to a different source file than funcdb
  says (it only touches that file's data, its assert strings name that file, ...), add a line to
  `tools/decomp/unit_overrides.csv` (`module,symbol,unit,reason`) and report it; decompile it
  in the right unit only if that unit is yours.
- **Data.** Define the globals your unit owns (see the package; ownership is a heuristic - if a
  symbol clearly belongs elsewhere, say so) with initial values from the data asm: numbers as
  numbers, floats as `f` literals, strings as string literals, pointers as `&symbol`/function
  names, tables as typed arrays of structs. Constants loaded from `.rodata` become literals in code.
- **64-bit, endianness, hardware.** No pointer <-> integer casts except through `uintptr_t` where
  truly needed. Data read from disc files is big-endian: parse it with `read_be_*` (game.h) or with
  a loader that builds native structures; never cast file bytes to a structure containing
  pointers. Console-only things become port calls: `0xE0000000` (locked cache) -> `LCGetBase()`,
  `0x8000xxxx` low-memory globals and hardware registers -> the matching SDK/port API, page-table
  setup -> plain allocation. Mark every deliberate deviation with `PORT_NOTE("...")` or a
  `/* port: ... */` comment. Things that need a bigger design decision: `/* PORT TODO(<topic>): ... */`,
  but only together with an entry in `tools/check_port_todos.py` `ALLOWED` (file, topic, number of lines) and
  its reason: since 0.5.0 every older PORT TODO is fixed or turned into an explained `/* port: ... */` note, and
  the quick ctest `repo_port_todos` fails on any PORT TODO in src/ and include/ that the list does not name
  (and on a listed one that is gone). Prefer solving it, or a `/* port: ... */` note that says what the port
  does instead and why that is enough; leave a PORT TODO only for work that is planned, and say so in your report.
- **Check.** With the toolchain on PATH, `python -I tools/decomp/decomp.py check <work> src/game/<dir>/<unit>.c`
  must pass with no warnings in your files. When several people work at the same time, leave the CMake builds to
  the integration step.
- **Commit after the integration step** has checked all changed units together (below).

## Console idioms and what they become

| in the assembly / draft | in the port |
|---|---|
| stores to `0xCC008000` (write-gather pipe) of floats/ints after `GXBegin` | the inlined GX immediate-mode calls: `GXPosition3f32`, `GXPosition2f32`, `GXNormal3f32`, `GXColor1u32`/`GXColor4u8`, `GXTexCoord2f32`, `GXPosition1x16`/`1x8` (indices), ... chosen by the vertex descriptor active at that point |
| byte `0x61` + word to `0xCC008000` | an inlined BP register write: find the GX API call with that effect (e.g. TEV, blend, scissor, z mode) and call it |
| byte `0x10` + word + data to `0xCC008000` | an inlined XF load (matrix/viewport/light): `GXLoadPosMtxImm`, `GXLoadNrmMtxImm`, `GXLoadTexMtxImm`, ... |
| byte `0x08` + reg + word | an inlined CP register write (vertex attribute format/arrays): `GXSetVtxAttrFmt`, `GXSetArray` |
| other `0xCC00xxxx` registers (VI, PI, DSP, AI, EXI, MI) | the SDK/port API with that effect; if there is none, describe it in a `/* PORT TODO(hw): ... */` with its `ALLOWED` entry (see "64-bit, endianness, hardware" above) |
| `0xE0000000`-based addresses (locked cache scratch) | `LCGetBase()` + offset into a typed scratch struct; `LCLoadBlocks`/`LCStoreBlocks` stay calls |
| `0x80000000`-`0x80003FFF` low-memory OS globals | the OS API (`OSGetPhysicalMemSize()`, `OS_BUS_CLOCK`, `OSGetConsoleSimulatedMemSize()`, ...) |
| uncached mirrors `0xC0000000 | addr`, `0x40000000 | addr`, physical addresses | the plain pointer |
| `mfmsr/mtmsr`, `mtsr/mtsrin/mtsdr1` (page tables), BAT, HID, `mtspr` GQR setup, `sync/isync/eieio`, `dcbf/dcbi/dcbst/icbi` | nothing (remove; note in a comment), except `dcbz` which zeroes 32 bytes (`memset`) |
| page-table mapped addresses (`0x2380xxxx`, set up by `mmu.c`) | an ordinary allocation / pointer to the block that was mapped there |
| `psq_l`/`psq_st` (paired-single quantized loads/stores) | explicit conversions using the scale/type the game programmed into that GQR (u8/s8/u16/s16 with 2^-n scale, or f32); paired-single math -> two scalar float operations |
| `frsqrte`, `fres` estimates (and `ps_rsqrte`, `ps_res`) | `ppc_frsqrte(x)`, `ppc_fres(x)` of game.h: the console's estimates (a double); a single-precision multiply that takes one as an operand is `ppc_fmuls_d` (docs/CODING.md "Floats") |
| hand-written sqrt that tests FPSCR result flags (`mcrfs`) | `mathutil_sqrt` / `mathutil_rsqrt` (dol/mathutil.h: the console's results); MSL's inline `sqrt` (frsqrte and four double Newton steps) is `ppc_msl_sqrt` |
| `bl` to MSL's `rand` (main.dol 0x80082908) or `qsort` (0x8008279C) | `msl_rand()` / `msl_qsort()` of dol/msl_stdlib.h: the console's numbers and the console's order of elements that compare equal (a heapsort); never the host's `rand` / `srand` / `qsort` (docs/CODING.md, ctest `game_libc_guard`); the comparator stays exactly the original's |
| `fmadds`, `fmsubs`, `fnmadds`, `fnmsubs` (and double forms, paired-single lanes) | `ppc_fmadds` & co. of game.h, exactly there (docs/CODING.md "Floats") |
| CPU busy loops used only to burn time (hardware warm-up, delays) | removed, with a `PORT_NOTE` |
| `OSLink`/module prolog calls for the menu modules | direct calls of the statically linked module entry points (`title_prolog()`, ...) via the module table `src/game/dol/modules.c` (`modules_find(file_name)`); `modules_fresh_data(module)` before the prolog gives the module's statics their initial values again, as a load from the disc does |
| addresses compared against the console memory map, alignment tricks on physical addresses | rewrite on the logical intent |

## Integration (after a batch of changes)

`decomp.py rename` applies the name registry to all game sources, `decomp.py syncnames --check` finds decompiled
functions whose names the registry lacks (`--globals`: registered globals that nothing defines), `decomp.py check`
syntax-checks everything, `decomp.py status` writes `docs/progress.csv`; then the build (0 warnings), the quick
tests (`ctest -L "^quick$"`) and, for a change that must leave the program the same (a rename, a comment, a named
constant, a move), `tools/test/same_code.py` (docs/CODING.md "Clean code"); then the batch is committed.

## Lessons from earlier passes (read these)

- The m2c draft's prototypes often have extra or missing parameters (garbage registers). Check
  which of r3..r10 / f1..f8 the callee actually reads in its prologue/body and write the exact
  prototype in the callee's header. A function that seems to use r3 without setting it is usually
  called through a pointer with an argument - check how its address is passed (`xref.py`).
- Functions in hand-written assembly blocks may have no funcdb symbol (e.g. inside
  0x8006D044-0x8006E200): call the SDK/port equivalent and say so in a `/* port: ... */` note (a `PORT TODO`
  needs an entry in `tools/check_port_todos.py` `ALLOWED`, see Rules).
- Run `clang -std=c11 -fsyntax-only -Wall -Wextra -Iinclude -Isrc/game <your files>` too: `decomp.py
  check` does not print warnings.
- Never `#define UNIT_main_unknown` (unit `?`).
- dtk sometimes splits one structure into two symbols because one function addresses a field
  directly; ownership heuristics then put the halves in different units. Define the whole object
  once, in the unit that really owns it, and say so in your report. Natively such a split shows up as an empty
  table or a pointer that is never set (2026-10-20: the ranking tables' list was ranking.c's block + 0x48 under a
  second name in sel_static_disp.c; the name entry's "record list" pointer was game.c's `g_game_record`). Before
  defining a .bss/.data object, check that no other unit's names file registers the same symbol and that it does not
  lie inside another unit's block.
- Large `.data` / `.rodata` objects can be assets (e.g. the start-up logo image and the synthesized sound waves
  in main.dol). Assets are never put in the source. A disc file comes from the extracted data folder
  (tools/extract); an object of main.dol is read at start from the user's `<data>/sys/main.dol` by its console
  address and SHA-1 (since 0.5.0: `src/app/dol_assets.cpp`, one `Object` entry with address, size, SHA-1 and the
  game's pointer to it; `src/app/dol_assets_game.c` points the game's global at the buffer), and the game keeps a
  fallback (a black logo, silent waves) when it cannot be read. Only addresses, sizes and hashes go into the
  repository.
- Busy-wait loops on a flag set by a callback need `OSYieldPoint()`-style safe points natively
  (write `/* port: safe point */` and call `OSRestoreInterrupts(OSDisableInterrupts())` or the port
  helper if declared).
- In this environment's Bash tool, here-documents containing an apostrophe can fail; write data files
  with the Write tool. Backslashes inside `python - <<EOF` scripts get mangled: avoid them or use the
  Write tool.
- The main.rel unit `game` uses the header name `main/game_c.h` (a `main/game.h` would shadow
  `src/game/game.h` for every file in that folder).
- `GXEnd()` is an empty inline on the console and the game never calls it; the renderer draws as soon
  as the vertex count given to `GXBegin` has arrived, so do not add `GXEnd()` calls.
- Keep scratch files in a private folder (`<scratchpad>/<module>_<unit>_partN/`): several decompilation runs may
  share the scratchpad.
- The hand-written math block of main.dol (0x8006D000-0x8006E200: matrix stack "mtxA/mtxB", sqrt
  that tests FPSCR, vector helpers) has function entries, decompiled in `dol/mathutil.c`. Call them
  (`dol/mathutil.h`) instead of writing local re-implementations.
- CodeWarrior evidence for unit boundaries: a source file's .data objects come before its file-name
  string; float constants are pooled per file (a second 0.0f/1.0f pool marks a new file); small
  functions are inlined only into later functions of the same file.
- The course collision data (`g_coli_course`, stage/COLI_COURSE<nn>.lz) is native: `main/coli_file.c`
  converts the file into the `main/stcoli.h` structures (host byte order, real pointers, shared
  structures stay shared). Its pointers of unknown layout (ColiCourse.unused_2C, unused_3C and
  unused_44, ColiMesh.unused_0B8, unused_0C0, unused_0C8, unused_0D0 and unused_0E8, the ColiCourseUnk78 and
  ColiCourseUnk8C entries) are NULL natively (coli_file.c leaves them NULL): a newly decompiled reader of
  course data that needs another field or structure extends coli_file.c (and its test,
  tests/game/test_coli_file.c).
- The ".mta" motion files are native: their loaders (rob.c 0x9617C, background.c 0x9D420) build a
  `MotNameList` with real pointers (`main/mta_file.h`: MotMotion / MotMotionBone / MotChannel / MotKey in host
  byte order, one block of the current game heap) with `mot_mta_load` and free it with `mot_mta_free`;
  `mot_name_list_relocate` (game 0x41328) only sets the relocated flag. Code that reads motion data uses those
  structures, never the file (test: tests/game/test_mta.cpp). The `.skl` and `.mal` files stay big-endian and
  are parsed with read_be_* by motasglist.c.
- The machine information files (".fmi": vehicle/<name>/<name>.fmi in the machine archives, vehicle_parts/
  parts_<name>.fmi) are native: `fmi_file_read` (`main/fmi_file.h`) converts a file into a `MachineFmi`
  (the console's 0x320-byte layout in host byte order: part and burner counts, FmiBurner and FmiPart records,
  part names), which SelMachineModel.fmi and SelMachineDispRecord.fmi are. Readers use its fields (car.c part
  poses, burner.c burners, sel_static_disp.c cockpit/booster positions, car_test.c emblems); test:
  tests/game/test_fmi.cpp (every .fmi of the disc).
- Reading dtk data by hand: `.4byte 0xFFFF0000 # NaN` and `.8byte 0x... # NaN` are plain constants (dtk's
  comment only says the word read as a float is a NaN): colours ({FF,FF,00,00} yellow, {FF,FF,FF,00} white),
  -1 / small negative ints, s16 pairs like {-1, 15}, masks - never pointers, never zero. `.8byte` is 8 bytes (often
  two unrelated words: a colour and a float); `.rel sym, .L_x` is a 4-byte pointer. Until 2026-10-26 dataobj.py
  showed NaN-commented words as pointers (decoded as 0) and dropped `.8byte` (every later offset of the object
  shifted by 8): 58 objects, mostly .rodata colour pools. The audit of every function that loads such a word (or one
  after a `.8byte`) found the nine black colours of customize/toolkit.c (fixed in a94d974) and no other wrong
  constant; dataobj.py is now verified byte for byte against the dtk .o files (`--selftest`, 23999 objects).
- Replay streams carry custom machines in the console's big-endian `CustomMachine` layout: read and write them
  with `replay_bits_read_custom_machine` / `replay_bits_write_custom_machine` (main/replay.h), never byte by
  byte from the native structure. The byte order of every save, replay and ghost file is documented in
  docs/INPUT_AND_SAVES.md.
- Menu modules (`src/game/<module>/`) start with fresh statics on every load natively too (initial .data, zeroed
  .bss; docs/ARCHITECTURE.md "Menu modules"): write module code exactly like the original and never add clearing
  code for statics "because the module is loaded again" (winning.c's `winning_bss_clear` and interview.c's clears were
  removed for that, 2026-10-26). A new C file in a module folder is covered automatically (re-run CMake configure);
  avoid non-const file-scope compound literals in module code (clang leaves them in plain .data; ctest
  `game_module_sections` reports them).
- Heaps the game carves with console sizes can be too small natively: converted disc data (course collision, motion
  files) and model headers with 64-bit pointers take more room than on the console, whose race heaps had only a few
  hundred KB to spare. A load that returns NULL natively (and a crash on the NULL model, texture or block right after)
  is usually that: game.c gives the race heaps `GAME_BLOCK_PORT_EXTRA` (story chapters 7/8, Sand Ocean Lateral Shift).
  Look for the console size of the heap the failed `alloc_malloc` used (lldb: break in alloc_malloc's NULL path).
